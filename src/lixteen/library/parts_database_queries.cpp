#include "library/parts_database_internal.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/fab/fab_exporter.h"
#include "lixteen/library/ipc7351_wizard.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/pcb/component_dnp_policy.h"
#include "lixteen/util/csv.h"

#include <atomic>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4251 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#if defined(LIXTEEN_HAS_SQLITE3)
#include <sqlite3.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::library
{
using namespace lixteen::library::db_detail;

namespace
{
std::vector<std::string> SplitSearchTokens(std::string_view query)
{
    std::vector<std::string> tokens;
    std::string              cur;
    for (const char ch : query)
    {
        if (std::isspace(static_cast<unsigned char>(ch)))
        {
            if (!cur.empty())
            {
                tokens.push_back(ToLowerAscii(cur));
                cur.clear();
            }
        }
        else
        {
            cur.push_back(ch);
        }
    }
    if (!cur.empty())
    {
        tokens.push_back(ToLowerAscii(cur));
    }
    return tokens;
}

bool ContainsAllTokens(const std::string& haystackLower, const std::vector<std::string>& tokens)
{
    for (const auto& tok : tokens)
    {
        if (haystackLower.find(tok) == std::string::npos)
        {
            return false;
        }
    }
    return true;
}

bool StartsWithLow(std::string_view s, std::string_view pfx)
{
    return s.size() >= pfx.size() && s.compare(0, pfx.size(), pfx) == 0;
}

std::string ExtractLibNickLow(std::string_view fpid)
{
    const std::string trimmed = TrimAscii(fpid);
    const std::size_t col     = trimmed.find(':');
    if (col == std::string::npos) return {};
    return ToLowerAscii(TrimAscii(std::string_view(trimmed).substr(0, col)));
}

std::string TopLevelCategoryLow(std::string_view cat)
{
    const std::string low = ToLowerAscii(TrimAscii(cat));
    const std::size_t sl  = low.find('/');
    return (sl == std::string::npos) ? low : low.substr(0, sl);
}

bool IsPassiveResistorFp(std::string_view stem, std::string_view libLow)
{
    return StartsWithLow(stem, "r_") || StartsWithLow(stem, "res_") || StartsWithLow(stem, "res-") ||
           stem == "res" || StartsWithLow(stem, "potentiometer") ||
           libLow.find("resistor") != std::string_view::npos;
}

bool IsPassiveCapacitorFp(std::string_view stem, std::string_view libLow)
{
    return StartsWithLow(stem, "c_") || StartsWithLow(stem, "cp_") ||
           StartsWithLow(stem, "cap_") || StartsWithLow(stem, "cap-") ||
           StartsWithLow(stem, "capacitor") || StartsWithLow(stem, "tant") || stem == "cap" ||
           libLow.find("capacitor") != std::string_view::npos;
}

bool IsPassiveInductorFp(std::string_view stem, std::string_view libLow, std::string_view famLow)
{
    return StartsWithLow(stem, "l_") || StartsWithLow(stem, "fb_") ||
           StartsWithLow(stem, "ind_") || StartsWithLow(stem, "ind-") ||
           StartsWithLow(stem, "inductor") || StartsWithLow(stem, "choke") ||
           famLow == "power_ind" || libLow == "lx_fp_power_ind" ||
           libLow.find("inductor") != std::string_view::npos;
}

bool IsLedFp(std::string_view stem, std::string_view libLow)
{
    return StartsWithLow(stem, "led_") || StartsWithLow(stem, "led-") || stem == "led" ||
           StartsWithLow(stem, "ws2812") || StartsWithLow(stem, "sk6812") ||
           StartsWithLow(stem, "apa102") ||
           libLow.find("led") != std::string_view::npos;
}

bool IsDiode2PinFp(std::string_view stem, std::string_view libLow)
{
    return StartsWithLow(stem, "d_") || StartsWithLow(stem, "sod") ||
           StartsWithLow(stem, "sma") || StartsWithLow(stem, "smb") ||
           StartsWithLow(stem, "smc") || StartsWithLow(stem, "do-") ||
           StartsWithLow(stem, "do_") || StartsWithLow(stem, "melf") ||
           libLow.find("diode") != std::string_view::npos;
}

bool IsMechOrTpFp(std::string_view stem, std::string_view mountLow)
{
    return StartsWithLow(stem, "tp_") || StartsWithLow(stem, "testpoint") ||
           StartsWithLow(stem, "mh_") || StartsWithLow(stem, "mountinghole") ||
           StartsWithLow(stem, "fiducial") || mountLow == "mech";
}

bool IsCrystalFp(std::string_view stem, std::string_view libLow)
{
    return StartsWithLow(stem, "crystal") || StartsWithLow(stem, "xtal") ||
           StartsWithLow(stem, "osc") || StartsWithLow(stem, "hc49") ||
           StartsWithLow(stem, "resonator") ||
           libLow.find("crystal") != std::string_view::npos ||
           libLow.find("oscillator") != std::string_view::npos;
}

bool IsSwitchRelayFp(std::string_view stem, std::string_view libLow)
{
    return StartsWithLow(stem, "sw_") || StartsWithLow(stem, "switch") ||
           StartsWithLow(stem, "relay") || StartsWithLow(stem, "key_") ||
           StartsWithLow(stem, "tact") ||
           libLow.find("switch") != std::string_view::npos ||
           libLow.find("button") != std::string_view::npos ||
           libLow.find("relay") != std::string_view::npos;
}

bool IsConnectorFp(std::string_view stem, std::string_view libLow, std::string_view famLow, std::string_view mountLow)
{
    if (IsMechOrTpFp(stem, mountLow) || IsCrystalFp(stem, libLow) || IsSwitchRelayFp(stem, libLow) ||
        IsPassiveResistorFp(stem, libLow) || IsPassiveCapacitorFp(stem, libLow) ||
        IsPassiveInductorFp(stem, libLow, famLow) || IsLedFp(stem, libLow) || IsDiode2PinFp(stem, libLow))
    {
        return false;
    }
    if (StartsWithLow(stem, "sot") || StartsWithLow(stem, "sc-70") || StartsWithLow(stem, "to-") ||
        StartsWithLow(stem, "soic") || StartsWithLow(stem, "sop") || StartsWithLow(stem, "ssop") ||
        StartsWithLow(stem, "tssop") || StartsWithLow(stem, "msop") || StartsWithLow(stem, "vssop") ||
        StartsWithLow(stem, "esop") || StartsWithLow(stem, "qfn") || StartsWithLow(stem, "dfn") ||
        StartsWithLow(stem, "wson") || StartsWithLow(stem, "qfp") || StartsWithLow(stem, "lqfp") ||
        StartsWithLow(stem, "tqfp") || StartsWithLow(stem, "bga") || StartsWithLow(stem, "wlcsp") ||
        StartsWithLow(stem, "dip"))
    {
        return false;
    }
    return StartsWithLow(stem, "conn") || StartsWithLow(stem, "pinheader") ||
           StartsWithLow(stem, "pinsocket") || StartsWithLow(stem, "usb") ||
           StartsWithLow(stem, "fpc") || StartsWithLow(stem, "ffc") ||
           StartsWithLow(stem, "jst") || StartsWithLow(stem, "molex") ||
           StartsWithLow(stem, "rj45") || StartsWithLow(stem, "hdmi") ||
           StartsWithLow(stem, "sd_") || StartsWithLow(stem, "tf_") ||
           StartsWithLow(stem, "sim_") || StartsWithLow(stem, "barreljack") ||
           StartsWithLow(stem, "header_") || StartsWithLow(stem, "terminalblock") ||
           libLow == "lx_fp_conn" || libLow.find("connector") != std::string_view::npos ||
           famLow == "connector" || famLow == "conn" || famLow == "conn_header";
}

}  // namespace

std::string CanonicalFootprintBaseStem(std::string_view raw_fp_id)
{
    std::string s = TrimAscii(raw_fp_id);
    if (s.empty()) return {};
    s = StripLibPrefix(s);
    s = StripFootprintDensitySuffix(s);
    s = ToLowerAscii(s);

    // Strip KiCad _Pad<WxH>mm* suffix (e.g. c_0402_1005metric_pad0.74x0.62mm_handsolder)
    if (const std::size_t padPos = s.find("_pad");
        padPos != std::string::npos && padPos > 2 && padPos + 4 < s.size() &&
        std::isdigit(static_cast<unsigned char>(s[padPos + 4])))
    {
        s.erase(padPos);
    }

    // Strip KiCad _XXXXMetric suffix (e.g. c_0402_1005metric -> c_0402, r_jumper_0402_1005metric -> r_jumper_0402)
    if (s.size() > 11 && s.compare(s.size() - 6, 6, "metric") == 0 && s[s.size() - 11] == '_' &&
        std::isdigit(static_cast<unsigned char>(s[s.size() - 10])) &&
        std::isdigit(static_cast<unsigned char>(s[s.size() - 9])) &&
        std::isdigit(static_cast<unsigned char>(s[s.size() - 8])) &&
        std::isdigit(static_cast<unsigned char>(s[s.size() - 7])))
    {
        s.erase(s.size() - 11);
    }

    s = ToLowerAscii(StripFootprintDensitySuffix(s));
    return s;
}

bool PartUsesCanonicalFootprint(const PartRecord& p, std::string_view targetFpId)
{
    const std::string targetBase = CanonicalFootprintBaseStem(targetFpId);
    if (targetBase.empty()) return false;

    const std::string partFpTrim = TrimAscii(p.footprint_id);
    if (!partFpTrim.empty())
    {
        const std::string partBase = CanonicalFootprintBaseStem(partFpTrim);
        return !partBase.empty() && (partBase == targetBase);
    }

    // Legacy part record without footprint_id (package_code only): require BOTH normalized package match AND category match!
    const std::string partPkgTrim = TrimAscii(p.package_code);
    if (partPkgTrim.empty()) return false;
    const std::string targetPkg = NormalizePackageToken(targetBase);
    const std::string partPkg   = NormalizePackageToken(partPkgTrim);
    if (targetPkg.empty() || partPkg != targetPkg) return false;

    const std::string pCat   = TopLevelCategoryLow(p.category);
    const std::string libLow = ExtractLibNickLow(targetFpId);
    if (IsPassiveCapacitorFp(targetBase, libLow))
    {
        return pCat == "capacitor";
    }
    if (StartsWithLow(targetBase, "r_jumper_"))
    {
        if (pCat != "resistor") return false;
        const std::string hay = ToLowerAscii(p.symbol_lib_id + " " + p.title + " " + p.keywords);
        return hay.find("jumper") != std::string::npos;
    }
    if (IsPassiveResistorFp(targetBase, libLow))
    {
        return pCat == "resistor";
    }
    if (IsPassiveInductorFp(targetBase, libLow, {}))
    {
        return pCat == "inductor";
    }
    if (IsLedFp(targetBase, libLow))
    {
        if (pCat != "discrete") return false;
        const std::string hay = ToLowerAscii(p.subcategory + " " + p.symbol_lib_id + " " + p.spec_tag + " " + p.title + " " + p.value);
        return hay.find("led") != std::string::npos || p.title.find("\xE5\x8F\x91\xE5\x85\x89") != std::string::npos;
    }
    if (IsDiode2PinFp(targetBase, libLow))
    {
        if (pCat != "discrete") return false;
        const std::string hay = ToLowerAscii(p.subcategory + " " + p.symbol_lib_id + " " + p.spec_tag);
        return hay.find("led") == std::string::npos;
    }
    return pCat != "resistor" && pCat != "capacitor" && pCat != "inductor";
}

FootprintComponentFilterSpec InferFootprintComponentFilter(
    std::string_view                ref,
    std::string_view                symbol_lib_id,
    std::string_view                value,
    std::string_view                current_fpid,
    const std::vector<std::string>& wildcard_fp_filters,
    int                             pin_count)
{
    FootprintComponentFilterSpec spec;
    spec.ref                 = TrimAscii(ref);
    spec.symbol_lib_id       = TrimAscii(symbol_lib_id);
    spec.value               = TrimAscii(value);
    spec.current_fpid        = TrimAscii(current_fpid);
    spec.pin_count           = pin_count > 0 ? pin_count : 0;
    spec.wildcard_fp_filters = wildcard_fp_filters;
    spec.strict_enabled      = true;

    // Extract alphabetic reference prefix (e.g. "C1" -> "c", "LED2" -> "led", "FB1" -> "fb", "CN1" -> "cn")
    std::string refPfx;
    {
        std::size_t idx = 0;
        while (idx < spec.ref.size() && spec.ref[idx] == '#') ++idx;
        while (idx < spec.ref.size() && std::isalpha(static_cast<unsigned char>(spec.ref[idx])))
        {
            refPfx.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(spec.ref[idx]))));
            ++idx;
        }
    }

    const std::string symFullLow = ToLowerAscii(spec.symbol_lib_id);
    const std::string symNickLow = ExtractLibNickLow(spec.symbol_lib_id);
    const std::string symNameLow = ToLowerAscii(StripLibPrefix(spec.symbol_lib_id));
    const std::string valLow     = ToLowerAscii(spec.value);
    const std::string fpStemLow  = CanonicalFootprintBaseStem(spec.current_fpid);
    const std::string fpLibLow   = ExtractLibNickLow(spec.current_fpid);

    auto anyFilterStartsWith = [&](std::initializer_list<std::string_view> prefixes) -> bool {
        for (const auto& rawFlt : wildcard_fp_filters)
        {
            std::string flt = ToLowerAscii(TrimAscii(rawFlt));
            if (const std::size_t col = flt.find(':'); col != std::string::npos)
                flt = flt.substr(col + 1);
            for (const auto pfx : prefixes)
            {
                if (StartsWithLow(flt, pfx)) return true;
            }
        }
        return false;
    };

    // 1. Explicit symbol / reference classification (check LED before generic D* diode!)
    const bool symIsLed =
        symNameLow == "led" || StartsWithLow(symNameLow, "led_") || StartsWithLow(symNameLow, "led-") ||
        symNameLow.find("_led") != std::string::npos || StartsWithLow(symNameLow, "ws2812") ||
        StartsWithLow(symNameLow, "sk6812") || StartsWithLow(symNameLow, "apa102");
    const bool valIsLed =
        valLow == "led" || StartsWithLow(valLow, "led ") || StartsWithLow(valLow, "led_") ||
        StartsWithLow(valLow, "led-") || valLow.find(" led") != std::string::npos ||
        spec.value.find("\xE5\x8F\x91\xE5\x85\x89") != std::string::npos ||
        StartsWithLow(valLow, "ws2812") || StartsWithLow(valLow, "sk6812");

    if (refPfx == "led" || symIsLed ||
        ((refPfx == "d" || refPfx == "ds" || refPfx.empty()) &&
         (valIsLed || IsLedFp(fpStemLow, fpLibLow) || anyFilterStartsWith({"led_", "led*", "led-"}))))
    {
        spec.component_kind = "led";
        if (spec.pin_count <= 0 && (symNameLow == "led" || StartsWithLow(fpStemLow, "led_0") || StartsWithLow(fpStemLow, "led_1")))
            spec.pin_count = 2;
        return spec;
    }

    if (symNameLow == "c" || symNameLow == "cp" || StartsWithLow(symNameLow, "c_") ||
        StartsWithLow(symNameLow, "cp_") || StartsWithLow(symNameLow, "cap") || refPfx == "c")
    {
        spec.component_kind = "capacitor";
        return spec;
    }

    if (symNameLow == "r" || StartsWithLow(symNameLow, "r_") || StartsWithLow(symNameLow, "res") ||
        symNameLow == "pot" || refPfx == "r" || refPfx == "rn" || refPfx == "rp" ||
        refPfx == "rv" || refPfx == "rt")
    {
        spec.component_kind = "resistor";
        if (spec.pin_count <= 0 && (symNameLow == "r" || symNameLow == "r_small"))
            spec.pin_count = 2;
        return spec;
    }

    if (symNameLow == "l" || symNameLow == "fb" || StartsWithLow(symNameLow, "l_") ||
        StartsWithLow(symNameLow, "fb_") || symNameLow.find("ferrite") != std::string::npos ||
        symNameLow.find("inductor") != std::string::npos || symNameLow.find("choke") != std::string::npos ||
        refPfx == "l" || refPfx == "fb")
    {
        spec.component_kind = "inductor";
        return spec;
    }

    if (symNameLow == "d" || StartsWithLow(symNameLow, "d_") ||
        symNameLow.find("diode") != std::string::npos || symNameLow.find("schottky") != std::string::npos ||
        symNameLow.find("tvs") != std::string::npos || symNameLow.find("zener") != std::string::npos ||
        refPfx == "d" || refPfx == "vd" || refPfx == "tvs" || refPfx == "zd" || refPfx == "dz" || refPfx == "esd")
    {
        spec.component_kind = "diode";
        return spec;
    }

    if (symNameLow == "q" || StartsWithLow(symNameLow, "q_") ||
        symNameLow.find("nmos") != std::string::npos || symNameLow.find("pmos") != std::string::npos ||
        symNameLow.find("mosfet") != std::string::npos || symNameLow.find("npn") != std::string::npos ||
        symNameLow.find("pnp") != std::string::npos || symNameLow.find("bjt") != std::string::npos ||
        symNameLow.find("igbt") != std::string::npos ||
        refPfx == "q" || refPfx == "vt" || refPfx == "mos")
    {
        spec.component_kind = "transistor";
        return spec;
    }

    if (symNameLow.find("crystal") != std::string::npos || symNameLow.find("xtal") != std::string::npos ||
        symNameLow.find("resonator") != std::string::npos || StartsWithLow(symNameLow, "osc") ||
        refPfx == "y" || refPfx == "xtal" || refPfx == "osc" ||
        (refPfx == "x" && (valLow.find("hz") != std::string::npos || IsCrystalFp(fpStemLow, fpLibLow))))
    {
        spec.component_kind = "crystal_clock";
        return spec;
    }

    if (symNameLow == "sw" || StartsWithLow(symNameLow, "sw_") ||
        symNameLow.find("switch") != std::string::npos || symNameLow.find("relay") != std::string::npos ||
        symNameLow.find("button") != std::string::npos ||
        refPfx == "sw" || refPfx == "key" || refPfx == "btn" || refPfx == "rly" || refPfx == "s")
    {
        spec.component_kind = "switch_relay";
        return spec;
    }

    if (symNameLow.find("testpoint") != std::string::npos || symNameLow == "tp" ||
        symNameLow.find("mountinghole") != std::string::npos || symNameLow == "mh" ||
        refPfx == "tp" || refPfx == "mh" || refPfx == "h")
    {
        // Leave component_kind empty for testpoints / mounting holes so mechanical/pad footprints show cleanly
        return spec;
    }

    if (StartsWithLow(symNameLow, "conn") || StartsWithLow(symNameLow, "usb") ||
        StartsWithLow(symNameLow, "pinheader") || StartsWithLow(symNameLow, "pinsocket") ||
        StartsWithLow(symNameLow, "rj45") || StartsWithLow(symNameLow, "hdmi") ||
        StartsWithLow(symNameLow, "fpc") || StartsWithLow(symNameLow, "ffc") ||
        StartsWithLow(symNameLow, "jst") || StartsWithLow(symNameLow, "molex") ||
        StartsWithLow(symNameLow, "header") || StartsWithLow(symNameLow, "jack") ||
        symNickLow.find("connector") != std::string::npos ||
        (symNickLow == "lx_sym_conn_mech" && !symNameLow.empty()) ||
        refPfx == "j" || refPfx == "cn" || refPfx == "con" || refPfx == "conn" ||
        refPfx == "usb" || refPfx == "p")
    {
        spec.component_kind = "connector";
        return spec;
    }

    if (symNickLow == "lx_sym_mcu_mpu" || symNickLow == "lx_sym_poweric" ||
        symNickLow == "lx_sym_analog_logic" ||
        symFullLow.find("mcu") != std::string::npos ||
        refPfx == "u" || refPfx == "ic")
    {
        spec.component_kind = "ic";
        return spec;
    }

    // 2. Fallback from KiCad MAIL_SYMBOL_NETLIST wildcard footprint filters (line 2)
    if (!wildcard_fp_filters.empty())
    {
        if (anyFilterStartsWith({"led_", "led*", "led-"})) { spec.component_kind = "led"; return spec; }
        if (anyFilterStartsWith({"c_", "cp_", "c*"}))      { spec.component_kind = "capacitor"; return spec; }
        if (anyFilterStartsWith({"r_", "r*"}))             { spec.component_kind = "resistor"; return spec; }
        if (anyFilterStartsWith({"l_", "fb_", "inductor"})){ spec.component_kind = "inductor"; return spec; }
        if (anyFilterStartsWith({"d_", "sod", "sma", "smb", "smc", "do-"})) { spec.component_kind = "diode"; return spec; }
        if (anyFilterStartsWith({"crystal", "xtal", "osc"})) { spec.component_kind = "crystal_clock"; return spec; }
        if (anyFilterStartsWith({"sw_", "relay"}))         { spec.component_kind = "switch_relay"; return spec; }
        if (anyFilterStartsWith({"conn", "pinheader", "pinsocket", "usb", "jst", "fpc"})) { spec.component_kind = "connector"; return spec; }
        if (anyFilterStartsWith({"soic", "sop", "ssop", "tssop", "msop", "qfn", "dfn", "qfp", "lqfp", "tqfp", "bga", "dip"}))
        {
            spec.component_kind = "ic";
            return spec;
        }
        if (anyFilterStartsWith({"sot", "to-"}))
        {
            spec.component_kind = (spec.pin_count > 0 && spec.pin_count <= 3) ? "transistor" : "ic";
            return spec;
        }
    }

    // 3. Fallback inference from current_fpid (e.g. "LX_FP_Chip:C_0402" -> "capacitor"!)
    if (!fpStemLow.empty())
    {
        if (IsLedFp(fpStemLow, fpLibLow))                  { spec.component_kind = "led"; return spec; }
        if (IsPassiveCapacitorFp(fpStemLow, fpLibLow))     { spec.component_kind = "capacitor"; return spec; }
        if (IsPassiveResistorFp(fpStemLow, fpLibLow))      { spec.component_kind = "resistor"; return spec; }
        if (IsPassiveInductorFp(fpStemLow, fpLibLow, {}))  { spec.component_kind = "inductor"; return spec; }
        if (IsDiode2PinFp(fpStemLow, fpLibLow))            { spec.component_kind = "diode"; return spec; }
        if (IsCrystalFp(fpStemLow, fpLibLow))              { spec.component_kind = "crystal_clock"; return spec; }
        if (IsSwitchRelayFp(fpStemLow, fpLibLow))          { spec.component_kind = "switch_relay"; return spec; }
        if (IsConnectorFp(fpStemLow, fpLibLow, {}, {}))    { spec.component_kind = "connector"; return spec; }
        if (StartsWithLow(fpStemLow, "sot-23-5") || StartsWithLow(fpStemLow, "sot-23-6") ||
            StartsWithLow(fpStemLow, "soic") || StartsWithLow(fpStemLow, "sop") ||
            StartsWithLow(fpStemLow, "ssop") || StartsWithLow(fpStemLow, "tssop") ||
            StartsWithLow(fpStemLow, "msop") || StartsWithLow(fpStemLow, "vssop") ||
            StartsWithLow(fpStemLow, "esop") || StartsWithLow(fpStemLow, "qfn") ||
            StartsWithLow(fpStemLow, "dfn") || StartsWithLow(fpStemLow, "wson") ||
            StartsWithLow(fpStemLow, "qfp") || StartsWithLow(fpStemLow, "lqfp") ||
            StartsWithLow(fpStemLow, "tqfp") || StartsWithLow(fpStemLow, "bga") ||
            StartsWithLow(fpStemLow, "wlcsp") || StartsWithLow(fpStemLow, "dip") ||
            fpLibLow == "lx_fp_ic_dual" || fpLibLow == "lx_fp_ic_quad")
        {
            spec.component_kind = "ic";
            return spec;
        }
        if (StartsWithLow(fpStemLow, "sot") || StartsWithLow(fpStemLow, "to-"))
        {
            spec.component_kind = "transistor";
            return spec;
        }
    }

    return spec;
}

