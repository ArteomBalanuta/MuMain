#pragma once

// The textures that show guild marks (GuildMark[], MARK_t::Mark) on cloaks and in windows.
namespace Guild::MarkTexture
{
// The bitmap index that draws GuildMark[markIndex]'s emblem, for BindTexture() and RenderBitmap() where BITMAP_GUILD
// was used. blend = true makes palette index 0 fully transparent (cloak emblems); false makes it half-transparent
// black (the trade window), the colours ::CreateGuildMark() gives them. Each (markIndex, blend) pair keeps a texture
// of its own, built the first time it is asked for and rebuilt only when that mark's cells change, so marks drawn in
// the same frame each show their own emblem. BITMAP_GUILD when markIndex is outside 0..MAX_MARKS-1.
int Prepare(int markIndex, bool blend);
} // namespace Guild::MarkTexture
