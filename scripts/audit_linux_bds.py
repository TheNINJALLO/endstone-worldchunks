"""Verify a downloaded Linux BDS ZIP and record its ELF/debug-information identity."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def audit(path):
    profile = json.loads((ROOT / "compatibility/bds-1.26.71.json").read_text(encoding="utf-8"))
    expected = profile["server_files"]["linux-x64"]
    with path.open("rb") as source:
        digest = hashlib.file_digest(source, "sha256").hexdigest()
    if digest != expected["archive"]["sha256"]:
        raise ValueError("Archive is not the verified BDS 1.26.71.1 Linux package")
    with zipfile.ZipFile(path) as archive:
        binary = archive.read("bedrock_server")
        names = archive.namelist()
    executable_sha = hashlib.sha256(binary).hexdigest()
    if executable_sha != expected["executable"]["sha256"]:
        raise ValueError("Executable identity differs from the native compatibility profile")
    header = struct.unpack_from("<16sHHIQQQIHHHHHH", binary)
    if header[0][:6] != b"\x7fELF\x02\x01" or header[2] != 62:
        raise ValueError("Expected a little-endian ELF64 x86-64 executable")
    sections = [struct.unpack_from("<IIQQQQIIQQ", binary, header[6] + i * header[11]) for i in range(header[12])]
    strings_section = sections[header[13]]
    strings = binary[strings_section[4]:strings_section[4] + strings_section[5]]
    section_names = {strings[s[0]:].split(b"\0", 1)[0].decode("ascii"): s[5] for s in sections}
    return {"bds": "1.26.71.1", "matches_native_profile": True,
            "archive": {"filename": path.name, "sha256": digest, "size_bytes": path.stat().st_size, "entries": len(names)},
            "executable": {"filename": "bedrock_server", "sha256": executable_sha, "size_bytes": len(binary), "format": "ELF64 x86-64"},
            "debug_sections": sorted(n for n in section_names if n.startswith((".debug", ".zdebug"))),
            "dynsym_bytes": section_names.get(".dynsym", 0),
            "native_libraries": sorted(n for n in names if n.endswith(".so") or ".so." in n),
            "runtime_qualified": False}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    result = audit(args.archive)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(result, indent=2))
