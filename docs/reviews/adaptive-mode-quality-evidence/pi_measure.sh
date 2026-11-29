#!/bin/bash
# ROCK Pi quality-tier measurement. Run ON the Pi, from the isolated test copy.
#   pi_measure.sh <test copy root> check    read-only prerequisites
#   pi_measure.sh <test copy root> smoke    one 90 s run, 15 s measured
#   pi_measure.sh <test copy root> run      18 runs, 120 s measured each, 300 s idle gaps
# Every run first waits through the app's 60 s splash screen plus 15 s of warm-up;
# the report uses only the final measured seconds of each frame log.
#   pi_measure.sh <test copy root> modes [0-6 ...]  Optical Lens modes (default: all seven),
#                           60 s measured, 180 s gaps. Each at original; rising bubbles (3) and
#                           pill rows (5) also at balanced and performance
#   pi_measure.sh <test copy root> report <results dir>
# Verdict: PASS15 = 95 % of frames at 15 fps or better (p95 <= 66.7 ms); TARGET20 = median at
# 20 fps or better (<= 50 ms).
# Stops everything at CPU 80 C, GPU 78 C, a Panfrost kernel fault, an app error or
# an early exit. No retries. Writes only under ~/qtest-results. Deletes nothing.
set -u
ROOT=${1:?test copy root}
CMD=${2:?check, smoke, run or report}
SKETCH="$ROOT/sketches/experience_runtime"
BIN="$SKETCH/bin/experience_runtime"
CLIP=media.auto.497121bc # Forest_Canopy.mp4
CPU_LIMIT=80000
GPU_LIMIT=78000
GAP=${GAP:-300}
LEAD=75 # 60 s splash (SplashApp.h) + 15 s warm-up
export DISPLAY=${DISPLAY:-:0}

die() { echo "STOP: $*" >&2; exit 1; }

zone() { # zone <type> -> path of its temp file
	local z
	for z in /sys/class/thermal/thermal_zone*; do
		[ "$(cat "$z/type" 2>/dev/null)" = "$1" ] && { echo "$z/temp"; return 0; }
	done
	return 1
}

check() {
	[ -x "$BIN" ] || die "no executable at $BIN (build first)"
	CPU_T=$(zone cpu-thermal) || die "no cpu-thermal zone"
	GPU_T=$(zone gpu-thermal) || die "no gpu-thermal zone"
	journalctl -k -n 1 --no-pager 2>/dev/null | grep -qv "No entries" || die "kernel log not readable (journalctl -k)"
	pgrep -x experience_runt >/dev/null && die "experience_runtime is already running; stop it first"
	[ -f "$ROOT/assets/shared/media/Forest_Canopy.mp4" ] || die "test clip missing"
	[ -d "$SKETCH/bin/data/fonts" ] || die "bin/data missing (copy it from the installation)"
	echo "board: $(tr -d '\0' </proc/device-tree/model 2>/dev/null)"
	echo "CPU $(($(cat "$CPU_T") / 1000)) C, GPU $(($(cat "$GPU_T") / 1000)) C, display $DISPLAY"
}

