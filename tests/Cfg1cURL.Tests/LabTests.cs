using System.Diagnostics;
using System.IO.Pipes;
using System.Text;

namespace Cfg1cURL.Tests;

internal static class LabTests
{
    public static async Task Run()
    {
        var executable = Path.GetFullPath("dist/Cfg1cURL.exe");
        var lab = BaseAddress.File(Path.GetFullPath("lab/base"));
        if (!File.Exists(executable) || !File.Exists(Path.Combine(lab.Name, "1Cv8.1CD")))
            throw new InvalidOperationException("Нужны dist/Cfg1cURL.exe и файловый стенд lab/base. Запускайте тест из корня проекта.");
        var entries = Launcher.ReadBases();
        if (Launcher.FindDesigner(lab, entries) != null)
            throw new InvalidOperationException("Для проверки автозапуска закройте только файловый стенд lab/base.");
        var address = lab.Key + "?module=ПереходБ&line=8&column=5&uuid=ec3cebe3-1470-4b1a-b32e-bab68c286afd";
        await Invoke("--existing", 1);
        if (Launcher.FindDesigner(lab, entries) != null) throw new Exception("--existing запустил 1С.");
        await Invoke("--refresh", 0);
        if (Launcher.FindDesigner(lab, entries) != null) throw new Exception("--refresh оставил открытый Конфигуратор.");
        var cache = new MetadataCache(lab);
        var target = cache.Lookup("ПереходБ", out var reason);
        if (target?.ObjectId != NavigationLink.Parse(address).Uuid)
            throw new Exception("В кэше нет ожидаемого UUID. " + reason);
        var saved = File.GetLastWriteTimeUtc(cache.IndexPath);
        address = address.Split("&uuid=")[0];
        await Invoke("--check", 0);
        await Invoke("--open", 0);
        int pid = Launcher.FindDesigner(lab, entries) ?? throw new Exception("Стенд не запущен.");
        await Invoke("--existing", 0);
        if (Launcher.FindDesigner(lab, entries) != pid) throw new Exception("Изменился PID стенда.");
        if (File.GetLastWriteTimeUtc(cache.IndexPath) != saved) throw new Exception("Кэш обновлён без необходимости.");
        Console.WriteLine($"OK  lab, cache refresh, cold start, redirected streams, cache hit and reuse PID {pid}");

        async Task Invoke(string mode, int expected)
        {
            var start = new ProcessStartInfo(executable)
            {
                ArgumentList = { mode, address },
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                RedirectStandardInput = true,
                StandardOutputEncoding = Encoding.UTF8,
                StandardErrorEncoding = Encoding.UTF8
            };
            // Simulate a redirected grandparent. Designer must not keep this extra pipe alive.
            using var pipe = new AnonymousPipeServerStream(PipeDirection.In, HandleInheritability.Inheritable);
            using var app = Process.Start(start) ?? throw new Exception("Не запущен Cfg1cURL.");
            pipe.DisposeLocalCopyOfClientHandle();
            var closed = pipe.ReadAsync(new byte[1]).AsTask();
            var output = app.StandardOutput.ReadToEndAsync();
            var error = app.StandardError.ReadToEndAsync();
            await app.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(30));
            await Task.WhenAll(output, error, closed).WaitAsync(TimeSpan.FromSeconds(2));
            if (app.ExitCode != expected || string.IsNullOrWhiteSpace(expected == 0 ? await output : await error))
                throw new Exception($"{mode} завершился с кодом {app.ExitCode}. {await error}");
        }
    }
}
