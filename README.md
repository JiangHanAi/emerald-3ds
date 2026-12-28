<p align="center">
  <img src="https://i.postimg.cc/XJRQB9cc/logo2.png" alt="Emerald 3DS" width="480">
</p>

<h1 align="center">Emerald 3DS</h1>

<p align="center">
  <strong>Rediscover Hoenn. Two screens. A new perspective.</strong><br>
  A native Nintendo 3DS port with a touch interface and an optional voxel overworld.
</p>

<p align="center">
  <a href="https://github.com/JiangHanAi/emerald-3ds/releases/latest"><img src="https://img.shields.io/badge/Releases-Download_Windows_Builder-2563EB?style=for-the-badge&amp;logo=github&amp;logoColor=white" alt="Download the latest Windows Builder from Releases"></a>
  <a href="https://emerald-3ds.com/"><img src="https://img.shields.io/badge/Upstream-Web_builder-168B67?style=for-the-badge&amp;logo=firefoxbrowser&amp;logoColor=white" alt="Upstream web builder"></a>
  <a href="https://x.com/DustZallax"><img src="https://img.shields.io/badge/Follow-%40DustZallax-18181B?style=for-the-badge&amp;logo=x&amp;logoColor=white" alt="Follow @DustZallax on X"></a>
  <a href="https://discord.com/invite/tfqHF8496P"><img src="https://img.shields.io/badge/Discord-Join_the_community-5865F2?style=for-the-badge&amp;logo=discord&amp;logoColor=white" alt="Join the community on Discord"></a>
  <a href="https://ko-fi.com/zallax"><img src="https://img.shields.io/badge/Ko--fi-Buy_me_a_coffee-FF5E5B?style=for-the-badge&amp;logo=kofi&amp;logoColor=white" alt="Buy Zallax a coffee on Ko-fi"></a>
</p>

## 简体中文增强版 · v0.6.5（五代动态精灵全界面清晰度与切换修复）

