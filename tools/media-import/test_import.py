"""Tests for the shared media import core, source adapters and the import service.
Run: python3 -I -m unittest discover -s tools/media-import -p 'test_*.py'
Real ffmpeg/ffprobe and the real ingest tool are used for the end-to-end cases (fresh cache, temp assets)."""
import hashlib
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
sys.path.insert(0, str(HERE))
import import_core as core  # noqa: E402
import sources  # noqa: E402

SERVICE = str(HERE / "import_service.py")


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def make_video(path, kind="testsrc", seconds=2):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "lavfi", "-i", "%s=size=320x180:rate=24" % kind, "-t", str(seconds),
                    "-pix_fmt", "yuv420p", str(path)], check=True)
    return path


def wait_for(fn, timeout=30, msg="condition"):
    end = time.time() + timeout
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(0.05)
    raise AssertionError("timed out waiting for " + msg)


class Tmp(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="import-test-"))

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)


def entry(name, size=10, rel=None):
    return {"rel": rel or name, "name": name, "size": size, "ext": os.path.splitext(name)[1]}


class RegistryTests(unittest.TestCase):
    def test_cycle_missing_and_duplicate_are_errors(self):
        P = core.Processor
        with self.assertRaisesRegex(ValueError, "cycle"):
            core.topo_order([P("a", 1, ["b"], None, "a"), P("b", 1, ["a"], None, "b")])
        with self.assertRaisesRegex(ValueError, "missing"):
            core.topo_order([P("a", 1, ["nope"], None, "a")])
        with self.assertRaisesRegex(ValueError, "duplicate"):
            core.topo_order([P("a", 1, [], None, "a"), P("a", 1, [], None, "a")])
        order = core.topo_order([P("c", 1, ["b"], None, "c"), P("b", 1, ["a"], None, "b"), P("a", 1, [], None, "a")])
        self.assertEqual([p.id for p in order], ["a", "b", "c"])


class FakeSource:
    """Delivers small files; a hook lets a test 'unplug' it mid-copy."""
    kind = "fake"

    def __init__(self, files, on_chunk=None):
        self.files, self.on_chunk, self.gone = files, on_chunk, False

    def copy(self, device, rel, dest, progress, cancel):
        data = self.files[rel]
        h = hashlib.sha256()
        done = 0
        with open(dest, "wb") as f:
            for i in range(0, len(data), 4):
                if cancel.is_set():
                    raise core.Cancelled()
                if self.on_chunk:
                    self.on_chunk(rel, done)
                if self.gone:
                    raise sources.SourceGone("unplugged")
                f.write(data[i:i + 4])
                h.update(data[i:i + 4])
                done += len(data[i:i + 4])
                progress(done)
        return h.hexdigest(), done


