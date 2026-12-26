#!/usr/bin/env python3
"""Apply and verify the Simplified Chinese game-text catalogs (tools/locales/zh_cn/).

Targets a bootstrapped pokeemerald tree (build/upstream) whose patches 0001..0113
and charmap_zh.txt have already been staged:

    python tools/localize_chinese.py --tree build/upstream --check
    python tools/localize_chinese.py --tree build/upstream --status
    python tools/localize_chinese.py --tree build/upstream --show data/text/save.inc
    python tools/localize_chinese.py --tree build/upstream
"""
from __future__ import annotations

import argparse
import bisect
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CATALOG = ROOT / "tools" / "locales" / "zh_cn"
GENERATED = {"src/data/region_map/region_map_entries.h"}

sys.path.insert(0, str(ROOT / "tools"))
import easy_chat_order  # noqa: E402
import localize_portuguese as LP  # noqa: E402

# Constant glyph macros that Chinese prose naturally renders directly in Hanzi
# (e.g., "{PKMN} TRAINER" -> "宝可梦训练家", "{POKEBLOCK}" -> "宝可方块").
GLYPH_MACROS = frozenset({
    "PKMN", "POKEBLOCK", "LV", "PK", "ID", "NO",
    "UP_ARROW", "DOWN_ARROW", "LEFT_ARROW", "RIGHT_ARROW",
    "PLUS", "CIRCLE_DOT", "CLEAR", "CLEAR_TO",
})

# Exact byte capacity before EOS terminator (struct array length - 1).
NAME_BYTES = {
    "src/data/items.h": 13,
    "src/data/text/species_names.h": 10,
    "src/data/text/move_names.h": 12,
    "src/data/text/nature_names.h": 10,
    "src/data/pokemon/pokedex_entries.h": 11,
    "src/data/text/trainer_class_names.h": 12,
    "src/data/decoration/header.h": 15,
    "src/data/trainers.h": 10,
    "src/data/battle_frontier/battle_frontier_trainers.h": 7,
    "src/data/battle_frontier/battle_tent.h": 7,
    "src/data/battle_frontier/trainer_hill.h": 10,
}

NAME_PREFIX_BYTES = {
    "src/data/text/abilities.h": ("ABILITY_", 12),
    "src/battle_main.c": ("TYPE_", 6),
    "src/battle_message.c": ("TYPE_", 14),
}

FIELD_BYTES = {
    "src/berry.c": {"__name": 6},
    "src/data/contest_opponents.h": {"__trainerName": 7, "__nickname": 10},
    "src/data/trade.h": {"__nickname": 10, "__otName": 7},
}

FIELD_WIDTH = {
    "src/berry.c": {"__name": 36},
    "src/data/contest_opponents.h": {"__trainerName": 42, "__nickname": 60},
    "src/data/trade.h": {"__nickname": 60, "__otName": 42},
}

WIDEST_IN_FILE = set(LP.WIDEST_IN_FILE) | {
    "src/berry_fix_program.c",
    "src/mystery_event_msg.c",
    "src/mystery_gift_scripts.c",
    "src/data/credits.h",
    "src/data/text/species_names.h",
    "src/data/text/nature_names.h",
    "src/data/decoration/header.h",
    "src/data/decoration/description.h",
    "src/data/region_map/region_map_entries.h",
}

FILE_WIDTH = {
    "src/data/items.h": 80,
    "src/battle_message.c": LP.MESSAGE_BOX_WIDTH,
    "src/battle_main.c": 36,
    "src/data/text/species_names.h": 60,
    "src/data/trainers.h": 60,
    "src/data/battle_frontier/battle_frontier_trainers.h": 42,
    "src/data/battle_frontier/battle_tent.h": 42,
    "src/data/battle_frontier/trainer_hill.h": 60,
    "src/data/contest_opponents.h": 60,
}

# Preprocessor branches belonging exclusively to other ROM/language builds.
FOREIGN_BRANCH = re.compile(
    r"(?:"
    r"GAME_LANGUAGE\s*==\s*LANGUAGE_(?:SPANISH|FRENCH|ITALIAN|GERMAN|JAPANESE)"
    r"|\bCTR_LANG_PT_BR\b"
    r")"
)

