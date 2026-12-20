#pragma once
#include "comparison.h"
#include "canvas.h"
#include "properties.h"
#include "nskry_toolbar_hint.h"
#include "nskry_toolbar_icons.h"

namespace studio {
using plugin_ui::Text;
inline auto Colors() {
    return desktop_style::Colors(plugin_ui::preferences.theme);
}
enum Command {
    Open = 1,
    PasteImage,
    Horizontal,
    Vertical,
    Overlay,
    Free,
    Prev,
    Next,
    Raise,
    OpacityDown,
    OpacityUp,
    Smaller,
    Bigger,
    Undo,
    Redo,
    DeleteItem,
    SaveImage,
    CopyImage,
    Fit,
    Shadow,
    Fill,
    Style,
    Enhance,
    Background,
    Padding,
    Corners,
    DropShadow,
    RotateLeft,
    RotateRight,
    RestoreCrop,
    DimLess,
    DimMore,
    ProjectOpen,
    ProjectSave,
    ProjectMenu,
    Recent,
    BackdropMode = 40,
    RegionTool = 50,
    Design = 60,
    RulerX,
    RulerY,
    Picker,
    PickFormat,
    FrameA,
    FrameB,
    Speed,
    Play,
    ExportGif,
    Tool = 100,
    Color = 200,
    Size = 300
};
constexpr COLORREF Swatches[]{RGB(255, 59, 48), RGB(255, 149, 0),  RGB(255, 204, 0),   RGB(52, 199, 89),
                              RGB(0, 122, 255), RGB(175, 82, 222), RGB(240, 240, 245), RGB(30, 30, 35)};
struct Button {
    RECT box;
    int id;
    std::wstring label;
    EditorIcon icon;
    bool chosen;
};
class Toolbar {
    ToolbarHint hints{Colors};
    std::vector<Button> items;
    HFONT font{};
    RECT panel{};
    int dpi = 96;