std::string FootprintComponentKindLabelZh(std::string_view component_kind)
{
    const std::string k = ToLowerAscii(TrimAscii(component_kind));
    if (k == "capacitor")     return "电容封装";
    if (k == "resistor")      return "电阻封装";
    if (k == "inductor")      return "电感/磁珠封装";
    if (k == "led")           return "LED 封装";
    if (k == "diode")         return "二极管封装";
    if (k == "transistor")    return "晶体管封装";
    if (k == "ic")            return "芯片 IC 封装";
    if (k == "connector")     return "连接器封装";
    if (k == "crystal_clock") return "晶振封装";
    if (k == "switch_relay")  return "开关/继电器封装";
    return {};
}

bool FootprintMatchesComponentFilter(const FootprintRecord& fp, const FootprintComponentFilterSpec& spec)
{
    if (!spec.strict_enabled || spec.component_kind.empty())
    {
        return true;
    }

    // Always allow the component's exact current_fpid if non-empty so current selection isn't hidden
    if (!TrimAscii(spec.current_fpid).empty())
    {
        const std::string curLow      = ToLowerAscii(TrimAscii(spec.current_fpid));
        const std::string curItemLow  = ToLowerAscii(StripLibPrefix(curLow));
        const std::string fpIdLow     = ToLowerAscii(TrimAscii(fp.footprint_id));
        const std::string fpKicadLow  = ToLowerAscii(TrimAscii(fp.kicad_fpid));
        const std::string fpKicadItem = ToLowerAscii(StripLibPrefix(fpKicadLow));
        if (curLow == fpIdLow || curLow == fpKicadLow ||
            (!curItemLow.empty() && (curItemLow == fpIdLow || curItemLow == fpKicadItem)))
        {
            return true;
        }
    }

    const std::string stem     = CanonicalFootprintBaseStem(fp.footprint_id.empty() ? fp.kicad_fpid : fp.footprint_id);
    const std::string libLow   = ExtractLibNickLow(fp.kicad_fpid);
    const std::string famLow   = ToLowerAscii(TrimAscii(fp.package_family));
    const std::string mountLow = ToLowerAscii(TrimAscii(fp.mount_type));
    const std::string kind     = ToLowerAscii(TrimAscii(spec.component_kind));

    if (stem.empty()) return false;

    const bool isR    = IsPassiveResistorFp(stem, libLow);
    const bool isC    = IsPassiveCapacitorFp(stem, libLow);
    const bool isL    = IsPassiveInductorFp(stem, libLow, famLow);
    const bool isLed  = IsLedFp(stem, libLow);
    const bool isDio2 = IsDiode2PinFp(stem, libLow);
    const bool isMech = IsMechOrTpFp(stem, mountLow);
    const bool isXtal = IsCrystalFp(stem, libLow);
    const bool isSw   = IsSwitchRelayFp(stem, libLow);
    const bool isConn = IsConnectorFp(stem, libLow, famLow, mountLow);

    if (kind == "capacitor")
    {
        if (isR || isL || isLed || isDio2 || isMech || isXtal || isSw || isConn)
            return false;
        if (!isC)
            return false;
        if (spec.pin_count > 0 && fp.pin_count > 0 && fp.pin_count != spec.pin_count)
            return false;
        return true;
    }

    if (kind == "resistor")
    {
        if (isC || isL || isLed || isDio2 || isMech || isXtal || isSw || isConn)
            return false;
        if (!isR)
            return false;
        if (spec.pin_count > 0 && fp.pin_count > 0 && fp.pin_count != spec.pin_count)
            return false;
        return true;
    }

    if (kind == "inductor")
    {
        if (isR || isC || isLed || isDio2 || isMech || isXtal || isSw || isConn)
            return false;
        if (!isL)
            return false;
        if (spec.pin_count > 0 && fp.pin_count > 0 && fp.pin_count != spec.pin_count)
            return false;
        return true;
    }

    if (kind == "led")
    {
        if (isR || isC || isL || isDio2 || isMech || isXtal || isSw || isConn)
            return false;
        if (!isLed)
            return false;
        if (spec.pin_count > 0 && fp.pin_count > 0 && fp.pin_count != spec.pin_count)
            return false;
        return true;
    }

    if (kind == "diode")
    {
        if (isR || isC || isL || isLed || isMech || isXtal || isSw || isConn)
            return false;
        if (isDio2)
        {
            return (spec.pin_count <= 0 || fp.pin_count <= 0 || fp.pin_count == spec.pin_count);
        }
        if (spec.pin_count >= 3 &&
            (StartsWithLow(stem, "sot") || StartsWithLow(stem, "sc-70") || StartsWithLow(stem, "sc70") ||
             StartsWithLow(stem, "dfn") || StartsWithLow(stem, "udfn") || StartsWithLow(stem, "uson")))
        {
            return (fp.pin_count == spec.pin_count || fp.pin_count == spec.pin_count + 1);
        }
        return false;
    }

    if (kind == "transistor")
    {
        if (isR || isC || isL || isLed || isDio2 || isMech || isXtal || isSw || isConn)
            return false;
        if (fp.pin_count > 0 && fp.pin_count < 3)
            return false;
        const bool pkgOk =
            StartsWithLow(stem, "sot") || StartsWithLow(stem, "sc-70") || StartsWithLow(stem, "sc70") ||
            StartsWithLow(stem, "to-") || StartsWithLow(stem, "to_") ||
            StartsWithLow(stem, "dpak") || StartsWithLow(stem, "d2pak") ||
            StartsWithLow(stem, "dfn") || StartsWithLow(stem, "pqfn") ||
            StartsWithLow(stem, "tdson") || StartsWithLow(stem, "lfpack") ||
            StartsWithLow(stem, "soic-8") || stem == "so-8";
        if (!pkgOk)
            return false;
        if (spec.pin_count > 0 && fp.pin_count > 0 &&
            fp.pin_count != spec.pin_count && fp.pin_count != spec.pin_count + 1)
        {
            return false;
        }
        return true;
    }

    if (kind == "ic")
    {
        if (isR || isC || isL || isLed || isDio2 || isMech || isXtal || isSw || isConn)
            return false;
        if (fp.pin_count > 0 && fp.pin_count < 3)
            return false;
        const bool pkgOk =
            StartsWithLow(stem, "soic") || StartsWithLow(stem, "sop") || StartsWithLow(stem, "so-") ||
            StartsWithLow(stem, "ssop") || StartsWithLow(stem, "tssop") ||
            StartsWithLow(stem, "msop") || StartsWithLow(stem, "vssop") ||
            StartsWithLow(stem, "esop") || StartsWithLow(stem, "hsop") ||
            StartsWithLow(stem, "qfn") || StartsWithLow(stem, "vqfn") ||
            StartsWithLow(stem, "wqfn") || StartsWithLow(stem, "uqfn") ||
            StartsWithLow(stem, "dfn") || StartsWithLow(stem, "udfn") ||
            StartsWithLow(stem, "wson") || StartsWithLow(stem, "uson") || StartsWithLow(stem, "son") ||
            StartsWithLow(stem, "qfp") || StartsWithLow(stem, "lqfp") ||
            StartsWithLow(stem, "tqfp") || StartsWithLow(stem, "pqfp") ||
            StartsWithLow(stem, "bga") || StartsWithLow(stem, "fbga") ||
            StartsWithLow(stem, "tfbga") || StartsWithLow(stem, "lfbga") ||
            StartsWithLow(stem, "ucbga") || StartsWithLow(stem, "wlcsp") ||
            StartsWithLow(stem, "csp") || StartsWithLow(stem, "lga") ||
            StartsWithLow(stem, "dip") || StartsWithLow(stem, "pdip") || StartsWithLow(stem, "plcc") ||
            StartsWithLow(stem, "sot-23-5") || StartsWithLow(stem, "sot-23-6") ||
            StartsWithLow(stem, "sot-23-8") || StartsWithLow(stem, "sot-353") ||
            StartsWithLow(stem, "sot-363") || StartsWithLow(stem, "sot-223") ||
            StartsWithLow(stem, "sot-89") || StartsWithLow(stem, "sot-23-3") ||
            StartsWithLow(stem, "sc-70-5") || StartsWithLow(stem, "sc-70-6") ||
            StartsWithLow(stem, "to-252") || StartsWithLow(stem, "to-263") ||
            StartsWithLow(stem, "to-220") || StartsWithLow(stem, "to-92") ||
            famLow == "soic_tssop" || famLow == "qfn_qfp" ||
            libLow == "lx_fp_ic_dual" || libLow == "lx_fp_ic_quad";
        if (!pkgOk)
            return false;
        if (spec.pin_count > 0 && fp.pin_count > 0 &&
            fp.pin_count != spec.pin_count && fp.pin_count != spec.pin_count + 1)
        {
            return false;
        }
        return true;
    }

    if (kind == "connector")
    {
        if (isR || isC || isL || isLed || isDio2 || isMech || isXtal || isSw)
            return false;
        if (!isConn)
            return false;
        if (spec.pin_count > 0 && fp.pin_count > 0 &&
            (fp.pin_count < spec.pin_count || fp.pin_count > spec.pin_count + 4))
        {
            return false;
        }
        return true;
    }

    if (kind == "crystal_clock")
    {
        if (isR || isC || isL || isLed || isDio2 || isMech || isSw || isConn)
            return false;
        if (!isXtal)
            return false;
        if (spec.pin_count > 0 && fp.pin_count > 0 && fp.pin_count != spec.pin_count)
            return false;
        return true;
    }

    if (kind == "switch_relay")
    {
        if (isR || isC || isL || isLed || isDio2 || isMech || isXtal || isConn)
            return false;
        if (!isSw)
            return false;
        if (spec.pin_count > 0 && fp.pin_count > 0)
        {
            if (spec.pin_count == 2)
            {
                if (fp.pin_count != 2 && fp.pin_count != 4 && fp.pin_count != 6)
                    return false;
            }
            else if (fp.pin_count != spec.pin_count && fp.pin_count != spec.pin_count + 2)
            {
                return false;
            }
        }
        return true;
    }

    return true;
}

