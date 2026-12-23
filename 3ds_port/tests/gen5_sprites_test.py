#!/usr/bin/env python3
"""五代动态战斗精灵 (.g5s) Python 转换器与纯 C 解码器交叉单元测试。"""

from __future__ import annotations

import argparse
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from PIL import Image

HERE = Path(__file__).resolve().parent
SCRIPTS = HERE.parent / "scripts"
sys.path.insert(0, str(SCRIPTS))
import gen_gen5_sprites as g5  # noqa: E402


def py_decompress_rle(src: bytes, expected: int) -> bytes:
    out = bytearray()
    i = 0
    while i < len(src):
        ctrl = src[i]
        i += 1
        if ctrl < 0x80:
            count = ctrl + 1
            out.extend(src[i:i + count])
            i += count
        else:
            count = (ctrl - 0x80) + 2
            out.extend([src[i]] * count)
            i += 1
    assert len(out) == expected, (len(out), expected)
    return bytes(out)


def py_decompress_lz4(src: bytes, expected: int) -> bytes:
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        token = src[i]
        i += 1
        lit_len = token >> 4
        if lit_len == 15:
            while True:
                b = src[i]
                i += 1
                lit_len += b
                if b != 255:
                    break
        out.extend(src[i:i + lit_len])
        i += lit_len
        if i == n:
            break
        offset = struct.unpack_from("<H", src, i)[0]
        i += 2
        assert offset > 0
        match_len = (token & 0x0F) + 4
        if (token & 0x0F) == 15:
            while True:
                b = src[i]
                i += 1
                match_len += b
                if b != 255:
                    break
        for _ in range(match_len):
            out.append(out[-offset])
    assert len(out) == expected, (len(out), expected)
    return bytes(out)


def decode_g5s_python(blob: bytes) -> tuple[dict, list[int], list[tuple[bytes, int, int]]]:
    (
        magic, version, width, height, frame_count, bpp, flags,
        palette_colors, species_id, form_id, baseline_y, total_ms,
    ) = struct.unpack_from("<4sHHHHBBHHBBI", blob, 0)
    assert magic == b"G5S1" and version == 1
    assert width == 128 and height == 128 and bpp == 8
    palette = list(struct.unpack_from(f"<{palette_colors}H", blob, 24))
    assert palette[0] == 0
    table_off = 24 + palette_colors * 2
    frames = []
    for i in range(frame_count):
        off, packed, delay, codec, res = struct.unpack_from("<IIHBB", blob, table_off + i * 12)
        assert res == 0
        payload = blob[off:off + packed]
        if codec == g5.CODEC_RAW:
            raw = payload
        elif codec == g5.CODEC_RLE:
            raw = py_decompress_rle(payload, width * height)
        elif codec == g5.CODEC_LZ4:
            raw = py_decompress_lz4(payload, width * height)
        else:
            raise AssertionError(f"unknown codec {codec}")
        frames.append((raw, delay, codec))
    meta = {
        "species_id": species_id,
        "form_id": form_id,
        "flags": flags,
        "baseline_y": baseline_y,
        "total_ms": total_ms,
    }
    return meta, palette, frames


def make_synthetic_gif(path: Path) -> None:
    """生成 64x48 两帧动态 GIF（第 0 帧脚底在 y=40，第 1 帧上跳 6 像素）。"""
    f0 = Image.new("RGBA", (64, 48), (0, 0, 0, 0))
    f1 = Image.new("RGBA", (64, 48), (0, 0, 0, 0))
    for y in range(16, 40):
        for x in range(20, 44):
            f0.putpixel((x, y), (248, 208, 48, 255))
            f1.putpixel((x, y - 6), (248, 32, 32, 255))
    f0.save(
        path,
        save_all=True,
        append_images=[f1],
        duration=[60, 90],
        loop=0,
        disposal=2,
    )


