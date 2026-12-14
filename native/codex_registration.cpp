#include "cfg.hpp"
#include <shlobj.h>
#include <wincrypt.h>
// build.ps1 limits this switch to features that shipped in TOML 1.1.
#define TOML_ENABLE_UNRELEASED_FEATURES 1
#include <toml_cfg.hpp>
#include <set>

namespace cfg {
namespace {
using std::string;
using std::string_view;
using toml::table;
constexpr auto Handler = "desktop.custom_file_handlers.cfg1curl";
constexpr auto Editor = "desktop.open-in-target-preferences";
constexpr auto Preferences = "desktop.open-in-target-preferences.perPath";
constexpr auto TargetName = "custom:cfg1curl";
constexpr auto LegacyIcon = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAACAAAAAgCAYAAABzenr0AAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAACgSURBVFhH7ZLBDYAgEATtw8QyKMTGLQmzD5ODEOCOBXzcYz6S3Z0gR3xC3IkLuIALJAL3dSbIs1nQBCwZQBGw5sAUAU2W/gu0eeojzPM9HVQBkHe0eugCIO+pdVUF2Mitj6UCQO6B5QJAbv7rBpj0jIMpAr3jgC6gGQdUAe04oAlYxgFFwDoOhgVGxgH9BkrnNahvoPS9BU3AigtsFgjxBRNC4x1t9ENCAAAAAElFTkSuQmCC";
constexpr auto Marker = "<!-- Cfg1cURL SHA256 "sv;
constexpr auto Preamble = "\xef\xbb\xbf"sv;

[[noreturn]] void invalid() {
    throw Error(L"Не удалось проверить TOML. Настройки Codex оставлены без изменений.");
}

// Use the original PNG payload. Creating an HICON and re-encoding would break ownership checks.
const string& icon() {
    static const string uri = [] {
        auto group = FindResourceW(nullptr, MAKEINTRESOURCEW(IconId), RT_GROUP_ICON);
        auto data = group ? LoadResource(nullptr, group) : nullptr;
        auto bytes = data ? static_cast<const BYTE*>(LockResource(data)) : nullptr;
        if (!bytes || SizeofResource(nullptr, group) < 6) throw Error(L"В сборке отсутствует значок программы.");
        const unsigned count = bytes[4] + (bytes[5] << 8);
        for (unsigned i = 0; i < count && 6 + 14 * (i + 1) <= SizeofResource(nullptr, group); ++i) {
            const auto* entry = bytes + 6 + 14 * i;
            if (entry[0] != 32 || entry[1] != 32) continue;
            auto png = FindResourceW(nullptr, MAKEINTRESOURCEW(entry[12] + (entry[13] << 8)), RT_ICON);
            auto loaded = png ? LoadResource(nullptr, png) : nullptr;
            auto frame = loaded ? static_cast<const BYTE*>(LockResource(loaded)) : nullptr;
            if (!frame) break;
            DWORD size = SizeofResource(nullptr, png), length = 0;
            constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
            if (!CryptBinaryToStringA(frame, size, flags, nullptr, &length)) throw Error(winError());
            string encoded(length, '\0');
            if (!CryptBinaryToStringA(frame, size, flags, encoded.data(), &length)) throw Error(winError());
            encoded.resize(length);
            return "data:image/png;base64," + encoded;
        }
        throw Error(L"В сборке отсутствует значок 32×32.");
    }();
    return uri;
}

fs::path configPath() {
    Str home(32768, L'\0');
    SetLastError(ERROR_SUCCESS);
    DWORD length = GetEnvironmentVariableW(L"CODEX_HOME", home.data(), static_cast<DWORD>(home.size()));
    if (length >= home.size() || (!length && GetLastError() != ERROR_ENVVAR_NOT_FOUND && GetLastError() != ERROR_SUCCESS))
        throw Error(L"Не удалось определить CODEX_HOME.");
    home.resize(length);
    if (trim(home).empty()) {
        PWSTR dir = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &dir)))
            throw Error(L"Не удалось определить каталог профиля.");
        home = dir;
        CoTaskMemFree(dir);
        home += L"\\.codex";
    }
    if (!fs::path(home).is_absolute()) throw Error(L"Для CODEX_HOME нужен полный путь.");
    return fs::path(home) / L"config.toml";
}

string signature(string_view body, const Str& exe) {
    string payload = utf8(upper(exe)) + '\0';
    payload += body;
    return string(Marker) + utf8(sha256(payload)) + " -->\n";
}

bool ownedSkill(const string& data, const Str& exe) {
    try { wide(data); } catch (const Error&) { return false; }
    const auto pos = data.rfind(Marker);
    return pos != string::npos && data.substr(pos) == signature(string_view(data).substr(0, pos), exe);
}

