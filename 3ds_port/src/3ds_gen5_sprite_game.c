/*
 * 五代动态战斗精灵，游戏侧每帧状态同步（3ds_gen5_sprite.h）。
 *
 * 从 pokeemerald 的战斗与队伍状态提取每个活跃战位（0..3）对应的：
 *   - 全国图鉴编号 SpeciesToNationalPokedexNum(species)
 *   - 形态编号 form_id（未知图腾 0..27、飘浮泡泡 0..3、代欧奇希斯 0/3）
 *   - 正/背面、异色判定、当前 GBA 缓冲帧与原始轮廓参考图元
 * 不引入任何 3DS SDK 头文件，仅通过 3ds_gen5_sprite.h 与原生纹理层通信。
 */

#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "main.h"
#include "data.h"
#include "pokemon.h"
#include "battle.h"
#include "battle_anim.h"
#include "graphics.h"
#include "palette.h"
#include "constants/battle.h"
#include "constants/species.h"

#include "port_platform.h"
#include "3ds_log.h"
#include "3ds_gen5_sprite.h"

typedef struct
{
    u8 tiles[CTR_GEN5_BUFFER_FRAMES * CTR_GEN5_GBA_FRAME_BYTES];
    u8 reference[CTR_GEN5_SLOTS][CTR_GEN5_GBA_FRAME_BYTES];
    u32 refKey[CTR_GEN5_SLOTS];
    bool8 refOk[CTR_GEN5_SLOTS];
} Gen5GameArena;

static Gen5GameArena *sGame;
static bool8 sWasInBattle;

static void EnsureGameArena(void)
{
    static bool8 sFailed;

    if (sGame != NULL || sFailed)
        return;
    sGame = calloc(1u, sizeof(*sGame));
    if (sGame == NULL)
    {
        sFailed = TRUE;
        CtrLog_Write(CTR_LOG_ERROR, "gen5 sprites: no game memory for %u bytes",
                     (unsigned)sizeof(*sGame));
    }
}

static const u8 *LoadMonReference(unsigned position, u16 species, u8 formId,
                                    bool8 player, bool8 deoxysSpeedForm)
{
    u32 key = ((u32)species << 10)
            | ((u32)formId << 2)
            | (player ? 2u : 0u)
            | (deoxysSpeedForm ? 1u : 0u);

    if (sGame->refKey[position] != key)
    {
        u16 picSpecies = species;
        const void *tilesLz;
        u32 size;
        u32 frameOffset = 0u;

        if (species == SPECIES_UNOWN)
            picSpecies = formId == 0u ? SPECIES_UNOWN : (u16)(SPECIES_UNOWN_B + formId - 1u);

        tilesLz = player ? gMonBackPicTable[picSpecies].data : gMonFrontPicTable[picSpecies].data;
        size = Port_UnlzAsset(tilesLz, sGame->tiles, sizeof(sGame->tiles));

        if (species == SPECIES_CASTFORM)
            frameOffset = (u32)(formId & 3u) * CTR_GEN5_GBA_FRAME_BYTES;
        else if (deoxysSpeedForm)
            frameOffset = CTR_GEN5_GBA_FRAME_BYTES;

        sGame->refKey[position] = key;
        sGame->refOk[position] = (size >= frameOffset + CTR_GEN5_GBA_FRAME_BYTES);
        if (sGame->refOk[position])
            memcpy(sGame->reference[position], sGame->tiles + frameOffset, CTR_GEN5_GBA_FRAME_BYTES);
    }
    return sGame->refOk[position] ? sGame->reference[position] : NULL;
}

