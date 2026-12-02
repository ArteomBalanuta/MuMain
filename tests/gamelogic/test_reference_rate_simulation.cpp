#include "stdafx.h"
#include "doctest.h"

#include "Core/Utilities/Random.h"
#include "Engine/Object/ZzzCharacter.h"
#include "Engine/Physics/PhysicsManager.h"
#include "Render/Models/ZzzBMD.h"
#include "Render/Terrain/CSWaterTerrain.h"
#include "Render/Textures/ZzzOpenglUtil.h"
#include "World/MapInfra/MapManager.h"

#include <cstdlib>
#include <memory>
#include <vector>

namespace
{
constexpr std::uint32_t RandomSeed = 1234u;
// The cloth callers' substeps per rendered frame and their step time.
constexpr int ClothSubsteps = 5;
constexpr float ClothStepTime = 0.005f;
// A 60 FPS frame's share of a 25 FPS reference frame.
constexpr float SixtyFpsFactor = 25.f / 60.f;

// How many legacy random values were drawn since the sequence was seeded with RandomSeed.
int CountDrawsSinceSeed()
{
    const std::uint32_t state = Random::RandState();
    Random::SeedRand(RandomSeed);
    constexpr int MaxDraws = 100000;
    int draws = 0;
    while (Random::RandState() != state && draws < MaxDraws)
    {
        Random::Rand();
        ++draws;
    }
    return draws;
}

// The frame-rate globals the simulations read, put back when the scope goes.
struct FrameRateScope
{
    float previousFactor = FPS_ANIMATION_FACTOR;
    int previousStep = REFERENCE_FRAME_STEP;
    double previousWorldTime = WorldTime;

    ~FrameRateScope()
    {
        FPS_ANIMATION_FACTOR = previousFactor;
        REFERENCE_FRAME_STEP = previousStep;
        WorldTime = previousWorldTime;
    }
};

// A small 3 x 3 cloth hanging from bone 0 of an owner whose bones all sit at the origin. Its type draws one legacy
// random value (its wind) per Move step, so the draws count the steps.
struct ClothScope : FrameRateScope
{
    static constexpr int GridSize = 3;
    static constexpr float ClothSize = 20.f;
    std::unique_ptr<BMD[]> models = std::make_unique<BMD[]>(1);
    std::unique_ptr<vec34_t[]> bones = std::make_unique<vec34_t[]>(MAX_BONES);
    std::unique_ptr<OBJECT> owner = std::make_unique<OBJECT>();
    BMD* previousModels = Models;
    CPhysicsCloth cloth;

    ClothScope()
    {
        Models = models.get();
        Models[0].BodyScale = 1.f;
        Vector(0.f, 0.f, 0.f, Models[0].BodyOrigin);
        for (int bone = 0; bone < MAX_BONES; ++bone)
            for (int axis = 0; axis < 3; ++axis)
                bones[bone][axis][axis] = 1.f;
        owner->Type = 0;
        owner->BoneTransform = bones.get();
        Vector(0.f, 0.f, 0.f, owner->Angle);
        cloth.Create(owner.get(), 0, 0.f, 0.f, 0.f, GridSize, GridSize, ClothSize, ClothSize, 0, 0, PCT_RUBBER2);
    }

    ~ClothScope()
    {
        cloth.Destroy();
        owner->BoneTransform = nullptr;
        Models = previousModels;
    }

    std::vector<float> Positions() const
    {
        std::vector<float> positions;
        for (int i = 0; i < cloth.GetNumVertices(); ++i)
        {
            vec3_t position;
            cloth.GetPosition(i, &position);
            positions.insert(positions.end(), position, position + 3);
        }
        return positions;
    }
};

// Runs `frames` rendered frames of the callers' Move2 at `factor` and returns the Move steps they ran.
int RunClothFrames(CPhysicsCloth& cloth, float factor, int substeps, int frames)
{
    FPS_ANIMATION_FACTOR = factor;
    Random::SeedRand(RandomSeed);
    for (int frame = 0; frame < frames; ++frame)
        REQUIRE(cloth.Move2(ClothStepTime, substeps));
    return CountDrawsSinceSeed();
}

// A Kalima water terrain around a test hero, with no ambient wave due.
struct WaterScope : FrameRateScope
{
    static constexpr int RippleCell = 128;
    static constexpr int RippleRadius = 20;
    static constexpr int RippleHeight = 2000;
    static constexpr int SampleRadius = 30;
    std::unique_ptr<CHARACTER> hero = std::make_unique<CHARACTER>();
    CHARACTER* previousHero = Hero;

    WaterScope()
    {
        WorldTime = 0.0;
        hero->PositionX = RippleCell / 2;
        hero->PositionY = RippleCell / 2;
        Hero = hero.get();
    }

    ~WaterScope()
    {
        Hero = previousHero;
    }

    // Water with one ripple dropped into it at the reference rate.
    static std::unique_ptr<CSWaterTerrain> MakeRippledWater()
    {
        auto water = std::make_unique<CSWaterTerrain>(WD_24HELLAS);
        FPS_ANIMATION_FACTOR = 1.f;
        water->addSineWave(RippleCell, RippleCell, RippleRadius, RippleRadius, RippleHeight);
        return water;
    }

    static void Update(CSWaterTerrain& water, float factor, int referenceFrames)
    {
        FPS_ANIMATION_FACTOR = factor;
        REFERENCE_FRAME_STEP = referenceFrames;
        water.Update();
    }

