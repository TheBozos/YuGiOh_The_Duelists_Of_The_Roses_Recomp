// Breath of Fire: Dragon Quarter's drawing: the GS packets the game builds and sends (runtime/dotr_gs.cpp) read into
// the native renderer's draws, and the textures it uploads (runtime/dotr_tex.cpp).
#pragma once
#include "bozo/port.h"
#include "bozo/render/renderer.h"
#include "bozo/render/texture.h"
#include "bozo/state.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace dotr::tex
{
    // The texture a GS TEX0 value names, decoded from the uploads (nullptr: its texels were never uploaded).
    std::shared_ptr<const bozo::render::Texture> fromTex0(uint64_t tex0);
    // A GIF IMAGE transfer to local memory (the registers BITBLTBUF, TRXPOS, TRXREG set before it), kept as an upload.
    void upload(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg, const uint8_t *texels, size_t bytes);
    // A GIF local-to-local transfer (TRXDIR 2) between two kept images of the same format. False when it could not be made.
    bool copyLocal(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg);
    // A GS-to-host transfer (TRXDIR 1) from the store: w x h pixels at (x, y) of the buffer at sbp, sbw wide, into out
    // packed as the transfer sends them (rows of w; 16-bit pixels two bytes, 24-bit three, 32-bit four). The colour
    // formats only; false for another or when out is too small.
    bool download(uint32_t sbp, uint32_t sbw, uint32_t psm, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t *out,
                  size_t bytes);
    // TEXA as the game last wrote it (the alpha of 16- and 24-bit texels and palettes).
    void setTexa(uint64_t texa);
    // TEXCLUT as the game last wrote it (a CSM2 palette's place).
    void setTexclut(uint64_t texclut);
    // A TEX0 (or TEX2) write: the palette loaded into the GS's CLUT buffer when its CLD asks for it. True when loaded.
    bool loadClut(uint64_t tex0);
    // The texture store (4 MB, laid out as the GS's local memory) written to a file: DOTR_GSMEM_AT=<frame>.
    void dumpMemory(const char *path);
    // The uploads in save states; the decoded textures are dropped on a load.
    void state(bozo::state::Archive &a);
    void install(bozo::port::Registry &registry);
} // namespace dotr::tex

namespace dotr::gs
{
    // sceDmaSend's chains and the game's own VIF1 kick (0x209bac..0x209be4: QWC 0, TADR, D_STAT, CHCR 0x145) read
    // natively, the frame published at sceGsSyncV.
    void install(Runtime &rt, bozo::port::Registry &registry);
    // A draw of the port's own, in the frame's primitive coordinates (screen()), after the game's draws of the frame.
    void queueDraw(const bozo::render::Material &material, const bozo::render::Vertex *vertices, uint32_t count,
                   std::shared_ptr<const bozo::render::Texture> texture);
    // The frame's draws to the renderer, the frame presented (sceGsSyncV, or a movie's vblank while the game sleeps).
    void publish();
    // The frame's draws let go unpublished: a movie's flip (runtime/dotr_movie.cpp) shows the movie's own picture, and
    // the player's vblank handler's GS draws of it would otherwise pile up until the next sceGsSyncV.
    void dropFrame();
    void state(bozo::state::Archive &a); // save states: the GS registers modelled, VIF1's pending kick
    bozo::render::Screen screen();

    // Widescreen (the Video tab's, or DOTR_WIDESCREEN=1): the 3D view drawn 4/3 wider into the same 640 x 448 frame
    // (dotr_port.cpp's overrides: the screen matrix's x scale narrowed 3/4, the models' visibility test and the VU1
    // clip bounds 4/3 wider), the frame shown 16:9, and the 2D (the panels, the hand, the text) narrowed 3/4 about the
    // screen edge each piece is near (publish), so it keeps its shape and sits at the 16:9 picture's edges.
    // DOTR_WIDE_TRACE=1 prints the 2D's boxes and pieces; DOTR_WIDESCREEN_FROM=<n> holds DOTR_WIDESCREEN off for the
    // first n frames published (a 4:3 pad script followed into a scene).
    extern bool (*widescreenWanted)(); // the Video tab's setting (dotr_main.cpp)
    extern void (*widescreenShown)(bool); // the window's picture shape: 16:9 or the default 4:3
    bool widescreenOn();
    // The shape of the picture presented now (a movie's: 4:3), told to the window when it changes.
    void showShape(bool wide);
} // namespace dotr::gs
