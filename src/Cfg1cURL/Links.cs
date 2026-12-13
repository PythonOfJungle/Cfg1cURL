using System.Globalization;
using System.Text.RegularExpressions;

namespace Cfg1cURL;

internal sealed record BaseAddress(string? Server, string Name)
{
    public bool IsFile => Server is null;
    public string Key
    {
        get
        {
            if (!IsFile) return $"cfg1c://server/{Server}/{Escape(Name)}";
            string prefix = Name.StartsWith(@"\\") ? "cfg1c://file//" : "cfg1c://file/";
            return prefix + string.Join("/", Name.TrimStart('\\').Split('\\')
                .Select(x => x.Length == 2 && x[1] == ':' ? x : Escape(x)));
        }
    }

    private static string Escape(string value) =>
        Regex.Replace(value, @"[\x00-\x2C\x2F\x3A-\x40\x5B-\x5E\x60\x7B-\x7D\x7F]", m => Uri.EscapeDataString(m.Value));

    public static BaseAddress File(string path)
    {
        path = path.Replace('/', '\\');
        bool share = path.StartsWith(@"\\");
        if (path.Length is < 3 or > 1024 || path.Any(c => char.IsControl(c) || "<>\"|*?".Contains(c)) ||
            !Path.IsPathFullyQualified(path) ||
            (share ? path.Contains(':') || path.StartsWith(@"\\.\") :
            !(char.IsAsciiLetter(path[0]) && path[1] == ':' && path[2] == '\\') || path.AsSpan(2).Contains(':')))
            throw new ArgumentException("Укажите полный путь к каталогу файловой базы.");
        var parts = path.TrimStart('\\').TrimEnd('\\').Split('\\');
        if (share && parts.Length < 2 || parts.Any(x => x.Length == 0 || x.EndsWith('.') || x.EndsWith(' ')))
            throw new ArgumentException("Недопустимый компонент пути файловой базы.");
        return new(null, Path.TrimEndingDirectorySeparator(Path.GetFullPath(path)));
    }

    public static string Host(string server)
    {
        if (server.Length is 0 or > 270 ||
            !Regex.IsMatch(server, @"\A(?:[\p{L}\d_][\p{L}\d_.-]*|\[[\da-fA-F:]+\])(?::[0-9]{1,5})?\z") ||
            !Uri.TryCreate("http://" + server, UriKind.Absolute, out var u) || u.Port == 0)
            throw new ArgumentException("Ожидается имя сервера или адрес с портом кластера.");
        return u.Host;
    }

    public static BaseAddress Cluster(string server, string name)
    {
        Host(server);
        if (string.IsNullOrWhiteSpace(name) || name.Length > 255 || name.Trim() != name ||
            name is "." or ".." || name.Any(c => char.IsControl(c) || "\\/;\"?&#".Contains(c)))
            throw new ArgumentException("Некорректное имя базы на сервере.");
        return new(server, name);
    }
}

internal sealed record Destination(string? CommonName, ModuleTarget? Target, string Description, string? RefreshReason = null)
{
    internal static Destination Resolve(NavigationLink link, Settings settings, MetadataCache? cache = null)
    {
        if (link.Module == null) return new(null, null, "Открытие базы без перехода к модулю");
        DebugSession.AliasFor(link.Address);
        var common = Metadata.CommonObject(link.Module);
        if (link.Line == null)
        {
            if (common == null) throw new InvalidOperationException("Для этого модуля нужен номер строки.");
            return new(common, null, $"Открытие по имени {common}");
        }
        settings.XmlRoots.TryGetValue(link.Address.Key, out var xml);
        if (link.Uuid != null)
            return new(common, Metadata.Resolve(link.Module, link.Uuid, xml), $"UUID из ссылки — {link.Uuid}");
        cache ??= new MetadataCache(link.Address);
        var cached = cache.Lookup(link.Module, out var reason);
        ModuleTarget? target = null;
        try { target = Metadata.Resolve(link.Module, null, xml); }
        catch (InvalidOperationException ex) when (ex.InnerException is IOException or UnauthorizedAccessException or System.Xml.XmlException)
        {
            reason += " Не удалось прочитать привязанную XML-выгрузку.";
        }
        if (cached != null)
        {
            if (target != null && cached.ObjectId != target.ObjectId)
                throw new InvalidOperationException($"UUID в кэше и XML-выгрузке различаются для {cached.FullName}. " +
                    "Проверьте привязку базы и обновите кэш командой --refresh.");
            return new(common, cached, $"UUID из кэша — {cached.ObjectId}");
        }
        if (target != null) return new(common, target, $"UUID из XML-выгрузки — {target.ObjectId}");
        return new(common, null, $"{reason} При переходе Cfg1cURL автоматически запросит у 1С ConfigDumpInfo.xml.", reason);
    }
}

internal sealed record NavigationLink(BaseAddress Address, string? Module, int? Line, int Column, Guid? Uuid, string? Text = null)
{
    private const int MaxLength = 8192;
    internal const string TooLong = "Ссылка с UUID и экранированием превышает 8192 символа.";