string renderSkill(const Str& exe) {
    Str literal;
    for (auto c : exe) {
        if (c < 32 || (c >= 127 && c <= 159)) throw Error(L"Недопустимый путь к программе.");
        // PowerShell also recognizes typographic apostrophes as delimiters.
        if (c == L'\'' || (c >= 0x2018 && c <= 0x201b)) literal += c;
        literal += c;
    }
    constexpr auto token = L"@@CFG1CURL_EXE@@"sv;
    auto text = decode(resource(SkillId));
    for (size_t pos = 0; (pos = text.find(token, pos)) != Str::npos; pos += literal.size())
        text.replace(pos, token.size(), literal);
    while (!text.empty() && trim(std::wstring_view(text).substr(text.size() - 1)).empty()) text.pop_back();
    auto body = utf8(text) + "\n\n";
    return body + signature(body, exe);
}

bool linked(const fs::path& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) return (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
    throw Error(winError(error));
}

void changeSkill(const fs::path& home, const Str& exe, bool enable, const std::function<void()>& commit) {
    auto skills = fileApiPath(home / L"skills");
    auto folder = fileApiPath(skills / L"cfg1curl");
    auto path = fileApiPath(folder / L"SKILL.md");
    if (linked(skills) || linked(folder) || linked(path)) {
        if (enable) throw Error(L"Навык или его каталог является ссылкой. Проверьте папку skills.");
        return commit();
    }
    auto original = readLocal(path);
    if (original && !ownedSkill(*original, exe)) {
        if (enable) throw Error(L"Навык cfg1curl изменён или принадлежит другой копии. Файлы сохранены.");
        return commit();
    }
    if (enable && !original && fs::is_directory(folder) && !fs::is_empty(folder))
        throw Error(L"Папка навыка cfg1curl уже занята.");
    Bytes updated;
    if (enable) updated = renderSkill(exe);
    writeLocal(path, original, updated);
    try { commit(); }
    catch (...) {
        writeLocal(path, updated, original);
        throw;
    }
    if (!enable && original) RemoveDirectoryW(folder.c_str()); // Only when empty.
}

const table* section(const table& root, string_view path) {
    const table* current = &root;
    for (;;) {
        auto dot = path.find('.');
        auto node = current->get(path.substr(0, dot));
        if (!node) return nullptr;
        current = node->as_table();
        if (!current) invalid();
        if (dot == string_view::npos) return current;
        path.remove_prefix(dot + 1);
    }
}

bool ourCommand(const table& handler, const Str& exe) {
    auto path = handler["command"].value<string_view>();
    return path && ieq(wide(*path), exe);
}

bool owned(const table& handler, const Str& exe) {
    auto args = handler["args"].as_array();
    return handler.size() == 5 && handler["label"] == "Cfg1cURL" && handler["input"] == "json_argument" &&
        (handler["icon"] == icon() || handler["icon"] == LegacyIcon) &&
        args && args->size() == 1 && (*args)[0].value<string_view>() == "--codex" && ourCommand(handler, exe);
}

string quotedPath(const Str& path) {
    string result = "\"";
    for (auto c : utf8(path)) {
        if (c == '"' || c == '\\') result += '\\';
        result += c;
    }
    return result + "\"";
}

// A dotted key in an inline table creates intermediate nodes without braces.
// Flatten only those nodes, keeping nested inline tables as single fields.
std::vector<const toml::node*> fields(const table& parent) {
    std::vector<const toml::node*> out;
    for (const auto& [key, node] : parent) {
        if (node.is_table() && !node.as_table()->is_inline()) {
            auto nested = fields(*node.as_table());
            out.insert(out.end(), nested.begin(), nested.end());
        } else out.push_back(&node);
    }
    std::sort(out.begin(), out.end(), [](auto a, auto b) { return a->source().end < b->source().end; });
    return out;
}

// toml++ gives Unicode code-point coordinates. Apply edits to the original UTF-8 bytes
// so that comments, whitespace, quoting and unrelated multi-line values survive unchanged.
struct Document {
    const string& text;
    table root;
    string nl;
    std::vector<size_t> lines{0};
    using Range = std::pair<size_t, size_t>;

