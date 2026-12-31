# Separar cuentas en servidores MCP

Sirve cuando un servidor MCP guarda datos de varias cuentas (tenants). LlamaCode
le demuestra a qué cuenta pertenece la sesión, y el servidor demuestra que lo
verificó. Sin eso, las herramientas de alcance `tenant` o `resource` siguen bloqueadas.

## Configurarlo

1. Generá una clave de al menos 32 caracteres, por ejemplo con `openssl rand -hex 32`.
2. Dásela al servidor. LlamaCode no se la pasa.
3. En Ajustes → Integraciones, en el servidor, tocá «Cuenta» y cargá la cuenta y la clave.

La clave va al almacén de secretos y la cuenta a la configuración de LlamaCode,
nunca a un archivo del proyecto. La cuenta queda atada al comando: si cambia el
comando, o un proyecto define un servidor con el mismo nombre, ese servidor no
arranca hasta que se vuelva a confirmar.

## Protocolo

- Token: `base64url(JSON) + "." + base64url(HMAC-SHA256(clave, dominio + "." + payload))`.
  Dominio `llamacode-request-v1` para pedidos y `llamacode-proof-v1` para pruebas.
- Pedido: `v`, `tenant`, `sub`, `workspace`, `aud` (nombre del servidor), `tool`,
  `args`, `nonce`, `iat`, `exp` (60 s). Va en `_meta["io.llamacode/identityToken"]`.
- Al arrancar, LlamaCode llama a `llamacode/identity` con `{"token": ...}` (tool y
  args vacíos) y espera `{"proof": ...}`. Sin prueba válida, el servidor no se usa.
- Cada respuesta trae `_meta["io.llamacode/identityProof"]`: `nonce`, `tenant`,
  `aud`. Si falta o es de otra cuenta, el contenido se descarta y no llega al modelo.

`tools/mcp/llamacode_identity.py` implementa el lado del servidor y
`tools/mcp/ejemplo_dos_cuentas.py` es un servidor completo. El servidor debe
filtrar siempre por la cuenta verificada y responder lo mismo cuando un recurso
no existe y cuando es de otra cuenta.

## Qué no cubre

- Una clave es de un servidor para una instalación de LlamaCode y firma la cuenta
  que esa instalación diga. Si cada cuenta la usa una persona distinta, dale una
  clave distinta a cada una y que el servidor ate cada clave a su cuenta.
- Los archivos y carpetas nombrados en el comando del servidor quedan ocultos para la
  consola del agente (Linux con bwrap; ahí `sudo` tampoco funciona) y sus tools de
  archivos, también en sub-agentes. Lo que el comando no nombra, como una ruta escrita
  en la configuración del servidor o una base accesible por red, el agente puede leerlo.
  Tampoco cubre a los asistentes externos (`ask_teacher`), otros servidores MCP ni el
  llavero del sistema. Para una separación completa, corré el servidor con otro usuario
  o en otra máquina.
- La prueba dice que el servidor verificó la identidad, no que su filtro sea correcto.
- Servidores remotos (`type: remote`): LlamaCode todavía no los usa en el agente.
