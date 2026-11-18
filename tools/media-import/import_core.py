"""Shared media import core: durable job store, processor DAG, cancellable coordinator.

Source-agnostic on purpose. A SourceAdapter (sources.py: removable drive today, a hotspot/LAN upload adapter
later) only DELIVERS a staged file into a job-owned directory; everything after that (verify, probe, normalize,
sidecar, Blob calibration, validate, publish) is the processor registry below and never knows where the bytes
came from. Python standard library only.

Durable layout under <state>/import/:
    jobs/<jobId>/.owned        marker: only directories carrying it may ever be deleted by this code
    jobs/<jobId>/job.json      THE job record (atomic writes); the UI status is a projection of these
    jobs/<jobId>/source.<ext>  the staged copy (verified); removed once the clip is installed or discarded
    ledger.json                sha256 of the SOURCE of every installed clip -> media name (exact-duplicate skip)
"""
import hashlib
import json
import os
import re
import secrets
import shutil
import signal
import subprocess
import threading
import time
import unicodedata
from pathlib import Path

SCHEMA = 1
ALLOWED_EXT = {".mp4", ".mov", ".m4v", ".mkv", ".webm", ".avi", ".mpg", ".mpeg", ".mts", ".m2ts"}
SPACE_MARGIN = 512 * 1024 * 1024    # always leave this free
FOOTPRINT_FACTOR = 3                # source + normalized output + scratch while a clip is processed

# Job states (brief wording). BUSY = work is actively happening on this job.
STATES = ["Detected", "Selected", "Copying", "Staged", "Preparing", "Processing", "Validating", "Publishing",
          "Installed", "Failed", "Cancelling", "Cancelled", "AwaitingResume"]
BUSY = {"Copying", "Preparing", "Processing", "Validating", "Publishing", "Cancelling"}
TERMINAL = {"Installed", "Failed", "Cancelled"}
WAITING = {"Selected", "Staged", "AwaitingResume"}


def atomic_write_json(path, obj):
    path = Path(path)
    tmp = path.with_name(path.name + ".tmp-%d-%s" % (os.getpid(), secrets.token_hex(2)))
    with open(tmp, "w") as f:
        json.dump(obj, f, separators=(",", ":"))
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)


def free_bytes(path):
    st = os.statvfs(path)
    return st.f_bavail * st.f_frsize


def clean_stem(name):
    """Display/library stem for a source file name. Never used to build a source path."""
    stem = os.path.splitext(unicodedata.normalize("NFKC", os.path.basename(name)))[0]
    stem = "".join(ch for ch in stem if ch.isprintable())
    stem = re.sub(r"[^A-Za-z0-9._ -]+", "_", stem).strip(" ._-")
    stem = re.sub(r"[_ ]{2,}", "_", stem)[:80]
    return stem or "import"


class Cancelled(Exception):
    pass


# --------------------------------------------------------------------------------------------------
# processor registry (small explicit DAG)
# --------------------------------------------------------------------------------------------------
class Processor:
    """id/version/deps are the stable identity; `state` is the job state shown while it runs; `run(ctx)` does the
    work and may call ctx.check_cancel(); `fingerprint(ctx)` (optional) lets an unchanged stage be skipped on resume."""

    def __init__(self, pid, version, deps, run, label, state="Processing", fingerprint=None):
        self.id, self.version, self.deps, self.run, self.label, self.state = pid, version, tuple(deps), run, label, state
        self.fingerprint = fingerprint


def topo_order(processors):
    by_id = {}
    for p in processors:
        if p.id in by_id:
            raise ValueError("duplicate processor id %r" % p.id)
        by_id[p.id] = p
    for p in processors:
        for d in p.deps:
            if d not in by_id:
                raise ValueError("processor %r depends on missing %r" % (p.id, d))
    out, mark = [], {}

    def visit(pid, chain):
        if mark.get(pid) == 2:
            return
        if mark.get(pid) == 1:
            raise ValueError("processor dependency cycle: %s" % " -> ".join(chain + [pid]))
        mark[pid] = 1
        for d in by_id[pid].deps:
            visit(d, chain + [pid])
        mark[pid] = 2
        out.append(by_id[pid])

    for p in processors:
        visit(p.id, [])
    return out


