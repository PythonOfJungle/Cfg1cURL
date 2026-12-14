#include "nav_internal.hpp"
#include <objbase.h>
#include <fstream>

namespace cfg::nav {
namespace {
constexpr auto indexName = L"ConfigDumpInfo.xml";

struct Export {
    fs::path directory, apiDirectory, index, report;
    explicit Export(const fs::path& folder) {
        GUID guid{};
        if (FAILED(CoCreateGuid(&guid))) throw Error(L"Не удалось создать каталог выгрузки UUID.");
        wchar_t id[40]{};
        StringFromGUID2(guid, id, std::size(id));
        // 1C parses the extended Win32 prefix as an unknown URI scheme.
        // Only local file operations can use it, never /DumpConfigToFiles or /Out.
        directory = folder / id;
        apiDirectory = fileApiPath(directory);
        index = fileApiPath(directory / indexName);
        report = fileApiPath(directory / L"export.log");
        if (!fs::create_directories(apiDirectory)) throw Error(L"Не удалось создать каталог выгрузки UUID.");
    }
    ~Export() {
        DeleteFileW(index.c_str());
        DeleteFileW(report.c_str());
        if (!RemoveDirectoryW(apiDirectory.c_str())) log(L"Не удалось удалить временный каталог выгрузки UUID.");
    }

    bool locked() const {
        std::ifstream input(report, std::ios::binary);
        if (!input) return false;
        // Never include any content of the 1C export log in our own diagnostics.
        std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        Str text;
        try { text = lower(decode(bytes)); }
        catch (const Error&) { return false; }
        for (auto part : {L"блокировки информационной базы", L"открыта конфигуратором",
                          L"already open in designer", L"lock the infobase"})
            if (text.find(part) != Str::npos) return true;
        return false;
    }
};

DWORD waitForBatch(const Handle& process, const Deadline& limit) {
    try {
        for (;;) {
            limit.check();
            auto rc = WaitForSingleObject(process.value, 50);
            if (rc == WAIT_OBJECT_0) break;
            if (rc != WAIT_TIMEOUT) throw Error(winError());
        }
    } catch (...) {
        // Only a batch we created for this export can be stopped on cancellation.
        if (WaitForSingleObject(process.value, 0) == WAIT_TIMEOUT &&
            TerminateProcess(process.value, ERROR_CANCELLED)) WaitForSingleObject(process.value, INFINITE);
        throw;
    }
    DWORD code;
    if (!GetExitCodeProcess(process.value, &code)) throw Error(winError());
    return code;
}
}

Cache::Cache(const Address& db, const fs::path& root) : address(db) {
    auto hash = sha256(utf8(upper(db.key())));
    folder = root / L"cache" / hash;
    index = fileApiPath(folder / indexName);
    lock = fileApiPath(root / (hash + L".lock"));
}

Handle Cache::acquire(const Deadline& limit) const {
    fs::create_directories(lock.parent_path());
    for (;;) {
        limit.check();
        Handle lease(CreateFileW(lock.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                 FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (lease) return lease;
        auto code = GetLastError();
        if (code != ERROR_SHARING_VIOLATION) throw Error(winError(code));
        limit.delay(150);
    }
}

std::optional<Target> Cache::lookup(const Str& module, Str& reason) const {
    try {
        if (!fs::exists(index)) {
            reason = L"Для этой базы ещё нет кэша UUID.";
            return {};
        }
        auto target = readCache(index, module);
        reason = target ? Str{} : L"В кэше нет объекта для " + module + L".";
        return target;
    } catch (const std::exception&) {
        reason = L"Не удалось прочитать кэш UUID этой базы.";
        return {};
    }
}

std::optional<Target> Cache::publish(const fs::path& path, const Str& module, const Deadline& limit) const {
    auto target = readCache(path, module, true);
    limit.check();
    if (!MoveFileExW(fileApiPath(path).c_str(), index.c_str(), MOVEFILE_REPLACE_EXISTING))
        throw Error(L"Не удалось опубликовать кэш UUID. " + winError());
    return target;
}

std::optional<Target> Cache::refresh(const Str& module, const Str& reason, const Bases& bases, const Str& platform,
                                     const Deadline& limit) const {
    if (designerRunning(address, bases, limit)) throw Busy(reason);
    Export temp(folder);
    auto batch = startDesigner(address, bases, platform, temp.directory, limit);
    auto code = waitForBatch(batch, limit);
    if (code != 0) {
        if (temp.locked() || findDesigner(address, bases, limit))
            throw Busy(reason + L" 1С сообщает о блокировке базы.");
        throw Error(L"Не удалось выгрузить ConfigDumpInfo.xml. Код 1С " + to_wstring(code) +
                    L". Проверьте доступ к базе и хранилищу и версию платформы.");
    }
    if (!fs::is_regular_file(temp.index)) throw Error(L"1С не создала ConfigDumpInfo.xml.");
    auto result = publish(temp.index, module, limit);
    log(L"Обновлён кэш UUID из ConfigDumpInfo.xml.");
    return result;
}

Destination resolveUsing(const Link& link, const Settings& settings, const Cache& cache) {
    if (link.module.empty()) return {{}, {}, L"Открытие базы без перехода к модулю", {}};
    aliasFor(link.address);
    const auto common = commonObject(link.module);
    if (!link.line) {
        if (common.empty()) throw Error(L"Для этого модуля нужен номер строки.");
        return {common, {}, L"Открытие по имени " + common, {}};
    }
    auto it = settings.xmlRoots.find(link.address.key());
    const Str root = it == settings.xmlRoots.end() ? L"" : it->second;
    if (!link.uuid.empty())
        return {common, resolveMetadata(link.module, link.uuid, root), L"UUID из ссылки — " + link.uuid, {}};

    Str reason;
    auto cached = cache.lookup(link.module, reason);
    std::optional<Target> target;
    try { target = resolveMetadata(link.module, {}, root); }
    catch (const XmlError&) { reason += L" Не удалось прочитать привязанную XML-выгрузку."; }
    if (cached) {
        if (target && !ieq(cached->objectId, target->objectId))
            throw Error(L"UUID в кэше и XML-выгрузке различаются для " + cached->fullName +
                        L". Проверьте привязку базы и обновите кэш командой --refresh.");
        return {common, cached, L"UUID из кэша — " + cached->objectId, {}};
    }
    if (target) return {common, target, L"UUID из XML-выгрузки — " + target->objectId, {}};
    return {common, {}, reason + L" При переходе Cfg1cURL автоматически запросит у 1С ConfigDumpInfo.xml.", reason};
}
}

namespace cfg {
Destination resolve(const Link& link, const Settings& settings) {
    return nav::resolveUsing(link, settings, nav::Cache(link.address));
}
}
