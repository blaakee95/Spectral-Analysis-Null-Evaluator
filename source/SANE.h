#pragma once

#include "IPlug_include_in_plug_hdr.h"

#if IPLUG_DSP
#include "IPlugQueue.h"
#include "dsp/analysis/SpectrumAnalyzer.h"
#include "dsp/analysis/TransientAnalyzer.h"

#include <atomic>
#endif

const int kNumPresets = 1;

enum EParams
{
  kParamDeltaMode = 0, // what the delta views show: 0 = level difference, 1 = null residual
  kParamView,          // which view the editor shows (EView)
  kNumParams
};

enum EDeltaMode
{
  kDeltaModeLevel = 0,
  kDeltaModeResidual,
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
  kNumCtrlTags
};

using namespace iplug;
using namespace igraphics;

/** SANE: Spectral Analysis Null Effector.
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

private:
  /** Mono (mid) blocks of both inputs, sample-aligned, sent from the audio thread to OnIdle. */
  struct AnalysisPacket
  {
    static constexpr int kSize = 256;
    float stems[kSize];
    float ref[kSize];
    bool refPresent;
  };

  // Audio thread -> main thread. Packets are dropped (never waited on) if the queue is full.
  IPlugQueue<AnalysisPacket> mAnalysisQueue{512};
  AnalysisPacket mPendingPacket{};
  int mPendingCount = 0;

  // Set by OnReset; OnIdle re-prepares the analyzer when the generation changes.
  std::atomic<double> mAnalysisSampleRate{0.0};
  std::atomic<int> mAnalysisGeneration{0};

  // Main thread only.
  sane::analysis::SpectrumAnalyzer mAnalyzer;
  sane::analysis::TransientAnalyzer mTransients;
  int mAnalyzerGeneration = -1;
#endif
};
