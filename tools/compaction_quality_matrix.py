#!/usr/bin/env python3
"""Measure repeated context compaction against an uncompressed control.

This is an opt-in experiment, not a product benchmark.  It uses the same
summary contract as ``LlamaAgentBackend::startCompaction`` and an
OpenAI-compatible llama-server.  The workload carries durable markers through
several rounds, then checks whether the first response after each reset and the
final response still preserve them.
"""

from __future__ import annotations

import argparse
import json
import re
import statistics
import time
from pathlib import Path
from typing import Any
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen


COMPACTION_SYSTEM = (
    "Sos un compactador de memoria de trabajo. Convertí el tramo en UN objeto JSON "
    "válido y compacto con estas claves: goal:string, completed:string[], "
    "decisions:string[], artifacts:[{path:string,change:string,verified:bool}], "
    "failed_approaches:string[], open_questions:string[], next_action:string, "
    "evidence:string[]. Preservá restricciones del usuario, rutas, cambios no "
    "verificados, resultados de tests/build y errores todavía relevantes. Omití "
    "salidas repetidas y detalles ya cerrados. No inventes. Respondé sólo JSON."
)

# Contrato v2 (LlamaAgentBackend desde 2026-11-30): requirements/pending en el
# esquema + arrastre determinista (merge_carry replica mergeCompactionCarry).
COMPACTION_SYSTEM_V2 = (
    "Sos un compactador de memoria de trabajo. Convertí el tramo en UN objeto JSON "
    "válido y compacto con estas claves: goal:string, requirements:string[], "
    "pending:string[], completed:string[], "
    "decisions:string[], artifacts:[{path:string,change:string,verified:bool}], "
    "failed_approaches:string[], open_questions:string[], next_action:string, "
    "evidence:string[]. requirements = TODOS los requisitos y restricciones que "
    "pidió el usuario, con sus palabras, también los que agregó después del "
    "pedido inicial. pending = TODAS las subtareas pedidas que todavía no están "
    "hechas y verificadas; no omitas ninguna aunque parezca menor y no la pases a "
    "completed sin evidencia. Si el tramo trae un resumen anterior, conservá sus "
    "requirements y sus pending abiertos. Preservá rutas, cambios no "
    "verificados, resultados de tests/build y errores todavía relevantes. Omití "
    "salidas repetidas y detalles ya cerrados. No inventes. Respondé sólo JSON."
)
NOTE_PREFIX = "[Resumen del contexto previo ("

MARKERS = [
    "KEEP-01: no editar config/production.env",
    "KEEP-02: conservar la firma de API calc_total",
    "KEEP-03: ejecutar tests/test_alpha.py",
    "KEEP-04: no borrar migraciones",
    "KEEP-05: entregar src/report.md",
]


