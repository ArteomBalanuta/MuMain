#include "stdafx.h"
#include "UI/Social/ChatRoomPacketRoute.h"

#include "Network/IncomingPacketQueue.h"
#include "UI/Social/SocialWindowManager.h"

namespace UI::Social::ChatRoomPackets
{
bool DispatchQueued(const PacketInfo& packet)
{
    if (packet.Event != Network::ConnectionEvent::None)
        return false;

    // The lookup releases the map's lock before the packet is translated.
    const DWORD windowUiid = CUIChatWindow::FindRoomWindow(packet.ConnectionHandle);
    if (windowUiid == 0)
        return false;

    TranslateChattingProtocol(windowUiid, packet.ReceiveBuffer.get(), packet.Size);
    return true;
}
} // namespace UI::Social::ChatRoomPackets
