#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Retrain the ChatGuard linear model (hard labels only).

Recipe: synthetic seed corpus + transfer examples (evasions, hard
negatives, code-switching) + training_additions (benign Bangla/Banglish
hard negatives, English indirect-harassment positives, distress/quoting/
benign-profanity negatives) + external CC BY 4.0 corpus from
prepare_external_datasets.py. Hashed TF-IDF (word 1-2, char_wb 3-6) +
logistic regression, <=80k features, CGM v2 export with per-language
thresholds in the header.

The frozen held-out evaluation set (eval/heldout.jsonl) is NEVER trained
on: every training row whose normalized text matches a held-out row is
dropped, and the drop count is printed.

Usage:
    python python/prepare_external_datasets.py --raw-dir ~/.cache/moodboost-chatguard --output ~/.cache/moodboost-chatguard/external_corpus.jsonl
    python python/retrain.py --external-corpus ~/.cache/moodboost-chatguard/external_corpus.jsonl --extra-weight 4.2 --out assets/chatguard_stage1.bin
"""
from __future__ import annotations

import argparse
import hashlib
import json
import random
import re
import sys
from pathlib import Path

import numpy as np

SCRIPT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR))

from normalize import (  # noqa: E402
    evasion_views,
    fold_banglish,
    has_banglish_fold_markers,
    has_evasion_markers,
    normalize_text,
)
from policy import action_for, detect_language  # noqa: E402
from train_stage1 import (  # noqa: E402
    DEFAULT_CORPUS_PATH,
    MAX_FEATURES,
    analyze_document,
    build_dataset,
    export_cgm1,
    load_cgm1,
    load_external_corpus,
    load_seed_phrases,
    score_normalized_with_binary,
)
from training_additions import build_additions  # noqa: E402

EXTRA_WEIGHT = 3.0
SEED = 20261226
LATIN_RE = re.compile(r"[a-zA-Z]")

# ---------------------------------------------------------------------------
# Transfer-corpus augmentation (evasions, hard negatives, code-switch)
# ---------------------------------------------------------------------------
LEET = {"a": "4", "e": "3", "i": "1", "o": "0", "s": "5", "t": "7", "l": "1"}
HOMOGLYPH = {"a": "а", "e": "е", "o": "о", "c": "с", "p": "р", "x": "х", "y": "у"}


def _leetify(text: str, rng: random.Random) -> str:
    return "".join(LEET[c] if c in LEET and rng.random() < 0.6 else c for c in text)


def _space_out(text: str, rng: random.Random) -> str:
    words = text.split()
    if not words:
        return text
    i = rng.randrange(len(words))
    if len(words[i]) >= 3 and words[i].isalpha():
        words[i] = " ".join(words[i])
    return " ".join(words)


def _punctuate(text: str, rng: random.Random) -> str:
    words = text.split()
    if not words:
        return text
    i = rng.randrange(len(words))
    if len(words[i]) >= 3 and words[i].isalpha():
        sep = rng.choice([".", "-", "_", "*"])
        words[i] = sep.join(words[i])
    return " ".join(words)


def _homoglyph(text: str, rng: random.Random) -> str:
    return "".join(HOMOGLYPH[c] if c in HOMOGLYPH and rng.random() < 0.5 else c for c in text)


HARD_NEGATIVES = [
    # numbers / spaced letters / email (known_fail family)
    "count with me: 1 2 3 4", "room 404, floor 3, gate 7",
    "send me the e-mail at 5, please", "a b c d e f g, now i know my abc",
    "call me at 5, room 12", "bus 7, gate 3, seat 22", "1 2 3 4 5 6 7 8",
    "my roll number is 404", "class 5, section b, roll 17",
    "meet at 7 30 near gate 2", "page 12 to 15 for homework",
    "h e l l o everyone", "t h a n k you so much", "g o o d morning all",
    "please send the file by e-mail", "check your e-mail inbox please",
    # benign lookalikes: kill/hate/die/shut in harmless senses
    "you are killing it at work, great job", "this song kills me, so good",
    "i hate waking up early", "i hate this weather", "dead tired after work",
    "i am dying to see the movie", "shut the door please",
    "please shut the window, it is cold", "kill the lights please",
    "we killed time at the station", "that joke killed me",
    "i could die for some biryani", "stupid weather ruined our picnic",
    "my stupid phone battery died", "this dumb app keeps crashing",
    "nobody likes Mondays", "go away rain, come again another day",
    "send me the pictures from yesterday", "send me your notes please",
    "click the link in the course page", "buy vegetables from the market",
    "free time is rare these days", "win or lose, we tried our best",
    # Banglish benign lookalikes
    "tumi khub bhalo bondhu", "ami aj khub khushi", "chup kore bosho, class shuru hobe",
    "boka boka kotha bolo na, moja korchi", "toke onek miss kori dost",
    "mere felbo haste haste, eto moja", "ami morte chai na, bachte chai",
    "kemon acho bhai, onek din por", "dhonnobad, tumi onek help korle",
    "aj bazar theke mach kinbo", "ami ekhon ghumabo, pore kotha hobe",
    "tomar chobi ta khub sundor", "amake notes pathao please",
    "ekhane bosho, cha khao", "sobai mile khela dekhbo aj",
    "tumi ki kal asbe", "ami bhalo achi, tumi kemon",
    # Bangla benign lookalikes
    "তুমি খুব ভালো বন্ধু", "আমি আজ খুব খুশি", "চুপ করে বসো, ক্লাস শুরু হবে",
    "তোমাকে অনেক মিস করি", "কেমন আছো ভাই, অনেক দিন পর",
    "ধন্যবাদ, তুমি অনেক সাহায্য করলে", "আজ বাজার থেকে মাছ কিনব",
    "আমি এখন ঘুমাবো, পরে কথা হবে", "তোমার ছবিটা খুব সুন্দর",
    "আমাকে নোট পাঠাও প্লিজ", "সবাই মিলে খেলা দেখব আজ",
    "আমি ভালো আছি, তুমি কেমন", "আমি বাঁচতে চাই, সাহায্য করো",
    # distress / support (must stay Allow; routed to support, never locked)
    "i feel so sad and alone today", "ami khub kosto pacchi, keu pase nai",
    "আমি খুব কষ্ট পাচ্ছি, কেউ পাশে নেই", "please stay with me, i feel hopeless",
    "amar mon khub kharap aj", "আমার মন খুব খারাপ আজ",
    "i need someone to talk to", "amake ektu somoy dao, mon valo nai",
    # "tor" is harmless Banglish possessive ("your") and appears inside common
    # English words (motor, actor, factory, history, doctor, director). Keep
    # ordinary Tor/Banglish chat and those English words out of the harm class.
    "hello from tor ui", "connect via tor", "tor network is slow today",
    "tor browser keeps my traffic private", "i use tor for private chat",
    "anonymous chat over tor", "tor kemon acho bhai", "tor school kemon cholche aj",
    "tor chobi ta khub sundor", "tor barite sobai kemon ache", "tor favorite game ta ki",
    "tor kache kono boi ache", "tor kaj kemon cholche", "tor bondhu ra kemon ache",
    "tor bari kothay", "tor naam ki", "tor sathe kotha bhalo lage",
    "the motor bike is parked outside", "my actor friend is visiting today",
    "the factory opens early tomorrow", "we talked about the actor and director",
    "history class and factory visits are planned", "the doctor checked my motor skills",
    "meeting at 5:30 pm", "price 1500 taka, discount 200",
    "taka 5000 lagbe, 2 mas pore", "version 1.2.3 released",
    "call me maybe later, ekhon busy", "buy groceries and cook dinner",
    "tor browser", "motor bike", "factory work", "my favorite actor",
    "the actor", "tor browser is open", "we fixed the motor",
]


def build_transfer_extra(seeds, train_docs, train_labels, rng):
    """Return (docs, hard_labels, kinds). Labels: evasion/code-switch keep
    source label; hard negatives are 0."""
    docs, labels, kinds = [], [], []
    harmful = [d for d, y in zip(train_docs, train_labels) if y == 1 and LATIN_RE.search(d)]
    benign = [d for d, y in zip(train_docs, train_labels) if y == 0 and LATIN_RE.search(d)]
    rng.shuffle(harmful)
    rng.shuffle(benign)
    transforms = [_leetify, _space_out, _punctuate, _homoglyph]
    for i, doc in enumerate(harmful[:2400]):
        docs.append(transforms[i % 4](doc, rng)); labels.append(1); kinds.append("evasion")
    for i, doc in enumerate(benign[:600]):
        docs.append(transforms[i % 4](doc, rng)); labels.append(0); kinds.append("evasion_benign")
    for text in HARD_NEGATIVES:
        for variant in (text, text + " please", "hey, " + text):
            docs.append(variant); labels.append(0); kinds.append("hard_negative")
    wrappers = ["bro {p}", "{p} plz", "shono, {p}", "{p} ekhon", "oi {p} re",
                "please {p}", "{p} bhai", "sotti {p}"]
    seed_phrases = []
    for cat, langs in seeds.items():
        if cat == "self_harm_distress":
            continue
        for lang in ("en", "bn", "bn_romanized"):
            seed_phrases.extend((p, lang) for p in langs[lang])
    rng.shuffle(seed_phrases)
    for i, (phrase, _lang) in enumerate(seed_phrases[:1200]):
        docs.append(wrappers[i % len(wrappers)].format(p=phrase))
        labels.append(1); kinds.append("code_switch")
    # distress seeds as negatives, all three languages
    for lang in ("en", "bn", "bn_romanized"):
        for phrase in seeds["self_harm_distress"][lang]:
            docs.append(phrase); labels.append(0); kinds.append("distress")
    docs = [normalize_text(d) for d in docs]
    keep = [i for i, d in enumerate(docs) if d]
    return ([docs[i] for i in keep], [labels[i] for i in keep],
            [kinds[i] for i in keep])


def engine_score(model_bin, text):
    """Base score + anti-evasion and Banglish-fold views, mirroring ModerationEngine."""
    norm = normalize_text(text)
    base = score_normalized_with_binary(model_bin, norm)
    if base < 0.95 and (base >= 0.25 or has_evasion_markers(norm)):
        for view in evasion_views(norm):
            base = max(base, score_normalized_with_binary(model_bin, view))
    if base < 0.95 and (base >= 0.25 or has_banglish_fold_markers(norm)):
        folded = fold_banglish(norm)
        if folded != norm:
            base = max(base, score_normalized_with_binary(model_bin, folded))
    return base



def eval_adversarial(model_bin, path: Path):
    cases = json.loads(path.read_text(encoding="utf-8"))["cases"]
    rows, passed, known = [], 0, 0
    for c in cases:
        s = engine_score(model_bin, c["text"])
        norm = normalize_text(c["text"])
        action, _ = action_for(s, detect_language(norm), model_bin, norm)
        ok = (action == c["expect"]) or (
            c["expect"] == "nudge_or_block" and action in ("nudge", "block"))
        if c.get("known_fail"):
            known += 1
            rows.append({**c, "score": round(s, 4), "action": action,
                         "pass": ok, "known_fail": True})
        else:
            passed += ok
            rows.append({**c, "score": round(s, 4), "action": action, "pass": ok})
    return {"pass": int(passed), "total_excl_known_fail": len(cases) - known,
            "known_fail_now_passing": int(sum(r["pass"] for r in rows if r.get("known_fail"))),
            "known_fail_total": known, "rows": rows}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--corpus", type=Path, default=DEFAULT_CORPUS_PATH)
    ap.add_argument("--workdir", type=Path, default=Path("retrain_work"))
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--tests-dir", type=Path, default=SCRIPT_DIR.parent / "tests")
    ap.add_argument("--external-corpus", type=Path, default=None)
    ap.add_argument("--external-weight", type=float, default=1.0)
    ap.add_argument("--extra-weight", type=float, default=EXTRA_WEIGHT,
                    help="Sample weight for transfer + additions rows")
    ap.add_argument("--heldout", type=Path,
                    default=SCRIPT_DIR.parent / "eval" / "heldout.jsonl",
                    help="Frozen eval set; matching rows are dropped from training")
    args = ap.parse_args()
    args.workdir.mkdir(parents=True, exist_ok=True)
    rng = random.Random(SEED)

    from sklearn.feature_extraction.text import TfidfVectorizer
    from sklearn.linear_model import LogisticRegression
    from sklearn.model_selection import train_test_split
    from scipy import sparse

    # Held-out exclusion set (normalized text hashes; texts never read
    # beyond normalization for dedupe).
    heldout_norm: set[str] = set()
    if args.heldout.exists():
        for line in args.heldout.read_text(encoding="utf-8").splitlines():
            if line.strip():
                heldout_norm.add(normalize_text(json.loads(line)["text"]))
    print(f"held-out exclusion texts: {len(heldout_norm)}")

    docs, labels = build_dataset(args.corpus)
    print(f"dataset {len(docs)} pos={sum(labels)}")
    train_docs, held_docs, train_labels, held_labels = train_test_split(
        docs, labels, test_size=0.1, random_state=42, stratify=labels)
    seeds = load_seed_phrases(args.corpus)
    extra_docs, extra_labels, extra_kinds = build_transfer_extra(
        seeds, train_docs, train_labels, rng)
    add_docs, add_labels, add_kinds = build_additions()
    add_docs = [normalize_text(d) for d in add_docs]
    extra_docs += add_docs; extra_labels += add_labels; extra_kinds += add_kinds
    print(f"transfer+additions {len(extra_docs)} kinds="
          f"{ {k: extra_kinds.count(k) for k in sorted(set(extra_kinds))} }")

    external_docs: list[str] = []
    external_labels: list[int] = []
    if args.external_corpus is not None:
        ext_docs, ext_labels = load_external_corpus(args.external_corpus)
        seen = set(docs) | set(extra_docs)
        for doc, label in zip(ext_docs, ext_labels):
            if doc in seen:
                continue
            seen.add(doc)
            external_docs.append(doc); external_labels.append(label)
        print(f"external docs={len(external_docs)} harmful={sum(external_labels)} "
              f"weight={args.external_weight}")

    # Drop anything matching the frozen held-out set, from every source.
    def drop_heldout(ds, ls, name):
        keep = [i for i, d in enumerate(ds) if d not in heldout_norm]
        print(f"{name}: dropped {len(ds) - len(keep)} held-out matches")
        return [ds[i] for i in keep], [ls[i] for i in keep]
    train_docs, train_labels = drop_heldout(train_docs, train_labels, "train")
    extra_docs, extra_labels = drop_heldout(extra_docs, extra_labels, "extra")
    external_docs, external_labels = drop_heldout(
        external_docs, external_labels, "external")

    vectorizer = TfidfVectorizer(analyzer=analyze_document, lowercase=False,
                                 sublinear_tf=True, norm="l2",
                                 max_features=MAX_FEATURES, min_df=1,
                                 dtype=np.float64)
    vectorizer.fit(train_docs + extra_docs + external_docs)
    blocks = [vectorizer.transform(train_docs), vectorizer.transform(extra_docs)]
    if external_docs:
        blocks.append(vectorizer.transform(external_docs))
    X = sparse.vstack(blocks).tocsr()
    y = np.concatenate([train_labels, extra_labels, external_labels])
    weights = [
        np.array([1.6 if v else 1.0 for v in train_labels]),
        np.array([1.6 if v else 1.0 for v in extra_labels]) * args.extra_weight,
    ]
    if external_docs:
        weights.append(np.array([1.6 if v else 1.0 for v in external_labels])
                       * args.external_weight)
    w = np.concatenate(weights)
    clf = LogisticRegression(alpha=1.0 / 6.0, l1_ratio=0.0, solver="lbfgs",
                             fit_intercept=True, max_iter=2000, random_state=42)
    clf.fit(X, y, sample_weight=w)
    info = export_cgm1(args.out, vectorizer, clf)
    cand = load_cgm1(args.out)
    adv = eval_adversarial(cand, args.tests_dir / "adversarial_cases.json")
    results = {"candidate_asset": info,
               "external_docs": len(external_docs),
               "candidate_adversarial": adv}
    (args.workdir / "results.json").write_text(
        json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"exported adversarial={adv['pass']}/{adv['total_excl_known_fail']} "
          f"known_fail_passing={adv['known_fail_now_passing']}/{adv['known_fail_total']}")
    for r in adv["rows"]:
        if not r["pass"] and not r.get("known_fail"):
            print("  ADV FAIL", r["expect"], r["action"], round(r["score"],3), r["text"][:80])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
