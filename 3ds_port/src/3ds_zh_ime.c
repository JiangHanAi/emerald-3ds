/*
 * 简体中文下屏全拼检索引擎与双字节安全编辑实现（纯 C99、SDK 无关）。
 * 供游戏编译单元（3ds_naming_view.inc / 3ds_bottom_ui.c）及宿主单测共享。
 */

#include "3ds_zh_ime.h"
#include "3ds_zh_text.h"

#include <string.h>

static uint16_t ReadU16LE(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8u));
}

static uint32_t ReadU32LE(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8u)
         | ((uint32_t)p[2] << 16u)
         | ((uint32_t)p[3] << 24u);
}

static const uint8_t *SylAt(const CtrZhIme *ime, uint32_t idx)
{
    return ime->syllables + (size_t)idx * CTR_ZH_IME_SYLLABLE_SIZE;
}

static CtrZhPinyinEntry EntryAt(const CtrZhIme *ime, uint32_t idx)
{
    const uint8_t *p = ime->entries + (size_t)idx * CTR_ZH_IME_ENTRY_SIZE;
    CtrZhPinyinEntry e;

    e.lead = p[0];
    e.trail = p[1];
    e.glyphIndex = ReadU16LE(p + 2u);
    return e;
}

static bool IsLowerAscii(uint8_t ch)
{
    return ch >= (uint8_t)'a' && ch <= (uint8_t)'z';
}

static bool ValidateSyllableText(const uint8_t py[8], size_t *lenOut)
{
    size_t len = 0u;

    while (len < 8u && py[len] != 0u)
    {
        if (!IsLowerAscii(py[len]))
            return false;
        ++len;
    }
    if (len == 0u || len > CTR_ZH_IME_MAX_PINYIN)
        return false;
    for (size_t i = len; i < 8u; ++i)
    {
        if (py[i] != 0u)
            return false;
    }
    if (lenOut != NULL)
        *lenOut = len;
    return true;
}

bool CtrZhIme_Bind(CtrZhIme *ime, const uint8_t *blob, size_t size)
{
    uint16_t version;
    uint16_t sylCount;
    uint32_t entryCount;
    size_t sylBytes;
    size_t entryBytes;
    const uint8_t *syls;
    const uint8_t *entries;

    if (ime == NULL)
        return false;
    memset(ime, 0, sizeof(*ime));
    if (blob == NULL || size < CTR_ZH_IME_HEADER_SIZE)
        return false;
    if (blob[0] != (uint8_t)CTR_ZH_IME_MAGIC0
     || blob[1] != (uint8_t)CTR_ZH_IME_MAGIC1
     || blob[2] != (uint8_t)CTR_ZH_IME_MAGIC2
     || blob[3] != (uint8_t)CTR_ZH_IME_MAGIC3)
        return false;

    version = ReadU16LE(blob + 4u);
    sylCount = ReadU16LE(blob + 6u);
    entryCount = ReadU32LE(blob + 8u);
    if (version != CTR_ZH_IME_VERSION || sylCount == 0u || sylCount > 4096u
     || entryCount == 0u || entryCount > 65535u)
        return false;

    sylBytes = (size_t)sylCount * CTR_ZH_IME_SYLLABLE_SIZE;
    entryBytes = (size_t)entryCount * CTR_ZH_IME_ENTRY_SIZE;
    if (size != CTR_ZH_IME_HEADER_SIZE + sylBytes + entryBytes)
        return false;

    syls = blob + CTR_ZH_IME_HEADER_SIZE;
    entries = syls + sylBytes;

    for (uint32_t i = 0u; i < sylCount; ++i)
    {
        const uint8_t *cur = syls + (size_t)i * CTR_ZH_IME_SYLLABLE_SIZE;
        uint16_t off = ReadU16LE(cur + 8u);
        uint16_t cnt = ReadU16LE(cur + 10u);

        if (!ValidateSyllableText(cur, NULL))
            return false;
        if (cnt == 0u || (uint32_t)off + (uint32_t)cnt > entryCount)
            return false;
        if (i > 0u)
        {
            const uint8_t *prev = syls + (size_t)(i - 1u) * CTR_ZH_IME_SYLLABLE_SIZE;

            if (memcmp(prev, cur, 8u) >= 0)
                return false;
        }
    }

    for (uint32_t i = 0u; i < entryCount; ++i)
    {
        const uint8_t *p = entries + (size_t)i * CTR_ZH_IME_ENTRY_SIZE;
        uint16_t glyph = ReadU16LE(p + 2u);
        uint16_t decoded = 0u;

        if (!CtrZh_DecodePair(p[0], p[1], &decoded) || decoded != glyph)
            return false;
    }

    ime->syllables = syls;
    ime->entries = entries;
    ime->syllableCount = sylCount;
    ime->entryCount = entryCount;
    return true;
}

