#ifndef CTR_ZH_TEXT_H
#define CTR_ZH_TEXT_H

/*
 * 简体中文双字节文本编解码与字库度量模块（纯 C99、SDK 无关）。
 *
 * 编码约定（详见 3ds_port/scripts/gen_zh_font.py 与 3ds_zh_font_data.h）：
 *   - 高位前缀：0x38..0x4B（仅 !isJapanese 模式下生效，零冲突保留全部欧文重音与日文假名）
 *   - 次字节  ：0x01..0xF6（每页 246 字，绝不与 0x00 空格或 0xF7..0xFF 控制符重合）
 *   - 字形编号：>= CTR_ZH_GLYPH_BASE 的内部字形号用于渲染管线分发
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "3ds_zh_font_data.h"

#define CTR_ZH_GLYPH_BASE 0x2000u
#define CTR_ZH_GLYPH_BYTES 64u

/* 判断单字节是否为中文前缀码（调用方在游戏文字中须先排除日文片段）。 */
bool CtrZh_IsLeadByte(uint8_t byte);

/* 判断两字节是否构成合法的中文字形编码（索引在 0..CTR_ZH_GLYPH_COUNT-1 范围内）。 */
bool CtrZh_IsPair(uint8_t lead, uint8_t trail);

/* 将合法双字节解码为字库切片索引；非中文或越界返回 false。 */
bool CtrZh_DecodePair(uint8_t lead, uint8_t trail, uint16_t *glyphIndexOut);

/* 将 Unicode 码点二分查找为字库切片索引；不在字库中返回 -1。 */
int CtrZh_CodepointToIndex(uint32_t codepoint);

/* 将 Unicode 码点编码为双字节游戏字符码；不在字库中返回 false。 */
bool CtrZh_EncodeCodepoint(uint32_t codepoint, uint8_t out[2]);

/* 按字形索引输出双字节游戏码；越界返回 false。 */
bool CtrZh_IndexToCode(uint16_t glyphIndex, uint8_t out[2]);

/* 判断 GBA FONT_* ID 是否应选用小号字库（FONT_SMALL=0 或 FONT_SMALL_NARROW=8）。 */
bool CtrZh_IsSmallFont(unsigned fontId);

/* 返回给定字体下中文字形的绘制像素宽度（10 或 12）与行高（13 或 15）。 */
unsigned CtrZh_GlyphWidth(unsigned fontId);
unsigned CtrZh_GlyphHeight(unsigned fontId);

/* 判断内部 glyphId（含 CTR_ZH_GLYPH_BASE 偏移或单字节标点）是否属于行首避头标点。 */
bool CtrZh_IsNoLineStartGlyph(uint16_t glyphId);

/* 按 UTF-8 从 `*cursor` 读取一个 Unicode 码点并前移指针；到串尾返回 0，非法字节序列返回 0xFFFD。 */
uint32_t CtrZh_NextUtf8Codepoint(const char **cursor);

/* 将原生 UI 英文原文映射为简体中文 UTF-8 字符串；未收录时原样返回。 */
const char *CtrZh_TranslateUi(const char *text);

#endif /* CTR_ZH_TEXT_H */
