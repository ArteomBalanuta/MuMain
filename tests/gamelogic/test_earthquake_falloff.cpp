#include "stdafx.h"
#include "doctest.h"

#include "Engine/Object/ZzzCharacter.h"
#include "Engine/Object/ZzzObject.h"
#include "Render/Textures/ZzzOpenglUtil.h"

extern CHARACTER* Hero;

TEST_CASE("A camera shake applies only from a source near the hero [gamelogic]")
{
    static CHARACTER hero;
    CHARACTER* const savedHero = Hero;
    const float savedQuake = EarthQuake;
    Vector(1000.f, 1000.f, 0.f, hero.Object.Position);
    const float radius = TERRAIN_SCALE * 12.f;
    ++RENDERED_FRAME; // a frame of its own, so an earlier test's source does not compete

    SUBCASE("no hero, no shake")
    {
        Hero = nullptr;
        EarthQuake = 0.3f;
        vec3_t source = {1000.f, 1000.f, 0.f};
        CHECK_FALSE(SetEarthQuakeAt(source, -0.6f));
        CHECK(EarthQuake == 0.3f);
    }

    SUBCASE("full strength at the hero, fading with distance")
    {
        Hero = &hero;
        vec3_t atHero = {1000.f, 1000.f, 500.f};
        CHECK(SetEarthQuakeAt(atHero, -0.6f));
        CHECK(EarthQuake == doctest::Approx(-0.6f));

        ++RENDERED_FRAME;
        vec3_t halfway = {1000.f + radius * 0.5f, 1000.f, 0.f};
        CHECK(SetEarthQuakeAt(halfway, -0.6f));
        CHECK(EarthQuake == doctest::Approx(-0.3f));
    }

    SUBCASE("a far source neither starts nor clears a shake")
    {
        Hero = &hero;
        EarthQuake = -0.4f;
        vec3_t distant = {1000.f, 1000.f + radius, 0.f};
        CHECK_FALSE(SetEarthQuakeAt(distant, -0.6f));
        CHECK_FALSE(SetEarthQuakeAt(distant, 0.f));
        CHECK(EarthQuake == -0.4f);
    }

    SUBCASE("a near source clears its own shake")
    {
        Hero = &hero;
        EarthQuake = -0.4f;
        vec3_t close = {1100.f, 1000.f, 0.f};
        CHECK(SetEarthQuakeAt(close, 0.f));
        CHECK(EarthQuake == 0.f);
    }

    Hero = savedHero;
    EarthQuake = savedQuake;
}

TEST_CASE("Of several sources shaking in one frame the strongest wins [gamelogic]")
{
    static CHARACTER hero;
    CHARACTER* const savedHero = Hero;
    const float savedQuake = EarthQuake;
    Vector(1000.f, 1000.f, 0.f, hero.Object.Position);
    Hero = &hero;
    vec3_t atHero = {1000.f, 1000.f, 0.f};
    ++RENDERED_FRAME;

    SUBCASE("a source whose shake has ended does not erase another's in the same frame")
    {
        CHECK(SetEarthQuakeAt(atHero, -0.4f));
        CHECK(SetEarthQuakeAt(atHero, 0.f));
        CHECK(EarthQuake == doctest::Approx(-0.4f));
    }

    SUBCASE("a stronger source replaces a weaker one, whatever the sign or order")
    {
        CHECK(SetEarthQuakeAt(atHero, 0.f));
        CHECK(SetEarthQuakeAt(atHero, 0.2f));
        CHECK(SetEarthQuakeAt(atHero, -0.3f));
        CHECK(SetEarthQuakeAt(atHero, 0.1f));
        CHECK(EarthQuake == doctest::Approx(-0.3f));
    }

    SUBCASE("the next frame's first source replaces the shake again")
    {
        CHECK(SetEarthQuakeAt(atHero, -0.4f));
        ++RENDERED_FRAME;
        CHECK(SetEarthQuakeAt(atHero, 0.f));
        CHECK(EarthQuake == 0.f);
    }

    SUBCASE("the first source of a frame replaces a map-wide shake, as before")
    {
        EarthQuake = -0.6f;
        CHECK(SetEarthQuakeAt(atHero, 0.1f));
        CHECK(EarthQuake == doctest::Approx(0.1f));
    }

    Hero = savedHero;
    EarthQuake = savedQuake;
}
