#include "SANE.h"
#include "IPlug_include_in_plug_src.h"

#include "dsp/safety/OutputGuard.h"

#if IPLUG_EDITOR
#include "IControls.h"
#include "ui/GLSupport.h"
#endif

SANE::SANE(const InstanceInfo& info)
: iplug::Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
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
    pGraphics->AttachPanelBackground(COLOR_DARK_GRAY);
    pGraphics->LoadFont("Roboto-Regular", ROBOTO_FN);
    const IRECT b = pGraphics->GetBounds();
    pGraphics->AttachControl(new ITextControl(b.GetFromTop(b.H() * 0.6f), "SANE", IText(48, COLOR_WHITE)));
    pGraphics->AttachControl(new ITextControl(b.GetFromBottom(b.H() * 0.4f).GetFromTop(40.f),
                                              "Spectral Analysis Null Effector", IText(20, COLOR_LIGHT_GRAY)));
  };
#endif
}

#if IPLUG_DSP
void SANE::GetBusName(ERoute direction, int busIdx, int nBuses, WDL_String& str) const
{
  if (direction == ERoute::kInput)
    str.Set(busIdx == 0 ? "Stems" : "Reference");
  else
    str.Set("Output");
}

void SANE::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  const int nOutChans = NOutChansConnected();

  // Pass the stem sum through unchanged. Analysis of the stems (inputs[0..1])
  // against the reference (inputs[2..3]) goes here.
  for (int c = 0; c < nOutChans; c++)
  {
    for (int s = 0; s < nFrames; s++)
      outputs[c][s] = inputs[c][s];

    // Never send NaN/Inf or overs to the speakers.
    sane::safety::guardSamples(outputs[c], static_cast<std::size_t>(nFrames));
  }
}
#endif
