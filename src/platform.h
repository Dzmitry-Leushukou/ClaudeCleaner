#pragma once
#include <ctime>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

std::filesystem::path envPath(const char* name);
std::filesystem::path homeDir();
std::filesystem::path configDir();
bool processAlive(unsigned long pid);
bool localTime(std::time_t time, std::tm& result);
void prepareOutput();
bool isInteractive();

struct Quit {};

namespace key {
enum Code : int {
    Resize = 0,
    Up = 256,
    Down,
    Left,
    Right,
    PageUp,
    PageDown,
    Home,
    End,
    Enter,
    Escape,
    Backspace,
    Delete,
    Space,
    Slash,
    Other
};
}

struct Key {
    int code = key::Resize;
    std::string text;
};

int keyFromText(const std::string& typed);

class Terminal {
public:
    Terminal();
    ~Terminal();
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    void write(std::string_view s);
    void updateSize();
    Key readKey();
    void dropPendingKeys();

    int width = 80;
    int height = 25;

private:
    struct State;
    std::unique_ptr<State> state_;
};
