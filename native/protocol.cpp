#include "cfg.hpp"
#include <shlobj.h>

namespace cfg {
namespace {
constexpr auto Scheme = L"cfg1c";
constexpr auto Classes = LR"(Software\Classes)";
constexpr auto KeyPath = LR"(Software\Classes\cfg1c)";
constexpr auto Choice = LR"(Software\Microsoft\Windows\Shell\Associations\UrlAssociations\cfg1c\UserChoice)";
constexpr auto Title = L"URL:Cfg1cURL";
constexpr auto Verb = LR"(shell\open\command)";

Str command() {
    return L"\"" + exePath() + L"\" --url \"%1\"";
}

void checkRegistry(LSTATUS status) {
    if (status != ERROR_SUCCESS) throw Error(winError(status));
}

struct CloseKey {
    void operator()(HKEY key) const noexcept { RegCloseKey(key); }
};
using Key = std::unique_ptr<std::remove_pointer_t<HKEY>, CloseKey>;

Key openKey(HKEY parent, const wchar_t* name, REGSAM access = KEY_READ) {
    HKEY key = nullptr;
    auto status = RegOpenKeyExW(parent, name, 0, access, &key);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) return {};
    checkRegistry(status);
    return Key(key);
}

Key createKey(HKEY parent, const wchar_t* name, bool exclusive = false) {
    HKEY handle = nullptr;
    DWORD disposition = 0;
    checkRegistry(RegCreateKeyExW(parent, name, 0, nullptr, 0, KEY_READ | KEY_WRITE | DELETE,
                                  nullptr, &handle, &disposition));
    Key key(handle);
    if (exclusive && disposition != REG_CREATED_NEW_KEY) throw Error(L"Временный ключ уже занят.");
    return key;
}

void setValue(HKEY key, const wchar_t* name, const Str& value) {
    checkRegistry(RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                                 static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))));
}

bool matches(HKEY key, const wchar_t* name, const Str& expected) {
    // Read the raw type. Expanding REG_EXPAND_SZ could misidentify another handler as ours.
    Str value(expected.size() + 1, L'\0');
    DWORD type = 0;
    DWORD size = static_cast<DWORD>(value.size() * sizeof(wchar_t));
    auto status = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(value.data()), &size);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_MORE_DATA) return false;
    checkRegistry(status);
    if (type != REG_SZ || size % sizeof(wchar_t)) return false;
    value.resize(size / sizeof(wchar_t));
    if (!value.empty() && value.back() == L'\0') value.pop_back();
    return ieq(value, expected);
}

bool shape(HKEY key, DWORD children, DWORD values) {
    if (!key) return false;
    DWORD subkeys = 0, count = 0;
    checkRegistry(RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr,
                                   &count, nullptr, nullptr, nullptr, nullptr));
    return subkeys == children && count == values;
}

bool ours(HKEY root, bool managed = false) {
    if (!shape(root, 1, managed ? 3 : 2) ||
        (managed && !matches(root, L"InstalledBy", L"Cfg1cURL Setup")) ||
        !matches(root, L"", Title) || !matches(root, L"URL Protocol", L"")) return false;
    auto shell = openKey(root, L"shell");
    if (!shape(shell.get(), 1, 0)) return false;
    auto open = openKey(shell.get(), L"open");
    if (!shape(open.get(), 1, 0)) return false;
    auto verb = openKey(open.get(), L"command");
    return shape(verb.get(), 0, 1) && matches(verb.get(), L"", command());
}

Str temporaryName() {
    GUID id{};
    wchar_t text[39]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, text, 39))
        throw Error(L"Не удалось создать имя временного ключа.");
    return L"Cfg1cURL."s + text;
}

void install() {
    const auto exe = exePath();
    if (exe.empty() || exe.find(L'%') != Str::npos)
        throw Error(L"Для регистрации запустите Cfg1cURL.exe из каталога без символа % в пути.");
    if (inspectProtocol() != Registration::Free) throw Error(L"Протокол cfg1c:// уже зарегистрирован.");
    auto classes = createKey(HKEY_CURRENT_USER, Classes);
    auto temp = temporaryName();
    auto root = createKey(classes.get(), temp.c_str(), true);
    try {
        setValue(root.get(), L"", Title);
        setValue(root.get(), L"URL Protocol", L"");
        setValue(createKey(root.get(), Verb).get(), L"", command());
        root.reset();
        checkRegistry(RegRenameKey(classes.get(), temp.c_str(), Scheme));
    } catch (...) {
        root.reset();
        RegDeleteTreeW(classes.get(), temp.c_str());
        throw;
    }
}

void uninstall() {
    if (inspectProtocol() != Registration::Portable)
        throw Error(L"Команда --unregister снимает только ручную регистрацию этой копии. "
                    L"Для установленной программы используйте удаление в Windows.");
    auto classes = openKey(HKEY_CURRENT_USER, Classes, KEY_READ | KEY_WRITE | DELETE);
    if (!classes) throw Error(L"Нет доступа к регистрации протокола.");
    auto temp = temporaryName();
    checkRegistry(RegRenameKey(classes.get(), Scheme, temp.c_str()));
    try {
        // Verify the exact tree displaced by the rename before deleting it.
        if (!ours(openKey(classes.get(), temp.c_str()).get()))
            throw Error(L"Обработчик изменился. Удаление отменено.");
    } catch (...) {
        checkRegistry(RegRenameKey(classes.get(), temp.c_str(), Scheme));
        throw;
    }
    checkRegistry(RegDeleteTreeW(classes.get(), temp.c_str()));
}
}

Registration inspectProtocol() {
    if (openKey(HKEY_CURRENT_USER, Choice)) return Registration::Occupied;
    auto local = openKey(HKEY_CURRENT_USER, KeyPath);
    auto machine = openKey(HKEY_LOCAL_MACHINE, KeyPath);
    auto effective = openKey(HKEY_CLASSES_ROOT, Scheme);
    if (!local && !machine && !effective) return Registration::Free;
    HKEY source = local ? local.get() : machine.get();
    if (!source || !effective || !matches(effective.get(), L"", Title) ||
        !matches(effective.get(), L"URL Protocol", L"")) return Registration::Occupied;
    auto verb = openKey(effective.get(), Verb);
    if (!verb || !matches(verb.get(), L"", command())) return Registration::Occupied;
    if (ours(source, true)) return local ? Registration::User : Registration::Machine;
    return ours(local.get()) ? Registration::Portable : Registration::Occupied;
}

void setProtocolKeys(bool enable) {
    if (enable) install();
    else uninstall();
}

void changeProtocol(bool enable) {
    setProtocolKeys(enable);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
}
