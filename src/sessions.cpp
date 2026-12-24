#include "sessions.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include "lang.h"
#include "platform.h"
#include "text.h"

namespace fs = std::filesystem;
using nlohmann::json;

static std::string str(const json& r, const char* key) {
    auto it = r.find(key);
    return it != r.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

static bool isTrue(const json& r, const char* key) {
    auto it = r.find(key);
    return it != r.end() && it->is_boolean() && it->get<bool>();
}

static std::string userText(const json& r) {
    auto m = r.find("message");
    if (m == r.end() || !m->is_object()) return {};
    auto c = m->find("content");
    if (c == m->end()) return {};
    if (c->is_string()) return c->get<std::string>();
    if (c->is_array())
        for (const auto& b : *c)
            if (b.is_object() && str(b, "type") == "text") return str(b, "text");
    return {};
}

static bool has(const std::string& line, std::string_view what) {
    return line.find(what) != std::string::npos;
}

template <class T>
static T num(const json& r, const char* key) {
    auto it = r.find(key);
    return it != r.end() && it->is_number() ? it->get<T>() : T{};
}

static Usage readUsage(const json& r) {
    Usage u;
    u.cost = num<double>(r, "totalCostUSD");
    u.complete = !isTrue(r, "hasUnknownModelCost");
    u.startMs = num<std::int64_t>(r, "startTime");
    u.durationMs = num<std::int64_t>(r, "totalDuration");
    u.apiMs = num<std::int64_t>(r, "totalAPIDuration");
    u.linesAdded = num<std::int64_t>(r, "totalLinesAdded");
    u.linesRemoved = num<std::int64_t>(r, "totalLinesRemoved");
    if (auto all = r.find("modelUsage"); all != r.end() && all->is_object())
        for (const auto& [name, m] : all->items()) {
            if (!m.is_object()) continue;
            u.models.push_back({name, num<std::uint64_t>(m, "inputTokens"),
                                num<std::uint64_t>(m, "outputTokens"),
                                num<std::uint64_t>(m, "cacheReadInputTokens"),
                                num<std::uint64_t>(m, "cacheCreationInputTokens"),
                                num<double>(m, "costUSD")});
        }
    std::sort(u.models.begin(), u.models.end(),
              [](const ModelUsage& a, const ModelUsage& b) { return a.cost > b.cost; });
    return u;
}

static void readInfo(Session& s) {
    std::ifstream in(s.file, std::ios::binary);
    std::string line, custom, ai, last, first;

    while (std::getline(in, line)) {
        const bool title = line.starts_with(R"({"type":"custom-title")")
                        || line.starts_with(R"({"type":"ai-title")")
                        || line.starts_with(R"({"type":"last-prompt")");
        const bool cost = line.starts_with(R"({"type":"cost-state")");
        const bool user = !title && first.empty() && has(line, R"("type":"user")");
        const bool cwd = s.cwd.empty() && has(line, R"("cwd":")");
        if (!title && !cost && !user && !cwd) continue;

        const json r = json::parse(line, nullptr, false);
        if (!r.is_object()) continue;
        if (cwd) s.cwd = str(r, "cwd");

        const std::string type = str(r, "type");
        if (type == "cost-state") s.usage = readUsage(r);
        else if (type == "custom-title") custom = str(r, "customTitle");
        else if (type == "ai-title") ai = str(r, "aiTitle");
        else if (type == "last-prompt") {
            if (auto t = str(r, "lastPrompt"); !t.empty()) last = std::move(t);
        }
        else if (user && type == "user" && !isTrue(r, "isMeta")) {
            if (auto t = userText(r); !t.starts_with('<')) first = std::move(t);
        }
    }

    for (auto* t : {&custom, &ai, &last, &first})
        if (!t->empty()) {
            s.title = *t;
            break;
        }
}

fs::path claudeDir() {
    if (const fs::path dir = envPath("CLAUDE_CONFIG_DIR"); !dir.empty()) return dir;
    if (const fs::path home = homeDir(); !home.empty()) return home / ".claude";
    throw std::runtime_error(tr("не найдена домашняя папка", "home folder not found"));
}

bool isSessionId(std::string_view id) {
    if (id.size() != 36) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? id[i] != '-' : !std::isxdigit(static_cast<unsigned char>(id[i])))
            return false;
    }
    return true;
}

