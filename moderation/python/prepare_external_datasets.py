#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Download and convert the permissively licensed external ChatGuard corpora.

Only CC BY 4.0 datasets are used so the trained model asset can be
redistributed with Moodboost under GPL-3.0-or-later. Attribution and licenses
are recorded in THIRD_PARTY_NOTICES.md at the repository root.

Noisier mixed-domain corpora and datasets with unclear redistribution terms
were evaluated and deliberately excluded from training. The retained sources
focus on harassment, sexual harassment, trolling, profanity, and Banglish chat
abuse:

- Banglish Hate Speech Dataset (CC BY 4.0) - Banglish abuse, sexual/slang types
- BanglaHarassNet (CC BY 4.0) - Bangla/Banglish harassment, cyberbullying,
  trolling, sexual harassment, and neutral chat
- ToxLex_bn (CC BY 4.0) - curated toxic Bangla bigrams (sexist, misogynist,
  vulgar, swear, body/gender/race bullying, name trolling; political/religious
  categories excluded)

Output is a JSONL file with {"text": ..., "label": 0|1, "source": ...} rows
that train_stage1.py / distill_stage2_to_stage1.py consume through
--external-corpus.

Usage:
    python moderation/python/prepare_external_datasets.py \
        --raw-dir ~/.cache/moodboost-chatguard \
        --output ~/.cache/moodboost-chatguard/external_corpus.jsonl
