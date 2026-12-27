#!/usr/bin/env python3
"""从静态拼音字频表与 charmap_zh.txt 离线构建 3DS 简体中文全拼索引（ZPY1）。

设计原则：
  - 零外部依赖（仅使用 Python 标准库），保证本地与 CI Docker 锁定环境 100% 可复现；
  - 严格对齐 3ds_port/assets/fonts/charmap_zh.txt：凡进入索引表的候选字 100% 存在于中文字库，
    杜绝选出缺字或非法编码；
  - 输出至 romfs/engine/fonts/zh_pinyin.bin（归属 engine/*，不改动 abi.bin 与数据包校验）。

ZPY1 二进制布局（小端序）：
  - Header (16B)       : magic="ZPY1", version=1 (u16), syllable_count (u16),
                         entry_count (u32), reserved=0 (u32)
  - Syllables (N * 12B): py[8] (ASCII 小写零填充, 严格字典序升序), offset (u16), count (u16)
  - Entries (M * 4B)   : lead (u8), trail (u8), glyph_index (u16)
"""

from __future__ import annotations

import argparse
from collections import defaultdict
from pathlib import Path
import re
import struct

PORT = Path(__file__).resolve().parents[1]
DEFAULT_CHARMAP = PORT / "assets/fonts/charmap_zh.txt"
DEFAULT_TABLE = PORT / "assets/fonts/zh_pinyin_table.txt"
DEFAULT_OUT = PORT / "romfs/engine/fonts/zh_pinyin.bin"

LEAD_MIN = 0x38
LEAD_MAX = 0x4B
TRAIL_MIN = 0x01
TRAIL_MAX = 0xF6
GLYPHS_PER_PAGE = 246

MAGIC = b"ZPY1"
VERSION = 1
MAX_PINYIN_LEN = 6


def is_hanzi(ch: str) -> bool:
    cp = ord(ch)
    return (0x4E00 <= cp <= 0x9FFF) or (0x3400 <= cp <= 0x4DBF) or cp == 0x3007


def parse_charmap(path: Path) -> dict[str, tuple[int, int, int]]:
    """解析 charmap_zh.txt，返回 {字符: (lead, trail, glyph_index)}。"""
    mapping: dict[str, tuple[int, int, int]] = {}
    for lineno, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        s = raw.split("@", 1)[0].strip()
        if not s:
            continue
        m = re.match(r"^'(.+)'\s*=\s*([0-9A-Fa-f]{2})\s+([0-9A-Fa-f]{2})$", s)
        if not m:
            raise ValueError(f"{path}:{lineno}: invalid charmap entry: {raw!r}")
        ch = m.group(1)
        lead = int(m.group(2), 16)
        trail = int(m.group(3), 16)
        if len(ch) != 1:
            raise ValueError(f"{path}:{lineno}: expected single character, got {ch!r}")
        if not (LEAD_MIN <= lead <= LEAD_MAX and TRAIL_MIN <= trail <= TRAIL_MAX):
            raise ValueError(f"{path}:{lineno}: out-of-range zh pair {lead:02X} {trail:02X}")
        glyph_idx = (lead - LEAD_MIN) * GLYPHS_PER_PAGE + (trail - TRAIL_MIN)
        if ch in mapping:
            raise ValueError(f"{path}:{lineno}: duplicate character {ch!r}")
        mapping[ch] = (lead, trail, glyph_idx)
    return mapping


