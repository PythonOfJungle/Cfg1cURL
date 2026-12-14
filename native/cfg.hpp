#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cfg {
namespace fs = std::filesystem;
using Str = std::wstring;
using Bytes = std::optional<std::string>;
using Strings = std::vector<Str>;
using namespace std::literals;
std::string utf8(std::wstring_view value);
Str wide(std::string_view value);
Str decode(std::string_view bytes); // UTF-8/16 BOM
struct Error : std::runtime_error {
    explicit Error(const Str& s) : std::runtime_error(utf8(s)) {}
};
struct XmlError : Error { using Error::Error; };
struct Cancelled : Error { using Error::Error; };
Str message(const std::exception& e);
Str winError(DWORD code = GetLastError());
Str upper(std::wstring_view s);
Str lower(std::wstring_view s);
Str trim(std::wstring_view s);
Str normalize(const Str& s);
bool ieq(std::wstring_view a, std::wstring_view b);
struct LessI {
    bool operator()(const Str& a, const Str& b) const;
};
using StringMap = std::map<Str, Str, LessI>;
Strings split(std::wstring_view s, wchar_t separator);
Str join(const Strings& values, std::wstring_view separator);
bool validUuid(const Str& uuid);
bool identifier(const Str& name);
Str sha256(std::string_view bytes); // uppercase hex
Str exePath();
Str fullPath(Str input);
fs::path fileApiPath(const fs::path& path);
Str dataFolder(); // LocalAppData\Cfg1cURL
std::string resource(int id);
constexpr int IconId=101, ManualId=102, SkillId=103, LicensesId=104, HelpId=105;
Str versionName(); // Cfg1cURL x.y.z
void serialized(const std::function<void()>& action); // recursive
Bytes readLocal(const fs::path& path);
void writeLocal(const fs::path& path, const Bytes& before, const Bytes& after);
void log(const Str& text) noexcept;
Str readLog();
void clearLog();

struct Address {
    Str server, name; // empty server means file
    bool file() const { return server.empty(); }
    Str key() const;
    static Address fromFile(Str path);
    static Address cluster(const Str& server, const Str& name);
    static Str host(const Str& server);
};
struct Target {
    Str fullName, objectId, propertyId;
    int extId = 0;
};
struct Link {
    Address address;
    Str module;
    int line = 0, column = 1; // 0 line means absent
    Str uuid, text;
    static Link parse(const Str& url);
    Str withUuid(const Target& target) const; // empty if too long
};
inline constexpr auto TooLong=L"Ссылка с UUID и экранированием превышает 8192 символа.";
struct Settings {
    Str platformPath;
    StringMap xmlRoots, debugServers;
    int timeoutSeconds = 120;
    bool loggingEnabled = true;
    bool autoEnableHttpDebug = true;
    Bytes original;
    static Settings load(const fs::path& path = {});
    void validate();
    void save(const fs::path& path = {});
    static Str endpoint(const Str& url);
    Str clusterEndpoint(const Str& server) const;
};

struct BaseEntry {
    Str title;
    Address address;
    Str version, architecture;
};
using Bases = std::vector<BaseEntry>;
struct Destination {
    Str commonName;
    std::optional<Target> target;
    Str description, refreshReason;
};
struct Source {
    HWND window = nullptr;
    DWORD pid = 0;
    bool operator==(const Source&) const = default;
};
struct Options {
    bool allowStart = true, refreshOnly = false;
    std::atomic_bool* cancel = nullptr;
    std::function<bool(const Str&)> retry;
    std::function<void(const Str&)> progress;
    std::optional<Source> origin;
};
struct Result { Str message; bool partial = false; };

// navigation
Bases readBases();
Destination resolve(const Link& link, const Settings& settings);
Result navigate(const Link& link, const Settings& settings, const Options& options);
Source captureSource();

// metadata
Str moduleFromFile(const Str& relative); // forward slashes
Str findFile(const Str& root, const Str& relative); // empty for missing
Str commonObject(const Str& module); // empty if not common
std::optional<Target> resolveMetadata(const Str& module, const Str& uuid, const Str& root);
std::optional<Target> readCache(const fs::path& path, const Str& module, bool publishing=false);

// registrations
enum class Registration { Free, Portable, User, Machine, Occupied };
Registration inspectProtocol();
void changeProtocol(bool enable);
void changeCodex(bool enable, const Str& config = {}, const Str& exe = {});
bool selectProject(const Str& project, bool replace, const Str& config = {}, const Str& exe = {});

// UI
int runUI(Settings settings);
Str chooseBase(const Strings& keys); // empty on cancel
Str formatManual(std::wstring_view markdown);
bool promptRetry(HWND owner, const Address& address, const Str& reason);
}
