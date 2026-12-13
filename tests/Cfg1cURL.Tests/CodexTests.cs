using System.Text;
using System.Text.Json;
using Cfg1cURL;

namespace Cfg1cURL.Tests;

internal static class CodexTests
{
    private static void Check(bool ok, [System.Runtime.CompilerServices.CallerArgumentExpression(nameof(ok))] string? test = null)
    {
        if (!ok) throw new Exception(test);
    }

    private static void Reject<T>(Action action) where T : Exception
    {
        try { action(); }
        catch (T) { return; }
        throw new Exception($"Expected {typeof(T).Name}");
    }

    public static void Run()
    {
        var root = Directory.CreateTempSubdirectory("Cfg1cURL-Codex-");
        try
        {
            Paths();
            Requests(root.FullName);
            Registration(root.FullName);
            Check(DesignerWindow.MayActivate(110, 110, 120));
            Check(DesignerWindow.MayActivate(120, 110, 120));
            Check(!DesignerWindow.MayActivate(130, 110, 120));
            Check(DesignerWindow.MayActivate(130, null, 120));
            Check(DesignerWindow.MayActivate(Environment.ProcessId, 110, 120));
            Check(DesignerWindow.MayRetry(150, 150));
            Check(!DesignerWindow.MayRetry(150, 151));
            Check(!DesignerWindow.MayRetry(null, null));
        }
        finally { root.Delete(true); }
    }

    private static void Paths()
    {
        var modules = new Dictionary<string, string>
        {
            ["Ext/ManagedApplicationModule.bsl"] = "МодульУправляемогоПриложения",
            ["Ext/OrdinaryApplicationModule.bsl"] = "МодульОбычногоПриложения",
            ["Ext/ExternalConnectionModule.bsl"] = "МодульВнешнегоСоединения",
            ["Ext/SessionModule.bsl"] = "МодульСеанса",
            ["CommonModules/Обмен/Ext/Module.bsl"] = "ОбщийМодуль.Обмен.Модуль",
            ["CommonCommands/Ввод/Ext/CommandModule.bsl"] = "ОбщаяКоманда.Ввод.МодульКоманды",
            ["CommonForms/Поиск/Ext/Form/Module.bsl"] = "ОбщаяФорма.Поиск.Форма",
            ["HTTPServices/Прием/Ext/Module.bsl"] = "HTTPСервис.Прием.Модуль",
            ["WebServices/Прием/Ext/Module.bsl"] = "WebСервис.Прием.Модуль",
            ["Catalogs/Товары/Ext/ObjectModule.bsl"] = "Справочник.Товары.МодульОбъекта",
            ["Documents/Заказ/Ext/ManagerModule.bsl"] = "Документ.Заказ.МодульМенеджера",
            ["InformationRegisters/Цены/Ext/RecordSetModule.bsl"] = "РегистрСведений.Цены.МодульНабораЗаписей",
            ["Constants/Курс/Ext/ValueManagerModule.bsl"] = "Константа.Курс.МодульМенеджераЗначения",
            ["Documents/Заказ/Forms/Список/Ext/Form/Module.bsl"] = "Документ.Заказ.Форма.Список.Форма",
            ["Documents/Заказ/Commands/Печать/Ext/CommandModule.bsl"] = "Документ.Заказ.Команда.Печать.МодульКоманды"
        };
        foreach (var (file, name) in modules)
            Check(Metadata.ModuleFromFile(file.Replace('/', '\\')) == name);
        foreach (var file in new[] { "../Ext/Module.bsl", "CommonModules/A.B/Ext/Module.bsl",
                 "CommonForms/Форма/Ext/Other/Module.bsl", "Enums/Режим/Ext/ObjectModule.bsl",
                 "CommonModules/A/Other/Module.bsl", "Catalogs/Типы/Forms/Вид/Ext/Module.bsl", "Ext/SessionModule.txt" })
            Reject<ArgumentException>(() => Metadata.ModuleFromFile(file));
    }

