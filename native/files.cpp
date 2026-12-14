#include "file_internal.hpp"
#include <objbase.h>
#include <sddl.h>

namespace cfg {
namespace {
struct File {
    HANDLE handle;
    explicit File(HANDLE h):handle(h) {}
    File(const File&)=delete;
    ~File(){ close(); }
    void close() {
        if (handle && handle!=INVALID_HANDLE_VALUE) CloseHandle(handle);
        handle=nullptr;
    }
};
Str mutexName() {
    HANDLE token;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token)) throw Error(winError());
    File close(token);
    DWORD size=0;
    GetTokenInformation(token,TokenUser,nullptr,0,&size);
    std::vector<BYTE> data(size);
    if(!GetTokenInformation(token,TokenUser,data.data(),size,&size)) throw Error(winError());
    LPWSTR sid=nullptr;
    if(!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid,&sid)) throw Error(winError());
    Str name=L"Global\\Cfg1cURL.UserConfiguration."s+sid;
    LocalFree(sid);
    return name;
}
void checkRegular(HANDLE h,const fs::path& path) {
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(h,&info)) throw Error(winError());
    if(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))
        throw Error(L"Ожидался обычный файл "+path.filename().wstring()+L".");
}
Bytes snapshot(const fs::path& path) {
    File file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
        OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
    if(file.handle==INVALID_HANDLE_VALUE) {
        auto err=GetLastError();
        if(err==ERROR_FILE_NOT_FOUND || err==ERROR_PATH_NOT_FOUND) return {};
        throw Error(winError(err));
    }
    checkRegular(file.handle,path);
    LARGE_INTEGER size{};
    if(!GetFileSizeEx(file.handle,&size)) throw Error(winError());
    if(size.QuadPart>INT_MAX) throw Error(L"Файл слишком большой.");
    std::string bytes(size_t(size.QuadPart),'\0');
    DWORD n=0;
    if(!ReadFile(file.handle,bytes.data(),DWORD(bytes.size()),&n,nullptr) || n!=bytes.size())
        throw Error(L"Не удалось прочитать "+path.filename().wstring());
    return bytes;
}
fs::path scratch(const fs::path& dir) {
    GUID guid{};
    if(FAILED(CoCreateGuid(&guid))) throw Error(L"Ошибка создания временного файла.");
    wchar_t id[40]{};
    StringFromGUID2(guid,id,40);
    return fileApiPath(dir/(Str(id)+L".tmp"));
}
[[noreturn]] void conflict(const fs::path& path) {
    throw Error(L"Файл "+path.filename().wstring()+L" изменился. Откройте настройки заново.");
}
fs::path logFile() { return fileApiPath(fs::path(dataFolder())/L"Cfg1cURL.log"); }
}
[[noreturn]] void files::replacementFailed(const fs::path& path,const fs::path& backup,DWORD cause) {
    if(cause==ERROR_UNABLE_TO_MOVE_REPLACEMENT_2 && !MoveFileW(backup.c_str(),path.c_str()))
        throw Error(L"Не удалось восстановить "+path.filename().wstring()+L". Исходный файл сохранён в "+backup.wstring());
    throw Error(winError(cause));
}
[[noreturn]] void files::restoreConflict(const fs::path& path,const fs::path& backup,const Bytes& after) {
    auto current=snapshot(path);
    if(!current && MoveFileW(backup.c_str(),path.c_str())) conflict(path);
    if(current && current==after) {
        auto replaced=scratch(path.parent_path());
        if(ReplaceFileW(path.c_str(),backup.c_str(),replaced.c_str(),0,nullptr,nullptr)) {
            if(snapshot(replaced)!=after)
                throw Error(L"Повторный конфликт записи. Другая версия сохранена в "+replaced.wstring());
            DeleteFileW(replaced.c_str());
            conflict(path);
        }
        auto cause=GetLastError();
        if(cause==ERROR_UNABLE_TO_MOVE_REPLACEMENT_2) replacementFailed(path,replaced,cause);
    }
    throw Error(L"Конфликт записи. Другая версия сохранена в "+backup.wstring());
}

