#include "lixteen/library/symbol_table_wizard.h"
#include "lixteen/util/csv.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <sstream>
#include <unordered_map>

namespace lixteen::library
{

namespace
{

inline std::string Trim(std::string_view s) { return lixteen::util::TrimAscii(s); }
inline std::string UpperAscii(std::string_view s) { return lixteen::util::ToUpperAscii(s); }
inline std::string LowerAscii(std::string_view s) { return lixteen::util::ToLowerAscii(s); }

bool StartsWith(std::string_view s, std::string_view pfx)
{
    return s.size() >= pfx.size() && s.substr(0, pfx.size()) == pfx;
}

bool EndsWith(std::string_view s, std::string_view sfx)
{
    return s.size() >= sfx.size() && s.substr(s.size() - sfx.size()) == sfx;
}

bool ContainsAny(std::string_view hay, std::initializer_list<const char*> needles)
{
    for (const char* n : needles)
    {
        if (n && *n && hay.find(n) != std::string_view::npos) return true;
    }
    return false;
}

std::string NormalizeElectricalTypeChineseAndEnglish(std::string_view raw, std::string_view pinName)
{
    const std::string t = Trim(raw);
    const std::string u = UpperAscii(t);

    if (t.empty() || u == "AUTO" || t == "自动")
    {
        const std::string nm = UpperAscii(Trim(pinName));
        if (nm == "NC" || nm == "DNC" || nm == "N.C." || StartsWith(nm, "NC_") || StartsWith(nm, "DNC"))
            return "no_connect";
        if (nm == "GND" || nm == "VSS" || nm == "AGND" || nm == "DGND" || nm == "PGND" ||
            nm == "AVSS" || nm == "EP" || nm == "PAD" || nm == "SHIELD" || nm == "THERMAL" ||
            StartsWith(nm, "GND") || StartsWith(nm, "VSS") || EndsWith(nm, "_GND") || EndsWith(nm, "_VSS"))
            return "power_in";
        if (nm == "VCC" || nm == "VDD" || nm == "VBUS" || nm == "VIN" || nm == "VBAT" ||
            nm == "VDDA" || nm == "VDDD" || nm == "VDDIO" || nm == "AVDD" || nm == "DVDD" ||
            nm == "PVDD" || nm == "3V3" || nm == "5V" || StartsWith(nm, "VDD") || StartsWith(nm, "VCC"))
            return "power_in";
        if (nm == "VOUT" || nm == "VSYS" || nm == "PMID" || nm == "REGN" || nm == "LDO" ||
            nm == "SW" || StartsWith(nm, "SW_") || StartsWith(nm, "VOUT"))
            return "power_out";
        if (ContainsAny(nm, {"SDA", "D+", "D-", "DP", "DM", "IO", "GPIO", "PA", "PB", "PC", "PD", "PE", "SWDIO", "CANH", "CANL"}))
            return "bidirectional";
        if (ContainsAny(nm, {"RST", "NRST", "RESET", "CLK", "XTAL", "OSC", "EN", "CE", "CS", "NSS", "RX", "RXD", "MISO", "IN", "BOOT", "SWCLK"}))
            return "input";
        if (ContainsAny(nm, {"TX", "TXD", "MOSI", "OUT", "PWM", "STAT", "PG", "INT", "IRQ", "LED"}))
            return "output";
        return "passive";
    }

    if (u == "POWER_IN" || u == "PWR_IN" || u == "PWR" || u == "POWER" || u == "P" || u == "S" ||
        u == "SUPPLY" || t.find("电源输入") != std::string::npos || t == "电源" || t == "供电" || t == "地")
        return "power_in";
    if (u == "POWER_OUT" || u == "PWR_OUT" || u == "PO" || t.find("电源输出") != std::string::npos)
        return "power_out";
    if (u == "INPUT" || u == "IN" || u == "I" || t == "输入")
        return "input";
    if (u == "OUTPUT" || u == "OUT" || u == "O" || t == "输出")
        return "output";
    if (u == "BIDIRECTIONAL" || u == "BIDI" || u == "BI" || u == "IO" || u == "I/O" ||
        t.find("双向") != std::string::npos)
        return "bidirectional";
    if (u == "OPEN_COLLECTOR" || u == "OD" || u == "OC" || u == "OPEN_DRAIN" ||
        t.find("开漏") != std::string::npos || t.find("集电极") != std::string::npos)
        return "open_collector";
    if (u == "OPEN_EMITTER" || u == "OE")
        return "open_emitter";
    if (u == "TRI_STATE" || u == "TRISTATE" || u == "TRI" || u == "3STATE" ||
        t.find("三态") != std::string::npos)
        return "tri_state";
    if (u == "NO_CONNECT" || u == "NC" || u == "DNC" || u == "UNCONNECTED" ||
        t.find("悬空") != std::string::npos || t.find("未连接") != std::string::npos)
        return "no_connect";
    if (u == "PASSIVE" || u == "PAS" || t == "无源" || t == "被动")
        return "passive";
    return agent::NormalizePinElectricalType(raw);
}

std::string NormalizeSideToken(std::string_view raw)
{
    const std::string t = Trim(raw);
    const std::string u = UpperAscii(t);
    if (u.empty() || u == "AUTO" || t == "自动") return "auto";
    if (u == "L" || u == "LEFT" || t == "左" || t == "左侧") return "left";
    if (u == "R" || u == "RIGHT" || t == "右" || t == "右侧") return "right";
    if (u == "T" || u == "TOP" || u == "UP" || t == "上" || t == "顶" || t == "顶部") return "top";
    if (u == "B" || u == "BOT" || u == "BOTTOM" || u == "DOWN" || t == "下" || t == "底" || t == "底部") return "bottom";
    return "auto";
}

/// Parses a single CSV line respecting double-quoted fields.
std::vector<std::string> SplitCsvLine(std::string_view line, char delim)
{
    std::vector<std::string> cells;
    std::string              cur;
    bool                     inQuotes = false;
    for (size_t i = 0; i < line.size(); ++i)
    {
        const char c = line[i];
        if (inQuotes)
        {
            if (c == '"')
            {
                if (i + 1 < line.size() && line[i + 1] == '"')
                {
                    cur.push_back('"');
                    ++i;
                }
                else
                {
                    inQuotes = false;
                }
            }
            else
            {
                cur.push_back(c);
            }
        }
        else
        {
            if (c == '"')
            {
                inQuotes = true;
            }
            else if (c == delim)
            {
                cells.push_back(Trim(cur));
                cur.clear();
            }
            else
            {
                cur.push_back(c);
            }
        }
    }
    cells.push_back(Trim(cur));
    return cells;
}

std::vector<std::string> SplitWhitespaceTokens(std::string_view line)
{
    std::vector<std::string> out;
    size_t i = 0;
    while (i < line.size())
    {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        if (i >= line.size()) break;
        size_t j = i;
        while (j < line.size() && line[j] != ' ' && line[j] != '\t') ++j;
        out.push_back(std::string(line.substr(i, j - i)));
        i = j;
    }
    return out;
}

bool LooksLikeHeaderCell(std::string_view cell)
{
    const std::string u = UpperAscii(Trim(cell));
    return u == "PIN" || u == "PIN#" || u == "NO" || u == "NUM" || u == "NUMBER" ||
           u == "NAME" || u == "SIGNAL" || u == "TYPE" || u == "DIR" || u == "SIDE" ||
           u == "GROUP" || u == "FUNCTION" || u == "DESCRIPTION" || u == "I/O" ||
           cell.find("引脚") != std::string_view::npos ||
           cell.find("脚号") != std::string_view::npos ||
           cell.find("序号") != std::string_view::npos ||
           cell.find("名称") != std::string_view::npos ||
           cell.find("类型") != std::string_view::npos ||
           cell.find("方位") != std::string_view::npos;
}

bool LooksLikeMarkdownSeparator(const std::vector<std::string>& cells)
{
    if (cells.empty()) return false;
    for (const auto& c : cells)
    {
        if (c.empty()) continue;
        for (char ch : c)
        {
            if (ch != '-' && ch != ':' && ch != '=' && ch != ' ') return false;
        }
    }
    return true;
}

/// Natural numeric sort comparator ("PA2" < "PA10", "2" < "10").
bool NaturalLess(std::string_view a, std::string_view b)
{
    size_t ia = 0, ib = 0;
    while (ia < a.size() && ib < b.size())
    {
        const bool da = std::isdigit(static_cast<unsigned char>(a[ia])) != 0;
        const bool db = std::isdigit(static_cast<unsigned char>(b[ib])) != 0;
        if (da && db)
        {
            size_t ja = ia, jb = ib;
            while (ja < a.size() && std::isdigit(static_cast<unsigned char>(a[ja]))) ++ja;
            while (jb < b.size() && std::isdigit(static_cast<unsigned char>(b[jb]))) ++jb;
            long long va = 0, vb = 0;
            try { va = std::stoll(std::string(a.substr(ia, ja - ia))); } catch (...) {}
            try { vb = std::stoll(std::string(b.substr(ib, jb - ib))); } catch (...) {}
            if (va != vb) return va < vb;
            if ((ja - ia) != (jb - ib)) return (ja - ia) < (jb - ib);
            ia = ja;
            ib = jb;
        }
        else
        {
            const char ca = static_cast<char>(std::toupper(static_cast<unsigned char>(a[ia])));
            const char cb = static_cast<char>(std::toupper(static_cast<unsigned char>(b[ib])));
            if (ca != cb) return ca < cb;
            ++ia;
            ++ib;
        }
    }
    return a.size() < b.size();
}

/// Extracts canonical differential pair root & polarity ('+' / '-') from a pin name.
bool ExtractDiffPairKey(std::string_view pinName, std::string& outBase, char& outPol)
{
    const std::string u = UpperAscii(Trim(pinName));
    if (u.size() < 2) return false;

    if (EndsWith(u, "+") && u.size() >= 2)
    {
        outBase = u.substr(0, u.size() - 1);
        outPol  = '+';
        return true;
    }
    if (EndsWith(u, "-") && u.size() >= 2)
    {
        outBase = u.substr(0, u.size() - 1);
        outPol  = '-';
        return true;
    }
    if (EndsWith(u, "_P") && u.size() >= 3)
    {
        outBase = u.substr(0, u.size() - 2);
        outPol  = '+';
        return true;
    }
    if (EndsWith(u, "_N") && u.size() >= 3)
    {
        outBase = u.substr(0, u.size() - 2);
        outPol  = '-';
        return true;
    }
    if (EndsWith(u, "_DP") && u.size() >= 4)
    {
        outBase = u.substr(0, u.size() - 3) + "_D";
        outPol  = '+';
        return true;
    }
    if (EndsWith(u, "_DM") && u.size() >= 4)
    {
        outBase = u.substr(0, u.size() - 3) + "_D";
        outPol  = '-';
        return true;
    }
    if (u == "DP" || u == "D_P") { outBase = "D"; outPol = '+'; return true; }
    if (u == "DM" || u == "D_M") { outBase = "D"; outPol = '-'; return true; }
    if (u == "CANH" || u == "CAN_H") { outBase = "CAN"; outPol = '+'; return true; }
    if (u == "CANL" || u == "CAN_L") { outBase = "CAN"; outPol = '-'; return true; }

    static constexpr const char* kPairRoots[] = {"TX", "RX", "CLK", "MDI", "MDI0", "MDI1", "LVDS", "MIPI", "CSI", "DSI", "USB", "ETH", "PCIE", "SATA", "HDMI"};
    for (const char* rt : kPairRoots)
    {
        const std::string pSfx = std::string(rt) + "P";
        const std::string nSfx = std::string(rt) + "N";
        if (EndsWith(u, pSfx))
        {
            outBase = u.substr(0, u.size() - 1);
            outPol  = '+';
            return true;
        }
        if (EndsWith(u, nSfx))
        {
            outBase = u.substr(0, u.size() - 1);
            outPol  = '-';
            return true;
        }
    }
    return false;
}

std::string ClassifyFunctionalGroup(const TabularPinRow& row)
{
    const std::string u = UpperAscii(Trim(row.name));
    const std::string e = LowerAscii(Trim(row.electrical_type));

    if (e == "no_connect" || u == "NC" || u == "DNC" || StartsWith(u, "NC_") || StartsWith(u, "DNC"))
        return "NC";

    if (u == "GND" || u == "VSS" || u == "AGND" || u == "DGND" || u == "PGND" ||
        u == "GNDA" || u == "GNDX" || u == "AVSS" || u == "DVSS" || u == "EP" || u == "PAD" ||
        u == "SHIELD" || u == "THERMAL" || StartsWith(u, "GND") || StartsWith(u, "VSS") ||
        EndsWith(u, "_GND") || EndsWith(u, "_VSS"))
        return "GND";

    if (u == "VCC" || u == "VDD" || u == "VBUS" || u == "VIN" || u == "VBAT" ||
        u == "VSYS" || u == "VOUT" || u == "PMID" || u == "REGN" || u == "VDDA" ||
        u == "VDDD" || u == "VDDC" || u == "VDDIO" || u == "AVDD" || u == "DVDD" || u == "PVDD" ||
        u == "VBAT_IN" || u == "3V3" || u == "5V" || u == "VAC" || u == "SW" ||
        u == "BTST" || u == "BOOT_SW" || u == "VCAP" || StartsWith(u, "VCAP") ||
        u == "VREF+" || u == "VREF-" || u == "VREFA+" || u == "VREFA-" ||
        StartsWith(u, "VDD") || StartsWith(u, "VCC") || StartsWith(u, "VBUS") ||
        StartsWith(u, "VOUT") || StartsWith(u, "VIN") || e == "power_in" || e == "power_out")
    {
        if (u == "SW" || u == "BTST" || u == "VSYS" || u == "VOUT" || StartsWith(u, "VCAP") || e == "power_out")
            return "PowerOut";
        return "Power";
    }

    // Dedicated Debug / JTAG / SWD (even when multiplexed on a GPIO like PC0/TCK/SWCLK!)
    if (ContainsAny(u, {"SWDIO", "SWCLK", "SWO", "JTAG", "JTMS", "JTCK", "JTDI", "JTDO",
                        "NJTRST", "TCK", "TMS", "TDI", "TDO"}))
        return "Debug";

    // True System Oscillator / Crystal / External System Clock (NEVER match peripheral SPI/SSI/I2S clocks like PA2/SSI0CLK!)
    if (ContainsAny(u, {"XOSC", "OSC0", "OSC1", "OSC_IN", "OSC_OUT", "OSC32", "XTAL",
                        "HSE", "LSE", "CLKIN", "SYSCLK", "EXTCLK", "RTCCLK"}) ||
        u == "OSC" || u == "XIN" || u == "XOUT" || u == "CLK" || u == "MCLK")
        return "Clock";

    // Dedicated System Reset / Boot / Wake / Power-Enable Control (only when NOT a generic GPIO alternate like PE0/...)
    const bool isPortGpioPrefix =
        (u.size() >= 3 && u[0] == 'P' && (u[1] >= 'A' && u[1] <= 'Q') && std::isdigit(static_cast<unsigned char>(u[2])));

    if (!isPortGpioPrefix &&
        ContainsAny(u, {"RST", "NRST", "RESET", "BOOT", "WAKE", "EN", "CE", "SHDN", "OTG", "ILIM", "ICHG", "VSET", "TS"}))
        return "Control";
    if (isPortGpioPrefix && ContainsAny(u, {"NRST", "RESET", "BOOT0", "BOOT1", "WAKE"}))
        return "Control";

    // GPIO Port pins (PA0..PQ15) ALWAYS stay cleanly inside their native Port bank (PA, PB, PC, PD...)
    // instead of scattering PA2/SSI0Clk into Unit A or splitting one port across 3 different units!
    if (isPortGpioPrefix)
        return std::string("GPIO_P") + u[1];

    if (row.is_diff_pair)
        return "DiffPair";

    if (ContainsAny(u, {"USB", "CC1", "CC2", "SBU1", "SBU2", "VCONN"}))
        return "USB";

    if (ContainsAny(u, {"I2C", "SDA", "SCL"}))
        return "I2C";

    if (ContainsAny(u, {"SPI", "SSI", "MOSI", "MISO", "NSS", "SCK", "CS"}))
        return "SPI";

    if (ContainsAny(u, {"UART", "USART", "TXD", "RXD", "CTS", "RTS", "TX", "RX"}))
        return "UART";

    if (ContainsAny(u, {"ADC", "DAC", "AIN", "AOUT", "VREF", "COMP", "OP", "IN+", "IN-", "FB"}))
        return "Analog";

    if (ContainsAny(u, {"GPIO", "IO", "GP"}))
        return "GPIO";

    if (ContainsAny(u, {"STAT", "PG", "INT", "IRQ", "LED", "PWM", "OUT"}))
        return "Output";

    return "Signal";
}

int GroupOrderRank(std::string_view grp)
{
    if (grp == "Power") return 10;
    if (grp == "Clock") return 20;
    if (grp == "Control") return 30;
    if (grp == "Debug") return 40;
    if (grp == "DiffPair") return 50;
    if (grp == "USB") return 55;
    if (grp == "I2C") return 60;
    if (grp == "SPI") return 65;
    if (grp == "UART") return 70;
    if (grp == "Analog") return 75;
    if (grp == "PowerOut") return 80;
    if (grp == "Output") return 85;
    if (StartsWith(grp, "GPIO")) return 90;
    if (grp == "Signal") return 95;
    if (grp == "NC") return 110;
    if (grp == "GND") return 120;
    return 100;
}

void AnnotateDiffPairs(std::vector<TabularPinRow>& pins, int* outPairCount)
{
    struct Cand { size_t idx; char pol; };
    std::map<std::string, std::vector<Cand>> buckets;

    for (size_t i = 0; i < pins.size(); ++i)
    {
        pins[i].is_diff_pair = false;
        pins[i].diff_base_name.clear();
        pins[i].diff_polarity = 0;

        std::string base;
        char        pol = 0;
        if (ExtractDiffPairKey(pins[i].name, base, pol))
        {
            buckets[base].push_back({i, pol});
        }
    }

    int pairCnt = 0;
    for (const auto& [base, vec] : buckets)
    {
        bool hasP = false, hasN = false;
        for (const auto& c : vec)
        {
            if (c.pol == '+') hasP = true;
            if (c.pol == '-') hasN = true;
        }
        if (hasP && hasN)
        {
            ++pairCnt;
            for (const auto& c : vec)
            {
                pins[c.idx].is_diff_pair   = true;
                pins[c.idx].diff_base_name = base;
                pins[c.idx].diff_polarity  = c.pol;
            }
        }
    }
    if (outPairCount) *outPairCount = pairCnt;
}

}  // namespace

PinTableParseResult ParsePinTableText(std::string_view raw_text)
{
    PinTableParseResult res;
    if (raw_text.size() >= 3 &&
        static_cast<unsigned char>(raw_text[0]) == 0xEF &&
        static_cast<unsigned char>(raw_text[1]) == 0xBB &&
        static_cast<unsigned char>(raw_text[2]) == 0xBF)
    {
        raw_text.remove_prefix(3);
    }

    std::vector<std::string> lines;
    {
        std::istringstream iss{std::string(raw_text)};
        std::string        line;
        while (std::getline(iss, line))
        {
            const std::string t = Trim(line);
            if (!t.empty()) lines.push_back(t);
        }
    }
    if (lines.empty())
    {
        res.warnings.push_back("输入引脚表为空");
        return res;
    }

    // Detect delimiter across first non-empty lines
    int tabCnt = 0, commaCnt = 0, pipeCnt = 0, semiCnt = 0;
    for (size_t i = 0; i < std::min<size_t>(lines.size(), 8); ++i)
    {
        tabCnt   += static_cast<int>(std::count(lines[i].begin(), lines[i].end(), '\t'));
        commaCnt += static_cast<int>(std::count(lines[i].begin(), lines[i].end(), ','));
        pipeCnt  += static_cast<int>(std::count(lines[i].begin(), lines[i].end(), '|'));
        semiCnt  += static_cast<int>(std::count(lines[i].begin(), lines[i].end(), ';'));
    }

    enum class DelimKind { Tab, Comma, Semicolon, Pipe, Space };
    DelimKind dkind = DelimKind::Space;
    if (tabCnt >= 2 && tabCnt >= commaCnt && tabCnt >= pipeCnt)
    {
        dkind = DelimKind::Tab;
        res.detected_delimiter = "TSV";
    }
    else if (pipeCnt >= 2 && pipeCnt >= commaCnt)
    {
        dkind = DelimKind::Pipe;
        res.detected_delimiter = "PIPE";
    }
    else if (commaCnt >= 1)
    {
        dkind = DelimKind::Comma;
        res.detected_delimiter = "CSV";
    }
    else if (semiCnt >= 1)
    {
        dkind = DelimKind::Semicolon;
        res.detected_delimiter = "CSV";
    }
    else
    {
        dkind = DelimKind::Space;
        res.detected_delimiter = "SPACE";
    }

    auto parseLineCells = [&](std::string_view ln) -> std::vector<std::string>
    {
        if (dkind == DelimKind::Tab) return SplitCsvLine(ln, '\t');
        if (dkind == DelimKind::Comma) return SplitCsvLine(ln, ',');
        if (dkind == DelimKind::Semicolon) return SplitCsvLine(ln, ';');
        if (dkind == DelimKind::Pipe)
        {
            std::string trimmed = Trim(ln);
            if (!trimmed.empty() && trimmed.front() == '|') trimmed.erase(trimmed.begin());
            if (!trimmed.empty() && trimmed.back() == '|') trimmed.pop_back();
            return SplitCsvLine(trimmed, '|');
        }
        return SplitWhitespaceTokens(ln);
    };

    // Column index mapping (default: 0=number, 1=name, 2=type, 3=side, 4=group, 5=desc)
    int colNum = 0, colName = 1, colType = 2, colSide = 3, colGroup = 4, colDesc = 5;
    size_t startRow = 0;

    const auto firstCells = parseLineCells(lines[0]);
    int headerHits = 0;
    for (const auto& c : firstCells)
    {
        if (LooksLikeHeaderCell(c)) ++headerHits;
    }
    if (headerHits >= 2 || (firstCells.size() >= 2 && LooksLikeHeaderCell(firstCells[0]) && LooksLikeHeaderCell(firstCells[1])))
    {
        startRow = 1;
        colNum = colName = colType = colSide = colGroup = colDesc = -1;
        for (int ci = 0; ci < static_cast<int>(firstCells.size()); ++ci)
        {
            const std::string& raw = firstCells[static_cast<size_t>(ci)];
            const std::string  u   = UpperAscii(raw);
            if (colNum < 0 && (u == "PIN" || u == "PIN#" || u == "NO" || u == "NUM" || u == "NUMBER" ||
                               raw.find("脚号") != std::string::npos || raw.find("引脚号") != std::string::npos ||
                               raw.find("序号") != std::string::npos))
                colNum = ci;
            else if (colName < 0 && (u == "NAME" || u == "SIGNAL" || u == "PIN NAME" || u == "SYMBOL" ||
                                     raw.find("名称") != std::string::npos || raw.find("信号") != std::string::npos))
                colName = ci;
            else if (colType < 0 && (u == "TYPE" || u == "DIR" || u == "DIRECTION" || u == "I/O" || u == "ELECTRICAL" ||
                                     raw.find("类型") != std::string::npos || raw.find("方向") != std::string::npos))
                colType = ci;
            else if (colSide < 0 && (u == "SIDE" || u == "POS" || u == "POSITION" ||
                                     raw.find("方位") != std::string::npos || raw.find("位置") != std::string::npos))
                colSide = ci;
            else if (colGroup < 0 && (u == "GROUP" || u == "BANK" || u == "DOMAIN" ||
                                      raw.find("分组") != std::string::npos))
                colGroup = ci;
            else if (colDesc < 0 && (u == "DESC" || u == "DESCRIPTION" || u == "FUNCTION" || u == "NOTE" ||
                                     raw.find("说明") != std::string::npos || raw.find("功能") != std::string::npos))
                colDesc = ci;
        }
        if (colNum < 0) colNum = 0;
        if (colName < 0) colName = (colNum == 0 ? 1 : 0);
    }

    auto cellAt = [](const std::vector<std::string>& cells, int idx) -> std::string
    {
        if (idx < 0 || static_cast<size_t>(idx) >= cells.size()) return {};
        return Trim(cells[static_cast<size_t>(idx)]);
    };

    for (size_t i = startRow; i < lines.size(); ++i)
    {
        auto cells = parseLineCells(lines[i]);
        if (cells.empty() || LooksLikeMarkdownSeparator(cells))
        {
            ++res.skipped_rows;
            continue;
        }

        std::string num  = cellAt(cells, colNum);
        std::string name = cellAt(cells, colName);
        if (num.empty() && name.empty())
        {
            ++res.skipped_rows;
            continue;
        }
        // Single-column paste fallback: treat as pin name with sequential number
        if (cells.size() == 1)
        {
            name = num;
            num  = std::to_string(res.pins.size() + 1);
        }
        if (num.empty()) num = std::to_string(res.pins.size() + 1);
        if (name.empty()) name = "PIN" + num;

        TabularPinRow row;
        row.number          = num;
        row.name            = name;
        row.electrical_type = NormalizeElectricalTypeChineseAndEnglish(cellAt(cells, colType), name);
        row.side            = NormalizeSideToken(cellAt(cells, colSide));
        row.group           = cellAt(cells, colGroup);
        row.description     = cellAt(cells, colDesc);
        res.pins.push_back(std::move(row));
    }

    AnnotateDiffPairs(res.pins, &res.detected_diff_pairs);
    for (auto& r : res.pins)
    {
        if (r.group.empty()) r.group = ClassifyFunctionalGroup(r);
    }

    res.ok = !res.pins.empty();
    if (!res.ok) res.warnings.push_back("未解析到有效引脚行，请确认格式为：引脚号, 引脚名, 电气类型, 方位");
    return res;
}

std::string FormatPinTableCsv(const std::vector<TabularPinRow>& pins)
{
    std::ostringstream os;
    os << "Pin,Name,Type,Side,Group\n";
    for (const auto& p : pins)
    {
        os << lixteen::util::EscapeCsvCell(p.number) << ","
           << lixteen::util::EscapeCsvCell(p.name) << ","
           << lixteen::util::EscapeCsvCell(p.electrical_type) << ","
           << lixteen::util::EscapeCsvCell(p.side) << ","
           << lixteen::util::EscapeCsvCell(p.group) << "\n";
    }
    return os.str();
}

std::vector<TabularPinRow> AutoGroupAndArrangePins(
    const std::vector<TabularPinRow>& input_pins,
    PinArrangementStyle               style,
    bool                              respect_explicit_sides)
{
    std::vector<TabularPinRow> pins = input_pins;
    int diffPairs = 0;
    AnnotateDiffPairs(pins, &diffPairs);

    for (auto& p : pins)
    {
        p.electrical_type = NormalizeElectricalTypeChineseAndEnglish(p.electrical_type, p.name);
        p.group           = ClassifyFunctionalGroup(p);
    }

    // Never scatter >2 power/GND pins or >8-pin chips onto 4 sides — enforce clean 2-sided Left/Right horizontal pins!
    int pwrCnt = 0, gndCnt = 0;
    for (const auto& p : pins)
    {
        if (p.group == "Power") ++pwrCnt;
        else if (p.group == "GND") ++gndCnt;
    }
    const bool allowTopBottom =
        (style == PinArrangementStyle::PowerTopGndBottom) &&
        (pins.size() <= 8) && (pwrCnt <= 2) && (gndCnt <= 2);

    // Assign sides cleanly by functional engineering domain
    for (auto& p : pins)
    {
        const std::string curSide = NormalizeSideToken(p.side);
        if (respect_explicit_sides && curSide != "auto")
        {
            p.side = curSide;
            continue;
        }

        if (p.group == "Power")
        {
            p.side = allowTopBottom ? "top" : "left";
        }
        else if (p.group == "GND")
        {
            p.side = allowTopBottom ? "bottom" : "left";
        }
        else if (p.group == "PowerOut" || p.group == "Output" || p.group == "NC")
        {
            p.side = "right";
        }
        else if (p.group == "Clock" || p.group == "Control" || p.group == "Debug")
        {
            // When Power + GND sit on Left (2-sided IC style), put Clock/Reset/Debug cleanly on Right for symmetry!
            p.side = allowTopBottom ? "left" : "right";
        }
        else if (p.group == "DiffPair" || p.group == "USB" || p.group == "Analog")
        {
            p.side = "left";
        }
        else if (p.group == "I2C" || p.group == "SPI" || p.group == "UART")
        {
            p.side = "right";
        }
        else if (StartsWith(p.group, "GPIO"))
        {
            p.side = "right";
        }
        else
        {
            p.side = (p.electrical_type == "output" || p.electrical_type == "open_collector" ||
                      p.electrical_type == "power_out")
                         ? "right"
                         : "left";
        }
    }

    // Balance heavy right-only GPIO ports if right has >2x more pins than left (keeps IC aspect ratio crisp!)
    int leftCnt = 0, rightCnt = 0;
    for (const auto& p : pins)
    {
        if (p.side == "left") ++leftCnt;
        else if (p.side == "right") ++rightCnt;
    }
    if (rightCnt > leftCnt + 8)
    {
        // Move earliest GPIO port group(s) or excess signals to left until balanced
        std::vector<std::string> gpioGroups;
        for (const auto& p : pins)
        {
            if (p.side == "right" && StartsWith(p.group, "GPIO") &&
                std::find(gpioGroups.begin(), gpioGroups.end(), p.group) == gpioGroups.end())
            {
                gpioGroups.push_back(p.group);
            }
        }
        std::sort(gpioGroups.begin(), gpioGroups.end());
        for (const auto& grp : gpioGroups)
        {
            if (rightCnt <= leftCnt + 4) break;
            for (auto& p : pins)
            {
                if (p.side == "right" && p.group == grp)
                {
                    p.side = "left";
                    ++leftCnt;
                    --rightCnt;
                }
            }
        }
    }

    // Deterministic sort within each side: Group rank -> DiffPair base (with '+' immediately before '-') -> Natural name -> Natural pin#
    auto sideRank = [](std::string_view s) -> int
    {
        if (s == "left") return 0;
        if (s == "right") return 1;
        if (s == "top") return 2;
        return 3;
    };

    std::stable_sort(pins.begin(), pins.end(), [&](const TabularPinRow& a, const TabularPinRow& b)
    {
        const int sa = sideRank(a.side);
        const int sb = sideRank(b.side);
        if (sa != sb) return sa < sb;

        const int ga = GroupOrderRank(a.group);
        const int gb = GroupOrderRank(b.group);
        if (ga != gb) return ga < gb;
        if (a.group != b.group) return a.group < b.group;

        if (a.is_diff_pair && b.is_diff_pair)
        {
            if (a.diff_base_name != b.diff_base_name)
                return NaturalLess(a.diff_base_name, b.diff_base_name);
            if (a.diff_polarity != b.diff_polarity)
                return a.diff_polarity == '+';  // Always place P/+ immediately before N/-
        }
        if (a.name != b.name) return NaturalLess(a.name, b.name);
        return NaturalLess(a.number, b.number);
    });

    return pins;
}

SymbolTableSpec MakePresetSymbolTableSpec(std::string_view preset_id)
{
    SymbolTableSpec spec;
    const std::string key = LowerAscii(preset_id);

    if (key == "buck_24" || key == "charger")
    {
        spec.symbol_name      = "BQ25606RGER_Custom";
        spec.reference_prefix = "U";
        spec.default_value    = "BQ25606RGER";
        spec.mpn              = "BQ25606RGER";
        spec.manufacturer     = "Texas Instruments";
        spec.lcsc_part        = "C412630";
        spec.category         = "power_ic";
        spec.description      = "3A 1-Cell Li-Ion Buck Charger with NVDC Power Path";
        spec.specs            = "5V/3A Fast Charge, VQFN-24";
        const char* csv =
            "Pin,Name,Type\n"
            "24,VBUS,power_in\n1,VAC,input\n23,PMID,power_out\n22,REGN,power_out\n"
            "3,USB_D+,bidirectional\n4,USB_D-,bidirectional\n"
            "8,ILIM,passive\n10,ICHG,passive\n9,CE,input\n6,OTG,input\n11,TS,input\n12,VSET,input\n"
            "19,SW,power_out\n20,SW,power_out\n21,BTST,passive\n15,SYS,power_out\n16,SYS,power_out\n"
            "13,BAT,bidirectional\n14,BAT,bidirectional\n7,PG,open_collector\n5,STAT,open_collector\n"
            "2,NC,no_connect\n17,GND,power_in\n18,GND,power_in\n25,EP,power_in\n";
        spec.pins = AutoGroupAndArrangePins(ParsePinTableText(csv).pins, spec.arrangement);
        return spec;
    }

    if (key == "usbc_16" || key == "usbc")
    {
        spec.symbol_name      = "USB_C_16P_Custom";
        spec.reference_prefix = "J";
        spec.default_value    = "USB-C-16P";
        spec.mpn              = "TYPE-C-31-M-12";
        spec.manufacturer     = "Korean Hroparts";
        spec.lcsc_part        = "C165948";
        spec.category         = "connector";
        spec.description      = "16-Pin USB 2.0 Type-C Receptacle";
        spec.specs            = "5V/3A USB-C SMD";
        const char* csv =
            "Pin,Name,Type\n"
            "A4,VBUS,power_in\nA9,VBUS,power_in\nB4,VBUS,power_in\nB9,VBUS,power_in\n"
            "A5,CC1,bidirectional\nB5,CC2,bidirectional\n"
            "A6,USB_D+,bidirectional\nB6,USB_D+,bidirectional\n"
            "A7,USB_D-,bidirectional\nB7,USB_D-,bidirectional\n"
            "A8,SBU1,passive\nB8,SBU2,passive\n"
            "A1,GND,power_in\nA12,GND,power_in\nB1,GND,power_in\nB12,GND,power_in\nSH,SHIELD,passive\n";
        spec.pins = AutoGroupAndArrangePins(ParsePinTableText(csv).pins, spec.arrangement);
        return spec;
    }

    if (key == "opamp_8" || key == "analog")
    {
        spec.symbol_name      = "LM358_DualOpAmp";
        spec.reference_prefix = "U";
        spec.default_value    = "LM358DR";
        spec.mpn              = "LM358DR";
        spec.manufacturer     = "Texas Instruments";
        spec.lcsc_part        = "C7950";
        spec.category         = "analog_logic";
        spec.description      = "Dual General-Purpose Operational Amplifier";
        spec.specs            = "3-32V Dual OpAmp SOIC-8";
        const char* csv =
            "Pin,Name,Type\n"
            "8,VCC,power_in\n4,GND,power_in\n"
            "3,IN1+,input\n2,IN1-,input\n1,OUT1,output\n"
            "5,IN2+,input\n6,IN2-,input\n7,OUT2,output\n";
        spec.pins = AutoGroupAndArrangePins(ParsePinTableText(csv).pins, spec.arrangement);
        return spec;
    }

    // Default: STM32G0 / Cortex-M0+ 32-pin QFN/LQFP MCU preset
    spec.symbol_name      = "STM32G030K6T6_Custom";
    spec.reference_prefix = "U";
    spec.default_value    = "STM32G030K6T6";
    spec.mpn              = "STM32G030K6T6";
    spec.manufacturer     = "STMicroelectronics";
    spec.lcsc_part        = "C529330";
    spec.category         = "power_ic";
    spec.description      = "ARM Cortex-M0+ 64MHz MCU 32KB Flash 8KB RAM";
    spec.specs            = "3.3V LQFP-32 64MHz";
    const char* csv =
        "Pin,Name,Type\n"
        "4,VDD,power_in\n5,VDDA,power_in\n6,VSS,power_in\n32,VSSA,power_in\n"
        "2,OSC_IN,input\n3,OSC_OUT,output\n7,NRST,input\n31,BOOT0,input\n"
        "23,SWDIO,bidirectional\n24,SWCLK,input\n"
        "18,USB_D+,bidirectional\n19,USB_D-,bidirectional\n"
        "29,I2C1_SCL,bidirectional\n30,I2C1_SDA,bidirectional\n"
        "12,SPI1_SCK,bidirectional\n13,SPI1_MISO,bidirectional\n14,SPI1_MOSI,bidirectional\n11,SPI1_NSS,bidirectional\n"
        "16,USART1_TX,output\n17,USART1_RX,input\n"
        "8,PA0,bidirectional\n9,PA1,bidirectional\n10,PA2,bidirectional\n15,PA3,bidirectional\n"
        "20,PB0,bidirectional\n21,PB1,bidirectional\n22,PB2,bidirectional\n25,PB3,bidirectional\n"
        "26,PB4,bidirectional\n27,PB5,bidirectional\n28,PB6,bidirectional\n1,PC14,bidirectional\n";
    spec.pins = AutoGroupAndArrangePins(ParsePinTableText(csv).pins, spec.arrangement);
    return spec;
}

agent::SynthSymbolSpec BuildSynthSymbolSpecFromTable(
    const SymbolTableSpec& spec,
    SymbolPreviewGeometry* out_preview)
{
    agent::SynthSymbolSpec syn;
    syn.name              = spec.symbol_name.empty() ? "Lixteen_Custom_IC" : spec.symbol_name;
    syn.archetype         = "ic";
    syn.reference_prefix  = spec.reference_prefix.empty() ? "U" : spec.reference_prefix;
    syn.default_value     = spec.default_value.empty() ? syn.name : spec.default_value;
    syn.default_footprint = spec.footprint_fpid;
    syn.description       = spec.description;
    syn.datasheet_url     = spec.datasheet_url;
    syn.lcsc_part         = spec.lcsc_part;
    syn.mpn               = spec.mpn;
    syn.manufacturer      = spec.manufacturer;
    syn.specs             = spec.specs;

    std::set<std::string> explicitSidePinNums;
    for (const auto& p : spec.pins)
    {
        const std::string sd = NormalizeSideToken(p.side);
        if (sd == "left" || sd == "right" || sd == "top" || sd == "bottom")
        {
            explicitSidePinNums.insert(p.number);
        }
    }

    std::vector<TabularPinRow> arranged = spec.pins;
    bool hasAnyAuto = false;
    for (const auto& p : arranged)
    {
        if (NormalizeSideToken(p.side) == "auto")
        {
            hasAnyAuto = true;
            break;
        }
    }
    if (hasAnyAuto)
    {
        arranged = AutoGroupAndArrangePins(arranged, spec.arrangement, true);
    }
    int diffPairs = 0;
    AnnotateDiffPairs(arranged, &diffPairs);

    // Auto-partition large chips (> 64 pins by default, configurable) into clean, balanced 2-sided functional multi-units
    bool hasExplicitMultiUnit = false;
    for (const auto& p : arranged)
    {
        if (p.unit > 1) { hasExplicitMultiUnit = true; break; }
    }
    syn.unit_names = spec.unit_names;
    const std::size_t partThreshold = (spec.auto_partition_threshold > 0) ? spec.auto_partition_threshold : 65;
    if (!hasExplicitMultiUnit && spec.auto_partition_units && arranged.size() >= partThreshold)
    {
        std::vector<size_t> sysIdx;
        std::vector<size_t> busIdx;
        std::map<std::string, std::vector<size_t>> gpioPortMap;
        std::vector<size_t> otherGpioIdx;

        for (size_t i = 0; i < arranged.size(); ++i)
        {
            auto& p = arranged[i];
            if (p.group.empty()) p.group = ClassifyFunctionalGroup(p);

            if (p.group == "Power" || p.group == "GND" || p.group == "PowerOut" ||
                p.group == "Clock" || p.group == "Control" || p.group == "Debug")
            {
                sysIdx.push_back(i);
            }
            else if (p.group == "USB" || p.group == "DiffPair" || p.group == "I2C" ||
                     p.group == "SPI" || p.group == "UART" || p.group == "Analog")
            {
                busIdx.push_back(i);
            }
            else if (StartsWith(p.group, "GPIO_P"))
            {
                gpioPortMap[p.group].push_back(i);
            }
            else
            {
                otherGpioIdx.push_back(i);
            }
        }

        syn.unit_names.clear();
        int nextUnit = 1;

        // Unit 1: Power, Clock, Reset & Debug (strictly 2-sided: LEFT=Power+GND, RIGHT=Clock+Reset+Debug+PowerOut)
        if (!sysIdx.empty())
        {
            const int uSys = nextUnit++;
            for (size_t idx : sysIdx)
            {
                auto& p = arranged[idx];
                p.unit  = uSys;
                if (p.group == "Power" || p.group == "GND") p.side = "left";
                else p.side = "right";
            }
            syn.unit_names.push_back("Unit " + std::string(1, static_cast<char>('A' + uSys - 1)) +
                                     " · Power, Clock & Debug");
        }

        // Optional Unit for dedicated non-GPIO Buses & Analog if significant (>= 4 pins)
        if (busIdx.size() >= 4)
        {
            const int uBus = nextUnit++;
            for (size_t idx : busIdx)
            {
                arranged[idx].unit = uBus;
            }
            syn.unit_names.push_back("Unit " + std::string(1, static_cast<char>('A' + uBus - 1)) +
                                     " · Buses & Analog");
        }
        else
        {
            otherGpioIdx.insert(otherGpioIdx.end(), busIdx.begin(), busIdx.end());
        }

        // Pack GPIO Ports cleanly into balanced units (~28-36 pins per unit max, never splitting a port!)
        if (!gpioPortMap.empty())
        {
            constexpr size_t kMaxPinsPerGpioUnit = 36;
            std::vector<std::string> curPorts;
            std::vector<size_t>      curIndices;

            auto flushGpioUnit = [&]()
            {
                if (curIndices.empty()) return;
                const int uG = nextUnit++;
                for (size_t idx : curIndices) arranged[idx].unit = uG;

                auto shortPort = [](const std::string& g) -> std::string {
                    return StartsWith(g, "GPIO_") ? g.substr(5) : g;
                };
                std::string portSpan = shortPort(curPorts.front());
                if (curPorts.size() > 1) portSpan += "~" + shortPort(curPorts.back());
                syn.unit_names.push_back("Unit " + std::string(1, static_cast<char>('A' + uG - 1)) +
                                         " · GPIO " + portSpan);
                curPorts.clear();
                curIndices.clear();
            };

            for (const auto& [portKey, indices] : gpioPortMap)
            {
                if (!curIndices.empty() && curIndices.size() + indices.size() > kMaxPinsPerGpioUnit)
                {
                    flushGpioUnit();
                }
                curPorts.push_back(portKey);
                curIndices.insert(curIndices.end(), indices.begin(), indices.end());
            }
            flushGpioUnit();
        }

        if (!otherGpioIdx.empty())
        {
            // Attach tiny leftover pins (e.g. NC / misc) to last GPIO unit or create a dedicated unit
            if (otherGpioIdx.size() <= 8 && nextUnit > 2)
            {
                for (size_t idx : otherGpioIdx) arranged[idx].unit = nextUnit - 1;
            }
            else
            {
                const int uMisc = nextUnit++;
                for (size_t idx : otherGpioIdx) arranged[idx].unit = uMisc;
                syn.unit_names.push_back("Unit " + std::string(1, static_cast<char>('A' + uMisc - 1)) +
                                         " · GPIO & Misc");
            }
        }
    }

    // Per-unit 2-sided Left/Right balancing & deterministic group sorting (ZERO 4-sided pins on multi-unit chips!)
    int maxUnitNum = 1;
    for (const auto& p : arranged) maxUnitNum = std::max(maxUnitNum, std::max(1, p.unit));
    if (maxUnitNum > 1)
    {
        for (int u = 1; u <= maxUnitNum; ++u)
        {
            std::vector<size_t> uIdx;
            for (size_t i = 0; i < arranged.size(); ++i)
            {
                if (std::max(1, arranged[i].unit) == u) uIdx.push_back(i);
            }
            if (uIdx.empty()) continue;

            // Force any lingering auto-assigned top/bottom pins into crisp Left/Right while preserving explicit user sides
            bool isPowerUnit     = false;
            bool allExplicitUnit = true;
            for (size_t idx : uIdx)
            {
                auto& p = arranged[idx];
                p.side  = NormalizeSideToken(p.side);
                const bool isExplicit = (explicitSidePinNums.count(p.number) > 0);
                if (!isExplicit)
                    allExplicitUnit = false;
                if (p.group == "Power" || p.group == "GND")
                    isPowerUnit = true;
                if (!isExplicit && (p.side == "top" || p.side == "bottom"))
                {
                    p.side = (p.group == "Power" || p.group == "GND") ? "left" : "right";
                }
            }

            if (allExplicitUnit)
            {
                // Keep all caller-specified sides (left / right / top / bottom) intact
            }
            else if (isPowerUnit)
            {
                // Unit A: Left = Power (top) + GND (bottom), Right = Clock + Reset + Debug + PowerOut
                for (size_t idx : uIdx)
                {
                    auto& p = arranged[idx];
                    if (explicitSidePinNums.count(p.number) > 0)
                        continue;
                    if (p.group == "Power" || p.group == "GND") p.side = "left";
                    else p.side = "right";
                }
            }
            else
            {
                // Balance whole functional/GPIO port groups evenly between Left and Right!
                std::vector<std::string> grpOrder;
                std::map<std::string, std::vector<size_t>> grpBuckets;
                for (size_t idx : uIdx)
                {
                    if (explicitSidePinNums.count(arranged[idx].number) > 0)
                        continue;
                    const std::string g = arranged[idx].group.empty() ? "Signal" : arranged[idx].group;
                    if (grpBuckets.find(g) == grpBuckets.end()) grpOrder.push_back(g);
                    grpBuckets[g].push_back(idx);
                }
                std::sort(grpOrder.begin(), grpOrder.end(), [](const std::string& a, const std::string& b) {
                    const int ra = GroupOrderRank(a), rb = GroupOrderRank(b);
                    if (ra != rb) return ra < rb;
                    return NaturalLess(a, b);
                });

                const size_t halfTarget = (uIdx.size() + 1) / 2;
                size_t leftCount = 0;
                if (grpOrder.size() == 1)
                {
                    // Single large group -> split cleanly top-half Left, bottom-half Right
                    auto& vec = grpBuckets[grpOrder[0]];
                    std::sort(vec.begin(), vec.end(), [&](size_t ia, size_t ib) {
                        if (arranged[ia].name != arranged[ib].name)
                            return NaturalLess(arranged[ia].name, arranged[ib].name);
                        return NaturalLess(arranged[ia].number, arranged[ib].number);
                    });
                    for (size_t k = 0; k < vec.size(); ++k)
                        arranged[vec[k]].side = (k < halfTarget) ? "left" : "right";
                }
                else
                {
                    for (const auto& g : grpOrder)
                    {
                        const auto& vec = grpBuckets[g];
                        const bool putLeft = (leftCount == 0) || (leftCount + vec.size() <= halfTarget + 3);
                        for (size_t idx : vec) arranged[idx].side = putLeft ? "left" : "right";
                        if (putLeft) leftCount += vec.size();
                    }
                }
            }
        }

        // Re-sort deterministically by (unit, side, group rank, natural name, pin#)
        std::stable_sort(arranged.begin(), arranged.end(), [&](const TabularPinRow& a, const TabularPinRow& b) {
            if (a.unit != b.unit) return a.unit < b.unit;
            auto sr = [](std::string_view s) {
                if (s == "left") return 0;
                if (s == "right") return 1;
                if (s == "top") return 2;
                return 3;
            };
            if (sr(a.side) != sr(b.side)) return sr(a.side) < sr(b.side);
            const int ga = GroupOrderRank(a.group), gb = GroupOrderRank(b.group);
            if (ga != gb) return ga < gb;
            if (a.group != b.group) return NaturalLess(a.group, b.group);
            if (a.is_diff_pair && b.is_diff_pair && a.diff_base_name == b.diff_base_name && a.diff_polarity != b.diff_polarity)
                return a.diff_polarity == '+';
            if (a.name != b.name) return NaturalLess(a.name, b.name);
            return NaturalLess(a.number, b.number);
        });
    }

    for (const auto& p : arranged)
    {
        agent::SynthPinSpec sp;
        sp.number          = p.number;
        sp.name            = p.name;
        sp.electrical_type = NormalizeElectricalTypeChineseAndEnglish(p.electrical_type, p.name);
        const std::string sd = NormalizeSideToken(p.side);
        sp.side            = (sd == "auto") ? "left" : sd;
        sp.unit            = p.unit >= 1 ? p.unit : 1;
        syn.pins.push_back(std::move(sp));
    }

    if (out_preview)
    {
        std::vector<agent::SynthSymbolPinInfo> infos;
        double bw = 20.32, bh = 25.40;
        (void)agent::SynthesizeKiCadSymbolEntry(syn, &infos, &bw, &bh);

        SymbolPreviewGeometry prev;
        prev.body_w_mm       = bw;
        prev.body_h_mm       = bh;
        prev.diff_pair_count = diffPairs;

        for (size_t i = 0; i < infos.size(); ++i)
        {
            const auto& info = infos[i];
            SymbolPreviewPin pp;
            pp.number          = info.number;
            pp.name            = info.name;
            pp.electrical_type = info.electrical_type;
            if (i < arranged.size())
            {
                pp.side         = arranged[i].side;
                pp.group        = arranged[i].group;
                pp.is_diff_pair = arranged[i].is_diff_pair;
            }
            pp.x_mm = info.offset_x_mm;
            pp.y_mm = info.offset_y_mm;
            constexpr double kPinLen = 3.81;
            pp.body_x_mm = info.offset_x_mm - info.out_dx * kPinLen;
            pp.body_y_mm = info.offset_y_mm - info.out_dy * kPinLen;

            if (pp.side == "left") ++prev.left_count;
            else if (pp.side == "right") ++prev.right_count;
            else if (pp.side == "top") ++prev.top_count;
            else if (pp.side == "bottom") ++prev.bottom_count;
            prev.pins.push_back(std::move(pp));
        }
        *out_preview = std::move(prev);
    }

    return syn;
}

bool WriteTabularSymbolToKiCadLib(
    const std::filesystem::path& sym_lib_path,
    const SymbolTableSpec&       spec,
    std::string*                 out_symbol_name,
    std::string*                 out_error)
{
    if (spec.pins.empty())
    {
        if (out_error) *out_error = "请至少添加一个有效引脚后再生成符号库";
        return false;
    }
    const agent::SynthSymbolSpec syn = BuildSynthSymbolSpecFromTable(spec, nullptr);
    if (out_symbol_name) *out_symbol_name = syn.name;
    return agent::UpsertSymbolsIntoKiCadSymLib(sym_lib_path, {syn}, out_error);
}

}  // namespace lixteen::library
