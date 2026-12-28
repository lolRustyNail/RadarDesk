#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Publish only the verified current main CI run, without rewriting a version."""
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
import subprocess
import time
import zipfile

REPO = "lolRustyNail/RadarDesk"
VERSION_PART = r"(?:0|[1-9][0-9]{0,5})"
PRODUCT_PATTERN = rf"{VERSION_PART}\.{VERSION_PART}\.{VERSION_PART}-preview"
MANIFEST_LIMIT = 16 * 1024
INSTALLER_LIMIT = 256 * 1024 * 1024
QT_SOURCES = {
    "licenses/qt-source/qtbase-everywhere-src-6.8.3.tar.xz":
        (48426536, "56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80"),
    "licenses/qt-source/qtserialport-everywhere-src-6.8.3.tar.xz":
        (276532, "c164a0392dc7cab3d072fa8fdcacc8fc4f3e685234b021b3128020719cdf5fa5"),
}


ZLG_RUNTIME = {
    "zlgcan.dll": (310272, "ba5d526921a2b5c491bb1105ef045763b10d7d4f3780a9dcb7c111bf03cbc71c"),
    "kerneldlls/USBCANFD.dll": (342528, "219c820ee17523431cc62157340d1002da760ece0ede8835458930526ba5bcc4"),
    "kerneldlls/dll_cfg.ini": (2125, "2459fa27fbb5c3fab6b3134c798d2d2c8e8c6dc9ec5d1fd9d803799836205cfd"),
    "kerneldlls/devices_property/can.xml": (25028, "a06be8bb0646f55cf9db2fba7d6fd641d6946a36eaf18c35db5988d2fb557e4f"),
    "kerneldlls/devices_property/default/can.xml": (25028, "a06be8bb0646f55cf9db2fba7d6fd641d6946a36eaf18c35db5988d2fb557e4f"),
    "kerneldlls/devices_property/usbcanfd-200u.xml": (29091, "e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94"),
    "kerneldlls/devices_property/default/usbcanfd-200u.xml": (29091, "e5cc3619a3034e7db85683fbe654d4f4884c633a41b8c8b0c9543ef64b1cab94"),
    "kerneldlls/devices_property/device_locale_strings.xml": (14409, "63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b"),
    "kerneldlls/devices_property/default/device_locale_strings.xml": (14409, "63dd7efa41842de5a0469601b39c44be789c306e6e9f99b285e13b9cc5f4570b"),
    "licenses/zlg/zlgcan License.txt": (2792, "97015eff9462b088e19acf0d411f389dfe246e42e236d42e97ef4fae1acc2873"),
}

def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def stream_sha256(stream):
    result = hashlib.sha256()
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        result.update(block)
    return result.hexdigest()


def sha256(path):
    with path.open("rb") as stream:
        return stream_sha256(stream)


def unique_object(pairs):
    result = {}
    for name, value in pairs:
        require(name not in result, f"Duplicate JSON field: {name}")
        result[name] = value
    return result


def source_version(cmake):
    numeric = re.search(r"^project\(RadarDesk VERSION (\d+\.\d+\.\d+) LANGUAGES CXX\)", cmake, re.MULTILINE)
    product = re.search(r'^set\(RADARDESK_PRODUCT_VERSION "([^"]+)"\)', cmake, re.MULTILINE)
    require(numeric and product, "Cannot identify product version")
    version = product.group(1).replace("${PROJECT_VERSION}", numeric.group(1))
    require(re.fullmatch(PRODUCT_PATTERN, version), "Unexpected preview product version")
    return version


def verify_installer(folder, version):
    setup = folder / f"RadarDesk-{version}-windows-x64-setup.exe"
    manifest = folder / f"RadarDesk-{version}-windows-x64-update.json"
    require(set(folder.iterdir()) == {setup, manifest} and all(p.is_file() and not p.is_symlink() for p in (setup, manifest)),
            "Unexpected installer artifact file set")
    require(0 < manifest.stat().st_size <= MANIFEST_LIMIT, "Update manifest exceeds client size limit")
    require(0 < setup.stat().st_size <= INSTALLER_LIMIT, "Setup exceeds client size limit")
    data = json.loads(manifest.read_text(encoding="utf-8"), object_pairs_hook=unique_object)
    expected = {
        "schema": 1, "productVersion": version, "tag": f"v{version}",
        "platform": "windows", "architecture": "x64", "asset": setup.name,
        "size": setup.stat().st_size, "sha256": sha256(setup),
    }
    require(type(data) is dict and type(data.get("schema")) is int and type(data.get("size")) is int
            and data == expected, "Update manifest does not bind the exact tested setup")
    return setup, manifest


