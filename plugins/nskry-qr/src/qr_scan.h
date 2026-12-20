#pragma once
#include <windows.h>
#include <string>
#include <string_view>

namespace nskry::qr {
enum class Status { Link, Missing, Multiple, NotWeb, ImageError };
struct Result {
    Status status;
    std::wstring url{};
};
std::wstring WebUrl(std::string_view bytes);
Result Scan(HBITMAP bitmap);
}