def parse_pinyin_table(path: Path) -> dict[str, tuple[int, list[str]]]:
    """解析静态拼音字频表，返回 {汉字: (weight, [py1, py2, ...])}。"""
    table: dict[str, tuple[int, list[str]]] = {}
    for lineno, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        s = raw.strip()
        if not s or s.startswith("#"):
            continue
        parts = s.split()
        if len(parts) != 3:
            raise ValueError(f"{path}:{lineno}: expected '<char> <weight> <pinyins>', got {raw!r}")
        ch, w_str, pys_str = parts
        if len(ch) != 1:
            raise ValueError(f"{path}:{lineno}: expected single hanzi, got {ch!r}")
        weight = int(w_str)
        if weight < 1 or weight > 65535:
            raise ValueError(f"{path}:{lineno}: weight out of range: {weight}")
        pys = []
        for py in pys_str.split(","):
            py = py.strip().lower()
            if not re.fullmatch(r"[a-z]{1,6}", py):
                raise ValueError(f"{path}:{lineno}: invalid pinyin syllable {py!r}")
            if py not in pys:
                pys.append(py)
        if not pys:
            raise ValueError(f"{path}:{lineno}: empty pinyin list for {ch!r}")
        if ch in table:
            raise ValueError(f"{path}:{lineno}: duplicate hanzi {ch!r}")
        table[ch] = (weight, pys)
    return table


def build_zpy1_bytes(charmap_path: Path, table_path: Path, require_full_coverage: bool = True) -> bytes:
    """将 charmap_zh.txt 与 zh_pinyin_table.txt 编译为 ZPY1 二进制索引。"""
    charmap = parse_charmap(charmap_path)
    table = parse_pinyin_table(table_path)

    if require_full_coverage:
        missing_hanzi = [ch for ch in charmap if is_hanzi(ch) and ch not in table]
        if missing_hanzi:
            sample = "".join(missing_hanzi[:20])
            raise ValueError(f"zh_pinyin_table missing {len(missing_hanzi)} hanzi from charmap: {sample}")

    buckets: dict[str, dict[int, tuple[int, int, int, int]]] = defaultdict(dict)
    for ch, (weight, pys) in table.items():
        if ch not in charmap:
            raise ValueError(f"zh_pinyin_table character {ch!r} is not in {charmap_path.name}")
        lead, trail, glyph_idx = charmap[ch]
        for rank, py in enumerate(pys):
            if rank == 0:
                eff_w = weight
            elif rank == 1:
                eff_w = max(1, (weight * 2) // 3)
            else:
                eff_w = max(1, weight // 4)
            prev = buckets[py].get(glyph_idx)
            if prev is None or eff_w > prev[0]:
                buckets[py][glyph_idx] = (eff_w, glyph_idx, lead, trail)

    syllables = sorted(buckets.keys())
    if not syllables or len(syllables) > 4096:
        raise ValueError(f"unexpected syllable count: {len(syllables)}")

    syl_records = bytearray()
    entry_records = bytearray()
    total_entries = 0

    for py in syllables:
        items = sorted(buckets[py].values(), key=lambda x: (-x[0], x[1]))
        count = len(items)
        if total_entries + count > 65535:
            raise ValueError("entry count exceeds u16 offset limit")
        py_bytes = py.encode("ascii")
        assert len(py_bytes) <= MAX_PINYIN_LEN
        syl_records += struct.pack("<8sHH", py_bytes.ljust(8, b"\x00"), total_entries, count)
        for _, glyph_idx, lead, trail in items:
            entry_records += struct.pack("<BBH", lead, trail, glyph_idx)
        total_entries += count

    header = struct.pack("<4sHHII", MAGIC, VERSION, len(syllables), total_entries, 0)
    return bytes(header + syl_records + entry_records)


def main() -> int:
    ap = argparse.ArgumentParser(description="Build ZPY1 Simplified Chinese Pinyin binary index.")
    ap.add_argument("--charmap", type=Path, default=DEFAULT_CHARMAP)
    ap.add_argument("--table", type=Path, default=DEFAULT_TABLE)
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = ap.parse_args()

    blob = build_zpy1_bytes(args.charmap, args.table, require_full_coverage=True)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    if not args.out.exists() or args.out.read_bytes() != blob:
        args.out.write_bytes(blob)
    _, _, syl_count, entry_count, _ = struct.unpack_from("<4sHHII", blob, 0)
    print(f"zh_pinyin: {syl_count} syllables, {entry_count} entries, {len(blob)} bytes -> {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
