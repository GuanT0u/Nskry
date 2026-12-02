"""Explicit local diagnostic, public fixed text only; no downloads or prewarming.

Profiles the prepared development interpreter, not PyInstaller boot time. Each
round is a fresh process. Nothing here is imported by the shipping plugin.
"""
import argparse
import builtins
import ctypes
from ctypes import wintypes
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import time
from unittest.mock import patch

TEXT = {"en-zh": "Save the screenshot to the clipboard.",
        "zh-en": "将截图保存到剪贴板。"}
LOADING_VARIANTS = ("baseline", "system-malloc", "without-mkl", "numpy-one-thread")


def memory():
    class Counters(ctypes.Structure):
        _fields_ = [("cb", ctypes.c_ulong), ("faults", ctypes.c_ulong)] + [
            (name, ctypes.c_size_t) for name in ("peak_ws", "ws", "peak_paged", "paged",
                "peak_nonpaged", "nonpaged", "commit", "peak_commit", "private")]
    value = Counters()
    value.cb = ctypes.sizeof(value)
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.GetCurrentProcess.restype = ctypes.c_void_p
    psapi = ctypes.WinDLL("psapi", use_last_error=True)
    psapi.GetProcessMemoryInfo.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong]
    if not psapi.GetProcessMemoryInfo(kernel.GetCurrentProcess(), ctypes.byref(value), value.cb):
        raise ctypes.WinError(ctypes.get_last_error())
    class PerformanceInfo(ctypes.Structure):
        _fields_ = [("size", wintypes.DWORD)] + [
            (name, ctypes.c_size_t) for name in ("commit_total", "commit_limit",
                "commit_peak", "physical_total", "physical_available", "system_cache",
                "kernel_total", "kernel_paged", "kernel_nonpaged", "page_size")] + [
            (name, wintypes.DWORD) for name in ("handles", "processes", "threads")]

    system = PerformanceInfo()
    if not psapi.GetPerformanceInfo(ctypes.byref(system), ctypes.sizeof(system)):
        raise ctypes.WinError(ctypes.get_last_error())
    return {**{key: getattr(value, key) for key in ("private", "ws", "peak_ws", "peak_commit")},
            "system_commit_available": (system.commit_limit - system.commit_total) * system.page_size}


