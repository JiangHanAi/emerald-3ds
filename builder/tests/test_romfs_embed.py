"""Tests for 3DSX RomFS reading, writing, and single-file embedding."""

import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "builder"))

from emerald3ds_builder import romfs  # noqa: E402


class RomfsEmbedTests(unittest.TestCase):
    def test_round_trip_and_embed_in_synthetic_3dsx(self):
        base_files = {
            "boot.txt": b"Emerald3DS RomFS v1\n",
            "engine/abi.bin": b"\x12\x34\x56\x78",
            "assets/asset_map.txt": b"row1\nrow2\n",
        }
        base_romfs = romfs.build_romfs_image(base_files)
        self.assertEqual(romfs.read_romfs_entries(base_romfs), base_files)

        with tempfile.TemporaryDirectory() as td:
            src_3dsx = Path(td) / "Emerald3DS.3dsx"
            dst_3dsx = Path(td) / "out" / "Emerald3DS.3dsx"
            prefix_len = 0x100
            hdr = bytearray(prefix_len)
            struct.pack_into("<4sHHIIIIIIIII", hdr, 0, b"3DSX", 44, 0, 0, 0, 0, 0, 0, 0, 0, 0, prefix_len)
            src_3dsx.write_bytes(bytes(hdr) + base_romfs)

            extra = {
                "maps/layouts.bin": b"\xAA\xBB\xCC\xDD" * 5,
                "gen5_sprites/0000/0025_00_front_normal.g5s": b"G5S1dummy",
            }
            count = romfs.embed_files_in_3dsx(src_3dsx, extra, dst_3dsx)
            self.assertEqual(count, len(base_files) + len(extra) + 1)

            out_raw = dst_3dsx.read_bytes()
            self.assertEqual(out_raw[:prefix_len], bytes(hdr))
            extracted = romfs.read_romfs_entries(out_raw[prefix_len:])
            self.assertEqual(extracted["engine/abi.bin"], b"\x12\x34\x56\x78")
            self.assertEqual(extracted["maps/layouts.bin"], extra["maps/layouts.bin"])
            self.assertEqual(extracted["gen5_sprites/0000/0025_00_front_normal.g5s"],
                             extra["gen5_sprites/0000/0025_00_front_normal.g5s"])
            self.assertEqual(extracted["data.embedded"], b"Emerald3DS Embedded\n")


if __name__ == "__main__":
    unittest.main()
