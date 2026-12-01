#include "stdafx.h"
#include "UI/Social/ChatRoomPacketRoute.h"

#include "Network/IncomingPacketQueue.h"

namespace UI::Social::ChatRoomPackets
{
bool DispatchQueued(const PacketInfo& packet)
{
    // TODO(contract-stub): route chat-room connections' packets to their windows.
    (void)packet;
    return false;
}
} // namespace UI::Social::ChatRoomPackets
