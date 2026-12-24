#include "lang.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

static Lang current = Lang::Ru;

static fs::path configFile() {
    const wchar_t* dir = _wgetenv(L"APPDATA");
    return dir && *dir ? fs::path(dir) / "claude-cleaner" / "lang.txt" : fs::path{};
}

Lang lang() { return current; }

void loadLang() {
    std::ifstream in(configFile());
    std::string s;
    if (in >> s) current = s == "en" ? Lang::En : Lang::Ru;
}

bool setLang(Lang value) {
    current = value;
    const fs::path file = configFile();
    if (file.empty()) return false;
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::trunc);
    out << (value == Lang::En ? "en" : "ru") << '\n';
    out.close();
    return static_cast<bool>(out);
}
