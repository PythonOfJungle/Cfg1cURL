#include "nav_internal.hpp"
#include <array>
#include <charconv>
#include <set>
#include <tuple>
#include <tlhelp32.h>
#include <shlobj.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <wbemidl.h>

#ifdef __MINGW32__
// MinGW's import library exports this function, but wtsapi32.h lacks its declaration.
extern "C" __declspec(dllimport) BOOL WINAPI WTSEnumerateProcessesExW(HANDLE, DWORD*, DWORD, LPWSTR*, DWORD*);
#endif

namespace cfg::nav {
namespace {
using Version = std::array<int, 4>;
std::optional<Version> parseVersion(const Str& name) {
    auto parts = split(name, L'.');
    if (parts.size() < 2 || parts.size() > 4) return {};
    Version version{-1, -1, -1, -1};
    for (size_t i = 0; i < parts.size(); ++i) {
        auto part = utf8(parts[i]);
        auto end = part.data() + part.size();
        auto [p, ec] = std::from_chars(part.data(), end, version[i]);
        if (p != end || ec != std::errc{} || version[i] < 0) return {};
    }
    return version;
}

bool fileExists(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(fileApiPath(path), ec);
}

std::set<DWORD> currentClients(DWORD session) {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw))
        throw Error(L"Не удалось определить пользователя Windows.");
    Handle token(raw);
    DWORD length = 0;
    GetTokenInformation(token.value, TokenUser, nullptr, 0, &length);
    std::vector<BYTE> buffer(length);
    if (!GetTokenInformation(token.value, TokenUser, buffer.data(), length, &length))
        throw Error(L"Не удалось определить пользователя Windows.");
    PSID sid = reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid;

    DWORD level = 0, count = 0;
    LPWSTR list = nullptr;
    if (!WTSEnumerateProcessesExW(WTS_CURRENT_SERVER_HANDLE, &level, session, &list, &count))
        throw Error(L"Не удалось определить процессы текущего сеанса Windows.");
    auto freeList = [count](LPWSTR data) { WTSFreeMemoryExW(WTSTypeProcessInfoLevel0, data, count); };
    std::unique_ptr<WCHAR, decltype(freeList)> holder(list, freeList);
    const auto* rows = reinterpret_cast<WTS_PROCESS_INFOW*>(list);
    std::set<DWORD> pids;
    for (DWORD i = 0; i < count; ++i) {
        const auto& row = rows[i];
        if (row.SessionId == session && row.pProcessName && row.pUserSid &&
            ieq(row.pProcessName, L"1cv8.exe") && EqualSid(sid, row.pUserSid)) pids.insert(row.ProcessId);
    }
    return pids;
}

bool canUseName(DWORD pid, const Str& title, const Address& address) {
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    FILETIME started{}, exited{}, kernel{}, user{};
    if (!process || !GetProcessTimes(process.value, &started, &exited, &kernel, &user)) return false;
    try { return confirmName(started, title, address, listPath()); }
    catch (const std::exception&) { return false; }
}

void checkWmi(HRESULT hr) {
    if (FAILED(hr)) throw Error(L"Не удалось получить список процессов 1С через WMI.");
}
struct Apartment {
    Apartment() { checkWmi(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    ~Apartment() { CoUninitialize(); }
};
template<class T> struct ComPtr {
    T* value = nullptr;
    ~ComPtr() { if (value) value->Release(); }
    T* operator->() const { return value; }
};
struct Bstr {
    BSTR value;
    explicit Bstr(const wchar_t* text) : value(SysAllocString(text)) {
        if (!value) throw std::bad_alloc();
    }
    ~Bstr() { SysFreeString(value); }
};
struct Variant : VARIANT {
    Variant() { VariantInit(this); }
    ~Variant() { VariantClear(this); }
};

DesignerSearch searchProcesses(const Address& address, const Bases& bases) {
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session))
        throw Error(L"Не удалось определить текущий сеанс Windows.");
    auto pids = currentClients(session);
    if (pids.empty()) return {};
    Apartment apartment;
    ComPtr<IWbemLocator> locator;
    checkWmi(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator,
                              reinterpret_cast<void**>(&locator.value)));
    ComPtr<IWbemServices> service;
    checkWmi(locator->ConnectServer(Bstr(L"ROOT\\CIMV2").value, nullptr, nullptr, nullptr,
                                   WBEM_FLAG_CONNECT_USE_MAX_WAIT, nullptr, nullptr, &service.value));
    checkWmi(CoSetProxyBlanket(service.value, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                              RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE));
    Strings predicates;
    for (auto pid : pids) predicates.push_back(L"ProcessId=" + to_wstring(pid));
    Str query = L"SELECT ProcessId,CommandLine FROM Win32_Process WHERE Name='1cv8.exe' AND SessionId="
                + to_wstring(session) + L" AND (" + join(predicates, L" OR ") + L")";
    ComPtr<IEnumWbemClassObject> rows;
    checkWmi(service->ExecQuery(Bstr(L"WQL").value, Bstr(query.c_str()).value,
                               WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &rows.value));
    DesignerSearch found;
    for (;;) {
        ComPtr<IWbemClassObject> row;
        ULONG count = 0;
        auto hr = rows->Next(10000, 1, &row.value, &count);
        if (hr == WBEM_S_TIMEDOUT) checkWmi(E_FAIL);
        checkWmi(hr);
        if (count == 0) break;
        Variant id, command;
        checkWmi(row->Get(L"ProcessId", 0, &id, nullptr, nullptr));
        if (id.vt != VT_I4 && id.vt != VT_UI4) checkWmi(E_UNEXPECTED);
        DWORD pid = id.vt == VT_I4 ? static_cast<DWORD>(id.lVal) : id.ulVal;
        if (!pids.contains(pid)) continue;
        checkWmi(row->Get(L"CommandLine", 0, &command, nullptr, nullptr));
        if (command.vt != VT_BSTR || !command.bstrVal) continue;
        bool unresolved = false;
        auto db = addressFromCommand(command.bstrVal, bases, [pid](const Str& name, const Address& value) {
            return canUseName(pid, name, value);
        }, &unresolved);
        found.unresolvedName |= unresolved;
        if (!db || !ieq(db->key(), address.key())) continue;
        if (found.pid) throw Error(L"Открыты несколько Конфигураторов этой базы. Не удалось выбрать окно.");
        found.pid = pid;
    }
    return found;
}
}

