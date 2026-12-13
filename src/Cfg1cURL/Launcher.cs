using System.ComponentModel;
using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Principal;
using Microsoft.Win32.SafeHandles;

namespace Cfg1cURL;

internal sealed record LaunchResult(int Pid, bool Started);

internal static class Launcher
{
    public static IReadOnlyList<BaseEntry> ReadBases() => Infobases.Read();

    public static Task<int?> FindAsync(BaseAddress address, IReadOnlyList<BaseEntry> entries, CancellationToken token) =>
        Task.Run(() => FindDesigner(address, entries), token).WaitAsync(token);

    internal static async Task<bool> IsDesignerRunningAsync(BaseAddress address, IReadOnlyList<BaseEntry> entries,
        CancellationToken token)
    {
        var pid = await FindAsync(address, entries, token);
        if (pid == null) return false;
        using var grace = CancellationTokenSource.CreateLinkedTokenSource(token);
        grace.CancelAfter(TimeSpan.FromSeconds(3));
        try
        {
            using var process = Process.GetProcessById(pid.Value);
            if (process.MainWindowHandle != 0) return true;
            await process.WaitForExitAsync(grace.Token);
        }
        catch (OperationCanceledException) when (!token.IsCancellationRequested) { return true; }
        catch (ArgumentException) { }
        catch (InvalidOperationException) { }
        return await FindAsync(address, entries, token) != null;
    }

    public static async Task<LaunchResult> FindOrStartAsync(BaseAddress address, IReadOnlyList<BaseEntry> entries,
        string? exePath, bool allowStart, CancellationToken token)
    {
        int? existing = await FindAsync(address, entries, token).ConfigureAwait(false);
        if (existing is int pid) return new(pid, false);
        if (!allowStart) throw new InvalidOperationException("Конфигуратор этой базы не найден. Запуск отключён.");
        using var process = await StartAsync(address, entries, exePath, null, token).ConfigureAwait(false);
        return new(process.Id, true);
    }

    internal static async Task<Process> StartAsync(BaseAddress address, IReadOnlyList<BaseEntry> entries,
        string? exePath, string? exportDirectory, CancellationToken token)
    {
        var info = await Task.Run(() => PrepareStart(address, entries, exePath), token).WaitAsync(token).ConfigureAwait(false);
        try
        {
            if (exportDirectory != null)
            {
                info.ArgumentList.Add("/DumpConfigToFiles");
                info.ArgumentList.Add(exportDirectory);
                info.ArgumentList.Add("-configDumpInfoOnly");
                info.ArgumentList.Add("/DisableStartupDialogs");
                info.ArgumentList.Add("/Out");
                info.ArgumentList.Add(Path.Combine(exportDirectory, "export.log"));
                info.WindowStyle = ProcessWindowStyle.Hidden;
                info.CreateNoWindow = true;
                info.UseShellExecute = false;
                info.RedirectStandardInput = info.RedirectStandardOutput = info.RedirectStandardError = true;
                ExcludeCallerStreamsFromInheritance();
            }
            token.ThrowIfCancellationRequested();
            return Process.Start(info) ?? throw new InvalidOperationException("Не удалось запустить 1cv8.exe.");
        }
        catch (Win32Exception error)
        {
            throw new InvalidOperationException($"Не удалось запустить Конфигуратор. Ошибка Windows {error.NativeErrorCode}.");
        }
        finally { info.ArgumentList.Clear(); }
    }

    [DllImport("kernel32.dll")]
    private static extern nint GetStdHandle(int id);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool SetHandleInformation(nint handle, uint mask, uint flags);

    private static void ExcludeCallerStreamsFromInheritance()
    {
        const uint inherit = 1;
        const int stdin = -10, stdout = -11, stderr = -12;
        foreach (var id in new[] { stdin, stdout, stderr })
        {
            var handle = GetStdHandle(id);
            if (handle != 0 && handle != -1) SetHandleInformation(handle, inherit, 0);
        }
    }

    private static ProcessStartInfo PrepareStart(BaseAddress address, IReadOnlyList<BaseEntry> entries, string? exePath)
    {
        var entry = entries.FirstOrDefault(e => Same(e.Address, address));
        var executable = SelectExecutable(exePath, entry);
        if (address.IsFile && !File.Exists(Path.Combine(address.Name, "1Cv8.1CD")))
            throw new InvalidOperationException("В указанном каталоге нет доступной файловой базы 1Cv8.1CD.");
        var info = new ProcessStartInfo(executable)
        {
            // A long-lived Designer must not inherit pipes from a chain of calling processes.
            UseShellExecute = true,
            WorkingDirectory = Path.GetDirectoryName(executable)!
        };
        info.ArgumentList.Add("DESIGNER");
        info.ArgumentList.Add(address.IsFile ? "/F" : "/S");
        info.ArgumentList.Add(address.IsFile ? address.Name : $@"{address.Server}\{address.Name}");
        info.ArgumentList.Add("/DisableStartupMessages");
        foreach (var argument in Infobases.Authorization(address)) info.ArgumentList.Add(argument);
        return info;
    }

