#pragma once
#include "core/settings_manager.h"
#include <functional>
namespace nskry {
class InputPage {
  public:
    InputPage(HWND parent, std::vector<ShortcutDefinition> definitions, std::function<void(bool)> recording);
    void Filter(std::wstring_view query);
    void BindKey(HWND button, const std::wstring& id);
    bool StartInline(HWND button);
    ~InputPage();
    int ContentHeight() const { return m_height; }
    void EnsureVisible(HWND control);
    void SetHeadingFont(HFONT font);
    HWND Hwnd() const {
        return m_hwnd;
    }
    void Load(const UserSettings &settings);
    void Store(UserSettings &settings);
    void Draft(UserSettings &settings) const;
    void Jump(const std::wstring &id);
    void StopRecording(bool accept = false);

  private:
    friend struct InputPageTestAccess;
    struct Row {
        ShortcutDefinition definition;
        HWND label{}, display{}, edit{}, type{}, remove{}, key{};
        int y{};
    };
    struct Heading {
        HWND hwnd{};
        int y{};
        size_t rowsBefore{};
        std::wstring title;
    };
    int RowTop(size_t i) const { return m_rows[i].y; }
    static LRESULT CALLBACK Proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK EditProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT Handle(UINT, WPARAM, LPARAM);
    void Reflow();
    bool m_filterDirty{true};
    void Layout();
    void Scroll(int);
    void TypeDone(size_t);
    void BeginRecord(size_t);
    void CreateRow(size_t);
    void ReleaseRow(size_t);
    HWND m_hwnd{};
    HFONT m_font{}; // Shared settings font. The window owns its lifetime.
    std::vector<Row> m_rows;
    std::vector<Heading> m_headings;
    HWND m_inline{}, m_empty{};
    static LRESULT CALLBACK KeyProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    void UpdateKey(Row& row);
    std::wstring m_query;
    int m_scroll{}, m_height{}, m_extraRowHeight{}, m_recording = -1, m_flashRow = -1, m_flashPhase{};
    input::Recorder m_recorder;
    std::unordered_map<std::wstring, std::wstring> m_values;
    std::function<void(bool)> m_recordState;
};
} // namespace nskry