class CoordinatorTests(Tmp):
    def coordinator(self, procs, **kw):
        store = core.JobStore(self.tmp / "import")
        return core.Coordinator(store, procs, **kw), store

    def stage_jobs(self, c, files):
        jobs = c.select([entry(n, len(d)) for n, d in files.items()], "fake", "dev1", "Stick")
        c.copy_jobs(FakeSource(files), None, [j["id"] for j in jobs], block=True)
        return jobs

    def test_two_placeholder_processors_run_in_dependency_order_and_status_is_truthful(self):
        calls = []
        P = core.Processor
        procs = [P("second", 1, ["first"], lambda ctx: calls.append(("second", ctx.job["id"])), "Second", state="Processing"),
                 P("first", 1, [], lambda ctx: calls.append(("first", ctx.job["id"])), "First", state="Preparing")]
        c, store = self.coordinator(procs)
        jobs = self.stage_jobs(c, {"a.mp4": b"AAAA" * 5, "b.mov": b"BBBB" * 7})
        self.assertEqual([j["state"] for j in store.jobs.values()], ["Staged", "Staged"])
        c.start_processing()
        c.join(20)
        self.assertEqual([x[0] for x in calls], ["first", "second", "first", "second"])
        self.assertEqual({j["state"] for j in store.jobs.values()}, {"Installed"})
        snap = c.jobs_snapshot()
        self.assertTrue(all(r["state"] == "Installed" for r in snap))
        for j in store.jobs.values():                       # raw staged copy dropped, record kept; nothing fake published
            self.assertFalse(store.source_file(j).exists())
        self.assertNotIn("Cancelled", [h[0] for j in store.jobs.values() for h in j["history"]])

    def test_forced_failure_keeps_staged_copy_then_retry_resumes_without_redoing_finished_stage(self):
        count = {"first": 0, "second": 0}
        fail = {"on": True}

        def first(ctx):
            count["first"] += 1

        def second(ctx):
            count["second"] += 1
            if fail["on"]:
                raise RuntimeError("forced failure")
        P = core.Processor
        procs = [P("first", 1, [], first, "First", fingerprint=lambda ctx: "fp1"), P("second", 1, ["first"], second, "Second")]
        c, store = self.coordinator(procs)
        self.stage_jobs(c, {"a.mp4": b"AAAA" * 5})
        c.start_processing(); c.join(10)
        job = list(store.jobs.values())[0]
        self.assertEqual(job["state"], "Failed")
        self.assertIn("forced failure", job["error"])
        self.assertTrue(store.source_file(job).exists(), "the staged copy must survive a failure so Retry needs no drive")
        fail["on"] = False
        self.assertTrue(c.retry(job["id"]))
        # a retry clears stages by design (new attempt); a RESTART keeps them: simulate by restoring the stage record
        store.update(job["id"], state="AwaitingResume", stages={"first": {"state": "done", "fingerprint": "fp1"}})
        c.start_processing(); c.join(10)
        self.assertEqual(store.jobs[job["id"]]["state"], "Installed")
        self.assertEqual(count["second"], 2)
        self.assertEqual(count["first"], 1, "an unchanged finished stage must not be redone on resume")

    def test_cancel_terminates_subprocess_discards_job_and_leaves_installed_untouched(self):
        P = core.Processor
        def slow(ctx):
            if "slow" in ctx.job["displayName"]:
                ctx.run_stream(["sleep", "30"], lambda l: None)
        c, store = self.coordinator([P("work", 1, [], slow, "Work")])
        self.stage_jobs(c, {"fast.mp4": b"FFFF" * 3})
        c.start_processing(); c.join(10)
        done = [j for j in store.jobs.values() if j["state"] == "Installed"][0]
        self.stage_jobs(c, {"slow1.mp4": b"SSSS" * 3, "slow2.mp4": b"TTTT" * 3})
        c.start_processing()
        wait_for(lambda: c.active_ctx and c.active_ctx._procs and c.active_ctx._procs[0].poll() is None, 10, "sleep started")
        pid = c.active_ctx._procs[0].pid
        t0 = time.time(); c.cancel(); c.join(15)
        self.assertLess(time.time() - t0, 10)
        self.assertRaises(ProcessLookupError, os.kill, pid, 0)                   # reaped
        states = {j["displayName"]: j["state"] for j in store.jobs.values()}
        self.assertEqual(states["slow1.mp4"], "Cancelled")
        self.assertEqual(states["slow2.mp4"], "Cancelled", "queued jobs are discarded with the batch")
        for j in store.jobs.values():
            if j["state"] == "Cancelled":
                self.assertFalse(store.source_file(j).exists())
        self.assertEqual(store.jobs[done["id"]]["state"], "Installed")

    def test_cancel_is_ignored_once_publishing_has_begun(self):
        P = core.Processor
        def publish(ctx):
            ctx.cancel_allowed = False
            for _ in range(15):
                time.sleep(0.05)
                ctx.check_cancel()
        c, store = self.coordinator([P("publish", 1, [], publish, "Publish", state="Publishing")])
        self.stage_jobs(c, {"a.mp4": b"AAAA" * 3})
        c.start_processing()
        wait_for(lambda: list(store.jobs.values())[0]["state"] == "Publishing", 10, "publishing")
        c.cancel(); c.join(10)
        self.assertEqual(list(store.jobs.values())[0]["state"], "Installed")

    def test_unplug_mid_copy_fails_that_job_cleanly_and_keeps_completed_ones(self):
        files = {"a.mp4": b"AAAA" * 10, "b.mp4": b"BBBB" * 10}
        src = FakeSource(files)
        src.on_chunk = lambda rel, done: setattr(src, "gone", True) if (rel == "b.mp4" and done >= 8) else None
        c, store = self.coordinator([])
        jobs = c.select([entry(n, len(d)) for n, d in files.items()], "fake", "dev1", "Stick")
        c.copy_jobs(src, None, [j["id"] for j in jobs], block=True)
        st = {j["displayName"]: j for j in store.jobs.values()}
        self.assertEqual(st["a.mp4"]["state"], "Staged")
        self.assertTrue(store.source_file(st["a.mp4"]).exists())
        self.assertEqual(st["b.mp4"]["state"], "Failed")
        self.assertIn("removed", st["b.mp4"]["error"])
        self.assertEqual(sorted(p.name for p in store.job_dir(st["b.mp4"]["id"]).iterdir()), [".owned", "job.json"], "no partial file left")

    def test_names_never_collide_with_library_or_other_jobs(self):
        lib = self.tmp / "media"; lib.mkdir()
        (lib / "Forest.mp4").write_bytes(b"x")
        c, store = self.coordinator([], media_dir=lib)
        a = c.select([entry("Forest.mov"), entry("Forest.mkv")], "fake", "d", "S")
        self.assertEqual([j["mediaName"] for j in a], ["Forest_2.mp4", "Forest_3.mp4"])

    def test_exact_duplicate_content_is_skipped_with_a_clear_message(self):
        c, store = self.coordinator([core.Processor("w", 1, [], lambda ctx: ctx.artifacts.update(result={"name": ctx.job["mediaName"]}), "w")])
        self.stage_jobs(c, {"a.mp4": b"SAME" * 5})
        c.start_processing(); c.join(10)
        jobs = self.stage_jobs(c, {"copy_of_a.mp4": b"SAME" * 5})
        j = store.jobs[jobs[0]["id"]]
        self.assertEqual(j["state"], "Cancelled")
        self.assertIn("Already imported", j["error"])

    def test_low_disk_space_is_reported_not_attempted(self):
        c, store = self.coordinator([])
        with mock.patch.object(core, "free_bytes", return_value=1024):
            jobs = self.stage_jobs(c, {"a.mp4": b"AAAA" * 5})
        self.assertEqual(store.jobs[jobs[0]["id"]]["state"], "Failed")
        self.assertIn("free space", store.jobs[jobs[0]["id"]]["error"])


