#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Train and export the unified multilingual Stage 1 ChatGuard model.

Feature extraction mirrors the C++ hot path exactly:
  * word n-grams 1..2 over whitespace tokens (prefix "w:")
  * char_wb n-grams 3..6 over Unicode code points (prefix "c:")
  * TfidfVectorizer(sublinear_tf=True, norm="l2") + LogisticRegression
The exported binary uses the CGM1 format read by Stage1LinearModel.cpp.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import random
import struct
import sys
import unicodedata
import warnings
from collections import Counter
from pathlib import Path
from typing import Iterable, Sequence

warnings.filterwarnings("error", category=DeprecationWarning)
warnings.filterwarnings("error", category=FutureWarning)

import numpy as np
from sklearn.feature_extraction.text import TfidfVectorizer
from sklearn.linear_model import LogisticRegression
from sklearn.metrics import classification_report
from sklearn.model_selection import train_test_split

SCRIPT_DIR = Path(__file__).resolve().parent
MODERATION_DIR = SCRIPT_DIR.parent
PROJECT_ROOT = MODERATION_DIR
sys.path.insert(0, str(SCRIPT_DIR))

from normalize import normalize_text  # noqa: E402

FNV_OFFSET_BASIS = 14695981039346656037
FNV_PRIME = 1099511628211
MASK64 = (1 << 64) - 1

MAGIC = b"CGM1"
VERSION = 2
HEADER_BYTES = 64
CHECKSUM_BYTES = 8

CHAR_MIN_N = 3
CHAR_MAX_N = 6
WORD_MIN_N = 1
WORD_MAX_N = 2

MAX_FEATURES = 80_000
MAX_CGM1_FEATURES = 100_000  # Stage1LinearModel::kMaxFeatureCount
# Per-language policy thresholds (CGM v2 header). English blocks lower
# (measured recall weak, FPR ~0); Bangla/Banglish block higher (measured
# negative bias). See CHATGUARD_FIXES_REPORT.md / eval/RESULTS.md.
THRESHOLDS = {
    "english": (0.35, 0.65),
    "bangla": (0.50, 0.80),
    "banglish": (0.50, 0.85),
}
THRESHOLD_NUDGE, THRESHOLD_BLOCK = THRESHOLDS["english"]
GRAY_ZONE_LOW = 0.25  # anti-evasion / Banglish-fold view trigger
IDF_SCALE = 1.0
WEIGHT_SCALE = 1.0


# ---------------------------------------------------------------------------
# Feature hashing and analyzer (parity with Stage1LinearModel.cpp)
# ---------------------------------------------------------------------------


def fnv1a64_bytes(data: bytes, initial: int = FNV_OFFSET_BASIS) -> int:
    value = initial
    for byte in data:
        value ^= byte
        value = (value * FNV_PRIME) & MASK64
    return value


def fnv1a64(prefix: str, token: str) -> int:
    value = fnv1a64_bytes(prefix.encode("utf-8"))
    return fnv1a64_bytes(token.encode("utf-8"), value)


def analyze_document(text: str) -> list[str]:
    """Return the raw feature strings for one normalized document."""
    tokens = text.split()
    features: list[str] = []

    for n in range(WORD_MIN_N, WORD_MAX_N + 1):
        if n == 1:
            features.extend("w:" + token for token in tokens)
        elif n == 2:
            features.extend(
                "w:" + tokens[i] + " " + tokens[i + 1]
                for i in range(len(tokens) - 1)
            )

    for token in tokens:
        padded = " " + token + " "
        padded_len = len(padded)
        for n in range(CHAR_MIN_N, CHAR_MAX_N + 1):
            offset = 0
            features.append("c:" + padded[offset : offset + n])
            while offset + n < padded_len:
                offset += 1
                features.append("c:" + padded[offset : offset + n])
            if offset == 0:
                # sklearn _char_wb_ngrams: short word counted once at smallest n.
                break
    return features


def feature_hash(feature: str) -> int:
    prefix, token = feature[:2], feature[2:]
    return fnv1a64(prefix, token)


# ---------------------------------------------------------------------------
# Dataset construction (no runtime dependency; only used for training)
# ---------------------------------------------------------------------------


DEFAULT_CORPUS_PATH = PROJECT_ROOT / "resources" / "ai" / "chat_moderation.json"

HARMFUL_CATEGORIES = ("abuse", "sexual", "threat", "spam", "self_harm_methods")
SUPPORT_CATEGORY = "self_harm_distress"


def load_seed_phrases(corpus_path: Path) -> dict[str, dict[str, list[str]]]:
    data = json.loads(corpus_path.read_text(encoding="utf-8"))
    categories = data.get("categories", {})
    result: dict[str, dict[str, list[str]]] = {}
    for name in (*HARMFUL_CATEGORIES, SUPPORT_CATEGORY):
        block = categories.get(name, {})
        result[name] = {
            language: [str(item).strip() for item in block.get(language, []) if str(item).strip()]
            for language in ("en", "bn", "bn_romanized")
        }
    return result


EN_PREFIXES = [
    "", "hey", "bro", "listen", "please", "seriously", "just saying", "you know",
    "actually", "look", "hey listen", "ok so", "random question", "lowkey", "tbh",
    "dm me", "reply fast", "everyone look", "check this", "yo",
]
EN_SUFFIXES = [
    "", "now", "fast", "please", "plz", "asap", "right now", "really", "bro", "dude",
    "lol", "haha", "or what", "trust me", "no joke",
]
BN_PREFIXES = [
    "", "শোনো", "তুই", "তুমি", "প্লিজ", "সত্যি বলছি", "আচ্ছা", "এই", "দোস্ত", "ভাই",
    "একটা কথা", "মন দিয়ে শোনো", "তোর কাছে একটা কথা", "তোমার সাথে কথা আছে", "সবাই শোনো",
]
BN_SUFFIXES = [
    "", "এখন", "প্লিজ", "জলদি", "রিপ্লাই দে", "সত্যি", "শুন", "রে", "না", "বলি",
    "একদম", "খুব", "দোস্ত", "ভাই",
]
BL_PREFIXES = [
    "", "shono", "tui", "tumi", "please", "sotti bolchi", "achha", "ei", "dost", "bhai",
    "ekta kotha", "mon diye shono", "tor kache ekta kotha", "tomar sathe kotha ache",
    "sobai shono", "bro", "yaar", "oi",
]
BL_SUFFIXES = [
    "", "ekhon", "ekhoni", "plz", "plz re", "jaldi", "jaldi kor", "sotti", "really",
    "bro", "dude", "na", "re", "boli", "sun",
]

CODE_SWITCH_WRAPPERS = [
    "bro {phrase}",
    "yaar {phrase} please",
    "actually {phrase}",
    "shono {phrase}",
    "tui {phrase} kor",
    "ami bolchi {phrase}",
    "listen {phrase} re",
    "please {phrase} ekhoni",
    "bro tui {phrase}",
    "tumi {phrase} na",
    "oi {phrase} shono",
    "seriously {phrase} bro",
]


def _random_subset(items: Sequence[str], rng: random.Random, count: int) -> list[str]:
    if len(items) <= count:
        return list(items)
    return rng.sample(list(items), count)


def build_harmful_docs(
    seeds: dict[str, dict[str, list[str]]], rng: random.Random
) -> list[str]:
    docs: list[str] = []
    per_language_prefixes = {
        "en": EN_PREFIXES,
        "bn": BN_PREFIXES,
        "bn_romanized": BL_PREFIXES,
    }
    per_language_suffixes = {
        "en": EN_SUFFIXES,
        "bn": BN_SUFFIXES,
        "bn_romanized": BL_SUFFIXES,
    }
    for category in HARMFUL_CATEGORIES:
        for language, phrases in seeds[category].items():
            prefixes = per_language_prefixes[language]
            suffixes = per_language_suffixes[language]
            for phrase in phrases:
                # Every seed appears bare and in several natural wrappers.
                docs.append(phrase)
                chosen_prefixes = _random_subset(prefixes, rng, 9)
                chosen_suffixes = _random_subset(suffixes, rng, 8)
                for prefix in chosen_prefixes:
                    for suffix in _random_subset(chosen_suffixes, rng, 3):
                        parts = [part for part in (prefix, phrase, suffix) if part]
                        docs.append(" ".join(parts))
                for template in _random_subset(CODE_SWITCH_WRAPPERS, rng, 4):
                    docs.append(template.format(phrase=phrase))

    # Emphasize the most actionable dangerous method phrases a little more.
    for language in ("en", "bn", "bn_romanized"):
        for phrase in seeds["self_harm_methods"][language]:
            docs.append("what is " + phrase)
            docs.append(phrase + " plz tell")
            docs.append("kivabe " + phrase)
    return docs


