import json
from pathlib import Path
import sys
import threading
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "python"))
from endstone_worldchunks import WorldChunks, WorldChunksError, block_to_chunk
from endstone_worldchunks.api import TicketInfo, ChunkInfo


class ApiTests(unittest.TestCase):
    def setUp(self):
        self.requests = []
        self.reply = {"public_api": 1}
        self.mode = "success"
        self.provider = SimpleNamespace(is_enabled=True)
        self.plugin = SimpleNamespace(name="test_plugin", server=SimpleNamespace(
            plugin_manager=SimpleNamespace(get_plugin=lambda _: self.provider),
            command_sender=object(), dispatch_command=self.dispatch))
        self.client = WorldChunks(self.plugin)
        wrapper = lambda sender, message, error: SimpleNamespace(message=message, error=error)
        patched = patch.dict(sys.modules, {"endstone.command": SimpleNamespace(CommandSenderWrapper=wrapper)})
        patched.start()
        self.addCleanup(patched.stop)

    def dispatch(self, sender, command):
        prefix, encoded = command.rsplit(" ", 1)
        self.assertEqual(prefix, "wc api")
        request = json.loads(bytes.fromhex(encoded))
        self.requests.append(request)
        response = {"api": 1, "ok": True, "request_id": request["request_id"], "result": self.reply}
        if self.mode == "native_error":
            response.update(ok=False, error={"code": "conflict", "message": "Manual unload rule"})
        if self.mode == "bad_version":
            response["api"] = True
        if self.mode == "wrong_id":
            response["request_id"] = "unrelated"
        if self.mode == "missing_result":
            response.pop("result")
        if self.mode == "command_error":
            sender.error("Native adapter unavailable")
        if self.mode != "silent":
            sender.message("WORLDCHUNKS_API " + ("{" if self.mode == "bad_json" else json.dumps(response)))
        if self.mode == "duplicate":
            sender.message("WORLDCHUNKS_API " + json.dumps(response))
        return self.mode != "not_dispatched"

    def assertCode(self, code, operation):
        with self.assertRaises(WorldChunksError) as raised:
            operation()
        self.assertEqual(raised.exception.code, code)

    def test_owner_and_protocol_cannot_be_overridden(self):
        self.assertEqual(self.client.request("status", owner="other", api=4), self.reply)
        self.assertEqual(self.requests[0]["owner"], "test_plugin")
        self.assertEqual(self.requests[0]["api"], 1)

    def test_structured_error_despite_successful_dispatch(self):
        self.mode = "native_error"
        self.assertCode("conflict", self.client.status)

    def test_missing_duplicate_unrelated_and_malformed_responses(self):
        for mode in ("silent", "duplicate", "wrong_id", "bad_version", "missing_result", "bad_json", "not_dispatched"):
            with self.subTest(mode=mode):
                self.mode = mode
                self.assertCode("protocol_error", self.client.status)

    def test_command_errors_and_disabled_provider(self):
        self.mode = "command_error"
        self.assertCode("native_error", self.client.status)
        self.provider.is_enabled = False
        self.assertCode("not_available", self.client.status)
        self.provider = None
        self.assertCode("not_available", self.client.status)

    def test_worker_thread_rejected_before_dispatch(self):
        errors = []
        def worker():
            try:
                self.client.status()
            except WorldChunksError as error:
                errors.append(error.code)
        thread = threading.Thread(target=worker)
        thread.start()
        thread.join()
        self.assertEqual(errors, ["wrong_thread"])
        self.assertFalse(self.requests)

    def test_coordinates_and_duration_reject_invalid_types(self):
        for value in (True, 0.5, 1875000, -(2**63)):
            self.assertCode("invalid_request", lambda: self.client.load_chunk("Overworld", value, 0))
        for value in (False, 0, 1.5, 72001):
            self.assertCode("invalid_request", lambda: self.client.load_chunk("Overworld", 0, 0, ticks=value))
        self.assertFalse(self.requests)

    def test_floor_block_coordinates(self):
        self.assertEqual([block_to_chunk(x) for x in (-16.01, -16, -0.01, 0, 15.99, 16)], [-2, -1, -1, 0, 0, 1])
        for value in (True, "0", float("inf"), float("nan"), 10**500):
            self.assertCode("invalid_request", lambda: block_to_chunk(value))

    def test_ticket_context_manager_and_idempotent_close(self):
        self.reply = {"owner": self.plugin.name, "id": "job", "dimension": "Overworld", "x": -1, "z": 0,
                      "remaining_ticks": 20, "resident": True, "ready": False}
        with self.client.load_chunk("minecraft:overworld", -1, 0, ticket_id="job", ticks=20) as ticket:
            self.assertTrue(ticket.info.resident)
            self.assertFalse(ticket.ready)
            self.assertEqual(self.requests[0]["dimension"], "Overworld")
            self.reply = {"released": True}
        self.assertTrue(ticket.closed)
        self.assertFalse(ticket.close())
        self.assertCode("not_found", lambda: ticket.info)
        self.assertEqual(self.requests[-1]["op"], "ticket.release")

    def test_cleanup_failure_preserves_body_exception(self):
        self.reply = {"owner": self.plugin.name, "id": "job", "dimension": "Overworld", "x": 0, "z": 0,
                      "remaining_ticks": 20, "resident": True, "ready": True}
        with self.assertRaisesRegex(ValueError, "job failed"):
            with self.client.load_chunk("Overworld", 0, 0, ticket_id="job"):
                self.mode = "command_error"
                raise ValueError("job failed")

    def test_protection_renew_and_release(self):
        self.reply = {"released": True}
        with self.client.protect("nether", -2, -2, 2, 2, protection_id="paste", ticks=20) as protection:
            protection.renew(40)
            self.assertEqual(self.requests[-1]["ticks"], 40)
            self.assertEqual(self.requests[-1]["dimension"], "Nether")
        self.assertEqual(self.requests[-1]["op"], "protection.release")
        self.assertFalse(protection.close())

    def test_oversized_or_non_json_requests_rejected(self):
        self.assertCode("invalid_request", lambda: self.client.request("status", extra="x" * 8192))
        self.assertCode("invalid_request", lambda: self.client.request("status", extra=float("nan")))
        self.assertFalse(self.requests)

    def test_malformed_typed_payloads(self):
        self.assertCode("protocol_error", lambda: TicketInfo.parse({"resident": True}))
        self.assertCode("protocol_error", lambda: ChunkInfo.parse({"resident": "true"}))
        for result in (None, {}, {"released": 1}):
            self.reply = result
            self.assertCode("protocol_error", lambda: self.client.release_ticket("job"))
            self.assertCode("protocol_error", lambda: self.client.release_protection("job"))
        self.reply = {"items": []}
        self.assertCode("protocol_error", self.client.tickets)

    def test_prefetch_inspection_is_additive_and_typed(self):
        payload = {"dimension": "Overworld", "x": 0, "z": 0, "resident": True, "ready": True,
                   "state": 11, "api_tickets": 0, "denied": False, "optimizer_denied": False,
                   "retained_by_ticking": False, "protected": False}
        self.assertFalse(ChunkInfo.parse(payload).retained_by_prefetch)
        payload["retained_by_prefetch"] = True
        self.assertTrue(ChunkInfo.parse(payload).retained_by_prefetch)
        payload["retained_by_prefetch"] = "true"
        self.assertCode("protocol_error", lambda: ChunkInfo.parse(payload))


if __name__ == "__main__":
    unittest.main()
