#include "stdafx.h"
#include "doctest.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <functional>
#include <thread>
#include <utility>
#include <vector>

#include "Network/IncomingPacketQueue.h"
#include "Network/Server/WSclient.h"
#include "UI/Social/ChatRoomPacketRoute.h"
#include "UI/Social/SocialWindowManager.h"

namespace
{
using Network::IncomingPacketQueue;
using Packet = std::vector<BYTE>;

constexpr int32_t RoomHandle = 7101;
constexpr int32_t OtherRoomHandle = 7102;
constexpr int32_t UnknownHandle = 7199;
constexpr DWORD RoomWindow = 9101;
constexpr DWORD OtherRoomWindow = 9102;
// A head code no chat handler reads, so its translation touches no window the tests do not create.
constexpr BYTE UnreadHeadCode = 0x7E;
constexpr BYTE NoticeHeadCode = 0x0D;
constexpr BYTE NoticeFill = 0x4E;
constexpr int ChatTextHeaderSize = static_cast<int>(offsetof(FS_CHAT_TEXT, Msg));

struct Translation
{
    DWORD window = 0;
    Packet bytes;
    std::thread::id thread;
};

std::vector<Translation> s_translations;
std::vector<bool> s_dispatched;

void RecordTranslation(DWORD windowUiid, const BYTE* packet, int size)
{
    s_translations.push_back({windowUiid, Packet(packet, packet + size), std::this_thread::get_id()});
}

void DispatchToRooms(const PacketInfo* packet)
{
    if (packet->Event == Network::ConnectionEvent::None)
        s_dispatched.push_back(UI::Social::ChatRoomPackets::DispatchQueued(*packet));
}

void Discard(const PacketInfo*) {}

std::vector<bool> DrainToRooms()
{
    s_dispatched.clear();
    IncomingPacketQueue::Instance().DrainTo(&DispatchToRooms);
    return s_dispatched;
}

// A C1 packet with a head code no handler reads, told apart by its marker.
Packet Marked(BYTE marker)
{
    return Packet{0xC1, 4, UnreadHeadCode, marker};
}

std::vector<BYTE> MarkersFor(DWORD window)
{
    std::vector<BYTE> markers;
    for (const auto& translation : s_translations)
    {
        if (translation.window == window)
            markers.push_back(translation.bytes.back());
    }
    return markers;
}

PacketInfo Queued(int32_t handle, const Packet& bytes)
{
    PacketInfo packet;
    packet.ReceiveBuffer = std::make_unique<std::uint8_t[]>(bytes.size());
    std::copy(bytes.begin(), bytes.end(), packet.ReceiveBuffer.get());
    packet.ConnectionHandle = handle;
    packet.Size = static_cast<int32_t>(bytes.size());
    return packet;
}

// Starts each case with an empty queue and no rooms, and watches what gets translated.
class ObservedRooms
{
public:
    ObservedRooms()
    {
        IncomingPacketQueue::Instance().DrainTo(&Discard);
        s_translations.clear();
        SetChatRoomTranslationObserverForTest(&RecordTranslation);
    }

    ~ObservedRooms()
    {
        SetChatRoomTranslationObserverForTest(nullptr);
        CUIChatWindow::UnbindWindow(RoomWindow);
        CUIChatWindow::UnbindWindow(OtherRoomWindow);
        IncomingPacketQueue::Instance().DrainTo(&Discard);
    }
};

using ReceivedPackets = std::vector<std::pair<int32_t, Packet>>;

// What a connection's receive loop does: hand each packet to the callback, in order, on its own thread.
void Receive(const ReceivedPackets& packets)
{
    for (const auto& [handle, bytes] : packets)
        CUIChatWindow::HandlePacketS(handle, bytes.data(), static_cast<int32_t>(bytes.size()));
}

void ReceiveOnPoolThread(const ReceivedPackets& packets)
{
    std::thread receiver(&Receive, std::cref(packets));
    receiver.join();
}

// No game-server connection: ProcessPacketCallback's game-server filter stops every packet that reaches it.
class NoGameServer
{
public:
    NoGameServer() { SocketClient = nullptr; }
    ~NoGameServer() { SocketClient = m_previous; }

