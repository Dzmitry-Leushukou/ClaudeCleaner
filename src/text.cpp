#include "text.h"

#include <algorithm>

static constexpr char32_t kBad = 0xFFFD;

static char32_t decode(std::string_view s, size_t& i) {
    const auto b = static_cast<unsigned char>(s[i++]);
    if (b < 0x80) return b;
    const int extra = b >= 0xF0 && b < 0xF5 ? 3 : b >= 0xE0 && b < 0xF0 ? 2
                    : b >= 0xC2 && b < 0xE0 ? 1 : 0;
    if (!extra || i + extra > s.size()) return kBad;
    char32_t c = b & (0x3F >> extra);
    for (int k = 0; k < extra; ++k) {
        const auto n = static_cast<unsigned char>(s[i + k]);
        if ((n & 0xC0) != 0x80) return kBad;
        c = (c << 6) | (n & 0x3F);
    }
    if ((extra == 2 && c < 0x800) || (extra == 3 && c < 0x10000)
        || (c >= 0xD800 && c < 0xE000) || c > 0x10FFFF)
        return kBad;
    i += extra;
    return c;
}

static size_t charWidth(char32_t c) {
    const auto in = [c](char32_t a, char32_t b) { return c >= a && c <= b; };
    if (in(0x0300, 0x036F) || in(0x200B, 0x200D) || in(0xFE00, 0xFE0F)) return 0;
    if (in(0x1100, 0x115F) || in(0x2E80, 0x303E) || in(0x3041, 0xA4CF)
        || in(0xAC00, 0xD7A3) || in(0xF900, 0xFAFF) || in(0xFE30, 0xFE6F)
        || in(0xFF00, 0xFF60) || in(0xFFE0, 0xFFE6) || in(0x1F300, 0x1F64F)
        || in(0x1F680, 0x1F6FF) || in(0x1F900, 0x1FAFF) || in(0x20000, 0x3FFFD)
        || c == 0x2705 || c == 0x274C || c == 0x2728)
        return 2;
    return 1;
}

std::string sanitize(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const size_t start = i;
        const char32_t c = decode(s, i);
        if (c == '\n') out += '\n';
        else if (c == '\t') out += "    ";
        else if (c < 0x20 || (c >= 0x7F && c < 0xA0)) continue;
        else if ((c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069)) continue;
        else if (c == kBad) out += "\xEF\xBF\xBD";
        else out += s.substr(start, i - start);
    }
    return out;
}

std::string oneLine(std::string_view text, size_t maxChars) {
    std::string s = sanitize(text);
    std::replace(s.begin(), s.end(), '\n', ' ');
    size_t chars = 0;
    for (size_t i = 0; i < s.size();) {
        if (chars++ == maxChars) return s.substr(0, i) + "...";
        decode(s, i);
    }
    return s;
}

std::string_view clip(std::string_view s, size_t width, size_t& used) {
    size_t i = 0;
    used = 0;
    while (i < s.size()) {
        size_t next = i;
        const size_t w = charWidth(decode(s, next));
        if (used + w > width) break;
        used += w;
        i = next;
    }
    return s.substr(0, i);
}

static std::string padding(std::string_view s, size_t width) {
    size_t used = 0;
    clip(s, std::string_view::npos, used);
    return std::string(width > used ? width - used : 0, ' ');
}

std::string padLeft(std::string_view s, size_t width) { return padding(s, width) + std::string(s); }
std::string padRight(std::string_view s, size_t width) { return std::string(s) + padding(s, width); }

static char32_t lower(char32_t c) {
    const auto in = [c](char32_t a, char32_t b) { return c >= a && c <= b; };
    if (in('A', 'Z') || (in(0xC0, 0xDE) && c != 0xD7) || in(0x0391, 0x03A9) || in(0x0410, 0x042F))
        return c + 32;
    if (in(0x0400, 0x040F)) return c + 80;
    if (in(0x0100, 0x012F) || in(0x0132, 0x0137) || in(0x014A, 0x0177) || in(0x0460, 0x0481)
        || in(0x048A, 0x04BF) || in(0x04D0, 0x052F) || in(0x1E00, 0x1E95) || in(0x1EA0, 0x1EFF))
        return c | 1;
    if ((in(0x0139, 0x0148) || in(0x0179, 0x017E) || in(0x04C1, 0x04CE)) && c % 2 == 1)
        return c + 1;
    return c;
}

static std::u32string lowerAll(std::string_view s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) out += lower(decode(s, i));
    return out;
}

std::string toLatinLayout(std::string_view s) {
    static constexpr std::u32string_view kRussian = U"йцукенгшщзфывапролдячсмить";
    static constexpr std::string_view kLatin = "qwertyuiopasdfghjklzxcvbnm";
    static_assert(kRussian.size() == kLatin.size());
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const size_t start = i;
        const size_t found = kRussian.find(lower(decode(s, i)));
        if (found == kRussian.npos) out += s.substr(start, i - start);
        else out += kLatin[found];
    }
    return out;
}

bool containsNoCase(std::string_view text, std::string_view what) {
    return lowerAll(text).find(lowerAll(what)) != std::u32string::npos;
}

std::vector<std::string> wrap(std::string_view s, size_t width) {
    width = std::max<size_t>(width, 2);
    std::vector<std::string> lines;
    while (true) {
        const size_t nl = s.find('\n');
        const std::string_view line = s.substr(0, nl);

        size_t start = 0, i = 0, used = 0, space = line.npos;
        while (i < line.size()) {
            size_t next = i;
            const char32_t c = decode(line, next);
            const size_t w = charWidth(c);
            if (used + w > width) {
                const bool atSpace = space != line.npos && space > start;
                const size_t end = atSpace ? space : i;
                lines.emplace_back(line.substr(start, end - start));
                start = i = atSpace ? space + 1 : end;
                used = 0;
                space = line.npos;
                continue;
            }
            if (c == ' ') space = i;
            used += w;
            i = next;
        }
        lines.emplace_back(line.substr(start));

        if (nl == s.npos) return lines;
        s.remove_prefix(nl + 1);
    }
}
