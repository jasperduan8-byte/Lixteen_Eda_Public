#pragma once

#include <cctype>
#include <string_view>

namespace lixteen::agent::sch_detail
{

inline bool TryParseTrailingInt(std::string_view text, int& out_val)
{
    if (text.empty())
    {
        return false;
    }
    int val = 0;
    for (const char c : text)
    {
        if (!std::isdigit(static_cast<unsigned char>(c)))
        {
            return false;
        }
        val = val * 10 + (c - '0');
    }
    out_val = val;
    return true;
}

}  // namespace lixteen::agent::sch_detail
