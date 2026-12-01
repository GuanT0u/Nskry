"""Summarize paired production Core interaction measurements."""

import argparse
import csv
import json
from collections import defaultdict
from pathlib import Path
from statistics import median, quantiles


def distribution(values):
    p95 = quantiles(values, n=20, method="inclusive")[-1] if len(values) > 1 else values[0]
    return {"median_ms": round(median(values), 2), "p95_ms": round(p95, 2), "max_ms": round(max(values), 2)}


def summarize(path, rounds):
    stages = defaultdict(dict)
    with path.open(encoding="utf-8-sig", newline="") as source:
        for row in csv.DictReader(source):
            key = (int(row["Round"]), row["Mode"])
            values = stages[row["Stage"]]
            if key in values:
                raise ValueError(f"Duplicate sample for {row['Stage']}: {key}")
            values[key] = float(row["Milliseconds"])
    modes = ("baseline", "settings-open")
    indices = range(1, rounds + 1)
    expected = {(index, mode) for index in indices for mode in modes}
    if not stages:
        raise ValueError("No timings found.")
    result = {}
    for stage, values in stages.items():
        if values.keys() != expected:
            raise ValueError(f"Incomplete or mismatched pairs for {stage}.")
        baseline, settings = ([values[i, mode] for i in indices] for mode in modes)
        delta = [opened - closed for closed, opened in zip(baseline, settings)]
        result[stage] = {
            "pairs": rounds,
            "baseline": distribution(baseline),
            "settings-open": distribution(settings),
            "paired_delta_median_ms": round(median(delta), 2),
        }
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--rounds", type=int, required=True)
    arguments = parser.parse_args()
    print(json.dumps(summarize(arguments.csv, arguments.rounds), indent=2))
