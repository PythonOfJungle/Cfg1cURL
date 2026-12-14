#include "test.hpp"
#include "nav_internal.hpp"
#include <ws2tcpip.h>
#include <wincrypt.h>

namespace cfg {
namespace {
using namespace nav;

void put(const fs::path& path, const Str& contents) {
    std::ofstream out(path, std::ios::binary);
    out << utf8(contents);
    out.close();
    check(out.good());
}

constexpr auto id = "efcb0286-e25a-4212-8198-ee6a000e0388";
constexpr auto prefix = R"(<response xmlns="http://v8.1c.ru/8.3/debugger/debugBaseData" xmlns:t="http://v8.1c.ru/8.3/debugger/dbgtgtRemoteRequestResponse"><t:idOfDebuggerUI>)";
constexpr auto suffix = "</t:idOfDebuggerUI></response>";

struct Winsock {
    Winsock() { WSADATA data{}; check(!WSAStartup(MAKEWORD(2, 2), &data)); }
    ~Winsock() { WSACleanup(); }
};
struct Socket {
    SOCKET s;
    ~Socket() { closesocket(s); }
};

// Only listen on an ephemeral loopback port. No installed 1C platform or DNS is needed.
std::string exchange(const Str& host, const std::string& response,
                     const std::function<void(const DebugSession&)>& client) {
    Winsock network;
    Socket server{socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int length = sizeof local;
    check(bind(server.s, reinterpret_cast<sockaddr*>(&local), length) == 0);
    check(getsockname(server.s, reinterpret_cast<sockaddr*>(&local), &length) == 0);
    check(listen(server.s, 1) == 0);
    unsigned short port = ntohs(local.sin_port);
    auto request = std::async(std::launch::async, [&] {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(server.s, &readSet);
        timeval timeout{4, 0};
        check(select(0, &readSet, nullptr, nullptr, &timeout) == 1);
        Socket accepted{accept(server.s, nullptr, nullptr)};
        check(accepted.s != INVALID_SOCKET);
        DWORD ms = 4000;
        check(setsockopt(accepted.s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof ms) == 0);
        std::string incoming;
        for (;;) {
            char buffer[2048];
            int bytes = recv(accepted.s, buffer, sizeof buffer, 0);
            check(bytes > 0);
            incoming.append(buffer, bytes);
            auto end = incoming.find("\r\n\r\n");
            if (end == incoming.npos) continue;
            auto size = incoming.find("Content-Length: ");
            check(size != incoming.npos);
            if (incoming.size() >= end + 4 + std::stoul(incoming.substr(size + 16))) break;
        }
        check(connectedHost(GetCurrentProcessId(), port, {L"127.0.0.1"}) == L"127.0.0.1");
        check(connectedHost(GetCurrentProcessId(), port, {L"127.0.0.2"}).empty());
        auto reply = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + std::to_string(response.size()) +
                     "\r\n\r\n" + response;
        int n = send(accepted.s, reply.data(), static_cast<int>(reply.size()), 0);
        check(n == static_cast<int>(reply.size()));
        return incoming;
    });
    client(DebugSession({host, port, false}, Address::cluster(L"server", L"База"), L"127.0.0.1"));
    return request.get();
}

void httpTests() {
    TcpPair client{1,L"::1",L"::1",58211,1550};
    check(TcpPair{2,L"::1",L"::1",1550,58211}.reverseOf(client));
    check(!TcpPair{3,L"127.0.0.1",L"127.0.0.1",1550,58211}.reverseOf(client));
    check(!TcpPair{2,L"::1",L"::1",1550,58212}.reverseOf(client));
    auto response = std::string(prefix) + id + suffix;
    auto request = exchange(L"localhost", response, [](const DebugSession& session) {
        check(session.debuggerId(Deadline(5)));
    });
    check(request.starts_with("POST /e1crdbg/RemoteDebuggerRunTime?cmd=idOfDebuggerUI HTTP/1.1"));
    check(request.find("Host: localhost:") != request.npos);
    check(request.find("User-Agent:") == request.npos);
    check(request.find("Accept: application/xml") != request.npos);
    check(request.find(utf8(L"<t:infoBaseAlias>База</t:infoBaseAlias>")) != request.npos);
    auto object = exchange(L"127.0.0.1", "", [](const DebugSession& session) {
        session.show(L"ОбщийМодуль.Обмен", Deadline(5));
    });
    check(object.find("cmd=showMetadataObject") != object.npos);
    check(object.find(utf8(L"<t:metadataObjectName>ОбщийМодуль.Обмен</t:metadataObjectName>")) != object.npos);
}
void launcherTests() {
    const Str lines = LR"([Папка]
ID=1
[Учебная база]
Connect=Srvr="node:2541";Ref="MyBase";
WA=1
Version=8.3
DefaultVersion=8.5.1.1529
AdditionalParameters=/N "Тест Имя" /P "dummy = a&b" /ConfigurationRepositoryF "tcp://example.invalid/repo" /ConfigurationRepositoryN "User 1" /ConfigurationRepositoryP "dummy-2" /Execute bad.epf /LoadCfg wrong.cf /Proxy proxy /NoProxy
[Другая]
Connect=Srvr="node";Ref="MyBase";
WA=0
AdditionalParameters=/NOther /P"test password" /WA+
[Файл]
Connect=File="C:\Test Bases\Main";
WA=0
[Веб]
Connect=Ws="https://example.invalid";
)";
    auto bases = parseBases(lines);
    check(bases.size() == 3 && bases[0].version == L"8.5.1.1529" && bases[0].title == L"Учебная база");
    auto address = Address::cluster(L"NODE:2541", L"myBase");
    auto file = Address::fromFile(L"C:\\Test Bases\\Main\\");
    check(authorization(address, lines) == Strings{L"/WA+", L"/N", L"Тест Имя", L"/P", L"dummy = a&b",
          L"/ConfigurationRepositoryF", L"tcp://example.invalid/repo", L"/ConfigurationRepositoryN", L"User 1",
          L"/ConfigurationRepositoryP", L"dummy-2"});
    check(authorization(Address::cluster(L"node", L"MyBase"), lines) ==
          Strings{L"/WA+", L"/N", L"Other", L"/P", L"test password"});
    check(authorization(file, lines) == Strings{L"/WA-"});
    check(authorization(file, LR"([Привязанная]
Connect=File="C:\Test Bases\Main";
AdditionalParameters=/ConfigurationRepositoryN "User 1" /ConfigurationRepositoryP "dummy-2")") ==
          Strings{L"/ConfigurationRepositoryN", L"User 1", L"/ConfigurationRepositoryP", L"dummy-2"});
    check(authorization(Address::cluster(L"other", L"MyBase"), lines).empty());
    check(authorization(Address::cluster(L"node:1541", L"MyBase"), lines).empty());
    auto parse = [&](const Str& extra) {
        return authorization(address, L"[Тест]\nConnect=Srvr=node:2541;Ref=MyBase;\nAdditionalParameters=" + extra);
    };
    check(parse(LR"(/N"oProxy user" /P"rofile123" /NoSplash /Profile data)") ==
          Strings{L"/N", L"oProxy user", L"/P", L"rofile123"});
    check(parse(LR"(/NoSplash /NoProxy /Profile"test" /Proxy "proxy" /Proxy=server /Profile:foo)").empty());
    check(parse(L"/NoProxyUser /Profile123") == Strings{L"/N", L"oProxyUser", L"/P", L"rofile123"});
    check(parse(LR"(/N /WA+ /P /ConfigurationRepositoryN "User 1" /ConfigurationRepositoryP -Other)") ==
          Strings{L"/WA+", L"/ConfigurationRepositoryN", L"User 1"});
    check(parse(LR"(/N"" /P"" /ConfigurationRepositoryF"tcp://example.invalid/repo")") ==
          Strings{L"/ConfigurationRepositoryF", L"tcp://example.invalid/repo"});
    check(parse(LR"(/N "Имя /N" /P "abc\"xyz")") == Strings{L"/N", L"Имя /N", L"/P", L"abc\"xyz"});
    reject([&] { parse(L"/N \"не завершено /P dummy"); });
    reject([&] { parse(L"/Pdummy /pother"); });
    reject([&] { parse(L"/N/Execute"); });
    reject([&] { authorization(address, lines + lines); });
    reject([&] { selectExecutable(L"C:\\app.exe", nullptr); });
    check(!fromConnectionString(L"File=C:\\Base;Srvr=node;Ref=db;"));
    check(!fromConnectionString(L"File=C:\\Base;Unknown=\"bad\"oops;"));
    check(fromConnectionString(L"File='C:\\a;b''c';")->name == L"C:\\a;b'c");
    for (auto arg : {L"", L"tail\\", L"space path\\", L"file\"name", L"name\\\"slashes", L"таб\tзначение"}) {
        check(splitCommand(L"1cv8.exe " + quoteArg(arg)) == Strings{L"1cv8.exe", arg});
    }

    auto command = [&](const Str& args, std::optional<Address> wanted) {
        auto actual = addressFromCommand(L"\"C:\\Program Files\\1cv8.exe\" " + args, bases);
        check(actual.has_value() == wanted.has_value() && (!wanted || ieq(actual->key(), wanted->key())));
    };
    command(LR"(DESIGNER /IBName "Учебная база")", address);
    command(LR"(CONFIG /IBName"Учебная база")", address);
    command(LR"(DESIGNER /S "node:2541\MyBase" /N "Тест Имя")", address);
    command(LR"(CONFIG /Snode:2541\MyBase)", address);
    command(LR"(designer /IBConnectionString "Srvr=node:2541;Ref=MyBase;")", address);
    command(LR"(DESIGNER /IBConnectionString "File=\"C:\Test Bases\Main\";")", file);
    command(LR"(DESIGNER /F "C:\Test Bases\Main")", file);
    command(LR"(CONFIG /F"C:\Test Bases\Main" /Lru)", file);
    command(LR"(ENTERPRISE /Snode:2541\MyBase)", {});
    command(LR"(DESIGNER /IBName "Другая база")", {});
    command(L"DESIGNER /S wrong", {});
    check(!directChild(GetCurrentProcessId(), GetCurrentProcessId()));

    TempDir temp;
    auto list = temp.path / L"ibases.v8i";
    Str named = L"1cv8.exe DESIGNER /IBName Демо";
    Str content = L"[Демо]\r\nConnect=File=\"C:\\Bases\\New\";";
    auto moved = parseBases(content);
    put(list, content);
    auto confirm = [&](const Str& title, const Address& db) {
        FILETIME future{MAXDWORD, 0x7fffffffu};
        return confirmName(future, title, db, list);
    };
    check(!addressFromCommand(named, moved, [&](const Str& t, const Address& db) { return confirmName({}, t, db, list); }));
    auto confirmed = addressFromCommand(named, moved, confirm);
    check(confirmed && confirmed->name == L"C:\\Bases\\New");
    auto deepList = temp.path / Str(100,L'i') / Str(100,L'b') / L"ibases.v8i";
    writeLocal(deepList, {}, utf8(content));
    check(confirmName({MAXDWORD, 0x7fffffffu}, L"Демо", *confirmed, deepList));
    fs::remove_all(fileApiPath(deepList.parent_path()));
    put(list, L"[Демо]\nConnect=File=\"C:\\Bases\\Other\";");
    check(!addressFromCommand(named, moved, confirm));
    auto direct = addressFromCommand(named + L" /FC:\\Bases\\Old", moved, [](const auto&, const auto&) { return false; });
    check(direct && direct->name == L"C:\\Bases\\Old");
    bool unresolved = false;
    auto denied = [](const Str&, const Address&) { return false; };
    check(!addressFromCommand(named, moved, denied, &unresolved) && unresolved);
    check(addressFromCommand(named, moved, {}, &unresolved) && !unresolved);
    check(!addressFromCommand(named, parseBases(L"[Новое имя]\nConnect=File=C:\\Bases\\New;"), {}, &unresolved) && unresolved);
    check(addressFromCommand(named + L" /FC:\\Bases\\Old", moved, denied, &unresolved) && !unresolved);
    check(!addressFromCommand(L"1cv8.exe ENTERPRISE /IBName Демо", {}, {}, &unresolved) && !unresolved);
}

void debugProfileTests() {
    TempDir tmp;
    const auto server = Address::cluster(L"Node:2541", L"Demo");
    const auto file = Address::fromFile(L"C:\\Базы\\Тест");
    const Str uid = L"01234567-89ab-cdef-0123-456789abcdef";
    const auto dir = tmp.path / L"1cv8" / uid;
    const auto path = dir / L"1cv8.pfl";
    const auto map = tmp.path / L"1cv8" / L"1cv8u.pfl";
    const auto list = tmp.path / L"1CEStart" / L"ibases.v8i";
    Str section = L"[База]\nConnect=Srvr=\"node:2541\";Ref=\"DEMO\";\nID=" + uid;
    auto registered = [&](Str extra = {}) {
        return readDebugProfile(server, listedProfiles(section + extra), dir.parent_path());
    };
    auto fresh = registered();
    check(fresh.mode == DebugMode::Default && fresh.path == path && !fresh.original && fresh.updated);
    check(fresh.updated->find("\"debugServerType\",\r\n{\"N\",3}") != std::string::npos);
    check(!fs::exists(dir));
    writeLocal(list, {}, utf8(section));
    commitHttp(server, fresh, list, Deadline(3));
    check(registered().mode == DebugMode::Http && !registered().updated);

    auto doc = [](Str props) {
        return L"\ufeff{\r\n{\"\"},\r\n{\r\n{\"Other\",{\"Data\",{\"S\",\"{},\"\"debuggerType\"\"\"},\"\"},{{\"\"}}},\r\n"
               L"{\"debug\",{" + props + L"\"\"},{{\"\"}}},{\"\"}}}";
    };
    auto protocol = [](Str mode) {
        return L"\"debuggerType\",\n{\"S\", \"" + mode + L"\"},\"debugServerType\",{\"N\",3},"
               L"\"custom\",{\"S\",\"текст,{{\"\"}}\"},";
    };
    auto tcp = doc(protocol(L"tcp"));
    put(path,tcp);
    auto plan = registered();
    check(plan.mode == DebugMode::Tcp && plan.original == utf8(tcp));
    check(plan.updated == utf8(doc(protocol(L"http"))));
    check(readLocal(path) == plan.original);
    put(list, L"[Другая]\nConnect=Srvr=node:2541;Ref=Other;\nID=" + uid);
    reject([&]{ commitHttp(server,plan,list,Deadline(3)); });
    check(readLocal(path) == plan.original);
    put(list, section);
    commitHttp(server,plan,list,Deadline(3));
    check(readLocal(path) == plan.updated);
    check(registered(L"\n[Сайт]\nConnect=WS=\"https://host\";\nID=" + uid).mode == DebugMode::Unknown);
    check(registered(L"\n[Копия]\nConnect=Srvr=node:2541;Ref=Demo;\nID=" + wide(id)).mode == DebugMode::Unknown);
    check(!readDebugProfile(server, {{L"..\\other",server.key()}}, dir.parent_path()).updated);
    check(!readDebugProfile(file, {}, dir.parent_path()).updated);
    for (auto invalid : {Str(L"{garbage,{{\"\"}}}"), Str(L"{{\"\"},{{\"\"},{\"\"}}}"),
                         doc(protocol(L"tcp")+protocol(L"tcp")), doc(protocol(L"unknown")), tcp.substr(0,tcp.size()-1)}) {
        put(path,invalid);
        check(registered().mode == DebugMode::Unknown && !registered().updated);
    }
    writeLocal(path,readLocal(path),std::string("\xff\xfeX\0",4));
    check(registered().mode == DebugMode::Unknown);
    reject([&]{writeLocal(path,plan.original,plan.updated);});

    // An unregistered database uses the connection-string table. Strings
    // inside it escape quotes by doubling them.
    Str data = LR"({{""},{{"Universal",{"IdConnStrMap",{"#",acf6192e-81ca-46ef-93a6-5a6968b78663,)"
               LR"({9,{2},{2,2,0,0,1,1,{1,1,{2,0,2,{"S","File=""C:\Базы\Тест"";"},{"S",")"
               + uid + LR"("},0}},1,0},{0,0}}},""},{{""}}},{""}}})";
    put(map,data);
    put(path,doc(L""));
    auto defaults = readDebugProfile(file,{},dir.parent_path());
    check(defaults.mode == DebugMode::Default && defaults.path == path && defaults.updated);
    check(defaults.updated->find("127.0.0.1") != std::string::npos);
    check(defaults.updated->find("\"debugServerType\",\r\n{\"N\",1}") != std::string::npos);
    check(registered().mode == DebugMode::Unknown); // ID belongs to another database in the map.
    reject([&]{commitHttp(file,defaults,list,Deadline(3));});
    writeLocal(list, readLocal(list), {});
    commitHttp(file,defaults,list,Deadline(3));
    check(readDebugProfile(file,{},dir.parent_path()).mode == DebugMode::Http);
    put(map,L"{{\"\"},{{\"\"}}}");
    check(readDebugProfile(file,{},dir.parent_path()).mode == DebugMode::Unknown);
}

