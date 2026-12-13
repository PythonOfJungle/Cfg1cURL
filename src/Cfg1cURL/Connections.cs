using System.Buffers.Binary;
using System.ComponentModel;
using System.Diagnostics;
using System.Net;
using System.Runtime.InteropServices;

namespace Cfg1cURL;

internal static class Connections
{
    [DllImport("iphlpapi.dll")]
    private static extern int GetExtendedTcpTable(byte[]? table, ref int size, bool sort, int family, int tableClass, int reserved);

    private readonly record struct Connection(int Pid, int State, int LocalPort, IPAddress Remote, int Port);

    private static List<Connection> ReadTable(bool ipv6, int pid)
    {
        const int bufferTooSmall = 122, ownerPidAll = 5;
        int family = ipv6 ? 23 : 2;
        int size = 0;
        int rc = GetExtendedTcpTable(null, ref size, false, family, ownerPidAll, 0);
        byte[] bytes = [];
        for (int attempt = 0; rc == bufferTooSmall && attempt < 4; attempt++)
        {
            bytes = new byte[size + 2048];
            size = bytes.Length;
            rc = GetExtendedTcpTable(bytes, ref size, false, family, ownerPidAll, 0);
        }
        if (rc != 0) throw new Win32Exception(rc);
        var result = new List<Connection>();
        int stride = ipv6 ? 56 : 24;
        int count = BitConverter.ToInt32(bytes, 0);
        for (int i = 0; i < count; i++)
        {
            var row = bytes.AsSpan(4 + i * stride, stride);
            int process = BitConverter.ToInt32(row[^4..]);
            int state = BitConverter.ToInt32(row[(ipv6 ? 48 : 0)..]);
            if (state != 2 && (state != 5 || process != pid)) continue;
            var local = BinaryPrimitives.ReadUInt16BigEndian(row[(ipv6 ? 20 : 8)..]);
            var remote = BinaryPrimitives.ReadUInt16BigEndian(row[(ipv6 ? 44 : 16)..]);
            var ip = state == 2 ? IPAddress.None : new IPAddress(ipv6 ? row[24..40] : row[12..16]);
            result.Add(new(process, state, local, ip.IsIPv4MappedToIPv6 ? ip.MapToIPv4() : ip, remote));
        }
        return result;
    }

    private static bool IsLocalDebugger(int pid, int designer)
    {
        try
        {
            using var owner = Process.GetProcessById(designer);
            using var server = Process.GetProcessById(pid);
            if (!server.ProcessName.Equals("dbgs", StringComparison.OrdinalIgnoreCase) ||
                server.SessionId != owner.SessionId) return false;
            string? bin = Path.GetDirectoryName(owner.MainModule?.FileName);
            return bin != null && Launcher.IsDirectChild(pid, designer) && string.Equals(Path.Combine(bin, "dbgs.exe"),
                server.MainModule?.FileName, StringComparison.OrdinalIgnoreCase);
        }
        catch (Exception ex) when (ex is ArgumentException or Win32Exception or InvalidOperationException) { return false; }
    }

    internal static Uri? LocalEndpoint(int pid)
    {
        var table = ReadTable(false, pid);
        if (System.Net.Sockets.Socket.OSSupportsIPv6) table.AddRange(ReadTable(true, pid));
        var endpoints = (from connection in table
                         where connection.Pid == pid && connection.State == 5 && IPAddress.IsLoopback(connection.Remote)
                         join server in table.Where(s => s.State == 2) on connection.Port equals server.LocalPort
                         select (connection.Remote, connection.Port, server.Pid))
            .Distinct().Where(x => IsLocalDebugger(x.Pid, pid)).ToArray();
        return endpoints.Length switch
        {
            0 => null,
            1 => new UriBuilder("http", endpoints[0].Remote.ToString(), endpoints[0].Port).Uri,
            _ => throw new InvalidOperationException("Конфигуратор подключён к нескольким локальным серверам отладки.")
        };
    }

    internal static IPAddress? ConnectedHost(int pid, int port, IPAddress[] hosts)
    {
        var matches = new HashSet<IPAddress>();
        foreach (bool ipv6 in new[] { false, true })
        {
            if (ipv6 && !System.Net.Sockets.Socket.OSSupportsIPv6) break;
            foreach (var c in ReadTable(ipv6, pid))
                if (c.Pid == pid && c.State == 5 && c.Port == port && hosts.Contains(c.Remote))
                    matches.Add(c.Remote);
        }
        if (matches.Count > 1)
            throw new InvalidOperationException("Конфигуратор подключён к нескольким адресам указанного сервера отладки.");
        return matches.SingleOrDefault();
    }
}
