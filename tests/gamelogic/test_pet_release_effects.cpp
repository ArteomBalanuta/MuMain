#include "stdafx.h"
#include "doctest.h"

#include "GameLogic/Pets/w_BasePet.h"
#include "GameLogic/Pets/w_PetActionStand.h"
#include "Render/Effects/ZzzEffect.h"

#include <cstdint>
#include <memory>

namespace
{
// Empty effect lists and a player to own the pet; the lists are emptied again afterwards.
struct PetScope
{
    CHARACTER owner;
    PetObjectPtr pet = PetObject::Make();

    PetScope()
    {
        Clear();
        owner.Object.Live = true;
        owner.Object.Scale = 1.f;
        Vector(1000.f, 1000.f, 0.f, owner.Object.Position);
        REQUIRE(pet->Create(0, MODEL_PET_SKELETON, owner.Object.Position, &owner, 0, 0));
    }

    ~PetScope() { Clear(); }

    static void Clear()
    {
        for (int i = 0; i < MAX_EFFECTS; ++i)
            Effects[i].Live = false;
        for (int i = 0; i < MAX_JOINTS; ++i)
            Joints[i].Live = false;
        for (int i = 0; i < MAX_PARTICLES; ++i)
            Particles[i].Live = false;
        for (int i = 0; i < MAX_SPRITES; ++i)
            Sprites[i].Live = false;
    }
};

// An action that notes the object its Release gets.
class RecordingAction : public PetAction
{
public:
    bool Release(OBJECT* obj, CHARACTER* Owner) override
    {
        released = obj;
        releasedLive = obj != nullptr && obj->Live;
        return true;
    }

    OBJECT* released = nullptr;
    bool releasedLive = false;
};

// Addresses only: the released object is gone, so it is never read.
std::uintptr_t AddressOf(const OBJECT* object)
{
    return reinterpret_cast<std::uintptr_t>(object);
}

int CountBoundTo(std::uintptr_t object)
{
    int bound = 0;
    for (int i = 0; i < MAX_JOINTS; ++i)
        bound += Joints[i].Live && AddressOf(Joints[i].Target) == object;
    for (int i = 0; i < MAX_EFFECTS; ++i)
        bound += Effects[i].Live && AddressOf(Effects[i].Owner) == object;
    for (int i = 0; i < MAX_PARTICLES; ++i)
        bound += Particles[i].Live && AddressOf(Particles[i].Target) == object;
    for (int i = 0; i < MAX_SPRITES; ++i)
        bound += Sprites[i].Live && AddressOf(Sprites[i].Owner) == object;
    return bound;
}

void PlaceEffect(int slot, int type, OBJECT* owner)
{
    Effects[slot].Live = true;
    Effects[slot].Type = type;
    Effects[slot].SubType = 0;
    Effects[slot].Owner = owner;
}
} // namespace

TEST_CASE("A released pet's actions get its object, still live [gamelogic][pets]")
{
    PetScope scope;
    const OBJECT* object = scope.pet->GetObject();
    const auto action = std::make_shared<RecordingAction>();
    scope.pet->SetActions(PetObject::eAction_Stand, action, 0.f);

    scope.pet->Release();

    CHECK(action->released == object);
    CHECK(action->releasedLive);
}

TEST_CASE("A released pet's stand action leaves another's ownerless feathers [gamelogic][pets]")
{
    PetScope scope;
    const auto stand = PetActionStand::Make();
    scope.pet->SetActions(PetObject::eAction_Stand, stand, 0.f);
    PlaceEffect(0, MODEL_FEATHER_FOREIGN, scope.pet->GetObject());
    PlaceEffect(1, MODEL_FEATHER_FOREIGN, nullptr);

    scope.pet->Release();

    CHECK_FALSE(Effects[0].Live);
    CHECK(Effects[1].Live);
}

TEST_CASE("Nothing bound to a released pet outlives it [gamelogic][pets]")
{
    PetScope scope;
    OBJECT* object = scope.pet->GetObject();
    const std::uintptr_t address = AddressOf(object);
    vec3_t light;
    Vector(0.f, 1.f, 0.5f, light);

    // The skeleton's moving fire, as its Effect makes it: the pet is the particles' Target.
    CreateParticle(BITMAP_FIRE_HIK1_MONO, object->Position, object->Angle, light, 4, 1.f, object);
    CreateParticle(BITMAP_FIRE_HIK2_MONO, object->Position, object->Angle, light, 8, 1.f, object);
    CreateParticle(BITMAP_FIRE_HIK3_MONO, object->Position, object->Angle, light, 5, 1.f, object);
    CreateSprite(BITMAP_HOLE, object->Position, 0.1f, light, object);
    PlaceEffect(0, MODEL_FEATHER_FOREIGN, object);
    Joints[0].Live = true;
    Joints[0].Target = object;
    // Another's particle stays.
    CreateParticle(BITMAP_FIRE_HIK1_MONO, object->Position, object->Angle, light, 4, 1.f, &scope.owner.Object);
    REQUIRE(CountBoundTo(address) == 6);

    scope.pet->Release();

    CHECK(CountBoundTo(address) == 0);
    CHECK(CountBoundTo(AddressOf(&scope.owner.Object)) == 1);
}
