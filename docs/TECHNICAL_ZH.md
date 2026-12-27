# Emerald 3DS 简体中文增强版技术说明文档

本文档基于 `v0.6.2` 代码库实况整理，全面说明本分支在 [ZallaxDev/emerald-3ds](https://github.com/ZallaxDev/emerald-3ds) 原版 3DS 移植基础上实现的 **简体中文完整汉化**、**五代动态战斗精灵（`.g5s`）**、**OpenDSP 开源音频兜底** 与 **双语桌面构建器 / 单文件直玩版（`Emerald3DS.3dsx`）** 的核心架构与开发规范。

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
  - **宿主可测纯 C99 模块**（如 `3ds_pak.c`、`3ds_input_decode.c`、`3ds_video_decode.c`、`3ds_gen5_sprite_decode.c`、`3ds_zh_text.c`、`3ds_opendsp_decode.c`）：不依赖 `<3ds.h>`，全部注册于 [`3ds_port/Makefile`](../3ds_port/Makefile) 的 `VERIFY_HOST_CHECKS`，由宿主机以 `-std=c99 -Wall -Wextra -Werror` 编译验证。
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
- **启动期数据异常简体中文直绘**：[`3ds_data.c`](../3ds_port/src/3ds_data.c) 为数据包缺失、魔数错误、ABI 版本不匹配及 ROM 校验失败等启动异常补齐简体中文文案；[`3ds_platform.c`](../3ds_port/src/3ds_platform.c) 在 `CTR_LANG_ZH_CN` 下于 `CtrPlatform_ShowDataError()` 中直接加载 `romfs:/engine/fonts/chinese_normal.latfont` 并配合内置 5×7 ASCII 点阵（`sFatalAscii5x7`）与纯 C99 UTF-8 解码器 `CtrZh_NextUtf8Codepoint()` 向顶屏帧缓冲渲染清晰中文提示；仅当字库缺失等极端场景才安全回退至英文控制台输出。
- **文本本地化流水线**：[`localize_chinese.py`](../tools/localize_chinese.py) 消费 [`tools/locales/zh_cn/`](../tools/locales/zh_cn)、[`charmap_zh.txt`](../3ds_port/assets/fonts/charmap_zh.txt) 与简体中文脚本/表格清单，并在 [`randomizer_locale_test.py`](../3ds_port/tests/randomizer_locale_test.py) 中维护补丁地址一致性校验。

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
- 通过独立后台线程异步读盘解码；当文件缺失、尚未加载完成、检验失败或遇到训练家立绘、蛋、替身玩偶时，**自动静默无缝回退至原版 GBA 战斗贴图**。
- **图鉴顶屏动态精灵渲染**：[`3ds_dex_top.c`](../3ds_port/src/3ds_dex_top.c) 在图鉴展开时调用 `CtrGen5_PrepareDex()` / `CtrGen5_DrawDex()`（按 `CtrGen5_ComputeDexScale()` 适配 2× 视窗与顶边钳制），直接复用既有 128 KiB 线性堆槽位图集（零新增 VRAM），并在 [`video/present.inc`](../3ds_port/src/video/present.inc) 中按 `CtrGen5_ConsumeTexDirty()` 触发 PICA200 纹理缓存失效；同时 [`3ds_gen5_sprite_game.c`](../3ds_port/src/3ds_gen5_sprite_game.c) 仅在退出战斗时清理战斗槽位，避免在图鉴等非战斗界面反复清空图集。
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
  - [`ci.yml`](../.github/workflows/ci.yml)：在每次推送运行 `release_audit.py --repo . --strict`、Python 3.11 / 3.15.2 构建器单元测试、`gcc -std=c99 -Werror` 宿主测试（含 `opendsp_test`、`zh_text_test`、`gen5_sprite_test`）以及 Docker 固定工具链下的全量 3DS 编译（同时验证 `STEREO_BATTLE=1` 与 `STEREO_BATTLE=0`）。
  - [`release.yml`](../.github/workflows/release.yml)：手动触发 `Build Release` 时在锁定 Docker 环境编译英文与 `--chinese` 中文引擎、配方与预编译体素，再在 Windows Runner 打包 `Emerald3DS-Builder.exe`，执行携带真实基准 ROM 的 `release_audit.py --strict --rom` 审计并输出 `SHA256SUMS.txt` 与 GitHub Release 资产。
