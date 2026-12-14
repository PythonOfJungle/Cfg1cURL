#include "nav_internal.hpp"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <set>
#include <tuple>

namespace cfg::nav {
namespace {
struct Winsock {
    Winsock() {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data))
            throw Error(L"Не удалось инициализировать сетевую подсистему.");
    }
    ~Winsock() { WSACleanup(); }
};

using Table = std::vector<TcpPair>;

Str numericIp(int family, const void* data) {
    if (family == AF_INET6) {
        IN6_ADDR addr;
        memcpy(&addr, data, sizeof addr);
        if (IN6_IS_ADDR_V4MAPPED(&addr)) return numericIp(AF_INET, addr.u.Byte + 12);
    }
    wchar_t result[INET6_ADDRSTRLEN]{};
    if (!InetNtopW(family, const_cast<void*>(data), result, std::size(result)))
        throw Error(L"Не удалось прочитать IP-адрес.");
    return result;
}

template<class T>
void readTable(Table& rows, DWORD pid, ULONG family) {
    DWORD bytes = 0;
    auto rc = GetExtendedTcpTable(nullptr, &bytes, FALSE, family, TCP_TABLE_OWNER_PID_ALL, 0);
    if (family == AF_INET6 && rc == ERROR_NOT_SUPPORTED) return;
    std::vector<BYTE> buffer;
    for (int i = 0; rc == ERROR_INSUFFICIENT_BUFFER && i < 4; ++i) {
        bytes += 2048;
        buffer.resize(bytes);
        rc = GetExtendedTcpTable(buffer.data(), &bytes, FALSE, family, TCP_TABLE_OWNER_PID_ALL, 0);
    }
    if (rc != NO_ERROR) throw Error(winError(rc));
    if (buffer.empty()) return;
    auto table = reinterpret_cast<const T*>(buffer.data());
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const auto& row = table->table[i];
        if (row.dwState != MIB_TCP_STATE_ESTAB || (pid && row.dwOwningPid != pid)) continue;
        TcpPair item{row.dwOwningPid, {}, {}, ntohs(static_cast<u_short>(row.dwLocalPort)),
                        ntohs(static_cast<u_short>(row.dwRemotePort))};
        if constexpr (std::is_same_v<T, MIB_TCPTABLE_OWNER_PID>) {
            item.local = numericIp(AF_INET, &row.dwLocalAddr);
            item.remote = numericIp(AF_INET, &row.dwRemoteAddr);
        } else {
            item.local = numericIp(AF_INET6, row.ucLocalAddr);
            item.remote = numericIp(AF_INET6, row.ucRemoteAddr);
        }
        if (!pid && !item.remote.starts_with(L"127.") && item.remote != L"::1") continue;
        rows.push_back(std::move(item));
    }
}

Table tcpTable(DWORD pid) {
    Winsock winsock;
    Table table;
    readTable<MIB_TCPTABLE_OWNER_PID>(table, pid, AF_INET);
    SOCKET test = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP);
    if (test != INVALID_SOCKET) {
        closesocket(test);
        readTable<MIB_TCP6TABLE_OWNER_PID>(table, pid, AF_INET6);
    }
    return table;
}

bool localDebugger(DWORD pid, DWORD designer) {
    DWORD ownerSession = 0, serverSession = 0;
    if (!ProcessIdToSessionId(designer, &ownerSession) || !ProcessIdToSessionId(pid, &serverSession) ||
        ownerSession != serverSession || !directChild(pid, designer)) return false;
    auto owner = processPath(designer);
    return !owner.empty() && ieq((owner.parent_path() / L"dbgs.exe").native(), processPath(pid).native());
}
}

Str Endpoint::authority() const {
    Str name = host.find(L':') != Str::npos ? L"[" + host + L"]" : host;
    if (port != (secure ? 443 : 80)) name += L":" + to_wstring(port);
    return name;
}

Endpoint Endpoint::parse(const Str& url) {
    auto normalized = Settings::endpoint(url);
    auto start = normalized.find(L"://") + 3;
    auto authority = normalized.substr(start, normalized.size() - start - 1);
    auto host = Address::host(authority);
    bool secure = normalized.starts_with(L"https://");
    auto port = host.size() < authority.size() ? std::stoul(authority.substr(host.size() + 1)) : (secure ? 443 : 80);
    if (host.starts_with(L'[') && host.ends_with(L']')) host = host.substr(1, host.size() - 2);
    else if (std::any_of(host.begin(),host.end(),[](wchar_t c){return c>127;})) {
        wchar_t ascii[256];
        int length = IdnToAscii(0, host.data(), static_cast<int>(host.size()), ascii, 256);
        if (!length) throw Error(L"Недопустимое доменное имя сервера отладки.");
        host.assign(ascii, length);
    }
    return {host, static_cast<unsigned short>(port), secure};
}

std::optional<Endpoint> localEndpoint(DWORD pid) {
    // Both halves of the established loopback connection must agree. A wildcard
    // listener on the same port may belong to a different process or family.
    auto table = tcpTable(0);
    std::set<std::tuple<Str, unsigned short, DWORD>> matches;
    for (const auto& client : table) {
        if (client.pid != pid) continue;
        for (const auto& server : table) {
            if (!server.reverseOf(client)) continue;
            if (localDebugger(server.pid, pid)) matches.emplace(client.remote, client.port, server.pid);
        }
    }
    if (matches.empty()) return {};
    if (matches.size() != 1) throw Error(L"Конфигуратор подключён к нескольким локальным серверам отладки.");
    auto& [host, port, owner] = *matches.begin();
    return Endpoint{host, port, false};
}

Strings resolveHosts(const Str& host, const Deadline& limit) {
    return limit.read([host] {
        Winsock winsock;
        ADDRINFOW hints{};
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        ADDRINFOW* result = nullptr;
        int rc = GetAddrInfoW(host.c_str(), nullptr, &hints, &result);
        if (rc != 0) throw Error(L"Не удалось определить адрес сервера отладки " + host + L". " + winError(rc));
        std::unique_ptr<ADDRINFOW, decltype(&FreeAddrInfoW)> freeAddresses(result, FreeAddrInfoW);
        Strings hosts;
        for (auto addr = result; addr; addr = addr->ai_next) {
            if (addr->ai_family == AF_INET)
                hosts.push_back(numericIp(AF_INET, &reinterpret_cast<sockaddr_in*>(addr->ai_addr)->sin_addr));
            if (addr->ai_family == AF_INET6)
                hosts.push_back(numericIp(AF_INET6, &reinterpret_cast<sockaddr_in6*>(addr->ai_addr)->sin6_addr));
        }
        return hosts;
    });
}

Str connectedHost(DWORD pid, unsigned short port, const Strings& hosts) {
    Str match;
    for (const auto& row : tcpTable(pid)) {
        if (row.port != port || std::find(hosts.begin(), hosts.end(), row.remote) == hosts.end()) continue;
        if (!match.empty() && match != row.remote)
            throw Error(L"Конфигуратор подключён к нескольким адресам указанного сервера отладки.");
        match = row.remote;
    }
    return match;
}
}
