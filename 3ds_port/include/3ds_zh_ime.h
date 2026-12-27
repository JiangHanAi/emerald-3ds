#ifndef CTR_ZH_IME_H
#define CTR_ZH_IME_H

/*
 * 简体中文下屏全拼输入法核心引擎与双字节安全编辑原语（纯 C99、SDK 无关）。
 *
 * - 解析由 3ds_port/scripts/gen_zh_pinyin.py 生成的 romfs/engine/fonts/zh_pinyin.bin（ZPY1 格式）；
 * - 提供精确音节优先 + 前缀按字频轮询合并的候选字检索，使用栈定位集 O(1) 去重、零堆分配；
 * - 提供面向 pokeemerald 0xFF 终止（EOS）命名缓冲区的双字节边界导航、安全写入/替换、
 *   整字退格与防半字截断原语，供游戏侧 naming_screen 与下屏原生键盘共同复用。
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CTR_ZH_IME_MAGIC0 'Z'
#define CTR_ZH_IME_MAGIC1 'P'
#define CTR_ZH_IME_MAGIC2 'Y'
#define CTR_ZH_IME_MAGIC3 '1'
#define CTR_ZH_IME_VERSION 1u
#define CTR_ZH_IME_HEADER_SIZE 16u
#define CTR_ZH_IME_SYLLABLE_SIZE 12u
#define CTR_ZH_IME_ENTRY_SIZE 4u
#define CTR_ZH_IME_MAX_PINYIN 6u
#define CTR_ZH_IME_EOS 0xFFu

typedef struct
{
    uint8_t lead;
    uint8_t trail;
    uint16_t glyphIndex;
} CtrZhPinyinEntry;

typedef struct
{
    const uint8_t *syllables;
    const uint8_t *entries;
    uint16_t syllableCount;
    uint32_t entryCount;
} CtrZhIme;

/* ── ZPY1 索引绑定与拼音检索 ───────────────────────────────────────────── */

/* 校验并绑定 ZPY1 内存镜像（零拷贝）；校验失败时清空 ime 并返回 false。 */
bool CtrZhIme_Bind(CtrZhIme *ime, const uint8_t *blob, size_t size);

/*
 * 按无声调小写拼音（1..6 位 a-z）查询候选汉字：
 *   - 精确匹配音节的全部候选字按字频顺序排在最前；
 *   - 其余前缀匹配音节按同频位轮询（rank 0, 1, 2...）依次补齐并去重；
 *   - 从逻辑下标 pageOffset 起最多写入 maxOut 项至 out，返回实际写入条数；
 *   - 若 totalOut 非 NULL，写入去重后的匹配总条数（即使 out == NULL 也可用于统计总数）。
 */
size_t CtrZhIme_Query(const CtrZhIme *ime, const char *pinyin,
                      CtrZhPinyinEntry *out, size_t maxOut,
                      size_t pageOffset, size_t *totalOut);

/* ── GBA 0xFF 终止缓冲区的双字节安全编辑原语 ────────────────────────────── */

/* 返回首个 EOS (0xFF) 之前的字节数（上限 maxBytes）。 */
size_t CtrZhIme_ByteLen(const uint8_t *buf, size_t maxBytes);

/* 返回逻辑字符数（合法中文双字节计 1 字，其余单字节计 1 字）。 */
size_t CtrZhIme_CharCount(const uint8_t *buf, size_t maxBytes);

/* 从字符起始字节偏移 bytePos 前进一个逻辑字符（中文 +2，单字节 +1），上限为当前 ByteLen。 */
size_t CtrZhIme_NextCharOffset(const uint8_t *buf, size_t maxBytes, size_t bytePos);

/* 返回紧邻 bytePos 之前的逻辑字符起始字节偏移（bytePos == 0 时返回 0）。 */
size_t CtrZhIme_PrevCharOffset(const uint8_t *buf, size_t maxBytes, size_t bytePos);

/* 将任意字节偏移对齐到合法逻辑字符边界（若落在汉字次字节则回退至前导字节；超过长度则夹紧至 ByteLen）。 */
size_t CtrZhIme_SnapCharOffset(const uint8_t *buf, size_t maxBytes, size_t bytePos);

/* 检查在追加模式下是否仍可写入 1 个汉字（2 字节）或 1 个单字节字符。 */
bool CtrZhIme_CanAppendZh(const uint8_t *buf, size_t maxBytes);
bool CtrZhIme_CanAppendSingle(const uint8_t *buf, size_t maxBytes);

/*
 * 在指定光标位置（NULL 或 *caretBytes >= ByteLen 表示末尾追加，否则替换该逻辑字符）
 * 写入 1 字节（单字节字符）或 2 字节（合法中文双字节）。
 * 超过 maxBytes 或非法字节时保持 buf 不变并返回 false；成功时以 EOS 填充尾部并推进 *caretBytes。
 */
bool CtrZhIme_CanWriteAt(const uint8_t *buf, size_t maxBytes, size_t caretBytes, size_t count);
bool CtrZhIme_WriteAt(uint8_t *buf, size_t maxBytes, size_t *caretBytes,
                      const uint8_t *bytes, size_t count);

/*
 * 删除光标之前的一个完整逻辑字符（中文整字删 2 字节，ASCII 删 1 字节）：
 *   - caretBytes == NULL 或 *caretBytes >= ByteLen：删除末尾完整字符；
 *   - 0 < *caretBytes < ByteLen：删除光标前字符并将后续字节整体左移；
 *   - 光标为 0 或空串时返回 false。
 */
bool CtrZhIme_DeleteBefore(uint8_t *buf, size_t maxBytes, size_t *caretBytes);

/* 清理末尾孤立中文前导字节并将尾部统一写为 EOS，返回安全字节长度。 */
size_t CtrZhIme_SafeTruncate(uint8_t *buf, size_t maxBytes);

#endif /* CTR_ZH_IME_H */
