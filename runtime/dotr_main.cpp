// Yu-Gi-Oh! The Duelists of the Roses on BozoEngine: the headless runner (dotr-headless) and the window (duelists).
// The headless runner prints what is not native yet: the end reason, unknown device accesses by site, library calls by
// name (DOTR_CALL_STATS=1). Each stop is the next thing to name or answer. From Call_Of_Duty_World_At_War_Recomp's
// runtime/cod5_main.cpp.
#include "bozo/app/frame_pacer.h"
#include "bozo/audio/wav.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/host/free_host.h"
#include "bozo/port.h"
#include "dotr_crash.h"
#include "dotr_gs.h"
#include "dotr_menu.h"
#include "dotr_mouse.h"
#include "dotr_functions.h"
#include "dotr_port.h"
#include <algorithm>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#ifdef DOTR_WITH_WINDOW
#include "bozo/app/app.h"
#include "bozo/app/audio_device.h"
#include "bozo/app/device_pad.h"
#include "bozo/app/video_settings.h"
#include "bozo/app/window.h"
#include "dotr_names.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include "bozo/app/input_bindings.h"
#endif

namespace
{
#ifdef DOTR_WITH_WINDOW
    // The keys typed, for NAME ENTRY (runtime/dotr_names.h): each key's character on the player's own layout. SDL calls
    // this on the window's thread as an event comes, before the pad's state is read from the same keys.
    bool SDLCALL typedKeys(void *, SDL_Event *event)
    {
        if (event->type == SDL_EVENT_KEY_UP)
            dotr::names::keyUp(static_cast<uint32_t>(event->key.scancode));
        if (event->type != SDL_EVENT_KEY_DOWN)
            return true;
        const SDL_Keymod mod = event->key.mod;
        const bool altGr = (mod & (SDL_KMOD_RALT | SDL_KMOD_MODE)) != 0;
        if ((mod & SDL_KMOD_GUI) || (!altGr && (mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT))))
            return true; // a shortcut (Alt+Enter: full screen)
        const SDL_Scancode scancode = event->key.scancode;
        uint32_t text = SDL_GetKeyFromScancode(scancode, mod, false);
        if (scancode == SDL_SCANCODE_BACKSPACE)
            text = dotr::names::kBackspace;
        else if (scancode == SDL_SCANCODE_RETURN || scancode == SDL_SCANCODE_KP_ENTER)
            text = dotr::names::kEnter;
        else if (scancode >= SDL_SCANCODE_KP_1 && scancode <= SDL_SCANCODE_KP_0 && (mod & SDL_KMOD_NUM))
            text = scancode == SDL_SCANCODE_KP_0 ? '0' : '1' + (scancode - SDL_SCANCODE_KP_1);
        else if (text < 0x20 || text == 0x7f || text > 0xff)
            return true; // the arrows, Escape, the function keys: as bound
        // (the settings window over the game, taking keys of its own)
        if (ImGui::GetCurrentContext() && (ImGui::GetIO().WantCaptureKeyboard || ImGui::GetIO().WantTextInput))
            return true;
        dotr::names::keyDown(static_cast<uint32_t>(scancode), text, event->key.repeat);
        return true;
    }

    // The mouse is the port's (runtime/dotr_mouse.h) unless the player bound it to the pad's buttons, or captures it, in
    // the settings window; and while that window is open it is the window's.
    bool mouseTaken()
    {
        using namespace bozo::app::input;
        if (ImGui::GetCurrentContext())
            if (const ImGuiWindow *settings = ImGui::FindWindowByName("Settings (F2)"); settings && settings->WasActive)
                return true;
        const Config &c = config(); // (it takes the lock itself, to load: before ours)
        std::lock_guard<std::mutex> lock(configMutex());
        if (c.mouse.capture)
            return true;
        for (const auto &bindings : c.players[0].actions)
            for (const Binding &b : bindings)
                if (b.source == Source::MouseButton || b.source == Source::MouseWheel || b.source == Source::MouseMove)
                    return true;
        return false;
    }

    bool SDLCALL mouseEvents(void *, SDL_Event *event)
    {
        namespace mouse = dotr::mouse;
        const auto at = [](SDL_WindowID id, float x, float y)
        {
            // The picture in the window: 4:3, or 16:9 in widescreen, as large as fits, in the middle.
            int w = 0, h = 0;
            SDL_Window *window = SDL_GetWindowFromID(id);
            if (!window || !SDL_GetWindowSize(window, &w, &h) || w <= 0 || h <= 0)
                return;
            const float shape = dotr::gs::widescreenOn() ? 16.0f / 9.0f : 4.0f / 3.0f;
            const float pw = std::min(static_cast<float>(w), h * shape), ph = std::min(static_cast<float>(h), w / shape);
            mouse::moved((x - (w - pw) * 0.5f) / pw, (y - (h - ph) * 0.5f) / ph, true);
        };
        const auto which = [](Uint8 b) { return b == SDL_BUTTON_LEFT ? mouse::Left : b == SDL_BUTTON_RIGHT ? mouse::Right : mouse::Middle; };
        switch (event->type)
        {
        case SDL_EVENT_MOUSE_MOTION:
            if (mouseTaken())
                break;
            at(event->motion.windowID, event->motion.x, event->motion.y);
            // (the map has its own hand there)
            if (mouse::ownPointer() == SDL_CursorVisible())
                mouse::ownPointer() ? SDL_HideCursor() : SDL_ShowCursor();
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (event->button.button > SDL_BUTTON_RIGHT || mouseTaken())
                break;
            at(event->button.windowID, event->button.x, event->button.y);
            mouse::button(which(event->button.button), true);
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (event->button.button <= SDL_BUTTON_RIGHT)
                mouse::button(which(event->button.button), false);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (event->wheel.integer_y != 0 && !mouseTaken())
                mouse::wheel(event->wheel.integer_y);
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            mouse::moved(0.5f, 0.5f, false);
            break;
        default:
            break;
        }
        return true;
    }
