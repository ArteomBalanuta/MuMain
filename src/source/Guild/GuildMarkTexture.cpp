#include "stdafx.h"
#include "Guild/GuildMarkTexture.h"

#include "Engine/Object/ZzzInventory.h"

namespace Guild::MarkTexture
{
int Prepare(int markIndex, bool blend)
{
    // TODO(contract-stub): a texture per (mark, blend), uploaded only when the mark changes.
    ::CreateGuildMark(markIndex, blend);
    return BITMAP_GUILD;
}
} // namespace Guild::MarkTexture
