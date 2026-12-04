// The game's IOP sound modules on BozoEngine. Konami's driver KCEJEAST.IRX ("Remote SD Driver 1.5.0327": SMF sequencer,
// VAB/VAG banks, sound effects, the AutoDMA music stream, its RPC server 0x05730601) is the game's own code, compiled
// offline to native C++ (tools/dotr_bozo_audio.py) and run by BozoEngine's native IRX host, with LIBSD.IRX's exports
// answered by native libsd (BozoEngine's mixer). Nothing of the IOP or SPU2 is modelled.
//
// KCEJEAST does not call libsd: it links Sony's libspu2, which writes the SPU2's registers and DMA channels itself. Its
// public entries (the 31 below, every one Konami's code calls) are bound to native code that does the same through
// libsd: voice registers (sceSdSetParam), key on/off and mix masks (sceSdSetSwitch), addresses (sceSdSetAddr), SPU RAM
// writes (sceSdVoiceTrans) and the AutoDMA ring (sceSdBlockTrans), with the register values libspu2 computes (read from
// its code: SpuSetVoiceAttr's volume modes and ADSR packing, SpuGetKeyStatus's four states, the AutoDMA status word).
// libspu2's internals (its register pointer, DMA and interrupt handlers) are then never reached.
//
// DOTR_TRACE_SPU=1 prints each bound call once per entry (=2: every call).
#include "dotr_audio_modules.h"
#include "dotr_port.h"
#include "bozo/libs/libraries.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace dotr
{
    namespace
    {
        using bozo::native::irx::Env;
        std::unique_ptr<bozo::native::irx::CompiledLibraries> sound;

        // libsd entries (Sony's SD_* values, as BozoEngine's libsd reads them): core in bit 0, voice in bits 1-5.
        constexpr uint32_t kVolL = 0x0000, kVolR = 0x0100, kPitch = 0x0200, kAdsr1 = 0x0300, kAdsr2 = 0x0400,
                           kEnvX = 0x0500;
        constexpr uint32_t kMix = 0x0800, kMVolL = 0x0980, kMVolR = 0x0A80, kEVolL = 0x0B80, kEVolR = 0x0C80,
                           kBVolL = 0x0F80, kBVolR = 0x1080;
        constexpr uint32_t kKon = 0x1500, kKoff = 0x1600, kVMixL = 0x1800, kVMixEL = 0x1900, kVMixR = 0x1A00,
                           kVMixER = 0x1B00;
        constexpr uint32_t kEea = 0x1D00, kSsa = 0x2040, kLsax = 0x2140;
        constexpr uint32_t kEffectEnable = 0x2;
        // libsd ordinals.
        enum : uint32_t
        {
            kSdInit = 4, kSdSetParam = 5, kSdGetParam = 6, kSdSetSwitch = 7, kSdGetSwitch = 8, kSdSetAddr = 9,
            kSdSetCoreAttr = 11, kSdNote2Pitch = 13, kSdVoiceTrans = 17, kSdBlockTrans = 18, kSdBlockTransStatus = 20,
            kSdSetEffectAttr = 23, // (the disc's LIBSD has no sceSdSetEffectMode / ModeParams: exports end at 30)
        };
        // The SPU RAM writes go through DMA channel 1 (core 1's); the AutoDMA stream is core 0's (channel 0), as
        // libspu2's _spu_FwAutoDMA programs it (ADMA 0x1b0, DMA channel 4).
        constexpr uint32_t kWriteChannel = 1, kStreamChannel = 0;

        // libspu2's state the bound entries keep (its own variables are left alone: nothing reads them any more).
        struct Spu
        {
            uint32_t core = 0;
            uint32_t keyed[2] = {};           // voices keyed on and not off (SpuGetKeyStatus)
            uint16_t sampleNote[2][24] = {};   // SPU_VOICE_SAMPLE_NOTE, for SPU_VOICE_NOTE
            uint32_t reverbOn[2] = {};
            uint32_t reverbEnd[2] = {};        // EEA's 128 KB unit
            uint32_t reverbVoices[2] = {};
            uint32_t reverbMode[2] = {};
            uint32_t reverbDelay[2] = {}, reverbFeedback[2] = {};
            uint32_t reserved = 0;
            uint32_t transferAddress = 0;      // SpuSetTransferStartAddr, in bytes
            uint32_t transferMode = 0;
            uint32_t scratch = 0;              // a library buffer for sceSdEffectAttr
            bool streaming = false;
        } spu;

        int traceLevel()
        {
            static const int level = [] { const char *e = std::getenv("DOTR_TRACE_SPU"); return e ? std::atoi(e) : 0; }();
            return level;
        }

        void trace(const char *name, const Env &e)
        {
            static std::map<std::string, uint64_t> seen;
            if (traceLevel() >= 2 || (traceLevel() == 1 && seen[name]++ == 0))
                std::printf("[dotr:spu] %s(%#x, %#x, %#x, %#x) core %u\n", name, e.cpu.gpr[4], e.cpu.gpr[5], e.cpu.gpr[6],
                            e.cpu.gpr[7], spu.core);
        }

        // A libsd call from a binding at `self`: LIBSD.IRX's export address, which the host answers with native libsd
        // (an export of a native-libsd image is a call into it), the binding's own address as the return point. The
        // caller's registers and stack are as they were after it.
        uint32_t sd(Env &e, uint32_t self, uint32_t ordinal, uint32_t a0 = 0, uint32_t a1 = 0, uint32_t a2 = 0,
                    uint32_t a3 = 0, uint32_t a4 = 0)
        {
            auto &c = e.cpu.gpr;
            const uint32_t saved[6] = {c[4], c[5], c[6], c[7], c[29], c[31]};
            c[29] = saved[4] - 0x20u;
            e.w32(c[29] + 0x10u, a4);
            c[4] = a0;
            c[5] = a1;
            c[6] = a2;
            c[7] = a3;
            c[31] = self;
            if (!kDotrLibsd[ordinal])
                throw std::runtime_error("LIBSD.IRX has no export " + std::to_string(ordinal));
            e.call(kDotrLibsd[ordinal], self);
            const uint32_t result = c[2];
            c[4] = saved[0];
            c[5] = saved[1];
            c[6] = saved[2];
            c[7] = saved[3];
            c[29] = saved[4];
            c[31] = saved[5];
            return result;
        }

        uint32_t voiceEntry(uint32_t voice, uint32_t param) { return spu.core | (voice << 1) | param; }

        // A volume register from a volume and its mode (SPU_VOICE_DIRECT 0, the sweeps 1..7: 0x8000 + 0x1000 each, the
        // value then a 0..0x7f rate), as SpuSetVoiceAttr and SpuSetCommonAttr make it.
        uint16_t volumeRegister(uint16_t volume, uint32_t mode)
        {
            if (mode >= 1 && mode <= 7)
            {
                const int16_t v = static_cast<int16_t>(volume);
                return static_cast<uint16_t>(0x8000u + (mode - 1) * 0x1000u) | static_cast<uint16_t>(v < 0 ? 0 : v > 0x7f ? 0x7f : v);
            }
            return volume & 0x7fffu;
        }

        void bind(uint32_t address, const char *name, uint32_t (*body)(Env &, uint32_t self))
        {
            sound->bindNative(address, [address, name, body](Env &e) {
                trace(name, e);
                e.cpu.gpr[2] = body(e, address);
                e.cpu.pc = e.cpu.gpr[31];
            });
        }

        // SpuSetVoiceAttr(SpuVoiceAttr *): for each voice in attr->voice (bits 0-23) of the current core, the fields
        // attr->mask selects (0: every one). The struct: +0 voice, +4 mask, +8/+10 volume L/R, +12/+14 volume modes,
        // +20 pitch, +22 note, +24 sample note, +28 start address, +32 loop address, +36/+40/+44 attack/sustain/release
        // modes, +48 ar, +50 dr, +52 sr, +54 rr, +56 sl, +58 adsr1, +60 adsr2.
        uint32_t setVoiceAttr(Env &e, uint32_t self)
        {
            const uint32_t a = e.cpu.gpr[4], voices = e.r32(a) & 0xffffffu, mask = e.r32(a + 4);
            const auto has = [mask](uint32_t bit) { return mask == 0 || (mask & bit) != 0; };
            for (uint32_t v = 0; v < 24; ++v)
            {
                if (!((voices >> v) & 1u))
                    continue;
                if (has(0x10)) // PITCH
                    sd(e, self, kSdSetParam, voiceEntry(v, kPitch), e.r16(a + 20));
                if (has(0x40)) // SAMPLE_NOTE
                    spu.sampleNote[spu.core][v] = e.r16(a + 24);
                if (has(0x20)) // NOTE: the pitch from the sample's note and the note played
                {
                    const uint16_t sn = spu.sampleNote[spu.core][v], n = e.r16(a + 22);
                    const uint32_t pitch = sd(e, self, kSdNote2Pitch, sn >> 8, sn & 0xff, n >> 8, n & 0xff);
                    sd(e, self, kSdSetParam, voiceEntry(v, kPitch), pitch & 0xffffu);
                }
                if (has(0x1)) // VOLL (with VOLMODEL)
                    sd(e, self, kSdSetParam, voiceEntry(v, kVolL), volumeRegister(e.r16(a + 8), has(0x4) ? e.r16(a + 12) : 0));
                if (has(0x2)) // VOLR (with VOLMODER)
                    sd(e, self, kSdSetParam, voiceEntry(v, kVolR), volumeRegister(e.r16(a + 10), has(0x8) ? e.r16(a + 14) : 0));
                if (has(0x80)) // WDSA
                    sd(e, self, kSdSetAddr, voiceEntry(v, kSsa), e.r32(a + 28) & ~15u);
                if (has(0x10000)) // LSAX
                    sd(e, self, kSdSetAddr, voiceEntry(v, kLsax), e.r32(a + 32) & ~15u);
                uint32_t adsr1 = sd(e, self, kSdGetParam, voiceEntry(v, kAdsr1)) & 0xffffu;
                uint32_t adsr2 = sd(e, self, kSdGetParam, voiceEntry(v, kAdsr2)) & 0xffffu;
                const uint32_t adsr1In = adsr1, adsr2In = adsr2;
                if (has(0x20000))
                    adsr1 = e.r16(a + 58);
                if (has(0x40000))
                    adsr2 = e.r16(a + 60);
                if (has(0x800)) // AR, exponential when ADSR_AMODE is SPU_VOICE_EXPIncN (5)
                {
                    const uint32_t ar = std::min<uint32_t>(e.r16(a + 48), 0x7f);
                    const uint32_t exp = has(0x100) && e.r32(a + 36) == 5 ? 0x80u : 0u;
                    adsr1 = (adsr1 & 0xffu) | ((ar | exp) << 8);
                }
                if (has(0x1000)) // DR
                    adsr1 = (adsr1 & 0xff0fu) | (std::min<uint32_t>(e.r16(a + 50), 0xf) << 4);
                if (has(0x2000)) // SR with ADSR_SMODE: 1 linear up, 5 exponential up, 7 exponential down, else linear down
                {
                    const uint32_t sr = std::min<uint32_t>(e.r16(a + 52), 0x7f);
                    uint32_t mode = 0x100;
                    if (has(0x200))
                        switch (e.r32(a + 40))
                        {
                        case 1: mode = 0; break;
                        case 5: mode = 0x200; break;
                        case 7: mode = 0x300; break;
                        default: break;
                        }
                    adsr2 = (adsr2 & 0x3fu) | ((sr | mode) << 6);
                }
                if (has(0x4000)) // RR, exponential with ADSR_RMODE 7
                {
                    const uint32_t rr = std::min<uint32_t>(e.r16(a + 54), 0x1f);
                    const uint32_t exp = has(0x400) && e.r32(a + 44) == 7 ? 0x20u : 0u;
                    adsr2 = (adsr2 & 0xffc0u) | rr | exp;
                }
                if (has(0x8000)) // SL
                    adsr1 = (adsr1 & 0xfff0u) | std::min<uint32_t>(e.r16(a + 56), 0xf);
                if (adsr1 != adsr1In || has(0x20000))
                    sd(e, self, kSdSetParam, voiceEntry(v, kAdsr1), adsr1);
                if (adsr2 != adsr2In || has(0x40000))
                    sd(e, self, kSdSetParam, voiceEntry(v, kAdsr2), adsr2);
            }
            return 0;
        }

        // SpuSetKey(on, voices): key on (1) or off (0) the voices (bits 0-23) of the current core.
        uint32_t setKey(Env &e, uint32_t self)
        {
            const uint32_t on = e.cpu.gpr[4], voices = e.cpu.gpr[5] & 0xffffffu;
            if (on == 1)
            {
                sd(e, self, kSdSetSwitch, spu.core | kKon, voices);
                spu.keyed[spu.core] |= voices;
            }
            else if (on == 0)
            {
                sd(e, self, kSdSetSwitch, spu.core | kKoff, voices);
                spu.keyed[spu.core] &= ~voices;
            }
            return 0;
        }

        // A voice's state as SpuGetKeyStatus gives it: keyed on 1 (SPU_ON) or 3 (its envelope at 0: SPU_ON_ENV_OFF),
        // keyed off 2 (still sounding: SPU_OFF_ENV_ON) or 0.
        uint32_t keyStatus(Env &e, uint32_t self, uint32_t voice)
        {
            const bool keyed = (spu.keyed[spu.core] >> voice) & 1u;
            const bool sounding = (sd(e, self, kSdGetParam, voiceEntry(voice, kEnvX)) & 0xffffu) != 0;
            return keyed ? (sounding ? 1u : 3u) : (sounding ? 2u : 0u);
        }

        // SpuSetCommonAttr(SpuCommonAttr *): the current core's master volume (+0 mask, +4/+6 volume L/R, +8/+10 modes;
        // mask bits 1, 2 the volumes, 4, 8 their modes, 0: all). The CD / external input settings are not used here.
        uint32_t setCommonAttr(Env &e, uint32_t self)
        {
            const uint32_t a = e.cpu.gpr[4], mask = e.r32(a);
            const auto has = [mask](uint32_t bit) { return mask == 0 || (mask & bit) != 0; };
            if (has(1))
                sd(e, self, kSdSetParam, spu.core | kMVolL, volumeRegister(e.r16(a + 4), has(4) ? e.r16(a + 8) : 0));
            if (has(2))
                sd(e, self, kSdSetParam, spu.core | kMVolR, volumeRegister(e.r16(a + 6), has(8) ? e.r16(a + 10) : 0));
            return 0;
        }

        // The current core's reverb (sceSdSetEffectAttr: {core, mode, depth L/R, delay, feedback}; libspu2's modes and
        // its clear-the-work-area flag 0x100 are libsd's). A new type starts with depth, delay and feedback 0, as
        // SpuSetReverbModeType leaves them.
        uint32_t effectAttr(Env &e, uint32_t self, uint32_t mode, uint16_t depthL, uint16_t depthR, uint32_t delay,
                            uint32_t feedback)
        {
            spu.reverbMode[spu.core] = mode & 0xff;
            spu.reverbDelay[spu.core] = delay;
            spu.reverbFeedback[spu.core] = feedback;
            e.w32(spu.scratch, spu.core);
            e.w32(spu.scratch + 4, mode);
            e.w16(spu.scratch + 8, depthL);
            e.w16(spu.scratch + 10, depthR);
            e.w32(spu.scratch + 12, delay);
            e.w32(spu.scratch + 16, feedback);
            return sd(e, self, kSdSetEffectAttr, spu.core, spu.scratch);
        }

        uint32_t effectMode(Env &e, uint32_t self, uint32_t mode) { return effectAttr(e, self, mode, 0, 0, 0, 0); }

        std::string moduleName(const std::string &path)
        {
            auto name = path.substr(path.find_last_of("/\\:") + 1);
            if (const auto version = name.find(';'); version != std::string::npos)
                name.resize(version);
            for (char &c : name)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return name;
        }

        void bindSpu()
        {
            using namespace dotr_spu;
            bind(kSpuInit, "SpuInit", [](Env &e, uint32_t self) -> uint32_t {
                sd(e, self, kSdInit, 0);
                const uint32_t scratch = spu.scratch;
                spu = Spu{};
                spu.scratch = scratch;
                for (uint32_t core = 0; core < 2; ++core)
                {
                    // As _spu_init leaves the SPU2: voices keyed off, master and effect volumes 0, no reverb voices.
                    sd(e, self, kSdSetSwitch, core | kKoff, 0xffffff);
                    sd(e, self, kSdSetSwitch, core | kVMixEL, 0);
                    sd(e, self, kSdSetSwitch, core | kVMixER, 0);
                    sd(e, self, kSdSetParam, core | kMVolL, 0);
                    sd(e, self, kSdSetParam, core | kMVolR, 0);
                    sd(e, self, kSdSetParam, core | kEVolL, 0);
                    sd(e, self, kSdSetParam, core | kEVolR, 0);
                }
                return 0;
            });
            bind(kSpuSetCore, "SpuSetCore", [](Env &e, uint32_t) -> uint32_t {
                const uint32_t old = spu.core;
                spu.core = e.cpu.gpr[4] & 1u;
                return old;
            });
            // (SpuGetCore has no caller: not a compiled entry, nothing to bind.)
            bind(kSpuSetReverbEndAddr, "SpuSetReverbEndAddr", [](Env &e, uint32_t self) -> uint32_t {
                spu.reverbEnd[spu.core] = (e.cpu.gpr[4] >> 17) & 0xfu;
                sd(e, self, kSdSetAddr, spu.core | kEea, (spu.reverbEnd[spu.core] << 17) | 0x1ffffu);
                return 0;
            });
            bind(kSpuGetReverbEndAddr, "SpuGetReverbEndAddr", [](Env &, uint32_t) -> uint32_t {
                return (spu.reverbEnd[spu.core] << 17) | 0x1ffffu;
            });
            bind(kSpuSetReverb, "SpuSetReverb", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t on = e.cpu.gpr[4];
                if (on <= 1)
                {
                    spu.reverbOn[spu.core] = on;
                    sd(e, self, kSdSetCoreAttr, spu.core | kEffectEnable, on);
                }
                return spu.reverbOn[spu.core];
            });
            bind(kSpuGetReverb, "SpuGetReverb", [](Env &, uint32_t) -> uint32_t { return spu.reverbOn[spu.core]; });
            // SpuSetReverbModeParam(SpuReverbAttr *): +0 mask (1 mode, 2/4 depth L/R, 8 delay, 0x10 feedback; 0 all),
            // +4 mode, +8/+10 depth L/R, +12 delay, +16 feedback.
            bind(kSpuSetReverbModeParam, "SpuSetReverbModeParam", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t a = e.cpu.gpr[4], mask = e.r32(a);
                const auto has = [mask](uint32_t bit) { return mask == 0 || (mask & bit) != 0; };
                if (has(1))
                    effectMode(e, self, e.r32(a + 4));
                if (has(2))
                    sd(e, self, kSdSetParam, spu.core | kEVolL, e.r16(a + 8));
                if (has(4))
                    sd(e, self, kSdSetParam, spu.core | kEVolR, e.r16(a + 10));
                if (has(8) || has(0x10))
                    effectAttr(e, self, spu.reverbMode[spu.core],
                               static_cast<uint16_t>(sd(e, self, kSdGetParam, spu.core | kEVolL)),
                               static_cast<uint16_t>(sd(e, self, kSdGetParam, spu.core | kEVolR)),
                               has(8) ? e.r32(a + 12) : spu.reverbDelay[spu.core],
                               has(0x10) ? e.r32(a + 16) : spu.reverbFeedback[spu.core]);
                return 0;
            });
            bind(kSpuReserveReverbWorkArea, "SpuReserveReverbWorkArea", [](Env &e, uint32_t) -> uint32_t {
                spu.reserved = e.cpu.gpr[4] != 0;
                return spu.reserved;
            });
            bind(kSpuIsReverbWorkAreaReserved, "SpuIsReverbWorkAreaReserved", [](Env &, uint32_t) -> uint32_t {
                return spu.reserved;
            });
            // SpuSetReverbVoice(on, voices): the voices' reverb send (VMIXEL / VMIXER) on (1), off (0) or exactly those
            // (8, SPU_BIT); the voices that send.
            bind(kSpuSetReverbVoice, "SpuSetReverbVoice", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t on = e.cpu.gpr[4], voices = e.cpu.gpr[5] & 0xffffffu;
                uint32_t &mask = spu.reverbVoices[spu.core];
                mask = on == 1 ? mask | voices : on == 0 ? mask & ~voices : on == 8 ? voices : mask;
                sd(e, self, kSdSetSwitch, spu.core | kVMixEL, mask);
                sd(e, self, kSdSetSwitch, spu.core | kVMixER, mask);
                return mask;
            });
            bind(kSpuGetReverbVoice, "SpuGetReverbVoice", [](Env &, uint32_t) -> uint32_t { return 0; }); // as libspu2's
            bind(kSpuClearReverbWorkArea, "SpuClearReverbWorkArea", [](Env &e, uint32_t self) -> uint32_t {
                effectMode(e, self, spu.reverbMode[spu.core] | 0x100u);
                return 0;
            });
            bind(kSpuSetKey, "SpuSetKey", setKey);
            bind(kSpuGetKeyStatus, "SpuGetKeyStatus", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t voices = e.cpu.gpr[4];
                for (uint32_t v = 0; v < 24; ++v)
                    if ((voices >> v) & 1u)
                        return keyStatus(e, self, v);
                return 0xffffffffu;
            });
            bind(kSpuSetKeyOnWithAttr, "SpuSetKeyOnWithAttr", [](Env &e, uint32_t self) -> uint32_t {
                setVoiceAttr(e, self);
                const uint32_t a0 = e.cpu.gpr[4], a1 = e.cpu.gpr[5];
                e.cpu.gpr[4] = 1;
                e.cpu.gpr[5] = e.r32(a0);
                setKey(e, self);
                e.cpu.gpr[4] = a0;
                e.cpu.gpr[5] = a1;
                return 0;
            });
            // SpuWrite(iop address, bytes): into SPU RAM at the transfer start address (at most 0x1faff0 bytes, as
            // libspu2 clips it); the bytes written. The copy is done when it returns.
            bind(kSpuWrite, "SpuWrite", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t size = std::min<uint32_t>(e.cpu.gpr[5], 0x1faff0u);
                sd(e, self, kSdVoiceTrans, kWriteChannel, 0, e.cpu.gpr[4], spu.transferAddress, size);
                return size;
            });
            // SpuAutoDMAWrite(iop address, bytes, mode[, start]): the music stream into core 0's sound data input, a
            // ring played over and over (mode bit 0: SPU_AUTODMA_LOOP), its volume full and mixed dry (as
            // _spu_FwAutoDMA sets BVOL and MMIX); mode bit 1 starts it at `start` in the ring.
            bind(kSpuAutoDMAWrite, "SpuAutoDMAWrite", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t iop = e.cpu.gpr[4], size = e.cpu.gpr[5], mode = e.cpu.gpr[6];
                sd(e, self, kSdBlockTrans, kStreamChannel, ((mode & 1u) ? 0x10u : 0u) | ((mode & 2u) ? 3u : 0u), iop,
                   size, (mode & 2u) ? e.cpu.gpr[7] : 0);
                sd(e, self, kSdSetParam, 0 | kBVolL, 0x7fff);
                sd(e, self, kSdSetParam, 0 | kBVolR, 0x7fff);
                const uint32_t mix = sd(e, self, kSdGetParam, 0 | kMix) & 0xffffu;
                sd(e, self, kSdSetParam, 0 | kMix, mix | 0xc0u);
                spu.streaming = true;
                return size;
            });
            bind(kSpuAutoDMAStop, "SpuAutoDMAStop", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t status = sd(e, self, kSdBlockTransStatus, kStreamChannel);
                sd(e, self, kSdBlockTrans, kStreamChannel, 2, 0, 0, 0);
                sd(e, self, kSdSetParam, 0 | kBVolL, 0);
                sd(e, self, kSdSetParam, 0 | kBVolR, 0);
                const uint32_t mix = sd(e, self, kSdGetParam, 0 | kMix) & 0xffffu;
                sd(e, self, kSdSetParam, 0 | kMix, mix & 0xff0fu);
                spu.streaming = false;
                return status;
            });
            // The ring's playing half in bit 24 and the address being read, as libspu2 gives it from the DMA channel.
            bind(kSpuAutoDMAGetStatus, "SpuAutoDMAGetStatus", [](Env &e, uint32_t self) -> uint32_t {
                return spu.streaming ? sd(e, self, kSdBlockTransStatus, kStreamChannel) : 0u;
            });
            bind(kSpuSetTransferStartAddr, "SpuSetTransferStartAddr", [](Env &e, uint32_t) -> uint32_t {
                const uint32_t a = e.cpu.gpr[4];
                if (a - 0x5010u > 0x1fafe8u)
                    return 0;
                spu.transferAddress = (a >> 1) << 1;
                return spu.transferAddress;
            });
            bind(kSpuSetTransferMode, "SpuSetTransferMode", [](Env &e, uint32_t) -> uint32_t {
                spu.transferMode = e.cpu.gpr[4];
                return spu.transferMode == 1 ? 1u : 0u;
            });
            bind(kSpuIsTransferCompleted, "SpuIsTransferCompleted", [](Env &, uint32_t) -> uint32_t { return 1; });
            bind(kSpuSetCommonAttr, "SpuSetCommonAttr", setCommonAttr);
            bind(kSpuGetAllKeysStatus, "SpuGetAllKeysStatus", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t out = e.cpu.gpr[4];
                for (uint32_t v = 0; v < 24; ++v)
                    e.w8(out + v, static_cast<uint8_t>(keyStatus(e, self, v)));
                return 0;
            });
            // SpuSetVoiceVolumeAttr(voice, left, right, left mode, right mode): the mode a sweep's (0x8000 + 0x1000
            // each), the volume kept as given (15 bits).
            bind(kSpuSetVoiceVolumeAttr, "SpuSetVoiceVolumeAttr", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t v = e.cpu.gpr[4] & 0x1fu, rmode = e.r32(e.cpu.gpr[29] + 0x10u) & 0xffffu;
                const auto reg = [](uint32_t volume, uint32_t mode) {
                    const uint32_t m = (mode & 0xffffu) - 1u;
                    return (volume & 0x7fffu) | (m < 7u ? 0x8000u + m * 0x1000u : 0u);
                };
                sd(e, self, kSdSetParam, voiceEntry(v, kVolL), reg(e.cpu.gpr[5], e.cpu.gpr[7]));
                sd(e, self, kSdSetParam, voiceEntry(v, kVolR), reg(e.cpu.gpr[6], rmode));
                return 0;
            });
            bind(kSpuSetVoiceAttr, "SpuSetVoiceAttr", setVoiceAttr);
            // SpuGetVoiceVolume(voice, short *left, short *right): the volume registers, a sweep's (0x4000 and up) as
            // value - 0x8000.
            bind(kSpuGetVoiceVolume, "SpuGetVoiceVolume", [](Env &e, uint32_t self) -> uint32_t {
                const uint32_t v = e.cpu.gpr[4] & 0x1fu;
                for (int side = 0; side < 2; ++side)
                {
                    uint32_t r = sd(e, self, kSdGetParam, voiceEntry(v, side ? kVolR : kVolL)) & 0xffffu;
                    if (r >= 0x4000u)
                        r -= 0x8000u;
                    e.w16(e.cpu.gpr[5 + side], static_cast<uint16_t>(r));
                }
                return 0;
            });
            bind(kSpuSetReverbModeType, "SpuSetReverbModeType", [](Env &e, uint32_t self) -> uint32_t {
                effectMode(e, self, e.cpu.gpr[4]);
                return 0;
            });
            bind(kSpuSetReverbModeDepth, "SpuSetReverbModeDepth", [](Env &e, uint32_t self) -> uint32_t {
                sd(e, self, kSdSetParam, spu.core | kEVolL, e.cpu.gpr[4] & 0xffffu);
                sd(e, self, kSdSetParam, spu.core | kEVolR, e.cpu.gpr[5] & 0xffffu);
                return 0;
            });
            // SpuSetAutoDMAAttr(volume L, volume R, dry on, effect on): core 0's sound data input.
            bind(kSpuSetAutoDMAAttr, "SpuSetAutoDMAAttr", [](Env &e, uint32_t self) -> uint32_t {
                sd(e, self, kSdSetParam, 0 | kBVolL, e.cpu.gpr[4] & 0xffffu);
                sd(e, self, kSdSetParam, 0 | kBVolR, e.cpu.gpr[5] & 0xffffu);
                uint32_t mix = sd(e, self, kSdGetParam, 0 | kMix) & 0xffffu;
                mix = static_cast<int16_t>(e.cpu.gpr[6]) == 1 ? mix | 0xc0u : mix & 0xff3fu;
                mix = static_cast<int16_t>(e.cpu.gpr[7]) == 1 ? mix | 0x30u : mix & 0xffcfu;
                sd(e, self, kSdSetParam, 0 | kMix, mix);
                return 0;
            });
            bind(kSpuSetSerialInAttr, "SpuSetSerialInAttr", [](Env &, uint32_t) -> uint32_t { return 0; }); // no CD input
            (void)kVMixL;
            (void)kVMixR;
            (void)kSdGetSwitch;
        }
    } // namespace

    // The game frame ended: the driver's vblank handler (SD_iCalledByEveryVSyncToDriveSoundProgram) runs.
    void audioFrame()
    {
        if (sound)
            sound->notifyFrameCompleted();
    }

    // Save states: the sound modules' IOP host (memory, tasks, RPC servers, libsd and the mixer) and the libspu2 bindings'
    // own state.
    void audioState(bozo::state::Archive &a)
    {
        if (sound)
            sound->serialize(a);
        bozo::state::pod(a, spu);
    }
    std::string audioUnsaveable() { return sound ? sound->unsaveable() : std::string(); }

    void installAudio(bozo::libs::Libraries &libraries)
    {
        sound = std::make_unique<bozo::native::irx::CompiledLibraries>(libraries, kDotrAudioHeapStart);
        // KCEJEAST registers a vblank handler: it runs at each native game frame's end (audioFrame), no display.
        sound->useNativeFrameCallbacks();
        addDotrAudioImages(*sound);
        bindSpu();
        spu.scratch = sound->allocateBuffer(64);
        libraries.audioProvider = [](uint64_t cycle) { return sound->advanceTo(cycle); };
        libraries.sif.transfer = [](uint32_t address, const uint8_t *bytes, uint32_t count)
        { sound->writeBuffer(address, bytes, count); };
        libraries.sif.allocateBuffer = [](uint32_t bytes) { return sound->allocateBuffer(bytes); };
        libraries.sif.freeBuffer = [](uint32_t address) { return sound->freeBuffer(address); };
        libraries.sif.resetProvider = [] { sound->reset(); };
        libraries.sif.moduleLoaderWithArguments = [](const std::string &path, const std::vector<std::string> &args)
        {
            const std::string name = moduleName(path);
            int32_t id = 1;
            // The others are answered at their EE APIs by BozoEngine's native pad and memory-card libraries.
            if (name == "LIBSD.IRX" || name == "KCEJEAST.IRX" || name == "SDRDRV.IRX")
                id = sound->startImage(name + ";1", args);
            std::printf("[dotr:iop] %s: %d\n", name.c_str(), id);
            return id;
        };
    }
} // namespace dotr
