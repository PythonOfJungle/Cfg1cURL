namespace Cfg1cURL.Tests;

internal static class CacheTests
{
    public static void Run()
    {
        var temp = Directory.CreateTempSubdirectory("Cfg1cURL-Cache-");
        try
        {
            var link = NavigationLink.Parse("cfg1c://server/Кластер:2541/База?module=Обмен&line=16&text=Сумма");
            var settings = new Settings();
            MetadataCache Cache(BaseAddress address) => new(address, temp.FullName);
            var cache = Cache(link.Address);
            Destination Resolve(NavigationLink request) => Destination.Resolve(request, settings, cache);
            Check(cache.IndexPath == Cache(BaseAddress.Cluster("кластер:2541", "БАЗА")).IndexPath);
            Check(cache.IndexPath != Cache(BaseAddress.Cluster("Кластер", "База")).IndexPath);
            Check(cache.IndexPath != Cache(BaseAddress.Cluster("Кластер:2541", "Другой")).IndexPath);
            Check(cache.IndexPath != Cache(BaseAddress.File(@"C:\База")).IndexPath);
            Check(Resolve(link).RefreshReason != null && !Directory.Exists(cache.DirectoryPath));
            Check(Resolve(NavigationLink.Parse(link.Address.Key)).RefreshReason == null);
            Check(Resolve(NavigationLink.Parse(link.Address.Key + "?module=Обмен")).RefreshReason == null);
            var direct = Guid.NewGuid();
            Check(Resolve(link with { Uuid = direct }).Target?.ObjectId == direct);
            var document = link with { Module = "Документ.Заказ.МодульОбъекта" };
            Check(Resolve(document).RefreshReason != null);
            var common = Guid.NewGuid();
            var order = Guid.NewGuid();
            var configuration = Guid.NewGuid();
            string Xml(Guid id) => $"""
                <ConfigDumpInfo xmlns="http://v8.1c.ru/8.3/xcf/dumpinfo"><ConfigVersions>
                <Metadata name="CommonModule.Обмен" id="{id}"/>
                <Metadata name="Configuration.Стенд" id="{configuration}"/>
                <Metadata name="Document.Заказ" id="{order}"/>
                </ConfigVersions></ConfigDumpInfo>
                """;
            Directory.CreateDirectory(cache.DirectoryPath);
            var staging = Path.Combine(cache.DirectoryPath, "temp.xml");
            File.WriteAllText(staging, Xml(common));
            Check(cache.Publish(staging, link.Module, default)?.ObjectId == common);
            File.SetLastWriteTimeUtc(cache.IndexPath, DateTime.UtcNow.AddYears(-10));
            Check(Resolve(link).Target?.ObjectId == common);
            Check(Resolve(document).Target?.ObjectId == order);
            Check(Resolve(link with { Module = "МодульСеанса" }).Target?.ObjectId == configuration);
            Check(Resolve(link with { Module = "Новый" }).RefreshReason != null);
            Check(Resolve(link with { Uuid = direct }).Target?.ObjectId == direct);
            Check(!File.Exists(staging));
            foreach (var requested in new[] { link.Module, null })
            foreach (var invalid in new[] { "<ConfigDumpInfo/>", "<Wrong/>", Xml(common)[..^5],
                Xml(common).Replace(common.ToString(), "bad"), Xml(common).Replace(order.ToString(), "bad"),
                Xml(common).Replace("</ConfigVersions>", """<Metadata name="Document.Заказ.Form.Тест" id="bad"/></ConfigVersions>""") })
            {
                File.WriteAllText(staging, invalid);
                try { cache.Publish(staging, requested, default); throw new Exception("Принята неверная выгрузка."); }
                catch (Exception ex) when (ex is InvalidOperationException or System.Xml.XmlException) { }
                Check(Resolve(link).Target?.ObjectId == common);
            }
            File.WriteAllText(staging, Xml(direct));
            try { cache.Publish(staging, null, new CancellationToken(true)); throw new Exception("Отмена проигнорирована."); }
            catch (OperationCanceledException) { }
            Check(Resolve(link).Target?.ObjectId == common);
            cache.Publish(staging, null, default);
            Check(Resolve(link).Target?.ObjectId == direct);
            var dump = Path.Combine(temp.FullName, "ConfigDumpInfo.xml");
            File.WriteAllText(dump, Xml(direct));
            settings.XmlRoots[link.Address.Key] = temp.FullName;
            Check(Resolve(link).Target?.ObjectId == direct);
            File.WriteAllText(dump, Xml(order));
            try { Resolve(link); throw new Exception("Пропущен конфликт UUID кэша и выгрузки."); }
            catch (InvalidOperationException ex) when (ex.Message.Contains("--refresh")) { }
            Check(Resolve(link with { Uuid = order }).Target?.ObjectId == order);
            File.WriteAllText(cache.IndexPath, Xml(common)[..^3]);
            Check(Resolve(link).Target?.ObjectId == order);
            File.WriteAllText(dump, "<ConfigDumpInfo>");
            Check(Resolve(link).RefreshReason != null);
        }
        finally { temp.Delete(true); }
    }

    private static void Check(bool success, [System.Runtime.CompilerServices.CallerArgumentExpression(nameof(success))] string? message = null)
    {
        if (!success) throw new Exception(message);
    }
}
