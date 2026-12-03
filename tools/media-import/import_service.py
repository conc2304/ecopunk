#!/usr/bin/env python3
"""Media import service: one process that owns the import job store, the source adapter and the coordinator, and
publishes ONE status record for the admin screen. The runtime talks to it only through two files:

    <state>/status.json        written atomically by this process (the single source of truth)
    <state>/cmd/<seq>.json     written atomically by the runtime, consumed in order and deleted here

    --mode browse    runs next to the experience: lists drives and videos, copies selected files into internal
                     staging and verifies them. It NEVER processes (processing needs the maintenance phase).
    --mode process   runs in the maintenance shell: recovers jobs, processes every staged clip one at a time
                     (normalize, timing sidecar, adaptive Blob calibration, validation, publish) and reports.

Exit codes: 0 ok, 2 bad arguments, 3 another import service holds the lock.
"""
import argparse
import json
import os
import signal
import sys
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import import_core as core  # noqa: E402
import processors  # noqa: E402
import sources  # noqa: E402

SCHEMA = 1


def pid_alive(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


class Service:
    def __init__(self, args, source=None, procs=None):
        self.args = args
        self.state_dir = Path(args.state_dir).expanduser().resolve()
        self.import_dir = self.state_dir / "import"
        self.cmd_dir = self.state_dir / "cmd"
        self.status_path = self.state_dir / "status.json"
        self.lock_path = self.state_dir / "import.lock"
        self.parent_pid = os.getppid()
        self.mutex = threading.RLock()
        self.closing = threading.Event()
        self.last_seq = -1
        self.source = source or self.make_source()
        self.devices = []
        self.device = None              # currently opened Device
        self.entries = []               # sources.Entry for the opened device
        self.probes = {}                # rel -> probe dict (filled by a background thread, cheap)
        self.selected = set()
        self.message = ""
        self.error = None
        self.copy_batch = []            # job ids of the current copy batch
        self.batch_bytes = 0
        self.safe_ok, self.safe_reason = False, "Nothing has been copied yet."
        self.recovery = {"resumable": [], "failed": [], "orphans": []}
        self.session = os.urandom(4).hex()
        self.dirty = threading.Event()
        self._last_write = 0.0
        self.state_dir.mkdir(parents=True, exist_ok=True)
        self.store = core.JobStore(self.import_dir)
        library = Path(args.library_dir).expanduser() if args.pipeline == "trial" and args.library_dir else (
            self.state_dir / "library" if args.pipeline == "trial" else None)
        self.library = library
        media_dir = (library / "media") if library else Path(os.environ.get("INGEST_ASSETS_DIR") or (HERE.parent.parent / "assets" / "local")) / "media"
        self.coord = core.Coordinator(self.store, procs or processors.default_processors(), library=library, media_dir=media_dir,
                                      on_change=self.dirty.set)
        self.coord.processing_enabled = args.mode == "process"

    def make_source(self):
        if self.args.source_dir:
            return sources.DirectorySource(self.args.source_dir)
        return sources.VolumeSource()

    # ---- lock / lifecycle ---------------------------------------------------------------------
    def acquire_lock(self):
        try:
            other = int(self.lock_path.read_text().strip())
            if other != os.getpid() and pid_alive(other):
                return False
        except (OSError, ValueError):
            pass
        self.lock_path.write_text(str(os.getpid()))
        return True

    def release_lock(self):
        try:
            if int(self.lock_path.read_text().strip()) == os.getpid():
                self.lock_path.unlink()
        except (OSError, ValueError):
            pass

    # ---- device scan --------------------------------------------------------------------------
    def refresh_devices(self):
        try:
            devs = self.source.devices()
        except Exception as e:          # a hung/odd mount must never take the service down
            devs, self.message = [], "Could not list drives: %s" % e
        with self.mutex:
            self.devices = devs
            if self.device and not any(d.id == self.device.id for d in devs):
                gone = self.device.label
                self.device, self.entries, self.selected = None, [], set()
                busy = any(j["state"] in ("Selected", "Copying") for j in self.store.jobs.values())
                self.message = "%s was removed%s." % (gone, " during the copy" if busy else "")
            elif self.device is None and len(devs) == 1 and self.args.mode == "browse":
                pass                    # the operator opens it explicitly; never auto-import
        self.dirty.set()

    def open_device(self, dev_id):
        with self.mutex:
            dev = next((d for d in self.devices if d.id == dev_id), None)
            if not dev:
                self.message = "That drive is no longer connected."
                return
            self.device, self.selected, self.probes = dev, set(), {}
            self.message = "Looking for videos on %s ..." % dev.label
        threading.Thread(target=self._scan, args=(dev,), daemon=True).start()
        self.dirty.set()

    def _scan(self, dev):
        try:
            entries = self.source.scan(dev)
        except Exception as e:
            entries, err = [], str(e)
        else:
            err = None
        with self.mutex:
            if self.device is not dev:
                return
            self.entries = entries
            self.message = err or ("%d video%s on %s." % (len(entries), "" if len(entries) == 1 else "s", dev.label) if entries
                                   else "No videos found on %s." % dev.label)
        self.dirty.set()
        self._probe_entries(dev, entries[:60])

    def _probe_entries(self, dev, entries):
        """Cheap, bounded metadata for the picker (size/duration/format). ffprobe reads the header only."""
        import subprocess
        for e in entries:
            with self.mutex:
                if self.device is not dev:
                    return
            try:
                p = os.path.join(dev.mount, e.rel)
                r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                                    "stream=codec_name,width,height:format=duration", "-of", "json", p],
                                   capture_output=True, text=True, timeout=15, stdin=subprocess.DEVNULL)
                j = json.loads(r.stdout or "{}")
                s = (j.get("streams") or [{}])[0]
                if s.get("width"):
                    self.probes[e.rel] = {"w": s["width"], "h": s["height"], "codec": s.get("codec_name"),
                                          "dur": float((j.get("format") or {}).get("duration") or 0)}
                else:
                    self.probes[e.rel] = {"bad": True}
            except Exception:
                self.probes[e.rel] = {"bad": True}
            self.dirty.set()

    # ---- commands -----------------------------------------------------------------------------
    def handle(self, c):
        cmd = c.get("cmd")
        busy = self.coord.busy()
        if cmd == "refresh":
            threading.Thread(target=self._refresh_with_mount, daemon=True).start()
        elif cmd == "open":
            self.open_device(c.get("device"))
        elif cmd == "toggle" and not busy:
            with self.mutex:
                rel = c.get("file")
                if any(e.rel == rel for e in self.entries):
                    self.selected ^= {rel}
        elif cmd == "select_all" and not busy:
            with self.mutex:
                self.selected = {e.rel for e in self.entries}
        elif cmd == "select_none" and not busy:
            with self.mutex:
                self.selected = set()
        elif cmd == "copy" and not busy:
            self.start_copy()
        elif cmd == "cancel":
            self.coord.cancel()
            self.message = "Cancelling..."
        elif cmd == "retry":
            if self.coord.retry(c.get("job")) and self.args.mode == "process":
                self.coord.start_processing()
        elif cmd == "eject":
            self.eject()
        elif cmd == "exit":
            if busy:
                self.message = "Work is still in progress - keep going or cancel it first."
            else:
                self.closing.set()
        elif cmd == "cancel_exit":
            self.coord.cancel()
            self.closing.set()
        self.dirty.set()

    def _refresh_with_mount(self):
        if hasattr(self.source, "mount_pending"):
            try:
                for m in self.source.mount_pending():
                    self.message = m
            except Exception as e:
                self.message = "Mounting failed: %s" % e
        self.refresh_devices()

    def eject(self):
        with self.mutex:
            dev = self.device
        if not dev or not self.safe_ok:
            self.message = "Not safe to eject yet."
            return
        ok, msg = self.source.eject(dev)
        self.message = ("Ejected. You can remove the drive." if ok else "Could not eject (%s). It is still safe to pull the drive." % msg)

    def start_copy(self):
        with self.mutex:
            dev = self.device
            chosen = [e for e in self.entries if e.rel in self.selected]
            if not dev or not chosen:
                self.message = "Select at least one video first."
                return
            need = self.coord.required_bytes([e.size for e in chosen])
            if core.free_bytes(self.store.root) < need["copyBytes"] + core.SPACE_MARGIN:
                self.message = "Not enough free space for the selected videos."
                return
            jobs = self.coord.select([e.public() for e in chosen], self.source.kind, dev.id, dev.label)
            self.copy_batch = [j["id"] for j in jobs]
            self.batch_bytes = sum(j["size"] for j in jobs)
            self.safe_ok, self.safe_reason = False, "Copying - keep the drive connected."
            self.selected = set()
        self.coord.copy_jobs(self.source, dev, self.copy_batch)
        self.message = "Copying %d video%s ..." % (len(jobs), "" if len(jobs) == 1 else "s")
        threading.Thread(target=self._after_copy, daemon=True).start()

    def _after_copy(self):
        t = self.coord.copier
        if t:
            t.join()
        try:
            os.sync()
        except (AttributeError, OSError):
            pass
        with self.mutex:
            states = [self.store.jobs[j]["state"] for j in self.copy_batch]
            ok = sum(1 for s in states if s == "Staged")
            failed = sum(1 for s in states if s == "Failed")
            skipped = sum(1 for s in states if s == "Cancelled")
            if ok:
                self.safe_ok = True
                self.safe_reason = "%d clip%s copied and verified. Nothing is reading the drive." % (ok, "" if ok == 1 else "s")
                self.message = "%d copied and verified%s%s." % (ok, ", %d failed" % failed if failed else "", ", %d skipped" % skipped if skipped else "")
            elif failed:
                self.safe_ok, self.safe_reason = True, "Nothing is being read from the drive."
                self.message = "The copy failed. See the list for details."
            else:
                self.safe_ok, self.safe_reason = True, "Nothing is being read from the drive."
                self.message = "Nothing was copied."
        self.dirty.set()

    # ---- status -------------------------------------------------------------------------------
    def snapshot(self):
        with self.mutex:
            jobs = self.coord.jobs_snapshot()
            free = core.free_bytes(self.state_dir)
            chosen = [e for e in self.entries if e.rel in self.selected]
            req = self.coord.required_bytes([e.size for e in chosen])
            led = self.store.ledger()
            busy_copy = bool(self.coord.copier and self.coord.copier.is_alive())
            staged = [j for j in jobs if j["state"] in ("Staged", "AwaitingResume")]
            if busy_copy:
                state = "Copying"
            elif self.coord.worker and self.coord.worker.is_alive():
                state = "Processing"
            elif self.args.mode == "process":
                state = "Done" if jobs and not staged else ("Idle" if not jobs else "Staged")
            else:
                state = "Staged" if staged and self.copy_batch else "Idle"
            if self.closing.is_set():
                state = "Closed"
            files = []
            for e in self.entries:
                row = {"id": e.rel, "name": e.name, "size": e.size, "selected": e.rel in self.selected}
                p = self.probes.get(e.rel)
                if p:
                    row["probe"] = p
                if any(j.get("displayName") == e.name and j.get("size") == e.size and j["state"] not in ("Failed", "Cancelled") for j in self.store.jobs.values()):
                    row["note"] = "already staged or installed"
                files.append(row)
            batch = [j for j in jobs if j["id"] in self.copy_batch]
            return {
                "schema": SCHEMA, "sessionId": self.session, "pid": os.getpid(), "phase": self.args.mode, "state": state,
                "message": self.message, "error": self.error, "updatedAt": time.time(),
                "devices": [d.public() for d in self.devices], "device": self.device.id if self.device else None,
                "files": files,
                "totals": {"selected": len(chosen), "copyBytes": req["copyBytes"], "footprintBytes": req["footprintBytes"],
                           "freeBytes": free, "enough": free >= req["copyBytes"] + core.SPACE_MARGIN},
                "jobs": jobs,
                "batch": {"jobs": len(batch), "bytesTotal": self.batch_bytes,
                          "bytesCopied": sum((self.store.jobs[j["id"]].get("bytesCopied") or 0) for j in batch)},
                "safeToRemove": {"ok": self.safe_ok, "reason": self.safe_reason},
                "stagedCount": len(staged), "recovery": self.recovery,
            }

    def write_status(self, force=False):
        now = time.monotonic()
        if not force and now - self._last_write < 0.2:
            return
        self._last_write = now
        try:
            core.atomic_write_json(self.status_path, self.snapshot())
        except OSError:
            pass

    def drain_commands(self):
        try:
            names = sorted(os.listdir(self.cmd_dir))
        except OSError:
            return
        for n in names:
            p = self.cmd_dir / n
            if not n.endswith(".json"):
                continue
            try:
                c = json.loads(p.read_text())
            except (OSError, ValueError):
                c = {}
            try:
                p.unlink()
            except OSError:
                pass
            self.handle(c)

    # ---- main loop ----------------------------------------------------------------------------
    def run(self):
        if not self.acquire_lock():
            print("another import service is running", file=sys.stderr)
            return 3
        signal.signal(signal.SIGTERM, lambda *_: (self.coord.cancel(), self.closing.set()))
        signal.signal(signal.SIGINT, lambda *_: (self.coord.cancel(), self.closing.set()))
        try:
            self.cmd_dir.mkdir(exist_ok=True)
            for old in self.cmd_dir.glob("*.json"):
                old.unlink()
            self.recovery = self.store.recover()
            self.refresh_devices()
            self.write_status(force=True)
            if self.args.mode == "process":
                self.coord.start_processing()
            last_refresh = time.monotonic()
            while not self.closing.is_set():
                if self.args.exit_with_parent and os.getppid() != self.parent_pid:
                    self.coord.cancel()
                    break
                self.drain_commands()
                if self.args.mode == "browse" and time.monotonic() - last_refresh > self.args.refresh_seconds:
                    last_refresh = time.monotonic()
                    threading.Thread(target=self.refresh_devices, daemon=True).start()
                if self.args.mode == "process" and not self.coord.busy():
                    self.coord.start_processing()      # picks up a retried job
                self.write_status()
                self.dirty.wait(0.2)
                self.dirty.clear()
            self.coord.cancel()
            self.coord.join(30)
            self.write_status(force=True)              # state "Closed"
            time.sleep(self.args.close_grace)
        finally:
            self.release_lock()
        return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--state-dir", required=True)
    ap.add_argument("--mode", choices=["browse", "process"], default="browse")
    ap.add_argument("--pipeline", choices=["publish", "trial"], default="publish",
                    help="process mode: publish into assets/shared, or trial into --library-dir (never assets)")
    ap.add_argument("--library-dir")
    ap.add_argument("--source-dir", help="development/CI: treat sub-directories of this folder as drives")
    ap.add_argument("--refresh-seconds", type=float, default=2.0)
    ap.add_argument("--close-grace", type=float, default=0.5)
    ap.add_argument("--exit-with-parent", action="store_true")
    args = ap.parse_args(argv)
    # Same rule as the portal: publishing on the device writes assets/local, never the deployed assets/shared.
    os.environ.setdefault("INGEST_ASSETS_DIR", str(HERE.parent.parent / "assets" / "local"))
    return Service(args).run()


if __name__ == "__main__":
    sys.exit(main())
