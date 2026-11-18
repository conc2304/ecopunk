"""Source adapters: discover devices, list candidate videos, copy one into a job-owned file.

A SourceAdapter only DELIVERS bytes. It never decides names, runs processors or touches the catalog; a later
hotspot/LAN upload adapter implements the same four methods and the coordinator is unchanged.

    devices()                     -> [Device]                     cheap; safe to call every couple of seconds
    scan(device)                  -> [Entry]                      bounded depth/count, regular files only
    copy(device, rel, dest, progress, cancel) -> (sha256, size)   streams; raises Cancelled / SourceGone
    present(device)               -> bool                         is the very same device still mounted?
    eject(device)                 -> (ok, message)                optional

Trust boundary: removable media is untrusted. Only mounts under known removable roots are considered, never "/"
or system volumes; paths from the drive are never joined blindly (no symlinks, no '..', no dot-directories);
files are opened O_RDONLY|O_NOFOLLOW and the same file is checked (device, inode, size) before and after.
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_core import ALLOWED_EXT, Cancelled  # noqa: E402

MAX_DEPTH = 3
MAX_ENTRIES = 400
CHUNK = 1 << 20
ALLOWED_FS = {"vfat", "msdos", "exfat", "ntfs", "ntfs3", "ext2", "ext3", "ext4", "hfs", "hfsplus", "apfs", "udf", "iso9660", "fuseblk", "fat32", "exfat"}


class SourceGone(OSError):
    source_gone = True


class Device:
    def __init__(self, dev_id, label, mount, fstype="", size=0, kind="usb", node=None):
        self.id, self.label, self.mount, self.fstype, self.size, self.kind, self.node = dev_id, label, mount, fstype, size, kind, node
        self.st_dev = None

    def public(self):
        return {"id": self.id, "label": self.label, "kind": self.kind, "fs": self.fstype, "size": self.size}


class Entry:
    def __init__(self, rel, name, size, ext, ident):
        self.rel, self.name, self.size, self.ext, self.ident = rel, name, size, ext, ident

    def public(self):
        return {"rel": self.rel, "name": self.name, "size": self.size, "ext": self.ext}


def sha256_stream_copy(src_fd, dest_path, progress, cancel, still_present, expect_size):
    """Read src_fd in chunks, hash while writing dest_path (fsync'd). Returns (sha, bytes)."""
    h = hashlib.sha256()
    done = 0
    with open(dest_path, "wb") as out:
        while True:
            if cancel.is_set():
                raise Cancelled()
            try:
                chunk = os.read(src_fd, CHUNK)
            except OSError as e:
                if not still_present():
                    raise SourceGone("the source disappeared (%s)" % e.strerror)
                raise
            if not chunk:
                break
            out.write(chunk)
            h.update(chunk)
            done += len(chunk)
            progress(done)
            if done > expect_size + CHUNK:
                raise OSError("file grew while copying")
        out.flush()
        os.fsync(out.fileno())
    return h.hexdigest(), done


class _TreeSource:
    """Shared scan/copy logic for any adapter whose devices are directories."""

    def present(self, device):
        try:
            st = os.stat(device.mount)
        except OSError:
            return False
        return device.st_dev is None or st.st_dev == device.st_dev

    def scan(self, device):
        root = Path(device.mount)
        out = []
        if not root.is_dir():
            return out
        root_dev = os.stat(root).st_dev
        stack = [(root, 0)]
        while stack and len(out) < MAX_ENTRIES:
            d, depth = stack.pop()
            try:
                names = sorted(os.listdir(d))
            except OSError:
                continue
            for n in names:
                if n.startswith("."):                       # hidden / system folders (.Trash, .Spotlight, ._ resource forks)
                    continue
                p = d / n
                try:
                    st = os.lstat(p)                       # lstat: a symlink is never followed
                except OSError:
                    continue
                if os.path.islink(p):
                    continue
                if st.st_dev != root_dev:                  # do not cross into another mount
                    continue
                if os.path.isdir(p) and depth < MAX_DEPTH:
                    stack.append((p, depth + 1))
                elif os.path.isfile(p) and os.path.splitext(n)[1].lower() in ALLOWED_EXT and st.st_size > 0:
                    rel = str(p.relative_to(root))
                    out.append(Entry(rel, n, st.st_size, os.path.splitext(n)[1].lower(), (st.st_dev, st.st_ino)))
                if len(out) >= MAX_ENTRIES:
                    break
        out.sort(key=lambda e: e.rel.lower())
        return out

    def _open(self, device, rel):
        root = Path(device.mount).resolve()
        p = (root / rel)
        if ".." in Path(rel).parts or os.path.isabs(rel):
            raise OSError("refusing a path outside the drive")
        if os.path.islink(p) or not str(p.resolve()).startswith(str(root) + os.sep):
            raise OSError("refusing a link or a path outside the drive")
        flags = os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_CLOEXEC", 0)
        try:
            fd = os.open(str(p), flags)
        except OSError as e:
            if not self.present(device):
                raise SourceGone("the source disappeared")
            raise
        return fd

    def copy(self, device, rel, dest, progress, cancel):
        fd = self._open(device, rel)
        try:
            before = os.fstat(fd)
            sha, n = sha256_stream_copy(fd, dest, progress, cancel, lambda: self.present(device), before.st_size)
            after = os.fstat(fd)
            if (after.st_size, after.st_mtime_ns) != (before.st_size, before.st_mtime_ns):
                raise OSError("the file changed while it was being copied")
        finally:
            os.close(fd)                                    # no source handle stays open: this is what "safe to remove" means
        if not self.present(device):
            raise SourceGone("the source disappeared")
        return sha, n

    def eject(self, device):
        return False, "eject is not supported for this source"


class DirectorySource(_TreeSource):
    """Development/CI source: every immediate sub-directory of `root` is a 'drive'. Creating/removing the directory
    simulates insert/removal. Same scan/copy code as real drives."""
    kind = "directory"

    def __init__(self, root):
        self.root = Path(root)

    def devices(self):
        out = []
        try:
            names = sorted(os.listdir(self.root))
        except OSError:
            return out
        for n in names:
            p = self.root / n
            if n.startswith(".") or not p.is_dir() or p.is_symlink():
                continue
            d = Device("dir:" + n, n, str(p), "dir", 0, "directory")
            try:
                d.st_dev = os.stat(p).st_dev
            except OSError:
                continue
            out.append(d)
        return out

    def eject(self, device):
        return True, "Simulated eject (directory source)."


# --------------------------------------------------------------------------------------------------
# real removable volumes
# --------------------------------------------------------------------------------------------------
def parse_mountinfo(text):
    """/proc/self/mountinfo -> [{mount, fstype, source}]. Pure, tested with fixtures."""
    rows = []
    for line in text.splitlines():
        parts = line.split(" ")
        if "-" not in parts:
            continue
        i = parts.index("-")
        if i < 6 or len(parts) < i + 3:
            continue
        rows.append({"mount": parts[4].replace("\\040", " "), "fstype": parts[i + 1], "source": parts[i + 2], "opts": parts[5]})
    return rows


def linux_removable_roots(user):
    return ["/run/media/%s" % user, "/media/%s" % user, "/media"]


def pick_linux_devices(rows, user, roots=None):
    """Only mounts that sit under a removable root, are a real block device and have an allowed file system.
    Never '/', /boot, /home, tmpfs, network or loop mounts."""
    roots = roots or linux_removable_roots(user)
    out = []
    for r in rows:
        m = r["mount"]
        if m in ("/", "/boot", "/home") or not any(m.startswith(root.rstrip("/") + "/") for root in roots):
            continue
        if not r["source"].startswith("/dev/") or r["source"].startswith("/dev/loop"):
            continue
        if r["fstype"] not in ALLOWED_FS:
            continue
        out.append(r)
    return out


def parse_lsblk(text):
    """lsblk -J -b -o NAME,PATH,FSTYPE,LABEL,UUID,SIZE,RM,HOTPLUG,MOUNTPOINT,TYPE -> removable partitions that are
    NOT mounted yet (so they can be mounted read-only on request). Pure, tested with fixtures."""
    try:
        data = json.loads(text)
    except ValueError:
        return []
    found = []

    def walk(nodes, parent_removable):
        for n in nodes:
            removable = bool(int(n.get("rm") or 0)) or bool(int(n.get("hotplug") or 0)) or parent_removable
            if n.get("type") in ("part", "disk") and removable and n.get("fstype") in ALLOWED_FS and not n.get("mountpoint"):
                found.append({"path": n["path"], "fstype": n["fstype"], "label": n.get("label") or "", "uuid": n.get("uuid") or "",
                              "size": int(n.get("size") or 0)})
            walk(n.get("children") or [], removable)

    walk(data.get("blockdevices") or [], False)
    return found


def udisks_mount_cmd(path):
    """Least-privilege mount: the desktop's udisks2 service (polkit decides), read-only, no exec, no device nodes."""
    return ["udisksctl", "mount", "--block-device", path, "--options", "ro,nosuid,nodev,noexec", "--no-user-interaction"]


MAC_SKIP = {"Macintosh HD", "Macintosh HD - Data", "Data", "Preboot", "Recovery", "VM", "Update", "xarts", "iSCPreboot", "Hardware"}


class VolumeSource(_TreeSource):
    """Real removable drives / SD cards on macOS (/Volumes) and Linux (udisks2 mount roots)."""
    kind = "usb"

    def __init__(self, platform=None, volumes_dir="/Volumes", mountinfo="/proc/self/mountinfo", user=None, auto_mount=True, linux_roots=None):
        self.linux_roots = linux_roots
        self.platform = platform or sys.platform
        self.volumes_dir = Path(volumes_dir)
        self.mountinfo = mountinfo
        self.user = user or os.environ.get("USER") or "user"
        self.auto_mount = auto_mount and self.platform.startswith("linux")

    def devices(self):
        return self._mac() if self.platform == "darwin" else self._linux()

    def _mac(self):
        out = []
        try:
            root_dev = os.stat("/").st_dev
            names = sorted(os.listdir(self.volumes_dir))
        except OSError:
            return out
        for n in names:
            p = self.volumes_dir / n
            if n in MAC_SKIP or n.startswith(".") or p.is_symlink():
                continue
            try:
                st = os.stat(p)
            except OSError:
                continue
            if not os.path.ismount(p) or st.st_dev == root_dev:
                continue
            d = Device("mnt:%d:%s" % (st.st_dev, n), n, str(p), "", 0, "usb")
            d.st_dev = st.st_dev
            try:
                du = shutil.disk_usage(p)
                d.size = du.total
            except OSError:
                pass
            out.append(d)
        return out

    def _linux(self):
        try:
            rows = parse_mountinfo(Path(self.mountinfo).read_text())
        except OSError:
            return []
        out = []
        for r in pick_linux_devices(rows, self.user, self.linux_roots):
            try:
                st = os.stat(r["mount"])
            except OSError:
                continue
            uuid = self._uuid(r["source"])
            label = os.path.basename(r["mount"])
            d = Device("uuid:%s" % uuid if uuid else "mnt:%d:%s" % (st.st_dev, r["mount"]), label, r["mount"], r["fstype"], 0, "usb", r["source"])
            d.st_dev = st.st_dev
            try:
                d.size = shutil.disk_usage(r["mount"]).total
            except OSError:
                pass
            out.append(d)
        return out

    @staticmethod
    def _uuid(node):
        by = Path("/dev/disk/by-uuid")
        try:
            for link in by.iterdir():
                if os.path.realpath(link) == os.path.realpath(node):
                    return link.name
        except OSError:
            pass
        return ""

    def mount_pending(self):
        """Linux only, called when the operator has the Import screen open: mount removable-but-unmounted partitions
        read-only through udisks2. Returns a list of messages (empty when nothing to do)."""
        if not self.auto_mount or not shutil.which("lsblk") or not shutil.which("udisksctl"):
            return []
        msgs = []
        r = subprocess.run(["lsblk", "-J", "-b", "-p", "-o", "NAME,PATH,FSTYPE,LABEL,UUID,SIZE,RM,HOTPLUG,MOUNTPOINT,TYPE"],
                           capture_output=True, text=True, timeout=10, stdin=subprocess.DEVNULL)
        for part in parse_lsblk(r.stdout):
            m = subprocess.run(udisks_mount_cmd(part["path"]), capture_output=True, text=True, timeout=30, stdin=subprocess.DEVNULL)
            msgs.append(("mounted " if m.returncode == 0 else "could not mount ") + part["path"] + ("" if m.returncode == 0 else ": " + m.stderr.strip()[:120]))
        return msgs

    def eject(self, device):
        """Unmount (and power off where the platform does). Only for devices this adapter listed."""
        if self.platform == "darwin":
            r = subprocess.run(["diskutil", "eject", device.mount], capture_output=True, text=True, timeout=60, stdin=subprocess.DEVNULL)
            return r.returncode == 0, (r.stdout or r.stderr).strip()[:160]
        if device.node and shutil.which("udisksctl"):
            r = subprocess.run(["udisksctl", "unmount", "--block-device", device.node, "--no-user-interaction"],
                               capture_output=True, text=True, timeout=60, stdin=subprocess.DEVNULL)
            if r.returncode == 0:
                subprocess.run(["udisksctl", "power-off", "--block-device", device.node, "--no-user-interaction"],
                               capture_output=True, text=True, timeout=30, stdin=subprocess.DEVNULL)
            return r.returncode == 0, (r.stdout or r.stderr).strip()[:160]
        return False, "no eject tool available; remove the drive when the screen says it is safe"
