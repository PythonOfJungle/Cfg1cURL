#pragma once
#include "cfg.hpp"

namespace cfg {
struct Request {
    Str path;
    std::optional<int> line;
    int column = 1;
    static Request parse(const Str& json);
    std::optional<Link> link(const Settings& settings, const std::function<Str(const Strings&)>& chooser = {}) const;
};
bool isModule(const Str& path);
bool agentCommand(const Str& command);
std::string agentError(const Str& reason);
std::string agentBases(const Bases& bases);
std::string agent(const Strings& args, const fs::path& settingsPath = {}, const Str& config = {}, const Str& exe = {});
void appendLog(const fs::path& path, const Str& text, const fs::path& settings);
void clearLogs(const fs::path& path);
}
