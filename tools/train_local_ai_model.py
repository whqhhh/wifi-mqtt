#!/usr/bin/env python3
"""
Train a compact local linear model for ESP32 local_ai_model.

Input:
  telemetry_training_ready.csv

Output:
  local_ai_model_artifact.json
  local_ai_model_report.json
  main/local_ai_trained_params.h
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import math
import pathlib
from collections import Counter, defaultdict
from dataclasses import dataclass


# Keep feature dimension = 10 for firmware compatibility, and explicitly
# include cross-zone features for multi-region training.
FEATURE_NAMES = [
    "temp_c",
    "hum_rh",
    "door_open",
    "zone_abnormal_ratio",
    "zone_consistency_score",
    "central_score",
    "cross_zone_score",
    "cross_zone_temp_delta_c",
    "cross_zone_hum_delta_rh",
    "cross_zone_abnormal_sync",
]

CORE_RAW_FIELDS = ("temp", "hum")
NON_CORE_RAW_FIELDS = (
    "door",
    "zone_point_total",
    "zone_point_abnormal",
    "zone_consistency_score",
    "central_score",
    "cross_zone_score",
    "cross_zone_temp_delta",
    "cross_zone_hum_delta",
    "cross_zone_abnormal_sync",
)

CLASS_COUNT = 3


@dataclass
class Sample:
    x: list[float]
    y: int
    source_id: str
    ts: str


def parse_args() -> argparse.Namespace:
    base_dir = pathlib.Path(__file__).resolve().parent
    project_dir = base_dir.parent
    parser = argparse.ArgumentParser(description="Train local AI linear model for BLE-WIFI")
    parser.add_argument(
        "--input",
        default=str(base_dir / "telemetry_training_ready.csv"),
        help="Training-ready csv from prepare_training_dataset.py",
    )
    parser.add_argument(
        "--artifact-json",
        default=str(base_dir / "local_ai_model_artifact.json"),
        help="Model artifact json output",
    )
    parser.add_argument(
        "--report-json",
        default=str(base_dir / "local_ai_model_report.json"),
        help="Training report json output",
    )
    parser.add_argument(
        "--c-header",
        default=str(project_dir / "main" / "local_ai_trained_params.h"),
        help="C header output path",
    )
    parser.add_argument("--epochs", type=int, default=320, help="Training epochs")
    parser.add_argument("--lr", type=float, default=0.06, help="Learning rate")
    parser.add_argument("--l2", type=float, default=2e-4, help="L2 regularization")
    parser.add_argument("--patience", type=int, default=40, help="Early-stop patience on val loss")
    parser.add_argument(
        "--class-balance",
        action=argparse.BooleanOptionalAction,
        default=True,
        help="Apply inverse-frequency class weights",
    )
    parser.add_argument("--min-samples", type=int, default=30, help="Minimum required samples")
    parser.add_argument("--min-classes", type=int, default=2, help="Minimum required distinct labels")
    return parser.parse_args()


def parse_float(text: str) -> float | None:
    value = str(text or "").strip()
    if not value:
        return None
    try:
        return float(value)
    except Exception:
        return None


def stable_bucket(source_id: str, ts: str) -> int:
    key = f"{source_id}|{ts}".encode("utf-8", errors="ignore")
    digest = hashlib.md5(key).hexdigest()
    return int(digest[:8], 16) % 10


def build_engineered_feature_vector(
    row: dict[str, str],
    dropped: dict[str, int],
    imputed: Counter[str],
) -> list[float] | None:
    temp = parse_float(row.get("temp", ""))
    hum = parse_float(row.get("hum", ""))
    if temp is None or hum is None:
        dropped["missing_core_feature"] = dropped.get("missing_core_feature", 0) + 1
        return None

    def non_core(name: str) -> float:
        parsed = parse_float(row.get(name, ""))
        if parsed is None:
            imputed[name] += 1
            return 0.0
        return parsed

    door_open = 1.0 if non_core("door") >= 0.5 else 0.0
    zone_point_total = non_core("zone_point_total")
    zone_point_abnormal = non_core("zone_point_abnormal")
    zone_consistency_score = non_core("zone_consistency_score")
    central_score = non_core("central_score")
    cross_zone_score = non_core("cross_zone_score")
    cross_zone_temp_delta = non_core("cross_zone_temp_delta")
    cross_zone_hum_delta = non_core("cross_zone_hum_delta")
    cross_zone_abnormal_sync = non_core("cross_zone_abnormal_sync")

    abnormal_ratio = 0.0
    if zone_point_total > 0.0:
        abnormal_ratio = zone_point_abnormal / zone_point_total
        if abnormal_ratio < 0.0:
            abnormal_ratio = 0.0
        if abnormal_ratio > 1.0:
            abnormal_ratio = 1.0

    return [
        temp,
        hum,
        door_open,
        abnormal_ratio,
        zone_consistency_score,
        central_score,
        cross_zone_score,
        cross_zone_temp_delta,
        cross_zone_hum_delta,
        cross_zone_abnormal_sync,
    ]


def load_samples(path: pathlib.Path) -> tuple[list[Sample], dict[str, int], dict[str, int]]:
    samples: list[Sample] = []
    dropped: dict[str, int] = {}
    imputed: Counter[str] = Counter()

    with path.open("r", encoding="utf-8-sig", newline="") as fp:
        reader = csv.DictReader(fp)
        for row in reader:
            label_text = str(row.get("label_id", "")).strip()
            source_id = str(row.get("source_id", "")).strip()
            ts = str(row.get("ts", "")).strip()
            if label_text == "":
                dropped["missing_label_id"] = dropped.get("missing_label_id", 0) + 1
                continue
            try:
                y = int(label_text)
            except Exception:
                dropped["invalid_label_id"] = dropped.get("invalid_label_id", 0) + 1
                continue
            if y < 0 or y >= CLASS_COUNT:
                dropped["label_out_of_range"] = dropped.get("label_out_of_range", 0) + 1
                continue

            x = build_engineered_feature_vector(row, dropped, imputed)
            if x is None:
                continue

            samples.append(Sample(x=x, y=y, source_id=source_id, ts=ts))

    return samples, dropped, dict(imputed)


def split_samples(samples: list[Sample]) -> tuple[list[Sample], list[Sample]]:
    train: list[Sample] = []
    val: list[Sample] = []
    for s in samples:
        bucket = stable_bucket(s.source_id, s.ts)
        if bucket <= 7:
            train.append(s)
        else:
            val.append(s)
    return train, val


def stratified_split_samples(samples: list[Sample], val_ratio: float = 0.2) -> tuple[list[Sample], list[Sample]]:
    by_label: dict[int, list[Sample]] = defaultdict(list)
    train: list[Sample] = []
    val: list[Sample] = []

    for s in samples:
        by_label[s.y].append(s)

    for _, group in by_label.items():
        group_sorted = sorted(group, key=lambda s: stable_bucket(s.source_id, s.ts))
        n = len(group_sorted)
        val_n = int(round(n * val_ratio))
        if val_n <= 0 and n >= 2:
            val_n = 1
        if val_n >= n:
            val_n = n - 1
        if val_n < 0:
            val_n = 0
        val.extend(group_sorted[:val_n])
        train.extend(group_sorted[val_n:])

    return train, val


def compute_norm_stats(samples: list[Sample]) -> tuple[list[float], list[float]]:
    dim = len(FEATURE_NAMES)
    if not samples:
        return [0.0] * dim, [1.0] * dim

    means = [0.0] * dim
    for s in samples:
        for i in range(dim):
            means[i] += s.x[i]
    n = float(len(samples))
    for i in range(dim):
        means[i] /= n

    stds = [0.0] * dim
    for s in samples:
        for i in range(dim):
            d = s.x[i] - means[i]
            stds[i] += d * d
    for i in range(dim):
        stds[i] = math.sqrt(stds[i] / n)
        if stds[i] < 1e-6:
            stds[i] = 1.0
    return means, stds


def normalize_sample(x: list[float], means: list[float], stds: list[float]) -> list[float]:
    return [(x[i] - means[i]) / stds[i] for i in range(len(x))]


def softmax(logits: list[float]) -> list[float]:
    max_v = max(logits)
    exps = [math.exp(max(min(v - max_v, 20.0), -20.0)) for v in logits]
    s = sum(exps)
    if s <= 1e-12:
        return [1.0 / float(len(logits))] * len(logits)
    return [v / s for v in exps]


def compute_class_weights(ys: list[int]) -> list[float]:
    counts = Counter(ys)
    total = float(len(ys))
    weights = [0.0] * CLASS_COUNT
    non_zero_weights: list[float] = []

    for cls in range(CLASS_COUNT):
        c = counts.get(cls, 0)
        if c <= 0:
            weights[cls] = 0.0
            continue
        # Inverse-frequency class balancing.
        w = total / (float(CLASS_COUNT) * float(c))
        weights[cls] = w
        non_zero_weights.append(w)

    if non_zero_weights:
        scale = sum(non_zero_weights) / float(len(non_zero_weights))
        if scale > 1e-12:
            for cls in range(CLASS_COUNT):
                if weights[cls] > 0.0:
                    weights[cls] /= scale

    return weights


def cross_entropy_loss(
    xs: list[list[float]],
    ys: list[int],
    w: list[list[float]],
    b: list[float],
    class_weights: list[float] | None = None,
) -> float:
    if not xs:
        return 0.0
    eps = 1e-9
    total_loss = 0.0
    total_weight = 0.0

    for i, x in enumerate(xs):
        y = ys[i]
        logits = []
        for cls in range(CLASS_COUNT):
            v = b[cls]
            for j in range(len(x)):
                v += w[cls][j] * x[j]
            logits.append(v)
        probs = softmax(logits)
        sample_weight = 1.0
        if class_weights is not None and 0 <= y < len(class_weights):
            sample_weight = class_weights[y]
        total_loss += sample_weight * (-math.log(max(probs[y], eps)))
        total_weight += sample_weight

    if total_weight <= 1e-12:
        return 0.0
    return total_loss / total_weight


def train_softmax(
    xs: list[list[float]],
    ys: list[int],
    epochs: int,
    lr: float,
    l2: float,
    class_weights: list[float] | None = None,
    x_val: list[list[float]] | None = None,
    y_val: list[int] | None = None,
    patience: int = 40,
) -> tuple[list[list[float]], list[float], list[float], list[float], int, int]:
    n = len(xs)
    d = len(FEATURE_NAMES)
    w = [[0.0 for _ in range(d)] for _ in range(CLASS_COUNT)]
    b = [0.0 for _ in range(CLASS_COUNT)]
    train_losses: list[float] = []
    val_losses: list[float] = []
    eps = 1e-9

    best_w = [row[:] for row in w]
    best_b = b[:]
    best_val = float("inf")
    best_epoch = 0
    stale = 0
    stopped_epoch = epochs

    has_val = bool(x_val) and bool(y_val)

    for epoch in range(1, epochs + 1):
        grad_w = [[0.0 for _ in range(d)] for _ in range(CLASS_COUNT)]
        grad_b = [0.0 for _ in range(CLASS_COUNT)]
        weighted_loss = 0.0
        total_weight = 0.0

        for i in range(n):
            x = xs[i]
            y = ys[i]
            logits = []
            for cls in range(CLASS_COUNT):
                v = b[cls]
                for j in range(d):
                    v += w[cls][j] * x[j]
                logits.append(v)

            probs = softmax(logits)
            sample_weight = 1.0
            if class_weights is not None and 0 <= y < len(class_weights):
                sample_weight = class_weights[y]

            weighted_loss += sample_weight * (-math.log(max(probs[y], eps)))
            total_weight += sample_weight

            for cls in range(CLASS_COUNT):
                diff = (probs[cls] - (1.0 if cls == y else 0.0)) * sample_weight
                grad_b[cls] += diff
                for j in range(d):
                    grad_w[cls][j] += diff * x[j]

        inv_weight = 1.0 / float(max(total_weight, 1e-9))
        for cls in range(CLASS_COUNT):
            grad_b[cls] *= inv_weight
            b[cls] -= lr * grad_b[cls]
            for j in range(d):
                grad = (grad_w[cls][j] * inv_weight) + (l2 * w[cls][j])
                w[cls][j] -= lr * grad

        train_loss = weighted_loss * inv_weight
        train_losses.append(train_loss)

        if has_val:
            val_loss = cross_entropy_loss(x_val or [], y_val or [], w, b, None)
            val_losses.append(val_loss)
            if val_loss < best_val - 1e-7:
                best_val = val_loss
                best_w = [row[:] for row in w]
                best_b = b[:]
                best_epoch = epoch
                stale = 0
            else:
                stale += 1
                if stale >= max(5, int(patience)):
                    stopped_epoch = epoch
                    break
        else:
            best_w = [row[:] for row in w]
            best_b = b[:]
            best_epoch = epoch

    return best_w, best_b, train_losses, val_losses, best_epoch, stopped_epoch


def infer_one(x: list[float], w: list[list[float]], b: list[float]) -> tuple[int, list[float]]:
    logits = []
    for cls in range(CLASS_COUNT):
        v = b[cls]
        for j in range(len(x)):
            v += w[cls][j] * x[j]
        logits.append(v)
    probs = softmax(logits)
    cls_id = max(range(CLASS_COUNT), key=lambda idx: probs[idx])
    return cls_id, probs


def evaluate(xs: list[list[float]], ys: list[int], w: list[list[float]], b: list[float]) -> dict:
    if not xs:
        return {
            "count": 0,
            "accuracy": 0.0,
            "balanced_accuracy": 0.0,
            "macro_f1": 0.0,
            "weighted_f1": 0.0,
            "confusion": [[0, 0, 0], [0, 0, 0], [0, 0, 0]],
            "per_class": {},
        }

    correct = 0
    confusion = [[0, 0, 0] for _ in range(CLASS_COUNT)]
    for i, x in enumerate(xs):
        pred, _probs = infer_one(x, w, b)
        y = ys[i]
        confusion[y][pred] += 1
        if pred == y:
            correct += 1

    per_class: dict[str, dict[str, float | int]] = {}
    recalls: list[float] = []
    f1s: list[float] = []
    supports: list[int] = []
    weighted_f1_sum = 0.0
    total_support = 0

    for cls in range(CLASS_COUNT):
        tp = confusion[cls][cls]
        fp = sum(confusion[row][cls] for row in range(CLASS_COUNT) if row != cls)
        fn = sum(confusion[cls][col] for col in range(CLASS_COUNT) if col != cls)
        support = sum(confusion[cls])
        precision = float(tp) / float(tp + fp) if (tp + fp) > 0 else 0.0
        recall = float(tp) / float(tp + fn) if (tp + fn) > 0 else 0.0
        f1 = (2.0 * precision * recall / (precision + recall)) if (precision + recall) > 0 else 0.0

        per_class[str(cls)] = {
            "precision": precision,
            "recall": recall,
            "f1": f1,
            "support": support,
        }
        if support > 0:
            recalls.append(recall)
            f1s.append(f1)
            supports.append(support)
            weighted_f1_sum += f1 * support
            total_support += support

    macro_f1 = sum(f1s) / float(len(f1s)) if f1s else 0.0
    balanced_accuracy = sum(recalls) / float(len(recalls)) if recalls else 0.0
    weighted_f1 = weighted_f1_sum / float(total_support) if total_support > 0 else 0.0

    return {
        "count": len(xs),
        "accuracy": float(correct) / float(len(xs)),
        "balanced_accuracy": balanced_accuracy,
        "macro_f1": macro_f1,
        "weighted_f1": weighted_f1,
        "confusion": confusion,
        "per_class": per_class,
    }


def dump_c_header(
    path: pathlib.Path,
    means: list[float],
    stds: list[float],
    weights: list[list[float]],
    bias: list[float],
) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)

    def fmt(v: float) -> str:
        return f"{v:.8f}f"

    lines: list[str] = []
    lines.append("#pragma once")
    lines.append("")
    lines.append("/*")
    lines.append(" * Auto-generated by tools/train_local_ai_model.py")
    lines.append(" * Do not edit manually.")
    lines.append(" */")
    lines.append("")
    lines.append("#define LOCAL_AI_TRAINED_MODEL_AVAILABLE 1")
    lines.append(f"#define LOCAL_AI_TRAINED_FEATURE_DIM {len(FEATURE_NAMES)}")
    lines.append(f"#define LOCAL_AI_TRAINED_CLASS_DIM {CLASS_COUNT}")
    lines.append("")

    lines.append("static const float g_local_ai_trained_mean[LOCAL_AI_TRAINED_FEATURE_DIM] = {")
    lines.append("    " + ", ".join(fmt(v) for v in means))
    lines.append("};")
    lines.append("")

    lines.append("static const float g_local_ai_trained_std[LOCAL_AI_TRAINED_FEATURE_DIM] = {")
    lines.append("    " + ", ".join(fmt(v) for v in stds))
    lines.append("};")
    lines.append("")

    lines.append("static const float g_local_ai_trained_weights[LOCAL_AI_TRAINED_CLASS_DIM][LOCAL_AI_TRAINED_FEATURE_DIM] = {")
    for cls in range(CLASS_COUNT):
        lines.append("    {" + ", ".join(fmt(v) for v in weights[cls]) + "},")
    lines.append("};")
    lines.append("")

    lines.append("static const float g_local_ai_trained_bias[LOCAL_AI_TRAINED_CLASS_DIM] = {")
    lines.append("    " + ", ".join(fmt(v) for v in bias))
    lines.append("};")
    lines.append("")

    path.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    args = parse_args()
    input_path = pathlib.Path(args.input)
    artifact_path = pathlib.Path(args.artifact_json)
    report_path = pathlib.Path(args.report_json)
    header_path = pathlib.Path(args.c_header)

    if not input_path.exists():
        print(f"input not found: {input_path}")
        return 1

    samples, dropped, imputed = load_samples(input_path)
    min_samples = max(1, int(args.min_samples))
    min_classes = max(1, int(args.min_classes))

    if len(samples) < min_samples:
        print(f"not enough samples: {len(samples)} (need >= {min_samples})")
        return 1

    label_distribution = Counter(s.y for s in samples)
    if len(label_distribution) < min_classes:
        print(
            "label diversity too low: "
            f"classes={len(label_distribution)} need>={min_classes}, "
            f"distribution={dict(sorted(label_distribution.items()))}"
        )
        return 1

    split_mode = "stable_hash"
    train_samples, val_samples = split_samples(samples)
    if (not val_samples) or (len(Counter(s.y for s in train_samples)) < min_classes):
        train_samples, val_samples = stratified_split_samples(samples)
        split_mode = "stratified_fallback"

    if len(train_samples) < 20:
        print(f"train split too small: {len(train_samples)}")
        return 1

    train_label_distribution = Counter(s.y for s in train_samples)
    if len(train_label_distribution) < min_classes:
        print(
            "train split label diversity too low: "
            f"classes={len(train_label_distribution)} need>={min_classes}, "
            f"distribution={dict(sorted(train_label_distribution.items()))}"
        )
        return 1

    means, stds = compute_norm_stats(train_samples)
    x_train = [normalize_sample(s.x, means, stds) for s in train_samples]
    y_train = [s.y for s in train_samples]
    x_val = [normalize_sample(s.x, means, stds) for s in val_samples]
    y_val = [s.y for s in val_samples]

    class_weights = compute_class_weights(y_train) if args.class_balance else [1.0, 1.0, 1.0]

    weights, bias, train_losses, val_losses, best_epoch, stopped_epoch = train_softmax(
        xs=x_train,
        ys=y_train,
        epochs=max(20, int(args.epochs)),
        lr=max(1e-4, float(args.lr)),
        l2=max(0.0, float(args.l2)),
        class_weights=class_weights if args.class_balance else None,
        x_val=x_val,
        y_val=y_val,
        patience=max(5, int(args.patience)),
    )

    train_eval = evaluate(x_train, y_train, weights, bias)
    val_eval = evaluate(x_val, y_val, weights, bias)

    artifact = {
        "feature_names": FEATURE_NAMES,
        "feature_version": 3,
        "raw_source_fields_core": list(CORE_RAW_FIELDS),
        "raw_source_fields_non_core": list(NON_CORE_RAW_FIELDS),
        "class_count": CLASS_COUNT,
        "means": means,
        "stds": stds,
        "weights": weights,
        "bias": bias,
    }
    report = {
        "input": str(input_path),
        "feature_names": FEATURE_NAMES,
        "feature_version": 3,
        "split_mode": split_mode,
        "samples_total": len(samples),
        "samples_train": len(train_samples),
        "samples_val": len(val_samples),
        "dropped": dropped,
        "imputed_non_core_feature_count": imputed,
        "label_distribution": dict(sorted(label_distribution.items())),
        "train_label_distribution": dict(sorted(train_label_distribution.items())),
        "class_balance_enabled": bool(args.class_balance),
        "class_weights": class_weights,
        "epochs": int(args.epochs),
        "effective_epochs": int(stopped_epoch),
        "best_epoch": int(best_epoch),
        "patience": int(args.patience),
        "learning_rate": float(args.lr),
        "l2": float(args.l2),
        "min_samples": min_samples,
        "min_classes": min_classes,
        "train": train_eval,
        "val": val_eval,
        "loss_start": train_losses[0] if train_losses else None,
        "loss_end": train_losses[-1] if train_losses else None,
        "val_loss_end": val_losses[-1] if val_losses else None,
        "header_output": str(header_path),
    }

    artifact_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.parent.mkdir(parents=True, exist_ok=True)
    artifact_path.write_text(json.dumps(artifact, ensure_ascii=False, indent=2), encoding="utf-8")
    report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    dump_c_header(header_path, means, stds, weights, bias)

    print(f"input: {input_path}")
    print(f"samples: total={len(samples)} train={len(train_samples)} val={len(val_samples)} split={split_mode}")
    print(f"label distribution: {dict(sorted(label_distribution.items()))}")
    print(f"class weights: {class_weights}")
    if imputed:
        print(f"imputed non-core features: {imputed}")
    print(f"train accuracy: {train_eval['accuracy']:.4f}, macro_f1={train_eval['macro_f1']:.4f}")
    print(f"val accuracy  : {val_eval['accuracy']:.4f}, macro_f1={val_eval['macro_f1']:.4f}")
    print(f"artifact json : {artifact_path}")
    print(f"report json   : {report_path}")
    print(f"c header      : {header_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
