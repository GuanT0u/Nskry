#include <windows.h>
#undef GetCurrentTime
#include "hotkey_recording.h"
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.System.h>
#include <winrt/Microsoft.UI.Input.h>

namespace nskry::settings_poc {
namespace {
using namespace winrt::Microsoft::UI::Xaml;
using namespace Controls;

void SetCaption(const Button& button, const wchar_t* text) {
    button.Content().as<TextBlock>().Text(text);
    Automation::AutomationProperties::SetName(button, text);
}
} // namespace

HotkeyRecording::HotkeyRecording(BeginCapture begin, EndCapture end, SetStatus status)
    : m_begin(std::move(begin)), m_end(std::move(end)), m_status(std::move(status)) {}

void HotkeyRecording::Bind(const Button& button, const TextBox& edit, input::Kind kind, bool chinese, bool showValue) {
    const auto weak = weak_from_this();
    button.Click([weak, edit, kind, chinese, showValue](const auto& sender, const auto&) {
        const auto self = weak.lock();
        if (!self) return;
        if (self->Active()) { self->Stop(); return; }
        if (!self->m_begin()) return;
        auto control = sender.template as<Button>();
        control.Focus(FocusState::Programmatic);
        self->m_capture.emplace(Capture{control, edit, kind, chinese, {}, showValue});
        SetCaption(control, chinese ? L"取消录制" : L"Cancel recording");
    });
    button.LostFocus([weak](const auto& sender, const auto&) {
        if (const auto self = weak.lock(); self && self->m_capture && self->m_capture->button == sender.template try_as<Button>())
            self->Stop();
    });
    button.PreviewKeyDown([weak](const auto& sender, const Input::KeyRoutedEventArgs& args) {
        if (const auto self = weak.lock(); self && self->m_capture && self->m_capture->button == sender.template try_as<Button>()) {
            args.Handled(true);
            if (self->m_capture->ready) self->m_capture->keys.Down(static_cast<UINT>(args.OriginalKey()));
        }
    });
    button.PreviewKeyUp([weak](const auto& sender, const Input::KeyRoutedEventArgs& args) {
        if (const auto self = weak.lock(); self && self->m_capture && self->m_capture->button == sender.template try_as<Button>()) {
            args.Handled(true);
            auto& capture = *self->m_capture;
            if (!capture.ready) return;
            const auto key = static_cast<UINT>(args.OriginalKey());
            // WinUI can route a system key's release without its press when Alt is held.
            if (!input::Modifier(input::NormalizeKey(key))) capture.keys.Down(key);
            if (!capture.keys.Up(key)) return;
            if (capture.kind == input::Kind::Wheel) capture.keys.Reset();
            else self->Save(capture.keys.Text());
        }
    });
}

void HotkeyRecording::BindWheel(const StackPanel& panel) {
    panel.PointerWheelChanged([weak = weak_from_this()](const auto&, const Input::PointerRoutedEventArgs& args) {
        const auto self = weak.lock();
        if (!self || !self->m_capture || !self->m_capture->ready || self->m_capture->kind != input::Kind::Wheel)
            return;
        args.Handled(true);
        std::vector<UINT> modifiers;
        const auto state = input::CurrentModifiers();
        for (const auto key : {UINT(VK_CONTROL), UINT(VK_MENU), UINT(VK_SHIFT), UINT(VK_LWIN)})
            if (state & input::Modifier(key)) modifiers.push_back(key);
        self->Save(input::Format(modifiers, true));
    });
}

void HotkeyRecording::BeginCompleted(bool accepted) {
    if (!accepted) { Clear(); return; }
    if (!m_capture || m_capture->button.FocusState() == FocusState::Unfocused) {
        // Losing focus before the reply still leaves an accepted host lease to end.
        Clear();
        m_end();
        return;
    }
    m_capture->ready = true;
    const bool chinese = m_capture->chinese;
    if (m_capture->kind == input::Kind::Wheel)
        m_status(chinese ? L"滚动以录制。需要修饰键时请按住再滚动。" : L"Scroll to record. Hold any modifiers you want to include.");
    else
        m_status(chinese ? L"按下组合键，然后松开所有按键。" : L"Press a shortcut, then release all keys.");
}

void HotkeyRecording::Save(const std::wstring& text) {
    input::Chord chord;
    if (input::Parse(text, m_capture->kind, chord)) {
        m_capture->edit.Text(text);
        Stop();
    } else {
        m_capture->keys.Reset();
        m_status(m_capture->chinese ? L"快捷键无效，请重试或取消录制。" : L"Invalid shortcut. Try again or cancel recording.");
    }
}

void HotkeyRecording::Clear() {
    if (!m_capture) return;
    auto previous = std::exchange(m_capture, std::nullopt);
    if (previous->showValue) {
        const auto value = previous->edit.Text();
        SetCaption(previous->button, value.empty() ? (previous->chinese ? L"未设置" : L"Not set") : value.c_str());
    } else SetCaption(previous->button, previous->chinese ? L"录制" : L"Record");
    m_status(L"");
}

void HotkeyRecording::Stop() {
    const bool ready = m_capture && m_capture->ready;
    Clear();
    if (ready) m_end();
}

} // namespace nskry::settings_poc
