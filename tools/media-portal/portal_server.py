#!/usr/bin/env python3
"""Ecopunk media upload portal (Phase 1): an on-demand, LAN-only upload service run as its own process.

    python3 tools/media-portal/portal_server.py --state-dir ~/.ecopunk-portal [--port 8765]

Started by the runtime (Admin -> Media Management -> Upload Media) and stopped when the operator exits.
It is a separate process on purpose: the listener, the upload and the worker can be killed together and
nothing outlives cancellation inside the runtime. Python standard library only.

Files in --state-dir (all written atomically by this process unless noted):
    portal.lock        pid of the running portal; a second launch refuses while it is alive
    status.json        THE job record. The web page (GET /api/status) and the runtime tab show this same
                       record, so they can never disagree. Holds the QR module matrix too.
    command            written by the RUNTIME (not by this process): "cancel", "close" or "cancel_close"
    staging/job-*      uploads and work in progress. Job-owned, deleted on cancel, error, or recovery
    staged/job-*       finished-with-Phase-1 uploads (source + manifest) waiting for processing; kept

--pipeline off (default): stops at "Staged": the source is probed and kept privately, NOT normalized,
calibrated or published, and the job is never reported Ready/Installed. Nothing writes to assets/shared.
--pipeline trial: runs tools/ingest/ingest_media.py (normalize, activity, Blob calibration, package check,
publish) into --library-dir; ends "Processed". Nothing writes to assets/shared.
--pipeline publish: same, into assets/shared; ends "Installed" (the runtime loads clips at startup, so a
restart is still needed before it plays).
"""
import argparse
import hashlib
import hmac
import http.server
import json
import os
import re
import secrets
import select
import shutil
import signal
import socket
import socketserver
import subprocess
import sys
import threading
import time
import unicodedata
import urllib.parse
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import qr as qrmod  # noqa: E402

SCHEMA = 1
ALLOWED_EXT = {".mp4", ".mov", ".m4v", ".mkv", ".webm", ".avi"}
CHUNK = 1 << 20
STALL_SECONDS = 30   # no bytes for this long = the sender is gone
SPACE_MARGIN = 512 * 1024 * 1024   # always leave this much free (rollback margin)
SPACE_FACTOR = 3                   # source + normalized output + scratch
BUSY_STATES = {"Uploading", "Preparing", "Calibrating", "Installing", "Cancelling"}
EXIT_CODES = {"ok": 0, "bind": 2, "already_running": 3, "no_network": 4}


# --------------------------------------------------------------------------------------------------
# helpers
# --------------------------------------------------------------------------------------------------
def atomic_write_json(path, obj):
    path = Path(path)
    tmp = path.with_name(path.name + ".tmp-%d" % os.getpid())
    with open(tmp, "w") as f:
        json.dump(obj, f, separators=(",", ":"))
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)


def sanitize_filename(raw):
    """Display/stem name for a client-supplied name. Never used as a path: files are stored as
    source<ext> inside a job directory. Returns (clean_name, ext) or raises ValueError."""
    name = urllib.parse.unquote(raw or "")
    name = name.replace("\\", "/").split("/")[-1]            # basename only
    name = unicodedata.normalize("NFKC", name)
    name = "".join(ch for ch in name if ch.isprintable())
    stem, ext = os.path.splitext(name)
    ext = ext.lower()
    if ext not in ALLOWED_EXT:
        raise ValueError("unsupported file type %r (allowed: %s)" % (ext or "none", ", ".join(sorted(ALLOWED_EXT))))
    stem = re.sub(r"[^A-Za-z0-9._ -]+", "_", stem).strip(" ._-")
    stem = re.sub(r"[_ ]{2,}", "_", stem)[:80]
    if not stem:
        stem = "upload"
    return stem + ext, ext