"""

from __future__ import annotations

import argparse
import csv
import json
import sys
import urllib.request
import warnings
import zipfile
from collections import Counter
from pathlib import Path

warnings.filterwarnings("ignore", category=UserWarning)

SCRIPT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR))
from normalize import normalize_text  # noqa: E402

MAX_CHARS = 400

FILES = {
    "banglish_hate.zip": "https://data.mendeley.com/public-api/zip/58sff5bdxd/download/1",
    "harassnet.zip": "https://data.mendeley.com/public-api/zip/cw6jrvxmhf/download/1",
    "toxlex.zip": "https://data.mendeley.com/public-api/zip/9pz8ssmc49/download/2",
}

ARCHIVES = ("banglish_hate", "harassnet", "toxlex")


def download(url: str, destination: Path) -> None:
    if destination.exists() and destination.stat().st_size > 0:
        return
    destination.parent.mkdir(parents=True, exist_ok=True)
    request = urllib.request.Request(url, headers={"User-Agent": "Moodboost-ChatGuard/1.0"})
    temp = destination.with_suffix(destination.suffix + ".part")
    with urllib.request.urlopen(request, timeout=180) as response, temp.open("wb") as out:
        while chunk := response.read(1 << 20):
            out.write(chunk)
    temp.replace(destination)


def ensure_raw(raw_dir: Path) -> None:
    for relative, url in FILES.items():
        download(url, raw_dir / relative)
    for archive in ARCHIVES:
        extracted = raw_dir / archive
        if not extracted.exists():
            with zipfile.ZipFile(raw_dir / f"{archive}.zip") as zf:
                zf.extractall(extracted)


class Rows:
    def __init__(self) -> None:
        self.rows: list[tuple[str, int, str]] = []
        self.skipped = 0
        self.seen: set[str] = set()

    def add(self, text: object, label: int, source: str) -> None:
        if not isinstance(text, str):
            return
        clean = " ".join(text.split())
        if not clean or len(clean) > MAX_CHARS:
            self.skipped += 1
            return
        key = clean.casefold()
        if key in self.seen:
            return
        self.seen.add(key)
        self.rows.append((clean, int(label), source))


def load_banglish_hate(raw_dir: Path, rows: Rows) -> None:
    folder = raw_dir / "banglish_hate"
    csv_path = next(folder.rglob("*.csv"))
    allowed_types = {"sexual", "slang", "appearance", "others"}
    with csv_path.open(encoding="utf-8-sig", errors="replace", newline="") as f:
        for item in csv.DictReader(f):
            flag = str(item.get("Hate", "")).strip().lower()
            kind = str(item.get("Type", "")).strip().lower()
            if flag == "no":
                rows.add(item.get("Comment"), 0, "banglish_hate")
            elif flag == "yes" and kind in allowed_types:
                rows.add(item.get("Comment"), 1, "banglish_hate")


def load_harassnet(raw_dir: Path, rows: Rows) -> None:
    import openpyxl  # imported lazily: only preprocessing needs openpyxl

    folder = raw_dir / "harassnet"
    toxic_files = ("Cyberbullying.xlsx", "Hate Speech.xlsx", "Sexual Harassment.xlsx", "Trolling.xlsx")
    wanted = {"Text_Content": "text", "Romanized_Text": "roman", "Harassment_Label": "label"}

    def iter_rows(path: Path):
        wb = openpyxl.load_workbook(path, read_only=True, data_only=True)
        try:
            ws = wb.worksheets[0]
            it = ws.iter_rows(values_only=True)
            next(it, None)  # sheet title row
            header = [str(cell).strip() if cell is not None else "" for cell in next(it)]
            indexes = {short: header.index(col) for col, short in wanted.items() if col in header}
            for row in it:
                if row is not None:
                    yield row, indexes
        finally:
            wb.close()

    for filename in toxic_files:
        path = next(folder.rglob(filename))
        for row, indexes in iter_rows(path):
            label = str(row[indexes["label"]] or "").strip().lower() if "label" in indexes else ""
            if label != "yes":
                continue
            rows.add(row[indexes["text"]] if "text" in indexes else None, 1, "harassnet")
            if "roman" in indexes and row[indexes["roman"]]:
                rows.add(row[indexes["roman"]], 1, "harassnet")

    neutral = next(folder.rglob("Neutral .xlsx"))
    for row, indexes in iter_rows(neutral):
        rows.add(row[indexes["text"]] if "text" in indexes else None, 0, "harassnet")
        if "roman" in indexes and row[indexes["roman"]]:
            rows.add(row[indexes["roman"]], 0, "harassnet")


TOXLEX_CATEGORIES = {
    "Sexist & Patriarchic bully",
    "Misogynist bully",
    "Vulgar, incivility & sarcasm",
    "Moral Policing & Swear",
    "Racism on Body, Gender & Color",
    "Name Trolling",
}


def load_toxlex(raw_dir: Path, rows: Rows) -> None:
    import openpyxl  # imported lazily: only preprocessing needs openpyxl

    folder = raw_dir / "toxlex"
    path = next(folder.rglob("*v2*.xlsx"))
    wb = openpyxl.load_workbook(path, read_only=True, data_only=True)
    try:
        ws = wb.worksheets[0]
        it = ws.iter_rows(values_only=True)
        header = [str(cell).strip() if cell is not None else "" for cell in next(it)]
        bigram_index = header.index("Base_bigram")
        category_index = header.index("Themetic_category")
        for row in it:
            if row is None:
                continue
            category = str(row[category_index] or "").strip()
            if category in TOXLEX_CATEGORIES:
                rows.add(row[bigram_index], 1, "toxlex")
    finally:
        wb.close()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--raw-dir", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(argv)

    ensure_raw(args.raw_dir)
    rows = Rows()
    load_banglish_hate(args.raw_dir, rows)
    load_harassnet(args.raw_dir, rows)
    load_toxlex(args.raw_dir, rows)

    normalized_seen: set[str] = set()
    output: list[dict[str, object]] = []
    labels: Counter[int] = Counter()
    kept_sources: Counter[str] = Counter()
    for text, label, source in rows.rows:
        normalized = normalize_text(text)
        if not normalized or normalized in normalized_seen:
            continue
        normalized_seen.add(normalized)
        output.append({"text": normalized, "label": label, "source": source})
        labels[label] += 1
        kept_sources[source] += 1

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8", newline="\n") as f:
        for item in output:
            f.write(json.dumps(item, ensure_ascii=False) + "\n")

    print(f"wrote {args.output} rows={len(output)} benign={labels[0]} harmful={labels[1]}")
    print("sources:", dict(sorted(kept_sources.items())))
    print(f"skipped long/empty={rows.skipped} dropped_duplicates={len(rows.rows) - len(output)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
