#pragma once

#include <string>
#include <string_view>

namespace lixteen::util
{

// Escape KiCad S-expression double-quoted string literals safely:
// escapes '\\' and '\"' and normalizes raw CR/LF into spaces so output stays single-line valid S-expr.
inline std::string EscapeSexprString(std::string_view s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (const char ch : s)
    {
        if (ch == '\\' || ch == '"')
        {
            out.push_back('\\');
            out.push_back(ch);
        }
        else if (ch == '\r' || ch == '\n')
        {
            out.push_back(' ');
        }
        else
        {
            out.push_back(ch);
        }
    }
    return out;
}

}  // namespace lixteen::util
