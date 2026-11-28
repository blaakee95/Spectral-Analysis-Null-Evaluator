#pragma once

#include "dsp/analysis/InputTap.h"
#include "dsp/analysis/NullSummary.h"
#include "dsp/analysis/SpectrumAnalyzer.h"
#include "dsp/analysis/TransientAnalyzer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace sane::analysis
{
/** Fixed packet size the capture ring is fed in (matches SANE's audio-thread packets). */
inline constexpr std::size_t kCapturePacketSize = 256;

/** Per-packet metadata kept alongside captured audio. */
struct CapturePacketInfo
{
    double songSamplePos = -1.0; ///< DAW song position of the packet's first sample; < 0 when the transport was stopped or unknown
    bool refPresent = true;
    std::uint32_t droppedBefore = 0; ///< packets dropped (never analysed) just before this one: the audio has a gap here
};

/** A place where a snapshot's audio skips: packets were dropped before they reached the analysis. */
struct CaptureGap
{
    long long sample = 0;             ///< sample index in the snapshot where the audio resumes
    std::uint32_t droppedPackets = 0; ///< packets missing just before it (each kCapturePacketSize samples)
};

/** A frozen copy of the capture ring, oldest sample first. */
struct CaptureSnapshot
{
    double sampleRate = 0.0;
    std::vector<float> stems, ref;            ///< mid signals, equal length (a multiple of kCapturePacketSize)
    std::vector<float> stemsSide, refSide;    ///< side signals, the same length
    std::vector<CapturePacketInfo> packets;   ///< one per kCapturePacketSize samples

    std::size_t numSamples() const noexcept { return stems.size(); }
};

/** Rolling buffer of the last kSeconds of both inputs' mid and side, always recording, so a capture
    can be frozen after the fact and read either way. Fed whole packets on the main thread.
    prepare() allocates; push doesn't. */
class CaptureRing
{
public:
    static constexpr double kSeconds = 30.0;

    /** Allocates for `seconds` at `sampleRate` (rounded up to whole packets) and clears. The old
        buffers are freed first, so the two never need to fit in memory together. If the allocation
        fails, the exception propagates and the ring is left empty and consistent at the new rate:
        capacity() 0, push() a no-op, snapshot() empty. prepare() can then be retried. */
    void prepare (double sampleRate, double seconds = kSeconds);
    void reset() noexcept;

    /** Appends one packet of kCapturePacketSize samples of each signal. */
    void push (const float* stems, const float* ref, const float* stemsSide, const float* refSide, const CapturePacketInfo& info) noexcept;

    /** Appends a packet with no side signal (mono content). */
    void push (const float* stems, const float* ref, const CapturePacketInfo& info) noexcept;

    std::size_t capacity() const noexcept { return bufs[0].size(); }
    std::size_t size() const noexcept { return filledPackets * kCapturePacketSize; }
    double sampleRate() const noexcept { return fs; }

    /** Copies the buffered audio out, oldest first. Allocates. */
    CaptureSnapshot snapshot() const;

private:
    double fs = 0.0;
    /** The four recorded signals, in this order: stems mid, reference mid, stems side, reference side. */
    static constexpr std::size_t kSignals = 4;
    std::array<std::vector<float>, kSignals> bufs;
    std::vector<CapturePacketInfo> infoBuf;
    std::size_t nextPacket = 0, filledPackets = 0;
};

/** Deterministic analysis of one part (mid or side) of a snapshot: every spectrum frame, every 1 ms
    envelope block and every onset, computed in one pass with the same analyzers as the live views.
    The same snapshot always gives bit-identical results. Positions are sample indices into the
    snapshot. A snapshot can be shared by its mid and side analyses. */
class CaptureAnalysis
{
public:
    CaptureAnalysis (std::shared_ptr<const CaptureSnapshot> snapshot, StereoPart part);
    explicit CaptureAnalysis (CaptureSnapshot snapshot, StereoPart part = StereoPart::Mid);

    double sampleRate() const noexcept { return snap->sampleRate; }
    std::size_t numSamples() const noexcept { return snap->numSamples(); }
    double seconds() const noexcept { return snap->sampleRate > 0.0 ? static_cast<double> (numSamples()) / snap->sampleRate : 0.0; }
    const CaptureSnapshot& snapshot() const noexcept { return *snap; }
    StereoPart part() const noexcept { return analysedPart; }

    const std::vector<DisplayFrame>& frames() const noexcept { return frameList; }
    const std::vector<EnvelopeBlock>& blocks() const noexcept { return blockList; }
    const std::vector<OnsetEvent>& onsets() const noexcept { return onsetList; }

    /** Broadband null summary over the whole snapshot (packets without a reference and silence skipped). */
    const NullSummary& nullSummary() const noexcept { return summary; }

    /** Where the snapshot's audio skips because packets were dropped, in order. A gap before the first
        packet isn't listed: it lies before the snapshot. */
    const std::vector<CaptureGap>& gaps() const noexcept { return gapList; }

    /** Seconds of audio missing from the snapshot, over all its gaps. */
    double skippedSeconds() const noexcept;

    std::size_t hopSize() const noexcept { return hop; }
    std::size_t blockSize() const noexcept { return blockLen; }

    /** Sample at the centre of frame `index`'s analysis window (can be negative for the first frames). */
    long long frameCentre (std::size_t index) const noexcept;

    /** Index of the frame whose window centre is nearest `sample`, or -1 if there are no frames. */
    long long frameIndexAt (long long sample) const noexcept;

    /** The frame whose window centre is nearest `sample`, or nullptr if there are no frames. */
    const DisplayFrame* frameAt (long long sample) const noexcept;

    /** Whether the reference (sidechain) was connected when `sample` was recorded (true for an empty capture). */
    bool refPresentAt (long long sample) const noexcept;

    /** First sample of onset `index`. */
    long long onsetSample (std::size_t index) const noexcept;

    /** Nearest onset to `sample`, or -1 if there are none. */
    int onsetIndexAt (long long sample) const noexcept;

    /** First onset starting more than one block after `sample`, or -1. */
    int nextOnset (long long sample) const noexcept;

    /** Last onset starting more than one block before `sample`, or -1. */
    int prevOnset (long long sample) const noexcept;

    /** DAW song time (seconds) of `sample`, or nullopt where the transport was stopped or unknown. */
    std::optional<double> songTimeAt (long long sample) const noexcept;

private:
    std::shared_ptr<const CaptureSnapshot> snap;
    StereoPart analysedPart = StereoPart::Mid;
    std::vector<DisplayFrame> frameList;
    std::vector<EnvelopeBlock> blockList;
    std::vector<OnsetEvent> onsetList;
    NullSummary summary;
    std::vector<CaptureGap> gapList;
    std::size_t hop = 0, fftLen = 0, blockLen = 1;
};
} // namespace sane::analysis