std::vector<SymbolRecord> PartsDatabase::QuerySymbols(const SymbolFilterQuery& q) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return querySymbolsLocked(q);
}

std::vector<SymbolRecord> PartsDatabase::querySymbolsLocked(const SymbolFilterQuery& q) const
{
    const auto tokens = SplitSearchTokens(q.search_query);
    const std::string qCatLow = ToLowerAscii(TrimAscii(q.category));
    const std::string qSrcLow = ToLowerAscii(TrimAscii(q.source_kind));
    const std::string qVerLow = ToLowerAscii(TrimAscii(q.verify_status));
    const std::string qSort   = ToLowerAscii(TrimAscii(q.sort_mode));

    std::vector<SymbolRecord> out;
    out.reserve(m_symbols.size());
    for (const auto& s : m_symbols)
    {
        if (!qCatLow.empty())
        {
            if (qCatLow == "user")
            {
                if (s.source_kind == "builtin") continue;
            }
            else
            {
                const std::string sCat = ToLowerAscii(s.category);
                bool match = (sCat == qCatLow);
                if (!match && qCatLow == "connector" &&
                    (sCat == "connector_mech" || sCat == "crystal_clock" || sCat == "switch_relay" ||
                     sCat == "rf_antenna" || sCat == "motor_audio"))
                {
                    match = true;
                }
                if (!match && qCatLow == "passive" && (sCat == "resistor" || sCat == "capacitor" || sCat == "inductor")) match = true;
                if (!match) continue;
            }
        }
        if (!qSrcLow.empty() && ToLowerAscii(s.source_kind) != qSrcLow) continue;
        if (!qVerLow.empty() && ToLowerAscii(s.verify_status.empty() ? "verified" : s.verify_status) != qVerLow) continue;
        if (q.multi_unit_only && s.unit_count <= 1) continue;
        if (!tokens.empty())
        {
            const std::string hay = ToLowerAscii(
                s.symbol_id + " " + s.lib_nick + " " + s.symbol_name + " " + s.display_name + " " +
                s.category + " " + s.archetype + " " + s.reference_prefix + " " +
                s.default_footprint_id + " " + s.description + " " + s.keywords);
            if (!ContainsAllTokens(hay, tokens)) continue;
        }
        out.push_back(s);
    }

    if (qSort == "recent")
    {
        std::stable_sort(out.begin(), out.end(), [](const SymbolRecord& a, const SymbolRecord& b) {
            if (a.updated_at_epoch != b.updated_at_epoch) return a.updated_at_epoch > b.updated_at_epoch;
            return a.symbol_name < b.symbol_name;
        });
    }
    else if (qSort == "pins_asc")
    {
        std::stable_sort(out.begin(), out.end(), [](const SymbolRecord& a, const SymbolRecord& b) {
            if (a.pin_count != b.pin_count) return a.pin_count < b.pin_count;
            return a.symbol_name < b.symbol_name;
        });
    }
    return out;
}

const SymbolRecord* PartsDatabase::FindSymbol(std::string_view symbol_id_or_name) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findSymbolLocked(symbol_id_or_name);
}

const SymbolRecord* PartsDatabase::findSymbolLocked(std::string_view symbol_id_or_name) const
{
    const std::string q = TrimAscii(symbol_id_or_name);
    if (q.empty()) return nullptr;
    const std::string qLow  = ToLowerAscii(q);
    const std::string qItem = ToLowerAscii(StripLibPrefix(q));
    for (const auto& s : m_symbols)
    {
        if (ToLowerAscii(s.symbol_id) == qLow) return &s;
    }
    for (const auto& s : m_symbols)
    {
        if (ToLowerAscii(s.symbol_name) == qItem) return &s;
    }
    return nullptr;
}

std::vector<PartRecord> PartsDatabase::FindPartsForSymbol(std::string_view symbol_id_or_name) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    PartFilterQuery q;
    q.symbol_lib_id = std::string(symbol_id_or_name);
    return queryPartsLocked(q);
}

void PartsDatabase::ensureReuseCacheLocked() const
{
    std::lock_guard<std::mutex> clk(m_reuseCacheMutex);
    if (!m_reuseCacheDirty &&
        m_cachedPartsCountSnapshot == m_parts.size() &&
        m_cachedFootprintsCountSnapshot == m_footprints.size() &&
        m_cachedAlternatesCountSnapshot == m_alternates.size())
    {
        return;
    }

    m_cachedFpReuseCounts.clear();
    m_cachedSymReuseCounts.clear();
    m_cachedAltCounts.clear();
    m_cachedFpLookupToCanonicalBase.clear();
    m_cachedLegacyEmptyFpPartIndices.clear();

    m_cachedFpReuseCounts.reserve(m_footprints.size() + 32);
    m_cachedSymReuseCounts.reserve(m_symbols.size() + 32);
    m_cachedAltCounts.reserve(m_parts.size() + 16);
    m_cachedFpLookupToCanonicalBase.reserve(m_footprints.size() * 2 + 32);

    for (const auto& f : m_footprints)
    {
        const std::string base = CanonicalFootprintBaseStem(
            f.footprint_id.empty() ? f.kicad_fpid : f.footprint_id);
        if (base.empty()) continue;
        if (!f.footprint_id.empty())
        {
            m_cachedFpLookupToCanonicalBase[ToLowerAscii(TrimAscii(f.footprint_id))] = base;
        }
        if (!f.kicad_fpid.empty())
        {
            m_cachedFpLookupToCanonicalBase[ToLowerAscii(TrimAscii(f.kicad_fpid))] = base;
        }
    }

    for (std::size_t i = 0; i < m_parts.size(); ++i)
    {
        const auto& p = m_parts[i];

        const std::string pSymItem = ToLowerAscii(StripLibPrefix(TrimAscii(p.symbol_lib_id)));
        if (!pSymItem.empty())
        {
            ++m_cachedSymReuseCounts[pSymItem];
        }

        const std::string pFpTrim = TrimAscii(p.footprint_id);
        if (!pFpTrim.empty())
        {
            const std::string pBase = CanonicalFootprintBaseStem(pFpTrim);
            if (!pBase.empty())
            {
                ++m_cachedFpReuseCounts[pBase];
            }
        }
        else if (!TrimAscii(p.package_code).empty())
        {
            m_cachedLegacyEmptyFpPartIndices.push_back(i);
        }
    }

    for (const auto& a : m_alternates)
    {
        const std::string pidLow = ToLowerAscii(TrimAscii(a.part_id));
        if (!pidLow.empty())
        {
            ++m_cachedAltCounts[pidLow];
        }
    }

    m_cachedPartsCountSnapshot      = m_parts.size();
    m_cachedFootprintsCountSnapshot = m_footprints.size();
    m_cachedAlternatesCountSnapshot = m_alternates.size();
    m_reuseCacheDirty               = false;
}

int PartsDatabase::CountPartsUsingSymbol(std::string_view symbol_id_or_name) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    const std::string qItem = ToLowerAscii(StripLibPrefix(TrimAscii(symbol_id_or_name)));
    if (qItem.empty()) return 0;
    ensureReuseCacheLocked();
    std::lock_guard<std::mutex> clk(m_reuseCacheMutex);
    const auto it = m_cachedSymReuseCounts.find(qItem);
    return (it != m_cachedSymReuseCounts.end()) ? it->second : 0;
}

int PartsDatabase::CountPartsUsingFootprint(std::string_view footprint_id_or_code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    const std::string qLow = ToLowerAscii(TrimAscii(footprint_id_or_code));
    if (qLow.empty()) return 0;

    ensureReuseCacheLocked();
    std::string                 targetBase;
    int                         cnt = 0;
    std::vector<std::size_t>    legacyIndices;
    {
        std::lock_guard<std::mutex> clk(m_reuseCacheMutex);
        if (const auto fpIt = m_cachedFpLookupToCanonicalBase.find(qLow);
            fpIt != m_cachedFpLookupToCanonicalBase.end())
        {
            targetBase = fpIt->second;
        }
        else
        {
            targetBase = CanonicalFootprintBaseStem(qLow);
        }
        if (targetBase.empty()) return 0;

        if (const auto cIt = m_cachedFpReuseCounts.find(targetBase);
            cIt != m_cachedFpReuseCounts.end())
        {
            cnt = cIt->second;
        }
        legacyIndices = m_cachedLegacyEmptyFpPartIndices;
    }

    for (const std::size_t idx : legacyIndices)
    {
        if (idx < m_parts.size() && PartUsesCanonicalFootprint(m_parts[idx], targetBase))
        {
            ++cnt;
        }
    }
    return cnt;
}

std::vector<FootprintRecord> PartsDatabase::QueryFootprints(const FootprintFilterQuery& q) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return queryFootprintsLocked(q);
}

