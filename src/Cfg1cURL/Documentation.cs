namespace Cfg1cURL;

internal static class Documentation
{
    internal static string Name => $"Cfg1cURL {typeof(Documentation).Assembly.GetName().Version!.ToString(3)}";

    internal static string Manual => ReadResource("Cfg1cURL.Manual");
    internal static string Skill => ReadResource("Cfg1cURL.Skill");
    internal static string Licenses => ReadResource("Cfg1cURL.Tomlyn.License");

    private static string ReadResource(string resource)
    {
        using var stream = typeof(Documentation).Assembly.GetManifestResourceStream(resource)
            ?? throw new InvalidOperationException($"В сборке отсутствует ресурс {resource}.");
        using var reader = new StreamReader(stream);
        return reader.ReadToEnd();
    }

    internal static string Help => $"""
        {Name} — переход в Конфигуратор 1С по адресу cfg1c://

        Cfg1cURL.exe [команда] [URL]
          Без аргументов       Окно программы, F1 открывает справку
          --help, -h, /?       Краткая справка
          --manual             Полное руководство в Markdown, UTF-8
          --licenses           Лицензии сторонних компонентов
          --version            Версия программы
          --check URL          Проверить адрес и UUID без запуска 1С
          --existing URL       Только открытый Конфигуратор, без выгрузки
          --open URL           Перейти, при необходимости запустить 1С
          --refresh URL        Обновить кэш UUID без перехода
          --url URL            Открыть из Windows, с диалогами
          --status             Статус протокола (installed, free, occupied)
          --register           Зарегистрировать отдельный EXE для текущего пользователя
          --unregister         Снять ручную регистрацию этой копии
          --register-codex     Подключить обработчик и навык, затем перезапустите Codex
          --unregister-codex   Отключить обработчик и навык этой копии
          --codex JSON         Обработать путь и позицию из Codex (json_argument)
          --check-codex JSON   Показать адрес или explorer без запуска приложений

        Команды агента возвращают JSON. BASE — адрес cfg1c:// без параметров.
          --list-bases         Имена и адреса баз пользователя
          --list-bindings      Привязки баз к XML-выгрузкам
          --bind BASE DIR [--replace] [--share]  Привязать базу к корню выгрузки
          --unbind BASE        Удалить привязку базы
          --resolve FILE       Проверить путь к модулю без запуска приложений
          --codex-project DIR [--replace]  Выбрать Cfg1cURL для проекта Codex

        Cfg1cURL.exe --check "cfg1c://server/host/Base?module=Обмен&line=12&column=3"
        Cfg1cURL.exe --open "cfg1c://file/C:/Bases/Test?module=Обмен&line=7&text=Проверить%20сумму"

        Для прямого вызова регистрация не нужна. Переход к коду требует HTTP-отладки.
        При обновлении кэша возможен диалог. Для проверки агентом начните с --check.
        Код 0 означает успех, 1 — ошибку, 2 — отмену, 3 — неполный результат.
        В PowerShell 7 используйте .\Cfg1cURL.exe --manual | Out-String
        """;
}
