#include "lixteen/agent/sch_synthesis.h"
#include "agent/sch_synthesis_internal.h"
#include "lixteen/util/sexpr.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <unordered_map>

namespace lixteen::agent
{
namespace
{

using lixteen::util::EscapeSexprString;
using lixteen::util::StripLibPrefix;
using lixteen::util::ToLowerAscii;

using lixteen::agent::sch_detail::TryParseTrailingInt;

void EmitSingleGridSegment(std::vector<std::string>& lines,
                           const std::string& prefix,
                           double x1, double y1,
                           double x2, double y2,
                           double stroke_mm = 0.254,
                           const std::string& indent = "\t\t\t")
{
    lines.push_back(
        indent + "(" + prefix + " (pts (xy " + FormatCoordMm(x1) + " " + FormatCoordMm(y1) +
        ") (xy " + FormatCoordMm(x2) + " " + FormatCoordMm(y2) +
        ")) (stroke (width " + FormatCoordMm(stroke_mm) + ") (type solid)))");
}

void EmitPinLine(std::vector<std::string>& lines,
                 const std::string& elec_type,
                 double x_mm, double y_mm, int lib_angle_deg, double len_mm,
                 const std::string& name, const std::string& number,
                 bool hide_pin = false)
{
    std::ostringstream ss;
    ss << "\t\t\t(pin " << elec_type << " line (at "
       << FormatCoordMm(x_mm) << " " << FormatCoordMm(y_mm) << " " << lib_angle_deg
       << ") (length " << FormatCoordMm(len_mm) << ")";
    if (hide_pin)
    {
        ss << " (hide yes)";
    }
    lines.push_back(ss.str());
    lines.push_back("\t\t\t\t(name \"" + EscapeSexprString(name) +
                    "\" (effects (font (size 1.05 1.05))))");
    lines.push_back("\t\t\t\t(number \"" + EscapeSexprString(number) +
                    "\" (effects (font (size 0.86 0.86))))");
    lines.push_back("\t\t\t)");
}

SynthSymbolPinInfo MakePinInfo(const SynthPinSpec& raw,
                               double sch_dx, double sch_dy,
                               int lib_angle_deg, int out_dx, int out_dy)
{
    SynthSymbolPinInfo info;
    info.number          = raw.number;
    info.name            = raw.name;
    info.electrical_type = NormalizePinElectricalType(raw.electrical_type);
    info.offset_x_mm     = sch_dx;
    info.offset_y_mm     = sch_dy;
    info.sch_angle_deg   = lib_angle_deg;
    info.out_dx          = out_dx;
    info.out_dy          = out_dy;
    return info;
}

bool TryParseSymbolNameFromBlockHeader(std::string_view block, std::string& out_name)
{
    const std::size_t q1 = block.find('"');
    if (q1 == std::string_view::npos)
    {
        return false;
    }
    std::string res;
    for (std::size_t i = q1 + 1; i < block.size(); ++i)
    {
        if (block[i] == '\\' && i + 1 < block.size())
        {
            res.push_back(block[i + 1]);
            ++i;
            continue;
        }
        if (block[i] == '"')
        {
            out_name = std::move(res);
            return true;
        }
        res.push_back(block[i]);
    }
    return false;
}

std::vector<std::string> ExtractTopLevelSymbolBlocks(std::string_view file_text)
{
    std::vector<std::string> blocks;
    std::size_t pos = 0;
    while (pos < file_text.size())
    {
        const std::size_t found = file_text.find("(symbol ", pos);
        if (found == std::string_view::npos)
        {
            break;
        }

        // Check paren nesting depth prior to `(symbol ` so we only match depth == 1 top-level entries.
        int depth = 0;
        bool in_str = false;
        for (std::size_t k = 0; k < found; ++k)
        {
            const char ch = file_text[k];
            if (in_str)
            {
                if (ch == '\\' && k + 1 < found)
                {
                    ++k;
                }
                else if (ch == '"')
                {
                    in_str = false;
                }
            }
            else
            {
                if (ch == '"')
                {
                    in_str = true;
                }
                else if (ch == '(')
                {
                    ++depth;
                }
                else if (ch == ')')
                {
                    --depth;
                }
            }
        }

        if (depth != 1)
        {
            pos = found + 8;
            continue;
        }

        int block_depth = 0;
        in_str = false;
        std::size_t end = found;
        for (; end < file_text.size(); ++end)
        {
            const char ch = file_text[end];
            if (in_str)
            {
                if (ch == '\\' && end + 1 < file_text.size())
                {
                    ++end;
                }
                else if (ch == '"')
                {
                    in_str = false;
                }
            }
            else
            {
                if (ch == '"')
                {
                    in_str = true;
                }
                else if (ch == '(')
                {
                    ++block_depth;
                }
                else if (ch == ')')
                {
                    --block_depth;
                    if (block_depth == 0)
                    {
                        blocks.emplace_back(file_text.substr(found, end - found + 1));
                        pos = end + 1;
                        break;
                    }
                }
            }
        }
        if (block_depth != 0)
        {
            break;
        }
    }
    return blocks;
}

}  // namespace

int MmToGrid50Mil(double mm)
{
    return static_cast<int>(std::llround(mm / kSchGrid50MilMm));
}

double Grid50MilToMm(int grid)
{
    return static_cast<double>(grid) * kSchGrid50MilMm;
}

double SnapToGrid50MilMm(double mm)
{
    return Grid50MilToMm(MmToGrid50Mil(mm));
}

double SnapToGrid100MilMm(double mm)
{
    const long long g = std::llround(mm / kSchGrid100MilMm);
    return static_cast<double>(g) * kSchGrid100MilMm;
}

std::string FormatCoordMm(double mm)
{
    if (std::abs(mm) < 1e-6)
    {
        return "0";
    }
    char buf[48] = {};
    std::snprintf(buf, sizeof(buf), "%.4f", mm);
    std::string s(buf);
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0')
        {
            s.pop_back();
        }
        if (!s.empty() && s.back() == '.')
        {
            s.pop_back();
        }
    }
    if (s == "-0")
    {
        return "0";
    }
    return s;
}

std::string NormalizePinElectricalType(std::string_view raw)
{
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.front()))) raw.remove_prefix(1);
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) raw.remove_suffix(1);
    const std::string low = ToLowerAscii(raw);
    if (low == "input" || low == "in" || low == "i") return "input";
    if (low == "output" || low == "out" || low == "o") return "output";
    if (low == "bidirectional" || low == "bidir" || low == "bi" || low == "io" || low == "i/o" || low == "inout")
        return "bidirectional";
    if (low == "tri_state" || low == "tri-state" || low == "tristate" || low == "tri" || low == "3state")
        return "tri_state";
    if (low == "passive" || low == "pas") return "passive";
    if (low == "free" || low == "nic") return "free";
    if (low == "unspecified" || low == "unspec") return "unspecified";
    if (low == "power_in" || low == "power-in" || low == "power_input" || low == "power" ||
        low == "pwr_in" || low == "pwr" || low == "gnd" || low == "vcc" || low == "vdd" || low == "vss")
        return "power_in";
    if (low == "power_out" || low == "power-out" || low == "power_output" || low == "pwr_out" ||
        low == "pwro" || low == "vout")
        return "power_out";
    if (low == "open_collector" || low == "open-collector" || low == "oc" ||
        low == "open_drain" || low == "open-drain" || low == "od")
        return "open_collector";
    if (low == "open_emitter" || low == "open-emitter" || low == "oe" ||
        low == "open_source" || low == "open-source")
        return "open_emitter";
    if (low == "no_connect" || low == "no-connect" || low == "noconnect" || low == "nc" ||
        low == "unconnected" || low == "not_connected")
        return "no_connect";
    return "passive";
}

std::string NormalizePinSide(std::string_view raw)
{
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.front()))) raw.remove_prefix(1);
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) raw.remove_suffix(1);
    const std::string low = ToLowerAscii(raw);
    if (low == "right" || low == "r" || low == "east") return "right";
    if (low == "top" || low == "t" || low == "up" || low == "u" || low == "north") return "top";
    if (low == "bottom" || low == "bot" || low == "b" || low == "down" || low == "d" || low == "south")
        return "bottom";
    return "left";
}

std::string FormatCompactFootprintBadge(std::string_view raw_footprint)
{
    std::string item = StripLibPrefix(raw_footprint);
    while (!item.empty() && (item.front() == ' ' || item.front() == '\t')) item.erase(item.begin());
    while (!item.empty() && (item.back() == ' ' || item.back() == '\t')) item.pop_back();
    if (item.empty()) return {};

    const std::string low = ToLowerAscii(item);

    // 0. Specialized crystals, tactile switches, and test points (before generic 0805 checks)
    if (low.find("testpoint") != std::string::npos || low == "tp")
    {
        return "TP-1.5";
    }
    if (low.find("3225") != std::string::npos)
    {
        return "SMD-3225";
    }
    if (low.find("sw_smd") != std::string::npos)
    {
        return "SMD-2P";
    }

    // 1. Common SMD passive package codes (e.g., R_0603, C_0402_1005Metric, LED_0805)
    static constexpr const char* kPassiveCodes[] = {
        "0201", "0402", "0603", "0805", "1206", "1210", "1812", "2010", "2512"
    };
    for (const char* code : kPassiveCodes)
    {
        const std::size_t hit = low.find(code);
        if (hit != std::string::npos)
        {
            const bool left_ok = (hit == 0 || low[hit - 1] == '_' || low[hit - 1] == '-' ||
                                  low[hit - 1] == ' ');
            const std::size_t after = hit + std::strlen(code);
            const bool right_ok = (after == low.size() || low[after] == '_' ||
                                   low[after] == '-' || low[after] == ' ');
            if (left_ok && right_ok)
            {
                return std::string(code);
            }
        }
    }

    // 2. Pin headers: PinHeader_1x04_P2.54mm_Vertical -> HDR-1x4
    if (low.find("pinheader_") != std::string::npos)
    {
        const std::size_t x_pos = low.find('x', low.find("pinheader_") + 10);
        if (x_pos != std::string::npos && x_pos > 0 && std::isdigit(static_cast<unsigned char>(low[x_pos - 1])))
        {
            std::string rows(1, low[x_pos - 1]);
            std::string cols;
            for (std::size_t j = x_pos + 1;
                 j < low.size() && std::isdigit(static_cast<unsigned char>(low[j])); ++j)
            {
                cols.push_back(low[j]);
            }
            if (!cols.empty())
            {
                const int col_n = std::atoi(cols.c_str());
                if (col_n > 0)
                {
                    return "HDR-" + rows + "x" + std::to_string(col_n);
                }
            }
        }
        return "HDR";
    }

    // 3. USB-C receptacles & Mounting holes
    if (low.find("usb_c") != std::string::npos || low.find("type_c") != std::string::npos)
    {
        return "USB-C";
    }
    if (low.rfind("mountinghole_", 0) == 0)
    {
        std::string tail = item.substr(13);
        const std::size_t u_pos = tail.find('_');
        if (u_pos != std::string::npos) tail.resize(u_pos);
        const std::size_t mm_pos = ToLowerAscii(tail).find("mm");
        if (mm_pos != std::string::npos) tail.resize(mm_pos);
        return tail.empty() ? "MH" : ("MH-" + tail);
    }

    // 4. Strip single-letter KiCad passive/diode prefix (D_SOD123 -> SOD123, C_Polarized -> C_Pol)
    if (item.size() > 3 && item[1] == '_' &&
        (item[0] == 'D' || item[0] == 'R' || item[0] == 'C' || item[0] == 'L'))
    {
        item = item.substr(2);
    }

    // 5. Drop verbose mechanical dimension suffix after first '_' when meaningful stem precedes it
    const std::size_t us = item.find('_');
    if (us != std::string::npos && us >= 3)
    {
        item.resize(us);
    }

    if (item.size() > 14)
    {
        item.resize(14);
    }
    return item;
}

bool IsBuiltinSymbolTemplate(std::string_view name_or_id)
{
    SynthSymbolSpec dummy;
    return TryBuildBuiltinSymbolSpec(name_or_id, dummy);
}

