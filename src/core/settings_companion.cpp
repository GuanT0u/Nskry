#include "core/settings_companion.h"
#include <objbase.h>
#include <winrt/base.h>
#include <atomic>
#include <mutex>
#include <thread>

namespace nskry {
namespace {

constexpr DWORD StartupTimeout = 5000;
constexpr DWORD RequestTimeout = 15000;

winrt::handle CreatePrivatePipe(const std::wstring& name) {
    winrt::handle token;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, token.put())) return {};
    DWORD size{};
    ::GetTokenInformation(token.get(), TokenLogonSid, nullptr, 0, &size);
    if (!size) return {};
    std::vector<char> storage(size);
    if (!::GetTokenInformation(token.get(), TokenLogonSid, storage.data(), size, &size)) return {};
    const auto* groups = reinterpret_cast<const TOKEN_GROUPS*>(storage.data());
    if (groups->GroupCount != 1 || !::IsValidSid(groups->Groups[0].Sid)) return {};

    // Use the token's binary SID directly. SDDL parsing can initialize an LSA
    // RPC thread pool that stays in Core after the settings window closes.
    const auto sid = groups->Groups[0].Sid;
    alignas(DWORD) BYTE aclBuffer[sizeof(ACL) + FIELD_OFFSET(ACCESS_ALLOWED_ACE, SidStart) + SECURITY_MAX_SID_SIZE]{};
    const auto acl = reinterpret_cast<PACL>(aclBuffer);
    SECURITY_DESCRIPTOR descriptor{};
    if (!::InitializeAcl(acl, sizeof(aclBuffer), ACL_REVISION) ||
        !::AddAccessAllowedAce(acl, ACL_REVISION, GENERIC_ALL, sid) ||
        !::InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
        !::SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE) ||
        !::SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
        return {};
    SECURITY_ATTRIBUTES security{sizeof(security), &descriptor, FALSE};
    auto pipe = ::CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS, 1,
        settings_wire::MaxMessageBytes, settings_wire::MaxMessageBytes, 0, &security);
    return winrt::handle(pipe == INVALID_HANDLE_VALUE ? nullptr : pipe);
}

HWND FindVisibleWindow(DWORD pid) {
    struct Lookup { DWORD pid; HWND window{}; } lookup{pid};
    ::EnumWindows([](HWND window, LPARAM param) -> BOOL {
        auto& result = *reinterpret_cast<Lookup*>(param);
        DWORD owner{};
        ::GetWindowThreadProcessId(window, &owner);
        if (owner != result.pid || !::IsWindowVisible(window) || ::GetWindow(window, GW_OWNER)) return TRUE;
        result.window = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&lookup));
    return lookup.window;
}

} // namespace

