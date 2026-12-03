// The code overlays compiled by tools/dotr_overlays.py (build/bozo/dotr_overlays/dotr_overlays.cpp): one record per
// CodeWarrior module of DATA/*MODULE.MRG, registered with FunctionTable::addModule by its 64-byte header.
#pragma once
#include "bozo/runtime.h"
#include <cstddef>
#include <cstdint>

struct DotrOverlay
{
    const char *file; // its name in the archive, e.g. "b357.bin"
    uint32_t load, end;
    uint8_t identity[64];
    const BozoFunctionEntry *functions;
    const size_t *count;
    const BozoResumeEntry *resume;
    const size_t *resumeCount;
};
extern const DotrOverlay dotr_overlays[];
extern const size_t dotr_overlay_count;
