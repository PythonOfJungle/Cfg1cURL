#include "cfg.hpp"
#include <json.hpp>

namespace cfg {
using Json = nlohmann::ordered_json;
namespace {
fs::path location(const fs::path& path) {
    return path.empty() ? fs::path(dataFolder())/L"settings.json" : path;
}
Json parseSettings(const Bytes& data) {
    if(!data) return Json::object();
    try {
        auto source=utf8(decode(*data));
        if(source.find('\0')!=source.npos) throw Error(L"Нулевой символ в settings.json.");
        auto json=Json::parse(source, [](int depth,Json::parse_event_t,Json&) {
            if(depth>64) throw Error(L"Слишком большая вложенность settings.json.");
            return true;
        });
        if(!json.is_object()) throw Error(L"Ожидается объект JSON в settings.json.");
        return json;
    } catch (const Json::exception&) { throw Error(L"Неверный формат settings.json."); }
}
Str savedPath(const Str& path) {
    // Older versions allowed fully qualified long paths in settings. Never grant
    // the same exception to paths passed by an external editor or in a URL.
    if(ieq(path.substr(0,8),LR"(\\?\UNC\)")) return fullPath(L"\\\\"+path.substr(8));
    if(path.starts_with(LR"(\\?\)") && path.size()>=7 && path[5]==L':' && path[6]==L'\\')
        return fullPath(path.substr(4));
    return fullPath(path);
}
std::string mergeSettings(const Json& known,const Bytes& original) {
    auto output=known.dump(2);
    if(!original) return output;
    // The full object was validated on load. Preserve the original value tokens
    // of future fields, including integers and decimals outside double precision.
    auto text=utf8(decode(*original));
    size_t begin=0,colon=0;
    int depth=0;
    for(size_t i=0;i<text.size();++i) {
        char ch=text[i];
        if(ch=='"') {
            while(++i<text.size() && text[i]!='"') if(text[i]=='\\') ++i;
        } else if(ch=='{' || ch=='[') {
            if(++depth==1) begin=i+1;
        } else if(ch==':' && depth==1) colon=i;
        else {
            if(depth==1 && (ch==',' || ch=='}')) {
                if(colon>begin) {
                    auto key=Json::parse(text.substr(begin,colon-begin)).get<std::string>();
                    if(!known.contains(key)) {
                        auto start=text.find_first_not_of(" \n\t\r",begin);
                        output.insert(output.size()-2,",\n  "+text.substr(start,i-start));
                    }
                }
                begin=i+1;
            }
            if(ch==']'||ch=='}') --depth;
        }
    }
    return output;
}
StringMap loadMap(const Json& item) {
    StringMap fields;
    if(!item.is_null()) {
        if(!item.is_object()) throw Error(L"Ожидается словарь в settings.json.");
        for(auto& [key,value]:item.items()) {
            if(!value.is_string() || !fields.emplace(wide(key),wide(value.get<std::string>())).second)
                throw Error(L"В settings.json есть дубликат или неверный тип значения.");
        }
    }
    return fields;
}
Json dumpMap(const StringMap& values) {
    auto result=Json::object();
    for(auto& [name,value]:values) result[utf8(name)]=utf8(value);
    return result;
}
}
Settings Settings::load(const fs::path& path) {
    Settings settings;
    settings.original=readLocal(location(path));
    auto data=parseSettings(settings.original);
    try {
        if(!data["PlatformPath"].is_null()) settings.platformPath=wide(data.at("PlatformPath").get<std::string>());
        settings.xmlRoots=loadMap(data["XmlRoots"]);
        settings.debugServers=loadMap(data["DebugServers"]);
        settings.loggingEnabled=data.value("LoggingEnabled",true);
        settings.autoEnableHttpDebug=data.value("AutoEnableHttpDebug",true);
        if(data.contains("TimeoutSeconds")) {
            auto& time=data.at("TimeoutSeconds");
            if(!time.is_number_integer() || time<10 || time>600)
                throw Error(L"Время ожидания должно быть от 10 до 600 секунд.");
            settings.timeoutSeconds=time.get<int>();
        }
    } catch (const Json::exception&) { throw Error(L"Неверный тип параметра в settings.json."); }
    settings.validate();
    return settings;
}
void Settings::validate() {
    if(timeoutSeconds<10 || timeoutSeconds>600)
        throw Error(L"Время ожидания должно быть от 10 до 600 секунд.");
    if(trim(platformPath).empty()) platformPath.clear();
    if(!platformPath.empty()) {
        platformPath=savedPath(platformPath);
        if(!ieq(fs::path(platformPath).filename().wstring(),L"1cv8.exe"))
            throw Error(L"Укажите полный путь к 1cv8.exe.");
    }
    StringMap roots;
    for(const auto& [key,path]:xmlRoots) {
        auto link=Link::parse(key);
        if(!link.module.empty() || !roots.emplace(link.address.key(),savedPath(path)).second)
            throw Error(L"В XML-привязках укажите уникальный адрес базы без параметров.");
    }
    xmlRoots=std::move(roots);
    for(const auto& [server,url]:debugServers) {
        Address::host(server);
        endpoint(url);
    }
}
void Settings::save(const fs::path& path) {
    validate();
    auto data=Json::object();
    data["PlatformPath"]=platformPath.empty()? Json(nullptr) : Json(utf8(platformPath));
    data["XmlRoots"]=dumpMap(xmlRoots);
    data["DebugServers"]=dumpMap(debugServers);
    data["TimeoutSeconds"]=timeoutSeconds;
    data["LoggingEnabled"]=loggingEnabled;
    data["AutoEnableHttpDebug"]=autoEnableHttpDebug;
    auto bytes=mergeSettings(data,original);
    writeLocal(location(path),original,bytes);
    original=std::move(bytes);
}
}
