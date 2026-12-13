namespace Cfg1cURL.Tests;

internal static class MetadataTests
{
    public static void Run()
    {
        var root = Directory.CreateTempSubdirectory("Cfg1cURL-Metadata-");
        try
        {
            var id = Guid.NewGuid();
            var child = Guid.NewGuid();
            var common = new ModuleTarget("ОбщийМодуль.Обмен.Модуль", id,
                new Guid("d5963243-262e-4398-b4d7-fb16d06484f6"), 0);
            Check(Metadata.Resolve("Обмен", id, null) == common);
            Check(Metadata.Resolve("Обмен", id, root.FullName) == common);
            Check(Metadata.Resolve("Обмен", null, root.FullName) is null);
            Check(Metadata.CommonObject("Обмен") == "ОбщийМодуль.Обмен");
            Check(Metadata.CommonObject("МодульСеанса") is null);
            Check(Metadata.CommonObject("Справочник.Имя.МодульОбъекта") is null);
            File.WriteAllText(Path.Combine(root.FullName, "ConfigDumpInfo.xml"), $"""
                <ConfigDumpInfo xmlns="http://v8.1c.ru/8.3/xcf/dumpinfo"><ConfigVersions>
                  <Metadata name="Configuration.Тест.Модуль" id="{child}.6"/>
                  <Metadata name="Configuration.Тест" id="{id}"/>
                  <Metadata name="CommonModule.Обмен" id="{id}"/>
                  <Metadata name="Document.Заказ" id="{id}">
                    <Metadata name="Document.Заказ.Command.Печать" id="{child}"/>
                  </Metadata>
                  <Metadata name="Document.Заказ.Form.Список" id="{child}"/>
                </ConfigVersions></ConfigDumpInfo>
                """);
            Check(Resolve("Обмен") == common);
            Check(Resolve("МодульУправляемогоПриложения").ObjectId == id);
            Check(Resolve("Документ.Заказ.Команда.Печать.МодульКоманды").ObjectId == child);
            Check(Resolve("Документ.Заказ.Форма.Список.Форма").ObjectId == child);
            Check(Metadata.Resolve("Другой", null, root.FullName) is null);
            Write("CommonModules/Обмен.xml", $"<CommonModule uuid='{id}'><Properties><Name>Обмен</Name></Properties></CommonModule>");
            Check(Resolve("ОбщийМодуль.Обмен.Модуль") == common);
            Check(Resolve("ОбщийМодуль.Обмен") == common);
            Reject(() => Metadata.Resolve("Обмен", child, root.FullName));
            Reject(() => Metadata.Resolve("Обмен", Guid.Empty, null));
            Write("Configuration.xml", $"<Configuration uuid='{id}'/>");
            Check(Resolve("МодульУправляемогоПриложения").ObjectId == id);
            Check(Resolve("МодульСеанса").PropertyId == new Guid("9b7bbbae-9771-46f2-9e4d-2489e0ffc702"));
            Write("Documents/Заказ.xml", $"""
                <Document uuid="{id}"><Properties><Name>Заказ</Name></Properties>
                <ChildObjects><Command uuid="{child}"><Properties><Name>Печать</Name></Properties></Command></ChildObjects>
                </Document>
                """);
            Check(Resolve("Документ.Заказ.МодульОбъекта").PropertyId == new Guid("a637f77f-3840-441d-a1c3-699c8c5cb7e0"));
            Check(Resolve("Документ.Заказ.МодульМенеджера").PropertyId == new Guid("d1b64a2c-8078-4982-8190-8f81aefda192"));
            Check(Resolve("Документ.Заказ.Команда.Печать.МодульКоманды").ObjectId == child);
            Reject(() => Resolve("Документ.Заказ.Команда.Другая.МодульКоманды"));
            Reject(() => Resolve("Документ.Заказ.МодульНабораЗаписей"));
            Check(Metadata.Resolve("РегистрСведений.Цены.МодульНабораЗаписей", id, null)?.PropertyId ==
                new Guid("9f36fd70-4bf4-47f6-b235-935f73aab43f"));
            Write("Documents/Заказ/Forms/Список.xml",
                $"<Form uuid='{child}'><Properties><Name>Список</Name><FormType>Managed</FormType></Properties></Form>");
            var form = Resolve("Документ.Заказ.Форма.Список.Форма");
            Check(form.ExtId == 1 && form.ObjectId == child && form.PropertyId == new Guid("32e087ab-1491-49b6-aba7-43571b41ac2b"));
            Write("CommonForms/Обычная.xml",
                $"<CommonForm uuid='{id}'><Properties><Name>Обычная</Name><FormType>Ordinary</FormType></Properties></CommonForm>");
            Reject(() => Resolve("ОбщаяФорма.Обычная.Форма"));
            foreach (string value in new[] { "../Файл", "ОбщийМодуль.Обмен:поток.Модуль", @"..\Имя", "CON", "ОбщийМодуль..Модуль" })
                Reject(() => Metadata.Resolve(value, id, null));
            Write("CommonModules/Обмен.xml", $"<CommonModule uuid='{child}'><Properties><Name>Обмен</Name></Properties></CommonModule>");
            Check(Resolve("Обмен").ObjectId == child);
            File.WriteAllText(Path.Combine(root.FullName, "Configuration.xml"),
                $"<!DOCTYPE MetaDataObject><MetaDataObject><Configuration uuid='{id}'/></MetaDataObject>");
            Reject(() => Resolve("МодульСеанса"));

            ModuleTarget Resolve(string name) =>
                Metadata.Resolve(name, null, root.FullName) ?? throw new Exception($"Не найден модуль {name}.");

            void Write(string file, string body)
            {
                var path = Path.Combine(root.FullName, file);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllText(path, $"<MetaDataObject xmlns='http://v8.1c.ru/8.3/MDClasses'>{body}</MetaDataObject>");
            }
        }
        finally
        {
            root.Delete(true);
        }
    }

    private static void Check(bool success, [System.Runtime.CompilerServices.CallerArgumentExpression(nameof(success))] string? message = null)
    {
        if (!success) throw new Exception(message);
    }

    private static void Reject(Action action)
    {
        try { action(); }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException) { return; }
        throw new Exception("Приняты неверные метаданные.");
    }
}
