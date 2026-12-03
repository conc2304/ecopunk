#!/usr/bin/env python3
"""Tests for tools/thumbnails (media extraction, incremental runs, curated/manual images, preflight).
Works on a temporary asset tree with synthetic clips; needs ffmpeg. Runtime capture is not run here.

    python3 tools/thumbnails/test_thumbnails.py
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import thumbnails as t  # noqa: E402

TOOL = str(Path(t.__file__).resolve())


class ThumbnailTests(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="thumbtest-"))
        (self.dir / "media").mkdir()
        self.clip("Alpha_One.mp4", "testsrc")
        self.clip("Beta.mp4", "smptebars")
        self.env = dict(os.environ, THUMBNAIL_ASSETS_DIR=str(self.dir))

    def tearDown(self):
        shutil.rmtree(self.dir)

    def clip(self, name, source, seconds=2):
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", "%s=size=640x480:rate=10:duration=%d" % (source, seconds),
                        "-pix_fmt", "yuv420p", str(self.dir / "media" / name)], check=True, stdin=subprocess.DEVNULL)

    def run_tool(self, *args):
        r = subprocess.run([sys.executable, TOOL, *args], env=self.env, capture_output=True, text=True)
        return r.returncode, r.stdout + r.stderr

    def out(self, name):
        return self.dir / "thumbnails/media" / (t.media_id(name) + ".png")

    def manifest(self):
        return json.loads((self.dir / "thumbnails/manifest.json").read_text())["items"]

    def test_media_id_matches_the_runtime(self):
        # Reported by VideoPlaybackService::catalogItems() for this file name.
        self.assertEqual(t.media_id("Melting_Flower.mp4"), "media.auto.768dc974")

    def test_device_local_tree_uses_the_local_prefixed_id(self):
        # The runtime catalogues clips in assets/local as "local/<file>" (VideoPlaybackService); 0xeeed50ed is what
        # shared/src/video-playback/test/video_local_root_tests.cpp reports for local/y.mp4, deployed y.mp4 is ed87f6cd.
        self.assertEqual(t.media_id("y.mp4"), "media.auto.ed87f6cd")
        old = os.environ.get("THUMBNAIL_ASSETS_DIR"), os.environ.get("ECOPUNK_LOCAL_ASSETS")
        try:
            os.environ["THUMBNAIL_ASSETS_DIR"] = os.environ["ECOPUNK_LOCAL_ASSETS"] = str(self.dir)
            self.assertEqual(t.media_id("y.mp4"), "media.auto.eeed50ed")
        finally:
            for k, v in zip(("THUMBNAIL_ASSETS_DIR", "ECOPUNK_LOCAL_ASSETS"), old):
                os.environ.pop(k, None) if v is None else os.environ.__setitem__(k, v)

    def test_media_only_generate_is_allowed_on_the_board(self):
        # The board refuses scene/mode capture but makes clip thumbnails (device uploads); simulated here.
        import unittest.mock as mock
        with mock.patch.object(t.platform, "system", return_value="Linux"), mock.patch.object(t.platform, "machine", return_value="aarch64"), \
                mock.patch.dict(os.environ, {"THUMBNAIL_ASSETS_DIR": str(self.dir)}), \
                mock.patch.object(sys, "argv", ["thumbnails.py", "generate", "--media-only"]):
            self.assertEqual(t.main(), 0)
            self.assertTrue(self.out("Alpha_One.mp4").exists())
        with mock.patch.object(t.platform, "system", return_value="Linux"), mock.patch.object(t.platform, "machine", return_value="aarch64"), \
                mock.patch.dict(os.environ, {"THUMBNAIL_ASSETS_DIR": str(self.dir)}), \
                mock.patch.object(sys, "argv", ["thumbnails.py", "generate"]):
            self.assertEqual(t.main(), 2)

    def test_safe_id(self):
        self.assertEqual(t.safe_id("a b/c:d"), "a_b_c_d")
        self.assertEqual(t.safe_id("..x"), "_.x")

    def test_generate_then_unchanged(self):
        rc, log = self.run_tool("generate", "--media-only")
        self.assertEqual(rc, 0, log)
        self.assertIn("generated 2", log)
        self.assertEqual(t.png_size(self.out("Alpha_One.mp4")), (320, 180))
        before = (self.out("Beta.mp4").stat().st_mtime_ns, (self.dir / "thumbnails/manifest.json").stat().st_mtime_ns)
        rc, log = self.run_tool("generate", "--media-only")
        self.assertIn("generated 0", log)
        self.assertIn("unchanged 2", log)
        self.assertEqual(before, (self.out("Beta.mp4").stat().st_mtime_ns, (self.dir / "thumbnails/manifest.json").stat().st_mtime_ns))

    def test_changed_source_and_override_are_stale(self):
        self.run_tool("generate", "--media-only")
        self.clip("Beta.mp4", "testsrc2", 3)
        rc, log = self.run_tool("generate", "--media-only")
        self.assertIn("generated 1", log)
        (self.dir / "thumbnails/overrides.json").write_text(json.dumps({"media": {"Alpha_One.mp4": {"timeSeconds": 1.5}}}))
        rc, log = self.run_tool("generate", "--media-only")
        self.assertIn("generated 1", log)

    def test_missing_only_leaves_existing_images(self):
        self.run_tool("generate", "--media-only")
        self.clip("Beta.mp4", "testsrc2", 3)  # stale
        stale = self.out("Beta.mp4").read_bytes()
        self.clip("Gamma.mp4", "testsrc")     # new
        rc, log = self.run_tool("generate", "--media-only", "--missing-only")
        self.assertEqual(rc, 0, log)
        self.assertIn("generated 1", log)
        self.assertTrue(self.out("Gamma.mp4").exists())
        self.assertEqual(self.out("Beta.mp4").read_bytes(), stale)

    def test_only_one_item(self):
        rc, log = self.run_tool("generate", "--only", "media:Beta.mp4")
        self.assertEqual(rc, 0, log)
        self.assertTrue(self.out("Beta.mp4").exists())
        self.assertFalse(self.out("Alpha_One.mp4").exists())
        self.assertEqual(self.run_tool("generate", "--media-only", "--only", "media:Nope.mp4")[0], 2)

    def test_curated_wins_and_is_never_overwritten(self):
        self.run_tool("generate", "--media-only")
        curated = self.dir / "thumbnails/curated/media" / (t.media_id("Beta.mp4") + ".png")
        curated.parent.mkdir(parents=True)
        shutil.copyfile(self.out("Alpha_One.mp4"), curated)
        rc, log = self.run_tool("generate", "--media-only", "--force")
        self.assertEqual(rc, 0, log)
        self.assertEqual(self.out("Beta.mp4").read_bytes(), curated.read_bytes())
        self.assertEqual(self.manifest()["media/" + t.media_id("Beta.mp4")]["source"], "curated")

    def test_hand_edited_output_is_preserved(self):
        self.run_tool("generate", "--media-only")
        shutil.copyfile(self.out("Alpha_One.mp4"), self.out("Beta.mp4"))
        edited = self.out("Beta.mp4").read_bytes()
        rc, log = self.run_tool("generate", "--media-only", "--force")
        self.assertIn("preserved 1", log)
        self.assertEqual(self.out("Beta.mp4").read_bytes(), edited)

    def test_corrupt_media_fails_visibly(self):
        (self.dir / "media/Broken.mp4").write_bytes(b"not a video")
        rc, log = self.run_tool("generate", "--media-only")
        self.assertEqual(rc, 3, log)
        self.assertIn("generated 2", log)
        self.assertFalse(self.out("Broken.mp4").exists())
        self.assertEqual(self.manifest()["media/" + t.media_id("Broken.mp4")]["status"], "failed")
        self.assertEqual(list((self.dir / "thumbnails").rglob("*.part")), [])

    def test_preflight(self):
        rc, log = self.run_tool("verify")
        self.assertEqual(rc, 0, "warnings only by default")
        self.assertIn("missing", log)
        self.assertEqual(self.run_tool("verify", "--strict")[0], 1)
        inventory = {"schemaVersion": 1, "scenes": [{"sceneId": "s1", "title": "S", "modes": [
            {"modeId": "m 1", "title": "M", "available": True}, {"modeId": "off", "title": "Off", "available": False}]}]}
        (self.dir / "thumbnails").mkdir(exist_ok=True)
        (self.dir / "thumbnails/inventory.json").write_text(json.dumps(inventory))
        self.run_tool("generate", "--media-only")
        rc, log = self.run_tool("verify")
        self.assertIn("modes/s1/m_1", log)
        self.assertIn("scenes/s1", log)
        self.assertIn("unsupported 1", log)
        for key in ("scenes/s1", "modes/s1/m_1"):
            path = self.dir / "thumbnails/curated" / (key + ".png")
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(self.out("Beta.mp4"), path)
        self.run_tool("generate", "--only", "scene", "--only", "mode:s1/m 1")
        rc, log = self.run_tool("verify", "--strict")
        self.assertEqual(rc, 0, log)
        self.assertIn("PASS", log)


if __name__ == "__main__":
    unittest.main()
