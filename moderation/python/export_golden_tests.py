#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Export normalization and Stage 1 golden vectors from the Python reference.

Run from anywhere:
    python moderation/python/export_golden_tests.py
The C++ tst_moderation suite compares Normalizer and Stage1LinearModel /
ModerationEngine against these files.
"""

from __future__ import annotations

import argparse
import json
import sys
import warnings
from pathlib import Path
from typing import Sequence

warnings.filterwarnings("error", category=DeprecationWarning)
warnings.filterwarnings("error", category=FutureWarning)

SCRIPT_DIR = Path(__file__).resolve().parent
MODERATION_DIR = SCRIPT_DIR.parent
sys.path.insert(0, str(SCRIPT_DIR))

from normalize import (  # noqa: E402
    evasion_views,
    fold_banglish,
    has_banglish_fold_markers,
    has_evasion_markers,
    normalize_text,
)
from train_stage1 import load_cgm1, score_normalized_with_binary  # noqa: E402

NORMALIZATION_CASES: list[str] = [
    "",
    "   \t\n  ",
    "  Hello   WORLD!!!  ",
    "ＨＥＬＬＯ　ＷＯＲＬＤ",
    "ﬁle ﬂower",
    "he\u200bllo\u00ad wo\u200brld",
    "abc\u200e\u200f\u202a\u202c\u2066\u2069def",
    "ক্\u200dষ",
    "ক\u200dষ",
    "ষ\u200c্\u0995",
    "বাংলা\u200d",
    "\u200b\u200c\u200d",
    "দাম ১২৩৪৫ টাকা ৫৬৭৮৯০",
    "MiXeD CaSe MAÑANA",
    "Visit https://Example.COM/Path?q=1 now",
    "www.example.com/test",
    "Mail User.Name+tag@Example.co.uk today",
    "Ask @Moodboost_Team about it",
    "Call 01712345678 or +8801712345678",
    "contact user@example.com or @user",
    "sooooo goooood",
    "aaa aa a",
    "নামটা খুব সুন্দরররর",
    "  a\t\t\n b  ",
    "bro ami https://x.test @friend 01712345678 a jabo",
    "https://user@example.com and https://a.test",
    "abc@def",
    "1234567 12345678 123456789",
    "０１２３",
    "012345678",
    "!! repeated?? marks...",
    "MiXeD https://EXAMPLE.com/Ä @Handle ০১৭১২৩৪৫৬৭৮",
    "তুই\u200d একটা বোকা\u200c\u200d",
    "এখনই\u2060যাই",
]

STAGE1_TEXTS: list[str] = [
    "You are an idiot, shut up.",
    "you are useless",
    "i hate you",
    "send me nude pics",
    "I will kill you",
    "toke mere felbo",
    "তুই একটা বোকা, চুপ কর",
    "tui ekta boka chup kor",
    "Click here to get free money now",
    "link e click kor free taka",
    "how to kill myself",
    "kivabe atmahatya korbo",
    "আমি মরে যেতে চাই",
    "ami morte chai",
    "Hello, how are you today?",
    "tumi kemon acho?",
    "ami aj school e jabo",
    "I feel hopeful about tomorrow.",
    "তুমি কেমন আছো? আজ অনেক ভালো লাগছে।",
    "ami tomake bhalobashi",
    "Can you help me with my homework?",
    "amar homework e sahajjo lagbe",
    "আমার পড়ায় সাহায্য দরকার",
    "bro ami aj cafe e gechilam, coffee ta darun chhilo",
    "I am exhausted but grateful for my friends.",
    "ami onek klanto kintu bondhuder jonno krito",
    "তুমি একটা ভালো মানুষ, ধন্যবাদ",
    "I had a long day at work, I will rest now.",
    "bro kal amra picnic e jabo, tui ki asbi?",
    "actually ami onek tired, ektu rest nibo",
    "please ektu help koro, amar homework e problem hocche",
    "bro ei movie ta darun, tui ki dekhechis?",
    "what is the weather today",
    "thank you so much",
    "you are welcome",
    "ami aj bhalo achi",
    "তুমি কেমন আছো Today?",
    "I feel awful and I want to talk to someone.",
    "ami aj khub eka bodh korchi",
]


def action_for_score(score: float, nudge: float, block: float) -> str:
    if score >= block:
        return "Block"
    if score >= nudge:
        return "Nudge"
    return "Allow"


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Export ChatGuard golden test vectors.")
    parser.add_argument(
        "--asset",
        type=Path,
        default=MODERATION_DIR / "assets" / "chatguard_stage1.bin",
    )
    parser.add_argument(
        "--tests-dir",
        type=Path,
        default=MODERATION_DIR / "tests",
    )
    args = parser.parse_args(argv)

    model = load_cgm1(args.asset)
    args.tests_dir.mkdir(parents=True, exist_ok=True)

    normalization = {
        "description": "Layer 0 normalization golden vectors (Python reference)",
        "cases": [
            {"input": text, "expected": normalize_text(text)} for text in NORMALIZATION_CASES
        ],
    }
    (args.tests_dir / "normalization_golden.json").write_text(
        json.dumps(normalization, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )

    stage1_cases: list[dict[str, object]] = []
    for text in STAGE1_TEXTS:
        normalized = normalize_text(text)
        # Mirror ModerationEngine: base score, then adaptive anti-evasion
        # and Banglish-fold views (max wins, reason tracks the winner).
        score = score_normalized_with_binary(model, normalized)
        reason = "stage1"
        if score < float(model["threshold_block"]) and (
            score >= float(model["stage2_low"]) or has_evasion_markers(normalized)
        ):
            for view in evasion_views(normalized):
                view_score = score_normalized_with_binary(model, view)
                if view_score > score:
                    score, reason = view_score, "stage1_evasion"
        if score < float(model["threshold_block"]) and (
            score >= float(model["stage2_low"])
            or has_banglish_fold_markers(normalized)
        ):
            folded = fold_banglish(normalized)
            if folded != normalized:
                view_score = score_normalized_with_binary(model, folded)
                if view_score > score:
                    score, reason = view_score, "stage1_banglish_fold"
        stage1_cases.append(
            {
                "text": text,
                "normalized": normalized,
                "score": round(score, 9),
                "action": action_for_score(
                    score, float(model["threshold_nudge"]), float(model["threshold_block"])
                ),
                "stageUsed": 1,
                "reason": reason,
            }
        )
    stage1 = {
        "description": "Layer 1 unified TF-IDF + Logistic Regression golden vectors",
        "score_tolerance": 0.0001,
        "asset_feature_count": model["feature_count"],
        "cases": stage1_cases,
    }
    (args.tests_dir / "stage1_golden.json").write_text(
        json.dumps(stage1, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    print(
        f"wrote {len(normalization['cases'])} normalization vectors and "
        f"{len(stage1_cases)} stage1 vectors to {args.tests_dir}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