REQUIRED_PORTABLE = {
    "RadarDesk.exe", "BUILD-INFO.txt", "PORTABLE-THIRD-PARTY-NOTICES.md", "qt.conf",
    "Qt6Core.dll", "Qt6Gui.dll", "Qt6Widgets.dll", "Qt6SerialPort.dll", "Qt6Network.dll",
    "licenses/zlg/README.md",  # project-authored provenance; covered by the full ZIP manifest
    "platforms/qwindows.dll", "tls/qschannelbackend.dll",
    "msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll",
    *(f"licenses/qt-notices/{module}/LICENSES/{license_name}"
      for module in ("qtbase", "qtserialport") for license_name in ("LGPL-3.0-only.txt", "GPL-3.0-only.txt")),
}


def verify_portable(folder, version, commit, source_hashes=QT_SOURCES, zlg_hashes=ZLG_RUNTIME):
    path = folder / f"RadarDesk-{version}-windows-x64-portable.zip"
    require(set(folder.iterdir()) == {path} and path.is_file() and not path.is_symlink(),
            "Unexpected portable release artifact file set")
    require(0 < path.stat().st_size < 500 * 1024 * 1024, "Invalid portable ZIP size")
    # Read, never extract or modify, the exact ZIP already exercised in Windows.
    with zipfile.ZipFile(path) as archive:
        files = {}
        seen_names = set()
        total = 0
        require(len(archive.infolist()) <= 20000, "Too many ZIP entries")
        for item in archive.infolist():
            name = item.filename.rstrip("/") if item.is_dir() else item.filename
            parts = PurePosixPath(name)
            require(name and name == parts.as_posix() and not parts.is_absolute()
                    and ".." not in parts.parts and "\\" not in name and ":" not in name
                    and not any(ord(c) < 32 for c in name) and name.casefold() not in seen_names
                    and not stat.S_ISLNK(item.external_attr >> 16),
                    f"Unsafe or duplicate portable ZIP entry: {name}")
            seen_names.add(name.casefold())
            if not item.is_dir():
                total += item.file_size
                require(total <= 800 * 1024 * 1024, "Portable ZIP expanded size limit exceeded")
                files[name] = item
        require("SHA256SUMS.txt" in files and files["SHA256SUMS.txt"].file_size < 2 * 1024 * 1024,
                "Missing or oversized portable manifest")
        manifest = archive.read(files["SHA256SUMS.txt"]).decode("utf-8")
        seen = {}
        for line in manifest.splitlines():
            match = re.fullmatch(r"([a-f0-9]{64})  (.+)", line)
            require(match, "Malformed portable manifest")
            digest, name = match.groups()
            require(name in files and name not in seen and name != "SHA256SUMS.txt", "Invalid portable manifest entry")
            with archive.open(files[name]) as content:
                require(stream_sha256(content) == digest, f"Portable file SHA-256 mismatch: {name}")
            seen[name] = digest
        require(set(seen) | {"SHA256SUMS.txt"} == set(files), "Portable manifest does not cover every payload file")
        require(REQUIRED_PORTABLE <= set(seen)
                and "installed.marker" not in seen and "Uninstall.exe" not in seen, "Invalid portable distribution")
        for name, (size, digest) in source_hashes.items():
            require(name in files and files[name].file_size == size and seen.get(name) == digest,
                    f"Incorrect corresponding source: {name}")
        for name, (size, digest) in zlg_hashes.items():
            require(name in files and files[name].file_size == size and seen.get(name) == digest,
                    f"Incorrect pinned ZLG runtime or original notice: {name}")
        # The reviewed subset is the entire allowed vendor runtime tree; a
        # manifest that was rewritten to include another vendor DLL is not enough.
        vendor_entries = {name for name in seen if name == "zlgcan.dll" or name.startswith("kerneldlls/") or name.startswith("licenses/zlg/")}
        require(vendor_entries == (set(zlg_hashes) | {"licenses/zlg/README.md"}), "Unexpected vendor runtime contents")
        require(files["BUILD-INFO.txt"].file_size < 65536, "Oversized build information")
        info = archive.read(files["BUILD-INFO.txt"]).decode("utf-8-sig")
        require([line for line in info.splitlines() if line.startswith("Source commit:")] == [f"Source commit: {commit}"],
                "Portable build provenance does not match tested commit")
    return path


SAFETY_NOTES = (
    "Windows x64 preview: per-user setup or standalone portable ZIP. Both native platform CI jobs "
    "and real Windows distribution tests passed. Corresponding Qt source and licenses are included. "
    "No physical hardware or publisher-signature claim is made. An update still requires your confirmation."
)


