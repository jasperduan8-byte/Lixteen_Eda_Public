#include "lixteen/library/naming_standard.h"
#include "lixteen/util/sexpr.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace lixteen::library
{

namespace
{

using lixteen::util::ToLowerAscii;
using lixteen::util::ToUpperAscii;
using lixteen::util::TrimAscii;

std::pair<std::string, std::string> SplitLibAndName(std::string_view raw)
{
    const std::string trimmed = TrimAscii(raw);
    const std::size_t colon   = trimmed.rfind(':');
    if (colon != std::string::npos)
    {
        return {TrimAscii(trimmed.substr(0, colon)), TrimAscii(trimmed.substr(colon + 1))};
    }
    return {{}, trimmed};
}

std::string FmtCompactMm(double v)
{
    if (!std::isfinite(v) || v <= 0.0) return {};
    const double rounded = std::round(v * 100.0) / 100.0;
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.2f", rounded);
    std::string s(buf);
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

std::string FmtDim4(double v)
{
    if (!std::isfinite(v) || std::abs(v) < 1e-6) return "0";
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.4f", v);
    std::string s(buf);
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s.empty() ? "0" : s;
}

inline std::string SanitizeToken(std::string_view raw)
{
    return lixteen::util::SanitizeToken(raw, true);
}

inline std::string EscapeSexpr(std::string_view s)
{
    return lixteen::util::EscapeSexprString(s);
}

bool EndsWithNoCase(std::string_view s, std::string_view suffix)
{
    if (suffix.size() > s.size()) return false;
    const std::size_t off = s.size() - suffix.size();
    for (std::size_t i = 0; i < suffix.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(s[off + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i])))
        {
            return false;
        }
    }
    return true;
}

bool TryParseNumberAt(std::string_view s, std::size_t pos, double& outVal, std::size_t& outNext)
{
    if (pos >= s.size()) return false;
    std::size_t i = pos;
    bool hasDigit = false;
    bool hasDot   = false;
    if (s[i] == '+' || s[i] == '-') ++i;
    while (i < s.size())
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (std::isdigit(c))
        {
            hasDigit = true;
            ++i;
        }
        else if (s[i] == '.' && !hasDot)
        {
            hasDot = true;
            ++i;
        }
        else
        {
            break;
        }
    }
    if (!hasDigit) return false;
    const std::string sub(s.substr(pos, i - pos));
    char* endp = nullptr;
    const double v = std::strtod(sub.c_str(), &endp);
    if (!endp || endp == sub.c_str() || !std::isfinite(v)) return false;
    outVal  = v;
    outNext = i;
    return true;
}

int ParseIntAfterPrefix(std::string_view low, std::string_view prefix)
{
    std::size_t pos = low.find(prefix);
    while (pos != std::string_view::npos)
    {
        // Require token boundary before prefix
        const bool boundaryOk = (pos == 0) || !std::isalnum(static_cast<unsigned char>(low[pos - 1]));
        std::size_t i = pos + prefix.size();
        if (boundaryOk)
        {
            if (i < low.size() && (low[i] == '-' || low[i] == '_')) ++i;
            std::size_t j = i;
            while (j < low.size() && std::isdigit(static_cast<unsigned char>(low[j]))) ++j;
            if (j > i)
            {
                long long val = 0;
                for (std::size_t k = i; k < j; ++k)
                {
                    if (val > 1000000LL) break;
                    val = val * 10 + (low[k] - '0');
                }
                return static_cast<int>(val);
            }
        }
        pos = low.find(prefix, pos + 1);
    }
    return 0;
}

double ParsePitchFromName(std::string_view low)
{
    // Matches _P0.5, -P0.50, _P1.27mm, Pitch0.65, P2.54
    for (std::size_t i = 0; i + 1 < low.size(); ++i)
    {
        const bool isPitchLead =
            (low[i] == 'p' && (i == 0 || !std::isalpha(static_cast<unsigned char>(low[i - 1]))));
        if (!isPitchLead) continue;
        std::size_t numPos = i + 1;
        if (low.substr(i, 5) == "pitch") numPos = i + 5;
        if (numPos < low.size() && (low[numPos] == '_' || low[numPos] == '-')) ++numPos;
        double v = 0.0;
        std::size_t nxt = 0;
        if (TryParseNumberAt(low, numPos, v, nxt))
        {
            if (v >= 0.20 && v <= 10.50)
            {
                // Avoid matching e.g. "P16" (pin count) when followed by 'p' or integer >= 6 without decimal
                const bool hasDec = (low.substr(numPos, nxt - numPos).find('.') != std::string_view::npos);
                if (hasDec || v == 1.0 || v == 2.0 || v == 5.0 ||
                    (nxt + 2 <= low.size() && low.substr(nxt, 2) == "mm"))
                {
                    return v;
                }
            }
        }
    }
    return 0.0;
}

bool ParseWxHFromName(std::string_view low, double& outW, double& outH)
{
    // Case 1: EasyEDA style _L5.0-W5.0 or _W3.9-L4.9
    double lVal = 0.0, wVal = 0.0;
    for (std::size_t i = 0; i + 2 < low.size(); ++i)
    {
        if ((low[i] == '_' || low[i] == '-') && (low[i + 1] == 'l' || low[i + 1] == 'w'))
        {
            double v = 0.0;
            std::size_t nxt = 0;
            if (TryParseNumberAt(low, i + 2, v, nxt) && v >= 0.5 && v <= 80.0)
            {
                if (low[i + 1] == 'l') lVal = v;
                else wVal = v;
            }
        }
    }
    if (lVal > 0.0 && wVal > 0.0)
    {
        outW = std::min(wVal, lVal);
        outH = std::max(wVal, lVal);
        return true;
    }

    // Case 2: Standard WxH (e.g., 3.9x4.9, 5x5, 7x7mm, skipping 1x04/2x05 header counts)
    for (std::size_t i = 0; i < low.size(); ++i)
    {
        if (!std::isdigit(static_cast<unsigned char>(low[i]))) continue;
        if (i > 0 && (std::isalpha(static_cast<unsigned char>(low[i - 1])) &&
                      low[i - 1] != 'p' && low[i - 1] != 'c' && low[i - 1] != 'r' && low[i - 1] != 'l'))
        {
            continue;
        }
        double a = 0.0, b = 0.0;
        std::size_t afterA = 0, afterB = 0;
        if (!TryParseNumberAt(low, i, a, afterA)) continue;
        if (afterA >= low.size() || low[afterA] != 'x')
        {
            i = afterA;
            continue;
        }
        if (!TryParseNumberAt(low, afterA + 1, b, afterB))
        {
            i = afterA;
            continue;
        }
        // Skip header matrix like 1x04, 2x05, 01x04
        const std::string_view tokenBefore = (i >= 3) ? low.substr(i - 3, 3) : std::string_view{};
        const bool looksEp = (i >= 2 && low.substr(i - 2, 2) == "ep");
        if (looksEp)
        {
            i = afterB;
            continue;
        }
        if (tokenBefore.find("hdr") != std::string_view::npos ||
            low.find("pinheader") != std::string_view::npos ||
            low.find("conn_0") != std::string_view::npos)
        {
            i = afterB;
            continue;
        }
        if (a >= 0.8 && a <= 80.0 && b >= 0.8 && b <= 80.0)
        {
            outW = a;
            outH = b;
            return true;
        }
        i = afterB;
    }
    return false;
}

bool ParseEpFromName(std::string_view low, double& outEpW, double& outEpH)
{
    std::size_t epPos = low.find("ep");
    while (epPos != std::string_view::npos)
    {
        const bool boundaryOk = (epPos == 0) || !std::isalpha(static_cast<unsigned char>(low[epPos - 1]));
        if (boundaryOk)
        {
            std::size_t p = epPos + 2;
            if (p < low.size() && (low[p] == '_' || low[p] == '-')) ++p;
            double a = 0.0, b = 0.0;
            std::size_t afterA = 0, afterB = 0;
            if (TryParseNumberAt(low, p, a, afterA) && a >= 0.3 && a <= 40.0)
            {
                if (afterA < low.size() && low[afterA] == 'x' &&
                    TryParseNumberAt(low, afterA + 1, b, afterB) && b >= 0.3 && b <= 40.0)
                {
                    outEpW = a;
                    outEpH = b;
                    return true;
                }
                // Single dimension e.g. EP3.6 -> square 3.6x3.6
                outEpW = a;
                outEpH = a;
                return true;
            }
        }
        epPos = low.find("ep", epPos + 2);
    }
    return false;
}

std::string DetectChipImperialCode(std::string_view low)
{
    static constexpr const char* kCodes[] = {
        "01005", "0201", "0402", "0603", "0805", "1206", "1210", "1812", "2010", "2512"
    };
    for (const char* code : kCodes)
    {
        const std::size_t pos = low.find(code);
        if (pos == std::string_view::npos) continue;
        // Avoid matching metric "1608Metric" as 0805 etc., and require non-digit neighbors
        const bool leftOk  = (pos == 0) || !std::isdigit(static_cast<unsigned char>(low[pos - 1]));
        const std::size_t endPos = pos + std::char_traits<char>::length(code);
        const bool rightOk = (endPos >= low.size()) || !std::isdigit(static_cast<unsigned char>(low[endPos]));
        if (leftOk && rightOk) return code;
    }
    return {};
}

bool TryExtractSubExpr(std::string_view src, std::size_t openPos, std::string_view& outSlice, std::size_t& outEnd)
{
    if (openPos >= src.size() || src[openPos] != '(') return false;
    int  depth   = 0;
    bool inQuote = false;
    bool escaped = false;
    for (std::size_t i = openPos; i < src.size(); ++i)
    {
        const char ch = src[i];
        if (inQuote)
        {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') inQuote = false;
            continue;
        }
        if (ch == '"') inQuote = true;
        else if (ch == '(') ++depth;
        else if (ch == ')')
        {
            --depth;
            if (depth == 0)
            {
                outSlice = src.substr(openPos, i - openPos + 1);
                outEnd   = i + 1;
                return true;
            }
        }
    }
    return false;
}

std::vector<std::string> TokenizeFlatAtoms(std::string_view s)
{
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < s.size())
    {
        while (i < s.size() && (std::isspace(static_cast<unsigned char>(s[i])) || s[i] == '(' || s[i] == ')')) ++i;
        if (i >= s.size()) break;
        if (s[i] == '"')
        {
            ++i;
            std::string tok;
            while (i < s.size() && s[i] != '"')
            {
                if (s[i] == '\\' && i + 1 < s.size()) ++i;
                tok.push_back(s[i++]);
            }
            if (i < s.size() && s[i] == '"') ++i;
            out.push_back(std::move(tok));
        }
        else
        {
            std::string tok;
            while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i])) && s[i] != '(' && s[i] != ')')
            {
                tok.push_back(s[i++]);
            }
            out.push_back(std::move(tok));
        }
    }
    return out;
}

