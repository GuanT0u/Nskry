"""Summarize the per-process CSV from measure_settings_resources.ps1."""

import argparse
import csv
import json
from collections import Counter, defaultdict
from itertools import combinations
from pathlib import Path
from statistics import median, quantiles


METRICS = ("PrivateCommit", "PrivateWS", "WorkingSet", "Handles", "Gdi", "User")
PRIVATE = ("PrivateCommit", "PrivateWS")
POST = ("post_1s", "post_5s", "post_30s")
POST_SECONDS = dict(zip(POST, (1, 5, 30)))
STAGES = ("pre_open", "open_steady", "operation", *POST)
PAGES = ("Appearance", "Hotkeys", "Plugins", "General")


def read_csv(path, name):
    with (path / name).open(encoding="utf-8-sig", newline="") as file:
        return list(csv.DictReader(file))


def metrics(rows, peak=False, fields=METRICS):
    # Each row belongs to one process. Single-role summaries take the
    # median or maximum of successive observations.
    statistic = max if peak else median
    if not rows:
        return None
    return {key: statistic(int(row[key]) for row in rows) for key in fields}


def private_tree(rows, operation):
    ticks = defaultdict(lambda: dict.fromkeys(PRIVATE, 0))
    for row in rows:
        point = row["Tick"] if operation else row["TargetMs"]
        for key in PRIVATE:
            ticks[point][key] += int(row[key])
    return metrics(list(ticks.values()), operation, PRIVATE)


def describe(values):
    return {"min": min(values), "median": median(values), "max": max(values)}

def timings(values):
    if not values:
        return None
    return {**describe(values), "n": len(values),
            "p95": quantiles(values, n=20, method="inclusive")[-1] if len(values) > 1 else values[0]}


