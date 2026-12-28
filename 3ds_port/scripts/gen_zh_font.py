#!/usr/bin/env python3
"""从开源像素 BDF 字库生成 Emerald 3DS 简体中文字库图集、页表头文件与 charmap 映射。

设计原则：
  - 基于 Fusion Pixel Font（SIL OFL-1.1，zh_Hans 简体规范字形）生成标准 4 色索引 PNG：
      * chinese_normal.png : 12px（标准/对话字体，字宽 12px，行高 15px）
      * chinese_small.png  : 10px（说明/图鉴/窄框小字，字宽 10px，行高 13px）
  - 兼容 pret/pokeemerald `gbagfx` `.latfont` 16x16 单元切片（每字 64 字节 = 4 个 8x8 2bpp tile）。
  - 双字节无冲突编码：
      * 高位前缀：LEAD_BYTES（20 个英文模式闲置槽位 `0x38..0x4B`，不占欧文重音 `0x01..0x32`、
                  不占 `PKMN`/`é`/箭头，并在运行时 `!isJapanese` 下完全兼容 `{JPN}...{ENG}`）
      * 次字节范围：`0x01..0xF6`（每页 246 字，总容量 4,920 字；严格避开 `0x00` 与 `0xF7..0xFF`）

用法示例：
  python 3ds_port/scripts/gen_zh_font.py \\
      --bdf-normal path/to/fusion-pixel-12px-monospaced-zh_hans.bdf \\
      --bdf-small  path/to/fusion-pixel-10px-monospaced-zh_hans.bdf
"""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
import zipfile
import zlib

PORT = Path(__file__).resolve().parents[1]
DEFAULT_CHARSET = Path(__file__).resolve().with_name("zh_charset.txt")
DEFAULT_NORMAL_PNG = PORT / "assets/fonts/chinese_normal.png"
DEFAULT_SMALL_PNG = PORT / "assets/fonts/chinese_small.png"
DEFAULT_HEADER = PORT / "include/3ds_zh_font_data.h"
DEFAULT_CHARMAP_ZH = PORT / "assets/fonts/charmap_zh.txt"

CELL = 16
COLS = 16
GLYPHS_PER_PAGE = 246
TRAIL_MIN = 0x01
TRAIL_MAX = 0xF6

# 20 个英文 (!isJapanese) 模式下 100% 闲置的单字节前缀（仅原日文平假名槽位，无任何拉丁/符号/控制码）
LEAD_BYTES: tuple[int, ...] = tuple(range(0x38, 0x4C))

# 与 pret/pokeemerald tools/gbagfx/font.c gFontPalette 完全一致：
# 0 = 背景透明色，1 = 前景笔画，2 = 右下阴影，3 = 留白
FONT_PALETTE: tuple[tuple[int, int, int], ...] = (
    (0x90, 0xC8, 0xFF),
    (0x38, 0x38, 0x38),
    (0xD8, 0xD8, 0xD8),
    (0xFF, 0xFF, 0xFF),
)


def parse_bdf_glyphs(text: str, wanted: set[int]) -> tuple[dict[int, tuple[int, int, int, int, list[list[int]]]], dict[str, int]]:
    """从 BDF 文本中解析指定 Unicode 码点的点阵位图与度量化参数。"""
    glyphs: dict[int, tuple[int, int, int, int, list[list[int]]]] = {}
    meta = {"ascent": 10, "descent": 2}
    lines = text.splitlines()
    n = len(lines)
    i = 0

    while i < n:
        line = lines[i].strip()
        if line.startswith("FONT_ASCENT "):
            meta["ascent"] = int(line.split()[1])
        elif line.startswith("FONT_DESCENT "):
            meta["descent"] = int(line.split()[1])
        elif line == "STARTCHAR" or line.startswith("STARTCHAR "):
            enc = None
            bbx = None
            rows: list[list[int]] = []
            i += 1
            while i < n:
                cur = lines[i].strip()
                if cur == "ENDCHAR":
                    break
                if cur.startswith("ENCODING "):
                    enc = int(cur.split()[1])
                elif cur.startswith("BBX "):
                    parts = cur.split()
                    bbx = (int(parts[1]), int(parts[2]), int(parts[3]), int(parts[4]))
                elif cur == "BITMAP":
                    if enc is not None and enc in wanted and bbx is not None:
                        w, h, _, _ = bbx
                        row_bytes = (w + 7) // 8
                        i += 1
                        while i < n and lines[i].strip() != "ENDCHAR":
                            hx = lines[i].strip()
                            if len(hx) >= row_bytes * 2 and len(rows) < h:
                                raw = int(hx[:row_bytes * 2], 16)
                                total_bits = row_bytes * 8
                                rows.append([(raw >> (total_bits - 1 - bit)) & 1 for bit in range(w)])
                            i += 1
                        break
                i += 1
            if enc is not None and enc in wanted and bbx is not None and len(rows) == bbx[1]:
                glyphs[enc] = (bbx[0], bbx[1], bbx[2], bbx[3], rows)
        i += 1
    return glyphs, meta


