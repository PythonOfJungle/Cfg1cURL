#pragma once
#include "cfg.hpp"
#include <source_location>
#include <fstream>
#include <objbase.h>

namespace cfg {
inline void check(bool result, std::source_location where = std::source_location::current()) {
    if (!result) throw std::runtime_error(std::string(where.file_name()) + ":" + std::to_string(where.line()) + ": test failed");
}
template<class F> void reject(F action, std::source_location where = std::source_location::current()) {
    try { action(); } catch(const std::exception&) { return; }
    check(false, where);
}
struct TempDir {
    fs::path path;
    TempDir() {
        GUID guid{};
        if (FAILED(CoCreateGuid(&guid))) throw Error(L"GUID creation failed");
        wchar_t id[40]{};
        StringFromGUID2(guid, id, 40);
        path = fs::temp_directory_path() / (L"Cfg1cURL-test-"s + id);
        check(fs::create_directory(path));
    }
    TempDir(const TempDir&)=delete;
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};
void navigationTests();
void integrationTests();
void uiTests();
}