void reopenTests() {
    int searches = 0, launches = 0;
    DWORD next = 0;
    auto find = [&] { return ++searches == 1 ? 101UL : next; };
    auto wait = [](DWORD pid) -> std::optional<DesignerWindow> {
        if (pid == 101) return {}; // Its window is already gone, then the process exits.
        return DesignerWindow{nullptr, pid, {}};
    };
    auto launch = [&] { ++launches; return std::pair(103UL, wait(103)); };
    auto [opened, started] = acquireDesigner(true, find, wait, launch);
    check(started && opened.pid == 103 && searches == 2 && launches == 1);

    searches = launches = 0;
    reject([&] { acquireDesigner(false, find, wait, launch); });
    check(searches == 2 && !launches);
    for (bool allowed : {true, false}) {
        searches = 0;
        next = 102; // Another Designer appeared while 101 was shutting down.
        auto [found, created] = acquireDesigner(allowed, find, wait, launch);
        check(!created && found.pid == 102 && searches == 2 && !launches);
    }
    searches = 0;
    next = 101;
    reject([&] { acquireDesigner(true, find, wait, launch); });
    check(searches == 2 && !launches);
    searches = 0;
    auto denied = [](DWORD) -> std::optional<DesignerWindow> { throw Error(L"access denied"); };
    reject([&] { acquireDesigner(true, find, denied, launch); });
    check(searches == 1 && !launches);
    searches = 0;
    next = 0;
    auto failed = [&]() -> decltype(launch()) { ++launches; throw Error(L"launch failed"); };
    reject([&] { acquireDesigner(true, find, wait, failed); });
    check(searches == 2 && launches == 1);

    // The newly launched process exited. Only a different PID can take over.
    auto ended = [&] { ++launches; return std::pair(103UL, std::optional<DesignerWindow>{}); };
    auto afterStart = [&] { return ++searches == 1 ? 0UL : next; };
    for (DWORD candidate : {0UL, 103UL, 101UL}) {
        searches = launches = 0;
        next = candidate;
        reject([&] { acquireDesigner(true, afterStart, wait, ended); });
        check(searches == 2 && launches == 1);
    }
    searches = launches = 0;
    next = 104;
    auto [replacement, launched] = acquireDesigner(true, afterStart, wait, ended);
    check(launched && replacement.pid == 104 && searches == 2 && launches == 1);
}

