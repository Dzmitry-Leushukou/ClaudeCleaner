#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

std::string sanitize(std::string_view s);

std::string oneLine(std::string_view s, size_t maxChars);

std::string fit(std::string_view s, size_t width);

std::vector<std::string> wrap(std::string_view s, size_t width);
