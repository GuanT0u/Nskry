"""Replace the pinned Windows wheel's native runtime in a freshly frozen tree."""
import argparse
from pathlib import Path
import shutil

import pefile

SYSTEM_DLLS = {
    "advapi32.dll", "bcrypt.dll", "iphlpapi.dll", "kernel32.dll", "ole32.dll",
    "oleaut32.dll", "propsys.dll", "rpcrt4.dll", "user32.dll", "version.dll", "ws2_32.dll",
}
CENTRAL_CRT = {"ucrtbase.dll", "vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll"}
OS_API_SETS = ("api-ms-win-core-", "api-ms-win-crt-")
FORBIDDEN = ("cudnn", "cublas", "nvcuda", "libiomp", "mkl", "libssl", "libcrypto")


def imports(binary):
    return [item for directory in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT")
            for item in getattr(binary, directory, [])]


def validate_native_dependencies(internal, use_system_crt):
    root = internal.parent
    system_dlls = SYSTEM_DLLS | CENTRAL_CRT if use_system_crt else SYSTEM_DLLS
    for path in root.rglob("*"):
        if not path.is_file() or path.suffix.lower() not in {".dll", ".pyd", ".exe"}:
            continue
        with pefile.PE(str(path), fast_load=True) as binary:
            binary.parse_data_directories(directories=[
                pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"],
                pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT"],
            ])
            dependencies = {library.dll.decode("ascii").lower() for library in imports(binary)}
        relative = path.relative_to(root)
        if path.name.lower().startswith(FORBIDDEN) or any(name.startswith(FORBIDDEN) for name in dependencies):
            raise SystemExit(f"Unexpected native dependency in {relative}")

        # The bootloader adds _internal. Extension modules can load from
        # their own directory, and NumPy's hook exposes its wheel-private DLLs.
        directories = {path.parent, internal, root}
        if path.is_relative_to(internal / "numpy") or path.parent == internal / "numpy.libs":
            directories.add(internal / "numpy.libs")
        for name in sorted(dependencies):
            if name in system_dlls or name.startswith(OS_API_SETS):
                continue
            if not any((directory / name).is_file() for directory in directories):
                raise SystemExit(f"Missing native dependency {name} imported by {relative}")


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

    shutil.copyfile(cpu_library, package / "ctranslate2.dll")
    for name in ("cudnn64_9.dll", "libiomp5md.dll"):
        (package / name).unlink(missing_ok=True)
    if use_system_crt:
        # Nscry targets Windows 10+ with OS API sets and a central x64 VC++
        # redistributable. Leave vendor-private binaries inside their wheels.
        for path in internal.glob("*.dll"):
            name = path.name.lower()
            if name in CENTRAL_CRT or name.startswith(OS_API_SETS):
                path.unlink()
    validate_native_dependencies(internal, use_system_crt)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("internal", type=Path)
    parser.add_argument("cpu_library", type=Path)
    parser.add_argument("--use-system-crt", action="store_true")
    args = parser.parse_args()
    stage_runtime(args.internal, args.cpu_library, args.use_system_crt)
