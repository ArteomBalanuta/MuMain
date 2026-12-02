// doctest unit tests for the game-server packet size checks: a packet shorter than its header, or than the
// entries it declares, is dropped before anything reads it.
//
// Run: ctest --test-dir <build directory> --build-config Release -R "packet_bounds"

#include "stdafx.h"
#include "doctest.h"

#include "Engine/Object/ZzzCharacter.h"
#include "GameLogic/Events/MatchEvent.h"
#include "Network/IncomingPacketQueue.h"
#include "Network/Server/PacketBounds.h"
#include "Network/Server/WSclient.h"
#include "../data/LogCapture.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <span>
#include <vector>

void ReceiveCharacterListExtended(std::span<const BYTE> Packet);
void ReceiveDevilSquareRank(std::span<const BYTE> ReceiveBuffer);

namespace
{
constexpr std::int32_t GameServerHandle = 7;
constexpr BYTE ShortHeader = 0xC1;
constexpr BYTE LongHeader = 0xC2;
constexpr BYTE AnyHeadCode = 0x0F;
constexpr BYTE CharacterListHeadCode = 0xF3;
constexpr BYTE DevilSquareRankHeadCode = 0x93;
constexpr std::size_t CharacterListHeaderSize = sizeof(PHEADER_DEFAULT_CHARACTER_LIST);
constexpr std::size_t CharacterEntrySize = sizeof(PRECEIVE_CHARACTER_LIST_EXTENDED);
constexpr std::size_t RankHeaderSize = offsetof(PDEVILRANK, m_byRank);
constexpr int RankSlots = 11;
// A C1 packet's size is one byte, so it holds at most 10 results after the rank header.
constexpr int ShortPacketRanks = static_cast<int>((UINT8_MAX - RankHeaderSize) / sizeof(MatchResult));
static_assert(ShortPacketRanks == 10);
// Blood Castle and Chaos Castle send their score under head code 0x93 too: a count of 0xFF or 0xFE, then one result.
constexpr BYTE BloodCastleCount = 0xFF;
constexpr BYTE ChaosCastleCount = 0xFE;
constexpr int FirstCastleCount = 200;
constexpr std::size_t CastleScorePacketSize = 29;
static_assert(RankHeaderSize + sizeof(MatchResult) == CastleScorePacketSize);
constexpr int AccountSlots = MAX_CHARACTERS_PER_ACCOUNT;
constexpr BYTE OverflowFill = 0xAB;

// A packet of exactly `size` bytes on the heap, as the incoming packet queue holds it.
std::unique_ptr<PacketInfo> QueuedPacket(BYTE header, std::int32_t size)
{
    auto packet = std::make_unique<PacketInfo>();
    packet->ReceiveBuffer = std::make_unique<std::uint8_t[]>(size);
    packet->ConnectionHandle = GameServerHandle;
    packet->Size = size;
    const std::uint8_t content[] = {header, static_cast<std::uint8_t>(size), AnyHeadCode, AnyHeadCode};
    std::copy_n(content, std::min<std::size_t>(size, std::size(content)), packet->ReceiveBuffer.get());
    return packet;
}

// No game-server connection: a packet that passes the size check stops at the connection filter.
struct NoGameServerScope
{
    Connection* previous = SocketClient;

    NoGameServerScope() { SocketClient = nullptr; }
    ~NoGameServerScope() { SocketClient = previous; }