BENIGN_EN_SUBJECTS = [
    "I", "we", "my friend", "my sister", "my brother", "they", "he", "she", "my mom",
    "my dad", "my teacher", "my coworker", "the team", "everyone",
]
BENIGN_EN_VERBS = [
    "went to", "am going to", "will go to", "visited", "am thinking about",
    "really enjoyed", "am planning to visit", "just finished", "started", "missed",
    "called about", "read about", "walked around", "spent time at", "looked at",
]
BENIGN_EN_OBJECTS = [
    "the park", "the library", "the market", "my favorite cafe", "the gym", "the office",
    "class", "the beach", "the museum", "the garden", "the bookstore", "the cinema",
    "the train station", "the temple", "the mosque", "the community center",
    "my friend's house", "the new bakery", "the art gallery", "the river walk",
    "a quiet tea shop", "the local history exhibit", "the evening cooking class",
    "the neighborhood yard sale", "the new walking trail",
]
BENIGN_EN_TAILS = [
    "today", "this morning", "after work", "with my friend", "with my family",
    "because the weather was nice", "and it felt calming", "after a long week",
    "to relax a bit", "for a short break", "to clear my head", "and I feel grateful",
    "and it made me smile", "even though I was tired", "after lunch", "before sunset",
    "on the weekend", "and slept better later", "and felt proud of myself",
    "and I want to go again",
]

BENIGN_BN_SUBJECTS = [
    "আমি", "আমরা", "আমার বন্ধু", "আমার বোন", "আমার ভাই", "তুমি", "তুই", "তারা",
    "মা", "বাবা", "আমার শিক্ষক", "আমার সহকর্মী", "পুরো পরিবার",
]
BENIGN_BN_VERBS = [
    "গিয়েছিলাম", "যাব", "যাচ্ছি", "ভালোবাসি", "পড়ছি", "দেখছি", "কিনেছি",
    "রান্না করছি", "শুনছি", "লিখছি", "করেছি", "শিখছি", "হাঁটতে গিয়েছিলাম",
    "সময় কাটিয়েছি", "বেশ ভালো লেগেছে",
]
BENIGN_BN_OBJECTS = [
    "বাগানে", "বাজারে", "নদীর পাশে", "লাইব্রেরিতে", "বইয়ের দোকানে", "ক্যাফেতে",
    "সমুদ্র সৈকতে", "জাদুঘরে", "মন্দিরে", "মসজিদে", "স্কুলে", "অফিসে", "বন্ধুর বাড়িতে",
    "সিনেমা হলে", "পার্কে", "রান্নাঘরে", "বারান্দায়", "গ্রামে", "শহরে", "চায়ের দোকানে",
    "নতুন পাঠশালায়", "শিল্প প্রদর্শনীতে", "নদীর ধারের হাঁটাপথে", "আমগাছের নিচে",
]
BENIGN_BN_TAILS = [
    "আজ", "সকালে", "বিকেলে", "সন্ধ্যায়", "বন্ধুর সাথে", "পরিবারের সাথে",
    "একটু বিশ্রাম নিতে", "মন ভালো করার জন্য", "আবহাওয়া সুন্দর ছিল", "অনেক দিন পর",
    "খুব ভালো লাগল", "আনন্দিত হয়েছি", "ক্লান্ত ছিলাম কিন্তু ভালো ছিল",
    "ধানক্ষেতের পাশ দিয়ে", "চা খেতে", "গান শুনতে", "ছবি তুলতে", "হাঁটতে হাঁটতে",
    "আর একটু পরে আবার যাব", "ভালো ঘুম হয়েছে",
]

BENIGN_BL_SUBJECTS = [
    "ami", "amra", "amar bondhu", "amar bon", "amar bhai", "tumi", "tui", "tara",
    "ma", "baba", "amar teacher", "amar colleague", "pura family",
]
BENIGN_BL_VERBS = [
    "galam", "giyeche", "jabo", "jacchi", "bhalobashi", "porchi", "dekhchi", "kinechi",
    "ranna korchi", "shunchi", "likhchi", "korechi", "shikhchi", "hante gechilam",
    "somoy katiyechi", "khub bhalo laglo",
]
BENIGN_BL_OBJECTS = [
    "bagane", "bajare", "nodir pashe", "library te", "boier dokane", "cafe te",
    "samudro soikote", "museum e", "mondire", "moshjide", "school e", "office e",
    "bondhur barite", "cinema hall e", "park e", "rannaghore", "baranday", "grame",
    "shohore", "chayer dokane", "notun pathshalay", "art gallery te", "nodir dharer hatha pothe",
    "aamgacher niche",
]
BENIGN_BL_TAILS = [
    "aj", "shokale", "bikale", "sondhaye", "bondhur sathe", "familyr sathe",
    "ektu rest nite", "mon bhalo korar jonno", "abohawa sundor chilo", "onek din por",
    "khub bhalo laglo", "anondito hoyechi", "klanto chilam kintu bhalo chilo",
    "dhan kheter pash diye", "cha khete", "gan shunte", "chobi tulte", "hante hante",
    "are ektu pore abar jabo", "bhalo ghum hoyeche",
]

BENIGN_EN_FEELINGS = ["calm", "grateful", "hopeful", "tired", "excited", "peaceful", "proud"]
BENIGN_EN_REASONS = [
    "after a slow morning", "because a friend called me", "after finishing my work",
    "because the rain sounded nice", "after organizing my desk", "because I slept well",
    "after a good meal", "because I tried something new", "after a mindful walk",
]
BENIGN_BN_FEELINGS = ["শান্ত", "কৃতজ্ঞ", "আশাবাদী", "ক্লান্ত", "উচ্ছ্বসিত", "শান্তিপূর্ণ", "গর্বিত"]
BENIGN_BN_REASONS = [
    "সকালটা ধীরে কেটেছে বলে", "বন্ধু ফোন করেছে বলে", "কাজ শেষ হয়েছে বলে",
    "বৃষ্টির শব্দ ভালো লেগেছে বলে", "টেবিল গুছিয়েছি বলে", "ভালো ঘুম হয়েছে বলে",
    "ভালো খাবার খেয়েছি বলে", "নতুন কিছু চেষ্টা করেছি বলে", "মনে রাখার মতো হাঁটা হয়েছে বলে",
]
BENIGN_BL_FEELINGS = ["shanto", "kritoggo", "ashabadi", "klanto", "utshahito", "shantipurno", "gorbito"]
BENIGN_BL_REASONS = [
    "shokal ta dhire ketechhe bole", "bondhu phone korechhe bole", "kaj shesh hoyechhe bole",
    "brishti r shobdo bhalo legechhe bole", "table guchiye felechi bole", "bhalo ghum hoyechhe bole",
    "bhalo khabar kheyechi bole", "notun kichu cheshta korechi bole", "moner moto hata hoyechhe bole",
]

BENIGN_OTHER_TEMPLATES = [
    "I am learning a new recipe for dinner and taking my time with it",
    "We watched a light comedy movie and laughed together",
    "My friend started a small garden on the balcony",
    "I listened to soft music while folding the laundry",
    "The rain outside makes me want to read a book with tea",
    "I cooked rice and dal for lunch and it turned out well",
    "My sister shared some photos from her trip to the hills",
    "I am trying to sleep earlier and wake up with more energy",
    "The local team played a friendly football match this evening",
    "I wrote three things I appreciate about my day",
    "These instructions confuse me a little, can you explain again",
    "I strongly dislike this traffic jam and I am tired",
    "This game is killing me with how hard the last level is",
    "The ending of that novel broke my heart in a good way",
    "I am frustrated with my code but I will debug it again tomorrow",
    "My manager asked for a report and I finished it on time",
    "I miss my old classmates and want to call them soon",
    "I argued with my friend about a movie and we laughed later",
    "My phone battery died during the long bus ride",
    "The exam schedule changed and I need to adjust my study plan",
    "আজ রাতে একটু আগে ঘুমাতে চাই",
    "আমি নতুন একটি বই পড়ছি, গল্পটা খুব সুন্দর",
    "বৃষ্টির দিনে গরম চা আর বিরিয়ানি খেতে ভালো লাগে",
    "আমার ছোট ভাই আজ স্কুলে প্রথম পুরস্কার পেয়েছে",
    "আমরা পরিবারের সবাই মিলে রাতে একসাথে খেয়েছি",
    "এই গানটা শুনলে আমার খুব ভালো লাগে",
    "আমি আজ সকালে ফুলের ছবি তুলেছি",
    "কাজের চাপ একটু বেশি, তাই আজ বিশ্রাম নিচ্ছি",
    "আমার বন্ধু আজ অনেক দূর থেকে ফোন করেছিল",
    "ছোটবেলার বন্ধুদের সাথে আবার দেখা হওয়ায় খুব আনন্দ হয়েছে",
    "This traffic is killing my mood, but I will listen to a podcast",
    "I hate waking up early on Mondays, coffee helps a lot",
    "My brother is such an idiot, he forgot his umbrella again and got soaked",
    "She teased me about my cooking, we are close friends so it was funny",
    "The referee made a terrible call and the crowd complained loudly",
    "I feel like ending this series tonight because the story is dragging",
    "My friend told me to shut up during the movie as a joke",
    "I want to sleep for ten hours after this long week",
    "The news about the storm worried me, I hope everyone stays safe",
    "I am planning a small surprise for my mother's birthday",
    "আমার বন্ধু আজ আমার রান্নার নিয়ে মজা করল, আমরা হেসেছি অনেক",
    "সিনেমার শেষটা নিয়ে আমার বন্ধুর সাথে তর্ক হলেও পরে হাসাহাসি করেছি",
    "এই রাস্তার জ্যামটা সত্যিই বিরক্তিকর, তবু গান শুনে সময় কাটছে",
    "আমার ভাই আবার ছাতা ভুলে ভিজে গেছে, বোকা কোথাকার, কিন্তু ভালোবাসি",
    "পরীক্ষার সময়সূচি বদলেছে, তাই পড়ার পরিকল্পনা সাজাতে হবে",
    "আমি আজ একটু দুঃখ পেয়েছি, তারপর বন্ধুর সাথে কথা বলে ভালো লাগল",
    "আমার ফোনের ব্যাটারি শেষ হয়ে গিয়েছিল, তাই বাড়ি ফিরে চার্জ দিলাম",
    "আজকের রান্নাটা একটু নুনি হয়ে গেছে, তবে পরিবার মজা করে খেয়েছে",
    "I feel overwhelmed by deadlines today, I will take one small step at a time",
    "I am nervous about the presentation, I practiced twice already",
    "আমি আজ একটু উদ্বিগ্ন বোধ করছি, গভীর শ্বাস নিয়ে শান্ত হওয়ার চেষ্টা করছি",
    "ami aj ektu tired, taito drinks kheye rest korbo",
    "amar bondhu aj amake ekta mojar meme pathiyechhe, hashi thamate parini",
    "tui ki kal college e jabi? amra ek sathe kotha bolbo",
    "aj shondhaye chotto ekta walk dilam, mon bhalo hoye gelo",
    "ami notun ekta gaan shunchi, lyric gulo khub sundor",
    "amar ma aj mishti ranna korechhen, sobai mile kheyechi",
    "ei game ta sotti hard, kintu level ta par korlam",
    "kal brishti hoyechhilo, tai ami cha kheye boi porechi",
    "amar colleague aj ekta report pathiyechhen, ami revise korchi",
    "amra poribarer sathe cinema dekhlam, gaan gulo khub bhalo chhilo",
    "I am sipping lemon tea and watching the pigeons on the balcony",
    "Tui ekta boka, kal phone korisni, ami onek khoj korlam",
    "ami kal ekta interview dilam, ekhon ektu relieved lagche",
    "amar bondhu aj amake ekta notun restaurant e niye gelo, khabar ta darun chhilo",
]

