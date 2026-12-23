#!/usr/bin/env python3
"""将五代（黑/白）动态战斗精灵转换为 3DS 外部二进制包 (.g5s)。

输入支持：
  - 动态 GIF / APNG / WebP（自动读取每帧延时的 duration，毫秒）；
  - 水平或网格拼合的 Sprite Sheet PNG（通过 --frame-size WxH 切分）；
  - 包含单帧 PNG 序列的目录；
  - 批量目录转换（自动识别常见命名或标准命名）。

输出格式（Magic "G5S1"，小端序）：
  - 24 字节文件头（固定 128x128 画布，8bpp 索引色，含 baseline_y 与总时长）
  - palette_colors * 2 字节预转换 PICA200 RGBA5551 调色板（索引 0 恒为 0x0000 透明）
  - frame_count * 12 字节帧目录表（offset, packed_size, frame_delays_ms, codec）
  - 逐帧像素流（0=RAW, 1=RLE, 2=LZ4 raw block，自动选择最小体积）

输出路径强制遵循百位分桶与 4 位补零（与 3ds_gen5_sprite.h 严格一致）：
  {bucket:04d}/{species_id:04d}_{form_id:02d}_{front|back}_{normal|shiny}.g5s
  其中 bucket = (species_id // 100) * 100（例如 0000/、0100/、0200/…1000/），支持 1..9999 号图鉴。

使用示例：
  python 3ds_port/scripts/gen_gen5_sprites.py \\
      --input pikachu.gif --species 25 --form 0 --side front --variant normal \\
      --out-dir sdmc_gen5_sprites

  python 3ds_port/scripts/gen_gen5_sprites.py \\
      --input-dir raw_bw_sprites --out-dir sdmc_gen5_sprites --max-species 386 --codec auto
"""

from __future__ import annotations

import argparse
from concurrent.futures import ProcessPoolExecutor
import os
import re
import struct
import sys
from pathlib import Path
from PIL import Image, ImageSequence

MAGIC = b"G5S1"
VERSION = 1
CANVAS_W = 128
CANVAS_H = 128
MAX_FRAMES = 256
MAX_COLORS = 256
MAX_SPECIES = 9999
DEFAULT_BASELINE_Y = 120
DEFAULT_DELAY_MS = 50
ALPHA_THRESHOLD = 128

FLAG_BACK = 1 << 0
FLAG_SHINY = 1 << 1
FLAG_FEMALE = 1 << 2

CODEC_RAW = 0
CODEC_RLE = 1
CODEC_LZ4 = 2
CODEC_NAMES = {"raw": CODEC_RAW, "rle": CODEC_RLE, "lz4": CODEC_LZ4}

# 常见野生五代/全世代精灵图包命名规则：
#   1) 标准格式: 0025_00_front_normal.gif / 1025_00_back_shiny.png（兼容旧 3 位名）
#   2) 数字+后缀: 025.gif / 201-a.gif / 201-exclamation.gif / 386-attack.gif / 716-active.gif
#   3) PokeAPI 扩展形态 ID: 10001..10003 (代欧奇希斯 1..3), 10013..10015 (飘浮泡泡 1..3)
STANDARD_STEM_RE = re.compile(
    r"^(\d{1,4})_(\d{1,2})_(front|back)_(normal|shiny)$", re.IGNORECASE
)
NUMERIC_STEM_RE = re.compile(r"^(\d{1,5})(?:[-_]([a-z0-9-]+))?$", re.IGNORECASE)

# PokeAPI 10001+ 扩展数字 ID 到 (species_id, form_id) 的配置表（便于后续扩展 4~9 代 Mega/地区形态）
POKEAPI_EXTENDED_FORMS: dict[int, tuple[int, int]] = {
    # 代欧奇希斯（386）
    10001: (386, 1),  # 攻击形态
    10002: (386, 2),  # 防御形态
    10003: (386, 3),  # 速度形态
    # 飘浮泡泡（351）
    10013: (351, 1),  # 太阳形态
    10014: (351, 2),  # 雨水形态
    10015: (351, 3),  # 雪云形态
}

