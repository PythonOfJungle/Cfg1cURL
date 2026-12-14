#include "cfg.hpp"
#include <wrl/client.h>
#include <xmllite.h>

namespace cfg {
namespace {
using Microsoft::WRL::ComPtr;
constexpr auto Common = L"d5963243-262e-4398-b4d7-fb16d06484f6";
constexpr auto ObjectModule = L"a637f77f-3840-441d-a1c3-699c8c5cb7e0";
constexpr auto Manager = L"d1b64a2c-8078-4982-8190-8f81aefda192";
constexpr auto RecordSet = L"9f36fd70-4bf4-47f6-b235-935f73aab43f";
constexpr auto ValueManager = L"3e58c91f-9aaa-4f42-8999-4baf33907b75";
constexpr auto SettingsManager = L"0c8cad23-bf8c-468e-b49e-12f1927c048b";
constexpr auto Form = L"32e087ab-1491-49b6-aba7-43571b41ac2b";
constexpr auto Command = L"078a6af8-d22c-4248-9c33-7e90075a3d2c";
constexpr auto Index = L"ConfigDumpInfo.xml";

struct App {
    const wchar_t *module, *file, *property;
};
constexpr App Applications[] = {
    {L"МодульУправляемогоПриложения", L"ManagedApplicationModule.bsl", L"d22e852a-cf8a-4f77-8ccb-3548e7792bea"},
    {L"МодульОбычногоПриложения", L"OrdinaryApplicationModule.bsl", L"a78d9ce3-4e0c-48d5-9863-ae7342eedf94"},
    {L"МодульВнешнегоСоединения", L"ExternalConnectionModule.bsl", L"a4a9c1e2-1e54-4c7f-af06-4ca341198fac"},
    {L"МодульСеанса", L"SessionModule.bsl", L"9b7bbbae-9771-46f2-9e4d-2489e0ffc702"}
};

struct Kind {
    const wchar_t *name, *folder, *tag;
    std::wstring_view extra = {};
};
constexpr Kind Objects[] = {
    {L"Справочник", L"Catalogs", L"Catalog", ObjectModule},
    {L"Документ", L"Documents", L"Document", ObjectModule},
    {L"Отчет", L"Reports", L"Report", ObjectModule},
    {L"Обработка", L"DataProcessors", L"DataProcessor", ObjectModule},
    {L"ПланОбмена", L"ExchangePlans", L"ExchangePlan", ObjectModule},
    {L"ПланСчетов", L"ChartsOfAccounts", L"ChartOfAccounts", ObjectModule},
    {L"ПланВидовРасчета", L"ChartsOfCalculationTypes", L"ChartOfCalculationTypes", ObjectModule},
    {L"ПланВидовХарактеристик", L"ChartsOfCharacteristicTypes", L"ChartOfCharacteristicTypes", ObjectModule},
    {L"БизнесПроцесс", L"BusinessProcesses", L"BusinessProcess", ObjectModule},
    {L"Задача", L"Tasks", L"Task", ObjectModule},
    {L"РегистрСведений", L"InformationRegisters", L"InformationRegister", RecordSet},
    {L"РегистрНакопления", L"AccumulationRegisters", L"AccumulationRegister", RecordSet},
    {L"РегистрБухгалтерии", L"AccountingRegisters", L"AccountingRegister", RecordSet},
    {L"РегистрРасчета", L"CalculationRegisters", L"CalculationRegister", RecordSet},
    {L"Последовательность", L"Sequences", L"Sequence", RecordSet},
    {L"Константа", L"Constants", L"Constant", ValueManager},
    {L"Перечисление", L"Enums", L"Enum"},
    {L"ЖурналДокументов", L"DocumentJournals", L"DocumentJournal"},
    {L"КритерийОтбора", L"FilterCriteria", L"FilterCriterion"},
    {L"ХранилищеНастроек", L"SettingsStorages", L"SettingsStorage"}
};

struct SingleModule {
    const wchar_t *kind, *folder, *tag, *suffix, *property, *file;
};
constexpr SingleModule Singles[] = {
    {L"ОбщийМодуль", L"CommonModules", L"CommonModule", L"Модуль", Common, L"Module.bsl"},
    {L"HTTPСервис", L"HTTPServices", L"HTTPService", L"Модуль", Common, L"Module.bsl"},
    {L"WebСервис", L"WebServices", L"WebService", L"Модуль", Common, L"Module.bsl"},
    {L"ОбщаяКоманда", L"CommonCommands", L"CommonCommand", L"МодульКоманды", Command, L"CommandModule.bsl"},
    {L"ОбщаяФорма", L"CommonForms", L"CommonForm", L"Форма", Form, L"Module.bsl"}
};

struct Description {
    Str fullName, property, tag, file;
    Str name = {}, command = {}, formOwner = {};

