#include "settings_connection.h"
#include "core/settings_client.h"
#undef GetCurrentTime
#include <winrt/Windows.Foundation.h>

namespace nskry::settings_poc {
namespace {
using json::Value;

const wchar_t* Method(SettingsRequest request) {
    switch (request) {
    case SettingsRequest::GetSettings: return L"GetSettings";
    case SettingsRequest::Ready: return L"Ready";
    case SettingsRequest::GetHotkeys: return L"GetHotkeys";
    case SettingsRequest::ListInstalledPlugins: return L"ListInstalledPlugins";
    case SettingsRequest::ApplySettings: return L"ApplySettings";
    case SettingsRequest::BeginHotkeyCapture: return L"BeginHotkeyCapture";
    case SettingsRequest::EndHotkeyCapture: return L"EndHotkeyCapture";
    case SettingsRequest::OpenPluginManager: return L"OpenPluginManager";
    }
    std::terminate();
}
} // namespace

struct SettingsConnection::Session {
    static winrt::fire_and_forget Run(std::shared_ptr<Session> session, Operation operation, Completion complete) {
        const winrt::apartment_context ui;
        co_await winrt::resume_background();
        Value response;
        try { response = operation(*session); } catch (...) {}
        try { co_await ui; } catch (...) { co_return; }
        session->busy = false;
        complete(std::move(response));
    }

    SettingsClient client;
    bool busy{};
};

SettingsConnection::SettingsConnection() : m_session(std::make_shared<Session>()) {}

bool SettingsConnection::Busy() const { return m_session->busy; }

void SettingsConnection::Connect(std::wstring pipe, Completion complete) {
    Dispatch([pipe = std::move(pipe)](Session& session) {
        if (!session.client.Connect(pipe)) return Value{};
        return session.client.Call(Method(SettingsRequest::GetSettings));
    }, std::move(complete));
}

void SettingsConnection::Send(SettingsRequest request, Value payload, Completion complete) {
    Dispatch([request, payload = std::move(payload)](Session& session) mutable {
        return session.client.Call(Method(request), std::move(payload));
    }, std::move(complete));
}

void SettingsConnection::Dispatch(Operation operation, Completion complete) {
    if (Busy()) return;
    // Own the pipe until the worker finishes, even if the window has closed.
    m_session->busy = true;
    Session::Run(m_session, std::move(operation), std::move(complete));
}

} // namespace nskry::settings_poc
