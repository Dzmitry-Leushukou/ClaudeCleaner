#include "platform.h"
#include "text.h"

int keyFromText(const std::string& typed) {
    const std::string text = toLatinLayout(typed);
    if (text.size() != 1) return key::Other;
    const char c = text[0];
    if (c >= 'a' && c <= 'z') return c - 'a' + 'A';
    if (c >= 'A' && c <= 'Z') return c;
    if (c == ' ') return key::Space;
    if (c == '/' || c == '.') return key::Slash;
    return key::Other;
}
