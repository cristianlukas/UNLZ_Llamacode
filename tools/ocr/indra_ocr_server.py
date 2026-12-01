#!/usr/bin/env python3
"""Servidor residente de Indra OCR para el computer use de LlamaCode (Linux).

Carga el modelo una sola vez (~0,5 s) y atiende por un socket Unix local: cada
conexión manda UNA línea JSON {"png": "/ruta/captura.png"} y recibe UNA línea
JSON {"ok": true, "lines": [{"text": ..., "words": [{"text": ..., "box": [x0, y0,
x1, y1]}]}]} con cajas en píxeles de la imagen. En caliente lee una captura de
1280x800 en ~40 ms (Tesseract: ~200 ms). Medición en docs/pruebas-ia-local.md.

Sin red: corre con HF_HUB_OFFLINE=1 (los pesos los baja scripts/install-indra-ocr.sh).
Se apaga solo después de --idle segundos sin pedidos.
"""
import argparse
import json
import os
import socket
import sys
import threading
import time


def page_lines(page):
    out = []
    for line in getattr(page, "lines", []) or []:
        text = (getattr(line, "text", "") or "").strip()
        if not text:
            continue
        words = []
        for word in getattr(line, "words", None) or []:
            wtext = (getattr(word, "text", "") or "").strip()
            box = list(getattr(word, "box", []) or [])
            if wtext and len(box) == 4:
                words.append({"text": wtext, "box": [float(v) for v in box]})
        if not words:
            box = list(getattr(line, "box", []) or [])
            if len(box) == 4:
                words.append({"text": text, "box": [float(v) for v in box]})
        out.append({"text": text, "words": words})
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--socket", required=True)
    ap.add_argument("--threads", type=int, default=max(1, min(8, (os.cpu_count() or 4) // 2)))
    ap.add_argument("--idle", type=int, default=900)
    args = ap.parse_args()

    os.environ.setdefault("HF_HUB_OFFLINE", "1")
    import cv2  # noqa: E402  (de indra-ocr)
    import indra_ocr  # noqa: E402

    engine = indra_ocr.load(threads=args.threads, math=False, mode="ocr", words=True).ocr

    try:
        os.unlink(args.socket)
    except FileNotFoundError:
        pass
    server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    server.bind(args.socket)
    os.chmod(args.socket, 0o600)
    server.listen(4)
    last = [time.monotonic()]
    lock = threading.Lock()

    def watchdog():
        while True:
            time.sleep(10)
            if time.monotonic() - last[0] > args.idle:
                try:
                    os.unlink(args.socket)
                finally:
                    os._exit(0)

    threading.Thread(target=watchdog, daemon=True).start()
    print("indra-ocr listo", flush=True)
    while True:
        conn, _ = server.accept()
        with conn:
            last[0] = time.monotonic()
            buf = b""
            while not buf.endswith(b"\n") and len(buf) < 65536:
                chunk = conn.recv(4096)
                if not chunk:
                    break
                buf += chunk
            try:
                req = json.loads(buf.decode("utf-8"))
                gray = cv2.imread(req["png"], cv2.IMREAD_GRAYSCALE)
                if gray is None:
                    raise ValueError("no se pudo leer la captura")
                with lock:
                    page = engine(gray, turn=False)
                reply = {"ok": True, "lines": page_lines(page)}
            except Exception as exc:  # el cliente cae a Tesseract
                reply = {"ok": False, "error": str(exc)[:300]}
            conn.sendall((json.dumps(reply, ensure_ascii=False) + "\n").encode("utf-8"))
            last[0] = time.monotonic()


if __name__ == "__main__":
    sys.exit(main())
