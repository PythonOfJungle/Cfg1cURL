using System.Runtime.InteropServices;
using System.Text;

namespace Cfg1cURL;

internal sealed class DesignerWindow(nint main, int pid)
{
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint hwnd, out int owner);
    [DllImport("user32.dll")] private static extern bool SetForegroundWindow(nint hwnd);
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

    public void Activate()
    {
        if (!Belongs(main)) return;
        if (IsIconic(main)) ShowWindowAsync(main, 9);
        var target = Enabled ? main : GetLastActivePopup(main);
        if (Belongs(target)) SetForegroundWindow(target);
    }
}
