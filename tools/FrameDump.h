#pragma once

// Frame dump: every spectrum frame SANE's analyzer produces for a pair of WAV files, in a plain
// binary format, so an independent implementation (scripts/reference_check.py) can be compared
// with it frame by frame. See .dev/docs/verification-plan.md.
//
// Format (little-endian):
//   "SANEFRM2"                                  8 bytes
//   u32 frames, u32 points, u32 fftSize, u32 hopSize, f64 sampleRate
//   per frame: f32 stemsDb[points], refDb[points], residualDb[points], phaseDeg[points],
//              coherence[points], fitDb[points], then i32 lagSamples, f32 correlation

#include "WavFile.h"

#include <filesystem>
#include <string>
#include <vector>

namespace sane::tools
{
/** The mid of a file as the plugin's tap forms it: the mean of the first two channels, or the only one. */
std::vector<float> tapMid (const AudioFile& audio);

/** Runs the spectrum analyzer over the mids of `stems` and `reference` and writes every frame to
    `path`. The files must have the same sample rate; the shorter one is padded with silence. */
bool writeFrameDump (const std::filesystem::path& path, const AudioFile& stems, const AudioFile& reference, std::string& error);
} // namespace sane::tools
