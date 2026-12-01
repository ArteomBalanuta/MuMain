#include "stdafx.h"
#include "doctest.h"

#include <cstddef>
#include <vector>

#include "UI/Social/SocialWindowManager.h"

namespace
{
using Packet = std::vector<BYTE>;

constexpr DWORD RoomWindow = 9101;
constexpr BYTE NoticeHeadCode = 0x0D;
constexpr BYTE NoticeFill = 0x4E;
constexpr int ChatTextHeaderSize = static_cast<int>(offsetof(FS_CHAT_TEXT, Msg));
} // namespace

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
