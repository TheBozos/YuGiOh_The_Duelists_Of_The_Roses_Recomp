// Yu-Gi-Oh! The Duelists of the Roses' drawing, read natively from what the game sends (from
// Breath_Of_Fire_Dragon_Quarter_Recomp's runtime/bofdq_gs.cpp).
//
// The game sends its frame with libdma's sceDmaSend (0x186470) to VIF1 or the GIF. There is no GS, VIF or DMA here:
// sceDmaSend is overridden, the chain is walked in EE memory (the VIF codes in the tags' upper words, DIRECT packets
// drawn, UNPACK / MPG data stepped over: VU1 is not run yet), the GIF packets' register writes are followed as the GS
// would (PRIM, RGBAQ, ST, UV, XYZ, TEX0, ALPHA, TEST, ...) and each primitive becomes a native renderer draw. The texture
// uploads (IMAGE transfers) are kept by runtime/dotr_tex.cpp. sceGsSyncV (0x1854e0) publishes the frame.
#include "dotr_gs.h"
#include "dotr_mouse.h"
#include "dotr_vu1.h"

#include "bozo/ee/dispatcher.h"
#include "bozo/libs/libraries.h"
#include "bozo/render/renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace dotr::gs
{
    namespace
    {
        using bozo::render::Material;
        using bozo::render::Vertex;

        constexpr uint32_t kSceDmaSend = 0x186470; // recomp/dotr_symbols.txt
        constexpr uint32_t kSceGsSyncV = 0x1854e0;
        constexpr uint32_t kSceGsPutDrawEnv = 0x185100;
        constexpr uint32_t kTextPage = 0x118; // the text's buffer (FRAME FBP; TEX0 block 0x2300)
        constexpr uint8_t kTextImage = 1;     // its renderer image
        constexpr uint8_t kCardImage = 2;     // the same memory as the duel hand's cards' buffer (FBW 5): its own image
        constexpr uint64_t kCardFbw = 5;
        constexpr uint32_t kVif1Channel = 0x10009000; // sceDmaGetChan(1)
        constexpr uint32_t kGifChannel = 0x1000a000;  // sceDmaGetChan(2)

        int trace()
        {
            static const int level = [] { const char *e = std::getenv("DOTR_GS_TRACE"); return e ? std::atoi(e) : 0; }();
            return level;
        }

        // DOTR_GS_PIXEL_CORNER=0: the pixel corner's half-pixel move and the sprites' texel rectangles left out (holdToSprite),
        // for comparing.
        bool pixelCorner()
        {
            static const bool on = [] { const char *e = std::getenv("DOTR_GS_PIXEL_CORNER"); return !e || std::atoi(e) != 0; }();
            return on;
        }


        struct GsVertex
        {
            float x, y, z, s, t, q, u, v, fog;
            uint32_t rgba;
        };

        struct Gs
        {
            uint64_t prim = 0;
            uint64_t tex0[2] = {}, tex1[2] = {}, clamp[2] = {}, alpha[2] = {}, test[2] = {}, zbuf[2] = {}, frame[2] = {};
            // XYOFFSET as the draw environment sets it (sceGsPutDrawEnv: native, not read): the 512 x 224 frame's origin,
            // (2048 - 256, 2048 - 112).
            uint64_t xyoffset[2] = {static_cast<uint64_t>(1792 * 16) | static_cast<uint64_t>(1936 * 16) << 32,
                                    static_cast<uint64_t>(1792 * 16) | static_cast<uint64_t>(1936 * 16) << 32};
            uint64_t scissor[2] = {0x01bf0000027f0000ull, 0x01bf0000027f0000ull};
            uint64_t fogcol = 0, texa = 0, prmodecont = 1, prmode = 0;
            uint64_t fba[2] = {}; // FBA_1 / FBA_2 (not in save states: the game sends them with its draw environments)
            uint64_t bitbltbuf = 0, trxpos = 0, trxreg = 0;
            std::vector<uint8_t> image;
            bool imaging = false;
            // An IMAGE packet ended before TRXREG's rectangle was whole (the save screen's pictures: 128 x 112 asked, 80
            // rows sent): the rows received are kept before anything can read them (imageCut).
            bool imageShort = false;
            // The shadows' page (block 0x1900) was last written by a draw into it (the renderer's image 1), not by an
            // upload (the save screen puts the saves' pictures there): what a TEX0 at that block samples.
            bool shadowDrawn = true;
            uint32_t rgba = 0x80808080u;
            float s = 0, t = 0, q = 1.0f;
            uint32_t uv = 0, fog = 0xff;
            GsVertex queue[3];
            int queued = 0;
            uint64_t batchKey[12] = {};
            bool batchOpen = false, skip = false;
            // The GIF path of the qword being read (1 VU1's XGKICK, 2 VIF1 DIRECT, 3 the GIF channel) and the open batch's:
            // widescreen tells the game's 3D (path 1) from its 2D by it.
            int path = 0, batchPath = 0;
            Material material;
            // The open batch's texels are held to one sprite's (holdToSprite); inSprite while its triangles go in.
            bool spriteHeld = false, inSprite = false;
            // The last triangle of a triangle list, for a second one making a rectangle with it (rectangleOf): the
            // triangle count after it and its batch (batchSerial: each batch opened).
            GsVertex lastTriangle[3] = {};
            uint64_t lastTriangleAt = ~0ull, lastTriangleBatch = 0, batchSerial = 0;
            // TEST's AFAIL FB_ONLY / RGB_ONLY: the pixels the alpha test fails still write their colour (only Z is kept).
            // A batch that writes Z draws its colour without the test, then its depth alone with the test.
            bool depthPass = false;
            // The batch draws into the shadows' buffer (its pixels, targetW x targetH, put over the screen's space).
            bool toTarget = false;
            float targetW = 512, targetH = 256;
            // The text buffer (FBP 0x118): drawn since its last upload (textDrawn), its size, and whether the open batch
            // samples it.
            bool textDrawn = false, sampleText = false;
            float textW = 640, textH = 448;
            // The same memory as the hand cards' buffer (FBW 5): drawn since the last upload there, its size; and the image
            // the open batch samples (sampleText: kTextImage or kCardImage), its size.
            bool cardDrawn = false, cardFba = false; // (cardFba: drawn with FBA, see sampling it in openBatch)
            float cardW = 320, cardH = 448;
            uint8_t sampleImage = 1;
            float sampleW = 640, sampleH = 448;
            std::shared_ptr<const bozo::render::Texture> texture;
            std::vector<Vertex> batch;
            float clip[4] = {};
            // Per frame, for the trace.
            uint64_t triangles = 0, batches = 0, missingTextures = 0, uploads = 0, sends = 0;
        } g_gs;

        struct PendingDraw
        {
            float clip[4];
            Material material;
            std::vector<Vertex> vertices;
            std::shared_ptr<const bozo::render::Texture> texture;
            uint64_t frame = 0; // the FRAME register it was drawn with (its buffer: FBP, FBW, PSM, FBMSK)
            int path = 0;       // the GIF path it came by (1 VU1, 2 VIF1 DIRECT, 3 the GIF channel; 0 the port's own)
        };
        std::vector<PendingDraw> g_pending;

        // The context the primitive draws with (PRIM.CTXT, or PRMODE's when PRMODECONT says so).
        int context() { return static_cast<int>(((g_gs.prmodecont & 1) ? g_gs.prim : g_gs.prmode) >> 9 & 1); }
        // The primitive's attributes (IIP, TME, FGE, ABE, AA1, FST, CTXT, FIX): PRIM's or PRMODE's.
        uint64_t attributes() { return (g_gs.prmodecont & 1) ? g_gs.prim : g_gs.prmode; }

    } // namespace

    bozo::render::Screen screen()
    {
        // The game draws a 640 x 448 frame (its draw environment's scissor: x 0..639, y 0..447), at XYOFFSET_1's origin:
        // the screen is that frame, the window draws it at its size.
        bozo::render::Screen s;
        s.originX = static_cast<float>(g_gs.xyoffset[0] & 0xffff) / 16.0f;
        s.originY = static_cast<float>((g_gs.xyoffset[0] >> 32) & 0xffff) / 16.0f;
        s.width = 640.0f;
        s.height = 448.0f;
        return s;
    }

    namespace
    {
        void flush()
        {
            Gs &gs = g_gs;
            // DOTR_GS_TRACE: every batch closed (kept, skipped, or empty: TEX0 set, no vertices).
            if (gs.batchOpen && trace())
                std::printf("[dotr:gs] batch %s: tex0 %016llx frame %016llx zbuf %016llx scissor %016llx texa %llx fba %llu/%llu prim %llx, %zu vertices\n",
                            gs.batch.empty() ? "empty" : gs.skip ? "skipped" : "kept", (unsigned long long)gs.material.tex0,
                            (unsigned long long)gs.batchKey[8], (unsigned long long)gs.batchKey[6], (unsigned long long)gs.batchKey[9],
                            (unsigned long long)gs.texa, (unsigned long long)gs.fba[0], (unsigned long long)gs.fba[1],
                            (unsigned long long)gs.prim, gs.batch.size());
            if (gs.batchOpen && !gs.batch.empty() && !gs.skip)
            {
                PendingDraw d{{gs.clip[0], gs.clip[1], gs.clip[2], gs.clip[3]}, gs.material, std::move(gs.batch), gs.texture,
                              gs.batchKey[8], gs.batchPath};
                if (gs.depthPass)
                {
                    PendingDraw z = d;
                    d.material.alphaTest = false;
                    d.material.depthWrite = false;
                    z.material.colourMask = 0;
                    g_pending.push_back(std::move(d));
                    g_pending.push_back(std::move(z));
                }
                else
                    g_pending.push_back(std::move(d));
                ++gs.batches;
            }
            gs.batch.clear();
            gs.batchOpen = false;
        }

        // REGION_REPEAT (CLAMP's WMS / WMT 3): the texel u read as (u & MINU) | MAXU, v as (v & MINV) | MAXV (the name
        // entry screen's frames: a panel's left edge, then its middle columns 160..175 repeated across, then its right
        // edge). The renderer samples a texture as it is, so the texture remapped that way is made here, by texture and
        // CLAMP, and drawn with plain repeat.
        std::shared_ptr<const bozo::render::Texture> regionRepeat(const std::shared_ptr<const bozo::render::Texture> &t,
                                                                  uint64_t clamp)
        {
            struct Made
            {
                uint64_t version = 0;
                std::shared_ptr<const bozo::render::Texture> texture;
            };
            static std::unordered_map<uint64_t, Made> made;
            static uint64_t versions = 0;
            if (made.size() > 1024)
                made.clear();
            const uint64_t key = t->key ^ (clamp * 0xc2b2ae3d27d4eb4full);
            Made &m = made[key];
            if (m.texture && m.version == t->version)
                return m.texture;
            const uint32_t wms = clamp & 3u, wmt = (clamp >> 2) & 3u;
            const uint32_t mu = (clamp >> 4) & 0x3ffu, fu = (clamp >> 14) & 0x3ffu;
            const uint32_t mv = (clamp >> 24) & 0x3ffu, fv = (clamp >> 34) & 0x3ffu;
            const uint32_t w = t->width, h = t->height;
            auto out = std::make_shared<bozo::render::Texture>();
            out->width = w;
            out->height = h;
            out->rgba.resize(static_cast<size_t>(w) * h);
            out->key = key;
            out->asset = t->asset;
            out->version = ++versions;
            for (uint32_t y = 0; y < h; ++y)
            {
                const uint32_t sy = wmt == 3 ? ((y & mv) | fv) % h : y;
                for (uint32_t x = 0; x < w; ++x)
                {
                    const uint32_t sx = wms == 3 ? ((x & mu) | fu) % w : x;
                    out->rgba[static_cast<size_t>(y) * w + x] = t->rgba[static_cast<size_t>(sy) * w + sx];
                }
            }
            m.version = t->version;
            m.texture = out;
            return out;
        }

        // A host-to-local transfer's texels (gs.image, its rectangle's rows: all of them, or as many as came) kept as an
        // upload.
        void keepImage(uint64_t trxreg)
        {
            Gs &gs = g_gs;
            // The draws before it used the texels it replaces (the game streams several images through one texture slot
            // in a frame: the title's logo pieces, the text): the batch so far is closed, the next draw decodes the new
            // texels.
            flush();
            if (((gs.bitbltbuf >> 32) & 0x3fffu) == kTextPage * 32u) // texels sent into the text's buffer: a texture again
                gs.textDrawn = gs.cardDrawn = gs.cardFba = false;
            dotr::tex::upload(gs.bitbltbuf, gs.trxpos, trxreg, gs.image.data(), gs.image.size());
            ++gs.uploads;
        }

        // An IMAGE packet that ended short of its rectangle (imageShort), before anything reads the GS memory (a draw, the
        // next transfer, the frame's end): its whole rows written, as the GS writes texels as they come. The transfer stays
        // open (its next IMAGE packet completes it).
        void imageCut()
        {
            Gs &gs = g_gs;
            if (!gs.imageShort)
                return;
            gs.imageShort = false;
            const uint32_t psm = (gs.bitbltbuf >> 56) & 0x3f;
            const uint32_t bpp = psm == 0 ? 32 : psm == 1 ? 24 : (psm == 2 || psm == 0xa) ? 16 : psm == 0x13 ? 8 : psm == 0x14 ? 4 : 32;
            const uint64_t rowBytes = ((gs.trxreg & 0xfff) * bpp + 7) / 8;
            const uint64_t rows = rowBytes ? gs.image.size() / rowBytes : 0;
            if (!gs.imaging || !rows)
                return;
            keepImage((gs.trxreg & ~(0xfffull << 32)) | rows << 32);
            if (trace())
                std::printf("[dotr:gs] IMAGE transfer ended short: %llu of %llu rows kept\n", (unsigned long long)rows,
                            (unsigned long long)((gs.trxreg >> 32) & 0xfff));
        }

        // UV bounds (u0, v0, u1, v1, normalized over TEX0's size) for a draw that samples one of the buffer's images
        // (sampleText): over the image instead (su, sv: TEX0's size over the image's), and turned over in v, as the
        // renderer reads an image (its v from the bottom: the bounds clamp the v it samples at). Unconverted, the hand's
        // cards (REGION_CLAMP to texels 0..120 x 0..180) were held to one row under the card: the buffer's clear colour,
        // its alpha 0, nothing drawn.
        void toSampledImage(float (&b)[4], float su, float sv)
        {
            const float v0 = b[1] * sv, v1 = b[3] * sv;
            b[0] *= su;
            b[2] *= su;
            b[1] = 1.0f - v1;
            b[3] = 1.0f - v0;
        }

        // The material from the GS registers of the primitive's context.
        void openBatch()
        {
            Gs &gs = g_gs;
            imageCut(); // (the texels it may read)
            const int c = context();
            const uint64_t attr = attributes();
            const uint64_t key[12] = {attr & 0x7f8, gs.tex0[c], gs.tex1[c], gs.clamp[c], gs.alpha[c], gs.test[c], gs.zbuf[c],
                                      gs.fogcol, gs.frame[c], gs.scissor[c], gs.xyoffset[c], static_cast<uint64_t>(gs.path)};
            if (gs.batchOpen && std::equal(key, key + 12, gs.batchKey))
                return;
            flush();
            std::copy(key, key + 12, gs.batchKey);
            gs.batchOpen = true;
            gs.batchPath = gs.path;
            ++gs.batchSerial;
            gs.skip = false;
            Material m;
            const bool tme = (attr >> 4) & 1, fge = (attr >> 5) & 1, abe = (attr >> 6) & 1;
            m.textured = tme;
            gs.texture = nullptr;
            if (tme)
            {
                const uint64_t tex0 = gs.tex0[c];
                m.tex0 = tex0;
                const uint32_t tfx = static_cast<uint32_t>(tex0 >> 35 & 3u);
                m.textureFunction = tfx == 1 ? Material::TextureFunction::Decal
                                    : tfx == 2 ? Material::TextureFunction::Highlight
                                    : tfx == 3 ? Material::TextureFunction::Highlight2
                                               : Material::TextureFunction::Modulate;
                m.textureAlpha = (tex0 >> 34 & 1u) != 0;
                // The buffer at FBP 0x118 read back: as the hand's cards (TBW 5, the cards' buffer) or as the text.
                gs.sampleText = false;
                if ((tex0 & 0x3fffu) == kTextPage * 32u)
                {
                    const bool card = ((tex0 >> 14) & 0x3fu) == kCardFbw && gs.cardDrawn;
                    gs.sampleText = card || gs.textDrawn;
                    gs.sampleImage = card ? kCardImage : kTextImage;
                    gs.sampleW = card ? gs.cardW : gs.textW;
                    gs.sampleH = card ? gs.cardH : gs.textH;
                }
                gs.texture = gs.sampleText ? nullptr : dotr::tex::fromTex0(tex0);
                if (gs.sampleText)
                {
                    m.fromFrame = 1;
                    m.source = gs.sampleImage;
                    // The cards' buffer is CT16: one alpha bit a pixel, read as TEXA's TA1 (set) or TA0 (clear). The game
                    // draws the cards with FBA (the bit set on every pixel written), each over its clear (alpha 0, TA0 0:
                    // not drawn on the screen), and samples only the card's own texels (REGION_CLAMP): read alpha TA1
                    // there. The renderer's image keeps the alpha each draw wrote (the ATK / DEF digits' 0x60: the field
                    // showed through them); with TA1 0x80 the texel alpha is 1.0, as TCC 0 gives.
                    if (gs.sampleImage == kCardImage && gs.cardFba && ((gs.texa >> 32) & 0xffu) == 0x80u)
                        m.textureAlpha = false;
                }
                else if (!gs.texture)
                {
                    ++gs.missingTextures;
                    if (trace())
                    {
                        static std::set<uint64_t> told;
                        if (told.insert(tex0).second)
                            std::printf("[dotr:gs] no texture for TEX0 %016llx (TBP %#llx TBW %llu PSM %#llx %llux%llu)\n",
                                        (unsigned long long)tex0, (unsigned long long)(tex0 & 0x3fff),
                                        (unsigned long long)(tex0 >> 14 & 0x3f), (unsigned long long)(tex0 >> 20 & 0x3f),
                                        1ull << (tex0 >> 26 & 15), 1ull << (tex0 >> 30 & 15));
                    }
                    gs.skip = true; // not uploaded (a frame buffer read back, or texels sent another way): not drawn yet
                }
                m.nearest = ((gs.tex1[c] >> 5) & 1u) == 0;
                const uint32_t wms = gs.clamp[c] & 3u, wmt = (gs.clamp[c] >> 2) & 3u;
                m.clampU = wms == 1 || wms == 2;
                m.clampV = wmt == 1 || wmt == 2;
                // REGION_CLAMP (2): the texel coordinates held to [MIN, MAX] (the game fills a band with one corner of a
                // texture this way: its logo screens' sprites, u 0..512 held to texels 0..3).
                if (wms == 2 || wmt == 2)
                {
                    const float tw = static_cast<float>(1u << ((tex0 >> 26) & 15u));
                    const float th = static_cast<float>(1u << ((tex0 >> 30) & 15u));
                    const uint64_t cl = gs.clamp[c];
                    auto bounds = [](uint32_t mode, uint32_t lo, uint32_t hi, float size, float &a, float &b)
                    {
                        if (mode == 2)
                            a = (static_cast<float>(lo) + 0.5f) / size, b = (static_cast<float>(hi) + 0.5f) / size;
                        else if (mode == 1)
                            a = 0.0f, b = 1.0f;
                        else
                            a = -1e6f, b = 1e6f; // repeat: no bound
                    };
                    bounds(wms, static_cast<uint32_t>(cl >> 4 & 0x3ff), static_cast<uint32_t>(cl >> 14 & 0x3ff), tw, m.uvBounds[0], m.uvBounds[2]);
                    bounds(wmt, static_cast<uint32_t>(cl >> 24 & 0x3ff), static_cast<uint32_t>(cl >> 34 & 0x3ff), th, m.uvBounds[1], m.uvBounds[3]);
                    // The duel hand's cards: each held to its 120 x 180 texels of the cards' buffer this way.
                    if (gs.sampleText)
                        toSampledImage(m.uvBounds, tw / gs.sampleW, th / gs.sampleH);
                }
                if ((wms == 3 || wmt == 3) && gs.texture)
                {
                    m.region = gs.clamp[c]; // (the renderer's texture key)
                    gs.texture = regionRepeat(gs.texture, gs.clamp[c]);
                }
                m.useQ = ((attr >> 8) & 1) == 0;
            }
            if (abe)
            {
                const uint64_t a = gs.alpha[c];
                m.gsBlend = true;
                m.blendA = a & 3;
                m.blendB = (a >> 2) & 3;
                m.blendC = (a >> 4) & 3;
                m.blendD = (a >> 6) & 3;
                m.blendFix = static_cast<uint8_t>(a >> 32);
            }
            else
                m.blend = Material::Blend::Opaque;
            const uint64_t test = gs.test[c];
            if (test & 1u)
            {
                m.alphaTest = true;
                m.alphaFunc = static_cast<Material::AlphaFunc>((test >> 1) & 7u);
                m.alphaRef = static_cast<uint8_t>(test >> 4);
            }
            // DATE (TEST bit 14): drawn only where the destination alpha's bit 7 is DATM. The characters' outlines: an
            // inflated dark mesh drawn where the frame's alpha is 0x80 and up (the room), not over the character (its
            // pixels written with alpha 0). The frame's alpha starts each frame at 0x80 (publish): on the PS2 the room's
            // draws leave it as an earlier clear set it.
            if ((test >> 14) & 1u)
                m.destinationAlpha = ((test >> 15) & 1u) ? Material::DestinationAlpha::Set : Material::DestinationAlpha::Clear;
            // The frame buffers the game shows: FBP 0 and 0x46 (640 x 448, CT16S: sceGsSetDefDBuff's pair). The text is
            // drawn into a CT16 buffer at FBP 0x118 (block 0x2300, 640 wide) each frame, then read as a texture by the
            // menus' labels and the message boxes: that buffer is the renderer's auxiliary image 1 (kTextImage), its
            // size its context's SCISSOR. DOTR_GS_FBP=<hex> keeps only the draws into that buffer, to tell them apart.
            // The duel's hand uses the same memory with FBW 5 (320 x 448): each card is drawn there (its frame, picture,
            // stars, ATK / DEF), then drawn on the screen from it (TEX0 TBW 5), five times a frame, the text drawn in the
            // buffer at FBW 10 before and after. The cards' buffer is the renderer's image 2 (kCardImage), with its own
            // size: one image for both would change size (and the renderer clears an image whose size changes) ten
            // times a frame. (Why the cards were empty: toSampledImage; their digits: toVertex's Z16.)
            gs.toTarget = false;
            {
                static const long onlyFbp = [] { const char *e = std::getenv("DOTR_GS_FBP"); return e ? std::strtol(e, nullptr, 16) : -1L; }();
                const uint32_t fbp = static_cast<uint32_t>(gs.frame[c] & 0x1ffu);
                if (fbp == kTextPage)
                {
                    const uint64_t sc = gs.scissor[c];
                    const bool card = ((gs.frame[c] >> 16) & 0x3fu) == kCardFbw;
                    const uint8_t image = card ? kCardImage : kTextImage;
                    gs.toTarget = true;
                    gs.targetW = static_cast<float>(((sc >> 16) & 0x7ff) + 1);
                    gs.targetH = static_cast<float>(((sc >> 48) & 0x7ff) + 1);
                    if (card)
                    {
                        gs.cardFba = gs.cardFba || (gs.fba[c] & 1u) != 0;
                        gs.cardDrawn = true;
                        gs.cardW = gs.targetW;
                        gs.cardH = gs.targetH;
                    }
                    else
                    {
                        gs.textDrawn = true;
                        gs.textW = gs.targetW;
                        gs.textH = gs.targetH;
                    }
                    m.target = image;
                    m.targetWidth = static_cast<uint16_t>(gs.targetW);
                    m.targetHeight = static_cast<uint16_t>(gs.targetH);
                    if (gs.sampleText && gs.sampleImage == image) // (never the image it draws into)
                        gs.skip = true;
                }
                if (onlyFbp >= 0 && fbp != static_cast<uint32_t>(onlyFbp))
                    gs.skip = true;
            }
            const bool zte = (test >> 16) & 1u;
            const uint32_t ztst = (test >> 17) & 3u;
            m.depthTest = zte && ztst >= 2;
            m.depthGreater = ztst == 3;
            m.depthWrite = zte && ((gs.zbuf[c] >> 32) & 1u) == 0;
            // AFAIL (TEST bits 12-13): 1 FB_ONLY and 3 RGB_ONLY keep a failing pixel's colour, so the test decides only
            // its depth (the name entry screen's clear: alpha 0 against "alpha >= 0x80", every pixel written black).
            const uint32_t afail = static_cast<uint32_t>(test >> 12) & 3u;
            gs.depthPass = false;
            if (m.alphaTest && (afail == 1 || afail == 3))
            {
                if (m.depthWrite)
                    gs.depthPass = true;
                else
                    m.alphaTest = false;
            }
            const uint32_t fbmsk = static_cast<uint32_t>(gs.frame[c] >> 32);
            m.colourMask = 0;
            for (int k = 0; k < 4; ++k)
                if (((fbmsk >> (8 * k)) & 0xffu) != 0xffu)
                    m.colourMask |= 1u << k;
            if (m.colourMask == 0 && !m.depthWrite)
                gs.skip = true;
            m.directColour = !tme;
            m.frameAlpha = true; // the alpha the GS writes (As), which the outlines' destination alpha test reads
            if (fge)
            {
                m.fog = true;
                m.fogColour = static_cast<uint32_t>(gs.fogcol & 0xffffffu);
            }
            // SCISSOR in the frame's primitive coordinates (the vertices are put there whatever the context's XYOFFSET:
            // toVertex); a draw into the shadows' buffer is held to it whole.
            const uint64_t sc = gs.scissor[c];
            const bozo::render::Screen s = screen();
            if (gs.toTarget)
            {
                gs.clip[0] = s.originX;
                gs.clip[1] = s.originY;
                gs.clip[2] = s.originX + s.width;
                gs.clip[3] = s.originY + s.height;
            }
            else
            {
                gs.clip[0] = s.originX + static_cast<float>(sc & 0x7ff);
                gs.clip[2] = s.originX + static_cast<float>((sc >> 16) & 0x7ff) + 1.0f;
                gs.clip[1] = s.originY + static_cast<float>((sc >> 32) & 0x7ff);
                gs.clip[3] = s.originY + static_cast<float>((sc >> 48) & 0x7ff) + 1.0f;
            }
            gs.material = m;
            gs.spriteHeld = false;
        }

        Vertex toVertex(const GsVertex &g)
        {
            Gs &gs = g_gs;
            const int c = context();
            const bozo::render::Screen s = screen();
            Vertex v;
            // Each context's own XYOFFSET, put in the frame's (XYOFFSET_1's) primitive coordinates. Half a pixel more: the
            // GS takes a pixel at its corner (pixel x covered for x0 <= x < x1, its texel read at UV(x)), the renderer at
            // its centre (x + 0.5). The game's sprites start their UVs half a texel in (the portraits at u 40.5 for texels
            // 40..47): read at the centre they took the next texel, and magnified the last row and column read past the
            // picture into its neighbour in the texture (thin lines along the HUD's portraits, boxes and map frame).
            // Not at the screen's left or top edge or past it: there the move left the window's first column and row
            // uncovered (at 960 x 720 their centres are a third of a GS pixel in, short of the half), the 3D behind or the
            // clear showing through a black band. Neighbouring sprites move together, so only those edges need it. Sprites
            // (and rectangles drawn as triangles: inSprite) only: a 3D triangle across the edge would be skewed.
            const float corner = pixelCorner() ? 0.5f : 0.0f;
            v.x = g.x - static_cast<float>(gs.xyoffset[c] & 0xffff) / 16.0f;
            v.y = g.y - static_cast<float>((gs.xyoffset[c] >> 32) & 0xffff) / 16.0f;
            if (v.x > 0.0f || !gs.inSprite)
                v.x += corner;
            if (v.y > 0.0f || !gs.inSprite)
                v.y += corner;
            if (gs.toTarget) // the buffer's pixels over the screen's space (the renderer maps it onto the image)
            {
                v.x *= s.width / gs.targetW;
                v.y *= s.height / gs.targetH;
            }
            v.x += s.originX;
            v.y += s.originY;
            v.z = g.z;
            // A 16-bit Z buffer (ZBUF PSM Z16 / Z16S) holds Z clamped to 0xffff, as the GS writes and tests it: the duel
            // hand's cards (their buffer's Z16) draw their background at Z 0xffffff, then the ATK / DEF digits at 0xfffffb
            // with Z >=, both 0xffff there. Compared whole, the digits failed and the cards' lower panel stayed empty.
            const uint32_t zpsm = static_cast<uint32_t>(gs.zbuf[context()] >> 24) & 0xfu;
            if ((zpsm == 2u || zpsm == 0xau) && v.z > 65535.0f)
                v.z = 65535.0f;
            v.rgba = g.rgba;
            v.fog = g.fog / 255.0f;
            if ((attributes() >> 8) & 1) // FST: UV in texels
            {
                const float tw = static_cast<float>(1u << ((gs.tex0[c] >> 26) & 15u));
                const float th = static_cast<float>(1u << ((gs.tex0[c] >> 30) & 15u));
                v.u = g.u / tw;
                v.v = g.v / th;
                v.q = 1.0f;
            }
            else
            {
                const float q = g.q != 0.0f ? g.q : 1.0f;
                v.u = g.s / q;
                v.v = g.t / q;
                v.q = q;
            }
            if (gs.sampleText) // the text's image is its buffer's drawn rectangle, not TEX0's whole size
            {
                v.u *= static_cast<float>(1u << ((gs.tex0[c] >> 26) & 15u)) / gs.sampleW;
                v.v *= static_cast<float>(1u << ((gs.tex0[c] >> 30) & 15u)) / gs.sampleH;
            }
            return v;
        }

        void triangle(const GsVertex &a, const GsVertex &b, const GsVertex &c)
        {
            openBatch();
            Gs &gs = g_gs;
            if (gs.spriteHeld && !gs.inSprite) // a triangle after a held sprite, in the same registers: not held
            {
                if (!gs.batch.empty())
                {
                    flush();
                    gs.batchOpen = true;
                }
                std::fill(gs.material.uvBounds, gs.material.uvBounds + 4, 0.0f);
                gs.spriteHeld = false;
            }
            // Flat (one Z, one Q): no perspective, and its texture coordinates are divided already (toVertex). Given Q 1:
            // the renderer multiplies a vertex by 1 / Q, the GPU divides it back, and the depth came out a step behind
            // the same Z drawn with another Q. "Select initial deck" draws its cards at Q 0.001 over Simon at Q 1, both
            // at Z 0xfffff8 with Z >=: the cards lost the tie and went behind him (issue 5).
            const bool flatTriangle = a.z == b.z && a.z == c.z && a.q == b.q && a.q == c.q;
            for (const GsVertex *g : {&a, &b, &c})
            {
                Vertex v = toVertex(*g);
                if (flatTriangle)
                    v.q = 1.0f;
                g_gs.batch.push_back(v);
            }
            ++g_gs.triangles;
        }

        // A sprite's reads held to its own rectangle of texels. The GS draws the sprites into the 512 x 224 frame, reading
        // at each pixel x the texel under UV(x); the window magnifies that frame (x 1.9, y 3.2 at 960 x 720) and reads
        // between those points, and its last rows and columns took the texel past the sprite, its neighbour in the
        // texture: thin lines along the HUD's portraits, the Magic / Trap tags' stars, the map's frame. The rectangle, u0
        // at the sprite's left: floor(u0) to ceil(u1 - 0.5) - 1, the game's sprites giving 40..48 or 40.5..48.5 (half a
        // texel in, for the GS's pixel corner) for texels 40..47; mirrored (u0 > u1: the map frame's right half, the tags'
        // right ends, 207.5..167.5) floor(u1 + 0.5) to floor(u0). Held to those texels' centres, filtered or not (not to the texels
        // the GS reads at the frame's pixels alone: the text, two texel rows to a line, would lose its last row). Each
        // held sprite is a batch of its own.
        void holdToSprite(const GsVertex &a, const GsVertex &b)
        {
            Gs &gs = g_gs;
            openBatch();
            Material &m = gs.material;
            const int c = context();
            const uint32_t wms = gs.clamp[c] & 3u, wmt = (gs.clamp[c] >> 2) & 3u;
            // The text's buffer too (sampleText: its image, u and v over the buffer's drawn rectangle): a message box's
            // line magnified read the row under it, the next line's tops (a dotted line under the text).
            if (!pixelCorner() || !m.textured || (m.fromFrame && !gs.sampleText) || m.sampleTarget ||
                (!gs.texture && !gs.sampleText) || wms >= 2 || wmt >= 2)
                return; // (REGION_CLAMP / REPEAT: their own bounds)
            const Vertex va = toVertex(a), vb = toVertex(b);
            const float tw = gs.sampleText ? gs.sampleW : static_cast<float>(1u << ((gs.tex0[c] >> 26) & 15u));
            const float th = gs.sampleText ? gs.sampleH : static_cast<float>(1u << ((gs.tex0[c] >> 30) & 15u));
            // The rectangle along one axis: p0 at the sprite's left (top), p1 at its right (bottom), normalized; its texels'
            // centres.
            auto rectangle = [](float p0, float p1, float size, float &lo, float &hi)
            {
                const float t0 = p0 * size, t1 = p1 * size;
                float first, last;
                if (t0 <= t1)
                    first = std::floor(t0), last = std::ceil(t1 - 0.5f) - 1.0f;
                else
                    first = std::floor(t1 + 0.5f), last = std::floor(t0);
                last = std::max(first, last);
                lo = (first + 0.5f) / size;
                hi = (last + 0.5f) / size;
                if (hi <= lo)
                    hi = lo + 1e-6f; // (one texel: the renderer's bounds need hi > lo)
            };
            const bool leftA = a.x <= b.x, topA = a.y <= b.y;
            float bounds[4];
            rectangle(leftA ? va.u : vb.u, leftA ? vb.u : va.u, tw, bounds[0], bounds[2]);
            rectangle(topA ? va.v : vb.v, topA ? vb.v : va.v, th, bounds[1], bounds[3]);
            if (gs.sampleText) // (u and v already over the image: toVertex)
                toSampledImage(bounds, 1.0f, 1.0f);
            if (gs.spriteHeld && std::equal(bounds, bounds + 4, m.uvBounds))
                return;
            if (!gs.batch.empty())
            {
                flush();
                gs.batchOpen = true;
            }
            std::copy(bounds, bounds + 4, m.uvBounds);
            gs.spriteHeld = true;
        }

        // Two triangles of a list making one axis-aligned rectangle: four corners (two shared), two x and two y, and if
        // textured, the texture coordinate following x along u and y along v (a sprite drawn as triangles). Its top-left and
        // bottom-right corners, as a sprite's two would be.
        bool rectangleOf(const GsVertex (&p)[3], const GsVertex (&n)[3], GsVertex &tl, GsVertex &br)
        {
            const bool textured = g_gs.material.textured; // (untextured: the corners alone, the black bands)
            const bool fst = (attributes() >> 8) & 1;
            auto tu = [fst](const GsVertex &g) { return fst ? g.u : g.s / (g.q != 0.0f ? g.q : 1.0f); };
            auto tv = [fst](const GsVertex &g) { return fst ? g.v : g.t / (g.q != 0.0f ? g.q : 1.0f); };
            const GsVertex *all[6] = {&p[0], &p[1], &p[2], &n[0], &n[1], &n[2]};
            const GsVertex *corners[4];
            int count = 0;
            for (const GsVertex *g : all)
            {
                bool seen = false;
                for (int i = 0; i < count; ++i)
                    seen |= corners[i]->x == g->x && corners[i]->y == g->y;
                if (!seen)
                {
                    if (count == 4)
                        return false;
                    corners[count++] = g;
                }
            }
            if (count != 4)
                return false;
            float x0 = corners[0]->x, x1 = x0, y0 = corners[0]->y, y1 = y0;
            for (const GsVertex *g : corners)
                x0 = std::min(x0, g->x), x1 = std::max(x1, g->x), y0 = std::min(y0, g->y), y1 = std::max(y1, g->y);
            if (x0 == x1 || y0 == y1)
                return false;
            const GsVertex *top = nullptr, *bottom = nullptr;
            for (const GsVertex *g : corners)
            {
                if ((g->x != x0 && g->x != x1) || (g->y != y0 && g->y != y1))
                    return false;
                if (textured && !fst && g->q != corners[0]->q)
                    return false;
                // every corner on the left shares the left's u, on the top the top's v (and so on)
                for (const GsVertex *h : corners)
                    if (textured && ((h->x == g->x && tu(*h) != tu(*g)) || (h->y == g->y && tv(*h) != tv(*g))))
                        return false;
                if (g->x == x0 && g->y == y0)
                    top = g;
                if (g->x == x1 && g->y == y1)
                    bottom = g;
            }
            if (!top || !bottom)
                return false;
            tl = *top;
            br = *bottom;
            return true;
        }

        // A triangle of a list, strip or fan. Two in a row making one axis-aligned rectangle, its texels too, in the same
        // batch: a sprite drawn as triangles (the message boxes' lines: a strip of four), held to its texels as a sprite is
        // (holdToSprite; unheld, the line magnified read the row under it, the next line's tops: a dotted line under the
        // text). The first is taken back out of the batch and both go in held.
        void pairedTriangle(const GsVertex &a, const GsVertex &b, const GsVertex &c)
        {
            Gs &gs = g_gs;
            const GsVertex t[3] = {a, b, c};
            GsVertex tl, br;
            openBatch(); // (a new batch: the first triangle is not in it)
            if (gs.lastTriangleAt == gs.triangles && gs.lastTriangleBatch == gs.batchSerial && gs.batch.size() >= 3 &&
                rectangleOf(gs.lastTriangle, t, tl, br))
            {
                gs.batch.resize(gs.batch.size() - 3);
                gs.triangles -= 1;
                const GsVertex first[3] = {gs.lastTriangle[0], gs.lastTriangle[1], gs.lastTriangle[2]};
                gs.inSprite = true;
                holdToSprite(tl, br);
                triangle(first[0], first[1], first[2]);
                triangle(t[0], t[1], t[2]);
                gs.inSprite = false;
                gs.lastTriangleAt = ~0ull;
                return;
            }
            triangle(t[0], t[1], t[2]);
            std::copy(t, t + 3, gs.lastTriangle);
            gs.lastTriangleAt = gs.triangles;
            gs.lastTriangleBatch = gs.batchSerial;
        }

        // A line (or a point: a == b) as two triangles, one GS pixel across its minor axis: the GS steps a line along its
        // major axis and colours one pixel per step, the one its minor coordinate falls in; here it is the band half a
        // pixel either side of the line (toVertex's pixel corner then puts that band on the same pixels). Lines were not
        // drawn before: the field's cursor, the frames around a chosen card or square (white, red) were missing.
        void line(const GsVertex &a, const GsVertex &b)
        {
            const float dx = b.x - a.x, dy = b.y - a.y;
            const bool across = std::fabs(dx) >= std::fabs(dy); // x major: the band runs across, half a pixel up and down
            const float ox = across ? 0.0f : 0.5f, oy = across ? 0.5f : 0.0f;
            GsVertex a0 = a, a1 = a, b0 = b, b1 = b;
            a0.x -= ox; a0.y -= oy; a1.x += ox; a1.y += oy;
            b0.x -= ox; b0.y -= oy; b1.x += ox; b1.y += oy;
            if (a.x == b.x && a.y == b.y) // a point: the pixel square
            {
                a0.x = b0.x = a.x - 0.5f; a1.x = b1.x = a.x + 0.5f;
                a0.y = a1.y = a.y - 0.5f; b0.y = b1.y = a.y + 0.5f;
            }
            triangle(a0, a1, b0);
            triangle(a1, b1, b0);
        }

        // A vertex kick (XYZ2 / XYZF2; adc: XYZ3 / XYZF3, queued with no draw): the primitive assembled as the GS does.
        void kickVertex(uint32_t x, uint32_t y, uint32_t z, uint32_t fog, bool adc)
        {
            Gs &gs = g_gs;
            const GsVertex v{static_cast<float>(x) / 16.0f, static_cast<float>(y) / 16.0f, static_cast<float>(z), gs.s, gs.t, gs.q,
                             static_cast<float>(gs.uv & 0x3fff) / 16.0f, static_cast<float>((gs.uv >> 16) & 0x3fff) / 16.0f,
                             static_cast<float>(fog), gs.rgba};
            const bool flat = ((attributes() >> 3) & 1) == 0; // IIP 0: the last vertex's colour for the whole primitive
            switch (gs.prim & 7u)
            {
            case 3: // triangles
                gs.queue[gs.queued++] = v;
                if (gs.queued == 3)
                {
                    if (!adc)
                    {
                        GsVertex a = gs.queue[0], b = gs.queue[1];
                        if (flat)
                            a.rgba = b.rgba = v.rgba;
                        pairedTriangle(a, b, gs.queue[2]);
                    }
                    gs.queued = 0;
                }
                break;
            case 4: // strip
                if (gs.queued == 3)
                {
                    gs.queue[0] = gs.queue[1];
                    gs.queue[1] = gs.queue[2];
                    gs.queued = 2;
                }
                gs.queue[gs.queued++] = v;
                if (gs.queued == 3 && !adc)
                {
                    GsVertex a = gs.queue[0], b = gs.queue[1];
                    if (flat)
                        a.rgba = b.rgba = v.rgba;
                    pairedTriangle(a, b, gs.queue[2]);
                }
                break;
            case 5: // fan
                if (gs.queued == 3)
                {
                    gs.queue[1] = gs.queue[2];
                    gs.queued = 2;
                }
                gs.queue[gs.queued++] = v;
                if (gs.queued == 3 && !adc)
                {
                    GsVertex a = gs.queue[0], b = gs.queue[1];
                    if (flat)
                        a.rgba = b.rgba = v.rgba;
                    pairedTriangle(a, b, gs.queue[2]);
                }
                break;
            case 6: // sprite: two corners
                gs.queue[gs.queued++] = v;
                if (gs.queued == 2)
                {
                    if (!adc)
                    {
                        const GsVertex &a = gs.queue[0], &b = gs.queue[1];
                        GsVertex tl = a, tr = a, bl = a, br = b;
                        tr.x = b.x; tr.s = b.s; tr.u = b.u;
                        bl.y = b.y; bl.t = b.t; bl.v = b.v;
                        tl.rgba = tr.rgba = bl.rgba = b.rgba;
                        tl.z = tr.z = bl.z = b.z;
                        tl.q = tr.q = bl.q = br.q = b.q;
                        g_gs.inSprite = true;
                        holdToSprite(tl, br);
                        triangle(tl, tr, bl);
                        triangle(tr, br, bl);
                        g_gs.inSprite = false;
                    }
                    gs.queued = 0;
                }
                break;
            case 0: // point
                if (!adc)
                    line(v, v);
                gs.queued = 0;
                break;
            case 1: // lines
                gs.queue[gs.queued++] = v;
                if (gs.queued == 2)
                {
                    if (!adc)
                    {
                        GsVertex a = gs.queue[0];
                        if (flat)
                            a.rgba = v.rgba;
                        line(a, v);
                    }
                    gs.queued = 0;
                }
                break;
            case 2: // line strip
                if (gs.queued == 2)
                {
                    gs.queue[0] = gs.queue[1];
                    gs.queued = 1;
                }
                gs.queue[gs.queued++] = v;
                if (gs.queued == 2 && !adc)
                {
                    GsVertex a = gs.queue[0];
                    if (flat)
                        a.rgba = v.rgba;
                    line(a, v);
                }
                break;
            default: // 7: reserved
                gs.queued = 0;
                break;
            }
        }

        void setPrim(uint64_t value)
        {
            g_gs.prim = value & 0x7ff;
            g_gs.queued = 0;
        }

        void writeRegister(uint32_t reg, uint64_t value)
        {
            Gs &gs = g_gs;
            switch (reg)
            {
            case 0x00: setPrim(value); break;
            case 0x01: gs.rgba = static_cast<uint32_t>(value); { const uint32_t q = static_cast<uint32_t>(value >> 32); std::memcpy(&gs.q, &q, 4); } break;
            case 0x02: { const uint32_t s = static_cast<uint32_t>(value), t = static_cast<uint32_t>(value >> 32); std::memcpy(&gs.s, &s, 4); std::memcpy(&gs.t, &t, 4); } break;
            case 0x03: gs.uv = static_cast<uint32_t>(value); break;
            case 0x04: kickVertex(value & 0xffff, (value >> 16) & 0xffff, (value >> 32) & 0xffffff, (value >> 56) & 0xff, false); break;
            case 0x05: kickVertex(value & 0xffff, (value >> 16) & 0xffff, static_cast<uint32_t>(value >> 32), gs.fog, false); break;
            case 0x06: case 0x07: // TEX0: its CLD may load the CLUT buffer (the open batch was decoded with the old one)
                gs.tex0[reg - 0x06] = value;
                if (dotr::tex::loadClut(value))
                    flush();
                break;
            case 0x16: case 0x17: // TEX2: TEX0's palette fields (and PSM), a CLUT load as TEX0's
            {
                const uint64_t fields = 0x3full << 20 | ~0ull << 37;
                uint64_t &tex0 = gs.tex0[reg - 0x16];
                tex0 = (tex0 & ~fields) | (value & fields);
                if (dotr::tex::loadClut(tex0))
                    flush();
                break;
            }
            case 0x1c: dotr::tex::setTexclut(value); break;
            case 0x08: gs.clamp[0] = value; break;
            case 0x09: gs.clamp[1] = value; break;
            case 0x0a: gs.fog = static_cast<uint32_t>(value >> 56); break;
            case 0x0c: kickVertex(value & 0xffff, (value >> 16) & 0xffff, (value >> 32) & 0xffffff, (value >> 56) & 0xff, true); break;
            case 0x0d: kickVertex(value & 0xffff, (value >> 16) & 0xffff, static_cast<uint32_t>(value >> 32), gs.fog, true); break;
            case 0x14: gs.tex1[0] = value; break;
            case 0x15: gs.tex1[1] = value; break;
            case 0x18: case 0x19:
                if (gs.xyoffset[reg - 0x18] != value && std::getenv("DOTR_XYOFFSET_TRACE"))
                    std::printf("[dotr:gs] XYOFFSET_%d %llu,%llu\n", reg - 0x17,
                                (unsigned long long)(value & 0xffff) / 16, (unsigned long long)(value >> 32 & 0xffff) / 16);
                gs.xyoffset[reg - 0x18] = value;
                break;
            case 0x1a: gs.prmodecont = value; break;
            case 0x1b: gs.prmode = value; break;
            case 0x3b: gs.texa = value; dotr::tex::setTexa(value); break;
            case 0x3d: gs.fogcol = value; break;
            case 0x40: gs.scissor[0] = value; break;
            case 0x41: gs.scissor[1] = value; break;
            case 0x42: gs.alpha[0] = value; break;
            case 0x43: gs.alpha[1] = value; break;
            case 0x47: gs.test[0] = value; break;
            case 0x48: gs.test[1] = value; break;
            case 0x4a: gs.fba[0] = value; break;
            case 0x4b: gs.fba[1] = value; break;
            case 0x4c:
                if (gs.frame[0] != value && std::getenv("DOTR_XYOFFSET_TRACE"))
                    std::printf("[dotr:gs] FRAME_1 %#llx\n", (unsigned long long)value);
                gs.frame[0] = value;
                break;
            case 0x4d: gs.frame[1] = value; break;
            case 0x4e: gs.zbuf[0] = value; break;
            case 0x4f: gs.zbuf[1] = value; break;
            case 0x50: gs.bitbltbuf = value; break;
            case 0x51: gs.trxpos = value; break;
            case 0x52: gs.trxreg = value; break;
            case 0x53: // TRXDIR: host to local starts an IMAGE transfer; local to local copies between kept images
                imageCut(); // (the one before, if it ended short)
                gs.image.clear();
                gs.imaging = (value & 3) == 0;
                if ((value & 3) == 2)
                    flush(); // (as an upload: the draws before it used the old texels)
                if ((value & 3) == 2 && !dotr::tex::copyLocal(gs.bitbltbuf, gs.trxpos, gs.trxreg) && trace())
                    std::printf("[dotr:gs] local->local bitbltbuf %016llx trxpos %016llx trxreg %016llx not made\n",
                                (unsigned long long)gs.bitbltbuf, (unsigned long long)gs.trxpos, (unsigned long long)gs.trxreg);
                break;
            default: break; // TEXFLUSH, MIPTBP, DIMX, DTHE, COLCLAMP, PABE, FBA, SIGNAL, FINISH, LABEL...
            }
        }

        // A GIF path's packet state: a packet goes on across transfers (a VIF1 DIRECT's IMAGE tag, its texels in the
        // DIRECTs after it), as the GIF keeps it.
        struct GifPath
        {
            uint64_t tag[2] = {};
            uint32_t total = 0, k = 0, nreg = 16, flg = 0;
            bool inPacket = false;
        };
        GifPath g_path1, g_path2, g_path3; // VU1 XGKICK (PATH1); VIF1 DIRECT (PATH2); the GIF channel (PATH3)

        void packedRegister(uint32_t reg, const uint64_t q[2])
        {
            Gs &gs = g_gs;
            const uint32_t w0 = static_cast<uint32_t>(q[0]), w1 = static_cast<uint32_t>(q[0] >> 32);
            const uint32_t w2 = static_cast<uint32_t>(q[1]), w3 = static_cast<uint32_t>(q[1] >> 32);
            switch (reg)
            {
            case 0x0: setPrim(q[0]); break;
            case 0x1: gs.rgba = (w0 & 0xff) | (w1 & 0xff) << 8 | (w2 & 0xff) << 16 | (w3 & 0xff) << 24; break;
            case 0x2: std::memcpy(&gs.s, &w0, 4); std::memcpy(&gs.t, &w1, 4); std::memcpy(&gs.q, &w2, 4); break;
            case 0x3: gs.uv = (w0 & 0x3fff) | (w1 & 0x3fff) << 16; break;
            case 0x4: kickVertex(w0 & 0xffff, w1 & 0xffff, (w2 >> 4) & 0xffffff, (w3 >> 4) & 0xff, (w3 >> 15) & 1); break;
            case 0x5: kickVertex(w0 & 0xffff, w1 & 0xffff, w2, gs.fog, (w3 >> 15) & 1); break;
            case 0xa: gs.fog = (w3 >> 4) & 0xff; break;
            case 0xc: kickVertex(w0 & 0xffff, w1 & 0xffff, (w2 >> 4) & 0xffffff, (w3 >> 4) & 0xff, true); break;
            case 0xd: kickVertex(w0 & 0xffff, w1 & 0xffff, w2, gs.fog, true); break;
            case 0xe: writeRegister(w2 & 0xff, q[0]); break;
            case 0xf: break;
            default: writeRegister(reg, q[0]); break;
            }
        }

        void imageData(const uint64_t q[2])
        {
            Gs &gs = g_gs;
            if (!gs.imaging)
                return;
            gs.imageShort = false; // (the transfer goes on)
            gs.image.insert(gs.image.end(), reinterpret_cast<const uint8_t *>(q), reinterpret_cast<const uint8_t *>(q) + 16);
            const uint32_t psm = (gs.bitbltbuf >> 56) & 0x3f;
            const uint32_t bpp = psm == 0 ? 32 : psm == 1 ? 24 : (psm == 2 || psm == 0xa) ? 16 : psm == 0x13 ? 8 : psm == 0x14 ? 4 : 32;
            const uint64_t need = ((gs.trxreg & 0xfff) * ((gs.trxreg >> 32) & 0xfff) * bpp + 7) / 8;
            if (gs.image.size() >= need) // the rectangle complete: kept as an upload
            {
                keepImage(gs.trxreg);
                gs.imaging = false;
                gs.image.clear();
            }
        }

        // One qword through a GIF path: a tag, or the next item of the packet it opened (PACKED, REGLIST, IMAGE).
        void gifQword(GifPath &p, const uint64_t q[2])
        {
            g_gs.path = &p == &g_path1 ? 1 : &p == &g_path2 ? 2 : 3;
            if (!p.inPacket)
            {
                p.tag[0] = q[0];
                p.tag[1] = q[1];
                const uint32_t nloop = q[0] & 0x7fff;
                p.flg = (q[0] >> 58) & 3;
                p.nreg = (q[0] >> 60) & 15;
                if (!p.nreg)
                    p.nreg = 16;
                if (((q[0] >> 46) & 1) && p.flg == 0)
                    setPrim((q[0] >> 47) & 0x7ff);
                p.total = p.flg == 0 ? nloop * p.nreg : p.flg == 1 ? (nloop * p.nreg + 1) / 2 : nloop;
                p.k = 0;
                p.inPacket = p.total != 0;
                return;
            }
            if (p.flg == 0)
                packedRegister((p.tag[1] >> (4 * (p.k % p.nreg))) & 15, q);
            else if (p.flg == 1)
            {
                const uint32_t words = p.total * 2, first = 2 * p.k;
                const uint32_t items = (p.tag[0] & 0x7fff) * p.nreg;
                writeRegister((p.tag[1] >> (4 * (first % p.nreg))) & 15, q[0]);
                if (first + 1 < items)
                    writeRegister((p.tag[1] >> (4 * ((first + 1) % p.nreg))) & 15, q[1]);
                (void)words;
            }
            else
                imageData(q);
            if (++p.k >= p.total)
            {
                p.inPacket = false;
                if (p.flg >= 2 && g_gs.imaging && !g_gs.image.empty())
                    g_gs.imageShort = true; // (the rectangle not whole yet: kept as it is unless more comes first)
            }
        }

        const uint8_t *qwordAt(uint8_t *ram, uint8_t *spr, uint32_t address)
        {
            return (address & 0x80000000u) ? spr + (address & 0x3ff0u) : ram + (address & 0x1fffff0u);
        }

        // A source chain's tags and data in transfer order: (tag qword address or 0, data qword addresses).
        template <typename Tag, typename Data>
        void walkChain(uint8_t *ram, uint8_t *spr, uint32_t tagAddress, Tag onTag, Data onData)
        {
            uint32_t stack[2] = {}, depth = 0, at = tagAddress;
            auto data = [&](uint32_t address, uint32_t qwc)
            {
                for (uint32_t k = 0; k < qwc; ++k)
                    onData(qwordAt(ram, spr, address + 16 * k));
            };
            for (int guard = 0; guard < 1 << 16; ++guard)
            {
                uint32_t t[4];
                std::memcpy(t, qwordAt(ram, spr, at), 16);
                const uint32_t qwc = t[0] & 0xffff, id = (t[0] >> 28) & 7, addr = t[1];
                // DOTR_CHAIN_TAGS=1 (debugging): every tag walked.
                static const bool tags = [] { const char *e = std::getenv("DOTR_CHAIN_TAGS"); return e && *e == '1'; }();
                if (tags)
                    std::printf("[dotr:tag] %08x: %08x %08x %08x %08x (id %u qwc %u depth %u)\n", at, t[0], t[1], t[2], t[3], id,
                                qwc, depth);
                onTag(t);
                bool end = false;
                switch (id)
                {
                case 0: data(addr, qwc); end = true; break;                       // refe
                case 1: data(at + 16, qwc); at += 16 + 16 * qwc; break;            // cnt
                case 2: data(at + 16, qwc); at = addr; break;                      // next
                case 3: case 4: data(addr, qwc); at += 16; break;                  // ref, refs
                case 5:                                                            // call
                    data(at + 16, qwc);
                    if (depth < 2)
                        stack[depth++] = at + 16 + 16 * qwc;
                    at = addr;
                    break;
                case 6:                                                            // ret
                    data(at + 16, qwc);
                    if (depth)
                        at = stack[--depth];
                    else
                        end = true;
                    break;
                default: data(at + 16, qwc); end = true; break;                    // end
                }
                if (end)
                    break;
            }
        }

        // A chain to the GIF (PATH3): its data, one GIF stream.
        void gifChain(uint8_t *ram, uint8_t *spr, uint32_t tag)
        {
            std::vector<const uint8_t *> qwords;
            walkChain(ram, spr, tag, [](const uint32_t *) {}, [&](const uint8_t *q) { qwords.push_back(q); });
            for (const uint8_t *qw : qwords)
            {
                uint64_t q[2];
                std::memcpy(q, qw, 16);
                gifQword(g_path3, q);
            }
        }

        // A chain to VIF1 (TTE: each tag's upper two words are VIF codes): the codes followed, DIRECT packets drawn.
        uint64_t g_frames = 0; // the frames published

        // `tte`: the tags' upper words are VIF codes (the game's own kick, CHCR 0x145). BozoEngine's sceDmaSend starts
        // VIF1 with CHCR 0x105 (no TTE): those tags send nothing to VIF1, their upper words are not codes (read as codes,
        // they set STCYCL 0 and the stream after went out of step: VU1 programs on garbage).
        void vifChain(uint8_t *ram, uint8_t *spr, uint32_t tag, bool tte)
        {
            // The stream as words, each tag's two VIF words in their place (words 2 and 3 of a qword) so DIRECT's data
            // stays qword-aligned; without TTE, the tags' qwords left out.
            std::vector<uint32_t> w;
            walkChain(
                ram, spr, tag,
                [&](const uint32_t *t)
                {
                    if (!tte)
                        return;
                    w.push_back(0);
                    w.push_back(0);
                    w.push_back(t[2]);
                    w.push_back(t[3]);
                },
                [&](const uint8_t *q)
                {
                    uint32_t v[4];
                    std::memcpy(v, q, 16);
                    w.insert(w.end(), v, v + 4);
                });
            // DOTR_VIF_DUMP=<frame> (debugging): that frame's VIF1 stream as words (each tag's two VIF words in place) to
            // dotr_vif.bin.
            static const long long dumpAt = [] { const char *e = std::getenv("DOTR_VIF_DUMP"); return e ? std::atoll(e) : -1LL; }();
            if (static_cast<long long>(g_frames) == dumpAt)
                if (FILE *f = std::fopen("dotr_vif.bin", "ab"))
                {
                    std::fwrite(w.data(), 4, w.size(), f);
                    std::fclose(f);
                }
            size_t i = tte ? 2 : 0; // (the first tag's VIF words)
            while (i < w.size())
            {
                const uint32_t code = w[i];
                const uint32_t cmd = (code >> 24) & 0x7f, imm = code & 0xffff;
                if (cmd != 0x50 && cmd != 0x51)
                {
                    // VU1's commands (UNPACK, MPG, MSCAL / MSCNT, the cycle, mask, row and buffer registers):
                    // runtime/dotr_vu1.cpp, its programs' packets back here as PATH1.
                    i = dotr::vu1::command(w.data(), i, w.size());
                    continue;
                }
                ++i;
                // DIRECT, DIRECTHL: a GIF stream of imm qwords (0: 65536)
                i = (i + 3) & ~size_t(3);
                const uint32_t qwc = imm ? imm : 0x10000;
                const uint32_t have = static_cast<uint32_t>(std::min<size_t>(qwc, (w.size() - i) / 4));
                const size_t start = i;
                for (uint32_t k = 0; k < have; ++k)
                {
                    uint64_t q[2];
                    std::memcpy(q, &w[start + 4 * k], 16);
                    gifQword(g_path2, q);
                }
                i += static_cast<size_t>(qwc) * 4;
            }
        }

        // sceDmaSend(chan, tag): the chain read natively, then the engine's libdma completes the transfer (its handlers).
        void dmaSend(uint8_t *ram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t channel = ctx->r[4].uw[0], tag = ctx->r[5].uw[0];
            ++g_gs.sends;
            if (channel == kVif1Channel)
                vifChain(ram, bozo::port::scratchpad(rt), tag, false);
            else if (channel == kGifChannel)
                gifChain(ram, bozo::port::scratchpad(rt), tag);
            else if (trace())
                std::printf("[dotr:gs] sceDmaSend channel %08x tag %08x from %x: not read\n", channel, tag, ctx->r[31].uw[0]);
            bozo::port::callLibrary(rt, ctx, kSceDmaSend);
        }

        bool g_open = false;

        // The game's own VIF1 kick, once a frame (0x209bac..0x209be4, after sceGsSyncPath): QWC = 0, TADR = the frame's
        // chain, D_STAT = 2, CHCR = 0x145 (source chain, TTE, start). The store itself goes on to the engine's DMA (the
        // channel ends at once, as the game's polls expect). The chain is read later, at the frame's sceGsSyncV: the
        // game kicks it before its last tag is written (the console's DMA is still on the first packets when the CPU
        // writes the end tag; read at the kick, the walk ran past the list's end into vertex data).
        Runtime *g_rt = nullptr;
        uint32_t g_vif1Tadr = 0;
        bool g_vif1Pending = false, g_vif1Tte = false;
        uint32_t g_vif1Chain = 0;
        bool vif1Store(uint32_t pc, uint32_t address, uint32_t value)
        {
            if ((address >> 16) == 0x1200 && std::getenv("DOTR_XYOFFSET_TRACE"))
                std::printf("[dotr:gs] pc %#x privileged %#x = %#x\n", pc, address, value);
            if (address == kVif1Channel + 0x30)
                g_vif1Tadr = value;
            else if (address == kVif1Channel && (value & 0x100) && ((value >> 2) & 3) == 1 && g_rt)
            {
                if (g_vif1Pending) // (two kicks before a sceGsSyncV: the first read now)
                    vifChain(g_rt->memory.ram(), bozo::port::scratchpad(g_rt), g_vif1Chain, g_vif1Tte);
                ++g_gs.sends;
                g_vif1Pending = true;
                g_vif1Chain = g_vif1Tadr;
                g_vif1Tte = (value & 0x40) != 0;
            }
            return false;
        }

        // sceGsPutDrawEnv(giftag): the draw environment (its A+D packet: FRAME_1, ZBUF_1, XYOFFSET_1, SCISSOR_1, ...) is
        // sent by the library through PATH3, past the port's VIF1 chain: the same registers are set here too. The frame's
        // origin is that XYOFFSET_1 (1728, 1824: the 640 x 448 frame centred at 2048).
        void putDrawEnv(uint8_t *, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t tag = ctx->r[4].uw[0] & 0x1ffffff0u;
            const uint8_t *ram = rt->memory.ram();
            uint64_t q[2];
            std::memcpy(q, ram + tag, 16);
            const uint32_t nloop = q[0] & 0x7fff;
            for (uint32_t i = 0; i < nloop && tag + 16 * (i + 2) <= 0x2000000u; ++i)
            {
                std::memcpy(q, ram + tag + 16 * (i + 1), 16);
                writeRegister(static_cast<uint32_t>(q[1] & 0xff), q[0]);
            }
            bozo::port::callLibrary(rt, ctx, kSceGsPutDrawEnv);
        }

        // sceGsSyncV(mode): the frame the game sent is published, then the frame ends (BozoEngine's sceGsSyncV gives the
        // field's parity).
        void syncV(uint8_t *, R5900Context *ctx, Runtime *rt)
        {
            // The movie player (0x242470, called from 0x1a84a4) has returned: the game's wrapper calls sceGsSyncV next.
            // The game links no sceMpegDelete, so libmpeg's decoder would stay with the movie's last pictures (and a save
            // state would wait for ever: "a movie is playing"). Released here as sceMpegDelete does.
            if (ctx->r[31].uw[0] == 0x1a84b8u)
            {
                bozo::libs::MpegState &mpeg = bozo::port::libraries(rt).mpeg;
                mpeg.active = false;
                mpeg.decoder.reset();
                mpeg.decoded.clear();
                if (bozo::port::libraries(rt).movieSound)
                    bozo::port::libraries(rt).movieSound->stop();
            }
            // The game draws at 30 frames a second (its VIF1 kick every other sceGsSyncV): a vblank with nothing sent
            // keeps the picture shown, as the GS's frame buffer does.
            if (g_vif1Pending)
            {
                g_vif1Pending = false;
                vifChain(rt->memory.ram(), bozo::port::scratchpad(rt), g_vif1Chain, g_vif1Tte);
            }
            if (g_gs.sends || !g_pending.empty())
                publish();
            bozo::port::frameEnd(rt, ctx);
            bozo::port::callLibrary(rt, ctx, kSceGsSyncV);
        }
    } // namespace

    // Save states: the GS registers the port models and the VIF1 kick waiting for sceGsSyncV (the draws in flight are
    // not kept: the game sends its whole frame again).
    void state(bozo::state::Archive &a)
    {
        Gs &gs = g_gs;
        bozo::state::fields(a, gs.prim, gs.tex0, gs.tex1, gs.clamp, gs.alpha, gs.test, gs.zbuf, gs.frame, gs.xyoffset,
                            gs.scissor, gs.fogcol, gs.texa, gs.prmodecont, gs.prmode, gs.bitbltbuf, gs.trxpos, gs.trxreg,
                            gs.shadowDrawn, gs.textDrawn, gs.rgba, gs.uv, gs.fog);
        bozo::state::fields(a, g_vif1Tadr, g_vif1Pending, g_vif1Tte, g_vif1Chain);
        bozo::state::pod(a, g_path1);
        bozo::state::pod(a, g_path2);
        bozo::state::pod(a, g_path3);
        if (a.loading())
        {
            gs.image.clear();
            gs.imaging = gs.imageShort = false;
            gs.queued = 0;
            gs.batchOpen = false;
            gs.texture.reset();
            gs.batch.clear();
            g_pending.clear();
        }
    }

    // Before it, a movie's frames ended only in runtime/dotr_movie.cpp: the vblank handler's draws of each picture (a
    // 2-4 MB texture each) stayed pending to the movie's end, 12 GB in the opening movie.
    void dropFrame()
    {
        flush();
        g_gs.batchOpen = false;
        g_gs.texture.reset();
        g_pending.clear();
    }

    void queueDraw(const Material &material, const Vertex *vertices, uint32_t count,
                   std::shared_ptr<const bozo::render::Texture> texture)
    {
        flush();
        const bozo::render::Screen s = screen();
        g_pending.push_back({{s.originX, s.originY, s.originX + s.width, s.originY + s.height}, material,
                             std::vector<Vertex>(vertices, vertices + count), std::move(texture)});
    }

    bool (*widescreenWanted)() = nullptr;
    void (*widescreenShown)(bool) = nullptr;

    bool widescreenOn()
    {
        static const bool forced = [] { const char *e = std::getenv("DOTR_WIDESCREEN"); return e && *e == '1'; }();
        // DOTR_WIDESCREEN_FROM=<n>: forced on from the n-th frame published (a test following a 4:3 pad script).
        static const long long from = [] { const char *e = std::getenv("DOTR_WIDESCREEN_FROM"); return e ? std::atoll(e) : 0LL; }();
        if (forced && static_cast<long long>(g_frames) < from)
            return false;
        return forced || (widescreenWanted && widescreenWanted());
    }

    void showShape(bool wide)
    {
        static bool shown = false;
        if (wide != shown && widescreenShown)
            widescreenShown(wide);
        shown = wide;
    }

    namespace
    {
        // A wide frame's 2D: the draws other than VU1's (path 1, the 3D), short of the whole width (a clear, a fade:
        // stretched with the picture). They are put together into the pieces they make (their extents touching: a
        // panel, its text, a card), and each piece is narrowed 3/4, which keeps its shape in the 16:9 picture, about the
        // edge it is near: a piece left of the middle keeps its distance from the left edge, one to the right from the
        // right edge, one in the middle stays there. In a frame without 3D a picture over the whole width (a backdrop)
        // keeps its shape about the middle.
        // The text is drawn into its own buffer (kTextImage, the screen's size), then put on the screen whole (a quad
        // over the screen reading it 1:1): the text draws join the pieces where they are in the buffer, and each such
        // copy becomes one quad per piece's text (drawn in the buffer since its last clear), moved with its piece. The
        // hand's cards are drawn in their own buffer, then each put on the screen as a quad: that quad is a piece.
        // The buffer keeps its text from frame to frame until the game clears it: the text drawn in earlier frames
        // (g_textKept, its extents) joins the pieces too.
        std::vector<std::array<float, 4>> g_textKept;

        void adaptWide(std::vector<PendingDraw> &draws, const bozo::render::Screen &s)
        {
            const float left = s.originX, right = s.originX + s.width, w = s.width, top = s.originY, h = s.height;
            // (3D on the screen: not the main menu's gems, drawn into the text buffer, which leave its backdrop a picture.)
            const bool scene = std::any_of(draws.begin(), draws.end(),
                                           [](const PendingDraw &d) { return d.path == 1 && !d.material.target; });
            struct Box { size_t draw; float x0, y0, x1, y1; bool text; };
            struct Copy { size_t draw, first, end; }; // a text copy: the text boxes [first, end) since the buffer's clear
            std::vector<Box> boxes;
            std::vector<Copy> copies;
            std::vector<size_t> textBoxes; // indices into boxes, since the text buffer's last clear
            std::vector<std::vector<size_t>> textRuns;
            // The 3D drawn into the text buffer since its last clear: un-narrowed at the end (its copy a piece's part,
            // the hand's chosen card), unless the buffer is put on the screen whole (the field's summoned monster): then
            // it stays as the scene is, and that copy stays whole.
            std::vector<size_t> textScene;
            const auto unNarrow = [&](PendingDraw &d)
            {
                const float cx = left + w * 0.5f;
                for (Vertex &v : d.vertices)
                    v.x = cx + (v.x - cx) / 0.75f;
            };
            for (const auto &r : g_textKept)
            {
                textBoxes.push_back(boxes.size());
                boxes.push_back({draws.size(), r[0], r[1], r[2], r[3], true});
            }
            for (size_t i = 0; i < draws.size(); ++i)
            {
                PendingDraw &d = draws[i];
                const Material &m = d.material;
                if (d.path == 1 && m.target)
                {
                    // The 3D drawn into an off-screen buffer (a monster's model in the hand's chosen card, in the duel
                    // field's summon), put on the screen later as 2D: the view's narrowing undone (about the screen
                    // matrix's centre, the screen's middle), the 2D copy is narrowed with its piece.
                    if (m.target == kTextImage)
                        textScene.push_back(i);
                    else
                        unNarrow(d);
                    continue;
                }
                if (d.path == 1 || d.vertices.empty())
                    continue;
                Box b{i, 1e9f, 1e9f, -1e9f, -1e9f, false};
                for (const Vertex &v : d.vertices)
                    b.x0 = std::min(b.x0, v.x), b.x1 = std::max(b.x1, v.x), b.y0 = std::min(b.y0, v.y), b.y1 = std::max(b.y1, v.y);
                const bool whole = b.x0 <= left + 0.5f && b.x1 >= right - 0.5f;
                if (m.target)
                {
                    if (m.target != kTextImage || m.targetWidth != w || m.targetHeight != h)
                        continue; // (the cards' buffer: its quads on the screen are the pieces)
                    if (whole && !m.depthTest)
                    {
                        textBoxes.clear(); // (a clear; not a shade over the buffer, depth tested: the summon's)
                        for (size_t k : textScene)
                            unNarrow(draws[k]);
                        textScene.clear();
                    }
                    else if (!whole)
                    {
                        b.text = true;
                        textBoxes.push_back(boxes.size());
                        boxes.push_back(b);
                    }
                    continue;
                }
                if (m.fromFrame && m.source == kTextImage && whole && b.y0 <= top + 0.5f && b.y1 >= top + h - 0.5f)
                {
                    // The text put on the screen 1:1 (u, v the screen's place in the buffer).
                    bool oneToOne = true;
                    for (const Vertex &v : d.vertices)
                        oneToOne = oneToOne && std::fabs((v.x - left) / w - v.u) < 0.01f && std::fabs((v.y - top) / h - v.v) < 0.01f;
                    if (oneToOne && !textScene.empty())
                    {
                        textScene.clear(); // (the scene's part: the copy kept whole)
                        continue;
                    }
                    if (oneToOne)
                    {
                        copies.push_back({i, textRuns.size(), 0});
                        textRuns.push_back(textBoxes);
                        continue;
                    }
                }
                if (m.fromFrame && m.source != kTextImage && m.source != kCardImage)
                    continue; // (the frame read back)
                // Placed by the game through the screen matrix (narrowed with the 3D already): the hand's cards (their
                // buffer's copies) and what is drawn at a depth of the scene (not 0, short of the 2D's ~0xfffff8: the
                // chosen card's frame, the field's card pictures).
                if (m.fromFrame && m.source == kCardImage)
                    continue;
                if (d.vertices[0].z > 0.0f && d.vertices[0].z < static_cast<float>(0xfff000))
                {
                    // A shade the game lays over the 4:3 screen (the duel's row highlight, its corners just past the
                    // screen's edges): its corners past the 4:3 edges go as far past the wide frame's.
                    if (!m.textured)
                    {
                        const float cx = left + w * 0.5f, edge43 = w * 0.5f * 0.75f;
                        for (Vertex &v : d.vertices)
                            if (std::fabs(v.x - cx) > edge43)
                                v.x = cx + (v.x > cx ? 1.0f : -1.0f) * (w * 0.5f + (std::fabs(v.x - cx) - edge43) / 0.75f);
                    }
                    continue;
                }
                if (whole)
                {
                    if (!scene && m.textured && !m.fromFrame)
                    {
                        const float cx = left + w * 0.5f;
                        for (Vertex &v : d.vertices)
                            v.x = cx + (v.x - cx) * 0.75f;
                    }
                    continue;
                }
                boxes.push_back(b);
            }
            for (size_t k : textScene)
                unNarrow(draws[k]);
            g_textKept.clear();
            for (size_t k : textBoxes)
                g_textKept.push_back({boxes[k].x0, boxes[k].y0, boxes[k].x1, boxes[k].y1});
            if (boxes.empty())
                return;
            // A layer of sprites over the screen (the story's clouds: a few hundred drifting sprites of one texture, each
            // a third of the screen): stretched with the picture, as a backdrop over the whole width is. Narrowed one by
            // one, each about the edge it was nearest, the sides showed other clouds than the middle and changed as
            // they drifted. (Eight sprites or more of one texture, a fifth of the width or more each, over most of it and
            // piled on one another, covering their span three times over or more: the duel's panels share textures too,
            // side by side, and are pieces.)
            std::vector<bool> layer(boxes.size(), false);
            {
                struct Span { size_t count = 0; float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, area = 0; };
                std::unordered_map<uint64_t, Span> spans;
                const auto sprite = [&](const Box &b)
                {
                    return !b.text && b.draw < draws.size() && draws[b.draw].material.textured && b.x1 - b.x0 > 0.2f * w;
                };
                for (const Box &b : boxes)
                    if (sprite(b))
                    {
                        Span &sp = spans[draws[b.draw].material.tex0];
                        ++sp.count, sp.area += (b.x1 - b.x0) * (b.y1 - b.y0);
                        sp.x0 = std::min(sp.x0, b.x0), sp.y0 = std::min(sp.y0, b.y0);
                        sp.x1 = std::max(sp.x1, b.x1), sp.y1 = std::max(sp.y1, b.y1);
                    }
                // (Then every sprite of that texture, the small ones too: narrowed, one past the screen's edge was cut at
                // the 4:3 edge.)
                for (size_t i = 0; i < boxes.size(); ++i)
                    if (const Box &b = boxes[i]; !b.text && b.draw < draws.size() && draws[b.draw].material.textured)
                        if (const auto it = spans.find(draws[b.draw].material.tex0); it != spans.end())
                        {
                            const Span &sp = it->second;
                            layer[i] = sp.count >= 8 && sp.x1 - sp.x0 > 0.8f * w &&
                                       sp.area >= 3.0f * (sp.x1 - sp.x0) * (sp.y1 - sp.y0);
                        }
            }
            // The pieces: boxes whose extents touch (sorted by their left edge).
            std::vector<size_t> order(boxes.size());
            for (size_t i = 0; i < order.size(); ++i)
                order[i] = i;
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return boxes[a].x0 < boxes[b].x0; });
            std::vector<size_t> parent(boxes.size());
            for (size_t i = 0; i < parent.size(); ++i)
                parent[i] = i;
            const auto find = [&](size_t i) { while (parent[i] != i) i = parent[i] = parent[parent[i]]; return i; };
            // (Text joins what is within a word's gap of it; panels only what touches them: the map's deck panel and
            // its system panel, 4 pixels apart, are two pieces.)
            // (A picture over much of the screen, the story's speaker, is a piece of its own: the panels it overlaps keep
            // to their edges.)
            constexpr float kGapX = 10.0f, kPanelGapX = 2.0f, kGapY = 2.0f;
            const auto large = [&](const Box &b) { return b.x1 - b.x0 > 0.35f * w && b.y1 - b.y0 > 0.35f * h; };
            for (size_t a = 0; a < order.size(); ++a)
                for (size_t b = a + 1; b < order.size() && boxes[order[b]].x0 <= boxes[order[a]].x1 + kGapX; ++b)
                {
                    const Box &p = boxes[order[a]], &q = boxes[order[b]];
                    if (layer[order[a]] || layer[order[b]])
                        continue;
                    if (!p.text && !q.text && q.x0 > p.x1 + kPanelGapX)
                        continue;
                    if (large(p) || large(q))
                        continue;
                    if (q.y0 <= p.y1 + kGapY && p.y0 <= q.y1 + kGapY)
                        parent[find(order[b])] = find(order[a]);
                }
            std::vector<float> g0(boxes.size(), 1e9f), g1(boxes.size(), -1e9f), h0(boxes.size(), 1e9f),
                h1(boxes.size(), -1e9f);
            const auto extents = [&]
            {
                std::fill(g0.begin(), g0.end(), 1e9f), std::fill(g1.begin(), g1.end(), -1e9f);
                std::fill(h0.begin(), h0.end(), 1e9f), std::fill(h1.begin(), h1.end(), -1e9f);
                for (size_t i = 0; i < boxes.size(); ++i)
                {
                    const size_t r = find(i);
                    g0[r] = std::min(g0[r], boxes[i].x0), g1[r] = std::max(g1[r], boxes[i].x1);
                    h0[r] = std::min(h0[r], boxes[i].y0), h1[r] = std::max(h1[r], boxes[i].y1);
                }
            };
            extents();
            // A piece wholly inside a large box is its content (the custom duel's menu, the text on its panel): it
            // joins it. (Not one reaching out of it: the story's name panel, joined to the portrait beside the speaker.)
            for (size_t l = 0; l < boxes.size(); ++l)
            {
                if (!large(boxes[l]) || layer[l])
                    continue;
                const Box &L = boxes[l];
                for (size_t i = 0; i < boxes.size(); ++i)
                    if (const size_t r = find(i); r == i && r != find(l) && g0[r] >= L.x0 - 1.0f && g1[r] <= L.x1 + 1.0f &&
                                                  h0[r] >= L.y0 - 1.0f && h1[r] <= L.y1 + 1.0f)
                        parent[r] = find(l);
            }
            extents();
            std::vector<float> anchor(boxes.size());
            for (size_t i = 0; i < boxes.size(); ++i)
            {
                const size_t r = find(i);
                const float at = ((g0[r] + g1[r]) * 0.5f - left) / w;
                anchor[i] = at < 0.4f ? left : at > 0.6f ? right : left + w * 0.5f;
                // A wide piece about the middle but far nearer one edge (the map's deck panel) keeps to that edge.
                const float marginLeft = g0[r] - left, marginRight = right - g1[r];
                // (Not a piece over the whole screen, a few pixels from each edge: the deck editor stays about the middle.)
                const bool wide = g1[r] - g0[r] > 0.6f * w && std::max(marginLeft, marginRight) > 0.1f * w;
                if (wide && anchor[i] == left + w * 0.5f && marginLeft < 0.5f * marginRight)
                    anchor[i] = left;
                else if (wide && anchor[i] == left + w * 0.5f && marginRight < 0.5f * marginLeft)
                    anchor[i] = right;
                if (std::getenv("DOTR_WIDE_TRACE"))
                    std::printf("[dotr:wide] box %zu %s %.1f,%.1f-%.1f,%.1f piece %zu %.1f-%.1f anchor %.0f\n", i,
                                boxes[i].text ? "text" : "draw", boxes[i].x0, boxes[i].y0, boxes[i].x1, boxes[i].y1, r,
                                g0[r], g1[r], anchor[i]);
                if (boxes[i].text || layer[i])
                    continue; // (drawn in the buffer: its copy moves; a layer: stretched)
                // (the map's hand keeps its place: the game tests it against the 3D there)
                if (float hx, hy; dotr::mouse::mapHand(hx, hy) && boxes[i].x1 - boxes[i].x0 < 56.0f &&
                                  std::fabs((boxes[i].x0 + boxes[i].x1) * 0.5f - left - hx - 16.0f) < 12.0f &&
                                  std::fabs((boxes[i].y0 + boxes[i].y1) * 0.5f - top - hy - 17.0f) < 12.0f)
                    anchor[i] = left + hx;
                const auto in = [&](float x) { return anchor[i] + (x - anchor[i]) * 0.75f; };
                dotr::mouse::widePiece(in(boxes[i].x0) - left, boxes[i].y0 - top, in(boxes[i].x1) - left, boxes[i].y1 - top,
                                       anchor[i] - left);
                PendingDraw &d = draws[boxes[i].draw];
                for (Vertex &v : d.vertices)
                    v.x = in(v.x);
                d.clip[0] = in(d.clip[0]);
                d.clip[2] = in(d.clip[2]);
            }
            // Each text copy: per piece, its text's rectangles (overlapping ones merged), each a quad of the buffer moved
            // with the piece.
            for (const Copy &c : copies)
            {
                PendingDraw &d = draws[c.draw];
                const Vertex like = d.vertices[0];
                struct Rect { float x0, y0, x1, y1; size_t piece; float anchor; };
                std::vector<Rect> rects;
                for (size_t k : textRuns[c.first])
                {
                    const Box &b = boxes[k];
                    rects.push_back({std::max(b.x0, left), std::max(b.y0, top), std::min(b.x1, right), std::min(b.y1, top + h),
                                     find(k), anchor[k]});
                }
                for (bool merged = true; merged;)
                {
                    merged = false;
                    for (size_t a = 0; a < rects.size() && !merged; ++a)
                        for (size_t b = a + 1; b < rects.size() && !merged; ++b)
                        {
                            Rect &p = rects[a];
                            const Rect &q = rects[b];
                            if (p.piece != q.piece || q.x0 >= p.x1 || p.x0 >= q.x1 || q.y0 >= p.y1 || p.y0 >= q.y1)
                                continue;
                            p.x0 = std::min(p.x0, q.x0), p.y0 = std::min(p.y0, q.y0);
                            p.x1 = std::max(p.x1, q.x1), p.y1 = std::max(p.y1, q.y1);
                            rects.erase(rects.begin() + static_cast<std::ptrdiff_t>(b));
                            merged = true;
                        }
                }
                std::vector<Vertex> out;
                out.reserve(rects.size() * 6);
                for (const Rect &r : rects)
                {
                    if (r.x1 <= r.x0 || r.y1 <= r.y0)
                        continue;
                    const float xs[6] = {r.x0, r.x1, r.x0, r.x1, r.x1, r.x0}, ys[6] = {r.y0, r.y0, r.y1, r.y0, r.y1, r.y1};
                    for (int k = 0; k < 6; ++k)
                    {
                        Vertex v = like;
                        v.u = (xs[k] - left) / w;
                        v.v = (ys[k] - top) / h;
                        v.x = r.anchor + (xs[k] - r.anchor) * 0.75f;
                        v.y = ys[k];
                        out.push_back(v);
                    }
                }
                d.vertices = std::move(out);
                d.clip[0] = left, d.clip[1] = top, d.clip[2] = right, d.clip[3] = top + h;
            }
        }
    } // namespace

    void publish()
    {
        imageCut(); // (a transfer that ended short: its rows kept by the frame's end)
        flush();
        // DOTR_GSMEM_AT=<frame>: the texture store at that frame to DOTR_GSMEM_FILE (default dotr_gsmem.bin).
        static const long long gsmemAt = [] { const char *e = std::getenv("DOTR_GSMEM_AT"); return e ? std::atoll(e) : -1LL; }();
        if (static_cast<long long>(g_frames) == gsmemAt)
        {
            const char *file = std::getenv("DOTR_GSMEM_FILE");
            dotr::tex::dumpMemory(file ? file : "dotr_gsmem.bin");
        }
        // DOTR_RAM_AT=<frame>[,<frame>...]: the EE's 32 MB at those frames to DOTR_RAM_FILE (default dotr_ram) + _<frame>.bin.
        static const std::vector<long long> ramAt = []
        {
            std::vector<long long> out;
            if (const char *e = std::getenv("DOTR_RAM_AT"))
                for (const char *p = e; *p;)
                {
                    char *end = nullptr;
                    out.push_back(std::strtoll(p, &end, 10));
                    p = *end == ',' ? end + 1 : end;
                    if (end == p && *p)
                        break;
                }
            return out;
        }();
        if (g_rt && std::find(ramAt.begin(), ramAt.end(), static_cast<long long>(g_frames)) != ramAt.end())
        {
            const char *base = std::getenv("DOTR_RAM_FILE");
            const std::string name = std::string(base ? base : "dotr_ram") + "_" + std::to_string(g_frames) + ".bin";
            if (FILE *f = std::fopen(name.c_str(), "wb"))
            {
                std::fwrite(g_rt->memory.ram(), 1, 32u << 20, f);
                std::fclose(f);
            }
        }
        auto &r = bozo::render::Renderer::instance();
        const bozo::render::Screen s = screen();
        if (!g_open)
            r.beginFrame(s);
        static const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        const bool wide = widescreenOn();
        if (wide)
            adaptWide(g_pending, s);
        dotr::mouse::widePieces(wide);
        showShape(wide);
        // DOTR_DRAW_AT=<frame>: that frame's draws (material, extent, first colour, texture) on stdout.
        static const long long drawAt = [] { const char *e = std::getenv("DOTR_DRAW_AT"); return e ? std::atoll(e) : -1LL; }();
        if (static_cast<long long>(g_frames) == drawAt)
            for (const PendingDraw &d : g_pending)
            {
                float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
                for (const Vertex &v : d.vertices)
                    x0 = std::min(x0, v.x), x1 = std::max(x1, v.x), y0 = std::min(y0, v.y), y1 = std::max(y1, v.y);
                uint64_t alpha = 0;
                if (d.texture)
                    for (uint32_t t : d.texture->rgba)
                        alpha += t >> 24;
                const Material &m = d.material;
                std::printf("[dotr:draw] p%d %s tex0 %016llx gs %d abcd %d%d%d%d fix %02x atest %d/%d/%02x ztest %d zw %d mask %x "
                            "near %d clamp %d%d fbp %x clip %.0f,%.0f-%.0f,%.0f: %zu vertices (%.1f,%.1f)-(%.1f,%.1f) z %.0f uv %.3f,%.3f rgba %08x; texture %ux%u mean alpha %llu\n",
                            d.path, m.textured ? "textured" : "flat", (unsigned long long)m.tex0, m.gsBlend ? 1 : 0, m.blendA, m.blendB,
                            m.blendC, m.blendD, m.blendFix, m.alphaTest ? 1 : 0, static_cast<int>(m.alphaFunc), m.alphaRef,
                            m.depthTest ? 1 : 0, m.depthWrite ? 1 : 0, m.colourMask, m.nearest ? 1 : 0, m.clampU ? 1 : 0, m.clampV ? 1 : 0,
                            static_cast<unsigned>(d.frame & 0x1ffu), d.clip[0], d.clip[1], d.clip[2], d.clip[3],
                            d.vertices.size(), x0, y0, x1, y1, d.vertices.empty() ? 0.0f : d.vertices[0].z,
                            d.vertices.empty() ? 0.0f : d.vertices[0].u, d.vertices.empty() ? 0.0f : d.vertices[0].v,
                            d.vertices.empty() ? 0u : d.vertices[0].rgba, d.texture ? d.texture->width : 0,
                            d.texture ? d.texture->height : 0,
                            (unsigned long long)(d.texture && !d.texture->rgba.empty() ? alpha / d.texture->rgba.size() : 0));
                static const bool verts = std::getenv("DOTR_DRAW_VERTS") != nullptr;
                if (verts && m.uvBounds[2] > m.uvBounds[0])
                    std::printf("[dotr:draw]   held to uv %.4f,%.4f-%.4f,%.4f\n", m.uvBounds[0], m.uvBounds[1], m.uvBounds[2],
                                m.uvBounds[3]);
                if (verts)
                    for (const Vertex &v : d.vertices)
                        std::printf("[dotr:draw]   (%.2f, %.2f, %.0f) uv %.4f %.4f q %.3f rgba %08x\n", v.x, v.y, v.z, v.u, v.v, v.q, v.rgba);
            }
        // DOTR_SKIP_DRAWS=a-b[,c-d]: the frame's draws a..b (1-based, as DOTR_DRAW_AT lists them) left out: what each
        // pass contributes.
        static const std::vector<std::pair<size_t, size_t>> skips = []
        {
            std::vector<std::pair<size_t, size_t>> out;
            if (const char *e = std::getenv("DOTR_SKIP_DRAWS"))
                for (const char *p = e; *p;)
                {
                    char *end = nullptr;
                    const size_t a = std::strtoull(p, &end, 10);
                    size_t b = a;
                    if (*end == '-')
                        b = std::strtoull(end + 1, &end, 10);
                    out.emplace_back(a, b);
                    p = *end == ',' ? end + 1 : end;
                    if (end == p && *p)
                        break;
                }
            return out;
        }();
        // The frame's alpha set to 0x80 before its draws (alpha only): what the destination alpha test (the characters'
        // outlines) sees where the game's draws leave the alpha alone (the room: colour only).
        {
            Material a;
            a.textured = false;
            a.directColour = true;
            a.depthTest = a.depthWrite = false;
            a.blend = Material::Blend::Opaque;
            a.colourMask = 8;
            const float xs[6] = {0, 1, 0, 1, 1, 0}, ys[6] = {0, 0, 1, 0, 1, 1};
            Vertex quad[6];
            for (int i = 0; i < 6; ++i)
            {
                quad[i].x = s.originX + xs[i] * s.width;
                quad[i].y = s.originY + ys[i] * s.height;
                quad[i].rgba = 0x80000000u;
            }
            r.clearClip();
            r.draw(a, kIdentity, quad, 6, nullptr);
        }
        // Higher frame rates (the Video tab's frame rate, not the game's): the frames shown between two of the game's
        // (it publishes about 30 a second) drawn with each triangle between where the two frames had it. The draws come
        // as the GS packets made them, with no object behind them, so a triangle is known again by its draw's look (the
        // texture, the blending, the buffer's format, the path, the vertex count), how many draws of that look came before it in
        // the frame and its place in the draw. A draw whose vertex count changed (the VU1's clipping, other text) is not
        // matched: it is shown where the newer frame has it.
        const bool track = r.interpolating();
        std::unordered_map<uint64_t, uint32_t> looks;
        std::vector<uint64_t> ids;
        const auto mix = [](uint64_t x)
        {
            x += 0x9e3779b97f4a7c15ull;
            x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
            x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
            return x ^ (x >> 31);
        };
        size_t drawIndex = 0;
        for (PendingDraw &d : g_pending)
        {
            ++drawIndex;
            if (d.vertices.empty())
                continue;
            if (std::any_of(skips.begin(), skips.end(), [&](const auto &s) { return drawIndex >= s.first && drawIndex <= s.second; }))
                continue;
            r.setClip(d.clip[0], d.clip[1], d.clip[2], d.clip[3]);
            const uint32_t count = static_cast<uint32_t>(d.vertices.size());
            if (!track || d.material.lines || count % 3u != 0u)
            {
                r.draw(d.material, kIdentity, d.vertices.data(), count, d.texture);
                continue;
            }
            const Material &m = d.material;
            uint64_t look = mix(m.tex0);
            look = mix(look ^ (d.frame & ~0x1ffull)); // not FBP: the frame's two buffers take turns
            look = mix(look ^ (uint64_t(m.blendA) | uint64_t(m.blendB) << 4 | uint64_t(m.blendC) << 8 |
                               uint64_t(m.blendD) << 12 | uint64_t(m.blendFix) << 16 | uint64_t(m.textured ? 1 : 0) << 24 |
                               uint64_t(m.depthTest ? 1 : 0) << 25 | uint64_t(m.gsBlend ? 1 : 0) << 26 |
                               uint64_t(d.path) << 28 | uint64_t(count) << 32));
            look = mix(look ^ m.target);
            const uint64_t draw = mix(look ^ uint64_t(looks[look]++) << 40);
            ids.resize(count / 3u);
            for (uint32_t t = 0; t < count / 3u; ++t)
                ids[t] = mix(draw + t) | 1u;
            r.drawTracked(d.material, d.vertices.data(), count, d.texture, ids.data());
        }
        r.clearClip();
        r.endFrame();
        uint64_t vu1Calls = 0, vu1Kicks = 0, vu1Unknown = 0;
        dotr::vu1::frameStats(vu1Calls, vu1Kicks, vu1Unknown);
        if (trace() && (trace() >= 2 || g_frames % 60 == 0))
            std::printf("[dotr:gs] frame %llu: %llu sends, %zu draws, %llu triangles, %llu missing textures, %llu uploads, "
                        "%llu VU1 programs run (%llu not translated), %llu kicks\n",
                        (unsigned long long)g_frames, (unsigned long long)g_gs.sends, g_pending.size(),
                        (unsigned long long)g_gs.triangles, (unsigned long long)g_gs.missingTextures,
                        (unsigned long long)g_gs.uploads, (unsigned long long)vu1Calls, (unsigned long long)vu1Unknown,
                        (unsigned long long)vu1Kicks);
        g_pending.clear();
        g_gs.sends = g_gs.triangles = g_gs.batches = g_gs.missingTextures = g_gs.uploads = 0;
        ++g_frames;
        r.beginFrame(s);
        g_open = true;
    }

    void install(Runtime &rt, bozo::port::Registry &registry)
    {
        g_rt = &rt;
        bozo::port::setStorePatch(vif1Store);
        dotr::vu1::setGifSink([](int path, const uint64_t q[2]) { gifQword(path == 1 ? g_path1 : g_path2, q); });
        auto &r = bozo::render::Renderer::instance();
        r.setEnabled(true);
        r.setPresentsAlone(true); // the window shows the port's frame
        r.setClearColour(0);
        r.beginFrame(screen());
        g_open = true;
        registry.registerFunction(kSceDmaSend, dmaSend);
        registry.registerFunction(kSceGsSyncV, syncV);
        registry.registerFunction(0x185100, putDrawEnv); // sceGsPutDrawEnv (kSceGsPutDrawEnv)
        dotr::tex::install(registry);
    }
} // namespace dotr::gs
