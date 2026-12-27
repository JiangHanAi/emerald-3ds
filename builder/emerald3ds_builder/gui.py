"""Emerald 3DS 构建器图形界面：支持中/英双语切换、游戏语言、五代动态贴图与单文件/拆分输出。"""

from __future__ import annotations

import json
import os
import queue
import re
import subprocess
import sys
import tempfile
import threading
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

from . import __version__, followers, gen5
from .build import LANGUAGE_NAMES, Payload, build_pack, default_payload
from .errors import BuilderError
from .install import APP_DIR, find_sd_cards, install
from .rom import load_rom

PREF_KEYS = ("ui_lang", "rom", "sd", "language", "gen5_mode", "output_mode")

_PROGRESS_ZH_MAP = {
    "Checking the ROM": "正在校验 GBA ROM...",
    "Extracting game data": "正在从 ROM 提取游戏数据...",
    "Generating 3D voxel worlds": "正在生成 3D 体素世界地形...",
    "Fetching the follower sprites": "正在获取宝可梦跟随贴图...",
    "Fetching the Gen 5 sprites": "正在准备五代动态贴图（支持断点续传）...",
    "Embedding game data into Emerald3DS.3dsx": "正在将游戏数据内嵌至 Emerald3DS.3dsx...",
    "Writing the data pack": "正在写入数据包...",
}


def prefs_path() -> Path:
    return followers.default_cache().parent / "gui_prefs.json"


def load_gui_prefs(path: Path | None = None) -> dict[str, str]:
    p = path or prefs_path()
    try:
        raw = json.loads(p.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}
    if not isinstance(raw, dict):
        return {}
    return {k: str(raw[k]) for k in PREF_KEYS if k in raw and isinstance(raw[k], str)}


def save_gui_prefs(data: dict[str, str], path: Path | None = None) -> None:
    p = path or prefs_path()
    clean = {k: str(data[k]) for k in PREF_KEYS if k in data and data[k] is not None}
    try:
        p.parent.mkdir(parents=True, exist_ok=True)
        tmp = p.with_name("%s.%d.tmp" % (p.name, os.getpid()))
        tmp.write_text(json.dumps(clean, ensure_ascii=False, indent=2), encoding="utf-8")
        tmp.replace(p)
    except OSError:
        pass


def format_progress_message(message: str, lang: str) -> str:
    if lang != "zh":
        return message
    m = re.match(r"^Gen 5 sprites (\d+)/(\d+) \(cached (\d+), downloaded (\d+)\)$", message)
    if m:
        done, total, cached, downloaded = m.groups()
        return "正在准备五代动态贴图 %s/%s（命中缓存 %s / 新下载 %s，支持断点续传）" % (
            done, total, cached, downloaded
        )
    return _PROGRESS_ZH_MAP.get(message, message)


def open_folder(path: Path) -> bool:
    target = path if path.is_dir() else path.parent
    if not target.is_dir():
        return False
    try:
        if hasattr(os, "startfile"):
            os.startfile(str(target))
        elif sys.platform == "darwin":
            subprocess.Popen(["open", str(target)])
        else:
            subprocess.Popen(["xdg-open", str(target)])
        return True
    except OSError:
        return False

UI_LANGS = [("zh", "简体中文"), ("en", "English")]

