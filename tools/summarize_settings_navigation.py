"""Report per-page latency percentiles and post-warm-up resource slopes."""

import argparse
import csv
import json
from itertools import combinations
from pathlib import Path
from statistics import median, quantiles


def summarize(path):
    with path.open(encoding="utf-8-sig", newline="") as source:
        rows = [row for row in csv.DictReader(source)
                if row["Role"] == "Settings" and row["State"] == "alive"]
    pages = ("Appearance", "Hotkeys", "Plugins", "General")
    if len(rows) < 1000 or tuple(row["Stage"] for row in rows) != pages * (len(rows) // 4):
        raise ValueError("Expected at least 1000 successful switches in four-page order.")
    if len({(row["PID"], row["Created"]) for row in rows}) != 1:
        raise ValueError("Navigation crossed Settings process lifetimes.")
    result = {}
    for page in pages:
        selected = [row for row in rows if row["Stage"] == page]
        warm = selected[10:]
        latency = [float(row["ActualMs"]) for row in warm]
        fields = {}
        for metric in ("PrivateCommit", "PrivateWS", "WorkingSet", "Handles", "Gdi", "User"):
            values = [int(row[metric]) for row in warm]
            fields[metric] = {
                "median": median(values), "max": max(values),
                "p95": quantiles(values, n=20, method="inclusive")[-1],
                "last20_minus_first20": median(values[-20:]) - median(values[:20]),
                "slope_per_loop": median((values[j] - values[i]) / (j - i)
                                         for i, j in combinations(range(len(values)), 2)),
            }
        result[page] = {"switches": len(selected), "first_ms": float(selected[0]["ActualMs"]),
                        "warm_median_ms": median(latency), "warm_max_ms": max(latency),
                        "warm_p95_ms": quantiles(latency, n=20, method="inclusive")[-1],
                        "warm_resources": fields}
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    args = parser.parse_args()
    print(json.dumps(summarize(args.csv), indent=2))
