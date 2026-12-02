"""Analyze scheduler events or E3 energy estimates in lossless Settings idle traces."""
import argparse
from collections import Counter
import csv
from datetime import datetime
import json
from pathlib import Path, PureWindowsPath
import re
import subprocess
from tempfile import TemporaryDirectory


THREAD_PROVIDER = "{3d6fa8d1-fe05-11d0-9dda-00c04fd7ba7c}"
ENERGY_PROVIDER = "{DDCC3826-A68A-4E0D-BCFD-9C06C27C6948}"
ENERGY_EVENT = re.compile(r"Microsoft-Windows-Energy-Estimation-Engine/QueryStats/EnergyEstimate,\s*(\d+),")


def process_id(field):
    _, sep, pid = field.rpartition("(")
    return int(pid.rstrip(") ")) if sep else 0


def wake_counts(events, pids, start, end):
    waiting = {}
    ready = {}
    counts = Counter()
    seen = set()
    for event in events:
        event = event.lstrip()
        kind, _, tail = event.partition(",")
        if kind not in ("CSwitch", "ReadyThread", "T-End"):
            continue
        fields = tail.split(",", 12)
        timestamp = fields[0].strip()
        if not timestamp.isdigit() or not start <= int(timestamp) < end:
            continue
        seen.add(kind)
        if kind == "CSwitch":
            outgoing = process_id(fields[7]), int(fields[8])
            incoming = process_id(fields[1]), int(fields[2])
            if outgoing[0] in pids and fields[11].strip() == "Waiting":
                waiting[outgoing] = fields[12].split(",", 1)[0].strip()
            if incoming[0] in pids:
                if incoming in ready:
                    counts[(*incoming, *ready.pop(incoming))] += 1
                waiting.pop(incoming, None)
        elif kind == "ReadyThread":
            if fields[5].strip() != "Unwait":
                continue
            thread = process_id(fields[3]), int(fields[4])
            if thread in waiting:
                ready.setdefault(thread, (waiting[thread], process_id(fields[1])))
        else:
            thread = process_id(fields[1]), int(fields[2])
            waiting.pop(thread, None)
            ready.pop(thread, None)
    if not {"CSwitch", "ReadyThread"} <= seen:
        raise ValueError("Window lacks context-switch or ready-thread events.")
    return counts


def trace_times(stats_path):
    stats = stats_path.read_text(encoding="utf-8")
    for kind in ("Buffers", "Events"):
        if not re.search(rf"^Total # Lost {kind}\s*:\s*0\s*$", stats, re.MULTILINE):
            raise ValueError("A zero-loss xperf trace is required.")
    times = re.findall(r"^(?:Start|End) time \(UTC\)\s*:\s*(\d{4}/\d{2}/\d{2}):([\d:.]+)",
                       stats, re.MULTILINE)
    if len(times) != 2:
        raise ValueError("Missing UTC trace bounds in xperf statistics.")
    return tuple(datetime.fromisoformat(day.replace("/", "-") + "T" + time + "+00:00")
                 for day, time in times)


def idle_windows(directory):
    origin, trace_end = trace_times(directory / "trace-stats.txt")
    duration_us = round((trace_end - origin).total_seconds() * 1e6)
    with (directory / "workload/idle-windows.csv").open(encoding="utf-8-sig", newline="") as stream:
        windows = list(csv.DictReader(stream))
    settings_states = {"idle_focused", "idle_unfocused", "minimized"}
    stages = tuple("settings" if row["Stage"] in settings_states else row["Stage"] for row in windows)
    if stages not in (("idle_baseline", "settings"), ("settings", "idle_after_close"),
                       ("idle_baseline", "settings", "idle_after_close")):
        raise ValueError("A completed Core-only/Settings idle comparison is required.")
    core_pid = int(windows[0]["CorePID"])
    if core_pid <= 0 or any(int(row["CorePID"]) != core_pid
                            or (int(row["SettingsPID"]) <= 0 if row["Stage"] in settings_states
                                else int(row["SettingsPID"]) != 0) for row in windows):
        raise ValueError("Inconsistent process identities across the idle comparison.")
    previous_end = 0
    for window in windows:
        start, end = [round((datetime.fromisoformat(window[key]) - origin).total_seconds() * 1e6)
                      for key in ("StartUtc", "EndUtc")]
        if not previous_end <= start < end <= duration_us:
            raise ValueError("Invalid idle window relative to the trace origin.")
        previous_end = end
        yield window, start, end


