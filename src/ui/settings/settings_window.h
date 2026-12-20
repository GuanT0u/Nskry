#pragma once

#include "core/plugin_package_manager.h"
#include "core/plugin_update_manager.h"
#include "core/settings_manager.h"
#include "ui/ui_preferences.h"
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include <memory>
#include <optional>
#include "ui/settings/input_page.h"
#include "ui/settings/capture_fields.h"
#include "ui/settings/interaction_page.h"

namespace nskry {

struct SettingsPluginItem {
    std::wstring id, name, version, author, status;
    std::wstring description, homepage, repository, updateUrl, loadPolicy, minVersion, maxVersion;
    PluginSource source = PluginSource::Local;
    bool enabled = true;
    bool hasSettings = false;
};

/// Process-boundary-friendly service contract. The window owns no core state.
struct SettingsWindowServices {
    std::function<UserSettings()> getSettings;
    // False: failure text; true with nonempty text: applied with warnings.
    std::function<bool(const UserSettings&, std::wstring&)> applySettings;
    std::function<std::vector<SettingsPluginItem>()> getPlugins;
    std::function<bool(const std::wstring&, HWND)> showPluginSettings;
    std::function<bool(const std::wstring&, bool)> setPluginEnabled;
    std::function<bool(const std::wstring&, std::wstring&)> uninstallPlugin;
    std::function<bool(const std::wstring&, PluginManifest&, std::wstring&)> inspectPluginPackage;
    std::function<PluginPackageResult(const std::wstring&)> installThirdPartyPlugin;
    std::function<bool(UpdateTask::Completion)> checkPluginUpdates;
    std::function<bool(const PluginUpdate&, UpdateTask::Completion, std::wstring&)> downloadPluginUpdate;
    std::function<PluginPackageResult(const PluginUpdate&, const DownloadedUpdate&)> commitPluginUpdate;
    std::function<void()> cancelPluginUpdate;
    std::function<DWORD()> restartApp; // ERROR_SUCCESS means shutdown and restart are scheduled.
    std::function<std::wstring()> getOfficialPluginsPageUrl;
    std::function<std::vector<ShortcutDefinition>()> getShortcuts;
    std::function<void(bool)> setRecording;
};

class SettingsWindow {
public:
    SettingsWindow(SettingsWindowServices services, std::function<void()> onClosed);
    ~SettingsWindow();
    void Show(HWND owner, std::optional<std::wstring_view> pluginSelection = std::nullopt);
    bool HandleInput(const MSG &message);
    bool RequestClose();

private:
    friend struct SettingsWindowTestAccess;
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK PageProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);
    void CreateControls();
    void CreateEffects();
    void SelectPage(int page);
    void RefreshFromServices();
    void RefreshPluginList();
    void RefreshPluginDetails();
    void LayoutControls();
    void OpenOfficialPluginsPage();
    void ShowThirdPartyPolicy();
    bool ApplySettings();
    bool ConfirmSettingsClose();
    void OfferPluginRestart(bool stagedUpdate);
    UserSettings ReadSettingsDraft(bool commit = false) const;
    void SyncCaptureControls();
    void RefreshDirtyState();
    void ApplyUiFont();
    void PaintBackground(HWND surface, HDC dc) const;
    void PositionPage(bool layout = false);
    bool RouteWheel(const MSG &message);
    static LRESULT CALLBACK NavigationProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void PaintNavigation(HWND window, HDC dc) const;
    void PaintTab(HDC dc, RECT bounds, int index, bool focused) const;
    void ScrollSettings(int bar, int request);
    void ToggleSelectedPlugin();
    void UninstallSelectedPlugin();
    void BrowseAndInstallPlugin();
    void InstallThirdPartyPackage(const std::wstring& packagePath);
    void CheckForPluginUpdates();
    void HandleUpdateCheck(UpdateTaskResult result);
    void DownloadNextUpdate();
    void CancelPluginUpdate();
    void SetUpdateBusy(bool busy);
    void SetUpdateNotice(std::wstring notice);
    void RefreshVisualControls();
    void OnVisualControl(int id);
    void Close();

    SettingsWindowServices m_services;
    std::function<void()> m_onClosed;
    HWND m_hwnd{};
    HWND m_tab{}, m_viewport{}, m_pageContent{};
    HWND m_runAtStartup{}, m_notifications{}, m_theme{}, m_language{};
    HWND m_hideMonitor{};
    CaptureFields m_captureFields;
    CapturePreferences m_captureDraft;
    HWND m_shadowEnabled{}, m_shadowPreset{}, m_cornersEnabled{}, m_cornerPreset{}, m_cornerMode{};
    HWND m_visualSliders[6]{}, m_visualValues[6]{};
    std::vector<HWND> m_visualControls;
    WindowVisualSettings m_visualDraft;
    UserSettings m_appliedDraft;
    std::unique_ptr<InputPage> m_inputPage;
    std::unique_ptr<InteractionPage> m_interactionPage;
    HWND m_pluginList{}, m_pluginToggle{}, m_pluginUninstall{}, m_pluginInstall{}, m_pluginCheckUpdates{};
    HWND m_pluginDetails{}, m_officialPlugins{}, m_thirdPartyPolicy{};
    HWND m_pluginSettings{};
    HWND m_aboutText{};
    HWND m_apply{}, m_footer{}, m_dirty{};
    bool m_hasDraft{};
    HFONT m_font{}, m_headingFont{};
    DesktopPalette m_palette = GetDesktopPalette();
    int m_scrollX{}, m_scrollY{}, m_contentWidth{}, m_contentHeight{};
    int m_wheelRemainder{};
    struct QuickKey { HWND label, button; size_t card; };
    std::vector<QuickKey> m_quickKeys;
    std::vector<RECT> m_generalCards;
    HWND m_detect{}, m_returnSource{}, m_search{};
    enum class EffectRole { Label, Toggle, Choice, Slider, Value, Help };
    struct EffectPlacement {
        HWND control;
        EffectRole role;
        int y;
    };
    std::vector<EffectPlacement> m_effectPlacements;
    int m_page = 0;
    bool m_closed = false;
    bool m_updateBusy=false;
    std::wstring m_updateNotice,m_checkWarnings;
    std::vector<PluginUpdate> m_updates;
    size_t m_nextUpdate=0;
    std::shared_ptr<int> m_updateLifetime=std::make_shared<int>(0);
    unsigned m_updateGeneration=0;
    bool m_pluginRestartPending = false;
    std::vector<SettingsPluginItem> m_plugins;
    std::vector<HWND> m_generalDecor, m_hotkeyDecor, m_generalHeadings, m_pluginHeadings;
    static inline std::once_flag s_classOnce;
};

} // namespace nskry