def child(root, direction, intra_threads, loading):
    if loading == "system-malloc":
        os.environ["MKL_DISABLE_FAST_MM"] = "1"
    if loading == "without-mkl":
        os.environ["CT2_USE_MKL"] = "0"
    if loading == "numpy-one-thread":
        os.environ["OPENBLAS_NUM_THREADS"] = "1"
    started = time.perf_counter()
    stages = {"entry": memory()}
    native_loader = ctypes.CDLL
    import_module = builtins.__import__

    def load_module(name, *args, **kwargs):
        module = import_module(name, *args, **kwargs)
        if name in {"ctranslate2._ext", "ctranslate2.extensions", "numpy"} and name not in stages:
            stages[name] = memory()
        return module

    def load_native(path, *args, **kwargs):
        name = Path(path).name.lower() if isinstance(path, (str, Path)) else ""
        library = native_loader(path, *args, **kwargs)
        if name in {"ctranslate2.dll", "cudnn64_9.dll", "libiomp5md.dll"}:
            stages[name] = memory()
        return library

    if loading:
        with patch.object(ctypes, "CDLL", load_native), patch.object(builtins, "__import__", load_module):
            import ctranslate2
    else:
        import ctranslate2
    stages["ctranslate2"] = memory()
    import sentencepiece
    stages["imports"] = memory()
    timings = {"imports_ms": (time.perf_counter()-started)*1000, "model_ms": 0,
               "tokenizers_ms": 0, "inference_ms": 0, "prefix_ms": 0}
    constructor = ctranslate2.Translator
    tokenizer = sentencepiece.SentencePieceProcessor

    class Engine:
        def __init__(self, *args, **kwargs):
            if intra_threads is not None:
                kwargs["intra_threads"] = intra_threads
            stages["before_model"] = memory()
            start = time.perf_counter()
            try:
                self.value = constructor(*args, **kwargs)
            finally:
                timings["model_ms"] += (time.perf_counter()-start)*1000
                stages["model"] = memory()

        def translate_batch(self, *args, **kwargs):
            start = time.perf_counter()
            result = self.value.translate_batch(*args, **kwargs)
            timings["inference_ms"] += (time.perf_counter()-start)*1000
            if "first_inference" not in stages:
                stages["first_inference"] = memory()
            return result

    def make_tokenizer(*args, **kwargs):
        start = time.perf_counter()
        result = tokenizer(*args, **kwargs)
        timings["tokenizers_ms"] += (time.perf_counter()-start)*1000
        stages[Path(kwargs["model_file"]).stem] = memory()
        return result

    ctranslate2.Translator = Engine
    sentencepiece.SentencePieceProcessor = make_tokenizer
    source = Path(__file__).resolve().parents[1]/"src/offline_worker.py"
    spec = importlib.util.spec_from_file_location("profiled_worker", source)
    worker = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(worker)
    original_prefix = worker.source_prefix

    def prefix(*args):
        start = time.perf_counter()
        result = original_prefix(*args)
        timings["prefix_ms"] += (time.perf_counter()-start)*1000
        return result

    worker.source_prefix = prefix
    metrics = {}
    try:
        translated = worker.translate(root, direction, TEXT[direction], metrics)
        error_code = None
    except (worker.TranslationError, MemoryError) as error:
        translated = None
        error_code = "memory" if isinstance(error, MemoryError) else str(error)
    stages["finished"] = memory()
    print(json.dumps({"direction": direction, "versions": {"python": sys.version.split()[0],
        "ctranslate2": ctranslate2.__version__, "sentencepiece": sentencepiece.__version__},
        **timings, "body_ms": (time.perf_counter()-started)*1000,
        "process_cpu_ms": time.process_time()*1000, "memory": stages, "parts": metrics.get("parts"),
        "error_code": error_code,
        "text_sha256": hashlib.sha256(translated.encode("utf-8")).hexdigest() if translated else None}))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime-python", type=Path)
    parser.add_argument("--language-root", required=True, type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--rounds", type=int, default=5)
    comparison = parser.add_mutually_exclusive_group()
    comparison.add_argument("--compare-intra-threads", action="store_true")
    comparison.add_argument("--compare-loading", action="store_true")
    parser.add_argument("--child", choices=list(TEXT), help=argparse.SUPPRESS)
    parser.add_argument("--intra-threads", type=int, choices=(1,), help=argparse.SUPPRESS)
    parser.add_argument("--loading", choices=LOADING_VARIANTS,
                        help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.child:
        child(args.language_root.resolve(), args.child, args.intra_threads, args.loading)
        return
    if not args.runtime_python or not args.output or not 1 <= args.rounds <= 20:
        parser.error("Supply runtime-python, a new output file and rounds within 1..20")
    records = []
    for round_ in range(args.rounds):
        for direction in TEXT:
            if args.compare_loading:
                offset = round_ % len(LOADING_VARIANTS)
                variants = LOADING_VARIANTS[offset:] + LOADING_VARIANTS[:offset]
            else:
                variants = [None, 1] if args.compare_intra_threads else [None]
                if round_ % 2:
                    variants.reverse()
            for variant in variants:
                command = [str(args.runtime_python.resolve()), str(Path(__file__).resolve()),
                           "--language-root", str(args.language_root.resolve()), "--child", direction]
                if args.compare_loading:
                    command += ["--loading", variant]
                elif variant is not None:
                    command += ["--intra-threads", str(variant)]
                start = time.perf_counter()
                result = subprocess.run(command, capture_output=True, text=True, timeout=60)
                elapsed = (time.perf_counter()-start)*1000
                row = json.loads(result.stdout) if result.returncode == 0 else {
                    "direction": direction, "exit_code": result.returncode, "stderr": result.stderr}
                row.update(round=round_, intra_threads_override=None if args.compare_loading else variant,
                           process_wall_ms=elapsed)
                if args.compare_loading:
                    row["loading"] = variant
                records.append(row)
    with args.output.open("x", encoding="utf-8") as file:
        json.dump({"scope": "development interpreter; fixed public text; fresh process each round",
                   "records": records}, file, indent=2)
    print(args.output.resolve())


if __name__ == "__main__":
    main()
