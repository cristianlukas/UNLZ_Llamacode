#!/usr/bin/env python3
"""Validate the INGI-Charla 87-feature audit matrix and evidence references."""

from __future__ import annotations

import argparse
from collections import Counter
from pathlib import Path
import re
import sys


EXPECTED_MODULE_COUNTS = {1: 12, 2: 12, 3: 12, 4: 13, 5: 13, 6: 13, 7: 12}
VALID_STATES = {"I", "P", "N"}
MATRIX_ID = re.compile(r"^M([1-7])\.(\d{2})$")
EVIDENCE_REF = re.compile(r"\bE(\d+)\b")
SUMMARY_COUNTS = re.compile(
    r"conteo actualizado de la matriz es\s+\*\*(\d+)\s+implementadas,\s+"
    r"(\d+)\s+parciales y\s+(\d+)\s+pendientes\*\*",
    re.IGNORECASE,
)


def validate_audit_markdown(markdown: str) -> tuple[list[str], dict[str, object]]:
    errors: list[str] = []
    entries: list[tuple[str, str, str]] = []
    ids: list[str] = []

    for line_number, line in enumerate(markdown.splitlines(), start=1):
        if not line.startswith("| M"):
            continue
        cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
        if len(cells) != 5:
            errors.append(f"línea {line_number}: fila de matriz con {len(cells)} columnas")
            continue
        feature_id, _requirement, state, evidence, _gate = cells
        match = MATRIX_ID.fullmatch(feature_id)
        if not match:
            errors.append(f"línea {line_number}: ID de funcionalidad inválido: {feature_id}")
            continue
        if state not in VALID_STATES:
            errors.append(f"línea {line_number}: estado inválido para {feature_id}: {state}")
            continue
        ids.append(feature_id)
        entries.append((feature_id, state, evidence))

    duplicates = sorted(feature_id for feature_id, count in Counter(ids).items() if count > 1)
    if duplicates:
        errors.append("IDs de funcionalidad duplicados: " + ", ".join(duplicates))

    expected_ids = {
        f"M{module}.{number:02d}"
        for module, count in EXPECTED_MODULE_COUNTS.items()
        for number in range(1, count + 1)
    }
    actual_ids = set(ids)
    if actual_ids != expected_ids:
        missing = sorted(expected_ids - actual_ids)
        unexpected = sorted(actual_ids - expected_ids)
        if missing:
            errors.append("IDs faltantes: " + ", ".join(missing))
        if unexpected:
            errors.append("IDs fuera del inventario: " + ", ".join(unexpected))

    module_counts = Counter(int(MATRIX_ID.fullmatch(feature_id).group(1)) for feature_id in ids)
    for module, expected_count in EXPECTED_MODULE_COUNTS.items():
        if module_counts[module] != expected_count:
            errors.append(
                f"M{module}: se encontraron {module_counts[module]} filas; se esperaban {expected_count}"
            )

    state_counts = Counter(state for _feature_id, state, _evidence in entries)
    if sum(state_counts.values()) != 87:
        errors.append(f"total de estados {sum(state_counts.values())}; se esperaban 87")

    summary = SUMMARY_COUNTS.search(markdown)
    if not summary:
        errors.append("no se encontró el resumen de conteos I/P/N")
    else:
        declared = tuple(int(value) for value in summary.groups())
        actual = (state_counts["I"], state_counts["P"], state_counts["N"])
        if declared != actual:
            errors.append(f"el resumen declara {declared}, pero la matriz contiene {actual}")

    evidence_section = markdown.split("### Índice de evidencia", maxsplit=1)
    defined_evidence: list[str] = []
    if len(evidence_section) != 2:
        errors.append("no se encontró el índice de evidencia")
    else:
        index_text = evidence_section[1].split("\n### ", maxsplit=1)[0]
        for line in index_text.splitlines():
            cells = [cell.strip() for cell in line.strip().strip("|").split("|")]
            if cells and re.fullmatch(r"E\d+", cells[0]):
                defined_evidence.append(cells[0])

    duplicate_evidence = sorted(
        ref for ref, count in Counter(defined_evidence).items() if count > 1
    )
    if duplicate_evidence:
        errors.append("referencias de evidencia duplicadas: " + ", ".join(duplicate_evidence))
    defined_set = set(defined_evidence)
    used_set = {
        f"E{number}"
        for _feature_id, _state, evidence in entries
        for number in EVIDENCE_REF.findall(evidence)
    }
    missing_evidence = sorted(used_set - defined_set, key=lambda item: int(item[1:]))
    if missing_evidence:
        errors.append("referencias de evidencia sin definición: " + ", ".join(missing_evidence))

    result: dict[str, object] = {
        "total": len(ids),
        "modules": dict(sorted(module_counts.items())),
        "states": {state: state_counts[state] for state in ("I", "P", "N")},
        "evidence": len(defined_set),
    }
    return errors, result


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "path",
        nargs="?",
        type=Path,
        default=Path(__file__).resolve().parents[1] / "docs" / "ingicharla-87-audit-plan.md",
        help="ruta a ingicharla-87-audit-plan.md",
    )
    args = parser.parse_args(argv)
    try:
        markdown = args.path.read_text(encoding="utf-8")
    except OSError as error:
        print(f"ERROR: no se pudo leer {args.path}: {error}", file=sys.stderr)
        return 2

    errors, result = validate_audit_markdown(markdown)
    if errors:
        for error in errors:
            print(f"ERROR: {error}", file=sys.stderr)
        return 1

    states = result["states"]
    modules = result["modules"]
    module_text = ", ".join(f"M{key}={value}" for key, value in modules.items())
    print(
        f"Auditoría válida: {result['total']} IDs; "
        f"{states['I']} I / {states['P']} P / {states['N']} N; "
        f"{result['evidence']} evidencias; {module_text}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
