#!/bin/bash
# ROCK Pi measurement of the Mosaic / Shred render-scale levels. NOT YET RUN ON ANY HARDWARE. Run ON the Pi, from an
# isolated test copy, with exclusive use of the board, only after the batch has been authorised.
#   pi_measure_scale.sh <test copy root> check             read-only prerequisites
#   pi_measure_scale.sh <test copy root> smoke             one short run (mosaic open-slot, performance)
#   pi_measure_scale.sh <test copy root> screen            stage 1: all 8 cases at original (about 45 min)
#   pi_measure_scale.sh <test copy root> paired <case>...  stage 2: original/balanced/performance, then reversed
#                                                          (about 32 min per case)
#   pi_measure_scale.sh <test copy root> report <results dir>
# Cases: m-openslot m-video m-tiles s-shred-fx0 s-shred-fx2 s-recursive-fx0 s-recursive-fx1 s-recursive-fx2
# fx1 / fx2 limit the effect pool to one / two effects: that is the MAXIMUM active; the report shows how long each
# count was really on screen.
# Measures frame intervals (Mesa GALLIUM_HUD), temperatures, cooling state, resident memory and the kernel journal,
# including after shutdown. It does NOT separate update, draw and presentation cost.
# Stops everything, without retry, on: CPU 80 C, GPU 78 C, an unreadable sensor, a Panfrost fault (during or after a
# run, or already in this boot), an app error, an early exit or an unconfirmed level. Writes only under
# ~/qtest-results. Deletes nothing.
set -u
ROOT=${1:?test copy root}
CMD=${2:?check, smoke, screen, paired or report}
SKETCH="$ROOT/sketches/experience_runtime"
BIN="$SKETCH/bin/experience_runtime"
CLIP=media.auto.497121bc # Forest_Canopy.mp4
CPU_LIMIT=80000
GPU_LIMIT=78000
START_MAX=${START_MAX:-60000} # both sensors must be at or below this before a run starts
GAP=${GAP:-180}
LEAD=75 # 60 s splash (SplashApp.h) + 15 s warm-up
SECS=${SECS:-60}
FAULTS="panfrost.*(fault|timeout|reset)|gpu sched timeout|JOB_BUS_FAULT"
export DISPLAY=${DISPLAY:-:0}

die() { echo "STOP: $*" >&2; exit 1; }

zone() {
	local z
	for z in /sys/class/thermal/thermal_zone*; do
		[ "$(cat "$z/type" 2>/dev/null)" = "$1" ] && { echo "$z/temp"; return 0; }
	done
	return 1
}
temp() { # temp <file> -> millidegrees, fails unless a plausible number
	local v
	v=$(cat "$1" 2>/dev/null) || return 1
	case $v in '' | *[!0-9]*) return 1 ;; esac
	[ "$v" -gt 1000 ] && [ "$v" -lt 130000 ] || return 1
	echo "$v"
}
cooling() {
	local d out=
	for d in /sys/class/thermal/cooling_device*; do
		[ -e "$d/cur_state" ] && out="$out $(cat "$d/type" 2>/dev/null)=$(cat "$d/cur_state" 2>/dev/null)"
	done
	echo "${out:- none}"
}

check() {
	[ -x "$BIN" ] || die "no executable at $BIN (build first)"
	CPU_T=$(zone cpu-thermal) || die "no cpu-thermal zone"
	GPU_T=$(zone gpu-thermal) || die "no gpu-thermal zone"
	temp "$CPU_T" >/dev/null && temp "$GPU_T" >/dev/null || die "temperature sensor unreadable"
	journalctl -k -n 1 --no-pager 2>/dev/null | grep -qv "No entries" || die "kernel log not readable (journalctl -k)"
	journalctl -k -b --no-pager | grep -iE "$FAULTS" && die "GPU fault already in this boot; review it and reboot first"
	pgrep -x experience_runt >/dev/null && die "experience_runtime is already running; stop it first"
	[ -f "$ROOT/assets/shared/media/Forest_Canopy.mp4" ] || die "test clip missing"
	[ -d "$SKETCH/bin/data/fonts" ] || die "bin/data missing (copy it from the installation)"
	grep -q "EXPERIENCE_RUNTIME_SHRED_EFFECT_POOL" "$SKETCH/src/ShredReconstructionScene.cpp" || die "test copy predates the render-scale levels"
	echo "board: $(tr -d '\0' </proc/device-tree/model 2>/dev/null)"
	echo "CPU $(($(temp "$CPU_T") / 1000)) C, GPU $(($(temp "$GPU_T") / 1000)) C, cooling:$(cooling)"
	echo "governors: $(cat /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor 2>/dev/null | sort | uniq -c | tr '\n' ' ')"
}

