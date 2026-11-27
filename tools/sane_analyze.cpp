// sane_analyze: offline checks on rendered WAV files, for development and automated testing.
//
//   sane_analyze identical <a.wav> <b.wav>
//       Exit 0 if the two files are sample-identical, 1 if not (prints how they differ).
//
//   sane_analyze null <stems.wav> <reference.wav> [--json]
//       Compares a stem-sum render against its reference: alignment, best-fit gain, broadband
//       null per channel, long-term octave-band level delta and null depth (the same analysis
//       the editor shows), and the worst 1-second windows.
//
//   sane_analyze tap <dump> <stems.wav> <reference.wav> [--tolerance x] [--min-coverage f]
//       Checks a plugin tap dump (SANE_TAP_DUMP, see testhooks/TapDump.h) against the renders: every
//       packet the analysis received must match the mid of the renders at its song position.
//       Exit 0 if it matches, 1 if not.
//
//   sane_analyze onsets <stems.wav> <reference.wav>
//       Prints every onset the transient analyzer finds in the reference, as CSV: onset and peak
//       times, attack difference, pre-echo and the reference's peak (scripts/onset_check.py).
//
//   sane_analyze frames <stems.wav> <reference.wav> <out.bin>
//       Writes every spectrum frame the analyzer produces for the files' mids (FrameDump.h), for
//       comparison with an independent implementation (scripts/reference_check.py).

#include "FrameDump.h"
#include "NullReport.h"
#include "TapCheck.h"
#include "WavFile.h"
#include "dsp/analysis/TransientAnalyzer.h"

#include <algorithm>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace sane::tools;

namespace
{
int usage()
{
    std::fprintf (stderr, "usage:\n"
                          "  sane_analyze identical <a.wav> <b.wav>\n"
                          "  sane_analyze null <stems.wav> <reference.wav> [--json]\n"
                          "  sane_analyze tap <dump> <stems.wav> <reference.wav> [--tolerance x] [--min-coverage f]\n"
                          "  sane_analyze onsets <stems.wav> <reference.wav>\n"
                          "  sane_analyze frames <stems.wav> <reference.wav> <out.bin>\n");
    return 2;
}

bool load (const char* path, AudioFile& out)
{
    std::string error;
    auto audio = readWav (path, error);
    if (! audio)
    {
        std::fprintf (stderr, "error: %s\n", error.c_str());
        return false;
    }
    out = std::move (*audio);
    return true;
}
} // namespace

int main (int argc, char** argv)
{
    if (argc < 4)
        return usage();

    if (std::strcmp (argv[1], "tap") == 0)
    {
        if (argc < 5)
            return usage();
        // Renders are 24-bit: each channel is within 2^-24 of the plugin's input, so the mid is too.
        // The default allows for that plus float rounding, and is still about -120 dBFS.
        // Coverage: a faster-than-realtime render outruns OnIdle and drops packets (counted in the dump),
        // so only require that most of the song was seen. Every packet that was seen must match.
        double tolerance = 1e-6, minCoverage = 0.5;
        for (int i = 5; i < argc; i += 2)
        {
            if (i + 1 >= argc)
                return usage();
            if (std::strcmp (argv[i], "--tolerance") == 0)
                tolerance = std::atof (argv[i + 1]);
            else if (std::strcmp (argv[i], "--min-coverage") == 0)
                minCoverage = std::atof (argv[i + 1]);
            else
                return usage();
        }
        sane::testhooks::TapDump dump;
        std::string error;
        if (! sane::testhooks::readTapDump (argv[2], dump, error))
        {
            std::fprintf (stderr, "error: %s\n", error.c_str());
            return 2;
        }
        AudioFile stems, ref;
        if (! load (argv[3], stems) || ! load (argv[4], ref))
            return 2;
        const auto result = checkTap (dump, stems, ref, tolerance);
        std::fputs (formatTapCheck (result, tolerance, minCoverage).c_str(), stdout);
        return result.passed (minCoverage) ? 0 : 1;
    }

    AudioFile a, b;
    if (! load (argv[2], a) || ! load (argv[3], b))
        return 2;

    if (std::strcmp (argv[1], "frames") == 0)
    {
        if (argc < 5)
            return usage();
        std::string error;
        if (! writeFrameDump (argv[4], a, b, error))
        {
            std::fprintf (stderr, "error: %s\n", error.c_str());
            return 2;
        }
        return 0;
    }

    if (std::strcmp (argv[1], "onsets") == 0)
    {
        // Every onset the transient analyzer finds in the reference's mid, as CSV, for checking the
        // detector against a ground truth (scripts/onset_check.py).
        if (a.sampleRate != b.sampleRate)
        {
            std::fprintf (stderr, "error: the files have different sample rates\n");
            return 2;
        }
        auto s = tapMid (a), r = tapMid (b);
        const std::size_t n = std::max (s.size(), r.size());
        s.resize (n, 0.0f);
        r.resize (n, 0.0f);
        sane::analysis::TransientAnalyzer analyzer;
        analyzer.prepare (b.sampleRate);
        const double blockSeconds = analyzer.blockSeconds();
        std::printf ("onset_s,peak_s,attack_db,pre_echo_db,ref_peak_db,stems_hit\n");
        analyzer.push (s.data(), r.data(), n, [] (const sane::analysis::EnvelopeBlock&) {}, [&] (const sane::analysis::OnsetEvent& e) {
            std::printf ("%.4f,%.4f,%.2f,%.2f,%.2f,%.3f\n", e.timeSeconds, static_cast<double> (e.peakBlock) * blockSeconds, e.attackDeltaDb,
                         e.preEchoDb, e.refPeakDb, static_cast<double> (e.stemsHit));
        });
        return 0;
    }

    if (std::strcmp (argv[1], "identical") == 0)
    {
        const auto r = compareIdentical (a, b);
        if (r.identical())
        {
            std::printf ("IDENTICAL: %zu frames x %zu channels\n", a.numFrames(), a.channels.size());
            return 0;
        }
        if (! r.sameShape)
            std::printf ("DIFFERENT: %s\n", r.shapeMismatch.c_str());
        else
            std::printf ("DIFFERENT: %zu samples differ, first at frame %zu (%.3f s), max difference %.2f dBFS\n", r.differingSamples,
                         r.firstDifferenceFrame, static_cast<double> (r.firstDifferenceFrame) / a.sampleRate, 20.0 * std::log10 (r.maxDifference));
        return 1;
    }

    if (std::strcmp (argv[1], "null") == 0)
    {
        const bool json = argc > 4 && std::strcmp (argv[4], "--json") == 0;
        NullReport report;
        std::string error;
        if (! analyseNull (a, b, NullReportOptions {}, report, error))
        {
            std::fprintf (stderr, "error: %s\n", error.c_str());
            return 2;
        }
        std::fputs ((json ? formatReportJson (report) : formatReport (report)).c_str(), stdout);
        return 0;
    }

    return usage();
}
