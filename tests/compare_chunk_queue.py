"""Verify end-to-end dequeue parity and compare the exact queue sources pairwise."""

import argparse
import json
from pathlib import Path
from statistics import median
import subprocess


def measure(binary):
    elapsed, allocations, dequeued = subprocess.check_output([binary], text=True, timeout=30).split()
    return {"elapsed_ms": float(elapsed), "allocations": int(allocations), "dequeued": int(dequeued)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--pairs", type=int, default=31)
    args = parser.parse_args()
    if args.pairs < 2:
        parser.error("Use at least two pairs to alternate trial order")
    variants = {"stock": args.stock.resolve(strict=True), "candidate": args.candidate.resolve(strict=True)}

    for binary in variants.values():
        measure(binary)
    pairs = []
    for index in range(args.pairs):
        order = ("candidate", "stock") if index % 2 else ("stock", "candidate")
        pair = {label: measure(variants[label]) for label in order}
        if {trial["dequeued"] for trial in pair.values()} != {3510}:
            raise RuntimeError("Dequeue count changed")
        if pair["stock"]["allocations"] != 8192 or pair["candidate"]["allocations"] != 0:
            raise RuntimeError("The allocation comparison did not match the two pinned queue paths")
        pairs.append(pair)

    print(json.dumps({
        "median_ms": {label: median(pair[label]["elapsed_ms"] for pair in pairs) for label in variants},
        "paired_candidate_change_pct": median(
            100 * (pair["candidate"]["elapsed_ms"] / pair["stock"]["elapsed_ms"] - 1) for pair in pairs
        ),
        "pairs": pairs,
    }, indent=2))


if __name__ == "__main__":
    main()
