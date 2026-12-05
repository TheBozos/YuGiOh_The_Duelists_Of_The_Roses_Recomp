#!/usr/bin/env bash
# The headless route bot on the Yorkist side: from boot to the other ending (EDMV_C5). scripts/route_campaign_first.sh's
# pad script up to the choice of side (about frame 56,700: "Which side will you choose?"), then "Side with Yorkists"
# (UP, START: "A wise choice... Welcome to the Rose Crusaders"), then from frame 57,700 the campaign bot
# (runtime/dotr_bot.cpp). DOTR_BOT_WIN=york holds the Yorkist side's enemy life points at 0 (the other duelist block:
# 0x3177ca, not 0x317b1a); DOTR_BOT_DC=100 holds the deck cost. The bot's frames run fast forward.
#   scripts/route_campaign_york.sh [out dir]   (default build/route_campaign_york)
# The memory card is a folder (out dir/cards): the game saves there after the last duel; the script checks the save.
#
# What it went through when it was made (frames vary a little from run to run of the bot):
#    57700-          the bot: Tea (Windsor, duel 11), London (12), ... (a place giving no duel is tried again later)
#   ~164700          9 wins; Seto's scene at Stonehenge
#   ~185400          the last duel won (duel id 21, 10 wins: Manawyddan fab Llyr); the save to the memory card
#   ~189300-196500   the ending movie (EDMV_C5: 121 s, the credits in it); the title screen by 200,000
source "$(dirname "$0")/common.sh"
source "$(dirname "$0")/campaign_pad.sh"
cd "$ROOT"
OUT="${1:-$ROOT/build/route_campaign_york}"
BIN="$GAME_BUILD/duelists$EXE"
[ -x "$BIN" ] || { echo "missing $BIN; build the window target (duelists) first"; exit 1; }
mkdir -p "$OUT"
rm -f "$OUT"/frame_*.png
rm -rf "$OUT/cards"
mkdir -p "$OUT/cards"
PAD="$OUT/campaign_york.pad"
{
    campaign_first_pad | awk -F: '$1 < 56700'
    for ((f = 56720; f < 57440; f += 40)); do echo "$f:CROSS/4"; done
    printf '57500:UP/4\n57540:START/4\n'
} > "$PAD"
FRAMES=204000
caps=()
for ((f = 58001; f < FRAMES; f += 4000)); do caps+=(--capture-frame "$f"); done
DOTR_BOT=1 DOTR_BOT_FROM=57700 DOTR_BOT_WIN=york DOTR_BOT_DC=100 PS2X_FAST_FORWARD=0 PS2X_FAST_FORWARD_AT=57700-1000000 \
    "$BIN" --hidden --frames "$FRAMES" --pad-script "$PAD" --card-dir "$OUT/cards" --capture-dir "$OUT" "${caps[@]}" \
    > "$OUT/route.log" 2>&1 || true
grep -E "end=|dotr:bot\] frame .*won \(|EDMV" "$OUT/route.log" || true
grep -q "end=frame limit $FRAMES reached" "$OUT/route.log" || { echo "route: the run did not reach frame $FRAMES"; exit 1; }
grep -q 'EDMV_C5' "$OUT/route.log" || { echo "route: the Yorkist ending movie was not played"; exit 1; }
[ -s "$OUT/cards/mc0/BASLUS-20515/BASLUS-20515" ] || { echo "route: no save on the memory card"; exit 1; }
echo "route: the Yorkist ending reached and the game saved; the last pictures should be the credits, then the title screen"
