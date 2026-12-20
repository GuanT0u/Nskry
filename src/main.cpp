#include "pch.h"
#include "ui/desktop_dialog_style.h"
#include "ui/toolbar_menu.h"
#include <shellscalingapi.h>
#include "ui/ui_preferences.h"
#include "ui/resources/resource.h"
#include "interop/window_enumerator.h"
#include "capture/d3d_device.h"
#include "capture/capture_session.h"
#include "capture/region_stream.h"
#include "ui/pip_window.h"
#include "ui/pin_window.h"
#include "ui/long_image_crop_window.h"
#include "ui/selection_window.h"
#include "ui/settings/settings_window.h"
#include "core/command_registry.h"
#include "core/app_restart.h"
#include "core/hotkey_manager.h"
#include "core/plugin_manager.h"
#include "core/plugin_package_manager.h"
#include "core/plugin_update_manager.h"
#include "core/plugin_registry.h"
#include "core/settings_manager.h"
#include "core/screenshot_filename.h"
#include "core/settings_service.h"
#include "core/settings_companion.h"
#include "core/settings_endpoint.h"
#include "core/single_instance.h"
#include "core/monitor_visibility_controller.h"
#include <utility>

// GDI+ for PNG saving (needs min/max workaround with NOMINMAX)
#include <algorithm>
#include <filesystem>
#include <optional>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")

#include <commdlg.h>     // GetSaveFileNameW
#include <shlobj.h>      // SHGetKnownFolderPath
#include <windowsx.h>
#include <shellapi.h>    // Shell_NotifyIconW

// ============================================================================
// Application globals
// ============================================================================

static HWND                                      g_mainHwnd = nullptr;
static nskry::HostGraphics g_graphics;
static std::unique_ptr<nskry::CaptureSession>    g_capture;
static std::unique_ptr<nskry::PipWindow>         g_pip;
static std::unique_ptr<nskry::MonitorVisibilityController> g_monitorVisibility;
static HWND g_monitorSource{};
static WPARAM g_monitorGeneration = 0;
static std::unique_ptr<nskry::SelectionWindow>   g_selectionWindow;
static std::unique_ptr<nskry::SettingsWindow>    g_settingsWindow;
static std::unique_ptr<nskry::SettingsCompanion> g_settingsCompanion;
static nskry::SettingsEndpoint*                   g_settingsEndpoint = nullptr;
static std::optional<std::wstring>               g_settingsPluginSelection;
static std::wstring                               g_settingsCompanionPath;
static std::unique_ptr<nskry::LongImageCropWindow> g_longImageEditor;
static std::vector<std::unique_ptr<nskry::PinWindow>> g_pins;
static nskry::SettingsWindowServices*             g_settingsServices = nullptr;
static bool                                      g_captureWorkflowActive = false;

static ULONG_PTR g_gdiplusToken = 0;

// ============================================================================
// Constants
// ============================================================================

static constexpr UINT WM_CLEANUP     = WM_APP + 1;
static constexpr UINT_PTR kPipIdleTimer = 0x504950;
static constexpr UINT WM_USER_TRAY   = WM_USER + 1;
static constexpr UINT WM_SETTINGS_CLOSED = WM_APP + 42;
static constexpr UINT WM_LONG_IMAGE_EDITOR_CLOSED = WM_APP + 43;
static constexpr UINT WM_PIN_CLOSED = WM_APP + 44;
static constexpr UINT WM_SETTINGS_REQUEST = WM_APP + 45;
static constexpr UINT WM_SETTINGS_COMPANION_CLOSED = WM_APP + 46;
static constexpr UINT WM_OPEN_SETTINGS_PREVIEW = WM_APP + 47;
static constexpr wchar_t MainWindowClass[] = L"NskryMain";
static std::function<void()> g_openSettingsPreview;
static bool g_previewFromTray{};
static bool g_previewAfterNativeClose{};

// ============================================================================
// Forward declarations
// ============================================================================

static LRESULT CALLBACK MainWndProc(HWND, UINT, WPARAM, LPARAM);
static void ShowSelectionOverlay(nskry::SelectionAction direct=nskry::SelectionAction::Cancel,
                                 std::wstring pluginId={}, std::wstring actionId={});
static void ShowSettings();
static void ShowNativeSettings(std::optional<std::wstring_view> pluginSelection = std::nullopt);
static void OnSelectionComplete(nskry::SelectionAction action, nskry::SelectionResult result, HWND foreground);
static void StartPiP(HWND targetHwnd, nskry::CropRegion crop, RECT screenRegion, nskry::AnnotationEngine engine = {});
static void CleanupPip(bool allowReopen = false);
static int32_t CopyBitmapToClipboard(HBITMAP hbmp);
static void OpenBitmapEditor(HBITMAP hbmp, int width, int height);
static void ShowPluginNotification(const wchar_t* message, int durationMs);
static void NotifyPinClosed(nskry::PinWindow* pin);
static void ExecuteImagePlugin(const std::wstring& pluginId, HBITMAP bitmap, int width, int height,
                               RECT sourceRegion, HWND sourceHwnd);
static nskry::ImageActions GetEnabledImageActions();
static bool SaveBitmapToFile(HBITMAP hbmp, int w, int h, HWND owner = nullptr, HWND source = nullptr);
static int32_t SavePluginBitmap(HWND owner, HBITMAP bitmap, HWND source) {
    return SaveBitmapToFile(bitmap, 0, 0, owner, source);
}
static int  GetPngEncoderClsid(CLSID* pClsid);
static bool RunPluginPackageCli(int& exitCode);
static bool SetRunAtStartup(bool enabled);
static std::vector<nskry::ShortcutDefinition> AllShortcuts() {
    auto rows=nskry::CoreShortcuts();auto plugins=nskry::PluginManager::Instance().GetShortcutDefinitions();
    for(auto& row:plugins) rows.push_back(std::move(row));
    nskry::AddBuiltinCapturePlaceholders(rows);
    return rows;
}

static void DispatchHotkey(const std::wstring &id) {
    if (id.empty() || nskry::CommandRegistry::Instance().Execute(id))
        return;
    const auto catalog = AllShortcuts();
    const auto row = std::find_if(catalog.begin(), catalog.end(), [&](const auto &shortcut) {
        return shortcut.id == id && !shortcut.pluginId.empty() && shortcut.kind == nskry::input::Kind::Global;
    });
    if (row == catalog.end())
        return;
    auto &plugins = nskry::PluginManager::Instance();
    if (row->pluginCommand) {
        std::wstring error;
        const auto local = id.substr((L"plugin." + row->pluginId + L".").size());
        if (!plugins.ExecuteCommand(row->pluginId, local, error))
            ShowPluginNotification(error.c_str(), 3000);
    } else if (plugins.IsCaptureActionAvailable(row->pluginId, row->captureAction)) {
        ShowSelectionOverlay(nskry::SelectionAction::Plugin, row->pluginId, row->captureAction);
    } else {
        ShowPluginNotification(L"This capture plugin is not installed or enabled.", 3000);
    }
}

struct StartupHintState {
    std::wstring text;
    HWND checkbox{};
    bool disableFutureHints{};
};

