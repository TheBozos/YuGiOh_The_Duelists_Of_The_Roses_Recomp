// SDRDRV.IRX (Sony's libsdr server, 0x80000701: libsd over RPC, the EE's sceSdRemoteInit / sceSdRemote), for the movie
// player: native and silent for now, every call answered 0 (sceSdInit and the setters succeed, the getters read 0). The
// player binds it before the opening movie. Its real answer is the module compiled through tools/native_irx onto the
// native libsd, as Call_Of_Duty_World_At_War_Recomp does. DOTR_TRACE_SOUND=1 prints each command.
//
// Konami's driver KCEJEAST.IRX (server 0x05730601: the game binds it at 0x10c8b0 and calls it through 0x10c720) is the
// module itself, compiled: runtime/dotr_audio.cpp.
#include "dotr_port.h"
#include "bozo/libs/guest.h"
#include "bozo/libs/libraries.h"

#include <cstdio>
#include <cstdlib>
#include <map>

namespace dotr
{
    void installSound(bozo::libs::Libraries &libraries)
    {
        static const bool trace = [] { const char *e = std::getenv("DOTR_TRACE_SOUND"); return e && *e == '1'; }();
        libraries.sif.servers[0x80000701u] = [](bozo::libs::Libraries &, bozo::libs::Guest &g,
                                               const bozo::libs::NativeRpcRequest &r)
        {
            static std::map<uint32_t, uint64_t> seen;
            if (trace || seen[r.command]++ == 0)
                std::printf("[dotr:sdr] command %#x send %u receive %u\n", r.command, r.sendBytes, r.receiveBytes);
            if (r.receive && r.receiveBytes)
                g.fill(r.receive, 0, r.receiveBytes);
        };
    }
} // namespace dotr
