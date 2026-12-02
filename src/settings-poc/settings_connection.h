#pragma once

#include "core/json.h"
#include <functional>
#include <memory>

namespace nskry::settings_poc {

enum class SettingsRequest {
    GetSettings, Ready, GetHotkeys, ListInstalledPlugins, ApplySettings,
    BeginHotkeyCapture, EndHotkeyCapture, OpenPluginManager
};

// Use from the WinUI apartment. The pipe client is accessed only on a worker
// and each completion returns to the caller's apartment.
class SettingsConnection {
public:
    using Completion = std::function<void(json::Value)>;

    SettingsConnection();
    bool Busy() const;
    void Connect(std::wstring pipe, Completion complete);
    void Send(SettingsRequest request, json::Value payload, Completion complete);

private:
    struct Session;
    using Operation = std::function<json::Value(Session&)>;
    void Dispatch(Operation operation, Completion complete);

    std::shared_ptr<Session> m_session;
};

} // namespace nskry::settings_poc