static LRESULT CALLBACK StartupHintWndProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    if (auto result = nskry::PaintDesktopDialog(hwnd, message, wp)) return result;
    auto* state = reinterpret_cast<StartupHintState*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (message) {
    case WM_CREATE: {
        HFONT font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));
        HWND text = ::CreateWindowExW(0, L"STATIC", state ? state->text.c_str() : L"", WS_CHILD | WS_VISIBLE,
            20, 18, 390, 92, hwnd, nullptr, nullptr, nullptr);
        if (text) ::SendMessageW(text, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        state->checkbox = ::CreateWindowExW(0, L"BUTTON", nskry::UiText(L"Do not show this message again", L"不再显示此提示"), WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
            20, 118, 260, 24, hwnd, reinterpret_cast<HMENU>(1), nullptr, nullptr);
        HWND ok = ::CreateWindowExW(0, L"BUTTON", nskry::UiText(L"OK", L"确定"), WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
            330, 152, 78, 28, hwnd, reinterpret_cast<HMENU>(IDOK), nullptr, nullptr);
        nskry::StyleDesktopDialog(hwnd);
        if (state->checkbox) ::SendMessageW(state->checkbox, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        if (ok) ::SendMessageW(ok, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            if (state && state->checkbox) state->disableFutureHints = ::SendMessageW(state->checkbox, BM_GETCHECK, 0, 0) == BST_CHECKED;
            ::DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE: ::DestroyWindow(hwnd); return 0;
    case WM_NCDESTROY: ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0); break;
    }
    return ::DefWindowProcW(hwnd, message, wp, lp);
}

static bool ShowStartupHint(const std::wstring& text) {
    static std::once_flag registered;
    std::call_once(registered, [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc); wc.lpfnWndProc = StartupHintWndProc;
        wc.hInstance = ::GetModuleHandleW(nullptr); wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = static_cast<HBRUSH>(::GetStockObject(WHITE_BRUSH));
        wc.lpszClassName = L"NskryStartupHint";
        ::RegisterClassExW(&wc);
    });
    StartupHintState state{ text };
    HWND dialog = ::CreateWindowExW(WS_EX_DLGMODALFRAME, L"NskryStartupHint", nskry::UiText(L"Nscry is ready", L"Nscry 已就绪"),
        WS_CAPTION | WS_SYSMENU | WS_POPUP | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, 430, 225,
        nullptr, nullptr, ::GetModuleHandleW(nullptr), &state);
    if (!dialog) return false;
    ::SetForegroundWindow(dialog);
    MSG message{};
    while (::IsWindow(dialog) && ::GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!::IsDialogMessageW(dialog, &message)) { ::TranslateMessage(&message); ::DispatchMessageW(&message); }
    }
    return state.disableFutureHints;
}

// ============================================================================
// WinMain
// ============================================================================

