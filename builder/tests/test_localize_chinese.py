"""Unit tests for tools/localize_chinese.py using synthetic fixtures only."""
import hashlib
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import localize_chinese  # noqa: E402

SAMPLE_CHARMAP = "\n".join([
    "' ' = 00",
    "'!' = AB",
    "'?' = AC",
    "'，' = B8",
    "'$' = FF",
    "'\\n' = FE",
    "'\\l' = FA",
    "'\\p' = FB",
    "'0' = A1",
    "'1' = A2",
    "PLAYER = FD 01",
    "CLEAR = FC 11",
    "PKMN = 53 54",
    "@ Simplified Chinese (Fusion Pixel)",
    "'宝' = 38 01",
    "'可' = 38 02",
    "'梦' = 38 03",
    "'的' = 38 04",
    "'皮' = 38 05",
    "'卡' = 38 06",
    "'丘' = 38 07",
    "'樱' = 38 08",
    "'子' = 38 09",
    "'小' = 38 0A",
    "'智' = 38 0B",
    "'妙' = 38 0C",
    "'蛙' = 38 0D",
    "'花' = 38 0E",
    "",
])

SAMPLE_FONTS_C = "const u8 gFontNormalLatinGlyphWidths[] = {%s};\n" % ", ".join(["6"] * 256)


