# AGENTS.md — Emerald 3DS 开发与扩展开发规范

本项目基于 `ZallaxDev/emerald-3ds`（Nintendo 3DS 原生 `pret/pokeemerald` 移植版）。所有变更须严格遵守以下架构边界与扩展规范。

## 1. 仓库架构与编译边界

- **两类编译单元（详见 `docs/ARCHITECTURE.md`）**：
  - **游戏编译单元**（`build/root/**`、`build/bridge/**`、`build/voxel/**`）：编译宏含 `-DPORT_BRIDGE -DPLATFORM_3DS -DPORTABLE -DMODERN=1`，**严禁** `#include <3ds.h>` 或直接调用 `libctru`/`citro2d`/`citro3d`。
  - **原生编译单元**（`3ds_port/src/*.c`）：使用 `libctru`/`citro2d`/`citro3d`，开启 `-std=gnu99 -Wall -Wextra -Werror`。
  - **跨边界通信**：统一通过 `3ds_port/include/` 下的纯 C 无 SDK 头文件声明。
- **上游 decomp 补丁原则（`CONTRIBUTING.md`）**：
  - 尽量将移植和扩展逻辑放在 `3ds_port/`；必须修改反编译源码时，保持最小钩子并以 `#ifdef PLATFORM_3DS` 或 `#ifdef PORT_BRIDGE` 包裹，修改后通过 `build/upstream` 同步至 `patches/pokeemerald/`。
- **纯 C 解码模块与宿主测试**：
  - 文件格式解析、像素解码、布局计算等无 SDK 逻辑须独立为纯 C99 模块（不依赖 `<3ds.h>`），并注册到 `3ds_port/Makefile` 的 `VERIFY_HOST_CHECKS` 以支持宿主端 `make verify` / `HOSTCC` 严格编译（`-std=c99 -Wall -Wextra -Werror`）。
- **合规审计**：
  - 禁止提交 ROM、存档、`.pak`、外部下载精灵素材（包括 `.g5s` / `FMN1` / `BTX0` 等二进制媒体）以及本地绝对路径。提交前须通过 `python tools/release_audit.py --repo . --strict`。

## 2. 五代动态战斗精灵（`.g5s`）扩展硬性约束

### 2.1 贴图内容与 `.g5s` 二进制格式
- 不复用 `followers/mon/*.bin`（`FMN1`），采用独立外部二进制包 **`.g5s`**（Magic `"G5S1"`，小端序）：
  - **统一画布**：`128×128`，转换阶段按脚底基线对齐（默认基线行 `baseline_y = 120`）。
  - **像素与调色板**：`8bpp` 索引色（索引 `0` 严格为透明 `0x0000`）+ 预转换为 PICA200 原生 `RGBA5551` 调色板（`((r5)<<11) | ((g5)<<6) | ((b5)<<1) | 1`）。
  - **动画与压缩**：每帧记录 `frame_delays_ms` 与帧级压缩编码（`0 = RAW`、`1 = RLE`、`2 = LZ4` raw block），`flags` 预留 `CTR_GEN5_FLAG_FEMALE = 1 << 2`。
- **文件命名与 ID 映射**：
  - 命名格式：`{bucket:04d}/{species_id:04d}_{form_id:02d}_{front|back}_{normal|shiny}.g5s`，其中百位分桶目录 `bucket = (species_id // 100) * 100`（如 `0000/`、`0100/`…`1000/`），支持 `1..9999` 号图鉴。
  - **`species_id` 必须为全国图鉴编号**（运行时通过 `SpeciesToNationalPokedexNum(species)` 转换；绿宝石内部 `SPECIES_*` 枚举在 251 号之后含有 `SPECIES_OLD_UNOWN_*` 占位）。
  - `form_id` 用于区分形态（如未知图腾 00..27、飘浮泡泡天气形态、代欧奇希斯形态等）。

### 2.2 128 KiB 线性堆纹理预算与 PICA200 内存布局
- **严禁占用 VRAM**：实机多图集 3D 体素战斗仅剩余约 194–210 KiB VRAM，且 `slots.inc` 依赖 `SLOT_WORLD_RESERVE (128 KiB)`。**禁止**新增常驻 VRAM 分配，也**禁止**修改 `VOXEL_CHUNK_VRAM_BUDGET`、`VOXEL_PAGE_VRAM_BUDGET` 或 `CtrVoxel_LendPagesGap()`。
- **固定线性堆预分配**：在 `CtrVideo_Init()` 启动阶段于 **8 MiB 线性堆（`C3D_TexInit`）** 预分配 4 个固定 `128×128 RGBA5551` 槽位（例如 1 张 `256×256 RGBA5551` 图集纹理，`4 × 32 KiB = 128 KiB`），战斗与图鉴顶屏（`3ds_dex_top.c` → `CtrGen5_PrepareDex` / `CtrGen5_DrawDex`）全生命周期复用该图集，**严禁每帧重复分配或释放**，也禁止新增 VRAM。
- **PICA200 纹理布局与缓存一致性**：
  - CPU 写入纹理数据时必须按 [`CtrVideo_Texel()`](3ds_port/src/3ds_video_decode.c) 执行 8×8 tile + Morton Swizzle；
  - 更新线性纹理后必须调用 `C3D_TexFlush`（即 `GSPGPU_FlushDataCache`），并在绘制前触发 PICA200 纹理缓存失效（`TexCacheDrop()`），防止实机纹理花屏或采样残留旧帧。

