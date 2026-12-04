// Yu-Gi-Oh! The Duelists of the Roses' native port boundary.
#pragma once
#include "bozo/libs/libraries.h"
#include "bozo/port.h"
#include "bozo/state.h"

#include <string>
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
    void cheatsFrame(uint64_t frame, uint8_t *ram); // runtime/dotr_cheats.cpp: DOTR_POKE, DOTR_DUMP_AT
    // runtime/dotr_bot.cpp: DOTR_BOT=1, the campaign bot as player 1's pad (inner: the input it replaces), else inner
    bozo::libs::PadInput *installBot(bozo::libs::PadInput *inner, uint8_t *ram);
    void audioFrame();
    void audioState(bozo::state::Archive &a); // save states (runtime/dotr_audio.cpp)
    std::string audioUnsaveable();
    void installState(bozo::state::Sections &sections); // runtime/dotr_state.cpp: the port's save-state section                                    // a game frame ended (the driver's vblank handler)
} // namespace dotr