#endif

    constexpr uint32_t kGameStackTop = 0x912000u, kGameStackBottom = 0x902000u;

    // The folder of this executable ("" when unknown).
    std::filesystem::path executableFolder()
    {
#ifdef _WIN32
        std::wstring buffer(32768, L'\0');
        const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (n == 0 || n >= buffer.size())
            return {};
        buffer.resize(n);
        return std::filesystem::path(buffer).parent_path();
#else
        std::error_code ec;
        const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
        return ec ? std::filesystem::path() : self.parent_path();
#endif
    }

    // A game folder staged by tools/dotr_build.py (the release's launcher builds it on the player's PC) holds what the
    // build's absolute paths name in a developer's tree: the prepared ELF (dotr.elf), the symbol map (dotr_symbols.txt)
    // and the disc image (disc.iso, or disc_patched.iso) beside the executable. Each is taken from there when present, so the folder can be
    // moved; --elf, --iso and --symbols still come first. Only a folder the stage step made (it writes
    // dotr_build.json): a developer's build folder is left as it is. (Shinobido_WOTN_Recomp's scheme.)
    void useStagedFolder(bozo::host::FreeOptions &options)
    {
        const std::filesystem::path here = executableFolder();
        std::error_code ec;
        if (here.empty() || !std::filesystem::exists(here / "dotr_build.json", ec))
            return;
        if (std::filesystem::exists(here / "dotr.elf", ec))
            options.elf = (here / "dotr.elf").string();
        // disc_patched.iso: the disc with the player's patches applied (tools/dotr_build.py --patch), when there are.
        if (std::filesystem::exists(here / "disc_patched.iso", ec))
            options.iso = (here / "disc_patched.iso").string();
        else if (std::filesystem::exists(here / "disc.iso", ec))
            options.iso = (here / "disc.iso").string();
        if (std::filesystem::exists(here / "dotr_symbols.txt", ec))
            options.symbolMap = (here / "dotr_symbols.txt").string();
    }
}

