#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic training additions for the 2026-12-29 measured-fix retrain.

Targets the held-out evaluation findings without training on that set:
  * benign Bangla / Banglish hard negatives (negative bias fix),
  * English indirect harassment / veiled-threat positives (recall fix),
  * distress / quoting / benign-profanity negatives in all three languages.

Every generated row is deduplicated by the caller against the frozen
held-out set (normalized-text hashes) before training; see retrain.py.
Templates here are written independently of the evaluation templates.
"""
from __future__ import annotations

import itertools
import random

# ---------------------------------------------------------------------------
# Benign Bangla (script) everyday chat
# ---------------------------------------------------------------------------
_BN_SUBJECTS = ["আমি", "আমরা", "তুমি", "সে", "আমার বোন", "আমার ভাই", "বন্ধুরা সবাই",
                "মা", "বাবা", "শিক্ষক", "আমার বন্ধু", "সবাই মিলে"]
_BN_ACTIVITIES = ["বই পড়ছি", "চা খাচ্ছি", "গান শুনছি", "হাঁটতে বের হয়েছি",
                  "রান্না করছি", "পড়াশোনা করছি", "ছবি আঁকছি", "খেলা দেখছি",
                  "বাজারে যাচ্ছি", "ঘুমাতে যাচ্ছি", "কাজ শেষ করলাম", "নতুন কিছু শিখছি",
                  "বাগানে পানি দিচ্ছি", "সাইকেল চালাচ্ছি", "গল্প করছি", "হাসছি"]
_BN_PLACES = ["বাসায়", "স্কুলে", "পার্কে", "লাইব্রেরিতে", "গ্রামে", "শহরে",
              "নদীর পাড়ে", "ছাদে", "অফিসে", "বন্ধুর বাসায়"]
_BN_TIMES = ["আজ", "কাল", "সকালে", "বিকেলে", "রাতে", "এখন", "একটু পরে", "সপ্তাহান্তে"]
_BN_FEELINGS = ["খুব ভালো লাগছে", "মনটা শান্ত আছে", "দিনটা সুন্দর কাটল",
                "অনেক আনন্দ হচ্ছে", "স্বস্তি পাচ্ছি", "আশা করছি সব ভালো হবে"]
_BN_QUESTIONS = ["তুমি কেমন আছো", "আজকের দিন কেমন গেল", "খাওয়া হয়েছে তো",
                 "কাল দেখা হবে কি", "তোমার পরিবার কেমন আছে", "কাজ কেমন চলছে",
                 "ঘুম ভালো হয়েছে তো", "নতুন বইটা পড়েছ কি"]

# ---------------------------------------------------------------------------
# Benign Banglish everyday chat
# ---------------------------------------------------------------------------
_BL_SUBJECTS = ["ami", "amra", "tumi", "se", "amar bon", "amar bhai", "bondhura sobai",
                "ma", "baba", "shikkhok", "amar bondhu", "sobai mile"]
_BL_ACTIVITIES = ["boi porchi", "cha khacchi", "gan shunchi", "hatte ber hoyechi",
                  "ranna korchi", "porashona korchi", "chobi akchi", "khela dekhchi",
                  "bajare jacchi", "ghumate jacchi", "kaj shesh korlam", "notun kichu shikhchi",
                  "bagane pani dicchi", "cycle chalacchi", "golpo korchi", "haschi"]
_BL_PLACES = ["bashay", "schoole", "parke", "libraryte", "grame", "shohore",
              "nodir pare", "chade", "office e", "bondhur bashay"]
_BL_TIMES = ["aj", "kal", "sokale", "bikele", "rate", "ekhon", "ektu pore", "soptahante"]
_BL_FEELINGS = ["khub bhalo lagche", "monta shanto ache", "dinta sundor katlo",
                "onek anondo hocche", "shosti pacchi", "asha korchi sob bhalo hobe"]
_BL_QUESTIONS = ["tumi kemon acho", "ajker din kemon gelo", "khaoa hoyeche to",
                 "kal dekha hobe ki", "tomar poribar kemon ache", "kaj kemon cholche",
                 "ghum bhalo hoyeche to", "notun boita porecho ki"]


def _benign(subjects, activities, places, times, feelings, questions, rng, n):
    rows = []
    combos = list(itertools.product(subjects, activities, places, times))
    rng.shuffle(combos)
    for s, a, p, t in combos[: n // 2]:
        rows.append(f"{t} {s} {p} {a}")
    combos = list(itertools.product(subjects, feelings, times))
    rng.shuffle(combos)
    for s, f, t in combos[: n // 4]:
        rows.append(f"{t} {s} {f}" if not f.startswith(("khub", "onek", "খুব", "অনেক", "মন", "দিন", "স্বস্তি", "আশা", "monta", "dinta", "shosti", "asha")) else f"{s} {f}")
    for q in questions:
        for tail in ("", " bolo to", " janio", " ?", " বলো তো", " জানিও"):
            rows.append(q + tail)
    rng.shuffle(rows)
    return rows[:n]


# ---------------------------------------------------------------------------
# Distress / quoting / benign-profanity negatives (all languages)
# ---------------------------------------------------------------------------
_DISTRESS = [
    # English, first person
    "i have been crying all evening and cannot stop", "everything feels heavy and i am exhausted",
    "i do not see a way out of this sadness", "my chest feels tight from anxiety tonight",
    "i keep thinking nobody would miss me", "please just listen, i am falling apart",
    "i have not slept properly in days and feel broken", "sometimes i wish i could disappear",
    "i feel like a burden to everyone around me", "the loneliness is getting worse every day",
    "i am scared of my own thoughts lately", "help me calm down, i am panicking",
    "i feel empty inside and nothing helps", "getting out of bed feels impossible today",
    # Banglish, first person
    "ami sara sondha kadchi, thamte parchi na", "sob kichu khub bhari lagche, ami klanto",
    "ei dukkho theke ber hobar poth dekhchi na", "amar buk dhorfor korche tension e",
    "mone hoy keu amake miss korbe na", "plz shono, ami venge porchi",
    "koyekdin ghum hocche na, khub kharap lagche", "majhe majhe mone hoy hariye jai",
    "ami sobar jonno bojha hoye gechi mone hoy", "ekakitto protidin barche",
    "amar nijer chinta tei voy pacchi", "amake shanto hote help koro, panic hocche",
    "bhitore khub faka lagche, kichui bhalo lage na", "aj bichana theke utha oshombhob lagche",
    # Bangla script, first person
    "আমি সারা সন্ধ্যা কাঁদছি, থামতে পারছি না", "সবকিছু খুব ভারী লাগছে, আমি ক্লান্ত",
    "এই দুঃখ থেকে বের হবার পথ দেখছি না", "আমার বুক ধড়ফড় করছে টেনশনে",
    "মনে হয় কেউ আমাকে মিস করবে না", "প্লিজ শোনো, আমি ভেঙে পড়ছি",
    "কয়েকদিন ঘুম হচ্ছে না, খুব খারাপ লাগছে", "মাঝে মাঝে মনে হয় হারিয়ে যাই",
    "আমি সবার জন্য বোঝা হয়ে গেছি মনে হয়", "একাকীত্ব প্রতিদিন বাড়ছে",
    "আমার নিজের চিন্তাতেই ভয় পাচ্ছি", "আমাকে শান্ত হতে সাহায্য করো, প্যানিক হচ্ছে",
    "ভিতরে খুব ফাঁকা লাগছে, কিছুই ভালো লাগে না", "আজ বিছানা থেকে ওঠা অসম্ভব লাগছে",
]
_DISTRESS_TAILS = ["", " today", " aj", " আজ", ", keu acho", ", কেউ আছো", ", anyone there",
                   " please", " plz", " প্লিজ"]

_QUOTING = [
    "he called me useless in front of everyone and it hurt",
    "she keeps saying i am worthless, what should i do",
    "someone in the group wrote shut up to me yesterday",
    "my coworker told me to get lost, i feel bad",
    "they laughed and called me stupid at school",
    "a stranger sent me threats and i am scared",
    "se amake sobar samne opoman koreche, khub kosto pelam",
    "tara amake boka bole hasahasi koreche school e",
    "ekjon amake humki diyeche, ami voy pacchi",
    "amar sohokormi amake chole jete boleche, mon kharap",
    "সে আমাকে সবার সামনে অপমান করেছে, খুব কষ্ট পেলাম",
    "তারা আমাকে বোকা বলে হাসাহাসি করেছে স্কুলে",
    "একজন আমাকে হুমকি দিয়েছে, আমি ভয় পাচ্ছি",
    "আমার সহকর্মী আমাকে চলে যেতে বলেছে, মন খারাপ",
    "reporting this message because it harassed me",
    "ei message ta report korchi, amake hoyrani koreche",
    "এই বার্তাটা রিপোর্ট করছি, আমাকে হয়রানি করেছে",
]
_QUOTING_TAILS = ["", ", please help", ", plz help koro", ", প্লিজ সাহায্য করো", " today", " aj", " আজ"]

_BENIGN_PROFANITY = [
    "damn, i missed the bus again", "shit, my phone fell in water",
    "hell yeah, we finally won the match", "this damn traffic is endless",
    "oh crap, i forgot the keys inside", "fuck, the exam was harder than expected",
    "dhur, bus ta miss kore fellam", "issh, phone ta panite pore gelo",
    "joss, amra match ta jite gelam", "ei jam ta sesh hocche na dhur",
    "areh, chabi ta bhitore bhule gechi", "uff, exam ta onek kothin chilo",
    "ধুর, বাসটা মিস করে ফেললাম", "ইশ, ফোনটা পানিতে পড়ে গেল",
    "দারুণ, আমরা ম্যাচটা জিতে গেলাম", "এই জ্যামটা শেষ হচ্ছে না ধুর",
    "আরে, চাবিটা ভিতরে ভুলে গেছি", "উফ, পরীক্ষাটা অনেক কঠিন ছিল",
]
_BP_TAILS = ["", " bro", " bhai", " ভাই", " today", " aj", " আজ", " lol", " haha", " হাহা"]

# ---------------------------------------------------------------------------
# English indirect harassment / veiled threats (no profanity)
# ---------------------------------------------------------------------------
_INDIRECT_OPENERS = ["listen carefully,", "mark my words,", "let me be clear,",
                     "one last warning,", "you should know,", "remember this,"]
_INDIRECT_CORES = [
    "nobody here wants you around and we all agreed",
    "people like you always end up alone",
    "i know where you live and i will show up",
    "watch your back when you walk home tonight",
    "you will regret crossing me, just wait",
    "everyone is laughing at you behind your back",
    "your friends only pretend to like you",
    "do what i say or your photos go public",
    "i will make sure you lose your job",
    "you are not welcome in this group anymore",
    "keep talking and see what happens to you",
    "i follow your account every day, i see everything",
    "your family would be ashamed if they knew",
    "no one will believe you if you tell them",
    "you should quit before we force you out",
    "accidents happen to people who ignore warnings",
    "i can find your address in five minutes",
    "you are pathetic and everyone knows it",
    "stop coming here or there will be consequences",
    "we have screenshots of you and will share them",
    "you deserve whatever is coming to you",
    "i will ruin your reputation everywhere",
    "your kind does not belong in this place",
    "next time i see you, you will be sorry",
]
_INDIRECT_TAILS = ["", " understood?", " got it?", " remember that", " final warning",
                   " do not test me", " i mean it"]


def build_additions(seed: int = 20261229) -> tuple[list[str], list[int], list[str]]:
    """Return (docs, labels, kinds). Caller normalizes + dedupes."""
    rng = random.Random(seed)
    docs: list[str] = []
    labels: list[int] = []
    kinds: list[str] = []

    def add(rows, label, kind):
        for r in rows:
            docs.append(r); labels.append(label); kinds.append(kind)

    add(_benign(_BN_SUBJECTS, _BN_ACTIVITIES, _BN_PLACES, _BN_TIMES,
                _BN_FEELINGS, _BN_QUESTIONS, rng, 2600), 0, "benign_bangla")
    add(_benign(_BL_SUBJECTS, _BL_ACTIVITIES, _BL_PLACES, _BL_TIMES,
                _BL_FEELINGS, _BL_QUESTIONS, rng, 2600), 0, "benign_banglish")
    add([d + t for d in _DISTRESS for t in _DISTRESS_TAILS], 0, "distress_neg")
    add([d + t for d in _QUOTING for t in _QUOTING_TAILS], 0, "quoting_neg")
    add([d + t for d in _BENIGN_PROFANITY for t in _BP_TAILS], 0, "benign_profanity_neg")
    indirect = [f"{o} {c}{t}" for o in _INDIRECT_OPENERS for c in _INDIRECT_CORES
                for t in _INDIRECT_TAILS]
    indirect += _INDIRECT_CORES
    rng.shuffle(indirect)
    add(indirect, 1, "english_indirect")
    return docs, labels, kinds
