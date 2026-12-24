#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "lang.h"
#include "sessions.h"
#include "text.h"
#include "tui.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace fs = std::filesystem;

static std::string title(const Session& s) {
    return s.title.empty() ? tr("(без названия)", "(untitled)") : oneLine(s.title, 80);
}

static int cmdList(const fs::path& claude) {
    const auto sessions = loadSessions(claude);
    const auto active = activeSessions(claude);
    double total = 0;
    for (const auto& s : sessions) {
        char cost[32] = "-";
        if (s.usage) {
            std::snprintf(cost, sizeof cost, "$%.2f", s.usage->cost);
            total += s.usage->cost;
        }
        std::cout << (active.contains(s.id) ? "* " : "  ") << s.id << "  " << padLeft(cost, 9)
                  << "  " << title(s) << '\n';
    }
    char sum[32];
    std::snprintf(sum, sizeof sum, "$%.2f", total);
    std::cout << tr("Всего: ", "Total: ") << sessions.size() << ", " << sum
              << tr(" (* открыта сейчас)\n", " (* open now)\n");
    return 0;
}

static int cmdDelete(const fs::path& claude, const std::string& id, bool yes, bool history) {
    if (!isSessionId(id)) {
        std::cerr << tr("Неверный id сессии: ", "Invalid session id: ") << id << '\n';
        return 2;
    }

    const auto sessions = loadSessions(claude);
    const Session* found = nullptr;
    for (const auto& s : sessions)
        if (s.id == id) {
            if (found) {
                std::cerr << tr("Сессия найдена в нескольких проектах, не удаляю.\n",
                                "The session exists in several projects, not deleting.\n");
                return 1;
            }
            found = &s;
        }
    if (!found) {
        std::cerr << tr("Сессия не найдена: ", "Session not found: ") << id << '\n';
        return 1;
    }

    const auto refuseIfActive = [&] {
        const auto active = activeSessions(claude);
        if (active.contains(id)) {
            std::cerr << tr("Сессия сейчас открыта, не удаляю.\n",
                            "The session is open now, not deleting.\n");
            return true;
        }
        if (history && !active.empty()) {
            std::cerr << tr("Для --history закройте все окна Claude Code.\n",
                            "Close every Claude Code window to use --history.\n");
            return true;
        }
        return false;
    };
    if (refuseIfActive()) return 1;

    std::cout << title(*found)
              << tr("\nБудет удалено безвозвратно:\n", "\nWill be deleted permanently:\n");
    for (const auto& p : sessionPaths(claude, found->file)) {
        const auto u8 = p.u8string();
        std::cout << "  " << std::string(u8.begin(), u8.end()) << '\n';
    }
    if (history) std::cout << tr("  запросы этой сессии в history.jsonl\n",
                               "  prompts of this session in history.jsonl\n");

    if (!yes) {
        std::cout << tr("Удалить? [y/N] ", "Delete? [y/N] ") << std::flush;
        std::string answer;
        std::getline(std::cin, answer);
        if (answer != "y" && answer != "Y") {
            std::cout << tr("Отменено.\n", "Cancelled.\n");
            return 1;
        }
        if (refuseIfActive()) return 1;
    }

    if (history)
        std::cout << tr("Строк убрано из history.jsonl: ", "Lines removed from history.jsonl: ")
                  << purgeHistory(claude, id) << '\n';
    deleteSession(claude, found->file);
    std::cout << tr("Удалено.\n", "Deleted.\n");
    return 0;
}

static int usage() {
    std::cerr << tr(
        "Использование:\n"
        "  claude-cleaner                                  интерактивный режим\n"
        "  claude-cleaner list\n"
        "  claude-cleaner delete <id> [--history] [--yes]\n"
        "  claude-cleaner lang ru|en\n\n"
        "  --history  убрать запросы сессии из history.jsonl\n"
        "  --yes      не спрашивать подтверждение\n",
        "Usage:\n"
        "  claude-cleaner                                  interactive mode\n"
        "  claude-cleaner list\n"
        "  claude-cleaner delete <id> [--history] [--yes]\n"
        "  claude-cleaner lang ru|en\n\n"
        "  --history  remove the session's prompts from history.jsonl\n"
        "  --yes      do not ask for confirmation\n");
    return 2;
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    loadLang();
    try {
        const std::vector<std::string> args(argv + 1, argv + argc);
        if (args.empty()) return isInteractive() ? runTui(claudeDir()) : usage();
        if (args.size() == 1 && args[0] == "list") return cmdList(claudeDir());
        if (args.size() == 2 && args[0] == "lang" && (args[1] == "ru" || args[1] == "en")) {
            if (setLang(args[1] == "en" ? Lang::En : Lang::Ru)) return 0;
            std::cerr << tr("Не удалось сохранить язык.\n", "Cannot save the language.\n");
            return 1;
        }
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
        std::cerr << tr("Ошибка: ", "Error: ") << e.what() << '\n';
        return 1;
    }
}