    NoGameServer(const NoGameServer&) = delete;
    NoGameServer& operator=(const NoGameServer&) = delete;

private:
    Connection* m_previous = SocketClient;
};
} // namespace

TEST_CASE("A chat-room packet received off the main thread is translated only when the queue drains [network][chat]")
{
    ObservedRooms rooms;
    CUIChatWindow::BindConnection(RoomHandle, RoomWindow);

    Packet received = Marked(1);
    std::thread receiver(&CUIChatWindow::HandlePacketS, RoomHandle, received.data(),
                         static_cast<int32_t>(received.size()));
    receiver.join();
    // The receive loop reuses its buffer for the next packet.
    std::fill(received.begin(), received.end(), BYTE{0});

    CHECK(s_translations.empty());
    CHECK(IncomingPacketQueue::Instance().GetStats().depth == 1);

    CHECK(DrainToRooms() == std::vector<bool>{true});
    REQUIRE(s_translations.size() == 1);
    CHECK(s_translations[0].window == RoomWindow);
    CHECK(s_translations[0].bytes == Marked(1));
    CHECK(s_translations[0].thread == std::this_thread::get_id());
}

TEST_CASE("DispatchQueued translates for an open room only [network][chat]")
{
    ObservedRooms rooms;
    CUIChatWindow::BindConnection(RoomHandle, RoomWindow);

    CHECK(UI::Social::ChatRoomPackets::DispatchQueued(Queued(RoomHandle, Marked(1))));
    REQUIRE(s_translations.size() == 1);
    CHECK(s_translations[0].window == RoomWindow);
    CHECK(s_translations[0].bytes == Marked(1));

    CHECK_FALSE(UI::Social::ChatRoomPackets::DispatchQueued(Queued(UnknownHandle, Marked(2))));

    PacketInfo opened;
    opened.ConnectionHandle = RoomHandle;
    opened.Event = Network::ConnectionEvent::Opened;
    CHECK_FALSE(UI::Social::ChatRoomPackets::DispatchQueued(opened));

    CUIChatWindow::UnbindWindow(RoomWindow);
    CHECK(CUIChatWindow::FindRoomWindow(RoomHandle) == 0);
    CHECK_FALSE(UI::Social::ChatRoomPackets::DispatchQueued(Queued(RoomHandle, Marked(3))));
    CHECK(s_translations.size() == 1);
}

TEST_CASE("A chat-room packet drained through ProcessPacketCallback is translated for its room [network][chat]")
{
    ObservedRooms rooms;
    NoGameServer noGameServer;
    CUIChatWindow::BindConnection(RoomHandle, RoomWindow);

    ReceiveOnPoolThread({{RoomHandle, Marked(1)}});
    CHECK(s_translations.empty());

    IncomingPacketQueue::Instance().DrainTo(&ProcessPacketCallback);

    REQUIRE(s_translations.size() == 1);
    CHECK(s_translations[0].window == RoomWindow);
    CHECK(s_translations[0].bytes == Marked(1));
    CHECK(IncomingPacketQueue::Instance().GetStats().depth == 0);
}

TEST_CASE("Chat-room packets are translated in arrival order [network][chat]")
{
    ObservedRooms rooms;
    CUIChatWindow::BindConnection(RoomHandle, RoomWindow);
    CUIChatWindow::BindConnection(OtherRoomHandle, OtherRoomWindow);

    ReceiveOnPoolThread({{RoomHandle, Marked(1)},
                         {OtherRoomHandle, Marked(10)},
                         {RoomHandle, Marked(2)},
                         {RoomHandle, Marked(3)},
                         {OtherRoomHandle, Marked(11)}});
    CHECK(s_translations.empty());

    CHECK(DrainToRooms() == std::vector<bool>(5, true));
    CHECK(MarkersFor(RoomWindow) == std::vector<BYTE>{1, 2, 3});
    CHECK(MarkersFor(OtherRoomWindow) == std::vector<BYTE>{10, 11});
    REQUIRE(s_translations.size() == 5);
    CHECK(s_translations[1].window == OtherRoomWindow);
}

