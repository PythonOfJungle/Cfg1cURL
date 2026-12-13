using System.Text;
using System.Text.Json;
using Cfg1cURL;

namespace Cfg1cURL.Tests;

internal static class AgentTests
{
    private const string Exe = @"C:\Program Files\O'Brien\Cfg1cURL.exe";
    private const string Base = "cfg1c://server/host/Test";
    private const string Other = "cfg1c://file/C:/Bases/Test";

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
        var temp = Directory.CreateTempSubdirectory("Cfg1cURL-Agent-");
        try
        {
            Commands(temp.FullName);
            Registration(temp.CreateSubdirectory("Codex").FullName);
            PreferenceSyntax(temp.CreateSubdirectory("Preferences").FullName);
            ConcurrentEdit(temp.FullName);
            Logs(temp.FullName);
            var manual = ManualView.FormatManual(Documentation.Manual, (_, _) => { });
            Check(manual.Contains("[ОбщийМодуль.Обмен.Модуль](./Config/CommonModules/Обмен/Ext/Module.bsl#L9C6)"));
            Check(AgentCommands.Inside(@"X:\CommonModules", @"X:\"));
            Check(!AgentCommands.Inside(@"X:\Root2", @"X:\Root"));
        }
        finally { temp.Delete(true); }
    }

    private static void Commands(string home)
    {
        var entries = Infobases.Read(["[Test]", "Connect=Srvr=host;Ref=Test;", "Version=hidden",
            "AdditionalParameters=/NLogin /Psecret /ConfigurationRepositoryPsecret"]);
        var list = JsonSerializer.SerializeToElement(AgentCommands.Bases(entries));
        Check(list.GetArrayLength() == 1 && list[0].EnumerateObject().Count() == 2);
        Check(list[0].GetProperty("address").GetString() == Base && list[0].GetProperty("title").GetString() == "Test");
        var json = AgentCommands.Encode(AgentCommands.Bases([new BaseEntry("База", BaseAddress.Cluster("host", "Тест"))]));
        Check(json.All(char.IsAscii));
        using var decoded = JsonDocument.Parse(json);
        Check(decoded.RootElement[0].GetProperty("address").GetString() == "cfg1c://server/host/Тест");

        string project = Directory.CreateDirectory(Path.Combine(home, "Проект 1")).FullName;
        string folder = Path.Combine(project, "config");
        string file = Path.Combine(folder, @"CommonModules\Обмен\Ext\Module.bsl");
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllText(file, "");
        string path = Path.Combine(home, "settings.json"), toml = Path.Combine(home, "config.toml");
        File.WriteAllText(path, """{"TimeoutSeconds":91,"Future":123}""", Encoding.Unicode);
        var stale = Settings.LoadFrom(path);
        Check(stale.LoggingEnabled);
        JsonElement Run(params string[] args) => JsonSerializer.SerializeToElement(
            AgentCommands.Execute(args, Settings.LoadFrom(path), s => s.SaveTo(path), toml, Exe));
        bool Changed(params string[] args) => Run(args).GetProperty("changed").GetBoolean();
        string? Route() => Run("--resolve", file).GetProperty("route").GetString();

        Check(Route() == "explorer");
        Reject<ArgumentException>(() => Run("--bind", Base, folder));
        File.WriteAllText(Path.Combine(folder, "Configuration.xml"), "");
        Reject<ArgumentException>(() => Run("--bind", Base + "?module=Test", folder));
        Reject<ArgumentException>(() => Run("--bind", Base, "relative"));
        Check(Changed("--bind", Base, folder));
        Check(File.ReadAllBytes(path)[0] == (byte)'{');
        Check(!Changed("--bind", Base, folder + "\\"));
        Check(Run("--list-bindings").GetArrayLength() == 1);
        Check(Route() == "module");
        Check(Run("--resolve", file).GetProperty("module").GetString() == "ОбщийМодуль.Обмен.Модуль");
        Check(Settings.LoadFrom(path).TimeoutSeconds == 91 && Settings.LoadFrom(path).Other!["Future"].GetInt32() == 123);
        Reject<IOException>(() => stale.SaveTo(path));
        Reject<InvalidOperationException>(() => Run("--bind", Other, folder));
        Check(Changed("--bind", Other, folder, "--share") && Route() == "ambiguous");
        Check(Run("--resolve", file).GetProperty("addresses").GetArrayLength() == 2);
        File.WriteAllText(Path.Combine(project, "ConfigDumpInfo.xml"), "");
        Reject<InvalidOperationException>(() => Run("--bind", Other, project));
        Check(Changed("--bind", Other, project, "--replace") && Route() == "module");
        Check(Changed("--unbind", Base) && Route() == "explorer");
        Check(Changed("--bind", Base, folder) && Route() == "module");
        Check(Changed("--unbind", Other) && !Changed("--unbind", Other));
        Reject<InvalidOperationException>(() => Run("--codex-project", project));
        CodexRegistration.Change(toml, Exe, true);
        Reject<ArgumentException>(() => Run("--codex-project", Directory.CreateDirectory(project + "0").FullName));
        Reject<ArgumentException>(() => Run("--codex-project", Path.GetPathRoot(project)!));
        Check(Changed("--codex-project", project));
        Check(!Changed("--codex-project", project.ToUpperInvariant()));
        Check(Changed("--unbind", Base) && Route() == "explorer");
    }

    private static void Registration(string home)
    {
        var path = Path.Combine(home, "config.toml");
        var skill = Path.Combine(home, "skills", "cfg1curl", "SKILL.md");
        const string prefix = "# ⚙\r\n[desktop.open-in-target-preferences]\r\nglobal = 'fileManager'\r\n" +
            "[desktop.open-in-target-preferences.perPath]\r\n'C:\\A' = 'other'  # оставить\r\n";
        const string suffix = "[projects.'C:\\A']\r\ntrust_level = 'trusted'\r\n";
        File.WriteAllText(path, prefix + suffix, Encoding.UTF8);
        CodexRegistration.Change(path, Exe, true);
        var initial = File.ReadAllBytes(path);
        Check(initial.AsSpan().StartsWith(Encoding.UTF8.Preamble));
        Check(File.ReadAllText(skill).Contains("O''Brien") && !File.ReadAllText(skill).Contains("@@CFG1CURL_EXE@@"));
        Check(Encoding.UTF8.GetString(CodexSkill.Render(Documentation.Skill, @"C:\D’Arcy\Cfg1cURL.exe"))
            .Contains(@"'C:\D’’Arcy\Cfg1cURL.exe'"));
        var template = File.ReadAllBytes(skill);
        File.WriteAllBytes(skill, CodexSkill.Render("old", Exe));
        CodexRegistration.Change(path, Exe, true);
        Check(File.ReadAllBytes(skill).SequenceEqual(template) && File.ReadAllBytes(path).SequenceEqual(initial));
        Check(CodexRegistration.SelectProject(path, Exe, @"C:\B", false));
        Check(File.ReadAllText(path).StartsWith(prefix) && File.ReadAllText(path).Contains(suffix));
        Reject<InvalidOperationException>(() => CodexRegistration.SelectProject(path, Exe, @"C:\A", false));
        Check(CodexRegistration.SelectProject(path, Exe, @"C:\A", true));
        Check(File.ReadAllText(path).Contains("'C:\\A' = \"custom:cfg1curl\"  # оставить"));
        CodexRegistration.Change(path, @"C:\Other\Cfg1cURL.exe", false);
        Check(File.Exists(skill) && File.ReadAllText(path).Contains(CodexHandler.Target));
        CodexRegistration.Change(path, Exe, false);
        Check(!File.Exists(skill) && !File.ReadAllText(path).Contains(CodexHandler.Target));
        Check(File.ReadAllText(path).Contains("global = 'fileManager'") && File.ReadAllText(path).Contains(suffix));

        Reject<IOException>(() => CodexSkill.Change(home, Exe, true, () => throw new IOException()));
        Check(!File.Exists(skill));
        CodexRegistration.Change(path, Exe, true);
        File.AppendAllText(skill, "edited");
        Reject<InvalidOperationException>(() => CodexRegistration.Change(path, Exe, true));
        CodexRegistration.Change(path, Exe, false);
        Check(File.ReadAllText(skill).EndsWith("edited") && !File.ReadAllText(path).Contains("custom_file_handlers"));
    }

    private static void PreferenceSyntax(string home)
    {
        string path = Path.Combine(home, "config.toml");
        foreach (var preferences in new[]
        {
            "perPath.'C:\\A' = 'other'\nperPath.'C:\\X' = 'untouched'",
            "perPath = { 'C:\\X' = 'untouched', 'C:\\A' = 'other' }",
            "perPath = { 'C:\\A' = 'other', 'C:\\X' = 'untouched' }",
            "perPath = {}",
            "open-in-target-preferences = { global = 'custom:cfg1curl', perPath = { 'C:\\X' = 'untouched', 'C:\\A' = 'other' } }",
            "open-in-target-preferences = { global = 'custom:cfg1curl' }",
            "open-in-target-preferences = { perPath.'C:\\A' = 'other', global = 'fileManager' }",
            "[desktop.'open-in-target-preferences'.perPath]\n'C:\\A' = 'other'\n'C:\\X' = 'untouched'"
        })
        {
            string start = preferences.StartsWith("open-in") ? "[desktop]\n" :
                "[\"desktop\".open-in-target-preferences]\n\"global\" = 'custom:cfg1curl'\n";
            File.WriteAllText(path, start + preferences + "\n[projects]\nother = 'unchanged'\n");
            CodexRegistration.Change(path, Exe, true);
            Check(CodexRegistration.SelectProject(path, Exe, @"C:\A", true));
            Check(CodexRegistration.SelectProject(path, Exe, @"C:\B", false));
            Check(!CodexRegistration.SelectProject(path, Exe, @"C:\B", false));
            CodexRegistration.Change(path, Exe, false);
            var result = File.ReadAllText(path);
            Check(!result.Contains("cfg1curl") && result.Contains("other = 'unchanged'"));
            Check(!preferences.Contains("untouched") || result.Contains(@"'C:\X' = 'untouched'"));
        }
    }

    private static void ConcurrentEdit(string home)
    {
        string path = Path.Combine(home, "concurrent.json");
        new Settings().SaveTo(path);
        var candidates = Enumerable.Range(20, 8).Select(timeout =>
        {
            var settings = Settings.LoadFrom(path);
            settings.TimeoutSeconds = timeout;
            return settings;
        }).ToArray();
        int saved = 0;
        Parallel.ForEach(candidates, settings =>
        {
            try { settings.SaveTo(path); Interlocked.Increment(ref saved); }
            catch (IOException) { }
        });
        Check(saved == 1 && Settings.LoadFrom(path).TimeoutSeconds is >= 20 and <= 27);
        Parallel.Invoke(() =>
        {
            var editor = Settings.LoadFrom(path);
            for (int i = 30; i < 42; i++)
            {
                editor.TimeoutSeconds = i;
                editor.SaveTo(path);
            }
        }, () =>
        {
            for (int i = 0; i < 100; i++) Check(Settings.LoadFrom(path).TimeoutSeconds is >= 20 and <= 41);
        });
        string displaced = Path.Combine(home, "external.json");
        File.WriteAllText(displaced, "different");
        var after = File.ReadAllBytes(path);
        Reject<IOException>(() => LocalFile.RestoreConflict(path, displaced, after));
        Check(File.ReadAllText(path) == "different" && !File.Exists(displaced));
        File.WriteAllText(displaced, "another");
        Reject<IOException>(() => LocalFile.RestoreConflict(path, displaced, after));
        Check(File.ReadAllText(path) == "different" && File.ReadAllText(displaced) == "another");
    }

    private static void Logs(string home)
    {
        string log = Path.Combine(home, "test.log"), path = Path.Combine(home, "settings.json");
        var settings = Settings.LoadFrom(path);
        settings.LoggingEnabled = false;
        settings.SaveTo(path);
        AppLog.Append(log, "hidden", path);
        Check(!File.Exists(log));
        settings.LoggingEnabled = true;
        settings.SaveTo(path);
        AppLog.Append(log, "visible", path);
        Parallel.For(0, 12, i =>
        {
            Check(AppLog.Read(log).Contains("visible"));
            AppLog.Append(log, $"parallel-{i}", path);
        });
        Check(File.ReadAllLines(log).Length == 13);
        File.Copy(log, log + ".old");
        var editor = Settings.LoadFrom(path);
        editor.LoggingEnabled = false;
        editor.SaveTo(path);
        settings.LoggingEnabled = false;
        settings.LoggingEnabled = true;
        Reject<IOException>(() => settings.SaveTo(path));
        Check(!Settings.LoadFrom(path).LoggingEnabled);
        AppLog.Append(log, "hidden", path);
        Check(File.ReadAllText(log).Contains("visible") && !File.ReadAllText(log).Contains("hidden"));
        AppLog.Clear(log);
        AppLog.Append(log, "retry", path);
        Check(!File.Exists(log) && !File.Exists(log + ".old") && File.Exists(path));
    }
}