bool ExtractPairAfterKeyword(std::string_view expr, std::string_view kw, double& a, double& b)
{
    const std::string needle = "(" + std::string(kw) + " ";
    const std::size_t pos    = expr.find(needle);
    if (pos == std::string_view::npos) return false;
    std::string_view slice;
    std::size_t endPos = 0;
    if (!TryExtractSubExpr(expr, pos, slice, endPos)) return false;
    const auto toks = TokenizeFlatAtoms(slice);
    if (toks.size() < 3) return false;
    try
    {
        a = std::stod(toks[1]);
        b = std::stod(toks[2]);
        return std::isfinite(a) && std::isfinite(b);
    }
    catch (...)
    {
        return false;
    }
}

bool ExtractSingleAfterKeyword(std::string_view expr, std::string_view kw, double& a)
{
    const std::string needle = "(" + std::string(kw) + " ";
    const std::size_t pos    = expr.find(needle);
    if (pos == std::string_view::npos) return false;
    std::string_view slice;
    std::size_t endPos = 0;
    if (!TryExtractSubExpr(expr, pos, slice, endPos)) return false;
    const auto toks = TokenizeFlatAtoms(slice);
    if (toks.size() < 2) return false;
    try
    {
        a = std::stod(toks[1]);
        return std::isfinite(a);
    }
    catch (...)
    {
        return false;
    }
}

struct ParsedPadRect
{
    std::string number;
    std::string type;
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
    bool   isSmd = false;
    bool   isTht = false;
};

bool SegmentIntersectsExpandedRect(double x1, double y1, double x2, double y2,
                                   double rx, double ry, double rw, double rh, double margin)
{
    const double minX = rx - rw * 0.5 - margin;
    const double maxX = rx + rw * 0.5 + margin;
    const double minY = ry - rh * 0.5 - margin;
    const double maxY = ry + rh * 0.5 + margin;

    // Liang-Barsky line-box clipping
    const double dx = x2 - x1;
    const double dy = y2 - y1;
    double t0 = 0.0, t1 = 1.0;
    const double p[4] = {-dx, dx, -dy, dy};
    const double q[4] = {x1 - minX, maxX - x1, y1 - minY, maxY - y1};
    for (int i = 0; i < 4; ++i)
    {
        if (std::abs(p[i]) < 1e-9)
        {
            if (q[i] < 0.0) return false;
        }
        else
        {
            const double t = q[i] / p[i];
            if (p[i] < 0.0)
            {
                if (t > t1) return false;
                if (t > t0) t0 = t;
            }
            else
            {
                if (t < t0) return false;
                if (t < t1) t1 = t;
            }
        }
    }
    return t0 <= t1;
}

}  // namespace

std::string Model3dShapesDirForFpLib(std::string_view fp_lib_nick)
{
    const std::string nick = TrimAscii(fp_lib_nick);
    if (nick.rfind("LX_FP_", 0) == 0)
    {
        return "LX_3D_" + nick.substr(6) + ".3dshapes";
    }
    if (nick.empty())
    {
        return "LX_3D_User.3dshapes";
    }
    return nick + ".3dshapes";
}

std::vector<std::string> AllStandardFootprintLibNicks()
{
    return {
        kLxFpChip,
        kLxFpDiscrete,
        kLxFpIcDual,
        kLxFpIcQuad,
        kLxFpPowerInd,
        kLxFpConn,
        kLxFpCrystalSw,
        kLxFpUser,
    };
}

std::vector<std::string> AllStandardSymbolLibNicks()
{
    return {
        kLxSymPowerNet,
        kLxSymPassive,
        kLxSymDiscrete,
        kLxSymPowerIc,
        kLxSymMcuMpu,
        kLxSymAnalogLogic,
        kLxSymConnMech,
        kLxSymUser,
    };
}

std::string StandardFpLibNickForFamily(std::string_view package_family)
{
    const std::string fam =
        lixteen::contracts::NormalizeCanonicalPackageFamily(ToLowerAscii(TrimAscii(package_family)));
    if (fam == lixteen::contracts::kPkgFamChip) return kLxFpChip;
    if (fam == lixteen::contracts::kPkgFamSotSod) return kLxFpDiscrete;
    if (fam == lixteen::contracts::kPkgFamSoicTssop) return kLxFpIcDual;
    if (fam == lixteen::contracts::kPkgFamQfnQfp) return kLxFpIcQuad;
    if (fam == lixteen::contracts::kPkgFamPowerInd) return kLxFpPowerInd;
    if (fam == lixteen::contracts::kPkgFamConnector) return kLxFpConn;
    if (fam == lixteen::contracts::kPkgFamCrystalSw) return kLxFpCrystalSw;
    return kLxFpUser;
}

std::string StandardSymLibNickForCategory(std::string_view category)
{
    const std::string cat = NormalizePartCategory(category);
    const std::size_t sl  = cat.find('/');
    const std::string top = (sl == std::string::npos) ? cat : cat.substr(0, sl);
    if (top == lixteen::contracts::kCatResistor || top == lixteen::contracts::kCatCapacitor ||
        top == lixteen::contracts::kCatInductor)
        return kLxSymPassive;
    if (top == lixteen::contracts::kCatDiscrete) return kLxSymDiscrete;
    if (top == lixteen::contracts::kCatPowerIc) return kLxSymPowerIc;
    if (top == lixteen::contracts::kCatMcuMpu) return kLxSymMcuMpu;
    if (top == lixteen::contracts::kCatAnalogLogic || top == lixteen::contracts::kCatMemory ||
        top == lixteen::contracts::kCatSensor || top == lixteen::contracts::kCatOptoIsolator)
        return kLxSymAnalogLogic;
    if (top == lixteen::contracts::kCatConnectorMech || top == lixteen::contracts::kCatCrystalClock ||
        top == lixteen::contracts::kCatSwitchRelay || top == lixteen::contracts::kCatRfAntenna ||
        top == lixteen::contracts::kCatMotorAudio)
        return kLxSymConnMech;
    return kLxSymUser;
}

