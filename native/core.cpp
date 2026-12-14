#include "cfg.hpp"
#include <bcrypt.h>
#include <shlobj.h>
#include <climits>
#include "version.h"

namespace cfg {
namespace {
int count(size_t n) {
    if (n > INT_MAX) throw Error(L"Строка слишком длинная.");
    return static_cast<int>(n);
}
[[noreturn]] void encodingError() { throw Error(L"Недопустимая последовательность символов Unicode."); }

Str changeCase(std::wstring_view s, DWORD mode) {
    if (s.empty()) return {};
    Str result(s.size(), L'\0');
    if (!LCMapStringEx(LOCALE_NAME_INVARIANT, mode, s.data(), count(s.size()), result.data(),
                       count(result.size()), nullptr, nullptr, 0)) encodingError();
    return result;
}
bool blank(wchar_t c) {
    WORD flags = 0;
    return GetStringTypeW(CT_CTYPE1, &c, 1, &flags) && (flags & C1_SPACE);
}
}
std::string utf8(std::wstring_view s) {
    if (s.empty()) return {};
    auto convert = [&](char* out, int length) {
        return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), count(s.size()), out, length, nullptr, nullptr);
    };
    int n = convert(nullptr, 0);
    std::string result(n, '\0');
    if (!n || !convert(result.data(), n)) encodingError();
    return result;
}
Str wide(std::string_view s) {
    if (s.empty()) return {};
    auto convert = [&](wchar_t* out, int length) {
        return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), count(s.size()), out, length);
    };
    int n = convert(nullptr, 0);
    Str result(n, L'\0');
    if (!n || !convert(result.data(), n)) encodingError();
    return result;
}
Str decode(std::string_view s) {
    bool be = s.starts_with("\xfe\xff");
    if (be || s.starts_with("\xff\xfe")) {
        if (s.size()%2) encodingError();
        Str result;
        for (size_t i=2; i<s.size(); i+=2) {
            unsigned char hi = s[i+!be], lo = s[i+be];
            result += wchar_t(lo | (unsigned(hi)<<8));
        }
        utf8(result); // validate surrogate pairs
        return result;
    }
    if (s.starts_with("\xef\xbb\xbf")) s.remove_prefix(3);
    return wide(s);
}
Str message(const std::exception& e) {
    try { return wide(e.what()); }
    catch (...) { return L"Ошибка Windows при выполнении операции."; }
}
Str winError(DWORD code) {
    wchar_t text[1024]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, text, 1024, nullptr);
    return L"Windows " + std::to_wstring(code) + L" — " + trim(text);
}
Str upper(std::wstring_view s) { return changeCase(s, LCMAP_UPPERCASE); }
Str lower(std::wstring_view s) { return changeCase(s, LCMAP_LOWERCASE); }
bool ieq(std::wstring_view a, std::wstring_view b) {
    if (a.size()!=b.size()) return false;
    return a.empty() || CompareStringOrdinal(a.data(),count(a.size()),b.data(),count(b.size()),TRUE)==CSTR_EQUAL;
}
bool LessI::operator()(const Str& a, const Str& b) const {
    return CompareStringOrdinal(a.data(),count(a.size()),b.data(),count(b.size()),TRUE)==CSTR_LESS_THAN;
}
Str trim(std::wstring_view s) {
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return Str(s);
}
Str normalize(const Str& s) {
    if (s.empty()) return {};
    int n = NormalizeString(NormalizationC, s.data(), count(s.size()), nullptr, 0);
    if (n<=0) encodingError();
    Str result(n, L'\0');
    n = NormalizeString(NormalizationC, s.data(), count(s.size()), result.data(), n);
    if (n<=0) encodingError();
    result.resize(n);
    return result;
}
Strings split(std::wstring_view s, wchar_t separator) {
    Strings result;
    for (;;) {
        auto i=s.find(separator);
        result.emplace_back(s.substr(0,i));
        if (i==s.npos) return result;
        s.remove_prefix(i+1);
    }
}
Str join(const Strings& values, std::wstring_view separator) {
    Str result;
    for (size_t i=0;i<values.size();++i) {
        if(i) result+=separator;
        result+=values[i];
    }
    return result;
}
Str sha256(std::string_view bytes) {
    BYTE digest[32];
    if (bytes.size()>ULONG_MAX || BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
            reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())),ULONG(bytes.size()),digest,32)<0)
        throw Error(L"Ошибка вычисления SHA-256.");
    constexpr wchar_t hex[]=L"0123456789ABCDEF";
    Str result;
    for (BYTE b:digest) { result+=hex[b>>4]; result+=hex[b&15]; }
    return result;
}
Str exePath() {
    Str s(32768, L'\0');
    auto n=GetModuleFileNameW(nullptr, s.data(), DWORD(s.size()));
    if(!n || n>=s.size()) throw Error(winError());
    s.resize(n);
    return s;
}
Str dataFolder() {
    PWSTR dir=nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &dir)))
        throw Error(L"Не найден каталог LocalAppData.");
    Str result(dir);
    CoTaskMemFree(dir);
    return result+L"\\Cfg1cURL";
}
std::string resource(int id) {
    auto info=FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    auto block=info ? LoadResource(nullptr, info) : nullptr;
    auto data=block ? LockResource(block) : nullptr;
    if (!data) throw Error(L"Нет встроенного ресурса " + std::to_wstring(id));
    return {static_cast<const char*>(data), SizeofResource(nullptr, info)};
}
Str versionName() { return L"Cfg1cURL " CFG_VERSION_STRING; }
}
