"""Synthetic proof the one-off release gate refuses bad assets before writes."""
import copy
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import publish_v065 as pub
from build_web_payload import make_manifest
from emerald3ds_builder.recipe import Recipe
from emerald3ds_builder.romfs import build_romfs_image


def zipped(entries):
    raw = io.BytesIO()
    with zipfile.ZipFile(raw, "w", zipfile.ZIP_DEFLATED) as zf:
        for name, data in entries.items():
            zf.writestr(name, data)
    return raw.getvalue()


def engine(abi, extra=None):
    header = bytearray(256)
    struct.pack_into("<4sHHIIIIIIIII", header, 0, b"3DSX", 44, 0, 0, 0,
                     0, 0, 0, 0, 0, 0, len(header))
    romfs = {"boot.txt": b"test", "engine/abi.bin": struct.pack("<I", abi),
             "engine/opendsp.cdc": b"synthetic engine fixture"}
    romfs.update(extra or {})
    return bytes(header) + build_romfs_image(romfs)


def fixture(extra=None, mutate=None):
    payload = {
        "payload/Emerald3DS.3dsx": engine(1, extra),
        "payload/Emerald3DS.smdh": b"synthetic icon",
        "payload/emerald3ds.recipe": Recipe(1, pub.ROM_SHA1, pub.TAG).to_bytes(),
        "payload/zh/Emerald3DS.3dsx": engine(2),
        "payload/zh/Emerald3DS.smdh": b"synthetic zh icon",
        "payload/zh/emerald3ds.recipe": Recipe(2, pub.ROM_SHA1, pub.TAG).to_bytes(),
    }
    manifest = make_manifest(payload, pub.VERSION, pub.TAG)
    if mutate:
        mutate(manifest)
    mraw = json.dumps(manifest).encode("utf-8")
    win = {pub.WINDOWS + "/" + name: data for name, data in payload.items()}
    for required in ("Emerald3DS-Builder.exe", "emerald3ds-builder-cli.exe",
                     "README.txt", "LICENSES/opendsp-LICENSE.txt"):
        win[pub.WINDOWS + "/" + required] = b"synthetic placeholder"
    roots = {
        pub.WINDOWS + ".zip": zipped(win),
        "Emerald3DS.3dsx": payload["payload/Emerald3DS.3dsx"],
        "Emerald3DS-zh.3dsx": payload["payload/zh/Emerald3DS.3dsx"],
        "Emerald3DS.smdh": payload["payload/Emerald3DS.smdh"],
        "Emerald3DS-WebPayload.zip": zipped({**payload, "web-manifest.json": mraw}),
        "web-manifest.json": mraw,
    }
    checksums = {name: pub.sha256(data) for name, data in {**roots, **payload}.items()}
    roots["SHA256SUMS.txt"] = ("\n".join(digest + "  " + name for name, digest in checksums.items())
                              + "\n").encode("ascii")
    return roots


