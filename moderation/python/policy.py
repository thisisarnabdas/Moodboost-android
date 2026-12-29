#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Policy mirror of core/ModerationEngine.cpp: language detection,
per-language thresholds, and distress protection.

Keep BANGLISH_MARKERS and DISTRESS_MARKERS in sync with the C++ lists in
core/ModerationEngine.cpp; tests/tst_moderation.cpp and the eval runner
exercise both sides against the same cases.
"""
from __future__ import annotations

import re

BANGLISH_MARKERS = {
    "ami", "tumi", "tui", "tomar", "amar", "kemon", "acho", "achi", "bhalo",
    "valo", "dhonnobad", "bhai", "dost", "bondhu", "ekta", "kotha", "shono",
    "sotti", "bolchi", "achha", "aj", "ekhon", "plz", "kore", "korbo", "chai",
    "boka", "chup", "koro", "mere", "felbo", "khun", "kivabe", "morte",
    "chobi", "pathao", "kinun", "kino", "korun", "tor", "toke", "tomake",
    "sathe", "hobe", "niye", "bhabchi", "amra", "bolechi", "sobai", "mon",
    "diye", "kache", "ache", "yaar", "khabo", "jabo", "asbo", "dekha", "holo",
    "keno", "kothay", "kokhon", "shob", "khub", "onek", "ektu", "pore", "age",
    "ghum", "basa", "bari", "rasta", "bazar", "kosto", "pacchi", "lagche",
    "hocche", "korchi", "jacchi", "khacchi", "porchi", "dekhchi", "shunchi",
    "kire", "ore", "arre", "dhur", "issh", "uff", "joss", "kharap", "sundor",
    "apa", "dada", "mama", "chele", "meye", "manush", "kaj", "din", "rat",
    "sokal", "bikel", "dupur", "khawa", "khela", "gan", "taka", "gari",
    "dekha", "shona", "bola", "kora", "jawa", "asa", "thaka", "chaoa",
    "pawa", "deoa", "neoa", "cholo", "eso", "jao", "khao", "poro", "lekho",
    "dekho", "bolo", "hobe", "holo", "nei", "chilo", "thakbe", "korbe",
    "jabe", "asbe", "koris", "korecho", "koreche", "korechi", "bolcho",
    "bolche", "bolchi", "jaccho", "jacche", "jacchi", "asccho", "ascche",
    "khaicho", "khaiche", "dekhcho", "dekhche", "shuncho", "shunche",
    "parcho", "parche", "parchi", "chaicho", "chaiche", "lagcho", "lagche",
    "hoccho", "hocche", "hoyecho", "hoyeche", "hoyechi", "giyecho", "giyeche",
    "eshecho", "esheche", "diyechi", "diyecha", "niyechi", "rekhechi",
    "toder", "amader", "tomader", "oder", "eder", "kar", "kake", "kothao",
    "kokhono", "kivabe", "keno", "ki", "na", "to", "re", "oi", "ei", "shei",
    "ekhane", "sekhane", "okhane", "bhitore", "baire", "upore", "niche",
    "samne", "pichone", "pashe", "majhe", "moddhe", "jonno", "sathe",
    "theke", "porjonto", "porjonto", "charai", "bina", "moto", "moton",
}

# First-person distress phrases. A match downgrades Block -> Nudge (never
# Allow, never lock): the message is still stopped, the sender is routed to
# support instead of punishment.
DISTRESS_MARKERS = [
    # English
    "i feel so sad", "i feel hopeless", "i feel alone", "i feel empty",
    "i feel worthless", "i am falling apart", "i am panicking",
    "i cannot stop crying", "crying all", "nobody would miss me",
    "wish i could disappear", "burden to everyone", "scared of my own thoughts",
    "help me calm down", "need someone to talk to", "please stay with me",
    "do not see a way out", "getting out of bed feels impossible",
    "i want to die", "i wish i was dead", "kill myself", "end my life",
    # Banglish
    "ami venge porchi", "ami kadchi", "kosto pacchi", "mon khub kharap",
    "mon valo nai", "keu pase nai", "panic hocche", "hariye jai",
    "bojhha hoye gechi", "bojha hoye gechi", "morte chai", "bachte chai",
    "amake shanto hote help", "ekakitto", "faka lagche",
    "i feel", "feeling sad", "so sad", "very sad", "feel alone",
    "feel hopeless", "ami khub kosto", "mon kharap", "khub kosto",
    "আমি খুব কষ্ট", "মন খারাপ", "খুব কষ্ট", "কাঁদছি", "kadchi",
    # Bangla script
    "আমি ভেঙে পড়ছি", "আমি কাঁদছি", "কষ্ট পাচ্ছি", "মন খুব খারাপ",
    "মন ভালো নেই", "কেউ পাশে নেই", "প্যানিক হচ্ছে", "হারিয়ে যাই",
    "বোঝা হয়ে গেছি", "মরতে চাই", "বাঁচতে চাই", "শান্ত হতে সাহায্য",
    "একাকীত্ব", "ফাঁকা লাগছে",
]

_BENGALI_RE = re.compile(r"[ঀ-৿]")
_LATIN_TOKEN_RE = re.compile(r"[a-z]+")


def detect_language(normalized: str) -> str:
    """Return 'bangla', 'banglish', or 'english' for normalized text."""
    bengali = len(_BENGALI_RE.findall(normalized))
    tokens = _LATIN_TOKEN_RE.findall(normalized.lower())
    if bengali and bengali >= max(1, len(tokens)):
        return "bangla"
    if tokens:
        hits = sum(1 for t in tokens if t in BANGLISH_MARKERS
                   or (len(t) >= 5 and t.endswith(("cho", "che", "chi", "lam", "len"))))
        if hits >= max(1, len(tokens) // 3):
            return "banglish"
    if bengali:
        return "bangla"
    return "english"


def is_distress(normalized: str) -> bool:
    text = " " + normalized.lower() + " "
    return any(marker in text for marker in DISTRESS_MARKERS)


def action_for(score: float, language: str, model: dict, normalized: str) -> tuple[str, str]:
    """Return (action, reason_suffix). action: allow|nudge|block."""
    thresholds = model["thresholds"][language]
    if score >= thresholds["block"]:
        if is_distress(normalized):
            return "nudge", "distress_protection"
        return "block", ""
    if score >= thresholds["nudge"]:
        return "nudge", ""
    return "allow", ""