UNOWN_FORM_NAMES: dict[str, int] = {
    **{chr(ord("a") + i): i for i in range(26)},
    "exclamation": 26,
    "em": 26,
    "question": 27,
    "qm": 27,
}

CASTFORM_FORM_NAMES: dict[str, int] = {
    "normal": 0, "base": 0,
    "sunny": 1, "sun": 1,
    "rainy": 2, "rain": 2,
    "snowy": 3, "snow": 3, "hail": 3,
}

DEOXYS_FORM_NAMES: dict[str, int] = {
    "normal": 0, "base": 0,
    "attack": 1,
    "defense": 2, "defence": 2,
    "speed": 3,
}

XERNEAS_FORM_NAMES: dict[str, int] = {
    "active": 0, "neutral": 0,
}

# 按全国图鉴编号配置命名后缀到 form_id 的映射表（统一查表，避免硬编码分支）
SPECIES_SUFFIX_FORMS: dict[int, dict[str, int]] = {
    201: UNOWN_FORM_NAMES,
    351: CASTFORM_FORM_NAMES,
    386: DEOXYS_FORM_NAMES,
    716: XERNEAS_FORM_NAMES,
}

GENERIC_BASE_FORM_NAMES: dict[str, int] = {
    "normal": 0, "base": 0, "ordinary": 0, "f": 0,
}


def rgba_to_pica_rgba5551(r: int, g: int, b: int) -> int:
    """将 8-bit RGB 转为 PICA200 原生 RGBA5551（A=1），与 CtrVideo_RGBA5551 一致。"""
    return ((r >> 3) << 11) | ((g >> 3) << 6) | ((b >> 3) << 1) | 1


def compress_rle(data: bytes) -> bytes:
    """PackBits 风格字节游程编码：hdr < 0x80 表示字面量，hdr >= 0x80 表示重复。"""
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


def compress_lz4_block(data: bytes) -> bytes:
    """标准纯 Python LZ4 raw block 编码器（与 3ds_gen5_sprite_decode.c 严格匹配）。"""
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
    table_size = 1 << hash_bits
    head = [-1] * table_size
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
        while pos + match_len + 64 <= match_limit and data[ref + match_len:ref + match_len + 64] == data[pos + match_len:pos + match_len + 64]:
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


def encode_frame_payload(indices: bytes, codec_mode: str) -> tuple[int, bytes]:
    if codec_mode == "raw":
        return CODEC_RAW, indices
    if codec_mode == "rle":
        return CODEC_RLE, compress_rle(indices)
    if codec_mode == "lz4":
        return CODEC_LZ4, compress_lz4_block(indices)

    candidates = [
        (CODEC_RLE, compress_rle(indices)),
        (CODEC_LZ4, compress_lz4_block(indices)),
        (CODEC_RAW, indices),
    ]
    best_codec, best_blob = min(candidates, key=lambda item: len(item[1]))
    return best_codec, best_blob


def _normalize_delay_ms(raw_delay: object, default_delay_ms: int) -> int:
    """对缺失或异常过短（<=10ms）的 GIF 帧延时提供兜底，避免实机高速鬼畜闪烁。"""
    fallback = default_delay_ms if default_delay_ms > 10 else DEFAULT_DELAY_MS
    if raw_delay is None:
        return fallback
    delay = int(raw_delay)
    return fallback if delay <= 10 else delay


