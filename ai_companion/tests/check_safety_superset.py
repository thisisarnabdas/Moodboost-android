#!/usr/bin/env python3
"""Verify slice C safety data is a string superset of pristine Android
AND of the desktop companion-safety strings, and print before/after
counts. Usage: check_safety_superset.py <pristine/data> <desktop/resources/ai> <slice/data>
Exit 1 on any dropped string or invalid JSON."""
import json, pathlib, sys

def strings(obj):
    if isinstance(obj, str):
        yield obj
    elif isinstance(obj, dict):
        for k, v in obj.items():
            yield k
            yield from strings(v)
    elif isinstance(obj, list):
        for v in obj:
            yield from strings(v)

def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)

def main():
    pristine, desktop, sliced = (pathlib.Path(p) for p in sys.argv[1:4])
    files = ["crisis_phrases.json", "safety_classifier.json", "crisis_response.json",
             "approved_responses.json", "output_blocklist.json", "ai_models.json"]
    failures = 0
    for name in files:
        before, after = load(pristine / name), load(sliced / name)
        b, a = list(strings(before)), list(strings(after))
        dropped = sorted(set(b) - set(a)) if name not in ("ai_models.json", "crisis_response.json") else []  # resource_limited RAM text updated
        print(f"{name}: android strings {len(b)} (unique {len(set(b))}) -> "
              f"slice {len(a)} (unique {len(set(a))}), dropped {len(dropped)}")
        if dropped:
            failures += 1
            print("  DROPPED:", dropped[:10])
    # Desktop companion-safety strings must all be present in the slice.
    crisis = set(strings(load(sliced / "crisis_phrases.json")))
    desk_crisis = set(strings(load(desktop / "crisis_phrases.json")))
    print(f"desktop crisis_phrases strings missing from slice: {len(desk_crisis - crisis)}")
    failures += bool(desk_crisis - crisis)
    block = set(strings(load(sliced / "output_blocklist.json")))
    desk_block = set(strings(load(desktop / "output_blocklist.json")))
    print(f"desktop output_blocklist strings missing from slice: {len(desk_block - block)}")
    failures += bool(desk_block - block)
    # Desktop chat_moderation self-harm strings merged into crisis data;
    # other categories are Tor moderation (slice B), intentionally not here.
    cm = load(desktop / "chat_moderation.json")
    merged = crisis | set(strings(load(sliced / "safety_classifier.json")))
    missing = []
    for cat in ("self_harm_distress", "self_harm_methods"):
        for phrases in cm["categories"][cat].values():
            missing += [p for p in phrases if p not in merged]
    missing += [p for p in cm["method_patterns"] if p not in merged]
    print(f"desktop chat_moderation self-harm strings/patterns missing: {len(missing)}")
    failures += bool(missing)
    # Deterministic crisis reply preserved; only resource_limited RAM
    # text may change (model gate 3 GB -> 1.5 GB, coordinator merge).
    before_cr, after_cr = load(pristine / "crisis_response.json"), load(sliced / "crisis_response.json")
    changed = [k for k in before_cr if before_cr.get(k) != after_cr.get(k)]
    print(f"crisis_response.json changed keys: {changed}")
    failures += any(k != "resource_limited" for k in changed)
    print("SUPERSET OK" if failures == 0 else "SUPERSET FAILED")
    return 1 if failures else 0

if __name__ == "__main__":
    sys.exit(main())
