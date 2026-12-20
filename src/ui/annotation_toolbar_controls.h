#pragma once
#include "ui/annotation/annotation_engine.h"
#include "ui/ui_preferences.h"
#include "nskry_native_controls.h"
#include <commctrl.h>
#include <optional>

namespace nskry {
inline void BeginAnnotation(AnnotationEngine& engine, POINT point) {
    engine.OnMouseDown(point, SettingsManager::Instance().Capture().numberStyle);
}

inline UINT ConfiguredShapeConstraintKey() {
    return ShapeConstraintKey(SettingsManager::Instance().GetShortcutValue(ShapeConstraintShortcut));
}

inline bool ShapeConstraintHeld() {
    const UINT key = ConfiguredShapeConstraintKey();
    return key && ::GetKeyState(key) < 0;
}

inline bool HandleShapeConstraintKey(AnnotationEngine& engine, UINT key, bool pressed) {
    return input::NormalizeKey(key) == ConfiguredShapeConstraintKey() && engine.SetDrawingConstraint(pressed);
}

inline bool IsShapeTool(ToolType tool) {
    return tool == ToolType::Rect || tool == ToolType::Ellipse || tool == ToolType::Line;
}

inline void ToggleShapeTool(AnnotationEngine& engine) {
    if (IsShapeTool(engine.GetTool())) {
        engine.SetTool(ToolType::None);
        return;
    }
    const auto shape = SettingsManager::Instance().Interaction().defaultShape;
    engine.SetTool(shape == DefaultShape::Ellipse ? ToolType::Ellipse
        : shape == DefaultShape::Line ? ToolType::Line : ToolType::Rect);
}

inline constexpr ToolType AnnotationShapeTools[] = {ToolType::Rect, ToolType::Ellipse, ToolType::Line};

struct AnnotationWidthChoice {
    int stroke;
    int fontSize;
    const wchar_t* label;
};
inline constexpr AnnotationWidthChoice AnnotationWidths[] = {{2, 14, L"2"}, {4, 18, L"4"}, {8, 26, L"8"}};
inline constexpr COLORREF AnnotationColors[] = {
    RGB(255,59,48), RGB(255,149,0), RGB(255,204,0), RGB(52,199,89),
    RGB(0,122,255), RGB(175,82,222), RGB(240,240,245), RGB(30,30,35)
};

inline void ApplyAnnotationWidth(AnnotationEngine& engine, int width) {
    for (const auto& choice : AnnotationWidths) {
        if (choice.stroke == width) {
            engine.SetStrokeWidth(choice.stroke);
            engine.SetFontSize(choice.fontSize);
            return;
        }
    }
}

inline void ToggleAnnotationTool(AnnotationEngine& engine, ToolType tool) {
    engine.SetTool(engine.GetTool() == tool ? ToolType::None : tool);
}

inline const wchar_t* AnnotationShapeLabel(ToolType shape) {
    switch (shape) {
    case ToolType::Ellipse: return UiText(L"Ellipse", L"椭圆");
    case ToolType::Line: return UiText(L"Line", L"直线");
    default: return UiText(L"Rectangle", L"矩形");
    }
}

inline constexpr int kMosaicSliderWidth = 168;
inline const wchar_t* MosaicStrengthLabel() { return UiText(L"Strength", L"强度"); }

class MosaicStrengthSlider {
public:
    void Update(HWND surface, HWND keyboardOwner, const RECT& bounds, UINT dpi, const AnnotationEngine& engine) {
        if (!m_control) {
            INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
            ::InitCommonControlsEx(&controls);
            m_control = ::CreateWindowExW(0, TRACKBAR_CLASSW, nullptr,
                WS_CHILD | WS_TABSTOP | TBS_NOTICKS | TBS_TOOLTIPS | TBS_TRANSPARENTBKGND,
                0, 0, 0, 0, surface, nullptr, ::GetModuleHandleW(nullptr), nullptr);
            if (!m_control) return;
            native_controls::StyleField(m_control, DesktopUiPreferences().theme, DesktopHighContrast(), true);
            ::SetWindowSubclass(m_control, KeyRelay, 1, reinterpret_cast<DWORD_PTR>(keyboardOwner));
            ::SendMessageW(m_control, TBM_SETRANGE, FALSE,
                MAKELPARAM(AnnotationEngine::MinMosaicBlockSize, AnnotationEngine::MaxMosaicBlockSize));
        }
        ::SetWindowTextW(m_control, UiText(L"Mosaic strength", L"马赛克强度"));
        ::SendMessageW(m_control, TBM_SETPOS, TRUE, engine.GetMosaicBlockSize());
        const int left = (std::min)(bounds.left + ::MulDiv(58, dpi, 96), bounds.right);
        ::SetWindowPos(m_control, HWND_TOP, left, bounds.top, bounds.right - left,
                       bounds.bottom - bounds.top, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }

    bool Read(LPARAM source, AnnotationEngine& engine) const {
        if (!m_control || reinterpret_cast<HWND>(source) != m_control) return false;
        engine.SetMosaicBlockSize(static_cast<int>(::SendMessageW(m_control, TBM_GETPOS, 0, 0)));
        return true;
    }

    void Hide() { if (m_control) ::ShowWindow(m_control, SW_HIDE); }
    void Focus() { if (m_control) ::SetFocus(m_control); }

    static void DrawLabel(HDC dc, RECT bounds, UINT dpi, COLORREF color) {
        bounds.left += ::MulDiv(5, dpi, 96);
        bounds.right = (std::min)(bounds.right, bounds.left + ::MulDiv(53, dpi, 96));
        ::SetTextColor(dc, color);
        ::DrawTextW(dc, MosaicStrengthLabel(), -1, &bounds, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }

private:
    static LRESULT CALLBACK KeyRelay(HWND control, UINT message, WPARAM key, LPARAM data, UINT_PTR id, DWORD_PTR owner) {
        if (message == WM_KEYDOWN && (key == VK_TAB || key == VK_ESCAPE)) {
            const auto window = reinterpret_cast<HWND>(owner);
            ::SetFocus(window);
            ::SendMessageW(window, message, key, data);
            return 0;
        }
        if (message == WM_NCDESTROY) ::RemoveWindowSubclass(control, KeyRelay, id);
        return ::DefSubclassProc(control, message, key, data);
    }

    HWND m_control{};
};
} // namespace nskry
