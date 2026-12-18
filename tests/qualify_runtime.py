"""Qualify native and bundled plugins in a new disposable, headless server."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
import platform as runtime_platform
from pathlib import Path
import shutil
import subprocess
import sys
import time
import urllib.request
import zipfile
from retention_checks import install_fixture, run_retention_checks
from sdk_probe import build as build_sdk_probe

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == "nt"
PLATFORM = "windows" if WINDOWS else "linux"
ARCHIVE_SHA256 = {
    "linux": "dfc2a3ff333d486442b774afac16ea1ef45bdb6f52bdd894add89573fbba2bb6",
    "windows": "eb4e3845b3d4bb31b4bbb520fa0c102e4106e2f94df3dd9b17dc57273d2d29ed",
}


class Server:
    def __init__(self, path: Path):
        self.path = path
        self.log = path / "server.log"
        self.process = None
        self.output = None
        self.sdk_path = None

    def text(self):
        return self.log.read_text(encoding="utf-8", errors="replace") if self.log.exists() else ""

    def assert_no_errors(self):
        errors = [line for line in self.text().splitlines() if " ERROR]" in line]
        if errors:
            raise AssertionError("Server lifecycle logged errors:\n" + "\n".join(errors))

    def start(self):
        self.output = self.log.open("w", encoding="utf-8")
        options = {"creationflags": subprocess.CREATE_NO_WINDOW} if WINDOWS else {}
        environment = os.environ.copy()
        if self.sdk_path:
            environment["PYTHONPATH"] = str(self.sdk_path) + os.pathsep + environment.get("PYTHONPATH", "")
        self.process = subprocess.Popen(
            [sys.executable, "-m", "endstone", "--server-folder", str(self.path), "--yes"],
            cwd=self.path, stdin=subprocess.PIPE, stdout=self.output, stderr=subprocess.STDOUT,
            text=True, encoding="utf-8", env=environment, **options,
        )
        self.wait(lambda: "Server started." in self.text(), timeout=180)
        assert "chunk hooks installed" in self.text(), self.text()[-5000:]
        self.assert_no_errors()
        self.command("wc status --json")

    def wait(self, predicate, timeout=40):
        deadline = time.monotonic() + timeout
        while not predicate():
            if self.process.poll() is not None:
                raise RuntimeError(f"Server exited with {self.process.returncode}:\n{self.text()[-5000:]}")
            if time.monotonic() > deadline:
                raise TimeoutError(self.text()[-5000:])
            time.sleep(0.2)

    def command(self, command, marker="WORLDCHUNKS ", timeout=30):
        offset = len(self.text())
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()
        result = []
        def complete():
            for line in self.text()[offset:].splitlines():
                if marker in line:
                    result.append(line.split(marker, 1)[1])
                    return True
                if "WorldChunks:" in line or " ERROR]:" in line:
                    raise AssertionError(f"{command}: {line}")
            return False
        self.wait(complete, timeout=timeout)
        return json.loads(result[0]) if marker in ("WORLDCHUNKS ", "WORLDCHUNKS_OPTIMIZER ", "WORLDCHUNKS_API ", "WC_CPP_API ", "WC_PY_API ") else result[0]

    def api(self, operation, **fields):
        request = {**fields, "api": 1, "op": operation, "owner": "console"}
        return self.command("wc api " + json.dumps(request, separators=(",", ":")).encode().hex(), "WORLDCHUNKS_API ")

    def stop(self):
        if self.process and self.process.poll() is None:
            self.process.stdin.write("stop\n")
            self.process.stdin.flush()
            self.process.wait(timeout=45)
        if self.output:
            self.output.close()
        assert self.process.returncode == 0, self.text()[-5000:]
        assert "Native adapter unavailable" not in self.text()
        self.assert_no_errors()


def run_sdk_checks(server, check, phase):
    server.command("tickingarea add circle 8 0 8 2 sdk_origin true", "Added ticking area")
    server.command("wc load Overworld 0 0 --json")
    server.wait(lambda: server.command("wc inspect Overworld 0 0 --json")["ready"])
    cpp = server.command("wccppapi", "WC_CPP_API ")
    check(phase + " C++ SDK conformance", cpp.get("passed", 0) >= 21, cpp)
    python = server.command("wcpyapi", "WC_PY_API ", timeout=90)
    check(phase + " Python SDK conformance", python.get("passed", 0) >= 33, python)
    if phase == "bundle":
        assert not Path(python["sdk_file"]).resolve().is_relative_to(ROOT / "python"), "Bundle must provide its own SDK"
    server.command("wccppapi disable", "WC_CPP_API ")
    state = server.command("wc status --json")
    assert state["api_tickets"] == state["api_protections"] == 1, state
    assert server.command("wc inspect Overworld 0 0 --json")["api_tickets"] == 1
    server.command("wcpyapi disable", "WC_PY_API ")
    state = server.command("wc status --json")
    check(phase + " plugin-disable cleanup preserves manual pin",
          state["api_tickets"] == state["api_protections"] == 0 and state["pins"] == 1 and
          server.command("wc inspect Overworld 0 0 --json")["ready"])
    assert server.api("ticket.acquire", id="operator", dimension="Overworld", x=0, z=0)["ok"]
    server.command("wc release Overworld 0 0 --json")
    assert server.command("wc inspect Overworld 0 0 --json")["api_tickets"] == 1
    assert server.command("wc inspect Overworld 0 0 --json")["ready"]
    server.command("wc reset --json")
    assert server.api("ticket.get", id="operator")["ok"], "Manual reset must preserve API ownership"
    server.command("wc unload Overworld 0 0 --json")
    assert server.api("ticket.get", id="operator")["error"]["code"] == "not_found"
    assert server.api("ticket.acquire", id="blocked", dimension="Overworld", x=1, z=0)["error"]["code"] == "conflict"
    assert server.api("protection.acquire", id="blocked", dimension="Overworld", x1=0, z1=0, x2=0, z2=0)["error"]["code"] == "conflict"
    server.command("wc allow Overworld 0 0 --json")
    server.command("wc radius 2 --json")
    check(phase + " API ownership respects manual commands and denies", server.command("wc status --json")["api_tickets"] == 0)
    server.command("tickingarea remove sdk_origin", "Removed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--wheel", type=Path, required=True)
    parser.add_argument("--sdk-wheel", type=Path, required=True)
    parser.add_argument("--server", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    server_path = args.server.resolve()
    if server_path.exists() and any(server_path.iterdir()):
        raise ValueError("Qualification requires a new, empty disposable server directory")
    server_path.mkdir(parents=True, exist_ok=True)
    archive = server_path / "bds.zip"
    suffix = "win" if WINDOWS else "linux"
    request = urllib.request.Request(
        f"https://www.minecraft.net/bedrockdedicatedserver/bin-{suffix}/bedrock-server-1.26.71.1.zip",
        headers={"User-Agent": "Mozilla/5.0 Endstone-WorldChunks-Qualification"},
    )
    with urllib.request.urlopen(request, timeout=60) as response, archive.open("wb") as output:
        shutil.copyfileobj(response, output)
    assert hashlib.sha256(archive.read_bytes()).hexdigest() == ARCHIVE_SHA256[PLATFORM]
    with zipfile.ZipFile(archive) as source:
        source.extractall(server_path)
    executable = server_path / ("bedrock_server.exe" if WINDOWS else "bedrock_server")
    executable.chmod(0o755)
    endstone_spec = importlib.util.find_spec("endstone")
    runtime = Path(endstone_spec.origin).parent / ("endstone_runtime.dll" if WINDOWS else "libendstone_runtime.so")
    subprocess.run([sys.executable, str(ROOT / "scripts/verify_native_binary.py"),
                    "--profile", str(ROOT / f"compatibility/native-binary-profile-0.11.18-{PLATFORM}-x64.json"),
                    "--bds", str(executable), "--endstone-runtime", str(runtime)], check=True)
    (server_path / "version.txt").write_text("26.71", encoding="utf-8")
    properties_path = server_path / "server.properties"
    properties = dict(line.split("=", 1) for line in properties_path.read_text().splitlines() if "=" in line and not line.startswith("#"))
    properties.update({"server-name": "WorldChunks disposable qualification", "enable-script": "true",
                       "online-mode": "false", "allow-list": "false", "allow-cheats": "true", "enable-lan-visibility": "false",
                       "level-name": "worldchunks-qualification", "level-seed": "42", "level-type": "FLAT",
                       "view-distance": "8", "tick-distance": "4", "max-players": "1",
                       "transport": "nethernet", "server-port": "19162", "server-portv6": "19163",
                       "server-udp-ports": "127.0.0.1:19164:19164"})
    properties_path.write_text("".join(f"{key}={value}\n" for key, value in properties.items()), encoding="utf-8")
    install_fixture(server_path, properties["level-name"])
    plugins = server_path / "plugins"
    plugins.mkdir(exist_ok=True)
    extension = ".dll" if WINDOWS else ".so"
    binaries = [args.build_dir.resolve() / f"endstone_{name}{extension}" for name in ("worldchunks", "worldchunks_optimizer")]
    for path in binaries:
        shutil.copyfile(path, plugins / path.name)
    probe = args.build_dir.resolve() / f"endstone_wc_cpp_api_probe{extension}"
    shutil.copyfile(probe, plugins / probe.name)
    build_sdk_probe(plugins / "endstone_wc_python_api_probe-0.0.1-py3-none-any.whl")
    checks = []
    def check(name, condition, details=None):
        assert condition, name
        checks.append({"test": name, "passed": True})
        if details is not None:
            checks[-1]["details"] = details
        print("PASS", name, flush=True)
    server = Server(server_path)
    server.sdk_path = args.sdk_wheel.resolve()
    try:
        server.start()
        check("exact native hooks installed", True)
        check("raw startup has no lifecycle errors", True)
        check("headless fixture has no players", server.command("wc players --json") == [])
        def opt(arguments):
            return server.command("wco " + arguments + " --json", "WORLDCHUNKS_OPTIMIZER ")
        def inspect(x):
            return server.command(f"wc inspect Overworld {x} 0 --json")
        opt("off")
        opt("set compatibility_mode false")
        opt("set cleanup_interval_seconds 0")
        opt("set tps_threshold 0")
        server.command("wc reset --json")
        server.command("tickingarea add circle 8 0 8 2 api_qualification true", "Added ticking area")
        server.wait(lambda: inspect(0).get("state") == 11 and inspect(2).get("state") == 11)
        server.command("setblock 40 20 8 emerald_block", "Block placed")
        server.command("wc load Overworld 0 0 --json")
        opt("on")
        run_retention_checks(server, opt, inspect, check)
        opt("run")
        server.wait(lambda: not inspect(2)["resident"])
        check("cleanup evicts unprotected ticking-area chunk", not inspect(2)["resident"])
        check("cleanup preserves manual pin", inspect(0).get("state") == 11)
        opt("off")
        server.wait(lambda: inspect(2).get("state") == 11)
        check("disabling cleanup restores vanilla residency", True)
        server.command("execute if block 40 20 8 emerald_block run say SAVED_BLOCK_VERIFIED", "SAVED_BLOCK_VERIFIED")
        check("saved block survives native eviction and reload", True)
        server.command("wc release Overworld 0 0 --json")
        server.command("tickingarea remove api_qualification", "Removed")
        server.command("wc radius 2 --json")
        opt("set retain_ticking_areas true")
        opt("set compatibility_mode true")
        run_sdk_checks(server, check, "raw")
        saved = server.api("retention.configure", settings={"keep_radius": 3, "simulation_radius": 1})
        assert saved["ok"] and saved["result"]["config"]["keep_radius"] == 3
        server.stop()
        check("native plugins shut down cleanly", True)
        shutil.copyfile(server.log, server_path / "native-server.log")
        for path in binaries:
            (plugins / path.name).unlink()
        shutil.copyfile(args.wheel.resolve(), plugins / args.wheel.name)
        server.sdk_path = None
        server.start()
        check("matching bundle wheel loads both plugins", True)
        check("bundle startup has no lifecycle errors", True)
        check("chunk policy survives restart", server.command("wc status --json")["simulation_radius_cap"] == 2)
        config = opt("status")["config"]
        check("public API retention configuration survives restart", config["keep_radius"] == 3 and config["simulation_radius"] == 1)
        server.command("tickingarea add circle 8 0 8 2 api_restart true", "Added ticking area")
        server.command("wc load Overworld 2 0 --json")
        server.wait(lambda: inspect(2).get("state") == 11)
        server.command("execute if block 40 20 8 emerald_block run say RESTART_BLOCK_VERIFIED", "RESTART_BLOCK_VERIFIED")
        check("saved block survives full server restart", True)
        server.command("wc release Overworld 2 0 --json")
        server.command("tickingarea remove api_restart", "Removed")
        run_sdk_checks(server, check, "bundle")
        server.stop()
        check("bundle plugins shut down cleanly", True)
    finally:
        if server.process and server.process.poll() is None:
            try:
                server.stop()
            except Exception:
                server.process.kill()
                server.process.wait(timeout=10)
    result = {"platform": PLATFORM, "endstone": "0.11.18", "bds": "1.26.71.1", "enable_script": True,
              "version": "0.5.4", "retention_policy": 2, "public_api": 1,
              "passed": True, "connected_client_tested": False, "checks": checks,
              "lifecycle_log_checked": True,
              "movement_policy": 1,
              "prefetch_policy": 1,
              "runtime": {"system": runtime_platform.system(),
                          "libc": dict(zip(("name", "version"), runtime_platform.libc_ver()))},
              "artifacts": {path.name: hashlib.sha256(path.read_bytes()).hexdigest() for path in [*binaries, args.wheel, args.sdk_wheel]}}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
