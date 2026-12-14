#include "nav_internal.hpp"
#include <shellapi.h>
#include <shlobj.h>

namespace cfg::nav {
namespace {
constexpr std::wstring_view authKeys[] = {
    L"/N", L"/P", L"/ConfigurationRepositoryF", L"/ConfigurationRepositoryN", L"/ConfigurationRepositoryP"
};
constexpr std::wstring_view otherKeys[] = {L"/NoSplash", L"/NoProxy", L"/Profile", L"/Proxy"};

template<size_t N>
bool contains(const std::wstring_view (&keys)[N], std::wstring_view key) {
    return std::any_of(std::begin(keys), std::end(keys), [&](auto known) { return ieq(known, key); });
}

// Insert a separator before attached quoted arguments so /P"rofile" stays a password.
Strings splitAuth(std::wstring_view args) {
    Str command = L"1cv8.exe ";
    size_t start = 0, slashes = 0;
    bool quoted = false;
    for (size_t i = 0; i < args.size(); ++i) {
        const wchar_t c = args[i];
        if (c == L'"' && slashes % 2 == 0) {
            auto key = args.substr(start, i - start);
            if (!quoted && (contains(authKeys, key) || contains(otherKeys, key))) command.push_back(L' ');
            quoted = !quoted;
        }
        if (!quoted && (c == L' ' || c == L'\t')) start = i + 1;
        slashes = c == L'\\' ? slashes + 1 : 0;
        command.push_back(c);
    }
    if (quoted) throw Error(L"В параметрах запуска ibases.v8i не закрыты кавычки.");
    return splitCommand(command);
}

// ADO-style key/value pairs. Reject malformed tails, including malformed unrelated fields.
using Fields = std::map<std::wstring, std::wstring>;
std::optional<Fields> connectionFields(std::wstring_view input) {
    if (input.find(L'\0') != input.npos) return {};
    Fields fields;
    size_t pos = 0;
    auto skipSpaces = [&] { while (pos < input.size() && iswspace(input[pos])) ++pos; };
    for (;;) {
        skipSpaces();
        if (pos == input.size()) return fields;
        if (input[pos] == L';') { ++pos; continue; }

        Str key;
        while (pos < input.size()) {
            wchar_t c = input[pos];
            if (c == L'=') {
                if (pos + 1 == input.size() || input[pos + 1] != L'=') break;
                ++pos;
            } else if (c == L';' || iswcntrl(c)) return {};
            key.push_back(c);
            ++pos;
        }
        key = upper(trim(key));
        if (pos == input.size() || key.empty()) return {};
        ++pos;
        skipSpaces();
        if (pos == input.size() || input[pos] == L';') {
            fields.erase(key);
            continue;
        }
        Str value;
        if (input[pos] == L'\'' || input[pos] == L'"') {
            const wchar_t quote = input[pos++];
            for (;;) {
                if (pos == input.size()) return {};
                const wchar_t c = input[pos++];
                if (c == quote) {
                    if (pos == input.size() || input[pos] != quote) break;
                    ++pos;
                }
                value.push_back(c);
            }
            skipSpaces();
            if (pos < input.size() && input[pos] != L';') return {};
        } else {
            const auto start = pos;
            while (pos < input.size() && input[pos] != L';') {
                if (iswcntrl(input[pos]) && !iswspace(input[pos])) return {};
                ++pos;
            }
            value = trim(input.substr(start, pos - start));
            if (value.ends_with(L'"') || value.ends_with(L'\'')) return {};
        }
        fields[key] = std::move(value);
    }
}

struct Section {
    BaseEntry entry;
    Str wa, parameters;
};
template<class F>
void sections(std::wstring_view input, F accept, ProfileIds* profiles = nullptr) {
    Str title;
    Fields fields;
    auto emit = [&] {
        if (title.empty()) return;
        auto address = fromConnectionString(fields[L"CONNECT"]);
        if (profiles) {
            profiles->emplace(fields[L"ID"], address ? address->key() : Str{});
            return;
        }
        if (!address) return;
        auto& version = fields[fields.contains(L"DEFAULTVERSION") ? L"DEFAULTVERSION" : L"VERSION"];
        accept(Section{{title, *address, version, fields[L"APPARCH"]}, fields[L"WA"], fields[L"ADDITIONALPARAMETERS"]});
    };
    while (!input.empty()) {
        auto sep = input.find_first_of(L"\r\n");
        Str line = trim(input.substr(0, sep));
        input.remove_prefix(sep == input.npos ? input.size() : sep + 1);
        if (line.starts_with(L'[') && line.ends_with(L']')) {
            emit();
            fields.clear();
            title = trim(std::wstring_view(line).substr(1, line.size() - 2));
        } else if (auto pos = line.find(L'='); pos != line.npos && pos > 0) {
            fields[upper(trim(line.substr(0, pos)))] = trim(line.substr(pos + 1));
        }
    }
    emit();
}

Str readList(const fs::path& path, const FILETIME* started = nullptr) {
    const auto failure = L"Не удалось прочитать список баз текущего пользователя ibases.v8i.";
    Handle file(CreateFileW(fileApiPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (!file) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return {};
        throw Error(failure);
    }
    if (started) {
        FILETIME created{}, written{};
        if (!GetFileTime(file.value, &created, nullptr, &written) ||
            CompareFileTime(&created, started) > 0 || CompareFileTime(&written, started) > 0) return {};
    }
    std::string bytes;
    char buffer[8192];
    for (;;) {
        DWORD count = 0;
        if (!ReadFile(file.value, buffer, sizeof buffer, &count, nullptr)) throw Error(failure);
        if (!count) break;
        bytes.append(buffer, count);
    }
    try { return decode(bytes); }
    catch (const std::exception&) { throw Error(failure); }
}
}

fs::path listPath() {
    PWSTR path = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path)))
        throw Error(L"Не удалось определить каталог списка баз 1С.");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> guard(path, CoTaskMemFree);
    return fs::path(path) / L"1C" / L"1CEStart" / L"ibases.v8i";
}

