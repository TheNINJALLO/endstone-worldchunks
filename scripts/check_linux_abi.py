"""Reject Linux plugins that require a newer glibc or external compiler libraries."""
import argparse
import hashlib
import json
from pathlib import Path
import re

SYSTEM_LIBRARIES = {"libc.so.6", "libm.so.6", "libdl.so.2", "libpthread.so.0", "librt.so.1", "libgcc_s.so.1", "ld-linux-x86-64.so.2"}


def version(value):
    if not re.fullmatch(r"[0-9]+(?:\.[0-9]+)+", value):
        raise ValueError("Unrecognized glibc version: " + value)
    return tuple(map(int, value.split(".")))


def validate(requirements, libraries, ceiling):
    unexpected = set(libraries) - SYSTEM_LIBRARIES
    if unexpected:
        raise ValueError("Unexpected runtime libraries: " + ", ".join(sorted(unexpected)))
    glibc = []
    for name in requirements:
        if name.startswith("GLIBCXX_") or name.startswith("CXXABI_"):
            raise ValueError("The plugin must use its static libc++ runtime: " + name)
        if name.startswith("GLIBC_"):
            number = name.removeprefix("GLIBC_")
            if version(number) > version(ceiling):
                raise ValueError(f"{name} exceeds the glibc {ceiling} baseline")
            glibc.append(number)
    if not glibc:
        raise ValueError("No glibc symbol requirements found")
    return max(glibc, key=version)


def inspect(path, ceiling="2.31"):
    from elftools.elf.elffile import ELFFile
    with path.open("rb") as source:
        elf = ELFFile(source)
        if elf.elfclass != 64 or not elf.little_endian or elf.header["e_machine"] != "EM_X86_64":
            raise ValueError("Expected a Linux ELF64 x86-64 plugin")
        required = elf.get_section_by_name(".gnu.version_r")
        dynamic = elf.get_section_by_name(".dynamic")
        if required is None or dynamic is None:
            raise ValueError("Missing ELF version requirements or dynamic section")
        requirements = sorted({entry.name for _, entries in required.iter_versions() for entry in entries})
        libraries = sorted({tag.needed for tag in dynamic.iter_tags() if tag.entry.d_tag == "DT_NEEDED"})
        maximum = validate(requirements, libraries, ceiling)
    return {"sha256": hashlib.sha256(path.read_bytes()).hexdigest(), "max_glibc": maximum,
            "needed_libraries": libraries, "symbol_versions": requirements}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binaries", nargs="+", type=Path)
    parser.add_argument("--max-glibc", default="2.31")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    report = {"passed": True, "max_allowed_glibc": args.max_glibc,
              "files": {path.name: inspect(path, args.max_glibc) for path in args.binaries}}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report, indent=2))