std::vector<Session> loadSessions(const fs::path& claude) {
    std::vector<Session> sessions;
    const fs::path root = claude / "projects";
    if (!fs::exists(root)) return sessions;

    for (const auto& dir : fs::directory_iterator(root)) {
        if (!dir.is_directory()) continue;
        for (const auto& e : fs::directory_iterator(dir)) {
            if (!e.is_regular_file() || e.path().extension() != ".jsonl") continue;
            const auto stem = e.path().stem().u8string();
            Session s;
            s.id.assign(stem.begin(), stem.end());
            if (!isSessionId(s.id)) continue;
            s.file = e.path();
            s.size = e.file_size();
            s.time = e.last_write_time();
            readInfo(s);
            sessions.push_back(std::move(s));
        }
    }
    std::sort(sessions.begin(), sessions.end(),
              [](const Session& a, const Session& b) { return a.time > b.time; });
    return sessions;
}

static std::string tagText(const std::string& s, const std::string& tag) {
    const std::string open = "<" + tag + ">";
    const size_t a = s.find(open);
    if (a == s.npos) return {};
    const size_t from = a + open.size();
    const size_t b = s.find("</" + tag + ">", from);
    return b == s.npos ? std::string{} : s.substr(from, b - from);
}

static std::string cleanPrompt(const std::string& s) {
    if (s.starts_with("<command-")) {
        const std::string args = tagText(s, "command-args");
        return tagText(s, "command-name") + (args.empty() ? "" : " " + args);
    }
    if (s.starts_with("<bash-input>")) return "! " + tagText(s, "bash-input");
    for (const char* hidden : {"<task-notification", "<local-command", "<system-reminder",
                               "<bash-stdout", "<bash-stderr"})
        if (s.starts_with(hidden)) return {};
    return s;
}

static std::string toolText(const json& block) {
    std::string text = str(block, "name");
    if (auto in = block.find("input"); in != block.end() && in->is_object())
        for (const char* key : {"description", "file_path", "pattern", "command",
                                "query", "url", "skill"})
            if (auto v = str(*in, key); !v.empty()) return text + ": " + oneLine(v, 150);
    return text;
}

std::vector<Message> loadChat(const fs::path& file) {
    using Role = Message::Role;
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error(tr("не удалось открыть чат", "cannot open the chat"));

    std::vector<Message> chat;
    std::string line;
    while (std::getline(in, line)) {
        const bool user = has(line, R"("type":"user")");
        const bool claude = has(line, R"("type":"assistant")");
        const bool queued = has(line, R"("type":"queued_command")");
        if (!user && !claude && !queued) continue;
        if (user && has(line, R"("type":"tool_result")")) continue;

        const json r = json::parse(line, nullptr, false);
        if (!r.is_object() || isTrue(r, "isMeta") || isTrue(r, "isSidechain")) continue;

        const std::string type = str(r, "type"), time = str(r, "timestamp");
        const auto add = [&](Role role, std::string text) {
            if (!text.empty()) chat.push_back({role, time, std::move(text)});
        };

        const json* content = nullptr;
        if (type == "attachment") {
            auto a = r.find("attachment");
            if (a == r.end() || !a->is_object() || str(*a, "type") != "queued_command") continue;
            if (auto p = a->find("prompt"); p != a->end()) content = &*p;
        } else if (type == "user" || type == "assistant") {
            if (isTrue(r, "isCompactSummary")) {
                add(Role::Note, tr("Здесь контекст был сжат", "Context was compacted here"));
                continue;
            }
            auto m = r.find("message");
            if (m == r.end() || !m->is_object()) continue;
            if (auto c = m->find("content"); c != m->end()) content = &*c;
        }
        if (!content) continue;

        const bool byClaude = type == "assistant";
        const auto addText = [&](const std::string& s) {
            if (byClaude) add(Role::Claude, s);
            else add(Role::User, cleanPrompt(s));
        };
        if (content->is_string()) addText(content->get<std::string>());
        else if (content->is_array())
            for (const auto& b : *content) {
                if (!b.is_object()) continue;
                const std::string kind = str(b, "type");
                if (kind == "text") addText(str(b, "text"));
                else if (kind == "tool_use") add(Role::Tool, toolText(b));
                else if (kind == "image") add(Role::User, tr("[картинка]", "[image]"));
            }
    }
    return chat;
}

