#include "core/hotkey_manager.h"
#include "core/input_settings.h"
#include "core/settings_service.h"
#include "core/settings_client.h"
#include "core/settings_companion.h"
#include "core/settings_endpoint.h"
#include "core/settings_style_fields.h"
#include "core/json.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <windows.h>
#include <psapi.h>
namespace {
bool Check(bool value, const char *name) {
    if (!value)
        std::cerr << name << '\n';
    return value;
}

int RunSettingsChild(const std::wstring& pipe) {
    using namespace nskry;
    using json::Value;
    SettingsClient client;
    if (!client.Connect(pipe)) return 1;
    const auto settings = client.Call(L"GetSettings");
    std::wstring revision;
    const auto* snapshot = settings.Find(L"result");
    if (!snapshot || !snapshot->GetString(L"revision", revision)) return 2;
    const auto rejection = client.Call(L"ApplySettings", Value(Value::Object{
        {L"revision", Value(revision)}, {L"shortcuts", Value(Value::Object{
            {L"core.monitor", Value(std::wstring(L"Ctrl+C"))}})}}));
    std::wstring code;
    const auto* error = rejection.Find(L"error");
    if (!error || !error->GetString(L"code", code) || code != L"applyFailed") return 3;
    const auto plugins = client.Call(L"ListInstalledPlugins");
    if (!plugins.Find(L"result") || !plugins.Find(L"result")->IsArray()) return 4;
    if (!client.Call(L"Ready").Find(L"result")) return 5;
    if (!client.Call(L"BeginHotkeyCapture").Find(L"result")) return 6;
    // Do not send EndHotkeyCapture. Core must restore the lease on disconnect.
    ExitProcess(17);
}

int MeasureCompanion(std::wstring_view application, unsigned count, bool interactive = false, unsigned settleMs = 0) {
    using namespace nskry;
    constexpr UINT RequestMessage = WM_APP + 11, ClosedMessage = WM_APP + 12;
    const HWND owner = CreateWindowExW(0, L"STATIC", L"Settings benchmark", 0, 0, 0, 0, 0,
                                       HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!owner) return 1;
    struct Owner { HWND window; ~Owner() { DestroyWindow(window); } } ownerLifetime{owner};
    auto& hotkeys = HotkeyManager::Instance();
    auto& settings = SettingsManager::Instance();
    if (interactive) {
        if (!settings.Load()) return 1;
        hotkeys.Initialize(owner);
    }
    SettingsService service(settings, hotkeys, CoreShortcuts, [](bool) { return false; }, {});
    SettingsEndpoint endpoint(service, CoreShortcuts, [] { return json::Value(json::Value::Array{}); }, [](bool) {});
    SettingsCompanion companion(owner, RequestMessage, ClosedMessage);
    const auto duration = [](auto start) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    const auto memory = [](HANDLE process) {
        PROCESS_MEMORY_COUNTERS_EX2 data{};
        data.cb = sizeof(data);
        ::K32GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&data), sizeof(data));
        return data;
    };

    if (!interactive)
        std::cout << "sample,ready_ms,close_ms,child_commit,child_private_ws,core_before_commit,core_open_commit,core_after_commit,exit_code\n";
    for (unsigned sample = 1; sample <= count; ++sample) {
        const auto before = memory(GetCurrentProcess());
        const auto started = std::chrono::steady_clock::now();
        if (!companion.Open(application)) return 2;
        HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE,
                                     FALSE, companion.ChildProcessId());
        if (!process) return 3;
        struct Handle { HANDLE value; ~Handle() { CloseHandle(value); } } processLifetime{process};
        PROCESS_MEMORY_COUNTERS_EX2 child{}, coreOpen{};
        auto closing = started;
        double readiness{};
        bool ready = false, closed = false;
        while (!closed && duration(started) < (interactive ? 180000 : 10000)) {
            MSG message{};
            if (!PeekMessageW(&message, owner, RequestMessage, ClosedMessage, PM_REMOVE)) {
                if (settleMs && ready && !interactive && closing == started && duration(started) >= readiness + settleMs) {
                    child = memory(process);
                    coreOpen = memory(GetCurrentProcess());
                    closing = std::chrono::steady_clock::now();
                    if (!companion.RequestClose()) return 4;
                }
                Sleep(1);
                continue;
            }
            if (message.message == RequestMessage) {
                if (const auto request = companion.TakeRequest()) {
                    companion.Reply(endpoint.Dispatch(*request));
                    if (request->method == L"Ready") {
                        readiness = duration(started);
                        ready = true;
                        child = memory(process);
                        coreOpen = memory(GetCurrentProcess());
                        if (interactive) {
                            std::cout << "Preview ready. Close its window to finish.\n" << std::flush;
                            continue;
                        }
                        if (settleMs) continue;
                        // Let the UI thread handle its Ready reply and initial layout.
                        Sleep(100);
                        closing = std::chrono::steady_clock::now();
                        if (!companion.RequestClose()) return 4;
                    }
                }
            } else {
                const auto closeTime = duration(closing);
                endpoint.Disconnect();
                const bool fallback = companion.HandleClosed();
                DWORD exitCode{};
                if (!GetExitCodeProcess(process, &exitCode) || !ready || fallback || exitCode != 0 || !child.PrivateUsage) {
                    std::cerr << "Settings preview failed (exit code 0x" << std::hex << exitCode << ").\n";
                    return 5;
                }
                if (interactive) {
                    hotkeys.Shutdown();
                    return 0;
                }
                const auto after = memory(GetCurrentProcess());
                std::cout << sample << ',' << readiness << ',' << closeTime << ',' << child.PrivateUsage << ','
                          << child.PrivateWorkingSetSize << ',' << before.PrivateUsage << ',' << coreOpen.PrivateUsage
                          << ',' << after.PrivateUsage << ',' << exitCode << '\n';
                closed = true;
            }
        }
        if (!closed) return 6;
    }
    return 0;
}