本仓库基于上游 **[ZallaxDev/emerald-3ds](https://github.com/ZallaxDev/emerald-3ds)** 构建，在原版双屏 3D 体素、昼夜光照与触屏交互特性之外，重点新增并维护以下内容：

**[v0.6.5 正式发行版](https://github.com/JiangHanAi/emerald-3ds/releases/tag/v0.6.5) · [Windows 构建器直接下载](https://github.com/JiangHanAi/emerald-3ds/releases/download/v0.6.5/Emerald3DS-v0.6.5-Windows.zip)** · [更新日志](CHANGELOG.md#065--2026-12-29) · [历史版本 v0.6.4](https://github.com/JiangHanAi/emerald-3ds/releases/tag/v0.6.4)

- **离线中文拼音输入法（v0.6.3）**：中文命名界面默认打开下屏拼音页，支持触屏 QWERTY、候选字翻页、退格、光标编辑及双字节汉字预览。沿用原版存档字节预算：主角名 7B、箱子名 8B、宝可梦昵称 10B（汉字占 2B）。
- **译名与异常状态（v0.6.3）**：审校已确认的 154 项术语及关联对白，保留指定译名例外及已有字库编码；战斗、队伍、详情页的中毒、麻痹、睡眠、冰冻、烧伤、病毒、濒死等状态标识根据界面汉化，血量统一保留 `HP`。
- **简体中文完整汉化**：采用双字库字模引擎渲染，涵盖简体中文标题 Logo 与流光窗口特效、剧情脚本、宝可梦/招式/特性/道具/图鉴文本、下屏 3DS 原生效用界面、**759 条跟随宝可梦互动台词**，以及数据包缺失/版本不匹配时的**顶屏简体中文异常报错界面**。跟随互动台词随 Windows 构建器提供。
- **五代动态精灵（`.g5s`，v0.6.5 呈现修复）**：战斗正背面、图鉴双屏、精灵详情、仓库预览、命名、选择初始精灵、进化、孵化、交换、华丽大赛、领航员和名人堂等大图沿用 v0.6.4 覆盖；现按各界面原图可见范围、脚底锚点等比适配，保留可用像素细节。加载等待时保持空位，不闪回原版或串入上一只；缺失或不支持时安全回退，双打相同原图也不会误吞 BG。128 KiB 线性堆图集复用，普通、异色和形态独立；小图标、体型剪影、训练家及未孵化的蛋保留原样。[覆盖与验证清单](docs/GEN5_PORTRAIT_COVERAGE.md)
- **双语桌面构建器（`Emerald3DS-Builder.exe`）**：支持 **简体中文 / English** 界面切换，支持 **标准拆分包**（`Emerald3DS.3dsx` + `emerald3ds.pak`）与 **单文件直玩版**（内嵌游戏数据 `Emerald3DS.3dsx`）；自动记忆上次路径与选项配置、实时显示五代贴图本地缓存命中与断点续传进度，并提供“打开输出目录”快捷按钮。
- **开箱即响的音频兜底（OpenDSP）**：引擎内置开源 **OpenDSP**（BSD 2-Clause）作为自动兜底方案；已配置 `SD:/3ds/dspfirm.cdc` 时优先使用原有固件，全新模拟器（如 Azahar）或未导出固件的实机在缺少 `dspfirm.cdc` 时也会自动发声。

> v0.6.5 正式发行已通过[主线 CI 5/5](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52354801288)、[双语引擎与 Windows 打包](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52357055400)、[最终附件恢复审计与发布](https://github.com/JiangHanAi/emerald-3ds/actions/runs/52376075980)，7 个公开附件的 SHA-256 与大小全部核验一致。宿主回归和 Windows Azahar 专项 GPU 帧序列已通过；完整新版 Windows 模拟器实景、Android Azahar 和 3DS 真机视觉尚未独立验收。
>
> 完整实现细节与扩展规范请参阅 **[简体中文增强版技术说明文档（docs/TECHNICAL_ZH.md）](docs/TECHNICAL_ZH.md)**。

### 中文版安装与打包步骤

新版同时提供英语和简体中文引擎。升级到 v0.6.5 时，请使用对应版本的构建器**完整重新生成同语言游戏数据包或单文件版**，不要混用旧数据包及新引擎。安装器会备份现有存档及相关进度；建议先备份 SD 卡存档。**本次数据 ABI 已变更**：英语 `6270d1cb` → `536d9129`，简体中文 `c7966dc6` → `fa3c7fa8`，pack schema 仍为 1。[正式数据清单](https://github.com/JiangHanAi/emerald-3ds/releases/download/v0.6.5/web-manifest.json) · [详细安装与升级指南](docs/INSTALLATION.md)

1. 前往 **[Releases 下载页面](https://github.com/JiangHanAi/emerald-3ds/releases/latest)** 下载最新的 **`Emerald3DS-vX.Y.Z-Windows.zip`** 并完整解压到同一文件夹。
2. 自行准备合法提取的原版美/欧版《宝可梦 绿宝石》GBA ROM（`Pokémon Emerald (USA, Europe)`，SHA-1：`f3ae088181bf583e55daf962a92bb46f4f1d07b7`）。
3. 双击运行 **`Emerald3DS-Builder.exe`**：
   - 在 **游戏语言** 中选择 **`简体中文`**（或 `English`）；
   - 按需选择是否开启 **五代动态战斗贴图（含异色）** 及 **打包输出形式**（标准拆分包 / 单文件直玩版）；
   - 指定 3DS SD 卡根目录或输出文件夹后开始安装。
4. 将生成的 `/3ds/emerald3ds/` 目录写入 3DS SD 卡，通过 Homebrew Launcher 或模拟器打开（若未配置 `SD:/3ds/dspfirm.cdc`，引擎也会自动回退使用内置开源 `OpenDSP` 发声；实机如需原厂固件仍可自行放置 `/3ds/dspfirm.cdc`）。

> **合规声明**：本仓库与所有 Releases 附件均经过严格审计，**不包含任何原版游戏 ROM 或受版权保护的提取数据**。由构建器生成的 `emerald3ds.pak` 与内嵌数据单文件版 `Emerald3DS.3dsx` 仅限个人本地游玩，请勿公开分享或分发。

---

## Get the latest version — directly in your browser (Upstream)

**Visit the upstream [emerald-3ds.com](https://emerald-3ds.com/) web builder for upstream releases. For this fork's latest Simplified Chinese release, download its [Windows Builder](https://github.com/JiangHanAi/emerald-3ds/releases/latest).** The upstream website does not necessarily serve this fork's version or data ABI.

The website includes the **complete installation and update instructions**, **sound setup** and **frequently asked questions**. Start there whether you are installing for the first time, updating or troubleshooting.

> **Need help? Please read the instructions and FAQ on [emerald-3ds.com](https://emerald-3ds.com/) before opening an issue or asking on Discord.** If your question is still unanswered, include your console or emulator, game version and the exact error message when asking for help.

<p align="center">
  <a href="#screenshots">Screenshots</a> &nbsp; · &nbsp;
  <a href="#features">Features</a> &nbsp; · &nbsp;
  <a href="https://emerald-3ds.com/">Web builder, instructions &amp; FAQ</a> &nbsp; · &nbsp;
  <a href="#documentation">Documentation</a> &nbsp; · &nbsp;
  <a href="#community">Community</a> &nbsp; · &nbsp;
  <a href="#support-the-project">Support the project</a>
</p>

---

Emerald 3DS brings the adventure to Nintendo 3DS as
**native homebrew**. The game runs on the top screen, while a dedicated touch
interface on the bottom screen replaces the START menu. Enable the optional
**voxel overworld** to explore supported areas from a new angle.

## Screenshots

<p align="center"><em>A look at the adventure across both screens.</em></p>

<table>
  <tr>
    <td><img src="https://i.postimg.cc/h42VQzvT/10-10-26-18-38-57-898.png" alt="Screenshot 1" width="400"></td>
    <td><img src="https://i.postimg.cc/d1BrBDBc/10-10-26-18-39-27-88.png" alt="Screenshot 2" width="400"></td>
  </tr>
  <tr>
    <td><img src="https://i.postimg.cc/bwtn5mTG/10-10-26-18-29-16-693.png" alt="Screenshot 3" width="400"></td>
    <td><img src="https://i.postimg.cc/vmwnw5qC/10-10-26-18-28-18-321.png" alt="Screenshot 4" width="400"></td>
  </tr>
</table>

<details>
<summary><strong>View more screenshots · 9 more images</strong></summary>

<br>

<table>
  <tr>
    <td><img src="https://i.postimg.cc/gj7wSh6W/10-10-26-18-27-40-122.png" alt="Screenshot 5" width="400"></td>
    <td><img src="https://i.postimg.cc/ZYsyKGsg/10-10-26-18-27-45-633.png" alt="Screenshot 6" width="400"></td>
  </tr>
  <tr>
    <td><img src="https://i.postimg.cc/9FvRyGh4/10-10-26-18-37-47-426.png" alt="Screenshot 7" width="400"></td>
    <td><img src="https://i.postimg.cc/pLbrmRfF/10-10-26-18-45-48-07.png" alt="Screenshot 8" width="400"></td>
  </tr>
  <tr>
    <td><img src="https://i.postimg.cc/s2fh23yr/10-10-26-18-47-44-358.png" alt="Screenshot 9" width="400"></td>
    <td><img src="https://i.postimg.cc/dtm3Zg5t/10-10-26-18-49-30-756.png" alt="Screenshot 10" width="400"></td>
  </tr>
  <tr>
    <td><img src="https://i.postimg.cc/J4q7zZzd/10-10-26-18-51-13-56.png" alt="Screenshot 11" width="400"></td>
    <td><img src="https://i.postimg.cc/659wgqfj/10-10-26-18-52-28-651.png" alt="Screenshot 12" width="400"></td>
  </tr>
 
</table>

</details>

## Features

| | What to expect |
| :--- | :--- |
| **Native 3DS homebrew** | Runs directly on the console's ARM11 using libctru, Citro2D and Citro3D, without an emulator. |
| **Two screens, one adventure** | The game on top, with a dedicated touch interface below in place of the START menu: party, bag, Pokédex and map, the game's own menus as buttons, a touch keyboard, and touch screens for the Berry Blender, contests, Easy Chat, the Battle Factory and the Safari Zone. |
| **Language support (upstream + fork)** | English, Spanish, French, Italian, German (experimental) and Japanese (experimental), each built from your own cartridge of that language: texts, graphics and credits come from your ROM. Brazilian Portuguese and Simplified Chinese are fan translations built from the English cartridge. |
| **v0.6.5 Gen 5 portraits** | Native and classic large pictures, including both Dex screens, Summary, PC, naming, battle and event scenes, fit the original visible footprint with sharp source pixels and identity-safe asynchronous loading. Original small icons, Size silhouettes and unsupported effects remain faithful; missing assets safely fall back. |
| **v0.6.3 Chinese enhancements** | The fork's Simplified Chinese variant includes offline Pinyin naming, reviewed Chinese terminology and dialogue, localized battle/party/summary status badges, and unchanged HP labels. This release bundles English and Simplified Chinese; other supported languages require upstream/source builds. |
| **Optional voxel overworld** | Most of Hoenn modelled in 3D, inside and out: buildings, interiors, trees and terrain relief, with weather, real-time shadows, moonlit nights and real stereoscopic 3D on a New 3DS. |
| **HD battle interface & Gen 5 sprites** | Info boxes and text box drawn at the top screen's full resolution; optional 3D battles over the voxel world, plus optional Gen 5 animated battle sprites (`.g5s`, normal + shiny) toggled in `ENHANCEMENTS`. |
| **Follower Pokémon** | Optional: your lead Pokémon walks behind you with its HeartGold/SoulSilver overworld sprite and answers when you talk to it. |
| **Optional day/night lighting** | Morning, daylight, sunset and night outdoors in 2D and voxel mode, lit windows and street lamps, and a clock that can run up to 120X. |
| **Event legendaries** | Jirachi, Deoxys, Celebi, Mew, Latias and Latios, Lugia and Ho-Oh can be met in the game itself, through new quests and the event tickets. |
| **Game modes** | Optional Nuzlocke tracker and a randomizer for wild Pokémon, starters and trainers, by one reproducible seed. |
| **Local wireless play** *(experimental)* | Union Room, trades, battles, Berry Blender, minigames and link contests between 3DS systems nearby. |
| **Enhancements** | All optional: physical/special split, IVs and EVs on the summary, infinite TMs, running indoors, Repel prompt, visible (and aggressive) wild Pokémon, a remote PC, battle speed, enhanced flying, faster speeds and more. |
| **Built from your own cartridge** | The builder generates the game data locally from your own dump. No ROM content is distributed. |

### A new perspective on Hoenn

The voxel overworld is **off by default**. Open **OPTIONS → 3D → CAMERA** on
the bottom screen and enable **VOXEL 3D**, then adjust **3D ANGLE** and
**3D ZOOM** to set your camera. On a New 3DS, raise the 3D slider for a
stereoscopic world; **3D STEREO** and **3D DEPTH** (OPTIONS → 3D → PICTURE)
control it, and **SHADOW QUALITY** chooses between real-time and baked
shadows.

> **3D mode is a work in progress.** Most towns, routes, caves and interiors
> are now modelled, but there are still faults, flat elements and other
> problems, which are being fixed version by version. See the
> [voxel status](docs/VOXEL_STATUS.md) for each map's state.

### Day and night

In **OPTIONS → WORLD → CLOCK**, set **DAY / NIGHT** to **AUTO** to enable
outdoor lighting inspired by HeartGold/SoulSilver. It is **OFF by default**;
indoors, caves, underwater areas, menus and classic battles keep their
original colours. Nights have a soft moonlit blue, and in the voxel world
the moon casts its own shadows, fireflies drift over the grass and windows
and street lamps glow warm.

**CLOCK SPEED** selects **1X, 6X, 12X, 24X, 60X or 120X**. At 1X, lighting
follows Emerald's own clock; higher speeds advance a separate clock (60X is
a day in 24 real minutes) and berries grow with it. Daily events and the
GBA save format stay original, and time with the console asleep or off runs
at 1X. Back up `emerald3ds.clock` and `emerald3ds.clock.bak` together with
`emerald3ds.sav`.

**WILD POKEMON → TIMED** changes some grass encounters by morning, day and
night on routes 101–104, 110, 114, 116–117, 119–121 and 123, Mt. Pyre, Victory
Road and the Sky Pillar, where it also brings back Ruby and Sapphire's
Surskit, Zangoose, Meditite, Medicham and Dusclops (**ORIGINAL**, the default,
keeps the original tables; [who appears where and when](docs/TIMED_ENCOUNTERS.md)). **SHOW CLOCK SPEED → ON** shows the
clock's rate beside the time on the bottom screen. More in the [day/night guide](docs/DAY_NIGHT.md).

### Follower Pokémon and local wireless

**OPTIONS → WORLD → FIELD → FOLLOWER** makes your lead Pokémon walk behind you.
Its sprites and messages come from HeartGold/SoulSilver: the builder
downloads them while it builds (the only step that needs an Internet
connection; without one, the game is built without them).

**Local wireless play is experimental**: two to four consoles with the same
version and language can meet in the Union Room and use the link features of
Pokémon Centers, the Berry Blender, contests and the Battle Tower. Expect
bugs, and back up your save before trying it.

## Getting started

### Upstream website (for upstream releases)

1. Open **[emerald-3ds.com](https://emerald-3ds.com/)** and follow the instructions for your console or emulator.
2. Select your **own clean, supported Pokémon Emerald ROM** in the web builder (see [supported cartridges](#supported-cartridges)).
3. Generate and download the game files, then follow the website's installation guide to place them correctly.
4. Complete the **sound setup** described in the guide before launching the game.

**Everything is generated in your browser. You do not need to download or install the Windows builder, Python or this repository.** You only download the resulting game files. Your ROM is processed locally in your browser and is not uploaded.

For a physical console, you need a **Nintendo 3DS / 2DS family console with custom firmware** and access to its SD card. Follow the website's instructions for the available launch methods.

### Supported cartridges

The game is built in the language of the cartridge you dump. Only clean,
unmodified dumps are accepted:

| Language | Cartridge | Game code |
| :--- | :--- | :--- |
| English | Pokémon Emerald Version (USA, Europe) | BPEE |
| Spanish | Pokémon Edición Esmeralda (Spain) | BPES |
| French | Pokémon Version Émeraude (France) | BPEF |
| Italian | Pokémon Versione Smeraldo (Italy) | BPEI |
| German (experimental) | Pokémon Smaragd-Edition (Germany) | BPED |
| Japanese (experimental) | Pocket Monsters Emerald (Japan) | BPEJ |
| Brazilian Portuguese | Pokémon Emerald Version (USA, Europe), choosing Portuguese in the builder | BPEE |
| Simplified Chinese | Pokémon Emerald Version (USA, Europe), choosing 简体中文 in the builder | BPEE |

Other languages and ROM hacks are not supported.

### Updating or having trouble?

For the fork, use its [installation and update guide](docs/INSTALLATION.md). Use the matching v0.6.5 builder for a complete regeneration; do not mix versions. The upstream [website's instructions and FAQ](https://emerald-3ds.com/) cover upstream releases.

- **No sound?** See the sound setup instructions. The fork includes OpenDSP fallback since v0.6.2; a locally dumped firmware file, where available, takes precedence.
- **Using an emulator?** Follow the emulator instructions and use its emulated SD card location.
- **Missing or incompatible data pack?** Check the installation and update instructions and make sure your files match the release.
- **Still stuck?** Check the FAQ before asking for help on Discord or opening an issue.

<details>
<summary><strong>Alternative: desktop builder (Windows, Linux and macOS)</strong></summary>

### Windows

1. Download `Emerald3DS-vX.Y.Z-Windows.zip` from the [latest GitHub release](https://github.com/JiangHanAi/emerald-3ds/releases/latest) (for English/Simplified Chinese, offline Pinyin naming, Chinese status badges, Gen 5 battle sprites, bilingual UI and standalone `.3dsx` support) or [upstream](https://github.com/ZallaxDev/emerald-3ds/releases/latest), and extract the whole ZIP.
2. Run `Emerald3DS-Builder.exe`, choose your supported ROM, language, optional Gen 5 battle sprites, output mode, and your SD card, then press **Install**.
3. Follow the [installation guide](docs/INSTALLATION.md), including sound setup, and launch the game from the Homebrew Launcher.

The builder writes `/3ds/emerald3ds/Emerald3DS.3dsx`, `Emerald3DS.smdh` and `emerald3ds.pak` (or a standalone embedded `Emerald3DS.3dsx` when the embedded output mode is selected). Your ROM is only read, not copied, uploaded or modified. The desktop builder needs an Internet connection only to download the optional follower and Gen 5 sprites.

When an existing save is present, each desktop-builder install creates a new backup of it and any available clock/tracker companions in `SD:/3ds/emerald3ds/backup/<YYYYMMDD-HHMMSS>[-N]/`. Backups accumulate and are never pruned automatically. You can remove older backup folders manually when no longer needed; keep a recent complete backup. See the [builder documentation](builder/) for the backed-up files and incomplete `.partial` folders.

### Linux and macOS

Run the builder from source with **Python 3.11+ and Pillow**, using the `payload/` folder from the matching release ZIP:

```sh
python -m emerald3ds_builder --payload /path/to/payload install --rom /path/to/rom.gba --sd /path/to/card
```

See the [builder documentation](builder/) for setup and additional commands, and the [installation guide](docs/INSTALLATION.md) for updates.

</details>

## About this repository

**This repository contains no game content.** It holds the port's own code,
the tools that build it and the builder that turns *your own* cartridge dump
into the game's data pack. Nothing derived from the ROM is distributed here or
in the releases.

| Component | Location | Role |
| :--- | :--- | :--- |
| Engine | [pret/pokeemerald](https://github.com/pret/pokeemerald) · [`upstream.lock`](upstream.lock) | The Pokémon Emerald decompilation, pinned to a specific revision. |
| Port patches | [`patches/pokeemerald/`](patches/pokeemerald) | The port's changes to the upstream engine. |
| 3DS backend | [`3ds_port/`](3ds_port) | ARM11 backend, GPU compositor, NDSP audio, touch UI and voxel overworld. |
| Data builder | [`builder/`](builder/) | Creates the data pack locally from the player's own supported ROM. |

## Building from source

```sh
python tools/bootstrap.py        # pinned upstream + patches + port -> build/upstream
python tools/bootstrap.py --make # also builds the 3DSX there
python tools/bootstrap.py --make --spanish-rom esmeralda.gba  # Spanish build
python tools/bootstrap.py --make --french-rom emeraude.gba    # French build
python tools/bootstrap.py --make --italian-rom smeraldo.gba   # Italian build
python tools/bootstrap.py --make --port-lang pt_br             # Brazilian Portuguese build
python tools/bootstrap.py --make --port-lang zh_cn             # Simplified Chinese build
python tools/bootstrap.py --make --german-rom smaragd.gba      # German build
python tools/bootstrap.py --make --japanese-rom emerald-ja.gba # Japanese build
```

The Spanish, French, Italian and Japanese builds take their texts and graphics
from your own clean Spanish (BPES), French (BPEF), Italian (BPEI) or Japanese
(BPEJ) ROM; see
[Pokémon Esmeralda en español](docs/SPANISH.md),
[Pokémon Émeraude en français](docs/FRENCH.md),
[Pokémon Smeraldo in italiano](docs/ITALIAN.md) and
[ポケットモンスター エメラルド（日本語版）](docs/JAPANESE.md); the German build reads a clean
German (BPED) ROM, see [Pokémon Smaragd auf Deutsch](docs/GERMAN.md).

Start with the [development guide](docs/DEVELOPMENT.md) for requirements,
the development loop, loose data, data packs and host tests.

## Documentation

**For players: [emerald-3ds.com](https://emerald-3ds.com/) brings together the web builder, complete instructions and FAQ.** The repository guides below provide additional reference and development documentation.

| Guide | What's inside |
| :--- | :--- |
| [Install and update](docs/INSTALLATION.md) | Installation, sound setup and updating an existing installation. |
| [Technical guide (zh-CN)](docs/TECHNICAL_ZH.md) | Architecture and specifications for Simplified Chinese, Gen 5 `.g5s` sprites, OpenDSP fallback, standalone builds, and CI/Release pipelines. |
| [Development](docs/DEVELOPMENT.md) | Build requirements, workflow and tests. |
| [Spanish build](docs/SPANISH.md) | Playing in Spanish with your own Pokémon Esmeralda (Spain) ROM. |
| [French build](docs/FRENCH.md) | Playing in French with your own Pokémon Émeraude (France) ROM. |
| [Italian build](docs/ITALIAN.md) | Playing in Italian with your own Pokémon Versione Smeraldo (Italy) ROM. |
| [Portuguese build](docs/PORTUGUESE.md) | The whole game in Brazilian Portuguese, from your own English ROM ([leia em português](README.pt-BR.md)). |
| [German build](docs/GERMAN.md) | Playing in German with your own Pokémon Smaragd-Edition (Germany) ROM (experimental). |
| [Japanese build](docs/JAPANESE.md) | Playing in Japanese with your own Pocket Monsters Emerald (Japan) ROM (experimental). |
| [Voxel status](docs/VOXEL_STATUS.md) | The state of every map and room in the 3D world. |
| [Event legendaries](docs/LEGENDARY_EVENTS_TESTING.md) | How to reach each event legendary, and the test list (spoilers). |
| [Architecture](docs/ARCHITECTURE.md) | How the engine and the 3DS backend fit together. |
| [Asset pipeline](docs/ASSET_PIPELINE.md) | How game data is prepared for the port. |
| [Releasing](docs/RELEASING.md) | Building and packaging a release. |
| [Contributing](CONTRIBUTING.md) | Guidelines for contributing to the project. |
| [Changelog](CHANGELOG.md) | Changes across releases. |

## Community

Before asking for installation or update help, please check the **[website instructions and FAQ](https://emerald-3ds.com/)**.

Join the **[Discord community](https://discord.com/invite/tfqHF8496P)** to
talk about the project and share your adventures in Hoenn. Follow
**[@DustZallax on X](https://x.com/DustZallax)** for project updates and
to stay in touch.

<p align="center">
  <a href="https://discord.com/invite/tfqHF8496P"><img src="https://img.shields.io/badge/Join_us_on-Discord-5865F2?style=for-the-badge&amp;logo=discord&amp;logoColor=white" alt="Join us on Discord"></a>
</p>

## Support the project

If you're enjoying this new way to explore Hoenn, you can **buy me a coffee**
on Ko-fi. It's an optional way to support my work on the project, and every
coffee is appreciated. Thank you for being part of the adventure!

<p align="center">
  <a href="https://ko-fi.com/zallax"><img src="https://img.shields.io/badge/Buy_me_a_coffee-Support_on_Ko--fi-FF5E5B?style=for-the-badge&amp;logo=kofi&amp;logoColor=white" alt="Buy Zallax a coffee — support on Ko-fi"></a>
</p>

You can also support the project by starring the repository, sharing it
or [contributing](CONTRIBUTING.md).

---

## Provenance and licences

Only original Emerald 3DS code, tools and documentation are licensed by this
project, under [CC BY-NC-SA 4.0](LICENSE-PORT.md) since 0.5.0: fork it, change
it and share it with credit, not for profit, and under the same licence. The decompilation, the game and
third-party components keep their own terms; see [NOTICE.md](NOTICE.md) and
[docs/PROVENANCE.md](docs/PROVENANCE.md). AI-assisted tooling was used during
development: [AI_DISCLOSURE.md](AI_DISCLOSURE.md).

Emerald 3DS is an unofficial fan project, not affiliated with or endorsed by
Nintendo, Game Freak, Creatures or The Pokémon Company. Pokémon and Pokémon
Emerald are trademarks of their respective owners.
