#!/usr/bin/env python3
"""验证中文字库 PNG -> .latfont 生成、UI 翻译完整度、charmap 无冲突及纯 C99 编解码单测。"""

from pathlib import Path
import ast
import re
import subprocess
import sys
import tempfile

PORT = Path(__file__).resolve().parents[1]
SCRIPTS = PORT / "scripts"
sys.path.insert(0, str(SCRIPTS))
import gen_zh_font  # noqa: E402


def check_charmap_safety() -> None:
    zh_lines = (PORT / "assets/fonts/charmap_zh.txt").read_text(encoding="utf-8").splitlines()
    pairs = []
    for line in zh_lines:
        s = line.split("@")[0].strip()
        if not s:
            continue
        m = re.match(r"^'(.+)'\s*=\s*([0-9A-Fa-f]{2})\s+([0-9A-Fa-f]{2})$", s)
        assert m, f"invalid charmap_zh line: {line!r}"
        ch, b0, b1 = m.group(1), int(m.group(2), 16), int(m.group(3), 16)
        assert b0 in gen_zh_font.LEAD_BYTES, f"unexpected lead byte {b0:02X}"
        assert 0x01 <= b1 <= 0xF6, f"trail byte out of safe range {b1:02X}"
        pairs.append((ch, b0, b1))
    assert len(pairs) > 4000
    assert len({p[0] for p in pairs}) == len(pairs), "duplicate characters in charmap_zh"


def check_latfont_and_c_bin(c_bin: Path | None) -> None:
    normal_png = PORT / "assets/fonts/chinese_normal.png"
    small_png = PORT / "assets/fonts/chinese_small.png"
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        norm_lat = root / "chinese_normal.latfont"
        small_lat = root / "chinese_small.latfont"
        gen_zh_font.png_to_latfont(normal_png, norm_lat)
        gen_zh_font.png_to_latfont(small_png, small_lat)

        assert norm_lat.stat().st_size == small_lat.stat().st_size
        assert norm_lat.stat().st_size % 64 == 0
        # 检验通过 Python 生成的 .latfont 在中文字形位置非空
        if c_bin is not None:
            subprocess.run([str(c_bin), str(norm_lat)], check=True)
            subprocess.run([str(c_bin), str(small_lat)], check=True)

        # 若系统或构建目录已有 gbagfx，则验证逐字节完全一致。
        gbagfx_candidates = [
            PORT.parent / "build/upstream/tools/gbagfx/gbagfx.exe",
            PORT.parent / "build/upstream/tools/gbagfx/gbagfx",
        ]
        for gfx in gbagfx_candidates:
            if gfx.exists():
                gfx_lat = root / "gbagfx_normal.latfont"
                res = subprocess.run([str(gfx), str(normal_png), str(gfx_lat)],
                                     capture_output=True)
                if res.returncode == 0 and gfx_lat.exists():
                    assert gfx_lat.read_bytes() == norm_lat.read_bytes(), "latfont mismatch vs gbagfx"
                    print("verified byte-for-byte parity with gbagfx")
                break