# GB2312 Level-1 Hanzi Pinyin boundary table (sorted lexicographically in A..Z,
# omitting unused initials I/U/V) + explicit Level-2 / symbol table for Easy Chat.
_GB2312_PINYIN_BOUNDS = (
    (0xB0A1, "A"), (0xB0C5, "B"), (0xB2C1, "C"), (0xB4EE, "D"), (0xB6EA, "E"),
    (0xB7A2, "F"), (0xB8C1, "G"), (0xB9FE, "H"), (0xBBF7, "J"), (0xBFA6, "K"),
    (0xC0AC, "L"), (0xC2E8, "M"), (0xC4C3, "N"), (0xC5B6, "O"), (0xC5BE, "P"),
    (0xC6DA, "Q"), (0xC8BB, "R"), (0xC8F6, "S"), (0xCBFA, "T"), (0xCDDA, "W"),
    (0xCEF4, "X"), (0xD1B9, "Y"), (0xD4D1, "Z"), (0xD7FA, ""),
)

_PINYIN_L2_INITIAL = {
    "冥": "M", "咩": "M", "唔": "W", "啧": "Z", "喵": "M", "嗨": "H",
    "嗯": "E", "嘟": "D", "噗": "P", "彗": "H", "彷": "P", "榛": "Z",
    "毽": "J", "狃": "N", "狩": "S", "瑜": "Y", "蜥": "X", "蜻": "Q",
    "诶": "E", "负": "F", "負": "F", "鲶": "N", "鹦": "Y", "麒": "Q",
    "黏": "N", "啰": "L", "瞭": "L", "祐": "Y",
}


def pinyin_initial(ch: str) -> str:
    """Return 'A'..'Z' Pinyin initial for a Hanzi/ASCII letter, or '' for symbols."""
    if not ch:
        return ""
    up = ch.upper()
    if "A" <= up <= "Z":
        return up
    if ch in _PINYIN_L2_INITIAL:
        return _PINYIN_L2_INITIAL[ch]
    try:
        raw = ch.encode("gb2312")
    except UnicodeEncodeError:
        return ""
    if len(raw) == 2:
        code = (raw[0] << 8) | raw[1]
        for idx in range(len(_GB2312_PINYIN_BOUNDS) - 1):
            lo, letter = _GB2312_PINYIN_BOUNDS[idx]
            hi, _ = _GB2312_PINYIN_BOUNDS[idx + 1]
            if lo <= code < hi:
                return letter
    return ""


def pinyin_sort_key(text: str) -> str:
    """Sort key compatible with tools/easy_chat_order.py (A..Z bucket prefix)."""
    stripped = re.sub(r"\{[^}]*\}", "", text).strip()
    if not stripped:
        return " "
    ini = pinyin_initial(stripped[0])
    if ini:
        return ini + " " + stripped
    return stripped


