namespace Cfg1cURL.Tests;

internal static class LauncherTests
{
    public static void Run()
    {
        string[] lines =
        [
            "[Папка]", "ID=1",
            "[Учебная база]", "Connect=Srvr=\"node:2541\";Ref=\"MyBase\";",
            "WA=1", "Version=8.3", "DefaultVersion=8.5.1.1529",
            "AdditionalParameters=/N \"Тест Имя\" /P \"dummy = a&b\" /ConfigurationRepositoryF \"tcp://example.invalid/repo\" " +
            "/ConfigurationRepositoryN \"User 1\" /ConfigurationRepositoryP \"dummy-2\" /Execute bad.epf /LoadCfg wrong.cf /Proxy proxy /NoProxy",
            "[Другая]", "Connect=Srvr=\"node\";Ref=\"MyBase\";", "WA=0",
            "AdditionalParameters=/NOther /P\"test password\" /WA+",
            "[Файл]", @"Connect=File=""C:\Test Bases\Main"";", "WA=0",
            "[Веб]", "Connect=Ws=\"https://example.invalid\";"
        ];
        var entries = Infobases.Read(lines);
        Assert(entries.Count == 3 && entries[0].Version == "8.5.1.1529", "Регистрация и версия");
        var address = BaseAddress.Cluster("NODE:2541", "myBase");
        var file = BaseAddress.File(@"C:\Test Bases\Main\");
        var actual = Infobases.Authorization(address, lines);
        string[] expected =
        [
            "/WA+", "/N", "Тест Имя", "/P", "dummy = a&b",
            "/ConfigurationRepositoryF", "tcp://example.invalid/repo",
            "/ConfigurationRepositoryN", "User 1", "/ConfigurationRepositoryP", "dummy-2"
        ];
        Assert(actual.SequenceEqual(expected), "Белый список параметров входа");
        Assert(Infobases.Authorization(BaseAddress.Cluster("node", "MyBase"), lines)
            .SequenceEqual(["/WA+", "/N", "Other", "/P", "test password"]), "Слитные значения и явный /WA+");
        Assert(Infobases.Authorization(file, lines).SequenceEqual(["/WA-"]), "WA для файловой базы");
        string[] attached =
        [
            "[Привязанная]", @"Connect=File=""C:\Test Bases\Main"";",
            "AdditionalParameters=/ConfigurationRepositoryN \"User 1\" /ConfigurationRepositoryP \"dummy-2\""
        ];
        Assert(Infobases.Authorization(file, attached).SequenceEqual(
            ["/ConfigurationRepositoryN", "User 1", "/ConfigurationRepositoryP", "dummy-2"]), "Параметры привязанного хранилища");
        Assert(Infobases.Authorization(BaseAddress.Cluster("other", "MyBase"), lines).Count == 0, "Другой сервер");
        Assert(Infobases.Authorization(BaseAddress.Cluster("node:1541", "MyBase"), lines).Count == 0, "Другой порт");
        Assert(entries[0].ToString() == "Учебная база", "Представление записи");
        IReadOnlyList<string> Parse(string additional) =>
            Infobases.Authorization(address, ["[Тест]", lines[3], "AdditionalParameters=" + additional]);
        Assert(Parse("/N\"oProxy user\" /P\"rofile123\" /NoSplash /Profile data")
            .SequenceEqual(["/N", "oProxy user", "/P", "rofile123"]), "Имена со сходными префиксами");
        Assert(Parse("/NoSplash /NoProxy /Profile\"test\" /Proxy \"proxy\" /Proxy=server /Profile:foo").Count == 0,
            "Посторонние параметры");
        Assert(Parse("/NoProxyUser /Profile123").SequenceEqual(["/N", "oProxyUser", "/P", "rofile123"]),
            "Слитные значения с совпадающими префиксами");
        Assert(Parse("/N /WA+ /P /ConfigurationRepositoryN \"User 1\" /ConfigurationRepositoryP -Other")
            .SequenceEqual(["/WA+", "/ConfigurationRepositoryN", "User 1"]), "Пропущенные значения");
        Assert(Parse("/N\"\" /P\"\" /ConfigurationRepositoryF\"tcp://example.invalid/repo\"")
            .SequenceEqual(["/ConfigurationRepositoryF", "tcp://example.invalid/repo"]), "Пустые слитные значения");
        Assert(Parse("/N \"Имя /N\" /P \"abc\\\"xyz\"").SequenceEqual(["/N", "Имя /N", "/P", "abc\"xyz"]),
            "Кавычки внутри значения");
        AssertThrows(() => Parse("/N \"не завершено /P dummy"), "Незакрытые кавычки");
        AssertThrows(() => Infobases.Authorization(address, lines.Concat(lines)), "Дублирование записи");
        AssertThrows(() => Launcher.SelectExecutable(@"C:\app.exe", null), "Запрет подмены имени программы");

        void Check(string modeAndArguments, BaseAddress? wanted)
        {
            var found = Launcher.AddressFromCommand("\"C:\\Program Files\\1cv8.exe\" " + modeAndArguments, entries);
            Assert(string.Equals(found?.Key, wanted?.Key, StringComparison.OrdinalIgnoreCase), "Определение базы по процессу");
        }

        Check("DESIGNER /IBName \"Учебная база\"", address);
        var moved = Infobases.Read(["[Демо]", @"Connect=File=""C:\Bases\New"";"]);
        const string named = "1cv8.exe DESIGNER /IBName Демо";
        string list = Path.GetTempFileName();
        try
        {
            File.WriteAllLines(list, ["[Демо]", @"Connect=File=""C:\Bases\New"";"]);
            bool Confirm(string title, BaseAddress db) => Infobases.ConfirmName(DateTime.UtcNow.AddSeconds(1), title, db, list);
            Assert(Launcher.AddressFromCommand(named, moved, (title, db) =>
                Infobases.ConfirmName(DateTime.UtcNow.AddMinutes(-1), title, db, list)) == null, "Список менялся после запуска");
            Assert(Launcher.AddressFromCommand(named, moved, Confirm)?.Name == @"C:\Bases\New", "Список не менялся");
            File.WriteAllLines(list, ["[Демо]", @"Connect=File=""C:\Bases\Other"";"]);
            Assert(Launcher.AddressFromCommand(named, moved, Confirm) == null, "Устаревший снимок списка");
        }
        finally { File.Delete(list); }
        Assert(Launcher.AddressFromCommand(named + @" /FC:\Bases\Old", moved, (_, _) => false)?.Name ==
            @"C:\Bases\Old", "Прямой адрес не зависит от списка баз");
        Check("CONFIG /IBName\"Учебная база\"", address);
        Check(@"DESIGNER /S ""node:2541\MyBase"" /N ""Тест Имя""", address);
        Check(@"CONFIG /Snode:2541\MyBase", address);
        Check("designer /IBConnectionString \"Srvr=node:2541;Ref=MyBase;\"", address);
        Check("DESIGNER /IBConnectionString \"File=\\\"C:\\Test Bases\\Main\\\";\"", file);
        Check(@"DESIGNER /F ""C:\Test Bases\Main""", file);
        Check(@"CONFIG /F""C:\Test Bases\Main"" /Lru", file);
        Check(@"ENTERPRISE /Snode:2541\MyBase", null);
        Check(@"DESIGNER /IBName ""Другая база""", null);
        Check("DESIGNER /S wrong", null);
        Assert(!Launcher.IsDirectChild(Environment.ProcessId, Environment.ProcessId), "Отношение процессов");
    }

    private static void Assert(bool condition, string name)
    {
        if (!condition) throw new Exception($"LauncherTests — {name}");
    }

    private static void AssertThrows(Action action, string name)
    {
        try { action(); }
        catch (InvalidOperationException) { return; }
        throw new Exception($"LauncherTests — {name}");
    }
}
