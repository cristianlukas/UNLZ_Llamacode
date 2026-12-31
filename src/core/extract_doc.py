"""Documento -> markdown por stdout. Lo corre DocumentExtractor (va embebido en la app).

PDF: tablas con y sin bordes, texto a dos columnas y paginas giradas, con pdfplumber.
Paginas escaneadas: OCR local con Indra si esta instalado y, si no, con Tesseract.
Lo demas, y cualquier PDF que ese lector no pueda abrir: markitdown.
"""
import io
import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
import unicodedata

MAX_CHARS = 240000   # el mismo tope que DocumentExtractor: no leer paginas que se van a cortar
MAX_SECONDS = 90     # la app corta a los 120
WORD = 0.15          # espacio entre palabras, en alturas de letra (hay tipografias apretadas)
GAP = 0.85           # hueco entre columnas, en alturas de letra


def cell(text):
    return re.sub(r"\s+", " ", text or "").strip().replace("|", "\\|")


def markdown(rows):
    out = ["| " + " | ".join(r) + " |" for r in rows]
    out.insert(1, "|" + " --- |" * len(rows[0]))
    return "\n".join(out)


def prepared(path):
    """PDF con el texto derecho y con los sellos de firma y formularios completados
    (van en una capa aparte) pasados a la pagina."""
    import pdfplumber
    import pypdfium2
    turns, stamped = {}, []
    with pdfplumber.open(path) as pdf:
        for number, page in enumerate(pdf.pages):
            if time.time() - START > MAX_SECONDS / 3:
                break
            votes = {}
            chars = page.chars
            for c in chars[:: max(1, len(chars) // 200)]:
                a, b = c["matrix"][:2]      # ya incluye la rotacion declarada
                angle = (0 if a > 0 else 180) if abs(a) >= abs(b) else (90 if b > 0 else 270)
                votes[angle] = votes.get(angle, 0) + 1
            if any(a["data"].get("AP") and "Widget" in str(a["data"].get("Subtype")) for a in page.annots):
                stamped.append(number)
            page.close()
            angle = max(votes, key=votes.get) if votes else 0
            if angle:
                turns[number] = ((page.rotation or 0) + angle) % 360
    if not turns and not stamped:
        return path
    doc = pypdfium2.PdfDocument(path)
    if stamped:
        doc.init_forms()
        for number in stamped:
            doc[number].flatten()
    for number, rotation in turns.items():
        doc[number].set_rotation(rotation)
    out = io.BytesIO()
    doc.save(out)
    out.seek(0)
    return out


def text_lines(words):
    """Palabras -> renglones; cada uno, lista de tramos separados por huecos de columna."""
    lines = []
    for w in sorted(words, key=lambda w: ((w["top"] + w["bottom"]) / 2, w["x0"])):
        middle = (w["top"] + w["bottom"]) / 2
        if lines and abs(middle - lines[-1]["mid"]) < 0.3 * (w["bottom"] - w["top"]):
            lines[-1]["words"].append(w)
        else:
            lines.append({"mid": middle, "words": [w]})
    for line in lines:
        fill_line(line)
    return lines


def fill_line(line):
    ws = sorted(line["words"], key=lambda w: w["x0"])
    parts = [[ws[0]]]
    for w in ws[1:]:
        if w["x0"] - parts[-1][-1]["x1"] > GAP * (w["bottom"] - w["top"]):
            parts.append([w])
        else:
            parts[-1].append(w)
    line["parts"] = [(p[0]["x0"], p[-1]["x1"], " ".join(w["text"] for w in p)) for p in parts]
    line.update(words=ws, top=min(w["top"] for w in ws), bottom=max(w["bottom"] for w in ws),
                x0=ws[0]["x0"], x1=max(w["x1"] for w in ws))
    line["size"] = line["bottom"] - line["top"]
    return line


def column_spans(block):
    """Columnas: franjas verticales vacias en (casi) todos los renglones."""
    size = sorted(line["size"] for line in block)[len(block) // 2]
    spans = []
    for x0, x1 in sorted((w["x0"], w["x1"]) for line in block for w in line["words"]):
        if spans and x0 - spans[-1][1] < 0.45 * size:
            spans[-1][1] = max(spans[-1][1], x1)
        else:
            spans.append([x0, x1])
    # Un hueco angosto que solo separa palabras no es una columna.
    i = 1
    while i < len(spans):
        cut = (spans[i - 1][1] + spans[i][0]) / 2
        both = wide = 0
        for line in block:
            left = [w["x1"] for w in line["words"] if w["x1"] <= cut and w["x1"] > spans[i - 1][0]]
            right = [w["x0"] for w in line["words"] if w["x0"] >= cut and w["x0"] < spans[i][1]]
            if left and right:
                both += 1
                wide += min(right) - max(left) > GAP * size
        if both and wide < 0.6 * both:
            spans[i - 1][1] = spans.pop(i)[1]
        else:
            i += 1
    return spans


def table_rows(block, spans):
    """Renglones -> filas, uniendo los de una misma celda partida (alineada arriba o al medio)."""
    def row_of(lines):
        cells = [[] for _ in spans]
        for line in lines:
            parts = {}
            for w in line["words"]:
                middle = (w["x0"] + w["x1"]) / 2
                n = min(range(len(spans)), key=lambda n: max(spans[n][0] - middle, middle - spans[n][1], 0))
                parts.setdefault(n, []).append(w["text"])
            for n, texts in parts.items():
                cells[n].append(" ".join(texts))
        return cells
    bands = []
    for line in block:
        top, bottom = line["top"] + 0.2 * line["size"], line["bottom"] - 0.2 * line["size"]
        if bands and top < bands[-1][1]:
            bands[-1][1] = max(bands[-1][1], bottom)
            bands[-1][2].append(line)
        else:
            bands.append([top, bottom, [line]])
    gaps = [b[0] - a[1] for a, b in zip(bands, bands[1:])]
    size = sorted(line["size"] for line in block)[len(block) // 2]
    ordered = sorted(gaps)
    jump = max(((b - a, (a + b) / 2) for a, b in zip(ordered, ordered[1:])), default=(0, 0))
    groups = [[b] for b in bands]
    if jump[0] > 0.2 * size:
        merged = [[bands[0]]]
        for gap, band in zip(gaps, bands[1:]):
            if gap < jump[1]:
                merged[-1].append(band)
            else:
                merged.append([band])
        # En una fila partida alguna celda ocupa un solo renglon; si no, son filas agrupadas.
        joined = [row_of([l for b in g for l in b[2]]) for g in merged if len(g) > 1]
        whole = sum(any(len(c) == 1 for c in row) for row in joined)
        if whole >= 0.6 * len(joined):
            groups = merged
    return [[cell(" ".join(c)) for c in row_of([l for b in g for l in b[2]])] for g in groups]


def borderless(block):
    """Bloque de renglones -> lista de renglones sueltos y tablas sin bordes."""
    if sum(len(line["parts"]) >= 2 for line in block) < 2:
        return block
    # Afuera los renglones de los extremos que cruzan columnas: titulos y parrafos.
    core = [line for line in block if len(line["parts"]) >= 2]
    spans = column_spans(core)
    # Columna cuyas celdas siempre ocupan dos renglones: no comparte renglon con las demas.
    alone = [line for line in block if len(line["parts"]) < 2
             and not any(line["x0"] < s[1] and line["x1"] > s[0] for s in spans)]
    if alone:
        spans = column_spans(core + alone)
    if len(spans) >= 2:
        def fits(line):
            return len(line["parts"]) >= 2 or sum(
                line["x0"] < s[1] and line["x1"] > s[0] for s in spans) <= 1
        flags = [fits(line) for line in block]
        if not all(flags):
            out, run = [], []
            for line, ok in zip(block, flags):
                if ok:
                    run.append(line)
                else:
                    out += (borderless(run) if run else []) + [line]
                    run = []
            return out + (borderless(run) if run else [])
        rows = table_rows(block, spans)
        filled = [sum(map(bool, r)) for r in rows]
        first = [r[0] for r in rows if r[0]]
        lengths = sorted(len(c) for r in rows for c in r if c)
        prose = len(spans) == 2 and (
            lengths[len(lengths) // 2] > 60
            or all(re.fullmatch(r"\W*|\w{1,3}\W*", c) for c in first))     # vinetas y numeracion
        if len(rows) >= 3 and sum(n >= 2 for n in filled) >= 0.7 * len(rows) and not prose \
                and min(filled[0], filled[-1]) >= 2:
            return [{"rows": rows, "spans": spans, "top": block[0]["top"], "bottom": block[-1]["bottom"],
                     "x0": spans[0][0], "x1": spans[-1][1]}]
    if len(block) < 4:
        return block
    # Dos tablas seguidas, o un titulo pegado: cortar por el hueco mas grande y reintentar.
    cut = max(range(1, len(block)), key=lambda i: block[i]["top"] - block[i - 1]["bottom"])
    return borderless(block[:cut]) + borderless(block[cut:])


def split_columns(items, width):
    """Texto a dos columnas: primero la izquierda entera y despues la derecha."""
    def prose(line, x):   # un solo tramo largo de cada lado; varios serian celdas
        left, right = [p for p in line["parts"] if p[1] <= x], [p for p in line["parts"] if p[0] >= x]
        return len(left) == len(right) == 1 and min(len(left[0][2]), len(right[0][2])) >= 20
    lines = [i for i in items if "parts" in i]
    best = None
    for step in range(30, 71, 2):
        x = width * step / 100
        clean = [l for l in lines if all(p[1] <= x or p[0] >= x for p in l["parts"])]
        both = sum(any(p[1] <= x for p in l["parts"]) and any(p[0] >= x for p in l["parts"]) for l in clean)
        hits = sum(prose(l, x) for l in clean)
        if hits >= 6 and hits >= 0.6 * both and (best is None or hits > best[0]):
            best = (hits, x)
    if not best:
        return [items]
    x = best[1]
    groups, left, right = [], [], []
    for item in items:
        if "parts" in item and any(p[0] < x < p[1] for p in item["parts"]) \
                or "parts" not in item and item["x0"] < x < item["x1"]:
            groups += [left, right, [item]]
            left, right = [], []
        elif "parts" not in item:
            (left if item["x1"] <= x else right).append(item)
        else:
            for side, keep in ((left, [w for w in item["words"] if w["x1"] <= x]),
                               (right, [w for w in item["words"] if w["x0"] >= x])):
                if keep:
                    side.append(fill_line({"mid": item["mid"], "words": keep}))
    return [g for g in groups + [left, right] if g]


def ruled_tables(page):
    """Tablas con bordes dibujados."""
    # Un fondo de color no es un borde (filas alternadas); los navegadores si dibujan
    # los bordes como rectangulos muy finos.
    lined = page.filter(lambda o: o["object_type"] != "rect" or o.get("stroke")
                        or min(o["width"], o["height"]) < 3)
    tables = []
    for t in lined.find_tables():
        rows = [[cell(c) for c in r] for r in t.extract(x_tolerance_ratio=WORD)]
        keep = [i for i in range(len(rows[0])) if any(r[i] for r in rows)] if rows else []
        rows = [[r[i] for i in keep] for r in rows if any(r)]
        if len(rows) >= 2 and len(keep) >= 2:
            x0, top, x1, bottom = t.bbox
            tables.append({"rows": rows, "top": top, "bottom": bottom, "x0": x0, "x1": x1,
                           "spans": [[x0, x1]]})
    return tables


def page_blocks(words, tables, width):
    def outside(w):
        x, y = (w["x0"] + w["x1"]) / 2, (w["top"] + w["bottom"]) / 2
        return not any(t["x0"] <= x <= t["x1"] and t["top"] <= y <= t["bottom"] for t in tables)
    lines = text_lines([w for w in words if outside(w)])
    items = sorted(lines + tables, key=lambda i: i["top"])
    blocks = []
    for group in split_columns(items, width):
        run = []
        for item in group:
            if "rows" in item or run and item["top"] - run[-1]["bottom"] > 2.2 * item["size"]:
                blocks += borderless(run)
                run = []
            if "rows" in item:
                blocks.append(item)
            else:
                run.append(item)
        blocks += borderless(run)
    return blocks


# --- Paginas escaneadas: OCR local. Devuelve palabras con su posicion, y de ahi en
# mas se arman tablas y columnas igual que en un PDF digital.

DPI = 300
TIGHT = 0.74          # la caja del OCR incluye un margen alrededor de la letra
LANGUAGES = []        # los de Tesseract; vacio si no esta
LOOKALIKE = str.maketrans("АВЕКМНОРСТХаеорсухłŁıđ", "ABEKMHOPCTXaeopcyxlLid")   # cirilico y otras
READ = []             # paginas leidas con OCR (desde 1)
UNREAD = []           # paginas escaneadas que quedaron sin leer (desde 1)

# Indra corre en su propio entorno: recibe "ancho alto\n" y los grises, devuelve una linea JSON.
INDRA = """
import json, sys
import indra_ocr, numpy
engine = indra_ocr.load(threads=int(sys.argv[1]), math=False, mode="ocr", words=True).ocr
out, sys.stdout = sys.stdout, sys.stderr
while True:
    head = sys.stdin.buffer.readline().split()
    if len(head) != 2:
        break
    w, h = map(int, head)
    image = numpy.frombuffer(sys.stdin.buffer.read(w * h), dtype="uint8").reshape(h, w).copy()
    words = []
    for line in getattr(engine(image, turn=False), "lines", None) or []:
        boxes = [(x.text, [float(v) for v in x.box]) for x in getattr(line, "words", None) or [] if x.text]
        boxes = boxes or [(line.text, [float(v) for v in line.box])]
        top, bottom = min(b[1] for _, b in boxes), max(b[3] for _, b in boxes)
        words += [{"text": t.strip(), "x0": b[0], "x1": b[2], "top": top, "bottom": bottom} for t, b in boxes]
    out.write(json.dumps(words) + "\\n")
    out.flush()
"""


def tesseract(*args, **kw):
    env = dict(os.environ, OMP_THREAD_LIMIT="1")
    return subprocess.run(["tesseract", *args], env=env, capture_output=True, timeout=60, **kw).stdout


def straighten(image):
    """Endereza un escaneo torcido: el angulo en que los renglones quedan mas marcados."""
    import numpy
    small = image.resize((image.width // 4, image.height // 4))
    dark = 255 - numpy.asarray(small, dtype="float32")
    from PIL import Image
    base = Image.fromarray(numpy.where(dark > dark.mean() + 1.5 * dark.std(), 255, 0).astype("uint8"))

    def sharpness(angle):
        rows = numpy.asarray(base.rotate(angle), dtype="float32").sum(axis=1)
        return float(((rows[1:] - rows[:-1]) ** 2).sum())
    best = max((a / 2 for a in range(-8, 9)), key=sharpness)
    best = max((best + a / 10 for a in range(-4, 5)), key=sharpness)
    return image.rotate(best, Image.BICUBIC, fillcolor=255) if abs(best) >= 0.1 else image


def drawn_lines(image):
    """Bordes de tabla dibujados: (imagen sin ellos, tablas como listas de celdas en puntos)."""
    import numpy
    from PIL import Image
    from pdfplumber import table as finder
    gray = numpy.asarray(image, dtype="float32")
    dark = gray < min(170.0, float(numpy.median(gray)) - 40)
    clean, edges, scale, run = gray.copy(), [], 72 / DPI, DPI // 3
    for flip in (False, True):
        m = dark.T if flip else dark
        m = m | numpy.roll(m, 1, 0) | numpy.roll(m, -1, 0)
        total = numpy.pad(m.cumsum(axis=1, dtype="int32"), ((0, 0), (1, 0)))
        full = (total[:, run:] - total[:, :-run]) >= 0.97 * run
        paint = numpy.zeros(m.shape, bool)
        for y in numpy.flatnonzero(full.any(axis=1)):
            hits = numpy.flatnonzero(full[y])
            for part in numpy.split(hits, numpy.flatnonzero(numpy.diff(hits) > run) + 1):
                a, b = int(part[0]), int(part[-1]) + run
                paint[y, a:b] = True
                edges.append({"x0": a, "x1": b, "y": int(y), "flip": flip})
        target = clean.T if flip else clean
        target[paint] = 255
    lines = []
    for flip in (False, True):          # franjas de varios pixeles -> una sola linea
        for e in sorted((e for e in edges if e["flip"] == flip), key=lambda e: e["y"]):
            for old in reversed(lines):
                if old["flip"] != flip or e["y"] - old["y1"] > 3:
                    continue
                if e["x0"] < old["x1"] and e["x1"] > old["x0"]:
                    old.update(y1=e["y"], x0=min(old["x0"], e["x0"]), x1=max(old["x1"], e["x1"]))
                    break
            else:
                lines.append(dict(e, y0=e["y"], y1=e["y"]))
    ready = []
    for l in lines:
        if l["y1"] - l["y0"] > DPI // 12:       # una mancha o un recuadro lleno, no una linea
            continue
        at, a, b = (l["y0"] + l["y1"]) / 2 * scale, l["x0"] * scale, l["x1"] * scale
        ready.append({"orientation": "v", "x0": at, "x1": at, "top": a, "bottom": b, "height": b - a}
                     if l["flip"] else
                     {"orientation": "h", "x0": a, "x1": b, "top": at, "bottom": at, "width": b - a})
    grids = []
    if ready:
        ready = finder.merge_edges(ready, 3, 3, 4, 4)
        cells = finder.intersections_to_cells(finder.edges_to_intersections(ready, 5, 5))
        for group in finder.cells_to_tables(cells):
            grids.append(finder.Table(None, group))
    return Image.fromarray(clean.clip(0, 255).astype("uint8")), grids


def fill_grid(grid, words):
    rows = []
    for row in grid.rows:
        out = []
        for box in row.cells:
            inside = [w for w in words if box and box[0] <= (w["x0"] + w["x1"]) / 2 <= box[2]
                      and box[1] <= (w["top"] + w["bottom"]) / 2 <= box[3]]
            out.append(cell(" ".join(p[2] for l in text_lines(inside) for p in l["parts"])))
        rows.append(out)
    keep = [i for i in range(len(rows[0])) if any(r[i] for r in rows)]
    rows = [[r[i] for i in keep] for r in rows if any(r)]
    if len(rows) < 2 or len(keep) < 2:
        return None
    x0, top, x1, bottom = grid.bbox
    return {"rows": rows, "top": top, "bottom": bottom, "x0": x0, "x1": x1, "spans": [[x0, x1]]}


def tesseract_words(png, mode="3"):
    lang = "+".join(l for l in ("spa", "eng") if l in LANGUAGES) or "eng"
    tsv = tesseract("-", "-", "--dpi", str(DPI), "--psm", mode, "-l", lang, "tsv", input=png).decode("utf-8", "replace")
    words, line = [], None
    for row in tsv.splitlines()[1:]:
        c = row.split("\t")
        if len(c) < 12:
            continue
        x, y, w, h = map(int, c[6:10])
        if c[0] == "4":
            line = (y, y + h)
        elif c[0] == "5" and c[11].strip() and float(c[10]) >= 0:
            if not re.search(r"\w", c[11]) and float(c[10]) < 60 or h > DPI:
                continue
            words.append({"text": c[11].strip(), "x0": x, "x1": x + w, "top": line[0], "bottom": line[1]})
    return words


def tidy(words):
    """El OCR ajusta cada caja a sus letras ("a" es mas baja que "Ag") y lee manchas como
    puntos: se emparejan las alturas y se descarta la puntuacion suelta."""
    words = [w for w in words if re.search(r"[\w%$]", w["text"])]
    if not words:
        return []
    size = sorted(w["bottom"] - w["top"] for w in words)[len(words) // 2]
    out = []
    for w in words:
        height = w["bottom"] - w["top"]
        height = (size if height < 1.5 * size else height) * TIGHT
        middle = (w["top"] + w["bottom"]) / 2
        out.append(dict(w, top=middle - height / 2, bottom=middle + height / 2))
    return out


def read_scan(image):
    turned = 0
    if "osd" in LANGUAGES:
        found = re.search(rb"Rotate: (\d+)[\s\S]*?confidence: ([\d.]+)",
                          tesseract("-", "-", "--psm", "0", "--dpi", str(DPI), input=png_bytes(image)))
        if found and float(found[2]) >= 1.5:
            turned = int(found[1])
    if turned:
        image = image.rotate(-turned, expand=True, fillcolor=255)
    image = straighten(image)
    image, grids = drawn_lines(image)
    scale = 72 / DPI
    found = OCR(image)
    if found is None:
        return None
    words = [dict(w, x0=w["x0"] * scale, x1=w["x1"] * scale, top=w["top"] * scale, bottom=w["bottom"] * scale)
             for w in tidy(found)]
    tables = [t for t in (fill_grid(g, words) for g in grids) if t]
    return words, tables, image.width * scale, image.height * scale, bool(turned)


def png_bytes(image):
    out = io.BytesIO()
    image.save(out, "PNG", compress_level=1)
    return out.getvalue()


class Indra:
    """Un solo proceso para todas las paginas: carga el modelo una vez."""

    def __init__(self):
        root = os.path.join(os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share"),
                            "llamacode", "indra-ocr")
        self.python = os.environ.get("LLAMACODE_INDRA_PYTHON", os.path.join(root, "venv", "bin", "python"))
        self.available = os.access(self.python, os.X_OK)
        self.home, self.process, self.lock = os.path.join(root, "hf"), None, threading.Lock()

    def words(self, image):
        """None si no pudo: esa pagina y las que siguen van a Tesseract."""
        with self.lock:
            if not self.available:
                return None
            guard = None
            try:
                if not self.process:
                    env = dict(os.environ, HF_HUB_OFFLINE="1")
                    env.setdefault("HF_HOME", self.home)
                    threads = max(1, min(8, (os.cpu_count() or 4) // 2))
                    self.process = subprocess.Popen(
                        [self.python, "-I", "-c", INDRA, str(threads)], env=env, stdin=subprocess.PIPE,
                        stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
                guard = threading.Timer(20, self.process.kill)
                guard.start()
                self.process.stdin.write(b"%d %d\n" % image.size + image.tobytes())
                self.process.stdin.flush()
                return json.loads(self.process.stdout.readline())
            except (OSError, ValueError):
                self.available = False
                self.close()
                return None
            finally:
                if guard:
                    guard.cancel()

    def close(self):
        if self.process:
            self.process.kill()
            self.process.wait()
            self.process = None


def foreign(text):
    try:
        text.encode("cp1252")
        return False
    except UnicodeEncodeError:
        return any(c.isalpha() and ord(c) > 255 for c in text)


def own_alphabet(words, image):
    """Indra lee mas de 90 idiomas y cada tanto pone una letra de otro alfabeto en una
    palabra nuestra. No se toca una pagina que de verdad esta en otro alfabeto."""
    odd = [w for w in words if foreign(w["text"])]
    if len(odd) > 0.1 * len(words) + 1:
        return words
    for w in odd:
        text = unicodedata.normalize("NFKD", w["text"].translate(LOOKALIKE))
        text = "".join(c for c in text if not unicodedata.combining(c) or c in "\u0301\u0303\u0308")
        text = unicodedata.normalize("NFC", text)
        if foreign(text) and LANGUAGES:
            box = image.crop((int(w["x0"]) - 8, int(w["top"]) - 8, int(w["x1"]) + 8, int(w["bottom"]) + 8))
            again = " ".join(t["text"] for t in tesseract_words(png_bytes(box), "7"))
            text = again if again and not foreign(again) else text
        w["text"] = text
    return words


def OCR(image):
    words = ENGINE.words(image)
    if words is not None:
        return own_alphabet(words, image)
    return tesseract_words(png_bytes(image)) if LANGUAGES else None


def scanned_pages(source):
    """{pagina: (palabras, tablas, ancho, alto, girada)} de las que son una imagen."""
    READ[:], UNREAD[:] = [], []
    import pypdfium2
    from concurrent.futures import ThreadPoolExecutor
    doc, numbers = pypdfium2.PdfDocument(source), []
    for number in range(len(doc)):
        page = doc[number]
        if page.get_textpage().count_chars() < 400:
            boxes = [o.get_bounds() for o in page.get_objects([pypdfium2.raw.FPDF_PAGEOBJ_IMAGE])]
            width, height = page.get_size()
            if max(((b[2] - b[0]) * (b[3] - b[1]) for b in boxes), default=0) > 0.5 * width * height:
                numbers.append(number)
        page.close()
    if hasattr(source, "seek"):
        source.seek(0)
    if not numbers:
        return {}
    global ENGINE
    ENGINE = ENGINE or Indra()      # queda abierto para el proximo documento; termina con este proceso
    LANGUAGES[:] = tesseract("--list-langs").decode().split() if shutil.which("tesseract") else []
    UNREAD[:] = [n + 1 for n in numbers]
    if not LANGUAGES and not ENGINE.available:
        return {}
    out = {}
    workers = max(1, min(8, (os.cpu_count() or 2) // 2))
    with ThreadPoolExecutor(workers) as pool:
        for i in range(0, len(numbers), workers):       # por tandas: cada pagina pesa ~9 MB
            if time.time() - START > 0.7 * MAX_SECONDS:
                break
            batch = numbers[i:i + workers]
            images = [doc[n].render(scale=DPI / 72, grayscale=True).to_pil().convert("L") for n in batch]
            out.update((n, page) for n, page in zip(batch, pool.map(read_scan, images)) if page)
    UNREAD[:] = [n + 1 for n in numbers if n not in out]
    READ[:] = [n + 1 for n in sorted(out)]
    if hasattr(source, "seek"):
        source.seek(0)
    return out


def same_columns(a, b):
    if len(a["rows"][0]) != len(b["rows"][0]) or len(a["spans"]) != len(b["spans"]):
        return False
    return a["rows"][0] == b["rows"][0] or all(
        min(x[1], y[1]) - max(x[0], y[0]) > 0.5 * min(x[1] - x[0], y[1] - y[0])
        for x, y in zip(a["spans"], b["spans"]))


def line_text(b):
    return " ".join(p[2] for p in b["parts"])


def load_pages(path):
    """(bloques de cada pagina, se corto). Un encabezado o pie repetido queda una sola vez."""
    import pdfplumber
    source = prepared(path)
    pages, total, cut = [], 0, False
    scans = scanned_pages(source)
    with pdfplumber.open(source) as pdf:
        for number, page in enumerate(pdf.pages):
            if total > MAX_CHARS or time.time() - START > MAX_SECONDS:
                cut = True
                break
            words, height = page.extract_words(x_tolerance_ratio=WORD), page.height
            if number in scans:
                read, tables, width, height, turned = scans[number]
                # El texto digital que ya habia (un sello de firma) vale mas que su OCR.
                words = read if turned else words + [w for w in read if not any(
                    w["x0"] < o["x1"] and w["x1"] > o["x0"] and w["top"] < o["bottom"]
                    and w["bottom"] > o["top"] for o in words)]
                blocks = page_blocks(words, tables, width)
            else:
                blocks = page_blocks(words, ruled_tables(page), page.width)
            for b in blocks:
                b["edge"] = "parts" in b and (b["bottom"] < 0.1 * height or b["top"] > 0.9 * height)
                total += sum(len(c) + 3 for r in b["rows"] for c in r) if "rows" in b \
                    else sum(len(p[2]) for p in b["parts"])
            pages.append(blocks)
            page.close()

    count = {}
    for blocks in pages:
        for key in {re.sub(r"\d+", "#", line_text(b)) for b in blocks if b["edge"]}:
            count[key] = count.get(key, 0) + 1
    seen, out = set(), []
    for blocks in pages:
        keep = []
        for b in blocks:
            key = re.sub(r"\d+", "#", line_text(b)) if b["edge"] else None
            if key is not None and count[key] >= max(2, 0.6 * len(pages)):
                if key in seen:
                    continue
                seen.add(key)
            keep.append(b)
        out.append(keep)
    return out, cut and total <= MAX_CHARS


def render(blocks):
    text, previous = "", None
    for b in blocks:
        if "rows" in b:
            text += "\n\n" + markdown(b["rows"]) + "\n\n"
        else:
            gap = previous is not None and "parts" in previous and b["top"] - previous["bottom"] \
                > 0.8 * (b["bottom"] - b["top"])
            text += ("\n\n" if gap else "\n") + line_text(b)
        previous = b
    return re.sub(r"\n{3,}", "\n\n", text).strip()


def read_pdf(path):
    pages, cut = load_pages(path)
    out = []
    for blocks in pages:
        first = True
        for b in blocks:
            # La tabla de la pagina anterior sigue aca, aunque haya un pie en el medio.
            last = next((o for o in reversed(out) if not o.get("edge")), None)
            if "rows" in b and first and last and "rows" in last and same_columns(last, b):
                last["rows"] += b["rows"][b["rows"][0] == last["rows"][0]:]
            else:
                out.append(b)
            first = first and bool(b.get("edge"))
    text = render(out)
    if cut:
        text += "\n\n[... documento cortado en la pagina %d por tiempo ...]" % len(pages)
    return text


def read_pages(path, seconds):
    """Para StudIA, que cita la pagina: ([texto de cada una], paginas leidas con OCR, sin leer)."""
    global START, MAX_SECONDS, MAX_CHARS
    START, MAX_SECONDS, MAX_CHARS = time.time(), seconds, float("inf")
    pages, _ = load_pages(path)
    return [render(blocks) for blocks in pages], list(READ), list(UNREAD)


def unread_notice():
    if not UNREAD:
        return ""
    several = len(UNREAD) > 1
    why = "no alcanzo el tiempo o fallo la lectura" if LANGUAGES or ENGINE.available else \
        "falta un lector de escaneos: scripts/install-indra-ocr.sh, o Tesseract con el idioma spa"
    return "[Sin leer: pagina%s %s, escaneada%s (%s)]" % (
        "s" * several, ", ".join(map(str, UNREAD)), "s" * several, why)


def main():
    if len(sys.argv) < 2:
        sys.stderr.write("NO_PATH")
        return 3
    path, text, missing = sys.argv[1], "", False
    if path.lower().endswith(".pdf"):
        try:
            text = read_pdf(path)
        except ImportError:
            missing = True
        except Exception:
            text = ""
        notice = unread_notice()
        if notice and not text.strip():
            sys.stderr.write(notice)
            return 1
        if READ and text.strip():
            text += "\n\n[Leido de una imagen, puede tener errores: pagina%s %s]" % (
                "s" * (len(READ) > 1), ", ".join(map(str, READ)))
        if notice:
            text += "\n\n" + notice
            sys.stderr.write("PARCIAL")     # la app no guarda esta lectura
    if not text.strip():
        try:
            from markitdown import MarkItDown
        except Exception:
            if path.lower().endswith(".pdf") and not missing:
                return 0
            sys.stderr.write("MARKITDOWN_MISSING")
            return 2
        try:
            text = MarkItDown().convert(path).text_content or ""
        except Exception as error:
            sys.stderr.write(str(error))
            return 1
    sys.stdout.buffer.write(text.encode("utf-8", "replace"))
    return 0


ENGINE = None
START = time.time()
if __name__ == "__main__":
    sys.exit(main())
