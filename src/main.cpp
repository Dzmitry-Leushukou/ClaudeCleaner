#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "sessions.h"
#include "text.h"
#include "tui.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace fs = std::filesystem;

static int cmdList(const fs::path& claude) {
    const auto sessions = loadSessions(claude);
    const auto active = activeSessions(claude);
    for (const auto& s : sessions)
        std::cout << (active.contains(s.id) ? "* " : "  ") << s.id << "  "
                  << oneLine(s.title, 80) << '\n';
    std::cout << "Всего: " << sessions.size() << " (* открыта сейчас)\n";
    return 0;
}

static int cmdDelete(const fs::path& claude, const std::string& id, bool yes, bool history) {
    if (!isSessionId(id)) {
        std::cerr << "Неверный id сессии: " << id << '\n';
        return 2;
    }

    const auto sessions = loadSessions(claude);
    const Session* found = nullptr;
    for (const auto& s : sessions)
        if (s.id == id) {
            if (found) {
                std::cerr << "Сессия найдена в нескольких проектах, не удаляю.\n";
                return 1;
            }
            found = &s;
        }
    if (!found) {
        std::cerr << "Сессия не найдена: " << id << '\n';
        return 1;
    }

    const auto refuseIfActive = [&] {
        const auto active = activeSessions(claude);
        if (active.contains(id)) {
            std::cerr << "Сессия сейчас открыта, не удаляю.\n";
            return true;
        }
        if (history && !active.empty()) {
            std::cerr << "Для --history закройте все окна Claude Code.\n";
            return true;
        }
        return false;
    };
    if (refuseIfActive()) return 1;

    std::cout << oneLine(found->title, 80) << "\nБудет удалено безвозвратно:\n";
    for (const auto& p : sessionPaths(claude, found->file)) {
        const auto u8 = p.u8string();
        std::cout << "  " << std::string(u8.begin(), u8.end()) << '\n';
    }
    if (history) std::cout << "  запросы этой сессии в history.jsonl\n";

    if (!yes) {
        std::cout << "Удалить? [y/N] " << std::flush;
        std::string answer;
        std::getline(std::cin, answer);
        if (answer != "y" && answer != "Y") {
            std::cout << "Отменено.\n";
            return 1;
        }
        if (refuseIfActive()) return 1;
    }

    if (history)
        std::cout << "Строк убрано из history.jsonl: " << purgeHistory(claude, id) << '\n';
    deleteSession(claude, found->file);
    std::cout << "Удалено.\n";
    return 0;
}

static int usage() {
    std::cerr << "Использование:\n"
                 "  claude-cleaner                                  интерактивный режим\n"
                 "  claude-cleaner list\n"
                 "  claude-cleaner delete <id> [--history] [--yes]\n\n"
                 "  --history  убрать запросы сессии из history.jsonl\n"
                 "  --yes      не спрашивать подтверждение\n";
    return 2;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    try {
        const std::vector<std::string> args(argv + 1, argv + argc);
        if (args.empty()) return isInteractive() ? runTui(claudeDir()) : usage();
        if (args.size() == 1 && args[0] == "list") return cmdList(claudeDir());
        if (args.size() >= 2 && args[0] == "delete") {
            bool yes = false, history = false;
            for (size_t i = 2; i < args.size(); ++i) {
                if (args[i] == "--yes") yes = true;
                else if (args[i] == "--history") history = true;
                else return usage();
            }
            return cmdDelete(claudeDir(), args[1], yes, history);
        }
        return usage();
    } catch (const std::exception& e) {
        std::cerr << "Ошибка: " << e.what() << '\n';
        return 1;
    }
}
