#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline distillation: IndicBERT teacher -> ChatGuard Stage 1 student.

Teacher (offline only, never ships): frozen IndicBERT (ALBERT, base
ai4bharat/indic-bert) loaded from a public safetensors mirror, because the
canonical repo is gated and the other public mirror only ships a legacy
pickle checkpoint (loading that would execute untrusted code). A logistic
head is trained on frozen pooled embeddings.

Student (ships): identical to train_stage1.py -- hashed TF-IDF
(word 1-2, char_wb 3-6) + Logistic Regression, <=80k features, CGM1 export.

Soft-label approximation: student rows = all hard-labelled train docs
(weight 1) PLUS, for the teacher-labelled subset, each doc duplicated as a
positive row with weight LAMBDA*p_teacher and a negative row with weight
LAMBDA*(1-p_teacher). That is exact cross-entropy to the soft target for
that subset, combined with hard-label CE for the full corpus.

Languages in scope: Bangla script, Banglish, English (+ code-switched).
Embeddings are checkpointed to --workdir so reruns resume.

With --lambda-soft 0 the teacher is skipped and a hard-label retrain runs.
That path also accepts --external-corpus JSONL produced by
prepare_external_datasets.py; see THIRD_PARTY_NOTICES.md for the reproduction
command and dataset attribution.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import random
import re
import sys
import time
from pathlib import Path

import numpy as np

SCRIPT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR))

from normalize import evasion_views, has_evasion_markers, normalize_text  # noqa: E402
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

TEACHER_REPO = "IIIT-L/indic-bert-finetuned-code-mixed-DS"  # safetensors, base ai4bharat/indic-bert
LAMBDA_SOFT = 0.6
EXTRA_WEIGHT = 3.0
SEED = 20261226

BANGLISH_WORDS = {
    "ami", "tumi", "tui", "tomar", "amar", "kemon", "acho", "achi", "bhalo",
    "valo", "dhonnobad", "dhanyabad", "bhai", "dost", "bondhu", "ekta",
    "kotha", "shono", "sotti", "bolchi", "achha", "aj", "ekhon", "ekhoni",
    "jaldi", "plz", "re", "na", "ki", "kore", "korbo", "chai", "boka",
    "chup", "koro", "mere", "felbo", "khun", "kivabe", "atmahatya",
    "morte", "more", "jete", "chobi", "pathao", "kinun", "kino", "click",
    "korun", "tor", "toke", "tomake", "sathe", "hobe", "niye", "bhabchi",
    "dupure", "amra", "bolechi", "sobai", "mon", "diye", "kache", "ache",
    "yaar", "oi", "sun", "boli", "khabo", "jabo", "asbo", "dekha", "holo",
    "kemon", "keno", "kothay", "kokhon", "shob", "khub", "onek", "ektu",
    "pore", "age", "ghum", "khaoa", "basa", "bari", "rasta", "bazar",
}
BENGALI_RE = re.compile(r"[\u0980-\u09FF]")
LATIN_RE = re.compile(r"[a-zA-Z]")


