#include "cfg.hpp"
#include <ws2tcpip.h>

namespace cfg {
namespace {
bool asciiLetter(wchar_t c) { return (c>=L'a'&&c<=L'z') || (c>=L'A'&&c<=L'Z'); }
bool control(wchar_t c) { return c<32 || (c>=127 && c<=159); }
bool illegal(const Str& s, const wchar_t* chars) {
    return s.find_first_of(chars)!=Str::npos || std::any_of(s.begin(),s.end(),control);
}
bool letter(wchar_t c, bool first) {
    WORD flags=0;
    if (c==L'_') return true;
    if (GetStringTypeW(CT_CTYPE1, &c,1,&flags) && (flags & (first ? C1_ALPHA : C1_ALPHA|C1_DIGIT))) return true;
    return !first && GetStringTypeW(CT_CTYPE3, &c,1,&flags) && (flags&(C3_NONSPACING|C3_DIACRITIC|C3_VOWELMARK));
}
int hex(wchar_t c) {
    if(c>=L'0' && c<=L'9') return c-L'0';
    if(c>=L'A' && c<=L'F') return c-L'A'+10;
    if(c>=L'a' && c<=L'f') return c-L'a'+10;
    return -1;
}
int number(const Str& value, int limit, const Str& name) {
    int n = 0;
    for (wchar_t c:value) {
        if (c<L'0' || c>L'9' || (n=n*10+c-L'0')>limit) { n=0; break; }
    }
    if (!n) throw Error(L"Параметр "+name+L" должен быть от 1 до "+std::to_wstring(limit)+L".");
    return n;
}
Str unescape(const Str& value, bool form=false) {
    std::string bytes=utf8(value), out;
    for(size_t i=0;i<bytes.size();++i) {
        char c=bytes[i];
        if (c=='%') {
            if(i+2>=bytes.size() || hex(bytes[i+1])<0 || hex(bytes[i+2])<0)
                throw Error(L"Некорректное экранирование в ссылке.");
            c=char(hex(bytes[i+1])*16+hex(bytes[i+2]));
            i+=2;
        } else if (form && c=='+') c=' ';
        out+=c;
    }
    return wide(out);
}
Str escape(const Str& value, bool asciiOnly=false) {
    constexpr wchar_t digits[]=L"0123456789ABCDEF";
    std::string result;
    for(unsigned char c:utf8(value)) {
        if((!asciiOnly && c>=128) || asciiLetter(c) || (c>='0'&&c<='9') || c=='_'||c=='.'||c=='-'||c=='~')
            result+=char(c);
        else { result+='%'; result+=char(digits[c>>4]); result+=char(digits[c&15]); }
    }
    return wide(result);
}
void trimEnd(Str& path, size_t minLength) {
    while (path.size()>minLength && path.back()==L'\\') path.pop_back();
}
}
bool identifier(const Str& s) {
    if (s.empty() || !letter(s.front(),true)) return false;
    return std::all_of(s.begin()+1,s.end(),[](wchar_t c){ return letter(c,false); });
}
bool validUuid(const Str& s) {
    if(s.size()!=36 || s==L"00000000-0000-0000-0000-000000000000") return false;
    for(size_t i=0;i<s.size();++i) {
        if ((i==8||i==13||i==18||i==23) ? s[i]!=L'-' : hex(s[i])<0) return false;
    }
    return true;
}
fs::path fileApiPath(const fs::path& input) {
    if(input.native().size()<MAX_PATH-12 || !input.is_absolute()) return input;
    if(input.native().starts_with(LR"(\\?\)") || input.native().starts_with(LR"(\\.\)")) return input;
    auto path=input.lexically_normal().make_preferred().wstring();
    if(path.starts_with(LR"(\\)")) return LR"(\\?\UNC\)"+path.substr(2);
    return LR"(\\?\)"+path;
}
Str fullPath(Str s) {
    std::replace(s.begin(),s.end(),L'/',L'\\');
    if(s.size()>3 && s.front()==L'\\' && asciiLetter(s[1]) && s[2]==L':') s.erase(0,1);
    bool unc=s.starts_with(L"\\\\");
    if (illegal(s,L"<>\"|*?") || s.starts_with(L"\\\\.\\") ||
        (unc ? (s.size()<3 || s[2]==L'\\' || s.find(L':')!=s.npos) :
         (s.size()<3 || !asciiLetter(s[0]) || s[1]!=L':' || s[2]!=L'\\' || s.find(L':',2)!=s.npos)))
        throw Error(L"Укажите абсолютный путь к файлу или папке.");
    if(s.size()>=MAX_PATH-12 && s.size()<32760) {
        auto result=fs::path(s).lexically_normal().make_preferred().wstring();
        trimEnd(result,3);
        return result;
    }
    Str result(32768,L'\0');
    DWORD n=GetFullPathNameW(s.c_str(),DWORD(result.size()),result.data(),nullptr);
    if (!n || n>=result.size()) throw Error(L"Некорректный путь к файлу или папке.");
    result.resize(n);
    trimEnd(result,3);
    return result;
}
Address Address::fromFile(Str path) {
    std::replace(path.begin(),path.end(),L'/',L'\\');
    bool share=path.starts_with(L"\\\\");
    if(path.size()<3 || path.size()>1024 || (!share && path[0]==L'\\'))
        throw Error(L"Укажите полный путь к каталогу файловой базы.");
    trimEnd(path,3);
    auto parts=split(path.substr(share?2:3),L'\\');
    if ((share && parts.size()<2) || ((share || path.size()>3) &&
        std::any_of(parts.begin(),parts.end(),[](const Str& s){return s.empty()||s.ends_with(L'.')||s.ends_with(L' ');})))
        throw Error(L"Недопустимый компонент пути файловой базы.");
    return {{},fullPath(path)};
}
Str Address::host(const Str& server) {
    const auto invalid=L"Ожидается имя сервера или адрес с портом кластера.";
    if(server.empty()||server.size()>270||illegal(server,L"\\/?@#")) throw Error(invalid);
    size_t end;
    if(server.front()==L'[') {
        auto close=server.find(L']');
        IN6_ADDR addr{};
        if(close==server.npos || InetPtonW(AF_INET6,server.substr(1,close-1).c_str(),&addr)!=1)
            throw Error(invalid);
        end=close+1;
    } else {
        end=server.find(L':');
        if(end==server.npos) end=server.size();
        if(!end || !letter(server.front(),false)) throw Error(invalid);
        for(size_t i=1;i<end;++i)
            if(!letter(server[i],false) && server[i]!=L'.' && server[i]!=L'-') throw Error(invalid);
    }
    if(end<server.size()) {
        if(server[end]!=L':' || server.size()-end>6) throw Error(invalid);
        number(server.substr(end+1),65535,L"порта");
    }
    return lower(server.substr(0,end));
}
Address Address::cluster(const Str& server,const Str& name) {
    host(server);
    if(name.empty() || name.size()>255 || trim(name)!=name || name==L"." || name==L".." || illegal(name,L"\\/;\"?&#"))
        throw Error(L"Некорректное имя базы на сервере.");
    return {server,name};
}
Str Address::key() const {
    if(!file()) return L"cfg1c://server/"+server+L"/"+escape(name);
    bool share=name.starts_with(L"\\\\");
    Strings parts=split(name.substr(share?2:0),L'\\');
    for(size_t i=share?0:1;i<parts.size();++i) parts[i]=escape(parts[i]);
    return (share?L"cfg1c://file//":L"cfg1c://file/")+join(parts,L"/");
}
Str Settings::endpoint(const Str& url) {
    auto delimiter=url.find(L"://");
    auto scheme=lower(url.substr(0,delimiter));
    if(delimiter==url.npos || (scheme!=L"http" && scheme!=L"https"))
        throw Error(L"Укажите URL сервера отладки без пароля и пути, например http://server:1550.");
    Str authority=url.substr(delimiter+3);
    if(authority.ends_with(L'/')) authority.pop_back();
    Address::host(authority);
    return scheme+L"://"+authority+L"/";
}
Str Settings::clusterEndpoint(const Str& server) const {
    auto it=debugServers.find(server);
    return it!=debugServers.end() ? endpoint(it->second) : L"http://"+Address::host(server)+L":1550/";
}
Str Link::withUuid(const Target& target) const {
    if(!line) throw Error(L"Для ссылки с UUID нужен номер строки.");
    auto link=address.key()+L"?module="+target.fullName+L"&line="+std::to_wstring(line)
        +L"&column="+std::to_wstring(column)+L"&uuid="+target.objectId;
    if(!text.empty()) link+=L"&text="+escape(text,true);
    return link.size()<=8192 ? link : Str{};
}
Link Link::parse(const Str& input) {
    if(input.size()>8192 || !ieq(input.substr(0,8),L"cfg1c://") || illegal(input,L"\"#"))
        throw Error(L"Некорректная ссылка cfg1c://.");
    auto mark=input.find(L'?');
    Str target=input.substr(8,mark-8);
    auto slash=target.find(L'/');
    if(slash==target.npos) throw Error(L"В ссылке нет адреса базы.");
    auto type=lower(target.substr(0,slash)), path=target.substr(slash+1);
    Link link;
    if(type==L"file") {
        path=unescape(path);
        if(path.starts_with(L'/')) {
            auto start=path.find_first_not_of(L'/');
            if(start==path.npos) throw Error(L"Не указан путь файловой базы.");
            path=L"//"+path.substr(start);
        }
        link.address=Address::fromFile(path);
    } else {
        while(path.ends_with(L'/')) path.pop_back();
        auto parts=split(path,L'/');
        if(type!=L"server"||parts.size()!=2)
            throw Error(L"Укажите cfg1c://server/сервер/база или cfg1c://file/C:/каталог.");
        link.address=Address::cluster(unescape(parts[0]),unescape(parts[1]));
    }
    if(mark==input.npos) return link;
    StringMap query;
    for(const Str& pair:split(input.substr(mark+1),L'&')) {
        auto eq=pair.find(L'=');
        Str k=lower(pair.substr(0,eq));
        if(eq==pair.npos || (k!=L"module"&&k!=L"line"&&k!=L"column"&&k!=L"uuid"&&k!=L"text") ||
           !query.emplace(k,unescape(pair.substr(eq+1),k==L"text")).second)
            throw Error(L"Ожидаются неповторяющиеся параметры module, line, column, uuid, text.");
    }
    link.module=normalize(query[L"module"]);
    if(link.module.size()>512) throw Error(L"Слишком длинное имя модуля.");
    for(const auto& part:split(link.module,L'.'))
        if(!identifier(part)) throw Error(L"Некорректное или пропущенное имя модуля.");
    if(query.contains(L"uuid")) {
        link.uuid=lower(query.at(L"uuid"));
        if(!validUuid(link.uuid)) throw Error(L"Параметр uuid должен содержать UUID объекта метаданных.");
    }
    if(query.contains(L"line")) link.line=number(query.at(L"line"),9999999,L"line");
    if(query.contains(L"column")) link.column=number(query.at(L"column"),99999,L"column");
    if(query.contains(L"text")) {
        link.text=query.at(L"text");
        if(trim(link.text).empty() || illegal(link.text,L"\u2028\u2029"))
            throw Error(L"Для text укажите непустое сообщение в одну строку.");
    }
    if(!link.line && query.size()!=1) throw Error(L"Для column, uuid и text укажите номер строки.");
    return link;
}
}