    internal static string SelectExecutable(string? exePath, BaseEntry? entry)
    {
        if (!string.IsNullOrWhiteSpace(exePath))
        {
            if (!Path.IsPathFullyQualified(exePath) ||
                !Path.GetFileName(exePath).Equals("1cv8.exe", StringComparison.OrdinalIgnoreCase) || !File.Exists(exePath))
                throw new InvalidOperationException("Выберите существующий 1cv8.exe в настройках.");
            return exePath;
        }
        var roots = new[] { Environment.SpecialFolder.ProgramFiles, Environment.SpecialFolder.ProgramFilesX86 };
        var requested = entry?.Version?.TrimEnd('*', '.');
        var preferX86 = entry?.Architecture?.Equals("x86", StringComparison.OrdinalIgnoreCase) == true;
        var installations =
            from root in roots
            let folder = Path.Combine(Environment.GetFolderPath(root), "1cv8")
            where Directory.Exists(folder)
            from path in Directory.EnumerateDirectories(folder)
            let name = Path.GetFileName(path)
            let version = Version.TryParse(name, out var parsed) ? parsed : null
            let binary = Path.Combine(path, "bin", "1cv8.exe")
            where version != null && File.Exists(binary)
            let preferred = !string.IsNullOrEmpty(requested) && (name == requested || name.StartsWith(requested + ".", StringComparison.Ordinal))
            orderby preferred descending, version descending, (root == Environment.SpecialFolder.ProgramFilesX86) == preferX86 descending
            select binary;
        return installations.FirstOrDefault() ??
            throw new InvalidOperationException("Установленный Конфигуратор не найден. Укажите путь к 1cv8.exe в настройках.");
    }

    private static bool Same(BaseAddress? first, BaseAddress second) =>
        string.Equals(first?.Key, second.Key, StringComparison.OrdinalIgnoreCase);

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct ProcessEntry
    {
        public int Size, Usage, Pid;
        public IntPtr HeapId;
        public int ModuleId, ThreadCount, ParentPid, Priority, Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
        public string Name;
    }

    [DllImport("kernel32.dll")]
    private static extern SafeFileHandle CreateToolhelp32Snapshot(uint flags, uint pid);

    [DllImport("kernel32.dll", ExactSpelling = true)]
    private static extern bool Process32FirstW(SafeFileHandle snapshot, ref ProcessEntry entry);

    [DllImport("kernel32.dll", ExactSpelling = true)]
    private static extern bool Process32NextW(SafeFileHandle snapshot, ref ProcessEntry entry);

    public static bool IsDirectChild(int childPid, int parentPid)
    {
        const uint Th32CsSnapProcess = 2;
        if (childPid <= 0 || parentPid <= 0) return false;
        using var snapshot = CreateToolhelp32Snapshot(Th32CsSnapProcess, 0);
        var entry = new ProcessEntry { Size = Marshal.SizeOf<ProcessEntry>() };
        if (snapshot.IsInvalid || !Process32FirstW(snapshot, ref entry)) return false;
        do
        {
            if (entry.Pid == childPid) return entry.ParentPid == parentPid;
        } while (Process32NextW(snapshot, ref entry));
        return false;
    }

    private static bool CanUseName(int pid, string title, BaseAddress address)
    {
        try
        {
            using var process = Process.GetProcessById(pid);
            return Infobases.ConfirmName(process.StartTime.ToUniversalTime(), title, address);
        }
        catch (Exception ex) when (ex is InvalidOperationException or ArgumentException or Win32Exception
            or IOException or UnauthorizedAccessException) { return false; }
    }

