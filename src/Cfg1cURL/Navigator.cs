using System.Diagnostics;
using System.Net;

namespace Cfg1cURL;

internal sealed record NavigationResult(string Message, bool Partial = false);

internal static class Navigator
{
    public static async Task<NavigationResult> RunAsync(NavigationLink link, Settings settings, CancellationToken token,
        IReadOnlyList<BaseEntry>? bases = null, bool allowStart = true, bool refreshOnly = false,
        Func<string, bool>? retry = null, Action<string>? progress = null, int? codexCaller = null)
    {
        var cache = new MetadataCache(link.Address);
        while (true)
        {
            try
            {
                return await AttemptAsync(link, settings, cache, token, bases, allowStart, refreshOnly, progress, codexCaller);
            }
            catch (CacheBusyException ex) when (retry != null)
            {
                if (!retry(ex.Message)) throw new OperationCanceledException("Обновление кэша отменено.");
                bases = null;
            }
        }
    }

    internal static bool PromptRetry(IWin32Window? owner, BaseAddress address, string reason) =>
        MessageBox.Show(owner, $"{reason}\n\n{address.Key}\n\nДля обновления кэша UUID закройте Конфигуратор этой базы и нажмите «Повтор».",
            "Cfg1cURL — обновление кэша", MessageBoxButtons.RetryCancel, MessageBoxIcon.Information) == DialogResult.Retry;

    private static async Task<NavigationResult> AttemptAsync(NavigationLink link, Settings settings, MetadataCache cache,
        CancellationToken token, IReadOnlyList<BaseEntry>? bases, bool allowStart, bool refreshOnly,
        Action<string>? progress, int? codexCaller)
    {
        var watch = Stopwatch.StartNew();
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(token);
        limit.CancelAfter(TimeSpan.FromSeconds(settings.TimeoutSeconds));
        string stage = "поиск Конфигуратора";
        try
        {
            var ct = limit.Token;
            progress?.Invoke("Проверяю адрес базы…");
            using var lease = await AcquireAsync(cache.LockPath, ct);
            var entries = bases ?? Launcher.ReadBases();
            if (refreshOnly)
            {
                stage = "обновление кэша UUID";
                progress?.Invoke("Обновляю кэш UUID…");
                await cache.RefreshAsync(null, "Запрошено обновление кэша UUID.", entries, settings.PlatformPath, ct);
                return new($"Кэш UUID обновлён за {watch.ElapsedMilliseconds} мс.\r\n{cache.IndexPath}");
            }
            var module = link.Module;
            stage = "определение модуля и UUID";
            var destination = await Task.Run(() => Destination.Resolve(link, settings, cache), ct).WaitAsync(ct);
            var common = destination.CommonName;
            var target = destination.Target;
            if (destination.RefreshReason is { } reason)
            {
                if (allowStart)
                {
                    stage = "выгрузка ConfigDumpInfo.xml";
                    progress?.Invoke("Получаю UUID из ConfigDumpInfo.xml…");
                    target = await cache.RefreshAsync(module, reason, entries, settings.PlatformPath, ct);
                    limit.CancelAfter(TimeSpan.FromSeconds(settings.TimeoutSeconds));
                }
                if (target == null && common == null)
                    throw new InvalidOperationException(allowStart
                        ? $"Объект для {module} отсутствует в новом ConfigDumpInfo.xml. Проверьте адрес и имя модуля."
                        : $"{reason} В режиме --existing выгрузка отключена.");
            }
            stage = "поиск и запуск Конфигуратора";
            progress?.Invoke("Ожидаю Конфигуратор…");
            var launch = await Launcher.FindOrStartAsync(link.Address, entries, settings.PlatformPath, allowStart, ct);
            if (codexCaller is int caller) DesignerWindow.AllowActivation(launch.Pid, caller);
            stage = "ожидание главного окна 1С";
            var (window, pid) = await WaitForWindowAsync(launch, link.Address, entries, codexCaller, ct);
            string start = launch.Started ? "запущен" : "найден";
            AppLog.Write($"Конфигуратор {start}, PID {pid}, {watch.ElapsedMilliseconds} мс.");
            window.Activate();
            NavigationResult result;
            if (module == null) result = new($"Конфигуратор {start}.");
            else
            {
                stage = "ожидание регистрации Конфигуратора на сервере HTTP-отладки";
                progress?.Invoke("Ожидаю подключение к серверу HTTP-отладки…");
                using var session = await WaitForDebuggerAsync(link.Address, settings, pid, window, launch.Started, ct);
                stage = "отправка команды перехода";
                if (target != null && link.Line is int line)
                {
                    await session.JumpAsync(target, line, link.Column, link.Text, ct);
                    result = new($"Сервер отладки принял переход к {target.FullName} ({line}, {link.Column}).");
                }
                else
                {
                    await session.ShowAsync(common!, ct);
                    result = new($"Отправлена команда открыть {common}.");
                }
                if (codexCaller == null) window.Activate();
                if (target == null && link.Line is int number)
                {
                    string detail = allowStart ? "В новом индексе нет UUID этого модуля." : "В режиме --existing выгрузка отключена.";
                    string message = link.Text == null ? "" : " Сообщение в 1С не передано.";
                    result = new($"{detail} {result.Message} Строка {number} не выбрана.{message}", Partial: true);
                }
                if (!link.Address.IsFile)
                {
                    await Task.Delay(launch.Started ? 1000 : 300, ct);
                    if (!window.Enabled)
                    {
                        window.Activate();
                        result = new($"{result.Message} Окно 1С закрыто или заблокировано диалогом. Проверьте вход в хранилище.", Partial: true);
                    }
                }
            }
            await window.VerifyActivationAsync();
            string summary = $"{result.Message} PID {pid}, {watch.ElapsedMilliseconds} мс.";
            AppLog.Write(summary);
            return result with { Message = summary };
        }
        catch (OperationCanceledException) when (!token.IsCancellationRequested)
        {
            string result = $"Истекло время ожидания. Этап — {stage}. Проверьте диалоги входа в базу и хранилище, режим HTTP и адрес сервера отладки.";
            AppLog.Write(result);
            throw new TimeoutException(result);
        }
        catch (Exception ex) when (ex is not (OperationCanceledException or CacheBusyException))
        {
            string result = $"{stage} — {ex.Message}";
            AppLog.Write(result);
            throw new InvalidOperationException(result, ex);
        }
    }

