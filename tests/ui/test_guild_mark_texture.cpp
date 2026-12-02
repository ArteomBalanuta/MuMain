#include "stdafx.h"
#include "doctest.h"

#include "Engine/Object/ZzzInventory.h"
#include "Guild/GuildMarkTexture.h"
#include "Render/Renderer/MuRenderer.h"
#include "Render/Sprites/GlobalBitmap.h"
#include "Render/Sprites/GpuUploadSkip.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
constexpr int FirstMark = 3;
constexpr int SecondMark = 7;
constexpr int MarkCells = GuildConstants::GUILD_MARK_SIZE;
constexpr std::size_t BytesPerTexel = 4;

// Palette indices of ::CreateGuildMark() and the RGBA bytes it gives them.
constexpr BYTE EmptyCell = 0;
constexpr BYTE RedCell = 4;
constexpr BYTE GreenCell = 8;
constexpr std::array<std::uint8_t, 4> Red = {255, 0, 0, 255};
constexpr std::array<std::uint8_t, 4> Green = {0, 255, 0, 255};
constexpr std::uint8_t BlendedEmptyAlpha = 0;
constexpr std::uint8_t WindowEmptyAlpha = 128;

// Counts the texture updates queued through it.
class TextureUpdateRecorder final : public mu::IMuRenderer
{
public:
    void RenderQuad2D(std::span<const mu::Vertex2D>, std::uint32_t) override {}
    void RenderTriangles(std::span<const mu::Vertex3D>, std::uint32_t) override {}
    void RenderQuad3D(std::span<const mu::Vertex3D>, std::uint32_t) override {}
    void RenderQuadStrip(std::span<const mu::Vertex3D>, std::uint32_t) override {}
    void SetBlendMode(mu::BlendMode) override {}
    void DisableBlend() override {}
    void SetDepthTest(bool) override {}
    void SetFog(const mu::FogParams&) override {}
    void BeginScene(int, int, int, int) override {}
    void EndScene() override {}
    void Begin2DPass() override {}
    void End2DPass() override {}
    void ClearScreen() override {}
    void RenderLines(std::span<const mu::Vertex3D>, std::uint32_t) override {}

    void QueueTextureUpdate(std::uint32_t textureId, const void* pixels, std::uint32_t width,
                            std::uint32_t height) override
    {
        updatedTextures.push_back(textureId);
        const auto* bytes = static_cast<const std::uint8_t*>(pixels);
        lastPixels.assign(bytes, bytes + static_cast<std::size_t>(width) * height * BytesPerTexel);
    }

    std::vector<std::uint32_t> updatedTextures;
    std::vector<std::uint8_t> lastPixels;
};

// Loads textures without a GPU, routes GetRenderer() to the recorder and restores the marks the test changes.
class MarkTextureScope
{
public:
    MarkTextureScope()
    {
        Bitmaps.UnloadAllImages();
        Render::Sprites::SetGpuUploadsSkipped(true);
        mu::SetRendererOverride(&recorder);
        std::memcpy(savedMarks.data(), GuildMark, sizeof(MARK_t) * savedMarks.size());
    }
    ~MarkTextureScope()
    {
        std::memcpy(GuildMark, savedMarks.data(), sizeof(MARK_t) * savedMarks.size());
        mu::SetRendererOverride(nullptr);
        Bitmaps.UnloadAllImages();
        Render::Sprites::SetGpuUploadsSkipped(false);
    }
    MarkTextureScope(const MarkTextureScope&) = delete;
    MarkTextureScope& operator=(const MarkTextureScope&) = delete;

    TextureUpdateRecorder recorder;

private:
    std::array<MARK_t, SecondMark + 1> savedMarks{};
};

void FillMark(int markIndex, BYTE paletteIndex)
{
    std::memset(GuildMark[markIndex].Mark, paletteIndex, MarkCells);
}

std::array<std::uint8_t, 4> Texel(const std::uint8_t* pixels, int cell)
{
    std::array<std::uint8_t, 4> texel{};
    std::memcpy(texel.data(), pixels + static_cast<std::size_t>(cell) * BytesPerTexel, texel.size());
    return texel;
}

const std::uint8_t* BitmapPixels(int bitmapIndex)
{
    const BITMAP_t* bitmap = Bitmaps.FindTexture(static_cast<GLuint>(bitmapIndex));
    REQUIRE(bitmap != nullptr);
    return bitmap->Buffer;
}
} // namespace

