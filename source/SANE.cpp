#include "SANE.h"
#include "IPlug_include_in_plug_src.h"

#include "dsp/safety/OutputGuard.h"

#if IPLUG_EDITOR
#include "IControls.h"
#include "ui/GLSupport.h"
#include "ui/PhaseControl.h"
#include "ui/SpectrumControls.h"
#include "ui/TransientControls.h"
#endif

SANE::SANE(const InstanceInfo& info)
: iplug::Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  GetParam(kParamDeltaMode)->InitEnum("Delta view", kDeltaModeLevel, {"Level", "Residual"});
  GetParam(kParamView)->InitEnum("View", kViewSpectrum, {"Spectrum", "Phase", "Transients"});

#if IPLUG_DSP
  SetChannelLabel(ERoute::kInput, 0, "Stems L");
  SetChannelLabel(ERoute::kInput, 1, "Stems R");
  SetChannelLabel(ERoute::kInput, 2, "Reference L");
  SetChannelLabel(ERoute::kInput, 3, "Reference R");
#endif

#if IPLUG_EDITOR
  mMakeGraphicsFunc = [&]() -> IGraphics* {
    // Without OpenGL 2.0 the editor would crash the host, so run without it.
    if (!sane::ui::hasOpenGL2())
    {
      DBGMSG("SANE: OpenGL 2.0 is not available; the editor is disabled.\n");
      return nullptr;
    }
    return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS, 1.);
  };

  mLayoutFunc = [&](IGraphics* pGraphics) {
    using namespace sane::ui;

    pGraphics->AttachPanelBackground(toIColor(palette::background));
    pGraphics->LoadFont("Roboto-Regular", ROBOTO_FN);

    const IRECT bounds = pGraphics->GetBounds().GetPadded(-12.f);
    const IRECT header = bounds.GetFromTop(36.f);
    const IRECT body = bounds.GetReducedFromTop(44.f);
    const IRECT history = body.GetFromBottom(150.f);
    const IRECT overlay = body.GetReducedFromBottom(160.f);

    pGraphics->AttachControl(new ITextControl(header.GetFromLeft(70.f), "SANE",
                                              IText(22.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Near)));

    const IVStyle tabStyle = DEFAULT_STYLE.WithShowLabel(false)
                               .WithDrawShadows(false)
                               .WithRoundness(0.3f)
                               .WithValueText(IText(14.f, COLOR_WHITE, "Roboto-Regular"))
                               .WithColor(kBG, toIColor(palette::historyNeutral))
                               .WithColor(kFG, toIColor(palette::historyNeutral))
                               .WithColor(kPR, IColor(255, 90, 90, 100))
                               .WithColor(kFR, IColor(0, 0, 0, 0));
    pGraphics->AttachControl(new IVTabSwitchControl(header.GetReducedFromLeft(80.f).GetFromLeft(330.f).GetCentredInside(330.f, 28.f),
                                                    kParamView, {"Spectrum", "Phase", "Transients"}, "", tabStyle));
    pGraphics->AttachControl(new IVTabSwitchControl(header.GetFromRight(220.f).GetCentredInside(220.f, 28.f), kParamDeltaMode,
                                                    {"Level", "Residual"}, "", tabStyle),
                             kCtrlTagDeltaModeSwitch);

    // The views share the main area and the strip below it; UpdateViewVisibility shows one set.
    pGraphics->AttachControl(new SpectrumOverlayControl(overlay, kParamDeltaMode), kCtrlTagOverlay);
    pGraphics->AttachControl(new PhaseControl(overlay), kCtrlTagPhase);
    pGraphics->AttachControl(new TransientControl(overlay), kCtrlTagTransient);
    pGraphics->AttachControl(new DeltaHistoryControl(history, kParamDeltaMode), kCtrlTagHistory);
    pGraphics->AttachControl(new TransientHistoryControl(history), kCtrlTagTransientHistory);

    UpdateViewVisibility();
  };
#endif
}

#if IPLUG_EDITOR
void SANE::OnParamChangeUI(int paramIdx, EParamSource source)
{
  if (paramIdx == kParamView)
    UpdateViewVisibility();
}

void SANE::UpdateViewVisibility()
{
  IGraphics* pGraphics = GetUI();
  if (pGraphics == nullptr || pGraphics->GetControlWithTag(kCtrlTagOverlay) == nullptr)
    return; // editor closed or not laid out yet

  const int view = GetParam(kParamView)->Int();
  pGraphics->GetControlWithTag(kCtrlTagOverlay)->Hide(view != kViewSpectrum);
  pGraphics->GetControlWithTag(kCtrlTagPhase)->Hide(view != kViewPhase);
  pGraphics->GetControlWithTag(kCtrlTagTransient)->Hide(view != kViewTransients);
  pGraphics->GetControlWithTag(kCtrlTagDeltaModeSwitch)->Hide(view != kViewSpectrum);
  pGraphics->GetControlWithTag(kCtrlTagTransientHistory)->Hide(view != kViewTransients);

  IControl* history = pGraphics->GetControlWithTag(kCtrlTagHistory);
  history->Hide(view == kViewTransients);
  if (auto* deltaHistory = dynamic_cast<sane::ui::DeltaHistoryControl*>(history))
    deltaHistory->SetPhaseMode(view == kViewPhase);
}
#endif

#if IPLUG_DSP
void SANE::GetBusName(ERoute direction, int busIdx, int nBuses, WDL_String& str) const
{
  if (direction == ERoute::kInput)
    str.Set(busIdx == 0 ? "Stems" : "Reference");
  else
    str.Set("Output");
}

