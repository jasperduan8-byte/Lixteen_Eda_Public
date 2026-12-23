#include "fab/altium_exporter_internal.h"
#include "lixteen/pcb/diff_pair_grouping.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lixteen::fab::altium_detail
{
namespace
{

void AppendSchProp(std::string& aOut, std::string_view aKey, std::string_view aVal)
{
    const std::string clean = SanitizePipeValue(aVal);
    if (HasNonAscii(clean))
    {
        aOut += "|%UTF8%";
        aOut += aKey;
        aOut += '=';
        aOut += clean;
        aOut += '|';
        aOut += aKey;
        aOut += '=';
        aOut += AsciiFallbackForProp(aVal);
    }
    else
    {
        aOut += '|';
        aOut += aKey;
        aOut += '=';
        aOut += clean;
    }
}

/// Splits a schematic coordinate in Altium DXP units (1 DXP = 10 mil = 0.254 mm) into integer + _FRAC (0..99999).
void AppendSchCoord(std::string& aOut, std::string_view aKey, double aDxpVal)
{
    // Keep exact compatibility with altium_parser_sch.cpp: Altium2KiCadUnit(val, frac) = 10*val + frac/10000 mils
    const long long scaled = std::llround(aDxpVal * 100000.0);
    long long       whole  = scaled / 100000LL;
    long long       frac   = scaled % 100000LL;
    if (frac < 0)
    {
        whole -= 1;
        frac += 100000LL;
    }
    aOut += '|';
    aOut += aKey;
    aOut += '=';
    aOut += std::to_string(whole);
    if (frac != 0)
    {
        aOut += '|';
        aOut += aKey;
        aOut += "_FRAC=";
        aOut += std::to_string(frac);
    }
}

constexpr int RgbToAltiumColor(int r, int g, int b) noexcept
{
    return (r & 0xFF) | ((g & 0xFF) << 8) | ((b & 0xFF) << 16);
}

struct SchLibPin
{
    std::string electrical = "passive";
    std::string shape      = "line";
    double      x          = 0.0;
    double      y          = 0.0;
    double      angle      = 0.0;
    double      length     = 2.54;
    std::string name;
    std::string number;
    bool        hidden     = false;
    int         unit       = 0;  // 0 = common to all units
    int         style      = 0;  // 0 = common to all body styles, 1 = normal, 2 = De Morgan
};

struct SchLibRect
{
    double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
    double stroke_w = 0.254;
    bool   filled   = false;
    int    fill_rgb = RgbToAltiumColor(255, 255, 176);  // AD classic light yellow body
    int    unit     = 0;
    int    style    = 0;
};

struct SchLibPoly
{
    std::vector<std::pair<double, double>> pts;
    double                                 stroke_w = 0.254;
    bool                                   filled   = false;
    int                                    fill_rgb = RgbToAltiumColor(255, 255, 176);
    int                                    unit     = 0;
    int                                    style    = 0;
};

struct SchLibCircle
{
    double cx = 0.0, cy = 0.0, r = 0.0;
    double stroke_w = 0.254;
    bool   filled   = false;
    int    unit     = 0;
    int    style    = 0;
};

struct SchLibArc
{
    double sx = 0.0, sy = 0.0, mx = 0.0, my = 0.0, ex = 0.0, ey = 0.0;
    double stroke_w = 0.254;
    int    unit     = 0;
    int    style    = 0;
};

struct SchLibSymbolDef
{
    std::string               name;
    std::string               extends_name;
    bool                      is_power        = false;
    bool                      hide_pin_names  = false;
    bool                      hide_pin_nums   = false;
    int                       max_unit        = 1;
    std::vector<SchLibPin>    pins;
    std::vector<SchLibRect>   rects;
    std::vector<SchLibPoly>   polys;
    std::vector<SchLibCircle> circles;
    std::vector<SchLibArc>    arcs;
};

std::pair<int, int> ParseSubSymbolUnitAndStyle(std::string_view aSubName)
{
    // KiCad sub-symbol suffix: "<Base>_<unit>_<style>"
    const size_t u2 = aSubName.rfind('_');
    if (u2 == std::string_view::npos || u2 == 0 || u2 + 1 >= aSubName.size())
    {
        return {0, 0};
    }
    const size_t u1 = aSubName.rfind('_', u2 - 1);
    if (u1 == std::string_view::npos || u1 + 1 >= u2)
    {
        return {0, 0};
    }
    auto parseNonNeg = [](std::string_view tok, int& outVal) -> bool {
        if (tok.empty()) return false;
        int v = 0;
        for (char ch : tok)
        {
            if (ch < '0' || ch > '9') return false;
            if (v > 100000) return false;
            v = v * 10 + (ch - '0');
        }
        outVal = v;
        return true;
    };
    int unit = 0, style = 0;
    if (!parseNonNeg(aSubName.substr(u1 + 1, u2 - u1 - 1), unit) ||
        !parseNonNeg(aSubName.substr(u2 + 1), style))
    {
        return {0, 0};
    }
    return {unit, style};
}

bool ParseFillFlag(const SExprNode& aShapeNode, int& aOutRgb)
{
    const SExprNode* fill = FindChild(aShapeNode, "fill");
    if (!fill)
    {
        return false;
    }
    const SExprNode* typeNode = FindChild(*fill, "type");
    const std::string t       = typeNode ? ToLowerAscii(AtomAt(*typeNode, 1)) : std::string();
    if (t == "none" || t.empty())
    {
        return false;
    }
    if (t == "background")
    {
        aOutRgb = RgbToAltiumColor(255, 255, 176);  // Classic Altium symbol body fill
        return true;
    }
    if (t == "outline")
    {
        aOutRgb = RgbToAltiumColor(128, 0, 0);
        return true;
    }
    if (const SExprNode* col = FindChild(*fill, "color"))
    {
        const int r = static_cast<int>(std::lround(DoubleAtOr(*col, 1, 255.0)));
        const int g = static_cast<int>(std::lround(DoubleAtOr(*col, 2, 255.0)));
        const int b = static_cast<int>(std::lround(DoubleAtOr(*col, 3, 176.0)));
        aOutRgb     = RgbToAltiumColor(r, g, b);
    }
    return true;
}

int StrokeMmToAltiumSchWidth(double aMm) noexcept
{
    if (aMm <= 0.16)
    {
        return 0;  // Smallest (hairline)
    }
    if (aMm <= 0.35)
    {
        return 1;  // Small
    }
    if (aMm <= 0.70)
    {
        return 2;  // Medium
    }
    return 3;  // Large
}

void CollectLibSymbolBody(const SExprNode& aSymNode, int aUnit, int aStyle, SchLibSymbolDef& aDef)
{
    if (aUnit > aDef.max_unit)
    {
        aDef.max_unit = aUnit;
    }
    for (std::size_t i = 1; i < aSymNode.children.size(); ++i)
    {
        const auto& ch = aSymNode.children[i];
        if (!ch.is_list)
        {
            continue;
        }
        const std::string& h = ch.Head();
        if (h == "symbol")
        {
            const auto [subUnit, subStyle] = ParseSubSymbolUnitAndStyle(AtomAt(ch, 1));
            CollectLibSymbolBody(ch, subUnit, subStyle, aDef);
        }
        else if (h == "rectangle")
        {
            SchLibRect r;
            r.unit  = aUnit;
            r.style = aStyle;
            if (ParseXYNode(ch, "start", r.x1, r.y1) && ParseXYNode(ch, "end", r.x2, r.y2))
            {
                r.stroke_w = ParseStrokeWidthMm(ch, 0.254);
                r.filled   = ParseFillFlag(ch, r.fill_rgb);
                aDef.rects.push_back(r);
            }
        }
        else if (h == "polyline")
        {
            if (const SExprNode* pts = FindChild(ch, "pts"))
            {
                SchLibPoly p;
                p.unit     = aUnit;
                p.style    = aStyle;
                p.stroke_w = ParseStrokeWidthMm(ch, 0.254);
                p.filled   = ParseFillFlag(ch, p.fill_rgb);
                for (std::size_t k = 1; k < pts->children.size(); ++k)
                {
                    if (pts->children[k].is_list && pts->children[k].Head() == "xy")
                    {
                        double x = 0.0, y = 0.0;
                        if (DoubleAt(pts->children[k], 1, x) && DoubleAt(pts->children[k], 2, y))
                        {
                            p.pts.emplace_back(x, y);
                        }
                    }
                }
                if (p.pts.size() >= 2)
                {
                    aDef.polys.push_back(std::move(p));
                }
            }
        }
        else if (h == "circle")
        {
            SchLibCircle c;
            c.unit  = aUnit;
            c.style = aStyle;
            if (ParseXYNode(ch, "center", c.cx, c.cy))
            {
                if (const SExprNode* rn = FindChild(ch, "radius"))
                {
                    c.r = DoubleAtOr(*rn, 1, 0.0);
                }
                c.stroke_w = ParseStrokeWidthMm(ch, 0.254);
                int dummy  = 0;
                c.filled   = ParseFillFlag(ch, dummy);
                if (c.r > 0.0)
                {
                    aDef.circles.push_back(c);
                }
            }
        }
        else if (h == "arc")
        {
            SchLibArc a;
            a.unit     = aUnit;
            a.style    = aStyle;
            if (ParseXYNode(ch, "start", a.sx, a.sy) &&
                ParseXYNode(ch, "mid", a.mx, a.my) &&
                ParseXYNode(ch, "end", a.ex, a.ey))
            {
                a.stroke_w = ParseStrokeWidthMm(ch, 0.254);
                aDef.arcs.push_back(a);
            }
        }
        else if (h == "pin")
        {
            SchLibPin p;
            p.unit       = aUnit;
            p.style      = aStyle;
            p.electrical = AtomAt(ch, 1, "passive");
            p.shape      = AtomAt(ch, 2, "line");
            (void)ParseAtXYAngle(ch, p.x, p.y, &p.angle);
            if (const SExprNode* len = FindChild(ch, "length"))
            {
                p.length = DoubleAtOr(*len, 1, 2.54);
            }
            if (const SExprNode* nm = FindChild(ch, "name"))
            {
                p.name = AtomAt(*nm, 1);
            }
            if (const SExprNode* nu = FindChild(ch, "number"))
            {
                p.number = AtomAt(*nu, 1);
            }
            p.hidden = HasFlag(ch, "hide");
            aDef.pins.push_back(std::move(p));
        }
    }
}

int MapKiCadPinElectricalToAltium(std::string_view aElec) noexcept
{
    // Altium ELECTRICAL: 0=Input, 1=I/O, 2=Output, 3=OpenCollector, 4=Passive, 5=HiZ, 6=OpenEmitter, 7=Power
    if (aElec == "input") return 0;
    if (aElec == "bidirectional") return 1;
    if (aElec == "output") return 2;
    if (aElec == "open_collector") return 3;
    if (aElec == "passive" || aElec == "free" || aElec == "unspecified" || aElec == "no_connect") return 4;
    if (aElec == "tri_state") return 5;
    if (aElec == "open_emitter") return 6;
    if (aElec == "power_in" || aElec == "power_out") return 7;
    return 4;
}

int MapAltiumOrientationFromDeg(double aDeg) noexcept
{
    const double n = NormalizeDeg360(aDeg);
    if (n >= 45.0 && n < 135.0) return 1;   // UPWARDS (90)
    if (n >= 135.0 && n < 225.0) return 2;  // LEFTWARDS (180)
    if (n >= 225.0 && n < 315.0) return 3;  // DOWNWARDS (270)
    return 0;                               // RIGHTWARDS (0)
}

std::pair<double, double> ResolvePaperSizeMm(const SExprNode& aSchRoot)
{
    double w = 297.0;
    double h = 210.0;
    if (const SExprNode* paper = FindChild(aSchRoot, "paper"))
    {
        const std::string kind = AtomAt(*paper, 1, "A4");
        if (kind == "A4") { w = 297.0; h = 210.0; }
        else if (kind == "A3") { w = 420.0; h = 297.0; }
        else if (kind == "A2") { w = 594.0; h = 420.0; }
        else if (kind == "A1") { w = 841.0; h = 594.0; }
        else if (kind == "A0") { w = 1189.0; h = 841.0; }
        else if (kind == "A") { w = 279.4; h = 215.9; }
        else if (kind == "B") { w = 431.8; h = 279.4; }
        else if (kind == "C") { w = 558.8; h = 431.8; }
        else if (kind == "D") { w = 863.6; h = 558.8; }
        else if (kind == "E") { w = 1117.6; h = 863.6; }
        else if (kind == "USLetter") { w = 279.4; h = 215.9; }
        else if (kind == "USLegal") { w = 355.6; h = 215.9; }
        else if (kind == "User")
        {
            w = DoubleAtOr(*paper, 2, 297.0);
            h = DoubleAtOr(*paper, 3, 210.0);
        }
        if (HasFlag(*paper, "portrait") && w > h)
        {
            std::swap(w, h);
        }
    }
    return {w, h};
}

bool IsGroundNetName(std::string_view aName)
{
    const std::string low = ToLowerAscii(TrimAscii(aName));
    return low == "gnd" || low == "agnd" || low == "dgnd" || low == "pgnd" ||
           low == "gndd" || low == "gnda" || low == "vss" || low == "earth" ||
           low == "chassis" || low.find("gnd") != std::string::npos;
}

bool IsPowerFlagSymbol(std::string_view aLibId, std::string_view aVal)
{
    const std::string l1 = ToLowerAscii(aLibId);
    const std::string l2 = ToLowerAscii(aVal);
    return l1.find("pwr_flag") != std::string::npos || l2 == "pwr_flag";
}

int MapLabelShapeToAltiumPortIoType(std::string_view aShape) noexcept
{
    // Altium Port IOTYPE: 0=Unspecified, 1=Output, 2=Input, 3=Bidirectional
    if (aShape == "output") return 1;
    if (aShape == "input") return 2;
    if (aShape == "bidirectional") return 3;
    return 0;
}

std::string NormalizeHierarchyPathNoTrail(std::string_view aRaw)
{
    std::string out(TrimAscii(aRaw));
    std::replace(out.begin(), out.end(), '\\', '/');
    while (out.size() > 1 && out.back() == '/')
    {
        out.pop_back();
    }
    if (!out.empty() && out.front() != '/')
    {
        out.insert(out.begin(), '/');
    }
    return out;
}

bool PathEndsWithUuidSegment(std::string_view aNormPath, std::string_view aSeg)
{
    if (aSeg.empty() || aNormPath.size() < aSeg.size())
    {
        return false;
    }
    const std::size_t off = aNormPath.size() - aSeg.size();
    if (ToLowerAscii(aNormPath.substr(off)) != ToLowerAscii(aSeg))
    {
        return false;
    }
    return off == 0 || aNormPath[off - 1] == '/';
}

struct KiCadSymbolInstanceEntry
{
    std::string project;
    std::string path;
    std::string reference;
    int         unit          = 1;
    bool        has_unit      = false;
    std::string value;
    bool        has_value     = false;
    std::string footprint;
    bool        has_footprint = false;
};

std::vector<KiCadSymbolInstanceEntry> ParseSymbolInstanceEntries(const SExprNode& aSymbolNode)
{
    std::vector<KiCadSymbolInstanceEntry> out;
    const SExprNode* instNode = FindChild(aSymbolNode, "instances");
    if (!instNode)
    {
        return out;
    }
    for (std::size_t p = 1; p < instNode->children.size(); ++p)
    {
        const auto& projNode = instNode->children[p];
        if (!projNode.is_list || projNode.Head() != "project")
        {
            continue;
        }
        const std::string projName = AtomAt(projNode, 1);
        for (std::size_t q = 2; q < projNode.children.size(); ++q)
        {
            const auto& pathNode = projNode.children[q];
            if (!pathNode.is_list || pathNode.Head() != "path")
            {
                continue;
            }
            KiCadSymbolInstanceEntry ent;
            ent.project = projName;
            ent.path    = NormalizeHierarchyPathNoTrail(AtomAt(pathNode, 1));
            for (std::size_t r = 2; r < pathNode.children.size(); ++r)
            {
                const auto& attr = pathNode.children[r];
                if (!attr.is_list)
                {
                    continue;
                }
                const std::string& ah = attr.Head();
                if (ah == "reference")
                {
                    ent.reference = TrimAscii(AtomAt(attr, 1));
                }
                else if (ah == "unit")
                {
                    double u = 1.0;
                    if (DoubleAt(attr, 1, u))
                    {
                        ent.unit     = std::max(1, static_cast<int>(std::lround(u)));
                        ent.has_unit = true;
                    }
                }
                else if (ah == "value")
                {
                    ent.value     = AtomAt(attr, 1);
                    ent.has_value = true;
                }
                else if (ah == "footprint")
                {
                    ent.footprint     = AtomAt(attr, 1);
                    ent.has_footprint = true;
                }
            }
            out.push_back(std::move(ent));
        }
    }
    return out;
}

const KiCadSymbolInstanceEntry* SelectMatchingSymbolInstance(
    const std::vector<KiCadSymbolInstanceEntry>& aEntries,
    const AltiumSheetExportContext&              aCtx)
{
    if (aEntries.empty())
    {
        return nullptr;
    }

    const std::string wantKiid  = NormalizeHierarchyPathNoTrail(aCtx.kiid_path);
    const std::string wantHuman = NormalizeHierarchyPathNoTrail(aCtx.human_path);
    const std::string wantProj  = ToLowerAscii(TrimAscii(aCtx.project_name));

    int                             bestScore = -1;
    const KiCadSymbolInstanceEntry* best      = nullptr;

    for (const auto& ent : aEntries)
    {
        const bool projMatches = !wantProj.empty() && ToLowerAscii(TrimAscii(ent.project)) == wantProj;
        int        score       = -1;

        if (!wantKiid.empty() && wantKiid != "/" && ToLowerAscii(ent.path) == ToLowerAscii(wantKiid))
        {
            score = projMatches ? 1000 : 950;
        }
        else if (!aCtx.sheet_symbol_uuid.empty() && PathEndsWithUuidSegment(ent.path, aCtx.sheet_symbol_uuid))
        {
            score = projMatches ? 860 : 820;
        }
        else if (!wantHuman.empty() && wantHuman != "/" && ToLowerAscii(ent.path) == ToLowerAscii(wantHuman))
        {
            score = projMatches ? 760 : 720;
        }
        else if (aCtx.is_root)
        {
            const auto slashCount = std::count(ent.path.begin(), ent.path.end(), '/');
            if (ent.path == "/" || (slashCount == 1 && ent.path.size() > 1))
            {
                score = projMatches ? 650 : 600;
            }
        }

        if (score > bestScore)
        {
            bestScore = score;
            best      = &ent;
        }
    }

    if (best)
    {
        return best;
    }

    if (aEntries.size() == 1)
    {
        return &aEntries[0];
    }
    if (aCtx.instance_ordinal_for_file < aEntries.size())
    {
        return &aEntries[aCtx.instance_ordinal_for_file];
    }
    return nullptr;
}

}  // namespace

bool ExportSingleSchematicSheetWithContext(
    const std::filesystem::path&         aSchPath,
    const std::filesystem::path&         aOutSchDocPath,
    const AltiumSheetExportContext&      aCtx,
    SchExportSharedState&                aShared,
    AltiumExportStats&                   aStats,
    std::vector<AltiumExportDiagnostic>& aDiags,
    std::string&                         aOutContent,
    std::string*                         aOutErr);

bool ExportSingleSchematicSheet(
    const std::filesystem::path&           aSchPath,
    const std::filesystem::path&           aOutSchDocPath,
    SchExportSharedState&                  aShared,
    AltiumExportStats&                     aStats,
    std::vector<AltiumExportDiagnostic>&   aDiags,
    std::string&                           aOutContent,
    std::string*                           aOutErr)
{
    AltiumSheetExportContext defaultCtx;
    defaultCtx.is_root              = true;
    defaultCtx.net_identifier_scope = 1;
    defaultCtx.human_path           = "/";
    return ExportSingleSchematicSheetWithContext(
        aSchPath, aOutSchDocPath, defaultCtx, aShared, aStats, aDiags, aOutContent, aOutErr);
}

bool ExportSingleSchematicSheetWithContext(
    const std::filesystem::path&           aSchPath,
    const std::filesystem::path&           aOutSchDocPath,
    const AltiumSheetExportContext&        aCtx,
    SchExportSharedState&                  aShared,
    AltiumExportStats&                     aStats,
    std::vector<AltiumExportDiagnostic>&   aDiags,
    std::string&                           aOutContent,
    std::string*                           aOutErr)
{
    std::string srcText;
    if (!ReadWholeFileUtf8(aSchPath, srcText))
    {
        if (aOutErr)
        {
            *aOutErr = "无法读取原理图文件: " + PathToUtf8(aSchPath);
        }
        return false;
    }

    SExprNode root;
    if (!ParseSExprRoot(srcText, root) || root.Head() != "kicad_sch")
    {
        if (aOutErr)
        {
            *aOutErr = "原理图 S-Expression 格式无效: " + PathToUtf8(aSchPath);
        }
        return false;
    }

    const auto [pageW, pageH] = ResolvePaperSizeMm(root);
    auto toDxpX = [](double xMm) -> double { return xMm / kMmPerDxpUnit; };
    auto toDxpY = [pageH](double yMm) -> double { return (pageH - yMm) / kMmPerDxpUnit; };

    // 1. Parse embedded lib_symbols
    std::unordered_map<std::string, SchLibSymbolDef> libDefs;
    if (const SExprNode* libSyms = FindChild(root, "lib_symbols"))
    {
        for (std::size_t i = 1; i < libSyms->children.size(); ++i)
        {
            const auto& sn = libSyms->children[i];
            if (!sn.is_list || sn.Head() != "symbol")
            {
                continue;
            }
            SchLibSymbolDef def;
            def.name = AtomAt(sn, 1);
            if (const SExprNode* ext = FindChild(sn, "extends"))
            {
                def.extends_name = AtomAt(*ext, 1);
            }
            def.is_power = (FindChild(sn, "power") != nullptr);
            if (const SExprNode* pn = FindChild(sn, "pin_names"))
            {
                def.hide_pin_names = HasFlag(*pn, "hide");
            }
            if (const SExprNode* pu = FindChild(sn, "pin_numbers"))
            {
                def.hide_pin_nums = HasFlag(*pu, "hide");
            }
            CollectLibSymbolBody(sn, 0, 0, def);
            if (!def.name.empty())
            {
                libDefs[def.name] = std::move(def);
            }
        }
    }
    // Resolve multi-level (extends "Parent") inheritance inside lib_symbols safely
    std::set<std::string> resolvedExt;
    std::function<void(const std::string&, std::set<std::string>&)> resolveExtendsRec =
        [&](const std::string& nm, std::set<std::string>& visiting) {
            if (resolvedExt.count(nm) || visiting.count(nm)) return;
            auto defIt = libDefs.find(nm);
            if (defIt == libDefs.end()) return;
            SchLibSymbolDef& def = defIt->second;
            if (def.extends_name.empty())
            {
                resolvedExt.insert(nm);
                return;
            }
            std::string parentKey = def.extends_name;
            auto        it        = libDefs.find(parentKey);
            if (it == libDefs.end())
            {
                const size_t colon = nm.find(':');
                if (colon != std::string::npos)
                {
                    parentKey = nm.substr(0, colon + 1) + def.extends_name;
                    it        = libDefs.find(parentKey);
                }
            }
            if (it != libDefs.end())
            {
                visiting.insert(nm);
                resolveExtendsRec(parentKey, visiting);
                visiting.erase(nm);
                const SchLibSymbolDef& parentDef = libDefs.at(parentKey);
                if (def.pins.empty()) def.pins = parentDef.pins;
                if (def.rects.empty()) def.rects = parentDef.rects;
                if (def.polys.empty()) def.polys = parentDef.polys;
                if (def.circles.empty()) def.circles = parentDef.circles;
                if (def.arcs.empty()) def.arcs = parentDef.arcs;
                def.is_power = def.is_power || parentDef.is_power;
                def.max_unit = std::max(def.max_unit, parentDef.max_unit);
            }
            resolvedExt.insert(nm);
        };
    for (const auto& kv : libDefs)
    {
        std::set<std::string> visiting;
        resolveExtendsRec(kv.first, visiting);
    }

    // 2. Collect output records (Record 0 = RECORD=31 Sheet)
    std::vector<std::string> records;
    records.reserve(512);

    {
        std::string rec = "|RECORD=31";
        rec += "|FONTIDCOUNT=4";
        rec += "|SIZE1=10|FONTNAME1=Times New Roman";
        rec += "|SIZE2=10|ROTATION2=90|FONTNAME2=Times New Roman";
        rec += "|SIZE3=10|BOLD3=T|FONTNAME3=Times New Roman";
        rec += "|SIZE4=12|BOLD4=T|FONTNAME4=Times New Roman";
        rec += "|USEMBCS=T|ISBOC=T|HOTSPOTGRIDON=T|HOTSPOTGRIDSIZE=4|SYSTEMFONT=1";
        rec += "|BORDERON=T|TITLEBLOCKON=T|SHEETNUMBERSPACESIZE=4|AREACOLOR=16317695";
        rec += "|SNAPGRIDON=T|SNAPGRIDSIZE=10|VISIBLEGRIDON=T|VISIBLEGRIDSIZE=10";
        rec += "|USECUSTOMSHEET=T";
        AppendSchCoord(rec, "CUSTOMX", pageW / kMmPerDxpUnit);
        AppendSchCoord(rec, "CUSTOMY", pageH / kMmPerDxpUnit);
        rec += "|WORKSPACEORIENTATION=0|SHOWHIDDENPINS=F|SHOWHIDDENFIELDS=F|DISPLAY_UNIT=4";
        records.push_back(std::move(rec));
    }

    auto emitRec = [&](std::string r) -> int {
        const int idx = static_cast<int>(records.size());
        records.push_back(std::move(r));
        return idx;
    };

    // Emit sheet title block parameters if present
    if (const SExprNode* tb = FindChild(root, "title_block"))
    {
        auto emitSheetParam = [&](const char* kicadKey, const char* altName) {
            if (const SExprNode* n = FindChild(*tb, kicadKey))
            {
                const std::string val = AtomAt(*n, 1);
                if (!val.empty())
                {
                    std::string r = "|RECORD=41|OWNERINDEX=0|ISHIDDEN=T|FONTID=1";
                    AppendSchProp(r, "NAME", altName);
                    AppendSchProp(r, "TEXT", val);
                    emitRec(std::move(r));
                }
            }
        };
        emitSheetParam("title", "Title");
        emitSheetParam("date", "Date");
        emitSheetParam("rev", "Revision");
        emitSheetParam("company", "Organization");
    }

    int         skippedPowerFlags = 0;
    std::size_t sheetOrdInParent  = 0;

    auto emitPortRecord = [&](const SExprNode& aNode, const std::string& aText, double aX, double aY, double aAng) {
        const SExprNode*  shNode = FindChild(aNode, "shape");
        const std::string shape  = shNode ? AtomAt(*shNode, 1, "bidirectional") : "bidirectional";
        const int         ioType = MapLabelShapeToAltiumPortIoType(shape);

        // Use exact integer DXP width so LOCATION.X + WIDTH lands precisely on the wire hotspot without fractional drift
        const double widthDxp = std::ceil(std::max(4.0, static_cast<double>(aText.size()) * 0.75 + 1.4));
        const int    ori      = MapAltiumOrientationFromDeg(aAng);
        double       locXDxp  = toDxpX(aX);
        if (ori == 2 && locXDxp >= widthDxp)
        {
            locXDxp -= widthDxp;
        }

        std::string rec = "|RECORD=18|OWNERINDEX=0|TEXTFONTID=1|COLOR=128|AREACOLOR=8454143|TEXTCOLOR=128";
        AppendSchCoord(rec, "LOCATION.X", locXDxp);
        AppendSchCoord(rec, "LOCATION.Y", toDxpY(aY));
        AppendSchCoord(rec, "WIDTH", widthDxp);
        AppendSchCoord(rec, "HEIGHT", 1.0);
        rec += "|IOTYPE=" + std::to_string(ioType);
        rec += "|STYLE=3|ALIGNMENT=1";
        AppendSchProp(rec, "NAME", aText);
        emitRec(std::move(rec));
        ++aStats.schematic_labels;
    };

    // 3. Walk top-level items inside (kicad_sch ...)
    for (std::size_t i = 1; i < root.children.size(); ++i)
    {
        const auto& node = root.children[i];
        if (!node.is_list)
        {
            continue;
        }
        const std::string& head = node.Head();

        // --- Wire / Bus ---
        if (head == "wire" || head == "bus")
        {
            const SExprNode* pts = FindChild(node, "pts");
            if (!pts)
            {
                continue;
            }
            std::vector<std::pair<double, double>> xy;
            for (std::size_t k = 1; k < pts->children.size(); ++k)
            {
                if (pts->children[k].is_list && pts->children[k].Head() == "xy")
                {
                    double x = 0.0, y = 0.0;
                    if (DoubleAt(pts->children[k], 1, x) && DoubleAt(pts->children[k], 2, y))
                    {
                        xy.emplace_back(x, y);
                    }
                }
            }
            if (xy.size() < 2)
            {
                continue;
            }
            const bool  isBus = (head == "bus");
            std::string rec   = isBus ? "|RECORD=26|OWNERINDEX=0|LINEWIDTH=2|COLOR=8388608"
                                      : "|RECORD=27|OWNERINDEX=0|LINEWIDTH=1|COLOR=8388608";
            rec += "|LOCATIONCOUNT=" + std::to_string(xy.size());
            for (std::size_t k = 0; k < xy.size(); ++k)
            {
                const std::string idxStr = std::to_string(k + 1);
                AppendSchCoord(rec, "X" + idxStr, toDxpX(xy[k].first));
                AppendSchCoord(rec, "Y" + idxStr, toDxpY(xy[k].second));
            }
            emitRec(std::move(rec));
            if (isBus) ++aStats.schematic_buses;
            else ++aStats.schematic_wires;
        }
        // --- Bus Entry ---
        else if (head == "bus_entry")
        {
            double x = 0.0, y = 0.0, dx = 2.54, dy = 2.54;
            if (ParseAtXYAngle(node, x, y))
            {
                (void)ParseXYNode(node, "size", dx, dy);
                std::string rec = "|RECORD=37|OWNERINDEX=0|LINEWIDTH=1|COLOR=8388608";
                AppendSchCoord(rec, "LOCATION.X", toDxpX(x));
                AppendSchCoord(rec, "LOCATION.Y", toDxpY(y));
                AppendSchCoord(rec, "CORNER.X", toDxpX(x + dx));
                AppendSchCoord(rec, "CORNER.Y", toDxpY(y + dy));
                emitRec(std::move(rec));
            }
        }
        // --- Junction ---
        else if (head == "junction")
        {
            double x = 0.0, y = 0.0;
            if (ParseAtXYAngle(node, x, y))
            {
                std::string rec = "|RECORD=29|OWNERINDEX=0|COLOR=128";
                AppendSchCoord(rec, "LOCATION.X", toDxpX(x));
                AppendSchCoord(rec, "LOCATION.Y", toDxpY(y));
                emitRec(std::move(rec));
                ++aStats.schematic_junctions;
            }
        }
        // --- No-Connect -> Altium No-ERC (RECORD=22) ---
        else if (head == "no_connect")
        {
            double x = 0.0, y = 0.0;
            if (ParseAtXYAngle(node, x, y))
            {
                std::string rec = "|RECORD=22|OWNERINDEX=0|ISACTIVE=T|SUPPRESSALL=T|COLOR=128";
                AppendSchCoord(rec, "LOCATION.X", toDxpX(x));
                AppendSchCoord(rec, "LOCATION.Y", toDxpY(y));
                emitRec(std::move(rec));
                ++aStats.schematic_no_ercs;
            }
        }
        // --- Sheet-Local Net Label -> RECORD=25 (strictly sheet-local under NetIdentifierScope=1/2) ---
        else if (head == "label")
        {
            const std::string text = AtomAt(node, 1);
            double            x = 0.0, y = 0.0, ang = 0.0;
            if (!text.empty() && ParseAtXYAngle(node, x, y, &ang))
            {
                std::string rec = "|RECORD=25|OWNERINDEX=0|FONTID=1|COLOR=128";
                AppendSchCoord(rec, "LOCATION.X", toDxpX(x));
                AppendSchCoord(rec, "LOCATION.Y", toDxpY(y));
                rec += "|ORIENTATION=" + std::to_string(MapAltiumOrientationFromDeg(ang));
                rec += "|JUSTIFICATION=0";
                AppendSchProp(rec, "TEXT", text);
                emitRec(std::move(rec));
                ++aStats.schematic_labels;
            }
        }
        // --- Cross-Sheet Global Label -> Global Port (RECORD=18 in Flat/Global; RECORD=17 Power Port in Hierarchical) ---
        else if (head == "global_label")
        {
            const std::string text = AtomAt(node, 1);
            double            x = 0.0, y = 0.0, ang = 0.0;
            if (!text.empty() && ParseAtXYAngle(node, x, y, &ang))
            {
                if (aCtx.net_identifier_scope == 2)
                {
                    // In Altium Hierarchical scope (NetIdentifierScope=2), RECORD=18 Ports bind strictly
                    // to parent Sheet Entries, whereas RECORD=17 Power Ports (ISOFFSHEETCONNECTOR=F)
                    // always connect globally across all sheets without "Unmatched Port" ERC errors.
                    const bool isGnd  = IsGroundNetName(text);
                    const int  style  = isGnd ? 4 : 1;  // 4=Power Ground, 1=Arrow
                    const int  altOri = MapAltiumOrientationFromDeg(ang);

                    std::string pwr = "|RECORD=17|OWNERINDEX=0|COLOR=128|FONTID=1|SHOWNETNAME=T|ISOFFSHEETCONNECTOR=F";
                    AppendSchCoord(pwr, "LOCATION.X", toDxpX(x));
                    AppendSchCoord(pwr, "LOCATION.Y", toDxpY(y));
                    pwr += "|STYLE=" + std::to_string(style);
                    pwr += "|ORIENTATION=" + std::to_string(altOri);
                    AppendSchProp(pwr, "TEXT", text);
                    emitRec(std::move(pwr));
                    ++aStats.schematic_labels;
                }
                else
                {
                    emitPortRecord(node, text, x, y, ang);
                }
            }
        }
        // --- Hierarchical Label -> Altium Port (RECORD=18) ---
        else if (head == "hierarchical_label")
        {
            const std::string text = AtomAt(node, 1);
            double            x = 0.0, y = 0.0, ang = 0.0;
            if (!text.empty() && ParseAtXYAngle(node, x, y, &ang))
            {
                emitPortRecord(node, text, x, y, ang);
            }
        }
        // --- Differential Pair / NetClass Directive Flag -> Altium Parameter Set (RECORD=43 + RECORD=41) ---
        else if (head == "netclass_flag" || head == "directive_label")
        {
            const std::string labelText = AtomAt(node, 1);
            std::string       clsName   = (head == "netclass_flag") ? labelText : "";
            for (std::size_t k = 1; k < node.children.size(); ++k)
            {
                const auto& ch = node.children[k];
                if (ch.is_list && ch.Head() == "property")
                {
                    const std::string pn = ToLowerAscii(TrimAscii(AtomAt(ch, 1)));
                    const std::string pv = TrimAscii(AtomAt(ch, 2));
                    if ((pn == "netclass" || pn == "net class") && !pv.empty())
                    {
                        clsName = pv;
                    }
                }
            }
            if (clsName.empty())
            {
                clsName = labelText;
            }
            double x = 0.0, y = 0.0;
            if ((!clsName.empty() || !labelText.empty()) && ParseAtXYAngle(node, x, y))
            {
                const bool  isDiff = lixteen::pcb::IsDiffPairDirectiveClassName(clsName) ||
                                    lixteen::pcb::IsDiffPairDirectiveClassName(labelText);
                std::string pset   = "|RECORD=43|OWNERINDEX=0|COLOR=255|STYLE=0|ORIENTATION=0";
                AppendSchCoord(pset, "LOCATION.X", toDxpX(x));
                AppendSchCoord(pset, "LOCATION.Y", toDxpY(y));
                AppendSchProp(pset, "NAME", isDiff ? "Differential Pair" : (labelText.empty() ? clsName : labelText));
                const int psetIdx = emitRec(std::move(pset));

                if (isDiff)
                {
                    std::string dpParam = "|RECORD=41|OWNERINDEX=" + std::to_string(psetIdx) +
                                          "|ISHIDDEN=T|FONTID=1|NAME=DifferentialPair|TEXT=True";
                    emitRec(std::move(dpParam));
                    ++aStats.schematic_diff_pairs;
                }
                if (!clsName.empty())
                {
                    std::string clsParam = "|RECORD=41|OWNERINDEX=" + std::to_string(psetIdx) +
                                           "|ISHIDDEN=T|FONTID=1|NAME=ClassName";
                    AppendSchProp(clsParam, "TEXT", clsName);
                    emitRec(std::move(clsParam));
                }
            }
        }
        // --- Text / Text Box ---
        else if (head == "text")
        {
            const std::string text = AtomAt(node, 1);
            double            x = 0.0, y = 0.0, ang = 0.0;
            if (!text.empty() && ParseAtXYAngle(node, x, y, &ang))
            {
                std::string rec = "|RECORD=4|OWNERINDEX=0|FONTID=1|COLOR=8388608";
                AppendSchCoord(rec, "LOCATION.X", toDxpX(x));
                AppendSchCoord(rec, "LOCATION.Y", toDxpY(y));
                rec += "|ORIENTATION=" + std::to_string(MapAltiumOrientationFromDeg(ang));
                AppendSchProp(rec, "TEXT", text);
                emitRec(std::move(rec));
            }
        }
        else if (head == "text_box")
        {
            const std::string text = AtomAt(node, 1);
            double            x = 0.0, y = 0.0, w = 20.0, h = 10.0;
            if (ParseAtXYAngle(node, x, y))
            {
                (void)ParseXYNode(node, "size", w, h);
                std::string rec = "|RECORD=28|OWNERINDEX=0|FONTID=1|WORDWRAP=T|SHOWBORDER=T|ISSOLID=F|COLOR=8388608|TEXTCOLOR=0|AREACOLOR=16777215|ALIGNMENT=1|LINEWIDTH=1";
                AppendSchCoord(rec, "LOCATION.X", toDxpX(x));
                AppendSchCoord(rec, "LOCATION.Y", toDxpY(y + h));
                AppendSchCoord(rec, "CORNER.X", toDxpX(x + w));
                AppendSchCoord(rec, "CORNER.Y", toDxpY(y));
                AppendSchProp(rec, "TEXT", text);
                emitRec(std::move(rec));
            }
        }
        // --- Free Graphic Primitives ---
        else if (head == "polyline")
        {
            if (const SExprNode* pts = FindChild(node, "pts"))
            {
                std::vector<std::pair<double, double>> xy;
                for (std::size_t k = 1; k < pts->children.size(); ++k)
                {
                    if (pts->children[k].is_list && pts->children[k].Head() == "xy")
                    {
                        double x = 0.0, y = 0.0;
                        if (DoubleAt(pts->children[k], 1, x) && DoubleAt(pts->children[k], 2, y))
                        {
                            xy.emplace_back(x, y);
                        }
                    }
                }
                if (xy.size() >= 2)
                {
                    std::string rec = "|RECORD=6|OWNERINDEX=0|COLOR=8388608|LINEWIDTH=" +
                                      std::to_string(StrokeMmToAltiumSchWidth(ParseStrokeWidthMm(node, 0.254))) +
                                      "|LOCATIONCOUNT=" + std::to_string(xy.size());
                    for (std::size_t k = 0; k < xy.size(); ++k)
                    {
                        const std::string idxStr = std::to_string(k + 1);
                        AppendSchCoord(rec, "X" + idxStr, toDxpX(xy[k].first));
                        AppendSchCoord(rec, "Y" + idxStr, toDxpY(xy[k].second));
                    }
                    emitRec(std::move(rec));
                }
            }
        }
        else if (head == "rectangle")
        {
            double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
            if (ParseXYNode(node, "start", x1, y1) && ParseXYNode(node, "end", x2, y2))
            {
                int        fillRgb = 16777215;
                const bool filled  = ParseFillFlag(node, fillRgb);
                std::string rec    = "|RECORD=14|OWNERINDEX=0|COLOR=8388608|LINEWIDTH=" +
                                  std::to_string(StrokeMmToAltiumSchWidth(ParseStrokeWidthMm(node, 0.254))) +
                                  "|ISSOLID=" + (filled ? "T" : "F") +
                                  "|AREACOLOR=" + std::to_string(fillRgb);
                AppendSchCoord(rec, "LOCATION.X", toDxpX(std::min(x1, x2)));
                AppendSchCoord(rec, "LOCATION.Y", toDxpY(std::max(y1, y2)));
                AppendSchCoord(rec, "CORNER.X", toDxpX(std::max(x1, x2)));
                AppendSchCoord(rec, "CORNER.Y", toDxpY(std::min(y1, y2)));
                emitRec(std::move(rec));
            }
        }
        // --- Hierarchical Sheet Symbol (RECORD=15 + 32 + 33 + 16) ---
        else if (head == "sheet")
        {
            double x = 0.0, y = 0.0, w = 25.4, h = 25.4;
            if (!ParseAtXYAngle(node, x, y))
            {
                continue;
            }
            (void)ParseXYNode(node, "size", w, h);

            std::string sheetName = "SubSheet";
            std::string sheetFile;
            for (std::size_t k = 1; k < node.children.size(); ++k)
            {
                const auto& ch = node.children[k];
                if (ch.is_list && ch.Head() == "property")
                {
                    const std::string pn = ToLowerAscii(TrimAscii(AtomAt(ch, 1)));
                    const std::string pv = AtomAt(ch, 2);
                    if (pn == "sheetname" || pn == "sheet name") sheetName = pv;
                    else if (pn == "sheetfile" || pn == "sheet file") sheetFile = pv;
                }
            }

            const std::size_t curSheetOrd = sheetOrdInParent++;
            std::string       adSubFileName;
            if (curSheetOrd < aCtx.child_sheet_ad_names.size() &&
                !aCtx.child_sheet_ad_names[curSheetOrd].empty())
            {
                adSubFileName = aCtx.child_sheet_ad_names[curSheetOrd];
            }
            else if (!sheetFile.empty())
            {
                const std::filesystem::path subSrc = aSchPath.parent_path() / PathFromUtf8(sheetFile);
                std::error_code             ec;
                if (std::filesystem::exists(subSrc, ec))
                {
                    const std::string canonKey =
                        ToLowerAscii(PathToUtf8(std::filesystem::weakly_canonical(subSrc, ec)));
                    auto it = aShared.sch_file_to_ad_rel.find(canonKey);
                    if (it == aShared.sch_file_to_ad_rel.end())
                    {
                        adSubFileName = aShared.AllocateUniqueSchDocName(PathToUtf8(subSrc.stem()));
                        aShared.sch_file_to_ad_rel[canonKey] = adSubFileName;
                        if (aShared.visited_canon.insert(canonKey).second)
                        {
                            aShared.ordered_subsheets.push_back(subSrc);
                        }
                    }
                    else
                    {
                        adSubFileName = it->second;
                    }
                }
                else
                {
                    adSubFileName =
                        aShared.AllocateUniqueSchDocName(PathToUtf8(PathFromUtf8(sheetFile).stem()));
                }
            }
            else
            {
                adSubFileName = aShared.AllocateUniqueSchDocName(sheetName);
            }

            std::string shRec = "|RECORD=15|OWNERINDEX=0|ISSOLID=T|COLOR=128|AREACOLOR=11599871";
            // In Altium SHEET_SYMBOL, LOCATION is top-left (in Y-up!) and YSIZE extends downward
            AppendSchCoord(shRec, "LOCATION.X", toDxpX(x));
            AppendSchCoord(shRec, "LOCATION.Y", toDxpY(y));
            AppendSchCoord(shRec, "XSIZE", w / kMmPerDxpUnit);
            AppendSchCoord(shRec, "YSIZE", h / kMmPerDxpUnit);
            const int shIdx = emitRec(std::move(shRec));

            std::string nameRec = "|RECORD=32|OWNERINDEX=" + std::to_string(shIdx) + "|FONTID=1|COLOR=0";
            AppendSchCoord(nameRec, "LOCATION.X", toDxpX(x));
            AppendSchCoord(nameRec, "LOCATION.Y", toDxpY(y - 1.5));
            AppendSchProp(nameRec, "TEXT", sheetName);
            emitRec(std::move(nameRec));

            std::string fileRec = "|RECORD=33|OWNERINDEX=" + std::to_string(shIdx) + "|FONTID=1|COLOR=0";
            AppendSchCoord(fileRec, "LOCATION.X", toDxpX(x));
            AppendSchCoord(fileRec, "LOCATION.Y", toDxpY(y + h + 2.0));
            AppendSchProp(fileRec, "TEXT", adSubFileName);
            emitRec(std::move(fileRec));

            // Sheet entries (pins)
            for (std::size_t k = 1; k < node.children.size(); ++k)
            {
                const auto& ch = node.children[k];
                if (!ch.is_list || ch.Head() != "pin")
                {
                    continue;
                }
                const std::string pinName = AtomAt(ch, 1);
                const std::string ioStr   = AtomAt(ch, 2, "bidirectional");
                double            px = x, py = y;
                (void)ParseAtXYAngle(ch, px, py);

                // Side: 0=Left, 1=Right, 2=Top, 3=Bottom
                int    side     = 0;
                double distMm   = std::max(0.0, py - y);
                if (std::abs(px - (x + w)) < 0.5)
                {
                    side   = 1;
                    distMm = std::max(0.0, py - y);
                }
                else if (std::abs(py - y) < 0.5)
                {
                    side   = 2;
                    distMm = std::max(0.0, px - x);
                }
                else if (std::abs(py - (y + h)) < 0.5)
                {
                    side   = 3;
                    distMm = std::max(0.0, px - x);
                }

                int ioType = 0;
                if (ioStr == "output") ioType = 1;
                else if (ioStr == "input") ioType = 2;
                else if (ioStr == "bidirectional") ioType = 3;

                // Note: ReadKiCadUnitFrac1 in altium_parser_sch.cpp reads DISTANCEFROMTOP in 100-mil (=10 DXP) units
                const double    dist100Mil = distMm / 2.54;
                const long long dScaled    = std::llround(dist100Mil * 100000.0);
                long long       dWhole     = dScaled / 100000LL;
                long long       dFrac      = dScaled % 100000LL;
                if (dFrac < 0)
                {
                    dWhole -= 1;
                    dFrac += 100000LL;
                }
                std::string ent = "|RECORD=16|OWNERINDEX=" + std::to_string(shIdx) +
                                  "|TEXTFONTID=1|COLOR=128|AREACOLOR=8454143|TEXTCOLOR=128" +
                                  "|SIDE=" + std::to_string(side) +
                                  "|IOTYPE=" + std::to_string(ioType) + "|STYLE=3";
                ent += "|DISTANCEFROMTOP=" + std::to_string(dWhole);
                if (dFrac != 0)
                {
                    ent += "|DISTANCEFROMTOP_FRAC1=" + std::to_string(dFrac);
                }
                AppendSchProp(ent, "NAME", pinName);
                emitRec(std::move(ent));
            }
            ++aStats.schematic_subsheets;
        }
        // --- Placed Symbol Instance (Power Port -> RECORD=17; Component -> RECORD=1 + children) ---
        else if (head == "symbol")
        {
            const SExprNode* libIdNode = FindChild(node, "lib_id");
            const std::string libId    = libIdNode ? AtomAt(*libIdNode, 1) : std::string();
            double            sx = 0.0, sy = 0.0, sang = 0.0;
            if (!ParseAtXYAngle(node, sx, sy, &sang))
            {
                continue;
            }
            bool mirrorX = false;
            bool mirrorY = false;
            if (const SExprNode* mir = FindChild(node, "mirror"))
            {
                const std::string m = AtomAt(*mir, 1);
                mirrorX             = (m == "x");
                mirrorY             = (m == "y");
            }
            int unit = 1;
            if (const SExprNode* un = FindChild(node, "unit"))
            {
                unit = std::max(1, static_cast<int>(std::lround(DoubleAtOr(*un, 1, 1.0))));
            }
            int bodyStyle = 1;
            if (const SExprNode* bs = FindChild(node, "body_style"))
            {
                bodyStyle = std::max(1, static_cast<int>(std::lround(DoubleAtOr(*bs, 1, 1.0))));
            }
            else if (const SExprNode* cv = FindChild(node, "convert"))
            {
                bodyStyle = std::max(1, static_cast<int>(std::lround(DoubleAtOr(*cv, 1, 1.0))));
            }
            std::string kicadUuid;
            if (const SExprNode* uu = FindChild(node, "uuid"))
            {
                kicadUuid = AtomAt(*uu, 1);
            }

            // Collect properties
            struct SchPropInfo
            {
                std::string name;
                std::string value;
                double      x      = 0.0;
                double      y      = 0.0;
                double      angle  = 0.0;
                bool        has_at = false;
                bool        hidden = false;
            };
            std::vector<SchPropInfo> props;
            std::string              refVal;
            std::string              valVal;
            std::string              fpVal;
            std::string              descVal;
            for (std::size_t k = 1; k < node.children.size(); ++k)
            {
                const auto& ch = node.children[k];
                if (!ch.is_list || ch.Head() != "property")
                {
                    continue;
                }
                SchPropInfo pi;
                pi.name   = AtomAt(ch, 1);
                pi.value  = AtomAt(ch, 2);
                pi.has_at = ParseAtXYAngle(ch, pi.x, pi.y, &pi.angle);
                if (const SExprNode* eff = FindChild(ch, "effects"))
                {
                    pi.hidden = HasFlag(*eff, "hide");
                }
                if (pi.name == "Reference") refVal = pi.value;
                else if (pi.name == "Value") valVal = pi.value;
                else if (pi.name == "Footprint") fpVal = pi.value;
                else if (pi.name == "Description" || pi.name == "ki_description") descVal = pi.value;
                props.push_back(std::move(pi));
            }

            // Override Reference / Unit / Value / Footprint from KiCad 7-10 hierarchical (instances ...) block
            const auto instEntries = ParseSymbolInstanceEntries(node);
            if (const KiCadSymbolInstanceEntry* matchedInst = SelectMatchingSymbolInstance(instEntries, aCtx))
            {
                if (!matchedInst->reference.empty())
                {
                    refVal      = matchedInst->reference;
                    bool hadRef = false;
                    for (auto& prop : props)
                    {
                        if (prop.name == "Reference")
                        {
                            prop.value = matchedInst->reference;
                            hadRef     = true;
                            break;
                        }
                    }
                    if (!hadRef)
                    {
                        SchPropInfo refProp;
                        refProp.name  = "Reference";
                        refProp.value = matchedInst->reference;
                        props.insert(props.begin(), std::move(refProp));
                    }
                }
                if (matchedInst->has_unit && matchedInst->unit >= 1)
                {
                    unit = matchedInst->unit;
                }
                if (matchedInst->has_value && matchedInst->value != "~")
                {
                    valVal      = matchedInst->value;
                    bool hadVal = false;
                    for (auto& prop : props)
                    {
                        if (prop.name == "Value")
                        {
                            prop.value = matchedInst->value;
                            hadVal     = true;
                            break;
                        }
                    }
                    if (!hadVal)
                    {
                        SchPropInfo valProp;
                        valProp.name  = "Value";
                        valProp.value = matchedInst->value;
                        props.push_back(std::move(valProp));
                    }
                }
                if (matchedInst->has_footprint && matchedInst->footprint != "~")
                {
                    fpVal = matchedInst->footprint;
                }
            }

            const auto   libIt   = libDefs.find(libId);
            const bool   isPower = (libIt != libDefs.end() && libIt->second.is_power) ||
                                   ToLowerAscii(libId).rfind("power:", 0) == 0 ||
                                   (!refVal.empty() && refVal[0] == '#');

            if (isPower)
            {
                if (IsPowerFlagSymbol(libId, valVal))
                {
                    ++skippedPowerFlags;
                    continue;
                }
                const std::string netName = valVal.empty() ? StripLibPrefix(libId) : valVal;
                const bool        isGnd   = IsGroundNetName(netName);
                const int         style   = isGnd ? 4 : 2;  // 4=Power Ground, 2=Bar
                // In KiCad, GND symbol usually points down (0° -> DOWNWARDS in Altium = 3),
                // while positive supply bar points up (0° -> UPWARDS in Altium = 1).
                const double baseDeg = isGnd ? 270.0 : 90.0;
                const int    altOri  = MapAltiumOrientationFromDeg(baseDeg + sang);

                std::string pwr = "|RECORD=17|OWNERINDEX=0|COLOR=128|FONTID=1|SHOWNETNAME=T|ISOFFSHEETCONNECTOR=F";
                AppendSchCoord(pwr, "LOCATION.X", toDxpX(sx));
                AppendSchCoord(pwr, "LOCATION.Y", toDxpY(sy));
                pwr += "|STYLE=" + std::to_string(style);
                pwr += "|ORIENTATION=" + std::to_string(altOri);
                AppendSchProp(pwr, "TEXT", netName);
                emitRec(std::move(pwr));
                ++aStats.schematic_power_ports;
                continue;
            }

            // Transform helper matching KiCad SCH_SYMBOL::GetTransform():
            // rotate library-local (lx, ly) by sang FIRST, map Y-up -> sheet Y-down (dx = rx, dy = -ry),
            // THEN apply sheet-axis mirroring (mirrorX negates sheet Y, mirrorY negates sheet X).
            const double rad = sang * kDegToRad;
            const double cs  = std::cos(rad);
            const double sn  = std::sin(rad);
            auto libPtToAltDxp = [&](double lx, double ly) -> std::pair<double, double> {
                const double rx  = lx * cs - ly * sn;
                const double ry  = lx * sn + ly * cs;
                double       dx  = rx;
                double       dy  = -ry;
                if (mirrorX) dy = -dy;
                if (mirrorY) dx = -dx;
                const double shX = sx + dx;
                const double shY = sy + dy;
                return {toDxpX(shX), toDxpY(shY)};
            };

            // Stable 8-char Altium UniqueID shared with PCB SOURCEUNIQUEID via Reference
            const std::string baseUidSeed = kicadUuid.empty() ? (refVal + ":" + libId) : kicadUuid;
            const std::string uidSeed     = (!aCtx.is_root && !aCtx.kiid_path.empty())
                                                ? (aCtx.kiid_path + ":" + baseUidSeed)
                                                : baseUidSeed;
            std::string uid = MakeAltiumUid8(uidSeed);
            if (!refVal.empty())
            {
                auto uidIt = aShared.ref_to_altium_uid.find(refVal);
                if (uidIt == aShared.ref_to_altium_uid.end())
                {
                    aShared.ref_to_altium_uid[refVal] = uid;
                }
                else
                {
                    uid = uidIt->second;  // Multi-unit symbol shares same Altium component UniqueID
                }
            }

            const std::string libRef = StripLibPrefix(libId).empty() ? (valVal.empty() ? refVal : valVal)
                                                                     : StripLibPrefix(libId);
            const int partCount = (libIt != libDefs.end()) ? std::max(1, libIt->second.max_unit) : 1;

            std::string compRec = "|RECORD=1|OWNERINDEX=0|INDEXINSHEET=" + std::to_string(aStats.schematic_symbols) +
                                  "|OWNERPARTID=-1|CURRENTPARTID=" + std::to_string(unit) +
                                  "|PARTCOUNT=" + std::to_string(partCount + 1) +
                                  "|DISPLAYMODECOUNT=1|DISPLAYMODE=0|ORIENTATION=0|ISMIRRORED=F" +
                                  "|AREACOLOR=11599871|COLOR=128|PARTIDLOCKED=F|SHOWHIDDENFIELDS=F|SHOWHIDDENPINS=F";
            AppendSchCoord(compRec, "LOCATION.X", toDxpX(sx));
            AppendSchCoord(compRec, "LOCATION.Y", toDxpY(sy));
            AppendSchProp(compRec, "LIBREFERENCE", libRef);
            AppendSchProp(compRec, "SOURCELIBRARYNAME", "Lixteen_Export.SchLib");
            if (!descVal.empty())
            {
                AppendSchProp(compRec, "COMPONENTDESCRIPTION", descVal);
            }
            compRec += "|UNIQUEID=" + uid;
            const int compIdx = emitRec(std::move(compRec));
            ++aStats.schematic_symbols;

            // Emit symbol body primitives & pins for matching unit (unit==0 common or unit==current)
            if (libIt != libDefs.end())
            {
                const auto& def = libIt->second;

                // Rectangles (RECORD=14)
                for (const auto& r : def.rects)
                {
                    if (r.unit != 0 && r.unit != unit) continue;
                    if (r.style != 0 && r.style != bodyStyle) continue;
                    const auto [ax1, ay1] = libPtToAltDxp(r.x1, r.y1);
                    const auto [ax2, ay2] = libPtToAltDxp(r.x2, r.y2);
                    std::string rec = "|RECORD=14|OWNERINDEX=" + std::to_string(compIdx) +
                                      "|ISNOTACCESIBLE=T|OWNERPARTID=" + std::to_string(unit) +
                                      "|OWNERPARTDISPLAYMODE=0|COLOR=128|LINEWIDTH=" +
                                      std::to_string(StrokeMmToAltiumSchWidth(r.stroke_w)) +
                                      "|ISSOLID=" + (r.filled ? "T" : "F") +
                                      "|AREACOLOR=" + std::to_string(r.fill_rgb);
                    AppendSchCoord(rec, "LOCATION.X", std::min(ax1, ax2));
                    AppendSchCoord(rec, "LOCATION.Y", std::min(ay1, ay2));
                    AppendSchCoord(rec, "CORNER.X", std::max(ax1, ax2));
                    AppendSchCoord(rec, "CORNER.Y", std::max(ay1, ay2));
                    emitRec(std::move(rec));
                }

                // Polylines / Polygons (RECORD=6 / RECORD=7)
                for (const auto& pl : def.polys)
                {
                    if (pl.unit != 0 && pl.unit != unit) continue;
                    if (pl.style != 0 && pl.style != bodyStyle) continue;
                    if (pl.pts.size() < 2) continue;
                    const bool  isPoly = pl.filled && pl.pts.size() >= 3;
                    std::string rec    = (isPoly ? "|RECORD=7" : "|RECORD=6");
                    rec += "|OWNERINDEX=" + std::to_string(compIdx) +
                           "|ISNOTACCESIBLE=T|OWNERPARTID=" + std::to_string(unit) +
                           "|OWNERPARTDISPLAYMODE=0|COLOR=128|LINEWIDTH=" +
                           std::to_string(StrokeMmToAltiumSchWidth(pl.stroke_w));
                    if (isPoly)
                    {
                        rec += "|ISSOLID=T|AREACOLOR=" + std::to_string(pl.fill_rgb);
                    }
                    rec += "|LOCATIONCOUNT=" + std::to_string(pl.pts.size());
                    for (std::size_t k = 0; k < pl.pts.size(); ++k)
                    {
                        const auto [px, py] = libPtToAltDxp(pl.pts[k].first, pl.pts[k].second);
                        const std::string idxStr = std::to_string(k + 1);
                        AppendSchCoord(rec, "X" + idxStr, px);
                        AppendSchCoord(rec, "Y" + idxStr, py);
                    }
                    emitRec(std::move(rec));
                }

                // Circles (RECORD=8 Ellipse with equal radii)
                for (const auto& c : def.circles)
                {
                    if (c.unit != 0 && c.unit != unit) continue;
                    if (c.style != 0 && c.style != bodyStyle) continue;
                    const auto [cx, cy] = libPtToAltDxp(c.cx, c.cy);
                    const double radDxp = c.r / kMmPerDxpUnit;
                    std::string  rec    = "|RECORD=8|OWNERINDEX=" + std::to_string(compIdx) +
                                  "|ISNOTACCESIBLE=T|OWNERPARTID=" + std::to_string(unit) +
                                  "|OWNERPARTDISPLAYMODE=0|COLOR=128|LINEWIDTH=" +
                                  std::to_string(StrokeMmToAltiumSchWidth(c.stroke_w)) +
                                  "|ISSOLID=" + (c.filled ? "T" : "F") + "|AREACOLOR=11599871";
                    AppendSchCoord(rec, "LOCATION.X", cx);
                    AppendSchCoord(rec, "LOCATION.Y", cy);
                    AppendSchCoord(rec, "RADIUS", radDxp);
                    AppendSchCoord(rec, "SECONDARYRADIUS", radDxp);
                    emitRec(std::move(rec));
                }

                // Arcs (RECORD=12)
                for (const auto& a : def.arcs)
                {
                    if (a.unit != 0 && a.unit != unit) continue;
                    if (a.style != 0 && a.style != bodyStyle) continue;
                    const auto [ax, ay] = libPtToAltDxp(a.sx, a.sy);
                    const auto [mx, my] = libPtToAltDxp(a.mx, a.my);
                    const auto [bx, by] = libPtToAltDxp(a.ex, a.ey);
                    const auto arc      = SolveAltiumArcFromThreePointsYUp(ax, ay, mx, my, bx, by);
                    if (!arc.valid) continue;
                    std::string rec = "|RECORD=12|OWNERINDEX=" + std::to_string(compIdx) +
                                      "|ISNOTACCESIBLE=T|OWNERPARTID=" + std::to_string(unit) +
                                      "|OWNERPARTDISPLAYMODE=0|COLOR=128|LINEWIDTH=" +
                                      std::to_string(StrokeMmToAltiumSchWidth(a.stroke_w));
                    AppendSchCoord(rec, "LOCATION.X", arc.cx);
                    AppendSchCoord(rec, "LOCATION.Y", arc.cy);
                    AppendSchCoord(rec, "RADIUS", arc.radius);
                    rec += "|STARTANGLE=" + FmtNum(arc.start_deg_ccw, 2);
                    rec += "|ENDANGLE=" + FmtNum(arc.end_deg_ccw, 2);
                    emitRec(std::move(rec));
                }

                // Pins (RECORD=2) — Two-point invariant transform: tip & bodyEnd transformed directly!
                for (const auto& pin : def.pins)
                {
                    if (pin.unit != 0 && pin.unit != unit) continue;
                    if (pin.style != 0 && pin.style != bodyStyle) continue;
                    const double pRad   = pin.angle * kDegToRad;
                    const double bodyLx = pin.x + pin.length * std::cos(pRad);
                    const double bodyLy = pin.y + pin.length * std::sin(pRad);

                    const auto [tipX, tipY]   = libPtToAltDxp(pin.x, pin.y);
                    const auto [bodyX, bodyY] = libPtToAltDxp(bodyLx, bodyLy);

                    // Outward vector from body to connection tip in Altium Y-up space
                    const double vx = tipX - bodyX;
                    const double vy = tipY - bodyY;
                    int          altDir = 0;  // 0=Right, 1=Up, 2=Left, 3=Down
                    if (std::abs(vx) >= std::abs(vy))
                    {
                        altDir = (vx >= 0.0) ? 0 : 2;
                    }
                    else
                    {
                        altDir = (vy >= 0.0) ? 1 : 3;
                    }

                    const bool showName = !def.hide_pin_names && !pin.name.empty() && pin.name != "~";
                    const bool showDes  = !def.hide_pin_nums && !pin.number.empty();
                    int        conglom  = (altDir & 0x03);
                    if (pin.hidden) conglom |= 0x04;
                    if (showName) conglom |= 0x08;
                    if (showDes) conglom |= 0x10;

                    const int elec = MapKiCadPinElectricalToAltium(pin.electrical);

                    std::string rec = "|RECORD=2|OWNERINDEX=" + std::to_string(compIdx) +
                                      "|OWNERPARTID=" + std::to_string(unit) +
                                      "|OWNERPARTDISPLAYMODE=0" +
                                      "|FORMALTYPE=1|ELECTRICAL=" + std::to_string(elec) +
                                      "|PINCONGLOMERATE=" + std::to_string(conglom);
                    if (pin.shape == "inverted" || pin.shape == "inverted_clock")
                    {
                        rec += "|SYMBOL_OUTEREDGE=1";
                    }
                    if (pin.shape == "clock" || pin.shape == "inverted_clock")
                    {
                        rec += "|SYMBOL_INNEREDGE=3";
                    }
                    AppendSchCoord(rec, "PINLENGTH", pin.length / kMmPerDxpUnit);
                    AppendSchCoord(rec, "LOCATION.X", bodyX);
                    AppendSchCoord(rec, "LOCATION.Y", bodyY);
                    AppendSchProp(rec, "NAME", pin.name == "~" ? std::string() : pin.name);
                    AppendSchProp(rec, "DESIGNATOR", pin.number);
                    emitRec(std::move(rec));
                    ++aStats.schematic_pins;
                }
            }

            // Emit Designator (RECORD=34) & Parameters (RECORD=41)
            for (const auto& prop : props)
            {
                if (prop.name == "Reference")
                {
                    std::string r = "|RECORD=34|OWNERINDEX=" + std::to_string(compIdx) +
                                    "|OWNERPARTID=-1|COLOR=8388608|FONTID=1|NAME=Designator";
                    if (prop.hidden) r += "|ISHIDDEN=T";
                    AppendSchCoord(r, "LOCATION.X", toDxpX(prop.has_at ? prop.x : sx));
                    AppendSchCoord(r, "LOCATION.Y", toDxpY(prop.has_at ? prop.y : (sy - 3.0)));
                    r += "|ORIENTATION=" + std::to_string(MapAltiumOrientationFromDeg(prop.angle));
                    AppendSchProp(r, "TEXT", prop.value);
                    emitRec(std::move(r));
                }
                else if (prop.name == "Value")
                {
                    std::string r = "|RECORD=41|OWNERINDEX=" + std::to_string(compIdx) +
                                    "|OWNERPARTID=-1|COLOR=8388608|FONTID=1|NAME=Comment";
                    if (prop.hidden) r += "|ISHIDDEN=T";
                    AppendSchCoord(r, "LOCATION.X", toDxpX(prop.has_at ? prop.x : sx));
                    AppendSchCoord(r, "LOCATION.Y", toDxpY(prop.has_at ? prop.y : (sy + 3.0)));
                    r += "|ORIENTATION=" + std::to_string(MapAltiumOrientationFromDeg(prop.angle));
                    AppendSchProp(r, "TEXT", prop.value);
                    emitRec(std::move(r));
                }
                else if (prop.name != "Footprint" && prop.name.rfind("ki_", 0) != 0 && !prop.value.empty())
                {
                    std::string r = "|RECORD=41|OWNERINDEX=" + std::to_string(compIdx) +
                                    "|OWNERPARTID=-1|COLOR=8388608|FONTID=1";
                    if (prop.hidden || prop.name == "Datasheet")
                    {
                        r += "|ISHIDDEN=T";
                    }
                    AppendSchCoord(r, "LOCATION.X", toDxpX(prop.has_at ? prop.x : sx));
                    AppendSchCoord(r, "LOCATION.Y", toDxpY(prop.has_at ? prop.y : sy));
                    AppendSchProp(r, "NAME", prop.name);
                    AppendSchProp(r, "TEXT", prop.value);
                    emitRec(std::move(r));
                }
            }

            // Emit Footprint Implementation chain (RECORD=44 -> RECORD=45 -> RECORD=46)
            const std::string fpShort = StripLibPrefix(fpVal);
            if (!fpShort.empty())
            {
                const int implListIdx = emitRec("|RECORD=44|OWNERINDEX=" + std::to_string(compIdx));
                std::string implRec   = "|RECORD=45|OWNERINDEX=" + std::to_string(implListIdx) +
                                      "|MODELTYPE=PCBLIB|DATAFILECOUNT=1|MODELDATAFILEENTITY0=" +
                                      SanitizePipeValue(fpShort) +
                                      "|MODELDATAFILEKIND0=PCBLib|ISCURRENT=T";
                AppendSchProp(implRec, "MODELNAME", fpShort);
                const int implIdx = emitRec(std::move(implRec));
                emitRec("|RECORD=46|OWNERINDEX=" + std::to_string(implIdx));
                emitRec("|RECORD=48|OWNERINDEX=" + std::to_string(implIdx));
            }
        }
    }

    if (skippedPowerFlags > 0)
    {
        aDiags.push_back({
            "info",
            "schematic",
            "PWR_FLAG_OMITTED",
            PathToUtf8(aSchPath.filename()) + ": 已忽略 " + std::to_string(skippedPowerFlags) +
                " 个 KiCad 专属 PWR_FLAG 标记（Altium Designer 无需此符号即可通过电源 ERC）。"});
    }

    // 4. Assemble final Protel Schematic ASCII 5.0 text with exact WEIGHT
    std::ostringstream oss;
    oss << "|HEADER=Protel for Windows - Schematic Capture Ascii File Version 5.0"
        << "|WEIGHT=" << records.size()
        << "|MINORVERSION=2|UNIQUEID=" << MakeAltiumUid8(PathToUtf8(aOutSchDocPath.filename()))
        << "\r\n";
    for (const auto& rec : records)
    {
        oss << rec << "\r\n";
    }

    aOutContent = oss.str();
    if (!WriteWholeFileBinary(aOutSchDocPath, aOutContent, aOutErr))
    {
        return false;
    }
    ++aStats.schematic_sheets;
    return true;
}

}  // namespace lixteen::fab::altium_detail
