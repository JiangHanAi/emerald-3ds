# Gen 5 animation coverage audit / 五代动态精灵覆盖审计

Baseline: v0.6.3; v0.6.4 introduced large-portrait routes. v0.6.5 addresses user-reported loading flashes and reduced visual size/clarity. The old option only replaced four battle battlers and attempted the native upper-screen Pokédex. In the latter, non-battler async results were discarded because the slot was not marked as an active battler. Stereo depth planes could also win over a ready Gen 5 picture. Both conditions are addressed in the v0.6.4 coverage and v0.6.5 presentation paths.

## Full-size picture routes (source audit)

| Surface / 界面 | Original full-size route | v0.6.5 route |
| --- | --- | --- |
| Battle front/back, single/double / 战斗 | Four battler slots | Native front and back silhouettes fitted directly to each original battler; validated OAM/BG2/BG1 cold loads suppress stale art, missing keys restore it. Fainting cuts, transforms, OBJ masks, tints and status clocks stay in the battle pipeline. |
| Native upper Pokédex / 顶屏图鉴 | Depth planes and Dex picture | Dex async result accepted; Gen 5 takes precedence when available |
| Native bottom Pokédex list, entry, cry, caught / 底屏列表、信息、区域、捕获 | FrontPic | Shared CPU preview; area map has no large portrait, Size page remains a measurement silhouette |
| Native summary / 精灵详情 | Live GBA picture, FrontPic fallback | Shared CPU preview, exact shiny/personality/Deoxys policy |
| Native nickname / 昵称 | FrontPic | Shared CPU preview; capture/hatch/party/box callers supply exact shiny and local form |
| Native factory rental top / 对战工厂顶屏 | FrontPic cache and static card | Animated CPU preview, frame version participates in repaint |
| Classic dex, credits, starter choice, professor, script PicBox, Hall of Fame, factory selection/swap, PokéNav ribbon summary | CreateMonPicSprite_HandleDeoxys / CreateMonPicSprite_Affine | Explicit registration in both shared constructors |
| Classic summary / 经典详情 | CreateMonSprite, gMultiuseSpriteTemplate | Registered exact summary species, OT, PID and Deoxys policy |
| PC box large focus image / 电脑仓库选中立绘 | LoadDisplayMonGfx | Refresh registers selected species, OT, PID on same sprite identity |
| Egg hatch / 孵化 | EggHatchCreateMonSprite | Hatched Pokémon registered; unhatched egg retained |
| Evolution / 进化、通信进化 | EvolutionScene, reconstruction callbacks | Pre/post species registered with original OT/PID |
| Trade / 交换 | LoadTradeMonPic, received form update | Both registered, Deoxys updated when original game reloads received form |
| Contest / 华丽大赛 | CreateContestantSprite, winner banner, entry preview | Explicit back/front registration and player form policy |
| Pokéblock feed / 喂食 | CreateMonSprite | Registered exact mon |
| PokéNav condition / 领航员状态 | ConditionGraphDrawMonPic, CreateConditionMonPic | Metadata travels with each preloaded buffer |
| Pokéblock selection / 能量方块选择 | LoadMonInfo, UpdateMonPic | Metadata travels with each preloaded buffer |
| Pokémon Jump / 宝可梦跳绳 | Jump sprite | Explicitly registered each multiplayer Pokémon |

**Double battles:** establish the owner of a sprite moved onto BG1/BG2 from all matching original pictures, including missing Gen V assets. A live OBJ at a different position does not claim another battler's BG. Equally plausible owners keep the GBA layer; a confirmed missing winner cannot hide it. This is verified with two battlers sharing identical original tile bytes, including coincident positions.

## Intentional exceptions / 保留原版

- 32px party, box, encounter and menu icons: specialized thumbnails, not large portraits. Trainer sprites, substitute dolls, unrevealed dex entries, unhatched eggs, size-chart silhouettes and stylized contest paintings retain their original art.
- Battle animation copies and special-effect graphics are not independent Pokémon poses; battle source matching and original effect behavior remain in charge. Generic picture substitution is disabled for invalid/ambiguous OAM, mosaic, object-window and other unsupported modes, or missing/corrupt G5S1 data. These are safe fallbacks rather than claims of animated special effects.
- Missing species/form/shiny assets fall back to the original. No external media is embedded or newly fetched by this implementation.

## Rendering and validation

The game bridge registers exact species, OT, personality, back/front and form, preserving source sprite generation identity; the sorted OAM index is recorded at LoadOam VBlank handoff instead of guessed from attributes. Classic height comparison stays an original silhouette. The v0.6.5 renderer distinguishes three states: pending (do not flash original art or display a previous Pokémon under the new selection), ready (draw matching animation), and unavailable/unsupported (deterministic original-art fallback). Native views share a CPU-only preview; draw calls do not read files synchronously. The sprite option off continues to draw original art.

Original opaque pixel bounds provide the horizontal center and lower visible anchor. Stable animation-union bounds remove transport padding without per-frame breathing; uniform fit preserves aspect ratio. Native Pokédex and rental views map to the original 2× cell and native summary preserves original pose, mirror, affine transform and clipping. The existing 256×256 RGBA5551 linear atlas remains 128 KiB: four full battle cells or up to eight classic portrait cells with 64/128px crop allocation and capacity-aware sampling. There is no extra VRAM allocation. Mode/slot layout changes invalidate composed pixels.

Synthetic host regression exercises async dex and CPU preview, frame changes, stale requests, missing shiny, multiple simultaneous scene portraits, stale OAM, mosaic fallback, setting off, and restoration of battle/Dex atlas. Independent pixel-buffer comparisons cover source detail, original anchors, 1×/2× drawing, shifted/flipped/affine/rotated/clipped poses, and pending, missing or mismatched keys. Source audit and host checks are not a claim of actual device visual acceptance in every scene.

### v0.6.5 verification boundary

- [Published v0.6.5](https://github.com/JiangHanAi/emerald-3ds/releases/tag/v0.6.5) binds exactly to source
  `dce424010dff73d7162742e1205c8ad5315738d1`. [Source CI](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52354801288) passed
  all five jobs. Both original build jobs and [final independent recovery
  publication](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52376075980) passed; the verified original seven release
  assets were published without rebuilding or changing the game code.
  See [release evidence](RELEASING.md#published-v065-evidence).
- Host runtime, pixel-buffer and OAM lifetime/ownership regressions passed;
  production source compiled for ARMv6K and separate mono/stereo routes.
- Isolated native GPU probes on Windows Azahar exercised the real drawing code
  with synthetic fixtures. The Dex probe recorded 1,190 frames per eye
  (original and animated comparison boxes both 96×96), and the ordinary
  battle probe recorded 1,120 frames (both 48×48 comparison boxes); the latter
  includes same-original double-battle ownership, missing fallback and
  transitions between OAM and BG. These sizes describe the comparison
  fixtures, not a fixed size imposed on every species.
- The old full v0.6.4 game reproduced its original-art flash when switching
  species. A full linked new-game visual replay on the same save could not
  be completed before the test machine went offline. Android Azahar and
  physical 3DS acceptance remain unverified. The specialized GPU probes are
  not complete v0.6.5 gameplay acceptance.
