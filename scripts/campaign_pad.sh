# The pad script of scripts/route_campaign_first.sh (boot to the map after Keith, about frame 71500), on stdout: shared
# with scripts/route_campaign_end.sh, whose bot goes on from there.
campaign_first_pad() {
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
}
