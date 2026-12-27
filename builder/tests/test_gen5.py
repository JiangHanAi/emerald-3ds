"""Tests for Gen 5 animated battle sprites fetching, caching, and .g5s conversion."""

from __future__ import annotations

import hashlib
import io
import struct
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve()
sys.path.insert(0, str(HERE.parents[1]))

from emerald3ds_builder import followers, gen5  # noqa: E402


def _make_synthetic_gif(color1=(255, 40, 40, 255), color2=(40, 200, 255, 255)) -> bytes:
    f1 = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    f2 = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
    for y in range(8, 28):
        for x in range(8, 24):
            f1.putpixel((x, y), color1)
            f2.putpixel((x, y), color2)
    buf = io.BytesIO()
    f1.save(buf, format="GIF", save_all=True, append_images=[f2], duration=[60, 80], loop=0, disposal=2)
    return buf.getvalue()


class Gen5BuilderTests(unittest.TestCase):
    def test_sources_manifest_pinned_and_unique(self):
        sources = gen5.load_sources()
        self.assertIn("pokeapi-sprites", sources["sources"])
        files = sources["files"]
        self.assertGreaterEqual(len(files), 1000)
        rels = [f["rel"] for f in files]
        self.assertEqual(len(rels), len(set(rels)))
        for f in files[:20]:
            self.assertTrue(f["rel"].startswith("gen5_sprites/"))
            self.assertEqual(len(f["sha256"]), 64)
            self.assertGreater(f["size"], 0)

    def test_convert_gif_bytes_valid_g5s_header(self):
        gif = _make_synthetic_gif()
        blob = gen5.convert_gif_bytes(gif, species_id=25, form_id=0, side="front", variant="normal")
        self.assertGreaterEqual(len(blob), 24)
        magic, ver, w, h, frames, bpp, flags, pals, species, form, base_y, dur = struct.unpack_from(
            "<4sHHHHBBHHBBI", blob, 0
        )
        self.assertEqual(magic, b"G5S1")
        self.assertEqual((ver, w, h, bpp), (1, 128, 128, 8))
        self.assertEqual(frames, 2)
        self.assertEqual(flags, 0)
        self.assertEqual((species, form, base_y), (25, 0, 120))
        self.assertGreaterEqual(pals, 2)
        self.assertEqual(dur, 140)
        # Index 0 must be transparent 0x0000
        self.assertEqual(struct.unpack_from("<H", blob, 24)[0], 0)

    def test_build_section_dual_cdn_fallback_and_g5s_cache(self):
        gif_normal = _make_synthetic_gif((255, 0, 0, 255), (0, 255, 0, 255))
        gif_shiny = _make_synthetic_gif((0, 0, 255, 255), (255, 255, 0, 255))
        sources = {
            "sources": {
                "pokeapi-sprites": {"repo": "PokeAPI/sprites", "commit": "0" * 40},
            },
            "files": [
                {
                    "source": "pokeapi-sprites",
                    "path": "sprites/25.gif",
                    "size": len(gif_normal),
                    "sha256": hashlib.sha256(gif_normal).hexdigest(),
                    "species": 25, "form": 0, "side": "front", "variant": "normal",
                    "rel": "gen5_sprites/0000/0025_00_front_normal.g5s",
                },
                {
                    "source": "pokeapi-sprites",
                    "path": "sprites/shiny/25.gif",
                    "size": len(gif_shiny),
                    "sha256": hashlib.sha256(gif_shiny).hexdigest(),
                    "species": 25, "form": 0, "side": "front", "variant": "shiny",
                    "rel": "gen5_sprites/0000/0025_00_front_shiny.g5s",
                },
            ],
        }
        calls = []

        def fake_fetch(url: str) -> bytes:
            calls.append(url)
            if "raw.githubusercontent.com" in url:
                raise OSError("primary host down")
            return gif_shiny if "shiny" in url else gif_normal

        with tempfile.TemporaryDirectory() as td:
            cache = Path(td) / "cache"
            fetcher = gen5.Gen5Fetcher(sources, local=[], cache=cache, fetch=fake_fetch, workers=2)
            stats_seen = []
            files, info = gen5.build_section(fetcher, stats_progress=stats_seen.append)
            self.assertEqual(info["sprites"], 2)
            self.assertEqual(info["cached"], 0)
            self.assertEqual(info["downloaded"], 2)
            self.assertEqual(info["missing"], [])
            self.assertEqual(stats_seen[-1], {"done": 2, "total": 2, "cached": 0, "downloaded": 2, "converted": 2})
            self.assertIn("gen5_sprites/0000/0025_00_front_normal.g5s", files)
            self.assertIn("gen5_sprites/sources.txt", files)
            self.assertTrue(any("cdn.jsdelivr.net" in u for u in calls))

            # Second run hits converted .g5s cache with network disabled
            offline = gen5.Gen5Fetcher(sources, local=[], cache=cache, network=False, workers=1)
            stats_cached = []
            files2, info2 = gen5.build_section(offline, stats_progress=stats_cached.append)
            self.assertEqual(info2["sprites"], 2)
            self.assertEqual(info2["cached"], 2)
            self.assertEqual(info2["downloaded"], 0)
            self.assertEqual(stats_cached[-1], {"done": 2, "total": 2, "cached": 2, "downloaded": 0, "converted": 0})
            self.assertEqual(files2["gen5_sprites/0000/0025_00_front_normal.g5s"],
                             files["gen5_sprites/0000/0025_00_front_normal.g5s"])

            # Normal-only filter skips shiny
            files3, info3 = gen5.build_section(offline, variants=("normal",))
            self.assertEqual(info3["sprites"], 1)
            self.assertNotIn("gen5_sprites/0000/0025_00_front_shiny.g5s", files3)

            # Real ProcessPoolExecutor path matches single-process output and populates cache
            proc_cache = Path(td) / "proc_cache"
            proc_fetcher = gen5.Gen5Fetcher(sources, local=[], cache=proc_cache, fetch=fake_fetch, workers=2)
            files_mp, info_mp = gen5.build_section(proc_fetcher, convert_workers=2)
            self.assertEqual(info_mp["sprites"], 2)
            self.assertEqual(info_mp["cached"], 0)
            self.assertEqual(info_mp["missing"], [])
            self.assertEqual(files_mp["gen5_sprites/0000/0025_00_front_normal.g5s"],
                             files["gen5_sprites/0000/0025_00_front_normal.g5s"])
            self.assertEqual(files_mp["gen5_sprites/0000/0025_00_front_shiny.g5s"],
                             files["gen5_sprites/0000/0025_00_front_shiny.g5s"])

            # Subsequent offline run hits the cache written by worker processes
            offline_mp = gen5.Gen5Fetcher(sources, local=[], cache=proc_cache, network=False, workers=1)
            files_mp2, info_mp2 = gen5.build_section(offline_mp, convert_workers=2)
            self.assertEqual(info_mp2["cached"], 2)
            self.assertEqual(info_mp2["downloaded"], 0)
            self.assertEqual(files_mp2["gen5_sprites/0000/0025_00_front_normal.g5s"],
                             files["gen5_sprites/0000/0025_00_front_normal.g5s"])


if __name__ == "__main__":
    unittest.main()
