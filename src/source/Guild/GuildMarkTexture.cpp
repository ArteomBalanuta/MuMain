#include "stdafx.h"
#include "Guild/GuildMarkTexture.h"

#include "Engine/Object/ZzzInventory.h"
#include "Guild/GuildConstants.h"
#include "Render/Renderer/MuRenderer.h"
#include "Render/Sprites/GlobalBitmap.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>

namespace
{
// One texel per cell, GUILD_MARK_PIXELS on a side: the size of BITMAP_GUILD.
constexpr int MarkSide = GuildConstants::GUILD_MARK_PIXELS;
constexpr std::size_t BytesPerTexel = 4; // RGBA8
using MarkCells = std::array<BYTE, GuildConstants::GUILD_MARK_SIZE>;
using MarkPixels = std::array<std::uint8_t, GuildConstants::GUILD_MARK_SIZE * BytesPerTexel>;

// ::CreateGuildMark()'s MarkColor[] (bytes R, G, B in memory order).
struct Rgb
{
    std::uint8_t r, g, b;
};
constexpr int PaletteSize = 16;
constexpr std::array<Rgb, PaletteSize> Palette = {{
    {0, 0, 0},
    {0, 0, 0},
    {128, 128, 128},
    {255, 255, 255},
    {255, 0, 0},
    {255, 128, 0},
    {255, 255, 0},
    {128, 255, 0},
    {0, 255, 0},
    {0, 255, 128},
    {0, 255, 255},
    {0, 128, 255},
    {0, 0, 255},
    {128, 0, 255},
    {255, 0, 255},
    {255, 0, 128},
}};
constexpr std::uint8_t OpaqueAlpha = 255;
// Palette index 0: invisible on a cloak (blend), half-transparent black in a window.
constexpr std::uint8_t BlendedEmptyAlpha = 0;
constexpr std::uint8_t WindowEmptyAlpha = 128;

// The texture of one (mark, blend) pair: the bitmap it was built into and the cells it shows.
struct MarkBitmap
{
    GLuint bitmapIndex = BITMAP_UNKNOWN;
    // The bitmap's name, which tells it apart from another texture that took the index after it was unloaded.
    std::wstring name;
    MarkCells cells{};
};

std::unordered_map<int, MarkBitmap> s_markBitmaps;

[[nodiscard]] int MarkBitmapKey(int markIndex, bool blend)
{
    return markIndex * 2 + (blend ? 1 : 0);
}

[[nodiscard]] std::wstring MarkBitmapName(int markIndex, bool blend)
{
    return L"Guild\\Mark\\" + std::to_wstring(markIndex) + (blend ? L"\\Blend" : L"\\Window");
}

[[nodiscard]] MarkPixels BuildPixels(const MarkCells& cells, bool blend)
{
    const std::uint8_t emptyAlpha = blend ? BlendedEmptyAlpha : WindowEmptyAlpha;
    MarkPixels pixels{};
    for (std::size_t cell = 0; cell < cells.size(); ++cell)
    {
        const int paletteIndex = cells[cell] & GuildConstants::MARK_NIBBLE_MASK;
        const Rgb& color = Palette[static_cast<std::size_t>(paletteIndex)];
        std::uint8_t* texel = &pixels[cell * BytesPerTexel];
        texel[0] = color.r;
        texel[1] = color.g;
        texel[2] = color.b;
        texel[3] = paletteIndex == 0 ? emptyAlpha : OpaqueAlpha;
    }
    return pixels;
}

// The pair's bitmap while it is still loaded: Bitmaps.UnloadAllImages() drops it, and its index can go to
// another texture.
[[nodiscard]] BITMAP_t* LoadedBitmap(const MarkBitmap& markBitmap)
{
    if (markBitmap.bitmapIndex == BITMAP_UNKNOWN)
    {
        return nullptr;
    }
    BITMAP_t* bitmap = Bitmaps.FindTexture(markBitmap.bitmapIndex);
    if (bitmap == nullptr || markBitmap.name != bitmap->FileName)
    {
        return nullptr;
    }
    return bitmap;
}

[[nodiscard]] bool Build(MarkBitmap& markBitmap, const MarkCells& cells, bool blend)
{
    const MarkPixels pixels = BuildPixels(cells, blend);
    constexpr bool HasAlpha = true;
    markBitmap.bitmapIndex =
        Bitmaps.LoadImagePixels(markBitmap.name, pixels, MarkSide, MarkSide, HasAlpha, GL_NEAREST, GL_CLAMP_TO_EDGE);
    markBitmap.cells = cells;
    return markBitmap.bitmapIndex != BITMAP_UNKNOWN;
}

void Rebuild(MarkBitmap& markBitmap, BITMAP_t& bitmap, const MarkCells& cells, bool blend)
{
    const MarkPixels pixels = BuildPixels(cells, blend);
    // The bitmap keeps its pixels (LoadImagePixels with alpha): they stay the ones the texture shows.
    std::memcpy(bitmap.Buffer, pixels.data(), pixels.size());
    mu::GetRenderer().QueueTextureUpdate(markBitmap.bitmapIndex, pixels.data(), MarkSide, MarkSide);
    markBitmap.cells = cells;
}
} // namespace

namespace Guild::MarkTexture
{
int Prepare(int markIndex, bool blend)
{
    if (markIndex < 0 || markIndex >= MAX_MARKS)
    {
        return BITMAP_GUILD;
    }

    MarkCells cells;
    std::memcpy(cells.data(), GuildMark[markIndex].Mark, cells.size());

    auto [found, inserted] = s_markBitmaps.try_emplace(MarkBitmapKey(markIndex, blend));
    MarkBitmap& markBitmap = found->second;
    if (inserted)
    {
        markBitmap.name = MarkBitmapName(markIndex, blend);
    }

    BITMAP_t* bitmap = LoadedBitmap(markBitmap);
    if (bitmap == nullptr)
    {
        return Build(markBitmap, cells, blend) ? static_cast<int>(markBitmap.bitmapIndex) : BITMAP_GUILD;
    }
    if (cells != markBitmap.cells)
    {
        Rebuild(markBitmap, *bitmap, cells, blend);
    }
    return static_cast<int>(markBitmap.bitmapIndex);
}
} // namespace Guild::MarkTexture
