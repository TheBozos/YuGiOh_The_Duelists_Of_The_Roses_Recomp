// The PC's keyboard on the game's NAME ENTRY screen (runtime/dotr_names.cpp): letters typed go into the name, Backspace
// takes the last one back, Enter ends the entry. Everywhere else the keyboard is the pad, as bound.
#pragma once
#include "bozo/port.h"

#include <cstdint>

namespace dotr::names
{
    void install(bozo::port::Registry &registry);

    // Any thread: the NAME ENTRY screen takes letters now.
    bool active();
    // What a key means there: a character, or one of these.
    constexpr uint32_t kBackspace = 8, kEnter = 13;
    // Any thread: a key that types went down (`text`: its character) or up. `key`: any number naming it, below 512. While one is held
    // the screen does not see the pad: on the keyboard many letters are bound to its buttons.
    void keyDown(uint32_t key, uint32_t text, bool repeat);
    void keyUp(uint32_t key);
} // namespace dotr::names