std::string NormalizePartCategory(std::string_view raw_category,
                                  std::string_view ref_or_symbol_hint,
                                  std::string_view value_hint)
{
    const std::string cat = ToLowerAscii(TrimAscii(raw_category));
    const std::string canonicalDirect = lixteen::contracts::NormalizeCanonicalCategoryKey(cat);
    if (canonicalDirect == lixteen::contracts::kCatResistor ||
        canonicalDirect == lixteen::contracts::kCatCapacitor ||
        canonicalDirect == lixteen::contracts::kCatInductor ||
        canonicalDirect == lixteen::contracts::kCatDiscrete ||
        canonicalDirect == lixteen::contracts::kCatPowerIc ||
        canonicalDirect == lixteen::contracts::kCatMcuMpu ||
        canonicalDirect == lixteen::contracts::kCatMemory ||
        canonicalDirect == lixteen::contracts::kCatAnalogLogic ||
        canonicalDirect == lixteen::contracts::kCatSensor ||
        canonicalDirect == lixteen::contracts::kCatCrystalClock ||
        canonicalDirect == lixteen::contracts::kCatSwitchRelay ||
        canonicalDirect == lixteen::contracts::kCatRfAntenna ||
        canonicalDirect == lixteen::contracts::kCatMotorAudio ||
        canonicalDirect == lixteen::contracts::kCatConnectorMech ||
        canonicalDirect == lixteen::contracts::kCatOptoIsolator)
    {
        return canonicalDirect;
    }
    if (cat == "custom" || cat.rfind("custom_", 0) == 0 || cat.rfind("cat_", 0) == 0) return cat;
    // Preserve explicit hierarchical subcategory codes like "memory/ddr", "sensor/ir_detector", "power_ic/load_switch"
    if (cat.find('/') != std::string::npos && cat.find(' ') == std::string::npos) return cat;

    // Infer accurately from raw_category + symbol name + value + description + reference/footprint hints
    std::string symLow = ToLowerAscii(TrimAscii(SplitLibAndName(ref_or_symbol_hint).second));
    const std::string valLow = ToLowerAscii(TrimAscii(value_hint));
    if (symLow.empty() && !cat.empty())
    {
        const std::size_t sp = cat.find_first_of(" \t\r\n");
        symLow = (sp == std::string::npos) ? cat : cat.substr(0, sp);
    }
    const std::string allLow = cat + " " + symLow + " " + valLow;

    auto hasAny = [&](std::initializer_list<const char*> needles) -> bool {
        for (const char* nd : needles)
        {
            if (allLow.find(nd) != std::string::npos) return true;
        }
        return false;
    };

    // 1. Crystals / Oscillators / Clocks
    if (symLow == "y" || symLow == "x" || symLow.rfind("xtal", 0) == 0 ||
        hasAny({"crystal", "xtal", "oscillator", "resonator", "tcxo", "vcxo", "si5351", "晶振", "晶体", "时钟"}))
    {
        return "crystal_clock";
    }

    // 2. Switches, Buttons & Relays
    if (symLow == "sw" || symLow.rfind("sw_", 0) == 0 ||
        hasAny({"tact", "pushbutton", "slide switch", "dip switch", "relay", "按键", "开关", "继电器"}))
    {
        return "switch_relay";
    }

    // 3. RF & Antennas
    if (symLow.rfind("ant", 0) == 0 ||
        hasAny({"antenna", "pcb board antenna", "balun", "saw filter", "rf_fe", "ipex", "u.fl", "天线", "射频", "巴伦"}))
    {
        return "rf_antenna";
    }

    // 4. Motor Drivers, Motors & Audio
    if (hasAny({"drv88", "tb6612", "a4988", "tmc22", "motor", "servo", "buzzer", "speaker", "microphone",
                "马达", "电机", "舵机", "蜂鸣器", "扬声器"}))
    {
        return "motor_audio";
    }

    // 5. Optocouplers & Digital Isolators
    if (hasAny({"optocoupler", "optoisolator", "pc817", "el817", "tlp", "adum", "iso7", "digital isolator",
                "光耦", "隔离器"}))
    {
        return "opto_isolator";
    }

    // 6. Connectors, B2B/FPC, Mechanical
    if (symLow == "j" || symLow == "p" || symLow == "con" || symLow == "cn" ||
        symLow.rfind("df40", 0) == 0 || symLow.rfind("df56", 0) == 0 ||
        symLow.rfind("fh12", 0) == 0 || symLow.rfind("fh34", 0) == 0 || symLow.rfind("hc-", 0) == 0 ||
        symLow.rfind("conn", 0) == 0 || symLow.rfind("hdr", 0) == 0 || symLow.rfind("jst", 0) == 0 ||
        symLow.rfind("molex", 0) == 0 || symLow.rfind("tp_", 0) == 0 ||
        hasAny({"connector", "header", "pinheader", "pinsocket", "receptacle", "board-to-board", "btb",
                "hirose", "fpc", "ffc", "gold finger", "usb_c", "type-c", "hdmi", "rj45", "sd_card", "tf_card", "sim_",
                "testpoint", "mountinghole",
                "连接器", "排针", "排母", "金手指", "插座", "测试点"}) ||
        (hasAny({"male", "female"}) && hasAny({"0.3mm", "0.4mm", "0.5mm", "0.8mm", "1.0mm", "1.25mm", "2.0mm", "2.54mm"})))
    {
        return "connector_mech";
    }

    // 7. Discrete semiconductors (Diodes, Schottky, Zener, TVS/ESD, LEDs, MOSFETs, BJTs)
    if (symLow == "d" || symLow == "q" || symLow == "led" ||
        symLow.rfind("d_", 0) == 0 || symLow.rfind("q_", 0) == 0 ||
        symLow.rfind("1n4", 0) == 0 || symLow.rfind("1n5", 0) == 0 ||
        symLow.rfind("b58", 0) == 0 || symLow.rfind("ss1", 0) == 0 ||
        symLow.rfind("ss2", 0) == 0 || symLow.rfind("ss3", 0) == 0 ||
        symLow.rfind("ss5", 0) == 0 || symLow.rfind("bat54", 0) == 0 ||
        symLow.rfind("ao34", 0) == 0 || symLow.rfind("si23", 0) == 0 ||
        symLow.rfind("bss138", 0) == 0 || symLow.rfind("2n700", 0) == 0 ||
        symLow.rfind("mmbt", 0) == 0 || symLow.rfind("pesd", 0) == 0 ||
        hasAny({"diode", "schottky", "zener", "tvs", "esd", "mosfet", "nmos", "pmos", "bjt",
                "transistor", "rectifier", "varistor", "sod-123", "sod123", "sod-323", "sod-523",
                "do-214", "led", "二极管", "肖特基", "稳压管", "三极管", "发光"}))
    {
        return "discrete";
    }

    // Helper: detect numeric physical passive units (e.g. 100nF / 10uF / 22pF, 4.7uH / 100nH)
    auto hasNumericUnit = [&](std::initializer_list<const char*> units) -> bool {
        for (const char* u : units)
        {
            const std::size_t ulen = std::char_traits<char>::length(u);
            std::size_t pos = 0;
            while ((pos = allLow.find(u, pos)) != std::string::npos)
            {
                const bool prevDigit = (pos > 0 && std::isdigit(static_cast<unsigned char>(allLow[pos - 1])));
                const bool nextAlpha = (pos + ulen < allLow.size() && std::isalpha(static_cast<unsigned char>(allLow[pos + ulen])));
                if (prevDigit && !nextAlpha) return true;
                pos += ulen;
            }
        }
        return false;
    };

    // 8. Inductors & Ferrite Beads (before resistor so "600R bead" classifies as inductor!)
    if (symLow == "l" || symLow == "fb" || symLow == "ind" ||
        symLow.rfind("l_", 0) == 0 || symLow.rfind("fb_", 0) == 0 || symLow.rfind("fb", 0) == 0 ||
        symLow.rfind("ind_", 0) == 0 || symLow.ends_with("_ind") || symLow.ends_with("-ind") ||
        (!symLow.empty() && symLow[0] == 'l' && symLow.size() > 1 && std::isdigit(static_cast<unsigned char>(symLow[1]))) ||
        hasNumericUnit({"nh", "uh", "mh"}) ||
        hasAny({"ferrite", "bead", "inductor", "choke", "磁珠", "电感"}))
    {
        return "inductor";
    }

    // 9. Capacitors (also catches AD names like Cap / AD_Cap / Cap_Pol and values like 100nF / 10uF / 22pF)
    if (symLow == "c" || symLow == "cap" ||
        symLow.rfind("c_", 0) == 0 || symLow.rfind("cp_", 0) == 0 ||
        symLow.rfind("cap_", 0) == 0 || symLow.rfind("cap-", 0) == 0 ||
        symLow.ends_with("_cap") || symLow.ends_with("-cap") ||
        (!symLow.empty() && symLow[0] == 'c' && symLow.size() > 1 && std::isdigit(static_cast<unsigned char>(symLow[1]))) ||
        hasNumericUnit({"pf", "nf", "uf"}) ||
        hasAny({"capacitor", "mlcc", "ceramic", "tantalum", "electrolytic", "x7r", "x5r", "c0g", "np0",
                "电容", "陶瓷电容", "电解电容", "钽电容"}))
    {
        return "capacitor";
    }

    // 10. Resistors (also catches 0R5_0402, 4K7, 10K_0402, AD_Res, "0R±5%0402RC1/16W"!)
    auto looksLikeResistorValue = [](const std::string& tok) -> bool {
        if (tok.size() < 2 || !std::isdigit(static_cast<unsigned char>(tok[0]))) return false;
        std::size_t i = 0;
        while (i < tok.size() && (std::isdigit(static_cast<unsigned char>(tok[i])) || tok[i] == '.')) ++i;
        if (i == 0 || i >= tok.size()) return false;
        const char u = tok[i];
        if (u != 'r' && u != 'k' && u != 'm') return false;
        return (i + 1 == tok.size()) || std::isdigit(static_cast<unsigned char>(tok[i + 1])) || tok[i + 1] == '_';
    };
    if (symLow == "r" || symLow.rfind("r_", 0) == 0 || symLow.rfind("res", 0) == 0 ||
        symLow.ends_with("_res") || symLow.ends_with("-res") ||
        (!symLow.empty() && symLow[0] == 'r' && symLow.size() > 1 && std::isdigit(static_cast<unsigned char>(symLow[1]))) ||
        looksLikeResistorValue(symLow) ||
        hasAny({"resistor", "ohm", "rc1/16w", "rc1/10w", "1/16w", "1/10w", "1/8w", "1/4w", "0r±", "电阻"}))
    {
        return "resistor";
    }

    // 11. Memory (DDR / LPDDR / eMMC / NOR/NAND Flash / EEPROM / FRAM)
    if (hasAny({"lpddr", "ddr3", "ddr4", "ddr5", "sdram", "sram", "psram", "emmc", "ufs",
                "nor flash", "nand flash", "w25q", "gd25q", "mx25", "at24c", "eeprom", "fram",
                "存储器", "闪存", "内存"}))
    {
        return "memory";
    }

    // 12. Sensors & Optical/IR Detectors
    if (hasAny({"sensor", "detector", "cmos image", "ov56", "sc22", "imx3", "imx4", "imx5",
                "infrared", "lowlight", "pir", "imu", "mpu6050", "bmi", "bme", "sht3", "ina219", "hall",
                "传感器", "探测器", "微光", "白光", "红外", "陀螺仪"}))
    {
        return "sensor";
    }

    // 13. MCU / MPU / FPGA / SoC
    if (hasAny({"stm32", "gd32", "esp32", "esp8266", "rp2040", "nrf52", "nrf53", "tm4c", "msp430",
                "atmega", "attiny", "ch32", "hk32", "apm32", "mm32", "rv1126", "rv1106", "rk35", "imx6", "imx8",
                "xc7", "ep4c", "zynq", "gowin", "efinix", "lattice",
                "fpga", "cpld", "mcu", "mpu", "soc", "cortex", "risc-v", "xtensa", "microcontroller",
                "单片机", "处理器"}))
    {
        return "mcu_mpu";
    }

    // 14. Power ICs (LDO, DC-DC Buck/Boost, Load Switch, Charge Pump, Reset Supervisor, Charger/BMS, PMIC)
    if (hasAny({"ams1117", "lm1117", "tps5", "tps6", "tps7", "tps229", "tps38", "me6211", "xc6206", "rt9013", "mp15",
                "mp23", "mp24", "sy80", "sy81", "sy6280", "bq25", "bq24", "tp4056", "lm2596", "xl40", "max809",
                "buck", "boost", "ldo", "dcdc", "dc-dc", "pmic", "regulator", "charger",
                "load switch", "charge pump", "supervisor", "reset ic", "bms",
                "稳压", "降压", "升压", "电源", "充电", "功率开关", "电荷泵", "复位", "电池管理"}))
    {
        return "power_ic";
    }

    if (cat == "basic") return "resistor";
    return "analog_logic";
}

std::string ExtractFootprintDensityTier(std::string_view fp_or_fpid)
{
    const auto [lib, name] = SplitLibAndName(fp_or_fpid);
    (void)lib;
    if (EndsWithNoCase(name, "_HD") || EndsWithNoCase(name, "-HD") ||
        EndsWithNoCase(name, "_Compact") || EndsWithNoCase(name, "_Dense"))
    {
        return "HD";
    }
    if (EndsWithNoCase(name, "_HS") || EndsWithNoCase(name, "-HS") ||
        EndsWithNoCase(name, "_HandSolder") || EndsWithNoCase(name, "_Handsoldering"))
    {
        return "HS";
    }
    // IPC-7351 single-letter trailing density tag (_L / _M / _N) when preceded by underscore & >= 4 chars
    if (name.size() >= 4 && name[name.size() - 2] == '_')
    {
        const char last = static_cast<char>(std::toupper(static_cast<unsigned char>(name.back())));
        if (last == 'L') return "HD";
        if (last == 'M') return "HS";
        if (last == 'N') return "N";
    }
    return "N";
}

std::string StripFootprintDensitySuffix(std::string_view fp_or_fpid)
{
    auto [lib, name] = SplitLibAndName(fp_or_fpid);
    static constexpr const char* kSuffixes[] = {
        "_Handsoldering", "_HandSolder", "_Compact", "_Dense",
        "_HD", "-HD", "_HS", "-HS"
    };
    bool stripped = true;
    while (stripped && !name.empty())
    {
        stripped = false;
        for (const char* suf : kSuffixes)
        {
            const std::size_t slen = std::char_traits<char>::length(suf);
            if (name.size() > slen && EndsWithNoCase(name, suf))
            {
                name.erase(name.size() - slen);
                stripped = true;
                break;
            }
        }
        if (!stripped && name.size() >= 4 && name[name.size() - 2] == '_')
        {
            const char last = static_cast<char>(std::toupper(static_cast<unsigned char>(name.back())));
            // Do NOT strip connector orientation _V / _H! Only strip IPC density _L / _N / _M.
            if (last == 'L' || last == 'N' || last == 'M')
            {
                name.erase(name.size() - 2);
                stripped = true;
            }
        }
    }
    return lib.empty() ? name : (lib + ":" + name);
}

std::string ApplyFootprintDensitySuffix(std::string_view fp_or_fpid, std::string_view target_tier)
{
    const std::string base = StripFootprintDensitySuffix(fp_or_fpid);
    if (base.empty()) return {};
    const std::string tier = ToUpperAscii(TrimAscii(target_tier));
    if (tier == "HD" || tier == "L") return base + "_HD";
    if (tier == "HS" || tier == "M") return base + "_HS";
    return base;
}

