#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Synthetic release-policy tests; never use a token, network or real release."""
import hashlib
import json
from pathlib import Path
import runpy
import tempfile
import unittest
import zipfile

PUBLISH = runpy.run_path(str(Path(__file__).resolve().parent.parent / "scripts" / "publish-windows-release.py"))
VERSION = "0.10.6-preview"
COMMIT = "a" * 40
TAG = "v" + VERSION
DRAFT_SLUG = "untagged-0c0bc0e29f3e9de273c5"
REPO = "lolRustyNail/RadarDesk"


def digest(content):
    return hashlib.sha256(content).hexdigest()


class FakeApi:
    def __init__(self, failure=None):
        self.failure = failure
        self.draft = None
        self.tag = None
        self.created = 0
        self.published = 0
        self.uploads = []
        self.reads = 0
        self.main = COMMIT

    def releases(self):
        return [self.draft] if self.draft else []

    def tagged_commit(self, tag):
        return self.tag

    def current_main(self):
        return self.main

    def create_draft(self, tag, version, commit, files, notes):
        self.created += 1
        slug = tag if self.failure == "tagged-draft" else DRAFT_SLUG
        self.draft = {"id": 123, "tag_name": tag, "target_commitish": commit, "draft": True, "prerelease": True,
                      "html_url": f"https://github.com/{REPO}/releases/tag/{slug}"}
        if self.failure == "wrong-commit":
            self.draft["target_commitish"] = "b" * 40
        if self.failure == "wrong-draft-url":
            self.draft["html_url"] = f"https://example.invalid/{REPO}/releases/tag/{slug}"
        if self.failure == "wrong-draft-slug":
            self.draft["html_url"] += "?unexpected=1"
        self.uploads = [{"name": p.name, "state": "uploaded", "size": p.stat().st_size,
                         "id": 900 + i, "url": f"https://api.github.com/repos/{REPO}/releases/assets/{900 + i}",
                         "digest": "sha256:" + digest(p.read_bytes()),
                         "browser_download_url": f"https://github.com/{REPO}/releases/download/{slug}/{p.name}"} for i, p in enumerate(files)]
        if self.failure == "bad-digest":
            self.uploads[0]["digest"] = "sha256:" + "0" * 64
        if self.failure == "missing-digest":
            self.uploads[0]["digest"] = None
        if self.failure == "wrong-url":
            self.uploads[0]["browser_download_url"] = "https://example.invalid/package"
        if self.failure == "other-draft-url":
            self.uploads[0]["browser_download_url"] = self.uploads[0]["browser_download_url"].replace(slug, "untagged-" + "b" * 20)
        if self.failure == "wrong-api-url":
            self.uploads[0]["url"] = "https://api.github.com/repos/unrelated/repo/releases/assets/900"
        if self.failure == "not-uploaded":
            self.uploads[0]["state"] = "starter"
        if self.failure == "duplicate":
            self.uploads[0]["name"] = self.uploads[1]["name"]

    def release(self, release_id):
        if self.failure == "changed-draft" and self.reads:
            self.draft["html_url"] = f"https://github.com/{REPO}/releases/tag/untagged-{'c' * 20}"
        return self.draft.copy()

    def assets(self, release_id):
        self.reads += 1
        result = [item.copy() for item in self.uploads]
        if self.failure == "changed-assets" and self.reads > 1:
            result[0]["size"] += 1
        if self.failure == "tag-race":
            self.tag = "c" * 40
        if self.failure == "main-race":
            self.main = "d" * 40
        return result

    def publish(self, release_id):
        self.published += 1
        self.draft["draft"] = False
        self.tag = COMMIT
        self.draft["html_url"] = f"https://github.com/{REPO}/releases/tag/{TAG}"
        if self.failure != "stale-public-url":
            for item in self.uploads:
                item["browser_download_url"] = f"https://github.com/{REPO}/releases/download/{TAG}/{item['name']}"
        return self.draft.copy()


