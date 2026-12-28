#ifndef CTR_GEN5_PORTRAIT_OAM_H
#define CTR_GEN5_PORTRAIT_OAM_H

/* Single-OBJ registration at the producer; the native side separately
 * checks the latched attributes before it hides any original artwork. */
void CtrGen5Game_BeginPortraitOam(void);
void CtrGen5Game_RecordPortraitOam(unsigned spriteId, unsigned oam);
void CtrGen5Game_LoadPortraitOam(void);

#endif
