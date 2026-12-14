#include "nav_internal.hpp"
#include <ws2tcpip.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <wrl/client.h>

namespace cfg::nav {
namespace {
constexpr auto responseLimit = 65536u;

std::string base64(std::string_view bytes) {
    auto data = reinterpret_cast<const BYTE*>(bytes.data());
    auto count = static_cast<DWORD>(bytes.size());
    DWORD length = 0;
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    if (!CryptBinaryToStringA(data, count, flags, nullptr, &length)) throw Error(winError());
    std::string result(length, '\0');
    if (!CryptBinaryToStringA(data, count, flags, result.data(), &length)) throw Error(winError());
    result.resize(length);
    return result;
}

std::string guidBytes() {
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) throw Error(L"Не удалось создать идентификатор отладки.");
    return std::string(reinterpret_cast<const char*>(&id), sizeof id);
}

std::string newTarget(const std::string& alias) {
    auto version = guidBytes();
    std::string payload = "\x4b\x0a\x81\x81\x81\x81\x82\x81\x95" + version + "\x95" + guidBytes() +
                          "\x81\x95" + guidBytes() + "\x9a\x14" + version + std::string(4, '\0') +
                          "\x95" + guidBytes() + "\x9a";
    payload.push_back(static_cast<char>(alias.size()));
    return base64(payload + alias + " ");
}

std::string xmlText(std::string_view text) {
    std::string escaped;
    for (auto c : text) {
        switch (c) {
            case '&': escaped += "&amp;"; break;
            case '<': escaped += "&lt;"; break;
            case '>': escaped += "&gt;"; break;
            default: escaped += c;
        }
    }
    return escaped;
}

[[noreturn]] void httpError(DWORD error = GetLastError()) {
    throw HttpError(L"Ошибка HTTP при обращении к серверу отладки. " + winError(error));
}
struct Internet {
    HINTERNET value;
    explicit Internet(HINTERNET h) : value(h) { if (!value) httpError(); }
    ~Internet() { WinHttpCloseHandle(value); }
    Internet(const Internet&) = delete;
    operator HINTERNET() const { return value; }
};

struct Exchange {
    Handle event{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    DWORD status = 0, bytes = 0, error = 0;
    ULONGLONG end = GetTickCount64() + 10000;
    std::string outgoing;
    char buffer[8192];

    // Closing an asynchronous request can return while WinHTTP still owns the buffers.
    // The final callback releases them, even on cancellation or timeout.
    static void CALLBACK callback(HINTERNET, DWORD_PTR context, DWORD status, void* data, DWORD length) {
        auto self = reinterpret_cast<Exchange*>(context);
        if (!self) return;
        if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) { delete self; return; }
        self->status = status;
        if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR)
            self->error = static_cast<DWORD>(static_cast<WINHTTP_ASYNC_RESULT*>(data)->dwError);
        if (status == WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE) self->bytes = *static_cast<DWORD*>(data);
        if (status == WINHTTP_CALLBACK_STATUS_READ_COMPLETE) self->bytes = length;
        SetEvent(self->event.value);
    }

    void wait(BOOL queued, DWORD expected, const Deadline& limit) const {
        if (!queued) httpError();
        for (;;) {
            limit.check();
            if (GetTickCount64() >= end) httpError(ERROR_WINHTTP_TIMEOUT);
            auto rc = WaitForSingleObject(event.value, 40);
            if (rc == WAIT_TIMEOUT) continue;
            if (rc != WAIT_OBJECT_0) httpError();
            if (status == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR) httpError(error);
            if (status != expected) throw HttpError(L"Неожиданное состояние HTTP-запроса.");
            return;
        }
    }
};

void verifyPeer(HINTERNET request, const Str& ip, unsigned short port) {
    WINHTTP_CONNECTION_INFO connection{};
    DWORD size = sizeof connection;
    connection.cbSize = size;
    if (!WinHttpQueryOption(request, WINHTTP_OPTION_CONNECTION_INFO, &connection, &size)) httpError();
    const auto& address = connection.RemoteAddress;
    if (address.ss_family == AF_INET) {
        auto& remote = reinterpret_cast<const sockaddr_in&>(address);
        IN_ADDR expected{};
        if (InetPtonW(AF_INET, ip.c_str(), &expected) == 1 && remote.sin_addr.s_addr == expected.s_addr &&
            ntohs(remote.sin_port) == port) return;
    } else if (address.ss_family == AF_INET6) {
        auto& remote = reinterpret_cast<const sockaddr_in6&>(address);
        IN6_ADDR expected{};
        if (InetPtonW(AF_INET6, ip.c_str(), &expected) == 1 && IN6_ARE_ADDR_EQUAL(&remote.sin6_addr, &expected) &&
            ntohs(remote.sin6_port) == port) return;
    }
    throw Error(L"Соединение установлено с другим адресом сервера отладки.");
}
}