std::string NormalizeBomBasePackage(std::string_view raw_fp, bool compact_jlcpcb_badge)
{
    const std::string noDensity = StripFootprintDensitySuffix(raw_fp);
    if (noDensity.empty()) return {};
    const auto [lib, rawStem] = SplitLibAndName(noDensity);
    (void)lib;
    const auto stdFp = NormalizeFootprintNameToLixteenStandard(noDensity);
    const std::string baseName = stdFp.base_fp_name.empty() ? rawStem : stdFp.base_fp_name;

    // For 2-pin chip passives (0201/0402/0603/0805/1206/2512), normalize to the pure imperial package code
    // so "0603", "C_0603", "C_0603_HD", "LX_FP_Chip:C_0603", and "Capacitor_SMD:C_0603_1608Metric"
    // all produce the exact same BOM grouping key.
    const std::string low      = ToLowerAscii(baseName);
    // Combo multi-package solder jumpers mount the larger primary chip SKU in BOM (e.g. 0402_0603 -> 0603)
    if (low.find("jumper") != std::string::npos)
    {
        if (low.find("0805_1206") != std::string::npos) return "1206";
        if (low.find("0603_0805") != std::string::npos) return "0805";
        if (low.find("0402_0603") != std::string::npos) return "0603";
    }
    const std::string chipCode = DetectChipImperialCode(low);
    if (!chipCode.empty() &&
        (low.rfind("r_", 0) == 0 || low.rfind("c_", 0) == 0 || low.rfind("l_", 0) == 0 ||
         low.rfind("led_", 0) == 0 || low.rfind("d_", 0) == 0 || low == chipCode))
    {
        return chipCode;
    }

    if (!compact_jlcpcb_badge)
    {
        return baseName;
    }

    // Compact badge for JLCPCB SMT BOM (still 100% density-agnostic!)
    if (low.rfind("sot-", 0) == 0 || low.rfind("sod-", 0) == 0 ||
        low == "sma" || low == "smb" || low == "smc")
    {
        return ToUpperAscii(baseName);
    }
    if (low.rfind("soic-", 0) == 0 || low.rfind("tssop-", 0) == 0 || low.rfind("msop-", 0) == 0 ||
        low.rfind("qfn-", 0) == 0 || low.rfind("dfn-", 0) == 0 || low.rfind("lqfp-", 0) == 0 ||
        low.rfind("tqfp-", 0) == 0 || low.rfind("bga-", 0) == 0)
    {
        if (baseName == "SOIC-8_3.9x4.9_P1.27") return "SOIC-8";
        if (baseName == "SOIC-16_3.9x9.9_P1.27") return "SOIC-16";
        if (baseName == "TSSOP-16_4.4x5_P0.65") return "TSSOP-16";
        if (baseName == "TSSOP-20_4.4x6.5_P0.65") return "TSSOP-20";
        return baseName;
    }
    return baseName;
}

std::string ExtractBomElectricalRatingKey(std::string_view value, std::string_view specs)
{
    // Combine value + specs and extract canonical electrical qualifiers that distinguish physical parts:
    // Voltage rating (e.g. 6.3V, 10V, 16V, 25V, 50V, 100V), Dielectric (C0G/NP0/X7R/X5R/Y5V),
    // Tolerance (0.1%/1%/5%/10%/20%), Saturation current (e.g. 2.5A, 5A).
    const std::string combined = ToLowerAscii(std::string(value) + " " + std::string(specs));

    std::string voltageTok;
    std::string dielectricTok;
    std::string tolTok;
    std::string currentTok;

    // 1. Dielectric
    if (combined.find("c0g") != std::string::npos || combined.find("np0") != std::string::npos) dielectricTok = "c0g";
    else if (combined.find("x7r") != std::string::npos) dielectricTok = "x7r";
    else if (combined.find("x5r") != std::string::npos) dielectricTok = "x5r";
    else if (combined.find("x7s") != std::string::npos) dielectricTok = "x7s";
    else if (combined.find("x6s") != std::string::npos) dielectricTok = "x6s";
    else if (combined.find("y5v") != std::string::npos) dielectricTok = "y5v";
    else if (combined.find("tant") != std::string::npos || combined.find("钽") != std::string::npos) dielectricTok = "tant";

    // 2. Scan numeric tokens with unit suffix
    for (std::size_t i = 0; i < combined.size(); ++i)
    {
        if (!std::isdigit(static_cast<unsigned char>(combined[i]))) continue;
        if (i > 0 && std::isalnum(static_cast<unsigned char>(combined[i - 1]))) continue;
        double v = 0.0;
        std::size_t nxt = 0;
        if (!TryParseNumberAt(combined, i, v, nxt)) continue;
        if (nxt >= combined.size()) break;

        // Rated voltage: e.g. 16v, 50v, 6.3v, 1kv (ignore "3.3v" regulator output when part value itself is a chip name?
        // Actually for BOM grouping, two parts with same value & same specs produce identical key regardless!)
        if (combined[nxt] == 'v' && (nxt + 1 >= combined.size() || !std::isalpha(static_cast<unsigned char>(combined[nxt + 1]))))
        {
            if (voltageTok.empty() && v >= 1.0 && v <= 5000.0)
            {
                voltageTok = FmtCompactMm(v) + "v";
            }
        }
        else if (nxt + 1 < combined.size() && combined[nxt] == 'k' && combined[nxt + 1] == 'v')
        {
            if (voltageTok.empty() && v >= 0.1 && v <= 50.0)
            {
                voltageTok = FmtCompactMm(v * 1000.0) + "v";
            }
        }
        else if (combined[nxt] == '%')
        {
            if (tolTok.empty() && v >= 0.01 && v <= 50.0)
            {
                tolTok = FmtCompactMm(v) + "%";
            }
        }
        else if (combined[nxt] == 'a' && (nxt + 1 >= combined.size() || !std::isalpha(static_cast<unsigned char>(combined[nxt + 1]))))
        {
            if (currentTok.empty() && v >= 0.05 && v <= 200.0)
            {
                currentTok = FmtCompactMm(v) + "a";
            }
        }
        i = nxt;
    }

    std::string key;
    auto appendTok = [&](const std::string& tok)
    {
        if (tok.empty()) return;
        if (!key.empty()) key.push_back('|');
        key += tok;
    };
    appendTok(voltageTok);
    appendTok(dielectricTok);
    appendTok(tolTok);
    appendTok(currentTok);
    return key;
}