class ChineseCharset:
    """Charmap (single-byte + 2-byte zh glyphs) and pixel/byte measurements."""

    def __init__(self, tree: Path):
        self.codes: dict[str, bytes] = {}
        self.names: set[str] = set()
        self.sizes: dict[str, int] = {}
        charmap_text = (tree / "charmap.txt").read_text(encoding="utf-8")
        zh_map = tree / "3ds_port" / "assets" / "fonts" / "charmap_zh.txt"
        if "@ Simplified Chinese" not in charmap_text and zh_map.is_file():
            charmap_text += "\n" + zh_map.read_text(encoding="utf-8")
        for line in charmap_text.splitlines():
            line = line.split("@")[0].strip()
            m = re.match(r"^'(.+)'\s*=\s*([0-9A-Fa-f]{2}(?:\s+[0-9A-Fa-f]{2})?)\b", line)
            if m:
                char = m.group(1)
                data = bytes(int(tok, 16) for tok in m.group(2).split())
                if char == "\\\\":
                    self.codes["\\"] = data
                else:
                    self.codes[char] = data
                continue
            m = re.match(r"^(\w+)\s*=\s*([0-9A-Fa-f ]+)$", line)
            if m:
                self.names.add(m.group(1))
                self.sizes[m.group(1)] = len(m.group(2).split())
        # Parse normal Latin font widths from src/fonts.c
        fonts_path = tree / "src/fonts.c"
        self.widths: list[int] = [6] * 256
        if fonts_path.is_file():
            fonts = fonts_path.read_text(encoding="utf-8")
            m = re.search(r"gFontNormalLatinGlyphWidths\[\]\s*=\s*\{(.*?)\};", fonts, re.S)
            if m:
                self.widths = [int(n) for n in re.findall(r"\b\d+\b", m.group(1))]
        # Chinese 12px glyphs (chinese_normal) advance width
        self.zh_width = 12

    def lines(self, text: str) -> list[list[str]]:
        out: list[list[str]] = [[]]
        i = 0
        while i < len(text):
            c = text[i]
            if c == "\\" and i + 1 < len(text):
                nxt = text[i + 1]
                if nxt in "nlp":
                    out.append([])
                    i += 2
                    continue
                if nxt in ("'", '"', "\\"):
                    out[-1].append(nxt)
                    i += 2
                    continue
            if c == "{":
                end = text.find("}", i)
                if end >= 0:
                    out[-1].append(text[i:end + 1])
                    i = end + 1
                    continue
            if c == "$" and i == len(text) - 1:
                i += 1
                continue
            out[-1].append(c)
            i += 1
        return out

    def width(self, line: list[str]) -> int:
        px = 0
        for item in line:
            if item.startswith("{"):
                words = item[1:-1].split()
                if words[:1] == ["CLEAR"] and len(words) > 1:
                    px += int(words[1], 0)
                elif words[:1] == ["CLEAR_TO"] and len(words) > 1:
                    px = max(px, int(words[1], 0))
                elif words:
                    px += LP.placeholder_width(words[0])
            else:
                code = self.codes.get(item)
                if code is None:
                    px += 6
                elif len(code) > 1:
                    px += self.zh_width
                else:
                    b = code[0]
                    px += self.widths[b] if b < len(self.widths) else 6
        return px

    def widest(self, text: str) -> int:
        return max(self.width(line) for line in self.lines(text))

    def size(self, text: str) -> int:
        """Encoded byte size in game memory (before EOS terminator)."""
        total = len(re.findall(r"\\[nlp]", text))
        for line in self.lines(text):
            for item in line:
                if item.startswith("{"):
                    total += sum(self.sizes.get(w, 1) for w in item[1:-1].split())
                else:
                    code = self.codes.get(item)
                    total += len(code) if code is not None else 1
        return total

    def unknown_tokens(self, text: str) -> list[str]:
        bad: list[str] = []
        for line in self.lines(text):
            for item in line:
                if item.startswith("{"):
                    words = item[1:-1].split()
                    if not words:
                        bad.append(item)
                    elif words[0] not in self.names and not re.fullmatch(r"(?:0x[0-9A-Fa-f]+|\d+)", words[0]):
                        bad.append(item)
                elif item not in self.codes:
                    bad.append(item)
        return bad


def runtime_placeholders(text: str) -> list[str]:
    """Placeholders excluding pure static glyph macros (PKMN, POKEBLOCK, etc.)."""
    tokens = re.findall(r"\{([^}]*)\}", text)
    return sorted(tok for tok in tokens if tok.split()[0] not in GLYPH_MACROS)