void designerWindowTests() {
    // Zero-size offscreen windows with no activation, no taskbar button and no owner.
    struct TestWindow {
        HWND handle;
        explicit TestWindow(const wchar_t* title) :
            handle(CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", title, WS_POPUP,
                                   -32000, -32000, 0, 0, nullptr, nullptr, nullptr, nullptr)) {
            check(handle != nullptr);
            ShowWindow(handle, SW_SHOWNOACTIVATE);
        }
        ~TestWindow() { DestroyWindow(handle); }
    };
    TestWindow designer(L"Конфигуратор - Тест"), indicator(L"");
    check(SetWindowPos(indicator.handle, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE));
    check(IsWindowVisible(indicator.handle));
    check(mainWindow(GetCurrentProcessId()) == designer.handle);
    ShowWindow(designer.handle, SW_HIDE);
    check(!mainWindow(GetCurrentProcessId()));
}

void focusTests() {
    HWND first = reinterpret_cast<HWND>(10), second = reinterpret_cast<HWND>(11);
    Source source{first, 100};
    check(sameCaller(source, source, 200));
    check(!sameCaller(source, {second, 100}, 200));
    check(!sameCaller(source, {first, 101}, 200));
    check(!sameCaller(source, source, 100));
    check(!sameCaller(source, {}, 200) && !sameCaller({}, {}, 200));
    check(!sameCaller({nullptr, 100}, {nullptr, 100}, 200));
    check(!sameCaller({first, 0}, {first, 0}, 200));
    check(codexCaller(L"ChatGPT") && codexCaller(L"Codex") && codexCaller(L"codex"));
    check(!codexCaller(L"explorer") && !codexCaller(L"CodexHelper") && !codexCaller(L""));
    // Exercise the real COM/MTA client with no window to activate.
    check(focusViaAutomation({}, {}) == E_HANDLE);
}