fs::path selectExecutable(const Str& path, const BaseEntry* entry) {
    if (!trim(path).empty()) {
        fs::path exe(path);
        if (!exe.is_absolute() || !ieq(exe.filename().native(), L"1cv8.exe") || !fileExists(exe))
            throw Error(L"Выберите существующий 1cv8.exe в настройках.");
        return fileApiPath(exe);
    }
    auto requested = entry ? entry->version : Str{};
    requested.erase(requested.find_last_not_of(L"*.") + 1);
    bool preferX86 = entry && ieq(entry->architecture, L"x86");
    std::optional<std::tuple<bool, Version, bool>> best;
    fs::path binary;
    for (int id : {CSIDL_PROGRAM_FILES, CSIDL_PROGRAM_FILESX86}) {
        wchar_t root[MAX_PATH];
        if (FAILED(SHGetFolderPathW(nullptr, id, nullptr, SHGFP_TYPE_CURRENT, root))) continue;
        std::error_code ec;
        for (auto& dir : fs::directory_iterator(fs::path(root) / L"1cv8", ec)) {
            auto name = dir.path().filename().wstring();
            auto version = parseVersion(name);
            auto exe = dir.path() / L"bin" / L"1cv8.exe";
            if (!version || !fileExists(exe)) continue;
            const bool preferred = !requested.empty() && (name == requested || name.starts_with(requested + L"."));
            auto rank = std::tuple(preferred, *version, (id == CSIDL_PROGRAM_FILESX86) == preferX86);
            if (!best || rank > *best) { best = rank; binary = exe; }
        }
    }
    if (binary.empty()) throw Error(L"Установленный Конфигуратор не найден. Укажите путь к 1cv8.exe в настройках.");
    return binary;
}

bool directChild(DWORD child, DWORD parent) {
    if (!child || !parent || child == parent) return false;
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W row{};
    row.dwSize = sizeof row;
    if (!snapshot || !Process32FirstW(snapshot.value, &row)) return false;
    do {
        if (row.th32ProcessID == child) return row.th32ParentProcessID == parent;
    } while (Process32NextW(snapshot.value, &row));
    return false;
}

fs::path processPath(DWORD pid) {
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    Str path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    if (!process || !QueryFullProcessImageNameW(process.value, 0, path.data(), &length)) return {};
    path.resize(length);
    return path;
}

std::optional<Address> addressFromCommand(const Str& command, const Bases& bases, const Confirm& confirm,
                                          bool* unresolvedName) {
    if (unresolvedName) *unresolvedName = false;
    auto args = splitCommand(command);
    if (args.size() < 3 || (!ieq(args[1], L"DESIGNER") && !ieq(args[1], L"CONFIG"))) return {};
    Str title;
    for (size_t i = 2; i < args.size(); ++i) {
        std::wstring_view arg = args[i];
        for (auto key : {L"/IBConnectionString"sv, L"/IBName"sv, L"/S"sv, L"/F"sv}) {
            if (!ieq(arg.substr(0, key.size()), key)) continue;
            Str value = arg.size() > key.size() ? Str(arg.substr(key.size()))
                      : i + 1 < args.size() ? args[i + 1] : L"";
            try {
                if (key == L"/F") return Address::fromFile(value);
                if (key == L"/S") {
                    auto sep = value.find(L'\\');
                    if (sep != Str::npos) return Address::cluster(value.substr(0, sep), value.substr(sep + 1));
                } else if (key == L"/IBConnectionString") return fromConnectionString(value);
                else if (key == L"/IBName") {
                    title = value;
                    if (arg.size() == key.size()) ++i;
                }
            } catch (const Error&) {}
            break;
        }
    }
    if (title.empty()) return {};
    if (unresolvedName) *unresolvedName = true;
    std::optional<Address> found;
    for (const auto& entry : bases) {
        if (!ieq(entry.title, title)) continue;
        if (found && !ieq(found->key(), entry.address.key())) return {};
        found = entry.address;
    }
    if (found && confirm && !confirm(title, *found)) return {};
    if (found && unresolvedName) *unresolvedName = false;
    return found;
}

