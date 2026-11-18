"""Unit tests for the pure logic of Blob calibration and ingest (no runner, no ffmpeg).

    python3 -I -m unittest discover -s tools/blob-calibration -p 'test_*.py'
"""
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1] / "tools/ingest"))
import blobcal as bc  # noqa: E402
import ingest_media as im  # noqa: E402


BAND = {k: {"lo": 0.0, "hi": 2.0, "median": 1.0} for k in bc.BAND_METRICS}
ENV = {"band": BAND, "trackingRho": {"cap": 0.4, "p25": 0.1}, "missedBusy": {"p90": 0.2}}


def summary(**kw):
    s = {k: 1.0 for k in bc.BAND_METRICS}
    s.update({"zeroTrackFraction": 0.0, "atMaxBlobsFraction": 0.0, "trackingRho": 0.5, "missedBusy": 0.0})
    s.update(kw)
    return s


class MediaId(unittest.TestCase):
    def test_matches_runtime_ids(self):
        # Values taken from the production profile file / MediaCatalog tests.
        self.assertEqual(im.media_id("Fern_Foliage.mp4"), "media.auto.3838009d")
        self.assertEqual(im.media_id("Tenerife_Shore.mp4"), "media.auto.c7ba0540")


class Spearman(unittest.TestCase):
    def test_perfect_inverse_and_constant(self):
        self.assertAlmostEqual(bc.spearman([1, 2, 3, 4], [10, 20, 30, 40]), 1.0)
        self.assertAlmostEqual(bc.spearman([1, 2, 3, 4], [4, 3, 2, 1]), -1.0)
        self.assertEqual(bc.spearman([1, 2, 3, 4], [5, 5, 5, 5]), 0.0)  # no information
        self.assertEqual(bc.spearman([1, 2], [1, 2]), 0.0)  # too short

    def test_ties_use_average_ranks(self):
        self.assertGreater(bc.spearman([1, 1, 2, 3], [1, 2, 3, 4]), 0.8)


class Summarise(unittest.TestCase):
    def metrics(self, tracks, occ):
        z = {"p05": 0, "p25": 0, "p50": 1.0, "p75": 0, "p95": 2.0, "mean": 0}
        return {"activeTracksPerTick": z, "unionOccupancyFraction": z, "trackLifetimeSeconds": z, "birthsPerMinute": 1.0,
                "longestZeroTrackRunSeconds": 0.0, "meanAbsTrackCountDeltaPerTick": 0.0, "zeroTrackTickFraction": 0.0,
                "fractionAnalyzedAtMaxBlobs": 0.0, "series": {"tracks": tracks, "occupancy": occ}}

    def test_following_the_clip_scores_high_rho_and_no_missed_busy(self):
        act = [0.1, 0.2, 0.3, 0.4, 0.5, 0.6]
        s = bc.summarise(self.metrics([1, 2, 3, 4, 5, 6], [0.1, 0.2, 0.3, 0.4, 0.5, 0.6]), act)
        self.assertAlmostEqual(s["trackingRho"], 1.0)
        self.assertEqual(s["missedBusy"], 0.0)

    def test_no_tracks_while_the_clip_is_busy_is_counted(self):
        act = [0.1, 0.1, 0.1, 0.9, 0.9, 0.9]
        s = bc.summarise(self.metrics([2, 2, 2, 0, 0, 0], [0.2] * 6), act)
        self.assertEqual(s["missedBusy"], 1.0)
        self.assertLess(s["trackingRho"], 0.0)

    def test_empty_during_quiet_is_not_penalised(self):
        act = [0.1, 0.1, 0.1, 0.9, 0.9, 0.9]
        s = bc.summarise(self.metrics([0, 0, 0, 3, 3, 3], [0.0, 0.0, 0.0, 0.4, 0.4, 0.4]), act)
        self.assertEqual(s["missedBusy"], 0.0)
        self.assertGreater(s["trackingRho"], 0.8)


