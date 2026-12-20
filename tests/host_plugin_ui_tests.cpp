#include <dwmapi.h>
#include <oleacc.h>
#include <windows.h>
#include <commctrl.h>
#include "ui/settings/settings_window.h"
#include "ui/settings/capture_fields.h"
#include "ui/floating_actions.h"
#include "ui/resources/resource.h"
#include "ui/long_image_crop_window.h"
#include "editor_cut_benchmark.h"
#include "editor_review_probes.h"
#include "ui/image_action.h"
#include "ui/selection_window.h"
#include "ui/selection_aspect.h"
#include "nskry_native_controls.h"
#include "ui/snap_backdrop.h"
#include "interop/window_enumerator.h"
#include "core/screenshot_filename.h"
#include "ui/pin_window.h"
#include "ui/window_visual_style.h"
#include "ui/toolbar_layout.h"
#include "ui/plugin_toolbar_icon.h"
#include "core/monitor_visibility_controller.h"
#include "ui/interaction_visuals.h"
#include "core/json.h"
#include <filesystem>
#include <chrono>
#include <iostream>
#include <fstream>
#include <condition_variable>

namespace nskry {
bool SaveSettingsPreview(HWND dialog, const std::filesystem::path& screenshot) {
    bool ok = true;
    ::RedrawWindow(dialog, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    ::DwmFlush();
    RECT area{};
    ::GetWindowRect(dialog, &area);
    const auto screen = ::GetDC(nullptr);
    const auto dc = ::CreateCompatibleDC(screen);
    const auto bitmap = ::CreateCompatibleBitmap(screen, area.right - area.left, area.bottom - area.top);
    const auto old = bitmap ? ::SelectObject(dc, bitmap) : nullptr;
    const bool painted = old && old != HGDI_ERROR && ::PrintWindow(dialog, dc, 0);
    if (painted) {
        ::SelectObject(dc, old);
        const CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
        Gdiplus::Bitmap image(bitmap, nullptr);
        ok &= image.Save(screenshot.c_str(), &png, nullptr) == Gdiplus::Ok;
    } else ok = false;
    if (bitmap) ::DeleteObject(bitmap);
    if (dc) ::DeleteDC(dc);
    ::ReleaseDC(nullptr, screen);
    return ok;
}

bool VerifyFloatingActionLayout() {
    const auto module = ::GetModuleHandleW(nullptr);
    const HWND parent = ::CreateWindowExW(0, L"STATIC", L"Floating layout", WS_POPUP, 0, 0, 84, 60,
                                          nullptr, nullptr, module, nullptr);
    if (!parent) return false;
    HWND buttons[4]{};
    for (auto& button : buttons)
        button = ::CreateWindowExW(0, L"BUTTON", nullptr, WS_CHILD, 0, 0, 0, 0, parent, nullptr, module, nullptr);
    FloatingPreviewButtons previews;
    const auto compact = LayoutFloatingActions(parent, buttons, false, previews);
    ::SetWindowPos(parent, nullptr, 0, 0, 320, 96, SWP_NOZORDER | SWP_NOACTIVATE);
    const auto full = LayoutFloatingActions(parent, buttons, false, previews);
    ::DestroyWindow(parent);
    return compact == FloatingActionLayout::Overflow && full == FloatingActionLayout::Full;
}

struct InputPageTestAccess {
    static bool Verify() {
        HWND parent=CreateWindowExW(0,L"STATIC",L"input UI test",WS_POPUP,0,0,660,400,nullptr,nullptr,nullptr,nullptr);
        bool suspended=false;int transitions=0;bool ok=true;
        {
            auto definitions=CoreShortcuts();
            AddBuiltinCapturePlaceholders(definitions);
            definitions.push_back({L"plugin.org.test.launch",L"Third party test",L"",L"org.test",L"A third-party plugin",input::Kind::Global,false,true});
            InputPage page(parent,definitions,[&](bool state){suspended=state;++transitions;});
            SetWindowPos(page.Hwnd(),nullptr,0,0,630,280,SWP_NOZORDER);page.Load({});
            auto& row=page.m_rows[0];
            ok &= row.display && !(GetWindowLongPtrW(row.edit,GWL_STYLE)&WS_VISIBLE);
            page.BeginRecord(0);SendMessageW(page.Hwnd(),WM_KEYDOWN,VK_CONTROL,0);SendMessageW(page.Hwnd(),WM_SYSKEYDOWN,VK_MENU,0);
            SendMessageW(page.Hwnd(),WM_KEYDOWN,'A',0);SendMessageW(page.Hwnd(),WM_KEYUP,'A',0);
            ok &= suspended && page.m_recording==0;
            SendMessageW(page.Hwnd(),WM_KEYUP,VK_CONTROL,0);SendMessageW(page.Hwnd(),WM_SYSKEYUP,VK_MENU,0);
            UserSettings settings;page.Store(settings);
            ok &= !suspended && transitions==2 && settings.captureShortcut==L"Ctrl+Alt+A";
            SendMessageW(page.Hwnd(),WM_COMMAND,MAKEWPARAM(10001,BN_CLICKED),LPARAM(row.type));
            SetWindowTextW(row.edit,L"Ctrl+Alt+B");page.Store(settings);ok &= settings.captureShortcut==L"Ctrl+Alt+B";
            SendMessageW(page.Hwnd(),WM_COMMAND,MAKEWPARAM(10002,BN_CLICKED),LPARAM(row.remove));
            page.Store(settings);ok &= settings.captureShortcut.empty();
            page.BeginRecord(0);SendMessageW(page.Hwnd(),WM_KEYDOWN,'X',0);SendMessageW(page.Hwnd(),WM_KILLFOCUS,0,0);
            page.Store(settings);ok &= !suspended && settings.captureShortcut.empty();
            page.Filter(L"third party test");
            ok &= !page.m_rows.front().display && page.m_rows.back().display;
            page.Filter(L"ctrl+z");
            ok &= page.m_height > 4 && !page.m_rows.back().display;
            page.Filter(L"nothing matches");
            ok &= page.m_height == 4;
            page.Filter(L"");
            page.Jump(L"plugin.org.test.launch");
            size_t controls=0;for(auto& r:page.m_rows)if(r.display)++controls;
            ok &= controls<10 && page.m_flashRow>=0;
            for(int i=0;i<4;++i)SendMessageW(page.Hwnd(),WM_TIMER,1,0);
            ok &= page.m_flashRow==-1;
            page.Store(settings);ok &= settings.captureShortcut.empty(); // Scroll must retain earlier edits.
        }
        {
            std::vector<ShortcutDefinition> many;
            for (size_t i=0;i<=5001;++i)
                many.push_back({L"core.test."+std::to_wstring(i),L"Catalog row",L"Ctrl+C"});
            InputPage page(parent,std::move(many),nullptr);
            SetWindowPos(page.Hwnd(),nullptr,0,0,630,280,SWP_NOZORDER);
            page.Jump(L"core.test.5001");
            auto& row=page.m_rows[5001];
            SendMessageW(page.Hwnd(),WM_COMMAND,MAKEWPARAM(10001,BN_CLICKED),LPARAM(row.type));
            SetWindowTextW(row.edit,L"Shift+F24");
            UserSettings settings;page.Store(settings);
            ok &= settings.shortcuts[L"core.test.5001"]==L"Shift+F24" &&
                settings.shortcuts[L"core.test.0"]==L"Ctrl+C";
            ShowWindow(row.display,SW_HIDE);page.Load(settings);
            ok &= (GetWindowLongPtrW(row.display,GWL_STYLE)&WS_VISIBLE)!=0;
        }
        DestroyWindow(parent);return ok;
    }
};
struct MonitorControllerTestAccess {
    static bool Verify() {
        HWND source = CreateWindowExW(0,L"STATIC",L"source",WS_POPUP,0,0,100,100,nullptr,nullptr,nullptr,nullptr);
        HWND pip = CreateWindowExW(0,L"STATIC",L"pip",WS_POPUP,-20000,-20000,100,100,nullptr,nullptr,nullptr,nullptr);
        bool protectedInteraction = false, hidden = false, paused = false, released = false;
        int closeReports = 0;
        HWND foreground = source;
        bool ok = true;
        {
            MonitorVisibilityController controller(source, pip, [&] { return protectedInteraction; },
                [&](bool h, bool p, bool r) { hidden = h; paused = p; released = r; }, [&] { ++closeReports; },
                [&] { return foreground; });
            controller.SetGlobal(true); controller.Evaluate();
            ok &= !hidden && !paused;
            foreground = pip; controller.Evaluate();
            foreground = source; controller.Evaluate();
            ok &= hidden && paused;
            SendMessageW(controller.m_hwnd, WM_TIMER, 1, 0);
            ok &= controller.EventsAvailable() ? released : !released;
            foreground = pip; controller.Evaluate(); ok &= !hidden && !paused && !released;
            foreground = source; protectedInteraction = true; controller.Evaluate(); ok &= !hidden;
            protectedInteraction = false; controller.Evaluate(); ok &= hidden;
            controller.SetOverride(MonitorHideOverride::Disabled); controller.Evaluate();
            ok &= !hidden && !paused && !controller.EventsAvailable();
            ShowWindow(pip, SW_SHOWMINNOACTIVE);
            controller.Evaluate();
            ok &= !hidden && paused && !released;
            SendMessageW(controller.m_hwnd, WM_TIMER, 1, 0);
            ok &= controller.m_destroyHook ? released : !released;
            ShowWindow(pip, SW_SHOWNOACTIVATE);
            controller.Evaluate();
            ok &= !IsIconic(pip) && !hidden && !paused && !released;
            controller.SetOverride(MonitorHideOverride::Enabled); controller.Evaluate(); ok &= hidden;
            DestroyWindow(source); controller.Evaluate(); controller.Evaluate(); ok &= closeReports == 1;
        }
        DestroyWindow(pip); return ok;
    }
};
struct ImageEditorTestAccess {
    static bool DrawRectangle(LongImageCropWindow& editor) {
        const auto window = editor.Hwnd();
        const auto image = editor.ImageRect();
        const auto at = [&](int x, int y) {
            return MAKELPARAM(image.left + MulDiv(image.right - image.left, x, 100),
                              image.top + MulDiv(image.bottom - image.top, y, 100));
        };
        SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, at(5, 6));
        SendMessageW(window, WM_MOUSEMOVE, MK_LBUTTON, at(94, 31));
        SendMessageW(window, WM_LBUTTONUP, 0, at(94, 31));
        const auto& engine = editor.m_annotations.Engine();
        return IsWindowVisible(window) && engine.GetTool() == ToolType::Rect && engine.CanUndo();
    }

    static bool PreviewNumbers(LongImageCropWindow& editor) {
        const auto window = editor.Hwnd();
        SendDlgItemMessageW(window, 22, BM_CLICK, 0, 0);
        SendDlgItemMessageW(window, 105, BM_CLICK, 0, 0);
        const auto image = editor.ImageRect();
        const auto click = [&](int i) {
            const auto pt = MAKELPARAM(image.left + MulDiv(image.right - image.left, 20 + 20*(i%4), 100),
                                      image.top + MulDiv(image.bottom - image.top, 13 + 6*(i/4), 100));
            SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, pt);
            SendMessageW(window, WM_LBUTTONUP, 0, pt);
        };
        auto& engine = editor.m_annotations.Engine();
        if (engine.GetTool() != ToolType::Number) return false;
        for (int i = 0; i < 12; ++i) click(i);
        click(1);
        if (!engine.HasSelection()) return false;
        SendMessageW(window, WM_KEYDOWN, VK_DELETE, 0);
        return !engine.HasSelection() && engine.CanUndo();
    }

