#!/usr/bin/env python3
"""One-off, fail-closed v0.6.5 publication from the explicitly named branch.

Importing this file is side-effect free and the artifact verifier is also
exercised by offline synthetic fixtures. No original game data is downloaded
here. The two upstream jobs already run the strict private-reference audits;
this job independently checks the final exact public artifact and its assets.
"""
from __future__ import annotations

from functools import lru_cache
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import time
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "builder"))
from emerald3ds_builder.followers import convert_zh_texts
from emerald3ds_builder.recipe import Recipe
from emerald3ds_builder.romfs import read_romfs_entries
from emerald3ds_builder.webmanifest import rom_variants, rom_language, validate
sys.path.insert(0, str(ROOT / '3ds_port/scripts'))
from collapse_stereo_planes import fill_pack
from gen_zh_font import png_to_latfont
from gen_zh_pinyin import build_zpy1_bytes

VERSION = "0.6.5"
TAG = "v" + VERSION
BRANCH = "release/build-" + TAG
REPO = "JiangHanAi/emerald-3ds"
ARTIFACT = "Emerald3DS-" + TAG + "-Release"
WINDOWS = "Emerald3DS-" + TAG + "-Windows"
NAMES = {
    WINDOWS + ".zip", "Emerald3DS.3dsx", "Emerald3DS-zh.3dsx",
    "Emerald3DS.smdh", "Emerald3DS-WebPayload.zip", "web-manifest.json",
    "SHA256SUMS.txt",
}
ROM_SHA1 = "f3ae088181bf583e55daf962a92bb46f4f1d07b7"
# The desktop producer explicitly emits the tracked Chinese follower text.
# The existing WebPayload contract contains only executable/icon/recipe and
# shared voxel code for localized variants. This one specific generated text
# is the only Windows-only member permitted for the preserved v0.6.5 artifact.
WINDOWS_ONLY_TEXT = "payload/zh/followers_zh.bin"
WINDOWS_ONLY_SHA = "6ad6ea2b92414cf5e09af6c54bd01d13d529f42988e302368620c753b653dc89"
WINDOWS_ONLY_SIZE = 21834


@lru_cache(maxsize=1)
def chinese_follower_text():
    lines = (ROOT / "tools/locales/zh_cn_followers.txt").read_text(encoding="utf-8").splitlines()
    mapping = (ROOT / "3ds_port/assets/fonts/charmap_zh.txt").read_text(encoding="utf-8")
    data = convert_zh_texts(lines, mapping)
    require(len(lines) == 759 and len(data) == WINDOWS_ONLY_SIZE
            and data.startswith(b"FMT1") and sha256(data) == WINDOWS_ONLY_SHA,
            "Tracked Chinese follower text does not match v0.6.5")
    return data

DIGEST = re.compile(r"[0-9a-f]{64}")
FORBIDDEN_SUFFIXES = {
    ".gba", ".agb", ".nds", ".3ds", ".cci", ".cia", ".cxi", ".sav",
    ".srm", ".sgm", ".pak", ".g5s", ".elf", ".wav", ".aif", ".aiff",
    ".mid", ".midi", ".ogg", ".mp3", ".flac", ".opus", ".bcstm", ".bcwav",
}
FORBIDDEN_DIRS = {"followers", "gen5_sprites", "private_assets", "rom_bundle"}

ENGINE_COMMON = {
    "boot.txt", "shaders/voxel.shbin", "engine/abi.bin", "engine/build_id.bin",
    "engine/opendsp.cdc", "assets/asset_index.bin", "assets/asset_map.txt",
    "assets/asset_ptr_index.bin", "assets/asset_ptr_map.txt", "scripts/scripts.rel",
    "sound/songs.rel", "gamedata/gamedata.rel", "voxel/trees.rgba5551",
    "bottom/battle.bin", "bottom/menu.bin", "bottom/menu_top.bin",
    "battle/hud.bin", "stereo/mons.bin", "stereo/backs.bin",
}
ENGINE_ZH = {
    "engine/fonts/chinese_normal.latfont", "engine/fonts/chinese_small.latfont",
    "engine/fonts/zh_pinyin.bin", "engine/fonts/OFL.txt",
}


