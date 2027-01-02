"""Regression tests for release packaging, runnable without a native build."""

import hashlib
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from release import ROOT, Target, assemble, release_notes
from verification import (
    _check_architecture,
    _check_linux_static,
    _check_windows_imports,
)


class ReleaseTests(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)

    def test_release_notes_preserve_subheadings_and_match_literal_tag(self) -> None:
        path = self.root / "RELEASE.md"
        entry = "## QzipChunk v1.0.0+rc (2026-01-02)\n### Fixes\nDetails\n"
        text = "## Supported platforms\nTable\n" + entry
        path.write_text(text, encoding="utf-8")
        self.assertEqual(
            release_notes(path, "v1.0.0+rc"),
            "### Fixes\nDetails\n\n### Supported platforms\n\nTable",
        )
        path.write_text(text + entry, encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "exactly one"):
            release_notes(path, "v1.0.0+rc")

    def test_assemble_requires_the_complete_verified_matrix(self) -> None:
        records = {}
        for system in ("windows", "macos", "linux"):
            extension = "zip" if system == "windows" else "tar.gz"
            for arch in ("arm64", "amd64"):
                name = f"QzipChunk-{system}-{arch}.{extension}"
                data = name.encode("ascii")
                record = f"{hashlib.sha256(data).hexdigest()}  {name}\n"
                (self.root / name).write_bytes(data)
                (self.root / f"{name}.sha256").write_bytes(record.encode("ascii"))
                records[name] = record

        manifest = self.root / "SHA256SUMS"
        archive = self.root / "QzipChunk-linux-amd64.tar.gz"
        archive.write_bytes(b"corrupted")
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            assemble(self.root)
        self.assertFalse(manifest.exists())

        extra = archive.rename(self.root / "unknown.zip")
        with self.assertRaisesRegex(ValueError, "Missing: .*unexpected: .*unknown.zip"):
            assemble(self.root)
        self.assertFalse(manifest.exists())

        extra.rename(archive)
        archive.write_bytes(archive.name.encode("ascii"))
        expected = "".join(records[name] for name in sorted(records))
        self.assertEqual(assemble(self.root), expected)
        self.assertEqual(manifest.read_bytes(), expected.encode("ascii"))


class BinaryTests(unittest.TestCase):
    def test_sdk_headers_for_each_target(self) -> None:
        # Use the versioned files because Windows checkouts may lack symlinks.
        patterns = {
            "linux": "libqzip.so.*.*.*",
            "macos": "libqzip.*.*.*.dylib",
            "windows": "libqzip-3.dll",
        }
        for system, pattern in patterns.items():
            for arch, other in (("amd64", "arm64"), ("arm64", "amd64")):
                with self.subTest(system=system, arch=arch):
                    directory = ROOT / "qziplib/lib" / system / arch
                    (binary,) = directory.glob(pattern)
                    _check_architecture(binary, Target(system, arch))
                    with self.assertRaisesRegex(ValueError, f"expected {other}"):
                        _check_architecture(binary, Target(system, other))

    def test_reject_runtime_dependencies(self) -> None:
        for output in (
            "  INTERP 0x000000",
            "  0x1 (NEEDED) Shared library: [libc.so.6]",
        ):
            with (
                self.subTest(output=output),
                patch("subprocess.check_output", return_value=output),
                self.assertRaisesRegex(ValueError, "not fully static"),
            ):
                _check_linux_static(Path("qchunk"))

        for dll in ("LibQzip.DLL", "LibQzip-2.DLL", "LibQzip-3.DLL"):
            with (
                self.subTest(dll=dll),
                patch("subprocess.check_output", return_value=f"  Name: {dll}"),
                self.assertRaisesRegex(ValueError, "Unexpected imports"),
            ):
                _check_windows_imports(Path("qchunk.exe"))


if __name__ == "__main__":
    unittest.main()
