#include "stdafx.h"
#include "doctest.h"

#include "Engine/AI/ZzzAI.h"
#include "Scenes/SceneManager.h"

#include <array>
#include <cmath>

namespace
{
constexpr double MillisecondsPerSecond = 1000.0;
constexpr double WaterStepMs = MillisecondsPerSecond / REFERENCE_FPS;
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

TEST_CASE("The water texture steps at the reference rate at any frame rate [gamelogic][timing]")
{
    for (const double fps : std::array{60.0, 144.0})
    {
        CAPTURE(fps);
        const double frameMs = MillisecondsPerSecond / fps;
        constexpr int seconds = 10;
        const int frames = static_cast<int>(fps * seconds);
        double lastChange = 0.0;
        int steps = 0;
        for (int frame = 1; frame <= frames; ++frame)
        {
            steps += TakeWaterTextureSteps(frame * frameMs, lastChange);
        }
        const int expected = static_cast<int>(REFERENCE_FPS) * seconds;
        CHECK(steps >= expected - 1);
        CHECK(steps <= expected);
    }
}

TEST_CASE("Each steady 40 ms frame steps the water texture once, wrapping at its texture count [gamelogic][timing]")
{
    double lastChange = 0.0;
    int texture = 0;
    for (int frame = 1; frame <= 100; ++frame)
    {
        const int steps = TakeWaterTextureSteps(frame * WaterStepMs, lastChange);
        CHECK(steps == 1);
        texture = AdvanceWaterTexture(texture, steps);
        CHECK(texture == frame % WaterTextureCount);
    }
    CHECK(AdvanceWaterTexture(WaterTextureCount - 2, 5) == 3);
    CHECK(AdvanceWaterTexture(7, WaterTextureCount * 1000) == 7);
}

TEST_CASE("After a long stall the water steps once for all of it and keeps the remainder [gamelogic][timing]")
{
    constexpr int stalledSteps = 1'000'000;
    constexpr double remainderMs = 15.0;
    double lastChange = 500.0;
    const double now = lastChange + stalledSteps * WaterStepMs + remainderMs;

    CHECK(TakeWaterTextureSteps(now, lastChange) == stalledSteps);
    CHECK(now - lastChange == doctest::Approx(remainderMs));

    // The kept remainder counts toward the next step.
    CHECK(TakeWaterTextureSteps(now + WaterStepMs - remainderMs, lastChange) == 1);
}
