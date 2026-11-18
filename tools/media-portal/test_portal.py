"""Tests for the upload portal. Real portal processes on ephemeral ports; no network beyond loopback.
Run: python3 -I -m unittest discover -s tools/media-portal -p 'test_*.py'"""
import json
import os
import platform
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import portal_server as ps  # noqa: E402
import qr  # noqa: E402

SERVER = str(HERE / "portal_server.py")
_FIXTURE = {}


def fixture_video():
    if "p" not in _FIXTURE:
        d = tempfile.mkdtemp(prefix="portal-fixture-")
        p = Path(d) / "clip.mp4"
        subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-f", "lavfi", "-i", "testsrc=size=320x180:rate=24:duration=2",
                        "-pix_fmt", "yuv420p", str(p)], check=True)
        _FIXTURE["p"] = p
    return _FIXTURE["p"]


class Portal:
    """A running portal process plus small HTTP helpers."""

    def __init__(self, extra=(), state_dir=None, wait=True, env=None):
        self.dir = Path(state_dir or tempfile.mkdtemp(prefix="portal-state-"))
        self.proc = subprocess.Popen([sys.executable, SERVER, "--state-dir", str(self.dir), "--port", "0", "--bind", "127.0.0.1",
                                      "--host-ip", "127.0.0.1", "--close-grace", "0.4", *extra],
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, env={**os.environ, **(env or {})})
        self.rec = None
        if wait:
            self.wait_state("Ready")

    def status(self):
        try:
            return json.loads((self.dir / "status.json").read_text())
        except (OSError, ValueError):
            return None

    def wait_state(self, *states, timeout=15):
        end = time.time() + timeout
        while time.time() < end:
            r = self.status()
            if r and r["state"] in states:
                self.rec = r
                return r
            if self.proc.poll() is not None and not (r and r["state"] in states):
                break
            time.sleep(0.05)
        raise AssertionError("never reached %s; last=%s rc=%s" % (states, self.status(), self.proc.poll()))

    @property
    def base(self):
        u = self.rec["url"]
        return u[:u.index("/?t=")]

    @property
    def token(self):
        return self.rec["url"].split("t=")[1]

    def req(self, method, path, data=None, token=True, headers=None):
        h = dict(headers or {})
        if token:
            h["X-Portal-Token"] = self.token
        r = urllib.request.Request(self.base + path, data=data, method=method, headers=h)
        try:
            with urllib.request.urlopen(r, timeout=20) as resp:
                return resp.status, resp.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()

    def upload(self, path, name="clip.mp4"):
        return self.req("POST", "/api/upload?name=" + urllib.request.quote(name), Path(path).read_bytes())

    def command(self, text):
        (self.dir / "command").write_text(text)

    def stop(self):
        if self.proc.poll() is None:
            self.proc.send_signal(signal.SIGTERM)
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()

    def port_free(self):
        """Nothing is listening: a connect is refused (a bind test would trip over TIME_WAIT)."""
        import socket
        port = int(self.rec["url"].split(":")[2].split("/")[0])
        try:
            socket.create_connection(("127.0.0.1", port), timeout=1).close()
            return False
        except OSError:
            return True


def sleeping_children():
    out = subprocess.run(["pgrep", "-f", "sleep 6"], capture_output=True, text=True).stdout.split()
    return [p for p in out if p.isdigit()]


