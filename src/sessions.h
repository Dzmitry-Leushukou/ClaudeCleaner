#pragma once
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

struct Session {
    std::filesystem::path file;
    std::string id;
    std::string title;
    std::string cwd;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type time;
};

struct Message {
    enum class Role { User, Claude, Tool, Note };
    Role role;
    std::string time;
    std::string text;
};

std::filesystem::path claudeDir();
bool isSessionId(std::string_view id);

std::vector<Session> loadSessions(const std::filesystem::path& claude);

std::vector<Message> loadChat(const std::filesystem::path& file);

std::set<std::string> activeSessions(const std::filesystem::path& claude);

std::vector<std::filesystem::path> sessionPaths(const std::filesystem::path& claude,
                                                const std::filesystem::path& jsonl);

void deleteSession(const std::filesystem::path& claude, const std::filesystem::path& jsonl);

size_t purgeHistory(const std::filesystem::path& claude, const std::string& id);