def foreign_spans(source: str) -> list[tuple[int, int]]:
    """Skip #if/#elif blocks belonging to ES/FR/IT/DE/JA/PT_BR builds."""
    spans: list[tuple[int, int]] = []
    if_re = re.compile(r"^\s*#\s*if\b(.*)$")
    elif_re = re.compile(r"^\s*#\s*elif\b(.*)$")
    else_re = re.compile(r"^\s*#\s*else\b")
    endif_re = re.compile(r"^\s*#\s*endif\b")
    pos = 0
    stack: list[list] = []
    for line in source.splitlines(keepends=True):
        nxt = pos + len(line)
        m_if = if_re.match(line)
        m_elif = elif_re.match(line)
        if m_if:
            cond = m_if.group(1)
            skip = bool(FOREIGN_BRANCH.search(cond) and "CTR_LANG_ZH_CN" not in cond and "!" not in cond)
            stack.append([pos if skip else None, skip])
        elif m_elif and stack:
            top = stack[-1]
            if top[1]:
                spans.append((top[0], pos))
            cond = m_elif.group(1)
            skip = bool(FOREIGN_BRANCH.search(cond) and "CTR_LANG_ZH_CN" not in cond and "!" not in cond)
            top[0] = pos if skip else None
            top[1] = skip
        elif else_re.match(line) and stack:
            top = stack[-1]
            if top[1]:
                spans.append((top[0], pos))
                top[0] = None
                top[1] = False
        elif endif_re.match(line) and stack:
            top = stack.pop()
            if top[1]:
                spans.append((top[0], nxt))
        pos = nxt
    return spans


def c_texts_zh(rel: str, source: str) -> dict[str, tuple[int, int, str]]:
    """Extract label -> (literal_span_start, literal_span_end, text) for zh_cn."""
    fspans = foreign_spans(source)

    def in_foreign(pos: int) -> bool:
        return any(a <= pos < b for a, b in fspans)

    if rel == "src/berry.c":
        masked = list(source)
        for a, b in fspans:
            for idx in range(a, b):
                if masked[idx] != "\n":
                    masked[idx] = " "
        out = dict(LP.c_texts("".join(masked)))
        for m in re.finditer(r"\[(ITEM_\w+)\s*-\s*FIRST_BERRY_INDEX\]\s*=\s*\{\s*\.name\s*=\s*_\(\"([^\"\n]*)\"\)", source):
            if not in_foreign(m.start()):
                s0 = source.index('_("', m.start()) + 3
                s1 = source.index('")', s0)
                # Preserve surrounding quotes span to match LP.c_texts convention (span covers quotes)
                out[m.group(1) + "__name"] = (s0 - 1, s1 + 1, m.group(2))
        return out

    if rel == "src/data/contest_opponents.h":
        out = {}
        for m in re.finditer(r"\[(CONTEST_OPPONENT_\w+)\]\s*=\s*\{", source):
            blk = m.group(1)
            end = source.find("\n    },", m.end())
            if end < 0:
                end = len(source)
            seg = source[m.end():end]
            base = m.end()
            for fm in re.finditer(r"\.(trainerName|nickname)\s*=\s*_\(\"([^\"\n]*)\"\)", seg):
                s0 = base + seg.index('_("', fm.start()) + 2
                s1 = base + seg.index('")', s0 - base + 1) + 1
                out[f"{blk}__{fm.group(1)}"] = (s0, s1, fm.group(2))
        return out

    if rel == "src/data/trade.h":
        out = {}
        str_pat = re.compile(
            r"\b(?:static\s+)?const\s+u8\s+(\w+)\s*\[\s*\]\s*=\s*_\(((?:\s*\"(?:[^\"\\]|\\.)*\")+)\s*\)\s*;"
        )
        for m in str_pat.finditer(source):
            if not in_foreign(m.start()):
                lits = re.findall(r"\"((?:[^\"\\]|\\.)*)\"", m.group(2))
                s0 = m.start(2) + (len(m.group(2)) - len(m.group(2).lstrip()))
                s1 = m.end(2)
                out[m.group(1)] = (s0, s1, "".join(lits))
        for m in re.finditer(r"\[(INGAME_TRADE_\w+)\]\s*=\s*\{(.*?)\n    \}", source, re.S):
            blk = m.group(1)
            seg = m.group(2)
            base = m.start(2)
            for fm in re.finditer(r"\.(nickname|otName)\s*=\s*_\(\"([^\"\n]*)\"\)", seg):
                s0 = base + seg.index('_("', fm.start()) + 2
                s1 = base + seg.index('")', s0 - base + 1) + 1
                out[f"{blk}__{fm.group(1)}"] = (s0, s1, fm.group(2))
        return out

    if rel == "src/data/battle_frontier/trainer_hill.h":
        out = {}
        for m in re.finditer(r'\.name\s*=\s*_\(("[^"\n]*")\)', source):
            if not in_foreign(m.start()):
                raw = m.group(1)[1:-1]
                lbl = "TRAINER_HILL_" + re.sub(r"[^A-Za-z0-9_]", "_", raw)
                out[lbl] = (m.start(1), m.end(1), raw)
        return out

    masked = list(source)
    for a, b in fspans:
        for idx in range(a, b):
            if masked[idx] != "\n":
                masked[idx] = " "
    return LP.c_texts("".join(masked))