class QrTests(unittest.TestCase):
    def test_matrix_is_square_with_finder_patterns(self):
        m = qr.encode("http://192.168.1.20:8765/?t=abc")
        n = len(m)
        self.assertEqual(n % 4, 1)
        self.assertTrue(all(len(r) == n for r in m))
        for (x0, y0) in ((0, 0), (n - 7, 0), (0, n - 7)):       # 7x7 finder: dark ring, light ring, dark 3x3
            self.assertTrue(all(m[y0][x0 + i] for i in range(7)))
            self.assertFalse(m[y0 + 1][x0 + 1] or m[y0 + 1][x0 + 5])
            self.assertTrue(m[y0 + 3][x0 + 3])

    def test_too_long_raises(self):
        with self.assertRaises(ValueError):
            qr.encode("x" * 2000)

    @unittest.skipUnless(platform.system() == "Darwin" and shutil.which("swiftc"), "needs CoreImage")
    def test_decodes_with_independent_decoder(self):
        d = Path(tempfile.mkdtemp())
        sys.path.insert(0, str(HERE))
        texts = ["http://192.168.100.35:8765/?t=Zk3x9QpL2mVb7RtY1aHs4g", "x" * 120]
        import zlib, struct

        def png(matrix, path, scale=8, quiet=4):
            n = len(matrix) + 2 * quiet
            raw = b""
            for y in range(n * scale):
                my = y // scale - quiet
                row = bytearray([0])
                for x in range(n * scale):
                    mx = x // scale - quiet
                    row.append(0 if (0 <= my < len(matrix) and 0 <= mx < len(matrix) and matrix[my][mx]) else 255)
                raw += bytes(row)

            def chunk(t, b):
                return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xffffffff)
            path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n * scale, n * scale, 8, 0, 0, 0, 0))
                             + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
        for i, t in enumerate(texts):
            png(qr.encode(t), d / ("q%d.png" % i))
            (d / ("q%d.txt" % i)).write_text(t)
        (d / "dec.swift").write_text('import CoreImage\nimport Foundation\nfor i in 0..<%d {\n'
            ' let img = CIImage(contentsOf: URL(fileURLWithPath: "q\\(i).png"))!\n'
            ' let det = CIDetector(ofType: CIDetectorTypeQRCode, context: nil, options: [CIDetectorAccuracy: CIDetectorAccuracyHigh])!\n'
            ' let got = det.features(in: img).compactMap { ($0 as? CIQRCodeFeature)?.messageString }.first ?? ""\n'
            ' let want = try! String(contentsOfFile: "q\\(i).txt", encoding: .utf8)\n print(got == want ? "MATCH" : "MISMATCH")\n}\n' % len(texts))
        subprocess.run(["swiftc", "dec.swift", "-o", "dec"], cwd=d, check=True, capture_output=True)
        out = subprocess.run(["./dec"], cwd=d, capture_output=True, text=True).stdout.split()
        self.assertEqual(out, ["MATCH"] * len(texts))


class UnitTests(unittest.TestCase):
    def test_filename_sanitising(self):
        self.assertEqual(ps.sanitize_filename("../../etc/passwd.mp4")[0], "passwd.mp4")
        self.assertEqual(ps.sanitize_filename("a b;rm -rf $(x).MOV")[0], "a b_rm -rf_x.mov")
        self.assertEqual(ps.sanitize_filename("C:\\Users\\x\\clip.mp4")[0], "clip.mp4")
        self.assertEqual(ps.sanitize_filename("%2e%2e%2fevil.mp4")[0], "evil.mp4")
        for bad in ("notes.txt", "noext", ".mp4.exe", ""):
            with self.assertRaises(ValueError):
                ps.sanitize_filename(bad)
        self.assertLessEqual(len(ps.sanitize_filename("x" * 500 + ".mp4")[0]), 84)

    def test_topo_order_and_errors(self):
        mk = lambda i, d: ps.Processor(i, 1, d, None, i)
        self.assertEqual([p.id for p in ps.topo_order([mk("c", ["b"]), mk("a", []), mk("b", ["a"])])], ["a", "b", "c"])
        with self.assertRaises(ValueError):
            ps.topo_order([mk("a", ["b"]), mk("b", ["a"])])
        with self.assertRaises(ValueError):
            ps.topo_order([mk("a", ["zzz"])])


