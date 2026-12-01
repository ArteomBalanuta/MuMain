#include "stdafx.h"
#include "doctest.h"

// A character slot the server frees and fills again in one packet drain (a viewport leave and an enter) gives the new
// character a clean slate: what was bound to the last one ends in CreateCharacter, before any effect update could see
// the slot go. A character made again with the same key (a transform in place) keeps its effects.

#include "Engine/Object/ZzzCharacter.h"
#include "GameLogic/Monsters/MonsterSetupApply.h"
#include "GameLogic/Skills/SkillEffectMgr.h"
#include "Render/Effects/EffectBlurs.h"
#include "Render/Effects/ZzzEffect.h"

#include <memory>
#include <span>

namespace
{
constexpr int LEAVING_KEY = 101;
constexpr int ENTERING_KEY = 202;
constexpr unsigned char TILE = 10;
constexpr int EYE_TRAIL_SUBTYPE = 2;
constexpr int LAGUL_JOINT_SUBTYPE = 48;
constexpr float ENDLESS_LIFETIME = 9999.f;

void ClearEffectTables()
{
    for (JOINT& joint : std::span(Joints, MAX_JOINTS))
        joint.Live = false;
    for (PARTICLE& particle : std::span(Particles, MAX_PARTICLES))
        particle.Live = false;
    for (OBJECT& effect : std::span(Effects, MAX_EFFECTS))
    {
        effect.Live = false;
        effect.Owner = nullptr;
    }
    for (OBJECT& sprite : std::span(Sprites, MAX_SPRITES))
        sprite.Live = false;
    for (int i = 0; i < MAX_SKILL_EFFECTS; ++i)
    {
        g_SkillEffects.GetEffect(i)->Live = false;
        g_SkillEffects.GetEffect(i)->Owner = nullptr;
    }
    for (Render::Effects::Blur& blur : Render::Effects::g_blurs)
        blur.Live = false;
    for (Render::Effects::ObjectBlur& blur : Render::Effects::g_objectBlurs)
        blur.Live = false;
}

// A table of characters of its own in place of the game's, its first slot holding a live character.
struct SlotFixture
{
    std::unique_ptr<CHARACTER[]> characters = std::make_unique<CHARACTER[]>(MAX_CHARACTERS_CLIENT + 1);
    CHARACTER* previous = CharactersClient;
    CHARACTER& slot = characters[0];

    SlotFixture()
    {
        CharactersClient = characters.get();
        ClearEffectTables();
        CreateCharacter(LEAVING_KEY, MODEL_PLAYER, TILE, TILE);
    }

    ~SlotFixture()
    {
        ClearEffectTables();
        CharactersClient = previous;
    }

    SlotFixture(const SlotFixture&) = delete;
    SlotFixture& operator=(const SlotFixture&) = delete;
};

// An endless trail as a monster's spawn effects make it: it ends only when its target goes (Target->Live).
JOINT& BindJoint(OBJECT& target, int subType = EYE_TRAIL_SUBTYPE)
{
    JOINT& joint = Joints[0];
    joint.Live = true;
    joint.Type = BITMAP_JOINT_ENERGY;
    joint.SubType = subType;
    joint.Target = &target;
    joint.LifeTime = ENDLESS_LIFETIME;
    return joint;
}

PARTICLE& BindParticle(OBJECT& target)
{
    PARTICLE& particle = Particles[0];
    particle.Live = true;
    particle.Type = BITMAP_BLUE_BLUR;
    particle.Target = &target;
    return particle;
}

OBJECT& BindEffect(OBJECT& effect, OBJECT& owner, int type = MODEL_SKILL_BLAST)
{
    effect.Live = true;
    effect.Type = type;
    effect.Owner = &owner;
    return effect;
}

OBJECT& BindSprite(OBJECT& owner)
{
    OBJECT& sprite = Sprites[0];
    sprite.Live = true;
    sprite.Owner = &owner;
    return sprite;
}

Render::Effects::Blur& BindBlur(CHARACTER& owner)
{
    Render::Effects::Blur& blur = Render::Effects::g_blurs[0];
    blur.Live = true;
    blur.Owner = &owner;
    return blur;
}

Render::Effects::ObjectBlur& BindObjectBlur(OBJECT& owner)
{
    Render::Effects::ObjectBlur& blur = Render::Effects::g_objectBlurs[0];
    blur.Live = true;
    blur.Owner = &owner;
    blur.SubType = 0;
    return blur;
}

// The viewport leave and enter of one drain: the slot is freed, then the lowest free slot (this one) is filled.
CHARACTER* LeaveAndEnter()
{
    DeleteCharacter(LEAVING_KEY);
    return CreateCharacter(ENTERING_KEY, MODEL_PLAYER, TILE, TILE);
}
} // namespace

