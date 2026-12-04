// The port's save-state section "dotr": what BozoEngine's own sections do not hold. The sound modules' IOP host and the
// libspu2 bindings (runtime/dotr_audio.cpp: without them a loaded state's first RPC to the IOP faulted), the GS local
// memory the port models and its CLUTs (runtime/dotr_tex.cpp), VU1's memories and VIF1 (runtime/dotr_vu1.cpp: the game
// uploads its microprograms once, at boot), and the GS registers (runtime/dotr_gs.cpp).
#include "dotr_gs.h"
#include "dotr_port.h"
#include "dotr_vu1.h"

namespace dotr
{
    void installState(bozo::state::Sections &sections)
    {
        sections.add({"dotr",
                      [](bozo::state::Archive &a) {
                          audioState(a);
                          tex::state(a);
                          vu1::state(a);
                          gs::state(a);
                      },
                      [] { return audioUnsaveable(); }});
    }
} // namespace dotr