class PortalTests(unittest.TestCase):
    def setUp(self):
        self.portals = []

    def tearDown(self):
        for p in self.portals:
            p.stop()
            shutil.rmtree(p.dir, ignore_errors=True)

    def start(self, *a, **k):
        p = Portal(*a, **k)
        self.portals.append(p)
        return p

    # -- startup, QR/link, page --
    def test_ready_record_has_matching_qr_link_and_page_serves(self):
        p = self.start()
        rec = p.rec
        self.assertTrue(rec["url"].startswith("http://127.0.0.1:"))
        self.assertEqual(rec["qr"], qr.to_rows(qr.encode(rec["url"])))        # QR encodes exactly the displayed link
        code, body = p.req("GET", "/?t=" + p.token, token=False)
        self.assertEqual(code, 200)
        self.assertIn(b"Choose a video", body)
        self.assertEqual(p.wait_state("Connected")["state"], "Connected")
        code, body = p.req("GET", "/api/status?t=" + p.token, token=False)
        self.assertEqual(json.loads(body)["state"], "Connected")
        self.assertNotIn("qr", json.loads(body))

    def test_requires_token_everywhere(self):
        p = self.start()
        self.assertEqual(p.req("GET", "/", token=False)[0], 403)
        self.assertEqual(p.req("GET", "/api/status?t=wrong", token=False)[0], 403)
        self.assertEqual(p.req("POST", "/api/upload?name=a.mp4", b"x", token=False)[0], 403)
        self.assertEqual(p.req("POST", "/api/cancel", token=False)[0], 403)
        self.assertEqual(p.req("POST", "/api/close", token=False)[0], 403)
        self.assertEqual(p.req("POST", "/api/cancel", headers={"X-Portal-Token": "wrong"}, token=False)[0], 403)
        self.assertEqual(p.req("POST", "/api/cancel", headers={"Origin": "http://evil.example"})[0], 403)
        self.assertEqual(p.req("OPTIONS", "/api/upload")[0], 405)
        self.assertEqual(p.req("GET", "/healthz", token=False)[0], 200)

    def test_page_stays_responsive_during_upload(self):
        p = self.start()
        big = Path(tempfile.mkdtemp()) / "big.mp4"
        big.write_bytes(fixture_video().read_bytes() + b"\0" * (40 * 1024 * 1024))
        t = threading.Thread(target=lambda: p.upload(big), daemon=True)
        t.start()
        worst = 0.0
        for _ in range(10):
            t0 = time.time()
            self.assertEqual(p.req("GET", "/api/status?t=" + p.token, token=False)[0], 200)
            worst = max(worst, time.time() - t0)
            time.sleep(0.05)
        t.join(30)
        self.assertLess(worst, 1.0)

    # -- upload --
    def test_upload_probe_and_stage_without_publishing(self):
        p = self.start()
        code, body = p.upload(fixture_video(), "My Clip!.MP4")
        self.assertEqual(code, 202, body)
        rec = p.wait_state("Staged")
        job = rec["job"]
        self.assertEqual(job["mediaName"], "My Clip.mp4")
        self.assertEqual(job["bytesReceived"], job["bytesTotal"])
        self.assertEqual((job["probe"]["width"], job["probe"]["height"]), (320, 180))
        self.assertNotIn(rec["state"], ("Complete", "Ready"))                  # never claims installed
        staged = list((p.dir / "staged").glob("job-*"))
        self.assertEqual(len(staged), 1)
        self.assertTrue((staged[0] / "source.mp4").exists())
        self.assertEqual(json.loads((staged[0] / "manifest.json").read_text())["status"], "staged-awaiting-processing")
        self.assertEqual(list((p.dir / "staging").glob("job-*")), [])
        self.assertFalse(any("assets" in str(x) for x in p.dir.rglob("*")))

    def test_invalid_filename_and_type_rejected_before_writing(self):
        p = self.start()
        code, body = p.req("POST", "/api/upload?name=notes.txt", b"hello")
        self.assertEqual(code, 400)
        self.assertEqual(list((p.dir / "staging").glob("*")), [])
        self.assertEqual(p.status()["state"], "Ready")
        code, _ = p.req("POST", "/api/upload?name=../../x.mp4", b"")
        self.assertEqual(code, 411)

    def test_not_a_video_is_a_technical_error_and_leaves_nothing(self):
        p = self.start()
        self.assertEqual(p.req("POST", "/api/upload?name=fake.mp4", b"this is not a video" * 100)[0], 202)
        rec = p.wait_state("Error")
        self.assertIn("could not be used", rec["message"])
        self.assertTrue(rec["recoveryHint"])
        self.assertEqual(list((p.dir / "staging").glob("job-*")), [])
        self.assertEqual(list((p.dir / "staged").glob("job-*")), [])

    def test_oversize_rejected_before_writing_and_storage_cap(self):
        p = self.start(["--max-bytes", "1000"])
        code, body = p.req("POST", "/api/upload?name=a.mp4", b"x" * 5000)
        self.assertEqual(code, 413)
        self.assertEqual(list((p.dir / "staging").glob("*")), [])
        self.assertLessEqual(p.rec["limits"]["maxBytes"], 1000)

    def test_one_job_at_a_time(self):
        p = self.start(["--test-slow-seconds", "6"])
        self.assertEqual(p.upload(fixture_video())[0], 202)
        p.wait_state("Preparing")
        code, _ = p.upload(fixture_video(), "second.mp4")
        self.assertEqual(code, 409)

    # -- cancel --
    def test_cancel_during_work_terminates_subprocess_and_cleans_only_its_staging(self):
        p = self.start(["--test-slow-seconds", "6"])
        keep = p.dir / "staged" / "job-keepme"          # a known-good item must survive
        keep.mkdir(parents=True)
        (keep / "x").write_text("keep")
        self.assertEqual(p.upload(fixture_video())[0], 202)
        deadline = time.time() + 10
        while time.time() < deadline and not sleeping_children():
            time.sleep(0.05)
        self.assertTrue(sleeping_children(), "worker subprocess never started")
        p.command("cancel")
        rec = p.wait_state("Cancelled")
        self.assertEqual(sleeping_children(), [])      # terminated AND waited for
        self.assertEqual(list((p.dir / "staging").glob("job-*")), [])
        self.assertTrue((keep / "x").exists())
        self.assertIsNone(rec["job"])
        self.assertEqual(p.req("POST", "/api/upload?name=again.mp4", fixture_video().read_bytes())[0], 202)   # usable again

    def test_cancel_mid_stream(self):
        p = self.start()
        import http.client
        host, port = p.base.split("//")[1].split(":")
        total = 30 * 1024 * 1024
        c = http.client.HTTPConnection(host, int(port), timeout=10)
        c.putrequest("POST", "/api/upload?name=slow.mp4")
        c.putheader("X-Portal-Token", p.token)
        c.putheader("Content-Length", str(total))
        c.endheaders()
        c.send(b"\0" * (2 * 1024 * 1024))
        p.wait_state("Uploading")
        deadline = time.time() + 5
        while time.time() < deadline and (p.status()["job"] or {}).get("bytesReceived", 0) < 1024 * 1024:
            time.sleep(0.05)
        self.assertEqual(p.req("POST", "/api/cancel")[0], 200)
        p.wait_state("Cancelled")
        self.assertEqual(list((p.dir / "staging").glob("job-*")), [])
        try:
            c.send(b"\0" * 1024 * 1024)
        except OSError:
            pass
        c.close()

    def test_interrupted_upload_is_an_error_with_cleanup(self):
        p = self.start()
        import http.client
        host, port = p.base.split("//")[1].split(":")
        c = http.client.HTTPConnection(host, int(port), timeout=10)
        c.putrequest("POST", "/api/upload?name=cut.mp4")
        c.putheader("X-Portal-Token", p.token)
        c.putheader("Content-Length", str(10 * 1024 * 1024))
        c.endheaders()
        c.send(b"\0" * 1024)
        c.close()
        rec = p.wait_state("Error")
        self.assertEqual(rec["error"], "interrupted")
        self.assertEqual(list((p.dir / "staging").glob("job-*")), [])

    # -- close / teardown / launch rules --
    def test_close_when_idle_stops_listener_and_process(self):
        p = self.start()
        self.assertEqual(p.req("POST", "/api/close")[0], 200)
        p.wait_state("Closed")
        self.assertEqual(p.proc.wait(10), 0)
        self.assertTrue(p.port_free())
        self.assertFalse((p.dir / "portal.lock").exists())

    def test_close_is_refused_while_working_and_cancel_close_cleans_up(self):
        p = self.start(["--test-slow-seconds", "6"])
        p.upload(fixture_video())
        p.wait_state("Preparing")
        p.command("close")
        time.sleep(0.6)
        self.assertEqual(p.status()["state"], "Preparing")                     # refused, keeps processing
        self.assertIsNone(p.proc.poll())
        p.command("cancel_close")
        self.assertEqual(p.proc.wait(20), 0)
        self.assertEqual(sleeping_children(), [])
        self.assertEqual(list((p.dir / "staging").glob("job-*")), [])
        self.assertTrue(p.port_free())

    def test_browser_can_read_closed_state_before_listener_stops(self):
        p = self.start(["--close-grace", "1.5"])
        p.command("close")
        deadline = time.time() + 5
        seen = None
        while time.time() < deadline and seen is None:
            try:
                code, body = p.req("GET", "/api/status?t=" + p.token, token=False)
                if code == 200 and json.loads(body)["state"] == "Closed":
                    seen = True
            except (urllib.error.URLError, ConnectionError):
                break
            time.sleep(0.05)
        self.assertTrue(seen, "browser never saw the Closed state")

    def test_double_launch_refused_and_first_keeps_running(self):
        p = self.start()
        second = subprocess.run([sys.executable, SERVER, "--state-dir", str(p.dir), "--port", "0", "--bind", "127.0.0.1", "--host-ip", "127.0.0.1"],
                                capture_output=True, text=True, timeout=20)
        self.assertEqual(second.returncode, 3)
        self.assertIsNone(p.proc.poll())
        self.assertEqual(p.req("GET", "/healthz", token=False)[0], 200)

    def test_port_in_use_is_reported_not_crashed(self):
        import socket
        s = socket.socket()
        s.bind(("127.0.0.1", 0))
        s.listen(1)
        port = s.getsockname()[1]
        d = Path(tempfile.mkdtemp(prefix="portal-state-"))
        r = subprocess.run([sys.executable, SERVER, "--state-dir", str(d), "--port", str(port), "--bind", "127.0.0.1", "--host-ip", "127.0.0.1"],
                           capture_output=True, text=True, timeout=20)
        s.close()
        self.assertEqual(r.returncode, 2)
        rec = json.loads((d / "status.json").read_text())
        self.assertEqual((rec["state"], rec["error"]), ("Error", "bind_failed"))
        self.assertFalse((d / "portal.lock").exists())
        shutil.rmtree(d, ignore_errors=True)

    def test_repeated_open_close_leaves_nothing_behind(self):
        d = Path(tempfile.mkdtemp(prefix="portal-state-"))
        for _ in range(4):
            p = Portal(state_dir=d)
            p.command("close")
            self.assertEqual(p.proc.wait(15), 0)
            self.assertTrue(p.port_free())
        self.assertFalse((d / "portal.lock").exists())
        self.assertEqual(list(d.glob("*.tmp-*")), [])
        shutil.rmtree(d, ignore_errors=True)

    # -- recovery --
    def test_restart_recovery_removes_orphan_staging_but_never_staged_items(self):
        d = Path(tempfile.mkdtemp(prefix="portal-state-"))
        (d / "staging" / "job-dead").mkdir(parents=True)
        (d / "staging" / "job-dead" / "upload.part").write_bytes(b"partial")
        (d / "staging" / "not-a-job").mkdir()
        (d / "staged" / "job-good").mkdir(parents=True)
        (d / "staged" / "job-good" / "manifest.json").write_text("{}")
        (d / "portal.lock").write_text("999999")                                 # stale lock from a crash
        p = self.start(state_dir=d)
        self.assertFalse((d / "staging" / "job-dead").exists())
        self.assertTrue((d / "staging" / "not-a-job").exists())                  # not job-owned: untouched
        self.assertTrue((d / "staged" / "job-good" / "manifest.json").exists())
        self.assertEqual(p.rec["state"], "Ready")

    def test_exits_when_parent_is_killed(self):
        d = Path(tempfile.mkdtemp(prefix="portal-state-"))
        code = ("import subprocess,sys,time;"
                "p=subprocess.Popen([sys.executable,%r,'--state-dir',%r,'--port','0','--bind','127.0.0.1','--host-ip','127.0.0.1',"
                "'--close-grace','0.2','--exit-with-parent']);print(p.pid,flush=True);time.sleep(60)") % (SERVER, str(d))
        parent = subprocess.Popen([sys.executable, "-c", code], stdout=subprocess.PIPE, text=True)
        child_pid = int(parent.stdout.readline())
        end = time.time() + 15
        while time.time() < end and not (d / "status.json").exists():
            time.sleep(0.05)
        self.assertTrue(ps.pid_alive(child_pid))
        parent.kill()
        parent.wait()
        end = time.time() + 15
        while time.time() < end and ps.pid_alive(child_pid):
            time.sleep(0.1)
        self.assertFalse(ps.pid_alive(child_pid), "portal outlived its parent")
        self.assertFalse((d / "portal.lock").exists())
        shutil.rmtree(d, ignore_errors=True)

    def test_sigterm_closes_cleanly_even_mid_job(self):
        p = self.start(["--test-slow-seconds", "6"])
        p.upload(fixture_video())
        p.wait_state("Preparing")
        p.proc.send_signal(signal.SIGTERM)
        self.assertEqual(p.proc.wait(20), 0)
        self.assertEqual(sleeping_children(), [])
        self.assertEqual(list((p.dir / "staging").glob("job-*")), [])