Str aliasFor(const Address& address) {
    Str name = address.file() ? L"DefAlias" : address.name;
    if (utf8(name).size() > 127) throw Error(L"Для этого формата отладки имя базы должно укладываться в 127 байт UTF-8.");
    return name;
}

DebugSession::DebugSession(const Endpoint& endpoint, const Address& address, const Str& ip)
    : endpoint(endpoint), ip(ip), alias(utf8(aliasFor(address))), target(newTarget(alias)) {}

std::string DebugSession::envelope(const std::string& fields) const {
    return R"(<?xml version="1.0" encoding="UTF-8"?>)"
           R"(<request xmlns="http://v8.1c.ru/8.3/debugger/debugBaseData" )"
           R"(xmlns:t="http://v8.1c.ru/8.3/debugger/dbgtgtRemoteRequestResponse" )"
           R"(xmlns:e="http://v8.1c.ru/8.3/debugger/debugRTEInfo">)"
           "<t:infoBaseAlias>" + xmlText(alias) + "</t:infoBaseAlias><t:targetIDStr>" +
           target + "</t:targetIDStr>" + fields + "</request>";
}

std::string DebugSession::forLine(const Target& module, int line, int column, const Str& text) const {
    auto description = trim(text).empty() ? module.fullName + L"(" + to_wstring(line) + L")" : text;
    auto encoded = base64(utf8(description));
    auto ext = module.extId ? "<extId>" + std::to_string(module.extId) + "</extId>" : "";
    return envelope("<t:requestConnection>false</t:requestConnection><t:errorInfo>"
                    "<e:errorType>BSLRuntime</e:errorType><e:moduleID><objectID>" +
                    xmlText(utf8(module.objectId)) + "</objectID><propertyID>" + xmlText(utf8(module.propertyId)) +
                    "</propertyID>" + ext + "</e:moduleID><e:moduleName>" + xmlText(utf8(module.fullName)) +
                    "</e:moduleName><e:lineNo>" + std::to_string(line) + "</e:lineNo><e:descr>" + encoded +
                    "</e:descr><e:srcLine/><e:posInLine>" + std::to_string(column) + "</e:posInLine>"
                    "<e:presentation>" + encoded + "</e:presentation><e:longPresentation>" + encoded +
                    "</e:longPresentation></t:errorInfo>");
}

std::string DebugSession::forObject(const Str& name) const {
    return envelope("<t:metadataObjectName>" + xmlText(utf8(name)) + "</t:metadataObjectName>");
}

bool registered(std::string_view response) {
    if (response.empty()) return false;
    const auto invalid = L"Получен неожиданный ответ на запрос идентификатора отладчика.";
    auto check = [=](HRESULT hr) { if (FAILED(hr)) throw Error(invalid); };
    if (response.size() > responseLimit) throw Error(invalid);
    Microsoft::WRL::ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(response.data()), static_cast<UINT>(response.size())));
    if (!stream) throw Error(invalid);
    Microsoft::WRL::ComPtr<IXmlReader> reader;
    check(CreateXmlReader(IID_PPV_ARGS(&reader), nullptr));
    check(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit));
    check(reader->SetInput(stream.Get()));
    bool root = false, inId = false, found = false;
    Str id;
    for (;;) {
        XmlNodeType type{};
        auto hr = reader->Read(&type);
        check(hr);
        if (hr == S_FALSE) break;
        UINT depth = 0;
        check(reader->GetDepth(&depth));
        if (type == XmlNodeType_Element) {
            LPCWSTR name = nullptr, ns = nullptr;
            check(reader->GetLocalName(&name, nullptr));
            check(reader->GetNamespaceUri(&ns, nullptr));
            if (depth == 0) {
                if (root || name != L"response"sv || !ns || ns != L"http://v8.1c.ru/8.3/debugger/debugBaseData"sv)
                    throw Error(invalid);
                root = true;
            } else if (depth == 1 && name == L"idOfDebuggerUI"sv && ns &&
                       ns == L"http://v8.1c.ru/8.3/debugger/dbgtgtRemoteRequestResponse"sv) {
                if (found) throw Error(invalid);
                found = true;
                inId = !reader->IsEmptyElement();
            } else if (inId) throw Error(invalid);
        } else if (inId && type == XmlNodeType_EndElement) inId = false;
        else if (inId && (type == XmlNodeType_Text || type == XmlNodeType_CDATA || type == XmlNodeType_Whitespace)) {
            LPCWSTR value = nullptr;
            check(reader->GetValue(&value, nullptr));
            if (value) id += value;
        }
    }
    if (!root) throw Error(invalid);
    id = trim(id);
    if (id.size() == 38 && ((id.front() == L'{' && id.back() == L'}') || (id.front() == L'(' && id.back() == L')')))
        id = id.substr(1, 36);
    if (id.size() == 32)
        for (auto pos : {20, 16, 12, 8}) id.insert(pos, L"-");
    return validUuid(id);
}

