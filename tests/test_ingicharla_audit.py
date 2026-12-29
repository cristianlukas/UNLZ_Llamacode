#!/usr/bin/env python3
"""Regression tests for the 87-feature INGI-Charla audit validator."""

from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))

from validate_ingicharla_audit import validate_audit_markdown  # noqa: E402


class IngiCharlaAuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.plan = (ROOT / "docs" / "ingicharla-87-audit-plan.md").read_text(
            encoding="utf-8"
        )

    def test_current_plan_has_87_consistent_rows(self) -> None:
        errors, result = validate_audit_markdown(self.plan)
        self.assertEqual(errors, [])
        self.assertEqual(result["total"], 87)
        self.assertEqual(result["states"], {"I": 48, "P": 35, "N": 4})
        self.assertEqual(result["evidence"], 92)

    def test_duplicate_feature_id_is_rejected(self) -> None:
        first_row = next(line for line in self.plan.splitlines() if line.startswith("| M1.01 |"))
        errors, _result = validate_audit_markdown(self.plan.replace(first_row, first_row + "\n" + first_row, 1))
        self.assertTrue(any("duplicados" in error for error in errors))

    def test_missing_evidence_definition_is_rejected(self) -> None:
        first_row = next(line for line in self.plan.splitlines() if line.startswith("| M1.01 |"))
        changed_row = first_row.replace("E2", "E999", 1)
        errors, _result = validate_audit_markdown(self.plan.replace(first_row, changed_row, 1))
        self.assertTrue(any("E999" in error for error in errors))

    def test_declared_status_counts_must_match_matrix(self) -> None:
        broken = self.plan.replace("48 implementadas, 35 parciales", "38 implementadas, 45 parciales", 1)
        errors, _result = validate_audit_markdown(broken)
        self.assertTrue(any("resumen declara" in error for error in errors))

    def test_duplicate_evidence_definition_is_rejected(self) -> None:
        first_row = next(line for line in self.plan.splitlines() if line.startswith("| E1 |"))
        errors, _result = validate_audit_markdown(self.plan.replace(first_row, first_row + "\n" + first_row, 1))
        self.assertTrue(any("E1" in error and "duplicadas" in error for error in errors))


if __name__ == "__main__":
    unittest.main()
