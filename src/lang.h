#pragma once

enum class Lang { Ru, En };

Lang lang();
void loadLang();
bool setLang(Lang value);

inline const char* tr(const char* ru, const char* en) {
    return lang() == Lang::Ru ? ru : en;
}
