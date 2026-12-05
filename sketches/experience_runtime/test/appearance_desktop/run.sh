#!/bin/bash
# Builds and runs the Admin > Appearance DESKTOP harness (macOS). Opens a window.
#   usage: run.sh <output dir> [previews|verify|restart]
# Needs a completed app build (make Release). Reuses its objects and exact compiler/linker
# commands, replacing main.o and ofApp.o, and links into its own bundle under bin/ so that
# bin/data resolves. Settings go to <output dir>, never bin/data.
set -eu
SKETCH=$(cd "$(dirname "$0")/../.." && pwd)
OUT=$(mkdir -p "$1" && cd "$1" && pwd)
APP=experience_runtime
HARNESS=experience_runtime_appearance_harness
cd "$SKETCH"

WORK=$(mktemp -d)
DRY="$WORK/dry-run.txt"
make -n -B Release > "$DRY" 2>/dev/null
COMPILE=$(grep -E '^c\+\+ .*-c src/ExperienceRuntime\.cpp' "$DRY" | head -1)
LINK=$(grep -E "^ *c\+\+ .*-o bin/$APP .*src/main\.o" "$DRY" | head -1)
[ -n "$COMPILE" ] && [ -n "$LINK" ] || { echo "could not extract the build commands from $DRY" >&2; exit 2; }

OBJ="$WORK/appearance_harness.o"
CMD=$(echo "$COMPILE" | sed -E "s# -MMD -MP -MF [^ ]+ -MT[^ ]+##; s# -o [^ ]+\.o # -o $OBJ #; s#-c src/ExperienceRuntime\.cpp#-Isrc -c test/appearance_desktop/appearance_harness.cpp#")
eval "$CMD"

BUNDLE="bin/$HARNESS.app/Contents"
mkdir -p "$BUNDLE/MacOS" "$BUNDLE/Resources"
cp "bin/$APP.app/Contents/Info.plist" "$BUNDLE/Info.plist"
cp -R "bin/$APP.app/Contents/Resources/." "$BUNDLE/Resources/"
CMD=$(echo "$LINK" | sed -E "s#obj/osx/Release/src/main\.o#$OBJ#; s#obj/osx/Release/src/ofApp\.o##; s#-o bin/$APP #-o $BUNDLE/MacOS/$APP #")
eval "$CMD" > "$WORK/link.log" 2>&1 || { cat "$WORK/link.log" >&2; exit 2; }

FRESH='{ "sceneAutoCycle": { "enabled": false, "durationSeconds": 120 }, "modeAutoCycle": { "enabled": false, "durationSeconds": 60 }, "mediaAutoCycle": { "enabled": false, "durationSeconds": 30 } }'
case "${2:-verify}" in
	restart|rotation2|shuffle2) [ -f "$OUT/settings.json" ] || printf '%s\n' "$FRESH" > "$OUT/settings.json" ;; # these continue a previous run
	*) printf '%s\n' "$FRESH" > "$OUT/settings.json" ;;
esac
r=0
MODE=${2:-verify}
"$SKETCH/$BUNDLE/MacOS/$APP" "$OUT" "$MODE" > "$OUT/harness.log" 2>&1 || r=$?
echo "exit=$r"
grep -E "\[harness\]" "$OUT/harness.log" | grep -E "FAIL|RESULT|ok  |inventory|restart|opening|preview|P1" || true
exit $r