def summarize(directory):
    metadata = json.loads((directory / "metadata.json").read_text(encoding="utf-8-sig"))
    points = read_csv(directory, "samples.csv")
    closures = read_csv(directory, "rounds.csv")
    actions = read_csv(directory, "actions.csv")
    if not closures:
        raise ValueError("No completed rounds.")
    fair_batches = {int(row["Batch"]) for row in actions}
    expected_batches = set(range(metadata["FirstBatch"], len(metadata["BatchOrder"].split("-")) + 1))
    if fair_batches != expected_batches:
        raise ValueError(f"Expected complete batches {expected_batches}, got {fair_batches}.")
    actions_by_round = defaultdict(list)
    for action in actions:
        actions_by_round[int(action["Batch"]), int(action["Round"])].append(action)
    baseline = defaultdict(list)
    data = defaultdict(list)
    for row in points:
        batch = int(row["Batch"])
        if batch not in fair_batches:
            continue
        if row["State"] == "unavailable":
            raise ValueError(f"Unavailable process reading in batch {batch}: {row}")
        if row["Stage"] == "idle_baseline" and row["Role"] == "Core":
            baseline[batch].append(row)
        if row["Stage"] in STAGES:
            data[batch, int(row["Round"]), row["Stage"]].append(row)

    rounds = []
    long_checkpoints = set(metadata.get("CloseThirtySecondRounds") or [])
    common_close_seconds = metadata.get("CloseSampleSeconds", 30)
    trend_stage = f"post_{common_close_seconds}s"
    for close in closures:
        batch, index = int(close["Batch"]), int(close["Round"])
        if batch not in fair_batches:
            continue
        performed = actions_by_round[batch, index]
        if tuple(row["Page"] for row in performed) != PAGES:
            raise ValueError(f"Incomplete page actions: {batch}/{index}.")
        scroll = performed[1]
        before, down, up = (float(scroll[name]) for name in ("ScrollBefore", "ScrollDown", "ScrollUp"))
        if down <= before or up >= down:
            raise ValueError(f"Scrolling did not move both ways: {batch}/{index}.")
        stages = {}
        last_close_seconds = 30 if index in long_checkpoints else common_close_seconds
        for stage in STAGES:
            rows = data[batch, index, stage]
            if stage in POST and POST_SECONDS[stage] > last_close_seconds:
                if rows:
                    raise ValueError(f"Unexpected close checkpoint: {batch}/{index}/{stage}.")
                continue
            if not rows:
                raise ValueError(f"Missing required stage: {batch}/{index}/{stage}")
            alive = [row for row in rows if row["State"] == "alive"]
            core = metrics([row for row in alive if row["Role"] == "Core"], stage == "operation")
            if core is None:
                raise ValueError(f"Missing Core: {batch}/{index}/{stage}")
            count = sum(row["Role"] == "Core" for row in alive)
            if (stage in POST and count != 1) or (stage in STAGES[:2] and count != 3):
                raise ValueError(f"Unexpected sample count: {batch}/{index}/{stage} ({count}).")
            settings = metrics([row for row in alive if row["Role"] == "Settings"], stage == "operation")
            other = {(row["PID"], row["Created"]) for row in alive if row["Role"] == "Descendant"}
            stages[stage] = {
                "Core": core,
                "Settings": settings,
                "Other": len(other),
                "PrivateTree": private_tree(alive, stage == "operation"),
            }
        rounds.append({
            "batch": batch, "round": index, "mode": close["Mode"], "stages": stages,
            "outcome": close["Outcome"], "exit_code": close["ExitCode"],
            "open_ms": float(close["OpenMs"]) if close.get("OpenMs") else None,
            "interactive_ms": float(close["InteractiveMs"]) if close.get("InteractiveMs") else None,
            "close_ms": float(close["CloseMs"]) if close["CloseMs"] else None,
        })

    batches = {}
    for batch, rows in sorted(baseline.items()):
        if len(rows) != metadata["BaselineSeconds"] + 1:
            raise ValueError(f"Incomplete idle baseline in batch {batch}.")
        batch_rounds = [row for row in rounds if row["batch"] == batch]
        if len(batch_rounds) != metadata["RoundsPerBatch"]:
            raise ValueError(f"Incomplete rounds in batch {batch}.")
        idle = {key: describe([int(row[key]) for row in rows]) for key in METRICS}
        batch_data = {
            "mode": rows[0]["Mode"], "core_pid": int(rows[0]["PID"]),
            "idle_samples": len(rows), "idle": idle, "return": {}, "trend": {},
        }
        for stage in POST:
            sampled = [row for row in batch_rounds if stage in row["stages"]]
            if not sampled:
                continue
            stage_data = {}
            for key in METRICS:
                band = idle[key]
                noise = band["max"] - band["min"]
                last = [row["stages"][stage]["Core"][key] for row in sampled]
                before = [row["stages"]["pre_open"]["Core"][key] for row in sampled]
                delta = [after - pre for after, pre in zip(last, before)]
                stage_data[key] = {
                    "inside_initial_band": sum(band["min"] <= value <= band["max"] for value in last),
                    "within_round_noise": sum(abs(value) <= noise for value in delta),
                    "delta_vs_pre": describe(delta),
                    "delta_vs_initial": describe([value - band["median"] for value in last]),
                }
            batch_data["return"][stage] = stage_data
        for key in METRICS:
            # Exclude the first three cycles from the post-warm-up slope.
            # Last 5 versus first 5 of the warm range gives a second check.
            values = [row["stages"][trend_stage]["Core"][key] for row in batch_rounds]
            warm = values[3:]
            if len(warm) >= 10:
                slope = median((warm[j] - warm[i]) / (j - i)
                               for i, j in combinations(range(len(warm)), 2))
                shift = median(warm[-5:]) - median(warm[:5])
            else:
                slope = shift = None
            noise = idle[key]["max"] - idle[key]["min"]
            batch_data["trend"][key] = {
                "stage": trend_stage,
                "first": values[0], "last": values[-1], "warm_slope_per_round": slope,
                "late_minus_early_warm": shift, "noise_span": noise,
                "growth_signal": shift is not None and slope > 0 and shift > noise,
            }
        if len(batch_rounds) >= 100:
            reference = sorted(batch_rounds, key=lambda row: row["round"])[10:20]
            repeated = sorted(batch_rounds, key=lambda row: row["round"])[20:]
            batch_data["warm_reference"] = {}
            for key in METRICS:
                band = describe([row["stages"]["pre_open"]["Core"][key] for row in reference])
                post = [row["stages"][trend_stage]["Core"][key] for row in repeated]
                batch_data["warm_reference"][key] = {
                    "pre_open_rounds_11_to_20": band,
                    f"{trend_stage}_rounds_21_onward": describe(post),
                    "inside_warm_band": sum(band["min"] <= value <= band["max"] for value in post),
                    "last_10_median_minus_warm_median": median(post[-10:]) - band["median"],
                }
        batches[batch] = batch_data

    modes = {}
    for mode in sorted({row["mode"] for row in rounds}):
        mode_rounds = [row for row in rounds if row["mode"] == mode]
        close_times = [row["close_ms"] for row in mode_rounds if row["close_ms"] is not None]
        mode_stats = {
            "count": len(mode_rounds), "outcomes": Counter(row["outcome"] for row in mode_rounds),
            "exit_codes": Counter(row["exit_code"] for row in mode_rounds),
            "open_ms": timings([row["open_ms"] for row in mode_rounds if row["open_ms"] is not None]),
            "interactive_ms": timings([row["interactive_ms"] for row in mode_rounds if row["interactive_ms"] is not None]),
            "close_ms": describe(close_times),
            "close_ms_p95": quantiles(close_times, n=20, method="inclusive")[-1] if len(close_times) >= 2 else None,
            "stages": {},
        }
        for stage in STAGES:
            sampled = [row for row in mode_rounds if stage in row["stages"]]
            if not sampled:
                continue
            stage_stats = {}
            for scope in ("Core", "Settings", "PrivateTree"):
                values = [row["stages"][stage][scope] for row in sampled if row["stages"][stage][scope] is not None]
                stage_stats[scope] = {key: describe([row[key] for row in values]) for key in values[0]} if values else None
            stage_stats["RoundsSampled"] = len(sampled)
            stage_stats["RoundsWithOtherDescendants"] = sum(row["stages"][stage]["Other"] > 0 for row in sampled)
            stage_stats["RoundsWithSettings"] = sum(row["stages"][stage]["Settings"] is not None for row in sampled)
            mode_stats["stages"][stage] = stage_stats
        modes[mode] = mode_stats

    navigation = None
    if metadata.get("FourPageLoops"):
        four_pages = read_csv(directory, "four-page.csv")
        observed = [row for row in four_pages if row["Role"] == "Settings" and row["State"] == "alive"]
        loops = metadata["FourPageLoops"]
        if tuple(row["Stage"] for row in observed) != PAGES * loops:
            raise ValueError("Four-page WinUI navigation did not complete.")
        navigation = {
            "loops": loops, "pid": int(observed[0]["PID"]),
            "first_loop": {row["Stage"]: metrics([row]) for row in observed[:4]},
            "last_loop": {row["Stage"]: metrics([row]) for row in observed[-4:]},
            "peaks": metrics(observed, True),
            "close": [row for row in closures if int(row["Batch"]) not in fair_batches],
        }
    return {"metadata": metadata, "batches": batches, "modes": modes, "rounds": rounds,
            "four_page": navigation}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run_directory", type=Path)
    args = parser.parse_args()
    result = summarize(args.run_directory)
    output = args.run_directory / "summary.json"
    output.write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    for mode, data in result["modes"].items():
        print(f"{mode}: {data['count']} rounds, {dict(data['outcomes'])}, close ms {data['close_ms']}")
    print(output)


if __name__ == "__main__":
    main()