TEST_CASE("A refilled character slot ends the joints, particles, effects and sprites of the last character "
          "[gamelogic][effects]")
{
    SlotFixture fixture;
    OBJECT& object = fixture.slot.Object;
    const JOINT& joint = BindJoint(object);
    const PARTICLE& particle = BindParticle(object);
    const OBJECT& effect = BindEffect(Effects[0], object);
    const OBJECT& sprite = BindSprite(object);

    DeleteCharacter(LEAVING_KEY);
    // Leaving alone keeps them: death effects run out on their own.
    CHECK(joint.Live);
    CHECK(effect.Live);

    REQUIRE(CreateCharacter(ENTERING_KEY, MODEL_PLAYER, TILE, TILE) == &fixture.slot);
    CHECK(object.Live);
    CHECK_FALSE(joint.Live);
    CHECK_FALSE(particle.Live);
    CHECK_FALSE(effect.Live);
    CHECK_FALSE(sprite.Live);
}

TEST_CASE("A refilled character slot ends the skill effects and the trails of the last character [gamelogic][effects]")
{
    SlotFixture fixture;
    OBJECT& object = fixture.slot.Object;
    const OBJECT& skillEffect = BindEffect(*g_SkillEffects.GetEffect(0), object);
    const Render::Effects::Blur& blur = BindBlur(fixture.slot);
    const Render::Effects::ObjectBlur& objectBlur = BindObjectBlur(object);

    REQUIRE(LeaveAndEnter() == &fixture.slot);
    CHECK_FALSE(skillEffect.Live);
    CHECK(skillEffect.Owner == nullptr);
    CHECK_FALSE(blur.Live);
    CHECK_FALSE(objectBlur.Live);
}

TEST_CASE("A refilled character slot ends the last character's effects through their destructor [gamelogic][effects]")
{
    SlotFixture fixture;
    OBJECT& object = fixture.slot.Object;
    const OBJECT& lagul = BindEffect(Effects[0], object, MODEL_SUMMONER_SUMMON_LAGUL);
    // A joint that follows the effect, not the character: the effect's destructor ends it.
    const JOINT& lagulJoint = BindJoint(Effects[0], LAGUL_JOINT_SUBTYPE);

    REQUIRE(LeaveAndEnter() == &fixture.slot);
    CHECK_FALSE(lagul.Live);
    CHECK(lagul.Owner == nullptr);
    CHECK_FALSE(lagulJoint.Live);
}

TEST_CASE("A character made again with the same key keeps its effects [gamelogic][effects]")
{
    SlotFixture fixture;
    OBJECT& object = fixture.slot.Object;
    const JOINT& joint = BindJoint(object);
    const PARTICLE& particle = BindParticle(object);
    const OBJECT& effect = BindEffect(Effects[0], object);
    const OBJECT& skillEffect = BindEffect(*g_SkillEffects.GetEffect(0), object);
    const Render::Effects::Blur& blur = BindBlur(fixture.slot);

    REQUIRE(CreateCharacter(LEAVING_KEY, MODEL_PLAYER, TILE, TILE) == &fixture.slot);
    CHECK(joint.Live);
    CHECK(particle.Live);
    CHECK(effect.Live);
    CHECK(skillEffect.Live);
    CHECK(blur.Live);
}

TEST_CASE("Ending an object's effects leaves those of other objects [gamelogic][effects]")
{
    SlotFixture fixture;
    CHARACTER other;
    const JOINT& joint = BindJoint(other.Object);
    const OBJECT& effect = BindEffect(Effects[0], other.Object);
    const OBJECT& skillEffect = BindEffect(*g_SkillEffects.GetEffect(0), other.Object);
    const Render::Effects::Blur& blur = BindBlur(other);
    const Render::Effects::ObjectBlur& objectBlur = BindObjectBlur(other.Object);

    GameLogic::Monsters::Setup::RemoveEffectsOf(fixture.slot.Object);
    CHECK(joint.Live);
    CHECK(effect.Live);
    CHECK(skillEffect.Live);
    CHECK(blur.Live);
    CHECK(objectBlur.Live);
    ClearEffectTables();
}