def load_bdf_text(path: Path, prefer_member_suffix: str = "-zh_hans.bdf") -> str:
    """读取裸 .bdf 文件，或从发布 .zip 中自动提取目标 .bdf。"""
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path, "r") as zf:
            names = [name for name in zf.namelist() if name.lower().endswith(".bdf")]
            matches = [name for name in names if name.lower().endswith(prefer_member_suffix)]
            target = matches[0] if matches else names[0]
            return zf.read(target).decode("utf-8", errors="replace")
    return path.read_text(encoding="utf-8", errors="replace")


def downsample_bitmap(rows: list[list[int]], dst_w: int, dst_h: int) -> list[list[int]]:
    """当极个别罕见字仅存在于 12px 字库时，按区域采样缩放到 9x9 等小字格。"""
    src_h = len(rows)
    src_w = len(rows[0]) if src_h else 0
    if src_h == 0 or src_w == 0:
        return [[0] * dst_w for _ in range(dst_h)]
    out: list[list[int]] = []
    for dy in range(dst_h):
        y0 = (dy * src_h) // dst_h
        y1 = max(y0 + 1, ((dy + 1) * src_h) // dst_h)
        row_out = []
        for dx in range(dst_w):
            x0 = (dx * src_w) // dst_w
            x1 = max(x0 + 1, ((dx + 1) * src_w) // dst_w)
            hits = sum(rows[sy][sx] for sy in range(y0, y1) for sx in range(x0, x1))
            area = (y1 - y0) * (x1 - x0)
            row_out.append(1 if hits * 2 >= area else 0)
        out.append(row_out)
    return out


def render_cell(glyph: tuple[int, int, int, int, list[list[int]]], baseline_y: int,
                max_ink_w: int, max_cell_h: int, shadow_mode: str = "gba") -> list[list[int]]:
    """将单个 BDF 位图光栅化为 16x16 gbagfx 4 色单元格并加上下/右 1px 阴影。"""
    w, h, xoff, yoff, rows = glyph
    ink = [[0] * CELL for _ in range(CELL)]
    top_y = baseline_y - (yoff + h - 1)
    start_x = max(0, xoff)
    if start_x + w > max_ink_w:
        start_x = max(0, max_ink_w - w)

    for r in range(h):
        cy = top_y + r
        if cy < 0 or cy >= max_cell_h - 1:
            continue
        for c in range(w):
            cx = start_x + c
            if 0 <= cx < max_ink_w and rows[r][c]:
                ink[cy][cx] = 1

    cell = [[0] * CELL for _ in range(CELL)]
    if shadow_mode == "drop":
        deltas = ((1, 1),)
    else:
        deltas = ((1, 0), (0, 1), (1, 1))

    for y in range(max_cell_h):
        for x in range(max_ink_w + 1):
            if x < CELL and y < CELL and ink[y][x]:
                cell[y][x] = 1
                for dx, dy in deltas:
                    sx, sy = x + dx, y + dy
                    if 0 <= sx < CELL and 0 <= sy < max_cell_h and not ink[sy][sx]:
                        cell[sy][sx] = 2
    return cell


def write_indexed_png(path: Path, pixels: bytearray, width: int, height: int,
                      palette: tuple[tuple[int, int, int], ...]) -> None:
    """用纯标准库输出 8-bit 4 色索引 PNG（gbagfx 直接支持且无需 Pillow）。"""
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw.extend(pixels[y * width:(y + 1) * width])

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (
            struct.pack(">I", len(payload))
            + tag
            + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        )

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0)
    plte = b"".join(bytes(rgb) for rgb in palette)
    idat = zlib.compress(bytes(raw), 9)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"PLTE", plte) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def read_indexed_png(path: Path) -> tuple[int, int, bytes]:
    """用纯标准库解码 gbagfx 兼容的 8-bit 索引 PNG（支持 filter 0..4）。"""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path} 不是有效 PNG")
    pos = 8
    idat = bytearray()
    width = height = bit_depth = color_type = 0
    while pos < len(data):
        length = struct.unpack(">I", data[pos:pos + 4])[0]
        ctype = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", chunk[:10])
        elif ctype == b"IDAT":
            idat.extend(chunk)
        elif ctype == b"IEND":
            break
    if color_type != 3 or bit_depth != 8:
        raise ValueError(f"{path} 必须是 8-bit 索引 PNG (color_type={color_type}, bit_depth={bit_depth})")
    raw = zlib.decompress(bytes(idat))
    prev = bytearray(width)
    out = bytearray(width * height)
    src = 0
    for y in range(height):
        flt = raw[src]
        src += 1
        row = bytearray(raw[src:src + width])
        src += width
        for x in range(width):
            a = row[x - 1] if x > 0 else 0
            b = prev[x]
            c = prev[x - 1] if x > 0 else 0
            if flt == 1:
                row[x] = (row[x] + a) & 0xFF
            elif flt == 2:
                row[x] = (row[x] + b) & 0xFF
            elif flt == 3:
                row[x] = (row[x] + ((a + b) >> 1)) & 0xFF
            elif flt == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                row[x] = (row[x] + pr) & 0xFF
            elif flt != 0:
                raise ValueError(f"不支持的 PNG filter: {flt}")
        out[y * width:(y + 1) * width] = row
        prev = row
    return width, height, bytes(out)


