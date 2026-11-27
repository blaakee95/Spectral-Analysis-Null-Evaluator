#include "FrameDump.h"

#include "dsp/analysis/InputTap.h"
#include "dsp/analysis/SpectrumAnalyzer.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>

namespace sane::tools
{
std::vector<float> tapMid (const AudioFile& audio)
{
    const int numChannels = static_cast<int> (std::min<std::size_t> (audio.channels.size(), 2));
    analysis::TapChannels channels;
    for (int c = 0; c < numChannels; ++c)
        channels.stems[channels.numStems++] = c;
    const float* inputs[2] = { numChannels > 0 ? audio.channels[0].data() : nullptr, numChannels > 1 ? audio.channels[1].data() : nullptr };
    std::vector<float> mid (audio.numFrames()), unused (audio.numFrames());
    analysis::downmixTap (inputs, channels, 0, static_cast<int> (audio.numFrames()), mid.data(), unused.data());
    return mid;
}

bool writeFrameDump (const std::filesystem::path& path, const AudioFile& stems, const AudioFile& reference, std::string& error)
{
    if (stems.sampleRate != reference.sampleRate)
    {
        error = "the files have different sample rates";
        return false;
    }
    auto s = tapMid (stems), r = tapMid (reference);
    const std::size_t n = std::max (s.size(), r.size());
    s.resize (n, 0.0f);
    r.resize (n, 0.0f);

    analysis::SpectrumAnalyzer analyzer;
    analyzer.prepare (stems.sampleRate);
    std::vector<analysis::DisplayFrame> frames;
    analyzer.push (s.data(), r.data(), n, [&] (const analysis::DisplayFrame& f) { frames.push_back (f); });

    std::unique_ptr<std::FILE, int (*) (std::FILE*)> file (std::fopen (path.string().c_str(), "wb"), &std::fclose);
    if (! file)
    {
        error = "cannot write " + path.string();
        return false;
    }
    const auto put = [&] (const void* p, std::size_t size) { std::fwrite (p, 1, size, file.get()); };
    put ("SANEFRM2", 8);
    const std::uint32_t header[4] = { static_cast<std::uint32_t> (frames.size()), static_cast<std::uint32_t> (analysis::kSpectrumPoints),
                                      static_cast<std::uint32_t> (analyzer.fftSize()), static_cast<std::uint32_t> (analyzer.hopSize()) };
    put (header, sizeof (header));
    const double rate = analyzer.sampleRate();
    put (&rate, sizeof (rate));
    for (const auto& f : frames)
    {
        for (const auto* a : { &f.stemsDb, &f.refDb, &f.residualDb, &f.phaseDeg, &f.coherence, &f.fitDb })
            put (a->data(), a->size() * sizeof (float));
        const std::int32_t lag = f.lagSamples;
        put (&lag, sizeof (lag));
        put (&f.correlation, sizeof (f.correlation));
    }
    if (std::ferror (file.get()))
    {
        error = "write failed: " + path.string();
        return false;
    }
    return true;
}
} // namespace sane::tools
