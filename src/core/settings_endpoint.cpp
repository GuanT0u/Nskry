#include "core/settings_endpoint.h"
#include "core/settings_style_fields.h"
#include "nskry_plugin.h"
#include <utility>

namespace nskry {
namespace {
using Value = json::Value;
namespace style_fields = settings_wire::style_fields;

Value EncodeSettings(const SettingsSnapshot& snapshot) {
    const auto& value = snapshot.settings;
    return Value(Value::Object{
        {L"revision", Value(std::to_wstring(snapshot.revision))}, {L"theme", Value(value.theme)}, {L"language", Value(value.language)},
        {L"runAtStartup", Value(value.runAtStartup)}, {L"notifications", Value(value.notifications)},
        {L"hideMonitorOnSourceFocus", Value(value.hideMonitorOnSourceFocus)}, {L"showStartupHint", Value(value.showStartupHint)},
        {L"shadowEnabled", Value(value.visuals.shadowEnabled)}, {L"cornersEnabled", Value(value.visuals.cornersEnabled)},
        {L"capture", EncodeCapturePreferences(value.capture)},
        {L"visuals", style_fields::Encode(value.visuals)}, {L"interaction", style_fields::Encode(value.interaction)},
        {L"appVersion", Value(std::wstring(NSKRY_VERSION))}, {L"pluginApi", Value(double(NSKRY_PLUGIN_API_VERSION))}});
}

bool ReadBool(const Value& object, const wchar_t* key, bool& target) {
    return !object.Find(key) || object.GetBool(key, target);
}

bool ReadSettingsPatch(const Value& payload, UserSettings& target, const std::vector<ShortcutDefinition>& catalog) {
    static constexpr std::wstring_view keys[]{L"revision", L"theme", L"language", L"runAtStartup",
        L"notifications", L"hideMonitorOnSourceFocus", L"showStartupHint", L"shadowEnabled", L"cornersEnabled",
        L"shortcuts", L"visuals", L"interaction", L"capture"};
    const auto* object = payload.AsObject();
    if (!object || !std::all_of(object->begin(), object->end(), [&](const auto& item) {
        return std::find(std::begin(keys), std::end(keys), item.first) != std::end(keys);
    })) return false;

    if (!ReadBool(payload, L"runAtStartup", target.runAtStartup) || !ReadBool(payload, L"notifications", target.notifications) ||
        !ReadBool(payload, L"hideMonitorOnSourceFocus", target.hideMonitorOnSourceFocus) ||
        !ReadBool(payload, L"showStartupHint", target.showStartupHint) ||
        !ReadBool(payload, L"shadowEnabled", target.visuals.shadowEnabled) ||
        !ReadBool(payload, L"cornersEnabled", target.visuals.cornersEnabled)) return false;
    if (const auto* capture = payload.Find(L"capture"); capture && !DecodeCapturePreferences(*capture, target.capture)) return false;
    if (const auto* visuals = payload.Find(L"visuals"); visuals && !style_fields::Decode(*visuals, target.visuals))
        return false;
    if (const auto* interaction = payload.Find(L"interaction"); interaction && !style_fields::Decode(*interaction, target.interaction))
        return false;
    if (payload.Find(L"theme") && (!payload.GetString(L"theme", target.theme) ||
        (target.theme != L"system" && target.theme != L"light" && target.theme != L"dark"))) return false;
    if (payload.Find(L"language") && (!payload.GetString(L"language", target.language) ||
        (target.language != L"system" && target.language != L"en" && target.language != L"zh-CN"))) return false;
    if (const auto* shortcuts = payload.Find(L"shortcuts")) {
        const auto* entries = shortcuts->AsObject();
        if (!entries || entries->size() > catalog.size()) return false;
        for (const auto& [id, text] : *entries) {
            const auto* value = text.AsString();
            if (!value || value->size() > 64 ||
                std::none_of(catalog.begin(), catalog.end(), [&](const auto& shortcut) { return shortcut.id == id; })) return false;
            target.shortcuts[id] = *value;
            if (id == L"core.capture") target.captureShortcut = *value;
            if (id == L"core.exit") target.exitShortcut = *value;
        }
    }
    return true;
}
} // namespace

SettingsEndpoint::SettingsEndpoint(SettingsService& configuration, SettingsService::ShortcutCatalog shortcuts,
                                   PluginSnapshot plugins, SetRecording recording, OpenPluginManager openPluginManager)
    : m_configuration(configuration), m_shortcuts(std::move(shortcuts)), m_plugins(std::move(plugins)),
      m_recording(std::move(recording)), m_openPluginManager(std::move(openPluginManager)) {}

json::Value SettingsEndpoint::Dispatch(const settings_wire::Request& request) {
    const auto reply = [&](Value value) { return settings_wire::Reply(request.id, std::move(value)); };
    const auto error = [&](std::wstring code, std::wstring message) {
        return settings_wire::Error(request.id, std::move(code), std::move(message));
    };

    if (request.method == L"Hello" || request.method == L"GetCapabilities") {
        Value::Array methods;
        for (const auto* method : {L"GetSettings", L"GetHotkeys", L"ApplySettings", L"ListInstalledPlugins",
                                   L"BeginHotkeyCapture", L"EndHotkeyCapture"})
            methods.emplace_back(std::wstring(method));
        if (m_openPluginManager) methods.emplace_back(std::wstring(L"OpenPluginManager"));
        return reply(Value(Value::Object{{L"methods", Value(std::move(methods))}}));
    }
    if (request.method == L"Ready") return reply(Value(true));
    if (request.method == L"GetSettings") return reply(EncodeSettings(m_configuration.Snapshot()));
    if (request.method == L"ListInstalledPlugins") return reply(m_plugins());
    if (request.method == L"OpenPluginManager" && m_openPluginManager) {
        if (m_recordingActive) return error(L"recording", L"Finish shortcut capture before opening the plugin manager.");
        std::wstring pluginId;
        if (!request.payload.GetString(L"pluginId", pluginId) || pluginId.size() > 128)
            return error(L"invalidPlugin", L"The plugin selection is invalid.");
        m_openPluginManager(std::move(pluginId));
        return reply(Value(true));
    }
    if (request.method == L"GetHotkeys") {
        const auto snapshot = m_configuration.Snapshot();
        Value::Array rows;
        for (const auto& definition : m_shortcuts()) {
            const auto existing = snapshot.settings.shortcuts.find(definition.id);
            const auto& current = existing == snapshot.settings.shortcuts.end() ? definition.defaultShortcut : existing->second;
            rows.emplace_back(Value::Object{{L"id", Value(definition.id)}, {L"label", Value(definition.label)},
                {L"value", Value(current)}, {L"default", Value(definition.defaultShortcut)},
                {L"labelZh", Value(std::wstring(ShortcutLabelZh(definition.id)))},
                {L"pluginName", Value(definition.pluginName)}, {L"kind", Value(double(definition.kind))},
                {L"generalJump", Value(definition.generalJump)}});
        }
        return reply(Value(Value::Object{{L"revision", Value(std::to_wstring(snapshot.revision))}, {L"rows", Value(std::move(rows))}}));
    }
    if (request.method == L"BeginHotkeyCapture") {
        if (!m_recordingActive) {
            m_recordingActive = true;
            m_recording(true);
        }
        return reply(Value(true));
    }
    if (request.method == L"EndHotkeyCapture") {
        Disconnect();
        return reply(Value(true));
    }
    if (request.method == L"ApplySettings") {
        if (m_recordingActive) return error(L"recording", L"Finish shortcut capture before applying changes.");
        auto snapshot = m_configuration.Snapshot();
        std::wstring revision;
        if (!request.payload.GetString(L"revision", revision) || revision != std::to_wstring(snapshot.revision))
            return error(L"conflict", L"Settings changed. Reload them and try again.");
        if (!ReadSettingsPatch(request.payload, snapshot.settings, m_shortcuts()))
            return error(L"invalidSettings", L"The settings contain an invalid field or value.");
        std::wstring warning;
        if (!m_configuration.Apply(snapshot.settings, warning, snapshot.revision))
            return error(L"applyFailed", std::move(warning));
        return reply(Value(Value::Object{{L"settings", EncodeSettings(m_configuration.Snapshot())}, {L"warning", Value(std::move(warning))}}));
    }
    return error(L"unknownMethod", L"This settings operation is unavailable.");
}

void SettingsEndpoint::Disconnect() {
    if (std::exchange(m_recordingActive, false)) m_recording(false);
}

} // namespace nskry