    NoGameServerScope(const NoGameServerScope&) = delete;
    NoGameServerScope& operator=(const NoGameServerScope&) = delete;
};

bool DroppedAsShort(BYTE header, std::int32_t size)
{
    NoGameServerScope scope;
    LogCapture log("network");
    const auto packet = QueuedPacket(header, size);
    ProcessPacketCallback(packet.get());
    return !log.LineWith("shorter than its header").empty();
}

// A character list (C1 F3 00) declaring `declaredCount` characters and holding `heldCount` entries.
std::vector<BYTE> CharacterList(int declaredCount, int heldCount)
{
    std::vector<BYTE> packet(CharacterListHeaderSize + heldCount * CharacterEntrySize);
    auto* list = reinterpret_cast<PHEADER_DEFAULT_CHARACTER_LIST*>(packet.data());
    list->Header.Code = ShortHeader;
    list->Header.Size = static_cast<BYTE>(packet.size());
    list->Header.HeadCode = CharacterListHeadCode;
    list->CharacterCount = static_cast<BYTE>(declaredCount);
    for (int i = 0; i < heldCount; ++i)
    {
        BYTE* entry = packet.data() + CharacterListHeaderSize + i * CharacterEntrySize;
        reinterpret_cast<PRECEIVE_CHARACTER_LIST_EXTENDED*>(entry)->Index = static_cast<BYTE>(i);
    }

    return packet;
}

// A Devil Square rank packet (C1 93) declaring `declaredCount` ranks and holding the `held` results, at most
// ShortPacketRanks of them.
std::vector<BYTE> RankPacket(int declaredCount, std::span<const MatchResult> held)
{
    std::vector<BYTE> packet(RankHeaderSize + held.size_bytes());
    auto* rank = reinterpret_cast<PDEVILRANK*>(packet.data());
    rank->Header.Code = ShortHeader;
    rank->Header.Size = static_cast<BYTE>(packet.size());
    rank->Header.HeadCode = DevilSquareRankHeadCode;
    rank->m_MyRank = 1;
    rank->m_Count = static_cast<BYTE>(declaredCount);
    if (!held.empty())
    {
        std::memcpy(packet.data() + RankHeaderSize, held.data(), held.size_bytes());
    }

    return packet;
}

std::vector<MatchResult> Results(int count)
{
    constexpr DWORD TopScore = 1000;
    constexpr int Letters = 26;
    std::vector<MatchResult> results(count);
    for (int i = 0; i < count; ++i)
    {
        results[i].m_iScore = TopScore - i;
        results[i].m_lpID[0] = static_cast<BYTE>('A' + i % Letters);
    }

    return results;
}

bool SameResults(std::span<const MatchResult> left, std::span<const MatchResult> right)
{
    return left.size() == right.size() && std::memcmp(left.data(), right.data(), left.size_bytes()) == 0;
}

// Records what the rank handler hands the running event.
class RecordingMatch : public CSBaseMatch
{
public:
    int calls = 0;
    int count = -1;
    std::vector<MatchResult> results;

    void RenderMatchTimes() override {}
    void SetMatchGameCommand(const LPPRECEIVE_MATCH_GAME_STATE) override {}
    void SetMatchResult(const int iNumDevilRank, const int, const MatchResult* pMatchResult, const int) override
    {
        ++calls;
        count = iNumDevilRank;
        const int held = iNumDevilRank >= FirstCastleCount ? 1 : std::min(iNumDevilRank, RankSlots);
        results.assign(pMatchResult, pMatchResult + held);
    }
};

struct LentMatch
{
    CSBaseMatch* previous = matchEvent::g_csMatchInfo;
    RecordingMatch match;

    LentMatch() { matchEvent::g_csMatchInfo = &match; }
    ~LentMatch() { matchEvent::g_csMatchInfo = previous; }

    LentMatch(const LentMatch&) = delete;
    LentMatch& operator=(const LentMatch&) = delete;
};

// A Devil Square event with room after its result slots, where a copy past them would land.
class GuardedDevilSquare : public CSDevilSquareMatch
{
public:
    MatchResult overflow[200]{};

    int ResultCount() const { return m_iNumResult; }
    std::span<const MatchResult> Kept() const { return {m_MatchResult, static_cast<std::size_t>(m_iNumResult)}; }

    bool OverflowUntouched() const
    {
        const auto* bytes = reinterpret_cast<const BYTE*>(overflow);
        return std::all_of(bytes, bytes + sizeof(overflow), [](BYTE b) { return b == 0; });
    }
};

// The character select screen with one character on it.
struct CharacterListScope
{
    static constexpr int Untouched = -4242;
    int previousState = CurrentProtocolState;
    CHARACTER* previousCharacters = CharactersClient;
    std::unique_ptr<CHARACTER[]> characters = std::make_unique<CHARACTER[]>(MAX_CHARACTERS_CLIENT + 1);

    CharacterListScope()
    {
        CurrentProtocolState = Untouched;
        CharactersClient = characters.get();
        characters[0].Key = 0;
        characters[0].Object.Live = true;
    }

    ~CharacterListScope()
    {
        CharactersClient = previousCharacters;
        CurrentProtocolState = previousState;
    }

    CharacterListScope(const CharacterListScope&) = delete;
    CharacterListScope& operator=(const CharacterListScope&) = delete;
};
} // namespace

