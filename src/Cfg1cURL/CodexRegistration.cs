using System.Text;
using Tomlyn;
using Tomlyn.Model;
using Tomlyn.Parsing;
using Tomlyn.Syntax;

namespace Cfg1cURL;

internal static class CodexRegistration
{
    private const string Id = "cfg1curl";
    private const string Header = "desktop.custom_file_handlers." + Id;
    internal const string LegacyIcon = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAACAAAAAgCAYAAABzenr0AAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAACgSURBVFhH7ZLBDYAgEATtw8QyKMTGLQmzD5ODEOCOBXzcYz6S3Z0gR3xC3IkLuIALJAL3dSbIs1nQBCwZQBGw5sAUAU2W/gu0eeojzPM9HVQBkHe0eugCIO+pdVUF2Mitj6UCQO6B5QJAbv7rBpj0jIMpAr3jgC6gGQdUAe04oAlYxgFFwDoOhgVGxgH9BkrnNahvoPS9BU3AigtsFgjxBRNC4x1t9ENCAAAAAElFTkSuQmCC";
    internal const string Icon = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAACAAAAAgCAYAAABzenr0AAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAAEESURBVFhHY/x/3uw/wwACJig9YGDUAaMOGHAHoGTDYP+nUBYErN0oDWURBls2fQHTPn48YJpYQJUQAFk+f+5HMIY5hFhAsQN27vgKthgGSHUExQ7Q0WVnEBBANYYUR1DsAGlpFoamNlGyHUGxA0CAEkdQxQEgQK4jqOYAECDHEXjLAWqDxGR+jHKCqiFACGALCbo6AARev/4LZUEAXR0ACn5QNCADqjfJPnz4x1BX9Zrh6dM/UBEIwGY5CFA1BEi1HASo5gByLAcBqjiAXMtBgGIHUGI5CFDsgH17v5FtOQhQ7ICgYB6whTBAiuUgQLVsCCrlQIAUy0FgtGs26oABdgADAwDOiYzR7f0LqQAAAABJRU5ErkJggg==";
    private static readonly UTF8Encoding Utf8 = new(false, true);

