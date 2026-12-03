// Konami's IOP sound driver (IOP/KCEJEAST.IRX, "Remote SD Driver 1.5.0327 (C)KCE Japan EAST") as the EE sees it: SIF RPC
// server 0x05730601. The game binds it at 0x10c8b0 (retrying until the client's server field is set) and calls it
// through 0x10c720 (command, up to seven words sent from the client block + 0x80, 16 bytes received at + 0x180).
//
// For now the server is native and silent: every command is accepted and answered with zeros, so the game runs on with
// no sound. The driver links Sony's libspu2 and programs the SPU2 itself (docs/RECOMP_NOTES.md), which the engine's
// native IRX path cannot run as it is: its real answer (the driver compiled with its libspu2 layer bound to the native
// libsd and mixer) comes later. DOTR_TRACE_SOUND=1 prints each command.
//
// SDRDRV.IRX (Sony's libsdr server, 0x80000701: libsd over RPC, the EE's sceSdRemoteInit / sceSdRemote) is the same
// for now: silent, every call answered 0 (sceSdInit and the setters succeed, the getters read 0). The movie player
// binds it before the opening movie. Its real answer is the module compiled through tools/native_irx onto the native
// libsd, as Call_Of_Duty_World_At_War_Recomp does.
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
        libraries.sif.servers[0x05730601u] = [](bozo::libs::Libraries &, bozo::libs::Guest &g,
                                               const bozo::libs::NativeRpcRequest &r)
        {
            static std::map<uint32_t, uint64_t> seen;
            if (trace || seen[r.command]++ == 0)
            {
                std::printf("[dotr:sound] command %#x send %#x+%u receive %#x+%u:", r.command, r.send, r.sendBytes,
                            r.receive, r.receiveBytes);
                for (uint32_t k = 0; k < 7 && r.send && k * 4 + 4 <= r.sendBytes; ++k)
                    std::printf(" %08x", g.read32(r.send + k * 4));
                std::printf("\n");
            }
            if (r.receive && r.receiveBytes)
                g.fill(r.receive, 0, r.receiveBytes);
        };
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
