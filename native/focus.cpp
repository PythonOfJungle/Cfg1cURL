#include "nav_internal.hpp"
#include <uiautomationclient.h>

namespace cfg {
Source captureSource() {
    Source result{GetForegroundWindow()};
    if (result.window) GetWindowThreadProcessId(result.window, &result.pid);
    return result;
}

namespace nav {
namespace {
bool belongs(HWND handle, DWORD pid) {
    DWORD owner = 0;
    return handle && GetWindowThreadProcessId(handle, &owner) && owner == pid;
}

HWND focusTarget(Source designer) {
    DWORD pid{};
    DWORD thread = GetWindowThreadProcessId(designer.window, &pid);
    GUITHREADINFO info{};
    info.cbSize = sizeof info;
    if (!thread || pid != designer.pid || !GetGUIThreadInfo(thread, &info) ||
        !IsWindowEnabled(designer.window) || IsIconic(designer.window)) return nullptr;
    HWND target = info.hwndFocus ? info.hwndFocus : designer.window;
    if (!belongs(target, pid) || (target != designer.window && !IsChild(designer.window, target)) ||
        !IsWindowVisible(target) || !IsWindowEnabled(target)) return nullptr;
    return target;
}

template<class T> struct ComPtr {
    T* p{};
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ~ComPtr() { if (p) p->Release(); }
    T* operator->() const { return p; }
};

// Called on a dedicated MTA thread. Resolve only the Designer HWND, never
// search through other applications or read text from the editor.
HRESULT focusElement(Source origin, Source designer, ULONGLONG until) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) return hr;
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    ComPtr<IUIAutomation2> automation;
    hr = CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
        __uuidof(IUIAutomation2), reinterpret_cast<void**>(&automation.p));
    if (FAILED(hr)) return hr;
    hr = automation->put_ConnectionTimeout(400);
    if (SUCCEEDED(hr)) hr = automation->put_TransactionTimeout(500);
    if (FAILED(hr)) return hr;

    HWND target = focusTarget(designer);
    if (!target) return E_HANDLE;
    ComPtr<IUIAutomationElement> element;
    hr = automation->ElementFromHandle(target, &element.p);
    if (FAILED(hr)) return hr;
    if (!element.p) return E_POINTER;
    int provider{};
    hr = element->get_CurrentProcessId(&provider);
    if (FAILED(hr)) return hr;
    if (static_cast<DWORD>(provider) != designer.pid) return E_ACCESSDENIED;
    // The provider lookup can outlast a switch from the tree to the editor.
    if (GetTickCount64() >= until || focusTarget(designer) != target ||
        !sameCaller(origin, captureSource(), designer.pid)) return E_ABORT;
    return element->SetFocus();
}

Str status(HRESULT hr) {
    wchar_t result[16]{};
    swprintf(result, std::size(result), L"0x%08lX", static_cast<unsigned long>(hr));
    return result;
}
}

HRESULT focusViaAutomation(Source origin, Source designer) {
    try {
        return std::async(std::launch::async, focusElement, origin, designer,
                          GetTickCount64() + 1200).get();
    } catch (const std::exception&) {
        return E_FAIL;
    }
}

bool sameCaller(Source origin, Source active, DWORD designer) {
    return origin.window && origin.pid && origin.pid != designer && origin == active;
}
bool codexCaller(const Str& processName) {
    return ieq(processName, L"ChatGPT") || ieq(processName, L"Codex");
}

static bool isDesigner(HWND window) {
    wchar_t text[1024]{};
    GetWindowTextW(window, text, 1024);
    Str title = lower(text);
    return title.find(L"конфигуратор - ") != Str::npos || title.find(L"designer - ") != Str::npos;
}

HWND mainWindow(DWORD pid) {
    Source found{nullptr, pid};
    EnumWindows([](HWND window, LPARAM context) -> BOOL {
        auto& current = *reinterpret_cast<Source*>(context);
        if (!belongs(window, current.pid) || GetWindow(window, GW_OWNER) || !IsWindowVisible(window) ||
            !isDesigner(window)) return TRUE;
        current.window = window;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    return found.window;
}

bool DesignerWindow::enabled() const { return belongs(main, pid) && IsWindowEnabled(main); }

void DesignerWindow::activate() const {
    if (!belongs(main, pid)) return;
    if (!origin) {
        if (IsIconic(main)) ShowWindowAsync(main, SW_RESTORE);
        HWND target = enabled() ? main : GetLastActivePopup(main);
        if (belongs(target, pid) && !SetForegroundWindow(target))
            log(L"Не удалось активировать Конфигуратор, PID " + to_wstring(pid) + L".");
        return;
    }

    auto source = captureSource();
    if (source.pid == pid) {
        log(L"Codex. Конфигуратор уже активен, PID " + to_wstring(pid) + L".");
        return;
    }
    if (!sameCaller(*origin, source, pid) || !codexCaller(processPath(origin->pid).stem().native()) ||
        !sameCaller(*origin, captureSource(), pid)) {
        log(L"Codex. Исходное окно не активно. Фокус оставлен текущему приложению.");
        return;
    }
    if (IsIconic(main)) {
        // A queued SW_RESTORE could activate 1C after the user has left Codex.
        ShowWindowAsync(main, SW_SHOWNOACTIVATE);
        for (int i=0; i<30 && IsIconic(main); ++i) {
            if (!sameCaller(*origin, captureSource(), pid) || !belongs(main, pid)) return;
            Sleep(10);
        }
        if (!belongs(main, pid) || IsIconic(main)) {
            log(L"Codex. Окно Конфигуратора не восстановилось вовремя. Активация пропущена.");
            return;
        }
    }

    Str method;
    if (enabled() && sameCaller(*origin, captureSource(), pid)) {
        auto hr = focusViaAutomation(*origin, {main, pid});
        method = L"UI Automation SetFocus=" + status(hr);
        // UIA can return S_OK before the other process becomes foreground.
        // HasKeyboardFocus on the top-level UIA element can still be false.
        if (SUCCEEDED(hr)) {
            for (int i=0; i<10 && sameCaller(*origin, captureSource(), pid); ++i) Sleep(10);
        }
    }
    HWND target = enabled() ? main : GetLastActivePopup(main);
    if (belongs(main, pid) && !IsIconic(main) && belongs(target, pid) && IsWindowEnabled(target) && IsWindowVisible(target) &&
        sameCaller(*origin, captureSource(), pid)) {
        bool ok = SetForegroundWindow(target);
        if (!method.empty()) method += L", ";
        method += L"SetForegroundWindow="s + (ok ? L"True" : L"False");
        if (ok && sameCaller(*origin, captureSource(), pid)) Sleep(50);
    }
    DWORD current = captureSource().pid;
    log(L"Codex. " + (method.empty() ? L"Активация пропущена"s : method) +
        L". Фокус в 1С=" + (current == pid ? L"True" : L"False") + L", активный PID " +
        to_wstring(current) + L", PID 1С " + to_wstring(pid) + L".");
}
}
}
