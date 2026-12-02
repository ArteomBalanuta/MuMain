#pragma once

// Opt-in trace for the skill-effect investigation (Death Stab wind, Dragon Roar lava).
// Off unless the environment variable MU_FX_TRACE is set to a non-zero value; lines go to
// MuError.log through g_ErrorReport with the prefix "[fxtrace]". Diagnostic branch only.

#include <cstdlib>
#include <unordered_map>

#include "Core/Utilities/Log/ErrorReport.h"

namespace FxTrace
{
inline bool Enabled()
{
    static const bool enabled = [] {
        const char* value = std::getenv("MU_FX_TRACE");
        return value != nullptr && value[0] != '\0' && value[0] != '0';
    }();
    return enabled;
}

// One Death Stab cast of one character, from the first AttackStage call to AttackTime >= 12.
struct DeathStabCast
{
    float firstAttackTime = 0.f;
    float lastAttackTime = 0.f;
    int stageCalls = 0;
    int windowCalls = 0;     // calls with 2 <= AttackTime <= 8
    int windBatches = 0;     // rand_fps_check passed: 3 MODEL_SPEARSKILL joints each
    int spearWindowCalls = 0; // calls with 6 <= AttackTime <= 12
    int spearPairs = 0;      // rand_fps_check passed: 2 MODEL_SPEAR effects each
    bool hurtFlagSet = false;
    float factorSum = 0.f;
};

// One BITMAP_LAVA effect (Dragon Roar fire), from its first move to its retirement.
struct LavaEffect
{
    int moveCalls = 0;
    int windowCalls = 0;  // owner frame in (2, 8) and action DRAGONLORE
    int emissions = 0;    // rand_fps_check passed
    int joints = 0;       // CreateJoint(BITMAP_LAVA) calls
    float firstFrame = -1.f;
    float minFrame = 1e9f;
    float maxFrame = -1e9f;
    float factorSum = 0.f;
};

inline std::unordered_map<const void*, DeathStabCast>& DeathStabCasts()
{
    static std::unordered_map<const void*, DeathStabCast> casts;
    return casts;
}

inline std::unordered_map<const void*, LavaEffect>& LavaEffects()
{
    static std::unordered_map<const void*, LavaEffect> effects;
    return effects;
}
} // namespace FxTrace

#define FX_TRACE(...)                                \
    do                                               \
    {                                                \
        if (FxTrace::Enabled())                      \
        {                                            \
            g_ErrorReport.Write(__VA_ARGS__);        \
        }                                            \
    } while (0)
