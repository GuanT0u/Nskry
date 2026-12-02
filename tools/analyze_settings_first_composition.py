"""Find the DWM frame cycle preceding Settings attribution in a short trace."""
import argparse
import csv
from datetime import datetime
import json
from pathlib import Path
import re

from analyze_settings_idle import trace_times


DWM_EVENT = re.compile(
    r"Microsoft-Windows-Dwm-Core/([^/]+)/win:(\w+),\s*(\d+),"
    r"\s*dwm\.exe\s+\(\s*(\d+)\),\s*(\d+),"
)


def find_cycle(events, settings_pid, request_us):
    cycles = {}
    for line in events:
        match = DWM_EVENT.match(line)
        if not match:
            continue
        event, opcode, timestamp, pid, tid = match.groups()
        timestamp = int(timestamp)
        key = (pid, tid)
        if event == "SCHEDULE_PROCESS_FRAME" and opcode == "Start":
            cycles[key] = {"dwm_pid": int(pid), "dwm_tid": int(tid), "cycle_start_us": timestamp}
            continue
        if key not in cycles:
            continue
        cycle = cycles[key]
        if event == "SCHEDULE_PROCESS_FRAME" and opcode == "Stop":
            cycle["cycle_stop_us"] = timestamp
        elif event == "CurrentFrameId":
            frame_id = re.search(r"FrameId : (\d+)", line)
            if frame_id:
                cycle["dwm_frame_id"] = int(frame_id[1])
        elif event == "SCHEDULE_PRESENT" and opcode in ("Start", "Stop"):
            cycle["present_event_count"] = cycle.get("present_event_count", 0) + 1
            cycle[f"present_{opcode.lower()}_us"] = timestamp
        elif event == "PROCESS_ATTRIBUTION":
            rendered = re.search(r"CompositorRendered : \[([^\]]*)\]", line)
            if timestamp >= request_us and rendered and str(settings_pid) in rendered[1].split(" : "):
                cycle["settings_attribution_us"] = timestamp
                return cycle
    raise ValueError("No matching DWM render attribution after an observed cycle start.")


def request_timing(directory, presents, origin):
    desktop_path = directory / "workload/frames-1.csv"
    if not desktop_path.exists():
        with (directory / "workload/rounds.csv").open(encoding="utf-8-sig", newline="") as stream:
            rounds = list(csv.DictReader(stream))
        if len(rounds) != 1:
            raise ValueError("Use an export from a single Settings open.")
        run = rounds[0]
        request_us = (datetime.fromisoformat(run["OpenRequestUtc"]) - origin).total_seconds() * 1e6
        return int(run["SettingsPID"]), request_us, {}

    with desktop_path.open(encoding="utf-8-sig", newline="") as stream:
        frames = list(csv.DictReader(stream))
    requests = {(int(row["RequestQpc"]), int(row["QpcFrequency"])) for row in frames}
    pids = {int(row["OwnerPid"]) for row in frames} - {0}
    if len(requests) != 1 or len(pids) != 1:
        raise ValueError("Expected one open request and one Settings process in the desktop frame log.")
    request_qpc, frequency = requests.pop()
    if frequency <= 0 or not presents or "QPCTime" not in presents[0]:
        raise ValueError("Export the PresentMon CSV with --qpc_time.")
    trace_qpc = {int(row["QPCTime"]) - round(float(row["TimeInSeconds"]) * frequency) for row in presents}
    if len(trace_qpc) != 1:
        raise ValueError("PresentMon QPC and relative times do not share a unique origin.")
    request_us = (request_qpc - trace_qpc.pop()) * 1e6 / frequency
    owner = pids.pop()
    visible = [row for row in frames if int(row["OwnerPid"]) == owner and int(row["Hash"]) != 0]
    first = next((row for row in visible if row["NonUniform"] == "1"), None)
    desktop = {}
    if first:
        desktop = {"first_observed_desktop_content_ms": (int(first["FrameQpc"]) - request_qpc) * 1000 / frequency,
                   "first_observed_desktop_accumulated_frames": int(first["Accumulated"])}
        settled = len(frames) - 1
        last_key = (frames[-1]["OwnerPid"], frames[-1]["Hash"])
        while settled and (frames[settled - 1]["OwnerPid"], frames[settled - 1]["Hash"]) == last_key:
            settled -= 1
        if len(frames) - settled >= 3 and last_key[0] == str(owner) and frames[-1]["NonUniform"] == "1":
            desktop["settled_desktop_signature_ms"] = (int(frames[settled]["FrameQpc"]) - request_qpc) * 1000 / frequency
    return owner, request_us, desktop


def analyze(directory):
    origin, _ = trace_times(directory / "trace-stats.txt")
    with (directory / "presents-all-relative.csv").open(encoding="utf-8-sig", newline="") as stream:
        presents = list(csv.DictReader(stream))
    settings_pid, request_us, desktop = request_timing(directory, presents, origin)
    with (directory / "composition-events.csv").open(encoding="utf-8", errors="replace") as stream:
        cycle = find_cycle(stream, settings_pid, request_us)
    result = {"settings_pid": settings_pid, **cycle, **desktop,
              "attribution_ms_from_request": (cycle["settings_attribution_us"] - request_us) / 1000}
    if (cycle.get("present_event_count") != 2
            or not all(key in cycle for key in ("dwm_frame_id", "cycle_stop_us", "present_start_us", "present_stop_us"))
            or not cycle["cycle_start_us"] <= cycle["present_start_us"] < cycle["present_stop_us"]
            <= cycle["cycle_stop_us"] <= cycle["settings_attribution_us"]):
        result["dwm_display_candidate_count"] = 0
        return result
    candidates = [row for row in presents if int(row["ProcessID"]) == cycle["dwm_pid"] and row["Dropped"] == "0"
                  and row["msUntilDisplayed"] and float(row["msUntilDisplayed"]) > 0
                  and cycle["present_start_us"] <= float(row["TimeInSeconds"]) * 1e6 <= cycle["present_stop_us"]]
    result["dwm_display_candidate_count"] = len(candidates)
    if len(candidates) == 1:
        present = candidates[0]
        present_us = float(present["TimeInSeconds"]) * 1e6
        result["dwm_present_candidate_us"] = present_us
        result["dwm_candidate_display_ms_from_request"] = (
            (present_us - request_us) / 1000 + float(present["msUntilDisplayed"]))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace_directory", type=Path)
    print(json.dumps(analyze(parser.parse_args().trace_directory), indent=2))
