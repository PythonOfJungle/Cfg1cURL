using System.Xml;
using System.Xml.Linq;

namespace Cfg1cURL;

internal sealed record ModuleTarget(string FullName, Guid ObjectId, Guid PropertyId, int ExtId);

internal static class Metadata
{
    private static readonly Guid Common = new("d5963243-262e-4398-b4d7-fb16d06484f6");
    private static readonly Guid ObjectModule = new("a637f77f-3840-441d-a1c3-699c8c5cb7e0");
    private static readonly Guid Manager = new("d1b64a2c-8078-4982-8190-8f81aefda192");
    private static readonly Guid RecordSet = new("9f36fd70-4bf4-47f6-b235-935f73aab43f");
    private static readonly Guid ValueManager = new("3e58c91f-9aaa-4f42-8999-4baf33907b75");
    private static readonly Guid SettingsManager = new("0c8cad23-bf8c-468e-b49e-12f1927c048b");
    private static readonly Guid Form = new("32e087ab-1491-49b6-aba7-43571b41ac2b");
    private static readonly Guid Command = new("078a6af8-d22c-4248-9c33-7e90075a3d2c");

    private static readonly Dictionary<string, Guid> Application = new(StringComparer.OrdinalIgnoreCase)
    {
        ["МодульУправляемогоПриложения"] = new("d22e852a-cf8a-4f77-8ccb-3548e7792bea"),
        ["МодульОбычногоПриложения"] = new("a78d9ce3-4e0c-48d5-9863-ae7342eedf94"),
        ["МодульВнешнегоСоединения"] = new("a4a9c1e2-1e54-4c7f-af06-4ca341198fac"),
        ["МодульСеанса"] = new("9b7bbbae-9771-46f2-9e4d-2489e0ffc702")
    };

    private static readonly Dictionary<string, (string Folder, string Tag, Guid Extra)> Objects =
        new(StringComparer.OrdinalIgnoreCase)
        {
            ["Справочник"] = ("Catalogs", "Catalog", ObjectModule),
            ["Документ"] = ("Documents", "Document", ObjectModule),
            ["Отчет"] = ("Reports", "Report", ObjectModule),
            ["Обработка"] = ("DataProcessors", "DataProcessor", ObjectModule),
            ["ПланОбмена"] = ("ExchangePlans", "ExchangePlan", ObjectModule),
            ["ПланСчетов"] = ("ChartsOfAccounts", "ChartOfAccounts", ObjectModule),
            ["ПланВидовРасчета"] = ("ChartsOfCalculationTypes", "ChartOfCalculationTypes", ObjectModule),
            ["ПланВидовХарактеристик"] = ("ChartsOfCharacteristicTypes", "ChartOfCharacteristicTypes", ObjectModule),
            ["БизнесПроцесс"] = ("BusinessProcesses", "BusinessProcess", ObjectModule),
            ["Задача"] = ("Tasks", "Task", ObjectModule),
            ["РегистрСведений"] = ("InformationRegisters", "InformationRegister", RecordSet),
            ["РегистрНакопления"] = ("AccumulationRegisters", "AccumulationRegister", RecordSet),
            ["РегистрБухгалтерии"] = ("AccountingRegisters", "AccountingRegister", RecordSet),
            ["РегистрРасчета"] = ("CalculationRegisters", "CalculationRegister", RecordSet),
            ["Последовательность"] = ("Sequences", "Sequence", RecordSet),
            ["Константа"] = ("Constants", "Constant", ValueManager),
            ["Перечисление"] = ("Enums", "Enum", default),
            ["ЖурналДокументов"] = ("DocumentJournals", "DocumentJournal", default),
            ["КритерийОтбора"] = ("FilterCriteria", "FilterCriterion", default),
            ["ХранилищеНастроек"] = ("SettingsStorages", "SettingsStorage", default)
        };

    private sealed record Source(string FullName, Guid Property, string Tag, string FileName,
        string? ObjectName = null, string? CommandName = null, string? FormOwner = null)
    {
        public string IndexName => FormOwner != null ? $"{FormOwner}.Form.{ObjectName}" :
            CommandName != null ? $"{Tag}.{ObjectName}.Command.{CommandName}" :
            $"{Tag}.{ObjectName}";
    }