@lru_cache(maxsize=2)
def engine_reference_files(language):
    """Recompute only tracked, project-owned/authorized engine art and metadata.
    No cartridge, generated game content or original music is fetched or used.
    """
    port = ROOT / "3ds_port"
    expected = {"boot.txt": (port / "romfs/boot.txt").read_bytes(),
                "engine/opendsp.cdc": (port / "third_party/opendsp/opendsp.cdc").read_bytes()}
    for name in ("mons.bin", "backs.bin"):
        expected["stereo/" + name] = fill_pack((port / "assets/stereo" / name).read_bytes())
    if language == "zh":
        fonts = port / "assets/fonts"
        prefix = "engine/fonts/"
        expected[prefix + "OFL.txt"] = (fonts / "OFL.txt").read_bytes()
        expected[prefix + "zh_pinyin.bin"] = build_zpy1_bytes(fonts / "charmap_zh.txt",
                                                           fonts / "zh_pinyin_table.txt")
        with tempfile.TemporaryDirectory() as td:
            for font in ("chinese_normal", "chinese_small"):
                target = Path(td) / (font + ".latfont")
                png_to_latfont(fonts / (font + ".png"), target)
                expected[prefix + target.name] = target.read_bytes()
    return expected



def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def file_hash(path):
    with path.open("rb") as src:
        return hashlib.file_digest(src, "sha256").hexdigest()


def digest_value(value):
    value = value.removeprefix("sha256:")
    require(DIGEST.fullmatch(value), "Missing or malformed SHA-256 digest")
    return value


def safe_path(name):
    return (name and not name.startswith("/") and chr(92) not in name
            and ":" not in name and all(part not in ("", ".", "..")
                                        for part in name.split("/")))


def check_name(name):
    require(safe_path(name), "Unsafe archive path: " + name)
    p = PurePosixPath(name)
    require(p.suffix.lower() not in FORBIDDEN_SUFFIXES
            and not FORBIDDEN_DIRS.intersection(x.lower() for x in p.parts)
            and p.name.lower() != "data.embedded" and not p.name.lower().startswith("baserom"),
            "Forbidden game/optional media data: " + name)


def files(zf):
    out, seen = {}, set()
    for info in zf.infolist():
        name = info.filename.rstrip("/") if info.is_dir() else info.filename
        check_name(name)
        require(name.casefold() not in seen, "Duplicate archive entry: " + name)
        seen.add(name.casefold())
        kind = stat.S_IFMT(info.external_attr >> 16) if info.create_system == 3 else 0
        require(kind in (0, stat.S_IFDIR if info.is_dir() else stat.S_IFREG),
                "Non-regular zip entry: " + name)
        if not info.is_dir():
            out[name] = info
    require(zf.testzip() is None, "Archive CRC mismatch")
    return out


def hash_entry(zf, entry):
    with zf.open(entry) as src:
        return hashlib.file_digest(src, "sha256").hexdigest()


def parse_sums(data):
    sums = {}
    for line in data.decode("ascii").splitlines():
        m = re.fullmatch(r"([0-9a-f]{64})  (.+)", line)
        require(m is not None, "Malformed checksum line")
        digest, name = m.groups()
        check_name(name)
        require(name not in sums, "Duplicate checksum: " + name)
        sums[name] = digest
    return sums


