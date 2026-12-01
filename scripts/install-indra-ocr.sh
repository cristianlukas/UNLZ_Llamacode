#!/usr/bin/env bash
# Instala Indra OCR (datalab-to/indra) para el computer use de LlamaCode en Linux.
#
# Con esto instalado, desktop_read_text / desktop_click_text leen la pantalla con
# Indra (~40 ms por captura, más texto y mejor ubicado que Tesseract; medición en
# docs/pruebas-ia-local.md). Sin esto, LlamaCode sigue usando Tesseract.
#
# Va en un venv propio (ONNX Runtime + OpenCV, sin PyTorch, ~0,3 GB) y baja los
# pesos (~114 MB, sin los de matemática) una sola vez; después corre sin red.
# Licencia de los pesos: OpenRAIL-M (libre para uso personal e investigación;
# leer MODEL_LICENSE antes de un uso comercial).
#
#   scripts/install-indra-ocr.sh            # instala o actualiza
#   scripts/install-indra-ocr.sh --remove   # borra el venv y los pesos
set -euo pipefail

VERSION="1.2.0"
ROOT="${XDG_DATA_HOME:-$HOME/.local/share}/llamacode/indra-ocr"
VENV="$ROOT/venv"

if [[ "${1:-}" == "--remove" ]]; then
    rm -rf "$ROOT"
    echo "Indra OCR quitado ($ROOT). LlamaCode vuelve a usar Tesseract."
    exit 0
fi

command -v python3 >/dev/null || { echo "Falta python3" >&2; exit 1; }
python3 -c 'import sys; sys.exit(0 if sys.version_info >= (3, 10) else 1)' \
    || { echo "Indra necesita Python 3.10 o más nuevo" >&2; exit 1; }

mkdir -p "$ROOT"
[[ -x "$VENV/bin/python" ]] || python3 -m venv "$VENV"
"$VENV/bin/pip" install -q -U pip
"$VENV/bin/pip" install -q "indra-ocr==$VERSION"

# Pesos en una carpeta propia (no en el caché global de Hugging Face).
export HF_HOME="$ROOT/hf"
"$VENV/bin/python" -I -c 'import indra_ocr; indra_ocr.load(math=False)' >/dev/null
echo "HF_HOME=$ROOT/hf" > "$ROOT/env"

echo "Indra OCR $VERSION instalado en $ROOT"
echo "LlamaCode lo usa solo en el próximo desktop_read_text (no hace falta reiniciar)."