def c_literal(text: str, indent: str = "\t") -> str:
    """Format translated string back into one or more adjacent C string literals."""
    pieces = re.split(r"(?<=\\[nlp])", text)
    pieces = [p for p in pieces if p]
    if not pieces:
        return '""'
    if len(pieces) == 1:
        return '"%s"' % pieces[0]
    return ('"\n' + indent + '"').join([''] + pieces)[2:] + '"'


def field_byte_cap(rel: str, label: str) -> int | None:
    if rel in NAME_BYTES:
        return NAME_BYTES[rel]
    if rel in NAME_PREFIX_BYTES:
        prefix, limit = NAME_PREFIX_BYTES[rel]
        if label.startswith(prefix):
            return limit
    if rel in FIELD_BYTES:
        for suffix, limit in FIELD_BYTES[rel].items():
            if label.endswith(suffix):
                return limit
    return None


def validate_catalog(tree: Path, catalog: Path) -> tuple[list[str], dict[Path, list[tuple[LP.Entry, tuple[int, int, str], bool]]]]:
    charset = ChineseCharset(tree)
    errors: list[str] = []
    files: dict[Path, list[tuple[LP.Entry, tuple[int, int, str], bool]]] = {}

    for path in sorted(catalog.rglob("*.txt")):
        rel = path.relative_to(catalog).with_suffix("").as_posix()
        if rel.startswith("referencia/"):
            continue
        source_path = tree / rel
        if not source_path.is_file():
            if rel in GENERATED:
                continue
            errors.append(f"{rel}: missing source file")
            continue
        source = source_path.read_text(encoding="utf-8")
        is_scr = LP.is_script(rel)
        spans = LP.inc_texts(source) if is_scr else c_texts_zh(rel, source)
        entries = LP.read_catalog(path)

        # Compute widest English width for WIDEST_IN_FILE checks
        en_widest = max((charset.widest(sp[2]) for sp in spans.values()), default=0)

        checked: list[tuple[LP.Entry, tuple[int, int, str], bool]] = []
        for entry in entries:
            sp = spans.get(entry.label)
            if sp is None:
                errors.append(f"{rel}:{entry.label}: label not found in {rel}")
                continue
            en_text = sp[2]
            digest = LP.text_hash(en_text)
            if entry.digest != digest:
                errors.append(
                    f"{rel}:{entry.label}: source changed (catalog {entry.digest}, source {digest})"
                )
                continue
            if '"' in entry.text:
                errors.append(f"{rel}:{entry.label}: illegal ASCII double-quote in {entry.text!r}")
                continue
            if is_scr and not entry.text.endswith("$"):
                errors.append(f"{rel}:{entry.label}: script entry missing trailing '$'")
                continue
            if not is_scr and entry.text.endswith("$") and not en_text.endswith("$"):
                errors.append(f"{rel}:{entry.label}: unexpected '$' in C string")
                continue
            if runtime_placeholders(en_text) != runtime_placeholders(entry.text):
                errors.append(
                    f"{rel}:{entry.label}: placeholders differ (en={runtime_placeholders(en_text)}, zh={runtime_placeholders(entry.text)})"
                )
                continue
            unknown = charset.unknown_tokens(entry.text)
            if unknown:
                errors.append(f"{rel}:{entry.label}: unknown glyph/token {unknown[:4]}")
                continue

            cap = field_byte_cap(rel, entry.label)
            if cap is not None:
                blen = charset.size(entry.text)
                if blen > cap:
                    errors.append(f"{rel}:{entry.label}: {blen} bytes exceeds C buffer limit {cap} ({entry.text!r})")
                    continue

            max_lines = LP.MAX_LINES.get(rel)
            if max_lines is not None and len(charset.lines(entry.text)) > max_lines:
                errors.append(f"{rel}:{entry.label}: exceeds {max_lines} lines")
                continue

            zw = charset.widest(entry.text)
            ew = charset.widest(en_text)
            fcap = None
            if rel in FIELD_WIDTH:
                for suffix, fw in FIELD_WIDTH[rel].items():
                    if entry.label.endswith(suffix):
                        fcap = fw
                        break
            if fcap is not None:
                lim = entry.width if entry.width is not None else fcap
                if zw > lim:
                    errors.append(f"{rel}:{entry.label}: field width {zw}px > {lim}px ({entry.text!r})")
                    continue
            elif rel in FILE_WIDTH:
                lim = FILE_WIDTH[rel]
                if entry.width is not None:
                    lim = entry.width
                elif rel == "src/battle_message.c":
                    lim = max(LP.MESSAGE_BOX_WIDTH, ew)
                if zw > lim:
                    errors.append(f"{rel}:{entry.label}: width {zw}px > limit {lim}px ({entry.text!r})")
                    continue
            elif is_scr:
                lim = max(LP.MESSAGE_BOX_WIDTH, ew)
                if zw > lim:
                    errors.append(f"{rel}:{entry.label}: line width {zw}px > {lim}px ({entry.text!r})")
                    continue
            elif rel in WIDEST_IN_FILE:
                lim = max(en_widest, entry.width or 0)
                if rel == "src/data/pokemon/pokedex_text.h":
                    lim = max(lim, 228)
                if zw > lim:
                    errors.append(f"{rel}:{entry.label}: width {zw}px > widest {lim}px ({entry.text!r})")
                    continue
            else:
                lim = max(ew, entry.width or 0)
                if zw > lim:
                    errors.append(f"{rel}:{entry.label}: C text width {zw}px > {lim}px ({entry.text!r})")
                    continue

            checked.append((entry, sp, is_scr))
        files[source_path] = checked

    return errors, files