TEST_CASE("Two guild marks drawn in one frame each get a texture of their own [ui][guild]")
{
    MarkTextureScope scope;
    FillMark(FirstMark, RedCell);
    FillMark(SecondMark, GreenCell);

    const int first = Guild::MarkTexture::Prepare(FirstMark, true);
    const int second = Guild::MarkTexture::Prepare(SecondMark, true);

    CHECK(first != second);
    CHECK(first != BITMAP_GUILD);
    CHECK(second != BITMAP_GUILD);
    CHECK(Texel(BitmapPixels(first), 0) == Red);
    CHECK(Texel(BitmapPixels(second), 0) == Green);
}

TEST_CASE("A guild mark keeps one texture for the cloak and another for a window [ui][guild]")
{
    MarkTextureScope scope;
    FillMark(FirstMark, EmptyCell);
    GuildMark[FirstMark].Mark[1] = RedCell;

    const int blended = Guild::MarkTexture::Prepare(FirstMark, true);
    const int window = Guild::MarkTexture::Prepare(FirstMark, false);

    CHECK(blended != window);
    CHECK(Guild::MarkTexture::Prepare(FirstMark, true) == blended);
    CHECK(Guild::MarkTexture::Prepare(FirstMark, false) == window);
    // CreateGuildMark's colours: an empty cell is invisible on a cloak and half-transparent black in a window.
    CHECK(Texel(BitmapPixels(blended), 0) == std::array<std::uint8_t, 4>{0, 0, 0, BlendedEmptyAlpha});
    CHECK(Texel(BitmapPixels(window), 0) == std::array<std::uint8_t, 4>{0, 0, 0, WindowEmptyAlpha});
    CHECK(Texel(BitmapPixels(blended), 1) == Red);
    CHECK(Texel(BitmapPixels(window), 1) == Red);
}

TEST_CASE("An unchanged guild mark queues no texture update, a changed one queues one [ui][guild]")
{
    MarkTextureScope scope;
    FillMark(FirstMark, RedCell);
    const int texture = Guild::MarkTexture::Prepare(FirstMark, true);
    REQUIRE(texture != BITMAP_GUILD);

    CHECK(Guild::MarkTexture::Prepare(FirstMark, true) == texture);
    CHECK(Guild::MarkTexture::Prepare(FirstMark, true) == texture);
    CHECK(scope.recorder.updatedTextures.empty());

    GuildMark[FirstMark].Mark[MarkCells - 1] = GreenCell;
    CHECK(Guild::MarkTexture::Prepare(FirstMark, true) == texture);
    CHECK(Guild::MarkTexture::Prepare(FirstMark, true) == texture);

    REQUIRE(scope.recorder.updatedTextures.size() == 1);
    CHECK(scope.recorder.updatedTextures[0] == static_cast<std::uint32_t>(texture));
    REQUIRE(scope.recorder.lastPixels.size() == MarkCells * BytesPerTexel);
    CHECK(Texel(scope.recorder.lastPixels.data(), 0) == Red);
    CHECK(Texel(scope.recorder.lastPixels.data(), MarkCells - 1) == Green);
    CHECK(Texel(BitmapPixels(texture), MarkCells - 1) == Green);
}

TEST_CASE("A guild mark texture is built again after the bitmaps are unloaded [ui][guild]")
{
    MarkTextureScope scope;
    FillMark(FirstMark, RedCell);
    REQUIRE(Guild::MarkTexture::Prepare(FirstMark, true) != BITMAP_GUILD);

    Bitmaps.UnloadAllImages();
    FillMark(SecondMark, GreenCell);
    // The second mark may take the index the first one had.
    const int second = Guild::MarkTexture::Prepare(SecondMark, true);
    const int first = Guild::MarkTexture::Prepare(FirstMark, true);

    CHECK(first != second);
    CHECK(Texel(BitmapPixels(first), 0) == Red);
    CHECK(Texel(BitmapPixels(second), 0) == Green);
}

TEST_CASE("A guild mark index outside the marks gives BITMAP_GUILD [ui][guild]")
{
    MarkTextureScope scope;
    const std::size_t loaded = Bitmaps.GetNumberOfTexture();

    CHECK(Guild::MarkTexture::Prepare(-1, true) == BITMAP_GUILD);
    CHECK(Guild::MarkTexture::Prepare(-1, false) == BITMAP_GUILD);
    CHECK(Guild::MarkTexture::Prepare(MAX_MARKS, true) == BITMAP_GUILD);

    CHECK(Bitmaps.GetNumberOfTexture() == loaded);
    CHECK(scope.recorder.updatedTextures.empty());
}