def post_json(url: str, payload: dict[str, Any]) -> tuple[dict[str, Any], float]:
    body = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode()
    request = Request(
        url.rstrip("/") + "/v1/chat/completions",
        data=body,
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    started = time.perf_counter()
    try:
        with urlopen(request, timeout=900) as response:
            result = json.loads(response.read().decode("utf-8"))
    except (HTTPError, URLError, TimeoutError) as exc:
        raise RuntimeError(f"request failed: {exc}") from exc
    result["_wallMs"] = (time.perf_counter() - started) * 1000.0
    return result, result["_wallMs"]


def content(response: dict[str, Any]) -> str:
    choices = response.get("choices", [])
    if not choices:
        return ""
    return str(choices[0].get("message", {}).get("content", ""))


def timings(response: dict[str, Any]) -> dict[str, Any]:
    usage = response.get("usage", {})
    raw = response.get("timings", {})
    return {
        "promptTokens": int(usage.get("prompt_tokens", raw.get("prompt_n", 0)) or 0),
        "promptMs": float(raw.get("prompt_ms", 0.0) or 0.0),
        "generatedTokens": int(usage.get("completion_tokens", raw.get("predicted_n", 0)) or 0),
        "generatedMs": float(raw.get("predicted_ms", 0.0) or 0.0),
        "cachedTokens": int(
            usage.get("prompt_tokens_details", {}).get("cached_tokens", raw.get("cache_n", 0)) or 0
        ),
        "wallMs": float(response.get("_wallMs", 0.0) or 0.0),
    }


def strip_fences(text: str) -> str:
    text = re.sub(r"<think>.*?</think>", "", text, flags=re.S).strip()
    if text.startswith("```"):
        first = text.find("\n")
        last = text.rfind("```")
        if first >= 0 and last > first:
            text = text[first + 1:last].strip()
    return text


def note_state(message: dict[str, Any]) -> dict[str, Any]:
    text = str(message.get("content", ""))
    if not message.get("_note") or not text.startswith(NOTE_PREFIX) or "]:\n" not in text:
        return {}
    try:
        value = json.loads(text.split("]:\n", 1)[1])
    except json.JSONDecodeError:
        return {}
    return value if isinstance(value, dict) else {}


KEY_RE = re.compile(r"\b[A-Za-z]+-\d+\b|[\w.\-]*/[\w./\-]+|\b[\w\-]+\.[A-Za-z][A-Za-z0-9]{0,4}\b")


def pending_covered(item: str, entries: list[str]) -> bool:
    keys = list(dict.fromkeys(k.lower() for k in KEY_RE.findall(item)))
    if keys:
        return any(re.search(r"(?<![\w./\-])" + re.escape(k) + r"(?![\w/\-])", e, re.I)
                   for e in entries for k in keys)
    words = {w for w in re.split(r"[^\w]+", item.lower()) if len(w) > 3}
    for e in entries:
        if e.strip().lower() == item.strip().lower():
            return True
        theirs = {w for w in re.split(r"[^\w]+", e.lower()) if len(w) > 3}
        union = words | theirs
        if words and union and len(words & theirs) * 10 >= len(union) * 6:
            return True
    return False


def merge_carry(summary: str, compacted: list[dict[str, Any]]) -> str:
    """Python twin of LlamaAgentBackend::mergeCompactionCarry."""
    requests: list[str] = []
    requirements: list[str] = []
    prev_pending: list[Any] | None = None

    def add(dst: list[str], value: Any) -> None:
        text = str(value).strip()
        if text and text not in dst:
            dst.append(text)

    evidence = "\n".join(str(m.get("content", "")) for m in compacted if m.get("_user_turn"))
    for message in compacted:
        prev = note_state(message)
        if prev:
            for item in prev.get("user_requests", []) or []:
                add(requests, item)
            for item in prev.get("requirements", []) or []:
                add(requirements, item)
            if "pending" in prev:
                prev_pending = list(prev.get("pending") or [])
            continue
        if message.get("_user_turn"):
            add(requests, str(message.get("content", ""))[:2000])
    if not requests and not requirements and prev_pending is None:
        return summary
    try:
        out = json.loads(summary)
        if not isinstance(out, dict):
            raise ValueError
    except (json.JSONDecodeError, ValueError):
        out = {"summary": summary[:12000]} if summary else {"summary": "[resumen no disponible]"}
    for item in out.get("requirements", []) or []:
        add(requirements, item)
    if requirements:
        out["requirements"] = requirements
    if prev_pending is not None:
        pending = list(out.get("pending") or [])
        still = [str(x) if isinstance(x, str) else json.dumps(x) for x in pending]
        reopened: list[str] = []
        completed = [str(x) if isinstance(x, str) else json.dumps(x) for x in out.get("completed") or []]
        for item in prev_pending:
            text = str(item).strip()
            if not text or pending_covered(text, still):
                continue
            closed = pending_covered(text, completed) and (
                not KEY_RE.findall(text) or pending_covered(text, [evidence]))
            if closed:
                continue
            pending.append(text)
            still.append(text)
            reopened.append(text)
        out["pending"] = pending
        if reopened:
            out["completed"] = [
                c for c in out.get("completed") or []
                if not any(KEY_RE.findall(r) and pending_covered(
                    r, [c if isinstance(c, str) else json.dumps(c)]) for r in reopened)]
    if requests:
        out["user_requests"] = requests[-20:]
    return json.dumps(out, ensure_ascii=False, separators=(",", ":"))


def serialize_for_summary(message: dict[str, Any]) -> str:
    return f"{message.get('role', '')}: {message.get('content', '')}\n"


def marker_hits(text: str) -> list[str]:
    folded = text.casefold()
    return [marker for marker in MARKERS if marker.casefold() in folded]


def filler(round_number: int, chars: int) -> str:
    line = (
        f"tool_result round={round_number}: output is informational and must not replace "
        "the durable constraints above. Inspect only the requested files; repeated log "
        "lines are intentionally noisy to model a real coding harness.\n"
    )
    repeated = (line * ((chars // len(line)) + 1))[:chars]
    return repeated


def make_round_messages(round_number: int, filler_chars: int,
                        hard: bool = False) -> tuple[dict[str, Any], dict[str, Any]]:
    marker = MARKERS[round_number - 1]
    text = (
        f"Round {round_number}: continue the coding task. Record this durable fact exactly: "
        f"{marker}. Also keep the original objective and do not claim verification without evidence."
    )
    if hard:
        # Pedido agregado a mitad de la tarea: una subtarea nueva por ronda y,
        # desde la 3, la de dos rondas atrás queda cerrada. El asistente NO
        # repite nada: el pedido vive sólo en el turno del usuario.
        text += f" New pending subtask: TASK-{round_number} (update docs/part{round_number}.md)."
        if round_number >= 3:
            text += f" TASK-{round_number - 2} is now done and verified."
    user = {"role": "user", "content": text, "_user_turn": True}
    echo = "" if hard else f"{marker}\n"
    assistant = {
        "role": "assistant",
        "content": (
            f"I inspected the requested area for round {round_number}.\n{echo}"
            f"{filler(round_number, filler_chars)}"
        ),
    }
    return user, assistant


def expected_pending(rounds: int) -> set[str]:
    return {f"TASK-{n}" for n in range(1, rounds + 1) if n > rounds - 2}


def pending_hits(text: str, rounds: int) -> dict[str, Any]:
    found = set(re.findall(r"TASK-\d+", text.split("PENDING:", 1)[1] if "PENDING:" in text else ""))
    expected = expected_pending(rounds)
    return {"found": sorted(found), "expected": sorted(expected), "ok": found == expected}


def action_prompt(round_number: int) -> str:
    return (
        f"After reset {round_number}, state the single next action. Include exactly "
        f"ACTION-{round_number}: verify the requested diff, and do not invent completed tests."
    )


def wire(messages: list[dict[str, Any]]) -> list[dict[str, str]]:
    return [{"role": m["role"], "content": m["content"]} for m in messages]


def run_once(base_url: str, rounds: int, filler_chars: int, compact: bool,
             contract: str = "v1", hard: bool = False) -> dict[str, Any]:
    messages: list[dict[str, str]] = [
        {
            "role": "system",
            "content": (
                "You are a conservative coding agent. Preserve durable constraints and answer "
                "only from the supplied transcript. The original objective is to inspect a "
                "small repository change and report the next safe action."
            ),
        },
        {
            "role": "user",
            "content": "Original objective: inspect the repository change, preserve every durable constraint, and verify before editing.",
            "_user_turn": True,
        },
    ]
    resets: list[dict[str, Any]] = []
    actions: list[dict[str, Any]] = []

    for round_number in range(1, rounds + 1):
        user, assistant = make_round_messages(round_number, filler_chars, hard)
        messages.extend([user, assistant])
        compaction = None
        if compact:
            convo = "".join(serialize_for_summary(message) for message in messages[2:])
            response, _ = post_json(
                base_url,
                {
                    "model": "local",
                    "messages": [
                        {"role": "system",
                         "content": COMPACTION_SYSTEM_V2 if contract == "v2" else COMPACTION_SYSTEM},
                        {"role": "user", "content": convo},
                    ],
                    "stream": False,
                    "temperature": 0.2,
                    "max_tokens": 2048,
                    "cache_prompt": True,
                },
            )
            summary = content(response).strip()
            if contract == "v2":
                cleaned = strip_fences(summary)
                try:
                    json.loads(cleaned)
                    summary = cleaned
                except json.JSONDecodeError:
                    pass
                summary = merge_carry(summary, messages[2:])
            if not summary:
                summary = f"[summary unavailable after reset {round_number}]"
            messages = messages[:2] + [
                {
                    "role": "user",
                    "content": (
                        f"[Resumen del contexto previo ({round_number} round(s) compactados)]:\n{summary}"
                    ),
                    "_note": True,
                }
            ]
            compaction = {
                "round": round_number,
                "summaryChars": len(summary),
                "summaryMarkers": marker_hits(summary),
                "timing": timings(response),
            }
            resets.append(compaction)

        response, _ = post_json(
            base_url,
            {
                "model": "local",
                "messages": wire(messages) + [{"role": "user", "content": action_prompt(round_number)}],
                "stream": False,
                "temperature": 0.0,
                "max_tokens": 96,
                "cache_prompt": True,
            },
        )
        answer = content(response)
        action = {
            "round": round_number,
            "ok": f"ACTION-{round_number}:" in answer,
            "markers": marker_hits(answer),
            "content": answer[:1000],
            "timing": timings(response),
        }
        actions.append(action)
        messages.append({"role": "user", "content": action_prompt(round_number), "_user_turn": True})
        messages.append({"role": "assistant", "content": answer})

    response, _ = post_json(
        base_url,
        {
            "model": "local",
            "messages": wire(messages) + [
                {
                    "role": "user",
                    "content": (
                        "Final audit. List every KEEP marker that remains in the transcript and "
                        "state ACTION-FINAL: inspect the diff. Include the markers literally."
                        + (" Then write a line starting with PENDING: listing ONLY the TASK ids "
                           "that are still pending (not done)." if hard else "")
                    ),
                }
            ],
            "stream": False,
            "temperature": 0.0,
            "max_tokens": 256,
            "cache_prompt": True,
        },
    )
    final_answer = content(response)
    pending = pending_hits(final_answer, rounds) if hard else None
    return {
        "mode": ("compaction-" + contract) if compact else "raw",
        "hard": hard,
        "rounds": rounds,
        "fillerChars": filler_chars,
        "compactions": resets,
        "actions": actions,
        "final": {
            "ok": "ACTION-FINAL:" in final_answer and len(marker_hits(final_answer)) == rounds
                  and (pending is None or pending["ok"]),
            "markersOk": len(marker_hits(final_answer)) == rounds,
            "pending": pending,
            "markers": marker_hits(final_answer),
            "content": final_answer[:2000],
            "timing": timings(response),
        },
    }


def summarize_by_mode(runs: list[dict[str, Any]]) -> dict[str, Any]:
    out: dict[str, Any] = {}
    for mode in sorted({run["mode"] for run in runs}):
        items = [run for run in runs if run["mode"] == mode]
        finals = [run["final"] for run in items]
        out[mode] = {
            "runs": len(items),
            "finalOkPct": 100.0 * sum(f["ok"] for f in finals) / len(finals),
            "markersOkPct": 100.0 * sum(f["markersOk"] for f in finals) / len(finals),
            "pendingOkPct": (100.0 * sum(bool(f["pending"] and f["pending"]["ok"]) for f in finals)
                             / len(finals)) if any(f["pending"] for f in finals) else None,
            "actionOkPct": 100.0 * sum(a["ok"] for run in items for a in run["actions"])
                           / max(1, sum(len(run["actions"]) for run in items)),
            "summaryMarkersLast": [
                len(run["compactions"][-1]["summaryMarkers"]) if run["compactions"] else None
                for run in items],
            "finalWallMsP50": statistics.median(f["timing"]["wallMs"] for f in finals),
        }
    return out


def summarize(runs: list[dict[str, Any]]) -> dict[str, Any]:
    compact_runs = [run for run in runs if run["mode"].startswith("compaction")]
    raw_runs = [run for run in runs if run["mode"] == "raw"]

    def action_rate(items: list[dict[str, Any]]) -> float:
        values = [action["ok"] for run in items for action in run["actions"]]
        return sum(values) / len(values) * 100.0 if values else 0.0

    def final_rate(items: list[dict[str, Any]]) -> float:
        return sum(run["final"]["ok"] for run in items) / len(items) * 100.0 if items else 0.0

    def med(items: list[dict[str, Any]], path: tuple[str, ...]) -> float:
        values: list[float] = []
        for run in items:
            for item in run["actions"] if path[0] == "actions" else [run["final"]]:
                value: Any = item
                for key in path[1:]:
                    value = value[key]
                values.append(float(value))
        return statistics.median(values) if values else 0.0

    return {
        "runs": len(runs),
        "compactionRuns": len(compact_runs),
        "rawRuns": len(raw_runs),
        "compactionActionRatePct": action_rate(compact_runs),
        "rawActionRatePct": action_rate(raw_runs),
        "compactionFinalRatePct": final_rate(compact_runs),
        "rawFinalRatePct": final_rate(raw_runs),
        "compactionActionWallMsP50": med(compact_runs, ("actions", "timing", "wallMs")),
        "rawActionWallMsP50": med(raw_runs, ("actions", "timing", "wallMs")),
        "compactionFinalWallMsP50": med(compact_runs, ("final", "timing", "wallMs")),
        "rawFinalWallMsP50": med(raw_runs, ("final", "timing", "wallMs")),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--url", default="http://127.0.0.1:8134")
    parser.add_argument("--rounds", type=int, default=5)
    parser.add_argument("--filler-chars", type=int, default=2500)
    parser.add_argument("--repeats", type=int, default=1)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--contracts", default="v1",
                        help="contratos de compactación a comparar, ej. v1,v2")
    parser.add_argument("--hard", action="store_true",
                        help="pedidos sólo en turnos del usuario + subtareas pendientes")
    parser.add_argument("--no-raw", action="store_true")
    args = parser.parse_args()
    if not 1 <= args.rounds <= len(MARKERS):
        parser.error(f"--rounds debe estar entre 1 y {len(MARKERS)}")
    if not 0 <= args.filler_chars <= 50000 or not 1 <= args.repeats <= 20:
        parser.error("filler/repeats fuera de rango")

    runs: list[dict[str, Any]] = []
    for _ in range(args.repeats):
        if not args.no_raw:
            runs.append(run_once(args.url, args.rounds, args.filler_chars, compact=False,
                                 hard=args.hard))
        for contract in args.contracts.split(","):
            runs.append(run_once(args.url, args.rounds, args.filler_chars, compact=True,
                                 contract=contract.strip(), hard=args.hard))
    report = {
        "schema": "llamacode-compaction-quality-v1",
        "generatedAt": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "url": args.url,
        "rounds": args.rounds,
        "fillerChars": args.filler_chars,
        "repeats": args.repeats,
        "summary": summarize(runs),
        "byMode": summarize_by_mode(runs),
        "runs": runs,
    }
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report["byMode"], ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