void cacheTests() {
    TempDir temp;
    Settings settings;
    auto link = Link::parse(L"cfg1c://server/Кластер:2541/База?module=Обмен&line=16&text=Сумма");
    Cache cache(link.address, temp.path);
    auto index = [&](const Address& address) { return Cache(address, temp.path).index; };
    auto dest = [&](const Link& request) { return resolveUsing(request, settings, cache); };
    check(cache.index == index(Address::cluster(L"кластер:2541", L"БАЗА")));
    check(cache.index != index(Address::cluster(L"Кластер", L"База")));
    check(cache.index != index(Address::cluster(L"Кластер:2541", L"Другой")));
    check(cache.index != index(Address::fromFile(L"C:\\База")));
    check(!dest(link).refreshReason.empty() && !fs::exists(cache.folder));
    check(dest(Link::parse(link.address.key())).refreshReason.empty());
    check(dest(Link::parse(link.address.key() + L"?module=Обмен")).refreshReason.empty());
    auto direct = link;
    direct.uuid = wide(id);
    check(dest(direct).target->objectId == direct.uuid);
    auto document = link;
    document.module = L"Документ.Заказ.МодульОбъекта";
    check(!dest(document).refreshReason.empty());
    const Str common = L"90c2e6d1-0551-45b3-a7cd-739c618fa5d1";
    const Str order = L"26ae7d4d-daab-48c3-b424-13e40281a365";
    const Str config = L"ae20a6bf-49a6-4716-800b-986b4f8e564a";
    auto xml = [&](const Str& module, const Str& doc, const Str& extra = {}) {
        return L"<ConfigDumpInfo xmlns=\"http://v8.1c.ru/8.3/xcf/dumpinfo\"><ConfigVersions>"
               L"<Metadata name=\"CommonModule.Обмен\" id=\"" + module + L"\"/>"
               L"<Metadata name=\"Configuration.Стенд\" id=\"" + config + L"\"/>"
               L"<Metadata name=\"Document.Заказ\" id=\"" + doc + L"\"/>" + extra +
               L"</ConfigVersions></ConfigDumpInfo>";
    };
    fs::create_directories(cache.folder);
    auto staging = cache.folder / L"temp.xml";
    put(staging, xml(common, order));
    Deadline limit(10);
    check(cache.publish(staging, link.module, limit)->objectId == common);
    {
        Cache deep(link.address, temp.path / Str(125,L'x') / L"profile");
        check(deep.lock.native().starts_with(LR"(\\?\)") && deep.index.native().starts_with(LR"(\\?\)"));
        auto lease = deep.acquire(limit);
        check(!deep.folder.native().starts_with(LR"(\\?\)"));
        fs::create_directories(fileApiPath(deep.folder));
        auto incoming = deep.folder / L"temp.xml";
        put(fileApiPath(incoming), xml(common, order));
        check(deep.publish(incoming, link.module, limit).value().objectId == common);
        Str reason;
        check(deep.lookup(link.module, reason).value().objectId == common);
        fs::remove_all(fileApiPath(deep.folder));
    }
    fs::last_write_time(cache.index, fs::file_time_type::clock::now() - 24h * 3650);
    check(dest(link).target->objectId == common && dest(document).target->objectId == order);
    auto alias = link;
    alias.module = L"МодульСеанса";
    check(dest(alias).target->objectId == config);
    alias.module = L"Новый";
    check(!dest(alias).refreshReason.empty());
    check(dest(direct).target->objectId == direct.uuid && !fs::exists(staging));
    for (const Str& requested : {link.module, Str{}}) {
        for (auto& invalid : Strings{L"<ConfigDumpInfo/>", L"<Wrong/>", xml(common, order).substr(0, 100),
                xml(L"bad", order), xml(common, L"bad"),
                xml(common, order, LR"(<Metadata name="Document.Заказ.Form.Тест" id="bad"/>)")}) {
            put(staging, invalid);
            reject([&] { cache.publish(staging, requested, limit); });
            check(dest(link).target->objectId == common);
        }
    }
    put(staging, xml(direct.uuid, order));
    std::atomic_bool stop{true};
    try { cache.publish(staging, {}, Deadline(10, &stop)); check(false); }
    catch (const Cancelled&) {}
    check(dest(link).target->objectId == common);
    cache.publish(staging, {}, limit);
    check(dest(link).target->objectId == direct.uuid);
    auto dump = temp.path / L"ConfigDumpInfo.xml";
    put(dump, xml(direct.uuid, order));
    settings.xmlRoots[link.address.key()] = temp.path.native();
    check(dest(link).target->objectId == direct.uuid);
    put(dump, xml(order, order));
    try { dest(link); check(false); }
    catch (const Error& e) { check(message(e).find(L"--refresh") != Str::npos); }
    direct.uuid = order;
    check(dest(direct).target->objectId == order);
    put(cache.index, L"<ConfigDumpInfo>");
    check(dest(link).target->objectId == order);
    put(dump, L"<ConfigDumpInfo>");
    check(!dest(link).refreshReason.empty());
    {
        auto lease = cache.acquire(limit);
        stop = false;
        auto waiter = std::async(std::launch::async, [&] {
            try { cache.acquire(Deadline(5, &stop)); return false; }
            catch (const Cancelled&) { return true; }
        });
        check(waiter.wait_for(75ms) == std::future_status::timeout);
        stop = true;
        check(waiter.get());
    }
    check(!fs::exists(cache.lock));
}

