#include "commands.hpp"
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

namespace cfg {
namespace {
void output(const Str& text,bool error=false) {
    auto h=GetStdHandle(error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    if(!h || h==INVALID_HANDLE_VALUE) return;
    DWORD mode=0,n=0;
    if(GetConsoleMode(h,&mode)) WriteConsoleW(h,text.data(),DWORD(text.size()),&n,nullptr);
    else {
        auto bytes=utf8(text);
        for(size_t offset=0;offset<bytes.size();) {
            if(!WriteFile(h,bytes.data()+offset,DWORD(bytes.size()-offset),&n,nullptr)||!n) break;
            offset+=n;
        }
    }
}
void line(const Str& text,bool error=false) { output(text+L"\r\n",error); }
void warn(const Str& text,UINT icon=MB_ICONWARNING) {
    MessageBoxW(nullptr,text.c_str(),L"Cfg1cURL",MB_OK|icon);
}
Str ageAtEntry() {
    FILETIME start,exit,kernel,user,now;
    GetSystemTimePreciseAsFileTime(&now);
    if(!GetProcessTimes(GetCurrentProcess(),&start,&exit,&kernel,&user)) return L"?";
    auto ticks=[](FILETIME t){return (ULONGLONG(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    return std::to_wstring((ticks(now)-ticks(start))/10000);
}
void reveal(const Str& path) {
    // Let Explorer reveal a file, never execute a file supplied by the editor.
    if(fs::is_directory(path)) {
        wchar_t windows[MAX_PATH]{};
        if(!GetWindowsDirectoryW(windows,MAX_PATH)) throw Error(winError());
        auto explorer=Str(windows)+L"\\explorer.exe";
        auto command=L"\""+explorer+L"\" \""+path+(path.ends_with(L'\\') ? L"\\":L"")+L"\"";
        STARTUPINFOW start{};
        start.cb=sizeof(start);
        PROCESS_INFORMATION pi{};
        if(!CreateProcessW(explorer.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&start,&pi))
            throw Error(winError());
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return;
    }
    PIDLIST_ABSOLUTE item=nullptr;
    auto status=SHParseDisplayName(path.c_str(),nullptr,&item,0,nullptr);
    if(SUCCEEDED(status) && item) {
        status=SHOpenFolderAndSelectItems(item,0,nullptr,0);
        CoTaskMemFree(item);
    }
    if(FAILED(status)) throw Error(L"Не удалось показать файл в Проводнике. "+winError(status));
}
int openLink(const Link& link,const Settings& settings,bool interactive,Options options) {
    if(interactive && !settings.xmlRoots.contains(link.address.key())) {
        auto bases=readBases();
        if(std::none_of(bases.begin(),bases.end(),[&](const auto& entry){return ieq(entry.address.key(),link.address.key());})) {
            auto msg=L"Адрес отсутствует в списке баз и сопоставлениях XML.\n\n"+link.address.key()
                +L"\n\nРазрешить переход к этой базе?";
            if(MessageBoxW(nullptr,msg.c_str(),L"Cfg1cURL",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)!=IDYES) return 2;
        }
    }
    options.retry=[&](const Str& reason){return promptRetry(nullptr,link.address,reason);};
    auto result=navigate(link,settings,options);
    line(result.message);
    if(result.partial && interactive) warn(result.message,MB_ICONINFORMATION);
    return result.partial ? 3 : 0;
}
int run(const Strings& args,const Str& cmd,bool interactive,const std::optional<Source>& source,const Str& initial) {
    auto count=args.size();
    if(count==1) {
        if(cmd==L"--version") { line(versionName()); return 0; }
        if(cmd==L"--manual" || cmd==L"--licenses") { output(decode(resource(cmd==L"--manual"?ManualId:LicensesId))); return 0; }
        if(cmd==L"--help" || cmd==L"-h" || cmd==L"/?") { output(versionName()+decode(resource(HelpId))); return 0; }
        if(cmd==L"--status") {
            auto state=inspectProtocol();
            line(state==Registration::Free?L"free":state==Registration::Occupied?L"occupied":L"installed");
            return 0;
        }
        if(cmd==L"--register"||cmd==L"--unregister") { changeProtocol(cmd==L"--register"); return 0; }
        if(cmd==L"--register-codex"||cmd==L"--unregister-codex") {
            bool enable=cmd==L"--register-codex";
            changeCodex(enable);
            line(enable?L"Обработчик и навык подключены. Перезапустите Codex.":L"Отключение завершено. Перезапустите Codex.");
            return 0;
        }
    }
    if(agentCommand(cmd)) { line(wide(agent(args))); return 0; }
    if(interactive) {
        INITCOMMONCONTROLSEX init{sizeof(init),ICC_WIN95_CLASSES|ICC_STANDARD_CLASSES|ICC_LINK_CLASS};
        InitCommonControlsEx(&init);
    }
    if(count==0) {
        Settings settings;
        try { settings=Settings::load(); }
        catch(const std::exception& e) {
            warn(L"Не удалось загрузить настройки. "+message(e)+L"\n\nПроверьте settings.json и откройте программу заново.");
        }
        return runUI(std::move(settings));
    }
    if(count==2) {
        if(cmd==L"--codex"||cmd==L"--check-codex") {
            auto request=Request::parse(args[1]);
            auto settings=isModule(request.path) ? Settings::load() : Settings{};
            auto link=request.link(settings,source ? chooseBase : nullptr);
            if(!link) {
                if(source) reveal(request.path);
                else line(L"explorer");
                return 0;
            }
            if(!source) {
                auto url=link->address.key()+L"?module="+link->module;
                if(link->line) url+=L"&line="+std::to_wstring(link->line)+L"&column="+std::to_wstring(link->column);
                line(url);
                return 0;
            }
            log(L"Codex. "+link->module+L", строка "+std::to_wstring(link->line)+L", колонка "+
                std::to_wstring(link->column)+L". При запуске "+initial+L".");
            Options options;
            options.origin=source;
            return openLink(*link,settings,true,options);
        }
        if(cmd==L"--check") {
            auto link=Link::parse(args[1]);
            auto dest=resolve(link,Settings::load());
            line(link.address.key()+L" "+link.module+L" "+dest.description);
            if(dest.target) {
                Str ready=link.withUuid(*dest.target);
                if(ready.empty()) { line(TooLong); return 3; }
                line(ready);
            }
            return dest.refreshReason.empty() ? 0 : 3;
        }
        if(cmd==L"--open"||cmd==L"--url"||cmd==L"--existing"||cmd==L"--refresh") {
            Options options;
            options.allowStart=cmd!=L"--existing";
            options.refreshOnly=cmd==L"--refresh";
            return openLink(Link::parse(args[1]),Settings::load(),interactive,options);
        }
    }
    throw Error(L"Неизвестная команда или неверное число аргументов. Выполните Cfg1cURL.exe --help.");
}
}
}

int WINAPI wWinMain(HINSTANCE,HINSTANCE,LPWSTR,int) {
    using namespace cfg;
    int argc=0;
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv || argc<1) return 1;
    Strings args(argv+1,argv+argc);
    LocalFree(argv);
    Str cmd=args.empty()?L"":args[0];
    bool interactive=args.empty()||cmd==L"--codex"||cmd==L"--url";
    if(!interactive && !GetStdHandle(STD_OUTPUT_HANDLE) && !GetStdHandle(STD_ERROR_HANDLE))
        AttachConsole(ATTACH_PARENT_PROCESS);
    try {
        std::optional<Source> source;
        Str initial;
        if(cmd==L"--codex" && args.size()==2) {
            source=captureSource();
            initial=L"активный PID "+std::to_wstring(source->pid)+L", с создания процесса "+ageAtEntry()+L" мс";
        }
        HRESULT hr=OleInitialize(nullptr);
        if(FAILED(hr)) throw Error(winError(hr));
        struct Guard { ~Guard(){ OleUninitialize(); } } guard;
        return run(args,cmd,interactive,source,initial);
    } catch (const Cancelled& e) {
        if(!interactive) line(message(e),true);
        return 2;
    } catch (const std::exception& e) {
        if(agentCommand(cmd)) line(wide(agentError(message(e))));
        else if(interactive) warn(message(e));
        else line(message(e),true);
        return 1;
    }
}
