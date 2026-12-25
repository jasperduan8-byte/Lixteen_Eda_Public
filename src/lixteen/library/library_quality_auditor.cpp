#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/util/fs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace lixteen::library
{

namespace
{

std::string ToLower(std::string_view s)
{
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string Trim(std::string_view s)
{
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

std::string Fmt2(double v)
{
    char buf[64] = {};
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    return buf;
}

bool ExtractSubExpr(std::string_view text, std::size_t startPos, std::string_view& outExpr, std::size_t& outEnd)
{
    if (startPos >= text.size() || text[startPos] != '(') return false;
    int  depth = 0;
    bool inQ   = false;
    bool esc   = false;
    for (std::size_t i = startPos; i < text.size(); ++i)
    {
        const char ch = text[i];
        if (inQ)
        {
            if (esc) esc = false;
            else if (ch == '\\') esc = true;
            else if (ch == '"') inQ = false;
            continue;
        }
        if (ch == '"') inQ = true;
        else if (ch == '(') ++depth;
        else if (ch == ')')
        {
            --depth;
            if (depth == 0)
            {
                outExpr = text.substr(startPos, i - startPos + 1);
                outEnd  = i + 1;
                return true;
            }
        }
    }
    return false;
}

std::string ExtractQuotedAfter(std::string_view expr, std::string_view key)
{
    const std::size_t p = expr.find(key);
    if (p == std::string_view::npos) return {};
    const std::size_t q1 = expr.find('"', p + key.size());
    if (q1 == std::string_view::npos) return {};
    std::string out;
    bool esc = false;
    for (std::size_t i = q1 + 1; i < expr.size(); ++i)
    {
        const char ch = expr[i];
        if (esc) { out.push_back(ch); esc = false; continue; }
        if (ch == '\\') { esc = true; continue; }
        if (ch == '"') break;
        out.push_back(ch);
    }
    return out;
}

bool ParseNumsAfter(std::string_view expr, std::string_view key, double& a, double& b, double* c = nullptr)
{
    const std::size_t p = expr.find(key);
    if (p == std::string_view::npos) return false;
    std::istringstream iss{std::string(expr.substr(p + key.size()))};
    if (!(iss >> a >> b)) return false;
    if (c)
    {
        double tmp = 0.0;
        if (iss >> tmp) *c = tmp;
    }
    return true;
}

struct ParsedSymPin
{
    std::string number;
    std::string name;
    std::string electrical_type;
    int         unit = 1;
    double      x_mm = 0.0;
    double      y_mm = 0.0;
};

struct ParsedModPad
{
    std::string number;
    bool        is_npth  = false;
    bool        is_tht   = false;
    bool        has_f_cu = true;
    bool        has_b_cu = false;
    double      x_mm     = 0.0;
    double      y_mm     = 0.0;
    double      w_mm     = 0.0;
    double      h_mm     = 0.0;
    double      drill_mm = 0.0;
};

struct SilkSeg
{
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
};

std::pair<int, int> ParseSubUnitAndStyleNumber(std::string_view subName)
{
    const std::size_t u2 = subName.rfind('_');
    if (u2 == std::string_view::npos || u2 == 0) return {0, 0};
    const std::size_t u1 = subName.rfind('_', u2 - 1);
    if (u1 == std::string_view::npos || u2 <= u1 + 1 || u2 + 1 >= subName.size()) return {0, 0};
    const std::string_view uStr = subName.substr(u1 + 1, u2 - u1 - 1);
    const std::string_view sStr = subName.substr(u2 + 1);
    auto allDig = [](std::string_view sv) {
        if (sv.empty() || sv.size() > 2) return false;
        for (unsigned char c : sv) if (!std::isdigit(c)) return false;
        return true;
    };
    if (!allDig(uStr) || !allDig(sStr)) return {0, 0};
    const int u = std::atoi(std::string(uStr).c_str());
    const int s = std::atoi(std::string(sStr).c_str());
    if (u >= 0 && u <= 64 && s >= 0 && s <= 2) return {u, s};
    return {0, 0};
}

std::vector<ParsedSymPin> ParseSymbolPins(std::string_view symExpr, std::string& outRefPrefix)
{
    std::vector<ParsedSymPin> pins;
    outRefPrefix = ExtractQuotedAfter(symExpr, "(property \"Reference\" ");

    auto collectPinsInBlock = [&](std::string_view blk, int unitNum) {
        std::size_t pos = 0;
        while ((pos = blk.find("(pin ", pos)) != std::string_view::npos)
        {
            std::string_view pinBlk;
            std::size_t      endP = 0;
            if (!ExtractSubExpr(blk, pos, pinBlk, endP)) { pos += 5; continue; }
            pos = endP;

            ParsedSymPin p;
            p.unit = std::max(1, unitNum);
            // `(pin <elec_type> <graphic_style> (at x y angle) ...)`
            {
                std::istringstream iss{std::string(pinBlk.substr(5))};
                iss >> p.electrical_type;
            }
            (void)ParseNumsAfter(pinBlk, "(at ", p.x_mm, p.y_mm);
            p.name   = ExtractQuotedAfter(pinBlk, "(name ");
            p.number = Trim(ExtractQuotedAfter(pinBlk, "(number "));
            pins.push_back(std::move(p));
        }
    };

    // Walk nested sub-unit blocks AFTER outer `(symbol "<Name>"` header so outer symbol itself isn't matched!
    bool foundSub = false;
    std::size_t sp = 0;
    if (const std::size_t outerSym = symExpr.find("(symbol \""); outerSym != std::string_view::npos)
    {
        const std::size_t closeQ = symExpr.find('"', outerSym + 9);
        sp = (closeQ != std::string_view::npos) ? (closeQ + 1) : (outerSym + 9);
    }
    while ((sp = symExpr.find("(symbol \"", sp)) != std::string_view::npos)
    {
        std::string_view subBlk;
        std::size_t      endS = 0;
        if (!ExtractSubExpr(symExpr, sp, subBlk, endS)) { sp += 9; continue; }
        sp = endS;
        const std::string subNm = ExtractQuotedAfter(subBlk, "(symbol ");
        const auto [u, st] = ParseSubUnitAndStyleNumber(subNm);
        foundSub = true;
        if (st >= 2) continue;  // skip De Morgan alternate style (_2) to avoid duplicate logical pins
        collectPinsInBlock(subBlk, std::max(1, u));
    }
    if (!foundSub)
    {
        collectPinsInBlock(symExpr, 1);
    }
    return pins;
}

struct ModModelTransform
{
    bool   found = false;
    double off_x = 0.0, off_y = 0.0, off_z = 0.0;
    double scl_x = 1.0, scl_y = 1.0, scl_z = 1.0;
    double rot_x = 0.0, rot_y = 0.0, rot_z = 0.0;
};

void ParseFootprintMod(std::string_view           modText,
                       std::vector<ParsedModPad>& outPads,
                       std::vector<SilkSeg>&      outSilk,
                       bool&                      outHasAsymmetricSilkMarker,
                       ModModelTransform&         outModelTx)
{
    outPads.clear();
    outSilk.clear();
    outHasAsymmetricSilkMarker = false;
    outModelTx = ModModelTransform{};

    // 1. Pads
    std::size_t pos = 0;
    while ((pos = modText.find("(pad ", pos)) != std::string_view::npos)
    {
        std::string_view padBlk;
        std::size_t      endP = 0;
        if (!ExtractSubExpr(modText, pos, padBlk, endP)) { pos += 5; continue; }
        pos = endP;

        ParsedModPad p;
        p.number  = Trim(ExtractQuotedAfter(padBlk, "(pad "));
        p.is_npth = (padBlk.find(" np_thru_hole ") != std::string_view::npos);
        p.is_tht  = (padBlk.find(" thru_hole ") != std::string_view::npos) || p.is_npth;
        if (const std::size_t lp = padBlk.find("(layers "); lp != std::string_view::npos)
        {
            std::string_view layBlk;
            std::size_t      endL = 0;
            if (ExtractSubExpr(padBlk, lp, layBlk, endL))
            {
                const bool hasStar = (layBlk.find("*.Cu") != std::string_view::npos);
                p.has_f_cu = p.is_tht || hasStar || (layBlk.find("F.Cu") != std::string_view::npos);
                p.has_b_cu = p.is_tht || hasStar || (layBlk.find("B.Cu") != std::string_view::npos);
            }
        }
        else if (p.is_tht)
        {
            p.has_f_cu = true;
            p.has_b_cu = true;
        }
        double rotDeg = 0.0;
        (void)ParseNumsAfter(padBlk, "(at ", p.x_mm, p.y_mm, &rotDeg);
        (void)ParseNumsAfter(padBlk, "(size ", p.w_mm, p.h_mm);
        // Normalize effective axis-aligned bounding size when rotated 90/270 deg
        const double rMod = std::fmod(std::abs(rotDeg), 180.0);
        if (std::abs(rMod - 90.0) < 15.0) std::swap(p.w_mm, p.h_mm);

        if (const std::size_t dp = padBlk.find("(drill "); dp != std::string_view::npos)
        {
            std::istringstream diss{std::string(padBlk.substr(dp + 7))};
            std::string tok;
            if (diss >> tok)
            {
                if (tok == "oval") diss >> p.drill_mm;
                else p.drill_mm = std::atof(tok.c_str());
            }
        }
        outPads.push_back(std::move(p));
    }

    // 2. Silkscreen lines / circles / arcs / polys for overlap + polarity asymmetry check
    auto scanSilkExpr = [&](std::string_view tag) {
        std::size_t p = 0;
        while ((p = modText.find(tag, p)) != std::string_view::npos)
        {
            std::string_view blk;
            std::size_t      endB = 0;
            if (!ExtractSubExpr(modText, p, blk, endB)) { p += tag.size(); continue; }
            p = endB;
            if (blk.find("F.SilkS") == std::string_view::npos &&
                blk.find("B.SilkS") == std::string_view::npos)
            {
                continue;
            }
            if (tag == "(fp_line ")
            {
                SilkSeg s;
                if (ParseNumsAfter(blk, "(start ", s.x0, s.y0) &&
                    ParseNumsAfter(blk, "(end ", s.x1, s.y1))
                {
                    outSilk.push_back(s);
                }
            }
            else if (tag == "(fp_circle " || tag == "(fp_arc " || tag == "(fp_poly ")
            {
                // Non-rect silkscreen graphic (Pin-1 dot, diode triangle/chevron, cathode arc)
                outHasAsymmetricSilkMarker = true;
            }
        }
    };
    scanSilkExpr("(fp_line ");
    scanSilkExpr("(fp_circle ");
    scanSilkExpr("(fp_arc ");
    scanSilkExpr("(fp_poly ");

    // 3. 3D Model transform
    if (const std::size_t mp = modText.find("(model "); mp != std::string_view::npos)
    {
        std::string_view mblk;
        std::size_t      endM = 0;
        if (ExtractSubExpr(modText, mp, mblk, endM))
        {
            outModelTx.found = true;
            if (const std::size_t op = mblk.find("(offset "); op != std::string_view::npos)
            {
                std::string_view ob; std::size_t oe = 0;
                if (ExtractSubExpr(mblk, op, ob, oe))
                    (void)ParseNumsAfter(ob, "(xyz ", outModelTx.off_x, outModelTx.off_y, &outModelTx.off_z);
            }
            if (const std::size_t sp = mblk.find("(scale "); sp != std::string_view::npos)
            {
                std::string_view sb; std::size_t se = 0;
                if (ExtractSubExpr(mblk, sp, sb, se))
                    (void)ParseNumsAfter(sb, "(xyz ", outModelTx.scl_x, outModelTx.scl_y, &outModelTx.scl_z);
            }
            if (const std::size_t rp = mblk.find("(rotate "); rp != std::string_view::npos)
            {
                std::string_view rb; std::size_t re = 0;
                if (ExtractSubExpr(mblk, rp, rb, re))
                    (void)ParseNumsAfter(rb, "(xyz ", outModelTx.rot_x, outModelTx.rot_y, &outModelTx.rot_z);
            }
        }
    }
}

void ExtractNominalPinAndPitchFromName(std::string_view name, int& outNominalPins, double& outNominalPitchMm)
{
    outNominalPins    = 0;
    outNominalPitchMm = 0.0;
    const std::string low = ToLower(name);

    // Match patterns like "bga-256", "lqfp-48", "qfn-32", "soic-8", "tssop-20", "fbga-200", "90ds" / "90p"
    static const char* kPrefixes[] = {
        "bga-", "fbga-", "wlcsp-", "lqfp-", "tqfp-", "qfp-", "qfn-", "dfn-", "soic-", "sop-", "tssop-", "msop-"
    };
    for (const char* pfx : kPrefixes)
    {
        const std::size_t hit = low.find(pfx);
        if (hit != std::string::npos)
        {
            const std::size_t numStart = hit + std::strlen(pfx);
            int val = 0;
            std::size_t i = numStart;
            while (i < low.size() && std::isdigit(static_cast<unsigned char>(low[i])) && val <= 100000)
            {
                val = val * 10 + (low[i] - '0');
                ++i;
            }
            if (val >= 2 && val <= 4096)
            {
                outNominalPins = val;
                break;
            }
        }
    }

    // Match pitch tokens like "_p0.8", "_p0.5", "_p0.4", "p1.27", "-0.4v"
    for (std::size_t i = 0; i + 2 < low.size(); ++i)
    {
        if (low[i] == 'p' && (i == 0 || low[i - 1] == '_' || low[i - 1] == '-' || low[i - 1] == ' ') &&
            std::isdigit(static_cast<unsigned char>(low[i + 1])))
        {
            char* endPtr = nullptr;
            const double pv = std::strtod(low.c_str() + i + 1, &endPtr);
            if (endPtr > low.c_str() + i + 1 && pv >= 0.15 && pv <= 10.0)
            {
                outNominalPitchMm = pv;
                break;
            }
        }
    }
}

bool SegmentIntersectsRect(const SilkSeg& s, double rx0, double ry0, double rx1, double ry1)
{
    // Quick bbox reject + midpoint/endpoint check (strictly inside copper with 0.02mm margin)
    const double sx0 = std::min(s.x0, s.x1), sx1 = std::max(s.x0, s.x1);
    const double sy0 = std::min(s.y0, s.y1), sy1 = std::max(s.y0, s.y1);
    if (sx1 < rx0 || sx0 > rx1 || sy1 < ry0 || sy0 > ry1) return false;
    for (int k = 0; k <= 4; ++k)
    {
        const double t = static_cast<double>(k) / 4.0;
        const double x = s.x0 + (s.x1 - s.x0) * t;
        const double y = s.y0 + (s.y1 - s.y0) * t;
        if (x > rx0 + 0.02 && x < rx1 - 0.02 && y > ry0 + 0.02 && y < ry1 - 0.02) return true;
    }
    return false;
}

}  // namespace

bool Measure3dModelBoundsMm(const std::filesystem::path& model_path,
                            double&                      out_min_x_mm,
                            double&                      out_max_x_mm,
                            double&                      out_min_y_mm,
                            double&                      out_max_y_mm,
                            double&                      out_min_z_mm,
                            double&                      out_max_z_mm)
{
    std::error_code ec;
    if (model_path.empty() || !std::filesystem::exists(model_path, ec) ||
        !std::filesystem::is_regular_file(model_path, ec))
    {
        return false;
    }
    const auto fsz = std::filesystem::file_size(model_path, ec);
    if (ec || fsz > 64ULL * 1024ULL * 1024ULL)
    {
        return false;
    }

    const std::string ext = ToLower(lixteen::util::PathToUtf8(model_path.extension()));
    std::ifstream ifs(model_path, std::ios::binary);
    if (!ifs.is_open()) return false;

    bool   hasAny = false;
    double minX = 0, maxX = 0, minY = 0, maxY = 0, minZ = 0, maxZ = 0;
    auto pushPt = [&](double x, double y, double z) {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return;
        if (std::abs(x) > 5000.0 || std::abs(y) > 5000.0 || std::abs(z) > 5000.0) return;
        if (!hasAny)
        {
            hasAny = true;
            minX = maxX = x;
            minY = maxY = y;
            minZ = maxZ = z;
        }
        else
        {
            minX = std::min(minX, x); maxX = std::max(maxX, x);
            minY = std::min(minY, y); maxY = std::max(maxY, y);
            minZ = std::min(minZ, z); maxZ = std::max(maxZ, z);
        }
    };

    if (ext == ".wrl")
    {
        // KiCad VRML2 uses 1 unit = 2.54 mm (0.1 inch)
        std::string line;
        bool inPoint = false;
        while (std::getline(ifs, line))
        {
            if (!inPoint)
            {
                const std::size_t pp = line.find("point");
                if (pp != std::string::npos && line.find('[', pp) != std::string::npos)
                {
                    inPoint = true;
                    line = line.substr(line.find('[', pp) + 1);
                }
                else
                {
                    continue;
                }
            }
            if (inPoint)
            {
                const std::size_t closePos = line.find(']');
                std::string chunk = (closePos != std::string::npos) ? line.substr(0, closePos) : line;
                std::replace(chunk.begin(), chunk.end(), ',', ' ');
                std::istringstream ls(chunk);
                double x = 0, y = 0, z = 0;
                while (ls >> x >> y >> z)
                {
                    pushPt(x * 2.54, y * 2.54, z * 2.54);
                }
                if (closePos != std::string::npos) inPoint = false;
            }
        }
    }
    else if (ext == ".step" || ext == ".stp")
    {
        // STEP AP214/AP242: detect length unit scale (mm default, unprefixed metre -> 1000x, inch -> 25.4x)
        // and parse multi-line CARTESIAN_POINT('label', (x, y, z)) after closing quote safely.
        const std::string stepText((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        double unitScaleMm = 1.0;
        const std::string stepUpper = [&]() {
            std::string u;
            u.reserve(std::min<std::size_t>(stepText.size(), 65536));
            const std::size_t probeLen = std::min<std::size_t>(stepText.size(), 65536);
            for (std::size_t k = 0; k < probeLen; ++k)
                u.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(stepText[k]))));
            return u;
        }();
        if (stepUpper.find("LENGTH_UNIT") != std::string::npos || stepUpper.find("SI_UNIT") != std::string::npos)
        {
            if (stepUpper.find(".MILLI.") == std::string::npos)
            {
                if (stepUpper.find("CONVERSION_BASED_UNIT") != std::string::npos &&
                    stepUpper.find("INCH") != std::string::npos)
                {
                    unitScaleMm = 25.4;
                }
                else if (stepUpper.find("SI_UNIT") != std::string::npos &&
                         stepUpper.find(".METRE.") != std::string::npos)
                {
                    unitScaleMm = 1000.0;
                }
            }
        }

        std::size_t cp = 0;
        while ((cp = stepText.find("CARTESIAN_POINT", cp)) != std::string::npos)
        {
            const std::size_t p1 = stepText.find('(', cp + 15);
            if (p1 == std::string::npos) break;
            std::size_t scanFrom = p1 + 1;
            const std::size_t q1 = stepText.find('\'', scanFrom);
            if (q1 != std::string::npos && q1 - scanFrom < 24)
            {
                const std::size_t q2 = stepText.find('\'', q1 + 1);
                if (q2 != std::string::npos) scanFrom = q2 + 1;
            }
            const std::size_t p2 = stepText.find('(', scanFrom);
            if (p2 == std::string::npos) { cp = p1 + 1; continue; }
            const std::size_t p3 = stepText.find(')', p2 + 1);
            if (p3 == std::string::npos) break;
            std::string coords = stepText.substr(p2 + 1, p3 - p2 - 1);
            std::replace(coords.begin(), coords.end(), ',', ' ');
            std::istringstream ls(coords);
            double x = 0, y = 0, z = 0;
            if (ls >> x >> y >> z) pushPt(x * unitScaleMm, y * unitScaleMm, z * unitScaleMm);
            cp = p3 + 1;
        }
    }

    if (!hasAny) return false;
    out_min_x_mm = minX; out_max_x_mm = maxX;
    out_min_y_mm = minY; out_max_y_mm = maxY;
    out_min_z_mm = minZ; out_max_z_mm = maxZ;
    return true;
}

LibraryAuditReport AuditLibraryItemLrc(std::string_view             symbol_sexpr,
                                       std::string_view             footprint_mod_text,
                                       std::string_view             footprint_name_hint,
                                       std::string_view             category_hint,
                                       const std::filesystem::path& model_3d_path,
                                       std::string_view             source_kind_hint)
{
    LibraryAuditReport rep;

    auto addIssue = [&](const char* code, LrcSeverity sev, const std::string& msg, const std::string& detail = {}) {
        rep.issues.push_back({code, sev, msg, detail});
        if (sev == LrcSeverity::Error) ++rep.error_count;
        else if (sev == LrcSeverity::Warning) ++rep.warning_count;
    };

    std::string refPfx;
    std::vector<ParsedSymPin> symPins;
    if (!symbol_sexpr.empty())
    {
        symPins = ParseSymbolPins(symbol_sexpr, refPfx);
        rep.symbol_pin_count = static_cast<int>(symPins.size());
    }

    std::vector<ParsedModPad> modPads;
    std::vector<SilkSeg>      silkSegs;
    bool                      hasAsymSilk = false;
    ModModelTransform         modelTx;
    std::string               fpName = std::string(footprint_name_hint);
    if (!footprint_mod_text.empty())
    {
        if (fpName.empty()) fpName = ExtractQuotedAfter(footprint_mod_text, "(footprint ");
        ParseFootprintMod(footprint_mod_text, modPads, silkSegs, hasAsymSilk, modelTx);
    }

    // Separate copper pads vs NPTH holes
    std::vector<ParsedModPad> copperPads;
    std::map<std::string, ParsedModPad> padByNum;
    for (const auto& pad : modPads)
    {
        if (pad.is_npth || pad.number.empty())
        {
            ++rep.dimensions.npth_hole_count;
            continue;
        }
        copperPads.push_back(pad);
        if (padByNum.find(pad.number) == padByNum.end())
        {
            padByNum[pad.number] = pad;
        }
    }
    rep.footprint_pad_count        = static_cast<int>(padByNum.size());
    rep.dimensions.copper_pad_count = static_cast<int>(copperPads.size());

    // === Rule 2: Symbol Pin Integrity (Empty / Duplicate / Overlapping) & Rule 6: Electrical Grid ===
    if (!symPins.empty())
    {
        int emptyCnt = 0;
        int offGridCnt = 0;
        std::map<std::string, int> numCounts;
        std::set<std::string> dupNums;
        std::map<std::tuple<int, int, int>, std::string> coordMap;
        int overlapCnt = 0;

        for (const auto& sp : symPins)
        {
            if (sp.number.empty())
            {
                ++emptyCnt;
            }
            else
            {
                if (++numCounts[sp.number] > 1) dupNums.insert(sp.number);
            }
            const int qx = static_cast<int>(std::llround(sp.x_mm * 100.0));
            const int qy = static_cast<int>(std::llround(sp.y_mm * 100.0));
            const auto key = std::make_tuple(sp.unit, qx, qy);
            if (!coordMap.emplace(key, sp.number).second) ++overlapCnt;

            // Rule 6: 50 mil (1.27 mm) grid alignment check
            const double gx = std::abs(std::remainder(sp.x_mm, 1.27));
            const double gy = std::abs(std::remainder(sp.y_mm, 1.27));
            if (gx > 0.035 || gy > 0.035) ++offGridCnt;
        }
        if (emptyCnt > 0)
        {
            addIssue("EMPTY_PIN_NUMBER", LrcSeverity::Error,
                     "符号存在 " + std::to_string(emptyCnt) + " 个空白引脚编号");
        }
        if (!dupNums.empty())
        {
            std::string joined;
            int shown = 0;
            for (const auto& n : dupNums)
            {
                if (!joined.empty()) joined += ", ";
                joined += n;
                if (++shown >= 8) { joined += "..."; break; }
            }
            addIssue("DUPLICATE_PIN_NUMBER", LrcSeverity::Error,
                     "符号存在重复引脚编号 (" + std::to_string(dupNums.size()) + " 处)", joined);
        }
        if (overlapCnt > 0)
        {
            addIssue("OVERLAPPING_PINS", LrcSeverity::Error,
                     "符号存在 " + std::to_string(overlapCnt) + " 组完全重叠引脚");
        }
        if (offGridCnt > 0)
        {
            addIssue("PIN_OFF_GRID", LrcSeverity::Warning,
                     "有 " + std::to_string(offGridCnt) + " 个引脚未对齐 50/100 mil 电气栅格");
        }
    }

    // === Rule 1: Symbol Pin <-> Footprint Pad 1:1 Mapping ===
    if (!symPins.empty() && !copperPads.empty())
    {
        std::set<std::string> usedPads;
        std::vector<std::string> missingPins;
        std::set<std::string> seenSymNums;

        for (const auto& sp : symPins)
        {
            PinPadMappingRow row;
            row.pin_number      = sp.number;
            row.pin_name        = sp.name;
            row.electrical_type = sp.electrical_type;
            row.unit            = sp.unit;
            row.has_symbol      = true;

            const bool isDup = !sp.number.empty() && !seenSymNums.insert(sp.number).second;
            auto it = padByNum.find(sp.number);
            if (it != padByNum.end())
            {
                row.has_pad      = true;
                row.pad_x_mm     = it->second.x_mm;
                row.pad_y_mm     = it->second.y_mm;
                row.pad_w_mm     = it->second.w_mm;
                row.pad_h_mm     = it->second.h_mm;
                row.pad_drill_mm = it->second.drill_mm;
                row.status       = isDup ? "duplicate_pin" : "ok";
                usedPads.insert(sp.number);
                if (!isDup) ++rep.matched_pin_count;
            }
            else
            {
                row.has_pad = false;
                row.status  = "missing_pad";
                if (!sp.number.empty()) missingPins.push_back(sp.number);
            }
            rep.pin_pad_table.push_back(std::move(row));
        }

        std::vector<std::string> orphanPads;
        for (const auto& [pnum, pad] : padByNum)
        {
            if (usedPads.count(pnum) == 0)
            {
                orphanPads.push_back(pnum);
                PinPadMappingRow row;
                row.pin_number   = pnum;
                row.has_symbol   = false;
                row.has_pad      = true;
                row.pad_x_mm     = pad.x_mm;
                row.pad_y_mm     = pad.y_mm;
                row.pad_w_mm     = pad.w_mm;
                row.pad_h_mm     = pad.h_mm;
                row.pad_drill_mm = pad.drill_mm;
                row.status       = "orphan_pad";
                rep.pin_pad_table.push_back(std::move(row));
            }
        }

        if (!missingPins.empty())
        {
            std::string list;
            for (std::size_t i = 0; i < std::min<std::size_t>(missingPins.size(), 10); ++i)
            {
                if (!list.empty()) list += ", ";
                list += missingPins[i];
            }
            if (missingPins.size() > 10) list += " ...";
            addIssue("PIN_PAD_MISMATCH", LrcSeverity::Error,
                     "符号有 " + std::to_string(missingPins.size()) + " 个引脚在封装中找不到对应焊盘",
                     "缺失焊盘号: " + list);
        }
        if (!orphanPads.empty())
        {
            std::string list;
            for (std::size_t i = 0; i < std::min<std::size_t>(orphanPads.size(), 10); ++i)
            {
                if (!list.empty()) list += ", ";
                list += orphanPads[i];
            }
            if (orphanPads.size() > 10) list += " ...";
            addIssue("ORPHAN_COPPER_PAD", LrcSeverity::Warning,
                     "封装存在 " + std::to_string(orphanPads.size()) + " 个未映射到符号的铜皮焊盘",
                     "未映射焊盘: " + list);
        }
    }
    else if (symPins.empty() && !copperPads.empty())
    {
        for (const auto& [pnum, pad] : padByNum)
        {
            PinPadMappingRow row;
            row.pin_number   = pnum;
            row.has_symbol   = false;
            row.has_pad      = true;
            row.pad_x_mm     = pad.x_mm;
            row.pad_y_mm     = pad.y_mm;
            row.pad_w_mm     = pad.w_mm;
            row.pad_h_mm     = pad.h_mm;
            row.pad_drill_mm = pad.drill_mm;
            row.status       = "ok";
            rep.pin_pad_table.push_back(std::move(row));
        }
    }

    // === Rule 3: Footprint Physical DFM, Auto Dimensions, & Name-vs-Geometry Consistency ===
    double padMinX = 1e9, padMaxX = -1e9, padMinY = 1e9, padMaxY = -1e9;
    if (!copperPads.empty())
    {
        rep.dimensions.valid = true;
        std::vector<double> widths, heights, drills, nnDists;
        for (const auto& p : copperPads)
        {
            padMinX = std::min(padMinX, p.x_mm - p.w_mm * 0.5);
            padMaxX = std::max(padMaxX, p.x_mm + p.w_mm * 0.5);
            padMinY = std::min(padMinY, p.y_mm - p.h_mm * 0.5);
            padMaxY = std::max(padMaxY, p.y_mm + p.h_mm * 0.5);
            widths.push_back(p.w_mm);
            heights.push_back(p.h_mm);
            if (p.drill_mm > 0.01) drills.push_back(p.drill_mm);
        }
        rep.dimensions.span_x_mm = std::round((padMaxX - padMinX) * 100.0) / 100.0;
        rep.dimensions.span_y_mm = std::round((padMaxY - padMinY) * 100.0) / 100.0;
        std::sort(widths.begin(), widths.end());
        std::sort(heights.begin(), heights.end());
        rep.dimensions.typical_pad_w_mm = std::round(widths[widths.size() / 2] * 1000.0) / 1000.0;
        rep.dimensions.typical_pad_h_mm = std::round(heights[heights.size() / 2] * 1000.0) / 1000.0;
        if (!drills.empty())
        {
            std::sort(drills.begin(), drills.end());
            rep.dimensions.typical_drill_mm = std::round(drills[drills.size() / 2] * 1000.0) / 1000.0;
        }

        // Minimum pad-to-pad clearance (on overlapping copper layers) + median nearest-neighbor pitch
        // Spatial X-sorted sweep caps large arrays cleanly instead of unbounded O(N^2) scanning.
        double minGap = 1e9;
        std::string gapPair;
        std::set<std::string> shortedPadNums;
        std::vector<std::size_t> order(copperPads.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return copperPads[a].x_mm < copperPads[b].x_mm;
        });

        double maxPadSpan = 0.0;
        for (const auto& cp : copperPads) maxPadSpan = std::max({maxPadSpan, cp.w_mm, cp.h_mm});
        const double xSweepLimit = maxPadSpan + 10.0;
        const std::size_t n = order.size();
        for (std::size_t ii = 0; ii < n; ++ii)
        {
            const auto&       pa = copperPads[order[ii]];
            double            bestDist = 1e9;
            const std::size_t maxStep  = (n > 256) ? std::min<std::size_t>(n, ii + 128) : n;
            const std::size_t minBack  = (n > 256 && ii > 128) ? (ii - 128) : 0;
            for (std::size_t jj = minBack; jj < maxStep; ++jj)
            {
                if (ii == jj) continue;
                const auto& pb = copperPads[order[jj]];
                const double dx = std::abs(pa.x_mm - pb.x_mm);
                if (n > 256 && dx > xSweepLimit)
                {
                    if (jj > ii) break;
                    continue;
                }
                const double dy = std::abs(pa.y_mm - pb.y_mm);
                const double centerD = std::hypot(dx, dy);
                if (centerD > 0.05 && centerD < bestDist) bestDist = centerD;

                const bool shareCopperLayer = (pa.has_f_cu && pb.has_f_cu) || (pa.has_b_cu && pb.has_b_cu);
                if (jj > ii && shareCopperLayer && pa.number != pb.number)
                {
                    const double gx = dx - 0.5 * (pa.w_mm + pb.w_mm);
                    const double gy = dy - 0.5 * (pa.h_mm + pb.h_mm);
                    const double gap = (gx > 0.0 && gy > 0.0) ? std::hypot(gx, gy) : std::max(gx, gy);
                    if (gap < 0.08)
                    {
                        shortedPadNums.insert(pa.number);
                        shortedPadNums.insert(pb.number);
                    }
                    if (gap < minGap)
                    {
                        minGap  = gap;
                        gapPair = pa.number + " <-> " + pb.number;
                    }
                }
            }
            if (bestDist < 1e8) nnDists.push_back(bestDist);
        }
        if (!shortedPadNums.empty())
        {
            for (auto& row : rep.pin_pad_table)
            {
                if (row.has_pad && row.status == "ok" && shortedPadNums.count(row.pin_number) != 0)
                {
                    row.status = "pad_short";
                }
            }
        }
        if (!nnDists.empty())
        {
            std::sort(nnDists.begin(), nnDists.end());
            rep.dimensions.pitch_mm = std::round(nnDists[nnDists.size() / 2] * 1000.0) / 1000.0;
        }
        if (minGap < 1e8)
        {
            rep.dimensions.min_clearance_mm = std::round(minGap * 1000.0) / 1000.0;
            if (minGap < 0.08)
            {
                addIssue("PAD_SHORT_CLEARANCE", LrcSeverity::Error,
                         "焊盘净距过小或短路 (" + Fmt2(minGap) + " mm < 0.08 mm)",
                         "冲突焊盘: " + gapPair);
            }
        }

        // Check nominal pin count & pitch encoded in footprint name vs actual measured pads
        int nominalPins = 0;
        double nominalPitch = 0.0;
        ExtractNominalPinAndPitchFromName(fpName, nominalPins, nominalPitch);
        if (nominalPins > 0)
        {
            const int actualUnique = static_cast<int>(padByNum.size());
            if (actualUnique < nominalPins || actualUnique > nominalPins + 6)
            {
                addIssue("NAME_PIN_COUNT_MISMATCH", LrcSeverity::Error,
                         "封装命名标称 " + std::to_string(nominalPins) + " 脚，实测焊盘 " +
                             std::to_string(actualUnique) + " 个",
                         fpName);
            }
        }
        if (nominalPitch > 0.0 && rep.dimensions.pitch_mm > 0.05)
        {
            const double relErr = std::abs(rep.dimensions.pitch_mm - nominalPitch) / nominalPitch;
            if (relErr > 0.15)
            {
                addIssue("NAME_PITCH_MISMATCH", LrcSeverity::Error,
                         "封装命名标称间距 " + Fmt2(nominalPitch) + " mm，实测间距 " +
                             Fmt2(rep.dimensions.pitch_mm) + " mm",
                         fpName);
            }
        }

        // Silkscreen over SMD pads check
        int silkOverlapCnt = 0;
        for (const auto& seg : silkSegs)
        {
            for (const auto& pad : copperPads)
            {
                if (pad.is_tht) continue;
                if (SegmentIntersectsRect(seg,
                                          pad.x_mm - pad.w_mm * 0.5, pad.y_mm - pad.h_mm * 0.5,
                                          pad.x_mm + pad.w_mm * 0.5, pad.y_mm + pad.h_mm * 0.5))
                {
                    ++silkOverlapCnt;
                    break;
                }
            }
        }
        if (silkOverlapCnt > 0)
        {
            addIssue("SILK_ON_PAD", LrcSeverity::Warning,
                     "有 " + std::to_string(silkOverlapCnt) + " 段丝印线压在贴片焊盘上");
        }
    }

    // === Rule 4: Polarity Silkscreen Marking Check ===
    {
        const std::string catLow = ToLower(category_hint);
        const std::string fpLow  = ToLower(fpName);
        const bool isPolarized =
            (refPfx == "D" || refPfx == "LED" ||
             fpLow.find("sod-") != std::string::npos || fpLow.find("sod_") != std::string::npos ||
             fpLow.find("sma") != std::string::npos || fpLow.find("smb") != std::string::npos ||
             fpLow.find("smc") != std::string::npos || fpLow.find("led_") != std::string::npos ||
             fpLow.find("tantalum") != std::string::npos || fpLow.find("cp_") != std::string::npos ||
             catLow == "diode" || catLow == "led");
        if (isPolarized && !copperPads.empty())
        {
            bool asymmetricLines = false;
            if (!silkSegs.empty())
            {
                double sMinX = 1e9, sMaxX = -1e9;
                for (const auto& s : silkSegs)
                {
                    sMinX = std::min({sMinX, s.x0, s.x1});
                    sMaxX = std::max({sMaxX, s.x0, s.x1});
                }
                const double padCx = 0.5 * (padMinX + padMaxX);
                const double leftSpan  = std::abs(padCx - sMinX);
                const double rightSpan = std::abs(sMaxX - padCx);
                if (std::abs(leftSpan - rightSpan) > 0.18) asymmetricLines = true;
            }
            if (!hasAsymSilk && !asymmetricLines)
            {
                addIssue("MISSING_POLARITY_SILKSCREEN", LrcSeverity::Warning,
                         "极性器件封装缺少清晰的非对称极性丝印标识",
                         "建议在阴极/正极侧补齐 U 形丝印框或极性标记");
            }
        }
    }

    // === Rule 5: 3D Model Scale, Seating & Centering Audit ===
    if (!model_3d_path.empty())
    {
        double mx0 = 0, mx1 = 0, my0 = 0, my1 = 0, mz0 = 0, mz1 = 0;
        if (Measure3dModelBoundsMm(model_3d_path, mx0, mx1, my0, my1, mz0, mz1))
        {
            // Transform scaled bounding box corners by modelTx rotation + offset
            constexpr double kD2R = 3.14159265358979323846 / 180.0;
            const double rx = modelTx.rot_x * kD2R, ry = modelTx.rot_y * kD2R, rz = modelTx.rot_z * kD2R;
            const double cx = std::cos(rx), sx = std::sin(rx);
            const double cy = std::cos(ry), sy = std::sin(ry);
            const double cz = std::cos(rz), sz = std::sin(rz);
            double rMinX = 1e9, rMaxX = -1e9, rMinY = 1e9, rMaxY = -1e9, rMinZ = 1e9, rMaxZ = -1e9;
            for (int ix = 0; ix < 2; ++ix)
            {
                for (int iy = 0; iy < 2; ++iy)
                {
                    for (int iz = 0; iz < 2; ++iz)
                    {
                        const double x0 = (ix ? mx1 : mx0) * modelTx.scl_x;
                        const double y0 = (iy ? my1 : my0) * modelTx.scl_y;
                        const double z0 = (iz ? mz1 : mz0) * modelTx.scl_z;
                        const double y1 = y0 * cx - z0 * sx;
                        const double z1 = y0 * sx + z0 * cx;
                        const double x2 = x0 * cy + z1 * sy;
                        const double z2 = -x0 * sy + z1 * cy;
                        const double x3 = x2 * cz - y1 * sz + modelTx.off_x;
                        const double y3 = x2 * sz + y1 * cz + modelTx.off_y;
                        const double z3 = z2 + modelTx.off_z;
                        rMinX = std::min(rMinX, x3); rMaxX = std::max(rMaxX, x3);
                        rMinY = std::min(rMinY, y3); rMaxY = std::max(rMaxY, y3);
                        rMinZ = std::min(rMinZ, z3); rMaxZ = std::max(rMaxZ, z3);
                    }
                }
            }
            const double dx = std::abs(rMaxX - rMinX);
            const double dy = std::abs(rMaxY - rMinY);
            const double dz = std::abs(rMaxZ - rMinZ);
            rep.dimensions.height_mm = std::round(dz * 100.0) / 100.0;

            if (!copperPads.empty())
            {
                const double padSpanMax = std::max(0.5, std::max(rep.dimensions.span_x_mm, rep.dimensions.span_y_mm));
                const double m3dSpanMax = std::max(dx, dy);
                if (m3dSpanMax > padSpanMax * 2.2 || m3dSpanMax < padSpanMax * 0.28)
                {
                    addIssue("MODEL_3D_SCALE", LrcSeverity::Warning,
                             "3D 模型外形 (" + Fmt2(dx) + "×" + Fmt2(dy) + " mm) 与 2D 焊盘跨距 (" +
                                 Fmt2(rep.dimensions.span_x_mm) + "×" + Fmt2(rep.dimensions.span_y_mm) + " mm) 比例异常",
                             "请检查 STEP/WRL 单位缩放或旋转对齐");
                }
                const double seatedMinZ = rMinZ;
                if (seatedMinZ > 0.35 || seatedMinZ < -0.60)
                {
                    addIssue("MODEL_3D_Z_OFFSET", LrcSeverity::Warning,
                             "3D 模型 Z 轴底部偏移异常 (" + Fmt2(seatedMinZ) + " mm)",
                             seatedMinZ > 0.35 ? "模型可能悬空" : "模型可能穿入 PCB 基板");
                }
            }
        }
    }

    rep.passed = (rep.error_count == 0);
    if (!rep.passed)
    {
        rep.recommended_verify_status = "error";
        rep.summary = "LRC 发现 " + std::to_string(rep.error_count) + " 错误 / " +
                      std::to_string(rep.warning_count) + " 警告";
    }
    else if (rep.warning_count > 0)
    {
        rep.recommended_verify_status = "unverified";
        rep.summary = "LRC 通过（含 " + std::to_string(rep.warning_count) + " 项提醒，待核查）";
    }
    else if (source_kind_hint == "builtin")
    {
        rep.recommended_verify_status = "verified";
        rep.summary = "LRC 全部 6 项规则通过";
    }
    else
    {
        rep.recommended_verify_status = "unverified";
        rep.summary = "LRC 通过（待人工签核）";
    }
    return rep;
}

LibraryAuditReport AuditLibraryFilesLrc(const std::filesystem::path& sym_lib_path,
                                        std::string_view             symbol_name,
                                        const std::filesystem::path& mod_file_path,
                                        std::string_view             category_hint,
                                        const std::filesystem::path& model_3d_path,
                                        std::string_view             source_kind_hint)
{
    std::string symEntry;
    std::string modText;
    std::error_code ec;

    if (!sym_lib_path.empty() && !symbol_name.empty() && std::filesystem::is_regular_file(sym_lib_path, ec))
    {
        const auto ssz = std::filesystem::file_size(sym_lib_path, ec);
        if (!ec && ssz <= 64ULL * 1024ULL * 1024ULL)
        {
            std::ifstream ifs(sym_lib_path, std::ios::binary);
            if (ifs.is_open())
            {
                const std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                const std::string needle = "(symbol \"" + std::string(symbol_name) + "\"";
                const std::size_t hit    = content.find(needle);
                if (hit != std::string::npos)
                {
                    std::string_view blk;
                    std::size_t      endP = 0;
                    if (ExtractSubExpr(content, hit, blk, endP)) symEntry.assign(blk.data(), blk.size());
                }
            }
        }
    }
    if (!mod_file_path.empty() && std::filesystem::is_regular_file(mod_file_path, ec))
    {
        const auto msz = std::filesystem::file_size(mod_file_path, ec);
        if (!ec && msz <= 64ULL * 1024ULL * 1024ULL)
        {
            std::ifstream ifs(mod_file_path, std::ios::binary);
            if (ifs.is_open()) modText.assign((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        }
    }

    const std::string fpHint = mod_file_path.empty() ? std::string() : lixteen::util::PathToUtf8(mod_file_path.stem());
    return AuditLibraryItemLrc(symEntry, modText, fpHint, category_hint, model_3d_path, source_kind_hint);
}

Model3dBoundsMm Measure3dModelBoundsMm(const std::filesystem::path& model_path)
{
    Model3dBoundsMm out;
    if (Measure3dModelBoundsMm(model_path, out.min_x_mm, out.max_x_mm,
                               out.min_y_mm, out.max_y_mm, out.min_z_mm, out.max_z_mm))
    {
        out.valid     = true;
        out.size_x_mm = std::abs(out.max_x_mm - out.min_x_mm);
        out.size_y_mm = std::abs(out.max_y_mm - out.min_y_mm);
        out.size_z_mm = std::abs(out.max_z_mm - out.min_z_mm);
    }
    return out;
}

bool RepartitionSymbolInKiCadLib(const std::filesystem::path& sym_lib_path,
                                 std::string_view             symbol_name,
                                 int                          target_units,
                                 std::string*                 out_err)
{
    if (out_err) out_err->clear();
    target_units = std::clamp(target_units, 1, 6);
    std::error_code ec;
    if (sym_lib_path.empty() || !std::filesystem::is_regular_file(sym_lib_path, ec))
    {
        if (out_err) *out_err = "符号库文件不存在";
        return false;
    }
    const auto symSz = std::filesystem::file_size(sym_lib_path, ec);
    if (ec || symSz > 64ULL * 1024ULL * 1024ULL)
    {
        if (out_err) *out_err = "符号库文件体积过大或无法读取";
        return false;
    }

    std::ifstream ifs(sym_lib_path, std::ios::binary);
    if (!ifs.is_open())
    {
        if (out_err) *out_err = "无法读取符号库文件";
        return false;
    }
    const std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    ifs.close();

    const std::string needle = "(symbol \"" + std::string(symbol_name) + "\"";
    const std::size_t hit    = content.find(needle);
    if (hit == std::string::npos)
    {
        if (out_err) *out_err = "未在符号库中找到指定符号: " + std::string(symbol_name);
        return false;
    }
    std::string_view symBlk;
    std::size_t      endP = 0;
    if (!ExtractSubExpr(content, hit, symBlk, endP))
    {
        if (out_err) *out_err = "符号 S-Expression 结构不完整";
        return false;
    }

    std::string refPfxDummy;
    const auto realPins = ParseSymbolPins(symBlk, refPfxDummy);
    if (realPins.empty())
    {
        if (out_err) *out_err = "该符号不包含引脚，无法重新分区";
        return false;
    }

    auto readProp = [&](const char* propName) -> std::string {
        const std::string pNeedle = std::string("(property \"") + propName + "\"";
        const std::size_t pPos    = symBlk.find(pNeedle);
        if (pPos == std::string_view::npos) return {};
        return ExtractQuotedAfter(symBlk.substr(pPos + pNeedle.size()), "");
    };

    lixteen::agent::SynthSymbolSpec spec;
    spec.name              = std::string(symbol_name);
    spec.archetype         = "ic";
    spec.reference_prefix  = readProp("Reference");
    if (spec.reference_prefix.empty()) spec.reference_prefix = "U";
    spec.default_value     = readProp("Value");
    if (spec.default_value.empty()) spec.default_value = spec.name;
    spec.default_footprint = readProp("Footprint");
    spec.description       = readProp("Description");
    spec.datasheet_url     = readProp("Datasheet");
    spec.lcsc_part         = readProp("LCSC");
    spec.mpn               = readProp("MPN");
    spec.manufacturer      = readProp("Manufacturer");
    spec.specs             = readProp("Specs");

    auto isPowerOrSys = [](const ParsedSymPin& p) -> bool {
        const std::string nm = ToLower(p.name);
        const std::string et = ToLower(p.electrical_type);
        if (et == "power_in" || et == "power_out") return true;
        return nm.find("vdd") != std::string::npos || nm.find("vcc") != std::string::npos ||
               nm.find("vss") != std::string::npos || nm.find("gnd") != std::string::npos ||
               nm.find("vbat") != std::string::npos || nm.find("vref") != std::string::npos ||
               nm.find("vcap") != std::string::npos || nm.find("rst") != std::string::npos ||
               nm.find("reset") != std::string::npos || nm.find("boot") != std::string::npos ||
               nm.find("osc") != std::string::npos || nm.find("xtal") != std::string::npos ||
               nm.find("clk") != std::string::npos || nm.find("swd") != std::string::npos ||
               nm.find("jtag") != std::string::npos || nm == "en" || nm == "ep";
    };
    auto isBusOrComm = [](const ParsedSymPin& p) -> bool {
        const std::string nm = ToLower(p.name);
        return nm.find("usb") != std::string::npos || nm.find("spi") != std::string::npos ||
               nm.find("i2c") != std::string::npos || nm.find("uart") != std::string::npos ||
               nm.find("usart") != std::string::npos || nm.find("can") != std::string::npos ||
               nm.find("eth") != std::string::npos || nm.find("sdio") != std::string::npos ||
               nm.find("mipi") != std::string::npos || nm.find("ddr") != std::string::npos ||
               nm.find("qspi") != std::string::npos || nm.find("tx") != std::string::npos ||
               nm.find("rx") != std::string::npos || nm.find("sda") != std::string::npos ||
               nm.find("scl") != std::string::npos;
    };

    // Group pins deterministically without fabricating or dropping any real pin
    std::vector<std::vector<ParsedSymPin>> buckets(static_cast<std::size_t>(target_units));
    if (target_units == 1)
    {
        buckets[0] = realPins;
    }
    else if (target_units == 2)
    {
        for (const auto& p : realPins)
        {
            buckets[isPowerOrSys(p) ? 0 : 1].push_back(p);
        }
        spec.unit_names = {"Unit A: Power & System", "Unit B: IO & Peripherals"};
    }
    else
    {
        std::vector<ParsedSymPin> rest;
        for (const auto& p : realPins)
        {
            if (isPowerOrSys(p)) buckets[0].push_back(p);
            else if (isBusOrComm(p)) buckets[1].push_back(p);
            else rest.push_back(p);
        }
        const int ioUnits = target_units - 2;
        for (std::size_t i = 0; i < rest.size(); ++i)
        {
            const std::size_t bi = 2 + (i * static_cast<std::size_t>(ioUnits)) / std::max<std::size_t>(1, rest.size());
            buckets[std::min<std::size_t>(bi, static_cast<std::size_t>(target_units - 1))].push_back(rest[i]);
        }
        spec.unit_names.push_back("Unit A: Power & System");
        spec.unit_names.push_back("Unit B: Interfaces & Buses");
        for (int u = 2; u < target_units; ++u)
        {
            spec.unit_names.push_back(std::string("Unit ") + static_cast<char>('A' + u) + ": GPIO Bank " + std::to_string(u - 1));
        }
    }

    int actualUnit = 0;
    std::vector<std::string> finalUnitNames;
    for (std::size_t bi = 0; bi < buckets.size(); ++bi)
    {
        auto& b = buckets[bi];
        if (b.empty()) continue;
        ++actualUnit;
        if (bi < spec.unit_names.size()) finalUnitNames.push_back(spec.unit_names[bi]);
        const std::size_t half = (b.size() + 1) / 2;
        for (std::size_t i = 0; i < b.size(); ++i)
        {
            const std::string side = (i < half) ? "left" : "right";
            spec.pins.push_back({
                b[i].number,
                b[i].name.empty() ? b[i].number : b[i].name,
                b[i].electrical_type.empty() ? "bidirectional" : b[i].electrical_type,
                side,
                actualUnit
            });
        }
    }
    if (actualUnit <= 1) finalUnitNames.clear();
    spec.unit_names = std::move(finalUnitNames);

    return lixteen::agent::UpsertSymbolsIntoKiCadSymLib(sym_lib_path, {spec}, out_err);
}

}  // namespace lixteen::library