cool_down() {
	local i
	echo "idle ${GAP}s"
	sleep "$GAP"
	for i in $(seq 1 60); do
		[ "$(temp "$CPU_T")" -le "$START_MAX" ] && [ "$(temp "$GPU_T")" -le "$START_MAX" ] && return 0
		sleep 10
	done
	die "board did not cool to $((START_MAX / 1000)) C within 10 more minutes"
}

journal_clean() { # journal_clean <since> <dir>
	if journalctl -k --since "$1" --no-pager | grep -iE "$FAULTS" >"$2/gpu-faults.txt"; then return 1; fi
}

one() { # one <label> <case> <level> <seconds>
	local label=$1 case=$2 level=$3 secs=$4 dir pid app rc cpu gpu since rss scene
	local envs=()
	case $case in
	m-openslot) scene=mosaic-assembly; envs=(EXPERIENCE_RUNTIME_MOSAIC_MODE=OPEN_SLOT_PUZZLE) ;;
	m-video) scene=mosaic-assembly; envs=(EXPERIENCE_RUNTIME_MOSAIC_MODE=CHROMATIC_EXCAVATION) ;;
	m-tiles) scene=mosaic-assembly; envs=(EXPERIENCE_RUNTIME_MOSAIC_MODE=CHECKERBOARD_EXCHANGE) ;;
	s-shred-fx0) scene=shred-reconstruction; envs=(EXPERIENCE_RUNTIME_SHRED_MODE=shred EXPERIENCE_RUNTIME_SHRED_EFFECTS=0) ;;
	s-shred-fx2) scene=shred-reconstruction; envs=(EXPERIENCE_RUNTIME_SHRED_MODE=shred EXPERIENCE_RUNTIME_SHRED_EFFECT_POOL=pixel_sorting,edge_glow) ;;
	s-recursive-fx0) scene=shred-reconstruction; envs=(EXPERIENCE_RUNTIME_SHRED_MODE=recursive EXPERIENCE_RUNTIME_SHRED_EFFECTS=0) ;;
	s-recursive-fx1) scene=shred-reconstruction; envs=(EXPERIENCE_RUNTIME_SHRED_MODE=recursive EXPERIENCE_RUNTIME_SHRED_EFFECT_POOL=pixel_sorting) ;;
	s-recursive-fx2) scene=shred-reconstruction; envs=(EXPERIENCE_RUNTIME_SHRED_MODE=recursive EXPERIENCE_RUNTIME_SHRED_EFFECT_POOL=pixel_sorting,edge_glow) ;;
	*) die "unknown case $case" ;;
	esac
	if [ $scene = mosaic-assembly ]; then
		envs+=(EXPERIENCE_RUNTIME_MOSAIC_SCENE=1 EXPERIENCE_RUNTIME_MOSAIC_TIERS=1 EXPERIENCE_RUNTIME_MOSAIC_SEED=20261114)
	else
		envs+=(EXPERIENCE_RUNTIME_SHRED_SCENE=1 EXPERIENCE_RUNTIME_SHRED_TIERS=1 EXPERIENCE_RUNTIME_SHRED_SEED=20261113)
	fi
	dir="$OUT/$label"
	mkdir -p "$dir/hud" || die "cannot create $dir"
	printf '{ "renderQuality": "%s", "launchFullscreen": false, "sceneAutoCycle": { "enabled": false, "durationSeconds": 120 }, "modeAutoCycle": { "enabled": false, "durationSeconds": 60 }, "mediaAutoCycle": { "enabled": false, "durationSeconds": 30 } }\n' "$level" >"$dir/settings.json"
	echo "$secs" >"$dir/window.txt"
	echo "$case $level" >"$dir/case.txt"
	echo "cooling before:$(cooling)" >"$dir/cooling.txt"
	echo "== $label ($((LEAD + secs))s, last ${secs}s measured)"
	since=$(date '+%Y-%m-%d %H:%M:%S')
	(cd "$SKETCH/bin" && exec env -u EXPERIENCE_RUNTIME_MOSAIC_QUALITY -u EXPERIENCE_RUNTIME_SHRED_QUALITY -u EXPERIENCE_RUNTIME_VITALS_SYNTHETIC "${envs[@]}" \
		EXPERIENCE_RUNTIME_INSTALLATION_SETTINGS="$dir/settings.json" \
		EXPERIENCE_RUNTIME_FULLSCREEN=0 \
		EXPERIENCE_RUNTIME_VIDEO_STARTUP_MEDIA_ID=$CLIP \
		EXPERIENCE_RUNTIME_VIDEO_DWELL=900,900 \
		GALLIUM_HUD=fps GALLIUM_HUD_PERIOD=0 GALLIUM_HUD_DUMP_DIR="$dir/hud" \
		timeout -k 10 $((LEAD + secs)) "$BIN") >"$dir/app.log" 2>&1 &
	pid=$!
	trap 'kill -TERM $pid 2>/dev/null; die "interrupted"' INT TERM
	while kill -0 $pid 2>/dev/null; do
		cpu=$(temp "$CPU_T") && gpu=$(temp "$GPU_T") || { kill -TERM $pid; die "$label: temperature sensor unreadable"; }
		app=$(pgrep -P $pid | head -1)
		rss=$(awk '/^VmRSS/{print $2}' "/proc/${app:-$pid}/status" 2>/dev/null)
		echo "$(date +%s) $cpu $gpu ${rss:-0} $(awk '/^MemAvailable/{print $2}' /proc/meminfo)" >>"$dir/temps.txt"
		if [ "$cpu" -ge $CPU_LIMIT ] || [ "$gpu" -ge $GPU_LIMIT ]; then
			kill -TERM $pid
			die "$label: temperature limit (CPU $cpu, GPU $gpu)"
		fi
		journal_clean "$since" "$dir" || { kill -TERM $pid; die "$label: GPU fault, see $dir/gpu-faults.txt"; }
		sleep 2
	done
	wait $pid
	rc=$?
	trap - INT TERM
	sleep 15 # the earlier Optical Lens fault appeared at shutdown
	journal_clean "$since" "$dir" || die "$label: GPU fault at or after shutdown, see $dir/gpu-faults.txt"
	echo "cooling after:$(cooling)" >>"$dir/cooling.txt"
	[ $rc -eq 124 ] || die "$label: app ended early (exit $rc), see $dir/app.log"
	grep -E "\[ *(error|fatal) *\]" "$dir/app.log" >"$dir/errors.txt" && die "$label: app errors, see $dir/errors.txt"
	grep -q "starting the full experience" "$dir/app.log" || die "$label: still on the splash screen, see $dir/app.log"
	grep -q "render-scale levels enabled" "$dir/app.log" || die "$label: levels not enabled in this binary"
	grep AdaptiveQuality "$dir/app.log" >"$dir/quality.txt"
	grep -E "FAILED|\(fallback\)|inactive for \"$scene\": legacy" "$dir/quality.txt" && die "$label: quality level not applied"
	if [ "$level" != original ]; then
		grep -qF -- "\"$scene\" -> $level (fixed setting)" "$dir/quality.txt" || die "$label: no confirmation of level $level"
	fi
	[ -s "$dir/hud/fps" ] || die "$label: no frame log"
	echo "ok: $(wc -l <"$dir/hud/fps") frame samples, last CPU/GPU $(tail -1 "$dir/temps.txt" | cut -d' ' -f2,3)"
}