def check_engine(raw, abi, language):
    header = struct.Struct("<4sHHIIIIIIIII")
    require(header.size <= len(raw) <= 64 * 1024 * 1024, "Truncated or oversized 3DSX")
    fields = header.unpack_from(raw)
    offset = fields[11]
    require(fields[0] == b"3DSX" and fields[1] >= header.size
            and fields[1] <= offset < len(raw), "Invalid engine-only 3DSX")
    require(len(raw) - offset <= 32 * 1024 * 1024, "Oversized engine RomFS")
    entries = read_romfs_entries(raw[offset:])
    require(entries.get("engine/abi.bin") == struct.pack("<I", int(abi, 16)),
            "Engine RomFS ABI mismatch")
    expected = ENGINE_COMMON | (ENGINE_ZH if language == "zh" else set())
    require(language in ("en", "zh") and set(entries) == expected,
            "Unexpected/missing exact engine RomFS files")
    for name, data in entries.items():
        check_name(name)
        require(0 < len(data) <= 8 * 1024 * 1024, "Invalid engine file size: " + name)
        require(not data.startswith((b"EM3DPAK\0", b"G5S1", b"FMN1", b"BTX0")),
                "Generated game data in engine: " + name)
    for name, reference in engine_reference_files(language).items():
        require(entries[name] == reference, "Engine reference differs: " + name)
    require(len(entries["engine/build_id.bin"]) == hashlib.sha256().digest_size,
            "Engine build ID must be a SHA-256")
    # Two 128x128 RGBA5551 atlas pages, as produced by gen_voxel_trees.py.
    require(len(entries["voxel/trees.rgba5551"]) == 2 * 128 * 128 * 2,
            "Engine tree atlas extent mismatch")
    for stem, map_header in (("asset", b"# addr size path\n"),
                             ("asset_ptr", b"# ptr base offset\n")):
        index = entries[f"assets/{stem}_index.bin"]
        mapping = entries[f"assets/{stem}_map.txt"]
        require(mapping.startswith(map_header) and mapping.endswith(b"\n")
                and len(index) == (len(mapping.splitlines()) - 1) * struct.calcsize("<III"),
                "Engine asset index/map shape mismatch: " + stem)
        mapping.decode("ascii")  # the map format is textual metadata
    for name, magic in (("scripts/scripts.rel", b"C3SB"), ("sound/songs.rel", b"C3AB"),
                        ("gamedata/gamedata.rel", b"C3GD")):
        rel = entries[name]
        h = struct.Struct("<4sIIIII")
        require(h.size <= len(rel), "Truncated engine relocation table: " + name)
        ident, version, payload_size, _reference, internal, external = h.unpack_from(rel)
        require(ident == magic and version == 1 and payload_size > 0
                and len(rel) == h.size + 4 * (internal + external),
                "Non-relocation content or malformed relocation table: " + name)
        require(all(site + 4 <= payload_size for (site,) in struct.iter_unpack("<I", rel[h.size:])),
                "Relocation outside declared payload: " + name)
    for name, magic in (("bottom/battle.bin", b"EM3DBTA1"),
                        ("bottom/menu.bin", b"EM3DMNU1"),
                        ("bottom/menu_top.bin", b"EM3DMNU1"),
                        ("battle/hud.bin", b"EM3DHUD1")):
        require(entries[name].startswith(magic) and len(entries[name]) > len(magic) + 2,
                "Malformed project engine art: " + name)


