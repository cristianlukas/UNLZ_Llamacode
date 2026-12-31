"""Lector de documentos (src/core/extract_doc.py).

Las funciones que arman tablas se prueban con palabras sueltas, sin dependencias.
La lectura de un PDF entero necesita pdfplumber: usa el entorno del lector si está
instalado y, si no, se saltea.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
SRC = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src", "core")
sys.path.insert(0, SRC)
import extract_doc as doc  # noqa: E402


def lines(*rows, step=20, size=10):
    """Cada renglón: lista de (x, texto); 5 puntos por letra."""
    words = []
    for n, row in enumerate(rows):
        for x, text in row:
            for word in text.split():
                words.append({"text": word, "x0": x, "x1": x + 5 * len(word),
                              "top": n * step, "bottom": n * step + size})
                x += 5 * len(word) + 3
    return doc.text_lines(words)


def reader_python():
    own = os.path.join(os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share"),
                       "llamacode", "docreader", "venv", "bin", "python")
    for python in (own, sys.executable):
        if os.path.exists(python) and subprocess.run(
                [python, "-c", "import pdfplumber, pypdfium2"], capture_output=True).returncode == 0:
            return python
    return None


def pdf(pages, rotate=0, stamp=None):
    """PDF mínimo; cada página es una lista de (x, y, texto) o ('l', x0, y0, x1, y1).
    stamp: texto de un sello de firma (campo de formulario) en todas las páginas."""
    objects = ["<</Type/Catalog/Pages 2 0 R>>",
               "<</Type/Pages/Count %d/Kids[%s]>>" % (len(pages), " ".join(
                   "%d 0 R" % (4 + 2 * n) for n in range(len(pages)))),
               "<</Type/Font/Subtype/Type1/BaseFont/Courier/Encoding/WinAnsiEncoding>>"]
    base = 4 + 2 * len(pages)
    if stamp:
        objects[0] = "<</Type/Catalog/Pages 2 0 R/AcroForm<</Fields[%d 0 R]>>>>" % base
    for n, page in enumerate(pages):
        body = "".join("%d %d m %d %d l S\n" % i[1:] if i[0] == "l"
                       else "BT /F1 9 Tf %d %d Td (%s) Tj ET\n" % i for i in page)
        objects.append("<</Type/Page/Parent 2 0 R/MediaBox[0 0 600 800]/Rotate %d"
                       "/Resources<</Font<</F1 3 0 R>>>>/Contents %d 0 R%s>>"
                       % (rotate, 5 + 2 * n, "/Annots[%d 0 R]" % base if stamp else ""))
        objects.append("<</Length %d>>stream\n%sendstream" % (len(body.encode("cp1252")), body))
    if stamp:
        body = "BT /F1 9 Tf 2 10 Td (%s) Tj ET\n" % stamp
        objects.append("<</Type/Annot/Subtype/Widget/FT/Sig/T(f)/F 4/Rect[40 40 340 70]/AP<</N %d 0 R>>>>"
                       % (base + 1))
        objects.append("<</Type/XObject/Subtype/Form/BBox[0 0 300 30]/Resources<</Font<</F1 3 0 R>>>>"
                       "/Length %d>>stream\n%sendstream" % (len(body), body))
    out, offsets = b"%PDF-1.4\n", []
    for n, o in enumerate(objects):
        offsets.append(len(out))
        out += b"%d 0 obj\n%s\nendobj\n" % (n + 1, o.encode("cp1252"))
    start = len(out)
    out += b"xref\n0 %d\n0000000000 65535 f \n" % (len(objects) + 1)
    out += b"".join(b"%010d 00000 n \n" % o for o in offsets)
    return out + b"trailer<</Size %d/Root 1 0 R>>\nstartxref\n%d\n%%%%EOF" % (len(objects) + 1, start)


class Tables(unittest.TestCase):
    def rows(self, block):
        out = doc.borderless(block)
        self.assertEqual([1 for b in out if "rows" not in b], [])
        self.assertEqual(len(out), 1)
        return out[0]["rows"]

    def test_borderless_table_keeps_empty_cells_in_their_column(self):
        self.assertEqual(self.rows(lines(
            [(0, "Fecha"), (100, "Debe"), (200, "Haber")],
            [(0, "01/02"), (100, "10,00")],
            [(0, "02/02"), (200, "20,00")],
            [(0, "03/02"), (100, "30,00"), (200, "5,00")])),
            [["Fecha", "Debe", "Haber"], ["01/02", "10,00", ""],
             ["02/02", "", "20,00"], ["03/02", "30,00", "5,00"]])

    def test_cell_split_in_lines_is_one_row(self):
        block = []
        for n in range(4):     # celda del medio en dos renglones, el resto centrado
            y = n * 40
            for x, dy, text in ((0, 6, "0%d/02" % n), (100, 0, "Pericia"), (100, 12, "contable"),
                                (200, 6, "%d,00" % n)):
                block.append({"text": text, "x0": x, "x1": x + 5 * len(text),
                              "top": y + dy, "bottom": y + dy + 10})
        self.assertEqual(self.rows(doc.text_lines(block)),
                         [["0%d/02" % n, "Pericia contable", "%d,00" % n] for n in range(4)])

    def test_word_past_its_column_goes_to_the_nearest_one(self):
        rows = self.rows(lines(
            [(0, "Detalle"), (100, "Parte")], [(0, "Pericia de parte"), (110, "Sosa")],
            [(0, "Tasa"), (100, "Vega")], [(0, "Copias"), (100, "Luna")]))
        self.assertEqual(rows[1], ["Pericia de parte", "Sosa"])

    def test_prose_and_lists_are_not_tables(self):
        prose = lines(*[[(0, "La actora sostiene que el pago fue realizado")]] * 6, step=12)
        numbered = lines(*[[(0, "%d." % n), (30, "Punto %d del informe" % n)] for n in range(6)])
        for block in (prose, numbered):
            self.assertFalse([b for b in doc.borderless(block) if "rows" in b])

    def test_ocr_specks_are_dropped_and_heights_matched(self):
        def word(text, top, bottom):
            return {"text": text, "x0": 0, "x1": 9, "top": top, "bottom": bottom}
        out = doc.tidy([word("Alem", 10, 20), word(".", 18, 20), word("cosa", 13, 20), word("Total", 10, 20)])
        self.assertEqual([w["text"] for w in out], ["Alem", "cosa", "Total"])
        self.assertEqual(len({round(w["bottom"] - w["top"], 3) for w in out}), 1)

    def test_stray_letters_of_other_alphabets_are_fixed(self):
        def read(*texts):
            return [w["text"] for w in doc.own_alphabet([{"text": t} for t in texts], None)]
        self.assertEqual(read("C\u1ecdcina", "\u0412\u0430\u00f1o", "m\u00b2", "Pe\u00f1a", "\u2014", *"abcdefghijklmnop")[:5],
                         ["Cocina", "Ba\u00f1o", "m\u00b2", "Pe\u00f1a", "\u2014"])
        russian = ["\u0412\u0430\u043d\u043d\u0430", "\u0434\u043e\u043c", "\u0441\u0430\u0434"]
        self.assertEqual(read(*russian), russian)

    def test_pipe_is_escaped(self):
        self.assertEqual(doc.cell(" a |\n b "), "a \\| b")


@unittest.skipUnless(reader_python(), "falta pdfplumber (scripts/install-doc-reader.sh)")
class WholePdf(unittest.TestCase):
    def read(self, data):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "a.pdf")
            with open(path, "wb") as f:
                f.write(data)
            run = subprocess.run([reader_python(), os.path.join(SRC, "extract_doc.py"), path],
                                 capture_output=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stderr)
            return run.stdout.decode()

    def grid(self, rows, top=700):
        xs, items = [50, 150, 300, 400], []
        for n, row in enumerate(rows):
            items += [(x + 4, top - 20 * n - 14, t) for x, t in zip(xs, row)]
        bottom = top - 20 * len(rows)
        items += [("l", 50, top - 20 * n, 400, top - 20 * n) for n in range(len(rows) + 1)]
        return items + [("l", x, top, x, bottom) for x in xs]

    def test_grid_over_two_pages_is_one_table(self):
        head = ["Nº", "Calle", "Valor"]
        text = self.read(pdf([self.grid([head, ["1", "Alem", "10,50"]]) + [(50, 20, "Hoja 1")],
                              self.grid([head, ["2", "Moreno", "20,50"]]) + [(50, 20, "Hoja 2")]]))
        self.assertIn("| Nº | Calle | Valor |\n| --- | --- | --- |\n"
                      "| 1 | Alem | 10,50 |\n| 2 | Moreno | 20,50 |", text)

    def test_two_columns_of_text_are_read_one_after_the_other(self):
        page = [(x, 700 - 14 * n, "%s renglon numero %d de la columna" % (side, n))
                for n in range(10) for x, side in ((40, "izq"), (320, "der"))]
        text = self.read(pdf([page]))
        self.assertLess(text.index("izq renglon numero 9"), text.index("der renglon numero 0"))
        self.assertNotIn("|", text)

    def test_signature_stamp_is_read(self):
        text = self.read(pdf([[(50, 700, "Informe")]], stamp="Firmado por Ana Ficticia"))
        self.assertIn("Informe", text)
        self.assertIn("Firmado por Ana Ficticia", text)

    def test_rotated_page_reads_the_same(self):
        rows = [["Rubro", "Mes", "Valor"], ["Techos", "Mayo", "7,00"], ["Pisos", "Junio", "8,00"]]
        self.assertEqual(self.read(pdf([self.grid(rows)], rotate=90)), self.read(pdf([self.grid(rows)])))


SCAN = """
import sys, pypdfium2
pages = [p.render(scale=200 / 72, grayscale=True).to_pil().rotate(float(sys.argv[3]), expand=True, fillcolor=255)
         for p in pypdfium2.PdfDocument(sys.argv[1])]
