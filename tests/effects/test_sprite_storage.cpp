#include "stdafx.h"
#include "doctest.h"

#include "Core/Utilities/Log/MuLogger.h"
#include "Render/Effects/EffectDraw.h"
#include "Render/Effects/ZzzEffect.h"

#include <spdlog/sinks/ostream_sink.h>

#include <algorithm>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace
{
using Render::EffectDrawing::SpriteDraw;

int MakeSprite(int type, float x)
{
    vec3_t position{x, 0.f, 0.f};
    vec3_t light{1.f, 1.f, 1.f};
    return CreateSprite(type, position, 1.f, light, nullptr);
}

// Where each drawn sprite stood: the tests place sprite k at x = k.
struct RecordingDrawer final : Render::EffectDrawing::EffectDrawer
{
    std::vector<float> drawnAt;
    void SetState(const Render::EffectDrawing::EffectState&) override {}
    void DrawSprite(const SpriteDraw& draw) override { drawnAt.push_back(draw.position[0]); }
    void DrawQuads(const Render::EffectDrawing::QuadsDraw&) override {}
    void DrawDecal(const Render::EffectDrawing::DecalDraw&) override {}
    void DrawCircle(const Render::EffectDrawing::CircleDraw&) override {}
    void DrawPlane(const Render::EffectDrawing::PlaneDraw&) override {}
};

// The lines the "render" log gets while it lives.
class RenderLogLines
{
public:
    RenderLogLines()
        : m_logger(mu::log::Get("render")), m_sink(std::make_shared<spdlog::sinks::ostream_sink_st>(m_text))
    {
        m_logger->sinks().push_back(m_sink);
    }

    ~RenderLogLines()
    {
        std::vector<spdlog::sink_ptr>& sinks = m_logger->sinks();
        sinks.erase(std::remove(sinks.begin(), sinks.end(), m_sink), sinks.end());
    }

    RenderLogLines(const RenderLogLines&) = delete;
    RenderLogLines& operator=(const RenderLogLines&) = delete;

    std::vector<std::string> With(const std::string& part) const
    {
        std::vector<std::string> found;
        std::istringstream lines(m_text.str());
        std::string line;
        while (std::getline(lines, line))
        {
            if (line.find(part) != std::string::npos)
                found.push_back(line);
        }
        return found;
    }

private:
    std::ostringstream m_text;
    std::shared_ptr<spdlog::logger> m_logger;
    spdlog::sink_ptr m_sink;
};
} // namespace

TEST_CASE("Sprites made in a frame take the slots in order, a slot freed meanwhile is not looked for [effects][sprites]")
{
    ClearSprites();
    int inOrder = 0;
    for (int k = 0; k < MAX_SPRITES; ++k)
    {
        inOrder += MakeSprite(BITMAP_LIGHT, static_cast<float>(k)) == k ? 1 : 0;
        // The sprite before this one ends (its owner was removed): its slot stays out of this frame's.
        if (k > 0)
            Sprites[k - 1].Live = false;
    }
    CHECK(inOrder == MAX_SPRITES);
    CHECK(Sprites[MAX_SPRITES - 1].Live);

    ClearSprites();
    CHECK_FALSE(Sprites[MAX_SPRITES - 1].Live);
    CHECK(MakeSprite(BITMAP_LIGHT, 0.f) == 0);
    ClearSprites();
}

TEST_CASE("A frame's draw visits only the slots made in it and skips a removed sprite [effects][sprites]")
{
    constexpr int kStale = 500;
    ClearSprites();
    REQUIRE(MakeSprite(BITMAP_LIGHT, 0.f) == 0);
    REQUIRE(MakeSprite(BITMAP_LIGHT, 1.f) == 1);
    REQUIRE(MakeSprite(BITMAP_LIGHT, 2.f) == 2);
    Sprites[1].Live = false;
    // A slot beyond this frame's that still says Live is no sprite of this frame.
    Sprites[kStale].Live = true;
    Sprites[kStale].Type = BITMAP_LIGHT;
    Sprites[kStale].Position[0] = static_cast<float>(kStale);

    RecordingDrawer drawer;
    Render::EffectDrawing::SetEffectDrawer(&drawer);
    BeginSpriteDraws();
    RenderSprites();
    Render::EffectDrawing::SetEffectDrawer(nullptr);

    CHECK(drawer.drawnAt == std::vector<float>{0.f, 2.f});
    CHECK_FALSE(SpritesDrawnThisFrame()[kStale]);
    Sprites[kStale].Live = false;
    ClearSprites();
    BeginSpriteDraws();
}

TEST_CASE("A sprite past the storage in a frame is not created and the frame reports it once [effects][sprites]")
{
    ClearSprites();
    for (int k = 0; k < MAX_SPRITES; ++k)
        REQUIRE(MakeSprite(BITMAP_LIGHT, static_cast<float>(k)) == k);

    RenderLogLines log;
    CHECK(MakeSprite(BITMAP_SPARK, -1.f) == static_cast<int>(false));
    CHECK(MakeSprite(BITMAP_SPARK, -2.f) == static_cast<int>(false));
    int overwritten = 0;
    for (int i = 0; i < MAX_SPRITES; ++i)
        overwritten += Sprites[i].Type == BITMAP_SPARK ? 1 : 0;
    CHECK(overwritten == 0);

    ClearSprites();
    const std::vector<std::string> reports = log.With("sprites were not created");
    REQUIRE(reports.size() == 1);
    CHECK(reports[0].find("2 sprites") != std::string::npos);

    // A frame that stays within the storage reports nothing.
    for (int k = 0; k < MAX_SPRITES; ++k)
        MakeSprite(BITMAP_LIGHT, static_cast<float>(k));
    ClearSprites();
    CHECK(log.With("sprites were not created").size() == 1);
}
