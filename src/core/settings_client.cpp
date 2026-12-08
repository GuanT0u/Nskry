#include "core/settings_client.h"

namespace nskry {
namespace {
constexpr DWORD Timeout = 5000;
}

SettingsClient::~SettingsClient() { Disconnect(); }

void SettingsClient::Disconnect() {
    if (m_pipe) ::CloseHandle(m_pipe);
    if (m_ioReady) ::CloseHandle(m_ioReady);
    m_pipe = m_ioReady = nullptr;
}

bool SettingsClient::Connect(const std::wstring& pipeName) {
    Disconnect();
    if (!pipeName.starts_with(L"\\\\.\\pipe\\Nskry.Settings.") || !::WaitNamedPipeW(pipeName.c_str(), Timeout)) return false;
    const HANDLE pipe = ::CreateFileW(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return false;
    m_pipe = pipe;
    m_ioReady = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD mode = PIPE_READMODE_MESSAGE;
    if (!m_ioReady || !::SetNamedPipeHandleState(m_pipe, &mode, nullptr, nullptr) || !Call(L"Hello").Find(L"result")) {
        Disconnect();
        return false;
    }
    return true;
}

bool SettingsClient::Transfer(bool write, void* data, DWORD capacity, DWORD& transferred) const {
    ::ResetEvent(m_ioReady);
    OVERLAPPED operation{};
    operation.hEvent = m_ioReady;
    const BOOL completed = write ? ::WriteFile(m_pipe, data, capacity, nullptr, &operation)
                                 : ::ReadFile(m_pipe, data, capacity, nullptr, &operation);
    if (!completed) {
        if (::GetLastError() != ERROR_IO_PENDING) return false;
        if (::WaitForSingleObject(m_ioReady, Timeout) != WAIT_OBJECT_0) {
            ::CancelIoEx(m_pipe, &operation);
            ::GetOverlappedResult(m_pipe, &operation, &transferred, TRUE);
            return false;
        }
    }
    return ::GetOverlappedResult(m_pipe, &operation, &transferred, FALSE) != FALSE;
}

json::Value SettingsClient::Call(std::wstring method, json::Value payload) {
    using json::Value;
    const unsigned id = ++m_nextRequest;
    if (!m_pipe) return settings_wire::Error(id, L"disconnected", L"Settings is disconnected from Nscry.");
    if (payload.IsNull()) payload = Value(Value::Object{});
    const Value request(Value::Object{{L"protocolVersion", Value(double(settings_wire::Version))},
        {L"requestId", Value(double(id))}, {L"method", Value(std::move(method))}, {L"payload", std::move(payload)}});
    std::string outgoing;
    DWORD sent{}, received{};
    std::vector<char> incoming(settings_wire::MaxMessageBytes);
    Value reply;
    unsigned version{}, responseId{};
    if (settings_wire::Encode(request, outgoing) &&
        Transfer(true, outgoing.data(), static_cast<DWORD>(outgoing.size()), sent) && sent == outgoing.size() &&
        Transfer(false, incoming.data(), static_cast<DWORD>(incoming.size()), received) &&
        settings_wire::Decode({incoming.data(), received}, reply) &&
        reply.GetUnsigned(L"requestId", responseId) && responseId == id &&
        reply.GetUnsigned(L"protocolVersion", version) && version == settings_wire::Version) return reply;

    Disconnect();
    return settings_wire::Error(id, L"channelFailure", L"Nscry did not return a valid settings response.");
}

} // namespace nskry