class StoreTests(Tmp):
    def test_records_survive_restart_and_recovery_rules(self):
        s = core.JobStore(self.tmp)
        a = s.create(state="Copying", displayName="a", ext=".mp4")
        (s.job_dir(a["id"]) / "source.mp4.part").write_bytes(b"x")
        b = s.create(state="Processing", displayName="b", ext=".mp4")
        s.source_file(b).write_bytes(b"data")
        c = s.create(state="Installed", displayName="c", ext=".mp4")
        d = s.create(state="Publishing", displayName="d", ext=".mp4")          # staged copy missing -> cannot resume
        s.update(a["id"], state="Copying")
        (s.jobs_dir / "job-garbage").mkdir()
        (s.jobs_dir / "job-garbage" / "job.json").write_text("{not json")
        (s.jobs_dir / "not-ours").mkdir()                                          # no job.json, no .owned
        s2 = core.JobStore(self.tmp)
        self.assertEqual(set(s2.jobs), {a["id"], b["id"], c["id"], d["id"]})
        rep = s2.recover()
        self.assertEqual(s2.jobs[a["id"]]["state"], "Failed")
        self.assertEqual(s2.jobs[b["id"]]["state"], "AwaitingResume")
        self.assertEqual(s2.jobs[c["id"]]["state"], "Installed")
        self.assertEqual(s2.jobs[d["id"]]["state"], "Failed")
        self.assertIn(b["id"], rep["resumable"])
        self.assertIn("job-garbage", rep["orphans"])
        self.assertTrue((s2.jobs_dir / "job-garbage").exists() and (s2.jobs_dir / "not-ours").exists(), "never delete what we do not own")
        self.assertTrue(s2.source_file(s2.jobs[b["id"]]).exists())

    def test_discard_refuses_directories_without_the_ownership_marker(self):
        s = core.JobStore(self.tmp)
        j = s.create(state="Staged", ext=".mp4")
        s.source_file(j).write_bytes(b"x")
        (s.job_dir(j["id"]) / ".owned").unlink()
        s.discard(j["id"])
        self.assertTrue(s.source_file(j).exists())