  public:
    int hover{};
    ~Toolbar() {
        if (font)
            DeleteObject(font);
    }
    int D(int n) const { return MulDiv(n, dpi, 96); }
    int ProjectPopup(HWND owner) const {
        auto menu = CreatePopupMenu();
        if (!menu)
            return 0;
        POINT pos{};
        bool paste = true;
        for (auto &b : items) {
            if (b.id == ProjectMenu)
                pos = {b.box.left, b.box.bottom};
            if (b.id == PasteImage)
                paste = false;
        }
        ClientToScreen(owner, &pos);
        AppendMenuW(menu, MF_STRING, Recent, Text(L"Recent edits\tCtrl+H", L"最近编辑\tCtrl+H"));
        AppendMenuW(menu, MF_STRING, ProjectOpen,
                    Text(L"Open project...\tCtrl+Shift+O", L"打开工程…\tCtrl+Shift+O"));
        AppendMenuW(menu, MF_STRING, ProjectSave,
                    Text(L"Save project...\tCtrl+Shift+S", L"保存工程…\tCtrl+Shift+S"));
        if (paste)
            AppendMenuW(menu, MF_STRING, PasteImage, Text(L"Paste\tCtrl+V", L"粘贴图片\tCtrl+V"));
        int id = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pos.x, pos.y, 0, owner, nullptr);
        DestroyMenu(menu);
        return id;
    }
    int Hit(POINT p) const {
        for (auto &b : items)
            if (PtInRect(&b.box, p))
                return b.id ? b.id : -1;
        return PtInRect(&panel, p) || p.y < D(88) ? -1 : 0;
    }
    void Build(HWND hwnd, Canvas &doc, int numberStyle, bool lower, bool enhanced, Action action, bool background,
               COLORREF maskColor, bool design, Inspect inspect, bool rgb, const Comparison &pair, bool playing) {
        items.clear();
        hints.Reset();
        hover = 0;
        panel = {};
        auto newDpi = GetDpiForWindow(hwnd);
        if (!font || newDpi != dpi) {
            dpi = int(newDpi);
            if (font)
                DeleteObject(font);
            font = CreateFontW(-D(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0,
                               CLEARTYPE_QUALITY, 0, L"Segoe UI");
        }
        RECT client{};
        GetClientRect(hwnd, &client);
        int x = 12, y = 7;
        using I = EditorIcon;
        const auto add = [&](int id, std::wstring label, int width, bool chosen = false, I icon = I::None,
                             const wchar_t *hint = nullptr) {
            RECT box{D(x), D(y), D(x + width), D(y + 32)};
            if (id && (hint || icon != I::None))
                hints.Add(hwnd, hwnd, box, hint ? hint : label.c_str());
            items.push_back({box, id, std::move(label), icon, chosen});
            x += width + 3;
        };
        auto &scene = doc.scene;
        const auto mode = scene.layout;
        add(Open, Text(L"+ Image", L"+ 图片"), 76, false, I::None,
            Text(L"Import image · Ctrl+O", L"导入图片 · Ctrl+O"));
        const bool narrow = client.right < D(972);
        if (narrow)
            add(ProjectMenu, Text(L"File ▾", L"工程 ▾"), 56);
        else
            add(PasteImage, Text(L"Paste", L"粘贴"), 56, false, I::None,
                Text(L"Paste image · Ctrl+V", L"粘贴图片 · Ctrl+V"));
        x += 10;
        add(Free, Text(L"Free", L"自由"), 52, mode == Layout::Free);
        add(Horizontal, Text(L"Row", L"横排"), 52, mode == Layout::Row);
        add(Vertical, Text(L"Column", L"竖排"), 68, mode == Layout::Column);
        add(Overlay, Text(L"Overlay", L"叠图"), 70, mode == Layout::Overlay, I::None,
            Text(L"Overlay at 50% · Hold Space to isolate", L"以 50% 叠放 · 按住空格单看当前图片"));
        x += client.right < D(904) ? 0 : 10;
        add(Prev, L"‹", 28, false, I::None, Text(L"Previous image", L"上一张图片"));
        add(Next, std::to_wstring(scene.active + 1) + L" / " + std::to_wstring(scene.layers.size()) + L"  ›",
            client.right < D(904) ? 50 : 68, false, I::None, Text(L"Next image · Tab", L"切换图片 · Tab"));
        add(Raise, Text(L"Front", L"置顶"), client.right < D(904) ? 42 : 50);
        const int right = MulDiv(client.right, 96, dpi) - 12;
        if (client.right >= D(1100)) {
            x = right - 510;
            add(Recent, Text(L"Recent", L"最近"), 64, false, I::None,
                Text(L"Recent edits · Ctrl+H", L"最近编辑 · Ctrl+H"));
            add(ProjectOpen, Text(L"Open", L"打开工程"), 70, false, I::None,
                Text(L"Open in a new window · Ctrl+Shift+O", L"新窗口打开工程 · Ctrl+Shift+O"));
            add(ProjectSave, Text(L"Save as", L"保存工程"), 74, false, I::None,
                Text(L"Editable original · Ctrl+Shift+S", L"包含未遮盖的原图 · Ctrl+Shift+S"));
        } else if (!narrow) {
            x = right - 378;
            add(ProjectMenu, Text(L"Project ▾", L"工程 ▾"), 79);
        }
        x = right - 294;
        add(Design, Text(L"Design", L"设计"), 62, design, I::None,
            Text(L"Measure, pick colors and compare", L"测量、取色与对比动图"));
        x = right - 228;
        add(Enhance, Text(L"Effects", L"增强"), 76, enhanced, I::None,
            enhanced ? Text(L"Return to markup", L"返回标注工具") : Text(L"Image effects", L"图片增强"));
        x = right - 144;
        add(SaveImage, Text(L"PNG", L"存 PNG"), 68, false, I::None,
            Text(L"Save PNG · Ctrl+S", L"保存 PNG · Ctrl+S"));
        add(CopyImage, Text(L"Copy", L"复制"), 70, true, I::None,
            Text(L"Copy canvas · Ctrl+C", L"复制画布 · Ctrl+C"));
        x = 12;
        y = 48;
        auto &engine = doc.Marks();
        if (design) {
            add(RulerX, Text(L"Width", L"横向标尺"), 78, inspect == Inspect::Horizontal);
            add(RulerY, Text(L"Height", L"纵向标尺"), 78, inspect == Inspect::Vertical);
            add(Picker, Text(L"Picker", L"取色"), 64, inspect == Inspect::Picker);
            add(PickFormat, rgb ? L"RGB" : L"HEX", 52, false, I::None,
                Text(L"Change copy format", L"切换复制格式"));
            x += 16;
            add(FrameA, pair.first < 0 ? L"A —" : L"A " + std::to_wstring(pair.first + 1), 55, false, I::None,
                Text(L"Choose before image", L"切换前图"));
            add(FrameB, pair.second >= 0 ? L"B " + std::to_wstring(pair.second + 1) : L"B —", 55, false, I::None,
                Text(L"Choose after image", L"切换后图"));
            add(Speed, std::to_wstring(pair.delay) + L" ms", 80, false, I::None,
                Text(L"Duration per image", L"每张图停留时间"));
            add(Play, playing ? Text(L"Stop", L"停止") : Text(L"Preview", L"预览"), 76, playing);
            add(ExportGif, Text(L"Save GIF", L"导出 GIF"), 88);
            x = right - 105;
            add(Undo, Text(L"Undo", L"撤销"), 32, false, I::Undo);
            add(Redo, Text(L"Redo", L"重做"), 32, false, I::Redo);
            add(DeleteItem, Text(L"Delete mark", L"删除标注"), 32, false, I::Close);
            if (!engine.HasSelection())
                return;
        } else if (enhanced) {
            const auto &bg = scene.backdrop;
            add(Background, Text(L"Backdrop", L"画布背景"), 88, background);
            auto region = [&](Action a, const wchar_t *label, int w, const wchar_t *tip) {
                add(RegionTool + int(a), label, w, action == a, I::None, tip);
            };
            region(Action::Crop, Text(L"Crop", L"裁剪"), 54,
                   Text(L"Drag to keep part of the current image", L"拖选当前图片要保留的区域"));
            add(RestoreCrop, Text(L"Uncrop", L"恢复裁剪"), 74);
            add(RotateLeft, L"", 36, false, I::Undo, Text(L"Rotate left 90°", L"逆时针旋转 90°"));
            add(RotateRight, L"", 36, false, I::Redo, Text(L"Rotate right 90°", L"顺时针旋转 90°"));
            x += 8;
            region(Action::Spot, Text(L"Spotlight", L"聚光灯"), 85,
                   Text(L"Drag multiple areas to highlight", L"拖选多处区域，其他位置压暗"));
            region(Action::Cover, Text(L"Redact", L"实色遮盖"), 75,
                   Text(L"Cover all pixels inside the selection", L"不透明色块遮盖整个选区"));
            region(Action::Erase, Text(L"Erase", L"智能擦除"), 78,
                   Text(L"Fill with the surrounding color", L"采样周围颜色填充，适合纯色背景"));
            region(Action::TextMask, Text(L"Mask text", L"仅遮文字"), 94,
                   Text(L"Local OCR · Verify missed text", L"本机 OCR 识别，导出前请检查漏字"));
            x = right - 105;
            add(Undo, Text(L"Undo", L"撤销"), 32, false, I::Undo);
            add(Redo, Text(L"Redo", L"重做"), 32, false, I::Redo);
            add(DeleteItem, Text(L"Delete mark", L"删除标注"), 32, false, I::Close);
            if (background) {
                x = 12;
                y = 103;
                panel = {D(6), D(97), 0, D(141)};
                const wchar_t *names[] = {Text(L"White", L"白色"), Text(L"Dark", L"深灰"), Text(L"Iris", L"蓝紫"),
                                          Text(L"Peach", L"暖霞"), Text(L"Lagoon", L"青蓝")};
                for (int i = 0; i < 5; ++i)
                    add(BackdropMode + i, names[i], 62, bg.preset == i);
                add(Padding, std::wstring(Text(L"Padding ", L"留白 ")) + std::to_wstring(bg.padding), 110,
                    bg.padding > 0);
                add(Corners, std::wstring(Text(L"Radius ", L"圆角 ")) + std::to_wstring(bg.radius), 105,
                    bg.radius > 0);
                add(DropShadow, Text(L"Shadow", L"阴影"), 80, bg.shadow);
                panel.right = D(x + 3);
                return;
            }
        } else {
            const auto tool = [&](ToolType t, I icon, const wchar_t *label) {
                add(Tool + int(t), label, 32, engine.GetTool() == t, icon);
            };
            add(Tool, Text(L"Move", L"移动"), 56, engine.GetTool() == ToolType::None, I::None,
                Text(L"Move image or annotation · V", L"移动图片或标注 · V"));
            tool(ToolType::Rect, I::Rectangle, Text(L"Rectangle", L"矩形"));
            tool(ToolType::Ellipse, I::Ellipse, Text(L"Ellipse", L"椭圆"));
            tool(ToolType::Line, I::Line, Text(L"Line", L"线段"));
            tool(ToolType::Arrow, I::Arrow, Text(L"Arrow", L"箭头"));
            tool(ToolType::Number, I::Number, Text(L"Number", L"序号"));
            tool(ToolType::Text, I::Text, Text(L"Text", L"文字"));
            tool(ToolType::Mosaic, I::Mosaic, Text(L"Mosaic", L"马赛克"));
            tool(ToolType::Pen, I::Pen, Text(L"Pen", L"画笔"));
            x += 8;
            add(Undo, Text(L"Undo · Ctrl+Z", L"撤销 · Ctrl+Z"), 32, false, I::Undo);
            add(Redo, Text(L"Redo · Ctrl+Y", L"重做 · Ctrl+Y"), 32, false, I::Redo);
            add(DeleteItem,
                engine.HasSelection() ? Text(L"Delete mark", L"删除标注") : Text(L"Remove image", L"移除图片"), 32,
                false, I::Close);
            x = right - 369;
            add(0, Text(L"Opacity", L"不透明度"), 64);
            add(OpacityDown, L"−", 26);
            add(0, std::to_wstring(doc.Current().opacity) + L"%", 44);
            add(OpacityUp, L"+", 26);
            x += 6;
            add(Smaller, L"−", 26, false, I::None, Text(L"Shrink image", L"缩小图片"));
            add(0, std::to_wstring(doc.Current().scale) + L"%", 50);
            add(Bigger, L"+", 26, false, I::None, Text(L"Enlarge image", L"放大图片"));
            add(Fit, Text(L"Fit", L"适应"), 70, false, I::None, Text(L"Fit canvas · F", L"画布适应窗口 · F"));
        }
        const auto *effect = dynamic_cast<const Effect *>(engine.SelectedShape());
        auto current = effect ? effect->action : action;
        if (current != Action::None) {
            x = right - 228;
            y = lower ? MulDiv(client.bottom, 96, dpi) - 82 : 103;
            if (current == Action::Crop || current == Action::Erase)
                return;
            panel = {D(x - 6), D(y - 6), 0, D(y + 38)};
            if (current == Action::Spot) {
                add(DimLess, L"−", 32);
                add(0, std::wstring(Text(L"Dim ", L"压暗 ")) + std::to_wstring(scene.backdrop.shade) + L"%", 110);
                add(DimMore, L"+", 32);
            } else {
                for (int i = 0; i < 8; ++i)
                    add(Color + i, L"", 24, Swatches[i] == (effect ? effect->color : maskColor), I::None,
                        Text(L"Mask color", L"遮盖颜色"));
            }
            panel.right = D(x + 4);
            return;
        }
        if (engine.HasSelection() || engine.GetTool() != ToolType::None) {
            auto p = Read(engine);
            if (!engine.HasSelection())
                p.style = numberStyle;
            x = right - 455;
            y = lower ? MulDiv(client.bottom, 96, dpi) - 82 : 103;
            panel = {D(x - 6), D(y - 6), D(right), D(y + 38)};
            if (!p.mosaic)
                for (int i = 0; i < 8; ++i)
                    add(Color + i, L"", 24, Swatches[i] == p.color, I::None, Text(L"Color", L"颜色"));
            for (int size : {2, 4, 8}) {
                int v = p.text ? (size == 2 ? 16 : size == 4 ? 24 : 36) : p.mosaic ? size * 3 : size;
                add(Size + v, std::to_wstring(v), 30, v == p.size);
            }
            if (p.canFill)
                add(Fill, Text(L"Fill", L"填充"), 52, p.filled);
            if (p.number)
                add(Style,
                    p.style == 0   ? L"○"
                    : p.style == 1 ? L"□"
                                   : L"◇",
                    42, false, I::None, Text(L"Cycle style", L"切换序号样式"));
            add(Shadow, Text(L"Shadow", L"阴影"), 32, engine.ShadowEnabled(), I::Shadow);
            panel.right = D(x + 4);
        }
    }
    void Paint(HDC dc, int width, int height, std::wstring status) {
        const auto pal = Colors();
        const auto old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            Gdiplus::SolidBrush bg(AnnotationShape::Ink(pal.panel, false));
            g.FillRectangle(&bg, 0, 0, width, D(88));
            g.FillRectangle(&bg, 0, height - D(32), width, D(32));
            if (!IsRectEmpty(&panel))
                PaintRoundedPanel(g, panel, D(10), pal.panel, pal.border);
        }
        for (auto &item : items) {
            auto r = item.box;
            bool swatch = item.id >= Color && item.id < Size;
            const auto ink = item.chosen ? pal.onAccent : item.id ? pal.text : pal.secondary;
            if (item.chosen || (hover == item.id && item.id) || swatch) {
                Gdiplus::Graphics g(dc);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                const auto fill = item.chosen ? pal.accent : pal.hover;
                if (item.chosen || hover == item.id)
                    PaintRoundedPanel(g, r, D(6), fill, fill);
                if (swatch) {
                    Gdiplus::SolidBrush brush(AnnotationShape::Ink(Swatches[item.id - Color], false));
                    g.FillEllipse(&brush, int(r.left) + D(4), int(r.top) + D(8), D(16), D(16));
                    continue;
                }
            }
            if (item.id == RotateLeft || item.id == RotateRight) {
                PaintToolbarGlyph(dc, r.left + D(9), r.top + D(7), D(18), ink,
                                  [&](Gdiplus::Graphics &g, Gdiplus::Pen &pen, const Gdiplus::Color &) {
                                      if (item.id == RotateLeft) {
                                          g.TranslateTransform(16.f, 0.f);
                                          g.ScaleTransform(-1.f, 1.f);
                                      }
                                      g.DrawArc(&pen, 2.f, 2.5f, 11.5f, 11.5f, -35.f, 295.f);
                                      g.DrawLine(&pen, 10.f, 5.f, 14.f, 5.f);
                                      g.DrawLine(&pen, 14.f, 5.f, 14.f, 1.f);
                                  });
            } else if (item.icon != EditorIcon::None)
                DrawEditorIcon(dc, item.icon, r.left + D(7), r.top + D(7), D(18), ink);
            else {
                SetTextColor(dc, ink);
                DrawTextW(dc, item.label.c_str(), -1, &r, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
            }
        }
        RECT r{D(16), height - D(32), width - D(12), height};
        SetTextColor(dc, pal.secondary);
        DrawTextW(dc, status.c_str(), -1, &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, old);
    }
};
} // namespace studio
