#pragma once

// The analysis tap: which of the plugin's input channels carry the stems and which the reference,
// and their mid (mono) signals for the analyzers. Runs on the audio thread, so it only copies and
// adds samples: no allocation, no locks. See .dev/docs/metrics.md and .dev/docs/verification-plan.md.

namespace sane::analysis
{
/** Input channels feeding the analysis: up to two each for the stems (main bus) and the reference (sidechain). */
struct TapChannels
{
    int stems[2] { -1, -1 };
    int numStems = 0;
    int ref[2] { -1, -1 };
    int numRef = 0;

    bool refPresent() const noexcept { return numRef > 0; }
};

/** Picks the connected channels. Input channels are numbered across both buses: the main bus first,
    then the sidechain, which starts at `refOffset` (the largest channel count the main bus can have,
    whether or not the host connects that many). Channels below `refOffset` are stems and the rest
    reference. The first two connected channels of each are used and the rest ignored.
    `isConnected (int channel)` says whether the host connected a channel. */
template <typename IsConnected>
TapChannels selectTapChannels (int numInputs, int refOffset, IsConnected&& isConnected)
{
    TapChannels t;
    for (int c = 0; c < numInputs; ++c)
    {
        if (! isConnected (c))
            continue;
        if (c < refOffset && t.numStems < 2)
            t.stems[t.numStems++] = c;
        else if (c >= refOffset && t.numRef < 2)
            t.ref[t.numRef++] = c;
    }
    return t;
}

/** Writes the mid (mean of the selected channels) of samples [start, start + n) of the stems and the
    reference to stemsOut[0..n) and refOut[0..n). A side with no channels writes zeros. Samples are
    converted to float before summing. */
template <typename Sample>
void downmixTap (const Sample* const* inputs, const TapChannels& channels, int start, int n, float* stemsOut, float* refOut) noexcept
{
    const float stemsScale = channels.numStems > 0 ? 1.0f / static_cast<float> (channels.numStems) : 0.0f;
    const float refScale = channels.numRef > 0 ? 1.0f / static_cast<float> (channels.numRef) : 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const int s = start + i;
        float stems = 0.0f, ref = 0.0f;
        for (int k = 0; k < channels.numStems; ++k)
            stems += static_cast<float> (inputs[channels.stems[k]][s]);
        for (int k = 0; k < channels.numRef; ++k)
            ref += static_cast<float> (inputs[channels.ref[k]][s]);
        stemsOut[i] = stems * stemsScale;
        refOut[i] = ref * refScale;
    }
}
} // namespace sane::analysis
