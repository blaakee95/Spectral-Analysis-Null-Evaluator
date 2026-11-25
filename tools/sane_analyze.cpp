// sane_analyze: offline checks on rendered WAV files, for development and automated testing.
//
//   sane_analyze identical <a.wav> <b.wav>
//       Exit 0 if the two files are sample-identical, 1 if not (prints how they differ).
//
//   sane_analyze null <stems.wav> <reference.wav> [--json]
//       Compares a stem-sum render against its reference: alignment, best-fit gain, broadband
//       null per channel, long-term octave-band level delta and null depth (the same analysis
//       the editor shows), and the worst 1-second windows.

#include "NullReport.h"
#include "WavFile.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

using namespace sane::tools;

namespace
{
int usage()
{
    std::fprintf (stderr, "usage:\n"
                          "  sane_analyze identical <a.wav> <b.wav>\n"
                          "  sane_analyze null <stems.wav> <reference.wav> [--json]\n");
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

    AudioFile a, b;
    if (! load (argv[2], a) || ! load (argv[3], b))
        return 2;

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
