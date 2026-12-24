#pragma once
#include <filesystem>

bool isInteractive();

int runTui(const std::filesystem::path& claude);
