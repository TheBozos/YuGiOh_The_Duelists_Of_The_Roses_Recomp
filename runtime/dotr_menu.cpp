// The port's rows in the game's OPTION window (dotr_menu.h).
//
// The window (the map's SYSTEM panel, OPTION; its state at 0x317490: +0xd35 the row, +0xd36 the choices, bit 0x2
// Monster Battle's Display, 0x4 Sound's Stereo) is drawn by 0x1af7e0's OPTION case: the frame (0x1b0ce0, returning to
// 0x1afa04), six messages written to text-buffer slots 4..9 (0x1fd680: slot, message id, the slot's row y = 22 * slot),
// the slots drawn (0x1fe7d0: x 62 / 282 / 442, the row's y; t0 0 bright or 0x2be944 dim), the slots freed (0x1feaf0)
// and the row cursor (0x1b4780, returning to 0x1afc1c). Its input is 0x1e40a0 (pad tests 0x203a40: mode 2 0x5000 up /
// down, mode 0 0xa000 left / right, 0xc0 ✕ / □ to apply, 0x20 ○ to cancel; 1 applied, 2 cancelled), opened by
// 0x1e3ff0 (a0 >= 0: the row and choices read back).
//
// The port's rows follow: the frame 120 taller and 90 higher (clear of the icons' label below it), the game's rows 90
// higher, three rows of the port's drawn after the game's last (the same calls, slots 14..22, which the map leaves
// free), its messages put in place of message 115's for each write (the table's offset, then put back) from the movie
// player's unused usage text (0x30f3bc, 542 bytes), and the input taken first for the rows the game does not know.
// The guest calls run on a copy of the context (call() below).
#include "dotr_menu.h"
#include "dotr_functions.h"

#include <atomic>
#include <cstring>
#include <initializer_list>

namespace dotr::menu
{
    namespace
    {
        constexpr uint32_t kState = 0x317490, kRow = kState + 0xd35;
        constexpr uint32_t kMessageTable = 0x2d19d0, kMessageBase = 0x2d49d4, kMessageId = 115;
        constexpr uint32_t kTextAt = 0x30f3c0, kTextEnd = 0x30f5da; // the usage text's span
        constexpr uint32_t kDim = 0x2be944, kTextDraw = 0x1fdfe0;
        constexpr int kGameRows = 2, kRows = 5, kRowStep = 40, kLift = 90;
        constexpr int kFirstSlot = 14;
        constexpr int kSoundSelect = 3;

        enum PortRow { Widescreen, FrameRate, Quit, PortRows };
        const char *const kLabels[PortRows] = {"Widescreen", "Frame Rate", "Quit Game"};
        const char *const kChoices[PortRows][2] = {{"On", "Off"}, {"Normal", "Smooth"}, {"No", "Yes"}};

        Access g_access;
        bool g_left[PortRows] = {true, true, true}; // each row's choice: the left one
        std::atomic<bool> g_quit{false};

        void setArg(R5900Context *ctx, int reg, int64_t v) { ctx->r[reg].ud[0] = static_cast<uint64_t>(v); }
        // One of the game's functions run from an override, to its return: on a copy of the thread's context, which
        // guest code never leaves (BozoEngine kernel.md section 3b; on the thread's own, a checkpoint or an inner
        // return can leave for the dispatcher halfway). Its v0.
        uint32_t call(void (*fn)(uint8_t *, R5900Context *, Runtime *), uint8_t *ram, R5900Context *ctx, Runtime *rt,
                      std::initializer_list<int64_t> args)
        {
            static R5900Context guest; // the game's thread only
            guest = *ctx;
            int reg = 4;
            for (int64_t a : args)
                setArg(&guest, reg++, a);
            fn(ram, &guest, rt);
            return guest.r[2].uw[0];
        }
        void finish(R5900Context *ctx, uint32_t ra)
        {
            ctx->r[31].ud[0] = ra;
            ctx->pc = ra;
        }