class Scoring(unittest.TestCase):
    def test_good_fit_scores_zero(self):
        total, excess = bc.score(summary(), ENV)
        self.assertEqual(total, 0.0)
        self.assertTrue(all(v == 0 for v in excess.values()))

    def test_better_tracking_wins_until_the_cap_then_ties(self):
        weak, _ = bc.score(summary(trackingRho=0.1), ENV)
        capped, _ = bc.score(summary(trackingRho=0.4), ENV)
        beyond, _ = bc.score(summary(trackingRho=0.9), ENV)
        self.assertGreater(weak, capped)
        self.assertEqual(capped, beyond)  # no reward for chasing correlation beyond the corpus median

    def test_no_pull_toward_a_typical_magnitude(self):
        low, _ = bc.score(summary(tracksP50=0.1, occupancyP50=0.1), ENV)
        mid, _ = bc.score(summary(tracksP50=1.0, occupancyP50=1.0), ENV)
        high, _ = bc.score(summary(tracksP50=1.9, occupancyP50=1.9), ENV)
        self.assertEqual(low, mid)
        self.assertEqual(mid, high)  # a sparse or dense clip is not pushed to the middle

    def test_extreme_magnitude_is_outside_the_band_and_capped(self):
        a, ex = bc.score(summary(birthsPerMinute=1e6), ENV)
        b, _ = bc.score(summary(birthsPerMinute=1e9), ENV)
        self.assertGreater(a, 0)
        self.assertGreater(ex["birthsPerMinute"], 0)
        self.assertEqual(a, b)

    def test_dead_fit_is_heavily_penalised_and_flagged(self):
        total, ex = bc.score(summary(tracksP95=0.0, trackingRho=0.0, missedBusy=1.0), ENV)
        self.assertGreater(total, 5.0)
        self.assertEqual(ex["dead"], 1.0)
        self.assertEqual(bc.confidence(ex), "low")

    def test_saturation_is_a_mild_nudge_not_a_ban(self):
        sat, _ = bc.score(summary(atMaxBlobsFraction=1.0), ENV)
        self.assertGreater(sat, 0.0)
        self.assertLess(sat, 0.5)

    def test_confidence_levels(self):
        zero = {k: 0.0 for k in list(bc.BAND_METRICS) + ["trackingRho", "missedBusy", "dead"]}
        self.assertEqual(bc.confidence(zero), "high")
        self.assertEqual(bc.confidence(dict(zero, tracksP50=0.1)), "medium")
        self.assertEqual(bc.confidence(dict(zero, tracksP50=3.0)), "low")


class Envelope(unittest.TestCase):
    def test_wide_band_is_min_max_widened(self):
        sums = {f"c{i}": summary(tracksP50=float(i + 1), trackingRho=i / 10) for i in range(10)}  # 1..10
        env = bc.build_envelope(sums)
        b = env["band"]["tracksP50"]
        self.assertAlmostEqual(b["lo"], 1.0 - 0.9)
        self.assertAlmostEqual(b["hi"], 10.0 + 0.9)
        self.assertAlmostEqual(env["trackingRho"]["cap"], 0.45)  # median of 0.0..0.9


class Search(unittest.TestCase):
    def test_coarse_is_deterministic_unique_and_in_space(self):
        a = bc.coarse_candidates(30, seed=3)
        b = bc.coarse_candidates(30, seed=3)
        self.assertEqual(a, b)
        self.assertNotEqual(a, bc.coarse_candidates(30, seed=4))
        self.assertEqual(len({bc._key(c) for c in a}), 30)
        self.assertEqual(a[0], bc.PRODUCTION_DEFAULT)
        for c in a:
            for k, vals in bc.SPACE.items():
                self.assertIn(c[k], vals)

    def test_neighbours_move_one_step_in_one_dimension(self):
        c = dict(bc.PRODUCTION_DEFAULT)
        for n in bc.neighbours(c):
            diff = [k for k in bc.SPACE if n[k] != c[k]]
            self.assertEqual(len(diff), 1)
            vals = bc.SPACE[diff[0]]
            self.assertEqual(abs(vals.index(n[diff[0]]) - vals.index(c[diff[0]])), 1)

    def test_invalid_area_ordering_is_filtered(self):
        bad = dict(bc.PRODUCTION_DEFAULT, minBlobAreaNormalized=0.014, maxBlobAreaNormalized=0.014)
        self.assertFalse(bc.valid(bad))
        self.assertTrue(bc.valid(bc.PRODUCTION_DEFAULT))

    def test_space_respects_profile_store_bounds(self):
        # BlobDetectionProfileStore: threshold 0..255, erode/dilate 0..8, areas in [0,1].
        self.assertTrue(all(0 <= t <= 255 for t in bc.SPACE["threshold"]))
        self.assertTrue(all(0 <= t <= 8 for t in bc.SPACE["dilateIterations"] + bc.SPACE["erodeIterations"]))
        self.assertTrue(all(0 <= t <= 1 for t in bc.SPACE["minBlobAreaNormalized"] + bc.SPACE["maxBlobAreaNormalized"]))


class IngestDag(unittest.TestCase):
    def test_topological_order_respects_dependencies(self):
        order = [p[0] for p in im.topo(im.PROCESSORS)]
        for pid, _v, deps, _f in im.PROCESSORS:
            for d in deps:
                self.assertLess(order.index(d), order.index(pid))
        self.assertEqual(order[-1], "atomic-publish")
        self.assertEqual(order[0], "source-probe")

    def test_normalization_rules_match_pi_spec(self):
        ok = {"codec": "h264", "profile": "main", "pix_fmt": "yuv420p", "height": 540, "color_transfer": "bt709",
              "fps": 29.97, "container": "mov,mp4,m4a,3gp,3g2,mj2"}
        self.assertEqual(im.normalization_plan(ok), [])
        self.assertTrue(im.normalization_plan(dict(ok, height=1080)))
        self.assertTrue(im.normalization_plan(dict(ok, pix_fmt="yuvj420p")))
        self.assertTrue(im.normalization_plan(dict(ok, fps=60.0)))
        self.assertIn("HDR", im.normalization_plan(dict(ok, color_transfer="smpte2084")))
        self.assertTrue(im.normalization_plan(dict(ok, codec="hevc")))


if __name__ == "__main__":
    unittest.main()
