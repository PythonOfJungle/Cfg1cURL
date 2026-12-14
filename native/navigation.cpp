#include "nav_internal.hpp"

namespace cfg::nav {
namespace {
// An empty result means that this particular process exited before its window was ready.
std::optional<DesignerWindow> waitForWindow(DWORD pid, HANDLE process, std::optional<Source> origin,
                                            const Deadline& limit) {
    auto begin = GetTickCount64();
    ULONGLONG blocked = 0;
    for (;;) {
        limit.check();
        auto status = WaitForSingleObject(process, 0);
        if (status == WAIT_OBJECT_0) return {};
        if (status != WAIT_TIMEOUT) throw Error(winError());
        auto handle = mainWindow(pid);
        if (handle) {
            DesignerWindow window(handle, pid, origin);
            if (window.enabled()) return window;
            if (!blocked) blocked = GetTickCount64();
            if (GetTickCount64() - blocked > 8000) {
                window.activate();
                throw Error(L"Работу блокирует диалог 1С. Проверьте вход в базу и хранилище.");
            }
        } else blocked = 0;
        limit.delay(GetTickCount64() - begin < 5000 ? 150 : 500);
    }
}

std::pair<DesignerWindow, bool> openDesigner(const Address& address, const Bases& bases, const Settings& settings,
                                            const Options& options, const Deadline& limit, Str& stage) {
    stage = L"поиск Конфигуратора";
    auto find = [&] { return findDesigner(address, bases, limit); };
    auto wait = [&](DWORD pid) -> std::optional<DesignerWindow> {
        stage = L"ожидание главного окна 1С";
        Handle process(OpenProcess(SYNCHRONIZE, FALSE, pid));
        if (!process) {
            DWORD error = GetLastError();
            if (error != ERROR_INVALID_PARAMETER) throw Error(winError(error));
        } else if (auto window = waitForWindow(pid, process.value, options.origin, limit)) {
            return window;
        }
        log(L"Найденный процесс 1С завершился до появления окна, PID " + to_wstring(pid) + L".");
        return {};
    };
    auto launch = [&] {
        stage = L"запуск Конфигуратора";
        auto process = startDesigner(address, bases, settings.platformPath, {}, limit, settings.autoEnableHttpDebug);
        DWORD pid = GetProcessId(process.value);
        if (!pid) throw Error(winError());
        stage = L"ожидание главного окна 1С";
        auto window = waitForWindow(pid, process.value, options.origin, limit);
        if (!window) limit.delay(400);
        return std::pair(pid, window);
    };
    return acquireDesigner(options.allowStart, find, wait, launch);
}

DebugSession waitForDebugger(const Address& address, const Settings& settings, const DesignerWindow& window,
                             bool started, bool allowStart, const Deadline& limit) {
    auto checkTcp = [&] {
        if (debugProfile(address, limit).mode != DebugMode::Tcp) return;
        if (!allowStart)
            throw Error(L"Для этой базы выбрана отладка по TCP/IP. В режиме --existing запуск и смена протокола отключены.");
        if (settings.autoEnableHttpDebug && !started)
            throw Busy(L"Для этой базы выбрана отладка по TCP/IP. При следующем запуске Cfg1cURL попробует включить HTTP-отладку.");
        // A new Designer may still use TCP if its profile could not be changed safely.
        // Repeating the same launch alone will not help in that case.
        Str reason = settings.autoEnableHttpDebug
            ? L"Не удалось автоматически включить HTTP-отладку. Конфигуратор запустился с отладкой по TCP/IP."
            : L"Для этой базы выбрана отладка по TCP/IP.";
        throw Busy(reason + L" Выберите HTTP в Конфигураторе в разделе «Сервис → Параметры → Отладка».");
    };
    std::optional<Endpoint> endpoint;
    Strings hosts;
    if (!address.file()) {
        endpoint = Endpoint::parse(settings.clusterEndpoint(address.server));
        try { hosts = resolveHosts(endpoint->host, limit); }
        catch (const Error&) { checkTcp(); throw; }
    }
    auto begin = GetTickCount64();
    bool connected = false, profileChecked = false;
    do {
        limit.check();
        if (!window.enabled()) throw Error(L"Окно Конфигуратора закрыто или заблокировано диалогом.");
        if (address.file()) endpoint = localEndpoint(window.pid);
        if (endpoint) {
            Str ip = address.file() ? endpoint->host : connectedHost(window.pid, endpoint->port, hosts);
            if (!ip.empty()) {
                DebugSession session(*endpoint, address, ip);
                connected = true;
                try {
                    if (session.debuggerId(limit)) {
                        log(L"Сервер отладки " + endpoint->authority() + L", соединение с " + ip + L".");
                        return session;
                    }
                } catch (const HttpError&) {
                    if (!started || GetTickCount64() - begin >= 10000) throw;
                }
            }
        }
        // A live HTTP connection takes precedence over a stale setting on disk.
        // A missing connection by itself does not prove TCP/IP debugging.
        if (!connected && !profileChecked) {
            profileChecked = true;
            checkTcp();
        }
        limit.delay(GetTickCount64() - begin < 3000 ? 250 : 800);
    } while (started || GetTickCount64() - begin < 5000);
    if (connected) throw Error(L"Сервер отладки не подтвердил регистрацию отладчика для этой базы.");
    if (!endpoint) throw Error(L"Не найден локальный dbgs.exe этого Конфигуратора. Проверьте режим HTTP-отладки.");
    throw Error(L"У выбранного Конфигуратора нет соединения с " + endpoint->authority() +
                L". Проверьте настройки HTTP-отладки.");
}

Result attempt(const Link& link, const Settings& settings, const Cache& cache, const Options& options) {
    auto begin = GetTickCount64();
    auto elapsed = [begin] { return to_wstring(GetTickCount64() - begin) + L" мс."; };
    Deadline limit(settings.timeoutSeconds, options.cancel);
    Str stage = L"поиск Конфигуратора";
    auto progress = [&](const Str& text) { if (options.progress) options.progress(text); };
    try {
        progress(L"Проверяю адрес базы…");
        auto lease = cache.acquire(limit);
        auto bases = limit.read([] { return readBases(); });
        if (options.refreshOnly) {
            stage = L"обновление кэша UUID";
            progress(L"Обновляю кэш UUID…");
            cache.refresh({}, L"Запрошено обновление кэша UUID.", bases, settings.platformPath, limit);
            return {L"Кэш UUID обновлён за " + elapsed() + L"\r\n" + cache.index.native()};
        }
        stage = L"определение модуля и UUID";
        auto destination = limit.read([link, settings, cache] { return resolveUsing(link, settings, cache); });
        auto& target = destination.target;
        const auto& common = destination.commonName;
        if (!destination.refreshReason.empty()) {
            if (options.allowStart) {
                stage = L"выгрузка ConfigDumpInfo.xml";
                progress(L"Получаю UUID из ConfigDumpInfo.xml…");
                target = cache.refresh(link.module, destination.refreshReason, bases, settings.platformPath, limit);
                limit.reset(settings.timeoutSeconds);
            }
            if (!target && common.empty())
                throw Error(options.allowStart
                    ? L"Объект для " + link.module + L" отсутствует в новом ConfigDumpInfo.xml. Проверьте адрес и имя модуля."
                    : destination.refreshReason + L" В режиме --existing выгрузка отключена.");
        }
        progress(L"Ожидаю Конфигуратор…");
        auto [window, started] = openDesigner(link.address, bases, settings, options, limit, stage);
        Str action = started ? L"запущен" : L"найден";
        auto summary = [&] { return L" PID " + to_wstring(window.pid) + L", " + elapsed(); };
        log(L"Конфигуратор " + action + L"," + summary());
        if (!options.origin) window.activate();
        Result result{L"Конфигуратор " + action + L"."};
        if (!link.module.empty()) {
            stage = L"ожидание регистрации Конфигуратора на сервере HTTP-отладки";
            progress(L"Ожидаю подключение к серверу HTTP-отладки…");
            auto session = waitForDebugger(link.address, settings, window, started, options.allowStart, limit);
            stage = L"отправка команды перехода";
            if (target && link.line) {
                session.jump(*target, link, limit);
                result.message = L"Сервер отладки принял переход к " + target->fullName +
                                 L" (" + to_wstring(link.line) + L", " + to_wstring(link.column) + L").";
            } else {
                session.show(common, limit);
                result.message = L"Отправлена команда открыть " + common + L".";
            }
            if (!options.origin) window.activate();
            if (!target && link.line) {
                Str detail = options.allowStart ? L"В новом индексе нет UUID этого модуля."
                                                : L"В режиме --existing выгрузка отключена.";
                result.message = detail + L" " + result.message + L" Строка " + to_wstring(link.line) + L" не выбрана.";
                if (!link.text.empty()) result.message += L" Сообщение в 1С не передано.";
                result.partial = true;
            }
            if (!link.address.file()) {
                limit.delay(started ? 1000 : 300);
                if (!window.enabled()) {
                    if (!options.origin) window.activate();
                    result.message += L" Окно 1С закрыто или заблокировано диалогом. Проверьте вход в хранилище.";
                    result.partial = true;
                }
            }
        }
        // Let 1C finish opening the module and check for a repository dialog
        // before selecting the UI Automation target for a Codex request.
        if (options.origin) window.activate();
        result.message += summary();
        log(result.message);
        return result;
    } catch (const Timeout&) {
        Str reason = L"Истекло время ожидания. Этап — " + stage +
                     L". Проверьте диалоги входа в базу и хранилище, режим HTTP и адрес сервера отладки.";
        log(reason);
        throw Error(reason);
    } catch (const Busy&) { throw; }
    catch (const Cancelled&) { throw; }
    catch (const std::exception& e) {
        Str reason = stage + L" — " + message(e);
        log(reason);
        throw Error(reason);
    }
}
}
}

namespace cfg {
Result navigate(const Link& link, const Settings& settings, const Options& options) {
    nav::Cache cache(link.address);
    for (;;) {
        try { return nav::attempt(link, settings, cache, options); }
        catch (const nav::Busy& e) {
            if (!options.allowStart || !options.retry) throw;
            if (!options.retry(message(e))) throw Cancelled(L"Операция отменена.");
        }
    }
}
}
