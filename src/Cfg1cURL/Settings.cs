using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.Unicode;

namespace Cfg1cURL;

internal sealed class Settings
{
    internal static readonly string Folder = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Cfg1cURL");
    private static readonly string FileName = Path.Combine(Folder, "settings.json");
    private static readonly JsonSerializerOptions Options = new()
    {
        WriteIndented = true,
        Encoder = JavaScriptEncoder.Create(UnicodeRanges.BasicLatin, UnicodeRanges.Cyrillic)
    };

    public string? PlatformPath { get; set; }
    public Dictionary<string, string> XmlRoots { get; set; } = new(StringComparer.OrdinalIgnoreCase);
    public Dictionary<string, string> DebugServers { get; set; } = new(StringComparer.OrdinalIgnoreCase);
    public int TimeoutSeconds { get; set; } = 120;
    public bool LoggingEnabled { get; set; } = true;
    [JsonExtensionData] public Dictionary<string, JsonElement>? Other { get; set; }
    private byte[]? original;

    public static Settings Load() => LoadFrom(FileName);

    internal static Settings LoadFrom(string file)
    {
        var bytes = LocalFile.Read(file);
        if (bytes == null) return new();
        using var input = new MemoryStream(bytes);
        // Older versions accepted BOM-tagged UTF-16 settings written by Windows PowerShell.
        using var reader = new StreamReader(input, new UTF8Encoding(false, true), detectEncodingFromByteOrderMarks: true);
        var result = JsonSerializer.Deserialize<Settings>(reader.ReadToEnd(), Options)
            ?? throw new InvalidDataException("Пустой файл настроек Cfg1cURL.");
        result.original = bytes;
        result.Validate();
        return result;
    }

    internal static Uri Endpoint(string input)
    {
        if (!Uri.TryCreate(input, UriKind.Absolute, out var u) || u.Scheme is not ("http" or "https")
            || u.UserInfo.Length != 0 || u.PathAndQuery != "/" || u.Fragment.Length != 0 || u.Port == 0)
            throw new ArgumentException("Укажите URL сервера отладки без пароля и пути, например http://server:1550.");
        return u;
    }

    public Uri ClusterEndpoint(string server) => DebugServers.TryGetValue(server, out string? url)
        ? Endpoint(url) : new UriBuilder("http", BaseAddress.Host(server), 1550).Uri;

    private void Validate()
    {
        if (TimeoutSeconds is < 10 or > 600) throw new ArgumentException("Время ожидания должно быть от 10 до 600 секунд.");
        if (string.IsNullOrWhiteSpace(PlatformPath)) PlatformPath = null;
        if (PlatformPath != null && (!Path.IsPathFullyQualified(PlatformPath) ||
            !Path.GetFileName(PlatformPath).Equals("1cv8.exe", StringComparison.OrdinalIgnoreCase)))
            throw new ArgumentException("Укажите полный путь к 1cv8.exe.");
        var roots = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var (key, path) in XmlRoots ?? [])
        {
            var link = NavigationLink.Parse(key);
            if (link.Module != null || string.IsNullOrWhiteSpace(path) || !Path.IsPathFullyQualified(path))
                throw new ArgumentException("Для выгрузки укажите адрес базы без параметров и полный путь к каталогу.");
            roots.Add(link.Address.Key, Path.GetFullPath(path));
        }
        XmlRoots = roots;
        DebugServers = new(DebugServers ?? [], StringComparer.OrdinalIgnoreCase);
        foreach (var (server, url) in DebugServers)
        {
            BaseAddress.Host(server);
            Endpoint(url);
        }
    }

    public void Save(Settings? previous = null)
    {
        if (previous != null)
        {
            original = previous.original;
            Other = previous.Other;
        }
        SaveTo(FileName);
    }

    internal void SaveTo(string path)
    {
        Validate();
        var data = JsonSerializer.SerializeToUtf8Bytes(this, Options);
        LocalFile.Write(path, original, data);
        original = data;
    }
}

internal static class AppLog
{
    private static readonly string PathName = Path.Combine(Settings.Folder, "Cfg1cURL.log");
    public static void Write(string text) => Append(PathName, text);

    internal static void Append(string path, string text, string? settingsPath = null)
    {
        try
        {
            // A retry dialog can outlive a settings change and log cleanup in another instance.
            LocalFile.SerializeChanges(() =>
            {
                var current = settingsPath == null ? Settings.Load() : Settings.LoadFrom(settingsPath);
                if (!current.LoggingEnabled) return;
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                if (File.Exists(path) && new FileInfo(path).Length > 512 * 1024)
                    File.Move(path, path + ".old", true);
                File.AppendAllText(path, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff}  {text.ReplaceLineEndings(" ")}{Environment.NewLine}", Encoding.UTF8);
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            JsonException or InvalidDataException or NotSupportedException) { }
    }

    internal static string Read(string? path = null)
    {
        path ??= PathName;
        string text = "";
        LocalFile.SerializeChanges(() => { if (File.Exists(path)) text = File.ReadAllText(path); });
        return text;
    }

    internal static void Clear(string? path = null) => LocalFile.SerializeChanges(() =>
    {
        path ??= PathName;
        if (File.Exists(path + ".old")) File.Delete(path + ".old");
        if (File.Exists(path)) File.Delete(path);
    });
}
