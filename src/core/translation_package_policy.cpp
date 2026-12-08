#include "core/translation_package_policy.h"
#include "core/json.h"
#include <windows.h>
#include <filesystem>

namespace nskry {
namespace {

enum class FileState { Present, Missing, Unavailable };

FileState CheckRegularFile(const std::wstring &path, bool allowReparsePoint = false) {
    const DWORD attributes = ::GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES)
        return attributes & (FILE_ATTRIBUTE_DIRECTORY | (allowReparsePoint ? 0 : FILE_ATTRIBUTE_REPARSE_POINT))
            ? FileState::Missing : FileState::Present;
    const DWORD failure = ::GetLastError();
    return failure == ERROR_FILE_NOT_FOUND || failure == ERROR_PATH_NOT_FOUND
        ? FileState::Missing : FileState::Unavailable;
}

} // namespace

ReplacementCheck CheckTranslationReplacement(const std::wstring &id, const std::wstring &installed,
                                             const std::wstring &replacement, std::wstring &error) {
    if (id != L"nskry-translate")
        return ReplacementCheck::Allow;
    constexpr auto worker = L"\\nskry-translate-worker.exe";
    const auto engine = replacement + L"\\engine";
    const auto incoming = CheckRegularFile(engine + worker);
    const auto existing = CheckRegularFile(installed + L"\\engine" + worker, true);
    if (existing == FileState::Unavailable || incoming == FileState::Unavailable) {
        error = L"Unable to check the offline translation engine. Retry when its files are accessible.";
        return ReplacementCheck::Retry;
    }
    if (incoming == FileState::Missing) {
        if (existing == FileState::Missing)
            return ReplacementCheck::Allow;
        error = L"This package would remove offline translation. Choose the offline package, or uninstall Translation and restart before installing the online-only package.";
        return ReplacementCheck::Reject;
    }

    const auto requireFile = [&](const std::wstring &relative) {
        const auto state = CheckRegularFile(engine + L"\\" + relative);
        if (state == FileState::Present)
            return ReplacementCheck::Allow;
        error = state == FileState::Unavailable ? L"Unable to read offline translation runtime file: "
                                               : L"The offline translation package is incomplete. Missing runtime file: ";
        error += relative;
        return state == FileState::Unavailable ? ReplacementCheck::Retry : ReplacementCheck::Reject;
    };
    const auto inventory = engine + L"\\runtime-files.json";
    const auto state = CheckRegularFile(inventory);
    if (state == FileState::Missing) {
        // Pre-inventory releases bundled CPython 3.12 using PyInstaller onedir.
        for (const auto *file : {L"_internal\\python312.dll", L"_internal\\base_library.zip",
                                 L"_internal\\ctranslate2\\ctranslate2.dll"}) {
            if (const auto check = requireFile(file); check != ReplacementCheck::Allow)
                return check;
        }
        return ReplacementCheck::Allow;
    }
    json::Value contents;
    json::FileReadError failure{};
    if (state == FileState::Unavailable || !json::ParseUtf8File(inventory, contents, nullptr, &failure)) {
        if (failure == json::FileReadError::InvalidContent) {
            error = L"The offline translation runtime inventory is invalid.";
            return ReplacementCheck::Reject;
        }
        error = L"Unable to read the offline translation runtime inventory.";
        return ReplacementCheck::Retry;
    }
    const auto *files = contents.AsArray();
    if (!files || files->empty()) {
        error = L"The offline translation runtime inventory is invalid.";
        return ReplacementCheck::Reject;
    }
    for (const auto &value : *files) {
        const auto *name = value.AsString();
        const std::filesystem::path path(name ? *name : L"");
        if (!name || !name->starts_with(L"_internal/") || name->find_first_of(L"\\:") != name->npos ||
            path.filename().empty() || path.lexically_normal() != path) {
            error = L"The offline translation runtime inventory is invalid.";
            return ReplacementCheck::Reject;
        }
        if (const auto check = requireFile(path.wstring()); check != ReplacementCheck::Allow)
            return check;
    }
    return ReplacementCheck::Allow;
}


} // namespace nskry
