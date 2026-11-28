#include "ui/CaptureKeys.h"

#include <catch2/catch_test_macros.hpp>

using sane::ui::captureKeyStep;

namespace
{
constexpr int kA = 0x41, kD = 0x44, kQ = 0x51, kE = 0x45, kSpace = 0x20, kLeft = 0x25, kRight = 0x27;
}

TEST_CASE ("A and D step back and forward in a snapshot", "[capture][keys]")
{
    CHECK (captureKeyStep (kA, false, false, false, true) == -1);
    CHECK (captureKeyStep (kD, false, false, false, true) == +1);
}

TEST_CASE ("Every other key is left to the host", "[capture][keys]")
{
    for (const int key : { kQ, kE, kSpace, kLeft, kRight, 0 })
        CHECK (captureKeyStep (key, false, false, false, true) == 0);
}

TEST_CASE ("Shift with A or D takes five steps", "[capture][keys]")
{
    CHECK (captureKeyStep (kA, true, false, false, true) == -5);
    CHECK (captureKeyStep (kD, true, false, false, true) == +5);
    CHECK (captureKeyStep (kQ, true, false, false, true) == 0);
}

TEST_CASE ("A and D with Ctrl or Alt are left to the host, Shift or not", "[capture][keys]")
{
    for (const int key : { kA, kD })
        for (const bool shift : { false, true })
        {
            CHECK (captureKeyStep (key, shift, true, false, true) == 0);
            CHECK (captureKeyStep (key, shift, false, true, true) == 0);
        }
}

TEST_CASE ("Without a snapshot shown, A and D are left to the host", "[capture][keys]")
{
    CHECK (captureKeyStep (kA, false, false, false, false) == 0);
    CHECK (captureKeyStep (kD, false, false, false, false) == 0);
    CHECK (captureKeyStep (kD, true, false, false, false) == 0);
}
