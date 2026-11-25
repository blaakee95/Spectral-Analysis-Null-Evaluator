#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sane::tools
{
/** Decoded audio: one vector of samples per channel, in [-1, 1] for integer formats. */
struct AudioFile
{
    double sampleRate = 0.0;
    std::vector<std::vector<float>> channels;

    std::size_t numFrames() const noexcept { return channels.empty() ? 0 : channels.front().size(); }
};

enum class WavFormat
{
    Pcm16,
    Pcm24,
    Float32
};

/** Reads a RIFF/WAVE file: PCM 16/24/32-bit, IEEE float 32/64-bit, plain or WAVE_FORMAT_EXTENSIBLE.
    Unknown chunks are skipped. On failure returns nullopt and sets `error`. */
std::optional<AudioFile> readWav (const std::filesystem::path& path, std::string& error);

/** Writes `audio` as a WAVE file. Integer formats are clipped to [-1, 1]. Returns false and sets `error` on failure. */
bool writeWav (const std::filesystem::path& path, const AudioFile& audio, WavFormat format, std::string& error);
} // namespace sane::tools
