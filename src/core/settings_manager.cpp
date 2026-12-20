#include "pch.h"
#include "core/json.h"
#include "core/settings_manager.h"

#include <iterator>
#include <sstream>

namespace nskry {
namespace {

const std::wstring kEmptyValue;

bool ReadOptionalString(const json::Value& object, std::wstring_view key, std::wstring& value) {
    const json::Value* member = object.Find(key);
    return !member || (member->AsString() && object.GetString(key, value));
}

bool ReadOptionalBool(const json::Value& object, std::wstring_view key, bool& value) {
    const json::Value* member = object.Find(key);
    return !member || (member->AsBool() && object.GetBool(key, value));
}
bool ReadVisualInt(const json::Value& object, std::wstring_view key, int& value, int maximum) {
    if (!object.Find(key)) return true;
    unsigned parsed{}; if (!object.GetUnsigned(key, parsed)) return false;
    value = static_cast<int>((std::min)(parsed, static_cast<unsigned>(maximum))); return true;
}

std::wstring GetLocalAppDataPath() {
    const DWORD required = ::GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
    if (required == 0) return {};
    std::wstring path(required, L'\0');
    ::GetEnvironmentVariableW(L"LOCALAPPDATA", path.data(), required);
    path.resize(required - 1);
    return path;
}

DWORD EnsureConfigDirectory(const std::wstring& configDirectory) {
    const std::wstring localAppData = GetLocalAppDataPath();
    if (localAppData.empty()) return ERROR_PATH_NOT_FOUND;
    const std::wstring appDirectory = localAppData + L"\\Nskry";
    for (const auto* directory : {&appDirectory, &configDirectory}) {
        if (::CreateDirectoryW(directory->c_str(), nullptr)) continue;
        const DWORD error = ::GetLastError();
        if (error != ERROR_ALREADY_EXISTS) return error;
    }
    return ERROR_SUCCESS;
}

DWORD ReplaceSettingsFile(const std::wstring& temporary, const std::wstring& target) {
    // A reader opened without FILE_SHARE_DELETE can make MoveFileExW return ERROR_ACCESS_DENIED.
    // Allow a short bounded wait for those readers, then let Apply roll back if replacement still fails.
    constexpr DWORD retryDelaysMs[] = {15, 30, 60, 100};
    for (size_t retry = 0; ; ++retry) {
        if (::MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return ERROR_SUCCESS;
        const DWORD error = ::GetLastError();
        if (retry == std::size(retryDelaysMs) ||
            (error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION && error != ERROR_ACCESS_DENIED))
            return error;
        ::Sleep(retryDelaysMs[retry]);
    }
}

} // namespace

SettingsManager& SettingsManager::Instance() {
    static SettingsManager s_instance;
    return s_instance;
}

SettingsManager::SettingsManager() {
    const std::wstring localAppData = GetLocalAppDataPath();
    if (!localAppData.empty()) {
        m_configDirectory = localAppData + L"\\Nskry\\config";
        m_settingsPath = m_configDirectory + L"\\settings.json";
    }
    SetDefaults();
}

void SettingsManager::SetDefaults() {
    m_hotkeys.clear();
    for(const auto& row:CoreShortcuts()) m_hotkeys[row.id]=row.defaultShortcut;
    m_runAtStartup = false;
    m_notifications = true;
    m_showStartupHint = true;
    m_hideMonitorOnSourceFocus = false;
    m_capture = {};
    m_visuals = {};
    m_interaction = {};
    m_theme = L"system";
    m_language = L"system";
    m_officialPluginCatalogUrl.clear();
    m_officialPluginsPageUrl.clear();
}

bool SettingsManager::Load() {
    SetDefaults();
    if (m_settingsPath.empty()) return false;

    if (::GetFileAttributesW(m_settingsPath.c_str()) == INVALID_FILE_ATTRIBUTES) return Save();

    json::Value root;
    if (!json::ParseUtf8File(m_settingsPath, root) || !root.IsObject()) return false;

    const json::Value* hotkeys = root.Find(L"hotkeys");
    const json::Value::Object* hotkeyObject = hotkeys ? hotkeys->AsObject() : nullptr;
    if (!hotkeyObject) return false;
    for (const auto& [commandId, shortcutValue] : *hotkeyObject) {
        const std::wstring* shortcut = shortcutValue.AsString();
        if (!shortcut || commandId.empty()) return false;
        m_hotkeys[commandId] = *shortcut;
    }

    if (const auto* capture = root.Find(L"capture"); capture && !DecodeCapturePreferences(*capture, m_capture))
        return false;
    const json::Value* general = root.Find(L"general");
    if (general && !general->IsObject()) return false;
    const json::Value& generalObject = general ? *general : root; // Accept the early flat settings shape.
    if (!ReadOptionalBool(generalObject, L"run_at_startup", m_runAtStartup) ||
        !ReadOptionalBool(generalObject, L"notifications", m_notifications) ||
        !ReadOptionalBool(generalObject, L"show_startup_hint", m_showStartupHint) ||
        !ReadOptionalBool(generalObject, L"hide_monitor_on_source_focus", m_hideMonitorOnSourceFocus) ||
        !ReadOptionalString(generalObject, L"theme", m_theme) ||
        !ReadOptionalString(generalObject, L"language", m_language)) return false;

    const json::Value* updates = root.Find(L"updates");
    if (updates && !updates->IsObject()) return false;
    const json::Value& updatesObject = updates ? *updates : root;
    if (!ReadOptionalString(updatesObject, L"official_plugin_catalog_url", m_officialPluginCatalogUrl)) return false;
    if (!ReadOptionalString(updatesObject, L"official_plugins_page_url", m_officialPluginsPageUrl)) return false;
    if (const auto* v = root.Find(L"window_visuals")) {
        if (!v->IsObject()) return false;
        int shadowPreset = 1, cornerPreset = 0, cornerMode = 0;
        if (!ReadOptionalBool(*v, L"shadow_enabled", m_visuals.shadowEnabled) ||
            !ReadOptionalBool(*v, L"corners_enabled", m_visuals.cornersEnabled) ||
            !ReadVisualInt(*v, L"shadow_preset", shadowPreset, 2) || !ReadVisualInt(*v, L"corner_preset", cornerPreset, 2) ||
            !ReadVisualInt(*v, L"corner_mode", cornerMode, 2) ||
            !ReadVisualInt(*v, L"shadow_opacity", m_visuals.shadowOpacity, 50) ||
            !ReadVisualInt(*v, L"shadow_blur", m_visuals.shadowBlur, 8) ||
            !ReadVisualInt(*v, L"shadow_range", m_visuals.shadowRange, 24) ||
            !ReadVisualInt(*v, L"shadow_offset", m_visuals.shadowOffset, 6) ||
            !ReadVisualInt(*v, L"corner_radius", m_visuals.cornerRadius, 24) ||
            !ReadVisualInt(*v, L"corner_percent", m_visuals.cornerPercent, 15)) return false;
        m_visuals.shadowPreset = static_cast<VisualPreset>(shadowPreset);
        m_visuals.cornerPreset = static_cast<VisualPreset>(cornerPreset); m_visuals.cornerMode = static_cast<CornerMode>(cornerMode);
    }
    if(const auto* v=root.Find(L"interaction")) {
        if(!v->IsObject())return false;
        int borderColor=int(m_interaction.borderColor), cutColor=int(m_interaction.cutColor);
        std::wstring shape;
        if (v->GetString(L"default_shape", shape))
            m_interaction.defaultShape = shape == L"ellipse" ? DefaultShape::Ellipse
                : shape == L"line" ? DefaultShape::Line : DefaultShape::Rectangle;
        if(!ReadOptionalBool(*v,L"dashed",m_interaction.dashed) || !ReadOptionalBool(*v,L"cut_edges",m_interaction.cutEdges) ||
            !ReadVisualInt(*v,L"border_width",m_interaction.borderWidth,6) ||
            !ReadVisualInt(*v,L"border_opacity",m_interaction.borderOpacity,100) ||
            !ReadVisualInt(*v,L"border_color",borderColor,0xffffff) ||
            !ReadVisualInt(*v,L"cut_style",m_interaction.cutStyle,3) ||
            !ReadVisualInt(*v,L"cut_opacity",m_interaction.cutOpacity,100) ||
            !ReadVisualInt(*v,L"cut_color",cutColor,0xffffff))return false;
        m_interaction.borderColor=COLORREF(borderColor);m_interaction.cutColor=COLORREF(cutColor);
        for(size_t i=0;i<m_interaction.cursors.size();++i) {
            int style=int(m_interaction.cursors[i].style);
            if(!ReadVisualInt(*v,L"cursor_"+std::to_wstring(i),style,6) ||
               !ReadOptionalString(*v,L"cursor_file_"+std::to_wstring(i),m_interaction.cursors[i].file))return false;
            m_interaction.cursors[i].style=CursorStyle(style);
        }
        m_interaction=NormalizeInteractionStyle(m_interaction);
    }
    return true;
}

bool SettingsManager::Save(std::wstring* error) const {
    if (error) error->clear();
    const auto fail = [&](std::wstring_view step, DWORD code = ERROR_SUCCESS) {
        if (error) {
            error->assign(step);
            if (code != ERROR_SUCCESS) *error += L" (Win32 error " + std::to_wstring(code) + L")";
            *error += L".";
        }
        return false;
    };
    if (m_settingsPath.empty()) return fail(L"Settings path is unavailable");
    if (const DWORD code = EnsureConfigDirectory(m_configDirectory); code != ERROR_SUCCESS)
        return fail(L"Unable to prepare the settings directory", code);

    std::wostringstream output;
    output << L"{\n"
           << L"  \"general\": {\n"
           << L"    \"run_at_startup\": " << (m_runAtStartup ? L"true" : L"false") << L",\n"
           << L"    \"notifications\": " << (m_notifications ? L"true" : L"false") << L",\n"
           << L"    \"show_startup_hint\": " << (m_showStartupHint ? L"true" : L"false") << L",\n"
           << L"    \"hide_monitor_on_source_focus\": " << (m_hideMonitorOnSourceFocus ? L"true" : L"false") << L",\n"
           << L"    \"theme\": \"" << json::EscapeString(m_theme) << L"\",\n"
           << L"    \"language\": \"" << json::EscapeString(m_language) << L"\"\n"
           << L"  },\n"
           << L"  \"updates\": {\n"
           << L"    \"official_plugin_catalog_url\": \"" << json::EscapeString(m_officialPluginCatalogUrl) << L"\",\n"
           << L"    \"official_plugins_page_url\": \"" << json::EscapeString(m_officialPluginsPageUrl) << L"\"\n"
           << L"  },\n"
           << L"  \"window_visuals\": {\n"
           << L"    \"shadow_enabled\": " << (m_visuals.shadowEnabled ? L"true" : L"false") << L",\n"
           << L"    \"corners_enabled\": " << (m_visuals.cornersEnabled ? L"true" : L"false") << L",\n"
           << L"    \"shadow_preset\": " << static_cast<int>(m_visuals.shadowPreset) << L",\n"
           << L"    \"corner_preset\": " << static_cast<int>(m_visuals.cornerPreset) << L",\n"
           << L"    \"corner_mode\": " << static_cast<int>(m_visuals.cornerMode) << L",\n"
           << L"    \"shadow_opacity\": " << m_visuals.shadowOpacity << L",\n"
           << L"    \"shadow_blur\": " << m_visuals.shadowBlur << L",\n"
           << L"    \"shadow_range\": " << m_visuals.shadowRange << L",\n"
           << L"    \"shadow_offset\": " << m_visuals.shadowOffset << L",\n"
           << L"    \"corner_radius\": " << m_visuals.cornerRadius << L",\n"
           << L"    \"corner_percent\": " << m_visuals.cornerPercent << L"\n  },\n"
           << L"  \"interaction\": {\n"
           << L"    \"default_shape\": \"" << (m_interaction.defaultShape == DefaultShape::Ellipse ? L"ellipse"
                    : m_interaction.defaultShape == DefaultShape::Line ? L"line" : L"rectangle") << L"\",\n"
           << L"    \"dashed\": " << (m_interaction.dashed?L"true":L"false") << L",\n"
           << L"    \"border_width\": " << m_interaction.borderWidth << L",\n"
           << L"    \"border_opacity\": " << m_interaction.borderOpacity << L",\n"
           << L"    \"border_color\": " << m_interaction.borderColor << L",\n"
           << L"    \"cut_style\": " << m_interaction.cutStyle << L",\n"
           << L"    \"cut_opacity\": " << m_interaction.cutOpacity << L",\n"
           << L"    \"cut_color\": " << m_interaction.cutColor << L",\n"
           << L"    \"cut_edges\": " << (m_interaction.cutEdges?L"true":L"false");
    for(size_t i=0;i<m_interaction.cursors.size();++i)
        output<<L",\n    \"cursor_"<<i<<L"\": "<<int(m_interaction.cursors[i].style)
            <<L",\n    \"cursor_file_"<<i<<L"\": \""<<json::EscapeString(m_interaction.cursors[i].file)<<L"\"";
    output<<L"\n  },\n  \"hotkeys\": {\n";

    bool first = true;
    for (const auto& [commandId, shortcut] : m_hotkeys) {
        if (!first) output << L",\n";
        output << L"    \"" << json::EscapeString(commandId) << L"\": \"" << json::EscapeString(shortcut) << L"\"";
        first = false;
    }
    output << L"\n  }\n}\n";
    // Preserve future/extension fields on demand, without keeping a second JSON
    // tree resident. Only implemented settings override existing values.
    json::Value defaults, existing, changes;
    if (!json::Parse(LR"({"capture":{"default_save_directory":"","tray_double_click":"capture"},
        "updates":{"check_automatically":true,"include_prerelease":false}})", defaults) ||
        !json::Parse(output.str(), changes)) return fail(L"Unable to build settings JSON");
    changes = json::MergeObjects(changes, json::Value(json::Value::Object{
        {L"capture", EncodeCapturePreferences(m_capture)}}));
    const auto attributes = GetFileAttributesW(m_settingsPath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        const DWORD code = ::GetLastError();
        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND)
            return fail(L"Unable to inspect the existing settings file", code);
    } else if (!json::ParseUtf8File(m_settingsPath, existing) || !existing.IsObject()) {
        return fail(L"Unable to read existing settings JSON");
    }
    std::wstring merged;
    if (!json::Serialize(json::MergeObjects(json::MergeObjects(defaults, existing.IsNull() ? defaults : existing), changes), merged))
        return fail(L"Unable to serialize settings JSON");
    std::string bytes;
    if (!json::ToUtf8(merged + L"\n", bytes)) return fail(L"Unable to encode settings as UTF-8");
    if (bytes.size() > MAXDWORD) return fail(L"Settings file is too large");

