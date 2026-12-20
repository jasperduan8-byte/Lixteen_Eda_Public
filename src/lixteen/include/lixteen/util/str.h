#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::util
{

inline std::string_view TrimAsciiView(std::string_view s)
{
    std::size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b])))
    {
        ++b;
    }
    std::size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
    {
        --e;
    }
    return s.substr(b, e - b);
}

inline std::string TrimAscii(std::string_view s)
{
    return std::string(TrimAsciiView(s));
}

inline std::string ToLowerAscii(std::string_view s)
{
    std::string out(s);
    for (char& ch : out)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

inline std::string ToUpperAscii(std::string_view s)
{
    std::string out(s);
    for (char& ch : out)
    {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return out;
}

inline bool EqualsInsensitiveAscii(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
        {
            return false;
        }
    }
    return true;
}

inline bool StartsWithInsensitiveAscii(std::string_view s, std::string_view prefix)
{
    return s.size() >= prefix.size() && EqualsInsensitiveAscii(s.substr(0, prefix.size()), prefix);
}

inline bool EndsWithInsensitiveAscii(std::string_view s, std::string_view suffix)
{
    return s.size() >= suffix.size() &&
           EqualsInsensitiveAscii(s.substr(s.size() - suffix.size()), suffix);
}

inline bool ContainsInsensitiveAscii(std::string_view haystack, std::string_view needle)
{
    if (needle.empty())
    {
        return true;
    }
    return ToLowerAscii(haystack).find(ToLowerAscii(needle)) != std::string::npos;
}

inline std::string StripLibPrefix(std::string_view raw)
{
    const std::size_t colon = raw.rfind(':');
    if (colon != std::string_view::npos && colon + 1 < raw.size())
    {
        return TrimAscii(raw.substr(colon + 1));
    }
    return TrimAscii(raw);
}

inline std::vector<std::string> SplitChar(std::string_view s, char delim)
{
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= s.size())
    {
        const std::size_t pos = s.find(delim, start);
        if (pos == std::string_view::npos)
        {
            out.emplace_back(s.substr(start));
            break;
        }
        out.emplace_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

inline std::string SanitizeToken(std::string_view raw, bool collapse_underscore = true)
{
    std::string out;
    out.reserve(raw.size());
    for (const unsigned char ch : raw)
    {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.')
        {
            out.push_back(static_cast<char>(ch));
        }
        else if (ch == ' ' || ch == '/' || ch == '\\' || ch == ':' || ch == ',')
        {
            if (!collapse_underscore || out.empty() || out.back() != '_')
            {
                out.push_back('_');
            }
        }
    }
    while (!out.empty() && (out.front() == '_' || out.front() == '-' || out.front() == '.'))
    {
        out.erase(out.begin());
    }
    while (!out.empty() && (out.back() == '_' || out.back() == '-' || out.back() == '.'))
    {
        out.pop_back();
    }
    return out;
}

}  // namespace lixteen::util