StandardizedFootprintName NormalizeFootprintNameToLixteenStandard(
    std::string_view raw_name_or_fpid,
    std::string_view ref_or_category_hint,
    int              hint_pin_count,
    double           hint_pitch_mm,
    double           hint_body_w_mm,
    double           hint_body_h_mm,
    double           hint_ep_w_mm,
    double           hint_ep_h_mm,
    std::string_view hint_mount_type)
{
    StandardizedFootprintName out;
    out.density_tier = ExtractFootprintDensityTier(raw_name_or_fpid);

    const std::string strippedFull   = StripFootprintDensitySuffix(raw_name_or_fpid);
    const auto [origLib, rawName]    = SplitLibAndName(strippedFull);
    const std::string low            = ToLowerAscii(rawName);
    const std::string origLibLow     = ToLowerAscii(origLib);
    const std::string hintLow        = ToLowerAscii(TrimAscii(ref_or_category_hint));
    const std::string mountUp        = ToUpperAscii(TrimAscii(hint_mount_type));

    auto finalize = [&](std::string libNick, std::string baseName, std::string family, bool reusable)
    {
        out.lib_nick        = std::move(libNick);
        out.base_fp_name    = std::move(baseName);
        out.package_family  = std::move(family);
        out.is_reusable_std = reusable;
        out.fp_name         = ApplyFootprintDensitySuffix(out.base_fp_name, out.density_tier);
        out.full_fpid       = out.lib_nick + ":" + out.fp_name;
        out.model_3d_uri    = "${KICAD10_3DMODEL_DIR}/" + Model3dShapesDirForFpLib(out.lib_nick) + "/" +
                              out.base_fp_name + ".step";
        return out;
    };

    if (rawName.empty())
    {
        return finalize(kLxFpUser, "SPEC_Custom_FP", "conn", false);
    }

    // 1. Already standardized Lixteen MOD_ / SPEC_
    if (low.rfind("mod_", 0) == 0 || low.rfind("spec_", 0) == 0)
    {
        return finalize(origLib.rfind("LX_FP_", 0) == 0 ? origLib : std::string(kLxFpUser),
                        SanitizeToken(rawName), "conn", false);
    }

    // 1a. Close-gap 0R / Multi-package Solder Jumper Footprints (preserve dedicated close-gap geometry!)
    if (low.find("jumper") != std::string::npos || low.rfind("r_jmp", 0) == 0 ||
        low.rfind("jmp-", 0) == 0 || low.rfind("jmp_", 0) == 0)
    {
        if (low.find("0402_0603") != std::string::npos || low.find("0402/0603") != std::string::npos) return finalize(kLxFpChip, "R_Jumper_0402_0603", "chip", true);
        if (low.find("0603_0805") != std::string::npos || low.find("0603/0805") != std::string::npos) return finalize(kLxFpChip, "R_Jumper_0603_0805", "chip", true);
        if (low.find("0805_1206") != std::string::npos || low.find("0805/1206") != std::string::npos) return finalize(kLxFpChip, "R_Jumper_0805_1206", "chip", true);
        if (low.find("0201") != std::string::npos) return finalize(kLxFpChip, "R_Jumper_0201", "chip", true);
        if (low.find("0402") != std::string::npos) return finalize(kLxFpChip, "R_Jumper_0402", "chip", true);
        if (low.find("0805") != std::string::npos) return finalize(kLxFpChip, "R_Jumper_0805", "chip", true);
        if (low.find("1206") != std::string::npos) return finalize(kLxFpChip, "R_Jumper_1206", "chip", true);
        return finalize(kLxFpChip, "R_Jumper_0603", "chip", true);
    }

    if (low == "cb_elec_4x5.4" || low == "cb_elec_4x5.8")
        return finalize(kLxFpChip, "CB_Elec_" + low.substr(8), "chip", true);

    // 1b. Polarized SMD Capacitors (Electrolytic D4..D10 & Tantalum Case A/B/C/D)
    if (low.find("cp_elec") != std::string::npos ||
        ((hintLow.find("cap") != std::string::npos || low.find("elec") != std::string::npos) &&
         (low.find("4x5.4") != std::string::npos || low.find("5x5.4") != std::string::npos ||
          low.find("6.3x5.4") != std::string::npos || low.find("6.3x7.7") != std::string::npos ||
          low.find("8x10.5") != std::string::npos || low.find("10x10.5") != std::string::npos ||
          low.find("d6.3") != std::string::npos)))
    {
        if (low.find("10x10") != std::string::npos) return finalize(kLxFpChip, "CP_Elec_10x10.5", "chip", true);
        if (low.find("8x10") != std::string::npos)  return finalize(kLxFpChip, "CP_Elec_8x10.5", "chip", true);
        if (low.find("6.3x7.7") != std::string::npos) return finalize(kLxFpChip, "CP_Elec_6.3x7.7", "chip", true);
        if (low.find("5x5.4") != std::string::npos) return finalize(kLxFpChip, "CP_Elec_5x5.4", "chip", true);
        if (low.find("4x5.4") != std::string::npos) return finalize(kLxFpChip, "CP_Elec_4x5.4", "chip", true);
        return finalize(kLxFpChip, "CP_Elec_6.3x5.4", "chip", true);
    }
    if (low.find("cp_tant") != std::string::npos ||
        low.find("case-a") != std::string::npos || low.find("case_a") != std::string::npos ||
        low.find("case-b") != std::string::npos || low.find("case_b") != std::string::npos ||
        low.find("case-c") != std::string::npos || low.find("case_c") != std::string::npos ||
        low.find("case-d") != std::string::npos || low.find("case_d") != std::string::npos ||
        ((hintLow.find("cap") != std::string::npos || low.find("tant") != std::string::npos) &&
         (low.find("3216") != std::string::npos || low.find("3528") != std::string::npos ||
          low.find("6032") != std::string::npos || low.find("7343") != std::string::npos) &&
         low.find("1206") == std::string::npos))
    {
        if (low.find("7343") != std::string::npos || low.find("cased") != std::string::npos || low.find("case-d") != std::string::npos || low.find("case_d") != std::string::npos)
            return finalize(kLxFpChip, "CP_Tant_CaseD_7343", "chip", true);
        if (low.find("6032") != std::string::npos || low.find("casec") != std::string::npos || low.find("case-c") != std::string::npos || low.find("case_c") != std::string::npos)
            return finalize(kLxFpChip, "CP_Tant_CaseC_6032", "chip", true);
        if (low.find("3528") != std::string::npos || low.find("caseb") != std::string::npos || low.find("case-b") != std::string::npos || low.find("case_b") != std::string::npos)
            return finalize(kLxFpChip, "CP_Tant_CaseB_3528", "chip", true);
        return finalize(kLxFpChip, "CP_Tant_CaseA_3216", "chip", true);
    }

    // 2. Mechanical / TestPoint / MountingHole
    if (low.find("mountinghole") != std::string::npos || low.rfind("mh_", 0) == 0 || low.rfind("mh-", 0) == 0)
    {
        double dia = 3.2;
        if (low.find("m2.5") != std::string::npos || low.find("2.7") != std::string::npos) dia = 2.7;
        else if (low.find("m2") != std::string::npos || low.find("2.2") != std::string::npos) dia = 2.2;
        else if (low.find("m4") != std::string::npos || low.find("4.3") != std::string::npos) dia = 4.3;
        const std::string mTag = (dia <= 2.3) ? "M2" : ((dia <= 2.8) ? "M2.5" : ((dia <= 3.5) ? "M3" : "M4"));
        const std::string pth  = (low.find("pad") != std::string::npos || (low.find("pth") != std::string::npos && low.find("npth") == std::string::npos)) ? "PTH" : "NPTH";
        return finalize(kLxFpCrystalSw, "MH_" + mTag + "_D" + FmtCompactMm(dia) + "_" + pth, "crystal_sw", true);
    }
    if (low.find("testpoint") != std::string::npos || low.rfind("tp_", 0) == 0 || low == "tp")
    {
        double dia = 1.0;
        if (low.find("1.5") != std::string::npos) dia = 1.5;
        else if (low.find("2.0") != std::string::npos || low.find("2mm") != std::string::npos) dia = 2.0;
        else if (low.find("0.8") != std::string::npos) dia = 0.8;
        return finalize(kLxFpCrystalSw, "TP_D" + FmtCompactMm(dia) + "_SMD", "crystal_sw", true);
    }

    // 3. USB-C / Micro-USB
    if (low.find("usb") != std::string::npos && (low.find("type-c") != std::string::npos || low.find("type_c") != std::string::npos || low.find("usb_c") != std::string::npos || low.find("usb-c") != std::string::npos || low.find("usbc") != std::string::npos))
    {
        const int pins = (low.find("24p") != std::string::npos || hint_pin_count >= 24) ? 24 :
                         ((low.find("6p") != std::string::npos || hint_pin_count == 6) ? 6 : 16);
        return finalize(kLxFpConn, "USB_C_" + std::to_string(pins) + "P_SMD_H", "conn", true);
    }

    // 4. Crystal / Tactile Switch
    if (low.find("crystal") != std::string::npos || low.find("xtal") != std::string::npos || low.find("hc49") != std::string::npos)
    {
        if (low.find("2016") != std::string::npos) return finalize(kLxFpCrystalSw, "XTAL_SMD_2016_4P", "crystal_sw", true);
        if (low.find("2520") != std::string::npos) return finalize(kLxFpCrystalSw, "XTAL_SMD_2520_4P", "crystal_sw", true);
        if (low.find("5032") != std::string::npos)
        {
            const std::string p = (low.find("4p") != std::string::npos || hint_pin_count == 4) ? "4P" : "2P";
            return finalize(kLxFpCrystalSw, "XTAL_SMD_5032_" + p, "crystal_sw", true);
        }
        return finalize(kLxFpCrystalSw, "XTAL_SMD_3225_4P", "crystal_sw", true);
    }
    if (low.find("sw_tact") != std::string::npos || low.find("sw_push") != std::string::npos || low.find("tact") != std::string::npos || low.find("button") != std::string::npos)
    {
        if (low.find("6x6") != std::string::npos || low.find("6.0x6.0") != std::string::npos)
            return finalize(kLxFpCrystalSw, "SW_TACT_6x6_THT", "crystal_sw", true);
        if (low.find("3x6") != std::string::npos)
            return finalize(kLxFpCrystalSw, "SW_TACT_3x6_SMD", "crystal_sw", true);
        return finalize(kLxFpCrystalSw, "SW_TACT_3x4_SMD", "crystal_sw", true);
    }

    // 5. Power Inductor (before generic 2-pin chip)
    if (low.rfind("l_pwr", 0) == 0 || low.find("cdrh") != std::string::npos ||
        low.find("inductor_smd") != std::string::npos ||
        (low.find("ind_") != std::string::npos && (low.find("x") != std::string::npos || low.find("4020") != std::string::npos || low.find("6045") != std::string::npos || low.find("1040") != std::string::npos)))
    {
        double bw = hint_body_w_mm, bh = hint_body_h_mm;
        if (bw <= 0.0 || bh <= 0.0) ParseWxHFromName(low, bw, bh);
        if (low.find("2016") != std::string::npos || (bw >= 1.8 && bw <= 2.2 && bh >= 1.4 && bh <= 1.8)) return finalize(kLxFpPowerInd, "L_PWR_2016", "power_ind", true);
        if (low.find("2520") != std::string::npos || (bw >= 2.3 && bw <= 2.7 && bh >= 1.8 && bh <= 2.2)) return finalize(kLxFpPowerInd, "L_PWR_2520", "power_ind", true);
        if (low.find("3015") != std::string::npos || low.find("3x3") != std::string::npos || (bw >= 2.8 && bw <= 3.3 && bh >= 2.8 && bh <= 3.3)) return finalize(kLxFpPowerInd, "L_PWR_3015", "power_ind", true);
        if (low.find("4020") != std::string::npos || (bw >= 3.8 && bw <= 4.6)) return finalize(kLxFpPowerInd, "L_PWR_4x4x2.0", "power_ind", true);
        if (low.find("5040") != std::string::npos || low.find("5x5") != std::string::npos) return finalize(kLxFpPowerInd, "L_PWR_5040", "power_ind", true);
        if (low.find("6045") != std::string::npos || (bw >= 5.8 && bw <= 7.0)) return finalize(kLxFpPowerInd, "L_PWR_6.5x6.5x3.0", "power_ind", true);
        if (low.find("1040") != std::string::npos || (bw >= 9.5 && bw <= 11.5)) return finalize(kLxFpPowerInd, "L_PWR_10x10x4.0", "power_ind", true);
        if (bw > 0.0 && bh > 0.0)
        {
            return finalize(kLxFpPowerInd, "L_PWR_" + FmtCompactMm(bw) + "x" + FmtCompactMm(bh), "power_ind", true);
        }
    }

    // 6. Polarized Capacitors (Tantalum & Aluminum Electrolytic)
    if (low.find("tant") != std::string::npos || low.find("cp_eia") != std::string::npos || low.find("case-a") != std::string::npos || low.find("case_a") != std::string::npos)
    {
        if (low.find("3528") != std::string::npos || low.find("_b") != std::string::npos) return finalize(kLxFpChip, "CP_Tant_B_3528", "chip", true);
        if (low.find("6032") != std::string::npos || low.find("_c") != std::string::npos) return finalize(kLxFpChip, "CP_Tant_C_6032", "chip", true);
        if (low.find("7343") != std::string::npos || low.find("_d") != std::string::npos) return finalize(kLxFpChip, "CP_Tant_D_7343", "chip", true);
        return finalize(kLxFpChip, "CP_Tant_A_3216", "chip", true);
    }
    if (low.find("cp_elec") != std::string::npos || low.find("cp_radial") != std::string::npos || low.find("elec_") != std::string::npos)
    {
        double bw = hint_body_w_mm, bh = hint_body_h_mm;
        if (bw <= 0.0 || bh <= 0.0) ParseWxHFromName(low, bw, bh);
        if (bw >= 4.0 && bh >= 4.0)
            return finalize(kLxFpChip, "CP_Elec_" + FmtCompactMm(bw) + "x" + FmtCompactMm(bh), "chip", true);
        return finalize(kLxFpChip, "CP_Elec_6.3x5.4", "chip", true);
    }

    // 7. Two-terminal Chip (R / C / L / LED / D)
    const std::string chipCode = DetectChipImperialCode(low);
    if (!chipCode.empty() &&
        low.find("qfn") == std::string::npos && low.find("qfp") == std::string::npos &&
        low.find("soic") == std::string::npos && low.find("sot") == std::string::npos &&
        low.find("bga") == std::string::npos && low.find("hdr") == std::string::npos &&
        low.find("conn") == std::string::npos && (hint_pin_count == 0 || hint_pin_count <= 2))
    {
        std::string pfx = "R";
        std::string lib = kLxFpChip;
        std::string fam = "chip";
        if (low.find("led") != std::string::npos || origLibLow.find("led") != std::string::npos || hintLow.find("led") != std::string::npos)
        {
            pfx = "LED";
            lib = kLxFpDiscrete;
            fam = "discrete";
        }
        else if (low.rfind("c_", 0) == 0 || low.rfind("c-", 0) == 0 ||
                 (low.size() == chipCode.size() + 1 && low[0] == 'c') ||
                 origLibLow.find("capacitor") != std::string::npos ||
                 hintLow == "capacitor" || hintLow == "c" || (!hintLow.empty() && hintLow[0] == 'c' && hintLow.size() <= 4))
        {
            pfx = "C";
        }
        else if (low.rfind("l_", 0) == 0 || low.rfind("fb_", 0) == 0 ||
                 (low.size() == chipCode.size() + 1 && low[0] == 'l') ||
                 origLibLow.find("inductor") != std::string::npos || origLibLow.find("ferrite") != std::string::npos ||
                 hintLow == "inductor" || hintLow == "l" || hintLow == "fb")
        {
            pfx = "L";
        }
        else if (low.rfind("d_", 0) == 0 || origLibLow.find("diode") != std::string::npos || hintLow == "discrete")
        {
            pfx = "D";
            lib = kLxFpDiscrete;
            fam = "discrete";
        }
        return finalize(lib, pfx + "_" + chipCode, fam, true);
    }

    // 8. Discrete Semiconductors: SOT / SOD / SMA / SMB / SMC / TO-252 / TO-263 / TO-220
    if (low.find("sot-223") != std::string::npos || low.find("sot223") != std::string::npos)
    {
        return finalize(kLxFpDiscrete, "SOT-223-3", "discrete", true);
    }
    if (low.find("sot-89") != std::string::npos || low.find("sot89") != std::string::npos)
    {
        return finalize(kLxFpDiscrete, "SOT-89-3", "discrete", true);
    }
    if (low.find("sot-323") != std::string::npos || low.find("sot323") != std::string::npos || low.find("sc-70") != std::string::npos)
    {
        const int pins = (low.find("-6") != std::string::npos || hint_pin_count == 6) ? 6 :
                         ((low.find("-5") != std::string::npos || hint_pin_count == 5) ? 5 : 3);
        return finalize(kLxFpDiscrete, "SOT-323-" + std::to_string(pins), "discrete", true);
    }
    if (low.find("sot-23") != std::string::npos || low.find("sot23") != std::string::npos || low.find("tsot-23") != std::string::npos)
    {
        int pins = 3;
        if (low.find("23-6") != std::string::npos || low.find("23_6") != std::string::npos || low.find("23-6l") != std::string::npos || hint_pin_count == 6) pins = 6;
        else if (low.find("23-5") != std::string::npos || low.find("23_5") != std::string::npos || low.find("23-5l") != std::string::npos || hint_pin_count == 5) pins = 5;
        return finalize(kLxFpDiscrete, "SOT-23-" + std::to_string(pins), "discrete", true);
    }
    if (low.find("sod-123") != std::string::npos || low.find("sod123") != std::string::npos) return finalize(kLxFpDiscrete, "SOD-123", "discrete", true);
    if (low.find("sod-323") != std::string::npos || low.find("sod323") != std::string::npos) return finalize(kLxFpDiscrete, "SOD-323", "discrete", true);
    if (low.find("sod-523") != std::string::npos || low.find("sod523") != std::string::npos) return finalize(kLxFpDiscrete, "SOD-523", "discrete", true);
    if (low.find("do-214ac") != std::string::npos || low == "sma" || low.find("d_sma") != std::string::npos) return finalize(kLxFpDiscrete, "SMA", "discrete", true);
    if (low.find("do-214aa") != std::string::npos || low == "smb" || low.find("d_smb") != std::string::npos) return finalize(kLxFpDiscrete, "SMB", "discrete", true);
    if (low.find("do-214ab") != std::string::npos || low == "smc" || low.find("d_smc") != std::string::npos) return finalize(kLxFpDiscrete, "SMC", "discrete", true);
    if (low.find("to-252") != std::string::npos || low.find("to252") != std::string::npos || low.find("dpak") != std::string::npos) return finalize(kLxFpDiscrete, "TO-252-2", "discrete", true);
    if (low.find("to-263") != std::string::npos || low.find("to263") != std::string::npos || low.find("d2pak") != std::string::npos) return finalize(kLxFpDiscrete, "TO-263-2", "discrete", true);

    // 9. Standard Dual-Row ICs: SOIC / SOP / MSOP / TSSOP / SSOP / DFN / SON / DIP
    auto buildIcName = [&](std::string famPrefix, int pins, double bw, double bh, double pitch, double epw, double eph)
    {
        std::string n = famPrefix + "-" + std::to_string(pins);
        if (bw > 0.0 && bh > 0.0) n += "_" + FmtCompactMm(bw) + "x" + FmtCompactMm(bh);
        if (pitch > 0.0) n += "_P" + FmtCompactMm(pitch);
        if (epw > 0.0 && eph > 0.0) n += "_EP" + FmtCompactMm(epw) + "x" + FmtCompactMm(eph);
        return n;
    };

    double bw = hint_body_w_mm, bh = hint_body_h_mm;
    if (bw <= 0.0 || bh <= 0.0) ParseWxHFromName(low, bw, bh);
    double pitch = hint_pitch_mm > 0.0 ? hint_pitch_mm : ParsePitchFromName(low);
    double epw = hint_ep_w_mm, eph = hint_ep_h_mm;
    if (epw <= 0.0 || eph <= 0.0) ParseEpFromName(low, epw, eph);

    if (low.find("tssop") != std::string::npos || low.find("ssop") != std::string::npos ||
        low.find("msop") != std::string::npos || low.find("soic") != std::string::npos ||
        low.find("sop") != std::string::npos || low.find("dfn") != std::string::npos ||
        low.find("son") != std::string::npos || low.find("dip-") != std::string::npos)
    {
        std::string pfx = "SOIC";
        if (low.find("tssop") != std::string::npos) pfx = "TSSOP";
        else if (low.find("msop") != std::string::npos) pfx = "MSOP";
        else if (low.find("ssop") != std::string::npos) pfx = "SSOP";
        else if (low.find("dfn") != std::string::npos) pfx = "DFN";
        else if (low.find("son") != std::string::npos) pfx = "SON";
        else if (low.find("dip") != std::string::npos) pfx = "DIP";

        int pins = ParseIntAfterPrefix(low, ToLowerAscii(pfx));
        if (pins <= 0 && pfx == "SOIC") pins = ParseIntAfterPrefix(low, "sop");
        if (pins <= 0) pins = hint_pin_count > 0 ? hint_pin_count : 8;
        if (pitch <= 0.0)
        {
            if (pfx == "SOIC") pitch = 1.27;
            else if (pfx == "TSSOP" || pfx == "MSOP" || pfx == "SSOP") pitch = 0.65;
            else if (pfx == "DFN" || pfx == "SON") pitch = 0.5;
            else if (pfx == "DIP") pitch = 2.54;
        }
        if (bw <= 0.0 || bh <= 0.0)
        {
            if (pfx == "SOIC" && pins == 8) { bw = 3.9; bh = 4.9; }
            else if (pfx == "SOIC" && pins == 16) { bw = 3.9; bh = 9.9; }
            else if (pfx == "TSSOP" && pins == 16) { bw = 4.4; bh = 5.0; }
            else if (pfx == "TSSOP" && pins == 20) { bw = 4.4; bh = 6.5; }
            else if (pfx == "MSOP" && pins == 8) { bw = 3.0; bh = 3.0; }
        }
        return finalize(kLxFpIcDual, buildIcName(pfx, pins, bw, bh, pitch, epw, eph), "ic_dual", true);
    }

    // 10. Quad / Grid ICs: QFN / LQFP / TQFP / QFP / BGA / WLCSP / LGA
    if (low.find("qfn") != std::string::npos || low.find("lqfp") != std::string::npos ||
        low.find("tqfp") != std::string::npos || low.find("qfp") != std::string::npos ||
        low.find("bga") != std::string::npos || low.find("wlcsp") != std::string::npos ||
        low.find("csp-") != std::string::npos || low.find("csp_") != std::string::npos ||
        low.find("lga") != std::string::npos)
    {
        std::string pfx = "QFN";
        if (low.find("lqfp") != std::string::npos) pfx = "LQFP";
        else if (low.find("tqfp") != std::string::npos) pfx = "TQFP";
        else if (low.find("qfp") != std::string::npos) pfx = "LQFP";
        else if (low.find("wlcsp") != std::string::npos || low.find("csp-") != std::string::npos || low.find("csp_") != std::string::npos) pfx = "WLCSP";
        else if (low.find("bga") != std::string::npos) pfx = "BGA";
        else if (low.find("lga") != std::string::npos) pfx = "LGA";

        int pins = ParseIntAfterPrefix(low, ToLowerAscii(pfx));
        if (pins <= 0 && pfx == "LQFP") pins = ParseIntAfterPrefix(low, "qfp");
        if (pins <= 0 && pfx == "WLCSP") pins = ParseIntAfterPrefix(low, "csp");
        if (pins <= 0) pins = hint_pin_count > 0 ? hint_pin_count : 32;
        if (pitch <= 0.0)
        {
            if (pfx == "WLCSP") pitch = 0.4;
            else if (pfx == "BGA") pitch = (pins >= 100) ? 0.8 : 0.5;
            else pitch = 0.5;
        }
        if (bw <= 0.0 || bh <= 0.0)
        {
            if (pfx == "QFN" && pins == 16) { bw = 3.0; bh = 3.0; }
            else if (pfx == "QFN" && pins == 24) { bw = 4.0; bh = 4.0; }
            else if (pfx == "QFN" && pins == 32) { bw = 5.0; bh = 5.0; }
            else if (pfx == "QFN" && pins == 48) { bw = 7.0; bh = 7.0; }
            else if (pfx == "LQFP" && pins == 48) { bw = 7.0; bh = 7.0; }
            else if (pfx == "LQFP" && pins == 64) { bw = 10.0; bh = 10.0; }
            else if (pfx == "LQFP" && pins == 100) { bw = 14.0; bh = 14.0; }
            else if (pfx == "LQFP" && pins == 144) { bw = 20.0; bh = 20.0; }
            else if (pfx == "WLCSP" && pins == 16) { bw = 1.6; bh = 1.6; }
            else if (pfx == "WLCSP" && pins == 25) { bw = 2.0; bh = 2.0; }
            else if (pfx == "BGA" && pins == 49) { bw = 4.0; bh = 4.0; }
            else if (pfx == "BGA" && pins == 64) { bw = 5.0; bh = 5.0; }
            else if (pfx == "BGA" && pins == 81) { bw = 5.0; bh = 5.0; }
            else if (pfx == "BGA" && pins == 100) { bw = 9.0; bh = 9.0; }
            else if (pfx == "BGA" && pins == 144) { bw = 10.0; bh = 10.0; }
            else if (pfx == "BGA" && pins == 196) { bw = 12.0; bh = 12.0; }
            else if (pfx == "BGA" && pins == 256) { bw = 14.0; bh = 14.0; }
        }
        return finalize(kLxFpIcQuad, buildIcName(pfx, pins, bw, bh, pitch, epw, eph), "ic_quad", true);
    }

    // 11. Connectors: PinHeader / Socket / XH / GH / SH / FPC
    if (low.find("pinheader") != std::string::npos || low.find("pinsocket") != std::string::npos ||
        low.rfind("hdr", 0) == 0 || low.find("conn_0") != std::string::npos)
    {
        int rows = 1, cols = 4;
        for (std::size_t i = 0; i + 2 < low.size(); ++i)
        {
            if (std::isdigit(static_cast<unsigned char>(low[i])) && low[i + 1] == 'x' &&
                std::isdigit(static_cast<unsigned char>(low[i + 2])))
            {
                rows = low[i] - '0';
                if (i > 0 && low[i - 1] == '0') rows = low[i] - '0';
                std::size_t j = i + 2;
                while (j < low.size() && std::isdigit(static_cast<unsigned char>(low[j]))) ++j;
                cols = std::atoi(std::string(low.substr(i + 2, j - (i + 2))).c_str());
                break;
            }
        }
        if (rows < 1 || rows > 4) rows = 1;
        if (cols < 1 || cols > 80) cols = std::max(1, hint_pin_count / rows);
        if (pitch <= 0.0) pitch = 2.54;
        const std::string orient = (low.find("smd") != std::string::npos || mountUp == "SMD") ? "SMD" :
                                   ((low.find("horiz") != std::string::npos || EndsWithNoCase(low, "_h")) ? "H" : "V");
        char colBuf[16]{};
        std::snprintf(colBuf, sizeof(colBuf), "%02d", cols);
        return finalize(kLxFpConn, "HDR_" + std::to_string(rows) + "x" + colBuf + "_P" + FmtCompactMm(pitch) + "_" + orient, "conn", true);
    }
    if (low.find("fpc") != std::string::npos || low.find("ffc") != std::string::npos)
    {
        const int pins = std::max(4, hint_pin_count > 0 ? hint_pin_count : ParseIntAfterPrefix(low, "fpc"));
        if (pitch <= 0.0) pitch = 0.5;
        return finalize(kLxFpConn, "FPC_" + std::to_string(pins) + "P_P" + FmtCompactMm(pitch) + "_H", "conn", true);
    }
    if (low.find("jst_xh") != std::string::npos || low.find("conn_xh") != std::string::npos || low.find("xh-2.5") != std::string::npos)
    {
        const int pins = std::max(2, hint_pin_count > 0 ? hint_pin_count : 4);
        char colBuf[16]{};
        std::snprintf(colBuf, sizeof(colBuf), "%02d", pins);
        const std::string orient = (low.find("horiz") != std::string::npos || EndsWithNoCase(low, "_h")) ? "H" : "V";
        return finalize(kLxFpConn, "CONN_XH_1x" + std::string(colBuf) + "_P2.50_" + orient, "conn", true);
    }
    if (low.find("jst_gh") != std::string::npos || low.find("conn_gh") != std::string::npos)
    {
        const int pins = std::max(2, hint_pin_count > 0 ? hint_pin_count : 4);
        char colBuf[16]{};
        std::snprintf(colBuf, sizeof(colBuf), "%02d", pins);
        return finalize(kLxFpConn, "CONN_GH_1x" + std::string(colBuf) + "_P1.25_SMD", "conn", true);
    }

    // 12. Module / Custom non-reusable footprint fallback
    const std::string clean = SanitizeToken(rawName);
    if (low.find("wroom") != std::string::npos || low.find("esp32") != std::string::npos || low.find("module") != std::string::npos)
    {
        std::string modName = "MOD_" + clean;
        if (bw > 0.0 && bh > 0.0 && clean.find('x') == std::string::npos)
        {
            modName += "_" + FmtCompactMm(bw) + "x" + FmtCompactMm(bh);
        }
        return finalize(kLxFpUser, modName, "conn", false);
    }

    return finalize(kLxFpUser, "SPEC_" + clean, "conn", false);
}