def verify_artifact(archive, output, expected_size, expected_digest, *, strict=True):
    """Verify and extract only the seven exact root files into a fresh directory."""
    require(archive.stat().st_size == expected_size, "Artifact byte size mismatch")
    require(file_hash(archive) == digest_value(expected_digest), "Artifact SHA-256 mismatch")
    with zipfile.ZipFile(archive) as outer:
        entries = files(outer)
        require(set(entries) == NAMES, "Unexpected/missing final artifact assets")
        output.mkdir()
        for name, entry in entries.items():
            with outer.open(entry) as src, (output / name).open("xb") as dst:
                shutil.copyfileobj(src, dst)
    checksums = parse_sums((output / "SHA256SUMS.txt").read_bytes())
    root_hashes = {name: file_hash(output / name) for name in NAMES}
    for name in NAMES - {"SHA256SUMS.txt"}:
        require(checksums.get(name) == root_hashes[name], "Root checksum mismatch: " + name)

    manifest_raw = (output / "web-manifest.json").read_bytes()
    manifest = validate(json.loads(manifest_raw))
    require(not manifest.get("synthetic"), "Synthetic release")
    require(manifest["releaseVersion"] == VERSION and manifest["builderVersion"] == VERSION
            and manifest["releaseTag"] == TAG and type(manifest["packSchema"]) is int
            and manifest["packSchema"] == 1 and manifest["schemaVersion"] == 1
            and manifest["recipeRelease"] == TAG and manifest["assets"]["ciaForwarder"] is None,
            "Release manifest version/schema/forwarder mismatch")
    variants = rom_variants(manifest)
    by_lang = {rom_language(v["rom"]): v for v in variants}
    require(len(variants) == 2 and set(by_lang) == {"en", "zh"}
            and all(v["rom"]["sha1"] == ROM_SHA1 and v["rom"]["code"] == "BPEE" for v in variants)
            and manifest["dataAbi"] == by_lang["en"]["dataAbi"]
            and by_lang["en"]["dataAbi"] != by_lang["zh"]["dataAbi"]
            and manifest["variants"][0]["recipeRelease"] == TAG,
            "Unexpected release language or data ABI")
    abis = {lang: variant["dataAbi"] for lang, variant in by_lang.items()}

    with zipfile.ZipFile(output / "Emerald3DS-WebPayload.zip") as web, \
            zipfile.ZipFile(output / (WINDOWS + ".zip")) as windows:
        web_entries, win_entries = files(web), files(windows)
        listed = {item["path"]: item for item in manifest["files"]}
        require(set(web_entries) == set(listed) | {"web-manifest.json"},
                "WebPayload file set differs from manifest")
        require(web.read(web_entries["web-manifest.json"]) == manifest_raw,
                "Embedded and separate manifest differ")
        for name, item in listed.items():
            require(web_entries[name].file_size == item["size"]
                    and hash_entry(web, web_entries[name]) == item["sha256"],
                    "WebPayload hash/size mismatch: " + name)
        prefix = WINDOWS + "/"
        require(all(name.startswith(prefix) for name in win_entries), "Unexpected Windows ZIP root")
        for required in ("Emerald3DS-Builder.exe", "emerald3ds-builder-cli.exe", "README.txt",
                         "LICENSES/opendsp-LICENSE.txt"):
            require(prefix + required in win_entries, "Missing Windows package file: " + required)
        payload = {name[len(prefix):]: entry for name, entry in win_entries.items()
                   if name.startswith(prefix + "payload/")}
        web_payload = {name for name in listed if name.startswith("payload/")}
        require(WINDOWS_ONLY_TEXT not in web_payload
                and set(payload) == web_payload | {WINDOWS_ONLY_TEXT},
                "Unexpected Windows and web payload file set difference")
        require(set(checksums) == (NAMES - {"SHA256SUMS.txt"}) | set(payload),
                "Unexpected/missing SHA256SUMS entries")
        for name, entry in payload.items():
            actual = hash_entry(windows, entry)
            require(actual == checksums[name], "Windows payload hash mismatch: " + name)
            if name == WINDOWS_ONLY_TEXT:
                require(entry.file_size == WINDOWS_ONLY_SIZE and actual == WINDOWS_ONLY_SHA
                        and windows.read(entry) == chinese_follower_text(),
                        "Unrecognized Chinese follower translation text")
            else:
                require(actual == listed[name]["sha256"], "Windows/web payload hash mismatch: " + name)
                require(entry.file_size == listed[name]["size"], "Windows payload size mismatch: " + name)

        for language, variant in by_lang.items():
            subdir = "payload/" if language == "en" else "payload/zh/"
            engine = "Emerald3DS.3dsx" if language == "en" else "Emerald3DS-zh.3dsx"
            for key, path in (("threeDsx", "Emerald3DS.3dsx"), ("smdh", "Emerald3DS.smdh"),
                              ("recipe", "emerald3ds.recipe")):
                ref = variant["assets"][key]
                require(ref["path"] == subdir + path
                        and ref["sha256"] == listed[ref["path"]]["sha256"]
                        and ref["size"] == listed[ref["path"]]["size"],
                        "Language variant reference mismatch")
            require(variant["assets"]["threeDsx"]["releaseAsset"] == engine
                    and root_hashes[engine] == checksums[subdir + "Emerald3DS.3dsx"],
                    "Standalone engine does not match payload")
            if language == "en":
                require(variant["assets"]["smdh"]["releaseAsset"] == "Emerald3DS.smdh"
                        and root_hashes["Emerald3DS.smdh"] == checksums[subdir + "Emerald3DS.smdh"],
                        "Standalone icon does not match payload")
            recipe = Recipe.from_bytes(web.read(web_entries[subdir + "emerald3ds.recipe"]))
            require(recipe.rom_sha1 == ROM_SHA1 and recipe.release == TAG
                    and "%08x" % recipe.engine_abi == abis[language], "Recipe ABI mismatch")
            check_engine((output / engine).read_bytes(), abis[language], language)

    if strict:
        auditor = ROOT / "tools/release_audit.py"
        for name, options in ((WINDOWS + ".zip", []), ("Emerald3DS-WebPayload.zip", ["--web-payload"])):
            subprocess.run([sys.executable, str(auditor), "--zip", str(output / name),
                            "--strict", *options], check=True)
    return {"abis": abis, "assets": {name: {"sha256": root_hashes[name],
                                           "size": (output / name).stat().st_size}
                                    for name in sorted(NAMES)},
            "windows_payload_count": len(payload), "web_payload_count": len(listed)}