report() {
	python3 -I - "$1" <<'PY'
import glob, os, re, sys
rows = {}
print("%-34s %6s %7s %7s %7s %5s %5s %7s %-6s %-6s %s" % ("run", "frames", "med ms", "p95 ms", "p99 ms", "CPU C", "GPU C", "RSS MiB", "P95<=66", "MED<=50", "effects 0/1/2 % of window"))
for d in sorted(glob.glob(os.path.join(sys.argv[1], "*", ""))):
    try:
        v = [float(l.split()[-1]) for l in open(d + "hud/fps") if l.strip()]
        t = [l.split() for l in open(d + "temps.txt")]
        window = float(open(d + "window.txt").read())
        case, level = open(d + "case.txt").read().split()
        log = open(d + "app.log", errors="replace").read()
    except (OSError, ValueError) as e:
        print(d, "unreadable:", e)
        continue
    ms, total = [], 0.0
    for x in reversed(v):
        if x <= 0:
            continue
        ms.append(1000.0 / x)
        total += ms[-1]
        if total >= window * 1000:
            break
    if total < window * 1000:
        print(d, "too few samples")
        continue
    ms.sort()
    q = lambda p: ms[min(len(ms) - 1, int(p * len(ms)))]
    fx = ""
    ev = [(float(m.group(2)), int(m.group(1))) for m in re.finditer(r"effects drawn (\d) \[.*?\] at ([\d.]+) s", log)]
    if ev:  # scene time; the measured window is about the last `window` seconds of the run
        end = 15.0 + window
        share = [0.0, 0.0, 0.0]
        for i, (at, n) in enumerate(ev):
            nxt = ev[i + 1][0] if i + 1 < len(ev) else end
            share[n] += max(0.0, min(nxt, end) - max(at, end - window))
        fx = "/".join("%.0f" % (100 * s / window) for s in share)
    name = os.path.basename(d[:-1])
    rows.setdefault(case, {}).setdefault(name.split("-", 1)[0], {})[level] = (q(.5), q(.95))
    print("%-34s %6d %7.2f %7.2f %7.2f %5.1f %5.1f %7.0f %-6s %-6s %s" % (name, len(ms), q(.5), q(.95), q(.99),
          max(int(r[1]) for r in t) / 1000, max(int(r[2]) for r in t) / 1000, max(int(r[3]) for r in t) / 1024,
          "yes" if q(.95) <= 1000 / 15 else "NO", "yes" if q(.5) <= 50 else "NO", fx))
print("\nProposed gate per step: median at least 5 % better than the next higher level in BOTH orders, p95 at most 2 % worse.")
for case, passes in sorted(rows.items()):
    for hi, lo in (("original", "balanced"), ("balanced", "performance")):
        pairs = [(p[hi], p[lo]) for p in passes.values() if hi in p and lo in p]
        if len(pairs) < 2:
            continue
        gain = [100 * (1 - l[0] / h[0]) for h, l in pairs]
        p95 = [100 * (l[1] / h[1] - 1) for h, l in pairs]
        ok = all(g >= 5 for g in gain) and all(x <= 2 for x in p95)
        print("%-18s %-11s over %-9s median gain %s %%  p95 change %s %%  -> %s" % (case, lo, hi,
              ", ".join("%.1f" % g for g in gain), ", ".join("%+.1f" % x for x in p95), "meets" if ok else "DOES NOT meet"))
PY
}

