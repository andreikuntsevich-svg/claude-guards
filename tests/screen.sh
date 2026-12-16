#!/bin/sh
# Optional visual regression test with a private tmux server. Never calls Claude.
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
name="guard-check-$$"
test_tmux() { tmux -L "$name" -f /dev/null "$@"; }
finish() {
  test_tmux kill-server 2>/dev/null || true
  rm -f "$work/claude" "$work/pid"
  rmdir "$work"
}
trap finish EXIT
cat > "$work/claude" <<'STUB'
#!/bin/sh
echo "$PPID" > "$WORK/pid"
if [ "$1" = "--session-id" ]; then
  printf '\033[?1049h\033[?25l\033[7m\033[10;3HSTALE_FRAME\033[?2026h'
else
  printf 'RESUMED_ONLY\n'
fi
while true; do sleep 1; done
STUB
chmod +x "$work/claude"
# Limit PATH to the mock and system commands. No real claude binary is available.
test_tmux new-session -d -x 72 -y 18 -s guard "cd '$PWD' && export WORK='$work' PATH='$work:/usr/bin:/bin' && exec ./claude-guard"
for i in 1 2 3 4 5; do
  if test -s "$work/pid"; then break; fi
  sleep 1
done
kill -USR1 "$(cat "$work/pid")"
sleep 1
paused=$(test_tmux capture-pane -pt guard)
printf '%s\n' "$paused"
echo "$paused" | grep -Fq 'Claude Code  ·  Paused'
echo "$paused" | grep -Fq 'Send "Continue where you left off." to the saved session?'
echo "$paused" | grep -Fq 'send + Enter'
echo "$paused" | grep -Fq 'Quit without sending'
if echo "$paused" | grep -q STALE_FRAME; then exit 1; fi
test_tmux send-keys -t guard send Enter
sleep 1
resumed=$(test_tmux capture-pane -pt guard)
printf '%s\n' "$resumed"
echo "$resumed" | grep -q RESUMED_ONLY
if echo "$resumed" | grep -Eq 'Paused|send \+ Enter|STALE_FRAME'; then exit 1; fi
