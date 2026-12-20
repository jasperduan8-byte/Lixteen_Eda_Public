#include "lixteen/library/project_library_ingestor.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/sexpr.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

namespace lixteen::library
{

namespace
{

inline std::string Lower(std::string_view s) { return lixteen::util::ToLowerAscii(s); }
inline std::string Trim(std::string_view s) { return lixteen::util::TrimAscii(s); }
using lixteen::util::PathToUtf8;
using lixteen::util::StripLibPrefix;

std::string ReadAllText(const std::filesystem::path& p)
{
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open()) return {};
    return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
}

bool WriteAllText(const std::filesystem::path& p, std::string_view content, std::string* out_err)
{
    std::error_code ec;
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        if (out_err) *out_err = "无法写入文件: " + PathToUtf8(p);
        return false;
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    return ofs.good();
}

std::string FmtCoord(double v)
{
    if (!std::isfinite(v) || std::abs(v) < 1e-6) return "0";
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%.4f", v);
    std::string s(buf);
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s.empty() ? "0" : s;
}

/// Preserves exact project component/footprint identity while ensuring Windows filename & KiCad token safety.
std::string SanitizeExactProjectName(std::string_view raw)
{
    std::string s = Trim(raw);
    if (const std::size_t col = s.rfind(':'); col != std::string::npos)
        s = s.substr(col + 1);
    std::string out;
    out.reserve(s.size());
    bool lastUnderscore = false;
    for (unsigned char ch : s)
    {
        if (std::isalnum(ch) || ch == '-' || ch == '.' || ch == '+' || ch >= 0x80)
        {
            out.push_back(static_cast<char>(ch));
            lastUnderscore = false;
        }
        else if (ch == '_' || ch == ' ' || ch == '(' || ch == ')' || ch == '/' || ch == '\\' || ch == ',')
        {
            if (!out.empty() && !lastUnderscore)
            {
                out.push_back('_');
                lastUnderscore = true;
            }
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    out = lixteen::util::SanitizeSafeFileStem(out, "LX_Item");
    return out;
}

bool ExtractBalancedExpr(std::string_view src, std::size_t startPos, std::string_view& outSlice, std::size_t& outEnd)
{
    if (startPos >= src.size() || src[startPos] != '(') return false;
    int  depth   = 0;
    bool inQuote = false;
    bool escaped = false;
    for (std::size_t i = startPos; i < src.size(); ++i)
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
                outSlice = src.substr(startPos, i - startPos + 1);
                outEnd   = i + 1;
                return true;
            }
        }
    }
    return false;
}

std::string ExtractQuotedAfter(std::string_view s, std::size_t fromPos)
{
    const std::size_t q1 = s.find('"', fromPos);
    if (q1 == std::string_view::npos) return {};
    std::string out;
    for (std::size_t i = q1 + 1; i < s.size(); ++i)
    {
        if (s[i] == '\\' && i + 1 < s.size()) { out.push_back(s[++i]); continue; }
        if (s[i] == '"') return out;
        out.push_back(s[i]);
    }
    return {};
}

std::string ExtractSymbolProperty(std::string_view symBlock, std::string_view propName)
{
    const std::string needle = "(property \"" + std::string(propName) + "\"";
    std::size_t p = symBlock.find(needle);
    if (p == std::string_view::npos) return {};
    return ExtractQuotedAfter(symBlock, p + needle.size());
}

/// Strictly parses KiCad sub-symbol suffix `_<unit>_<style>` (unit in 0..64, style in 0..2).
/// Never mistakes package tokens like `FB_0402` for unit 402!
bool ParseStrictKiCadSubSymbolSuffix(std::string_view subName,
                                     std::size_t&     outPrefixLen,
                                     int&             outUnit,
                                     int&             outStyle)
{
    const std::size_t u2 = subName.rfind('_');
    if (u2 == std::string_view::npos || u2 == 0 || u2 + 1 >= subName.size()) return false;
    const std::size_t u1 = subName.rfind('_', u2 - 1);
    if (u1 == std::string_view::npos || u1 == 0 || u2 <= u1 + 1) return false;

    const std::string_view unitStr  = subName.substr(u1 + 1, u2 - u1 - 1);
    const std::string_view styleStr = subName.substr(u2 + 1);
    auto isShortDigits = [](std::string_view sv, std::size_t maxLen) {
        if (sv.empty() || sv.size() > maxLen) return false;
        for (unsigned char c : sv)
            if (!std::isdigit(c)) return false;
        return true;
    };
    if (!isShortDigits(unitStr, 2) || !isShortDigits(styleStr, 1)) return false;
    const int u = std::atoi(std::string(unitStr).c_str());
    const int st = std::atoi(std::string(styleStr).c_str());
    if (u < 0 || u > 64 || st < 0 || st > 2) return false;

    outPrefixLen = u1;
    outUnit      = u;
    outStyle     = st;
    return true;
}

/// Rewrites BOTH the outer `(symbol "Lib:OldName" ...)` header AND ALL inner KiCad sub-symbol
/// headers `(symbol "OldName_0_1" ...)` / `(symbol "OldName_1_1" ...)` cleanly to `newName`.
std::string RewriteSymbolBlockHeaderName(std::string_view symBlock, std::string_view newName)
{
    std::string out(symBlock);
    const std::size_t q1 = out.find('"');
    const std::size_t q2 = (q1 != std::string::npos) ? out.find('"', q1 + 1) : std::string::npos;
    if (q1 == std::string::npos || q2 == std::string::npos || newName.empty()) return out;

    const std::string escNew = lixteen::util::EscapeSexprString(newName);
    out.replace(q1 + 1, q2 - q1 - 1, escNew);

    // Rewrite every nested `(symbol "<prefix>_<unit>_<style>"` sub-symbol cleanly!
    std::size_t pos = q1 + 1 + escNew.size() + 1;
    while ((pos = out.find("(symbol \"", pos)) != std::string::npos)
    {
        const std::size_t ns = pos + 9;
        const std::size_t ne = out.find('"', ns);
        if (ne == std::string::npos) break;
        const std::string subName = out.substr(ns, ne - ns);
        std::size_t prefLen = 0;
        int unit = 0, style = 0;
        if (ParseStrictKiCadSubSymbolSuffix(subName, prefLen, unit, style))
        {
            const std::string suffix = subName.substr(prefLen);  // e.g. "_1_1"
            const std::string repl   = escNew + suffix;
            out.replace(ns, ne - ns, repl);
            pos = ns + repl.size() + 1;
        }
        else
        {
            pos = ne + 1;
        }
    }
    return out;
}

void RewriteSymbolFootprintProperty(std::string& symBlock, std::string_view mappedFpid)
{
    if (mappedFpid.empty()) return;
    const std::string needle = "(property \"Footprint\" \"";
    const std::size_t p = symBlock.find(needle);
    if (p == std::string::npos) return;
    const std::size_t vs = p + needle.size();
    std::size_t ve = vs;
    bool esc = false;
    for (; ve < symBlock.size(); ++ve)
    {
        if (esc) { esc = false; continue; }
        if (symBlock[ve] == '\\') { esc = true; continue; }
        if (symBlock[ve] == '"') break;
    }
    if (ve < symBlock.size())
    {
        symBlock.replace(vs, ve - vs, lixteen::util::EscapeSexprString(mappedFpid));
    }
}

void RewriteSymbolPropertyValue(std::string& symBlock, std::string_view propName, std::string_view newVal)
{
    if (propName.empty()) return;
    const std::string needle = "(property \"" + std::string(propName) + "\" \"";
    const std::size_t p = symBlock.find(needle);
    if (p == std::string::npos) return;
    const std::size_t vs = p + needle.size();
    std::size_t ve = vs;
    bool esc = false;
    for (; ve < symBlock.size(); ++ve)
    {
        if (esc) { esc = false; continue; }
        if (symBlock[ve] == '\\') { esc = true; continue; }
        if (symBlock[ve] == '"') break;
    }
    if (ve < symBlock.size())
    {
        symBlock.replace(vs, ve - vs, lixteen::util::EscapeSexprString(newVal));
    }
}

std::vector<std::string> ExtractSymbolPinNumbers(std::string_view symBlock)
{
    std::vector<std::string> nums;
    std::size_t pos = 0;
    while ((pos = symBlock.find("(pin ", pos)) != std::string_view::npos)
    {
        std::string_view pinSl;
        std::size_t endP = 0;
        if (!ExtractBalancedExpr(symBlock, pos, pinSl, endP))
        {
            pos += 5;
            continue;
        }
        pos = endP;
        const std::size_t np = pinSl.find("(number \"");
        if (np != std::string_view::npos)
        {
            const std::size_t ns = np + 9;
            const std::size_t ne = pinSl.find('"', ns);
            if (ne != std::string_view::npos)
            {
                std::string n(pinSl.substr(ns, ne - ns));
                if (!n.empty()) nums.push_back(std::move(n));
            }
        }
    }
    std::sort(nums.begin(), nums.end());
    nums.erase(std::unique(nums.begin(), nums.end()), nums.end());
    return nums;
}

std::string ShapesDirForFpLib(std::string_view fpLibNick)
{
    if (fpLibNick.rfind("LX_FP_", 0) == 0)
    {
        return "LX_3D_" + std::string(fpLibNick.substr(6)) + ".3dshapes";
    }
    return "LX_3D_User.3dshapes";
}