one() { # one <label> <measured seconds> <renderQuality> <expected profile or -> <env...>
	local label=$1 secs=$2 quality=$3 expect=$4
	shift 4
	local dir="$OUT/$label" pid rc cpu gpu since
	mkdir -p "$dir/hud" || die "cannot create $dir"
	printf '{ "renderQuality": "%s", "launchFullscreen": false, "sceneAutoCycle": { "enabled": false, "durationSeconds": 120 }, "modeAutoCycle": { "enabled": false, "durationSeconds": 60 }, "mediaAutoCycle": { "enabled": false, "durationSeconds": 30 } }\n' "$quality" >"$dir/settings.json"
	echo "$secs" >"$dir/window.txt"
	echo "== $label ($((LEAD + secs))s, last ${secs}s measured)"
	since=$(date '+%Y-%m-%d %H:%M:%S')
	(cd "$SKETCH/bin" && exec env "$@" \
		EXPERIENCE_RUNTIME_INSTALLATION_SETTINGS="$dir/settings.json" \
		EXPERIENCE_RUNTIME_FULLSCREEN=0 \
		EXPERIENCE_RUNTIME_VIDEO_STARTUP_MEDIA_ID=$CLIP \
		EXPERIENCE_RUNTIME_VIDEO_DWELL=900,900 \
		GALLIUM_HUD=fps GALLIUM_HUD_PERIOD=0 GALLIUM_HUD_DUMP_DIR="$dir/hud" \
		timeout -k 10 $((LEAD + secs)) "$BIN") >"$dir/app.log" 2>&1 &
	pid=$!
	trap 'kill -TERM $pid 2>/dev/null; die "interrupted"' INT TERM
	while kill -0 $pid 2>/dev/null; do
		cpu=$(cat "$CPU_T")
		gpu=$(cat "$GPU_T")
		echo "$(date +%s) $cpu $gpu" >>"$dir/temps.txt"
		if [ "$cpu" -ge $CPU_LIMIT ] || [ "$gpu" -ge $GPU_LIMIT ]; then
			kill -TERM $pid
			die "$label: temperature limit (CPU $cpu, GPU $gpu)"
		fi
		if journalctl -k --since "$since" --no-pager | grep -iE "panfrost.*(fault|timeout|reset)" >"$dir/gpu-faults.txt"; then
			kill -TERM $pid
			die "$label: GPU fault, see $dir/gpu-faults.txt"
		fi
		sleep 2
	done
	wait $pid
	rc=$?
	trap - INT TERM
	journalctl -k --since "$since" --no-pager | grep -iE "panfrost.*(fault|timeout|reset)" >"$dir/gpu-faults.txt" && die "$label: GPU fault"
	[ $rc -eq 124 ] || die "$label: app ended early (exit $rc), see $dir/app.log"
	grep -E "\[ *(error|fatal) *\]" "$dir/app.log" >"$dir/errors.txt" && die "$label: app errors, see $dir/errors.txt"
	grep -q "starting the full experience" "$dir/app.log" || die "$label: still on the splash screen, see $dir/app.log"
	grep AdaptiveQuality "$dir/app.log" >"$dir/quality.txt"
	grep -E "FAILED|\(fallback\)" "$dir/quality.txt" && die "$label: quality level not applied"
	if [ "$expect" != - ]; then
		grep -qF -- "-> $expect (fixed setting)" "$dir/quality.txt" || die "$label: no confirmation of level $expect"
	fi
	[ -s "$dir/hud/fps" ] || die "$label: no frame log (GALLIUM_HUD did not write $dir/hud/fps)"
	echo "ok: $(wc -l <"$dir/hud/fps") frame samples, last CPU/GPU $(tail -1 "$dir/temps.txt" | cut -d' ' -f2,3)"
}

OPT="EXPERIENCE_RUNTIME_OPTICAL_SCENE=1 EXPERIENCE_RUNTIME_OPTICAL_TIERS=1"
PHC="EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_SCENE=1 EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_PRESET=0 EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_RASTER=row-cache"

optical() { # optical <pass> <mode number> <name> <tier>
	local expect=-
	[ "$4" = balanced ] && expect=balanced
	[ "$4" = performance ] && expect=aggressive
	one "$1-$3-$4" 120 "$4" "$expect" $OPT EXPERIENCE_RUNTIME_OPTICAL_START_MODE="$2"
}

contours() { # contours <pass> <desktop|640|480>
	case $2 in
	desktop) one "$1-contours-desktop" 120 original - $PHC EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_QUALITY=desktop ;;
	640) one "$1-contours-640x360" 120 original - $PHC EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_QUALITY=pisafe ;;
	480) one "$1-contours-480x270" 120 balanced balanced $PHC EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_QUALITY=pisafe ;;
	esac
}

