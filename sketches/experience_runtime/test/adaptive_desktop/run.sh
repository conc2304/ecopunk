#!/bin/bash
# Builds and runs the adaptive-quality DESKTOP harness (macOS). Opens a window.
#   usage: run.sh <output dir> [off cycles defaults real optical optical-off]
# Needs a completed app build: make Release APPNAME=experience_runtime_adaptive
# The harness reuses that build's objects and exact compiler/linker commands,
# replacing main.o and ofApp.o, and links into its own bundle under bin/ so that
# bin/data resolves. Installation settings go to <output dir>, never bin/data.
# Deletes nothing: files it produces are overwritten on the next run.
set -eu
SKETCH=$(cd "$(dirname "$0")/../.." && pwd)
OUT=$(mkdir -p "$1" && cd "$1" && pwd); shift
MODES=${*:-"off cycles defaults real optical optical-off"}
APP=experience_runtime_adaptive
HARNESS=experience_runtime_adaptive_harness
cd "$SKETCH"

WORK=$(mktemp -d) # build intermediates; only logs, settings and images go to the output dir
DRY="$WORK/dry-run.txt"
# -B -n prints the commands without running them.
make -n -B Release APPNAME=$APP > "$DRY" 2>/dev/null
COMPILE=$(grep -E '^c\+\+ .*-c src/ExperienceRuntime\.cpp' "$DRY" | head -1)
LINK=$(grep -E "^ *c\+\+ .*-o bin/$APP .*src/main\.o" "$DRY" | head -1)
[ -n "$COMPILE" ] && [ -n "$LINK" ] || { echo "could not extract the build commands from $DRY" >&2; exit 2; }

OBJ="$WORK/adaptive_desktop_harness.o"
CMD=$(echo "$COMPILE" | sed -E "s# -MMD -MP -MF [^ ]+ -MT[^ ]+##; s# -o [^ ]+\.o # -o $OBJ #; s#-c src/ExperienceRuntime\.cpp#-Isrc -c test/adaptive_desktop/adaptive_desktop_harness.cpp#")
eval "$CMD"

BUNDLE="bin/$HARNESS.app/Contents"
mkdir -p "$BUNDLE/MacOS" "$BUNDLE/Resources"
cp "bin/$APP.app/Contents/Info.plist" "$BUNDLE/Info.plist"
cp -R "bin/$APP.app/Contents/Resources/." "$BUNDLE/Resources/"
# Same executable name as the app: Info.plist names it.
CMD=$(echo "$LINK" | sed -E "s#obj/osx/Release/src/main\.o#$OBJ#; s#obj/osx/Release/src/ofApp\.o##; s#-o bin/$APP #-o $BUNDLE/MacOS/$APP #")
eval "$CMD" > "$WORK/link.log" 2>&1 || { cat "$WORK/link.log" >&2; exit 2; }
BIN="$SKETCH/$BUNDLE/MacOS/$APP"
shasum -a 256 "$BIN"

status=0
for mode in $MODES; do
	printf '{ "renderQuality": "dynamic", "sceneAutoCycle": { "enabled": false, "durationSeconds": 120 }, "modeAutoCycle": { "enabled": false, "durationSeconds": 60 }, "mediaAutoCycle": { "enabled": true, "durationSeconds": 30 } }\n' > "$OUT/settings-$mode.json"
	flag=1; [ "$mode" = off ] && flag=0
	tiers=0; [ "$mode" = optical ] && tiers=1
	echo "== $mode"
	if env -u EXPERIENCE_RUNTIME_VITALS_SYNTHETIC -u EXPERIENCE_RUNTIME_OPTICAL_DISABLED_MODES -u EXPERIENCE_RUNTIME_OPTICAL_START_MODE \
		-u EXPERIENCE_RUNTIME_MOSAIC_TIERS -u EXPERIENCE_RUNTIME_SHRED_TIERS -u EXPERIENCE_RUNTIME_MOSAIC_QUALITY -u EXPERIENCE_RUNTIME_SHRED_QUALITY \
		EXPERIENCE_RUNTIME_ADAPTIVE_QUALITY="$flag" \
		EXPERIENCE_RUNTIME_OPTICAL_TIERS="$tiers" \
		EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_QUALITY=pisafe \
		EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_RASTER=row-cache \
		"$BIN" "$mode" "$OUT" > "$OUT/$mode.log" 2>&1; then r=0; else r=$?; status=1; fi
	echo "exit=$r"
	grep -E "FAIL|RESULT" "$OUT/$mode.log" | tail -20 || true
done
exit $status