class SourceTests(Tmp):
    def test_scan_is_bounded_and_ignores_links_hidden_and_non_video(self):
        d = self.tmp / "usb"
        (d / "clips" / "deep" / "deeper" / "deepest").mkdir(parents=True)
        (d / ".Trashes").mkdir()
        (d / "ok.mp4").write_bytes(b"v" * 10)
        (d / "clips" / "b.MOV").write_bytes(b"v" * 10)
        (d / "clips" / "deep" / "c.mkv").write_bytes(b"v" * 10)
        (d / "clips" / "deep" / "deeper" / "d.mp4").write_bytes(b"v" * 10)
        (d / "clips" / "deep" / "deeper" / "deepest" / "too_deep.mp4").write_bytes(b"v" * 10)
        (d / ".hidden.mp4").write_bytes(b"v" * 10)
        (d / "._ok.mp4").write_bytes(b"v" * 10)
        (d / ".Trashes" / "t.mp4").write_bytes(b"v" * 10)
        (d / "notes.txt").write_text("x")
        (d / "empty.mp4").write_bytes(b"")
        outside = self.tmp / "outside.mp4"; outside.write_bytes(b"secret")
        os.symlink(outside, d / "link.mp4")
        os.symlink(self.tmp, d / "linkdir")
        src = sources.DirectorySource(self.tmp)
        dev = [x for x in src.devices() if x.label == "usb"][0]
        rels = [e.rel for e in src.scan(dev)]
        self.assertEqual(rels, ["clips/b.MOV", "clips/deep/c.mkv", "clips/deep/deeper/d.mp4", "ok.mp4"])

    def test_copy_hashes_streams_and_leaves_the_original_untouched(self):
        d = self.tmp / "usb"; d.mkdir()
        data = os.urandom(3 * 1024 * 1024 + 17)
        (d / "a.mp4").write_bytes(data)
        before = (os.stat(d / "a.mp4").st_mtime_ns, sha(d / "a.mp4"))
        src = sources.DirectorySource(self.tmp)
        dev = src.devices()[0]
        seen = []
        digest, n = src.copy(dev, "a.mp4", self.tmp / "out.part", seen.append, threading.Event())
        self.assertEqual((digest, n), (hashlib.sha256(data).hexdigest(), len(data)))
        self.assertGreaterEqual(len(seen), 3)
        self.assertEqual(before, (os.stat(d / "a.mp4").st_mtime_ns, sha(d / "a.mp4")))

    def test_copy_refuses_path_escapes_and_links(self):
        d = self.tmp / "usb"; d.mkdir()
        (self.tmp / "secret.mp4").write_bytes(b"s")
        os.symlink(self.tmp / "secret.mp4", d / "l.mp4")
        src = sources.DirectorySource(self.tmp)
        dev = src.devices()[0]
        for rel in ("../secret.mp4", "l.mp4", "/etc/hosts"):
            with self.assertRaises(OSError):
                src.copy(dev, rel, self.tmp / "o.part", lambda n: None, threading.Event())
        self.assertFalse((self.tmp / "o.part").exists())

    def test_removal_is_detected_by_present(self):
        d = self.tmp / "usb"; d.mkdir()
        src = sources.DirectorySource(self.tmp)
        dev = src.devices()[0]
        self.assertTrue(src.present(dev))
        shutil.rmtree(d)
        self.assertFalse(src.present(dev))
        self.assertEqual(src.devices(), [])

    MOUNTINFO = "\n".join([
        "21 1 8:2 / / rw,relatime shared:1 - ext4 /dev/sda2 rw",
        "22 21 8:1 / /boot rw - vfat /dev/sda1 rw",
        "23 21 0:5 / /run/user/1000 rw - tmpfs tmpfs rw",
        "24 21 0:30 / /home rw - ext4 /dev/sda3 rw",
        "30 21 8:17 / /run/media/rock/ECOPUNK rw,nosuid,nodev - vfat /dev/sdb1 rw",
        "31 21 179:1 / /media/rock/SD\\040CARD rw - exfat /dev/mmcblk1p1 rw",
        "32 21 7:0 / /media/rock/loop rw - ext4 /dev/loop0 rw",
        "33 21 0:40 / /media/rock/share rw - nfs4 server:/x rw",
        "34 21 8:33 / /mnt/data rw - ext4 /dev/sdc1 rw",
    ])

    def test_linux_device_selection_never_includes_system_or_network_mounts(self):
        rows = sources.parse_mountinfo(self.MOUNTINFO)
        got = [r["mount"] for r in sources.pick_linux_devices(rows, "rock")]
        self.assertEqual(got, ["/run/media/rock/ECOPUNK", "/media/rock/SD CARD"])

    def test_lsblk_parsing_and_least_privilege_mount_command(self):
        j = json.dumps({"blockdevices": [
            {"name": "/dev/sda", "path": "/dev/sda", "type": "disk", "rm": "0", "hotplug": "0", "fstype": None, "mountpoint": None,
             "children": [{"name": "/dev/sda1", "path": "/dev/sda1", "type": "part", "rm": "0", "hotplug": "0", "fstype": "ext4", "mountpoint": "/"}]},
            {"name": "/dev/sdb", "path": "/dev/sdb", "type": "disk", "rm": "1", "hotplug": "1", "fstype": None, "mountpoint": None,
             "children": [{"name": "/dev/sdb1", "path": "/dev/sdb1", "type": "part", "rm": "1", "hotplug": "1", "fstype": "vfat", "label": "STICK",
                           "uuid": "AAAA-BBBB", "size": "1000", "mountpoint": None}]}]})
        parts = sources.parse_lsblk(j)
        self.assertEqual([p["path"] for p in parts], ["/dev/sdb1"])
        cmd = sources.udisks_mount_cmd("/dev/sdb1")
        self.assertIn("ro,nosuid,nodev,noexec", cmd)
        self.assertNotIn("sudo", cmd)

    def test_volume_source_reads_a_fixture_mountinfo(self):
        mnt = self.tmp / "run" / "media" / "rock" / "STICK"; mnt.mkdir(parents=True)
        info = self.tmp / "mountinfo"
        info.write_text("30 21 8:17 / %s rw - vfat /dev/sdb1 rw\n31 21 8:1 / / rw - ext4 /dev/sda1 rw\n" % mnt)
        src = sources.VolumeSource(platform="linux", mountinfo=str(info), user="rock", auto_mount=False,
                                   linux_roots=[str(self.tmp / "run" / "media" / "rock")])
        devs = src.devices()
        self.assertEqual([d.label for d in devs], ["STICK"])
        self.assertTrue(devs[0].id.startswith(("uuid:", "mnt:")))


