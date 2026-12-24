#include "platform.h"

#include <algorithm>
#include <stdexcept>

#include "lang.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace fs = std::filesystem;

static std::wstring toWide(std::string_view s) {
    const int size = static_cast<int>(s.size());
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), size, nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), size, w.data(), n);
    return w;
}

static std::string toUtf8(std::wstring_view s) {
    const int size = static_cast<int>(s.size());
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), size, nullptr, 0, nullptr, nullptr);
    std::string u(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), size, u.data(), n, nullptr, nullptr);
    return u;
}

fs::path envPath(const char* name) {
    const wchar_t* value = _wgetenv(toWide(name).c_str());
    return value ? fs::path(value) : fs::path{};
}

fs::path homeDir() { return envPath("USERPROFILE"); }

fs::path configDir() { return envPath("APPDATA"); }

bool processAlive(unsigned long pid) {
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED;
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
}

bool localTime(std::time_t time, std::tm& result) { return localtime_s(&result, &time) == 0; }

void prepareOutput() { SetConsoleOutputCP(CP_UTF8); }

bool isInteractive() {
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode)
        && GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode);
}

struct Terminal::State {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD inMode = 0;
    DWORD outMode = 0;
    wchar_t highSurrogate = 0;
};

Terminal::Terminal() : state_(std::make_unique<State>()) {
    auto& s = *state_;
    GetConsoleMode(s.in, &s.inMode);
    GetConsoleMode(s.out, &s.outMode);
    SetConsoleMode(s.in, (s.inMode | ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS)
                             & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT
                                 | ENABLE_VIRTUAL_TERMINAL_INPUT));
    if (!SetConsoleMode(s.out, s.outMode | ENABLE_PROCESSED_OUTPUT
                                   | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
        SetConsoleMode(s.in, s.inMode);
        throw std::runtime_error(tr("консоль не поддерживает управляющие последовательности",
                                    "the console does not support escape sequences"));
    }
    write("\x1b[?1049h\x1b[?25l\x1b[?7l");
}

Terminal::~Terminal() {
    write("\x1b[0m\x1b[?7h\x1b[?25h\x1b[?1049l");
    SetConsoleMode(state_->out, state_->outMode);
    SetConsoleMode(state_->in, state_->inMode);
}

void Terminal::write(std::string_view s) {
    const std::wstring w = toWide(s);
    DWORD done = 0;
    WriteConsoleW(state_->out, w.data(), static_cast<DWORD>(w.size()), &done, nullptr);
}

void Terminal::updateSize() {
    CONSOLE_SCREEN_BUFFER_INFO i{};
    if (!GetConsoleScreenBufferInfo(state_->out, &i)) return;
    const int w = std::max(20, i.srWindow.Right - i.srWindow.Left + 1);
    const int h = std::max(8, i.srWindow.Bottom - i.srWindow.Top + 1);
    if (w != width || h != height) write("\x1b[0m\x1b[2J");
    width = w;
    height = h;
}

static int keyCode(WORD vk) {
    if (vk >= 'A' && vk <= 'Z') return vk;
    switch (vk) {
        case VK_UP: return key::Up;
        case VK_DOWN: return key::Down;
        case VK_LEFT: return key::Left;
        case VK_RIGHT: return key::Right;
        case VK_PRIOR: return key::PageUp;
        case VK_NEXT: return key::PageDown;
        case VK_HOME: return key::Home;
        case VK_END: return key::End;
        case VK_RETURN: return key::Enter;
        case VK_ESCAPE: return key::Escape;
        case VK_BACK: return key::Backspace;
        case VK_DELETE: return key::Delete;
        case VK_SPACE: return key::Space;
        case VK_OEM_2:
        case VK_DIVIDE: return key::Slash;
        default: return key::Other;
    }
}

Key Terminal::readKey() {
    while (true) {
        INPUT_RECORD r;
        DWORD n = 0;
        if (!ReadConsoleInputW(state_->in, &r, 1, &n)) throw Quit{};
        if (r.EventType == WINDOW_BUFFER_SIZE_EVENT) return {};
        if (r.EventType != KEY_EVENT || !r.Event.KeyEvent.bKeyDown) continue;

        const auto& k = r.Event.KeyEvent;
        const WORD vk = k.wVirtualKeyCode;
        const bool ctrl = k.dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED);
        const bool alt = k.dwControlKeyState & (LEFT_ALT_PRESSED | RIGHT_ALT_PRESSED);
        const wchar_t c = k.uChar.UnicodeChar;
        if ((ctrl && vk == 'C') || (vk == 0 && c == 3)) throw Quit{};
        if ((vk == 0 && c < L' ') || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_CAPITAL
            || vk == VK_LWIN || vk == VK_RWIN || ctrl || alt)
            continue;

        if (IS_HIGH_SURROGATE(c)) {
            state_->highSurrogate = c;
            continue;
        }
        Key result{keyCode(vk), {}};
        if (IS_LOW_SURROGATE(c)) {
            if (state_->highSurrogate) result.text = toUtf8(std::wstring{state_->highSurrogate, c});
        } else if (c >= L' ' && c != 0x7F) {
            result.text = toUtf8(std::wstring_view(&c, 1));
        }
        state_->highSurrogate = 0;
        if (vk == 0) result.code = keyFromText(result.text);
        return result;
    }
}

void Terminal::dropPendingKeys() { FlushConsoleInputBuffer(state_->in); }
