#include "doctest.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

#include "Network/IncomingPacketQueue.h"

namespace
{
using Network::ConnectionEvent;
using Network::IncomingPacketQueue;

std::vector<int> s_drained;

void Record(const PacketInfo* entry)
{
    s_drained.push_back(entry->Event == ConnectionEvent::None ? entry->ReceiveBuffer[0]
                                                              : -static_cast<int>(entry->Event));
}

void PushPacket(std::uint8_t marker)
{
    auto packet = std::make_unique<PacketInfo>();
    packet->ReceiveBuffer = std::make_unique<std::uint8_t[]>(1);
    packet->ReceiveBuffer[0] = marker;
    packet->Size = 1;
    IncomingPacketQueue::Instance().Push(std::move(packet));
}

void PushEvent(ConnectionEvent event)
{
    auto entry = std::make_unique<PacketInfo>();
    entry->Event = event;
    IncomingPacketQueue::Instance().Push(std::move(entry));
}

std::vector<int> Drain()
{
    s_drained.clear();
    IncomingPacketQueue::Instance().DrainTo(&Record);
    return s_drained;
}
} // namespace

TEST_CASE("Connection events drain in order with the packets [network]")
{
    Drain();
    PushEvent(ConnectionEvent::Opened);
    PushPacket(7);
    PushPacket(8);
    PushEvent(ConnectionEvent::Closed);
    CHECK(Drain() == std::vector<int>{-1, 7, 8, -2});
}

TEST_CASE("Clearing the queue drops packets but keeps connection events [network]")
{
    Drain();
    PushPacket(1);
    PushEvent(ConnectionEvent::Opened);
    PushPacket(2);
    PushEvent(ConnectionEvent::Closed);
    IncomingPacketQueue::Instance().Clear();
    CHECK(IncomingPacketQueue::Instance().GetStats().depth == 2);
    CHECK(Drain() == std::vector<int>{-1, -2});
}

namespace
{
// A map load starts at packet 2: the rest waits until it is done.
bool s_loading = false;

void RecordAndStartLoadAtTwo(const PacketInfo* entry)
{
    Record(entry);
    s_loading = s_loading || (entry->Event == ConnectionEvent::None && entry->ReceiveBuffer[0] == 2);
}

bool Loading()
{
    return s_loading;
}

std::vector<int> DrainHeld()
{
    s_drained.clear();
    IncomingPacketQueue::Instance().DrainTo(&RecordAndStartLoadAtTwo, &Loading);
    return s_drained;
}
} // namespace

TEST_CASE("Packets after the one that starts a map load wait for it, in order [network]")
{
    Drain();
    s_loading = false;
    PushPacket(1);
    PushPacket(2);
    PushPacket(3);
    PushPacket(4);
    CHECK(DrainHeld() == std::vector<int>{1, 2});

    PushPacket(5);
    CHECK(DrainHeld().empty());
    CHECK(IncomingPacketQueue::Instance().GetStats().depth == 3);

    s_loading = false;
    CHECK(DrainHeld() == std::vector<int>{3, 4, 5});
}

TEST_CASE("A connection close reaches the client while a map load holds the packets [network]")
{
    Drain();
    s_loading = false;
    PushPacket(2);
    PushPacket(3);
    PushEvent(ConnectionEvent::Closed);
    PushPacket(4);
    CHECK(DrainHeld() == std::vector<int>{2, -2});
    CHECK(IncomingPacketQueue::Instance().GetStats().depth == 2);

    PushEvent(ConnectionEvent::Closed);
    CHECK(DrainHeld() == std::vector<int>{-2});

    s_loading = false;
    CHECK(DrainHeld() == std::vector<int>{3, 4});
}

namespace
{
// C1 0x18 action with OpenMU's basic monster attack animation (120): the queue keeps only the newest per entity.
constexpr std::uint8_t ActionPacketSize = 9;
constexpr std::uint8_t MonsterAttackAnimation = 120;

std::vector<int> s_drainedActions;

void PushAction(std::int32_t connectionHandle, std::uint8_t entityKey, std::uint8_t marker)
{
    auto packet = std::make_unique<PacketInfo>();
    packet->ReceiveBuffer = std::make_unique<std::uint8_t[]>(ActionPacketSize);
    const std::uint8_t bytes[ActionPacketSize] = {0xC1, ActionPacketSize, 0x18, 0, entityKey, 0, MonsterAttackAnimation,
                                                  0, marker};
    std::copy(bytes, bytes + ActionPacketSize, packet->ReceiveBuffer.get());
    packet->ConnectionHandle = connectionHandle;
    packet->Size = ActionPacketSize;
    IncomingPacketQueue::Instance().Push(std::move(packet));
}

void RecordAction(const PacketInfo* entry)
{
    s_drainedActions.push_back(entry->ReceiveBuffer[ActionPacketSize - 1]);
}

std::vector<int> DrainActions()
{
    s_drainedActions.clear();
    IncomingPacketQueue::Instance().DrainTo(&RecordAction);
    return s_drainedActions;
}
} // namespace

TEST_CASE("An entity's newer action on another connection leaves the older one live [network]")
{
    Drain();
    PushAction(1, 42, 1);
    PushAction(2, 42, 2);
    CHECK(DrainActions() == std::vector<int>{1, 2});
}

TEST_CASE("An entity's newer action on the same connection supersedes the older one [network]")
{
    Drain();
    PushAction(1, 42, 1);
    PushAction(1, 42, 2);
    CHECK(DrainActions() == std::vector<int>{2});
}
