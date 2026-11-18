#!/usr/bin/env bash
# Tests the supervisor against a fake "experience" binary scripted from a plan file (one exit code per launch;
# the fake records whether it was started as maintenance). No display, no openFrameworks.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SUP=$HERE/ecopunk_supervisor.sh
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { if [ "$2" = "1" ]; then pass=$((pass+1)); echo "ok   - $1"; else fail=$((fail+1)); echo "FAIL - $1"; fi; }

fake() {   # fake <plan: "mode:code mode:code ..."> ; writes $T/bin and resets counters
  rm -f "$T/n" "$T/trace"
  echo "$1" > "$T/plan"
  cat > "$T/bin" <<'FAKE'
#!/usr/bin/env bash
T=$(dirname "$0")
n=$(cat "$T/n" 2>/dev/null || echo 0); n=$((n+1)); echo $n > "$T/n"
mode=exp; [ "${EXPERIENCE_RUNTIME_MAINTENANCE:-}" = 1 ] && mode=maint
step=$(cut -d' ' -f$n "$T/plan")
echo "$mode sup=${EXPERIENCE_RUNTIME_SUPERVISED:-} args=$*" >> "$T/trace"
case "$step" in
  hang) sleep 30 & wait; exit 0 ;;
  *) exit "${step#*:}" ;;
esac
FAKE
  chmod +x "$T/bin"
}
run_sup() { ECOPUNK_SUPERVISOR_LOG=$T/log ECOPUNK_BACKOFF_MAX=1 "$SUP" "$T/bin" "$@" >/dev/null 2>&1; echo $?; }

fake "exp:0"
rc=$(run_sup --flag); ok "operator quit (0) stops the supervisor with 0" "$([ "$rc" = 0 ] && echo 1 || echo 0)"
ok "experience runs supervised and receives its args" "$(grep -q 'exp sup=1 args=--flag' "$T/trace" && echo 1 || echo 0)"

fake "exp:75 maint:0 exp:0"
rc=$(run_sup)
ok "75 -> maintenance -> experience again, then clean stop" "$([ "$rc" = 0 ] && [ "$(cut -d' ' -f1 "$T/trace" | tr '\n' ' ')" = "exp maint exp " ] && echo 1 || echo 0)"

fake "exp:75 maint:9 exp:0"
rc=$(run_sup)
ok "a crashing maintenance shell still returns to the experience" "$([ "$rc" = 0 ] && [ "$(cut -d' ' -f1 "$T/trace" | tr '\n' ' ')" = "exp maint exp " ] && echo 1 || echo 0)"

fake "exp:139 exp:139 exp:0"
rc=$(run_sup)
ok "crashes are restarted" "$([ "$rc" = 0 ] && [ "$(wc -l < "$T/trace" | tr -d ' ')" = 3 ] && echo 1 || echo 0)"

fake "exp:1 exp:1 exp:1 exp:1 exp:1 exp:1 exp:1 exp:1 exp:1 exp:1"
rc=$(ECOPUNK_CRASH_LIMIT=3 run_sup)
ok "a crash loop stops (exit 1) instead of spinning forever" "$([ "$rc" = 1 ] && [ "$(wc -l < "$T/trace" | tr -d ' ')" -le 5 ] && echo 1 || echo 0)"

fake "hang"
ECOPUNK_SUPERVISOR_LOG=$T/log "$SUP" "$T/bin" >/dev/null 2>&1 &
sp=$!; sleep 1.2
kids=$(pgrep -P $sp | wc -l | tr -d ' ')
kill -TERM $sp; wait $sp; rc=$?
sleep 0.3
ok "SIGTERM to the supervisor ends it (0)" "$([ "$rc" = 0 ] && echo 1 || echo 0)"
ok "SIGTERM is forwarded: no child left running" "$([ "$kids" -ge 1 ] && [ -z "$(pgrep -f "$T/bin" || true)" ] && echo 1 || echo 0)"

echo "supervisor tests: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
