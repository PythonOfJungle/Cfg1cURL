using System.Data.Common;
using System.Runtime.InteropServices;
using System.Text;

namespace Cfg1cURL;

internal sealed record BaseEntry(string Title, BaseAddress Address, string? Version = null, string? Architecture = null)
{
    public override string ToString() => Title;
}

internal static class Infobases
{
    private static readonly string ListPath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "1C", "1CEStart", "ibases.v8i");
    private static readonly string[] AuthKeys =
        ["/N", "/P", "/ConfigurationRepositoryF", "/ConfigurationRepositoryN", "/ConfigurationRepositoryP"];
    private static readonly string[] OtherKeys = ["/NoSplash", "/NoProxy", "/Profile", "/Proxy"];

    internal static IReadOnlyList<BaseEntry> Read(IEnumerable<string>? lines = null) =>
        Sections(lines ?? ReadLines()).Select(section => section.Entry).ToArray();

    // Validate date and address against the same open list, even after waiting in a queue.
    internal static bool ConfirmName(DateTime startedUtc, string title, BaseAddress address, string? path = null)
    {
        using var source = new FileStream(path ?? ListPath, FileMode.Open, FileAccess.Read, FileShare.Read);
        if (File.GetCreationTimeUtc(source.SafeFileHandle) > startedUtc ||
            File.GetLastWriteTimeUtc(source.SafeFileHandle) > startedUtc) return false;
        using var reader = new StreamReader(source, new UTF8Encoding(false, true));
        var matches = Read(reader.ReadToEnd().Split('\n'))
            .Where(x => x.Title.Equals(title, StringComparison.OrdinalIgnoreCase)).ToArray();
        return matches.Length > 0 && matches.All(x => x.Address.Key.Equals(address.Key, StringComparison.OrdinalIgnoreCase));
    }

    private static string[] ReadLines()
    {
        if (!File.Exists(ListPath)) return [];
        try
        {
            return File.ReadAllLines(ListPath, new UTF8Encoding(false, true));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or DecoderFallbackException)
        {
            throw new InvalidOperationException("Не удалось прочитать список баз текущего пользователя ibases.v8i.");
        }
    }

    internal static BaseAddress? FromConnectionString(string text)
    {
        try
        {
            var builder = new DbConnectionStringBuilder { ConnectionString = text };
            if (builder.TryGetValue("File", out var path) && !builder.ContainsKey("Srvr"))
                return BaseAddress.File((string)path);
            if (builder.TryGetValue("Srvr", out var server) && builder.TryGetValue("Ref", out var name)
                && !builder.ContainsKey("File"))
                return BaseAddress.Cluster((string)server, (string)name);
        }
        catch (Exception ex) when (ex is ArgumentException or FormatException or InvalidOperationException
            or NotSupportedException or PathTooLongException) { }
        return null;
    }

    private static IEnumerable<(BaseEntry Entry, string? Wa, string? Parameters)> Sections(IEnumerable<string> lines)
    {
        string? title = null;
        var fields = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var raw in lines.Append("[]"))
        {
            var line = raw.Trim();
            if (line.StartsWith('[') && line.EndsWith(']'))
            {
                if (!string.IsNullOrEmpty(title) && fields.TryGetValue("Connect", out var connect)
                    && FromConnectionString(connect) is { } address)
                {
                    var version = fields.GetValueOrDefault("DefaultVersion") ?? fields.GetValueOrDefault("Version");
                    var entry = new BaseEntry(title, address, version, fields.GetValueOrDefault("AppArch"));
                    yield return (entry, fields.GetValueOrDefault("WA"), fields.GetValueOrDefault("AdditionalParameters"));
                }
                fields.Clear();
                title = line[1..^1].Trim();
            }
            else
            {
                int split = line.IndexOf('=');
                if (split > 0) fields[line[..split].Trim()] = line[(split + 1)..].Trim();
            }
        }
    }

    internal static IReadOnlyList<string> Authorization(BaseAddress address, IEnumerable<string>? lines = null)
    {
        var addressKey = address.Key;
        var matches = Sections(lines ?? ReadLines())
            .Where(s => s.Entry.Address.Key.Equals(addressKey, StringComparison.OrdinalIgnoreCase))
            .Take(2).ToArray();
        if (matches.Length == 0) return [];
        if (matches.Length > 1)
            throw new InvalidOperationException("В ibases.v8i несколько записей этой базы. Нельзя однозначно выбрать параметры входа.");
        var (_, wa, parameters) = matches[0];
        var windows = wa switch { "1" => "/WA+", "0" => "/WA-", _ => null };
        var values = new Dictionary<string, string>();
        if (!string.IsNullOrWhiteSpace(parameters))
        {
            var args = SplitAuthorization(parameters);
            for (int i = 1; i < args.Length; i++)
            {
                var arg = args[i];
                int separator = arg.IndexOfAny(['=', ':']);
                var name = separator < 0 ? arg.TrimEnd('+', '-') : arg[..separator];
                if (OtherKeys.Contains(name, StringComparer.OrdinalIgnoreCase)) continue;
                if (arg.Equals("/WA+", StringComparison.OrdinalIgnoreCase) || arg.Equals("/WA-", StringComparison.OrdinalIgnoreCase))
                {
                    windows = arg.ToUpperInvariant();
                    continue;
                }
                var key = AuthKeys.FirstOrDefault(k => arg.StartsWith(k, StringComparison.OrdinalIgnoreCase));
                if (key == null) continue;
                var value = arg[key.Length..];
                if (value.Length == 0 && i + 1 < args.Length && args[i + 1] is not ['/' or '-', ..])
                    value = args[++i];
                if (value.Length == 0) continue;
                if (value[0] is '/' or '-' || value.Contains('\0'))
                    throw new InvalidOperationException("Неоднозначный параметр входа в ibases.v8i.");
                if (!values.TryAdd(key, value))
                    throw new InvalidOperationException("В ibases.v8i повторяется параметр входа.");
            }
        }

        var result = new List<string>();
        if (windows != null) result.Add(windows);
        foreach (var key in AuthKeys)
        {
            if (!values.TryGetValue(key, out var value)) continue;
            result.Add(key);
            result.Add(value);
        }
        return result;
    }

    private static string[] SplitAuthorization(string text)
    {
        var command = new StringBuilder("1cv8.exe ");
        bool quoted = false;
        int start = 0, slashes = 0;
        for (int i = 0; i < text.Length; i++)
        {
            char c = text[i];
            if (c == '"' && slashes % 2 == 0)
            {
                if (!quoted)
                {
                    var key = text[start..i];
                    if (AuthKeys.Contains(key, StringComparer.OrdinalIgnoreCase)
                        || OtherKeys.Contains(key, StringComparer.OrdinalIgnoreCase))
                        command.Append(' ');
                }
                quoted = !quoted;
            }
            if (!quoted && c is ' ' or '\t') start = i + 1;
            slashes = c == '\\' ? slashes + 1 : 0;
            command.Append(c);
        }
        if (quoted) throw new InvalidOperationException("В параметрах запуска ibases.v8i не закрыты кавычки.");
        return Split(command.ToString());
    }

    internal static string[] Split(string commandLine)
    {
        var argv = CommandLineToArgvW(commandLine, out int count);
        if (argv == IntPtr.Zero)
            throw new InvalidOperationException("Не удалось разобрать аргументы запуска 1С.");
        try
        {
            var args = new string[count];
            for (int i = 0; i < count; i++)
                args[i] = Marshal.PtrToStringUni(Marshal.ReadIntPtr(argv, i * IntPtr.Size)) ?? "";
            return args;
        }
        finally { LocalFree(argv); }
    }

    [DllImport("shell32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern IntPtr CommandLineToArgvW(string commandLine, out int count);

    [DllImport("kernel32.dll")]
    private static extern IntPtr LocalFree(IntPtr memory);
}