Strings splitCommand(const Str& command) {
    if (command.find(L'\0') != command.npos)
        throw Error(L"Недопустимый символ в аргументах запуска 1С.");
    int count = 0;
    auto args = CommandLineToArgvW(command.c_str(), &count);
    if (!args) throw Error(L"Не удалось разобрать аргументы запуска 1С.");
    std::unique_ptr<LPWSTR, decltype(&LocalFree)> guard(args, LocalFree);
    return Strings(args, args + count);
}

std::optional<Address> fromConnectionString(const Str& text) {
    auto fields = connectionFields(text);
    if (!fields) return {};
    auto& values = *fields;
    try {
        if (values.contains(L"FILE") && !values.contains(L"SRVR")) return Address::fromFile(values[L"FILE"]);
        if (!values.contains(L"FILE") && values.contains(L"SRVR") && values.contains(L"REF"))
            return Address::cluster(values[L"SRVR"], values[L"REF"]);
    } catch (const Error&) {}
    return {};
}

Bases parseBases(std::wstring_view text) {
    Bases bases;
    sections(text, [&](Section s) { bases.push_back(std::move(s.entry)); });
    return bases;
}

ProfileIds listedProfiles(std::wstring_view list) {
    ProfileIds ids;
    sections(list, [](Section) {}, &ids);
    return ids;
}

bool confirmName(const FILETIME& started, const Str& title, const Address& address, const fs::path& path) {
    // Check timestamps and addresses on the same handle. A queued request may have an old snapshot.
    bool matched = false;
    for (auto& entry : parseBases(readList(path, &started))) {
        if (!ieq(entry.title, title)) continue;
        if (!ieq(entry.address.key(), address.key())) return false;
        matched = true;
    }
    return matched;
}

Strings authorization(const Address& address, std::wstring_view text) {
    std::optional<Section> match;
    auto addressKey = address.key();
    sections(text, [&](Section s) {
        if (!ieq(s.entry.address.key(), addressKey)) return;
        if (match) throw Error(L"В ibases.v8i несколько записей этой базы. Нельзя однозначно выбрать параметры входа.");
        match = std::move(s);
    });
    if (!match) return {};
    Str windows = match->wa == L"1" ? L"/WA+" : match->wa == L"0" ? L"/WA-" : L"";
    Fields values;
    auto args = splitAuth(match->parameters);
    for (size_t i = 1; i < args.size(); ++i) {
        const auto& arg = args[i];
        auto separator = arg.find_first_of(L"=:");
        Str name = arg.substr(0, separator);
        if (separator == Str::npos) name.erase(name.find_last_not_of(L"+-") + 1);
        if (contains(otherKeys, name)) continue;
        if (ieq(arg, L"/WA+") || ieq(arg, L"/WA-")) {
            windows = upper(arg);
            continue;
        }
        for (auto key : authKeys) {
            if (!ieq(std::wstring_view(arg).substr(0, key.size()), key)) continue;
            auto value = arg.substr(key.size());
            if (value.empty() && i + 1 < args.size() && args[i + 1].find_first_of(L"/-") != 0)
                value = args[++i];
            if (value.empty()) break;
            if (value.find_first_of(L"/-") == 0) throw Error(L"Неоднозначный параметр входа в ibases.v8i.");
            if (!values.emplace(Str(key), value).second) throw Error(L"В ibases.v8i повторяется параметр входа.");
            break;
        }
    }
    Strings result;
    if (!windows.empty()) result.push_back(windows);
    for (auto key : authKeys) {
        if (auto it = values.find(Str(key)); it != values.end()) {
            result.emplace_back(key);
            result.push_back(std::move(it->second));
        }
    }
    return result;
}

Strings authorization(const Address& address) { return authorization(address, readList(listPath())); }
}

namespace cfg {
Bases readBases() { return nav::parseBases(nav::readList(nav::listPath())); }
}
