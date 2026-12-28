"""Render real menu/summary drawing functions into sentinel pixels, with original test patterns only.
Run: python 3ds_port/tests/gen5_portrait_pixels_test.py (HOSTCC overrides cc)."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def function(src, signature):
    start = src.index(signature)
    i = src.index("{", start)
    depth = 1
    while depth:
        i += 1
        depth += (src[i] == "{") - (src[i] == "}")
    return src[start:i + 1] + "\n"


PRE = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "3ds_gen5_sprite.h"
typedef uint8_t u8, bool8;
typedef uint16_t u16;
typedef uint32_t u32;
#define TRUE 1
#define FALSE 0
#define ST_OAM_AFFINE_ON_MASK 1
#define ST_OAM_AFFINE_DOUBLE 3
struct CtrSummaryView {int picAffine, picX, picY, picMatrix[4], picHFlip; u16 picPal[16]; u8 picTiles[64*32];};
static CtrGen5Preview sMenuGen5;
static u16 sMenuGen5National;
static u8 sMenuGen5Form;
static bool8 sMenuGen5Shiny;
static CtrGen5Box sMenuRef;
static uint16_t fb[192][192], first[192][192], palette[256];
static uint8_t pixels[128*128];
enum { BG=0x2355, RED=0xf800, GREEN=0x07e0 };
static u16 MenuGen5National(u16 species) {return species;}
static u16 Rgb565(u16 n) {return n;}
static void Put(int x,int y,u16 p) {assert(x>=0&&x<192&&y>=0&&y<192);fb[y][x]=p;}
static void clear(void) {for (int y=0;y<192;y++) for (int x=0;x<192;x++) fb[y][x]=BG;}
static void checkBlank(void){for(int y=0;y<192;y++)for(int x=0;x<192;x++)assert(fb[y][x]==BG);}
static void checkBox(CtrGen5Box expected){
 int w=expected.x1-expected.x0,h=expected.y1-expected.y0,count=0;
 for(int y=0;y<192;++y)for(int x=0;x<192;++x){
  bool set=(x>=expected.x0&&x<expected.x1&&y>=expected.y0&&y<expected.y1);
  assert(set==(fb[y][x]!=BG)); if(set){assert(fb[y][x]==RED||fb[y][x]==GREEN);++count;}
 }
 assert(count==w*h);
}
static void source(CtrGen5Box b){
 memset(pixels,0,sizeof(pixels));
 for(int y=b.y0;y<b.y1;y++)for(int x=b.x0;x<b.x1;x++)pixels[y*128+x]=1+((x-b.x0)%2);
 sMenuGen5.bounds=b;
}
"""
TEST = r"""
int main(void){
 palette[1]=0xf801; palette[2]=0x07c1; sMenuGen5National=25;sMenuGen5Form=3;sMenuGen5Shiny=1;
 sMenuGen5.indices=pixels;sMenuGen5.palette=palette;sMenuGen5.pending=1;clear();
 assert(DrawGen5PortraitForm(25,3,1,10,10,64));checkBlank();
 assert(!DrawGen5PortraitForm(25,0,1,10,10,64));assert(!DrawGen5PortraitForm(25,3,0,10,10,64));
 assert(!DrawGen5PortraitForm(26,3,1,10,10,64));checkBlank();
 sMenuGen5.pending=0;assert(!DrawGen5PortraitForm(25,3,1,10,10,64));checkBlank();
 sMenuGen5.version=1;source((CtrGen5Box){17,56,97,96});sMenuRef=(CtrGen5Box){7,8,47,48};
 /* 2:1 silhouette in a 40x40 original: floor locked, horizontal center retained. */
 assert(DrawGen5PortraitForm(25,3,1,10,10,64));checkBox((CtrGen5Box){17,38,57,58});
 clear();assert(DrawGen5PortraitForm(25,3,1,10,10,128));checkBox((CtrGen5Box){24,66,104,106});
 for(int x=0;x<80;x++)assert(fb[69][24+x]==(x%2?GREEN:RED)); /* no 64px intermediate or blending */
 /* Same art/aspect in both original and Gen5. Compare every pixel of live posing/clip against original path. */
 struct CtrSummaryView v={0};v.picPal[1]=RED;v.picPal[2]=GREEN;
 source((CtrGen5Box){43,37,83,69});sMenuRef=(CtrGen5Box){11,15,51,47};
 for(int y=15;y<47;y++)for(int x=11;x<51;x++){
  int idx=((y>>3)*8+(x>>3))*32+(y&7)*4+((x&7)>>1);int shift=(x&1)*4;
  v.picTiles[idx]|=(1+(x-11)%2)<<shift;
 }
 CtrGen5Box ot=CtrGen5_TileBounds(v.picTiles); assert(ot.x0==11&&ot.y0==15&&ot.x1==51&&ot.y1==47);
 for(int pose=0;pose<5;pose++){
  v.picX=7;v.picY=-4;v.picAffine=pose>=2?(pose==4?3:1):0;v.picHFlip=pose==1;
  v.picMatrix[0]=pose==3?0:pose==4?128:256;v.picMatrix[1]=pose==3?-256:0;
  v.picMatrix[2]=pose==3?256:0;v.picMatrix[3]=pose==3?0:pose==4?128:256;
  clear();DrawSummaryPicLive(&v,FALSE,65,65,45,37,89,86);memcpy(first,fb,sizeof(fb));
  clear();DrawSummaryPicLive(&v,TRUE,65,65,45,37,89,86);
  assert(memcmp(first,fb,sizeof(fb))==0);
  int n=0;for(int y=0;y<192;y++)for(int x=0;x<192;x++)if(fb[y][x]!=BG){assert(x>=45&&x<89&&y>=37&&y<86);++n;}
  assert(n>0);
 }
 sMenuGen5.version=0;clear();DrawSummaryPicLive(&v,TRUE,65,65,45,37,89,86);checkBlank();
 puts("PASS portrait framebuffer: pending/missing/wrong identity; 1x/2x anchor and 80 distinct source columns; original-vs-Gen5 five poses incl flip, affine, double-size, clip");
}
"""


def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("--port", type=Path, default=Path(__file__).resolve().parents[1])
    port=ap.parse_args().port
    native=(port/"src/3ds_bottom_gen5.inc").read_text(encoding="utf-8")
    live=(port/"src/3ds_bottom_game.inc").read_text(encoding="utf-8")
    code=PRE+function(native,"static bool8 MenuGen5MatchesForm(")+function(native,"static bool8 DrawGen5PortraitForm(")+function(live,"static void DrawSummaryPicLive(")+TEST
    with tempfile.TemporaryDirectory() as t:
        c=Path(t)/"portrait.c";exe=Path(t)/"portrait.exe";c.write_text(code,encoding="utf-8")
        subprocess.run([os.getenv("HOSTCC","cc"),"-std=c99","-Wall","-Wextra","-Werror","-I"+str(port/"include"),str(c),"-o",str(exe)],check=True)
        subprocess.run([str(exe)],check=True)


if __name__=="__main__":
    main()
