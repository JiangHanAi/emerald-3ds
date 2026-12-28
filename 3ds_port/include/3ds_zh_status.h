#ifndef CTR_ZH_STATUS_H
#define CTR_ZH_STATUS_H

#include "3ds_zh_text.h"

/* The five battle pills, followed by the two party/summary-only ailments.
 * Full labels use two 9x9 foreground glyphs from our own small Chinese font.
 * Older 4bpp sprites have only six interior rows; callers may reduce this mask.
 * The ASCII HP bar artwork is deliberately not a status label. */
#define CTR_ZH_STATUS_COUNT 7u
#define CTR_ZH_STATUS_WIDTH 19u
#define CTR_ZH_STATUS_HEIGHT 9u
typedef const unsigned char *(*CtrZhStatusFont)(bool small, uint16_t index);

static inline bool CtrZhStatusMask(unsigned status, CtrZhStatusFont load,
    uint8_t out[CTR_ZH_STATUS_WIDTH * CTR_ZH_STATUS_HEIGHT])
{
    static const uint32_t cps[CTR_ZH_STATUS_COUNT][2] = {
        {0x4E2Du, 0x6BD2u}, /* 中毒 */
        {0x9EBBu, 0x75F9u}, /* 麻痹 */
        {0x7761u, 0x7720u}, /* 睡眠 */
        {0x51B0u, 0x51BBu}, /* 冰冻 */
        {0x70E7u, 0x4F24u}, /* 烧伤 */
        {0x75C5u, 0x6BD2u}, /* 病毒 */
        {0x6FD2u, 0x6B7Bu}, /* 濒死 */
    };
    const unsigned char *glyphs[2];
    if (status >= CTR_ZH_STATUS_COUNT || !load || !out)
        return false;
    for (unsigned i = 0; i < 2; ++i)
    {
        int index = CtrZh_CodepointToIndex(cps[status][i]);
        if (index < 0 || !(glyphs[i] = load(true, (uint16_t)index)))
            return false;
    }
    for (unsigned y = 0; y < CTR_ZH_STATUS_HEIGHT; ++y)
        for (unsigned x = 0; x < CTR_ZH_STATUS_WIDTH; ++x)
        {
            if (x == 9)
                out[y * CTR_ZH_STATUS_WIDTH + x] = 0;
            else
            {
                unsigned gx = x < 9 ? x : x - 10, gy = y + 3;
                const unsigned char *g = glyphs[x > 9];
                unsigned byte = g[((gy / 8) * 2 + gx / 8) * 16
                                 + (gy % 8) * 2 + ((gx % 8) < 4)];
                out[y * CTR_ZH_STATUS_WIDTH + x] =
                    ((byte >> (6 - 2 * (gx % 4))) & 3u) == 1u;
            }
        }
    return true;
}

#endif
