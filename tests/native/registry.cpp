#include "test.hpp"

namespace cfg {
// Test the key editing implementation without a shell notification or real associations.
void setProtocolKeys(bool enable);

namespace {
struct Key {
    HKEY value{};
    explicit Key(HKEY parent, const Str& child, bool unique=false) {
        DWORD mode=0;
        check(RegCreateKeyExW(parent,child.c_str(),0,nullptr,REG_OPTION_NON_VOLATILE,KEY_ALL_ACCESS,
                              nullptr,&value,&mode)==ERROR_SUCCESS);
        check(!unique || mode==REG_CREATED_NEW_KEY);
    }
    Key(const Key&)=delete;
    ~Key() { RegCloseKey(value); }
};
struct Override {
    HKEY root;
    Override(HKEY root, Key& key):root(root) { check(RegOverridePredefKey(root,key.value)==ERROR_SUCCESS); }
    Override(const Override&)=delete;
    ~Override() { RegOverridePredefKey(root,nullptr); }
};
}
void registryTests() {
    GUID id{};
    wchar_t text[40]{};
    check(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id,text,40));
    Str name=L"Software\\Cfg1cURL-tests-"s+text;
    Key sandbox(HKEY_CURRENT_USER,name,true);
    struct Cleanup {
        Str name;
        ~Cleanup(){ RegDeleteTreeW(HKEY_CURRENT_USER,name.c_str()); }
    } cleanup{name};
    Key user(sandbox.value,L"user"),machine(sandbox.value,L"machine");
    Key classes(user.value,LR"(Software\Classes)");
    Override cu(HKEY_CURRENT_USER,user),lm(HKEY_LOCAL_MACHINE,machine),cr(HKEY_CLASSES_ROOT,classes);
    check(inspectProtocol()==Registration::Free);
    setProtocolKeys(true);
    check(inspectProtocol()==Registration::Portable);
    reject([]{setProtocolKeys(true);});
    {
        Key key(classes.value,L"cfg1c");
        constexpr wchar_t setup[]=L"Cfg1cURL Setup";
        check(RegSetValueExW(key.value,L"InstalledBy",0,REG_SZ,reinterpret_cast<const BYTE*>(setup),sizeof(setup))==ERROR_SUCCESS);
        check(inspectProtocol()==Registration::User);
        reject([]{setProtocolKeys(false);});
        check(RegDeleteValueW(key.value,L"InstalledBy")==ERROR_SUCCESS);
        Key other(key.value,L"foreign");
        check(inspectProtocol()==Registration::Occupied);
        reject([]{setProtocolKeys(false);});
        check(RegDeleteKeyW(key.value,L"foreign")==ERROR_SUCCESS);
    }
    setProtocolKeys(false);
    check(inspectProtocol()==Registration::Free);
}
}
