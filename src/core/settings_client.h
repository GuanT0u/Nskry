#pragma once

#include "core/settings_protocol.h"
#include <windows.h>

namespace nskry {

/// Synchronous client intended for a Settings worker thread. One request
/// may be in flight, and every connect, read and write is time-bounded.
class SettingsClient {
public:
    SettingsClient() = default;
    ~SettingsClient();
    SettingsClient(const SettingsClient&) = delete;
    SettingsClient& operator=(const SettingsClient&) = delete;

    bool Connect(const std::wstring& pipeName);
    json::Value Call(std::wstring method, json::Value payload = {});

private:
    bool Transfer(bool write, void* data, DWORD capacity, DWORD& transferred) const;
    void Disconnect();
    HANDLE m_pipe{};
    HANDLE m_ioReady{};
    unsigned m_nextRequest{};
};

} // namespace nskry