def png_to_latfont(png_path: Path, out_latfont: Path) -> int:
    """将 256px 宽 4 色索引 PNG 转为与 gbagfx 完全逐字节一致的 .latfont 二进制。"""
    width, height, indices = read_indexed_png(png_path)
    if width != 256 or (height % 16) != 0:
        raise ValueError(f"{png_path} 尺寸必须为 256x(16*N)，当前为 {width}x{height}")
    num_rows = height // 16
    out = bytearray(num_rows * 16 * 64)
    dst = 0
    for row in range(num_rows):
        for col in range(16):
            for tile in range(4):
                px_x = col * 16 + (tile & 1) * 8
                base_y = row * 16 + (tile >> 1) * 8
                for dy in range(8):
                    base = (base_y + dy) * 256 + px_x
                    b0 = ((indices[base + 0] & 3) << 6) | ((indices[base + 1] & 3) << 4) | ((indices[base + 2] & 3) << 2) | (indices[base + 3] & 3)
                    b1 = ((indices[base + 4] & 3) << 6) | ((indices[base + 5] & 3) << 4) | ((indices[base + 6] & 3) << 2) | (indices[base + 7] & 3)
                    # 与 gbagfx ConvertToLatinFont 保持一致：每行 2 字节按小端 u16 交换存储
                    out[dst] = b1
                    out[dst + 1] = b0
                    dst += 2
    out_latfont.parent.mkdir(parents=True, exist_ok=True)
    out_latfont.write_bytes(bytes(out))
    return len(out)


def load_charset(path: Path) -> list[str]:
    raw = path.read_text(encoding="utf-8-sig")
    seen: set[str] = set()
    chars: list[str] = []
    for ch in raw:
        if ch in ("\n", "\r", "\t", " "):
            continue
        if ch not in seen:
            seen.add(ch)
            chars.append(ch)
    # 字表顺序决定存档中的双字节编码，新字只追加到末尾。
    capacity = len(LEAD_BYTES) * GLYPHS_PER_PAGE
    if len(chars) > capacity:
        raise SystemExit(f"字符数 {len(chars)} 超出编码容量上限 {capacity}")
    return chars


