#include "WavFile.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>

namespace sane::tools
{
namespace
{
constexpr std::uint16_t kFormatPcm = 1;
constexpr std::uint16_t kFormatFloat = 3;
constexpr std::uint16_t kFormatExtensible = 0xFFFE;

std::uint16_t readU16 (const unsigned char* p) { return static_cast<std::uint16_t> (p[0] | (p[1] << 8)); }
std::uint32_t readU32 (const unsigned char* p)
{
    return static_cast<std::uint32_t> (p[0]) | (static_cast<std::uint32_t> (p[1]) << 8) | (static_cast<std::uint32_t> (p[2]) << 16)
         | (static_cast<std::uint32_t> (p[3]) << 24);
}

void putU16 (std::vector<unsigned char>& out, std::uint16_t v)
{
    out.push_back (static_cast<unsigned char> (v & 0xFF));
    out.push_back (static_cast<unsigned char> (v >> 8));
}
void putU32 (std::vector<unsigned char>& out, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        out.push_back (static_cast<unsigned char> ((v >> (8 * i)) & 0xFF));
}
void putTag (std::vector<unsigned char>& out, const char* tag) { out.insert (out.end(), tag, tag + 4); }
} // namespace

std::optional<AudioFile> readWav (const std::filesystem::path& path, std::string& error)
{
    std::ifstream in (path, std::ios::binary);
    if (! in)
    {
        error = "cannot open " + path.string();
        return std::nullopt;
    }
    const std::vector<unsigned char> bytes ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());

    if (bytes.size() < 12 || std::memcmp (bytes.data(), "RIFF", 4) != 0 || std::memcmp (bytes.data() + 8, "WAVE", 4) != 0)
    {
        error = path.string() + " is not a RIFF/WAVE file";
        return std::nullopt;
    }

    std::uint16_t format = 0, numChannels = 0, bits = 0;
    std::uint32_t sampleRate = 0;
    const unsigned char* data = nullptr;
    std::size_t dataSize = 0;

    std::size_t pos = 12;
    while (pos + 8 <= bytes.size())
    {
        const unsigned char* chunk = bytes.data() + pos;
        const std::size_t size = readU32 (chunk + 4);
        const std::size_t available = std::min (size, bytes.size() - pos - 8);

        if (std::memcmp (chunk, "fmt ", 4) == 0 && available >= 16)
        {
            format = readU16 (chunk + 8);
            numChannels = readU16 (chunk + 10);
            sampleRate = readU32 (chunk + 12);
            bits = readU16 (chunk + 22);
            if (format == kFormatExtensible && available >= 26)
                format = readU16 (chunk + 8 + 24); // first two bytes of the SubFormat GUID
        }
        else if (std::memcmp (chunk, "data", 4) == 0)
        {
            data = chunk + 8;
            dataSize = available; // tolerate a truncated or 0xFFFFFFFF-sized data chunk
        }

        pos += 8 + size + (size & 1);
    }

    if (numChannels == 0 || sampleRate == 0 || data == nullptr)
    {
        error = path.string() + ": missing fmt or data chunk";
        return std::nullopt;
    }

    const bool isPcm = format == kFormatPcm && (bits == 16 || bits == 24 || bits == 32);
    const bool isFloat = format == kFormatFloat && (bits == 32 || bits == 64);
    if (! isPcm && ! isFloat)
    {
        error = path.string() + ": unsupported format " + std::to_string (format) + " / " + std::to_string (bits) + "-bit";
        return std::nullopt;
    }

    const std::size_t bytesPerSample = bits / 8;
    const std::size_t frameBytes = bytesPerSample * numChannels;
    const std::size_t frames = dataSize / frameBytes;

    AudioFile audio;
    audio.sampleRate = sampleRate;
    audio.channels.assign (numChannels, std::vector<float> (frames));

