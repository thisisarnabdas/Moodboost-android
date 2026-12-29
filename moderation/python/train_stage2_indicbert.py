#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Optional Stage 2 trainer/exporter: INT8 vocab-pruned IndicBERT ONNX.

This script is intentionally NOT part of the Phase 1 build or normal test path.
It is only needed when CHATGUARD_ENABLE_STAGE2=ON. It expects the optional
packages listed in requirements.txt (torch, transformers, onnx, onnxruntime)
and network access to fetch `ai4bharat/indic-bert`.

Outputs (alongside the ONNX model):
  * chatguard_stage2.onnx          INT8-quantized classifier (target <= 20 MB)
  * chatguard_stage2.vocab.txt     pruned WordPiece vocabulary, one token per line
The C++ Stage2OnnxModel loads both lazily and falls back to Stage 1 if absent.
"""

from __future__ import annotations

import argparse
import warnings
from collections import Counter
from pathlib import Path
from typing import Sequence

warnings.filterwarnings("error", category=DeprecationWarning)
warnings.filterwarnings("error", category=FutureWarning)

import numpy as np

try:
    import torch
    from torch.utils.data import DataLoader, TensorDataset
    from transformers import AutoModelForSequenceClassification, AutoTokenizer
except ImportError as exc:  # pragma: no cover - optional dependency path
    raise SystemExit(
        "Stage 2 extras are missing. Install torch, transformers, onnx and onnxruntime."
    ) from exc

SCRIPT_DIR = Path(__file__).resolve().parent
MODERATION_DIR = SCRIPT_DIR.parent
PROJECT_ROOT = MODERATION_DIR.parent

BASE_MODEL = "ai4bharat/indic-bert"
DEFAULT_MAX_ONNX_MB = 20.0


def _import_dataset_builder():
    import sys

    sys.path.insert(0, str(SCRIPT_DIR))
    from train_stage1 import build_dataset, DEFAULT_CORPUS_PATH  # noqa: WPS433

    return build_dataset, DEFAULT_CORPUS_PATH


def _original_bert(model):
    """Return the underlying BERT module across transformers versions."""
    base = getattr(model, "bert", None)
    if base is not None:
        return base
    for name in ("roberta", "distilbert", "electra"):
        base = getattr(model, name, None)
        if base is not None:
            return base
    return model.base_model


def choose_pruned_vocab(tokenizer, texts: list[str], vocab_size: int) -> list[str]:
    """Keep special tokens and the most frequent wordpiece tokens."""
    special = ["[PAD]", "[UNK]", "[CLS]", "[SEP]", "[MASK]"]
    special_ids = set()
    id_to_token = {int(v): k for k, v in tokenizer.get_vocab().items()}
    counts: Counter[int] = Counter()
    for text in texts:
        encoded = tokenizer(text, add_special_tokens=False, truncation=True, max_length=128)
        counts.update(int(i) for i in encoded["input_ids"])
    for token in special:
        token_id = tokenizer.convert_tokens_to_ids(token)
        if isinstance(token_id, int):
            special_ids.add(token_id)

    ordered_ids = sorted(special_ids)
    for token_id, _count in counts.most_common():
        if token_id in special_ids:
            continue
        if token_id in id_to_token:
            ordered_ids.append(token_id)
        if len(ordered_ids) >= vocab_size:
            break
    # Fill any remaining slots with vocabulary entries so token count matches.
    if len(ordered_ids) < vocab_size:
        used = set(ordered_ids)
        for token_id in sorted(id_to_token):
            if token_id not in used:
                ordered_ids.append(token_id)
                used.add(token_id)
            if len(ordered_ids) >= vocab_size:
                break
    return [id_to_token[token_id] for token_id in ordered_ids]


def prune_embeddings_and_build_id_map(model, tokenizer, kept_tokens: list[str]):
    """Shrink word embeddings to kept_tokens (in order) and return old->new ids."""
    config = model.config
    base = _original_bert(model)
    old_embedding = base.embeddings.word_embeddings
    new_size = len(kept_tokens)
    old_vocab = tokenizer.get_vocab()
    id_map: dict[int, int] = {}
    for new_id, token in enumerate(kept_tokens):
        old_id = old_vocab.get(token)
        if old_id is not None:
            id_map[int(old_id)] = new_id

    new_embedding = torch.nn.Embedding(
        new_size, old_embedding.embedding_dim, padding_idx=kept_tokens.index("[PAD]")
        if "[PAD]" in kept_tokens
        else None,
    )
    with torch.no_grad():
        for old_id, new_id in id_map.items():
            new_embedding.weight[new_id].copy_(old_embedding.weight[old_id])
    base.embeddings.word_embeddings = new_embedding
    config.vocab_size = new_size
    tokenizer._chatguard_id_map = id_map
    tokenizer._chatguard_unk_new = kept_tokens.index("[UNK]") if "[UNK]" in kept_tokens else 0
    return id_map


def remap_encoded(encoded: dict, id_map: dict[int, int], unk_new: int, max_len: int):
    ids = [id_map.get(int(i), unk_new) for i in encoded["input_ids"][:max_len]]
    return ids


def tokenize_dataset(tokenizer, texts: list[str], id_map, unk_new, max_len: int):
    features = []
    for text in texts:
        encoded = tokenizer(text, truncation=True, max_length=max_len, padding=False)
        features.append(remap_encoded(encoded, id_map, unk_new, max_len))
    return features


def collate(batch, pad_id: int):
    max_len = max(len(x) for x in batch)
    input_ids = torch.full((len(batch), max_len), pad_id, dtype=torch.long)
    attention = torch.zeros((len(batch), max_len), dtype=torch.long)
    for i, seq in enumerate(batch):
        input_ids[i, : len(seq)] = torch.tensor(seq, dtype=torch.long)
        attention[i, : len(seq)] = 1
    return input_ids, attention


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=Path, default=MODERATION_DIR / "assets_stage2")
    parser.add_argument("--epochs", type=int, default=3)
    parser.add_argument("--batch-size", type=int, default=16)
    parser.add_argument("--max-length", type=int, default=128)
    parser.add_argument("--vocab-size", type=int, default=30000)
    parser.add_argument("--keep-layers", type=int, default=0, help="0 keeps all layers")
    parser.add_argument("--max-onnx-mb", type=float, default=DEFAULT_MAX_ONNX_MB)
    args = parser.parse_args(argv)

    build_dataset, default_corpus = _import_dataset_builder()
    docs, labels = build_dataset(default_corpus)
    # Use a deterministic subset so Stage 2 training stays quick on a desktop.
    docs = docs[: min(len(docs), 16000)]
    labels = labels[: len(docs)]

    tokenizer = AutoTokenizer.from_pretrained(BASE_MODEL, use_fast=True)
    model = AutoModelForSequenceClassification.from_pretrained(BASE_MODEL, num_labels=2)

    if args.keep_layers > 0:
        base = _original_bert(model)
        encoder_layers = getattr(getattr(base, "encoder", None), "layer", None)
        if encoder_layers is not None:
            base.encoder.layer = torch.nn.ModuleList(list(encoder_layers)[: args.keep_layers])
            model.config.num_hidden_layers = args.keep_layers

    kept_tokens = choose_pruned_vocab(tokenizer, docs, args.vocab_size)
    id_map = prune_embeddings_and_build_id_map(model, tokenizer, kept_tokens)
    unk_new = tokenizer._chatguard_unk_new
    pad_id = kept_tokens.index("[PAD]") if "[PAD]" in kept_tokens else 0

    all_ids = tokenize_dataset(tokenizer, docs, id_map, unk_new, args.max_length)
    # Tiny deterministic split (last 10% validation).
    split = max(1, int(len(all_ids) * 0.9))
    train_ids, train_labels = all_ids[:split], labels[:split]
    val_ids, val_labels = all_ids[split:], labels[split:]

    optimizer = torch.optim.AdamW(model.parameters(), lr=2e-5)
    model.train()
    indices = list(range(len(train_ids)))
    rng = np.random.default_rng(42)
    for epoch in range(args.epochs):
        rng.shuffle(indices)
        for start in range(0, len(indices), args.batch_size):
            batch_idx = indices[start : start + args.batch_size]
            batch_seqs = [train_ids[i] for i in batch_idx]
            input_ids, attention = collate(batch_seqs, pad_id)
            target = torch.tensor([train_labels[i] for i in batch_idx], dtype=torch.long)
            optimizer.zero_grad()
            outputs = model(input_ids=input_ids, attention_mask=attention, labels=target)
            outputs.loss.backward()
            optimizer.step()
        print(f"epoch {epoch + 1}/{args.epochs} loss={float(outputs.loss):.4f}")

    model.eval()
    if val_ids:
        correct = 0
        total = 0
        with torch.no_grad():
            for start in range(0, len(val_ids), args.batch_size):
                seqs = val_ids[start : start + args.batch_size]
                input_ids, attention = collate(seqs, pad_id)
                logits = model(input_ids=input_ids, attention_mask=attention).logits
                pred = logits.argmax(dim=-1).tolist()
                for offset, value in enumerate(pred):
                    if value == val_labels[start + offset]:
                        correct += 1
                    total += 1
        print(f"validation_acc={correct / max(1, total):.4f}")

    args.output_dir.mkdir(parents=True, exist_ok=True)
    vocab_path = args.output_dir / "chatguard_stage2.vocab.txt"
    vocab_path.write_text("\n".join(kept_tokens) + "\n", encoding="utf-8")

    class Wrapper(torch.nn.Module):
        def __init__(self, inner):
            super().__init__()
            self.inner = inner

        def forward(self, input_ids, attention_mask, token_type_ids):
            return self.inner(
                input_ids=input_ids,
                attention_mask=attention_mask,
                token_type_ids=token_type_ids,
            ).logits

    wrapper = Wrapper(model).eval()
    sample_ids, sample_mask = collate([train_ids[0] if train_ids else [pad_id]], pad_id)
    sample_types = torch.zeros_like(sample_ids)
    onnx_path = args.output_dir / "chatguard_stage2.onnx"
    torch.onnx.export(
        wrapper,
        (sample_ids, sample_mask, sample_types),
        str(onnx_path),
        input_names=["input_ids", "attention_mask", "token_type_ids"],
        output_names=["logits"],
        dynamic_axes={
            "input_ids": {0: "batch", 1: "sequence"},
            "attention_mask": {0: "batch", 1: "sequence"},
            "token_type_ids": {0: "batch", 1: "sequence"},
            "logits": {0: "batch"},
        },
        opset_version=17,
        do_constant_folding=True,
    )

    try:
        from onnxruntime.quantization import QuantType, quantize_dynamic
    except ImportError as exc:  # pragma: no cover
        raise SystemExit("onnxruntime is required for INT8 quantization") from exc

    quantized_path = args.output_dir / "chatguard_stage2.int8.onnx"
    quantize_dynamic(str(onnx_path), str(quantized_path), weight_type=QuantType.QUInt8)
    quantized_path.replace(onnx_path)

    size_mb = onnx_path.stat().st_size / (1024 * 1024)
    print(f"wrote {onnx_path} ({size_mb:.2f} MiB) and {vocab_path}")
    if size_mb > args.max_onnx_mb:
        print(
            f"ERROR: Stage 2 model is {size_mb:.2f} MiB, above the {args.max_onnx_mb:.2f} MiB budget. "
            "Reduce --vocab-size/--keep-layers or increase pruning."
        )
        return 3
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