def load_source_frames(
    source: Path,
    default_delay_ms: int,
    frame_size: tuple[int, int] | None = None,
) -> list[tuple[Image.Image, int]]:
    """读取 GIF/APNG/WebP 动图、Sprite Sheet 或图片目录为 [(RGBA Image, delay_ms), ...]。"""
    frames: list[tuple[Image.Image, int]] = []
    if source.is_dir():
        files = sorted(
            p for p in source.iterdir()
            if p.is_file() and p.suffix.lower() in {".png", ".gif", ".webp", ".bmp"}
        )
        if not files:
            raise ValueError(f"目录中没有可用帧图片: {source}")
        for p in files:
            with Image.open(p) as im:
                delay = _normalize_delay_ms(im.info.get("duration"), default_delay_ms)
                frames.append((im.convert("RGBA"), delay))
        return frames

    with Image.open(source) as im:
        n_frames = getattr(im, "n_frames", 1)
        if n_frames > 1:
            for fr in ImageSequence.Iterator(im):
                raw_dur = fr.info.get("duration")
                if raw_dur is None:
                    raw_dur = im.info.get("duration")
                delay = _normalize_delay_ms(raw_dur, default_delay_ms)
                frames.append((fr.convert("RGBA"), delay))
        elif frame_size is not None:
            fw, fh = frame_size
            rgba = im.convert("RGBA")
            w, h = rgba.size
            if fw <= 0 or fh <= 0 or w < fw or h < fh or w % fw != 0 or h % fh != 0:
                raise ValueError(f"Sprite sheet 尺寸 {w}x{h} 无法按 {fw}x{fh} 整除切分: {source}")
            for row in range(0, h, fh):
                for col in range(0, w, fw):
                    tile = rgba.crop((col, row, col + fw, row + fh))
                    frames.append((tile, _normalize_delay_ms(None, default_delay_ms)))
        else:
            delay = _normalize_delay_ms(im.info.get("duration"), default_delay_ms)
            frames.append((im.convert("RGBA"), delay))
    return frames


def compact_frames_to_max(
    raw_frames: list[tuple[Image.Image, int]],
    max_frames: int = MAX_FRAMES,
) -> list[tuple[Image.Image, int]]:
    """当源动画超过 MAX_FRAMES（256 帧）时均匀抽帧，并将被合并帧的延时累加至保留帧，保证总时长不变。"""
    n = len(raw_frames)
    if n <= max_frames:
        return raw_frames
    compacted: list[tuple[Image.Image, int]] = []
    cur_bucket = -1
    cur_img: Image.Image | None = None
    cur_delay = 0
    for i, (im, delay) in enumerate(raw_frames):
        bucket = (i * max_frames) // n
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
    alpha = im.getchannel("A")
    # 仅把 alpha >= ALPHA_THRESHOLD 的像素视为不透明实体，保持和量化阶段一致
    mask = alpha.point(lambda a: 255 if a >= ALPHA_THRESHOLD else 0)
    return mask.getbbox()