def lan_ip():
    """Primary outbound IPv4 (no packet is sent), or None when there is no usable network."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("10.255.255.255", 1))
        ip = s.getsockname()[0]
    except OSError:
        ip = None
    finally:
        s.close()
    return None if (not ip or ip.startswith("127.") or ip == "0.0.0.0") else ip


def pid_alive(pid):
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


def free_bytes(path):
    st = os.statvfs(path)
    return st.f_bavail * st.f_frsize


# --------------------------------------------------------------------------------------------------
# processor registry (small explicit DAG)
# --------------------------------------------------------------------------------------------------
class Processor:
    def __init__(self, pid, version, deps, run, label):
        self.id, self.version, self.deps, self.run, self.label = pid, version, tuple(deps), run, label


def topo_order(processors):
    by_id = {p.id: p for p in processors}
    for p in processors:
        for d in p.deps:
            if d not in by_id:
                raise ValueError("processor %r depends on missing %r" % (p.id, d))
    out, state = [], {}

    def visit(pid):
        if state.get(pid) == 2:
            return
        if state.get(pid) == 1:
            raise ValueError("processor cycle through %r" % pid)
        state[pid] = 1
        for d in by_id[pid].deps:
            visit(d)
        state[pid] = 2
        out.append(by_id[pid])

    for p in processors:
        visit(p.id)
    return out


class Cancelled(Exception):
    pass


_KEEP = object()


class JobContext:
    def __init__(self, job_dir, cancel_event, set_progress, set_stage=None):
        self.job_dir, self.cancel, self.set_progress = Path(job_dir), cancel_event, set_progress
        self.set_stage = set_stage or (lambda *a, **k: None)   # (state, stage_id, label, index, count)
        self.artifacts = {}
        self._procs = []

    def check_cancel(self):
        if self.cancel.is_set():
            raise Cancelled()

    def run_cmd(self, args, timeout=300):
        """Run a subprocess that is terminated (and waited for) on cancel. Returns (rc, stdout)."""
        proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                                start_new_session=True)
        self._procs.append(proc)
        out = {}

        def drain():
            out["o"], out["e"] = proc.communicate()

        t = threading.Thread(target=drain, daemon=True)
        t.start()
        deadline = time.time() + timeout
        while t.is_alive():
            t.join(0.1)
            if self.cancel.is_set() or time.time() > deadline:
                self.kill_all()
                t.join(5)
                if self.cancel.is_set():
                    raise Cancelled()
                raise RuntimeError("%s timed out" % args[0])
        return proc.returncode, out.get("o", ""), out.get("e", "")

    def run_stream(self, args, on_line, timeout=3600):
        """Like run_cmd but hands each output line to on_line as it arrives (stdout+stderr merged, own process
        group, terminated and waited for on cancel). Returns (returncode, last_lines)."""
        proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                bufsize=1, start_new_session=True)
        self._procs.append(proc)
        tail = []

        def pump():
            for line in proc.stdout:
                line = line.rstrip("\n")
                if line.strip():
                    tail.append(line)
                    del tail[:-40]
                on_line(line)

        t = threading.Thread(target=pump, daemon=True)
        t.start()
        deadline = time.time() + timeout
        while proc.poll() is None:
            time.sleep(0.1)
            if self.cancel.is_set() or time.time() > deadline:
                self.kill_all()
                t.join(5)
                if self.cancel.is_set():
                    raise Cancelled()
                raise RuntimeError("%s timed out" % Path(args[1] if len(args) > 1 else args[0]).name)
        t.join(5)
        return proc.returncode, tail

    def kill_all(self):
        for p in self._procs:
            if p.poll() is None:
                try:
                    os.killpg(p.pid, signal.SIGTERM)
                except OSError:
                    pass
        for p in self._procs:
            try:
                p.wait(timeout=3)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(p.pid, signal.SIGKILL)
                except OSError:
                    pass
                p.wait()


def proc_source_probe(ctx):
    src = ctx.artifacts["source"]
    rc, out, err = ctx.run_cmd(["ffprobe", "-v", "error", "-print_format", "json", "-show_format", "-show_streams", str(src)], timeout=60)
    if rc != 0:
        raise RuntimeError("not a readable video (ffprobe: %s)" % (err.strip().splitlines() or ["failed"])[-1][:160])
    info = json.loads(out)
    vs = [s for s in info.get("streams", []) if s.get("codec_type") == "video"]
    if not vs:
        raise RuntimeError("the file has no video stream")
    v = vs[0]
    fmt = info.get("format", {})
    num, _, den = (v.get("avg_frame_rate") or "0/1").partition("/")
    fps = float(num) / float(den) if den and float(den) else 0.0
    ctx.artifacts["probe"] = {
        "codec": v.get("codec_name"), "width": v.get("width"), "height": v.get("height"), "fps": round(fps, 3),
        "durationSec": round(float(fmt.get("duration") or v.get("duration") or 0), 3),
        "container": fmt.get("format_name"), "pixFmt": v.get("pix_fmt"),
    }
    if not ctx.artifacts["probe"]["width"] or not ctx.artifacts["probe"]["durationSec"]:
        raise RuntimeError("the video reports no size or duration")


INGEST_SCRIPT = HERE.parent / "ingest" / "ingest_media.py"
# ingest_media.py step id -> (portal state shown, label). Everything heavy is one cancellable subprocess.
INGEST_STAGES = {
    "source-probe": ("Preparing", "Reading the video"), "video-normalize": ("Preparing", "Converting for playback"),
    "source-hash": ("Preparing", "Fingerprinting"), "activity-sidecar": ("Preparing", "Measuring motion"),
    "blob-calibrate": ("Calibrating", "Tuning blob detection"), "package-integrity-check": ("Installing", "Verifying the package"),
    "atomic-publish": ("Installing", "Publishing"),
}
INGEST_STEPS = len(INGEST_STAGES)


def proc_ingest(ctx):
    """Normalize -> activity sidecar -> Blob calibration -> package check -> publish, by running the repo's one
    ingest tool. ctx.artifacts: name, library (None = real assets/shared). Result goes in artifacts['ingest']."""
    cmd = [sys.executable, str(INGEST_SCRIPT), str(ctx.artifacts["source"]), "--name", ctx.artifacts["publish_name"], "--machine"]
    if ctx.artifacts.get("library"):
        cmd += ["--stage-dir", str(ctx.artifacts["library"])]
    result = {}

    def on_line(line):
        m = re.match(r"@@STAGE (\d+) (\d+) (\S+)", line)
        if m:
            idx, n, sid = int(m.group(1)), int(m.group(2)), m.group(3)
            state, label = INGEST_STAGES.get(sid, ("Preparing", sid))
            ctx.set_stage(state, sid, label, idx, n)
        elif line.startswith("@@RESULT "):
            try:
                result.update(json.loads(line[9:]))
            except ValueError:
                pass

    rc, tail = ctx.run_stream(cmd, on_line)
    if rc != 0:
        reason = [l.strip() for l in tail if l.strip() and not l.startswith("@@") and not l.startswith("[")]
        raise RuntimeError(reason[-1][:240] if reason else "processing failed (exit %d)" % rc)
    if not result:
        raise RuntimeError("processing ended without a result")
    ctx.artifacts["ingest"] = result


def default_processors(pipeline="off"):
    """pipeline off  : Phase 1 (probe, then Staged).
    pipeline trial/publish: also run the ingest tool; trial writes into a private library, publish into assets/shared."""
    procs = [Processor("source-probe", 1, [], proc_source_probe, "Checking video")]
    if pipeline in ("trial", "publish"):
        procs.append(Processor("ingest", 1, ["source-probe"], proc_ingest, "Processing"))
    return procs


# --------------------------------------------------------------------------------------------------
# the portal
# --------------------------------------------------------------------------------------------------
class Portal:
    def __init__(self, args):
        self.args = args
        self.state_dir = Path(args.state_dir).expanduser().resolve()
        self.staging = self.state_dir / "staging"
        self.staged = self.state_dir / "staged"
        self.library = Path(args.library_dir).expanduser().resolve() if getattr(args, 'library_dir', None) else self.state_dir / "library"
        self.lock_path = self.state_dir / "portal.lock"
        self.status_path = self.state_dir / "status.json"
        self.command_path = self.state_dir / "command"
        self.token = args.token or secrets.token_urlsafe(16)
        self.session_id = secrets.token_hex(4)
        self.parent_pid = os.getppid()   # captured at process start, so a parent that dies during startup is still noticed
        self.mutex = threading.RLock()
        self.cancel_event = threading.Event()
        self.closing = threading.Event()
        self.processors = topo_order(args.processors or default_processors(getattr(args, 'pipeline', 'off')))
        self.pipeline = getattr(args, 'pipeline', 'off')
        self.rec = {
            "schema": SCHEMA, "sessionId": self.session_id, "pid": os.getpid(), "state": "Starting", "message": "Starting portal...",
            "url": None, "qr": None, "error": None, "recoveryHint": None, "updatedAt": time.time(),
            "job": None, "limits": {}, "lastClientSeen": None,
        }
        self.httpd = None
        self._last_write = 0.0
        self.job_thread = None
        self.active_ctx = None

    # ---- record ----
    def set(self, **kw):
        """Update the record. job=None clears the job; job={...} merges into it; omit to leave it."""
        with self.mutex:
            job = kw.pop("job", _KEEP)
            self.rec.update(kw)
            if job is None:
                self.rec["job"] = None
            elif job is not _KEEP:
                self.rec["job"] = {**(self.rec["job"] or {}), **job}
            self.rec["updatedAt"] = time.time()
            self._write(force=True)

    def progress(self, **job_kw):
        """Throttled in-job update (upload bytes)."""
        with self.mutex:
            self.rec["job"] = {**(self.rec["job"] or {}), **job_kw}
            self.rec["updatedAt"] = time.time()
            self._write(force=False)

    def _write(self, force):
        now = time.monotonic()
        if not force and now - self._last_write < 0.25:
            return
        self._last_write = now
        try:
            atomic_write_json(self.status_path, self.public_record())
        except OSError:
            pass

    def public_record(self):
        r = dict(self.rec)
        r["limits"] = dict(self.rec["limits"])
        return r

    # ---- lifecycle ----
    def start(self):
        self.state_dir.mkdir(parents=True, exist_ok=True)
        self.staging.mkdir(exist_ok=True)
        self.staged.mkdir(exist_ok=True)
        if not self._acquire_lock():
            print("portal already running (pid in %s)" % self.lock_path, file=sys.stderr)
            return EXIT_CODES["already_running"]
        try:
            self.set(state="Starting")
            self.set(state="Recovering", message="Cleaning up leftovers from a previous session...")
            self.recover()
            ip = self.args.host_ip or lan_ip()
            if not ip:
                self.set(state="Error", error="no_network", message="No network connection found. Connect this device to Wi-Fi or Ethernet.",
                         recoveryHint="Connect to a network, then open Upload Media again.")
                time.sleep(0.3)
                self._release()
                return EXIT_CODES["no_network"]
            try:
                self.httpd = PortalHTTPServer((self.args.bind, self.args.port), make_handler(self))
            except OSError as e:
                self.set(state="Error", error="bind_failed", message="Port %d is not available (%s)." % (self.args.port, e.strerror),
                         recoveryHint="Close whatever uses the port or choose another with --port.")
                self._release()
                return EXIT_CODES["bind"]
            self.httpd.daemon_threads = True
            port = self.httpd.server_address[1]
            threading.Thread(target=self.httpd.serve_forever, kwargs={"poll_interval": 0.2}, daemon=True).start()
            url = "http://%s:%d/?t=%s" % (ip, port, self.token)
            if not self._verify_listening(port):
                self.set(state="Error", error="not_ready", message="The upload server did not answer; it was stopped.")
                self.httpd.shutdown()
                self._release()
                return 2
            free = free_bytes(self.state_dir)
            cap = max(0, min(self.args.max_bytes, (free - SPACE_MARGIN) // SPACE_FACTOR))
            self.set(state="Ready", message="Scan the code or open the address on a device on the same network.", url=url,
                     qr=qrmod.to_rows(qrmod.encode(url)), limits={"maxBytes": cap, "freeBytes": free, "allowedExt": sorted(ALLOWED_EXT)})
            signal.signal(signal.SIGTERM, lambda *_: self.request_close(force=True))
            signal.signal(signal.SIGINT, lambda *_: self.request_close(force=True))
            threading.Thread(target=self._command_loop, daemon=True).start()
            self._wait_closed()
            return 0
        finally:
            self._release()

    def _verify_listening(self, port):
        for _ in range(20):
            try:
                with urllib.request.urlopen("http://127.0.0.1:%d/healthz" % port, timeout=1) as r:
                    if r.status == 200 and r.read().strip() == b"ok":
                        return True
            except OSError:
                time.sleep(0.1)
        return False

    def _acquire_lock(self):
        for _ in range(2):
            try:
                fd = os.open(self.lock_path, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
                os.write(fd, str(os.getpid()).encode())
                os.close(fd)
                return True
            except FileExistsError:
                try:
                    pid = int(self.lock_path.read_text().strip() or 0)
                except (ValueError, OSError):
                    pid = 0
                if pid and pid != os.getpid() and pid_alive(pid):
                    return False
                try:
                    self.lock_path.unlink()          # stale lock from a crashed session
                except FileNotFoundError:
                    pass
        return False

    def _release(self):
        try:
            if self.lock_path.exists() and self.lock_path.read_text().strip() == str(os.getpid()):
                self.lock_path.unlink()
        except OSError:
            pass

    def recover(self):
        """Delete job-owned leftovers only: staging/job-* directories. Never touches staged/ or any media root."""
        for d in self.staging.glob("job-*"):
            if d.is_dir() and d.parent == self.staging:
                shutil.rmtree(d, ignore_errors=True)
        for f in self.state_dir.glob("status.json.tmp-*"):
            try:
                f.unlink()
            except OSError:
                pass

    # ---- control ----
    def _command_loop(self):
        while not self.closing.is_set():
            if self.args.exit_with_parent and os.getppid() != self.parent_pid:
                # The runtime that started us is gone (crash/kill): never leave a listener behind.
                threading.Thread(target=self.request_close, kwargs={"force": True}, daemon=True).start()
                time.sleep(0.5)
                continue
            try:
                cmd = self.command_path.read_text().strip()
            except OSError:
                cmd = ""
            if cmd:
                try:
                    self.command_path.unlink()
                except OSError:
                    pass
                self.handle_command(cmd)
            time.sleep(0.2)

    def handle_command(self, cmd):
        if cmd == "cancel":
            self.request_cancel()
        elif cmd == "close":
            self.request_close(force=False)
        elif cmd == "cancel_close":
            self.request_close(force=True)

    def is_busy(self):
        return self.rec["state"] in BUSY_STATES

    def request_cancel(self):
        with self.mutex:
            if not self.is_busy():
                return False
            self.cancel_event.set()
            self.set(state="Cancelling", message="Cancelling - stopping work and removing the unfinished upload...")
            if self.active_ctx:
                threading.Thread(target=self.active_ctx.kill_all, daemon=True).start()
        return True

    def request_close(self, force):
        """Normal close refuses while work is in progress; force cancels first. Returns 'closing'|'busy'."""
        with self.mutex:
            if self.closing.is_set():
                return "closing"
            if self.is_busy() and not force:
                self.rec["message"] = "Work is still in progress - keep processing or cancel it first."
                self._write(force=True)
                return "busy"
        if force and self.is_busy():
            self.request_cancel()
            deadline = time.time() + 15
            while self.is_busy() and time.time() < deadline:
                time.sleep(0.05)
        self.closing.set()
        return "closing"

    def _wait_closed(self):
        self.closing.wait()
        # Announce, give connected browsers time to read the final state, then stop the listener.
        self.set(state="Closed", message="The upload session is closed.")
        time.sleep(self.args.close_grace)
        if self.job_thread and self.job_thread.is_alive():
            self.job_thread.join(5)
        self.httpd.shutdown()
        self.httpd.server_close()
        self.set(state="Closed")

    # ---- upload / jobs ----
    def begin_upload(self, raw_name, length):
        """Validate and reserve the single job slot. Returns (job_id, job_dir, clean_name, ext) or raises
        PortalError(status, message)."""
        with self.mutex:
            if self.rec["state"] not in ("Ready", "Connected", "Staged", "Processed", "Installed", "Error", "Cancelled"):
                raise PortalError(409, "A job is already running.")
            try:
                clean, ext = sanitize_filename(raw_name)
            except ValueError as e:
                raise PortalError(400, str(e))
            cap = max(0, min(self.args.max_bytes, (free_bytes(self.state_dir) - SPACE_MARGIN) // SPACE_FACTOR))
            self.rec["limits"]["maxBytes"] = cap
            if length <= 0:
                raise PortalError(411, "The browser did not send a file size.")
            if length > cap:
                raise PortalError(413, "File too large for the free space on this device (limit %.1f MB)." % (cap / 1e6))
            if self.pipeline in ("trial", "publish"):
                # a clip's file name is its catalog key; refuse a clash now, not after minutes of processing
                if (self.media_dir() / (os.path.splitext(clean)[0] + ".mp4")).exists():
                    raise PortalError(409, "A clip named %s already exists. Rename the file and upload again." % (os.path.splitext(clean)[0] + ".mp4"))
            job_id = "job-" + secrets.token_hex(4)
            job_dir = self.staging / job_id
            job_dir.mkdir()
            self.cancel_event.clear()
            self.set(state="Uploading", message="Receiving %s..." % clean, error=None, recoveryHint=None,
                     job={"id": job_id, "mediaName": clean, "bytesReceived": 0, "bytesTotal": length, "stage": "upload",
                          "stageLabel": "Uploading", "stageIndex": 1, "stageCount": 1 + self.step_count(), "progress": 0.0})
            return job_id, job_dir, clean, ext

    def receive(self, rfile, conn, job_id, job_dir, ext, length):
        """Stream the body to disk. Returns True when the whole file arrived. Waits on the socket in short
        slices so a cancel/close is honoured even when the sender has gone quiet (rfile is unbuffered, so
        select() on the socket is accurate)."""
        part = job_dir / "upload.part"
        got = 0
        h = hashlib.sha256()
        last_data = time.monotonic()
        with open(part, "wb") as f:
            while got < length:
                if self.cancel_event.is_set() or self.closing.is_set():
                    return False
                if not select.select([conn], [], [], 0.25)[0]:
                    if time.monotonic() - last_data > STALL_SECONDS:
                        return False                     # sender vanished: reported as interrupted
                    continue
                chunk = rfile.read(min(CHUNK, length - got))
                last_data = time.monotonic()
                if not chunk:
                    break
                f.write(chunk)
                h.update(chunk)
                got += len(chunk)
                self.progress(bytesReceived=got, progress=got / length)
            f.flush()
            os.fsync(f.fileno())
        if got != length:
            return False
        os.replace(part, job_dir / ("source" + ext))
        self.rec["job"]["sha256"] = h.hexdigest()
        return True

    def abort_job(self, job_id, job_dir, state, message, error=None, hint=None):
        """Remove ONLY this job's staging directory, then publish the terminal state."""
        if job_dir.parent == self.staging:
            shutil.rmtree(job_dir, ignore_errors=True)
        self.cancel_event.clear()
        self.set(state=state, message=message, error=error, recoveryHint=hint,
                 job=None if state == "Cancelled" else {"failed": True})

    def defers_calibration(self):
        """Mirrors ingest_media.py: publishing into the device-local tree (assets/local) skips Blob calibration; the
        runtime calibrates the clip while it plays. One stage fewer."""
        if self.pipeline != "publish":
            return False
        local = Path(os.environ.get("ECOPUNK_LOCAL_ASSETS") or HERE.parent.parent / "assets" / "local").resolve()
        target = Path(os.environ.get("INGEST_ASSETS_DIR") or HERE.parent.parent / "assets" / "shared").resolve()
        return target == local

    def step_count(self):
        piped = self.pipeline in ("trial", "publish")
        return len(self.processors) - (1 if piped else 0) + (INGEST_STEPS - (1 if self.defers_calibration() else 0) if piped else 0)

    def media_dir(self):
        if self.pipeline == "publish":
            root = os.environ.get("INGEST_ASSETS_DIR") or str(HERE.parent.parent / "assets" / "local")
            return Path(root) / "media"
        return self.library / "media"

    def stage_hook(self, total):
        def hook(state, sid, label, idx, n):
            # upload is step 1, the probe step 2, then the ingest tool's own steps; the count stays honest and fixed
            self.set(state=state, message="%s..." % label,
                     job={"stage": sid, "stageLabel": label, "stageIndex": 2 + idx, "stageCount": 2 + n, "progress": None})
        return hook

    def run_job(self, job_id, job_dir, clean, ext):
        ctx = JobContext(job_dir, self.cancel_event, self.progress)
        ctx.artifacts["source"] = job_dir / ("source" + ext)
        piped = self.pipeline in ("trial", "publish")
        steps = self.step_count()
        if piped:
            stem = os.path.splitext(clean)[0]
            ctx.artifacts["publish_name"] = stem + ".mp4"
            ctx.artifacts["library"] = None if self.pipeline == "publish" else str(self.library)
        ctx.set_stage = self.stage_hook(steps)
        self.active_ctx = ctx
        total = len(self.processors)
        try:
            for i, p in enumerate(self.processors, start=1):
                ctx.check_cancel()
                if p.id != "ingest":
                    self.set(state="Preparing", message="%s..." % p.label,
                             job={"stage": p.id, "stageLabel": p.label, "stageIndex": 1 + i, "stageCount": 1 + steps, "progress": None})
                p.run(ctx)
                ctx.check_cancel()
            ing = ctx.artifacts.get("ingest")
            manifest = {"schema": 1, "jobId": job_id, "mediaName": clean, "sha256": self.rec["job"].get("sha256"),
                        "bytes": self.rec["job"]["bytesTotal"], "probe": ctx.artifacts.get("probe"), "completed": [p.id for p in self.processors],
                        "status": "processed" if ing else "staged-awaiting-processing", "ingest": ing, "createdAt": time.time()}
            atomic_write_json(job_dir / "manifest.json", manifest)
            if ing:
                # Processing succeeded: the finished clip lives in the library / assets, so the raw upload is not kept.
                self.finish_processed(job_id, job_dir, ing, manifest)
            else:
                dest = self.staged / job_id
                os.replace(job_dir, dest)                  # commit: staging -> staged is one atomic rename
                self.set(state="Staged", message="Uploaded and checked. Staged for processing - not installed yet.",
                         job={"stage": "staged", "stageLabel": "Staged", "progress": 1.0, "probe": ctx.artifacts.get("probe"),
                              "stageIndex": 1 + total, "stageCount": 1 + total})
        except Cancelled:
            ctx.kill_all()
            self.abort_job(job_id, job_dir, "Cancelled", "Cancelled. The unfinished upload was removed.")
        except Exception as e:  # technical failure: keep nothing half-written, say why
            ctx.kill_all()
            self.abort_job(job_id, job_dir, "Error", "This file could not be used: %s" % e, error="processing_failed",
                           hint="Try another file, or choose a different export of this video.")
        finally:
            self.active_ctx = None

    def finish_processed(self, job_id, job_dir, ing, manifest):
        published = bool(ing.get("published"))
        # keep only a small receipt of what was made, then drop the raw upload (it can be large)
        receipts = self.state_dir / "processed"
        receipts.mkdir(exist_ok=True)
        atomic_write_json(receipts / (job_id + ".json"), manifest)
        shutil.rmtree(job_dir, ignore_errors=True)
        if published:
            msg = "Installed as %s. Restart the installation to play it." % ing["name"]
            state, label = "Installed", "Installed (restart needed)"
        else:
            msg = "Processed as %s into the trial library. Not in the experience." % ing["name"]
            state, label = "Processed", "Processed (trial library)"
        n = self.rec["job"].get("stageCount") or 1
        self.set(state=state, message=msg, job={"stage": "done", "stageLabel": label, "progress": 1.0, "stageIndex": n,
                                                "result": {"name": ing["name"], "confidence": ing.get("confidence"), "published": published}})