    static bool PreviewDraft(LongImageCropWindow& editor) {
        const auto window = editor.Hwnd();
        const auto image = editor.ImageRect();
        SendDlgItemMessageW(window, 17, BM_CLICK, 0, 0);
        SendDlgItemMessageW(window, 102, BM_CLICK, 0, 0);
        const auto enter = [&](int dy, const wchar_t* text) {
            SendMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(image.left + 24, image.top + dy));
            if (!editor.m_edit) return false;
            for (auto ch : std::wstring_view(text)) SendMessageW(editor.m_edit, WM_CHAR, ch, 1);
            return editor.m_draft && editor.m_draft->shape.text == text &&
                   editor.m_draft->last == std::wstring_view(text).size();
        };
        if (!enter(90, L"Nscry 124")) return false;
        SetFocus(window);
        return enter(118, L"Nscry 12");
    }

    static bool VerifyStripHistory() {
        EditorAnnotations edits(150, 120);
        auto& engine = edits.Engine();
        const auto render = [&] { return engine.RenderOverlayRgba(nullptr, 0, 0, 150, 120); };
        const auto step = [&](bool redo) { return edits.History(redo) == EditorAnnotations::Change::Cut; };
        engine.SetTool(ToolType::Pen);
        engine.OnMouseDown({3, 2});
        for (int i = 0; i < 110; ++i) engine.OnMouseMove({i, 110 - i});
        engine.OnMouseUp({132,111});
        engine.SetTool(ToolType::Arrow);
        engine.OnMouseDown({125, 84});
        engine.OnMouseUp({12, 6});
        engine.SetTool(ToolType::Rect);
        for (LONG x : {30, 34, 87}) {
            engine.OnMouseDown({x, 15});
            engine.OnMouseUp({x + 4, 48});
        }
        engine.CommitText({25, 17}, {}, L"Text");
        const auto original = render();
        for (int i = 0; i < 6; ++i)
            if (!edits.Cut(true, 25, 29, edits.Model().Crop())) return false;
        const auto repeated = render();
        for (int pass = 0; pass < 3; ++pass) {
            const bool redo = pass == 1;
            for (int i = 0; i < 6; ++i) if (!step(redo)) return false;
            if (render() != (redo ? repeated : original)) return false;
        }
        if (!edits.Cut(true, 40, 30, edits.Model().Crop())) return false;
        const auto first = render();
        if (!edits.Cut(false, 20, 29, edits.Model().Crop())) return false;
        const auto second = render();
        if (!step(false) || render() != first || !step(false) || render() != original ||
            !step(true) || render() != first || !step(true) || render() != second) return false;
        auto clone = engine.Clone();
        if (!clone.Undo() || clone.RenderOverlayRgba(nullptr, 0, 0, 150, 120) != first) return false;
        if (!step(false) || !edits.Cut(false, 70, 75, edits.Model().Crop())) return false;
        if (!(!engine.CanRedo() && step(false) && render() == first && step(false) && render() == original))
            return false;

        // Verify boundary points (first-1, first, first+1, last-1, last, last+1), batch multi-shape removal
        // z-order, pure translation of pre-scaled text/reversed arrows, and transactional failure/OOM safety.
        {
            EditorAnnotations batch(200, 160);
            auto& eng = batch.Engine();
            const auto snap = [&] { return eng.RenderOverlayRgba(nullptr, 0, 0, 200, 160); };
            eng.SetTool(ToolType::Pen);
            eng.OnMouseDown({10, 20});
            for (LONG x : {39, 40, 41, 79, 80, 81, 140}) eng.OnMouseMove({x, 20 + (x % 17)});
            eng.OnMouseUp({165, 95});
            // Interleave shapes before seam, completely inside [40, 80], crossing seam, and after seam.
            const COLORREF palette[]{RGB(220, 40, 40), RGB(40, 180, 60), RGB(40, 90, 230), RGB(210, 150, 20)};
            eng.SetFilled(true);
            for (int k = 0; k < 8; ++k) {
                eng.SetColor(palette[k % 4]);
                eng.SetTool(ToolType::Rect);
                const LONG left = (k % 2 == 0) ? (40 + k * 4) : (10 + k * 20);
                const LONG right = (k % 2 == 0) ? (left + 12) : (left + 18);
                eng.OnMouseDown({left, 30 + k * 6});
                eng.OnMouseUp({right, 62 + k * 6});
            }
            eng.SetFilled(false);
            eng.SetTool(ToolType::Arrow);
            eng.OnMouseDown({175, 110});
            eng.OnMouseUp({115, 70});
            eng.CommitText({110, 24}, {}, L"ScaledAfterSeam");
            eng.SetTool(ToolType::None);
            if (!eng.SelectTextAt({114, 28}, 3)) return false;
            const auto textBounds = TextShape({110, 24}, L"ScaledAfterSeam", eng.GetColor(), eng.GetFontSize()).Bounds();
            if (!eng.BeginPointerEdit({textBounds.right, textBounds.bottom}, 4)) return false;
            eng.OnMouseMove({textBounds.right + 28, textBounds.bottom + 10});
            eng.OnMouseUp({textBounds.right + 28, textBounds.bottom + 10});

            const auto preBatch = snap();
            // Wide reverse cut [80, 40] removes multiple interior rectangles, collapses seam pen points,
            // and translates pre-scaled text + reversed arrow without losing scale or arrow direction.
            if (!batch.Cut(true, 80, 40, batch.Model().Crop())) return false;
            const auto postBatch = snap();
            if (postBatch == preBatch || batch.Model().Width() != 160) return false;
            if (batch.History(false) != EditorAnnotations::Change::Cut || snap() != preBatch || batch.Model().Width() != 200)
                return false;

            // Rejected cut while a redo branch exists must leave crop and redo stack untouched.
            if (batch.Cut(true, 50, 50, {5, 5, 180, 140}) ||
                batch.Cut(true, -5, 20, {5, 5, 180, 140}))
                return false;
            const auto preservedCrop = batch.Model().Crop();
            if (preservedCrop.left != 0 || preservedCrop.right != 200) return false;
            if (batch.History(true) != EditorAnnotations::Change::Cut || snap() != postBatch || batch.Model().Width() != 160)
                return false;

            // Allocation exception during Transform::Prepare must preserve selection, shapes, and redo branch.
            if (batch.History(false) != EditorAnnotations::Change::Cut || snap() != preBatch) return false;
            if (!eng.SelectTextAt({114, 28}, 4) || !eng.HasSelection() || !eng.CanRedo()) return false;
            struct ThrowingTransform final : AnnotationEngine::Transform {
                std::unique_ptr<Transform> Clone() const override { return std::make_unique<ThrowingTransform>(); }
                void Prepare(const AnnotationEngine::Shapes&) override { throw std::bad_alloc{}; }
                void Apply(AnnotationEngine::Shapes&, bool) override {}
            };
            bool threw = false;
            try { eng.ApplyTransform(std::make_unique<ThrowingTransform>()); }
            catch (const std::bad_alloc&) { threw = true; }
            if (!threw || !eng.HasSelection() || !eng.CanRedo() || snap() != preBatch) return false;
            if (batch.History(true) != EditorAnnotations::Change::Cut || snap() != postBatch) return false;
        }
        return true;
    }

    static bool VerifyAnnotations(LongImageCropWindow& editor) {
        const auto check = [](bool ok, const char* label) {
            if (!ok) std::cerr << "FAILED: " << label << '\n';
            return ok;
        };
        const auto hwnd = editor.Hwnd();
        const auto click = [&](int id) { SendDlgItemMessageW(hwnd, id, BM_CLICK, 0, 0); };
        const auto at = [&](int x, int y) {
            const auto image = editor.ImageRect();
            return MAKELPARAM(image.left + MulDiv(x, image.right - image.left, editor.m_width),
                              image.top + MulDiv(y, image.bottom - image.top, editor.m_height));
        };
        const auto sample = [&](int x, int y) {
            const auto bitmap = editor.CreateCroppedBitmap();
            HDC dc = CreateCompatibleDC(nullptr);
            const auto old = SelectObject(dc, bitmap);
            const COLORREF pixel = GetPixel(dc, x, y);
            SelectObject(dc, old);
            DeleteDC(dc);
            DeleteObject(bitmap);
            return pixel;
        };
        click(15);
        click(104); // 4 px
        click(110); // blue
        const auto color = editor.m_annotations.Engine().GetColor();
        click(3); // zoom in
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at(34, 24));
        SendMessageW(hwnd, WM_MOUSEMOVE, MK_LBUTTON, at(80, 55));
        SendMessageW(hwnd, WM_LBUTTONUP, 0, at(80, 55));
        bool ok = check(IsWindowVisible(hwnd) && sample(50, 24) == color, "zoomed drawing exports in source coordinates");
        click(4);
        editor.m_cropLeft = 5;
        editor.m_cropTop = 3;
        ok &= check(sample(45, 21) == color, "crop origin translates ink");
        editor.m_cropLeft = editor.m_cropTop = 0;
        click(8);
        editor.m_hasCut = true; editor.m_cutFirst = 10; editor.m_cutSecond = 20;
        click(10);
        ok &= check(editor.m_height == 70 && sample(50, 14) == color, "row cut moves existing ink");
        click(9);
        editor.m_hasCut = true; editor.m_cutFirst = 12; editor.m_cutSecond = 22;
        click(10);
        ok &= check(editor.m_width == 110 && sample(24, 30) == color, "column cut moves existing ink");
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at(24, 30));
        SendMessageW(hwnd, WM_LBUTTONUP, 0, at(32, 30));
        ok &= check(editor.m_annotations.Engine().HasSelection() && sample(32, 30) == color &&
                    sample(24, 30) != color, "move pre-cut rectangle with crop tool active");
        click(12);
        ok &= check(sample(24, 30) == color && editor.m_width == 110, "undo move independently of cut");
        click(18);
        auto& mosaic = editor.m_annotations.Engine();
        const auto expectedSample = sample(15, 13);
        mosaic.OnMouseDown({9, 7});
        mosaic.OnMouseUp({33, 31});
        ok &= check(sample(11, 9) == expectedSample && sample(17, 16) == expectedSample,
                    "mosaic spanning both seams samples the surviving source pixel");
        click(12); // mosaic
        click(12); click(12); click(12);
        ok &= check(editor.m_height == 80 && editor.m_width == 120 && sample(50, 24) != color,
                     "undo two cuts and then the drawing");
        click(13); click(13); click(13);
        ok &= check(editor.m_width == 110 && sample(24, 30) == color, "redo drawing and both cuts");
        click(12); click(12);
        click(17);
        SendMessageW(hwnd, WM_LBUTTONDOWN, 0, at(13, 12));
        if (!editor.m_edit) return false;
        SetWindowTextW(editor.m_edit, L"Nscry");
        ok &= check(editor.m_draft && editor.m_draft->shape.text == L"Nscry", "typed text reaches canvas before commit");
        SetFocus(hwnd);
        click(14);
        SendMessageW(hwnd, WM_LBUTTONDBLCLK, 0, at(17, 18));
        wchar_t initial[16]{};
        if (!editor.m_edit || !GetWindowTextW(editor.m_edit, initial, 16) || std::wstring_view(initial) != L"Nscry")
            return false;
        SetWindowTextW(editor.m_edit, L"Edited");
        SetFocus(hwnd);
        auto text = editor.m_annotations.Engine().SelectTextAt({17, 18}, 2);
        ok &= check(text && text->text == L"Edited", "double click edits text inline");
        SendMessageW(hwnd, WM_KEYDOWN, VK_DELETE, 0);
        ok &= check(!editor.m_annotations.Engine().SelectTextAt({17,18}, 2), "delete selected text");
        click(13);
        ok &= check(editor.m_height == 80 && editor.m_width == 120, "new edits discard undone cuts");
        click(14);
        click(19);
        ok &= check(editor.m_annotations.Engine().ShadowEnabled(), "arm one shadow from toolbar");
        click(15);
        SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at(86, 25));
        SendMessageW(hwnd, WM_LBUTTONUP, 0, at(104, 58));
        ok &= check(!editor.m_annotations.Engine().ShadowEnabled(), "shadow consumed after one mark");
        click(14);
        const auto select = [&](int x, int y) {
            SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, at(x,y));
            SendMessageW(hwnd, WM_LBUTTONUP, 0, at(x,y));
            auto& engine = editor.m_annotations.Engine();
            return engine.HasSelection() && engine.ShadowEnabled();
        };
        ok &= check(select(86, 39) && !select(34, 35), "shadow only applied to the new mark");
        const auto render = [&] {
            return editor.m_annotations.Engine().RenderOverlayRgba(nullptr, 0, 0, 120, 80);
        };
        const auto before = render();
        click(20);
        ok &= check(select(34, 35) && select(86, 39) && render() != before,
                    "apply all shadows updates existing unshaded marks");
        click(12);
        ok &= check(!select(34, 35) && select(86, 39) && render() == before, "one undo preserves pre-existing shadows");
        click(21);
        const auto cleared = render();
        ok &= check(!select(34, 35) && !select(86, 39) && cleared != before, "clear all shadows in mixed state");
        click(21); // A no-op must not consume an undo step.
        click(12);
        ok &= check(render() == before && !select(34, 35) && select(86, 39), "undo only restores affected shadows");
        click(13);
        ok &= check(render() == cleared, "redo bulk shadow removal");
        click(12);
        select(86, 39);
        click(19);
        ok &= check(!select(86, 39), "toggle selected shadow off");
        return ok;
    }

    static EditorAnnotations& Annotations(LongImageCropWindow& w) { return w.m_annotations; }
    static void PrepareCut(LongImageCropWindow& w, int mode, int a, int b) {
        w.SetCutMode(mode); w.m_hasCut = true; w.m_cutFirst = a; w.m_cutSecond = b;
    }
    static void CallConfirmCut(LongImageCropWindow& w) { w.ConfirmCut(); }
    static RECT CallImageRect(LongImageCropWindow& w) { return w.ImageRect(); }
    static void CallZoomAt(LongImageCropWindow& w, POINT p, int d) { w.ZoomAt(p, d); }
    static void SetViewport(LongImageCropWindow& w, double zoom, double leftX, double topY) {
        w.m_zoom = zoom; w.m_viewLeftX = leftX; w.m_viewTopY = topY;
    }
    static void StepPan(LongImageCropWindow& w, double dx, double dy) {
        w.m_viewLeftX += dx; w.m_viewTopY += dy;
    }
    static void CallHistory(LongImageCropWindow& w, bool redo) { w.History(redo); }
    static HBITMAP CallCreateRegion(LongImageCropWindow& w, RECT r) { return w.CreateRegionBitmap(r); }
    static HBITMAP CallCreateCropped(LongImageCropWindow& w) { return w.CreateCroppedBitmap(); }
    static int MeasureUi() { return RunEditorUiBenchmark<ImageEditorTestAccess>(); }

    static bool Verify(LongImageCropWindow& window) {
        if (!window.m_annotations.Cut(false, 10, 20, {0, 0, 120, 80}) ||
            !window.m_annotations.Cut(true, 30, 40, {0, 0, 120, 70})) return false;
        window.SyncModel();
        HBITMAP result = window.CreateCroppedBitmap();
        if (!result) return false;
        BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = 110; info.bmiHeader.biHeight = -70;
        info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
        std::vector<unsigned long> output(110 * 70);
        HDC dc = CreateCompatibleDC(nullptr);
        bool ok = GetDIBits(dc, result, 0, 70, output.data(), &info, DIB_RGB_COLORS) == 70;
        DeleteDC(dc); DeleteObject(result);
        for (int y = 0; y < 70; ++y) for (int x = 0; x < 110; ++x) {
            const unsigned expected = (y < 10 ? y : y + 10) * 120 + (x < 30 ? x : x + 10);
            ok &= (output[y * 110 + x] & 0xffffffUL) == expected;
        }
        if (window.m_annotations.History(false) != EditorAnnotations::Change::Cut ||
            window.m_annotations.History(false) != EditorAnnotations::Change::Cut) return false;
        window.SyncModel(); window.SetCutMode(1); window.m_hasCut = true; window.SetCutMode(0);
        return ok && window.m_width == 120 && window.m_height == 80 && !window.m_hasCut;
    }
};
struct SettingsWindowTestAccess {
    static bool VerifyPluginRestart() {
        int restarts = 0;
        SettingsWindowServices services;
        services.restartApp = [&]() -> DWORD { ++restarts; return ERROR_SUCCESS; };
        SettingsWindow window(std::move(services), {});

        const auto hook = ::SetWindowsHookExW(WH_CBT, DialogHook, nullptr, ::GetCurrentThreadId());
        if (!hook) return false;
        choice = IDCANCEL;
        sawButtons = false;
        window.OfferPluginRestart(false);
        const bool deferred = sawButtons && restarts == 0;
        choice = IDYES;
        sawButtons = false;
        window.OfferPluginRestart(true);
        ::UnhookWindowsHookEx(hook);
        return deferred && sawButtons && restarts == 1;
    }

private:
    static inline int choice = IDCANCEL;
    static inline bool sawButtons = false;
    static LRESULT CALLBACK DialogHook(int code, WPARAM wp, LPARAM lp) {
        if (code == HCBT_ACTIVATE) {
            const auto dialog = reinterpret_cast<HWND>(wp);
            if (::GetDlgItem(dialog, IDC_PLUGIN_RESTART_MESSAGE)) {
                wchar_t now[64]{}, later[64]{};
                ::GetDlgItemTextW(dialog, IDYES, now, static_cast<int>(std::size(now)));
                ::GetDlgItemTextW(dialog, IDCANCEL, later, static_cast<int>(std::size(later)));
                sawButtons = std::wstring_view(now) == UiText(L"Restart now", L"立即重启 App") &&
                    std::wstring_view(later) == UiText(L"Restart later", L"暂不重启");
                ::PostMessageW(dialog, WM_COMMAND, MAKEWPARAM(choice, BN_CLICKED), 0);
            }
        }
        return ::CallNextHookEx(nullptr, code, wp, lp);
    }
};

struct SelectionWindowTestAccess {
    static bool VerifyNumbers() {
        const auto add = [](AnnotationEngine& e, LONG x, int style = 0) {
            e.SetTool(ToolType::Number);
            e.OnMouseDown({x, 24}, style);
            e.OnMouseUp({x, 24});
        };
        const auto pixels = [](AnnotationEngine& e) { return e.RenderOverlayRgba(nullptr, 0, 0, 200, 80); };
        EditorAnnotations doc(200, 80);
        auto& marks = doc.Engine();
        AnnotationEngine reference;
        for (auto* e : {&marks, &reference}) {
            add(*e, 24);
            e->SetTool(ToolType::Arrow);
            e->OnMouseDown({4, 63});
            e->OnMouseUp({27, 63});
            if (e == &marks) add(*e, 72);
            add(*e, 120, 1);
            add(*e, 168, 2);
        }
        auto four = pixels(marks);
        if (!marks.BeginPointerEdit({72,24}, 2)) return false;
        marks.OnMouseUp({72,24});
        if (!marks.DeleteSelected() || pixels(marks) != pixels(reference) || four == pixels(marks)) return false;
        if (!marks.Undo() || pixels(marks) != four || !marks.Redo() || pixels(marks) != pixels(reference)) return false;
        if (!marks.Undo() || !doc.Cut(true, 48, 96, doc.Model().Crop())) return false;
        reference.Clear();
        add(reference, 24);
        reference.SetTool(ToolType::Arrow);
        reference.OnMouseDown({4, 63});
        reference.OnMouseUp({27, 63});
        add(reference, 72, 1);
        add(reference, 120, 2);
        if (pixels(marks) != pixels(reference) || doc.History(false) != EditorAnnotations::Change::Cut ||
            pixels(marks) != four || doc.History(true) != EditorAnnotations::Change::Cut) return false;
        marks.OnMouseDown({140,24});
        marks.CancelPointer();
        add(marks, 168);
        add(reference, 168);
        if (pixels(marks) != pixels(reference)) return false;

        // Same center and shape, only the label changes.
        marks.Clear();
        add(marks, 24);
        const auto first = pixels(marks);
        marks.Clear();
        add(marks, -60);
        add(marks, 24);
        if (pixels(marks) == first) return false;
        marks.Clear();
        add(marks, 24, 1);
        const auto square = pixels(marks);
        marks.Clear();
        add(marks, 24, 2);
        return square != first && pixels(marks) != first && pixels(marks) != square;
    }

    static bool VerifyDeleteAnnotation() {
        SelectionWindow window([](SelectionAction, SelectionResult) {});
        window.m_windows.clear();
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(150, 150);
        auto& engine = window.m_annotationEngine;
        engine.SetTool(ToolType::Rect);
        engine.OnMouseDown({10, 10});
        engine.OnMouseUp({35, 35});
        engine.OnMouseDown({60, 60});
        engine.OnMouseUp({85, 85});
        const auto render = [](AnnotationEngine& marks) {
            return marks.RenderOverlayRgba(nullptr, 0, 0, 120, 110);
        };
        const auto before = render(engine);
        ::SendMessageW(window.Hwnd(), WM_KEYDOWN, VK_DELETE, 0);
        if (render(engine) != before) return false;

        window.OnLButtonDown(50, 50);
        window.OnLButtonUp(50, 50);
        if (!engine.HasSelection()) return false;
        ::SendMessageW(window.Hwnd(), WM_KEYDOWN, VK_DELETE, 0);
        const auto remaining = render(engine);
        if (engine.HasSelection() || remaining[10 * 120 + 20] != 0 || remaining[60 * 120 + 70] == 0)
            return false;

        auto copy = engine.Clone();
        return copy.Undo() && render(copy) == before &&
               copy.Redo() && render(copy) == remaining &&
               engine.Undo() && render(engine) == before &&
               engine.Redo() && render(engine) == remaining;
    }