int main(int argc, char **argv)
{
    dotr::installCrashTrace();
    bozo::host::FreeOptions options;
    options.framePeriodCycles = 294912000 / 60;
    bool window = false;
#ifdef DOTR_WITH_WINDOW
    window = true;
    bozo::app::setIdentity({"Yu-Gi-Oh! The Duelists of the Roses", "YuGiOh_The_Duelists_Of_The_Roses_Recomp",
                            "dotr-recomp", "SLUS_205.15"});
    bozo::app::WindowOptions windowOptions;
    windowOptions.title = "Yu-Gi-Oh! The Duelists of the Roses - BozoEngine";
    windowOptions.width = 960;
    windowOptions.height = 720;
#endif
    options.elf = DOTR_DEFAULT_ELF;
    options.iso = DOTR_DEFAULT_ISO;
    options.symbolMap = DOTR_SYMBOL_MAP;
    useStagedFolder(options); // (a release's game folder: dotr.elf, disc.iso and dotr_symbols.txt beside it)
    options.frames = window ? 0 : 600;
    options.printGameOutput = true;
    // The IOP modules advance while no frame ends (a boot that waits on an RPC server before its first frame).
    options.advanceLibrariesWhileStalled = true;
    std::string wav, dumpRam;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        if (a == "--frames" && i + 1 < argc)
            options.frames = std::stoul(argv[++i]);
        else if (a == "--pad-script" && i + 1 < argc)
            options.padScript = argv[++i];
        else if (a == "--card-dir" && i + 1 < argc)
            options.cardDir = argv[++i];
        else if (a == "--elf" && i + 1 < argc)
            options.elf = argv[++i];
        else if (a == "--iso" && i + 1 < argc)
            options.iso = argv[++i];
        else if (a == "--symbols" && i + 1 < argc)
            options.symbolMap = argv[++i];
        else if (a == "--wav" && i + 1 < argc)
            wav = argv[++i];
        else if (a == "--headless")
            window = false;
        else if (a == "--profile-io")
            options.profileIo = true;
        else if (a == "--quiet")
            options.printGameOutput = false;
        else if (a == "--mute")
            options.sound = false;
        else if (a == "--dump-ram" && i + 1 < argc)
            dumpRam = argv[++i];
        else if (a == "--load-state" && i + 1 < argc)
            options.loadState = argv[++i];
        else if (a == "--save-state" && i + 1 < argc)
            options.saveState = argv[++i];
        else if (a == "--save-state-at" && i + 1 < argc)
            options.saveStateFrame = std::stoul(argv[++i]);
#ifdef DOTR_WITH_WINDOW
        else if (a == "--no-vsync")
            windowOptions.vsync = false;
        else if (a == "--hidden") // no window on the desktop and no sound: captures from the offscreen picture
            windowOptions.hidden = true;
        else if (a == "--fullscreen")
            windowOptions.fullscreen = true;
        else if (a == "--capture-dir" && i + 1 < argc)
            windowOptions.captureDir = argv[++i];
        else if (a == "--capture-frame" && i + 1 < argc)
            windowOptions.captureFrames.push_back(std::stoull(argv[++i]));
#endif
        else
        {
            std::fprintf(stderr, "Usage: duelists [--frames N] [--headless] [--elf FILE] [--iso FILE] [--symbols FILE]\n"
                                 "                [--card-dir DIR] [--pad-script FILE] [--wav FILE] [--profile-io] [--quiet] [--mute]\n"
                                 "                [--dump-ram FILE] [--load-state FILE] [--save-state FILE --save-state-at N]\n"
                                 "                [--fullscreen] [--no-vsync] [--hidden] [--capture-dir DIR --capture-frame N]\n");
            return a == "--help" ? 0 : 2;
        }
    }
    options.realTime = window;
#ifdef DOTR_WITH_WINDOW
    // The memory cards of a played game live in the user folder (%APPDATA%\YuGiOh_The_Duelists_Of_The_Roses_Recomp: mc0,
    // mc1, or PS2X_USER_DIR), so a save outlives the session without --card-dir. Headless and scripted runs (a pad
    // script, a hidden window) keep fresh cards in memory unless given --card-dir, so a test never touches the player's
    // saves; DOTR_MEMORY_CARDS=1 keeps them in memory for a played game too. (Shinobido_WOTN_Recomp's rule.)
    if (window && !windowOptions.hidden && options.padScript.empty() && options.cardDir.empty() &&
        !std::getenv("DOTR_MEMORY_CARDS") && !bozo::app::userDirectory().empty())
    {
        options.cardDir = bozo::app::userDirectory().string();
        std::printf("[dotr] memory cards in %s\n", options.cardDir.c_str());
    }