class JobContext:
    """What a processor sees. Subprocesses it starts are bounded: own process group, killed and reaped on cancel."""

    def __init__(self, job, job_dir, cancel_event, report, library=None):
        self.job, self.job_dir, self.cancel = job, Path(job_dir), cancel_event
        self.report = report                  # report(state=None, stage=None, label=None, index=None, count=None, progress=None)
        self.library = library                # trial library dir, or None for the real assets/shared
        self.artifacts = {}
        self.cancel_allowed = True            # False once a step must not be interrupted (publishing)
        self._procs = []

    def check_cancel(self):
        if self.cancel.is_set() and self.cancel_allowed:
            raise Cancelled()

    def run_stream(self, args, on_line, timeout=3600):
        """Run args, handing every output line (stdout+stderr merged) to on_line. Returns (returncode, last_lines)."""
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
            if (self.cancel.is_set() and self.cancel_allowed) or time.time() > deadline:
                self.kill_all()
                t.join(5)
                if self.cancel.is_set():
                    raise Cancelled()
                raise RuntimeError("%s timed out" % os.path.basename(str(args[1] if len(args) > 1 else args[0])))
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


# --------------------------------------------------------------------------------------------------
# durable job store
# --------------------------------------------------------------------------------------------------
class JobStore:
    def __init__(self, root):
        self.root = Path(root)
        self.jobs_dir = self.root / "jobs"
        self.jobs_dir.mkdir(parents=True, exist_ok=True)
        self.ledger_path = self.root / "ledger.json"
        self.lock = threading.RLock()
        self.jobs = {}
        self.unreadable = []
        self._load()

    def _load(self):
        self.jobs, self.unreadable = {}, []
        for d in sorted(self.jobs_dir.iterdir()):
            if not d.is_dir():
                continue
            try:
                j = json.loads((d / "job.json").read_text())
                if j.get("schema") != SCHEMA or j.get("id") != d.name:
                    raise ValueError("unrecognised job record")
                self.jobs[j["id"]] = j
            except (OSError, ValueError):
                self.unreadable.append(d.name)       # never deleted automatically: reported to the operator

    def job_dir(self, job_id):
        return self.jobs_dir / job_id

    def create(self, **fields):
        with self.lock:
            job_id = "job-%s-%s" % (time.strftime("%Y%m%d%H%M%S"), secrets.token_hex(3))
            d = self.job_dir(job_id)
            d.mkdir()
            (d / ".owned").write_text(job_id)
            now = time.time()
            job = {"schema": SCHEMA, "id": job_id, "state": "Selected", "createdAt": now, "updatedAt": now, "error": None,
                   "stages": {}, "bytesCopied": 0, "sha256": None, "history": []}
            job.update(fields)
            self.jobs[job_id] = job
            self._write(job)
            return job

    def _write(self, job):
        atomic_write_json(self.job_dir(job["id"]) / "job.json", job)

    def update(self, job_id, **fields):
        with self.lock:
            job = self.jobs[job_id]
            if "state" in fields and fields["state"] != job["state"]:
                job["history"] = (job["history"] + [[fields["state"], round(time.time(), 2)]])[-30:]
            job.update(fields)
            job["updatedAt"] = time.time()
            self._write(job)
            return job

    def source_file(self, job):
        return self.job_dir(job["id"]) / ("source" + job.get("ext", ".mp4"))

    def discard(self, job_id, keep_record=True):
        """Delete only this job's owned working files. The record stays (so the UI/history can say what happened)."""
        d = self.job_dir(job_id)
        if d.parent != self.jobs_dir or not (d / ".owned").exists():
            return
        for child in d.iterdir():
            if child.name in ("job.json", ".owned"):
                continue
            if child.is_dir():
                shutil.rmtree(child, ignore_errors=True)
            else:
                try:
                    child.unlink()
                except OSError:
                    pass
        if not keep_record:
            shutil.rmtree(d, ignore_errors=True)
            self.jobs.pop(job_id, None)

    def recover(self):
        """Run once at start. Decides what an interrupted job becomes; never deletes anything it does not own."""
        report = {"resumable": [], "failed": [], "orphans": list(self.unreadable)}
        with self.lock:
            for job in list(self.jobs.values()):
                st = job["state"]
                d = self.job_dir(job["id"])
                for stale in list(d.glob("work")) + list(d.glob("*.part")):
                    shutil.rmtree(stale, ignore_errors=True) if stale.is_dir() else stale.unlink()
                if st == "Copying":
                    self.discard(job["id"])
                    self.update(job["id"], state="Failed", error="The copy was interrupted (restart or power loss). Insert the drive and import again.")
                    report["failed"].append(job["id"])
                elif st in ("Preparing", "Processing", "Validating", "Publishing", "Cancelling"):
                    if st == "Cancelling":
                        self.discard(job["id"])
                        self.update(job["id"], state="Cancelled", error=None)
                    elif self.source_file(job).exists():
                        self.update(job["id"], state="AwaitingResume")
                        report["resumable"].append(job["id"])
                    else:
                        self.update(job["id"], state="Failed", error="The staged copy is missing; import it again.")
                        report["failed"].append(job["id"])
                elif st in ("Staged", "AwaitingResume"):
                    if not self.source_file(job).exists():
                        self.update(job["id"], state="Failed", error="The staged copy is missing; import it again.")
                        report["failed"].append(job["id"])
                    else:
                        report["resumable"].append(job["id"])
        return report

    # exact-duplicate ledger -----------------------------------------------------------------------
    def ledger(self):
        try:
            return json.loads(self.ledger_path.read_text())
        except (OSError, ValueError):
            return {}

    def ledger_add(self, sha, name):
        with self.lock:
            led = self.ledger()
            led[sha] = name
            atomic_write_json(self.ledger_path, led)