    static bool VerifyElementDetection() {
        RECT work{};
        ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const auto instance = ::GetModuleHandleW(nullptr);
        HWND parent = ::CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"UIA test parent", WS_POPUP,
            work.left + 30, work.top + 50, 260, 140, nullptr, nullptr, instance, nullptr);
        if (!parent) return false;
        const HWND button = ::CreateWindowExW(0, L"BUTTON", L"UIA test button", WS_VISIBLE | WS_CHILD,
            20, 30, 110, 32, parent, nullptr, instance, nullptr);
        ::ShowWindow(parent, SW_SHOWNOACTIVATE);
        RECT outer{}, inner{};
        ::GetWindowRect(parent, &outer);
        ::GetWindowRect(button, &inner);
        auto request = RequestElementHitTest(parent, {inner.left + 20, inner.top + 12}, outer);
        const auto deadline = ::GetTickCount64() + 1500;
        while (request && !request->ready.load(std::memory_order_acquire) && ::GetTickCount64() < deadline) {
            ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 15, QS_ALLINPUT);
            MSG message{};
            while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                ::TranslateMessage(&message);
                ::DispatchMessageW(&message);
            }
        }
        const bool ok = request && request->ready.load(std::memory_order_acquire) && request->containers.size() >= 2 &&
            ::EqualRect(&request->containers.front(), &outer) && ::EqualRect(&request->containers.back(), &inner);
        ::DestroyWindow(parent);
        return ok;
    }

    static int MeasureSnap() {
        using Clock = std::chrono::steady_clock;
        const auto ms = [](auto start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
        const auto dpi = ::SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        RECT work{};
        if (!::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) return 1;
        const int width = work.right - work.left - 96, height = work.bottom - work.top - 96;
        const HWND source = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"STATIC", L"Nscry benchmark",
            WS_POPUP | WS_VISIBLE | SS_WHITERECT, work.left + 48, work.top + 48, width, height,
            nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        if (!source) return 1;
        ::UpdateWindow(source);
        ::DwmFlush();
        const RECT bounds = WindowEnumerator::GetAccurateBounds(source);
        std::cout << "# desktop=" << GetSystemMetrics(SM_CXVIRTUALSCREEN) << 'x'
                  << GetSystemMetrics(SM_CYVIRTUALSCREEN) << " target=" << width << 'x' << height << '\n';
        std::cout << "mode,round,padding,first_paint_ms,background_ready_ms,release_to_bitmap_ms,native_bands,width,height\n";
        bool ok = true;
        for (int round = 0; round < 24; ++round) {
            for (int mode = 0; mode < 3; ++mode) {
                const bool waitForBackdrop = mode == 1, withBackdrop = mode != 0;
                double exportMs{};
                int bitmapWidth{}, bitmapHeight{};
                Clock::time_point release{};
                SelectionWindow window([&](SelectionAction, SelectionResult result) {
                    exportMs = ms(release);
                    if (result.bitmap) { bitmapWidth = result.bitmapWidth; bitmapHeight = result.bitmapHeight; }
                });
                window.m_windows = {{source, L"benchmark", bounds}};
                window.m_preferences.detectElements = false;
                window.m_preferences.snapPaddingEnabled = true;
                window.m_preferences.snapPadding = 10;
                window.m_preferences.snapBackdropEnabled = withBackdrop;
                window.m_preferences.snapBackdropColor = 0x42AD78;
                ::SetWindowPos(window.Hwnd(), HWND_TOPMOST, 0, 0, 0, 0,
                               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                const POINT point{bounds.left + width / 2 - window.m_vX, bounds.top + height / 2 - window.m_vY};
                const auto hover = Clock::now();
                window.OnMouseMove(point.x, point.y);
                ::UpdateWindow(window.Hwnd());
                ::DwmFlush();
                const double first = ms(hover);
                double ready = 0;
                if (waitForBackdrop) {
                    while (window.m_backdropPending && ms(hover) < 900) {
                        ::MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_TIMER);
                        MSG message{};
                        while (::PeekMessageW(&message, window.Hwnd(), WM_TIMER, WM_TIMER, PM_REMOVE)) {
                            ::DispatchMessageW(&message);
                        }
                    }
                    ::UpdateWindow(window.Hwnd());
                    ::DwmFlush();
                    ready = ms(hover);
                }
                window.OnLButtonDown(point.x, point.y);
                release = Clock::now();
                window.OnLButtonUp(point.x, point.y);
                window.FinishWithAction(SelectionAction::Copy);
                const bool native = bool(window.m_backdrop);
                ok &= bitmapWidth == width + 20 && bitmapHeight == height + 20 && (!withBackdrop || native);
                std::cout << (mode == 0 ? "fill-off" : mode == 1 ? "wait" : "immediate") << ',' << round
                          << ",10," << first << ',' << ready << ',' << exportMs << ',' << native << ','
                          << bitmapWidth << ',' << bitmapHeight << '\n';
            }
        }
        // Isolate the actual bitmap extraction path at exactly UHD pixel volume.
        // The larger backing bitmap is private memory, not a UHD desktop.
        std::cout << "mode,round,width,height,bitmap_ms\n";
        for (int round = 0; round < 24; ++round) {
            SelectionWindow window([](SelectionAction, SelectionResult) {});
            window.CleanupGdi();
            window.m_vW = 3840;
            window.m_vH = 2160;
            window.TakeSnapshot();
            const auto start = Clock::now();
            auto bitmap = window.CaptureSelectedRegion({0, 0, 3840, 2160}, false);
            std::cout << "uhd-private-bitmap," << round << ",3840,2160," << ms(start) << '\n';
            ok &= bitmap != nullptr;
            if (bitmap) ::DeleteObject(bitmap);
        }
        ::DestroyWindow(source);
        if (dpi) ::SetThreadDpiAwarenessContext(dpi);
        return ok ? 0 : 1;
    }

    static bool VerifyWindowBackdrop() {
        const RECT workspace{0, 0, 1600, 900}, root = workspace;
        if (CanPadSnap(root, root, workspace, 10, true) ||
            CanPadSnap({5, 50, 300, 160}, root, workspace, 10, true) ||
            !CanPadSnap({10, 50, 300, 160}, root, workspace, 10, true) ||
            !CanPadSnap({50, 50, 300, 160}, root, workspace, 10, true)) return false;

        const auto dpi = ::SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        struct RestoreDpi {
            DPI_AWARENESS_CONTEXT previous;
            ~RestoreDpi() { if (previous) ::SetThreadDpiAwarenessContext(previous); }
        } restoreDpi{dpi};
        RECT work{};
        ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const auto module = ::GetModuleHandleW(nullptr);
        const auto source = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"STATIC", L"Backdrop test",
            WS_OVERLAPPEDWINDOW, work.left + 90, work.top + 100, 280, 180, nullptr, nullptr, module, nullptr);
        if (!source) return false;
        ::ShowWindow(source, SW_SHOWNOACTIVATE);
        ::UpdateWindow(source);
        const RECT bounds = WindowEnumerator::GetAccurateBounds(source);
        RECT padded = bounds;
        ::InflateRect(&padded, 28, 28);
        const auto mask = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"STATIC", nullptr,
            WS_POPUP | SS_BLACKRECT, padded.left, padded.top, padded.right - padded.left,
            padded.bottom - padded.top, nullptr, nullptr, module, nullptr);
        constexpr COLORREF color = RGB(30, 190, 100);
        HRGN original = ::CreateRoundRectRgn(0, 0, padded.right - padded.left, padded.bottom - padded.top, 8, 8);
        HRGN installed = ::CreateRectRgn(0, 0, 0, 0);
        HRGN restored = ::CreateRectRgn(0, 0, 0, 0);
        ::CombineRgn(installed, original, nullptr, RGN_COPY);
        const bool maskReady = mask && ::SetWindowRgn(mask, installed, FALSE);
        if (!maskReady) ::DeleteObject(installed);
        if (maskReady) {
            ::ShowWindow(mask, SW_SHOWNOACTIVATE);
            ::UpdateWindow(mask);
        }
        const auto foreground = ::GetForegroundWindow();
        const auto image = CaptureWindowBackdrop(source, bounds, padded, color, mask);
        const auto screen = ::GetDC(nullptr);
        const auto dc = ::CreateCompatibleDC(screen);
        const auto bitmap = ::CreateCompatibleBitmap(screen, padded.right - padded.left, padded.bottom - padded.top);
        const auto previous = ::SelectObject(dc, bitmap);
        const auto outerPixel = image && image.Paint(dc, {}) ? ::GetPixel(dc, 40, 0) : CLR_INVALID;
        if (previous) ::SelectObject(dc, previous);
        ::DeleteObject(bitmap);
        ::DeleteDC(dc);
        ::ReleaseDC(nullptr, screen);
        const auto occluder = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"STATIC", nullptr,
            WS_POPUP | WS_VISIBLE | SS_BLACKRECT, padded.left + 40, padded.top + 5, 12, 12,
            nullptr, nullptr, module, nullptr);
        const auto obstructed = CaptureWindowBackdrop(source, bounds, padded, color, mask);
        const bool ok = maskReady && occluder && !obstructed && outerPixel == color &&
            ::GetWindowRgn(mask, restored) != ERROR && ::EqualRgn(restored, original) &&
            ::GetForegroundWindow() == foreground && !::FindWindowW(L"NscrySnapBackdrop", nullptr);
        if (occluder) ::DestroyWindow(occluder);
        if (mask) ::DestroyWindow(mask);
        ::DestroyWindow(source);
        ::DeleteObject(original);
        ::DeleteObject(restored);
        if (!ok) std::cerr << "Composited backdrop sample: " << std::hex << outerPixel << std::dec << '\n';
        return ok;
    }

    static bool VerifyNativeFields() {
        HWND host = ::CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 240, 140, nullptr, nullptr, nullptr, nullptr);
        if (!host) return false;
        const auto child = [host](LPCWSTR type, DWORD style) {
            return ::CreateWindowExW(0, type, L"", WS_CHILD | WS_VISIBLE | style,
                0, 0, 180, 32, host, nullptr, nullptr, nullptr);
        };
        const auto choice = child(L"COMBOBOX", CBS_DROPDOWNLIST);
        const auto check = child(L"BUTTON", BS_AUTOCHECKBOX);
        const auto edit = child(L"EDIT", WS_BORDER | ES_PASSWORD);
        ::SendMessageW(choice, CB_ADDSTRING, 0, LPARAM(L"English"));
        ::SendMessageW(choice, CB_SETCURSEL, 0, 0);
        ::SendMessageW(check, BM_SETCHECK, BST_CHECKED, 0);
        const auto dc = ::CreateCompatibleDC(nullptr);
        const auto screen = ::GetDC(nullptr);
        const auto bitmap = ::CreateCompatibleBitmap(screen, 200, 96);
        ::ReleaseDC(nullptr, screen);
        const auto old = ::SelectObject(dc, bitmap);
        bool ok = choice && check && edit && dc && bitmap;
        for (auto theme : {NSKRY_UI_THEME_DARK, NSKRY_UI_THEME_LIGHT}) {
            native_controls::StyleWindow(host, theme);
            const auto palette = desktop_style::Colors(theme);
            if (!desktop_style::HighContrast()) {
                for (auto w : {choice, check}) {
                    ::SendMessageW(w, WM_PRINTCLIENT, WPARAM(dc), PRF_CLIENT);
                    ok &= ::GetPixel(dc, 0, 0) == palette.window;
                }
                ::PatBlt(dc, 0, 0, 180, 32, BLACKNESS);
                ::SendMessageW(edit, WM_PRINT, WPARAM(dc), PRF_NONCLIENT);
                ok &= ::GetPixel(dc, 90, 16) == RGB(0, 0, 0);
            }
            ok &= ::SendMessageW(choice, CB_GETCURSEL, 0, 0) == 0 &&
                ::SendMessageW(check, BM_GETCHECK, 0, 0) == BST_CHECKED &&
                (::GetWindowLongPtrW(edit, GWL_STYLE) & ES_PASSWORD) != 0;
        }
        ::SelectObject(dc, old);
        ::DeleteObject(bitmap);
        ::DeleteDC(dc);
        ::DestroyWindow(host);
        return ok;
    }

    static bool VerifyCaptureGeometry() {
        for (int step : {-1, 1}) {
            int index = NextSelectionRatio(-1, step);
            if (index != 0) return false;
            int freeCount = 0;
            for (size_t i = 0; i < SelectionRatios.size(); ++i) {
                index = NextSelectionRatio(index, step);
                if (!SelectionRatios[index].cx) ++freeCount;
            }
            if (index != 0 || freeCount != 1) return false;
        }
        const RECT parent{0, 0, 800, 800}, child{80, 80, 400, 400};
        const SnapTransition expanding{child, 100, true};
        const auto mid = expanding.Sample(parent, 170);
        const SnapTransition reversing{mid, 170, true};
        const auto start = reversing.Sample(child, 170), finish = reversing.Sample(child, 310);
        if (mid.left != 10 || mid.right != 750 || !EqualRect(&start, &mid) || !EqualRect(&finish, &child)) return false;
        const auto landscape = FitSelectionRatio({100, 100}, {260, 150}, {16, 9}, {1920, 1080});
        const auto portrait = FitSelectionRatio({200, 100}, {110, 260}, {9, 16}, {1920, 1080});
        const auto clamped = FitSelectionRatio({1900, 1050}, {1918, 1078}, {1, 1}, {1920, 1080});
        return landscape.left == 100 && landscape.bottom == 190 && landscape.right == 260 &&
               portrait.left == 110 && portrait.right == 200 && portrait.bottom == 260 &&
               clamped.right == 1920 && clamped.bottom == 1070;
    }

    static bool VerifyFloatingPreviewCallbacks() {
        HWND parent = ::CreateWindowExW(0, L"STATIC", L"preview test", WS_POPUP, 0, 0, 200, 150,
                                       nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        if (!parent) return false;
        const auto screen = ::GetDC(nullptr);
        HBITMAP frame = ::CreateCompatibleBitmap(screen, 120, 100);
        ::ReleaseDC(nullptr, screen);
        FloatingImagePreview preview;
        NskryHostContext callback{};
        ImageAction action{};
        action.id = L"test-inline";
        action.preview = [&](NskryHostContext& context) { callback = context; return true; };
        const auto toggle = [&] { return preview.Toggle(action, parent, {0, 0, 120, 100}, frame, {}); };
        bool ok = frame && toggle() && callback.isSelectionPreviewCurrent(callback.selectionPreviewToken);
        if (ok) {
            const auto stale = callback;
            const NskryOcrWordV1 word{{3, 6, 60, 20}, 0, 5, 0, 0};
            const NskryOcrLayoutV1 layout{L"hello", 5, nullptr, 0, &word, 1};
            ok &= callback.completeImageTextPreview(callback.selectionPreviewToken, &layout) &&
                  preview.HasAction(action) && toggle() && !preview.HasAction(action) &&
                  !stale.completeSelectionPreview(stale.selectionPreviewToken, frame);
            ok &= toggle() && callback.completeSelectionPreview(callback.selectionPreviewToken, frame) &&
                  preview.HasAction(action) && toggle() && !preview.HasAction(action);
        }
        HWND other = ::CreateWindowExW(0, L"STATIC", L"second preview", WS_POPUP, 0, 0, 200, 150,
                                      nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        FloatingImagePreview second;
        if (ok && other) {
            ok &= toggle();
            const auto first = callback;
            ok &= second.Toggle(action, other, {0, 0, 120, 100}, frame, {});
            const auto next = callback;
            ok &= first.isSelectionPreviewCurrent(first.selectionPreviewToken) &&
                  next.isSelectionPreviewCurrent(next.selectionPreviewToken);
            ok &= next.completeSelectionPreview(next.selectionPreviewToken, frame) &&
                  first.completeSelectionPreview(first.selectionPreviewToken, frame);
            second.Clear();
            ok &= preview.HasAction(action) && !second.HasAction(action);
            preview.Clear();
            ok &= toggle() && second.Toggle(action, other, {0, 0, 120, 100}, frame, {});
            ::DestroyWindow(other);
            other = nullptr;
            ok &= !callback.isSelectionPreviewCurrent(callback.selectionPreviewToken) && preview.HasAction(action);
        } else ok = false;
        if (other) ::DestroyWindow(other);
        if (frame) ::DeleteObject(frame);
        ::DestroyWindow(parent);
        return ok;
    }

    static bool VerifySelectionPreview(bool adjacent = false) {
        SelectionResult received;
        SelectionAction finished = SelectionAction::Cancel;
        SelectionWindow window([&](SelectionAction action, SelectionResult result) {
            finished = action;
            received = std::move(result);
        }, {{L"org.test", L"Translate"}});
        window.m_windows.clear();
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(150, 140);
        const HWND original = window.Hwnd();
        bool supplied = false;
        window.SetPreviewCallback([&](const SelectionResult &result) {
            supplied = result.bitmap && result.bitmapWidth == 120 && result.bitmapHeight == 100;
            return true;
        });
        window.FinishWithAction(SelectionAction::Plugin, L"org.test");
        if (!supplied || !window.PreviewPending() || window.Hwnd() != original) return false;
        HDC screen = GetDC(nullptr);
        SelectionResult preview;
        const int imageWidth = adjacent ? 480 : 120;
        const int imageHeight = adjacent ? 1400 : 100;
        preview.bitmap.reset(CreateCompatibleBitmap(screen, imageWidth, imageHeight));
        ReleaseDC(nullptr, screen);
        if (!preview.bitmap || !window.CompletePreview(preview.bitmap.get(), adjacent) || window.PreviewPending() ||
            window.Hwnd() != original || !window.m_previewBitmap) return false;
        RECT overlap{};
        if (adjacent) {
            if (IsRectEmpty(&window.m_previewViewport) ||
                IntersectRect(&overlap, &window.m_finalRect, &window.m_previewViewport)) return false;
            window.ScrollPreview(imageHeight, false);
            if (window.m_previewOffset.y != imageHeight - (window.m_previewViewport.bottom - window.m_previewViewport.top))
                return false;
        }
        const auto translated = window.m_previewBitmap.get();
        SelectionWindow::ToolbarItem more;
        more.type = SelectionWindow::ToolbarItemType::More;
        window.m_overflowItems.clear();
        window.ActivateToolbarItem(more);
        if (window.m_previewBitmap.get() != translated) return false;
        window.FinishWithAction(SelectionAction::Copy);
        return finished == SelectionAction::Copy && received.bitmap.get() == translated &&
               received.bitmapWidth == imageWidth && received.bitmapHeight == imageHeight && !IsWindow(original);
    }

    static bool VerifyResultOwnership() {
        static_assert(!std::is_copy_constructible_v<SelectionResult>);
        static_assert(!std::is_copy_assignable_v<SelectionResult>);
        for (const auto action : {SelectionAction::Pin, SelectionAction::PiP, SelectionAction::Copy}) {
            const auto failed = [action](const char* reason) {
                std::cerr << "selection action " << int(action) << ": " << reason << '\n';
                return false;
            };
            SelectionResult received;
            SelectionWindow window([&](SelectionAction, SelectionResult result) { received = std::move(result); });
            window.m_finalRect = {30, 40, 150, 120};
            window.m_annotationEngine.CommitText({2, 3}, {}, L"Editable");
            window.FinishWithAction(action);
            if (received.crop.width != 120 || received.crop.height != 80 ||
                bool(received.bitmap) != (action != SelectionAction::PiP)) return failed("unexpected crop or bitmap");
            if (action == SelectionAction::Copy) {
                if (!received.annotationEngine.IsEmpty()) return failed("copy retained editable annotations");
            } else {
                const auto text = received.annotationEngine.SelectTextAt({4, 5}, 2);
                if (!text || text->text != L"Editable" || !received.annotationEngine.Undo()) return failed("lost editable text or undo history");
            }
            if (const HBITMAP handle = received.bitmap.get()) {
                BITMAP description{};
                {
                    SelectionResult owner = std::move(received);
                    if (received.bitmap || !::GetObjectW(owner.bitmap.get(), sizeof(description), &description))
                        return failed("move did not transfer a live bitmap");
                }
                if (::GetObjectW(handle, sizeof(description), &description))
                    return failed("bitmap remained live after owner destruction");
            }
        }
        return true;
    }

    static bool VerifyCancelIcon() {
        bool cancelled = false;
        SelectionWindow window([&](SelectionAction action, SelectionResult result) {
            cancelled = action == SelectionAction::Cancel && !result.bitmap;
        });
        window.m_windows.clear();
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(150, 140);
        const auto& items = window.m_toolbarItems;
        using Type = SelectionWindow::ToolbarItemType;
        const auto copy = std::find_if(items.begin(), items.end(), [](const auto& item) {
            return item.type == Type::Action && item.action == SelectionAction::Copy;
        });
        if (copy == items.begin() || copy == items.end() || copy->Icon() != EditorIcon::Check ||
            std::prev(copy)->Icon() != EditorIcon::Close) return false;
        window.ActivateToolbarItem(*std::prev(copy));
        return cancelled;
    }

    static bool VerifyConnectedGroups() {
        SelectionWindow window([](SelectionAction, SelectionResult) {}, {{L"org.test", L"Plugin"}});
        window.m_windows.clear();
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(240, 180);
        const auto &items = window.m_toolbarItems;
        int previousGroup = -1;
        for (size_t i = 0; i < items.size(); ++i) {
            const auto &item = items[i];
            if (item.group < previousGroup || item.group > previousGroup + 1)
                return false;
            previousGroup = item.group;
            if (i && item.rect.top == items[i - 1].rect.top && item.rect.left != items[i - 1].rect.right)
                return false;
        }
        return previousGroup == 2;
    }

    static bool VerifyDoubleClickText() {
        SelectionWindow window([](SelectionAction, SelectionResult) {});
        window.m_windows.clear();
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(240, 184);
        window.m_annotationEngine.CommitText({20, 20}, {}, L"Original");
        ::SendMessageW(window.m_hwnd, WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(56, 68));
        if (!window.m_hTextEdit) return false;
        wchar_t text[40]{};
        ::GetWindowTextW(window.m_hTextEdit, text, static_cast<int>(std::size(text)));
        if (std::wstring_view(text) != L"Original") return false;
        ::SetWindowTextW(window.m_hTextEdit, L"Edited");
        window.CommitTextEdit();
        const auto updated = window.m_annotationEngine.SelectTextAt({24, 25}, 2);
        return updated && updated->index == 0 && updated->text == L"Edited";
    }

    static bool VerifyShapeAndMosaicControls() {
        SelectionWindow window([](SelectionAction, SelectionResult) {});
        window.m_windows.clear();
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(180, 170);
        using ItemType = SelectionWindow::ToolbarItemType;
        const auto& items = window.m_toolbarItems;
        const auto shapes = [&] {
            return std::find_if(items.begin(), items.end(), [](const auto& item) { return item.type == ItemType::ToggleShapes; });
        };
        if (shapes() == items.end() ||
            std::any_of(items.begin(), items.end(), [](const auto& item) { return item.type == ItemType::ChooseShape; }))
            return false;
        window.ActivateToolbarItem(*shapes());
        if (window.m_annotationEngine.GetTool() != ToolType::Rect) return false;
        for (ToolType shape : {ToolType::Rect, ToolType::Ellipse, ToolType::Line}) {
            const auto option = std::find_if(items.begin(), items.end(), [shape](const auto& item) {
                return item.type == ItemType::ChooseShape && item.tool == shape;
            });
            if (option == items.end() || ::IsRectEmpty(&option->rect)) return false;
            window.ActivateToolbarItem(*option);
            if (window.m_annotationEngine.GetTool() != shape) return false;
        }
        window.m_annotationEngine.SetTool(ToolType::Rect);
        window.OnLButtonDown(70, 73);
        window.OnMouseMove(116, 89);
        const auto snapshot = [&] {
            return window.m_annotationEngine.RenderOverlayRgba(nullptr, 0, 0, 150, 130);
        };
        const auto free = snapshot();
        ::SendMessageW(window.m_hwnd, WM_KEYDOWN, ConfiguredShapeConstraintKey(), 0);
        if (snapshot() == free) return false;
        ::SendMessageW(window.m_hwnd, WM_KEYUP, ConfiguredShapeConstraintKey(), 0);
        if (snapshot() != free) return false;
        window.OnLButtonUp(116, 89);
        window.ActivateToolbarItem(*shapes());
        auto& settings = SettingsManager::Instance();
        const auto original = settings.GetUserSettings();
        auto configured = original;
        configured.interaction.defaultShape = DefaultShape::Ellipse;
        settings.SetUserSettings(configured);
        window.ActivateToolbarItem(*shapes());
        settings.SetUserSettings(original);
        if (window.m_annotationEngine.GetTool() != ToolType::Ellipse) return false;
        const auto wide = std::find_if(items.begin(), items.end(), [](const auto& item) {
            return item.type == ItemType::WidthChoice && item.widthVal == 8;
        });
        if (wide == items.end()) return false;
        window.ActivateToolbarItem(*wide);
        if (window.m_annotationEngine.GetStrokeWidth() != 8 || window.m_annotationEngine.GetFontSize() != 26)
            return false;
        const auto mosaic = std::find_if(items.begin(), items.end(), [](const auto& item) {
            return item.type == ItemType::ToolToggle && item.tool == ToolType::Mosaic;
        });
        if (mosaic == items.end()) return false;
        window.ActivateToolbarItem(*mosaic);
        const HWND slider = ::FindWindowExW(window.m_hwnd, nullptr, TRACKBAR_CLASSW, nullptr);
        if (!slider || items.back().type != ItemType::MosaicStrength ||
            std::any_of(items.begin(), items.end(), [](const auto& item) { return item.type == ItemType::WidthChoice; }))
            return false;
        ::SendMessageW(slider, TBM_SETPOS, TRUE, 37);
        ::SendMessageW(window.m_hwnd, WM_HSCROLL, TB_THUMBPOSITION, reinterpret_cast<LPARAM>(slider));
        return window.m_annotationEngine.GetMosaicBlockSize() == 37 && window.m_annotationEngine.GetStrokeWidth() == 8;
    }

    static bool VerifyOverflow() {
        std::vector<PluginToolbarAction> plugins;
        for (int i = 0; i < 8; ++i)
            plugins.push_back({L"org.test", std::wstring(180, L'W'), std::to_wstring(i)});
        bool copied = false;
        SelectionWindow window([&](SelectionAction action, SelectionResult result) {
            copied = action == SelectionAction::Copy;
        }, std::move(plugins));
        window.m_windows.clear();
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(130, 140);
        const auto &visible = window.m_toolbarItems;
        const auto &overflow = window.m_overflowItems;
        if (visible.empty() || overflow.empty() || visible.back().type != SelectionWindow::ToolbarItemType::More)
            return false;
        IAccessible* accessible = nullptr;
        if (FAILED(::AccessibleObjectFromWindow(window.m_hwnd, OBJID_CLIENT, IID_IAccessible,
                                                reinterpret_cast<void**>(&accessible))) || !accessible)
            return false;
        LONG childCount{};
        bool hasCopy = false;
        if (SUCCEEDED(accessible->get_accChildCount(&childCount))) {
            for (LONG child = 1; child <= childCount; ++child) {
                VARIANT id{};
                id.vt = VT_I4;
                id.lVal = child;
                BSTR name = nullptr;
                if (SUCCEEDED(accessible->get_accName(id, &name)) && name &&
                    (!wcscmp(name, L"Copy image") || !wcscmp(name, L"复制图片"))) {
                    VARIANT role{};
                    hasCopy = SUCCEEDED(accessible->get_accRole(id, &role)) &&
                        role.vt == VT_I4 && role.lVal == ROLE_SYSTEM_PUSHBUTTON;
                }
                ::SysFreeString(name);
            }
        }
        accessible->Release();
        if (!hasCopy) return false;
        std::wstring order;
        for (const auto &item : overflow)
            if (item.type == SelectionWindow::ToolbarItemType::PluginAction)
                order += item.pluginActionId;
        if (order.empty() || order.back() != L'7' || !std::is_sorted(order.begin(), order.end()))
            return false;
        for (size_t i = 0; i < visible.size(); ++i) {
            if (!window.HandleToolbarKey(VK_TAB))
                return false;
            if (visible[window.m_toolbarFocus].action == SelectionAction::Copy)
                return window.HandleToolbarKey(VK_RETURN) && copied;
        }
        return false;
    }

    static bool Verify() {
        bool direct=false;
        {
            SelectionWindow window([&](SelectionAction action,SelectionResult result){
                direct=action==SelectionAction::Plugin && result.pluginId==L"org.test" &&
                    result.pluginActionId==L"in-place" && result.bitmapWidth==60 && result.bitmapHeight==60;
            },{},SelectionAction::Plugin,L"org.test",L"in-place");
            window.m_windows.clear();window.OnLButtonDown(30,40);window.OnLButtonUp(90,100);
        }
        if(!direct)return false;
        bool extra = false;
        {
            SelectionWindow actionWindow([&](SelectionAction action, SelectionResult result) {
                extra = action == SelectionAction::Plugin && result.pluginId == L"org.test" &&
                        result.pluginActionId == L"gif";
            }, {{L"org.test", L"GIF", L"gif"}});
            actionWindow.m_windows.clear();
            actionWindow.OnLButtonDown(30, 40); actionWindow.OnLButtonUp(130, 140);
            for (const auto &item : actionWindow.m_toolbarItems) {
                if (item.pluginActionId == L"gif") {
                    const int x = item.rect.left + 3, y = item.rect.top + 3;
                    actionWindow.OnLButtonDown(x, y);
                    break;
                }
            }
            if (!extra) {
                for (const auto &item : actionWindow.m_overflowItems) {
                    if (item.pluginActionId == L"gif") {
                        actionWindow.ActivateToolbarItem(item);
                        break;
                    }
                }
            }
        }
        if (!extra) return false;
        SelectionWindow window([](SelectionAction, SelectionResult) {});
        // Deterministic empty-space target list, regardless of real desktop apps.
        // The overlay stays hidden; no input is sent to other processes.
        window.m_windows.clear();
        window.OnLButtonDown(30, 40);
        if (window.m_state != SelectionWindow::State::Dragging) return false;
        window.OnMouseMove(50, 60);
        window.OnLButtonUp(130, 140);
        if (window.m_state != SelectionWindow::State::Selected || window.m_targetHwnd ||
            window.m_finalRect.left != 30 || window.m_finalRect.top != 40 ||
            window.m_finalRect.right != 130 || window.m_finalRect.bottom != 140) return false;
        window.OnLButtonDown(130, 40);
        window.OnMouseMove(145, 160);
        window.OnMouseMove(160, 190);
        const RECT flippedVertically{30, 140, 160, 190};
        if (!::EqualRect(&window.m_finalRect, &flippedVertically) ||
            window.m_activeZone != SelectionWindow::HitZone::BottomRight) return false;
        // Crossing the anchor's x-coordinate at mouse-up still moves the grabbed corner.
        window.OnLButtonUp(15, 200);
        const RECT flippedTwice{15, 140, 30, 200};
        if (!::EqualRect(&window.m_finalRect, &flippedTwice) ||
            window.m_activeZone != SelectionWindow::HitZone::BottomLeft) return false;
        window.m_state = SelectionWindow::State::Hovering;
        window.OnLButtonDown(130, 140);
        window.OnLButtonUp(30, 40);
        if (window.m_finalRect.left != 30 || window.m_finalRect.top != 40 ||
            window.m_finalRect.right != 130 || window.m_finalRect.bottom != 140) return false;
        window.m_state = SelectionWindow::State::Hovering;
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(30, 40);
        if (window.m_state != SelectionWindow::State::Hovering) return false;
        WindowInfo snap{}; snap.hwnd = window.m_hwnd;
        snap.bounds = {window.m_vX + 20, window.m_vY + 20, window.m_vX + 200, window.m_vY + 200};
        window.m_windows.push_back(snap);
        // Mouse-down without preceding movement still discovers the snap target.
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(30, 40);
        if (window.m_state != SelectionWindow::State::Selected || window.m_finalRect.right != 200) return false;
        window.m_state = SelectionWindow::State::Hovering;
        window.m_windows.clear();
        window.OnLButtonDown(30, 40);
        window.OnLButtonUp(100, 110);
        return !window.m_targetHwnd && IsRectEmpty(&window.m_targetBounds) &&
               window.m_finalRect.right == 100 && window.m_finalRect.bottom == 110;
    }
};
}