        // The game's text: 16-bit units, 0x20 above the letter (A 0x56, a 0x73, space 0x70), the last one's 0xa0.
        uint32_t putText(uint8_t *ram, uint32_t at, const char *s)
        {
            const size_t n = std::strlen(s);
            for (size_t k = 0; k < n; ++k)
            {
                const char c = s[k];
                const uint8_t letter = c >= 'A' && c <= 'Z' ? uint8_t(0x56 + (c - 'A'))
                                       : c >= 'a' && c <= 'z' ? uint8_t(0x73 + (c - 'a'))
                                                              : uint8_t(0x70);
                ram[at + 2 * k] = letter;
                ram[at + 2 * k + 1] = k + 1 == n ? 0xa0 : 0x20;
            }
            return at + 2 * static_cast<uint32_t>(n);
        }

        // Opening the window: the game reads its own back; the port's rows from what is applied, Quit at No.
        void open(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const bool reading = static_cast<int32_t>(ctx->r[4].uw[0]) >= 0;
            func_0x1e3ff0(ram, ctx, rt);
            if (!reading)
                return;
            g_left[Widescreen] = g_access.widescreen ? g_access.widescreen() : true;
            g_left[FrameRate] = g_access.smooth ? !g_access.smooth() : true;
            g_left[Quit] = true;
        }

        // The window's input: up / down over all five rows, left / right on the port's rows, the rest the game's.
        void input(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t ra = ctx->r[31].uw[0];
            const int64_t port = static_cast<int64_t>(ctx->r[4].ud[0]);
            const int row = ram[kRow] < kRows ? ram[kRow] : 0;
            auto pad = [&](int mode, int mask) { return call(func_0x203a40, ram, ctx, rt, {port, mode, mask}) != 0; };
            auto done = [&](int64_t result)
            {
                ctx->r[2].ud[0] = static_cast<uint64_t>(result);
                finish(ctx, ra);
            };
            if (pad(2, 0x5000))
            {
                const int next = (row + (pad(2, 0x1000) ? kRows - 1 : 1)) % kRows;
                ram[kRow] = static_cast<uint8_t>(next);
                if (next != row)
                    call(func_0x217710, ram, ctx, rt, {0, kSoundSelect});
                return done(0);
            }
            if (row >= kGameRows && pad(0, 0xa000))
            {
                const bool left = pad(0, 0x8000);
                if (g_left[row - kGameRows] != left)
                {
                    g_left[row - kGameRows] = left;
                    call(func_0x217710, ram, ctx, rt, {0, kSoundSelect});
                }
                return done(0);
            }
            const uint32_t result = call(func_0x1e40a0, ram, ctx, rt, {port}); // the game's rows' choices, ✕ and ○
            if (result == 1)
            {
                if (g_access.set)
                {
                    const bool wide = g_left[Widescreen], smooth = !g_left[FrameRate];
                    const bool wasWide = g_access.widescreen ? g_access.widescreen() : wide;
                    const bool wasSmooth = g_access.smooth ? g_access.smooth() : smooth;
                    if (wide != wasWide || smooth != wasSmooth)
                        g_access.set(wide, smooth);
                }
                if (!g_left[Quit])
                    g_quit.store(true, std::memory_order_relaxed);
            }
            ctx->r[2].ud[0] = result;
            finish(ctx, ra);
        }

        // The frame: 120 taller (three rows), 90 higher.
        void frame(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            if (ctx->r[31].uw[0] == 0x1afa04)
            {
                setArg(ctx, 9, static_cast<int32_t>(ctx->r[9].uw[0]) - kLift);
                setArg(ctx, 11, static_cast<int32_t>(ctx->r[11].uw[0]) + (kRows - kGameRows) * kRowStep);
            }
            func_0x1b0ce0(ram, ctx, rt);
        }

        // The cursor: 90 higher, as the rows (its y is the first row's plus the row's 40).
        void cursor(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            if (ctx->r[31].uw[0] == 0x1afc1c)
                setArg(ctx, 9, static_cast<int32_t>(ctx->r[9].uw[0]) - kLift);
            func_0x1b4780(ram, ctx, rt);
        }