def gh(*args):
    result = subprocess.run(["gh", *args], check=True, stdout=subprocess.PIPE,
                            text=True, encoding="utf-8")
    return result.stdout


def api(path, *args):
    return json.loads(gh("api", path, *args))


def current_source(sha, release_branch=BRANCH):
    for branch in ("main", release_branch):
        ref = api(f"repos/{REPO}/git/ref/heads/{branch}")
        require(ref["object"]["type"] == "commit" and ref["object"]["sha"] == sha,
                "Source branch moved: " + branch)


def exact_main_ci(sha, wait=True, release_branch=BRANCH):
    for attempt in range(21 if wait else 1):
        current_source(sha, release_branch)
        runs = api(f"repos/{REPO}/actions/workflows/ci.yml/runs",
                   "--method", "GET", "-f", f"head_sha={sha}", "-f", "event=push")
        candidates = [run for run in runs["workflow_runs"]
                      if run.get("head_sha") == sha and run.get("head_branch") == "main"
                      and run.get("event") == "push"]
        if candidates:
            run = max(candidates, key=lambda item: item["id"])
            if run["status"] == "completed":
                require(run["conclusion"] == "success", "Exact main CI failed")
                jobs = api(f"repos/{REPO}/actions/runs/{run['id']}/jobs")["jobs"]
                require(len(jobs) == 5 and all(job["conclusion"] == "success" for job in jobs),
                        "Exact main CI does not contain five successful jobs")
                return run["id"]
        if wait and attempt < 20:
            time.sleep(30)
    raise ValueError("No successful exact-main CI")


def acquire_artifact(archive, sha, run_id, artifact_id, digest):
    require(artifact_id.isdigit() and run_id.isdigit(), "Missing artifact or workflow ID")
    resource = f"repos/{REPO}/actions/artifacts/{artifact_id}"
    meta = api(resource)
    require(str(meta["id"]) == artifact_id and meta["name"] == ARTIFACT
            and not meta["expired"] and str(meta["workflow_run"]["id"]) == run_id
            and meta["workflow_run"]["head_sha"] == sha
            and digest_value(meta["digest"]) == digest_value(digest)
            and type(meta["size_in_bytes"]) is int and meta["size_in_bytes"] > 0,
            "Artifact API metadata does not match the exact run")
    # curl's default cross-host redirect policy strips the Authorization header.
    # Pass the credential over stdin rather than logging it or putting it in argv.
    credential = os.environ["GH_TOKEN"]
    require(credential and "\n" not in credential and '"' not in credential,
            "Invalid runner credential")
    config = 'header = "Authorization: Bearer ' + credential + '"\n'
    download = subprocess.run(["curl", "--config", "-", "--fail", "--silent",
                               "--show-error", "--location", "--output", str(archive),
                               "https://api.github.com/" + resource + "/zip"],
                              input=config, text=True, check=False)
    require(download.returncode == 0, "Artifact download failed")
    return meta


