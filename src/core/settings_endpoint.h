#pragma once

#include "core/settings_protocol.h"
#include "core/settings_service.h"

namespace nskry {

/// All methods run on the Core thread.
class SettingsEndpoint {
public:
    using PluginSnapshot = std::function<json::Value()>;
    using SetRecording = std::function<void(bool)>;
    using OpenPluginManager = std::function<void(std::wstring)>;

    SettingsEndpoint(SettingsService& configuration, SettingsService::ShortcutCatalog shortcuts,
                     PluginSnapshot plugins, SetRecording recording, OpenPluginManager openPluginManager = {});
    json::Value Dispatch(const settings_wire::Request& request);
    void Disconnect();

private:
    SettingsService& m_configuration;
    SettingsService::ShortcutCatalog m_shortcuts;
    PluginSnapshot m_plugins;
    SetRecording m_recording;
    OpenPluginManager m_openPluginManager;
    bool m_recordingActive{};
};

} // namespace nskry