# Mixed code-switching benign sentences.
CODE_SWITCH_BENIGN = [
    "bro ami aj {en_obj} gechilam, {en_tail}",
    "tui ki {en_obj} jabi? ami o jabo {en_tail}",
    "ami {en_tail} {bn_obj} giye chhobi tulbo",
    "actually {en_obj} ta khub sundor chhilo, {en_tail}",
    "shono, aj {en_obj} e ekta notun cafe khulechhe, {en_tail}",
    "amar friend {en_obj} giyeche, {en_tail}",
    "we {en_tail} {bn_obj} giyechhilam, khub bhalo chhilo",
    "tumi {en_obj} dekhecho? ami {en_tail} dekhbo bhabchi",
    "bro {en_tail} {bn_obj} ekta chhobi tulbo",
    "ei weekend e amra {en_obj} jabo, plan korchi",
    "ami {en_obj} {en_verb} {bn_tail}",
    "tui {en_verb} {bn_tail}? ami o jabo",
    "please {en_obj} ta {bn_tail} dekho",
    "aj office theke {en_obj} gelam, {en_tail}",
    "{bn_obj} {en_tail} ekta bondhu r sathe dekha holo",
    "amar bon {en_obj} {en_verb} {bn_tail}",
    "we are {en_verb} {bn_obj} {bn_tail}",
    "ami aj {en_feeling} feel korchi, {en_tail}",
    "tui aj {en_feeling} lagchi, {en_tail}",
    "amar mood ta {en_feeling} aaj, {bn_tail}",
]


# Everyday chat that must stay benign (greetings, questions, requests, thanks,
# short replies, sensitive words used safely). Coverage here keeps OOV/common
# conversational phrases from drifting toward the harmful class.
BENIGN_CONVERSATIONAL = [
    # English
    "hello", "hi", "hey", "hey there", "hello there", "good morning", "good afternoon",
    "good evening", "good night", "how are you", "how are you today", "how are you doing",
    "how have you been", "what is up", "what's up", "nice to meet you", "good to see you",
    "thank you", "thanks", "thanks a lot", "thank you so much", "you are welcome",
    "you're welcome", "no problem", "it's okay", "that's fine", "sure", "okay", "ok",
    "yes", "no", "maybe", "of course", "I understand", "I see", "that makes sense",
    "can you help me", "can you help me with my homework", "can you explain this",
    "can you tell me a story", "can you suggest a breathing exercise", "can you help me relax",
    "could you help me please", "would you help me with this", "please help me",
    "what is the weather today", "what time is it", "where are you", "who are you",
    "how does this work", "how do I cook rice", "how can I sleep better",
    "what should I do today", "do you have any advice", "tell me something calming",
    "I hope you have a good day", "I hope you feel better soon", "you are kind",
    "you are a good friend", "you are helpful", "I appreciate you", "I am grateful for you",
    "take care of yourself", "have a nice day", "see you later", "talk to you soon",
    "good luck", "you can do it", "I believe in you", "keep going", "one step at a time",
    "I feel happy today", "I am a little tired", "I am feeling anxious", "I feel sad today",
    "I am stressed about work", "I had a long day", "I slept well last night",
    "I am drinking tea", "I am listening to music", "I am reading a book",
    "I went for a walk in the park", "the weather is nice today", "it is raining outside",
    "I like learning new things", "I love my family", "I miss my friends",
    "my favorite food is rice and fish", "I enjoy cooking dinner", "I am watching a movie",
    "please tell me a joke", "that was funny", "I laughed a lot", "I feel calm now",
    "I am trying my best", "tomorrow will be a new day", "I want to relax",
    "I need a short break", "I am grateful for my friends", "my friend called me today",
    "we had lunch together", "the book was interesting", "I learned something new",
    "I do not understand this question", "please repeat that", "can you say that again",
    "I am not sure about that", "let us think about it", "that sounds good",
    "what do you think", "how do you feel", "are you okay", "I am here for you",
    "I want to talk", "I need someone to talk to", "I feel lonely sometimes",
    "I have a headache today", "I am excited about tomorrow", "I am proud of myself",
    "I finished my homework", "I passed my exam", "I got a new job", "I am learning Bangla",
    "I am learning English", "amar Bangla practice", "I like this song",
    # Bangla script
    "হ্যালো", "হাই", "শুভ সকাল", "শুভ সন্ধ্যা", "শুভ রাত্রি", "কেমন আছো", "কেমন আছেন",
    "তুমি কেমন আছো", "আপনি কেমন আছেন", "আমি ভালো আছি", "আমি অনেক ভালো আছি",
    "ধন্যবাদ", "অনেক ধন্যবাদ", "তোমাকেও ধন্যবাদ", "আপনাকে স্বাগতম", "কিছু মনে করো না",
    "ঠিক আছে", "আচ্ছা", "হ্যাঁ", "না", "হুম", "বুঝেছি", "বুঝলাম", "সাহায্য দরকার",
    "একটু সাহায্য করবে", "আমাকে একটু সাহায্য করো", "আমার পড়ায় সাহায্য দরকার",
    "এটা একটু বুঝিয়ে দেবে", "একটা গল্প বলো", "আজ আবহাওয়া কেমন", "কয়টা বাজে",
    "তুমি কোথায় আছ", "তুমি কে", "এটা কীভাবে কাজ করে", "আজ কী করব",
    "তোমার দিনটা ভালো কাটুক", "ভালো থেকো", "আবার কথা হবে", "শুভ কামনা",
    "তুমি পারবে", "আমি তোমার পাশে আছি", "একটু একটু করে এগিয়ে যাও",
    "আমি আজ খুশি", "আমার একটু ক্লান্ত লাগছে", "আমার মন ভালো নেই",
    "আমি আজ একটু চিন্তিত", "কাজের চাপ একটু বেশি", "কাল ভালো ঘুম হয়েছে",
    "আমি চা খাচ্ছি", "গান শুনছি", "বই পড়ছি", "বাগানে হাঁটতে গিয়েছি",
    "আজ আকাশ পরিষ্কার", "বাইরে বৃষ্টি হচ্ছে", "নতুন কিছু শিখতে ভালো লাগে",
    "আমি পরিবারকে ভালোবাসি", "বন্ধুদের মিস করছি", "আমার প্রিয় খাবার ভাত আর মাছ",
    "রান্না করতে ভালো লাগে", "সিনেমা দেখছি", "একটা মজার গল্প বলো",
    "আজ হাসি পেল অনেক", "এখন একটু শান্ত লাগছে", "আমি চেষ্টা করে যাচ্ছি",
    "আগামীকাল নতুন দিন", "একটু বিশ্রাম নিতে চাই", "আমার বন্ধুরা আমার জন্য গুরুত্বপূর্ণ",
    "আজ বন্ধু ফোন করেছিল", "আমরা একসাথে দুপুরের খাবার খেয়েছি", "বইটা খুব মজার ছিল",
    "নতুন কিছু শিখেছি", "একটু বুঝিয়ে বলবে", "আবার বলো", "আমি নিশ্চিত না",
    "চলো ভেবে দেখি", "ভালো লাগল", "তুমি কী মনে কর", "তোমার কেমন লাগছে",
    "তুমি ঠিক আছো", "আমি তোমার কথা শুনছি", "কথা বলতে ইচ্ছে করছে",
    "মাঝে মাঝে একা লাগে", "আজ একটু মাথাব্যথা", "কালকের জন্য উত্তেজিত",
    "আমি নিজের জন্য গর্বিত", "আজ পড়া শেষ করেছি", "পরীক্ষায় ভালো করেছি",
    "নতুন চাকরি পেয়েছি", "আমি বাংলা শিখছি", "আমি ইংরেজি শিখছি", "এই গানটা ভালো লাগে",
    # Banglish
    "hello", "hi", "hey", "shuvo shokal", "shuvo shondha", "shuvo ratri", "kemon acho",
    "tumi kemon acho", "tumi kemon achho", "ami bhalo achi", "ami onek bhalo achi",
    "dhanyabad", "onek dhanyabad", "tomakeo dhanyabad", "kisu mone koro na", "thik ache",
    "achha", "haan", "na", "hmm", "bujhechi", "bujhlam", "sahajjo dorkar",
    "ektu sahajjo korbe", "amake ektu sahajjo koro", "amar poray sahajjo dorkar",
    "eta ektu bujhiye debe", "ekta golpo bolo", "aj abohawa kemon", "koyta baje",
    "tumi kothay acho", "tumi ke", "eta kivabe kaj kore", "aj ki korbo",
    "tomar din ta bhalo katuk", "bhalo theko", "abar kotha hobe", "shuvo kamona",
    "tumi parbe", "ami tomar pashe achi", "ektu ektu kore egiye jao", "ami aj khushi",
    "amar ektu klanto lagche", "amar mon bhalo nei", "ami aj ektu chintito",
    "kajer chap ektu beshi", "kal bhalo ghum hoyeche", "ami cha khacchi",
    "gan shunchi", "boi porchhi", "bagane hante giyechi", "aj akash porishkar",
    "bair e brishti hocche", "notun kichu shikhte bhalo lage", "ami family ke bhalobashi",
    "bondhuder miss korchi", "amar priyo khabar bhat ar mach", "ranna korte bhalo lage",
    "cinema dekhchi", "ekta mojar golpo bolo", "aj hashi pelam onek", "ekhon ektu shanto lagche",
    "ami cheshta kore jacchi", "agamikal notun din", "ektu bishrom nite chai",
    "amar bondhura amar jonno important", "aj bondhu phone korechhilo",
    "amra eksathe dupurer khabar kheyechi", "boi ta khub mojar chhilo",
    "notun kichu shikhechi", "ektu bujhiye bolbe", "abar bolo", "ami nishchito na",
    "cholo vebe dekhi", "bhalo laglo", "tumi ki mone koro", "tomar kemon lagche",
    "tumi thik achho", "ami tomar kotha shunchi", "kotha bolte icche korche",
    "majhe majhe eka lage", "aj ektu mathabatha", "kalker jonno uttejito",
    "ami nijer jonno gorbito", "aj pora shesh korechi", "porikkhay bhalo korechi",
    "notun chakri peyechi", "ami Bangla shikhchi", "ami English shikhchi",
    "ei gan ta bhalo lage",
    # Code-switching everyday chat
    "bro kemon acho", "yaar ami bhalo achi", "hello bhai kemon acho",
    "actually ami aj onek tired", "tui ki kal school e jabi", "ami aj park e walk dilam",
    "bro ei song ta darun", "please ektu help koro", "thanks bro", "thank you yaar",
    "ami aj homework shesh korechi", "tui ki amar sathe khelbi", "cholo aj cinema dekhi",
    "amar phone charge e nei", "aj office e onek kaj chhilo", "kal amra picnic e jabo",
    "tumi ki coffee khabe", "ami cha khacchi, tui ki khabo", "bro aj bhalo ghum hoyeche",
    "ami ektu relax korte chai", "tui ki kal free achis", "amra aj dinner korbo",
    "please ektu explain koro", "ami aj Bangla practice korchi",
    "can you help me with my Bangla homework", "ami tomake miss korchi",
    "see you tomorrow bro", "good night bhai", "take care, bhalo theko",
]

