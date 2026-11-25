#pragma once

#include "IPlug_include_in_plug_hdr.h"

const int kNumPresets = 1;

enum EParams
{
  kNumParams = 0
};

using namespace iplug;
using namespace igraphics;

/** SANE: Spectral Analysis Null Effector.
    Main input  = summed stems (insert SANE on the stem group bus).
    Sidechain   = reference master/main mix.
    Currently passes the main input through unchanged, behind an output safety guard. */
class SANE final : public Plugin
{
public:
  SANE(const InstanceInfo& info);

#if IPLUG_DSP
  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;
  void GetBusName(ERoute direction, int busIdx, int nBuses, WDL_String& str) const override;
#endif
};
