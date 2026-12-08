#include "core/plugin_package_manager.h"
#include "core/json.h"
#include "core/translation_package_policy.h"
#include "pch.h"
#include "update/package_verifier.h"

#include <filesystem>
#include <fstream>
#include <sstream>

namespace nskry {
namespace {

// One lock per profile, shared by Core and standalone package commands.
class PackageTransaction {
public:
    explicit PackageTransaction(const std::wstring &stagingRoot) {
        const auto path = stagingRoot + L"\\package-transaction.lock";
        for (int attempt = 0; attempt < 40; ++attempt) {
            m_file = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
            if (m_file != INVALID_HANDLE_VALUE || ::GetLastError() != ERROR_SHARING_VIOLATION) break;
            ::Sleep(25);
        }
    }
    ~PackageTransaction() {
        if (*this) ::CloseHandle(m_file);
    }
    PackageTransaction(const PackageTransaction &) = delete;
    PackageTransaction &operator=(const PackageTransaction &) = delete;
    explicit operator bool() const { return m_file != INVALID_HANDLE_VALUE; }
private:
    HANDLE m_file = INVALID_HANDLE_VALUE;
};

bool EnsureDirectory(const std::wstring &path) {
    return !path.empty() && (::CreateDirectoryW(path.c_str(), nullptr) || ::GetLastError() == ERROR_ALREADY_EXISTS);
}

bool IsChildOf(const std::wstring &root, const std::wstring &path) {
    if (path.size() <= root.size() || _wcsnicmp(root.c_str(), path.c_str(), root.size()) != 0)
        return false;
    return path[root.size()] == L'\\';
}

bool DeleteTree(const std::wstring &root, const std::wstring &path) {
    if (!IsChildOf(root, path))
        return false;
    WIN32_FIND_DATAW data{};
    const HANDLE find = ::FindFirstFileW((path + L"\\*").c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0)
                continue;
            const std::wstring child = path + L"\\" + data.cFileName;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                    if (!::RemoveDirectoryW(child.c_str())) {
                        ::FindClose(find);
                        return false;
                    }
                } else if (!DeleteTree(root, child)) {
                    ::FindClose(find);
                    return false;
                }
            } else if (!::DeleteFileW(child.c_str())) {
                ::FindClose(find);
                return false;
            }
        } while (::FindNextFileW(find, &data));
        ::FindClose(find);
    }
    return ::RemoveDirectoryW(path.c_str()) != FALSE;
}

bool ValidateTreeRecursive(const std::wstring &root, const std::wstring &path, std::wstring *error) {
    WIN32_FIND_DATAW data{};
    const HANDLE find = ::FindFirstFileW((path + L"\\*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE)
        return false;
    do {
        if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0)
            continue;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            if (error)
                *error = L"Plugin package extraction produced a reparse point.";
            ::FindClose(find);
            return false;
        }
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY &&
            !ValidateTreeRecursive(root, path + L"\\" + data.cFileName, error)) {
            ::FindClose(find);
            return false;
        }
    } while (::FindNextFileW(find, &data));
    ::FindClose(find);
    return true;
}

std::wstring QuoteArgument(const std::wstring &value) {
    std::wstring quoted = L"\"";
    for (const wchar_t ch : value) {
        if (ch == L'\"')
            quoted += L"\\\"";
        else
            quoted += ch;
    }
    quoted += L"\"";
    return quoted;
}

bool IsSafeRelativeStagingPath(const std::wstring &path) {
    constexpr std::wstring_view prefix = L"staging/pending-updates/";
    if (!path.starts_with(prefix))
        return false;
    const auto name = std::wstring_view(path).substr(prefix.size());
    return !name.empty() && name != L"." && name != L".." &&
           name.find_first_of(L"/\\:") == name.npos && name.back() != L'.' && name.back() != L' ';
}

bool CheckManagedDirectory(const std::wstring &path, bool &exists) {
    const auto attributes = ::GetFileAttributesW(path.c_str());
    exists = attributes != INVALID_FILE_ATTRIBUTES;
    if (exists)
        return (attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
    const auto failure = ::GetLastError();
    return failure == ERROR_FILE_NOT_FOUND || failure == ERROR_PATH_NOT_FOUND;
}


} // namespace