std::string SuggestStandardSymbolTarget(const ProjectIngestItem& item, const PartsDatabase& db)
{
    const std::string cat    = Lower(item.category);
    const std::string refPfx = Lower(Trim(ExtractSymbolProperty(item.raw_sym_block, "Reference")));
    const std::string hay    = Lower(item.original_name + " " + item.value + " " + item.specs + " " + item.mapped_footprint_fpid);
    auto tryId = [&](const std::string& symId) -> std::string {
        if (const auto* s = db.FindSymbol(symId))
        {
            if (s->pin_count <= 0 || item.pin_count <= 0 || s->pin_count == item.pin_count)
                return s->symbol_id;
        }
        return {};
    };

    if (item.pin_count == 2)
    {
        if (cat == "capacitor" || refPfx == "c" || refPfx == "cp")
        {
            if (hay.find("tant") != std::string::npos || hay.find("钽") != std::string::npos)
                if (auto id = tryId(std::string(kLxSymPassive) + ":C_Tantalum"); !id.empty()) return id;
            if (hay.find("elec") != std::string::npos || hay.find("pol") != std::string::npos ||
                hay.find("电解") != std::string::npos || hay.find("固态") != std::string::npos ||
                hay.find("cp_") != std::string::npos || refPfx == "cp")
                if (auto id = tryId(std::string(kLxSymPassive) + ":C_Electrolytic"); !id.empty()) return id;
            if (auto id = tryId(std::string(kLxSymPassive) + ":C"); !id.empty()) return id;
        }
        else if (cat == "resistor" || refPfx == "r")
        {
            if (auto id = tryId(std::string(kLxSymPassive) + ":R"); !id.empty()) return id;
        }
        else if (cat == "inductor" || refPfx == "l" || refPfx == "fb")
        {
            if (refPfx == "fb" || hay.find("bead") != std::string::npos || hay.find("ferrite") != std::string::npos ||
                hay.find("磁珠") != std::string::npos || hay.rfind("fb", 0) == 0)
                if (auto id = tryId(std::string(kLxSymPassive) + ":FB"); !id.empty()) return id;
            if (auto id = tryId(std::string(kLxSymPassive) + ":L"); !id.empty()) return id;
        }
        else if (cat == "diode_mos" || cat == "discrete" || refPfx == "d" || refPfx == "led")
        {
            if (refPfx == "led" || hay.find("led") != std::string::npos)
                if (auto id = tryId(std::string(kLxSymDiscrete) + ":LED"); !id.empty()) return id;
            if (hay.find("tvs") != std::string::npos || hay.find("esd") != std::string::npos)
                if (auto id = tryId(std::string(kLxSymDiscrete) + ":D_TVS"); !id.empty()) return id;
            if (hay.find("schottky") != std::string::npos || hay.find("肖特基") != std::string::npos)
                if (auto id = tryId(std::string(kLxSymDiscrete) + ":D_Schottky"); !id.empty()) return id;
            if (hay.find("zener") != std::string::npos || hay.find("稳压") != std::string::npos)
                if (auto id = tryId(std::string(kLxSymDiscrete) + ":D_Zener"); !id.empty()) return id;
            if (auto id = tryId(std::string(kLxSymDiscrete) + ":D"); !id.empty()) return id;
        }
        else if (cat == "crystal_clock" || cat == "crystal" || refPfx == "y" || refPfx == "x")
        {
            if (auto id = tryId(std::string(kLxSymConnMech) + ":Crystal"); !id.empty()) return id;
        }
        else if (cat == "switch_relay" || refPfx == "sw")
        {
            if (auto id = tryId(std::string(kLxSymConnMech) + ":SW_Push"); !id.empty()) return id;
        }
    }
    else if (item.pin_count == 3 && (cat == "diode_mos" || cat == "discrete" || refPfx == "q"))
    {
        if (hay.find("pmos") != std::string::npos || hay.find("p-ch") != std::string::npos)
            if (auto id = tryId(std::string(kLxSymDiscrete) + ":Q_PMOS_GSD"); !id.empty()) return id;
        if (hay.find("nmos") != std::string::npos || hay.find("mos") != std::string::npos || hay.find("fet") != std::string::npos)
            if (auto id = tryId(std::string(kLxSymDiscrete) + ":Q_NMOS_GSD"); !id.empty()) return id;
        if (hay.find("pnp") != std::string::npos)
            if (auto id = tryId(std::string(kLxSymDiscrete) + ":Q_PNP_BEC"); !id.empty()) return id;
        if (auto id = tryId(std::string(kLxSymDiscrete) + ":Q_NPN_BEC"); !id.empty()) return id;
    }
    else if (item.pin_count == 4 && (cat == "crystal_clock" || cat == "crystal" || refPfx == "y" || refPfx == "x"))
    {
        if (auto id = tryId(std::string(kLxSymConnMech) + ":Crystal_4Pin"); !id.empty()) return id;
    }
    else if (item.pin_count == 4 && (cat == "switch_relay" || refPfx == "sw"))
    {
        if (auto id = tryId(std::string(kLxSymConnMech) + ":SW_Push_4Pin"); !id.empty()) return id;
    }

    // Fallback: exact symbol name match in standard libraries
    if (!item.standardized_name.empty())
    {
        if (const auto* s = db.FindSymbol(item.standardized_name))
        {
            if (s->lib_nick != kLxSymUser && (s->pin_count <= 0 || item.pin_count <= 0 || s->pin_count == item.pin_count))
                return s->symbol_id;
        }
    }
    return {};
}

void RemoveExistingTopLevelSymbolBlock(std::string& symLibText, std::string_view symName)
{
    const std::string needle = "(symbol \"" + lixteen::util::EscapeSexprString(symName) + "\"";
    std::size_t pos = symLibText.find(needle);
    while (pos != std::string::npos)
    {
        std::string_view slice;
        std::size_t endPos = 0;
        if (!ExtractBalancedExpr(symLibText, pos, slice, endPos)) break;
        while (endPos < symLibText.size() && (symLibText[endPos] == '\r' || symLibText[endPos] == '\n')) ++endPos;
        while (pos > 0 && (symLibText[pos - 1] == '\t' || symLibText[pos - 1] == ' ')) --pos;
        symLibText.erase(pos, endPos - pos);
        pos = symLibText.find(needle);
    }
}

void CountSymbolPinsAndUnits(std::string_view symBlock, int& outPins, int& outUnits)
{
    outPins  = 0;
    outUnits = 1;
    std::size_t pp = 0;
    while ((pp = symBlock.find("(pin ", pp)) != std::string_view::npos)
    {
        ++outPins;
        pp += 5;
    }
    std::size_t sp = 9;
    while ((sp = symBlock.find("(symbol \"", sp)) != std::string_view::npos)
    {
        const std::size_t ns = sp + 9;
        const std::size_t ne = symBlock.find('"', ns);
        if (ne == std::string_view::npos) break;
        std::size_t prefLen = 0;
        int u = 0, st = 0;
        if (ParseStrictKiCadSubSymbolSuffix(symBlock.substr(ns, ne - ns), prefLen, u, st))
        {
            if (u >= 1 && u > outUnits) outUnits = u;
        }
        sp = ne + 1;
    }
}

std::string SymbolCategoryFromPartCategory(std::string_view partCat)
{
    const std::string c = Lower(Trim(partCat));
    if (c == "resistor" || c == "capacitor" || c == "inductor" || c == "passive") return "passive";
    if (c == "discrete") return "discrete";
    if (c == "power_ic") return "power_ic";
    if (c == "mcu_mpu") return "mcu_mpu";
    if (c == "connector_mech" || c == "connector") return "connector";
    if (c == "power_net") return "power_net";
    return "analog_logic";
}

std::string CanonicalFootprintFamily(std::string_view rawFamily, std::string_view fpName, int pinCount)
{
    const std::string f = Lower(Trim(rawFamily));
    const std::string n = Lower(Trim(fpName));
    if (f == "chip" || f == "power_ind" || f == "sot_sod" || f == "soic_tssop" ||
        f == "qfn_qfp" || f == "connector" || f == "crystal_sw")
    {
        return f;
    }
    if (f == "discrete") return "sot_sod";
    if (f == "ic_dual") return "soic_tssop";
    if (f == "ic_quad") return "qfn_qfp";
    if (f == "conn") return "connector";

    if (n.find("bga") != std::string::npos || n.find("wlcsp") != std::string::npos ||
        n.find("qfn") != std::string::npos || n.find("qfp") != std::string::npos ||
        n.find("lga") != std::string::npos)
        return "qfn_qfp";
    if (n.find("soic") != std::string::npos || n.find("sop") != std::string::npos ||
        n.find("tssop") != std::string::npos || n.find("msop") != std::string::npos ||
        n.find("dfn") != std::string::npos)
        return "soic_tssop";
    if (n.find("sot") != std::string::npos || n.find("sod") != std::string::npos ||
        n.find("sma") != std::string::npos || n.find("smb") != std::string::npos ||
        n.find("to-252") != std::string::npos || n.find("to-263") != std::string::npos)
        return "sot_sod";
    if (n.find("xtal") != std::string::npos || n.find("crystal") != std::string::npos ||
        n.find("sw_") != std::string::npos || n.find("tact") != std::string::npos)
        return "crystal_sw";
    if (pinCount == 2 && (n.find("0201") != std::string::npos || n.find("0402") != std::string::npos ||
                          n.find("0603") != std::string::npos || n.find("0805") != std::string::npos ||
                          n.find("1206") != std::string::npos || n.find("2512") != std::string::npos))
        return "chip";
    return "connector";
}

/// Removes all direct-child S-expr clauses matching `tag` (e.g. "(net ", "(uuid ", "(path ") inside `block`.
void StripDirectOrNestedClauses(std::string& block, const std::vector<std::string>& tags, bool topLevelOnly)
{
    for (const auto& tag : tags)
    {
        std::size_t pos = 1;
        while ((pos = block.find(tag, pos)) != std::string::npos)
        {
            if (topLevelOnly)
            {
                // Compute nesting depth at `pos`
                int depth = 0;
                bool inQ = false, esc = false;
                for (std::size_t i = 0; i < pos; ++i)
                {
                    const char c = block[i];
                    if (inQ) { if (esc) esc = false; else if (c == '\\') esc = true; else if (c == '"') inQ = false; continue; }
                    if (c == '"') inQ = true;
                    else if (c == '(') ++depth;
                    else if (c == ')') --depth;
                }
                if (depth != 1)
                {
                    pos += tag.size();
                    continue;
                }
            }
            std::string_view slice;
            std::size_t endPos = 0;
            if (!ExtractBalancedExpr(block, pos, slice, endPos))
            {
                pos += tag.size();
                continue;
            }
            while (endPos < block.size() && (block[endPos] == ' ' || block[endPos] == '\t')) ++endPos;
            if (endPos < block.size() && block[endPos] == '\r') ++endPos;
            if (endPos < block.size() && block[endPos] == '\n') ++endPos;
            block.erase(pos, endPos - pos);
        }
    }
}

