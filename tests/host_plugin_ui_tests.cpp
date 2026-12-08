#include <oleacc.h>
#include <windows.h>
#include <commctrl.h>
#include "ui/settings/settings_window.h"
#include "ui/resources/resource.h"
#include "ui/long_image_crop_window.h"
#include "ui/image_action.h"
#include "ui/selection_window.h"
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
struct InputPageTestAccess {
    static bool Verify() {
        HWND parent=CreateWindowExW(0,L"STATIC",L"input UI test",WS_POPUP,0,0,660,400,nullptr,nullptr,nullptr,nullptr);
        bool suspended=false;int transitions=0;bool ok=true;
        {
            auto definitions=CoreShortcuts();
            AddBuiltinCapturePlaceholders(definitions);
            definitions.push_back({L"plugin.org.test.launch",L"Third party test",L"",L"org.test",L"A third-party plugin",input::Kind::Global,false,true});
            InputPage page(parent,definitions,false,[&](bool state){suspended=state;++transitions;},nullptr);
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
            InputPage page(parent,std::move(many),false,nullptr,nullptr);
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
    static bool Verify(LongImageCropWindow& window) {
        if (!window.m_model.Cut(false, 10, 20) || !window.m_model.Cut(true, 30, 40)) return false;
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
        if (!window.m_model.Undo() || !window.m_model.Undo()) return false;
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
int wmain(int argc, wchar_t** argv) {
    if (FAILED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    struct ComGuard { ~ComGuard() { ::CoUninitialize(); } } com;

    Gdiplus::GdiplusStartupInput gdiplusInput;ULONG_PTR gdiplusToken{};
    if(Gdiplus::GdiplusStartup(&gdiplusToken,&gdiplusInput,nullptr)!=Gdiplus::Ok)return 1;
    struct GdiplusGuard{ULONG_PTR token;~GdiplusGuard(){Gdiplus::GdiplusShutdown(token);}} gdiplusGuard{gdiplusToken};
    if (argc == 2 && std::wstring_view(argv[1]) == L"--measure-pin") return MeasurePinPaint();
    using namespace nskry;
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
    stored.interaction.defaultShape = DefaultShape::Line;
    stored.language = L"zh-CN";
    stored.visuals.shadowEnabled = true; stored.visuals.cornersEnabled = true;
    stored.visuals.cornerMode = CornerMode::Percent; stored.visuals.cornerPercent = 11;
    stored.interaction.dashed=true;stored.interaction.borderWidth=6;stored.interaction.borderOpacity=42;
    stored.interaction.cutStyle=1;stored.interaction.cutEdges=true;stored.interaction.cursors[2].style=CursorStyle::Cross;
    stored.shortcuts[L"core.monitor"]=L"Ctrl+Alt+M";stored.shortcuts[L"plugin.nskry-ocr.launch"]=L"Ctrl+Alt+O";
    manager.SetUserSettings(stored);
    ok &= Expect(manager.Save() && manager.Load() && manager.GetUserSettings().hideMonitorOnSourceFocus &&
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
    const auto interaction = ::FindWindowExW(page(), nullptr, L"NskryInteractionPage", nullptr);
    const auto shapeControl = ::GetDlgItem(interaction, 51);
    ok &= Expect(shapeControl && ::SendMessageW(shapeControl, CB_GETCURSEL, 0, 0) == static_cast<int>(DefaultShape::Line),
                 "annotation settings show the stored default shape");
    ::SendMessageW(shapeControl, CB_SETCURSEL, static_cast<int>(DefaultShape::Ellipse), 0);
    HWND language = control(105);
    SendMessageW(language, CB_SETCURSEL, 2, 0);
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(105, CBN_SELCHANGE), LPARAM(language));
    ok &= Expect(IsWindowEnabled(GetDlgItem(window, 130)), "changing language marks settings dirty");
    SendMessageW(window, WM_COMMAND, 130, LPARAM(GetDlgItem(window, 130)));
    ok &= Expect(manager.GetUserSettings().language == L"en" && Text(window) == L"Nscry Settings" &&
                 manager.GetUserSettings().interaction.defaultShape == DefaultShape::Ellipse &&
                 !IsWindowEnabled(GetDlgItem(window, 130)), "applying saves the default shape and refreshes language");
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
    HWND shortcuts{};
    do {
        shortcuts = FindWindowExW(page(), shortcuts, L"NskryInputPage", nullptr);
    } while (shortcuts && !IsWindowVisible(shortcuts));
    const HWND firstJump = FindWindowExW(shortcuts, nullptr, L"BUTTON", nullptr);
    const HWND secondJump = FindWindowExW(shortcuts, firstJump, L"BUTTON", nullptr);
    const HWND lastJump = FindWindowExW(shortcuts, nullptr, L"BUTTON", L"Shortcut · Test shortcut 9");
    ok &= Expect(shortcuts && !(GetWindowLongPtrW(shortcuts, GWL_STYLE) & WS_VSCROLL) &&
                 lastJump && InClient(viewport(), lastJump),
                 "one General scrollbar reaches all shortcut rows in the narrow window");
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
    ok &= Expect(TabCtrl_GetCurSel(tabs) == 1, "the last shortcut still jumps to the Hotkeys page");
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
    bool copied = false, editorClosed = false;
    LongImageCropWindow editor(bitmap, 120, 80, [](HBITMAP b, int, int) { DeleteObject(b); },
        [&] { editorClosed = true; }, {}, [&](HWND, HBITMAP b, int width, int height) {
            copied = b && width == 120 && height == 80; return copied;
        });
    ok &= Expect(editor.Show(nullptr), "core editor works without OCR or scroll installed");
    ok &= Expect(ImageEditorTestAccess::Verify(editor), "GDI strip export matches every source pixel and restores original on undo");
    HWND crop = OwnWindow(L"NskryLongImageCropWindow");
    ok &= Expect(crop && !GetDlgItem(crop, 5), "no plugin action button without plugins");
    SendMessageW(crop, WM_COMMAND, 6, 0);
    ok &= Expect(copied, "core crop export uses original dimensions");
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
