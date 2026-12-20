#include "project_archive.h"
#include "inspection.h"
#include "ui/annotation/number_shape.h"

namespace studio::archive {
using namespace nskry;
namespace {
enum Kind { RectangleMark = 1, Oval, Arrow, Line, Pen, Mosaic, Label, Number, Ruler, Region };
struct Mark {
    int kind{}, width = 1, style{}, effect{};
    POINT a{}, b{};
    COLORREF color{};
    bool shadow{}, option{};
    double sx = 1, sy = 1;
    std::wstring text;
    std::vector<POINT> points;
    RECT original{};
    std::vector<RECT> boxes;

    void Capture(const AnnotationShape &shape) {
        shadow = shape.shadow;
        if (auto s = dynamic_cast<const BoundedAnnotation *>(&shape)) {
            a = s->startPt;
            b = s->endPt;
        }
        if (auto s = dynamic_cast<const RectShape *>(&shape)) {
            kind = RectangleMark;
            color = s->color;
            width = s->strokeWidth;
            option = s->filled;
        } else if (auto s = dynamic_cast<const EllipseShape *>(&shape)) {
            kind = Oval;
            color = s->color;
            width = s->strokeWidth;
            option = s->filled;
        } else if (auto s = dynamic_cast<const ArrowShape *>(&shape)) {
            kind = Arrow;
            color = s->color;
            width = s->strokeWidth;
        } else if (auto s = dynamic_cast<const LineShape *>(&shape)) {
            kind = Line;
            color = s->ColorValue();
            width = s->StrokeWidth();
        } else if (auto s = dynamic_cast<const PenShape *>(&shape)) {
            kind = Pen;
            color = s->color;
            width = s->strokeWidth;
            points = s->points;
        } else if (auto s = dynamic_cast<const MosaicShape *>(&shape)) {
            kind = Mosaic;
            width = s->blockSize;
        } else if (auto s = dynamic_cast<const TextShape *>(&shape)) {
            kind = Label;
            color = s->color;
            width = s->fontSize;
            a = s->pt;
            text = s->text;
            sx = s->ScaleX();
            sy = s->ScaleY();
        } else if (auto s = dynamic_cast<const NumberShape *>(&shape)) {
            kind = Number;
            color = s->ColorValue();
            style = s->Style();
        } else if (auto s = dynamic_cast<const Dimension *>(&shape)) {
            kind = Ruler;
            color = s->color;
            width = s->strokeWidth;
            option = s->vertical;
        } else if (auto s = dynamic_cast<const Effect *>(&shape)) {
            kind = Region;
            color = s->color;
            effect = int(s->action);
            original = s->Original();
            boxes = s->Regions();
        } else
            throw ProjectResult::Unsupported;
    }
    void Transfer(Stream &io) {
        kind = io.N(kind, RectangleMark, Region);
        shadow = io.Flag(shadow);
        a = io.Point(a);
        b = io.Point(b);
        color = io.N(color, 0, 0xffffff);
        width = io.N(width, 1, 256);
        option = io.Flag(option);
        switch (kind) {
        case Label:
            sx = io.Scale(sx);
            sy = io.Scale(sy);
            {
                int chars = io.Count(text.size(), io.textLeft);
                Check(chars <= 1024);
                text.resize(chars);
            }
            io.Bytes(text.data(), text.size() * sizeof(wchar_t));
            Check(text.find(L'\0') == std::wstring::npos);
            break;
        case Pen:
            points.resize(io.Count(points.size(), io.pointsLeft));
            Check(!points.empty());
            for (auto &p : points)
                p = io.Point(p);
            break;
        case Number:
            style = io.N(style, 0, 2);
            break;
        case Region:
            effect = io.N(effect, int(Action::Spot), int(Action::TextMask));
            original = io.Box(original);
            boxes.resize(io.Count(boxes.size(), io.pointsLeft));
            for (auto &box : boxes) {
                box = io.Box(box);
                Check(box.left >= original.left && box.right <= original.right && box.top >= original.top &&
                      box.bottom <= original.bottom);
            }
            break;
        case Ruler:
            Check(option ? a.x == b.x : a.y == b.y);
            break;
        }
    }
    std::unique_ptr<AnnotationShape> Restore() {
        switch (kind) {
        case RectangleMark:
            return std::make_unique<RectShape>(a, b, color, width, option);
        case Oval:
            return std::make_unique<EllipseShape>(a, b, color, width, option);
        case Arrow:
            return std::make_unique<ArrowShape>(a, b, color, width);
        case Line:
            return std::make_unique<LineShape>(a, b, color, width);
        case Mosaic:
            return std::make_unique<MosaicShape>(a, b, width);
        case Pen: {
            auto p = std::make_unique<PenShape>(points.front(), color, width);
            p->points = std::move(points);
            p->InvalidateBounds();
            return p;
        }
        case Label: {
            auto t = std::make_unique<TextShape>(a, std::move(text), color, width);
            auto r = t->Bounds();
            Check((r.right - r.left) * sx <= 2000000 && (r.bottom - r.top) * sy <= 2000000);
            t->SetScale(sx, sy);
            return t;
        }
        case Number: {
            auto n = std::make_unique<NumberShape>(POINT{}, 1, color, style, 1);
            n->startPt = a;
            n->endPt = b;
            return n;
        }
        case Ruler:
            return std::make_unique<Dimension>(a, b, option, color, width);
        case Region: {
            auto e = std::make_unique<Effect>(Action(effect), original, color, std::move(boxes));
            e->startPt = a;
            e->endPt = b;
            return e;
        }
        default:
            throw ProjectResult::Unsupported;
        }
    }
};
} // namespace
void Shapes(Stream &io, AnnotationEngine &marks) {
    size_t count = 0;
    if (!io.reading)
        marks.VisitShapes([&](const auto &) { ++count; });
    int n = io.Count(count, io.shapesLeft);
    if (!io.reading) {
        marks.VisitShapes([&](const auto &s) {
            Mark m;
            m.Capture(s);
            m.Transfer(io);
        });
        return;
    }
    AnnotationEngine::Shapes shapes;
    shapes.reserve(n);
    for (int i = 0; i < n; ++i) {
        Mark m;
        m.Transfer(io);
        auto shape = m.Restore();
        shape->shadow = m.shadow;
        shapes.push_back(std::move(shape));
    }
    marks = AnnotationEngine::FromShapes(std::move(shapes));
}
} // namespace studio::archive
