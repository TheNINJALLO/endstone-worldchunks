"""Build a conformance plugin for disposable qualification servers only."""
from pathlib import Path
import json
import threading


class Probe:
    def __init__(self, plugin):
        from endstone_worldchunks import WorldChunks
        self.plugin = plugin
        self.client = WorldChunks(plugin)
        self.count = 0
        self.age = 0
        self.stage = "loading"
        self.task = None

    def check(self, condition, message):
        assert condition, message
        self.count += 1

    def rejects(self, code, action):
        from endstone_worldchunks import WorldChunksError
        try:
            action()
        except WorldChunksError as error:
            self.check(error.code == code, f"Expected {code}, got {error.code}: {error}")
        else:
            raise AssertionError("Expected " + code)

    def start(self):
        from endstone_worldchunks import WorldChunksError, block_to_chunk
        c = self.client
        self.config = c.retention()["config"]
        self.check(c.retention()["native"]["movement_policy"] == 1, "bounded movement recovery available")
        self.check(c.capabilities()["prefetch_policy"] == 1, "predictive flight prefetch available")
        self.check(c.configure_retention(prefetch_enabled=False)["config"]["prefetch_enabled"] is False, "Python API controls preloading")
        self.rejects("invalid_request", lambda: c.configure_retention(prefetch_max_distance=9))
        c.configure_retention(prefetch_enabled=self.config["prefetch_enabled"])
        self.check(c.retention()["native"]["paused_for_players"] is False, "recovery does not globally suspend cleanup")
        c.release_all()
        self.check(c.capabilities()["network_protocol"] == 2259, "matching API/protocol")
        self.check(block_to_chunk(-0.01) == -1 and block_to_chunk(-16.01) == -2, "negative block coordinates")
        self.check(not c.release_ticket("peer"), "cannot release C++ owner's ticket")
        self.check(not c.release_protection("peer"), "cannot release C++ owner's protection")
        self.peer = c.load_chunk("Overworld", 0, 0, ticket_id="peer")
        self.peer_protection = c.protect("Overworld", 0, 0, 0, 0, protection_id="peer")
        self.check(c.inspect("Overworld", 0, 0).api_tickets == 2, "same ID isolated by plugin owner")
        self.check(len(c.tickets()) == 1 and len(c.protections()) == 1, "lists are owner scoped")
        self.peer.renew(1200)
        self.check(len(c.tickets()) == 1, "renew does not duplicate ownership")
        self.rejects("conflict", lambda: c.load_chunk("Overworld", 1, 0, ticket_id="peer"))
        with c.load_chunk("Overworld", 0, 0, ticket_id="context") as ticket:
            self.check(ticket.ready, "loaded context ticket is ready")
        self.rejects("not_found", lambda: c.ticket_info("context"))
        self.check(c.inspect("Overworld", 0, 0).api_tickets == 2, "context release preserves both other owners")
        self.rejects("invalid_request", lambda: c.request("ticket.acquire", id="bad", dimension="Overworld", x=True, z=0))
        self.rejects("invalid_request", lambda: c.request("ticket.acquire", id="bad", dimension="Overworld", x=2**40, z=0))
        self.rejects("invalid_request", lambda: c.request("ticket.acquire", id="bad", dimension="Missing", x=0, z=0))
        errors = []
        def worker():
            try:
                c.status()
            except WorldChunksError as error:
                errors.append(error.code)
        thread = threading.Thread(target=worker)
        thread.start()
        thread.join()
        self.check(errors == ["wrong_thread"], "worker rejected before command dispatch")
        one = c.configure_retention(keep_radius=1)
        self.check(one["native"]["player_keep_chunk_limit"] == 1, "1 means occupied chunk")
        two = c.configure_retention(keep_radius=2, simulation_radius=2)
        self.check(two["native"]["player_keep_chunk_limit"] == 9, "2 means 3x3")
        self.rejects("invalid_request", lambda: c.configure_retention(keep_radius=1, simulation_radius=2))
        self.check(c.retention()["config"]["keep_radius"] == 2, "invalid patch leaves config intact")
        self.check(not c.inspect("Overworld", 128, 128).resident, "test protection starts unloaded")
        with c.protect("Overworld", 128, 128, 128, 128, protection_id="no_load"):
            info = c.inspect("Overworld", 128, 128)
            self.check(info.protected and not info.resident, "protection alone does not load a chunk")
        self.check(not c.inspect("Overworld", 128, 128).protected, "protection context releases")
        c.load_chunk("Overworld", 0, 0, ticket_id="expiry", ticks=3)
        self.distant = c.load_chunk("Overworld", 80, 0, ticket_id="distant", ticks=1800)
        self.check(self.distant.info.resident, "distant native loading request accepted")
        self.task = self.plugin.server.scheduler.run_task(self.plugin, self.step, delay=1)

    def step(self):
        try:
            self.age += 1
            assert self.age < 1200, "API asynchronous generation/cleanup timed out"
            c = self.client
            if self.stage == "loading" and self.distant.ready and self.age > 3:
                self.rejects("not_found", lambda: c.ticket_info("expiry"))
                self.check(self.distant.info.ready, "distant native generation reaches state 11")
                c.configure_retention(enabled=True, compatibility_mode=False)
                self.before = c.retention()["native"]["cleanup_runs"]
                c.cleanup()
                self.stage = "holding"
            elif self.stage == "holding":
                native = c.retention()["native"]
                if native["cleanup_runs"] > self.before and native["pending_chunks"] == 0:
                    self.check(c.inspect("Overworld", 80, 0).ready, "owned native chunk survives cleanup")
                    self.distant.close()
                    self.before = native["cleanup_runs"]
                    c.cleanup()
                    self.stage = "released"
            elif self.stage == "released":
                native = c.retention()["native"]
                if native["cleanup_runs"] > self.before and not c.inspect("Overworld", 80, 0).resident:
                    self.check(True, "released distant chunk can unload")
                    self.check(c.inspect("Overworld", 0, 0).api_tickets == 2, "unrelated cleanup preserves both owners")
                    c.configure_retention(**{k: self.config[k] for k in (
                        "enabled", "compatibility_mode", "keep_radius", "simulation_radius",
                        "retain_ticking_areas", "retain_ticking_mobs")})
                    import endstone_worldchunks
                    self.plugin.logger.info("WC_PY_API " + json.dumps({
                        "passed": self.count, "owner": c.owner, "sdk_file": endstone_worldchunks.__file__,
                        "generation_ticks": self.age}))
                    return
            self.task = self.plugin.server.scheduler.run_task(self.plugin, self.step, delay=1)
        except Exception as error:
            self.plugin.logger.error("WC_PY_API_FAIL " + repr(error))
            raise


