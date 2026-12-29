#!/usr/bin/env python3
"""Verify Android UI files are byte-identical to ui-hashes-before.txt.

Stdlib only. Manifest format: sha256sum lines "<hex>  ./relative/path"
(36 files: 24 qml/*.qml + qml/assets/app_logo.png + launcher + 10 docs
screenshots). PLAN.md: QML must stay byte-identical; any non-visual wiring
change must be listed explicitly -- pass those paths via --allow (repeatable)
and they are reported as ALLOWED-DIFF, not silently passed.

Usage:
  check_ui_hashes.py --tree patched/ --manifest ui-hashes-before.txt
                     [--allow qml/Main.qml ...] [--qml-only]
Exit 0 = identical (modulo --allow); 1 = diff/missing/extra-qml.
Extra .qml files not in the manifest are failures (new UI surface);
extra non-qml files are ignored (slices add backend/assets).
"""
import argparse
import hashlib
import sys
from pathlib import Path


def load_manifest(path: Path):
    entries = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        digest, _, rel = line.partition("  ")
        if not rel:
            digest, _, rel = line.partition(" ")
        rel = rel.strip().lstrip("*")
        if rel.startswith("./"):
            rel = rel[2:]
        entries[rel] = digest.strip()
    return entries


def sha256(path: Path):
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tree", required=True, type=Path)
    ap.add_argument("--manifest", required=True, type=Path)
    ap.add_argument("--allow", action="append", default=[],
                    help="relative path with an approved non-visual diff")
    ap.add_argument("--qml-only", action="store_true",
                    help="only check qml/** entries (skip screenshots/launcher)")
    args = ap.parse_args()

    manifest = load_manifest(args.manifest)
    if args.qml_only:
        manifest = {k: v for k, v in manifest.items() if k.startswith("qml/")}
    allow = set(args.allow)
    failures = []
    for rel, want in sorted(manifest.items()):
        target = args.tree / rel
        if not target.is_file():
            failures.append(f"MISSING {rel}")
            print(f"FAIL MISSING {rel}")
            continue
        got = sha256(target)
        if got == want:
            print(f"ok   {rel}")
        elif rel in allow:
            print(f"ALLOWED-DIFF {rel} (manifest {want[:12]}.. tree {got[:12]}..)")
        else:
            failures.append(f"DIFF {rel}")
            print(f"FAIL DIFF {rel} (manifest {want[:12]}.. tree {got[:12]}..)")
    # New QML surface = UI change, even if every old file is untouched.
    for p in sorted((args.tree / "qml").rglob("*.qml")) if (args.tree / "qml").is_dir() else []:
        rel = p.relative_to(args.tree).as_posix()
        if rel not in manifest and not args.qml_only or \
                (args.qml_only and rel not in manifest):
            failures.append(f"EXTRA-QML {rel}")
            print(f"FAIL EXTRA-QML {rel} (not in manifest)")
    print(f"-- {len(manifest)} manifest entries, {len(failures)} failure(s), "
          f"{len(allow)} allowed diff(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
