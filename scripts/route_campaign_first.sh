#!/usr/bin/env bash
# The headless route bot, part two: from boot through the practice duel (as scripts/route_first_duel.sh) into the
# campaign, to its first two real duels (Weevil Underwood at Chester, Keith at Towton) and back on the map after winning
# them. Each win uses a test cheat (DOTR_POKE, runtime/dotr_cheats.cpp): the enemy's life points, a 16-bit word at
# 0x317b1a, are set to 0 a few frames into the duel, and the game ends it with YOU WIN as if its LP had run out.
#   scripts/route_campaign_first.sh [out dir]   (default build/route_campaign)
# Fresh memory cards in memory (no --card-dir): no save is read or written.
#
# The route (game frames, 60 a second; the pad script holds each button 4 frames):
#     600- as route_first_duel.sh to the practice duel's start
#    7200- CROSS   every 40 frames: the practice duel, Simon's words after it
#   51600  START   "Select initial deck" (this menu enters with START; CROSS does not)
#   51800- CROSS   every 40 frames: the story, to the choice of side (about frame 56700)
#   56750- CROSS and START alternately every 20 frames: Side with Lancastrians, the campaign's opening
#  ~61800          the campaign map
#   62100  UP      the cursor to Chester
#   62200  CROSS   Chester: Weevil Underwood's words
#   63320- CROSS   every 40 frames through his words; the duel starts at about frame 64200 (forest)
#   64405- cheat   enemy LP = 0 until frame 64500; 64420- CROSS every 60 frames: YOU WIN (about frame 64650)
#   65100- SQUARE, TRIANGLE, CIRCLE, CROSS: the Graveyards Slot Machine after the duel, then the map
#  ~66500          the map again, "Master! Choose a destination.", 1 WIN 0 LOSS (Lancashire: Pegasus; Towton: Keith)
#   67100  RIGHT   the cursor to Towton
#   67200  CROSS   Towton: Keith's words
#   67300- CROSS   every 40 frames through them; the duel starts at about frame 68100 (wasteland)
#   68405- cheat   enemy LP = 0 until frame 68500 (the same address); 68420- CROSS every 60 frames: YOU WIN
#   69100- the slot machine, Keith's words, then the map (about frame 70700): 2 WIN 0 LOSS
# Checkpoints captured: 56600 the choice of side, 62001 the map, 63301 Weevil, 64400 the duel, 64661 YOU WIN, 65750
# Weevil's words after his loss (the slot machine comes before them), 67900 the map after the win, 68300 Keith's duel,
# 69300 the slot machine, 71900 the map after the second win.
source "$(dirname "$0")/common.sh"
cd "$ROOT"
OUT="${1:-$ROOT/build/route_campaign}"
BIN="$GAME_BUILD/duelists$EXE"
[ -x "$BIN" ] || { echo "missing $BIN; build the window target (duelists) first"; exit 1; }
mkdir -p "$OUT"
rm -f "$OUT"/frame_*.png
PAD="$OUT/campaign_first.pad"
{
    printf '600:START/4\n1000:START/4\n1300:CROSS/4\n'
    for ((f = 1800; f < 4360; f += 40)); do echo "$f:CROSS/4"; done
    printf '4500:CROSS/4\n4560:START/4\n'
    for ((f = 4700; f < 7000; f += 40)); do echo "$f:CROSS/4"; done
    printf '7100:START/4\n'
    for ((f = 7200; f < 51500; f += 40)); do echo "$f:CROSS/4"; done
    printf '51600:START/4\n'
    for ((f = 51800; f < 56700; f += 40)); do echo "$f:CROSS/4"; done
    for ((f = 56750; f < 61500; f += 40)); do echo "$f:CROSS/4"; echo "$((f + 20)):START/4"; done
    printf '62100:UP/4\n62200:CROSS/4\n'
    for ((f = 63320; f < 64000; f += 40)); do echo "$f:CROSS/4"; done
    for ((f = 64420; f < 64900; f += 60)); do echo "$f:CROSS/4"; done
    slot() { # the slot machine's three reels, then CROSS
        for ((f = $1; f < $2; f += 40)); do
            echo "$f:SQUARE/4"; echo "$((f + 10)):TRIANGLE/4"; echo "$((f + 20)):CIRCLE/4"; echo "$((f + 30)):CROSS/4"
        done
    }
    slot 65100 67000
    printf '67100:RIGHT/4\n67200:CROSS/4\n'
    for ((f = 67300; f < 68000; f += 40)); do echo "$f:CROSS/4"; done
    for ((f = 68420; f < 68900; f += 60)); do echo "$f:CROSS/4"; done
    slot 69100 71500
} > "$PAD"
FRAMES=72000
caps=()
for f in 56600 62001 63301 64400 64661 65750 67900 68300 69300 71900; do caps+=(--capture-frame "$f"); done
DOTR_POKE="317b1a=0/2@64405-64500,317b1a=0/2@68405-68500" "$BIN" --hidden --frames "$FRAMES" --pad-script "$PAD" --capture-dir "$OUT" \
    "${caps[@]}" > "$OUT/route.log" 2>&1 || true
grep -E "end=|dotr:cheat" "$OUT/route.log" || true
grep -q "end=frame limit $FRAMES reached" "$OUT/route.log" || { echo "route: the run did not reach frame $FRAMES"; exit 1; }
ls "$OUT"/frame_*.png
echo "route: frame $FRAMES reached; look at the checkpoint pictures above (the last: the map after the second win, 2 WIN)"