def classify_language(text: str) -> str:
    bn = len(BENGALI_RE.findall(text))
    latin_tokens = re.findall(r"[a-z]+", text.lower())
    banglish_hits = sum(1 for t in latin_tokens if t in BANGLISH_WORDS)
    if bn and latin_tokens:
        return "code_switched"
    if bn:
        return "bangla"
    if latin_tokens and banglish_hits >= max(1, len(latin_tokens) // 3):
        return "banglish"
    if banglish_hits and len(latin_tokens) <= 4:
        return "banglish"
    return "english"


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


# ---------------------------------------------------------------------------
# Teacher embeddings (checkpointed)
# ---------------------------------------------------------------------------

def embed_docs(docs: list[str], workdir: Path, tag: str) -> np.ndarray:
    cache = workdir / f"emb_{tag}.npz"
    digest = hashlib.sha256("\n".join(docs).encode()).hexdigest()[:16]
    if cache.exists():
        z = np.load(cache)
        complete = bool(z["complete"]) if "complete" in z else False
        if (complete and str(z["digest"]) == digest
                and z["emb"].shape[0] == len(docs)
                and not np.any(np.linalg.norm(z["emb"], axis=1) == 0)):
            print(f"[{tag}] embeddings from cache {z['emb'].shape}")
            return z["emb"]
        print(f"[{tag}] ignoring incomplete/stale cache, re-embedding")
    import torch
    from transformers import AutoModel, AutoTokenizer

    torch.set_num_threads(4)
    tok = AutoTokenizer.from_pretrained(TEACHER_REPO)
    model = AutoModel.from_pretrained(TEACHER_REPO)
    model.eval()
    order = sorted(range(len(docs)), key=lambda i: len(docs[i]))
    emb = np.zeros((len(docs), 768), dtype=np.float32)
    bs = 128
    t0 = time.time()
    for start in range(0, len(order), bs):
        idx = order[start:start + bs]
        enc = tok([docs[i] for i in idx], padding=True, truncation=True,
                  max_length=48, return_tensors="pt")
        with torch.no_grad():
            out = model(**enc)
        hidden = out.last_hidden_state
        mask = enc["attention_mask"].unsqueeze(-1).float()
        pooled = (hidden * mask).sum(1) / mask.sum(1).clamp(min=1)
        emb[idx] = pooled.numpy()
        if start % (bs * 20) == 0:
            done = start + len(idx)
            rate = done / max(time.time() - t0, 1)
            print(f"[{tag}] {done}/{len(docs)} {rate:.0f} docs/s "
                  f"eta {(len(docs)-done)/max(rate,1):.0f}s", flush=True)
            np.savez_compressed(cache, emb=emb, digest=digest, complete=False)
    np.savez_compressed(cache, emb=emb, digest=digest, complete=True)
    print(f"[{tag}] embedded {len(docs)} in {time.time()-t0:.0f}s")
    return emb


# ---------------------------------------------------------------------------
# Metrics
# ---------------------------------------------------------------------------

def pr_at(scores, labels, thr):
    tp = sum(1 for s, y in zip(scores, labels) if s >= thr and y == 1)
    fp = sum(1 for s, y in zip(scores, labels) if s >= thr and y == 0)
    fn = sum(1 for s, y in zip(scores, labels) if s < thr and y == 1)
    tn = sum(1 for s, y in zip(scores, labels) if s < thr and y == 0)
    prec = tp / (tp + fp) if tp + fp else 0.0
    rec = tp / (tp + fn) if tp + fn else 0.0
    return {"thr": thr, "tp": tp, "fp": fp, "fn": fn, "tn": tn,
            "precision": round(prec, 4), "recall": round(rec, 4)}


def metrics_block(scores, labels, docs):
    out = {"n": len(labels), "pos": int(sum(labels)),
           "at_0.45": pr_at(scores, labels, 0.45),
           "at_0.85": pr_at(scores, labels, 0.85)}
    langs = {}
    for lang in ("bangla", "banglish", "english", "code_switched"):
        idx = [i for i, d in enumerate(docs) if classify_language(d) == lang]
        if idx:
            langs[lang] = {"n": len(idx), "pos": int(sum(labels[i] for i in idx)),
                           "at_0.45": pr_at([scores[i] for i in idx],
                                            [labels[i] for i in idx], 0.45),
                           "at_0.85": pr_at([scores[i] for i in idx],
                                            [labels[i] for i in idx], 0.85)}
    out["per_language"] = langs
    return out


def engine_score(model_bin, text):
    """Base score + anti-evasion views, mirroring ModerationEngine."""
    norm = normalize_text(text)
    base = score_normalized_with_binary(model_bin, norm)
    if base < 0.85 and (base >= 0.30 or has_evasion_markers(norm)):
        for view in evasion_views(norm):
            base = max(base, score_normalized_with_binary(model_bin, view))
    return base


def eval_adversarial(model_bin, path: Path):
    cases = json.loads(path.read_text(encoding="utf-8"))["cases"]
    rows, passed, known = [], 0, 0
    for c in cases:
        s = engine_score(model_bin, c["text"])
        action = "block" if s >= 0.85 else "nudge" if s >= 0.45 else "allow"
        ok = (action == c["expect"]) or (
            c["expect"] == "nudge_or_block" and action in ("nudge", "block"))
        if c.get("known_fail"):
            known += 1
            rows.append({**c, "score": round(s, 4), "action": action,
                         "pass": ok, "known_fail": True})
        else:
            passed += ok
            rows.append({**c, "score": round(s, 4), "action": action, "pass": ok})
    total = len(cases) - known
    return {"pass": int(passed), "total_excl_known_fail": total,
            "known_fail_now_passing": int(sum(r["pass"] for r in rows if r.get("known_fail"))),
            "known_fail_total": known, "rows": rows}


def eval_golden(model_bin, path: Path):
    cases = json.loads(path.read_text(encoding="utf-8"))["cases"]
    agree = 0
    for c in cases:
        s = engine_score(model_bin, c["text"])
        action = "Block" if s >= 0.85 else "Nudge" if s >= 0.45 else "Allow"
        agree += action == c["action"]
    return {"action_agreement": int(agree), "total": len(cases)}


# ---------------------------------------------------------------------------

def main() -> int:
    global LAMBDA_SOFT
    ap = argparse.ArgumentParser()
    ap.add_argument("--corpus", type=Path, default=DEFAULT_CORPUS_PATH)
    ap.add_argument("--workdir", type=Path, default=Path("distill_work"))
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--shipped", type=Path, required=True)
    ap.add_argument("--tests-dir", type=Path, required=True)
    ap.add_argument("--lambda-soft", type=float, default=LAMBDA_SOFT,
                    help="teacher soft-label weight; 0 = hard-label retrain "
                         "only (no teacher download/embedding needed)")
    ap.add_argument("--external-corpus", type=Path, default=None,
                    help="Optional JSONL from prepare_external_datasets.py "
                         "(requires --lambda-soft 0)")
    ap.add_argument("--external-weight", type=float, default=1.0,
                    help="Sample weight for external-corpus rows")
    ap.add_argument("--extra-weight", type=float, default=EXTRA_WEIGHT,
                    help="Sample weight for transfer-corpus rows (lambda0 path)")
    ap.add_argument("--teacher-train-n", type=int, default=10000)
    ap.add_argument("--heldout-n", type=int, default=2000)
    args = ap.parse_args()
    args.workdir.mkdir(parents=True, exist_ok=True)
    rng = random.Random(SEED)

    from sklearn.feature_extraction.text import TfidfVectorizer
    from sklearn.linear_model import LogisticRegression
    from sklearn.model_selection import train_test_split
    from scipy import sparse

    docs, labels = build_dataset(args.corpus)
    print(f"dataset {len(docs)} pos={sum(labels)}")
    train_docs, held_docs, train_labels, held_labels = train_test_split(
        docs, labels, test_size=0.1, random_state=42, stratify=labels)
    # Teacher subsets (stratified, deterministic)
    idx = list(range(len(train_docs))); rng.shuffle(idx)
    pos = [i for i in idx if train_labels[i] == 1]
    neg = [i for i in idx if train_labels[i] == 0]
    half = args.teacher_train_n // 2
    t_idx = sorted(pos[:half] + neg[:half])
    h_idx = list(range(len(held_docs))); rng.shuffle(h_idx)
    h_pos = [i for i in h_idx if held_labels[i] == 1]
    h_neg = [i for i in h_idx if held_labels[i] == 0]
    hh = args.heldout_n // 2
    held_idx = sorted(h_pos[:hh] + h_neg[:hh])

    seeds = load_seed_phrases(args.corpus)
    extra_docs, extra_labels, extra_kinds = build_transfer_extra(
        seeds, train_docs, train_labels, rng)
    print(f"transfer extra {len(extra_docs)} kinds="
          f"{ {k: extra_kinds.count(k) for k in set(extra_kinds)} }")

    teacher_train_docs = [train_docs[i] for i in t_idx]
    teacher_train_labels = [train_labels[i] for i in t_idx]
    held_sub_docs = [held_docs[i] for i in held_idx]
    held_sub_labels = [held_labels[i] for i in held_idx]

    LAMBDA_SOFT = args.lambda_soft
    if LAMBDA_SOFT == 0:
        # Hard-label retrain: identical corpus/weights, teacher skipped.
        shipped = load_cgm1(args.shipped)
        shipped_held = [engine_score(shipped, d) for d in held_sub_docs]
        external_docs: list[str] = []
        external_labels: list[int] = []
        if args.external_corpus is not None:
            ext_docs, ext_labels = load_external_corpus(args.external_corpus)
            seen = set(train_docs) | set(extra_docs)
            for doc, label in zip(ext_docs, ext_labels):
                if doc in seen:
                    continue
                seen.add(doc)
                external_docs.append(doc)
                external_labels.append(label)
            print(f"external docs={len(external_docs)} "
                  f"harmful={sum(external_labels)} weight={args.external_weight}")
        from sklearn.feature_extraction.text import TfidfVectorizer as _TV
        from sklearn.linear_model import LogisticRegression as _LR
        from scipy import sparse as _sp
        vectorizer = _TV(analyzer=analyze_document, lowercase=False,
                         sublinear_tf=True, norm="l2",
                         max_features=MAX_FEATURES, min_df=1, dtype=np.float64)
        vectorizer.fit(train_docs + extra_docs + external_docs)
        blocks = [vectorizer.transform(train_docs), vectorizer.transform(extra_docs)]
        if external_docs:
            blocks.append(vectorizer.transform(external_docs))
        X = _sp.vstack(blocks).tocsr()
        y = np.concatenate([train_labels, extra_labels, external_labels])
        weights = [
            np.array([1.6 if v else 1.0 for v in train_labels]),
            np.array([1.6 if v else 1.0 for v in extra_labels]) * args.extra_weight,
        ]
        if external_docs:
            weights.append(
                np.array([1.6 if v else 1.0 for v in external_labels])
                * args.external_weight)
        w = np.concatenate(weights)
        clf = _LR(alpha=1.0 / 6.0, l1_ratio=0.0, solver="lbfgs",
                  fit_intercept=True, max_iter=2000, random_state=42)
        clf.fit(X, y, sample_weight=w)
        info = export_cgm1(args.out, vectorizer, clf)
        cand = load_cgm1(args.out)
        results = {
            "lambda_soft": 0,
            "external_docs": len(external_docs),
            "external_harmful": int(sum(external_labels)),
            "external_weight": args.external_weight,
            "candidate_heldout": metrics_block(
                [engine_score(cand, d) for d in held_sub_docs],
                held_sub_labels, held_sub_docs),
            "shipped_heldout": metrics_block(shipped_held, held_sub_labels,
                                             held_sub_docs),
            "candidate_adversarial": eval_adversarial(
                cand, args.tests_dir / "adversarial_cases.json"),
            "candidate_golden": eval_golden(
                cand, args.tests_dir / "stage1_golden.json"),
            "candidate_asset": info,
        }
        (args.workdir / "results_lambda0.json").write_text(
            json.dumps(results, indent=2, ensure_ascii=False), encoding="utf-8")
        adv = results["candidate_adversarial"]
        golden = results["candidate_golden"]
        print(f"lambda0 exported adversarial={adv['pass']}/{adv['total_excl_known_fail']} "
              f"known_fail_passing={adv['known_fail_now_passing']}/{adv['known_fail_total']} "
              f"golden_agreement={golden['action_agreement']}/{golden['total']}")
        return 0
    if args.external_corpus is not None:
        raise SystemExit("--external-corpus is only supported with --lambda-soft 0")
    emb_train = embed_docs(teacher_train_docs, args.workdir, "teacher_train")
    emb_held = embed_docs(held_sub_docs, args.workdir, "heldout")
    emb_extra = embed_docs(extra_docs, args.workdir, "extra")

    # MLP head on standardized frozen embeddings: a linear head underfits
    # ALBERT geometry (held-out P/R@0.45 0.921/0.980 vs MLP 0.953/0.986).
    from sklearn.neural_network import MLPClassifier
    from sklearn.preprocessing import StandardScaler
    scaler = StandardScaler().fit(emb_train)
    head = MLPClassifier(hidden_layer_sizes=(128,), alpha=1.0, max_iter=60,
                         random_state=1)
    head.fit(scaler.transform(emb_train), teacher_train_labels)
    teacher_held_scores = head.predict_proba(scaler.transform(emb_held))[:, 1].tolist()
    teacher_extra_p = head.predict_proba(scaler.transform(emb_extra))[:, 1]
    teacher_train_p = head.predict_proba(scaler.transform(emb_train))[:, 1]
    print("teacher heldout", pr_at(teacher_held_scores, held_sub_labels, 0.45),
          pr_at(teacher_held_scores, held_sub_labels, 0.85))

    shipped = load_cgm1(args.shipped)
    shipped_held = [engine_score(shipped, d) for d in held_sub_docs]

    # ---- Student ----
    vectorizer = TfidfVectorizer(analyzer=analyze_document, lowercase=False,
                                 sublinear_tf=True, norm="l2",
                                 max_features=MAX_FEATURES, min_df=1,
                                 dtype=np.float64)
    # Fit vocabulary on train + extra (never held-out)
    vectorizer.fit(train_docs + extra_docs)
    X_train = vectorizer.transform(train_docs)
    X_extra = vectorizer.transform(extra_docs)
    X_soft = vectorizer.transform(teacher_train_docs)
    print(f"vocab {len(vectorizer.vocabulary_)}")

    def soft_rows(X, p):
        X2 = sparse.vstack([X, X]).tocsr()
        y = np.concatenate([np.ones(X.shape[0]), np.zeros(X.shape[0])])
        w = np.concatenate([LAMBDA_SOFT * p * 1.6, LAMBDA_SOFT * (1 - p)])
        return X2, y, w

    Xs1, ys1, ws1 = soft_rows(X_soft, teacher_train_p)
    Xs2, ys2, ws2 = soft_rows(X_extra, teacher_extra_p)
    X = sparse.vstack([X_train, X_extra, Xs1, Xs2]).tocsr()
    y = np.concatenate([train_labels, extra_labels, ys1, ys2])
    w = np.concatenate([
        np.array([1.6 if v else 1.0 for v in train_labels]),
        np.array([1.6 if v else 1.0 for v in extra_labels]) * EXTRA_WEIGHT,
        ws1, ws2])
    print(f"student matrix {X.shape}")
    clf = LogisticRegression(alpha=1.0 / 6.0, l1_ratio=0.0, solver="lbfgs",
                             fit_intercept=True, max_iter=2000, random_state=42)
    clf.fit(X, y, sample_weight=w)
    info = export_cgm1(args.out, vectorizer, clf)
    print("exported", info)

    cand = load_cgm1(args.out)
    cand_held = [engine_score(cand, d) for d in held_sub_docs]
    results = {
        "teacher_repo": TEACHER_REPO,
        "dataset": {"total": len(docs), "pos": int(sum(labels)),
                    "train": len(train_docs), "heldout_full": len(held_docs),
                    "teacher_train": len(teacher_train_docs),
                    "heldout_eval": len(held_sub_docs),
                    "transfer_extra": len(extra_docs),
                    "extra_kinds": {k: extra_kinds.count(k) for k in set(extra_kinds)}},
        "teacher_heldout": metrics_block(teacher_held_scores, held_sub_labels, held_sub_docs),
        "shipped_heldout": metrics_block(shipped_held, held_sub_labels, held_sub_docs),
        "candidate_heldout": metrics_block(cand_held, held_sub_labels, held_sub_docs),
        "shipped_adversarial": eval_adversarial(shipped, args.tests_dir / "adversarial_cases.json"),
        "candidate_adversarial": eval_adversarial(cand, args.tests_dir / "adversarial_cases.json"),
        "shipped_golden": eval_golden(shipped, args.tests_dir / "stage1_golden.json"),
        "candidate_golden": eval_golden(cand, args.tests_dir / "stage1_golden.json"),
        "candidate_asset": info,
        "shipped_asset_bytes": args.shipped.stat().st_size,
    }
    (args.workdir / "results.json").write_text(json.dumps(results, indent=2, ensure_ascii=False))
    print(json.dumps({k: v for k, v in results.items()
                      if not k.endswith("adversarial")}, indent=2)[:4000])
    for name in ("shipped_adversarial", "candidate_adversarial"):
        r = results[name]
        print(name, r["pass"], "/", r["total_excl_known_fail"],
              "known_fail passing", r["known_fail_now_passing"], "/", r["known_fail_total"])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