bool ExtractTopLevelFootprintAtAndLayer(std::string_view fpSlice, double& outRotDeg, bool& outIsBottom)
{
    outRotDeg   = 0.0;
    outIsBottom = false;
    int depth   = 0;
    bool inQ = false, esc = false;
    for (std::size_t i = 0; i < fpSlice.size(); ++i)
    {
        const char c = fpSlice[i];
        if (inQ) { if (esc) esc = false; else if (c == '\\') esc = true; else if (c == '"') inQ = false; continue; }
        if (c == '"') { inQ = true; continue; }
        if (c == '(')
        {
            ++depth;
            if (depth == 2)
            {
                if (fpSlice.substr(i, 4) == "(at ")
                {
                    std::string_view atSl;
                    std::size_t endP = 0;
                    if (ExtractBalancedExpr(fpSlice, i, atSl, endP))
                    {
                        std::istringstream iss{std::string(atSl.substr(4, atSl.size() > 5 ? atSl.size() - 5 : 0))};
                        double bx = 0, by = 0, brot = 0;
                        if (iss >> bx >> by)
                        {
                            if (iss >> brot) outRotDeg = brot;
                        }
                    }
                }
                else if (fpSlice.substr(i, 7) == "(layer ")
                {
                    std::string_view laySl;
                    std::size_t endP = 0;
                    if (ExtractBalancedExpr(fpSlice, i, laySl, endP))
                    {
                        if (laySl.find("B.Cu") != std::string_view::npos) outIsBottom = true;
                    }
                }
            }
        }
        else if (c == ')')
        {
            --depth;
        }
    }
    return true;
}

/// Converts a board-placed `(footprint ...)` instance extracted from `.kicad_pcb` into a 100% valid,
/// standalone KiCad 10 `.kicad_mod` library footprint without altering ANY pad copper geometry or drills.
std::string ConvertBoardFootprintInstanceToLibraryMod(std::string_view pcbFpSlice, std::string_view targetName)
{
    double boardRot = 0.0;
    bool   isBottom = false;
    ExtractTopLevelFootprintAtAndLayer(pcbFpSlice, boardRot, isBottom);

    std::string out(pcbFpSlice);

    // 1. Rewrite header footprint name & ensure standalone .kicad_mod `(version ...)` + `(generator ...)`
    {
        const std::size_t fpPos = out.find("(footprint ");
        if (fpPos != std::string::npos)
        {
            std::size_t tokStart = fpPos + 11;
            while (tokStart < out.size() && (out[tokStart] == ' ' || out[tokStart] == '\t')) ++tokStart;
            const std::string escNm = lixteen::util::EscapeSexprString(targetName);
            std::size_t       afterHeader = std::string::npos;
            if (tokStart < out.size() && out[tokStart] == '"')
            {
                const std::size_t q2 = out.find('"', tokStart + 1);
                if (q2 != std::string::npos)
                {
                    out.replace(tokStart + 1, q2 - tokStart - 1, escNm);
                    afterHeader = tokStart + 1 + escNm.size() + 1;
                }
            }
            else if (tokStart < out.size())
            {
                std::size_t tokEnd = tokStart;
                while (tokEnd < out.size() && !std::isspace(static_cast<unsigned char>(out[tokEnd])) &&
                       out[tokEnd] != '(' && out[tokEnd] != ')')
                {
                    ++tokEnd;
                }
                if (tokEnd > tokStart)
                {
                    const std::string quoted = "\"" + escNm + "\"";
                    out.replace(tokStart, tokEnd - tokStart, quoted);
                    afterHeader = tokStart + quoted.size();
                }
            }
            if (afterHeader != std::string::npos && out.find("(version ", 0) == std::string::npos)
            {
                out.insert(afterHeader, "\n\t(version 20241229)\n\t(generator \"lixteen_project_ingestor\")");
            }
        }
    }

    // 2. Strip board-placement-only top-level clauses (never valid in .kicad_mod library files!)
    StripDirectOrNestedClauses(
        out,
        {"(at ", "(path ", "(sheetfile ", "(sheetname ", "(tedit ", "(tstamp ", "(uuid "},
        /*topLevelOnly=*/true);

    // 3. Strip pad-level board-instance net/uuid clauses (KiCad refuses .kicad_mod containing `(net ...)`!)
    StripDirectOrNestedClauses(
        out,
        {"(net ", "(uuid ", "(tstamp ", "(pinfunction ", "(pintype "},
        /*topLevelOnly=*/false);

    // 4. Normalize Reference instance text (e.g. "J3" / "U12" -> "REF**")
    {
        auto resetRefTag = [&](const std::string& pfx) {
            const std::size_t p = out.find(pfx);
            if (p == std::string::npos) return;
            const std::size_t q1 = out.find('"', p + pfx.size());
            const std::size_t q2 = (q1 != std::string::npos) ? out.find('"', q1 + 1) : std::string::npos;
            if (q1 != std::string::npos && q2 != std::string::npos && q2 - p < 64)
            {
                out.replace(q1 + 1, q2 - q1 - 1, "REF**");
            }
        };
        resetRefTag("(property \"Reference\" ");
        resetRefTag("(fp_text reference ");
    }

    // 5. Undo board placement rotation on pad `(at px py padRot)` clauses & un-mirror B.Cu instances!
    // Guard against double-rotating footprints whose imported `.kicad_pcb` already stored local pad angles:
    // test both candidates when `boardRot != 0` and refuse any transform that introduces copper pad shorts!
    if (std::abs(boardRot) > 0.01 || isBottom)
    {
        auto applyPadTransform = [&](std::string text, bool subtractBoardRot) -> std::string {
            std::size_t p = 0;
            while ((p = text.find("(pad ", p)) != std::string::npos)
            {
                std::string_view padSl;
                std::size_t padEnd = 0;
                if (!ExtractBalancedExpr(text, p, padSl, padEnd)) { p += 5; continue; }
                const std::size_t atRel = padSl.find("(at ");
                if (atRel != std::string_view::npos)
                {
                    std::string_view atSl;
                    std::size_t atEndRel = 0;
                    if (ExtractBalancedExpr(padSl, atRel, atSl, atEndRel))
                    {
                        std::istringstream iss{std::string(atSl.substr(4, atSl.size() > 5 ? atSl.size() - 5 : 0))};
                        double px = 0, py = 0, pang = 0;
                        const bool hasXY  = static_cast<bool>(iss >> px >> py);
                        const bool hasAng = hasXY && static_cast<bool>(iss >> pang);
                        if (hasXY)
                        {
                            double newY   = isBottom ? -py : py;
                            double newAng = hasAng ? pang : 0.0;
                            if (subtractBoardRot)
                            {
                                if (isBottom) newAng = std::fmod(boardRot - newAng + 720.0, 360.0);
                                else          newAng = std::fmod(newAng - boardRot + 720.0, 360.0);
                            }
                            else if (isBottom && hasAng)
                            {
                                newAng = std::fmod(-newAng + 720.0, 360.0);
                            }
                            if (std::abs(newAng - 360.0) < 0.01 || std::abs(newAng) < 0.01) newAng = 0.0;
                            std::string repl = "(at " + FmtCoord(px) + " " + FmtCoord(newY);
                            if (std::abs(newAng) > 0.01) repl += " " + FmtCoord(newAng);
                            repl += ")";
                            text.replace(p + atRel, atEndRel - atRel, repl);
                            const std::ptrdiff_t delta =
                                static_cast<std::ptrdiff_t>(repl.size()) - static_cast<std::ptrdiff_t>(atEndRel - atRel);
                            padEnd = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(padEnd) + delta);
                        }
                    }
                }
                p = padEnd;
            }
            return text;
        };

        std::string candSub  = applyPadTransform(out, true);
        if (std::abs(boardRot) > 0.01)
        {
            std::string candKeep = applyPadTransform(out, false);
            const auto lrcSub  = AuditLibraryItemLrc({}, candSub, targetName, {}, {}, "user");
            const auto lrcKeep = AuditLibraryItemLrc({}, candKeep, targetName, {}, {}, "user");
            // If subtracting boardRot caused a pad short/clearance failure that keeping local angles avoids,
            // the source PCB already used footprint-local pad rotations (e.g. Altium/KiCad local export).
            if (lrcSub.dimensions.valid && lrcKeep.dimensions.valid &&
                lrcSub.dimensions.min_clearance_mm < 0.08 &&
                lrcKeep.dimensions.min_clearance_mm > lrcSub.dimensions.min_clearance_mm + 0.05)
            {
                out = std::move(candKeep);
            }
            else
            {
                out = std::move(candSub);
            }
        }
        else
        {
            out = std::move(candSub);
        }
    }

    if (isBottom)
    {
        // Un-mirror Y on graphic primitives `(start x y)`, `(mid x y)`, `(end x y)`, `(center x y)`, `(xy x y)`
        for (const char* kw : {"(start ", "(mid ", "(end ", "(center ", "(xy "})
        {
            const std::size_t klen = std::char_traits<char>::length(kw);
            std::size_t p = 0;
            while ((p = out.find(kw, p)) != std::string::npos)
            {
                std::string_view sl;
                std::size_t endP = 0;
                if (!ExtractBalancedExpr(out, p, sl, endP)) { p += klen; continue; }
                std::istringstream iss{std::string(sl.substr(klen, sl.size() > klen + 1 ? sl.size() - klen - 1 : 0))};
                double gx = 0, gy = 0;
                if (iss >> gx >> gy)
                {
                    const std::string repl = std::string(kw) + FmtCoord(gx) + " " + FmtCoord(-gy) + ")";
                    out.replace(p, endP - p, repl);
                    p += repl.size();
                }
                else
                {
                    p = endP;
                }
            }
        }
        // Also mirror (fp_text ... (at x y [rot])) & (property ... (at x y [rot])) Y coordinates cleanly
        for (const char* ptag : {"(fp_text ", "(property "})
        {
            const std::size_t plen = std::char_traits<char>::length(ptag);
            std::size_t p = 0;
            while ((p = out.find(ptag, p)) != std::string::npos)
            {
                std::string_view psl;
                std::size_t pend = 0;
                if (!ExtractBalancedExpr(out, p, psl, pend)) { p += plen; continue; }
                const std::size_t atRel = psl.find("(at ");
                if (atRel != std::string_view::npos)
                {
                    std::string_view atSl;
                    std::size_t atEndRel = 0;
                    if (ExtractBalancedExpr(psl, atRel, atSl, atEndRel))
                    {
                        std::istringstream iss{std::string(atSl.substr(4, atSl.size() > 5 ? atSl.size() - 5 : 0))};
                        double tx = 0, ty = 0, tang = 0;
                        const bool hasXY  = static_cast<bool>(iss >> tx >> ty);
                        const bool hasAng = hasXY && static_cast<bool>(iss >> tang);
                        if (hasXY)
                        {
                            std::string rest;
                            std::getline(iss, rest);
                            std::string repl = "(at " + FmtCoord(tx) + " " + FmtCoord(-ty);
                            if (hasAng) repl += " " + FmtCoord(tang);
                            if (!rest.empty()) repl += rest;
                            repl += ")";
                            out.replace(p + atRel, atEndRel - atRel, repl);
                            const std::ptrdiff_t delta =
                                static_cast<std::ptrdiff_t>(repl.size()) - static_cast<std::ptrdiff_t>(atEndRel - atRel);
                            pend = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(pend) + delta);
                        }
                    }
                }
                p = pend;
            }
        }
        // Swap B.* <-> F.* layer names cleanly via temporary marker (quoted & unquoted)
        auto swapPair = [&](const std::string& a, const std::string& b) {
            const std::string tmp = "__LX_SWAP_LAYER__";
            auto replaceAll = [&](const std::string& from, const std::string& to) {
                std::size_t pos = 0;
                while ((pos = out.find(from, pos)) != std::string::npos)
                {
                    out.replace(pos, from.size(), to);
                    pos += to.size();
                }
            };
            replaceAll(a, tmp);
            replaceAll(b, a);
            replaceAll(tmp, b);
        };
        swapPair("\"B.Cu\"", "\"F.Cu\"");
        swapPair("\"B.Paste\"", "\"F.Paste\"");
        swapPair("\"B.Mask\"", "\"F.Mask\"");
        swapPair("\"B.SilkS\"", "\"F.SilkS\"");
        swapPair("\"B.Fab\"", "\"F.Fab\"");
        swapPair("\"B.CrtYd\"", "\"F.CrtYd\"");
        swapPair("layer B.Cu)", "layer F.Cu)");
        swapPair("layer B.Paste)", "layer F.Paste)");
        swapPair("layer B.Mask)", "layer F.Mask)");
        swapPair("layer B.SilkS)", "layer F.SilkS)");
        swapPair("layer B.Fab)", "layer F.Fab)");
        swapPair("layer B.CrtYd)", "layer F.CrtYd)");
        swapPair("layers B.Cu", "layers F.Cu");
        swapPair("layers B.Paste", "layers F.Paste");
        swapPair("layers B.Mask", "layers F.Mask");
    }

    return out;
}

