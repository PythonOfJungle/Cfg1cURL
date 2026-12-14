#pragma once
#include "cfg.hpp"

namespace cfg::files {
[[noreturn]] void restoreConflict(const fs::path& path, const fs::path& backup, const Bytes& after);
[[noreturn]] void replacementFailed(const fs::path& path, const fs::path& backup, DWORD cause);
}
