// Yu-Gi-Oh! The Duelists of the Roses' native port boundary.
#pragma once
#include "bozo/libs/libraries.h"
#include "bozo/port.h"
#include "bozo/state.h"
#include <cstdint>

namespace dotr
{
    // The port's overrides and native instruction sites (runtime/dotr_port.cpp).
    void install(Runtime &rt, bozo::port::Registry &registry, bozo::libs::Libraries &libraries);
    // The code overlays (DATA/*MODULE.MRG) as modules of the function table.
    void installOverlays(Runtime &rt);
    // The movie player's pictures (runtime/dotr_movie.cpp): libmpeg's pictures shown at the player's sceGsSwapDBuff.
    void installMovie(bozo::port::Registry &registry);
    void installAudio(bozo::libs::Libraries &libraries); // runtime/dotr_audio.cpp: the compiled sound driver
    void audioFrame();                                    // a game frame ended (the driver's vblank handler)
} // namespace dotr