def release_notes(text, version):
    """Use only the exact current top H1 section, as bounded plain text."""
    headings = list(re.finditer(r"(?m)^# (.+)$", text))
    body = ""
    if headings and not text[:headings[0].start()].strip():
        top = headings[0].group(1).strip()
        if re.fullmatch(r"RadarDesk " + re.escape(version) + r"(?:\s+—\s+.+)?", top):
            end = headings[1].start() if len(headings) > 1 else len(text)
            section = text[headings[0].end():end].strip()
            body = top + ("\n\n" + section if section else "")
            body = re.sub(r"!?\[([^]\n]+)\]\([^)\n]*\)", r"\1", body)
            body = re.sub(r"<[^>\n]*>", "", body)
            body = body.replace("**", "").replace("__", "").replace("`", "")
            body = re.sub(r"(?m)^#{1,6}\s+", "", body)
            body = "".join(c for c in body if c in "\n\t" or ord(c) >= 32).strip()
    if not body:
        return SAFETY_NOTES
    # The Qt client keeps at most 6000 UTF-16 code units of body text.
    # Preserve the safety notice even when the source release section is long.
    limit = 6000 * 2 - len(("\n\n" + SAFETY_NOTES).encode("utf-16-le"))
    encoded = body.encode("utf-16-le")
    if len(encoded) > limit:
        body = encoded[:limit - 2].decode("utf-16-le", errors="ignore").rstrip() + "…"
    return body + "\n\n" + SAFETY_NOTES


class GitHub:
    """Official hosted-runner CLI, no PAT, no shell or external upload URL."""
    @staticmethod
    def cli(*args):
        env = os.environ.copy()
        env.pop("GH_DEBUG", None)  # Do not expose request headers.
        result = subprocess.run(["gh", *args], check=False, capture_output=True, text=True, env=env)
        if result.returncode:
            # Avoid echoing arbitrary remote output or credentials.
            raise RuntimeError(f"GitHub CLI command failed ({args[0]} {args[1] if len(args) > 1 else ''}, exit {result.returncode})")
        return result.stdout

    def api(self, *args):
        return json.loads(self.cli("api", *args), object_pairs_hook=unique_object)

    def releases(self):
        pages = self.api("--paginate", "--slurp", f"repos/{REPO}/releases?per_page=100")
        require(type(pages) is list and all(type(page) is list for page in pages), "Unexpected releases response")
        return [item for page in pages for item in page]

    @staticmethod
    def ref_commit(name):
        # Public exact repository; exit 2 means no matching ref, other
        # failures are not treated as absence.
        result = subprocess.run(
            ["git", "ls-remote", "--exit-code", "--refs", f"https://github.com/{REPO}.git", name],
            check=False, capture_output=True, text=True)
        if result.returncode == 2:
            return None
        ref = re.fullmatch(r"([0-9a-f]{40})\s+" + re.escape(name), result.stdout.strip())
        require(result.returncode == 0 and ref, "Cannot safely determine existing public ref")
        return ref.group(1)

    def tagged_commit(self, tag):
        return self.ref_commit(f"refs/tags/{tag}")

    def current_main(self):
        return self.ref_commit("refs/heads/main")

    def create_draft(self, tag, version, commit, files, notes):
        self.cli("release", "create", tag, "--repo", REPO, "--draft", "--prerelease",
                 "--target", commit, "--title", f"RadarDesk {version}", "--notes", notes,
                 *[str(path) for path in files])

    def release(self, release_id):
        return self.api(f"repos/{REPO}/releases/{release_id}")

    def assets(self, release_id):
        return self.api(f"repos/{REPO}/releases/{release_id}/assets?per_page=100")

    def publish(self, release_id):
        # Patch the exact verified draft ID, not an arbitrary or mutable tag.
        return self.api("--method", "PATCH", f"repos/{REPO}/releases/{release_id}", "-F", "draft=false", "-F", "prerelease=true")


def matching_releases(api, tag):
    return [item for item in api.releases() if item.get("tag_name") == tag]


def require_release(data, release_id, tag, commit, draft):
    require(data.get("id") == release_id and data.get("tag_name") == tag and data.get("target_commitish") == commit
            and data.get("draft") is draft and data.get("prerelease") is True,
            "Release is not the exact expected preview draft/commit")


def draft_download_slug(data, tag):
    # GitHub intentionally uses a temporary untagged-* slug before publication
    # (cli/cli#11589). Only derive this slug from the already identity-checked
    # draft's own exact same-repository HTML URL, never from an asset URL.
    prefix = f"https://github.com/{REPO}/releases/tag/"
    url = data.get("html_url")
    require(type(url) is str and url.startswith(prefix), "Unexpected draft release URL")
    slug = url[len(prefix):]
    require(slug == tag or re.fullmatch(r"untagged-[a-f0-9]{20}", slug),
            "Unexpected draft release URL slug")
    return slug


