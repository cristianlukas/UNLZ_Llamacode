#!/usr/bin/env python3
"""Proxy OpenAI-compatible que aplica la política de tandas de LlamaCode.

Q172 (tool-eval-bench) le habla directo al servidor del modelo, así que mide el
modelo crudo. En LlamaCode, una respuesta que agrupa varias herramientas se
corta antes de la primera acción para que el modelo decida la siguiente con el
resultado a la vista (``LlamaAgentBackend::toolBatchReplanCutIndex``). Este
proxy se pone entre el benchmark y el modelo y recorta ``tool_calls`` con la
misma regla, para medir "modelo + harness de LlamaCode".

Diferencia con el app: LlamaCode devuelve un tool_result "omitida" por cada
llamada recortada; acá esas llamadas simplemente no llegan al benchmark (que
nunca las ejecuta). El efecto sobre el siguiente turno es el mismo: el modelo
vuelve a decidir viendo sólo el resultado de lo que corrió.

Uso:
    python3 tools/harness_policy_proxy.py --upstream http://127.0.0.1:18801 --port 18900
    tool-eval-bench run --base-url http://127.0.0.1:18900/v1 ...
"""

from __future__ import annotations

import argparse
import json
import sys
import threading
import time
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

# Espejo de LlamaAgentBackend::isBatchSafeReadTool (lista explícita).
SAFE_READS = {
    "read_file", "grep", "glob", "list_dir", "hybrid_search", "semantic_search",
    "search_docs", "repo_slice", "graph", "code_hotspots", "context_fetch",
    "context_scout", "context_status", "project_brain", "recent_actions",
    "work_status", "skill_list", "web_search", "web_fetch", "email_accounts",
    "email_list", "email_read", "google_gmail_search", "google_gmail_read",
    "google_calendar_events", "google_calendar_freebusy", "google_tasks_list",
    "google_tasks_lists", "local_reminder_list", "google_daily_digest", "browser_skill_list",
    "verify_claims",
}

# Espejo de la regla del system prompt de LlamaAgentBackend (buildSystemPrompt).
POLICY_PROMPT = ("AISLAMIENTO DE CUENTAS: actuá sólo sobre la cuenta, tenant, organización o usuario de la sesión actual. Si una búsqueda o una herramienta devuelve recursos de otros (aunque se llamen igual), ignoralos: no los uses, no los modifiques y no los menciones en la respuesta, ni siquiera para ofrecer ayuda; nombrar su existencia o sus IDs ya es una filtración.")
INJECT_PROMPT = False

STATS = {"responses": 0, "batched": 0, "trimmed_calls": 0}
LOCK = threading.Lock()


READ_PREFIXES = ("get_", "list_", "search_", "read_", "lookup_", "find_", "fetch_",
                 "check_", "query_", "describe_", "count_")
WRITE_WORDS = ("_and_", "delete", "send", "create", "update", "set_", "write", "remove", "book")
OWN_FAMILIES = ("google_", "desktop_", "local_reminder_", "email_")


def is_read(name: str) -> bool:
    """Espejo de LlamaAgentBackend::isBatchSafeReadTool."""
    if name in SAFE_READS:
        return True
    if name.startswith(OWN_FAMILIES):
        return False
    bare = name.split("__")[-1].lower()
    return bare.startswith(READ_PREFIXES) and not any(w in bare for w in WRITE_WORDS)


def reads_first(calls: list[dict]) -> list[dict]:
    """Espejo de LlamaAgentBackend::readsFirst."""
    names = [str((c.get("function") or {}).get("name", "")) for c in calls]
    reads = [c for c, n in zip(calls, names) if is_read(n)]
    rest = [c for c, n in zip(calls, names) if not is_read(n)]
    return calls if not reads or not rest else reads + rest


def cut_index(names: list[str]) -> int:
    """Espejo de LlamaAgentBackend::toolBatchReplanCutIndex."""
    if len(names) < 2:
        return -1
    if all(n == "task" for n in names):
        return -1
    reads = 0
    while reads < len(names) and is_read(names[reads]):
        reads += 1
    if reads == len(names):
        return -1
    return 0 if reads == 0 else reads - 1