def test_alignment_and_codecs(c_bin: Path | None) -> None:
    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = Path(tmp)
        gif_path = tmp_dir / "025.gif"
        make_synthetic_gif(gif_path)

        frames = g5.load_source_frames(gif_path, default_delay_ms=50)
        assert len(frames) == 2

        generated_files: list[Path] = []
        for codec in ("raw", "rle", "lz4", "auto"):
            blob = g5.build_g5s_bytes(
                frames, species_id=25, form_id=0, side="front", variant="normal",
                baseline_y=120, codec_mode=codec,
            )
            meta, pal, dec_frames = decode_g5s_python(blob)
            assert meta["species_id"] == 25 and meta["baseline_y"] == 120
            assert len(dec_frames) == 2
            assert dec_frames[0][1] == 60 and dec_frames[1][1] == 90
            assert meta["total_ms"] == 150

            # 检查脚底基线对齐：第 0 帧最底一行非透明像素应正好落在 y = 119（即 bottom=120）
            idx0 = dec_frames[0][0]
            non_zero_rows = [y for y in range(128) if any(idx0[y * 128 + x] != 0 for x in range(128))]
            assert non_zero_rows[-1] == 119, non_zero_rows
            # 检查 RGBA5551 调色板转换精度：248>>3 = 31 -> 0xF800 | (208>>3)<<6 | (48>>3)<<1 | 1
            expected_yellow = ((248 >> 3) << 11) | ((208 >> 3) << 6) | ((48 >> 3) << 1) | 1
            assert expected_yellow in pal

            out_file = tmp_dir / f"test_{codec}.g5s"
            out_file.write_bytes(blob)
            generated_files.append(out_file)

        # 验证 >255 色平滑图像触发中位切分量化后仍保留索引 0 透明
        hi_img = Image.new("RGBA", (80, 80), (0, 0, 0, 0))
        for y in range(20, 60):
            for x in range(20, 60):
                hi_img.putpixel((x, y), ((x * 6) & 255, (y * 6) & 255, ((x + y) * 3) & 255, 255))
        hi_blob = g5.build_g5s_bytes(
            [(hi_img, 40)], species_id=351, form_id=1, side="back", variant="shiny",
            codec_mode="lz4",
        )
        hi_meta, hi_pal, hi_dec = decode_g5s_python(hi_blob)
        assert hi_meta["flags"] == (g5.FLAG_BACK | g5.FLAG_SHINY)
        assert len(hi_pal) <= 256 and hi_pal[0] == 0
        assert hi_dec[0][0][0] == 0  # 左上角保持透明
        hi_file = tmp_dir / "351_01_back_shiny.g5s"
        hi_file.write_bytes(hi_blob)
        generated_files.append(hi_file)

        # 验证 Sprite Sheet 切片与批量转换目录命名
        sheet = Image.new("RGBA", (64, 32), (0, 0, 0, 0))
        for x in range(8, 24):
            sheet.putpixel((x, 20), (200, 100, 50, 255))
        for x in range(40, 56):
            sheet.putpixel((x, 18), (50, 200, 100, 255))
        sheet_path = tmp_dir / "sheet.png"
        sheet.save(sheet_path)
        sliced = g5.load_source_frames(sheet_path, default_delay_ms=45, frame_size=(32, 32))
        assert len(sliced) == 2 and sliced[0][1] == 45

        batch_in = tmp_dir / "batch_in"
        batch_out = tmp_dir / "batch_out"
        (batch_in / "back" / "shiny").mkdir(parents=True)
        (batch_in / "front").mkdir(parents=True)
        f_unown = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
        f_unown.putpixel((16, 20), (16, 16, 16, 255))
        f_unown.save(batch_in / "front" / "201-d.png")
        f_unown.save(batch_in / "back" / "shiny" / "386-speed.png")
        rc = g5.main(["--input-dir", str(batch_in), "--out-dir", str(batch_out), "--codec", "auto"])
        assert rc == 0
        assert (batch_out / "0200" / "0201_03_front_normal.g5s").is_file()
        assert (batch_out / "0300" / "0386_03_back_shiny.g5s").is_file()
        generated_files.extend([
            batch_out / "0200" / "0201_03_front_normal.g5s",
            batch_out / "0300" / "0386_03_back_shiny.g5s",
        ])

        if c_bin and c_bin.is_file():
            subprocess.run([str(c_bin), *[str(p) for p in generated_files]], check=True)


