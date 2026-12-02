"""Replace the pinned Windows wheel's native runtime in a freshly frozen tree."""
import argparse
from pathlib import Path
import shutil

import pefile


def imports(binary):
    return [item for directory in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT")
            for item in getattr(binary, directory, [])]


def stage_runtime(internal, cpu_library, use_system_crt):
    package = internal / "ctranslate2"
    extensions = list(package.glob("_ext.*.pyd"))
    if len(extensions) != 1:
        raise SystemExit("Expected one CTranslate2 Python extension")
    extension = pefile.PE(str(extensions[0]))
    replacement = pefile.PE(str(cpu_library), max_symbol_exports=100000)
    if extension.FILE_HEADER.Machine != 0x8664 or replacement.FILE_HEADER.Machine != 0x8664:
        raise SystemExit("Expected x64 CTranslate2 binaries")
    required = {symbol.name for library in imports(extension) if library.dll.lower() == b"ctranslate2.dll"
                for symbol in library.imports}
    export_directory = getattr(replacement, "DIRECTORY_ENTRY_EXPORT", None)
    exports = {symbol.name for symbol in export_directory.symbols if symbol.name} if export_directory else set()
    if not required or required - exports:
        raise SystemExit("The CPU DLL does not export all names required by the Python extension")

    replaced = {"ctranslate2.dll", "cudnn64_9.dll", "libiomp5md.dll"}
    forbidden = (b"cudnn", b"cublas", b"nvcuda", b"libiomp", b"mkl", b"libssl", b"libcrypto")
    binaries = list(internal.rglob("*")) + [internal.parent / "nskry-translate-worker.exe"]
    for path in binaries:
        if path.suffix.lower() not in {".dll", ".pyd", ".exe"}:
            continue
        if path.parent == package and path.name in replaced:
            continue
        binary = pefile.PE(str(path))
        if path.name.lower().encode("utf-8").startswith(forbidden) or any(
                library.dll.lower().startswith(forbidden) for library in imports(binary)):
            raise SystemExit(f"Unexpected native dependency in {path.relative_to(internal.parent)}")
    if any(library.dll.lower().startswith(forbidden) for library in imports(replacement)):
        raise SystemExit("Replacement library imports a dependency excluded from the offline runtime")

    shutil.copyfile(cpu_library, package / "ctranslate2.dll")
    for name in replaced - {"ctranslate2.dll"}:
        (package / name).unlink(missing_ok=True)
    if use_system_crt:
        # Nskry targets Windows 10+ with OS API sets and a central x64 VC++
        # redistributable. Leave vendor-private binaries inside their wheels.
        central_crt = {"ucrtbase.dll", "vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll"}
        for path in internal.glob("*.dll"):
            name = path.name.lower()
            if name in central_crt or name.startswith(("api-ms-win-core-", "api-ms-win-crt-")):
                path.unlink()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("internal", type=Path)
    parser.add_argument("cpu_library", type=Path)
    parser.add_argument("--use-system-crt", action="store_true")
    args = parser.parse_args()
    stage_runtime(args.internal, args.cpu_library, args.use_system_crt)
