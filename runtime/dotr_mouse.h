// The PC's mouse in the game (runtime/dotr_mouse.cpp): point and click on its screens, whose own cursors follow; the
// left button confirms, the right one cancels, the wheel goes up and down.
#pragma once
#include "bozo/libs/pad.h"
#include "bozo/port.h"

#include <cstdint>

namespace dotr::mouse
{
    enum Button { Left, Right, Middle };

    // Any thread: the pointer over the picture (0..1 across and down; `inside` false: it left the window), a button,
    // the wheel (up positive).
    void moved(float x, float y, bool inside);
    void button(Button which, bool down);
    void wheel(int notches);
    // Any thread: the screen shows a pointer of its own under the mouse's (the map's hand).
    bool ownPointer();

    // The game's thread, each frame: the game's frame number, its RAM.
    void frameEnd(uint64_t frame, uint8_t *ram);
    // The mouse's presses, over another input's.
    bozo::libs::PadInput *install(bozo::libs::PadInput *inner);

    // From the overrides of the game's pad test (dotr_names.cpp) and of a text slot's writing.
    void padTested(const R5900Context *ctx);
    void install(bozo::port::Registry &registry);

    // Widescreen (dotr_gs.cpp): the wide frame's 2D pieces are narrowed about an edge or the middle; what the pointer is over
    // is found where the game put it. A frame's pieces, as drawn (0..640 across), then done.
    void widePiece(float x0, float y0, float x1, float y1, float anchor);
    void widePieces(bool wide);
    // The map's hand, where the pointer is: narrowed about its fingertip, this. False: no hand, or it is on the icons.
    bool mapHand(float &x, float &y);
} // namespace dotr::mouse