DesignerSearch searchDesigners(const Address& address, const Bases& bases, const Deadline& limit) {
    return limit.read([address, bases] { return searchProcesses(address, bases); });
}

DWORD findDesigner(const Address& address, const Bases& bases, const Deadline& limit) {
    return searchDesigners(address, bases, limit).pid;
}

bool designerRunning(const Address& address, const Bases& bases, const Deadline& limit) {
    DWORD pid = findDesigner(address, bases, limit);
    if (!pid) return false;
    Handle process(OpenProcess(SYNCHRONIZE, FALSE, pid));
    if (process) {
        if (mainWindow(pid)) return true;
        auto end = GetTickCount64() + 3000;
        while (WaitForSingleObject(process.value, 50) == WAIT_TIMEOUT) {
            limit.check();
            if (GetTickCount64() >= end) return true;
        }
    }
    return findDesigner(address, bases, limit) != 0;
}

Str quoteArg(std::wstring_view arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == arg.npos) return Str(arg);
    Str escaped = L"\"";
    size_t slashes = 0;
    for (auto c : arg) {
        if (c == L'\\') { ++slashes; continue; }
        escaped.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        escaped.push_back(c);
        slashes = 0;
    }
    escaped.append(2 * slashes, L'\\');
    escaped.push_back(L'"');
    return escaped;
}

Handle startDesigner(const Address& address, const Bases& bases, const Str& platform,
                     const fs::path& exportDir, const Deadline& limit, bool autoHttp) {
    auto [exe, parameters] = limit.read([address, bases, platform, exportDir] {
        auto it = std::find_if(bases.begin(), bases.end(), [&](const BaseEntry& entry) {
            return ieq(entry.address.key(), address.key());
        });
        auto executable = selectExecutable(platform, it == bases.end() ? nullptr : &*it);
        if (address.file() && !fileExists(fs::path(address.name) / L"1Cv8.1CD"))
            throw Error(L"В указанном каталоге нет доступной файловой базы 1Cv8.1CD.");
        Str line = L"DESIGNER ";
        line += address.file() ? L"/F " + quoteArg(address.name) : L"/S " + quoteArg(address.server + L"\\" + address.name);
        line += L" /DisableStartupMessages";
        for (const auto& arg : authorization(address)) line += L" " + quoteArg(arg);
        if (!exportDir.empty()) {
            line += L" /DumpConfigToFiles " + quoteArg(exportDir.native()) +
                    L" -configDumpInfoOnly /DisableStartupDialogs /Out " + quoteArg((exportDir / L"export.log").native());
        }
        return std::pair(std::move(executable), std::move(line));
    });

    if (autoHttp && exportDir.empty()) prepareHttp(address, limit);
    STARTUPINFOW info{};
    info.cb = sizeof info;
    if (!exportDir.empty()) { info.dwFlags = STARTF_USESHOWWINDOW; info.wShowWindow = SW_HIDE; }
    PROCESS_INFORMATION process{};
    limit.check();
    const auto directory = exe.parent_path();
    Str command = quoteArg(exe.native()) + L" " + parameters;
    struct Clear {
        Str& value;
        ~Clear() { SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t)); }
    } clearCommand{command}, clearParameters{parameters};
    // Never inherit a pipe from the caller or its parent, even for long-lived interactive windows.
    BOOL ok = CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                             exportDir.empty() ? 0 : CREATE_NO_WINDOW, nullptr, directory.c_str(), &info, &process);
    DWORD error = GetLastError();
    if (!ok && error == ERROR_ELEVATION_REQUIRED && exportDir.empty()) {
        // Respect the executable's Windows compatibility settings for interactive starts.
        // Never request elevation for an unattended metadata export.
        SHELLEXECUTEINFOW shell{};
        shell.cbSize = sizeof shell;
        shell.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        shell.lpVerb = L"open";
        shell.lpFile = exe.c_str();
        shell.lpDirectory = directory.c_str();
        shell.lpParameters = parameters.c_str();
        shell.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&shell)) {
            if (!shell.hProcess) throw Error(L"Не удалось получить процесс Конфигуратора.");
            return Handle(shell.hProcess);
        }
        error = GetLastError();
    }
    if (!ok) throw Error(L"Не удалось запустить Конфигуратор. Ошибка Windows " + to_wstring(error) + L".");
    CloseHandle(process.hThread);
    return Handle(process.hProcess);
}
}
