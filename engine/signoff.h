#pragma once

// Does a macro end a QSO? True when its text has 73 as a word of its own ("TU 73", "73s",
// "73, GL"). Used by Auto log on the CW, RTTY, PSK, Olivia and MT63 tabs. A number that only
// contains 73 (14073, 5973, W73AB) does not count, nor does 73 inside a {placeholder}.

#include <cctype>
#include <string>

namespace signoff
{
inline bool has73(const std::string &text)
{
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; };
    const auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
    bool braces = false;
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '{')
            braces = true;
        else if (text[i] == '}')
            braces = false;
        if (braces || text.compare(i, 2, "73") != 0)
            continue;
        if (i > 0
            && (word(text[i - 1]) || text[i - 1] == '/' || (text[i - 1] == '.' && i > 1 && digit(text[i - 2]))))
            continue;
        size_t j = i + 2;
        if (j < text.size() && (text[j] == 's' || text[j] == 'S'))
            ++j; // 73s
        if (j < text.size()
            && (word(text[j]) || text[j] == '/' || (text[j] == '.' && j + 1 < text.size() && digit(text[j + 1]))))
            continue;
        return true;
    }
    return false;
}
} // namespace signoff
