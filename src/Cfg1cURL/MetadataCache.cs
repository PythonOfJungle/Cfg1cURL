using System.Security.Cryptography;
using System.Text;
using System.Xml;

namespace Cfg1cURL;

internal sealed class CacheBusyException(string message) : Exception(message);

internal sealed class MetadataCache
{
    private const string IndexName = "ConfigDumpInfo.xml";
    private readonly BaseAddress address;
    internal string DirectoryPath { get; }
    internal string IndexPath => Path.Combine(DirectoryPath, IndexName);
    internal string LockPath { get; }

    internal MetadataCache(BaseAddress address, string? folder = null)
    {
        this.address = address;
        var hash = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(address.Key.ToUpperInvariant())));
        folder ??= Settings.Folder;
        DirectoryPath = Path.Combine(folder, "cache", hash);
        LockPath = Path.Combine(folder, hash + ".lock");
    }

    internal ModuleTarget? Lookup(string module, out string reason)
    {
        try
        {
            var result = Metadata.ReadCache(IndexPath, module);
            reason = result == null ? $"В кэше нет объекта для {module}." : "";
            return result;
        }
        catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
        {
            reason = "Для этой базы ещё нет кэша UUID.";
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or XmlException or InvalidOperationException)
        {
            reason = "Не удалось прочитать кэш UUID этой базы.";
        }
        return null;
    }

    internal ModuleTarget? Publish(string file, string? module, CancellationToken token)
    {
        var target = Metadata.ReadCache(file, module, publishing: true);
        token.ThrowIfCancellationRequested();
        File.Move(file, IndexPath, overwrite: true);
        return target;
    }

    internal async Task<ModuleTarget?> RefreshAsync(string? module, string reason, IReadOnlyList<BaseEntry> entries,
        string? platformPath, CancellationToken token)
    {
        if (await Launcher.IsDesignerRunningAsync(address, entries, token))
            throw new CacheBusyException(reason);

        var temp = Directory.CreateDirectory(Path.Combine(DirectoryPath, Guid.NewGuid().ToString("N")));
        string index = Path.Combine(temp.FullName, IndexName);
        string log = Path.Combine(temp.FullName, "export.log");
        try
        {
            using var batch = await Launcher.StartAsync(address, entries, platformPath, temp.FullName, token);
            try { await batch.WaitForExitAsync(token); }
            catch (OperationCanceledException)
            {
                if (!batch.HasExited)
                {
                    try { batch.Kill(); }
                    catch (InvalidOperationException) { }
                    await batch.WaitForExitAsync(CancellationToken.None);
                }
                throw;
            }
            if (batch.ExitCode != 0)
            {
                if (IsLocked(log) || await Launcher.FindAsync(address, entries, token) != null)
                    throw new CacheBusyException(reason + " 1С сообщает о блокировке базы.");
                throw new InvalidOperationException($"Не удалось выгрузить ConfigDumpInfo.xml. Код 1С {batch.ExitCode}. Проверьте доступ к базе и хранилищу и версию платформы.");
            }
            if (!File.Exists(index)) throw new InvalidOperationException("1С не создала ConfigDumpInfo.xml.");
            var target = await Task.Run(() => Publish(index, module, token), token);
            AppLog.Write("Обновлён кэш UUID из ConfigDumpInfo.xml.");
            return target;
        }
        finally
        {
            try
            {
                File.Delete(index);
                File.Delete(log);
                temp.Delete();
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                AppLog.Write("Не удалось удалить временный каталог выгрузки UUID.");
            }
        }
    }

    private static bool IsLocked(string path)
    {
        if (!File.Exists(path)) return false;
        return File.ReadLines(path).Any(line =>
            line.Contains("блокировки информационной базы", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("открыта Конфигуратором", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("already open in Designer", StringComparison.OrdinalIgnoreCase) ||
            line.Contains("lock the infobase", StringComparison.OrdinalIgnoreCase));
    }
}
