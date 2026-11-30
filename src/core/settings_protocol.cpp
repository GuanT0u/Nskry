#include "core/settings_protocol.h"
#include <windows.h>

namespace nskry::settings_wire {

bool Decode(std::string_view frame, json::Value& result) {
    if (frame.empty() || frame.size() > MaxMessageBytes) return false;
    const auto size = static_cast<int>(frame.size());
    const auto codeUnits = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, frame.data(), size, nullptr, 0);
    if (!codeUnits) return false;
    std::wstring text(codeUnits, L'\0');
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, frame.data(), size, text.data(), codeUnits) == codeUnits &&
           json::Parse(text, result) && result.IsObject();
}

bool Encode(const json::Value& message, std::string& frame) {
    std::wstring text;
    return json::Serialize(message, text) && json::ToUtf8(text, frame) &&
           !frame.empty() && frame.size() <= MaxMessageBytes;
}

bool ParseRequest(const json::Value& message, Request& request) {
    unsigned version{};
    if (!message.GetUnsigned(L"protocolVersion", version) || version != Version ||
        !message.GetUnsigned(L"requestId", request.id) || !request.id ||
        !message.GetString(L"method", request.method) || request.method.empty() || request.method.size() > 48) return false;
    const auto payload = message.Find(L"payload");
    if (payload && !payload->IsObject()) return false;
    request.payload = payload ? *payload : json::Value(json::Value::Object{});
    return true;
}

json::Value Reply(unsigned id, json::Value result) {
    return json::Value(json::Value::Object{{L"protocolVersion", json::Value(double(Version))},
        {L"requestId", json::Value(double(id))}, {L"result", std::move(result)}});
}

json::Value Error(unsigned id, std::wstring code, std::wstring message) {
    return json::Value(json::Value::Object{{L"protocolVersion", json::Value(double(Version))},
        {L"requestId", json::Value(double(id))}, {L"error", json::Value(json::Value::Object{
            {L"code", json::Value(std::move(code))}, {L"message", json::Value(std::move(message))}})}});
}

} // namespace nskry::settings_wire