    Str indexName() const {
        if (!formOwner.empty()) return formOwner + L".Form." + name;
        auto key = tag + L"." + name;
        return command.empty() ? key : key + L".Command." + command;
    }

    Target target(const Str& id) const {
        return {fullName, id, property, property == Form ? 1 : 0};
    }
};

bool validPart(const Str& part) {
    WORD types[240]{};
    if (part.empty() || part.size() > std::size(types) ||
        !GetStringTypeW(CT_CTYPE1, part.data(), static_cast<int>(part.size()), types) || (types[0] & C1_DIGIT))
        return false;
    for (size_t i = 0; i < part.size(); ++i)
        if (part[i] != L'_' && !(types[i] & (C1_ALPHA | C1_DIGIT))) return false;
    if (part.size() == 4 && ((types[3] & C1_DIGIT) || L"¹²³"sv.find(part[3]) != Str::npos) &&
        (ieq(part.substr(0, 3), L"COM") || ieq(part.substr(0, 3), L"LPT"))) return false;
    return !ieq(part, L"CON") && !ieq(part, L"AUX") && !ieq(part, L"NUL") && !ieq(part, L"PRN");
}

Strings parts(const Str& module) {
    auto result = split(module, L'.');
    if (!std::all_of(result.begin(), result.end(), validPart)) throw Error(L"Недопустимое имя модуля 1С.");
    return result;
}

Str commonName(const Strings& p) {
    if (p.size() == 1) {
        for (auto app : Applications) if (ieq(p[0], app.module)) return {};
        return L"ОбщийМодуль." + p[0];
    }
    if ((p.size() == 2 || (p.size() == 3 && ieq(p[2], L"Модуль"))) && ieq(p[0], L"ОбщийМодуль"))
        return L"ОбщийМодуль." + p[1];
    return {};
}

Description describe(const Str& module) {
    for (auto app : Applications)
        if (ieq(module, app.module)) return {module, app.property, L"Configuration", L"Configuration.xml"};
    auto p = parts(module);
    auto common = commonName(p);
    if (!common.empty()) {
        const auto& name = p.size() == 1 ? p[0] : p[1];
        return {common + L".Модуль", Common, L"CommonModule", L"CommonModules/" + name + L".xml", name};
    }
    if (p.size() == 3) {
        for (auto s : Singles)
            if (ieq(p[0], s.kind) && ieq(p[2], s.suffix))
                return {module, s.property, s.tag, Str(s.folder) + L"/" + p[1] + L".xml", p[1]};
    }
    if (p.size() == 3 || p.size() == 5) {
        for (auto obj : Objects) {
            if (!ieq(p[0], obj.name)) continue;
            auto path = Str(obj.folder) + L"/" + p[1];
            if (p.size() == 5) {
                if (ieq(p[2], L"Форма") && ieq(p[4], L"Форма"))
                    return {module, Form, L"Form", path + L"/Forms/" + p[3] + L".xml", p[3],
                            {}, Str(obj.tag) + L"." + p[1]};
                if (ieq(p[2], L"Команда") && ieq(p[4], L"МодульКоманды"))
                    return {module, Command, obj.tag, path + L".xml", p[1], p[3]};
            } else {
                Str property;
                if (ieq(p[2], L"МодульМенеджера") && obj.tag != L"Sequence"sv)
                    property = obj.tag == L"SettingsStorage"sv ? SettingsManager : Manager;
                else if ((ieq(p[2], L"МодульОбъекта") && obj.extra == ObjectModule) ||
                         (ieq(p[2], L"МодульНабораЗаписей") && obj.extra == RecordSet) ||
                         (ieq(p[2], L"МодульМенеджераЗначения") && obj.extra == ValueManager))
                    property = obj.extra;
                if (!property.empty()) return {module, property, obj.tag, path + L".xml", p[1]};
            }
        }
    }
    throw Error(L"Не поддерживается модуль " + module + L".");
}

Str parseId(const Str& value, const Str& file) {
    auto id = trim(value);
    if (!validUuid(id)) throw Error(L"В " + file + L" отсутствует корректный UUID.");
    return lower(id);
}

// Keep the index streaming, including on cache reads concurrent with an atomic replacement.
class DumpStream final : public ISequentialStream {
    HANDLE file;
    ULONG refs = 1;
    uint64_t units = 0;
    uint64_t limit = 64 * 1024 * 1024;
    bool countUtf8 = false;
public:
    explicit DumpStream(const fs::path& path) {
        file = CreateFileW(fileApiPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (file == INVALID_HANDLE_VALUE) throw XmlError(winError());
    }
    ~DumpStream() { CloseHandle(file); }
    void checkFile() {
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(file, &info)) throw XmlError(winError());
        if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) throw Error(L"Файл XML не должен быть ссылкой.");
        if (info.nFileSizeHigh || info.nFileSizeLow > limit * 3 + 3)
            throw XmlError(L"Слишком большой файл XML.");
        if (info.nFileSizeLow <= limit) return;
        BYTE head[4]{};
        DWORD n = 0;
        if (!ReadFile(file, head, sizeof head, &n, nullptr) || !SetFilePointerEx(file, {}, nullptr, FILE_BEGIN))
            throw XmlError(winError());
        bool bom16 = n >= 2 && ((head[0] == 0xff && head[1] == 0xfe) || (head[0] == 0xfe && head[1] == 0xff));
        if (bom16 || !head[0] || !head[1]) {
            if (info.nFileSizeLow > limit * 2 + (bom16 ? 2 : 0)) throw XmlError(L"Слишком большой файл XML.");
        } else {
            if (n >= 3 && head[0] == 0xef && head[1] == 0xbb && head[2] == 0xbf) ++limit;
            countUtf8 = true;
        }
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** ptr) override {
        if (!ptr) return E_POINTER;
        *ptr = nullptr;
        if (id != __uuidof(IUnknown) && id != __uuidof(ISequentialStream)) return E_NOINTERFACE;
        *ptr = static_cast<ISequentialStream*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG left = --refs;
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE Write(const void*, ULONG, ULONG*) override { return STG_E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE Read(void* data, ULONG count, ULONG* read) override {
        DWORD n = 0;
        if (!ReadFile(file, data, count, &n, nullptr)) return HRESULT_FROM_WIN32(GetLastError());
        if (read) *read = n;
        if (countUtf8) {
            // Count UTF-16 code units using UTF-8 lead bytes. XmlLite validates the encoding.
            const auto* bytes = static_cast<const BYTE*>(data);
            for (DWORD i = 0; i < n; ++i)
                units += ((bytes[i] & 0xc0) != 0x80) + (bytes[i] >= 0xf0);
            if (units > limit) return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
        }
        return n == count ? S_OK : S_FALSE;
    }
};

class Xml {
    ComPtr<IXmlReader> reader;
    Str ns;
    XmlNodeType type{};
    void check(HRESULT hr) const {
        if (FAILED(hr)) throw XmlError(L"Не удалось прочитать XML-выгрузку " + file + L".");
    }
    Str namespaceUri() const {
        LPCWSTR text = nullptr;
        check(reader->GetNamespaceUri(&text, nullptr));
        return text ? text : L"";
    }
    Str value() const {
        LPCWSTR text = nullptr;
        check(reader->GetValue(&text, nullptr));
        return text ? text : L"";
    }
    bool next() {
        auto hr = reader->Read(&type);
        check(hr);
        return hr == S_OK;
    }
public:
    const Str file;
    Xml(const fs::path& path, const Str& relative) : file(relative) {
        ComPtr<DumpStream> input;
        input.Attach(new DumpStream(path));
        input->checkFile();
        check(CreateXmlReader(IID_PPV_ARGS(&reader), nullptr));
        check(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit));
        check(reader->SetInput(input.Get()));
        while (next()) {
            if (type != XmlNodeType_Element) continue;
            ns = namespaceUri();
            return;
        }
        throw XmlError(L"В файле " + file + L" нет корневого элемента.");
    }
    Str tag() const {
        if (namespaceUri() != ns) return {};
        LPCWSTR text = nullptr;
        check(reader->GetLocalName(&text, nullptr));
        return text;
    }
    Str attribute(const wchar_t* name) const {
        auto hr = reader->MoveToAttributeByName(name, L"");
        check(hr);
        if (hr == S_FALSE) return {};
        auto text = value();
        check(reader->MoveToElement());
        return text;
    }
    bool nextElement() {
        while (next()) if (type == XmlNodeType_Element) return true;
        return false;
    }
    template<class F> void children(F visit) {
        if (reader->IsEmptyElement()) return;
        UINT start = 0;
        check(reader->GetDepth(&start));
        while (next()) {
            UINT depth = 0;
            check(reader->GetDepth(&depth));
            // XmlLite reports an end tag at the depth of its element's contents.
            if (type == XmlNodeType_EndElement && depth == start + 1) return;
            if (type == XmlNodeType_Element && depth == start + 1) visit(tag());
        }
    }
    Str text() {
        Str result;
        if (!reader->IsEmptyElement()) {
            while (next() && type != XmlNodeType_EndElement) {
                if (type == XmlNodeType_Element) throw Error(L"Неверное значение в " + file + L".");
                if (type == XmlNodeType_Text || type == XmlNodeType_CDATA || type == XmlNodeType_Whitespace)
                    result += value();
            }
        }
        return result;
    }
};

Str fromIndex(Xml& xml, const Description* source, bool requireConfiguration, bool publishing) {
    if (xml.tag() != L"ConfigDumpInfo") throw Error(L"Неверный формат ConfigDumpInfo.xml.");
    constexpr auto prefix = L"Configuration."sv;
    const Str key = source ? source->indexName() : L"";
    StringMap ids;
    Str found, configuration;
    while (xml.nextElement()) {
        if (xml.tag() != L"Metadata") continue;
        const auto name = xml.attribute(L"name");
        if (name.empty()) continue;
        bool indexed = false;
        if (publishing) {
            auto p = split(name, L'.');
            indexed = p.size() == 2 || (p.size() == 4 && (ieq(p[2], L"Form") || ieq(p[2], L"Command")));
        }
        bool root = name.size() > prefix.size() && ieq(std::wstring_view(name).substr(0, prefix.size()), prefix) &&
                    name.find(L'.', prefix.size()) == Str::npos;
        bool match = source && (source->tag == L"Configuration" ? root : ieq(name, key));
        if (!root && !match && !indexed) continue;
        auto id = parseId(xml.attribute(L"id"), Index);
        if (root) {
            if (!configuration.empty() && configuration != id) throw Error(L"В индексе разные UUID конфигурации.");
            configuration = id;
        } else if (indexed) {
            auto [it, inserted] = ids.emplace(name, id);
            if (!inserted && it->second != id) throw Error(L"В индексе разные UUID одного объекта.");
        }
        if (!match) continue;
        if (!found.empty() && found != id) throw Error(L"В индексе разные UUID одного объекта.");
        found = id;
    }
    if (requireConfiguration && configuration.empty()) throw Error(L"В ConfigDumpInfo.xml отсутствует UUID конфигурации.");
    return found;
}

struct Properties {
    bool present = false;
    std::optional<Str> name, formType;

