#include "test.hpp"

namespace cfg {
namespace {
using std::string;
using std::string_view;
constexpr auto Exe = LR"(C:\Путь с пробелами\O'Brien\Cfg1cURL.exe)";
constexpr auto Other = LR"(C:\Other\Cfg1cURL.exe)";
constexpr auto Legacy = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAACAAAAAgCAYAAABzenr0AAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAACgSURBVFhH7ZLBDYAgEATtw8QyKMTGLQmzD5ODEOCOBXzcYz6S3Z0gR3xC3IkLuIALJAL3dSbIs1nQBCwZQBGw5sAUAU2W/gu0eeojzPM9HVQBkHe0eugCIO+pdVUF2Mitj6UCQO6B5QJAbv7rBpj0jIMpAr3jgC6gGQdUAe04oAlYxgFFwDoOhgVGxgH9BkrnNahvoPS9BU3AigtsFgjxBRNC4x1t9ENCAAAAAElFTkSuQmCC";

void save(const fs::path& path, const string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << bytes;
    out.close();
    check(out.good());
}

void paths() {
    std::pair<Str, Str> modules[] = {
        {L"Ext/ManagedApplicationModule.bsl", L"МодульУправляемогоПриложения"},
        {L"Ext/OrdinaryApplicationModule.bsl", L"МодульОбычногоПриложения"},
        {L"Ext/ExternalConnectionModule.bsl", L"МодульВнешнегоСоединения"},
        {L"Ext/SessionModule.bsl", L"МодульСеанса"},
        {L"CommonModules/Обмен/Ext/Module.bsl", L"ОбщийМодуль.Обмен.Модуль"},
        {L"CommonCommands/Ввод/Ext/CommandModule.bsl", L"ОбщаяКоманда.Ввод.МодульКоманды"},
        {L"CommonForms/Поиск/Ext/Form/Module.bsl", L"ОбщаяФорма.Поиск.Форма"},
        {L"HTTPServices/Прием/Ext/Module.bsl", L"HTTPСервис.Прием.Модуль"},
        {L"WebServices/Прием/Ext/Module.bsl", L"WebСервис.Прием.Модуль"},
        {L"Catalogs/Товары/Ext/ObjectModule.bsl", L"Справочник.Товары.МодульОбъекта"},
        {L"Documents/Заказ/Ext/ManagerModule.bsl", L"Документ.Заказ.МодульМенеджера"},
        {L"InformationRegisters/Цены/Ext/RecordSetModule.bsl", L"РегистрСведений.Цены.МодульНабораЗаписей"},
        {L"Constants/Курс/Ext/ValueManagerModule.bsl", L"Константа.Курс.МодульМенеджераЗначения"},
        {L"Documents/Заказ/Forms/Список/Ext/Form/Module.bsl", L"Документ.Заказ.Форма.Список.Форма"},
        {L"Documents/Заказ/Commands/Печать/Ext/CommandModule.bsl", L"Документ.Заказ.Команда.Печать.МодульКоманды"}
    };
    for (auto& [file, name] : modules) {
        check(moduleFromFile(file) == name);
        std::replace(file.begin(), file.end(), L'/', L'\\');
        check(moduleFromFile(file) == name);
    }
    for (auto invalid : {L"../Ext/Module.bsl", L"CommonModules/A.B/Ext/Module.bsl", L"CommonForms/Форма/Ext/Other/Module.bsl",
                         L"Enums/Режим/Ext/ObjectModule.bsl", L"CommonModules/A/Other/Module.bsl",
                         L"Catalogs/Типы/Forms/Вид/Ext/Module.bsl", L"Ext/SessionModule.txt", L"Sequences/A/Ext/ManagerModule.bsl"})
        reject([&] { moduleFromFile(invalid); });
}

void metadata(const fs::path& folder) {
    const Str id = L"9439cb56-6110-4a05-acf4-d71c028398ba", child = L"4d23589e-82bb-4263-b540-3212390d4c12";
    const auto root = folder.wstring();
    auto resolve = [&](const Str& name) { return resolveMetadata(name, {}, root).value(); };
    auto common = [&](const Target& t) {
        check(t.fullName == L"ОбщийМодуль.Обмен.Модуль" && t.objectId == id &&
              t.propertyId == L"d5963243-262e-4398-b4d7-fb16d06484f6" && t.extId == 0);
    };
    common(resolveMetadata(L"Обмен", id, {}).value());
    auto deep=folder/Str(105,L'x')/Str(110,L'y')/L"XML";
    auto file=fileApiPath(deep/L"CommonModules"/L"Обмен.xml");
    check(file.native().starts_with(LR"(\\?\)"));
    check(fileApiPath(file).native()==file.native());
    save(file,utf8(L"<MetaDataObject><CommonModule uuid='"+id+
        L"'><Properties><Name>Обмен</Name></Properties></CommonModule></MetaDataObject>"));
    common(resolveMetadata(L"Обмен",{},fullPath(deep.native())).value());
    fs::remove(file);
    fs::remove(file.parent_path());
    fs::remove(file.parent_path().parent_path());
    fs::remove(file.parent_path().parent_path().parent_path());
    common(resolveMetadata(L"Обмен", upper(id), root).value());
    check(!resolveMetadata(L"Обмен", {}, root));
    check(commonObject(L"Обмен") == L"ОбщийМодуль.Обмен");
    check(commonObject(L"МодульСеанса").empty());
    check(commonObject(L"Справочник.Имя.МодульОбъекта").empty());
    auto index = folder / L"ConfigDumpInfo.xml";
    auto xml = L"<ConfigDumpInfo xmlns='http://v8.1c.ru/8.3/xcf/dumpinfo'><ConfigVersions>"
        L"<Metadata name='Configuration.Тест.Модуль' id='" + child + L".6'/>"
        L"<Metadata name='Configuration.Тест' id='" + id + L"'/>"
        L"<Metadata xmlns='other' name='CommonModule.Обмен' id='" + child + L"'/>"
        L"<Metadata name='CommonModule.Обмен' id='" + id + L"'/>"
        L"<Metadata name='Document.Заказ' id='" + id + L"'>"
        L"<Metadata name='Document.Заказ.Command.Печать' id='" + child + L"'/></Metadata>"
        L"<Metadata name='Document.Заказ.Form.Список' id='" + child + L"'/>"
        L"</ConfigVersions></ConfigDumpInfo>";
    save(index, utf8(xml));
    common(resolve(L"Обмен"));
    common(readCache(index, L"Обмен", true).value());
    check(resolve(L"МодульУправляемогоПриложения").objectId == id);
    check(resolve(L"Документ.Заказ.Команда.Печать.МодульКоманды").objectId == child);
    check(resolve(L"Документ.Заказ.Форма.Список.Форма").objectId == child);
    check(!resolveMetadata(L"Другой", {}, root));
    auto duplicate = xml;
    duplicate.insert(duplicate.find(L"</ConfigVersions>"), L"<Metadata name='CommonModule.оБмЕн' id='" + child + L"'/>");
    save(index, utf8(duplicate));
    reject([&] { readCache(index, {}, true); });
    reject([&] { readCache(index, L"Обмен"); });
    reject([&] { resolveMetadata(L"Обмен", {}, root); });
    save(index, utf8(L"<ConfigDumpInfo><Metadata name='Configuration.Тест' id='" + id +
        L"'/><Metadata name='Document.Заказ.Form.Список' id='" + id +
        L"'/><Metadata name='Document.Заказ.form.Список' id='" + child + L"'/></ConfigDumpInfo>"));
    reject([&] { readCache(index, {}, true); });
    reject([&] { resolveMetadata(L"Документ.Заказ.Форма.Список.Форма", {}, root); });
    auto otherRoot = xml;
    otherRoot.insert(otherRoot.find(L"</ConfigVersions>"), L"<Metadata name='Configuration.Другая' id='" + child + L"'/>");
    save(index, utf8(otherRoot));
    reject([&] { readCache(index, {}, true); });
    reject([&] { readCache(index, L"Обмен"); });
    reject([&] { resolveMetadata(L"Обмен", {}, root); });
    save(index, utf8(xml.substr(0, xml.size() - 3)));
    reject([&] { resolveMetadata(L"Обмен", {}, root); });
    save(index, utf8(L"<ConfigDumpInfo><Metadata name='CommonModule.Обмен' id='" + id + L"'/></ConfigDumpInfo>"));
    common(resolve(L"Обмен"));
    reject([&] { readCache(index, L"Обмен"); });
    save(index, "\xff\xfe"s + string(reinterpret_cast<const char*>(xml.data()), xml.size() * sizeof(wchar_t)));
    common(readCache(index, L"Обмен").value());
    auto write = [&](const fs::path& file, const Str& body) {
        save(folder / file, utf8(L"<MetaDataObject xmlns='http://v8.1c.ru/8.3/MDClasses'>" + body + L"</MetaDataObject>"));
    };
    auto module = L"CommonModules/Обмен.xml";
    write(module, L"<CommonModule uuid='" + id + L"'><Properties><Name>Обмен</Name></Properties></CommonModule>");
    common(resolve(L"ОбщийМодуль.Обмен.Модуль"));
    common(resolve(L"ОбщийМодуль.Обмен"));
    reject([&] { resolveMetadata(L"Обмен", child, root); });
    reject([&] { resolveMetadata(L"Обмен", L"00000000-0000-0000-0000-000000000000", {}); });
    write(L"Configuration.xml", L"<Configuration uuid='" + id + L"'/>");
    check(resolve(L"МодульУправляемогоПриложения").objectId == id);
    check(resolve(L"МодульСеанса").propertyId == L"9b7bbbae-9771-46f2-9e4d-2489e0ffc702");
    write(L"Documents/Заказ.xml", L"<Document uuid='" + id + L"'><Properties><Name>Заказ</Name></Properties>"
        L"<ChildObjects><Command uuid='" + id + L"'><Properties><Name>Проверить</Name></Properties></Command>"
        L"<Command uuid='" + child + L"'><Properties><Name>Печать</Name></Properties></Command></ChildObjects>"
        L"</Document>");
    check(resolve(L"Документ.Заказ.МодульОбъекта").propertyId == L"a637f77f-3840-441d-a1c3-699c8c5cb7e0");
    check(resolve(L"Документ.Заказ.МодульМенеджера").propertyId == L"d1b64a2c-8078-4982-8190-8f81aefda192");
    check(resolve(L"Документ.Заказ.Команда.Печать.МодульКоманды").objectId == child);
    reject([&] { resolve(L"Документ.Заказ.Команда.Другая.МодульКоманды"); });
    write(L"Documents/Заказ.xml", L"<Document uuid='" + id + L"'><Properties><Name>Заказ</Name></Properties>"
        L"<ChildObjects/><ChildObjects><Command uuid='" + child +
        L"'><Properties><Name>Печать</Name></Properties></Command></ChildObjects></Document>");
    reject([&] { resolve(L"Документ.Заказ.Команда.Печать.МодульКоманды"); });
    for (auto props : {L"<Properties><Name>Другая</Name><Name>Печать</Name></Properties>",
                       L"<Properties/><Properties><Name>Печать</Name></Properties>"}) {
        write(L"Documents/Заказ.xml", L"<Document uuid='" + id + L"'><Properties><Name>Заказ</Name></Properties>"
            L"<ChildObjects><Command uuid='" + child + L"'>" + props + L"</Command></ChildObjects></Document>");
        reject([&] { resolveMetadata(L"Документ.Заказ.Команда.Печать.МодульКоманды", {}, root); });
    }
    reject([&] { resolve(L"Документ.Заказ.МодульНабораЗаписей"); });
    check(resolveMetadata(L"РегистрСведений.Цены.МодульНабораЗаписей", id, {})->propertyId == L"9f36fd70-4bf4-47f6-b235-935f73aab43f");
    check(resolveMetadata(L"ХранилищеНастроек.Отчеты.МодульМенеджера", id, {})->propertyId == L"0c8cad23-bf8c-468e-b49e-12f1927c048b");
    write(L"Documents/Заказ/Forms/Список.xml",
          L"<Form uuid='" + child + L"'><Properties><Name>Список</Name><FormType>Managed</FormType></Properties></Form>");
    auto form = resolve(L"Документ.Заказ.Форма.Список.Форма");
    check(form.extId == 1 && form.objectId == child && form.propertyId == L"32e087ab-1491-49b6-aba7-43571b41ac2b");
    write(L"Documents/Заказ/Forms/Список.xml",
          L"<Form uuid='" + child + L"'><Properties><Name>Список</Name><FormType>Ordinary</FormType>"
          L"<FormType>Managed</FormType></Properties></Form>");
    reject([&] { resolveMetadata(L"Документ.Заказ.Форма.Список.Форма", {}, root); });
    write(L"CommonForms/Обычная.xml",
          L"<CommonForm uuid='" + id + L"'><Properties><Name>Обычная</Name><FormType>Ordinary</FormType></Properties></CommonForm>");
    reject([&] { resolve(L"ОбщаяФорма.Обычная.Форма"); });
    for (auto invalid : {L"../Файл", L"ОбщийМодуль.Обмен:поток.Модуль", L"..\\Имя", L"CON", L"lpt2", L"COM0",
                         L"ОбщийМодуль..Модуль", L"123", L"Справочник.С.МодульМенеджераЗначения"})
        reject([&] { resolveMetadata(invalid, id, {}); });
    write(module, L"<CommonModule uuid='" + child + L"'><Properties><Name>Обмен</Name></Properties></CommonModule>");
    check(resolve(L"Обмен").objectId == child);
    write(module, L"<CommonModule uuid='" + child + L"'><Properties><Name>Другой</Name></Properties></CommonModule>");
    reject([&] { resolve(L"Обмен"); });
    for (auto props : {L"<Properties><Name>Чужой</Name><Name>Обмен</Name></Properties>",
                       L"<Properties><Name/><Name>Обмен</Name></Properties>",
                       L"<Properties/><Properties><Name>Обмен</Name></Properties>"}) {
        write(module, L"<CommonModule uuid='" + child + L"'>" + props + L"</CommonModule>");
        reject([&] { resolveMetadata(L"Обмен", {}, root); });
    }
    write(module, L"<CommonModule uuid='" + id + L"'><Properties><Name>Обмен</Name></Properties></CommonModule>"
        L"<CommonModule uuid='" + child + L"'><Properties><Name>Обмен</Name></Properties></CommonModule>");
    reject([&] { resolveMetadata(L"Обмен", {}, root); });
    save(folder / L"Configuration.xml", utf8(L"<!DOCTYPE MetaDataObject><MetaDataObject><Configuration uuid='" + id + L"'/></MetaDataObject>"));
    reject([&] { resolve(L"МодульСеанса"); });
    save(folder / L"Configuration.xml", utf8(L"<MetaDataObject><Configuration uuid='" + id + L"'/>"));
    reject([&] { resolve(L"МодульСеанса"); });
}

void icons() {
    auto group = FindResourceW(nullptr, MAKEINTRESOURCEW(IconId), RT_GROUP_ICON);
    check(group != nullptr);
    auto data = static_cast<const BYTE*>(LockResource(LoadResource(nullptr, group)));
    constexpr int sizes[] = {16,20,24,28,30,32,36,40,44,48,56,60,64,72,80,96,112,128,144,160,192,224,256};
    check(data && SizeofResource(nullptr, group) >= 6 + 14 * std::size(sizes));
    check(data[2] == 1 && data[4] == std::size(sizes));
    for (size_t i = 0; i < std::size(sizes); ++i) {
        auto entry = data + 6 + 14 * i;
        check(entry[0] == sizes[i] % 256 && entry[1] == sizes[i] % 256);
        auto frame = FindResourceW(nullptr, MAKEINTRESOURCEW(entry[12] + (entry[13] << 8)), RT_ICON);
        check(frame && SizeofResource(nullptr, frame) >= 24);
        auto png = static_cast<const BYTE*>(LockResource(LoadResource(nullptr, frame)));
        check(png && png[0] == 0x89 && png[1] == 'P');
        check(png[18] * 256 + png[19] == sizes[i] && png[22] * 256 + png[23] == sizes[i]);
    }
}

void registration(const fs::path& home) {
    auto path = home / L"config.toml", skill = home / L"skills/cfg1curl/SKILL.md";
    auto change = [&](bool enable, const Str& exe = Exe) { changeCodex(enable, path.wstring(), exe); };
    auto config = [&] { return readLocal(path).value(); };
    string before = "\xef\xbb\xbf# конфигурация 🐈\r\nnote = '''\r\n[desktop.custom_file_handlers.cfg1curl]\r\n'''\r\n"
        "[desktop.open-in-target-preferences]\r\nglobal = 'fileManager'\r\n"
        "[desktop.open-in-target-preferences.perPath]\r\n'C:\\Other' = 'other'  # оставить\r\n";
    string after = "\r\n# text\r\n[projects.'C:\\Данные']\r\nother = true\r\n";
    save(path, before);
    change(true);
    auto added = config(), body = readLocal(skill).value();
    check(added.starts_with(before) && added.find("json_argument") != string::npos);
    check(body.find("O''Brien") != string::npos && body.find("@@CFG1CURL_EXE@@") == string::npos);
    auto icon = added.find("data:image/png;base64,");
    check(icon != string::npos);
    auto length = added.find('"', icon) - icon;
    check(sha256(added.substr(icon, length)) == L"B27049732152061BD3B632E1BBEBFFBE9ABBA7915DACD54BFB7DB44441DFD67D");
    auto old = string(added).replace(icon, length, Legacy);
    auto comment = "# "s + Legacy + "\r\n";
    save(path, old + after + comment);
    change(true);
    check(config() == added + after + comment);
    save(path, old);
    reject([&] { change(true, Other); });
    change(false);
    check(config() == before && !fs::exists(skill));
    save(path, string(added).replace(icon, length, "custom.png"));
    reject([&] { change(true); });
    reject([&] { change(false); });
    save(path, string(added).replace(added.find("--codex"), 7, "--edited"));
    reject([&] { change(false); });
    save(path, added + after);
    change(true);
    change(false, Other);
    check(config() == added + after && readLocal(skill) == body);
    reject([&] { change(true, Other); });
    change(false);
    check(config() == before + after);
    save(path, added.substr(0, added.size() - 2));
    change(false);
    check(config() == before);
    for (string initial : {"", "a = 'b'"}) {
        save(path, initial);
        change(true);
        change(false);
        check(config() == (initial.empty() ? "" : initial + "\n"));
    }
    for (string invalid : {"[invalid", "# \xff", "desktop = 1", "key+test = 1", "верх = 1", "float = 0x1.2p1",
                           "\"key+test\".a = 1\nkey+test.b = 2", "['ключ'.a]\n[ключ.b]"}) {
        save(path, invalid);
        reject([&] { change(true); });
        check(config() == invalid && !fs::exists(skill));
    }
    save(path, before + after);
    change(true, LR"(C:\D’Arcy\Cfg1cURL.exe)");
    check(readLocal(skill)->find(R"('C:\D’’Arcy\Cfg1cURL.exe')") != string::npos);
    change(false, LR"(C:\D’Arcy\Cfg1cURL.exe)");
    save(skill, "old\n\n<!-- Cfg1cURL SHA256 7BC0FE222B0D31F74E388665E3A5FC438AF9AF79AE0785707F61AC94D123EF3A -->\n");
    change(true);
    check(readLocal(skill) == body);
    check(selectProject(L"C:\\B", false, path.wstring(), Exe));
    check(config().starts_with(before) && config().find(after) != string::npos);
    check(!selectProject(L"c:\\b", false, path.wstring(), Exe));
    reject([&] { selectProject(L"C:\\Other", false, path.wstring(), Exe); });
    check(selectProject(L"C:\\Other", true, path.wstring(), Exe));
    check(config().find("'C:\\Other' = \"custom:cfg1curl\"  # оставить") != string::npos);
    change(false);
    check(!fs::exists(skill) && config().find("custom:cfg1curl") == string::npos);
    check(config().find("global = 'fileManager'") != string::npos && config().find(after) != string::npos);
    // Deny replacement of config.toml and check that the skill write is rolled back.
    auto lock = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    check(lock != INVALID_HANDLE_VALUE);
    reject([&] { change(true); });
    CloseHandle(lock);
    check(!fs::exists(skill));
    change(true);
    save(skill, body + "edited");
    reject([&] { change(true); });
    change(false);
    check(readLocal(skill) == body + "edited" && config().find("json_argument") == string::npos);
}

void preferences(const fs::path& home) {
    auto path = home / L"config.toml";
    for (string prefs : {
        R"(perPath.'C:\A' = 'other'
perPath.'C:\X' = 'untouched')",
        R"(perPath = { 'C:\X' = 'untouched', 'C:\A' = 'other' })",
        R"(perPath = { 'C:\A' = 'other', 'C:\X' = 'untouched' })",
        R"(perPath = { 'C:\X' = 'untouched', 'C:/A/' = 'other', 'C:\Проект.🐈' = 'другой' })",
        "perPath = {}",
        R"(open-in-target-preferences = { global = 'custom:cfg1curl', perPath = { 'C:\X' = 'untouched', 'C:\A' = 'other' } })",
        R"(open-in-target-preferences = { global = 'custom:cfg1curl' })",
        R"(open-in-target-preferences = { perPath.'C:\A' = 'other', global = 'fileManager' })",
        R"([desktop.'open-in-target-preferences'.perPath]
'C:\A' = 'other'
'C:\X' = 'untouched')"
    }) {
        string prefix = prefs.starts_with("open-in") ? "[desktop]\n" :
            "[\"desktop\".open-in-target-preferences]\n\"global\" = 'custom:cfg1curl'\n";
        save(path, prefix + prefs + "\n[projects]\nother = 'unchanged'\n");
        changeCodex(true, path.wstring(), Exe);
        check(selectProject(L"C:\\A", true, path.wstring(), Exe));
        check(selectProject(L"C:\\B", false, path.wstring(), Exe));
        check(!selectProject(L"C:\\B", false, path.wstring(), Exe));
        changeCodex(false, path.wstring(), Exe);
        auto result = readLocal(path).value();
        check(result.find("cfg1curl") == string::npos && result.find("other = 'unchanged'") != string::npos);
        if (prefs.find("untouched") != string::npos) check(result.find(R"('C:\X' = 'untouched')") != string::npos);
        if (prefs.find("Проект") != string::npos) check(result.find(R"('C:\Проект.🐈' = 'другой')") != string::npos);
    }
    // TOML 1.1 permits comment lines and trailing commas in an inline table.
    string modern = R"toml(clock = 18:20
text = "\x41\e"
"Имя+" = "🐈"
desktop.open-in-target-preferences = {
   global = "custom:cfg1curl", # общая настройка
   perPath = {
       'C:\X' = 'untouched',
       # не удалять
       'C:\A' = "other", # редактор
   },
}
)toml";
    save(path, modern);
    changeCodex(true, path.wstring(), Exe);
    check(selectProject(L"C:\\A", true, path.wstring(), Exe));
    check(selectProject(L"C:\\B", false, path.wstring(), Exe));
    changeCodex(false, path.wstring(), Exe);
    auto content = readLocal(path).value();
    check(content.find("cfg1curl") == string::npos && content.find("'C:\\X' = 'untouched'") != string::npos);
    for (auto part : {"# не удалять", "# общая настройка", "# редактор", R"(text = "\x41\e")", "clock = 18:20"})
        check(content.find(part) != string::npos);
    // Dotted assignments may start at the root and contain dots in their quoted project keys.
    save(path, R"("desktop".open-in-target-preferences.'perPath'.'C:\A.B' = 'fileManager'
'desktop.open-in-target-preferences.perPath'.'C:\A' = 'custom:cfg1curl'
)");
    changeCodex(true, path.wstring(), Exe);
    check(selectProject(L"C:\\A", false, path.wstring(), Exe));
    changeCodex(false, path.wstring(), Exe);
    auto kept = readLocal(path).value();
    check(kept.find("'C:\\A.B' = 'fileManager'") != string::npos);
    check(kept.find("'desktop.open-in-target-preferences.perPath'.'C:\\A' = 'custom:cfg1curl'") != string::npos);
}
}

void integrationTests() {
    TempDir temp;
    paths();
    metadata(temp.path / L"Данные");
    icons();
    registration(temp.path / L"Codex");
    auto deep=temp.path/Str(100,L'a')/Str(100,L'b')/L"Home";
    auto config=(deep/L"config.toml").wstring();
    changeCodex(true,config,Exe);
    check(readLocal(deep/L"skills"/L"cfg1curl"/L"SKILL.md").has_value());
    changeCodex(false,config,Exe);
    check(!readLocal(deep/L"skills"/L"cfg1curl"/L"SKILL.md"));
    fs::remove_all(fileApiPath(deep));
    fs::remove(fileApiPath(deep.parent_path()));
    preferences(temp.path / L"Preferences");
}
}
