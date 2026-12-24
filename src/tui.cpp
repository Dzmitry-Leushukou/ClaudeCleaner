#include "tui.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <utility>

#include "lang.h"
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
const char* const kDim = "\x1b[38;5;245m";
const char* const kAccent = "\x1b[1;38;5;173m";
const char* const kGreen = "\x1b[1;38;5;71m";
const char* const kMoney = "\x1b[38;5;179m";
const char* const kWarn = "\x1b[1;38;5;179m";

const char* const kNoBack = "\x1b[0m";
const char* const kBar = "\x1b[0;38;5;255;48;5;236m";
const char* const kSelected = "\x1b[0;38;5;255;48;5;239m";
const char* const kDanger = "\x1b[0;1;38;5;255;48;5;124m";

struct Key {
    WORD code = 0;
    wchar_t ch = 0;
};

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
            throw std::runtime_error(tr("консоль не поддерживает управляющие последовательности",
                                        "the console does not support escape sequences"));
        }
        write("\x1b[?1049h\x1b[?25l\x1b[?7l");
    }
    ~Console() {
        write("\x1b[0m\x1b[?7h\x1b[?25h\x1b[?1049l");
        SetConsoleMode(out_, outMode_);
        SetConsoleMode(in_, inMode_);
    }
    Console(const Console&) = delete;
    Console& operator=(const Console&) = delete;

    void write(const std::string& s) {
        const std::wstring w = toWide(s);
        DWORD done = 0;
        WriteConsoleW(out_, w.data(), static_cast<DWORD>(w.size()), &done, nullptr);
    }

    void updateSize() {
        CONSOLE_SCREEN_BUFFER_INFO i{};
        if (!GetConsoleScreenBufferInfo(out_, &i)) return;
        const int w = std::max(20, i.srWindow.Right - i.srWindow.Left + 1);
        const int h = std::max(8, i.srWindow.Bottom - i.srWindow.Top + 1);
        if (w != width || h != height) write("\x1b[0m\x1b[2J");
        width = w;
        height = h;
    }

    Key readKey() {
        while (true) {
            INPUT_RECORD r;
            DWORD n = 0;
            if (!ReadConsoleInputW(in_, &r, 1, &n)) throw Quit{};
            if (r.EventType == WINDOW_BUFFER_SIZE_EVENT) return {};
            if (r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;

            const auto& k = r.Event.KeyEvent;
            const WORD vk = k.wVirtualKeyCode;
            const bool ctrl = k.dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED);
            const bool alt = k.dwControlKeyState & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED);
            if (ctrl && vk == 'C') throw Quit{};
            if (vk == 0 || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU
                || vk == VK_CAPITAL || vk == VK_LWIN || vk == VK_RWIN || ctrl || alt)
                continue;
            return {vk, k.uChar.UnicodeChar};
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

struct Span {
    std::string text;
    const char* style = kPlain;
};

struct Row {
    std::vector<Span> spans;
    const char* back = kNoBack;
};

struct Hint {
    std::string key;
    std::string what;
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

std::string formatTime(std::time_t secs) {
    std::tm tm{};
    if (localtime_s(&tm, &secs) != 0) return std::string(16, ' ');
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M", &tm);
    return buf;
}

std::string formatTime(fs::file_time_type t) {
    using namespace std::chrono;
    const auto sys = clock_cast<system_clock>(t);
    return formatTime(system_clock::to_time_t(time_point_cast<system_clock::duration>(sys)));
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
    if (kb < 1000) std::snprintf(buf, sizeof buf, "%.0f %s", kb, tr("КБ", "KB"));
    else std::snprintf(buf, sizeof buf, "%.1f %s", kb / 1024, tr("МБ", "MB"));
    return buf;
}

std::string formatTokens(std::uint64_t n) {
    char buf[32];
    if (n < 1000) return std::to_string(n);
    if (n < 999950) std::snprintf(buf, sizeof buf, "%.1fK", static_cast<double>(n) / 1e3);
    else std::snprintf(buf, sizeof buf, "%.1fM", static_cast<double>(n) / 1e6);
    return buf;
}

std::string formatDuration(std::int64_t ms) {
    const long long s = ms / 1000;
    char buf[64];
    if (s >= 3600)
        std::snprintf(buf, sizeof buf, "%lld %s %lld %s", s / 3600, tr("ч", "h"),
                      s % 3600 / 60, tr("мин", "min"));
    else
        std::snprintf(buf, sizeof buf, "%lld %s %lld %s", s / 60, tr("мин", "min"), s % 60,
                      tr("с", "s"));
    return buf;
}

struct Cost {
    double usd = 0;
    bool any = false;
    bool complete = true;

    void add(const Session& s) {
        if (!s.usage) {
            complete = false;
            return;
        }
        usd += s.usage->cost;
        any = true;
        complete = complete && s.usage->complete;
    }
    std::string text() const {
        if (!any) return "-";
        char buf[32];
        std::snprintf(buf, sizeof buf, "%s$%.2f", complete ? "" : "≥", usd);
        return buf;
    }
};

std::string costText(const Session& s) {
    Cost c;
    c.add(s);
    return c.text();
}

std::string titleText(const Session& s) {
    return s.title.empty() ? tr("(без названия)", "(untitled)") : oneLine(s.title, 300);
}

struct Project {
    fs::path folder;
    std::string name;
    std::vector<Session> chats;
    std::uintmax_t size = 0;
    Cost cost;

    void sum() {
        size = 0;
        cost = {};
        for (const auto& c : chats) {
            size += c.size;
            cost.add(c);
        }
    }
};

enum class Sort { Date, Cost, Size };

class App {
public:
    explicit App(fs::path claude) : claude_(std::move(claude)) {}

    void run() {
        load();
        projectsScreen();
    }

private:
    void setHints(const std::vector<Hint>& hints) {
        con_.updateSize();
        hints_.assign(1, {});
        size_t used = 0;
        for (const auto& h : hints) {
            size_t w = 0;
            clip(h.key + h.what, std::string::npos, w);
            w += 4;
            if (used && used + w > static_cast<size_t>(con_.width)) {
                hints_.emplace_back();
                used = 0;
            }
            hints_.back().spans.push_back({" " + h.key + " ", kAccent});
            hints_.back().spans.push_back({h.what + "  ", kDim});
            used += w;
        }
    }

    size_t pageSize() const {
        const size_t taken = 3 + hints_.size(), height = static_cast<size_t>(con_.height);
        return height > taken ? height - taken : 1;
    }

    struct Frame {
        std::string title;
        std::string right;
        Row columns;
        std::vector<Row> body;
        size_t top = 0, total = 0;
        const char* back = kBar;
    };

    void draw(const Frame& f) {
        const size_t width = static_cast<size_t>(con_.width), page = pageSize();
        std::string out;
        int y = 1;
        const auto put = [&](const Row& row, size_t room) {
            out += "\x1b[" + std::to_string(y++) + ";1H" + row.back;
            for (const auto& s : row.spans) {
                size_t used = 0;
                const auto text = clip(s.text, room, used);
                out += s.style;
                out += text;
                out += row.back;
                room -= used;
                if (text.size() < s.text.size()) break;
            }
            out.append(room, ' ');
        };

        size_t rightWidth = 0;
        clip(f.right, width / 2, rightWidth);
        const size_t leftWidth = width - rightWidth - 2;
        size_t used = 0;
        const std::string left(clip(" " + f.title, leftWidth, used));
        put({{{left + std::string(leftWidth - used + 1, ' ')}, {f.right}}, f.back}, width);
        put(f.columns, width);

        const bool scroll = f.total > page;
        const size_t thumb = scroll ? std::max<size_t>(1, page * page / f.total) : 0;
        const size_t thumbTop = scroll ? f.top * (page - thumb) / (f.total - page) : 0;
        for (size_t i = 0; i < page; ++i) {
            put(i < f.body.size() ? f.body[i] : Row{}, scroll ? width - 1 : width);
            if (scroll)
                out += std::string("\x1b[0m") + kDim
                     + (i >= thumbTop && i < thumbTop + thumb ? "█" : "│");
        }
        put({{{" " + status_, kWarn}}}, width);
        for (const auto& h : hints_) put(h, width);
        out += "\x1b[0m";
        con_.write(out);
    }

    void drawBusy(const std::string& title, const std::string& text) {
        setHints({});
        Frame f;
        f.title = title;
        f.body = {{{{"  " + text, kDim}}}};
        draw(f);
    }

    void load() {
        drawBusy("Claude Cleaner", tr("Загрузка...", "Loading..."));
        projects_.clear();
        for (auto& s : loadSessions(claude_)) {
            const fs::path folder = s.file.parent_path();
            auto it = std::find_if(projects_.begin(), projects_.end(),
                                   [&](const Project& p) { return p.folder == folder; });
            if (it == projects_.end()) {
                projects_.push_back({folder, utf8(folder.filename()), {}, 0, {}});
                it = projects_.end() - 1;
            }
            if (it->chats.empty() && !s.cwd.empty()) it->name = s.cwd;
            it->chats.push_back(std::move(s));
        }
        for (auto& p : projects_) p.sum();
    }

    void refreshActive() {
        try {
            active_ = activeSessions(claude_);
        } catch (const std::exception& e) {
            status_ = std::string(tr("Не знаю, какие чаты открыты: ",
                                     "Cannot tell which chats are open: ")) + e.what();
        }
    }

    void switchLang() {
        if (!setLang(lang() == Lang::Ru ? Lang::En : Lang::Ru))
            status_ = tr("Не удалось сохранить язык", "Cannot save the language");
    }

    void nextSort() {
        sort_ = sort_ == Sort::Date ? Sort::Cost : sort_ == Sort::Cost ? Sort::Size : Sort::Date;
    }

    std::string sortName() const {
        switch (sort_) {
            case Sort::Cost: return tr("по цене", "by cost");
            case Sort::Size: return tr("по размеру", "by size");
            default: return tr("по дате", "by date");
        }
    }

    template <class CostOf, class SizeOf>
    void sortView(std::vector<size_t>& view, CostOf costOf, SizeOf sizeOf) const {
        if (sort_ == Sort::Cost)
            std::stable_sort(view.begin(), view.end(),
                             [&](size_t a, size_t b) { return costOf(a) > costOf(b); });
        else if (sort_ == Sort::Size)
            std::stable_sort(view.begin(), view.end(),
                             [&](size_t a, size_t b) { return sizeOf(a) > sizeOf(b); });
    }

    void projectsScreen() {
        Cursor cur;
        while (true) {
            std::vector<size_t> view;
            for (size_t i = 0; i < projects_.size(); ++i) view.push_back(i);
            sortView(view, [&](size_t i) { return projects_[i].cost.usd; },
                     [&](size_t i) { return projects_[i].size; });

            setHints({{"Enter", tr("открыть", "open")},
                      {"S", tr("сортировка: ", "sort: ") + sortName()},
                      {"R", tr("обновить", "reload")},
                      {"L", tr("English", "Русский")},
                      {"Q", tr("выход", "quit")}});
            cur.clamp(view.size(), pageSize());

            Frame f;
            f.title = std::string("Claude Cleaner  ›  ") + tr("Проекты", "Projects");
            Cost cost;
            std::uintmax_t size = 0;
            size_t chats = 0;
            for (const auto& p : projects_) {
                for (const auto& c : p.chats) cost.add(c);
                size += p.size;
                chats += p.chats.size();
            }
            f.right = tr("чатов: ", "chats: ") + std::to_string(chats) + "  ·  "
                    + formatSize(size) + "  ·  " + cost.text();
            f.columns.spans = {{" " + padRight(tr("Последний чат", "Last chat"), 16)
                                    + padLeft(tr("Чатов", "Chats"), 8)
                                    + padLeft(tr("Размер", "Size"), 11)
                                    + padLeft(tr("Цена", "Cost"), 11) + "   "
                                    + tr("Папка", "Folder"),
                                kDim}};
            f.top = cur.top;
            f.total = view.size();
            for (size_t i = cur.top; i < view.size() && f.body.size() < pageSize(); ++i) {
                const auto& p = projects_[view[i]];
                f.body.push_back({{{" " + formatTime(p.chats.front().time), kDim},
                                   {padLeft(std::to_string(p.chats.size()), 8)},
                                   {padLeft(formatSize(p.size), 11), kDim},
                                   {padLeft(p.cost.text(), 11), kMoney},
                                   {"   " + oneLine(p.name, 300)}},
                                  i == cur.pos ? kSelected : kNoBack});
            }
            if (view.empty()) f.body = {{{{tr("  Чатов нет", "  No chats"), kDim}}}};
            draw(f);

            const WORD key = con_.readKey().code;
            if (key == 0) continue;
            status_.clear();
            if (cur.move(key, view.size(), pageSize())) continue;
            if (key == 'Q' || key == VK_ESCAPE) return;
            if (key == 'R') load();
            if (key == 'L') switchLang();
            if (key == 'S') {
                nextSort();
                cur = {};
            }
            if ((key == VK_RETURN || key == VK_RIGHT) && !view.empty()) {
                const size_t index = view[cur.pos];
                chatsScreen(projects_[index]);
                if (projects_[index].chats.empty())
                    projects_.erase(projects_.begin() + static_cast<std::ptrdiff_t>(index));
            }
        }
    }

    void chatsScreen(Project& p) {
        Cursor cur;
        std::set<std::string> marked;
        std::wstring filter;
        bool typing = false;
        refreshActive();
        while (!p.chats.empty()) {
            const std::string what = toUtf8(filter);
            std::vector<size_t> view;
            for (size_t i = 0; i < p.chats.size(); ++i)
                if (what.empty() || containsNoCase(titleText(p.chats[i]), what)) view.push_back(i);
            sortView(view,
                     [&](size_t i) { return p.chats[i].usage ? p.chats[i].usage->cost : -1.0; },
                     [&](size_t i) { return p.chats[i].size; });

            if (typing) {
                setHints({{"Enter", tr("готово", "done")}, {"Esc", tr("сбросить", "clear")}});
                status_ = std::string(tr("Поиск: ", "Search: ")) + what + "█";
            } else {
                setHints({{"Enter", tr("читать", "read")},
                          {"I", tr("цена и токены", "cost and tokens")},
                          {tr("Пробел", "Space"), tr("отметить", "mark")},
                          {"A", tr("все", "all")},
                          {"D", tr("удалить", "delete")},
                          {"/", tr("поиск", "search")},
                          {"S", tr("сортировка: ", "sort: ") + sortName()},
                          {"L", tr("English", "Русский")},
                          {"Esc", tr("назад", "back")},
                          {"Q", tr("выход", "quit")}});
            }
            cur.clamp(view.size(), pageSize());

            Frame f;
            f.title = "Claude Cleaner  ›  " + oneLine(p.name, 300);
            if (!what.empty() && !typing) f.title += "  ›  \"" + oneLine(what, 40) + "\"";
            if (!marked.empty())
                f.right = tr("отмечено: ", "marked: ") + std::to_string(marked.size()) + "  ·  ";
            f.right += tr("чатов: ", "chats: ") + std::to_string(view.size()) + "  ·  "
                     + formatSize(p.size) + "  ·  " + p.cost.text();
            f.columns.spans = {{"       " + padRight(tr("Изменён", "Changed"), 16)
                                    + padLeft(tr("Размер", "Size"), 11)
                                    + padLeft(tr("Цена", "Cost"), 11) + "   "
                                    + tr("Название", "Title"),
                                kDim}};
            f.top = cur.top;
            f.total = view.size();
            for (size_t i = cur.top; i < view.size() && f.body.size() < pageSize(); ++i) {
                const auto& c = p.chats[view[i]];
                const bool mark = marked.contains(c.id);
                f.body.push_back({{{mark ? " [x] " : " [ ] ", mark ? kAccent : kDim},
                                   {active_.contains(c.id) ? "● " : "  ", kGreen},
                                   {formatTime(c.time), kDim},
                                   {padLeft(formatSize(c.size), 11), kDim},
                                   {padLeft(costText(c), 11), kMoney},
                                   {"   " + titleText(c)}},
                                  i == cur.pos ? kSelected : kNoBack});
            }
            if (view.empty()) f.body = {{{{tr("  Ничего не найдено", "  Nothing found"), kDim}}}};
            draw(f);

            const Key pressed = con_.readKey();
            const WORD key = pressed.code;
            if (key == 0) continue;
            status_.clear();
            if (cur.move(key, view.size(), pageSize())) continue;

            if (typing) {
                if (key == VK_RETURN) typing = false;
                else if (key == VK_ESCAPE) {
                    typing = false;
                    filter.clear();
                } else if (key == VK_BACK) {
                    if (!filter.empty()) filter.pop_back();
                } else if (pressed.ch >= L' ' && filter.size() < 100) {
                    filter += pressed.ch;
                    cur = {};
                }
                continue;
            }

            if (key == 'Q') throw Quit{};
            if (key == VK_ESCAPE && !filter.empty()) {
                filter.clear();
                continue;
            }
            if (key == VK_ESCAPE || key == VK_BACK || key == VK_LEFT) return;
            if (key == VK_OEM_2 || key == VK_DIVIDE || key == 'F') typing = true;
            if (key == 'L') switchLang();
            if (key == 'S') {
                nextSort();
                cur = {};
            }
            if ((key == 'D' || key == VK_DELETE) && !marked.empty()) deleteChats(p, marked);
            else if (!view.empty()) {
                const Session& here = p.chats[view[cur.pos]];
                if (key == VK_SPACE) {
                    if (!marked.erase(here.id)) marked.insert(here.id);
                    cur.move(VK_DOWN, view.size(), pageSize());
                } else if (key == 'A') {
                    const bool all = std::all_of(view.begin(), view.end(), [&](size_t i) {
                        return marked.contains(p.chats[i].id);
                    });
                    for (size_t i : view)
                        if (all) marked.erase(p.chats[i].id);
                        else marked.insert(p.chats[i].id);
                } else if (key == 'I') {
                    infoScreen(here);
                } else if (key == VK_RETURN || key == VK_RIGHT) {
                    if (chatScreen(here)) deleteChats(p, {here.id});
                } else if (key == 'D' || key == VK_DELETE) {
                    deleteChats(p, {here.id});
                }
            }
            std::erase_if(marked, [&](const std::string& id) {
                return std::none_of(p.chats.begin(), p.chats.end(),
                                    [&](const Session& s) { return s.id == id; });
            });
        }
    }

    void infoScreen(const Session& s) {
        size_t top = 0;
        while (true) {
            setHints({{"↑ ↓", tr("листать", "scroll")},
                      {"Esc", tr("назад", "back")},
                      {"L", tr("English", "Русский")},
                      {"Q", tr("выход", "quit")}});
            Frame f;
            f.title = titleText(s);
            f.right = costText(s);
            const auto line = [&](const char* name, const std::string& value,
                                  const char* style = kPlain) {
                f.body.push_back({{{"  " + padRight(name, 20), kDim}, {value, style}}});
            };
            line(tr("Папка", "Folder"), oneLine(s.cwd, 300));
            line("id", s.id);
            line(tr("Изменён", "Changed"), formatTime(s.time));
            line(tr("Размер", "Size"), formatSize(s.size));
            f.body.push_back({});
            if (!s.usage) {
                f.body.push_back({{{tr("  Claude Code ещё не записал цену этого чата",
                                       "  Claude Code has not saved the cost of this chat yet"),
                                    kDim}}});
            } else {
                const Usage& u = *s.usage;
                line(tr("Цена", "Cost"), costText(s), kMoney);
                if (u.startMs > 0)
                    line(tr("Начат", "Started"),
                         formatTime(static_cast<std::time_t>(u.startMs / 1000)));
                line(tr("Длительность", "Duration"), formatDuration(u.durationMs));
                line(tr("Время API", "API time"), formatDuration(u.apiMs));
                line(tr("Строки кода", "Code lines"),
                     "+" + std::to_string(u.linesAdded) + " / -" + std::to_string(u.linesRemoved));
                f.body.push_back({});
                f.body.push_back({{{"  " + padRight(tr("Модель", "Model"), 28)
                                        + padLeft(tr("Цена", "Cost"), 10)
                                        + padLeft(tr("Вход", "Input"), 10)
                                        + padLeft(tr("Выход", "Output"), 10)
                                        + padLeft(tr("Из кэша", "Cache rd"), 10)
                                        + padLeft(tr("В кэш", "Cache wr"), 10),
                                    kDim}}});
                for (const auto& m : u.models) {
                    char cost[32];
                    std::snprintf(cost, sizeof cost, "$%.2f", m.cost);
                    f.body.push_back({{{"  " + padRight(oneLine(m.model, 24), 28)},
                                       {padLeft(cost, 10), kMoney},
                                       {padLeft(formatTokens(m.input), 10)
                                        + padLeft(formatTokens(m.output), 10)
                                        + padLeft(formatTokens(m.cacheRead), 10)
                                        + padLeft(formatTokens(m.cacheWrite), 10)}}});
                }
                f.body.push_back({});
                f.body.push_back({{{tr("  Цена по тарифам API, как её посчитал Claude Code.",
                                       "  Cost at API prices, as calculated by Claude Code."),
                                    kDim}}});
                if (active_.contains(s.id))
                    f.body.push_back({{{tr("  Чат открыт, цифры могут отставать.",
                                           "  The chat is open, the numbers may lag behind."),
                                        kDim}}});
            }
            const size_t page = pageSize();
            f.total = f.body.size();
            top = std::min(top, f.total > page ? f.total - page : 0);
            f.top = top;
            f.body.erase(f.body.begin(), f.body.begin() + static_cast<std::ptrdiff_t>(top));
            draw(f);

            const WORD key = con_.readKey().code;
            if (key == 'Q') throw Quit{};
            if (key == 'L') switchLang();
            if (key == VK_UP) top -= top > 0;
            if (key == VK_DOWN) ++top;
            if (key == VK_ESCAPE || key == VK_BACK || key == VK_LEFT || key == VK_RETURN
                || key == 'I')
                return;
        }
    }

    void deleteChats(Project& p, const std::set<std::string>& ids) {
        if (!confirm(p, ids)) {
            status_ = tr("Отменено", "Cancelled");
            return;
        }
        drawBusy(tr("Удаление", "Deleting"), tr("Удаляю...", "Deleting..."));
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
        p.sum();
        refreshActive();
        status_ = tr("Удалено: ", "Deleted: ") + std::to_string(deleted);
        if (failed)
            status_ += tr(", не удалено: ", ", not deleted: ") + std::to_string(failed) + " ("
                     + error + ")";
    }

    bool confirm(const Project& p, const std::set<std::string>& ids) {
        con_.dropPendingKeys();
        while (true) {
            setHints({{"Y", tr("удалить", "delete")},
                      {tr("любая другая клавиша", "any other key"), tr("отмена", "cancel")}});
            Frame f;
            f.back = kDanger;
            f.title = tr("Удалить безвозвратно, чатов: ", "Delete permanently, chats: ")
                    + std::to_string(ids.size()) + "?";
            size_t shown = 0;
            for (const auto& c : p.chats) {
                if (!ids.contains(c.id)) continue;
                if (f.body.size() + 1 >= pageSize() && ids.size() > shown + 1) {
                    f.body.push_back({{{tr("  ... и ещё ", "  ... and more: ")
                                            + std::to_string(ids.size() - shown),
                                        kDim}}});
                    break;
                }
                f.body.push_back({{{"  " + formatTime(c.time), kDim},
                                   {padLeft(formatSize(c.size), 11), kDim},
                                   {"   " + titleText(c)}}});
                ++shown;
            }
            draw(f);
            const WORD key = con_.readKey().code;
            if (key == 0) continue;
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
                if (!rows.empty()) rows.push_back({});
                if (who != 2)
                    rows.push_back({{{who == 0 ? tr(" Вы", " You") : " Claude",
                                      who == 0 ? kGreen : kAccent},
                                     {"  " + formatIso(m.time), kDim}}});
                speaker = who;
            } else if (m.role != Role::Tool) {
                rows.push_back({});
            }
            const bool dim = m.role == Role::Tool || m.role == Role::Note;
            const std::string prefix = m.role == Role::Tool ? "> " : "";
            for (const auto& line : wrap(prefix + sanitize(m.text), width - 3))
                rows.push_back({{{" │ ", who == 0 ? kGreen : who == 1 ? kAccent : kDim},
                                 {line, dim ? kDim : kPlain}}});
        }
        if (rows.empty())
            rows.push_back({{{tr("  В чате нет сообщений", "  The chat has no messages"), kDim}}});
        return rows;
    }

    bool chatScreen(const Session& s) {
        drawBusy(titleText(s), tr("Загрузка...", "Loading..."));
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
            setHints({{"↑ ↓ PgUp PgDn Home End", tr("листать", "scroll")},
                      {"I", tr("цена и токены", "cost and tokens")},
                      {"D", tr("удалить", "delete")},
                      {"Esc", tr("назад", "back")},
                      {"Q", tr("выход", "quit")}});
            if (laidOut != con_.width) {
                rows = layout(chat, static_cast<size_t>(con_.width) - 1);
                laidOut = con_.width;
            }
            const size_t page = pageSize();
            const size_t maxTop = rows.size() > page ? rows.size() - page : 0;
            top = std::min(top, maxTop);

            Frame f;
            f.title = titleText(s);
            f.right = costText(s) + "  ·  " + std::to_string(maxTop ? top * 100 / maxTop : 100) + "%";
            f.top = top;
            f.total = rows.size();
            const auto from = rows.begin() + static_cast<std::ptrdiff_t>(top);
            f.body.assign(from, from + static_cast<std::ptrdiff_t>(std::min(page, rows.size() - top)));
            draw(f);

            const WORD key = con_.readKey().code;
            switch (key) {
                case VK_UP: top -= top > 0; break;
                case VK_DOWN: ++top; break;
                case VK_PRIOR: top -= std::min(top, page); break;
                case VK_NEXT: case VK_SPACE: top += page; break;
                case VK_HOME: top = 0; break;
                case VK_END: top = maxTop; break;
                case 'I':
                    infoScreen(s);
                    laidOut = 0;
                    break;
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
    std::vector<Row> hints_{1};
    std::set<std::string> active_;
    std::string status_;
    Sort sort_ = Sort::Date;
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