std::set<std::string> activeSessions(const fs::path& claude) {
    std::set<std::string> ids;
    const fs::path dir = claude / "sessions";
    if (!fs::exists(dir)) return ids;

    for (const auto& e : fs::directory_iterator(dir)) {
        if (e.path().extension() != ".json") continue;
        const std::string pid = e.path().stem().string();
        if (pid.empty() || pid.size() > 9
            || !std::all_of(pid.begin(), pid.end(),
                            [](unsigned char c) { return std::isdigit(c); }))
            continue;
        if (!processAlive(std::stoul(pid))) continue;

        std::ifstream in(e.path(), std::ios::binary);
        const json r = json::parse(in, nullptr, false);
        const std::string id = r.is_object() ? str(r, "sessionId") : std::string{};
        if (id.empty())
            throw std::runtime_error(tr("не удалось определить сессию процесса ",
                                        "cannot tell the session of process ") + pid);
        ids.insert(id);
    }
    return ids;
}

std::vector<fs::path> sessionPaths(const fs::path& claude, const fs::path& jsonl) {
    const std::string id = jsonl.stem().string();
    if (!isSessionId(id)) throw std::runtime_error(tr("неверный id сессии", "invalid session id"));
    std::vector<fs::path> paths;
    for (const auto& p : {jsonl.parent_path() / id,
                          claude / "file-history" / id,
                          claude / "session-env" / id,
                          jsonl})
        if (fs::exists(p)) paths.push_back(p);
    return paths;
}

static void removeAll(const fs::path& path) {
    std::error_code ec;
    fs::remove_all(path, ec);
    if (ec)
        throw std::runtime_error(tr("ошибка удаления, код ", "delete error, code ")
                                 + std::to_string(ec.value()));
}

void deleteSession(const fs::path& claude, const fs::path& jsonl) {
    const auto paths = sessionPaths(claude, jsonl);
    if (activeSessions(claude).contains(jsonl.stem().string()))
        throw std::runtime_error(tr("чат сейчас открыт", "the chat is open now"));
    for (const auto& p : paths) removeAll(p);
}

void deleteProject(const fs::path& claude, const fs::path& folder) {
    if (folder.parent_path() != claude / "projects" || folder.filename().empty()
        || folder.filename() == "." || folder.filename() == ".."
        || !fs::is_directory(fs::symlink_status(folder)))
        throw std::runtime_error(tr("это не папка проекта", "not a project folder"));

    std::vector<fs::path> chats;
    for (const auto& e : fs::directory_iterator(folder)) {
        const auto stem = e.path().stem().u8string();
        if (e.path().extension() == ".jsonl" && isSessionId(std::string(stem.begin(), stem.end())))
            chats.push_back(e.path());
    }
    const auto active = activeSessions(claude);
    for (const auto& c : chats)
        if (active.contains(c.stem().string()))
            throw std::runtime_error(tr("в проекте есть открытый чат",
                                        "a chat of this project is open"));
    for (const auto& c : chats) deleteSession(claude, c);
    removeAll(folder);
}

size_t memoryFileCount(const fs::path& folder) {
    size_t count = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder / "memory", ec), end; !ec && it != end;
         it.increment(ec))
        if (it->is_regular_file(ec)) ++count;
    return count;
}

size_t purgeHistory(const fs::path& claude, const std::string& id) {
    const fs::path file = claude / "history.jsonl";
    if (!fs::exists(file)) return 0;
    fs::path tmp = file;
    tmp += ".chm-tmp";

    size_t removed = 0;
    {
        std::ifstream in(file, std::ios::binary);
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!in || !out) throw std::runtime_error(tr("не удалось открыть history.jsonl", "cannot open history.jsonl"));

        std::string line;
        while (std::getline(in, line)) {
            if (has(line, id)) {
                const json r = json::parse(line, nullptr, false);
                if (r.is_object() && str(r, "sessionId") == id) {
                    ++removed;
                    continue;
                }
            }
            out << line << '\n';
        }
        out.close();
        if (in.bad() || !out) {
            fs::remove(tmp);
            throw std::runtime_error(tr("не удалось переписать history.jsonl",
                                        "cannot rewrite history.jsonl"));
        }
    }
    if (removed) fs::rename(tmp, file);
    else fs::remove(tmp);
    return removed;
}