start_batch() {
	check
	OUT="$HOME/qtest-results/scale-$1-$(date +%Y%m%d-%H%M%S)"
	mkdir -p "$OUT" || die "cannot create $OUT"
	sha256sum "$BIN" "$SKETCH"/src/{MosaicAssemblyScene,ShredReconstructionScene}.cpp "$SKETCH"/src/RenderScale*.h | tee "$OUT/sha256.txt"
	check >"$OUT/board.txt"
}

case $CMD in
check) check ;;
smoke)
	start_batch smoke
	one A-m-openslot-performance m-openslot performance 15
	report "$OUT"
	echo "results: $OUT"
	;;
screen)
	start_batch screen
	for c in m-openslot m-video m-tiles s-shred-fx0 s-shred-fx2 s-recursive-fx0 s-recursive-fx1 s-recursive-fx2; do
		cool_down
		one "A-$c-original" $c original "$SECS"
	done
	report "$OUT"
	echo "results: $OUT"
	;;
paired)
	shift 2
	[ $# -gt 0 ] || die "name at least one case"
	start_batch paired
	for pass in A B; do
		if [ $pass = A ]; then levels="original balanced performance"; else levels="performance balanced original"; fi
		for c in "$@"; do
			for l in $levels; do
				cool_down
				one "$pass-$c-$l" "$c" $l "$SECS"
			done
		done
	done
	report "$OUT"
	echo "results: $OUT"
	;;
report) report "${3:?results dir}" ;;
*) die "unknown command $CMD" ;;
esac
