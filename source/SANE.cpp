#include "SANE.h"
#include "IPlug_include_in_plug_src.h"

#include "dsp/analysis/InputTap.h"
#include "dsp/safety/OutputGuard.h"

#if IPLUG_EDITOR
#include "IControls.h"
#include "ui/CaptureBarControl.h"
#include "ui/CaptureView.h"
#include "ui/GLSupport.h"
#include "ui/PhaseControl.h"
#include "ui/SpectrumControls.h"
#include "ui/SummaryControl.h"
#include "ui/TransientControls.h"
#endif

namespace
{
// Each enum parameter's values, for the parameter and for its tab switch, in the enum's order.
constexpr std::initializer_list<const char*> kDeltaModeLabels = {"Level", "Residual", "Fit"};
constexpr std::initializer_list<const char*> kViewLabels = {"Spectrum", "Phase", "Transients"};
constexpr std::initializer_list<const char*> kStereoLabels = {"Mid", "Side"};
static_assert(kDeltaModeLabels.size() == kNumDeltaModes && kViewLabels.size() == kNumViews && kStereoLabels.size() == kNumStereo);

#if IPLUG_EDITOR
static_assert(sane::ui::kNumDeltaViews == kNumDeltaModes, "the Spectrum views read kParamDeltaMode as a ui::DeltaView");

/** The controls that show a capture (ICaptureView). */
constexpr int kCaptureViewTags[] = {kCtrlTagOverlay, kCtrlTagPhase, kCtrlTagTransient, kCtrlTagHistory, kCtrlTagTransientHistory, kCtrlTagSummary};

template <typename F>
void forEachCaptureView(IGraphics& g, F&& f)
{
  for (int tag : kCaptureViewTags)
    if (auto* v = dynamic_cast<sane::ui::ICaptureView*>(g.GetControlWithTag(tag)))
      f(*v);
}
#endif
} // namespace

SANE::SANE(const InstanceInfo& info)
: iplug::Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  GetParam(kParamDeltaMode)->InitEnum("Delta view", kDeltaModeLevel, kDeltaModeLabels);
  GetParam(kParamView)->InitEnum("View", kViewSpectrum, kViewLabels);
  GetParam(kParamStereo)->InitEnum("Mid/Side", kStereoMid, kStereoLabels);

#if IPLUG_DSP
  SetChannelLabel(ERoute::kInput, 0, "Stems L");
  SetChannelLabel(ERoute::kInput, 1, "Stems R");
  SetChannelLabel(ERoute::kInput, 2, "Reference L");
  SetChannelLabel(ERoute::kInput, 3, "Reference R");
#ifdef SANE_TEST_HOOKS
  mTapDump.open(sane::testhooks::tapDumpPath(), AnalysisPacket::kSize); // does nothing unless SANE_TAP_DUMP is set
