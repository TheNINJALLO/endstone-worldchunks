from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from qualify_runtime import Server


class LifecycleLogTests(unittest.TestCase):
    def test_reported_startup_errors_fail_qualification(self):
        log = """[13:41:12 INFO]: [Worldchunks] Enabling worldchunks v0.5.1
[13:41:12 ERROR]: PluginEnableEvent must be triggered synchronously from server thread.
[13:41:12 INFO]: [WorldchunksBundle] Enabling worldchunks_bundle v0.5.1
[13:41:12 ERROR]: PluginEnableEvent must be triggered synchronously from server thread.
[13:41:13 INFO]: Server started.
"""
        with tempfile.TemporaryDirectory() as folder:
            server = Server(Path(folder))
            with patch.object(server, "text", return_value=log):
                with self.assertRaisesRegex(AssertionError, "PluginEnableEvent"):
                    server.assert_no_errors()

    def test_checks_later_errors_and_accepts_successful_startup(self):
        with tempfile.TemporaryDirectory() as folder:
            server = Server(Path(folder))
            clean = "[13:41:12 INFO]: [Worldchunks] Enabling worldchunks v0.5.2\n[13:41:13 INFO]: Server started.\n"
            with patch.object(server, "text", return_value=clean):
                server.assert_no_errors()
            with patch.object(server, "text", return_value=clean + "[13:42:00 ERROR]: Chunk policy failed\n"):
                with self.assertRaisesRegex(AssertionError, "Chunk policy failed"):
                    server.assert_no_errors()


if __name__ == "__main__":
    unittest.main()