    explicit Document(const string& source) : text(source), root(toml::parse(source)),
        nl(text.find("\r\n") == string::npos ? "\n" : "\r\n") {
        for (size_t i = 0; i < text.size(); ++i) if (text[i] == '\n') lines.push_back(i + 1);
    }
    size_t offset(toml::source_position pos) const {
        if (!pos.line || pos.line > lines.size() || !pos.column) invalid();
        size_t i = lines[pos.line - 1];
        for (unsigned n = 1; n < pos.column; ++n) {
            if (i == text.size() || text[i] == '\n') invalid();
            do { ++i; } while (i < text.size() && (text[i] & 0xc0) == 0x80);
        }
        return i;
    }
    bool header(const table& t) const {
        auto start = offset(t.source().begin);
        return start < text.size() && text[start] == '[';
    }
    size_t afterLine(size_t end) const {
        auto pos = text.find('\n', end);
        return pos == string::npos ? text.size() : pos + 1;
    }
    size_t skipTrivia(size_t pos) const {
        for (;;) {
            pos = text.find_first_not_of(" \t\r\n", pos);
            if (pos == string::npos) invalid();
            if (text[pos] != '#') return pos;
            pos = afterLine(pos);
        }
    }
    Range line(const toml::source_region& key, const toml::node& value) const {
        auto begin = lines.at(key.begin.line - 1), end = offset(value.source().end);
        auto next = text.find_first_not_of(" \t", end);
        if (next != string::npos && text[next] == '#') return {begin, end};
        return {begin, afterLine(end)};
    }
    string replace(const toml::node& node, const string& value) const {
        if (!node.is_string()) invalid();
        return text.substr(0, offset(node.source().begin)) + value + text.substr(offset(node.source().end));
    }
    string insertLine(size_t pos, const string& item) const {
        auto prefix = pos > 0 && text[pos - 1] != '\n' ? nl : "";
        return text.substr(0, pos) + prefix + item + nl + text.substr(pos);
    }
    string appendInline(const table& parent, const string& item) const {
        auto end = offset(parent.source().end);
        if (!end || text[end - 1] != '}') invalid();
        if (parent.empty()) return string(text).insert(end - 1, item);
        auto last = offset(fields(parent).back()->source().end);
        if (text[skipTrivia(last)] == ',') return string(text).insert(end - 1, item + ",");
        return string(text).insert(last, ", " + item);
    }
};

string addProject(const Document& doc, const table* prefs, const Str& project) {
    string item = quotedPath(project) + " = \"" + TargetName + "\"";
    auto editor = section(doc.root, Editor);
    if (prefs && prefs->is_inline()) return doc.appendInline(*prefs, item);
    if (editor && editor->is_inline()) {
        return doc.appendInline(*editor, prefs ? "perPath." + item : "perPath = { " + item + " }");
    }
    if (!prefs) return doc.insertLine(doc.text.size(), "["s + Preferences + "]" + doc.nl + item);
    if (doc.header(*prefs)) {
        size_t end = doc.offset(prefs->source().end);
        for (const auto& [key, value] : *prefs) {
            if (value.is_table() || value.is_array_of_tables()) invalid();
            end = std::max(end, doc.offset(value.source().end));
        }
        return doc.insertLine(doc.afterLine(end), item);
    }
    if (prefs->empty()) invalid();
    const auto& key = prefs->begin()->first;
    size_t begin = doc.lines.at(key.source().begin.line - 1);
    auto prefix = doc.text.substr(begin, doc.offset(key.source().begin) - begin);
    return doc.insertLine(begin, prefix + item);
}

string editProject(const string& text, const Str& exe, const Str& project, bool replace) {
    Document doc(text);
    auto handler = section(doc.root, Handler);
    if (!handler || !owned(*handler, exe))
        throw Error(L"Сначала подключите эту копию к Codex через --register-codex.");
    auto prefs = section(doc.root, Preferences);
    const toml::node* previous = nullptr;
    string name = utf8(project);
    if (prefs) for (const auto& [key, value] : *prefs) {
        auto path = wide(key.str());
        std::replace(path.begin(), path.end(), L'/', L'\\');
        if (path.size() > 3 && path.back() == L'\\') path.pop_back();
        if (!ieq(path, project)) continue;
        if (previous) invalid();
        name = key.str();
        previous = &value;
    }
    if (previous && previous->value<string_view>() == TargetName) return text;
    if (previous && !replace)
        throw Error(L"В проекте уже выбран другой редактор. Для замены нужен --replace.");
    string updated = previous ? doc.replace(*previous, "\""s + TargetName + "\"") : addProject(doc, prefs, project);
    auto result = toml::parse(updated);
    auto selected = section(result, Preferences);
    if (!selected || (*selected)[name] != TargetName) invalid();
    return updated;
}

