#pragma once

struct PacketInfo;

// Chat-room packets reach the main thread through the incoming packet queue, as the game server's do: a chat-room
// connection's receive callback only copies the packet into the queue, and the queue's processor hands it here.
namespace UI::Social::ChatRoomPackets
{
// On the main thread, for a queued packet that is not a connection event. When the packet's connection belongs to an
// open chat room, translates it for that room's window and returns true. Returns false for any other connection
// (the game server's, or a room already closed), which the caller then handles as before.
bool DispatchQueued(const PacketInfo& packet);
} // namespace UI::Social::ChatRoomPackets
