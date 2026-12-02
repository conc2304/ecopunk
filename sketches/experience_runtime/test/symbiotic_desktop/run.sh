#!/bin/bash
# Builds and runs the Symbiotic Optics DESKTOP harness (macOS). Opens a window.
#   usage: run.sh <output dir>
# Needs a completed app build: make Release
# Reuses that build's objects and compiler/linker commands, replacing main.o and ofApp.o, and links into its
# own bundle under bin/ so that bin/data resolves. Settings, logs and images go to the output dir.
set -eu
SKETCH=$(cd "$(dirname "$0")/../.." && pwd)
OUT=$(mkdir -p "$1" && cd "$1" && pwd)
APP=experience_runtime
BUNDLE_NAME=experience_runtime_symbiotic_harness
cd "$SKETCH"

WORK=$(mktemp -d)
DRY="$WORK/dry-run.txt"
make -n -B Release > "$DRY" 2>/dev/null # prints the commands without running them
COMPILE=$(grep -E '^c\+\+ .*-c src/ExperienceRuntime\.cpp' "$DRY" | head -1)
LINK=$(grep -E "^ *c\+\+ .*-o bin/$APP .*src/main\.o" "$DRY" | head -1)
[ -n "$COMPILE" ] && [ -n "$LINK" ] || { echo "could not extract the build commands from $DRY" >&2; exit 2; }

OBJ="$WORK/symbiotic_desktop_harness.o"
CMD=$(echo "$COMPILE" | sed -E "s# -MMD -MP -MF [^ ]+ -MT[^ ]+##; s# -o [^ ]+\.o # -o $OBJ #; s#-c src/ExperienceRuntime\.cpp#-Isrc -c test/symbiotic_desktop/symbiotic_desktop_harness.cpp#")
eval "$CMD"

BUNDLE="bin/$BUNDLE_NAME.app/Contents"
mkdir -p "$BUNDLE/MacOS" "$BUNDLE/Resources"
cp "bin/$APP.app/Contents/Info.plist" "$BUNDLE/Info.plist"
cp -R "bin/$APP.app/Contents/Resources/." "$BUNDLE/Resources/"
CMD=$(echo "$LINK" | sed -E "s#obj/osx/Release/src/main\.o#$OBJ#; s#obj/osx/Release/src/ofApp\.o##; s#-o bin/$APP #-o $BUNDLE/MacOS/$APP #")
eval "$CMD" > "$WORK/link.log" 2>&1 || { cat "$WORK/link.log" >&2; exit 2; }
BIN="$SKETCH/$BUNDLE/MacOS/$APP"
shasum -a 256 "$BIN"

printf '{ "renderQuality": "dynamic", "sceneAutoCycle": { "enabled": false, "durationSeconds": 120 }, "modeAutoCycle": { "enabled": false, "durationSeconds": 60 }, "mediaAutoCycle": { "enabled": false, "durationSeconds": 30 } }\n' > "$OUT/settings.json"
status=0
env -u EXPERIENCE_RUNTIME_SYMBIOTIC_START_MODE -u EXPERIENCE_RUNTIME_SYMBIOTIC_TIERS -u EXPERIENCE_RUNTIME_ADAPTIVE_QUALITY \
	"$BIN" "$OUT" > "$OUT/harness.log" 2>&1 || status=$?
echo "exit=$status"
grep -E "FAIL|RESULT" "$OUT/harness.log" | tail -30 || true
exit $status
