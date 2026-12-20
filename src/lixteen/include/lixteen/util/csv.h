#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace lixteen::util
{

/// True when s is a plain decimal number such as -12.5, +3, 1e-3 (spreadsheet-safe).
inline bool IsPlainCsvNumber(std::string_view s)
{
    std::size_t i = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
    {
        ++i;
    }
    bool digits = false;
    bool dot    = false;
    for (; i < s.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (std::isdigit(c))
        {
            digits = true;
        }
        else if (c == '.' && !dot)
        {
            dot = true;
        }
        else
        {
            break;
        }
    }
    if (!digits)
    {
        return false;
    }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E'))
    {
        ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-'))
        {
            ++i;
        }
        bool expDigits = false;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])))
        {
            expDigits = true;
            ++i;
        }
        if (!expDigits)
        {
            return false;
        }
    }
    return i == s.size();
}

/// RFC 4180 CSV cell escaping plus spreadsheet formula-injection neutralisation: text cells that
/// start with = + - @ TAB or CR (e.g. "=HYPERLINK(...)" coming from remote part data) get a
/// leading apostrophe so Excel/WPS treat them as text. Plain numbers (-1.25) are left untouched
/// so pick-and-place coordinates stay machine-readable.
inline std::string EscapeCsvCell(std::string_view cell)
{
    std::string value(cell);
    if (!value.empty())
    {
        const char first = value.front();
        if ((first == '=' || first == '+' || first == '-' || first == '@' || first == '\t' || first == '\r') &&
            !IsPlainCsvNumber(value))
        {
            value.insert(value.begin(), '\'');
        }
    }
    bool needsQuote = false;
    for (const char ch : value)
    {
        if (ch == ',' || ch == '"' || ch == '\r' || ch == '\n')
        {
            needsQuote = true;
            break;
        }
    }
    if (!needsQuote)
    {
        return value;
    }
    std::string out;
    out.reserve(value.size() + 4);
    out.push_back('"');
    for (const char ch : value)
    {
        if (ch == '"')
        {
            out.push_back('"');
        }
        out.push_back(ch);
    }
    out.push_back('"');
    return out;
}

}  // namespace lixteen::util