    void read(Xml& xml) {
        if (present) throw Error(L"В файле " + xml.file + L" повторяется элемент Properties.");
        present = true;
        xml.children([&](const Str& field) {
            if (field != L"Name" && field != L"FormType") return;
            auto& property = field == L"Name" ? name : formType;
            if (property) throw Error(L"В файле " + xml.file + L" повторяется элемент " + field + L".");
            property = xml.text();
        });
    }
};

Str fromObject(Xml& xml, const Description& source) {
    bool found = false;
    Str id;
    Properties properties;
    std::optional<Str> commandId;
    bool hasChildren = false;
    if (xml.tag() == L"MetaDataObject") xml.children([&](const Str& tag) {
        if (tag != source.tag) return;
        if (found) throw Error(L"В файле " + xml.file + L" несколько объектов " + source.tag + L".");
        found = true;
        id = xml.attribute(L"uuid");
        xml.children([&](const Str& child) {
            if (child == L"Properties") properties.read(xml);
            if (source.command.empty() || child != L"ChildObjects") return;
            if (std::exchange(hasChildren,true))
                throw Error(L"В файле " + xml.file + L" повторяется элемент ChildObjects.");
            xml.children([&](const Str& item) {
                if (item != L"Command") return;
                auto uuid = xml.attribute(L"uuid");
                Properties command;
                xml.children([&](const Str& property) {
                    if (property == L"Properties") command.read(xml);
                });
                if (!command.name || !ieq(*command.name, source.command)) return;
                if (commandId) throw Error(L"В файле " + xml.file + L" несколько одноимённых команд.");
                commandId = uuid;
            });
        });
    });
    while (xml.nextElement()) {} // Check the rest of the document, including the closing root tag.
    if (!found || (!source.name.empty() && (!properties.name || !ieq(*properties.name, source.name))))
        throw Error(L"Объект в " + xml.file + L" не соответствует ссылке.");
    if (source.property == Form && properties.formType != L"Managed") throw Error(L"Поддерживаются только управляемые формы.");
    if (!source.command.empty() && !commandId)
        throw Error(L"Команда " + source.command + L" отсутствует в " + xml.file + L".");
    return parseId(commandId.value_or(id), xml.file);
}

Str readId(const Str& root, const Description& source) {
    if (!fs::path(root).is_absolute()) throw Error(L"Укажите полный путь к каталогу XML-выгрузки.");
    auto file = findFile(root, source.file);
    if (!file.empty()) {
        Xml xml(file, source.file);
        return fromObject(xml, source);
    }
    file = findFile(root, Index);
    if (file.empty()) return {};
    Xml xml(file, Index);
    return fromIndex(xml, &source, false, false);
}
}

Str commonObject(const Str& module) {
    return commonName(parts(module));
}

Str moduleFromFile(const Str& relative) {
    Str path = relative;
    std::replace(path.begin(), path.end(), L'\\', L'/');
    auto p = split(path, L'/');
    const auto n = p.size();
    if (n < 2 || !lower(p.back()).ends_with(L".bsl") ||
        std::any_of(p.begin(), p.end() - 1, [](const Str& s) { return s.empty() || s.find(L'.') != Str::npos; }))
        throw Error(L"Ожидается путь к модулю в XML-выгрузке.");
    bool form = n == 5 || n == 7;
    auto& file = p.back();
    Str module;
    if (ieq(p[n - (form ? 3 : 2)], L"Ext") && (!form || ieq(p[n - 2], L"Form"))) {
        if (n == 2) for (auto app : Applications)
            if (ieq(file, app.file)) module = app.module;
        for (auto s : Singles) {
            if (n == (std::wstring_view(s.property) == Form ? 5u : 4u) &&
                ieq(p[0], s.folder) && ieq(file, s.file))
                module = Str(s.kind) + L"." + p[1] + L"." + s.suffix;
        }
        for (auto obj : Objects) {
            if (!ieq(p[0], obj.folder)) continue;
            auto base = Str(obj.name) + L"." + p[1] + L".";
            if (n == 4) {
                if (ieq(file, L"ObjectModule.bsl")) module = base + L"МодульОбъекта";
                if (ieq(file, L"ManagerModule.bsl")) module = base + L"МодульМенеджера";
                if (ieq(file, L"RecordSetModule.bsl")) module = base + L"МодульНабораЗаписей";
                if (ieq(file, L"ValueManagerModule.bsl")) module = base + L"МодульМенеджераЗначения";
            } else if (n == 6 && ieq(p[2], L"Commands") && ieq(file, L"CommandModule.bsl"))
                module = base + L"Команда." + p[3] + L".МодульКоманды";
            else if (n == 7 && ieq(p[2], L"Forms") && ieq(file, L"Module.bsl"))
                module = base + L"Форма." + p[3] + L".Форма";
        }
    }
    if (module.empty()) throw Error(L"Неизвестный путь к модулю. Проверьте корень XML-выгрузки и путь " + relative + L".");
    return describe(module).fullName;
}

Str findFile(const Str& root, const Str& relative) {
    fs::path path = root;
    auto parts = relative;
    std::replace(parts.begin(), parts.end(), L'\\', L'/');
    for (auto& part : split(parts, L'/')) {
        if (part.empty() || part == L"." || part == L".." || part.find(L':') != Str::npos)
            throw Error(L"Недопустимый путь к файлу выгрузки.");
        path /= part;
        DWORD attrs = GetFileAttributesW(fileApiPath(path).c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            auto err = GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return {};
            throw XmlError(winError(err));
        }
        if (attrs & FILE_ATTRIBUTE_REPARSE_POINT)
            throw Error(L"Переход по файловой ссылке запрещён в выгрузке " + relative + L".");
    }
    return path.wstring();
}

std::optional<Target> readCache(const fs::path& path, const Str& module, bool publishing) {
    std::optional<Description> source;
    if (!module.empty()) source = describe(module);
    Xml xml(path, Index);
    auto id = fromIndex(xml, source ? &*source : nullptr, true, publishing);
    if (!source || id.empty()) return {};
    return source->target(id);
}

std::optional<Target> resolveMetadata(const Str& module, const Str& uuid, const Str& root) {
    if (!uuid.empty() && !validUuid(uuid)) throw Error(L"Нулевой или неверный UUID объекта недопустим.");
    auto source = describe(module);
    Str id = trim(root).empty() ? Str{} : readId(root, source);
    if (!uuid.empty() && !id.empty() && !ieq(uuid, id))
        throw Error(L"UUID в ссылке и в выгрузке различаются для " + source.fullName + L".");
    if (!uuid.empty()) id = lower(uuid);
    if (id.empty()) return {};
    return source.target(id);
}
}