    internal static ModuleTarget? Resolve(string module, Guid? uuid, string? xmlRoot)
    {
        if (uuid == Guid.Empty)
            throw new ArgumentException("Нулевой UUID объекта недопустим.");

        var source = Describe(module);
        Guid? fromXml = string.IsNullOrWhiteSpace(xmlRoot) ? null : ReadId(xmlRoot, source);
        if (uuid.HasValue && fromXml.HasValue && uuid != fromXml)
            throw new InvalidOperationException($"UUID в ссылке и в выгрузке различаются для {source.FullName}.");

        return (uuid ?? fromXml) is Guid id
            ? new ModuleTarget(source.FullName, id, source.Property, source.Property == Form ? 1 : 0)
            : null;
    }

    internal static string? CommonObject(string module)
    {
        var parts = Split(module);
        if (parts.Length == 1 && !Application.ContainsKey(module))
            return $"ОбщийМодуль.{module}";
        if (parts.Length is 2 or 3 && Same(parts[0], "ОбщийМодуль") &&
            (parts.Length == 2 || Same(parts[2], "Модуль")))
            return $"ОбщийМодуль.{parts[1]}";
        return null;
    }

    private static bool Same(string? left, string right) => string.Equals(left, right, StringComparison.OrdinalIgnoreCase);

    private static string[] Split(string module)
    {
        var parts = module.Split('.');
        foreach (var part in parts)
        {
            if (part.Length is 0 or > 240 || char.IsDigit(part[0]) ||
                part.Any(c => c != '_' && !char.IsLetterOrDigit(c)) ||
                part.ToUpperInvariant() is "CON" or "AUX" or "NUL" or "PRN" ||
                part.Length == 4 && char.IsDigit(part[3]) && (Same(part[..3], "COM") || Same(part[..3], "LPT")))
                throw new ArgumentException("Недопустимое имя модуля 1С.");
        }
        return parts;
    }

    // Reverse the hierarchical XML dump layout. Describe remains authoritative for
    // which object kinds actually have a manager, record set, form, etc.
    internal static string ModuleFromFile(string relative)
    {
        var p = relative.Replace('\\', '/').Split('/');
        if (p.Length < 2 || !p[^1].EndsWith(".bsl", StringComparison.OrdinalIgnoreCase) ||
            p[..^1].Any(x => x.Length == 0 || x.Contains('.')))
            throw new ArgumentException("Ожидается путь к модулю в XML-выгрузке.");
        var folder = p[0].ToUpperInvariant();
        var file = p[^1].ToUpperInvariant();
        string? kind = Objects.FirstOrDefault(x => Same(x.Value.Folder, folder)).Key;
        string? name = (p.Length, folder, file) switch
        {
            (2, "EXT", "MANAGEDAPPLICATIONMODULE.BSL") => "МодульУправляемогоПриложения",
            (2, "EXT", "ORDINARYAPPLICATIONMODULE.BSL") => "МодульОбычногоПриложения",
            (2, "EXT", "EXTERNALCONNECTIONMODULE.BSL") => "МодульВнешнегоСоединения",
            (2, "EXT", "SESSIONMODULE.BSL") => "МодульСеанса",
            (4, "COMMONMODULES", "MODULE.BSL") => $"ОбщийМодуль.{p[1]}.Модуль",
            (4, "HTTPSERVICES", "MODULE.BSL") => $"HTTPСервис.{p[1]}.Модуль",
            (4, "WEBSERVICES", "MODULE.BSL") => $"WebСервис.{p[1]}.Модуль",
            (4, "COMMONCOMMANDS", "COMMANDMODULE.BSL") => $"ОбщаяКоманда.{p[1]}.МодульКоманды",
            (5, "COMMONFORMS", "MODULE.BSL") => $"ОбщаяФорма.{p[1]}.Форма",
            (4, _, "OBJECTMODULE.BSL") when kind != null => $"{kind}.{p[1]}.МодульОбъекта",
            (4, _, "MANAGERMODULE.BSL") when kind != null => $"{kind}.{p[1]}.МодульМенеджера",
            (4, _, "RECORDSETMODULE.BSL") when kind != null => $"{kind}.{p[1]}.МодульНабораЗаписей",
            (4, _, "VALUEMANAGERMODULE.BSL") when kind != null => $"{kind}.{p[1]}.МодульМенеджераЗначения",
            (6, _, "COMMANDMODULE.BSL") when kind != null && Same(p[2], "Commands")
                => $"{kind}.{p[1]}.Команда.{p[3]}.МодульКоманды",
            (7, _, "MODULE.BSL") when kind != null && Same(p[2], "Forms")
                => $"{kind}.{p[1]}.Форма.{p[3]}.Форма",
            _ => null
        };
        bool form = p.Length is 5 or 7;
        if (name == null || !Same(p[form ? ^3 : ^2], "Ext") || form && !Same(p[^2], "Form"))
            throw new ArgumentException($"Неизвестный путь к модулю. Проверьте корень XML-выгрузки и путь {relative}.");
        return Describe(name).FullName;
    }

