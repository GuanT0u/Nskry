"""Summarize timed Settings sessions and their per-process CPU/GPU samples."""

import argparse
import csv
import json
from collections import Counter, defaultdict
from pathlib import Path
from statistics import median, quantiles


ACTIONS = {
    30: "appearance", 40: "hotkeys_scroll", 45: "hotkeys_saved", 55: "plugin_details",
    65: "general", 75: "minimized", 95: "restored",
}


def read(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream))


def stats(values):
    return {
        "n": len(values), "median": median(values), "max": max(values),
        "p95": quantiles(values, n=20, method="inclusive")[-1] if len(values) > 1 else values[0],
    }


def region_summary(root):
    """PSS region types show where changes landed, without identifying allocation stacks."""
    counts = {}
    private = {}
    for path in root.glob("settings-va-*.csv"):
        second = int(path.stem.rsplit("-", 1)[-1])
        types = Counter()
        allocations = Counter()
        for row in read(path):
            if int(row["State"]) != 0x1000:  # MEM_COMMIT
                continue
            size = int(row["Bytes"])
            kind = {0x20000: "private", 0x40000: "mapped", 0x1000000: "image"}.get(int(row["Type"]), "other")
            types[kind] += size
            if kind == "private":
                allocations[row["AllocationBase"]] += size
        counts[second] = dict(types)
        private[second] = allocations
    if not counts:
        return {}
    checkpoints = sorted(counts)
    deltas = {}
    for before, after in zip(checkpoints, checkpoints[1:]):
        old, new = private[before], private[after]
        common = old.keys() & new.keys()
        deltas[f"{before}_to_{after}"] = {
            "same_base_delta": sum(new[base] - old[base] for base in common),
            "new_base_bytes": sum(new[base] for base in new.keys() - old.keys()),
            "disappeared_base_bytes": sum(old[base] for base in old.keys() - new.keys()),
        }
    return {"committed_region_bytes": counts, "private_address_deltas": deltas}


