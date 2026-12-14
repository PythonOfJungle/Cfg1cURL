#include "ui_internal.hpp"
#include <commdlg.h>
#include <richedit.h>
#include <cwctype>

namespace cfg::ui {
namespace {
using View = std::wstring_view;

// The manual uses simple inline links. Show their destinations as selectable
// text. Never send them to the shell, or rewrite examples inside code fences.
Str inlineText(View line) {
    Str result;
    for (size_t i = 0; i < line.size();) {
        if (line[i] == L'[') {
            size_t label = line.find(L']', i + 1);
            if (label != View::npos && label > i + 1 && line.substr(label, 2) == L"](") {
                size_t url = line.find(L')', label + 2);
                if (url != View::npos && url > label + 2) {
                    result += line.substr(i + 1, label - i - 1);
                    result += L' ';
                    result += line.substr(label + 1, url - label);
                    i = url + 1;
                    continue;
                }
            }
        }
        result += line[i++];
    }
    std::erase(result, L'\x60');
    for (size_t pos = 0; (pos = result.find(L"**", pos)) != Str::npos;)
        result.erase(pos, 2);
    return result;
}

void selectRange(HWND body, LONG start, LONG end) {
    CHARRANGE range{start, end};
    SendMessageW(body, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&range));
}
} // namespace

Manual::Manual(View markdown) {
    bool literal = false;
    for (auto line : split(markdown, L'\n')) {
        while (line.ends_with(L'\r')) line.pop_back();
        if (line.starts_with(L"~~~")) {
            literal = !literal;
            continue;
        }
        const LONG start = static_cast<LONG>(text.size());
        if (literal) {
            text += line;
            if (!line.empty()) spans.push_back({start, static_cast<LONG>(text.size()), 0});
        } else {
            if (line.starts_with(L"|---")) continue;
            while (!line.empty() && std::iswspace(line.back())) line.pop_back();
            line = inlineText(line);
            if (line.starts_with(L'#')) {
                const int depth = static_cast<int>(line.find_first_not_of(L'#'));
                line.erase(0, line.find_first_not_of(L"# "));
                chapters.push_back(start);
                spans.push_back({start, start + static_cast<LONG>(line.size()), std::max(depth, 1)});
            }
            if (line.starts_with(L'|')) {
                line.erase(0, line.find_first_not_of(L'|'));
                line.erase(line.find_last_not_of(L'|') + 1);
                auto cells = split(line, L'|');
                for (auto& cell : cells) cell = trim(cell);
                line = join(cells, L"  —  ");
            }
            text += line;
        }
        text += L'\n';
    }
}

void Manual::load(HWND list, HWND body, int dpi) const {
    // Rich Edit uses a single CR per paragraph. Keep its character offsets
    // identical to the UTF-16 indices collected above, including after CRLF input.
    Str paragraphs = text;
    std::replace(paragraphs.begin(), paragraphs.end(), L'\n', L'\r');
    SendMessageW(body, EM_EXLIMITTEXT, 0, static_cast<LPARAM>(paragraphs.size() + 1));
    SendMessageW(body, EM_AUTOURLDETECT, FALSE, 0);
    SetWindowTextW(body, paragraphs.c_str());
    for (auto span : spans) {
        if (!span.level) continue;
        auto title = text.substr(span.start, span.end - span.start);
        SendMessageW(list, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(title.c_str()));
    }
    SendMessageW(list, CB_SETCURSEL, 0, 0);
    selectRange(body, 0, 0);
    style(body, dpi);
}

void Manual::style(HWND body, int dpi) const {
    CHARRANGE selected{};
    POINT scroll{};
    SendMessageW(body, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selected));
    SendMessageW(body, EM_GETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
    const int margin = MulDiv(12, dpi, 96);
    SendMessageW(body, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));
    SendMessageW(body, EM_SETBKGNDCOLOR, TRUE, 0);
    for (auto span : spans) {
        CHARFORMAT2W fmt{};
        fmt.cbSize = sizeof(fmt);
        fmt.dwMask = CFM_FACE | CFM_COLOR | CFM_SIZE | CFM_BOLD;
        fmt.dwEffects = span.level ? CFE_BOLD : 0;
        fmt.crTextColor = GetSysColor(span.level ? COLOR_HOTLIGHT : COLOR_WINDOWTEXT);
        fmt.yHeight = (span.level == 1 ? 16 : span.level == 2 ? 13 : span.level ? 11 : 10) * 20;
        lstrcpynW(fmt.szFaceName, span.level ? L"Segoe UI" : L"Consolas", LF_FACESIZE);
        selectRange(body, span.start, span.end);
        SendMessageW(body, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&fmt));
    }
    selectRange(body, selected.cpMin, selected.cpMax);
    SendMessageW(body, EM_SETSCROLLPOS, 0, reinterpret_cast<LPARAM>(&scroll));
}

void Manual::goTo(HWND list, HWND body) const {
    auto index = static_cast<size_t>(SendMessageW(list, CB_GETCURSEL, 0, 0));
    if (index >= chapters.size()) return;
    auto start = chapters[index];
    selectRange(body, start, start);
    auto line = SendMessageW(body, EM_EXLINEFROMCHAR, 0, start);
    auto first = SendMessageW(body, EM_GETFIRSTVISIBLELINE, 0, 0);
    SendMessageW(body, EM_LINESCROLL, 0, line - first);
    SendMessageW(body, EM_SCROLLCARET, 0, 0);
}

void Manual::find(HWND input, HWND body, Str query) {
    query = trim(query);
    if (query.empty()) {
        SetFocus(input);
        SendMessageW(input, EM_SETSEL, 0, -1);
        return;
    }
    CHARRANGE selection{};
    SendMessageW(body, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&selection));
    FINDTEXTEXW match{{selection.cpMax, -1}, query.data(), {}};
    auto next = [&] {
        return SendMessageW(body, EM_FINDTEXTEXW, FR_DOWN, reinterpret_cast<LPARAM>(&match)) != -1;
    };
    missing = !next();
    if (missing && selection.cpMax) {
        match.chrg.cpMin = 0;
        missing = !next();
    }
    InvalidateRect(input, nullptr, TRUE);
    if (!missing) {
        selectRange(body, match.chrgText.cpMin, match.chrgText.cpMax);
        SendMessageW(body, EM_SCROLLCARET, 0, 0);
    }
}
} // namespace cfg::ui

namespace cfg {
Str formatManual(std::wstring_view markdown) { return ui::Manual(markdown).text; }
} // namespace cfg