std::string DebugSession::post(const Str& command, const std::string& body, const Deadline& limit) const {
    limit.check();
    // Platform 8.5 returns JSON when a User-Agent is present even with Accept: application/xml.
    Internet session(WinHttpOpen(nullptr, WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME,
                                 WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC));
    if (!WinHttpSetTimeouts(session, 4000, 4000, 10000, 10000)) httpError();
    const auto& address = endpoint.secure ? endpoint.host : ip;
    Internet connection(WinHttpConnect(session, address.c_str(), endpoint.port, 0));
    Str path = L"/e1crdbg/RemoteDebuggerRunTime?cmd=" + command;
    const wchar_t* formats[] = {L"application/xml", nullptr};
    Internet request(WinHttpOpenRequest(connection, L"POST", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       formats, endpoint.secure ? WINHTTP_FLAG_SECURE : 0));
    DWORD flags = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION;
    if (!WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &flags, sizeof flags)) httpError();
    if (endpoint.secure && !ieq(ip, endpoint.host)) {
        // On 21H1+ pin DNS resolution, keeping the certificate name and TLS SNI intact.
        // Older WinHTTP builds still have to pass verifyPeer before we send the XML.
        constexpr DWORD resolutionHostname = 165; // WINHTTP_OPTION_RESOLUTION_HOSTNAME
        Str selected = ip;
        if (!WinHttpSetOption(request, resolutionHostname, selected.data(),
                              static_cast<DWORD>(selected.size() * sizeof(wchar_t)))) {
            DWORD error = GetLastError();
            if (error != ERROR_WINHTTP_INVALID_OPTION && error != ERROR_NOT_SUPPORTED) httpError(error);
        }
    }
    // HTTPS needs the original name for SNI and certificate validation. In both modes
    // verify the actual remote IP and port before sending the alias or any XML.
    if (!endpoint.secure && !ieq(ip, endpoint.host)) {
        Str host = L"Host: " + endpoint.authority();
        if (!WinHttpAddRequestHeaders(request, host.c_str(), DWORD(-1),
                                      WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) httpError();
    }

    auto storage = std::make_unique<Exchange>();
    if (!storage->event) httpError();
    storage->outgoing = body;
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(storage.get());
    if (!WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof context)) httpError();
    constexpr auto mask = WINHTTP_CALLBACK_FLAG_SENDREQUEST_COMPLETE | WINHTTP_CALLBACK_FLAG_WRITE_COMPLETE |
                          WINHTTP_CALLBACK_FLAG_HEADERS_AVAILABLE | WINHTTP_CALLBACK_FLAG_READ_COMPLETE |
                          WINHTTP_CALLBACK_FLAG_REQUEST_ERROR | WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING;
    if (WinHttpSetStatusCallback(request, Exchange::callback, mask, 0) == WINHTTP_INVALID_STATUS_CALLBACK) httpError();
    auto state = storage.release();
    DWORD length = static_cast<DWORD>(body.size());
    limit.check();
    state->wait(WinHttpSendRequest(request, L"Content-Type: application/xml; charset=utf-8\r\n", DWORD(-1),
                                  nullptr, 0, length, context), WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE, limit);
    verifyPeer(request, ip, endpoint.port);
    limit.check();
    state->wait(WinHttpWriteData(request, state->outgoing.data(), length, nullptr),
                WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE, limit);
    if (state->bytes != length) throw HttpError(L"Не удалось полностью передать XML серверу отладки.");
    state->wait(WinHttpReceiveResponse(request, nullptr), WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE, limit);

    DWORD status = 0, size = sizeof status;
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                             &status, &size, nullptr)) httpError();
    if (status == HTTP_STATUS_NO_CONTENT && command == L"idOfDebuggerUI") return {};
    if (status != HTTP_STATUS_OK)
        throw Error(L"Сервер отладки " + endpoint.authority() + L" ответил HTTP " + to_wstring(status) +
                    L" на " + command + L".");
    std::string response;
    for (;;) {
        state->wait(WinHttpReadData(request, state->buffer, sizeof state->buffer, nullptr),
                    WINHTTP_CALLBACK_STATUS_READ_COMPLETE, limit);
        if (!state->bytes) return response;
        if (response.size() + state->bytes > responseLimit) throw Error(L"Слишком большой ответ сервера отладки.");
        response.append(state->buffer, state->bytes);
    }
}

bool DebugSession::debuggerId(const Deadline& limit) const {
    return registered(post(L"idOfDebuggerUI", envelope(), limit));
}
void DebugSession::jump(const Target& module, const Link& link, const Deadline& limit) const {
    post(L"endErrorViewInfos", forLine(module, link.line, link.column, link.text), limit);
}
void DebugSession::show(const Str& name, const Deadline& limit) const {
    post(L"showMetadataObject", forObject(name), limit);
}
}
