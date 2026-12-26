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
- **固定线性堆预分配**：在 `CtrVideo_Init()` 启动阶段于 **8 MiB 线性堆（`C3D_TexInit`）** 预分配 4 个固定 `128×128 RGBA5551` 槽位（例如 1 张 `256×256 RGBA5551` 图集纹理，`4 × 32 KiB = 128 KiB`），全生命周期复用，**严禁每帧重复分配或释放**。
- **PICA200 纹理布局与缓存一致性**：
  - CPU 写入纹理数据时必须按 [`CtrVideo_Texel()`](3ds_port/src/3ds_video_decode.c) 执行 8×8 tile + Morton Swizzle；
  - 更新线性纹理后必须调用 `C3D_TexFlush`（即 `GSPGPU_FlushDataCache`），并在绘制前触发 PICA200 纹理缓存失效（`TexCacheDrop()`），防止实机纹理花屏或采样残留旧帧。

### 2.3 外部资源分发与异步只读加载
- 独立可选目录：`sdmc:/3ds/emerald3ds/gen5_sprites/`，按需流式只读加载。
- **绝不混入 `emerald3ds.pak`**，也**绝不修改 `romfs:/engine/abi.bin` 校验**。
- **异步加载与静默回退**：SD 卡 I/O 禁止阻塞游戏主线程或渲染线程，须通过独立后台线程异步读取；当目录缺失、单文件缺失、文件校验失败或尚未加载完成时，以及遇到训练家立绘、替身玩偶（Substitute）、蛋等非宝可梦战斗图元时，**静默无缝回退至原版 GBA 战斗精灵**。

### 2.4 底部触屏菜单（`ENHANCEMENTS`）开关与持久化
- 开关定义于 `3ds_port/src/3ds_extras.c`（`gCtrExtras[]`）并在 `3ds_port/src/3ds_bottom_options.inc` 注册对应 UI 行，通过 `3ds_settings.c` 的异步线程持久化至 `sdmc:/3ds/emerald3ds/settings.txt`。