pages[0].save(sys.argv[2], "PDF", resolution=200, save_all=True, append_images=pages[1:])
"""
INDRA = os.path.join(os.environ.get("XDG_DATA_HOME") or os.path.expanduser("~/.local/share"),
                     "llamacode", "indra-ocr", "venv", "bin", "python")
SPANISH = shutil.which("tesseract") and "spa" in subprocess.run(
    ["tesseract", "--list-langs"], capture_output=True, text=True).stdout.split()


@unittest.skipUnless(reader_python(), "falta pdfplumber (scripts/install-doc-reader.sh)")
class ScannedPdf(unittest.TestCase):
    ROWS = [["Rubro", "Mes", "Valor"], ["Techos", "Mayo", "1.250,00"], ["Pisos", "Junio", "980,50"],
            ["Pintura", "Julio", "415,75"]]
    TABLE = "\n".join("| %s |" % " | ".join(r) for r in ROWS[1:])

    def read(self, indra="", turn=0, path=None, digital=False):
        """Pasa el PDF a imagen y lo lee. indra: el Python de Indra ("" = sin Indra)."""
        with tempfile.TemporaryDirectory() as folder:
            source, scan = os.path.join(folder, "a.pdf"), os.path.join(folder, "scan.pdf")
            with open(source, "wb") as f:
                f.write(pdf([WholePdf.grid(self, self.ROWS) + [(50, 740, "Informe de prueba")]]))
            subprocess.run([reader_python(), "-c", SCAN, source, scan, str(turn)], check=True)
            if digital:     # una pagina digital adelante de la escaneada
                subprocess.run([reader_python(), "-c", "import sys, pypdfium2 as p\n"
                                "a, b = p.PdfDocument(sys.argv[1]), p.PdfDocument(sys.argv[2])\n"
                                "a.import_pages(b)\na.save(sys.argv[3])", source, scan, scan + "2"], check=True)
                scan += "2"
                os.rename(scan, scan + ".pdf")
                scan += ".pdf"
            env = dict(os.environ, LLAMACODE_INDRA_PYTHON=indra)
            if path is not None:
                env["PATH"] = path
            run = subprocess.run([reader_python(), os.path.join(SRC, "extract_doc.py"), scan],
                                 capture_output=True, timeout=60, env=env)
            return run.returncode, run.stdout.decode(), run.stderr.decode()

    @unittest.skipUnless(os.access(INDRA, os.X_OK), "falta Indra (scripts/install-indra-ocr.sh)")
    def test_indra_reads_a_tilted_table_without_tesseract(self):
        self.ROWS = [[c.replace("Julio", "Abril") for c in r] for r in self.ROWS]   # sin la J que Indra confunde
        code, text, err = self.read(INDRA, turn=1.5, path="/nonexistent")
        self.assertEqual((code, err), (0, ""))
        self.assertIn("Informe de prueba", text)
        self.assertIn("[Leido de una imagen, puede tener errores: pagina 1]", text)
        self.assertIn(self.TABLE.replace("Julio", "Abril"), text)

    @unittest.skipUnless(SPANISH, "falta tesseract con spa")
    def test_broken_indra_falls_back_to_tesseract(self):
        for turn in (0, 90):
            code, text, err = self.read("/bin/false", turn=turn)
            self.assertEqual((code, err), (0, ""))
            self.assertIn(self.TABLE, text)

    def test_without_ocr_it_says_so(self):
        code, text, err = self.read(path="/nonexistent")
        self.assertEqual((code, text), (1, ""))
        self.assertIn("pagina 1, escaneada", err)
        self.assertIn("install-indra-ocr.sh", err)

    def test_mixed_document_names_the_unread_page(self):
        code, text, err = self.read(path="/nonexistent", digital=True)
        self.assertEqual((code, err), (0, "PARCIAL"))
        self.assertIn(self.TABLE, text)
        self.assertIn("[Sin leer: pagina 2, escaneada", text)


if __name__ == "__main__":
    unittest.main()