bool TryBuildBuiltinSymbolSpec(std::string_view name_or_id, SynthSymbolSpec& out_spec)
{
    const std::string item = StripLibPrefix(name_or_id);
    const std::string low  = ToLowerAscii(item);

    if (low == "r" || low == "res" || low == "resistor")
    {
        out_spec = {
            .name              = "R",
            .archetype         = "resistor",
            .reference_prefix  = "R",
            .default_value     = "10k",
            .default_footprint = "R_0603",
            .description       = "Standard resistor",
            .pins              = {
                {"1", "~", "passive", "left"},
                {"2", "~", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "c" || low == "cap" || low == "capacitor")
    {
        out_spec = {
            .name              = "C",
            .archetype         = "capacitor",
            .reference_prefix  = "C",
            .default_value     = "100nF",
            .default_footprint = "C_0603",
            .description       = "Unpolarized capacitor",
            .pins              = {
                {"1", "~", "passive", "left"},
                {"2", "~", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "c_electrolytic" || low == "c_elec" || low == "c_pol" || low == "c_polarized" ||
        low == "cp" || low == "cp1" || low == "electrolytic" || low == "capacitor_elec")
    {
        out_spec = {
            .name              = "C_Electrolytic",
            .archetype         = "capacitor_elec",
            .reference_prefix  = "C",
            .default_value     = "100uF",
            .default_footprint = "CP_Elec_6.3x5.4",
            .description       = "Polarized aluminum electrolytic capacitor (Pin 1 = +, Pin 2 = -)",
            .pins              = {
                {"1", "+", "passive", "left"},
                {"2", "-", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "c_tantalum" || low == "c_tant" || low == "tantalum" || low == "capacitor_tant")
    {
        out_spec = {
            .name              = "C_Tantalum",
            .archetype         = "capacitor_tant",
            .reference_prefix  = "C",
            .default_value     = "10uF",
            .default_footprint = "CP_Tant_CaseA_3216",
            .description       = "Polarized tantalum capacitor (Pin 1 = +, Pin 2 = -)",
            .pins              = {
                {"1", "+", "passive", "left"},
                {"2", "-", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "l" || low == "inductor")
    {
        out_spec = {
            .name              = "L",
            .archetype         = "inductor",
            .reference_prefix  = "L",
            .default_value     = "10uH",
            .default_footprint = "L_0805",
            .description       = "Inductor",
            .pins              = {
                {"1", "~", "passive", "left"},
                {"2", "~", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "d" || low == "diode")
    {
        out_spec = {
            .name              = "D",
            .archetype         = "diode",
            .reference_prefix  = "D",
            .default_value     = "1N4148",
            .default_footprint = "D_SOD123",
            .description       = "Diode",
            .pins              = {
                {"1", "K", "passive", "left"},
                {"2", "A", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "led")
    {
        out_spec = {
            .name              = "LED",
            .archetype         = "led",
            .reference_prefix  = "D",
            .default_value     = "LED",
            .default_footprint = "LED_0603",
            .description       = "Light emitting diode (Pin 1=K, Pin 2=A)",
            .pins              = {
                {"1", "K", "passive", "left"},
                {"2", "A", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "fb" || low == "ferrite_bead")
    {
        out_spec = {
            .name              = "FB",
            .archetype         = "ferrite_bead",
            .reference_prefix  = "FB",
            .default_value     = "600R@100M",
            .default_footprint = "L_0603",
            .description       = "High-frequency ferrite bead filter",
            .pins              = {
                {"1", "~", "passive", "left"},
                {"2", "~", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "crystal_4pin" || low == "crystal_4p" || low == "xtal_4p")
    {
        out_spec = {
            .name              = "Crystal_4Pin",
            .archetype         = "crystal_4pin",
            .reference_prefix  = "Y",
            .default_value     = "8MHz",
            .default_footprint = "LX_FP_Crystal_Sw:XTAL_SMD_3225_4P",
            .description       = "4-pin SMD quartz crystal resonator (1=X1, 3=X2, 2/4=GND)",
            .pins              = {
                {"1", "X1", "passive", "left"},
                {"3", "X2", "passive", "right"},
                {"2", "GND", "power_in", "bottom"},
                {"4", "GND2", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "crystal" || low == "xtal")
    {
        out_spec = {
            .name              = "Crystal",
            .archetype         = "crystal",
            .reference_prefix  = "Y",
            .default_value     = "8MHz",
            .default_footprint = "Crystal_SMD_3225_2Pin",
            .description       = "2-pin quartz crystal resonator",
            .pins              = {
                {"1", "~", "passive", "left"},
                {"2", "~", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "d_schottky" || low == "schottky")
    {
        out_spec = {
            .name              = "D_Schottky",
            .archetype         = "schottky",
            .reference_prefix  = "D",
            .default_value     = "1N5819",
            .default_footprint = "D_SOD123",
            .description       = "Schottky barrier diode (1=K, 2=A)",
            .pins              = {
                {"1", "K", "passive", "left"},
                {"2", "A", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "d_tvs" || low == "tvs")
    {
        out_spec = {
            .name              = "D_TVS",
            .archetype         = "tvs",
            .reference_prefix  = "D",
            .default_value     = "PESD5V0",
            .default_footprint = "D_SOD123",
            .description       = "Unidirectional TVS ESD protection diode (1=K, 2=A)",
            .pins              = {
                {"1", "K", "passive", "left"},
                {"2", "A", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "q_nmos_gsd" || low == "nmos")
    {
        out_spec = {
            .name              = "Q_NMOS_GSD",
            .archetype         = "nmos",
            .reference_prefix  = "Q",
            .default_value     = "AO3400A",
            .default_footprint = "SOT-23-3",
            .description       = "N-channel enhancement MOSFET (1=G, 2=S, 3=D)",
            .pins              = {
                {"1", "G", "input", "left"},
                {"2", "S", "passive", "bottom"},
                {"3", "D", "passive", "top"},
            },
        };
        return true;
    }
    if (low == "q_pmos_gsd" || low == "pmos")
    {
        out_spec = {
            .name              = "Q_PMOS_GSD",
            .archetype         = "pmos",
            .reference_prefix  = "Q",
            .default_value     = "AO3401A",
            .default_footprint = "SOT-23-3",
            .description       = "P-channel enhancement MOSFET (1=G, 2=S, 3=D)",
            .pins              = {
                {"1", "G", "input", "left"},
                {"2", "S", "passive", "bottom"},
                {"3", "D", "passive", "top"},
            },
        };
        return true;
    }
    if (low == "q_nmos_soic8")
    {
        out_spec = {
            .name              = "Q_NMOS_SOIC8",
            .archetype         = "ic",
            .reference_prefix  = "Q",
            .default_value     = "AO4406A",
            .default_footprint = "SOIC-8",
            .description       = "SOIC-8 Power N-MOSFET (1-3=S, 4=G, 5-8=D)",
            .pins              = {
                {"4", "G", "input", "left"},
                {"1", "S1", "passive", "left"},
                {"2", "S2", "passive", "left"},
                {"3", "S3", "passive", "left"},
                {"8", "D4", "passive", "right"},
                {"7", "D3", "passive", "right"},
                {"6", "D2", "passive", "right"},
                {"5", "D1", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "q_npn_bec" || low == "npn")
    {
        out_spec = {
            .name              = "Q_NPN_BEC",
            .archetype         = "npn",
            .reference_prefix  = "Q",
            .default_value     = "MMBT3904",
            .default_footprint = "SOT-23-3",
            .description       = "NPN bipolar transistor (1=B, 2=E, 3=C)",
            .pins              = {
                {"1", "B", "input", "left"},
                {"2", "E", "passive", "bottom"},
                {"3", "C", "passive", "top"},
            },
        };
        return true;
    }
    if (low == "q_pnp_bec" || low == "pnp")
    {
        out_spec = {
            .name              = "Q_PNP_BEC",
            .archetype         = "pnp",
            .reference_prefix  = "Q",
            .default_value     = "MMBT3906",
            .default_footprint = "SOT-23-3",
            .description       = "PNP bipolar transistor (1=B, 2=E, 3=C)",
            .pins              = {
                {"1", "B", "input", "left"},
                {"2", "E", "passive", "bottom"},
                {"3", "C", "passive", "top"},
            },
        };
        return true;
    }
    if (low == "ams1117-3.3" || low == "ams1117_3v3")
    {
        out_spec = {
            .name              = "AMS1117-3.3",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "AMS1117-3.3",
            .default_footprint = "SOT-223-3",
            .description       = "1A 3.3V Low Dropout Linear Regulator",
            .pins              = {
                {"3", "VIN", "power_in", "left"},
                {"2", "VOUT", "power_out", "right"},
                {"1", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "me6211c33" || low == "me6211-3.3")
    {
        out_spec = {
            .name              = "ME6211C33",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "ME6211C33",
            .default_footprint = "SOT-23-5",
            .description       = "Low-Iq 3.3V CMOS LDO Regulator",
            .pins              = {
                {"1", "VIN", "power_in", "left"},
                {"3", "CE", "input", "left"},
                {"5", "VOUT", "power_out", "right"},
                {"4", "NC", "no_connect", "right"},
                {"2", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "xc6206" || low == "xc6206p332")
    {
        out_spec = {
            .name              = "XC6206",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "XC6206P332MR-G",
            .default_footprint = "LX_FP_Discrete:SOT-23-3",
            .description       = "200mA Ultra-Low Iq CMOS LDO Regulator (1=VSS, 2=VOUT, 3=VIN)",
            .pins              = {
                {"3", "VIN", "power_in", "left"},
                {"2", "VOUT", "power_out", "right"},
                {"1", "VSS", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "sy8089a" || low == "sy8089aaac")
    {
        out_spec = {
            .name              = "SY8089A",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "SY8089AAAC",
            .default_footprint = "LX_FP_Discrete:SOT-23-5",
            .description       = "2A 1.5MHz Synchronous Step-Down Buck Converter (1=EN, 2=GND, 3=LX, 4=IN, 5=FB)",
            .pins              = {
                {"4", "IN", "power_in", "left"},
                {"1", "EN", "input", "left"},
                {"3", "LX", "power_out", "right"},
                {"5", "FB", "input", "right"},
                {"2", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "tps54331" || low == "tps54331dr")
    {
        out_spec = {
            .name              = "TPS54331",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "TPS54331DR",
            .default_footprint = "LX_FP_IC_Dual:SOIC-8_3.9x4.9_P1.27",
            .description       = "3A 28V Step-Down Buck Converter (SOIC-8: 1=BOOT, 2=VIN, 3=EN, 4=SS, 5=VSENSE, 6=COMP, 7=GND, 8=PH)",
            .pins              = {
                {"2", "VIN", "power_in", "left"},
                {"3", "EN", "input", "left"},
                {"4", "SS", "passive", "left"},
                {"1", "BOOT", "passive", "right"},
                {"8", "PH", "power_out", "right"},
                {"5", "VSENSE", "input", "right"},
                {"6", "COMP", "passive", "right"},
                {"7", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "mp1584en" || low == "mp1584")
    {
        out_spec = {
            .name              = "MP1584EN",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "MP1584EN-LF-Z",
            .default_footprint = "LX_FP_IC_Dual:SOIC-8_3.9x4.9_P1.27",
            .description       = "3A 28V 1.5MHz Step-Down Buck Converter (SOIC-8)",
            .pins              = {
                {"7", "VIN", "power_in", "left"},
                {"2", "EN", "input", "left"},
                {"6", "FREQ", "passive", "left"},
                {"8", "BST", "passive", "right"},
                {"1", "SW", "power_out", "right"},
                {"4", "FB", "input", "right"},
                {"3", "COMP", "passive", "right"},
                {"5", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "lm2596s" || low == "lm2596s-5.0" || low == "lm2596")
    {
        out_spec = {
            .name              = "LM2596S",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "LM2596S-5.0",
            .default_footprint = "LX_FP_Discrete:TO-263-5",
            .description       = "3A 40V Step-Down Voltage Regulator (TO-263-5: 1=VIN, 2=OUT, 3=GND, 4=FB, 5=ON/OFF)",
            .pins              = {
                {"1", "VIN", "power_in", "left"},
                {"5", "~{ON}/OFF", "input", "left"},
                {"2", "OUT", "power_out", "right"},
                {"4", "FB", "input", "right"},
                {"3", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "ne555" || low == "ne555dr")
    {
        out_spec = {
            .name              = "NE555",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "NE555DR",
            .default_footprint = "LX_FP_IC_Dual:SOIC-8_3.9x4.9_P1.27",
            .description       = "Precision Timer IC (SOIC-8)",
            .pins              = {
                {"2", "TRIG", "input", "left"},
                {"6", "THRES", "input", "left"},
                {"4", "~{RESET}", "input", "left"},
                {"5", "CONT", "passive", "left"},
                {"3", "OUT", "output", "right"},
                {"7", "DISCH", "open_collector", "right"},
                {"8", "VCC", "power_in", "top"},
                {"1", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "w25q32" || low == "w25q32jvssiq")
    {
        out_spec = {
            .name              = "W25Q32",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "W25Q32JVSSIQ",
            .default_footprint = "LX_FP_IC_Dual:SOIC-8_3.9x4.9_P1.27",
            .description       = "32Mbit SPI/QSPI NOR Flash Memory (SOIC-8)",
            .pins              = {
                {"1", "~{CS}", "input", "left"},
                {"6", "CLK", "input", "left"},
                {"5", "DI(IO0)", "bidirectional", "right"},
                {"2", "DO(IO1)", "bidirectional", "right"},
                {"3", "~{WP}(IO2)", "bidirectional", "right"},
                {"7", "~{HOLD}(IO3)", "bidirectional", "right"},
                {"8", "VCC", "power_in", "top"},
                {"4", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "cp2102n" || low == "cp2102n_qfn24")
    {
        out_spec = {
            .name              = "CP2102N_QFN24",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "CP2102N-A02-GQFN24",
            .default_footprint = "LX_FP_IC_Quad:QFN-24_4x4_P0.5_EP2.7x2.7",
            .description       = "USB 2.0 to UART Bridge Controller (QFN-24 + EP)",
            .pins              = {
                {"6", "VDD", "power_in", "top"},
                {"7", "VREGIN", "power_in", "top"},
                {"5", "VIO", "power_in", "top"},
                {"8", "VBUS", "input", "left"},
                {"4", "D+", "bidirectional", "left"},
                {"3", "D-", "bidirectional", "left"},
                {"9", "~{RSTb}", "input", "left"},
                {"11", "~{WAKEUP}", "input", "left"},
                {"12", "GPIO.3", "bidirectional", "left"},
                {"13", "GPIO.2", "bidirectional", "left"},
                {"14", "GPIO.1", "bidirectional", "left"},
                {"15", "GPIO.0", "bidirectional", "left"},
                {"21", "TXD", "output", "right"},
                {"20", "RXD", "input", "right"},
                {"19", "RTS", "output", "right"},
                {"18", "CTS", "input", "right"},
                {"23", "DTR", "output", "right"},
                {"22", "DSR", "input", "right"},
                {"24", "DCD", "input", "right"},
                {"1", "RI/CLK", "bidirectional", "right"},
                {"17", "~{SUSPENDb}", "output", "right"},
                {"16", "SUSPEND", "output", "right"},
                {"10", "NC", "no_connect", "right"},
                {"2", "GND", "power_in", "bottom"},
                {"25", "EP_GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "tca9548a" || low == "tca9548apwr")
    {
        out_spec = {
            .name              = "TCA9548A",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "TCA9548APWR",
            .default_footprint = "LX_FP_IC_Dual:TSSOP-24_4.4x7.8_P0.65",
            .description       = "8-Channel I2C Bus Switch / Multiplexer (TSSOP-24)",
            .pins              = {
                {"24", "VCC", "power_in", "top"},
                {"22", "SCL", "input", "left"},
                {"23", "SDA", "bidirectional", "left"},
                {"3", "~{RESET}", "input", "left"},
                {"1", "A0", "input", "left"},
                {"2", "A1", "input", "left"},
                {"21", "A2", "input", "left"},
                {"4", "SD0", "bidirectional", "right"},
                {"5", "SC0", "bidirectional", "right"},
                {"6", "SD1", "bidirectional", "right"},
                {"7", "SC1", "bidirectional", "right"},
                {"8", "SD2", "bidirectional", "right"},
                {"9", "SC2", "bidirectional", "right"},
                {"10", "SD3", "bidirectional", "right"},
                {"11", "SC3", "bidirectional", "right"},
                {"13", "SD4", "bidirectional", "right"},
                {"14", "SC4", "bidirectional", "right"},
                {"15", "SD5", "bidirectional", "right"},
                {"16", "SC5", "bidirectional", "right"},
                {"17", "SD6", "bidirectional", "right"},
                {"18", "SC6", "bidirectional", "right"},
                {"19", "SD7", "bidirectional", "right"},
                {"20", "SC7", "bidirectional", "right"},
                {"12", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "ch32v003f4u6" || low == "ch32v003_qfn20")
    {
        out_spec = {
            .name              = "CH32V003F4U6_QFN20",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "CH32V003F4U6",
            .default_footprint = "LX_FP_IC_Quad:QFN-20_3x3_P0.4_EP1.7x1.7",
            .description       = "32-bit RISC-V 48MHz MCU QFN-20 + EP (16KB Flash / 2KB SRAM)",
            .pins              = {
                {"9", "VDD", "power_in", "top"},
                {"5", "PA1/OSCI", "bidirectional", "left"},
                {"6", "PA2/OSCO", "bidirectional", "left"},
                {"18", "PD1/SWIO", "bidirectional", "left"},
                {"4", "PD7/NRST", "bidirectional", "left"},
                {"19", "PD2", "bidirectional", "left"},
                {"20", "PD3", "bidirectional", "left"},
                {"1", "PD4", "bidirectional", "left"},
                {"2", "PD5/TX", "bidirectional", "left"},
                {"3", "PD6/RX", "bidirectional", "left"},
                {"10", "PC0", "bidirectional", "right"},
                {"11", "PC1/SDA", "bidirectional", "right"},
                {"12", "PC2/SCL", "bidirectional", "right"},
                {"13", "PC3", "bidirectional", "right"},
                {"14", "PC4", "bidirectional", "right"},
                {"15", "PC5/SCK", "bidirectional", "right"},
                {"16", "PC6/MOSI", "bidirectional", "right"},
                {"17", "PC7/MISO", "bidirectional", "right"},
                {"8", "PD0", "bidirectional", "right"},
                {"7", "VSS", "power_in", "bottom"},
                {"21", "EP_GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "tps563201")
    {
        out_spec = {
            .name              = "TPS563201",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "TPS563201",
            .default_footprint = "SOT-23-6",
            .description       = "4.5V-17V 3A Synchronous Step-Down Buck Converter",
            .pins              = {
                {"3", "VIN", "power_in", "left"},
                {"5", "EN", "input", "left"},
                {"6", "VBST", "passive", "right"},
                {"2", "SW", "power_out", "right"},
                {"4", "VFB", "input", "right"},
                {"1", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "lm358")
    {
        out_spec = {
            .name              = "LM358",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "LM358",
            .default_footprint = "SOIC-8",
            .description       = "Dual Operational Amplifier",
            .pins              = {
                {"2", "IN1-", "input", "left"},
                {"3", "IN1+", "input", "left"},
                {"5", "IN2+", "input", "left"},
                {"6", "IN2-", "input", "left"},
                {"1", "OUT1", "output", "right"},
                {"7", "OUT2", "output", "right"},
                {"8", "VCC", "power_in", "top"},
                {"4", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "ch340n")
    {
        out_spec = {
            .name              = "CH340N",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "CH340N",
            .default_footprint = "SOIC-8",
            .description       = "Crystal-less USB to UART Bridge",
            .pins              = {
                {"1", "UD+", "bidirectional", "left"},
                {"2", "UD-", "bidirectional", "left"},
                {"8", "V3", "passive", "left"},
                {"6", "TXD", "output", "right"},
                {"7", "RXD", "input", "right"},
                {"4", "RTS#", "output", "right"},
                {"5", "VCC", "power_in", "top"},
                {"3", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "at24c02")
    {
        out_spec = {
            .name              = "AT24C02",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "AT24C02",
            .default_footprint = "SOIC-8",
            .description       = "2Kbit I2C Serial EEPROM",
            .pins              = {
                {"1", "A0", "input", "left"},
                {"2", "A1", "input", "left"},
                {"3", "A2", "input", "left"},
                {"7", "WP", "input", "left"},
                {"6", "SCL", "input", "right"},
                {"5", "SDA", "bidirectional", "right"},
                {"8", "VCC", "power_in", "top"},
                {"4", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "tp4056")
    {
        out_spec = {
            .name              = "TP4056",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "TP4056",
            .default_footprint = "LX_FP_IC_Dual:SOIC-8_3.9x4.9_P1.27",
            .description       = "1A Linear Li-Ion Battery Charger (Functional Topology)",
            .pins              = {
                {"4", "VCC", "power_in", "left", 1},
                {"8", "CE", "input", "left", 1},
                {"1", "TEMP", "input", "left", 1},
                {"5", "BAT", "power_out", "right", 1},
                {"2", "PROG", "passive", "right", 1},
                {"7", "~{CHRG}", "open_collector", "right", 1},
                {"6", "~{STDBY}", "open_collector", "right", 1},
                {"3", "GND", "power_in", "bottom", 1},
            },
        };
        return true;
    }
    if (low == "stm32g031k8u6_qfn32" || low == "stm32g031k8u6")
    {
        out_spec = {
            .name              = "STM32G031K8U6_QFN32",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "STM32G031K8U6",
            .default_footprint = "LX_FP_IC_Quad:QFN-32_5x5_P0.5_EP3.6x3.6",
            .description       = "ARM Cortex-M0+ 64MHz MCU QFN-32 (Functional Topology)",
            .pins              = {
                {"4", "VDD", "power_in", "top", 1},
                {"5", "VDDA", "power_in", "top", 1},
                {"1", "PB9/BOOT0", "bidirectional", "left", 1},
                {"2", "PC14/OSC32_IN", "bidirectional", "left", 1},
                {"3", "PC15/OSC32_OUT", "bidirectional", "left", 1},
                {"6", "NRST", "input", "left", 1},
                {"23", "PA13/SWDIO", "bidirectional", "left", 1},
                {"24", "PA14/SWCLK", "input", "left", 1},
                {"7", "PA0/ADC0", "bidirectional", "right", 1},
                {"8", "PA1/ADC1", "bidirectional", "right", 1},
                {"9", "PA2/USART2_TX", "bidirectional", "right", 1},
                {"10", "PA3/USART2_RX", "bidirectional", "right", 1},
                {"11", "PA4/SPI1_NSS", "bidirectional", "right", 1},
                {"12", "PA5/SPI1_SCK", "bidirectional", "right", 1},
                {"13", "PA6/SPI1_MISO", "bidirectional", "right", 1},
                {"14", "PA7/SPI1_MOSI", "bidirectional", "right", 1},
                {"15", "PB0/TIM3_CH3", "bidirectional", "right", 1},
                {"16", "PB1/TIM3_CH4", "bidirectional", "right", 1},
                {"17", "PB2", "bidirectional", "right", 1},
                {"18", "PA8/MCO", "bidirectional", "right", 1},
                {"19", "PA9/USART1_TX", "bidirectional", "right", 1},
                {"20", "PC6", "bidirectional", "right", 1},
                {"21", "PA10/USART1_RX", "bidirectional", "right", 1},
                {"22", "PA11/I2C2_SCL", "bidirectional", "right", 1},
                {"25", "PA15/SPI1_NSS", "bidirectional", "right", 1},
                {"26", "PB3/SPI1_SCK", "bidirectional", "right", 1},
                {"27", "PB4/SPI1_MISO", "bidirectional", "right", 1},
                {"28", "PB5/SPI1_MOSI", "bidirectional", "right", 1},
                {"29", "PB6/I2C1_SCL", "bidirectional", "right", 1},
                {"30", "PB7/I2C1_SDA", "bidirectional", "right", 1},
                {"31", "PB8", "bidirectional", "right", 1},
                {"32", "VSS", "power_in", "bottom", 1},
                {"33", "EP_GND", "power_in", "bottom", 1},
            },
        };
        return true;
    }
    if (low == "stm32f103c8t6_lqfp48" || low == "stm32f103c8t6")
    {
        out_spec = {
            .name              = "STM32F103C8T6_LQFP48",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "STM32F103C8T6",
            .default_footprint = "LX_FP_IC_Quad:LQFP-48_7x7_P0.5",
            .description       = "ARM Cortex-M3 72MHz MCU LQFP-48 (2-Unit Partitioned: System+Comms / GPIO)",
            .pins              = {
                // Unit 1: Power, Clock, Reset, SWD, USB, Core Buses
                {"1", "VBAT", "power_in", "top", 1},
                {"9", "VDDA", "power_in", "top", 1},
                {"24", "VDD_1", "power_in", "top", 1},
                {"36", "VDD_2", "power_in", "top", 1},
                {"48", "VDD_3", "power_in", "top", 1},
                {"5", "PD0/OSC_IN", "input", "left", 1},
                {"6", "PD1/OSC_OUT", "output", "left", 1},
                {"7", "NRST", "input", "left", 1},
                {"44", "BOOT0", "input", "left", 1},
                {"34", "PA13/SWDIO", "bidirectional", "left", 1},
                {"37", "PA14/SWCLK", "input", "left", 1},
                {"32", "PA11/USB_DM", "bidirectional", "right", 1},
                {"33", "PA12/USB_DP", "bidirectional", "right", 1},
                {"30", "PA9/USART1_TX", "bidirectional", "right", 1},
                {"31", "PA10/USART1_RX", "bidirectional", "right", 1},
                {"42", "PB6/I2C1_SCL", "bidirectional", "right", 1},
                {"43", "PB7/I2C1_SDA", "bidirectional", "right", 1},
                {"14", "PA4/SPI1_NSS", "bidirectional", "right", 1},
                {"15", "PA5/SPI1_SCK", "bidirectional", "right", 1},
                {"16", "PA6/SPI1_MISO", "bidirectional", "right", 1},
                {"17", "PA7/SPI1_MOSI", "bidirectional", "right", 1},
                {"8", "VSSA", "power_in", "bottom", 1},
                {"23", "VSS_1", "power_in", "bottom", 1},
                {"35", "VSS_2", "power_in", "bottom", 1},
                {"47", "VSS_3", "power_in", "bottom", 1},
                // Unit 2: GPIO Banks (Port A / B / C)
                {"10", "PA0/ADC0", "bidirectional", "left", 2},
                {"11", "PA1/ADC1", "bidirectional", "left", 2},
                {"12", "PA2/USART2_TX", "bidirectional", "left", 2},
                {"13", "PA3/USART2_RX", "bidirectional", "left", 2},
                {"29", "PA8/MCO", "bidirectional", "left", 2},
                {"38", "PA15/JTDI", "bidirectional", "left", 2},
                {"2", "PC13/TAMPER", "bidirectional", "left", 2},
                {"3", "PC14/OSC32_IN", "bidirectional", "left", 2},
                {"4", "PC15/OSC32_OUT", "bidirectional", "left", 2},
                {"18", "PB0/ADC8", "bidirectional", "right", 2},
                {"19", "PB1/ADC9", "bidirectional", "right", 2},
                {"20", "PB2/BOOT1", "bidirectional", "right", 2},
                {"39", "PB3/JTDO", "bidirectional", "right", 2},
                {"40", "PB4/NJTRST", "bidirectional", "right", 2},
                {"41", "PB5", "bidirectional", "right", 2},
                {"45", "PB8/CAN_RX", "bidirectional", "right", 2},
                {"46", "PB9/CAN_TX", "bidirectional", "right", 2},
                {"21", "PB10/I2C2_SCL", "bidirectional", "right", 2},
                {"22", "PB11/I2C2_SDA", "bidirectional", "right", 2},
                {"25", "PB12/SPI2_NSS", "bidirectional", "right", 2},
                {"26", "PB13/SPI2_SCK", "bidirectional", "right", 2},
                {"27", "PB14/SPI2_MISO", "bidirectional", "right", 2},
                {"28", "PB15/SPI2_MOSI", "bidirectional", "right", 2},
            },
            .unit_names = {"Unit A: Power & System/Comms", "Unit B: GPIO Ports PA/PB/PC"},
        };
        return true;
    }
    if (low == "stm32f407vet6_lqfp100" || low == "stm32f407vet6")
    {
        out_spec = {
            .name              = "STM32F407VET6_LQFP100",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "STM32F407VET6",
            .default_footprint = "LX_FP_IC_Quad:LQFP-100_14x14_P0.5",
            .description       = "ARM Cortex-M4F 168MHz MCU LQFP-100 (4-Unit Functional Partition)",
            .unit_names        = {
                "Unit A: Power, Clock & Debug",
                "Unit B: USB, ETH, CAN, SDIO & Buses",
                "Unit C: GPIO Port A / B / C",
                "Unit D: GPIO Port D / E",
            },
        };
        // Unit 1: Power, Clock, Reset, SWD (21 pins)
        const std::vector<SynthPinSpec> u1 = {
            {"11", "VDD_1", "power_in", "left", 1}, {"28", "VDD_2", "power_in", "left", 1},
            {"50", "VDD_3", "power_in", "left", 1}, {"75", "VDD_4", "power_in", "left", 1},
            {"100", "VDD_5", "power_in", "left", 1}, {"22", "VDDA", "power_in", "left", 1},
            {"21", "VREF+", "power_in", "left", 1}, {"6", "VBAT", "power_in", "left", 1},
            {"10", "VSS_1", "power_in", "left", 1}, {"27", "VSS_2", "power_in", "left", 1},
            {"74", "VSS_3", "power_in", "left", 1}, {"99", "VSS_4", "power_in", "left", 1},
            {"19", "VSSA", "power_in", "left", 1},
            {"14", "NRST", "input", "right", 1}, {"94", "BOOT0", "input", "right", 1},
            {"12", "PH0/OSC_IN", "input", "right", 1}, {"13", "PH1/OSC_OUT", "output", "right", 1},
            {"72", "PA13/SWDIO", "bidirectional", "right", 1}, {"76", "PA14/SWCLK", "input", "right", 1},
            {"49", "VCAP_1", "power_out", "right", 1}, {"73", "VCAP_2", "power_out", "right", 1},
        };
        // Unit 2: High-Speed Interfaces (USB, ETH, CAN, SDIO, SPI, I2C, UART) (24 pins)
        const std::vector<SynthPinSpec> u2 = {
            {"70", "PA11/OTG_FS_DM", "bidirectional", "left", 2}, {"71", "PA12/OTG_FS_DP", "bidirectional", "left", 2},
            {"68", "PA9/USART1_TX", "bidirectional", "left", 2}, {"69", "PA10/USART1_RX", "bidirectional", "left", 2},
            {"95", "PB8/CAN1_RX", "bidirectional", "left", 2}, {"96", "PB9/CAN1_TX", "bidirectional", "left", 2},
            {"92", "PB6/I2C1_SCL", "bidirectional", "left", 2}, {"93", "PB7/I2C1_SDA", "bidirectional", "left", 2},
            {"29", "PA4/SPI1_NSS", "bidirectional", "left", 2}, {"30", "PA5/SPI1_SCK", "bidirectional", "left", 2},
            {"31", "PA6/SPI1_MISO", "bidirectional", "left", 2}, {"32", "PA7/SPI1_MOSI", "bidirectional", "left", 2},
            {"78", "PC10/SDIO_D2", "bidirectional", "right", 2}, {"79", "PC11/SDIO_D3", "bidirectional", "right", 2},
            {"80", "PC12/SDIO_CK", "bidirectional", "right", 2}, {"83", "PD2/SDIO_CMD", "bidirectional", "right", 2},
            {"65", "PC8/SDIO_D0", "bidirectional", "right", 2}, {"66", "PC9/SDIO_D1", "bidirectional", "right", 2},
            {"16", "PC1/ETH_MDC", "bidirectional", "right", 2}, {"25", "PA2/ETH_MDIO", "bidirectional", "right", 2},
            {"24", "PA1/ETH_REF_CLK", "bidirectional", "right", 2}, {"51", "PB12/ETH_TXD0", "bidirectional", "right", 2},
            {"52", "PB13/ETH_TXD1", "bidirectional", "right", 2}, {"48", "PB11/ETH_TX_EN", "bidirectional", "right", 2},
        };
        // Unit 3: GPIO PA / PB / PC (27 pins)
        const std::vector<SynthPinSpec> u3 = {
            {"23", "PA0", "bidirectional", "left", 3}, {"26", "PA3", "bidirectional", "left", 3},
            {"67", "PA8", "bidirectional", "left", 3}, {"77", "PA15", "bidirectional", "left", 3},
            {"35", "PB0", "bidirectional", "left", 3}, {"36", "PB1", "bidirectional", "left", 3},
            {"37", "PB2/BOOT1", "bidirectional", "left", 3}, {"89", "PB3", "bidirectional", "left", 3},
            {"90", "PB4", "bidirectional", "left", 3}, {"91", "PB5", "bidirectional", "left", 3},
            {"47", "PB10", "bidirectional", "left", 3}, {"53", "PB14", "bidirectional", "left", 3},
            {"54", "PB15", "bidirectional", "left", 3},
            {"15", "PC0", "bidirectional", "right", 3}, {"17", "PC2", "bidirectional", "right", 3},
            {"18", "PC3", "bidirectional", "right", 3}, {"33", "PC4", "bidirectional", "right", 3},
            {"34", "PC5", "bidirectional", "right", 3}, {"63", "PC6", "bidirectional", "right", 3},
            {"64", "PC7", "bidirectional", "right", 3}, {"7", "PC13", "bidirectional", "right", 3},
            {"8", "PC14/OSC32_IN", "bidirectional", "right", 3}, {"9", "PC15/OSC32_OUT", "bidirectional", "right", 3},
            {"20", "VREF-", "power_in", "right", 3}, {"1", "PE2", "bidirectional", "right", 3},
            {"2", "PE3", "bidirectional", "right", 3}, {"3", "PE4", "bidirectional", "right", 3},
        };
        // Unit 4: GPIO PD / PE (28 pins)
        const std::vector<SynthPinSpec> u4 = {
            {"81", "PD0", "bidirectional", "left", 4}, {"82", "PD1", "bidirectional", "left", 4},
            {"84", "PD3", "bidirectional", "left", 4}, {"85", "PD4", "bidirectional", "left", 4},
            {"86", "PD5", "bidirectional", "left", 4}, {"87", "PD6", "bidirectional", "left", 4},
            {"88", "PD7", "bidirectional", "left", 4}, {"55", "PD8", "bidirectional", "left", 4},
            {"56", "PD9", "bidirectional", "left", 4}, {"57", "PD10", "bidirectional", "left", 4},
            {"58", "PD11", "bidirectional", "left", 4}, {"59", "PD12", "bidirectional", "left", 4},
            {"60", "PD13", "bidirectional", "left", 4}, {"61", "PD14", "bidirectional", "left", 4},
            {"62", "PD15", "bidirectional", "left", 4},
            {"97", "PE0", "bidirectional", "right", 4}, {"98", "PE1", "bidirectional", "right", 4},
            {"4", "PE5", "bidirectional", "right", 4}, {"5", "PE6", "bidirectional", "right", 4},
            {"38", "PE7", "bidirectional", "right", 4}, {"39", "PE8", "bidirectional", "right", 4},
            {"40", "PE9", "bidirectional", "right", 4}, {"41", "PE10", "bidirectional", "right", 4},
            {"42", "PE11", "bidirectional", "right", 4}, {"43", "PE12", "bidirectional", "right", 4},
            {"44", "PE13", "bidirectional", "right", 4}, {"45", "PE14", "bidirectional", "right", 4},
            {"46", "PE15", "bidirectional", "right", 4},
        };
        out_spec.pins.insert(out_spec.pins.end(), u1.begin(), u1.end());
        out_spec.pins.insert(out_spec.pins.end(), u2.begin(), u2.end());
        out_spec.pins.insert(out_spec.pins.end(), u3.begin(), u3.end());
        out_spec.pins.insert(out_spec.pins.end(), u4.begin(), u4.end());
        return true;
    }
    if (low == "esp32-s3-wroom-1" || low == "esp32_s3_wroom_1")
    {
        out_spec = {
            .name              = "ESP32-S3-WROOM-1",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "ESP32-S3-WROOM-1",
            .default_footprint = "LX_FP_User:MOD_ESP32-S3-WROOM-1_18x25.5",
            .description       = "ESP32-S3 Wi-Fi + BLE 5.0 AIoT Module (2-Unit Partitioned)",
            .pins              = {
                // Unit 1: Power, Reset, USB, UART0, Boot
                {"2", "3V3", "power_in", "top", 1},
                {"3", "EN/RESET", "input", "left", 1},
                {"27", "IO0/BOOT", "bidirectional", "left", 1},
                {"13", "IO19/USB_D-", "bidirectional", "right", 1},
                {"14", "IO20/USB_D+", "bidirectional", "right", 1},
                {"37", "TXD0", "bidirectional", "right", 1},
                {"36", "RXD0", "bidirectional", "right", 1},
                {"1", "GND_1", "power_in", "bottom", 1},
                {"40", "GND_2", "power_in", "bottom", 1},
                {"41", "EP_GND", "power_in", "bottom", 1},
                // Unit 2: GPIOs & Peripherals
                {"4", "IO4/ADC1_3", "bidirectional", "left", 2},
                {"5", "IO5/ADC1_4", "bidirectional", "left", 2},
                {"6", "IO6/ADC1_5", "bidirectional", "left", 2},
                {"7", "IO7/ADC1_6", "bidirectional", "left", 2},
                {"8", "IO15/XTAL_P", "bidirectional", "left", 2},
                {"9", "IO16/XTAL_N", "bidirectional", "left", 2},
                {"10", "IO17/UART1_TX", "bidirectional", "left", 2},
                {"11", "IO18/UART1_RX", "bidirectional", "left", 2},
                {"12", "IO8/I2C_SDA", "bidirectional", "left", 2},
                {"15", "IO3", "bidirectional", "left", 2},
                {"16", "IO46", "bidirectional", "left", 2},
                {"17", "IO9/I2C_SCL", "bidirectional", "left", 2},
                {"18", "IO10/SPI_CS", "bidirectional", "right", 2},
                {"19", "IO11/SPI_MOSI", "bidirectional", "right", 2},
                {"20", "IO12/SPI_CLK", "bidirectional", "right", 2},
                {"21", "IO13/SPI_MISO", "bidirectional", "right", 2},
                {"22", "IO14", "bidirectional", "right", 2},
                {"23", "IO21", "bidirectional", "right", 2},
                {"24", "IO47/SPICLK_P", "bidirectional", "right", 2},
                {"25", "IO48/SPICLK_N", "bidirectional", "right", 2},
                {"26", "IO45", "bidirectional", "right", 2},
                {"28", "IO35", "bidirectional", "right", 2},
                {"29", "IO36", "bidirectional", "right", 2},
                {"30", "IO37", "bidirectional", "right", 2},
                {"31", "IO38", "bidirectional", "right", 2},
                {"32", "IO39/MTCK", "bidirectional", "right", 2},
                {"33", "IO40/MTDO", "bidirectional", "right", 2},
                {"34", "IO41/MTDI", "bidirectional", "right", 2},
                {"35", "IO42/MTMS", "bidirectional", "right", 2},
                {"38", "IO2", "bidirectional", "right", 2},
                {"39", "IO1", "bidirectional", "right", 2},
            },
            .unit_names = {"Unit A: Power, USB & Boot", "Unit B: GPIO & Peripherals"},
        };
        return true;
    }
    if (low == "rp2040_qfn56" || low == "rp2040")
    {
        out_spec = {
            .name              = "RP2040_QFN56",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "RP2040",
            .default_footprint = "LX_FP_IC_Quad:QFN-56_7x7_P0.4_EP3.2x3.2",
            .description       = "Dual ARM Cortex-M0+ 133MHz MCU QFN-56 (2-Unit Partitioned)",
            .unit_names        = {"Unit A: Power, Clock, USB, QSPI & SWD", "Unit B: GPIO0..GPIO29"},
        };
        const std::vector<SynthPinSpec> u1 = {
            {"1", "IOVDD_1", "power_in", "top", 1}, {"10", "IOVDD_2", "power_in", "top", 1},
            {"22", "IOVDD_3", "power_in", "top", 1}, {"33", "IOVDD_4", "power_in", "top", 1},
            {"42", "IOVDD_5", "power_in", "top", 1}, {"49", "IOVDD_6", "power_in", "top", 1},
            {"43", "ADC_AVDD", "power_in", "top", 1}, {"48", "USB_VDD", "power_in", "top", 1},
            {"44", "VREG_VIN", "power_in", "top", 1}, {"45", "VREG_VOUT", "power_out", "top", 1},
            {"23", "DVDD_1", "power_in", "top", 1}, {"50", "DVDD_2", "power_in", "top", 1},
            {"20", "XIN", "input", "left", 1}, {"21", "XOUT", "output", "left", 1},
            {"19", "TESTEN", "input", "left", 1}, {"26", "RUN", "input", "left", 1},
            {"24", "SWCLK", "input", "left", 1}, {"25", "SWD", "bidirectional", "left", 1},
            {"46", "USB_DM", "bidirectional", "right", 1}, {"47", "USB_DP", "bidirectional", "right", 1},
            {"51", "QSPI_SD3", "bidirectional", "right", 1}, {"52", "QSPI_SCLK", "output", "right", 1},
            {"53", "QSPI_SD0", "bidirectional", "right", 1}, {"54", "QSPI_SD2", "bidirectional", "right", 1},
            {"55", "QSPI_SD1", "bidirectional", "right", 1}, {"56", "QSPI_SS", "bidirectional", "right", 1},
            {"57", "GND_EP", "power_in", "bottom", 1},
        };
        out_spec.pins.insert(out_spec.pins.end(), u1.begin(), u1.end());
        // Unit 2: GPIO0..GPIO29 split cleanly left/right
        static constexpr int kGpioPinNums[30] = {
            2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13, 14, 15, 16, 17,
            18, 27, 28, 29, 30, 31, 32, 34, 35, 36, 37, 38, 39, 40, 41
        };
        for (int g = 0; g < 30; ++g)
        {
            out_spec.pins.push_back({
                std::to_string(kGpioPinNums[g]),
                "GPIO" + std::to_string(g) + (g >= 26 ? ("/ADC" + std::to_string(g - 26)) : ""),
                "bidirectional",
                g < 15 ? "left" : "right",
                2
            });
        }
        return true;
    }
    if (low == "mcu_generic_16" || low == "mcu_qfn16")
    {
        out_spec = {
            .name              = "MCU_Generic_16",
            .archetype         = "ic",
            .reference_prefix  = "U",
            .default_value     = "MCU_QFN16",
            .default_footprint = "QFN-16",
            .description       = "Generic 16-pin Microcontroller",
            .pins              = {
                {"1", "VDD", "power_in", "top"},
                {"2", "NRST", "input", "left"},
                {"3", "OSC_IN", "input", "left"},
                {"4", "OSC_OUT", "output", "left"},
                {"5", "PA0", "bidirectional", "left"},
                {"6", "PA1", "bidirectional", "left"},
                {"15", "SWDIO", "bidirectional", "left"},
                {"16", "SWCLK", "input", "left"},
                {"7", "UART_TX", "bidirectional", "right"},
                {"8", "UART_RX", "bidirectional", "right"},
                {"10", "I2C_SCL", "bidirectional", "right"},
                {"11", "I2C_SDA", "bidirectional", "right"},
                {"12", "SPI_SCK", "bidirectional", "right"},
                {"13", "SPI_MISO", "bidirectional", "right"},
                {"14", "SPI_MOSI", "bidirectional", "right"},
                {"9", "GND", "power_in", "bottom"},
            },
        };
        return true;
    }
    if (low == "sw_push_4pin" || low == "sw_push_4p")
    {
        out_spec = {
            .name              = "SW_Push_4Pin",
            .archetype         = "sw_push_4pin",
            .reference_prefix  = "SW",
            .default_value     = "TS-1187A-B-A-B",
            .default_footprint = "LX_FP_Crystal_Sw:SW_TACT_5.1x5.1_4P",
            .description       = "4-pin SMD momentary tactile switch (1-2 / 3-4 paired)",
            .pins              = {
                {"1", "1", "passive", "left"},
                {"2", "2", "passive", "left"},
                {"3", "3", "passive", "right"},
                {"4", "4", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "sw_push")
    {
        out_spec = {
            .name              = "SW_Push",
            .archetype         = "sw_push",
            .reference_prefix  = "SW",
            .default_value     = "SW_Push",
            .default_footprint = "SW_SMD_2Pin_0805",
            .description       = "Momentary tactile push button switch",
            .pins              = {
                {"1", "1", "passive", "left"},
                {"2", "2", "passive", "right"},
            },
        };
        return true;
    }
    if (low == "testpoint" || low == "tp")
    {
        out_spec = {
            .name              = "TestPoint",
            .archetype         = "test_point",
            .reference_prefix  = "TP",
            .default_value     = "TP",
            .default_footprint = "TestPoint_Pad_D1.5mm",
            .description       = "Single-pad PCB test point",
            .pins              = {
                {"1", "1", "passive", "bottom"},
            },
        };
        return true;
    }
    if (low == "pwr_flag")
    {
        out_spec = {
            .name              = "PWR_FLAG",
            .archetype         = "pwr_flag",
            .reference_prefix  = "#FLG",
            .default_value     = "PWR_FLAG",
            .default_footprint = "",
            .description       = "Power flag indicator (power_out)",
            .pins              = {{"1", "pwr", "power_out", "bottom"}},
            .is_power          = true,
        };
        return true;
    }
    if (low == "gnd" || low == "agnd" || low == "dgnd" || low == "pgnd" || low == "sgnd" || low == "earth" ||
        low == "pwr_bar" || low == "pwr_arrow" || low == "pwr_wave" || low == "pwr_circle" ||
        low == "+1v2" || low == "+1v8" || low == "+2v5" || low == "+3v3" || low == "+5v" ||
        low == "+9v" || low == "+12v" || low == "+24v" || low == "-5v" || low == "-12v" ||
        low == "vcc" || low == "vdd" || low == "vbus" || low == "vbat" || low == "vsys")
    {
        std::string canonical = item;
        std::string defVal;
        if (low == "gnd") canonical = "GND";
        else if (low == "agnd") canonical = "AGND";
        else if (low == "dgnd") canonical = "DGND";
        else if (low == "pgnd") canonical = "PGND";
        else if (low == "sgnd") canonical = "SGND";
        else if (low == "earth") canonical = "EARTH";
        else if (low == "pwr_bar")    { canonical = "PWR_BAR";    defVal = "VCC"; }
        else if (low == "pwr_arrow")  { canonical = "PWR_ARROW";  defVal = "VCC"; }
        else if (low == "pwr_wave")   { canonical = "PWR_WAVE";   defVal = "VCC"; }
        else if (low == "pwr_circle") { canonical = "PWR_CIRCLE"; defVal = "VCC"; }
        else if (low == "+1v2") canonical = "+1V2";
        else if (low == "+1v8") canonical = "+1V8";
        else if (low == "+2v5") canonical = "+2V5";
        else if (low == "+3v3") canonical = "+3V3";
        else if (low == "+5v") canonical = "+5V";
        else if (low == "+9v") canonical = "+9V";
        else if (low == "+12v") canonical = "+12V";
        else if (low == "+24v") canonical = "+24V";
        else if (low == "-5v") canonical = "-5V";
        else if (low == "-12v") canonical = "-12V";
        else if (low == "vcc") canonical = "VCC";
        else if (low == "vdd") canonical = "VDD";
        else if (low == "vbus") canonical = "VBUS";
        else if (low == "vbat") canonical = "VBAT";
        else if (low == "vsys") canonical = "VSYS";
        if (defVal.empty()) defVal = canonical;

        const bool is_gnd_rail = (low == "gnd" || low == "agnd" || low == "dgnd" ||
                                  low == "pgnd" || low == "sgnd" || low == "earth");
        out_spec = {
            .name              = canonical,
            .archetype         = "power",
            .reference_prefix  = "#PWR",
            .default_value     = defVal,
            .default_footprint = "",
            .description       = "Power symbol (" + canonical + ")",
            .pins              = {{"1", defVal, "power_in", is_gnd_rail ? "top" : "bottom"}},
            .is_power          = true,
        };
        return true;
    }
    if (low.rfind("conn_01x", 0) == 0 && low.size() >= 10)
    {
        int n = 0;
        if (TryParseTrailingInt(std::string_view(low).substr(8), n) && n >= 2 && n <= 16)
        {
            char name_buf[32] = {};
            std::snprintf(name_buf, sizeof(name_buf), "Conn_01x%02d", n);
            char fp_buf[48] = {};
            std::snprintf(fp_buf, sizeof(fp_buf), "PinHeader_1x%02d_P2.54mm_Vertical", n);

            out_spec = {
                .name              = name_buf,
                .archetype         = "connector",
                .reference_prefix  = "J",
                .default_value     = name_buf,
                .default_footprint = fp_buf,
                .description       = "Generic single-row connector",
            };
            for (int i = 1; i <= n; ++i)
            {
                out_spec.pins.push_back({
                    std::to_string(i),
                    "Pin_" + std::to_string(i),
                    "passive",
                    "left",
                });
            }
            return true;
        }
    }
    if (low == "usb_c_power" || low == "usb_c_receptacle_poweronly")
    {
        out_spec = {
            .name              = "USB_C_Power",
            .archetype         = "connector",
            .reference_prefix  = "J",
            .default_value     = "USB_C_Power",
            .default_footprint = "USB_C_Receptacle_PowerOnly",
            .description       = "USB-C power receptacle",
            .pins              = {
                {"1", "VBUS", "passive", "right"},
                {"2", "GND", "passive", "right"},
                {"3", "CC1", "passive", "right"},
                {"4", "CC2", "passive", "right"},
                {"SH", "SHIELD", "passive", "bottom"},
            },
        };
        return true;
    }

    return false;
}

std::vector<std::string> ListBuiltinSymbolTemplates()
{
    return {
        "R",
        "C",
        "L",
        "FB",
        "Crystal",
        "Crystal_4Pin",
        "D",
        "D_Schottky",
        "LED",
        "D_TVS",
        "Q_NMOS_GSD",
        "Q_PMOS_GSD",
        "Q_NMOS_SOIC8",
        "Q_NPN_BEC",
        "Q_PNP_BEC",
        "AMS1117-3.3",
        "ME6211C33",
        "XC6206",
        "SY8089A",
        "TPS563201",
        "TPS54331",
        "MP1584EN",
        "LM2596S",
        "TP4056",
        "LM358",
        "NE555",
        "CH340N",
        "CP2102N_QFN24",
        "AT24C02",
        "W25Q32",
        "TCA9548A",
        "CH32V003F4U6_QFN20",
        "MCU_Generic_16",
        "STM32G031K8U6_QFN32",
        "STM32F103C8T6_LQFP48",
        "STM32F407VET6_LQFP100",
        "ESP32-S3-WROOM-1",
        "RP2040_QFN56",
        "Conn_01x02",
        "Conn_01x03",
        "Conn_01x04",
        "Conn_01x06",
        "Conn_01x08",
        "USB_C_Power",
        "SW_Push",
        "SW_Push_4Pin",
        "TestPoint",
        "GND",
        "AGND",
        "+3V3",
        "+5V",
        "+12V",
        "+1V8",
        "VCC",
        "VBAT",
        "PWR_FLAG",
    };
}

std::vector<std::string> ListBuiltinFootprintTemplates()
{
    return {
        "R_0201",
        "C_0201",
        "R_0402",
        "C_0402",
        "LED_0402",
        "R_0603",
        "C_0603",
        "L_0603",
        "LED_0603",
        "R_0805",
        "C_0805",
        "L_0805",
        "LED_0805",
        "R_1206",
        "C_1206",
        "L_1206",
        "Crystal_SMD_3225_2Pin",
        "SW_SMD_2Pin_0805",
        "TestPoint_Pad_D1.5mm",
        "D_SOD123",
        "D_SMA",
        "SOT-23-3",
        "SOT-23-5",
        "SOT-23-6",
        "SOT-223-3",
        "SOIC-8",
        "SOIC-14",
        "SOIC-16",
        "TSSOP-8",
        "TSSOP-14",
        "TSSOP-16",
        "TSSOP-20",
        "QFN-16",
        "QFN-20",
        "QFN-24",
        "QFN-32",
        "QFN-56",
        "LQFP-32",
        "LQFP-48",
        "LQFP-64",
        "LQFP-100",
        "WLCSP-16",
        "WLCSP-25",
        "BGA-49",
        "BGA-64",
        "BGA-81",
        "BGA-100",
        "BGA-144",
        "BGA-196",
        "BGA-256",
        "PinHeader_1x02_P2.54mm_Vertical",
        "PinHeader_1x03_P2.54mm_Vertical",
        "PinHeader_1x04_P2.54mm_Vertical",
        "PinHeader_1x06_P2.54mm_Vertical",
        "PinHeader_1x08_P2.54mm_Vertical",
        "USB_C_Receptacle_PowerOnly",
        "MountingHole_2.2mm",
        "MountingHole_2.7mm",
        "MountingHole_3.2mm",
    };
}

std::string SynthesizeKiCadSymbolEntry(
    const SynthSymbolSpec& spec,
    std::vector<SynthSymbolPinInfo>* out_pins,
    double* out_body_w_mm,
    double* out_body_h_mm)
{
    if (out_pins) out_pins->clear();

    const std::string item_name = StripLibPrefix(spec.name.empty() ? "CustomPart" : spec.name);
    const std::string arch      = ToLowerAscii(spec.archetype.empty() ? "ic" : spec.archetype);
    const std::string ref_pfx =
        spec.reference_prefix.empty() ? (spec.is_power ? "#PWR" : "U") : spec.reference_prefix;
    const std::string def_val = spec.default_value.empty() ? item_name : spec.default_value;

    std::vector<std::string> unit_0_1_lines;
    std::vector<std::string> unit_1_1_lines;
    double body_w = 10.16;
    double body_h = 10.16;
    bool hide_pin_nums  = false;
    bool hide_pin_names = false;
    double pin_offset   = 0.508;
    bool is_power_sym   = spec.is_power || arch == "power" || arch == "pwr_flag";
    double ref_x = 0.0, ref_y_lib = 3.81;
    double val_x = 0.0, val_y_lib = -3.81;

    int maxUnit = 1;
    for (const auto& p : spec.pins)
    {
        if (p.unit > maxUnit) maxUnit = p.unit;
    }
    const bool isMultiUnitIc = (!is_power_sym && maxUnit > 1 &&
                                arch != "resistor" && arch != "capacitor" && arch != "inductor" &&
                                arch != "ferrite_bead" && arch != "crystal" && arch != "diode" &&
                                arch != "schottky" && arch != "led" && arch != "tvs" && arch != "nmos" && arch != "pmos" &&
                                arch != "npn" && arch != "pnp" && arch != "sw_push" && arch != "test_point");
    std::vector<std::vector<std::string>> multiUnitLines;

    if (arch == "power" || arch == "pwr_flag")
    {
        is_power_sym   = true;
        hide_pin_nums  = true;
        hide_pin_names = true;
        pin_offset     = 0.0;
        body_w         = 2.54;
        body_h         = 3.81;
        const std::string low_item = ToLowerAscii(item_name);
        const bool is_gnd = (low_item == "gnd" || low_item == "agnd" || low_item == "dgnd" ||
                             low_item == "pgnd" || low_item == "sgnd" || low_item == "earth");
        const std::string ptype = (arch == "pwr_flag") ? "power_out" : "power_in";
        const std::string pname = (arch == "pwr_flag") ? "pwr" : (def_val.empty() ? item_name : def_val);
        const int angle_deg     = is_gnd ? 270 : 90;

        if (arch == "pwr_flag")
        {
            // Compact unobtrusive micro-diamond power flag (hides redundant giant "PWR_FLAG" text)
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.0, 0.0, 0.762, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.762, -0.635, 1.397, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.635, 1.397, 0.0, 2.032, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 2.032, 0.635, 1.397, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.635, 1.397, 0.0, 0.762, 0.1524);
            ref_y_lib = 3.81;
            val_y_lib = 2.85;
        }
        else if (low_item == "sgnd")
        {
            // Classic AD-style Signal Ground (hollow downward triangle)
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.0, 0.0, -1.27, 0.1524);
            unit_0_1_lines.push_back(
                "\t\t\t(polyline (pts (xy -1.10 -1.27) (xy 1.10 -1.27) (xy 0 -2.42) (xy -1.10 -1.27)) "
                "(stroke (width 0.1524) (type solid)) (fill (type none)))");
            ref_y_lib = 2.54;
            val_y_lib = -3.22;
        }
        else if (low_item == "earth")
        {
            // Classic AD-style Earth Ground (bar + 3 diagonal slashes)
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.0, 0.0, -1.27, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.27, -1.27, 1.27, -1.27, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.85, -1.27, -1.32, -2.15, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline",  0.00, -1.27, -0.47, -2.15, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline",  0.85, -1.27,  0.38, -2.15, 0.1524);
            ref_y_lib = 2.54;
            val_y_lib = -2.95;
        }
        else if (is_gnd)
        {
            // Classic AD-style 3-stepped ground with wire-matched stem and snug rail name
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.0, 0.0, -1.27, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.27, -1.27, 1.27, -1.27, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.762, -1.85, 0.762, -1.85, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.30, -2.43, 0.30, -2.43, 0.1524);
            ref_y_lib = 2.54;
            val_y_lib = -3.22;
        }
        else if (low_item == "pwr_arrow")
        {
            // Classic AD-style Arrow power port
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.0, 0.0, 1.27, 0.1524);
            unit_0_1_lines.push_back(
                "\t\t\t(polyline (pts (xy -0.85 1.27) (xy 0 2.38) (xy 0.85 1.27) (xy -0.85 1.27)) "
                "(stroke (width 0.1524) (type solid)) (fill (type none)))");
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 1.27, 0.0, 2.38, 0.1524);
            ref_y_lib = 5.08;
            val_y_lib = 3.18;
        }
        else if (low_item == "pwr_wave")
        {
            // Classic AD-style Wave power port
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.0, 0.0, 1.27, 0.1524);
            unit_0_1_lines.push_back(
                "\t\t\t(polyline (pts (xy -1.27 0.96) (xy -0.78 1.48) (xy -0.22 1.54) "
                "(xy 0.28 1.28) (xy 0.82 1.38) (xy 1.27 1.88)) "
                "(stroke (width 0.1524) (type solid)) (fill (type none)))");
            ref_y_lib = 5.08;
            val_y_lib = 2.66;
        }
        else if (low_item == "pwr_circle")
        {
            // Classic AD-style Circle power port
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.0, 0.0, 1.05, 0.1524);
            unit_0_1_lines.push_back(
                "\t\t\t(circle (center 0 1.75) (radius 0.70) "
                "(stroke (width 0.1524) (type solid)) (fill (type none)))");
            ref_y_lib = 5.08;
            val_y_lib = 3.25;
        }
        else
        {
            // Classic AD-style T-bar power rail with snug 0.30 mm breathing gap before rail name
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.0, 0.0, 1.27, 0.1524);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.27, 1.27, 1.27, 1.27, 0.1524);
            ref_y_lib = 5.08;
            val_y_lib = 2.07;
        }

        EmitPinLine(unit_1_1_lines, ptype, 0.0, 0.0, angle_deg, 0.0, pname, "1", true);
        if (out_pins)
        {
            out_pins->push_back(
                MakePinInfo({"1", pname, ptype, is_gnd ? "top" : "bottom"},
                            0.0, 0.0, angle_deg, 0, is_gnd ? -1 : 1));
        }
    }
    else if (arch == "resistor" || arch == "capacitor" || arch == "capacitor_elec" || arch == "capacitor_tant" ||
             arch == "inductor" || arch == "ferrite_bead" || arch == "crystal" ||
             arch == "diode" || arch == "schottky" || arch == "led" || arch == "tvs" || arch == "sw_push")
    {
        body_w = 5.08;
        body_h = 2.54;
        pin_offset = 0.0;
        const bool is_polar = (arch == "diode" || arch == "schottky" || arch == "led" || arch == "tvs" ||
                               arch == "capacitor_elec" || arch == "capacitor_tant");
        hide_pin_nums  = !is_polar && (arch != "sw_push");
        hide_pin_names = true;

        double two_pin_len = 2.54;
        if (arch == "resistor")
        {
            // Clean AD-style 3-peak sharp zigzag resistor (100-mil pin grid ±5.08 mm, 2.54 mm pins + crisp stubs)
            two_pin_len = 2.54;
            unit_0_1_lines.push_back(
                "\t\t\t(polyline (pts (xy -2.54 0) (xy -1.905 0) (xy -1.5875 0.889) "
                "(xy -0.9525 -0.889) (xy -0.3175 0.889) (xy 0.3175 -0.889) "
                "(xy 0.9525 0.889) (xy 1.5875 -0.889) (xy 1.905 0) (xy 2.54 0)) "
                "(stroke (width 0.3048) (type solid)) (fill (type none)))");
        }
        else if (arch == "capacitor")
        {
            // Seamless pin-to-plate capacitor: pins reach plates directly at ±0.635 (zero mid-lead color/thickness seam)
            two_pin_len = 4.445;
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.635, 1.30, -0.635, -1.30, 0.2032);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.635, 1.30, 0.635, -1.30, 0.2032);
        }
        else if (arch == "capacitor_elec")
        {
            // Polarized aluminum electrolytic capacitor (Pin 1 = + left straight plate, Pin 2 = - right concave arc)
            two_pin_len = 4.445;
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.635, 1.40, -0.635, -1.40, 0.254);
            unit_0_1_lines.push_back(
                "\t\t\t(arc (start 1.15 1.40) (mid 0.635 0) (end 1.15 -1.40) "
                "(stroke (width 0.254) (type solid)) (fill (type none)))");
            // Explicit + polarity mark on Pin 1 (-X) side and - mark on Pin 2 (+X) side
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.032, 1.016, -1.270, 1.016, 0.2032);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.651, 0.635, -1.651, 1.397, 0.2032);
            EmitSingleGridSegment(unit_0_1_lines, "polyline",  1.270, 1.016,  2.032, 1.016, 0.2032);
        }
        else if (arch == "capacitor_tant")
        {
            // Polarized tantalum capacitor (Pin 1 = + hollow positive plate, Pin 2 = - solid filled negative bar)
            two_pin_len = 4.191;
            unit_0_1_lines.push_back(
                "\t\t\t(rectangle (start -0.889 1.45) (end -0.381 -1.45) "
                "(stroke (width 0.22) (type solid)) (fill (type none)))");
            unit_0_1_lines.push_back(
                "\t\t\t(rectangle (start 0.381 1.45) (end 0.889 -1.45) "
                "(stroke (width 0.22) (type solid)) (fill (type outline)))");
            // Explicit + polarity mark on Pin 1 (-X) side and - mark on Pin 2 (+X) side
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.286, 1.016, -1.524, 1.016, 0.2032);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.905, 0.635, -1.905, 1.397, 0.2032);
            EmitSingleGridSegment(unit_0_1_lines, "polyline",  1.524, 1.016,  2.286, 1.016, 0.2032);
        }
        else if (arch == "inductor")
        {
            static constexpr double kLStarts[4] = {-2.54, -1.27, 0.0, 1.27};
            for (double sx : kLStarts)
            {
                const double ex = sx + 1.27;
                const double mx = sx + 0.635;
                unit_0_1_lines.push_back(
                    "\t\t\t(arc (start " + FormatCoordMm(sx) + " 0) (mid " + FormatCoordMm(mx) +
                    " 0.635) (end " + FormatCoordMm(ex) +
                    " 0) (stroke (width 0.2032) (type solid)) (fill (type none)))");
            }
        }
        else if (arch == "ferrite_bead")
        {
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.54, 0.0, -1.778, 0.0);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 1.778, 0.0, 2.54, 0.0);
            unit_0_1_lines.push_back(
                "\t\t\t(rectangle (start -1.778 0.889) (end 1.778 -0.889) "
                "(stroke (width 0.32) (type solid)) (fill (type none)))");
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.016, -0.889, 1.016, 0.889, 0.254);
        }
        else if (arch == "crystal")
        {
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.54, 0.0, -1.143, 0.0);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 1.143, 0.0, 2.54, 0.0);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.143, 1.27, -1.143, -1.27, 0.3048);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 1.143, 1.27, 1.143, -1.27, 0.3048);
            unit_0_1_lines.push_back(
                "\t\t\t(rectangle (start -0.635 1.524) (end 0.635 -1.524) "
                "(stroke (width 0.32) (type solid)) (fill (type none)))");
        }
        else if (arch == "sw_push")
        {
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.54, 0.0, -1.524, 0.0);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 1.524, 0.0, 2.54, 0.0);
            unit_0_1_lines.push_back(
                "\t\t\t(circle (center -1.27 0) (radius 0.28) (stroke (width 0.22) (type solid)) (fill (type none)))");
            unit_0_1_lines.push_back(
                "\t\t\t(circle (center 1.27 0) (radius 0.28) (stroke (width 0.22) (type solid)) (fill (type none)))");
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.651, 0.889, 1.651, 0.889, 0.254);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.889, 0.0, 1.651, 0.254);
        }
        else
        {
            // KiCad standard diode polarity: Pin 1 (left) = Cathode (K), Pin 2 (right) = Anode (A).
            // Triangle points left (2=A -> 1=K) with cathode bar on left at x=-1.143.
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.54, 0.0, -1.143, 0.0, 0.2032);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 1.143, 0.0, 2.54, 0.0, 0.2032);
            unit_0_1_lines.push_back(
                "\t\t\t(polyline (pts (xy 1.143 1.143) (xy 1.143 -1.143) (xy -1.143 0) "
                "(xy 1.143 1.143)) (stroke (width 0.254) (type solid)) (fill (type outline)))");
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.143, 1.143, -1.143, -1.143, 0.254);
            if (arch == "led")
            {
                // Dual optical emission arrows in upper-left quadrant
                EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.10, 1.45, -0.85, 2.40, 0.18);
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.85, 2.40, -0.45, 2.32, 0.18);
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.85, 2.40, -0.77, 2.00, 0.18);
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.55, 1.15, -1.50, 2.10, 0.18);
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.50, 2.10, -1.10, 2.02, 0.18);
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.50, 2.10, -1.42, 1.70, 0.18);
            }
            else if (arch == "schottky")
            {
                // Classic S-hooked Schottky cathode wings
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.143, 1.143, -0.635, 1.143, 0.254);
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.635, 1.143, -0.635, 0.762, 0.254);
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.143, -1.143, -1.651, -1.143, 0.254);
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.651, -1.143, -1.651, -0.762, 0.254);
            }
            else if (arch == "tvs")
            {
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.143, 1.143, -0.635, 1.524, 0.254);
                EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.143, -1.143, -1.651, -1.524, 0.254);
            }
        }

        const std::vector<SynthPinSpec> two_pins =
            spec.pins.size() >= 2
                ? spec.pins
                : std::vector<SynthPinSpec>{{"1", "~", "passive", "left"}, {"2", "~", "passive", "right"}};

        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(two_pins[0].electrical_type),
                    -5.08, 0.0, 0, two_pin_len, two_pins[0].name, two_pins[0].number, false);
        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(two_pins[1].electrical_type),
                    5.08, 0.0, 180, two_pin_len, two_pins[1].name, two_pins[1].number, false);

        if (out_pins)
        {
            out_pins->push_back(MakePinInfo(two_pins[0], -5.08, 0.0, 0, -1, 0));
            out_pins->push_back(MakePinInfo(two_pins[1], 5.08, 0.0, 180, 1, 0));
        }
        ref_y_lib = (arch == "led") ? 3.556 : 2.794;
        val_y_lib = -2.794;
    }
    else if (arch == "crystal_4pin")
    {
        // Authentic 4-pin SMD quartz crystal (1=X1 left, 3=X2 right, 2 & 4=GND case bottom — 100-mil grid!)
        body_w         = 5.08;
        body_h         = 5.08;
        pin_offset     = 0.0;
        hide_pin_nums  = false;
        hide_pin_names = true;

        EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.54, 0.0, -1.143, 0.0);
        EmitSingleGridSegment(unit_0_1_lines, "polyline",  1.143, 0.0,  2.54, 0.0);
        EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.143, 1.27, -1.143, -1.27, 0.3048);
        EmitSingleGridSegment(unit_0_1_lines, "polyline",  1.143, 1.27,  1.143, -1.27, 0.3048);
        unit_0_1_lines.push_back(
            "\t\t\t(rectangle (start -0.635 1.524) (end 0.635 -1.524) "
            "(stroke (width 0.32) (type solid)) (fill (type none)))");
        // Dashed metal case shield outline connecting bottom GND pins 2 & 4
        EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.778, -2.54, 1.778, -2.54, 0.2032);

        const std::vector<SynthPinSpec> cp =
            spec.pins.size() >= 4
                ? spec.pins
                : std::vector<SynthPinSpec>{
                      {"1", "X1", "passive", "left"},
                      {"3", "X2", "passive", "right"},
                      {"2", "GND", "power_in", "bottom"},
                      {"4", "GND2", "power_in", "bottom"},
                  };
        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(cp[0].electrical_type),
                    -5.08, 0.0, 0, 2.54, cp[0].name, cp[0].number, false);
        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(cp[1].electrical_type),
                    5.08, 0.0, 180, 2.54, cp[1].name, cp[1].number, false);
        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(cp[2].electrical_type),
                    -1.27, -5.08, 90, 2.54, cp[2].name, cp[2].number, false);
        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(cp[3].electrical_type),
                    1.27, -5.08, 90, 2.54, cp[3].name, cp[3].number, false);
        if (out_pins)
        {
            out_pins->push_back(MakePinInfo(cp[0], -5.08,  0.0,   0, -1, 0));
            out_pins->push_back(MakePinInfo(cp[1],  5.08,  0.0, 180,  1, 0));
            out_pins->push_back(MakePinInfo(cp[2], -1.27,  5.08, 90,  0, 1));
            out_pins->push_back(MakePinInfo(cp[3],  1.27,  5.08, 90,  0, 1));
        }
        ref_y_lib = 3.048;
        val_y_lib = 1.778;
    }
    else if (arch == "sw_push_4pin")
    {
        // Authentic 4-pin SMD tactile switch (1-2 tied left, 3-4 tied right, center momentary bridge — 100-mil grid!)
        body_w         = 5.08;
        body_h         = 5.08;
        pin_offset     = 0.0;
        hide_pin_nums  = false;
        hide_pin_names = true;

        EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.54,  1.27, -2.54, -1.27, 0.254);
        EmitSingleGridSegment(unit_0_1_lines, "polyline",  2.54,  1.27,  2.54, -1.27, 0.254);
        EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.54,  0.0,  -1.524, 0.0,  0.254);
        EmitSingleGridSegment(unit_0_1_lines, "polyline",  1.524, 0.0,   2.54,  0.0,  0.254);
        unit_0_1_lines.push_back(
            "\t\t\t(circle (center -1.27 0) (radius 0.28) (stroke (width 0.22) (type solid)) (fill (type none)))");
        unit_0_1_lines.push_back(
            "\t\t\t(circle (center 1.27 0) (radius 0.28) (stroke (width 0.22) (type solid)) (fill (type none)))");
        EmitSingleGridSegment(unit_0_1_lines, "polyline", -1.651, 0.889, 1.651, 0.889, 0.254);
        EmitSingleGridSegment(unit_0_1_lines, "polyline",  0.0,   0.889, 0.0,   1.651, 0.254);

        const std::vector<SynthPinSpec> sp =
            spec.pins.size() >= 4
                ? spec.pins
                : std::vector<SynthPinSpec>{
                      {"1", "1", "passive", "left"},
                      {"2", "2", "passive", "left"},
                      {"3", "3", "passive", "right"},
                      {"4", "4", "passive", "right"},
                  };
        EmitPinLine(unit_1_1_lines, "passive", -5.08,  1.27,   0, 2.54, sp[0].name, sp[0].number, false);
        EmitPinLine(unit_1_1_lines, "passive", -5.08, -1.27,   0, 2.54, sp[1].name, sp[1].number, false);
        EmitPinLine(unit_1_1_lines, "passive",  5.08,  1.27, 180, 2.54, sp[2].name, sp[2].number, false);
        EmitPinLine(unit_1_1_lines, "passive",  5.08, -1.27, 180, 2.54, sp[3].name, sp[3].number, false);
        if (out_pins)
        {
            out_pins->push_back(MakePinInfo(sp[0], -5.08, -1.27,   0, -1, 0));
            out_pins->push_back(MakePinInfo(sp[1], -5.08,  1.27,   0, -1, 0));
            out_pins->push_back(MakePinInfo(sp[2],  5.08, -1.27, 180,  1, 0));
            out_pins->push_back(MakePinInfo(sp[3],  5.08,  1.27, 180,  1, 0));
        }
        ref_y_lib = 3.048;
        val_y_lib = -3.048;
    }
    else if (arch == "test_point")
    {
        body_w         = 2.54;
        body_h         = 2.54;
        pin_offset     = 0.0;
        hide_pin_nums  = true;
        hide_pin_names = true;

        unit_0_1_lines.push_back(
            "\t\t\t(circle (center 0 0) (radius 0.762) (stroke (width 0.254) (type solid)) (fill (type none)))");
        EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, -0.762, 0.0, -1.27, 0.254);

        const SynthPinSpec tp_pin =
            spec.pins.empty() ? SynthPinSpec{"1", "1", "passive", "bottom"} : spec.pins.front();
        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(tp_pin.electrical_type),
                    0.0, -2.54, 90, 1.27, tp_pin.name, tp_pin.number, false);
        if (out_pins)
        {
            out_pins->push_back(MakePinInfo(tp_pin, 0.0, 2.54, 90, 0, 1));
        }
        ref_x     = 2.54;
        ref_y_lib = 0.635;
        val_x     = 2.54;
        val_y_lib = -0.889;
    }
    else if (arch == "nmos" || arch == "pmos" || arch == "npn" || arch == "pnp")
    {
        body_w         = 5.08;
        body_h         = 5.08;
        pin_offset     = 0.0;
        hide_pin_names = true;
        hide_pin_nums  = false;

        if (arch == "nmos" || arch == "pmos")
        {
            // Clean AD-style enhancement MOSFET: no clunky outer circle, bold 3-bar channel,
            // solid substrate arrow, and integrated right-side intrinsic body diode.
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.54, 0.0, -0.635, 0.0, 0.3048);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.635, 1.905, -0.635, -1.905, 0.3048);

            // Broken 3-segment enhancement-mode channel
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 1.905, 0.0, 0.9525, 0.3048);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.508, 0.0, -0.508, 0.3048);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, -0.9525, 0.0, -1.905, 0.3048);

            // Drain (top), Source (bottom) & Substrate tie to Source at x=2.54
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 1.397, 2.54, 1.397, 0.3048);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 2.54, 1.397, 2.54, 2.54, 0.3048);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, -1.397, 2.54, -1.397, 0.3048);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 2.54, -1.397, 2.54, -2.54, 0.3048);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 0.0, 0.0, 2.54, 0.0, 0.254);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 2.54, 0.0, 2.54, -1.397, 0.254);

            // Right-side intrinsic body diode bridge
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 2.54, 2.032, 3.683, 2.032, 0.254);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 3.683, 2.032, 3.683, 0.5715, 0.254);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 2.54, -2.032, 3.683, -2.032, 0.254);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", 3.683, -2.032, 3.683, -0.5715, 0.254);

            if (arch == "nmos")
            {
                // Solid channel arrow pointing left (towards gate)
                unit_0_1_lines.push_back(
                    "\t\t\t(polyline (pts (xy 0.08 0) (xy 1.32 0.48) (xy 1.32 -0.48) "
                    "(xy 0.08 0)) (stroke (width 0.18) (type solid)) (fill (type outline)))");
                // Body diode pointing UP (S -> D)
                EmitSingleGridSegment(unit_0_1_lines, "polyline", 3.048, 0.5715, 4.318, 0.5715, 0.3048);
                unit_0_1_lines.push_back(
                    "\t\t\t(polyline (pts (xy 3.683 0.5715) (xy 3.175 -0.5715) (xy 4.191 -0.5715) "
                    "(xy 3.683 0.5715)) (stroke (width 0.18) (type solid)) (fill (type outline)))");
            }
            else
            {
                // Solid channel arrow pointing right (away from gate)
                unit_0_1_lines.push_back(
                    "\t\t\t(polyline (pts (xy 1.85 0) (xy 0.61 0.48) (xy 0.61 -0.48) "
                    "(xy 1.85 0)) (stroke (width 0.18) (type solid)) (fill (type outline)))");
                // Body diode pointing DOWN (D -> S)
                EmitSingleGridSegment(unit_0_1_lines, "polyline", 3.048, -0.5715, 4.318, -0.5715, 0.3048);
                unit_0_1_lines.push_back(
                    "\t\t\t(polyline (pts (xy 3.683 -0.5715) (xy 3.175 0.5715) (xy 4.191 0.5715) "
                    "(xy 3.683 -0.5715)) (stroke (width 0.18) (type solid)) (fill (type outline)))");
            }
        }
        else
        {
            // BJT base bar + collector/emitter leads inside classic BJT circle
            unit_0_1_lines.push_back(
                "\t\t\t(circle (center 0.508 0) (radius 2.794) "
                "(stroke (width 0.254) (type solid)) (fill (type none)))");
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -2.54, 0.0, -0.762, 0.0, 0.254);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.762, 1.778, -0.762, -1.778, 0.3556);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.762, 0.635, 2.54, 2.54, 0.254);
            EmitSingleGridSegment(unit_0_1_lines, "polyline", -0.762, -0.635, 2.54, -2.54, 0.254);

            if (arch == "npn")
            {
                unit_0_1_lines.push_back(
                    "\t\t\t(polyline (pts (xy 1.88 -2.16) (xy 0.74 -1.99) (xy 1.17 -1.27) "
                    "(xy 1.88 -2.16)) (stroke (width 0.18) (type solid)) (fill (type outline)))");
            }
            else
            {
                unit_0_1_lines.push_back(
                    "\t\t\t(polyline (pts (xy -0.10 -1.02) (xy 1.03 -1.19) (xy 0.61 -1.91) "
                    "(xy -0.10 -1.02)) (stroke (width 0.18) (type solid)) (fill (type outline)))");
            }
        }

        const bool is_fet = (arch == "nmos" || arch == "pmos");
        const SynthPinSpec pin_gate =
            spec.pins.size() >= 1 ? spec.pins[0] : SynthPinSpec{"1", is_fet ? "G" : "B", "input", "left"};
        const SynthPinSpec pin_src =
            spec.pins.size() >= 2 ? spec.pins[1] : SynthPinSpec{"2", is_fet ? "S" : "E", "passive", "bottom"};
        const SynthPinSpec pin_drn =
            spec.pins.size() >= 3 ? spec.pins[2] : SynthPinSpec{"3", is_fet ? "D" : "C", "passive", "top"};

        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(pin_gate.electrical_type),
                    -5.08, 0.0, 0, 2.54, pin_gate.name, pin_gate.number, false);
        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(pin_src.electrical_type),
                    2.54, -5.08, 90, 2.54, pin_src.name, pin_src.number, false);
        EmitPinLine(unit_1_1_lines, NormalizePinElectricalType(pin_drn.electrical_type),
                    2.54, 5.08, 270, 2.54, pin_drn.name, pin_drn.number, false);

        if (out_pins)
        {
            out_pins->push_back(MakePinInfo(pin_gate, -5.08, 0.0, 0, -1, 0));
            out_pins->push_back(MakePinInfo(pin_src, 2.54, 5.08, 90, 0, 1));
            out_pins->push_back(MakePinInfo(pin_drn, 2.54, -5.08, 270, 0, -1));
        }

        ref_x     = is_fet ? 5.08 : 4.445;
        ref_y_lib = 1.27;
        val_x     = is_fet ? 5.08 : 4.445;
        val_y_lib = -1.27;
    }
    else if (isMultiUnitIc)
    {
        pin_offset = 0.65;
        multiUnitLines.resize(static_cast<std::size_t>(maxUnit));
        // Multi-unit functional partitioned IC (strictly clean 2-sided LEFT + RIGHT layout with dedicated header strip!)
        pin_offset = 0.65;
        double firstHalfW = 10.16;
        double firstHalfH = 10.16;

        // Functional group detector for inserting subtle 1-grid (2.54mm) visual gaps between pin domains (e.g. VDD vs GND, PA vs PB)
        auto pinVisualGroup = [](const SynthPinSpec& p) -> std::string {
            const std::string up = [&]() {
                std::string s = p.name;
                for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                return s;
            }();
            if (up.rfind("GND", 0) == 0 || up.rfind("VSS", 0) == 0 || up == "EP" || up == "EP_GND" || up == "VSSA") return "GND";
            if (up.rfind("VDD", 0) == 0 || up.rfind("VCC", 0) == 0 || up.rfind("VBAT", 0) == 0 ||
                up.rfind("IOVDD", 0) == 0 || up.rfind("DVDD", 0) == 0 || up == "3V3" || up == "VREF+") return "PWR";
            if (up.rfind("OSC", 0) == 0 || up.rfind("XOSC", 0) == 0 || up == "XIN" || up == "XOUT" ||
                up.find("OSC_") != std::string::npos) return "CLK";
            if (up.find("SWD") != std::string::npos || up.find("SWCLK") != std::string::npos ||
                up.find("TCK") != std::string::npos || up.find("TMS") != std::string::npos ||
                up.find("TDI") != std::string::npos || up.find("TDO") != std::string::npos) return "DBG";
            if (up.size() >= 3 && up[0] == 'P' && up[1] >= 'A' && up[1] <= 'Q' && std::isdigit(static_cast<unsigned char>(up[2])))
                return std::string("P") + up[1];
            return "GEN";
        };

        auto computeRowSlots = [&](const std::vector<SynthPinSpec>& list) -> std::vector<int> {
            std::vector<int> slots;
            slots.reserve(list.size());
            int curSlot = 0;
            std::string prevGrp;
            for (std::size_t i = 0; i < list.size(); ++i)
            {
                const std::string g = pinVisualGroup(list[i]);
                if (i > 0 && g != prevGrp && list.size() >= 6)
                {
                    ++curSlot;  // Clean 1-grid visual separator between functional groups!
                }
                slots.push_back(curSlot);
                ++curSlot;
                prevGrp = g;
            }
            return slots;
        };

        bool unit1HasTopPins = false;
        for (int u = 1; u <= maxUnit; ++u)
        {
            std::vector<SynthPinSpec> left_pins, right_pins, top_pins, bottom_pins;
            for (const auto& p : spec.pins)
            {
                const int pu = p.unit >= 1 ? p.unit : 1;
                if (pu != u) continue;
                const std::string side = NormalizePinSide(p.side);
                if (side == "right") right_pins.push_back(p);
                else if (side == "top") top_pins.push_back(p);
                else if (side == "bottom") bottom_pins.push_back(p);
                else left_pins.push_back(p);
            }
            if (u == 1 && !top_pins.empty()) unit1HasTopPins = true;

            const std::vector<int> leftSlots  = computeRowSlots(left_pins);
            const std::vector<int> rightSlots = computeRowSlots(right_pins);
            const int leftTotalSlots  = leftSlots.empty() ? 0 : (leftSlots.back() + 1);
            const int rightTotalSlots = rightSlots.empty() ? 0 : (rightSlots.back() + 1);
            const int maxSlots        = std::max({leftTotalSlots, rightTotalSlots, 2});
            const std::size_t maxCols = std::max(top_pins.size(), bottom_pins.size());

            const std::string uTitle =
                (static_cast<std::size_t>(u - 1) < spec.unit_names.size() && !spec.unit_names[static_cast<std::size_t>(u - 1)].empty())
                    ? spec.unit_names[static_cast<std::size_t>(u - 1)]
                    : ("Unit " + std::string(1, static_cast<char>('A' + ((u - 1) % 26))));

            std::size_t maxL = 0, maxR = 0, maxT = 0, maxB = 0;
            for (const auto& p : left_pins) if (p.name != "~") maxL = std::max(maxL, p.name.size());
            for (const auto& p : right_pins) if (p.name != "~") maxR = std::max(maxR, p.name.size());
            for (const auto& p : top_pins) if (p.name != "~") maxT = std::max(maxT, p.name.size());
            for (const auto& p : bottom_pins) if (p.name != "~") maxB = std::max(maxB, p.name.size());

            // Dedicated 3.81mm top header band + clearance below divider (expanded if explicit top/bottom pins exist)
            constexpr double kHeaderBandMm = 3.81;
            const double topPinGapMm = top_pins.empty()
                                           ? 2.54
                                           : SnapToGrid50MilMm(static_cast<double>(maxT) * 0.78 + 3.81);
            const double botMarginMm = bottom_pins.empty()
                                           ? 2.54
                                           : SnapToGrid50MilMm(static_cast<double>(maxB) * 0.78 + 3.81);
            const double pinSpanMm = static_cast<double>(std::max(1, maxSlots - 1)) * kSchGrid100MilMm;
            const double totalH    = kHeaderBandMm + topPinGapMm + pinSpanMm + botMarginMm;
            const double half_h    = std::ceil((totalH * 0.5) / kSchGrid100MilMm) * kSchGrid100MilMm;

            const double lr_w    = SnapToGrid50MilMm(static_cast<double>(maxL + maxR) * 0.62 + 5.08);
            const double title_w = SnapToGrid50MilMm(static_cast<double>(uTitle.size()) * 0.44 + 2.54);
            const double tb_w    = maxCols > 0
                                       ? SnapToGrid50MilMm(static_cast<double>(maxCols - 1) * kSchGrid100MilMm * 0.5 + 2.54)
                                       : 5.08;
            const double half_w  = std::ceil(std::max({10.16, lr_w, title_w, tb_w}) / kSchGrid100MilMm) * kSchGrid100MilMm;

            if (u == 1)
            {
                firstHalfW = half_w;
                firstHalfH = half_h;
                body_w = half_w * 2.0;
                body_h = half_h * 2.0;
            }

            auto& uLines = multiUnitLines[static_cast<std::size_t>(u - 1)];
            // Outer body rectangle
            uLines.push_back(
                "\t\t\t(rectangle (start " + FormatCoordMm(-half_w) + " " + FormatCoordMm(half_h) +
                ") (end " + FormatCoordMm(half_w) + " " + FormatCoordMm(-half_h) +
                ") (stroke (width 0.254) (type default)) (fill (type background)))");
            // Dedicated header divider line separating Unit title cleanly from pins below
            const double headerLineY = half_h - kHeaderBandMm;
            uLines.push_back(
                "\t\t\t(polyline (pts (xy " + FormatCoordMm(-half_w) + " " + FormatCoordMm(headerLineY) +
                ") (xy " + FormatCoordMm(half_w) + " " + FormatCoordMm(headerLineY) +
                ")) (stroke (width 0.15) (type default)) (fill (type none)))");
            // Centered Unit title safely inside the dedicated top header bar
            uLines.push_back(
                "\t\t\t(text \"" + EscapeSexprString(uTitle) + "\" (at 0 " + FormatCoordMm(half_h - kHeaderBandMm * 0.5) +
                " 0) (effects (font (size 1.05 1.05) bold)))");

            const double pin_len = 2.0 * kSchGrid100MilMm;
            // First pin row snapped cleanly onto 100-mil grid strictly below header divider
            const double firstPinY = std::floor((headerLineY - topPinGapMm) / kSchGrid100MilMm) * kSchGrid100MilMm;

            for (std::size_t i = 0; i < left_pins.size(); ++i)
            {
                const auto& p = left_pins[i];
                const std::string et = NormalizePinElectricalType(p.electrical_type);
                const double x_tip = -(half_w + pin_len);
                const double y_lib = SnapToGrid50MilMm(firstPinY - static_cast<double>(leftSlots[i]) * kSchGrid100MilMm);
                EmitPinLine(uLines, et, x_tip, y_lib, 0, pin_len, p.name, p.number);
                if (out_pins && u == 1) out_pins->push_back(MakePinInfo(p, x_tip, -y_lib, 0, -1, 0));
            }
            for (std::size_t i = 0; i < right_pins.size(); ++i)
            {
                const auto& p = right_pins[i];
                const std::string et = NormalizePinElectricalType(p.electrical_type);
                const double x_tip = half_w + pin_len;
                const double y_lib = SnapToGrid50MilMm(firstPinY - static_cast<double>(rightSlots[i]) * kSchGrid100MilMm);
                EmitPinLine(uLines, et, x_tip, y_lib, 180, pin_len, p.name, p.number);
                if (out_pins && u == 1) out_pins->push_back(MakePinInfo(p, x_tip, -y_lib, 180, 1, 0));
            }
            if (!top_pins.empty())
            {
                const double startOff = (static_cast<double>(top_pins.size()) - 1.0) * 0.5 * kSchGrid100MilMm;
                for (std::size_t i = 0; i < top_pins.size(); ++i)
                {
                    const auto& p = top_pins[i];
                    const std::string et = NormalizePinElectricalType(p.electrical_type);
                    const double x_lib = SnapToGrid50MilMm(-(startOff - static_cast<double>(i) * kSchGrid100MilMm));
                    const double y_tip = half_h + pin_len;
                    EmitPinLine(uLines, et, x_lib, y_tip, 270, pin_len, p.name, p.number);
                    if (out_pins && u == 1) out_pins->push_back(MakePinInfo(p, x_lib, -y_tip, 270, 0, -1));
                }
            }
            if (!bottom_pins.empty())
            {
                const double startOff = (static_cast<double>(bottom_pins.size()) - 1.0) * 0.5 * kSchGrid100MilMm;
                for (std::size_t i = 0; i < bottom_pins.size(); ++i)
                {
                    const auto& p = bottom_pins[i];
                    const std::string et = NormalizePinElectricalType(p.electrical_type);
                    const double x_lib = SnapToGrid50MilMm(-(startOff - static_cast<double>(i) * kSchGrid100MilMm));
                    const double y_tip = -(half_h + pin_len);
                    EmitPinLine(uLines, et, x_lib, y_tip, 90, pin_len, p.name, p.number);
                    if (out_pins && u == 1) out_pins->push_back(MakePinInfo(p, x_lib, -y_tip, 90, 0, 1));
                }
            }
        }
        if (unit1HasTopPins)
        {
            ref_x     = firstHalfW + 1.524;
            ref_y_lib = firstHalfH + 0.35;
            val_x     = firstHalfW + 1.524;
            val_y_lib = firstHalfH - 2.19;
        }
        else
        {
            ref_x     = -firstHalfW;
            ref_y_lib = firstHalfH + 3.81;
            val_x     = -firstHalfW;
            val_y_lib = firstHalfH + 1.27;
        }
    }
    else
    {
        // Generic rectangular IC / Connector grouped by left/right/top/bottom sides on exact 50/100 mil grid.
        pin_offset = 0.65;
        std::vector<SynthPinSpec> left_pins, right_pins, top_pins, bottom_pins;
        for (const auto& p : spec.pins)
        {
            const std::string side = NormalizePinSide(p.side);
            if (side == "right") right_pins.push_back(p);
            else if (side == "top") top_pins.push_back(p);
            else if (side == "bottom") bottom_pins.push_back(p);
            else left_pins.push_back(p);
        }
        if (left_pins.empty() && right_pins.empty() && top_pins.empty() && bottom_pins.empty())
        {
            left_pins.push_back({"1", "IN", "passive", "left"});
            right_pins.push_back({"2", "OUT", "passive", "right"});
        }

        const std::size_t max_rows = std::max<std::size_t>({left_pins.size(), right_pins.size(), 1});
        const std::size_t max_cols = std::max<std::size_t>({top_pins.size(), bottom_pins.size(), 0});

        std::size_t max_left_chars = 0;
        for (const auto& p : left_pins)
        {
            if (p.name != "~") max_left_chars = std::max(max_left_chars, p.name.size());
        }
        std::size_t max_right_chars = 0;
        for (const auto& p : right_pins)
        {
            if (p.name != "~") max_right_chars = std::max(max_right_chars, p.name.size());
        }

        std::size_t max_top_chars = 0;
        for (const auto& p : top_pins)
        {
            if (p.name != "~") max_top_chars = std::max(max_top_chars, p.name.size());
        }
        std::size_t max_bottom_chars = 0;
        for (const auto& p : bottom_pins)
        {
            if (p.name != "~") max_bottom_chars = std::max(max_bottom_chars, p.name.size());
        }

        const bool has_tb_pins = (!top_pins.empty() || !bottom_pins.empty());
        const double v_span_mm = static_cast<double>(max_rows - 1) * kSchGrid100MilMm;
        double half_h_mm = SnapToGrid50MilMm(
            std::max(v_span_mm * 0.5 + kSchGrid100MilMm,
                     has_tb_pins ? 3.81 : 2.54));
        if (has_tb_pins)
        {
            const std::size_t max_tb_chars = std::max(max_top_chars, max_bottom_chars);
            const double tb_clear_h = v_span_mm * 0.5 +
                SnapToGrid50MilMm(static_cast<double>(max_tb_chars) * 0.78 + 3.81);
            half_h_mm = std::ceil(std::max(half_h_mm, tb_clear_h) / kSchGrid100MilMm) * kSchGrid100MilMm;
        }

        const double base_lr_half_w =
            (!left_pins.empty() && !right_pins.empty()) ? (max_rows <= 2 ? 6.35 : 7.62) : 5.08;
        const double lr_char_scale = has_tb_pins ? 0.56 : 0.48;
        const double lr_pad_mm     = has_tb_pins ? 3.0 : 2.2;
        const double text_lr_half_w =
            SnapToGrid50MilMm(static_cast<double>(max_left_chars + max_right_chars) * lr_char_scale + lr_pad_mm);
        const double lr_req_half_w = std::max(base_lr_half_w, text_lr_half_w);
        const double tb_req_half_w =
            max_cols > 0
                ? SnapToGrid50MilMm(static_cast<double>(max_cols - 1) * kSchGrid100MilMm * 0.5 + kSchGrid100MilMm)
                : 5.08;
        double half_w_mm = std::max(lr_req_half_w, tb_req_half_w);
        if (has_tb_pins)
        {
            half_w_mm = std::ceil(half_w_mm / kSchGrid100MilMm) * kSchGrid100MilMm;
        }

        body_w = half_w_mm * 2.0;
        body_h = half_h_mm * 2.0;

        unit_0_1_lines.push_back(
            "\t\t\t(rectangle (start " + FormatCoordMm(-half_w_mm) + " " + FormatCoordMm(half_h_mm) +
            ") (end " + FormatCoordMm(half_w_mm) + " " + FormatCoordMm(-half_h_mm) +
            ") (stroke (width 0.254) (type default)) (fill (type background)))");

        const bool is_conn_arch = (arch == "connector" || arch == "usb_c_power");
        if (is_conn_arch)
        {
            if (!left_pins.empty())
            {
                EmitSingleGridSegment(unit_0_1_lines, "polyline",
                                      -half_w_mm + 0.762, half_h_mm,
                                      -half_w_mm + 0.762, -half_h_mm, 0.15);
            }
            if (!right_pins.empty())
            {
                EmitSingleGridSegment(unit_0_1_lines, "polyline",
                                      half_w_mm - 0.762, half_h_mm,
                                      half_w_mm - 0.762, -half_h_mm, 0.15);
            }
        }
        else if (spec.pins.size() >= 4)
        {
            unit_0_1_lines.push_back(
                "\t\t\t(circle (center " + FormatCoordMm(-half_w_mm + 0.75) + " " +
                FormatCoordMm(half_h_mm - 0.75) +
                ") (radius 0.30) (stroke (width 0.15) (type solid)) (fill (type outline)))");
        }

        const double pin_len_mm =
            (!is_conn_arch && spec.pins.size() >= 8) ? (2.0 * kSchGrid100MilMm) : kSchGrid100MilMm;

        auto emit_side_list = [&](const std::vector<SynthPinSpec>& list, const std::string& side)
        {
            const double count_d = static_cast<double>(list.size());
            const double start_offset = (count_d - 1.0) * 0.5 * kSchGrid100MilMm;

            for (std::size_t i = 0; i < list.size(); ++i)
            {
                const auto& p    = list[i];
                const std::string et = NormalizePinElectricalType(p.electrical_type);
                const double idx_off = start_offset - static_cast<double>(i) * kSchGrid100MilMm;
                if (side == "left")
                {
                    const double x_tip = -(half_w_mm + pin_len_mm);
                    const double y_lib = SnapToGrid50MilMm(idx_off);
                    EmitPinLine(unit_1_1_lines, et, x_tip, y_lib, 0, pin_len_mm, p.name, p.number);
                    if (is_conn_arch)
                    {
                        unit_0_1_lines.push_back(
                            "\t\t\t(circle (center " + FormatCoordMm(-half_w_mm + 0.38) + " " +
                            FormatCoordMm(y_lib) +
                            ") (radius 0.26) (stroke (width 0.20) (type solid)) (fill (type none)))");
                    }
                    if (out_pins) out_pins->push_back(MakePinInfo(p, x_tip, -y_lib, 0, -1, 0));
                }
                else if (side == "right")
                {
                    const double x_tip = (half_w_mm + pin_len_mm);
                    const double y_lib = SnapToGrid50MilMm(idx_off);
                    EmitPinLine(unit_1_1_lines, et, x_tip, y_lib, 180, pin_len_mm, p.name, p.number);
                    if (is_conn_arch)
                    {
                        unit_0_1_lines.push_back(
                            "\t\t\t(circle (center " + FormatCoordMm(half_w_mm - 0.38) + " " +
                            FormatCoordMm(y_lib) +
                            ") (radius 0.26) (stroke (width 0.20) (type solid)) (fill (type none)))");
                    }
                    if (out_pins) out_pins->push_back(MakePinInfo(p, x_tip, -y_lib, 180, 1, 0));
                }
                else if (side == "top")
                {
                    const double x_lib = SnapToGrid50MilMm(-idx_off);
                    const double y_tip = (half_h_mm + pin_len_mm);
                    EmitPinLine(unit_1_1_lines, et, x_lib, y_tip, 270, pin_len_mm, p.name, p.number);
                    if (out_pins) out_pins->push_back(MakePinInfo(p, x_lib, -y_tip, 270, 0, -1));
                }
                else
                {
                    const double x_lib = SnapToGrid50MilMm(-idx_off);
                    const double y_tip = -(half_h_mm + pin_len_mm);
                    EmitPinLine(unit_1_1_lines, et, x_lib, y_tip, 90, pin_len_mm, p.name, p.number);
                    if (out_pins) out_pins->push_back(MakePinInfo(p, x_lib, -y_tip, 90, 0, 1));
                }
            }
        };

        emit_side_list(left_pins, "left");
        emit_side_list(right_pins, "right");
        emit_side_list(top_pins, "top");
        emit_side_list(bottom_pins, "bottom");

        if (!top_pins.empty())
        {
            // Place Ref and Value cleanly at top-right exterior corner with generous 2.54 mm vertical spacing (AD MCU convention)
            ref_x     = half_w_mm + 1.524;
            ref_y_lib = half_h_mm + 0.35;
            val_x     = half_w_mm + 1.524;
            val_y_lib = half_h_mm - 2.19;
        }
        else if (!bottom_pins.empty())
        {
            // Keep both Reference and Value cleanly stacked above top edge with generous vertical separation.
            val_y_lib = half_h_mm + 1.75;
            ref_y_lib = half_h_mm + 4.10;
        }
        else
        {
            ref_y_lib = half_h_mm + 2.54;
            val_y_lib = -(half_h_mm + 2.54);
        }
    }

    if (out_body_w_mm) *out_body_w_mm = body_w;
    if (out_body_h_mm) *out_body_h_mm = body_h;

    std::ostringstream ss;
    ss << "\t(symbol \"" << EscapeSexprString(item_name) << "\"";
    if (is_power_sym)
    {
        ss << "\n\t\t(power global)";
    }
    if (hide_pin_nums)
    {
        ss << "\n\t\t(pin_numbers (hide yes))";
    }
    if (hide_pin_names || pin_offset != 0.508)
    {
        ss << "\n\t\t(pin_names (offset " << FormatCoordMm(pin_offset) << ")";
        if (hide_pin_names)
        {
            ss << " (hide yes)";
        }
        ss << ")";
    }
    ss << "\n\t\t(exclude_from_sim no)\n"
       << "\t\t(in_bom " << (is_power_sym ? "no" : "yes") << ")\n"
       << "\t\t(on_board " << (is_power_sym ? "no" : "yes") << ")\n"
       << "\t\t(in_pos_files " << (is_power_sym ? "no" : "yes") << ")\n"
       << "\t\t(duplicate_pin_numbers_are_jumpers no)\n";

    ss << "\t\t(property \"Reference\" \"" << EscapeSexprString(ref_pfx) << "\" (at "
       << FormatCoordMm(ref_x) << " " << FormatCoordMm(ref_y_lib) << " 0)";
    if (is_power_sym)
    {
        ss << " (hide yes)";
    }
    ss << " (effects (font (size 1.08 1.08))"
       << ((ref_x > 0.5 || isMultiUnitIc) ? " (justify left)" : "") << "))\n";

    ss << "\t\t(property \"Value\" \"" << EscapeSexprString(def_val) << "\" (at "
       << FormatCoordMm(val_x) << " " << FormatCoordMm(val_y_lib) << " 0)";
    if (arch == "pwr_flag")
    {
        ss << " (hide yes)";
    }
    ss << " (effects (font (size " << (is_power_sym ? "1.00 1.00" : "1.08 1.08") << "))"
       << ((val_x > 0.5 || isMultiUnitIc) ? " (justify left)" : "") << "))\n";

    ss << "\t\t(property \"Footprint\" \"" << EscapeSexprString(spec.default_footprint)
       << "\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t(property \"Datasheet\" \"" << EscapeSexprString(spec.datasheet_url)
       << "\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t(property \"Description\" \"" << EscapeSexprString(spec.description)
       << "\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n";
    if (!spec.lcsc_part.empty())
        ss << "\t\t(property \"LCSC\" \"" << EscapeSexprString(spec.lcsc_part)
           << "\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n";
    if (!spec.mpn.empty())
        ss << "\t\t(property \"MPN\" \"" << EscapeSexprString(spec.mpn)
           << "\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n";
    if (!spec.manufacturer.empty())
        ss << "\t\t(property \"Manufacturer\" \"" << EscapeSexprString(spec.manufacturer)
           << "\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n";
    if (!spec.specs.empty())
        ss << "\t\t(property \"Specs\" \"" << EscapeSexprString(spec.specs)
           << "\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n";

    if (isMultiUnitIc)
    {
        ss << "\t\t(symbol \"" << EscapeSexprString(item_name) << "_0_1\"\n\t\t)\n";
        for (int u = 1; u <= maxUnit; ++u)
        {
            ss << "\t\t(symbol \"" << EscapeSexprString(item_name) << "_" << u << "_1\"\n";
            for (const auto& l : multiUnitLines[static_cast<std::size_t>(u - 1)])
            {
                ss << l << "\n";
            }
            ss << "\t\t)\n";
        }
    }
    else
    {
        ss << "\t\t(symbol \"" << EscapeSexprString(item_name) << "_0_1\"\n";
        for (const auto& l : unit_0_1_lines)
        {
            ss << l << "\n";
        }
        ss << "\t\t)\n";

        ss << "\t\t(symbol \"" << EscapeSexprString(item_name) << "_1_1\"\n";
        for (const auto& l : unit_1_1_lines)
        {
            ss << l << "\n";
        }
        ss << "\t\t)\n";
    }
    ss << "\t\t(embedded_fonts no)\n";
    ss << "\t)";
    return ss.str();
}

bool UpsertSymbolsIntoKiCadSymLib(
    const std::filesystem::path& sym_lib_path,
    const std::vector<SynthSymbolSpec>& specs,
    std::string* out_error)
{
    if (sym_lib_path.empty())
    {
        if (out_error) *out_error = "符号库路径为空";
        return false;
    }

    std::string existing_text;
    {
        std::ifstream ifs(sym_lib_path, std::ios::binary);
        if (ifs.is_open())
        {
            std::ostringstream oss;
            oss << ifs.rdbuf();
            existing_text = oss.str();
        }
    }

    std::vector<std::pair<std::string, std::string>> ordered_blocks;
    if (!existing_text.empty())
    {
        for (const std::string& blk : ExtractTopLevelSymbolBlocks(existing_text))
        {
            std::string name;
            if (TryParseSymbolNameFromBlockHeader(blk, name))
            {
                ordered_blocks.emplace_back(std::move(name), blk);
            }
        }
    }

    for (const auto& spec : specs)
    {
        const std::string key = StripLibPrefix(spec.name.empty() ? "CustomPart" : spec.name);
        const std::string rendered = SynthesizeKiCadSymbolEntry(spec);
        bool replaced = false;
        for (auto& [k, v] : ordered_blocks)
        {
            if (k == key)
            {
                v        = rendered;
                replaced = true;
                break;
            }
        }
        if (!replaced)
        {
            ordered_blocks.emplace_back(key, rendered);
        }
    }

    std::error_code ec;
    if (sym_lib_path.has_parent_path())
    {
        std::filesystem::create_directories(sym_lib_path.parent_path(), ec);
    }

    std::ofstream ofs(sym_lib_path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        if (out_error) *out_error = "无法写入符号库文件: " + sym_lib_path.string();
        return false;
    }

    ofs << "(kicad_symbol_lib\n"
        << "\t(version 20251024)\n"
        << "\t(generator \"kicad_symbol_editor\")\n"
        << "\t(generator_version \"10.0\")\n";
    for (const auto& [_, blk] : ordered_blocks)
    {
        ofs << blk << "\n";
    }
    ofs << ")\n";
    return ofs.good();
}

}  // namespace lixteen::agent