def tag_refs():
    return [ref for ref in api(f"repos/{REPO}/git/matching-refs/tags/{TAG}")
            if ref["ref"] == "refs/tags/" + TAG]


def existing_releases():
    out = []
    for page in range(1, 101):
        releases = api(f"repos/{REPO}/releases", "--method", "GET",
                       "-f", "per_page=100", "-f", f"page={page}")
        out.extend(release for release in releases if release["tag_name"] == TAG)
        if len(releases) < 100:
            return out
    raise ValueError("Could not exhaust the release list")


def verify_draft(release, sha, release_id, facts, *, draft):
    require(release["id"] == release_id and release["tag_name"] == TAG
            and release["target_commitish"] in (sha, "main") and release["draft"] is draft
            and not release["prerelease"], "Release identity/state mismatch")
    assets = release["assets"]
    require(len(assets) == len(NAMES) and {a["name"] for a in assets} == NAMES,
            "Released asset set mismatch")
    for asset in assets:
        expected = facts["assets"][asset["name"]]
        require(asset["state"] == "uploaded" and asset["size"] == expected["size"]
                and asset["digest"] == "sha256:" + expected["sha256"],
                "GitHub asset digest or size mismatch: " + asset["name"])



def wait_verified_draft(sha, release_id, facts):
    for attempt in range(12):
        release = api(f"repos/{REPO}/releases/{release_id}")
        require(release["id"] == release_id and release["tag_name"] == TAG
                and release["draft"] is True and not release["prerelease"],
                "Release identity changed while verifying uploads")
        assets = release["assets"]
        seen = {asset["name"] for asset in assets}
        require(len(seen) == len(assets) and seen <= NAMES,
                "Unexpected newly uploaded asset")
        for asset in assets:
            expected = facts["assets"][asset["name"]]
            require(asset["size"] == expected["size"], "Wrong uploaded asset size")
            require(not asset.get("digest") or asset["digest"] == "sha256:" + expected["sha256"],
                    "Wrong uploaded asset digest")
        if seen == NAMES and all(a.get("digest") and a["state"] == "uploaded" for a in assets):
            verify_draft(release, sha, release_id, facts, draft=True)
            return
        if attempt < 11:
            time.sleep(5)
    raise ValueError("GitHub did not report all seven uploaded digests")


def main():
    sha = os.environ["GITHUB_SHA"]
    run_id = os.environ["GITHUB_RUN_ID"]
    # Check exact environment and Git identity, not only workflow expression inputs.
    require(os.environ["GITHUB_REPOSITORY"] == REPO
            and os.environ["GITHUB_EVENT_NAME"] == "create"
            and os.environ["GITHUB_REF_TYPE"] == "branch"
            and os.environ["GITHUB_REF_NAME"] == BRANCH
            and re.fullmatch(r"[a-f0-9]{40}", sha)
            and subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip() == sha,
            "Unauthorized source for automatic release")
    current_source(sha)
    require(not tag_refs() and not existing_releases(),
            "The version tag or a release already exists; refusing overwrite")
    ci_id = exact_main_ci(sha)
    with tempfile.TemporaryDirectory() as td:
        work = Path(td)
        archive = work / "final.zip"
        artifact = acquire_artifact(archive, sha, run_id, os.environ["FINAL_ARTIFACT_ID"],
                                    os.environ["FINAL_ARTIFACT_DIGEST"])
        output = work / "audited"
        facts = verify_artifact(archive, output, artifact["size_in_bytes"], artifact["digest"])
        def validate_provenance():
            current_source(sha)
            require(exact_main_ci(sha, wait=False) == ci_id, "Main CI changed since audit")
        publish_audited(output, facts, artifact, sha, ci_id, run_id, validate_provenance)


