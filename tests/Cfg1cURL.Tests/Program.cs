using System.Net;
using System.Text;
using System.Xml.Linq;
using Cfg1cURL;
using Cfg1cURL.Tests;

void Check(bool ok, [System.Runtime.CompilerServices.CallerArgumentExpression(nameof(ok))] string? test = null)
{
    if (!ok) throw new Exception(test);
}

void Reject(Action action, string? context = null)
{
    try { action(); }
    catch (Exception ex) when (ex is ArgumentException or InvalidOperationException) { return; }
    throw new Exception("Приняты некорректные данные. " + context);
}

LauncherTests.Run();
Console.WriteLine("OK  launcher, ibases, authorization");
MetadataTests.Run();
Console.WriteLine("OK  XML, ConfigDumpInfo, direct UUID");
CodexTests.Run();
Console.WriteLine("OK  Codex JSON, XML paths, base selection, TOML registration, focus policy");
AgentTests.Run();
Console.WriteLine("OK  agent commands, skill lifecycle, project editor, concurrent edits, logging");
CacheTests.Run();
Console.WriteLine("OK  per-base UUID cache, lookup, validation, atomic refresh");
var settings = new Settings();
var longAddress = "cfg1c://server/host/" + new string('Я', 63);
Check(Destination.Resolve(NavigationLink.Parse(longAddress + "A?module=Обмен"), settings).CommonName != null);
Check(Destination.Resolve(NavigationLink.Parse(longAddress + "Б"), settings).CommonName == null);
Reject(() => Destination.Resolve(NavigationLink.Parse(longAddress + "Б?module=Обмен"), settings));
var sample = NavigationLink.Parse("cfg1c://server/SERVER:2541/База?module=ПереходА&line=33");
Check(sample.Address.Name == "База" && sample.Module == "ПереходА" && sample.Line == 33 && sample.Column == 1);
Check(sample.Address.Key.Equals(NavigationLink.Parse("cfg1c://server/server:2541/%D0%B1аза").Address.Key,
    StringComparison.OrdinalIgnoreCase));
