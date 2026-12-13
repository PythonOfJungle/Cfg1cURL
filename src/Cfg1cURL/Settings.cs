using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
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

    public static Settings Load()
    {
        if (!File.Exists(FileName)) return new();
        var result = JsonSerializer.Deserialize<Settings>(File.ReadAllText(FileName), Options)
            ?? throw new InvalidDataException("Пустой файл настроек Cfg1cURL.");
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

    public void Save()
    {
        Validate();
        Directory.CreateDirectory(Folder);
        string tmp = Path.Combine(Folder, Path.GetRandomFileName());
        try
        {
            File.WriteAllText(tmp, JsonSerializer.Serialize(this, Options));
            File.Move(tmp, FileName, true);
        }
        finally { File.Delete(tmp); }
    }
}

internal static class AppLog
{
    private static readonly string PathName = Path.Combine(Settings.Folder, "Cfg1cURL.log");

    public static void Write(string text)
    {
        try
        {
            Directory.CreateDirectory(Settings.Folder);
            if (File.Exists(PathName) && new FileInfo(PathName).Length > 512 * 1024)
                File.Move(PathName, PathName + ".old", true);
            File.AppendAllText(PathName, $"{DateTime.Now:yyyy-MM-dd HH:mm:ss.fff}  {text.ReplaceLineEndings(" ")}{Environment.NewLine}", Encoding.UTF8);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
    }

    public static string Read() => File.Exists(PathName) ? File.ReadAllText(PathName) : "";
}