static bool StartsWith(const uint8_t syl[8], const char *prefix, size_t prefixLen)
{
    for (size_t i = 0u; i < prefixLen; ++i)
    {
        if (syl[i] != (uint8_t)prefix[i])
            return false;
    }
    return true;
}

static bool ExactMatch(const uint8_t syl[8], const char *prefix, size_t prefixLen)
{
    return StartsWith(syl, prefix, prefixLen) && (prefixLen == 8u || syl[prefixLen] == 0u);
}

static uint32_t LowerBoundSyllable(const CtrZhIme *ime, const char *prefix, size_t prefixLen)
{
    uint32_t lo = 0u;
    uint32_t hi = ime->syllableCount;

    while (lo < hi)
    {
        uint32_t mid = lo + (hi - lo) / 2u;
        const uint8_t *syl = SylAt(ime, mid);
        int cmp = memcmp(syl, prefix, prefixLen);

        if (cmp < 0)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return lo;
}

static bool MarkSeen(uint8_t *seen, uint16_t glyphIndex)
{
    uint32_t byteIdx = (uint32_t)glyphIndex >> 3u;
    uint8_t bit = (uint8_t)(1u << (glyphIndex & 7u));

    if ((uint32_t)glyphIndex >= CTR_ZH_GLYPH_COUNT)
        return false;
    if ((seen[byteIdx] & bit) != 0u)
        return false;
    seen[byteIdx] |= bit;
    return true;
}

static void EmitCandidate(const CtrZhPinyinEntry *entry, uint8_t *seen,
                          CtrZhPinyinEntry *out, size_t maxOut, size_t pageOffset,
                          size_t *totalCount, size_t *writtenCount)
{
    if (!MarkSeen(seen, entry->glyphIndex))
        return;
    if (*totalCount >= pageOffset && out != NULL && *writtenCount < maxOut)
    {
        out[*writtenCount] = *entry;
        ++(*writtenCount);
    }
    ++(*totalCount);
}

size_t CtrZhIme_Query(const CtrZhIme *ime, const char *pinyin,
                      CtrZhPinyinEntry *out, size_t maxOut,
                      size_t pageOffset, size_t *totalOut)
{
    size_t pyLen = 0u;
    uint32_t lo;
    uint32_t hi;
    uint32_t prefixStart;
    uint16_t maxPrefixCount = 0u;
    size_t total = 0u;
    size_t written = 0u;
    uint8_t seen[(CTR_ZH_GLYPH_COUNT + 7u) / 8u];

    if (totalOut != NULL)
        *totalOut = 0u;
    if (ime == NULL || ime->syllables == NULL || ime->entries == NULL || pinyin == NULL)
        return 0u;

    while (pinyin[pyLen] != '\0')
    {
        if (pyLen >= CTR_ZH_IME_MAX_PINYIN || !IsLowerAscii((uint8_t)pinyin[pyLen]))
            return 0u;
        ++pyLen;
    }
    if (pyLen == 0u)
        return 0u;

    lo = LowerBoundSyllable(ime, pinyin, pyLen);
    hi = lo;
    while (hi < ime->syllableCount && StartsWith(SylAt(ime, hi), pinyin, pyLen))
        ++hi;
    if (lo == hi)
        return 0u;

    memset(seen, 0, sizeof(seen));
    prefixStart = lo;

    /* 1. 精确匹配音节的候选字始终排在最前（严格保留字频顺序）。 */
    if (ExactMatch(SylAt(ime, lo), pinyin, pyLen))
    {
        const uint8_t *syl = SylAt(ime, lo);
        uint16_t off = ReadU16LE(syl + 8u);
        uint16_t cnt = ReadU16LE(syl + 10u);

        for (uint16_t i = 0u; i < cnt; ++i)
        {
            CtrZhPinyinEntry e = EntryAt(ime, (uint32_t)off + i);
            EmitCandidate(&e, seen, out, maxOut, pageOffset, &total, &written);
        }
        prefixStart = lo + 1u;
    }

    /* 2. 其余前缀音节按频位轮询（先各取第 0 位高频字，再取第 1 位...），提升简拼/短前缀命中体验。 */
    for (uint32_t s = prefixStart; s < hi; ++s)
    {
        uint16_t cnt = ReadU16LE(SylAt(ime, s) + 10u);

        if (cnt > maxPrefixCount)
            maxPrefixCount = cnt;
    }
    for (uint16_t rank = 0u; rank < maxPrefixCount; ++rank)
    {
        for (uint32_t s = prefixStart; s < hi; ++s)
        {
            const uint8_t *syl = SylAt(ime, s);
            uint16_t off = ReadU16LE(syl + 8u);
            uint16_t cnt = ReadU16LE(syl + 10u);

            if (rank < cnt)
            {
                CtrZhPinyinEntry e = EntryAt(ime, (uint32_t)off + rank);
                EmitCandidate(&e, seen, out, maxOut, pageOffset, &total, &written);
            }
        }
    }

    if (totalOut != NULL)
        *totalOut = total;
    return written;
}

size_t CtrZhIme_ByteLen(const uint8_t *buf, size_t maxBytes)
{
    size_t len = 0u;

    if (buf == NULL)
        return 0u;
    while (len < maxBytes && buf[len] != CTR_ZH_IME_EOS)
        ++len;
    return len;
}

size_t CtrZhIme_NextCharOffset(const uint8_t *buf, size_t maxBytes, size_t bytePos)
{
    size_t len = CtrZhIme_ByteLen(buf, maxBytes);

    if (bytePos >= len)
        return len;
    if (bytePos + 1u < len && CtrZh_IsPair(buf[bytePos], buf[bytePos + 1u]))
        return bytePos + 2u;
    return bytePos + 1u;
}

size_t CtrZhIme_CharCount(const uint8_t *buf, size_t maxBytes)
{
    size_t len = CtrZhIme_ByteLen(buf, maxBytes);
    size_t pos = 0u;
    size_t count = 0u;

    while (pos < len)
    {
        pos = CtrZhIme_NextCharOffset(buf, len, pos);
        ++count;
    }
    return count;
}

size_t CtrZhIme_PrevCharOffset(const uint8_t *buf, size_t maxBytes, size_t bytePos)
{
    size_t len = CtrZhIme_ByteLen(buf, maxBytes);
    size_t pos = 0u;
    size_t prev = 0u;

    if (bytePos > len)
        bytePos = len;
    while (pos < bytePos)
    {
        prev = pos;
        pos = CtrZhIme_NextCharOffset(buf, len, pos);
    }
    return prev;
}

size_t CtrZhIme_SnapCharOffset(const uint8_t *buf, size_t maxBytes, size_t bytePos)
{
    size_t len = CtrZhIme_ByteLen(buf, maxBytes);
    size_t pos = 0u;

    if (bytePos >= len)
        return len;
    while (pos < len)
    {
        size_t next = CtrZhIme_NextCharOffset(buf, len, pos);

        if (bytePos < next)
            return pos;
        pos = next;
    }
    return len;
}

bool CtrZhIme_CanAppendZh(const uint8_t *buf, size_t maxBytes)
{
    return CtrZhIme_ByteLen(buf, maxBytes) + 2u <= maxBytes;
}

bool CtrZhIme_CanAppendSingle(const uint8_t *buf, size_t maxBytes)
{
    return CtrZhIme_ByteLen(buf, maxBytes) + 1u <= maxBytes;
}

bool CtrZhIme_CanWriteAt(const uint8_t *buf, size_t maxBytes, size_t caretBytes, size_t count)
{
    size_t len;
    size_t pos;
    size_t oldLen;

    if (buf == NULL || (count != 1u && count != 2u))
        return false;
    len = CtrZhIme_ByteLen(buf, maxBytes);
    pos = CtrZhIme_SnapCharOffset(buf, maxBytes, caretBytes);
    if (pos >= len)
        return len + count <= maxBytes;
    oldLen = CtrZhIme_NextCharOffset(buf, len, pos) - pos;
    return (len - oldLen + count) <= maxBytes;
}

bool CtrZhIme_WriteAt(uint8_t *buf, size_t maxBytes, size_t *caretBytes,
                      const uint8_t *bytes, size_t count)
{
    size_t len;
    size_t pos;
    size_t oldLen;
    size_t newLen;

    if (buf == NULL || bytes == NULL || (count != 1u && count != 2u))
        return false;
    if (count == 1u && bytes[0] == CTR_ZH_IME_EOS)
        return false;
    if (count == 2u && !CtrZh_IsPair(bytes[0], bytes[1]))
        return false;

    len = CtrZhIme_ByteLen(buf, maxBytes);
    pos = (caretBytes != NULL) ? CtrZhIme_SnapCharOffset(buf, maxBytes, *caretBytes) : len;

    if (pos >= len)
    {
        if (len + count > maxBytes)
            return false;
        memcpy(buf + len, bytes, count);
        newLen = len + count;
    }
    else
    {
        oldLen = CtrZhIme_NextCharOffset(buf, len, pos) - pos;
        newLen = len - oldLen + count;
        if (newLen > maxBytes)
            return false;
        if (count != oldLen && pos + oldLen < len)
            memmove(buf + pos + count, buf + pos + oldLen, len - (pos + oldLen));
        memcpy(buf + pos, bytes, count);
    }

    if (newLen < maxBytes)
        memset(buf + newLen, CTR_ZH_IME_EOS, maxBytes - newLen);
    if (caretBytes != NULL)
        *caretBytes = pos + count;
    return true;
}

bool CtrZhIme_DeleteBefore(uint8_t *buf, size_t maxBytes, size_t *caretBytes)
{
    size_t len;
    size_t pos;
    size_t prev;
    size_t removed;
    size_t newLen;

    if (buf == NULL || maxBytes == 0u)
        return false;
    len = CtrZhIme_ByteLen(buf, maxBytes);
    if (len == 0u)
        return false;

    pos = (caretBytes != NULL) ? CtrZhIme_SnapCharOffset(buf, maxBytes, *caretBytes) : len;
    if (pos == 0u)
        return false;

    prev = CtrZhIme_PrevCharOffset(buf, len, pos);
    removed = pos - prev;
    if (removed == 0u)
        return false;

    newLen = len - removed;
    if (pos < len)
        memmove(buf + prev, buf + pos, len - pos);
    if (newLen < maxBytes)
        memset(buf + newLen, CTR_ZH_IME_EOS, maxBytes - newLen);
    if (caretBytes != NULL)
        *caretBytes = prev;
    return true;
}

size_t CtrZhIme_SafeTruncate(uint8_t *buf, size_t maxBytes)
{
    size_t len = CtrZhIme_ByteLen(buf, maxBytes);
    size_t pos = 0u;

    if (buf == NULL)
        return 0u;
    while (pos < len)
    {
        if (CtrZh_IsLeadByte(buf[pos]))
        {
            if (pos + 1u < len && CtrZh_IsPair(buf[pos], buf[pos + 1u]))
            {
                pos += 2u;
                continue;
            }
            /* 末尾孤立或非法前导字节：安全截断，杜绝半个汉字残留。 */
            break;
        }
        ++pos;
    }
    if (pos < maxBytes)
        memset(buf + pos, CTR_ZH_IME_EOS, maxBytes - pos);
    return pos;
}
