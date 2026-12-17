"""Build a platform wheel containing both prebuilt native plugins."""

from pathlib import Path
import argparse
import base64
import csv
import hashlib
import io
import zipfile

ROOT = Path(__file__).resolve().parents[1]
VERSION = "0.5.0"


def build(platform, build_dir=None, output_dir=None):
    windows = platform == "win_amd64"
    extension = ".dll" if windows else ".so"
    build_dir = Path(build_dir) if build_dir else ROOT / ("build-windows" if windows else "build")
    package = "endstone_worldchunks_bundle"
    info = f"{package}-{VERSION}.dist-info"
    tag = f"py3-none-{platform}"
    files = {
        f"{package}/__init__.py": (
            ROOT / "python" / package / "__init__.py"
        ).read_bytes(),
        f"{info}/METADATA": (
            "Metadata-Version: 2.1\n"
            "Name: endstone-worldchunks-bundle\n"
            f"Version: {VERSION}\n"
            "Summary: Native chunk control and automatic cleanup for Endstone\n"
            "License: MIT\n"
            "Requires-Python: >=3.14,<3.15\n"
            "Requires-Dist: endstone==0.11.18\n"
            "Project-URL: Source, https://github.com/TheNINJALLO/endstone-worldchunks\n\n"
        ).encode(),
        f"{info}/WHEEL": (
            "Wheel-Version: 1.0\nGenerator: worldchunks-build\n"
            f"Root-Is-Purelib: false\nTag: {tag}\n"
        ).encode(),
        f"{info}/entry_points.txt": (
            "[endstone]\nworldchunks_bundle = endstone_worldchunks_bundle:WorldChunksBundle\n"
        ).encode(),
    }
    for name in ("worldchunks", "worldchunks_optimizer"):
        binary = f"endstone_{name}{extension}"
        files[f"{package}/native/{binary}"] = (build_dir / binary).read_bytes()
    for path in (ROOT / "python/endstone_worldchunks").iterdir():
        if path.suffix == ".py" or path.name == "py.typed":
            files[f"endstone_worldchunks/{path.name}"] = path.read_bytes()
    for path in [
        ROOT / "LICENSE",
        ROOT / "THIRD_PARTY_NOTICES.md",
        *(ROOT / "licenses").rglob("*"),
    ]:
        if path.is_file():
            files[f"{info}/licenses/{path.relative_to(ROOT).as_posix()}"] = (
                path.read_bytes()
            )
    destination = (Path(output_dir) if output_dir else ROOT / "dist") / f"{package}-{VERSION}-{tag}.whl"
    return write_wheel(files, info, destination)


def build_sdk(output_dir=None):
    package = "endstone_worldchunks_api"
    info = f"{package}-{VERSION}.dist-info"
    files = {f"endstone_worldchunks/{path.name}": path.read_text(encoding="utf-8").encode("utf-8")
             for path in (ROOT / "python/endstone_worldchunks").iterdir()
             if path.suffix == ".py" or path.name == "py.typed"}
    files[f"{info}/METADATA"] = (
        "Metadata-Version: 2.1\nName: endstone-worldchunks-api\n"
        f"Version: {VERSION}\nSummary: Python developer API for native WorldChunks\n"
        "License: MIT\nRequires-Python: >=3.14,<3.15\nRequires-Dist: endstone==0.11.18\n\n"
    ).encode()
    files[f"{info}/WHEEL"] = b"Wheel-Version: 1.0\nRoot-Is-Purelib: true\nTag: py3-none-any\n"
    files[f"{info}/licenses/LICENSE"] = (ROOT / "LICENSE").read_text(encoding="utf-8").encode("utf-8")
    destination = (Path(output_dir) if output_dir else ROOT / "dist") / f"{package}-{VERSION}-py3-none-any.whl"
    # This small, pure wheel must be byte-identical on both OSes, independently
    # of their zlib versions. Native bundle wheels still compress their binaries.
    return write_wheel(files, info, destination, compression=zipfile.ZIP_STORED)


def write_wheel(files, info, destination, compression=zipfile.ZIP_DEFLATED):
    records = io.StringIO(newline="")
    writer = csv.writer(records)
    for name, data in sorted(files.items()):
        digest = (
            base64.urlsafe_b64encode(hashlib.sha256(data).digest())
            .rstrip(b"=")
            .decode()
        )
        writer.writerow([name, f"sha256={digest}", len(data)])
    writer.writerow([f"{info}/RECORD", "", ""])
    files[f"{info}/RECORD"] = records.getvalue().encode()
    destination.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(destination, "w", compression) as archive:
        for name, data in sorted(files.items()):
            entry = zipfile.ZipInfo(name, (2026, 9, 19, 0, 0, 0))
            entry.compress_type = compression
            entry.create_system = 3
            entry.external_attr = 0o644 << 16
            archive.writestr(entry, data)
    print(destination)
    return destination


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=["linux_x86_64", "win_amd64", "sdk"])
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--output-dir", type=Path)
    args = parser.parse_args()
    if args.platform == "sdk":
        build_sdk(args.output_dir)
    else:
        build(args.platform, args.build_dir, args.output_dir)