std::string field(const std::string& xml, const std::string& tag) {
    auto begin = xml.find("<" + tag + ">");
    check(begin != xml.npos);
    auto end = xml.find("</" + tag + ">", begin);
    check(end != xml.npos);
    begin += tag.size() + 2;
    return xml.substr(begin, end - begin);
}

std::string decode64(const std::string& encoded) {
    std::string data(encoded.size(), '\0');
    DWORD length = static_cast<DWORD>(data.size());
    check(CryptStringToBinaryA(encoded.c_str(), 0, CRYPT_STRING_BASE64, reinterpret_cast<BYTE*>(data.data()),
                               &length, nullptr, nullptr));
    data.resize(length);
    return data;
}

void debugTests() {
    auto ep = Endpoint::parse(L"https://[::1]:2541/");
    check(ep.secure && ep.host == L"::1" && ep.port == 2541 && ep.authority() == L"[::1]:2541");
    check(Endpoint::parse(L"https://Server").port == 443);
    check(Endpoint::parse(L"https://пример.рф:1550/").authority() == L"xn--e1afmkfd.xn--p1ai:1550");
    check(Endpoint::parse(L"http://Server").port == 80);
    check(resolveHosts(L"127.0.0.1", Deadline(5)) == Strings{L"127.0.0.1"});
    Str longName(63, L'Я');
    check(aliasFor(Address::cluster(L"server", longName + L"A")) == longName + L"A");
    reject([&] { aliasFor(Address::cluster(L"server", longName + L"Б")); });
    auto sample = Address::cluster(L"SERVER:2541", L"База");
    auto link = Link::parse(L"cfg1c://file/C:/bases/demo?module=ПереходА&line=6&uuid=" + wide(id));
    auto module = resolve(link, {}).target.value();
    Str custom = L"Проверить НДС 20% & сумму + итог #42? «тест» = %26";
    for (const auto& address : {sample, link.address}) {
        DebugSession session({L"localhost", 1550, false}, address, L"127.0.0.1");
        auto alias = utf8(address.file() ? L"DefAlias" : address.name);
        auto xml = session.forLine(module, 6, 9);
        check(field(xml, "t:infoBaseAlias") == alias);
        auto raw = decode64(field(xml, "t:targetIDStr"));
        check(raw.size() == alias.size() + 102 && raw.substr(101, raw.size() - 102) == alias);
        check(raw.substr(9, 16) == raw.substr(62, 16));
        check(field(xml, "t:requestConnection") == "false");
        check(field(xml, "e:posInLine") == "9" && field(xml, "e:lineNo") == "6");
        check(field(xml, "objectID") == id && field(xml, "propertyID") == utf8(module.propertyId));
        auto user = session.forLine(module, 6, 9, custom);
        for (auto name : {"e:descr", "e:presentation", "e:longPresentation"}) {
            check(decode64(field(xml, name)) == utf8(L"ОбщийМодуль.ПереходА.Модуль(6)"));
            check(decode64(field(user, name)) == utf8(custom));
        }
        check(session.forLine(module, 6, 9, L" ") == xml);
        auto object = session.forObject(L"ОбщийМодуль.Обмен");
        check(object.find("errorInfo") == object.npos && field(xml, "t:targetIDStr") == field(object, "t:targetIDStr"));
    }
    auto response = std::string(prefix) + id + suffix;
    check(registered(response) && !registered(""));
    check(!registered(std::string(prefix) + "00000000-0000-0000-0000-000000000000" + suffix));
    check(!registered(std::string(prefix) + "bad" + suffix));
    reject([&] { registered("<!DOCTYPE response>" + response); });
    reject([&] { registered(response + "<junk/>"); });
    reject([&] { registered("<response/>"); });
    reject([&] { registered(std::string(65537, ' ')); });
}
}

void navigationTests() {
    launcherTests();
    debugProfileTests();
    reopenTests();
    designerWindowTests();
    focusTests();
    cacheTests();
    debugTests();
    httpTests();
}
}
