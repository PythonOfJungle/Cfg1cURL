#include "test.hpp"
#include "ui_internal.hpp"

namespace cfg {
namespace {
void manualFormatting() {
    auto manual = formatManual(decode(resource(ManualId)));
    check(manual.find(L"[ОбщийМодуль.Обмен.Модуль](./Config/CommonModules/Обмен/Ext/Module.bsl#L9C6)") != Str::npos);
    check(manual.find(L"~~~") == Str::npos);

    ui::Manual view(L"# Заголовок\r\n\r\n[Сайт](https://example.org)\r\n| Имя | **Пример** |\r\n"
                    L"|---|---|\r\n~~~markdown\r\n# [A](B)  \r\n~~~\r\n## Последний");
    check(view.text == L"Заголовок\n\nСайт (https://example.org)\nИмя  —  Пример\n# [A](B)  \nПоследний\n");
    check(view.chapters.size() == 2 && view.chapters.front() == 0);
    check(view.text.substr(view.chapters.back()) == L"Последний\n");
    check(view.spans.size() == 3 && view.spans[1].level == 0);
}

void editorSettings() {
    check(!ui::editableColumn(2, -1, false) && !ui::editableColumn(2, 2, false));
    check(ui::editableColumn(2, 0, false) && ui::editableColumn(2, 1, false));
    check(!ui::editableColumn(3, 1, true) && ui::editableColumn(3, 2, true));
    const Str key = L"cfg1c://server/host/Test";
    const Str other = L"cfg1c://file/C:/Bases/Test";
    auto address = Address::cluster(L"host", L"Test");
    auto rows = ui::baseRows({{L"Z", address, {}, {}}, {L"A", Address::cluster(L"HOST", L"Test"), {}, {}}},
                             {{key, L"C:\\XML"}, {other, L"C:\\Files"}});
    check(rows.size() == 2 && rows[0].fromLauncher && !rows[1].fromLauncher);
    check(rows[0].cells[0] == L"A" && rows[0].cells[2] == L"C:\\XML");
    check(rows[1].cells[1] == other);
    check(ui::parseAddress(L"  cfg1c://file/C:/Bases/Test/ ") == other);
    reject([&] { ui::parseAddress(key + L"?module=Обмен"); });
    reject([&] { ui::parseAddress(key + L"?"); });

    ui::Rows servers{{{L"SERVER:2541", L" http://debug-host:2550 ", {}}}};
    Settings original;
    original.original = R"({"Unknown":42})";
    auto candidate = ui::readForm(original, L" C:\\Bin\\1cv8.exe ", L"600", false, false, rows, servers);
    candidate.validate();
    check(candidate.original == original.original && candidate.platformPath == L"C:\\Bin\\1cv8.exe");
    check(candidate.timeoutSeconds == 600 && !candidate.loggingEnabled && candidate.xmlRoots.size() == 2);
    check(original.autoEnableHttpDebug && !candidate.autoEnableHttpDebug);
    check(candidate.debugServers.at(L"server:2541") == L"http://debug-host:2550");
    for (auto value : {L"", L"0", L"9", L"601", L"10a", L"-10", L"12345678901234567890"})
        reject([&] { ui::readForm({}, {}, value, true, true, {}, {}); });
    auto collect = [&] { return ui::readForm(original, {}, L"10", true, true, rows, servers); };
    check(collect().autoEnableHttpDebug);
    rows.push_back({{L"Своя база", key, L"C:\\Other"}});
    reject(collect);
    rows.pop_back();
    rows[0].cells[2].clear();
    check(collect().xmlRoots.size() == 1 && !collect().xmlRoots.contains(key));
    rows[1].cells[2].clear();
    reject(collect);
    rows[1].cells[1].clear();
    check(collect().xmlRoots.empty());
    servers.push_back({{L"server:2541", L"http://duplicate", {}}});
    reject(collect);
    servers[1].cells[0].clear();
    reject(collect);
    servers[1].cells[1].clear();
    check(collect().debugServers.size() == 1);
}

void linkPreview() {
    auto link = Link::parse(L"cfg1c://server/host/Test?module=Обмен&line=9&column=6"
                            L"&uuid=01234567-89ab-cdef-0123-456789abcdef&text=Проверить%20сумму");
    Settings settings;
    settings.debugServers[L"host"] = L"https://debug-host:1551";
    auto text = ui::preview(link, settings, true);
    check(text.find(L"https://debug-host:1551") != Str::npos);
    check(text.find(L"Проверить сумму") != Str::npos);
    check(text.find(L"Показаны сохранённые настройки.") != Str::npos);
    auto ready = Link::parse(text.substr(text.rfind(L'\n') + 1));
    check(ready.uuid == link.uuid && ready.line == 9 && ready.column == 6 && ready.text == link.text);
    text = ui::preview(Link::parse(L"cfg1c://file/C:/Bases/Test"), {}, false);
    check(text.find(L"Отладка") == Str::npos && text.find(L"настройки") == Str::npos);
}
} // namespace

void uiTests() {
    manualFormatting();
    editorSettings();
    linkPreview();
}
} // namespace cfg
