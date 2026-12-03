// Yu-Gi-Oh! The Duelists of the Roses' native port boundary. No hardware execution or interpreter fallback.
//
// Overrides: each registerFunction(0x...) below is listed for bozo-externals by tools/dotr_overrides_list.py, so a direct
// call reaches the port's function. Native instruction sites: each `case 0x...u: // native site` is replaced by the
// port's handler, inline.
#include "dotr_port.h"
#include "dotr_overlays.h"
#include "dotr_gs.h"
#include "bozo/ee/dispatcher.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace dotr
{
    namespace
    {
        void returnValue(R5900Context *ctx, int64_t v)
        {
            ctx->r[2].ud[0] = static_cast<uint64_t>(v);
            ctx->pc = ctx->r[31].uw[0];
        }
        // libdev's VIF0 reset (0x186fc8: VIF0_FBRST = 1, VIF0_ERR = 6, the sceDevVif0Reset shape), called by the game's
        // VU0 setup at 0x20958c, and libvu0's sceVpu0Reset (0x1885c8: VIF0_FBRST, VIF0_ERR, VIF0_MARK and a VIF0 FIFO
        // write), called at 0x2098f0: there is no VIF0 or VU0 to reset (VU0 macro mode runs natively, its programs are
        // not run). libdev's VU0 reset (0x186bd0: FBRST, cfc2/ctc2 28) likewise.
        void noDevice(uint8_t *, R5900Context *ctx, Runtime *) { ctx->pc = ctx->r[31].uw[0]; }
        // libgraph's sceGsSetDefClear (0x184ff8): BozoEngine's native one writes the clear packet (six A+D pairs) and
        // returns 0, the reference's result; the game's libgraph returns 6, the packet's quadwords, and the game moves its
        // packet pointer by it (0x20a9b0: s0 += v0 * 16, then FBA_1's pair). With 0 the next pair overwrote the clear,
        // the DMA tag before it still counted 9 quadwords: VIF1 read the frame's list out of step from there (VU1 on
        // garbage, hundreds of thousands of draws).
        void setDefClear(uint8_t *, R5900Context *ctx, Runtime *rt)
        {
            bozo::port::callLibrary(rt, ctx, 0x184ff8);
            ctx->r[2].ud[0] = 6;
        }
        // The movie player (0x242470: Sony's ezmpeg sample as a function, (file, ?, ?), called by the game's movie
        // wrapper 0x1a83e0 for OPMV_US.PSS, EDMV_A5.PSS, EDMV_C5.PSS) returns at once, as a movie skipped. Temporary,
        // a cheat to reach the menu: the movies need the IPU decode and the display handler that frees the decoder's
        // output buffers (videoDecEndPut waits on 0x245890(0x350600)), the movie stage of docs/RECOMP_NOTES.md.
        void skipMovie(uint8_t *, R5900Context *ctx, Runtime *)
        {
            static bool told = false;
            if (!told)
                std::printf("[dotr] movies skipped (the movie path is not native yet)\n");
            told = true;
            returnValue(ctx, 0);
        }
    } // namespace

    void installOverlays(Runtime &rt)
    {
        for (size_t k = 0; k < dotr_overlay_count; ++k)
        {
            const DotrOverlay &o = dotr_overlays[k];
            rt.functions.addModule(o.load, o.end, rt.memory.ram() + o.load,
                                   std::vector<uint8_t>(o.identity, o.identity + 64), o.functions, *o.count, o.resume,
                                   *o.resumeCount);
        }
    }

    void install(Runtime &rt, bozo::port::Registry &registry, bozo::libs::Libraries &libraries)
    {
        dotr::gs::install(rt, registry);
        registry.registerFunction(0x186fc8, noDevice); // sceDevVif0Reset
        registry.registerFunction(0x1885c8, noDevice); // sceVpu0Reset
        registry.registerFunction(0x186bd0, noDevice); // sceDevVu0Reset (VU0 FBRST bit 1)
        registry.registerFunction(0x242470, skipMovie); // the movie player
        registry.registerFunction(0x184ff8, setDefClear); // sceGsSetDefClear: the packet's size returned
        installSound(libraries);
        installAudio(libraries);
    }
} // namespace dotr