static void BattleFrame(void)
{
    if (!gMain.inBattle || gMonSpritesGfxPtr == NULL
        || gBattleSpritesDataPtr == NULL || gBattleSpritesDataPtr->battlerData == NULL)
    {
        if (sWasInBattle)
        {
            CtrGen5_ClearBattlers();
            sWasInBattle = FALSE;
        }
        return;
    }
    sWasInBattle = TRUE;

    for (unsigned position = 0u; position < CTR_GEN5_SLOTS; ++position)
    {
        u8 battler = GetBattlerAtPosition(position);
        bool8 player = (position == B_POSITION_PLAYER_LEFT || position == B_POSITION_PLAYER_RIGHT);
        bool8 right = (position == B_POSITION_PLAYER_RIGHT || position == B_POSITION_OPPONENT_RIGHT);
        u8 partyIdx, spriteId;
        struct Pokemon *mon;
        u16 transformSpecies, species, national;
        u32 personality;
        bool8 isTransformed, isShiny, deoxysSpeedForm;
        u8 battleForm, formId;
        unsigned bufFrames, refBufIdx;
        const u8 *monPicture;

        if (battler >= gBattlersCount || (right && !(gBattleTypeFlags & BATTLE_TYPE_DOUBLE)))
        {
            CtrGen5_SetSlot(position, 0u, NULL, 0u, 0u, 0u, 0u, false, false, NULL);
            CtrGen5_SetBattlerVisual(position, NULL, 100u);
            continue;
        }
        spriteId = gBattlerSpriteIds[battler];
        if (spriteId >= MAX_SPRITES || !gSprites[spriteId].inUse)
        {
            CtrGen5_SetSlot(position, 0u, NULL, 0u, 0u, 0u, 0u, false, false, NULL);
            CtrGen5_SetBattlerVisual(position, NULL, 100u);
            continue;
        }
        partyIdx = gBattlerPartyIndexes[battler];
        if (partyIdx >= PARTY_SIZE)
        {
            CtrGen5_SetSlot(position, 0u, NULL, 0u, 0u, 0u, 0u, false, false, NULL);
            CtrGen5_SetBattlerVisual(position, NULL, 100u);
            continue;
        }
        mon = player ? &gPlayerParty[partyIdx] : &gEnemyParty[partyIdx];
        if (GetMonData(mon, MON_DATA_IS_EGG))
        {
            CtrGen5_SetSlot(position, 0u, NULL, 0u, 0u, 0u, 0u, false, false, NULL);
            CtrGen5_SetBattlerVisual(position, NULL, 100u);
            continue;
        }

        transformSpecies = gBattleSpritesDataPtr->battlerData[battler].transformSpecies;
        isTransformed = (transformSpecies != SPECIES_NONE);
        species = isTransformed ? transformSpecies : GetMonData(mon, MON_DATA_SPECIES);
        if (species == SPECIES_NONE || species >= NUM_SPECIES)
        {
            CtrGen5_SetSlot(position, 0u, NULL, 0u, 0u, 0u, 0u, false, false, NULL);
            CtrGen5_SetBattlerVisual(position, NULL, 100u);
            continue;
        }

        personality = isTransformed ? gTransformedPersonalities[battler]
                                    : GetMonData(mon, MON_DATA_PERSONALITY);
        isShiny = IsMonShiny(mon);
        deoxysSpeedForm = (species == SPECIES_DEOXYS) && player && !isTransformed
                       && !ShouldIgnoreDeoxysForm(1, battler);
        national = SpeciesToNationalPokedexNum(species);
        if (national == 0u)
        {
            CtrGen5_SetSlot(position, 0u, NULL, 0u, 0u, 0u, 0u, false, false, NULL);
            CtrGen5_SetBattlerVisual(position, NULL, 100u);
            continue;
        }

        battleForm = (species == SPECIES_CASTFORM) ? (u8)(gBattleMonForms[battler] & 3u) : 0u;
        formId = CtrGen5_ResolveForm(national, personality, battleForm, deoxysSpeedForm);
        monPicture = LoadMonReference(position, species, formId, player, deoxysSpeedForm);

        bufFrames = (species == SPECIES_CASTFORM) ? 4u : 2u;
        refBufIdx = (species == SPECIES_CASTFORM) ? (unsigned)(formId & 3u) : 0u;
        CtrGen5_SetSlot(position, gSprites[spriteId].oam.tileNum,
                        gMonSpritesGfxPtr->sprites.ptr[position], bufFrames, refBufIdx,
                        national, formId, player, isShiny, monPicture);
        {
            u32 st1 = gBattleMons[battler].status1;
            u8 speedPct = 100u;
            u8 palBank = (u8)(gSprites[spriteId].oam.paletteNum & 15u);

            if (gBattleMons[battler].hp == 0 || (st1 & STATUS1_FREEZE))
                speedPct = 0u;
            else if (st1 & STATUS1_SLEEP)
                speedPct = 50u;
            else if (st1 & STATUS1_PARALYSIS)
                speedPct = 60u;
            CtrGen5_SetBattlerVisual(position, &gPlttBufferUnfaded[OBJ_PLTT_ID(palBank)], speedPct);
        }
    }
}

void CtrGen5Game_Frame(void)
{
    EnsureGameArena();
    if (sGame == NULL)
        return;
    BattleFrame();
}
