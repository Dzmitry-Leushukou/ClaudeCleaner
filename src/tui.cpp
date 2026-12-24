#include "tui.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <utility>

#include "sessions.h"
#include "text.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace fs = std::filesystem;

namespace {

struct Quit {};

const char* const kPlain = "";
const char* const kTitle = "\x1b[1;36m";
const char* const kDim = "\x1b[90m";
const char* const kUser = "\x1b[1;32m";
const char* const kClaude = "\x1b[1;35m";
const char* const kWarn = "\x1b[1;33m";
const char* const kCursor = "\x1b[7m";

class Console {
public:
    Console() {
        GetConsoleMode(in_, &inMode_);
        GetConsoleMode(out_, &outMode_);
        SetConsoleMode(in_, (inMode_ | ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS)
                                & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT
                                    | ENABLE_VIRTUAL_TERMINAL_INPUT));
        if (!SetConsoleMode(out_, outMode_ | ENABLE_PROCESSED_OUTPUT
                                      | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
            SetConsoleMode(in_, inMode_);
            throw std::runtime_error("консоль не поддерживает управляющие последовательности");
        }
        write("\x1b[?1049h\x1b[?25l\x1b[?7l");
    }
    ~Console() {
        write("\x1b[?7h\x1b[?25h\x1b[?1049l");
        SetConsoleMode(out_, outMode_);
        SetConsoleMode(in_, inMode_);
    }
    Console(const Console&) = delete;
    Console& operator=(const Console&) = delete;

    void write(const std::string& s) {
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()),
                                          nullptr, 0);
        std::wstring w(n, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
        DWORD done = 0;
        WriteConsoleW(out_, w.data(), static_cast<DWORD>(w.size()), &done, nullptr);
    }

    void updateSize() {
        CONSOLE_SCREEN_BUFFER_INFO i{};
        if (!GetConsoleScreenBufferInfo(out_, &i)) return;
        width = std::max(20, i.srWindow.Right - i.srWindow.Left + 1);
        height = std::max(6, i.srWindow.Bottom - i.srWindow.Top + 1);
    }

    WORD readKey() {
        while (true) {
            INPUT_RECORD r;
            DWORD n = 0;
            if (!ReadConsoleInputW(in_, &r, 1, &n)) throw Quit{};
            if (r.EventType == WINDOW_BUFFER_SIZE_EVENT) return 0;
            if (r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;

            const auto& k = r.Event.KeyEvent;
            const WORD vk = k.wVirtualKeyCode;
            const bool ctrl = k.dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED);
            const bool alt = k.dwControlKeyState & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED);
            if (ctrl && vk == 'C') throw Quit{};
            if (vk == 0 || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU
                || vk == VK_CAPITAL || vk == VK_LWIN || vk == VK_RWIN || ctrl || alt)
                continue;
            return vk;
        }
    }

    void dropPendingKeys() { FlushConsoleInputBuffer(in_); }

    int width = 80;
    int height = 25;

private:
    HANDLE in_ = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE out_ = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD inMode_ = 0;
    DWORD outMode_ = 0;
};

struct Row {
    std::string text;
    const char* style = kPlain;
};

struct Cursor {
    size_t pos = 0;
    size_t top = 0;

    bool move(WORD key, size_t count, size_t page) {
        const size_t last = count ? count - 1 : 0;
        switch (key) {
            case VK_UP: pos -= pos > 0; break;
            case VK_DOWN: ++pos; break;
            case VK_PRIOR: pos -= std::min(pos, page); break;
            case VK_NEXT: pos += page; break;
            case VK_HOME: pos = 0; break;
            case VK_END: pos = last; break;
            default: return false;
        }
        pos = std::min(pos, last);
        return true;
    }
    void clamp(size_t count, size_t page) {
        pos = std::min(pos, count ? count - 1 : 0);
        if (pos < top) top = pos;
        if (pos >= top + page) top = pos - page + 1;
        top = std::min(top, count > page ? count - page : 0);
    }
};

