# Emerald 3DS 简体中文增强版技术说明文档

本文档基于 `v0.6.5` 代码库实况整理，全面说明本分支在 [ZallaxDev/emerald-3ds](https://github.com/ZallaxDev/emerald-3ds) 原版 3DS 移植基础上实现的 **简体中文完整汉化与离线拼音命名**、**五代动态战斗精灵（`.g5s`）**、**OpenDSP 开源音频兜底** 与 **双语桌面构建器 / 单文件直玩版（`Emerald3DS.3dsx`）** 的核心架构与开发规范。

---

## 1. 仓库边界与整体架构

```text
          游戏编译单元 (GBA/桥接层)                         原生编译单元 (Nintendo 3DS 后端)
   build/root/**, build/bridge/**, build/voxel/**         3ds_port/src/*.c (libctru / citro2d / citro3d)
 ┌──────────────────────────────────────────────────┐    ┌────────────────────────────────────────────────┐
 │ AgbMain, 任务循环, 精灵/脚本/战斗逻辑             │    │ main_3ds.c     进程入口与内存池                │
 │   ├─ 双字节中文文本渲染 hooks (zh_cn)             │───▶│ 3ds_zh_text.c  纯 C99 双字节编解码/字库度量     │
 │   ├─ 五代动态战斗精灵请求 hooks (3ds_battle)      │───▶│ 3ds_gen5_sprite_battle.c  128KiB 线性堆图集+异步│
 │   └─ m4a / MP2K 混音器 (portable float path)     │───▶│ 3ds_audio.c    NDSP + OpenDSP 自动兜底链路   │
 └──────────────────────────────────────────────────┘    └────────────────────────────────────────────────┘
                      │                                                        ▲
                      └────────── 仅通过 3ds_port/include/*.h 纯 C 接口通信 ──────┘
```

- **两类编译单元严格隔离**：
  - **游戏编译单元**以 `-DPORT_BRIDGE -DPLATFORM_3DS -DPORTABLE -DMODERN=1` 编译，严禁 `#include <3ds.h>`。
  - **原生编译单元**位于 `3ds_port/src/*.c`，开启 `-std=gnu99 -Wall -Wextra -Werror`。
  - **宿主可测纯 C99 模块**（如 `3ds_pak.c`、`3ds_input_decode.c`、`3ds_video_decode.c`、`3ds_gen5_sprite_decode.c`、`3ds_zh_text.c`、`3ds_zh_ime.c`、`3ds_opendsp_decode.c`）：不依赖 `<3ds.h>`，全部注册于 [`3ds_port/Makefile`](../3ds_port/Makefile) 的 `VERIFY_HOST_CHECKS`，由宿主机以 `-std=c99 -Wall -Wextra -Werror` 编译验证。
- **RomFS 资源三分法（[`tools/port_common/staging.py`](../tools/port_common/staging.py)）**：
  - `engine/*`、`shaders/*`、`*.rel` 等归类为 **引擎自有文件**：随 `Emerald3DS.3dsx` 分发，**不计入 `abi.bin` 数据包指纹**；
  - 由原版 ROM 提取/生成的脚本、地图、曲库、体素场景归类为 **游戏数据文件**：由 `emerald3ds.recipe` 描述、通过 `abi.bin` 强校验；
  - `followers/*`、`gen5_sprites/*` 归类为 **可选增强资源**：不进仓库与公开 Release，构建器在玩家本机按需下载转换。

---

## 2. 简体中文完整汉化架构（`PORT_LANG=zh_cn`）

### 2.1 无冲突双字节编码设计
为在不破坏原版欧文重音与内部日文编码的前提下引入常用汉字，编码规约定义于 [`3ds_zh_text.h`](../3ds_port/include/3ds_zh_text.h) 与 [`gen_zh_font.py`](../3ds_port/scripts/gen_zh_font.py)：
- **前缀字节**：`0x38..0x4B`（仅在 `!isJapanese` 文本渲染路径启用，避开日文假名与欧文字符）。
- **次字节**：`0x01..0xF6`（每页容纳 `246` 字，完全避开 `0x00` 空格及 `0xF7..0xFF` GBA 控制符）。
- **内部字形 ID**：以 `CTR_ZH_GLYPH_BASE`（`0x2000u`）映射字库切片索引，每个字形固定 `64` 字节（`CTR_ZH_GLYPH_BYTES`），支持行首避头标点判定（`CtrZh_IsNoLineStartGlyph`）。

### 2.2 双字库与视觉表现
- **点阵字库构建**：由 [`gen_zh_font.py`](../3ds_port/scripts/gen_zh_font.py) 在 `PORT_LANG=zh_cn` 时生成并放置于 `romfs/engine/fonts/`：
  - `chinese_normal.latfont`（`12px` 宽，行高 `15px`）
  - `chinese_small.latfont`（`10px` 宽，行高 `13px`，用于 `FONT_SMALL=0` 与 `FONT_SMALL_NARROW=8`）
  - 随附 `OFL.txt`
- **标题画面与 UI 适配**：涵盖简体中文版标题 Logo、斜向流光 `OBJ` 窗口特效、下屏原生效用界面中文映射（[`3ds_zh_ui.c`](../3ds_port/src/3ds_zh_ui.c)），以及由 [`build.py`](../builder/emerald3ds_builder/build.py) 随构建打入的 `followers/text/zh.bin`（`759` 条跟随宝可梦中文互动台词）。
- **术语与字库兼容性（v0.6.3）**：审校用户确认的 154 项术语及关联对白，保留指定例外；423 个中文目录文件 / 16,752 条文本的校验与应用均为零错误。已有 4,032 个字形及编码保持不变，仅追加“楠”，不重排旧存档文字编码。
- **战斗异常状态与 HP**：原生高清战斗框直接绘制中文字库的完整两字标签（中毒、麻痹、睡眠、冰冻、烧伤）；原生素材运行时重绘四个战斗者的异常状态以及队伍／详情页的病毒、濒死图标。保留原有边框、调色板、HP 字样和非中文语言。`verify-zh-status` 用合成素材和项目自有字库校验全部状态、原始 HP 图块、字库缺失和截断素材回退。
- **启动期数据异常简体中文直绘**：[`3ds_data.c`](../3ds_port/src/3ds_data.c) 为数据包缺失、魔数错误、ABI 版本不匹配及 ROM 校验失败等启动异常补齐简体中文文案；[`3ds_platform.c`](../3ds_port/src/3ds_platform.c) 在 `CTR_LANG_ZH_CN` 下于 `CtrPlatform_ShowDataError()` 中直接加载 `romfs:/engine/fonts/chinese_normal.latfont` 并配合内置 5×7 ASCII 点阵（`sFatalAscii5x7`）与纯 C99 UTF-8 解码器 `CtrZh_NextUtf8Codepoint()` 向顶屏帧缓冲渲染清晰中文提示；仅当字库缺失等极端场景才安全回退至英文控制台输出。
- **文本本地化流水线**：[`localize_chinese.py`](../tools/localize_chinese.py) 消费 [`tools/locales/zh_cn/`](../tools/locales/zh_cn)、[`charmap_zh.txt`](../3ds_port/assets/fonts/charmap_zh.txt) 与简体中文脚本/表格清单，并在 [`randomizer_locale_test.py`](../3ds_port/tests/randomizer_locale_test.py) 中维护补丁地址一致性校验。

### 2.3 下屏自研全拼输入法与双字节命名（v0.6.3）
为在不依赖 3DS 系统区域软键盘（`swkbd`）、不改动 `.sav` 存档结构与不增加任何 VRAM 占用的前提下支持中文命名，本分支在 `PORT_LANG=zh_cn` 下内置下屏自研全拼输入法：
- **存档字节预算（保持 `.sav` 兼容）**：双字节汉字占 `2 B`、单字节英数占 `1 B`。沿用原版上限：主角名 `PLAYER_NAME_LENGTH = 7 B`（最多 `3` 汉字 + `1` 单字节字符）、PC 箱子名 `BOX_NAME_LENGTH = 8 B`（最多 `4` 汉字）、宝可梦昵称 `POKEMON_NAME_LENGTH = 10 B`（最多 `5` 汉字）。
- **`ZPY1` 二进制索引与离线构建（[`gen_zh_pinyin.py`](../3ds_port/scripts/gen_zh_pinyin.py)）**：
  - 零外部依赖（纯 Python 标准库），由 [`charmap_zh.txt`](../3ds_port/assets/fonts/charmap_zh.txt) 与静态拼音字频表 [`zh_pinyin_table.txt`](../3ds_port/assets/fonts/zh_pinyin_table.txt) 编译输出至 `romfs/engine/fonts/zh_pinyin.bin`（归属 `engine/*`，**不修改 `abi.bin` 与 `emerald3ds.pak`**），由 `Port_PreloadLatinFonts()` 通过 `Port_ChinesePinyinData()` 预加载。
  - 当前词库 `100%` 覆盖字库内全部 `3,926` 个汉字（`408` 个无声调音节、`5,408` 条多音字映射、`26,544` 字节，`v` 映射 `ü`），杜绝选出缺字。权重策略为首选读音 `100000 + weight`、常用多音字白名单 `COMMON_SECONDARY_READINGS` 取 `100000 + min(weight, 600)`、其余次读音严格封顶（`rank == 1` 上限 `80`、`rank >= 2` 上限 `20`），避免冷门古音抢占首页。
  - 小端序布局：
    - **文件头（`16 B`）**：Magic `"ZPY1"`、`version = 1`（`u16`）、`syllable_count`（`u16`）、`entry_count`（`u32`）、`reserved = 0`（`u32`）。
    - **音节索引表（`N × 12 B`）**：`py[8]`（小写 ASCII 零填充、严格字典序升序、最长 `6` 位）、`offset`（`u16`）、`count`（`u16`）。
    - **候选字表（`M × 4 B`）**：`lead`（`u8`）、`trail`（`u8`）、`glyph_index`（`u16`）。
- **纯 C99 检索引擎与双字节安全编辑（[`3ds_zh_ime.h`](../3ds_port/include/3ds_zh_ime.h) / [`3ds_zh_ime.c`](../3ds_port/src/3ds_zh_ime.c)）**：
  - 无 `<3ds.h>` 依赖，已注册至 `VERIFY_HOST_CHECKS`（`verify-zh-ime`）并通过 [`zh_ime_test.c`](../3ds_port/tests/zh_ime_test.c) 与 CI `host-tests` 校验。
  - `CtrZhIme_Bind()` 严格校验魔数、版本、总字节长度、音节升序、区间边界及 `CtrZh_DecodePair()` 一致性；`CtrZhIme_Query()` 执行“精确音节优先 + 其余前缀音节按频位轮询”，使用 `504 B` 栈位集（`(CTR_ZH_GLYPH_COUNT + 7u) / 8u`）O(1) 去重，零堆分配，支持 `pageOffset` 分页与 `totalOut` 统计。
  - 面向 `0xFF`（`EOS`）命名缓冲区的编辑原语：`CtrZhIme_ByteLen`、`CharCount`、`NextCharOffset`、`PrevCharOffset`、`SnapCharOffset`、`CanAppendZh`、`CanAppendSingle`、`CanWriteAt`、`WriteAt`、`DeleteBefore`、`SafeTruncate`。
- **游戏侧桥接与 [`0115-chinese-naming-ime.patch`](../patches/pokeemerald/0115-chinese-naming-ime.patch)**：
  - [`3ds_game_views.h`](../3ds_port/include/3ds_game_views.h) 新增 `CTR_NAMING_TAP_ZH_PAIR`（`a = lead`、`b = trail`）；[`3ds_naming_view.inc`](../3ds_port/include/3ds_naming_view.inc) 仅在 `kind == CTR_NAMING_TAP_KEY` 时拆解 `b & 0x0F` / `b >> 4`，为中文双字节事件保留完整 8 位次字节（`0x01..0xF6`），并新增 `CtrNaming_InsertZhPair()`、将 `CtrNaming_DeleteBeforeCaret()` 与 `CTR_NAMING_TAP_CELL` 对齐字符边界。
  - `0115` 补丁在 `src/naming_screen.c` 中以最小钩子完成：`SpriteCB_Underscore` 双槽联动跳动；`DrawMonTextEntryBox` 对 `CTR_LANG_ZH_CN` 启用 `u8 buffer[48]` 与 `StringExpandPlaceholders()`（修复 `{STR_VAR_1}的昵称？` 占位符未展开）；`GetTextEntryPosition` / `DeleteTextCharacter` / `AddTextCharacter` / `BufferCharacter` / `SaveInputText` 全面接入 `CtrZhIme_*`；`DrawTextEntry` 将汉字按 `i * 8 + x + 2` 居中绘入连续 2 槽（`16px`），精灵名 `5` 汉字止于 `x = 104` 性别图标之前。
- **下屏全拼触屏键盘与增量脏矩形**：
  - [`3ds_bottom_ui.c`](../3ds_port/src/3ds_bottom_ui.c) 与 [`3ds_bottom_snapshot.inc`](../3ds_port/src/3ds_bottom_snapshot.inc) 在 `ViewState` 中纳入 `ZhImeView` 参与 `memcmp` 增量重绘，由 `ZhIme_Snapshot()` 在新开命名界面时默认切至**拼音**页并实时计算 `candValid`（2B 可写）与 `canSingle`（1B 可写），退出或转入聊天时由 `ZhIme_Closed()` 清理状态。
  - [`3ds_bottom_naming.inc`](../3ds_port/src/3ds_bottom_naming.inc) 保持原 `NAME_TABS`、`HIT_NAME_*` 枚举与辅助函数不变以兼容 `tests/bottom_map_test.py` 文本切片；新增独立命中 ID：`HIT_NAME_ZH_TAB`（`0x57`）、`PREV`（`0x70`）、`NEXT`（`0x71`）、`CLEAR`（`0x72`）、`SPACE`（`0x73`）、`CAND`（`0x80..0x86`）、`LETTER`（`0x90..0xA9`）。
  - 界面升级：`NameCount()` / `DrawNameTitle()` 改为字节计数（如 `6/7B`、`10/10B`）；`DrawNameEntry()` 合并双字节汉字为双倍宽单元格（`2 * cw`）；`DrawNameTabs()` 提供 `拼音 / ABC / abc / 123 !?` 四页切换；`DrawZhImeBar()` 复用常驻字库显示拼音或 `仅余1B`/`已满` 状态、`<`/`>` 翻页与 `7` 个候选字（缺匹配/缺词库显示 `无匹配`/`词库缺失`）；`DrawZhImeKeys()` 绘制 `26` 键 QWERTY、`空格`（经 `ZhImeSendSpace()` 复用当前底层页 `CHAR_SPACE`）与 `清空`；`DrawZhImeButtons()` 的 `退格` 采用二段语义（拼音非空先删字母，为空时调用 `CTR_NAMING_TAP_BACK` 整字删名）。
  - [`3ds_bottom_keys_dirty.inc`](../3ds_port/src/3ds_bottom_keys_dirty.inc) 实现增量脏矩形：`active` 切换整屏重绘；`pyLen` 跨越 `0`/`6` 或 `state` 变动重绘 `y=114..230`；翻页或增删中间拼音仅重绘候选栏（`y=114..152`）；文本或光标变更联动刷新输入栏、标题计数与候选栏。

---

## 3. 五代动态战斗精灵（`.g5s` / `G5S1`）子系统

### 3.1 `G5S1` 二进制格式规约
为避免与跟随系统的 `FMN1` 混淆或受其限制，五代动态战斗贴图采用独立格式（定义于 [`3ds_gen5_sprite.h`](../3ds_port/include/3ds_gen5_sprite.h)）：
- **文件头（24 字节，小端序）**：Magic `"G5S1"`、版本 `1`、统一画布 `128×128`（默认脚底基线行 `baseline_y = 120`）、`8bpp` 索引色、`flags`（含 `CTR_GEN5_FLAG_BACK` / `CTR_GEN5_FLAG_SHINY` / `CTR_GEN5_FLAG_FEMALE`）、`palette_colors`、`species_id`、`form_id`、`total_duration_ms`。
- **调色板与帧表**：紧随文件头为 `palette_colors * 2` 字节的 PICA200 原生 `RGBA5551` 调色板（`((r5)<<11) | ((g5)<<6) | ((b5)<<1) | 1`，索引 `0` 严格为透明 `0x0000`）；其后是 `frame_count * 12` 字节帧目录（偏移、压缩字节数、`delay_ms`、编码方式 `0=RAW / 1=RLE / 2=LZ4`）。
- **文件命名与全国图鉴映射**：
  - 路径格式：`{bucket:04d}/{species_id:04d}_{form_id:02d}_{front|back}_{normal|shiny}.g5s`，其中 `bucket = (species_id // 100) * 100`（如 `0000/`、`0100/`…`1000/`），支持 `1..9999` 号图鉴。
  - 运行时通过 `SpeciesToNationalPokedexNum(species)` 转换为全国图鉴编号，正确跳过绿宝石内部 `SPECIES_OLD_UNOWN_*` 空位，并映射未知图腾、飘浮泡泡、代欧奇希斯等形态的 `form_id`。

### 3.2 零新增 VRAM 占用与 PICA200 内存一致性
- **128 KiB 固定线性堆预算**：实机 3D 体素战斗场景可用 VRAM 极为紧张，严禁新增常驻 VRAM 分配或改动体素页预算（`slots.inc` / `CtrVoxel_LendPagesGap()`）。系统在启动阶段于 **8 MiB 线性堆** 预分配 `1` 张 `256×256 RGBA5551` 纹理图集（切分为 `4` 个 `128×128` 战斗槽位，共 `128 KiB`），全生命周期复用、无逐帧分配释放。
- **PICA200 写回与缓存失效**：CPU 按 [`CtrVideo_Texel()`](../3ds_port/src/3ds_video_decode.c) 执行 8×8 Morton Swizzle 写入线性缓冲后，调用 `C3D_TexFlush` 并在绘制前触发 PICA200 纹理缓存失效，防止实机残留旧帧或花屏。

### 3.3 异步加载、图鉴顶屏动画、静默回退与构建缓存
- 支持外部目录 `sdmc:/3ds/emerald3ds/gen5_sprites/` 流式只读加载，也支持在打包阶段写入 `emerald3ds.pak` 或内嵌至单文件 `.3dsx` 的 `gen5_sprites/`。
- 通过独立后台线程异步读盘解码，区分 pending（未完成时仅对已确认身份和原图位置抑制原版，不显示上一物种）、ready（动态帧）与 unavailable（文件确实缺失、校验失败或不支持时安全回退）；训练家、蛋、替身玩偶等专用资源保持原版。
- **普通战斗正背面与原版大图对齐**：普通 OAM、经原图身份匹配的 BG1/BG2 使用原图边界和脚底锚点映射，冷加载不先闪原版；保留四个 128 像素战斗槽、倒地裁切、变身、仿射、遮罩、受击染色和状态动画时钟。资源缺失或特殊效果按原有管线处理。
- **图鉴顶屏动态精灵渲染**：[`3ds_dex_top.c`](../3ds_port/src/3ds_dex_top.c) 通过 `CtrGen5_PrepareDex()` / `CtrGen5_DrawDex()` 复用原有 128 KiB 线性堆槽位图集，不增加 VRAM；按原版 64×64 单元的可见像素边界、2× 显示比例和姿态映射，保留脚底锚点并去除动画素材透明留白。加载中不画原版或上一个物种，资源确实缺失才安全回退。`CtrGen5_ConsumeTexDirty()` 确保写入后纹理缓存失效。
- **v0.6.4 覆盖、v0.6.5 呈现修正**：图鉴底屏与原生详情使用 CPU-only 异步预览；经典菜单和演出经精灵身份登记，通过 `0118-gen5-portrait-oam-provenance.patch` 绑定 VBlank 实际 OAM 索引及生命周期而不是猜测属性。经典大图按稳定动画透明边界选择 64/128 像素槽，128 KiB 图集支持最多 8 个经典肖像槽或 4 个完整战斗槽。原生详情保留原版仿射、镜像、位移和裁剪，原生 2× 显示路径保留源素材可用细节。普通/异色/形态按源身份确定；图鉴分布页、体型对比剪影和小图标不增加动态大图。特殊效果及无法匹配的旧 OAM 保留原版。详见 [覆盖审计与验证边界](GEN5_PORTRAIT_COVERAGE.md)。
- **v0.6.5 双打 BG 归属**：确认原图一致的所有战斗者身份（包含动态素材确实缺失的对象），再决定 BG1/BG2 是否由动态图接管；同图但位置、OAM 来源无法明确归属时保持原版 BG，不会误吞另一战斗者的原图。
- 底部触屏 `ENHANCEMENTS` 菜单提供 **`GEN 5 SPRITES`** 开关（键名 `battle_gen5`），由 `3ds_settings.c` 异步持久化至 `sdmc:/3ds/emerald3ds/settings.txt`。
- 构建器侧（[`gen5.py`](../builder/emerald3ds_builder/gen5.py)）采用多进程并发转码，写入本机用户目录共享的原子 SHA-256 缓存（`g5s_v1`），并通过 `stats_progress` 回调实时向界面汇报缓存命中与新增下载进度，支持中断后断点续传。

---

## 4. 开源 OpenDSP 音频兜底架构（`v0.6.2`）

### 4.1 引入方式与协议合规
- 原版 `libctru` 的 `ndspInit()` 依赖外部 `sdmc:/3ds/dspfirm.cdc`（或真机 `hbmenu` 传递的 `hb:ndsp`）；当新安装的模拟器（如 **Azahar**）或未提取固件的实机缺少该文件时，会进入静音回退模式。
- 本仓库在 [`3ds_port/third_party/opendsp/`](../3ds_port/third_party/opendsp/NOTICE.md) 引入零任天堂专有代码的 clean-room 开源实现 **Cellenseres/OpenDSP `v1.3.1`**（commit `f115ee7564f1d09a3110bda4bdbd70a8d4cb7a63`，BSD 2-Clause，`opendsp.cdc` 共 `222,528` 字节）。
- [`3ds_port/Makefile`](../3ds_port/Makefile) 将其安装至 `romfs/engine/opendsp.cdc`（归属 `engine/*`，**不修改 `abi.bin` 与数据包结构**），无论拆分版还是单文件直玩版均会随 `Emerald3DS.3dsx` 一并打包；[`build_release.py`](../tools/build_release.py) 与 [`build_web_payload.py`](../tools/build_web_payload.py) 自动将 `LICENSES/opendsp-LICENSE.txt` 打入发布压缩包与 WebPayload。

### 4.2 运行时回退链与实机/模拟器兼容
核心逻辑位于 [`3ds_audio.c`](../3ds_port/src/3ds_audio.c) 与纯 C99 校验模块 [`3ds_opendsp_decode.c`](../3ds_port/src/3ds_opendsp_decode.c)：
1. `CtrAudio_Init()` **优先调用标准 `ndspInit()`**：若用户环境已有 `sdmc:/3ds/dspfirm.cdc` 或 `hb:ndsp`，立即走原版路径，**不从 RomFS 读取 `opendsp.cdc`、不占用任何额外内存**。
2. 当且仅当 `ndspInit()` 返回失败时，按需读取 `romfs:/engine/opendsp.cdc`，使用 `CtrOpenDsp_IsValidImage()` 校验 `DSP1` 魔数与声明长度边界，通过 `dspHook` 注册唤醒钩子并调用 `ndspUseComponent()` 注入固件后重调 `ndspInit()`。
3. 初始化成功后读取 DSP DRAM `0x0D00` 处的 OpenDSP 扩展邮箱头（`CtrOpenDsp_MailboxIsValid`）：
   - **Azahar HLE 等模拟器环境**：邮箱魔数不存在，直接跳过睡眠缓冲区分配并以 HLE 正常放音；
   - **3DS 实机（实际运行 OpenDSP Teak 固件）**：若 `CTR_OPENDSP_CAP_SLEEP` 置位，按 128 字节对齐分配 `144 KiB`（`0x24000`）线性内存，校验 FCRAM 边界后通过 `EXT_CMD_SLEEP_SET` 完成握手，保障实机合盖休眠与唤醒后声音延续。
4. 退出或失败分支统一通过 `ReleaseOpenDspFallback()` 卸载钩子并释放内存。

---

## 5. 双语构建器、单文件直玩版与云端发布流水线

- **桌面构建器（`builder/emerald3ds_builder/`）**：
  - [`gui.py`](../builder/emerald3ds_builder/gui.py) 与 [`cli.py`](../builder/emerald3ds_builder/cli.py) 支持 **简体中文 / English** 界面切换、游戏语言选择（含 `简体中文`）、五代动态精灵开关（**关闭 / 开启（含异色）**）以及输出形态切换。
  - **GUI 体验增强**：自动原子保存与恢复上次使用的界面语言、ROM 路径、目标 SD 卡/输出目录、游戏语言、五代精灵选项及输出模式（存储于本地缓存目录下的 `gui_prefs.json`）；构建阶段提供完整简体中文进度提示（含五代贴图“命中缓存 / 新下载”断点续传统计），并新增 **“打开输出目录”** 按钮方便构建完成后一键定位文件。
  - **单文件直玩版（`--embedded` / [`romfs.py`](../builder/emerald3ds_builder/romfs.py)）**：读取发布包 `Emerald3DS.3dsx` 既有 RomFS（保留全部 `engine/*`，包括中文字库与 `opendsp.cdc`），合并由玩家 ROM 生成的游戏数据包、可选跟随精灵与五代贴图，并写入 `data.embedded` 标记生成单一可执行文件；运行时 [`3ds_data.c`](../3ds_port/src/3ds_data.c) 自动切换至 `CTR_DATA_ROMFS` 后端读取数据。
- **云端 CI 与 Release 工作流（`.github/workflows/`）**：
  - [`ci.yml`](../.github/workflows/ci.yml)：在每次推送运行 `release_audit.py --repo . --strict`、Python 3.11 / 3.15.2 构建器单元测试、`gcc -std=c99 -Werror` 宿主测试（含 `opendsp_test`、`zh_text_test`、`verify-zh-ime`、`verify-zh-status`、`gen5_sprite_test`）以及 Docker 固定工具链下的全量 3DS 编译（同时验证 `STEREO_BATTLE=1` 与 `STEREO_BATTLE=0`）。
  - [`release.yml`](../.github/workflows/release.yml)：手动触发 `Build Release` 时在锁定 Docker 环境编译英文与 `--chinese` 中文引擎、配方与预编译体素，再在 Windows Runner 打包 `Emerald3DS-Builder.exe`，执行携带真实基准 ROM 的 `release_audit.py --strict --rom` 审计并输出 `SHA256SUMS.txt` 与 GitHub Release 资产。


### 5.1 v0.6.5 发布与升级验收

- [覆盖审计](GEN5_PORTRAIT_COVERAGE.md) 与 [更新日志](../CHANGELOG.md#065--2026-12-29)。候选生产 C 渲染路径已通过宿主回归、ARMv6K 编译和 Windows Azahar 专项 GPU 帧序列：图鉴左右眼各 1,190 帧、战斗 1,120 帧（含相同原图、缺失资产及 OBJ/BG 转移边界）。新版完整游戏、Android Azahar 和物理 3DS 的视觉验收未独立完成。
- [正式 Release v0.6.5](https://github.com/JiangHanAi/emerald-3ds/releases/tag/v0.6.5) 已发布为 latest，发行源码（tag）`dce424010dff73d7162742e1205c8ad5315738d1`。[原主线 CI](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52354801288) 5/5、[正式构建 #15](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52357055400) 的 English/简中引擎构建与 Windows 打包两个 job 成功；原发布门禁对 Windows-only 中文跟随台词文本漏判而在创建 tag 前停止。恢复审计源码 `d039b400f91104e4a90f317470a3667ea0cb52e5`，[恢复主线 CI](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52373670385) 5/5、[最终恢复审计与发布](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52376075980) 成功，原构建附件未重包、tag 保持原构建 SHA。
- 最终 artifact 18081681977，SHA-256 `809aee44dba601b9c90cb4bfeaf1927bd8cd202043c5c89a165b603303a0e2d2`。Windows ZIP 120 文件、WebPayload 55 文件严格审计零问题；37 个 Windows payload、54 个 Web manifest 文件与 7 个公开附件 SHA-256/大小均核验。英语/简中 engine-only RomFS 19/23 项精确白名单验证。Windows payload 的唯一额外文件为 759 条版本化简中跟随台词 FMT1，源重新转换逐字节比对；不是原游戏资源包。未发布 macOS 或新 CIA。详见 [发布验收证据](RELEASING.md#published-v065-evidence)。
- **必须完整升级**：v0.6.4 → v0.6.5 英文数据 ABI `6270d1cb` → `536d9129`、简体中文 `c7966dc6` → `fa3c7fa8`（pack schema 1）。使用同语言新构建器全量生成数据或内嵌版，不能仅更新旧数据的引擎；存档编码保持原样。

#### v0.6.4

- [正式 Release v0.6.4](https://github.com/JiangHanAi/emerald-3ds/releases/tag/v0.6.4)，发行源码 `05b48f950a0f98d0db6f7afd333035060a45e63d`。[主线 CI](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52314117453) 5/5、[发行构建](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52314130208) 2/2；7 个附件及 37 个 Windows payload 哈希校验通过。英文 ABI `584086c6` → `6270d1cb`，简体中文 `f45befa6` → `c7966dc6`（pack schema 1），必须全量重新生成数据；真机画面尚未独立验收。

#### v0.6.3

- [正式 Release v0.6.3](https://github.com/JiangHanAi/emerald-3ds/releases/tag/v0.6.3)，发行源码 `0e84308a1baeadfb909e01485872f1d668483300`。附英文、简体中文的 engine-only 3DSX、Windows Builder、WebPayload、SMDH、manifest、SHA256SUMS；未发布 macOS 包或新 CIA。
- [主线 CI 52247258825](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52247258825) 5/5、[发行构建 52247302138](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52247302138) 2/2 通过；Windows ZIP 120 文件、WebPayload 55 文件的严格 ROM 审计均零问题；正式发行 7 个附件和 37 个 Windows payload 哈希校验通过。实际真机／模拟器画面仍待单独验收。
- **必须完整升级**：v0.6.2 → v0.6.3 英文数据 ABI `dc1e4098` → `584086c6`，简体中文 ABI `1236133b` → `f45befa6`，pack schema 仍为 1。不能仅替换引擎可执行文件；用新版对应语言构建器重新生成数据包或内嵌版，保留现有存档。具体见 [安装指南](INSTALLATION.md)。
