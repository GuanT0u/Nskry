#pragma once
#include <vector>
#include <cstddef>

namespace nskry {
struct ImageRect { int left{}, top{}, right{}, bottom{}; };
struct ImagePiece { ImageRect source, output; };

// Non-destructive, whole-row/whole-column editing. Owns metadata, never pixels.
class ImageEditModel {
    struct Span { int first, last; };
    struct State { std::vector<Span> x, y; ImageRect crop; };
public:
    struct PreparedCut {
        State before;
        State after;
    };

    ImageEditModel(int width = 0, int height = 0);
    int Width() const;
    int Height() const;
    int SourceX(int x) const { return SourceCoordinate(m_state.x, x); }
    int SourceY(int y) const { return SourceCoordinate(m_state.y, y); }
    bool HasCuts() const { return !m_undo.empty(); }
    ImageRect Crop() const { return m_state.crop; }
    bool SetCrop(ImageRect crop);
    bool PrepareCut(bool columns, int first, int second, ImageRect crop, PreparedCut& out) const;
    void ReserveCutUndo() { m_undo.reserve(m_undo.size() + 1); }
    void CommitCut(PreparedCut&& prepared) noexcept;
    bool Cut(bool columns, int first, int second);
    bool CanHistory(bool redo) const noexcept { return redo ? !m_redo.empty() : !m_undo.empty(); }
    void ReserveHistory(bool redo) {
        auto& target = redo ? m_undo : m_redo;
        target.reserve(target.size() + 1);
    }
    bool Undo();
    bool Redo();
    std::vector<ImagePiece> Pieces(ImageRect region) const;
    static constexpr size_t MaxPieces = 128, MaxHistory = 256;
private:
    static int SourceCoordinate(const std::vector<Span>& spans, int coordinate) {
        for (const auto& span : spans) {
            const int length = span.last - span.first;
            if (coordinate < length) return span.first + coordinate;
            coordinate -= length;
        }
        return -1;
    }
    static int Length(const std::vector<Span>& spans);
    static std::vector<Span> Retain(const std::vector<Span>& spans, int first, int last);
    State m_state;
    std::vector<State> m_undo, m_redo;
};
}
