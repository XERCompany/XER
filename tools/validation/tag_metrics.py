"""Evaluate JSONL rows with id, reference (labels) and scores (label -> probability)."""
import argparse
import json
import math


def evaluate(rows, model, threshold):
    if not 0 <= threshold <= 1:
        raise ValueError("threshold must be in [0,1]")
    seen, counts = set(), {}
    for row in rows:
        key = row["id"]
        if key in seen:
            raise ValueError(f"duplicate sample {key}")
        seen.add(key)
        if not isinstance(row["reference"], list):
            raise ValueError("reference must be a list")
        truth, scores = set(row["reference"]), row["scores"]
        for label in sorted(truth.union(scores)):
            score = scores.get(label, 0)
            if not math.isfinite(score) or not 0 <= score <= 1:
                raise ValueError(f"bad score for {key}/{label}")
            predicted = label in scores and score >= threshold
            c = counts.setdefault(label, dict(tp=0, fp=0, fn=0))
            if predicted:
                c["tp" if label in truth else "fp"] += 1
            elif label in truth:
                c["fn"] += 1
    if not seen:
        raise ValueError("empty sample")
    for c in counts.values():
        for metric, error in [("precision", "fp"), ("recall", "fn")]:
            denom = c["tp"] + c[error]
            c[metric] = c["tp"] / denom if denom else None
    return dict(samples=len(seen), model=model, threshold=threshold, categories=counts)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("jsonl", type=argparse.FileType("r", encoding="utf8"))
    parser.add_argument("--model", required=True)
    parser.add_argument("--threshold", type=float, default=0.5)
    args = parser.parse_args()
    print(json.dumps(evaluate(map(json.loads, args.jsonl), args.model, args.threshold)))
