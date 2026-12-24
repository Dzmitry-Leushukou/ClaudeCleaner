#include "lang.h"

#include <filesystem>
#include <fstream>
#include <string>

#include "platform.h"

namespace fs = std::filesystem;

static Lang current = Lang::En;

static fs::path configFile() {
    const fs::path dir = configDir();
    return dir.empty() ? dir : dir / "claude-cleaner" / "lang.txt";
}

Lang lang() { return current; }

void loadLang() {
    std::ifstream in(configFile());
    std::string s;
    if (in >> s) current = s == "ru" ? Lang::Ru : Lang::En;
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
