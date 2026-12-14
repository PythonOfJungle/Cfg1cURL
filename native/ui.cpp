#include "ui_internal.hpp"
#include <commctrl.h>
#include <richedit.h>
#include <shobjidl.h>
#include <uxtheme.h>
#include <wrl/client.h>
#include <condition_variable>
#include <future>
#include <mutex>
#include <set>

namespace cfg {

bool promptRetry(HWND owner, const Address& address, const Str& reason) {
    auto text = reason + L"\n\n" + address.key() +
        L"\n\nСохраните изменения, закройте Конфигуратор этой базы и нажмите «Повтор».";
    return MessageBoxW(owner, text.c_str(), L"Cfg1cURL — закройте Конфигуратор",
                       MB_RETRYCANCEL | MB_ICONINFORMATION) == IDRETRY;
}

namespace ui {
namespace {
bool titleBefore(const Str& a, const Str& b) {
    return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE, a.c_str(), -1,
        b.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
}
} // namespace

Rows baseRows(Bases entries, const StringMap& roots) {
    std::stable_sort(entries.begin(), entries.end(),
        [](const BaseEntry& a, const BaseEntry& b) { return titleBefore(a.title, b.title); });
    std::set<Str, LessI> known;
    Rows rows;
    for (const auto& entry : entries) {
        const auto address = entry.address.key();
        if (!known.insert(address).second) continue;
        auto found = roots.find(address);
        rows.push_back({{entry.title, address, found != roots.end() ? found->second : Str{}}, true});
    }
    for (const auto& [address, root] : roots)
        if (!known.contains(address)) rows.push_back({{L"Своя база", address, root}});
    return rows;
}

Str parseAddress(const Str& address) {
    if (address.find(L'?') != Str::npos) throw Error(L"Введите адрес базы без параметров перехода.");
    return Link::parse(trim(address)).address.key();
}

Settings readForm(const Settings& previous, const Str& path, const Str& seconds,
                  bool logging, bool autoHttp, const Rows& bases, const Rows& servers) {
    Settings result;
    result.original = previous.original;
    result.platformPath = trim(path);
    auto time = trim(seconds);
    if (time.empty() || time.size() > 3 || time.find_first_not_of(L"0123456789") != Str::npos ||
        (result.timeoutSeconds = std::stoi(time)) < 10 || result.timeoutSeconds > 600)
        throw Error(L"Время ожидания должно быть от 10 до 600 секунд.");
    result.loggingEnabled = logging;
    result.autoEnableHttpDebug = autoHttp;
    for (size_t i = 0; i < bases.size(); ++i) {
        auto key = trim(bases[i].cells[1]);
        auto root = trim(bases[i].cells[2]);
        if (root.empty() && (bases[i].fromLauncher || key.empty())) continue;
        if (root.empty())
            throw Error(L"Выберите каталог XML для адреса в строке " + std::to_wstring(i + 1) + L".");
        if (!result.xmlRoots.emplace(parseAddress(key), root).second)
            throw Error(L"Адрес базы в строке " + std::to_wstring(i + 1) + L" указан дважды.");
    }
    for (size_t i = 0; i < servers.size(); ++i) {
        auto key = trim(servers[i].cells[0]);
        auto endpoint = trim(servers[i].cells[1]);
        if (key.empty() && endpoint.empty()) continue;
        if (key.empty() || endpoint.empty() || !result.debugServers.emplace(key, endpoint).second)
            throw Error(L"Проверьте строку " + std::to_wstring(i + 1) +
                L" в таблице серверов отладки. Оба поля обязательны, сервер 1С должен быть уникальным.");
    }
    return result;
}

Str preview(const Link& link, const Settings& saved, bool dirty) {
    auto key = link.address.key();
    Strings lines{L"Адрес базы    " + key};
    if (!link.module.empty()) lines.push_back(L"Модуль    " + link.module);
    if (link.line) lines.push_back(L"Строка    " + std::to_wstring(link.line) +
        L"      Колонка    " + std::to_wstring(link.column));
    if (!link.uuid.empty()) lines.push_back(L"UUID    " + link.uuid);
    if (!link.text.empty()) lines.push_back(L"Текст сообщения    " + link.text);
    if (auto it = saved.xmlRoots.find(key); it != saved.xmlRoots.end())
        lines.push_back(L"Выгрузка    " + it->second);
    const auto destination = resolve(link, saved);
    lines.push_back(destination.description);
    if (!link.module.empty())
        lines.push_back(link.address.file() ? L"Отладка    Локальный сервер Конфигуратора" :
                        L"Отладка    " + saved.clusterEndpoint(link.address.server));
    if (dirty) lines.emplace_back(L"Показаны сохранённые настройки.");
    if (destination.target) {
        auto ready = link.withUuid(*destination.target);
        lines.emplace_back();
        if (!ready.empty()) {
            lines.emplace_back(L"Ссылка с UUID для перехода без выгрузки");
            lines.push_back(ready);
        } else lines.emplace_back(TooLong);
    }
    return join(lines, L"\r\n");
}

namespace {
using Microsoft::WRL::ComPtr;

Str browse(HWND owner, bool directory, const Str& current) {
    auto checkResult = [](HRESULT status) {
        if (FAILED(status)) throw Error(winError(status));
    };
    ComPtr<IFileOpenDialog> dialog;
    checkResult(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    FILEOPENDIALOGOPTIONS flags{};
    checkResult(dialog->GetOptions(&flags));
    flags |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    flags |= directory ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST;
    checkResult(dialog->SetOptions(flags));
    checkResult(dialog->SetTitle(directory ? L"Каталог с Configuration.xml или ConfigDumpInfo.xml" :
                                            L"Выбор платформы 1С"));
    if (!directory) {
        const COMDLG_FILTERSPEC filter{L"Конфигуратор (1cv8.exe)", L"1cv8.exe"};
        checkResult(dialog->SetFileTypes(1, &filter));
        checkResult(dialog->SetFileName(L"1cv8.exe"));
    }
    auto folder = directory ? fs::path(current) : fs::path(current).parent_path();
    ComPtr<IShellItem> initial;
    if (!folder.empty() && SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&initial))))
        dialog->SetFolder(initial.Get());
    HRESULT shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    checkResult(shown);
    ComPtr<IShellItem> chosen;
    checkResult(dialog->GetResult(&chosen));
    PWSTR path{};
    checkResult(chosen->GetDisplayName(SIGDN_FILESYSPATH, &path));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> memory(path, CoTaskMemFree);
    return path;
}

Str controlText(HWND window) {
    Str text(GetWindowTextLengthW(window) + 1, L'\0');
    text.resize(GetWindowTextW(window, text.data(), static_cast<int>(text.size())));
    return text;
}

// Both windows use the thread's ordinary dialog keyboard navigation. Coordinates
// are in 96-dpi units, including the minimum frame size and the initial client size.
class Window {
    HFONT normal{}, bold{};
    int minWidth{}, minHeight{};
    HWND initialFocus{};
    static LRESULT CALLBACK dispatch(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        auto self = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            self->window = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (self) {
            try {
                switch (msg) {
                case WM_GETMINMAXINFO: {
                    auto info = reinterpret_cast<MINMAXINFO*>(l);
                    info->ptMinTrackSize = {self->px(self->minWidth), self->px(self->minHeight)};
                    return 0;
                }
                case WM_DPICHANGED:
                    self->dpi = HIWORD(w);
                    self->fonts();
                    self->rescale();
                    {
                        RECT r = *reinterpret_cast<RECT*>(l);
                        SetWindowPos(hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                                     SWP_NOZORDER | SWP_NOACTIVATE);
                    }
                    return 0;
                case WM_SIZE:
                    if (w != SIZE_MINIMIZED && self->initialFocus) self->layout();
                    return 0;
                case WM_CTLCOLORSTATIC: {
                    auto dc = reinterpret_cast<HDC>(w);
                    auto child = reinterpret_cast<HWND>(l);
                    SetBkColor(dc, GetSysColor(COLOR_WINDOW));
                    SetTextColor(dc, GetSysColor(self->heading(child) ? COLOR_HOTLIGHT : COLOR_WINDOWTEXT));
                    return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
                }
                case WM_NCDESTROY:
                    SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                    self->window = nullptr;
                    break;
                default: return self->handle(msg, w, l);
                }
            } catch (const std::exception& e) { self->warning(e); return 0; }
        }
        return DefWindowProcW(hwnd, msg, w, l);
    }
    void fonts() {
        NONCLIENTMETRICSW metrics{};
        metrics.cbSize = sizeof(metrics);
        auto dpiMetrics = reinterpret_cast<decltype(&SystemParametersInfoForDpi)>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SystemParametersInfoForDpi"));
        if (!dpiMetrics || !dpiMetrics(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi))
            SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
        auto font = metrics.lfMessageFont;
        if (!font.lfHeight) font.lfHeight = -px(13);
        HFONT wasNormal = normal, wasBold = bold;
        normal = CreateFontIndirectW(&font);
        font.lfWeight = FW_SEMIBOLD;
        font.lfHeight -= px(1);
        bold = CreateFontIndirectW(&font);
        for (auto child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
            setFont(child);
        if (wasNormal) DeleteObject(wasNormal);
        if (wasBold) DeleteObject(wasBold);
    }
    void setFont(HWND child) {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(heading(child) ? bold : normal), TRUE);
        wchar_t type[16]{};
        if (GetClassNameW(child, type, 16) && lstrcmpiW(type, WC_EDITW) == 0) {
            int margin = px(5);
            SendMessageW(child, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));
        }
    }
protected:
    HWND window{};
    int dpi = 96;
    int px(int logical) const { return MulDiv(logical, dpi, 96); }
    int logical(int pixels) const { return MulDiv(pixels, 96, dpi); }
    HWND get(int id) const { return GetDlgItem(window, id); }
    void set(int id, const Str& value) const { SetWindowTextW(get(id), value.c_str()); }
    Str text(int id) const { return controlText(get(id)); }
    void warning(const std::exception& e) const {
        MessageBoxW(window, message(e).c_str(), L"Cfg1cURL", MB_OK | MB_ICONWARNING);
    }
    HWND create(int id, LPCWSTR type, LPCWSTR caption, DWORD style, DWORD ex = 0) {
        auto child = CreateWindowExW(ex, type, caption, WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1, window,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child) throw Error(winError());
        setFont(child);
        return child;
    }
    void label(int id, LPCWSTR value) {
        create(id, WC_STATICW, value, SS_NOPREFIX | SS_EDITCONTROL);
    }
    void button(int id, LPCWSTR value, DWORD style = BS_PUSHBUTTON) {
        create(id, WC_BUTTONW, value, WS_TABSTOP | style);
    }
    HWND edit(int id, LPCWSTR hint = nullptr, DWORD style = ES_AUTOHSCROLL) {
        auto field = create(id, WC_EDITW, L"", WS_TABSTOP | style, WS_EX_CLIENTEDGE);
        SendMessageW(field, EM_SETLIMITTEXT, 0, 0);
        if (hint) SendMessageW(field, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(hint));
        return field;
    }
    void move(int id, int x, int y, int width, int height) const {
        SetWindowPos(get(id), nullptr, px(x), px(y), px(std::max(width, 1)), px(std::max(height, 1)),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    SIZE client() const {
        RECT r{};
        GetClientRect(window, &r);
        return {logical(r.right), logical(r.bottom)};
    }
    virtual HWND build() = 0;
    virtual void layout() = 0;
    virtual void rescale() {}
    virtual void shown() {}
    virtual bool heading(HWND) const { return false; }
    virtual bool key(const MSG&) { return false; }
    virtual LRESULT handle(UINT msg, WPARAM w, LPARAM l) {
        return DefWindowProcW(window, msg, w, l);
    }
public:
    virtual ~Window() {
        if (window) DestroyWindow(window);
        if (normal) DeleteObject(normal);
        if (bold) DeleteObject(bold);
    }
    void run(const Str& title, int width, int height, int minW, int minH, DWORD style) {
        minWidth = minW;
        minHeight = minH;
        WNDCLASSW cls{};
        cls.lpfnWndProc = dispatch;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.hIcon = LoadIconW(cls.hInstance, MAKEINTRESOURCEW(IconId));
        cls.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        cls.lpszClassName = L"Cfg1cURL.Window";
        if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) throw Error(winError());
        POINT point{};
        GetCursorPos(&point);
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTOPRIMARY), &info);
        const auto& work = info.rcWork;
        style |= WS_CLIPCHILDREN;
        if (!CreateWindowExW(WS_EX_CONTROLPARENT, cls.lpszClassName, title.c_str(), style,
                             work.left, work.top, 1, 1, nullptr, nullptr, cls.hInstance, this))
            throw Error(winError());
        auto user = GetModuleHandleW(L"user32.dll");
        auto getDpi = reinterpret_cast<decltype(&GetDpiForWindow)>(GetProcAddress(user, "GetDpiForWindow"));
        if (getDpi) dpi = getDpi(window);
        else {
            auto dc = GetDC(window);
            dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
            if (dc) ReleaseDC(window, dc);
        }
        fonts();
        RECT frame{0, 0, px(width), px(height)};
        auto adjust = reinterpret_cast<decltype(&AdjustWindowRectExForDpi)>(
            GetProcAddress(user, "AdjustWindowRectExForDpi"));
        if (!adjust || !adjust(&frame, style, FALSE, WS_EX_CONTROLPARENT, dpi))
            AdjustWindowRectEx(&frame, style, FALSE, WS_EX_CONTROLPARENT);
        int cx = std::min(frame.right - frame.left, work.right - work.left);
        int cy = std::min(frame.bottom - frame.top, work.bottom - work.top);
        SetWindowPos(window, nullptr, (work.left + work.right - cx) / 2, (work.top + work.bottom - cy) / 2,
                     cx, cy, SWP_NOZORDER | SWP_NOACTIVATE);
        initialFocus = build();
        layout();
        ShowWindow(window, SW_SHOWNORMAL);
        SetFocus(initialFocus);
        UpdateWindow(window);
        shown();
        MSG msg{};
        while (window) {
            auto state = GetMessageW(&msg, nullptr, 0, 0);
            if (state < 0) throw Error(winError());
            if (!state) break;
            try {
                if ((msg.message == WM_KEYDOWN || msg.message == WM_CHAR) && key(msg)) continue;
                if (!IsDialogMessageW(window, &msg)) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            } catch (const std::exception& e) { warning(e); }
        }
    }
};

