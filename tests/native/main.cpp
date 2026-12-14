#include "test.hpp"
#include "commands.hpp"
#include "file_internal.hpp"
#include "nav_internal.hpp"
#include <iostream>
#include <thread>
#include <json.hpp>

namespace cfg {
void labTests();
void registryTests();
namespace {
using Json=nlohmann::json;

void linkTests() {
    auto link=Link::parse(L"cfg1c://server/SERVER:2541/База?module=ПереходА&line=33");
    check(link.address.name==L"База" && link.module==L"ПереходА" && link.line==33 && link.column==1);
    check(ieq(link.address.key(),Link::parse(L"cfg1c://server/server:2541/%D0%B1аза").address.key()));
    check(Link::parse(L"cfg1c://file/C:/Базы/Тест%20один").address.name==LR"(C:\Базы\Тест один)");
    check(Link::parse(L"cfg1c://file//nas/share/Каталог").address.name==LR"(\\nas\share\Каталог)");
    for(Str path:{LR"(\\nas\share\База)",LR"(C:\Каталог\Моя база#1)",LR"(C:\abc\%20)",L"C:\\",LR"(C:\ #$'&+%=)"})
        check(Link::parse(Address::fromFile(path).key()).address.name==path);
    for(Str invalid:{L"https://server/s/b",L"cfg1c://server/host;bad/b",L"cfg1c://server/user@host/b",
        L"cfg1c://server/host:65537/b",L"cfg1c://file/relative",L"cfg1c://file/C:/../file",
        L"cfg1c://file/C:/temp/%22bad",L"cfg1c://file/C:/temp?line=25",L"cfg1c://server/test/base?module=A&line=1&Line=3",
        L"cfg1c://server/server/base?module=name&line=1&uuid=test",L"cfg1c://server/test/base?module=bad%2Fvalue",
        L"cfg1c://server/host/base?module=M&column=2",L"cfg1c://server/host/base?module=M&line=0",
        L"cfg1c://server/host/base?module=M&execute=anything",L"cfg1c://server/host/base?module=M&line=1#test",
        L"cfg1c://file/C:/base?module=А%00Б",L"cfg1c://file/C:/base?module=А&uuid=",L"cfg1c://file/.",L"cfg1c://file/%FF",
        L"cfg1c://server/host/base?module=Обмен&text=Пример", L"cfg1c://server/host/base?module=Обмен&line=99999999"})
        reject([&]{Link::parse(invalid);});
    Settings settings;
    check(ieq(settings.clusterEndpoint(L"SERVER:2541"),L"http://server:1550/"));
    settings.debugServers[L"SERVER:2541"]=L"http://debug:2550";
    check(settings.clusterEndpoint(L"server:2541")==L"http://debug:2550/");
    for(auto invalid:{L"http://user:pass@server:1550/",L"file:///C:/Test",L"http://host:1550/path",L"http://host:0"})
        reject([&]{Settings::endpoint(invalid);});
    check(Settings::endpoint(L"https://[::1]:3550/")==L"https://[::1]:3550/");
    Str longAddress=L"cfg1c://server/host/"+Str(63,L'Я');
    check(!resolve(Link::parse(longAddress+L"A?module=Обмен"),settings).commonName.empty());
    check(resolve(Link::parse(longAddress+L"Б"),settings).commonName.empty());
    reject([&]{resolve(Link::parse(longAddress+L"Б?module=Обмен"),settings);});
    reject([&]{resolve(Link::parse(L"cfg1c://server/host/base?module=Документ.Тест.МодульОбъекта"),settings);});
    auto url=L"cfg1c://file/C:/Базы/Тест%20%231%25?module=ПереходА&line=6&column=8"s;
    auto direct=Link::parse(url+L"&uuid=efcb0286-e25a-4212-8198-ee6a000e0388");
    auto target=resolve(direct,settings).target;
    check(target && target->objectId==direct.uuid);
    check(direct.withUuid(*target).find(L"&text=")==Str::npos);
    direct.text=L"Проверить НДС 20% & сумму + итог #42? «тест» = %26";
    auto copy=Link::parse(direct.withUuid(*target));
    check(copy.address.key()==direct.address.key() && copy.text==direct.text && copy.uuid==direct.uuid &&
          copy.module==L"ОбщийМодуль.ПереходА.Модуль" && copy.line==6 && copy.column==8);
    direct.text=Str(1400,L'Я');
    check(direct.withUuid(*target).empty());
    check(Link::parse(url+L"&TeXt=А+%2B+Б%3D%22В%22").text==L"А + Б=\"В\"");
    for(auto v:{L"",L"%20",L"++",L"a%00b",L"abc%0D%0AСтрока",L"abc%E2%80%A8x",L"a&TEXT=b"})
        reject([&]{Link::parse(url+L"&text="+v);});
}

void agentTests() {
    TempDir tmp;
    auto cfg=tmp.path/L"settings.json",toml=tmp.path/L"config.toml";
    auto project=tmp.path/L"Проект 1",folder=project/L"config";
    auto file=folder/L"CommonModules"/L"Обмен"/L"Ext"/L"Module.bsl";
    fs::create_directories(file.parent_path());
    std::ofstream(file).close();
    Str base=L"cfg1c://server/host/Test",other=L"cfg1c://file/C:/Bases/Test";
    auto exe=LR"(C:\Program Files\O'Brien\Cfg1cURL.exe)"s;
    std::string bytes="\xff\xfe";
    for(char c:std::string(R"({"TimeoutSeconds":91,"Future":123})")) {bytes+=c;bytes+='\0';}
    writeLocal(cfg,{},bytes);
    auto stale=Settings::load(cfg);
    check(stale.loggingEnabled && stale.autoEnableHttpDebug && stale.timeoutSeconds==91);
    auto run=[&](Strings args){return Json::parse(agent(args,cfg,toml.wstring(),exe));};
    auto route=[&]{return run({L"--resolve",file.wstring()}).at("route").get<std::string>();};
    auto bind=[&](Str key, fs::path dir, Str option=L""){
        Strings args={L"--bind",key,dir.wstring()};
        if(!option.empty()) args.push_back(option);
        return run(args).at("changed").get<bool>();
    };
    check(route()=="explorer");
    reject([&]{bind(base,folder);});
    std::ofstream(folder/L"Configuration.xml").close();
    reject([&]{bind(base+L"?module=Test",folder);});
    reject([&]{bind(base,L"relative");});
    check(bind(base,folder) && !bind(base,folder/L""));
    check(run({L"--list-bindings"}).size()==1 && route()=="module");
    check(Settings::load(cfg).timeoutSeconds==91 && Json::parse(*readLocal(cfg)).at("Future")==123);
    reject([&]{stale.save(cfg);});
    reject([&]{bind(other,folder);});
    check(bind(other,folder,L"--share") && route()=="ambiguous");
    auto resolved=run({L"--resolve",file.wstring()});
    check(resolved.at("module")=="ОбщийМодуль.Обмен.Модуль" && resolved.at("addresses").size()==2);
    auto req=Request::parse(wide(Json{{"target","custom:cfg1curl"},{"path","/"+utf8(file.generic_wstring())},
                                         {"location",{{"line",9},{"column",6}}}}.dump()));
    auto settings=Settings::load(cfg);
    check(req.path==file.wstring());
    reject([&]{req.link(settings);});
    reject([&]{req.link(settings,[](auto&){return L"";});});
    reject([&]{req.link(settings,[](auto&){return L"cfg1c://server/unrelated/Base";});});
    auto chosen=req.link(settings,[&](auto&){return other;});
    check(chosen && chosen->line==9 && chosen->column==6 && chosen->address.key()==other);
    std::ofstream(project/L"ConfigDumpInfo.xml").close();
    reject([&]{bind(other,project);});
    check(bind(other,project,L"--replace") && route()=="module");
    auto single=Settings::load(cfg);
    check(req.link(single)->address.key()==base);
    req.line.reset();
    check(req.link(single)->line==0);
    for(auto [line,column]:{std::pair{0,1},{1,-3},{1,100000},{10000000,1}}) {
        req.line=line; req.column=column;
        reject([&]{req.link(single);});
        check(!req.link({}));
    }
    for(auto bad:{L"{}",L"{",LR"({"target":"other","path":"C:/a"})"}) reject([&]{Request::parse(bad);});
    for(auto bad:{L"local.bsl",LR"(C:\file:stream)",LR"(\\?\C:\file)",LR"(C:\test"name)"})
        reject([&]{fullPath(bad);});
    auto unbind=[&](Str key){return run({L"--unbind",key}).at("changed").get<bool>();};
    check(unbind(base) && route()=="explorer");
    check(bind(base,folder) && route()=="module");
    check(unbind(other) && !unbind(other));
    reject([&]{run({L"--codex-project",project.wstring()});});
    changeCodex(true,toml.wstring(),exe);
    reject([&]{run({L"--codex-project",project.root_path().wstring()});});
    check(run({L"--codex-project",project.wstring()}).at("changed")==true);
    check(run({L"--codex-project",upper(project.wstring())}).at("changed")==false);
    check(unbind(base) && route()=="explorer");
    auto json=agentBases({{L"База",Address::cluster(L"host",L"Тест"),L"hidden",L"x64"}});
    check(std::all_of(json.begin(),json.end(),[](unsigned char c){return c<128;}));
    check(Json::parse(json).at(0).size()==2);
}
void fileTests() {
    TempDir tmp;
    auto file=tmp.path/L"settings.json",journal=tmp.path/L"log.txt";
    Settings s;
    check(s.autoEnableHttpDebug);
    s.autoEnableHttpDebug=false;
    s.loggingEnabled=false;
    s.save(file);
    check(!Settings::load(file).autoEnableHttpDebug);
    appendLog(journal,L"hidden",file);
    check(!fs::exists(journal));
    s.loggingEnabled=true; s.save(file);
    appendLog(journal,L"visible",file);
    std::atomic_int success=0;
    std::vector<std::thread> writers;
    for(int i=0;i<8;++i) writers.emplace_back([&,copy=s,i]()mutable{
        copy.timeoutSeconds=20+i;
        try { copy.save(file); ++success; } catch(const Error&) {}
        appendLog(journal,L"parallel",file);
    });
    for(auto& thread:writers) thread.join();
    check(success==1);
    auto text=*readLocal(journal);
    check(text.find("visible")!=text.npos && std::count(text.begin(),text.end(),'\n')==9);
    auto saved=Settings::load(file);
    saved.loggingEnabled=false;
    saved.save(file);
    reject([&]{s.save(file);});
    appendLog(journal,L"hidden",file);
    check(*readLocal(journal)==text);
    fs::copy_file(journal,journal.wstring()+L".old");
    clearLogs(journal);
    check(!fs::exists(journal) && !fs::exists(journal.wstring()+L".old"));
    check(!Settings::load(file).loggingEnabled && !Settings::load(file).autoEnableHttpDebug);
    auto other=tmp.path/L"external.json";
    auto bad=tmp.path/L"bad.json";
    writeLocal(bad,{},R"({"AutoEnableHttpDebug":"false"})");
    reject([&]{Settings::load(bad);});
    auto after=readLocal(file);
    writeLocal(other,{},"different");
    reject([&]{files::restoreConflict(file,other,after);});
    check(*readLocal(file)=="different" && !fs::exists(other));
    writeLocal(other,{},"another");
    reject([&]{files::restoreConflict(file,other,after);});
    check(*readLocal(file)=="different" && *readLocal(other)=="another");
    reject([&]{files::replacementFailed(file,other,ERROR_UNABLE_TO_MOVE_REPLACEMENT_2);});
    check(*readLocal(file)=="different" && *readLocal(other)=="another");
    fs::remove(file);
    reject([&]{files::replacementFailed(file,other,ERROR_UNABLE_TO_MOVE_REPLACEMENT_2);});
    check(*readLocal(file)=="another" && !fs::exists(other));
    writeLocal(file,"another",std::string("{}\0tail",7));
    reject([&]{Settings::load(file);});
    std::string future=R"({"N":[18446744073709551617,2.123456789012345678901,{"k":"a,\"}"}],"Field":true})";
    writeLocal(file,readLocal(file),future);
    auto extended=Settings::load(file);
    extended.platformPath=LR"(\\?\C:\Platform\1cv8.exe)";
    extended.xmlRoots.emplace(L"cfg1c://server/host/Base", LR"(\\?\UNC\host\share\XML)");
    extended.save(file);
    auto actual=*readLocal(file);
    check(actual.find("18446744073709551617,2.123456789012345678901")!=actual.npos);
    check(Json::parse(actual).at("Field")==true);
    check(Settings::load(file).platformPath==LR"(C:\Platform\1cv8.exe)");
    check(Settings::load(file).xmlRoots.begin()->second==LR"(\\host\share\XML)");
}
}
}
int wmain(int argc, wchar_t** argv) {
    using namespace cfg;
    try {
        check(SUCCEEDED(OleInitialize(nullptr)));
        struct Guard { ~Guard(){OleUninitialize();} } guard;
        if(argc==2 && Str(argv[1])==L"--lab") { labTests(); return 0; }
        linkTests(); std::cout<<"OK  cfg1c, UUID, UNC, escaping, endpoint overrides\n";
        fileTests(); std::cout<<"OK  settings concurrency, log toggle and cleanup\n";
        agentTests(); std::cout<<"OK  Codex requests, binding and routing, JSON, project selection\n";
        integrationTests(); std::cout<<"OK  metadata, XML, Codex registration and skill\n";
        registryTests(); std::cout<<"OK  isolated protocol registration and conflict checks\n";
        uiTests(); std::cout<<"OK  UI validation and manual rendering\n";
        navigationTests(); std::cout<<"OK  1C launch, HTTP profiles, cache, HTTP debugger, focus policy\n";
        return 0;
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; }
    catch (...) { std::cerr<<"unexpected exception\n"; }
    return 1;
}
