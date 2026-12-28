#!/usr/bin/env python3
"""Chinese ailment labels in the 3DS HUD and all original-tile fallbacks.
Uses the project's own font and synthetic palettes, never a ROM or game save.
"""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile

PORT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PORT / 'scripts'))
from gen_zh_font import png_to_latfont, read_indexed_png

LABELS = ('中毒', '麻痹', '睡眠', '冰冻', '烧伤', '病毒', '濒死')
BATTLE = 'graphics/__gHealthboxElementsGfxTable.bin'
PARTY = 'graphics/interface/status_icons.4bpp'
BASES = (21, 71, 86, 101)

HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "3ds_zh_status.h"
void Port_TransformAsset(const char *path, unsigned char *data, unsigned size);
static unsigned char *font;
static size_t font_size;
const unsigned char *Port_ChineseGlyph(bool small, uint16_t index)
{
    return small && font && ((size_t)index + 1) * 64 <= font_size
        ? font + (size_t)index * 64 : NULL;
}
const unsigned char *Port_LatinGlyph(unsigned f, unsigned char c, int *w)
{
    (void)f; (void)c; *w = 0; return NULL;
}
static unsigned char *read_file(const char *name, size_t *n)
{
    FILE *f = fopen(name, "rb");
    unsigned char *b;
    long len;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) || (len = ftell(f)) <= 0 || fseek(f, 0, SEEK_SET))
    { fclose(f); return NULL; }
    b = malloc((size_t)len);
    if (!b || fread(b, 1, (size_t)len, f) != (size_t)len)
    { free(b); fclose(f); return NULL; }
    fclose(f); *n = (size_t)len; return b;
}
int main(int argc, char **argv)
{
    size_t n;
    unsigned char *b;
    FILE *out;
    if (argc != 5) return 2;
    if (strcmp(argv[1], "-") && !(font = read_file(argv[1], &font_size))) return 3;
    if (!(out = fopen(argv[4], "wb"))) return 4;
    if (!strcmp(argv[2], "masks"))
    {
        uint8_t mask[CTR_ZH_STATUS_WIDTH * CTR_ZH_STATUS_HEIGHT];
        for (unsigned i = 0; i < CTR_ZH_STATUS_COUNT; ++i)
            if (!CtrZhStatusMask(i, Port_ChineseGlyph, mask)
                || fwrite(mask, 1, sizeof(mask), out) != sizeof(mask)) return 5;
        if (CtrZhStatusMask(CTR_ZH_STATUS_COUNT, Port_ChineseGlyph, mask)) return 6;
    }
    else
    {
        if (!(b = read_file(argv[3], &n))) return 7;
        Port_TransformAsset(argv[2], b, (unsigned)n);
        if (fwrite(b, 1, n, out) != n) return 8;
        free(b);
    }
    free(font);
    return fclose(out) != 0;
}
'''


def get(data, base, width, x, y):
    at = base + ((y // 8) * (width // 8) + x // 8) * 32 + (y % 8) * 4 + (x % 8) // 2
    return (data[at] >> (4 * (x % 2))) & 15


def put(data, base, width, x, y, color):
    at = base + ((y // 8) * (width // 8) + x // 8) * 32 + (y % 8) * 4 + (x % 8) // 2
    shift = 4 * (x % 2)
    data[at] = (data[at] & ~(15 << shift)) | (color << shift)


def expected_masks():
    cmap = (PORT / 'assets/fonts/charmap_zh.txt').read_text(encoding='utf-8')
    chars = {m.group(1): i for i, m in enumerate(re.finditer(r"^'(.+)' = [0-9A-Fa-f]{2} [0-9A-Fa-f]{2}$", cmap, re.M))}
    width, _, pixels = read_indexed_png(PORT / 'assets/fonts/chinese_small.png')
    masks = []
    for label in LABELS:
        mask = []
        for y in range(9):
            for i, char in enumerate(label):
                if i:
                    mask.append(0)
                index = chars[char]
                pos = ((index // 16) * 16 + y + 3) * width + (index % 16) * 16
                mask.extend(int(pixels[pos + x] == 1) for x in range(9))
        assert len(mask) == 19 * 9
        assert any(mask[y * 19 + x] for y in range(9) for x in range(9))
        assert any(mask[y * 19 + x] for y in range(9) for x in range(10, 19))
        masks.append(bytes(mask))
    assert len(set(masks)) == 7
    return masks


def compressed(mask, glyph, x, y):
    # Exact area overlap between source 9x9 and output 8x6, integer weights.
    area = sum(max(0, min((sx + 1) * 8, (x + 1) * 9) - max(sx * 8, x * 9))
               * max(0, min((sy + 1) * 6, (y + 1) * 9) - max(sy * 6, y * 9))
               * mask[sy * 19 + glyph * 10 + sx]
               for sy in range(9) for sx in range(9))
    return area >= 32


def fixture(data, base, width, offset, status, ground):
    for y in range(8):
        for x in range(20):
            put(data, base, width, offset + x, y, ground if 0 < x < 19 else 3)
    for y in range(1, 7):
        put(data, base, width, offset + 2, y, 2)  # original ink, including usual bg sample
        for x in range(5, 16, 3):
            put(data, base, width, offset + x, y, 2)
    if status == 5:  # Pokérus spills down one row in the vanilla asset
        put(data, base, width, offset + 9, 7, 2)


def verify_expected(data, base, width, offset, status, ground, mask):
    for y in range(1, 8 if status == 5 else 7):
        for x in range(1, 19):
            if get(data, base, width, offset + x, y) == 2:
                put(data, base, width, offset + x, y, ground)
        if y <= 6:
            for g in range(2):
                for x in range(8):
                    if compressed(mask, g, x, y - 1):
                        put(data, base, width, offset + 2 + 9 * g + x, y, 2)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--cc', default='cc')
    args = parser.parse_args()
    masks = expected_masks()
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        harness = tmp / 'harness.c'
        harness.write_text(HARNESS, encoding='utf-8')
        font = tmp / 'small.latfont'
        png_to_latfont(PORT / 'assets/fonts/chinese_small.png', font)
        exes = {}
        for zh in (0, 1):
            exe = tmp / ('zh_status_' + str(zh) + ('.exe' if sys.platform == 'win32' else ''))
            subprocess.run([args.cc, '-std=c99', '-Wall', '-Wextra', '-Werror', '-O2',
                            '-DCTR_LANG_ZH_CN=' + str(zh), '-DCTR_LANG_PT_BR=0',
                            '-I' + str(PORT / 'include'), str(harness),
                            str(PORT / 'src/3ds_icons_ptbr.c'), str(PORT / 'src/3ds_zh_text.c'),
                            '-o', str(exe)], check=True)
            exes[zh] = exe

        def run(asset, data, zh=1, have_font=True):
            inp, out = tmp / 'input.bin', tmp / 'output.bin'
            inp.write_bytes(data)
            subprocess.run([str(exes[zh]), str(font) if have_font else '-', asset,
                            str(inp), str(out)], check=True)
            return out.read_bytes()

        assert run('masks', b'1') == b''.join(masks), 'native HUD full-size masks differ'
        battle = bytearray([0x76] * (118 * 32))
        for b, offset in enumerate(BASES):
            for status in range(5):
                fixture(battle, (offset + 3 * status) * 32, 24, 0, status, 12 + b)
        want = bytearray(battle)
        for b, offset in enumerate(BASES):
            for status in range(5):
                verify_expected(want, (offset + 3 * status) * 32, 24, 0, status, 12 + b, masks[status])
        actual = run(BATTLE, battle)
        assert actual == want and actual[:12 * 32] == battle[:12 * 32], 'battle icons or HP tiles differ'

        party = bytearray([0x76] * (8 * 4 * 32))
        for status in range(7):
            fixture(party, status * 4 * 32, 32, 6, status, 4 + status)
        want = bytearray(party)
        for status in range(7):
            verify_expected(want, status * 4 * 32, 32, 6, status, 4 + status, masks[status])
        assert run(PARTY, party) == want, 'party/summary icons differ or unrelated tiles changed'

        for asset, data, short in ((BATTLE, battle, 115 * 32), (PARTY, party, 7 * 4 * 32 - 1)):
            assert run(asset, data, zh=0) == data, 'English changed'
            assert run(asset, data, have_font=False) == data, 'missing font must leave original'
            assert run(asset, data[:short]) == data[:short], 'truncated asset must leave original'
        assert run('unrelated.bin', battle) == battle
    print('PASS Chinese status labels: 5 statuses x 4 battlers, 7 party/summary icons, native font masks, HP/non-Chinese/fallback preservation')


if __name__ == '__main__':
    main()
