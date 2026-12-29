#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Assert a tree carries the desktop==Android JWE interoperability contract.

The vault format is desktop's, exactly (2026-12-27 rewrite, no
migration): one file `moodboost.jwe`, flattened JWE JSON serialization,
PBES2-HS512+A256KW key management, A256GCM content encryption, PBKDF2
iterations default 600000 / accepted 300000..1000000 (enforced in both
JweVault and the cjose build policy), zlib-compressed JSON payload
(QtCore qCompress), UI prefs in the authenticated protected header.
Backup/export is a copy of the same .jwe file. Chat history is not
persisted.

Stdlib only. Searches src/**, cmake/**, moderation/**, ai_companion/**,
data/** for the relevant constants instead of assuming one layout, so
it runs against the desktop tree and the Android tree alike:

  check_interop_constants.py TREE [TREE ...]   # each tree vs contract
Exit 0 = all extracted constants match; 1 = mismatch/missing (printed).
"""
import argparse
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

CONTRACT = {
    "vault_filename": "moodboost.jwe",
    "key_algorithm": "PBES2-HS512+A256KW",
    "content_encryption": "A256GCM",
    "pbkdf2_default_iterations": 600000,
    "pbkdf2_min_iterations": 300000,
    "pbkdf2_max_iterations": 1000000,
    "text_scale_min": 85,
    "text_scale_max": 150,
    "companion_model_size": 174149042,          # MNN-Pocket-0.3B INT4 total (desktop)
    "companion_model_sha256":
        "c9e0f2950718c057aeb2c20e5b8dd669cd02477c6c355b46d153256a312a248d",  # llm.mnn.weight
}
# ChatGuard CGM v2 per-language policy thresholds (nudge, block) stored in the
# model header, indexed by Language: English, Bangla, Banglish. The expected
# model size/SHA-256 are not hardcoded here; they are read from the synced
# moderation/core/ChatGuardVersion.h so future model syncs stay green.
CHATGUARD_LANGUAGES = ("English", "Bangla", "Banglish")
CHATGUARD_THRESHOLDS = {
    "English": (0.35, 0.65),
    "Bangla": (0.50, 0.80),
    "Banglish": (0.50, 0.85),
}
CHATGUARD_VERSION_HEADER = "moderation/core/ChatGuardVersion.h"
# cjose compile-time PBES2 policy in cmake/MoodboostDependencies.cmake
# must agree with JweVault's constants (defense in depth, desktop parity).
CJOSE_POLICY = {
    "CJOSE_JWE_PBES2_MIN_ITERATIONS": 300000,
    "CJOSE_JWE_PBES2_MIN_ACCEPTED_ITERATIONS": 300000,
    "CJOSE_JWE_PBES2_DEFAULT_ITERATIONS": 600000,
    "CJOSE_JWE_PBES2_MAX_ITERATIONS": 1000000,
}
# Desktop repository set (src/data/repositories/); Android mb_data must
# carry exactly these -- no chat-history repository (session only).
REPOSITORIES = {
    "Mood", "Task", "Gratitude", "GameStats", "Achievement", "Content",
    "Feedback", "Settings",
}


def read_tree(root: Path):
    texts, files = {}, []
    for p in sorted(root.rglob("*")):
        if not p.is_file() or "third_party" in p.parts:
            continue
        if any(part.startswith("build") for part in p.parts):
            continue
        files.append(p.relative_to(root).as_posix())
        if p.suffix in {".cpp", ".h", ".hpp", ".json", ".qml", ".txt",
                        ".cmake"} or p.name == "CMakeLists.txt":
            try:
                texts[p.relative_to(root).as_posix()] = p.read_text(
                    encoding="utf-8", errors="replace")
            except OSError:
                pass
    return texts, files


def extract(root: Path):
    texts, files = read_tree(root)
    blob = "\n".join(texts.values())
    out = {}

    def grab(key, patterns, cast=int):
        for pat in patterns:
            for name, text in texts.items():
                m = re.search(pat, text)
                if m:
                    out[key] = (cast(m.group(1)), name)
                    return
        out[key] = (None, None)

    out["vault_filename"] = (
        "moodboost.jwe" if '"moodboost.jwe"' in blob else None, None)
    grab("key_algorithm", [r'kKeyAlgorithm\s*=\s*"([^"]+)"'], str)
    grab("content_encryption", [r'kContentEncryption\s*=\s*"([^"]+)"'], str)
    grab("pbkdf2_default_iterations", [r"kDefaultIterations\s*=\s*(\d+)"])
    grab("pbkdf2_min_iterations", [r"kMinIterations\s*=\s*(\d+)"])
    grab("pbkdf2_max_iterations", [r"kMaxIterations\s*=\s*(\d+)"])
    grab("text_scale_min",
         [r"clamp\([^,]*textScale[^,]*,\s*(\d+)\s*,\s*\d+\)"])
    grab("text_scale_max",
         [r"clamp\([^,]*textScale[^,]*,\s*\d+\s*,\s*(\d+)\)"])
    out["zlib_payload"] = (
        bool(re.search(r"\bqCompress\s*\(", blob))
        and bool(re.search(r"\bqUncompress\s*\(", blob)), None)
    out["cjose_policy"] = ({
        var: (int(m.group(1)) if (m := re.search(
            rf"set\({var}\s+(\d+)", blob)) else None)
        for var in CJOSE_POLICY}, None)
    repos = {Path(f).stem.removesuffix("Repository")
             for f in files
             if "/repositories/" in f and f.endswith("Repository.h")}
    out["repositories"] = (sorted(repos), None)
    # Pre-JWE flat storage units must be gone (Android layout; desktop
    # never had them at src/ top level).
    out["legacy_flat_storage"] = (
        sorted(f for f in files
               if re.fullmatch(r"src/(Database|Vault)\.(h|cpp)", f)), None)

    size, sha = None, None
    for name, text in texts.items():
        if name.endswith(("ai_models.json", "models.json")):
            try:
                prof = json.loads(text)["profiles"][0]
                size = prof.get("size_bytes") or prof.get("total_size")
                sha = prof.get("sha256") or next(
                    (f.get("sha256") for f in prof.get("files", [])
                     if f.get("name") == "llm.mnn.weight"), None)
            except (ValueError, KeyError, IndexError):
                pass
    if size is None:
        m = re.search(r"COMPANION_ASSET_SIZE\s+(\d+)", blob)
        size = int(m.group(1)) if m else None
        m = re.search(r'COMPANION_ASSET_SHA256\s+"([0-9a-f]{64})"', blob)
        sha = m.group(1) if m else None
    out["companion_model_size"] = (size, None)
    out["companion_model_sha256"] = (sha, None)

    asset = [f for f in files if f.endswith("chatguard_stage1.bin")]
    asset_rel = asset[0] if asset else None
    raw = (root / asset_rel).read_bytes() if asset_rel else b""
    out["chatguard_asset_bytes"] = (len(raw) if raw else None, asset_rel)
    out["chatguard_asset_sha256"] = (
        hashlib.sha256(raw).hexdigest() if raw else None, asset_rel)

    # Expected ChatGuard model identity comes from the synced version header.
    version_text = texts.get(CHATGUARD_VERSION_HEADER, "")
    m = re.search(r"#define\s+CHATGUARD_MODEL_SIZE_BYTES\s+(\d+)",
                  version_text)
    out["chatguard_declared_bytes"] = (
        int(m.group(1)) if m else None, CHATGUARD_VERSION_HEADER)
    m = re.search(
        r'#define\s+CHATGUARD_MODEL_SHA256\s*(?:\\\s*\n\s*)?"([0-9a-fA-F]{64})"',
        version_text)
    out["chatguard_declared_sha256"] = (
        m.group(1).lower() if m else None, CHATGUARD_VERSION_HEADER)

    # Per-language thresholds live in the CGM v2 64-byte model header
    # (six little-endian float32 values at offset 32).
    thresholds, error = None, None
    if len(raw) < 64 or raw[:4] != b"CGM1" or struct.unpack_from("<HH", raw, 4) != (2, 64):
        error = "not a CGM v2/64-byte-header model"
    else:
        values = struct.unpack_from("<6f", raw, 32)
        thresholds = {
            lang: (values[2 * i], values[2 * i + 1])
            for i, lang in enumerate(CHATGUARD_LANGUAGES)
        }
    out["chatguard_thresholds"] = (thresholds, error)
    return out


def check(root: Path):
    got = extract(root)
    failures = []
    for key, want in CONTRACT.items():
        val, where = got.get(key, (None, None))
        ok = (val == want) or (isinstance(want, float) and val is not None
                               and abs(val - want) < 1e-9)
        line = f"{key}: got {val!r} want {want!r}" + (f" ({where})" if where else "")
        print(f"  {'ok  ' if ok else 'FAIL'} {line}")
        if not ok:
            failures.append(line)

    declared_bytes, declared_bytes_where = got["chatguard_declared_bytes"]
    actual_bytes, asset_where = got["chatguard_asset_bytes"]
    ok = declared_bytes is not None and actual_bytes == declared_bytes
    line = (f"chatguard_asset_bytes: got {actual_bytes!r} want {declared_bytes!r}"
            + (f" ({declared_bytes_where})" if declared_bytes_where else ""))
    print(f"  {'ok  ' if ok else 'FAIL'} {line}")
    if not ok:
        failures.append(line)

    declared_sha, declared_sha_where = got["chatguard_declared_sha256"]
    actual_sha, _ = got["chatguard_asset_sha256"]
    ok = declared_sha is not None and actual_sha == declared_sha
    line = (f"chatguard_model_sha256: got {actual_sha!r} want {declared_sha!r}"
            + (f" ({declared_sha_where})" if declared_sha_where else ""))
    print(f"  {'ok  ' if ok else 'FAIL'} {line}")
    if not ok:
        failures.append(line)

    thresholds, threshold_error = got["chatguard_thresholds"]
    if thresholds is None:
        line = f"chatguard_thresholds: model header unreadable ({threshold_error})"
        print(f"  FAIL {line}")
        failures.append(line)
    else:
        for lang, (want_nudge, want_block) in CHATGUARD_THRESHOLDS.items():
            got_nudge, got_block = thresholds[lang]
            ok = (abs(got_nudge - want_nudge) < 1e-6
                  and abs(got_block - want_block) < 1e-6)
            line = (f"chatguard_threshold_{lang.lower()}: got "
                    f"{got_nudge:.2f}/{got_block:.2f} want "
                    f"{want_nudge:.2f}/{want_block:.2f} ({asset_where} header)")
            print(f"  {'ok  ' if ok else 'FAIL'} {line}")
            if not ok:
                failures.append(line)

    if got["zlib_payload"][0]:
        print("  ok   zlib_payload: qCompress/qUncompress present")
    else:
        failures.append("zlib_payload: qCompress/qUncompress not found")
        print("  FAIL zlib_payload: qCompress/qUncompress not found")
    policy = got["cjose_policy"][0]
    if policy == CJOSE_POLICY:
        print("  ok   cjose PBES2 policy matches JweVault constants")
    else:
        failures.append(f"cjose_policy: got {policy} want {CJOSE_POLICY}")
        print(f"  FAIL cjose_policy: got {policy} want {CJOSE_POLICY}")
    repos = set(got["repositories"][0])
    if repos == REPOSITORIES:
        print(f"  ok   repositories: {len(repos)}/{len(REPOSITORIES)} desktop set")
    else:
        failures.append(
            f"repositories: missing={sorted(REPOSITORIES - repos)} "
            f"extra={sorted(repos - REPOSITORIES)}")
        print(f"  FAIL repositories: missing={sorted(REPOSITORIES - repos)} "
              f"extra={sorted(repos - REPOSITORIES)}")
    legacy = got["legacy_flat_storage"][0]
    if legacy:
        failures.append(f"legacy flat storage present: {legacy}")
        print(f"  FAIL legacy flat storage present: {legacy}")
    else:
        print("  ok   legacy flat storage: absent")
    return failures


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("trees", nargs="+", type=Path)
    args = ap.parse_args()
    bad = 0
    for tree in args.trees:
        print(f"== {tree}")
        failures = check(tree)
        print(f"-- {tree}: {len(failures)} failure(s)")
        bad += len(failures)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
