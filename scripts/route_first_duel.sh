#!/usr/bin/env bash
# The headless route bot: from boot to the first duel (Simon McMooran's practice duel, its tutorial), no cheats.
#   scripts/route_first_duel.sh [out dir]   (default build/route)
# Writes the pad script it plays (first_duel.pad), the run's log and the checkpoint pictures, and fails unless the run
# reaches its last frame. Fresh memory cards in memory (no --card-dir): no save is read or written.
#
# The route (game frames, 60 a second; the pad script holds each button 4 frames):
#     600  START   skips the opening movie, to the title
#    1000  START   the title, to the main menu
#    1300  CROSS   NEW GAME (the story's opening)
#    1800- CROSS   every 40 frames through the story text, to Simon McMooran
#    4500  CROSS   the name entry: "A"
#    4560  START   the name entry ends (Edt)
#    4700- CROSS   Simon's text, to "Play a Practice Duel"
#    7100  START   Play a Practice Duel (this menu enters with START)
#    7200- CROSS   the duel's tutorial (from about frame 7600: the board, Dark Magician the deck leader)
# Checkpoints captured: 1100 main menu, 2100 story, 4521 name entry, 7050 practice duel menu, 7700 and 9000 the duel.
source "$(dirname "$0")/common.sh"
cd "$ROOT"
OUT="${1:-$ROOT/build/route}"
BIN="$GAME_BUILD/duelists$EXE"
[ -x "$BIN" ] || { echo "missing $BIN; build the window target (duelists) first"; exit 1; }
mkdir -p "$OUT"
rm -f "$OUT"/frame_*.png
PAD="$OUT/first_duel.pad"
{
    printf '600:START/4\n1000:START/4\n1300:CROSS/4\n'
    for ((f = 1800; f < 4360; f += 40)); do echo "$f:CROSS/4"; done
    printf '4500:CROSS/4\n4560:START/4\n'
    for ((f = 4700; f < 7000; f += 40)); do echo "$f:CROSS/4"; done
    printf '7100:START/4\n'
    for ((f = 7200; f < 9200; f += 40)); do echo "$f:CROSS/4"; done
} > "$PAD"
FRAMES=9200
caps=()
for f in 1100 2100 4521 7050 7700 9000; do caps+=(--capture-frame "$f"); done
"$BIN" --hidden --frames "$FRAMES" --pad-script "$PAD" --capture-dir "$OUT" "${caps[@]}" > "$OUT/route.log" 2>&1 || true
grep "end=" "$OUT/route.log" || true
grep -q "end=frame limit $FRAMES reached" "$OUT/route.log" || { echo "route: the run did not reach frame $FRAMES"; exit 1; }
ls "$OUT"/frame_*.png
echo "route: frame $FRAMES reached; look at the checkpoint pictures above (the last two: the practice duel's board)"
