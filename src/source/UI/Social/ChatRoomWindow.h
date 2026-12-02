#pragma once

#include "UI/Social/SocialWindowBase.h"
#include "Dotnet/Connection.h"
#include <map>
#include <mutex>
#include <string>
#include <vector>

class CUIChatWindow : public CUIBaseWindow
{
    // The game binds, unbinds and looks rooms up on the main thread; the lock keeps the map whole for any other caller.
    inline static std::mutex ConnectionHandleToWindowUuidMutex;
    inline static std::map<int32_t, DWORD> ConnectionHandleToWindowUuid = {};
    Connection* _connection;

public:
    // A chat-room connection's receive callback, on the connection's thread-pool thread: it copies the packet into the
    // incoming packet queue and touches nothing else. The main thread translates it (ChatRoomPackets::DispatchQueued).
    static void HandlePacketS(int32_t handle, const BYTE* ReceiveBuffer, int32_t Size);
    // The UIID of the room window reading this connection, or 0 when no open room reads it.
    static DWORD FindRoomWindow(int32_t connectionHandle);
    static void BindConnection(int32_t connectionHandle, DWORD windowUiid);
    // By window, not by handle: a connection the server closed reads handle 0.
    static void UnbindWindow(DWORD windowUiid);

    CUIChatWindow();
    virtual ~CUIChatWindow();

    void Init(const wchar_t* pszTitle, DWORD dwParentID = 0) override;
    void Refresh() override;
    BOOL DoAction(BOOL messageOnly = FALSE) override;
    void Maximize() override;
    void FocusReset();
    int AddChatPal(const wchar_t* pszID, BYTE Number, BYTE Server);
    void RemoveChatPal(const wchar_t* pszID);
    void AddChatText(BYTE byIndex, const wchar_t* pszText, int iType, int iColor);
    void InviteSelected(const std::wstring& name);
    void SubmitLine(const std::wstring& line);
    void ConnectToChatServer(const wchar_t* pszIP, DWORD dwRoomNumber, DWORD dwTicket);
    void DisconnectToChatServer();
    Connection* GetCurrentSocket()
    {
        return _connection;
    }
    // The invitation list's pick, by name; nullptr with nothing picked.
    const wchar_t* GetCurrentInvitePal();
    void UpdateInvitePalList();
    int GetShowType();
    const wchar_t* GetChatFriend(int* piResult = NULL);
    int GetUserCount();
    DWORD GetRoomNumber()
    {
        return m_dwRoomNumber;
    }
    void Lock(BOOL bFlag);
    bool HasSemanticView() const override
    {
        return true;
    }
    bool SyncSemanticView(bool shown) override;
    bool SemanticFieldHasFocus() const override;
    void PullSemanticViewToFront() override;

protected:
    BOOL HandleMessage() override;

private:
    struct Participant
    {
        std::wstring name;
        BYTE number = 0;
    };

    void RefreshRoomTitle();

    DWORD m_dwRoomNumber;
    std::vector<Participant> m_Participants;
    std::wstring m_LastSent;
    bool m_Locked = false;
    std::unique_ptr<UI::Social::ChatRoomView> m_View;
};