    private static Source Describe(string module)
    {
        if (Application.TryGetValue(module, out var app))
            return new(module, app, "Configuration", "Configuration.xml");
        if (CommonObject(module) is { } common)
        {
            string name = common["ОбщийМодуль.".Length..];
            return new(common + ".Модуль", Common, "CommonModule", $"CommonModules/{name}.xml", name);
        }

        var p = module.Split('.');
        if (p.Length == 3)
        {
            if (Same(p[0], "ОбщаяФорма") && Same(p[2], "Форма"))
                return new(module, Form, "CommonForm", $"CommonForms/{p[1]}.xml", p[1]);
            if (Same(p[0], "ОбщаяКоманда") && Same(p[2], "МодульКоманды"))
                return new(module, Command, "CommonCommand", $"CommonCommands/{p[1]}.xml", p[1]);
            if (Same(p[0], "HTTPСервис") && Same(p[2], "Модуль"))
                return new(module, Common, "HTTPService", $"HTTPServices/{p[1]}.xml", p[1]);
            if (Same(p[0], "WebСервис") && Same(p[2], "Модуль"))
                return new(module, Common, "WebService", $"WebServices/{p[1]}.xml", p[1]);
        }
        if (p.Length is 3 or 5 && Objects.TryGetValue(p[0], out var obj))
        {
            string path = $"{obj.Folder}/{p[1]}";
            if (p.Length == 5)
            {
                if (Same(p[2], "Форма") && Same(p[4], "Форма"))
                    return new(module, Form, "Form", $"{path}/Forms/{p[3]}.xml", p[3], FormOwner: $"{obj.Tag}.{p[1]}");
                if (Same(p[2], "Команда") && Same(p[4], "МодульКоманды"))
                    return new(module, Command, obj.Tag, path + ".xml", p[1], p[3]);
            }
            else
            {
                Guid property = p[2].ToUpperInvariant() switch
                {
                    "МОДУЛЬМЕНЕДЖЕРА" when obj.Tag == "SettingsStorage" => SettingsManager,
                    "МОДУЛЬМЕНЕДЖЕРА" when obj.Tag != "Sequence" => Manager,
                    "МОДУЛЬОБЪЕКТА" when obj.Extra == ObjectModule => ObjectModule,
                    "МОДУЛЬНАБОРАЗАПИСЕЙ" when obj.Extra == RecordSet => RecordSet,
                    "МОДУЛЬМЕНЕДЖЕРАЗНАЧЕНИЯ" when obj.Extra == ValueManager => ValueManager,
                    _ => default
                };
                if (property != Guid.Empty)
                    return new(module, property, obj.Tag, path + ".xml", p[1]);
            }
        }
        throw new ArgumentException($"Не поддерживается модуль {module}.");
    }