std::filesystem::path FindMatching3dModelFile(const std::filesystem::path& projectDir,
                                              const std::filesystem::path& modFile)
{
    std::error_code ec;
    const std::string stem = PathToUtf8(modFile.stem());
    const std::vector<std::filesystem::path> candDirs = {
        modFile.parent_path() / "3d",
        projectDir / "3d",
        projectDir / "3dmodels",
    };
    for (const auto& d : candDirs)
    {
        if (!std::filesystem::exists(d, ec)) continue;
        for (const char* ext : {".step", ".stp", ".wrl"})
        {
            const auto p = d / (stem + ext);
            if (std::filesystem::exists(p, ec)) return p;
        }
    }
    return {};
}

}  // namespace

ProjectIngestPlan ScanProjectForLibraryIngest(
    const std::filesystem::path& project_dir,
    const PartsDatabase&         db)
{
    ProjectIngestPlan plan;
    plan.project_dir = project_dir;
    std::error_code ec;
    if (project_dir.empty() || !std::filesystem::exists(project_dir, ec)) return plan;

    std::set<std::string> seenFpLow;
    std::set<std::string> seenSymLow;
    std::map<std::string, std::string> rawToStdFpMap;

    auto addFootprintCandidate = [&](const std::string& rawName,
                                     const std::string& rawModText,
                                     const std::string& sourceFile,
                                     const std::filesystem::path& source3d,
                                     bool fromPcbInstance)
    {
        if (rawName.empty() || rawModText.empty()) return;
        const std::string keyLow = Lower(rawName);
        if (!seenFpLow.insert(keyLow).second) return;

        // Preserve exact project identity! Only normalize simple 2-pin passives (0201/0402/0603/0805/1206) when pad_count == 2.
        const std::string exactCleanName = SanitizeExactProjectName(rawName);
        const std::string cleanModSrc =
            fromPcbInstance ? ConvertBoardFootprintInstanceToLibraryMod(rawModText, exactCleanName)
                            : rawModText;

        const auto probe = SanitizeKicadModAndAuditDfm(cleanModSrc);
        if (!probe.ok || probe.pad_count <= 0) return;

        const std::string mount = (probe.has_tht && !probe.has_smd) ? "THT" : "SMD";
        const auto normHint = NormalizeFootprintNameToLixteenStandard(
            rawName, {}, probe.pad_count, probe.pitch_mm, probe.body_w_mm, probe.body_h_mm,
            probe.ep_w_mm, probe.ep_h_mm, mount);

        const bool isVerifiedSimpleChip = (probe.pad_count == 2 && normHint.package_family == "chip" && normHint.is_reusable_std);
        const std::string targetFpName = isVerifiedSimpleChip ? normHint.fp_name : exactCleanName;
        const std::string baseFpName   = StripFootprintDensitySuffix(targetFpName);
        const std::string canonicalFam = CanonicalFootprintFamily(normHint.package_family, rawName, probe.pad_count);

        FootprintGeometryHint gh;
        gh.mount_type = mount;
        gh.pin_count  = probe.pad_count;
        gh.pitch_mm   = probe.pitch_mm;
        gh.body_w_mm  = probe.body_w_mm;
        gh.body_h_mm  = probe.body_h_mm;
        gh.has_ep     = probe.has_ep;
        gh.ep_w_mm    = probe.ep_w_mm;
        gh.ep_h_mm    = probe.ep_h_mm;
        const std::string geomFp = ComputeFootprintGeometryFingerprint(gh);

        // STRICT MANUFACTURING FIDELITY:
        // Never alter existing copper pads, drills, mask, paste, or silkscreen strokes!
        // Only update the header name, bind local 3D model if provided, and add F.CrtYd ONLY if completely absent.
        FootprintDfmSanitizeOptions sopts;
        sopts.target_silk_width_mm      = 0.10;
        sopts.courtyard_excess_mm       = 0.20;
        sopts.rewrite_footprint_name    = true;
        sopts.enforce_fine_silkscreen   = false;
        sopts.ensure_courtyard          = true;
        sopts.ensure_pin1_marker        = false;
        sopts.bind_3d_model_if_provided = !source3d.empty();

        const std::string modelExt = source3d.empty() ? ".step" : Lower(PathToUtf8(source3d.extension()));
        const std::string m3dUri = source3d.empty()
                                       ? std::string()
                                       : ("${KICAD10_3DMODEL_DIR}/LX_3D_User.3dshapes/" + baseFpName + modelExt);
        const auto cleanRes = SanitizeKicadModAndAuditDfm(cleanModSrc, targetFpName, m3dUri, sopts);

        ProjectIngestItem item;
        item.kind               = IngestItemKind::Footprint;
        item.original_name      = rawName;
        item.source_file        = sourceFile;
        item.standardized_name  = targetFpName;
        item.target_lib_nick    = kLxFpUser;
        item.raw_mod_text       = rawModText;
        item.sanitized_mod_text = cleanRes.sanitized_mod_text;
        item.geom_fingerprint   = geomFp;
        item.source_3d_path     = source3d;
        item.pin_count          = cleanRes.pad_count;
        item.pitch_mm           = cleanRes.pitch_mm;
        item.body_w_mm          = cleanRes.body_w_mm;
        item.body_h_mm          = cleanRes.body_h_mm;
        item.mount_type         = mount;
        item.package_family     = canonicalFam;
        for (const auto& iss : cleanRes.issues)
        {
            if (iss.severity == "warning" || iss.severity == "error") ++item.dfm_warning_count;
        }
        {
            const auto lrc = AuditLibraryItemLrc({}, item.sanitized_mod_text, targetFpName, canonicalFam, source3d, "user");
            item.lrc_error_count   = lrc.error_count;
            item.lrc_warning_count = lrc.warning_count;
            item.lrc_summary       = lrc.summary;
        }

        // STRICT DEDUP: Never silently replace a custom project footprint with a generic builtin guess!
        // Match an existing library entry ONLY when:
        //  (a) It's a verified 2-pin standard chip (R/C/L 0402..2512) matching builtin, OR
        //  (b) Its exact raw/target name matches an existing user/lcsc/ai footprint ID, OR
        //  (c) Its exact raw name equals a standard builtin's `standard_code` / `footprint_id` (e.g. "SOIC-8"),
        //      and even then ONLY mark IdenticalInLibrary if pad count, body W/H, and pitch ALL match!
        const FootprintRecord* existing = nullptr;
        if (isVerifiedSimpleChip)
        {
            existing = db.FindFootprint(normHint.full_fpid);
            if (!existing) existing = db.FindFootprint(targetFpName);
        }
        else
        {
            const FootprintRecord* cand = db.FindFootprint(std::string(kLxFpUser) + ":" + targetFpName);
            if (!cand) cand = db.FindFootprint(targetFpName);
            if (cand)
            {
                const std::string rawLow = Lower(rawName);
                const std::string tgtLow = Lower(targetFpName);
                if (cand->source_kind != "builtin" && Lower(cand->footprint_id) == tgtLow)
                {
                    existing = cand;
                }
                else if (cand->source_kind == "builtin" &&
                         (Lower(cand->standard_code) == rawLow || Lower(cand->footprint_id) == rawLow ||
                          Lower(cand->standard_code) == tgtLow || Lower(cand->footprint_id) == tgtLow))
                {
                    existing = cand;
                }
            }
        }

        if (existing)
        {
            item.suggested_standard_target_id =
                !existing->kicad_fpid.empty() ? existing->kicad_fpid : existing->footprint_id;
        }
        else if (normHint.is_reusable_std)
        {
            const FootprintRecord* stdSug = db.FindFootprint(normHint.full_fpid);
            if (!stdSug) stdSug = db.FindFootprint(normHint.fp_name);
            if (stdSug)
            {
                item.suggested_standard_target_id =
                    !stdSug->kicad_fpid.empty() ? stdSug->kicad_fpid : stdSug->footprint_id;
            }
        }

        if (!existing)
        {
            item.status       = IngestItemStatus::MissingInLibrary;
            item.selected     = true;  // Missing items CHECKED by default!
            item.diff_summary = "库中缺失 · 原样保真入库为 " + targetFpName + " (" + std::to_string(item.pin_count) + " 焊盘)";
            ++plan.missing_count;
        }
        else
        {
            item.existing_db_id = existing->footprint_id;
            const bool geomDiff = (existing->pin_count != item.pin_count) ||
                                  (std::abs(existing->body_w_mm - item.body_w_mm) > 0.08) ||
                                  (std::abs(existing->body_h_mm - item.body_h_mm) > 0.08) ||
                                  (item.pitch_mm > 0.05 && existing->pitch_mm > 0.05 &&
                                   std::abs(existing->pitch_mm - item.pitch_mm) > 0.02) ||
                                  (!source3d.empty() && existing->model_3d_path.empty());
            if (geomDiff)
            {
                item.status       = IngestItemStatus::ExistsWithDiff;
                item.selected     = false;
                item.diff_summary = "库中已有 (" + existing->footprint_id + ") · 焊盘/尺寸有差异，勾选可原样覆盖";
                ++plan.existing_count;
            }
            else
            {
                item.status       = IngestItemStatus::IdenticalInLibrary;
                item.selected     = false;
                item.diff_summary = "库中已有完全一致封装 (" + existing->footprint_id + ")";
                ++plan.identical_count;
            }
        }

        rawToStdFpMap[keyLow] = (item.status == IngestItemStatus::IdenticalInLibrary && existing)
                                    ? (existing->kicad_fpid.empty() ? existing->footprint_id : existing->kicad_fpid)
                                    : (std::string(kLxFpUser) + ":" + targetFpName);
        plan.items.push_back(std::move(item));
    };

    // 1. Scan all standalone .pretty/*.kicad_mod in project directory FIRST (highest fidelity!)
    {
        std::error_code recEc;
        auto it = std::filesystem::recursive_directory_iterator(
            project_dir, std::filesystem::directory_options::skip_permission_denied, recEc);
        auto end = std::filesystem::recursive_directory_iterator();
        for (; !recEc && it != end; it.increment(recEc))
        {
            std::error_code sec;
            if (it->is_symlink(sec) || sec || !it->is_regular_file(sec) || sec) continue;
            if (Lower(PathToUtf8(it->path().extension())) == ".kicad_mod")
            {
                const std::string rawName = PathToUtf8(it->path().stem());
                const std::string txt     = ReadAllText(it->path());
                const auto m3d            = FindMatching3dModelFile(project_dir, it->path());
                addFootprintCandidate(rawName, txt, PathToUtf8(it->path().filename()), m3d, /*fromPcbInstance=*/false);
            }
        }
    }

    // 2. Scan embedded footprints in .kicad_pcb (prefer F.Cu + 0-deg instances over rotated/B.Cu!)
    struct BestPcbFpCand
    {
        std::string rawName;
        std::string sliceText;
        std::string sourceFile;
        int         quality = -1;  // 3 = F.Cu & rot==0, 2 = F.Cu rotated, 1 = B.Cu & rot==0, 0 = B.Cu rotated
    };
    std::map<std::string, BestPcbFpCand> bestPcbFps;

    for (const auto& entry : std::filesystem::directory_iterator(project_dir, ec))
    {
        if (!entry.is_regular_file(ec) || Lower(PathToUtf8(entry.path().extension())) != ".kicad_pcb") continue;
        const std::string pcbTxt  = ReadAllText(entry.path());
        const std::string pcbFile = PathToUtf8(entry.path().filename());
        std::size_t p = 0;
        while ((p = pcbTxt.find("(footprint ", p)) != std::string::npos)
        {
            std::string_view slice;
            std::size_t endPos = 0;
            if (!ExtractBalancedExpr(pcbTxt, p, slice, endPos)) { ++p; continue; }
            std::string rawFpId = ExtractQuotedAfter(slice, 10);
            if (rawFpId.empty() && slice.size() > 11)
            {
                std::size_t ts = 11;
                while (ts < slice.size() && (slice[ts] == ' ' || slice[ts] == '\t')) ++ts;
                if (ts < slice.size() && slice[ts] != '"' && slice[ts] != '(' && slice[ts] != ')')
                {
                    std::size_t te = ts;
                    while (te < slice.size() && !std::isspace(static_cast<unsigned char>(slice[te])) &&
                           slice[te] != '(' && slice[te] != ')')
                    {
                        ++te;
                    }
                    rawFpId.assign(slice.data() + ts, te - ts);
                }
            }
            if (const std::size_t col = rawFpId.rfind(':'); col != std::string::npos)
                rawFpId = rawFpId.substr(col + 1);
            if (!rawFpId.empty())
            {
                const std::string kLow = Lower(rawFpId);
                if (seenFpLow.count(kLow) == 0)
                {
                    double rot = 0.0;
                    bool   bot = false;
                    ExtractTopLevelFootprintAtAndLayer(slice, rot, bot);
                    const int q = (bot ? 0 : 2) + (std::abs(rot) < 0.01 ? 1 : 0);
                    auto it = bestPcbFps.find(kLow);
                    if (it == bestPcbFps.end() || q > it->second.quality)
                    {
                        bestPcbFps[kLow] = BestPcbFpCand{rawFpId, std::string(slice), pcbFile, q};
                    }
                }
            }
            p = endPos;
        }
    }
    for (const auto& [k, cand] : bestPcbFps)
    {
        (void)k;
        addFootprintCandidate(cand.rawName, cand.sliceText, cand.sourceFile, {}, /*fromPcbInstance=*/true);
    }

    // 3. Scan all .kicad_sym libraries & embedded lib_symbols in .kicad_sch
    auto scanSymbolContainer = [&](const std::string& srcTxt, const std::string& sourceFile)
    {
        std::size_t p = 0;
        while ((p = srcTxt.find("(symbol \"", p)) != std::string::npos)
        {
            std::string_view slice;
            std::size_t endPos = 0;
            if (!ExtractBalancedExpr(srcTxt, p, slice, endPos)) { ++p; continue; }
            const std::string symFull = ExtractQuotedAfter(slice, 7);
            std::size_t dummyPref = 0;
            int dummyU = 0, dummySt = 0;
            const bool isSubUnit = ParseStrictKiCadSubSymbolSuffix(symFull, dummyPref, dummyU, dummySt);
            const bool isPower   = (slice.find("(power") != std::string_view::npos);
            if (!symFull.empty() && !isSubUnit && !isPower)
            {
                std::string symName = symFull;
                if (const std::size_t col = symName.rfind(':'); col != std::string::npos)
                    symName = symName.substr(col + 1);
                const std::string keyLow = Lower(symName);
                if (seenSymLow.insert(keyLow).second)
                {
                    ProjectIngestItem item;
                    item.kind          = IngestItemKind::SymbolAndPart;
                    item.original_name = symName;
                    item.source_file   = sourceFile;
                    item.raw_sym_block = std::string(slice);
                    const std::string refPfx = ExtractSymbolProperty(slice, "Reference");
                    item.value         = ExtractSymbolProperty(slice, "Value");
                    if (item.value.empty()) item.value = symName;
                    const std::string rawFp  = ExtractSymbolProperty(slice, "Footprint");
                    const std::string descr  = ExtractSymbolProperty(slice, "Description");
                    const std::string kiKw   = ExtractSymbolProperty(slice, "ki_keywords");
                    item.lcsc_part     = ExtractSymbolProperty(slice, "LCSC");
                    if (item.lcsc_part.empty()) item.lcsc_part = ExtractSymbolProperty(slice, "LCSC Part");
                    item.mpn           = ExtractSymbolProperty(slice, "MPN");
                    item.manufacturer  = ExtractSymbolProperty(slice, "Manufacturer");
                    item.specs         = ExtractSymbolProperty(slice, "Specs");
                    if (item.specs.empty()) item.specs = descr;
                    item.datasheet_url = ExtractSymbolProperty(slice, "Datasheet");
                    if (item.datasheet_url == "~") item.datasheet_url.clear();

                    // Auto-classify accurately using Symbol Name + Reference + Value + Description + Footprint!
                    const std::string classifyHint =
                        refPfx + " " + item.value + " " + descr + " " + item.specs + " " + kiKw + " " + rawFp;
                    item.category = NormalizePartCategory({}, symName, classifyHint);

                    std::string rawFpStem = rawFp;
                    if (const std::size_t col = rawFpStem.rfind(':'); col != std::string::npos)
                        rawFpStem = rawFpStem.substr(col + 1);
                    if (auto it = rawToStdFpMap.find(Lower(rawFpStem)); it != rawToStdFpMap.end())
                    {
                        item.mapped_footprint_fpid = it->second;
                    }
                    else if (!rawFpStem.empty())
                    {
                        // Keep exact sanitized footprint name instead of lossy regex fallback!
                        item.mapped_footprint_fpid = std::string(kLxFpUser) + ":" + SanitizeExactProjectName(rawFpStem);
                    }

                    // Preserve exact project symbol identity (never collapse custom project symbols into generic "R"/"C"!)
                    item.standardized_name = SanitizeExactProjectName(symName);
                    if (item.standardized_name.empty()) item.standardized_name = "SYM_Custom";
                    item.target_lib_nick   = kLxSymUser;

                    int pinCnt = 0, unitCnt = 1;
                    CountSymbolPinsAndUnits(slice, pinCnt, unitCnt);
                    item.pin_count = pinCnt;
                    item.suggested_standard_target_id = SuggestStandardSymbolTarget(item, db);
                    {
                        const auto lrc = AuditLibraryItemLrc(item.raw_sym_block, {}, {}, item.category, {}, "user");
                        item.lrc_error_count   = lrc.error_count;
                        item.lrc_warning_count = lrc.warning_count;
                        item.lrc_summary       = lrc.summary;
                    }

                    const PartRecord* existing = db.FindPartByLcscOrMpn(item.lcsc_part, item.mpn);
                    if (!existing)
                    {
                        const PartRecord* byPrjId = db.FindPart("PRJ_" + item.standardized_name);
                        if (byPrjId) existing = byPrjId;
                    }
                    if (!existing)
                    {
                        item.status       = IngestItemStatus::MissingInLibrary;
                        item.selected     = true;
                        item.diff_summary = "库中缺失 · 原样入库 (" + item.standardized_name + " · " + std::to_string(pinCnt) + " Pin)";
                        ++plan.missing_count;
                    }
                    else
                    {
                        item.existing_db_id = existing->part_id;
                        const bool hasDiff = (!item.mpn.empty() && Lower(item.mpn) != Lower(existing->mpn)) ||
                                             (!item.lcsc_part.empty() && Lower(item.lcsc_part) != Lower(existing->lcsc_part)) ||
                                             (!item.specs.empty() && existing->specs.empty()) ||
                                             (!item.mapped_footprint_fpid.empty() &&
                                              Lower(item.mapped_footprint_fpid) != Lower(existing->footprint_id));
                        if (hasDiff)
                        {
                            item.status       = IngestItemStatus::ExistsWithDiff;
                            item.selected     = false;
                            item.diff_summary = "库中已有 (" + existing->part_id + ") · 符号/封装有差异，勾选可更新替换";
                            ++plan.existing_count;
                        }
                        else
                        {
                            item.status       = IngestItemStatus::IdenticalInLibrary;
                            item.selected     = false;
                            item.diff_summary = "库中已有匹配器件 (" + existing->part_id + ")";
                            ++plan.identical_count;
                        }
                    }
                    plan.items.push_back(std::move(item));
                }
            }
            p = endPos;
        }
    };

    {
        std::error_code recEc;
        auto it = std::filesystem::recursive_directory_iterator(
            project_dir, std::filesystem::directory_options::skip_permission_denied, recEc);
        auto end = std::filesystem::recursive_directory_iterator();
        for (; !recEc && it != end; it.increment(recEc))
        {
            std::error_code sec;
            if (it->is_symlink(sec) || sec || !it->is_regular_file(sec) || sec) continue;
            const std::string ext = Lower(PathToUtf8(it->path().extension()));
            if (ext == ".kicad_sym")
            {
                scanSymbolContainer(ReadAllText(it->path()), PathToUtf8(it->path().filename()));
            }
            else if (ext == ".kicad_sch")
            {
                const std::string sch = ReadAllText(it->path());
                const std::size_t lsPos = sch.find("(lib_symbols");
                if (lsPos != std::string::npos)
                {
                    std::string_view lsSlice;
                    std::size_t lsEnd = 0;
                    if (ExtractBalancedExpr(sch, lsPos, lsSlice, lsEnd))
                    {
                        scanSymbolContainer(std::string(lsSlice), PathToUtf8(it->path().filename()));
                    }
                }
            }
        }
    }

    // Sort: Missing items first (default checked), then ExistsWithDiff, then Identical
    std::stable_sort(plan.items.begin(), plan.items.end(), [](const ProjectIngestItem& a, const ProjectIngestItem& b)
    {
        if (a.status != b.status) return static_cast<int>(a.status) < static_cast<int>(b.status);
        if (a.kind != b.kind) return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        return Lower(a.standardized_name) < Lower(b.standardized_name);
    });
    return plan;
}