def procs_matching(text):
    r = subprocess.run(["pgrep", "-f", text], capture_output=True, text=True)
    return [x for x in r.stdout.split() if x]


@unittest.skipUnless(shutil.which("ffmpeg") and (HERE.parent.parent / "tools/blob-preset-coverage/blob_preset_coverage").exists()
                     and any((HERE.parent.parent / "sketches/blob-calibration-runner/bin").glob("*")),
                     "needs ffmpeg and the built calibration runner + coverage tool")
class PipelineTests(unittest.TestCase):
    """Phase 2: the portal runs the real ingest tool. Slow (real calibration), so the clip is tiny."""

    def setUp(self):
        self.portals = []
        self.tmp = Path(tempfile.mkdtemp(prefix="portal-pipe-"))
        self.env = {"INGEST_CACHE_DIR": str(self.tmp / "cache")}   # fresh cache: real normalize/calibrate work every time

    def tearDown(self):
        for p in self.portals:
            p.stop()
            shutil.rmtree(p.dir, ignore_errors=True)
        shutil.rmtree(self.tmp, ignore_errors=True)

    def start(self, *a, **k):
        p = Portal(*a, **k)
        self.portals.append(p)
        return p

    def test_trial_pipeline_processes_into_private_library_only(self):
        lib = self.tmp / "lib"
        p = self.start(["--pipeline", "trial", "--library-dir", str(lib)], env=self.env)
        code, body = p.upload(fixture_video(), "Trial Clip.mp4")
        self.assertEqual(code, 202, body)
        seen = set()
        end = time.time() + 240
        while time.time() < end:
            r = p.status()
            seen.add(r["state"])
            if r["state"] in ("Processed", "Installed", "Error", "Cancelled"):
                break
            time.sleep(0.2)
        self.assertEqual(r["state"], "Processed", r)
        self.assertNotEqual(r["state"], "Installed")
        self.assertTrue((lib / "media" / "Trial Clip.mp4").exists())
        self.assertTrue((lib / "blob" / "blob-detection-profiles.json").exists())
        self.assertTrue((lib / "clip-activity" / "clip-activity.json").exists())
        self.assertEqual(r["job"]["result"]["published"], False)
        self.assertEqual(list((p.dir / "staging").glob("job-*")), [], "raw upload must not linger")
        self.assertFalse((HERE.parent.parent / "assets/shared/media/Trial Clip.mp4").exists(), "trial must never touch assets/shared")
        # same name again is refused up front, before any upload work
        code, body = p.upload(fixture_video(), "Trial Clip.mp4")
        self.assertEqual(code, 409, body)

    def test_publish_pipeline_installs_and_says_restart_needed(self):
        assets = self.tmp / "assets"
        p = self.start(["--pipeline", "publish"], env={**self.env, "INGEST_ASSETS_DIR": str(assets)})
        self.assertEqual(p.upload(fixture_video(), "Pub.mp4")[0], 202)
        r = p.wait_state("Installed", "Error", timeout=240)
        self.assertEqual(r["state"], "Installed", r)
        self.assertIn("Restart", r["message"])
        self.assertTrue((assets / "media" / "Pub.mp4").exists())
        self.assertTrue((assets / "blob" / "blob-detection-profiles.json").exists())

    def test_cancel_during_processing_stops_the_tool_and_leaves_nothing(self):
        lib = self.tmp / "lib"
        p = self.start(["--pipeline", "trial", "--library-dir", str(lib)], env=self.env)
        self.assertEqual(p.upload(fixture_video(), "Cancel Me.mp4")[0], 202)
        p.wait_state("Preparing", "Calibrating", "Installing", timeout=60)
        p.command("cancel")
        p.wait_state("Cancelled", timeout=60)
        self.assertEqual(procs_matching("ingest_media.py .*--name Cancel Me.mp4"), [], "ingest subprocess survived cancel")
        self.assertEqual(list((p.dir / "staging").glob("job-*")), [])
        self.assertFalse((lib / "media" / "Cancel Me.mp4").exists())


if __name__ == "__main__":
    unittest.main()
