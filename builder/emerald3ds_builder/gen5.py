"""Gen 5 animated battle sprites: fetched from PokeAPI/sprites and converted to .g5s.

Like followers.py, the sprites never ship with the repository: the builder
fetches them from PokeAPI/sprites at the commit pinned by gen5_sources.py,
checks each file's size and SHA-256 against it, converts each animated GIF to
the 3DS-native G5S1 binary format, and places the result into the optional
gen5_sprites/ section of emerald3ds.pak.

The section is optional (staging.py, OPTIONAL_PATTERNS): it goes into the pack
but not into the engine ABI, so offline builds still produce a valid pack and
the console falls back to the original 2D sprites for any missing species.

Run as a script for a development RomFS or local staging:
    python gen5.py --sources DIR --out ROMFS_DIR
"""

from __future__ import annotations

import io
import os
import struct
import sys
import threading
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor, as_completed
from pathlib import Path

from PIL import Image, ImageSequence

try:
    from . import followers
except ImportError:  # run as a script
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import followers

PREFIX = "gen5_sprites/"
MAGIC = b"G5S1"
VERSION = 1
CONVERTER_CACHE_TAG = "g5s_v1"
CANVAS_W = 128
CANVAS_H = 128
MAX_FRAMES = 256
MAX_COLORS = 256
DEFAULT_BASELINE_Y = 120
DEFAULT_DELAY_MS = 50
ALPHA_THRESHOLD = 128

FLAG_BACK = 1 << 0
FLAG_SHINY = 1 << 1

CODEC_RAW = 0
CODEC_RLE = 1
CODEC_LZ4 = 2

VARIANTS = ("normal", "shiny")
_ZERO_129 = b"\x00" * 129


class Gen5Error(Exception):
    pass


def load_sources() -> dict:
    try:
        from .gen5_sources import SOURCES
    except ImportError:  # run as a script
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from gen5_sources import SOURCES
    return SOURCES


def sprite_files(sources: dict, variants=VARIANTS) -> list[dict]:
    allowed = set(variants)
    return [f for f in sources["files"] if f.get("rel") and f.get("variant") in allowed]


def pack_paths(sources: dict | None = None) -> list[str]:
    """Every path the optional gen5_sprites/ section can hold."""
    sources = sources or load_sources()
    return [f["rel"] for f in sources["files"] if f.get("rel")] + [PREFIX + "sources.txt"]


