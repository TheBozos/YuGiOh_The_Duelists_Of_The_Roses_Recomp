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

    void install(Runtime &, bozo::port::Registry &registry, bozo::libs::Libraries &libraries)
    {
        dotr::gs::install(registry);
        (void)returnValue;
        installSound(libraries);
    }
} // namespace dotr
