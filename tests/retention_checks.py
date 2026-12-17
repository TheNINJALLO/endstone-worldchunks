"""Native retention checks shared by disposable-server qualification.

The fixture pack is installed before first startup. Never install/run this fixture
against a production world. No player or client connection is required here.
"""
from pathlib import Path
import json
import shutil


def install_fixture(server_path: Path, world_name: str):
    source = Path(__file__).parent / "fixtures/retention_pack"
    target = server_path / "behavior_packs/worldchunks_retention_qualification"
    shutil.copytree(source, target)
    world = server_path / "worlds" / world_name
    world.mkdir(parents=True, exist_ok=True)
    manifest = json.loads((source / "manifest.json").read_text(encoding="utf-8"))
    (world / "world_behavior_packs.json").write_text(json.dumps([{
        "pack_id": manifest["header"]["uuid"], "version": manifest["header"]["version"],
    }]), encoding="utf-8")


def run_retention_checks(server, opt, inspect, check):
    """Origin ticking area and origin pin must already exist, with cleanup on."""
    before = opt("status")["native"]["cleanup_runs"]
    opt("run")
    server.wait(lambda: opt("status")["native"]["cleanup_runs"] > before)
    server.wait(lambda: opt("status")["native"]["pending_chunks"] == 0)
    tick = inspect(2)["last_tick"]
    server.wait(lambda: inspect(2).get("last_tick", tick) > tick)
    check("active ticking area survives cleanup and keeps ticking", inspect(2).get("state") == 11)

    bootstraps = set()
    def add_bootstrap(name, block_x):
        server.command(f"tickingarea add circle {block_x} 0 8 2 {name} true", "Added ticking area")
        bootstraps.add(name)
        server.wait(lambda: inspect(block_x // 16).get("state") == 11)
    def remove_bootstrap(name):
        server.command("tickingarea remove " + name, "Removed")
        bootstraps.remove(name)
    try:
        add_bootstrap("wc_retention_mob_start", 328)
        server.command("summon worldchunks_test:keeper 328 20 8", "successfully summoned")
        server.wait(lambda: opt("status")["native"]["retained_ticking_mob_regions"] > 0)
        remove_bootstrap("wc_retention_mob_start")
        opt("run")
        server.wait(lambda: inspect(20).get("retained_by_ticking", False))
        check("ticking mob retained without player pin or lease", inspect(20).get("state") == 11)

        opt("set retain_ticking_areas false")
        opt("run")
        server.wait(lambda: not inspect(2)["resident"])
        check("ticking mobs survive with standalone area retention disabled", inspect(20).get("state") == 11)

        add_bootstrap("wc_retention_mob_destination", 648)
        server.command("tp @e[type=worldchunks_test:keeper] 648 20 8", "Teleported")
        server.wait(lambda: inspect(40).get("retained_by_ticking", False) and
                    not inspect(20).get("retained_by_ticking", False))
        remove_bootstrap("wc_retention_mob_destination")
        opt("run")
        server.wait(lambda: not inspect(20)["resident"])
        check("moving ticking mob releases old footprint", inspect(40).get("state") == 11)

        server.command("event entity @e[type=worldchunks_test:keeper] worldchunks_test:stop", "worldchunks_test:stop")
        server.wait(lambda: not inspect(40).get("retained_by_ticking", False))
        opt("run")
        server.wait(lambda: not inspect(40)["resident"])
        check("removing ticking ability releases the mob footprint", True)
    finally:
        for name in list(bootstraps):
            remove_bootstrap(name)
