#pragma once
#include "cfg.hpp"
#include <future>
#include <thread>

namespace cfg::nav {
using std::to_wstring;

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h = nullptr) : value(h) {}
    ~Handle() { if (*this) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, nullptr)) {}
    explicit operator bool() const { return value && value != INVALID_HANDLE_VALUE; }
};

struct Timeout {};
struct Busy : Error { using Error::Error; };

class Deadline {
    std::atomic_bool* cancel;
    ULONGLONG end;
public:
    explicit Deadline(int seconds, std::atomic_bool* cancel = nullptr) : cancel(cancel) { reset(seconds); }
    void reset(int seconds) { end = GetTickCount64() + 1000ULL * seconds; }
    void check() const {
        if (cancel && cancel->load()) throw Cancelled(L"Операция отменена.");
        if (GetTickCount64() >= end) throw Timeout{};
    }
    void delay(DWORD ms) const {
        const auto until = GetTickCount64() + ms;
        for (;;) {
            check();
            auto now = GetTickCount64();
            if (now >= until) return;
            Sleep(static_cast<DWORD>(std::min<ULONGLONG>(until - now, 50)));
        }
    }

    // Only for read-only OS calls (WMI, DNS, inaccessible shares). Always capture by value.
    template<class F>
    auto read(F task) const {
        check();
        std::packaged_task<std::invoke_result_t<F>()> operation(std::move(task));
        auto result = operation.get_future();
        std::thread(std::move(operation)).detach();
        while (result.wait_for(50ms) != std::future_status::ready) check();
        check();
        return result.get();
    }
};

fs::path listPath();
Strings splitCommand(const Str& command);
std::optional<Address> fromConnectionString(const Str& text);
Bases parseBases(std::wstring_view text);
Strings authorization(const Address& address, std::wstring_view text);
Strings authorization(const Address& address);
bool confirmName(const FILETIME& started, const Str& title, const Address& address, const fs::path& path);

using Confirm = std::function<bool(const Str&, const Address&)>;
std::optional<Address> addressFromCommand(const Str& command, const Bases& bases, const Confirm& confirm = {},
                                          bool* unresolvedName = nullptr);
fs::path selectExecutable(const Str& path, const BaseEntry* entry);
Str quoteArg(std::wstring_view arg);
bool directChild(DWORD child, DWORD parent);
fs::path processPath(DWORD pid);
HWND mainWindow(DWORD pid);
struct DesignerSearch { DWORD pid = 0; bool unresolvedName = false; };
DesignerSearch searchDesigners(const Address& address, const Bases& bases, const Deadline& limit);
DWORD findDesigner(const Address& address, const Bases& bases, const Deadline& limit);
bool designerRunning(const Address& address, const Bases& bases, const Deadline& limit);
Handle startDesigner(const Address& address, const Bases& bases, const Str& platform,
                     const fs::path& exportDir, const Deadline& limit, bool autoHttp = false);

enum class DebugMode { Unknown, Default, Tcp, Http };
struct DebugProfile {
    DebugMode mode = DebugMode::Unknown;
    fs::path path;
    Bytes original, updated;
};
using ProfileIds = std::multimap<Str, Str, LessI>; // profile ID -> address, empty for an unsupported connection
ProfileIds listedProfiles(std::wstring_view list);
DebugProfile readDebugProfile(const Address& address, ProfileIds ids, const fs::path& directory);
DebugProfile debugProfile(const Address& address, const Deadline& limit);
void commitHttp(const Address& address, const DebugProfile& profile, const fs::path& list, const Deadline& limit);
void prepareHttp(const Address& address, const Deadline& limit);

struct Cache {
    Address address;
    fs::path folder, index, lock;
    explicit Cache(const Address& address, const fs::path& root = dataFolder());
    Handle acquire(const Deadline& limit) const;
    std::optional<Target> lookup(const Str& module, Str& reason) const;
    std::optional<Target> publish(const fs::path& path, const Str& module, const Deadline& limit) const;
    std::optional<Target> refresh(const Str& module, const Str& reason, const Bases& bases, const Str& platform,
                                  const Deadline& limit) const;
};
Destination resolveUsing(const Link& link, const Settings& settings, const Cache& cache);

bool sameCaller(Source origin, Source active, DWORD designer);
bool codexCaller(const Str& processName);
HRESULT focusViaAutomation(Source origin, Source designer);

struct DesignerWindow {
    HWND main;
    DWORD pid;
    std::optional<Source> origin;
    bool enabled() const;
    void activate() const;
};

// A closing Designer can still appear in WMI after its window disappears.
// Check again for a replacement before starting one, under the same per-base lock.
template<class Find, class Wait, class Launch>
std::pair<DesignerWindow, bool> acquireDesigner(bool allowStart, Find find, Wait wait, Launch launch) {
    DWORD pid = find();
    if (pid) {
        if (auto window = wait(pid)) return {*window, false};
        if (DWORD other = find()) {
            if (auto window = wait(other)) return {*window, false};
            throw Error(L"Оба найденных процесса Конфигуратора завершились до появления окна.");
        }
    }
    if (!allowStart) throw Error(L"Конфигуратор этой базы не найден. Запуск отключён.");
    auto [startedPid, opened] = launch();
    if (opened) return {*opened, true};

    // 1C may transfer startup to another process. Never launch twice.
    if (DWORD other = find(); other && other != startedPid) {
        if (auto window = wait(other)) return {*window, true};
    }
    throw Error(L"Процесс 1С завершился до открытия базы. Проверьте версию платформы, доступ и занятость базы.");
}

struct Endpoint {
    Str host;
    unsigned short port;
    bool secure;
    Str authority() const;
    static Endpoint parse(const Str& url);
};
struct TcpPair {
    DWORD pid;
    Str local, remote;
    unsigned short localPort, port;
    bool reverseOf(const TcpPair& client) const {
        return localPort == client.port && port == client.localPort &&
               local == client.remote && remote == client.local;
    }
};
std::optional<Endpoint> localEndpoint(DWORD pid);
Strings resolveHosts(const Str& host, const Deadline& limit);
Str connectedHost(DWORD pid, unsigned short port, const Strings& hosts);

struct HttpError : Error { using Error::Error; };
Str aliasFor(const Address& address);
bool registered(std::string_view response);

class DebugSession {
    Endpoint endpoint;
    Str ip;
    std::string alias, target;
    std::string envelope(const std::string& fields = {}) const;
    std::string post(const Str& command, const std::string& body, const Deadline& limit) const;
public:
    DebugSession(const Endpoint& endpoint, const Address& address, const Str& ip);
    std::string forLine(const Target& module, int line, int column, const Str& text = {}) const;
    std::string forObject(const Str& name) const;
    bool debuggerId(const Deadline& limit) const;
    void jump(const Target& module, const Link& link, const Deadline& limit) const;
    void show(const Str& name, const Deadline& limit) const;
};
}