        // The port's rows, after the game's last slot is drawn (y: the game's second row's).
        uint32_t drawRows(uint8_t *ram, R5900Context *ctx, Runtime *rt, uint32_t packet, int32_t secondRowY)
        {
            uint32_t table;
            std::memcpy(&table, ram + kMessageTable + 4 * kMessageId, 4);
            const char *texts[PortRows * 3];
            for (int r = 0; r < PortRows; ++r)
                texts[3 * r] = kLabels[r], texts[3 * r + 1] = kChoices[r][0], texts[3 * r + 2] = kChoices[r][1];
            uint32_t at = kTextAt;
            for (int k = 0; k < PortRows * 3; ++k)
            {
                const uint32_t offset = (at - kMessageBase) / 2;
                std::memcpy(ram + kMessageTable + 4 * kMessageId, &offset, 4);
                at = putText(ram, at, texts[k]);
                const int slot = kFirstSlot + k;
                packet = call(func_0x1fd680, ram, ctx, rt, {packet, slot, kMessageId, 0, 22 * slot});
            }
            std::memcpy(ram + kMessageTable + 4 * kMessageId, &table, 4);
            packet = call(func_0x20f290, ram, ctx, rt, {packet});
            for (int r = 0; r < PortRows; ++r)
            {
                const int32_t y = secondRowY + (r + 1) * kRowStep;
                const int slot = kFirstSlot + 3 * r;
                packet = call(func_0x1fe7d0, ram, ctx, rt, {packet, slot, 62, y, 0, kTextDraw});
                packet = call(func_0x1fe7d0, ram, ctx, rt, {packet, slot + 1, 282, y, g_left[r] ? 0 : kDim, kTextDraw});
                packet = call(func_0x1fe7d0, ram, ctx, rt, {packet, slot + 2, 442, y, g_left[r] ? kDim : 0, kTextDraw});
            }
            for (int k = 0; k < PortRows * 3; ++k)
                call(func_0x1feaf0, ram, ctx, rt, {kFirstSlot + k});
            static_assert(kTextAt + 2 * 64 < kTextEnd, "the port's text fits the usage text");
            return packet;
        }

        // A slot drawn: the OPTION window's 90 higher; after its last, the port's rows.
        void slot(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t ra = ctx->r[31].uw[0];
            switch (ra)
            {
            case 0x1afabc:
            case 0x1afaec:
            case 0x1afb18:
            case 0x1afb38:
            case 0x1afb68:
            case 0x1afb98:
                break;
            default:
                func_0x1fe7d0(ram, ctx, rt);
                return;
            }
            const int32_t y = static_cast<int32_t>(ctx->r[7].uw[0]) - kLift;
            setArg(ctx, 7, y);
            if (ra != 0x1afb98)
            {
                func_0x1fe7d0(ram, ctx, rt);
                return;
            }
            const uint32_t packet = call(func_0x1fe7d0, ram, ctx, rt,
                                         {ctx->r[4].sd[0], ctx->r[5].sd[0], ctx->r[6].sd[0], y, ctx->r[8].sd[0],
                                          ctx->r[9].sd[0]});
            ctx->r[2].ud[0] = drawRows(ram, ctx, rt, packet, y);
            finish(ctx, ra);
        }
    } // namespace

    void setAccess(Access access) { g_access = std::move(access); }

    void install(bozo::port::Registry &registry)
    {
        registry.registerFunction(0x1e3ff0, open);   // the OPTION window opened
        registry.registerFunction(0x1e40a0, input);  // its input
        registry.registerFunction(0x1b0ce0, frame);  // a window's frame
        registry.registerFunction(0x1b4780, cursor); // a window's row cursor
        registry.registerFunction(0x1fe7d0, slot);   // a text-buffer slot drawn
    }

    bool takeQuitRequest() { return g_quit.exchange(false, std::memory_order_relaxed); }
} // namespace dotr::menu