std::string NormalizeSymbolNameToLixteenStandard(
    std::string_view raw_symbol_name,
    std::string_view category,
    std::string_view mpn,
    std::string_view standard_fp)
{
    const std::string cat = NormalizePartCategory(category);
    const std::string raw = SplitLibAndName(raw_symbol_name).second;
    if (cat == "resistor") return "R";
    if (cat == "capacitor")
    {
        const std::string low = ToLowerAscii(raw);
        if (low.find("pol") != std::string::npos || low.find("cp") != std::string::npos) return "C_Pol";
        return "C";
    }
    if (cat == "inductor")
    {
        const std::string low = ToLowerAscii(raw);
        if (low.find("fb") != std::string::npos || low.find("bead") != std::string::npos) return "FB";
        return "L";
    }

    std::string base = SanitizeToken(!mpn.empty() ? mpn : raw);
    if (base.empty()) base = "IC_Custom";

    // Append short package token for multi-pin ICs when helpful and not already present
    if ((cat == "power_ic" || cat == "mcu_mpu" || cat == "analog_logic") && !standard_fp.empty())
    {
        const std::string fpStem = StripFootprintDensitySuffix(SplitLibAndName(standard_fp).second);
        const std::size_t uPos   = fpStem.find('_');
        const std::string pkgTag = (uPos == std::string::npos) ? fpStem : fpStem.substr(0, uPos);
        if (!pkgTag.empty() && pkgTag.size() <= 12 &&
            ToLowerAscii(base).find(ToLowerAscii(pkgTag)) == std::string::npos)
        {
            base += "_" + pkgTag;
        }
    }
    return base;
}

