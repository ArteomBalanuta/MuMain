#include <SDL3_ttf/SDL_ttf.h>

#include <doctest.h>

#include "Render/Text/SdlTtfTextCache.h"

#include <string>

namespace
{
constexpr const char* kMarkProperty = "mu.test.sdl_ttf_text_cache.mark";

// A mark survives only on the TTF_Text that received it, so a recreated text for the same string reads as unmarked.
void Mark(TTF_Text* text, Sint64 mark)
{
    SDL_SetNumberProperty(TTF_GetTextProperties(text), kMarkProperty, mark);
}

Sint64 MarkOf(TTF_Text* text)
{
    return SDL_GetNumberProperty(TTF_GetTextProperties(text), kMarkProperty, 0);
}

TTF_Text* PrepareMarked(Render::Text::SdlTtfTextCache& cache, TTF_Font* font, const char* utf8, Sint64 mark)
{
    TTF_Text* text = cache.Prepare(font, utf8).text;
    REQUIRE(text != nullptr);
    Mark(text, mark);
    return text;
}

Sint64 PreparedMark(Render::Text::SdlTtfTextCache& cache, TTF_Font* font, const char* utf8)
{
    TTF_Text* text = cache.Prepare(font, utf8).text;
    REQUIRE(text != nullptr);
    return MarkOf(text);
}

struct TtfFixture
{
    TtfFixture()
    {
        initialized = TTF_Init();
        if (initialized)
            font = TTF_OpenFont(MU_TEST_FONT_PATH, 14.0f);
        if (font != nullptr)
            engine = TTF_CreateSurfaceTextEngine();
    }

    ~TtfFixture()
    {
        if (engine != nullptr)
            TTF_DestroySurfaceTextEngine(engine);
        if (font != nullptr)
            TTF_CloseFont(font);
        if (initialized)
            TTF_Quit();
    }

    bool initialized = false;
    TTF_Font* font = nullptr;
    TTF_TextEngine* engine = nullptr;
};
}

TEST_CASE("recurring font and string reuse one configured text [text][sdl_ttf_text_cache]")
{
    TtfFixture fixture;
    REQUIRE(fixture.engine != nullptr);
    Render::Text::SdlTtfTextCache cache(fixture.engine, 4);
    auto first = cache.Prepare(fixture.font, "Character");
    auto second = cache.Prepare(fixture.font, "Character");

    REQUIRE(first.text != nullptr);
    CHECK(first.width > 0);
    CHECK(first.height > 0);
    CHECK(second.text == first.text);
    CHECK(second.width == first.width);
    CHECK(second.height == first.height);
    CHECK(cache.Size() == 1);
}

TEST_CASE("a full cache evicts a single entry and stays bounded [text][sdl_ttf_text_cache]")
{
    TtfFixture fixture;
    REQUIRE(fixture.engine != nullptr);
    Render::Text::SdlTtfTextCache cache(fixture.engine, 2);
    cache.Prepare(fixture.font, "one");
    cache.Prepare(fixture.font, "two");
    CHECK(cache.Size() == 2);
    cache.Prepare(fixture.font, "three");
    CHECK(cache.Size() == 2);
}

TEST_CASE("the least recently used entry is the one evicted [text][sdl_ttf_text_cache]")
{
    TtfFixture fixture;
    REQUIRE(fixture.engine != nullptr);
    Render::Text::SdlTtfTextCache cache(fixture.engine, 3);
    PrepareMarked(cache, fixture.font, "alpha", 1);
    PrepareMarked(cache, fixture.font, "beta", 2);
    PrepareMarked(cache, fixture.font, "gamma", 3);
    CHECK(PreparedMark(cache, fixture.font, "alpha") == 1);

    PrepareMarked(cache, fixture.font, "delta", 4);
    CHECK(cache.Size() == 3);
    CHECK(PreparedMark(cache, fixture.font, "alpha") == 1);
    CHECK(PreparedMark(cache, fixture.font, "gamma") == 3);
    CHECK(PreparedMark(cache, fixture.font, "delta") == 4);
    CHECK(PreparedMark(cache, fixture.font, "beta") == 0);
    CHECK(cache.Size() == 3);
}