std::string utf8(const fs::path& p) {
    const auto s = p.u8string();
    return {s.begin(), s.end()};
}

std::string formatTime(fs::file_time_type t) {
    using namespace std::chrono;
    const auto sys = clock_cast<system_clock>(t);
    const std::time_t secs = system_clock::to_time_t(time_point_cast<system_clock::duration>(sys));
    std::tm tm{};
    if (localtime_s(&tm, &secs) != 0) return std::string(16, ' ');
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tm);
    return buf;
}

std::string formatIso(const std::string& iso) {
    SYSTEMTIME utc{}, local{};
    if (std::sscanf(iso.c_str(), "%hu-%hu-%huT%hu:%hu", &utc.wYear, &utc.wMonth, &utc.wDay,
                    &utc.wHour, &utc.wMinute) != 5
        || !SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local))
        return {};
    char buf[48];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d:%02d", local.wYear, local.wMonth,
                  local.wDay, local.wHour, local.wMinute);
    return buf;
}

std::string formatSize(std::uintmax_t bytes) {
    char buf[32];
    const double kb = static_cast<double>(bytes) / 1024;
    if (kb < 1000) std::snprintf(buf, sizeof buf, "%6.0f КБ", kb);
    else std::snprintf(buf, sizeof buf, "%6.1f МБ", kb / 1024);
    return buf;
}

struct Project {
    fs::path folder;
    std::string name;
    std::vector<Session> chats;
};

class App {
public:
    explicit App(fs::path claude) : claude_(std::move(claude)) {}

    void run() {
        draw("Claude cleaner", {{"Загрузка..."}}, "");
        load();
        projectsScreen();
    }

private:
    size_t pageSize() const { return static_cast<size_t>(con_.height - 4); }

    void draw(const std::string& title, const std::vector<Row>& body, const std::string& help) {
        const size_t width = static_cast<size_t>(con_.width);
        std::string frame;
        int y = 1;
        const auto put = [&](const std::string& text, const char* style) {
            frame += "\x1b[" + std::to_string(y++) + ";1H" + style + fit(text, width) + "\x1b[0m";
        };
        put(title, kTitle);
        put("", kPlain);
        for (size_t i = 0; i < pageSize(); ++i)
            if (i < body.size()) put(body[i].text, body[i].style);
            else put("", kPlain);
        put(status_, kWarn);
        put(help, kDim);
        con_.write(frame);
    }

    void load() {
        projects_.clear();
        for (auto& s : loadSessions(claude_)) {
            const fs::path folder = s.file.parent_path();
            auto it = std::find_if(projects_.begin(), projects_.end(),
                                   [&](const Project& p) { return p.folder == folder; });
            if (it == projects_.end()) {
                projects_.push_back({folder, utf8(folder.filename()), {}});
                it = projects_.end() - 1;
            }
            if (it->chats.empty() && !s.cwd.empty()) it->name = s.cwd;
            it->chats.push_back(std::move(s));
        }
    }

    void projectsScreen() {
        Cursor cur;
        while (true) {
            con_.updateSize();
            cur.clamp(projects_.size(), pageSize());

            std::vector<Row> rows;
            for (size_t i = cur.top; i < projects_.size() && rows.size() < pageSize(); ++i) {
                const auto& p = projects_[i];
                std::uintmax_t size = 0;
                for (const auto& c : p.chats) size += c.size;
                char count[32];
                std::snprintf(count, sizeof count, "%5zu", p.chats.size());
                rows.push_back({" " + formatTime(p.chats.front().time) + count + "  "
                                    + formatSize(size) + "  " + oneLine(p.name, 300),
                                i == cur.pos ? kCursor : kPlain});
            }
            if (projects_.empty()) rows.push_back({" Чатов нет"});
            draw("Проекты: " + std::to_string(projects_.size())
                     + "   (последний чат, число чатов, размер, папка)",
                 rows, "Стрелки: выбор   Enter: открыть   R: обновить   Q: выход");

            const WORD key = con_.readKey();
            if (key == 0) continue;
            status_.clear();
            if (cur.move(key, projects_.size(), pageSize())) continue;
            if (key == 'Q' || key == VK_ESCAPE) return;
            if (key == 'R') load();
            if ((key == VK_RETURN || key == VK_RIGHT) && !projects_.empty()) {
                chatsScreen(projects_[cur.pos]);
                if (projects_[cur.pos].chats.empty())
                    projects_.erase(projects_.begin() + static_cast<std::ptrdiff_t>(cur.pos));
            }
        }
    }