class Picker final : public Window {
    const Strings& keys;
    enum { List = 100 };
    HWND build() override {
        auto list = create(List, WC_LISTBOXW, L"", WS_TABSTOP | WS_VSCROLL | WS_HSCROLL |
            LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, WS_EX_CLIENTEDGE);
        for (const auto& key : keys) {
            if (SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(key.c_str())) < 0)
                throw Error(L"Не удалось заполнить список баз.");
        }
        button(IDOK, L"Открыть", BS_DEFPUSHBUTTON);
        button(IDCANCEL, L"Отмена");
        EnableWindow(get(IDOK), FALSE);
        rescale();
        return list;
    }
    void rescale() override {
        auto list = get(List);
        HDC dc = GetDC(list);
        auto old = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(list, WM_GETFONT, 0, 0)));
        LONG maxWidth = 0;
        for (const auto& key : keys) {
            SIZE size{};
            GetTextExtentPoint32W(dc, key.c_str(), static_cast<int>(key.size()), &size);
            maxWidth = std::max(maxWidth, size.cx);
        }
        SelectObject(dc, old);
        ReleaseDC(list, dc);
        SendMessageW(list, LB_SETHORIZONTALEXTENT, maxWidth + px(12), 0);
    }
    void layout() override {
        auto [w, h] = client();
        move(List, 14, 14, w - 28, h - 72);
        move(IDOK, w - 226, h - 44, 102, 30);
        move(IDCANCEL, w - 116, h - 44, 102, 30);
    }
    bool key(const MSG& msg) override {
        if (msg.message != WM_KEYDOWN || msg.wParam != VK_RETURN || msg.hwnd != get(List)) return false;
        SendMessageW(window, WM_COMMAND, IDOK, 0);
        return true;
    }
    LRESULT handle(UINT msg, WPARAM w, LPARAM l) override {
        if (msg == WM_COMMAND) {
            auto index = static_cast<size_t>(SendMessageW(get(List), LB_GETCURSEL, 0, 0));
            if (LOWORD(w) == List && HIWORD(w) == LBN_SELCHANGE)
                EnableWindow(get(IDOK), index < keys.size());
            if ((LOWORD(w) == IDOK || (LOWORD(w) == List && HIWORD(w) == LBN_DBLCLK)) && index < keys.size()) {
                result = keys[index];
                DestroyWindow(window);
            } else if (LOWORD(w) == IDCANCEL) DestroyWindow(window);
            return 0;
        }
        return Window::handle(msg, w, l);
    }
