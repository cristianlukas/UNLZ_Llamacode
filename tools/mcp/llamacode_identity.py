"""Verificación de identidad de LlamaCode para servidores MCP. Sólo biblioteca estándar.

Uso en el servidor (ver docs/mcp-identidad.md):

    ident = Verifier(key, server="erp")
    # método "llamacode/identity":  return {"proof": ident.handshake(params["token"])}
    # tools/call:
    who = ident.verify(params["_meta"][TOKEN], tool=name, arguments=args)   # Denied si no vale
    ... filtrar SIEMPRE por who.tenant, nunca por lo que venga en los argumentos ...
    result["_meta"] = {PROOF: ident.proof(who)}
"""
import base64
import collections
import hashlib
import hmac
import json
import time

TOKEN = "io.llamacode/identityToken"
PROOF = "io.llamacode/identityProof"
Identity = collections.namedtuple("Identity", "tenant subject workspace nonce")


class Denied(Exception):
    pass


def _b64(data):
    return base64.urlsafe_b64encode(data).rstrip(b"=").decode()


def _unb64(text):
    return base64.urlsafe_b64decode(text + "=" * (-len(text) % 4))


class Verifier:
    def __init__(self, key, server, clock=time.time):
        self._key = key.encode() if isinstance(key, str) else key
        if len(self._key) < 32:
            raise ValueError("la clave necesita al menos 32 bytes")
        self._server, self._clock, self._seen = server, clock, {}

    def _sign(self, domain, payload):
        return _b64(hmac.new(self._key, f"{domain}.{payload}".encode(), hashlib.sha256).digest())

    def verify(self, token, tool, arguments):
        try:
            payload, signature = token.split(".")
            if not hmac.compare_digest(signature.encode(),
                                       self._sign("llamacode-request-v1", payload).encode()):
                raise Denied("firma inválida")
            claims = json.loads(_unb64(payload))
            now = self._clock()
            if claims["v"] != 1 or claims["aud"] != self._server or claims["tool"] != tool:
                raise Denied("el token es de otra operación")
            if claims["args"] != arguments:
                raise Denied("los argumentos no son los firmados")
            if not claims["iat"] - 5 <= now <= claims["exp"] or claims["exp"] - claims["iat"] > 300:
                raise Denied("token vencido")
            nonce, tenant = claims["nonce"], claims["tenant"]
            if not nonce or not tenant or not isinstance(tenant, str):
                raise Denied("token incompleto")
        except Denied:
            raise
        except Exception as error:
            raise Denied("token ilegible") from error
        self._seen = {n: exp for n, exp in self._seen.items() if exp >= now}
        if nonce in self._seen:
            raise Denied("token ya usado")
        self._seen[nonce] = claims["exp"]
        return Identity(tenant, claims.get("sub"), claims.get("workspace"), nonce)

    def proof(self, who):
        payload = _b64(json.dumps({"nonce": who.nonce, "tenant": who.tenant,
                                   "aud": self._server}).encode())
        return payload + "." + self._sign("llamacode-proof-v1", payload)

    def handshake(self, token):
        return self.proof(self.verify(token, tool="", arguments={}))
