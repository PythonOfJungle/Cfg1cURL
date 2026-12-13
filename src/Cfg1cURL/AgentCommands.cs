using System.Text.Json;

namespace Cfg1cURL;

internal static class AgentCommands
{
    // Keep non-ASCII characters escaped: Windows PowerShell may read native stdout as OEM.
    internal static string Encode(object result) => JsonSerializer.Serialize(result, JsonSerializerOptions.Web);

    internal static bool Handles(string command) => command is "--list-bases" or "--list-bindings" or
        "--bind" or "--unbind" or "--resolve" or "--codex-project";

    internal static int Run(string[] args)
    {
        try
        {
            object result = args is ["--list-bases"] ? Bases(Launcher.ReadBases()) :
                Execute(args, Settings.Load(), s => s.Save());
            Console.WriteLine(Encode(result));
            return 0;
        }
        catch (Exception ex)
        {
            Console.WriteLine(Encode(new { error = ex.Message }));
            return 1;
        }
    }

    internal static object Bases(IEnumerable<BaseEntry> entries) =>
        entries.Select(x => new { title = x.Title, address = x.Address.Key });

    internal static object Execute(string[] args, Settings settings, Action<Settings> save, string? config = null, string? exe = null)
    {
        var roots = settings.XmlRoots;
        switch (args)
        {
            case ["--list-bindings"]:
                return roots.OrderBy(x => x.Key, StringComparer.OrdinalIgnoreCase)
                    .Select(x => new { address = x.Key, root = x.Value });
            case ["--resolve", var file]:
            {
                var match = CodexHandler.Lookup(CodexHandler.FullPath(file), settings);
                string route = match == null ? "explorer" : match.Addresses.Length == 1 ? "module" : "ambiguous";
                return new { route, root = match?.Root, module = match?.Module, addresses = match?.Addresses ?? [] };
            }
            case ["--bind", var url, var dir, .. var flags] when
                flags is [] or ["--replace"] or ["--share"] or ["--replace", "--share"] or ["--share", "--replace"]:
            {
                string address = Address(url), root = CodexHandler.FullPath(dir);
                if (!CodexHandler.IsDump(root))
                    throw new ArgumentException("В корне выгрузки нужен Configuration.xml или ConfigDumpInfo.xml.");
                bool exists = roots.TryGetValue(address, out var current);
                bool changed = !exists || !Same(current!, root);
                if (changed)
                {
                    if (exists && !flags.Contains("--replace"))
                        throw new InvalidOperationException("У базы уже есть другой каталог. Для замены нужен --replace.");
                    if (roots.Values.Any(x => Same(x, root)) && !flags.Contains("--share"))
                        throw new InvalidOperationException("Каталог уже связан с другой базой. Для совместного использования нужен --share.");
                    roots[address] = root;
                    save(settings);
                }
                return new { address, root, changed };
            }
            case ["--unbind", var url]:
            {
                var address = Address(url);
                bool changed = roots.Remove(address);
                if (changed) save(settings);
                return new { address, changed };
            }
            case ["--codex-project", var dir, .. var flags] when flags is [] or ["--replace"]:
            {
                string project = CodexHandler.FullPath(dir);
                if (!Directory.Exists(project) || Same(project, Path.GetPathRoot(project)!) ||
                    !roots.Values.Any(root => Inside(root, project) || Inside(project, root)))
                    throw new ArgumentException("Укажите папку проекта с привязанной XML-выгрузкой.");
                bool changed = CodexRegistration.SelectProject(config ?? CodexRegistration.ConfigPath,
                    exe ?? Environment.ProcessPath!, project, flags.Length != 0);
                return new { project, target = CodexHandler.Target, changed };
            }
            default:
                throw new ArgumentException("Проверьте параметры команды в --help.");
        }
    }

    private static string Address(string url)
    {
        if (url.Contains('?')) throw new ArgumentException("Укажите адрес базы без параметров.");
        return NavigationLink.Parse(url).Address.Key;
    }

    private static bool Same(string left, string right) =>
        string.Equals(Path.TrimEndingDirectorySeparator(left), Path.TrimEndingDirectorySeparator(right),
            StringComparison.OrdinalIgnoreCase);

    internal static bool Inside(string path, string folder) => Same(path, folder) ||
        path.StartsWith(Path.EndsInDirectorySeparator(folder) ? folder : folder + "\\", StringComparison.OrdinalIgnoreCase);
}
