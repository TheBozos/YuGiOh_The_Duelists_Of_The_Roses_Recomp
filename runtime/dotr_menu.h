// The port's rows in the game's own OPTION window (runtime/dotr_menu.cpp): the map's SYSTEM panel, OPTION, gets
// Widescreen (On / Off), Frame Rate (Normal / Smooth) and Quit Game (No / Yes) under Monster Battle and Sound, drawn
// by the game's window code in its font and driven by the pad like its own rows. ✕ applies them with the game's, ○
// leaves them as they were.
#pragma once
#include "bozo/port.h"

#include <functional>

namespace dotr::menu
{
    // What the rows reach outside the game (the window build sets it before the game thread starts; without it, as
    // headless, the rows are drawn and chosen but change nothing). Called on the game thread.
    struct Access
    {
        std::function<bool()> widescreen;            // what is applied
        std::function<bool()> smooth;                // the frame rate: the monitor's, smoothed (else the game's 60)
        std::function<void(bool wide, bool smooth)> set; // applied at the window's next frame, kept in video.ini
    };
    void setAccess(Access access);

    void install(bozo::port::Registry &registry);
    // Quit Game's Yes, taken at the frame boundary (the host then stops).
    bool takeQuitRequest();
} // namespace dotr::menu
