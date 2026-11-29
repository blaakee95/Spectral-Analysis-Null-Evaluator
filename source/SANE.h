#pragma once

#include "IPlug_include_in_plug_hdr.h"

#if IPLUG_DSP
#include "IPlugQueue.h"
#include "dsp/analysis/Capture.h"
#include "dsp/analysis/CapturePlayer.h"
#include "dsp/analysis/NullSummary.h"
#include "dsp/analysis/SpectrumAnalyzer.h"
#include "dsp/analysis/TransientAnalyzer.h"
#ifdef SANE_TEST_HOOKS
#include "testhooks/TapDump.h"
#endif

#include <atomic>
#include <chrono>
#include <cstdint>
#include <future>
#include <memory>
#endif

const int kNumPresets = 1;

enum EParams
{
  kParamDeltaMode = 0, // what the Spectrum view and its history show (EDeltaMode)
  kParamView,          // which view the editor shows (EView)
  kParamStereo,        // which part of the stereo signals is analysed (EStereo)
  kNumParams
};

enum EStereo
{
  kStereoMid = 0, // (L + R) / 2
  kStereoSide,    // (L - R) / 2
  kNumStereo
};

enum EDeltaMode
{
  kDeltaModeLevel = 0,
  kDeltaModeResidual,
  kDeltaModeFit, // stem fit: whether the stems hold all of their own sound in the reference, and nothing else
  kNumDeltaModes
};

enum EView
{
  kViewSpectrum = 0,
  kViewPhase,
  kViewTransients,
  kNumViews
};

enum ECtrlTags
{
  kCtrlTagOverlay = 0,
  kCtrlTagHistory,
  kCtrlTagPhase,
  kCtrlTagTransient,
  kCtrlTagTransientHistory,
  kCtrlTagDeltaModeSwitch,
  kCtrlTagCaptureBar,
  kCtrlTagSummary,
  kNumCtrlTags
};

using namespace iplug;
using namespace igraphics;

/** SANE: Spectral Analysis Null Evaluator.
    Main input  = summed stems (insert SANE on the stem group bus).
    Sidechain   = reference master/main mix.
    Passes the main input through unchanged, behind an output safety guard, and shows the
    spectra of both inputs and their difference. */
class SANE final : public Plugin
{
public:
  SANE(const InstanceInfo& info);

#if IPLUG_DSP
  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;
  void OnReset() override;
  void OnIdle() override;
  void GetBusName(ERoute direction, int busIdx, int nBuses, WDL_String& str) const override;
#endif

#if IPLUG_EDITOR
  void OnParamChangeUI(int paramIdx, EParamSource source) override;

private:
  /** Shows the controls for the selected view (kParamView) and hides the rest. */
  void UpdateViewVisibility();
#endif

#if IPLUG_DSP
  // Capture: freeze the last CaptureRing::kSeconds into a snapshot and step through it.
  // Two modes, switched only by the user: Live shows live analysis, Snapshot shows the latest
  // snapshot. The host's transport never changes either. Main thread only.
  // The transport itself (cursor, play/pause, speed, zoom, selected hit) is mPlayer; these apply the
  // user's actions to it and redraw.
  void CaptureNow();            // takes a new snapshot (analysed on a worker thread), then shows it; refused while one is held
  void SetSnapshotMode(bool on); // Live <-> Snapshot; the snapshot is kept either way
  void DiscardSnapshot();        // Trash, and a sample-rate change (its positions no longer match); goes Live
  bool CaptureHasAudio() const;  // Capture has something to do: audio recorded, or a failed recording to retry
  void TogglePlay();
  void CycleSpeed();
  void StepHit(int hits);            // signed: -1 previous, +1 next; more steps that many hits
  void StepFrame(int frames);        // signed: spectrum frames back (-) or forward (+)
  void SeekCapture(long long sample);
  void ZoomCapture(int direction);   // +1 wider, -1 narrower
  /** Sends the capture state (or live) to every view and the capture bar. */
  void UpdateCaptureViews();

  // OnIdle's steps, in order (see .dev/docs/architecture.md, "Live data flow").
  void ApplyPendingReset();    // re-prepare after OnReset: the analyzers, and on a new sample rate the ring and summary
  void FollowStereoParam();    // switch the live analysis to kParamStereo's part
  void AnalyseQueuedPackets(); // editor open: record and analyse every queued packet, and send the results to the views
  void AdvancePlayback();      // editor open: move a playing snapshot on, or refresh the live readouts
#endif

#if IPLUG_DSP

private:
  /** Mid and side blocks of both inputs, sample-aligned, sent from the audio thread to OnIdle. */
  struct AnalysisPacket
  {
    static constexpr int kSize = 256;
    float stems[kSize]; // mids
    float ref[kSize];
    float stemsSide[kSize];
    float refSide[kSize];
    bool refPresent;
    double songSamplePos;        // song position of stems[0]; < 0 when the transport is stopped or unknown
    std::uint32_t droppedBefore; // packets dropped just before this one (the analysed audio skips here)

