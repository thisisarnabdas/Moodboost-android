#!/usr/bin/env python3
"""Build the downloadable ChatGuard release bundle.

The zip contains a ready-to-drop moderation/ tree with a generated
.chatguard-manifest.json, so Moodboost desktop and Android can consume it
without any manual version edits.
"""
import argparse
import json
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import sync_to_project as sync


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True,
                    help="release version (major.minor)")
    ap.add_argument("--out-dir", default="dist",
                    help="output directory for the release zip")
    a = ap.parse_args()
    if not sync.VERSION_RE.fullmatch(a.version):
        print(f"invalid version: {a.version!r}", file=sys.stderr)
        return 2
    src = Path(__file__).resolve().parent.parent
    out_dir = Path(a.out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    files = sync.collect(src, "desktop")
    manifest = {
        "chatguard_version": a.version,
        "profile": "desktop",
        "files": {rel: sync.sha(path) for rel, path in sorted(files.items())},
    }
    out = out_dir / f"ChatGuard-{a.version}.zip"
    with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for rel, path in sorted(files.items()):
            zf.writestr(f"moderation/{rel}", sync.read_clean_bytes(path))
        zf.writestr("moderation/.chatguard-manifest.json",
                    json.dumps(manifest, indent=2) + "\n")
    print(f"wrote {out} ({len(files)} files)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