UI_TEXTS = {
    "zh": {
        "title": "Emerald 3DS 构建器",
        "ui_lang": "界面语言",
        "rom_label": "绿宝石原版 GBA ROM（需美版正版卡带提取）",
        "browse": "浏览...",
        "rom_ok": "校验通过  {title} - SHA-1 一致",
        "rom_err": "错误  {msg}",
        "game_lang": "游戏语言",
        "gen5_label": "五代动态战斗贴图",
        "gen5_modes": [("off", "关闭（经典 2D 贴图）"), ("all", "开启（含异色）")],
        "output_label": "打包输出形式",
        "output_modes": [
            ("split", "标准拆分包（3dsx + emerald3ds.pak）"),
            ("embedded", "单文件直玩版（内嵌数据 Emerald3DS.3dsx）"),
        ],
        "sd_label": "安装目录（3DS SD 卡根目录或输出文件夹）",
        "sd_detected": "已检测到 Nintendo 3DS SD 卡",
        "sd_folder": "该目录不是 3DS SD 卡根目录，文件将写入此目录供手动拷贝。",
        "sd_missing": "错误  找不到该文件夹",
        "install_btn": "开始安装",
        "open_dir_btn": "打开输出目录",
        "ok_btn": "确定",
        "footer": "ROM 全程仅在本机处理，不会被上传或原样复制；仅写入生成的游戏数据。",
        "pick_rom_title": "选择绿宝石原版 GBA ROM",
        "pick_rom_types": [("GBA ROM", "*.gba *.zip"), ("所有文件", "*.*")],
        "pick_sd_title": "选择 3DS SD 卡根目录或输出文件夹",
        "need_both": "请先选择 GBA ROM 与目标安装目录。",
        "mode_split": "标准拆分包（Emerald3DS.3dsx + emerald3ds.pak）",
        "mode_embedded": "单文件直玩版（内嵌游戏数据，仅限个人本地游玩）",
        "confirm": "即将按【{mode}】生成并安装到：\n\n{dest}\n\n是否继续？",
        "copy_step": "正在写入目标目录",
        "unexpected": "发生意外错误：{err}",
        "done_embedded": "安装完成！单文件直玩版已生成到：\n{dest}\n\n可直接用模拟器或 Homebrew Launcher 打开 Emerald3DS.3dsx 游玩（无需 .pak，请勿公开分享该文件）。",
        "done_split": "安装完成！Emerald 3DS 已写入：\n{dest}\n\n请在 3DS Homebrew Launcher 或模拟器中启动。",
        "warn_prefix": "\n\n警告：\n",
    },
    "en": {
        "title": "Emerald 3DS Builder",
        "ui_lang": "UI language",
        "rom_label": "Pokemon Emerald ROM (your own cartridge dump)",
        "browse": "Browse...",
        "rom_ok": "OK  {title} - SHA-1 verified",
        "rom_err": "X  {msg}",
        "game_lang": "Game language",
        "gen5_label": "Gen 5 battle sprites",
        "gen5_modes": [("off", "Off (classic 2D sprites)"), ("all", "On (Normal + Shiny)")],
        "output_label": "Output format",
        "output_modes": [
            ("split", "Split package (3dsx + emerald3ds.pak)"),
            ("embedded", "Standalone Emerald3DS.3dsx (embedded data)"),
        ],
        "sd_label": "Install to (the root of your 3DS SD card)",
        "sd_detected": "OK  Nintendo 3DS SD card detected",
        "sd_folder": "This folder is not a 3DS SD card; the files will be written into it for you to copy.",
        "sd_missing": "X  Folder not found",
        "install_btn": "Install",
        "open_dir_btn": "Open folder",
        "ok_btn": "OK",
        "footer": "The ROM never leaves this computer and is not copied; only the generated data is written.",
        "pick_rom_title": "Pokemon Emerald ROM",
        "pick_rom_types": [("GBA ROM", "*.gba *.zip"), ("All files", "*.*")],
        "pick_sd_title": "SD card or output folder",
        "need_both": "Choose the ROM and the destination first.",
        "mode_split": "Split package (Emerald3DS.3dsx + emerald3ds.pak)",
        "mode_embedded": "Standalone Emerald3DS.3dsx (embedded data, personal use only)",
        "confirm": "Emerald 3DS ({mode}) will be installed to:\n\n{dest}\n\nContinue?",
        "copy_step": "Copying to the SD card",
        "unexpected": "Unexpected error: {err}",
        "done_embedded": "Done. Standalone Emerald3DS.3dsx is installed in\n{dest}\n\nOpen it directly in an emulator or Homebrew Launcher (personal use only).",
        "done_split": "Done. Emerald 3DS is installed in\n{dest}\n\nStart it from the Homebrew Launcher.",
        "warn_prefix": "\n\nWarning:\n",
    },
}


