#!/usr/bin/env bash
# The headless runner: scripts/run.sh [--frames N] [...]; DOTR_WINDOW_RUN=1 runs the window build instead.
source "$(dirname "$0")/common.sh"
cd "$ROOT"
BIN="$GAME_BUILD/dotr-headless$EXE"
[ -n "${DOTR_WINDOW_RUN:-}" ] && BIN="$GAME_BUILD/duelists$EXE"
[ -x "$BIN" ] || { echo "missing $BIN; run scripts/build_runtime.sh first"; exit 1; }
exec "$BIN" "$@"
