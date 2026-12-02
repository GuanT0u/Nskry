"""Count verified thread wakeups in lossless Settings idle traces."""
import argparse
from collections import Counter
import csv
from datetime import datetime
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory


THREAD_PROVIDER = "{3d6fa8d1-fe05-11d0-9dda-00c04fd7ba7c}"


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


def analyze(directory):
    stats = (directory / "trace-stats.txt").read_text(encoding="utf-8")
    for kind in ("Buffers", "Events"):
        if not re.search(rf"^Total # Lost {kind}\s*:\s*0\s*$", stats, re.MULTILINE):
            raise ValueError("A zero-loss xperf trace is required.")
    timestamp = re.search(r"^Start time \(UTC\)\s*:\s*(\d{4}/\d{2}/\d{2}):([\d:.]+)",
                          stats, re.MULTILINE)
    if not timestamp:
        raise ValueError("Missing UTC trace origin in xperf statistics.")
    origin = datetime.fromisoformat(timestamp[1].replace("/", "-") + "T" + timestamp[2] + "+00:00")
    with (directory / "workload/idle-windows.csv").open(encoding="utf-8-sig", newline="") as stream:
        windows = list(csv.DictReader(stream))
    if (len(windows) != 2 or windows[0]["Stage"] != "idle_baseline" or int(windows[0]["SettingsPID"]) != 0
            or int(windows[1]["SettingsPID"]) <= 0 or windows[0]["CorePID"] != windows[1]["CorePID"]
            or windows[1]["Stage"] not in ("idle_focused", "idle_unfocused", "minimized")):
        raise ValueError("A completed Core-only/Settings idle pair is required.")
    rows = []
    threads = []
    with TemporaryDirectory(dir=directory) as temporary:
        dump = Path(temporary) / "scheduling.csv"
        for window in windows:
            start, end = [round((datetime.fromisoformat(window[key]) - origin).total_seconds() * 1e6)
                          for key in ("StartUtc", "EndUtc")]
            if not 0 <= start < end:
                raise ValueError("Invalid idle window relative to the trace origin.")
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


def write_rows(path, rows, fields):
    with path.open("x", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fields)
        writer.writeheader()
        writer.writerows(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace_directory", type=Path)
    args = parser.parse_args()
    rows, threads = analyze(args.trace_directory.resolve())
    write_rows(args.trace_directory / "idle-wakeups.csv", rows,
               ("stage", "role", "pid", "seconds", "wakeups", "wakeups_per_second"))
    write_rows(args.trace_directory / "idle-wakeup-threads.csv", threads,
               ("stage", "role", "pid", "tid", "wait_reason", "ready_by_pid", "wakeups"))


if __name__ == "__main__":
    main()
