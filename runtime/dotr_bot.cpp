// The campaign bot (DOTR_BOT=1, a test tool): a pad input that plays the campaign from the map on, reading the game's
// RAM. Off unless asked for; the pad script (--pad-script) plays as usual until the bot's first frame (DOTR_BOT_FROM,
// default 0), and the bot's presses replace it from then.
//
// What it reads (docs/RECOMP_NOTES.md, "The campaign bot"):
//   0x299ed4  byte   the map place the cursor is on (the last one it was on: it stays when the cursor leaves it)
//   0x299e52  u16[]  a place's duel won (1), by place id
//   0x32a3a0  float  the map cursor's x on the screen (0x32a3a8 its z): it changes when the map takes the d-pad
//   0x317b1a  u16    the enemy's life points in a duel (DOTR_BOT_WIN=1: held at 0, every duel won at once). The
//                    Lancastrian side's: the Yorkist side's enemy is at 0x3177ca, the other duelist's block (0x350
//                    bytes before). DOTR_BOT_WIN=york holds that one.
//   0x33f576  u16    the deck's cost (DC): a duelist refuses a deck over his limit ("Exceeded DC Level!", the
//                    Necromancer's 795 against the starting deck's 822). DOTR_BOT_DC=<decimal>: held at that value
//
// Two modes. Advance: a 40-frame cycle that moves every screen on (CROSS for words and menus; SQUARE, TRIANGLE and
// CIRCLE stop the slot machine's reels after a duel), with a 2-frame RIGHT at its start: if the map's cursor moves, the
// map is up. Map: the cursor sweeps the map in spirals out and back (holding the d-pad; the map scrolls under it) until it comes onto
// a place whose duel is not won and that was not tried, then CROSS. A place tried and the map back with no new win
// (a place that only talks, or that is not open yet) is not tried again until a win.
#include "dotr_port.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <vector>

namespace dotr
{
    namespace
    {
        using bozo::libs::PadInputState;

        constexpr uint32_t kHover = 0x299ed4, kBeaten = 0x299e52, kCursorX = 0x32a3a0, kCursorZ = 0x32a3a8,
                           kEnemyLp = 0x317b1a, kYorkEnemyLp = 0x3177ca, kDeckCost = 0x33f576;
        constexpr int kPlaces = 32;

        struct Leg
        {
            uint16_t button;
            uint32_t frames;
        };

        class Bot final : public bozo::libs::PadInput
        {
        public:
            Bot(bozo::libs::PadInput *inner, uint8_t *ram) : inner_(inner), ram_(ram)
            {
                const char *from = std::getenv("DOTR_BOT_FROM");
                from_ = from ? std::strtoull(from, nullptr, 10) : 0;
                const char *win = std::getenv("DOTR_BOT_WIN");
                win_ = win && (std::strcmp(win, "1") == 0 || std::strcmp(win, "york") == 0);
                enemyLp_ = win && std::strcmp(win, "york") == 0 ? kYorkEnemyLp : kEnemyLp;
                debug_ = std::getenv("DOTR_BOT_DEBUG") != nullptr;
                if (const char *dc = std::getenv("DOTR_BOT_DC"))
                    deckCost_ = std::atoi(dc);
            }

            void read(uint32_t frame, int player, PadInputState &out) override
            {
                if (inner_)
                    inner_->read(frame, player, out);
                if (player != 0 || frame < from_)
                    return;
                static int s_reads = 0;
                if (debug_ && s_reads++ < 8)
                    std::printf("[dotr:bot] read: frame %u player %d\n", frame, player);
                if (debug_ && frame % 600 == 0 && frame != frame_)
                    std::printf("[dotr:bot] read at frame %u (map %d)\n", frame, map_ ? 1 : 0);
                if (frame != frame_)
                    step(frame);
                out.connected = true;
                out.buttons = held_;
                out.lx = held_ & bozo::libs::kPadLeft ? 0x00 : held_ & bozo::libs::kPadRight ? 0xff : 0x80;
                out.ly = held_ & bozo::libs::kPadUp ? 0x00 : held_ & bozo::libs::kPadDown ? 0xff : 0x80;
                out.pressure.fill(0);
                for (size_t i = 0; i < out.pressure.size(); ++i)
                    if (held_ & bozo::libs::kPadPressureOrder[i])
                        out.pressure[i] = 0xff;
            }

