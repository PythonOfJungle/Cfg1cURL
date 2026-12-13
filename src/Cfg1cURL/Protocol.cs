using System.ComponentModel;
using System.Runtime.InteropServices;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

namespace Cfg1cURL;

internal enum Registration { Free, Portable, User, Machine, Occupied }

internal static class Protocol
{
    private const string Scheme = "cfg1c";
    private const string Classes = @"Software\Classes";
    private const string Key = Classes + @"\" + Scheme;
    private const string Choice = @"Software\Microsoft\Windows\Shell\Associations\UrlAssociations\cfg1c\UserChoice";
    private const string Title = "URL:Cfg1cURL";
    private const string Verb = @"shell\open\command";
    private static string Command => $"\"{Environment.ProcessPath}\" --url \"%1\"";

    public static string Status() => Inspect() switch
    {
        Registration.Free => "free",
        Registration.Occupied => "occupied",
        _ => "installed"
    };

    internal static Registration Inspect()
    {
        using var choice = Registry.CurrentUser.OpenSubKey(Choice);
        using var local = Registry.CurrentUser.OpenSubKey(Key);
        using var machine = Registry.LocalMachine.OpenSubKey(Key);
        using var effective = Registry.ClassesRoot.OpenSubKey(Scheme);
        if (choice != null) return Registration.Occupied;
        if (local == null && machine == null && effective == null) return Registration.Free;
        var source = local ?? machine;
        if (source == null || effective == null || !Matches(effective, "", Title) ||
            !Matches(effective, "URL Protocol", "")) return Registration.Occupied;
        using var command = effective.OpenSubKey(Verb);
        if (command == null || !Matches(command, "", Command)) return Registration.Occupied;
        if (IsOurs(source, managed: true))
            return local == null ? Registration.Machine : Registration.User;
        return IsOurs(local) ? Registration.Portable : Registration.Occupied;
    }

    private static bool IsOurs(RegistryKey? root, bool managed = false)
    {
        if (root is not { SubKeyCount: 1 } || root.ValueCount != (managed ? 3 : 2) ||
            (managed && !Matches(root, "InstalledBy", "Cfg1cURL Setup")) ||
            !Matches(root, "", Title) || !Matches(root, "URL Protocol", "")) return false;
        using var shell = root.OpenSubKey("shell");
        using var open = shell?.OpenSubKey("open");
        using var command = open?.OpenSubKey("command");
        return shell is { SubKeyCount: 1, ValueCount: 0 } &&
               open is { SubKeyCount: 1, ValueCount: 0 } &&
               command is { SubKeyCount: 0, ValueCount: 1 } && Matches(command, "", Command);
    }

    private static bool Matches(RegistryKey key, string name, string expected) =>
        key.GetValue(name, null, RegistryValueOptions.DoNotExpandEnvironmentNames) is string value &&
        string.Equals(value, expected, StringComparison.OrdinalIgnoreCase) && key.GetValueKind(name) == RegistryValueKind.String;

    public static void Install()
    {
        if (Environment.ProcessPath is not { } exe || exe.Contains('%') ||
            Path.GetFileName(exe).Equals("dotnet.exe", StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("Для регистрации запустите Cfg1cURL.exe из каталога без символа % в пути.");
        if (Status() != "free") throw new InvalidOperationException("Протокол cfg1c:// уже зарегистрирован.");
        using var classes = Registry.CurrentUser.CreateSubKey(Classes);
        string temporary = $"Cfg1cURL.{Guid.NewGuid():N}";
        try
        {
            using (var root = classes.CreateSubKey(temporary))
            {
                root.SetValue("", Title);
                root.SetValue("URL Protocol", "");
                using var command = root.CreateSubKey(Verb);
                command.SetValue("", Command);
            }
            Rename(classes, temporary, Scheme);
        }
        catch
        {
            classes.DeleteSubKeyTree(temporary, throwOnMissingSubKey: false);
            throw;
        }
        NotifyShell();
    }

    public static void Uninstall()
    {
        if (Inspect() != Registration.Portable)
            throw new InvalidOperationException("Команда --unregister снимает только ручную регистрацию этой копии. Для установленной программы используйте удаление в Windows.");
        using var classes = Registry.CurrentUser.OpenSubKey(Classes, true)
            ?? throw new InvalidOperationException("Нет доступа к регистрации протокола.");
        string temporary = $"Cfg1cURL.{Guid.NewGuid():N}";
        Rename(classes, Scheme, temporary);
        try
        {
            using var root = classes.OpenSubKey(temporary);
            if (!IsOurs(root)) throw new InvalidOperationException("Обработчик изменился. Удаление отменено.");
        }
        catch
        {
            Rename(classes, temporary, Scheme);
            throw;
        }
        classes.DeleteSubKeyTree(temporary);
        NotifyShell();
    }

    private static void Rename(RegistryKey parent, string oldName, string newName)
    {
        int error = RegRenameKey(parent.Handle, oldName, newName);
        if (error != 0) throw new Win32Exception(error);
    }

    private static void NotifyShell()
    {
        const int ShcneAssocChanged = 0x08000000;
        SHChangeNotify(ShcneAssocChanged, 0, 0, 0);
    }

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern int RegRenameKey(SafeRegistryHandle key, string current, string next);

    [DllImport("shell32.dll", ExactSpelling = true)]
    private static extern void SHChangeNotify(int change, uint flags, nint first, nint second);
}