#endif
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
    pGraphics->EnableMouseOver(true); // the Spectrum view's hover readout
    pGraphics->LoadFont(kFont, ROBOTO_FN);

    const IRECT bounds = pGraphics->GetBounds().GetPadded(-12.f);
    const IRECT header = bounds.GetFromTop(36.f);
    const IRECT body = bounds.GetReducedFromTop(44.f);
    const IRECT summary = body.GetFromTop(20.f).GetReducedFromLeft(detail::kAxisGutter);
    const IRECT captureBar = body.GetFromBottom(40.f);
    const IRECT history = body.GetReducedFromBottom(48.f).GetFromBottom(130.f);
    const IRECT overlay = body.GetReducedFromBottom(48.f + 140.f).GetReducedFromTop(28.f);

    pGraphics->AttachControl(new ITextControl(header.GetFromLeft(70.f), "SANE",
                                              IText(22.f, toIColor(palette::gridLabel), kFont, EAlign::Near)));

    const IVStyle tabStyle = DEFAULT_STYLE.WithShowLabel(false)
                               .WithDrawShadows(false)
                               .WithRoundness(0.3f)
                               .WithValueText(IText(14.f, COLOR_WHITE, kFont))
                               .WithColor(kBG, toIColor(palette::historyNeutral))
                               .WithColor(kFG, toIColor(palette::historyNeutral))
                               .WithColor(kPR, IColor(255, 90, 90, 100))
                               .WithColor(kFR, IColor(0, 0, 0, 0));
    pGraphics->AttachControl(new IVTabSwitchControl(header.GetReducedFromLeft(80.f).GetFromLeft(330.f).GetCentredInside(330.f, 28.f),
                                                    kParamView, kViewLabels, "", tabStyle));
    pGraphics->AttachControl(new IVTabSwitchControl(header.GetReducedFromLeft(80.f + 330.f + 20.f).GetFromLeft(130.f).GetCentredInside(130.f, 28.f),
                                                    kParamStereo, kStereoLabels, "", tabStyle));
    // The views share the main area and the strip below it; UpdateViewVisibility shows one set.
    pGraphics->AttachControl(new SummaryControl(summary), kCtrlTagSummary);
    pGraphics->AttachControl(new SpectrumOverlayControl(overlay, kParamDeltaMode), kCtrlTagOverlay);
    pGraphics->AttachControl(new PhaseControl(overlay), kCtrlTagPhase);
    pGraphics->AttachControl(new TransientControl(overlay, [this](int d) { ZoomCapture(d); }, [this](long long s) { SeekCapture(s); }),
                             kCtrlTagTransient);
    pGraphics->AttachControl(new DeltaHistoryControl(history, kParamDeltaMode), kCtrlTagHistory);
    pGraphics->AttachControl(new TransientHistoryControl(history), kCtrlTagTransientHistory);

    // Level / Residual / Fit belongs to the Spectrum view, so it sits in that view's legend row, at the
    // right (attached after the overlay, so it's on top of it and takes the clicks).
    pGraphics->AttachControl(new IVTabSwitchControl(overlay.GetFromTop(18.f).GetReducedFromRight(4.f).GetFromRight(210.f), kParamDeltaMode,
                                                    kDeltaModeLabels, "",
                                                    tabStyle.WithValueText(IText(12.f, COLOR_WHITE, kFont))),
                             kCtrlTagDeltaModeSwitch);

    CaptureBarControl::Callbacks callbacks;
    callbacks.capture = [this] { CaptureNow(); };
    callbacks.setMode = [this](bool snapshot) { SetSnapshotMode(snapshot); };
    callbacks.playPause = [this] { TogglePlay(); };
    callbacks.speed = [this] { CycleSpeed(); };
    callbacks.prevHit = [this] { StepHit(-1); };
    callbacks.nextHit = [this] { StepHit(+1); };
    callbacks.seek = [this](long long sample) { SeekCapture(sample); };
    pGraphics->AttachControl(new CaptureBarControl(captureBar, std::move(callbacks)), kCtrlTagCaptureBar);

    UpdateViewVisibility();
    UpdateCaptureViews(); // an existing capture survives closing and reopening the editor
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
  // Analysis tap: mid and side of each input, read before the outputs are written in case
  // the host processes in place. The reference (sidechain) bus starts after the largest
  // possible main bus, so a mono main input leaves channel 1 unconnected.
  const auto channels = sane::analysis::selectTapChannels(MaxNChannels(ERoute::kInput), MaxNChannelsForBus(ERoute::kInput, 0),
                                                          [this](int c) { return IsChannelConnected(ERoute::kInput, c); });
  const double blockSongPos = GetTransportIsRunning() && GetSamplePos() >= 0.0 ? GetSamplePos() : -1.0;

  for (int s = 0; s < nFrames;)
  {
    if (mPendingCount == 0)
      mPendingPacket.songSamplePos = blockSongPos >= 0.0 ? blockSongPos + s : -1.0;

    const int n = std::min(nFrames - s, AnalysisPacket::kSize - mPendingCount);
    sane::analysis::midSideTap(inputs, channels, s, n, mPendingPacket.stems + mPendingCount, mPendingPacket.ref + mPendingCount,
                               mPendingPacket.stemsSide + mPendingCount, mPendingPacket.refSide + mPendingCount);
    mPendingCount += n;
    s += n;
    if (mPendingCount == AnalysisPacket::kSize)
    {
      mPendingPacket.refPresent = channels.refPresent();
      mPendingPacket.droppedBefore = mDropsSincePush;
      if (mAnalysisQueue.Push(mPendingPacket))
        mDropsSincePush = 0;
      else
      {
        // Dropped: the main thread has fallen behind. The next queued packet says how many are missing.
        mDropsSincePush++;
        mDroppedPackets.fetch_add(1, std::memory_order_relaxed);
      }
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
    // Hosts also reset plugins when the transport stops or starts. Only a real sample-rate change
    // invalidates the buffered audio and any capture.
    if (sampleRate != mCaptureRing.sampleRate())
    {
      DiscardSnapshot(); // first, so its memory can go towards the new ring
      try
      {
        mCaptureRing.prepare(sampleRate);
      }
      catch (...)
      {
        CaptureFailed(); // the ring is left empty; CaptureNow tries again
      }
    }
    if (sampleRate != mSummary.sampleRate())
      mSummary.prepare(sampleRate);
  }

  // Mid or side (kParamStereo, also automatable with the editor closed).
  const auto part = GetParam(kParamStereo)->Int() == kStereoSide ? sane::analysis::StereoPart::Side : sane::analysis::StereoPart::Mid;
  if (part != mAnalysedPart)
    SwitchStereoPart(part);
  const bool side = mAnalysedPart == sane::analysis::StereoPart::Side;

  PollPendingCapture();

  AnalysisPacket packet;
  const auto record = [this, side](const AnalysisPacket& pk) {
    sane::analysis::CapturePacketInfo info;
    info.songSamplePos = pk.songSamplePos;
    info.refPresent = pk.refPresent;
    info.droppedBefore = pk.droppedBefore;
    mCaptureRing.push(pk.stems, pk.ref, pk.stemsSide, pk.refSide, info); // both, so a snapshot can be read either way
    if (pk.droppedBefore > 0 && mCaptureRing.sampleRate() > 0.0)
    {
      const auto now = std::chrono::steady_clock::now();
      if (std::chrono::duration<double>(now - mLastDrop).count() > kDropNoticeSeconds)
        mRecentSkippedSeconds = 0.0; // a new episode
      mRecentSkippedSeconds += pk.droppedBefore * static_cast<double>(AnalysisPacket::kSize) / mCaptureRing.sampleRate();
      mLastDrop = now;
    }
    // Without a sidechain the reference reads as silence: keep that out of the summary.
    if (pk.refPresent)
      mSummary.push(pk.stemsPart(side), pk.refPart(side), AnalysisPacket::kSize);
    mLastRefPresent = pk.refPresent;
#ifdef SANE_TEST_HOOKS
    mTapDump.writePacket(pk.songSamplePos, pk.refPresent, pk.droppedBefore, pk.stems, pk.ref, pk.stemsSide, pk.refSide);
    mTapDump.writeDrops(mDroppedPackets.load(std::memory_order_relaxed));
#endif
  };

#if IPLUG_EDITOR
  if (GetUI() == nullptr)
#endif
  {
    // No editor to draw into: keep recording for captures, skip the analysis.
    while (mAnalysisQueue.Pop(packet))
      record(packet);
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
    chunk.side = side;
    sane::ui::sendMessage(*this, kCtrlTagTransient, sane::ui::kMsgTagTransientChunk, chunk);
    sane::ui::sendMessage(*this, kCtrlTagTransientHistory, sane::ui::kMsgTagTransientChunk, chunk);
    chunk.numBlocks = 0;
    chunk.numOnsets = 0;
  };

  while (mAnalysisQueue.Pop(packet))
  {
    record(packet);
    refPresent = packet.refPresent;
    const float* stems = packet.stemsPart(side);
    const float* ref = packet.refPart(side);
    mAnalyzer.push(stems, ref, AnalysisPacket::kSize, [&](const sane::analysis::DisplayFrame& frame) {
      latest = frame;
      latest.refPresent = packet.refPresent;
      latest.side = side;
      haveFrame = true;
      // The history strip draws one column per frame, so it gets every one.
      sane::ui::sendMessage(*this, kCtrlTagHistory, sane::ui::kMsgTagDisplayFrame, latest);
    });

    mTransients.push(
      stems, ref, AnalysisPacket::kSize,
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
    mLastLagSamples = latest.lagSamples;
    mLastCorrelation = latest.correlation;
    sane::ui::sendMessage(*this, kCtrlTagOverlay, sane::ui::kMsgTagDisplayFrame, latest);
    sane::ui::sendMessage(*this, kCtrlTagPhase, sane::ui::kMsgTagDisplayFrame, latest);
  }

  // Capture playback: advance the cursor by the time since the last tick.
  const auto now = std::chrono::steady_clock::now();
  const double elapsed = std::chrono::duration<double>(now - mLastIdle).count();
  mLastIdle = now;
  if (ShowingSnapshot() && mPlaying)
  {
    const auto end = static_cast<long long>(mCapture->numSamples()) - 1;
    mCursor += static_cast<long long>(std::llround(std::min(elapsed, 0.25) * mCapture->sampleRate() * mPlaySpeed));
    if (mCursor >= end)
    {
      mCursor = end;
      mPlaying = false;
    }
    // Follow the most recent hit at or before the cursor.
    const int next = mCapture->nextOnset(mCursor - static_cast<long long>(mCapture->blockSize()) - 1);
    const int current = next < 0 ? static_cast<int>(mCapture->onsets().size()) - 1 : next - 1;
    if (current >= 0 && mCapture->onsetSample(static_cast<std::size_t>(current)) <= mCursor)
      mSelectedOnset = current;
    UpdateCaptureViews();
  }
  else if (!ShowingSnapshot())
  {
    // Keep the capture bar's buffered-seconds readout and the summary current (about 4 times a second).
    if (++mLiveBarTicks % 12 == 0)
    {
      UpdateCaptureViews();
      SendSummary();
    }
  }
#endif
}

void SANE::SwitchStereoPart(sane::analysis::StereoPart part)
{
  // The live analysis mustn't mix mid and side: start it, and the summary, afresh.
  mAnalysedPart = part;
  mAnalyzer.reset();
  mTransients.reset();
  mSummary.reset();
  mLastLagSamples = 0;
  mLastCorrelation = 0.f;

  // A snapshot was analysed both ways: show the other analysis of the same audio, at the same place.
  mCapture = mCapturePair.get(part);
  if (mCapture)
    mSelectedOnset = mCapture->onsetIndexAt(mCursor);

#if IPLUG_EDITOR
  if (IGraphics* pGraphics = GetUI())
    forEachCaptureView(*pGraphics, [](sane::ui::ICaptureView& v) { v.ClearLive(); });
#endif
  UpdateCaptureViews();
  SendSummary();
}

void SANE::SendSummary()
{
#if IPLUG_EDITOR
  sane::ui::SummaryMsg msg;
  msg.summary = mSummary.summary();
  msg.windowSeconds = sane::analysis::NullSummaryWindow::kWindowSeconds;
  msg.lagSamples = mLastLagSamples;
  msg.correlation = mLastCorrelation;
  msg.sampleRate = static_cast<float>(mSummary.sampleRate());
  msg.refPresent = mLastRefPresent;
  sane::ui::sendMessage(*this, kCtrlTagSummary, sane::ui::kMsgTagSummary, msg);
#endif
}

// ---------------------------------------------------------------------------------------------
// Capture

void SANE::CaptureNow()
{
  if (mPendingCapture.valid())
    return; // already analysing
  if (mCaptureRing.capacity() == 0 && mCaptureRing.sampleRate() > 0.0)
  {
    // The ring couldn't be allocated at the last sample-rate change: try again. It starts empty.
    try
    {
      mCaptureRing.prepare(mCaptureRing.sampleRate());
    }
    catch (...)
    {
      CaptureFailed();
      return;
    }
    mCaptureFailed = false;
    UpdateCaptureViews();
    return;
  }
  if (mCaptureRing.size() == 0)
    return; // nothing recorded yet
  mCaptureFailed = false;

  // Copying the ring is quick; the analysis (a few hundred ms in Release, seconds in Debug) runs on
  // a worker thread so the editor stays responsive. PollPendingCapture picks up the result. Both the
  // mid and the side are analysed, so the Mid/Side switch flips a snapshot instantly.
  // The copy (tens of MB) and starting the threads can throw; an exception must never reach the host.
  try
  {
    mPendingCapture = std::async(std::launch::async, [snapshot = mCaptureRing.snapshot()]() mutable {
      using sane::analysis::CaptureAnalysis;
      using sane::analysis::StereoPart;
      const auto shared = std::make_shared<const sane::analysis::CaptureSnapshot>(std::move(snapshot));
      auto side = std::async(std::launch::async, [shared] { return std::make_shared<const CaptureAnalysis>(shared, StereoPart::Side); });
      CapturePair pair;
      pair.mid = std::make_shared<const CaptureAnalysis>(shared, StereoPart::Mid);
      pair.side = side.get();
      return pair;
    });
    mShowWhenReady = true;
  }
  catch (...)
  {
    CaptureFailed();
    return;
  }
  UpdateCaptureViews();
}

void SANE::PollPendingCapture()
{
  if (!mPendingCapture.valid() || mPendingCapture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
    return;
  const bool discard = mDiscardPendingCapture;
  mDiscardPendingCapture = false;
  CapturePair pair;
  try
  {
    pair = mPendingCapture.get(); // leaves the future invalid, even when it throws
  }
  catch (...)
  {
    // The worker ran out of memory (or couldn't start its second thread). Keep any earlier snapshot.
    if (!discard)
      CaptureFailed();
    return;
  }
  if (discard || pair.mid->numSamples() == 0 || pair.mid->sampleRate() != mCaptureRing.sampleRate())
  {
    UpdateCaptureViews();
    return; // empty, or the sample rate changed while it was being analysed
  }
  // The new snapshot replaces the old one. Show it, unless the user switched to Live meanwhile.
  mCapturePair = std::move(pair);
  mCapture = mCapturePair.get(mAnalysedPart);
  if (mShowWhenReady)
    mShowSnapshot = true;
  // Start one second before the end, roughly where whatever prompted the capture happened.
  mCursor = std::max(0LL, static_cast<long long>(mCapture->numSamples()) - static_cast<long long>(mCapture->sampleRate()));
  mPlaying = false;
  mSelectedOnset = mCapture->onsetIndexAt(mCursor);
  UpdateCaptureViews();
}

void SANE::CaptureFailed()
{
  mShowWhenReady = false;
  mCaptureFailed = true;
  mCaptureFailedAt = std::chrono::steady_clock::now();
  UpdateCaptureViews();
}

void SANE::SetSnapshotMode(bool on)
{
  if (on && !mCapture)
    return; // nothing to show yet
  mShowSnapshot = on;
  if (!on)
  {
    mPlaying = false;       // the cursor, zoom and selected hit are kept for when the user comes back
    mShowWhenReady = false; // a capture still analysing is kept, but doesn't pull the view away from Live
  }
  UpdateCaptureViews();
}

void SANE::DiscardSnapshot()
{
  if (mPendingCapture.valid())
    mDiscardPendingCapture = true; // can't cancel the worker, but drop its result
  mCapturePair = {};
  mCapture.reset();
  mShowSnapshot = false;
  mPlaying = false;
  mSelectedOnset = -1;
  UpdateCaptureViews();
}

void SANE::TogglePlay()
{
  if (!ShowingSnapshot())
    return;
  if (!mPlaying && mCursor >= static_cast<long long>(mCapture->numSamples()) - 1)
    mCursor = 0; // at the end: play from the start
  mPlaying = !mPlaying;
  mLastIdle = std::chrono::steady_clock::now();
  UpdateCaptureViews();
}

void SANE::CycleSpeed()
{
  mPlaySpeed = mPlaySpeed >= 1.0 ? 0.5 : mPlaySpeed >= 0.5 ? 0.25 : 1.0;
  UpdateCaptureViews();
}

void SANE::StepHit(int direction)
{
  if (!ShowingSnapshot())
    return;
  const int index = direction < 0 ? mCapture->prevOnset(mCursor) : mCapture->nextOnset(mCursor);
  if (index < 0)
    return;
  mPlaying = false;
  mSelectedOnset = index;
  mCursor = mCapture->onsetSample(static_cast<std::size_t>(index));
  UpdateCaptureViews();
}

void SANE::SeekCapture(long long sample)
{
  if (!ShowingSnapshot())
    return;
  mCursor = std::clamp(sample, 0LL, static_cast<long long>(mCapture->numSamples()) - 1);
  // Select the nearest hit if it's within a quarter of the transient view's window.
  const int nearest = mCapture->onsetIndexAt(mCursor);
  const double window = sane::ui::kCaptureZoomSeconds[mCaptureZoom] * mCapture->sampleRate();
  mSelectedOnset = nearest >= 0 && std::llabs(mCapture->onsetSample(static_cast<std::size_t>(nearest)) - mCursor) < window / 4.0 ? nearest : -1;
  UpdateCaptureViews();
}

void SANE::ZoomCapture(int direction)
{
  mCaptureZoom = std::clamp(mCaptureZoom + direction, 0, sane::ui::kNumCaptureZoomSteps - 1);
  UpdateCaptureViews();
}

void SANE::UpdateCaptureViews()
{
#if IPLUG_EDITOR
  IGraphics* pGraphics = GetUI();
  if (pGraphics == nullptr || pGraphics->GetControlWithTag(kCtrlTagCaptureBar) == nullptr)
    return;

  sane::ui::CaptureViewState state;
  state.capture = mCapture;
  state.cursor = mCursor;
  state.zoom = mCaptureZoom;
  state.selectedOnset = mSelectedOnset;
  const sane::ui::CaptureViewState* view = ShowingSnapshot() ? &state : nullptr;

  forEachCaptureView(*pGraphics, [view](sane::ui::ICaptureView& v) { v.SetCaptureView(view); });

  if (auto* bar = dynamic_cast<sane::ui::CaptureBarControl*>(pGraphics->GetControlWithTag(kCtrlTagCaptureBar)))
  {
    const double fs = mCaptureRing.sampleRate();
    const auto now = std::chrono::steady_clock::now();
    const bool recentDrop = mRecentSkippedSeconds > 0.0 && std::chrono::duration<double>(now - mLastDrop).count() <= kDropNoticeSeconds;
    const bool recentFailure = mCaptureFailed && std::chrono::duration<double>(now - mCaptureFailedAt).count() <= kDropNoticeSeconds;
    bar->SetBarState(mCapture ? &state : nullptr, mShowSnapshot, mPlaying, mPlaySpeed,
                     fs > 0.0 ? static_cast<double>(mCaptureRing.size()) / fs : 0.0, mPendingCapture.valid(),
                     recentDrop ? mRecentSkippedSeconds : 0.0, recentFailure);
  }
#endif
}
#endif