    const float* stemsPart(bool side) const { return side ? stemsSide : stems; }
    const float* refPart(bool side) const { return side ? refSide : ref; }
  };

  // Audio thread -> main thread. Packets are dropped (never waited on) if the queue is full; the
  // audio thread counts them, so a gap in the analysed audio is never silent.
  IPlugQueue<AnalysisPacket> mAnalysisQueue{512};
  std::atomic<std::uint32_t> mDroppedPackets{0}; // total, for the test hook
  std::uint32_t mDropsSincePush = 0;              // audio thread only: drops since the last queued packet
#ifdef SANE_TEST_HOOKS
  // Test hook (main thread): every packet the analysis receives, when SANE_TAP_DUMP names a file.
  sane::testhooks::TapDumpWriter mTapDump;
#endif
  AnalysisPacket mPendingPacket{};
  int mPendingCount = 0;

  // Set by OnReset; OnIdle re-prepares the analyzer when the generation changes.
  std::atomic<double> mAnalysisSampleRate{0.0};
  std::atomic<int> mAnalysisGeneration{0};

  // Main thread only.
  sane::analysis::SpectrumAnalyzer mAnalyzer;
  sane::analysis::TransientAnalyzer mTransients;
  int mAnalyzerGeneration = -1;
  sane::analysis::StereoPart mAnalysedPart = sane::analysis::StereoPart::Mid; // what the live analysis is fed (kParamStereo)
  bool AnalysingSide() const { return mAnalysedPart == sane::analysis::StereoPart::Side; }
  /** Switches the live analysis, the summary and the snapshot shown to `part`. */
  void SwitchStereoPart(sane::analysis::StereoPart part);

  // Summary readout (main thread only). Like the capture ring, it keeps running with the editor closed.
  sane::analysis::NullSummaryWindow mSummary;
  int mLastLagSamples = 0;       // from the latest spectrum frame
  float mLastCorrelation = 0.f;
  bool mLastRefPresent = true;   // from the latest packet

  // Dropped packets, for the capture bar's notice (main thread only).
  double mRecentSkippedSeconds = 0.0; // audio skipped since the notice appeared
  std::chrono::steady_clock::time_point mLastDrop{};
  static constexpr double kDropNoticeSeconds = 10.0; // how long the notice stays after the last drop
  /** Sends the live summary to the readout. */
  void SendSummary();
  /** Records one packet: into the capture ring and the summary (always), and the tap dump (test hooks). */
  void RecordPacket(const AnalysisPacket& pk);

  // Capture (main thread only). The ring always records, even with the editor closed.
  sane::analysis::CaptureRing mCaptureRing;
  /** A snapshot analysed both ways: its mid and side analyses share the snapshot's audio. */
  struct CapturePair
  {
    std::shared_ptr<const sane::analysis::CaptureAnalysis> mid, side;

    const std::shared_ptr<const sane::analysis::CaptureAnalysis>& get(sane::analysis::StereoPart part) const
    {
      return part == sane::analysis::StereoPart::Side ? side : mid;
    }
  };
  CapturePair mCapturePair;              // the latest snapshot, kept in either mode
  sane::analysis::CapturePlayer mPlayer; // the transport, showing mCapturePair's mAnalysedPart
  int mLiveBarTicks = 0; // throttles the capture bar's buffered-seconds refresh while live
  // Analysis in progress. A std::async future waits for its thread when destroyed, so closing the
  // plugin mid-analysis waits for it to finish (a few hundred ms in Release).
  std::future<CapturePair> mPendingCapture;
  bool mShowWhenReady = false;         // switch to Snapshot when the analysis finishes (unless the user went Live)
  bool mDiscardPendingCapture = false; // the sample rate changed while it was running
  void PollPendingCapture();
  /** A capture couldn't be taken or analysed (out of memory, or no thread): say so on the capture bar. */
  void CaptureFailed();
  bool mCaptureFailed = false; // shown on the capture bar for kDropNoticeSeconds after mCaptureFailedAt
  std::chrono::steady_clock::time_point mCaptureFailedAt{};
  std::chrono::steady_clock::time_point mLastIdle = std::chrono::steady_clock::now();
#endif
};
