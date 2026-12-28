# Gen 5 animation coverage audit / 五代动态精灵覆盖审计

Baseline: v0.6.3. The old option only replaced four battle battlers and attempted the native upper-screen Pokédex. In the latter, non-battler async results were discarded because the slot was not marked as an active battler. Stereo depth planes could also win over a ready Gen 5 picture. Both conditions are addressed in this candidate.

## Full-size picture routes (source audit)

| Surface / 界面 | Original full-size route | Candidate route |
| --- | --- | --- |
| Battle front/back, single/double / 战斗 | Four battler slots | Existing 128px animation and battle effects retained |
| Native upper Pokédex / 顶屏图鉴 | Depth planes and Dex picture | Dex async result accepted; Gen 5 takes precedence when available |
| Native bottom Pokédex list, entry, area, caught / 底屏列表、信息、区域、捕获 | FrontPic | Shared CPU preview; Size page remains a measurement silhouette |
| Native summary / 精灵详情 | Live GBA picture, FrontPic fallback | Shared CPU preview, exact shiny/personality/Deoxys policy |
| Native nickname / 昵称 | FrontPic | Shared CPU preview; original naming view does not expose trainer ID, so no inferred shiny |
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

## Intentional exceptions / 保留原版

- 32px party, box, encounter and menu icons: specialized thumbnails, not large portraits. Trainer sprites, substitute dolls, unrevealed dex entries, unhatched eggs, size-chart silhouettes and stylized contest paintings retain their original art.
- Battle animation copies and special-effect graphics are not independent Pokémon poses; battle source matching and original effect behavior remain in charge. Generic picture substitution is disabled for invalid/ambiguous OAM, mosaic, object-window and other unsupported modes, or missing/corrupt G5S1 data. These are safe fallbacks rather than claims of animated special effects.
- Missing species/form/shiny assets fall back to the original. No external media is embedded or newly fetched by this implementation.

## Rendering and validation

The game bridge registers exact species, OT, personality, back/front and form, and keeps the source sprite's existing generation identity. Scene matches must agree with the latched OAM attributes. The renderer reuses the existing 256×256 RGBA5551 linear atlas: four 128px battle slots, or up to eight 64px scene portraits. A CPU-only native UI preview shares the asynchronous loader. No additional VRAM allocation or synchronous SD file reads in drawing. The atlas is invalidated on mode change.

Synthetic host regression exercises async dex and CPU preview, frame changes, stale requests, missing shiny, six simultaneous scene portraits, stale OAM, mosaic fallback, setting off, and restoration of the battle/dex atlas. Local host Pokédex capture, party handoff and Chinese status fixtures were run. This is a source and synthetic-test matrix, not a claim of actual 3DS/emulator visual validation in every scene; CI compilation and visual/device regression remain separate gates.