    private static async Task<FileStream> AcquireAsync(string path, CancellationToken token)
    {
        Directory.CreateDirectory(Settings.Folder);
        while (true)
        {
            token.ThrowIfCancellationRequested();
            try { return new FileStream(path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose); }
            catch (IOException ex) when ((ex.HResult & 65535) == 32) { await Task.Delay(150, token); }
        }
    }

    private static async Task<(DesignerWindow Window, int Pid)> WaitForWindowAsync(LaunchResult launch,
        BaseAddress address, IReadOnlyList<BaseEntry> entries, int? codexCaller, CancellationToken token)
    {
        int pid = launch.Pid;
        var timer = Stopwatch.StartNew();
        var blocked = new Stopwatch();
        bool replaced = false;
        while (true)
        {
            token.ThrowIfCancellationRequested();
            Process? process;
            try { process = Process.GetProcessById(pid); }
            catch (ArgumentException) { process = null; }
            using (process)
            {
                if (process == null || process.HasExited)
                {
                    if (!replaced && launch.Started)
                    {
                        await Task.Delay(400, token);
                        int? newPid = await Launcher.FindAsync(address, entries, token);
                        if (newPid.HasValue && newPid != pid)
                        {
                            pid = newPid.Value;
                            replaced = true;
                            continue;
                        }
                    }
                    throw new InvalidOperationException("Процесс 1С завершился до открытия базы. Проверьте версию платформы, доступ и занятость базы.");
                }
                nint handle = process.MainWindowHandle;
                if (handle != 0 && DesignerWindow.IsDesigner(handle))
                {
                    var window = new DesignerWindow(handle, pid, codexCaller);
                    if (window.Enabled) return (window, pid);
                    blocked.Start();
                    if (blocked.Elapsed.TotalSeconds > 8)
                    {
                        window.Activate();
                        throw new InvalidOperationException("Работу блокирует диалог 1С. Проверьте вход в базу и хранилище.");
                    }
                }
                else blocked.Reset();
            }
            await Task.Delay(timer.Elapsed.TotalSeconds < 5 ? 150 : 500, token);
        }
    }

    private static async Task<DebugSession> WaitForDebuggerAsync(BaseAddress address, Settings settings, int pid,
        DesignerWindow window, bool started, CancellationToken token)
    {
        Uri? endpoint = address.IsFile ? null : settings.ClusterEndpoint(address.Server!);
        IPAddress[] hosts = endpoint == null ? [] : await Dns.GetHostAddressesAsync(endpoint.DnsSafeHost, token);
        var timer = Stopwatch.StartNew();
        bool connected = false;
        do
        {
            token.ThrowIfCancellationRequested();
            if (!window.Enabled)
                throw new InvalidOperationException("Окно Конфигуратора закрыто или заблокировано диалогом.");
            if (address.IsFile) endpoint = Connections.LocalEndpoint(pid);
            IPAddress? ip = endpoint == null ? null : address.IsFile ? IPAddress.Parse(endpoint.DnsSafeHost)
                : Connections.ConnectedHost(pid, endpoint.Port, hosts);
            if (endpoint != null && ip != null)
            {
                var session = new DebugSession(endpoint, address, ip);
                connected = true;
                try
                {
                    if (await session.DebuggerIdAsync(token) != null)
                    {
                        AppLog.Write($"Сервер отладки {endpoint.Authority}, соединение с {ip}.");
                        return session;
                    }
                }
                catch (HttpRequestException) when (started && timer.Elapsed.TotalSeconds < 10) { }
                catch { session.Dispose(); throw; }
                session.Dispose();
            }
            await Task.Delay(timer.Elapsed.TotalSeconds < 3 ? 250 : 800, token);
        } while (started || timer.Elapsed.TotalSeconds < 5);
        if (connected) throw new InvalidOperationException("Сервер отладки не подтвердил регистрацию отладчика для этой базы.");
        throw new InvalidOperationException(endpoint == null
            ? "Не найден локальный dbgs.exe этого Конфигуратора. Проверьте режим HTTP-отладки."
            : $"У выбранного Конфигуратора нет соединения с {endpoint.Authority}. Проверьте настройки HTTP-отладки.");
    }
}