class App:
    def __init__(self, root: tk.Tk, payload: Payload):
        self.root = root
        self.payload = payload
        self.events: queue.Queue = queue.Queue()
        self.warnings: list[str] = []   # 仅主线程读写，用于汇总非致命警告
        self.busy = False
        self.ui_lang = "zh"
        self.last_dest: Path | None = None
        prefs = load_gui_prefs()
        saved_lang = prefs.get("ui_lang", "zh")
        if saved_lang not in ("zh", "en"):
            saved_lang = "zh"
        self.ui_lang = saved_lang

        root.resizable(False, False)
        frame = ttk.Frame(root, padding=16)
        frame.grid(sticky="nsew")

        # 顶部：界面语言切换
        top_bar = ttk.Frame(frame)
        top_bar.grid(row=0, column=0, columnspan=2, sticky="we", pady=(0, 10))
        self.ui_lang_label = ttk.Label(top_bar, text="")
        self.ui_lang_label.pack(side="left")
        self.ui_lang_var = tk.StringVar()
        self.ui_lang_box = ttk.Combobox(top_bar, textvariable=self.ui_lang_var, state="readonly", width=12,
                                        values=[label for _, label in UI_LANGS])
        self.ui_lang_box.current(0 if self.ui_lang == "zh" else 1)
        self.ui_lang_box.pack(side="right")
        self.ui_lang_box.bind("<<ComboboxSelected>>", lambda _e: self.on_ui_lang_change())

        self.rom_label = ttk.Label(frame, text="")
        self.rom_label.grid(row=1, column=0, columnspan=2, sticky="w")
        self.rom = tk.StringVar()
        ttk.Entry(frame, textvariable=self.rom, width=56).grid(row=2, column=0, sticky="we")
        self.rom_browse = ttk.Button(frame, text="", command=self.pick_rom)
        self.rom_browse.grid(row=2, column=1, padx=(8, 0))
        self.rom_status = ttk.Label(frame, text="")
        self.rom_status.grid(row=3, column=0, columnspan=2, sticky="w", pady=(2, 10))

        # 仅当所选 ROM 对应多个语言版本时显示“游戏语言”选择框。
        self.language_label = ttk.Label(frame, text="")
        self.language_label.grid(row=4, column=0, sticky="w", pady=(0, 10))
        self.language = tk.StringVar()
        self.language_box = ttk.Combobox(frame, textvariable=self.language, state="readonly", width=40)
        self.language_box.grid(row=4, column=0, sticky="e", pady=(0, 10))
        self.language_codes: list[str] = []
        self.show_languages([])

        self.gen5_label = ttk.Label(frame, text="")
        self.gen5_label.grid(row=5, column=0, sticky="w", pady=(0, 10))
        self.gen5_modes = list(UI_TEXTS["zh"]["gen5_modes"])
        self.gen5_var = tk.StringVar()
        self.gen5_box = ttk.Combobox(frame, textvariable=self.gen5_var, state="readonly", width=40)
        self.gen5_box.grid(row=5, column=0, sticky="e", pady=(0, 10))

        self.output_label = ttk.Label(frame, text="")
        self.output_label.grid(row=6, column=0, sticky="w", pady=(0, 10))
        self.output_modes = list(UI_TEXTS["zh"]["output_modes"])
        self.output_var = tk.StringVar()
        self.output_box = ttk.Combobox(frame, textvariable=self.output_var, state="readonly", width=40)
        self.output_box.grid(row=6, column=0, sticky="e", pady=(0, 10))

        self.sd_label = ttk.Label(frame, text="")
        self.sd_label.grid(row=7, column=0, columnspan=2, sticky="w")
        self.sd = tk.StringVar()
        self.sd_box = ttk.Combobox(frame, textvariable=self.sd, width=53)
        self.sd_box.grid(row=8, column=0, sticky="we")
        self.sd_browse = ttk.Button(frame, text="", command=self.pick_sd)
        self.sd_browse.grid(row=8, column=1, padx=(8, 0))
        self.sd_status = ttk.Label(frame, text="")
        self.sd_status.grid(row=9, column=0, columnspan=2, sticky="w", pady=(2, 10))

        self.bar = ttk.Progressbar(frame, length=420, maximum=1000)
        self.bar.grid(row=10, column=0, columnspan=2, sticky="we")
        self.step = ttk.Label(frame, text="")
        self.step.grid(row=11, column=0, columnspan=2, sticky="w", pady=(2, 10))

        btn_bar = ttk.Frame(frame)
        btn_bar.grid(row=12, column=0, columnspan=2)
        self.button = ttk.Button(btn_bar, text="", command=self.start)
        self.button.pack(side="left")
        self.open_btn = ttk.Button(btn_bar, text="", command=self.on_open_output, state="disabled")
        self.open_btn.pack(side="left", padx=(10, 0))
        self.footer_label = ttk.Label(frame, text="", foreground="#555", wraplength=460)
        self.footer_label.grid(row=13, column=0, columnspan=2, pady=(12, 0))

        self.apply_ui_lang(self.ui_lang, initial=True)
        self.rom.trace_add("write", lambda *a: self.check_rom())
        self.sd.trace_add("write", lambda *a: self.check_sd())
        self.refresh_cards()
        self.restore_prefs(prefs)
        root.after(100, self.poll)

    def t(self, key: str) -> str:
        return UI_TEXTS[self.ui_lang][key]

    def on_ui_lang_change(self):
        idx = self.ui_lang_box.current()
        if 0 <= idx < len(UI_LANGS):
            self.apply_ui_lang(UI_LANGS[idx][0])
            self.persist_prefs()

    def apply_ui_lang(self, lang: str, initial: bool = False):
        self.ui_lang = lang
        txt = UI_TEXTS[lang]
        self.root.title("%s %s" % (txt["title"], __version__))
        self.ui_lang_label.config(text=txt["ui_lang"])
        self.rom_label.config(text=txt["rom_label"])
        self.rom_browse.config(text=txt["browse"])
        self.language_label.config(text=txt["game_lang"])
        self.gen5_label.config(text=txt["gen5_label"])
        self.output_label.config(text=txt["output_label"])
        self.sd_label.config(text=txt["sd_label"])
        self.sd_browse.config(text=txt["browse"])
        self.button.config(text=txt["install_btn"])
        self.open_btn.config(text=txt["open_dir_btn"])
        self.footer_label.config(text=txt["footer"])

        g5_idx = 0 if initial or self.gen5_box.current() < 0 else self.gen5_box.current()
        self.gen5_modes = list(txt["gen5_modes"])
        self.gen5_box["values"] = [label for _, label in self.gen5_modes]
        self.gen5_box.current(min(g5_idx, len(self.gen5_modes) - 1))

        out_idx = 0 if initial or self.output_box.current() < 0 else self.output_box.current()
        self.output_modes = list(txt["output_modes"])
        self.output_box["values"] = [label for _, label in self.output_modes]
        self.output_box.current(min(out_idx, len(self.output_modes) - 1))

        if not initial:
            self.check_rom()
            self.check_sd()

    # -- 输入选择 -------------------------------------------------------------
    def pick_rom(self):
        path = filedialog.askopenfilename(title=self.t("pick_rom_title"),
                                          filetypes=UI_TEXTS[self.ui_lang]["pick_rom_types"])
        if path:
            self.rom.set(path)

    def pick_sd(self):
        path = filedialog.askdirectory(title=self.t("pick_sd_title"))
        if path:
            self.sd.set(path)

    def refresh_cards(self):
        cards = [str(c) for c in find_sd_cards()]
        self.sd_box["values"] = cards
        if cards and not self.sd.get():
            self.sd.set(cards[0])

    def check_rom(self):
        path = self.rom.get().strip()
        if not path:
            self.rom_status.config(text="", foreground="")
            return
        try:
            rom = load_rom(Path(path))
        except BuilderError as exc:
            self.rom_status.config(text=self.t("rom_err").format(msg=exc.message), foreground="#b00020")
            self.show_languages([])
            return
        self.rom_status.config(text=self.t("rom_ok").format(title=rom.title), foreground="#1b7a1b")
        self.show_languages(self.payload.languages(rom.sha1))

    def show_languages(self, codes: list[str]):
        """仅当当前 ROM 对应多于一种语言时显示游戏语言下拉框。"""
        prev_code = self.chosen_language()
        self.language_codes = codes
        if len(codes) < 2:
            self.language.set("")
            self.language_label.grid_remove()
            self.language_box.grid_remove()
            return
        self.language_box["values"] = [LANGUAGE_NAMES.get(code, code) for code in codes]
        idx = codes.index(prev_code) if prev_code in codes else 0
        self.language_box.current(idx)
        self.language_label.grid()
        self.language_box.grid()

    def chosen_language(self) -> str | None:
        index = self.language_box.current() if len(self.language_codes) > 1 else -1
        return self.language_codes[index] if index >= 0 else None

    def restore_prefs(self, prefs: dict[str, str]):
        gen5_val = prefs.get("gen5_mode")
        if gen5_val:
            for i, (code, _) in enumerate(self.gen5_modes):
                if code == gen5_val:
                    self.gen5_box.current(i)
                    break
        out_val = prefs.get("output_mode")
        if out_val:
            for i, (code, _) in enumerate(self.output_modes):
                if code == out_val:
                    self.output_box.current(i)
                    break
        saved_sd = prefs.get("sd", "").strip()
        if saved_sd and not self.sd.get().strip() and Path(saved_sd).is_dir():
            self.sd.set(saved_sd)
        saved_rom = prefs.get("rom", "").strip()
        if saved_rom and Path(saved_rom).is_file():
            self.rom.set(saved_rom)
            saved_game_lang = prefs.get("language", "")
            if saved_game_lang and saved_game_lang in self.language_codes:
                self.language_box.current(self.language_codes.index(saved_game_lang))

    def persist_prefs(self):
        data = {
            "ui_lang": self.ui_lang,
            "rom": self.rom.get().strip(),
            "sd": self.sd.get().strip(),
            "language": self.chosen_language() or "",
            "gen5_mode": self.chosen_gen5_mode(),
            "output_mode": self.chosen_output_mode(),
        }
        save_gui_prefs(data)

    def on_open_output(self):
        target = self.last_dest
        if target is None or not target.exists():
            sd_str = self.sd.get().strip()
            if sd_str:
                cand = Path(sd_str) / APP_DIR
                target = cand if cand.is_dir() else Path(sd_str)
        if target is not None:
            open_folder(target)

    def check_sd(self):
        path = Path(self.sd.get().strip()) if self.sd.get().strip() else None
        if path is None:
            self.sd_status.config(text="")
            if not self.busy:
                self.open_btn.state(["disabled"])
        elif (path / "Nintendo 3DS").is_dir():
            self.sd_status.config(text=self.t("sd_detected"), foreground="#1b7a1b")
            if not self.busy:
                self.open_btn.state(["!disabled"])
        elif path.is_dir():
            self.sd_status.config(text=self.t("sd_folder"), foreground="#8a6d00")
            if not self.busy:
                self.open_btn.state(["!disabled"])
        else:
            self.sd_status.config(text=self.t("sd_missing"), foreground="#b00020")
            if not self.busy:
                self.open_btn.state(["disabled"])

    # -- 后台构建与安装 -------------------------------------------------------
    def start(self):
        if self.busy:
            return
        rom, sd = self.rom.get().strip(), self.sd.get().strip()
        if not rom or not sd:
            messagebox.showwarning(self.t("title"), self.t("need_both"))
            return
        dest = Path(sd) / APP_DIR
        output_mode = self.chosen_output_mode()
        mode_note = self.t("mode_embedded" if output_mode == "embedded" else "mode_split")
        if not messagebox.askokcancel(self.t("title"), self.t("confirm").format(mode=mode_note, dest=dest)):
            return
        self.persist_prefs()
        self.busy = True
        self.warnings = []
        self.button.state(["disabled"])
        self.open_btn.state(["disabled"])
        threading.Thread(
            target=self.work,
            args=(Path(rom), Path(sd), self.chosen_language(), self.chosen_gen5_mode(),
                  output_mode, self.ui_lang),
            daemon=True,
        ).start()

    def chosen_gen5_mode(self) -> str:
        index = self.gen5_box.current()
        return self.gen5_modes[index][0] if index >= 0 else "off"

    def chosen_output_mode(self) -> str:
        index = self.output_box.current()
        return self.output_modes[index][0] if index >= 0 else "split"

    def work(self, rom: Path, sd: Path, language: str | None, gen5_mode: str = "off",
             output_mode: str = "split", ui_lang: str | None = None):
        lang = ui_lang or getattr(self, "ui_lang", "zh")

        def progress(fraction, message):
            self.events.put(("progress", fraction, message))

        try:
            self.payload.check()
            extra_kw = {}
            if gen5_mode != "off":
                extra_kw["gen5_fetcher"] = True
                extra_kw["gen5_variants"] = gen5.VARIANTS if gen5_mode == "all" else ("normal",)
            embedded = output_mode == "embedded"
            with tempfile.TemporaryDirectory(prefix="emerald3ds-") as tmp:
                tmp_dir = Path(tmp)
                pak_path = tmp_dir / "emerald3ds.pak"
                emb_path = tmp_dir / "Emerald3DS.3dsx"
                if embedded:
                    extra_kw["embedded_3dsx"] = emb_path
                info = build_pack(rom, self.payload, None if embedded else pak_path,
                                  lambda f, m: progress(f * 0.9, m),
                                  need_executables=True, language=language, **extra_kw)
                files = {exe.name: exe for exe in info["payload"].executables()}
                if embedded:
                    files["Emerald3DS.3dsx"] = emb_path
                else:
                    files["emerald3ds.pak"] = pak_path
                dest = install(sd, files, lambda f: progress(0.9 + 0.1 * f, UI_TEXTS[lang]["copy_step"]),
                               warn=lambda message: self.events.put(("warning", message)))
            self.events.put(("done", str(dest), output_mode))
        except BuilderError as exc:
            self.events.put(("error", str(exc)))
        except Exception as exc:  # 向用户展示可读提示，不弹出堆栈
            self.events.put(("error", UI_TEXTS[lang]["unexpected"].format(err=exc)))

    def poll(self):
        try:
            while True:
                event = self.events.get_nowait()
                if event[0] == "progress":
                    self.bar["value"] = int(event[1] * 1000)
                    self.step.config(text=format_progress_message(event[2], getattr(self, "ui_lang", "zh")))
                elif event[0] == "warning":
                    self.warnings.append(event[1])
                elif event[0] == "done":
                    self.finish()
                    txt = UI_TEXTS[getattr(self, "ui_lang", "zh")]
                    dest_path = Path(event[1])
                    if hasattr(self, "open_btn"):
                        self.last_dest = dest_path
                        self.open_btn.state(["!disabled"])
                    if hasattr(self, "persist_prefs"):
                        self.persist_prefs()
                    mode = event[2] if len(event) > 2 else "split"
                    key = "done_embedded" if mode == "embedded" else "done_split"
                    text = txt[key].format(dest=event[1])
                    if self.warnings:
                        messagebox.showwarning(txt["title"], text + txt["warn_prefix"] + "\n\n".join(self.warnings))
                    else:
                        messagebox.showinfo(txt["title"], text)
                    self.warnings = []
                elif event[0] == "error":
                    self.finish()
                    messagebox.showerror(UI_TEXTS[getattr(self, "ui_lang", "zh")]["title"], event[1])
        except queue.Empty:
            pass
        self.root.after(100, self.poll)

    def finish(self):
        self.busy = False
        self.button.state(["!disabled"])
        self.check_sd()
        self.step.config(text="")
        self.bar["value"] = 0


def main(payload: Path | None = None) -> int:
    root = tk.Tk()
    App(root, Payload(payload or default_payload()))
    root.mainloop()
    return 0
