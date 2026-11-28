#pragma once

// Test hook: a record of every packet the plugin's analysis receives, so tests can check it against
// the audio the host rendered (.dev/docs/verification-plan.md, step 1d). The plugin writes it only
// when built with SANE_TEST_HOOKS and the environment variable SANE_TAP_DUMP names a file. Any host
// can set an environment variable, so nothing here is host-specific. `sane_analyze tap` reads it.
//
// Format (little-endian, as written by x86/ARM):
//   header  "SANETAP3" (8 bytes), uint32 packet size
//   records one byte tag, then:
//     'P' packet:  double songSamplePos (< 0: transport stopped or unknown), uint8 refPresent,
//                  uint32 droppedBefore (packets dropped just before this one),
//                  float stems[packet size], float ref[packet size] (the mids),
//                  float stemsSide[packet size], float refSide[packet size]
//     'D' drops:   uint32 packets dropped so far (the last one in the file is the total)

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace sane::testhooks
{
inline constexpr char kTapMagic[8] = { 'S', 'A', 'N', 'E', 'T', 'A', 'P', '3' };

/** The value of SANE_TAP_DUMP, or "" when it isn't set. */
inline std::string tapDumpPath()
{
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t length = 0;
    std::string path;
    if (_dupenv_s (&value, &length, "SANE_TAP_DUMP") == 0 && value != nullptr)
        path = value;
    std::free (value);
    return path;
#else
    const char* value = std::getenv ("SANE_TAP_DUMP");
    return value ? value : "";
#endif
}

/** fopen, or nullptr when the file can't be opened. */
inline std::FILE* openFile (const std::string& path, const char* mode)
{
    std::FILE* f = nullptr;
#ifdef _MSC_VER
    if (fopen_s (&f, path.c_str(), mode) != 0)
        f = nullptr;
#else
    f = std::fopen (path.c_str(), mode);
#endif
    return f;
}

/** Writes the dump. Main thread only (file I/O). */
class TapDumpWriter
{
public:
    TapDumpWriter() = default;
    TapDumpWriter (const TapDumpWriter&) = delete;
    TapDumpWriter& operator= (const TapDumpWriter&) = delete;
    ~TapDumpWriter() { close(); }

    /** Opens (truncating) `path` for packets of `packetSize` samples. Returns false if it can't. */
    bool open (const std::string& path, std::uint32_t packetSize)
    {
        close();
        if (path.empty())
            return false;
        file = openFile (path, "wb");
        if (file == nullptr)
            return false;
        size = packetSize;
        std::fwrite (kTapMagic, 1, sizeof (kTapMagic), file);
        std::fwrite (&size, sizeof (size), 1, file);
        return true;
    }

    bool isOpen() const noexcept { return file != nullptr; }

    void writePacket (double songSamplePos, bool refPresent, std::uint32_t droppedBefore, const float* stems, const float* ref,
                      const float* stemsSide, const float* refSide)
    {
        if (file == nullptr)
            return;
        const char tag = 'P';
        const std::uint8_t present = refPresent ? 1 : 0;
        std::fwrite (&tag, 1, 1, file);
        std::fwrite (&songSamplePos, sizeof (songSamplePos), 1, file);
        std::fwrite (&present, 1, 1, file);
        std::fwrite (&droppedBefore, sizeof (droppedBefore), 1, file);
        std::fwrite (stems, sizeof (float), size, file);
        std::fwrite (ref, sizeof (float), size, file);
        std::fwrite (stemsSide, sizeof (float), size, file);
        std::fwrite (refSide, sizeof (float), size, file);
    }

    /** Records the drop count so far, if it changed since the last call. */
    void writeDrops (std::uint32_t drops)
    {
        if (file == nullptr || drops == lastDrops)
            return;
        lastDrops = drops;
        const char tag = 'D';
        std::fwrite (&tag, 1, 1, file);
        std::fwrite (&drops, sizeof (drops), 1, file);
        std::fflush (file);
    }

    void close()
    {
        if (file != nullptr)
            std::fclose (file);
        file = nullptr;
    }

private:
    std::FILE* file = nullptr;
    std::uint32_t size = 0;
    std::uint32_t lastDrops = 0;
};

struct TapPacket
{
    double songSamplePos = -1.0;
    bool refPresent = true;
    std::uint32_t droppedBefore = 0;
    std::vector<float> stems, ref;         ///< mids
    std::vector<float> stemsSide, refSide; ///< sides
};

struct TapDump
{
    std::uint32_t packetSize = 0;
    std::vector<TapPacket> packets;
    std::uint32_t drops = 0;
    bool truncated = false; ///< the file ended inside a record (e.g. the host was killed)
};

/** Reads a dump. Returns false and sets `error` if the file can't be read or isn't a dump. */
inline bool readTapDump (const std::string& path, TapDump& out, std::string& error)
{
    out = TapDump {};
    std::FILE* f = openFile (path, "rb");
    if (f == nullptr)
    {
        error = "can't open " + path;
        return false;
    }
    char magic[8] {};
    if (std::fread (magic, 1, 8, f) != 8 || std::memcmp (magic, kTapMagic, 8) != 0
        || std::fread (&out.packetSize, sizeof (out.packetSize), 1, f) != 1 || out.packetSize == 0 || out.packetSize > 65536)
    {
        std::fclose (f);
        error = path + " is not a SANE tap dump";
        return false;
    }
    for (char tag; std::fread (&tag, 1, 1, f) == 1;)
    {
        if (tag == 'P')
        {
            TapPacket p;
            std::uint8_t present = 0;
            p.stems.resize (out.packetSize);
            p.ref.resize (out.packetSize);
            p.stemsSide.resize (out.packetSize);
            p.refSide.resize (out.packetSize);
            if (std::fread (&p.songSamplePos, sizeof (double), 1, f) != 1 || std::fread (&present, 1, 1, f) != 1
                || std::fread (&p.droppedBefore, sizeof (p.droppedBefore), 1, f) != 1
                || std::fread (p.stems.data(), sizeof (float), out.packetSize, f) != out.packetSize
                || std::fread (p.ref.data(), sizeof (float), out.packetSize, f) != out.packetSize
                || std::fread (p.stemsSide.data(), sizeof (float), out.packetSize, f) != out.packetSize
                || std::fread (p.refSide.data(), sizeof (float), out.packetSize, f) != out.packetSize)
            {
                out.truncated = true;
                break;
            }
            p.refPresent = present != 0;
            out.packets.push_back (std::move (p));
        }
        else if (tag == 'D')
        {
            if (std::fread (&out.drops, sizeof (out.drops), 1, f) != 1)
            {
                out.truncated = true;
                break;
            }
        }
        else
        {
            std::fclose (f);
            error = path + ": unknown record";
            return false;
        }
    }
    std::fclose (f);
    return true;
}
} // namespace sane::testhooks