def publish_audited(output, facts, artifact, sha, ci_id, run_id, validate_provenance,
                    recovery_evidence=None):
    """Only called with checked assets and a strict source/provenance validator."""
    require(not tag_refs() and not existing_releases(), "Existing release/tag; refusing overwrite")
    changelog = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
    notes = re.search(r"^## 0\.6\.5[^\n]*\n(.*?)(?=^## )", changelog, re.M | re.S)
    require(notes is not None, "Missing exact release changelog")
    facts.update(source=sha, ci_run_id=ci_id, release_run_id=run_id,
                 artifact_id=artifact["id"], artifact_sha256=digest_value(artifact["digest"]))
    body = notes.group(1).strip() + ("\n\nVerified source: `%s`\n"
            "- [Main CI](https://github.com/%s/actions/runs/%s)\n"
            "- [Publication build](https://github.com/%s/actions/runs/%s)\n"
            "- Pack schema 1: English `%s`, Simplified Chinese `%s`\n"
            "- Final artifact SHA-256: `%s`\n"
            "- Seven root assets and %d Windows payload hashes independently checked.\n"
            % (sha, REPO, ci_id, REPO, run_id, facts["abis"]["en"], facts["abis"]["zh"],
               facts["artifact_sha256"], facts["windows_payload_count"]))
    if recovery_evidence:
        facts.update(recovery_evidence)
        body += ("- Verified recovery audit [run %s](https://github.com/%s/actions/runs/%s),"
                 " validating the original untouched artifact; verifier commit `%s`.\n"
                 % (facts["recovery_run_id"], REPO, facts["recovery_run_id"], facts["recovery_source"]))
    # Verify again before any release write. Creating the new exact-SHA tag
    # is atomic; if it or a release exists, stop rather than overwrite.
    validate_provenance()
    require(not tag_refs() and not existing_releases(), "Existing release/tag; refusing overwrite")
    tag = api(f"repos/{REPO}/git/refs", "--method", "POST", "-f", "ref=refs/tags/" + TAG,
              "-f", "sha=" + sha)
    require(tag["ref"] == "refs/tags/" + TAG and tag["object"]["sha"] == sha,
            "Tag did not bind to verified commit")
    releases = existing_releases()
    require(not releases, "Release unexpectedly created during preflight")
    # Create a draft via REST with exact target_commitish and upload only
    # the audited files to this new tag. No clobber or destructive retry.
    draft = api(f"repos/{REPO}/releases", "--method", "POST", "-f", "tag_name=" + TAG,
                "-f", "target_commitish=" + sha, "-f", "name=Emerald 3DS " + TAG,
                "-f", "body=" + body, "-F", "draft=true", "-F", "prerelease=false")
    release_id = draft["id"]
    require(draft["draft"] and draft["tag_name"] == TAG and not draft["assets"],
            "Unexpected newly created draft")
    gh("release", "upload", TAG, *[str(output / name) for name in sorted(NAMES)],
       "--repo", REPO)
    wait_verified_draft(sha, release_id, facts)
    validate_provenance()
    refs = tag_refs()
    require(len(refs) == 1 and refs[0]["object"]["type"] == "commit"
            and refs[0]["object"]["sha"] == sha, "Tag changed before publish")
    api(f"repos/{REPO}/releases/{release_id}", "--method", "PATCH",
        "-F", "draft=false", "-f", "make_latest=true")
    release = api(f"repos/{REPO}/releases/{release_id}")
    verify_draft(release, sha, release_id, facts, draft=False)
    refs = tag_refs()
    require(len(refs) == 1 and refs[0]["object"]["sha"] == sha,
            "Published tag mismatch")
    require(api(f"repos/{REPO}/releases/latest")["id"] == release_id,
            "Published release is not latest")
    facts["release_id"] = release_id
    facts["release_url"] = release["html_url"]
    evidence = json.dumps(facts, ensure_ascii=False, indent=2, sort_keys=True)
    print(evidence)
    if "GITHUB_STEP_SUMMARY" in os.environ:
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a", encoding="utf-8") as summary:
            summary.write("## Verified publication\n\n```json\n" + evidence + "\n```\n")


if __name__ == "__main__":
    main()
