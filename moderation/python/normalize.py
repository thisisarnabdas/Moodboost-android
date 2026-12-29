#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Layer 0 text normalizer shared by training, export, and golden tests.

This file is the Python reference for core/Normalizer.cpp. Every
step and regex below must stay in lockstep with the C++ implementation.
"""

from __future__ import annotations

import argparse
import re
import sys
import unicodedata

# Zero-width characters, soft hyphen, BOM and Unicode directional marks.
_STRIPPED_CONTROLS = frozenset(
    {
        0x00AD,  # soft hyphen
        0x061C,  # Arabic letter mark
        0x200B,  # zero width space
        0x200E,  # left-to-right mark
        0x200F,  # right-to-left mark
        0x202A,  # LRE
        0x202B,  # RLE
        0x202C,  # PDF
        0x202D,  # LRO
        0x202E,  # RLO
        0x2066,  # LRI
        0x2067,  # RLI
        0x2068,  # FSI
        0x2069,  # PDI
        0xFEFF,  # BOM / zero width no-break space
    }
)
_ZWJ_ZWNJ = frozenset({0x200C, 0x200D})
_BENGALI_VIRAMA = 0x09CD

# C++ QRegularExpression uses ASCII-only \S/\d (no UseUnicodePropertiesOption).
_URL_RE = re.compile(r"(?:https?://|www\.)\S+", re.ASCII)
_EMAIL_RE = re.compile(r"[a-z0-9._%+\-]+@[a-z0-9.\-]+\.[a-z]{2,}")
_HANDLE_RE = re.compile(r"(?<![a-z0-9_])@[a-z0-9_]+")
_PHONE_RE = re.compile(r"(?<!\d)\+?\d{8,}(?!\d)", re.ASCII)


def normalize_text(text: str) -> str:
    """Normalize one message exactly like C++ chatguard::Normalizer::normalize."""
    if not text:
        return ""

    # 1. Unicode NFKC.
    current = unicodedata.normalize("NFKC", text)

    # 2. Strip zero-width characters, soft hyphen, BOM and directional marks.
    codepoints = [ord(ch) for ch in current if ord(ch) not in _STRIPPED_CONTROLS]

    # 3. Strip ZWJ/ZWNJ unless directly adjacent to the Bengali virama/hasant.
    filtered: list[int] = []
    for index, codepoint in enumerate(codepoints):
        if codepoint in _ZWJ_ZWNJ:
            prev_is_virama = index > 0 and codepoints[index - 1] == _BENGALI_VIRAMA
            next_is_virama = (
                index + 1 < len(codepoints) and codepoints[index + 1] == _BENGALI_VIRAMA
            )
            if not (prev_is_virama or next_is_virama):
                continue
        filtered.append(codepoint)

    # 4. Fold Bengali digits U+09E6..U+09EF to ASCII 0..9.
    current = "".join(
        chr(0x30 + (cp - 0x09E6)) if 0x09E6 <= cp <= 0x09EF else chr(cp)
        for cp in filtered
    )

    # 5. Lowercase Latin (str.lower mirrors QString::toLower for our test set).
    current = current.lower()

    # 6. Placeholders: URLs, e-mails, @handles, 8+ digit phone numbers.
    current = _URL_RE.sub(" <URL> ", current)
    current = _EMAIL_RE.sub(" <EMAIL> ", current)
    current = _HANDLE_RE.sub(" <USER> ", current)
    current = _PHONE_RE.sub(" <PHONE> ", current)

    # 7. Collapse runs of 3+ identical Unicode characters to 2.
    deduped: list[str] = []
    previous = ""
    run_length = 0
    for ch in current:
        if ch == previous:
            run_length += 1
        else:
            previous = ch
            run_length = 1
        if run_length <= 2:
            deduped.append(ch)

    # 8. Collapse whitespace to single ASCII spaces and trim.
    return " ".join("".join(deduped).split())



# --- Anti-evasion views ---------------------------------------------------
# Extra scored views of an already-normalized message, used by
# ModerationEngine only for gray-zone scores or when evasion markers are
# present. Code-only (no model weight), mirrored in core/Normalizer.cpp;
# tests/adversarial_cases.json locks the shared behavior down.

_LEET = {"0": "o", "1": "i", "3": "e", "4": "a", "5": "s", "7": "t", "@": "a", "$": "s"}
_HOMOGLYPHS = {
    "\u0430": "a", "\u0435": "e", "\u043e": "o", "\u0440": "p", "\u0441": "c",
    "\u0443": "y", "\u0445": "x", "\u0456": "i", "\u0455": "s", "\u04bb": "h",
    "\u03bf": "o", "\u03b1": "a", "\u03b9": "i", "\u03ba": "k", "\u03bd": "v",
    "\u03c1": "p", "\u03c4": "t", "\u03c7": "x",
}
_SPACED_RE = re.compile(r"(?<![a-z0-9])(?:[a-z0-9][ .\-_]){2,}[a-z0-9](?![a-z0-9])")


def _despace(text: str) -> str:
    def join(match: re.Match[str]) -> str:
        raw = match.group()
        if not any("a" <= ch <= "z" for ch in raw):
            return raw  # pure number sequence, e.g. counting: leave alone
        return re.sub(r"[ .\-_]", "", raw)

    return _SPACED_RE.sub(join, text)
_INTRA_PUNCT_RE = re.compile(r"(?<=[a-z])[.\-_/*](?=[a-z])")


def _leet_view(normalized: str) -> str:
    """Fold leetspeak only inside tokens that contain a Latin letter, so
    prices, years, and 'hello!' are untouched."""
    out_tokens = []
    for token in normalized.split(" "):
        if not any("a" <= ch <= "z" for ch in token):
            out_tokens.append(token)
            continue
        # Single pass over the original token (mirroring C++ leetView): '!' is
        # leet for 'i' only between original letters/digits, so id!ot folds but
        # hello! and a!@b do not.
        chars: list[str] = []
        for i, ch in enumerate(token):
            if (
                ch == "!"
                and i > 0
                and i + 1 < len(token)
                and (("a" <= token[i - 1] <= "z") or ("0" <= token[i - 1] <= "9"))
                and (("a" <= token[i + 1] <= "z") or ("0" <= token[i + 1] <= "9"))
            ):
                chars.append("i")
            else:
                chars.append(_LEET.get(ch, ch))
        out_tokens.append("".join(chars))
    return " ".join(out_tokens)


def evasion_views(normalized: str) -> list[str]:
    """Return extra views of `normalized` that differ from it (possibly [])."""
    views: list[str] = []

    def add(view: str) -> None:
        if view and view != normalized and view not in views:
            views.append(view)

    add(_leet_view(normalized))
    add("".join(_HOMOGLYPHS.get(ch, ch) for ch in normalized))
    add(_despace(normalized))
    add(_INTRA_PUNCT_RE.sub("", normalized))
    # Combined view: leet + homoglyph + de-spaced + de-punctuated, for
    # stacked evasions such as '1 d 1 0 t' after leet folding.
    combined = _leet_view("".join(_HOMOGLYPHS.get(ch, ch) for ch in normalized))
    combined = _leet_view(_despace(combined))
    combined = _INTRA_PUNCT_RE.sub("", combined)
    add(combined)
    return views


def has_evasion_markers(normalized: str) -> bool:
    return bool(evasion_views(normalized))

# --- Banglish folding view ------------------------------------------------
# Extra scored view canonicalizing Romanized-Bangla spelling variants
# (bokaa/buka -> boka, shoytan variants, doubled vowels, ph->f, z->j).
# Latin-script tokens only; Bangla script passes through untouched.
# English exceptions protect common words (school/phone/zoo/ship).
# Mirrored in core/Normalizer.cpp; keep tables in lockstep.

_BANGLISH_VARIANTS = {
    'achho': 'acho', 'acho o': 'acho', 'achoo': 'acho',
    'akhoni': 'ekhoni', 'akta': 'ekta', 'amar i': 'amar',
    'ami i': 'ami', 'amii': 'ami', 'amr': 'amar',
    'atmahatya a': 'atmahatya', 'atmahatyaa': 'atmahatya', 'atmohotya': 'atmahatya',
    'attohotta': 'atmahatya', 'baaje': 'baje', 'bachte': 'bante',
    'baje e': 'baje', 'bante e': 'bante', 'bhaloi': 'bhalo',
    'bhaloo': 'bhalo', 'binamulle e': 'binamulle', 'binamulye': 'binamulle',
    'boka a': 'boka', 'bokaa': 'boka', 'bokka': 'boka',
    'bose e': 'bose', 'boshe': 'bose', 'buka': 'boka',
    'chaai': 'chai', 'chai i': 'chai', 'chhobi': 'chobi',
    'chhuri': 'churi', 'chobi i': 'chobi', 'chobii': 'chobi',
    'chup p': 'chup', 'chupkor': 'chup kor', 'chupp': 'chup',
    'churi i': 'churi', 'click k': 'click', 'dhore e': 'dhore',
    'druto o': 'druto', 'ekhn': 'ekhon', 'ekhoni i': 'ekhoni',
    'ekta a': 'ekta', 'ektaa': 'ekta', 'faltu u': 'faltu',
    'faltuu': 'faltu', 'felbo o': 'felbo', 'felboo': 'felbo',
    'free e': 'free', 'fri': 'free', 'gaali': 'gali',
    'gadha a': 'gadha', 'gadhaa': 'gadha', 'gali i': 'gali',
    'ghore e': 'ghore', 'goru u': 'goru', 'harami i': 'harami',
    'haramii': 'harami', 'hatt': 'hat', 'hocche e': 'hocche',
    'hoche': 'hocche', 'hochhe': 'hocche', 'iccha': 'icche',
    'icche e': 'icche', 'icchee': 'icche', 'jaghanno': 'joghonno',
    'jalai i': 'jalai', 'jalaiye': 'jalai', 'jaldi i': 'jaldi',
    'janowar': 'janowar', 'januar': 'janowar', 'joghonno': 'joghonno',
    'joldi': 'jaldi', 'jouno': 'youno', 'kaadbe': 'kadbe',
    'kadbe e': 'kadbe', 'kaman n': 'kaman', 'kamano': 'kaman',
    'katbo o': 'katbo', 'katboo': 'katbo', 'kemne': 'kemon',
    'kemonn': 'kemon', 'kharap p': 'kharap', 'kharapp': 'kharap',
    'khola mela': 'kholamela', 'kholamela a': 'kholamela', 'khun n': 'khun',
    'khunn': 'khun', 'kibhabe': 'kivabe', 'kibhabeh': 'kivabe',
    'kine e': 'kine', 'kino o': 'kino', 'kinun n': 'kinun',
    'kivabe e': 'kivabe', 'kivabee': 'kivabe', 'kivabeh': 'kivabe',
    'klik': 'click', 'kor': 'kor', 'koree': 'kore',
    'koro o': 'koro', 'koroo': 'koro', 'korte e': 'korte',
    'kukur r': 'kukur', 'kutta': 'kutta', 'kutta a': 'kutta',
    'lagche e': 'lagche', 'lagchhe': 'lagche', 'link k': 'link',
    'linq': 'link', 'marbo o': 'marbo', 'marboo': 'marbo',
    'mere e': 'mere', 'merefelbo': 'mere felbo', 'more e': 'more',
    'moree': 'more', 'morte e': 'morte', 'mortee': 'morte',
    'mritter r': 'mritter', 'mrittur': 'mritter', 'mullohin': 'mullohin',
    'mullohin n': 'mullohin', 'mulohin': 'mullohin', 'murkha': 'murkho',
    'murkho o': 'murkho', 'murkhoo': 'murkho', 'nangto o': 'nangto',
    'nangtoo': 'nangto', 'nengto': 'nangto', 'nijeke e': 'nijeke',
    'nijer r': 'nijer', 'nongra a': 'nongra', 'nongraa': 'nongra',
    'nungra': 'nongra', 'okejo': 'okhejo', 'okhejo o': 'okhejo',
    'pagla': 'pagol', 'pagol l': 'pagol', 'pagoll': 'pagol',
    'patao': 'pathao', 'pathaao': 'pathao', 'pathao o': 'pathao',
    'pitaabo': 'pitabo', 'pitabo': 'pitabo', 'poddhati': 'poddhoti',
    'poddhoti i': 'poddhoti', 'ses': 'sesh', 'sesh sh': 'sesh',
    'shaitan': 'shoytan', 'shesh': 'sesh', 'shohoje': 'sohoje',
    'shono o': 'shono', 'shotti': 'sotti', 'shoytan': 'shoytan',
    'shuno': 'shono', 'sohoje e': 'sohoje', 'sono': 'shono',
    'sotti i': 'sotti', 'sotyi': 'sotti', 'soytan': 'shoytan',
    'taka a': 'taka', 'takaa': 'taka', 'tke': 'toke',
    'tmi': 'tumi', 'tmke': 'tomake', 'tmr': 'tomar',
    'tokei': 'toke', 'tomakei': 'tomake', 'torr': 'tor',
    'tuii': 'tui', 'tumee': 'tumi', 'tumi i': 'tumi',
    'tumii': 'tumi', 'upai': 'upay', 'upay y': 'upay',
    'valo': 'bhalo', 'youno o': 'youno',
}
_ENGLISH_EXCEPTIONS = frozenset({
    'age', 'ago', 'agree', 'already', 'also', 'always',
    'amazing', 'away', 'because', 'bee', 'been', 'before',
    'better', 'between', 'book', 'brother', 'cash', 'chance',
    'change', 'chat', 'check', 'cheese', 'chicken', 'child',
    'children', 'choose', 'church', 'cool', 'crazy', 'day',
    'deep', 'degree', 'dinner', 'door', 'ear', 'eat',
    'either', 'english', 'eye', 'father', 'feed', 'feel',
    'finish', 'fish', 'floor', 'follow', 'food', 'free',
    'good', 'green', 'happy', 'he', 'hello', 'help',
    'here', 'home', 'hope', 'house', 'how', 'job',
    'keep', 'lazy', 'letter', 'little', 'look', 'may',
    'meet', 'moon', 'mother', 'need', 'neither', 'noon',
    'other', 'phone', 'photo', 'photos', 'phrase', 'physical',
    'play', 'please', 'pool', 'poor', 'pretty', 'push',
    'really', 'room', 'say', 'school', 'sea', 'see',
    'seed', 'seem', 'shall', 'share', 'she', 'ship',
    'shop', 'short', 'should', 'show', 'shut', 'size',
    'sleep', 'soon', 'sorry', 'stay', 'street', 'summer',
    'tea', 'than', 'thanks', 'that', 'the', 'them',
    'then', 'these', 'they', 'thing', 'think', 'this',
    'those', 'three', 'through', 'today', 'together', 'tomorrow',
    'tool', 'tree', 'wash', 'way', 'weather', 'week',
    'what', 'when', 'where', 'whether', 'which', 'who',
    'why', 'winter', 'wish', 'with', 'without', 'yellow',
    'yes', 'you', 'your', 'yours', 'zero', 'zone',
    'zoo',
})
_LATIN_TOKEN_RE = re.compile(r"^[a-z][a-z']*$")


def _fold_token(token: str) -> str:
    if token in _ENGLISH_EXCEPTIONS:
        return token
    if token in _BANGLISH_VARIANTS:
        return _BANGLISH_VARIANTS[token]
    if not _LATIN_TOKEN_RE.match(token):
        return token
    t = token
    t = t.replace("chh", "ch")
    t = t.replace("ph", "f")
    t = t.replace("sh", "s")
    t = t.replace("zh", "j")
    t = t.replace("z", "j")
    t = t.replace("hh", "h")
    if len(t) > 3 and t.endswith("h") and t[-2] in "aeiou":
        t = t[:-1]
    t = re.sub(r"([aeiou])\1+", r"\1", t)
    t = re.sub(r"([bcdfgjklmnpqrstvwx])\1+", r"\1", t)
    if t in _BANGLISH_VARIANTS:
        return _BANGLISH_VARIANTS[t]
    if t in _ENGLISH_EXCEPTIONS:
        return token
    return t


def fold_banglish(normalized: str) -> str:
    """Return Banglish-folded view of an already-normalized message."""
    if not normalized:
        return normalized
    return " ".join(_fold_token(tok) for tok in normalized.split(" "))


def banglish_view(normalized: str) -> list[str]:
    """Extra view list (0 or 1 entries), mirroring evasion_views()."""
    folded = fold_banglish(normalized)
    return [folded] if folded and folded != normalized else []


def has_banglish_fold_markers(normalized: str) -> bool:
    """Cheap gate: True iff folding would change some Latin token via a
    variant-dictionary hit, a Banglish digraph (chh/ph/sh/zh/z), doubled
    vowel, hh, or trailing h after a vowel. Doubled consonants alone do
    not trigger (too common in English: hello, message), so clean
    English/Bangla messages never pay for the extra scoring pass."""
    for token in normalized.split(" "):
        if token in _ENGLISH_EXCEPTIONS or not _LATIN_TOKEN_RE.match(token):
            continue
        if token in _BANGLISH_VARIANTS:
            return True
        if any(d in token for d in ("chh", "ph", "sh", "zh", "z", "hh")):
            return True
        if re.search(r"([aeiou])\1", token):
            return True
        if len(token) > 3 and token.endswith("h") and token[-2] in "aeiou":
            return True
    return False

def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Normalize text for ChatGuard.")
    parser.add_argument("text", nargs="?", help="text to normalize (default: stdin)")
    args = parser.parse_args(argv)
    source = args.text if args.text is not None else sys.stdin.read()
    sys.stdout.write(normalize_text(source) + "\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
