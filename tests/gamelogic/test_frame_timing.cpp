#include "stdafx.h"
#include "doctest.h"

#include "Engine/AI/ZzzAI.h"

#include <array>
#include <cmath>

namespace
{
constexpr double MillisecondsPerSecond = 1000.0;
} // namespace

TEST_CASE("The skill delay counts every millisecond of the frames at any frame rate [gamelogic][timing]")
{
    for (const double fps : std::array{60.0, 144.0, 1500.0})
    {
        CAPTURE(fps);
        const double frameMs = MillisecondsPerSecond / fps;
        double carriedMs = 0.0;
        long long takenMs = 0;
        double elapsedMs = 0.0;
        const int frames = static_cast<int>(fps * 60.0);
        for (int frame = 0; frame < frames; ++frame)
        {
            takenMs += TakeWholeMilliseconds(carriedMs, frameMs);
            elapsedMs += frameMs;
        }
        CHECK(std::abs(static_cast<double>(takenMs) - elapsedMs) < 1.0);
        CHECK(carriedMs >= 0.0);
        CHECK(carriedMs < 1.0);
    }

    // At the reference rate's whole 40 ms frames each frame takes all of its time, as the truncation did.
    constexpr double referenceFrameMs = 40.0;
    double carriedMs = 0.0;
    for (int frame = 0; frame < 1000; ++frame)
    {
        CHECK(TakeWholeMilliseconds(carriedMs, referenceFrameMs) == static_cast<int>(referenceFrameMs));
    }
    CHECK(carriedMs == 0.0);
}