namespace {
bool Expect(bool value, const char* what) { if (!value) std::cerr << "FAILED: " << what << '\n'; return value; }
HWND OwnWindow(const wchar_t* name) {
    struct Find { const wchar_t* name; HWND window{}; } find{name};
    EnumWindows([](HWND w, LPARAM data) -> BOOL {
        DWORD pid{}; GetWindowThreadProcessId(w, &pid);
        if (pid != GetCurrentProcessId()) return TRUE;
        wchar_t name[80]{}; GetClassNameW(w, name, 80);
        auto& find = *reinterpret_cast<Find*>(data);
        if (wcscmp(name, find.name)) return TRUE;
        find.window = w; return FALSE;
    }, reinterpret_cast<LPARAM>(&find));
    return find.window;
}
std::wstring Text(HWND w) {
    std::wstring text(GetWindowTextLengthW(w) + 1, L'\0');
    GetWindowTextW(w, text.data(), static_cast<int>(text.size())); text.pop_back(); return text;
}
bool InClient(HWND parent, HWND child) {
    RECT rect{}, client{}; GetClientRect(parent, &client);
    if (!child || !GetWindowRect(child, &rect)) return false;
    MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&rect), 2);
    return rect.left >= 0 && rect.top >= 0 && rect.right <= client.right && rect.bottom <= client.bottom;
}

