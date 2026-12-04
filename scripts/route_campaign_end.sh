#!/usr/bin/env bash
# The headless route bot, part three: from boot to the end of the game. scripts/route_campaign_first.sh's pad script
# plays to the map after Keith (about frame 71,500); from frame 71,600 the campaign bot (runtime/dotr_bot.cpp,
# DOTR_BOT=1) plays: it moves every screen on, and on the map takes the next place whose duel is not won. Test cheats
# win every duel at once (DOTR_BOT_WIN: the enemy's life points held at 0) and let any duelist take our deck
# (DOTR_BOT_DC: its cost held at 100; the Necromancer refuses a deck over 795). The bot's frames run fast forward.
#   scripts/route_campaign_end.sh [out dir]   (default build/route_campaign_end)
# The memory card is a folder (out dir/cards): the game saves there after the last duel; the script checks the save.
#
# What it went through when it was made (frames vary a little from run to run of the bot):
#    71600-          the bot: Pegasus, Ishtar, the Necromancer, ... (the map's places, one after another)
#   ~123600          10 wins; Seto at Stonehenge, "Obtained a Rose Card"
#   ~133300          the last duel won (duel id 20, 11 wins); the save to the memory card
#   ~136000-140000   the ending movie and the credits; the title screen by 144,000
source "$(dirname "$0")/common.sh"
source "$(dirname "$0")/campaign_pad.sh"
cd "$ROOT"
OUT="${1:-$ROOT/build/route_campaign_end}"
BIN="$GAME_BUILD/duelists$EXE"
[ -x "$BIN" ] || { echo "missing $BIN; build the window target (duelists) first"; exit 1; }
mkdir -p "$OUT"
rm -f "$OUT"/frame_*.png
rm -rf "$OUT/cards"
mkdir -p "$OUT/cards"
PAD="$OUT/campaign.pad"
campaign_first_pad > "$PAD"
FRAMES=160000
caps=()
for ((f = 72001; f < FRAMES; f += 4000)); do caps+=(--capture-frame "$f"); done
DOTR_BOT=1 DOTR_BOT_FROM=71600 DOTR_BOT_WIN=1 DOTR_BOT_DC=100 PS2X_FAST_FORWARD=0 PS2X_FAST_FORWARD_AT=71600-1000000 \
    "$BIN" --hidden --frames "$FRAMES" --pad-script "$PAD" --card-dir "$OUT/cards" --capture-dir "$OUT" "${caps[@]}" \
    > "$OUT/route.log" 2>&1 || true
grep -E "end=|dotr:bot\] frame .*won|EDMV" "$OUT/route.log" || true
grep -q "end=frame limit $FRAMES reached" "$OUT/route.log" || { echo "route: the run did not reach frame $FRAMES"; exit 1; }
grep -q 'EDMV' "$OUT/route.log" || { echo "route: the ending movie was not played"; exit 1; }
[ -s "$OUT/cards/mc0/BASLUS-20515/BASLUS-20515" ] || { echo "route: no save on the memory card"; exit 1; }
echo "route: the ending reached and the game saved; the last pictures should be the credits, then the title screen"