def _rgba_to_pica_rgba5551(r: int, g: int, b: int) -> int:
    return ((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | 1


def _compress_rle(data: bytes) -> bytes:
    n = len(data)
    out = bytearray()
    i = 0
    lit_start = 0

    def flush_literals(end: int) -> None:
        pos = lit_start
        while pos < end:
            chunk = min(128, end - pos)
            out.append(chunk - 1)
            out.extend(data[pos:pos + chunk])
            pos += chunk

    while i < n:
        val = data[i]
        if val == 0 and i + 129 <= n and data[i:i + 129] == _ZERO_129:
            if i > lit_start:
                flush_literals(i)
            out.append(0x80 + (129 - 2))
            out.append(0)
            i += 129
            lit_start = i
            continue
        run = 1
        while i + run < n and run < 129 and data[i + run] == val:
            run += 1
        if run >= 3:
            if i > lit_start:
                flush_literals(i)
            out.append(0x80 + (run - 2))
            out.append(val)
            i += run
            lit_start = i
        else:
            i += 1
            if i - lit_start >= 128:
                flush_literals(i)
                lit_start = i
    if lit_start < n:
        flush_literals(n)
    return bytes(out)


def _write_lz4_length(out: bytearray, length: int) -> None:
    while length >= 255:
        out.append(255)
        length -= 255
    out.append(length)


def _compress_lz4_block(data: bytes) -> bytes:
    n = len(data)
    out = bytearray()

    def emit_literals(start: int, end: int) -> None:
        lit_len = end - start
        token_lit = 15 if lit_len >= 15 else lit_len
        out.append(token_lit << 4)
        if lit_len >= 15:
            _write_lz4_length(out, lit_len - 15)
        out.extend(data[start:end])

    if n < 13:
        emit_literals(0, n)
        return bytes(out)

    hash_bits = 12
    head = [-1] * (1 << hash_bits)
    anchor = 0
    pos = 0
    mf_limit = n - 12
    match_limit = n - 5

    while pos <= mf_limit:
        seq = struct.unpack_from("<I", data, pos)[0]
        h = ((seq * 2654435761) & 0xFFFFFFFF) >> (32 - hash_bits)
        ref = head[h]
        head[h] = pos
        offset = pos - ref
        if ref < 0 or offset <= 0 or offset > 65535 or data[ref:ref + 4] != data[pos:pos + 4]:
            pos += 1
            continue

        match_len = 4
        while (pos + match_len + 64 <= match_limit
               and data[ref + match_len:ref + match_len + 64] == data[pos + match_len:pos + match_len + 64]):
            match_len += 64
        while pos + match_len < match_limit and data[ref + match_len] == data[pos + match_len]:
            match_len += 1

        lit_len = pos - anchor
        token_lit = 15 if lit_len >= 15 else lit_len
        adj_match = match_len - 4
        token_match = 15 if adj_match >= 15 else adj_match
        out.append((token_lit << 4) | token_match)
        if lit_len >= 15:
            _write_lz4_length(out, lit_len - 15)
        if lit_len:
            out.extend(data[anchor:pos])
        out.extend(struct.pack("<H", offset))
        if adj_match >= 15:
            _write_lz4_length(out, adj_match - 15)

        pos += match_len
        anchor = pos
        if pos <= mf_limit:
            prev = pos - 2
            if prev > 0:
                pseq = struct.unpack_from("<I", data, prev)[0]
                ph = ((pseq * 2654435761) & 0xFFFFFFFF) >> (32 - hash_bits)
                head[ph] = prev

    if anchor <= n:
        emit_literals(anchor, n)
    return bytes(out)


def _encode_frame(indices: bytes) -> tuple[int, bytes]:
    candidates = (
        (CODEC_RLE, _compress_rle(indices)),
        (CODEC_LZ4, _compress_lz4_block(indices)),
        (CODEC_RAW, indices),
    )
    return min(candidates, key=lambda item: len(item[1]))


def _normalize_delay(raw_delay: object) -> int:
    if raw_delay is None:
        return DEFAULT_DELAY_MS
    delay = int(raw_delay)
    return DEFAULT_DELAY_MS if delay <= 10 else delay


def _compact_frames(raw_frames: list[tuple[Image.Image, int]]) -> list[tuple[Image.Image, int]]:
    n = len(raw_frames)
    if n <= MAX_FRAMES:
        return raw_frames
    compacted: list[tuple[Image.Image, int]] = []
    cur_bucket = -1
    cur_img: Image.Image | None = None
    cur_delay = 0
    for i, (im, delay) in enumerate(raw_frames):
        bucket = (i * MAX_FRAMES) // n
        if bucket != cur_bucket:
            if cur_img is not None:
                compacted.append((cur_img, cur_delay))
            cur_bucket = bucket
            cur_img = im
            cur_delay = delay
        else:
            cur_delay += delay
    if cur_img is not None:
        compacted.append((cur_img, cur_delay))
    return compacted


def _opaque_bbox(im: Image.Image) -> tuple[int, int, int, int] | None:
    mask = im.getchannel("A").point(lambda a: 255 if a >= ALPHA_THRESHOLD else 0)
    return mask.getbbox()


def _align_frames(raw_frames: list[tuple[Image.Image, int]],
                  baseline_y: int = DEFAULT_BASELINE_Y) -> list[tuple[Image.Image, int]]:
    raw_frames = _compact_frames(raw_frames)
    bboxes = [_opaque_bbox(im) for im, _ in raw_frames]
    non_empty = [b for b in bboxes if b is not None]
    if not non_empty:
        return [(Image.new("RGBA", (CANVAS_W, CANVAS_H), (0, 0, 0, 0)), d) for _, d in raw_frames]

    u_min_x = min(b[0] for b in non_empty)
    u_min_y = min(b[1] for b in non_empty)
    u_max_x = max(b[2] for b in non_empty)
    u_max_y = max(b[3] for b in non_empty)
    union_w = u_max_x - u_min_x
    union_h = u_max_y - u_min_y

    scaled = raw_frames
    if union_w > CANVAS_W or union_h > CANVAS_H:
        scale = min(CANVAS_W / union_w, CANVAS_H / union_h)
        new_w = max(1, int(raw_frames[0][0].width * scale))
        new_h = max(1, int(raw_frames[0][0].height * scale))
        scaled = [(im.resize((new_w, new_h), Image.Resampling.NEAREST), d) for im, d in raw_frames]
        bboxes = [_opaque_bbox(im) for im, _ in scaled]
        non_empty = [b for b in bboxes if b is not None]
        u_min_x = min(b[0] for b in non_empty)
        u_min_y = min(b[1] for b in non_empty)
        u_max_x = max(b[2] for b in non_empty)
        u_max_y = max(b[3] for b in non_empty)

    anchor_bbox = bboxes[0] if bboxes[0] is not None else non_empty[0]
    dx = (CANVAS_W // 2) - ((u_min_x + u_max_x) // 2)
    dy = baseline_y - anchor_bbox[3]
    if u_min_x + dx < 0:
        dx = -u_min_x
    if u_max_x + dx > CANVAS_W:
        dx = CANVAS_W - u_max_x
    if u_min_y + dy < 0:
        dy = -u_min_y
    if u_max_y + dy > CANVAS_H:
        dy = CANVAS_H - u_max_y

    aligned: list[tuple[Image.Image, int]] = []
    for im, delay in scaled:
        canvas = Image.new("RGBA", (CANVAS_W, CANVAS_H), (0, 0, 0, 0))
        canvas.paste(im, (dx, dy))
        aligned.append((canvas, delay))
    return aligned


def _image_pixels(im: Image.Image) -> list:
    getter = getattr(im, "get_flattened_data", None)
    return list(getter()) if callable(getter) else list(im.getdata())


def _quantize_frames(aligned: list[tuple[Image.Image, int]]) -> tuple[list[int], list[bytes]]:
    unique_rgb555: dict[int, int] = {}
    all_raw = [im.tobytes("raw", "RGBA") for im, _ in aligned]
    exceeds = False
    for raw in all_raw:
        for off, a in enumerate(raw[3::4]):
            if a < ALPHA_THRESHOLD:
                continue
            p = off * 4
            key = ((raw[p] >> 3) << 10) | ((raw[p + 1] >> 3) << 5) | (raw[p + 2] >> 3)
            if key not in unique_rgb555:
                if len(unique_rgb555) >= 255:
                    exceeds = True
                    break
                unique_rgb555[key] = len(unique_rgb555) + 1
        if exceeds:
            break

    if not exceeds:
        palette = [0] * (len(unique_rgb555) + 1)
        for key, idx in unique_rgb555.items():
            palette[idx] = (((key >> 10) & 31) << 11) | (((key >> 5) & 31) << 6) | ((key & 31) << 1) | 1
        indexed = []
        for raw in all_raw:
            buf = bytearray(CANVAS_W * CANVAS_H)
            for off, a in enumerate(raw[3::4]):
                if a >= ALPHA_THRESHOLD:
                    p = off * 4
                    key = ((raw[p] >> 3) << 10) | ((raw[p + 1] >> 3) << 5) | (raw[p + 2] >> 3)
                    buf[off] = unique_rgb555[key]
            indexed.append(bytes(buf))
        return palette, indexed

    opaque_pixels = []
    for raw in all_raw:
        for off, a in enumerate(raw[3::4]):
            if a >= ALPHA_THRESHOLD:
                p = off * 4
                opaque_pixels.append((raw[p] & 0xF8, raw[p + 1] & 0xF8, raw[p + 2] & 0xF8))
    strip = Image.new("RGB", (len(opaque_pixels), 1))
    strip.putdata(opaque_pixels)
    q_strip = strip.quantize(colors=255, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    raw_pal = q_strip.getpalette() or []
    q_indices = _image_pixels(q_strip)

    used = (max(q_indices) + 1) if q_indices else 0
    palette = [0] * (used + 1)
    for ci in range(used):
        palette[ci + 1] = _rgba_to_pica_rgba5551(raw_pal[ci * 3], raw_pal[ci * 3 + 1], raw_pal[ci * 3 + 2])

    indexed = []
    cursor = 0
    for raw in all_raw:
        buf = bytearray(CANVAS_W * CANVAS_H)
        for off, a in enumerate(raw[3::4]):
            if a >= ALPHA_THRESHOLD:
                buf[off] = q_indices[cursor] + 1
                cursor += 1
        indexed.append(bytes(buf))
    return palette, indexed


def convert_gif_bytes(data: bytes, species_id: int, form_id: int, side: str, variant: str,
                      baseline_y: int = DEFAULT_BASELINE_Y) -> bytes:
    """Convert raw animated GIF/WebP/PNG bytes in memory to a G5S1 binary blob."""
    frames: list[tuple[Image.Image, int]] = []
    with Image.open(io.BytesIO(data)) as im:
        n_frames = getattr(im, "n_frames", 1)
        if n_frames > 1:
            for fr in ImageSequence.Iterator(im):
                raw_dur = fr.info.get("duration")
                if raw_dur is None:
                    raw_dur = im.info.get("duration")
                frames.append((fr.convert("RGBA"), _normalize_delay(raw_dur)))
        else:
            frames.append((im.convert("RGBA"), _normalize_delay(im.info.get("duration"))))
    if not frames:
        raise Gen5Error("image has no frames")

    aligned = _align_frames(frames, baseline_y=baseline_y)
    palette, indexed = _quantize_frames(aligned)
    frame_count = len(aligned)
    palette_colors = len(palette)
    if palette_colors == 0 or palette_colors > MAX_COLORS:
        raise Gen5Error("palette size out of range: %d" % palette_colors)

    flags = (FLAG_BACK if side == "back" else 0) | (FLAG_SHINY if variant == "shiny" else 0)
    delays = [d for _, d in aligned]
    total_duration_ms = sum(delays)
    encoded = [(*_encode_frame(idx), min(0xFFFF, max(1, delay))) for idx, delay in zip(indexed, delays)]

    data_offset = 24 + palette_colors * 2 + frame_count * 12
    out = bytearray()
    out.extend(struct.pack(
        "<4sHHHHBBHHBBI",
        MAGIC, VERSION, CANVAS_W, CANVAS_H, frame_count, 8, flags,
        palette_colors, species_id, form_id, baseline_y, total_duration_ms,
    ))
    for color in palette:
        out.extend(struct.pack("<H", color))
    cur_off = data_offset
    for codec, blob, delay in encoded:
        out.extend(struct.pack("<IIHBB", cur_off, len(blob), delay, codec, 0))
        cur_off += len(blob)
    for _, blob, _ in encoded:
        out.extend(blob)
    return bytes(out)


class Gen5Fetcher(followers.Fetcher):
    """Fetcher that also accepts a direct PokeAPI/sprites checkout as a local root."""

    def get(self, entry: dict) -> bytes | None:
        for root in self.local:
            for candidate in (root / entry["source"] / entry["path"], root / entry["path"]):
                if candidate.is_file():
                    data = candidate.read_bytes()
                    if followers.check(entry, data):
                        return data
        return super().get(entry)


def default_fetcher() -> Gen5Fetcher:
    """Local copies first (EMERALD3DS_GEN5_DIR, private_assets/gen5_sprites),
    then the cache, then the network."""
    local = [Path(p) for p in os.environ.get("EMERALD3DS_GEN5_DIR", "").split(os.pathsep) if p]
    workspace = Path(__file__).resolve().parents[2] / "private_assets" / "gen5_sprites"
    if workspace.is_dir():
        local.append(workspace)
    return Gen5Fetcher(load_sources(), local, followers.default_cache())


def _converted_cache_path(cache: Path | None, entry: dict) -> Path | None:
    if cache is None:
        return None
    return cache / CONVERTER_CACHE_TAG / ("%s.g5s" % entry["sha256"])


def _write_cache_atomic(cache_path: Path, blob: bytes) -> None:
    tmp = cache_path.with_name("%s.%d.%d.tmp" % (cache_path.name, os.getpid(), threading.get_ident()))
    try:
        cache_path.parent.mkdir(parents=True, exist_ok=True)
        tmp.write_bytes(blob)
        tmp.replace(cache_path)
    except OSError:
        try:
            tmp.unlink(missing_ok=True)
        except OSError:
            pass


def _convert_task(entry: dict, raw: bytes, cache_path_str: str | None) -> tuple[dict, bytes | None]:
    """Top-level picklable worker for converting one sprite into G5S1 bytes."""
    try:
        blob = convert_gif_bytes(raw, entry["species"], entry["form"], entry["side"], entry["variant"])
    except Exception:  # noqa: BLE001
        return entry, None
    if cache_path_str is not None:
        _write_cache_atomic(Path(cache_path_str), blob)
    return entry, blob


def _resolve_convert_workers(pending_count: int, convert_workers: int | None) -> int:
    if pending_count <= 1:
        return 1
    if sys.platform == "emscripten":
        return 1
    if convert_workers is not None:
        return max(1, min(int(convert_workers), pending_count))
    if pending_count < 4:
        return 1
    cpus = os.cpu_count() or 1
    return 1 if cpus <= 1 else min(16, cpus, pending_count)


def build_section(fetcher: followers.Fetcher, progress=None,
                  variants=VARIANTS, convert_workers: int | None = None,
                  stats_progress=None) -> tuple[dict[str, bytes], dict]:
    """Build the optional gen5_sprites/ pack section.

    Returns (files_dict, summary) where summary has {sprites, cached, missing, downloaded}.
    Converted .g5s outputs are cached by source SHA-256 so repeated builds skip
    re-quantizing and re-compressing already-converted sprites. On desktop Python
    (outside Pyodide), CPU-bound GIF transcoding runs in a ProcessPoolExecutor
    to bypass the GIL.
    """
    sources = fetcher.sources
    entries = sprite_files(sources, variants=variants)
    total = len(entries)
    files: dict[str, bytes] = {}
    missing: list[str] = []
    cached_hits = 0
    converted_hits = 0
    done = 0

    def report_progress() -> None:
        if done % 25 != 0 and done != total:
            return
        if progress:
            progress(done / max(total, 1))
        if stats_progress:
            stats_progress({
                "done": done,
                "total": total,
                "cached": cached_hits,
                "downloaded": fetcher.downloaded,
                "converted": converted_hits,
            })

    def record(entry: dict, blob: bytes | None) -> None:
        nonlocal done, converted_hits
        done += 1
        if blob is None:
            missing.append(entry["rel"])
        else:
            files[entry["rel"]] = blob
            converted_hits += 1
        report_progress()

    pending: list[tuple[dict, Path | None]] = []
    for entry in entries:
        g5s_cache = _converted_cache_path(fetcher.cache, entry)
        if g5s_cache is not None and g5s_cache.is_file():
            try:
                blob = g5s_cache.read_bytes()
                if len(blob) >= 24 and blob[:4] == MAGIC:
                    files[entry["rel"]] = blob
                    cached_hits += 1
                    done += 1
                    report_progress()
                    continue
            except OSError:
                pass
        pending.append((entry, g5s_cache))

    def iter_fetched():
        if fetcher.workers > 1 and len(pending) > 1:
            with ThreadPoolExecutor(fetcher.workers) as fetch_pool:
                futs = {fetch_pool.submit(fetcher.get, entry): (entry, g5s_cache)
                        for entry, g5s_cache in pending}
                for fut in as_completed(futs):
                    entry, g5s_cache = futs[fut]
                    yield entry, g5s_cache, fut.result()
        else:
            for entry, g5s_cache in pending:
                yield entry, g5s_cache, fetcher.get(entry)

    proc_workers = _resolve_convert_workers(len(pending), convert_workers)
    if proc_workers > 1:
        proc_pool = None
        try:
            proc_pool = ProcessPoolExecutor(max_workers=proc_workers)
        except (OSError, PermissionError, NotImplementedError):
            proc_workers = 1
        if proc_pool is not None:
            with proc_pool:
                conv_futs = []
                for entry, g5s_cache, raw in iter_fetched():
                    if raw is None:
                        record(entry, None)
                    else:
                        cache_str = str(g5s_cache) if g5s_cache is not None else None
                        conv_futs.append(proc_pool.submit(_convert_task, entry, raw, cache_str))
                for fut in as_completed(conv_futs):
                    entry, blob = fut.result()
                    record(entry, blob)
    if proc_workers <= 1:
        for entry, g5s_cache, raw in iter_fetched():
            if raw is None:
                record(entry, None)
                continue
            cache_str = str(g5s_cache) if g5s_cache is not None else None
            _, blob = _convert_task(entry, raw, cache_str)
            record(entry, blob)

    missing.sort()
    if files:
        files[PREFIX + "sources.txt"] = "".join(
            "%s %s %s\n" % (name, s["repo"], s["commit"]) for name, s in sorted(sources["sources"].items())
        ).encode("ascii")

    return files, {
        "sprites": len(files) - (1 if files else 0),
        "cached": cached_hits,
        "missing": missing,
        "downloaded": fetcher.downloaded,
    }


def main(argv=None) -> int:
    import argparse
    ap = argparse.ArgumentParser(description="Fetch and convert Gen 5 battle sprites into a RomFS staging folder.")
    ap.add_argument("--sources", type=Path, action="append", default=[],
                    help="local PokeAPI/sprites checkout or cache root")
    ap.add_argument("--out", type=Path, required=True, help="target RomFS folder (gen5_sprites/ goes in it)")
    ap.add_argument("--variants", choices=["all", "normal"], default="all",
                    help="all (normal+shiny) or normal only")
    ap.add_argument("--jobs", type=int, default=None,
                    help="worker processes for GIF transcoding (default: auto, up to 16)")
    ap.add_argument("--offline", action="store_true", help="never use the network")
    args = ap.parse_args(argv)

    fetcher = default_fetcher()
    fetcher.local[:0] = args.sources
    fetcher.network = not args.offline
    variants = VARIANTS if args.variants == "all" else ("normal",)
    files, info = build_section(fetcher, variants=variants, convert_workers=args.jobs)
    for rel, data in files.items():
        path = args.out / rel
        if path.is_file() and path.read_bytes() == data:
            continue
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    print("gen5: %d sprites (%d cached, %d downloaded, %d missing)"
          % (info["sprites"], info["cached"], info["downloaded"], len(info["missing"])))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