class LocalizeChineseTests(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.root = Path(self._tmp.name)
        self.tree = self.root / "tree"
        self.cat = self.root / "cat"
        (self.tree / "src/data/easy_chat").mkdir(parents=True)
        (self.tree / "src/data/text").mkdir(parents=True)
        (self.tree / "data/text").mkdir(parents=True)
        (self.tree / "charmap.txt").write_text(SAMPLE_CHARMAP, encoding="utf-8")
        (self.tree / "src/fonts.c").write_text(SAMPLE_FONTS_C, encoding="utf-8")

    @staticmethod
    def sha(text: str) -> str:
        return hashlib.sha1(text.encode("utf-8")).hexdigest()[:10]

    def test_chinese_charset_size_and_widths(self):
        cs = localize_chinese.ChineseCharset(self.tree)
        # '皮卡丘' -> 3 * 2 = 6 bytes, 3 * 12 = 36 px
        self.assertEqual(cs.size("皮卡丘"), 6)
        self.assertEqual(cs.widest("皮卡丘"), 36)
        # Mixed ASCII '01' + CJK '皮卡' -> 2*1 + 2*2 = 6 bytes, 2*6 + 2*12 = 36 px
        self.assertEqual(cs.size("皮卡01"), 6)
        self.assertEqual(cs.widest("皮卡01"), 36)
        self.assertEqual(cs.unknown_tokens("皮卡丘!"), [])
        self.assertEqual(cs.unknown_tokens("未知"), ["未", "知"])

    def test_pinyin_initial_gb2312_and_l2(self):
        self.assertEqual(localize_chinese.pinyin_initial("皮"), "P")
        self.assertEqual(localize_chinese.pinyin_initial("宝"), "B")
        self.assertEqual(localize_chinese.pinyin_initial("冥"), "M")
        self.assertEqual(localize_chinese.pinyin_initial("神"), "S")
        self.assertEqual(localize_chinese.pinyin_initial("!"), "")
        self.assertTrue(localize_chinese.pinyin_sort_key("皮卡丘").startswith("P "))

    def test_foreign_spans_skips_pt_br_and_keeps_zh_cn(self):
        src = (
            "#if CTR_LANG_PT_BR\n"
            'const u8 gText_Berry[] = _("FRUTA");\n'
            "#elif CTR_LANG_ZH_CN\n"
            'const u8 gText_Berry[] = _("BERRY");\n'
            "#else\n"
            'const u8 gText_Berry[] = _("OTHER");\n'
            "#endif\n"
        )
        spans = localize_chinese.c_texts_zh("src/strings.c", src)
        self.assertIn("gText_Berry", spans)
        self.assertEqual(spans["gText_Berry"][2], "BERRY")

    def test_compound_fields_in_berry_and_contest(self):
        berry_src = (
            'static const u8 sDesc[] = _("Desc");\n'
            "const struct Berry gBerries[] = {\n"
            '    [ITEM_CHERI_BERRY - FIRST_BERRY_INDEX] = {\n'
            '        .name = _("CHERI"),\n'
            "        .firmness = 1,\n"
            "    },\n};\n"
        )
        bsp = localize_chinese.c_texts_zh("src/berry.c", berry_src)
        self.assertEqual(bsp["sDesc"][2], "Desc")
        self.assertEqual(bsp["ITEM_CHERI_BERRY__name"][2], "CHERI")

        contest_src = (
            "const struct ContestPokemon gContestOpponents[] = {\n"
            "    [CONTEST_OPPONENT_JIMMY] = {\n"
            '        .trainerName = _("JIMMY"),\n'
            '        .nickname = _("POOCHY"),\n'
            "    },\n};\n"
        )
        csp = localize_chinese.c_texts_zh("src/data/contest_opponents.h", contest_src)
        self.assertEqual(csp["CONTEST_OPPONENT_JIMMY__trainerName"][2], "JIMMY")
        self.assertEqual(csp["CONTEST_OPPONENT_JIMMY__nickname"][2], "POOCHY")

    def test_apply_and_buffer_guard(self):
        species_src = 'const u8 gSpeciesNames[][11] = {\n    [SPECIES_PIKACHU] = _("PIKACHU"),\n};\n'
        (self.tree / "src/data/text/species_names.h").write_text(species_src, encoding="utf-8")
        (self.cat / "src/data/text").mkdir(parents=True)
        h = self.sha("PIKACHU")
        cat_file = self.cat / "src/data/text/species_names.h.txt"
        cat_file.write_text(f"[SPECIES_PIKACHU] {h}\n皮卡丘\n", encoding="utf-8")

        # Empty easy_chat dir -> should succeed without failing on missing easy chat files
        errors, _ = localize_chinese.validate_catalog(self.tree, self.cat)
        self.assertEqual(errors, [])

        # Exceeding 10-byte limit must be rejected (6 chars = 12 bytes > 10 bytes)
        cat_file.write_text(f"[SPECIES_PIKACHU] {h}\n皮卡丘皮卡丘\n", encoding="utf-8")
        errors, _ = localize_chinese.validate_catalog(self.tree, self.cat)
        self.assertTrue(any("exceeds C buffer limit 10" in e for e in errors))

        # Restore valid translation and test script application + marker
        cat_file.write_text(f"[SPECIES_PIKACHU] {h}\n皮卡丘\n", encoding="utf-8")
        inc_src = 'gText_Hi::\n\t.string "Hi, {PLAYER}!$"\n'
        (self.tree / "data/text/hi.inc").write_text(inc_src, encoding="utf-8")
        (self.cat / "data/text").mkdir(parents=True)
        ih = self.sha("Hi, {PLAYER}!$")
        (self.cat / "data/text/hi.inc.txt").write_text(f"[gText_Hi] {ih}\n皮卡丘，{ '{PLAYER}' }!$\n", encoding="utf-8")

        nfiles, nentries = localize_chinese.apply_catalog(self.tree, self.cat)
        self.assertEqual(nfiles, 2)
        self.assertEqual(nentries, 2)
        self.assertIn('_("皮卡丘")', (self.tree / "src/data/text/species_names.h").read_text(encoding="utf-8"))
        self.assertIn('.string "皮卡丘，{PLAYER}!$"', (self.tree / "data/text/hi.inc").read_text(encoding="utf-8"))
        self.assertEqual((self.tree / ".emerald3ds-locale").read_text(encoding="utf-8"), "ZH-CN\n")

    def test_easy_chat_pinyin_reordering(self):
        # Set up minimal Easy Chat files + species/moves to test Pinyin bucketing
        (self.tree / "src/data/text/species_names.h").write_text(
            'const u8 gSpeciesNames[][11] = {\n'
            '    [SPECIES_PIKACHU] = _("皮卡丘"),\n'
            '    [SPECIES_BULBASAUR] = _("妙蛙种子"),\n'
            '};\n',
            encoding="utf-8",
        )
        (self.tree / "src/data/text/move_names.h").write_text(
            'const u8 gMoveNames[][13] = {\n    [MOVE_TACKLE] = _("撞击"),\n};\n',
            encoding="utf-8",
        )
        (self.tree / "src/data/easy_chat/easy_chat_group_actions.h").write_text(
            'const u8 gEasyChatWord_Hit[] = _("打");\n'
            'const u8 gEasyChatWord_Run[] = _("爱");\n'
            'const struct EasyChatWordInfo gEasyChatGroup_Actions[] = {\n'
            '    [EC_INDEX(EC_WORD_HIT)] =\n'
            '    {\n'
            '        .text = gEasyChatWord_Hit,\n'
            '        .alphabeticalOrder = EC_INDEX(EC_WORD_HIT),\n'
            '        .enabled = TRUE,\n'
            '    },\n'
            '    [EC_INDEX(EC_WORD_RUN)] =\n'
            '    {\n'
            '        .text = gEasyChatWord_Run,\n'
            '        .alphabeticalOrder = EC_INDEX(EC_WORD_RUN),\n'
            '        .enabled = TRUE,\n'
            '    },\n'
            '};\n',
            encoding="utf-8",
        )
        letter_blocks = ['#include "easy_chat.h"', 'const u16 gEasyChatWordsByLetter_Others[] = {\n};']
        for ch in "ABCDEFGHIJKLMNOPQRSTUVWXYZ":
            body = ""
            if ch == "A":
                body = "\n    EC_WORD_HIT,"
            elif ch == "D":
                body = "\n    EC_WORD_RUN,"
            letter_blocks.append(f'const u16 gEasyChatWordsByLetter_{ch}[] = {{{body}\n}};')
        (self.tree / "src/data/easy_chat/easy_chat_words_by_letter.h").write_text(
            "\n".join(letter_blocks) + "\n",
            encoding="utf-8",
        )
        import easy_chat_order
        orig_sort_key = easy_chat_order.sort_key
        try:
            easy_chat_order.sort_key = localize_chinese.pinyin_sort_key
            words, groups = easy_chat_order.word_texts(self.tree)
            easy_chat_order.reorder_groups(groups)
            easy_chat_order.reorder_letters(self.tree, words)
        finally:
            easy_chat_order.sort_key = orig_sort_key

        by_letter = (self.tree / "src/data/easy_chat/easy_chat_words_by_letter.h").read_text(encoding="utf-8")
        # '爱' (A) moves under _A[], '打' (D) moves under _D[]
        a_block = by_letter.split("gEasyChatWordsByLetter_A[]")[1].split("};")[0]
        d_block = by_letter.split("gEasyChatWordsByLetter_D[]")[1].split("};")[0]
        self.assertIn("EC_WORD_RUN", a_block)
        self.assertIn("EC_WORD_HIT", d_block)


if __name__ == "__main__":
    unittest.main()