std::string ComputeFootprintGeometryFingerprint(const FootprintGeometryHint& hint)
{
    const std::string mount = hint.mount_type.empty() ? "SMD" : ToUpperAscii(hint.mount_type);
    const double qPitch = std::round(hint.pitch_mm * 20.0) / 20.0;   // 0.05 mm quantization
    const double qW     = std::round(hint.body_w_mm * 5.0) / 5.0;    // 0.20 mm quantization
    const double qH     = std::round(hint.body_h_mm * 5.0) / 5.0;
    const double minD   = std::min(qW, qH);
    const double maxD   = std::max(qW, qH);
    std::ostringstream oss;
    oss << mount << "|P" << hint.pin_count
        << "|e" << FmtCompactMm(qPitch)
        << "|B" << FmtCompactMm(minD) << "x" << FmtCompactMm(maxD);
    if (hint.has_ep && hint.ep_w_mm > 0.1 && hint.ep_h_mm > 0.1)
    {
        const double qEpW = std::round(hint.ep_w_mm * 5.0) / 5.0;
        const double qEpH = std::round(hint.ep_h_mm * 5.0) / 5.0;
        oss << "|EP" << FmtCompactMm(std::min(qEpW, qEpH)) << "x" << FmtCompactMm(std::max(qEpW, qEpH));
    }
    return oss.str();
}

