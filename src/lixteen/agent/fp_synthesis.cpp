#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/library/stock_envelopes.h"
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
#include <set>
#include <sstream>
#include <unordered_map>

namespace lixteen::agent
{
namespace
{

using lixteen::agent::sch_detail::TryParseTrailingInt;
using lixteen::util::EscapeSexprString;
using lixteen::util::StripLibPrefix;
using lixteen::util::ToLowerAscii;

void EmitSmdPad(std::ostringstream& ss,
                const SynthFootprintPadInfo& pad)
{
    ss << "\t(pad \"" << EscapeSexprString(pad.number) << "\" smd " << pad.shape
       << " (at " << FormatCoordMm(pad.x_mm) << " " << FormatCoordMm(pad.y_mm) << ")"
       << " (size " << FormatCoordMm(pad.width_mm) << " " << FormatCoordMm(pad.height_mm) << ")"
       << " (layers \"F.Cu\" \"F.Paste\" \"F.Mask\")";
    if (pad.shape == "roundrect")
    {
        ss << " (roundrect_rratio 0.25)";
    }
    ss << ")\n";
}

void EmitThtPad(std::ostringstream& ss,
                const SynthFootprintPadInfo& pad)
{
    if (pad.pad_type == "np_thru_hole")
    {
        ss << "\t(pad \"\" np_thru_hole " << pad.shape
           << " (at " << FormatCoordMm(pad.x_mm) << " " << FormatCoordMm(pad.y_mm) << ")"
           << " (size " << FormatCoordMm(pad.width_mm) << " " << FormatCoordMm(pad.height_mm) << ")"
           << " (drill " << FormatCoordMm(pad.drill_mm) << ")"
           << " (layers \"*.Cu\" \"*.Mask\"))\n";
        return;
    }
    ss << "\t(pad \"" << EscapeSexprString(pad.number) << "\" thru_hole " << pad.shape
       << " (at " << FormatCoordMm(pad.x_mm) << " " << FormatCoordMm(pad.y_mm) << ")"
       << " (size " << FormatCoordMm(pad.width_mm) << " " << FormatCoordMm(pad.height_mm) << ")"
       << " (drill " << FormatCoordMm(pad.drill_mm) << ")"
       << " (layers \"*.Cu\" \"*.Mask\"))\n";
}

}  // namespace

namespace
{

constexpr std::string_view kJedecBgaRowAlphabet = "ABCDEFGHJKLMNPRTUVWY";  // 20 JEDEC letters (skips I,O,Q,S,X,Z)

std::string FormatJedecBgaRowLabel(int row_idx)
{
    if (row_idx < 0) row_idx = 0;
    const int n = static_cast<int>(kJedecBgaRowAlphabet.size());
    if (row_idx < n)
    {
        return std::string(1, kJedecBgaRowAlphabet[static_cast<std::size_t>(row_idx)]);
    }
    const int hi = (row_idx / n) - 1;
    const int lo = row_idx % n;
    std::string out;
    out.push_back(kJedecBgaRowAlphabet[static_cast<std::size_t>(std::clamp(hi, 0, n - 1))]);
    out.push_back(kJedecBgaRowAlphabet[static_cast<std::size_t>(lo)]);
    return out;
}

int JedecBgaLetterIndex(char ch)
{
    const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    const std::size_t pos = kJedecBgaRowAlphabet.find(up);
    return (pos == std::string_view::npos) ? -1 : static_cast<int>(pos);
}

bool TryParseJedecBgaBallCoord(std::string_view pin, int& out_row, int& out_col)
{
    // Trim ASCII spaces
    while (!pin.empty() && std::isspace(static_cast<unsigned char>(pin.front()))) pin.remove_prefix(1);
    while (!pin.empty() && std::isspace(static_cast<unsigned char>(pin.back()))) pin.remove_suffix(1);
    if (pin.size() < 2 || pin.size() > 4) return false;

    std::size_t alphaLen = 0;
    while (alphaLen < pin.size() && std::isalpha(static_cast<unsigned char>(pin[alphaLen])))
    {
        ++alphaLen;
    }
    if (alphaLen < 1 || alphaLen > 2 || alphaLen == pin.size()) return false;

    int row = 0;
    if (alphaLen == 1)
    {
        row = JedecBgaLetterIndex(pin[0]);
        if (row < 0) return false;
    }
    else
    {
        const int hi = JedecBgaLetterIndex(pin[0]);
        const int lo = JedecBgaLetterIndex(pin[1]);
        if (hi < 0 || lo < 0) return false;
        row = (hi + 1) * static_cast<int>(kJedecBgaRowAlphabet.size()) + lo;
    }

    int col = 0;
    for (std::size_t i = alphaLen; i < pin.size(); ++i)
    {
        if (!std::isdigit(static_cast<unsigned char>(pin[i]))) return false;
        col = col * 10 + (pin[i] - '0');
    }
    if (col < 1 || col > 48 || row > 48) return false;
    out_row = row;
    out_col = col - 1;
    return true;
}

bool TryExtractPitchMm(std::string_view low, double& out_pitch)
{
    for (std::size_t i = 0; i + 2 < low.size(); ++i)
    {
        if (low[i] == 'p' && (i == 0 || low[i - 1] == '_' || low[i - 1] == '-' || low[i - 1] == ' '))
        {
            std::size_t j = i + 1;
            bool seenDigit = false;
            bool seenDot = false;
            while (j < low.size())
            {
                const char c = low[j];
                if (std::isdigit(static_cast<unsigned char>(c))) { seenDigit = true; ++j; }
                else if (c == '.' && !seenDot) { seenDot = true; ++j; }
                else break;
            }
            if (seenDigit)
            {
                const double v = std::atof(std::string(low.substr(i + 1, j - (i + 1))).c_str());
                if (v >= 0.20 && v <= 2.54)
                {
                    out_pitch = v;
                    return true;
                }
            }
        }
    }
    return false;
}

bool TryExtractBodyWxH(std::string_view low, double& out_w, double& out_h)
{
    for (std::size_t i = 0; i + 3 < low.size(); ++i)
    {
        if ((i == 0 || low[i - 1] == '_' || low[i - 1] == '-' || low[i - 1] == ' ') &&
            std::isdigit(static_cast<unsigned char>(low[i])))
        {
            std::size_t j = i;
            bool dot1 = false;
            while (j < low.size() && (std::isdigit(static_cast<unsigned char>(low[j])) || (low[j] == '.' && !dot1)))
            {
                if (low[j] == '.') dot1 = true;
                ++j;
            }
            if (j < low.size() && low[j] == 'x' && j + 1 < low.size() &&
                std::isdigit(static_cast<unsigned char>(low[j + 1])))
            {
                std::size_t k = j + 1;
                bool dot2 = false;
                while (k < low.size() && (std::isdigit(static_cast<unsigned char>(low[k])) || (low[k] == '.' && !dot2)))
                {
                    if (low[k] == '.') dot2 = true;
                    ++k;
                }
                const double w = std::atof(std::string(low.substr(i, j - i)).c_str());
                const double h = std::atof(std::string(low.substr(j + 1, k - (j + 1))).c_str());
                if (w >= 1.0 && w <= 60.0 && h >= 1.0 && h <= 60.0)
                {
                    out_w = w;
                    out_h = h;
                    return true;
                }
            }
        }
    }
    return false;
}

}  // namespace

bool LooksLikeBgaBallPinNumber(std::string_view pin_num)
{
    int r = 0, c = 0;
    return TryParseJedecBgaBallCoord(pin_num, r, c);
}

bool IsBgaBallGridPins(const std::vector<std::string>& pin_numbers)
{
    if (pin_numbers.size() < 4) return false;
    int bgaCount = 0;
    int nonEmpty = 0;
    for (const auto& p : pin_numbers)
    {
        if (p.empty()) continue;
        ++nonEmpty;
        if (LooksLikeBgaBallPinNumber(p)) ++bgaCount;
    }
    return (nonEmpty >= 4) && (bgaCount >= 4) && (bgaCount * 10 >= nonEmpty * 4);
}

bool TryInferFootprintSpecFromName(std::string_view fp_name, SynthFootprintSpec& out_spec)
{
    const std::string item = StripLibPrefix(fp_name);
    std::string       low  = ToLowerAscii(item);

    out_spec      = SynthFootprintSpec{};
    out_spec.name = item;

    // Detect _HD high-density compact land-pattern variant and strip suffix for base geometry matching
    if (low.size() > 3 && (low.substr(low.size() - 3) == "_hd" || low.substr(low.size() - 3) == "-hd"))
    {
        out_spec.high_density = true;
        low.erase(low.size() - 3);
    }

    if (low.find("testpoint") != std::string::npos || low == "tp" || low.rfind("tp_", 0) == 0)
    {
        out_spec.package_type = "testpoint";
        out_spec.pin_count    = 1;
        return true;
    }
    if (low.find("3225") != std::string::npos || low.find("crystal") != std::string::npos || low.find("xtal") != std::string::npos)
    {
        out_spec.package_type = "crystal_3225";
        out_spec.pin_count    = (low.find("4p") != std::string::npos) ? 4 : 2;
        return true;
    }
    if (low.find("sw_smd") != std::string::npos || low.find("sw_tact") != std::string::npos)
    {
        const bool is4p = (low.find("4p") != std::string::npos || low.find("5.1x5.1") != std::string::npos);
        out_spec.package_type = is4p ? "sw_smd_4p" : "sw_smd_2p";
        out_spec.pin_count    = is4p ? 4 : 2;
        return true;
    }
    if (low.rfind("l_pwr", 0) == 0)
    {
        out_spec.package_type = "power_ind";
        out_spec.pin_count    = 2;
        if (low.find("10x10") != std::string::npos || low.find("1040") != std::string::npos) { out_spec.body_width_mm = 10.0; out_spec.body_height_mm = 10.0; }
        else if (low.find("6.5x6.5") != std::string::npos || low.find("6045") != std::string::npos) { out_spec.body_width_mm = 6.5; out_spec.body_height_mm = 6.5; }
        else if (low.find("5040") != std::string::npos || low.find("5x5") != std::string::npos) { out_spec.body_width_mm = 5.0; out_spec.body_height_mm = 5.0; }
        else if (low.find("3015") != std::string::npos || low.find("3x3") != std::string::npos) { out_spec.body_width_mm = 3.0; out_spec.body_height_mm = 3.0; }
        else if (low.find("2520") != std::string::npos || low.find("2.5x2") != std::string::npos) { out_spec.body_width_mm = 2.5; out_spec.body_height_mm = 2.0; }
        else if (low.find("2016") != std::string::npos || low.find("2.0x1.6") != std::string::npos) { out_spec.body_width_mm = 2.0; out_spec.body_height_mm = 1.6; }
        else { out_spec.body_width_mm = 4.0; out_spec.body_height_mm = 4.0; }
        return true;
    }
    if (low.find("esp32") != std::string::npos && low.find("wroom") != std::string::npos)
    {
        out_spec.package_type   = "mod_esp32_s3";
        out_spec.pin_count      = 41;
        out_spec.pitch_mm       = 1.27;
        out_spec.body_width_mm  = 18.0;
        out_spec.body_height_mm = 25.5;
        return true;
    }
    if (low.find("fpc_") != std::string::npos)
    {
        out_spec.package_type = "fpc";
        out_spec.pin_count    = 10;
        out_spec.pitch_mm     = 0.50;
        return true;
    }
    if (low.find("conn_gh") != std::string::npos)
    {
        out_spec.package_type = "conn_gh";
        out_spec.pin_count    = 4;
        out_spec.pitch_mm     = 1.25;
        return true;
    }
    if (low.find("conn_xh") != std::string::npos)
    {
        out_spec.package_type = "pin_header_1xN";
        out_spec.pin_count    = 4;
        out_spec.pitch_mm     = 2.50;
        return true;
    }
    if (low.find("cp_elec") != std::string::npos || low.find("elec_4x5") != std::string::npos ||
        low.find("elec_5x5") != std::string::npos || low.find("elec_6.3x") != std::string::npos ||
        low.find("elec_8x10") != std::string::npos || low.find("elec_10x10") != std::string::npos ||
        ((low.find("cp") != std::string::npos || low.find("elec") != std::string::npos || low.find("cap") != std::string::npos) &&
         (low.find("4x5.4") != std::string::npos || low.find("5x5.4") != std::string::npos ||
          low.find("6.3x5.4") != std::string::npos || low.find("6.3x7.7") != std::string::npos ||
          low.find("8x10.5") != std::string::npos || low.find("10x10.5") != std::string::npos)))
    {
        out_spec.package_type = low.starts_with("cb_elec_") ? "cb_elec_smd" : "cp_elec_smd";
        out_spec.pin_count    = 2;
        if (low.find("10x10") != std::string::npos) { out_spec.body_width_mm = 10.30; out_spec.body_height_mm = 10.30; }
        else if (low.find("8x10") != std::string::npos) { out_spec.body_width_mm = 8.30; out_spec.body_height_mm = 8.30; }
        else if (low.find("4x5") != std::string::npos) { out_spec.body_width_mm = 4.30; out_spec.body_height_mm = 4.30; }
        else if (low.find("5x5") != std::string::npos) { out_spec.body_width_mm = 5.30; out_spec.body_height_mm = 5.30; }
        else { out_spec.body_width_mm = 6.60; out_spec.body_height_mm = 6.60; }
        return true;
    }
    if (low.find("cp_tant") != std::string::npos || low.find("tant_case") != std::string::npos ||
        low.find("case-a") != std::string::npos || low.find("case_a") != std::string::npos ||
        low.find("case-b") != std::string::npos || low.find("case_b") != std::string::npos ||
        low.find("case-c") != std::string::npos || low.find("case_c") != std::string::npos ||
        low.find("case-d") != std::string::npos || low.find("case_d") != std::string::npos)
    {
        out_spec.package_type = "cp_tant_smd";
        out_spec.pin_count    = 2;
        if (low.find("7343") != std::string::npos || low.find("cased") != std::string::npos || low.find("case-d") != std::string::npos || low.find("case_d") != std::string::npos)
        {
            out_spec.body_width_mm = 7.30; out_spec.body_height_mm = 4.30;
        }
        else if (low.find("6032") != std::string::npos || low.find("casec") != std::string::npos || low.find("case-c") != std::string::npos || low.find("case_c") != std::string::npos)
        {
            out_spec.body_width_mm = 6.00; out_spec.body_height_mm = 3.20;
        }
        else if (low.find("3528") != std::string::npos || low.find("caseb") != std::string::npos || low.find("case-b") != std::string::npos || low.find("case_b") != std::string::npos)
        {
            out_spec.body_width_mm = 3.50; out_spec.body_height_mm = 2.80;
        }
        else
        {
            out_spec.body_width_mm = 3.20; out_spec.body_height_mm = 1.60;
        }
        return true;
    }
    if (low.find("jumper") != std::string::npos || low.rfind("jmp_", 0) == 0 ||
        low.rfind("jmp-", 0) == 0 || low.rfind("r_jmp", 0) == 0)
    {
        out_spec.pin_count = 2;
        if (low.find("0402_0603") != std::string::npos || low.find("0402/0603") != std::string::npos)
            out_spec.package_type = "jumper_0402_0603";
        else if (low.find("0603_0805") != std::string::npos || low.find("0603/0805") != std::string::npos)
            out_spec.package_type = "jumper_0603_0805";
        else if (low.find("0805_1206") != std::string::npos || low.find("0805/1206") != std::string::npos)
            out_spec.package_type = "jumper_0805_1206";
        else if (low.find("0201") != std::string::npos)
            out_spec.package_type = "jumper_0201";
        else if (low.find("0402") != std::string::npos)
            out_spec.package_type = "jumper_0402";
        else if (low.find("0805") != std::string::npos)
            out_spec.package_type = "jumper_0805";
        else if (low.find("1206") != std::string::npos)
            out_spec.package_type = "jumper_1206";
        else
            out_spec.package_type = "jumper_0603";
        return true;
    }
    if (low.find("1210") != std::string::npos)
    {
        out_spec.package_type = "chip_1210";
        return true;
    }
    if (low.find("0201") != std::string::npos)
    {
        out_spec.package_type = "chip_0201";
        return true;
    }
    if (low.find("0402") != std::string::npos)
    {
        out_spec.package_type = "chip_0402";
        return true;
    }
    if (low.find("0603") != std::string::npos)
    {
        out_spec.package_type = "chip_0603";
        return true;
    }
    if (low.find("0805") != std::string::npos)
    {
        out_spec.package_type = "chip_0805";
        return true;
    }
    if (low.find("1206") != std::string::npos)
    {
        out_spec.package_type = "chip_1206";
        return true;
    }
    if (low == "d_sma" || low == "sma" || low.find("do-214ac") != std::string::npos)
    {
        out_spec.package_type = "d_sma";
        out_spec.pin_count    = 2;
        return true;
    }
    if (low.find("sod323") != std::string::npos || low.find("sod-323") != std::string::npos)
    {
        out_spec.package_type = "sod323";
        out_spec.pin_count    = 2;
        return true;
    }
    if (low.find("sod123") != std::string::npos || low.find("sod-123") != std::string::npos)
    {
        out_spec.package_type = "sod123";
        return true;
    }
    if (low.find("to-263") != std::string::npos || low.find("to263") != std::string::npos || low.find("d2pak") != std::string::npos)
    {
        out_spec.package_type = "to263_5";
        out_spec.pin_count    = 5;
        return true;
    }
    if (low.find("to-252") != std::string::npos || low.find("to252") != std::string::npos || low.find("dpak") != std::string::npos)
    {
        out_spec.package_type = "to252";
        out_spec.pin_count    = 3;
        return true;
    }
    if (low.find("sot-223") != std::string::npos || low.find("sot223") != std::string::npos)
    {
        out_spec.package_type = "sot223_3";
        out_spec.pin_count    = (low.find("-4") != std::string::npos) ? 4 : 3;
        return true;
    }
    if (low.find("sot-23-6") != std::string::npos || low.find("sot23-6") != std::string::npos)
    {
        out_spec.package_type = "sot23_6";
        out_spec.pin_count    = 6;
        return true;
    }
    if (low.find("sot-23-5") != std::string::npos || low.find("sot23-5") != std::string::npos)
    {
        out_spec.package_type = "sot23_5";
        out_spec.pin_count    = 5;
        return true;
    }
    if (low.find("sot-23") != std::string::npos || low.find("sot23") != std::string::npos)
    {
        out_spec.package_type = "sot23_3";
        out_spec.pin_count    = 3;
        return true;
    }
    if (low.find("usb_c") != std::string::npos)
    {
        out_spec.package_type = "usb_c_power";
        out_spec.pin_count    = 4;
        return true;
    }
    if (low.find("pinheader_1x") != std::string::npos || low.rfind("hdr_1x", 0) == 0)
    {
        out_spec.package_type = "pin_header_1xN";
        int n = 4;
        const std::size_t pos = low.find("1x");
        if (pos != std::string::npos && pos + 4 <= low.size())
        {
            TryParseTrailingInt(std::string_view(low).substr(pos + 2, 2), n);
        }
        out_spec.pin_count = std::clamp(n, 2, 16);
        return true;
    }
    if (low.find("mountinghole") != std::string::npos || low.find("mounting_hole") != std::string::npos || low.rfind("mh_", 0) == 0)
    {
        out_spec.package_type  = "mounting_hole";
        out_spec.is_board_only = true;
        out_spec.pin_count     = (low.find("_pad") != std::string::npos || (low.find("_pth") != std::string::npos && low.find("npth") == std::string::npos)) ? 1 : 0;
        out_spec.plated        = (out_spec.pin_count == 1);
        if (low.find("3.2") != std::string::npos) out_spec.drill_mm = 3.2;
        else if (low.find("2.2") != std::string::npos) out_spec.drill_mm = 2.2;
        else out_spec.drill_mm = 2.7;
        return true;
    }
    if (low.find("bga") != std::string::npos || low.find("wlcsp") != std::string::npos ||
        low.find("csp-") != std::string::npos || low.find("csp_") != std::string::npos)
    {
        const bool isWlcsp = (low.find("wlcsp") != std::string::npos ||
                              low.find("csp-") != std::string::npos ||
                              low.find("csp_") != std::string::npos);
        out_spec.package_type = isWlcsp ? "wlcsp" : "bga";
        out_spec.pin_count    = isWlcsp ? 16 : 64;

        const std::string_view tag = isWlcsp
                                         ? (low.find("wlcsp") != std::string::npos ? std::string_view("wlcsp") : std::string_view("csp"))
                                         : std::string_view("bga");
        const std::size_t p = low.find(tag);
        if (p != std::string::npos)
        {
            std::size_t s = p + tag.size();
            if (s < low.size() && (low[s] == '-' || low[s] == '_')) ++s;
            std::size_t end = s;
            while (end < low.size() && std::isdigit(static_cast<unsigned char>(low[end]))) ++end;
            int n = 0;
            if (end > s && TryParseTrailingInt(std::string_view(low).substr(s, end - s), n) && n >= 4)
            {
                out_spec.pin_count = std::clamp(n, 4, 1024);
            }
        }
        double parsedPitch = 0.0;
        if (TryExtractPitchMm(low, parsedPitch))
        {
            out_spec.pitch_mm = parsedPitch;
        }
        else
        {
            out_spec.pitch_mm = isWlcsp ? 0.40 : (out_spec.pin_count >= 100 ? 0.80 : 0.50);
        }
        double bw = 0.0, bh = 0.0;
        if (TryExtractBodyWxH(low, bw, bh))
        {
            out_spec.body_width_mm  = bw;
            out_spec.body_height_mm = bh;
        }
        return true;
    }
    if (low.find("lqfp") != std::string::npos || low.find("tqfp") != std::string::npos)
    {
        out_spec.package_type = "lqfp";
        int n = 48;
        const std::size_t qPos = low.find("qfp");
        if (qPos != std::string::npos)
        {
            std::size_t s = qPos + 3;
            if (s < low.size() && (low[s] == '-' || low[s] == '_')) ++s;
            std::size_t e = s;
            while (e < low.size() && std::isdigit(static_cast<unsigned char>(low[e]))) ++e;
            if (e > s) TryParseTrailingInt(std::string_view(low).substr(s, e - s), n);
        }
        out_spec.pin_count = std::clamp(n, 32, 144);
        out_spec.pitch_mm  = (out_spec.pin_count >= 48) ? 0.50 : 0.80;
        return true;
    }
    if (low.find("tssop") != std::string::npos || low.find("soic") != std::string::npos ||
        low.find("msop") != std::string::npos || low.find("dfn") != std::string::npos ||
        low.find("qfn") != std::string::npos)
    {
        out_spec.package_type =
            low.find("qfn") != std::string::npos ? "qfn" :
            low.find("dfn") != std::string::npos ? "dfn" :
            low.find("msop") != std::string::npos ? "msop" :
            low.find("tssop") != std::string::npos ? "tssop" : "soic";
        const std::string key = out_spec.package_type;
        int n = 8;
        const std::size_t kPos = low.find(key);
        if (kPos != std::string::npos)
        {
            std::size_t s = kPos + key.size();
            if (s < low.size() && (low[s] == '-' || low[s] == '_')) ++s;
            std::size_t e = s;
            while (e < low.size() && std::isdigit(static_cast<unsigned char>(low[e]))) ++e;
            if (e > s) TryParseTrailingInt(std::string_view(low).substr(s, e - s), n);
        }
        out_spec.pin_count = std::clamp(n, 4, 64);
        if (out_spec.package_type == "qfn")
        {
            double parsedPitch = 0.0;
            if (TryExtractPitchMm(low, parsedPitch)) out_spec.pitch_mm = parsedPitch;
            else if (out_spec.pin_count >= 56) out_spec.pitch_mm = 0.40;
            double bw = 0.0, bh = 0.0;
            if (TryExtractBodyWxH(low, bw, bh))
            {
                out_spec.body_width_mm  = bw;
                out_spec.body_height_mm = bh;
            }
        }
        if (low.find("_ep") != std::string::npos)
        {
            out_spec.exposed_pad_number = std::to_string(out_spec.pin_count + 1);
            out_spec.exposed_pad_w_mm   = (out_spec.pin_count >= 32) ? 3.4 : ((out_spec.pin_count >= 24) ? 2.6 : 1.7);
            out_spec.exposed_pad_h_mm   = out_spec.exposed_pad_w_mm;
        }
        return true;
    }
    return false;
}

std::string FormatVrmlFloat(double aVal)
{
    std::ostringstream oss;
    oss.setf(std::ios::fixed);
    oss.precision(4);
    oss << aVal;
    std::string s = oss.str();
    if (s == "-0.0000")
    {
        return "0";
    }
    while (s.size() > 1 && s.back() == '0' && s.find('.') != std::string::npos)
    {
        s.pop_back();
    }
    if (!s.empty() && s.back() == '.')
    {
        s.pop_back();
    }
    return s;
}

void EmitVrmlBox(std::ostringstream& ss,
                 double              xMm,
                 double              yMm,
                 double              zCenterMm,
                 double              sxMm,
                 double              syMm,
                 double              szMm,
                 double              r,
                 double              g,
                 double              b,
                 double              spec = 0.25,
                 double              shin = 0.35,
                 double              transp = 0.0)
{
    constexpr double kInvVrmlScale = 1.0 / 2.54;
    ss << "Transform {\n"
       << "  translation " << FormatVrmlFloat(xMm * kInvVrmlScale) << " "
       << FormatVrmlFloat(-yMm * kInvVrmlScale) << " "
       << FormatVrmlFloat(zCenterMm * kInvVrmlScale) << "\n"
       << "  children [\n"
       << "    Shape {\n"
       << "      appearance Appearance {\n"
       << "        material Material {\n"
       << "          diffuseColor " << FormatVrmlFloat(r) << " " << FormatVrmlFloat(g) << " " << FormatVrmlFloat(b) << "\n"
       << "          specularColor " << FormatVrmlFloat(spec) << " " << FormatVrmlFloat(spec) << " " << FormatVrmlFloat(spec) << "\n"
       << "          shininess " << FormatVrmlFloat(shin) << "\n";
    if (transp > 0.01)
    {
        ss << "          transparency " << FormatVrmlFloat(transp) << "\n";
    }
    ss << "          ambientIntensity 0.25\n"
       << "        }\n"
       << "      }\n"
       << "      geometry Box { size "
       << FormatVrmlFloat(std::max(0.05, sxMm) * kInvVrmlScale) << " "
       << FormatVrmlFloat(std::max(0.05, syMm) * kInvVrmlScale) << " "
       << FormatVrmlFloat(std::max(0.05, szMm) * kInvVrmlScale) << " }\n"
       << "    }\n"
       << "  ]\n"
       << "}\n";
}

std::string SynthesizeFootprintVrml2Model(const SynthFootprintSpec&         raw_spec,
                                         const std::string&                fp_name,
                                         const std::string&                pkg,
                                         const std::vector<SynthFootprintPadInfo>& pads,
                                         double                            fab_w,
                                         double                            fab_h,
                                         bool                              is_board_only)
{
    if (is_board_only || pads.empty())
    {
        return {};
    }

    std::ostringstream wrl;
    wrl << "#VRML V2.0 utf8\n"
        << "# Lixteen EDA Procedural 3D Model: " << fp_name << "\n";

    const std::string lowName = ToLowerAscii(fp_name);
    using namespace lixteen::library::stock;
    if (pkg == "cp_elec_smd" || pkg == "cp_elec_63x54" || pkg == "cb_elec_smd")
    {
        // Stock SMD cans use diameter x height, not the square land pattern
        // or its courtyard. The VRML2 reader ignores Cylinder primitives.
        struct CanSize { const char* code; double diameter; double height; };
        const bool bipolar = pkg == "cb_elec_smd";
        constexpr CanSize sizes[] = {{"4x5.4", 4, 5.4}, {"4x5.8", 4, 5.8}, {"5x5.4", 5, 5.4}, {"6.3x5.4", 6.3, 5.4},
                                     {"6.3x7.7", 6.3, 7.7}, {"8x10.5", 8, 10.5}, {"10x10.5", 10, 10.5}};
        for (const auto& can : sizes)
        {
            if (lowName != std::string(bipolar ? "cb_elec_" : "cp_elec_") + can.code) continue;
            if (bipolar)
                wrl << "# Nominal bipolar can. No polarity stripe.\n";
            else
                wrl << "# Nominal envelope only. Pad 1 (+) left, stripe towards pad 2 (-).\n";
            for (const auto& pad : pads)
                EmitVrmlBox(wrl, pad.x_mm, pad.y_mm, 0.08, pad.width_mm * 0.85,
                            pad.height_mm * 0.65, 0.16, 0.82, 0.83, 0.85);
            const double side = can.diameter + 0.3;
            EmitVrmlBox(wrl, 0, 0, 0.30, side, side, 0.40, 0.14, 0.15, 0.17);
            constexpr int n = 40;
            const double radius = can.diameter / 2.0;
            // EmitVrmlBox enforces a minimum thickness of 0.05 mm.
            const double top = bipolar ? can.height : can.height - 0.06;
            wrl << "Shape {\n appearance Appearance { material Material { diffuseColor 0.79 0.8 0.82 } }\n"
                   " geometry IndexedFaceSet { coord Coordinate { point [\n";
            for (double z : {0.50, top})
            {
                for (int i = 0; i < n; ++i)
                {
                    const double angle = i * 6.283185307179586 / n;
                    wrl << FormatVrmlFloat(radius * std::cos(angle) / 2.54) << " "
                        << FormatVrmlFloat(radius * std::sin(angle) / 2.54) << " "
                        << FormatVrmlFloat(z / 2.54) << ",\n";
                }
            }
            wrl << "] } coordIndex [\n";
            for (int i = 0; i < n; ++i)
            {
                const int next = (i + 1) % n;
                wrl << i << "," << next << "," << n + next << "," << n + i << ",-1,\n";
            }
            for (int i = n - 1; i >= 0; --i) wrl << i << ",";
            wrl << "-1,\n";
            for (int i = n; i < 2 * n; ++i) wrl << i << ",";
            wrl << "-1 ] }\n}\n";
            if (bipolar) return wrl.str();
            const double markZ = can.height - 0.04;
            EmitVrmlBox(wrl, radius * 0.65, 0, markZ, radius * 0.30, radius * 1.18, 0.05, 0.1, 0.1, 0.1);
            EmitVrmlBox(wrl, radius * 0.65, 0, markZ + 0.015, radius * 0.19, 0.09, 0.05, 0.96, 0.96, 0.96);
            return wrl.str();
        }
    }
    if (pkg == "crystal_3225" || pkg == "sw_smd_2p" ||
        pkg == "chip_0201" || pkg == "chip_0402" || pkg == "chip_0603" ||
        pkg == "chip_0805" || pkg == "chip_1206" || pkg == "chip_1210" ||
        pkg.rfind("jumper_", 0) == 0 ||
        pkg == "sod123" || pkg == "d_sma")
    {
        double bodyH = 0.55;
        double capW  = std::max(0.28, fab_w * 0.22);
        double bodyR = 0.16, bodyG = 0.17, bodyB = 0.20;
        double transp = 0.0;

        if (pkg == "chip_0201" || pkg == "jumper_0201") { bodyH = 0.30; }
        else if (pkg == "chip_0402" || pkg == "jumper_0402") { bodyH = 0.40; }
        else if (pkg == "chip_0603" || pkg == "jumper_0603" || pkg == "jumper_0402_0603") { bodyH = 0.55; }
        else if (pkg == "chip_0805" || pkg == "jumper_0805" || pkg == "jumper_0603_0805") { bodyH = 0.85; }
        else if (pkg == "chip_1206" || pkg == "jumper_1206" || pkg == "jumper_0805_1206") { bodyH = 1.05; }
        else if (pkg == "chip_1210") { bodyH = 1.35; }
        else if (pkg == "crystal_3225") { bodyH = 0.75; }
        else if (pkg == "d_sma" || pkg == "sod123") { bodyH = 1.35; }

        if (lowName.rfind("c_", 0) == 0 || lowName.find("cap") != std::string::npos)
        {
            bodyR = 0.78; bodyG = 0.56; bodyB = 0.32;
        }
        else if (lowName.rfind("l_", 0) == 0 || lowName.find("ind") != std::string::npos)
        {
            bodyR = 0.22; bodyG = 0.23; bodyB = 0.26;
        }
        else if (lowName.find("led") != std::string::npos)
        {
            // White SMD carrier + luminous emerald-green optical lens dome
            EmitVrmlBox(wrl, 0.0, 0.0, 0.22, fab_w * 0.94, fab_h * 0.96, 0.44, 0.88, 0.89, 0.91, 0.35, 0.3);
            EmitVrmlBox(wrl, 0.0, 0.0, 0.62, fab_w * 0.64, fab_h * 0.74, 0.46, 0.14, 0.82, 0.44, 0.80, 0.75, 0.22);
            for (const auto& p : pads)
            {
                EmitVrmlBox(wrl, p.x_mm * 0.86, p.y_mm, 0.16, capW, fab_h * 0.90, 0.32, 0.82, 0.84, 0.86, 0.85, 0.75);
            }
            return wrl.str();
        }
        else if (pkg == "crystal_3225")
        {
            EmitVrmlBox(wrl, 0.0, 0.0, 0.22, fab_w, fab_h, 0.44, 0.18, 0.19, 0.22, 0.2, 0.2);
            EmitVrmlBox(wrl, 0.0, 0.0, 0.58, fab_w * 0.90, fab_h * 0.88, 0.32, 0.78, 0.80, 0.83, 0.90, 0.80);
            return wrl.str();
        }
        else
        {
            // Matte charcoal resistor / diode package + sleek top laser stripe
            bodyR = 0.14; bodyG = 0.15; bodyB = 0.18;
        }

        const bool ceramic = lowName == "c_0603" || lowName == "c_0603_hd";
        if (ceramic)
            bodyH = ceramic0603;
        const double spanW = std::max(0.4, fab_w * 0.62);
        EmitVrmlBox(wrl, 0.0, 0.0, bodyH * 0.5, spanW, fab_h, bodyH, bodyR, bodyG, bodyB, 0.25, 0.35, transp);
        for (const auto& p : pads)
        {
            EmitVrmlBox(wrl, (p.x_mm > 0 ? fab_w * 0.39 : -fab_w * 0.39), p.y_mm, bodyH * 0.5,
                        capW, fab_h * 1.02, ceramic ? bodyH : bodyH * 1.04, 0.82, 0.84, 0.87, 0.85, 0.75);
        }
        return wrl.str();
    }

    if (pkg == "usb_c_power")
    {
        // Horizontal brushed stainless-steel USB-C receptacle shell + dark recessed port opening + rear leads
        EmitVrmlBox(wrl, 0.0, 0.0, usbShell * 0.5, fab_w, fab_h, usbShell, 0.78, 0.80, 0.84, 0.90, 0.82);
        EmitVrmlBox(wrl, 0.0, fab_h * 0.48, 1.58, fab_w * 0.86, 0.35, 2.40, 0.08, 0.09, 0.11, 0.10, 0.15);
        for (const auto& p : pads)
        {
            if (p.pad_type == "smd")
            {
                EmitVrmlBox(wrl, p.x_mm, p.y_mm, 0.18, p.width_mm * 0.85, p.height_mm * 0.75, 0.36, 0.84, 0.86, 0.88, 0.85, 0.78);
            }
        }
        return wrl.str();
    }

    if (pkg == "pin_header_1xn" || pkg == "pinheader")
    {
        const double pitch = raw_spec.pitch_mm > 0.1 ? raw_spec.pitch_mm : 2.54;
        const int    n     = static_cast<int>(pads.size());
        const double bodyLen = std::max(fab_h, static_cast<double>(std::max(1, n)) * pitch);
        EmitVrmlBox(wrl, 0.0, 0.0, headerBase * 0.5, 2.54, bodyLen, headerBase, 0.13, 0.14, 0.16, 0.22, 0.25);
        for (const auto& p : pads)
        {
            // Gold square header pin extending both above housing and through PCB
            EmitVrmlBox(wrl, p.x_mm, p.y_mm, (postTop + postBottom) * 0.5, postWidth,
                        postWidth, postTop - postBottom, 0.88, 0.71, 0.24, 0.92, 0.85);
        }
        return wrl.str();
    }

    if (pkg == "bga" || pkg == "wlcsp" || pkg == "csp")
    {
        const bool isWlcsp = (pkg == "wlcsp" || pkg == "csp");
        const double pitch = raw_spec.pitch_mm > 0.1 ? raw_spec.pitch_mm : (isWlcsp ? 0.40 : 0.50);
        const double ballH = std::clamp(pitch * 0.42, 0.14, 0.36);
        // Silver solder balls underneath package body
        for (const auto& p : pads)
        {
            const double bd = std::clamp(std::min(p.width_mm, p.height_mm) * 0.92, 0.12, 0.60);
            EmitVrmlBox(wrl, p.x_mm, p.y_mm, ballH * 0.5, bd, bd, ballH, 0.80, 0.82, 0.85, 0.88, 0.82);
        }
        if (isWlcsp)
        {
            // Dark silicon die directly on solder bumps
            EmitVrmlBox(wrl, 0.0, 0.0, ballH + 0.20, fab_w, fab_h, 0.40, 0.16, 0.18, 0.22, 0.32, 0.45);
        }
        else
        {
            // Dark green BT laminate interposer substrate + charcoal epoxy overmold cap + A1 laser dot
            const double subH = 0.26;
            const double capH = 0.68;
            EmitVrmlBox(wrl, 0.0, 0.0, ballH + subH * 0.5, fab_w, fab_h, subH, 0.08, 0.27, 0.15, 0.24, 0.30);
            EmitVrmlBox(wrl, 0.0, 0.0, ballH + subH + capH * 0.5, fab_w * 0.95, fab_h * 0.95, capH,
                        0.13, 0.14, 0.16, 0.22, 0.28);
            const double dot = std::clamp(std::min(fab_w, fab_h) * 0.09, 0.22, 0.70);
            EmitVrmlBox(wrl, -fab_w * 0.36, -fab_h * 0.36, ballH + subH + capH + 0.02, dot, dot, 0.04,
                        0.82, 0.85, 0.90, 0.40, 0.40);
        }
        return wrl.str();
    }

    // SOT-223 / SOT-23 / SOIC / QFN / LQFP molded IC epoxy package + silver leads
    double moldH = 1.45;
    double zLift = 0.12;
    if (pkg.rfind("sot23", 0) == 0 || pkg.rfind("sot-23", 0) == 0)
    {
        moldH = 1.00;
        zLift = 0.08;
    }
    else if (pkg == "qfn")
    {
        moldH = 0.85;
        zLift = 0.02;
    }
    else if (pkg.rfind("sot223", 0) == 0 || pkg.rfind("sot-223", 0) == 0)
    {
        moldH = 1.60;
        zLift = 0.12;
    }

    EmitVrmlBox(wrl, 0.0, 0.0, zLift + moldH * 0.5, fab_w, fab_h, moldH, 0.14, 0.15, 0.17, 0.22, 0.28);
    // Subtle lighter matte top marking pad + Pin-1 index marker
    EmitVrmlBox(wrl, 0.0, 0.0, zLift + moldH + 0.02, fab_w * 0.72, fab_h * 0.62, 0.04, 0.24, 0.26, 0.29, 0.30, 0.35);
    if (!pads.empty())
    {
        EmitVrmlBox(wrl, -fab_w * 0.34, fab_h * 0.28, zLift + moldH + 0.03,
                    std::min(0.65, fab_w * 0.14), std::min(0.65, fab_h * 0.14), 0.05,
                    0.78, 0.82, 0.88, 0.4, 0.4);
    }

    for (const auto& p : pads)
    {
        const double leadW = std::min(p.width_mm * 0.72, fab_w * 0.65);
        const double leadH = std::min(p.height_mm * 0.78, fab_h * 0.65);
        const double footL = std::max(0.28, std::min(1.55, std::max(leadW, leadH) * 0.85));
        const double lx = (std::abs(p.x_mm) > fab_w * 0.45) ? (p.x_mm * 0.86) : p.x_mm;
        const double ly = (std::abs(p.y_mm) > fab_h * 0.45) ? (p.y_mm * 0.86) : p.y_mm;
        const double bw = (std::abs(p.x_mm) > std::abs(p.y_mm)) ? footL : std::max(0.22, leadW * 0.85);
        const double bh = (std::abs(p.y_mm) >= std::abs(p.x_mm)) ? footL : std::max(0.22, leadH * 0.85);
        EmitVrmlBox(wrl, lx, ly, 0.15, bw, bh, 0.30, 0.80, 0.82, 0.85, 0.88, 0.78);
    }
    return wrl.str();
}

// The model needs the pads and courtyard of the emitted footprint. Keep the
// generated body until the WRL write succeeds, instead of building it twice.
static std::string synthesizeFootprintBody(
    const SynthFootprintSpec& raw_spec,
    std::vector<SynthFootprintPadInfo>* out_pads,
    double* out_crtyd_w_mm,
    double* out_crtyd_h_mm)
{
    if (out_pads) out_pads->clear();

    const std::string fp_name = StripLibPrefix(raw_spec.name.empty() ? "CustomFP" : raw_spec.name);
    const std::string lowFpName = ToLowerAscii(fp_name);
    const bool is_hd = raw_spec.high_density ||
                       (lowFpName.size() > 3 && (lowFpName.substr(lowFpName.size() - 3) == "_hd" ||
                                                 lowFpName.substr(lowFpName.size() - 3) == "-hd"));
    const double hdPadScale = is_hd ? 0.84 : 1.00;
    const double crtydMargin = is_hd ? 0.10 : 0.25;

    std::string pkg = ToLowerAscii(raw_spec.package_type);
    if (pkg.empty())
    {
        SynthFootprintSpec inferred;
        if (TryInferFootprintSpecFromName(fp_name, inferred))
        {
            pkg = inferred.package_type;
        }
        else
        {
            pkg = "soic";
        }
    }

    std::vector<SynthFootprintPadInfo> pads;
    bool is_tht = false;
    bool is_npth_hole = false;
    bool is_board_only = raw_spec.is_board_only || (pkg == "mounting_hole");
    double fab_w = 2.0, fab_h = 1.25;
    double crtyd_w = 3.0, crtyd_h = 1.8;

    auto pin_num = [&](int idx) -> std::string
    {
        if (idx >= 0 && static_cast<std::size_t>(idx) < raw_spec.pin_numbers.size() &&
            !raw_spec.pin_numbers[static_cast<std::size_t>(idx)].empty())
        {
            return raw_spec.pin_numbers[static_cast<std::size_t>(idx)];
        }
        return std::to_string(idx + 1);
    };

    if (pkg == "mounting_hole")
    {
        const double drill = raw_spec.drill_mm > 0.1 ? raw_spec.drill_mm : 2.7;
        const bool   plated = raw_spec.plated;
        const double pad_d  = raw_spec.pad_diameter_mm > drill
                                  ? raw_spec.pad_diameter_mm
                                  : (plated ? drill + 2.0 : drill);
        is_tht        = plated;
        is_npth_hole  = !plated;
        is_board_only = true;
        fab_w         = drill;
        fab_h         = drill;
        crtyd_w       = std::max(pad_d, drill) + 1.2;
        crtyd_h       = crtyd_w;
        pads.push_back({
            plated ? "1" : "",
            plated ? "thru_hole" : "np_thru_hole",
            "circle",
            0.0, 0.0,
            pad_d, pad_d,
            drill,
        });
    }
    else if (pkg == "testpoint")
    {
        fab_w   = 1.5;
        fab_h   = 1.5;
        crtyd_w = 2.3;
        crtyd_h = 2.3;
        pads.push_back({pin_num(0), "smd", "circle", 0.0, 0.0, 1.5, 1.5, 0.0});
    }
    else if (pkg == "power_ind")
    {
        const double bw = raw_spec.body_width_mm > 1.0 ? raw_spec.body_width_mm : 4.0;
        const double bh = raw_spec.body_height_mm > 1.0 ? raw_spec.body_height_mm : bw;
        fab_w = bw;
        fab_h = bh;
        // Datasheet-matched pads for compact molded 2016/2520/3015 and square 4020/5040/6045/1040 power inductors
        const bool isCompactMolded = (bw <= 3.2);
        const double pw = isCompactMolded ? (bw * (is_hd ? 0.30 : 0.34)) : (bw * 0.34);
        const double ph = isCompactMolded ? (bh * (is_hd ? 0.80 : 0.86)) : (bh * 0.60);
        const double px = isCompactMolded ? (bw * 0.38) : (bw * 0.38);
        crtyd_w = std::max(bw, 2.0 * px + pw) + 2.0 * crtydMargin + (isCompactMolded ? 0.16 : 0.40);
        crtyd_h = std::max(bh, ph) + 2.0 * crtydMargin;
        pads.push_back({pin_num(0), "smd", "roundrect", -px, 0.0, pw, ph, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect",  px, 0.0, pw, ph, 0.0});
    }
    else if (pkg == "to263_5")
    {
        // Standard TO-263-5 / D2PAK-5 (LM2596S-5.0: 5 bottom leads @ 1.70mm pitch, top tab = Pin 3 GND)
        fab_w = 10.16; fab_h = 8.90;
        crtyd_w = 11.80; crtyd_h = 16.20;
        for (int i = 0; i < 5; ++i)
        {
            const double px = (-2.0 + static_cast<double>(i)) * 1.70;
            pads.push_back({pin_num(i), "smd", "roundrect", px, 6.20, 1.05, 2.40, 0.0});
        }
        // Top thermal tab electrically tied to Pin 3 (GND)
        pads.push_back({pin_num(2), "smd", "roundrect", 0.00, -1.70, 10.60, 8.80, 0.0});
    }
    else if (pkg == "to252")
    {
        fab_w = 6.6; fab_h = 6.1;
        crtyd_w = 7.4; crtyd_h = 10.6;
        pads.push_back({pin_num(0), "smd", "roundrect", -2.28,  4.10, 1.50, 2.20, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect",  0.00, -1.60, 5.80, 6.20, 0.0});
        pads.push_back({pin_num(2), "smd", "roundrect",  2.28,  4.10, 1.50, 2.20, 0.0});
    }
    else if (pkg == "bga" || pkg == "wlcsp" || pkg == "csp")
    {
        const bool isWlcsp = (pkg == "wlcsp" || pkg == "csp");
        struct ExplicitBall
        {
            std::string name;
            int         row = 0;
            int         col = 0;
        };
        std::vector<ExplicitBall> explicitBalls;
        std::set<std::string>     seenBallNames;
        int maxParsedRow = -1;
        int maxParsedCol = -1;
        for (const auto& pn : raw_spec.pin_numbers)
        {
            int r = 0, c = 0;
            if (TryParseJedecBgaBallCoord(pn, r, c))
            {
                std::string upper = pn;
                for (char& ch : upper) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                if (seenBallNames.insert(upper).second)
                {
                    explicitBalls.push_back({upper, r, c});
                    maxParsedRow = std::max(maxParsedRow, r);
                    maxParsedCol = std::max(maxParsedCol, c);
                }
            }
        }

        const bool useExplicitCoords = (!explicitBalls.empty() && explicitBalls.size() >= 4);
        int rows = 0;
        int cols = 0;
        if (useExplicitCoords)
        {
            rows = std::clamp(std::max(raw_spec.bga_rows, maxParsedRow + 1), 2, 36);
            cols = std::clamp(std::max(raw_spec.bga_cols, maxParsedCol + 1), 2, 36);
        }
        else if (raw_spec.bga_rows >= 2 && raw_spec.bga_cols >= 2)
        {
            rows = std::clamp(raw_spec.bga_rows, 2, 32);
            cols = std::clamp(raw_spec.bga_cols, 2, 32);
        }
        else
        {
            const int total = std::clamp(
                raw_spec.pin_count > 0 ? raw_spec.pin_count
                                       : (raw_spec.pin_numbers.empty() ? (isWlcsp ? 16 : 64)
                                                                       : static_cast<int>(raw_spec.pin_numbers.size())),
                4, 1024);
            cols = std::clamp(static_cast<int>(std::ceil(std::sqrt(static_cast<double>(total)))), 2, 32);
            rows = std::clamp((total + cols - 1) / cols, 2, 32);
        }

        const double pitch = raw_spec.pitch_mm > 0.1
                                 ? raw_spec.pitch_mm
                                 : (isWlcsp ? 0.40 : (std::max(rows, cols) >= 10 ? 0.80 : 0.50));
        const double nominalBall = raw_spec.ball_diameter_mm > 0.08
                                       ? raw_spec.ball_diameter_mm
                                       : (pitch * (isWlcsp ? 0.58 : 0.55));
        // IPC-7351B/C Table 3-17 collapsible ball NSMD pad reduction (~20% nominal, ~24% HD)
        const double padD = std::clamp(
            raw_spec.pad_diameter_mm > 0.08 ? raw_spec.pad_diameter_mm : (nominalBall * (is_hd ? 0.76 : 0.80)),
            0.16, std::max(0.18, pitch - 0.14));

        const double spanX = static_cast<double>(cols - 1) * pitch;
        const double spanY = static_cast<double>(rows - 1) * pitch;
        const double minMargin = isWlcsp ? 0.45 : std::max(0.80, pitch * 1.40);
        fab_w   = (raw_spec.body_width_mm > spanX + padD) ? raw_spec.body_width_mm : (spanX + minMargin);
        fab_h   = (raw_spec.body_height_mm > spanY + padD) ? raw_spec.body_height_mm
                                                           : (raw_spec.body_width_mm > spanY + padD && rows == cols ? raw_spec.body_width_mm : (spanY + minMargin));
        crtyd_w = fab_w + (is_hd ? 0.40 : 1.00);
        crtyd_h = fab_h + (is_hd ? 0.40 : 1.00);

        if (useExplicitCoords)
        {
            for (const auto& b : explicitBalls)
            {
                const double px = -spanX * 0.5 + static_cast<double>(b.col) * pitch;
                const double py = -spanY * 0.5 + static_cast<double>(b.row) * pitch;
                pads.push_back({b.name, "smd", "circle", px, py, padD, padD, 0.0});
            }
        }
        else
        {
            const int ring = std::clamp(raw_spec.bga_perimeter_rows, 0, std::min(rows, cols) / 2);
            const bool useNumericOverride = (!raw_spec.pin_numbers.empty());
            const int maxPads = useNumericOverride ? static_cast<int>(raw_spec.pin_numbers.size())
                                                   : (raw_spec.pin_count > 0 && raw_spec.bga_rows == 0 && raw_spec.bga_cols == 0 && ring == 0
                                                          ? raw_spec.pin_count
                                                          : rows * cols);
            int placed = 0;
            for (int r = 0; r < rows && placed < maxPads; ++r)
            {
                const std::string rowLbl = FormatJedecBgaRowLabel(r);
                const double py = -spanY * 0.5 + static_cast<double>(r) * pitch;
                for (int c = 0; c < cols && placed < maxPads; ++c)
                {
                    if (ring > 0 && r >= ring && r < rows - ring && c >= ring && c < cols - ring)
                        continue;
                    const double px = -spanX * 0.5 + static_cast<double>(c) * pitch;
                    const std::string pnum = (useNumericOverride && static_cast<std::size_t>(placed) < raw_spec.pin_numbers.size() &&
                                              !raw_spec.pin_numbers[static_cast<std::size_t>(placed)].empty())
                                                 ? raw_spec.pin_numbers[static_cast<std::size_t>(placed)]
                                                 : (rowLbl + std::to_string(c + 1));
                    pads.push_back({pnum, "smd", "circle", px, py, padD, padD, 0.0});
                    ++placed;
                }
            }
        }
    }
    else if (pkg == "fpc" || pkg == "conn_gh")
    {
        const int n = std::clamp(raw_spec.pin_count > 0 ? raw_spec.pin_count : 10, 2, 40);
        const double pitch = raw_spec.pitch_mm > 0.1 ? raw_spec.pitch_mm : ((pkg == "fpc") ? 0.50 : 1.25);
        const double span  = static_cast<double>(n - 1) * pitch;
        fab_w = span + 3.6;
        fab_h = (pkg == "fpc") ? 5.2 : 4.5;
        crtyd_w = fab_w + 1.2;
        crtyd_h = fab_h + 1.2;
        const double pw = pitch * 0.58;
        const double ph = (pkg == "fpc") ? 1.30 : 1.65;
        for (int i = 0; i < n; ++i)
        {
            pads.push_back({std::to_string(i + 1), "smd", "roundrect", -span * 0.5 + i * pitch, -fab_h * 0.5, pw, ph, 0.0});
        }
        pads.push_back({"MP", "smd", "rect", -fab_w * 0.5, fab_h * 0.25, 1.4, 2.2, 0.0});
        pads.push_back({"MP", "smd", "rect",  fab_w * 0.5, fab_h * 0.25, 1.4, 2.2, 0.0});
    }
    else if (pkg == "mod_esp32_s3")
    {
        fab_w = 18.0; fab_h = 25.5;
        crtyd_w = 19.6; crtyd_h = 27.0;
        const double pitch = 1.27;
        // 14 left pins (1..14), 12 bottom pins (15..26), 14 right pins (27..40) + center EP (41)
        for (int i = 0; i < 14; ++i)
            pads.push_back({std::to_string(i + 1), "smd", "roundrect", -8.75, -6.20 + i * pitch, 1.50, 0.85, 0.0});
        for (int i = 0; i < 12; ++i)
            pads.push_back({std::to_string(15 + i), "smd", "roundrect", -6.985 + i * pitch, 12.50, 0.85, 1.50, 0.0});
        for (int i = 0; i < 14; ++i)
            pads.push_back({std::to_string(27 + i), "smd", "roundrect",  8.75, 10.31 - i * pitch, 1.50, 0.85, 0.0});
        pads.push_back({"41", "smd", "rect", 0.0, 2.0, 4.5, 4.5, 0.0});
    }
    else if (pkg == "sw_smd_4p")
    {
        // Standard 4-pin 5.1x5.1mm SMD tactile switch (e.g. XKB TS-1187A-B-A-B C318884)
        fab_w = 5.10; fab_h = 5.10;
        crtyd_w = 7.80; crtyd_h = 6.20;
        pads.push_back({pin_num(0), "smd", "roundrect", -2.90, -1.85, 1.30, 1.10, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect",  2.90, -1.85, 1.30, 1.10, 0.0});
        pads.push_back({pin_num(2), "smd", "roundrect", -2.90,  1.85, 1.30, 1.10, 0.0});
        pads.push_back({pin_num(3), "smd", "roundrect",  2.90,  1.85, 1.30, 1.10, 0.0});
    }
    else if (pkg == "crystal_3225" && (raw_spec.pin_count == 4 || lowFpName.find("4p") != std::string::npos))
    {
        // Standard JEDEC 4-pin SMD-3225-4P quartz crystal (X3225 / YXC SMD3225-4P: 1=X1, 2=GND, 3=X2, 4=GND)
        fab_w = 3.20; fab_h = 2.50;
        crtyd_w = 4.20; crtyd_h = 3.40;
        pads.push_back({pin_num(0), "smd", "roundrect", -1.10,  0.85, 1.20, 0.95, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect",  1.10,  0.85, 1.20, 0.95, 0.0});
        pads.push_back({pin_num(2), "smd", "roundrect",  1.10, -0.85, 1.20, 0.95, 0.0});
        pads.push_back({pin_num(3), "smd", "roundrect", -1.10, -0.85, 1.20, 0.95, 0.0});
    }
    else if (pkg == "cp_elec_smd" || pkg == "cp_elec_63x54" || pkg == "cb_elec_smd")
    {
        // Parameterized JEDEC/Panasonic/JIERR/ROQANG SMD Aluminum Electrolytic (D4, D5, D6.3, D8, D10; Pin 1 = + left)
        const double base = raw_spec.body_width_mm > 3.5 ? raw_spec.body_width_mm : 6.60;
        fab_w = base;
        fab_h = base;
        double padX = 2.50, padW = 2.60, padH = 1.60;
        if (base <= 4.6)       { padX = 1.70; padW = 2.20; padH = 1.40; }  // Ø4.0 (4.3x4.3)
        else if (base <= 5.6)  { padX = 1.90; padW = 2.40; padH = 1.50; }  // Ø5.0 (5.3x5.3)
        else if (base <= 7.0)  { padX = 2.50; padW = 2.60; padH = 1.60; }  // Ø6.3 (6.6x6.6)
        else if (base <= 8.8)  { padX = 3.30; padW = 3.50; padH = 1.90; }  // Ø8.0 (8.3x8.3)
        else                   { padX = 4.20; padW = 4.00; padH = 2.10; }  // Ø10.0 (10.3x10.3)
        crtyd_w = std::max(base, 2.0 * padX + padW) + 1.20;
        crtyd_h = base + 0.80;
        pads.push_back({pin_num(0), "smd", "roundrect", -padX, 0.0, padW, padH, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect",  padX, 0.0, padW, padH, 0.0});
    }
    else if (pkg == "cp_tant_smd" || pkg == "cp_tant_a")
    {
        // Parameterized EIA SMD Tantalum Capacitor: Case A (3216), B (3528), C (6032), D (7343) (Pin 1 = + anode left)
        fab_w = raw_spec.body_width_mm > 2.5 ? raw_spec.body_width_mm : 3.20;
        fab_h = raw_spec.body_height_mm > 1.2 ? raw_spec.body_height_mm : 1.60;
        double pitch = 2.90, pw = 1.10, ph = 1.30;
        if (fab_w >= 6.8)       { pitch = is_hd ? 6.00 : 6.20; pw = is_hd ? 1.65 : 1.80; ph = is_hd ? 2.40 : 2.60; }  // Case D (7343)
        else if (fab_w >= 5.2)  { pitch = is_hd ? 4.80 : 5.00; pw = is_hd ? 1.55 : 1.70; ph = is_hd ? 2.20 : 2.40; }  // Case C (6032)
        else if (fab_h >= 2.3)  { pitch = is_hd ? 2.85 : 3.00; pw = is_hd ? 1.05 : 1.15; ph = is_hd ? 2.15 : 2.30; }  // Case B (3528)
        else                    { pitch = is_hd ? 2.70 : 2.90; pw = is_hd ? 0.95 : 1.10; ph = is_hd ? 1.15 : 1.30; }  // Case A (3216)
        crtyd_w = std::max(fab_w, pitch + pw) + 2.0 * crtydMargin + 0.60;
        crtyd_h = std::max(fab_h, ph) + 2.0 * crtydMargin + 0.30;
        pads.push_back({pin_num(0), "smd", "roundrect", -pitch * 0.5, 0.0, pw, ph, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect",  pitch * 0.5, 0.0, pw, ph, 0.0});
    }
    else if (pkg == "crystal_3225" || pkg == "sw_smd_2p" ||
             pkg.rfind("jumper_", 0) == 0 ||
             pkg == "chip_0201" || pkg == "chip_0402" || pkg == "chip_0603" || pkg == "chip_0805" || pkg == "chip_1206" || pkg == "chip_1210" ||
             pkg == "sod123" || pkg == "sod323" || pkg == "d_sma")
    {
        double pitch = 1.65, pw = 0.80, ph = 0.95;
        if (pkg == "crystal_3225") { pitch = 2.20; pw = 1.20; ph = 1.80; fab_w = 3.2; fab_h = 2.5; crtyd_w = 3.9; crtyd_h = 3.0; }
        else if (pkg == "sw_smd_2p") { pitch = 4.00; pw = 1.20; ph = 1.60; fab_w = 3.5; fab_h = 2.6; crtyd_w = 5.6; crtyd_h = 3.4; }
        // Close-gap 0R / solder-bridge jumper footprints (inner gap 0.14-0.24mm: easy 1-touch solder bridge + real 0R SMT compatible!)
        else if (pkg == "jumper_0201")      { pitch = 0.50; pw = 0.36; ph = 0.36; fab_w = 0.60; fab_h = 0.30; }
        else if (pkg == "jumper_0402")      { pitch = 0.86; pw = 0.68; ph = 0.62; fab_w = 1.00; fab_h = 0.50; }
        else if (pkg == "jumper_0603")      { pitch = 1.24; pw = 1.04; ph = 0.95; fab_w = 1.60; fab_h = 0.80; }
        else if (pkg == "jumper_0805")      { pitch = 1.56; pw = 1.34; ph = 1.40; fab_w = 2.00; fab_h = 1.25; }
        else if (pkg == "jumper_1206")      { pitch = 2.16; pw = 1.92; ph = 1.75; fab_w = 3.20; fab_h = 1.60; }
        else if (pkg == "jumper_0402_0603") { pitch = 1.24; pw = 1.06; ph = 0.90; fab_w = 1.60; fab_h = 0.80; }
        else if (pkg == "jumper_0603_0805") { pitch = 1.54; pw = 1.34; ph = 1.30; fab_w = 2.00; fab_h = 1.25; }
        else if (pkg == "jumper_0805_1206") { pitch = 2.16; pw = 1.94; ph = 1.65; fab_w = 3.20; fab_h = 1.60; }
        else if (pkg == "chip_0201") { pitch = is_hd ? 0.52 : 0.56; pw = is_hd ? 0.26 : 0.32; ph = is_hd ? 0.28 : 0.32; fab_w = 0.6; fab_h = 0.3; }
        else if (pkg == "chip_0402") { pitch = is_hd ? 0.92 : 1.00; pw = is_hd ? 0.46 : 0.56; ph = is_hd ? 0.52 : 0.62; fab_w = 1.0; fab_h = 0.5; }
        else if (pkg == "chip_0603") { pitch = is_hd ? 1.50 : 1.65; pw = is_hd ? 0.68 : 0.80; ph = is_hd ? 0.82 : 0.95; fab_w = 1.6; fab_h = 0.8; }
        else if (pkg == "chip_0805") { pitch = is_hd ? 1.85 : 2.00; pw = is_hd ? 0.85 : 1.00; ph = is_hd ? 1.15 : 1.30; fab_w = 2.0; fab_h = 1.25; }
        else if (pkg == "chip_1206") { pitch = is_hd ? 2.80 : 2.95; pw = is_hd ? 0.95 : 1.15; ph = is_hd ? 1.55 : 1.75; fab_w = 3.2; fab_h = 1.6; }
        else if (pkg == "chip_1210") { pitch = is_hd ? 2.80 : 2.95; pw = is_hd ? 0.95 : 1.15; ph = is_hd ? 2.35 : 2.60; fab_w = 3.2; fab_h = 2.5; }
        else if (pkg == "d_sma") { pitch = 4.00; pw = 1.50; ph = 1.70; fab_w = 4.3; fab_h = 2.6; }
        else if (pkg == "sod323") { pitch = is_hd ? 2.05 : 2.15; pw = is_hd ? 0.65 : 0.80; ph = is_hd ? 0.60 : 0.70; fab_w = 1.7; fab_h = 1.25; }
        else { pitch = is_hd ? 3.15 : 3.30; pw = is_hd ? 1.00 : 1.20; ph = is_hd ? 1.00 : 1.20; fab_w = 2.7; fab_h = 1.6; }

        if (pkg != "crystal_3225" && pkg != "sw_smd_2p")
        {
            crtyd_w = std::max(fab_w, pitch + pw) + 2.0 * crtydMargin;
            crtyd_h = std::max(fab_h, ph) + 2.0 * crtydMargin;
        }

        pads.push_back({pin_num(0), "smd", "roundrect", -pitch * 0.5, 0.0, pw, ph, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect",  pitch * 0.5, 0.0, pw, ph, 0.0});
    }
    else if (pkg == "sot223_3" || pkg == "sot-223-3" || pkg == "sot-223")
    {
        // Standard SOT-223-3 / SOT-223-4 layout (3 bottom leads @ 2.3mm pitch, top tab = pad 2 or 4)
        fab_w = 6.5; fab_h = 3.5;
        crtyd_w = 7.6; crtyd_h = 7.6;
        pads.push_back({pin_num(0), "smd", "roundrect", -2.3,  3.15, 1.0, 2.0, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect",  0.0,  3.15, 1.0, 2.0, 0.0});
        pads.push_back({pin_num(2), "smd", "roundrect",  2.3,  3.15, 1.0, 2.0, 0.0});
        const std::string tab_num = (raw_spec.pin_count >= 4) ? pin_num(3) : pin_num(1);
        pads.push_back({tab_num, "smd", "roundrect", 0.0, -3.15, 3.8, 2.0, 0.0});
    }
    else if (pkg == "sot23_3" || pkg == "sot-23" || pkg == "sot-23-3")
    {
        fab_w = 1.3; fab_h = 2.9; crtyd_w = 3.7; crtyd_h = 3.4;
        pads.push_back({pin_num(0), "smd", "roundrect", -1.1, -0.95, 1.1, 0.6, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect", -1.1,  0.95, 1.1, 0.6, 0.0});
        pads.push_back({pin_num(2), "smd", "roundrect",  1.1,  0.0,  1.1, 0.6, 0.0});
    }
    else if (pkg == "sot23_5" || pkg == "sot-23-5" || pkg == "sot23_6" || pkg == "sot-23-6")
    {
        const int n = (pkg.find('6') != std::string::npos || raw_spec.pin_count == 6) ? 6 : 5;
        fab_w = 1.6; fab_h = 2.9; crtyd_w = 4.0; crtyd_h = 3.4;
        pads.push_back({pin_num(0), "smd", "roundrect", -1.2, -0.95, 1.1, 0.6, 0.0});
        pads.push_back({pin_num(1), "smd", "roundrect", -1.2,  0.0,  1.1, 0.6, 0.0});
        pads.push_back({pin_num(2), "smd", "roundrect", -1.2,  0.95, 1.1, 0.6, 0.0});
        pads.push_back({pin_num(3), "smd", "roundrect",  1.2,  0.95, 1.1, 0.6, 0.0});
        if (n == 6)
        {
            pads.push_back({pin_num(4), "smd", "roundrect", 1.2,  0.0,  1.1, 0.6, 0.0});
            pads.push_back({pin_num(5), "smd", "roundrect", 1.2, -0.95, 1.1, 0.6, 0.0});
        }
        else
        {
            pads.push_back({pin_num(4), "smd", "roundrect", 1.2, -0.95, 1.1, 0.6, 0.0});
        }
    }
    else if (pkg == "usb_c_power")
    {
        // Real horizontal SMD USB Type-C 6-pin/4-net power-only receptacle (JLC/HRO TYPE-C-6P class):
        // 8.94 x 7.30 mm shell, 4 rear SMD signal/power pads + 4 plated shield mounting legs.
        is_tht  = false;
        fab_w   = 8.94;
        fab_h   = 7.30;
        crtyd_w = 10.6;
        crtyd_h = 8.8;

        const int    n     = std::clamp(raw_spec.pin_count > 0 ? raw_spec.pin_count : 4, 4, 16);
        const double pitch = (n <= 6) ? 1.25 : 0.50;
        const double span  = static_cast<double>(n - 1) * pitch;
        const double pw    = (n <= 6) ? 0.65 : 0.30;
        const double ph    = 1.45;
        for (int i = 0; i < n; ++i)
        {
            const double px = -span * 0.5 + static_cast<double>(i) * pitch;
            pads.push_back({std::to_string(i + 1), "smd", "roundrect", px, -3.15, pw, ph, 0.0});
        }
        // 4 plated shield retention legs (SH)
        pads.push_back({"SH", "thru_hole", "oval", -4.32, -2.05, 1.30, 2.10, 0.70});
        pads.push_back({"SH", "thru_hole", "oval",  4.32, -2.05, 1.30, 2.10, 0.70});
        pads.push_back({"SH", "thru_hole", "oval", -4.32,  1.65, 1.30, 2.10, 0.70});
        pads.push_back({"SH", "thru_hole", "oval",  4.32,  1.65, 1.30, 2.10, 0.70});
    }
    else if (pkg == "pin_header_1xn" || pkg == "pinheader")
    {
        is_tht = true;
        const int n = std::clamp(raw_spec.pin_count > 0 ? raw_spec.pin_count : 4, 2, 16);
        const double pitch = raw_spec.pitch_mm > 0.1 ? raw_spec.pitch_mm : 2.54;
        const double drill = raw_spec.drill_mm > 0.1 ? raw_spec.drill_mm : 1.0;
        const double psize = 1.7;
        fab_w = 2.54;
        fab_h = static_cast<double>(n) * pitch;
        crtyd_w = 3.6;
        crtyd_h = fab_h + 1.0;

        for (int i = 0; i < n; ++i)
        {
            const double py = static_cast<double>(i) * pitch - (static_cast<double>(n - 1) * pitch * 0.5);
            pads.push_back({pin_num(i), "thru_hole", (i == 0) ? "rect" : "oval", 0.0, py, psize, psize, drill});
        }
    }
    else if (pkg == "lqfp")
    {
        const int    n        = std::max(32, ((raw_spec.pin_count > 0 ? raw_spec.pin_count : 48) + 3) / 4 * 4);
        const int    per_side = n / 4;
        const double pitch    = raw_spec.pitch_mm > 0.1 ? raw_spec.pitch_mm : (n >= 48 ? 0.50 : 0.80);
        const double span     = static_cast<double>(per_side - 1) * pitch;
        const double body     = std::max(7.0, span + 1.5);
        const double edge     = body * 0.5 + 0.95;
        const double pwidth   = (pitch <= 0.55) ? 0.30 : 0.45;
        fab_w   = body;
        fab_h   = body;
        crtyd_w = edge * 2.0 + 1.9;
        crtyd_h = crtyd_w;

        // JEDEC strict numerical CCW pad numbering 1..N (never scrambled by schematic functional pin order)
        for (int i = 0; i < n; ++i)
        {
            const std::string pnum = std::to_string(i + 1);
            const int    s   = i / per_side;
            const int    k   = i % per_side;
            const double off = -span * 0.5 + static_cast<double>(k) * pitch;
            if (s == 0) pads.push_back({pnum, "smd", "roundrect", -edge, off, 1.45, pwidth, 0.0});
            else if (s == 1) pads.push_back({pnum, "smd", "roundrect", off, edge, pwidth, 1.45, 0.0});
            else if (s == 2) pads.push_back({pnum, "smd", "roundrect", edge, -off, 1.45, pwidth, 0.0});
            else pads.push_back({pnum, "smd", "roundrect", -off, -edge, pwidth, 1.45, 0.0});
        }
    }
    else if (pkg == "qfn")
    {
        // Detect whether pin_numbers includes an exposed thermal pad (EP / PAD / pin N+1)
        std::string ep_num = raw_spec.exposed_pad_number;
        bool        has_ep = (raw_spec.exposed_pad_w_mm > 0.1 || raw_spec.exposed_pad_h_mm > 0.1 || !ep_num.empty());
        int         raw_cnt = raw_spec.pin_count > 0 ? raw_spec.pin_count : static_cast<int>(raw_spec.pin_numbers.size());
        if (raw_cnt <= 0) raw_cnt = 16;

        // If raw_cnt is 4*k+1 (e.g. 25 for QFN-24-1EP) or pin_numbers contains EP/PAD/4*k+1, separate perimeter N and EP.
        int perim_n = raw_cnt;
        if ((raw_cnt % 4) == 1 && raw_cnt >= 9)
        {
            perim_n = raw_cnt - 1;
            has_ep  = true;
            if (ep_num.empty()) ep_num = std::to_string(raw_cnt);
        }
        else
        {
            perim_n = std::max(8, ((raw_cnt + 3) / 4) * 4);
        }
        if (ep_num.empty())
        {
            for (const auto& pn : raw_spec.pin_numbers)
            {
                const std::string lowPn = ToLowerAscii(pn);
                if (lowPn == "ep" || lowPn == "pad" || lowPn == "thermal" ||
                    pn == std::to_string(perim_n + 1))
                {
                    has_ep = true;
                    ep_num = pn;
                    break;
                }
            }
        }
        if (has_ep && ep_num.empty())
        {
            ep_num = std::to_string(perim_n + 1);
        }

        const int    per_side = perim_n / 4;
        const double pitch    = raw_spec.pitch_mm > 0.1 ? raw_spec.pitch_mm : 0.50;
        const double span     = static_cast<double>(per_side - 1) * pitch;
        const double body_w   = raw_spec.body_width_mm > 0.5 ? raw_spec.body_width_mm
                                                             : std::max(3.0, span + 1.5);
        const double body_h   = raw_spec.body_height_mm > 0.5 ? raw_spec.body_height_mm : body_w;
        const double edge_x   = body_w * 0.5;
        const double edge_y   = body_h * 0.5;
        const double pad_len  = raw_spec.pad_width_mm > 0.1 ? raw_spec.pad_width_mm : 0.80;
        const double pad_wid  = raw_spec.pad_height_mm > 0.1 ? raw_spec.pad_height_mm : (pitch <= 0.45 ? 0.22 : 0.28);
        fab_w   = body_w;
        fab_h   = body_h;
        crtyd_w = body_w + 1.4;
        crtyd_h = body_h + 1.4;

        // JEDEC strict numerical CCW pad numbering 1..perim_n (left->bottom->right->top)
        for (int i = 0; i < perim_n; ++i)
        {
            const std::string pnum = std::to_string(i + 1);
            const int s = i / per_side;
            const int k = i % per_side;
            const double off = -span * 0.5 + static_cast<double>(k) * pitch;
            if (s == 0) pads.push_back({pnum, "smd", "roundrect", -edge_x, off, pad_len, pad_wid, 0.0});
            else if (s == 1) pads.push_back({pnum, "smd", "roundrect", off, edge_y, pad_wid, pad_len, 0.0});
            else if (s == 2) pads.push_back({pnum, "smd", "roundrect", edge_x, -off, pad_len, pad_wid, 0.0});
            else pads.push_back({pnum, "smd", "roundrect", -off, -edge_y, pad_wid, pad_len, 0.0});
        }

        if (has_ep)
        {
            const double max_ep_w = std::max(0.8, body_w - 1.35);
            const double max_ep_h = std::max(0.8, body_h - 1.35);
            const double ep_w     = raw_spec.exposed_pad_w_mm > 0.1 ? std::min(raw_spec.exposed_pad_w_mm, max_ep_w)
                                                                    : std::min(body_w * 0.58, max_ep_w);
            const double ep_h     = raw_spec.exposed_pad_h_mm > 0.1 ? std::min(raw_spec.exposed_pad_h_mm, max_ep_h)
                                                                    : std::min(ep_w, max_ep_h);
            pads.push_back({ep_num, "smd", "rect", 0.0, 0.0, ep_w, ep_h, 0.0});

            if (raw_spec.thermal_via_rows > 0 && raw_spec.thermal_via_cols > 0)
            {
                const int vr = std::clamp(raw_spec.thermal_via_rows, 1, 5);
                const int vc = std::clamp(raw_spec.thermal_via_cols, 1, 5);
                const double vx_span = std::max(0.0, ep_w - 0.90);
                const double vy_span = std::max(0.0, ep_h - 0.90);
                for (int r = 0; r < vr; ++r)
                {
                    const double vy = (vr == 1) ? 0.0 : (-vy_span * 0.5 + vy_span * r / (vr - 1));
                    for (int c = 0; c < vc; ++c)
                    {
                        const double vx = (vc == 1) ? 0.0 : (-vx_span * 0.5 + vx_span * c / (vc - 1));
                        pads.push_back({ep_num, "thru_hole", "circle", vx, vy, 0.50, 0.50, 0.25});
                    }
                }
            }
        }
    }
    else
    {
        // Dual-row SOIC / MSOP / TSSOP / DFN (strict JEDEC CCW 1..N)
        const int n = std::max(4, ((raw_spec.pin_count > 0 ? raw_spec.pin_count : 8) + 1) / 2 * 2);
        const int per_side = n / 2;
        const bool isDfn   = (pkg == "dfn");
        const bool isMsop  = (pkg == "msop");
        const bool isTssop = (pkg == "tssop");
        const double pitch = raw_spec.pitch_mm > 0.1 ? raw_spec.pitch_mm
                                                     : (isDfn ? 0.50 : ((isTssop || isMsop) ? 0.65 : 1.27));
        const double row_x = isDfn ? 0.95 : (isMsop ? 2.15 : (isTssop ? 2.9 : 2.7)) * (is_hd ? 0.95 : 1.0);
        const double pw    = (isDfn ? 0.60 : (isMsop ? 1.15 : 1.5)) * hdPadScale;
        const double ph    = (isDfn ? 0.28 : ((isTssop || isMsop) ? 0.40 : 0.60)) * (is_hd ? 0.92 : 1.0);
        const double span  = static_cast<double>(per_side - 1) * pitch;
        fab_w   = isDfn ? 2.0 : (isMsop ? 3.0 : (isTssop ? 4.4 : 3.9));
        fab_h   = span + (isDfn ? 0.6 : 1.4);
        crtyd_w = row_x * 2.0 + pw + 2.0 * crtydMargin;
        crtyd_h = std::max(fab_h, span + ph) + 2.0 * crtydMargin;

        for (int i = 0; i < per_side; ++i)
        {
            const double py = -span * 0.5 + static_cast<double>(i) * pitch;
            pads.push_back({std::to_string(i + 1), "smd", "roundrect", -row_x, py, pw, ph, 0.0});
        }
        for (int i = 0; i < per_side; ++i)
        {
            const double py = span * 0.5 - static_cast<double>(i) * pitch;
            pads.push_back({std::to_string(per_side + i + 1), "smd", "roundrect", row_x, py, pw, ph, 0.0});
        }
    }

    // Apply compact HD scaling to SOT/QFN/LQFP pads when requested
    if (is_hd && (pkg == "sot23_3" || pkg == "sot23_5" || pkg == "sot23_6" || pkg == "qfn" || pkg == "lqfp"))
    {
        for (auto& p : pads)
        {
            if (p.pad_type == "smd" && std::hypot(p.x_mm, p.y_mm) > 0.35)
            {
                if (p.width_mm > p.height_mm) p.width_mm *= 0.85;
                else p.height_mm *= 0.85;
                p.x_mm *= 0.96;
                p.y_mm *= 0.96;
            }
        }
        crtyd_w = std::max(fab_w + 0.20, crtyd_w - 0.35);
        crtyd_h = std::max(fab_h + 0.20, crtyd_h - 0.35);
    }

    if (out_pads) *out_pads = pads;
    if (out_crtyd_w_mm) *out_crtyd_w_mm = crtyd_w;
    if (out_crtyd_h_mm) *out_crtyd_h_mm = crtyd_h;

    const bool   isSmallChipFp = (crtyd_w <= 3.1 && crtyd_h <= 2.2);
    const double refFontSz     = isSmallChipFp ? 0.60 : 0.80;
    const double refFontThk    = isSmallChipFp ? 0.10 : 0.12;
    const double refOffsetY    = crtyd_h * 0.5 + (isSmallChipFp ? 0.50 : 0.72);

    std::ostringstream ss;
    ss << "(footprint \"" << EscapeSexprString(fp_name) << "\"\n"
       << "\t(version 20241229)\n"
       << "\t(generator \"lixteen_standard_lib\")\n"
       << "\t(generator_version \"10.0\")\n"
       << "\t(layer \"F.Cu\")\n"
       << "\t(descr \"Lixteen EDA standard footprint: " << EscapeSexprString(fp_name) << (is_hd ? " [High-Density HD]" : "") << "\")\n";

    if (is_board_only)
    {
        ss << "\t(property \"Reference\" \"REF**\" (at 0 " << FormatCoordMm(-refOffsetY)
           << " 0) (layer \"F.SilkS\") (hide yes) (effects (font (size " << FormatCoordMm(refFontSz) << " " << FormatCoordMm(refFontSz) << ") (thickness " << FormatCoordMm(refFontThk) << "))))\n"
           << "\t(property \"Value\" \"" << EscapeSexprString(fp_name) << "\" (at 0 "
           << FormatCoordMm(refOffsetY)
           << " 0) (layer \"F.Fab\") (hide yes) (effects (font (size " << FormatCoordMm(refFontSz) << " " << FormatCoordMm(refFontSz) << ") (thickness " << FormatCoordMm(refFontThk) << "))))\n";
    }
    else
    {
        ss << "\t(property \"Reference\" \"REF**\" (at 0 " << FormatCoordMm(-refOffsetY)
           << " 0) (layer \"F.SilkS\") (effects (font (size " << FormatCoordMm(refFontSz) << " " << FormatCoordMm(refFontSz) << ") (thickness " << FormatCoordMm(refFontThk) << "))))\n"
           << "\t(property \"Value\" \"" << EscapeSexprString(fp_name) << "\" (at 0 "
           << FormatCoordMm(refOffsetY)
           << " 0) (layer \"F.Fab\") (effects (font (size " << FormatCoordMm(refFontSz) << " " << FormatCoordMm(refFontSz) << ") (thickness " << FormatCoordMm(refFontThk) << "))))\n";
    }

    if (is_board_only)
    {
        ss << "\t(attr" << (is_tht ? " through_hole" : "")
           << " board_only exclude_from_pos_files exclude_from_bom)\n";
    }
    else
    {
        ss << "\t(attr " << (is_tht ? "through_hole" : "smd") << ")\n";
    }

    if (is_npth_hole || is_board_only)
    {
        ss << "\t(fp_circle (center 0 0) (end " << FormatCoordMm(fab_w * 0.5)
           << " 0) (stroke (width 0.08) (type solid)) (fill no) (layer \"F.Fab\"))\n";
    }
    else if (pkg == "cp_elec_smd" || pkg == "cp_elec_63x54" || pkg == "cb_elec_smd")
    {
        // Parameterized SMD Aluminum Electrolytic: chamfered square base + cylinder on F.Fab,
        // clean chamfered silkscreen strictly outside pads + explicit '+' polarity cross on Pin 1 (-X) side.
        const double f    = fab_w * 0.5;
        const double canR = std::max(1.5, f - 0.15);
        const double ch   = std::clamp(fab_w * 0.16, 0.75, 1.50);
        ss << "\t(fp_circle (center 0 0) (end " << FormatCoordMm(canR) << " 0) (stroke (width 0.08) (type solid)) (fill no) (layer \"F.Fab\"))\n"
           << "\t(fp_poly (pts (xy " << FormatCoordMm(-f + ch) << " " << FormatCoordMm(-f)
           << ") (xy " << FormatCoordMm(f) << " " << FormatCoordMm(-f)
           << ") (xy " << FormatCoordMm(f) << " " << FormatCoordMm(f)
           << ") (xy " << FormatCoordMm(-f + ch) << " " << FormatCoordMm(f)
           << ") (xy " << FormatCoordMm(-f) << " " << FormatCoordMm(f - ch)
           << ") (xy " << FormatCoordMm(-f) << " " << FormatCoordMm(-f + ch)
           << ")) (stroke (width 0.08) (type solid)) (fill no) (layer \"F.Fab\"))\n";
        const double s    = f + 0.12;
        const double sc   = std::min(ch, s * 0.34);
        const double padH = pads.empty() ? 1.60 : pads[0].height_mm;
        const double gapY = std::min(s - sc - 0.05, padH * 0.5 + 0.32);
        ss << "\t(fp_line (start " << FormatCoordMm(-s + sc) << " " << FormatCoordMm(-s)
           << ") (end " << FormatCoordMm(s) << " " << FormatCoordMm(-s)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(-s + sc) << " " << FormatCoordMm(s)
           << ") (end " << FormatCoordMm(s) << " " << FormatCoordMm(s)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(-s) << " " << FormatCoordMm(-s + sc)
           << ") (end " << FormatCoordMm(-s + sc) << " " << FormatCoordMm(-s)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(-s) << " " << FormatCoordMm(s - sc)
           << ") (end " << FormatCoordMm(-s + sc) << " " << FormatCoordMm(s)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n";
        if (s - sc > gapY + 0.10)
        {
            ss << "\t(fp_line (start " << FormatCoordMm(-s) << " " << FormatCoordMm(-s + sc)
               << ") (end " << FormatCoordMm(-s) << " " << FormatCoordMm(-gapY)
               << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
               << "\t(fp_line (start " << FormatCoordMm(-s) << " " << FormatCoordMm(gapY)
               << ") (end " << FormatCoordMm(-s) << " " << FormatCoordMm(s - sc)
               << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n";
        }
        ss << "\t(fp_line (start " << FormatCoordMm(s) << " " << FormatCoordMm(-s)
           << ") (end " << FormatCoordMm(s) << " " << FormatCoordMm(-gapY)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(s) << " " << FormatCoordMm(gapY)
           << ") (end " << FormatCoordMm(s) << " " << FormatCoordMm(s)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n";
        if (pkg != "cb_elec_smd")
        {
            // Explicit '+' polarity cross cleanly outside Pin 1 (-X) pad & chamfer wall
            const double pad1Left = pads.empty() ? -s : (pads[0].x_mm - pads[0].width_mm * 0.5);
            const double plusX    = std::min(-s - 0.52, pad1Left - 0.45);
            const double plusY    = -(padH * 0.5 + 0.55);
            ss << "\t(fp_line (start " << FormatCoordMm(plusX - 0.28) << " " << FormatCoordMm(plusY)
               << ") (end " << FormatCoordMm(plusX + 0.28) << " " << FormatCoordMm(plusY)
               << ") (stroke (width 0.14) (type solid)) (layer \"F.SilkS\"))\n"
               << "\t(fp_line (start " << FormatCoordMm(plusX) << " " << FormatCoordMm(plusY - 0.28)
               << ") (end " << FormatCoordMm(plusX) << " " << FormatCoordMm(plusY + 0.28)
               << ") (stroke (width 0.14) (type solid)) (layer \"F.SilkS\"))\n";
        }
    }
    else if (pkg == "cp_tant_smd" || pkg == "cp_tant_a")
    {
        // SMD Tantalum Case-A (3.2x1.6mm): Anode (+) U-bracket + '+' cross strictly outside Pad 1 (-X)
        ss << "\t(fp_rect (start " << FormatCoordMm(-fab_w * 0.5) << " " << FormatCoordMm(-fab_h * 0.5)
           << ") (end " << FormatCoordMm(fab_w * 0.5) << " " << FormatCoordMm(fab_h * 0.5)
           << ") (stroke (width 0.08) (type solid)) (fill no) (layer \"F.Fab\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(-fab_w * 0.5 + 0.55) << " " << FormatCoordMm(-fab_h * 0.5)
           << ") (end " << FormatCoordMm(-fab_w * 0.5 + 0.55) << " " << FormatCoordMm(fab_h * 0.5)
           << ") (stroke (width 0.12) (type solid)) (layer \"F.Fab\"))\n";
        const double pad1Left = pads.empty() ? -2.0 : (pads[0].x_mm - pads[0].width_mm * 0.5);
        const double barX     = pad1Left - 0.24;
        const double barY     = std::max(fab_h * 0.5 + 0.18, (pads.empty() ? 0.65 : pads[0].height_mm * 0.5) + 0.24);
        const double wingR    = fab_w * 0.5;
        ss << "\t(fp_line (start " << FormatCoordMm(barX) << " " << FormatCoordMm(-barY)
           << ") (end " << FormatCoordMm(barX) << " " << FormatCoordMm(barY)
           << ") (stroke (width 0.18) (type solid)) (layer \"F.SilkS\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(barX) << " " << FormatCoordMm(-barY)
           << ") (end " << FormatCoordMm(wingR) << " " << FormatCoordMm(-barY)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(barX) << " " << FormatCoordMm(barY)
           << ") (end " << FormatCoordMm(wingR) << " " << FormatCoordMm(barY)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
           // Explicit '+' polarity cross on Pin 1 (-X) side outside anode bar
           << "\t(fp_line (start " << FormatCoordMm(barX - 0.62) << " 0) (end " << FormatCoordMm(barX - 0.14)
           << " 0) (stroke (width 0.14) (type solid)) (layer \"F.SilkS\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(barX - 0.38) << " -0.24) (end " << FormatCoordMm(barX - 0.38)
           << " 0.24) (stroke (width 0.14) (type solid)) (layer \"F.SilkS\"))\n";
    }
    else if (pkg == "usb_c_power")
    {
        ss << "\t(fp_rect (start " << FormatCoordMm(-fab_w * 0.5) << " " << FormatCoordMm(-fab_h * 0.5)
           << ") (end " << FormatCoordMm(fab_w * 0.5) << " " << FormatCoordMm(fab_h * 0.5)
           << ") (stroke (width 0.08) (type solid)) (fill no) (layer \"F.Fab\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(-1.5) << " " << FormatCoordMm(-crtyd_h * 0.5 + 0.08)
           << ") (end " << FormatCoordMm(1.5) << " " << FormatCoordMm(-crtyd_h * 0.5 + 0.08)
           << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
           << "\t(fp_line (start " << FormatCoordMm(-fab_w * 0.5 - 0.3) << " " << FormatCoordMm(fab_h * 0.5 - 1.1)
           << ") (end " << FormatCoordMm(fab_w * 0.5 + 0.3) << " " << FormatCoordMm(fab_h * 0.5 - 1.1)
           << ") (stroke (width 0.08) (type dash)) (layer \"F.Fab\"))\n";
    }
    else
    {
        ss << "\t(fp_rect (start " << FormatCoordMm(-fab_w * 0.5) << " " << FormatCoordMm(-fab_h * 0.5)
           << ") (end " << FormatCoordMm(fab_w * 0.5) << " " << FormatCoordMm(fab_h * 0.5)
           << ") (stroke (width 0.08) (type solid)) (fill no) (layer \"F.Fab\"))\n";

        // Fine 0.10 mm silkscreen cleanly outside pads (zero silk-on-pad)
        if (pkg.rfind("chip_", 0) == 0 || pkg.rfind("jumper_", 0) == 0 ||
            pkg == "sod123" || pkg == "sod323" || pkg == "d_sma" || pkg == "power_ind")
        {
            const bool isPolarized2Pin =
                (pkg == "sod123" || pkg == "sod323" || pkg == "d_sma" ||
                 lowFpName.rfind("led", 0) == 0 || lowFpName.rfind("d_", 0) == 0 ||
                 lowFpName.find("diode") != std::string::npos || lowFpName.find("tvs") != std::string::npos);

            const double barX = std::max(0.14, fab_w * 0.28);
            const double barY = std::max(fab_h * 0.5 + 0.15, (pads.empty() ? 0.4 : pads[0].height_mm * 0.5) + 0.16);
            if (isPolarized2Pin && !pads.empty())
            {
                // IPC-7351B Cathode U-bracket + bold vertical K-bar strictly outside Pad 1 (-X = Cathode)
                const double pad1LeftEdge = pads[0].x_mm - pads[0].width_mm * 0.5;
                const double cathX        = std::min(-fab_w * 0.5 - 0.16, pad1LeftEdge - 0.22);
                const double wingRightX   = std::max(barX, fab_w * 0.38);
                // Bold vertical cathode bar at -X
                ss << "\t(fp_line (start " << FormatCoordMm(cathX) << " " << FormatCoordMm(-barY)
                   << ") (end " << FormatCoordMm(cathX) << " " << FormatCoordMm(barY)
                   << ") (stroke (width 0.18) (type solid)) (layer \"F.SilkS\"))\n"
                   // Top & bottom U-bracket wings extending from cathode bar across body
                   << "\t(fp_line (start " << FormatCoordMm(cathX) << " " << FormatCoordMm(-barY)
                   << ") (end " << FormatCoordMm(wingRightX) << " " << FormatCoordMm(-barY)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
                   << "\t(fp_line (start " << FormatCoordMm(cathX) << " " << FormatCoordMm(barY)
                   << ") (end " << FormatCoordMm(wingRightX) << " " << FormatCoordMm(barY)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
                   // Assembly-layer cathode band on F.Fab
                   << "\t(fp_line (start " << FormatCoordMm(-fab_w * 0.5 + std::min(0.35, fab_w * 0.22))
                   << " " << FormatCoordMm(-fab_h * 0.5)
                   << ") (end " << FormatCoordMm(-fab_w * 0.5 + std::min(0.35, fab_w * 0.22))
                   << " " << FormatCoordMm(fab_h * 0.5)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.Fab\"))\n";
            }
            else
            {
                ss << "\t(fp_line (start " << FormatCoordMm(-barX) << " " << FormatCoordMm(-barY)
                   << ") (end " << FormatCoordMm(barX) << " " << FormatCoordMm(-barY)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
                   << "\t(fp_line (start " << FormatCoordMm(-barX) << " " << FormatCoordMm(barY)
                   << ") (end " << FormatCoordMm(barX) << " " << FormatCoordMm(barY)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n";
            }
        }
        else if (pkg == "sot23_3" || pkg == "sot-23" || pkg == "sot-23-3" ||
                 pkg == "sot23_5" || pkg == "sot-23-5" || pkg == "sot23_6" || pkg == "sot-23-6" ||
                 pkg == "sot223_3" || pkg == "sot-223-3" || pkg == "sot-223")
        {
            // Clean IPC silkscreen outline + Pin-1 marker outside pads
            const double sx = fab_w * 0.5 + 0.12;
            const double sy = fab_h * 0.5 + 0.12;
            double p1x = -crtyd_w * 0.5 + 0.22;
            double p1y = -crtyd_h * 0.5 + 0.22;
            if (!pads.empty())
            {
                p1x = pads[0].x_mm - pads[0].width_mm * 0.5 - 0.38;
                p1y = pads[0].y_mm;
            }
            ss << "\t(fp_line (start " << FormatCoordMm(-sx) << " " << FormatCoordMm(-sy)
               << ") (end " << FormatCoordMm(sx) << " " << FormatCoordMm(-sy)
               << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
               << "\t(fp_line (start " << FormatCoordMm(-sx) << " " << FormatCoordMm(sy)
               << ") (end " << FormatCoordMm(sx) << " " << FormatCoordMm(sy)
               << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
               << "\t(fp_circle (center " << FormatCoordMm(p1x) << " "
               << FormatCoordMm(p1y)
               << ") (end " << FormatCoordMm(p1x + 0.14) << " "
               << FormatCoordMm(p1y)
               << ") (stroke (width 0.10) (type solid)) (fill yes) (layer \"F.SilkS\"))\n";
        }
        else if (pkg == "qfn" || pkg == "lqfp" || pkg == "soic" || pkg == "tssop" || pkg == "msop" || pkg == "dfn" ||
                 pkg == "bga" || pkg == "wlcsp" || pkg == "csp")
        {
            if (pkg == "bga" || pkg == "wlcsp" || pkg == "csp")
            {
                // BGA outer silkscreen frame with A1 top-left corner chamfer
                const double sx = fab_w * 0.5 + 0.12;
                const double sy = fab_h * 0.5 + 0.12;
                const double ch = std::clamp(std::min(fab_w, fab_h) * 0.12, 0.40, 1.20);
                ss << "\t(fp_line (start " << FormatCoordMm(-sx + ch) << " " << FormatCoordMm(-sy)
                   << ") (end " << FormatCoordMm(sx) << " " << FormatCoordMm(-sy)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
                   << "\t(fp_line (start " << FormatCoordMm(sx) << " " << FormatCoordMm(-sy)
                   << ") (end " << FormatCoordMm(sx) << " " << FormatCoordMm(sy)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
                   << "\t(fp_line (start " << FormatCoordMm(sx) << " " << FormatCoordMm(sy)
                   << ") (end " << FormatCoordMm(-sx) << " " << FormatCoordMm(sy)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
                   << "\t(fp_line (start " << FormatCoordMm(-sx) << " " << FormatCoordMm(sy)
                   << ") (end " << FormatCoordMm(-sx) << " " << FormatCoordMm(-sy + ch)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n"
                   << "\t(fp_line (start " << FormatCoordMm(-sx) << " " << FormatCoordMm(-sy + ch)
                   << ") (end " << FormatCoordMm(-sx + ch) << " " << FormatCoordMm(-sy)
                   << ") (stroke (width 0.10) (type solid)) (layer \"F.SilkS\"))\n";
            }
            // Pin-1 / Ball-A1 fine 0.10 mm silkscreen orientation dot outside top-left corner
            ss << "\t(fp_circle (center " << FormatCoordMm(-crtyd_w * 0.5 + 0.22) << " "
               << FormatCoordMm(-crtyd_h * 0.5 + 0.22)
               << ") (end " << FormatCoordMm(-crtyd_w * 0.5 + 0.36) << " "
               << FormatCoordMm(-crtyd_h * 0.5 + 0.22)
               << ") (stroke (width 0.10) (type solid)) (fill yes) (layer \"F.SilkS\"))\n";
        }
    }

    ss << "\t(fp_rect (start " << FormatCoordMm(-crtyd_w * 0.5) << " " << FormatCoordMm(-crtyd_h * 0.5)
       << ") (end " << FormatCoordMm(crtyd_w * 0.5) << " " << FormatCoordMm(crtyd_h * 0.5)
       << ") (stroke (width 0.05) (type solid)) (fill no) (layer \"F.CrtYd\"))\n";

    for (const auto& pad : pads)
    {
        if (pad.pad_type == "thru_hole" || pad.pad_type == "np_thru_hole") EmitThtPad(ss, pad);
        else EmitSmdPad(ss, pad);
    }
    return ss.str();
}

static void finishFootprint(std::string& text, std::string_view model_3d_path)
{
    if (!model_3d_path.empty())
    {
        text += "\t(model \"" + EscapeSexprString(model_3d_path) + "\"\n"
                "\t\t(offset (xyz 0 0 0))\n"
                "\t\t(scale (xyz 1 1 1))\n"
                "\t\t(rotate (xyz 0 0 0))\n"
                "\t)\n";
    }
    text += "\t(embedded_fonts no)\n)\n";
}

std::string SynthesizeKiCadFootprintMod(
    const SynthFootprintSpec& raw_spec,
    std::vector<SynthFootprintPadInfo>* out_pads,
    double* out_crtyd_w_mm,
    double* out_crtyd_h_mm,
    std::string_view model_3d_path)
{
    std::string text = synthesizeFootprintBody(raw_spec, out_pads, out_crtyd_w_mm, out_crtyd_h_mm);
    finishFootprint(text, model_3d_path);
    return text;
}

bool WriteFootprintModFileWithModelDir(
    const std::filesystem::path& pretty_dir,
    const SynthFootprintSpec& spec,
    const std::filesystem::path& model_disk_dir,
    std::string_view model_uri_prefix,
    std::string* out_error)
{
    if (pretty_dir.empty())
    {
        if (out_error) *out_error = "封装库目录为空";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(pretty_dir, ec);
    if (ec)
    {
        if (out_error) *out_error = "创建 .pretty 目录失败: " + ec.message();
        return false;
    }

    const std::string item_name = StripLibPrefix(spec.name.empty() ? "CustomFP" : spec.name);
    SynthFootprintSpec resolvedSpec = spec;
    if (resolvedSpec.package_type.empty())
    {
        SynthFootprintSpec inferred;
        if (TryInferFootprintSpecFromName(item_name, inferred))
        {
            resolvedSpec.package_type = inferred.package_type;
            if (resolvedSpec.pin_count <= 0)
            {
                resolvedSpec.pin_count = inferred.pin_count;
            }
        }
    }

    std::vector<SynthFootprintPadInfo> pads;
    double                             cw = 0.0, ch = 0.0;
    std::string text = synthesizeFootprintBody(resolvedSpec, &pads, &cw, &ch);

    const std::string pkgLow = ToLowerAscii(resolvedSpec.package_type);
    const double fabW = std::max(0.8, cw - 1.2);
    const double fabH = std::max(0.6, ch - 1.0);
    const bool boardOnly = resolvedSpec.is_board_only || (pkgLow == "mounting_hole");
    const std::string wrlBody = SynthesizeFootprintVrml2Model(
        resolvedSpec, item_name, pkgLow, pads, fabW, fabH, boardOnly);

    std::string relModelPath;
    if (!wrlBody.empty())
    {
        const bool useOverride = !model_disk_dir.empty() && !model_uri_prefix.empty();
        const std::filesystem::path modelDir = useOverride ? model_disk_dir : (pretty_dir / "3d");
        std::filesystem::create_directories(modelDir, ec);
        const std::filesystem::path wrlPath = modelDir / (item_name + ".wrl");
        std::ofstream wfs(wrlPath, std::ios::binary | std::ios::trunc);
        if (wfs.is_open())
        {
            wfs.write(wrlBody.data(), static_cast<std::streamsize>(wrlBody.size()));
            if (wfs.good())
            {
                if (useOverride)
                {
                    std::string pfx(model_uri_prefix);
                    while (!pfx.empty() && pfx.back() == '/')
                    {
                        pfx.pop_back();
                    }
                    relModelPath = pfx + "/" + item_name + ".wrl";
                }
                else
                {
                    const std::u8string prettyU8 = pretty_dir.filename().u8string();
                    const std::string   prettyName(prettyU8.begin(), prettyU8.end());
                    relModelPath = "${KIPRJMOD}/" + prettyName + "/3d/" + item_name + ".wrl";
                }
            }
        }
    }

    const std::filesystem::path out_file = pretty_dir / (item_name + ".kicad_mod");
    finishFootprint(text, relModelPath);

    std::ofstream ofs(out_file, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        if (out_error) *out_error = "无法写入封装文件: " + out_file.string();
        return false;
    }
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    return ofs.good();
}

bool WriteFootprintModFile(
    const std::filesystem::path& pretty_dir,
    const SynthFootprintSpec& spec,
    std::string* out_error)
{
    return WriteFootprintModFileWithModelDir(pretty_dir, spec, {}, {}, out_error);
}

}  // namespace lixteen::agent
