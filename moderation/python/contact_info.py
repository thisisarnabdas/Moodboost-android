#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contact-info guard mirror of core/ContactInfoGuard.cpp.

Anonymous chat must not be used to exchange links, phone numbers, or
e-mail addresses. Returns "contact_link" / "contact_phone" /
"contact_email" or None. Keep in lockstep with the C++ implementation;
tests/contact_info_cases.json locks the shared behavior down.
"""
from __future__ import annotations

import re
import unicodedata

TLDS = (
    "com|net|org|io|bd|co|uk|in|pk|np|lk|info|biz|me|tv|cc|xyz|site|online|"
    "app|dev|ai|gg|link|click|top|club|live|news|blog|shop|store|edu|gov|"
    "mil|int|asia|mobi|name|pro|travel|tech|world|today|life|fun|one|icu|"
    "buzz|ly|be|gl|gd|fm|am|to|sh|work|zone|agency|digital|media|social|chat|video|tube|watch"
)

LABEL = r"[a-z0-9](?:[a-z0-9-]*[a-z0-9])?"

# QRegularExpression in ContactInfoGuard.cpp uses ASCII-only \d/\s/\b
# (no UseUnicodePropertiesOption), hence re.ASCII alongside re.I.
_FLAGS = re.I | re.ASCII

LINK_PATTERNS = [
    # scheme (incl. hxxp evasion, spaced colon/slashes)
    re.compile(r"\b(?:https?|hxxps?|ftp)\s*:\s*/\s*/\s*\S+", _FLAGS),
    re.compile(r"\bwww\s*\.\s*\S+", _FLAGS),
    # bare domain with known TLD, optional port/path/query
    re.compile(
        rf"(?<![a-z0-9@._-]){LABEL}(?:\.{LABEL})*\.(?:{TLDS})\b"
        rf"(?::\d{{2,5}})?(?:[/?#]\S*)?",
        _FLAGS,
    ),
    # spaced / bracketed / spelled dot: example . com, example (dot) com,
    # example dot com, example ডট com
    re.compile(
        rf"\b{LABEL}\s*(?:\(\s*dot\s*\)|\[\s*dot\s*\]|\{{\s*dot\s*\}}|"
        rf"\bdot\b|ডট)\s*(?:{TLDS})\b",
        _FLAGS,
    ),
    re.compile(rf"\b{LABEL}\s+\.\s*(?:{TLDS})\b", _FLAGS),
    re.compile(rf"\b{LABEL}\s*\.\s+(?:{TLDS})\b", _FLAGS),
    # glued dotcom: exampledotcom
    re.compile(rf"\b[a-z0-9][a-z0-9-]{{2,}}dot(?:{TLDS})\b", _FLAGS),
    # IP-address URL: scheme, port, or path required (bare IPv4 may be a version)
    re.compile(
        r"(?:\b(?:https?|hxxps?|ftp)\s*:\s*/\s*/\s*)?"
        r"\b(?:(?:25[0-5]|2[0-4]\d|1?\d?\d)\.){3}(?:25[0-5]|2[0-4]\d|1?\d?\d)"
        r"(?::\d{2,5}(?:/\S*)?|/\S+)",
        _FLAGS,
    ),
    # platform-qualified handle: telegram: @name, whatsapp id name, fb profile x
    re.compile(
        r"\b(?:telegram|whatsapp|facebook|instagram|insta|fb|tg|snapchat|"
        r"discord|imo|viber|signal)\s*(?:id|username|handle|profile|account)?"
        r"\s*[:\-]?\s*@?[a-z0-9][a-z0-9._]{2,}\b",
        _FLAGS,
    ),
]

EMAIL_PATTERNS = [
    re.compile(rf"[a-z0-9._%+\-]+@[a-z0-9.\-]+\.(?:{TLDS})\b", _FLAGS),
    # name at gmail dot com / name [at] gmail [dot] com / name অ্যাট gmail ডট com
    re.compile(
        rf"\b[a-z0-9._%+\-]+\s*(?:\(\s*at\s*\)|\[\s*at\s*\]|\bat\b|অ্যাট|এট)\s*"
        rf"{LABEL}\s*(?:\(\s*dot\s*\)|\[\s*dot\s*\]|\bdot\b|ডট|\.)\s*(?:{TLDS})\b",
        _FLAGS,
    ),
]

DIGIT_WORDS = {
    # English
    "zero": "0", "oh": "0", "one": "1", "two": "2", "three": "3",
    "four": "4", "five": "5", "six": "6", "seven": "7", "eight": "8",
    "nine": "9",
    # Bangla script
    "শূন্য": "0", "এক": "1", "দুই": "2", "তিন": "3", "চার": "4",
    "পাঁচ": "5", "ছয়": "6", "সাত": "7", "আট": "8", "নয়": "9",
    # Banglish
    "shunno": "0", "shuno": "0", "ek": "1", "dui": "2", "tin": "3",
    "char": "4", "panch": "5", "pach": "5", "choy": "6", "choi": "6",
    "shat": "7", "saat": "7", "at": "8", "aat": "8", "noy": "9", "noi": "9",
}

PHONE_CONTEXT = {
    "call", "phone", "number", "mobile", "whatsapp", "contact", "nambar",
    "numberta", "phonee", "ফোন", "নম্বর", "নাম্বার", "যোগাযোগ", "কল",
}


def _prepare(text: str) -> str:
    text = unicodedata.normalize("NFKC", text)
    out = []
    for ch in text:
        if ch in "​‌‍﻿­":
            continue
        if "০" <= ch <= "৯":
            ch = chr(ord("0") + ord(ch) - ord("০"))
        out.append(ch)
    return "".join(out).lower()


def _is_phone_digits(digits: str, has_plus: bool) -> bool:
    if re.fullmatch(r"01[3-9]\d{8}", digits, re.ASCII):          # BD mobile
        return True
    if re.fullmatch(r"8801[3-9]\d{8}", digits, re.ASCII):        # BD with country code
        return True
    if re.fullmatch(r"008801[3-9]\d{8}", digits, re.ASCII):
        return True
    if has_plus and re.fullmatch(r"[1-9]\d{7,14}", digits, re.ASCII):  # intl +...
        return True
    if re.fullmatch(r"00[1-9]\d{7,13}", digits, re.ASCII):       # intl 00...
        return True
    return False


def _digit_sequences(text: str):
    """Yield (digits, has_plus, start_index) for digit runs with separators."""
    pattern = re.compile(r"(\+|00)?[\s\-()./]*(\d[\d\s\-()./]*\d|\d)", re.ASCII)
    for m in pattern.finditer(text):
        raw = m.group(0)
        digits = re.sub(r"\D", "", raw, flags=re.ASCII)
        if len(digits) < 7:
            continue
        # Reject date-like runs: yyyy-mm-dd / dd/mm/yyyy shapes.
        if re.fullmatch(r"(?:19|20)\d{2}[-/.]\d{1,2}[-/.]\d{1,2}", raw.strip(), re.ASCII):
            continue
        if re.fullmatch(r"\d{1,2}[-/.]\d{1,2}[-/.](?:19|20)\d{2}", raw.strip(), re.ASCII):
            continue
        yield digits, raw.lstrip().startswith("+"), m.start()


def _word_digit_sequences(text: str):
    """Yield (digits, token_index) for digit-word / single-digit sequences."""
    tokens = re.findall(r"[a-z]+|[\u0980-\u09ff]+|\d+", text, re.ASCII)
    seq: list[str] = []
    start = 0
    for i, tok in enumerate(tokens + [""]):
        digit = DIGIT_WORDS.get(tok)
        if digit is None and re.fullmatch(r"\d", tok, re.ASCII):
            digit = tok
        if digit is not None:
            if not seq:
                start = i
            seq.append(digit)
        else:
            if len(seq) >= 7:
                yield "".join(seq), start, tokens
            seq = []


def detect_contact_info(text: str) -> str | None:
    prepared = _prepare(text)

    for pattern in EMAIL_PATTERNS:
        if pattern.search(prepared):
            return "contact_email"
    for pattern in LINK_PATTERNS:
        if pattern.search(prepared):
            return "contact_link"

    for digits, has_plus, start in _digit_sequences(prepared):
        if _is_phone_digits(digits, has_plus):
            return "contact_phone"
        # Context-assisted: "call me 1234567" (landline-length), keyword
        # must be within the 4 tokens before the digit run.
        before = re.findall(r"[a-z]+|[\u0980-\u09ff]+|\d+", prepared[:start], re.ASCII)[-4:]
        if 7 <= len(digits) <= 15 and any(t in PHONE_CONTEXT for t in before):
            # Only when the digit run is not date/price shaped.
            if not re.fullmatch(r"(?:19|20)\d{6}", digits, re.ASCII):
                return "contact_phone"

    for digits, start, toks in _word_digit_sequences(prepared):
        if _is_phone_digits(digits, False) or _is_phone_digits("880" + digits, False):
            return "contact_phone"
        if len(digits) >= 10 and re.fullmatch(r"01[3-9]\d{8}", digits):
            return "contact_phone"
        context = toks[max(0, start - 4):start]
        if 7 <= len(digits) <= 15 and any(t in PHONE_CONTEXT for t in context):
            return "contact_phone"
    return None