def test_pokeapi_filtering_and_gif_synthesis(c_bin: Path | None) -> None:
    """验证 female 排除、--max-species、PokeAPI 形态映射、GIF disposal、<=10ms 兜底与 >256 抽帧。"""
    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = Path(tmp)

        # 1. 验证差分压缩 GIF（disposal=1 与 disposal=2）与异常 <=10ms 延时兜底
        gif_disposal = tmp_dir / "delta.gif"
        d0 = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
        d0.putpixel((8, 20), (200, 40, 40, 255))
        d1 = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
        d1.putpixel((20, 20), (40, 200, 40, 255))
        d0.save(gif_disposal, save_all=True, append_images=[d1], duration=[0, 10], disposal=2, loop=0)
        loaded_d2 = g5.load_source_frames(gif_disposal, default_delay_ms=50)
        assert len(loaded_d2) == 2
        assert loaded_d2[0][1] == 50 and loaded_d2[1][1] == 50  # <=10ms 兜底
        assert loaded_d2[1][0].getpixel((8, 20))[3] == 0        # disposal=2 不留残影
        assert loaded_d2[1][0].getpixel((20, 20))[1] == 200

        gif_overlay = tmp_dir / "overlay.gif"
        d0.save(gif_overlay, save_all=True, append_images=[d1], duration=[5, 60], disposal=1, loop=0)
        loaded_d1 = g5.load_source_frames(gif_overlay, default_delay_ms=50)
        assert loaded_d1[0][1] == 50 and loaded_d1[1][1] == 60
        assert loaded_d1[1][0].getpixel((8, 20))[0] == 200      # disposal=1 保留底帧
        assert loaded_d1[1][0].getpixel((20, 20))[1] == 200

        gif_restore = tmp_dir / "restore.gif"
        d2 = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
        d2.putpixel((24, 20), (40, 40, 200, 255))
        d0.save(gif_restore, save_all=True, append_images=[d1, d2], duration=[40, 50, 60], disposal=3, loop=0)
        loaded_d3 = g5.load_source_frames(gif_restore, default_delay_ms=50)
        assert len(loaded_d3) == 3
        assert loaded_d3[1][0].getpixel((20, 20))[1] == 200
        assert loaded_d3[2][0].getpixel((20, 20))[3] == 0        # disposal=3 恢复前一帧，消除 d1 残影
        assert loaded_d3[2][0].getpixel((24, 20))[2] == 200

        # 2. 验证超过 256 帧的 GIF 均匀抽帧合并，且总时长严格守恒
        many_frames = [(d0 if i % 2 == 0 else d1, 30) for i in range(338)]
        long_blob = g5.build_g5s_bytes(
            many_frames, species_id=273, form_id=0, side="back", variant="normal", codec_mode="auto",
        )
        long_meta, _, long_dec = decode_g5s_python(long_blob)
        assert len(long_dec) == 256
        assert long_meta["total_ms"] == 338 * 30
        assert sum(d for _, d, _ in long_dec) == 338 * 30

        # 3. 验证批量过滤：跳过 female/* 与 >386 图鉴，保留 PokeAPI 特殊形态映射与未知图腾 0..27
        raw_dir = tmp_dir / "raw"
        out_dir = tmp_dir / "out"
        for sub in (
            raw_dir,
            raw_dir / "back",
            raw_dir / "shiny",
            raw_dir / "back" / "shiny",
            raw_dir / "female",
            raw_dir / "back" / "female",
            raw_dir / "shiny" / "female",
            raw_dir / "back" / "shiny" / "female",
        ):
            sub.mkdir(parents=True, exist_ok=True)

        base_img = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
        base_img.putpixel((16, 24), (240, 200, 32, 255))
        alt_img = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
        alt_img.putpixel((16, 24), (32, 200, 240, 255))

        # 正常保留的精灵（201-a 与 201 同时存在时优先保留标准文件 base_img 并去重）
        base_img.save(raw_dir / "252.png")
        base_img.save(raw_dir / "back" / "252.png")
        base_img.save(raw_dir / "201.png")
        alt_img.save(raw_dir / "201-a.png")
        base_img.save(raw_dir / "shiny" / "201-exclamation.png")
        base_img.save(raw_dir / "back" / "shiny" / "201-question.png")
        base_img.save(raw_dir / "10013.png")
        base_img.save(raw_dir / "10014.png")
        base_img.save(raw_dir / "10015.png")
        base_img.save(raw_dir / "back" / "10001.png")
        base_img.save(raw_dir / "back" / "10002.png")
        base_img.save(raw_dir / "back" / "10003.png")

        # 必须被过滤的精灵（雌性差异、超 386、事件形态、未知 PokeAPI 扩展编号）
        alt_img.save(raw_dir / "female" / "252.png")
        alt_img.save(raw_dir / "back" / "female" / "252.png")
        alt_img.save(raw_dir / "shiny" / "female" / "252.png")
        alt_img.save(raw_dir / "back" / "shiny" / "female" / "252.png")
        alt_img.save(raw_dir / "387.png")
        alt_img.save(raw_dir / "649.png")
        alt_img.save(raw_dir / "716-active.png")
        alt_img.save(raw_dir / "1000.png")
        alt_img.save(raw_dir / "1025.png")
        alt_img.save(raw_dir / "172-spiky-eared.png")
        alt_img.save(raw_dir / "10201.png")
        alt_img.save(raw_dir / "10008.png")

        rc = g5.main([
            "--input-dir", str(raw_dir),
            "--out-dir", str(out_dir),
            "--max-species", "386",
            "--codec", "auto",
        ])
        assert rc == 0

        expected = {
            "0200/0252_00_front_normal.g5s",
            "0200/0252_00_back_normal.g5s",
            "0200/0201_00_front_normal.g5s",
            "0200/0201_26_front_shiny.g5s",
            "0200/0201_27_back_shiny.g5s",
            "0300/0351_01_front_normal.g5s",
            "0300/0351_02_front_normal.g5s",
            "0300/0351_03_front_normal.g5s",
            "0300/0386_01_back_normal.g5s",
            "0300/0386_02_back_normal.g5s",
            "0300/0386_03_back_normal.g5s",
        }
        actual = {p.relative_to(out_dir).as_posix() for p in out_dir.rglob("*.g5s")}
        assert actual == expected, (actual, expected)

        # 确认 female/252.png 与别名 201-a.png 没有覆盖掉默认贴图
        _, pal252, _ = decode_g5s_python((out_dir / "0200" / "0252_00_front_normal.g5s").read_bytes())
        assert g5.rgba_to_pica_rgba5551(240, 200, 32) in pal252
        assert g5.rgba_to_pica_rgba5551(32, 200, 240) not in pal252
        _, pal201, _ = decode_g5s_python((out_dir / "0200" / "0201_00_front_normal.g5s").read_bytes())
        assert g5.rgba_to_pica_rgba5551(240, 200, 32) in pal201
        assert g5.rgba_to_pica_rgba5551(32, 200, 240) not in pal201

        # 4. 验证 --max-species 1025 导出 4~9 代：716-active / 1000 / 1025 与百位分桶子目录
        full_out = tmp_dir / "out_full"
        (raw_dir / "back" / "shiny" / "1025_02_back_shiny.png").parent.mkdir(parents=True, exist_ok=True)
        alt_img.save(raw_dir / "back" / "shiny" / "1025_02_back_shiny.png")
        rc_full = g5.main([
            "--input-dir", str(raw_dir),
            "--out-dir", str(full_out),
            "--max-species", "1025",
            "--codec", "auto",
        ])
        assert rc_full == 0
        full_actual = {p.relative_to(full_out).as_posix() for p in full_out.rglob("*.g5s")}
        assert "0600/0649_00_front_normal.g5s" in full_actual
        assert "0700/0716_00_front_normal.g5s" in full_actual
        assert "1000/1000_00_front_normal.g5s" in full_actual
        assert "1000/1025_00_front_normal.g5s" in full_actual
        assert "1000/1025_02_back_shiny.g5s" in full_actual

        if c_bin and c_bin.is_file():
            long_file = full_out / "0200" / "0273_00_back_normal.g5s"
            long_file.parent.mkdir(parents=True, exist_ok=True)
            long_file.write_bytes(long_blob)
            subprocess.run([str(c_bin), *[str(p) for p in sorted(full_out.rglob("*.g5s"))]], check=True)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--c-bin", type=Path, help="已编译的 gen5_sprite_test 可执行文件，用于交叉验证")
    args = ap.parse_args()
    test_alignment_and_codecs(args.c_bin)
    test_pokeapi_filtering_and_gif_synthesis(args.c_bin)
    print("PASS gen5_sprites_test.py")
    return 0


if __name__ == "__main__":
    sys.exit(main())
