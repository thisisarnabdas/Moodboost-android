#!/usr/bin/env python3
"""Sync canonical ChatGuard into a host project's moderation/ directory.

Usage:
  python3 scripts/sync_to_project.py --project /path/to/Moodboost [--dry-run] [--force]

Cross-platform (Windows/macOS/Linux), stdlib only.
Safety: a manifest (.chatguard-manifest.json) written into moderation/ records
the hash of every synced file. On re-sync, files whose current content differs
from the manifest were modified inside the host; sync refuses to overwrite
them unless --force is given. First sync (no manifest) reports every
diverging pre-existing file and also requires --force if any exist.
Only moderation/ is touched. Host code is never modified.
"""
import argparse, hashlib, json, re, shutil, subprocess, sys
from pathlib import Path

# Files/dirs synced into host moderation/. Presentation/eval material
# (report/, assets/stats/, eval/) stays in the canonical repo.
INCLUDE = [
    "CMakeLists.txt", "INTEGRATION.md", "README.md", "LICENSE", "COPYRIGHT",
    "THIRD_PARTY_NOTICES.md", "core", "qml", "tests", "python", "resources",
    "scripts", "assets/chatguard_stage1.bin",
]
MANIFEST = ".chatguard-manifest.json"
SKIP_NAMES = {"__pycache__", ".git", "build"}

def read_clean_bytes(p: Path) -> bytes:
    """Read a file with text line endings normalized to LF; keep binaries raw."""
    data = p.read_bytes()
    if p.suffix.lower() != ".bin":
        data = data.replace(b"\r\n", b"\n")
    return data

def sha(p: Path) -> str:
    return hashlib.sha256(read_clean_bytes(p)).hexdigest()

VERSION_RE = re.compile(r"^[0-9]+\.[0-9]$")
TAG_RE = re.compile(r"^v([0-9]+)\.([0-9])$")

def resolve_version(src: Path, override: str = "") -> str:
    """Return the ChatGuard version for this source tree.

    Explicit override wins (release CI). Otherwise the version comes from git
    tags: an exact tag on HEAD, or the next version in the release sequence
    when HEAD is ahead of the latest tag. This matches the release workflow
    so host builds never carry a manual or hard-coded version.
    """
    if override:
        if not VERSION_RE.fullmatch(override):
            raise ValueError(f"invalid ChatGuard version: {override!r}")
        return override
    if not (src / ".git").exists():
        return "0.0"

    def git(*args: str) -> str:
        result = subprocess.run(
            ["git", "-C", str(src), *args],
            capture_output=True, text=True, check=False)
        return result.stdout if result.returncode == 0 else ""

    def parse_tags(text: str) -> list[tuple[int, int]]:
        out = []
        for token in text.split():
            match = TAG_RE.fullmatch(token.strip())
            if match:
                out.append((int(match.group(1)), int(match.group(2))))
        return out

    head_tags = parse_tags(git("tag", "--points-at", "HEAD", "--list", "v*"))
    if head_tags:
        major, minor = max(head_tags)
        return f"{major}.{minor}"
    all_tags = parse_tags(git("tag", "--list", "v*"))
    if all_tags:
        major, minor = max(all_tags)
        if minor >= 9:
            return f"{major + 1}.0"
        return f"{major}.{minor + 1}"
    return "1.0"

# Android profile: core-only. No QML adapter (host architecture checker
# forbids QML shipping in the Android moderation core).
ANDROID_EXCLUDE = {"qml"}

def collect(src: Path, profile: str):
    out = {}
    for rel in INCLUDE:
        p = src / rel
        if not p.exists():
            continue
        if p.is_file():
            out[rel] = p
        else:
            for f in sorted(p.rglob("*")):
                rel = f.relative_to(src).as_posix()
                if profile == "android" and (
                        rel in ANDROID_EXCLUDE
                        or any(rel.startswith(e + "/") for e in ANDROID_EXCLUDE)):
                    continue
                if f.is_file() and not (set(f.parts) & SKIP_NAMES):
                    out[rel] = f
    return out

def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--project", required=True, help="host project root")
    ap.add_argument("--source", default=str(Path(__file__).resolve().parent.parent),
                    help="canonical ChatGuard tree (default: this script's tree)")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--profile", choices=["auto", "desktop", "android"],
                    default="auto",
                    help="auto: android if host has android/AndroidManifest.xml")
    ap.add_argument("--force", action="store_true",
                    help="overwrite host-modified/diverging files")
    ap.add_argument("--version", default="",
                    help="override ChatGuard version (default: derived from git tags)")
    a = ap.parse_args()
    src, proj = Path(a.source).resolve(), Path(a.project).resolve()
    dest = proj / "moderation"
    if not (src / "CMakeLists.txt").exists():
        print(f"ERROR: source {src} is not a ChatGuard tree"); return 2
    profile = a.profile
    if profile == "auto":
        profile = "android" if (proj / "android" / "AndroidManifest.xml").exists() else "desktop"
    print(f"profile: {profile}")
    files = collect(src, profile)
    old_manifest = {}
    mf = dest / MANIFEST
    if mf.exists():
        old_manifest = json.loads(mf.read_text()).get("files", {})

    added, changed, modified, unchanged = [], [], [], []
    for rel, f in files.items():
        d = dest / rel
        if not d.exists():
            added.append(rel)
        elif sha(d) == sha(f):
            unchanged.append(rel)
        elif rel in old_manifest and sha(d) == old_manifest[rel]:
            changed.append(rel)          # clean update from previous sync
        else:
            modified.append(rel)         # host-modified or first-sync divergence
    removed = [r for r in old_manifest if r not in files and (dest / r).exists()]
    # Stale: present in host moderation/ but not canonical and never synced
    # (e.g. pre-1.1.0 Stage 2 sources). Reported, not auto-deleted; the
    # integrator deletes them inside moderation/ after sync.
    stale = []
    if dest.exists():
        for f in sorted(dest.rglob("*")):
            if f.is_file() and not (set(f.parts) & SKIP_NAMES):
                rel = f.relative_to(dest).as_posix()
                if rel not in files and rel != MANIFEST and rel not in removed:
                    stale.append(rel)

    print(f"source: {src}\ndestination: {dest}")
    print(f"added={len(added)} updated={len(changed)} unchanged={len(unchanged)} "
          f"host-modified/diverging={len(modified)} removed={len(removed)} "
          f"stale={len(stale)}")
    for label, lst in [("ADD", added), ("UPDATE", changed),
                       ("HOST-MODIFIED", modified), ("REMOVE", removed),
                       ("STALE-DELETE-MANUALLY", stale)]:
        for r in lst:
            print(f"  {label} {r}")
    if modified and not a.force:
        print("REFUSING: host-modified/diverging files would be overwritten. "
              "Review them, port any real fix back to canonical ChatGuard, "
              "then re-run with --force.")
        return 1
    if a.dry_run:
        print("dry-run: nothing written"); return 0
    for rel, f in files.items():
        d = dest / rel
        d.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(f, d)
    for r in removed:
        (dest / r).unlink()
    version = resolve_version(src, a.version)
    mf.write_text(json.dumps(
        {"chatguard_version": version, "profile": profile,
         "files": {rel: sha(f) for rel, f in sorted(files.items())}},
        indent=2) + "\n")
    print(f"synced ChatGuard {version} -> {dest} ({len(files)} files)")
    return 0

if __name__ == "__main__":
    sys.exit(main())
