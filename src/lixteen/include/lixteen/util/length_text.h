#pragma once

#include <charconv>
#include <cmath>
#include <string>
#include <string_view>

namespace lixteen::units
{
// The text in an editable cell can be parsed and saved even without a user edit.
// Choose the shortest fixed representation that round-trips the PCB nanometre.
inline std::string LengthText(double mm, bool mil)
{
    if (!std::isfinite(mm)) return {};
    const double nm = std::round(mm * 1e6);
    if (nm == 0.0) return "0";
    const double scale = mil ? 25400.0 : 1e6;
    const double value = nm / scale;
    char buf[64];
    for (int places = mil ? 2 : 3; places <= 6; ++places)
    {
        auto end = std::to_chars(buf, buf + sizeof(buf), value, std::chars_format::fixed, places);
        if (end.ec != std::errc{}) return {};
        double parsed = 0.0;
        if (std::from_chars(buf, end.ptr, parsed).ec != std::errc{}
            || std::round(parsed * scale) != nm)
            continue;
        while (end.ptr[-1] == '0') --end.ptr;
        if (end.ptr[-1] == '.') --end.ptr;
        return std::string(buf, end.ptr);
    }
    return {};
}
// A focused control can still carry its previous suffix after a toolbar unit switch.
inline bool ParseLengthText(std::string_view text, bool defaultMil, double& mm)
{
    constexpr auto spaces = " \t\r\n";
    const auto first = text.find_first_not_of(spaces);
    if (first == text.npos) return false;
    text = text.substr(first, text.find_last_not_of(spaces) + 1 - first);
    if (text.front() == '+') text.remove_prefix(1);
    double value = 0;
    const auto read = std::from_chars(text.data(), text.data() + text.size(), value);
    if (read.ec != std::errc{} || !std::isfinite(value)) return false;
    text.remove_prefix(read.ptr - text.data());
    if (!text.empty())
    {
        const auto pos = text.find_first_not_of(spaces);
        if (pos == text.npos) return false;
        text.remove_prefix(pos);
        if (text.size() > 4) return false;
        std::string suffix(text);
        for (char& c : suffix) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (suffix == "mm") defaultMil = false;
        else if (suffix == "mil" || suffix == "mils") defaultMil = true;
        else return false;
    }
    const double nm = value * (defaultMil ? 25400.0 : 1e6);
    if (!std::isfinite(nm)) return false;
    mm = std::round(nm) / 1e6;
    return true;
}
} // namespace lixteen::units