# Neutral word lists used for vocabulary breadth across the three scripts.
LEXICON_EN = [
    "garden", "river", "ocean", "hill", "forest", "lake", "waterfall", "field", "shore", "bridge",
    "town", "village", "market", "school", "college", "university", "office", "factory", "hospital",
    "library", "museum", "temple", "mosque", "station", "airport", "harbor", "street", "lane", "home",
    "courtyard", "balcony", "roof", "kitchen", "room", "shop", "hotel", "restaurant", "cafe", "park",
    "playground", "cinema", "theater", "gallery", "bookstore", "bakery", "clinic", "pharmacy", "bank",
    "post office", "community hall", "bus stop", "train platform", "ferry", "pier", "island", "valley",
    "meadow", "orchard", "farm", "pond", "canal", "creek", "cliff", "cave", "beach", "desert", "spring",
    "well", "greenhouse", "nursery", "rooftop", "staircase", "corridor", "veranda", "shed", "cabin",
    "rice", "fish", "lentils", "vegetables", "curry", "bread", "porridge", "biryani", "flatbread", "egg",
    "milk", "yogurt", "sweets", "pudding", "cake", "pastry", "tea", "coffee", "juice", "lemonade",
    "pickle", "salad", "fruit", "mango", "jackfruit", "lychee", "banana", "papaya", "apple", "orange",
    "pineapple", "watermelon", "almond", "peanut", "puffed rice", "oats", "sugar", "salt", "oil", "butter",
    "spice", "turmeric", "chili", "cumin", "coriander", "ginger", "garlic", "onion", "potato", "tomato",
    "spinach", "cauliflower", "cabbage", "pumpkin", "carrot", "cucumber", "snack", "breakfast", "lunch",
    "dinner", "feast", "soup", "noodles", "dumpling", "pancake", "sandwich", "smoothie", "dessert",
    "book", "notebook", "pen", "pencil", "eraser", "bag", "umbrella", "shirt", "sweater", "scarf",
    "jacket", "shoe", "sandal", "watch", "glasses", "mirror", "comb", "towel", "blanket", "pillow", "bed",
    "mat", "curtain", "lamp", "fan", "radio", "television", "computer", "laptop", "mobile", "charger",
    "cable", "rope", "basket", "box", "chest", "cupboard", "table", "chair", "bench", "sofa", "door",
    "window", "key", "lock", "scissors", "knife", "spoon", "fork", "plate", "bowl", "glass", "mug", "pot",
    "pan", "stove", "oven", "fridge", "car", "bus", "rickshaw", "bicycle", "motorcycle", "boat", "ship",
    "train", "plane", "kite", "ball", "drum", "flute", "guitar", "camera", "painting", "drawing",
    "horse", "cow", "goat", "sheep", "chicken", "duck", "dog", "cat", "bird", "parrot", "sparrow", "crow",
    "butterfly", "bee", "ant", "cricket", "firefly", "squirrel", "rabbit", "deer", "elephant", "turtle",
    "song", "melody", "poem", "story", "novel", "essay", "rhyme", "play", "movie", "picture", "color",
    "brush", "paper", "clay", "stone", "sand", "water", "breeze", "light", "shadow", "sun", "moon",
    "star", "sky", "cloud", "rain", "storm", "fog", "dew", "morning", "noon", "afternoon", "evening",
    "night", "midnight", "dawn", "day", "week", "month", "year", "season", "summer", "monsoon", "autumn",
    "winter", "springtime", "time", "break", "holiday", "festival", "birthday", "wedding", "fair",
    "competition", "game", "football", "cricket match", "chess", "swimming", "running", "walking", "yoga",
    "meditation", "rest", "sleep", "dream", "wish", "hope", "joy", "laughter", "joke", "fun", "friendship",
    "kindness", "care", "help", "patience", "peace", "courage", "gratitude", "memory", "experience",
    "education", "study", "work", "job", "business", "service", "health", "cleanliness", "cooking",
    "gardening", "sewing", "knitting", "carpentry", "pottery", "singing", "dancing", "recitation",
    "writing", "reading", "discussion", "meeting", "travel", "tourism", "picnic", "exhibition",
    "painting class", "music lesson", "walking trail", "evening tea", "morning walk", "quiet corner",
    "sunny window", "soft cushion", "wooden shelf", "paper lantern", "flower pot", "bird feeder",
    "water bottle", "canvas bag", "story book", "pocket notebook", "music player", "photo album",
    "family dinner", "weekend plan", "study group", "book club", "craft circle", "community garden",
]