// Keep comments between fields. When removing the last field without a trailing
// comma, remove the comma after the last surviving field as well.
void removeInline(const Document& doc, const table& parent, const std::set<const toml::node*>& selected,
                  std::vector<Document::Range>& ranges) {
    size_t cursor = doc.offset(parent.source().begin) + 1;
    std::optional<size_t> lastComma;
    for (auto item : fields(parent)) {
        auto begin = doc.skipTrivia(cursor);
        auto end = doc.offset(item->source().end);
        auto next = doc.skipTrivia(end);
        bool comma = doc.text[next] == ',';
        if (!comma && doc.text[next] != '}') invalid();
        if (selected.contains(item)) {
            ranges.emplace_back(begin, end);
            if (comma) ranges.emplace_back(next, next + 1);
            else if (lastComma) ranges.emplace_back(*lastComma, *lastComma + 1);
        } else if (comma) lastComma = next;
        cursor = next + 1;
    }
}

string removeHandler(const Document& doc, const table& handler) {
    if (!doc.header(handler)) invalid();
    std::vector<Document::Range> ranges{doc.line(handler.source(), handler)};
    for (const auto& [key, value] : handler) ranges.push_back(doc.line(key.source(), value));
    auto editor = section(doc.root, Editor), prefs = section(doc.root, Preferences);
    std::map<const table*, std::set<const toml::node*>> inlineFields;
    for (auto parent : {editor, prefs}) {
        if (!parent) continue;
        const table* container = parent->is_inline() ? parent : (editor->is_inline() ? editor : nullptr);
        for (const auto& [key, value] : *parent) {
            if ((parent == editor && key.str() != "global") || value.value<string_view>() != TargetName) continue;
            if (container) inlineFields[container].insert(&value);
            else ranges.push_back(doc.line(key.source(), value));
        }
    }
    for (const auto& [container, selected] : inlineFields) removeInline(doc, *container, selected, ranges);
    std::sort(ranges.rbegin(), ranges.rend());
    string text = doc.text;
    size_t previous = text.size();
    for (const auto& [begin, end] : ranges) {
        if (end > previous || begin >= end) invalid();
        text.erase(begin, end - begin);
        previous = begin;
    }
    auto result = toml::parse(text);
    if (section(result, Handler)) invalid();
    if (auto t = section(result, Editor); t && (*t)["global"] == TargetName) invalid();
    if (auto t = section(result, Preferences))
        for (const auto& [key, value] : *t) if (value.value<string_view>() == TargetName) invalid();
    return text;
}

string edit(const string& text, const Str& exe, bool enable) {
    Document doc(text);
    const auto* handler = section(doc.root, Handler);
    if (handler && !owned(*handler, exe)) {
        if (enable) throw Error(L"Обработчик custom:cfg1curl уже занят или изменён. Проверьте config.toml.");
        if (ourCommand(*handler, exe))
            throw Error(L"Обработчик этой копии изменён вручную. Проверьте config.toml перед отключением.");
        return text;
    }
    if (!enable) return handler ? removeHandler(doc, *handler) : text;
    string updated;
    if (handler) {
        if ((*handler)["icon"] != LegacyIcon || !doc.header(*handler)) return text;
        updated = doc.replace(*handler->get("icon"), "\"" + icon() + "\"");
    } else {
        const auto& nl = doc.nl;
        updated = doc.insertLine(text.size(), "["s + Handler + "]" + nl + "label = \"Cfg1cURL\"" + nl +
            "icon = \"" + icon() + "\"" + nl + "command = " + quotedPath(exe) + nl +
            "args = [\"--codex\"]" + nl + "input = \"json_argument\"");
    }
    auto result = toml::parse(updated);
    auto entry = section(result, Handler);
    if (!entry || !owned(*entry, exe) || (*entry)["icon"] != icon()) invalid();
    return updated;
}

template<class F> Bytes transformConfig(const Bytes& original, F transform) {
    try {
        bool bom = original && original->starts_with(Preamble);
        string text = original ? original->substr(bom ? Preamble.size() : 0) : "";
        if (text.starts_with(Preamble)) invalid();
        auto updated = transform(text);
        if (updated == text) return original;
        return bom ? string(Preamble) + updated : updated;
    } catch (const toml::parse_error&) { invalid(); }
}
}

void changeCodex(bool enable, const Str& config, const Str& exe) {
    const auto path = config.empty() ? configPath() : fs::path(config);
    const auto program = exe.empty() ? exePath() : exe;
    serialized([&] {
        auto original = readLocal(path);
        auto updated = transformConfig(original, [&](const string& text) { return edit(text, program, enable); });
        changeSkill(path.parent_path(), program, enable, [&] { writeLocal(path, original, updated); });
    });
}

bool selectProject(const Str& project, bool replace, const Str& config, const Str& exe) {
    const auto path = config.empty() ? configPath() : fs::path(config);
    const auto program = exe.empty() ? exePath() : exe;
    auto original = readLocal(path);
    auto updated = transformConfig(original, [&](const string& text) { return editProject(text, program, project, replace); });
    writeLocal(path, original, updated);
    return original != updated;
}
}