Check(NavigationLink.Parse("cfg1c://file/C:/Базы/Тест%20один").Address.Name == @"C:\Базы\Тест один");
Check(NavigationLink.Parse("cfg1c://file//nas/share/Каталог").Address.Name == @"\\nas\share\Каталог");
foreach (var path in new[] { @"\\nas\share\База", @"C:\Каталог\Моя база#1", @"C:\abc\%20", @"C:\" })
    Check(NavigationLink.Parse(BaseAddress.File(path).Key).Address.Name == path);
foreach (string wrong in new[] { "https://server/s/b", "cfg1c://server/host;bad/b", "cfg1c://server/user@host/b",
    "cfg1c://server/host:65537/b", "cfg1c://file/relative", "cfg1c://file/C:/../file",
    "cfg1c://file/C:/temp/%22bad", "cfg1c://file/C:/temp?line=25", "cfg1c://server/test/base?module=A&line=1&Line=3",
    "cfg1c://server/server/base?module=name&line=1&uuid=test", "cfg1c://server/test/base?module=bad%2Fvalue",
    "cfg1c://server/host/base?module=M&column=2", "cfg1c://server/host/base?module=M&line=0",
    "cfg1c://server/host/base?module=M&execute=anything", "cfg1c://server/host/base?module=M&line=1#test" })
    Reject(() => NavigationLink.Parse(wrong), wrong);
Console.WriteLine("OK  URL, UNC, escaping, invalid arguments");
Check(settings.ClusterEndpoint("SERVER:2541").Port == 1550);
settings.DebugServers["SERVER:2541"] = "http://debug:2550";
Check(settings.ClusterEndpoint("server:2541") == new Uri("http://debug:2550/"));
Reject(() => Settings.Endpoint("http://user:pass@server:1550/"));
Reject(() => Settings.Endpoint("file:///C:/Test"));
Reject(() => Settings.Endpoint("http://host:1550/path"));
Reject(() => Destination.Resolve(NavigationLink.Parse("cfg1c://server/host/base?module=Документ.Тест.МодульОбъекта"), settings));
var link = NavigationLink.Parse("cfg1c://file/C:/bases/demo?module=ПереходА&line=6&uuid=efcb0286-e25a-4212-8198-ee6a000e0388");
var destination = Destination.Resolve(link, settings);
Check(destination.Target?.ObjectId == link.Uuid);
var withUuid = NavigationLink.Parse(link.WithUuid(destination.Target!)!);
Check(withUuid == link with { Module = "ОбщийМодуль.ПереходА.Модуль" });
Check(Destination.Resolve(withUuid, new Settings()).Target == destination.Target);
var encoded = NavigationLink.Parse("cfg1c://file/C:/Базы/Тест%20%231%25?module=ПереходА&line=5&column=8");
var portable = NavigationLink.Parse(encoded.WithUuid(destination.Target!)!);
Check(portable.Address == encoded.Address && portable.Column == 8 && portable.Line == 5 && portable.Uuid == link.Uuid);
Check(Destination.Resolve(sample, settings).CommonName == "ОбщийМодуль.ПереходА");
Console.WriteLine("OK  endpoint overrides, destination validation");
const string message = "Проверить НДС 20% & сумму + итог #42? «тест» = %26";
const string sourceUrl = "cfg1c://file/C:/bases/demo?module=ПереходА&line=6";
var custom = NavigationLink.Parse(sourceUrl + "&text=" + Uri.EscapeDataString(message));
Check(custom.Text == message);
Check(NavigationLink.Parse(custom.WithUuid(destination.Target!)!) == withUuid with { Text = message });
Check(link.Text == null && !link.WithUuid(destination.Target!)!.Contains("&text="));
Check(NavigationLink.Parse(sourceUrl + "&text=" + new string('Я', 1400)).WithUuid(destination.Target!) == null);
Check(NavigationLink.Parse(sourceUrl + "&TeXt=А+%2B+Б%3D%22В%22").Text == "А + Б=\"В\"");
Check(Destination.Resolve(custom, settings).RefreshReason != null);
foreach (string value in new[] { "", "%20", "++", "a%00b", "abc%0D%0AСтрока", "abc%E2%80%A8x", "a&TEXT=b" })
    Reject(() => NavigationLink.Parse(sourceUrl + "&text=" + value), value);
Reject(() => NavigationLink.Parse("cfg1c://server/host/db?module=Обмен&text=Пример"));
Console.WriteLine("OK  text, URL round trip, missing UUID, invalid messages");
foreach (var addr in new[] { sample.Address, link.Address })
{
    using var dbg = new DebugSession(new Uri("http://localhost:1550"), addr, IPAddress.Loopback);
    var alias = addr.IsFile ? "DefAlias" : addr.Name;
    var xml = dbg.ForLine(destination.Target!, 6, 9);
    XNamespace t = "http://v8.1c.ru/8.3/debugger/dbgtgtRemoteRequestResponse";
    XNamespace rte = "http://v8.1c.ru/8.3/debugger/debugRTEInfo";
    Check((string?)xml.Element(t + "infoBaseAlias") == alias);
    var raw = Convert.FromBase64String(xml.Element(t + "targetIDStr")!.Value);
    Check(Encoding.UTF8.GetString(raw.AsSpan(101,raw.Length - 102)) == alias);
    Check((bool?)xml.Element(t + "requestConnection") == false);
    var error = xml.Element(t + "errorInfo")!;
    Check((int?)error.Element(rte + "posInLine") == 9 && (int?)error.Element(rte + "lineNo") == 6);
    var customXml = dbg.ForLine(destination.Target!, 6, 9, custom.Text).Element(t + "errorInfo")!;
    string Decode(XElement info, string field) =>
        Encoding.UTF8.GetString(Convert.FromBase64String(info.Element(rte + field)!.Value));
    foreach (string field in new[] { "descr", "presentation", "longPresentation" })
    {
        Check(Decode(error, field) == "ОбщийМодуль.ПереходА.Модуль(6)");
        Check(Decode(customXml, field) == message);
    }
    Check(Decode(dbg.ForLine(destination.Target!, 6, 9, "").Element(t + "errorInfo")!, "longPresentation")
        == "ОбщийМодуль.ПереходА.Модуль(6)");
    Check(dbg.ForObject("ОбщийМодуль.Обмен").Element(t + "errorInfo") == null);
}
Console.WriteLine("OK  HTTP request data (offline)");

if (args is ["--lab"]) await LabTests.Run();