def align_frames_to_canvas(
    raw_frames: list[tuple[Image.Image, int]],
    baseline_y: int = DEFAULT_BASELINE_Y,
    fit: bool = True,
) -> list[tuple[Image.Image, int]]:
    """计算全帧联合包围盒并将脚底对齐到 128x128 画布的 baseline_y。"""
    if not (1 <= baseline_y <= CANVAS_H):
        raise ValueError(f"baseline_y 必须在 1..{CANVAS_H} 之间，当前为 {baseline_y}")
    raw_frames = compact_frames_to_max(raw_frames, MAX_FRAMES)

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

    scaled_frames = raw_frames
    if fit and (union_w > CANVAS_W or union_h > CANVAS_H):
        scale = min(CANVAS_W / union_w, CANVAS_H / union_h)
        new_w = max(1, int(raw_frames[0][0].width * scale))
        new_h = max(1, int(raw_frames[0][0].height * scale))
        scaled_frames = [
            (im.resize((new_w, new_h), Image.Resampling.NEAREST), delay)
            for im, delay in raw_frames
        ]
        bboxes = [_opaque_bbox(im) for im, _ in scaled_frames]
        non_empty = [b for b in bboxes if b is not None]
        u_min_x = min(b[0] for b in non_empty)
        u_min_y = min(b[1] for b in non_empty)
        u_max_x = max(b[2] for b in non_empty)
        u_max_y = max(b[3] for b in non_empty)

    anchor_bbox = bboxes[0] if bboxes[0] is not None else non_empty[0]
    anchor_bottom = anchor_bbox[3]

    # 水平居中放在 64 处，脚底（第 0 帧下缘）落在 baseline_y；再微调防止任一帧越出 [0, 128)
    dx = (CANVAS_W // 2) - ((u_min_x + u_max_x) // 2)
    dy = baseline_y - anchor_bottom

    if u_min_x + dx < 0:
        dx = -u_min_x
    if u_max_x + dx > CANVAS_W:
        dx = CANVAS_W - u_max_x
    if u_min_y + dy < 0:
        dy = -u_min_y
    if u_max_y + dy > CANVAS_H:
        dy = CANVAS_H - u_max_y

    aligned: list[tuple[Image.Image, int]] = []
    for im, delay in scaled_frames:
        canvas = Image.new("RGBA", (CANVAS_W, CANVAS_H), (0, 0, 0, 0))
        canvas.paste(im, (dx, dy))
        aligned.append((canvas, delay))
    return aligned


_ZERO_129 = b"\x00" * 129


def _image_pixels(im: Image.Image) -> list:
    getter = getattr(im, "get_flattened_data", None)
    if callable(getter):
        return list(getter())
    return list(im.getdata())


def quantize_aligned_frames(
    aligned_frames: list[tuple[Image.Image, int]],
) -> tuple[list[int], list[bytes]]:
    """将全部 128x128 帧量化为统一 8bpp 索引流与 PICA200 RGBA5551 调色板（索引 0 透明）。"""
    unique_rgb555: dict[int, int] = {}
    all_raw = [im.tobytes("raw", "RGBA") for im, _ in aligned_frames]

    exceeds = False
    for raw in all_raw:
        alphas = raw[3::4]
        for off, a in enumerate(alphas):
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
        palette_rgba5551 = [0] * (len(unique_rgb555) + 1)
        for key, idx in unique_rgb555.items():
            r5 = (key >> 10) & 31
            g5 = (key >> 5) & 31
            b5 = key & 31
            palette_rgba5551[idx] = (r5 << 11) | (g5 << 6) | (b5 << 1) | 1
        indexed_frames = []
        for raw in all_raw:
            buf = bytearray(CANVAS_W * CANVAS_H)
            alphas = raw[3::4]
            for off, a in enumerate(alphas):
                if a >= ALPHA_THRESHOLD:
                    p = off * 4
                    key = ((raw[p] >> 3) << 10) | ((raw[p + 1] >> 3) << 5) | (raw[p + 2] >> 3)
                    buf[off] = unique_rgb555[key]
            indexed_frames.append(bytes(buf))
        return palette_rgba5551, indexed_frames

    # 超过 255 色时将不透明像素堆叠后用 Pillow 中位切分统一量化到 255 色
    opaque_pixels: list[tuple[int, int, int]] = []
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

    used_count = (max(q_indices) + 1) if q_indices else 0
    palette_rgba5551 = [0] * (used_count + 1)
    for ci in range(used_count):
        r, g, b = raw_pal[ci * 3], raw_pal[ci * 3 + 1], raw_pal[ci * 3 + 2]
        palette_rgba5551[ci + 1] = rgba_to_pica_rgba5551(r, g, b)

    indexed_frames = []
    cursor = 0
    for raw in all_raw:
        buf = bytearray(CANVAS_W * CANVAS_H)
        for off, a in enumerate(raw[3::4]):
            if a >= ALPHA_THRESHOLD:
                buf[off] = q_indices[cursor] + 1
                cursor += 1
        indexed_frames.append(bytes(buf))
    return palette_rgba5551, indexed_frames


def build_g5s_bytes(
    raw_frames: list[tuple[Image.Image, int]],
    species_id: int,
    form_id: int,
    side: str,
    variant: str,
    baseline_y: int = DEFAULT_BASELINE_Y,
    codec_mode: str = "auto",
    fit: bool = True,
) -> bytes:
    """将帧列表打包为完整 .g5s 二进制字节流。"""
    if not (1 <= species_id <= MAX_SPECIES):
        raise ValueError(f"species_id 必须在 1..{MAX_SPECIES} 之间，当前为 {species_id}")
    if not (0 <= form_id <= 99):
        raise ValueError(f"form_id 必须在 0..99 之间，当前为 {form_id}")
    if side not in ("front", "back"):
        raise ValueError(f"无效 side: {side}")
    if variant not in ("normal", "shiny"):
        raise ValueError(f"无效 variant: {variant}")

    aligned = align_frames_to_canvas(raw_frames, baseline_y=baseline_y, fit=fit)
    palette, indexed_frames = quantize_aligned_frames(aligned)
    frame_count = len(aligned)
    palette_colors = len(palette)
    if palette_colors == 0 or palette_colors > MAX_COLORS:
        raise ValueError(f"调色板颜色数越界: {palette_colors}")

    flags = (FLAG_BACK if side == "back" else 0) | (FLAG_SHINY if variant == "shiny" else 0)
    delays = [delay for _, delay in aligned]
    total_duration_ms = sum(delays)

    encoded: list[tuple[int, bytes, int]] = []
    for idx_bytes, delay in zip(indexed_frames, delays):
        codec, blob = encode_frame_payload(idx_bytes, codec_mode)
        encoded.append((codec, blob, min(0xFFFF, max(1, delay))))

    header_bytes = 24
    palette_bytes = palette_colors * 2
    table_bytes = frame_count * 12
    data_offset = header_bytes + palette_bytes + table_bytes

    out = bytearray()
    out.extend(
        struct.pack(
            "<4sHHHHBBHHBBI",
            MAGIC,
            VERSION,
            CANVAS_W,
            CANVAS_H,
            frame_count,
            8,
            flags,
            palette_colors,
            species_id,
            form_id,
            baseline_y,
            total_duration_ms,
        )
    )
    for color in palette:
        out.extend(struct.pack("<H", color))

    cur_off = data_offset
    for codec, blob, delay in encoded:
        out.extend(struct.pack("<IIHBB", cur_off, len(blob), delay, codec, 0))
        cur_off += len(blob)

    for _, blob, _ in encoded:
        out.extend(blob)
    return bytes(out)


def bucket_dir_name(species_id: int) -> str:
    return f"{(species_id // 100) * 100:04d}"


def output_filename(species_id: int, form_id: int, side: str, variant: str) -> str:
    return f"{species_id:04d}_{form_id:02d}_{side}_{variant}.g5s"


def output_relpath(species_id: int, form_id: int, side: str, variant: str) -> Path:
    return Path(bucket_dir_name(species_id)) / output_filename(species_id, form_id, side, variant)


def _canonical_priority(path: Path) -> int:
    """区分标准名/纯数字名（0）与后缀别名（1，如 201-a、386-normal、716-active）。"""
    stem = path.stem
    if STANDARD_STEM_RE.match(stem):
        return 0
    m = NUMERIC_STEM_RE.match(stem)
    return 0 if (m and m.group(2) is None) else 1


def infer_metadata_from_path(
    path: Path,
    root: Path,
    max_species: int | None = None,
) -> tuple[int, int, str, str] | None:
    """从输入文件路径推断 (species_id, form_id, side, variant)，自动过滤雌性与超上限图鉴。"""
    rel_parts = [p.lower() for p in path.relative_to(root).parts[:-1]]
    if "female" in rel_parts:
        return None

    limit = MAX_SPECIES if max_species is None else min(MAX_SPECIES, max_species)
    stem = path.stem
    m = STANDARD_STEM_RE.match(stem)
    if m:
        species_id = int(m.group(1))
        form_id = int(m.group(2))
        if species_id <= 0 or species_id > limit or form_id > 99:
            return None
        return species_id, form_id, m.group(3).lower(), m.group(4).lower()

    m = NUMERIC_STEM_RE.match(stem)
    if not m:
        return None
    raw_num = int(m.group(1))
    suffix = m.group(2)
    side = "back" if "back" in rel_parts else "front"
    variant = "shiny" if "shiny" in rel_parts else "normal"

    if raw_num in POKEAPI_EXTENDED_FORMS:
        if suffix is not None:
            return None
        species_id, form_id = POKEAPI_EXTENDED_FORMS[raw_num]
        if species_id <= 0 or species_id > limit or form_id > 99:
            return None
        return species_id, form_id, side, variant

    if raw_num <= 0 or raw_num > limit:
        return None
    species_id = raw_num

    form_id = 0
    if suffix is not None:
        low = suffix.lower()
        species_forms = SPECIES_SUFFIX_FORMS.get(species_id)
        if low.isdigit():
            form_id = int(low)
        elif species_forms is not None and low in species_forms:
            form_id = species_forms[low]
        elif low in GENERIC_BASE_FORM_NAMES:
            form_id = GENERIC_BASE_FORM_NAMES[low]
        else:
            return None

    if form_id > 99:
        return None
    return species_id, form_id, side, variant


def inspect_g5s(path: Path) -> int:
    data = path.read_bytes()
    if len(data) < 24:
        print(f"错误: {path} 小于 24 字节文件头", file=sys.stderr)
        return 1
    (
        magic, version, width, height, frame_count, bpp, flags,
        palette_colors, species_id, form_id, baseline_y, total_ms,
    ) = struct.unpack_from("<4sHHHHBBHHBBI", data, 0)
    female_tag = " female" if (flags & FLAG_FEMALE) else ""
    print(
        f"{path.name}: magic={magic!r} v{version} {width}x{height} {bpp}bpp "
        f"frames={frame_count} colors={palette_colors} species={species_id:04d} "
        f"form={form_id:02d} side={'back' if flags & FLAG_BACK else 'front'} "
        f"variant={'shiny' if flags & FLAG_SHINY else 'normal'}{female_tag} "
        f"baseline_y={baseline_y} total={total_ms}ms size={len(data)}B"
    )
    table_off = 24 + palette_colors * 2
    for i in range(min(frame_count, 10)):
        off, packed, delay, codec, _ = struct.unpack_from("<IIHBB", data, table_off + i * 12)
        print(f"  frame[{i}]: offset={off} packed={packed} delay={delay}ms codec={codec}")
    if frame_count > 10:
        print(f"  ... ({frame_count - 10} more frames)")
    return 0


def parse_frame_size(text: str | None) -> tuple[int, int] | None:
    if not text:
        return None
    m = re.match(r"^(\d+)x(\d+)$", text.strip(), re.IGNORECASE)
    if not m:
        raise argparse.ArgumentTypeError(f"--frame-size 格式应为 WxH，例如 96x96，当前为 {text!r}")
    return int(m.group(1)), int(m.group(2))


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Convert Gen 5 animated battle sprites into .g5s files.")
    ap.add_argument("--input", type=Path, help="单个输入文件（GIF/APNG/WebP/PNG）或帧图片目录")
    ap.add_argument("--input-dir", type=Path, help="批量转换源目录")
    ap.add_argument("--out-dir", type=Path, help="输出目录（如 sdmc:/3ds/emerald3ds/gen5_sprites 对应拷贝目录）")
    ap.add_argument("--output", type=Path, help="单文件模式下的显式输出路径")
    ap.add_argument("--species", type=int, help="全国图鉴编号 1..9999（单文件模式必填）")
    ap.add_argument("--form", type=int, default=0, help="形态编号 0..99（默认 0）")
    ap.add_argument("--side", choices=["front", "back"], default="front", help="正面或背面")
    ap.add_argument("--variant", choices=["normal", "shiny"], default="normal", help="普通或闪光")
    ap.add_argument("--baseline-y", type=int, default=DEFAULT_BASELINE_Y, help="128x128 画布脚底基线 Y（默认 120）")
    ap.add_argument("--delay-ms", type=int, default=DEFAULT_DELAY_MS, help="静态帧回退延时毫秒（默认 50）")
    ap.add_argument("--frame-size", type=parse_frame_size, help="Sprite sheet 单帧宽高 WxH")
    ap.add_argument("--codec", choices=["auto", "raw", "rle", "lz4"], default="auto", help="帧压缩方式（默认 auto）")
    ap.add_argument("--no-fit", action="store_true", help="禁止对超过 128x128 的大图执行 NEAREST 缩放适配")
    ap.add_argument("--max-species", type=int, help="批量模式下限制最大全国图鉴编号（例如绿宝石设 386，全图鉴设 1025）")
    ap.add_argument("--jobs", type=int, default=min(16, os.cpu_count() or 1), help="批量模式并发进程数")
    ap.add_argument("--inspect", type=Path, help="打印现有 .g5s 文件头与帧摘要并退出")
    args = ap.parse_args(argv)

    if args.inspect:
        return inspect_g5s(args.inspect)

    if args.max_species is not None and not (1 <= args.max_species <= MAX_SPECIES):
        ap.error(f"--max-species 必须在 1..{MAX_SPECIES} 之间")

    if args.input and args.input_dir:
        ap.error("--input 与 --input-dir 不能同时指定")
    if not args.input and not args.input_dir:
        ap.error("请指定 --input、--input-dir 或 --inspect")

    fit = not args.no_fit

    if args.input:
        if args.species is None:
            ap.error("--input 单文件模式必须同时指定 --species（全国图鉴编号）")
        frames = load_source_frames(args.input, args.delay_ms, args.frame_size)
        blob = build_g5s_bytes(
            frames, args.species, args.form, args.side, args.variant,
            baseline_y=args.baseline_y, codec_mode=args.codec, fit=fit,
        )
        if args.output:
            dest = args.output
        elif args.out_dir:
            dest = args.out_dir / output_relpath(args.species, args.form, args.side, args.variant)
        else:
            ap.error("单文件模式请指定 --output 或 --out-dir")
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(blob)
        print(f"gen_gen5_sprites: wrote {dest} ({len(blob)} bytes, {len(frames)} frames)")
        return 0

    if not args.out_dir:
        ap.error("--input-dir 批量模式必须指定 --out-dir")
    args.out_dir.mkdir(parents=True, exist_ok=True)
    selected: dict[Path, tuple[int, Path, tuple[int, int, str, str]]] = {}
    skipped = 0
    for src in sorted(args.input_dir.rglob("*")):
        if not src.is_file() or src.suffix.lower() not in {".gif", ".png", ".webp"}:
            continue
        meta = infer_metadata_from_path(src, args.input_dir, max_species=args.max_species)
        if meta is None:
            skipped += 1
            continue
        species_id, form_id, side, variant = meta
        dest = args.out_dir / output_relpath(species_id, form_id, side, variant)
        prio = _canonical_priority(src)
        prev = selected.get(dest)
        if prev is None or prio < prev[0]:
            selected[dest] = (prio, src, meta)

    tasks: list[tuple[Path, Path, int, int, str, str, int, int, tuple[int, int] | None, str, bool]] = []
    bucket_dirs: set[Path] = set()
    for dest in sorted(selected):
        _, src, (species_id, form_id, side, variant) = selected[dest]
        bucket_dirs.add(dest.parent)
        tasks.append((
            src, dest, species_id, form_id, side, variant,
            args.delay_ms, args.baseline_y, args.frame_size, args.codec, fit,
        ))
    for d in sorted(bucket_dirs):
        d.mkdir(parents=True, exist_ok=True)

    if args.jobs > 1 and len(tasks) >= 16:
        with ProcessPoolExecutor(max_workers=args.jobs) as pool:
            for _ in pool.map(_convert_task, tasks, chunksize=8):
                pass
    else:
        for task in tasks:
            _convert_task(task)
    converted = len(tasks)
    print(f"gen_gen5_sprites: converted {converted} files, skipped {skipped} unrecognized files")
    return 0


def _convert_task(
    task: tuple[Path, Path, int, int, str, str, int, int, tuple[int, int] | None, str, bool],
) -> None:
    src, dest, species_id, form_id, side, variant, delay_ms, baseline_y, frame_size, codec, fit = task
    frames = load_source_frames(src, delay_ms, frame_size)
    blob = build_g5s_bytes(
        frames, species_id, form_id, side, variant,
        baseline_y=baseline_y, codec_mode=codec, fit=fit,
    )
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_bytes(blob)


if __name__ == "__main__":
    sys.exit(main())
