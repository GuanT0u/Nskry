#pragma once
#include <windows.h>
#include <ctime>
#include <string>
#include <string_view>
#include <cwctype>

namespace nskry {

inline std::wstring ScreenshotFilename(std::wstring_view pattern, std::wstring_view application = L"Nscry") {
    const auto now = std::time(nullptr);
    std::tm time{};
    localtime_s(&time, &now);
    std::wstring output;
    for (size_t i = 0; i < pattern.size(); ++i) {
        const auto character = pattern[i];
        if (character != L'%' || i + 1 == pattern.size()) { output += character; continue; }
        const auto token = pattern[++i];
        switch (token) {
        case L'n': output += application; break;
        case L'Q': output += wchar_t(L'1' + time.tm_mon / 3); break;
        case L't': {
            constexpr wchar_t digits[] = L"0123456789abcdefghijklmnopqrstuvwxyz";
            int seconds = time.tm_hour * 3600 + time.tm_min * 60 + time.tm_sec;
            wchar_t code[5]{};
            for (int index = 3; index >= 0; --index) {
                code[index] = digits[seconds % 36];
                seconds /= 36;
            }
            output += code;
            break;
        }
        case L'I': case L'Y': case L'y': case L'm': case L'b': case L'B': case L'd':
        case L'j': case L'A': case L'a': case L'W': case L'H': case L'p': case L'M': case L'S': case L'%': {
            const wchar_t format[]{L'%', token, 0};
            wchar_t part[80]{};
            if (std::wcsftime(part, 80, format, &time)) output += part;
            break;
        }
        default: output += L'%'; output += token; break;
        }
    }
    for (auto& character : output)
        if (character < 32 || std::wstring_view(L"\\/:*?\"<>|").find(character) != std::wstring_view::npos)
            character = L'_';
    if (output.size() > 180) output.resize(180);
    if (output.ends_with(L".png") || output.ends_with(L".PNG")) output.resize(output.size() - 4);
    while (!output.empty() && (output.back() == L' ' || output.back() == L'.')) output.pop_back();
    if (output.empty()) output = L"screenshot";
    std::wstring stem = output.substr(0, output.find(L'.'));
    for (auto& character : stem) character = std::towupper(character);
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" ||
        (stem.size() == 4 && (stem.starts_with(L"COM") || stem.starts_with(L"LPT")) &&
            stem.back() >= L'1' && stem.back() <= L'9')) output.insert(0, 1, L'_');
    return output + L".png";
}

} // namespace nskry
