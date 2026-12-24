#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

struct ModelUsage {
    std::string model;
    std::uint64_t input = 0, output = 0, cacheRead = 0, cacheWrite = 0;
    double cost = 0;
};

struct Usage {
    double cost = 0;
    bool complete = true;
    std::int64_t startMs = 0;
    std::int64_t durationMs = 0, apiMs = 0;
    std::int64_t linesAdded = 0, linesRemoved = 0;
    std::vector<ModelUsage> models;
};

struct Session {
    std::filesystem::path file;
    std::string id;
    std::string title;
    std::string cwd;
    std::uintmax_t size = 0;
    std::filesystem::file_time_type time;
    std::optional<Usage> usage;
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
void deleteProject(const std::filesystem::path& claude, const std::filesystem::path& folder);
size_t memoryFileCount(const std::filesystem::path& folder);

size_t purgeHistory(const std::filesystem::path& claude, const std::string& id);
