"""Verify the new retention reader against exact server binaries, without executing BDS.

This is an offline layout check, not native/live qualification. Install lief,
capstone and pyelftools, then supply either or both platform executables.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[1]


def verify(path: Path, platform: str) -> dict:
    # Bind to the same full-file identity enforced by Native::install.
    expected = {"windows": "b291c6ad67f821e3fedef46a0b6f11a18c9168de7b4f321c7db8d69ad3680cd0",
                "linux": "e8acca93e468e523677c2958c9c93c1aab8e26e85c38a7cced9aa1c85514c765"}[platform]
    actual = hashlib.sha256(path.read_bytes()).hexdigest()
    if actual != expected:
        raise ValueError(f"Unsupported {platform} executable: {actual}")
    if platform == "windows":
        import lief
        image = lief.PE.parse(str(path))
        base = image.optional_header.imagebase
        read = lambda address, size: bytes(image.get_content_from_virtual_address(address, size))
        pointer = lambda address: struct.unpack("<Q", read(address, 8))[0] - base
        manager, table, wrapper, shift = 0xDDCC50, 0xBAABBF0, 0xB9C17A0, 0
        signatures = [(manager, "488b8178020000c3"),
                      (pointer(table + 3 * 8), "488d4138c3"),
                      (pointer(table + 4 * 8), "48837938ff0f95c0c3"),
                      (pointer(table + 10 * 8), "488d8138020000c3"),
                      (pointer(table + 23 * 8), "0fb64157c3")]
    else:
        from elf_image import Image
        image = Image(path)
        read, pointer = image.read, image.pointer
        manager, table, wrapper, shift = 0xCB98160, 0xFD250C8, 0xFD24418, 1
        signatures = [(manager, "488b8750020000c3"),
                      (pointer(table + 4 * 8), "488d4730c3"),
                      (pointer(table + 5 * 8), "48837f30ff0f95c0c3"),
                      (pointer(table + 11 * 8), "488d87a0020000c3"),
                      (pointer(table + 24 * 8), "0fb6474fc3")]
    checks = []
    for address, signature in signatures:
        expected_bytes = bytes.fromhex(signature)
        if read(address, len(expected_bytes)) != expected_bytes:
            raise ValueError(f"Retention reader signature mismatch at {address:#x}")
        checks.append({"address": hex(address), "bytes": signature})
    # Native getDimensionId dereferences TickingAreaView's shared source at +8.
    dimension_getter = pointer(wrapper + (4 + shift) * 8)
    prefix = "564883ec20488b4108" if platform == "windows" else "488b4708"
    if not read(dimension_getter, 32).startswith(bytes.fromhex(prefix)):
        raise ValueError("TickingAreaView source owner is not at +8")
    checks.append({"address": hex(dimension_getter), "source_owner_offset": 8})
    # The area's destructor resets the embedded parent ChunkViewSource's vptr.
    # Preserve that source's own loading neighborhood as well as the child view.
    parent_offset = 0x78 if platform == "windows" else 0x70
    parent_store = "48894678" if platform == "windows" else "48894370"
    destructor = pointer(table)
    if bytes.fromhex(parent_store) not in read(destructor, 512):
        raise ValueError("TickingArea embedded parent source offset changed")
    checks.append({"address": hex(destructor), "parent_source_offset": parent_offset})
    return {"platform": platform, "sha256": actual, "checks": checks,
            "retention_policy": 2, "offline_layout_verified": True, "live_qualified": False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--windows-bds", type=Path)
    parser.add_argument("--linux-bds", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    results = [verify(path, platform) for platform, path in
               (("windows", args.windows_bds), ("linux", args.linux_bds)) if path]
    if not results:
        parser.error("Supply --windows-bds and/or --linux-bds")
    report = json.dumps({"results": results}, indent=2) + "\n"
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(report, encoding="utf-8")
    print(report, end="")


if __name__ == "__main__":
    main()