def build(destination):
    import zipfile
    with zipfile.ZipFile(destination, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("wc_python_api_probe/__init__.py", '''from endstone.plugin import Plugin
from .probe import Probe
class PythonApiProbe(Plugin):
    api_version = "0.11"
    depend = ["worldchunks", "worldchunks_optimizer"]
    commands = {"wcpyapi": {"description": "Run Python API conformance", "usages": ["/wcpyapi [args: message]"]}}
    def on_command(self, sender, command, args):
        if args and args[0] == "disable":
            self.server.plugin_manager.disable_plugin(self)
            sender.send_message('WC_PY_API {"disabled":true}')
        else:
            try:
                self.probe = Probe(self)
                self.probe.start()
            except Exception as error:
                self.logger.error("WC_PY_API_FAIL " + repr(error))
                raise
        return True
''')
        archive.write(__file__, "wc_python_api_probe/probe.py")
        info = "endstone_wc_python_api_probe-0.0.1.dist-info/"
        archive.writestr(info + "METADATA", "Metadata-Version: 2.1\nName: endstone-wc-python-api-probe\nVersion: 0.0.1\n")
        archive.writestr(info + "WHEEL", "Wheel-Version: 1.0\nRoot-Is-Purelib: true\nTag: py3-none-any\n")
        archive.writestr(info + "entry_points.txt", "[endstone]\nwc_python_api_probe = wc_python_api_probe:PythonApiProbe\n")
        archive.writestr(info + "RECORD", "")