    const auto temporary = m_settingsPath + L".tmp-" + std::to_wstring(::GetCurrentProcessId());
    HANDLE file = ::CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return fail(L"Unable to create the temporary settings file", ::GetLastError());

    DWORD written{};
    DWORD code = ERROR_SUCCESS;
    std::wstring_view step;
    if (!::WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)) {
        code = ::GetLastError();
        step = L"Unable to write the temporary settings file";
    } else if (written != bytes.size()) {
        code = ERROR_WRITE_FAULT;
        step = L"Incomplete write to the temporary settings file";
    } else if (!::FlushFileBuffers(file)) {
        code = ::GetLastError();
        step = L"Unable to flush the temporary settings file";
    }
    ::CloseHandle(file);
    if (code == ERROR_SUCCESS) {
        code = ReplaceSettingsFile(temporary, m_settingsPath);
        if (code == ERROR_SUCCESS) return true;
        step = L"Unable to replace the settings file";
    }
    ::DeleteFileW(temporary.c_str());
    return fail(step, code);
}

const std::wstring& SettingsManager::GetHotkey(const std::wstring& commandId) const {
    const auto it = m_hotkeys.find(commandId);
    return it == m_hotkeys.end() ? kEmptyValue : it->second;
}

const std::wstring& SettingsManager::GetShortcutValue(const ShortcutDefinition& definition) const {
    const auto it = m_hotkeys.find(definition.id);
    return it == m_hotkeys.end() ? definition.defaultShortcut : it->second;
}