### 2.3 外部资源分发与异步只读加载
- 独立可选目录：`sdmc:/3ds/emerald3ds/gen5_sprites/`，按需流式只读加载。
- **绝不混入 `emerald3ds.pak`**，也**绝不修改 `romfs:/engine/abi.bin` 校验**。
- **异步加载与静默回退**：SD 卡 I/O 禁止阻塞游戏主线程或渲染线程，须通过独立后台线程异步读取；当目录缺失、单文件缺失、文件校验失败或尚未加载完成时，以及遇到训练家立绘、替身玩偶（Substitute）、蛋等非宝可梦战斗图元时，**静默无缝回退至原版 GBA 战斗精灵**。

### 2.4 底部触屏菜单（`ENHANCEMENTS`）开关与持久化
- 开关定义于 `3ds_port/src/3ds_extras.c`（`gCtrExtras[]`）并在 `3ds_port/src/3ds_bottom_options.inc` 注册对应 UI 行，通过 `3ds_settings.c` 的异步线程持久化至 `sdmc:/3ds/emerald3ds/settings.txt`。

## 3. 开源 OpenDSP 音频兜底规范

- **外部固件优先原则**：`3ds_port/src/3ds_audio.c` 中的 `CtrAudio_Init()` 须优先调用标准 `ndspInit()`（读取 `sdmc:/3ds/dspfirm.cdc` 或 `hb:ndsp`）；仅当其失败时，才从 `romfs:/engine/opendsp.cdc` 按需加载开源 OpenDSP，通过 `ndspUseComponent()` 注入后重试 `ndspInit()`。
- **许可与合规**：第三方目录 `3ds_port/third_party/opendsp/` 必须保留 `LICENSE`（BSD 2-Clause）与来源说明 `NOTICE.md`，并在 `tools/build_release.py` 与 `tools/build_web_payload.py` 中将其打包为 `LICENSES/opendsp-LICENSE.txt`（WebPayload 为 `licenses/opendsp-LICENSE.txt`）。
- **引擎分类与纯 C 校验**：`romfs/engine/opendsp.cdc` 在 `tools/port_common/staging.py` 中归属 `engine/*`（不改变 `abi.bin`）；`DSP1` 头解析与扩展邮箱协议须维持在纯 C99 模块 `3ds_port/src/3ds_opendsp_decode.c`，并接入 `VERIFY_HOST_CHECKS`（`verify-opendsp`）。

## 4. 简体中文（`PORT_LANG=zh_cn`）与单文件直玩版规范

- **双字库引擎与启动报错直绘**：`PORT_LANG=zh_cn` 生成 `romfs/engine/fonts/chinese_normal.latfont`、`chinese_small.latfont` 与 `OFL.txt`，不进入 `abi.bin`；双字节编解码、UTF-8 码点解码（`CtrZh_NextUtf8Codepoint`）与 UI 映射保留在纯 C99 模块 `3ds_port/src/3ds_zh_text.c` / `3ds_zh_ui.c`（通过 `verify-zh-text` 验证），`3ds_platform.c` 在数据包异常时直绘中文提示并保留英文控制台兜底。
- **下屏自研全拼输入法与命名边界**：
  - **离线词库与零新增 VRAM**：`3ds_port/scripts/gen_zh_pinyin.py` 仅允许使用 Python 标准库，基于 `3ds_port/assets/fonts/charmap_zh.txt` 与 `zh_pinyin_table.txt` 生成 `romfs/engine/fonts/zh_pinyin.bin`（`ZPY1` 格式，归属 `engine/*`，**不修改 `abi.bin`**）；运行时复用既有常驻中文字库渲染候选字，严禁新增 VRAM。
  - **纯 C99 核心与宿主校验**：检索与双字节安全编辑原语保留在无 `<3ds.h>` 的 `3ds_port/include/3ds_zh_ime.h` / `3ds_port/src/3ds_zh_ime.c`，并维持 `VERIFY_HOST_CHECKS`（`verify-zh-ime`）与 CI `host-tests` 校验。
  - **存档兼容性与补丁约束**：严禁扩容原版命名字节上限（`PLAYER_NAME_LENGTH = 7`、`BOX_NAME_LENGTH = 8`、`POKEMON_NAME_LENGTH = 10`）；`patches/pokeemerald/0115-chinese-naming-ime.patch` 须隔离在 `PLATFORM_3DS && CTR_LANG_ZH_CN`（及 `DrawMonTextEntryBox` 的 `CTR_LANG_ZH_CN`）下；`CtrNaming_NativeTap()` 必须仅对 `CTR_NAMING_TAP_KEY` 执行 `b & 0x0F` / `b >> 4`，以保留 `CTR_NAMING_TAP_ZH_PAIR` 完整 8 位次字节。
  - **`bottom_map_test.py` 切片红线**：修改 `3ds_port/src/3ds_bottom_naming.inc` 时，**禁止**改动原 `NAME_TABS`、`HIT_NAME_*` 枚举、`sNameTabPages`、`NameNextPage` 与 `NameTabOfPage` 定义；所有 `HIT_NAME_ZH_*`（`0x57`、`0x70..0x73`、`0x80..0x86`、`0x90..0xA9`）与 `ZhImeView` 逻辑须包裹在 `CTR_LANG_ZH_CN` 宏内。
- **单文件直玩版（`--embedded`）**：`builder/emerald3ds_builder/romfs.py` 在合并数据包与可选资源重写 `.3dsx` RomFS 时，必须完整保留原 `Emerald3DS.3dsx` 中的 `engine/*`（含中文字库、`zh_pinyin.bin` 与 `opendsp.cdc`）并写入 `data.embedded` 标记；生成的内嵌文件严禁提交仓库或附带至公开 Release。

> 更多实现细节与架构图参阅 [`docs/TECHNICAL_ZH.md`](docs/TECHNICAL_ZH.md)。