std::vector<FootprintRecord> PartsDatabase::queryFootprintsLocked(const FootprintFilterQuery& q) const
{
    const auto tokens = SplitSearchTokens(q.search_query);
    const std::string qVerLow = ToLowerAscii(TrimAscii(q.verify_status));
    const std::string qSort   = ToLowerAscii(TrimAscii(q.sort_mode));
    std::vector<FootprintRecord> out;
    out.reserve(m_footprints.size());

    for (const auto& f : m_footprints)
    {
        if (!FootprintMatchesComponentFilter(f, q.comp_filter))
        {
            continue;
        }
        if (!q.mount_type.empty() && ToLowerAscii(f.mount_type) != ToLowerAscii(q.mount_type))
        {
            continue;
        }
        if (!q.package_family.empty() &&
            NormalizeFootprintFamilyDb(f.package_family) != NormalizeFootprintFamilyDb(q.package_family))
        {
            continue;
        }
        if (q.exact_pin_count > 0 && f.pin_count != q.exact_pin_count)
        {
            continue;
        }
        if (q.min_pin_count > 0 && f.pin_count < q.min_pin_count)
        {
            continue;
        }
        if (q.max_pin_count > 0 && f.pin_count > q.max_pin_count)
        {
            continue;
        }
        if (q.pitch_mm > 0.05 && std::abs(f.pitch_mm - q.pitch_mm) > 0.04)
        {
            continue;
        }
        if (q.max_height_mm > 0.0 && (f.body_z_mm <= 0.0 || f.body_z_mm > q.max_height_mm + 1e-4))
        {
            continue;
        }
        if (q.global_only && ToLowerAscii(f.source_kind) == "project")
        {
            continue;
        }
        if (!q.source_kind.empty() && ToLowerAscii(f.source_kind) != ToLowerAscii(q.source_kind))
        {
            continue;
        }
        if (!qVerLow.empty() && ToLowerAscii(f.verify_status.empty() ? "verified" : f.verify_status) != qVerLow)
        {
            continue;
        }
        const std::string qDens = ToLowerAscii(TrimAscii(q.density_tier));
        const std::string fDens = ToLowerAscii(f.density_tier.empty() ? ExtractFootprintDensityTier(f.footprint_id) : f.density_tier);
        if (qDens.empty())
        {
            // Default listing shows standard (N) footprints to avoid doubling every row; pass "ALL" or "HD" to inspect high-density variants
            if (fDens != "n" && q.search_query.find("hd") == std::string::npos && q.search_query.find("HD") == std::string::npos)
            {
                continue;
            }
        }
        else if (qDens != "all" && fDens != qDens)
        {
            continue;
        }
        if (q.has_3d_only && f.model_3d_path.empty() && f.source_kind != "builtin")
        {
            continue;
        }
        if (!tokens.empty())
        {
            const std::string hay = ToLowerAscii(
                f.footprint_id + " " + f.standard_code + " " + f.display_name + " " +
                f.package_family + " " + f.mount_type + " " + f.keywords + " " +
                f.description + " " + f.kicad_fpid + " " + f.density_tier + " " + f.aliases_json);
            if (!ContainsAllTokens(hay, tokens))
            {
                continue;
            }
        }
        out.push_back(f);
    }

    if (qSort == "recent")
    {
        std::stable_sort(out.begin(), out.end(), [](const FootprintRecord& a, const FootprintRecord& b) {
            if (a.updated_at_epoch != b.updated_at_epoch) return a.updated_at_epoch > b.updated_at_epoch;
            return a.footprint_id < b.footprint_id;
        });
    }
    else if (qSort == "pins_asc")
    {
        std::stable_sort(out.begin(), out.end(), [](const FootprintRecord& a, const FootprintRecord& b) {
            if (a.pin_count != b.pin_count) return a.pin_count < b.pin_count;
            return a.footprint_id < b.footprint_id;
        });
    }
    else if (qSort == "height_asc")
    {
        std::stable_sort(out.begin(), out.end(), [](const FootprintRecord& a, const FootprintRecord& b) {
            const double ha = (a.body_z_mm > 0.0) ? a.body_z_mm : 1e9;
            const double hb = (b.body_z_mm > 0.0) ? b.body_z_mm : 1e9;
            if (std::abs(ha - hb) > 1e-4) return ha < hb;
            return a.footprint_id < b.footprint_id;
        });
    }
    return out;
}

std::vector<PartRecord> PartsDatabase::QueryParts(const PartFilterQuery& q) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return queryPartsLocked(q);
}

bool PartsDatabase::partMatchesCategoryTreeLocked(const PartRecord& p, std::string_view cat_code_lower) const
{
    if (cat_code_lower.empty()) return true;
    const std::string pCat = ToLowerAscii(p.category);
    const std::string pSub = ToLowerAscii(p.subcategory);
    if (pCat == cat_code_lower || pSub == cat_code_lower) return true;
    const std::string prefix = std::string(cat_code_lower) + "/";
    if (pCat.rfind(prefix, 0) == 0 || pSub.rfind(prefix, 0) == 0) return true;

    // Also match any descendant category in `m_categories` whose parent_code == cat_code_lower
    for (const auto& c : m_categories)
    {
        if (ToLowerAscii(c.parent_code) == cat_code_lower)
        {
            const std::string cLow = ToLowerAscii(c.code);
            if (pCat == cLow || pSub == cLow) return true;
        }
    }

    // Backward compatibility with legacy category filters
    if (cat_code_lower == "basic")
        return (pCat == "resistor" || pCat == "capacitor" || pCat == "inductor");
    if (cat_code_lower == "mos_bjt" || cat_code_lower == "diode_protection")
        return (pCat == "discrete");
    if (cat_code_lower == "connector")
        return (pCat == "connector_mech");
    if (cat_code_lower == "crystal_osc" || cat_code_lower == "crystal")
        return (pCat == "crystal_clock");
    return false;
}

std::vector<PartRecord> PartsDatabase::queryPartsLocked(const PartFilterQuery& q) const
{
    const auto tokens         = SplitSearchTokens(q.search_query);
    const std::string pkgNorm = NormalizePackageToken(StripFootprintDensitySuffix(q.package_code));
    const std::string qCatLow = ToLowerAscii(TrimAscii(q.category));
    const std::string qTagLow = ToLowerAscii(TrimAscii(q.spec_tag));
    const std::string qVerLow = ToLowerAscii(TrimAscii(q.verify_status));
    const std::string qSrcLow = ToLowerAscii(TrimAscii(q.sync_source));
    const std::string qVinLow = ToLowerAscii(TrimAscii(q.vin_filter));
    const std::string qVoutLow = ToLowerAscii(TrimAscii(q.vout_filter));
    const std::string qSort   = ToLowerAscii(TrimAscii(q.sort_mode));

    auto vinRangeCoversFilter = [](const std::string& vinRange, const std::string& filterLow) -> bool
    {
        if (filterLow.empty()) return true;
        const std::string vrLow = ToLowerAscii(vinRange);
        if (vrLow.empty()) return false;
        if (vrLow.find(filterLow) != std::string::npos) return true;

        // Parse numeric rail target like "5v", "12v", "24v", "36v" and test against "4.5~17v"
        char* endPtr = nullptr;
        const double targetV = std::strtod(filterLow.c_str(), &endPtr);
        if (!endPtr || endPtr == filterLow.c_str() || targetV <= 0.0) return false;

        double vMin = 0.0, vMax = 0.0;
        char* p1 = nullptr;
        vMin = std::strtod(vrLow.c_str(), &p1);
        if (!p1 || p1 == vrLow.c_str()) return false;
        while (*p1 && (*p1 == '~' || *p1 == '-' || *p1 == ' ' || *p1 == 'v')) ++p1;
        char* p2 = nullptr;
        vMax = std::strtod(p1, &p2);
        if (!p2 || p2 == p1) vMax = vMin;
        return (vMin <= targetV + 0.05 && targetV <= vMax + 0.05);
    };

    // Pre-index alternate vendor searchable strings per part_id when search query is non-empty
    std::map<std::string, std::string> altSearchByPart;
    if (!tokens.empty() && !m_alternates.empty())
    {
        for (const auto& a : m_alternates)
        {
            std::string& buf = altSearchByPart[ToLowerAscii(a.part_id)];
            buf += " " + a.manufacturer + " " + a.mpn + " " + a.lcsc_part;
        }
    }

    struct ScoredPart
    {
        int         score = 0;
        std::size_t idx   = 0;
    };
    std::vector<ScoredPart> scored;
    scored.reserve(m_parts.size());

    for (std::size_t i = 0; i < m_parts.size(); ++i)
    {
        const auto& p = m_parts[i];
        if (!qCatLow.empty() && !partMatchesCategoryTreeLocked(p, qCatLow)) continue;
        if (!q.symbol_lib_id.empty())
        {
            const std::string qSymLow  = ToLowerAscii(TrimAscii(q.symbol_lib_id));
            const std::string qSymItem = ToLowerAscii(StripLibPrefix(qSymLow));
            const std::string pSymLow  = ToLowerAscii(TrimAscii(p.symbol_lib_id));
            const std::string pSymItem = ToLowerAscii(StripLibPrefix(pSymLow));
            if (pSymLow != qSymLow && pSymItem != qSymItem)
            {
                continue;
            }
        }
        if (!q.footprint_id.empty())
        {
            if (!PartUsesCanonicalFootprint(p, q.footprint_id))
            {
                continue;
            }
        }
        if (!pkgNorm.empty())
        {
            const std::string qPkgRawLow = ToLowerAscii(TrimAscii(q.package_code));
            const bool rawMatch = (!qPkgRawLow.empty() &&
                                   (ToLowerAscii(p.package_code) == qPkgRawLow ||
                                    ToLowerAscii(StripLibPrefix(p.footprint_id)) == qPkgRawLow));
            const bool normMatch = (NormalizePackageToken(p.package_code) == pkgNorm ||
                                    NormalizePackageToken(p.footprint_id) == pkgNorm);
            if (!rawMatch && !normMatch)
            {
                continue;
            }
        }
        if (q.jlcpcb_basic_only && ToLowerAscii(p.jlcpcb_class) != "basic")
        {
            continue;
        }
        if (q.favorites_only && !p.is_favorite)
        {
            continue;
        }
        if (q.favorites_or_custom_only && !p.is_favorite && !p.is_user_custom)
        {
            continue;
        }
        // Category-specific numeric & attribute filters
        if (q.min_voltage_v > 0.0 && p.voltage_rating_v + 1e-6 < q.min_voltage_v) continue;
        if (q.exact_voltage_v > 0.0)
        {
            const double tolV = std::max(0.15, q.exact_voltage_v * 0.05);
            if (p.voltage_rating_v <= 0.0 || std::abs(p.voltage_rating_v - q.exact_voltage_v) > tolV)
            {
                continue;
            }
        }
        if (!q.primary_value_filter.empty())
        {
            const std::string qValRaw  = TrimAscii(q.primary_value_filter);
            const std::string qValLow  = ToLowerAscii(qValRaw);
            const std::string qValNorm = NormalizeComponentValueToken(qValRaw);
            const std::string pValNorm = NormalizeComponentValueToken(p.value);
            const std::string pValLow  = ToLowerAscii(TrimAscii(p.value));
            const bool        exactPassive = (!qValNorm.empty() && !pValNorm.empty() && pValNorm == qValNorm);
            bool              matchedVal   = exactPassive || (!qValLow.empty() && pValLow == qValLow);
            if (!matchedVal && ParsePhysicalValueSortKey(qValRaw) >= 1e29)
            {
                // Non-numeric IC/model value (e.g. "AMS1117", "STM32F103", "AO3400") -> substring match
                const std::string hay = ToLowerAscii(p.value + " " + p.mpn + " " + p.title);
                matchedVal            = (hay.find(qValLow) != std::string::npos);
            }
            if (!matchedVal) continue;
        }
        if (q.min_current_a > 0.0 && p.current_rating_a + 1e-6 < q.min_current_a) continue;
        if (q.max_dcr_or_rds_mohm > 0.0 && (p.dcr_or_rds_mohm <= 0.0 || p.dcr_or_rds_mohm > q.max_dcr_or_rds_mohm + 1e-6)) continue;
        if (q.min_efficiency_pct > 0.0 && p.efficiency_pct + 1e-6 < q.min_efficiency_pct) continue;
        if (q.max_tolerance_pct > 0.0 && (p.tolerance_pct <= 0.0 || p.tolerance_pct > q.max_tolerance_pct + 1e-6)) continue;
        if (q.min_temp_max_c > 0 && p.temp_max_c < q.min_temp_max_c) continue;
        if (q.max_height_mm > 0.0 && (p.height_mm <= 0.0 || p.height_mm > q.max_height_mm + 1e-4)) continue;
        if (!qVinLow.empty() && !vinRangeCoversFilter(p.vin_range, qVinLow)) continue;
        if (!qVoutLow.empty())
        {
            const std::string voLow = ToLowerAscii(p.vout_range + " " + p.specs);
            if (qVoutLow == "\xE5\x8F\xAF\xE8\xB0\x83" || qVoutLow == "adj")
            {
                if (voLow.find('~') == std::string::npos && voLow.find("adj") == std::string::npos) continue;
            }
            else if (voLow.find(qVoutLow) == std::string::npos)
            {
                continue;
            }
        }
        if (q.max_ripple_mv > 0.0 && (p.ripple_mv <= 0.0 || p.ripple_mv > q.max_ripple_mv + 1e-4)) continue;
        if (!qVerLow.empty() && ToLowerAscii(p.verify_status.empty() ? "verified" : p.verify_status) != qVerLow) continue;
        if (!qSrcLow.empty() && ToLowerAscii(p.sync_source.empty() ? "builtin" : p.sync_source) != qSrcLow) continue;
        if (!qTagLow.empty())
        {
            const std::string pTagHay = ToLowerAscii(p.spec_tag + " " + p.specs + " " + p.params_json + " " + p.subcategory);
            if (pTagHay.find(qTagLow) == std::string::npos) continue;
        }
        if (q.in_stock_only && p.lcsc_stock == 0) continue;

        if (!q.extra_facet_filters.empty())
        {
            nlohmann::json exObj = nlohmann::json::object();
            if (!p.extra_specs_json.empty())
            {
                auto parsed = nlohmann::json::parse(p.extra_specs_json, nullptr, false);
                if (parsed.is_object()) exObj = std::move(parsed);
            }
            if (!p.params_json.empty())
            {
                auto parsed = nlohmann::json::parse(p.params_json, nullptr, false);
                if (parsed.is_object())
                {
                    for (auto it = parsed.begin(); it != parsed.end(); ++it)
                        if (!exObj.contains(it.key())) exObj[it.key()] = it.value();
                }
            }
            bool extraOk = true;
            for (const auto& [fk, fv] : q.extra_facet_filters)
            {
                if (fk.empty() || fv.empty()) continue;
                const auto it = exObj.find(fk);
                if (it == exObj.end()) { extraOk = false; break; }
                const std::string actual = it->is_string() ? it->get<std::string>() : it->dump();
                if (ToLowerAscii(actual).find(ToLowerAscii(fv)) == std::string::npos)
                {
                    extraOk = false;
                    break;
                }
            }
            if (!extraOk) continue;
        }

        int rank = 0;
        if (!tokens.empty())
        {
            std::string hay = ToLowerAscii(
                p.part_id + " " + p.title + " " + p.symbol_lib_id + " " + p.value + " " +
                p.footprint_id + " " + p.package_code + " " + p.mpn + " " + p.manufacturer + " " +
                p.lcsc_part + " " + p.specs + " " + p.keywords + " " + p.spec_tag + " " +
                p.params_json + " " + p.vin_range + " " + p.vout_range + " " + p.extra_specs_json);
            if (auto ait = altSearchByPart.find(ToLowerAscii(p.part_id)); ait != altSearchByPart.end())
            {
                hay += ToLowerAscii(ait->second);
            }
            const std::string valNorm = NormalizeComponentValueToken(p.value);
            if (!valNorm.empty()) hay += " " + valNorm;

            bool allMatched = true;
            for (const auto& tok : tokens)
            {
                if (hay.find(tok) != std::string::npos) continue;
                const std::string tokNorm = NormalizeComponentValueToken(tok);
                if (!tokNorm.empty() && tokNorm != tok && hay.find(tokNorm) != std::string::npos) continue;
                allMatched = false;
                break;
            }
            if (!allMatched) continue;

            const std::string qFull     = ToLowerAscii(TrimAscii(q.search_query));
            const std::string qFullNorm = NormalizeComponentValueToken(qFull);
            if (ToLowerAscii(p.lcsc_part) == qFull || ToLowerAscii(p.mpn) == qFull) rank += 200;
            else if (ToLowerAscii(p.value) == qFull || (!qFullNorm.empty() && valNorm == qFullNorm)) rank += 120;
        }
        if (p.is_favorite) rank += 30;
        if (p.is_user_custom) rank += 15;
        if (ToLowerAscii(p.jlcpcb_class) == "basic") rank += 10;
        if (p.lcsc_stock > 0) rank += 5;

        scored.push_back({rank, i});
    }

    if (qSort == "recent")
    {
        std::stable_sort(scored.begin(), scored.end(), [&](const ScoredPart& a, const ScoredPart& b) {
            const auto& pa = m_parts[a.idx];
            const auto& pb = m_parts[b.idx];
            if (pa.updated_at_epoch != pb.updated_at_epoch) return pa.updated_at_epoch > pb.updated_at_epoch;
            return a.score > b.score;
        });
    }
    else if (qSort == "height_asc")
    {
        std::stable_sort(scored.begin(), scored.end(), [&](const ScoredPart& a, const ScoredPart& b) {
            const double ha = (m_parts[a.idx].height_mm > 0.0) ? m_parts[a.idx].height_mm : 1e9;
            const double hb = (m_parts[b.idx].height_mm > 0.0) ? m_parts[b.idx].height_mm : 1e9;
            if (std::abs(ha - hb) > 1e-4) return ha < hb;
            return m_parts[a.idx].part_id < m_parts[b.idx].part_id;
        });
    }
    else if (qSort == "value_asc")
    {
        std::stable_sort(scored.begin(), scored.end(), [&](const ScoredPart& a, const ScoredPart& b) {
            const double va = ParsePhysicalValueSortKey(m_parts[a.idx].value);
            const double vb = ParsePhysicalValueSortKey(m_parts[b.idx].value);
            if (std::abs(va - vb) > 1e-18) return va < vb;
            return m_parts[a.idx].value < m_parts[b.idx].value;
        });
    }
    else if (qSort == "stock_desc")
    {
        std::stable_sort(scored.begin(), scored.end(), [&](const ScoredPart& a, const ScoredPart& b) {
            if (m_parts[a.idx].lcsc_stock != m_parts[b.idx].lcsc_stock)
                return m_parts[a.idx].lcsc_stock > m_parts[b.idx].lcsc_stock;
            return m_parts[a.idx].part_id < m_parts[b.idx].part_id;
        });
    }
    else if (!tokens.empty())
    {
        std::stable_sort(scored.begin(), scored.end(),
                         [](const ScoredPart& a, const ScoredPart& b) { return a.score > b.score; });
    }

    std::vector<PartRecord> out;
    out.reserve(scored.size());
    for (const auto& sp : scored)
    {
        out.push_back(m_parts[sp.idx]);
    }
    return out;
}

