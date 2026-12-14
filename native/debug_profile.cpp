#include "nav_internal.hpp"

namespace cfg::nav {
namespace {
using View = std::string_view;
using Fields = std::vector<View>;
struct Unsupported {};
constexpr View bom = "\xef\xbb\xbf";
constexpr View emptyProfile = "\xef\xbb\xbf{\r\n{\"\"},\r\n{\r\n{\"\"}\r\n}\r\n}";

View stripped(View text) {
    constexpr View whitespace = " \t\r\n";
    auto start = text.find_first_not_of(whitespace);
    if (start == text.npos) throw Unsupported{};
    return text.substr(start, text.find_last_not_of(whitespace) - start + 1);
}

// PFL uses nested lists with doubled quotes inside strings. Keep views into
// the original bytes so unrelated properties never need to be reserialized.
Fields fields(View block) {
    if (!block.starts_with('{') || !block.ends_with('}')) throw Unsupported{};
    Fields parts;
    bool quoted = false;
    size_t start = 1, depth = 0;
    for (size_t i = 1; i < block.size() - 1; ++i) {
        char c = block[i];
        if (c == '"') {
            if (quoted && block[i + 1] == '"') ++i;
            else quoted = !quoted;
        } else if (!quoted) {
            if (c == '{') ++depth;
            else if (c == '}') {
                if (!depth) throw Unsupported{};
                --depth;
            } else if (c == ',' && !depth) {
                parts.push_back(stripped(block.substr(start, i - start)));
                start = i + 1;
            }
        }
    }
    if (quoted || depth) throw Unsupported{};
    parts.push_back(stripped(block.substr(start, block.size() - start - 1)));
    return parts;
}

Str stringValue(View value) {
    auto pair = fields(value);
    if (pair.size() != 2 || pair[0] != "\"S\"") throw Unsupported{};
    View text = pair[1];
    if (text.size() < 2 || text.front() != '"' || text.back() != '"') throw Unsupported{};
    std::string unescaped;
    for (size_t i = 1; i < text.size() - 1; ++i) {
        if (text[i] == '"' && (++i >= text.size() - 1 || text[i] != '"')) throw Unsupported{};
        unescaped += text[i];
    }
    return wide(unescaped);
}

Fields groups(View text) {
    if (text.starts_with(bom)) text.remove_prefix(bom.size());
    if (text.find('\0') != text.npos) throw Unsupported{};
    wide(text); // Require valid UTF-8 before modifying a profile.
    auto root = fields(stripped(text));
    if (root.size() != 2 || fields(root[0]) != Fields{"\"\""}) throw Unsupported{};
    auto list = fields(root[1]);
    if (fields(list.back()) != Fields{"\"\""}) throw Unsupported{};
    return list;
}

Fields properties(const Fields& list, View name) {
    Fields result;
    for (size_t i = 0; i + 1 < list.size(); ++i) {
        auto parts = fields(list[i]);
        if (parts.size() != 3 || parts.front() == "\"\"") throw Unsupported{};
        if (parts.front() != name) continue;
        if (!result.empty()) throw Unsupported{};
        result = fields(parts[1]);
        if (result.size() % 2 == 0 || result.back() != "\"\"") throw Unsupported{};
        for (size_t n = 0; n + 1 < result.size(); n += 2)
            if (result[n].size() <= 2 || !result[n].starts_with('"') || !result[n].ends_with('"'))
                throw Unsupported{};
    }
    return result;
}

View property(const Fields& props, View key) {
    View result;
    for (size_t i = 0; i + 1 < props.size(); i += 2) {
        if (props[i] != key) continue;
        if (!result.empty()) throw Unsupported{};
        result = props[i + 1];
    }
    return result;
}

void addMappedIds(ProfileIds& ids, View text) {
    const auto value = property(properties(groups(text), "\"Universal\""), "\"IdConnStrMap\"");
    if (value.empty()) return;
    // The address-to-ID map is a serialized two-column 1C value table.
    auto typed = fields(value);
    if (typed.size() != 3 || typed[0] != "\"#\"" || typed[1] != "acf6192e-81ca-46ef-93a6-5a6968b78663")
        throw Unsupported{};
    auto table = fields(typed[2]);
    if (table.size() < 3 || table[0] != "9") throw Unsupported{};
    auto data = fields(table[2]);
    if (data.size() < 7 || data[0] != "2" || data[1] != "2") throw Unsupported{};
    auto rows = fields(data[6]);
    if (rows.size() < 2 || rows[1] != std::to_string(rows.size() - 2)) throw Unsupported{};
    for (size_t i = 2; i < rows.size(); ++i) {
        auto row = fields(rows[i]);
        if (row.size() != 6 || row[0] != "2" || row[2] != "2") throw Unsupported{};
        auto db = fromConnectionString(stringValue(row[3]));
        ids.emplace(stringValue(row[4]), db ? db->key() : Str{});
    }
}

Str profileId(const Address& address, const ProfileIds& ids) {
    auto key = address.key();
    Str id;
    for (const auto& [candidate, db] : ids) {
        if (candidate.empty() || !ieq(db, key)) continue;
        if (!validUuid(candidate) || (!id.empty() && !ieq(id, candidate))) return {};
        id = candidate;
    }
    if (id.empty()) return {};
    auto [first, end] = ids.equal_range(id);
    for (; first != end; ++first)
        if (!ieq(first->second, key)) return {};
    return id;
}

void plan(DebugProfile& result, bool file) {
    View text = result.original ? View(*result.original) : emptyProfile;
    auto list = groups(text);
    auto debug = properties(list, "\"debug\"");
    auto type = property(debug, "\"debuggerType\"");
    if (!type.empty()) {
        auto name = stringValue(type);
        if (ieq(name, L"http")) { result.mode = DebugMode::Http; return; }
        if (!ieq(name, L"tcp")) throw Unsupported{};
    }
    std::string additions;
    if (type.empty()) additions = "\"debuggerType\",\r\n{\"S\",\"http\"},";
    if (property(debug, "\"debugServerType\"").empty()) {
        additions += file ? "\"debugServerType\",\r\n{\"N\",1}," : "\"debugServerType\",\r\n{\"N\",3},";
    }
    if (file && property(debug, "\"localDebugServerAddr\"").empty())
        additions += "\"localDebugServerAddr\",\r\n{\"S\",\"127.0.0.1\"},";
    std::string next(text);
    if (debug.empty()) {
        next.insert(list.back().data() - text.data(), "{\"debug\",\r\n{" + additions + "\"\"},\r\n{\r\n{\"\"}\r\n}\r\n},\r\n");
    } else {
        next.insert(debug.back().data() - text.data(), additions);
        if (!type.empty()) {
            auto token = fields(type)[1];
            next.replace(token.data() - text.data(), token.size(), "\"http\"");
        }
    }
    result.mode = type.empty() ? DebugMode::Default : DebugMode::Tcp;
    result.updated = std::move(next);
}
}

DebugProfile readDebugProfile(const Address& address, ProfileIds ids, const fs::path& directory) {
    try {
        if (auto map = readLocal(directory / L"1cv8u.pfl")) addMappedIds(ids, *map);
        auto id = profileId(address, ids);
        if (id.empty()) return {};
        auto folder = directory / id;
        auto attrs = GetFileAttributesW(fileApiPath(folder).c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
        DebugProfile result;
        result.path = folder / L"1cv8.pfl";
        result.original = readLocal(result.path);
        plan(result, address.file());
        return result;
    } catch (const Unsupported&) { return {}; }
    catch (const Error&) { return {}; } // Unreadable profile: let 1C use its own settings.
}

namespace {
DebugProfile fromList(const Address& address, const fs::path& list) {
    auto bytes = readLocal(list);
    return readDebugProfile(address, bytes ? listedProfiles(decode(*bytes)) : ProfileIds{},
                            list.parent_path().parent_path() / L"1cv8");
}

// Hold the two existing mapping files against updates and renames only
// during the final identity check and the atomic profile replacement.
Handle lockMapping(const fs::path& path) {
    Handle lock(CreateFileW(fileApiPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!lock) {
        DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
            throw Error(L"Не удалось зафиксировать привязку профиля 1С. " + winError(error));
    }
    return lock;
}
}

DebugProfile debugProfile(const Address& address, const Deadline& limit) {
    return limit.read([address] { return fromList(address, listPath()); });
}

void commitHttp(const Address& address, const DebugProfile& profile, const fs::path& list, const Deadline& limit) {
    serialized([&] {
        limit.check();
        auto map = list.parent_path().parent_path() / L"1cv8" / L"1cv8u.pfl";
        auto listLock = lockMapping(list);
        auto mapLock = lockMapping(map);
        auto current = fromList(address, list);
        if (!current.updated || current.path != profile.path || current.original != profile.original ||
            (!listLock && readLocal(list)) || (!mapLock && readLocal(map)))
            throw Error(L"Профиль 1С или его привязка изменились. Повторите переход.");
        limit.check();
        writeLocal(current.path, current.original, current.updated);
    });
}

void prepareHttp(const Address& address, const Deadline& limit) {
    auto profile = debugProfile(address, limit);
    if (!profile.updated) {
        if (profile.mode == DebugMode::Unknown)
            log(L"Не удалось однозначно определить профиль 1С. Настройки отладки оставлены без изменений.");
        return;
    }
    auto bases = limit.read([] { return readBases(); });
    auto active = searchDesigners(address, bases, limit);
    if (active.pid)
        throw Busy(L"Обнаружен Конфигуратор этой базы. Для включения HTTP-отладки нужен перезапуск.");
    if (active.unresolvedName) {
        // A renamed or removed /IBName entry could refer to this ID. Keep
        // the normal launch path, but never write a possibly active profile.
        log(L"Не удалось подтвердить адрес открытого Конфигуратора с /IBName. Профиль 1С оставлен без изменений.");
        return;
    }
    commitHttp(address, profile, listPath(), limit);
    log(L"Перед запуском Конфигуратора включена HTTP-отладка в 1cv8.pfl.");
}
}
