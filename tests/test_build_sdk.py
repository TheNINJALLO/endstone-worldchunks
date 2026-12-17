"""Regress the CRLF/ZIP-producer mismatch caught during two-platform publication."""
from contextlib import redirect_stdout
import importlib.util
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

spec = importlib.util.spec_from_file_location("build_wheel", Path(__file__).resolve().parents[1] / "scripts/build_wheel.py")
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)


class SdkWheelTests(unittest.TestCase):
    def test_portable_sdk_bytes_with_different_checkout_newlines_and_zip_hosts(self):
        wheels = []
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            for index, (newline, host) in enumerate(((b"\n", "linux"), (b"\r\n", "win32"))):
                source = root / str(index)
                package = source / "python/endstone_worldchunks"
                package.mkdir(parents=True)
                for name, body in (("api.py", b"def run():\n    return True\n"), ("__init__.py", b"from .api import run\n"), ("py.typed", b"")):
                    (package / name).write_bytes(body.replace(b"\n", newline))
                (source / "LICENSE").write_bytes(b"License\nCopyright\n".replace(b"\n", newline))
                with patch.object(builder, "ROOT", source), patch("zipfile.sys.platform", host), redirect_stdout(io.StringIO()):
                    wheel = builder.build_sdk(root / ("out" + str(index)))
                wheels.append(wheel.read_bytes())
                with zipfile.ZipFile(wheel) as archive:
                    self.assertTrue(all(item.create_system == 3 for item in archive.infolist()))
                    self.assertTrue(all(item.compress_type == zipfile.ZIP_STORED for item in archive.infolist()))
            self.assertEqual(wheels[0], wheels[1])


if __name__ == "__main__":
    unittest.main()