    void refreshActive() {
        try {
            active_ = activeSessions(claude_);
        } catch (const std::exception& e) {
            status_ = std::string("Не знаю, какие чаты открыты: ") + e.what();
        }
    }

    void chatsScreen(Project& p) {
        Cursor cur;
        std::set<std::string> marked;
        refreshActive();
        while (!p.chats.empty()) {
            con_.updateSize();
            cur.clamp(p.chats.size(), pageSize());

            std::vector<Row> rows;
            for (size_t i = cur.top; i < p.chats.size() && rows.size() < pageSize(); ++i) {
                const auto& c = p.chats[i];
                const bool open = active_.contains(c.id);
                rows.push_back({std::string(marked.contains(c.id) ? " [x] " : " [ ] ")
                                    + (open ? "* " : "  ") + formatTime(c.time) + "  "
                                    + formatSize(c.size) + "  " + oneLine(c.title, 300),
                                i == cur.pos ? kCursor : open ? kDim : kPlain});
            }
            std::string title = oneLine(p.name, 300) + "   чатов: " + std::to_string(p.chats.size());
            if (!marked.empty()) title += ", отмечено: " + std::to_string(marked.size());
            draw(title, rows,
                 "Enter: читать  Пробел: отметить  A: все  D: удалить  Esc: назад  Q: выход  (*: открыт)");

            const WORD key = con_.readKey();
            if (key == 0) continue;
            status_.clear();
            if (cur.move(key, p.chats.size(), pageSize())) continue;

            const Session& here = p.chats[cur.pos];
            if (key == 'Q') throw Quit{};
            if (key == VK_ESCAPE || key == VK_BACK || key == VK_LEFT) return;
            if (key == VK_SPACE) {
                if (!marked.erase(here.id)) marked.insert(here.id);
                cur.move(VK_DOWN, p.chats.size(), pageSize());
            } else if (key == 'A') {
                const bool all = marked.size() == p.chats.size();
                marked.clear();
                if (!all)
                    for (const auto& c : p.chats) marked.insert(c.id);
            } else if (key == VK_RETURN || key == VK_RIGHT) {
                if (chatScreen(here)) deleteChats(p, {here.id});
            } else if (key == 'D' || key == VK_DELETE) {
                deleteChats(p, marked.empty() ? std::set{here.id} : marked);
            }
            std::erase_if(marked, [&](const std::string& id) {
                return std::none_of(p.chats.begin(), p.chats.end(),
                                    [&](const Session& s) { return s.id == id; });
            });
        }
    }

    void deleteChats(Project& p, const std::set<std::string>& ids) {
        if (!confirm(p, ids)) {
            status_ = "Отменено";
            return;
        }
        draw("Удаление", {{"Удаляю..."}}, "");
        size_t deleted = 0, failed = 0;
        std::string error;
        std::erase_if(p.chats, [&](const Session& s) {
            if (!ids.contains(s.id)) return false;
            try {
                deleteSession(claude_, s.file);
                ++deleted;
                return true;
            } catch (const std::exception& e) {
                ++failed;
                error = e.what();
                return false;
            }
        });
        refreshActive();
        status_ = "Удалено: " + std::to_string(deleted);
        if (failed) status_ += ", не удалено: " + std::to_string(failed) + " (" + error + ")";
    }

