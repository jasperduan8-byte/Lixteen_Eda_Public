#pragma once

#include "lixteen/util/str.h"

#include <string>
#include <string_view>

namespace lixteen::util
{

inline std::string NormalizeNetKeyLower(std::string_view net_name)
{
    std::string s = ToLowerAscii(TrimAsciiView(net_name));
    if (!s.empty() && s.front() == '/')
    {
        s.erase(s.begin());
    }
    return s;
}

inline bool IsCanonicalGroundNetName(std::string_view net_name)
{
    const std::string s = NormalizeNetKeyLower(net_name);
    return s == "gnd" || s == "agnd" || s == "dgnd" || s == "pgnd" ||
           s == "vss" || s == "avss" || s == "dvss" || s == "earth";
}

inline bool LooksLikeGroundNetName(std::string_view net_name)
{
    if (IsCanonicalGroundNetName(net_name))
    {
        return true;
    }
    return NormalizeNetKeyLower(net_name).find("gnd") != std::string::npos;
}

inline bool IsPowerRailNetName(std::string_view net_name)
{
    if (IsCanonicalGroundNetName(net_name))
    {
        return false;
    }
    const std::string s = NormalizeNetKeyLower(net_name);
    if (s.empty())
    {
        return false;
    }
    return s.front() == '+' || s.front() == '-' ||
           s.rfind("vcc", 0) == 0 || s.rfind("vdd", 0) == 0 ||
           s.rfind("vbus", 0) == 0 || s.rfind("vsys", 0) == 0 ||
           s.rfind("vbat", 0) == 0 || s.rfind("vin", 0) == 0 ||
           s.rfind("vout", 0) == 0 || s.rfind("vcap", 0) == 0 ||
           s.find("3v3") != std::string::npos || s.find("5v") != std::string::npos ||
           s.find("12v") != std::string::npos || s.find("1v8") != std::string::npos;
}

inline bool LooksLikePowerOrGroundNetName(std::string_view net_name)
{
    const std::string u = ToUpperAscii(net_name);
    return u.find("VCC") != std::string::npos ||
           u.find("VDD") != std::string::npos ||
           u.find("VBUS") != std::string::npos ||
           u.find("VBAT") != std::string::npos ||
           u.find("AVDD") != std::string::npos ||
           u.find("DVDD") != std::string::npos ||
           u.find("GND") != std::string::npos ||
           u.find("VSS") != std::string::npos ||
           u.find("3V3") != std::string::npos ||
           u.find("5V") != std::string::npos ||
           u.find("12V") != std::string::npos ||
           u.find("1V8") != std::string::npos ||
           u.find("PWR") != std::string::npos;
}

inline bool IsSwitchingOrCriticalNetName(std::string_view net_name)
{
    const std::string s = NormalizeNetKeyLower(net_name);
    return s.find("osc") != std::string::npos || s.find("xtal") != std::string::npos ||
           s.find("_sw") != std::string::npos || s == "sw" ||
           s.find("bst") != std::string::npos || s.find("_fb") != std::string::npos || s == "fb" ||
           s.find("clk") != std::string::npos || s.find("sck") != std::string::npos ||
           s.find("rf") != std::string::npos;
}

}  // namespace lixteen::util