struct SettingsCompanion::Session {
    HWND owner{};
    UINT requestMessage{}, closedMessage{};
    DWORD childId{};
    winrt::handle pipe, job, child;
    winrt::handle stop{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    winrt::handle ioReady{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    winrt::handle replyReady{::CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::mutex mutex;
    std::optional<settings_wire::Request> pending;
    std::optional<json::Value> response;
    std::atomic_bool ready{false};
    std::thread worker;

    ~Session() {
        if (worker.joinable()) {
            ::SetEvent(stop.get());
            worker.join();
        }
    }

    bool Wait(HANDLE event, DWORD timeout) const {
        const HANDLE signals[]{stop.get(), child.get(), event};
        return ::WaitForMultipleObjects(3, signals, FALSE, timeout) == WAIT_OBJECT_0 + 2;
    }

    bool Complete(OVERLAPPED& operation, BOOL completed, DWORD timeout, DWORD& bytes, bool connect = false) const {
        if (completed) return connect || ::GetOverlappedResult(pipe.get(), &operation, &bytes, FALSE) != FALSE;
        const auto error = ::GetLastError();
        if (connect && error == ERROR_PIPE_CONNECTED) return true;
        if (error != ERROR_IO_PENDING) return false;
        if (Wait(ioReady.get(), timeout))
            return ::GetOverlappedResult(pipe.get(), &operation, &bytes, FALSE) != FALSE;
        ::CancelIoEx(pipe.get(), &operation);
        ::GetOverlappedResult(pipe.get(), &operation, &bytes, TRUE);
        return false;
    }

    void Run() {
        OVERLAPPED operation{};
        operation.hEvent = ioReady.get();
        DWORD bytes{};
        if (!Complete(operation, ::ConnectNamedPipe(pipe.get(), &operation), StartupTimeout, bytes, true)) return;
        ULONG peer{};
        if (!::GetNamedPipeClientProcessId(pipe.get(), &peer) || peer != childId) return;

        // Return the fixed receive allocation to Windows when the IPC thread
        // exits. A heap segment used for this buffer can stay committed in Core.
        const auto releaseBuffer = [](char* address) { ::VirtualFree(address, 0, MEM_RELEASE); };
        const std::unique_ptr<char, decltype(releaseBuffer)> buffer(
            static_cast<char*>(::VirtualAlloc(nullptr, settings_wire::MaxMessageBytes,
                                             MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)),
            releaseBuffer);
        if (!buffer) return;
        bool greeted = false;
        for (;;) {
            ::ResetEvent(ioReady.get());
            operation = {};
            operation.hEvent = ioReady.get();
            const auto deadline = ready ? INFINITE : StartupTimeout;
            if (!Complete(operation, ::ReadFile(pipe.get(), buffer.get(), settings_wire::MaxMessageBytes, nullptr, &operation),
                          deadline, bytes)) return;
            json::Value message, reply;
            settings_wire::Request request;
            if (!settings_wire::Decode({buffer.get(), bytes}, message) || !settings_wire::ParseRequest(message, request)) {
                unsigned id{};
                message.GetUnsigned(L"requestId", id);
                reply = settings_wire::Error(id, L"invalidRequest", L"Malformed request or unsupported protocol version.");
            } else if (!greeted && request.method != L"Hello") {
                reply = settings_wire::Error(request.id, L"handshakeRequired", L"Send Hello before requesting settings.");
            } else {
                const auto method = request.method;
                {
                    const std::lock_guard lock(mutex);
                    pending = std::move(request);
                }
                if (!::PostMessageW(owner, requestMessage, 0, 0) || !Wait(replyReady.get(), RequestTimeout)) return;
                {
                    const std::lock_guard lock(mutex);
                    if (!response) return;
                    reply = std::move(*response);
                    response.reset();
                }
                if (reply.Find(L"result")) {
                    if (method == L"Hello") greeted = true;
                    if (method == L"Ready") ready = true;
                }
            }

            std::string frame;
            if (!settings_wire::Encode(reply, frame)) {
                unsigned id{};
                reply.GetUnsigned(L"requestId", id);
                if (!settings_wire::Encode(settings_wire::Error(id, L"responseTooLarge", L"The settings response exceeds the transport limit."), frame))
                    return;
            }
            ::ResetEvent(ioReady.get());
            operation = {};
            operation.hEvent = ioReady.get();
            if (!Complete(operation, ::WriteFile(pipe.get(), frame.data(), static_cast<DWORD>(frame.size()), nullptr, &operation),
                          RequestTimeout, bytes) || bytes != frame.size()) return;
        }
    }
};

SettingsCompanion::SettingsCompanion(HWND owner, UINT requestMessage, UINT closedMessage)
    : m_owner(owner), m_requestMessage(requestMessage), m_closedMessage(closedMessage) {}

SettingsCompanion::~SettingsCompanion() {
    if (RequestClose())
        ::WaitForSingleObject(m_session->child.get(), 1000);
}

DWORD SettingsCompanion::ChildProcessId() const noexcept {
    return m_session ? m_session->childId : 0;
}

bool SettingsCompanion::RequestClose() const {
    const auto pid = ChildProcessId();
    const HWND window = pid ? FindVisibleWindow(pid) : nullptr;
    return window && ::PostMessageW(window, WM_CLOSE, 0, 0);
}

bool SettingsCompanion::Open(std::wstring_view executable) {
    if (m_session) {
        if (const HWND window = FindVisibleWindow(m_session->childId)) {
            if (::IsIconic(window)) ::ShowWindowAsync(window, SW_RESTORE);
            ::SetForegroundWindow(window);
        }
        return true;
    }
    GUID guid{};
    if (FAILED(::CoCreateGuid(&guid))) return false;
    wchar_t instance[40]{};
    if (!::StringFromGUID2(guid, instance, ARRAYSIZE(instance))) return false;
    const auto address = L"\\\\.\\pipe\\Nskry.Settings." + std::wstring(instance);
    auto session = std::make_unique<Session>();
    session->owner = m_owner;
    session->requestMessage = m_requestMessage;
    session->closedMessage = m_closedMessage;
    session->pipe = CreatePrivatePipe(address);
    session->job.attach(::CreateJobObjectW(nullptr, nullptr));
    if (!session->pipe || !session->job || !session->stop || !session->ioReady || !session->replyReady) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!::SetInformationJobObject(session->job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return false;

    const std::wstring path(executable);
    auto command = L"\"" + path + L"\" --pipe " + address;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!::CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr,
                         &startup, &process)) return false;
    session->child.attach(process.hProcess);
    session->childId = process.dwProcessId;
    winrt::handle mainThread(process.hThread);
    if (!::AssignProcessToJobObject(session->job.get(), session->child.get()) ||
        ::ResumeThread(mainThread.get()) == DWORD(-1)) {
        ::TerminateProcess(session->child.get(), 1);
        return false;
    }
    ::AllowSetForegroundWindow(session->childId);
    try {
        session->worker = std::thread([state = session.get()] {
            try { state->Run(); } catch (...) {}
            // Closing the channel can precede normal process exit. Give the
            // child time to finish before the job cleans up a stuck process.
            const HANDLE completion[]{state->stop.get(), state->child.get()};
            ::WaitForMultipleObjects(2, completion, FALSE, 1250);
            ::PostMessageW(state->owner, state->closedMessage, 0, 0);
        });
    } catch (...) {
        return false;
    }
    m_session = std::move(session);
    return true;
}

std::optional<settings_wire::Request> SettingsCompanion::TakeRequest() {
    if (!m_session) return {};
    const std::lock_guard lock(m_session->mutex);
    auto request = std::move(m_session->pending);
    m_session->pending.reset();
    return request;
}

void SettingsCompanion::Reply(json::Value response) {
    if (!m_session) return;
    {
        const std::lock_guard lock(m_session->mutex);
        m_session->response = std::move(response);
    }
    ::SetEvent(m_session->replyReady.get());
}

bool SettingsCompanion::HandleClosed() {
    if (!m_session) return false;
    const bool failed = !m_session->ready;
    m_session.reset();
    return failed;
}

} // namespace nskry