    for (std::size_t f = 0; f < frames; ++f)
    {
        for (std::size_t c = 0; c < numChannels; ++c)
        {
            const unsigned char* p = data + f * frameBytes + c * bytesPerSample;
            float v = 0.0f;
            if (isFloat && bits == 32)
            {
                std::uint32_t u = readU32 (p);
                std::memcpy (&v, &u, 4);
            }
            else if (isFloat)
            {
                const std::uint64_t u = static_cast<std::uint64_t> (readU32 (p)) | (static_cast<std::uint64_t> (readU32 (p + 4)) << 32);
                double d;
                std::memcpy (&d, &u, 8);
                v = static_cast<float> (d);
            }
            else if (bits == 16)
            {
                v = static_cast<float> (static_cast<std::int16_t> (readU16 (p))) / 32768.0f;
            }
            else if (bits == 24)
            {
                std::int32_t s = static_cast<std::int32_t> (static_cast<std::uint32_t> (p[0]) << 8 | static_cast<std::uint32_t> (p[1]) << 16
                                                            | static_cast<std::uint32_t> (p[2]) << 24)
                               >> 8;
                v = static_cast<float> (s) / 8388608.0f;
            }
            else
            {
                v = static_cast<float> (static_cast<double> (static_cast<std::int32_t> (readU32 (p))) / 2147483648.0);
            }
            audio.channels[c][f] = v;
        }
    }
    return audio;
}

bool writeWav (const std::filesystem::path& path, const AudioFile& audio, WavFormat format, std::string& error)
{
    const auto numChannels = static_cast<std::uint16_t> (audio.channels.size());
    const std::size_t frames = audio.numFrames();
    const std::uint16_t bits = format == WavFormat::Pcm16 ? 16 : format == WavFormat::Pcm24 ? 24 : 32;
    const std::uint16_t bytesPerSample = bits / 8;
    const auto dataSize = static_cast<std::uint32_t> (frames * numChannels * bytesPerSample);

    std::vector<unsigned char> out;
    out.reserve (44 + dataSize);
    putTag (out, "RIFF");
    putU32 (out, 36 + dataSize + (dataSize & 1));
    putTag (out, "WAVE");
    putTag (out, "fmt ");
    putU32 (out, 16);
    putU16 (out, format == WavFormat::Float32 ? kFormatFloat : kFormatPcm);
    putU16 (out, numChannels);
    putU32 (out, static_cast<std::uint32_t> (audio.sampleRate));
    putU32 (out, static_cast<std::uint32_t> (audio.sampleRate) * numChannels * bytesPerSample);
    putU16 (out, static_cast<std::uint16_t> (numChannels * bytesPerSample));
    putU16 (out, bits);
    putTag (out, "data");
    putU32 (out, dataSize);

    for (std::size_t f = 0; f < frames; ++f)
    {
        for (std::size_t c = 0; c < numChannels; ++c)
        {
            const float v = audio.channels[c][f];
            if (format == WavFormat::Float32)
            {
                std::uint32_t u;
                std::memcpy (&u, &v, 4);
                putU32 (out, u);
                continue;
            }
            const double clipped = std::clamp (static_cast<double> (v), -1.0, 1.0);
            if (format == WavFormat::Pcm16)
            {
                const auto s = static_cast<std::int32_t> (std::lround (std::clamp (clipped * 32768.0, -32768.0, 32767.0)));
                putU16 (out, static_cast<std::uint16_t> (s));
            }
            else
            {
                const auto s = static_cast<std::int32_t> (std::lround (std::clamp (clipped * 8388608.0, -8388608.0, 8388607.0)));
                const auto u = static_cast<std::uint32_t> (s);
                out.push_back (static_cast<unsigned char> (u & 0xFF));
                out.push_back (static_cast<unsigned char> ((u >> 8) & 0xFF));
                out.push_back (static_cast<unsigned char> ((u >> 16) & 0xFF));
            }
        }
    }
    if (dataSize & 1)
        out.push_back (0);

    std::ofstream file (path, std::ios::binary);
    if (! file.write (reinterpret_cast<const char*> (out.data()), static_cast<std::streamsize> (out.size())))
    {
        error = "cannot write " + path.string();
        return false;
    }
    return true;
}
} // namespace sane::tools
