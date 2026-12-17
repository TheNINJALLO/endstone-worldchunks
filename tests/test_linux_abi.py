import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location("linux_abi", Path(__file__).resolve().parents[1] / "scripts/check_linux_abi.py")
abi = importlib.util.module_from_spec(spec)
spec.loader.exec_module(abi)


class LinuxAbiTests(unittest.TestCase):
    def test_numeric_versions_and_older_symbols(self):
        self.assertEqual(abi.validate(["GLIBC_2.3", "GLIBC_2.9", "GLIBC_2.31", "GCC_3.0"], ["libc.so.6"], "2.31"), "2.31")

    def test_rejects_the_reported_release_failure(self):
        with self.assertRaisesRegex(ValueError, "GLIBC_2.38"):
            abi.validate(["GLIBC_2.2.5", "GLIBC_2.38"], ["libc.so.6"], "2.31")

    def test_rejects_merged_pthread_versions_and_private_abi(self):
        for requirement in ("GLIBC_2.34", "GLIBC_PRIVATE", "GLIBC_ABI_DT_RELR"):
            with self.subTest(requirement=requirement), self.assertRaises(ValueError):
                abi.validate([requirement], ["libc.so.6"], "2.31")

    def test_rejects_unbundled_compiler_libraries(self):
        for library in ("libc++.so.1", "libc++abi.so.1", "libstdc++.so.6", "libcrypto.so.3"):
            with self.subTest(library=library), self.assertRaisesRegex(ValueError, "runtime libraries"):
                abi.validate(["GLIBC_2.31"], ["libc.so.6", library], "2.31")

    def test_rejects_libstdcxx_requirements_even_without_needed_entry(self):
        with self.assertRaisesRegex(ValueError, "static libc"):
            abi.validate(["GLIBC_2.31", "GLIBCXX_3.4.30"], ["libc.so.6"], "2.31")


if __name__ == "__main__":
    unittest.main()
