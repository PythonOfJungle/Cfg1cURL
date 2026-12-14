#pragma once

#include "cfg.hpp"
#include <array>

namespace cfg::ui {

// For launcher entries only the XML path is editable. User-added addresses
// and debugger overrides are kept as typed until Save validates the entire form.
struct Row {
    std::array<Str, 3> cells;
    bool fromLauncher = false;
};
using Rows = std::vector<Row>;
inline bool editableColumn(int columns, int col, bool fromLauncher) {
    return col >= 0 && col < columns && (columns == 2 || col == 2 || (col == 1 && !fromLauncher));
}

Rows baseRows(Bases entries, const StringMap& roots);
Str parseAddress(const Str& address);
Settings readForm(const Settings& previous, const Str& path, const Str& seconds,
                  bool logging, bool autoHttp, const Rows& bases, const Rows& servers);
Str preview(const Link& link, const Settings& saved, bool dirty);

struct Manual {
    struct Span {
        LONG start, end;
        int level; // 0 = literal block, 1..n = heading depth
    };
    Str text;
    std::vector<Span> spans;
    std::vector<LONG> chapters;
    bool missing = false;

    explicit Manual(std::wstring_view markdown);
    void load(HWND list, HWND body, int dpi) const;
    void style(HWND body, int dpi) const;
    void goTo(HWND list, HWND body) const;
    void find(HWND input, HWND body, Str query);
};

} // namespace cfg::ui
