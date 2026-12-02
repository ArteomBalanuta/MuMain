// Size checks for game-server packets, made before anything reads a packet's layout.
#pragma once

#include <optional>
#include <span>

#include "Network/Server/WSclient.h"

namespace Network::PacketBounds
{
// Whether the packet reaches its head code: byte 2 of a C1/C3 packet, byte 3 of a C2/C4 packet.
[[nodiscard]] bool HasHeadCode(std::span<const BYTE> packet);

// Whether the packet reaches the subcode after its head code: byte 3 of a C1/C3 packet, byte 4 of a C2/C4 packet.
[[nodiscard]] bool HasSubCode(std::span<const BYTE> packet);

// How many entries of the character list (C1 F3 00) to read: its CharacterCount, capped at the account's
// MAX_CHARACTERS_PER_ACCOUNT slots. nullopt when the packet ends before its header or before its CharacterCount
// entries do.
[[nodiscard]] std::optional<int> CharacterListEntryCount(std::span<const BYTE> packet);

// Whether the Devil Square rank packet (C1 93) holds its header and its m_Count results. A count of 200 or more is
// a Blood Castle (0xFF) or Chaos Castle (0xFE) score instead, which holds exactly one result.
[[nodiscard]] bool HoldsDevilSquareRanks(std::span<const BYTE> packet);
} // namespace Network::PacketBounds