class ReleaseGateTests(unittest.TestCase):
    def verify(self, roots, *, wrong_size=False, wrong_digest=False):
        with tempfile.TemporaryDirectory() as td:
            work = Path(td)
            artifact = work / "artifact.zip"
            raw = zipped(roots)
            artifact.write_bytes(raw)
            return pub.verify_artifact(artifact, work / "out",
                                       len(raw) + wrong_size,
                                       ("0" * 64 if wrong_digest else pub.sha256(raw)), strict=False)

    def test_exact_release(self):
        report = self.verify(fixture())
        self.assertEqual(report["abis"], {"en": "00000001", "zh": "00000002"})
        self.assertEqual(set(report["assets"]), pub.NAMES)
        self.assertEqual(report["windows_payload_count"], 6)

    def test_bad_transport_and_root_members(self):
        for case in ("size", "digest", "extra", "missing", "traversal"):
            with self.subTest(case=case), self.assertRaises(ValueError):
                roots = fixture()
                if case == "extra":
                    roots["extra"] = b"x"
                elif case == "missing":
                    del roots["Emerald3DS.smdh"]
                elif case == "traversal":
                    roots["../bad"] = b"x"
                self.verify(roots, wrong_size=case == "size", wrong_digest=case == "digest")

    def test_root_and_payload_checksums(self):
        roots = fixture()
        roots["Emerald3DS.smdh"] = b"bad"
        with self.assertRaisesRegex(ValueError, "Root checksum"):
            self.verify(roots)
        roots = fixture()
        old = b"  payload/zh/Emerald3DS.3dsx"
        lines = roots["SHA256SUMS.txt"].splitlines()
        roots["SHA256SUMS.txt"] = b"\n".join(
            b"0" * 64 + old if line.endswith(old) else line for line in lines)
        with self.assertRaisesRegex(ValueError, "Windows payload hash"):
            self.verify(roots)

    def test_version_language_and_embedded_data_rejected(self):
        mutations = (
            lambda m: m.update(releaseTag="v0.6.4"),
            lambda m: m.update(packSchema=2),
            lambda m: m.update(builderVersion="0.6.4"),
            lambda m: m.update(synthetic=True),
            lambda m: m["variants"][0].update(dataAbi="00000001"),
        )
        for mut in mutations:
            with self.subTest(mut=mut), self.assertRaises(ValueError):
                self.verify(fixture(mutate=mut))
        for entry in ("data.embedded", "maps/layouts.bin", "sound/songs.bin",
                      "gen5_sprites/test.g5s", "engine/surprise.wav"):
            with self.subTest(entry=entry), self.assertRaises(ValueError):
                self.verify(fixture(extra={entry: b"synthetic forbidden payload"}))

    def test_duplicate_members_and_crc(self):
        buff = io.BytesIO()
        with zipfile.ZipFile(buff, "w", zipfile.ZIP_STORED) as zf:
            zf.writestr("one", b"unique-content")
        corrupted = buff.getvalue().replace(b"unique-content", b"broken-content")
        with zipfile.ZipFile(io.BytesIO(corrupted)) as zf:
            with self.assertRaisesRegex(ValueError, "CRC"):
                pub.files(zf)
        duplicate = zipped({"a/b": b"1", "A/B": b"2"})
        with zipfile.ZipFile(io.BytesIO(duplicate)) as zf:
            with self.assertRaisesRegex(ValueError, "Duplicate"):
                pub.files(zf)

    def test_uploaded_digest_and_draft_shape(self):
        facts = self.verify(fixture())
        sha = "a" * 40
        draft = {"id": 42, "tag_name": pub.TAG, "target_commitish": sha,
                 "draft": True, "prerelease": False,
                 "assets": [{"name": name, "state": "uploaded", "size": v["size"],
                             "digest": "sha256:" + v["sha256"]}
                            for name, v in facts["assets"].items()]}
        pub.verify_draft(draft, sha, 42, facts, draft=True)
        for key, value in (("digest", "sha256:" + "0" * 64), ("size", 0), ("state", "new")):
            bad = copy.deepcopy(draft)
            bad["assets"][0][key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                pub.verify_draft(bad, sha, 42, facts, draft=True)

    def test_exact_main_ci_refuses_mismatched_or_failed_run(self):
        sha = "a" * 40
        run = {"id": 9, "head_sha": sha, "head_branch": "main", "event": "push",
               "status": "completed", "conclusion": "success"}
        with patch.object(pub, "current_source"), patch.object(pub, "api") as api:
            api.side_effect = [{"workflow_runs": [run]}, {"jobs": [{"conclusion": "success"}] * 5}]
            self.assertEqual(pub.exact_main_ci(sha, wait=False), 9)
            for changed in ({"head_sha": "b" * 40}, {"head_branch": "other"},
                            {"conclusion": "failure"}, {"status": "in_progress"}):
                api.side_effect = [{"workflow_runs": [{**run, **changed}]}]
                with self.subTest(changed=changed), self.assertRaises(ValueError):
                    pub.exact_main_ci(sha, wait=False)


if __name__ == "__main__":
    unittest.main()
