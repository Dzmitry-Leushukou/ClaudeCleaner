#include "platform.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <iterator>
#include <stdexcept>

#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "lang.h"

namespace fs = std::filesystem;

fs::path envPath(const char* name) {
    const char* value = std::getenv(name);
    return value ? fs::path(value) : fs::path{};
}

fs::path homeDir() { return envPath("HOME"); }

fs::path configDir() {
    if (const fs::path dir = envPath("XDG_CONFIG_HOME"); dir.is_absolute()) return dir;
    const fs::path home = homeDir();
    return home.empty() ? home : home / ".config";
}

bool processAlive(unsigned long pid) {
    return pid > 0 && (kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM);
}

bool localTime(std::time_t time, std::tm& result) { return localtime_r(&time, &result) != nullptr; }

void prepareOutput() {}

bool isInteractive() { return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO); }

static int signalPipe[2] = {-1, -1};

static void onSignal(int signal) {
    const int saved = errno;
    const char kind = signal == SIGWINCH ? 'r' : 'q';
    [[maybe_unused]] const auto n = ::write(signalPipe[1], &kind, 1);
    errno = saved;
}

static constexpr int kSignals[] = {SIGWINCH, SIGINT, SIGTERM, SIGHUP};

struct Terminal::State {
    termios original{};
    struct sigaction previous[std::size(kSignals)]{};
};

Terminal::Terminal() : state_(std::make_unique<State>()) {
    if (tcgetattr(STDIN_FILENO, &state_->original) != 0 || pipe(signalPipe) != 0)
        throw std::runtime_error(tr("не удалось настроить терминал", "cannot set up the terminal"));
    for (int fd : signalPipe) {
        fcntl(fd, F_SETFL, O_NONBLOCK);
        fcntl(fd, F_SETFD, FD_CLOEXEC);
    }
    struct sigaction action{};
    action.sa_handler = onSignal;
    sigemptyset(&action.sa_mask);
    for (size_t i = 0; i < std::size(kSignals); ++i)
        sigaction(kSignals[i], &action, &state_->previous[i]);

    termios raw = state_->original;
    raw.c_iflag &= ~static_cast<tcflag_t>(ICRNL | INLCR | IXON);
    raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    write("\x1b[?1049h\x1b[?25l\x1b[?7l");
}

Terminal::~Terminal() {
    write("\x1b[0m\x1b[?7h\x1b[?25h\x1b[?1049l");
    tcsetattr(STDIN_FILENO, TCSANOW, &state_->original);
    for (size_t i = 0; i < std::size(kSignals); ++i)
        sigaction(kSignals[i], &state_->previous[i], nullptr);
    for (int& fd : signalPipe) {
        close(fd);
        fd = -1;
    }
}

void Terminal::write(std::string_view s) {
    while (!s.empty()) {
        const ssize_t n = ::write(STDOUT_FILENO, s.data(), s.size());
        if (n > 0) {
            s.remove_prefix(static_cast<size_t>(n));
        } else if (n < 0 && errno == EAGAIN) {
            pollfd p{STDOUT_FILENO, POLLOUT, 0};
            poll(&p, 1, 1000);
        } else if (n == 0 || errno != EINTR) {
            return;
        }
    }
}

void Terminal::updateSize() {
    winsize size{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) != 0 || size.ws_col == 0 || size.ws_row == 0)
        return;
    const int w = std::max<int>(20, size.ws_col);
    const int h = std::max<int>(8, size.ws_row);
    if (w != width || h != height) write("\x1b[0m\x1b[2J");
    width = w;
    height = h;
}

static bool readByte(unsigned char& c, int timeoutMs) {
    while (true) {
        pollfd p{STDIN_FILENO, POLLIN, 0};
        const int ready = poll(&p, 1, timeoutMs);
        if (ready == 0) return false;
        if (ready < 0) {
            if (errno == EINTR) continue;
            throw Quit{};
        }
        const ssize_t n = ::read(STDIN_FILENO, &c, 1);
        if (n == 1) return true;
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        throw Quit{};
    }
}

static int escapeCode() {
    constexpr int kWaitMs = 50;
    unsigned char c = 0;
    if (!readByte(c, kWaitMs) || c == 0x1b) return key::Escape;
    if (c != '[' && c != 'O') {
        while ((c & 0x80) && readByte(c, 0)) {}
        return key::Resize;
    }
    std::string args;
    while (true) {
        if (!readByte(c, kWaitMs)) return key::Resize;
        if (c >= 0x40 && c <= 0x7E) break;
        args += static_cast<char>(c);
    }
    switch (c) {
        case 'A': return key::Up;
        case 'B': return key::Down;
        case 'C': return key::Right;
        case 'D': return key::Left;
        case 'H': return key::Home;
        case 'F': return key::End;
        case 'M': return key::Enter;
        case '~': break;
        default: return key::Resize;
    }
    switch (std::atoi(args.c_str())) {
        case 1: case 7: return key::Home;
        case 3: return key::Delete;
        case 4: case 8: return key::End;
        case 5: return key::PageUp;
        case 6: return key::PageDown;
        default: return key::Resize;
    }
}

static int textCode(const std::string& text) {
    if (text.size() == 1) {
        const char c = text[0];
        if (c >= 'a' && c <= 'z') return c - 'a' + 'A';
        if (c >= 'A' && c <= 'Z') return c;
        if (c == ' ') return key::Space;
        if (c == '/' || c == '.') return key::Slash;
        return key::Other;
    }
    static constexpr struct {
        const char* lower;
        const char* upper;
        char latin;
    } kRussian[] = {{"й", "Й", 'Q'}, {"ф", "Ф", 'A'}, {"ы", "Ы", 'S'}, {"в", "В", 'D'},
                    {"а", "А", 'F'}, {"к", "К", 'R'}, {"ш", "Ш", 'I'}, {"д", "Д", 'L'},
                    {"н", "Н", 'Y'}};
    for (const auto& k : kRussian)
        if (text == k.lower || text == k.upper) return k.latin;
    return key::Other;
}

Key Terminal::readKey() {
    while (true) {
        pollfd p[2] = {{STDIN_FILENO, POLLIN, 0}, {signalPipe[0], POLLIN, 0}};
        if (poll(p, 2, -1) < 0) {
            if (errno == EINTR) continue;
            throw Quit{};
        }
        if (p[1].revents) {
            char kind = 0;
            bool quit = false;
            while (::read(signalPipe[0], &kind, 1) == 1) quit = quit || kind == 'q';
            if (quit) throw Quit{};
            return {};
        }

        unsigned char c = 0;
        if (!readByte(c, 0)) continue;
        if (c == 3) throw Quit{};
        if (c == 0x1b) {
            const int code = escapeCode();
            if (code != key::Resize) return {code, {}};
            continue;
        }
        if (c == '\r' || c == '\n') return {key::Enter, {}};
        if (c == 0x7F || c == 8) return {key::Backspace, {}};
        if (c < 0x20) continue;

        std::string text(1, static_cast<char>(c));
        for (int left = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0; left > 0; --left) {
            if (!readByte(c, 50)) break;
            text += static_cast<char>(c);
        }
        return {textCode(text), text};
    }
}

void Terminal::dropPendingKeys() { tcflush(STDIN_FILENO, TCIFLUSH); }