StandardReplaceValidation ValidateStandardLibraryReplacement(
    const ProjectIngestItem& item,
    std::string_view         target_id,
    const PartsDatabase&     db)
{
    StandardReplaceValidation res;
    const std::string tid = Trim(target_id);
    if (tid.empty())
    {
        res.message = "请先选择要替换的标准库目标";
        return res;
    }

    if (item.kind == IngestItemKind::Footprint)
    {
        const FootprintRecord* tgt = db.FindFootprint(tid);
        if (!tgt)
        {
            res.message = "未找到目标标准封装: " + tid;
            return res;
        }
        res.target_display       = tgt->kicad_fpid.empty() ? tgt->footprint_id : tgt->kicad_fpid;
        res.affected_parts_count = db.CountPartsUsingFootprint(tgt->footprint_id);

        if (tgt->pin_count > 0 && item.pin_count > 0 && tgt->pin_count != item.pin_count)
        {
            res.ok      = false;
            res.message = "焊盘数不一致（工程封装 " + std::to_string(item.pin_count) + " 焊盘 ≠ 标准库 " +
                          std::to_string(tgt->pin_count) + " 焊盘），已拦截替换";
            return res;
        }

        std::error_code ec;
        const bool keepStd3d = item.source_3d_path.empty() && !tgt->model_3d_path.empty() &&
                               std::filesystem::is_regular_file(tgt->model_3d_path, ec);
        res.ok = true;
        if (item.lrc_error_count > 0)
        {
            res.has_warning = true;
            res.message     = "焊盘数匹配(" + std::to_string(item.pin_count) + "P)，但工程封装存在 LRC 异常（" +
                              item.lrc_summary + "）；将替换 " + res.target_display + "（影响 " +
                              std::to_string(res.affected_parts_count) + " 种器件）";
        }
        else
        {
            res.message = "校验通过 (" + std::to_string(item.pin_count) + " 焊盘匹配) · 原位替换 " +
                          res.target_display + "（" + std::to_string(res.affected_parts_count) +
                          " 种关联器件生效" + (keepStd3d ? " · 自动保留原标准 3D" : "") + "）";
        }
        return res;
    }

    // Symbol replacement validation
    const SymbolRecord* tgt = db.FindSymbol(tid);
    if (!tgt)
    {
        res.message = "未找到目标标准符号: " + tid;
        return res;
    }
    res.target_display       = tgt->symbol_id;
    res.affected_parts_count = db.CountPartsUsingSymbol(tgt->symbol_id);

    if (tgt->pin_count > 0 && item.pin_count > 0 && tgt->pin_count != item.pin_count)
    {
        res.ok      = false;
        res.message = "引脚数不一致（工程符号 " + std::to_string(item.pin_count) + " 脚 ≠ 标准库 " +
                      std::to_string(tgt->pin_count) + " 脚），已拦截替换";
        return res;
    }

    // Pin-number sanity check for standard 2-pin passives (must map cleanly to pads 1 / 2!)
    bool nonStdPassivePins = false;
    if (tgt->lib_nick == kLxSymPassive && item.pin_count == 2 && !item.raw_sym_block.empty())
    {
        const auto pinNums = ExtractSymbolPinNumbers(item.raw_sym_block);
        if (pinNums.size() == 2 && !(pinNums[0] == "1" && pinNums[1] == "2"))
        {
            nonStdPassivePins = true;
        }
    }

    res.ok = true;
    if (nonStdPassivePins)
    {
        res.has_warning = true;
        res.message     = "引脚数匹配(2脚)，但工程符号引脚号非 1/2，建议确认后再替换 " + res.target_display +
                          "（影响 " + std::to_string(res.affected_parts_count) + " 种器件）";
    }
    else if (item.lrc_error_count > 0)
    {
        res.has_warning = true;
        res.message     = "引脚数匹配(" + std::to_string(item.pin_count) + "脚)，存在 LRC 提示；将替换 " +
                          res.target_display + "（影响 " + std::to_string(res.affected_parts_count) + " 种器件）";
    }
    else
    {
        res.message = "校验通过 (" + std::to_string(item.pin_count) + " 脚匹配) · 原位替换 " + res.target_display +
                      "（" + std::to_string(res.affected_parts_count) + " 种关联器件自动生效）";
    }
    return res;
}

