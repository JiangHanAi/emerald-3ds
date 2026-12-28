# Install and update Emerald 3DS

These instructions target the fork's [published v0.6.5 release](https://github.com/JiangHanAi/emerald-3ds/releases/tag/v0.6.5).
Download its matching [Windows builder](https://github.com/JiangHanAi/emerald-3ds/releases/download/v0.6.5/Emerald3DS-v0.6.5-Windows.zip)
and keep the builder and payload together.
The upstream [releases](https://github.com/ZallaxDev/emerald-3ds/releases/latest)
and [website](https://emerald-3ds.com/) are separate; do not mix their files.
Download the ZIP attached to the release, not the automatically generated
source-code archives (those are only needed for the builder on Linux and
macOS, below).

The download **does not contain the game**. You need a clean dump of your own
Pokémon Emerald (USA, Europe) cartridge for the v0.6.5 release. Its builder
supports English and Simplified Chinese from that ROM; other language variants
are upstream/source options. The builder generates the game's data pack locally
from your ROM; it does not upload, copy or modify the ROM. Internet access is
only needed for optional follower and Gen 5 sprite downloads.

## 简体中文安装与升级速查

- 下载 [v0.6.5 Windows 构建器](https://github.com/JiangHanAi/emerald-3ds/releases/download/v0.6.5/Emerald3DS-v0.6.5-Windows.zip)，完整解压；选择自行合法提取的美欧版 BPEE ROM，游戏语言设为简体中文。
- 选择标准拆分包或单文件直玩版，以 SD 卡根目录或输出目录安装。升级 v0.6.5 时两个语言的数据 ABI 都已变更（英文 `536d9129`，简体中文 `fa3c7fa8`），必须使用同语言新版构建器完整重新生成数据或内嵌版；保留存档，建议先备份 SD 卡，不能只替换 `.3dsx`。
- 进入命名界面，下屏拼音页输入拼音并点击候选字，支持翻页、退格及英文/数字符号页；汉字占两个字节，主角名最多 7B、箱子名 8B、宝可梦昵称 10B。异常状态已汉化，HP 字样不变。
- 五代动态精灵开启后，战斗、图鉴、精灵详情等注册大图按原版可见占位等比适配；首次异步等待不再闪回原版，实际缺资源时保留原图。关闭选项保持原版。
- 发布包不含游戏 ROM、已生成的游戏数据或存档；连接网络仅用于可选精灵资源。无 `dspfirm.cdc` 时使用内置 OpenDSP 兜底。

## What you need

- A Nintendo 3DS / 2DS family console with custom firmware (Luma3DS) and the
  Homebrew Launcher.
- A clean Pokémon Emerald (USA, Europe) ROM with SHA-1
  `f3ae088181bf583e55daf962a92bb46f4f1d07b7`.
- Your console's SD card connected to your computer, or a folder whose
  contents you can copy to the root of that card.

## Install on Windows

1. Download `Emerald3DS-vX.Y.Z-Windows.zip` from the release and extract the
   **whole** ZIP to a folder.
2. Run `Emerald3DS-Builder.exe` from the extracted folder.
3. Select your ROM. The builder checks that it is the supported version.
   Choose `简体中文` or `English` for the game language; optionally enable Gen 5 sprites.
   Select standard split package or standalone embedded output.
4. Select the root of your SD card (automatically detected if it contains a
   `Nintendo 3DS` folder), or select another folder.
5. Press **Install**. The builder writes these files under the selected destination:

   ```text
   3ds/emerald3ds/Emerald3DS.3dsx
   3ds/emerald3ds/Emerald3DS.smdh
   3ds/emerald3ds/emerald3ds.pak
   ```

6. If you selected a folder instead of the SD card, copy its `3ds` folder to
   the **root** of your SD card, merging it with the existing `3ds` folder.
   With standalone embedded output, the game data is included in the generated
   `Emerald3DS.3dsx` instead of needing a separate `.pak`.
7. OpenDSP fallback is bundled; a locally dumped `SD:/3ds/dspfirm.cdc` is optional
   (see below). Put the
   card back in the console and launch **Emerald 3DS** from
   the Homebrew Launcher.

### Simplified Chinese naming and status labels (v0.6.3)

In a naming screen, select the bottom-screen `拼音` tab, type a Pinyin syllable,
and tap a candidate. Use `<` and `>` to page candidates, `退格` to erase a typed
letter or (when the Pinyin buffer is empty) a whole character, and `ABC`/`abc`/`123 !?`
for single-byte input. Existing save encoding is retained: the player name is
7 bytes, PC box name 8 bytes, Pokémon nickname 10 bytes; Chinese glyphs consume
2 bytes each. Status badges use Chinese in the battle, party and summary views;
HP remains HP.

### Gen 5 large portraits (v0.6.5)

Enable Gen 5 sprites in the matching builder and keep `GEN 5 SPRITES` enabled
in the in-game `ENHANCEMENTS` menu. Native and classic registered large images
use the original visible dimensions and anchor, preserving animated aspect
ratio and detail. A first asynchronous load keeps the picture position empty
rather than flashing original art or showing a different Pokémon. Resources
that are missing, corrupt or not supported retain the original art. Small
icons and size silhouettes are not replaced; turning the option off restores
original sprites. See the [coverage and test boundaries](GEN5_PORTRAIT_COVERAGE.md).

The completed Windows Azahar GPU probes are specialized tests, not independent
acceptance of the complete v0.6.5 game on desktop, Android Azahar or physical hardware.

### Sound

Since `v0.6.2`, `Emerald3DS.3dsx` bundles the open-source **OpenDSP** (`v1.3.1`,
BSD 2-Clause) firmware inside its engine RomFS as an automatic fallback: fresh
emulators (such as Azahar) and consoles without a dumped firmware file play
audio out of the box.

If you prefer to use a console-dumped `dspfirm.cdc` (recommended for maximum
hardware compatibility on a real 3DS), place it at **`SD:/3ds/dspfirm.cdc`**,
directly inside the SD card's `3ds` folder, **not** inside `3ds/emerald3ds/`.
When `SD:/3ds/dspfirm.cdc` (or `hb:ndsp`) is present, the engine always uses it
first without loading the fallback image.

## Update an existing installation

**v0.6.4 → v0.6.5 requires a full update in both bundled languages.** The English data ABI changes from `6270d1cb` to `536d9129` and the Simplified Chinese data ABI from `c7966dc6` to `fa3c7fa8` (pack schema remains 1). The [published manifest](https://github.com/JiangHanAi/emerald-3ds/releases/download/v0.6.5/web-manifest.json) records these values. Use the matching full builder to regenerate the data pack or embedded executable in the same game language. Back up your save first. Do not use a bare engine-only executable as a replacement for an embedded game.

Historical upgrade: v0.6.3 → v0.6.4 changed the English data ABI `584086c6` → `6270d1cb` and Simplified Chinese `f45befa6` → `c7966dc6`; pack schema 1. A full regeneration was required.

Previous release: **v0.6.2 → v0.6.3 requires a full update in both bundled languages.** The English
ABI changes from `dc1e4098` to `584086c6`, and the Chinese ABI changes from
`1236133b` to `f45befa6` (pack schema remains 1). Rebuild with the matching
v0.6.3 builder and the same game language. Do not copy just the new executable
onto the old data pack. The installer backs up the existing save and companion
files; keep a complete backup before upgrading.

For other releases, there are two ways, depending on the release's manifest.
The upstream website can compare upstream releases, not necessarily this fork.

**Quick Update: replace only `Emerald3DS.3dsx`.** When a release keeps the game's
data format, you do not have to generate anything again: your
`emerald3ds.pak` keeps working. Download `Emerald3DS.3dsx` from the release
(or scan its QR code on the website with FBI's *Remote Install → Scan QR
Code*) and replace `SD:/3ds/emerald3ds/Emerald3DS.3dsx`. The website compares
the two releases for you and shows this path only when it is safe; the game
also refuses an incompatible pack when it starts.

**Full update: generate the pack again.** When a release changes the data
(most of them while the game is in beta):

1. For this fork, download and extract the **new release's**
   [Windows ZIP](https://github.com/JiangHanAi/emerald-3ds/releases/latest).
   A web builder can be used only when configured for the matching fork payload;
   the upstream site serves upstream builds.
2. With the Windows builder: run its `Emerald3DS-Builder.exe` with your ROM and
   the same SD card (or another folder to copy to the card). Press **Install**
   again.
3. If you installed to a folder, copy its `3ds` folder to the root of the SD
   card as above. Launch the updated game from the Homebrew Launcher.

A full update needs the matching release's builder: regenerate `emerald3ds.pak`
or the entire embedded executable. A data pack only works with the matching game version. Your
save is stored at `SD:/3ds/emerald3ds/emerald3ds.sav`; installing or updating
does not overwrite it.

## HOME Menu shortcut (optional)

Some upstream releases include `Emerald3DS-Forwarder.cia`. This fork's v0.6.5
release workflow does not provide a new CIA; the existing compatible forwarder may be kept.
If your release includes a forwarder, install it once with
FBI (copy it to the SD card, or use FBI's *Remote Install → Scan QR Code* with
the QR code on the website) and the game gets its own icon on the HOME Menu.
The shortcut needs Luma3DS: it starts the installed
`SD:/3ds/emerald3ds/Emerald3DS.3dsx`, so install the game first as above.
Updates keep working as described above and never need the CIA again.

## Command line and other systems

The Windows ZIP also includes `emerald3ds-builder-cli.exe`:

```text
emerald3ds-builder-cli.exe build   --rom "Pokemon Emerald.gba" --output out
emerald3ds-builder-cli.exe install --rom "Pokemon Emerald.gba" --sd E:\ --language zh
emerald3ds-builder-cli.exe verify  --pak E:\3ds\emerald3ds\emerald3ds.pak
```

### Linux and macOS

For this fork, run its matching source builder below; the v0.6.5 release workflow does not provide a
standalone macOS package. The upstream web builder is a separate option for upstream releases.

#### Run the builder from source (Linux and macOS)

1. Download `Emerald3DS-vX.Y.Z-Windows.zip` from the release and extract it.
   You only need its `payload/` folder; it works on every system.
2. Download the **source code** of the same release (*Source code (zip)* or
   *(tar.gz)* under the release's assets, or
   `git clone --branch v0.6.5 https://github.com/JiangHanAi/emerald-3ds`) and
   extract it. The builder is its `builder/` folder. Use the source of the
   release you install: an older or newer builder does not match the payload.
3. Install Python 3.11 or newer and Pillow, for example in a virtual
   environment inside the source folder:

   ```sh
   cd emerald-3ds-X.Y.Z
   python3 -m venv .venv
   . .venv/bin/activate
   python -m pip install "Pillow>=10"
   ```

4. Still in the source folder, run the builder with `PYTHONPATH=builder`
   (or run it from inside `builder/`). Point `--sd` at the mounted SD card,
   usually `/media/$USER/<name>` or `/run/media/$USER/<name>` on Linux and
   `/Volumes/<name>` on macOS, or at any folder to copy to the card later:

   ```sh
   PYTHONPATH=builder python -m emerald3ds_builder \
       --payload /path/to/Emerald3DS-vX.Y.Z-Windows/payload \
       install --rom /path/to/rom.gba --sd /media/$USER/3DS --language zh
   ```

   Generating the 3D scenery takes several minutes; let it finish.

5. If you installed to a folder, copy its `3ds` folder to the root of the SD
   card. OpenDSP is included; `SD:/3ds/dspfirm.cdc` is optional (see [Sound](#sound)), eject the
   card and launch **Emerald 3DS** from the Homebrew Launcher.

#### Build the standalone package yourself (macOS)

You can also build a native standalone package on your Mac using the
[release build instructions](RELEASING.md). Official releases provide the
Windows standalone builder.

1. Extract the whole `Emerald3DS-vX.Y.Z-macOS.zip` with Archive Utility or
   `unzip` so the runtime's symbolic links are preserved.
2. From Terminal, change to the extracted folder and run
   `./Emerald3DS-Builder`. Keep it beside `payload/` and `_internal/`.
3. Select your ROM and SD card as described above. For the command line,
   run `./emerald3ds-builder-cli --help` from the same folder.

If macOS blocks a copy transferred from another machine, build it locally
or use the source builder above.

See the [builder documentation](../builder/README.md) for other source-builder commands.

## Known issues

- **Luma3DS's Rosalina menu on an Old 3DS.** Opening Rosalina (L + Down +
  Select) while the game runs freezes the whole console for a minute or two
  when the menu closes; it then comes back by itself, so there is no need to
  turn the console off. It comes from the voxel world's builder, which runs on
  the console's system core on an Old 3DS to keep up when you ride the bike.
  If you need Rosalina in the game, add the line `voxel_build_core=0` to
  `sdmc:/3ds/emerald3ds/settings.txt`: the builder then works on the game's
  own core, and riding through the voxel world may stutter a little more. A
  New 3DS is not affected.

Emerald 3DS is an unofficial fan project, not affiliated
with or endorsed by Nintendo, Game Freak, Creatures or The Pokémon Company.
Pokémon and Pokémon Emerald are trademarks of their respective owners. See
`LICENSES/` in the release ZIP.
