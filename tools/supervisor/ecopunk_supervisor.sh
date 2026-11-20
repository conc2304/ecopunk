#!/usr/bin/env bash
# Ecopunk supervisor: keeps the experience running and hands over to the maintenance shell on request.
#
#   tools/supervisor/ecopunk_supervisor.sh /path/to/experience_runtime [args...]
#
# The experience and the maintenance shell are the SAME binary, never running at the same time:
#
#   experience exits 0   -> operator quit: the supervisor stops (code 0)
#   experience exits 75  -> "enter maintenance": run the binary with EXPERIENCE_RUNTIME_MAINTENANCE=1 (no scenes,
#                           no decoders, upload portal only), then start the experience again whatever the
#                           maintenance exit code was (so a maintenance crash can never leave the room dark)
#   experience crashes   -> restart with backoff (1,2,4,..30 s); more than CRASH_LIMIT crashes within CRASH_WINDOW
#                           seconds stops with code 1 instead of looping forever
#   SIGTERM / SIGINT     -> forwarded to the child; the supervisor then exits 0
#
# It never uses ssh/systemd by itself. To run it at boot, point a service manager at this script (see
# docs/media-upload-portal.md for a unit template; installing it is a human step).
# Tunables (env): ECOPUNK_CRASH_LIMIT (5), ECOPUNK_CRASH_WINDOW (120), ECOPUNK_BACKOFF_MAX (30),
#                 ECOPUNK_SUPERVISOR_LOG (default ~/.ecopunk-supervisor.log)

set -u
EXIT_MAINTENANCE=75
CRASH_LIMIT=${ECOPUNK_CRASH_LIMIT:-5}
CRASH_WINDOW=${ECOPUNK_CRASH_WINDOW:-120}
BACKOFF_MAX=${ECOPUNK_BACKOFF_MAX:-30}
LOG=${ECOPUNK_SUPERVISOR_LOG:-$HOME/.ecopunk-supervisor.log}

if [ $# -lt 1 ] || [ ! -x "$1" ]; then
  echo "usage: $0 /path/to/experience_runtime [args...]" >&2
  exit 2
fi
BIN=$1; shift

log() { printf '%s supervisor: %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" | tee -a "$LOG" >&2; }

child=0
stopping=0
on_term() {
  stopping=1
  [ "$child" -gt 0 ] && kill -TERM "$child" 2>/dev/null
}
trap on_term TERM INT

run() {   # run <label> [env assignments via env(1)] ; sets $rc
  local label=$1; shift
  "$@" &
  child=$!
  log "$label started (pid $child)"
  wait "$child"; rc=$?
  # a signal delivered to the supervisor interrupts wait; wait again for the real status
  while kill -0 "$child" 2>/dev/null; do wait "$child"; rc=$?; done
  child=0
  log "$label exited with $rc"
}

crashes=()   # epoch seconds of recent crashes
backoff=1
splash=${ECOPUNK_SPLASH:-1}   # 1: first launch shows the "press any key" splash (CLYZBY Fieldworks); 0: straight in
while :; do
  # The splash gates only the FIRST launch: restarts after a crash or maintenance must come up unattended.
  run experience env EXPERIENCE_RUNTIME_SUPERVISED=1 EXPERIENCE_RUNTIME_SPLASH="$splash" "$BIN" "$@"
  splash=0
  [ "$stopping" -eq 1 ] && exit 0
  case $rc in
    0) log "operator quit; supervisor done"; exit 0 ;;
    $EXIT_MAINTENANCE)
      backoff=1
      run maintenance env EXPERIENCE_RUNTIME_SUPERVISED=1 EXPERIENCE_RUNTIME_MAINTENANCE=1 "$BIN" "$@"
      [ "$stopping" -eq 1 ] && exit 0
      [ "$rc" -ne 0 ] && log "maintenance ended abnormally ($rc); starting the experience anyway"
      ;;
    *)
      now=$(date +%s)
      keep=()
      for t in ${crashes[@]+"${crashes[@]}"}; do [ $((now - t)) -le "$CRASH_WINDOW" ] && keep+=("$t"); done
      crashes=(${keep[@]+"${keep[@]}"} "$now")
      if [ "${#crashes[@]}" -gt "$CRASH_LIMIT" ]; then
        log "experience crashed ${#crashes[@]} times within ${CRASH_WINDOW}s; giving up (needs a human)"
        exit 1
      fi
      log "experience crashed (code $rc); restarting in ${backoff}s"
      sleep "$backoff"
      [ "$stopping" -eq 1 ] && exit 0
      backoff=$((backoff * 2)); [ "$backoff" -gt "$BACKOFF_MAX" ] && backoff=$BACKOFF_MAX
      ;;
  esac
done
