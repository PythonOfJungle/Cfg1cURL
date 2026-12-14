#include "test.hpp"
#include "nav_internal.hpp"
#include <iostream>

namespace cfg {
namespace {
using nav::Handle;
struct Channel {
    Handle input,output;
    Channel() {
        SECURITY_ATTRIBUTES sec{sizeof(sec),nullptr,TRUE};
        if(!CreatePipe(&input.value,&output.value,&sec,0) ||
           !SetHandleInformation(input.value,HANDLE_FLAG_INHERIT,0))
            throw Error(winError());
    }
    void closeWriter() { CloseHandle(std::exchange(output.value,nullptr)); }
    std::string readToEnd(HANDLE child) {
        std::string result;
        nav::Deadline limit(35);
        bool ended=false;
        for(;;) {
            limit.check();
            if (!ended && WaitForSingleObject(child,0)==WAIT_OBJECT_0) {
                ended=true;
                limit.reset(2);
            }
            DWORD available=0;
            if(!PeekNamedPipe(input.value,nullptr,0,nullptr,&available,nullptr)) {
                if(GetLastError()==ERROR_BROKEN_PIPE) return result;
                throw Error(winError());
            }
            if(!available) { Sleep(10); continue; }
            char bytes[4096];
            DWORD n=0;
            if(!ReadFile(input.value,bytes,std::min<DWORD>(sizeof bytes,available),&n,nullptr)) throw Error(winError());
            result.append(bytes,n);
        }
    }
};
void invoke(const Str& exe,const Str& mode,const Str& url,DWORD expected) {
    Channel out,err,extra;
    STARTUPINFOW start{};
    start.cb=sizeof(start);
    start.dwFlags=STARTF_USESTDHANDLES;
    start.hStdOutput=out.output.value;
    start.hStdError=err.output.value;
    PROCESS_INFORMATION process{};
    auto cmd=nav::quoteArg(exe)+L" "+mode+L" "+nav::quoteArg(url);
    if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,0,nullptr,nullptr,&start,&process))
        throw Error(winError());
    Handle app(process.hProcess),thread(process.hThread);
    out.closeWriter(); err.closeWriter(); extra.closeWriter();
    auto consume=[&](Channel& channel) {
        return std::async(std::launch::async,[&]{return channel.readToEnd(app.value);});
    };
    auto stdoutReader=consume(out),stderrReader=consume(err),pipeReader=consume(extra);
    check(WaitForSingleObject(app.value,30000)==WAIT_OBJECT_0);
    DWORD code=0;
    check(GetExitCodeProcess(app.value,&code));
    auto output=stdoutReader.get(),error=stderrReader.get();
    check(pipeReader.get().empty());
    std::cout<<utf8(mode)<<" ["<<code<<"] "<<output<<error<<std::flush;
    check(code==expected && !(expected?error:output).empty());
}
}
void labTests() {
    auto exe=fs::absolute("dist/Cfg1cURL.exe");
    auto address=Address::fromFile(fs::absolute("lab/base").wstring());
    check(fs::is_regular_file(exe) && fs::is_regular_file(fs::path(address.name)/L"1Cv8.1CD"));
    auto pid=[&]{return nav::findDesigner(address,readBases(),nav::Deadline(30));};
    if(pid()) throw Error(L"Для проверки автозапуска закройте только файловый стенд lab/base.");
    Str url=address.key()+L"?module=ПереходБ&line=8&column=5";
    Str uuid=L"ec3cebe3-1470-4b1a-b32e-bab68c286afd";
    invoke(exe.native(),L"--existing",url+L"&uuid="+uuid,1);
    check(!pid());
    {
        TempDir temp;
        nav::Cache deep(address,temp.path/Str(148,L'x'));
        nav::Deadline limit(30);
        auto lease=deep.acquire(limit);
        check(deep.index.native().size()>MAX_PATH);
        auto target=deep.refresh(L"ПереходБ", L"Стенд занят.", readBases(), Settings::load().platformPath, limit);
        check(target && target->objectId==uuid && fs::is_regular_file(deep.index));
        fs::remove_all(fileApiPath(deep.folder));
    }
    invoke(exe.native(),L"--refresh",url+L"&uuid="+uuid,0);
    check(!pid());
    nav::Cache cache(address);
    Str reason;
    auto target=cache.lookup(L"ПереходБ",reason);
    check(target && target->objectId==uuid);
    auto saved=fs::last_write_time(cache.index);
    invoke(exe.native(),L"--check",url,0);
    invoke(exe.native(),L"--open",url,0);
    auto started=pid();
    check(started);
    invoke(exe.native(),L"--existing",url,0);
    check(pid()==started && fs::last_write_time(cache.index)==saved);
    std::cout<<"OK  lab, cache refresh, cold launch, redirected streams, cache hit and PID "<<started<<'\n';
}
}