def summarize(root):
    metadata = json.loads((root / "metadata.json").read_text(encoding="utf-8-sig"))
    rounds_path = root / "rounds.csv"
    rounds = read(rounds_path) if rounds_path.is_file() else []
    rows = read(root / "long-session.csv")
    expected = set(range(0, metadata["LongSessionSeconds"] * 1000, 5000))
    workload = metadata.get("LongSessionWorkload", "Mixed")
    action_schedule = {
        "Mixed": ACTIONS,
        "Idle": {},
        "Navigation": {second: ACTIONS[second] for second in (30, 40, 55, 65)},
        "Save": {45: ACTIONS[45]},
    }[workload]
    grouped = defaultdict(lambda: defaultdict(list))
    previous = {}
    observed = defaultdict(set)
    identities = defaultdict(set)
    delays = []
    verified_actions = Counter()
    issues = []
    for row in rows:
        if row["State"] != "alive":
            continue
        role = row["Role"]
        key = (row["PID"], row["Created"])
        identities[role].add(key)
        observed[role].add(int(row["TargetMs"]))
        stage = row["Stage"]
        elapsed = float(row["ActualMs"])
        if role == "Settings":
            target = int(row["TargetMs"])
            delays.append(elapsed - target)
            expected_action = action_schedule.get(target // 1000 % 120)
            if expected_action:
                if stage != expected_action:
                    issues.append(f"Expected {expected_action} at {target} ms, observed {stage}.")
                else:
                    verified_actions[stage] += 1
        cpu = int(row["CpuTime100ns"])
        group = grouped[(role, stage)]
        for metric in ("PrivateCommit", "PrivateWS", "WorkingSet", "Threads", "Handles", "Gdi", "User"):
            group[metric].append(int(row[metric]))
        # A single-stage interval avoids assigning a navigation or activation
        # spike to whatever state happens to follow it.
        if key in previous:
            last_stage, last_ms, last_cpu = previous[key]
            if last_stage == stage and elapsed > last_ms and cpu >= last_cpu:
                group["CPUPercentOfOneLogicalProcessor"].append((cpu - last_cpu) / (100 * (elapsed - last_ms)))
        previous[key] = (stage, elapsed, cpu)
    for role in ("Core", "Settings"):
        if observed[role] != expected or len(identities[role]) != 1:
            issues.append(f"{role} has {len(observed[role])}/{len(expected)} samples and {len(identities[role])} process identities.")
    if len(rounds) != 1 or rounds[0]["Outcome"] != "normal_exit":
        issues.append("Session did not complete with normal process exit.")
    failure_path = root / "failure.json"
    failure = json.loads(failure_path.read_text(encoding="utf-8-sig")) if failure_path.is_file() else None
    if failure:
        issues.append(failure["Error"])

    gpu = defaultdict(list)
    states = Counter()
    gpu_by_role = defaultdict(list)
    memory_by_point = defaultdict(float)
    roles_by_pid = {pid: role for role, entries in identities.items() for pid, _ in entries}
    if (root / "gpu.csv").exists():
        for counter in read(root / "gpu.csv"):
            states[counter["State"]] += 1
            if counter["State"] == "observed":
                metric = counter["Counter"].rsplit("\\", 1)[-1]
                value = float(counter["Value"])
                key = counter["Stage"], counter["Instance"], metric
                gpu[key].append(value)
                role = roles_by_pid.get(counter["Pid"], "Unknown")
                if metric in ("dedicated usage", "shared usage"):
                    memory_by_point[role, counter["Stage"], metric, counter["TargetMs"]] += value
                else:
                    # Keep the engine name so unrelated engines are never summed.
                    engine = counter["Instance"].split("_engtype_", 1)[-1]
                    gpu_by_role[role, counter["Stage"], engine].append(value)
    for (role, stage, metric, _), value in memory_by_point.items():
        gpu_by_role[role, stage, metric].append(value)
    action_cpu = defaultdict(list)
    if (root / "long-actions-cpu.csv").exists():
        for row in read(root / "long-actions-cpu.csv"):
            key = row["Role"], row["Stage"]
            action_cpu[key].append(int(row["CpuTime100ns"]) / 10000)
    trend = {}
    duration = metadata["LongSessionSeconds"]
    if not issues and duration >= 720:
        for role in ("Core", "Settings"):
            trend[role] = {}
            role_rows = [row for row in rows if row["State"] == "alive" and row["Role"] == role]
            # Compare equivalent points in the recurring two-minute workload.
            early = [row for row in role_rows if 240000 <= int(row["TargetMs"]) < 480000]
            late = [row for row in role_rows if
                    (duration // 120 * 120 - 240) * 1000 <= int(row["TargetMs"]) <
                    (duration // 120 * 120) * 1000]
            for metric in ("PrivateCommit", "PrivateWS", "WorkingSet", "Threads", "Handles"):
                before = median(int(row[metric]) for row in early)
                after = median(int(row[metric]) for row in late)
                trend[role][metric] = {"early_median": before, "late_median": after, "delta": after - before}
    return {
        "completed": not issues,
        "issues": issues,
        "exit": rounds[0] if len(rounds) == 1 else None,
        "last_sample_ms": max(observed["Settings"], default=None),
        "verified_actions": verified_actions,
        "sampling_delay_ms": stats(delays) if delays else {},
        "samples_more_than_one_interval_late": sum(delay >= 5000 for delay in delays),
        "stats": {"/".join(key): {metric: stats(values) for metric, values in group.items()}
                  for key, group in grouped.items()},
        "gpu_state_counts": states,
        "gpu": {"/".join(key): stats(values) for key, values in gpu.items()},
        "gpu_role_statistics": {"/".join(key): stats(values) for key, values in gpu_by_role.items()},
        "action_cpu_ms": {"/".join(key): stats(values) for key, values in action_cpu.items()},
        "matched_window_trend": trend,
        "address_space": region_summary(root),
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run_directory", type=Path)
    directory = parser.parse_args().run_directory
    result = summarize(directory)
    (directory / "session-summary.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    if not result["completed"]:
        raise SystemExit("Session incomplete. Partial statistics were saved to session-summary.json.")