bool VerifyProcessIsolation(nskry::SettingsService& service) {
    using namespace nskry;
    constexpr UINT RequestMessage = WM_APP + 11, ClosedMessage = WM_APP + 12;
    const HWND owner = CreateWindowExW(0, L"STATIC", L"Settings pipe test", 0, 0, 0, 0, 0,
                                       HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!owner) return false;
    struct Owner { HWND window; ~Owner() { DestroyWindow(window); } } ownerLifetime{owner};
    SettingsCompanion companion(owner, RequestMessage, ClosedMessage);
    std::vector<bool> recording;
    SettingsEndpoint endpoint(service, CoreShortcuts, [] { return json::Value(json::Value::Array{}); },
                               [&](bool active) { recording.push_back(active); });
    std::wstring name(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
    if (!length || length == name.size()) return false;
    name.resize(length);
    const auto old = service.Snapshot();
    for (int iteration = 1; iteration <= 2; ++iteration) {
        if (!Check(companion.Open(name) && companion.Open(name), "launch and coalesce Settings child")) return false;
        bool closed = false;
        const auto deadline = GetTickCount64() + 7000;
        while (!closed && GetTickCount64() < deadline) {
            MSG message{};
            if (!PeekMessageW(&message, owner, RequestMessage, ClosedMessage, PM_REMOVE)) {
                Sleep(1);
                continue;
            }
            if (message.message == RequestMessage) {
                if (const auto request = companion.TakeRequest()) companion.Reply(endpoint.Dispatch(*request));
            } else {
                endpoint.Disconnect();
                if (!Check(!companion.HandleClosed(), "child handshake completed before disconnect")) return false;
                closed = true;
            }
        }
        if (!Check(closed && recording.size() == static_cast<size_t>(iteration * 2) &&
                   recording[recording.size() - 2] && !recording.back(), "Core drops the hotkey recording lease after child loss"))
            return false;
    }
    return Check(service.Snapshot().revision == old.revision, "invalid IPC edit does not alter persisted settings");
}

bool VerifyPreviewSettings(nskry::SettingsService& service) {
    using namespace nskry;
    using json::Value;
    using namespace settings_wire::style_fields;
    std::optional<std::wstring> pluginSelection;
    SettingsEndpoint endpoint(service, CoreShortcuts, [] { return Value(Value::Array{}); }, [](bool) {},
        [&](std::wstring id) { pluginSelection = std::move(id); });
    const auto request = [&](const wchar_t* method, Value::Object fields = {}) {
        return endpoint.Dispatch({1, method, Value(std::move(fields))});
    };
    const auto original = service.Snapshot();
    const auto revision = std::to_wstring(original.revision);
    const auto rejected = [&](Value::Object fields) {
        fields.emplace(L"revision", Value(revision));
        const auto response = request(L"ApplySettings", std::move(fields));
        std::wstring code;
        const auto* error = response.Find(L"error");
        return error && error->GetString(L"code", code) && code == L"invalidSettings" &&
            service.Snapshot().settings == original.settings;
    };
    bool ok = Check(rejected({{L"visuals", Value(Value::Object{{L"shadowOpacity", Value(51.0)}})}}),
                    "IPC rejects invalid effect ranges without committing");
    ok &= Check(rejected({{L"interaction", Value(Value::Object{{L"cursorStyle2", Value(1.5)}})}}) &&
                rejected({{L"interaction", Value(Value::Object{{L"unrecognizedField", Value(true)}})}}),
                "IPC rejects fractional values and unknown interaction fields");
    auto visuals = original.settings.visuals;
    visuals.shadowEnabled = true;
    visuals.shadowOpacity = 37;
    visuals.cornerMode = CornerMode::Percent;
    visuals.cornersEnabled = true;
    visuals.cornerPercent = 10;
    auto interaction = original.settings.interaction;
    interaction.defaultShape = DefaultShape::Ellipse;
    interaction.cutColor = RGB(20, 30, 40);
    interaction.cursors[2] = {CursorStyle::Custom, L"D:/Example cursor.ani"};
    const auto applied = request(L"ApplySettings", {{L"revision", Value(revision)}, {L"visuals", Encode(visuals)},
        {L"interaction", Encode(interaction)}, {L"showStartupHint", Value(false)},
        {L"language", Value(std::wstring(L"zh-CN"))}});
    ok &= Check(applied.Find(L"result") && service.Snapshot().settings.visuals == visuals &&
                service.Snapshot().settings.interaction == interaction && !service.Snapshot().settings.showStartupHint,
                "apply multiple preview pages in a single transaction");
    auto& store = SettingsManager::Instance();
    json::Value persisted;
    ok &= Check(json::ParseUtf8File(store.SettingsPath(), persisted) && persisted.Find(L"extension"),
                "new preview settings preserve existing extension fields");
    ok &= Check(store.Load() && store.GetUserSettings().visuals == visuals &&
                store.GetUserSettings().interaction == interaction && !store.GetUserSettings().showStartupHint,
                "styles persist in the existing on-disk format");
    const auto settings = request(L"GetSettings");
    const auto* snapshot = settings.Find(L"result");
    ok &= Check(snapshot && snapshot->Find(L"visuals") && *snapshot->Find(L"visuals") == Encode(visuals) &&
                       snapshot->Find(L"interaction") && *snapshot->Find(L"interaction") == Encode(interaction),
                "preview snapshots round-trip window and input styles");
    const auto conflict = request(L"ApplySettings", {{L"revision", Value(std::to_wstring(service.Snapshot().revision))},
        {L"shortcuts", Value(Value::Object{{L"core.editor.pan_y", Value(std::wstring(L"Wheel"))}})}});
    std::wstring message;
    const auto* conflictError = conflict.Find(L"error");
    ok &= Check(conflictError && conflictError->GetString(L"message", message) &&
                message.find(ShortcutLabelZh(L"core.editor.pan_y")) != std::wstring::npos,
                "shortcut conflicts use the active settings language");
    const auto hotkeys = request(L"GetHotkeys");
    const auto* rows = hotkeys.Find(L"result")->Find(L"rows")->AsArray();
    std::wstring label;
    unsigned kind{};
    ok &= Check(rows && !rows->empty() && rows->front().GetString(L"labelZh", label) && !label.empty() &&
        rows->front().GetUnsigned(L"kind", kind) && kind == unsigned(input::Kind::Global), "preview receives hotkey kinds and labels");
    request(L"BeginHotkeyCapture");
    ok &= Check(request(L"OpenPluginManager", {{L"pluginId", Value(std::wstring(L"nskry-scroll"))}}).Find(L"error") &&
                !pluginSelection, "plugin handoff waits for recording to finish");
    request(L"EndHotkeyCapture");
    ok &= Check(request(L"OpenPluginManager").Find(L"error") && !pluginSelection &&
                request(L"OpenPluginManager", {{L"pluginId", Value(std::wstring(L"nskry-scroll"))}}).Find(L"result") &&
                pluginSelection == L"nskry-scroll", "only a valid plugin handoff reaches Core");
    std::wstring error;
    const auto current = service.Snapshot();
    return Check(service.Apply(original.settings, error, current.revision), "restore test settings") && ok;
}

bool VerifySettingsFileContention(nskry::SettingsService& service, const std::filesystem::path& file) {
    using namespace nskry;
    const auto original = service.Snapshot();
    auto draft = original.settings;
    draft.shortcuts[L"core.undo"] = L"Ctrl+Shift+Z";
    const auto temporary = file.wstring() + L".tmp-" + std::to_wstring(GetCurrentProcessId());
    const auto openBlockingReader = [&] {
        return CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    };
    HANDLE reader = openBlockingReader();
    if (!Check(reader != INVALID_HANDLE_VALUE, "open settings reader without delete sharing")) return false;

    std::wstring error;
    bool ok;
    {
        std::jthread release([&] {
            const ULONGLONG deadline = GetTickCount64() + 1000;
            while (GetFileAttributesW(temporary.c_str()) == INVALID_FILE_ATTRIBUTES && GetTickCount64() < deadline)
                Sleep(1);
            Sleep(50);
            CloseHandle(reader);
        });
        ok = Check(service.Apply(draft, error, original.revision) && error.empty(),
                   "Apply retries the atomic replace after a blocking reader releases the file");
    }
    json::Value saved;
    std::wstring persistedUndo;
    ok &= Check(json::ParseUtf8File(file.wstring(), saved) && saved.Find(L"extension") &&
                saved.Find(L"hotkeys") && saved.Find(L"hotkeys")->GetString(L"core.undo", persistedUndo) &&
                persistedUndo == L"Ctrl+Shift+Z", "retry persists the new shortcut and preserves extension fields");

    reader = openBlockingReader();
    if (!Check(reader != INVALID_HANDLE_VALUE, "hold settings file across the entire retry budget")) return false;
    const auto applied = service.Snapshot();
    ok &= Check(!service.Apply(original.settings, error, applied.revision) &&
                error.find(L"Unable to replace the settings file (Win32 error ") != std::wstring::npos &&
                service.Snapshot().settings == applied.settings && service.Snapshot().revision == applied.revision,
                "a persistent lock reports the failing step and rolls back settings and revision");
    CloseHandle(reader);
    json::Value unchanged;
    ok &= Check(json::ParseUtf8File(file.wstring(), unchanged) && unchanged == saved &&
                !std::filesystem::exists(temporary), "the failed save preserves the previous file and removes the temporary file");
    ok &= Check(service.Apply(original.settings, error, applied.revision),
                "Apply succeeds again once the persistent lock is released");
    return ok;
}

bool VerifySettingsService(nskry::HotkeyManager& hotkeys) {
    using namespace nskry;
    const auto folder = std::filesystem::absolute(
        std::filesystem::path(L"settings-service-" + std::to_wstring(GetCurrentProcessId()) +
                              L"-" + std::to_wstring(GetTickCount64())));
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code ignored; std::filesystem::remove_all(path, ignored); }
    } cleanup{folder};

    const auto config = folder / L"Nskry" / L"config";
    std::filesystem::create_directories(config);
    SetEnvironmentVariableW(L"LOCALAPPDATA", folder.c_str());
    const auto file = config / L"settings.json";
    std::ofstream(file) << R"({"hotkeys":{"core.capture":"","core.exit":""},"extension":{"marker":true}})";
    auto& settings = SettingsManager::Instance();
    if (!Check(settings.Load(), "load isolated settings fixture")) return false;
    std::vector<bool> startupCalls;
    int commits = 0;
    SettingsService service(settings, hotkeys, CoreShortcuts, [&](bool state) {
        startupCalls.push_back(state);
        return true;
    }, [&](const auto&, const auto&, std::wstring&) { ++commits; });

    const auto baseline = service.Snapshot();
    auto draft = baseline.settings;
    draft.notifications = !draft.notifications;
    draft.shortcuts[ShapeConstraintId] = L"Alt";
    std::wstring error;
    bool ok = Check(service.Apply(draft, error, baseline.revision) && commits == 1, "apply through shared configuration service");
    const auto applied = service.Snapshot();
    ok &= Check(applied.revision > baseline.revision && applied.settings == draft, "report committed revision");
    ok &= Check(!service.Apply(baseline.settings, error, baseline.revision) && commits == 1, "stale revision rejected");
    json::Value persisted;
    ok &= Check(json::ParseUtf8File(file.wstring(), persisted) && persisted.Find(L"extension"),
                "existing extension fields survive settings commits");
    std::wstring shapeConstraint;
    const auto* bindings = persisted.Find(L"hotkeys");
    ok &= Check(baseline.settings.shortcuts.at(ShapeConstraintId) == L"Shift" && bindings &&
                bindings->GetString(ShapeConstraintId, shapeConstraint) && shapeConstraint == L"Alt",
                "old profiles receive Shift and a custom shape modifier is persisted");
    draft.shortcuts[L"core.monitor"] = L"Ctrl+C";
    ok &= Check(!service.Apply(draft, error, applied.revision) && commits == 1, "shortcut conflict rejected by Core");
    ok &= VerifyPreviewSettings(service);
    ok &= VerifySettingsFileContention(service, file);
    const auto restored = service.Snapshot();
    const int commitsBeforeFailure = commits;
    draft = applied.settings;
    draft.runAtStartup = true;
    std::ofstream(file) << "unreadable settings";
    ok &= Check(!service.Apply(draft, error, restored.revision) && service.Snapshot().settings == restored.settings &&
                   service.Snapshot().revision == restored.revision && commits == commitsBeforeFailure &&
                   startupCalls == std::vector<bool>{true, false}, "save failure rolls back Core state and startup registration");
    ok &= VerifyProcessIsolation(service);
    return ok;
}
} // namespace
int wmain(int argc, wchar_t** argv) {
    if (argc == 3 && std::wstring_view(argv[1]) == L"--pipe") return RunSettingsChild(argv[2]);
    if (argc == 4 && std::wstring_view(argv[1]) == L"--preview-companion") {
        if (!SetEnvironmentVariableW(L"LOCALAPPDATA", argv[3])) return 1;
        return MeasureCompanion(std::filesystem::absolute(argv[2]).wstring(), 1, true);
    }
    if (argc == 5 && (std::wstring_view(argv[1]) == L"--measure-companion" ||
                      std::wstring_view(argv[1]) == L"--measure-companion-stable")) {
        const auto count = std::wcstoul(argv[4], nullptr, 10);
        if (!count || count > 100 || !SetEnvironmentVariableW(L"LOCALAPPDATA", argv[3])) return 1;
        return MeasureCompanion(std::filesystem::absolute(argv[2]).wstring(), count, false,
                                std::wstring_view(argv[1]) == L"--measure-companion-stable" ? 2000u : 0u);
    }
    using namespace nskry;
    using namespace input;
    bool ok = true;
    wchar_t errorText[16]{};NskryInputResultV2 ack{sizeof(ack),2,errorText,16};
    NskryInputBindingV1 local[]{ {L"copy",L"Ctrl+C"} };
    NskryInputConfigV1 config{sizeof(config),1,1,local};
    ok &= Check(ConfigureConfirmed(&config,&ack,{{L"copy",Kind::Key}})==NSKRY_INPUT_APPLIED,"v2 accepts supported local configuration");
    local[0].shortcut=L"A+B";
    ok &= Check(ConfigureConfirmed(&config,&ack,{{L"copy",Kind::Key}})==NSKRY_INPUT_FAILED && pluginBindings[L"copy"]==L"Ctrl+C" && errorText[15]==0,
        "v2 rejects invalid syntax without replacing prior configuration, bounded error");
    local[0].id=L"unknown";
    ok &= Check(ConfigureConfirmed(&config,&ack,{{L"copy",Kind::Key}})==NSKRY_INPUT_UNSUPPORTED,"v2 distinguishes unsupported command");
    ack.version=99;
    ok &= Check(ConfigureConfirmed(&config,&ack,{{L"copy",Kind::Key}})==NSKRY_INPUT_UNSUPPORTED,"v2 descriptor version negotiation");
    std::vector<ShortcutDefinition> installed{
        {L"plugin.nskry-ocr.launch", L"Imported OCR", L"", L"nskry-ocr", L"Imported OCR", Kind::Global, false, true}};
    AddBuiltinCapturePlaceholders(installed);
    ok &= Check(installed.size() == 2 && !installed[0].official && installed[1].official,
                "installed source is never promoted by a product ID");
    nskry::input::Chord c;
    ok &= Check(Parse(L"Ctrl+Alt+A", Kind::Global, c) && c.modifiers == (MOD_CONTROL | MOD_ALT) && c.key == 'A',
                "global parse");
    ok &= Check(Parse(L"Control+Windows+F24", Kind::Global, c) && c.key == VK_F24, "aliases and F24");
    for (auto bad : {L"Ctrl+", L"Ctrl++A", L"A+B", L"Ctrl+Ctrl+A", L"F1junk", L"Alt", L"Wheel"})
        ok &= Check(!Parse(bad, Kind::Global, c), "invalid global rejected");
    ok &= Check(Parse(L"Alt", Kind::Hold, c) && !c.key, "modifier hold");
    ok &= Check(Parse(L"Shift+Wheel", Kind::Wheel, c) && c.wheel && c.modifiers == MOD_SHIFT, "wheel parse");
    Recorder recorder;
    recorder.Down(VK_LCONTROL);
    recorder.Down('A');
    recorder.Down('A');
    recorder.Down(VK_RCONTROL);
    ok &= Check(recorder.Text() == L"Ctrl+A" && !recorder.Up('A') && !recorder.Up(VK_LCONTROL) &&
                    recorder.Up(VK_RCONTROL),
                "union recording, repeats and independent modifier release");
    recorder.Reset();
    recorder.Down(VK_SHIFT);
    recorder.Down(VK_MENU);
    ok &= Check(recorder.Text(true) == L"Alt+Shift+Wheel", "stable live formatting");
    auto style = NormalizeInteractionStyle(InteractionStyle{});
    style.borderWidth = 100;
    style.cutOpacity = -9;
    style = NormalizeInteractionStyle(style);
    ok &= Check(style.borderWidth == 6 && style.cutOpacity == 0, "visual limits");
    std::wstring validation;
    ok &= Check(ValidateShortcuts(CoreShortcuts(), {}, validation),
                "defaults permit same cancel key across distinct contexts");
    for (const auto* binding : {L"Ctrl", L"Shift", L"Alt", L""})
        ok &= Check(ValidateShortcuts(CoreShortcuts(), {{ShapeConstraintId, binding}}, validation),
                    "shape constraint supports a single Ctrl, Shift or Alt, or disabled");
    for (const auto* binding : {L"Ctrl+Shift", L"Ctrl+A", L"Win"})
        ok &= Check(!ValidateShortcuts(CoreShortcuts(), {{ShapeConstraintId, binding}}, validation),
                    "shape constraint rejects other bindings");
    ok &= Check(!ValidateShortcuts(CoreShortcuts(), {{L"core.redo", L"Ctrl+Z"}}, validation),
                "ambiguous local key rejected");
    ok &= Check(!ValidateShortcuts(CoreShortcuts(), {{L"core.monitor", L"Ctrl+C"}}, validation),
                "global cannot shadow a local key");
    HWND owner =
        CreateWindowExW(0, L"STATIC", L"input test", WS_POPUP, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    HWND blocker =
        CreateWindowExW(0, L"STATIC", L"input blocker", WS_POPUP, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (!owner || !blocker) {
        std::cerr << "Test windows failed: " << GetLastError() << '\n';
        return 1;
    }
    auto &manager = HotkeyManager::Instance();
    manager.Initialize(owner);
    std::wstring error;
    ok &= Check(!manager.ApplyBindings({{L"a", L"Ctrl+F24"}, {L"b", L"Control+F24"}}, error),
                "duplicate global validation");
    ok &= Check(!manager.ApplyBindings({{L"a", L"Ctrl+F24"}, {L"a", L""}}, error),
                "duplicate command ID rejected before mutation");
    // Reserve only test-owned rare chords; never send synthetic input to the desktop.
    std::vector<std::wstring> available;
    for (UINT key = VK_F24; key >= VK_F1 && available.size() < 3; --key) {
        if (RegisterHotKey(blocker, 100 + int(available.size()), MOD_CONTROL | MOD_ALT | MOD_SHIFT, key))
            available.push_back(L"Ctrl+Alt+Shift+" + KeyName(key));
    }
    if (available.size() == 3) {
        UnregisterHotKey(blocker, 100);
        UnregisterHotKey(blocker, 101);
        ok &= Check(manager.ApplyBindings({{L"a", available[0]}, {L"b", available[1]}}, error), "register test keys");
        ok &= Check(manager.Rebind(L"a", available[0]), "rebind to the same chord remains usable");
        ok &= Check(manager.ApplyBindings({{L"a", available[1]}, {L"b", available[0]}}, error), "swap transaction");
        ok &= Check(!manager.ApplyBindings({{L"a", available[2]}}, error), "external collision rolls back");
        ok &= Check(manager.Suspend(true) && manager.Suspend(false), "record suspension and restoration");
        ok &= Check(manager.ApplyBindings({}, error), "all bindings can be deleted");
    } else {
        std::cerr << "Could not reserve test chords: " << GetLastError() << '\n';
        ok = false;
    }
    ok &= VerifySettingsService(manager);
    manager.Shutdown();
    for (int i = 0; i < 3; ++i)
        UnregisterHotKey(blocker, 100 + i);
    DestroyWindow(owner);
    DestroyWindow(blocker);
    return ok ? 0 : 1;
}
