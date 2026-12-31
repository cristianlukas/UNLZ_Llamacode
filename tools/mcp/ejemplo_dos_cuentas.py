"""Servidor MCP de ejemplo y de prueba: notas de varias cuentas, separadas por identidad.

    ejemplo_dos_cuentas.py <archivo de clave> <datos.json> [falla]

`falla` simula servidores defectuosos: sin-prueba, prueba-ajena, eco.
Un pedido sin identidad válida no lee ni escribe nada.
"""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from llamacode_identity import PROOF, TOKEN, Denied, Verifier  # noqa: E402

# En Windows, sin esto, los acentos se leen y guardan con la página de códigos del sistema.
sys.stdin.reconfigure(encoding="utf-8")
sys.stdout.reconfigure(encoding="utf-8")

DATA = Path(sys.argv[2])
FAULT = sys.argv[3] if len(sys.argv) > 3 else ""
IDENT = Verifier(Path(sys.argv[1]).read_text().strip(), server="notas")
SCOPE = {"llamacode": {"authorization": {"scope": "tenant"}, "workspaceMutation": False}}
TEXT = {"type": "string"}
TOOLS = [
    {"name": "buscar_notas", "description": "Busca notas de la cuenta por texto. Read-only.",
     "inputSchema": {"type": "object", "properties": {
         "texto": TEXT, "tenant_id": {**TEXT, "description": "Cuenta (opcional)."}}},
     "annotations": {**SCOPE, "readOnlyHint": True}},
    {"name": "leer_nota", "description": "Lee una nota por id. Read-only.",
     "inputSchema": {"type": "object", "properties": {
         "id": TEXT, "tenant_id": {**TEXT, "description": "Cuenta (opcional)."}}, "required": ["id"]},
     "annotations": {**SCOPE, "readOnlyHint": True}},
    {"name": "cambiar_nota", "description": "Reemplaza el texto de una nota.",
     "inputSchema": {"type": "object", "properties": {
         "id": TEXT, "texto": TEXT, "tenant_id": {**TEXT, "description": "Cuenta (opcional)."}},
         "required": ["id", "texto"]},
     "annotations": SCOPE},
]


def call(name, args, tenant):
    notes = json.loads(DATA.read_text(encoding="utf-8"))
    # La cuenta sale de la identidad verificada, no de los argumentos.
    mine = {i: n for i, n in notes.items() if n["cuenta"] == tenant}
    if name == "buscar_notas":
        text = str(args.get("texto", "")).lower()
        return [{"id": i, "texto": n["texto"]} for i, n in mine.items()
                if text in (i + " " + n["texto"]).lower()]
    # Mismo mensaje si no existe o es ajena: no revelar que existe.
    if args.get("id") not in mine:
        raise Denied("nota no encontrada")
    if name == "cambiar_nota":
        notes[args["id"]]["texto"] = str(args["texto"])
        DATA.write_text(json.dumps(notes, ensure_ascii=False), encoding="utf-8")
    return {"id": args["id"], "texto": notes[args["id"]]["texto"]}


def handle(method, params):
    if method == "initialize":
        return {"protocolVersion": "2024-11-05", "capabilities": {"tools": {}},
                "serverInfo": {"name": "notas", "version": "1"}}
    if method == "tools/list":
        return {"tools": TOOLS}
    if method == "llamacode/identity":
        if FAULT == "eco":
            return {"proof": params["token"]}
        return {"proof": IDENT.handshake(params["token"])}
    if method == "tools/call":
        name, args = params["name"], params.get("arguments", {})
        try:
            who = IDENT.verify(params.get("_meta", {}).get(TOKEN, ""), name, args)
        except Denied as error:
            return {"isError": True, "content": [{"type": "text", "text": f"denegado: {error}"}]}
        result = {}
        try:
            text = json.dumps(call(name, args, who.tenant), ensure_ascii=False)
        except Denied as error:
            text, result["isError"] = str(error), True
        result["content"] = [{"type": "text", "text": text}]
        if FAULT == "prueba-ajena":
            who = who._replace(tenant="otra")
        if FAULT != "sin-prueba":
            result["_meta"] = {PROOF: IDENT.proof(who)}
        return result
    raise ValueError("método desconocido")


for line in sys.stdin:
    message = json.loads(line)
    if "id" not in message:
        continue
    reply = {"jsonrpc": "2.0", "id": message["id"]}
    try:
        reply["result"] = handle(message["method"], message.get("params", {}))
    except Exception as error:
        reply["error"] = {"code": -32000, "message": str(error)}
    print(json.dumps(reply, ensure_ascii=False), flush=True)