def apply_catalog(tree: Path, catalog: Path) -> tuple[int, int]:
    if (tree / "charmap.txt").is_file() and (tree / "3ds_port" / "assets" / "fonts" / "charmap_zh.txt").is_file():
        import bootstrap
        bootstrap.stage_chinese_charmap(tree)
    errors, files = validate_catalog(tree, catalog)
    if errors:
        raise ValueError("Validation failed:\n  " + "\n  ".join(errors[:30]))

    changed_files = 0
    changed_entries = 0
    for source_path, items in files.items():
        if not items:
            continue
        source = source_path.read_text(encoding="utf-8")
        is_scr = items[0][2]
        if is_scr:
            lines = source.split("\n")
            replacements = []
            for entry, (start, end, _), _ in items:
                replacements.append((start, end, LP.inc_lines(entry.text)))
            # Apply from bottom to top so line indices remain valid
            for start, end, new_lines in sorted(replacements, key=lambda x: -x[0]):
                lines[start:end] = new_lines
                changed_entries += 1
            source_path.write_text("\n".join(lines), encoding="utf-8", newline="\n")
        else:
            # Byte/char offsets descending
            spans_to_apply = []
            for entry, (s0, s1, _), _ in items:
                # Determine indentation of line containing s0
                line_start = source.rfind("\n", 0, s0) + 1
                indent = re.match(r"[ \t]*", source[line_start:s0]).group(0) + " "
                spans_to_apply.append((s0, s1, c_literal(entry.text, indent=indent)))
            spans_to_apply.sort(key=lambda x: x[0])
            # Sanity non-overlap
            for (a0, a1, _), (b0, _, _) in zip(spans_to_apply, spans_to_apply[1:]):
                assert a1 <= b0, f"Overlapping span in {source_path}"
            buf = source
            for s0, s1, rep in reversed(spans_to_apply):
                buf = buf[:s0] + rep + buf[s1:]
                changed_entries += 1
            source_path.write_text(buf, encoding="utf-8", newline="\n")
        changed_files += 1

    # Reorder Easy Chat word lists using Pinyin initials (A..Z + Others)
    # so unlockedAlphabetWords[0..26][EC_MAX_WORDS_IN_GROUP] stay balanced and intuitive.
    by_letter = tree / "src/data/easy_chat/easy_chat_words_by_letter.h"
    if by_letter.is_file():
        orig_sort_key = easy_chat_order.sort_key
        try:
            easy_chat_order.sort_key = pinyin_sort_key
            words, groups = easy_chat_order.word_texts(tree)
            easy_chat_order.reorder_groups(groups)
            easy_chat_order.reorder_letters(tree, words)
        finally:
            easy_chat_order.sort_key = orig_sort_key

        btxt = by_letter.read_text(encoding="utf-8")
        for m in re.finditer(r"gEasyChatWordsByLetter_(\w+)\[\]\s*=\s*\{(.*?)\};", btxt, re.S):
            cnt = len(re.findall(r"\bEC_(?:WORD|POKEMON|POKEMON_NATIONAL|MOVE|MOVE2)\(", m.group(2)))
            if cnt > 270:
                raise ValueError(f"Easy Chat bucket {m.group(1)} has {cnt} words > EC_MAX_WORDS_IN_GROUP (270)")

    (tree / ".emerald3ds-locale").write_text("ZH-CN\n", encoding="utf-8")
    return changed_files, changed_entries