    bool confirm(const Project& p, const std::set<std::string>& ids) {
        con_.dropPendingKeys();
        while (true) {
            con_.updateSize();
            std::vector<Row> rows;
            size_t shown = 0;
            for (const auto& c : p.chats) {
                if (!ids.contains(c.id)) continue;
                if (rows.size() + 1 >= pageSize() && ids.size() > shown + 1) {
                    rows.push_back({"  ... и ещё " + std::to_string(ids.size() - shown), kDim});
                    break;
                }
                rows.push_back({"  " + formatTime(c.time) + "  " + oneLine(c.title, 300)});
                ++shown;
            }
            status_ = "Удалить безвозвратно, чатов: " + std::to_string(ids.size()) + "?";
            draw("Подтверждение", rows, "Y: удалить   любая другая клавиша: отмена");
            const WORD key = con_.readKey();
            if (key == 0) continue;
            status_.clear();
            return key == 'Y';
        }
    }

    static std::vector<Row> layout(const std::vector<Message>& chat, size_t width) {
        using Role = Message::Role;
        std::vector<Row> rows;
        int speaker = -1;
        for (const auto& m : chat) {
            const int who = m.role == Role::User ? 0 : m.role == Role::Note ? 2 : 1;
            if (who != speaker) {
                if (!rows.empty()) rows.push_back({""});
                if (who != 2)
                    rows.push_back({(who == 0 ? "Вы  " : "Claude  ") + formatIso(m.time),
                                    who == 0 ? kUser : kClaude});
                speaker = who;
            } else if (m.role != Role::Tool) {
                rows.push_back({""});
            }
            const bool dim = m.role == Role::Tool || m.role == Role::Note;
            const std::string prefix = m.role == Role::Tool ? "> " : "";
            for (const auto& line : wrap(prefix + sanitize(m.text), width - 2))
                rows.push_back({"  " + line, dim ? kDim : kPlain});
        }
        if (rows.empty()) rows.push_back({"  В чате нет сообщений", kDim});
        return rows;
    }

    bool chatScreen(const Session& s) {
        draw(oneLine(s.title, 300), {{"Загрузка..."}}, "");
        std::vector<Message> chat;
        try {
            chat = loadChat(s.file);
        } catch (const std::exception& e) {
            status_ = e.what();
            return false;
        }

        std::vector<Row> rows;
        int laidOut = 0;
        size_t top = 0;
        while (true) {
            con_.updateSize();
            if (laidOut != con_.width) {
                rows = layout(chat, static_cast<size_t>(con_.width) - 1);
                laidOut = con_.width;
            }
            const size_t page = pageSize();
            const size_t maxTop = rows.size() > page ? rows.size() - page : 0;
            top = std::min(top, maxTop);

            const auto from = rows.begin() + static_cast<std::ptrdiff_t>(top);
            const auto count = static_cast<std::ptrdiff_t>(std::min(page, rows.size() - top));
            const size_t percent = maxTop ? top * 100 / maxTop : 100;
            draw(oneLine(s.title, 300), {from, from + count},
                 "Стрелки, PgUp/PgDn, Home/End: листать  D: удалить  Esc: назад  Q: выход   "
                     + std::to_string(percent) + "%");

            const WORD key = con_.readKey();
            switch (key) {
                case VK_UP: top -= top > 0; break;
                case VK_DOWN: ++top; break;
                case VK_PRIOR: top -= std::min(top, page); break;
                case VK_NEXT: case VK_SPACE: top += page; break;
                case VK_HOME: top = 0; break;
                case VK_END: top = maxTop; break;
                case 'D': case VK_DELETE: return true;
                case VK_ESCAPE: case VK_BACK: case VK_LEFT: return false;
                case 'Q': throw Quit{};
                default: break;
            }
        }
    }

    fs::path claude_;
    Console con_;
    std::vector<Project> projects_;
    std::set<std::string> active_;
    std::string status_;
};

}

bool isInteractive() {
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode)
        && GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode);
}

int runTui(const fs::path& claude) {
    try {
        App(claude).run();
    } catch (const Quit&) {
    }
    return 0;
}
