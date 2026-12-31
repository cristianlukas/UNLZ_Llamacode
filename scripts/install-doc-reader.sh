#!/usr/bin/env bash
# Instala el lector de documentos de LlamaCode (PDF, Word, Excel, PowerPoint) en Linux.
#
# Va en un entorno propio (~0,3 GB) porque Ubuntu no deja instalar paquetes en el
# Python del sistema. Corre local, sin red. Sin esto, los PDF se leen con
# pdftotext (las tablas salen como texto) y los demás formatos no se leen.
#
#   scripts/install-doc-reader.sh            # instala o actualiza
#   scripts/install-doc-reader.sh --remove   # lo quita
set -euo pipefail

ROOT="${XDG_DATA_HOME:-$HOME/.local/share}/llamacode/docreader"
VENV="$ROOT/venv"

if [[ "${1:-}" == "--remove" ]]; then
    rm -rf "$ROOT"
    echo "Lector de documentos quitado ($ROOT)."
    exit 0
fi

command -v python3 >/dev/null || { echo "Falta python3" >&2; exit 1; }
python3 -c 'import sys; sys.exit(0 if sys.version_info >= (3, 10) else 1)' \
    || { echo "Hace falta Python 3.10 o más nuevo" >&2; exit 1; }

mkdir -p "$ROOT"
[[ -x "$VENV/bin/python" ]] || python3 -m venv "$VENV"
"$VENV/bin/pip" install -q --disable-pip-version-check \
    "markitdown[pdf,docx,pptx,xlsx,xls]==0.1.10" "pdfplumber==0.11.11"
"$VENV/bin/python" -I -c 'import markitdown, pdfplumber'

echo "Lector de documentos instalado en $ROOT"
echo "LlamaCode lo usa solo desde el próximo documento (no hace falta reiniciar)."
