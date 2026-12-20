#pragma once
#include "sdk/nskry_ocr_layout.h"
#include "nskry_ui_preferences.h"

#include "core/plugin_actions.h"
#include "core/plugin_registry.h"
#include "sdk/nskry_plugin.h"
#include "sdk/nskry_capture.h"
#include "sdk/nskry_commands.h"
#include "sdk/nskry_actions.h"
#include "sdk/nskry_text_translation.h"
#include "sdk/nskry_image_recognition.h"
#include <memory>
#include <functional>
#include <atomic>
#include <string>
#include <unordered_map>

namespace nskry {

struct PluginEntry {
    HMODULE hModule = nullptr;
    bool needsHostD3D = true;
    std::wstring id;
    decltype(&nskry_plugin_execute) fnExecute = nullptr;
    decltype(&nskry_plugin_shutdown) fnShutdown = nullptr;
    NskryConfigureInputV1 fnConfigureInput = nullptr;
    NskryConfigureInputV2 fnConfigureInputV2 = nullptr;
    NskryCommandHandlerV1 fnCommand = nullptr;
    NskryExecuteCaptureActionV1 fnCaptureAction = nullptr;
    NskryShowSettingsV1 fnShowSettings = nullptr;
    NskryTranslateTextV1 fnTranslateText = nullptr;
    NskryRecognizeImageV1 fnRecognizeImage = nullptr;
    struct InputReport {
        enum class Status {
            NotLoaded,
            Unconfirmed,
            Applied,
            Failed,
            Unsupported
        };
        std::wstring pluginId, message;
        Status status = Status::Unconfirmed;
    } inputReport;
};

/// Runtime-only plugin service. Installation metadata and enablement belong to
/// PluginRegistry; package/update lifecycle belongs to separate services.
class PluginManager {
  public:
    static PluginManager &Instance();

    void Initialize(PluginRegistry &registry, const NskryHostContext &hostContext);
    void Shutdown();
    // Host UI thread only. Prepare borrowed graphics before init/execute,
    // never during metadata discovery. Not a plugin SDK extension.
    void SetGraphicsProvider(std::function<void(NskryHostContext &)> provider) {
        m_graphicsProvider = std::move(provider);
    }

    void SetUiPreferencesProvider(NskryUiPreferencesV1 (*provider)()) { m_uiPreferencesProvider = provider; }

    bool EnsureLoaded(const std::wstring &pluginId);
    bool Unload(const std::wstring &pluginId);
    bool ExecutePlugin(const std::wstring &pluginId, const NskryHostContext &hostContext,
                       const std::wstring &actionId = {});
    // Does not load idle plugins. Cleanup commands remain usable after disable.
    bool ExecuteCommand(const std::wstring& pluginId, const std::wstring& localId, std::wstring& error);
    bool ShowPluginSettings(const std::wstring &pluginId, HWND owner);
    bool HasTextTranslation() const; // Metadata discovery only, UI thread.
    int32_t TranslateText(const NskryTextTranslationV1 *, NskryTranslationResultV1 *);
    int32_t AcquireOcr(const wchar_t *preferredId, NskryOcrLeaseV1 *lease);
    bool HasImageRecognition(const wchar_t* providerId) const;
    int32_t BeginImageRecognition(const wchar_t*, HBITMAP, uint64_t*);
    int32_t PollImageRecognition(uint64_t, NskryImageTextV1*);
    void CancelImageRecognition(uint64_t);
    void ReleaseImageRecognition(uint64_t);
    void SetCaptureService(const NskryCaptureServiceV1& service) { m_captureService = service; }
    void SetCaptureServiceV2(const NskryCaptureServiceV2& service) { m_captureServiceV2 = service; }
    bool IsLoaded(const std::wstring &pluginId) const;
    std::vector<PluginToolbarAction> GetEnabledToolbarActions(LANGID language = 0) const;
    bool IsCaptureActionAvailable(const std::wstring &pluginId, const std::wstring &actionId) const;
    bool PreviewImage(const std::wstring &pluginId, const NskryHostContext &context);
    bool PreviewSelection(const std::wstring &pluginId, const NskryHostContext &context);
    std::vector<PluginImageAction> GetEnabledImageActions() const;
    std::vector<ShortcutDefinition> GetShortcutDefinitions() const;
    void SetShortcutProvider(std::function<std::wstring(const ShortcutDefinition &)> provider) {
        m_shortcutProvider = std::move(provider);
    }
    // Failed IDs are reported to the user; configuration cannot force a native DLL to comply.
    std::vector<PluginEntry::InputReport> RefreshInputConfiguration();
    PluginEntry::InputReport GetInputReport(const std::wstring &id) const;

  private:
    PluginManager() = default;
    ~PluginManager() {
        Shutdown();
    }

    void NotifyUiPreferences(HMODULE module) const;
    bool Preview(const std::wstring &pluginId, NskryHostContext context, const char *exportName);
    bool LoadPlugin(const PluginRecord &record);
    PluginEntry::InputReport ConfigureInput(PluginEntry &entry, const PluginRecord &record);

    PluginRegistry *m_registry = nullptr;
    NskryHostContext m_hostContext{};
    NskryCaptureServiceV1 m_captureService{};
    NskryCaptureServiceV2 m_captureServiceV2{};
    std::unordered_map<std::wstring, PluginEntry> m_plugins;
    bool m_initialized = false;
    std::atomic<DWORD> m_uiThread{0};
    bool m_textDispatching = false;
    struct ImageJob;
    std::shared_ptr<ImageJob> m_imageJob;
    uint64_t m_imageTicket = 0;
    std::wstring m_imageProvider;
    std::function<std::wstring(const ShortcutDefinition &)> m_shortcutProvider;
    std::function<void(NskryHostContext &)> m_graphicsProvider;
    NskryUiPreferencesV1 (*m_uiPreferencesProvider)() = nullptr;
};

} // namespace nskry
