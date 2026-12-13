using System.Runtime.InteropServices;
using System.Text;

namespace Cfg1cURL;

internal sealed class DesignerWindow(nint main, int pid, int? caller)
{
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint hwnd, out int owner);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(nint hwnd);
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern bool AllowSetForegroundWindow(int processId);
    [DllImport("user32.dll")] private static extern bool GetLastInputInfo(ref InputInfo info);
    [DllImport("user32.dll")] private static extern bool FlashWindowEx(ref FlashInfo info);
    [StructLayout(LayoutKind.Sequential)]
    private struct InputInfo { internal uint Size, Tick; }
    [StructLayout(LayoutKind.Sequential)]
    private struct FlashInfo
    {
        internal uint Size;
        internal nint Window;
        internal uint Flags, Count, Timeout;
    }
    [DllImport("user32.dll")] private static extern bool IsIconic(nint hwnd);
    [DllImport("user32.dll")] private static extern bool ShowWindowAsync(nint hwnd, int show);
    [DllImport("user32.dll")] private static extern bool IsWindowEnabled(nint hwnd);
    [DllImport("user32.dll")] private static extern nint GetLastActivePopup(nint hwnd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowText(nint hwnd, StringBuilder text, int length);

    private static string Title(nint handle)
    {
        var buffer = new StringBuilder(1024);
        GetWindowText(handle, buffer, buffer.Capacity);
        return buffer.ToString();
    }

    public static bool IsDesigner(nint hwnd)
    {
        var title = Title(hwnd);
        return title.Contains("Конфигуратор - ", StringComparison.OrdinalIgnoreCase) ||
               title.Contains("Designer - ", StringComparison.OrdinalIgnoreCase);
    }

    private bool Belongs(nint hwnd) => hwnd != 0 && GetWindowThreadProcessId(hwnd, out int owner) != 0 && owner == pid;
    public bool Enabled => Belongs(main) && IsWindowEnabled(main);

    internal static int ForegroundPid()
    {
        GetWindowThreadProcessId(GetForegroundWindow(), out int owner);
        return owner;
    }

    private static uint? InputTick()
    {
        var info = new InputInfo { Size = (uint)Marshal.SizeOf<InputInfo>() };
        return GetLastInputInfo(ref info) ? info.Tick : null;
    }

    internal static bool MayActivate(int current, int? caller, int designer) =>
        caller == null || current == 0 || current == caller || current == designer || current == Environment.ProcessId;

    private int attempts;
    private uint? firstInput;
    internal static bool MayRetry(uint? initial, uint? current) => initial.HasValue && initial == current;

    // Let the new Designer activate its own window while it is still starting up.
    internal static void AllowActivation(int designer, int caller)
    {
        if (designer > 0 && MayActivate(ForegroundPid(), caller, designer))
            AppLog.Write($"Codex. Начальный PID {caller}, PID 1С {designer}, AllowSetForegroundWindow={AllowSetForegroundWindow(designer)}.");
    }

    public void Activate()
    {
        if (!Belongs(main)) return;
        int before = ForegroundPid();
        if (!MayActivate(before, caller, pid))
        {
            AppLog.Write($"Codex. Активно другое приложение, PID {before}. Фокус оставлен ему.");
            return;
        }
        if (caller.HasValue)
        {
            if (attempts >= 2 || attempts > 0 && before != pid && !MayRetry(firstInput, InputTick())) return;
            if (attempts++ == 0) firstInput = InputTick();
        }
        if (IsIconic(main)) ShowWindowAsync(main, 9);
        var target = Enabled ? main : GetLastActivePopup(main);
        if (!Belongs(target)) return;
        bool activated = SetForegroundWindow(target);
        if (caller.HasValue || !activated)
            AppLog.Write($"Фокус. Цель PID {pid}, до {before}, SetForegroundWindow={activated}, после {ForegroundPid()}.");
    }

    internal async Task VerifyActivationAsync()
    {
        if (caller == null) return;
        // A restored window and the navigation request finish asynchronously.
        // Retry once only if no user input occurred and the launcher still has focus.
        await Task.Delay(180);
        int current = ForegroundPid();
        if (attempts == 1 && current != pid && current == caller && MayRetry(firstInput, InputTick()))
        {
            AppLog.Write("Codex. Повтор активации после перехода.");
            Activate();
            await Task.Delay(100);
            current = ForegroundPid();
        }
        if (current != pid && Belongs(main))
        {
            const uint FlashTray = 2;
            var flash = new FlashInfo { Size = (uint)Marshal.SizeOf<FlashInfo>(), Window = main, Flags = FlashTray, Count = 3 };
            FlashWindowEx(ref flash);
        }
        AppLog.Write($"Codex. Фокус в 1С={current == pid}, активный PID {current}, PID 1С {pid}.");
    }
}