# ------------------------------------------------------------------------------------------------
# the service as a real process
# ------------------------------------------------------------------------------------------------
class Svc:
    def __init__(self, tmp, mode, drives=None, extra=(), env=None, state=None):
        self.state = Path(state or tmp / "state"); self.state.mkdir(exist_ok=True)
        self.drives = drives or (tmp / "drives"); self.drives.mkdir(exist_ok=True)
        self.n = 0
        e = {**os.environ, "INGEST_ASSETS_DIR": str(tmp / "assets"), "INGEST_CACHE_DIR": str(tmp / "cache"), **(env or {})}
        self.proc = subprocess.Popen([sys.executable, SERVICE, "--state-dir", str(self.state), "--mode", mode, "--source-dir", str(self.drives),
                                      "--refresh-seconds", "0.2", "--close-grace", "0.1", *extra],
                                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=e)

    def status(self):
        try:
            return json.loads((self.state / "status.json").read_text())
        except (OSError, ValueError):
            return None

    def wait(self, pred, timeout=30, msg="status"):
        return wait_for(lambda: (lambda s: s if s and pred(s) else None)(self.status()), timeout, msg + " last=%s" % (self.status() or {}).get("state"))

    def cmd(self, name, **kw):
        d = self.state / "cmd"; d.mkdir(exist_ok=True)
        self.n += 1
        tmp = d / ("%06d.tmp" % self.n)
        tmp.write_text(json.dumps({"cmd": name, **kw}))
        os.replace(tmp, d / ("%06d.json" % self.n))

    def stop(self):
        if self.proc.poll() is None:
            self.proc.send_signal(signal.SIGTERM)
            try:
                self.proc.wait(20)
            except subprocess.TimeoutExpired:
                self.proc.kill(); self.proc.wait()


