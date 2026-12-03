#!/usr/bin/env python3
"""Regenerate the source symlinks in sketches/scene-capture/src/.

The host links the production scene classes without ExperienceRuntime. Which
.cpp files that takes is derived, not listed: starting from the host's own
(real, non-symlink) sources, follow every quoted #include, and for each header
found pull in its .cpp when experience_runtime/src builds one. Files are linked
under the SAME name experience_runtime/src uses (it renames some sketch files,
e.g. FragmentTrail_FTFragment.cpp, to avoid class-name collisions), so a scene
compiles here exactly as it does in the application.

Run after adding a scene to src/SceneRoster.cpp or after a scene starts
including a new source. Idempotent. Only symlinks are ever removed.

    python3 sketches/scene-capture/sync-sources.py          # write
    python3 sketches/scene-capture/sync-sources.py --check  # exit 1 if out of date
"""
import os
import re
import sys
from pathlib import Path

HOST = Path(__file__).resolve().parent
SRC = HOST / "src"
RUNTIME_SRC = (HOST / "../experience_runtime/src").resolve()
INCLUDE_RE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)


def include_dirs():
    """The -I directories of config.make (the same flags the compiler gets)."""
    text = (HOST / "config.make").read_text()
    dirs = [Path(m) for m in re.findall(r"-I(\.\./[^\s\\]+)", text)]
    out = [(HOST / d).resolve() for d in dirs]
    hud = (HOST / "../../shared/src/hud").resolve()  # $(wildcard ../../shared/src/hud/*/)
    if hud.is_dir():
        out += sorted(p for p in hud.iterdir() if p.is_dir())
    return out


WRAPPER_RE = re.compile(r'^\s*#\s*include\s+"([^"]+\.cpp)"', re.M)


def runtime_cpp_names():
    """What experience_runtime/src builds: compiled-file realpath -> (name it is built under, file to link).

    Most entries are symlinks (the link target IS the compiled file). Some are one-line wrapper translation units
    that #include a sketch's .cpp so its own quoted includes resolve from its real directory (see their comments);
    those map the wrapped .cpp to the wrapper, which is linked as is (it sits at the same depth here, so its
    relative include resolves the same way)."""
    out = {}
    for p in sorted(RUNTIME_SRC.glob("*.cpp")):
        real = Path(os.path.realpath(p))
        out[real] = (p.name, real)
        if not p.is_symlink():
            m = WRAPPER_RE.search(p.read_text(errors="replace"))
            if m:
                out[Path(os.path.realpath(p.parent / m.group(1)))] = (p.name, real)
    return out


def closure():
    dirs = include_dirs()
    by_real = runtime_cpp_names()
    seeds = sorted(p for p in SRC.glob("*.cpp") if not p.is_symlink())
    wanted, seen = {}, set()
    todo = list(seeds)
    # The effect catalog registers every canonical effect through free functions defined in the effect sources,
    # which no header includes: link them all, as the application does.
    effects = (HOST / "../../shared/src/video-effects").resolve()
    for real, (name, link) in by_real.items():
        if effects in real.parents:
            wanted[name] = link
            todo.append(link)
    while todo:
        f = todo.pop()
        real = Path(os.path.realpath(f))
        if real in seen:
            continue
        seen.add(real)
        for inc in INCLUDE_RE.findall(real.read_text(errors="replace")):
            for d in [real.parent] + dirs:
                header = d / inc
                if header.is_file():
                    break
            else:
                continue  # an openFrameworks / system header
            header = Path(os.path.realpath(header))
            cpp = header.with_suffix(".cpp")
            if cpp in by_real:
                name, link = by_real[cpp]
                wanted[name] = link
                todo.append(link)
            if header not in seen:
                todo.append(header)  # a header's own includes pull in further sources
    return wanted


def main():
    wanted = closure()
    changes = []
    have = {p.name: p for p in SRC.iterdir() if p.is_symlink()}
    for name in sorted(set(have) - set(wanted)):
        changes.append("remove " + name)
        if "--check" not in sys.argv:
            have[name].unlink()
    for name, target in sorted(wanted.items()):
        link = SRC / name
        rel = os.path.relpath(target, SRC)
        if link.is_symlink() and os.readlink(link) == rel:
            continue
        if link.exists() and not link.is_symlink():
            sys.exit("error: %s is a real file in src/ and also a scene source" % name)
        changes.append("link   %s -> %s" % (name, rel))
        if "--check" not in sys.argv:
            if link.is_symlink():
                link.unlink()
            link.symlink_to(rel)
    for c in changes:
        print(c)
    print("%d source files linked%s" % (len(wanted), " (%d change%s)" % (len(changes), "" if len(changes) == 1 else "s") if changes else ""))
    return 1 if changes and "--check" in sys.argv else 0


if __name__ == "__main__":
    sys.exit(main())