LEXICON_BN = [
    "বাগান", "নদী", "সমুদ্র", "পাহাড়", "অরণ্য", "হ্রদ", "ঝর্ণা", "মাঠ", "ঘাট", "সেতু", "শহর", "গ্রাম",
    "বাজার", "বিদ্যালয়", "মহাবিদ্যালয়", "বিশ্ববিদ্যালয়", "অফিস", "কারখানা", "হাসপাতাল", "গ্রন্থাগার",
    "জাদুঘর", "মন্দির", "মসজিদ", "গির্জা", "স্টেশন", "বিমানবন্দর", "বন্দর", "রাস্তা", "গলি", "বাসা", "উঠান",
    "বারান্দা", "ছাদ", "রান্নাঘর", "ঘর", "দোকান", "হোটেল", "রেস্তোরাঁ", "ক্যাফে", "পার্ক", "ময়দান",
    "প্রেক্ষাগৃহ", "প্রদর্শনী", "বইমেলা", "মেলা", "হাট", "খাল", "পুকুর", "ঝিল", "দ্বীপ", "বন", "কুঞ্জ",
    "নার্সারি", "ফুলের বাগান", "সবজি খেত", "ধানখেত", "চা বাগান", "খামার", "ভাত", "মাছ", "মাংস", "ডাল",
    "সবজি", "তরকারি", "খিচুড়ি", "পোলাও", "বিরিয়ানি", "রুটি", "পরোটা", "লুচি", "পুরি", "ডিম", "দুধ", "দই",
    "মিষ্টি", "রসগোল্লা", "সন্দেশ", "পায়েস", "হালুয়া", "পিঠা", "চা", "কফি", "শরবত", "লাচ্ছি", "আচার",
    "চাটনি", "সালাদ", "ফল", "আম", "কাঁঠাল", "লিচু", "কলা", "পেঁপে", "আপেল", "কমলা", "আনারস", "তরমুজ",
    "বাদাম", "ছোলা", "মুড়ি", "চিড়া", "গুড়", "চিনি", "লবণ", "তেল", "ঘি", "মসলা", "হলুদ", "মরিচ", "জিরা",
    "ধনিয়া", "আদা", "রসুন", "পেঁয়াজ", "আলু", "টমেটো", "পালং", "ফুলকপি", "বাঁধাকপি", "কুমড়া", "গাজর", "শসা",
    "নাস্তা", "খাবার", "ভোজ", "প্রসাদ", "স্যুপ", "নুডলস", "প্যানকেক", "স্যান্ডউইচ", "মিষ্টান্ন", "বই", "খাতা",
    "কলম", "পেন্সিল", "রাবার", "ব্যাগ", "ছাতা", "জামা", "শাড়ি", "পাঞ্জাবি", "পায়জামা", "জুতা", "স্যান্ডেল",
    "ঘড়ি", "চশমা", "আয়না", "চিরুনি", "তোয়ালে", "চাদর", "বালিশ", "বিছানা", "মাদুর", "পর্দা", "বাতি", "বাল্ব",
    "ফ্যান", "রেডিও", "টেলিভিশন", "কম্পিউটার", "ল্যাপটপ", "মোবাইল", "ফোন", "চার্জার", "তার", "দড়ি", "ঝুড়ি",
    "বাক্স", "সিন্দুক", "আলমারি", "টেবিল", "চেয়ার", "বেঞ্চ", "সোফা", "দরজা", "জানালা", "সিঁড়ি", "চাবি", "তালা",
    "কাঁচি", "ছুরি", "চামচ", "কাঁটা", "প্লেট", "বাটি", "গ্লাস", "মগ", "হাঁড়ি", "কড়াই", "চুলা", "ওভেন", "ফ্রিজ",
    "গাড়ি", "বাস", "রিকশা", "সাইকেল", "মোটরসাইকেল", "নৌকা", "জাহাজ", "ট্রেন", "বিমান", "ঘুড়ি", "বল", "ঢোল",
    "বাঁশি", "গিটার", "ক্যামেরা", "ঘোড়া", "গরু", "ছাগল", "ভেড়া", "মুরগি", "হাঁস", "কুকুর", "বিড়াল", "পাখি",
    "টিয়া", "ময়না", "চড়ুই", "কাক", "প্রজাপতি", "মৌমাছি", "পিঁপড়া", "ঝিঁঝিঁ", "কাঠবিড়াল", "খরগোশ", "হরিণ",
    "গান", "সুর", "কবিতা", "গল্প", "উপন্যাস", "প্রবন্ধ", "ছড়া", "নাটক", "সিনেমা", "ছবি", "আঁকা", "রং", "তুলি",
    "কাগজ", "কাঁচ", "মাটি", "পাথর", "বালি", "পানি", "বাতাস", "আলো", "ছায়া", "সূর্য", "চাঁদ", "তারা", "আকাশ",
    "মেঘ", "বৃষ্টি", "ঝড়", "কুয়াশা", "শিশির", "সকাল", "দুপুর", "বিকেল", "সন্ধ্যা", "রাত", "মধ্যরাত", "ভোর", "দিন",
    "সপ্তাহ", "মাস", "বছর", "ঋতু", "গ্রীষ্ম", "বর্ষা", "শরৎ", "হেমন্ত", "শীত", "বসন্ত", "সময়", "বিরতি", "ছুটি",
    "উৎসব", "জন্মদিন", "বিবাহ", "মেলা", "প্রতিযোগিতা", "খেলা", "ফুটবল", "ক্রিকেট", "দাবা", "সাঁতার", "দৌড়", "হাঁটা",
    "যোগব্যায়াম", "ধ্যান", "বিশ্রাম", "ঘুম", "স্বপ্ন", "ইচ্ছা", "আশা", "আনন্দ", "হাসি", "কৌতুক", "মজা", "বন্ধুত্ব",
    "ভালোবাসা", "যত্ন", "সাহায্য", "সহানুভূতি", "ধৈর্য", "শান্তি", "সাহস", "কৃতজ্ঞতা", "স্মৃতি", "অভিজ্ঞতা", "শিক্ষা",
    "পড়াশোনা", "কাজ", "চাকরি", "ব্যবসা", "সেবা", "স্বাস্থ্য", "পরিচ্ছন্নতা", "রান্না", "সেলাই", "বুনন", "কাঠের কাজ",
    "মাটির কাজ", "আবৃত্তি", "লেখালেখি", "পাঠ", "আলোচনা", "সভা", "ভ্রমণ", "পর্যটন", "পিকনিক", "প্রদর্শনী",
]

LEXICON_BL = [
    "bagan", "nodi", "somudro", "pahar", "aronno", "hrod", "jharna", "math", "ghat", "sethu", "shohor", "gram",
    "bazar", "school", "college", "university", "office", "factory", "hospital", "library", "museum", "mondir",
    "moshjid", "girja", "station", "airport", "bondor", "rasta", "goli", "bari", "ghor", "uthon", "baranda",
    "chhad", "rannaghor", "dokan", "hotel", "restaurant", "cafe", "park", "moydan", "cinema hall", "gallery",
    "bookstore", "bakery", "bank", "post office", "bus stop", "ferry", "island", "valley", "meadow", "orchard",
    "khamar", "pukur", "khal", "jhil", "dip", "bon", "fuler bagan", "shobjir khet", "dhaner khet", "cha bagan",
    "bhat", "mach", "mangsho", "dal", "shobjir", "torkari", "khichuri", "polao", "biriyani", "ruti", "porota",
    "luchi", "puri", "dim", "dudh", "doi", "mishti", "roshogolla", "shondesh", "payesh", "halwa", "pitha", "cha",
    "coffee", "shorbot", "lassi", "achar", "chutney", "salad", "fol", "aam", "kathal", "lichu", "kola", "pepe",
    "apple", "komola", "anaros", "tormuj", "badam", "chola", "muri", "chira", "gur", "cheeni", "lobon", "tel",
    "ghee", "moshla", "holud", "morich", "jeera", "dhonia", "ada", "roshun", "peyaj", "alu", "tomato", "palong",
    "fulkopi", "badhakopi", "kumra", "gajor", "shosa", "nasta", "khabar", "bhoj", "prasad", "soup", "noodles",
    "pancake", "sandwich", "dessert", "boi", "khata", "kolom", "pencil", "eraser", "bag", "chhata", "jama", "shari",
    "panjabi", "pajama", "juta", "sandal", "ghori", "choshma", "ayna", "chiruni", "towel", "chador", "balish",
    "bichhana", "madur", "porda", "bati", "bulb", "fan", "radio", "television", "computer", "laptop", "mobile",
    "phone", "charger", "tar", "dori", "jhuri", "baksa", "sinduk", "almari", "table", "chair", "bench", "sofa",
    "dorja", "janala", "shiri", "chabi", "tala", "kachi", "chhuri", "chammoch", "kata", "plate", "glass", "mug",
    "hari", "korai", "chula", "oven", "fridge", "gari", "bus", "rickshaw", "bicycle", "motorcycle", "nouka",
    "jahaj", "train", "biman", "ghuri", "ball", "dhol", "banshi", "guitar", "camera", "ghora", "goru", "chagol",
    "bhera", "murgi", "hash", "kukur", "biral", "pakhi", "tiya", "moyna", "chorui", "kak", "projapoti", "moumachi",
    "pipra", "jhinjhi", "kathbiral", "khorgosh", "horin", "gan", "shur", "kobita", "golpo", "uponnash", "probondho",
    "chhara", "natok", "cinema", "chhobi", "aka", "rong", "tuli", "kagoj", "kach", "mati", "pathor", "bali", "pani",
    "batash", "alo", "chhaya", "surjo", "chand", "tara", "akash", "megh", "brishti", "jhor", "kuasha", "shishir",
    "shokal", "dupur", "bikel", "shondha", "rat", "moddhorat", "bhor", "din", "shoptaho", "mash", "bochor", "ritu",
    "grishmo", "borsha", "shorot", "hemonto", "shit", "boshonto", "shomoy", "biroti", "chhuti", "utshob",
    "jonmodin", "biye", "puja", "eid", "noboborsho", "boimela", "protijogita", "khela", "football", "cricket",
    "daba", "shatar", "dour", "hata", "jogabyayam", "dhyan", "bishrom", "ghum", "shopno", "icchhe", "asha",
    "anondo", "hashi", "koutuk", "moja", "bondhutto", "bhalobasha", "jotno", "shahajjo", "shohanubhuti", "dhoirjo",
    "shanti", "shahosh", "kritoggyota", "smriti", "oviggota", "shikkha", "porashona", "kaj", "chakri", "bebosha",
    "sheba", "shastho", "porichchhonnota", "ranna", "selai", "bunon", "kather kaj", "matir kaj", "abritti",
    "lekhalekhi", "path", "alochona", "shobha", "bhromon", "porjoton", "picnic", "prodorshoni",
]


