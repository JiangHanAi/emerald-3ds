# Emerald 3DS Builder

Turns the player's own Pokémon Emerald (USA, Europe), Pokémon Esmeralda
(Spain), Pokémon Émeraude (France), Pokémon Smeraldo (Italy), Pokémon Smaragd
(Germany) or Pocket Monsters Emerald (Japan) ROM into `emerald3ds.pak` (or a
standalone embedded `Emerald3DS.3dsx` with `--embedded`) and installs the game
on an SD card, in that ROM's language - or, from the English ROM, in Brazilian
Portuguese (`payload/pt/`, `docs/PORTUGUESE.md`) or Simplified Chinese
(`payload/zh/`, `docs/TECHNICAL_ZH.md`) when the release has them.

The fork's [v0.6.5 published release](https://github.com/JiangHanAi/emerald-3ds/releases/tag/v0.6.5) and its [Windows ZIP](https://github.com/JiangHanAi/emerald-3ds/releases/download/v0.6.5/Emerald3DS-v0.6.5-Windows.zip) bundle English and Simplified Chinese variants from the English BPEE ROM. A full rebuild of the local pack or embedded executable is required: English data ABI `6270d1cb` → `536d9129`; Simplified Chinese `c7966dc6` → `fa3c7fa8` (schema 1). The installer preserves and backs up existing saves. Do not mix old game data and new engines. The Chinese follower text is bundled in this Windows payload; the published WebPayload omits that optional desktop text. See the [upgrade guide](../docs/INSTALLATION.md#update-an-existing-installation).

Release users get a standalone Windows executable (no Python needed, with
bilingual `简体中文 / English` UI and optional Gen 5 animated battle and large portrait sprites;
a macOS standalone package can also be built with `tools/build_release.py --platform macOS`).
From source (any OS, Python 3.11+ and Pillow):

```
python -m emerald3ds_builder                          # window
python -m emerald3ds_builder --payload DIR build --rom ROM --output OUT [--language pt|zh] [--gen5-sprites off|all] [--embedded]
python -m emerald3ds_builder --payload DIR install --rom ROM --sd /media/me/3DS [--language pt|zh] [--gen5-sprites off|all] [--embedded]
python -m emerald3ds_builder --payload DIR verify --pak FILE
python -m emerald3ds_builder detect
```

`DIR` is a release's `payload/` folder (executable, `emerald3ds.recipe`,
`voxelgen/`); by default the builder looks next to itself.

Each language is a variant: `payload/` itself (English) or a subfolder
(`es/`, `fr/`, `it/`, `de/`, `ja/`, `pt/`, `zh/`) with its own executable and
recipe. The builder picks the variant made from the player's ROM. The English
ROM makes English, Portuguese and Chinese when present: the window then shows a
*Game language* choice, and the command line takes `--language pt` or
`--language zh` (English without it). `verify` tells them apart by the pack's
data ABI.

| Module | Role |
|---|---|
| `rom.py` | recognises the supported ROM |
| `recipe.py` | recipe format; rebuilds one file from the ROM and checks it |
| `precompiled.py` | runs the recipe's precompiled programs: the voxel data from the ROM's tiles, no generator |
| `vtree.py` | rebuilds the voxel generators' inputs from the ROM |
| `voxel.py` | runs the bundled generators (in child processes, or in-process for the web) for what a release did not precompile |
| `pak.py` | writes and reads the data pack |
| `build.py` | ROM → data pack or standalone embedded `.3dsx` (`romfs.py`) |
| `followers.py` | fetches and converts optional HGSS follower sprites (+ `followers_zh.bin` for `zh`) |
| `gen5.py` | fetches and converts optional Gen 5 animated battle/large portrait sprites (`.g5s`, cached under `g5s_v1` with cache/download progress stats) |
| `romfs.py` | builds/merges RomFS v1 images into standalone `Emerald3DS.3dsx` while preserving `engine/*` |
| `install.py` | SD card detection and installation |
| `cli.py`, `gui.py` | the two desktop front ends (`gui.py` persists last paths/options to `gui_prefs.json`, localizes progress messages, and includes an *Open folder* button) |
| `web.py` | entry point of the web builder (Pyodide in the browser) |
| `webmanifest.py` | `web-manifest.json`, the contract between a release and the website |

The builder reads the ROM into memory without copying, uploading, or modifying it.

If the installer reports an interrupted SD update, reconnect the card and run
the installer again. It checks the saved transaction and puts any remaining
staged game files in place before starting the new install.

Saves: before an install replaces any game file, an existing
`emerald3ds.sav` and whichever of its optional companions exist are copied:
`emerald3ds.clock`, `emerald3ds.clock.tmp`, `emerald3ds.clock.bak`,
`emerald3ds.nuzlocke`, `emerald3ds.nuzlocke.tmp`, and `emerald3ds.nuzlocke.bak`.
Temporary and backup companions are included because the game can recover
progress from them. They are copied into a new
`3ds/emerald3ds/backup/<YYYYMMDD-HHMMSS>[-N]/`
folder (counted in the free-space check). The copy is staged in a `.partial`
folder and renamed only once complete. If it fails, nothing is replaced and
cleanup is attempted; any leftovers remain marked `.partial` and must not be
used as a complete backup. The save itself is never
modified, and older backups are never deleted (remove them yourself when no
longer needed). With no save, no backup is made. If `3ds/dspfirm.cdc` is
missing on the card, both front ends still emit the legacy advisory warning
before succeeding (from `v0.6.2` onward, `Emerald3DS.3dsx` automatically falls
back to bundled open-source OpenDSP audio when `dspfirm.cdc` is absent).

## Web builder

The upstream website or a web builder configured for the fork's matching payload runs this same package in the browser (Pyodide, in a Web Worker)
from the release's `Emerald3DS-WebPayload.zip`, through
`web.run_web_build(rom, payload, out_pak, progress, manifest, language)`
(API 2: `language` picks the variant when the ROM makes more than one, as
`"pt"` for the English ROM; a release whose manifest shares a ROM between
languages says `entrypoint.apiVersion` 2). A release
precompiles the voxel data (`tools/voxel_precompile.py`, see
[docs/VOXEL_PRECOMPILE.md](../docs/VOXEL_PRECOMPILE.md)): the recipe carries a
program per file, run in seconds on both builders, and the generators run
only for a file without one. The only difference with the desktop build is
that those generators run in-process
(`voxel.run_step_inprocess`): each script gets fresh sibling modules, argv,
working directory and import path, exactly as a new process would. Outputs are
checked against the same CRCs and ABI. `tools/build_web_payload.py --synthetic
DIR` writes a synthetic payload and "ROM" to exercise it without game data.

Tests: `python -m unittest discover -s builder/tests` (synthetic data only).
