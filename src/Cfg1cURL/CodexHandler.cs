using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;

namespace Cfg1cURL;

internal static class CodexHandler
{
    internal const string Target = "custom:cfg1curl";
    internal sealed record Position(int Line, int Column = 1);
    internal sealed record Request(string Target, string Path, Position? Location);
    internal sealed record Match(string Root, string Module, string[] Addresses);

    internal static Request Parse(string json)
    {
        Request? request;
        try { request = JsonSerializer.Deserialize<Request>(json, JsonSerializerOptions.Web); }
        catch (JsonException) { throw new ArgumentException("Некорректный JSON от Codex."); }
        if (request?.Target != Target || string.IsNullOrWhiteSpace(request.Path))
            throw new ArgumentException("Ожидается запрос обработчика Cfg1cURL от Codex.");
        return request with { Path = FullPath(request.Path) };
    }

    internal static string FullPath(string input)
    {
        var path = input.Replace('/', '\\');
        if (path.Length > 3 && path[0] == '\\' && char.IsAsciiLetter(path[1]) && path[2] == ':')
            path = path[1..];
        if (!Path.IsPathFullyQualified(path) || path.StartsWith(@"\\.\") || path.StartsWith(@"\\?\") ||
            path.AsSpan(path.StartsWith(@"\\") ? 0 : 2).Contains(':') ||
            path.Any(c => char.IsControl(c) || "<>\"|*?".Contains(c)))
            throw new ArgumentException("Укажите абсолютный путь к файлу или папке.");
        return Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
    }

    internal static Match? Lookup(string path, Settings settings)
    {
        if (!IsModule(path)) return null;
        string? root = settings.XmlRoots.Values.Select(Path.TrimEndingDirectorySeparator)
            .Where(dir => path.StartsWith(Path.EndsInDirectorySeparator(dir) ? dir : dir + "\\",
                StringComparison.OrdinalIgnoreCase))
            .MaxBy(dir => dir.Length);
        if (root == null) return null;
        string relative = Path.GetRelativePath(root, path).Replace('\\', '/');
        string module;
        try { module = Metadata.ModuleFromFile(relative); }
        catch (ArgumentException) when (HasNestedDump(path, root)) { return null; }
        if (Metadata.FindFile(root, relative) == null)
            throw new FileNotFoundException("Файл модуля отсутствует в выгрузке.", path);
        var keys = settings.XmlRoots.Where(x =>
            string.Equals(Path.TrimEndingDirectorySeparator(x.Value), root, StringComparison.OrdinalIgnoreCase))
            .Select(x => x.Key).Order(StringComparer.OrdinalIgnoreCase).ToArray();
        return new(root, module, keys);
    }

    internal static bool IsDump(string directory) => File.Exists(Path.Combine(directory, "Configuration.xml")) ||
        File.Exists(Path.Combine(directory, "ConfigDumpInfo.xml"));

    private static bool HasNestedDump(string path, string root)
    {
        for (string? dir = Path.GetDirectoryName(path); dir != null && dir.Length > root.Length; dir = Path.GetDirectoryName(dir))
            if (IsDump(dir)) return true;
        return false;
    }

    internal static NavigationLink? Resolve(Request request, Settings settings, Func<string[], string?>? choose)
    {
        var match = Lookup(request.Path, settings);
        if (match == null) return null;
        if (request.Location is { Line: < 1 or > 9_999_999 } or { Column: < 1 or > 99_999 })
            throw new ArgumentException("Недопустимый номер строки или колонки в запросе Codex.");
        var (_, module, keys) = match;
        if (keys.Length > 1 && choose == null)
            throw new InvalidOperationException("С этим каталогом XML связано несколько баз.");
        var key = keys.Length == 1 ? keys[0] : choose!(keys);
        if (key == null) throw new OperationCanceledException("Выбор базы отменён.");
        if (!keys.Contains(key)) throw new InvalidOperationException("База не привязана к этому каталогу.");
        var address = NavigationLink.Parse(key).Address;
        if (request.Location == null && Metadata.CommonObject(module) == null)
            throw new ArgumentException("Codex не передал строку. Укажите её в ссылке, например Module.bsl#L9C6.");
        return new(address, module, request.Location?.Line, request.Location?.Column ?? 1, null);
    }

    internal static bool IsModule(string path) =>
        path.EndsWith(".bsl", StringComparison.OrdinalIgnoreCase) && !Directory.Exists(path);

    internal static string? ChooseBase(string[] keys)
    {
        using var form = new Form
        {
            Icon = Program.WindowIcon,
            Text = "Cfg1cURL — выберите базу для этой выгрузки", StartPosition = FormStartPosition.CenterScreen,
            ClientSize = new Size(640, 250), MinimumSize = new Size(430, 210), Padding = new Padding(12),
            AutoScaleMode = AutoScaleMode.Dpi, MinimizeBox = false, MaximizeBox = false
        };
        var list = new ListBox { Dock = DockStyle.Fill, HorizontalScrollbar = true, IntegralHeight = false };
        list.Items.AddRange(keys);
        var accept = new Button { Text = "Открыть", DialogResult = DialogResult.OK, Enabled = false, AutoSize = true };
        var cancel = new Button { Text = "Отмена", DialogResult = DialogResult.Cancel, AutoSize = true };
        var row = new FlowLayoutPanel { Dock = DockStyle.Bottom, AutoSize = true, FlowDirection = FlowDirection.RightToLeft };
        row.Controls.AddRange([cancel, accept]);
        form.Controls.AddRange([list, row]);
        form.AcceptButton = accept;
        form.CancelButton = cancel;
        list.SelectedIndexChanged += (_, _) => accept.Enabled = list.SelectedIndex >= 0;
        list.DoubleClick += (_, _) => accept.PerformClick();
        return form.ShowDialog() == DialogResult.OK ? list.SelectedItem as string : null;
    }

    // Reveal files without launching them, even for scripts and executables.
    internal static void Reveal(string path)
    {
        if (Directory.Exists(path))
        {
            var exe = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "explorer.exe");
            Process.Start(new ProcessStartInfo(exe) { UseShellExecute = false, ArgumentList = { path } })?.Dispose();
            return;
        }
        Application.OleRequired();
        Marshal.ThrowExceptionForHR(SHParseDisplayName(path, 0, out var item, 0, out _));
        try { Marshal.ThrowExceptionForHR(SHOpenFolderAndSelectItems(item, 0, 0, 0)); }
        finally { Marshal.FreeCoTaskMem(item); }
    }

    [DllImport("shell32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern int SHParseDisplayName(string name, nint context, out nint item, uint mask, out uint attributes);
    [DllImport("shell32.dll", ExactSpelling = true)]
    private static extern int SHOpenFolderAndSelectItems(nint folder, uint count, nint items, uint flags);
}
