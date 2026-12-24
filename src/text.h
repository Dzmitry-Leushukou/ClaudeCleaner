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

bool containsNoCase(std::string_view text, std::string_view what);

std::wstring toWide(std::string_view s);
std::string toUtf8(std::wstring_view s);

std::vector<std::string> wrap(std::string_view s, size_t width);
