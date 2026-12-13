namespace Cfg1cURL;

internal static class Documentation
{
    internal static string Name => $"Cfg1cURL {typeof(Documentation).Assembly.GetName().Version!.ToString(3)}";

    internal static string Manual
    {
        get
        {
            using var stream = typeof(Documentation).Assembly.GetManifestResourceStream("Cfg1cURL.Manual")
                ?? throw new InvalidOperationException("В сборке отсутствует руководство.");
            using var reader = new StreamReader(stream);
            return reader.ReadToEnd();
        }
    }

    internal static string Help => $"""
        {Name} — переход в Конфигуратор 1С по адресу cfg1c://

        Cfg1cURL.exe [команда] [URL]
          Без аргументов       Окно программы, F1 открывает справку
          --help, -h, /?       Краткая справка
          --manual             Полное руководство в Markdown, UTF-8
          --version            Версия программы
          --check URL          Проверить адрес и UUID без запуска 1С
          --existing URL       Только открытый Конфигуратор, без выгрузки
          --open URL           Перейти, при необходимости запустить 1С
          --refresh URL        Обновить кэш UUID без перехода
          --url URL            Открыть из Windows, с диалогами
          --status             Статус протокола (installed, free, occupied)
          --register           Зарегистрировать отдельный EXE для текущего пользователя
          --unregister         Снять ручную регистрацию этой копии

        Cfg1cURL.exe --check "cfg1c://server/host/Base?module=Обмен&line=12&column=3"
        Cfg1cURL.exe --open "cfg1c://file/C:/Bases/Test?module=Обмен&line=7&text=Проверить%20сумму"

        Для прямого вызова регистрация не нужна. Переход к коду требует HTTP-отладки.
        При обновлении кэша возможен диалог. Для проверки агентом начните с --check.
        Код 0 означает успех, 1 — ошибку, 2 — отмену, 3 — неполный результат.
        В PowerShell 7 используйте .\Cfg1cURL.exe --manual | Out-String
        """;
}