std::vector<PartRecord> PartsDatabase::FindPartsForFootprint(std::string_view footprint_id_or_code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    const std::string qTrim = TrimAscii(footprint_id_or_code);
    if (qTrim.empty()) return {};

    ensureReuseCacheLocked();
    PartFilterQuery q;
    {
        std::lock_guard<std::mutex> clk(m_reuseCacheMutex);
        const std::string qLow = ToLowerAscii(qTrim);
        if (const auto fpIt = m_cachedFpLookupToCanonicalBase.find(qLow);
            fpIt != m_cachedFpLookupToCanonicalBase.end())
        {
            q.footprint_id = fpIt->second;
        }
        else
        {
            q.footprint_id = qTrim;
        }
    }
    return queryPartsLocked(q);
}

const FootprintRecord* PartsDatabase::FindFootprint(std::string_view id_or_fpid_or_code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findFootprintLocked(id_or_fpid_or_code);
}

std::optional<FootprintRecord> PartsDatabase::FindFootprintCopy(std::string_view id_or_fpid_or_code) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    if (const FootprintRecord* p = findFootprintLocked(id_or_fpid_or_code))
    {
        return *p;
    }
    return std::nullopt;
}

const FootprintRecord* PartsDatabase::findFootprintLocked(std::string_view id_or_fpid_or_code) const
{
    const std::string q    = TrimAscii(id_or_fpid_or_code);
    if (q.empty())
    {
        return nullptr;
    }
    const std::string qLow  = ToLowerAscii(q);
    const std::string qItem = ToLowerAscii(StripLibPrefix(q));
    const std::string qDens = ExtractFootprintDensityTier(q);

    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.footprint_id) == qLow || ToLowerAscii(f.kicad_fpid) == qLow)
        {
            return &f;
        }
    }
    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.footprint_id) == qItem || ToLowerAscii(StripLibPrefix(f.kicad_fpid)) == qItem)
        {
            return &f;
        }
    }
    // Try canonical standardized footprint name mapping (supports KiCad/Altium/EasyEDA aliases)
    const auto stdNorm = NormalizeFootprintNameToLixteenStandard(q);
    const std::string stdFullLow = ToLowerAscii(stdNorm.full_fpid);
    const std::string stdNameLow = ToLowerAscii(stdNorm.fp_name);
    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.kicad_fpid) == stdFullLow || ToLowerAscii(f.footprint_id) == stdNameLow)
        {
            return &f;
        }
    }
    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.standard_code) == qItem &&
            (qDens == "N" || ToLowerAscii(f.density_tier) == ToLowerAscii(qDens)))
        {
            return &f;
        }
    }
    const std::string qPkg = NormalizePackageToken(StripFootprintDensitySuffix(q));
    for (const auto& f : m_footprints)
    {
        if (!qPkg.empty() && ToLowerAscii(f.standard_code) == qPkg &&
            ToLowerAscii(f.density_tier) == ToLowerAscii(qDens))
        {
            return &f;
        }
    }
    for (const auto& f : m_footprints)
    {
        if (!qPkg.empty() && ToLowerAscii(f.standard_code) == qPkg)
        {
            return &f;
        }
    }
    return nullptr;
}

const FootprintRecord* PartsDatabase::FindFootprintByGeometryFingerprint(std::string_view fingerprint) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findFootprintByGeometryFingerprintLocked(fingerprint);
}

std::optional<FootprintRecord> PartsDatabase::FindFootprintByGeometryFingerprintCopy(std::string_view fingerprint) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    if (const FootprintRecord* p = findFootprintByGeometryFingerprintLocked(fingerprint))
    {
        return *p;
    }
    return std::nullopt;
}

const FootprintRecord* PartsDatabase::findFootprintByGeometryFingerprintLocked(std::string_view fingerprint) const
{
    const std::string q = ToLowerAscii(TrimAscii(fingerprint));
    if (q.empty()) return nullptr;
    for (const auto& f : m_footprints)
    {
        if (f.density_tier == "N" && ToLowerAscii(f.geom_fingerprint) == q) return &f;
    }
    for (const auto& f : m_footprints)
    {
        if (ToLowerAscii(f.geom_fingerprint) == q) return &f;
    }
    return nullptr;
}

const PartRecord* PartsDatabase::FindPartByLcscOrMpn(std::string_view lcsc, std::string_view mpn) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findPartByLcscOrMpnLocked(lcsc, mpn);
}

std::optional<PartRecord> PartsDatabase::FindPartByLcscOrMpnCopy(std::string_view lcsc, std::string_view mpn) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    if (const PartRecord* p = findPartByLcscOrMpnLocked(lcsc, mpn))
    {
        return *p;
    }
    return std::nullopt;
}

const PartRecord* PartsDatabase::findPartByLcscOrMpnLocked(std::string_view lcsc, std::string_view mpn) const
{
    const std::string l = ToLowerAscii(TrimAscii(lcsc));
    const std::string m = ToLowerAscii(TrimAscii(mpn));
    if (!l.empty())
    {
        for (const auto& p : m_parts)
        {
            if (ToLowerAscii(TrimAscii(p.lcsc_part)) == l) return &p;
        }
        for (const auto& a : m_alternates)
        {
            if (ToLowerAscii(TrimAscii(a.lcsc_part)) == l)
            {
                if (const PartRecord* p = findPartLocked(a.part_id)) return p;
            }
        }
    }
    if (!m.empty())
    {
        for (const auto& p : m_parts)
        {
            if (ToLowerAscii(TrimAscii(p.mpn)) == m) return &p;
        }
        for (const auto& a : m_alternates)
        {
            if (ToLowerAscii(TrimAscii(a.mpn)) == m)
            {
                if (const PartRecord* p = findPartLocked(a.part_id)) return p;
            }
        }
    }
    return nullptr;
}

const PartRecord* PartsDatabase::FindPart(std::string_view part_id) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return findPartLocked(part_id);
}

std::optional<PartRecord> PartsDatabase::FindPartCopy(std::string_view part_id) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    if (const PartRecord* p = findPartLocked(part_id))
    {
        return *p;
    }
    return std::nullopt;
}

const PartRecord* PartsDatabase::findPartLocked(std::string_view part_id) const
{
    const std::string low = ToLowerAscii(TrimAscii(part_id));
    for (const auto& p : m_parts)
    {
        if (ToLowerAscii(p.part_id) == low)
        {
            return &p;
        }
    }
    return nullptr;
}

const PartRecord* PartsDatabase::MatchBestPart(std::string_view ref_or_lib,
                                               std::string_view value,
                                               std::string_view footprint,
                                               std::string_view lcsc,
                                               std::string_view mpn) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return matchBestPartLocked(ref_or_lib, value, footprint, lcsc, mpn);
}

const PartRecord* PartsDatabase::matchBestPartLocked(std::string_view ref_or_lib,
                                                     std::string_view value,
                                                     std::string_view footprint,
                                                     std::string_view lcsc,
                                                     std::string_view mpn) const
{
    const ParsedComponentSpec parsed   = ParseComponentValueAndSpecs(ref_or_lib, value, footprint, "");
    const std::string         valNorm  = !parsed.primary_value_norm.empty()
                                             ? parsed.primary_value_norm
                                             : NormalizeComponentValueToken(value);
    const std::string         pkgNorm  = !parsed.package_code.empty()
                                             ? parsed.package_code
                                             : NormalizePackageToken(StripFootprintDensitySuffix(footprint));
    const std::string         pfx      = ExtractRefPrefix(ref_or_lib);
    const std::string         itemLow  = ToLowerAscii(StripLibPrefix(ref_or_lib));

    const std::string lcscLow = ToLowerAscii(TrimAscii(lcsc));
    const std::string mpnLow  = ToLowerAscii(TrimAscii(mpn));
    if (!lcscLow.empty() || !mpnLow.empty())
    {
        // When multiple logical parts share the same physical 0R SKU (e.g. RES_0603_0R vs RES_JMP_0603_0R),
        // prefer the candidate whose normalized package matches the requested footprint/package.
        if (!pkgNorm.empty())
        {
            auto matchesPkgAndSku = [&](const PartRecord& p) -> bool
            {
                const std::string pPkg = NormalizePackageToken(StripFootprintDensitySuffix(
                    p.package_code.empty() ? p.footprint_id : p.package_code));
                if (pPkg != pkgNorm) return false;
                if (!lcscLow.empty() && ToLowerAscii(TrimAscii(p.lcsc_part)) == lcscLow) return true;
                if (!mpnLow.empty() && ToLowerAscii(TrimAscii(p.mpn)) == mpnLow) return true;
                return false;
            };
            for (const auto& p : m_parts)
            {
                if (matchesPkgAndSku(p)) return &p;
            }
            for (const auto& a : m_alternates)
            {
                const bool skuHit = (!lcscLow.empty() && ToLowerAscii(TrimAscii(a.lcsc_part)) == lcscLow) ||
                                    (!mpnLow.empty() && ToLowerAscii(TrimAscii(a.mpn)) == mpnLow);
                if (!skuHit) continue;
                if (const PartRecord* p = findPartLocked(a.part_id))
                {
                    const std::string pPkg = NormalizePackageToken(StripFootprintDensitySuffix(
                        p->package_code.empty() ? p->footprint_id : p->package_code));
                    if (pPkg == pkgNorm) return p;
                }
            }
        }
        if (const PartRecord* byAlt = findPartByLcscOrMpnLocked(lcsc, mpn))
        {
            return byAlt;
        }
    }

    const PartRecord* best      = nullptr;
    int               bestScore = 0;

    for (const auto& p : m_parts)
    {
        int               score    = 0;
        const std::string pValNorm = NormalizeComponentValueToken(p.value);
        const std::string pPkgNorm = NormalizePackageToken(p.package_code);
        const std::string pLibLow  = ToLowerAscii(StripLibPrefix(p.symbol_lib_id));
        const std::string pPfx     = ExtractRefPrefix(p.symbol_lib_id);

        if (!valNorm.empty() && !pValNorm.empty() && valNorm == pValNorm)
        {
            score += 60;
        }
        else if (!valNorm.empty() && valNorm == pLibLow)
        {
            score += 45;
            if (!itemLow.empty() && itemLow == pLibLow && pfx != pPfx)
            {
                score += 15;
            }
        }
        else if (!itemLow.empty() && itemLow == pLibLow && valNorm.empty())
        {
            score += 30;
        }
        else if (!valNorm.empty() && !p.mpn.empty() && ToLowerAscii(p.mpn).find(valNorm) != std::string::npos)
        {
            score += 40;
        }
        else
        {
            continue;
        }

        if (!pfx.empty() && pfx == pPfx)
        {
            score += 20;
        }
        if (!pkgNorm.empty() && !pPkgNorm.empty() && pkgNorm == pPkgNorm)
        {
            score += 25;
        }
        else if (pkgNorm.empty())
        {
            // When no package was specified, prefer general-purpose 0603 (then 0402) over ultra-tiny 0201
            if (pPkgNorm == "0603") score += 2;
            else if (pPkgNorm == "0402") score += 1;
        }
        if (parsed.voltage_v > 0.0 && p.voltage_rating_v > 0.0)
        {
            const double tolV = std::max(0.2, parsed.voltage_v * 0.05);
            if (std::abs(p.voltage_rating_v - parsed.voltage_v) <= tolV) score += 20;
            else if (p.voltage_rating_v < parsed.voltage_v) score -= 15;
        }
        else if (parsed.voltage_v <= 0.0 && p.category == "capacitor" && p.voltage_rating_v >= 50.0)
        {
            // Conservative general-purpose default when voltage rating is unspecified
            score += 1;
        }
        if (ToLowerAscii(p.jlcpcb_class) == "basic")
        {
            score += 3;
        }
        if (p.is_user_custom)
        {
            score += 4;
        }

        if (score > bestScore && score >= 60)
        {
            bestScore = score;
            best      = &p;
        }
    }
    return best;
}

