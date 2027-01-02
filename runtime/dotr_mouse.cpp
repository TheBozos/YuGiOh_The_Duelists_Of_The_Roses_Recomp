// Point and click (dotr_mouse.h).
//
// The game has one function that tests the pad, 0x203a40 (a1 the mode, a2 the buttons): the addresses it is called
// from tell which screen is up, and the buttons asked for, what that screen takes. Each screen known here turns the
// pointer into that screen's own cursor; elsewhere the left button is CROSS (or what the screen asks for instead:
// START on the title), the right one CIRCLE and the wheel the d-pad.
//
//   screen          known by            its cursor
//   title menu      0x1aca94            0x317475 the row
//   NAME ENTRY      0x2391e4            0x1ed53c3 / c4 the column and row (dotr_names.cpp)
//   initial deck    0x239918            (LEFT, RIGHT, START)
//   a choice        0x239748            0x1ed53a8 the row (START takes it)
//   the map         0x238414            0x1ed0000 / 02 the hand's fingertip on the screen (s16; its
//                                       picture's centre 16, 17 further);
//                                       0x1ed0072 the SYSTEM icons: 0x1ed007a / 7c the column and row
//   HELP            0x237e4c            0x1ed546b the row
//   OPTION          0x1e40cc            0x3181c5 the row (dotr_menu.cpp)
//   Yes / No        kYesNo              (LEFT is always the left answer)
//   Build Deck      0x1b8a90            0x3181ed the side (3, 4), 0x3181ee / ef its row on the screen
//   a card's view   0x1c12f8            (the d-pad turns it, L1 / R1 the distance)
//   the duel        0x1ced54            0x3181e7 what it does: 0x43 the hand (0x3181df the card), 0x18, 0x1d and 0x3e the
//                                       field (0x3181d0 / d1 the square)
//   slot machine    0x2860a8            (SQUARE, TRIANGLE, CIRCLE: the reels)
//
// The field's squares are 50 apart, seven by seven about the origin; the view's matrix (0x32a2a0) puts them on the screen. The
// camera follows the cursor, so a square is clicked, not pointed at: the cursor walks to it; clicked again, CROSS. The
// duel's legend (0x1b3100: four rows of a button and a word from 0x291180, each word written by 0x1fd680, returning to
// 0x1b3570, s4 its entry, s1 / s5 its place) can be clicked: each row is its button.
//
// Cursors walked with the d-pad are those whose rows may not all be there (a hand, a deck's list).
#include "dotr_mouse.h"
#include "dotr_functions.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace dotr::mouse
{
    namespace
    {
        using namespace bozo::libs;

        struct Event
        {
            enum Kind { Move, Down, Up, Wheel } kind;
            float x = 0, y = 0;
            int n = 0; // the button, or the notches
            bool inside = true;
        };
        std::mutex g_mutex;
        std::deque<Event> g_events;
        std::atomic<bool> g_ownPointer{false};

        // The game's thread from here on.
        uint64_t g_frame = 0;
        std::map<uint32_t, uint64_t> g_tests; // the pad test's callers: the last frame each asked
        std::map<uint32_t, uint64_t> g_masks; // the buttons asked for, likewise

        float g_x = 320, g_y = 224; // the pointer on the picture, 640 x 448
        bool g_inside = false, g_movedNow = false, g_held[3] = {};

        struct Press
        {
            uint16_t buttons;
            int down, up;
        };
        std::deque<Press> g_presses;
        float g_handX = 0, g_handY = 0; // the map's hand, its fingertip
        uint16_t g_hold = 0; // held as long as the frame asks
        std::atomic<uint32_t> g_out{0};

        constexpr int kPressed = 3; // frames: the game reads the pad every other one

        void press(uint16_t buttons, int down = kPressed, int up = kPressed) { g_presses.push_back({buttons, down, up}); }

        bool recent(uint64_t at) { return at + 4 > g_frame; }
        bool seen(uint32_t ra)
        {
            const auto it = g_tests.find(ra);
            return it != g_tests.end() && recent(it->second);
        }
        // The game's own button halfword (0x203a40's masks) has its two bytes the other way round from the pad's.
        constexpr uint32_t kAskCross = 0x40, kAskSquare = 0x80, kAskStart = 0x800;
        bool asked(uint32_t mask)
        {
            for (const auto &[m, at] : g_masks)
                if ((m & mask) && recent(at))
                    return true;
            return false;
        }

        // -- the wide frame's pieces

        struct Piece { float x0, y0, x1, y1, anchor; };
        std::vector<Piece> g_piecesNext, g_pieces;
        // The pointer among the 2D: where the game drew what it is over.
        float flatX()
        {
            const Piece *best = nullptr;
            float area = 1e9f;
            for (const Piece &p : g_pieces)
                if (g_x >= p.x0 && g_x < p.x1 && g_y >= p.y0 && g_y < p.y1 && (p.x1 - p.x0) * (p.y1 - p.y0) < area)
                    best = &p, area = (p.x1 - p.x0) * (p.y1 - p.y0);
            return best ? best->anchor + (g_x - best->anchor) / 0.75f : g_x;
        }

        // -- a cursor walked to where the pointer is

        struct Walk
        {
            bool on = false;
            int column = 0, row = 0;   // the goal
            int fromColumn = -1, fromRow = -1, stuck = 0;
        };
        Walk g_walk;

        // One step a call, when no press is under way. `right` and `down`: the buttons that raise each. False: there.
        bool walk(int column, int row, uint16_t lessColumn, uint16_t moreColumn, uint16_t lessRow, uint16_t moreRow)
        {
            Walk &w = g_walk;
            if (!w.on || !g_presses.empty())
                return w.on;
            if (column == w.column && row == w.row)
                return w.on = false;
            if (column == w.fromColumn && row == w.fromRow)
            {
                // (the cursor may take a few frames to have moved)
                if (++w.stuck > 24)
                    return w.on = false;
                if (w.stuck % 12 != 0)
                    return true;
            }
            else
                w.stuck = 0;
            w.fromColumn = column, w.fromRow = row;
            press(column != w.column ? (column < w.column ? moreColumn : lessColumn) : (row < w.row ? moreRow : lessRow));
            return true;
        }
        void walkTo(int column, int row)
        {
            if (!g_walk.on || g_walk.column != column || g_walk.row != row)
                g_walk = {true, column, row, -1, -1, 0};
        }

        // -- the duel

        struct LegendRow { float x, y; uint16_t button; uint64_t at; };
        LegendRow g_legend[4] = {};

        uint16_t legendButton(uint32_t icon)
        {
            switch (icon)
            {
            case 0xf9: return kPadCross;
            case 0xf8: return kPadSquare;
            case 0xf7: return kPadTriangle;
            case 0xfa: return kPadCircle;
            case 0xff: return kPadStart;
            case 0x100: return kPadSelect;
            case 0x104: return kPadL1;
            case 0x105: return kPadR1;
            case 0x102: return kPadR1; // R1 / L1
            case 0x103: return kPadR2; // R2 / L2
            case 0x109: return kPadUp;
            default: return 0;
            }
        }

        void textSlot(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            if (ctx->r[31].uw[0] == 0x1b3570)
            {
                const int k = static_cast<int>(ctx->r[18].uw[0] & 3);
                uint16_t icon;
                std::memcpy(&icon, ram + (ctx->r[20].uw[0] & 0x1ffffff), 2);
                uint16_t button = legendButton(icon & 0x3ff);
                // (a row without a button goes on with the one above: "Loc / Ent")
                if (!button && k > 0 && g_legend[k - 1].at + 1 >= g_frame)
                    button = g_legend[k - 1].button;
                g_legend[k] = {static_cast<float>(ctx->r[17].sw[0]), static_cast<float>(ctx->r[21].sw[0]), button, g_frame};
            }
            func_0x1fd680(ram, ctx, rt);
        }

        struct Matrix { float m[4][4]; };
        bool project(const Matrix &v, float x, float z, float &sx, float &sy)
        {
            const float w = v.m[0][3] * x + v.m[2][3] * z + v.m[3][3];
            if (w < 1.0f)
                return false;
            sx = (v.m[0][0] * x + v.m[2][0] * z + v.m[3][0]) / w - 2048 + 320;
            sy = (v.m[0][1] * x + v.m[2][1] * z + v.m[3][1]) / w - 2048 + 224;
            return true;
        }
        // The square under the pointer: the view's ray met with the board (y 0).
        bool squareAt(const Matrix &v, float px, float py, int &column, int &row)
        {
            const float sx = px + 2048 - 320, sy = py + 2048 - 224;
            const float a = v.m[0][0] - sx * v.m[0][3], b = v.m[2][0] - sx * v.m[2][3], e = sx * v.m[3][3] - v.m[3][0];
            const float c = v.m[0][1] - sy * v.m[0][3], d = v.m[2][1] - sy * v.m[2][3], f = sy * v.m[3][3] - v.m[3][1];
            const float det = a * d - b * c;
            if (std::fabs(det) < 1e-3f)
                return false;
            const float x = (e * d - b * f) / det, z = (a * f - e * c) / det;
            if (v.m[0][3] * x + v.m[2][3] * z + v.m[3][3] < 1.0f)
                return false; // behind the eye: the sky
            column = static_cast<int>(std::lround(x / 50.0f)) + 3, row = static_cast<int>(std::lround(z / 50.0f)) + 3;
            return column >= 0 && column < 7 && row >= 0 && row < 7;
        }

        void duel(uint8_t *ram, const std::vector<Event> &events)
        {
            const float x = flatX(), y = g_y;
            const int doing = ram[0x3181e7];
            const bool hand = doing == 0x43, field = doing == 0x18 || doing == 0x1d || doing == 0x3e;
            const int column = ram[0x3181d0], row = ram[0x3181d1], card = ram[0x3181df];
            int over = -1;
            if (hand && y >= 126 && y < 306 && x >= 8)
                over = static_cast<int>((x - 8) / 125.8f);
            if (over > 4)
                over = -1;
            if (g_movedNow && over >= 0 && over != card)
                walkTo(over, 0);
            for (const Event &e : events)
            {
                if (e.kind == Event::Wheel)
                    press(e.n > 0 ? kPadUp : kPadDown);
                if (e.kind != Event::Down)
                    continue;
                if (e.n == Right)
                {
                    g_walk.on = false;
                    press(kPadCircle);
                    continue;
                }
                if (e.n == Middle)
                {
                    press(kPadTriangle);
                    continue;
                }
                bool taken = false;
                for (const LegendRow &r : g_legend)
                    if (r.button && r.at + 4 > g_frame && x >= r.x - 8 && x < r.x + 84 && y >= r.y && y < r.y + 22)
                        press(r.button), taken = true;
                if (taken)
                    continue;
                if (hand)
                {
                    if (over >= 0 && over == card)
                        press(kPadCross);
                    else if (over >= 0)
                        walkTo(over, 0);
                    continue;
                }
                if (field)
                {
                    Matrix v;
                    std::memcpy(&v, ram + 0x32a2a0, sizeof v);
                    int c, r;
                    // (the names' panel, at the bottom, and the life points are not the board)
                    if (y < 92 && (x < 205 || x > 435))
                        continue;
                    if (y >= 362 && !(c = 0, squareAt(v, g_x, y, c, r) && c == column && r == row))
                        continue;
                    if (!squareAt(v, g_x, y, c, r))
                        continue;
                    if (c == column && r == row)
                        press(kPadCross);
                    else
                        walkTo(c, r);
                    continue;
                }
                press(kPadCross);
            }
            if (hand)
                walk(card, 0, kPadLeft, kPadRight, 0, 0);
            else if (field && g_walk.on)
            {
                // Which way the d-pad takes the cursor: the board's sides as the camera sees them.
                Matrix v;
                std::memcpy(&v, ram + 0x32a2a0, sizeof v);
                float x0, y0, x1, y1;
                const float wx = (column - 3) * 50.0f, wz = (row - 3) * 50.0f;
                bool rightIsMore = false, downIsMore = false;
                if (project(v, wx, wz, x0, y0) && project(v, wx + 25.0f, wz, x1, y1))
                    rightIsMore = x1 > x0;
                if (project(v, wx, wz, x0, y0) && project(v, wx, wz + 25.0f, x1, y1))
                    downIsMore = y1 > y0;
                walk(column, row, rightIsMore ? kPadLeft : kPadRight, rightIsMore ? kPadRight : kPadLeft,
                     downIsMore ? kPadUp : kPadDown, downIsMore ? kPadDown : kPadUp);
            }
            else
                g_walk.on = false;
        }

        // -- the map

        constexpr uint32_t kHandX = 0x1ed0000, kHandY = 0x1ed0002, kSystem = 0x1ed0072, kIconColumn = 0x1ed007a,
                           kIconRow = 0x1ed007c;
        int16_t s16(const uint8_t *ram, uint32_t at) { int16_t v; std::memcpy(&v, ram + at, 2); return v; }
        void put16(uint8_t *ram, uint32_t at, int v) { const int16_t s = static_cast<int16_t>(v); std::memcpy(ram + at, &s, 2); }

        void map(uint8_t *ram, const std::vector<Event> &events)
        {
            const float x = flatX(), y = g_y;
            const bool system = ram[kSystem] != 0;
            // The SYSTEM icons, 36 apart: the game lights the one the hand is on (0x237a90 tests the hand's position, its
            // picture's corner, against their boxes at 0x298260) and CROSS opens it.
            int icon = -1;
            if (x >= 540 && x < 614 && y >= 356 && y < 428)
                icon = (x >= 576 ? 1 : 0) + (y >= 392 ? 2 : 0);
            if (system && g_movedNow && icon >= 0)
            {
                put16(ram, kIconColumn, icon & 1);
                put16(ram, kIconRow, icon >> 1);
            }
            if (!system && (g_inside || g_movedNow))
            {
                // Against the picture's sides the map scrolls, as when the hand is pushed there.
                const uint16_t sides = icon >= 0 ? 0 : static_cast<uint16_t>((g_x < 6 ? kPadLeft : g_x > 634 ? kPadRight : 0) |
                                                                            (g_y < 5 ? kPadUp : g_y > 443 ? kPadDown : 0));
                if (icon >= 0 && g_movedNow)
                {
                    put16(ram, kHandX, 558 + 36 * (icon & 1));
                    put16(ram, kHandY, 374 + 36 * (icon >> 1));
                }
                else if (g_movedNow || sides)
                {
                    put16(ram, kHandX, std::clamp(static_cast<int>(g_x), 0, 636));
                    put16(ram, kHandY, std::clamp(static_cast<int>(g_y), 0, 444));
                }
                g_hold |= sides;
            }
            for (const Event &e : events)
            {
                if (e.kind != Event::Down)
                    continue;
                if (e.n == Right)
                    press(kPadCircle);
                else if (e.n == Middle)
                    press(kPadStart);
                else if (system)
                    press(icon >= 0 ? kPadCross : kPadCircle);
                else
                {
                    press(0, 0, 4); // (the hand has just come there: the game sees it first)
                    press(kPadCross);
                }
            }
        }

        // -- the menus

        constexpr uint32_t kYesNo[] = {0x1ab4c0, 0x1ab6b0, 0x1e4458, 0x1c303c, 0x1c3124};

        void leftDefault()
        {
            press(asked(kAskCross) ? kPadCross : asked(kAskSquare) ? kPadSquare : asked(kAskStart) ? kPadStart : kPadCross);
        }

        void buildDeck(uint8_t *ram, const std::vector<Event> &events)
        {
            const float x = flatX(), y = g_y;
            const int side = ram[0x3181ed], row = static_cast<int8_t>(ram[side == 4 ? 0x3181ef : 0x3181ee]);
            const int overSide = x < 320 ? 3 : 4;
            const float left = overSide == 3 ? 8.0f : 328.0f, top = 112.0f + 54.0f * row;
            const int overRow = y >= 112 && y < 382 ? static_cast<int>((y - 112) / 54) : -1;
            // The line under the chosen card: MOVE, DETAIL, LEADER.
            const bool line = side == overSide && y >= top + 56 && y < top + 74;
            if (g_movedNow && overRow >= 0 && !line && (side != overSide || row != overRow))
                walkTo(overSide, overRow);
            for (const Event &e : events)
            {
                if (e.kind == Event::Wheel)
                    for (int k = 0; k < std::min(std::abs(e.n), 4); ++k)
                        press(e.n > 0 ? kPadUp : kPadDown);
                if (e.kind != Event::Down)
                    continue;
                if (e.n == Right)
                    press(kPadCircle);
                else if (e.n == Middle)
                    press(kPadTriangle);
                else if (line)
                    press(x < left + 104 ? kPadCross : x < left + 196 ? kPadTriangle : kPadStart);
                else if (overRow >= 0)
                {
                    if (side == overSide && row == overRow)
                        press(kPadCross);
                    else
                        walkTo(overSide, overRow);
                }
                else if (side != overSide && y >= 60)
                    press(overSide == 4 ? kPadRight : kPadLeft);
                else if (y >= 384) // the foot: the list on, the way out, the decks
                {
                    if (overSide == 3)
                        press(y < 404 ? kPadR1 : kPadCircle);
                    else
                        press(x < 550 ? kPadStart : y < 404 ? kPadR1 : kPadCircle);
                }
                else if (y >= 92) // the head: the list back
                    press(kPadL1);
                else if (y >= 64) // the order
                    press(x < left + 150 ? kPadL2 : kPadR2);
            }
            walk(side, row, kPadLeft, kPadRight, kPadUp, kPadDown);
        }

        void menus(uint8_t *ram, const std::vector<Event> &events)
        {
            const float x = flatX(), y = g_y;
            const bool title = seen(0x1aca94), names = seen(0x2391e4), deck = seen(0x239918), choice = seen(0x239748),
                       option = seen(0x1e40cc), card = seen(0x1c12f8), 
                       slots = seen(0x2860a8) || seen(0x28624c) || seen(0x2863b0); // (a stopped reel asks no more)
            const bool yesNo = std::any_of(std::begin(kYesNo), std::end(kYesNo), seen);
            const int titleRow = x >= 150 && x < 490 ? static_cast<int>(std::floor((y - 56) / 112.0f + 0.5f)) : -1;
            const bool onTitle = titleRow >= 0 && titleRow < 4 && std::fabs(y - 56 - 112.0f * titleRow) < 34;
            const int letter = static_cast<int>(std::floor((x - 78) / 32.0f)), line = static_cast<int>(std::floor((y - 143) / 36.2f));
            const bool onLetter = x >= 78 && letter < 15 && y >= 143 && line < 6;
            const int optionRow = static_cast<int>(std::floor((y - 119) / 40.0f));
            const bool onOption = x >= 50 && x < 590 && y >= 119 && optionRow < 5;
            const int choiceRow = y >= 172 && y < 215 ? 0 : y >= 215 && y < 262 ? 1 : -1;
            const bool help = seen(0x237e4c);
            const int helpRow = static_cast<int>(std::floor((y - 140) / 36.0f));
            const bool onHelp = x >= 140 && x < 495 && y >= 140 && helpRow < 5;
            static int s_half = 0;
            if (g_movedNow)
            {
                if (title && onTitle)
                    ram[0x317475] = static_cast<uint8_t>(titleRow);
                if (names && onLetter && !ram[0x1ed53ca])
                    ram[0x1ed53c3] = static_cast<uint8_t>(letter), ram[0x1ed53c4] = static_cast<uint8_t>(line);
                if (help && onHelp)
                    ram[0x1ed546b] = static_cast<uint8_t>(helpRow);
                if (option && onOption)
                    ram[0x3181c5] = static_cast<uint8_t>(optionRow);
                if (choice && choiceRow >= 0 && x >= 130 && x < 510)
                    ram[0x1ed53a8] = static_cast<uint8_t>(choiceRow);
                if (yesNo && std::fabs(x - 320) > 10 && std::fabs(x - 320) < 200 && (x < 320 ? -1 : 1) != s_half)
                {
                    s_half = x < 320 ? -1 : 1;
                    press(s_half < 0 ? kPadLeft : kPadRight);
                }
            }
            if (!yesNo)
                s_half = 0;
            if (card && g_held[Left] && g_movedNow)
            {
                // The card's view: dragged round.
                static float s_x = 0, s_y = 0;
                const float dx = g_x - s_x, dy = g_y - s_y;
                s_x = g_x, s_y = g_y;
                if (std::fabs(dx) < 60 && std::fabs(dy) < 60)
                    g_hold |= static_cast<uint16_t>((dx < -1 ? kPadLeft : dx > 1 ? kPadRight : 0) | (dy < -1 ? kPadUp : dy > 1 ? kPadDown : 0));
            }
            for (const Event &e : events)
            {
                if (e.kind == Event::Wheel)
                {
                    if (card)
                        press(e.n > 0 ? kPadL1 : kPadR1, 8, 1);
                    else
                        press(deck ? (e.n > 0 ? kPadLeft : kPadRight) : e.n > 0 ? kPadUp : kPadDown);
                }
                if (e.kind != Event::Down)
                    continue;
                if (e.n == Right)
                    press(kPadCircle);
                else if (e.n == Middle)
                    press(kPadTriangle);
                else if (title)
                {
                    if (onTitle)
                        press(kPadCross);
                }
                else if (names)
                {
                    if (onLetter)
                        press(kPadCross);
                    else if (y >= 405 && y < 440 && x >= 60)
                        press(x < 275 ? kPadCross : x < 370 ? kPadCircle : x < 460 ? kPadStart : 0);
                }
                else if (deck)
                {
                    if (x >= 470 && x < 620 && y >= 268 && y < 304)
                        press(kPadStart);
                    else if (x >= 190 && x < 256 && y >= 170 && y < 310)
                        press(kPadLeft);
                    else if (x >= 364 && x < 410 && y >= 170 && y < 310)
                        press(kPadRight);
                }
                else if (choice)
                {
                    if (x >= 405 && x < 545 && y >= 262 && y < 292)
                        press(kPadStart);
                }
                else if (option)
                {
                    // A row's answer, then the same one again (or off the window) to close.
                    const int side = x < 425 ? -1 : 1;
                    static int s_row = -1, s_side = 0;
                    static uint64_t s_at = 0;
                    const bool again = optionRow == s_row && side == s_side && s_at + 180 > g_frame;
                    if (onOption && x >= 268 && !again)
                    {
                        press(side < 0 ? kPadLeft : kPadRight);
                        s_row = optionRow, s_side = side, s_at = g_frame;
                    }
                    else
                    {
                        press(kPadCross);
                        s_row = -1;
                    }
                }
                else if (help)
                    press(onHelp ? kPadCross : x < 133 || x > 502 || y < 84 || y > 335 ? kPadCircle : 0);
                else if (slots)
                    press(x < 261 ? kPadSquare : x < 375 ? kPadTriangle : kPadCircle);
                else if (!card)
                    leftDefault();
            }
        }

        // DOTR_MOUSE=<frame>:<x>,<y>[L|R|M|u|d] ...: the mouse of a test without one (x, y on the 640 x 448 picture, then
        // a click, or the wheel a notch up or down).
        void script(std::vector<Event> &events)
        {
            static std::multimap<uint64_t, std::string> entries = []
            {
                std::multimap<uint64_t, std::string> out;
                if (const char *e = std::getenv("DOTR_MOUSE"))
                    for (std::string all = e; !all.empty();)
                    {
                        const size_t n = all.find(' ');
                        const std::string one = all.substr(0, n);
                        all = n == std::string::npos ? "" : all.substr(n + 1);
                        if (const size_t c = one.find(':'); c != std::string::npos)
                            out.emplace(std::strtoull(one.c_str(), nullptr, 10), one.substr(c + 1));
                    }
                return out;
            }();
            const auto [from, to] = entries.equal_range(g_frame);
            for (auto it = from; it != to; ++it)
            {
                float x = 0, y = 0;
                char what = 0;
                std::sscanf(it->second.c_str(), "%f,%f%c", &x, &y, &what);
                events.push_back({Event::Move, x / 640, y / 448, 0, true});
                if (what == 'L' || what == 'R' || what == 'M')
                {
                    const int b = what == 'L' ? Left : what == 'R' ? Right : Middle;
                    events.push_back({Event::Down, 0, 0, b, true}), events.push_back({Event::Up, 0, 0, b, true});
                }
                else if (what == 'u' || what == 'd')
                    events.push_back({Event::Wheel, 0, 0, what == 'u' ? 1 : -1, true});
            }
        }

        class Mouse final : public PadInput
        {
        public:
            explicit Mouse(PadInput *inner) : inner_(inner) {}
            void read(uint32_t frame, int player, PadInputState &out) override
            {
                if (inner_)
                    inner_->read(frame, player, out);
                const uint16_t mine = static_cast<uint16_t>(g_out.load(std::memory_order_relaxed));
                if (player != 0 || !mine)
                    return;
                out.connected = true;
                out.buttons |= mine;
                for (size_t i = 0; i < out.pressure.size(); ++i)
                    if (mine & kPadPressureOrder[i])
                        out.pressure[i] = 0xff;
            }
            void rumble(int player, bool small, uint8_t large) override
            {
                if (inner_)
                    inner_->rumble(player, small, large);
            }

        private:
            PadInput *inner_;
        };

        void queue(const Event &e)
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (e.kind == Event::Move && !g_events.empty() && g_events.back().kind == Event::Move && g_events.back().inside == e.inside)
                g_events.back() = e;
            else if (g_events.size() < 64)
                g_events.push_back(e);
        }
    } // namespace

    void moved(float x, float y, bool inside) { queue({Event::Move, x, y, 0, inside}); }
    void button(Button which, bool down) { queue({down ? Event::Down : Event::Up, 0, 0, which, true}); }
    void wheel(int notches) { queue({Event::Wheel, 0, 0, notches, true}); }
    bool ownPointer() { return g_ownPointer.load(std::memory_order_relaxed); }

    void padTested(const R5900Context *ctx)
    {
        g_tests[ctx->r[31].uw[0]] = g_frame;
        g_masks[ctx->r[6].uw[0] & 0xffff] = g_frame;
    }

    void frameEnd(uint64_t frame, uint8_t *ram)
    {
        g_frame = frame;
        std::vector<Event> events;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            events.assign(g_events.begin(), g_events.end());
            g_events.clear();
        }
        script(events);
        g_movedNow = false;
        for (const Event &e : events)
            if (e.kind == Event::Move)
            {
                g_inside = e.inside;
                if (!e.inside)
                    continue;
                const float x = std::clamp(e.x, 0.0f, 1.0f) * 640, y = std::clamp(e.y, 0.0f, 1.0f) * 448;
                g_movedNow = g_movedNow || x != g_x || y != g_y;
                g_x = x, g_y = y;
            }
            else if (e.kind != Event::Wheel)
                g_held[e.n] = e.kind == Event::Down;
        g_hold = 0;
        const bool onMap = seen(0x238414);
        g_handX = s16(ram, kHandX), g_handY = s16(ram, kHandY);
        g_ownPointer.store(onMap && ram[kSystem] == 0, std::memory_order_relaxed);
        if (onMap)
            map(ram, events);
        else if (seen(0x1ced54))
            duel(ram, events);
        else if (seen(0x1b8a90))
            buildDeck(ram, events);
        else
        {
            g_walk.on = false;
            menus(ram, events);
        }
        // DOTR_MOUSE_TRACE=1: the screens' pad tests as they change, and the clicks, to find a screen's addresses.
        static const bool trace = std::getenv("DOTR_MOUSE_TRACE") != nullptr;
        if (trace)
        {
            static std::string s_last;
            std::string now;
            char text[160];
            for (const auto &[ra, at] : g_tests)
                if (recent(at))
                    std::snprintf(text, sizeof text, " %x", ra), now += text;
            if (now != s_last)
                std::fprintf(stderr, "[mouse] %llu tests%s\n", static_cast<unsigned long long>(frame), now.c_str());
            s_last = now;
            for (const Event &e : events)
                if (e.kind == Event::Down)
                    std::fprintf(stderr, "[mouse] %llu click %.0f,%.0f flat %.0f duel %02x at %d,%d walk %d to %d,%d\n",
                                 static_cast<unsigned long long>(frame), g_x, g_y, flatX(), ram[0x3181e7], ram[0x3181d0],
                                 ram[0x3181d1], g_walk.on, g_walk.column, g_walk.row);
        }
        // What the pad shows the game until the next frame.
        uint16_t out = g_hold;
        if (!g_presses.empty())
        {
            Press &p = g_presses.front();
            if (p.down > 0)
                out |= p.buttons, --p.down;
            else
                --p.up;
            if (p.down <= 0 && p.up <= 0)
                g_presses.pop_front();
        }
        g_out.store(out, std::memory_order_relaxed);
    }

    PadInput *install(PadInput *inner)
    {
        static Mouse mouse(inner);
        return &mouse;
    }

    void install(bozo::port::Registry &registry) { registry.registerFunction(0x1fd680, textSlot); }

    bool mapHand(float &x, float &y)
    {
        // (on the SYSTEM icons it goes with them)
        x = g_handX, y = g_handY;
        return ownPointer() && !(x >= 540 && y >= 356);
    }

    void widePiece(float x0, float y0, float x1, float y1, float anchor) { g_piecesNext.push_back({x0, y0, x1, y1, anchor}); }
    void widePieces(bool wide)
    {
        if (!wide)
            g_piecesNext.clear();
        g_pieces.swap(g_piecesNext);
        g_piecesNext.clear();
    }
} // namespace dotr::mouse
