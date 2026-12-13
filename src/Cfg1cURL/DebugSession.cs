using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Xml;
using System.Xml.Linq;

namespace Cfg1cURL;

internal sealed class DebugSession : IDisposable
{
    private readonly HttpClient client;
    private static readonly XNamespace D = "http://v8.1c.ru/8.3/debugger/debugBaseData";
    private static readonly XNamespace T = "http://v8.1c.ru/8.3/debugger/dbgtgtRemoteRequestResponse";
    private static readonly XNamespace E = "http://v8.1c.ru/8.3/debugger/debugRTEInfo";
    private readonly string alias;
    private readonly string target;
    private readonly Uri endpoint;

    public DebugSession(Uri endpoint, BaseAddress address, IPAddress ip)
    {
        this.endpoint = endpoint;
        alias = AliasFor(address);
        target = NewTarget(alias);
        client = new HttpClient(new SocketsHttpHandler
        {
            AllowAutoRedirect = false,
            UseProxy = false,
            UseCookies = false,
            ConnectTimeout = TimeSpan.FromSeconds(4),
            ConnectCallback = async (_, token) =>
            {
                var socket = new Socket(ip.AddressFamily, SocketType.Stream, ProtocolType.Tcp) { NoDelay = true };
                try
                {
                    await socket.ConnectAsync(ip, endpoint.Port, token);
                    return new NetworkStream(socket, ownsSocket: true);
                }
                catch { socket.Dispose(); throw; }
            }
        }) { Timeout = TimeSpan.FromSeconds(10), MaxResponseContentBufferSize = 65536 };
    }

    public void Dispose() => client.Dispose();

    internal static string AliasFor(BaseAddress address)
    {
        string alias = address.IsFile ? "DefAlias" : address.Name;
        if (Encoding.UTF8.GetByteCount(alias) > 127)
            throw new ArgumentException("Для этого формата отладки имя базы должно укладываться в 127 байт UTF-8.");
        return alias;
    }

    private static string NewTarget(string alias)
    {
        var name = Encoding.UTF8.GetBytes(alias);
        var version = Guid.NewGuid().ToByteArray();
        byte[] data = [0x4b, 10, 0x81, 0x81, 0x81, 0x81, 0x82, 0x81, 0x95, .. version,
            0x95, .. Guid.NewGuid().ToByteArray(), 0x81, 0x95, .. Guid.NewGuid().ToByteArray(),
            0x9a, 20, .. version, 0, 0, 0, 0, 0x95, .. Guid.NewGuid().ToByteArray(),
            0x9a, (byte)name.Length, .. name, 0x20];
        return Convert.ToBase64String(data);
    }

    private XElement Envelope(params XElement[] fields) =>
        new(D + "request", new XAttribute(XNamespace.Xmlns + "t", T), new XAttribute(XNamespace.Xmlns + "e", E),
            new XElement(T + "infoBaseAlias", alias), new XElement(T + "targetIDStr", target), fields);

    internal XElement ForLine(ModuleTarget module, int line, int column, string? message = null)
    {
        string description = string.IsNullOrWhiteSpace(message) ? $"{module.FullName}({line})" : message;
        string text = Convert.ToBase64String(Encoding.UTF8.GetBytes(description));
        return Envelope(new XElement(T + "requestConnection", false),
            new XElement(T + "errorInfo",
                new XElement(E + "errorType", "BSLRuntime"),
                new XElement(E + "moduleID",
                    new XElement(D + "objectID", module.ObjectId),
                    new XElement(D + "propertyID", module.PropertyId),
                    module.ExtId == 0 ? null : new XElement(D + "extId", module.ExtId)),
                new XElement(E + "moduleName", module.FullName),
                new XElement(E + "lineNo", line),
                new XElement(E + "descr", text),
                new XElement(E + "srcLine"),
                new XElement(E + "posInLine", column),
                new XElement(E + "presentation", text),
                new XElement(E + "longPresentation", text)));
    }

    internal XElement ForObject(string name) => Envelope(new XElement(T + "metadataObjectName", name));

    private async Task<byte[]> PostAsync(string command, XElement body, CancellationToken token)
    {
        var url = new Uri(endpoint, "/e1crdbg/RemoteDebuggerRunTime?cmd=" + command);
        string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>" + body.ToString(SaveOptions.DisableFormatting);
        using var request = new HttpRequestMessage(HttpMethod.Post, url)
        {
            Content = new StringContent(xml, Encoding.UTF8, "application/xml")
        };
        request.Headers.Accept.ParseAdd("application/xml");
        using var response = await client.SendAsync(request, token);
        if (response.StatusCode == HttpStatusCode.NoContent && command == "idOfDebuggerUI") return [];
        if (response.StatusCode != HttpStatusCode.OK)
            throw new InvalidOperationException($"Сервер отладки {endpoint.Authority} ответил HTTP {(int)response.StatusCode} на {command}.");
        return await response.Content.ReadAsByteArrayAsync(token);
    }

    public async Task<Guid?> DebuggerIdAsync(CancellationToken token)
    {
        var bytes = await PostAsync("idOfDebuggerUI", Envelope(), token);
        if (bytes.Length == 0) return null;
        using var stream = new MemoryStream(bytes);
        using var reader = XmlReader.Create(stream, new() { DtdProcessing = DtdProcessing.Prohibit, XmlResolver = null });
        var response = XElement.Load(reader);
        if (response.Name != D + "response")
            throw new InvalidOperationException("Получен неожиданный ответ на запрос идентификатора отладчика.");
        return Guid.TryParse(response.Element(T + "idOfDebuggerUI")?.Value, out var guid) && guid != Guid.Empty
            ? guid : null;
    }

    public Task ShowAsync(string name, CancellationToken token) =>
        PostAsync("showMetadataObject", ForObject(name), token);

    public Task JumpAsync(ModuleTarget module, int line, int column, string? message, CancellationToken token) =>
        PostAsync("endErrorViewInfos", ForLine(module, line, column, message), token);
}