void SANE::OnReset()
{
  mPendingCount = 0;
  mAnalysisSampleRate.store(GetSampleRate(), std::memory_order_relaxed);
  mAnalysisGeneration.fetch_add(1, std::memory_order_release);
}

void SANE::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  // Analysis tap: mid (mono) of each input, read before the outputs are written in case
  // the host processes in place. The reference (sidechain) bus starts after the largest
  // possible main bus, so a mono main input leaves channel 1 unconnected.
  const int refOffset = MaxNChannelsForBus(ERoute::kInput, 0);
  const int maxIn = MaxNChannels(ERoute::kInput);

  int stemsChans[2] = {-1, -1}, nStems = 0;
  int refChans[2] = {-1, -1}, nRef = 0;
  for (int c = 0; c < maxIn; c++)
  {
    if (!IsChannelConnected(ERoute::kInput, c))
      continue;
    if (c < refOffset && nStems < 2)
      stemsChans[nStems++] = c;
    else if (c >= refOffset && nRef < 2)
      refChans[nRef++] = c;
  }
  const bool refPresent = nRef > 0;
  const float stemsScale = nStems > 0 ? 1.f / static_cast<float>(nStems) : 0.f;
  const float refScale = nRef > 0 ? 1.f / static_cast<float>(nRef) : 0.f;

  for (int s = 0; s < nFrames; s++)
  {
    float stems = 0.f, ref = 0.f;
    for (int i = 0; i < nStems; i++)
      stems += static_cast<float>(inputs[stemsChans[i]][s]);
    for (int i = 0; i < nRef; i++)
      ref += static_cast<float>(inputs[refChans[i]][s]);

    mPendingPacket.stems[mPendingCount] = stems * stemsScale;
    mPendingPacket.ref[mPendingCount] = ref * refScale;
    if (++mPendingCount == AnalysisPacket::kSize)
    {
      mPendingPacket.refPresent = refPresent;
      mAnalysisQueue.Push(mPendingPacket); // dropped if the UI side has fallen behind
      mPendingCount = 0;
    }
  }

  // Pass the stem sum through unchanged.
  const int nOutChans = NOutChansConnected();
  for (int c = 0; c < nOutChans; c++)
  {
    for (int s = 0; s < nFrames; s++)
      outputs[c][s] = inputs[c][s];

    // Never send NaN/Inf or overs to the speakers.
    sane::safety::guardSamples(outputs[c], static_cast<std::size_t>(nFrames));
  }
}

void SANE::OnIdle()
{
  const int generation = mAnalysisGeneration.load(std::memory_order_acquire);
  if (generation != mAnalyzerGeneration)
  {
    mAnalyzerGeneration = generation;
    const double sampleRate = mAnalysisSampleRate.load(std::memory_order_relaxed);
    mAnalyzer.prepare(sampleRate);
    mTransients.prepare(sampleRate);
  }

  AnalysisPacket packet;

#if IPLUG_EDITOR
  if (GetUI() == nullptr)
#endif
  {
    // No editor to draw into: keep the queue drained, skip the analysis.
    while (mAnalysisQueue.Pop(packet)) {}
    return;
  }

#if IPLUG_EDITOR
  sane::analysis::DisplayFrame latest;
  bool haveFrame = false;
  sane::ui::TransientChunk chunk;
  bool refPresent = true;

  const auto sendChunk = [&] {
    if (chunk.numBlocks == 0 && chunk.numOnsets == 0)
      return;
    chunk.blockSeconds = static_cast<float>(mTransients.blockSeconds());
    chunk.refPresent = refPresent;
    SendControlMsgFromDelegate(kCtrlTagTransient, sane::ui::kMsgTagTransientChunk, sizeof(chunk), &chunk);
    SendControlMsgFromDelegate(kCtrlTagTransientHistory, sane::ui::kMsgTagTransientChunk, sizeof(chunk), &chunk);
    chunk.numBlocks = 0;
    chunk.numOnsets = 0;
  };

  while (mAnalysisQueue.Pop(packet))
  {
    refPresent = packet.refPresent;
    mAnalyzer.push(packet.stems, packet.ref, AnalysisPacket::kSize, [&](const sane::analysis::DisplayFrame& frame) {
      latest = frame;
      latest.refPresent = packet.refPresent;
      haveFrame = true;
      // The history strip draws one column per frame, so it gets every one.
      SendControlMsgFromDelegate(kCtrlTagHistory, sane::ui::kMsgTagDisplayFrame, sizeof(latest), &latest);
    });

    mTransients.push(
      packet.stems, packet.ref, AnalysisPacket::kSize,
      [&](const sane::analysis::EnvelopeBlock& b) {
        if (chunk.numBlocks == sane::ui::TransientChunk::kMaxBlocks)
          sendChunk();
        if (chunk.numBlocks == 0)
          chunk.firstBlock = b.index;
        chunk.stemsDb[chunk.numBlocks] = b.stemsDb;
        chunk.refDb[chunk.numBlocks] = b.refDb;
        chunk.numBlocks++;
      },
      [&](const sane::analysis::OnsetEvent& e) {
        if (chunk.numOnsets == sane::ui::TransientChunk::kMaxOnsets)
          sendChunk();
        chunk.onsets[chunk.numOnsets++] = e;
      });
  }
  sendChunk();

  // The overlay and phase view only show the present moment.
  if (haveFrame)
  {
    SendControlMsgFromDelegate(kCtrlTagOverlay, sane::ui::kMsgTagDisplayFrame, sizeof(latest), &latest);
    SendControlMsgFromDelegate(kCtrlTagPhase, sane::ui::kMsgTagDisplayFrame, sizeof(latest), &latest);
  }
#endif
}
#endif