    internal static BaseAddress? AddressFromCommand(string command, IReadOnlyList<BaseEntry> entries,
        Func<string, BaseAddress, bool>? canUseName = null)
    {
        var args = Infobases.Split(command);
        if (args.Length < 3 || !(args[1].Equals("DESIGNER", StringComparison.OrdinalIgnoreCase)
            || args[1].Equals("CONFIG", StringComparison.OrdinalIgnoreCase))) return null;

        string? title = null;
        for (int i = 2; i < args.Length; i++)
        {
            string arg = args[i];
            foreach (var key in new[] { "/IBConnectionString", "/IBName", "/S", "/F" })
            {
                if (!arg.StartsWith(key, StringComparison.OrdinalIgnoreCase)) continue;
                var value = arg.Length > key.Length ? arg[key.Length..] : i + 1 < args.Length ? args[i + 1] : "";
                try
                {
                    switch (key)
                    {
                        case "/F" when Path.IsPathFullyQualified(value):
                            return BaseAddress.File(value);
                        case "/S" when value.Split('\\', 2) is [var server, var name]:
                            return BaseAddress.Cluster(server, name);
                        case "/IBConnectionString":
                            return Infobases.FromConnectionString(value);
                        case "/IBName":
                            title = value;
                            if (arg.Length == key.Length) i++;
                            break;
                    }
                }
                catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException) { }
            }
        }
        if (title == null) return null;
        var found = entries.Where(e => e.Title.Equals(title, StringComparison.OrdinalIgnoreCase))
            .Select(e => e.Address).DistinctBy(a => a.Key, StringComparer.OrdinalIgnoreCase).Take(2).ToArray();
        return found.Length == 1 && (canUseName == null || canUseName(title, found[0])) ? found[0] : null;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct WtsProcess
    {
        public int SessionId, Pid;
        public IntPtr Name, Sid;
    }

    [DllImport("wtsapi32.dll", ExactSpelling = true)]
    private static extern bool WTSEnumerateProcessesExW(IntPtr server, ref int level, int session, out IntPtr list, out int count);

    [DllImport("wtsapi32.dll", ExactSpelling = true)]
    private static extern bool WTSFreeMemoryExW(int type, IntPtr list, int count);

    private static HashSet<int> CurrentUserClients(int session)
    {
        using var identity = WindowsIdentity.GetCurrent();
        var sid = identity.User ?? throw new InvalidOperationException("Не удалось определить пользователя Windows.");
        var result = new HashSet<int>();
        int level = 0;
        if (!WTSEnumerateProcessesExW(IntPtr.Zero, ref level, session, out var list, out int count))
            throw new InvalidOperationException("Не удалось определить процессы текущего сеанса Windows.");
        try
        {
            int size = Marshal.SizeOf<WtsProcess>();
            for (int i = 0; i < count; i++)
            {
                var row = Marshal.PtrToStructure<WtsProcess>(list + size * i);
                if (row.SessionId == session && row.Sid != IntPtr.Zero
                    && string.Equals(Marshal.PtrToStringUni(row.Name), "1cv8.exe", StringComparison.OrdinalIgnoreCase)
                    && sid.Equals(new SecurityIdentifier(row.Sid)))
                    result.Add(row.Pid);
            }
        }
        finally { WTSFreeMemoryExW(level, list, count); }
        return result;
    }

    public static int? FindDesigner(BaseAddress address, IReadOnlyList<BaseEntry> entries)
    {
        using var current = Process.GetCurrentProcess();
        int session = current.SessionId;
        var clients = CurrentUserClients(session);
        if (clients.Count == 0) return null;
        var resources = new Stack<object>();
        object Hold(object o) { resources.Push(o); return o; }
        static object Call(object o, string name, params object[] args) =>
            o.GetType().InvokeMember(name, BindingFlags.InvokeMethod, null, o, args)!;
        static object? Get(object o, string name) =>
            o.GetType().InvokeMember(name, BindingFlags.GetProperty, null, o, null);
        try
        {
            var locator = Hold(Activator.CreateInstance(Type.GetTypeFromProgID("WbemScripting.SWbemLocator", true)!)!);
            var wmi = Hold(Call(locator, "ConnectServer", ".", @"root\cimv2"));
            var filter = string.Join(" OR ", clients.Select(pid => $"ProcessId={pid}"));
            var query = $"SELECT ProcessId,CommandLine FROM Win32_Process WHERE Name='1cv8.exe' AND SessionId={session} AND ({filter})";
            var processes = Hold(Call(wmi, "ExecQuery", query, "WQL", 16));
            int count = Convert.ToInt32(Get(processes, "Count"));
            int? found = null;
            for (int i = 0; i < count; i++)
            {
                var row = Hold(Call(processes, "ItemIndex", i));
                if (Get(row, "CommandLine") is not string command) continue;
                int pid = Convert.ToInt32(Get(row, "ProcessId"));
                if (!Same(AddressFromCommand(command, entries, (title, db) => CanUseName(pid, title, db)), address)) continue;
                if (found.HasValue)
                    throw new InvalidOperationException("Открыты несколько Конфигураторов этой базы. Не удалось выбрать окно.");
                found = pid;
            }
            return found;
        }
        catch (Exception ex) when (ex is COMException or TargetInvocationException or MissingMemberException)
        {
            throw new InvalidOperationException("Не удалось получить список процессов 1С через WMI.");
        }
        finally
        {
            foreach (object o in resources) Marshal.ReleaseComObject(o);
        }
    }
}