public:
    explicit Picker(const Strings& keys) : keys(keys) {}
    Str result;
};

// The list controls request text from this model. Sorting reorders the actual
// rows so that a validation error can always refer to the displayed row number.
struct Grid {
    HWND view{};
    Rows rows;
    int columns{};
    int column{};
    int sortBy = -1;
    bool ascending = true;
    std::array<int, 3> widths{};
    int previousWidth{};

    void init(HWND list, std::initializer_list<LPCWSTR> titles, std::array<int, 3> weights) {
        view = list;
        widths = weights;
        SetWindowTheme(view, L"Explorer", nullptr);
        ListView_SetExtendedListViewStyle(view, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        for (auto title : titles) {
            LVCOLUMNW field{};
            field.mask = LVCF_TEXT | LVCF_WIDTH;
            field.pszText = const_cast<LPWSTR>(title);
            field.cx = 100;
            ListView_InsertColumn(view, columns, &field);
            ++columns;
        }
    }
    void fit() {
        RECT r{};
        GetClientRect(view, &r);
        if (!r.right || previousWidth == r.right) return;
        if (previousWidth) {
            // Keep the user's proportions after a window resize.
            for (int i = 0; i < columns; ++i)
                widths[i] = std::max(1, ListView_GetColumnWidth(view, i));
        }
        previousWidth = r.right;
        int total = widths[0] + widths[1] + widths[2], remaining = previousWidth;
        for (int i = 0; i < columns; ++i) {
            auto width = i == columns - 1 ? remaining : MulDiv(previousWidth, widths[i], total);
            ListView_SetColumnWidth(view, i, width);
            remaining -= width;
        }
    }
    int selected() const { return ListView_GetNextItem(view, -1, LVNI_SELECTED); }
    int count() const { return static_cast<int>(rows.size()); }
    bool editable(int row, int col) const {
        return row >= 0 && row < count() && editableColumn(columns, col, rows[row].fromLauncher);
    }
    void reload(int row) {
        ListView_SetItemCountEx(view, count(), LVSICF_NOSCROLL);
        ListView_SetItemState(view, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        int target = std::min(row, count() - 1);
        if (target >= 0) {
            ListView_SetItemState(view, target, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(view, target, FALSE);
        }
        fit();
        InvalidateRect(view, nullptr, FALSE);
    }
    void showText(NMLVDISPINFOW& notification) {
        auto& item = notification.item;
        if ((item.mask & LVIF_TEXT) && item.iItem >= 0 && item.iItem < count() &&
            item.iSubItem >= 0 && item.iSubItem < columns)
            item.pszText = rows[item.iItem].cells[item.iSubItem].data();
    }
    LRESULT drawFocus(NMLVCUSTOMDRAW& draw) const {
        const auto& item = draw.nmcd;
        if (GetFocus() != view) return CDRF_DODEFAULT;
        if (item.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
        if (item.dwDrawStage == CDDS_ITEMPREPAINT && (item.uItemState & CDIS_FOCUS))
            return CDRF_NOTIFYPOSTPAINT;
        if (item.dwDrawStage == CDDS_ITEMPOSTPAINT) {
            RECT cell{};
            if (ListView_GetSubItemRect(view, static_cast<int>(item.dwItemSpec), column, LVIR_BOUNDS, &cell)) {
                if (!column) cell.right = cell.left + ListView_GetColumnWidth(view, 0);
                InflateRect(&cell, -1, -1);
                DrawFocusRect(item.hdc, &cell);
            }
        }
        return CDRF_DODEFAULT;
    }
    void sort(int by) {
        if (by < 0 || by >= columns) return;
        ascending = sortBy != by || !ascending;
        sortBy = by;
        const int row = selected();
        std::vector<int> order;
        for (int i = 0; i < count(); ++i) order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
            if (!ascending) std::swap(a, b);
            return titleBefore(rows[a].cells[by], rows[b].cells[by]);
        });
        Rows sorted;
        int next = -1;
        for (int index : order) {
            if (index == row) next = static_cast<int>(sorted.size());
            sorted.push_back(std::move(rows[index]));
        }
        rows = std::move(sorted);
        auto header = ListView_GetHeader(view);
        for (int i = 0; i < columns; ++i) {
            HDITEMW item{};
            item.mask = HDI_FORMAT;
            Header_GetItem(header, i, &item);
            item.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
            if (i == by) item.fmt |= ascending ? HDF_SORTUP : HDF_SORTDOWN;
            Header_SetItem(header, i, &item);
        }
        reload(next);
    }
};

// Only the UI thread touches HWNDs. One timer drains progress while a navigation
// is active. The worker can ask for a retry without holding the UI mutex.
struct Operation {
    std::atomic_bool cancelled{false};
    std::mutex mutex;
    std::condition_variable answered;
    Str progress, reason;
    std::optional<bool> retry;
    Address address;
    std::future<Result> task;

    void start(Link link, bool refresh) {
        address = link.address;
        task = std::async(std::launch::async, [this, link = std::move(link), refresh] {
            Options options;
            options.refreshOnly = refresh;
            options.cancel = &cancelled;
            options.progress = [this](const Str& text) {
                std::lock_guard lock(mutex);
                progress = text;
            };
            options.retry = [this](const Str& text) {
                std::unique_lock lock(mutex);
                reason = text;
                retry.reset();
                answered.wait(lock, [this] { return cancelled || retry.has_value(); });
                return !cancelled && *retry;
            };
            return navigate(link, Settings::load(), options);
        });
    }
    void answer(bool value) {
        std::lock_guard lock(mutex);
        retry = value;
        answered.notify_one();
    }
    void cancel() {
        cancelled = true;
        answer(false);
    }
    ~Operation() {
        cancel();
        if (task.valid()) task.wait();
    }
};

enum Page { Navigation, BasesPage, ServersPage, PlatformPage, CodexPage, LogPage, HelpPage };
enum Control {
    Tabs = 100, Editor, Divider, Status, Save, Close,
    Protocol, Register, LinkLabel, Url, CheckLink, OpenLink, RefreshCache, Shortcuts, Output, Examples, LinkHelp,
    BaseHelp, BaseExamples, BaseList, AddBase, Folder, ClearRoot, Insert,
    ServerHelp, ServerExamples, ServerList, AddServer, DeleteServer,
    PlatformLabel, PlatformPath, FindPlatform, AutoPlatform, TimeLabel, Timeout, Spinner, AutoHttp, CacheTitle, CacheHelp,
    CodexTitle, CodexHelp, Connect, Disconnect, Feedback, CodexUsage, ExampleTitle, Example, Fallback,
    Journal, Logging, Reload, ClearLog,
    Chapters, Search, Next, Body
};
struct PageInfo { LPCWSTR title; int first, last; };
constexpr PageInfo pages[] = {
    {L"Переход", Protocol, LinkHelp}, {L"Базы и XML", BaseHelp, Insert},
    {L"Серверы отладки", ServerHelp, DeleteServer}, {L"Платформа", PlatformLabel, CacheHelp},
    {L"Codex", CodexTitle, Fallback}, {L"Журнал", Journal, ClearLog}, {L"Справка (F1)", Chapters, Body}
};

class Application final : public Window {
    Settings settings;
    Grid bases, servers;
    Manual manual{decode(resource(ManualId))};
    HBRUSH noMatch = CreateSolidBrush(RGB(255, 228, 225));
    bool ready = false, dirty = false, registered = false, closeWhenDone = false;
    int current = -1;
    Grid* editing{};
    int editRow{}, editColumn{};
    std::unique_ptr<Operation> operation;

    bool heading(HWND child) const override {
        switch (GetDlgCtrlID(child)) {
        case LinkLabel: case PlatformLabel: case CacheTitle: case CodexTitle: case ExampleTitle: return true;
        default: return false;
        }
    }

    HWND build() override {
        auto tabs = create(Tabs, WC_TABCONTROLW, L"", WS_TABSTOP | WS_CLIPSIBLINGS | TCS_FOCUSONBUTTONDOWN);
        for (int i = 0; i < static_cast<int>(std::size(pages)); ++i) {
            TCITEMW tab{};
            tab.mask = TCIF_TEXT;
            tab.pszText = const_cast<LPWSTR>(pages[i].title);
            TabCtrl_InsertItem(tabs, i, &tab);
        }
        constexpr DWORD viewer = ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL;
        label(Protocol, L"");
        button(Register, L"Зарегистрировать");
        label(LinkLabel, L"Ссылка  cfg1c://");
        auto input = edit(Url, L"Вставьте ссылку или выберите базу на вкладке «Базы и XML»");
        button(CheckLink, L"Проверить адрес");
        button(OpenLink, L"Открыть в Конфигураторе");
        button(RefreshCache, L"Обновить кэш UUID");
        label(Shortcuts, L"Enter проверяет адрес без запуска 1С. Ctrl+Enter открывает ссылку.");
        edit(Output, nullptr, viewer);
        label(Examples, L"cfg1c://file/C:/Bases/Test?module=ОбщийМодуль.Обмен.Модуль\r\n"
                        L"cfg1c://server/host:1541/Test?module=Обмен&line=125&column=7&text=Проверить%20сумму");
        label(LinkHelp, L"Адрес открывает базу, module — модуль, line — строку. Для строки можно добавить &uuid=UUID объекта.");

        constexpr DWORD table = WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS;
        label(BaseHelp, L"Для перехода из Codex укажите каталог XML-выгрузки. Для обычных ссылок cfg1c:// он необязателен.");
        label(BaseExamples, L"Примеры адресов    cfg1c://file/C:/Bases/Test    ·    cfg1c://server/host/Test");
        bases.init(create(BaseList, WC_LISTVIEWW, L"", table, WS_EX_CLIENTEDGE),
                   {L"Название в 1С", L"Адрес базы", L"Каталог XML-выгрузки"}, {24, 38, 38});
        button(AddBase, L"Добавить адрес");
        button(Folder, L"Выбрать каталог…");
        button(ClearRoot, L"Убрать привязку");
        button(Insert, L"Вставить в ссылку");

        label(ServerHelp, L"По умолчанию используется сервер базы и порт 1550. Укажите здесь только исключения.");
        label(ServerExamples, L"Пример    SERVER:2541    →    http://debug-host:2550");
        servers.init(create(ServerList, WC_LISTVIEWW, L"", table, WS_EX_CLIENTEDGE),
                     {L"Сервер 1С (Srvr)", L"Адрес сервера отладки"}, {42, 58, 0});
        button(AddServer, L"Добавить сервер");
        button(DeleteServer, L"Удалить");
        for (auto& [server, endpoint] : settings.debugServers) servers.rows.push_back({{server, endpoint, {}}});
        servers.reload(0);
        auto editor = edit(Editor);
        ShowWindow(editor, SW_HIDE);

        label(PlatformLabel, L"Исполняемый файл Конфигуратора");
        edit(PlatformPath, L"Автоматический выбор установленной версии");
        set(PlatformPath, settings.platformPath);
        button(FindPlatform, L"Выбрать…");
        button(AutoPlatform, L"Авто");
        label(TimeLabel, L"Время ожидания выгрузки и запуска, с на каждый этап");
        auto timeout = edit(Timeout, nullptr, ES_NUMBER | ES_RIGHT);
        SendMessageW(timeout, EM_SETLIMITTEXT, 3, 0);
        auto spin = create(Spinner, UPDOWN_CLASSW, L"", UDS_ARROWKEYS | UDS_SETBUDDYINT | UDS_NOTHOUSANDS);
        SendMessageW(spin, UDM_SETBUDDY, reinterpret_cast<WPARAM>(timeout), 0);
        SendMessageW(spin, UDM_SETRANGE32, 10, 600);
        SendMessageW(spin, UDM_SETPOS32, 0, std::clamp(settings.timeoutSeconds, 10, 600));
        button(AutoHttp, L"Автоматически включать HTTP-отладку перед запуском Конфигуратора", BS_AUTOCHECKBOX | BS_MULTILINE);
        CheckDlgButton(window, AutoHttp, settings.autoEnableHttpDebug ? BST_CHECKED : BST_UNCHECKED);
        label(CacheTitle, L"Кэш UUID");
        label(CacheHelp, L"Для перехода на строку Cfg1cURL получает недостающие UUID автоматически. "
                         L"Срока действия у кэша нет.\r\n\r\nДля принудительного обновления укажите базу "
                         L"на вкладке «Переход» и нажмите «Обновить кэш UUID».");

        label(CodexTitle, L"Интеграция с Codex");
        label(CodexHelp, L"Установщик подключает обработчик и навык для текущего пользователя. Здесь можно повторить "
                         L"или отменить подключение. После подключения или обновления перезапустите Codex.");
        button(Connect, L"Подключить к Codex");
        button(Disconnect, L"Отключить от Codex");
        label(Feedback, L"");
        label(CodexUsage, L"В проекте 1С навык $cfg1curl поможет привязать базу. Вручную укажите каталог в «Базы и XML» "
                          L"и выберите Cfg1cURL в меню «Открыть».\r\n\r\nВ чате нажмите Ctrl и щёлкните по ссылке. "
                          L"В Markdown откройте файл модуля и нажмите «Открыть».");
        label(ExampleTitle, L"Пример ссылки в документе рядом с каталогом CommonModules");
        edit(Example, nullptr, ES_READONLY | ES_AUTOHSCROLL);
        set(Example, L"[ОбщийМодуль.Обмен.Модуль](./CommonModules/Обмен/Ext/Module.bsl#L9C6)");
        label(Fallback, L"Файлы за пределами привязанных каталогов и файлы других типов открываются в Проводнике.");

        edit(Journal, nullptr, viewer);
        button(Logging, L"Вести журнал", BS_AUTOCHECKBOX);
        CheckDlgButton(window, Logging, settings.loggingEnabled ? BST_CHECKED : BST_UNCHECKED);
        button(Reload, L"Обновить");
        button(ClearLog, L"Очистить журнал");

        auto chapters = create(Chapters, WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST);
        edit(Search, L"Поиск по справке (Ctrl+F)");
        button(Next, L"Найти далее");
        auto body = create(Body, MSFTEDIT_CLASS, L"", WS_TABSTOP | viewer | ES_NOHIDESEL, WS_EX_CLIENTEDGE);
        manual.load(chapters, body, dpi);
        create(Divider, WC_STATICW, L"", SS_ETCHEDHORZ);
        create(Status, WC_STATICW, L"", SS_NOPREFIX | SS_ENDELLIPSIS | SS_CENTERIMAGE);
        button(Save, L"Сохранить");
        button(Close, L"Закрыть");
        EnableWindow(get(Save), FALSE);
        showPage(Navigation);
        return input;
    }

    void shown() override {
        Bases entries;
        try { entries = readBases(); }
        catch (const std::exception& e) { warning(e); }
        bases.rows = baseRows(std::move(entries), settings.xmlRoots);
        bases.reload(0);
        ready = true;
    }

    void rescale() override {
        if (current >= 0) manual.style(get(Body), dpi);
    }

    void layout() override {
        if (current < 0) return;
        finishEdit();
        const auto [width, height] = client();
        constexpr int left = 20, top = 52;
        const int w = width - 2 * left, bottom = height - 76;
        move(Tabs, 12, 10, width - 24, 28);
        move(Divider, 0, height - 60, width, 2);
        move(Status, left, height - 45, w - 252, 30);
        move(Save, width - left - 230, height - 45, 110, 30);
        move(Close, width - left - 110, height - 45, 110, 30);
        auto place = [&](int id, int x, int y, int cx, int cy) { move(id, left + x, y, cx, cy); };
        auto line = [&](int id, int y, int cy = 22) { place(id, 0, y, w, cy); };
        auto buttons = [&](int id, int y, std::initializer_list<int> widths) {
            int x = 0;
            for (int cx : widths) { place(id++, x, y, cx, 30); x += cx + 8; }
        };
        switch (current) {
        case Navigation: {
            place(Protocol, 0, top, w - 172, 36);
            place(Register, w - 160, top - 4, 160, 30);
            line(LinkLabel, 94);
            line(Url, 118, 27);
            buttons(CheckLink, 155, {146, 205, 166});
            line(Shortcuts, 192);
            int help = bottom - 77;
            line(Output, 218, help - 228);
            line(Examples, help, 39);
            line(LinkHelp, help + 41, 36);
            break;
        }
        case BasesPage:
        case ServersPage: {
            bool xml = current == BasesPage;
            line(xml ? BaseHelp : ServerHelp, top, 36);
            line(xml ? BaseExamples : ServerExamples, 90);
            line(xml ? BaseList : ServerList, 116, bottom - 156);
            if (xml) buttons(AddBase, bottom - 30, {138, 158, 148, 157});
            else buttons(AddServer, bottom - 30, {150, 100});
            (xml ? bases : servers).fit();
            break;
        }
        case PlatformPage:
            line(PlatformLabel, top);
            place(PlatformPath, 0, 80, w - 208, 26);
            place(FindPlatform, w - 198, 78, 111, 30);
            place(AutoPlatform, w - 79, 78, 79, 30);
            place(TimeLabel, 0, 131, 404, 28);
            place(Timeout, 412, 126, 62, 26);
            place(Spinner, 474, 126, 20, 26);
            line(AutoHttp, 165, 40);
            line(CacheTitle, 224);
            line(CacheHelp, 252, 112);
            break;
        case CodexPage:
            line(CodexTitle, top);
            line(CodexHelp, 78, 54);
            buttons(Connect, 134, {174, 174});
            line(Feedback, 170, 34);
            line(CodexUsage, 205, 86);
            line(ExampleTitle, 292);
            line(Example, 318, 26);
            line(Fallback, 354, 36);
            break;
        case LogPage:
            line(Journal, top, bottom - top - 42);
            buttons(Logging, bottom - 30, {146, 110, 154});
            break;
        case HelpPage: {
            int chapterWidth = (w - 136) * 48 / 100;
            place(Chapters, 0, top + 3, chapterWidth, 330);
            place(Search, chapterWidth + 8, top + 2, w - chapterWidth - 136, 26);
            place(Next, w - 120, top, 120, 30);
            line(Body, top + 40, bottom - top - 40);
            break;
        }
        }
    }

    void showPage(int page) {
        if (page == current || page < 0 || page >= static_cast<int>(std::size(pages))) return;
        finishEdit();
        for (auto section : pages)
            for (int id = section.first; id <= section.last; ++id) ShowWindow(get(id), SW_HIDE);
        current = page;
        TabCtrl_SetCurSel(get(Tabs), page);
        layout();
        for (int id = pages[page].first; id <= pages[page].last; ++id)
            ShowWindow(get(id), SW_SHOWNA);
        if (page == Navigation) refreshRegistration();
        if (page == LogPage) refreshLog();
    }

    void refreshRegistration() {
        try {
            auto state = inspectProtocol();
            registered = state == Registration::Portable;
            LPCWSTR description = L"Протокол cfg1c:// занят другим обработчиком.";
            switch (state) {
            case Registration::Machine:
                description = L"Установщик зарегистрировал cfg1c:// для всех пользователей.";
                break;
            case Registration::User:
                description = L"Установщик зарегистрировал cfg1c:// для текущего пользователя.";
                break;
            case Registration::Portable:
                description = L"Ссылки cfg1c:// открываются в этой копии Cfg1cURL.";
                break;
            case Registration::Free:
                description = L"Протокол cfg1c:// свободен. Регистрация действует для текущего пользователя.";
                break;
            case Registration::Occupied: break;
            }
            set(Protocol, description);
            set(Register, registered ? L"Снять регистрацию" : L"Зарегистрировать");
            ShowWindow(get(Register), state == Registration::Machine || state == Registration::User ? SW_HIDE : SW_SHOWNA);
            EnableWindow(get(Register), state == Registration::Free || registered);
        } catch (const std::exception& e) {
            EnableWindow(get(Register), FALSE);
            set(Protocol, message(e));
        }
    }

    void refreshLog() {
        try {
            auto data = readLog();
            set(Journal, trim(data).empty() ? L"Журнал пока пуст." : data);
            int length = GetWindowTextLengthW(get(Journal));
            SendMessageW(get(Journal), EM_SETSEL, length, length);
            SendMessageW(get(Journal), EM_SCROLLCARET, 0, 0);
        } catch (const std::exception& e) { set(Journal, message(e)); }
    }

    void changed() {
        if (!ready || dirty) return;
        dirty = true;
        EnableWindow(get(Save), TRUE);
        set(Status, L"Есть несохранённые изменения");
    }

    void beginEdit(Grid& grid, int row, int col) {
        if (!grid.editable(row, col)) return;
        finishEdit();
        ListView_EnsureVisible(grid.view, row, FALSE);
        RECT cell{};
        if (!ListView_GetSubItemRect(grid.view, row, col, LVIR_BOUNDS, &cell)) return;
        if (col == 0) cell.right = cell.left + ListView_GetColumnWidth(grid.view, 0);
        RECT viewport{};
        GetClientRect(grid.view, &viewport);
        if (cell.left < 0 || cell.right > viewport.right) {
            ListView_Scroll(grid.view, cell.left, 0);
            ListView_GetSubItemRect(grid.view, row, col, LVIR_BOUNDS, &cell);
            if (col == 0) cell.right = cell.left + ListView_GetColumnWidth(grid.view, 0);
        }
        cell.right = std::min(cell.right, viewport.right);
        MapWindowPoints(grid.view, window, reinterpret_cast<POINT*>(&cell), 2);
        editing = &grid;
        editRow = row;
        editColumn = grid.column = col;
        auto input = get(Editor);
        set(Editor, grid.rows[row].cells[col]);
        SetWindowPos(input, HWND_TOP, cell.left, cell.top - px(2), std::max<int>(cell.right - cell.left, px(50)),
                     std::max<int>(cell.bottom - cell.top + px(4), px(24)), SWP_SHOWWINDOW);
        SetFocus(input);
        SendMessageW(input, EM_SETSEL, 0, -1);
    }

    void finishEdit(bool commit = true) {
        auto grid = std::exchange(editing, nullptr);
        if (!grid) return;
        auto input = get(Editor);
        if (commit) {
            auto& cell = grid->rows[editRow].cells[editColumn];
            auto value = text(Editor);
            if (value != cell) {
                cell = std::move(value);
                ListView_RedrawItems(grid->view, editRow, editRow);
                changed();
            }
        }
        if (GetFocus() == input) SetFocus(grid->view);
        ShowWindow(input, SW_HIDE);
    }

    void add(Grid& grid) {
        finishEdit();
        Row row{};
        if (&grid == &bases) row.cells[0] = L"Своя база";
        grid.rows.push_back(std::move(row));
        grid.reload(grid.count() - 1);
        beginEdit(grid, grid.count() - 1, &grid == &bases ? 1 : 0);
        changed();
    }

    void clear(Grid& grid) {
        finishEdit(false);
        int row = grid.selected();
        if (row < 0) return;
        if (grid.rows[row].fromLauncher) grid.rows[row].cells[2].clear();
        else grid.rows.erase(grid.rows.begin() + row);
        grid.reload(row);
        changed();
    }

    void browseRoot() {
        finishEdit();
        int row = bases.selected();
        if (row < 0) return;
        auto& root = bases.rows[row].cells[2];
        auto path = browse(window, true, trim(root));
        if (path.empty() || path == root) return;
        root = std::move(path);
        ListView_RedrawItems(bases.view, row, row);
        changed();
    }

    void insertAddress() {
        finishEdit();
        int row = bases.selected();
        if (row < 0) return;
        auto key = parseAddress(bases.rows[row].cells[1]);
        showPage(Navigation);
        set(Url, key);
        SetFocus(get(Url));
        SendMessageW(get(Url), EM_SETSEL, key.size(), key.size());
        checkLink();
    }

    bool save() {
        finishEdit();
        try {
            auto next = readForm(settings, text(PlatformPath), text(Timeout),
                                 IsDlgButtonChecked(window, Logging) == BST_CHECKED,
                                 IsDlgButtonChecked(window, AutoHttp) == BST_CHECKED, bases.rows, servers.rows);
            next.save();
            settings = std::move(next);
            dirty = false;
            EnableWindow(get(Save), FALSE);
            set(Status, L"Настройки сохранены");
            set(Output, L"");
            return true;
        } catch (const std::exception& e) { warning(e); return false; }
    }

    void checkLink() {
        try {
            auto link = Link::parse(trim(text(Url)));
            set(Output, preview(link, Settings::load(), dirty));
        } catch (const std::exception& e) { set(Output, message(e)); }
    }

    void start(bool refresh) {
        if (operation) return;
        try {
            auto link = Link::parse(trim(text(Url)));
            if (dirty && (MessageBoxW(window, L"Сохранить изменения перед выполнением команды?", L"Cfg1cURL",
                MB_OKCANCEL | MB_ICONQUESTION) != IDOK || !save())) return;
            auto next = std::make_unique<Operation>();
            if (!SetTimer(window, 1, 60, nullptr)) throw Error(winError());
            next->start(std::move(link), refresh);
            operation = std::move(next);
        } catch (const std::exception& e) {
            KillTimer(window, 1);
            set(Output, message(e));
            return;
        }
        set(Close, L"Отменить");
        set(Status, L"Ожидаю Конфигуратор…");
        set(Output, L"");
        SetFocus(get(Close));
        EnableWindow(get(Tabs), FALSE);
        for (int id = Protocol; id <= LinkHelp; ++id) EnableWindow(get(id), FALSE);
    }

    void poll() {
        if (!operation) return;
        Str progress, reason;
        {
            std::lock_guard lock(operation->mutex);
            progress.swap(operation->progress);
            reason.swap(operation->reason);
        }
        if (!progress.empty()) set(Status, progress);
        if (!reason.empty() && !operation->cancelled)
            operation->answer(promptRetry(window, operation->address, reason));
        if (operation->task.wait_for(0ms) != std::future_status::ready) return;
        KillTimer(window, 1);
        Str output;
        try { output = operation->task.get().message; }
        catch (const Cancelled&) { output = L"Операция отменена."; }
        catch (const std::exception& e) { output = message(e); }
        operation.reset();
        if (closeWhenDone) { DestroyWindow(window); return; }
        EnableWindow(get(Tabs), TRUE);
        for (int id = Protocol; id <= LinkHelp; ++id) EnableWindow(get(id), TRUE);
        refreshRegistration();
        set(Close, L"Закрыть");
        set(Status, L"");
        set(Output, output);
    }

    void close() {
        if (operation) {
            closeWhenDone = true;
            operation->cancel();
            return;
        }
        finishEdit();
        if (dirty) {
            int answer = MessageBoxW(window, L"Сохранить изменения?", L"Cfg1cURL", MB_YESNOCANCEL | MB_ICONQUESTION);
            if (answer != IDNO && (answer != IDYES || !save())) return;
        }
        DestroyWindow(window);
    }

    void action(int id) {
        if (operation) {
            if (id == Close || id == IDCANCEL) operation->cancel();
            return;
        }
        switch (id) {
        case Save: save(); break;
        case Close: close(); break;
        case Register:
            try { changeProtocol(!registered); }
            catch (const std::exception& e) { warning(e); }
            refreshRegistration();
            break;
        case CheckLink: checkLink(); break;
        case OpenLink: start(false); break;
        case RefreshCache: start(true); break;
        case AddBase: add(bases); break;
        case Folder: browseRoot(); break;
        case ClearRoot: clear(bases); break;
        case Insert: insertAddress(); break;
        case AddServer: add(servers); break;
        case DeleteServer: clear(servers); break;
        case AutoPlatform: set(PlatformPath, L""); break;
        case FindPlatform: {
            auto result = browse(window, false, text(PlatformPath));
            if (!result.empty()) set(PlatformPath, result);
            break;
        }
        case Connect: case Disconnect:
            set(Feedback, L"");
            changeCodex(id == Connect);
            set(Feedback, id == Connect ? L"Обработчик и навык подключены. Перезапустите Codex." :
                L"Регистрация этой копии снята. Другие обработчики сохранены. Перезапустите Codex.");
            break;
        case AutoHttp: case Logging: changed(); break;
        case Reload: refreshLog(); break;
        case ClearLog:
            if (MessageBoxW(window, L"Удалить все записи журнала Cfg1cURL, включая предыдущую копию?",
                L"Очистка журнала", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
                try { clearLog(); }
                catch (const std::exception& e) { warning(e); }
                refreshLog();
            }
            break;
        case Next: manual.find(get(Search), get(Body), text(Search)); break;
        }
    }

    LRESULT notify(NMHDR* info) {
        if (info->idFrom == Tabs && info->code == TCN_SELCHANGE) showPage(TabCtrl_GetCurSel(get(Tabs)));
        if (info->idFrom != BaseList && info->idFrom != ServerList) return 0;
        Grid& grid = info->idFrom == BaseList ? bases : servers;
        switch (info->code) {
        case NM_CUSTOMDRAW: return grid.drawFocus(*reinterpret_cast<NMLVCUSTOMDRAW*>(info));
        case LVN_GETDISPINFOW: grid.showText(*reinterpret_cast<NMLVDISPINFOW*>(info)); break;
        case LVN_BEGINSCROLL: finishEdit(); break;
        case LVN_COLUMNCLICK:
            finishEdit();
            grid.sort(reinterpret_cast<NMLISTVIEW*>(info)->iSubItem);
            break;
        case NM_CLICK: case NM_DBLCLK: {
            // NM_DBLCLK may omit iItem outside the first column.
            LVHITTESTINFO hit{};
            hit.pt = reinterpret_cast<NMITEMACTIVATE*>(info)->ptAction;
            int row = ListView_SubItemHitTest(grid.view, &hit);
            if (row < 0 || hit.iSubItem < 0 || hit.iSubItem >= grid.columns) break;
            grid.column = hit.iSubItem;
            ListView_RedrawItems(grid.view, row, row);
            if (info->code != NM_DBLCLK) break;
            if (&grid == &bases && grid.column == 2) browseRoot();
            else beginEdit(grid, row, grid.column);
            break;
        }
        }
        return 0;
    }

    bool gridKey(Grid& grid, const MSG& msg, bool ctrl) {
        const int row = grid.selected();
        if (row < 0) return false;
        const auto key = msg.wParam;
        if (msg.message == WM_CHAR) {
            if (ctrl || key < L' ') return false;
            beginEdit(grid, row, grid.column);
            if (editing) SendMessageW(get(Editor), WM_CHAR, key, msg.lParam);
            return true;
        }
        if (key == VK_LEFT || key == VK_RIGHT) {
            grid.column = std::clamp(grid.column + (key == VK_LEFT ? -1 : 1), 0, grid.columns - 1);
            ListView_RedrawItems(grid.view, row, row);
            return true;
        }
        if (ctrl && key == 'C') {
            auto input = get(Editor);
            set(Editor, grid.rows[row].cells[grid.column]);
            SendMessageW(input, EM_SETSEL, 0, -1);
            SendMessageW(input, WM_COPY, 0, 0);
            set(Editor, L"");
            return true;
        }
        if (key == VK_F2 || key == VK_RETURN || (ctrl && key == 'V')) {
            if (key == VK_F2 && &grid == &bases && !grid.editable(row, grid.column)) grid.column = 2;
            beginEdit(grid, row, grid.column);
            if (editing && ctrl && key == 'V') SendMessageW(get(Editor), WM_PASTE, 0, 0);
            return true;
        }
        return false;
    }

    bool key(const MSG& msg) override {
        if (operation) return false;
        bool ctrl = GetKeyState(VK_CONTROL) < 0;
        bool shift = GetKeyState(VK_SHIFT) < 0;
        auto key = msg.wParam;
        if (msg.message == WM_KEYDOWN) {
            if (key == VK_F1 || (current == HelpPage && ctrl && key == 'F')) {
                showPage(HelpPage);
                SetFocus(get(Search));
                SendMessageW(get(Search), EM_SETSEL, 0, -1);
                return true;
            }
            if (ctrl && key == 'S') { save(); return true; }
            if (ctrl && key == VK_TAB) {
                int count = static_cast<int>(std::size(pages));
                showPage((current + (shift ? -1 : 1) + count) % count);
                SetFocus(get(Tabs));
                return true;
            }
            if (msg.hwnd == get(Url) && key == VK_RETURN) {
                if (ctrl) start(false); else checkLink();
                return true;
            }
            if (current == HelpPage && (key == VK_F3 || (msg.hwnd == get(Search) && key == VK_RETURN))) {
                action(Next);
                return true;
            }
            if (editing && (key == VK_RETURN || key == VK_ESCAPE || key == VK_TAB)) {
                auto grid = editing;
                int col = editColumn + (shift ? -1 : 1);
                finishEdit(key != VK_ESCAPE);
                if (key == VK_TAB) {
                    if (grid->editable(editRow, col)) beginEdit(*grid, editRow, col);
                    else SetFocus(GetNextDlgTabItem(window, grid->view, shift));
                }
                return true;
            }
            if (ctrl && key == 'A' && (msg.hwnd == get(Url) || msg.hwnd == get(Editor) ||
                msg.hwnd == get(PlatformPath) || msg.hwnd == get(Timeout) || msg.hwnd == get(Output) ||
                msg.hwnd == get(Example) || msg.hwnd == get(Journal) || msg.hwnd == get(Search))) {
                SendMessageW(msg.hwnd, EM_SETSEL, 0, -1);
                return true;
            }
        }
        if (msg.hwnd == bases.view) return gridKey(bases, msg, ctrl);
        if (msg.hwnd == servers.view) return gridKey(servers, msg, ctrl);
        return false;
    }

    LRESULT handle(UINT msg, WPARAM w, LPARAM l) override {
        switch (msg) {
        case WM_COMMAND: {
            auto id = LOWORD(w);
            auto event = HIWORD(w);
            if (event == BN_CLICKED) action(id);
            else if (id == Editor && event == EN_KILLFOCUS) finishEdit();
            else if (event == EN_CHANGE) {
                if (id == Url && get(Output)) set(Output, L"");
                if (id == PlatformPath || id == Timeout) changed();
                if (id == Editor && editing && text(Editor) != editing->rows[editRow].cells[editColumn])
                    changed();
                if (id == Search && manual.missing) {
                    manual.missing = false;
                    InvalidateRect(get(Search), nullptr, TRUE);
                }
            } else if (id == Chapters && event == CBN_SELCHANGE) manual.goTo(get(Chapters), get(Body));
            return 0;
        }
        case WM_NOTIFY: return notify(reinterpret_cast<NMHDR*>(l));
        case WM_CTLCOLOREDIT:
            if (reinterpret_cast<HWND>(l) == get(Search) && manual.missing) {
                SetBkColor(reinterpret_cast<HDC>(w), RGB(255, 228, 225));
                return reinterpret_cast<LRESULT>(noMatch);
            }
            break;
        case WM_TIMER: if (w == 1) poll(); return 0;
        case WM_CLOSE: close(); return 0;
        }
        return Window::handle(msg, w, l);
    }
public:
    explicit Application(Settings value) : settings(std::move(value)) {}
    ~Application() override { if (noMatch) DeleteObject(noMatch); }
};
} // namespace
} // namespace ui

Str chooseBase(const Strings& keys) {
    ui::Picker picker(keys);
    picker.run(L"Cfg1cURL — выберите базу для этой выгрузки", 640, 250, 430, 210,
               WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME);
    return picker.result;
}

int runUI(Settings settings) {
    auto richEdit = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!richEdit) throw Error(winError());
    std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> library(richEdit, FreeLibrary);
    ui::Application app(std::move(settings));
    app.run(versionName() + L"  —  Переход в Конфигуратор", 860, 520, 740, 490, WS_OVERLAPPEDWINDOW);
    return 0;
}
} // namespace cfg