@unittest.skipUnless(shutil.which("ffmpeg") and (REPO / "tools/blob-preset-coverage/blob_preset_coverage").exists()
                     and any((REPO / "sketches/blob-calibration-runner/bin").glob("*")), "needs ffmpeg and the built calibration tools")
class ServiceTests(Tmp):
    def setUp(self):
        super().setUp()
        self.svcs = []
        self.drive = self.tmp / "drives" / "STICK"
        make_video(self.drive / "Alpha Clip.mp4", "testsrc")
        make_video(self.drive / "clips" / "beta.mov", "mandelbrot")
        (self.drive / "readme.txt").write_text("not a video")
        self.src_hashes = {p: sha(p) for p in self.drive.rglob("*") if p.is_file()}

    def tearDown(self):
        for s in self.svcs:
            s.stop()
        super().tearDown()

    def start(self, *a, **k):
        s = Svc(self.tmp, *a, **k)
        self.svcs.append(s)
        return s

    def browse_and_copy(self, svc):
        svc.wait(lambda s: s["devices"], msg="a drive")
        svc.cmd("open", device="dir:STICK")
        st = svc.wait(lambda s: len(s["files"]) == 2, msg="file list")
        self.assertEqual({f["name"] for f in st["files"]}, {"Alpha Clip.mp4", "beta.mov"})
        self.assertTrue(st["totals"]["enough"])
        svc.cmd("select_all")
        svc.wait(lambda s: s["totals"]["selected"] == 2, msg="selection")
        svc.cmd("copy")
        return svc.wait(lambda s: s["state"] == "Staged", 60, "copy finished")

    def test_browse_select_copy_safe_to_remove_and_originals_untouched(self):
        svc = self.start("browse")
        st = self.browse_and_copy(svc)
        self.assertTrue(st["safeToRemove"]["ok"], st["safeToRemove"])
        self.assertEqual([j["state"] for j in st["jobs"]], ["Staged", "Staged"])
        self.assertEqual({p: sha(p) for p in self.drive.rglob("*") if p.is_file()}, self.src_hashes, "source drive must be byte-for-byte unchanged")
        time.sleep(1.0)
        self.assertEqual([j["state"] for j in svc.status()["jobs"]], ["Staged", "Staged"], "browse mode never processes")
        self.assertFalse((self.tmp / "assets").exists())
        self.assertEqual(sorted(len(list(p.glob("source.*"))) for p in (self.tmp / "state" / "import" / "jobs").iterdir()), [1, 1])

    def test_process_mode_normalizes_calibrates_publishes_and_exits_cleanly(self):
        svc = self.start("browse")
        self.browse_and_copy(svc)
        svc.cmd("exit")
        self.assertEqual(svc.proc.wait(20), 0)
        proc = self.start("process", state=self.tmp / "state")
        done = proc.wait(lambda s: s["state"] == "Done", 240, "processing done")
        self.assertEqual({j["state"] for j in done["jobs"]}, {"Installed"}, done["jobs"])
        media = sorted(p.name for p in (self.tmp / "assets" / "media").iterdir())
        self.assertEqual(media, ["Alpha Clip.mp4", "beta.mp4"])
        self.assertTrue((self.tmp / "assets" / "blob" / "blob-detection-profiles.json").exists())
        self.assertTrue((self.tmp / "assets" / "clip-activity" / "clip-activity.json").exists())
        profiles = json.loads((self.tmp / "assets" / "blob" / "blob-detection-profiles.json").read_text())["profiles"]
        self.assertEqual(len(profiles), 2)
        self.assertEqual(len(list((self.tmp / "state" / "import" / "jobs").glob("*/source.*"))), 0, "staged raw copies are dropped after install")
        self.assertEqual({p: sha(p) for p in self.drive.rglob("*") if p.is_file()}, self.src_hashes)
        proc.cmd("exit")
        self.assertEqual(proc.proc.wait(20), 0)
        self.assertFalse((self.tmp / "state" / "import.lock").exists())

    def test_cancel_during_processing_reaps_workers_and_publishes_nothing(self):
        svc = self.start("browse"); self.browse_and_copy(svc); svc.cmd("exit"); svc.proc.wait(20)
        proc = self.start("process")
        proc.wait(lambda s: s["state"] == "Processing" and any(j.get("stage") for j in s["jobs"]), 60, "processing")
        proc.cmd("cancel")
        st = proc.wait(lambda s: all(j["state"] in ("Cancelled", "Installed") for j in s["jobs"]) and s["state"] != "Processing", 60, "cancelled")
        self.assertIn("Cancelled", [j["state"] for j in st["jobs"]])
        self.assertEqual(subprocess.run(["pgrep", "-f", "ingest_media.py"], capture_output=True).stdout.split(), [])
        installed = [j for j in st["jobs"] if j["state"] == "Installed"]
        media = [p.name for p in (self.tmp / "assets" / "media").iterdir()] if (self.tmp / "assets" / "media").exists() else []
        self.assertEqual(len(media), len(installed), "only clips that finished publishing may exist")
        self.assertEqual(len(list((self.tmp / "state" / "import" / "jobs").glob("*/source.*"))), len([j for j in st["jobs"] if j["state"] in ("Staged", "Failed")]))

    def test_kill_during_processing_then_restart_resumes_and_installs(self):
        svc = self.start("browse"); self.browse_and_copy(svc); svc.cmd("exit"); svc.proc.wait(20)
        proc = self.start("process")
        proc.wait(lambda s: s["state"] == "Processing", 60, "processing")
        proc.proc.kill(); proc.proc.wait()
        subprocess.run(["pkill", "-f", "ingest_media.py"])
        time.sleep(0.5)
        for p in (self.tmp / "assets").rglob("*.part"):
            self.fail("a half-written file was left behind: %s" % p)
        proc2 = self.start("process")
        st = proc2.wait(lambda s: s["state"] == "Done", 240, "resumed to done")
        self.assertEqual({j["state"] for j in st["jobs"]}, {"Installed"}, st["jobs"])
        self.assertTrue(st["recovery"]["resumable"], "the interrupted job must have been reported as resumable")
        self.assertEqual(sorted(p.name for p in (self.tmp / "assets" / "media").iterdir()), ["Alpha Clip.mp4", "beta.mp4"])

    def test_second_service_instance_refuses_to_run(self):
        a = self.start("browse")
        a.wait(lambda s: True, msg="up")
        b = self.start("browse", state=self.tmp / "state")
        self.assertEqual(b.proc.wait(20), 3)

    def test_drive_removed_while_browsing_clears_the_list_without_crashing(self):
        svc = self.start("browse")
        svc.wait(lambda s: s["devices"], msg="a drive")
        svc.cmd("open", device="dir:STICK")
        svc.wait(lambda s: len(s["files"]) == 2, msg="files")
        shutil.rmtree(self.drive)
        st = svc.wait(lambda s: not s["devices"] and not s["files"], 10, "list cleared")
        self.assertIn("removed", st["message"])
        self.assertIsNone(svc.proc.poll())


if __name__ == "__main__":
    unittest.main()
