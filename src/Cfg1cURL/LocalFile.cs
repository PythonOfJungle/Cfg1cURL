namespace Cfg1cURL;

// Edit user configuration without rewriting a concurrent change or following a file link.
internal static class LocalFile
{
    // Two Cfg1cURL processes must not both approve the same old snapshot and then replace it.
    internal static void SerializeChanges(Action change)
    {
        using var mutex = new Mutex(false, "Cfg1cURL.UserConfiguration", new NamedWaitHandleOptions
            { CurrentUserOnly = true, CurrentSessionOnly = false });
        try
        {
            if (!mutex.WaitOne(TimeSpan.FromSeconds(5)))
                throw new IOException("Настройки заняты другим экземпляром Cfg1cURL. Повторите операцию.");
        }
        catch (AbandonedMutexException) { /* The previous process exited. Recheck the file below. */ }
        try { change(); }
        finally { mutex.ReleaseMutex(); }
    }

    internal static byte[]? Read(string path)
    {
        byte[]? result = null;
        SerializeChanges(() => result = ReadCore(path));
        return result;
    }

    private static byte[]? ReadCore(string path)
    {
        try
        {
            if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                throw new IOException($"Файл {Path.GetFileName(path)} является ссылкой.");
            // A reader may keep the old snapshot while a writer atomically replaces the file.
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
            var data = new byte[checked((int)stream.Length)];
            stream.ReadExactly(data);
            return data;
        }
        catch (FileNotFoundException) { return null; }
        catch (DirectoryNotFoundException) { return null; }
    }

    internal static void Write(string path, byte[]? before, byte[]? after) =>
        SerializeChanges(() => WriteCore(path, before, after));

    private static void WriteCore(string path, byte[]? before, byte[]? after)
    {
        if (ReferenceEquals(before, after) ||
            before != null && after != null && before.AsSpan().SequenceEqual(after))
        {
            // A user can toggle an option back to its initial value after another instance saved.
            var actual = ReadCore(path);
            if (actual == null ? before != null : before == null || !actual.AsSpan().SequenceEqual(before))
                throw new IOException($"Файл {Path.GetFileName(path)} изменился. Откройте настройки заново.");
            return;
        }
        string folder = Path.GetDirectoryName(path)!;
        string temp = Path.Combine(folder, Path.GetRandomFileName());
        bool created = false;
        try
        {
            if (after != null)
            {
                Directory.CreateDirectory(folder);
                using var stream = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None);
                created = true;
                stream.Write(after);
                stream.Flush(true);
            }
            if (before == null) File.Move(temp, path);
            else
            {
                using var check = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
                var actual = new byte[before.Length];
                if (check.Length == before.Length) check.ReadExactly(actual);
                if (check.Length != before.Length || !before.AsSpan().SequenceEqual(actual))
                    throw new IOException($"Файл {Path.GetFileName(path)} изменился. Откройте настройки заново.");
                // An external writer may replace the name even while the old handle is open.
                // Check the file actually displaced by the operation before discarding it.
                string backup = Path.Combine(folder, Path.GetRandomFileName());
                if (after == null) File.Move(path, backup);
                else File.Replace(temp, path, backup);
                created = false;
                check.Dispose();
                if (ReadCore(backup) is not { } displaced || !before.AsSpan().SequenceEqual(displaced))
                    RestoreConflict(path, backup, after);
                File.Delete(backup);
            }
            created = false;
        }
        finally { if (created) File.Delete(temp); }
    }

    internal static void RestoreConflict(string path, string backup, byte[]? after)
    {
        var current = Read(path);
        if (current == null) File.Move(backup, path);
        else if (after != null && current.AsSpan().SequenceEqual(after))
        {
            string replaced = Path.Combine(Path.GetDirectoryName(path)!, Path.GetRandomFileName());
            File.Replace(backup, path, replaced);
            if (Read(replaced) is not { } actual || !actual.AsSpan().SequenceEqual(after))
                throw new IOException($"Повторный конфликт записи. Другая версия сохранена в {replaced}.");
            File.Delete(replaced);
        }
        else throw new IOException($"Конфликт записи {Path.GetFileName(path)}. Другая версия сохранена в {backup}.");
        throw new IOException($"Файл {Path.GetFileName(path)} изменился. Сохранена версия другого приложения.");
    }
}
