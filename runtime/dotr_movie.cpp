// The movies: Sony's sample player (0x242470) decoding with BozoEngine's native libmpeg (FFmpeg), its pictures shown by
// the port, its sound through SDRDRV compiled onto native libsd (runtime/dotr_audio.cpp).
//
// The player's vblank handler (0x242190..0x242394) shows each decoded picture over two fields: on an even field it
// flips (the game's own compiled sceGsSwapDBuff), waits for PATH3 with sceGsSyncPath and sends the picture's first
// field by GIF DMA; on the odd field the same with the second, and the picture's buffer is given back. The player's
// loop never calls sceGsSyncV, so no frame ends there. There is no GS: libmpeg's decoded pictures come here
// (bozo::render::setMoviePictureHook), and the sceGsSyncPath after each flip (return addresses 0x242300, 0x242350; the
// engine answers sceGsSyncPath natively) publishes the latest picture over the whole screen and ends the host frame,
// as sceGsSyncV does outside the movies (runtime/dotr_gs.cpp). DOTR_TRACE_MOVIES=1 prints the flips.
#include "dotr_gs.h"
#include "dotr_port.h"
#include "bozo/port.h"
#include "bozo/render/movie.h"
#include "bozo/render/renderer.h"
#include "bozo/render/texture.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>

namespace dotr
{
    namespace
    {
        constexpr uint32_t kSceGsSyncPath = 0x185578;
        std::mutex g_mutex;
        std::shared_ptr<const bozo::render::Texture> g_picture;
        uint64_t g_version = 0, g_flips = 0;

        void onPicture(uint32_t, uint32_t width, uint32_t height, const uint8_t *rgba)
        {
            auto t = std::make_shared<bozo::render::Texture>();
            t->width = width;
            t->height = height;
            t->rgba.resize(static_cast<size_t>(width) * height);
            std::memcpy(t->rgba.data(), rgba, t->rgba.size() * 4);
            for (uint32_t &p : t->rgba)
                p |= 0xFF000000u; // the movie is opaque
            t->key = 0x646f74726d6f7600ull; // "dotrmov"
            std::lock_guard<std::mutex> lock(g_mutex);
            t->version = ++g_version;
            g_picture = std::move(t);
        }

        // The latest picture over the whole 640 x 448 screen, as the frame.
        void showPicture()
        {
            dotr::gs::dropFrame();
            dotr::gs::showShape(false); // (the movies are 4:3)
            std::shared_ptr<const bozo::render::Texture> picture;
            {
                std::lock_guard<std::mutex> lock(g_mutex);
                picture = g_picture;
            }
            auto &renderer = bozo::render::Renderer::instance();
            bozo::render::Screen screen;
            screen.originX = 0;
            screen.originY = 0;
            screen.width = 640;
            screen.height = 448;
            renderer.beginFrame(screen);
            if (picture)
                renderer.setBackdrop(picture, screen, 0, 0, 640, 448);
            renderer.publishOverlay(screen);
            renderer.endFrame();
            ++g_flips;
            static const bool trace = [] { const char *e = std::getenv("DOTR_TRACE_MOVIES"); return e && *e == '1'; }();
            if (trace && g_flips % 60 == 1)
                std::printf("[dotr:movie] flip %llu, picture %llu (%ux%u)\n", static_cast<unsigned long long>(g_flips),
                            static_cast<unsigned long long>(g_version), picture ? picture->width : 0u,
                            picture ? picture->height : 0u);
        }

        // sceGsSyncPath(mode, timeout).
        void syncPath(uint8_t *, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t caller = ctx->r[31].uw[0];
            bozo::port::callLibrary(rt, ctx, kSceGsSyncPath);
            if (caller != 0x242300u && caller != 0x242350u)
                return;
            showPicture();
            const uint64_t result = ctx->r[2].ud[0];
            bozo::port::frameEnd(rt, ctx);
            ctx->r[2].ud[0] = result;
        }
    } // namespace

    void installMovie(bozo::port::Registry &registry)
    {
        bozo::render::setMoviePictureHook(onPicture);
        registry.registerFunction(0x185578, syncPath); // sceGsSyncPath (kSceGsSyncPath)
    }
} // namespace dotr