#endif
    options.gameTag = "SLUS-20515"; // a save state loads only into this game
    bozo::host::FreeHost host(options);
    bozo::ee::Dispatcher d(host);
    // libmpeg: the SDK's own layout. The movie player is Sony's sample, as Steambot Chronicles' and Shinobido's: each
    // stream packet's callback runs inside the demux, on the calling thread, and its Nodata callback is the SDK's.
    host.libraries().mpegOptions = {.referenceLayout = false, .paced = false, .sdkNodata = true, .picturesAhead = 32,
                                    .sdkDemux = true, .callbacksOnCaller = true};
    // The disc reads at once: with the drive's time, each music block read (512 KB, about 5 frames of a PS2 drive)
    // leapt the game's clock within one frame, and the music, kept on the host's time, skipped ~90 ms at every read.
    host.libraries().cd.driveTime = false;
    d.setFunctions(dotr_function_table, dotr_function_count, dotr_resume_table, dotr_resume_count);
    dotr::installOverlays(d.runtime());
    bozo::port::Registry registry;
    dotr::install(d.runtime(), registry, host.libraries());
    if (bozo::state::Sections *sections = host.stateSections())
        dotr::installState(*sections);
    std::string error;
    if (!host.setUp(d, dotr_external_table, dotr_external_count, &registry, error))
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }

    bozo::app::FramePacer pacer;
    pacer.setPaced(window);
    // DOTR_THREADS_AT=<frame>: every thread's state and pc at that frame (where a loop spins).
    const uint64_t threadsAt = std::getenv("DOTR_THREADS_AT") ? std::strtoull(std::getenv("DOTR_THREADS_AT"), nullptr, 0) : 0;
    host.onFrame = [&](uint64_t f, const R5900Context *ctx)
    {
        // main (0x1000d0) leaves the stack SetupThread gave (..0x2000000) for its own below 0x912000 (the arena main's
        // init makes starts there) and never returns to it. Native handlers run below the interrupted thread's live
        // stack pointer within its declared stack: declare the game's, once main has switched (before the first frame
        // ends). 64 KB: the game's stack has no size of its own in the code; its deepest use seen is far above.
        if (bozo::ee::Thread *main = d.kernel().thread(1); main && main->stack != kGameStackBottom)
        {
            main->stack = kGameStackBottom;
            main->stackSize = kGameStackTop - kGameStackBottom;
        }
        dotr::audioFrame();
        dotr::cheatsFrame(f, d.runtime().memory.ram());
        if (threadsAt && f == threadsAt)
            for (const auto &[id, t] : d.kernel().threads())
                std::printf("[dotr:threads] %d state=%u wait=%u object=%u entry=%x pc=%x %s\n", id, unsigned(t->state),
                            t->waitReason, t->waitObject, t->entry, t->frames.empty() ? 0 : t->frames.front()->ctx.pc,
                            host.functionAt(t->frames.empty() ? 0 : t->frames.front()->ctx.pc).c_str());
        // DOTR_WATCH=<addr>[,<addr>...]: a 32-bit word of the game's RAM each, logged when it changes (at frame ends).
        static const std::vector<uint32_t> watch = []
        {
            std::vector<uint32_t> out;
            if (const char *s = std::getenv("DOTR_WATCH"))
                for (char *end = nullptr; *s; s = *end ? end + 1 : end)
                    out.push_back(static_cast<uint32_t>(std::strtoul(s, &end, 16)) & 0x1fffffcu);
            return out;
        }();
        if (!watch.empty())
        {
            static std::vector<uint32_t> last(watch.size(), 0xdeadbeefu);
            const uint8_t *ram = d.runtime().memory.ram();
            for (size_t k = 0; k < watch.size(); ++k)
            {
                uint32_t v;
                std::memcpy(&v, ram + watch[k], 4);
                if (v != last[k])
                    std::printf("[dotr:watch] frame %llu %06x = %08x\n", (unsigned long long)f, watch[k], v);
                last[k] = v;
            }
        }
        dotr::mouse::frameEnd(f, d.runtime().memory.ram());
        if (dotr::menu::takeQuitRequest()) // the OPTION window's Quit Game
            host.requestStop();
        pacer.frameEnd();
        // A frame longer than a field (the NAME ENTRY screen: about one in fifteen) took its fields of the EE clock,
        // and the sound, made on that clock, with them; paced as one field, the sound ran ahead of the host's time and
        // was cut (the music skipped ~0.3 s over a few seconds). The window waits the fields it took, as a PS2 does
        // when a frame misses its vblank. The EE clock's fields against the frames paced, at most 4 more at a time.
        if (window)
        {
            constexpr uint64_t kField = 294912000 / 60;
            static uint64_t start = d.now(), paced = 0;
            const uint64_t fields = (d.now() - start) / kField;
            ++paced;
            for (int extra = 0; paced < fields && extra < 4; ++extra, ++paced)
                pacer.frameEnd();
            paced = std::max(paced, fields > 4 ? fields - 4 : 0);
        }
        if (f % 60 == 0)
            std::printf("[dotr] frame=%llu pc=%x cycles=%llu\n", (unsigned long long)f, ctx->pc,
                        (unsigned long long)d.now());
    };
    bozo::audio::WavWriter recording;
    if (!wav.empty() && !recording.open(wav))
    {
        std::fprintf(stderr, "cannot open WAV %s\n", wav.c_str());
        return 2;
    }