    // The water height of every cell around the ripple.
    static std::vector<float> Heights(CSWaterTerrain& water)
    {
        constexpr float CellSize = TERRAIN_SCALE / 2.f;
        constexpr float InsideCell = 0.25f;
        std::vector<float> heights;
        for (int y = RippleCell - SampleRadius; y < RippleCell + SampleRadius; ++y)
            for (int x = RippleCell - SampleRadius; x < RippleCell + SampleRadius; ++x)
                heights.push_back(water.GetWaterTerrain((x + InsideCell) * CellSize, (y + InsideCell) * CellSize));
        return heights;
    }
};
} // namespace

TEST_CASE("A cloth runs 125 Move steps a second at any frame rate [gamelogic][timing]")
{
    ClothScope scope;

    SUBCASE("At the reference rate every call runs exactly its substeps")
    {
        for (int frame = 0; frame < 25; ++frame)
            CHECK(RunClothFrames(scope.cloth, 1.f, ClothSubsteps, 1) == ClothSubsteps);
    }

    SUBCASE("At 60 FPS a second of frames runs 125 steps, carrying the fraction between calls")
    {
        constexpr int SixtyFpsSecond = 60;
        constexpr int ReferenceStepsPerSecond = 125;
        const int steps = RunClothFrames(scope.cloth, SixtyFpsFactor, ClothSubsteps, SixtyFpsSecond);
        CHECK(std::abs(steps - ReferenceStepsPerSecond) <= 1);
    }
}

TEST_CASE("A cloth step at a high frame rate pushes the cloth as hard as a step at the reference rate "
          "[gamelogic][timing]")
{
    ClothScope reference;
    ClothScope halfRate;
    const std::vector<float> hanging = reference.Positions();
    REQUIRE(halfRate.Positions() == hanging);

    // One step each: a call of one substep at 25 FPS, and a call of two substeps at 50 FPS.
    CHECK(RunClothFrames(reference.cloth, 1.f, 1, 1) == 1);
    CHECK(RunClothFrames(halfRate.cloth, 0.5f, 2, 1) == 1);

    CHECK(reference.Positions() != hanging);
    CHECK(halfRate.Positions() == reference.Positions());
}

TEST_CASE("A cloth's pinned edge follows its bone on frames that run no step [gamelogic][timing]")
{
    ClothScope scope;
    const std::vector<float> hanging = scope.Positions();
    constexpr float BoneMovement = 75.f;
    scope.bones[0][0][3] = BoneMovement;

    // A tenth of a step: the call runs none.
    CHECK(RunClothFrames(scope.cloth, 0.1f, 1, 1) == 0);

    const std::vector<float> after = scope.Positions();
    for (int axis = 0; axis < ClothScope::GridSize * 3; axis += 3)
    {
        CHECK(after[axis] == doctest::Approx(hanging[axis] + BoneMovement));
        CHECK(after[axis + 1] == hanging[axis + 1]);
        CHECK(after[axis + 2] == hanging[axis + 2]);
    }
    for (std::size_t axis = ClothScope::GridSize * 3; axis < after.size(); ++axis)
        CHECK(after[axis] == hanging[axis]);
}

TEST_CASE("The shared cloth wind takes one random step per reference frame [gamelogic][timing]")
{
    FrameRateScope frameRate;
    const float previousWind = CPhysicsManager::s_fWind;
    constexpr float StartWind = 0.5f;
    CPhysicsManager manager;

    SUBCASE("A frame without a reference frame leaves it as it is")
    {
        CPhysicsManager::s_fWind = StartWind;
        FPS_ANIMATION_FACTOR = 0.5f;
        REFERENCE_FRAME_STEP = 0;
        manager.Move(0.f);
        CHECK(CPhysicsManager::s_fWind == StartWind);
    }

    SUBCASE("A reference frame moves it by one random step")
    {
        constexpr int StepRange = 200;
        constexpr int StepMiddle = 100;
        constexpr float StepScale = 0.001f;
        Random::SeedRand(RandomSeed);
        const float expected = StartWind + ((Random::Rand() % StepRange) - StepMiddle) * StepScale;
        Random::SeedRand(RandomSeed);
        CPhysicsManager::s_fWind = StartWind;
        FPS_ANIMATION_FACTOR = 1.f;
        REFERENCE_FRAME_STEP = 1;
        manager.Move(0.f);
        CHECK(CPhysicsManager::s_fWind == expected);
    }

    CPhysicsManager::s_fWind = previousWind;
}

TEST_CASE("Kalima ripples stand still on a frame without a reference frame [gamelogic][timing]")
{
    WaterScope scope;
    auto water = WaterScope::MakeRippledWater();
    WaterScope::Update(*water, 1.f, 1);
    const std::vector<float> spreading = WaterScope::Heights(*water);

    WaterScope::Update(*water, 0.5f, 0);

    CHECK(WaterScope::Heights(*water) == spreading);
}

TEST_CASE("Kalima ripples spread by the reference frames that passed, not by the frames drawn [gamelogic][timing]")
{
    WaterScope scope;
    auto reference = WaterScope::MakeRippledWater();
    auto halfRate = WaterScope::MakeRippledWater();

    WaterScope::Update(*reference, 1.f, 1);
    const std::vector<float> oneFrame = WaterScope::Heights(*reference);
    WaterScope::Update(*reference, 1.f, 1);
    for (int frame = 0; frame < 4; ++frame)
        WaterScope::Update(*halfRate, 0.5f, frame % 2);

    const std::vector<float> twoFrames = WaterScope::Heights(*reference);
    CHECK(twoFrames != oneFrame);
    CHECK(WaterScope::Heights(*halfRate) == twoFrames);
}
