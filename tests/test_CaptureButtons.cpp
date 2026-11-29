#include "ui/CaptureButtons.h"

#include <catch2/catch_test_macros.hpp>

using sane::ui::captureButtons;

TEST_CASE ("Nothing recorded yet: neither button works", "[capture][buttons]")
{
    const auto b = captureButtons (false, false, false);
    CHECK_FALSE (b.capture);
    CHECK_FALSE (b.trash);
}

TEST_CASE ("Audio recorded and no snapshot: Capture works, Trash doesn't", "[capture][buttons]")
{
    const auto b = captureButtons (false, false, true);
    CHECK (b.capture);
    CHECK_FALSE (b.trash);
}

TEST_CASE ("While a capture is analysed, neither button works", "[capture][buttons]")
{
    for (const bool hasSnapshot : { false, true })
        for (const bool hasAudio : { false, true })
        {
            const auto b = captureButtons (hasSnapshot, true, hasAudio);
            CHECK_FALSE (b.capture);
            CHECK_FALSE (b.trash);
        }
}

TEST_CASE ("A snapshot is held: Trash works, Capture doesn't replace it", "[capture][buttons]")
{
    for (const bool hasAudio : { false, true })
    {
        const auto b = captureButtons (true, false, hasAudio);
        CHECK_FALSE (b.capture);
        CHECK (b.trash);
    }
}