FootprintDfmSanitizeResult SanitizeKicadModAndAuditDfm(
    std::string_view                   mod_text,
    std::string_view                   desired_fp_name,
    std::string_view                   model_3d_uri,
    const FootprintDfmSanitizeOptions& opts)
{
    FootprintDfmSanitizeResult res;
    if (mod_text.empty() || mod_text.find("(footprint") == std::string_view::npos)
    {
        res.issues.push_back({"INVALID_MOD", "error", "输入不是有效的 KiCad .kicad_mod 文件", false});
        return res;
    }

    std::string out(mod_text);
    std::vector<ParsedPadRect> pads;
    std::map<std::string, int> padNumFreq;

    double minPadX = 1e9, maxPadX = -1e9, minPadY = 1e9, maxPadY = -1e9;
    double maxEpArea = 0.0;

    // 1. Scan all (pad ...) blocks
    std::size_t scanPos = 0;
    while ((scanPos = out.find("(pad ", scanPos)) != std::string::npos)
    {
        std::string_view slice;
        std::size_t endPos = 0;
        if (!TryExtractSubExpr(out, scanPos, slice, endPos))
        {
            ++scanPos;
            continue;
        }
        const auto toks = TokenizeFlatAtoms(slice);
        if (toks.size() >= 4)
        {
            ParsedPadRect pr;
            pr.number = toks[1];
            pr.type   = toks[2];
            pr.isSmd  = (pr.type == "smd");
            pr.isTht  = (pr.type == "thru_hole" || pr.type == "np_thru_hole");
            if (ExtractPairAfterKeyword(slice, "at", pr.x, pr.y) &&
                ExtractPairAfterKeyword(slice, "size", pr.w, pr.h))
            {
                if (pr.isSmd) res.has_smd = true;
                if (pr.isTht) res.has_tht = true;
                minPadX = std::min(minPadX, pr.x - pr.w * 0.5);
                maxPadX = std::max(maxPadX, pr.x + pr.w * 0.5);
                minPadY = std::min(minPadY, pr.y - pr.h * 0.5);
                maxPadY = std::max(maxPadY, pr.y + pr.h * 0.5);

                if (!pr.number.empty())
                {
                    ++padNumFreq[pr.number];
                }
                const double area = pr.w * pr.h;
                if (pr.isSmd && std::abs(pr.x) < 0.35 && std::abs(pr.y) < 0.35 && area >= 1.5 && area > maxEpArea)
                {
                    maxEpArea = area;
                    res.has_ep = true;
                    res.ep_w_mm = pr.w;
                    res.ep_h_mm = pr.h;
                }
                pads.push_back(std::move(pr));
            }
        }
        scanPos = endPos;
    }

    res.pad_count = static_cast<int>(pads.size());
    if (pads.empty())
    {
        res.body_w_mm = 2.0;
        res.body_h_mm = 2.0;
    }
    else
    {
        res.body_w_mm = std::max(0.4, maxPadX - minPadX);
        res.body_h_mm = std::max(0.4, maxPadY - minPadY);
    }

    // Estimate pitch & minimum pad-to-pad copper spacing
    double minPitch = 1e9;
    double minGap   = 1e9;
    for (std::size_t i = 0; i < pads.size(); ++i)
    {
        if (pads[i].number.empty()) continue;
        for (std::size_t j = i + 1; j < pads.size(); ++j)
        {
            if (pads[j].number.empty()) continue;
            if (pads[i].number == pads[j].number) continue;
            const double dx = std::abs(pads[i].x - pads[j].x);
            const double dy = std::abs(pads[i].y - pads[j].y);
            if (dx < 0.05 && dy > 0.15) minPitch = std::min(minPitch, dy);
            if (dy < 0.05 && dx > 0.15) minPitch = std::min(minPitch, dx);

            const double gapX = std::max(0.0, dx - 0.5 * (pads[i].w + pads[j].w));
            const double gapY = std::max(0.0, dy - 0.5 * (pads[i].h + pads[j].h));
            const double gap  = std::hypot(gapX, gapY);
            if (gap > 0.001) minGap = std::min(minGap, gap);
        }
    }
    if (minPitch < 50.0) res.pitch_mm = std::round(minPitch * 100.0) / 100.0;
    if (minGap < 50.0) res.min_pad_gap_mm = std::round(minGap * 1000.0) / 1000.0;

    if (res.min_pad_gap_mm > 0.0 && res.min_pad_gap_mm < 0.12)
    {
        res.issues.push_back({
            "FINE_DAM", "warning",
            "相邻焊盘最小铜距为 " + FmtCompactMm(res.min_pad_gap_mm) + " mm，小于 0.12 mm（可能无绿油阻焊桥，建议采用 _HD 或确认板厂工艺）",
            false});
    }

    // Check duplicate pad numbers (ignoring legitimate thermal vias / split EP pads)
    int dupCount = 0;
    for (const auto& [num, cnt] : padNumFreq)
    {
        if (cnt > 1 && num != "EP" && num != "SH" && num != "GND" &&
            !(res.has_ep && cnt <= 25 && std::atoi(num.c_str()) >= res.pad_count - cnt))
        {
            ++dupCount;
        }
    }
    if (dupCount > 0)
    {
        res.issues.push_back({
            "DUP_PAD", "warning",
            "检测到 " + std::to_string(dupCount) + " 组重复焊盘编号，请确认是否为并联散热焊盘或导入重号",
            false});
    }

    // 2. Rewrite footprint name header if requested (quoted or unquoted KiCad 5/6)
    if (opts.rewrite_footprint_name && !desired_fp_name.empty())
    {
        const std::size_t fpPos = out.find("(footprint ");
        if (fpPos != std::string::npos)
        {
            std::size_t tokStart = fpPos + 11;
            while (tokStart < out.size() && (out[tokStart] == ' ' || out[tokStart] == '\t')) ++tokStart;
            if (tokStart < out.size())
            {
                if (out[tokStart] == '"')
                {
                    const std::size_t q2 = out.find('"', tokStart + 1);
                    if (q2 != std::string::npos && q2 - fpPos < 256)
                    {
                        out.replace(tokStart + 1, q2 - tokStart - 1, EscapeSexpr(desired_fp_name));
                    }
                }
                else
                {
                    std::size_t tokEnd = tokStart;
                    while (tokEnd < out.size() && !std::isspace(static_cast<unsigned char>(out[tokEnd])) &&
                           out[tokEnd] != '(' && out[tokEnd] != ')')
                    {
                        ++tokEnd;
                    }
                    if (tokEnd > tokStart && tokEnd - fpPos < 256)
                    {
                        out.replace(tokStart, tokEnd - tokStart, "\"" + EscapeSexpr(desired_fp_name) + "\"");
                    }
                }
            }
        }
    }

    // 3. Audit & sanitize F.SilkS lines (width <= 0.10mm, check pad overlap) & detect CrtYd / Pin-1 / 3D
    bool hasCrtyd   = (out.find("\"F.CrtYd\"") != std::string::npos || out.find("F.CrtYd") != std::string::npos);
    bool hasPin1    = false;
    bool has3dModel = (out.find("(model ") != std::string::npos);
    res.has_3d_model = has3dModel;

    int thickSilkCount   = 0;
    int silkOverPadCount = 0;

    static constexpr const char* kDrawTags[] = {"(fp_line ", "(fp_rect ", "(fp_circle ", "(fp_arc ", "(fp_poly "};
    std::vector<std::pair<std::size_t, std::size_t>> silkOverlapRemovals;

    for (const char* tag : kDrawTags)
    {
        std::size_t p = 0;
        while ((p = out.find(tag, p)) != std::string::npos)
        {
            std::string_view slice;
            std::size_t endPos = 0;
            if (!TryExtractSubExpr(out, p, slice, endPos))
            {
                ++p;
                continue;
            }
            const bool isSilk = (slice.find("F.SilkS") != std::string_view::npos);
            if (isSilk)
            {
                if (std::string_view(tag) == "(fp_circle ") hasPin1 = true;

                // Audit silkscreen stroke width
                double strokeW = 0.0;
                if (ExtractSingleAfterKeyword(slice, "width", strokeW) && strokeW > opts.target_silk_width_mm + 0.005)
                {
                    ++thickSilkCount;
                    if (opts.enforce_fine_silkscreen)
                    {
                        const std::size_t wPos = slice.find("(width ");
                        if (wPos != std::string_view::npos)
                        {
                            const std::size_t wEnd = slice.find(')', wPos);
                            if (wEnd != std::string_view::npos)
                            {
                                const std::string repl = "(width " + FmtDim4(opts.target_silk_width_mm) + ")";
                                out.replace(p + wPos, wEnd - wPos + 1, repl);
                                // Re-sync endPos after length delta
                                const std::ptrdiff_t delta =
                                    static_cast<std::ptrdiff_t>(repl.size()) - static_cast<std::ptrdiff_t>(wEnd - wPos + 1);
                                endPos = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(endPos) + delta);
                                slice  = std::string_view(out).substr(p, endPos - p);
                            }
                        }
                    }
                }

                // Audit fp_line silkscreen colliding with exposed copper pads
                if (std::string_view(tag) == "(fp_line ")
                {
                    double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
                    if (ExtractPairAfterKeyword(slice, "start", x1, y1) &&
                        ExtractPairAfterKeyword(slice, "end", x2, y2))
                    {
                        for (const auto& pr : pads)
                        {
                            if (SegmentIntersectsExpandedRect(x1, y1, x2, y2, pr.x, pr.y, pr.w, pr.h,
                                                              opts.min_silk_pad_clearance_mm))
                            {
                                ++silkOverPadCount;
                                break;
                            }
                        }
                    }
                }
            }
            p = endPos;
        }
    }

    if (thickSilkCount > 0)
    {
        res.issues.push_back({
            "SILK_TOO_WIDE", "info",
            "检测到 " + std::to_string(thickSilkCount) + " 条丝印线宽大于 " + FmtCompactMm(opts.target_silk_width_mm) + " mm" +
                (opts.enforce_fine_silkscreen ? "，已自动优化为精细丝印" : ""),
            opts.enforce_fine_silkscreen});
        if (opts.enforce_fine_silkscreen) ++res.fixed_count;
    }

    if (silkOverPadCount > 0)
    {
        res.issues.push_back({
            "SILK_OVER_PAD", "warning",
            "检测到 " + std::to_string(silkOverPadCount) + " 条丝印线段距焊盘小于 " +
                FmtCompactMm(opts.min_silk_pad_clearance_mm) + " mm（丝印压焊盘风险）",
            false});
    }

    // Prepare additions to inject right before final closing ')'
    std::ostringstream inject;

    // 4. Ensure F.CrtYd
    if (!hasCrtyd)
    {
        const double ex = std::max(0.05, opts.courtyard_excess_mm);
        const double x0 = (pads.empty() ? -1.0 : minPadX) - ex;
        const double x1 = (pads.empty() ?  1.0 : maxPadX) + ex;
        const double y0 = (pads.empty() ? -1.0 : minPadY) - ex;
        const double y1 = (pads.empty() ?  1.0 : maxPadY) + ex;
        if (opts.ensure_courtyard)
        {
            inject << "\t(fp_rect (start " << FmtDim4(x0) << " " << FmtDim4(y0) << ") (end "
                   << FmtDim4(x1) << " " << FmtDim4(y1)
                   << ") (stroke (width 0.05) (type solid)) (fill no) (layer \"F.CrtYd\"))\n";
            ++res.fixed_count;
        }
        res.issues.push_back({
            "MISSING_CRTYD", "warning",
            opts.ensure_courtyard ? "缺少 F.CrtYd 占位框，已按 IPC 规则自动补全" : "缺少 F.CrtYd 占位框",
            opts.ensure_courtyard});
    }

    // 5. Ensure Pin-1 marker on multi-pin (>2) components
    if (!hasPin1 && pads.size() >= 3)
    {
        const ParsedPadRect* p1 = nullptr;
        for (const auto& pr : pads)
        {
            if (pr.number == "1" || pr.number == "A1")
            {
                p1 = &pr;
                break;
            }
        }
        if (opts.ensure_pin1_marker && p1)
        {
            const double dx = (p1->x <= 0.0) ? -(p1->w * 0.5 + 0.35) : (p1->w * 0.5 + 0.35);
            const double cx = p1->x + dx;
            const double cy = p1->y;
            inject << "\t(fp_circle (center " << FmtDim4(cx) << " " << FmtDim4(cy)
                   << ") (end " << FmtDim4(cx + 0.14) << " " << FmtDim4(cy)
                   << ") (stroke (width " << FmtDim4(opts.target_silk_width_mm)
                   << ") (type solid)) (fill yes) (layer \"F.SilkS\"))\n";
            ++res.fixed_count;
        }
        res.issues.push_back({
            "MISSING_PIN1", "warning",
            opts.ensure_pin1_marker ? "多引脚封装缺少 Pin-1 丝印圆点，已自动补全" : "缺少 Pin-1 丝印方向标识",
            opts.ensure_pin1_marker && p1 != nullptr});
    }

    // 6. Check / bind 3D model URI (replace any stale model clause when a canonical URI is supplied)
    if (!model_3d_uri.empty() && opts.bind_3d_model_if_provided)
    {
        std::size_t mp = 0;
        while ((mp = out.find("(model ", mp)) != std::string::npos)
        {
            std::string_view mslice;
            std::size_t      mend = 0;
            if (!TryExtractSubExpr(out, mp, mslice, mend))
            {
                ++mp;
                continue;
            }
            std::size_t ls = mp;
            while (ls > 0 && (out[ls - 1] == ' ' || out[ls - 1] == '\t')) --ls;
            if (mend < out.size() && out[mend] == '\r') ++mend;
            if (mend < out.size() && out[mend] == '\n') ++mend;
            out.erase(ls, mend - ls);
            mp = ls;
        }
        inject << "\t(model \"" << EscapeSexpr(model_3d_uri) << "\"\n"
               << "\t\t(offset (xyz " << FmtDim4(opts.model_offset_x_mm) << " "
               << FmtDim4(opts.model_offset_y_mm) << " " << FmtDim4(opts.model_offset_z_mm) << "))\n"
               << "\t\t(scale (xyz 1 1 1))\n"
               << "\t\t(rotate (xyz " << FmtDim4(opts.model_rot_x_deg) << " "
               << FmtDim4(opts.model_rot_y_deg) << " " << FmtDim4(opts.model_rot_z_deg) << "))\n\t)\n";
        res.has_3d_model = true;
        ++res.fixed_count;
        res.issues.push_back({
            "MISSING_3D", "info",
            has3dModel ? ("已更新 3D 模型路径: " + std::string(model_3d_uri))
                       : ("已绑定 3D 模型: " + std::string(model_3d_uri)),
            true});
    }
    else if (!has3dModel)
    {
        res.issues.push_back({"MISSING_3D", "info", "尚未关联 3D 模型 (.step / .wrl)", false});
    }

    const std::string extra = inject.str();
    if (!extra.empty())
    {
        const std::size_t lastParen = out.rfind(')');
        if (lastParen != std::string::npos)
        {
            out.insert(lastParen, extra);
        }
    }

    res.sanitized_mod_text = std::move(out);
    res.ok                 = true;
    return res;
}

}  // namespace lixteen::library