ValueFootprintRematchResult PartsDatabase::MatchByValueAndFootprint(
    std::string_view ref_or_lib,
    std::string_view value,
    std::string_view footprint,
    std::string_view current_lcsc,
    std::string_view current_mpn,
    std::string_view current_part_id,
    std::string_view current_specs) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return matchByValueAndFootprintLocked(
        ref_or_lib, value, footprint, current_lcsc, current_mpn, current_part_id, current_specs);
}

ValueFootprintRematchResult PartsDatabase::matchByValueAndFootprintLocked(
    std::string_view ref_or_lib,
    std::string_view value,
    std::string_view footprint,
    std::string_view current_lcsc,
    std::string_view current_mpn,
    std::string_view current_part_id,
    std::string_view current_specs) const
{
    ValueFootprintRematchResult res;

    const ParsedComponentSpec parsedValueOnly = ParseComponentValueAndSpecs(ref_or_lib, value, footprint, "");
    const ParsedComponentSpec parsedFull      = ParseComponentValueAndSpecs(ref_or_lib, value, footprint, current_specs);
    const std::string         valNorm         = !parsedValueOnly.primary_value_norm.empty()
                                                    ? parsedValueOnly.primary_value_norm
                                                    : NormalizeComponentValueToken(value);
    const std::string         fpStripped      = StripFootprintDensitySuffix(footprint);
    const std::string         pkgNorm         = !parsedFull.package_code.empty()
                                                    ? parsedFull.package_code
                                                    : NormalizePackageToken(fpStripped);
    const std::string         pfx             = ExtractRefPrefix(ref_or_lib);
    const std::string         itemLow         = ToLowerAscii(StripLibPrefix(ref_or_lib));
    const std::string         ratingHint      = ExtractBomElectricalRatingKey(value, current_specs);

    auto formatVoltageShort = [](double aV) -> std::string
    {
        char buf[32]{};
        if (std::abs(aV - std::round(aV)) < 0.05)
            std::snprintf(buf, sizeof(buf), "%.0fV", std::round(aV));
        else
            std::snprintf(buf, sizeof(buf), "%.1fV", aV);
        return std::string(buf);
    };

    // 1. Check whether existing LCSC/MPN/PartID contradicts current Value, Voltage/Dielectric, or Base Footprint
    const PartRecord* existingById = nullptr;
    if (!TrimAscii(current_part_id).empty()) existingById = findPartLocked(current_part_id);
    if (!existingById && (!TrimAscii(current_lcsc).empty() || !TrimAscii(current_mpn).empty()))
    {
        const std::string l = ToLowerAscii(TrimAscii(current_lcsc));
        const std::string m = ToLowerAscii(TrimAscii(current_mpn));
        if (!pkgNorm.empty())
        {
            for (const auto& p : m_parts)
            {
                const std::string pPkg = NormalizePackageToken(StripFootprintDensitySuffix(
                    p.package_code.empty() ? p.footprint_id : p.package_code));
                if (pPkg != pkgNorm) continue;
                if ((!l.empty() && ToLowerAscii(TrimAscii(p.lcsc_part)) == l) ||
                    (!m.empty() && ToLowerAscii(TrimAscii(p.mpn)) == m))
                {
                    existingById = &p;
                    break;
                }
            }
            if (!existingById)
            {
                for (const auto& a : m_alternates)
                {
                    const bool skuHit = (!l.empty() && ToLowerAscii(TrimAscii(a.lcsc_part)) == l) ||
                                        (!m.empty() && ToLowerAscii(TrimAscii(a.mpn)) == m);
                    if (!skuHit) continue;
                    if (const PartRecord* p = findPartLocked(a.part_id))
                    {
                        const std::string pPkg = NormalizePackageToken(StripFootprintDensitySuffix(
                            p->package_code.empty() ? p->footprint_id : p->package_code));
                        if (pPkg == pkgNorm)
                        {
                            existingById = p;
                            break;
                        }
                    }
                }
            }
        }
        if (!existingById)
        {
            existingById = findPartByLcscOrMpnLocked(current_lcsc, current_mpn);
        }
    }
    if (existingById)
    {
        const std::string exValNorm = NormalizeComponentValueToken(existingById->value);
        const std::string exPkgNorm = NormalizePackageToken(StripFootprintDensitySuffix(
            existingById->package_code.empty() ? existingById->footprint_id : existingById->package_code));
        const bool valMismatch = (!valNorm.empty() && !exValNorm.empty() && valNorm != exValNorm &&
                                  ToLowerAscii(TrimAscii(value)) != ToLowerAscii(TrimAscii(existingById->mpn)) &&
                                  ToLowerAscii(TrimAscii(parsedValueOnly.primary_value)) != ToLowerAscii(TrimAscii(existingById->mpn)));
        const bool pkgMismatch = (!pkgNorm.empty() && !exPkgNorm.empty() && pkgNorm != exPkgNorm);

        bool voltMismatch = false;
        if (parsedValueOnly.voltage_v > 0.0 && existingById->voltage_rating_v > 0.0)
        {
            const double tolV = std::max(0.2, parsedValueOnly.voltage_v * 0.05);
            if (std::abs(parsedValueOnly.voltage_v - existingById->voltage_rating_v) > tolV)
            {
                voltMismatch = true;
            }
        }
        bool dielMismatch = false;
        if (!parsedValueOnly.dielectric.empty())
        {
            const std::string exTag = ToLowerAscii(existingById->spec_tag + " " + existingById->specs);
            const std::string reqD  = ToLowerAscii(parsedValueOnly.dielectric);
            const bool        exHasC0g = (exTag.find("c0g") != std::string::npos || exTag.find("np0") != std::string::npos);
            const bool        exHasX7r = (exTag.find("x7r") != std::string::npos);
            const bool        exHasX5r = (exTag.find("x5r") != std::string::npos);
            const bool        exKnown  = exHasC0g || exHasX7r || exHasX5r;
            if (exKnown)
            {
                const bool match = (reqD == "c0g" || reqD == "np0") ? exHasC0g : (exTag.find(reqD) != std::string::npos);
                if (!match) dielMismatch = true;
            }
        }

        if (valMismatch || pkgMismatch || voltMismatch || dielMismatch)
        {
            res.has_stale_conflict = true;
            std::ostringstream os;
            if (voltMismatch && !valMismatch && !pkgMismatch)
            {
                os << "耐压不一致: 原理图要求 " << formatVoltageShort(parsedValueOnly.voltage_v)
                   << "，绑定料号 " << (!existingById->lcsc_part.empty() ? existingById->lcsc_part : existingById->mpn)
                   << " 为 " << formatVoltageShort(existingById->voltage_rating_v);
            }
            else if (dielMismatch && !valMismatch && !pkgMismatch)
            {
                os << "介质不一致: 原理图要求 " << parsedValueOnly.dielectric
                   << "，绑定料号 " << (!existingById->lcsc_part.empty() ? existingById->lcsc_part : existingById->mpn)
                   << " 为 " << existingById->spec_tag;
            }
            else
            {
                os << "参数/料号冲突: 当前(" << TrimAscii(value);
                if (!pkgNorm.empty()) os << " / " << pkgNorm;
                os << ") 与绑定料号 " << (!existingById->lcsc_part.empty() ? existingById->lcsc_part : existingById->mpn)
                   << "(" << existingById->value << " / " << existingById->package_code;
                if (existingById->voltage_rating_v > 0.0)
                    os << " / " << formatVoltageShort(existingById->voltage_rating_v);
                os << ") 不一致";
            }
            res.conflict_reason = os.str();
        }
    }

    // 2. Score all database parts strictly by (Category/Ref, Value, density-free Base Package, optional rating hint)
    //    completely IGNORING stale current_lcsc / current_mpn / current_part_id!
    struct ScoredCand
    {
        int               score = 0;
        const PartRecord* part  = nullptr;
    };
    std::vector<ScoredCand> cands;
    for (const auto& p : m_parts)
    {
        const std::string pValNorm = NormalizeComponentValueToken(p.value);
        const std::string pPkgNorm = NormalizePackageToken(StripFootprintDensitySuffix(p.package_code.empty() ? p.footprint_id : p.package_code));
        const std::string pLibLow  = ToLowerAscii(StripLibPrefix(p.symbol_lib_id));
        const std::string pPfx     = ExtractRefPrefix(p.symbol_lib_id);

        int score = 0;
        if (!valNorm.empty() && !pValNorm.empty() && valNorm == pValNorm)
        {
            score += 70;
        }
        else if (!valNorm.empty() && !p.mpn.empty() && ToLowerAscii(p.mpn) == ToLowerAscii(TrimAscii(value)))
        {
            score += 75;
        }
        else if (!valNorm.empty() && !p.mpn.empty() && ToLowerAscii(p.mpn).find(valNorm) != std::string::npos)
        {
            score += 45;
        }
        else if (!valNorm.empty() && valNorm == pLibLow)
        {
            score += 45;
        }
        else
        {
            continue;
        }

        // Strict category/prefix coherence for passives so R "10k" never matches a cap/IC
        if (!pfx.empty() && !pPfx.empty())
        {
            if (pfx == pPfx) score += 25;
            else if ((pfx == "r" || pfx == "c" || pfx == "l") && pfx != pPfx) continue;
        }

        // Strict base package coherence when footprint is specified on schematic!
        if (!pkgNorm.empty() && !pPkgNorm.empty())
        {
            if (pkgNorm == pPkgNorm) score += 40;
            else continue;  // User explicitly edited footprint -> do not match a wrong package!
        }

        // Bonus / penalty for voltage & dielectric ratings parsed from Value/Specs
        if (parsedFull.voltage_v > 0.0 && p.voltage_rating_v > 0.0)
        {
            const double tolV = std::max(0.2, parsedFull.voltage_v * 0.05);
            if (std::abs(p.voltage_rating_v - parsedFull.voltage_v) <= tolV)
            {
                score += 35;
            }
            else if (p.voltage_rating_v < parsedFull.voltage_v)
            {
                score -= 25;
            }
        }
        if (!parsedFull.dielectric.empty())
        {
            const std::string pTagLow = ToLowerAscii(p.spec_tag + " " + p.specs);
            if (pTagLow.find(ToLowerAscii(parsedFull.dielectric)) != std::string::npos)
            {
                score += 15;
            }
        }
        if (!ratingHint.empty())
        {
            const std::string pRating = ExtractBomElectricalRatingKey(p.value, p.specs);
            if (!pRating.empty() && pRating == ratingHint) score += 20;
            else if (!pRating.empty() && pRating.find(ratingHint) != std::string::npos) score += 10;
        }

        if (p.is_favorite) score += 8;
        if (p.is_user_custom) score += 6;
        if (ToLowerAscii(p.jlcpcb_class) == "basic") score += 4;
        if (p.lcsc_stock > 0) score += 2;
        if (!itemLow.empty() && itemLow == pLibLow) score += 5;

        if (score >= 70)
        {
            cands.push_back({score, &p});
        }
    }

    std::sort(cands.begin(), cands.end(), [](const ScoredCand& a, const ScoredCand& b)
    {
        if (a.score != b.score) return a.score > b.score;
        return a.part->part_id < b.part->part_id;
    });

    for (const auto& c : cands)
    {
        res.candidates.push_back(c.part);
    }
    if (!res.candidates.empty())
    {
        res.best_match = res.candidates.front();
        if (res.candidates.size() >= 2)
        {
            const std::string r0 = ExtractBomElectricalRatingKey(res.candidates[0]->value, res.candidates[0]->specs);
            const std::string r1 = ExtractBomElectricalRatingKey(res.candidates[1]->value, res.candidates[1]->specs);
            if (r0 != r1 && std::abs(cands[0].score - cands[1].score) <= 10)
            {
                res.multiple_ratings_ambiguous = true;
            }
        }
    }
    return res;
}

