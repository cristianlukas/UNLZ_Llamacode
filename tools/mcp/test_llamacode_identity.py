import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from llamacode_identity import Denied, Verifier, _b64  # noqa: E402

KEY = "k" * 32


class IdentityTest(unittest.TestCase):
    def setUp(self):
        self.now = 1000
        self.v = Verifier(KEY, "erp", clock=lambda: self.now)

    def token(self, key=KEY, **changes):
        claims = dict(v=1, tenant="a", sub="s", workspace="w", aud="erp", tool="leer",
                      args={"id": 1, "x": "ñ"}, nonce="n1", iat=1000, exp=1060)
        claims.update(changes)
        payload = _b64(json.dumps(claims).encode())
        return payload + "." + Verifier(key, "x")._sign("llamacode-request-v1", payload)

    def verify(self, token, tool="leer", args=None):
        return self.v.verify(token, tool, {"id": 1, "x": "ñ"} if args is None else args)

    def test_valid_once(self):
        token = self.token()
        self.assertEqual(self.verify(token).tenant, "a")
        with self.assertRaises(Denied):
            self.verify(token)

    def test_rejects(self):
        payload, signature = self.token().split(".")
        forged = _b64(json.dumps({"tenant": "b"}).encode()) + "." + signature
        for name, token, extra in (
                ("otra clave", self.token(key="z" * 32), {}), ("cuenta cambiada", forged, {}),
                ("otro servidor", self.token(aud="crm"), {}), ("otra tool", self.token(), {"tool": "borrar"}),
                ("otros argumentos", self.token(), {"args": {"id": 2}}), ("sin cuenta", self.token(tenant=""), {}),
                ("vencido", self.token(iat=900, exp=960), {}), ("futuro", self.token(iat=1100, exp=1160), {}),
                ("vida larga", self.token(exp=9999), {}), ("vacío", "", {}), ("nulo", None, {}),
                ("ñ", "ñ.ñ", {}), ("prueba como token", None, {})):
            with self.subTest(name), self.assertRaises(Denied):
                self.verify(token, **extra)

    def test_proof_is_not_a_token(self):
        who = self.verify(self.token())
        with self.assertRaises(Denied):
            self.verify(self.v.proof(who))

    def test_short_key(self):
        with self.assertRaises(ValueError):
            Verifier("corta", "erp")


if __name__ == "__main__":
    unittest.main()