void serialized(const std::function<void()>& action) {
    static const Str name=mutexName();
    File mutex(CreateMutexW(nullptr,FALSE,name.c_str()));
    if(!mutex.handle) throw Error(winError());
    auto status=WaitForSingleObject(mutex.handle,5000);
    if(status!=WAIT_OBJECT_0 && status!=WAIT_ABANDONED)
        throw Error(L"Настройки заняты другим экземпляром Cfg1cURL. Повторите операцию.");
    struct Guard { HANDLE h; ~Guard(){ ReleaseMutex(h); } } guard{mutex.handle};
    action();
}
Bytes readLocal(const fs::path& path) {
    Bytes result;
    serialized([&]{ result=snapshot(fileApiPath(path)); });
    return result;
}
void writeLocal(const fs::path& input,const Bytes& before,const Bytes& after) {
    const auto path=fileApiPath(input);
    serialized([&]{
        if(snapshot(path)!=before) conflict(path);
        if(before==after) return;
        auto dir=path.parent_path();
        auto temp=scratch(dir);
        struct Pending {
            fs::path path;
            bool owned=false;
            ~Pending(){ if(owned) DeleteFileW(path.c_str()); }
        } pending{temp};
        if(after) {
            if(!dir.empty()) fs::create_directories(dir);
            File out(CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
            if(out.handle==INVALID_HANDLE_VALUE) throw Error(winError());
            pending.owned=true;
            DWORD n=0;
            if(after->size()>INT_MAX || !WriteFile(out.handle,after->data(),DWORD(after->size()),&n,nullptr)
                    || n!=after->size() || !FlushFileBuffers(out.handle))
                throw Error(L"Не удалось сохранить "+path.filename().wstring());
        }
        if(!before) {
            if(!MoveFileW(temp.c_str(),path.c_str())) throw Error(winError());
            pending.owned=false;
            return;
        }
        // Keep competing writers out while checking the actual file displaced by our rename.
        File lock(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
            OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(lock.handle==INVALID_HANDLE_VALUE) throw Error(winError());
        checkRegular(lock.handle,path);
        if(snapshot(path)!=before) conflict(path);
        auto backup=scratch(dir);
        BOOL ok=after ? ReplaceFileW(path.c_str(),temp.c_str(),backup.c_str(),0,nullptr,nullptr)
                      : MoveFileW(path.c_str(),backup.c_str());
        if(!ok) files::replacementFailed(path,backup,GetLastError());
        pending.owned=false;
        // Keep the original open through verification. If the displaced file
        // cannot be validated, roll back just as for a mismatching snapshot.
        bool confirmed=false;
        try { confirmed=snapshot(backup)==before; } catch(const Error&) {}
        lock.close();
        if(!confirmed) files::restoreConflict(path,backup,after);
        // The commit succeeded. A locked backup must not roll back only the Codex skill.
        if(!DeleteFileW(backup.c_str())) log(L"Не удалось удалить резервную копию "+backup.wstring());
    });
}
void appendLog(const fs::path& path, const Str& text, const fs::path& settings) {
    serialized([&]{
        if(!Settings::load(settings).loggingEnabled) return;
        fs::create_directories(path.parent_path());
        if(fs::exists(path) && fs::file_size(path)>512*1024 &&
           !MoveFileExW(path.c_str(),(path.wstring()+L".old").c_str(),MOVEFILE_REPLACE_EXISTING))
            throw Error(winError());
        File file(CreateFileW(path.c_str(),FILE_APPEND_DATA|FILE_READ_ATTRIBUTES,FILE_SHARE_READ,nullptr,
            OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        if(file.handle==INVALID_HANDLE_VALUE) throw Error(winError());
        checkRegular(file.handle,path);
        SYSTEMTIME tm{};
        GetLocalTime(&tm);
        wchar_t prefix[50]{};
        swprintf(prefix,50,L"%04u-%02u-%02u %02u:%02u:%02u.%03u  ",tm.wYear,tm.wMonth,tm.wDay,
                 tm.wHour,tm.wMinute,tm.wSecond,tm.wMilliseconds);
        Str line(prefix);
        for(wchar_t c:text)
            line+=(c==L'\r'||c==L'\n'||c==0x85||c==0x2028||c==0x2029) ? L' ':c;
        auto bytes=utf8(line+L"\r\n");
        DWORD n=0;
        if(!WriteFile(file.handle,bytes.data(),DWORD(bytes.size()),&n,nullptr) || n!=bytes.size()) throw Error(winError());
    });
}
void log(const Str& text) noexcept {
    try { appendLog(logFile(),text,{}); } catch(...) {}
}
Str readLog() { return decode(readLocal(logFile()).value_or("")); }
void clearLogs(const fs::path& path) {
    serialized([&]{
        for(auto& p:{path.wstring()+L".old",path.wstring()}) {
            if(!DeleteFileW(p.c_str())) {
                DWORD err=GetLastError();
                if(err!=ERROR_FILE_NOT_FOUND && err!=ERROR_PATH_NOT_FOUND) throw Error(winError(err));
            }
        }
    });
}
void clearLog() { clearLogs(logFile()); }
}