class ReleaseTests(unittest.TestCase):
    def test_installer_exact_schema_and_assets(self):
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            setup = folder / f"RadarDesk-{VERSION}-windows-x64-setup.exe"
            setup.write_bytes(b"synthetic setup")
            manifest = folder / f"RadarDesk-{VERSION}-windows-x64-update.json"
            data = {"schema": 1, "productVersion": VERSION, "tag": TAG,
                    "platform": "windows", "architecture": "x64", "asset": setup.name,
                    "size": setup.stat().st_size, "sha256": digest(setup.read_bytes())}
            manifest.write_text(json.dumps(data))
            self.assertEqual(PUBLISH["verify_installer"](folder, VERSION), (setup, manifest))
            for altered in ({**data, "schema": True}, {**data, "sha256": "1" * 64}, {**data, "tag": "v0.1.0"},
                            {**data, "asset": "other.exe"}, {**data, "url": "https://example.invalid"}):
                manifest.write_text(json.dumps(altered))
                with self.assertRaises(RuntimeError):
                    PUBLISH["verify_installer"](folder, VERSION)
            manifest.write_text(json.dumps(data)[:-1] + ', "schema": 1}')
            with self.assertRaisesRegex(RuntimeError, "Duplicate JSON"):
                PUBLISH["verify_installer"](folder, VERSION)
            manifest.write_bytes(b"x" * (16 * 1024 + 1))
            with self.assertRaisesRegex(RuntimeError, "manifest exceeds"):
                PUBLISH["verify_installer"](folder, VERSION)
            manifest.write_text(json.dumps(data))
            with setup.open("ab") as stream:
                stream.truncate(256 * 1024 * 1024 + 1)
            with self.assertRaisesRegex(RuntimeError, "Setup exceeds"):
                PUBLISH["verify_installer"](folder, VERSION)

    def test_zip_exact_payload_and_provenance(self):
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            path = folder / f"RadarDesk-{VERSION}-windows-x64-portable.zip"
            source = "licenses/qt-source/synthetic.tar.xz"
            payload = {
                **{name: b"synthetic required payload" for name in PUBLISH["REQUIRED_PORTABLE"]},
                "RadarDesk.exe": b"synthetic exe",
                "BUILD-INFO.txt": f"RADARDESK SOURCE\nSource commit: {COMMIT}\n".encode(),
                "PORTABLE-THIRD-PARTY-NOTICES.md": b"synthetic notice",
                source: b"synthetic source",
                **{name: b"synthetic vendor/runtime notice" for name in PUBLISH["ZLG_RUNTIME"]},
            }
            pins = {source: (len(payload[source]), digest(payload[source]))}
            zlg_pins = {name: (len(payload[name]), digest(payload[name])) for name in PUBLISH["ZLG_RUNTIME"]}
            manifest = "".join(f"{digest(body)}  {name}\n" for name, body in payload.items()).encode()

            def make_zip(files):
                with zipfile.ZipFile(path, "w") as archive:
                    for name, content in files.items():
                        archive.writestr(name, content)

            make_zip({**payload, "SHA256SUMS.txt": manifest})
            self.assertEqual(PUBLISH["verify_portable"](folder, VERSION, COMMIT, pins, zlg_pins), path)
            with self.assertRaisesRegex(RuntimeError, "provenance"):
                PUBLISH["verify_portable"](folder, VERSION, "b" * 40, pins, zlg_pins)
            for altered in ({**payload, "RadarDesk.exe": b"changed"},
                            {**payload, "../outside": b"escape"},
                            {**payload, "radardesk.exe": b"case collision"},
                            {**payload, "unexpected.dll": b"extra"}):
                make_zip({**altered, "SHA256SUMS.txt": manifest})
                with self.assertRaises(RuntimeError):
                    PUBLISH["verify_portable"](folder, VERSION, COMMIT, pins, zlg_pins)
            # Even if a ZIP has a completely rewritten internally consistent
            # manifest, it cannot replace or add an unreviewed vendor payload.
            for altered in ({**payload, "zlgcan.dll": b"wrong vendor DLL"},
                            {name: body for name, body in payload.items()
                             if name != "kerneldlls/devices_property/can.xml"},
                            {**payload, "kerneldlls/Unexpected.dll": b"unreviewed helper"},
                            {**payload, "kerneldlls/devices_property/candtu.ini": b"[CAN0]\r\nFltCNT=0\r\n"},
                            {name: body for name, body in payload.items() if name != "licenses/zlg/zlgcan License.txt"}):
                altered_manifest = "".join(f"{digest(body)}  {name}\n" for name, body in altered.items()).encode()
                make_zip({**altered, "SHA256SUMS.txt": altered_manifest})
                with self.assertRaisesRegex(RuntimeError, "ZLG runtime|vendor runtime"):
                    PUBLISH["verify_portable"](folder, VERSION, COMMIT, pins, zlg_pins)

    def test_publish_only_verified_new_draft(self):
        with tempfile.TemporaryDirectory() as temp:
            files = [Path(temp) / name for name in ("setup.exe", "update.json", "portable.zip")]
            for i, path in enumerate(files):
                path.write_bytes(f"synthetic {i}".encode())
            api = FakeApi()
            self.assertTrue(PUBLISH["publish_verified"](api, VERSION, COMMIT, files, sleep=lambda _: None))
            self.assertEqual((api.created, api.published), (1, 1))
            self.assertFalse(PUBLISH["publish_verified"](api, VERSION, COMMIT, files, sleep=lambda _: None))
            self.assertEqual((api.created, api.published), (1, 1))
            api = FakeApi("tagged-draft")
            self.assertTrue(PUBLISH["publish_verified"](api, VERSION, COMMIT, files, sleep=lambda _: None))
            self.assertEqual((api.created, api.published), (1, 1))
            for failure in ("wrong-commit", "wrong-draft-url", "wrong-draft-slug", "bad-digest", "missing-digest",
                            "wrong-url", "other-draft-url", "wrong-api-url", "not-uploaded", "duplicate", "changed-assets",
                            "changed-draft", "tag-race", "main-race"):
                with self.subTest(failure=failure):
                    api = FakeApi(failure)
                    with self.assertRaises(RuntimeError):
                        PUBLISH["publish_verified"](api, VERSION, COMMIT, files, sleep=lambda _: None)
                    self.assertEqual((api.created, api.published), (1, 0))
                    self.assertTrue(api.draft["draft"])
            api = FakeApi("stale-public-url")
            with self.assertRaisesRegex(RuntimeError, "final read-only metadata"):
                PUBLISH["publish_verified"](api, VERSION, COMMIT, files, sleep=lambda _: None)
            self.assertEqual((api.created, api.published), (1, 1))  # No second write on uncertainty.
            api = FakeApi()
            api.tag = "d" * 40
            self.assertFalse(PUBLISH["publish_verified"](api, VERSION, COMMIT, files, sleep=lambda _: None))
            self.assertEqual((api.created, api.published), (0, 0))
            api = FakeApi()
            api.main = "e" * 40
            with self.assertRaisesRegex(RuntimeError, "no longer current"):
                PUBLISH["publish_verified"](api, VERSION, COMMIT, files, sleep=lambda _: None)
            self.assertEqual((api.created, api.published), (0, 0))

    def test_release_notes_exact_top_section_and_bound(self):
        notes = PUBLISH["release_notes"](
            f"# RadarDesk {VERSION} — New work\n\n- **New** [guide](docs/file.md)\n\n# RadarDesk 0.10.5-preview — Old\n- OLD ONLY\n", VERSION)
        self.assertIn("New guide", notes)
        self.assertNotIn("OLD ONLY", notes)
        self.assertNotIn("docs/file.md", notes)
        self.assertEqual(PUBLISH["release_notes"]("# RadarDesk 0.10.5-preview — Old\n- OLD ONLY", VERSION), PUBLISH["SAFETY_NOTES"])
        long = PUBLISH["release_notes"](f"# RadarDesk {VERSION} — Long\n" + "😀" * 8000, VERSION)
        self.assertLessEqual(len(long.encode("utf-16-le")) // 2, 6000)
        self.assertTrue(long.endswith(PUBLISH["SAFETY_NOTES"]))

    def test_only_authorized_ci_context(self):
        env = {"GITHUB_ACTIONS": "true", "GITHUB_EVENT_NAME": "push", "GITHUB_REF": "refs/heads/main",
               "GITHUB_REPOSITORY": "lolRustyNail/RadarDesk", "GITHUB_SHA": COMMIT}
        self.assertEqual(PUBLISH["authorized_context"](env), COMMIT)
        for change in ({"GITHUB_EVENT_NAME": "workflow_dispatch"}, {"GITHUB_EVENT_NAME": "pull_request"},
                       {"GITHUB_REF": "refs/heads/rc-test"}, {"GITHUB_REPOSITORY": "fork/RadarDesk"},
                       {"GITHUB_ACTIONS": "false"}, {"GITHUB_SHA": "unknown"}):
            with self.assertRaises(RuntimeError):
                PUBLISH["authorized_context"]({**env, **change})

    def test_product_version_matches_source_expression(self):
        self.assertEqual(PUBLISH["source_version"](
            'project(RadarDesk VERSION 0.10.6 LANGUAGES CXX)\nset(RADARDESK_PRODUCT_VERSION "${PROJECT_VERSION}-preview")\n'), VERSION)


if __name__ == "__main__":
    unittest.main(verbosity=2)