        private:
            // The sweep: a square spiral out from where the cursor is (the map opens on the player's place, and the
            // places a win opens are its neighbours), in frames (the game reads the pad every other frame), then the
            // same legs back the other way: the cursor ends where it began. Each sweep that finds nothing is twice as
            // wide (kFirstLegs, up to kMaxLegs). A spiral only out left the cursor far out (the Yorkist side's map,
            // London next to Windsor never passed over), and the next one began there.
            void buildSweep(int legs)
            {
                using namespace bozo::libs;
                const uint16_t dirs[4] = {kPadRight, kPadDown, kPadLeft, kPadUp};
                std::vector<Leg> out;
                for (int k = 0, n = 2; k < legs; ++k, n += k % 2 == 0 ? 2 : 0)
                    out.push_back({dirs[k % 4], static_cast<uint32_t>(n)});
                sweep_.clear();
                for (const Leg &l : out)
                    sweep_.push_back(l), sweep_.push_back({0, 1});
                for (auto l = out.rbegin(); l != out.rend(); ++l)
                    sweep_.push_back({dirs[(std::find(dirs, dirs + 4, l->button) - dirs + 2) % 4], l->frames}),
                        sweep_.push_back({0, 1});
                sweepLegs_ = legs;
            }

            float f32(uint32_t a) const
            {
                float v;
                std::memcpy(&v, ram_ + a, 4);
                return v;
            }
            uint16_t u16(uint32_t a) const
            {
                uint16_t v;
                std::memcpy(&v, ram_ + a, 2);
                return v;
            }
            int wins() const
            {
                int n = 0;
                for (int i = 0; i < kPlaces; ++i)
                    n += u16(kBeaten + 2 * i) != 0;
                return n;
            }

            void step(uint32_t frame)
            {
                frame_ = frame;
                if (win_)
                {
                    const uint16_t zero = 0;
                    std::memcpy(ram_ + enemyLp_, &zero, 2);
                }
                if (deckCost_ >= 0)
                {
                    const uint16_t dc = static_cast<uint16_t>(deckCost_);
                    std::memcpy(ram_ + kDeckCost, &dc, 2);
                }
                held_ = 0;
                if (map_)
                    mapStep(frame);
                else
                    advanceStep(frame);
            }

            void advanceStep(uint32_t frame)
            {
                const uint32_t p = (frame - t0_) % 40, cycle = (frame - t0_) / 40;
                const bool probe = frame >= quietUntil_;
                // Two probes a cycle: 3 frames of the d-pad (right, then left: a cursor at the screen's edge moves
                // back), the cursor looked at 6 frames later. The second comes just before CROSS: on the map, CROSS
                // would take the place under the cursor (after a duel: the same place, its duel again).
                // The game reads the pad every other frame (30 a second): a phase is a range, seen once per cycle.
                if (cycle != probeCycle_)
                    probeCycle_ = cycle, probed_ = 0;
                if (probe && probed_ == 0 && p < 4)
                    held_ = bozo::libs::kPadRight;
                if (probe && probed_ == 1 && p >= 26 && p < 30)
                    held_ = bozo::libs::kPadLeft;
                if ((probed_ == 0 && p < 2) || (probed_ == 1 && p >= 26 && p < 28 && p0Seen_ != cycle))
                    probeX_ = f32(kCursorX), probeZ_ = f32(kCursorZ), p0Seen_ = p >= 26 ? cycle : p0Seen_;
                const bool check = (probed_ == 0 && p >= 8) || (probed_ == 1 && p >= 34);
                if (check)
                {
                    const bool right = probed_ == 0;
                    ++probed_;
                    const float dx = f32(kCursorX) - probeX_, dz = f32(kCursorZ) - probeZ_;
                    if (debug_ && probe)
                        std::printf("[dotr:bot] frame %u: probe %s dx %g dz %g\n", frame, right ? "right" : "left", dx, dz);
                    // The map's cursor moves the way it was pushed, and only that way (a duel's or a result's camera
                    // moving changes both)
                    if (probe && (right ? dx > 1.0f : dx < -1.0f) && dz > -0.01f && dz < 0.01f)
                    {
                        enterMap(frame);
                        return;
                    }
                }
                if (p >= 10 && p < 14)
                    held_ = bozo::libs::kPadSquare;
                else if (p >= 16 && p < 20)
                    held_ = bozo::libs::kPadTriangle;
                else if (p >= 20 && p < 24)
                    held_ = bozo::libs::kPadCircle;
                else if (p >= 36)
                    held_ = bozo::libs::kPadCross;
            }

            void enterMap(uint32_t frame)
            {
                const int w = wins();
                if (target_ >= 0)
                {
                    if (w > winsAtTarget_)
                    {
                        std::printf("[dotr:bot] frame %u: the map, place %d won (%d wins)\n", frame, target_, w);
                        tried_.clear();
                    }
                    else
                    {
                        std::printf("[dotr:bot] frame %u: the map, place %d gave no duel won\n", frame, target_);
                        tried_.insert(target_);
                    }
                }
                else
                    std::printf("[dotr:bot] frame %u: the map (%d wins)\n", frame, w);
                target_ = -1;
                map_ = true;
                buildSweep(kFirstLegs);
                leg_ = 0;
                legFrame_ = 0;
                lastHover_ = ram_[kHover];
                hoverAt_ = frame;
                chosen_ = -1;
            }