int WINAPI wWinMain(
    [[maybe_unused]] HINSTANCE hInstance,
    [[maybe_unused]] HINSTANCE hPrevInstance,
    [[maybe_unused]] PWSTR     pCmdLine,
    [[maybe_unused]] int       nCmdShow)
{
    int packageCliExitCode = 0;
    if (RunPluginPackageCli(packageCliExitCode)) return packageCliExitCode;

    const std::wstring_view launchOptions = pCmdLine ? pCmdLine : L"";
    const bool openPreview = launchOptions == L"--settings-poc --open-settings";
    const bool previewFromTray = launchOptions == L"--settings-poc";

    // Gate before COM, GPU, plugin state, tray and global shortcut registration.
    std::optional<nskry::SingleInstanceGuard> instance(std::in_place);
    if (instance->Status() == nskry::SingleInstanceGuard::Result::AlreadyRunning) {
        if (!openPreview) return 0;
        // The primary can hold the mutex before its message window exists.
        for (int attempt = 0; attempt < 40; ++attempt) {
            if (const HWND main = ::FindWindowExW(HWND_MESSAGE, nullptr, MainWindowClass, nullptr))
                return ::PostMessageW(main, WM_OPEN_SETTINGS_PREVIEW, 0, 0) ? 0 : 1;
            ::Sleep(50);
        }
        return 1;
    }
    if (instance->Status() == nskry::SingleInstanceGuard::Result::Failed) {
        const auto message = L"Unable to check whether Nscry is already running. Windows error: " +
                             std::to_wstring(instance->Error());
        ::MessageBoxW(nullptr, message.c_str(), L"Nscry", MB_ICONERROR);
        return 1;
    }

    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // GDI+ init (for PNG saving)
    Gdiplus::GdiplusStartupInput gdipInput;
    Gdiplus::GdiplusStartup(&g_gdiplusToken, &gdipInput, nullptr);

    // Hidden message-only main window
    {
        WNDCLASSEXW wc{};
        wc.cbSize       = sizeof(wc);
        wc.lpfnWndProc  = MainWndProc;
        wc.hInstance     = hInstance;
        wc.lpszClassName = MainWindowClass;
        ::RegisterClassExW(&wc);
    }
    g_mainHwnd = ::CreateWindowExW(
        0, MainWindowClass, L"Nscry", 0,
        0, 0, 0, 0,
        HWND_MESSAGE, nullptr, hInstance, nullptr);

    // Stage A core services: settings drive stable command IDs, which in turn
    // drive global hotkey registrations. UI can later edit settings without
    // reaching into main.cpp globals.
    auto& settings = nskry::SettingsManager::Instance();
    settings.Load();

    auto& commands = nskry::CommandRegistry::Instance();
    commands.Register(L"core.capture", []() { ShowSelectionOverlay(); });
    commands.Register(L"core.exit", []() { ::PostQuitMessage(0); });
    commands.Register(L"core.settings", []() { ShowSettings(); });

    auto& hotkeys = nskry::HotkeyManager::Instance();
    hotkeys.Initialize(g_mainHwnd);
    commands.Register(L"core.monitor",[]{ShowSelectionOverlay(nskry::SelectionAction::PiP);});
    nskry::PluginManager::Instance().SetShortcutProvider([&settings](const nskry::ShortcutDefinition& row){return settings.GetShortcutValue(row);});

    // Plugin Manager initialization
    NskryHostContext hostCtx{};
    hostCtx.structSize = sizeof(hostCtx);
    hostCtx.apiVersion = NSKRY_PLUGIN_API_VERSION;
    hostCtx.mainHwnd = g_mainHwnd;
    hostCtx.showNotification = ShowPluginNotification;
    hostCtx.copyBitmapToClipboard = CopyBitmapToClipboard;
    hostCtx.openBitmapEditor = OpenBitmapEditor;
    hostCtx.saveBitmapToFile = SavePluginBitmap;
    nskry::PluginRegistry pluginRegistry;
    nskry::PluginManager::Instance().SetGraphicsProvider([](NskryHostContext &context) {
        auto& device = g_graphics.BorrowForPlugin();
        context.d3dDevice = device.Device();
        context.d3dContext = device.Context();
    });
    nskry::PluginManager::Instance().SetCaptureService(nskry::RegionCaptureService());
    nskry::PluginManager::Instance().SetCaptureServiceV2(nskry::RegionCaptureServiceV2());
    nskry::PluginPackageManager packageManager(pluginRegistry);
    nskry::PluginUpdateManager pluginUpdateManager(pluginRegistry, packageManager);
    nskry::UpdateTask updateTask;
    std::wstring packageError;
    if (!pluginRegistry.Initialize() || !packageManager.Initialize()) {
        std::wstring registryError = L"Plugin registry could not be initialized. Plugins will be unavailable this session.";
        if (!packageError.empty()) registryError += L"\n\n" + packageError;
        ::MessageBoxW(nullptr, registryError.c_str(), L"Nscry", MB_ICONWARNING);
    } else {
        if (!packageManager.ApplyPendingOperations(&packageError))
            ::MessageBoxW(nullptr, packageError.empty() ? L"A pending plugin change could not be applied." : packageError.c_str(),
                          L"Nscry", MB_ICONWARNING);
        nskry::PluginManager::Instance().SetUiPreferencesProvider(nskry::DesktopUiPreferences);
        nskry::PluginManager::Instance().Initialize(pluginRegistry, hostCtx);
    }

    for(const auto& [id,shortcut]:nskry::GlobalShortcutBindings(AllShortcuts(), settings.GetUserSettings()))if(!shortcut.empty() && !hotkeys.Register(id,shortcut))
        ShowPluginNotification((L"Shortcut unavailable: "+shortcut+L". Use Settings or the tray menu.").c_str(),4000);
    nskry::SettingsService configuration(settings, hotkeys, AllShortcuts, SetRunAtStartup,
        [](const nskry::UserSettings& next, const nskry::UserSettings& previous, std::wstring& error) {
        for(const auto& report:nskry::PluginManager::Instance().RefreshInputConfiguration())
            if(report.status!=nskry::PluginEntry::InputReport::Status::Applied)
                error+=L"\n"+report.pluginId+L": "+report.message;
        if (g_monitorVisibility) {
            g_monitorVisibility->SetGlobal(next.hideMonitorOnSourceFocus);
            if (nskry::MonitorHideEnabled(next.hideMonitorOnSourceFocus, g_monitorVisibility->Override()) &&
                !g_monitorVisibility->EventsAvailable())
                ShowPluginNotification(L"Source-focus hiding has limited event support. Polling may be used; capture recycling requires source-destruction tracking.", 4500);
        }
        bool effectsReady = true;
        if (g_pip) {
            effectsReady = g_pip->SetVisualSettings(next.visuals);
            g_pip->SetHoverFade(next.capture);
            g_pip->SetSourceNavigation(g_monitorSource, next.capture.pipReturnOnDoubleClick);
        }
        for (auto& pin : g_pins) pin->SetHoverFade(next.capture);
        for (auto& pin : g_pins) effectsReady = pin->SetVisualSettings(next.visuals) && effectsReady;
        if (!effectsReady) ShowPluginNotification(L"Some optional window effects are unavailable; image content is unchanged.", 3500);
        if (next.theme != previous.theme || next.language != previous.language) {
            if (g_pip) ::SendMessageW(g_pip->Hwnd(), nskry::WM_NSKRY_REFRESH_UI, 0, 0);
            for (const auto &pin : g_pins)
                ::SendMessageW(pin->Hwnd(), nskry::WM_NSKRY_REFRESH_UI, 0, 0);
            if (g_longImageEditor)
                ::SendMessageW(g_longImageEditor->Hwnd(), nskry::WM_NSKRY_REFRESH_UI, 0, 0);
        }
    });
    nskry::SettingsWindowServices settingsServices;
    settingsServices.getShortcuts = AllShortcuts;
    settingsServices.setRecording = [&hotkeys](bool active) {
        if (!hotkeys.Suspend(active))
            ShowPluginNotification(L"Some global shortcuts could not be restored. Apply settings to retry.", 3500);
    };
    settingsServices.getSettings = [&configuration] { return configuration.Snapshot().settings; };
    settingsServices.applySettings = [&configuration](const nskry::UserSettings& next, std::wstring& error) {
        return configuration.Apply(next, error);
    };
    settingsServices.getPlugins = [&pluginRegistry, &settings, &packageManager]() {
        const auto pending = packageManager.PendingRestartActions();
        std::vector<nskry::SettingsPluginItem> items;
        for (const nskry::PluginRecord* record : pluginRegistry.GetAll()) {
            nskry::SettingsPluginItem item;
            item.hasSettings = record->manifest.settingsUiApi == 1;
            item.id = record->manifest.id;
            item.name = nskry::DesktopUiChinese() && !record->manifest.toolbarLabelZhCn.empty()
                ? record->manifest.toolbarLabelZhCn : record->manifest.name;
            item.version = record->manifest.version;
            item.author = record->manifest.author; item.enabled = record->enabled;
            item.description = record->manifest.description;
            item.description+=L"\n\nInput configuration: "+nskry::PluginManager::Instance().GetInputReport(record->manifest.id).message;
            item.homepage = record->manifest.homepage; item.repository = record->manifest.repository;
            item.updateUrl = record->source == nskry::PluginSource::Official ? settings.GetOfficialPluginCatalogUrl() : record->manifest.updateUrl;
            item.source = record->source;
            item.loadPolicy = record->manifest.loadPolicy == nskry::PluginLoadPolicy::Startup ? L"startup" : L"on_demand";
            item.minVersion = record->manifest.nskryMinVersion; item.maxVersion = record->manifest.nskryMaxVersion;
            if (!record->manifest.IsCompatibleWithHost()) item.status = nskry::UiText(L"Incompatible with this Nscry version", L"与当前 Nscry 版本不兼容");
            else item.status = record->enabled ? (record->loaded ? nskry::UiText(L"Enabled · Loaded", L"已启用 · 已加载") : nskry::UiText(L"Enabled · Not loaded", L"已启用 · 按需加载")) :
                (record->loaded ? nskry::UiText(L"Disabled · Loaded (restart to stop)", L"已禁用 · 重启后停止") : nskry::UiText(L"Disabled · Not loaded", L"已禁用 · 未加载"));
            const auto queued = std::find_if(pending.begin(), pending.end(), [&](const auto &entry) {
                return entry.first == item.id;
            });
            if (queued != pending.end()) {
                item.status += L" · ";
                item.status += queued->second == nskry::PluginRestartAction::Remove
                    ? nskry::UiText(L"Restart to uninstall", L"等待重启后卸载")
                    : nskry::UiText(L"Restart to update", L"等待重启后更新");
            }
            items.push_back(std::move(item));
        }
        return items;
    };
    settingsServices.setPluginEnabled = [&packageManager](const std::wstring& id, bool enabled) { return packageManager.SetEnabled(id, enabled); };
    settingsServices.showPluginSettings = [](const std::wstring &id, HWND owner) {
        return nskry::PluginManager::Instance().ShowPluginSettings(id, owner);
    };
    settingsServices.uninstallPlugin = [&packageManager](const std::wstring& id, std::wstring& error) {
        const auto result = packageManager.Uninstall(id); error = result.message; return result.success;
    };
    settingsServices.inspectPluginPackage = [&packageManager](const std::wstring& path, nskry::PluginManifest& manifest, std::wstring& error) {
        return packageManager.InspectPackage(path, manifest, &error);
    };
    settingsServices.installThirdPartyPlugin = [&packageManager](const std::wstring& path) {
        auto result = packageManager.InstallPackage(path, nskry::PluginSource::ThirdParty);
        if (result.needsOcrProvider && MessageBoxW(g_mainHwnd, nskry::UiText(
            L"Install the companion nskry-ocr-provider.nskryplugin from the same folder? It runs native code and receives screenshots for recognition.",
            L"同时安装同目录的 nskry-ocr-provider.nskryplugin 吗？它会运行本地代码，并接收需要识别的截图。"),
            L"Nscry", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
            return packageManager.InstallWithOcrProvider(path, nskry::PluginSource::ThirdParty);
        return result;
    };
    settingsServices.checkPluginUpdates = [&pluginUpdateManager, &settings, &updateTask](nskry::UpdateTask::Completion completion) {
        return updateTask.Start(pluginUpdateManager.MakeCheckWork(settings.GetOfficialPluginCatalogUrl()),std::move(completion));
    };
    settingsServices.downloadPluginUpdate = [&pluginUpdateManager, &updateTask](const nskry::PluginUpdate& update,nskry::UpdateTask::Completion completion,std::wstring& error) {
        auto work=pluginUpdateManager.MakeDownloadWork(update,error);
        return work && updateTask.Start(std::move(work),std::move(completion));
    };
    settingsServices.commitPluginUpdate=[&pluginUpdateManager](const nskry::PluginUpdate& update,const nskry::DownloadedUpdate& download){return pluginUpdateManager.CommitDownload(update,download);};
    settingsServices.cancelPluginUpdate=[&updateTask]{updateTask.Cancel();};
    nskry::AppRestart replacement;
    settingsServices.restartApp = [&replacement]() {
        const DWORD error = replacement.Prepare();
        if (error == ERROR_SUCCESS) ::PostQuitMessage(0);
        return error;
    };
    settingsServices.getOfficialPluginsPageUrl = [&settings]() { return settings.GetOfficialPluginsPageUrl(); };
    g_settingsServices = &settingsServices;
    std::optional<nskry::SettingsEndpoint> settingsEndpoint;
    const auto initializePreview = [&] {
        if (g_settingsCompanion) return;
        std::wstring modulePath(32768, L'\0');
        const auto length = ::GetModuleFileNameW(nullptr, modulePath.data(), static_cast<DWORD>(modulePath.size()));
        if (length && length < modulePath.size()) {
            modulePath.resize(length);
            g_settingsCompanionPath = (std::filesystem::path(modulePath).parent_path() /
                                       L"settings-poc" / L"Nscry.Settings.exe").wstring();
            settingsEndpoint.emplace(configuration, AllShortcuts, [&settingsServices] {
                using nskry::json::Value;
                Value::Array plugins;
                for (const auto& plugin : settingsServices.getPlugins())
                    plugins.emplace_back(Value::Object{{L"id", Value(plugin.id)}, {L"name", Value(plugin.name)},
                        {L"version", Value(plugin.version)}, {L"description", Value(plugin.description)},
                        {L"author", Value(plugin.author)}, {L"enabled", Value(plugin.enabled)},
                        {L"status", Value(plugin.status)}});
                return Value(std::move(plugins));
            }, settingsServices.setRecording, [](std::wstring pluginId) {
                g_settingsPluginSelection = std::move(pluginId);
            });
            g_settingsEndpoint = &*settingsEndpoint;
            g_settingsCompanion = std::make_unique<nskry::SettingsCompanion>(g_mainHwnd,
                WM_SETTINGS_REQUEST, WM_SETTINGS_COMPANION_CLOSED);
        }
    };
    g_openSettingsPreview = [&] {
        if (g_settingsWindow) {
            if (!g_previewAfterNativeClose) {
                g_previewAfterNativeClose = true;
                if (!g_settingsWindow->RequestClose()) g_previewAfterNativeClose = false;
            }
            return;
        }
        initializePreview();
        if (g_settingsCompanion && g_settingsCompanion->Open(g_settingsCompanionPath)) return;
        ShowNativeSettings();
    };
    g_previewFromTray = previewFromTray;
    if (g_previewFromTray) initializePreview();

    // System Tray Icon
    NOTIFYICONDATAW nid{};
    nid.cbSize           = sizeof(nid);
    nid.hWnd             = g_mainHwnd;
    nid.uID              = 1;
    nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_USER_TRAY;
    nid.hIcon            = ::LoadIconW(::GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_NSKRY));
    const std::wstring captureShortcut = settings.GetHotkey(L"core.capture");
    wcscpy_s(nid.szTip, (L"Nscry (" + captureShortcut + L")").c_str());
    if (::Shell_NotifyIconW(NIM_ADD, &nid)) {
        nid.uVersion = NOTIFYICON_VERSION_4;
        ::Shell_NotifyIconW(NIM_SETVERSION, &nid);
    }

    // Notify user
    auto startupSettings = settings.GetUserSettings();
    if (startupSettings.showStartupHint) {
        const std::wstring startupMessage = std::wstring(nskry::UiText(L"Nscry is running in the background.\n\n", L"Nscry 正在后台运行。\n\n")) +
            L"  " + settings.GetHotkey(L"core.capture") + nskry::UiText(L" — capture a window\n", L" — 框选截图\n") +
            L"  " + settings.GetHotkey(L"core.exit") + nskry::UiText(L" — quit", L" — 退出");
        if (ShowStartupHint(startupMessage)) {
            startupSettings.showStartupHint = false;
            settings.SetUserSettings(startupSettings);
            settings.Save();
        }
    }

    if (openPreview) g_openSettingsPreview();

    // Message loop
    MSG msg{};
    while (::GetMessageW(&msg, nullptr, 0, 0)) {
        if ((g_longImageEditor && g_longImageEditor->HandleTab(msg)) ||
            (g_settingsWindow && g_settingsWindow->HandleInput(msg)))
            continue;
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }

    // Cleanup
    g_openSettingsPreview = {};
    g_settingsCompanion.reset();
    if (g_settingsEndpoint) g_settingsEndpoint->Disconnect();
    g_settingsEndpoint = nullptr;
    updateTask.Shutdown(); // Join/cancel before Registry/services or plugin shutdown.
    nskry::PluginManager::Instance().Shutdown();
    ::Shell_NotifyIconW(NIM_DELETE, &nid);
    CleanupPip();
    g_pins.clear();
    g_longImageEditor.reset();
    g_selectionWindow.reset();
    g_settingsWindow.reset();
    g_settingsServices = nullptr;
    nskry::HotkeyManager::Instance().Shutdown();
    nskry::CommandRegistry::Instance().Clear();
    g_graphics.PluginsStopped();
    Gdiplus::GdiplusShutdown(g_gdiplusToken);

    if (replacement.Pending()) {
        instance.reset();
        if (const DWORD error = replacement.Start(); error != ERROR_SUCCESS) {
            const auto message = nskry::UiText(L"Could not restart Nscry. Windows error: ", L"无法重启 Nscry。Windows 错误代码：") +
                std::to_wstring(error);
            ::MessageBoxW(nullptr, message.c_str(), L"Nscry", MB_OK | MB_ICONERROR);
            return 1;
        }
    }
    return static_cast<int>(msg.wParam);
}

// Package CLI is intentionally small: installers and future Settings UI use
// the same PluginPackageManager rather than maintaining another install path.
static bool RunPluginPackageCli(int& exitCode) {
    int argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (!argv) return false;

    std::wstring packagePath;
    nskry::PluginSource source = nskry::PluginSource::Local;
    bool silent = false, withOcr = false;
    for (int i = 1; i < argc; ++i) {
        const std::wstring arg = argv[i];
        if (arg == L"--install-plugin" && i + 1 < argc) packagePath = argv[++i];
        else if (arg == L"--with-ocr-provider") withOcr = true;
        else if (arg == L"--source" && i + 1 < argc) {
            const std::wstring value = argv[++i];
            if (value == L"official") source = nskry::PluginSource::Official;
            else if (value == L"third_party") source = nskry::PluginSource::ThirdParty;
        } else if (arg == L"--silent") {
            silent = true;
        }
    }
    ::LocalFree(argv);
    if (packagePath.empty()) return false;

    nskry::PluginRegistry registry;
    nskry::PluginPackageManager packageManager(registry);
    nskry::PluginPackageResult result;
    if (!registry.Initialize() || !packageManager.Initialize()) {
        result.message = L"Plugin package service could not be initialized.";
    } else {
        result = withOcr ? packageManager.InstallWithOcrProvider(packagePath, source) : packageManager.InstallPackage(packagePath, source);
    }
    exitCode = result.success ? 0 : 1;
    if (!silent) {
        ::MessageBoxW(nullptr, result.message.c_str(), L"Nscry Plugin Installer",
            result.success ? MB_ICONINFORMATION : MB_ICONERROR);
    }
    return true;
}

static bool SetRunAtStartup(bool enabled) {
    HKEY key{};
    const wchar_t* path = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    if (::RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    LONG result = ERROR_SUCCESS;
    if (enabled) {
        wchar_t executable[MAX_PATH]{};
        if (::GetModuleFileNameW(nullptr, executable, MAX_PATH) == 0) result = ERROR_FILE_NOT_FOUND;
        else {
            const std::wstring command = L"\"" + std::wstring(executable) + L"\"";
            result = ::RegSetValueExW(key, L"Nskry", 0, REG_SZ,
                reinterpret_cast<const BYTE*>(command.c_str()), static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
        }
    } else {
        result = ::RegDeleteValueW(key, L"Nskry");
        if (result == ERROR_FILE_NOT_FOUND) result = ERROR_SUCCESS;
    }
    ::RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

// ============================================================================
// Main window proc
// ============================================================================

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_HOTKEY:
        DispatchHotkey(nskry::HotkeyManager::Instance().CommandForHotkeyId(static_cast<int>(wp)));
        return 0;
    case WM_CLEANUP:
        if (wp && wp != g_monitorGeneration) return 0;
        CleanupPip(true);
        return 0;
    case WM_TIMER:
        if (wp == kPipIdleTimer) {
            ::KillTimer(hwnd, kPipIdleTimer);
            const auto idle = g_graphics.ExpireIdle();
            if (idle.remainingMs && !::SetTimer(hwnd, kPipIdleTimer, idle.remainingMs, nullptr))
                g_graphics.DropIdle();
            if (idle.released) {
                // Return unused process heap pages once per expired PiP burst.
                // No periodic trimming and no eviction of active working sets.
                HEAP_OPTIMIZE_RESOURCES_INFORMATION info{HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION, 0};
                ::HeapSetInformation(::GetProcessHeap(), HeapOptimizeResources, &info, sizeof(info));
            }
            return 0;
        }
        break;
    case WM_SETTINGS_CLOSED:
        g_settingsWindow.reset();
        if (std::exchange(g_previewAfterNativeClose, false) && g_openSettingsPreview)
            g_openSettingsPreview();
        return 0;
    case WM_OPEN_SETTINGS_PREVIEW:
        if (g_openSettingsPreview) g_openSettingsPreview();
        return 0;
    case WM_SETTINGS_REQUEST:
        if (g_settingsCompanion && g_settingsEndpoint) {
            if (const auto request = g_settingsCompanion->TakeRequest()) {
                try {
                    g_settingsCompanion->Reply(g_settingsEndpoint->Dispatch(*request));
                } catch (...) {
                    g_settingsCompanion->Reply(nskry::settings_wire::Error(request->id,
                        L"internalError", L"Unable to complete the settings request."));
                }
            }
        }
        return 0;
    case WM_SETTINGS_COMPANION_CLOSED:
        if (g_settingsCompanion && g_settingsEndpoint) {
            g_settingsEndpoint->Disconnect();
            auto selection = std::exchange(g_settingsPluginSelection, std::nullopt);
            const bool fallback = g_settingsCompanion->HandleClosed();
            if (selection) ShowNativeSettings(*selection);
            else if (fallback) ShowNativeSettings();
        }
        return 0;
    case WM_LONG_IMAGE_EDITOR_CLOSED:
        g_longImageEditor.reset();
        return 0;
    case WM_PIN_CLOSED: {
        const auto* closed = reinterpret_cast<nskry::PinWindow*>(lp);
        std::erase_if(g_pins, [closed](const auto& pin) { return pin.get() == closed; });
        return 0;
    }
    case WM_USER_TRAY:
        if (LOWORD(lp) == WM_LBUTTONDBLCLK || LOWORD(lp) == NIN_KEYSELECT) {
            nskry::CommandRegistry::Instance().Execute(L"core.capture");
        }
        else if ((LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU)) {
            POINT pt{};
            if (LOWORD(lp) == WM_CONTEXTMENU)
                pt = {GET_X_LPARAM(wp), GET_Y_LPARAM(wp)};
            else
                ::GetCursorPos(&pt);
            UINT dpi = 96, dpiY = 96;
            ::GetDpiForMonitor(::MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpi, &dpiY);
            nskry::ToolbarMenu menu(dpi);
            const auto label = [](std::wstring text, const wchar_t* command) {
                const auto &shortcut = nskry::SettingsManager::Instance().GetHotkey(command);
                if (!shortcut.empty())
                    text += L"\t" + shortcut;
                return text;
            };
            menu.Add(1001, label(nskry::UiText(L"Capture", L"截图"), L"core.capture"));
            menu.Add(1003, label(nskry::UiText(L"Settings…", L"设置…"), L"core.settings"));
            menu.Separator();
            menu.Add(1002, label(nskry::UiText(L"Quit", L"退出"), L"core.exit"));
            ::SetForegroundWindow(hwnd);
            const auto cmd = menu.ShowAtScreen(hwnd, {pt.x, pt.y, pt.x + 1, pt.y + 1}, 1001);
            ::PostMessageW(hwnd, WM_NULL, 0, 0);
            if (cmd == 1001) nskry::CommandRegistry::Instance().Execute(L"core.capture");
            if (cmd == 1003) nskry::CommandRegistry::Instance().Execute(L"core.settings");
            if (cmd == 1002) nskry::CommandRegistry::Instance().Execute(L"core.exit");
        }
        return 0;
    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

static void ShowSettings() {
    if (g_settingsCompanion && (g_settingsCompanion->ChildProcessId() ||
        g_previewFromTray) &&
        g_settingsCompanion->Open(g_settingsCompanionPath)) return;
    ShowNativeSettings();
}

static void ShowNativeSettings(std::optional<std::wstring_view> pluginSelection) {
    if (!g_settingsServices || g_settingsWindow) return;
    g_settingsWindow = std::make_unique<nskry::SettingsWindow>(*g_settingsServices, []() {
        ::PostMessageW(g_mainHwnd, WM_SETTINGS_CLOSED, 0, 0);
    });
    g_settingsWindow->Show(g_mainHwnd, pluginSelection);
}

static void CleanupPip(bool allowReopen) {
    ++g_monitorGeneration; // Invalidate queued notifications from an older monitor.
    auto device = allowReopen && g_pip ? g_graphics.Current() : nullptr;
    g_monitorVisibility.reset();
    g_capture.reset();
    g_pip.reset();
    if (!allowReopen) {
        ::KillTimer(g_mainHwnd, kPipIdleTimer);
        g_graphics.DropIdle();
    } else if (g_graphics.Park(std::move(device)) &&
               !::SetTimer(g_mainHwnd, kPipIdleTimer, nskry::HostGraphics::ReopenMs, nullptr)) {
        g_graphics.DropIdle();
    }
}

static void OpenBitmapEditor(HBITMAP hbmp, int width, int height) {
    if (!hbmp || width <= 0 || height <= 0) {
        if (hbmp) ::DeleteObject(hbmp);
        return;
    }
    // A capture session owns its editor. Keeping one focused avoids two large
    // live DIBs consuming memory if the toolbar button is clicked repeatedly.
    if (g_longImageEditor) {
        ::DeleteObject(hbmp);
        return;
    }
    g_longImageEditor = std::make_unique<nskry::LongImageCropWindow>(hbmp, width, height,
        []() { ::PostMessageW(g_mainHwnd, WM_LONG_IMAGE_EDITOR_CLOSED, 0, 0); },
        GetEnabledImageActions(),
        [](HWND, HBITMAP bitmap, int, int) { return CopyBitmapToClipboard(bitmap) != 0; },
        [](HWND owner, HBITMAP bitmap, int width, int height) {
            return SaveBitmapToFile(bitmap, width, height, owner);
        });
    if (!g_longImageEditor->Show(g_mainHwnd)) {
        g_longImageEditor.reset();
        ShowPluginNotification(L"The long screenshot editor could not be created.", 3500);
    }
}

// ============================================================================
// Selection overlay
// ============================================================================

static NskryHostContext SelectionPluginContext(const nskry::SelectionResult &result, HWND foreground) {
    NskryHostContext context{};
    context.structSize = sizeof(context);
    context.apiVersion = NSKRY_PLUGIN_API_VERSION;
    context.mainHwnd = g_mainHwnd;
    context.capturedBitmap = result.bitmap.get();
    context.capturedRegion = result.screenRegion;
    context.sourceHwnd = result.targetHwnd;
    context.showNotification = ShowPluginNotification;
    context.copyBitmapToClipboard = CopyBitmapToClipboard;
    context.openBitmapEditor = OpenBitmapEditor;
    context.saveBitmapToFile = SavePluginBitmap;
    context.screenSelection = 1;
    context.selectionReturnHwnd = foreground;
    return context;
}

static uint64_t g_selectionPreviewToken{};
static int32_t IsSelectionPreviewCurrent(uint64_t token) {
    return g_selectionWindow && token == g_selectionPreviewToken && g_selectionWindow->PreviewPending();
}

static void ShowSelectionOverlay(nskry::SelectionAction direct,std::wstring pluginId,std::wstring actionId) {
    if (g_captureWorkflowActive) {
        ShowPluginNotification(L"A capture or plugin workflow is already active.", 2500);
        return;
    }
    g_captureWorkflowActive = true;
    g_selectionWindow.reset();

    const auto foreground = ::GetForegroundWindow();
    g_selectionWindow = std::make_unique<nskry::SelectionWindow>(
        [foreground](nskry::SelectionAction action, nskry::SelectionResult result) {
            g_selectionWindow.reset();
            OnSelectionComplete(action, std::move(result), foreground);
            g_captureWorkflowActive = false;
        }, nskry::PluginManager::Instance().GetEnabledToolbarActions(nskry::DesktopUiPreferences().language),
        direct,std::move(pluginId),std::move(actionId));
    g_selectionWindow->SetPreviewCallback([foreground](const nskry::SelectionResult &result) {
        auto context = SelectionPluginContext(result, foreground);
        context.selectionPreviewToken = ++g_selectionPreviewToken;
        context.selectionPreviewOwner = g_selectionWindow->Hwnd();
        context.isSelectionPreviewCurrent = IsSelectionPreviewCurrent;
        context.completeSelectionPreview = [](uint64_t token, HBITMAP bitmap) -> int32_t {
            return IsSelectionPreviewCurrent(token) && g_selectionWindow->CompletePreview(bitmap);
        };
        context.completeAdjacentSelectionPreview = [](uint64_t token, HBITMAP bitmap) -> int32_t {
            return IsSelectionPreviewCurrent(token) && g_selectionWindow->CompletePreview(bitmap, true);
        };
        return nskry::PluginManager::Instance().PreviewSelection(result.pluginId, context);
    });
    g_selectionWindow->Show();
}

// ============================================================================
// Handle the user's chosen action
// ============================================================================

static void OnSelectionComplete(nskry::SelectionAction action, nskry::SelectionResult result, HWND foreground) {
    switch (action) {
    case nskry::SelectionAction::Copy:
        if (result.bitmap) {
            if (!CopyBitmapToClipboard(result.bitmap.get()))
                ShowPluginNotification(L"The screenshot could not be copied to the clipboard.", 3500);
        }
        break;

    case nskry::SelectionAction::Save:
        if (result.bitmap) {
            SaveBitmapToFile(result.bitmap.get(), result.bitmapWidth, result.bitmapHeight, nullptr, result.targetHwnd);
        }
        break;

    case nskry::SelectionAction::Edit:
        OpenBitmapEditor(result.bitmap.release(), result.bitmapWidth, result.bitmapHeight);
        break;

    case nskry::SelectionAction::Pin:
        if (result.bitmap) {
            auto pin = std::make_unique<nskry::PinWindow>(
                result.bitmap.get(), result.bitmapWidth, result.bitmapHeight, NotifyPinClosed,
                GetEnabledImageActions(), result.screenRegion, OpenBitmapEditor, std::move(result.annotationEngine));
            result.bitmap.release(); // PinWindow now owns the bitmap.
            pin->SetVisualSettings(nskry::SettingsManager::Instance().GetUserSettings().visuals);
            pin->SetHoverFade(nskry::SettingsManager::Instance().Capture());
            if (pin->Show()) g_pins.push_back(std::move(pin));
            else ShowPluginNotification(L"The pin window could not be created.", 3500);
        }
        break;

    case nskry::SelectionAction::PiP:
        if (result.targetHwnd)
            StartPiP(result.targetHwnd, result.crop, result.screenRegion, std::move(result.annotationEngine));
        else ShowPluginNotification(nskry::UiText(L"Select a region inside a window to start monitoring.",
                                                  L"请在一个窗口内框选要监控的区域。"), 3000);
        break;

    case nskry::SelectionAction::Plugin:
        if (result.bitmap && !result.pluginId.empty()) {
            auto context = SelectionPluginContext(result, foreground);
            if (!nskry::PluginManager::Instance().ExecutePlugin(result.pluginId, context, result.pluginActionId))
                ShowPluginNotification(L"The plugin could not be loaded or did not complete successfully.", 3500);
        }
        break;

    case nskry::SelectionAction::Cancel:
        // bitmap already cleaned up by SelectionWindow
        break;
    }
}

static void ExecuteImagePlugin(const std::wstring& pluginId, HBITMAP bitmap, int width, int height,
                               RECT sourceRegion, HWND sourceHwnd) {
    if (pluginId.empty() || !bitmap || width <= 0 || height <= 0) return;
    NskryHostContext context{};
    context.structSize = sizeof(context);
    context.apiVersion = NSKRY_PLUGIN_API_VERSION;
    context.mainHwnd = g_mainHwnd;
    context.capturedBitmap = bitmap;
    context.capturedRegion = sourceRegion;
    context.sourceHwnd = sourceHwnd;
    context.showNotification = ShowPluginNotification;
    context.copyBitmapToClipboard = CopyBitmapToClipboard;
    context.openBitmapEditor = OpenBitmapEditor;
    context.saveBitmapToFile = SavePluginBitmap;
    if (!nskry::PluginManager::Instance().ExecutePlugin(pluginId, context))
        ShowPluginNotification(L"The image action could not be loaded or did not complete successfully.", 3500);
}

static nskry::ImageActions GetEnabledImageActions() {
    nskry::ImageActions actions;
    for (const nskry::PluginImageAction& plugin : nskry::PluginManager::Instance().GetEnabledImageActions()) {
        nskry::ImageAction action;
        action.id = plugin.id;
        action.label = plugin.label;
        action.icon = plugin.icon;
        if (plugin.preview) action.preview = [id = plugin.id](NskryHostContext& context) {
            context.mainHwnd = g_mainHwnd;
            context.showNotification = ShowPluginNotification;
            if (nskry::PluginManager::Instance().PreviewImage(id, context)) return true;
            ShowPluginNotification(nskry::UiText(L"Could not start the floating image action.", L"无法在浮窗中开始图片操作。"), 3500);
            return false;
        };
        action.invoke = [id = plugin.id](HBITMAP bitmap, int width, int height, RECT region, HWND sourceHwnd) {
            ExecuteImagePlugin(id, bitmap, width, height, region, sourceHwnd);
        };
        actions.push_back(std::move(action));
    }
    return actions;
}

// ============================================================================
// Start PiP live capture
// ============================================================================

static void StartPiP(HWND targetHwnd, nskry::CropRegion crop, RECT screenRegion, nskry::AnnotationEngine engine) {
    CleanupPip(true);
    const WPARAM generation = g_monitorGeneration;
    g_monitorSource = targetHwnd;

    try {
        ::KillTimer(g_mainHwnd, kPipIdleTimer);
        auto device = g_graphics.Acquire();
        g_pip = std::make_unique<nskry::PipWindow>(
            device,
            static_cast<UINT>(crop.width),
            static_cast<UINT>(crop.height),
            [generation]() { ::PostMessageW(g_mainHwnd, WM_CLEANUP, generation, 0); },
            std::move(engine),
            GetEnabledImageActions(), screenRegion, OpenBitmapEditor);

        g_capture = std::make_unique<nskry::CaptureSession>(
            device, targetHwnd, crop);

        g_capture->SetFrameCallback(
            [](ID3D11Texture2D* tex, UINT w, UINT h) {
                if (g_pip) g_pip->RenderFrame(tex, w, h);
            });
        g_capture->SetClosedCallback([generation] { ::PostMessageW(g_mainHwnd, WM_CLEANUP, generation, 0); });

        // RenderFrame skips invisible windows. Show the monitor before the
        // first frame can arrive, including for sources that rarely repaint.
        g_pip->SetCaptureStatus(nskry::UiText(L"Waiting for the source window…", L"正在等待来源窗口的画面…"), true);
        const auto& capturePreferences = nskry::SettingsManager::Instance().Capture();
        g_pip->PositionAtScreenCorner(capturePreferences.pipCorner, screenRegion);
        g_pip->SetSourceNavigation(targetHwnd, capturePreferences.pipReturnOnDoubleClick);
        g_pip->SetHoverFade(capturePreferences);
        g_pip->Show();
        g_pip->SetVisualSettings(nskry::SettingsManager::Instance().GetUserSettings().visuals);
        g_capture->Start();
        g_monitorVisibility = std::make_unique<nskry::MonitorVisibilityController>(targetHwnd, g_pip->Hwnd(),
            [] { return g_pip && g_pip->IsProtectedInteraction(); },
            [targetHwnd, crop, generation, device, explainedHide = false](bool hidden, bool paused, bool release) mutable {
                if (!g_pip) return;
                if (release) { g_capture.reset(); return; }
                // A resumed session can publish a frame immediately as well.
                g_pip->SetAutoHidden(hidden);
                if (hidden && !std::exchange(explainedHide, true))
                    ShowPluginNotification(nskry::UiText(
                        L"Monitor hidden while its source has focus. Switch windows to show it.",
                        L"监控已自动隐藏。切换到其他窗口后会重新显示。"), 4000);
                if (!paused && !g_capture) {
                    g_pip->SetCaptureStatus(nskry::UiText(L"Waiting for a fresh live frame...", L"正在等待画面更新…"), true);
                    try {
                        auto capture = std::make_unique<nskry::CaptureSession>(device, targetHwnd, crop);
                        capture->SetFrameCallback([](ID3D11Texture2D* tex, UINT w, UINT h) {
                            if (g_pip) g_pip->RenderFrame(tex, w, h);
                        });
                        capture->SetClosedCallback([generation] { ::PostMessageW(g_mainHwnd, WM_CLEANUP, generation, 0); });
                        capture->Start(); g_capture = std::move(capture);
                    } catch (...) {
                        g_pip->SetCaptureStatus(nskry::UiText(L"Capture paused: reopen this monitor to retry.", L"采集已暂停。重新打开画中画可重试。"));
                        ShowPluginNotification(L"Unable to resume capture. Reopen the monitor to retry.", 3500);
                    }
                }
                if (g_capture) g_capture->SetProcessingEnabled(!paused);
            }, [generation] { ::PostMessageW(g_mainHwnd, WM_CLEANUP, generation, 0); });
        g_pip->SetVisibilityServices([] { if (g_monitorVisibility) g_monitorVisibility->Refresh(); },
            [] { return g_monitorVisibility ? g_monitorVisibility->Override() : nskry::MonitorHideOverride::FollowGlobal; },
            [](nskry::MonitorHideOverride choice) {
                if (!g_monitorVisibility) return;
                g_monitorVisibility->SetOverride(choice);
                if (nskry::MonitorHideEnabled(nskry::SettingsManager::Instance().GetUserSettings().hideMonitorOnSourceFocus, choice) &&
                    !g_monitorVisibility->EventsAvailable())
                    ShowPluginNotification(L"Source-focus hiding has limited event support. Polling may be used; capture recycling requires source-destruction tracking.", 4500);
            });
        g_monitorVisibility->SetGlobal(nskry::SettingsManager::Instance().GetUserSettings().hideMonitorOnSourceFocus);
        if (nskry::SettingsManager::Instance().GetUserSettings().hideMonitorOnSourceFocus && !g_monitorVisibility->EventsAvailable())
            ShowPluginNotification(L"Source-focus hiding has limited event support. Polling may be used; capture recycling requires source-destruction tracking.", 4500);
        g_monitorVisibility->Refresh();

    } catch (const winrt::hresult_error& e) {
        CleanupPip();
        std::wstring msg = L"Capture failed:\n";
        msg += e.message().c_str();
        ::MessageBoxW(nullptr, msg.c_str(), L"Nscry", MB_ICONERROR);
    } catch (const std::exception& e) {
        CleanupPip();
        ::MessageBoxA(nullptr, e.what(), "Nscry", MB_ICONERROR);
    }
}

// ============================================================================
// Clipboard
// ============================================================================

static int32_t CopyBitmapToClipboard(HBITMAP hbmp) {
    if (!hbmp) return 0;
    BITMAP bitmapInfo{};
    if (!::GetObjectW(hbmp, sizeof(bitmapInfo), &bitmapInfo) || bitmapInfo.bmWidth <= 0 || bitmapInfo.bmHeight <= 0) return 0;

    const unsigned long long imageBytes = static_cast<unsigned long long>(bitmapInfo.bmWidth) *
        static_cast<unsigned long long>(bitmapInfo.bmHeight) * 4ULL;
    if (imageBytes > MAXDWORD || imageBytes > SIZE_MAX - sizeof(BITMAPINFOHEADER)) return 0;

    BITMAPINFOHEADER header{};
    header.biSize = sizeof(header);
    header.biWidth = bitmapInfo.bmWidth;
    header.biHeight = bitmapInfo.bmHeight; // bottom-up CF_DIB
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    header.biSizeImage = static_cast<DWORD>(imageBytes);

    HGLOBAL dib = ::GlobalAlloc(GMEM_MOVEABLE, sizeof(header) + header.biSizeImage);
    if (!dib) return 0;
    void* memory = ::GlobalLock(dib);
    if (!memory) { ::GlobalFree(dib); return 0; }
    std::memcpy(memory, &header, sizeof(header));
    BITMAPINFO request{};
    request.bmiHeader = header;
    HDC dc = ::GetDC(nullptr);
    if (!dc) { ::GlobalUnlock(dib); ::GlobalFree(dib); return 0; }
    const int rows = ::GetDIBits(dc, hbmp, 0, bitmapInfo.bmHeight,
        static_cast<BYTE*>(memory) + sizeof(header), &request, DIB_RGB_COLORS);
    ::ReleaseDC(nullptr, dc);
    ::GlobalUnlock(dib);
    if (rows != bitmapInfo.bmHeight) { ::GlobalFree(dib); return 0; }

    HBITMAP bitmapCopy = static_cast<HBITMAP>(::CopyImage(hbmp, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
    bool opened = false;
    for (int attempt = 0; attempt < 6 && !opened; ++attempt) {
        opened = ::OpenClipboard(nullptr) != FALSE;
        if (!opened) ::Sleep(20);
    }
    if (!opened) { ::GlobalFree(dib); if (bitmapCopy) ::DeleteObject(bitmapCopy); return 0; }
    if (!::EmptyClipboard()) {
        ::CloseClipboard(); ::GlobalFree(dib); if (bitmapCopy) ::DeleteObject(bitmapCopy); return 0;
    }
    const bool dibPublished = ::SetClipboardData(CF_DIB, dib) != nullptr;
    if (!dibPublished) ::GlobalFree(dib);
    const bool bitmapPublished = bitmapCopy && ::SetClipboardData(CF_BITMAP, bitmapCopy) != nullptr;
    if (bitmapCopy && !bitmapPublished) ::DeleteObject(bitmapCopy);
    ::CloseClipboard();
    return dibPublished || bitmapPublished ? 1 : 0;
}

static void ShowPluginNotification(const wchar_t* message, int durationMs) {
    if (!message || !*message || !g_mainHwnd) return;
    if (!nskry::SettingsManager::Instance().GetUserSettings().notifications) return;
    NOTIFYICONDATAW notification{};
    notification.cbSize = sizeof(notification);
    notification.hWnd = g_mainHwnd;
    notification.uID = 1;
    notification.uFlags = NIF_INFO;
    notification.dwInfoFlags = NIIF_INFO;
    notification.uTimeout = static_cast<UINT>((std::clamp)(durationMs, 1000, 30000));
    ::wcsncpy_s(notification.szInfo, message, _TRUNCATE);
    ::wcsncpy_s(notification.szInfoTitle, L"Nscry", _TRUNCATE);
    ::Shell_NotifyIconW(NIM_MODIFY, &notification);
}

static void NotifyPinClosed(nskry::PinWindow* pin) {
    if (pin && g_mainHwnd)
        ::PostMessageW(g_mainHwnd, WM_PIN_CLOSED, 0, reinterpret_cast<LPARAM>(pin));
}

// ============================================================================
// Save to file (PNG via GDI+)
// ============================================================================

static int GetPngEncoderClsid(CLSID* pClsid) {
    UINT num = 0, size = 0;
    Gdiplus::GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;

    auto pInfo = reinterpret_cast<Gdiplus::ImageCodecInfo*>(malloc(size));
    if (!pInfo) return -1;

    Gdiplus::GetImageEncoders(num, size, pInfo);
    for (UINT i = 0; i < num; i++) {
        if (wcscmp(pInfo[i].MimeType, L"image/png") == 0) {
            *pClsid = pInfo[i].Clsid;
            free(pInfo);
            return static_cast<int>(i);
        }
    }
    free(pInfo);
    return -1;
}

static bool SaveBitmapToFile(HBITMAP hbmp, int /*w*/, int /*h*/, HWND owner, HWND source) {
    std::wstring application = L"Nscry";
    DWORD processId{};
    if (source) ::GetWindowThreadProcessId(source, &processId);
    if (processId) {
        if (const HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId)) {
            wchar_t path[MAX_PATH]{};
            DWORD length = ARRAYSIZE(path);
            if (::QueryFullProcessImageNameW(process, 0, path, &length))
                application = std::filesystem::path(path).stem().wstring();
            ::CloseHandle(process);
        }
    }
    wchar_t szFile[MAX_PATH]{};
    wcscpy_s(szFile, nskry::ScreenshotFilename(nskry::SettingsManager::Instance().Capture().filenameTemplate,
        application).c_str());

    OPENFILENAMEW ofn{};
    ofn.lStructSize  = sizeof(ofn);
    ofn.hwndOwner    = owner ? owner : g_mainHwnd;
    ofn.lpstrFilter  = L"PNG Files\0*.png\0All Files\0*.*\0";
    ofn.lpstrFile    = szFile;
    ofn.nMaxFile     = MAX_PATH;
    ofn.Flags        = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    ofn.lpstrDefExt  = L"png";
    ofn.lpstrTitle   = L"Nscry \u2014 Save Screenshot";

    if (!::GetSaveFileNameW(&ofn))
        return false;   // User cancelled

    // Save using GDI+
    CLSID clsid;
    if (GetPngEncoderClsid(&clsid) < 0) {
        ::MessageBoxW(nullptr, L"PNG encoder not found.", L"Nscry", MB_ICONERROR);
        return false;
    }

    Gdiplus::Bitmap bmp(hbmp, nullptr);
    Gdiplus::Status st = bmp.Save(szFile, &clsid);
    if (st != Gdiplus::Ok) {
        ::MessageBoxW(nullptr, L"Failed to save PNG file.", L"Nscry", MB_ICONERROR);
        return false;
    }
    return true;
}
