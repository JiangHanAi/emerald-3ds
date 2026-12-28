#!/usr/bin/env python3
"""Exercise the actual game bridge across sprite/OAM/VBlank lifetime boundaries."""
import os
from pathlib import Path
import subprocess
import tempfile

PORT = Path(__file__).resolve().parents[1]
SETUP = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
typedef bool bool8;
#define TRUE true
#define FALSE false
#define MAX_SPRITES 64
#define CTR_GEN5_PORTRAIT_SLOTS 8
#define SPECIES_NONE 0
#define SPECIES_EGG 412
#define NUM_SPECIES 413
typedef struct { u16 a,b,c,pad; } Obj;
static struct { bool inUse; } gSprites[MAX_SPRITES];
static struct { bool inBattle; void (*callback2)(void); Obj oamBuffer[128]; } gMain;
u32 gCtrSpriteId[MAX_SPRITES + 1];
static bool caught;
static void BattleMainCB2(void) {}
bool8 CtrPokedex_IsCaughtMonPage(void) { return caught; }
static u16 SpeciesToNationalPokedexNum(u16 species) { return species; }
static u8 CtrGen5_ResolveForm(u16 species,u32 pid,u8 unused,bool speed)
{ (void)pid; (void)unused; return species==386 && speed ? 3 : 0; }
static bool IsShinyOtIdPersonality(u32 ot,u32 pid) { return ot==pid; }
struct Result { u32 id; unsigned oam; u16 a,b,c,number; u8 form; bool back,shiny; };
static struct Result output[8];
static void CtrGen5_SetPortraitSlot(unsigned n,u32 id,unsigned oam,u16 a,u16 b,u16 c,
                                    u16 number,u8 form,bool back,bool shiny)
{ output[n]=(struct Result){id,oam,a,b,c,number,form,back,shiny}; }
"""
TEST = r"""
static int indexFor(unsigned id)
{
    int result=-1;
    for (int n=0; n<8; ++n) if(output[n].id==id) { assert(result<0); result=n; }
    return result;
}
static void add(unsigned i,unsigned id,unsigned species)
{
    gSprites[i].inUse=true; gCtrSpriteId[i]=id;
    CtrGen5Game_RegisterPortrait(i,species,20,20,false,true);
}
static void assertHit(unsigned id,unsigned o,unsigned nat)
{
    int n=indexFor(id); assert(n>=0); assert(output[n].oam==o && output[n].number==nat);
}
int main(void)
{
    Obj same={17,0xc022,0x120,0};
    add(3,100,25); add(4,101,81); add(5,102,SPECIES_EGG);
    CtrGen5Game_BeginPortraitOam();
    gMain.oamBuffer[2]=gMain.oamBuffer[3]=gMain.oamBuffer[5]=same;
    CtrGen5Game_RecordPortraitOam(3,2); CtrGen5Game_RecordPortraitOam(4,3);
    CtrGen5Game_RecordPortraitOam(5,5); // unhatched egg
    PortraitFrame(); assertHit(100,128,25); // registered, but no VBlank yet
    CtrGen5Game_LoadPortraitOam(); PortraitFrame();
    assertHit(100,2,25); assertHit(101,3,81); assert(indexFor(102)<0);
    int n100=indexFor(100), n101=indexFor(101);
    // Same coordinates and tile, same next buffer, but sort order changed.
    CtrGen5Game_BeginPortraitOam();
    CtrGen5Game_RecordPortraitOam(4,2); CtrGen5Game_RecordPortraitOam(3,3);
    PortraitFrame(); assertHit(100,2,25); assertHit(101,3,81); // OAM DMA held
    CtrGen5Game_LoadPortraitOam(); PortraitFrame();
    assertHit(100,3,25); assertHit(101,2,81);
    assert(indexFor(100)==n100 && indexFor(101)==n101);
    // Scene changed live sprite 4 into a trainer before showing the new OAM.
    gCtrSpriteId[4]=250;
    add(3,201,386);
    CtrGen5Game_BeginPortraitOam();
    CtrGen5Game_RecordPortraitOam(4,2); CtrGen5Game_RecordPortraitOam(3,3);
    PortraitFrame(); assertHit(100,3,25); assertHit(101,2,81); assertHit(201,128,386);
    CtrGen5Game_LoadPortraitOam(); PortraitFrame();
    assertHit(201,3,386); assert(output[indexFor(201)].form==3);
    assert(indexFor(100)<0 && indexFor(101)<0 && indexFor(250)<0);
    // A direct rewrite between sort and LoadOam must not mark a different OBJ.
    gMain.oamBuffer[3].a=123; CtrGen5Game_LoadPortraitOam(); PortraitFrame(); assertHit(201,128,386);
    CtrGen5Game_BeginPortraitOam(); CtrGen5Game_RecordPortraitOam(3,3);
    gMain.oamBuffer[3].pad=555; // affine matrix word is NOT an OBJ attribute
    CtrGen5Game_LoadPortraitOam(); PortraitFrame(); assertHit(201,3,386);
    // PC keeps one sprite generation while switching species.
    add(3,201,7); PortraitFrame(); assertHit(201,3,386);
    CtrGen5Game_BeginPortraitOam(); CtrGen5Game_RecordPortraitOam(3,3);
    CtrGen5Game_LoadPortraitOam(); PortraitFrame(); assertHit(201,3,7);
    // A battle's caught-Dex page still runs under BattleMainCB2.
    gMain.inBattle=true; gMain.callback2=BattleMainCB2; PortraitFrame(); assert(indexFor(201)<0);
    caught=true; PortraitFrame(); assertHit(201,3,7);
    // Classic calibrated size silhouette explicitly revokes registration.
    CtrGen5Game_RegisterPortrait(3,SPECIES_NONE,0,0,false,false);
    CtrGen5Game_BeginPortraitOam(); CtrGen5Game_RecordPortraitOam(3,3);
    CtrGen5Game_LoadPortraitOam(); PortraitFrame(); assert(indexFor(201)<0);
    // Eight hidden prefetches can never steal a visible ninth sprite's slot.
    for (unsigned i=0;i<9;++i) add(i,300+i,25+i);
    CtrGen5Game_BeginPortraitOam(); CtrGen5Game_RecordPortraitOam(8,3);
    CtrGen5Game_LoadPortraitOam(); PortraitFrame();
    assertHit(308,3,33); assert(indexFor(307)<0);
    return 0;
}
"""


def main():
    source = (PORT / "src/3ds_gen5_sprite_game.c").read_text(encoding="utf-8")
    bridge = source[source.index("extern u32 gCtrSpriteId"):source.index("void CtrGen5Game_Frame(void)")]
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        harness = root / "bridge.c"
        harness.write_text(SETUP + bridge + TEST, encoding="utf-8")
        exe = root / ("bridge.exe" if os.name == "nt" else "bridge")
        subprocess.run([os.environ.get("HOSTCC", "cc"), "-std=c99", "-Wall", "-Wextra", "-Werror",
                        "-O2", str(harness), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    print("PASS portrait OAM handoff: exact ownership, VBlank, reuse, priority and scene exclusions")


if __name__ == "__main__":
    main()