TEST_CASE("A packet shorter than its header is dropped before it is read [network][packet_bounds]")
{
    for (const std::int32_t size : {1, 2})
    {
        CAPTURE(size);
        CHECK(DroppedAsShort(ShortHeader, size));
    }
    for (const std::int32_t size : {1, 2, 3})
    {
        CAPTURE(size);
        CHECK(DroppedAsShort(LongHeader, size));
    }

    CHECK_FALSE(DroppedAsShort(ShortHeader, 3));
    CHECK_FALSE(DroppedAsShort(LongHeader, 4));
}

TEST_CASE("A head code is at byte 2 of C1/C3 packets and byte 3 of C2/C4 packets [network][packet_bounds]")
{
    using Network::PacketBounds::HasHeadCode;
    for (const BYTE header : {BYTE{0xC1}, BYTE{0xC3}})
    {
        CAPTURE(static_cast<int>(header));
        const BYTE packet[] = {header, 3, AnyHeadCode};
        CHECK_FALSE(HasHeadCode(std::span(packet, 1)));
        CHECK_FALSE(HasHeadCode(std::span(packet, 2)));
        CHECK(HasHeadCode(std::span(packet, 3)));
    }
    for (const BYTE header : {BYTE{0xC2}, BYTE{0xC4}})
    {
        CAPTURE(static_cast<int>(header));
        const BYTE packet[] = {header, 0, 4, AnyHeadCode};
        CHECK_FALSE(HasHeadCode(std::span(packet, 1)));
        CHECK_FALSE(HasHeadCode(std::span(packet, 3)));
        CHECK(HasHeadCode(std::span(packet, 4)));
    }
    CHECK_FALSE(HasHeadCode({}));
}

TEST_CASE("A subcode is at byte 3 of C1/C3 packets and byte 4 of C2/C4 packets [network][packet_bounds]")
{
    using Network::PacketBounds::HasSubCode;
    constexpr BYTE AnySubCode = 0x01;
    for (const BYTE header : {BYTE{0xC1}, BYTE{0xC3}})
    {
        CAPTURE(static_cast<int>(header));
        const BYTE packet[] = {header, 4, AnyHeadCode, AnySubCode};
        CHECK_FALSE(HasSubCode(std::span(packet, 1)));
        CHECK_FALSE(HasSubCode(std::span(packet, 3)));
        CHECK(HasSubCode(std::span(packet, 4)));
    }
    for (const BYTE header : {BYTE{0xC2}, BYTE{0xC4}})
    {
        CAPTURE(static_cast<int>(header));
        const BYTE packet[] = {header, 0, 5, AnyHeadCode, AnySubCode};
        CHECK_FALSE(HasSubCode(std::span(packet, 1)));
        CHECK_FALSE(HasSubCode(std::span(packet, 4)));
        CHECK(HasSubCode(std::span(packet, 5)));
    }
    CHECK_FALSE(HasSubCode({}));
}

TEST_CASE("A character list shorter than its count changes nothing [network][packet_bounds]")
{
    CharacterListScope scope;
    LogCapture log("network");
    const auto packet = CharacterList(255, 1);

    ReceiveCharacterListExtended(packet);

    CHECK(CurrentProtocolState == CharacterListScope::Untouched);
    CHECK(CharactersClient[0].Object.Live);
    CHECK_FALSE(log.LineWith("Character list packet shorter").empty());
}

TEST_CASE("A character list is read up to its count and the account's slots [network][packet_bounds]")
{
    using Network::PacketBounds::CharacterListEntryCount;

    CHECK_FALSE(CharacterListEntryCount(CharacterList(255, 1)).has_value());
    CHECK_FALSE(CharacterListEntryCount(CharacterList(AccountSlots, AccountSlots - 1)).has_value());
    const auto empty = CharacterList(0, 0);
    CHECK_FALSE(CharacterListEntryCount(std::span(empty).first(CharacterListHeaderSize - 1)).has_value());

    CHECK(CharacterListEntryCount(empty) == 0);
    CHECK(CharacterListEntryCount(CharacterList(AccountSlots, AccountSlots)) == AccountSlots);
    CHECK(CharacterListEntryCount(CharacterList(2, AccountSlots)) == 2);
    CHECK(CharacterListEntryCount(CharacterList(AccountSlots + 1, AccountSlots + 1)) == AccountSlots);
}

