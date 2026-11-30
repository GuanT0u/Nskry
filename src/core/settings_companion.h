#pragma once

#include "core/settings_protocol.h"
#include <windows.h>
#include <memory>
#include <optional>

namespace nskry {

/// On-demand, single-child channel. The owner creates it on the Core UI thread
/// and handles the two posted messages there.
class SettingsCompanion {
public:
    SettingsCompanion(HWND owner, UINT requestMessage, UINT closedMessage);
    ~SettingsCompanion();

    bool Open(std::wstring_view executable);
    bool RequestClose() const;
    DWORD ChildProcessId() const noexcept;
    std::optional<settings_wire::Request> TakeRequest();
    void Reply(json::Value response);
    // Returns true when startup failed and the native Settings should open.
    bool HandleClosed();

private:
    struct Session;
    HWND m_owner;
    UINT m_requestMessage;
    UINT m_closedMessage;
    std::unique_ptr<Session> m_session;
};

} // namespace nskry
