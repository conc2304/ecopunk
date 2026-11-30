#!/bin/bash
# Builds and runs the Mosaic / Shred render-scale DESKTOP harness (macOS). Opens a window.
#   usage: run_scale.sh <output dir> [scale scale-off scale-legacy]
# Needs a completed app build: make Release APPNAME=experience_runtime_adaptive
# Needs git: the pre-change scene sources come from REF_COMMIT (override with REF_REPO if this tree has no history).
# Reuses that build's objects and exact compiler/linker commands. Deletes nothing.
set -eu
SKETCH=$(cd "$(dirname "$0")/../.." && pwd)
OUT=$(mkdir -p "$1" && cd "$1" && pwd); shift
MODES=${*:-"scale scale-off scale-legacy"}
APP=experience_runtime_adaptive
HARNESS=experience_runtime_scale_harness
REF_COMMIT=${REF_COMMIT:-fc05858}
CLIP=${CLIP:-media.auto.497121bc} # Forest_Canopy.mp4, so that runs compare the same material
REF_REPO=${REF_REPO:-$SKETCH}
cd "$SKETCH"

WORK=$(mktemp -d)
DRY="$WORK/dry-run.txt"
make -n -B Release APPNAME=$APP > "$DRY" 2>/dev/null
COMPILE=$(grep -E '^c\+\+ .*-c src/ExperienceRuntime\.cpp' "$DRY" | head -1)
LINK=$(grep -E "^ *c\+\+ .*-o bin/$APP .*src/main\.o" "$DRY" | head -1)
[ -n "$COMPILE" ] && [ -n "$LINK" ] || { echo "could not extract the build commands from $DRY" >&2; exit 2; }

# Pre-change scenes, renamed.
mkdir -p "$WORK/ref"
for pair in MosaicAssemblyScene:MosaicRefScene ShredReconstructionScene:ShredRefScene; do
	old=${pair%:*}; new=${pair#*:}
	for ext in h cpp; do
		git -C "$REF_REPO" show "$REF_COMMIT:sketches/experience_runtime/src/$old.$ext" | sed "s/$old/$new/g" > "$WORK/ref/$new.$ext"
	done
done

compile() { # compile <source> <object>
	local cmd
	cmd=$(echo "$COMPILE" | sed -E "s# -MMD -MP -MF [^ ]+ -MT[^ ]+##; s# -o [^ ]+\.o # -o $2 #; s#-c src/ExperienceRuntime\.cpp#-Isrc -I$WORK/ref -c $1#")
	eval "$cmd"
}
compile test/adaptive_desktop/render_scale_harness.cpp "$WORK/render_scale_harness.o"
compile "$WORK/ref/MosaicRefScene.cpp" "$WORK/MosaicRefScene.o"
compile "$WORK/ref/ShredRefScene.cpp" "$WORK/ShredRefScene.o"

BUNDLE="bin/$HARNESS.app/Contents"
mkdir -p "$BUNDLE/MacOS" "$BUNDLE/Resources"
cp "bin/$APP.app/Contents/Info.plist" "$BUNDLE/Info.plist"
cp -R "bin/$APP.app/Contents/Resources/." "$BUNDLE/Resources/"
CMD=$(echo "$LINK" | sed -E "s#obj/osx/Release/src/main\.o#$WORK/render_scale_harness.o $WORK/MosaicRefScene.o $WORK/ShredRefScene.o#; s#obj/osx/Release/src/ofApp\.o##; s#-o bin/$APP #-o $BUNDLE/MacOS/$APP #")
eval "$CMD" > "$WORK/link.log" 2>&1 || { cat "$WORK/link.log" >&2; exit 2; }
BIN="$SKETCH/$BUNDLE/MacOS/$APP"
shasum -a 256 "$BIN"

status=0
for mode in $MODES; do
	printf '{ "renderQuality": "original", "sceneAutoCycle": { "enabled": false, "durationSeconds": 120 }, "modeAutoCycle": { "enabled": false, "durationSeconds": 60 }, "mediaAutoCycle": { "enabled": false, "durationSeconds": 30 } }\n' > "$OUT/settings-$mode.json"
	gates=1; [ "$mode" = scale-off ] && gates=0
	legacy=; [ "$mode" = scale-legacy ] && legacy=pi
	echo "== $mode"
	if env -u EXPERIENCE_RUNTIME_VITALS_SYNTHETIC -u EXPERIENCE_RUNTIME_MOSAIC_SEED -u EXPERIENCE_RUNTIME_SHRED_SEED \
		-u EXPERIENCE_RUNTIME_MOSAIC_MODE -u EXPERIENCE_RUNTIME_SHRED_MODE -u EXPERIENCE_RUNTIME_SHRED_EFFECTS \
		-u EXPERIENCE_RUNTIME_MOSAIC_AUTOCYCLE -u EXPERIENCE_RUNTIME_SHRED_AUTOCYCLE \
		EXPERIENCE_RUNTIME_ADAPTIVE_QUALITY=1 \
		EXPERIENCE_RUNTIME_VIDEO_STARTUP_MEDIA_ID="$CLIP" EXPERIENCE_RUNTIME_VIDEO_DWELL=900,900 \
		EXPERIENCE_RUNTIME_MOSAIC_TIERS="$gates" EXPERIENCE_RUNTIME_SHRED_TIERS="$gates" \
		EXPERIENCE_RUNTIME_MOSAIC_QUALITY="$legacy" EXPERIENCE_RUNTIME_SHRED_QUALITY="$legacy" \
		"$BIN" "$mode" "$OUT" > "$OUT/$mode.log" 2>&1; then r=0; else r=$?; status=1; fi
	echo "exit=$r"
	grep -E "FAIL|RESULT" "$OUT/$mode.log" | tail -40 || true
done
exit $status