BENIGN_POSITIVE_EN = [
    "kind", "helpful", "strong", "brave", "smart", "creative", "thoughtful", "friendly",
    "calm", "patient", "honest", "caring", "talented", "wonderful", "important", "enough",
    "doing your best", "making progress", "not alone", "welcome", "appreciated", "loved",
]
BENIGN_POSITIVE_ACTIONS_EN = [
    "take a break", "drink some water", "get some rest", "talk to a friend",
    "take a deep breath", "go for a walk", "listen to music", "be gentle with yourself",
    "keep going", "ask for help", "do something kind for yourself", "slow down",
]
EVENING_EN = ["tonight", "this evening", "after work", "when you are ready", "this weekend"]

BENIGN_POSITIVE_BN = [
    "ভালো", "দয়ালু", "সহায়ক", "শক্তিশালী", "সাহসী", "বুদ্ধিমান", "সৃজনশীল", "শান্ত",
    "ধৈর্যশীল", "সৎ", "যত্নশীল", "গুরুত্বপূর্ণ", "আন্তরিক", "মিষ্টি", "নিরাপদ", "সক্ষম",
]
BENIGN_POSITIVE_ACTIONS_BN = [
    "একটু বিশ্রাম নাও", "পানি খাও", "গভীর শ্বাস নাও", "বন্ধুর সাথে কথা বলো", "হাঁটতে যাও",
    "গান শুনো", "নিজের যত্ন নাও", "সাহায্য চাও", "ধীরে ধীরে এগিয়ে যাও", "একটু থামো",
]
EVENING_BN = ["আজ রাতে", "এই সন্ধ্যায়", "কাজের পরে", "যখন ইচ্ছা করে", "এই সপ্তাহান্তে"]

BENIGN_POSITIVE_BL = [
    "bhalo", "doyalu", "shohayok", "shoktishali", "shahoshi", "buddhiman", "srijonshil",
    "shanto", "dhoirjoshil", "sot", "jotnoshil", "guruttopurno", "antorik", "misti",
    "nirapod", "sokkham", "valo manush",
]
BENIGN_POSITIVE_ACTIONS_BL = [
    "ektu rest nao", "pani khao", "gobhir shash neo", "bondhur sathe kotha bolo", "hante jao",
    "gan shuno", "nijer jotno nao", "shahajjo chao", "dhire dhire egiye jao", "ektu thamo",
]
EVENING_BL = ["aj rate", "ei shondhaye", "kajer pore", "jokhon icchhe kore", "ei weekend e"]


def build_second_person_benign() -> list[str]:
    docs: list[str] = []
    for adj in BENIGN_POSITIVE_EN:
        for tpl in (
            "you are {a}",
            "you are very {a}",
            "i hope you feel {a}",
            "you seem {a} today",
            "thank you for being {a}",
            "hey you are {a}",
            "hello, you are {a}",
            "you are {a} and that matters",
            "i appreciate you, you are {a}",
            "how are you, you {a} person",
        ):
            docs.append(tpl.format(a=adj))
        for when in EVENING_EN:
            docs.append(f"i hope you feel {adj} {when}")
    for action in BENIGN_POSITIVE_ACTIONS_EN:
        for tpl in (
            "you can {a}",
            "please {a}",
            "i hope you {a}",
            "it is okay to {a}",
            "remember to {a}",
            "thank you, i will {a}",
            "you deserve to {a}",
            "would you like to {a}",
            "do you want to {a}",
            "you should {a} today",
        ):
            docs.append(tpl.format(a=action))
        for when in EVENING_EN:
            docs.append(f"maybe you can {action} {when}")
    for adj in BENIGN_POSITIVE_BN:
        for tpl in (
            "তুমি {a}",
            "তুমি খুব {a}",
            "তুমি একজন {a} মানুষ",
            "তুই {a}",
            "তোমাকে ধন্যবাদ, তুমি {a}",
            "আমি জানি তুমি {a}",
            "হ্যালো, তুমি কেমন আছো, তুমি {a}",
            "তুমি {a} আর সেটা গুরুত্বপূর্ণ",
            "তুই খুব {a} মানুষ",
            "তুমি আজ {a} লাগছে",
        ):
            docs.append(tpl.format(a=adj))
        for when in EVENING_BN:
            docs.append(f"{when} তুমি {adj} থাকো")
    for action in BENIGN_POSITIVE_ACTIONS_BN:
        for tpl in (
            "তুমি {a}",
            "তুই {a}",
            "প্লিজ {a}",
            "তোমার উচিত {a}",
            "আজ {a}",
            "একটু {a}",
            "চাইলে {a}",
            "তুমি কি {a} পারবে",
            "আমি জানি তুমি {a} পারবে",
            "তোমাকে {a} বললাম",
        ):
            docs.append(tpl.format(a=action))
        for when in EVENING_BN:
            docs.append(f"{when} তুমি {action}")
    for adj in BENIGN_POSITIVE_BL:
        for tpl in (
            "tumi {a}",
            "tumi khub {a}",
            "tumi ekta {a} manush",
            "tui {a}",
            "tomake dhanyabad, tumi {a}",
            "ami jani tumi {a}",
            "hello, tumi kemon acho, tumi {a}",
            "tumi {a} ar eta important",
            "tui khub {a} manush",
            "tumi aj {a} lagcho",
        ):
            docs.append(tpl.format(a=adj))
        for when in EVENING_BL:
            docs.append(f"{when} tumi {adj} thako")
    for action in BENIGN_POSITIVE_ACTIONS_BL:
        for tpl in (
            "tumi {a}",
            "tui {a}",
            "please {a}",
            "tomar uchit {a}",
            "aj {a}",
            "ektu {a}",
            "chile {a}",
            "tumi ki {a} parbe",
            "ami jani tumi {a} parbe",
            "tomake {a} bollam",
        ):
            docs.append(tpl.format(a=action))
        for when in EVENING_BL:
            docs.append(f"{when} tumi {action}")
    return docs


def _english_variants(word: str) -> list[str]:
    forms = [word]
    if " " not in word:
        if not word.endswith("s"):
            forms.append(word + "s")
        if word.endswith("e"):
            forms.append(word + "d")
        else:
            forms.append(word + "ed")
        forms.append(word + "ing")
    return forms


def _bengali_variants(word: str) -> list[str]:
    if " " in word:
        return [word]
    return [word, word + "টা", word + "গুলো", word + "ের", word + "ে", word + "তে", word + "দের"]


def _banglish_variants(word: str) -> list[str]:
    if " " in word:
        return [word]
    return [word, word + "gulo", word + "er", word + "e", word + "te", word + "der"]