def analyze(directory, windows):
    rows = []
    threads = []
    with TemporaryDirectory(dir=directory) as temporary:
        dump = Path(temporary) / "scheduling.csv"
        for window, start, end in windows:
            subprocess.run(["xperf", "-i", str(directory / "settings.etl"), "-o", str(dump), "-a", "dumper",
                            "-range", str(start), str(end), "-provider", THREAD_PROVIDER], check=True)
            pids = {role: int(window[f"{role}PID"]) for role in ("Core", "Settings")}
            stage = window["Stage"]
            with dump.open(encoding="utf-8", errors="replace") as events:
                counts = wake_counts(events, set(pids.values()) - {0}, start, end)
            for role, pid in pids.items():
                if pid:
                    seconds = (end - start) / 1e6
                    total = 0
                    for (owner, tid, wait_reason, ready_by_pid), count in counts.most_common():
                        if owner == pid:
                            total += count
                            threads.append(dict(stage=stage, role=role, pid=pid, tid=tid, wait_reason=wait_reason,
                                                ready_by_pid=ready_by_pid, wakeups=count))
                    rows.append(dict(stage=stage, role=role, pid=pid, seconds=seconds, wakeups=total,
                                     wakeups_per_second=total / seconds))
    return rows, threads


def energy_estimates(events, windows, paths):
    for line in events:
        event = ENERGY_EVENT.match(line)
        if not event:
            continue
        name = re.search(r'AppName : \\"(.*?)\\"', line)
        if not name:
            continue
        app = name[1]
        if re.fullmatch(r"EMI_RAPL_Package\d+_PKG", app):
            role = "CPU package"
        else:
            role = next((role for role, path in paths.items() if app.casefold().endswith(path)), None)
            if role is None:
                continue
        fields = dict(re.findall(
            r"\b(CpuEnergy|GpuEnergy|EmiEnergy|RecordMeasured|TimeInMSec) : (\d+)", line))
        end_us = int(event[1])
        start_us = end_us - int(fields["TimeInMSec"]) * 1000
        for window, start, end in windows:
            if start <= start_us < end_us <= end:
                if role == "Settings" and int(window["SettingsPID"]) == 0:
                    raise ValueError("Settings energy appeared in a Core-only window.")
                yield dict(stage=window["Stage"], role=role, app=app, start_us=start_us, end_us=end_us, **fields)


def analyze_energy(directory, windows):
    metadata = json.loads((directory / "workload/metadata.json").read_text(encoding="utf-8-sig"))
    # Match the fixture path after the drive; xperf uses NT device prefixes.
    paths = {role: "\\" + "\\".join(PureWindowsPath(metadata[role]["Path"]).parts[1:]).casefold()
             for role in ("Core", "Settings")}
    events_path = directory / "power-events.csv"
    if not events_path.exists():
        with TemporaryDirectory(dir=directory) as temporary:
            dump = Path(temporary) / events_path.name
            subprocess.run(["xperf", "-i", str(directory / "settings.etl"), "-o", str(dump),
                            "-a", "dumper", "-add_fieldnames", "-provider", ENERGY_PROVIDER], check=True)
            dump.rename(events_path)
    with events_path.open(encoding="utf-8", errors="replace") as events:
        rows = list(energy_estimates(events, windows, paths))
    write_rows(directory / "idle-energy.csv", rows,
               ("stage", "role", "app", "start_us", "end_us", "TimeInMSec",
                "CpuEnergy", "GpuEnergy", "EmiEnergy", "RecordMeasured"))


def write_rows(path, rows, fields):
    with path.open("x", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fields)
        writer.writeheader()
        writer.writerows(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace_directory", type=Path)
    parser.add_argument("--energy-only", action="store_true", help="Export complete E3 buckets instead of wakeups.")
    args = parser.parse_args()
    directory = args.trace_directory.resolve()
    windows = list(idle_windows(directory))
    if args.energy_only:
        analyze_energy(directory, windows)
        return
    rows, threads = analyze(directory, windows)
    write_rows(args.trace_directory / "idle-wakeups.csv", rows,
               ("stage", "role", "pid", "seconds", "wakeups", "wakeups_per_second"))
    write_rows(args.trace_directory / "idle-wakeup-threads.csv", threads,
               ("stage", "role", "pid", "tid", "wait_reason", "ready_by_pid", "wakeups"))


if __name__ == "__main__":
    main()