def check_ui_catalog_and_c_locale(cc: str) -> None:
    ui_c = (PORT / "src/3ds_zh_ui.c").read_text(encoding="utf-8")
    entry_re = re.compile(r'^\s*\{\s*("(?:[^"\\]|\\.)*"),\s*("(?:[^"\\]|\\.)*")\s*\},', re.M)
    entries = [(ast.literal_eval(m.group(1)), ast.literal_eval(m.group(2))) for m in entry_re.finditer(ui_c)]
    assert len(entries) > 250, "expected UI translation table entries"

    keys_bytes = [en.encode("utf-8") for en, _ in entries]
    assert keys_bytes == sorted(keys_bytes), "sUiEntries must remain strictly sorted for binary search"
    assert len(set(keys_bytes)) == len(keys_bytes), "duplicate keys in 3ds_zh_ui.c"

    charset = set((SCRIPTS / "zh_charset.txt").read_text(encoding="utf-8"))
    single_ok = set("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789"
                    " /-.,:!?'*%&+()=<>\"“”‘’…·。！？♂♀\n\u3000")
    pair_map = dict(entries)
    for en, zh in entries:
        missing = [ch for ch in zh if ch not in charset and ch not in single_ok]
        assert not missing, f"3ds_zh_ui.c missing glyph(s) for {en!r}: {missing}"
        # 校验动态格式串的参数占位符一致
        assert re.findall(r"%[sdux]", en) == re.findall(r"%[sdux]", zh), f"format mismatch for {en!r}"

    # 校验原生 3DS UI 的 CTR_TEXT 均已被收录（保留明确不翻译的符号与键盘页标签）
    skip_files = {"3ds_data.c", "3ds_platform.c", "3ds_locale.h"}
    keep_en = {"ABC", "abc", "123 !?", "HP"}
    lit_re = r'"(?:[^"\\]|\\.)*"'
    pat_ctr = re.compile(r"\bCTR_TEXT(?:_[A-Z_]+)?\s*\(\s*((?:" + lit_re + r"\s*)+)")
    for folder in (PORT / "src", PORT / "include"):
        for path in sorted(list(folder.rglob("*.c")) + list(folder.rglob("*.inc"))):
            if path.name in skip_files:
                continue
            for m in pat_ctr.finditer(path.read_text(encoding="utf-8")):
                lit = "".join(ast.literal_eval(s) for s in re.findall(lit_re, m.group(1)))
                assert lit in pair_map or lit in keep_en, f"untranslated UI CTR_TEXT in {path.name}: {lit!r}"

    # 在宿主编译环境下以 CTR_LANG_ZH_CN=1 实测 CtrLocale_ToGame 编码、半字边界安全与 UI 替换
    harness = r'''
#include <assert.h>
#include <string.h>
#include "3ds_locale.h"
#include "3ds_locale_text.h"

int main(void)
{
    uint8_t buf[64];
    uint8_t tiny4[4];
    size_t n;

    n = CtrLocale_ToGame(buf, sizeof(buf), "GENERAL");
    assert(n == 4 && CtrZh_IsPair(buf[0], buf[1]) && CtrZh_IsPair(buf[2], buf[3]) && buf[4] == 0xFF);

    /* "3D。\n" -> '3','D', 0xAD(。), 0xFE(\n), 0xFF */
    n = CtrLocale_ToGame(buf, sizeof(buf), "3D\xE3\x80\x82\n");
    assert(n == 4 && buf[2] == 0xAD && buf[3] == 0xFE && buf[4] == 0xFF);

    /* 仅够容纳 1 个汉字 (2 字节) + EOS 时，第 2 个汉字必须整字截断而非留下半个前导字节。 */
    memset(tiny4, 0x55, sizeof(tiny4));
    n = CtrLocale_ToGame(tiny4, sizeof(tiny4), "GENERAL");
    assert(n == 2 && CtrZh_IsPair(tiny4[0], tiny4[1]) && tiny4[2] == 0xFF && tiny4[3] == 0x55);
    return 0;
}
'''
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        (root / "constants").mkdir()
        (root / "constants/global.h").write_text("#define LANGUAGE_ENGLISH 2\n", encoding="utf-8")
        c_file = root / "test_zh_locale.c"
        exe_file = root / "test_zh_locale"
        c_file.write_text(harness, encoding="utf-8")
        subprocess.run([cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-DCTR_LANG_ZH_CN=1", "-DCTR_LANG_PT_BR=0",
                        "-I" + str(root), "-I" + str(PORT / "include"),
                        str(c_file), str(PORT / "src/3ds_zh_text.c"), str(PORT / "src/3ds_zh_ui.c"),
                        "-o", str(exe_file)], check=True)
        subprocess.run([str(exe_file)], check=True)


def extract_c_function(source: str, name: str) -> str:
    m = re.search(r"static int " + re.escape(name) + r"\([^;]*\{", source)
    assert m, f"definition not found: {name}"
    brace = m.end() - 1
    depth, end = 1, brace + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[m.start():end] + "\n"


def check_cjk_line_wrap(cc: str) -> None:
    plate = (PORT / "src/3ds_bottom_plate.inc").read_text(encoding="utf-8")
    text_lines_by = extract_c_function(plate, "TextLinesBy")
    harness = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "3ds_locale.h"
#include "3ds_locale_text.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef bool bool8;
typedef struct { u8 dummy; } Font;
#define TRUE true
#define FALSE false
#define EOS 0xFF
#define CHAR_NEWLINE 0xFE
#define CHAR_SPACE 0x00

static const Font sNormalFont = {0};
static int sCapturedCount;
static uint8_t sCapturedLines[8][256];

static u16 NextGlyph(const u8 **str)
{
    u8 c = *(*str)++;
    uint16_t idx = 0;

    if (c == EOS)
    {
        --*str;
        return 0xFFFF;
    }
    if (c == CHAR_NEWLINE)
        return 0xFFFE;
    if (CtrZh_IsLeadByte(c) && CtrZh_DecodePair(c, **str, &idx))
    {
        ++*str;
        return (u16)(CTR_ZH_GLYPH_BASE + idx);
    }
    return c;
}

