#include "stdafx.h"

#include "Network/Server/PacketBounds.h"

#include <algorithm>
#include <cstddef>

namespace Network::PacketBounds
{
namespace
{
constexpr std::size_t ShortHeadCodeOffset = offsetof(PBMSG_HEADER, HeadCode);
constexpr std::size_t LongHeadCodeOffset = offsetof(PWMSG_HEADER, HeadCode);

// Blood Castle (0xFF) and Chaos Castle (0xFE) send their score as a 0x93 packet too, with a count of 200 or more
// (which CSDevilSquareMatch::SetMatchResult ignores) followed by exactly one result.
constexpr int FirstEventScoreCount = 200;
constexpr std::size_t EventScoreResults = 1;

// Whether the packet holds a `headerSize`-byte header followed by `count` entries of `entrySize` bytes.
bool HoldsEntries(std::span<const BYTE> packet, std::size_t headerSize, std::size_t count, std::size_t entrySize)
{
    return packet.size() >= headerSize && (packet.size() - headerSize) / entrySize >= count;
}

// Whether the packet holds the byte `bytesAfterHeadCode` bytes after its head code.
bool HoldsByteAfterHeadCode(std::span<const BYTE> packet, std::size_t bytesAfterHeadCode)
{
    if (packet.empty())
    {
        return false;
    }

    // C1 and C3 have a one-byte size, C2 and C4 a two-byte one.
    const bool shortHeader = packet[0] % 2 == 1;
    const std::size_t headCodeOffset = shortHeader ? ShortHeadCodeOffset : LongHeadCodeOffset;
    return packet.size() > headCodeOffset + bytesAfterHeadCode;
}
} // namespace

bool HasHeadCode(std::span<const BYTE> packet)
{
    return HoldsByteAfterHeadCode(packet, 0);
}

bool HasSubCode(std::span<const BYTE> packet)
{
    return HoldsByteAfterHeadCode(packet, 1);
}

std::optional<int> CharacterListEntryCount(std::span<const BYTE> packet)
{
    constexpr std::size_t HeaderSize = sizeof(PHEADER_DEFAULT_CHARACTER_LIST);
    if (packet.size() < HeaderSize)
    {
        return std::nullopt;
    }

    const auto* list = reinterpret_cast<const PHEADER_DEFAULT_CHARACTER_LIST*>(packet.data());
    const int declaredCount = list->CharacterCount;
    if (!HoldsEntries(packet, HeaderSize, declaredCount, sizeof(PRECEIVE_CHARACTER_LIST_EXTENDED)))
    {
        return std::nullopt;
    }

    return std::min(declaredCount, MAX_CHARACTERS_PER_ACCOUNT);
}

bool HoldsDevilSquareRanks(std::span<const BYTE> packet)
{
    constexpr std::size_t HeaderSize = offsetof(PDEVILRANK, m_byRank);
    if (packet.size() < HeaderSize)
    {
        return false;
    }

    const auto* rank = reinterpret_cast<const PDEVILRANK*>(packet.data());
    const std::size_t results = rank->m_Count >= FirstEventScoreCount ? EventScoreResults : std::size_t{rank->m_Count};
    return HoldsEntries(packet, HeaderSize, results, sizeof(MatchResult));
}
} // namespace Network::PacketBounds
