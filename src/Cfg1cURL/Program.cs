using System.Runtime.InteropServices;

namespace Cfg1cURL;

internal static class Program
{
    internal static Icon WindowIcon { get; } = new(typeof(Program), "Cfg1cURL.ico");

    [STAThread]
    private static int Main(string[] args)
    {
        bool interactive = args.Length == 0 || args[0] is "--url" or "--codex";
        int? codexCaller = args is ["--codex", _] ? DesignerWindow.ForegroundPid() : null;
        if (!interactive && GetStdHandle(-11) == 0 && GetStdHandle(-12) == 0)
            AttachConsole(uint.MaxValue);
        if (Console.IsOutputRedirected) Console.OutputEncoding = new System.Text.UTF8Encoding(false);
        try
        {
            switch (args)
            {
                case ["--help" or "-h" or "/?"]:
                    Console.WriteLine(Documentation.Help);
                    return 0;
                case ["--manual"]:
                    Console.Write(Documentation.Manual);
                    return 0;
                case ["--licenses"]:
                    Console.Write(Documentation.Licenses);
                    return 0;
                case ["--version"]:
                    Console.WriteLine(Documentation.Name);
                    return 0;
            }
            if (args.Length != 0 && AgentCommands.Handles(args[0])) return AgentCommands.Run(args);
            ApplicationConfiguration.Initialize();
            switch (args)
            {
                case []:
                    Application.Run(new MainForm(LoadForEditor()));
                    return 0;
                case ["--status"]:
                    Console.WriteLine(Protocol.Status());
                    return 0;
                case ["--register"]:
                    Protocol.Install();
                    return 0;
                case ["--unregister"]:
                    Protocol.Uninstall();
                    return 0;
                case ["--register-codex"]:
                    CodexRegistration.Change(true);
                    Console.WriteLine("Обработчик и навык подключены. Перезапустите Codex.");
                    return 0;
                case ["--unregister-codex"]:
                    CodexRegistration.Change(false);
                    Console.WriteLine("Отключение завершено. Перезапустите Codex.");
                    return 0;
                case ["--codex" or "--check-codex", var json]:
                    return HandleCodex(json, codexCaller);
                case ["--check", var url]:
                    var link = NavigationLink.Parse(url);
                    var settings = Settings.Load();
                    var target = Destination.Resolve(link, settings);
                    Console.WriteLine($"{link.Address.Key} {link.Module} {target.Description}");
                    if (target.Target is { } module)
                    {
                        var ready = link.WithUuid(module);
                        Console.WriteLine(ready ?? NavigationLink.TooLong);
                        if (ready == null) return 3;
                    }
                    if (target.RefreshReason != null) return 3;
                    return 0;
                case ["--url" or "--open" or "--existing" or "--refresh", var input]:
                    return Open(NavigationLink.Parse(input), Settings.Load(), interactive, args[0] != "--existing", args[0] == "--refresh");
                default:
                    throw new ArgumentException("Неизвестная команда или неверное число аргументов. Выполните Cfg1cURL.exe --help.");
            }
        }
        catch (Exception ex) { return Error(ex, interactive); }
    }

    [DllImport("kernel32.dll")]
    private static extern nint GetStdHandle(int handle);

    [DllImport("kernel32.dll")]
    private static extern bool AttachConsole(uint processId);

    private static Settings LoadForEditor()
    {
        try { return Settings.Load(); }
        catch (Exception ex)
        {
            MessageBox.Show($"Не удалось загрузить настройки. {ex.Message}\n\nПроверьте settings.json и откройте программу заново.",
                "Cfg1cURL", MessageBoxButtons.OK, MessageBoxIcon.Warning);
            return new();
        }
    }

    private static int HandleCodex(string json, int? caller)
    {
        var request = CodexHandler.Parse(json);
        var settings = CodexHandler.IsModule(request.Path) ? Settings.Load() : new Settings();
        NavigationLink? link;
        try { link = CodexHandler.Resolve(request, settings, caller.HasValue ? CodexHandler.ChooseBase : null); }
        catch (OperationCanceledException) { return 2; }
        if (link == null)
        {
            if (caller.HasValue) CodexHandler.Reveal(request.Path);
            else Console.WriteLine("explorer");
            return 0;
        }
        if (!caller.HasValue)
        {
            Console.WriteLine($"{link.Address.Key}?module={link.Module}" +
                (link.Line.HasValue ? $"&line={link.Line}&column={link.Column}" : ""));
            return 0;
        }
        AppLog.Write($"Codex. {link.Module}, строка {link.Line}, колонка {link.Column}.");
        return Open(link, settings, true, true, false, caller);
    }

    private static int Open(NavigationLink link, Settings settings, bool interactive, bool allowStart, bool refreshOnly,
        int? codexCaller = null)
    {
        var bases = Launcher.ReadBases();
        if (interactive && !settings.XmlRoots.ContainsKey(link.Address.Key) &&
            !bases.Any(x => string.Equals(x.Address.Key, link.Address.Key, StringComparison.OrdinalIgnoreCase)))
        {
            if (MessageBox.Show("Адрес отсутствует в списке баз и сопоставлениях XML.\n\n" + link.Address.Key +
                "\n\nРазрешить переход к этой базе?", "Cfg1cURL", MessageBoxButtons.YesNo,
                MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return 2;
        }

        int result = 0;
        using var context = new ApplicationContext();
        Application.Idle += Start;
        Application.Run(context);
        return result;

        async void Start(object? sender, EventArgs e)
        {
            Application.Idle -= Start;
            try
            {
                var outcome = await Navigator.RunAsync(link, settings, CancellationToken.None, bases, allowStart, refreshOnly,
                    reason => Navigator.PromptRetry(null, link.Address, reason), codexCaller: codexCaller);
                Console.WriteLine(outcome.Message);
                if (outcome.Partial)
                {
                    result = 3;
                    if (interactive) MessageBox.Show(outcome.Message, "Cfg1cURL", MessageBoxButtons.OK, MessageBoxIcon.Information);
                }
            }
            catch (OperationCanceledException ex)
            {
                if (!interactive) Console.Error.WriteLine(ex.Message);
                result = 2;
            }
            catch (Exception ex) { result = Error(ex, interactive); }
            finally { context.ExitThread(); }
        }
    }

    private static int Error(Exception ex, bool interactive)
    {
        if (interactive) MessageBox.Show(ex.Message, "Cfg1cURL", MessageBoxButtons.OK, MessageBoxIcon.Warning);
        else Console.Error.WriteLine(ex.Message);
        return 1;
    }
}