gap() { echo "idle ${GAP}s"; sleep "$GAP"; }

report() {
	python3 - "$1" <<'PY'
import glob, os, sys
print("%-32s %7s %8s %8s %8s %6s %6s  %-6s %-8s" % ("run", "frames", "med ms", "p95 ms", "p99 ms", "CPU C", "GPU C", "PASS15", "TARGET20"))
for d in sorted(glob.glob(os.path.join(sys.argv[1], "*", ""))):
    try:
        v = [float(l.split()[-1]) for l in open(d + "hud/fps") if l.strip()]
        t = [l.split() for l in open(d + "temps.txt")]
        window = float(open(d + "window.txt").read())
    except (OSError, ValueError) as e:
        print(d, "unreadable:", e)
        continue
    ms, total = [], 0.0
    for x in reversed(v):  # newest first, until the measured window is filled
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
    print("%-32s %7d %8.2f %8.2f %8.2f %6.1f %6.1f  %-6s %-8s" % (os.path.basename(d[:-1]), len(ms), q(.5), q(.95), q(.99),
          max(int(r[1]) for r in t) / 1000, max(int(r[2]) for r in t) / 1000,
          "yes" if q(.95) <= 1000 / 15 else "NO", "yes" if q(.5) <= 50 else "NO"))
    try:  # the drawing method the app last reported
        paths = [l.split("render path ", 1)[1].strip() for l in open(d + "app.log", errors="replace") if "render path " in l]
        if paths:
            print("    " + paths[-1])
    except OSError:
        pass
PY
}

case $CMD in
check) check ;;
smoke)
	check
	OUT="$HOME/qtest-results/smoke-$(date +%Y%m%d-%H%M%S)"
	one smoke 15 balanced balanced $OPT EXPERIENCE_RUNTIME_OPTICAL_START_MODE=3
	echo "first frame samples:"
	head -3 "$OUT/smoke/hud/fps"
	echo "results: $OUT"
	;;
run)
	check
	OUT="$HOME/qtest-results/run-$(date +%Y%m%d-%H%M%S)"
	mkdir -p "$OUT" && sha256sum "$BIN" | tee "$OUT/binary.sha256"
	for pass in A B; do
		if [ $pass = A ]; then tiers="original balanced performance"; sizes="desktop 640 480"; else tiers="performance balanced original"; sizes="480 640 desktop"; fi
		for t in $tiers; do optical $pass 3 bubbles "$t"; gap; done
		for t in $tiers; do optical $pass 5 pills "$t"; gap; done
		for s in $sizes; do
			contours $pass "$s"
			gap
		done
	done
	report "$OUT"
	echo "results: $OUT"
	;;
modes)
	check
	shift 2
	list=${*:-0 1 2 3 4 5 6}
	OUT="$HOME/qtest-results/modes-$(date +%Y%m%d-%H%M%S)"
	mkdir -p "$OUT" && sha256sum "$BIN" | tee "$OUT/binary.sha256"
	names=(portrait specimen drift bubbles metaballs pills bounce)
	GAP=${MODES_GAP:-180}
	for m in $list; do
		case $m in [0-6]) ;; *) die "unknown mode $m" ;; esac
		tiers=original
		[ "$m" = 3 ] || [ "$m" = 5 ] && tiers="original balanced performance"
		for t in $tiers; do
			expect=-
			[ "$t" = balanced ] && expect=balanced
			[ "$t" = performance ] && expect=aggressive
			one "$m-${names[$m]}-$t" 60 "$t" "$expect" $OPT EXPERIENCE_RUNTIME_OPTICAL_START_MODE="$m"
			gap
		done
	done
	report "$OUT"
	echo "results: $OUT"
	;;
report) report "${3:?results dir}" ;;
*) die "unknown command $CMD" ;;
esac
