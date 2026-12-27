#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Supply the exact corresponding Qt sources in the portable distribution.

Do not extract binaries or execute anything from the archives. The complete
unmodified archives carry all source and third-party licensing material; the
top-level module licenses and attribution metadata are also surfaced separately.
"""
import argparse
import hashlib
from pathlib import Path, PurePosixPath
import shutil
import tarfile
import urllib.request

VERSION = "6.8.3"
BASE_URL = f"https://download.qt.io/archive/qt/6.8/{VERSION}/submodules"
MODULES = {
    "qtbase": (48426536, "56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80"),
    "qtserialport": (276532, "c164a0392dc7cab3d072fa8fdcacc8fc4f3e685234b021b3128020719cdf5fa5"),
}


def verify(archive, size, digest):
    with archive.open("rb") as stream:
        hasher = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            hasher.update(block)
        actual = hasher.hexdigest()
    if archive.stat().st_size != size or actual != digest:
        raise RuntimeError(f"Unexpected source archive size or SHA-256: {archive.name}")


def download(module, archive):
    size, digest = MODULES[module]
    # Fixed official URL; max accepted length enforced even if Content-Length
    # is absent, and bytes are verified before opening the tar container.
    with urllib.request.urlopen(f"{BASE_URL}/{archive.name}", timeout=60) as response, archive.open("xb") as output:
        remaining = size
        while remaining:
            block = response.read(min(1024 * 1024, remaining))
            if not block:
                break
            output.write(block)
            remaining -= len(block)
        if remaining or response.read(1):
            raise RuntimeError(f"Unexpected source archive length: {archive.name}")
    verify(archive, size, digest)


def expose_notices(module, archive, destination):
    prefix = f"{module}-everywhere-src-{VERSION}"
    destination.mkdir(parents=True, exist_ok=False)
    root_licenses = set()
    seen = set()
    with tarfile.open(archive, "r:xz") as source:
        for entry in source:
            if not entry.isfile():
                continue
            path = PurePosixPath(entry.name)
            # Copy only regular legal text/metadata from the expected source
            # tree. Complete corresponding source remains in the exact tar.xz.
            if not path.parts or path.parts[0] != prefix:
                raise RuntimeError(f"Unexpected source tree: {entry.name}")
            relative = PurePosixPath(*path.parts[1:])
            if not relative.parts or any(part.startswith(".") and part not in (".", "..") for part in relative.parts):
                # Complete source archive still retains hidden metadata; the
                # hosted artifact uploader excludes hidden extracted files.
                continue
            name = relative.name.casefold()
            selected = (
                len(relative.parts) == 2 and relative.parts[0] == "LICENSES" and relative.suffix == ".txt"
                or name.startswith("qt_attribution") and name.endswith(".json")
                or name.startswith(("license", "licence", "copying", "copyright", "notice", "thirdparty"))
                and (relative.suffix.casefold() in ("", ".text", ".txt", ".md", ".html", ".rst"))
            )
            if not selected:
                continue
            if any(part in (".", "..") or any(c in part for c in '\\:"<>|?*') or part.endswith((" ", ".")) or any(ord(c) < 32 for c in part)
                   or part.split(".")[0].upper() in {"CON", "PRN", "AUX", "NUL", *(f"COM{i}" for i in range(1, 10)), *(f"LPT{i}" for i in range(1, 10))}
                   for part in relative.parts):
                raise RuntimeError(f"Unsafe notice path: {entry.name}")
            # Windows paths are case-insensitive; never overwrite a file.
            key = str(relative).casefold()
            if key in seen:
                raise RuntimeError(f"Duplicate notice path: {entry.name}")
            seen.add(key)
            if entry.size > 8 * 1024 * 1024:
                raise RuntimeError(f"Unexpected large notice: {entry.name}")
            target = destination.joinpath(*relative.parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            with source.extractfile(entry) as text, target.open("xb") as output:
                shutil.copyfileobj(text, output)
            if len(relative.parts) == 2 and relative.parts[0] == "LICENSES":
                root_licenses.add(relative.name)
    for required in ("LGPL-3.0-only.txt", "GPL-3.0-only.txt"):
        if required not in root_licenses:
            raise RuntimeError(f"Missing {module} module license: {required}")
    print(f"Verified {module} source; surfaced {len(seen)} license/attribution files.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("licenses", type=Path, help="new package licenses directory")
    args = parser.parse_args()
    licenses = args.licenses
    licenses.mkdir(parents=True, exist_ok=False)
    source_dir = licenses / "qt-source"
    source_dir.mkdir()
    for module in MODULES:
        archive = source_dir / f"{module}-everywhere-src-{VERSION}.tar.xz"
        download(module, archive)
        expose_notices(module, archive, licenses / "qt-notices" / module)


if __name__ == "__main__":
    main()
