// Yu-Gi-Oh! The Duelists of the Roses' native port boundary. No hardware execution or interpreter fallback.
//
// Overrides: each registerFunction(0x...) below is listed for bozo-externals by tools/dotr_overrides_list.py, so a direct
// call reaches the port's function. Native instruction sites: each `case 0x...u: // native site` is replaced by the
// port's handler, inline.
#include "dotr_port.h"
#include "dotr_overlays.h"
#include "dotr_gs.h"
#include "dotr_menu.h"
#include "dotr_mouse.h"
#include "dotr_names.h"
#include "dotr_functions.h"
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
        // The movie player (0x242470: Sony's sample player as a function, called by the game's movie wrapper 0x1a83e0
        // for OPMV_US.PSS, EDMV_A5.PSS, EDMV_C5.PSS) plays each movie (runtime/dotr_movie.cpp). DOTR_SKIP_MOVIES=1
        // makes it return at once, as a movie skipped.
        void skipMovie(uint8_t *, R5900Context *ctx, Runtime *)
        {
            static bool told = false;
            if (!told)
                std::printf("[dotr] movies skipped (DOTR_SKIP_MOVIES)\n");
            told = true;
            returnValue(ctx, 0);
        }

        // A float's bits times k (positive: the register's upper half stays zero).
        uint64_t scaledFloat(uint32_t bits, float k)
        {
            float f;
            std::memcpy(&f, &bits, 4);
            f *= k;
            std::memcpy(&bits, &f, 4);
            return bits;
        }

        // Widescreen (dotr_gs.h): the screen matrix's build (0x20d8e0, a ViewScreenMatrix: f12 the screen distance, f13
        // the x scale, the view record's +0x158 that the screen setup 0x20df40 sets; called by 0x20e9f0) with its x scale
        // narrowed 3/4: the same view 4/3 wider in the frame, which the window then shows 16:9. (Not a native instruction
        // site: an instruction handler turns on BozoEngine's native graphics, which retires the GS registers the game
        // still writes.)
        void screenMatrix(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            if (dotr::gs::widescreenOn())
                ctx->fu[13] = static_cast<uint32_t>(scaledFloat(ctx->fu[13], 0.75f));
            func_0x20d8e0(ram, ctx, rt);
        }

        // Widescreen: the test of a model's bounding sphere against the current view (0x20ede0: the view's width +0x164
        // and its corner distance +0x18c, w^2 / 4 + scrz^2, from 0x20e360) run with the view 4/3 wider, as it is drawn:
        // with the 4:3 width the models at the wide frame's sides (the map's castles) were left out.
        void sphereVisible(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            if (!dotr::gs::widescreenOn())
            {
                func_0x20ede0(ram, ctx, rt);
                return;
            }
            uint32_t index;
            std::memcpy(&index, ram + 0x32a240, 4);
            uint8_t *view = ram + ((0x32a2a0u + index * 0x1a0u) & 0x1ffffffu);
            float w, scrz, corner;
            std::memcpy(&w, view + 0x164, 4);
            std::memcpy(&scrz, view + 0x160, 4);
            std::memcpy(&corner, view + 0x18c, 4);
            const float wide = w * 4.0f / 3.0f, wideCorner = wide * wide / 4.0f + scrz * scrz;
            std::memcpy(view + 0x164, &wide, 4);
            std::memcpy(view + 0x18c, &wideCorner, 4);
            func_0x20ede0(ram, ctx, rt);
            std::memcpy(view + 0x164, &w, 4);
            std::memcpy(view + 0x18c, &corner, 4);
        }

        // Widescreen: the VU1 clip bounds (0x209320 writes the clip packet: +0x10 and +0x14, +-645 / (2 scrz), the
        // view's x and y over z at the 4:3 frame's edge plus a guard; +0x18 / +0x1c the near and far planes) 4/3 wider,
        // or the big polygons the VU1 clips (the map's sea and ground) were cut at the 4:3 edges.
        void clipBounds(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t packet = ctx->r[4].uw[0];
            func_0x209320(ram, ctx, rt);
            if (!dotr::gs::widescreenOn())
                return;
            for (uint32_t offset : {0x10u, 0x14u})
            {
                uint8_t *p = ram + ((packet + offset) & 0x1ffffffu);
                uint32_t bits;
                std::memcpy(&bits, p, 4);
                bits = static_cast<uint32_t>(scaledFloat(bits & 0x7fffffffu, 4.0f / 3.0f)) | (bits & 0x80000000u);
                std::memcpy(p, &bits, 4);
            }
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
        registry.registerFunction(0x20d8e0, screenMatrix); // the screen matrix (widescreen)
        registry.registerFunction(0x20ede0, sphereVisible); // a model's visibility test (widescreen)
        registry.registerFunction(0x209320, clipBounds);    // the VU1 clip packet (widescreen)
        registry.registerFunction(0x186fc8, noDevice); // sceDevVif0Reset
        registry.registerFunction(0x1885c8, noDevice); // sceVpu0Reset
        registry.registerFunction(0x186bd0, noDevice); // sceDevVu0Reset (VU0 FBRST bit 1)
        if (const char *e = std::getenv("DOTR_SKIP_MOVIES"); e && *e == '1')
            registry.registerFunction(0x242470, skipMovie); // the movie player
        dotr::menu::install(registry); // the port's rows in the OPTION window
        dotr::names::install(registry); // names typed on the keyboard
        dotr::mouse::install(registry); // the mouse: the duel's legend
        installMovie(registry);
        registry.registerFunction(0x184ff8, setDefClear); // sceGsSetDefClear: the packet's size returned
        installAudio(libraries);
    }
} // namespace dotr
