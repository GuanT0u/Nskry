#include "core/plugin_update_manager.h"
#include "update/package_verifier.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>
#include "test_artifacts.h"
using namespace nskry;
bool Check(bool ok, const char *message) {
    if (!ok)
        std::cerr << message << '\n';
    return ok;
}
int CheckOcrPackageLifecycle(const wchar_t *feature, const wchar_t *build, const wchar_t *provider, const wchar_t *translation) {
    nskry::test::Artifacts profile(build, L"ocr-package");
    SetEnvironmentVariableW(L"LOCALAPPDATA", profile.Path().c_str());
    PluginRegistry registry;
    PluginPackageManager packages(registry);
    constexpr wchar_t providerId[] = L"nskry-ocr-provider", featureId[] = L"nskry-ocr";
    bool ok = Check(registry.Initialize() && packages.Initialize() && registry.Load() &&
                    registry.GetAll().empty(), "Core-only profile starts with zero plugins");
    ok &= Check(packages.InstallPackage(feature, PluginSource::Official).needsOcrProvider &&
                registry.GetAll().empty(), "missing dependency is reported before install");
    ok &= Check(packages.InstallWithOcrProvider(feature, PluginSource::Official).success &&
                registry.Find(featureId) && registry.ResolveOcr() && registry.GetAll().size() == 2,
                "feature and its companion install together");
    ok &= Check(!GetModuleHandleW(L"nskry-ocr-provider.dll") &&
                !packages.Uninstall(providerId).success && !registry.SetEnabled(providerId, false),
                "installed provider remains unloaded and cannot be removed while required");
    const auto *before = registry.ResolveOcr();
    ok &= Check(packages.InstallPackage(translation, PluginSource::ThirdParty).success &&
                registry.ResolveOcr() == before && registry.GetAll().size() == 3,
                "both features share one installed provider");
    ok &= Check(packages.Uninstall(L"nskry-translate").success && packages.ApplyPendingOperations() &&
                registry.Load() && registry.Find(featureId) && registry.ResolveOcr(),
                "removing translation keeps extraction and the provider");
    before = registry.ResolveOcr();
    const auto package = packages.InstallWithOcrProvider(feature, PluginSource::Official);
    ok &= Check(package.success && package.restartRequired && registry.ResolveOcr() == before &&
                registry.GetAll().size() == 2, "reinstall reuses the existing provider");
    ok &= Check(registry.SetEnabled(featureId, false) && packages.ApplyPendingOperations() &&
                registry.Load() && registry.Find(featureId) && !registry.Find(featureId)->enabled,
                "restart applies update and preserves disabled preference");
    ok &= Check(!packages.Uninstall(providerId).success && packages.Uninstall(featureId).success &&
                packages.ApplyPendingOperations() && registry.Load() && !registry.Find(featureId) &&
                registry.Find(providerId), "uninstall feature keeps independent provider");
    ok &= Check(packages.Uninstall(providerId).success && packages.ApplyPendingOperations() &&
                registry.Load() && registry.GetAll().empty(), "explicit provider removal when unused");
    const auto companion = profile.Path() / L"nskry-ocr-provider.nskryplugin";
    const auto translationCopy = profile.Path() / L"translate.nskryplugin";
    std::filesystem::copy_file(translation, translationCopy);
    ok &= Check(!packages.InstallWithOcrProvider(translationCopy.wstring(), PluginSource::ThirdParty).success &&
                registry.GetAll().empty(), "missing companion leaves the profile unchanged");
    std::filesystem::copy_file(provider, companion);
    ok &= Check(packages.InstallWithOcrProvider(translationCopy.wstring(), PluginSource::ThirdParty).success &&
                !registry.Find(featureId) && registry.Find(L"nskry-translate") && registry.GetAll().size() == 2,
                "translation alone installs without extraction");
    const auto* installedTranslation = registry.Find(L"nskry-translate");
    if (!installedTranslation) {
        profile.Finish(false);
        return 1;
    }
    const auto &translationManifest = installedTranslation->manifest;
    ok &= Check(translationManifest.captureActions.size() == 1 &&
                !translationManifest.captureActions.front().showInToolbar &&
                translationManifest.shortcuts.size() == 2 &&
                translationManifest.shortcuts[0].captureAction.empty() &&
                translationManifest.shortcuts[1].captureAction == L"in-place" &&
                translationManifest.shortcuts[1].kind == input::Kind::Global,
                "translation exposes a dedicated capture shortcut without a duplicate toolbar button");
    const auto original = std::filesystem::path(installedTranslation->installPath);
    const auto alternate = original.parent_path() / L"Translation local";
    std::filesystem::rename(original, alternate);
    ok &= Check(registry.Load() && registry.Find(L"nskry-translate") &&
                registry.Find(L"nskry-translate")->installPath == alternate.wstring(),
                "discover translation in a nonstandard plugin directory");
    const auto engine = alternate / L"engine";
    const auto worker = engine / L"nskry-translate-worker.exe";
    const auto updates = profile.Path() / L"Nskry/staging/pending-updates";
    // Model an older host staging an incomplete offline upgrade.
    ok &= Check(packages.InstallPackage(translation, PluginSource::ThirdParty).restartRequired,
                "stage an older replacement");
    const auto pendingStage = std::filesystem::directory_iterator(updates);
    if (pendingStage == std::filesystem::directory_iterator{}) {
        profile.Finish(false);
        return 1;
    }
    const auto originalStage = pendingStage->path();
    const auto pendingFile = updates.parent_path() / L"pending-operations.json";
    const HANDLE pendingReader = CreateFileW(pendingFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                             OPEN_EXISTING, 0, nullptr);
    if (pendingReader != INVALID_HANDLE_VALUE) {
        const auto replacement = packages.InstallPackage(translation, PluginSource::ThirdParty);
        CloseHandle(pendingReader);
        ok &= Check(!replacement.success && replacement.message.find(L"record pending") != std::wstring::npos &&
                    std::filesystem::is_directory(originalStage) && packages.PendingRestartActions().size() == 1,
                    "a pending journal write failure preserves the previously staged update");
    } else {
        ok &= Check(false, "open the pending journal without delete sharing");
    }
    const auto stagedEngine = pendingStage->path() / L"engine";
    const auto internal = stagedEngine / L"_internal";
    std::filesystem::create_directories(internal / L"ctranslate2");
    std::ofstream(stagedEngine / worker.filename()) << "worker";
    std::ofstream(internal / L"python312.dll") << "Python";
    std::ofstream(internal / L"base_library.zip") << "stdlib";
    std::ofstream(internal / L"ctranslate2/ctranslate2.dll") << "CTranslate2";
    const auto inventory = stagedEngine / L"runtime-files.json";
    std::ofstream(inventory) << R"(["_internal/vendor.dll"])";
    const HANDLE locked = CreateFileW(inventory.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    std::wstring temporaryFailure;
    ok &= Check(locked != INVALID_HANDLE_VALUE && !packages.ApplyPendingOperations(&temporaryFailure) &&
                temporaryFailure.find(L"Unable to read") != std::wstring::npos &&
                packages.PendingRestartActions().size() == 1 && std::filesystem::exists(inventory),
                "an unreadable runtime inventory keeps the staged update for retry");
    if (locked != INVALID_HANDLE_VALUE)
        CloseHandle(locked);
    std::wstring incomplete;
    ok &= Check(!packages.ApplyPendingOperations(&incomplete) &&
                incomplete.find(L"vendor.dll") != std::wstring::npos &&
                packages.PendingRestartActions().empty() && !std::filesystem::exists(worker),
                "an inventory missing a required file rejects the update at restart");
    ok &= Check(packages.InstallPackage(translation, PluginSource::ThirdParty).restartRequired,
                "stage a package before corrupting its runtime inventory");
    const auto corruptStage = std::filesystem::directory_iterator(updates);
    if (corruptStage == std::filesystem::directory_iterator{}) {
        profile.Finish(false);
        return 1;
    }
    const auto corruptEngine = corruptStage->path() / L"engine";
    std::filesystem::create_directory(corruptEngine);
    std::ofstream(corruptEngine / worker.filename()) << "worker";
    std::ofstream(corruptEngine / L"runtime-files.json") << "[";
    std::wstring malformed;
    ok &= Check(!packages.ApplyPendingOperations(&malformed) &&
                malformed.find(L"inventory is invalid") != std::wstring::npos &&
                packages.PendingRestartActions().empty() && !std::filesystem::exists(worker),
                "malformed JSON rejects the update instead of retrying it at each startup");
    // Stage the online package first to simulate a replacement queued by an
    // older host. Historical offline installs were identified by this file.
    ok &= Check(packages.InstallPackage(translation, PluginSource::ThirdParty).restartRequired,
                "online-to-online replacement may be staged");
    std::filesystem::create_directory(engine);
    std::ofstream(worker) << "offline worker fixture";
    const auto refusal = packages.InstallPackage(translation, PluginSource::ThirdParty);
    ok &= Check(!refusal.success && refusal.message.find(L"remove offline translation") != std::wstring::npos,
                "offline-to-online replacement is refused before staging");
    std::wstring refusedAtRestart;
    ok &= Check(!packages.ApplyPendingOperations(&refusedAtRestart) &&
                refusedAtRestart.find(L"remove offline translation") != std::wstring::npos &&
                std::filesystem::is_regular_file(worker) && packages.PendingRestartActions().empty(),
                "restart discards an older queued online replacement and keeps the worker");
    ok &= Check(packages.Uninstall(L"nskry-translate").success && packages.ApplyPendingOperations() &&
                registry.Load() && !registry.Find(L"nskry-translate") &&
                packages.InstallPackage(translation, PluginSource::ThirdParty).success &&
                !std::filesystem::exists(worker),
                "explicit uninstall and restart permits installing online-only");
    ok &= Check(packages.InstallPackage(translation, PluginSource::ThirdParty).restartRequired,
                "stage a replacement with a new runtime layout");
    const auto newStage = std::filesystem::directory_iterator(updates);
    if (newStage == std::filesystem::directory_iterator{}) {
        profile.Finish(false);
        return 1;
    }
    const auto newEngine = newStage->path() / L"engine";
    std::filesystem::create_directories(newEngine / L"_internal/runtime");
    std::ofstream(newEngine / worker.filename()) << "worker";
    std::ofstream(newEngine / L"_internal/runtime/python313.dll") << "runtime";
    std::ofstream(newEngine / L"runtime-files.json") << R"(["_internal/runtime/python313.dll"])";
    ok &= Check(packages.ApplyPendingOperations() && registry.Load() &&
                std::filesystem::is_regular_file(original / L"engine/_internal/runtime/python313.dll"),
                "the declared runtime is accepted independently of the legacy runtime layout");
    ok &= Check(packages.Uninstall(L"nskry-translate").success && packages.ApplyPendingOperations() &&
                registry.Load() &&
                packages.Uninstall(providerId).success &&
                !packages.InstallPackage(feature, PluginSource::Official).success,
                "cannot install a feature against a provider pending removal");
    return profile.Finish(ok) && ok ? 0 : 1;
}
int wmain(int argc, wchar_t **argv) {
    if ((argc >= 6 && argc <= 8) && std::wstring_view(argv[1]) == L"--translation-variants") {
        nskry::test::Artifacts profile(argv[2], L"translation-variants");
        SetEnvironmentVariableW(L"LOCALAPPDATA", profile.Path().c_str());
        PluginRegistry registry;
        PluginPackageManager packages(registry);
        constexpr auto id = L"nskry-translate";
        const auto workerPresent = [&] {
            const auto* record = registry.Find(id);
            return record && std::filesystem::is_regular_file(std::filesystem::path(record->installPath) /
                                                              L"engine/nskry-translate-worker.exe");
        };
        bool ok = Check(registry.Initialize() && packages.Initialize() && registry.Load() &&
                        packages.InstallPackage(argv[5], PluginSource::Local).success,
                        "install variant fixture provider");
        const auto baseline = packages.InstallPackage(argv[3], PluginSource::Local);
        if (!baseline.success) std::wcerr << baseline.message << L'\n';
        ok &= Check(baseline.success && workerPresent(),
                    "install actual offline package");
        if (!workerPresent())
            return profile.Finish(false) ? 1 : 2;
        const auto original = std::filesystem::path(registry.Find(id)->installPath);
        const auto alternate = original.parent_path() / L"Translation local";
        std::filesystem::rename(original, alternate);
        const auto* offlineUpdate = argc >= 7 ? argv[6] : argv[3];
        if (argc == 8) {
            ok &= Check(registry.Load() && workerPresent(), "discover actual offline package in its alternate directory");
            const auto incomplete = packages.InstallPackage(argv[7], PluginSource::Local);
            ok &= Check(!incomplete.success && incomplete.message.find(L"incomplete") != std::wstring::npos &&
                        packages.PendingRestartActions().empty() && workerPresent(),
                        "reject an incomplete real archive before staging");
        }
        ok &= Check(registry.Load() && registry.SetEnabled(id, false) &&
                    packages.InstallPackage(offlineUpdate, PluginSource::Local).restartRequired &&
                    packages.ApplyPendingOperations() && registry.Load() && workerPresent() &&
                    registry.Find(id) && registry.Find(id)->installPath == alternate.wstring() &&
                    !registry.Find(id)->enabled && !std::filesystem::exists(original),
                    "offline replacement keeps the worker and disabled state");
        const auto refused = packages.InstallPackage(argv[4], PluginSource::Local);
        ok &= Check(!refused.success && refused.message.find(L"remove offline translation") != std::wstring::npos &&
                    packages.PendingRestartActions().empty() && workerPresent(),
                    "online replacement preserves the installed worker");
        ok &= Check(packages.Uninstall(id).success && packages.ApplyPendingOperations() && registry.Load() &&
                    !registry.Find(id) && registry.ResolveOcr() &&
                    packages.InstallPackage(argv[4], PluginSource::Local).success && registry.Find(id) && !workerPresent(),
                    "explicit removal and reinstall can switch to online-only");
        return profile.Finish(ok) && ok ? 0 : 1;
    }
    if (argc == 7 && std::wstring_view(argv[1]) == L"--ocr-upgrade") {
        nskry::test::Artifacts profile(argv[2], L"ocr-upgrade");
        SetEnvironmentVariableW(L"LOCALAPPDATA", profile.Path().c_str());
        PluginRegistry registry;
        PluginPackageManager packages(registry);
        const std::wstring id = argv[6];
        const bool extraction = id == L"nskry-ocr";
        const auto *oldVersion = extraction ? L"0.6.6" : L"0.3.4";
        const auto *newVersion = extraction ? L"0.7.0" : L"0.4.0";
        bool ok = Check(registry.Initialize() && packages.Initialize() && registry.Load(), "upgrade init");
        const auto baseline = packages.InstallPackage(argv[3], PluginSource::Local);
        if (!baseline.success) std::wcerr << baseline.message << L'\n';
        ok &= Check(baseline.success &&
                    registry.Find(id) && registry.Find(id)->manifest.version == oldVersion,
                    "install baseline feature package");
        ok &= Check(registry.SetEnabled(id, false) &&
                    packages.InstallPackage(argv[4], PluginSource::Local).needsOcrProvider &&
                    packages.PendingRestartActions().empty() &&
                    registry.Find(id)->manifest.version == oldVersion,
                    "dependency failure leaves old package in place");
        ok &= Check(packages.InstallPackage(argv[5], PluginSource::Local).success &&
                    packages.InstallPackage(argv[4], PluginSource::Local).restartRequired &&
                    packages.ApplyPendingOperations() && registry.Load() && registry.Find(id) &&
                    registry.Find(id)->manifest.version == newVersion && !registry.Find(id)->enabled &&
                    !registry.Find(extraction ? L"nskry-translate" : L"nskry-ocr") &&
                    !std::filesystem::exists(std::filesystem::path(registry.Find(id)->installPath) / (extraction ? L"engine" : L"ocr")),
                    "feature upgrade preserves disabled state and removes duplicate runtime");
        return profile.Finish(ok) && ok ? 0 : 1;
    }
    if (argc == 5) return CheckOcrPackageLifecycle(argv[1], argv[2], argv[3], argv[4]);
    if (argc != 3)
        return 2;
    const auto base = std::filesystem::absolute(argv[2]);
    const auto root =
        base / (L"update-backend-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    if (!std::filesystem::create_directory(root) || !SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str()))
        return 3;
    struct Cleanup {
        std::filesystem::path root, base;
        ~Cleanup() {
            if (root.parent_path() == base)
                std::filesystem::remove_all(root);
        }
    } cleanup{root, base};
    bool ok = true;
    PluginRegistry registry;
    ok &= Check(registry.Initialize(), "test registry init");
    PluginPackageManager packages(registry);
    ok &= Check(packages.Initialize(), "package init");
    PluginUpdateManager manager(registry, packages);
    std::wstring error;
    PluginManifest installed;
    installed.manifestVersion = 1;
    installed.id = L"org.test.update";
    installed.name = L"Update fixture";
    installed.version = L"1.0.0";
    installed.entry = L"fixture.dll";
    installed.architecture = L"x64";
    installed.apiVersion = 2;
    installed.toolbarAction = true;
    const auto installedDirectory = std::filesystem::path(registry.PluginRoot()) / installed.id;
    std::filesystem::create_directory(installedDirectory);
    std::ofstream(installedDirectory / L"manifest.json") << R"({
        "manifest_version": 1, "id": "org.test.update", "name": "Update fixture", "version": "1.0.0",
        "runtime": {"entry": "fixture.dll", "architecture": "x64", "api_version": 2, "load_policy": "on_demand"},
        "capabilities": ["toolbar_action"]
    })";
    std::ofstream(installedDirectory / L"fixture.dll") << "baseline fixture";
    ok &= Check(
        registry.UpsertInstalled(installed, registry.PluginRoot() + L"\\org.test.update", PluginSource::ThirdParty),
        "test install metadata");
    // Work captures values before mutation, with no URL/network necessary.
    auto check = manager.MakeCheckWork(L"");
    auto changed = installed;
    changed.name = L"Changed metadata";
    registry.UpsertInstalled(changed, registry.PluginRoot() + L"\\org.test.update", PluginSource::ThirdParty);
    const auto result = check({});
    ok &= Check(result.message.find(L"Update fixture") != std::wstring::npos &&
                    result.message.find(L"Changed metadata") == std::wstring::npos,
                "background check consumes immutable registry snapshot");
    registry.UpsertInstalled(installed, registry.PluginRoot() + L"\\org.test.update", PluginSource::ThirdParty);
    std::stop_source stop;
    stop.request_stop();
    VerifiedPackage verified;
    ok &= Check(!PackageVerifier::VerifyNskryPluginArchive(argv[1], verified, &error, stop.get_token()) &&
                    !PluginPackageManager::PreparePackage(argv[1], registry.AppRoot(), &error, stop.get_token()),
                "cancelled verification/preparation");
    DownloadedUpdate download;
    download.package = PluginPackageManager::PreparePackage(argv[1], registry.AppRoot(), &error);
    if (!download.package) {
        std::wcerr << error;
        return 4;
    }
    PluginUpdate update;
    update.pluginId = installed.id;
    update.currentVersion = L"1.0.0";
    update.version = L"1.1.0";
    update.source = PluginSource::ThirdParty;
    update.packageUrl = L"https://invalid.example/update.nskryplugin";
    changed = installed;
    changed.version = L"1.2.0";
    registry.UpsertInstalled(changed, registry.PluginRoot() + L"\\org.test.update", PluginSource::ThirdParty);
    ok &= Check(!manager.CommitDownload(update, download).success, "version revalidated at main-thread commit");
    registry.UpsertInstalled(installed, registry.PluginRoot() + L"\\org.test.update", PluginSource::Official);
    ok &= Check(!manager.CommitDownload(update, download).success, "source cannot change during download");
    registry.UpsertInstalled(installed, registry.PluginRoot() + L"\\org.test.update", PluginSource::ThirdParty);
    auto wrong = update;
    wrong.version = L"1.2.0";
    ok &= Check(!manager.CommitDownload(wrong, download).success, "prepared package identity matches selected update");
    auto committed = manager.CommitDownload(update, download);
    ok &= Check(committed.success && committed.restartRequired &&
                    registry.Find(installed.id)->manifest.version == L"1.0.0",
                "commit only stages; no live DLL update");
    const auto oldStage = download.package->path;
    download.package.reset();
    ok &= Check(!std::filesystem::exists(oldStage), "prepared directory moved without leaked inspection tree");
    ok &= Check(packages.ApplyPendingOperations(&error) && registry.Load() &&
                    registry.Find(installed.id) && registry.Find(installed.id)->manifest.version == L"1.1.0",
                "restart application path preserves package lifecycle");
    {
        auto unused = PluginPackageManager::PreparePackage(argv[1], registry.AppRoot(), &error);
        if (!unused)
            return 5;
        const auto path = unused->path;
        unused.reset();
        ok &= Check(!std::filesystem::exists(path), "discarded prepared package releases all temporary files");
    }
    return ok ? 0 : 1;
}