std::vector<FacetGroup> PartsDatabase::ComputePartFacets(const PartFilterQuery& scope_query) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);

    // Scope parts to active category + search query only (so facet counts reflect options within this category)
    PartFilterQuery baseQ;
    baseQ.category     = scope_query.category;
    baseQ.search_query = scope_query.search_query;
    const auto scoped  = queryPartsLocked(baseQ);

    const std::string catLow = ToLowerAscii(TrimAscii(scope_query.category));
    const std::size_t sl     = catLow.find('/');
    const std::string topCat = (sl == std::string::npos) ? catLow : catLow.substr(0, sl);

    auto fmtNum = [](double v, const char* unit) -> std::string {
        char buf[48]{};
        if (std::abs(v - std::round(v)) < 1e-3)
            std::snprintf(buf, sizeof(buf), "%.0f%s", v, unit);
        else
            std::snprintf(buf, sizeof(buf), "%.2g%s", v, unit);
        return buf;
    };

    auto buildStringFacet = [](std::string key, std::string label,
                               const std::map<std::string, int>& counts,
                               bool physicalSort = false) -> FacetGroup {
        FacetGroup g;
        g.key   = std::move(key);
        g.label = std::move(label);
        for (const auto& [val, cnt] : counts)
        {
            if (val.empty() || cnt <= 0) continue;
            FacetOption opt;
            opt.value    = val;
            opt.label    = val;
            opt.count    = cnt;
            opt.sort_key = physicalSort ? ParsePhysicalValueSortKey(val) : 0.0;
            g.options.push_back(std::move(opt));
        }
        std::sort(g.options.begin(), g.options.end(), [&](const FacetOption& a, const FacetOption& b) {
            if (physicalSort && std::abs(a.sort_key - b.sort_key) > 1e-18) return a.sort_key < b.sort_key;
            if (a.count != b.count && !physicalSort) return a.count > b.count;
            return a.label < b.label;
        });
        return g;
    };

    auto buildNumericFacet = [&](std::string key, std::string label,
                                 const std::map<int, std::pair<double, int>>& buckets,
                                 const char* prefix, const char* unit) -> FacetGroup {
        FacetGroup g;
        g.key   = std::move(key);
        g.label = std::move(label);
        for (const auto& [k, pr] : buckets)
        {
            (void)k;
            if (pr.second <= 0) continue;
            FacetOption opt;
            char vbuf[32]{};
            std::snprintf(vbuf, sizeof(vbuf), "%.4g", pr.first);
            opt.value    = vbuf;
            opt.label    = std::string(prefix) + fmtNum(pr.first, unit);
            opt.count    = pr.second;
            opt.sort_key = pr.first;
            g.options.push_back(std::move(opt));
        }
        std::sort(g.options.begin(), g.options.end(),
                  [](const FacetOption& a, const FacetOption& b) { return a.sort_key < b.sort_key; });
        return g;
    };

    std::map<std::string, int> pkgCounts, tagCounts, voutCounts, srcCounts, verCounts;
    std::map<int, std::pair<double, int>> voltBuckets, currBuckets, tolBuckets, dcrBuckets, effBuckets, tempBuckets;
    int h08 = 0, h10 = 0, h15 = 0, h20 = 0, h50 = 0;
    int vin5 = 0, vin12 = 0, vin24 = 0, vin36 = 0;
    int rip10 = 0, rip20 = 0, rip50 = 0;

    for (const auto& p : scoped)
    {
        const std::string effPkg = !p.package_code.empty() ? p.package_code : StripLibPrefix(p.footprint_id);
        if (!effPkg.empty()) ++pkgCounts[effPkg];
        if (!p.spec_tag.empty()) ++tagCounts[p.spec_tag];
        if (!p.vout_range.empty()) ++voutCounts[p.vout_range];
        const std::string src = p.sync_source.empty() ? "builtin" : p.sync_source;
        ++srcCounts[src];
        const std::string ver = p.verify_status.empty() ? "verified" : p.verify_status;
        ++verCounts[ver];

        if (p.voltage_rating_v > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.voltage_rating_v * 10.0));
            voltBuckets[k].first = p.voltage_rating_v;
            ++voltBuckets[k].second;
        }
        if (p.current_rating_a > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.current_rating_a * 100.0));
            currBuckets[k].first = p.current_rating_a;
            ++currBuckets[k].second;
        }
        if (p.tolerance_pct > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.tolerance_pct * 100.0));
            tolBuckets[k].first = p.tolerance_pct;
            ++tolBuckets[k].second;
        }
        if (p.dcr_or_rds_mohm > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.dcr_or_rds_mohm));
            dcrBuckets[k].first = p.dcr_or_rds_mohm;
            ++dcrBuckets[k].second;
        }
        if (p.efficiency_pct > 0.0)
        {
            const int k = static_cast<int>(std::llround(p.efficiency_pct));
            effBuckets[k].first = p.efficiency_pct;
            ++effBuckets[k].second;
        }
        if (p.temp_max_c > 0)
        {
            tempBuckets[p.temp_max_c].first = static_cast<double>(p.temp_max_c);
            ++tempBuckets[p.temp_max_c].second;
        }
        if (p.height_mm > 0.0)
        {
            if (p.height_mm <= 0.8 + 1e-4) ++h08;
            if (p.height_mm <= 1.0 + 1e-4) ++h10;
            if (p.height_mm <= 1.5 + 1e-4) ++h15;
            if (p.height_mm <= 2.0 + 1e-4) ++h20;
            if (p.height_mm <= 5.0 + 1e-4) ++h50;
        }
        if (!p.vin_range.empty())
        {
            const std::string vrLow = ToLowerAscii(p.vin_range);
            char* p1 = nullptr;
            const double vmin = std::strtod(vrLow.c_str(), &p1);
            double vmax = vmin;
            if (p1 && p1 != vrLow.c_str())
            {
                while (*p1 && (*p1 == '~' || *p1 == '-' || *p1 == ' ' || *p1 == 'v')) ++p1;
                char* p2 = nullptr;
                const double v2 = std::strtod(p1, &p2);
                if (p2 && p2 != p1) vmax = v2;
                if (vmin <= 5.05 && 5.0 <= vmax + 0.05) ++vin5;
                if (vmin <= 12.05 && 12.0 <= vmax + 0.05) ++vin12;
                if (vmin <= 24.05 && 24.0 <= vmax + 0.05) ++vin24;
                if (vmin <= 36.05 && 36.0 <= vmax + 0.05) ++vin36;
            }
        }
        if (p.ripple_mv > 0.0)
        {
            if (p.ripple_mv <= 10.0 + 1e-4) ++rip10;
            if (p.ripple_mv <= 20.0 + 1e-4) ++rip20;
            if (p.ripple_mv <= 50.0 + 1e-4) ++rip50;
        }
    }

    auto buildHeightFacet = [&]() -> FacetGroup {
        FacetGroup g{"height_mm", "高度", {}};
        if (h08 > 0) g.options.push_back({"0.8", "≤ 0.8mm", h08, 0.8});
        if (h10 > 0) g.options.push_back({"1.0", "≤ 1.0mm", h10, 1.0});
        if (h15 > 0) g.options.push_back({"1.5", "≤ 1.5mm", h15, 1.5});
        if (h20 > 0) g.options.push_back({"2.0", "≤ 2.0mm", h20, 2.0});
        if (h50 > 0) g.options.push_back({"5.0", "≤ 5.0mm", h50, 5.0});
        return g;
    };

    std::vector<FacetGroup> out;
    auto pushIfNonEmpty = [&](FacetGroup g) {
        if (!g.options.empty()) out.push_back(std::move(g));
    };

    if (topCat == "resistor")
    {
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts, true));
        pushIfNonEmpty(buildNumericFacet("tolerance_pct", "精度", tolBuckets, "≤±", "%"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "capacitor")
    {
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts, true));
        pushIfNonEmpty(buildNumericFacet("voltage_v", "耐压", voltBuckets, "≥", "V"));
        pushIfNonEmpty(buildStringFacet("spec_tag", "介质", tagCounts));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "inductor")
    {
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildNumericFacet("current_a", "饱和电流", currBuckets, "≥", "A"));
        pushIfNonEmpty(buildNumericFacet("dcr_mohm", "内阻 DCR", dcrBuckets, "≤", "mΩ"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "discrete")
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "子类", tagCounts));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildNumericFacet("voltage_v", "耐压", voltBuckets, "≥", "V"));
        pushIfNonEmpty(buildNumericFacet("current_a", "电流", currBuckets, "≥", "A"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "power_ic")
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "拓扑", tagCounts));
        FacetGroup vinG{"vin", "输入电压", {}};
        if (vin5 > 0) vinG.options.push_back({"5V", "支持 5V", vin5, 5.0});
        if (vin12 > 0) vinG.options.push_back({"12V", "支持 12V", vin12, 12.0});
        if (vin24 > 0) vinG.options.push_back({"24V", "支持 24V", vin24, 24.0});
        if (vin36 > 0) vinG.options.push_back({"36V", "支持 36V", vin36, 36.0});
        pushIfNonEmpty(std::move(vinG));
        pushIfNonEmpty(buildStringFacet("vout", "输出电压", voutCounts, true));
        pushIfNonEmpty(buildNumericFacet("current_a", "电流", currBuckets, "≥", "A"));
        FacetGroup ripG{"ripple_mv", "纹波", {}};
        if (rip10 > 0) ripG.options.push_back({"10", "≤ 10mV", rip10, 10.0});
        if (rip20 > 0) ripG.options.push_back({"20", "≤ 20mV", rip20, 20.0});
        if (rip50 > 0) ripG.options.push_back({"50", "≤ 50mV", rip50, 50.0});
        pushIfNonEmpty(std::move(ripG));
        pushIfNonEmpty(buildNumericFacet("efficiency_pct", "效率", effBuckets, "≥", "%"));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "mcu_mpu")
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "平台", tagCounts));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildNumericFacet("temp_max_c", "温度", tempBuckets, "≥", "°C"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else if (topCat == "memory")
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "存储类型", tagCounts));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildNumericFacet("voltage_v", "供电", voltBuckets, "≥", "V"));
        pushIfNonEmpty(buildHeightFacet());
    }
    else
    {
        pushIfNonEmpty(buildStringFacet("spec_tag", "类型", tagCounts));
        pushIfNonEmpty(buildStringFacet("package", "封装", pkgCounts));
        pushIfNonEmpty(buildHeightFacet());
    }

    // Append any custom facet keys configured on this category (`part_categories.facet_keys_json`)
    if (!catLow.empty())
    {
        for (const auto& c : m_categories)
        {
            if (ToLowerAscii(c.code) != catLow || c.facet_keys_json.empty()) continue;
            const auto fkArr = nlohmann::json::parse(c.facet_keys_json, nullptr, false);
            if (!fkArr.is_array()) break;
            static const std::set<std::string> kBuiltInKeys = {
                "package", "tolerance_pct", "height_mm", "voltage_v", "spec_tag", "current_a",
                "dcr_mohm", "vin", "vout", "ripple_mv", "efficiency_pct", "temp_max_c", "verify_status", "sync_source"
            };
            for (const auto& item : fkArr)
            {
                if (!item.is_string()) continue;
                const std::string fk = TrimAscii(item.get<std::string>());
                if (fk.empty() || kBuiltInKeys.count(ToLowerAscii(fk)) != 0) continue;
                std::map<std::string, int> customCounts;
                for (const auto& p : scoped)
                {
                    auto scanJson = [&](const std::string& js) -> bool {
                        if (js.empty()) return false;
                        const auto obj = nlohmann::json::parse(js, nullptr, false);
                        if (!obj.is_object() || !obj.contains(fk)) return false;
                        const std::string val = obj[fk].is_string() ? obj[fk].get<std::string>() : obj[fk].dump();
                        if (!val.empty()) { ++customCounts[val]; return true; }
                        return false;
                    };
                    if (!scanJson(p.extra_specs_json)) (void)scanJson(p.params_json);
                }
                pushIfNonEmpty(buildStringFacet("extra:" + fk, fk, customCounts));
            }
            break;
        }
    }

    // Verification status facet (only show when unverified or error rows exist)
    if (verCounts.size() > 1 || verCounts["unverified"] > 0 || verCounts["error"] > 0)
    {
        FacetGroup vg{"verify_status", "核查", {}};
        if (verCounts["verified"] > 0) vg.options.push_back({"verified", "已校验", verCounts["verified"], 1.0});
        if (verCounts["unverified"] > 0) vg.options.push_back({"unverified", "待核查", verCounts["unverified"], 2.0});
        if (verCounts["error"] > 0) vg.options.push_back({"error", "异常", verCounts["error"], 3.0});
        pushIfNonEmpty(std::move(vg));
    }

    return out;
}

std::vector<FacetGroup> PartsDatabase::ComputeFootprintFacets(const FootprintFilterQuery& scope_query) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);

    FootprintFilterQuery baseQ;
    baseQ.package_family = scope_query.package_family;
    baseQ.search_query   = scope_query.search_query;
    baseQ.density_tier   = "ALL";
    baseQ.global_only    = scope_query.global_only;
    baseQ.comp_filter    = scope_query.comp_filter;
    const auto scoped    = queryFootprintsLocked(baseQ);

    std::map<std::string, int> mountCounts, srcCounts, verCounts;
    std::map<int, int>         pinCounts;
    std::map<int, std::pair<double, int>> pitchBuckets;
    int densN = 0, densHd = 0, has3d = 0, h10 = 0, h15 = 0, h20 = 0, h50 = 0;

    for (const auto& f : scoped)
    {
        if (!f.mount_type.empty()) ++mountCounts[f.mount_type];
        if (!f.source_kind.empty()) ++srcCounts[f.source_kind];
        const std::string ver = f.verify_status.empty() ? "verified" : f.verify_status;
        ++verCounts[ver];

        const std::string d = ToLowerAscii(f.density_tier.empty() ? ExtractFootprintDensityTier(f.footprint_id) : f.density_tier);
        if (d == "hd") ++densHd;
        else ++densN;

        if (!f.model_3d_path.empty() || f.source_kind == "builtin") ++has3d;
        if (f.pin_count > 0) ++pinCounts[f.pin_count];
        if (f.pitch_mm > 0.05)
        {
            const int pk = static_cast<int>(std::llround(f.pitch_mm * 100.0));
            pitchBuckets[pk].first = f.pitch_mm;
            ++pitchBuckets[pk].second;
        }
        if (f.body_z_mm > 0.0)
        {
            if (f.body_z_mm <= 1.0 + 1e-4) ++h10;
            if (f.body_z_mm <= 1.5 + 1e-4) ++h15;
            if (f.body_z_mm <= 2.0 + 1e-4) ++h20;
            if (f.body_z_mm <= 5.0 + 1e-4) ++h50;
        }
    }

    std::vector<FacetGroup> out;
    auto pushIf = [&](FacetGroup g) { if (!g.options.empty()) out.push_back(std::move(g)); };

    {
        FacetGroup mg{"mount_type", "贴装", {}};
        for (const auto& [m, c] : mountCounts) mg.options.push_back({m, m, c, 0.0});
        pushIf(std::move(mg));
    }
    {
        FacetGroup dg{"density_tier", "密度", {}};
        if (densN > 0) dg.options.push_back({"N", "标准 N", densN, 1.0});
        if (densHd > 0) dg.options.push_back({"HD", "高密 HD", densHd, 2.0});
        dg.options.push_back({"ALL", "标准+高密", densN + densHd, 3.0});
        pushIf(std::move(dg));
    }
    {
        FacetGroup pg{"pin_count", "引脚数", {}};
        for (const auto& [pins, cnt] : pinCounts)
        {
            pg.options.push_back({std::to_string(pins), std::to_string(pins) + "P", cnt, static_cast<double>(pins)});
        }
        pushIf(std::move(pg));
    }
    {
        FacetGroup ptg{"pitch_mm", "间距", {}};
        for (const auto& [pk, pr] : pitchBuckets)
        {
            (void)pk;
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%.2f", pr.first);
            ptg.options.push_back({buf, std::string(buf) + "mm", pr.second, pr.first});
        }
        pushIf(std::move(ptg));
    }
    {
        FacetGroup hg{"height_mm", "高度", {}};
        if (h10 > 0) hg.options.push_back({"1.0", "≤ 1.0mm", h10, 1.0});
        if (h15 > 0) hg.options.push_back({"1.5", "≤ 1.5mm", h15, 1.5});
        if (h20 > 0) hg.options.push_back({"2.0", "≤ 2.0mm", h20, 2.0});
        if (h50 > 0) hg.options.push_back({"5.0", "≤ 5.0mm", h50, 5.0});
        pushIf(std::move(hg));
    }
    if (has3d > 0)
    {
        out.push_back({"has_3d", "3D", {{"1", "含 3D 模型", has3d, 1.0}}});
    }
    return out;
}

