#!/usr/bin/env python3
"""Report or remove orphaned test/QA targets from the application build tree.

The app build is expected to have BUILD_TESTS=OFF; tests live in build_tests.
The script defaults to a dry run and never touches the app executable, app PDB,
build_tests, source files, or artifacts/.
"""

from __future__ import annotations

import argparse
import re
import shutil
import sys
from pathlib import Path


TARGET_PREFIXES = ("test_", "qa_")
TARGET_OUTPUT_SUFFIXES = {
    ".dll",
    ".exe",
    ".exp",
    ".ilk",
    ".lib",
    ".manifest",
    ".pdb",
}


def _tests_disabled(build_dir: Path) -> bool:
    cache = build_dir / "CMakeCache.txt"
    if not cache.is_file():
        raise ValueError(f"No existe la caché de CMake: {cache}")
    match = re.search(
        r"^BUILD_TESTS:[^=]+=([^\r\n]+)$",
        cache.read_text(encoding="utf-8", errors="replace"),
        re.MULTILINE,
    )
    if not match:
        raise ValueError("CMakeCache.txt no declara BUILD_TESTS; no se limpia nada")
    return match.group(1).strip().upper() in {"OFF", "FALSE", "0"}


def candidates_for(root: Path) -> list[Path]:
    build_dir = root / "build"
    if not _tests_disabled(build_dir):
        raise ValueError("La build principal no tiene BUILD_TESTS=OFF; no se limpia nada")

    candidates: set[Path] = set()
    for entry in build_dir.iterdir():
        if entry.is_dir() and entry.name.endswith(".dir") and entry.name.startswith(TARGET_PREFIXES):
            candidates.add(entry)

    for config in ("Debug", "Release"):
        output_dir = build_dir / config
        if not output_dir.is_dir():
            continue
        for entry in output_dir.iterdir():
            if (
                entry.is_file()
                and entry.name.startswith(TARGET_PREFIXES)
                and entry.suffix.lower() in TARGET_OUTPUT_SUFFIXES
            ):
                candidates.add(entry)

    resolved_build = build_dir.resolve()
    for candidate in candidates:
        if candidate.is_symlink():
            raise ValueError(f"No se procesan enlaces simbólicos: {candidate}")
        try:
            candidate.resolve().relative_to(resolved_build)
        except ValueError as exc:
            raise ValueError(f"Ruta fuera de build/: {candidate}") from exc

    return sorted(candidates, key=lambda path: path.as_posix().lower())


def apparent_size(path: Path) -> int:
    if path.is_file():
        return path.stat().st_size
    return sum(file.stat().st_size for file in path.rglob("*") if file.is_file())


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parents[1],
        help="raíz del repo (por defecto, la raíz de este script)",
    )
    parser.add_argument(
        "--apply",
        action="store_true",
        help="elimina los targets obsoletos listados; por defecto solo informa",
    )
    parser.add_argument("--verbose", action="store_true", help="lista cada ruta candidata")
    args = parser.parse_args(argv)

    root = args.root.resolve()
    try:
        candidates = candidates_for(root)
    except (OSError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2

    total = sum(apparent_size(path) for path in candidates)
    gib = total / (1024**3)
    action = "Se eliminarían" if args.apply else "Candidatos"
    print(f"{action}: {len(candidates)} rutas; {gib:.2f} GiB aparentes en build/.")
    if args.verbose:
        for path in candidates:
            print(path.relative_to(root).as_posix())

    if not args.apply:
        print("Simulación: no se modificó ningún archivo. Usa --apply para limpiar.")
        return 0

    removed = 0
    for path in candidates:
        if path.is_dir():
            shutil.rmtree(path)
        else:
            path.unlink()
        removed += 1

    print(f"Eliminadas: {removed} rutas; {gib:.2f} GiB aparentes recuperables.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