    private static void Requests(string tmp)
    {
        var root = Path.Combine(tmp, "Код проекта");
        var path = Path.Combine(root, @"CommonModules\Обмен\Ext\Module.bsl");
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, "");
        var settings = new Settings();
        const string key = "cfg1c://server/host/db";
        const string other = "cfg1c://file/C:/Bases/Test";
        settings.XmlRoots.Add(key, root + "\\");
        var input = CodexHandler.Parse(JsonSerializer.Serialize(new
        {
            target = CodexHandler.Target, path = "/" + path.Replace('\\', '/'), appPath = (string?)null,
            location = new { line = 9, column = 6 }
        }));
        Check(input.Path == path);
        Check(CodexHandler.Resolve(input, settings, null) is
            { Module: "ОбщийМодуль.Обмен.Модуль", Line: 9, Column: 6, Address.Key: key });
        Check(CodexHandler.Resolve(input with { Location = null }, settings, null)?.Line == null);
        Check(CodexHandler.Resolve(input with { Path = path + ".md" }, settings, null) == null);
        Check(CodexHandler.Resolve(input with { Path = path.Replace(root, root + "2") }, settings, null) == null);
        Check(CodexHandler.Resolve(input, new(), null) == null);
        settings.XmlRoots.Add(other, tmp);
        Check(CodexHandler.Resolve(input, settings, null)?.Address.Key == key);
        settings.XmlRoots[other] = root.ToUpperInvariant();
        Reject<InvalidOperationException>(() => CodexHandler.Resolve(input, settings, null));
        Reject<OperationCanceledException>(() => CodexHandler.Resolve(input, settings, _ => null));
        Check(CodexHandler.Resolve(input, settings, keys => keys.Single(k => k == other))?.Address.Key == other);
        Reject<InvalidOperationException>(() => CodexHandler.Resolve(input, settings, _ => "cfg1c://server/host/unrelated"));
        Reject<ArgumentException>(() => CodexHandler.Parse("{"));
        Reject<ArgumentException>(() => CodexHandler.Parse("{}"));
        Reject<ArgumentException>(() => CodexHandler.Parse(JsonSerializer.Serialize(input with { Target = "other" })));
        foreach (var invalid in new[] { "local.bsl", @"C:\file:stream", @"\\?\C:\file", @"C:\test""name" })
            Reject<ArgumentException>(() => CodexHandler.Parse(JsonSerializer.Serialize(input with { Path = invalid })));
        foreach (var position in new CodexHandler.Position[] { new(0, 1), new(1, -3), new(1, 100000), new(10000000, 1) })
        {
            var request = CodexHandler.Parse(JsonSerializer.Serialize(input with { Location = position }));
            Reject<ArgumentException>(() => CodexHandler.Resolve(request, settings, null));
            Check(CodexHandler.Resolve(request, new Settings(), null) == null);
            Check(CodexHandler.Resolve(request with { Path = path + ".js" }, settings, null) == null);
        }
    }

    private static void Registration(string tmp)
    {
        const string exe = @"C:\Путь с пробелами\O'Brien\Cfg1cURL.exe";
        const string alt = @"C:\Other\Cfg1cURL.exe";
        const string before = "# конфигурация 🐈\r\nnote = '''\r\n[desktop.custom_file_handlers.cfg1curl]\r\n'''\r\n" +
            "[desktop.open-in-target-preferences]\r\nglobal = 'fileManager'\r\n" +
            "[desktop.open-in-target-preferences.perPath]\r\n'C:\\Other' = 'other'\r\n";
        const string after = "\r\n# text\r\n[projects.'C:\\Данные']\r\nother = true\r\n";
        var added = CodexRegistration.Edit(before, exe, true);
        Check(added.StartsWith(before) && added.Contains("json_argument"));
        Check(CodexRegistration.Edit(added, exe, true) == added);
        Check(CodexRegistration.Edit(added, alt, false) == added);
        Reject<InvalidOperationException>(() => CodexRegistration.Edit(added, alt, true));
        var modified = added.Replace("--codex", "--edited");
        Reject<InvalidOperationException>(() => CodexRegistration.Edit(modified, exe, false));
        Check(CodexRegistration.Edit(added + after, exe, false) == before + after);
        Check(CodexRegistration.Edit(added.TrimEnd(), exe, false) == before);
        var single = CodexRegistration.Edit("a = 'b'", exe, true);
        Check(CodexRegistration.Edit(single, exe, false) == "a = 'b'\n");
        var selected = added.Replace("'C:\\Other'", "'C:\\Project' = 'custom:cfg1curl'\r\n'C:\\Other'");
        Check(CodexRegistration.Edit(selected, exe, false) == before);
        Check(CodexRegistration.Edit(CodexRegistration.Edit("", exe, true), exe, false) == "");
        string file = Path.Combine(tmp, "config.toml");
        File.WriteAllText(file, before, Encoding.UTF8);
        var initialBytes = File.ReadAllBytes(file);
        CodexRegistration.Change(file, exe, true);
        CodexRegistration.Change(file, exe, false);
        Check(File.ReadAllBytes(file).SequenceEqual(initialBytes));
        File.WriteAllText(file, "[invalid");
        Reject<InvalidOperationException>(() => CodexRegistration.Change(file, exe, true));
        Check(File.ReadAllText(file) == "[invalid");
    }
}