PreparedPluginPackage::~PreparedPluginPackage() {
    if (!path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        DeleteTree(parent, path);
}
PluginPackageManager::PluginPackageManager(PluginRegistry &registry) : m_registry(registry) {
}

bool PluginPackageManager::Initialize() {
    if (m_registry.AppRoot().empty())
        return false;
    m_stagingRoot = m_registry.AppRoot() + L"\\staging";
    m_packagesRoot = m_stagingRoot + L"\\packages";
    m_updatesRoot = m_stagingRoot + L"\\pending-updates";
    m_rollbackRoot = m_stagingRoot + L"\\rollback";
    m_pendingPath = m_stagingRoot + L"\\pending-operations.json";
    if (!EnsureDirectories()) return false;
    const PackageTransaction transaction(m_stagingRoot);
    return transaction && m_registry.Load();
}

bool PluginPackageManager::EnsureDirectories() const {
    return EnsureDirectory(m_stagingRoot) && EnsureDirectory(m_packagesRoot) && EnsureDirectory(m_updatesRoot) &&
           EnsureDirectory(m_rollbackRoot);
}

std::wstring PluginPackageManager::CreateStagingDirectory(const std::wstring &parent, const wchar_t *prefix) {
    wchar_t temporary[MAX_PATH]{};
    if (!::GetTempFileNameW(parent.c_str(), prefix, 0, temporary))
        return {};
    ::DeleteFileW(temporary);
    if (!::CreateDirectoryW(temporary, nullptr))
        return {};
    return temporary;
}

bool PluginPackageManager::ExtractToStaging(const std::wstring &packagePath, const std::wstring &destination,
                                            std::wstring *error, std::stop_token stop) {
    if (stop.stop_requested()) {
        if (error)
            *error = L"Package preparation cancelled.";
        return false;
    }
    wchar_t systemDirectory[MAX_PATH]{};
    if (::GetSystemDirectoryW(systemDirectory, MAX_PATH) == 0) {
        if (error)
            *error = L"Unable to locate the Windows system directory.";
        return false;
    }
    const std::wstring tarPath = std::wstring(systemDirectory) + L"\\tar.exe";
    const std::wstring command =
        QuoteArgument(tarPath) + L" -xf " + QuoteArgument(packagePath) + L" -C " + QuoteArgument(destination);
    std::vector<wchar_t> commandBuffer(command.begin(), command.end());
    commandBuffer.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    struct Handles {
        HANDLE job = CreateJobObjectW(nullptr, nullptr), cancelled = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        PROCESS_INFORMATION *process{};
        ~Handles() {
            if (job)
                CloseHandle(job);
            if (cancelled)
                CloseHandle(cancelled);
            if (process->hThread)
                CloseHandle(process->hThread);
            if (process->hProcess)
                CloseHandle(process->hProcess);
        }
    } handles;
    handles.process = &process;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!handles.job || !handles.cancelled ||
        !SetInformationJobObject(handles.job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return false;
    if (!::CreateProcessW(tarPath.c_str(), commandBuffer.data(), nullptr, nullptr, FALSE,
                          CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &startup, &process)) {
        if (error)
            *error = L"Unable to start the Windows ZIP extractor.";
        return false;
    }
    if (!AssignProcessToJobObject(handles.job, process.hProcess) || ResumeThread(process.hThread) == DWORD(-1)) {
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, INFINITE);
        if (error)
            *error = L"Unable to isolate ZIP extraction task.";
        return false;
    }
    std::stop_callback cancel(stop, [&] { SetEvent(handles.cancelled); });
    HANDLE waits[] = {handles.cancelled, process.hProcess};
    const auto outcome = WaitForMultipleObjects(2, waits, FALSE, 120000);
    if (outcome != WAIT_OBJECT_0 + 1 || stop.stop_requested()) {
        TerminateJobObject(handles.job, 1);
        WaitForSingleObject(process.hProcess, INFINITE);
        if (error)
            *error = stop.stop_requested() ? L"Package preparation cancelled." : L"ZIP extraction timed out or failed.";
        return false;
    }
    DWORD exitCode = 1;
    ::GetExitCodeProcess(process.hProcess, &exitCode);
    if (exitCode != 0) {
        if (error)
            *error = L"The plugin package could not be extracted.";
        return false;
    }
    return true;
}

bool PluginPackageManager::ValidateExtractedTree(const std::wstring &root, std::wstring *error) {
    const DWORD attributes = ::GetFileAttributesW((root + L"\\manifest.json").c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        if (error)
            *error = L"Extracted package is missing manifest.json.";
        return false;
    }
    return ValidateTreeRecursive(root, root, error);
}

bool PluginPackageManager::InspectPackage(const std::wstring &packagePath, PluginManifest &manifest,
                                          std::wstring *error) {
    if (!EnsureDirectories()) {
        if (error)
            *error = L"Package staging directory is unavailable.";
        return false;
    }
    VerifiedPackage verified;
    if (!PackageVerifier::VerifyNskryPluginArchive(packagePath, verified, error))
        return false;

    const std::wstring stage = CreateStagingDirectory(m_packagesRoot, L"chk");
    if (stage.empty()) {
        if (error)
            *error = L"Unable to create package inspection directory.";
        return false;
    }
    const auto cleanup = [&]() {
        if (::GetFileAttributesW(stage.c_str()) != INVALID_FILE_ATTRIBUTES)
            DeleteTree(m_packagesRoot, stage);
    };
    const bool valid = ExtractToStaging(packagePath, stage, error) && ValidateExtractedTree(stage, error) &&
                       PluginManifest::LoadFromFile(stage + L"\\manifest.json", manifest, error) &&
                       manifest.IsCompatibleWithHost(error);
    if (valid) {
        const DWORD entryAttributes = ::GetFileAttributesW((stage + L"\\" + manifest.entry).c_str());
        if (entryAttributes == INVALID_FILE_ATTRIBUTES || (entryAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            if (error)
                *error = L"Package entry DLL is missing.";
            cleanup();
            return false;
        }
    }
    cleanup();
    return valid;
}

PluginPackageResult PluginPackageManager::InstallPackage(const std::wstring &packagePath, PluginSource source) {
    PluginPackageResult result;
    auto prepared = PreparePackage(packagePath, m_registry.AppRoot(), &result.message);
    return prepared ? InstallPrepared(prepared, source) : result;
}
PluginPackageResult PluginPackageManager::InstallWithOcrProvider(const std::wstring &path, PluginSource source) {
    PluginPackageResult result;
    auto feature = PreparePackage(path, m_registry.AppRoot(), &result.message);
    if (!feature) return result;
    if (feature->manifest.ocrLayoutClientApi && !m_registry.ResolveOcr()) {
        const auto target = TargetPathForId(feature->manifest.id, &result.message);
        if (target.empty() || CheckTranslationReplacement(feature->manifest.id, target, feature->path,
                                                          result.message) != ReplacementCheck::Allow)
            return result;
        if (m_registry.Find(L"nskry-ocr-provider")) {
            result.message = L"Enable or repair the installed OCR provider, then retry.";
            return result;
        }
        const auto companion = std::filesystem::path(path).parent_path() / L"nskry-ocr-provider.nskryplugin";
        auto provider = PreparePackage(companion.wstring(), m_registry.AppRoot(), &result.message);
        if (!provider || provider->manifest.id != L"nskry-ocr-provider" || provider->manifest.ocrLayoutApi != 1 ||
            provider->manifest.ocrLayoutClientApi || provider->manifest.loadPolicy != PluginLoadPolicy::OnDemand ||
            provider->manifest.toolbarAction || provider->manifest.postCapture || !provider->manifest.shortcuts.empty()) {
            result.message = L"Provide the matching nskry-ocr-provider.nskryplugin next to the feature package.";
            return result;
        }
        result = InstallPrepared(provider, source);
        if (!result.success) return result;
        // Retain the valid dependency if committing the feature fails. A retry reuses it.
    }
    return InstallPrepared(feature, source);
}

std::shared_ptr<PreparedPluginPackage> PluginPackageManager::PreparePackage(const std::wstring &packagePath,
                                                                            const std::wstring &appRoot,
                                                                            std::wstring *error, std::stop_token stop) {
    if (stop.stop_requested()) {
        if (error)
            *error = L"Package preparation cancelled.";
        return {};
    }
    const auto parent = appRoot + L"\\staging\\packages";
    if (appRoot.empty() || !EnsureDirectory(appRoot + L"\\staging") || !EnsureDirectory(parent)) {
        if (error)
            *error = L"Package staging directory is unavailable.";
        return {};
    }
    VerifiedPackage verified;
    if (!PackageVerifier::VerifyNskryPluginArchive(packagePath, verified, error, stop) || stop.stop_requested())
        return {};
    auto prepared = std::make_shared<PreparedPluginPackage>();
    prepared->parent = parent;
    prepared->path = CreateStagingDirectory(parent, L"pkg");
    if (prepared->path.empty()) {
        if (error)
            *error = L"Unable to create staging directory.";
        return {};
    }
    if (!ExtractToStaging(packagePath, prepared->path, error, stop) || !ValidateExtractedTree(prepared->path, error) ||
        !PluginManifest::LoadFromFile(prepared->path + L"\\manifest.json", prepared->manifest, error) ||
        !prepared->manifest.IsCompatibleWithHost(error) || stop.stop_requested())
        return {};
    const auto entry = GetFileAttributesW((prepared->path + L"\\" + prepared->manifest.entry).c_str());
    if (entry == INVALID_FILE_ATTRIBUTES || (entry & FILE_ATTRIBUTE_DIRECTORY)) {
        if (error)
            *error = L"Package entry DLL is missing.";
        return {};
    }
    return prepared;
}
PluginPackageResult PluginPackageManager::InstallPrepared(const std::shared_ptr<PreparedPluginPackage> &prepared,
                                                          PluginSource source) {
    PluginPackageResult result;
    if (!EnsureDirectories()) {
        result.message = L"Package staging directory is unavailable.";
        return result;
    }
    if (!prepared || !IsChildOf(m_packagesRoot, prepared->path) ||
        !prepared->manifest.IsCompatibleWithHost(&result.message))
        return result;
    const std::wstring stage = prepared->path;
    PluginManifest manifest = prepared->manifest;
    const auto cleanupStage = [&]() {
        if (::GetFileAttributesW(stage.c_str()) != INVALID_FILE_ATTRIBUTES)
            DeleteTree(m_packagesRoot, stage);
    };
    const DWORD entryAttributes = ::GetFileAttributesW((stage + L"\\" + manifest.entry).c_str());
    if (entryAttributes == INVALID_FILE_ATTRIBUTES || (entryAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        result.message = L"Package entry DLL is missing.";
        cleanupStage();
        return result;
    }
    const PackageTransaction transaction(m_stagingRoot);
    if (!transaction || !m_registry.Load()) {
        result.message = L"Unable to open the plugin package transaction. Retry in a moment.";
        return result;
    }
    result.pluginId = manifest.id;
    const std::wstring target = TargetPathForId(manifest.id, &result.message);
    if (target.empty() || CheckTranslationReplacement(manifest.id, target, stage,
                                                      result.message) != ReplacementCheck::Allow)
        return result;

    std::vector<PendingOperation> pending;
    if (!ReadPending(pending)) {
        result.message = L"Unable to read pending plugin operations.";
        return result;
    }
    if (!CheckOcrChange(manifest.id, &manifest, pending, result)) return result;
    if (m_registry.Find(manifest.id)) {
        const std::wstring updateStage = CreateStagingDirectory(m_updatesRoot, L"upd");
        if (updateStage.empty() || !::RemoveDirectoryW(updateStage.c_str()) ||
            !::MoveFileExW(stage.c_str(), updateStage.c_str(), MOVEFILE_WRITE_THROUGH)) {
            result.message = L"Unable to stage plugin update.";
            if (!updateStage.empty() && ::GetFileAttributesW(updateStage.c_str()) != INVALID_FILE_ATTRIBUTES)
                DeleteTree(m_updatesRoot, updateStage);
            cleanupStage();
            return result;
        }
        auto &operations = pending;
        // Keep only the newest staged update for a plugin. This also prevents
        // repeated development installs from applying obsolete packages first.
        std::vector<std::wstring> obsoleteStages;
        std::erase_if(operations, [&](const PendingOperation &pending) {
            if (pending.type != PendingType::Update || pending.pluginId != manifest.id ||
                !IsSafeRelativeStagingPath(pending.stagedPath))
                return false;
            std::wstring relative = pending.stagedPath;
            std::replace(relative.begin(), relative.end(), L'/', L'\\');
            const std::wstring obsoleteStage = m_registry.AppRoot() + L"\\" + relative;
            if (IsChildOf(m_updatesRoot, obsoleteStage))
                obsoleteStages.push_back(obsoleteStage);
            return true;
        });
        operations.push_back({PendingType::Update, manifest.id,
                              L"staging/pending-updates/" + updateStage.substr(m_updatesRoot.size() + 1)});
        if (!WritePending(operations)) {
            result.message = L"Unable to record pending plugin update.";
            DeleteTree(m_updatesRoot, updateStage);
            return result;
        }
        for (const auto &obsoleteStage : obsoleteStages)
            DeleteTree(m_updatesRoot, obsoleteStage);
        result.success = true;
        result.restartRequired = true;
        result.message = L"Plugin update is staged and will apply when Nscry restarts.";
        return result;
    }

    if (::GetFileAttributesW(target.c_str()) != INVALID_FILE_ATTRIBUTES ||
        !::MoveFileExW(stage.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
        result.message = L"Unable to install plugin package.";
        cleanupStage();
        return result;
    }
    if (!m_registry.UpsertInstalled(std::move(manifest), target, source)) {
        DeleteTree(m_registry.PluginRoot(), target);
        result.message = L"Unable to save installed plugin metadata.";
        return result;
    }
    result.success = true;
    result.message = L"Plugin installed successfully.";
    return result;
}

bool PluginPackageManager::SetEnabled(const std::wstring &pluginId, bool enabled) {
    const PackageTransaction transaction(m_stagingRoot);
    return transaction && m_registry.Load() && m_registry.SetEnabled(pluginId, enabled);
}

PluginPackageResult PluginPackageManager::Uninstall(const std::wstring &pluginId) {
    PluginPackageResult result;
    result.pluginId = pluginId;
    const PackageTransaction transaction(m_stagingRoot);
    if (!transaction || !m_registry.Load()) {
        result.message = L"Unable to open the plugin package transaction. Retry in a moment.";
        return result;
    }
    if (!PluginManifest::IsSafePluginId(pluginId) || !m_registry.Find(pluginId)) {
        result.message = L"Plugin is not installed.";
        return result;
    }
    std::vector<PendingOperation> operations;
    if (!ReadPending(operations)) {
        result.message = L"Unable to read pending plugin operations.";
        return result;
    }
    if (!CheckOcrChange(pluginId, nullptr, operations, result)) return result;
    operations.push_back({PendingType::Delete, pluginId, {}});
    if (!WritePending(operations)) {
        result.message = L"Unable to record pending plugin removal.";
        return result;
    }
    result.success = true;
    result.restartRequired = true;
    result.message = L"Plugin removal is scheduled for the next Nscry restart.";
    return result;
}

// Check both the live dependency and the packages that will exist after restart.
bool PluginPackageManager::CheckOcrChange(const std::wstring &id, const PluginManifest *next,
        const std::vector<PendingOperation> &pending, PluginPackageResult &result) const {
    const auto *old = m_registry.Find(id);
    const bool needs = next && next->ocrLayoutClientApi;
    const bool drops = old && old->manifest.ocrLayoutApi && (!next || !next->ocrLayoutApi);
    if (!needs && !drops) return true;
    if (needs && !m_registry.ResolveOcr()) {
        result.needsOcrProvider = true;
        result.message = L"Install or enable a compatible OCR provider before installing this feature.";
        return false;
    }
    bool required = needs || m_registry.OcrRequired();
    const auto *provider = m_registry.ResolveOcr(nullptr, drops ? id : std::wstring{});
    for (const auto &op : pending) {
        if (op.pluginId == id) continue;
        PluginManifest staged;
        if (op.type == PendingType::Update) {
            const auto path = std::filesystem::path(m_registry.AppRoot()) / op.stagedPath / L"manifest.json";
            if (!PluginManifest::LoadFromFile(path.wstring(), staged) || staged.id != op.pluginId) {
                result.message = L"Repair the pending plugin update before changing OCR dependencies.";
                return false;
            }
            required |= staged.ocrLayoutClientApi != 0;
        }
        if (provider && op.pluginId == provider->manifest.id && !staged.ocrLayoutApi) provider = nullptr;
    }
    if (required && !provider) {
        result.message = L"Installed or pending features require a compatible OCR provider. Remove the dependent features or enable a replacement first.";
        return false;
    }
    return true;
}

bool PluginPackageManager::ReadPending(std::vector<PendingOperation> &operations) const {
    operations.clear();
    if (::GetFileAttributesW(m_pendingPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        const auto failure = ::GetLastError();
        return failure == ERROR_FILE_NOT_FOUND || failure == ERROR_PATH_NOT_FOUND;
    }
    json::Value root;
    if (!json::ParseUtf8File(m_pendingPath, root) || !root.IsObject())
        return false;
    const json::Value *operationValue = root.Find(L"operations");
    const json::Value::Array *operationArray = operationValue ? operationValue->AsArray() : nullptr;
    if (!operationArray)
        return false;
    for (const json::Value &item : *operationArray) {
        std::wstring type, id, stagedPath;
        if (!item.IsObject() || !item.GetString(L"type", type) || !item.GetString(L"id", id) ||
            !item.GetString(L"staged_path", stagedPath) || (type != L"update" && type != L"delete") ||
            !PluginManifest::IsSafePluginId(id) || (type == L"update" && !IsSafeRelativeStagingPath(stagedPath)) ||
            (type == L"delete" && !stagedPath.empty()))
            return false;
        operations.push_back({type == L"update" ? PendingType::Update : PendingType::Delete, id, stagedPath});
    }
    return true;
}

bool PluginPackageManager::WritePending(const std::vector<PendingOperation> &operations) const {
    if (operations.empty()) {
        if (::DeleteFileW(m_pendingPath.c_str()))
            return true;
        return ::GetLastError() == ERROR_FILE_NOT_FOUND;
    }
    std::wostringstream output;
    output << L"{\n  \"operations\": [";
    bool first = true;
    for (const auto &operation : operations) {
        if (!first)
            output << L',';
        output << L"\n    {\"type\": \"" << (operation.type == PendingType::Update ? L"update" : L"delete")
               << L"\", \"id\": \"" << json::EscapeString(operation.pluginId) << L"\", \"staged_path\": \""
               << json::EscapeString(operation.stagedPath) << L"\"}";
        first = false;
    }
    output << L"\n  ]\n}\n";
    std::string bytes;
    if (!json::ToUtf8(output.str(), bytes))
        return false;
    wchar_t temporary[MAX_PATH]{};
    if (!::GetTempFileNameW(m_stagingRoot.c_str(), L"ops", 0, temporary))
        return false;
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (file && ::MoveFileExW(temporary, m_pendingPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    ::DeleteFileW(temporary);
    return false;
}

std::vector<std::pair<std::wstring, PluginRestartAction>> PluginPackageManager::PendingRestartActions() const {
    std::vector<PendingOperation> operations;
    std::vector<std::pair<std::wstring, PluginRestartAction>> actions;
    if (ReadPending(operations)) {
        actions.reserve(operations.size());
        for (const auto &op : operations)
            actions.emplace_back(op.pluginId, op.type == PendingType::Delete
                ? PluginRestartAction::Remove : PluginRestartAction::Update);
    }
    return actions;
}

bool PluginPackageManager::ApplyPendingOperations(std::wstring *error) {
    const PackageTransaction transaction(m_stagingRoot);
    if (!transaction || !m_registry.Load()) {
        if (error) *error = L"Unable to open the plugin package transaction. Retry in a moment.";
        return false;
    }
    std::vector<PendingOperation> operations;
    if (!ReadPending(operations))
        return false;
    std::vector<PendingOperation> remaining;
    std::vector<std::wstring> rejectedStages;
    bool success = true;
    for (const PendingOperation &operation : operations) {
        if (!m_registry.Load()) return false;
        PluginPackageResult dependency;
        PluginManifest staged;
        const bool updating = operation.type == PendingType::Update;
        const auto stage = (std::filesystem::path(m_registry.AppRoot()) / operation.stagedPath).make_preferred().wstring();
        const auto target = TargetPathForId(operation.pluginId, &dependency.message);
        const auto stageAttributes = updating ? ::GetFileAttributesW(stage.c_str()) : 0;
        const bool valid = !target.empty() && (!updating ||
            (stageAttributes != INVALID_FILE_ATTRIBUTES && (stageAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
             !(stageAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
             PluginManifest::LoadFromFile(stage + L"\\manifest.json", staged, &dependency.message) &&
             staged.id == operation.pluginId && staged.IsCompatibleWithHost(&dependency.message)));
        const auto check = valid && updating
            ? CheckTranslationReplacement(operation.pluginId, target, stage, dependency.message)
            : ReplacementCheck::Allow;
        if (check == ReplacementCheck::Reject) {
            rejectedStages.push_back(stage);
            if (error && error->empty()) *error = dependency.message;
            success = false;
            continue;
        }
        if (!valid || check == ReplacementCheck::Retry ||
            !CheckOcrChange(operation.pluginId, updating ? &staged : nullptr, {}, dependency)) {
            if (error && error->empty()) *error = dependency.message;
            remaining.push_back(operation);
            success = false;
            continue;
        }
        std::wstring operationError;
        const bool applied = updating ? ApplyUpdate(stage, target, &operationError)
                                      : ApplyDelete(target, &operationError);
        if (!applied) {
            success = false;
            remaining.push_back(operation);
            if (error && error->empty())
                *error = operationError;
        }
    }
    if (!WritePending(remaining))
        return false;
    for (const auto &stage : rejectedStages)
        DeleteTree(m_updatesRoot, stage);
    return m_registry.Load() && success;
}

bool PluginPackageManager::ApplyUpdate(const std::wstring &stage, const std::wstring &target, std::wstring *error) {
    if (!IsChildOf(m_updatesRoot, stage) || ::GetFileAttributesW(stage.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (error)
            *error = L"Pending update files are missing.";
        return false;
    }
    bool targetExists = false;
    if (!CheckManagedDirectory(target, targetExists)) {
        if (error)
            *error = L"The current plugin directory is unavailable.";
        return false;
    }
    const std::wstring backup = CreateStagingDirectory(m_rollbackRoot, L"bak");
    if (backup.empty() || !::RemoveDirectoryW(backup.c_str())) {
        if (error)
            *error = L"Unable to create plugin rollback directory.";
        return false;
    }

    if (targetExists && !::MoveFileExW(target.c_str(), backup.c_str(), MOVEFILE_WRITE_THROUGH)) {
        if (error)
            *error = L"Unable to preserve the current plugin for rollback.";
        return false;
    }
    if (!::MoveFileExW(stage.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
        if (targetExists)
            ::MoveFileExW(backup.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH);
        else
            ::RemoveDirectoryW(backup.c_str());
        if (error)
            *error = L"Unable to apply pending plugin update.";
        return false;
    }
    if (targetExists)
        DeleteTree(m_rollbackRoot, backup);
    return true;
}

bool PluginPackageManager::ApplyDelete(const std::wstring &target, std::wstring *error) {
    bool exists = false;
    if (!CheckManagedDirectory(target, exists) || (exists && !DeleteTree(m_registry.PluginRoot(), target))) {
        if (error)
            *error = L"Unable to remove plugin files.";
        return false;
    }
    return true;
}

std::wstring PluginPackageManager::TargetPathForId(const std::wstring &pluginId, std::wstring *error) const {
    const auto *record = m_registry.Find(pluginId);
    const auto &root = m_registry.PluginRoot();
    const auto defaultPath = root + L"\\" + pluginId;
    if (!record)
        return defaultPath;
    const auto path = std::filesystem::path(record->installPath).make_preferred().wstring();
    bool exists = false;
    if (IsChildOf(root, path) && path.find_first_of(L"\\/:", root.size() + 1) == path.npos &&
        path.back() != L'.' && path.back() != L' ' && CheckManagedDirectory(path, exists) &&
        (exists || _wcsicmp(defaultPath.c_str(), path.c_str()) == 0))
        return path;
    if (error)
        *error = L"The registered plugin directory is unavailable or outside the managed plugin directory.";
    return {};
}

} // namespace nskry