    public string? WithUuid(ModuleTarget target)
    {
        if (Line is null) throw new InvalidOperationException("Для ссылки с UUID нужен номер строки.");
        string link = $"{Address.Key}?module={target.FullName}&line={Line}&column={Column}&uuid={target.ObjectId:D}";
        if (Text != null) link += "&text=" + Uri.EscapeDataString(Text);
        return link.Length <= MaxLength ? link : null;
    }

    public static NavigationLink Parse(string input)
    {
        const string prefix = "cfg1c://";
        if (input.Length > MaxLength || !input.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) ||
            input.Any(c => char.IsControl(c) || c is '"' or '#') || Regex.IsMatch(input, "%(?![a-fA-F0-9]{2})"))
            throw new ArgumentException("Некорректная ссылка cfg1c://.");
        var split = input[prefix.Length..].Split('?', 2);
        var target = split[0].Split('/', 2);
        if (target.Length != 2) throw new ArgumentException("В ссылке нет адреса базы.");
        BaseAddress address;
        if (target[0].Equals("file", StringComparison.OrdinalIgnoreCase))
        {
            string path = Uri.UnescapeDataString(target[1]);
            if (path.StartsWith('/')) path = "//" + path.TrimStart('/');
            address = BaseAddress.File(path);
        }
        else if (target[0].Equals("server", StringComparison.OrdinalIgnoreCase) &&
                 target[1].TrimEnd('/').Split('/') is [var server, var name])
            address = BaseAddress.Cluster(Uri.UnescapeDataString(server), Uri.UnescapeDataString(name));
        else throw new ArgumentException("Укажите cfg1c://server/сервер/база или cfg1c://file/C:/каталог.");

        var query = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (split.Length > 1)
            foreach (var item in split[1].Split('&'))
            {
                var pair = item.Split('=', 2);
                var key = pair[0].ToLowerInvariant();
                if (pair.Length != 2 || key is not ("module" or "line" or "column" or "uuid" or "text") ||
                    (key != "text" && pair[1].Length == 0) || query.ContainsKey(key))
                    throw new ArgumentException("Ожидаются неповторяющиеся параметры module, line, column, uuid, text.");
                query.Add(key, Uri.UnescapeDataString(key == "text" ? pair[1].Replace('+', ' ') : pair[1]));
            }
        if (query.Count == 0) return new(address, null, null, 1, null);
        if (!query.TryGetValue("module", out var module) || module.Length > 512 ||
            module.Split('.').Any(p => !Regex.IsMatch(p, @"\A[\p{L}_][\p{L}\p{M}\d_]*\z")))
            throw new ArgumentException("Некорректное или пропущенное имя модуля.");
        Guid? uuid = null;
        if (query.TryGetValue("uuid", out var id))
        {
            if (!Guid.TryParseExact(id, "D", out var value) || value == Guid.Empty)
                throw new ArgumentException("Параметр uuid должен содержать UUID объекта метаданных.");
            uuid = value;
        }
        int? line = Number("line", 9_999_999);
        int? column = Number("column", 99_999);
        var message = query.GetValueOrDefault("text");
        if (message != null && (string.IsNullOrWhiteSpace(message) ||
            message.Any(c => char.IsControl(c) || c is '\u2028' or '\u2029')))
            throw new ArgumentException("Для text укажите непустое сообщение в одну строку.");
        if (line is null && (column is not null || uuid is not null || message is not null))
            throw new ArgumentException("Для column, uuid и text укажите номер строки.");
        return new(address, module.Normalize(), line, column ?? 1, uuid, message);

        int? Number(string key, int limit)
        {
            if (!query.TryGetValue(key, out string? text)) return null;
            if (!int.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out var n) || n < 1 || n > limit)
                throw new ArgumentException($"Параметр {key} должен быть от 1 до {limit}.");
            return n;
        }
    }
}