class PortalHTTPServer(http.server.ThreadingHTTPServer):
    """ThreadingHTTPServer without the reverse-DNS lookup in server_bind (socket.getfqdn can block for
    seconds on a kiosk with no resolver, and the name is never used)."""
    daemon_threads = True

    def server_bind(self):
        socketserver.TCPServer.server_bind(self)
        self.server_name, self.server_port = self.server_address[0], self.server_address[1]


class PortalError(Exception):
    def __init__(self, status, message):
        super().__init__(message)
        self.status, self.message = status, message


def make_handler(portal):
    page = (HERE / "portal_page.html").read_bytes()

    class Handler(http.server.BaseHTTPRequestHandler):
        server_version = "EcopunkPortal/1"
        rbufsize = 0   # unbuffered: the upload loop select()s on the socket
        protocol_version = "HTTP/1.0"

        def log_message(self, *a):
            pass

        # -- plumbing --
        def _send(self, status, body=b"", ctype="application/json", extra=None):
            if isinstance(body, (dict, list)):
                body = json.dumps(body).encode()
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("Connection", "close")
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            if self.command != "HEAD":
                self.wfile.write(body)

        def _authorized(self, query):
            supplied = self.headers.get("X-Portal-Token") or (query.get("t") or [""])[0]
            return hmac.compare_digest(supplied.encode(), portal.token.encode())

        def _public_status(self):
            r = portal.public_record()
            r.pop("qr", None)       # the page does not need the matrix; the runtime reads status.json
            return r

        # -- routes --
        def do_GET(self):
            u = urllib.parse.urlparse(self.path)
            q = urllib.parse.parse_qs(u.query)
            if u.path == "/healthz":
                return self._send(200, b"ok", "text/plain")
            if not self._authorized(q):
                return self._send(403, {"error": "forbidden", "message": "This link is not valid. Scan the code on the screen again."})
            if u.path == "/":
                if portal.rec["state"] == "Ready":
                    portal.set(state="Connected", message="A device is connected.")
                portal.rec["lastClientSeen"] = time.time()
                return self._send(200, page, "text/html; charset=utf-8")
            if u.path == "/api/status":
                portal.rec["lastClientSeen"] = time.time()
                return self._send(200, self._public_status())
            return self._send(404, {"error": "not_found"})

        def do_POST(self):
            u = urllib.parse.urlparse(self.path)
            q = urllib.parse.parse_qs(u.query)
            # Custom header + token: a cross-site form post cannot send it, and a cross-origin fetch needs a
            # preflight this server never grants.
            if not self.headers.get("X-Portal-Token") or not self._authorized({}):
                return self._send(403, {"error": "forbidden"})
            origin = self.headers.get("Origin")
            if origin and urllib.parse.urlparse(origin).netloc != self.headers.get("Host"):
                return self._send(403, {"error": "bad_origin"})
            if u.path == "/api/upload":
                return self._upload(q)
            if u.path == "/api/cancel":
                ok = portal.request_cancel()
                return self._send(200, {"cancelled": ok})
            if u.path == "/api/close":
                return self._send(200, {"result": portal.request_close(force=False)})
            return self._send(404, {"error": "not_found"})

        def do_OPTIONS(self):  # no CORS: preflights are refused
            self._send(405, {"error": "method_not_allowed"})

        def _upload(self, q):
            try:
                length = int(self.headers.get("Content-Length") or 0)
            except ValueError:
                length = 0
            try:
                job_id, job_dir, clean, ext = portal.begin_upload((q.get("name") or [""])[0], length)
            except PortalError as e:
                return self._send(e.status, {"error": "rejected", "message": e.message})
            ok = False
            try:
                ok = portal.receive(self.rfile, self.connection, job_id, job_dir, ext, length)
            except OSError as e:
                portal.abort_job(job_id, job_dir, "Error", "Could not store the upload (%s)." % e.strerror, error="storage_failed",
                                 hint="Free some space on this device and try again.")
                return self._send(507, {"error": "storage", "message": "Could not store the upload."})
            if not ok:
                if portal.cancel_event.is_set() or portal.closing.is_set():
                    portal.abort_job(job_id, job_dir, "Cancelled", "Cancelled. The unfinished upload was removed.")
                    return self._send(409, {"error": "cancelled"})
                portal.abort_job(job_id, job_dir, "Error", "The upload was interrupted before it finished.", error="interrupted",
                                 hint="Check the connection and upload the file again.")
                return self._send(400, {"error": "interrupted"})
            self._send(202, {"accepted": True, "jobId": job_id})
            portal.job_thread = threading.Thread(target=portal.run_job, args=(job_id, job_dir, clean, ext), daemon=True)
            portal.job_thread.start()

    return Handler


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--state-dir", required=True)
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--bind", default="0.0.0.0", help="listen address (LAN); never defaults to loopback-only")
    ap.add_argument("--host-ip", help="address shown in the QR/link (default: detected LAN address)")
    ap.add_argument("--max-bytes", type=int, default=2 * 1024 ** 3)
    ap.add_argument("--close-grace", type=float, default=1.5, help="seconds browsers get to read the closed state")
    ap.add_argument("--exit-with-parent", action="store_true", help="close when the launching process disappears")
    ap.add_argument("--pipeline", choices=["off", "trial", "publish"], default="off",
                    help="off: stop at Staged (Phase 1). trial: also run tools/ingest into --library-dir (never assets/shared). "
                         "publish: ingest into assets/shared/ (needs a restart to be playable)")
    ap.add_argument("--library-dir", help="trial output tree (default <state-dir>/library)")
    ap.add_argument("--token", help=argparse.SUPPRESS)
    ap.add_argument("--test-slow-seconds", type=float, default=0, help=argparse.SUPPRESS)  # test hook: adds a cancellable subprocess stage
    args = ap.parse_args(argv)
    # A publish from the device goes to the device-local tree (assets/local), never the deployed assets/shared.
    # The ingest subprocess inherits this; INGEST_ASSETS_DIR set by the caller (tests, dev) still wins.
    os.environ.setdefault("INGEST_ASSETS_DIR", str(HERE.parent.parent / "assets" / "local"))
    args.processors = None
    if args.test_slow_seconds > 0:
        secs = args.test_slow_seconds
        args.processors = default_processors(args.pipeline) + [
            Processor("slow-test", 1, ["source-probe"], lambda ctx: ctx.run_cmd(["sleep", str(secs)], timeout=secs + 30), "Working")]
    return Portal(args).start()


if __name__ == "__main__":
    sys.exit(main())