namespace
{

std::atomic<const PartsDatabase*> g_activePartsDb{nullptr};

std::string NormalizeReconcileRefPrefix(std::string_view aRawRefOrLib, std::string_view aFootprint)
{
    std::string clean = StripLibPrefix(TrimAscii(aRawRefOrLib));
    while (!clean.empty() &&
           (clean.back() == '?' || std::isdigit(static_cast<unsigned char>(clean.back())) != 0))
    {
        clean.pop_back();
    }
    std::string pfx = ExtractRefPrefix(clean.empty() ? aRawRefOrLib : std::string_view(clean));
    if (pfx.empty())
    {
        const std::string libLow  = ExtractLibNickLow(aFootprint);
        const std::string stemLow = ToLowerAscii(StripFootprintDensitySuffix(StripLibPrefix(aFootprint)));
        if (IsPassiveResistorFp(stemLow, libLow)) pfx = "r";
        else if (IsPassiveCapacitorFp(stemLow, libLow)) pfx = "c";
        else if (IsPassiveInductorFp(stemLow, libLow, {})) pfx = "l";
    }
    return pfx;
}

double ParseExplicitTolerancePctHint(std::string_view aText)
{
    const std::string s = ToLowerAscii(TrimAscii(aText));
    if (s.empty())
    {
        return 0.0;
    }
    for (std::size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] != '%')
        {
            continue;
        }
        std::size_t start = i;
        while (start > 0 &&
               (std::isdigit(static_cast<unsigned char>(s[start - 1])) != 0 || s[start - 1] == '.'))
        {
            --start;
        }
        if (start < i)
        {
            const double v = std::strtod(s.substr(start, i - start).c_str(), nullptr);
            if (v > 0.0 && v <= 50.0)
            {
                return v;
            }
        }
    }
    return 0.0;
}

}  // namespace

void PartsDatabase::SetGlobalActiveInstance(const PartsDatabase* aDb) noexcept
{
    g_activePartsDb.store(aDb, std::memory_order_release);
}

const PartsDatabase& PartsDatabase::ActiveOrBuiltinInstance()
{
    if (const PartsDatabase* active = g_activePartsDb.load(std::memory_order_acquire))
    {
        if (active->TotalPartCount() > 0)
        {
            return *active;
        }
    }

    static PartsDatabase  s_builtinDb;
    static std::once_flag s_initOnce;
    std::call_once(s_initOnce, []()
    {
        s_builtinDb.m_symbols           = BuiltinSymbolCatalog();
        s_builtinDb.m_builtinFootprints = BuiltinFootprintCatalog();
        s_builtinDb.m_footprints        = s_builtinDb.m_builtinFootprints;
        s_builtinDb.m_parts             = BuiltinPartsCatalog();
        s_builtinDb.m_alternates        = BuiltinPassiveAlternatesCatalog();
        s_builtinDb.m_open              = true;
    });
    return s_builtinDb;
}

PartsDatabase::SkuReconcileResult PartsDatabase::ReconcileComponentSkuOnParamChange(
    const SkuReconcileInput& aInput) const
{
    std::shared_lock<std::shared_mutex> lk(m_mutex);
    return reconcileComponentSkuOnParamChangeLocked(aInput);
}

PartsDatabase::SkuReconcileResult PartsDatabase::reconcileComponentSkuOnParamChangeLocked(
    const SkuReconcileInput& aInput) const
{
    SkuReconcileResult out;
    const std::string  curLcsc = TrimAscii(aInput.current_lcsc);
    const std::string  curMpn  = TrimAscii(aInput.current_mpn);
    const std::string  newVal  = TrimAscii(aInput.new_value);
    const std::string  newFp   = TrimAscii(aInput.new_footprint);

    // Do not clobber SKU when value is temporarily marked NC / DNP (mount state toggle restores original value)
    if (lixteen::pcb::IsComponentValueMarkedNc(newVal))
    {
        out.action = SkuReconcileAction::KeepExisting;
        out.lcsc   = curLcsc;
        out.mpn    = curMpn;
        return out;
    }

    const std::string         pfx = NormalizeReconcileRefPrefix(aInput.ref_prefix, newFp);
    const std::string         hintSpecs = TrimAscii(aInput.current_voltage) + " " + TrimAscii(aInput.current_tolerance);
    const ParsedComponentSpec parsedValOnly = ParseComponentValueAndSpecs(
        pfx.empty() ? std::string_view(aInput.ref_prefix) : std::string_view(pfx), newVal, newFp, "");
    const ParsedComponentSpec parsedWithHints = ParseComponentValueAndSpecs(
        pfx.empty() ? std::string_view(aInput.ref_prefix) : std::string_view(pfx), newVal, newFp, hintSpecs);

    const std::string newValNorm = !parsedValOnly.primary_value_norm.empty()
                                       ? parsedValOnly.primary_value_norm
                                       : NormalizeComponentValueToken(newVal);
    const std::string fpStripped = StripFootprintDensitySuffix(newFp);
    const std::string newPkgNorm = !parsedWithHints.package_code.empty()
                                       ? parsedWithHints.package_code
                                       : NormalizePackageToken(fpStripped);
    const double      reqVoltV   = parsedWithHints.voltage_v;
    const double      reqTolPct  = ParseExplicitTolerancePctHint(newVal + " " + aInput.current_tolerance);
    const std::string reqDielLow = ToLowerAscii(parsedWithHints.dielectric);

    auto dielectricMatches = [](const PartRecord& aPart, const std::string& aReqDielLow) -> bool
    {
        if (aReqDielLow.empty())
        {
            return true;
        }
        const std::string tagLow = ToLowerAscii(aPart.spec_tag + " " + aPart.specs);
        const bool        hasC0g = (tagLow.find("c0g") != std::string::npos || tagLow.find("np0") != std::string::npos);
        const bool        hasX7r = (tagLow.find("x7r") != std::string::npos);
        const bool        hasX5r = (tagLow.find("x5r") != std::string::npos);
        if (!hasC0g && !hasX7r && !hasX5r)
        {
            return true;
        }
        if (aReqDielLow == "c0g" || aReqDielLow == "np0")
        {
            return hasC0g;
        }
        return tagLow.find(aReqDielLow) != std::string::npos;
    };

    // 1. Check whether current_lcsc / current_mpn exists in DB and still matches new_value + new_footprint + ratings
    const PartRecord* existingPart = nullptr;
    std::string       existingLcsc = curLcsc;
    std::string       existingMpn  = curMpn;
    std::string       existingMfr;

    if (!curLcsc.empty() || !curMpn.empty())
    {
        const std::string lLow = ToLowerAscii(curLcsc);
        const std::string mLow = ToLowerAscii(curMpn);
        if (!lLow.empty())
        {
            for (const auto& p : m_parts)
            {
                if (ToLowerAscii(TrimAscii(p.lcsc_part)) == lLow)
                {
                    existingPart = &p;
                    existingMfr  = p.manufacturer;
                    if (existingMpn.empty()) existingMpn = p.mpn;
                    break;
                }
            }
            if (!existingPart)
            {
                for (const auto& a : m_alternates)
                {
                    if (ToLowerAscii(TrimAscii(a.lcsc_part)) == lLow)
                    {
                        if (const PartRecord* p = findPartLocked(a.part_id))
                        {
                            existingPart = p;
                            existingMfr  = a.manufacturer.empty() ? p->manufacturer : a.manufacturer;
                            if (existingMpn.empty()) existingMpn = a.mpn.empty() ? p->mpn : a.mpn;
                            break;
                        }
                    }
                }
            }
        }
        if (!existingPart && !mLow.empty())
        {
            existingPart = findPartByLcscOrMpnLocked({}, curMpn);
            if (existingPart)
            {
                existingMfr = existingPart->manufacturer;
                if (existingLcsc.empty()) existingLcsc = existingPart->lcsc_part;
            }
        }
    }

    if (existingPart)
    {
        const std::string exPfx     = ExtractRefPrefix(existingPart->symbol_lib_id);
        const std::string exValNorm = NormalizeComponentValueToken(existingPart->value);
        const std::string exPkgNorm = NormalizePackageToken(StripFootprintDensitySuffix(
            existingPart->package_code.empty() ? existingPart->footprint_id : existingPart->package_code));

        const bool isPassive = (pfx == "r" || pfx == "c" || pfx == "l" || pfx == "fb" ||
                                exPfx == "r" || exPfx == "c" || exPfx == "l" || exPfx == "fb");
        const bool catOk     = pfx.empty() || exPfx.empty() || !isPassive || (pfx == exPfx);
        const bool pkgOk     = newPkgNorm.empty() || exPkgNorm.empty() || (newPkgNorm == exPkgNorm);

        bool valOk = false;
        if (isPassive)
        {
            valOk = !newValNorm.empty() && !exValNorm.empty() && (newValNorm == exValNorm);
        }
        else
        {
            const std::string nvLow    = ToLowerAscii(newVal);
            const std::string exValLow = ToLowerAscii(TrimAscii(existingPart->value));
            const std::string exMpnLow = ToLowerAscii(TrimAscii(existingMpn.empty() ? existingPart->mpn : existingMpn));
            valOk = !nvLow.empty() &&
                    (nvLow == exValLow ||
                     (!newValNorm.empty() && newValNorm == exValNorm) ||
                     (!exMpnLow.empty() && (nvLow == exMpnLow || (nvLow.size() >= 4 && exMpnLow.find(nvLow) != std::string::npos))));
        }

        bool voltOk = true;
        if (reqVoltV > 0.0 && existingPart->voltage_rating_v > 0.0)
        {
            const double tolV = std::max(0.2, reqVoltV * 0.05);
            voltOk = std::abs(reqVoltV - existingPart->voltage_rating_v) <= tolV;
        }

        bool tolOk = true;
        if (reqTolPct > 0.0 && existingPart->tolerance_pct > 0.0)
        {
            tolOk = std::abs(reqTolPct - existingPart->tolerance_pct) <= 0.15;
        }

        const bool dielOk = dielectricMatches(*existingPart, reqDielLow);

        if (catOk && pkgOk && valOk && voltOk && tolOk && dielOk)
        {
            out.action       = SkuReconcileAction::KeepExisting;
            out.lcsc         = existingLcsc;
            out.mpn          = existingMpn;
            out.manufacturer = existingMfr;
            out.specs        = existingPart->specs;
            out.part_id      = existingPart->part_id;
            out.package_code = existingPart->package_code;
            out.reason       = "现有 LCSC/MPN 与最新数值及封装保持一致";
            return out;
        }
    }

    // 2. Existing SKU conflicts with new_value / new_footprint (or was empty):
    //    For standard R / C / L / FB passives with both value & package known, attempt an unambiguous exact match.
    const bool isStandardPassive = (pfx == "r" || pfx == "c" || pfx == "l" || pfx == "fb");
    if (isStandardPassive && !newValNorm.empty() && !newPkgNorm.empty())
    {
        std::vector<const PartRecord*> exactCands;
        for (const auto& p : m_parts)
        {
            const std::string pPfx = ExtractRefPrefix(p.symbol_lib_id);
            if (!pPfx.empty() && pPfx != pfx)
            {
                continue;
            }
            const std::string pValNorm = NormalizeComponentValueToken(p.value);
            if (pValNorm != newValNorm)
            {
                continue;
            }
            const std::string pPkgNorm = NormalizePackageToken(StripFootprintDensitySuffix(
                p.package_code.empty() ? p.footprint_id : p.package_code));
            if (pPkgNorm != newPkgNorm)
            {
                continue;
            }
            if (reqVoltV > 0.0)
            {
                if (p.voltage_rating_v <= 0.0)
                {
                    continue;
                }
                const double tolV = std::max(0.2, reqVoltV * 0.05);
                if (std::abs(p.voltage_rating_v - reqVoltV) > tolV)
                {
                    continue;
                }
            }
            if (reqTolPct > 0.0 && p.tolerance_pct > 0.0 && std::abs(p.tolerance_pct - reqTolPct) > 0.15)
            {
                continue;
            }
            if (!dielectricMatches(p, reqDielLow))
            {
                continue;
            }
            if (p.lcsc_part.empty() && p.mpn.empty())
            {
                continue;
            }
            exactCands.push_back(&p);
        }

        const PartRecord* uniqueChosen = nullptr;
        if (exactCands.size() == 1)
        {
            uniqueChosen = exactCands.front();
        }
        else if (exactCands.size() > 1)
        {
            // For capacitors with no explicit user voltage: ONLY inherit old SKU's voltage+dielectric
            // when capacitance itself did NOT change (pure package resize e.g. 100nF 0402 -> 100nF 0603).
            if (pfx == "c" && reqVoltV <= 0.0 && existingPart &&
                NormalizeComponentValueToken(existingPart->value) == newValNorm &&
                existingPart->voltage_rating_v > 0.0)
            {
                std::vector<const PartRecord*> sameRating;
                const std::string              exSpecLow = ToLowerAscii(existingPart->spec_tag);
                for (const PartRecord* cand : exactCands)
                {
                    const double tolV = std::max(0.2, existingPart->voltage_rating_v * 0.05);
                    if (cand->voltage_rating_v > 0.0 &&
                        std::abs(cand->voltage_rating_v - existingPart->voltage_rating_v) <= tolV)
                    {
                        if (exSpecLow.empty() || ToLowerAscii(cand->spec_tag) == exSpecLow)
                        {
                            sameRating.push_back(cand);
                        }
                    }
                }
                if (sameRating.size() == 1)
                {
                    uniqueChosen = sameRating.front();
                }
            }
            else if (pfx == "r" && reqTolPct <= 0.0 && existingPart && existingPart->tolerance_pct > 0.0)
            {
                std::vector<const PartRecord*> sameTol;
                for (const PartRecord* cand : exactCands)
                {
                    if (cand->tolerance_pct > 0.0 &&
                        std::abs(cand->tolerance_pct - existingPart->tolerance_pct) <= 0.15)
                    {
                        sameTol.push_back(cand);
                    }
                }
                if (sameTol.size() == 1)
                {
                    uniqueChosen = sameTol.front();
                }
            }
        }

        if (uniqueChosen)
        {
            out.action             = SkuReconcileAction::AutoUpdatedSku;
            out.lcsc               = uniqueChosen->lcsc_part;
            out.mpn                = uniqueChosen->mpn;
            out.manufacturer       = uniqueChosen->manufacturer;
            out.specs              = uniqueChosen->specs;
            out.part_id            = uniqueChosen->part_id;
            out.package_code       = uniqueChosen->package_code;
            out.cleared_stale_lcsc = curLcsc;
            out.cleared_stale_mpn  = curMpn;
            out.reason             = "已按最新阻容感值与封装唯一匹配标准物料 " + uniqueChosen->lcsc_part;
            return out;
        }
    }

    // 3. Ambiguous passive (e.g. multiple capacitor voltage ratings without explicit voltage) or active IC/connector:
    //    Never blindly guess — clear any stale LCSC / MPN so BOM export never orders the wrong part!
    if (!curLcsc.empty() || !curMpn.empty())
    {
        out.action             = SkuReconcileAction::ClearStaleSku;
        out.cleared_stale_lcsc = curLcsc;
        out.cleared_stale_mpn  = curMpn;
        out.reason             = "原绑定料号与修改后的数值/封装冲突且无唯一免歧义替代料号，已自动清除旧料号";
        return out;
    }

    out.action = SkuReconcileAction::KeepExisting;
    return out;
}

}  // namespace lixteen::library