    internal static string ConfigPath
    {
        get
        {
            string? home = Environment.GetEnvironmentVariable("CODEX_HOME");
            if (string.IsNullOrWhiteSpace(home))
                home = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".codex");
            if (!Path.IsPathFullyQualified(home)) throw new ArgumentException("Для CODEX_HOME нужен полный путь.");
            return Path.Combine(home, "config.toml");
        }
    }

    internal static void Change(bool enable) => Change(ConfigPath, Environment.ProcessPath!, enable);

    internal static void Change(string path, string exe, bool enable) => LocalFile.SerializeChanges(() =>
    {
        var original = LocalFile.Read(path);
        var updated = Transform(original, text => Edit(text, exe, enable));
        CodexSkill.Change(Path.GetDirectoryName(path)!, exe, enable, () => LocalFile.Write(path, original, updated));
    });

    private static byte[]? Transform(byte[]? original, Func<string, string> edit)
    {
        try
        {
            bool bom = original.AsSpan().StartsWith(Encoding.UTF8.Preamble);
            string text = Utf8.GetString(original.AsSpan(bom ? Encoding.UTF8.Preamble.Length : 0));
            string updated = edit(text);
            if (updated == text) return original;
            var bytes = Utf8.GetBytes(updated);
            return bom ? [.. Encoding.UTF8.Preamble, .. bytes] : bytes;
        }
        catch (Exception ex) when (ex is TomlException or InvalidDataException or DecoderFallbackException)
        {
            throw new InvalidOperationException("Не удалось проверить TOML. Настройки Codex оставлены без изменений.");
        }
    }

    private const string Editor = "desktop.open-in-target-preferences";
    private const string Preferences = Editor + ".perPath";

    // Compare decoded key segments. A quoted key can itself contain dots.
    private static string[] Parts(KeySyntax? key)
    {
        static string Decode(BareKeyOrStringValueSyntax? part) => part switch
        {
            StringValueSyntax s => s.Value ?? throw new InvalidDataException(),
            BareKeySyntax b => b.Key?.Text ?? throw new InvalidDataException(),
            _ => throw new InvalidDataException()
        };
        if (key == null) return [];
        return [Decode(key.Key), .. key.DotKeys.Select(x => Decode(x.Key))];
    }

    private static TableSyntax? Section(DocumentSyntax document, string path) =>
        document.Tables.OfType<TableSyntax>().SingleOrDefault(t => Parts(t.Name).SequenceEqual(path.Split('.')));

    private static IEnumerable<(string[] Path, KeyValueSyntax Item)> EditorItems(DocumentSyntax document)
    {
        foreach (var item in document.KeyValues)
            if (Parts(item.Key) is ["desktop", "open-in-target-preferences", .. var tail])
                yield return (tail, item);
        foreach (var table in document.Tables.OfType<TableSyntax>())
        {
            var prefix = Parts(table.Name);
            if (prefix is not (["desktop"] or ["desktop", "open-in-target-preferences", ..])) continue;
            foreach (var item in table.Items)
            {
                string[] full = [.. prefix, .. Parts(item.Key)];
                if (full is ["desktop", "open-in-target-preferences", .. var tail])
                    yield return (tail, item);
            }
        }
    }

    internal static bool SelectProject(string path, string exe, string project, bool replace)
    {
        var original = LocalFile.Read(path);
        var updated = Transform(original, text => EditProject(text, exe, project, replace));
        LocalFile.Write(path, original, updated);
        return !ReferenceEquals(original, updated);
    }

    private static string EditProject(string text, string exe, string project, bool replace)
    {
        if (Read(text) is not { } handler || !Owned(handler, exe))
            throw new InvalidOperationException("Сначала подключите эту копию к Codex через --register-codex.");
        var prefs = Read(text, Preferences);
        var key = prefs?.Keys.SingleOrDefault(x => string.Equals(
            Path.TrimEndingDirectorySeparator(x.Replace('/', '\\')), project, StringComparison.OrdinalIgnoreCase));
        if (key != null)
        {
            if (prefs![key] is CodexHandler.Target) return text;
            if (!replace) throw new InvalidOperationException("В проекте уже выбран другой редактор. Для замены нужен --replace.");
        }

        var document = SyntaxParser.ParseStrict(text);
        var table = Section(document, Preferences);
        var items = EditorItems(document).ToArray();
        var editor = items.SingleOrDefault(x => x.Path.Length == 0).Item?.Value as InlineTableSyntax;
        if (editor != null)
            items = editor.Items.Select(x => (Parts(x.KeyValue!.Key), x.KeyValue!)).ToArray();
        var inline = items.SingleOrDefault(x => x.Path is ["perPath"]).Item?.Value as InlineTableSyntax;
        var paths = items.Where(x => x.Path is ["perPath", _]).ToArray();
        if (key == null)
        {
            string assignment = $"{new StringValueSyntax(project)} = \"{CodexHandler.Target}\"";
            if ((inline ?? editor) is { } container)
            {
                if (inline == null)
                    assignment = paths.Length == 0 ? "perPath = { " + assignment + " }" : "perPath." + assignment;
                string separator = container.Items.LastOrDefault() is { Comma: null } ? ", " : "";
                text = text.Insert(container.CloseBrace!.Span.Start.Offset, separator + assignment);
            }
            else
            {
                string nl = text.Contains("\r\n") ? "\r\n" : "\n";
                int offset = table == null ? text.Length : table.Span.End.Offset + 1;
                if (table == null && paths.Length != 0)
                {
                    var sample = paths[0].Item;
                    offset = sample.Span.Start.Offset;
                    assignment = string.Join(".", Parts(sample.Key)[..^1]) + "." + assignment;
                }
                else if (table == null)
                {
                    if (prefs != null) throw new InvalidDataException();
                    assignment = $"[{Preferences}]{nl}" + assignment;
                }
                string added = offset > 0 && text[offset - 1] != '\n' ? nl : "";
                text = text.Insert(offset, added + assignment + nl);
            }
        }
        else
        {
            var entry = paths.SingleOrDefault(x => x.Path[1] == key).Item ??
                inline?.Items.SingleOrDefault(x => Parts(x.KeyValue?.Key) is [var path] && path == key)?.KeyValue;
            if (entry?.Value is not StringValueSyntax value) throw new InvalidDataException();
            var span = value.Token!.Span;
            text = text[..span.Start.Offset] + $"\"{CodexHandler.Target}\"" + text[(span.End.Offset + 1)..];
        }
        if (Read(text, Preferences)?[key ?? project] is not CodexHandler.Target) throw new InvalidDataException();
        return text;
    }

    private static TomlTable? Read(string text, string section = Header)
    {
        var table = TomlSerializer.Deserialize<TomlTable>(text);
        foreach (var key in section.Split('.'))
        {
            if (table == null || !table.TryGetValue(key, out var item)) return null;
            table = item as TomlTable ?? throw new InvalidDataException();
        }
        return table;
    }

    private static bool Owned(TomlTable table, string exe) =>
        table.Count == 5 && table.TryGetValue("label", out var label) && label is "Cfg1cURL" &&
        table.TryGetValue("icon", out var icon) && icon is (Icon or LegacyIcon) &&
        table.TryGetValue("input", out var input) && input is "json_argument" &&
        table.TryGetValue("args", out var args) && args is TomlArray { Count: 1 } values && values[0] is "--codex" &&
        table.TryGetValue("command", out var command) && command is string path &&
        string.Equals(path, exe, StringComparison.OrdinalIgnoreCase);

    // Keep all unrelated text (including comments, multiline strings and line endings) byte-for-byte.
    internal static string Edit(string text, string exe, bool enable)
    {
        var current = Read(text);
        if (current != null && !Owned(current, exe))
        {
            if (!enable)
            {
                if (current.TryGetValue("command", out var command) && command is string path &&
                    string.Equals(path, exe, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidOperationException("Обработчик этой копии изменён вручную. Проверьте config.toml перед отключением.");
                return text;
            }
            throw new InvalidOperationException($"Обработчик {CodexHandler.Target} уже занят или изменён. Проверьте config.toml.");
        }
        if (enable && current?["icon"] is LegacyIcon)
        {
            // Only update the field in the table generated by versions up to 1.3.1.
            var section = Section(SyntaxParser.ParseStrict(text), Header);
            if (section?.Items.SingleOrDefault(x => Parts(x.Key) is ["icon"])?.Value is not StringValueSyntax value)
                return text;
            var span = value.Token!.Span;
            var updated = text[..span.Start.Offset] + $"\"{Icon}\"" + text[(span.End.Offset + 1)..];
            if (Read(updated)?["icon"] is not Icon) throw new InvalidDataException();
            return updated;
        }
        if (enable == (current != null)) return text;
        if (enable)
        {
            string nl = text.Contains("\r\n") ? "\r\n" : "\n";
            string added = text + (text.Length > 0 && !text.EndsWith('\n') ? nl : "") +
                string.Join(nl, $"[{Header}]", "label = \"Cfg1cURL\"", $"icon = \"{Icon}\"",
                    $"command = {new StringValueSyntax(exe)}", "args = [\"--codex\"]", "input = \"json_argument\"", "");
            if (Read(added) is not { } entry || !Owned(entry, exe)) throw new InvalidDataException();
            return added;
        }

        var document = SyntaxParser.ParseStrict(text);
        var handler = Section(document, Header);
        if (handler == null) throw new InvalidDataException();
        var ranges = new List<(int Start, int End)> { (handler.Span.Start.Offset, handler.Span.End.Offset) };
        foreach (var (path, item) in EditorItems(document))
        {
            if (path is ["global"] or ["perPath", _] && item.Value is StringValueSyntax { Value: CodexHandler.Target })
                ranges.Add((item.Span.Start.Offset, item.Span.End.Offset));
            if (path is [] or ["perPath"] && item.Value is InlineTableSyntax inline)
                RemoveInlineSelections(inline, path.Length == 1, ranges);
        }
        foreach (var (start, end) in ranges.OrderByDescending(x => x.Start))
            text = text.Remove(start, end - start + 1);
        if (Read(text) != null ||
            Read(text, Editor)?.TryGetValue("global", out var global) == true && global is CodexHandler.Target ||
            Read(text, Preferences)?.Values.Any(value => value is CodexHandler.Target) == true)
            throw new InvalidDataException();
        return text;
    }

    private static void RemoveInlineSelections(InlineTableSyntax inline, bool perPath, List<(int, int)> ranges)
    {
        SyntaxToken? lastComma = null;
        foreach (var field in inline.Items)
        {
            var path = Parts(field.KeyValue?.Key);
            if (!perPath && path is ["perPath"] && field.KeyValue?.Value is InlineTableSyntax nested)
                RemoveInlineSelections(nested, true, ranges);
            bool selection = perPath ? path.Length == 1 : path is ["global"] or ["perPath", _];
            if (!selection || field.KeyValue?.Value is not StringValueSyntax { Value: CodexHandler.Target })
            {
                lastComma = field.Comma;
                continue;
            }
            ranges.Add((field.Span.Start.Offset, field.Span.End.Offset));
            if (field.Comma == null && lastComma != null)
                ranges.Add((lastComma.Span.Start.Offset, lastComma.Span.End.Offset));
        }
    }
}