    internal static string? FindFile(string root, string relative)
    {
        string file = root;
        try
        {
            foreach (var part in relative.Split('/'))
            {
                file = Path.Combine(file, part);
                if ((File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidOperationException($"Переход по файловой ссылке запрещён в выгрузке {relative}.");
            }
            return file;
        }
        catch (FileNotFoundException) { return null; }
        catch (DirectoryNotFoundException) { return null; }
    }

    private static Guid ParseId(string? value, string file) =>
        Guid.TryParseExact(value, "D", out Guid id) && id != Guid.Empty ? id :
            throw new InvalidOperationException($"В {file} отсутствует корректный UUID.");

    private static XmlReader CreateReader(Stream input) => XmlReader.Create(input, new XmlReaderSettings
    {
        DtdProcessing = DtdProcessing.Prohibit,
        XmlResolver = null,
        MaxCharactersInDocument = 64 * 1024 * 1024
    });

    internal static ModuleTarget? ReadCache(string file, string? module, bool publishing = false)
    {
        var source = module == null ? null : Describe(module);
        if ((File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0)
            throw new InvalidOperationException("Файл кэша не должен быть ссылкой.");
        using var input = File.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
        using var reader = CreateReader(input);
        var id = FromIndex(reader, source, true, publishing);
        return id is Guid value && source != null
            ? new ModuleTarget(source.FullName, value, source.Property, source.Property == Form ? 1 : 0)
            : null;
    }

    private static Guid? FromIndex(XmlReader reader, Source? source, bool validate = false, bool publishing = false)
    {
        if (reader.MoveToContent() != XmlNodeType.Element || reader.LocalName != "ConfigDumpInfo")
            throw new InvalidOperationException("Неверный формат ConfigDumpInfo.xml.");
        const string prefix = "Configuration.";
        string? key = source?.IndexName;
        string ns = reader.NamespaceURI;
        Guid? configuration = null;
        Guid? found = null;
        var ids = publishing ? new Dictionary<string, Guid>(StringComparer.OrdinalIgnoreCase) : null;
        while (reader.ReadToFollowing("Metadata", ns))
        {
            string? name = reader.GetAttribute("name");
            if (name == null) continue;
            if (ids != null && name.Split('.') is [_, _] or [_, _, "Form" or "Command", _])
            {
                var objectId = ParseId(reader.GetAttribute("id"), "ConfigDumpInfo.xml");
                if (!ids.TryAdd(name, objectId) && ids[name] != objectId)
                    throw new InvalidOperationException("В индексе разные UUID одного объекта.");
            }
            bool root = name.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) && name.Length > prefix.Length &&
                        name.IndexOf('.', prefix.Length) < 0;
            if (root) configuration = ParseId(reader.GetAttribute("id"), "ConfigDumpInfo.xml");
            if (source == null || !(source.Tag == "Configuration" ? root : Same(name, key!))) continue;
            var id = ParseId(reader.GetAttribute("id"), "ConfigDumpInfo.xml");
            if (!validate) return id;
            if (found.HasValue && found != id) throw new InvalidOperationException("В индексе разные UUID одного объекта.");
            found = id;
        }
        if (validate && configuration == null)
            throw new InvalidOperationException("В ConfigDumpInfo.xml отсутствует UUID конфигурации.");
        return found;
    }

    private static Guid? ReadId(string root, Source source)
    {
        if (!Path.IsPathFullyQualified(root))
            throw new ArgumentException("Укажите полный путь к каталогу XML-выгрузки.");
        root = Path.GetFullPath(root);
        string relative = source.FileName;
        try
        {
            var file = FindFile(root, relative);
            if (file is null)
            {
                relative = "ConfigDumpInfo.xml";
                file = FindFile(root, relative);
                if (file is null) return null;
            }
            using var input = File.OpenRead(file);
            using var reader = CreateReader(input);
            if (relative == "ConfigDumpInfo.xml") return FromIndex(reader, source);
            XElement xml = XElement.Load(reader);
            var ns = xml.Name.Namespace;
            var obj = xml.Element(ns + source.Tag);
            var properties = obj?.Element(ns + "Properties");
            if (xml.Name.LocalName != "MetaDataObject" || obj is null ||
                source.ObjectName is { } expected && !Same((string?)properties?.Element(ns + "Name"), expected))
                throw new InvalidOperationException($"Объект в {source.FileName} не соответствует ссылке.");
            if (source.Property == Form && (string?)properties?.Element(ns + "FormType") != "Managed")
                throw new InvalidOperationException("Поддерживаются только управляемые формы.");
            if (source.CommandName is { } command)
            {
                obj = obj.Element(ns + "ChildObjects")?.Elements(ns + "Command")
                    .SingleOrDefault(c => Same((string?)c.Element(ns + "Properties")?.Element(ns + "Name"), command));
                if (obj is null)
                    throw new InvalidOperationException($"Команда {command} отсутствует в {source.FileName}.");
            }
            return ParseId((string?)obj.Attribute("uuid"), source.FileName);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or XmlException)
        {
            throw new InvalidOperationException($"Не удалось прочитать XML-выгрузку {relative}.", ex);
        }
    }
}
