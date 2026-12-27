#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic local tests: no downloads, Qt installation or external license text."""
import hashlib
import io
from pathlib import Path
import runpy
import tarfile
import tempfile
import unittest

PACKAGER = runpy.run_path(str(Path(__file__).resolve().parent.parent / "scripts" / "prepare-qt-portable-source.py"))
PREFIX = "qtbase-everywhere-src-6.8.3/"
LEGAL = {"LICENSES/LGPL-3.0-only.txt": b"synthetic LGPL marker",
         "LICENSES/GPL-3.0-only.txt": b"synthetic GPL marker",
         "src/qt_attribution.json": b"[]",
         "src/thirdparty/README.md": b"unselected content",
         "src/thirdparty/LICENSE": b"synthetic notice",
         "bin/unexpected.dll": b"not an executable"}


def write_archive(path, entries):
    with tarfile.open(path, "w:xz") as tar:
        for name, payload in entries.items():
            entry = tarfile.TarInfo(PREFIX + name)
            entry.size = len(payload)
            tar.addfile(entry, io.BytesIO(payload))


class SourceTests(unittest.TestCase):
    def test_complete_sources_and_selective_notices(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            archive = root / "source.tar.xz"
            write_archive(archive, LEGAL)
            data = archive.read_bytes()
            digest = hashlib.sha256(data).hexdigest()
            PACKAGER["verify"](archive, len(data), digest)
            with self.assertRaisesRegex(RuntimeError, "size or SHA-256"):
                PACKAGER["verify"](archive, len(data) + 1, digest)
            with self.assertRaisesRegex(RuntimeError, "size or SHA-256"):
                PACKAGER["verify"](archive, len(data), "0" * 64)
            dest = root / "notices"
            PACKAGER["expose_notices"]("qtbase", archive, dest)
            self.assertEqual(
                sorted(p.relative_to(dest).as_posix() for p in dest.rglob("*") if p.is_file()),
                ["LICENSES/GPL-3.0-only.txt", "LICENSES/LGPL-3.0-only.txt", "src/qt_attribution.json", "src/thirdparty/LICENSE"],
            )
            self.assertEqual((dest / "src/thirdparty/LICENSE").read_bytes(), LEGAL["src/thirdparty/LICENSE"])
            self.assertEqual(archive.read_bytes(), data)

    def test_invalid_notices_fail_closed(self):
        for name, error in (
            ("../LICENSE.txt", "Unsafe notice"),
            ("src/NUL/LICENSE.txt", "Unsafe notice"),
            ("src/THIRDPARTY/license", "Duplicate notice"),
        ):
            with self.subTest(name=name), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                archive = root / "source.tar.xz"
                write_archive(archive, {**LEGAL, name: b"synthetic invalid file"})
                with self.assertRaisesRegex(RuntimeError, error):
                    PACKAGER["expose_notices"]("qtbase", archive, root / "notices")
                self.assertFalse((root / "LICENSE.txt").exists())

    def test_missing_required_license(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            archive = root / "source.tar.xz"
            write_archive(archive, {"LICENSES/LGPL-3.0-only.txt": b"synthetic"})
            with self.assertRaisesRegex(RuntimeError, "Missing qtbase module license"):
                PACKAGER["expose_notices"]("qtbase", archive, root / "notices")


if __name__ == "__main__":
    unittest.main(verbosity=2)
