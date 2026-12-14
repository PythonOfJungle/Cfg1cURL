#include "commands.hpp"
#include <json.hpp>
#include <charconv>

namespace cfg {
namespace {
using Json = nlohmann::ordered_json;
constexpr char handler[]="custom:cfg1curl";
std::string encode(const Json& value) { return value.dump(-1,' ',true); }

bool dump(const fs::path& dir) {
    return fs::is_regular_file(fileApiPath(dir/L"Configuration.xml")) || fs::is_regular_file(fileApiPath(dir/L"ConfigDumpInfo.xml"));
}
bool inside(const Str& path,const Str& root) {
    return path.size()>=root.size() && ieq(std::wstring_view(path).substr(0,root.size()),root)
        && (path.size()==root.size() || root.ends_with(L'\\') || path[root.size()]==L'\\');
}
struct Match { Str root,module; Strings keys; };
Match lookup(const Str& path,const Settings& settings) {
    Match result;
    if(!isModule(path)) return {};
    for(auto& [key,dir]:settings.xmlRoots) {
        Str root=fullPath(dir);
        if(root.size()>result.root.size() && path.size()>root.size() && inside(path,root))
            result.root=root;
    }
    if(result.root.empty()) return {};
    Str relative=path.substr(result.root.size()+!result.root.ends_with(L'\\'));
    std::replace(relative.begin(),relative.end(),L'\\',L'/');
    try { result.module=moduleFromFile(relative); }
    catch(const Error&) {
        for(auto dir=fs::path(path).parent_path(); dir.native().size()>result.root.size();) {
            if(dump(dir)) return {};
            if(dir==dir.parent_path()) break;
            dir=dir.parent_path();
        }
        throw;
    }
    if(findFile(result.root,relative).empty()) throw Error(L"Файл модуля отсутствует в выгрузке.");
    for(auto& [key,dir]:settings.xmlRoots)
        if(ieq(fullPath(dir),result.root)) result.keys.push_back(key);
    return result;
}
const Json& field(const Json& obj,const Str& name) {
    static const Json absent=nullptr;
    for(const auto& [key,value]:obj.items())
        if(ieq(wide(key),name)) return value;
    return absent;
}
int position(const Json& value,int fallback) {
    if(value.is_null()) return fallback;
    if(value.is_number_integer() && value>=INT_MIN && value<=INT_MAX) return value.get<int>();
    if(value.is_string()) {
        auto& s=value.get_ref<const std::string&>();
        int n=0;
        auto [p,err]=std::from_chars(s.data(),s.data()+s.size(),n);
        if(err==std::errc{} && p==s.data()+s.size()) return n;
    }
    throw Error(L"Недопустимый формат позиции Codex.");
}
Str baseKey(const Str& input) {
    if(input.find(L'?')!=Str::npos) throw Error(L"Укажите адрес базы без параметров.");
    return Link::parse(input).address.key();
}
}
bool isModule(const Str& path) {
    return path.size()>=4 && ieq(path.substr(path.size()-4),L".bsl") && !fs::is_directory(fileApiPath(path));
}
Request Request::parse(const Str& json) {
    try {
        auto obj=Json::parse(utf8(json),[](int n,Json::parse_event_t,Json&) {
            if(n>64) throw Error(L"Слишком большая вложенность JSON от Codex.");
            return true;
        });
        if(!obj.is_object() || field(obj,L"target")!=handler || !field(obj,L"path").is_string())
            throw Error(L"Ожидается запрос обработчика Cfg1cURL от Codex.");
        Request result;
        result.path=fullPath(wide(field(obj,L"path").get<std::string>()));
        auto& loc=field(obj,L"location");
        if(!loc.is_null()) {
            if(!loc.is_object()) throw Error(L"Неверный формат позиции Codex.");
            result.line=position(field(loc,L"line"),0);
            result.column=position(field(loc,L"column"),1);
        }
        return result;
    } catch (const Json::exception&) { throw Error(L"Некорректный JSON от Codex."); }
}
std::optional<Link> Request::link(const Settings& settings, const std::function<Str(const Strings&)>& chooser) const {
    auto match=lookup(path,settings);
    if(match.keys.empty()) return {};
    if(line && (*line<1 || *line>9999999 || column<1 || column>99999))
        throw Error(L"Недопустимый номер строки или колонки в запросе Codex.");
    if(match.keys.size()>1 && !chooser) throw Error(L"С этим каталогом XML связано несколько баз.");
    auto key=match.keys.size()==1 ? match.keys.front() : chooser(match.keys);
    if(key.empty()) throw Cancelled(L"Выбор базы отменён.");
    if(std::find(match.keys.begin(),match.keys.end(),key)==match.keys.end())
        throw Error(L"База не привязана к этому каталогу.");
    if(!line && commonObject(match.module).empty())
        throw Error(L"Codex не передал строку. Укажите её в ссылке, например Module.bsl#L9C6.");
    return Link{Link::parse(key).address,match.module,line.value_or(0),column,{},{}};
}
bool agentCommand(const Str& c) {
    return c==L"--list-bases" || c==L"--list-bindings" || c==L"--resolve" || c==L"--bind" ||
           c==L"--unbind" || c==L"--codex-project";
}
std::string agentError(const Str& reason) { return encode(Json{{"error",utf8(reason)}}); }
std::string agentBases(const Bases& bases) {
    Json result=Json::array();
    for(auto& b:bases) result.push_back({{"title",utf8(b.title)},{"address",utf8(b.address.key())}});
    return encode(result);
}
std::string agent(const Strings& args,const fs::path& path,const Str& config,const Str& exe) {
    size_t n=args.size();
    auto& cmd=args.at(0);
    if(cmd==L"--list-bases" && n==1) return agentBases(readBases());
    auto settings=Settings::load(path);
    auto& roots=settings.xmlRoots;
    if(cmd==L"--list-bindings" && n==1) {
        auto result=Json::array();
        for(auto& [key,root]:roots) result.push_back({{"address",utf8(key)},{"root",utf8(root)}});
        return encode(result);
    }
    if(cmd==L"--resolve" && n==2) {
        auto match=lookup(fullPath(args[1]),settings);
        auto keys=Json::array();
        for(auto& addr:match.keys) keys.push_back(utf8(addr));
        return encode(Json{{"route",keys.empty()?"explorer":keys.size()==1?"module":"ambiguous"},
            {"root",keys.empty()?Json(nullptr):Json(utf8(match.root))},
            {"module",keys.empty()?Json(nullptr):Json(utf8(match.module))},{"addresses",keys}});
    }
    if(cmd==L"--bind" && n>=3 && n<=5) {
        bool replace=false,share=false;
        for(size_t i=3;i<n;++i) {
            if(args[i]==L"--replace" && !replace) replace=true;
            else if(args[i]==L"--share" && !share) share=true;
            else throw Error(L"Неизвестный или повторный аргумент --bind.");
        }
        Str address=baseKey(args[1]),root=fullPath(args[2]);
        if(!dump(root)) throw Error(L"В корне выгрузки нужен Configuration.xml или ConfigDumpInfo.xml.");
        auto it=roots.find(address);
        bool changed=it==roots.end() || !ieq(it->second,root);
        if(changed) {
            if(it!=roots.end() && !replace) throw Error(L"У базы уже есть другой каталог. Для замены нужен --replace.");
            for(auto& [key,dir]:roots)
                if(!share && ieq(dir,root)) throw Error(L"Каталог уже связан с другой базой. Для совместного использования нужен --share.");
            roots[address]=root;
            settings.save(path);
        }
        return encode(Json{{"address",utf8(address)},{"root",utf8(root)},{"changed",changed}});
    }
    if(cmd==L"--unbind" && n==2) {
        auto address=baseKey(args[1]);
        bool changed=roots.erase(address)!=0;
        if(changed) settings.save(path);
        return encode(Json{{"address",utf8(address)},{"changed",changed}});
    }
    if(cmd==L"--codex-project" && (n==2 || (n==3 && args[2]==L"--replace"))) {
        auto project=fullPath(args[1]);
        bool root=fs::path(project)==fs::path(project).root_path() ||
            (project.starts_with(L"\\\\") && split(project.substr(2),L'\\').size()<=2);
        if(root || !fs::is_directory(fileApiPath(project)) || std::none_of(roots.begin(),roots.end(),[&](const auto& pair){
                return inside(pair.second,project) || inside(project,pair.second);
            })) throw Error(L"Укажите папку проекта с привязанной XML-выгрузкой.");
        bool changed=selectProject(project,n==3,config,exe);
        return encode(Json{{"project",utf8(project)},{"target",handler},{"changed",changed}});
    }
    throw Error(L"Проверьте параметры команды в --help.");
}
}