def build_font_sheet(chars: list[str], glyphs: dict[int, tuple[int, int, int, int, list[list[int]]]],
                     fallback_glyphs: dict[int, tuple[int, int, int, int, list[list[int]]]] | None,
                     baseline_y: int, max_ink_w: int, max_cell_h: int, out_png: Path,
                     shadow_mode: str) -> int:
    rows_count = max(1, (len(chars) + COLS - 1) // COLS)
    width = COLS * CELL
    height = rows_count * CELL
    pixels = bytearray(width * height)
    fallback_used = 0

    for idx, ch in enumerate(chars):
        cp = ord(ch)
        glyph = glyphs.get(cp)
        if glyph is None:
            if fallback_glyphs is not None and cp in fallback_glyphs:
                _, _, _, _, src_rows = fallback_glyphs[cp]
                scaled = downsample_bitmap(src_rows, max_ink_w, max_ink_w)
                glyph = (max_ink_w, max_ink_w, 0, -1, scaled)
                fallback_used += 1
            else:
                raise SystemExit(f"字库缺少字符: {ch!r} (U+{cp:04X})")
        cell = render_cell(glyph, baseline_y, max_ink_w, max_cell_h, shadow_mode=shadow_mode)
        gx = (idx % COLS) * CELL
        gy = (idx // COLS) * CELL
        for r in range(CELL):
            base = (gy + r) * width + gx
            pixels[base:base + CELL] = bytes(cell[r])

    write_indexed_png(out_png, pixels, width, height, FONT_PALETTE)
    return fallback_used


def write_header(path: Path, chars: list[str]) -> None:
    sorted_count = next((i for i in range(1, len(chars)) if chars[i] < chars[i - 1]), len(chars))
    lead_table: list[int] = []
    lead_index = {b: idx for idx, b in enumerate(LEAD_BYTES)}
    for b in range(256):
        lead_table.append(lead_index.get(b, -1))

    lines = [
        "#ifndef CTR_ZH_FONT_DATA_H",
        "#define CTR_ZH_FONT_DATA_H",
        "",
        "/* 由 3ds_port/scripts/gen_zh_font.py 自动生成，请勿手工编辑。 */",
        "",
        f"#define CTR_ZH_GLYPH_COUNT {len(chars)}u",
        f"#define CTR_ZH_SORTED_COUNT {sorted_count}u",
        f"#define CTR_ZH_PAGE_GLYPHS {GLYPHS_PER_PAGE}u",
        f"#define CTR_ZH_TRAIL_MIN 0x{TRAIL_MIN:02X}u",
        f"#define CTR_ZH_TRAIL_MAX 0x{TRAIL_MAX:02X}u",
        f"#define CTR_ZH_LEAD_COUNT {len(LEAD_BYTES)}u",
        "#define CTR_ZH_NORMAL_WIDTH 12u",
        "#define CTR_ZH_NORMAL_HEIGHT 15u",
        "#define CTR_ZH_SMALL_WIDTH 10u",
        "#define CTR_ZH_SMALL_HEIGHT 13u",
        "",
        "#define CTR_ZH_LEAD_BYTES_INIT \\",
        "    " + ", ".join(f"0x{b:02X}u" for b in LEAD_BYTES),
        "",
        "#define CTR_ZH_LEAD_PAGE_INIT \\",
    ]
    for row in range(0, 256, 16):
        vals = ", ".join(f"{lead_table[row + col]:2d}" for col in range(16))
        suffix = ", \\" if row < 240 else ""
        lines.append("    " + vals + suffix)
    lines += [
        "",
        "/* 按存档编码排列，前 CTR_ZH_SORTED_COUNT 项按 Unicode 升序，与 chinese_normal/chinese_small.latfont 切片索引一一对应。 */",
        "#define CTR_ZH_CODEPOINTS_INIT \\",
    ]
    for row in range(0, len(chars), 12):
        chunk = chars[row:row + 12]
        vals = ", ".join(f"0x{ord(ch):04X}u" for ch in chunk)
        suffix = ", \\" if row + 12 < len(chars) else ""
        lines.append("    " + vals + suffix)
    lines += ["", "#endif /* CTR_ZH_FONT_DATA_H */", ""]
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def write_charmap_fragment(path: Path, chars: list[str]) -> None:
    lines = [
        "@ === generated chinese glyphs (zh_cn) ===",
        "@ 2-byte codes: lead byte (0x38..0x4B) + trail byte (0x01..0xF6)",
    ]
    for idx, ch in enumerate(chars):
        lead = LEAD_BYTES[idx // GLYPHS_PER_PAGE]
        trail = TRAIL_MIN + (idx % GLYPHS_PER_PAGE)
        lines.append(f"'{ch}' = {lead:02X} {trail:02X}")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def main() -> int:
    ap = argparse.ArgumentParser(description="生成 Emerald 3DS 简体中文点阵字库 PNG、.latfont、C99 码表与 charmap")
    ap.add_argument("--charset", type=Path, default=DEFAULT_CHARSET)
    ap.add_argument("--bdf-normal", type=Path, help="Fusion Pixel 12px zh_hans .bdf 或 .zip")
    ap.add_argument("--bdf-small", type=Path, help="Fusion Pixel 10px zh_hans .bdf 或 .zip")
    ap.add_argument("--out-normal", type=Path, default=DEFAULT_NORMAL_PNG)
    ap.add_argument("--out-small", type=Path, default=DEFAULT_SMALL_PNG)
    ap.add_argument("--out-header", type=Path, default=DEFAULT_HEADER)
    ap.add_argument("--out-charmap", type=Path, default=DEFAULT_CHARMAP_ZH)
    ap.add_argument("--latfont-in", type=Path, help="仅将已有 256px 字库 PNG 直接转为 .latfont")
    ap.add_argument("--latfont-out", type=Path, help="配合 --latfont-in 的输出 .latfont 路径")
    ap.add_argument("--shadow", choices=("gba", "drop"), default="drop",
                    help="gba=(+1,0)+(0,+1)+(+1,+1) 经典阴影；drop=(+1,+1) 轻阴影")
    args = ap.parse_args()

    if args.latfont_in is not None:
        if args.latfont_out is None:
            ap.error("--latfont-in 必须同时指定 --latfont-out")
        nbytes = png_to_latfont(args.latfont_in, args.latfont_out)
        print(f"gen_zh_font: {args.latfont_in.name} -> {args.latfont_out} ({nbytes} B)")
        return 0

    if args.bdf_normal is None or args.bdf_small is None:
        ap.error("生成 PNG/头文件时必须同时指定 --bdf-normal 与 --bdf-small")

    chars = load_charset(args.charset)
    wanted = {ord(ch) for ch in chars}

    bdf_normal_txt = load_bdf_text(args.bdf_normal)
    bdf_small_txt = load_bdf_text(args.bdf_small)
    glyphs_normal, _ = parse_bdf_glyphs(bdf_normal_txt, wanted)
    glyphs_small, _ = parse_bdf_glyphs(bdf_small_txt, wanted)

    fb_n = build_font_sheet(chars, glyphs_normal, None,
                            baseline_y=11, max_ink_w=11, max_cell_h=15,
                            out_png=args.out_normal, shadow_mode=args.shadow)
    fb_s = build_font_sheet(chars, glyphs_small, glyphs_normal,
                            baseline_y=10, max_ink_w=9, max_cell_h=13,
                            out_png=args.out_small, shadow_mode=args.shadow)

    write_header(args.out_header, chars)
    write_charmap_fragment(args.out_charmap, chars)

    print(
        f"gen_zh_font: {len(chars)} glyphs -> "
        f"{args.out_normal.name} ({args.out_normal.stat().st_size} B, fb={fb_n}), "
        f"{args.out_small.name} ({args.out_small.stat().st_size} B, fb={fb_s})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