int MeasurePinPaint() {
    if (!::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) return 1;
    std::cout << "source_width,source_height,client_width,client_height,sample,paint_us\n";
    for (const bool scaled : {false, true}) {
        const int sourceWidth = scaled ? 3840 : 640;
        const int sourceHeight = scaled ? 2160 : 360;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = sourceWidth;
        info.bmiHeader.biHeight = -sourceHeight;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        auto bitmap = ::CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bitmap || !bits) return 1;
        std::fill_n(static_cast<uint32_t*>(bits), sourceWidth * sourceHeight, 0x00306090);
        nskry::PinWindow pin(bitmap, sourceWidth, sourceHeight, {}, {}, {40, 40, 680, 400});
        if (!pin.Show()) return 1;
        RECT client{};
        if (!::GetClientRect(pin.Hwnd(), &client)) return 1;
        for (int i = -10; i < 100; ++i) {
            // Give the compositor time to consume each paint. Timing a tight
            // loop instead measures the backpressure of a saturated queue.
            ::Sleep(16);
            const auto start = std::chrono::steady_clock::now();
            if (!::RedrawWindow(pin.Hwnd(), nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOCHILDREN) ||
                !::GdiFlush()) return 1;
            const auto elapsed = std::chrono::steady_clock::now() - start;
            if (i >= 0) std::cout << sourceWidth << ',' << sourceHeight << ',' << client.right << ',' << client.bottom
                << ',' << i << ',' << std::chrono::duration<double, std::micro>(elapsed).count() << '\n';
        }
        HDC dc = ::GetDC(pin.Hwnd());
        if (!dc) return 1;
        const auto pixel = ::GetPixel(dc, client.right / 2, client.bottom / 2);
        ::ReleaseDC(pin.Hwnd(), dc);
        if (pixel != RGB(0x30, 0x60, 0x90)) {
            std::cerr << "Pin test pattern was not visible. Use an interactive desktop.\n";
            return 1;
        }
    }
    return 0;
}
}
// Measure window layout + GDI paints; this is not a display-frame latency test.
static int MeasureSettingsScroll() {
    using namespace nskry;
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    auto& manager = SettingsManager::Instance();
    auto prefs = manager.GetUserSettings();
    prefs.theme = L"dark";
    prefs.language = L"zh-CN";
    manager.SetUserSettings(prefs);
    SettingsWindowServices service;
    service.getSettings = [&] { return prefs; };
    service.getShortcuts = [] {
        auto rows = CoreShortcuts();
        AddBuiltinCapturePlaceholders(rows);
        return rows;
    };
    SettingsWindow preview(std::move(service), [] {});
    preview.Show(nullptr);
    const auto window = OwnWindow(L"NskrySettings");
    if (!window) return 2;
    const auto tabs = GetDlgItem(window, 100), view = GetDlgItem(window, 131), page = GetDlgItem(view, 132);
    const auto cpu = [] {
        FILETIME start{}, end{}, kernel{}, user{};
        GetProcessTimes(GetCurrentProcess(), &start, &end, &kernel, &user);
        return (ULONGLONG(kernel.dwHighDateTime) + user.dwHighDateTime) * 4294967296ULL +
               kernel.dwLowDateTime + user.dwLowDateTime;
    };
    for (int tab : {0, 1, 5}) {
        TabCtrl_SetCurSel(tabs, tab);
        NMHDR changed{tabs, 100, TCN_SELCHANGE};
        SendMessageW(window, WM_NOTIFY, 100, LPARAM(&changed));
        const auto pane = tab ? FindWindowExW(page, nullptr, tab == 1 ? L"NskryInputPage" : L"NskryInteractionPage", nullptr) : view;
        if (!pane) return 3;
        RedrawWindow(window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
        std::vector<double> timings;
        constexpr int steps = 160;
        timings.reserve(steps);
        ULONGLONG before{};
        for (int i = -16; i < steps; ++i) {
            if (!i) before = cpu();
            const auto pos = GetScrollPos(pane, SB_VERT);
            const auto start = std::chrono::steady_clock::now();
            SendMessageW(pane, WM_VSCROLL, ((i + 16) % 16 < 8) ? SB_LINEDOWN : SB_LINEUP, 0);
            RedrawWindow(view, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
            GdiFlush();
            const auto elapsed = std::chrono::steady_clock::now() - start;
            if (GetScrollPos(pane, SB_VERT) == pos) return 4;
            if (i >= 0) timings.push_back(std::chrono::duration<double, std::milli>(elapsed).count());
        }
        const double cpuMs = (cpu() - before) / 10000.0 / steps;
        std::sort(timings.begin(), timings.end());
        std::cout << "tab=" << tab << " dpi=" << GetDpiForWindow(window) << " median=" << timings[steps/2]
                  << " p95=" << timings[steps*95/100 - 1] << " cpu/step=" << cpuMs << std::endl;
    }
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    const bool measureScroll = argc == 2 && std::wstring_view(argv[1]) == L"--measure-settings-scroll";
    const bool measureEditorUi = argc == 2 && std::wstring_view(argv[1]) == L"--measure-editor-ui";
    const bool editorPreview = argc == 3 && std::wstring_view(argv[1]) == L"--capture-editor-preview";
    if (editorPreview || measureScroll || measureEditorUi || (argc == 3 && std::wstring_view(argv[1]) == L"--capture-scroll-preview")) {
        // Never switch the user's input desktop or move the pointer.
        const auto name = L"NscryScrollTest-" + std::to_wstring(GetCurrentProcessId());
        const auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!desktop || !SetThreadDesktop(desktop)) return 5;
    }
    if (FAILED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    struct ComGuard { ~ComGuard() { ::CoUninitialize(); } } com;

    Gdiplus::GdiplusStartupInput gdiplusInput;ULONG_PTR gdiplusToken{};
    if(Gdiplus::GdiplusStartup(&gdiplusToken,&gdiplusInput,nullptr)!=Gdiplus::Ok)return 1;
    struct GdiplusGuard{ULONG_PTR token;~GdiplusGuard(){Gdiplus::GdiplusShutdown(token);}} gdiplusGuard{gdiplusToken};
    if (argc == 3 && std::wstring_view(argv[1]) == L"--measure-editor-cuts")
        return nskry::tests::MeasureEditorCutsMode(argv[2]);
    if (measureEditorUi) return nskry::ImageEditorTestAccess::MeasureUi();
    if (argc == 2 && std::wstring_view(argv[1]) == L"--measure-scroll") return nskry::tests::MeasureScrollStages();
    if (measureScroll) return MeasureSettingsScroll();
    if (argc == 2 && std::wstring_view(argv[1]) == L"--check-fields-and-geometry") {
        const bool fields = nskry::SelectionWindowTestAccess::VerifyNativeFields();
        const bool geometry = nskry::SelectionWindowTestAccess::VerifyCaptureGeometry();
        std::cout << "native fields=" << fields << " capture geometry=" << geometry << '\n';
        return fields && geometry ? 0 : 1;
    }
    if (argc == 2 && std::wstring_view(argv[1]) == L"--measure-pin") return MeasurePinPaint();
    if (argc == 2 && std::wstring_view(argv[1]) == L"--measure-snap") return nskry::SelectionWindowTestAccess::MeasureSnap();
    using namespace nskry;
    if (editorPreview || (argc == 3 && (std::wstring_view(argv[1]) == L"--capture-ui-preview" || std::wstring_view(argv[1]) == L"--capture-scroll-preview"))) {
        const auto folder = std::filesystem::absolute(argv[2]);
        std::filesystem::create_directories(folder / L"profile");
        ::SetEnvironmentVariableW(L"LOCALAPPDATA", (folder / L"profile").c_str());
        ::SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        auto& settings = SettingsManager::Instance();
        auto prefs = settings.GetUserSettings();
        bool ok = true;
        for (const wchar_t* theme : {L"light", L"dark"}) {
            prefs.theme = theme;
            prefs.language = theme == std::wstring_view(L"light") ? L"en" : L"zh-CN";
            settings.SetUserSettings(prefs);
            if (editorPreview) {
                Gdiplus::Bitmap sample(800, 1804);
                {
                    Gdiplus::Graphics g(&sample);
                    g.Clear(Gdiplus::Color::White);
                    Gdiplus::SolidBrush ink(Gdiplus::Color(55, 76, 89)), paper(Gdiplus::Color(218, 231, 239));
                    g.FillRectangle(&ink, 60, 75, 310, 32);
                    g.FillRectangle(&paper, 60, 150, 680, 380);
                    for (int i = 0; i < 16; ++i) g.FillRectangle(&ink, 60, 620 + 65*i, i%4 == 3 ? 320 : 670, 8);
                }
                HBITMAP bitmap{};
                if (sample.GetHBITMAP(Gdiplus::Color::White, &bitmap) != Gdiplus::Ok) return 1;
                LongImageCropWindow editor(bitmap, 800, 1804,
                    [] {}, ImageActions{{L"example", L"Example"}});
                if (!editor.Show(nullptr)) return 1;
                const auto window = editor.Hwnd();
                ok &= SaveSettingsPreview(window, folder / (std::wstring(L"editor-") + theme + L".png"));
                SendDlgItemMessageW(window, 8, BM_CLICK, 0, 0);
                ok &= IsWindowVisible(GetDlgItem(window, 10)) && !IsWindowVisible(GetDlgItem(window, 16));
                SendDlgItemMessageW(window, 11, BM_CLICK, 0, 0);
                SendDlgItemMessageW(window, 5, BM_CLICK, 0, 0);
                ok &= IsWindowVisible(GetDlgItem(window, 2)) && !IsWindowEnabled(GetDlgItem(window, 6));
                SendDlgItemMessageW(window, 2, BM_CLICK, 0, 0);
                SendDlgItemMessageW(window, 16, BM_CLICK, 0, 0);
                ok &= IsWindowVisible(window) && IsWindowVisible(GetDlgItem(window, 100));
                SendDlgItemMessageW(window, 15, BM_CLICK, 0, 0);
                ok &= ImageEditorTestAccess::DrawRectangle(editor);
                ok &= SaveSettingsPreview(window, folder / (std::wstring(L"annotation-") + theme + L".png"));
                ok &= ImageEditorTestAccess::PreviewNumbers(editor);
                ok &= SaveSettingsPreview(window, folder / (std::wstring(L"numbers-") + theme + L".png"));
                ok &= ImageEditorTestAccess::PreviewDraft(editor);
                ok &= SaveSettingsPreview(window, folder / (std::wstring(L"draft-") + theme + L".png"));
                continue;
            }
            SettingsWindowServices service;
            service.getSettings = [&] { return prefs; };
            service.getShortcuts = [] {
                auto rows = CoreShortcuts();
                AddBuiltinCapturePlaceholders(rows);
                return rows;
            };
            SettingsWindow preview(std::move(service), [] {});
            preview.Show(nullptr);
            const auto window = OwnWindow(L"NskrySettings");
            const auto tabs = GetDlgItem(window, 100);
            ok &= SaveSettingsPreview(window, folder / (std::wstring(L"general-") + theme + L".png"));
            auto viewport = GetDlgItem(window, 131);
            for (int i = 0; i < 12; ++i) SendMessageW(viewport, WM_VSCROLL, SB_LINEDOWN, 0);
            ok &= SaveSettingsPreview(window, folder / (std::wstring(L"template-") + theme + L".png"));
            TabCtrl_SetCurSel(tabs, 1);
            NMHDR changed{tabs, 100, TCN_SELCHANGE};
            SendMessageW(window, WM_NOTIFY, 100, LPARAM(&changed));
            ok &= SaveSettingsPreview(window, folder / (std::wstring(L"hotkeys-") + theme + L".png"));
            if (std::wstring_view(argv[1]) == L"--capture-scroll-preview") {
                for (int tab : {1, 5}) {
                    TabCtrl_SetCurSel(tabs, tab);
                    SendMessageW(window, WM_NOTIFY, 100, LPARAM(&changed));
                    auto pane = FindWindowExW(GetDlgItem(viewport, 132), nullptr,
                        tab == 1 ? L"NskryInputPage" : L"NskryInteractionPage", nullptr);
                    if (!pane) return 3;
                    for (int i = 0; i < 6; ++i) SendMessageW(pane, WM_VSCROLL, SB_LINEDOWN, 0);
                    for (int i = 0; i < 2; ++i) SendMessageW(pane, WM_VSCROLL, SB_LINEUP, 0);
                    ok &= SaveSettingsPreview(window, folder / (std::to_wstring(tab) + L"-" + theme + L".png"));
                }
            }

        }
        return ok ? 0 : 1;
    }
    bool ok = true, closed = false;
    {
        AnnotationEngine engine;
        engine.SetTool(ToolType::Rect);
        engine.OnMouseDown({4, 4});
        engine.OnMouseUp({20, 20});
        const auto pixels = engine.RenderOverlayRgba(nullptr, 0, 0, 32, 32);
        ok &= Expect(std::any_of(pixels.begin(), pixels.end(), [](uint32_t pixel) { return pixel != 0; }),
                     "annotation records the mouse-release endpoint without a move message");
    }
    {
        AnnotationEngine line;
        line.SetTool(ToolType::Line);
        line.OnMouseDown({4, 10});
        line.OnMouseUp({25, 10});
        const auto pixels = line.RenderOverlayRgba(nullptr, 0, 0, 32, 32);
        ok &= Expect(pixels.size() == 1024 && pixels[10 * 32 + 16] != 0 && pixels[18 * 32 + 16] == 0 &&
                     line.Undo() && line.IsEmpty() && line.Redo(),
                     "straight line renders its release endpoint and supports undo and redo");

        const auto mosaic = [](int strength) {
            AnnotationEngine engine;
            engine.SetTool(ToolType::Mosaic);
            engine.SetMosaicBlockSize(strength);
            engine.OnMouseDown({0, 0});
            engine.OnMouseUp({32, 32});
            return engine.RenderOverlayRgba(nullptr, 0, 0, 32, 32);
        };
        const auto fine = mosaic(6), coarse = mosaic(48);
        ok &= Expect(fine.size() == 1024 && coarse.size() == 1024 && fine[15] != coarse[15],
                     "mosaic strength changes the rendered pixel block size");
    }
    {
        const POINT start{40, 40};
        const auto render = [&](ToolType tool, POINT end) {
            AnnotationEngine engine;
            engine.SetTool(tool);
            engine.OnMouseDown(start);
            engine.OnMouseUp(end);
            return engine.RenderOverlayRgba(nullptr, 0, 0, 100, 100);
        };
        struct ShapeDrag { ToolType tool; POINT freeEnd, snappedEnd; };
        const ShapeDrag drags[]{{ToolType::Rect, {64, 52}, {64, 64}},
                                {ToolType::Ellipse, {24, 65}, {15, 65}},
                                {ToolType::Line, {80, 49}, {81, 40}},
                                {ToolType::Arrow, {24, 25}, {24, 24}},
                                {ToolType::Arrow, {30, 75}, {40, 76}}};
        for (const auto& [tool, freeEnd, snappedEnd] : drags) {
            const auto free = render(tool, freeEnd), snapped = render(tool, snappedEnd);
            AnnotationEngine engine;
            engine.SetTool(tool);
            engine.OnMouseDown(start);
            engine.OnMouseMove(freeEnd);
            const auto preview = [&] { return engine.RenderOverlayRgba(nullptr, 0, 0, 100, 100); };
            ok &= Expect(free != snapped && preview() == free && engine.SetDrawingConstraint(true) &&
                         preview() == snapped && engine.SetDrawingConstraint(false) && preview() == free,
                         "holding or releasing the modifier updates a stationary drag");
            engine.OnMouseUp(freeEnd, true);
            ok &= Expect(preview() == snapped, "mouse release commits the constrained shape");
            if (tool != ToolType::Line && tool != ToolType::Arrow) continue;
            for (bool reverse : {false, true}) {
                const auto segment = [&](POINT end) {
                    AnnotationEngine result;
                    result.SetTool(tool);
                    result.OnMouseDown(reverse ? end : start);
                    result.OnMouseUp(reverse ? start : end);
                    result.SetTool(ToolType::None);
                    return result;
                };
                const auto pixels = [](AnnotationEngine& e) { return e.RenderOverlayRgba(nullptr, 0, 0, 100, 100); };
                const POINT original{72, 72};
                auto edited = segment(original), expected = segment(snappedEnd), plain = segment(freeEnd);
                const auto before = pixels(edited);
                edited.BeginPointerEdit({56,56}, 3);
                edited.OnMouseUp({56,56});
                ok &= Expect(edited.BeginPointerEdit({73,72}, 3), "select segment endpoint off center");
                const POINT grab{freeEnd.x + 1, freeEnd.y};
                edited.OnMouseMove(grab);
                ok &= Expect(edited.SetDrawingConstraint(true) && pixels(edited) == pixels(expected)
                             && edited.SetDrawingConstraint(false) && pixels(edited) == pixels(plain),
                             "modifier toggles endpoint snap in place without reversing the segment");
                edited.OnMouseUp(grab, true);
                ok &= Expect(pixels(edited) == pixels(expected) && edited.Undo() && pixels(edited) == before
                             && edited.Redo() && pixels(edited) == pixels(expected), "endpoint snap survives release and history");
            }
        }
    }
    {
        AnnotationEngine engine;
        engine.SetTool(ToolType::Rect);
        engine.OnMouseDown({8, 8});
        engine.OnMouseUp({28, 28});
        const auto original = engine.RenderOverlayRgba(nullptr, 0, 0, 64, 64);
        ok &= Expect(engine.PointerCursor({18, 8}, 4) == ::LoadCursorW(nullptr, IDC_SIZEALL) &&
                     engine.PointerCursor({18, 18}, 4) == ::LoadCursorW(nullptr, IDC_CROSS),
                     "cursor distinguishes a movable stroke from a drawable hollow interior");
        ok &= Expect(!engine.BeginPointerEdit({18, 18}, 4) && engine.BeginPointerEdit({18, 8}, 4),
                     "unfilled rectangle interior starts a new shape, while its stroke selects it");
        engine.OnMouseUp({18, 8});
        const auto preview = engine.RenderOverlayRgba(nullptr, 0, 0, 64, 64, 4);
        ok &= Expect(preview != original && engine.RenderOverlayRgba(nullptr, 0, 0, 64, 64) == original,
                     "selection handles are visible only in the editing preview");
        ok &= Expect(engine.PointerCursor({28, 28}, 4) == ::LoadCursorW(nullptr, IDC_SIZENWSE) &&
                     engine.PointerCursor({28, 8}, 4) == ::LoadCursorW(nullptr, IDC_SIZENESW),
                     "opposite resize diagonals use their own cursors");
        ok &= Expect(engine.BeginPointerEdit({28, 28}, 4), "drag the rectangle corner handle");
        engine.OnMouseMove({39, 40});
        engine.OnMouseUp({39, 40});
        const auto resized = engine.RenderOverlayRgba(nullptr, 0, 0, 64, 64);
        ok &= Expect(resized != original && engine.Undo() &&
                     engine.RenderOverlayRgba(nullptr, 0, 0, 64, 64) == original && engine.Redo() &&
                     engine.RenderOverlayRgba(nullptr, 0, 0, 64, 64) == resized,
                     "resizing a shape is one undoable action");
        ok &= Expect(engine.BeginPointerEdit({19, 8}, 4), "drag selected rectangle by its stroke");
        engine.OnMouseMove({28, 20});
        engine.CancelPointer();
        ok &= Expect(engine.RenderOverlayRgba(nullptr, 0, 0, 64, 64) == resized,
                     "capture cancellation restores original geometry");
    }
    {
        AnnotationEngine grips;
        grips.SetTool(ToolType::Rect);
        grips.OnMouseDown({10,10});
        grips.OnMouseUp({110,70});
        grips.SetTool(ToolType::None);
        grips.BeginPointerEdit({22,10}, 3);
        grips.OnMouseUp({22,10});
        ok &= Expect(grips.PointerCursor({22,10},3) == LoadCursorW(nullptr, IDC_SIZEALL),
                     "stroke outside the central grip moves the shape");
        for (POINT p : {POINT{10,40}, POINT{110,40}, POINT{60,10}, POINT{60,70}}) {
            const bool horizontal = p.y == 40;
            const POINT end{p.x + 8, p.y + 9};
            ok &= Expect(grips.PointerCursor(p,3) == LoadCursorW(nullptr, horizontal ? IDC_SIZEWE : IDC_SIZENS)
                         && grips.BeginPointerEdit(p,3), "edge grip cursor and hit target");
            grips.OnMouseUp(end);
            const auto pixels = grips.RenderOverlayRgba(nullptr,0,0,130,90);
            ok &= Expect(pixels[(horizontal ? p.y : end.y)*130 + (horizontal ? end.x : p.x)] &&
                         !pixels[p.y*130+p.x] && grips.Undo(), "edge grip only moves the corresponding edge");
        }
    }
    {
        AnnotationEngine shortEdge;
        shortEdge.SetTool(ToolType::Rect);
        shortEdge.OnMouseDown({10,10});
        shortEdge.OnMouseUp({18,60});
        shortEdge.BeginPointerEdit({10,25},5);
        shortEdge.OnMouseUp({10,25});
        ok &= Expect(shortEdge.PointerCursor({14,10},5) == LoadCursorW(nullptr, IDC_SIZENS),
                     "short edge midpoint remains usable between the corners");
    }
    {
        TextShape text({4, 6}, L"Text", RGB(255, 255, 255), 16);
        const auto original = text.Clone();
        const auto bounds = original->Bounds();
        for (int corner = 0; corner < 4; ++corner) {
            const LONG dx = corner & 1 ? 35 : -35, dy = corner & 2 ? 14 : -14;
            text.EditFrom(*original, corner, {dx, dy});
            RECT expected = bounds;
            (corner & 1 ? expected.right : expected.left) += dx;
            (corner & 2 ? expected.bottom : expected.top) += dy;
            const auto actual = text.Bounds();
            ok &= Expect(::EqualRect(&actual, &expected), "text corner follows both drag axes with its opposite corner anchored");
        }
        const auto inkBounds = [](AnnotationShape& shape) {
            constexpr int canvas = 160;
            std::vector<uint32_t> pixels(canvas * canvas);
            {
                Gdiplus::Bitmap bitmap(canvas, canvas, canvas * 4, PixelFormat32bppARGB,
                                       reinterpret_cast<BYTE*>(pixels.data()));
                Gdiplus::Graphics graphics(&bitmap);
                graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
                shape.Draw(graphics, nullptr, 0, 0, canvas, canvas);
            }
            RECT ink{canvas, canvas, 0, 0};
            for (LONG y = 0; y < canvas; ++y) {
                for (LONG x = 0; x < canvas; ++x) {
                    if (!(pixels[y * canvas + x] >> 24)) continue;
                    ink = {(std::min)(ink.left, x), (std::min)(ink.top, y),
                           (std::max)(ink.right, x + 1), (std::max)(ink.bottom, y + 1)};
                }
            }
            return ink;
        };
        text.EditFrom(*original, 3, {40, 0});
        const auto originalInk = inkBounds(*original), widerInk = inkBounds(text);
        ok &= Expect(!::IsRectEmpty(&originalInk) && widerInk.right - widerInk.left > originalInk.right - originalInk.left &&
                     widerInk.top == originalInk.top && widerInk.bottom == originalInk.bottom,
                     "text pixels resize along the dragged axis while the other axis keeps its bounds");
        const EllipseShape ellipse({10, 10}, {90, 60}, RGB(255, 255, 255), 4, false);
        const EllipseShape filled({10, 10}, {90, 60}, RGB(255, 255, 255), 4, true);
        const MosaicShape mosaic({10, 10}, {90, 60});
        ok &= Expect(!ellipse.HitTest({50, 35}, 4) && ellipse.HitTest({50, 10}, 4) &&
                     !ellipse.HitTest({10, 10}, 4) && filled.HitTest({50, 35}, 4) && mosaic.HitTest({50, 35}, 4),
                     "ellipse outlines and solid regions have distinct hit targets");
    }
    // Redirect persistence to an owned, unique test folder; never touch user settings.
    const auto testDirectory = std::filesystem::current_path() / (L"feature-config-" + std::to_wstring(GetCurrentProcessId()));
    if (!std::filesystem::create_directory(testDirectory)) return 1;
    std::wstring oldLocal(32768, L'\0'); DWORD oldLength = GetEnvironmentVariableW(L"LOCALAPPDATA", oldLocal.data(), static_cast<DWORD>(oldLocal.size()));
    oldLocal.resize(oldLength);
    if(!SetEnvironmentVariableW(L"LOCALAPPDATA", testDirectory.c_str()))return 1;
    // Establish isolation before any UI helper can initialize the settings singleton.

    ok &= Expect(VerifyFloatingActionLayout(), "small floating windows keep their overflow button");
    ok &= Expect(SelectionWindowTestAccess::VerifyElementDetection(), "UI Automation detects a button and its containing window");
    ok &= Expect(SelectionWindowTestAccess::VerifyWindowBackdrop(), "fullscreen element padding and compositor backdrop capture");
    ok &= Expect(SelectionWindowTestAccess::VerifyNativeFields(), "light/dark native fields retain values, masking and edit content");
    ok &= Expect(SelectionWindowTestAccess::VerifyCaptureGeometry(), "aspect ratios respect drag direction and screen bounds");
    ok &= Expect(SelectionWindowTestAccess::VerifyFloatingPreviewCallbacks(), "floating previews toggle and stale plugin callbacks are rejected");
    ok &= Expect(ScreenshotFilename(L"%n:%Y/%%", L"Demo").starts_with(L"Demo_") &&
        ScreenshotFilename(L"CON") == L"_CON.png", "filename template escapes invalid Windows file names");
    ok &= Expect(SelectionWindowTestAccess::VerifySelectionPreview(),
                 "translation preview keeps the selection and copies the composed bitmap");
    ok &= Expect(SelectionWindowTestAccess::VerifySelectionPreview(true),
                 "large companion preview stays outside the selection, scrolls, and copies its full image");
    ok &= Expect(SelectionWindowTestAccess::VerifyResultOwnership(),
                 "selection hands off only the bitmap or editable history needed by the destination");
    ok &= Expect(SelectionWindowTestAccess::VerifyDoubleClickText(),
                 "double-click opens the original text and commits changes into the same object");
    {
        HWND target = ::CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"Tooltip test", WS_POPUP,
            -20000, -20000, 44, 44, nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        struct TooltipWindows { HWND owner; HWND popup; } windows{target, nullptr};
        if (target) {
            ToolbarTooltip tooltip;
            ::ShowWindow(target, SW_SHOWNOACTIVATE);
            tooltip.Add(target, target, {0, 0, 40, 40}, L"Rectangle");
            ::SendMessageW(target, WM_MOUSEMOVE, 0, MAKELPARAM(12, 12));
            MSG timer{};
            const auto deadline = ::GetTickCount64() + 1500;
            while (::GetTickCount64() < deadline) {
                if (::PeekMessageW(&timer, target, WM_TIMER, WM_TIMER, PM_REMOVE)) {
                    ::DispatchMessageW(&timer);
                    break;
                }
                ::Sleep(10);
            }
            ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND hwnd, LPARAM value) -> BOOL {
                auto& found = *reinterpret_cast<TooltipWindows*>(value);
                wchar_t name[64]{};
                ::GetClassNameW(hwnd, name, static_cast<int>(std::size(name)));
                if (::GetWindow(hwnd, GW_OWNER) != found.owner || wcscmp(name, L"NskryToolbarTooltip")) return TRUE;
                found.popup = hwnd;
                return FALSE;
            }, reinterpret_cast<LPARAM>(&windows));
            wchar_t prompt[40]{};
            if (windows.popup) ::GetWindowTextW(windows.popup, prompt, static_cast<int>(std::size(prompt)));
            const bool displayed = windows.popup && ::IsWindowVisible(windows.popup) &&
                std::wstring_view(prompt) == L"Rectangle";
            ::SendMessageW(target, WM_MOUSELEAVE, 0, 0);
            ok &= Expect(displayed && !::IsWindowVisible(windows.popup),
                         "hover activates the real tooltip popup and leaving dismisses it");
        } else {
            ok &= Expect(false, "created native tooltip test surface");
        }
        if (target) ::DestroyWindow(target);
    }
    ok &= Expect(SelectionWindowTestAccess::VerifyShapeAndMosaicControls(),
                 "selection groups shape tools and routes its native mosaic slider independently of stroke width");
    std::mutex waitMutex;std::condition_variable_any waitSignal;UpdateTask waitingUpdate;
    ok &= Expect(waitingUpdate.Start([&](std::stop_token stop){
        std::unique_lock lock(waitMutex);waitSignal.wait(lock,stop,[]{return false;});return UpdateTaskResult{};
    },{}),"background wait starts without blocking UI");
    ok &= Expect(InputPageTestAccess::Verify(),"display/record/type/delete, blur cancellation, plugin sections, jump pulse and virtual rows");
    for (UINT dpi : {96, 120, 144, 192}) {
        const RECT display{-920, -560, -120, -40}, selection{-800, -180, -180, -70};
        const std::vector<int> widths(7, ::MulDiv(44, dpi, 96));
        const auto rectangles = LayoutSelectionToolbar(widths, selection, display, 5, dpi);
        ok &= Expect(rectangles.size() == widths.size() && std::all_of(rectangles.begin(), rectangles.end(),
            [&](RECT r) {
                return r.left >= display.left && r.right <= display.right && r.top >= display.top &&
                    r.bottom <= display.bottom && (r.bottom - r.top) == ::MulDiv(32, dpi, 96);
            }), "toolbar stays in negative-coordinate work area at 100, 125, 150 and 200 percent DPI");
    }
    ok &= Expect(SelectionWindowTestAccess::VerifyOverflow(), "selection overflow preserves copy, plugin order and keyboard activation");
    ok &= Expect(SelectionWindowTestAccess::VerifyCancelIcon(), "close icon to the left of copy cancels without capturing");
    ok &= Expect(SettingsWindowTestAccess::VerifyPluginRestart(), "restart dialog routes both buttons and only restarts on request");
    {
        // A plug-in supplies only the path. Paint the Core line and the same
        // manifest geometry to prove weight, placement and DPI are identical.
        const PluginToolbarIcon line{{{3, 13}, {13, 3}}};
        bool identical = true;
        for (const UINT dpi : {96u, 120u, 144u, 192u}) {
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), 64, -64, 1, 32, BI_RGB};
            HDC dc = CreateCompatibleDC(nullptr);
            void* pixels{};
            const auto bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
            if (!dc || !bmp || !pixels) {
                if (bmp) DeleteObject(bmp);
                if (dc) DeleteDC(dc);
                identical = false;
                continue;
            }
            const auto old = SelectObject(dc, bmp);
            PatBlt(dc, 0, 0, 64, 64, WHITENESS);
            DrawCenteredEditorIcon(dc, {0, 0, 64, 64}, EditorIcon::Line, dpi, RGB(32, 32, 32));
            GdiFlush();
            std::array<uint32_t, 64 * 64> core{};
            std::memcpy(core.data(), pixels, sizeof(core));
            PatBlt(dc, 0, 0, 64, 64, WHITENESS);
            DrawPluginToolbarIcon(dc, {0, 0, 64, 64}, line, dpi, RGB(32, 32, 32));
            GdiFlush();
            identical &= std::memcmp(core.data(), pixels, sizeof(core)) == 0;
            SelectObject(dc, old);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        ok &= Expect(identical, "Core and plugin icons use identical viewport, weight and color at four DPIs");
    }
    ok &= Expect(SelectionWindowTestAccess::VerifyConnectedGroups(), "toolbar groups touch without a layout gap");
    ok &= Expect(SelectionWindowTestAccess::Verify(), "desktop drag, corner flips, release endpoint, empty click and window snap");
    ok &= Expect(SelectionWindowTestAccess::VerifyNumbers(), "number labels and styles survive deletion, history and cuts");
    ok &= Expect(SelectionWindowTestAccess::VerifyDeleteAnnotation(), "Delete removes only the selected annotation and is undoable");
    ok &= Expect(MonitorControllerTestAccess::Verify(), "event controller focus/menu/override/release/resume/source destruction");
    waitingUpdate.Cancel();waitingUpdate.Shutdown();
    if(std::filesystem::path(SettingsManager::Instance().SettingsPath()).parent_path()!=testDirectory/L"Nskry"/L"config")return 1;
    auto& manager = SettingsManager::Instance(); manager.Load();
    {
        std::ofstream output(std::filesystem::path(manager.SettingsPath()),std::ios::binary|std::ios::trunc);
        output << R"({"hotkeys":{},"general":{"future_setting":42},"capture":{"default_save_directory":"future path"},
            "updates":{"check_automatically":false,"include_prerelease":true},"future":{"items":[true,null,7]}})";
    }
    ok &= Expect(manager.Load(),"future configuration fields do not block known settings");
    auto stored = manager.GetUserSettings(); stored.hideMonitorOnSourceFocus = true;
    stored.capture.detectElements = true;
    stored.capture.pipCorner = 1;
    stored.capture.pipReturnOnDoubleClick = true;
    stored.capture.floatingHoverFade = true;
    stored.capture.floatingFadeDelay = 750;
    stored.capture.floatingFadeOpacity = 55;
    stored.capture.snapPaddingEnabled = true;
    stored.capture.snapPadding = 10;
    stored.capture.numberStyle = 1;
    stored.capture.snapBackdropEnabled = true;
    stored.capture.snapBackdropColor = 0x354F44;
    stored.capture.snapPaddingToolbar = true;
    stored.capture.filenameTemplate = L"%n-%Y%m%d-%t";
    stored.interaction.defaultShape = DefaultShape::Line;
    stored.language = L"zh-CN";
    stored.visuals.shadowEnabled = true; stored.visuals.cornersEnabled = true;
    stored.visuals.cornerMode = CornerMode::Percent; stored.visuals.cornerPercent = 11;
    stored.interaction.dashed=true;stored.interaction.borderWidth=6;stored.interaction.borderOpacity=42;
    stored.interaction.cutStyle=1;stored.interaction.cutEdges=true;stored.interaction.cursors[2].style=CursorStyle::Cross;
    stored.shortcuts[L"core.monitor"]=L"Ctrl+Alt+M";stored.shortcuts[L"plugin.nskry-ocr.launch"]=L"Ctrl+Alt+O";
    manager.SetUserSettings(stored);
    ok &= Expect(manager.Save() && manager.Load() && manager.GetUserSettings().hideMonitorOnSourceFocus &&
        manager.GetUserSettings().capture == stored.capture &&
        manager.GetUserSettings().language == L"zh-CN" && manager.GetUserSettings().visuals == stored.visuals && manager.GetUserSettings().interaction==stored.interaction &&
        manager.GetHotkey(L"core.monitor")==L"Ctrl+Alt+M" && manager.GetHotkey(L"plugin.nskry-ocr.launch")==L"Ctrl+Alt+O",
        "atomic settings round trip including all input/custom visual values");
    {
        json::Value saved;unsigned future=0;std::wstring path;bool autoCheck=true;
        ok &= Expect(json::ParseUtf8File(manager.SettingsPath(),saved) && saved.Find(L"general") &&
            saved.Find(L"general")->GetUnsigned(L"future_setting",future) && future==42 && saved.Find(L"capture") &&
            saved.Find(L"capture")->GetString(L"default_save_directory",path) && path==L"future path" &&
            saved.Find(L"updates") && saved.Find(L"updates")->GetBool(L"check_automatically",autoCheck) && !autoCheck &&
            saved.Find(L"future"),"saving preserves reserved and unknown configuration sections");
    }
    {
        BITMAPINFO image{};image.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);image.bmiHeader.biWidth=32;image.bmiHeader.biHeight=-32;
        image.bmiHeader.biPlanes=1;image.bmiHeader.biBitCount=32;void* data{};
        HBITMAP bitmap=CreateDIBSection(nullptr,&image,DIB_RGB_COLORS,&data,nullptr,0);HDC dc=CreateCompatibleDC(nullptr);
        auto previous=SelectObject(dc,bitmap);std::fill_n(static_cast<unsigned long*>(data),32*32,0xffffffffUL);
        auto settings=stored;settings.interaction.cutStyle=0;settings.interaction.cutEdges=false;
        settings.interaction.cutColor=RGB(0,0,0);settings.interaction.cutOpacity=50;manager.SetUserSettings(settings);
        CutPreview(dc,{8,8,24,24},false);auto sample=GetPixel(dc,16,16);
        ok &= Expect(GetRValue(sample)>=126 && GetRValue(sample)<=129 && GetGValue(sample)==GetRValue(sample) && GetPixel(dc,2,2)==RGB(255,255,255),"cut mask alpha blends only the chosen strip");
        SelectObject(dc,previous);DeleteObject(bitmap);DeleteDC(dc);manager.SetUserSettings(stored);
    }
    SetEnvironmentVariableW(L"LOCALAPPDATA", oldLocal.empty() ? nullptr : oldLocal.c_str());
    std::filesystem::remove(testDirectory / L"Nskry" / L"config" / L"settings.json");
    std::filesystem::remove(testDirectory / L"Nskry" / L"config");
    std::filesystem::remove(testDirectory / L"Nskry"); std::filesystem::remove(testDirectory);
    int networkCalls = 0, pluginSettingsCalls = 0;
    SettingsWindowServices services;
    services.getSettings = [&] { return manager.GetUserSettings(); };
    services.getShortcuts = [] {
        auto rows = CoreShortcuts();
        for (int i = 0; i < 9; ++i) {
            const auto number = std::to_wstring(i + 1);
            rows.push_back({L"plugin.test.jump" + number, L"Test shortcut " + number, L"", L"test", L"Test plugin",
                            input::Kind::Global, false, true});
        }
        return rows;
    };
    services.applySettings = [&](const UserSettings &next, std::wstring &) {
        manager.SetUserSettings(next);
        return true;
    };
    services.getPlugins = [] {
        SettingsPluginItem item;
        item.id = L"org.example.image"; item.name = L"Test image plugin";
        item.description = L"Plugin description from manifest only";
        for (int i = 0; i < 40; ++i)
            item.description += L"\r\nAdditional lines for the independently scrollable plugin description.";
        item.author = L"Test author";
        item.version = L"1.0.0"; item.status = L"Enabled - Not loaded"; item.loadPolicy = L"on_demand";
        item.hasSettings = true;
        return std::vector<SettingsPluginItem>{item};
    };
    services.showPluginSettings = [&](const std::wstring &id, HWND owner) {
        ++pluginSettingsCalls;
        return id == L"org.example.image" && owner;
    };
    UpdateTask::Completion pendingUpdate;int updateCancels=0;
    services.checkPluginUpdates = [&](UpdateTask::Completion completion) { ++networkCalls;pendingUpdate=std::move(completion);return true; };
    services.cancelPluginUpdate=[&]{++updateCancels;};
    SettingsWindow settings(std::move(services), [&] { closed = true; });
    settings.Show(nullptr);
    HWND window = OwnWindow(L"NskrySettings");
    ok &= Expect(window != nullptr, "settings created");
    HWND tabs = GetDlgItem(window, 100);
    const auto viewport = [&] { return GetDlgItem(window, 131); };
    const auto page = [&] { return GetDlgItem(viewport(), 132); };
    const auto control = [&](int id) { return GetDlgItem(page(), id); };
    ok &= Expect(!control(106) && !control(313) && IsWindowVisible(control(311)),
                 "filename template is on General without a dialog or token menu");
    const auto click = [&](int id) { SendMessageW(control(id), BM_CLICK, 0, 0); };
    const auto initialCapture = manager.GetUserSettings().capture;
    ok &= Expect(SendMessageW(control(316), CB_GETCURSEL, 0, 0) == 1, "stored number style");
    SendMessageW(control(316), CB_SETCURSEL, 2, 0);
    SendMessageW(page(), WM_COMMAND, MAKEWPARAM(316, CBN_SELCHANGE), LPARAM(control(316)));
    if (!initialCapture.snapPaddingEnabled) click(303);
    if (!initialCapture.snapBackdropEnabled) click(304);
    if (!initialCapture.floatingHoverFade) click(302);
    ok &= Expect(IsWindowEnabled(control(307)) && IsWindowEnabled(control(308)) &&
                 IsWindowEnabled(control(309)) && IsWindowEnabled(control(310)), "inline dependencies");
    SetWindowTextW(control(307), L"");
    SetWindowTextW(control(311), L"SCR-XX-end");
    SendMessageW(control(311), EM_SETSEL, 4, 6);
    click(350); click(351); click(352);
    ok &= Expect(Text(control(311)) == L"SCR-%Y%m%d-end" &&
                 Text(control(312)).find(ScreenshotFilename(L"SCR-%Y%m%d-end")) != std::wstring::npos,
                 "repeated inline token insertion replaces selection and updates preview");
    for (int i = 0; i < int(std::size(FilenameTokenOptions)); ++i)
        ok &= Expect(IsWindowVisible(control(350 + i)), "token is visible without a dropdown");
    SetWindowTextW(control(311), std::wstring(159, L'x').c_str());
    SendMessageW(control(311), EM_SETSEL, 159, 159);
    click(350);
    ok &= Expect(Text(control(311)).size() == 159, "no partial token at length limit");
    click(314);
    ok &= Expect(Text(control(311)) == CapturePreferences{}.filenameTemplate, "reset filename");
    SetWindowTextW(control(311), L"SCR-%Y%m%d");
    ok &= Expect(!FindWindowExW(page(), nullptr, L"NskryInteractionPage", nullptr) && !control(140),
                 "inactive appearance controls are not created at startup");
    NMHDR firstVisit{tabs, 100, TCN_SELCHANGE};
    TabCtrl_SetCurSel(tabs, 5);
    SendMessageW(window, WM_NOTIFY, 100, LPARAM(&firstVisit));
    const auto interaction = ::FindWindowExW(page(), nullptr, L"NskryInteractionPage", nullptr);
    const auto shapeControl = ::GetDlgItem(interaction, 51);
    ok &= Expect(shapeControl && ::SendMessageW(shapeControl, CB_GETCURSEL, 0, 0) == static_cast<int>(DefaultShape::Line),
                 "annotation settings show the stored default shape");
    ::SendMessageW(shapeControl, CB_SETCURSEL, static_cast<int>(DefaultShape::Ellipse), 0);
    TabCtrl_SetCurSel(tabs, 0);
    SendMessageW(window, WM_NOTIFY, 100, LPARAM(&firstVisit));
    HWND language = control(105);
    SendMessageW(language, CB_SETCURSEL, 2, 0);
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(105, CBN_SELCHANGE), LPARAM(language));
    ok &= Expect(IsWindowEnabled(GetDlgItem(window, 130)), "changing language marks settings dirty");
    SendMessageW(window, WM_COMMAND, 130, LPARAM(GetDlgItem(window, 130)));
    ok &= Expect(manager.GetUserSettings().language == L"en" && Text(window) == L"Nscry Settings" &&
                 manager.GetUserSettings().interaction.defaultShape == DefaultShape::Ellipse &&
                 !IsWindowEnabled(GetDlgItem(window, 130)), "applying saves the default shape and refreshes language");
    ok &= Expect(manager.GetUserSettings().capture.filenameTemplate == L"SCR-%Y%m%d" &&
                 manager.GetUserSettings().capture.numberStyle == 2 &&
                 SendMessageW(control(316), CB_GETCURSEL, 0, 0) == 2 &&
                 manager.GetUserSettings().capture.snapPadding == initialCapture.snapPadding &&
                 Text(control(311)) == L"SCR-%Y%m%d", "template survives apply and language rebuild");
    tabs = GetDlgItem(window, 100);
    SetWindowPos(window, nullptr, 0, 0, 420, 380, SWP_NOMOVE | SWP_NOZORDER);
    RECT rail{}, view{}, railClient{}, previous{};
    GetWindowRect(tabs, &rail);
    GetWindowRect(viewport(), &view);
    GetClientRect(tabs, &railClient);
    bool vertical = rail.right <= view.left;
    for (int i = 0; i < TabCtrl_GetItemCount(tabs); ++i) {
        RECT item{};
        vertical &= TabCtrl_GetItemRect(tabs, i, &item) && item.top >= previous.bottom &&
                    item.left >= 0 && item.right <= railClient.right && item.bottom <= railClient.bottom &&
                    item.right - item.left > item.bottom - item.top;
        previous = item;
    }
    ok &= Expect(vertical, "all six navigation items fit in a single column to the left of the content");
    const LPARAM lastItem = MAKELPARAM((previous.left + previous.right) / 2, (previous.top + previous.bottom) / 2);
    SendMessageW(tabs, WM_LBUTTONDOWN, MK_LBUTTON, lastItem);
    SendMessageW(tabs, WM_LBUTTONUP, 0, lastItem);
    ok &= Expect(TabCtrl_GetCurSel(tabs) == 5 && IsWindowVisible(::FindWindowExW(page(), nullptr, L"NskryInteractionPage", nullptr)),
                 "clicking the last sidebar item opens input appearance");
    SendMessageW(tabs, WM_KEYDOWN, VK_UP, 0);
    ok &= Expect(TabCtrl_GetCurSel(tabs) == 4 && IsWindowVisible(control(140)),
                 "Up arrow switches to the preceding sidebar page");
    SendMessageW(tabs, WM_KEYDOWN, VK_HOME, 0);
    ok &= Expect(TabCtrl_GetCurSel(tabs) == 0 && IsWindowVisible(control(101)),
                 "Home returns to General from the sidebar");
    RECT headerBefore{}, footerBefore{}, generalBefore{}, headerAfter{}, footerAfter{}, generalAfter{};
    GetWindowRect(tabs, &headerBefore);
    GetWindowRect(GetDlgItem(window, 130), &footerBefore);
    GetWindowRect(control(101), &generalBefore);
    SendMessageW(viewport(), WM_VSCROLL, SB_BOTTOM, 0);
    GetWindowRect(tabs, &headerAfter);
    GetWindowRect(GetDlgItem(window, 130), &footerAfter);
    GetWindowRect(control(101), &generalAfter);
    ok &= Expect(EqualRect(&headerBefore, &headerAfter) && EqualRect(&footerBefore, &footerAfter) &&
                 generalAfter.top < generalBefore.top && ::IsChild(viewport(), control(101)),
                 "General settings and shortcuts scroll inside the page, with fixed navigation and Apply");
    const HWND shortcuts = page();
    const HWND firstJump = GetDlgItem(shortcuts, 107);
    const HWND secondJump = GetNextDlgTabItem(window, firstJump, FALSE);
    HWND lastJump{};
    for (auto item = GetWindow(shortcuts, GW_CHILD); item; item = GetWindow(item, GW_HWNDNEXT))
        if (GetDlgCtrlID(item) == 107) lastJump = item;
    ok &= Expect(lastJump && InClient(viewport(), lastJump), "one General scrollbar reaches inline plugin bindings");
    if (lastJump) {
        RECT before{}, after{};
        GetWindowRect(lastJump, &before);
        MSG wheel{};
        wheel.hwnd = lastJump;
        wheel.message = WM_MOUSEWHEEL;
        wheel.wParam = MAKEWPARAM(0, WHEEL_DELTA);
        wheel.lParam = MAKELPARAM((before.left + before.right) / 2, (before.top + before.bottom) / 2);
        const bool handled = settings.HandleInput(wheel);
        GetWindowRect(lastJump, &after);
        ok &= Expect(handled && after.top > before.top && InClient(shortcuts, lastJump),
                     "the wheel over a shortcut moves the whole General page");
    }
    SendMessageW(viewport(), WM_VSCROLL, SB_TOP, 0);
    SetFocus(firstJump);
    MSG jumpTab{};
    jumpTab.hwnd = firstJump;
    jumpTab.message = WM_KEYDOWN;
    jumpTab.wParam = VK_TAB;
    ok &= Expect(secondJump && settings.HandleInput(jumpTab) && GetFocus() == secondJump && InClient(viewport(), secondJump),
                 "Tab exposes the next shortcut using the page scrollbar");
    SendMessageW(viewport(), WM_VSCROLL, SB_BOTTOM, 0);
    if (lastJump) SendMessageW(lastJump, BM_CLICK, 0, 0);
    ok &= Expect(TabCtrl_GetCurSel(tabs) == 0 && Text(lastJump) == L"Press keys…", "plugin binding records in place");
    SendMessageW(lastJump, WM_KEYDOWN, VK_F8, 0);
    SendMessageW(lastJump, WM_KEYUP, VK_F8, 0);
    ok &= Expect(Text(lastJump) == L"F8", "inline recording updates key caption");
    NMHDR nav{tabs, 100, TCN_SELCHANGE};
    TabCtrl_SetCurSel(tabs, 1);
    SendMessageW(window, WM_NOTIFY, 100, LPARAM(&nav));
    SetWindowTextW(control(108), L"f8");
    const HWND list = FindWindowExW(page(), nullptr, L"NskryInputPage", nullptr);
    ok &= Expect(FindWindowExW(list, nullptr, L"BUTTON", L"F8") &&
                 !FindWindowExW(list, nullptr, L"BUTTON", L"Ctrl+Z"), "search finds unsaved inline changes");
    SetWindowTextW(control(108), L"");
    TabCtrl_SetCurSel(tabs, 0);
    SendMessageW(window, WM_NOTIFY, 100, LPARAM(&nav));
    ok &= Expect(Text(lastJump) == L"F8", "round trip preserves inline edits");
    SendMessageW(window, WM_COMMAND, 130, LPARAM(GetDlgItem(window, 130)));
    ok &= Expect(manager.GetUserSettings().shortcuts[L"plugin.test.jump9"] == L"F8", "inline recording applies to the plugin shortcut");
    SetWindowPos(window, nullptr, 0, 0, 864, 640, SWP_NOMOVE | SWP_NOZORDER);
    TabCtrl_SetCurSel(tabs, 4);
    NMHDR effects{tabs, 100, TCN_SELCHANGE}; SendMessageW(window, WM_NOTIFY, 100, reinterpret_cast<LPARAM>(&effects));
    for (int id : {140,141,142,143,144,149,150,151,152,153,154})
        ok &= Expect(InClient(window, control(id)) && IsWindowVisible(control(id)), "effects controls fit default client");
    SetWindowPos(window, nullptr, 0, 0, 420, 380, SWP_NOMOVE | SWP_NOZORDER);
    SCROLLINFO horiz{sizeof(horiz), SIF_RANGE | SIF_PAGE};
    SCROLLINFO vert{sizeof(vert), SIF_RANGE | SIF_PAGE};
    GetScrollInfo(viewport(), SB_HORZ, &horiz);
    GetScrollInfo(viewport(), SB_VERT, &vert);
    SendMessageW(viewport(), WM_VSCROLL, SB_BOTTOM, 0);
    ok &= Expect(horiz.nPage > static_cast<UINT>(horiz.nMax) && vert.nPage < static_cast<UINT>(vert.nMax) &&
                 InClient(window, GetDlgItem(window, 130)), "narrow effects reflow vertically and keep Apply in view");
    TabCtrl_SetCurSel(tabs, 5);
    SendMessageW(window, WM_NOTIFY, 100, reinterpret_cast<LPARAM>(&effects));
    const auto inputStyle = ::FindWindowExW(page(), nullptr, L"NskryInteractionPage", nullptr);
    ok &= Expect(InClient(inputStyle, GetDlgItem(inputStyle, 51)),
                 "shape selector fits within the narrow input appearance layout");
    SetFocus(GetDlgItem(inputStyle, 34));
    for (int i = 0; i < 2 && GetFocus() != GetDlgItem(inputStyle, 50); ++i) {
        MSG tab{};
        tab.hwnd = GetFocus();
        tab.message = WM_KEYDOWN;
        tab.wParam = VK_TAB;
        settings.HandleInput(tab);
    }
    const auto reset = GetDlgItem(inputStyle, 50);
    if (GetFocus() != reset || !InClient(inputStyle, reset)) {
        RECT bounds{}, client{};
        GetWindowRect(reset, &bounds);
        MapWindowPoints(HWND_DESKTOP, inputStyle, reinterpret_cast<POINT*>(&bounds), 2);
        GetClientRect(inputStyle, &client);
        std::cerr << "Input appearance focus=" << GetDlgCtrlID(GetFocus()) << ", reset bounds="
                  << bounds.left << ',' << bounds.top << ',' << bounds.right << ',' << bounds.bottom
                  << ", client=" << client.right << 'x' << client.bottom << '\n';
    }
    ok &= Expect(GetFocus() == reset && InClient(inputStyle, reset),
                 "tab navigation scrolls the reset action into view");
    SetFocus(tabs);
    SetWindowPos(window, nullptr, 0, 0, 864, 640, SWP_NOMOVE | SWP_NOZORDER);
    SendMessageW(viewport(), WM_HSCROLL, SB_LEFT, 0);
    SendMessageW(viewport(), WM_VSCROLL, SB_TOP, 0);
    TabCtrl_SetCurSel(tabs, 2);
    NMHDR selected{tabs, 100, TCN_SELCHANGE}; SendMessageW(window, WM_NOTIFY, 100, reinterpret_cast<LPARAM>(&selected));
    ok &= Expect(Text(control(125)).find(L"Plugin description from manifest only") != std::wstring::npos, "selected plugin description shown");
    ok &= Expect(Text(control(125)).find(UiText(L"Local / unverified", L"本地安装／未经验证")) != std::wstring::npos, "source does not imply certified publisher");
    RECT contentBefore{}, contentAfter{};
    GetWindowRect(page(), &contentBefore);
    SendMessageW(control(125), EM_LINESCROLL, 0, 8);
    GetWindowRect(page(), &contentAfter);
    ok &= Expect(SendMessageW(control(125), EM_GETFIRSTVISIBLELINE, 0, 0) > 0 &&
                 EqualRect(&contentBefore, &contentAfter), "plugin description scrolls inside its own control");

    for (int id : {120, 121, 122, 123, 124, 125, 126, 127, 128})
        ok &= Expect(InClient(window, control(id)) && IsWindowVisible(control(id)), "plugin controls fit default client");
    SetWindowPos(window, nullptr, 0, 0, 1000, 800, SWP_NOMOVE | SWP_NOZORDER);
    for (int id : {120, 125, 126, 127, 128}) ok &= Expect(InClient(window, control(id)), "resized plugin controls fit");
    ok &= Expect(pluginSettingsCalls == 0 && IsWindowEnabled(control(128)), "plugin settings metadata discovery is inert");
    SendMessageW(window, WM_COMMAND, 128, LPARAM(control(128)));
    ok &= Expect(pluginSettingsCalls == 1, "plugin settings opens only on explicit click");
    ok &= Expect(networkCalls == 0, "opening plugins page does not request updates");
    SendMessageW(window,WM_COMMAND,124,LPARAM(control(124)));
    auto stale=pendingUpdate;
    ok &= Expect(Text(control(124))==UiText(L"Cancel update", L"取消更新") && !IsWindowEnabled(control(123)),"active task UI and commit exclusion");
    SendMessageW(window,WM_COMMAND,124,LPARAM(control(124)));
    UpdateTaskResult late;late.message=L"stale response";stale(late);
    ok &= Expect(updateCancels==1 && Text(control(125)).find(L"stale response")==std::wstring::npos,"cancel ignores stale completion");
    SendMessageW(window,WM_COMMAND,124,LPARAM(control(124)));
    SendMessageW(window, WM_CLOSE, 0, 0);
    pendingUpdate(late);
    ok &= Expect(updateCancels==2,"close cancels active work and ignores late callback");
    ok &= Expect(closed && !OwnWindow(L"NskrySettings"), "settings destroyed on close");

    // Core editing is available with no plugin runtime or registry at all.
    BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = 120; info.bmiHeader.biHeight = -80;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
    void* pixels{}; HBITMAP bitmap = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    for (unsigned i = 0; i < 120 * 80; ++i) static_cast<unsigned long*>(pixels)[i] = i;
    bool copied = false, saved = false, editorClosed = false;
    const auto containsInk = [](HBITMAP bitmap, int width, int height) {
        if (!bitmap || width != 120 || height != 80) return false;
        HDC dc = CreateCompatibleDC(nullptr);
        const auto old = SelectObject(dc, bitmap);
        const auto pixel = GetPixel(dc, 50, 24);
        SelectObject(dc, old);
        DeleteDC(dc);
        return pixel == RGB(0,122,255);
    };
    LongImageCropWindow editor(bitmap, 120, 80,
        [&] { editorClosed = true; }, {}, [&](HWND, HBITMAP b, int width, int height) {
            copied = containsInk(b, width, height);
            return copied;
        }, [&](HWND, HBITMAP b, int width, int height) {
            saved = containsInk(b, width, height);
            return false; // Cancel to keep editing.

        });
    ok &= Expect(editor.Show(nullptr), "core editor works without OCR or scroll installed");
    ok &= Expect(ImageEditorTestAccess::Verify(editor), "GDI strip export matches every source pixel and restores original on undo");
    ok &= Expect(ImageEditorTestAccess::VerifyStripHistory(), "mixed annotation cut history restores exact geometry and branches");
    ok &= Expect(ImageEditorTestAccess::VerifyAnnotations(editor), "direct editor annotations, cuts and text editing");
    HWND crop = OwnWindow(L"NskryLongImageCropWindow");
    ok &= Expect(crop && !GetDlgItem(crop, 5), "no plugin action button without plugins");
    SendMessageW(crop, WM_COMMAND, 7, 0);
    ok &= Expect(saved && IsWindowVisible(crop), "save sees the ink and cancel preserves the editor");
    SendMessageW(crop, WM_COMMAND, 6, 0);
    ok &= Expect(copied, "copy sees the same ink at the original dimensions");
    SendMessageW(crop, WM_CLOSE, 0, 0);
    ok &= Expect(editorClosed, "core crop closes without plugin");
    HBITMAP pinBitmap = CreateBitmap(120, 80, 1, 32, nullptr);
    PinWindow pin(pinBitmap, 120, 80, {}, {}, {60, 60, 230, 170});
    ok &= Expect(pin.ShowInEditMode(), "small fixed image can enter annotation mode");
    RECT expanded{};
    GetWindowRect(pin.Hwnd(), &expanded);
    ok &= Expect(expanded.right - expanded.left > 170 && expanded.bottom - expanded.top > 110,
                 "annotation controls fit by temporarily expanding a small fixed image");
    IAccessible* annotation = nullptr;
    if (SUCCEEDED(::AccessibleObjectFromWindow(pin.Hwnd(), OBJID_CLIENT, IID_IAccessible,
        reinterpret_cast<void**>(&annotation))) && annotation) {
        LONG count{};
        ok &= Expect(SUCCEEDED(annotation->get_accChildCount(&count)) && count > 8,
                     "fixed image annotation commands are visible to assistive tools");
        VARIANT child{};
        child.vt = VT_I4;
        child.lVal = 1;
        LONG x{}, y{}, width{}, height{}, movedX{}, movedY{};
        const bool located = annotation->accLocation(&x, &y, &width, &height, child) == S_OK;
        const bool moved = ::SetWindowPos(pin.Hwnd(), nullptr, expanded.left + 36, expanded.top + 24,
                                          0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
        VARIANT hit{};
        ok &= Expect(located && moved &&
                     annotation->accLocation(&movedX, &movedY, &width, &height, child) == S_OK &&
                     movedX == x + 36 && movedY == y + 24 &&
                     annotation->accHitTest(movedX + width / 2, movedY + height / 2, &hit) == S_OK &&
                     hit.vt == VT_I4 && hit.lVal == child.lVal,
                     "fixed annotation accessibility follows a move without rebuilding the toolbar");
        ::VariantClear(&hit);
        ::SetWindowPos(pin.Hwnd(), nullptr, expanded.left, expanded.top, 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        annotation->Release();
    } else {
        ok &= Expect(false, "fixed image annotation toolbar publishes accessibility");
    }
    SendMessageW(pin.Hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    SendMessageW(pin.Hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
    RECT restored{};
    GetWindowRect(pin.Hwnd(), &restored);
    ok &= Expect(restored.right - restored.left == 170 && restored.bottom - restored.top == 110,
                 "leaving annotation restores the original fixed image bounds");

    {
        AnnotationEngine marks;
        marks.CommitText({20, 10}, {}, L"Pinned text");
        PinWindow editable(CreateBitmap(120, 80, 1, 32, nullptr), 120, 80, {}, {},
                           {60, 60, 400, 280}, {}, std::move(marks));
        const bool opened = editable.ShowInEditMode();
        IAccessible* toolbar = nullptr;
        bool applied = false;
        if (opened && SUCCEEDED(::AccessibleObjectFromWindow(editable.Hwnd(), OBJID_CLIENT, IID_IAccessible,
            reinterpret_cast<void**>(&toolbar))) && toolbar) {
            LONG count{};
            toolbar->get_accChildCount(&count);
            for (LONG index = 1; index <= count; ++index) {
                VARIANT child{};
                child.vt = VT_I4;
                child.lVal = index;
                BSTR label = nullptr;
                toolbar->get_accName(child, &label);
                const bool done = label && (!wcscmp(label, L"Done") || !wcscmp(label, L"完成"));
                ::SysFreeString(label);
                if (!done) continue;
                MSG command{};
                if (SUCCEEDED(toolbar->accDoDefaultAction(child)) &&
                    ::PeekMessageW(&command, editable.Hwnd(), ToolbarAccessibility::InvokeMessage,
                                   ToolbarAccessibility::InvokeMessage, PM_REMOVE)) {
                    ::DispatchMessageW(&command);
                    applied = true;
                }
                break;
            }
            toolbar->Release();
        }
        const bool reopened = applied && editable.ShowInEditMode();
        RECT viewport{};
        if (reopened) ::GetClientRect(editable.Hwnd(), &viewport);
        if (reopened) ::SendMessageW(editable.Hwnd(), WM_LBUTTONDBLCLK, MK_LBUTTON,
            MAKELPARAM(::MulDiv(26, viewport.right, 120), ::MulDiv(16, viewport.bottom, 80)));
        const auto textEdit = reopened ? ::GetDlgItem(editable.Hwnd(), 102) : nullptr;
        wchar_t text[40]{};
        if (textEdit) ::GetWindowTextW(textEdit, text, static_cast<int>(std::size(text)));
        ok &= Expect(textEdit && std::wstring_view(text) == L"Pinned text",
                     "after applying and reopening a pin, the original annotation is still editable");
    }

    ImageActions actions;
    ok &= Expect(!ChooseImageAction(nullptr, actions), "no empty action selection");
    actions.push_back({L"org.thirdparty.action", L"Different translated label", [](HBITMAP, int, int, RECT, HWND) {}});
    ok &= Expect(ChooseImageAction(nullptr, actions) == 0, "single non-OCR third-party action works without special ID");
    const DWORD gdiBefore = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    const DWORD userBefore = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    std::vector<double> shadowTimings;
    for (int i = 0; i < 30; ++i) {
        HWND owner = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"test-only", WS_POPUP,
                                      -20000, -20000, 240, 160, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        ShowWindow(owner, SW_SHOWNOACTIVATE);
        {
            WindowVisualStyle style(owner); WindowVisualSettings visual;
            ok &= Expect(style.SetSettings(visual) && style.ShadowBytes() == 0, "disabled effects allocate no shadow");
            visual.shadowEnabled = visual.cornersEnabled = true; visual.cornerMode = CornerMode::Fixed;
            const auto began = std::chrono::steady_clock::now();
            ok &= Expect(style.SetSettings(visual) && style.ShadowBytes() > 0 && style.ShadowBytes() < 240 * 160 * 4,
                "thin shadow surfaces smaller than full content surface");
            shadowTimings.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now() - began).count());
            const unsigned generations = style.GenerationCount();
            SetWindowPos(owner, nullptr, -19990, -19990, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); style.Sync();
            ok &= Expect(style.GenerationCount() == generations, "pure movement does not generate shadow pixels");
            ShowWindow(owner, SW_HIDE); style.Sync(); ShowWindow(owner, SW_SHOWNOACTIVATE); style.Sync();
            ok &= Expect(style.GenerationCount() == generations, "hide and restore reuse shadow cache");
            style.BeginSizeMove(); SetWindowPos(owner, nullptr, 0, 0, 260, 180, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            style.Sync(); ok &= Expect(style.GenerationCount() == generations, "interactive resize defers generation");
            style.EndSizeMove(); ok &= Expect(style.GenerationCount() == generations + 1, "resize finish regenerates once");
            visual.shadowEnabled = visual.cornersEnabled = false;
            ok &= Expect(style.SetSettings(visual) && style.ShadowBytes() == 0, "disable releases shadow surfaces");
        }
        DestroyWindow(owner);
    }
    ok &= Expect(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) <= gdiBefore + 1 &&
                 GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) <= userBefore + 1, "no GDI/USER growth after 30 visual lifecycles");
    std::sort(shadowTimings.begin(), shadowTimings.end());
    std::cout << "shadow generation (240x160, 30 samples) p50=" << shadowTimings[15] << "ms p95=" << shadowTimings[28] << "ms\n";
    return ok ? 0 : 1;
}