def assets_match(items, expected, tag, draft_slug=None):
    if type(items) is not list or len(items) != len(expected):
        return False
    if draft_slug is not None and draft_slug != tag and not re.fullmatch(r"untagged-[a-f0-9]{20}", draft_slug):
        return False
    result = {}
    ids = set()
    for item in items:
        if type(item) is not dict:
            return False
        name = item.get("name")
        asset_id = item.get("id")
        if (type(name) is not str or name not in expected or name in result
                or item.get("state") != "uploaded" or type(item.get("size")) is not int
                or type(asset_id) is not int or asset_id <= 0 or asset_id in ids
                or item.get("url") != f"https://api.github.com/repos/{REPO}/releases/assets/{asset_id}"):
            return False
        # The exact public version URL is mandatory AFTER publication. During
        # draft verification allow only the identity-bound temporary slug.
        slugs = {tag} if draft_slug is None else {tag, draft_slug}
        if item.get("browser_download_url") not in {f"https://github.com/{REPO}/releases/download/{slug}/{name}" for slug in slugs}:
            return False
        ids.add(asset_id)
        result[name] = (item["size"], item.get("digest"))
    return result == expected


def publish_verified(api, version, commit, files, notes=SAFETY_NOTES, sleep=time.sleep):
    tag = f"v{version}"
    if matching_releases(api, tag) or api.tagged_commit(tag) is not None:
        print(f"Tag or release {tag} already exists; leaving it untouched.")
        return False
    require(api.current_main() == commit, "Tested main commit is no longer current; not creating a draft")
    expected = {path.name: (path.stat().st_size, "sha256:" + sha256(path)) for path in files}
    require(len(expected) == 3, "Require three distinct versioned assets")
    # The only creation action is explicitly draft; if upload/verification
    # fails, leave that draft for review instead of deleting/replacing anything.
    api.create_draft(tag, version, commit, files, notes)
    drafts = matching_releases(api, tag)
    require(len(drafts) == 1 and type(drafts[0].get("id")) is int, "Cannot identify unique new draft")
    release_id = drafts[0]["id"]
    draft = api.release(release_id)
    require_release(draft, release_id, tag, commit, True)
    draft_slug = draft_download_slug(draft, tag)
    verified = False
    for _ in range(8):
        if assets_match(api.assets(release_id), expected, tag, draft_slug):
            verified = True
            break
        sleep(3)
    require(verified, "Draft asset identity, URLs, sizes or digests do not match; not publishing")
    # Re-read the exact draft and assets immediately before publication.
    draft = api.release(release_id)
    require_release(draft, release_id, tag, commit, True)
    require(draft_download_slug(draft, tag) == draft_slug, "Draft URL changed; not publishing")
    require(assets_match(api.assets(release_id), expected, tag, draft_slug), "Verified draft assets changed; not publishing")
    existing = api.tagged_commit(tag)
    require(existing is None or existing == commit, "Tag changed during draft preparation; not publishing")
    require(api.current_main() == commit, "Main advanced during draft verification; not publishing")
    require_release(api.publish(release_id), release_id, tag, commit, False)
    # Read-only confirmation retries cover propagation after the one publish
    # request; never retry a write or attempt to repair an existing release.
    for _ in range(8):
        try:
            public = api.release(release_id)
            require_release(public, release_id, tag, commit, False)
            if (public.get("html_url") == f"https://github.com/{REPO}/releases/tag/{tag}"
                    and assets_match(api.assets(release_id), expected, tag) and api.tagged_commit(tag) == commit):
                print(f"Published verified preview {tag}: {commit}")
                return True
        except RuntimeError:
            pass
        sleep(3)
    raise RuntimeError("Publication requested, but final read-only metadata/tag confirmation failed; inspect the release")


def authorized_context(env):
    commit = env.get("GITHUB_SHA", "")
    require(env.get("GITHUB_ACTIONS") == "true" and env.get("GITHUB_EVENT_NAME") == "push"
            and env.get("GITHUB_REF") == "refs/heads/main" and env.get("GITHUB_REPOSITORY") == REPO
            and re.fullmatch(r"[a-f0-9]{40}", commit), "Refusing publication outside the trusted main push")
    return commit


def main():
    commit = authorized_context(os.environ)
    checked_out = subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip()
    require(checked_out == commit, "Release checkout is not the exact tested commit")
    version = source_version(Path("CMakeLists.txt").read_text(encoding="utf-8"))
    setup, manifest = verify_installer(Path("release-input/installer"), version)
    portable = verify_portable(Path("release-input/portable"), version, commit)
    notes = release_notes(Path("RELEASE_NOTES.md").read_text(encoding="utf-8"), version)
    publish_verified(GitHub(), version, commit, [setup, manifest, portable], notes)


if __name__ == "__main__":
    main()