# --------------------------------------------------------------------------------------------------
# coordinator
# --------------------------------------------------------------------------------------------------
class Coordinator:
    """Runs staged jobs through the processor DAG, one at a time, and reports one status snapshot.

    Copy (source -> staging) is `copy_jobs`, called with a source adapter; processing is `start_processing`.
    Both are cancellable. Neither touches anything outside job-owned directories except the publish step
    of the registered processors."""

    def __init__(self, store, processors, library=None, media_dir=None, on_change=None):
        self.store = store
        self.processors = topo_order(processors)
        self.library = library
        self.media_dir = Path(media_dir) if media_dir else None   # where installed names are checked for collisions
        self.on_change = on_change or (lambda: None)
        self.cancel_event = threading.Event()
        self.mutex = threading.RLock()
        self.worker = None
        self.copier = None
        self.active_id = None
        self.stage = {}                # live detail of the active job (not durable: derived)
        self.active_ctx = None
        self.processing_enabled = True

    # ---- selection ----------------------------------------------------------------------------
    def reserve_name(self, stem):
        taken = set()
        for j in self.store.jobs.values():
            if j["state"] not in ("Failed", "Cancelled") and j.get("mediaName"):
                taken.add(j["mediaName"].lower())
        if self.media_dir and self.media_dir.is_dir():
            taken.update(p.name.lower() for p in self.media_dir.iterdir())
        name, n = stem + ".mp4", 2
        while name.lower() in taken:
            name = "%s_%d.mp4" % (stem, n)
            n += 1
        return name

    def required_bytes(self, sizes):
        total = sum(sizes)
        return {"copyBytes": total, "footprintBytes": total * FOOTPRINT_FACTOR, "marginBytes": SPACE_MARGIN}

    def select(self, entries, source_kind, source_id, source_label):
        """entries: [{rel, name, size, ext}]. Creates one Selected job each (names reserved). Returns the jobs."""
        out = []
        with self.mutex:
            for e in entries:
                job = self.store.create(state="Selected", sourceKind=source_kind, sourceId=source_id, sourceLabel=source_label,
                                        sourceRel=e["rel"], displayName=e["name"], size=e["size"], ext=e["ext"],
                                        mediaName=self.reserve_name(clean_stem(e["name"])))
                out.append(job)
        self.on_change()
        return out

    # ---- copy ---------------------------------------------------------------------------------
    def copy_jobs(self, source, device, job_ids, block=False):
        self.cancel_event.clear()

        def run():
            for jid in job_ids:
                if self.cancel_event.is_set():
                    self._finish_cancel(jid)
                    continue
                self._copy_one(source, device, jid)
            self.on_change()

        if block:
            run()
            return None
        self.copier = threading.Thread(target=run, daemon=True)
        self.copier.start()
        return self.copier

    def _copy_one(self, source, device, job_id):
        job = self.store.jobs[job_id]
        if job["state"] != "Selected":
            return
        need = job["size"] + SPACE_MARGIN
        if free_bytes(self.store.root) < need:
            self.store.update(job_id, state="Failed", error="Not enough free space on this device to copy it.")
            return
        self.store.update(job_id, state="Copying", bytesCopied=0, error=None)
        dest = self.store.source_file(job)
        part = dest.with_name(dest.name + ".part")
        last = [0.0]

        def progress(done):
            now = time.monotonic()
            if now - last[0] > 0.25:
                last[0] = now
                self.store.jobs[job_id]["bytesCopied"] = done        # live only; durable on state change
                self.on_change()

        try:
            sha, size = source.copy(device, job["sourceRel"], part, progress, self.cancel_event)
            if size != job["size"]:
                raise OSError("size changed while copying (%d != %d)" % (size, job["size"]))
            os.replace(part, dest)
            # verify what reached the staging disk, not what we meant to write
            if _sha256_file(dest) != sha:
                raise OSError("verification failed: the staged copy does not match what was read")
            led = self.store.ledger()
            if sha in led:
                self.store.discard(job_id)
                self.store.update(job_id, state="Cancelled", sha256=sha, bytesCopied=size,
                                  error="Already imported as %s; skipped." % led[sha], duplicateOf=led[sha])
                return
            self.store.update(job_id, state="Staged", sha256=sha, bytesCopied=size, error=None)
        except Cancelled:
            self._finish_cancel(job_id)
        except Exception as e:     # source removed, read error, disk full...
            self.store.discard(job_id)
            gone = getattr(e, "source_gone", False)
            self.store.update(job_id, state="Failed", error=("The drive was removed during the copy." if gone else "Copy failed: %s" % e))

    def _finish_cancel(self, job_id):
        self.store.discard(job_id)
        if self.store.jobs[job_id]["state"] not in TERMINAL:
            self.store.update(job_id, state="Cancelled", error=None)

    # ---- processing ---------------------------------------------------------------------------
    def pending(self):
        return [j for j in self.store.jobs.values() if j["state"] in ("Staged", "AwaitingResume")]

    def start_processing(self):
        with self.mutex:
            if not self.processing_enabled or (self.worker and self.worker.is_alive()):
                return False
            if not self.pending():
                return False
            self.cancel_event.clear()
            self.worker = threading.Thread(target=self._work, daemon=True)
            self.worker.start()
            return True

    def _work(self):
        while not self.cancel_event.is_set():
            todo = sorted(self.pending(), key=lambda j: j["createdAt"])
            if not todo:
                break
            self._process(todo[0])
        # batch cancelled: queued items are discarded too
        if self.cancel_event.is_set():
            for j in self.pending():
                self._finish_cancel(j["id"])
        self.active_id, self.stage, self.active_ctx = None, {}, None
        self.on_change()

    def _report(self, job_id):
        def report(state=None, stage=None, label=None, index=None, count=None, progress="keep"):
            if state and self.store.jobs[job_id]["state"] != state and not self.cancel_event.is_set():
                self.store.update(job_id, state=state)
            self.stage = {k: v for k, v in (("id", stage), ("label", label), ("index", index), ("count", count)) if v is not None} or self.stage
            if progress != "keep":
                self.stage["progress"] = progress
            self.on_change()
        return report

    def _process(self, job):
        jid = job["id"]
        self.active_id = jid
        if free_bytes(self.store.root) < job["size"] * (FOOTPRINT_FACTOR - 1) + SPACE_MARGIN:
            self.store.update(jid, state="Failed", error="Not enough free space to process this clip (needs about %.0f MB free)." %
                              ((job["size"] * (FOOTPRINT_FACTOR - 1) + SPACE_MARGIN) / 1e6))
            return
        jdir = self.store.job_dir(jid)
        (jdir / "work").mkdir(exist_ok=True)
        ctx = JobContext(job, jdir, self.cancel_event, self._report(jid), library=self.library)
        ctx.artifacts["source"] = self.store.source_file(job)
        self.active_ctx = ctx
        total = len(self.processors)
        try:
            self.store.update(jid, state="Preparing", error=None)
            for i, p in enumerate(self.processors, start=1):
                ctx.check_cancel()
                fp = p.fingerprint(ctx) if p.fingerprint else None
                prior = job["stages"].get(p.id)
                if prior and prior.get("state") == "done" and fp and prior.get("fingerprint") == fp:
                    continue                                   # resumable: an unchanged finished stage is not redone
                self.stage = {"id": p.id, "label": p.label, "index": i, "count": total}
                ctx.report(state=p.state, stage=p.id, label=p.label, index=i, count=total)
                self.store.update(jid, stages={**job["stages"], p.id: {"state": "running", "at": time.time()}})
                p.run(ctx)
                ctx.check_cancel()
                self.store.update(jid, stages={**job["stages"], p.id: {"state": "done", "fingerprint": fp, "at": time.time()}})
            result = ctx.artifacts.get("result") or {}
            self.store.discard(jid)                            # the installed clip is the product; drop the staged raw copy
            self.store.update(jid, state="Installed", error=None, result=result)
            if job.get("sha256") and result.get("name"):
                self.store.ledger_add(job["sha256"], result["name"])
        except Cancelled:
            ctx.kill_all()
            self._finish_cancel(jid)
        except Exception as e:
            ctx.kill_all()
            shutil.rmtree(jdir / "work", ignore_errors=True)
            self.store.update(jid, state="Failed", error="%s" % e)    # staged copy kept so Retry does not need the drive
        finally:
            self.active_ctx = None
            self.on_change()

    def retry(self, job_id):
        with self.mutex:
            j = self.store.jobs.get(job_id)
            if j and j["state"] == "Failed" and self.store.source_file(j).exists():
                self.store.update(job_id, state="Staged", error=None, stages={})
                return True
        return False

    # ---- cancel -------------------------------------------------------------------------------
    def cancel(self):
        """Cancel everything not yet installed: copy, the active job and the queue. Published files are never touched
        (a job already inside its publish step finishes; see JobContext.cancel_allowed)."""
        self.cancel_event.set()
        a = self.active_id and self.store.jobs.get(self.active_id)
        if a and a["state"] in BUSY and a["state"] != "Publishing":
            self.store.update(a["id"], state="Cancelling")
        self.on_change()

    def busy(self):
        return bool(self.worker and self.worker.is_alive()) or bool(self.copier and self.copier.is_alive())

    def join(self, timeout=None):
        for t in (self.copier, self.worker):
            if t:
                t.join(timeout)

    # ---- status -------------------------------------------------------------------------------
    def jobs_snapshot(self):
        out = []
        for j in sorted(self.store.jobs.values(), key=lambda j: j["createdAt"]):
            row = {"id": j["id"], "state": j["state"], "name": j.get("displayName"), "mediaName": j.get("mediaName"), "size": j.get("size", 0),
                   "bytesCopied": j.get("bytesCopied", 0), "error": j.get("error"), "sourceLabel": j.get("sourceLabel"),
                   "duplicateOf": j.get("duplicateOf")}
            if j["id"] == self.active_id and self.stage:
                row["stage"] = dict(self.stage)
            out.append(row)
        return out


def _sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()