#ifdef DOTR_WITH_WINDOW
    bozo::app::DevicePad devices;
    bozo::app::AudioOptions audioOptions;
    // DOTR_AUDIO_STATS=1: every 2 s on stderr, the sound queue's level, underruns and what was dropped.
    if (const char *e = std::getenv("DOTR_AUDIO_STATS"); e && *e == '1')
        audioOptions.stats = true;
    bozo::app::AudioDevice audio(audioOptions);
    if (window && options.padScript.empty())
        host.libraries().pad.input = &devices;
#endif
    host.libraries().pad.input = dotr::mouse::install(host.libraries().pad.input);
    host.libraries().pad.input = dotr::installBot(host.libraries().pad.input, d.runtime().memory.ram());
    host.onAudio = [&](uint64_t, const int16_t *pcm, size_t count)
    {
        if (recording.isOpen())
            recording.write(pcm, count);
#ifdef DOTR_WITH_WINDOW
        if (window && !windowOptions.hidden)
            audio.push(pcm, count);
#endif
    };
    auto run = [&]()
    {
#ifdef DOTR_WITH_WINDOW
        if (window && !windowOptions.hidden)
            audio.open();
#endif
        uint64_t frames = 0;
        try
        {
            frames = host.run();
        }
        catch (const std::exception &e)
        {
            std::fprintf(stderr, "[dotr] native failure: %s\n", e.what());
            return 1;
        }
        if (!dumpRam.empty())
            if (FILE *f = std::fopen(dumpRam.c_str(), "wb"))
            {
                std::fwrite(d.runtime().memory.ram(), 1, 0x2000000u, f);
                std::fclose(f);
            }
        std::printf("[dotr] frames=%llu end=%s\n", (unsigned long long)frames, host.endReason().c_str());
        const auto &stats = host.stats();
        // DOTR_THREADS_END=1: every thread at the end, each of its contexts (pc, ra, sp): where a deadlock waits.
        if (std::getenv("DOTR_THREADS_END"))
            for (const auto &[id, t] : d.kernel().threads())
            {
                std::printf("[dotr:threads] %d state=%u wait=%u object=%u entry=%x\n", id, unsigned(t->state), t->waitReason,
                            t->waitObject, t->entry);
                for (const auto &f : t->frames)
                    std::printf("[dotr:threads]   pc=%x ra=%x sp=%x (%s)\n", f->ctx.pc, f->ctx.r[31].uw[0],
                                f->ctx.r[29].uw[0], host.functionAt(f->ctx.pc).c_str());
            }
        std::printf("[dotr] compatibility: %llu register accesses, %llu unknown; %llu native VU0 calls\n",
                    (unsigned long long)stats.ioAccesses, (unsigned long long)stats.ioUnknown,
                    (unsigned long long)stats.vu0Calls);
        std::printf("[dotr] calls: %llu kernel, %llu library, %llu port overrides\n",
                    (unsigned long long)stats.kernelCalls, (unsigned long long)stats.libraryCalls,
                    (unsigned long long)stats.overrideCalls);
        for (const auto &[name, count] : stats.unanswered)
            std::printf("[dotr:unanswered] %10llu %s\n", (unsigned long long)count, name.c_str());
        if (std::getenv("DOTR_CALL_STATS"))
        {
            std::vector<std::pair<uint64_t, std::string>> byName;
            for (const auto &[name, count] : stats.libraryByName)
                byName.emplace_back(count, name);
            std::sort(byName.rbegin(), byName.rend());
            for (const auto &[count, name] : byName)
                std::printf("[dotr:lib] %10llu %s\n", (unsigned long long)count, name.c_str());
        }
        for (const auto &[site, counts] : stats.ioSites)
            std::printf("[dotr:io] pc=%08x address=%08x reads=%llu writes=%llu %s\n", site.first, site.second,
                        (unsigned long long)counts[0], (unsigned long long)counts[1],
                        host.functionAt(site.first).c_str());
        return host.endReason().rfind("FAULT:", 0) == 0 ? 1 : 0;
    };
    int result;