static int GlyphWidth(const Font *font, u16 g)
{
    (void)font;
    return g >= CTR_ZH_GLYPH_BASE ? CTR_ZH_NORMAL_WIDTH : 6;
}

static const Font *FitFont(const Font *font, const u8 *str, int avail)
{
    (void)str;
    (void)avail;
    return font;
}

static void StyledStr(const Font *font, const u8 *str, int x, int y, u8 style)
{
    (void)font;
    (void)x;
    (void)y;
    (void)style;
    if (sCapturedCount < 8)
    {
        size_t i = 0;

        while (str[i] != EOS && i + 1 < sizeof(sCapturedLines[0]))
        {
            sCapturedLines[sCapturedCount][i] = str[i];
            ++i;
        }
        sCapturedLines[sCapturedCount][i] = EOS;
        ++sCapturedCount;
    }
}

''' + text_lines_by + r'''

static size_t gba_len(const uint8_t *s)
{
    size_t n = 0;

    while (s[n] != EOS)
        ++n;
    return n;
}

int main(void)
{
    uint8_t buf[256];
    uint8_t want[16];
    int lines;

    /* 避头点测试：“你你，好” 在 24px 宽度（最多 2 个 12px 汉字）下，
     * 逗号不得挂在第二行首，应把前一个“你”一起拉到下一行。 */
    CtrLocale_ToGame(buf, sizeof(buf), "\xE4\xBD\xA0\xE4\xBD\xA0\xEF\xBC\x8C\xE5\xA5\xBD");
    sCapturedCount = 0;
    lines = TextLinesBy(buf, 0, 0, 24, 15, 8, &sNormalFont, &sNormalFont, 0, TRUE);
    assert(lines == 3 && sCapturedCount == 3);
    assert(CtrLocale_ToGame(want, sizeof(want), "\xE4\xBD\xA0") == 2 && memcmp(sCapturedLines[0], want, 3) == 0);
    assert(CtrLocale_ToGame(want, sizeof(want), "\xE4\xBD\xA0\xEF\xBC\x8C") == 4 && memcmp(sCapturedLines[1], want, 5) == 0);
    assert(CtrLocale_ToGame(want, sizeof(want), "\xE5\xA5\xBD") == 2 && memcmp(sCapturedLines[2], want, 3) == 0);

    /* 无空格长句（18 汉字 = 216px）在 60px 宽度下应自动折为 4 行，每行不超过 10 字节 (5 字)。 */
    CtrLocale_ToGame(buf, sizeof(buf),
        "\xE5\x9C\xA8\xE4\xB8\x8B\xE5\xB1\x8F\xE5\xB0\x8F\xE7\xAA\x97\xE5\x86\x85"
        "\xE6\x8C\x89\xE5\x8E\x9F\xE7\x89\x88\xE7\x94\xBB\xE9\x9D\xA2\xE6\x98\xBE"
        "\xE7\xA4\xBA\xE5\x90\x8C\xE8\xA1\x8C\xE5\xAE\x9D\xE5\x8F\xAF\xE6\xA2\xA6");
    sCapturedCount = 0;
    lines = TextLinesBy(buf, 0, 0, 60, 15, 8, &sNormalFont, &sNormalFont, 0, TRUE);
    assert(lines == 4 && sCapturedCount == 4);
    for (int i = 0; i < 4; ++i)
    {
        size_t len = gba_len(sCapturedLines[i]);
        assert(len > 0 && len <= 10 && (len % 2) == 0);
    }
    return 0;
}
'''
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        (root / "constants").mkdir()
        (root / "constants/global.h").write_text("#define LANGUAGE_ENGLISH 2\n", encoding="utf-8")
        c_file = root / "test_cjk_wrap.c"
        exe_file = root / "test_cjk_wrap"
        c_file.write_text(harness, encoding="utf-8")
        subprocess.run([cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-DCTR_LANG_ZH_CN=1", "-DCTR_LANG_PT_BR=0",
                        "-I" + str(root), "-I" + str(PORT / "include"),
                        str(c_file), str(PORT / "src/3ds_zh_text.c"), str(PORT / "src/3ds_zh_ui.c"),
                        "-o", str(exe_file)], check=True)
        subprocess.run([str(exe_file)], check=True)


def main() -> int:
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--c-bin", type=Path, default=None)
    ap.add_argument("--cc", default="gcc")
    args = ap.parse_args()
    check_charmap_safety()
    check_latfont_and_c_bin(args.c_bin)
    check_ui_catalog_and_c_locale(args.cc)
    check_cjk_line_wrap(args.cc)
    print("PASS zh_font_test.py")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
