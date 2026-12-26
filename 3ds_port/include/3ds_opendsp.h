#ifndef CTR_OPENDSP_H
#define CTR_OPENDSP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * 开源 OpenDSP（Cellenseres/OpenDSP v1.3.1）兜底辅助定义。
 * 本头文件与对应的 3ds_opendsp_decode.c 保持纯 C99、无 3DS SDK 依赖，
 * 以便宿主端（make verify / HOSTCC）严格编译验证。
 */

#define CTR_OPENDSP_ROMFS_PATH         "romfs:/engine/opendsp.cdc"
#define CTR_OPENDSP_DSP1_MAGIC_OFFSET  0x100u
#define CTR_OPENDSP_DSP1_SIZE_OFFSET   0x104u
#define CTR_OPENDSP_DSP1_MIN_SIZE      0x300u
#define CTR_OPENDSP_MAX_FIRMWARE_BYTES (1024u * 1024u)

/* OpenDSP DSP 扩展邮箱约定（对应上游 firmware/extension.h 与 sleep.h） */
#define CTR_OPENDSP_EXT_BASE         0x0D00u
#define CTR_OPENDSP_EXT_WORDS        0x0040u
#define CTR_OPENDSP_EXT_MAGIC0       0u
#define CTR_OPENDSP_EXT_MAGIC1       1u
#define CTR_OPENDSP_EXT_PROTOCOL     2u
#define CTR_OPENDSP_EXT_VERSION      3u
#define CTR_OPENDSP_EXT_CAPS_LO      4u
#define CTR_OPENDSP_EXT_CAPS_HI      5u
#define CTR_OPENDSP_EXT_ACK          6u
#define CTR_OPENDSP_EXT_STATUS       7u
#define CTR_OPENDSP_EXT_SEQUENCE     8u
#define CTR_OPENDSP_EXT_COMMAND      9u
#define CTR_OPENDSP_EXT_ARGS         10u
#define CTR_OPENDSP_EXT_ARG_WORDS    32u
#define CTR_OPENDSP_EXT_REPLY        42u
#define CTR_OPENDSP_EXT_REPLY_WORDS  16u

#define CTR_OPENDSP_EXT_MAGIC0_VALUE 0x4F44u /* 'OD' */
#define CTR_OPENDSP_EXT_MAGIC1_VALUE 0x5350u /* 'SP' */
#define CTR_OPENDSP_EXT_PROTOCOL_VER 1u

#define CTR_OPENDSP_CAP_SLEEP        (1u << 3)
#define CTR_OPENDSP_CMD_SLEEP_SET    4u
#define CTR_OPENDSP_EXT_OK           0u

#define CTR_OPENDSP_SLEEP_BYTES      0x24000u
#define CTR_OPENDSP_SLEEP_RESTORED   58u
#define CTR_OPENDSP_FCRAM_START      0x20000000u
#define CTR_OPENDSP_FCRAM_END        0x28000000u

/* 校验内存中的 DSP1 固件头（魔数与声明长度边界）。 */
bool CtrOpenDsp_IsValidImage(const void *image, size_t size);

/* 检查邮箱共享内存头是否为有效的 OpenDSP 协议区（wordCount 须覆盖头与参数区）。 */
bool CtrOpenDsp_MailboxIsValid(const uint16_t *words, size_t wordCount);

/* 从有效的 OpenDSP 邮箱读取固件能力位掩码；无效则返回 0。 */
uint32_t CtrOpenDsp_MailboxCaps(const uint16_t *words, size_t wordCount);

/* 校验 128 字节对齐与 FCRAM 范围，打包 EXT_CMD_SLEEP_SET 的 4 个 16 位参数。 */
bool CtrOpenDsp_BuildSleepArgs(uint32_t physAddr, uint32_t sizeBytes, uint16_t outArgs[4]);

#endif