// Every short packet below is dropped before its handler looks for a window; the tests create none.
TEST_CASE("The chat-room handlers drop packets shorter than their message [network][chat]")
{
    SUBCASE("Join result")
    {
        const Packet joined{0xC1, 4, 0x00, 0x01};
        CHECK_FALSE(ReceiveChatRoomConnectResult(RoomWindow, joined.data(), 3));
        CHECK(ReceiveChatRoomConnectResult(RoomWindow, joined.data(), 4));
    }
    SUBCASE("User state change")
    {
        Packet change(sizeof(FS_CHAT_CHANGE_STATE), BYTE{'a'});
        const int shortSize = static_cast<int>(sizeof(FS_CHAT_CHANGE_STATE)) - 1;
        CHECK_FALSE(ReceiveChatRoomUserStateChange(RoomWindow, change.data(), shortSize));
    }
    SUBCASE("User list header")
    {
        Packet list(sizeof(FS_CHAT_USERLIST_HEADER), BYTE{0});
        const int shortSize = static_cast<int>(sizeof(FS_CHAT_USERLIST_HEADER)) - 1;
        CHECK_FALSE(ReceiveChatRoomUserList(RoomWindow, list.data(), shortSize));
    }
    SUBCASE("User list with fewer entries than its count")
    {
        constexpr BYTE Count = 2;
        Packet list(sizeof(FS_CHAT_USERLIST_HEADER) + Count * sizeof(FS_CHAT_USERLIST_DATA), BYTE{'a'});
        reinterpret_cast<FS_CHAT_USERLIST_HEADER*>(list.data())->Count = Count;
        const int oneEntry = static_cast<int>(sizeof(FS_CHAT_USERLIST_HEADER) + sizeof(FS_CHAT_USERLIST_DATA));
        CHECK_FALSE(ReceiveChatRoomUserList(RoomWindow, list.data(), oneEntry));
    }
    SUBCASE("Chat text header")
    {
        Packet text(sizeof(FS_CHAT_TEXT), BYTE{0});
        CHECK_FALSE(ReceiveChatRoomChatText(RoomWindow, text.data(), ChatTextHeaderSize - 1));
    }
    SUBCASE("Chat text shorter than its message length")
    {
        constexpr BYTE MessageLength = 10;
        Packet text(sizeof(FS_CHAT_TEXT), BYTE{'a'});
        reinterpret_cast<FS_CHAT_TEXT*>(text.data())->MsgSize = MessageLength;
        CHECK_FALSE(ReceiveChatRoomChatText(RoomWindow, text.data(), ChatTextHeaderSize + MessageLength - 1));
    }
    SUBCASE("Notice header")
    {
        Packet notice(sizeof(FS_CHAT_TEXT), BYTE{0});
        CHECK_FALSE(ReceiveChatRoomNoticeText(RoomWindow, notice.data(), ChatTextHeaderSize - 1));
    }
}

TEST_CASE("A short chat-room notice leaves the received buffer as it was [network][chat]")
{
    // An empty notice: the handler reads it and shows nothing, so no system log is needed.
    const int shortSize = ChatTextHeaderSize + 3;
    Packet notice(sizeof(FS_CHAT_TEXT), NoticeFill);
    notice[0] = 0xC1;
    notice[1] = static_cast<BYTE>(shortSize);
    notice[2] = NoticeHeadCode;
    notice[ChatTextHeaderSize] = '\0';
    const Packet received = notice;

    CHECK(ReceiveChatRoomNoticeText(RoomWindow, notice.data(), shortSize));
    TranslateChattingProtocol(RoomWindow, notice.data(), shortSize);

    CHECK(notice == received);
}