ProjectIngestCommitSummary CommitProjectLibraryIngest(
    const ProjectIngestPlan&     plan,
    PartsDatabase&               db,
    const std::filesystem::path& user_lib_root)
{
    ProjectIngestCommitSummary sum;
    std::error_code ec;
    const std::filesystem::path symDir = user_lib_root / "symbols";
    const std::filesystem::path fpDir  = user_lib_root / "footprints" / (std::string(kLxFpUser) + ".pretty");
    const std::filesystem::path m3dDir = user_lib_root / "3dmodels" / "LX_3D_User.3dshapes";
    std::filesystem::create_directories(symDir, ec);
    std::filesystem::create_directories(fpDir, ec);
    std::filesystem::create_directories(m3dDir, ec);

    std::map<std::string, std::string> symLibTexts;
    std::set<std::string>              dirtySymLibs;
    std::set<std::string>              touchedFpLibs;
    std::set<std::string>              touchedSymLibs;

    auto ensureSymLibLoaded = [&](const std::string& libNick) -> std::string&
    {
        auto it = symLibTexts.find(libNick);
        if (it != symLibTexts.end()) return it->second;
        const std::filesystem::path p = symDir / (libNick + ".kicad_sym");
        std::string txt = ReadAllText(p);
        if (txt.find("(kicad_symbol_lib") == std::string::npos)
        {
            txt = "(kicad_symbol_lib\n\t(version 20251024)\n\t(generator \"lixteen_project_ingestor\")\n\t(generator_version \"10.0\")\n)\n";
        }
        return symLibTexts.emplace(libNick, std::move(txt)).first->second;
    };

    std::map<std::string, std::string> rawFpLowToGlobal;
    std::map<std::string, std::string> rawSymLowToGlobal;

    for (const auto& item : plan.items)
    {
        if (!item.selected)
        {
            ++sum.skipped_count;
            continue;
        }

        if (item.kind == IngestItemKind::Footprint)
        {
            if (item.replace_standard_target && !Trim(item.replace_target_id).empty())
            {
                const auto val = ValidateStandardLibraryReplacement(item, item.replace_target_id, db);
                if (!val.ok)
                {
                    sum.error = val.message;
                    return sum;
                }
                const FootprintRecord* tgtPtr = db.FindFootprint(item.replace_target_id);
                if (!tgtPtr)
                {
                    sum.error = "未找到目标标准封装: " + item.replace_target_id;
                    return sum;
                }
                const FootprintRecord existingTgt = *tgtPtr;

                std::string targetLibNick = std::string(kLxFpUser);
                std::string targetFpStem  = existingTgt.footprint_id;
                if (const std::size_t col = existingTgt.kicad_fpid.find(':'); col != std::string::npos)
                {
                    targetLibNick = lixteen::util::SanitizeSafeFileStem(existingTgt.kicad_fpid.substr(0, col), kLxFpUser);
                    targetFpStem  = lixteen::util::SanitizeSafeFileStem(existingTgt.kicad_fpid.substr(col + 1), existingTgt.footprint_id);
                }
                else
                {
                    targetFpStem = lixteen::util::SanitizeSafeFileStem(existingTgt.footprint_id, "LX_FP_Item");
                }
                const std::string targetBaseStem      = lixteen::util::SanitizeSafeFileStem(StripFootprintDensitySuffix(targetFpStem), targetFpStem);
                const std::string targetShapesDirName = ShapesDirForFpLib(targetLibNick);
                const std::filesystem::path targetPrettyDir = user_lib_root / "footprints" / (targetLibNick + ".pretty");
                const std::filesystem::path targetShapesDir = user_lib_root / "3dmodels" / targetShapesDirName;
                std::filesystem::create_directories(targetPrettyDir, ec);
                std::filesystem::create_directories(targetShapesDir, ec);

                const std::filesystem::path targetModPath =
                    targetPrettyDir / lixteen::util::PathFromUtf8(targetFpStem + ".kicad_mod");
                if (!lixteen::util::IsPathWithinDir(targetModPath, targetPrettyDir))
                {
                    sum.error = "标准封装写入路径越界: " + targetFpStem;
                    return sum;
                }

                // Preserve existing standard 3D STEP/WRL model when project footprint has no 3D file!
                std::filesystem::path dst3d;
                std::string           m3dUri;
                if (!item.source_3d_path.empty() && std::filesystem::exists(item.source_3d_path, ec))
                {
                    const std::string ext = Lower(PathToUtf8(item.source_3d_path.extension()));
                    if (ext == ".step" || ext == ".stp" || ext == ".wrl")
                    {
                        const std::filesystem::path cand3d =
                            targetShapesDir / lixteen::util::PathFromUtf8(targetBaseStem + ext);
                        if (lixteen::util::IsPathWithinDir(cand3d, targetShapesDir))
                        {
                            dst3d = cand3d;
                            std::filesystem::copy_file(item.source_3d_path, dst3d,
                                                       std::filesystem::copy_options::overwrite_existing, ec);
                            if (!ec)
                            {
                                ++sum.models_3d_copied;
                                m3dUri = "${KICAD10_3DMODEL_DIR}/" + targetShapesDirName + "/" + targetBaseStem + ext;
                            }
                        }
                    }
                }
                else if (!existingTgt.model_3d_path.empty() && std::filesystem::is_regular_file(existingTgt.model_3d_path, ec))
                {
                    dst3d  = existingTgt.model_3d_path;
                    m3dUri = "${KICAD10_3DMODEL_DIR}/" + targetShapesDirName + "/" +
                             PathToUtf8(existingTgt.model_3d_path.filename());
                }

                // Re-header the faithful AD footprint text to match `targetFpStem` & bind `m3dUri`
                // without touching copper pads, drills, mask, paste, or silkscreen strokes!
                FootprintDfmSanitizeOptions sopts;
                sopts.rewrite_footprint_name    = true;
                sopts.enforce_fine_silkscreen   = false;
                sopts.ensure_courtyard          = true;
                sopts.ensure_pin1_marker        = false;
                sopts.bind_3d_model_if_provided = !m3dUri.empty();
                const auto finalMod = SanitizeKicadModAndAuditDfm(
                    item.sanitized_mod_text, targetFpStem, m3dUri, sopts);
                const std::string& modTextToWrite = finalMod.ok ? finalMod.sanitized_mod_text : item.sanitized_mod_text;
                if (!WriteAllText(targetModPath, modTextToWrite, &sum.error)) return sum;

                FootprintRecord rec   = existingTgt;
                rec.kicad_fpid        = targetLibNick + ":" + targetFpStem;
                rec.source_kind       = "user";
                rec.mount_type        = item.mount_type;
                rec.pin_count         = item.pin_count;
                rec.pitch_mm          = item.pitch_mm;
                rec.body_w_mm         = item.body_w_mm;
                rec.body_h_mm         = item.body_h_mm;
                rec.geom_fingerprint  = item.geom_fingerprint;
                rec.disk_mod_path     = targetModPath;
                rec.model_3d_path     = dst3d;
                rec.verify_status     = (item.lrc_error_count > 0) ? "error" : "verified";
                rec.verified_note     = "已由工程封装 " + item.original_name + " 原位替换";
                if (!item.source_3d_path.empty() && !dst3d.empty())
                {
                    const auto b3d = Measure3dModelBoundsMm(dst3d);
                    if (b3d.valid && b3d.size_z_mm > 0.05) rec.body_z_mm = b3d.size_z_mm;
                }
                rec.description = "工程原位替换 (" + item.original_name + ")";

                if (!db.UpsertCustomFootprint(rec, &sum.error)) return sum;
                rawFpLowToGlobal[Lower(StripLibPrefix(item.original_name))] = rec.kicad_fpid;
                touchedFpLibs.insert(targetLibNick);
                ++sum.footprints_replaced;
                continue;
            }

            const std::string fpName   = lixteen::util::SanitizeSafeFileStem(Trim(item.standardized_name), "LX_FP_Item");
            const std::string baseName = lixteen::util::SanitizeSafeFileStem(StripFootprintDensitySuffix(fpName), "LX_FP_Item");
            const std::filesystem::path modPath = fpDir / lixteen::util::PathFromUtf8(fpName + ".kicad_mod");
            if (!lixteen::util::IsPathWithinDir(modPath, fpDir))
            {
                sum.error = "封装写入路径越界: " + fpName;
                return sum;
            }
            if (!WriteAllText(modPath, item.sanitized_mod_text, &sum.error)) return sum;

            std::filesystem::path dst3d;
            if (!item.source_3d_path.empty() && std::filesystem::exists(item.source_3d_path, ec))
            {
                const std::string ext = Lower(PathToUtf8(item.source_3d_path.extension()));
                if (ext == ".step" || ext == ".stp" || ext == ".wrl")
                {
                    const std::filesystem::path cand3d = m3dDir / lixteen::util::PathFromUtf8(baseName + ext);
                    if (lixteen::util::IsPathWithinDir(cand3d, m3dDir))
                    {
                        dst3d = cand3d;
                        std::filesystem::copy_file(item.source_3d_path, dst3d,
                                                   std::filesystem::copy_options::overwrite_existing, ec);
                        if (!ec) ++sum.models_3d_copied;
                    }
                }
            }

            // Protect builtin standard footprints: never let a normal project-imported footprint overwrite
            // a builtin LX_FP_* entry's ID/path unless explicit replace_standard_target was selected!
            const FootprintRecord* existingFp =
                (!item.existing_db_id.empty()) ? db.FindFootprint(item.existing_db_id) : db.FindFootprint(fpName);
            const bool wouldCollideBuiltin = (existingFp && existingFp->source_kind == "builtin");
            const std::string targetFpId =
                (!wouldCollideBuiltin && item.status != IngestItemStatus::MissingInLibrary && !item.existing_db_id.empty())
                    ? item.existing_db_id
                    : (wouldCollideBuiltin ? (std::string(kLxFpUser) + ":" + fpName) : fpName);

            FootprintRecord rec;
            rec.footprint_id      = targetFpId;
            rec.standard_code     = fpName;
            rec.display_name      = fpName;
            rec.package_family    = CanonicalFootprintFamily(item.package_family, fpName, item.pin_count);
            rec.mount_type        = item.mount_type;
            rec.pin_count         = item.pin_count;
            rec.pitch_mm          = item.pitch_mm;
            rec.body_w_mm         = item.body_w_mm;
            rec.body_h_mm         = item.body_h_mm;
            rec.density_tier      = ExtractFootprintDensityTier(fpName);
            rec.ipc_density       = (rec.density_tier == "HD") ? "L" : "N";
            rec.base_footprint_id = baseName;
            rec.silk_width_mm     = 0.10;
            rec.geom_fingerprint  = item.geom_fingerprint;
            rec.kicad_fpid        = std::string(kLxFpUser) + ":" + fpName;
            rec.source_kind       = "user";
            rec.disk_mod_path     = modPath;
            rec.model_3d_path     = dst3d;
            rec.verify_status     = (item.lrc_error_count > 0) ? "error" : "unverified";
            rec.verified_note     = item.lrc_summary;
            if (!dst3d.empty())
            {
                const auto b3d = Measure3dModelBoundsMm(dst3d);
                if (b3d.valid && b3d.size_z_mm > 0.05) rec.body_z_mm = b3d.size_z_mm;
            }
            rec.keywords          = Lower(fpName + " " + item.original_name + " " + rec.package_family + " project ingest");
            rec.description       = "工程入库 (" + item.original_name + ")";

            if (db.UpsertCustomFootprint(rec, &sum.error))
            {
                rawFpLowToGlobal[Lower(StripLibPrefix(item.original_name))] = rec.kicad_fpid;
                touchedFpLibs.insert(std::string(kLxFpUser));
                if (item.status == IngestItemStatus::MissingInLibrary) ++sum.footprints_added;
                else ++sum.footprints_replaced;
            }
            else
            {
                return sum;
            }
        }
        else
        {
            if (item.replace_standard_target && !Trim(item.replace_target_id).empty())
            {
                const auto val = ValidateStandardLibraryReplacement(item, item.replace_target_id, db);
                if (!val.ok)
                {
                    sum.error = val.message;
                    return sum;
                }
                const SymbolRecord* tgtPtr = db.FindSymbol(item.replace_target_id);
                if (!tgtPtr)
                {
                    sum.error = "未找到目标标准符号: " + item.replace_target_id;
                    return sum;
                }
                const SymbolRecord existingTgt   = *tgtPtr;
                const std::string  targetLibNick = lixteen::util::SanitizeSafeFileStem(
                    existingTgt.lib_nick.empty() ? std::string(kLxSymUser) : existingTgt.lib_nick, kLxSymUser);
                const std::string  targetSymName = existingTgt.symbol_name;
                const std::filesystem::path targetSymPath = symDir / (targetLibNick + ".kicad_sym");

                int pinCnt  = item.pin_count;
                int unitCnt = existingTgt.unit_count;
                if (!item.raw_sym_block.empty())
                {
                    std::string renamed = RewriteSymbolBlockHeaderName(item.raw_sym_block, targetSymName);
                    if (!existingTgt.reference_prefix.empty())
                        RewriteSymbolPropertyValue(renamed, "Reference", existingTgt.reference_prefix);
                    RewriteSymbolPropertyValue(renamed, "Value", targetSymName);
                    if (!existingTgt.default_footprint_id.empty())
                        RewriteSymbolFootprintProperty(renamed, existingTgt.default_footprint_id);
                    CountSymbolPinsAndUnits(renamed, pinCnt, unitCnt);

                    std::string& libTxt = ensureSymLibLoaded(targetLibNick);
                    RemoveExistingTopLevelSymbolBlock(libTxt, targetSymName);
                    const std::size_t lastP = libTxt.rfind(')');
                    if (lastP != std::string::npos)
                    {
                        libTxt.insert(lastP, "\t" + renamed + "\n");
                        dirtySymLibs.insert(targetLibNick);
                    }
                }

                SymbolRecord symRec   = existingTgt;
                symRec.lib_nick       = targetLibNick;
                symRec.symbol_name    = targetSymName;
                symRec.symbol_id      = targetLibNick + ":" + targetSymName;
                symRec.pin_count      = pinCnt;
                symRec.unit_count     = (std::max)(1, unitCnt);
                symRec.source_kind    = "user";
                symRec.disk_sym_lib_path = targetSymPath;
                symRec.verify_status  = (item.lrc_error_count > 0) ? "error" : "verified";
                symRec.verified_note  = "已由工程符号 " + item.original_name + " 原位替换";
                if (!db.UpsertGlobalSymbol(symRec, &sum.error)) return sum;

                rawSymLowToGlobal[Lower(StripLibPrefix(item.original_name))] = symRec.symbol_id;
                touchedSymLibs.insert(targetLibNick);

                // Only create a PRJ_* part if user explicitly unchecked `symbol_replace_graphics_only`
                if (!item.symbol_replace_graphics_only)
                {
                    PartRecord pr;
                    pr.part_id       = "PRJ_" + Trim(item.standardized_name);
                    pr.category      = item.category;
                    pr.title         = item.value + (item.mapped_footprint_fpid.empty() ? "" : (" (" + StripLibPrefix(item.mapped_footprint_fpid) + ")"));
                    pr.symbol_lib_id = symRec.symbol_id;
                    pr.value         = item.value;
                    pr.footprint_id  = item.mapped_footprint_fpid;
                    pr.package_code  = !item.mapped_footprint_fpid.empty() ? StripLibPrefix(item.mapped_footprint_fpid) : std::string();
                    pr.mpn           = item.mpn;
                    pr.manufacturer  = item.manufacturer;
                    pr.lcsc_part     = item.lcsc_part;
                    pr.jlcpcb_class  = "Extended";
                    pr.specs         = item.specs;
                    pr.datasheet_url = item.datasheet_url;
                    pr.is_user_custom = true;
                    pr.sync_source    = "project_ingest";
                    pr.verify_status  = pr.footprint_id.empty() ? "error" : "unverified";
                    if (!db.UpsertCustomPart(pr, &sum.error)) return sum;
                }

                ++sum.symbols_replaced;
                continue;
            }

            const std::string symName = Trim(item.standardized_name);
            int pinCnt  = item.pin_count;
            int unitCnt = 1;
            std::string refPrefix = "U";
            const std::filesystem::path userSymPath = symDir / (std::string(kLxSymUser) + ".kicad_sym");
            if (!item.raw_sym_block.empty())
            {
                std::string renamed = RewriteSymbolBlockHeaderName(item.raw_sym_block, symName);
                RewriteSymbolFootprintProperty(renamed, item.mapped_footprint_fpid);
                CountSymbolPinsAndUnits(renamed, pinCnt, unitCnt);
                const std::string extractedRef = ExtractSymbolProperty(renamed, "Reference");
                if (!extractedRef.empty()) refPrefix = extractedRef;

                std::string& userLibTxt = ensureSymLibLoaded(std::string(kLxSymUser));
                RemoveExistingTopLevelSymbolBlock(userLibTxt, symName);
                const std::size_t lastP = userLibTxt.rfind(')');
                if (lastP != std::string::npos)
                {
                    userLibTxt.insert(lastP, "\t" + renamed + "\n");
                    dirtySymLibs.insert(std::string(kLxSymUser));
                }
            }

            // Upsert Global Symbol with REAL auto-classified functional category
            SymbolRecord symRec;
            symRec.lib_nick             = kLxSymUser;
            symRec.symbol_name          = symName;
            symRec.symbol_id            = symRec.lib_nick + ":" + symName;
            symRec.display_name         = item.original_name.empty() ? symName : item.original_name;
            symRec.category             = SymbolCategoryFromPartCategory(item.category);
            symRec.archetype            = (item.category == "resistor") ? "resistor"
                                          : (item.category == "capacitor") ? "capacitor"
                                          : (item.category == "inductor") ? "inductor"
                                          : (item.category == "connector_mech") ? "connector" : "ic";
            symRec.reference_prefix     = refPrefix;
            symRec.pin_count            = pinCnt;
            symRec.unit_count           = (std::max)(1, unitCnt);
            symRec.default_footprint_id = item.mapped_footprint_fpid;
            symRec.description          = !item.specs.empty() ? item.specs : ("工程入库 · " + item.source_file);
            symRec.keywords             = Lower(symName + " " + item.original_name + " " + item.value + " " +
                                                item.mpn + " " + item.category + " " + symRec.category + " project");
            symRec.source_kind          = "user";
            symRec.disk_sym_lib_path    = userSymPath;
            symRec.verify_status        = (item.lrc_error_count > 0) ? "error" : "unverified";
            symRec.verified_note        = item.lrc_summary;
            if (!db.UpsertGlobalSymbol(symRec, &sum.error)) return sum;

            PartRecord pr;
            pr.part_id       = (item.status != IngestItemStatus::MissingInLibrary && !item.existing_db_id.empty())
                                   ? item.existing_db_id
                                   : ("PRJ_" + symName);
            pr.category      = item.category;
            pr.title         = item.value + (item.mapped_footprint_fpid.empty() ? "" : (" (" + StripLibPrefix(item.mapped_footprint_fpid) + ")"));
            pr.symbol_lib_id = symRec.symbol_id;
            pr.value         = item.value;
            pr.footprint_id  = item.mapped_footprint_fpid;
            pr.package_code  = !item.mapped_footprint_fpid.empty()
                                   ? StripLibPrefix(item.mapped_footprint_fpid)
                                   : std::string();
            pr.mpn           = item.mpn;
            pr.manufacturer  = item.manufacturer;
            pr.lcsc_part     = item.lcsc_part;
            pr.jlcpcb_class  = "Extended";
            pr.specs         = item.specs;
            pr.datasheet_url = item.datasheet_url;
            pr.keywords      = Lower(item.original_name + " " + item.value + " " + item.mpn + " " +
                                     item.lcsc_part + " " + item.category + " project");
            pr.is_user_custom = true;
            pr.sync_source    = "project_ingest";
            const bool missingFp = pr.footprint_id.empty();
            pr.verify_status  = (item.lrc_error_count > 0 || missingFp) ? "error" : "unverified";
            pr.verified_note  = missingFp ? "未绑定 PCB 封装，请先补齐封装并通过 LRC 核查" : item.lrc_summary;

            if (db.UpsertCustomPart(pr, &sum.error))
            {
                rawSymLowToGlobal[Lower(StripLibPrefix(item.original_name))] = symRec.symbol_id;
                touchedSymLibs.insert(std::string(kLxSymUser));
                if (item.status == IngestItemStatus::MissingInLibrary) ++sum.symbols_added;
                else ++sum.symbols_replaced;
            }
            else
            {
                return sum;
            }
        }
    }

    for (const auto& libNick : dirtySymLibs)
    {
        const std::filesystem::path symPath = symDir / (libNick + ".kicad_sym");
        if (!WriteAllText(symPath, symLibTexts[libNick], &sum.error)) return sum;
    }
    sum.touched_fp_libs.assign(touchedFpLibs.begin(), touchedFpLibs.end());
    sum.touched_sym_libs.assign(touchedSymLibs.begin(), touchedSymLibs.end());

    // Opt-in project reference redirection (OFF by default; only runs when explicitly checked by user!)
    if (plan.redirect_project_references && !plan.project_dir.empty() &&
        (!rawSymLowToGlobal.empty() || !rawFpLowToGlobal.empty()) &&
        std::filesystem::exists(plan.project_dir, ec))
    {
        auto rewriteQuotedClauses = [](std::string& text,
                                       std::string_view prefix,
                                       const std::map<std::string, std::string>& stemMap) -> bool {
            if (stemMap.empty()) return false;
            bool modified = false;
            std::size_t pos = 0;
            while ((pos = text.find(prefix, pos)) != std::string::npos)
            {
                const std::size_t vs = pos + prefix.size();
                std::size_t ve = vs;
                bool esc = false;
                for (; ve < text.size(); ++ve)
                {
                    if (esc) { esc = false; continue; }
                    if (text[ve] == '\\') { esc = true; continue; }
                    if (text[ve] == '"') break;
                }
                if (ve >= text.size()) break;
                const std::string curVal = text.substr(vs, ve - vs);
                const std::string stemLow = Lower(StripLibPrefix(curVal));
                if (auto it = stemMap.find(stemLow); it != stemMap.end() && curVal != it->second)
                {
                    const std::string repl = lixteen::util::EscapeSexprString(it->second);
                    text.replace(vs, ve - vs, repl);
                    pos = vs + repl.size() + 1;
                    modified = true;
                }
                else
                {
                    pos = ve + 1;
                }
            }
            return modified;
        };

        for (const auto& entry : std::filesystem::directory_iterator(plan.project_dir, ec))
        {
            if (!entry.is_regular_file(ec)) continue;
            const std::string ext = Lower(PathToUtf8(entry.path().extension()));
            if (ext == ".kicad_sch")
            {
                std::string sch = ReadAllText(entry.path());
                bool dirty = false;
                dirty |= rewriteQuotedClauses(sch, "(lib_id \"", rawSymLowToGlobal);
                dirty |= rewriteQuotedClauses(sch, "(property \"Footprint\" \"", rawFpLowToGlobal);
                // Keep embedded (lib_symbols (symbol "<id>" ...)) aligned with rewritten (lib_id "...")
                const std::size_t lsPos = sch.find("(lib_symbols");
                if (lsPos != std::string::npos)
                {
                    std::string_view lsSlice;
                    std::size_t lsEnd = 0;
                    if (ExtractBalancedExpr(sch, lsPos, lsSlice, lsEnd))
                    {
                        std::string lsText(lsSlice);
                        if (rewriteQuotedClauses(lsText, "(symbol \"", rawSymLowToGlobal))
                        {
                            sch.replace(lsPos, lsEnd - lsPos, lsText);
                            dirty = true;
                        }
                    }
                }
                if (dirty && WriteAllText(entry.path(), sch, &sum.error))
                    ++sum.project_files_redirected;
            }
            else if (ext == ".kicad_pcb")
            {
                std::string pcb = ReadAllText(entry.path());
                if (rewriteQuotedClauses(pcb, "(footprint \"", rawFpLowToGlobal))
                {
                    if (WriteAllText(entry.path(), pcb, &sum.error))
                        ++sum.project_files_redirected;
                }
            }
        }
    }

    sum.ok = true;
    return sum;
}

}  // namespace lixteen::library