#ifdef DOTR_WITH_WINDOW
    if (window)
    {
        if (windowOptions.hidden && !std::getenv("PS2X_VIDEO_CONFIG"))
        {
            const std::string none = (std::filesystem::temp_directory_path() / "dotr_no_video.ini").string();
#ifdef _WIN32
            _putenv_s("PS2X_VIDEO_CONFIG", none.c_str());
#else
            setenv("PS2X_VIDEO_CONFIG", none.c_str(), 1);
#endif
        }
        bozo::app::video::loadAtStartup(windowOptions.width, windowOptions.height);
        // Widescreen in the Video tab: the 3D view widened, the frame shown 16:9, the 2D kept at the edges (dotr_gs.h).
        bozo::app::video::offerWidescreen(true);
        dotr::gs::widescreenWanted = [] { return bozo::app::video::shared().applied.widescreen; };
        // The OPTION window's Widescreen and Frame Rate rows (runtime/dotr_menu.h): the Video tab's, from the game's thread.
        dotr::menu::setAccess({[] { return bozo::app::video::shared().applied.widescreen; },
                               [] { return bozo::app::video::shared().applied.frameRate != 0; },
                               [](bool wide, bool smooth)
                               {
                                   bozo::app::video::Settings next = bozo::app::video::shared().applied;
                                   next.widescreen = wide;
                                   next.frameRate = smooth ? -1 : 0;
                                   bozo::app::video::post(next, true);
                               }});
        dotr::gs::widescreenShown = [](bool wide) { bozo::app::setPictureAspect(wide ? 16.0f / 9.0f : 0.0f); };
        if (windowOptions.fullscreen)
            bozo::app::video::edited().mode = bozo::app::video::WindowMode::Borderless;
        windowOptions.videoSettings = true;
        bozo::app::Game game;
        game.run = run;
        game.stop = [&] { host.requestStop(); };
        game.framesEnded = [&] { return host.framesEnded(); };
        game.saveState = [&](int slot) { host.requestSave(bozo::app::stateSlotPath(slot)); };
        game.loadState = [&](int slot) { host.requestLoad(bozo::app::stateSlotPath(slot)); };
        host.onStateMessage = [](bool, const std::string &message)
        {
            std::printf("[dotr:state] %s\n", message.c_str());
            bozo::app::notify(message);
        };
        SDL_AddEventWatch(typedKeys, nullptr);
        SDL_AddEventWatch(mouseEvents, nullptr);
        result = bozo::app::runWindow(windowOptions, game, &devices);
    }
    else
#endif
        result = run();
    recording.close();
    return result;
}