def status_report(tree: Path, catalog: Path) -> None:
    total_src = 0
    total_cat = 0
    for path in sorted(catalog.rglob("*.txt")):
        rel = path.relative_to(catalog).with_suffix("").as_posix()
        if rel.startswith("referencia/"):
            continue
        sp_path = tree / rel
        if not sp_path.is_file():
            continue
        src = sp_path.read_text(encoding="utf-8")
        spans = LP.inc_texts(src) if LP.is_script(rel) else c_texts_zh(rel, src)
        entries = LP.read_catalog(path)
        total_src += len(spans)
        total_cat += len(entries)
    print(f"zh_cn catalogs: {total_cat} translated / {total_src} extracted entries")


def show_file(tree: Path, rel: str) -> None:
    path = tree / rel
    if not path.is_file():
        raise SystemExit(f"Not found: {path}")
    src = path.read_text(encoding="utf-8")
    spans = LP.inc_texts(src) if LP.is_script(rel) else c_texts_zh(rel, src)
    for lbl, (_, _, txt) in spans.items():
        print(f"[{lbl}] {LP.text_hash(txt)}")
        print(txt)
        print()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tree", type=Path, required=True, help="bootstrapped pokeemerald tree")
    ap.add_argument("--catalog", type=Path, default=CATALOG, help="catalog directory (default tools/locales/zh_cn)")
    ap.add_argument("--check", action="store_true", help="validate catalogs without editing the tree")
    ap.add_argument("--status", action="store_true", help="print coverage statistics")
    ap.add_argument("--show", help="print extractable labels & SHA-1 hashes for a source file")
    args = ap.parse_args()

    tree = args.tree.resolve()
    catalog = args.catalog.resolve()
    if args.show:
        show_file(tree, args.show)
        return 0
    if args.status:
        status_report(tree, catalog)
        return 0
    if args.check:
        errors, files = validate_catalog(tree, catalog)
        total = sum(len(v) for v in files.values())
        if errors:
            for e in errors[:40]:
                print("ERROR:", e, file=sys.stderr)
            print(f"localize_chinese --check: FAILED ({len(errors)} error(s))", file=sys.stderr)
            return 1
        print(f"localize_chinese --check: OK ({total} entries across {len(files)} files)")
        return 0

    nfiles, nentries = apply_catalog(tree, catalog)
    print(f"localize_chinese: applied {nentries} entries across {nfiles} files")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
