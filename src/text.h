#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

std::string sanitize(std::string_view s);

std::string oneLine(std::string_view s, size_t maxChars);

std::string_view clip(std::string_view s, size_t width, size_t& used);

std::string padLeft(std::string_view s, size_t width);
std::string padRight(std::string_view s, size_t width);

std::string toLatinLayout(std::string_view s);
bool containsNoCase(std::string_view text, std::string_view what);

std::vector<std::string> wrap(std::string_view s, size_t width);
