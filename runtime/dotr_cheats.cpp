// Test cheats and RAM probes, applied at each game frame's end (runtime/dotr_main.cpp). Off unless asked for:
//
//   DOTR_POKE=<addr>=<value>[/<bytes>][@<first>[-<last>]],...   writes value (hex; 1, 2 or 4 bytes, default 4) into the
//       game's RAM at each frame end, in the frame range given (default every frame). Example: 0x1234=0x10/2@5000-6000
//   DOTR_POKE_FILE=<file>   more pokes, in the same form, one or more a line (for long lists: a sweep of positions)
//   DOTR_DUMP_AT=<frame>,...   the whole 32 MB of RAM into DOTR_DUMP_DIR (default .) as ram_<frame>.bin, to find
//       where the game keeps a value (two dumps where it differs on screen)
#include "dotr_port.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace dotr
{
    namespace
    {
        struct Poke
        {
            uint32_t address = 0, value = 0, bytes = 4;
            uint64_t first = 0, last = ~0ull;
        };

        std::vector<Poke> parsePokes(const char *s)
        {
            std::vector<Poke> out;
            while (s && *s)
            {
                Poke p;
                char *end = nullptr;
                p.address = static_cast<uint32_t>(std::strtoul(s, &end, 16)) & 0x1ffffffu;
                if (*end != '=')
                    break;
                p.value = static_cast<uint32_t>(std::strtoul(end + 1, &end, 16));
                if (*end == '/')
                    p.bytes = static_cast<uint32_t>(std::strtoul(end + 1, &end, 10));
                if (*end == '@')
                {
                    p.first = std::strtoull(end + 1, &end, 10);
                    p.last = p.first;
                    if (*end == '-')
                        p.last = std::isdigit(static_cast<unsigned char>(end[1])) ? std::strtoull(end + 1, &end, 10)
                                                                                     : (++end, ~0ull);
                }
                if (p.bytes == 1 || p.bytes == 2 || p.bytes == 4)
                    out.push_back(p);
                s = *end == ',' ? end + 1 : end;
                if (*end != ',')
                    break;
            }
            return out;
        }

        std::vector<Poke> allPokes()
        {
            std::vector<Poke> out = parsePokes(std::getenv("DOTR_POKE"));
            if (const char *path = std::getenv("DOTR_POKE_FILE"))
            {
                std::ifstream in(path);
                for (std::string line; std::getline(in, line);)
                {
                    const std::vector<Poke> more = parsePokes(line.c_str());
                    out.insert(out.end(), more.begin(), more.end());
                }
            }
            if (out.size() > 32)
                std::printf("[dotr:cheat] %zu pokes\n", out.size());
            else
                for (const Poke &p : out)
                    std::printf("[dotr:cheat] poke %06x = %x (%u bytes), frames %llu..%llu\n", p.address, p.value,
                                p.bytes, static_cast<unsigned long long>(p.first), static_cast<unsigned long long>(p.last));
            return out;
        }

        std::vector<uint64_t> parseFrames(const char *s)
        {
            std::vector<uint64_t> out;
            for (char *end = nullptr; s && *s; s = *end ? end + 1 : end)
                out.push_back(std::strtoull(s, &end, 10));
            return out;
        }
    } // namespace

    void cheatsFrame(uint64_t frame, uint8_t *ram)
    {
        static const std::vector<Poke> pokes = allPokes();
        static const std::vector<uint64_t> dumps = parseFrames(std::getenv("DOTR_DUMP_AT"));
        for (const Poke &p : pokes)
            if (frame >= p.first && frame <= p.last)
                std::memcpy(ram + p.address, &p.value, p.bytes); // little-endian: the value's low bytes
        for (uint64_t at : dumps)
            if (at == frame)
            {
                const char *dir = std::getenv("DOTR_DUMP_DIR");
                const std::string path = std::string(dir ? dir : ".") + "/ram_" + std::to_string(frame) + ".bin";
                if (FILE *f = std::fopen(path.c_str(), "wb"))
                {
                    std::fwrite(ram, 1, 0x2000000u, f);
                    std::fclose(f);
                    std::printf("[dotr:cheat] RAM at frame %llu -> %s\n", static_cast<unsigned long long>(frame),
                                path.c_str());
                }
            }
    }
} // namespace dotr
