#!/bin/bash
# Copy the Pi's device-local assets (assets/local: uploaded clips, their Blob presets, clip-activity, thumbnails)
# to this checkout, for review or to promote clips into the deployed set. Never deletes anything on either side.
# Configuration: scripts/deploy.local.env (same as deploy.sh).
#
# Usage:
#   scripts/pull-device-assets.sh [--dry-run]
#
# Copies into <repo>/assets/local (ignored by git, never deployed). To make a clip part of the deployed set,
# re-ingest it for the repo: python3 tools/ingest/ingest_media.py assets/local/media/<clip>.mp4
# (its Blob preset is calibrated again and its mediaId changes, because the deployed id has no "local/" prefix).
# Afterwards delete the clip on the Pi.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

RSYNC_FLAGS=(-avz --no-times --itemize-changes)
for arg in "$@"; do
    case "$arg" in
        --dry-run) RSYNC_FLAGS+=(--dry-run) ;;
        -h|--help) sed -n '2,12p' "${BASH_SOURCE[0]}"; exit 0 ;;
        *) echo "Unknown argument: $arg" >&2; exit 1 ;;
    esac
done

ENV_FILE="$SCRIPT_DIR/deploy.local.env"
[[ -f "$ENV_FILE" ]] || { echo "Missing configuration: $ENV_FILE" >&2; exit 1; }
# shellcheck disable=SC1090
source "$ENV_FILE"
: "${REMOTE_USER:?REMOTE_USER not set}"
: "${REMOTE_HOST:?REMOTE_HOST not set}"
: "${REMOTE_PATH:?REMOTE_PATH not set}"
REMOTE_PATH="${REMOTE_PATH%/}"

mkdir -p "$REPO_ROOT/assets/local"
rsync "${RSYNC_FLAGS[@]}" "$REMOTE_USER@$REMOTE_HOST:$REMOTE_PATH/assets/local/" "$REPO_ROOT/assets/local/"