TEST_CASE("an entry used between capacity other strings stays cached [text][sdl_ttf_text_cache]")
{
    TtfFixture fixture;
    REQUIRE(fixture.engine != nullptr);
    constexpr std::size_t capacity = 4;
    Render::Text::SdlTtfTextCache cache(fixture.engine, capacity);
    TTF_Text* kept = PrepareMarked(cache, fixture.font, "Guild Master", 7);

    for (std::size_t i = 0; i < capacity * 3; ++i)
    {
        const std::string timer = "Timer " + std::to_string(i);
        REQUIRE(cache.Prepare(fixture.font, timer).text != nullptr);
        CHECK(cache.Prepare(fixture.font, "Guild Master").text == kept);
    }
    CHECK(PreparedMark(cache, fixture.font, "Guild Master") == 7);
}

TEST_CASE("size never exceeds the capacity [text][sdl_ttf_text_cache]")
{
    TtfFixture fixture;
    REQUIRE(fixture.engine != nullptr);
    constexpr std::size_t capacity = 4;
    Render::Text::SdlTtfTextCache cache(fixture.engine, capacity);

    for (std::size_t i = 0; i < capacity * 5; ++i)
    {
        const std::string label = "Label " + std::to_string(i);
        REQUIRE(cache.Prepare(fixture.font, label).text != nullptr);
        CHECK(cache.Size() == (i < capacity ? i + 1 : capacity));
    }
}

TEST_CASE("the same text in another font is a separate entry [text][sdl_ttf_text_cache]")
{
    TtfFixture fixture;
    REQUIRE(fixture.engine != nullptr);
    TTF_Font* bigFont = TTF_OpenFont(MU_TEST_FONT_PATH, 20.0f);
    REQUIRE(bigFont != nullptr);
    {
        Render::Text::SdlTtfTextCache cache(fixture.engine, 4);
        auto small = cache.Prepare(fixture.font, "Name");
        auto big = cache.Prepare(bigFont, "Name");
        REQUIRE(small.text != nullptr);
        REQUIRE(big.text != nullptr);
        CHECK(big.text != small.text);
        CHECK(big.height > small.height);
        CHECK(cache.Size() == 2);
        CHECK(cache.Prepare(fixture.font, "Name").text == small.text);
        CHECK(cache.Size() == 2);
    }
    TTF_CloseFont(bigFont);
}

TEST_CASE("clear and reset drop every entry and the cache refills afterwards [text][sdl_ttf_text_cache]")
{
    TtfFixture fixture;
    REQUIRE(fixture.engine != nullptr);
    Render::Text::SdlTtfTextCache cache(fixture.engine, 4);
    PrepareMarked(cache, fixture.font, "one", 1);
    PrepareMarked(cache, fixture.font, "two", 2);
    CHECK(cache.Size() == 2);

    cache.Clear();
    CHECK(cache.Size() == 0);
    CHECK(PreparedMark(cache, fixture.font, "one") == 0);
    CHECK(cache.Size() == 1);

    cache.Reset(nullptr);
    CHECK(cache.Size() == 0);
    CHECK(cache.Prepare(fixture.font, "one").text == nullptr);

    cache.Reset(fixture.engine);
    PrepareMarked(cache, fixture.font, "one", 3);
    CHECK(PreparedMark(cache, fixture.font, "one") == 3);
    CHECK(cache.Size() == 1);
}

TEST_CASE("zero capacity uses a transient text without retaining it [text][sdl_ttf_text_cache]")
{
    TtfFixture fixture;
    REQUIRE(fixture.engine != nullptr);
    Render::Text::SdlTtfTextCache cache(fixture.engine, 0);
    auto prepared = cache.Prepare(fixture.font, "transient");
    REQUIRE(prepared.text != nullptr);
    CHECK(prepared.transient != nullptr);
    CHECK(cache.Size() == 0);
}