TEST_CASE("A Devil Square rank packet shorter than its count is dropped [network][packet_bounds]")
{
    const auto held = Results(ShortPacketRanks);
    for (const int declaredCount : {ShortPacketRanks + 1, 199})
    {
        CAPTURE(declaredCount);
        LentMatch lent;
        LogCapture log("network");
        const auto packet = RankPacket(declaredCount, held);

        ReceiveDevilSquareRank(packet);

        CHECK(lent.match.calls == 0);
        CHECK_FALSE(log.LineWith("Devil Square rank packet shorter").empty());
    }

    LentMatch lent;
    const BYTE header[RankHeaderSize - 1] = {ShortHeader};
    ReceiveDevilSquareRank(header);
    CHECK(lent.match.calls == 0);
}

TEST_CASE("A Devil Square rank packet with its 10 ranks reaches the event unchanged [network][packet_bounds]")
{
    const auto held = Results(ShortPacketRanks);
    LentMatch lent;
    const auto packet = RankPacket(ShortPacketRanks, held);
    REQUIRE(packet.size() == packet[offsetof(PBMSG_HEADER, Size)]);

    ReceiveDevilSquareRank(packet);

    REQUIRE(lent.match.calls == 1);
    CHECK(lent.match.count == ShortPacketRanks);
    CHECK(SameResults(lent.match.results, held));
}

TEST_CASE("A Devil Square rank packet below 200 ranks holds as many results as its count [network][packet_bounds]")
{
    using Network::PacketBounds::HoldsDevilSquareRanks;
    const auto results = Results(ShortPacketRanks);
    for (int declaredCount = 0; declaredCount < FirstCastleCount; ++declaredCount)
    {
        CAPTURE(declaredCount);
        const auto held = std::span(results).first(std::min(declaredCount, ShortPacketRanks));
        const auto packet = RankPacket(declaredCount, held);

        CHECK(HoldsDevilSquareRanks(packet) == (declaredCount <= ShortPacketRanks));
        if (!held.empty())
        {
            CHECK_FALSE(HoldsDevilSquareRanks(std::span(packet).first(packet.size() - 1)));
        }
    }
}

TEST_CASE("A Blood Castle or Chaos Castle score packet holds its one result [network][packet_bounds]")
{
    using Network::PacketBounds::HoldsDevilSquareRanks;
    const auto held = Results(1);
    for (const BYTE count : {BloodCastleCount, ChaosCastleCount})
    {
        CAPTURE(static_cast<int>(count));
        const auto packet = RankPacket(count, held);
        REQUIRE(packet.size() == CastleScorePacketSize);
        REQUIRE(packet.size() == packet[offsetof(PBMSG_HEADER, Size)]);

        CHECK(HoldsDevilSquareRanks(packet));
        CHECK_FALSE(HoldsDevilSquareRanks(std::span(packet).first(CastleScorePacketSize - 1)));
        CHECK_FALSE(HoldsDevilSquareRanks(std::span(packet).first(RankHeaderSize)));
    }
}

TEST_CASE("A Blood Castle or Chaos Castle score reaches the event [network][packet_bounds]")
{
    const auto held = Results(1);
    for (const BYTE count : {BloodCastleCount, ChaosCastleCount})
    {
        CAPTURE(static_cast<int>(count));
        LentMatch lent;
        const auto packet = RankPacket(count, held);

        ReceiveDevilSquareRank(packet);

        REQUIRE(lent.match.calls == 1);
        CHECK(lent.match.count == count);
        CHECK(SameResults(lent.match.results, held));
    }

    LentMatch lent;
    LogCapture log("network");
    const auto packet = RankPacket(BloodCastleCount, held);
    ReceiveDevilSquareRank(std::span(packet).first(CastleScorePacketSize - 1));
    CHECK(lent.match.calls == 0);
    CHECK_FALSE(log.LineWith("Devil Square rank packet shorter").empty());
}

TEST_CASE("Devil Square keeps at most its 11 result slots [network][packet_bounds]")
{
    auto source = std::vector<MatchResult>(199);
    std::memset(source.data(), OverflowFill, source.size() * sizeof(MatchResult));
    for (const int count : {12, 199})
    {
        CAPTURE(count);
        auto match = std::make_unique<GuardedDevilSquare>();

        match->SetMatchResult(count, 1, source.data());

        CHECK(match->ResultCount() == RankSlots);
        CHECK(match->OverflowUntouched());
    }

    const auto held = Results(RankSlots);
    auto match = std::make_unique<GuardedDevilSquare>();
    match->SetMatchResult(RankSlots, 1, held.data());
    CHECK(match->ResultCount() == RankSlots);
    CHECK(SameResults(match->Kept(), held));
    CHECK(match->OverflowUntouched());
}
