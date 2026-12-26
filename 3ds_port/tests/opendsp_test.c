#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "3ds_opendsp.h"

static void WriteLe32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xFFu);
    dst[1] = (uint8_t)((value >> 8) & 0xFFu);
    dst[2] = (uint8_t)((value >> 16) & 0xFFu);
    dst[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static void TestImageValidation(void)
{
    uint8_t buf[CTR_OPENDSP_DSP1_MIN_SIZE + 16];

    memset(buf, 0, sizeof(buf));
    assert(!CtrOpenDsp_IsValidImage(NULL, sizeof(buf)));
    assert(!CtrOpenDsp_IsValidImage(buf, CTR_OPENDSP_DSP1_MIN_SIZE - 1));
    assert(!CtrOpenDsp_IsValidImage(buf, sizeof(buf)));

    memcpy(buf + CTR_OPENDSP_DSP1_MAGIC_OFFSET, "DSP1", 4);
    WriteLe32(buf + CTR_OPENDSP_DSP1_SIZE_OFFSET, CTR_OPENDSP_DSP1_MIN_SIZE - 1);
    assert(!CtrOpenDsp_IsValidImage(buf, sizeof(buf)));

    WriteLe32(buf + CTR_OPENDSP_DSP1_SIZE_OFFSET, (uint32_t)(sizeof(buf) + 1));
    assert(!CtrOpenDsp_IsValidImage(buf, sizeof(buf)));

    WriteLe32(buf + CTR_OPENDSP_DSP1_SIZE_OFFSET, (uint32_t)sizeof(buf));
    assert(CtrOpenDsp_IsValidImage(buf, sizeof(buf)));
}

static void TestMailboxAndSleepArgs(void)
{
    uint16_t words[CTR_OPENDSP_EXT_WORDS];
    uint16_t args[4];

    memset(words, 0, sizeof(words));
    assert(!CtrOpenDsp_MailboxIsValid(NULL, CTR_OPENDSP_EXT_WORDS));
    assert(!CtrOpenDsp_MailboxIsValid(words, CTR_OPENDSP_EXT_WORDS));
    assert(CtrOpenDsp_MailboxCaps(words, CTR_OPENDSP_EXT_WORDS) == 0u);

    words[CTR_OPENDSP_EXT_MAGIC0] = CTR_OPENDSP_EXT_MAGIC0_VALUE;
    words[CTR_OPENDSP_EXT_MAGIC1] = CTR_OPENDSP_EXT_MAGIC1_VALUE;
    words[CTR_OPENDSP_EXT_PROTOCOL] = CTR_OPENDSP_EXT_PROTOCOL_VER;
    words[CTR_OPENDSP_EXT_CAPS_LO] = 0x000Bu;
    words[CTR_OPENDSP_EXT_CAPS_HI] = 0x0001u;
    assert(!CtrOpenDsp_MailboxIsValid(words, CTR_OPENDSP_EXT_REPLY - 1));
    assert(CtrOpenDsp_MailboxIsValid(words, CTR_OPENDSP_EXT_WORDS));
    assert(CtrOpenDsp_MailboxCaps(words, CTR_OPENDSP_EXT_WORDS) == 0x0001000Bu);

    assert(!CtrOpenDsp_BuildSleepArgs(0x20000080u, CTR_OPENDSP_SLEEP_BYTES, NULL));
    assert(!CtrOpenDsp_BuildSleepArgs(0x20000040u, CTR_OPENDSP_SLEEP_BYTES, args));
    assert(!CtrOpenDsp_BuildSleepArgs(0x1FFFFF80u, CTR_OPENDSP_SLEEP_BYTES, args));
    assert(!CtrOpenDsp_BuildSleepArgs(CTR_OPENDSP_FCRAM_END - CTR_OPENDSP_SLEEP_BYTES + 128u,
                                      CTR_OPENDSP_SLEEP_BYTES, args));
    assert(!CtrOpenDsp_BuildSleepArgs(0x20000000u, CTR_OPENDSP_SLEEP_BYTES - 128u, args));

    assert(CtrOpenDsp_BuildSleepArgs(0x21234580u, CTR_OPENDSP_SLEEP_BYTES, args));
    assert(args[0] == 0x2123u);
    assert(args[1] == 0x4580u);
    assert(args[2] == 0x0002u);
    assert(args[3] == 0x4000u);
}

static void TestVendoredFirmware(const char *path)
{
    FILE *fp = fopen(path, "rb");
    long length;
    uint8_t *buf;

    assert(fp != NULL);
    assert(fseek(fp, 0, SEEK_END) == 0);
    length = ftell(fp);
    assert(length >= (long)CTR_OPENDSP_DSP1_MIN_SIZE && length <= (long)CTR_OPENDSP_MAX_FIRMWARE_BYTES);
    rewind(fp);
    buf = malloc((size_t)length);
    assert(buf != NULL);
    assert(fread(buf, 1, (size_t)length, fp) == (size_t)length);
    fclose(fp);

    assert(CtrOpenDsp_IsValidImage(buf, (size_t)length));
    free(buf);
}

int main(int argc, char **argv)
{
    TestImageValidation();
    TestMailboxAndSleepArgs();
    if (argc > 1)
        TestVendoredFirmware(argv[1]);
    puts("PASS opendsp_test");
    return 0;
}