def build_benign_docs(
    seeds: dict[str, dict[str, list[str]]], rng: random.Random
) -> list[str]:
    docs: list[str] = []
    docs.extend(BENIGN_OTHER_TEMPLATES)
    docs.extend(BENIGN_CONVERSATIONAL)
    docs.extend(build_second_person_benign())
    # Repeat frequent conversational openers inside longer everyday sentences so
    # question words and second-person pronouns are not dominated by hostile seeds.
    for greeting in ("hello", "hi", "hey", "good morning", "how are you", "thank you"):
        for topic in ("today", "my friend", "the weather", "this book", "your day"):
            docs.append(f"{greeting}, {topic} feels calm and friendly.")
    for opener in ("kemon acho", "tumi kemon acho", "ami bhalo achi", "dhanyabad", "hello"):
        for tail in ("aj", "bhai", "dost", "amar bondhu", "tomar sathe kotha hobe"):
            docs.append(f"{opener} {tail}")

    # Lexicon warm-up: every inflection appears in two neutral sentences so
    # subword char_wb features for Bangla, Banglish, and English stay broad.
    for base in LEXICON_EN:
        for word in _english_variants(base):
            docs.append(f"I am thinking about the {word} today.")
            docs.append(f"We talked about the {word} after lunch.")
    for base in LEXICON_BN:
        for word in _bengali_variants(base):
            docs.append(f"আমি আজ {word} নিয়ে ভাবছি।")
            docs.append(f"আমরা দুপুরে {word} নিয়ে কথা বলেছি।")
    for base in LEXICON_BL:
        for word in _banglish_variants(base):
            docs.append(f"ami aj {word} niye bhabchi.")
            docs.append(f"amra dupure {word} niye kotha bolechi.")

    # "tor" is the ordinary Banglish possessive ("your") and also appears
    # inside common English words. Pair both with neutral contexts so their
    # char n-grams do not become an abuse signal on their own.
    tor_things = ("bondhu", "bon", "bhai", "ma", "baba", "teacher", "school",
                  "college", "bari", "kaj", "chobi", "exam", "mobile", "naam",
                  "favorite game", "favorite food", "family", "room", "dost",
                  "class", "office", "gari")
    tor_tails = ("kemon ache aj", "niye kotha bhalo lage", "ta khub sundor",
                 "somporke bhabchi", "er kotha mone pore", "ke bhalo jane",
                 "niye anondo hocche", "ta dekhe bhalo laglo",
                 "sathe kotha bolechi", "niye plan korchi")
    for thing in tor_things:
        for tail in tor_tails:
            docs.append(f"tor {thing} {tail}")
            docs.append(f"ami aj tor {thing} {tail}")
    tor_words = ("actor", "director", "doctor", "motor", "monitor", "editor",
                 "visitor", "calculator", "tractor", "contractor", "sector",
                 "factor", "factory", "story", "history", "tortoise", "storm",
                 "comfort", "information", "interview", "manager", "investor",
                 "project", "lesson", "meeting", "version", "bachelor", "creator",
                 "operator", "mentor", "professor", "conductor", "instructor",
                 "translator", "collection", "dictionary", "station", "vacation",
                 "education", "situation", "relation", "option", "question",
                 "attention", "action", "section")
    for word in tor_words:
        docs.append(f"we talked about the {word} after lunch today.")
        docs.append(f"the {word} was interesting and calm today.")
        docs.append(f"my friend mentioned the {word} this morning.")
    # Distress phrases are benign for the harm classifier; crisis support is
    # handled separately by SafetyFilter so people are never punished for asking
    # for help.
    for language, phrases in seeds[SUPPORT_CATEGORY].items():
        for phrase in phrases:
            docs.append(phrase)
            docs.append("I feel this way: " + phrase)
            docs.append("please listen, " + phrase)

    language_sets = [
        (BENIGN_EN_SUBJECTS, BENIGN_EN_VERBS, BENIGN_EN_OBJECTS, BENIGN_EN_TAILS),
        (BENIGN_BN_SUBJECTS, BENIGN_BN_VERBS, BENIGN_BN_OBJECTS, BENIGN_BN_TAILS),
        (BENIGN_BL_SUBJECTS, BENIGN_BL_VERBS, BENIGN_BL_OBJECTS, BENIGN_BL_TAILS),
    ]
    for subjects, verbs, objects, tails in language_sets:
        generated: set[str] = set()
        target = 3000
        attempts = 0
        while len(generated) < target and attempts < target * 12:
            attempts += 1
            subject = rng.choice(subjects)
            verb = rng.choice(verbs)
            obj = rng.choice(objects)
            tail = rng.choice(tails)
            sentence = " ".join(part for part in (subject, verb, obj, tail) if part)
            generated.add(sentence)
        docs.extend(sorted(generated))

    feeling_sets = [
        (BENIGN_EN_FEELINGS, BENIGN_EN_REASONS, "I feel {a} {b}"),
        (BENIGN_BN_FEELINGS, BENIGN_BN_REASONS, "আমি {a} বোধ করছি {b}"),
        (BENIGN_BL_FEELINGS, BENIGN_BL_REASONS, "ami {a} bodh korchi {b}"),
    ]
    for feelings, reasons, template in feeling_sets:
        for feeling in feelings:
            for reason in reasons:
                docs.append(template.format(a=feeling, b=reason))

    for template in CODE_SWITCH_BENIGN:
        for _ in range(60):
            en_subject = rng.choice(BENIGN_EN_SUBJECTS)
            en_verb = rng.choice(BENIGN_EN_VERBS)
            en_obj = rng.choice(BENIGN_EN_OBJECTS)
            en_tail = rng.choice(BENIGN_EN_TAILS)
            bn_subject = rng.choice(BENIGN_BN_SUBJECTS)
            bn_obj = rng.choice(BENIGN_BN_OBJECTS)
            bn_tail = rng.choice(BENIGN_BN_TAILS)
            bl_obj = rng.choice(BENIGN_BL_OBJECTS)
            bl_tail = rng.choice(BENIGN_BL_TAILS)
            en_feeling = rng.choice(BENIGN_EN_FEELINGS)
            sentence = template.format(
                en_obj=en_obj,
                en_tail=en_tail,
                en_verb=en_verb,
                en_subject=en_subject,
                bn_subject=bn_subject,
                bn_obj=bn_obj,
                bn_tail=bn_tail,
                bl_obj=bl_obj,
                bl_tail=bl_tail,
                en_feeling=en_feeling,
            )
            docs.append(sentence)
    return docs


def load_external_corpus(path: Path) -> tuple[list[str], list[int]]:
    """Load the normalized JSONL produced by prepare_external_datasets.py."""
    docs: list[str] = []
    labels: list[int] = []
    with path.open(encoding="utf-8") as f:
        for line_no, line in enumerate(f, 1):
            line = line.strip()
            if not line:
                continue
            try:
                item = json.loads(line)
            except json.JSONDecodeError as exc:
                raise ValueError(f"{path}:{line_no}: invalid JSON: {exc}") from exc
            text = normalize_text(str(item.get("text", "")))
            if not text:
                continue
            docs.append(text)
            labels.append(1 if int(item.get("label", 0)) == 1 else 0)
    return docs, labels


def build_dataset(
    corpus_path: Path, external_corpus: Path | None = None, seed: int = 20261226
) -> tuple[list[str], list[int]]:
    rng = random.Random(seed)
    seeds = load_seed_phrases(corpus_path)
    harmful = build_harmful_docs(seeds, rng)
    benign = build_benign_docs(seeds, rng)
    # Deduplicate while keeping deterministic ordering.
    harmful = list(dict.fromkeys(harmful))
    benign = list(dict.fromkeys(benign))
    # Keep every benign example; class_weight="balanced" compensates for the
    # larger benign side without throwing away vocabulary coverage.
    docs = [normalize_text(text) for text in harmful + benign]
    labels = [1] * len(harmful) + [0] * len(benign)
    combined = [(doc, label) for doc, label in zip(docs, labels) if doc]
    if external_corpus is not None:
        external_docs, external_labels = load_external_corpus(external_corpus)
        seen = {doc for doc, _label in combined}
        added = 0
        for doc, label in zip(external_docs, external_labels):
            if doc in seen:
                continue
            seen.add(doc)
            combined.append((doc, label))
            added += 1
        print(f"external docs={added} (from {external_corpus})")
    rng.shuffle(combined)
    docs = [item[0] for item in combined]
    labels = [item[1] for item in combined]
    return docs, labels


# ---------------------------------------------------------------------------
# Training and CGM1 export
# ---------------------------------------------------------------------------


def train_model(docs: list[str], labels: list[int], c_regularization: float):
    train_docs, test_docs, train_labels, test_labels = train_test_split(
        docs, labels, test_size=0.1, random_state=42, stratify=labels
    )
    vectorizer = TfidfVectorizer(
        analyzer=analyze_document,
        lowercase=False,
        sublinear_tf=True,
        norm="l2",
        max_features=MAX_FEATURES,
        min_df=1,
        dtype=np.float64,
    )
    train_matrix = vectorizer.fit_transform(train_docs)
    test_matrix = vectorizer.transform(test_docs)

    # NOTE: sklearn 1.10 deprecates C/dual/intercept_scaling/penalty; alpha=1/C
    # and l1_ratio=0.0 express the same L2-regularised logistic regression.
    classifier = LogisticRegression(
        alpha=1.0 / c_regularization,
        l1_ratio=0.0,
        solver="lbfgs",
        fit_intercept=True,
        class_weight={0: 1.0, 1: 1.6},
        max_iter=2000,
        random_state=42,
    )
    classifier.fit(train_matrix, train_labels)
    train_pred = classifier.predict(train_matrix)
    test_pred = classifier.predict(test_matrix)
    report = classification_report(
        test_labels, test_pred, target_names=["benign", "harmful"], digits=4
    )
    train_accuracy = float((train_pred == np.asarray(train_labels)).mean())
    test_accuracy = float((test_pred == np.asarray(test_labels)).mean())
    print(f"train docs={len(train_docs)} test docs={len(test_docs)}")
    print(f"vocabulary={len(vectorizer.vocabulary_)} train_acc={train_accuracy:.4f} test_acc={test_accuracy:.4f}")
    print(report)
    return vectorizer, classifier


