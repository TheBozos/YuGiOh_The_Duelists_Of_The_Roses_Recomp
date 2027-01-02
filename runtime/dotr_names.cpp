// Names typed on the PC's keyboard (dotr_names.h).
//
// NAME ENTRY's input is in 0x2390c0's case for menu state 0x2738 (from 0x2391bc): each frame it asks the pad for up, down,
// left, right (mode 2, repeating), CIRCLE (0x20: the last letter off), CROSS / SQUARE (0xc0: the letter under the cursor)
// and START (0x800: done, with a letter at least), one 0x203a40 call each, told apart here by where they return. Its
// state: 0x1ed53c3 / c4 the cursor's column and row, 0x1ed53c7 the letters' page (2, the only one the American game
// shows), 0x1ed53ca 1 while a letter flies to the name (0x1ed53cb its way, 0 to 100), 0x1ed53cd the name's length (at
// most 12), 0x1ed53cf.. / db.. / e7.. each letter's page, column and row.
//
// A typed letter puts the cursor on its cell and answers the CROSS test, so the rest (the sound, the flight, the limit)
// is the game's own. One key a frame; the next one waiting ends the flight of the one before.
#include "dotr_names.h"
#include "dotr_mouse.h"
#include "dotr_functions.h"

#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>

namespace dotr::names
{
    namespace
    {
        constexpr uint32_t kColumn = 0x1ed53c3, kLine = 0x1ed53c4, kPage = 0x1ed53c7, kFlying = 0x1ed53ca,
                           kFlight = 0x1ed53cb, kLength = 0x1ed53cd;
        constexpr int kMaxLength = 12, kColumns = 15;
        constexpr uint32_t kTestUp = 0x2391e4, kTestDown = 0x239234, kTestLeft = 0x239284, kTestRight = 0x2392d4,
                           kTestCircle = 0x239324, kTestCross = 0x2393f4, kTestStart = 0x239458;
        // The page's cells, as the screen shows them ('\0': empty, a space once entered; \x5c the yen sign's).
        const char *const kCells[6] = {"ABCDEabcde12345", "FGHIJfghij67890", "KLMNOklmno!\"#$%",
                                       "PQRSTpqrst&'=^-", "UVWXYuvwxy\x5c,./_", "Z  []z  ()     "};

        std::mutex g_mutex;
        std::deque<uint32_t> g_typed;
        std::bitset<512> g_held;
        uint32_t g_accepted = ~0u; // the key whose repeats count: pressed while the screen was up
        std::atomic<int64_t> g_seen{-1'000'000};
        // The game's thread: this frame's key, and how long the pad still waits after the keys are up.
        uint32_t g_now = 0;
        int g_quiet = 0;

        int64_t milliseconds()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        // The accented letters the game has no cell for, by their plain one (Latin-1, 0xc0..0xff).
        uint32_t plain(uint32_t c)
        {
            static const char kPlain[] = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo*ouuuuyty";
            return c >= 0xc0 && c <= 0xff ? static_cast<uint8_t>(kPlain[c - 0xc0]) : c == 0xa5 ? 0x5c : c;
        }

        bool cellOf(uint32_t c, int &column, int &line)
        {
            c = plain(c);
            if (c < 0x20 || c > 0x7e)
                return false;
            for (line = 0; line < 6; ++line)
                for (column = 0; column < kColumns; ++column)
                    if (static_cast<uint8_t>(kCells[line][column]) == c)
                        return true;
            return false;
        }

        // DOTR_TYPE=<text>: typed once the screen is up, for the tests without a keyboard ('<' Backspace, '>' Enter).
        void typeForTest()
        {
            static bool done = false;
            if (done)
                return;
            done = true;
            if (const char *e = std::getenv("DOTR_TYPE"))
                for (; *e; ++e)
                    g_typed.push_back(*e == '<' ? kBackspace : *e == '>' ? kEnter : static_cast<uint8_t>(*e));
        }

        // The frame's first test: the key it takes.
        void frame(uint8_t *ram)
        {
            const bool fresh = !active();
            g_seen.store(milliseconds(), std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock(g_mutex);
            if (fresh)
                g_typed.clear(), g_accepted = ~0u;
            typeForTest();
            g_now = 0;
            g_quiet = g_held.any() ? 4 : g_quiet > 0 ? g_quiet - 1 : 0; // (the pad's state follows the keys' by a little)
            if (g_typed.empty())
                return;
            if (ram[kFlying]) // the letter before is put in at this frame's end
            {
                ram[kFlight] = 100;
                return;
            }
            const uint32_t key = g_typed.front();
            g_typed.pop_front();
            const int length = static_cast<int8_t>(ram[kLength]);
            int column = 0, line = 0;
            if (key == kBackspace || key == kEnter)
                g_now = length > 0 ? key : 0;
            else if (ram[kPage] == 2 && length < kMaxLength && cellOf(key, column, line))
            {
                ram[kColumn] = static_cast<uint8_t>(column);
                ram[kLine] = static_cast<uint8_t>(line);
                g_now = key;
            }
        }

        // The game's pad test: a0 the pad, a1 the mode, a2 the buttons; v0 those pressed.
        void padTest(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t ra = ctx->r[31].uw[0];
            dotr::mouse::padTested(ctx);
            if (ra < kTestUp || ra > kTestStart)
                return func_0x203a40(ram, ctx, rt);
            if (ra == kTestUp)
                frame(ram);
            bool mine = false;
            switch (ra)
            {
            case kTestUp: case kTestDown: case kTestLeft: case kTestRight: break;
            case kTestCircle: mine = g_now == kBackspace; break;
            case kTestCross: mine = g_now >= 0x20; break;
            case kTestStart: mine = g_now == kEnter; break;
            default: return func_0x203a40(ram, ctx, rt);
            }
            if (!g_now && !g_quiet)
                return func_0x203a40(ram, ctx, rt);
            ctx->r[2].ud[0] = mine ? 1 : 0;
            ctx->r[31].ud[0] = ra;
            ctx->pc = ra;
        }
    } // namespace

    bool active() { return milliseconds() - g_seen.load(std::memory_order_relaxed) < 250; }

    void keyDown(uint32_t key, uint32_t text, bool repeat)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (key < g_held.size())
            g_held.set(key);
        if (!active() || (repeat && key != g_accepted))
            return;
        g_accepted = key;
        if (g_typed.size() < 32)
            g_typed.push_back(text);
    }

    void keyUp(uint32_t key)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (key < g_held.size())
            g_held.reset(key);
    }

    void install(bozo::port::Registry &registry) { registry.registerFunction(0x203a40, padTest); }
} // namespace dotr::names