            void mapStep(uint32_t frame)
            {
                const int hover = ram_[kHover];
                if (chosen_ >= 0)
                {
                    // Over the place: let the cursor settle, then CROSS.
                    if (frame - chosenAt_ >= 8 && frame - chosenAt_ < 12)
                        held_ = bozo::libs::kPadCross;
                    if (frame - chosenAt_ >= 12)
                    {
                        std::printf("[dotr:bot] frame %u: place %d chosen\n", frame, chosen_);
                        target_ = chosen_;
                        winsAtTarget_ = wins();
                        map_ = false;
                        t0_ = frame;
                        quietUntil_ = frame + 900; // its words and the duel's start: no map probe meanwhile
                    }
                    return;
                }
                if (hover != lastHover_)
                {
                    lastHover_ = hover;
                    hoverAt_ = frame;
                    if (hover < kPlaces && u16(kBeaten + 2 * hover) == 0 && !tried_.count(hover))
                    {
                        chosen_ = hover;
                        chosenAt_ = frame;
                        std::printf("[dotr:bot] frame %u: on place %d\n", frame, hover);
                        return;
                    }
                }
                // A sweep over with no place: a wider one, from where it began.
                if (leg_ >= sweep_.size() && sweepLegs_ < kMaxLegs)
                {
                    buildSweep(std::min(sweepLegs_ * 2, kMaxLegs));
                    leg_ = 0;
                    legFrame_ = 0;
                }
                // The widest sweep over with no place, or the hover the same for a long while (the story went on from
                // the map on its own: a scene whose words need CROSS): back to advancing, every place open again.
                if (leg_ >= sweep_.size() || frame - hoverAt_ > 12000)
                {
                    std::printf("[dotr:bot] frame %u: %s: back to advancing, all places open\n", frame,
                                leg_ >= sweep_.size() ? "the sweep found no place to go" : "no new place for a while");
                    tried_.clear();
                    map_ = false;
                    t0_ = frame;
                    quietUntil_ = frame + 600;
                    return;
                }
                // Not the map any more (the cursor still through a whole leg's pushes): back to advancing.
                const float x = f32(kCursorX), z = f32(kCursorZ);
                // (the push given at the read before: the sweep's last leg's button)
                const bool pushed = leg_ < sweep_.size() && sweep_[leg_].button != 0 && legFrame_ > 0;
                const bool moved = x != lastX_ || z != lastZ_;
                stillReads_ = pushed && !moved ? stillReads_ + 1 : pushed ? 0 : stillReads_;
                if (pushed && moved)
                    stuckLegs_ = 0;
                lastX_ = x, lastZ_ = z;
                // A leg against the map's edge: on to the next one. Four legs in a row (every way) the cursor still:
                // not the map.
                if (stillReads_ > 40 && ++stuckLegs_ < 4)
                {
                    stillReads_ = 0;
                    ++leg_, legFrame_ = 0;
                    return;
                }
                if (stillReads_ > 40)
                {
                    stuckLegs_ = 0;
                    tried_.clear();
                    std::printf("[dotr:bot] frame %u: the cursor does not move: not the map\n", frame);
                    map_ = false;
                    stillReads_ = 0;
                    t0_ = frame;
                    quietUntil_ = frame + 300;
                    return;
                }
                held_ = sweep_[leg_].button;
                if (++legFrame_ >= sweep_[leg_].frames)
                    ++leg_, legFrame_ = 0;
            }

            bozo::libs::PadInput *inner_;
            uint8_t *ram_;
            uint64_t from_ = 0;
            bool win_ = false, debug_ = false;
            int deckCost_ = -1;
            uint32_t frame_ = ~0u;
            uint16_t held_ = 0;
            bool map_ = false;
            float lastX_ = 0, lastZ_ = 0;
            int stillReads_ = 0, stuckLegs_ = 0;
            uint32_t t0_ = 0, quietUntil_ = 0;
            float probeX_ = 0, probeZ_ = 0;
            uint32_t probeCycle_ = ~0u, p0Seen_ = ~0u;
            int probed_ = 0;
            uint32_t enemyLp_ = kEnemyLp;
            static constexpr int kFirstLegs = 32, kMaxLegs = 128;
            int sweepLegs_ = kFirstLegs;
            std::vector<Leg> sweep_;
            size_t leg_ = 0;
            uint32_t legFrame_ = 0;
            int lastHover_ = -1, chosen_ = -1, target_ = -1, winsAtTarget_ = 0;
            uint32_t chosenAt_ = 0, hoverAt_ = 0;
            std::set<int> tried_;
        };
    } // namespace

    bozo::libs::PadInput *installBot(bozo::libs::PadInput *inner, uint8_t *ram)
    {
        const char *on = std::getenv("DOTR_BOT");
        if (!on || *on != '1')
            return inner;
        static Bot bot(inner, ram);
        std::printf("[dotr:bot] on\n");
        return &bot;
    }
} // namespace dotr