void SettingsManager::SetHotkey(const std::wstring& commandId, std::wstring shortcut) {
    if (commandId.empty()) return;
    m_hotkeys[commandId] = std::move(shortcut);
}

UserSettings SettingsManager::GetUserSettings() const {
    UserSettings result;
    result.runAtStartup = m_runAtStartup;
    result.notifications = m_notifications;
    result.showStartupHint = m_showStartupHint;
    result.hideMonitorOnSourceFocus = m_hideMonitorOnSourceFocus;
    result.capture = m_capture;
    result.visuals = m_visuals;
    result.interaction=m_interaction; result.shortcuts=m_hotkeys;
    result.theme = m_theme;
    result.language = m_language;
    result.captureShortcut = GetHotkey(L"core.capture");
    result.exitShortcut = GetHotkey(L"core.exit");
    return result;
}

void SettingsManager::SetUserSettings(const UserSettings& settings) {
    m_runAtStartup = settings.runAtStartup;
    m_notifications = settings.notifications;
    m_showStartupHint = settings.showStartupHint;
    m_hideMonitorOnSourceFocus = settings.hideMonitorOnSourceFocus;
    m_capture = settings.capture;
    m_visuals = NormalizeVisualSettings(settings.visuals);
    m_interaction=NormalizeInteractionStyle(settings.interaction);
    m_hotkeys=settings.shortcuts;
    m_theme = settings.theme;
    m_language = settings.language;
    SetHotkey(L"core.capture", settings.captureShortcut);
    SetHotkey(L"core.exit", settings.exitShortcut);
}

} // namespace nskry
