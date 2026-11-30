#pragma once

#include "core/json.h"
#include <string_view>

namespace nskry::settings_wire {

inline constexpr unsigned Version = 1;
inline constexpr unsigned MaxMessageBytes = 512 * 1024;

struct Request {
    unsigned id{};
    std::wstring method;
    json::Value payload;
};

bool Decode(std::string_view frame, json::Value& result);
bool Encode(const json::Value& message, std::string& frame);
bool ParseRequest(const json::Value& message, Request& request);
json::Value Reply(unsigned id, json::Value result);
json::Value Error(unsigned id, std::wstring code, std::wstring message);

} // namespace nskry::settings_wire
