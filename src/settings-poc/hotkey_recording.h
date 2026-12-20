#pragma once

#include "nskry_input.h"
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <functional>
#include <memory>
#include <optional>

namespace nskry::settings_poc {

class HotkeyRecording : public std::enable_shared_from_this<HotkeyRecording> {
public:
    using BeginCapture = std::function<bool()>;
    using EndCapture = std::function<void()>;
    using SetStatus = std::function<void(const wchar_t*)>;

    HotkeyRecording(BeginCapture begin, EndCapture end, SetStatus status);
    bool Active() const { return m_capture.has_value(); }
    void Bind(const winrt::Microsoft::UI::Xaml::Controls::Button& button,
              const winrt::Microsoft::UI::Xaml::Controls::TextBox& edit, input::Kind kind, bool chinese, bool showValue = false);
    void BindWheel(const winrt::Microsoft::UI::Xaml::Controls::StackPanel& panel);
    void BeginCompleted(bool accepted);
    void Stop();

private:
    struct Capture {
        winrt::Microsoft::UI::Xaml::Controls::Button button;
        winrt::Microsoft::UI::Xaml::Controls::TextBox edit;
        input::Kind kind;
        bool chinese;
        input::Recorder keys;
        bool showValue{};
        bool ready{};
    };

    void Save(const std::wstring& text);
    void Clear();

    BeginCapture m_begin;
    EndCapture m_end;
    SetStatus m_status;
    std::optional<Capture> m_capture;
};

} // namespace nskry::settings_poc