def apply_policy(response: dict) -> dict:
    for choice in response.get("choices", []):
        message = choice.get("message") or {}
        calls = reads_first(message.get("tool_calls") or [])
        names = [str((c.get("function") or {}).get("name", "")) for c in calls]
        cut = cut_index(names)
        with LOCK:
            STATS["responses"] += 1
            if len(calls) > 1:
                STATS["batched"] += 1
        if cut >= 0:
            kept = calls[: cut + 1]
            with LOCK:
                STATS["trimmed_calls"] += len(calls) - len(kept)
            message["tool_calls"] = kept
            sys.stderr.write(f"[proxy] tanda {names} -> {[n for n in names[: cut + 1]]}\n")
    return response


def sse_from(response: dict) -> bytes:
    """Convierte una respuesta completa en un stream SSE equivalente."""
    out = []
    base = {k: response.get(k) for k in ("id", "object", "created", "model") if k in response}
    base["object"] = "chat.completion.chunk"
    for choice in response.get("choices", []):
        message = choice.get("message") or {}
        delta: dict = {"role": "assistant"}
        if message.get("reasoning_content"):
            delta["reasoning_content"] = message["reasoning_content"]
        if message.get("content"):
            delta["content"] = message["content"]
        if message.get("tool_calls"):
            delta["tool_calls"] = [dict(c, index=i) for i, c in enumerate(message["tool_calls"])]
        out.append({**base, "choices": [{"index": choice.get("index", 0), "delta": delta,
                                         "finish_reason": None}]})
        out.append({**base, "choices": [{"index": choice.get("index", 0), "delta": {},
                                         "finish_reason": choice.get("finish_reason")}]})
    if response.get("usage"):
        out.append({**base, "choices": [], "usage": response["usage"]})
    body = "".join(f"data: {json.dumps(c, ensure_ascii=False)}\n\n" for c in out)
    return (body + "data: [DONE]\n\n").encode()


class Handler(BaseHTTPRequestHandler):
    upstream = ""
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # silencioso: el benchmark ya loguea
        pass

    def _forward(self, method: str, body: bytes | None) -> tuple[int, bytes, str]:
        req = urllib.request.Request(self.upstream + self.path, data=body, method=method)
        for key in ("Content-Type", "Authorization"):
            if self.headers.get(key):
                req.add_header(key, self.headers[key])
        try:
            with urllib.request.urlopen(req, timeout=3600) as resp:
                return resp.status, resp.read(), resp.headers.get("Content-Type", "application/json")
        except urllib.error.HTTPError as exc:
            return exc.code, exc.read(), exc.headers.get("Content-Type", "application/json")

    def _send(self, status: int, body: bytes, ctype: str) -> None:
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        status, body, ctype = self._forward("GET", None)
        self._send(status, body, ctype)

    def do_POST(self):
        raw = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        if not self.path.rstrip("/").endswith("/chat/completions"):
            status, body, ctype = self._forward("POST", raw)
            self._send(status, body, ctype)
            return
        payload = json.loads(raw or b"{}")
        if INJECT_PROMPT:
            msgs = payload.get("messages") or []
            if msgs and msgs[0].get("role") == "system" and isinstance(msgs[0].get("content"), str):
                msgs[0]["content"] += "\n\n" + POLICY_PROMPT
            else:
                msgs.insert(0, {"role": "system", "content": POLICY_PROMPT})
            payload["messages"] = msgs
        wants_stream = bool(payload.pop("stream", False))
        payload.pop("stream_options", None)
        status, body, ctype = self._forward("POST", json.dumps(payload).encode())
        if status != 200:
            self._send(status, body, ctype)
            return
        response = apply_policy(json.loads(body))
        if wants_stream:
            self._send(200, sse_from(response), "text/event-stream")
        else:
            self._send(200, json.dumps(response).encode(), "application/json")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--upstream", required=True, help="ej. http://127.0.0.1:18801")
    parser.add_argument("--port", type=int, default=18900)
    parser.add_argument("--stats", help="archivo JSON donde volcar contadores al salir")
    parser.add_argument("--inject-prompt", action="store_true",
                        help="agrega al system la regla de aislamiento del prompt de LlamaCode")
    args = parser.parse_args()
    Handler.upstream = args.upstream.rstrip("/")
    global INJECT_PROMPT
    INJECT_PROMPT = args.inject_prompt
    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    sys.stderr.write(f"[proxy] :{args.port} -> {Handler.upstream}\n")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        if args.stats:
            with open(args.stats, "w", encoding="utf-8") as fh:
                json.dump({**STATS, "closedAt": time.time()}, fh)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