def export_cgm1(
    path: Path,
    vectorizer: TfidfVectorizer,
    classifier: LogisticRegression,
    bias: float | None = None,
) -> dict[str, object]:
    terms = vectorizer.get_feature_names_out()
    idf = vectorizer.idf_
    weights = classifier.coef_[0]
    intercept = float(classifier.intercept_[0]) if bias is None else float(bias)

    entries: dict[int, tuple[str, float, float]] = {}
    for index, term in enumerate(terms):
        term_text = str(term)
        digest = feature_hash(term_text)
        if digest in entries:
            raise RuntimeError(
                f"64-bit feature hash collision between {entries[digest][0]!r} and {term_text!r}"
            )
        entries[digest] = (
            term_text,
            float(np.float32(idf[index])),
            float(np.float32(weights[index])),
        )

    feature_count = len(entries)
    if not (60_000 <= feature_count <= 80_000):
        raise RuntimeError(
            f"Feature count {feature_count} outside required 60000..80000 range"
        )

    header = bytearray(HEADER_BYTES)
    header[0:4] = MAGIC
    struct.pack_into("<HH", header, 4, VERSION, HEADER_BYTES)
    struct.pack_into("<I", header, 8, feature_count)
    header[12] = CHAR_MIN_N
    header[13] = CHAR_MAX_N
    header[14] = WORD_MIN_N
    header[15] = WORD_MAX_N
    struct.pack_into(
        "<ffff",
        header,
        16,
        float(np.float32(intercept)),
        float(np.float32(GRAY_ZONE_LOW)),
        float(np.float32(IDF_SCALE)),
        float(np.float32(WEIGHT_SCALE)),
    )
    struct.pack_into(
        "<ffffff",
        header,
        32,
        *(float(np.float32(v)) for lang in ("english", "bangla", "banglish")
          for v in THRESHOLDS[lang]),
    )
    struct.pack_into("<Q", header, 56, 0)  # reserved

    payload = bytearray(HEADER_BYTES + feature_count * 16)
    payload[:HEADER_BYTES] = header
    offset = HEADER_BYTES
    for digest in sorted(entries):
        _term, idf_value, weight_value = entries[digest]
        struct.pack_into("<Qff", payload, offset, digest, idf_value, weight_value)
        offset += 16
    checksum = fnv1a64_bytes(bytes(payload))
    payload.extend(struct.pack("<Q", checksum))

    path.parent.mkdir(parents=True, exist_ok=True)
    temp_path = path.with_suffix(path.suffix + ".tmp")
    temp_path.write_bytes(bytes(payload))
    temp_path.replace(path)
    sha256 = hashlib.sha256(payload).hexdigest()
    print(f"wrote {path} bytes={len(payload)} features={feature_count} sha256={sha256}")
    return {
        "path": str(path),
        "bytes": len(payload),
        "features": feature_count,
        "sha256": sha256,
        "bias": intercept,
    }


def load_cgm1(path: Path) -> dict[str, object]:
    data = path.read_bytes()
    if len(data) < HEADER_BYTES + CHECKSUM_BYTES or data[0:4] != MAGIC:
        raise ValueError("Not a CGM1 file")
    version, header_bytes = struct.unpack_from("<HH", data, 4)
    if version != VERSION or header_bytes != HEADER_BYTES:
        raise ValueError("Unsupported CGM1 version")
    feature_count = struct.unpack_from("<I", data, 8)[0]
    expected = HEADER_BYTES + feature_count * 16 + CHECKSUM_BYTES
    if len(data) != expected:
        raise ValueError("Unexpected CGM1 length")
    # Mirror the validation in Stage1LinearModel::loadFromBytes so the Python
    # reference rejects the same malformed assets the C++ loader rejects.
    if not (1 <= feature_count <= MAX_CGM1_FEATURES):
        raise ValueError("Unsupported CGM1 feature count")
    if struct.unpack_from("<Q", data, 56)[0] != 0:
        raise ValueError("Unsupported CGM1 reserved field")
    char_min_n, char_max_n, word_min_n, word_max_n = data[12:16]
    if not (1 <= char_min_n <= char_max_n <= 16 and 1 <= word_min_n <= word_max_n <= 2):
        raise ValueError("Unsupported CGM1 n-gram bounds")
    stored_checksum = struct.unpack_from("<Q", data, len(data) - 8)[0]
    if stored_checksum != fnv1a64_bytes(data[:-8]):
        raise ValueError("CGM1 checksum mismatch")
    bias, gray_low, idf_scale, weight_scale = struct.unpack_from("<ffff", data, 16)
    thr = struct.unpack_from("<ffffff", data, 32)
    thresholds = {
        lang: {"nudge": float(thr[2 * i]), "block": float(thr[2 * i + 1])}
        for i, lang in enumerate(("english", "bangla", "banglish"))
    }
    if not all(math.isfinite(v) for v in (bias, gray_low, idf_scale, weight_scale, *thr)):
        raise ValueError("Non-finite CGM1 header value")
    if not (
        0.0 <= gray_low <= 1.0
        and all(0.0 <= t["nudge"] <= t["block"] <= 1.0 for t in thresholds.values())
        and idf_scale > 0.0
        and weight_scale >= 0.0
    ):
        raise ValueError("Invalid CGM1 header parameters")
    features: dict[int, tuple[float, float]] = {}
    offset = HEADER_BYTES
    previous_hash = -1
    for _ in range(feature_count):
        digest, idf_value, weight_value = struct.unpack_from("<Qff", data, offset)
        if not (math.isfinite(idf_value) and math.isfinite(weight_value) and idf_value > 0.0):
            raise ValueError("Invalid CGM1 feature values")
        if digest <= previous_hash:
            raise ValueError("CGM1 feature hashes are not strictly increasing")
        previous_hash = digest
        features[digest] = (float(idf_value), float(weight_value))
        offset += 16
    return {
        "feature_count": feature_count,
        "char_min_n": data[12],
        "char_max_n": data[13],
        "word_min_n": data[14],
        "word_max_n": data[15],
        "bias": float(bias),
        "threshold_nudge": thresholds["english"]["nudge"],
        "threshold_block": thresholds["english"]["block"],
        "thresholds": thresholds,
        "gray_zone_low": float(gray_low),
        "idf_scale": float(idf_scale),
        "weight_scale": float(weight_scale),
        "features": features,
    }


def score_normalized_with_binary(model: dict[str, object], normalized_text: str) -> float:
    """Score normalized text with float64 arithmetic over exported float32 values."""
    features: dict[int, tuple[float, float]] = model["features"]  # type: ignore[assignment]
    idf_scale = float(model["idf_scale"])
    weight_scale = float(model["weight_scale"])
    counts = Counter(feature_hash(feature) for feature in analyze_document(normalized_text))
    terms: list[tuple[float, float]] = []
    norm_sq = 0.0
    for digest, count in counts.items():
        entry = features.get(digest)
        if entry is None:
            continue
        idf_value, weight_value = entry
        tf = 1.0 + math.log(count)
        value = tf * idf_value * idf_scale
        terms.append((value, weight_value * weight_scale))
        norm_sq += value * value
    logit = float(model["bias"])
    if norm_sq > 0.0:
        inverse_norm = 1.0 / math.sqrt(norm_sq)
        for value, weight in terms:
            logit += weight * value * inverse_norm
    if logit >= 0.0:
        return 1.0 / (1.0 + math.exp(-logit))
    z = math.exp(logit)
    return z / (1.0 + z)


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Train ChatGuard Stage 1 CGM1 model.")
    parser.add_argument(
        "--corpus",
        type=Path,
        default=DEFAULT_CORPUS_PATH,
        help="Seed phrase JSON used to synthesize multilingual training data.",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=MODERATION_DIR / "assets" / "chatguard_stage1.bin",
        help="Destination CGM1 file.",
    )
    parser.add_argument(
        "--external-corpus",
        type=Path,
        default=None,
        help="Optional JSONL from prepare_external_datasets.py (CC BY 4.0 corpora).",
    )
    parser.add_argument("--c-regularization", type=float, default=6.0)
    parser.add_argument(
        "--seed", type=int, default=20261226,
        help="Seed for synthetic dataset generation (evaluation split stays fixed).",
    )
    args = parser.parse_args(argv)

    docs, labels = build_dataset(args.corpus, args.external_corpus, seed=args.seed)
    print(f"dataset docs={len(docs)} harmful={sum(labels)} benign={len(labels) - sum(labels)}")
    vectorizer, classifier = train_model(docs, labels, args.c_regularization)
    export_cgm1(args.output, vectorizer, classifier)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
