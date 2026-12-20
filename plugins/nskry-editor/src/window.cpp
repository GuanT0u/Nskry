#include "toolbar.h"
#include "project_ui.h"
#include "recent_session.h"
#include "recent_composition.h"
#include "viewport.h"
#include <utility>
#include <shellapi.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <cmath>
#include <future>

namespace studio {
constexpr auto ClassName = L"NscryExtendedEditor";
constexpr UINT FinishText = WM_APP + 31;
bool Held(int key) {
    return (GetKeyState(key) & 0x8000) != 0;
}

class Window {
    HWND hwnd{}, edit{};
    Canvas doc;
    Toolbar bar;
    recent::Session history;
    bool closing{};
    void CloseStep() {
        KillTimer(hwnd, 7);
        if (saving.valid()) {
            FinishProject();
            if (saving.valid()) {
                if (SetTimer(hwnd, 7, 32, nullptr))
                    return;
                saving.wait();
                FinishProject();
            }
            if (!pendingPath.empty()) {
                closing = false;
                ShowWindow(hwnd, SW_SHOW);
                return;
            }
        }
        auto result = history.Tick(hwnd, doc, comparison, numberStyle);
        KillTimer(hwnd, recent::Session::Timer);
        if (history.Pending()) {
            if (SetTimer(hwnd, 7, 32, nullptr))
                return;
            result = history.Tick(hwnd, doc, comparison, numberStyle, true);
        }
        if (result != ProjectResult::Ok && result != ProjectResult::Canceled) {
            closing = false;
            ShowWindow(hwnd, SW_SHOW);
            auto action = MessageBoxW(
                hwnd,
                Text(L"History could not be saved. Retry? No closes without the latest edits. Cancel returns to "
                     L"the editor.",
                     L"历史记录保存失败。是否重试？选择“否”将放弃本次未保存的修改，取消则返回编辑器。"),
                L"Nscry", MB_YESNOCANCEL | MB_ICONWARNING | MB_DEFBUTTON3);
            if (action == IDYES) {
                history.Retry();
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
                return;
            }
            if (action != IDNO)
                return;
        }
        DestroyWindow(hwnd);
    }
    BackBuffer back;
    Viewport viewport;
    float zoom = 1, ox = 0, oy = 0;
    int width{}, height{}, numberStyle{};
    bool fit = true, solo = false;
    enum class Drag { None, Layer, Mark, Pan, Ruler, Region } drag{};
    bool enhanced{}, background{}, design{}, rgb{}, playing{};
    Inspect inspect{};
    Comparison comparison;
    std::wstring projectPath, pendingPath;
    std::atomic_bool cancelProject{};
    std::future<ProjectResult> saving;
    void ProjectTitle() {
        auto caption = std::wstring(PathFindFileNameW(projectPath.c_str())) +
                       Text(L" — Nscry · Extended Editor", L" — Nscry · 扩展编辑器");
        SetWindowTextW(hwnd, caption.c_str());
    }
    void FinishProject() {
        if (!saving.valid() || saving.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        KillTimer(hwnd, 5);
        auto result = saving.get();
        if (result == ProjectResult::Ok) {
            projectPath = std::exchange(pendingPath, {});
            ProjectTitle();
            Notice(Text(L"Project snapshot saved", L"已保存点击保存时的工程快照"));
        } else
            Notice(ProjectError(result));
    }
    void ProjectCommand(bool save) {
        FinishExport();
        FinishProject();
        if (save && (saving.valid() || exporting.valid())) {
            Notice(Text(L"Please wait for the current save", L"请等待当前保存任务完成"));
            return;
        }
        auto path = ProjectDialog(hwnd, save, projectPath);
        if (path.empty())
            return;
        if (!save) {
            if (!LaunchProject(path))
                Notice(ProjectError(ProjectResult::Io));
            return;
        }
        pendingPath = std::move(path);
        cancelProject = false;
        try {
            saving = SaveProject(doc.scene, comparison, numberStyle, pendingPath, cancelProject);
        } catch (...) {
            Notice(ProjectError(ProjectResult::Limit));
            return;
        }
        if (!SetTimer(hwnd, 5, 50, nullptr)) {
            saving.wait();
            FinishProject();
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    std::atomic_bool cancelExport{};
    std::future<bool> exporting;
    void FinishExport() {
        if (!exporting.valid() || exporting.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        KillTimer(hwnd, 4);
        bool saved = exporting.get();
        Notice(saved                 ? Text(L"GIF saved", L"已保存 GIF")
               : cancelExport.load() ? Text(L"Export canceled", L"已取消导出")
                                     : Text(L"Could not save GIF", L"无法保存 GIF，请检查目标路径和磁盘空间"));
    }
    Canvas preview;
    POINT pointer{-1, -1};
    Dimension Guide(POINT local, bool dragging) {
        auto a = dragging ? start : local;
        return Measure(doc.Current(), a, local, inspect == Inspect::Vertical, a.x == local.x && a.y == local.y);
    }
    std::wstring Metrics(const Dimension &m) {
        return Text(L"Source ", L"原图 ") + std::to_wstring(m.Pixels()) +
               Text(L" px    Canvas ", L" px    画布 ") + std::to_wstring(m.CanvasPixels(doc.Current())) + L" px";
    }
    void StopPreview() {
        KillTimer(hwnd, 3);
        playing = false;
        preview.scene = {};
    }
    void DesignCommand(int id) {
        auto &e = doc.Marks();
        e.ClearSelection();
        e.SetTool(ToolType::None);
        enhanced = background = false;
        action = Action::None;
        message.clear();
        if (id == Design)
            design = !design;
        auto next = id == RulerX   ? Inspect::Horizontal
                    : id == RulerY ? Inspect::Vertical
                    : id == Picker ? Inspect::Picker
                                   : Inspect::None;
        inspect = id == PickFormat ? Inspect::Picker : next == inspect ? Inspect::None : next;
        int count = int(doc.scene.layers.size());
        if (id == PickFormat)
            rgb = !rgb;
        if (id == Speed)
            comparison.delay = comparison.delay % 2000 + 500;
        if (id == FrameA || id == FrameB || id == Play || id == ExportGif) {
            if (count < 2)
                Notice(Text(L"Add a second image first", L"请先添加第二张图片"));
            else if (id == FrameA || id == FrameB)
                comparison.Cycle(id == FrameA, doc.scene);
            else if (!comparison.Ready())
                Notice(Text(L"Choose missing A/B images again", L"对比图片已移除，请重新选择缺失的 A 或 B"));
            else if (id == ExportGif)
                File(true, true);
            else if (comparison.Prepare(doc.scene, preview) && SetTimer(hwnd, 3, comparison.delay, nullptr))
                playing = true;
            else
                Notice(Text(L"Cannot preview. Check canvas size (16 MP maximum).",
                            L"无法预览，请检查对比画布大小（最多 16 MP）。"));
        }
    }
    std::wstring InspectCanvas(Gdiplus::Graphics &g) {
        auto world = PixelAt(pointer);
        auto r = doc.Current().rect();
        bool hover = pointer.y >= D(88) && pointer.y < height - D(32) && !bar.Hit(pointer) && drag == Drag::None;
        if (inspect == Inspect::Picker) {
            Magnifier lens;
            if (hover && lens.Sample(doc, PixelAt(pointer), solo))
                lens.Draw(g, pointer, width, height, GetDpiForWindow(hwnd), rgb);
            return Text(L"Click to copy color", L"单击复制颜色");
        }
        if (auto m = dynamic_cast<const Dimension *>(doc.Marks().SelectedShape()); m && drag != Drag::Ruler)
            return Metrics(*m);
        if (inspect == Inspect::None)
            return {};
        std::wstring info;
        if (drag == Drag::Ruler || (hover && PtInRect(&r, world))) {
            auto guide = Guide(SourcePixel(doc.Current(), pointer, ox, oy, zoom), drag == Drag::Ruler);
            auto &l = doc.Current();
            auto state = g.Save();
            auto t = l.transform(ox, oy, zoom);
            g.SetTransform(&t);
            auto crop = l.source();
            g.SetClip(Gdiplus::Rect(crop.left, crop.top, l.sw(), l.sh()), Gdiplus::CombineModeIntersect);
            guide.Draw(g, nullptr, 0, 0, l.image->w, l.image->h);
            g.Restore(state);
            info = Metrics(guide) + L"     ";
        }
        return info + Text(L"Arrows set axis · Click to mark · Drag to measure",
                           L"方向键切换轴 · 单击标记同色范围 · 拖动测量");
    }
    Action action{Action::None};
    COLORREF maskColor = Swatches[7];
    POINT regionEnd{};
    std::atomic_bool discard{};
    std::future<TextAreas> recognition;
    RECT pendingArea{};
    POINT start{}, origin{}, textPoint{};
    std::optional<size_t> textIndex;
    Scene before;
    size_t depth{};
    std::wstring message;
    int D(int v) const { return bar.D(v); }
    POINT World(POINT p) const { return {std::lround((p.x - ox) / zoom), std::lround((p.y - oy) / zoom)}; }
    POINT PixelAt(POINT p) const {
        return {LONG(std::floor((p.x + .5f - ox) / zoom)), LONG(std::floor((p.y + .5f - oy) / zoom))};
    }
    int Grip() { return std::max(2L, std::lround(D(5) * 100 / (zoom * doc.Current().scale))); }
    void Refresh(bool recenter = false) {
        viewport.Invalidate();
        if (recenter && width && height) {
            auto b = doc.scene.Bounds();
            zoom = std::clamp(
                std::min((width - D(60)) / float(b.right - b.left), (height - D(188)) / float(b.bottom - b.top)),
                .001f, 1.f);
            ox = std::round((width - (b.left + b.right) * zoom) / 2);
            oy = std::round((height + D(56) - (b.top + b.bottom) * zoom) / 2);
            fit = true;
        }
        bool lower = false;
        if (const auto *selected = doc.Marks().SelectedShape()) {
            const auto box = selected->Bounds();
            const auto &l = doc.Current();
            auto transform = l.transform(ox, oy, zoom);
            Gdiplus::PointF pts[]{{float(box.left), float(box.top)}, {float(box.right), float(box.bottom)}};
            transform.TransformPoints(pts, 2);
            lower = std::min(pts[0].Y, pts[1].Y) < D(155) && std::max(pts[0].X, pts[1].X) > width - D(475);
        }
        comparison.Sync(doc.scene);
        if (drag == Drag::None)
            history.Observe(hwnd, doc, comparison, numberStyle);
        bar.Build(hwnd, doc, numberStyle, lower, enhanced, action, background, maskColor, design, inspect, rgb,
                  comparison, playing);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void Notice(std::wstring value) {
        message = std::move(value);
        SetTimer(hwnd, 1, 3400, nullptr);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void Paint(HDC target) {
        if (width <= 0 || height <= 0)
            return;
        auto dc = back.Acquire(target, width, height);
        if (!dc)
            return;
        const auto pal = Colors();
        const auto b = (playing ? preview : doc).scene.Bounds();
        std::wstring info;
        {
            Gdiplus::Graphics g(dc);
            g.Clear(AnnotationShape::Ink(pal.window, false));
            g.SetClip(Gdiplus::Rect(0, D(88), width, height - D(120)));
            if (playing) {
                float z = std::min(
                    {1.f, (width - D(60)) / float(b.right - b.left), (height - D(188)) / float(b.bottom - b.top)});
                preview.Draw(g, std::round((width - (b.left + b.right) * z) / 2),
                             std::round((height + D(56) - (b.top + b.bottom) * z) / 2), z, 0, true);
            } else {
                if (drag == Drag::Mark || drag == Drag::Layer || drag == Drag::Pan)
                    doc.Draw(g, ox, oy, zoom, Grip(), solo);
                else
                    viewport.Draw(g, doc, width, height, ox, oy, zoom, Grip(), solo,
                                  AnnotationShape::Ink(pal.window, false));
                if (drag == Drag::Region || recognition.valid()) {
                    auto box = drag == Drag::Region ? RegionBox() : pendingArea;
                    auto state = g.Save();
                    auto transform = doc.Current().transform(ox, oy, zoom);
                    g.SetTransform(&transform);
                    Gdiplus::SolidBrush fill(Gdiplus::Color(70, 0, 120, 255));
                    Gdiplus::Pen edge(AnnotationShape::Ink(pal.accent, false), 0.f);
                    Gdiplus::Rect rect(box.left, box.top, box.right - box.left, box.bottom - box.top);
                    g.FillRectangle(&fill, rect);
                    g.DrawRectangle(&edge, rect);
                    g.Restore(state);
                }
                auto r = doc.Current().rect();
                Gdiplus::Pen outline(AnnotationShape::Ink(pal.accent, false), 1.f);
                g.DrawRectangle(&outline, ox + zoom * r.left - 1, oy + zoom * r.top - 1,
                                (r.right - r.left) * zoom + 1, (r.bottom - r.top) * zoom + 1);
                info = InspectCanvas(g);
            }
        }
        auto status = std::to_wstring(b.right - b.left) + L" × " + std::to_wstring(b.bottom - b.top) + L"     " +
                      std::to_wstring(std::lround(100 * zoom)) + L"%      ";
        status +=
            message.empty()
                ? Text(
                      L"Drop images · Wheel zoom · Middle drag pan · Arrows move · Space isolate · Tab switch",
                      L"拖入图片   ·   滚轮缩放   ·   中键平移   ·   方向键微调   ·   按住空格单看   ·   Tab 切图")
                : message;
        if (recognition.valid())
            status = Text(L"Recognizing text locally… Esc to discard", L"正在本机识别文字… 按 Esc 放弃结果");
        else if (action != Action::None && message.empty())
            status += Text(L" · Drag a region, Esc to finish", L"  ·  拖选区域，Esc 结束");
        if (playing)
            status = std::wstring(preview.scene.active ? L"B" : L"A") + L"     " +
                     std::to_wstring(comparison.delay) + L" ms    ·    Esc";
        else if (!info.empty() && message.empty())
            status = info;
        if (exporting.valid())
            status = cancelExport.load()
                         ? Text(L"Canceling GIF…", L"正在取消导出…")
                         : Text(L"Saving GIF in background · Esc to cancel", L"正在后台导出 GIF · Esc 取消");
        if (saving.valid())
            status = cancelProject.load()
                         ? Text(L"Canceling project save…", L"正在取消保存工程…")
                         : Text(L"Saving project in background · Esc to cancel", L"正在后台保存工程 · Esc 取消");
        if (history.Paused() && message.empty() && !saving.valid() && !exporting.valid())
            status = Text(L"History paused · Ctrl+H to review and resume",
                          L"历史记录已暂停 · 按 Ctrl+H 查看设置并恢复");
        bar.Paint(dc, width, height, status);
        BitBlt(target, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    }
    void Import(Image image) {
        if (!image || doc.scene.layers.size() >= 32) {
            Notice(Text(L"Unable to import image. Up to 32 images.", L"无法导入图片，最多支持 32 张。"));
            return;
        }
        doc.Add(std::move(image));
        Refresh(true);
    }
    void File(bool save, bool gif = false) {
        if (gif) {
            FinishProject();
            FinishExport();
        }
        if (gif && (saving.valid() || exporting.valid()))
            return;
        wchar_t path[32768]{};
        OPENFILENAMEW of{sizeof(of)};
        of.hwndOwner = hwnd;
        of.lpstrFile = path;
        of.nMaxFile = std::size(path);
        of.lpstrFilter = gif    ? L"GIF\0*.gif\0"
                         : save ? L"PNG\0*.png\0"
                                : L"Images\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff\0";
        of.lpstrDefExt = gif ? L"gif" : L"png";
        of.Flags =
            OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        if (!save) {
            if (GetOpenFileNameW(&of))
                Import(FromFile(path));
        } else if (GetSaveFileNameW(&of)) {
            if (ProjectFile(path)) {
                Notice(Text(L"Use Save project for .nscryproj files", L"请使用「保存工程」写入 .nscryproj 文件"));
                return;
            }
            if (!gif)
                Export(path);
            else {
                cancelExport = false;
                exporting = comparison.StartGif(doc.scene, path, cancelExport);
                if (!exporting.valid())
                    Notice(Text(L"Check GIF size (16 MP maximum)", L"请检查对比尺寸（最多 16 MP）"));
                else if (!SetTimer(hwnd, 4, 50, nullptr)) {
                    exporting.wait();
                    FinishExport();
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
    }
    void Export(const wchar_t *path) {
        auto bitmap = doc.Export();
        if (!bitmap)
            Notice(Text(L"Canvas too large. Reduce image size or spacing.", L"画布过大，请缩小图片或缩短间距。"));
        else if (!(path ? Save(*bitmap, path) : Copy(hwnd, *bitmap)))
            Notice(Text(L"Export failed. Check the destination.", L"导出失败，请检查目标位置。"));
        else
            Notice(path ? Text(L"Saved", L"已保存") : Text(L"Copied", L"已复制画布"));
    }
    static LRESULT CALLBACK EditProc(HWND child, UINT msg, WPARAM key, LPARAM lp, UINT_PTR, DWORD_PTR) {
        if (msg == WM_KEYDOWN && (key == VK_RETURN || key == VK_ESCAPE)) {
            SendMessageW(GetParent(child), FinishText, key == VK_RETURN, 0);
            return 0;
        }
        return DefSubclassProc(child, msg, key, lp);
    }
    void StartText(POINT p, POINT local, std::optional<AnnotationEngine::TextTarget> target = {}) {
        textPoint = target ? target->position : local;
        textIndex = target ? std::optional<size_t>(target->index) : std::nullopt;
        edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", target ? target->text.c_str() : L"",
                               WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, std::min(int(p.x), width - D(268)),
                               std::min(int(p.y), height - D(68)), D(254), D(30), hwnd, nullptr, nullptr, nullptr);
        if (!edit)
            return;
        SetWindowSubclass(edit, EditProc, 1, 0);
        SendMessageW(edit, EM_SETLIMITTEXT, 1024, 0);
        SendMessageW(edit, EM_SETSEL, 0, -1);
        SetFocus(edit);
    }
    void EndText(bool save) {
        if (!edit)
            return;
        auto child = std::exchange(edit, nullptr);
        wchar_t text[1025]{};
        GetWindowTextW(child, text, 1025);
        DestroyWindow(child);
        if (save && *text) {
            auto n = doc.BeginEdit();
            doc.Marks().CommitText(textPoint, textIndex, text);
            doc.MarkEdited(n);
        }
        SetFocus(hwnd);
        Refresh();
    }
    RECT RegionBox() const {
        auto r = AnnotationBounds(start, regionEnd);
        ++r.right;
        ++r.bottom;
        return r;
    }
    void AddEffect(Action kind, RECT box, std::vector<RECT> areas = {}) {
        auto n = doc.BeginEdit();
        doc.Marks().InsertShape(std::make_unique<Effect>(kind, box, maskColor, std::move(areas)));
        doc.MarkEdited(n);
    }
    void CompleteRegion(RECT box) {
        if (box.right - box.left < 2 || box.bottom - box.top < 2)
            return;
        if (action == Action::Crop) {
            doc.Trim(box);
            action = Action::None;
            Refresh(true);
        } else if (action == Action::TextMask) {
            pendingArea = box;
            discard = false;
            recognition = std::async(std::launch::async, [image = doc.Current().image, box, cancel = &discard] {
                return RecognizeTextAreas(*image, box, cancel);
            });
            if (!SetTimer(hwnd, 2, 50, nullptr)) {
                recognition.wait();
                FinishOcr();
            }
        } else
            AddEffect(action, box);
    }
    void FinishOcr() {
        if (!recognition.valid() || recognition.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        KillTimer(hwnd, 2);
        auto result = recognition.get();
        if (!discard) {
            if (!result.available)
                Notice(Text(L"OCR unavailable. Try a smaller area or use Redact.",
                            L"OCR 不可用，请缩小范围或使用实色遮盖。"));
            else if (result.boxes.empty())
                Notice(Text(L"No text detected. Use Redact to cover manually.",
                            L"未识别到文字，请使用实色遮盖手动补框。"));
            else {
                RECT bounds{};
                for (auto &box : result.boxes)
                    UnionRect(&bounds, &bounds, &box);
                AddEffect(Action::TextMask, bounds, std::move(result.boxes));
                Notice(Text(L"Check for missed text before sharing.", L"请检查漏字，用实色遮盖补框后再分享。"));
            }
        }
        Refresh();
    }
    void Command(int id) {
        if (drag != Drag::None || recognition.valid())
            return;
        EndText(true);
        auto &e = doc.Marks();
        auto &s = doc.scene;
        bool reframe = false;
        if (playing) {
            StopPreview();
            Refresh();
            if (id == Play)
                return;
        }
        if (id == ProjectMenu)
            id = bar.ProjectPopup(hwnd);
        if (id == Recent) {
            try {
                auto selected = history.Browse(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                if (!selected.empty() && !LaunchProject(L"--item:" + selected))
                    Notice(ProjectError(ProjectResult::Io));
            } catch (...) {
                Notice(ProjectError(ProjectResult::Io));
            }
            return;
        }
        if (id == ProjectOpen || id == ProjectSave) {
            ProjectCommand(id == ProjectSave);
            return;
        }
        if (id == DeleteItem && design && !e.HasSelection())
            return;
        if (id >= Design && id < Tool) {
            DesignCommand(id);
        } else if (id == Enhance || id == Background || (id >= RegionTool && id < Tool)) {
            e.ClearSelection();
            e.SetTool(ToolType::None);
            design = false;
            inspect = Inspect::None;
            if (id == Enhance)
                enhanced = !enhanced;
            background = id == Background && !background;
            auto next = id >= RegionTool ? Action(id - RegionTool) : Action::None;
            action = next == action ? Action::None : next;
        } else if (id == RotateLeft || id == RotateRight || id == RestoreCrop) {
            if (id == RestoreCrop)
                doc.Trim({0, 0, doc.Current().image->w, doc.Current().image->h});
            else
                doc.Rotate(id == RotateLeft ? -1 : 1);
            reframe = true;
        } else if (id >= Padding && id < RegionTool) {
            auto previous = s;
            auto &bg = s.backdrop;
            if (id >= BackdropMode) {
                bg.preset = id - BackdropMode;
                if (bg.preset && !bg.padding)
                    bg.padding = 32;
            } else if (id == Padding) {
                bg.padding = bg.padding >= 96 ? 0 : bg.padding ? bg.padding * 2 : 12;
                if (!bg.padding)
                    bg.shadow = false;
            } else if (id == Corners)
                bg.radius = bg.radius >= 36 ? 0 : bg.radius + 12;
            else if (id == DropShadow) {
                bg.shadow = !bg.shadow;
                if (bg.shadow && !bg.padding)
                    bg.padding = 32;
            } else if (id == DimMore || id == DimLess)
                bg.shade = std::clamp(bg.shade + (id == DimMore ? 10 : -10), 10, 90);
            reframe = bg.padding != previous.backdrop.padding;
            doc.Commit(std::move(previous));
        } else if (id >= Tool && id < Color) {
            design = enhanced = background = false;
            inspect = Inspect::None;
            action = Action::None;
            e.ClearSelection();
            auto type = ToolType(id - Tool);
            e.SetTool(e.GetTool() == type ? ToolType::None : type);
        } else if (id >= Color || id == Fill || id == Style || id == Shadow) {
            auto n = doc.BeginEdit();
            if (id >= Color && id < Size && dynamic_cast<const Effect *>(e.SelectedShape())) {
                e.EditSelected([&](AnnotationShape &shape) {
                    static_cast<Effect &>(shape).color = Swatches[id - Color];
                    return true;
                });
            } else if (id >= Color && id < Size && action != Action::None)
                maskColor = Swatches[id - Color];
            else if (id == Shadow)
                e.ToggleShadow();
            else {
                auto p = Read(e);
                if (id >= Size)
                    p.size = id - Size;
                else if (id >= Color)
                    p.color = Swatches[id - Color];
                else if (id == Fill)
                    p.filled = !p.filled;
                else if (e.HasSelection())
                    p.style = (p.style + 1) % 3;
                else
                    numberStyle = (numberStyle + 1) % 3;
                Apply(e, p);
            }
            doc.MarkEdited(n);
        } else
            switch (id) {
            case Open:
                File(false);
                break;
            case PasteImage:
                Import(Paste(hwnd));
                break;
            case CopyImage:
                Export(nullptr);
                break;
            case SaveImage:
                File(true);
                break;
            case Horizontal:
                doc.Arrange(Layout::Row);
                reframe = true;
                break;
            case Vertical:
                doc.Arrange(Layout::Column);
                reframe = true;
                break;
            case Overlay:
                doc.Arrange(Layout::Overlay);
                reframe = true;
                break;
            case Free:
                doc.Arrange(Layout::Free);
                break;
            case Fit:
                reframe = true;
                break;
            case Next:
            case Prev: {
                int count = int(s.layers.size());
                doc.Select((s.active + count + (id == Next ? 1 : -1)) % count);
                break;
            }
            case Raise:
                doc.Raise();
                break;
            case OpacityDown:
            case OpacityUp:
            case Smaller:
            case Bigger: {
                auto previous = s;
                auto &l = doc.Current();
                if (id == OpacityUp || id == OpacityDown)
                    l.opacity = std::clamp(l.opacity + (id == OpacityUp ? 10 : -10), 0, 100);
                else {
                    l.scale = std::clamp(l.scale + (id == Bigger ? 10 : -10), 10, 400);
                    doc.Reflow();
                    reframe = fit;
                }
                doc.Commit(std::move(previous));
                break;
            }
            case Undo:
            case Redo:
                doc.History(id == Redo);
                reframe = fit;
                break;
            case DeleteItem:
                if (e.HasSelection()) {
                    auto n = doc.BeginEdit();
                    e.DeleteSelected();
                    doc.MarkEdited(n);
                } else if (!enhanced && s.layers.size() > 1 && e.GetTool() == ToolType::None) {
                    const auto &image = doc.Current().image;
                    if (size_t(image->w) * image->h * 4 > Canvas::HistoryPixelBudget &&
                        MessageBoxW(hwnd,
                                    Text(L"Removing this image clears undo history. Continue?",
                                         L"这张图片超出历史内存上限，移除将清空撤销记录。继续吗？"),
                                    Text(L"Remove image", L"移除图片"),
                                    MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
                        break;
                    doc.Remove();
                    reframe = fit;
                } else if (!enhanced && s.layers.size() > 1)
                    Notice(Text(L"Use Move to remove an image.", L"请先切换至移动工具，再移除图片。"));
                break;
            }
        Refresh(reframe);
    }
    void Down(POINT p, bool twice, bool drawOver) {
        if (drag != Drag::None || recognition.valid())
            return;
        EndText(true);
        auto hit = bar.Hit(p);
        if (hit) {
            if (hit > 0)
                Command(hit);
            return;
        }
        if (playing || p.y >= height - D(32))
            return;
        pointer = p;
        auto world = inspect == Inspect::None ? World(p) : PixelAt(p);
        if (inspect == Inspect::Picker) {
            Magnifier lens;
            if (lens.Sample(doc, PixelAt(p), solo)) {
                auto value = ColorText(lens.color, rgb);
                Notice(CopyText(hwnd, value) ? Text(L"Copied ", L"已复制 ") + value
                                             : Text(L"Clipboard busy", L"剪贴板忙"));
            }
            return;
        }
        auto &s = doc.scene;
        auto contains = [&](int i) {
            auto r = s.layers[i].rect();
            return PtInRect(&r, world);
        };
        int chosen = s.active;
        if (!contains(chosen) || (!solo && inspect == Inspect::None && action == Action::None &&
                                  doc.Marks().GetTool() == ToolType::None && !Held(VK_MENU))) {
            chosen = -1;
            for (int i = int(s.layers.size()) - 1; i >= 0; --i)
                if (contains(i)) {
                    chosen = i;
                    break;
                }
        }
        if (chosen < 0) {
            doc.Marks().ClearSelection();
            Refresh();
            return;
        }
        s.layers.at(chosen).image->marks.ReserveEdit();
        if (chosen != s.active)
            doc.Select(chosen);
        auto &e = doc.Marks();
        auto local = inspect == Inspect::None ? Local(world) : SourcePixel(doc.Current(), p, ox, oy, zoom);
        if (twice && inspect == Inspect::None && action == Action::None)
            if (auto text = e.SelectTextAt(local, Grip())) {
                StartText(p, local, text);
                return;
            }
        start = world;
        depth = e.HistoryDepth();
        if (inspect != Inspect::None) {
            if (!drawOver && e.BeginPointerEdit(local, Grip()) &&
                dynamic_cast<const Dimension *>(e.SelectedShape()))
                drag = Drag::Mark;
            else {
                e.CancelPointer();
                e.ClearSelection();
                drag = Drag::Ruler;
                start = local;
            }
        } else if (action != Action::None) {
            const bool editing = action != Action::Crop && !drawOver && e.BeginPointerEdit(local, Grip());
            auto selected = dynamic_cast<const Effect *>(e.SelectedShape());
            if (editing && selected && selected->action == action)
                drag = Drag::Mark;
            else {
                e.ClearSelection();
                drag = Drag::Region;
                start = regionEnd = local;
            }
        } else if (e.BeginPointerEdit(local, Grip(), drawOver))
            drag = Drag::Mark;
        else if (!enhanced && e.GetTool() == ToolType::Text) {
            StartText(p, local);
            return;
        } else if (!enhanced && e.GetTool() != ToolType::None) {
            e.OnMouseDown(local, numberStyle);
            drag = Drag::Mark;
        } else {
            before = s;
            drag = Drag::Layer;
        }
        SetCapture(hwnd);
        Refresh();
    }
    POINT Local(POINT world) {
        auto &l = doc.Current();
        auto p = l.local(world);
        auto r = l.source();
        return {std::clamp(p.x, r.left, r.right - 1), std::clamp(p.y, r.top, r.bottom - 1)};
    }
    void Move(POINT p) {
        pointer = p;
        if (inspect != Inspect::None && drag == Drag::None) {

            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (drag == Drag::None) {
            int hit = bar.Hit(p);
            if (hit != bar.hover) {
                bar.hover = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            auto cursor =
                hit ? nullptr
                    : doc.Marks().PointerCursor(doc.Current().local(World(p)), Grip(), Held(VK_CONTROL), true);
            SetCursor(cursor ? cursor
                             : LoadCursorW(nullptr, hit > 0 ? IDC_HAND
                                                    : !hit && (inspect != Inspect::None || action != Action::None)
                                                        ? IDC_CROSS
                                                        : IDC_ARROW));
            return;
        }
        auto world = World(p);
        if (drag == Drag::Pan) {
            ox = float(origin.x + p.x - start.x);
            oy = float(origin.y + p.y - start.y);
            fit = false;
        }
        if (drag == Drag::Layer) {
            auto &l = doc.Current();
            const auto &old = before.layers[before.active];
            l.x = old.x + world.x - start.x;
            l.y = old.y + world.y - start.y;
            doc.scene.layout = (before.layout == Layout::Overlay || (l.x == old.x && l.y == old.y)) ? before.layout
                                                                                                    : Layout::Free;
        }
        if (drag == Drag::Mark)
            doc.Marks().OnMouseMove(inspect == Inspect::None ? Local(world)
                                                             : SourcePixel(doc.Current(), p, ox, oy, zoom),
                                    Held(VK_SHIFT));
        if (drag == Drag::Region)
            regionEnd = Local(world);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void Finish(bool cancel, POINT p = {}) {
        if (drag == Drag::None)
            return;
        if (!cancel && drag == Drag::Layer)
            Move(p);
        auto kind = std::exchange(drag, Drag::None);
        if (kind == Drag::Ruler && !cancel) {
            auto guide = Guide(SourcePixel(doc.Current(), p, ox, oy, zoom), true);
            doc.Marks().InsertShape(std::make_unique<Dimension>(guide));
            doc.MarkEdited(depth);
        } else if (kind == Drag::Region && !cancel) {
            regionEnd = Local(World(p));
            CompleteRegion(RegionBox());
        } else if (kind == Drag::Layer) {
            if (cancel)
                doc.scene = std::move(before);
            else {
                if (before != doc.scene)
                    fit = false;
                doc.Commit(std::move(before));
            }
        } else if (kind == Drag::Mark) {
            if (cancel)
                doc.Marks().CancelPointer();
            else {
                doc.Marks().OnMouseUp(inspect == Inspect::None ? Local(World(p))
                                                               : SourcePixel(doc.Current(), p, ox, oy, zoom),
                                      Held(VK_SHIFT));
                doc.MarkEdited(depth);
            }
        }
        if (GetCapture() == hwnd)
            ReleaseCapture();
        Refresh();
    }
    void Key(UINT key) {
        if (saving.valid() && key == VK_ESCAPE && drag == Drag::None && !playing && !recognition.valid()) {
            cancelProject = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (exporting.valid() && key == VK_ESCAPE && drag == Drag::None && !playing && !recognition.valid()) {
            cancelExport = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (playing) {
            if (key == VK_ESCAPE || key == VK_SPACE)
                Command(Play);
            return;
        }
        if (design && (drag == Drag::None || drag == Drag::Ruler) && !Held(VK_CONTROL) &&
            !doc.Marks().HasSelection() && key >= VK_LEFT && key <= VK_DOWN) {
            inspect = key == VK_LEFT || key == VK_RIGHT ? Inspect::Horizontal : Inspect::Vertical;
            Refresh();
            return;
        }
        if (recognition.valid()) {
            if (key == VK_ESCAPE)
                discard = true;
            return;
        }
        if (key == VK_ESCAPE) {
            if (drag != Drag::None)
                Finish(true);
            else if (inspect != Inspect::None) {
                inspect = Inspect::None;
                doc.Marks().ClearSelection();
            } else if (action != Action::None || background) {
                background = false;
                action = Action::None;
                doc.Marks().ClearSelection();
            } else if (!doc.Marks().ClearSelection())
                doc.Marks().SetTool(ToolType::None);
            Refresh();
            return;
        }
        if (drag != Drag::None) {
            if (key == VK_SHIFT && drag == Drag::Mark)
                doc.Marks().SetDrawingConstraint(true);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (Held(VK_CONTROL)) {
            switch (key) {
            case 'V':
                Command(PasteImage);
                break;
            case 'C':
                Command(CopyImage);
                break;
            case 'H':
                Command(Recent);
                break;
            case 'O':
                Command(Held(VK_SHIFT) ? ProjectOpen : Open);
                break;
            case 'S':
                Command(Held(VK_SHIFT) ? ProjectSave : SaveImage);
                break;
            case 'Z':
                Command(Held(VK_SHIFT) ? Redo : Undo);
                break;
            case 'Y':
                Command(Redo);
                break;
            }
        } else if (key == VK_SPACE) {
            solo = true;
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (key == 'F')
            Command(Fit);
        else if (key == 'V')
            Command(Tool);
        else if (key == VK_DELETE)
            Command(DeleteItem);
        else if (key == VK_TAB)
            Command(Held(VK_SHIFT) ? Prev : Next);
        else if (key >= VK_LEFT && key <= VK_DOWN) {
            int step = Held(VK_SHIFT) ? 10 : 1;
            POINT delta{step * ((key == VK_RIGHT) - (key == VK_LEFT)), step * ((key == VK_DOWN) - (key == VK_UP))};
            auto &e = doc.Marks();
            if (e.HasSelection()) {
                auto n = doc.BeginEdit();
                delta = doc.Current().vectorToSource(delta);
                e.EditSelected([&](AnnotationShape &s) {
                    s.EditFrom(*e.SelectedShape(), -1, delta);
                    return true;
                });
                doc.MarkEdited(n);
            } else {
                doc.Nudge(delta.x, delta.y);
                fit = false;
            }
            Refresh();
        }
    }
    LRESULT Message(UINT msg, WPARAM wp, LPARAM lp) {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        switch (msg) {
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO *>(lp)->ptMinTrackSize = {D(880), D(440)};
            return 0;
        case WM_DPICHANGED: {
            auto r = reinterpret_cast<RECT *>(lp);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
            Refresh(true);
            return 0;
        }
        case WM_SIZE:
            width = LOWORD(lp);
            height = HIWORD(lp);
            if (width && height)
                Refresh(fit);
            else {
                viewport.Reset();
                back.Reset();
            }
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PaintSession paint(hwnd);
            if (paint.dc)
                Paint(paint.dc);
            return 0;
        }
        case WM_PRINTCLIENT:
            Paint(HDC(wp));
            return 0;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            Down(p, msg == WM_LBUTTONDBLCLK, (wp & MK_CONTROL) != 0);
            return 0;
        case WM_MBUTTONDOWN:
            if (!playing && drag == Drag::None) {
                EndText(true);
                start = p;
                origin = {LONG(ox), LONG(oy)};
                drag = Drag::Pan;
                SetCapture(hwnd);
            }
            return 0;
        case WM_SETCURSOR:
            if (inspect != Inspect::None && LOWORD(lp) == HTCLIENT) {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
                SetCursor(LoadCursorW(nullptr, bar.hover > 0 ? IDC_HAND : IDC_CROSS));
                return TRUE;
            }
            break;
        case WM_MOUSELEAVE:
            pointer = {-1, -1};
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            Move(p);
            return 0;
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
            Finish(false, p);
            return 0;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            Finish(true);
            return 0;
        case WM_MOUSEWHEEL:
            if (!playing && drag == Drag::None) {
                EndText(true);
                ScreenToClient(hwnd, &p);
                float next = std::clamp(zoom * std::pow(1.2f, GET_WHEEL_DELTA_WPARAM(wp) / 120.f), .001f, 16.f);
                ox = p.x - (p.x - ox) * next / zoom;
                oy = p.y - (p.y - oy) * next / zoom;
                zoom = next;
                fit = false;
                Refresh();
            }
            return 0;
        case WM_KEYDOWN:
            if (wp != VK_DELETE || !(lp & (1L << 30)))
                Key(UINT(wp));
            return 0;
        case WM_KEYUP:
            if (wp == VK_SPACE)
                solo = false;
            if (wp == VK_SHIFT && drag == Drag::Mark)
                doc.Marks().SetDrawingConstraint(false);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_KILLFOCUS:
            solo = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case FinishText:
            EndText(wp != 0);
            return 0;
        case WM_TIMER:
            if (wp == 7) {
                if (closing)
                    CloseStep();
                return 0;
            }
            if (wp == recent::Session::Timer) {
                if (closing)
                    return 0;
                if (drag == Drag::None && !edit) {
                    auto result = history.Tick(hwnd, doc, comparison, numberStyle);
                    if (result == ProjectResult::Canceled)
                        Notice(Text(L"History paused. Open Recent to resume.",
                                    L"历史记录已暂停，打开“最近”可恢复。"));
                    else if (result != ProjectResult::Ok)
                        Notice(Text(L"Recent edit not saved. Check limits and disk space.",
                                    L"未记录本次编辑，请检查历史上限和磁盘空间。"));
                }
                return 0;
            }
            if (wp == 5) {
                FinishProject();
                return 0;
            }
            if (wp == 4) {
                FinishExport();
                return 0;
            }
            if (wp == 3 && playing) {
                preview.scene.active ^= 1;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (wp == 2) {
                FinishOcr();
                return 0;
            }
            if (wp == 1) {
                message.clear();
                KillTimer(hwnd, 1);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_DROPFILES: {
            HDROP drop = HDROP(wp);
            struct Drop {
                HDROP d;
                ~Drop() { DragFinish(d); }
            } guard{drop};
            if (playing || drag != Drag::None || recognition.valid())
                return 0;
            EndText(true);
            UINT count = DragQueryFileW(drop, 0xffffffff, nullptr, 0);
            wchar_t path[32768];
            for (UINT i = 0; i < count && i < 32; ++i)
                if (DragQueryFileW(drop, i, path, std::size(path))) {
                    if (ProjectFile(path)) {
                        if (!LaunchProject(path))
                            Notice(ProjectError(ProjectResult::Io));
                        break;
                    }
                    if (doc.scene.layers.size() < 32)
                        Import(FromFile(path));
                }
            return 0;
        }
        case WM_CLOSE:
            if (closing)
                return 0;
            EndText(true);
            closing = true;
            KillTimer(hwnd, 5);
            KillTimer(hwnd, recent::Session::Timer);
            if (saving.valid() || history.Pending())
                SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                             SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            CloseStep();
            return 0;
        case WM_DESTROY:
            cancelExport = true;
            discard = true;
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    static LRESULT CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
        auto self = reinterpret_cast<Window *>(GetWindowLongPtrW(w, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<Window *>(reinterpret_cast<CREATESTRUCTW *>(lp)->lpCreateParams);
            self->hwnd = w;
            SetWindowLongPtrW(w, GWLP_USERDATA, LONG_PTR(self));
        }
        if (!self)
            return DefWindowProcW(w, msg, wp, lp);
        try {
            return self->Message(msg, wp, lp);
        } catch (...) {
            if (msg == WM_LBUTTONUP || msg == WM_LBUTTONDOWN || msg == WM_MOUSEMOVE) {
                self->doc.Marks().CancelPointer();
                if (self->drag == Drag::Layer)
                    self->doc.scene = std::move(self->before);
                self->drag = Drag::None;
                if (GetCapture() == w)
                    ReleaseCapture();
            }
            self->viewport.Invalidate();
            MessageBeep(MB_ICONWARNING);
            return 0;
        }
    }

  public:
    int Run(Image first, std::wstring path = {}, bool fromRecent = false) {
        history.Start(bool(first));
        if (first)
            doc.Add(std::move(first));
        else {
            Project project;
            auto result = fromRecent ? recent::OpenRequest(path, project, design) : LoadProject(path, project);
            if (result != ProjectResult::Ok) {
                MessageBoxW(nullptr, ProjectError(result), L"Nscry", MB_ICONERROR);
                return 1;
            }
            comparison = project.comparison;
            numberStyle = project.numberStyle;
            if (!fromRecent)
                projectPath = std::move(path);
            doc.Restore(std::move(project.scene), std::max(comparison.a, comparison.b));
        }
        WNDCLASSW wc{};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = Proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = ClassName;
        if (!RegisterClassW(&wc))
            return 1;
        RECT area{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
        auto w = std::min(area.right - area.left, LONG(MulDiv(1120, GetDpiForSystem(), 96)));
        auto h = std::min(area.bottom - area.top, LONG(MulDiv(760, GetDpiForSystem(), 96)));
        if (!CreateWindowExW(0, ClassName, Text(L"Nscry · Extended Editor", L"Nscry · 扩展编辑器"),
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, area.left + (area.right - area.left - w) / 2,
                             area.top + (area.bottom - area.top - h) / 2, w, h, nullptr, nullptr, wc.hInstance,
                             this))
            return 1;
        BOOL dark = GetRValue(Colors().window) < 128;
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        if (!projectPath.empty())
            ProjectTitle();
        DragAcceptFiles(hwnd, TRUE);
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        MSG m{};
        while (GetMessageW(&m, nullptr, 0, 0) > 0) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        return 0;
    }
};

Image Initial(const wchar_t *args) {
    uintptr_t handle{};
    int w{}, h{}, lang{}, theme{};
    if (swscanf_s(args, L"%llu %d %d %d %d", &handle, &w, &h, &lang, &theme) != 5 || !SafeSize(w, h))
        return {};
    Handle map{HANDLE(handle)};
    View view{MapViewOfFile(map.value, FILE_MAP_READ, 0, 0, size_t(w) * h * 4)};
    if (!view.data)
        return {};
    plugin_ui::preferences = {sizeof(NskryUiPreferencesV1), LANGID(lang), NskryUiTheme(theme)};
    auto image = std::make_shared<Picture>(w, h);
    image->LoadRgb(view.data);
    return image;
}
} // namespace studio
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR args, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok)
        return 1;
    int result = 1;
    try {
        int count{};
        auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
        struct FreeArgs {
            LPWSTR *ptr;
            ~FreeArgs() {
                if (ptr)
                    LocalFree(ptr);
            }
        } cleanup{argv};
        std::wstring arg = argv && count >= 2 ? argv[1] : L"";
        if (arg == L"--cleanup") {
            studio::recent::Clear(true);
            result = 0;
        } else if (argv && (count == 1 || studio::ProjectFile(arg.c_str()) || arg == L"--recent" ||
                            arg == L"--restore" || arg.starts_with(L"--item:"))) {
            if (count == 4)
                nskry::plugin_ui::preferences = {sizeof(NskryUiPreferencesV1), LANGID(_wtoi(argv[2])),
                                                 NskryUiTheme(_wtoi(argv[3]))};
            bool recent = arg == L"--recent" || arg == L"--restore" || arg.starts_with(L"--item:");
            auto path = count == 1 ? studio::ProjectDialog(nullptr, false) : arg;
            if (recent) {
                if (arg == L"--restore") {
                    auto items = studio::recent::List();
                    path = items.empty() ? studio::recent::ShowRecent(nullptr) : items.front().id;
                } else
                    path = arg == L"--recent" ? studio::recent::ShowRecent(nullptr) : arg.substr(7);
            }
            if (!path.empty())
                result = studio::Window{}.Run({}, std::move(path), recent);
            else
                result = 0;
        } else if (auto image = studio::Initial(args))
            result = studio::Window{}.Run(std::move(image));
    } catch (...) {
    }
    Gdiplus::GdiplusShutdown(token);
    CoUninitialize();
    return result;
}
