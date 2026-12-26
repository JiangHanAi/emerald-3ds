#include "3ds_opendsp.h"

#include <string.h>

bool CtrOpenDsp_IsValidImage(const void *image, size_t size)
{
    const uint8_t *bytes = (const uint8_t *)image;
    uint32_t declared;

    if (bytes == NULL || size < CTR_OPENDSP_DSP1_MIN_SIZE || size > 0xFFFFFFFFu)
        return false;
    if (memcmp(bytes + CTR_OPENDSP_DSP1_MAGIC_OFFSET, "DSP1", 4) != 0)
        return false;
    declared = (uint32_t)bytes[CTR_OPENDSP_DSP1_SIZE_OFFSET]
               | ((uint32_t)bytes[CTR_OPENDSP_DSP1_SIZE_OFFSET + 1] << 8)
               | ((uint32_t)bytes[CTR_OPENDSP_DSP1_SIZE_OFFSET + 2] << 16)
               | ((uint32_t)bytes[CTR_OPENDSP_DSP1_SIZE_OFFSET + 3] << 24);
    return declared >= CTR_OPENDSP_DSP1_MIN_SIZE && (size_t)declared <= size;
}

bool CtrOpenDsp_MailboxIsValid(const uint16_t *words, size_t wordCount)
{
    if (words == NULL || wordCount < CTR_OPENDSP_EXT_REPLY)
        return false;
    return words[CTR_OPENDSP_EXT_MAGIC0] == CTR_OPENDSP_EXT_MAGIC0_VALUE
           && words[CTR_OPENDSP_EXT_MAGIC1] == CTR_OPENDSP_EXT_MAGIC1_VALUE
           && words[CTR_OPENDSP_EXT_PROTOCOL] == CTR_OPENDSP_EXT_PROTOCOL_VER;
}

uint32_t CtrOpenDsp_MailboxCaps(const uint16_t *words, size_t wordCount)
{
    if (!CtrOpenDsp_MailboxIsValid(words, wordCount))
        return 0;
    return ((uint32_t)words[CTR_OPENDSP_EXT_CAPS_HI] << 16)
           | (uint32_t)words[CTR_OPENDSP_EXT_CAPS_LO];
}

bool CtrOpenDsp_BuildSleepArgs(uint32_t physAddr, uint32_t sizeBytes, uint16_t outArgs[4])
{
    if (outArgs == NULL)
        return false;
    if ((physAddr & 127u) != 0u || sizeBytes != CTR_OPENDSP_SLEEP_BYTES)
        return false;
    if (physAddr < CTR_OPENDSP_FCRAM_START || physAddr > CTR_OPENDSP_FCRAM_END - sizeBytes)
        return false;

    outArgs[0] = (uint16_t)(physAddr >> 16);
    outArgs[1] = (uint16_t)(physAddr & 0xFFFFu);
    outArgs[2] = (uint16_t)(sizeBytes >> 16);
    outArgs[3] = (uint16_t)(sizeBytes & 0xFFFFu);
    return true;
}
