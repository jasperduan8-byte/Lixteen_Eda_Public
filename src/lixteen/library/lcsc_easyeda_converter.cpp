#include "library/lcsc_importer_internal.h"
#include "lixteen/agent/sch_synthesis.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lixteen::library
{
using namespace lixteen::library::lcsc_detail;

namespace
{

std::string FmtD(double v, int prec = 4)
{
    if (!std::isfinite(v) || std::abs(v) < 1e-6) return "0";
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%.*f", prec, v);
    std::string s(buf);
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s.empty() ? "0" : s;
}

std::vector<std::string> SplitChar(std::string_view s, char delim)
{
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= s.size())
    {
        const std::size_t pos = s.find(delim, start);
        if (pos == std::string_view::npos)
        {
            out.emplace_back(s.substr(start));
            break;
        }
        out.emplace_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

std::string MapEasyEdaElectricalType(std::string_view code)
{
    if (code == "1") return "input";
    if (code == "2") return "output";
    if (code == "3") return "bidirectional";
    if (code == "4") return "power_in";
    return "passive";
}

double NormalizeEasyEdaRotToKiCadDeg(double eeDeg)
{
    double r = std::fmod(360.0 - std::fmod(eeDeg, 360.0), 360.0);
    if (r < 0.0) r += 360.0;
    if (r >= 359.99 || r <= 0.01) return 0.0;
    return std::round(r * 100.0) / 100.0;
}

constexpr double kPi = 3.14159265358979323846;

struct SvgArc3Pt
{
    bool   valid = false;
    double x1 = 0, y1 = 0;
    double xm = 0, ym = 0;
    double x2 = 0, y2 = 0;
};

/// Exact SVG 1.1 Appendix F.6.5 endpoint-to-center elliptical arc conversion -> midpoint (xm, ym)
/// and optional sampled polyline points (in EasyEDA canvas coordinates, +Y down).
SvgArc3Pt ComputeSvgEllipticalArcMidAndSamples(
    double x1, double y1,
    double rxIn, double ryIn,
    double xAxisRotDeg,
    bool   largeArc,
    bool   sweep,
    double x2, double y2,
    std::vector<std::pair<double, double>>* outSamples = nullptr,
    int    sampleSteps = 12)
{
    SvgArc3Pt res;
    res.x1 = x1; res.y1 = y1;
    res.x2 = x2; res.y2 = y2;
    if (std::hypot(x2 - x1, y2 - y1) < 1e-6) return res;

    double rx = std::abs(rxIn);
    double ry = std::abs(ryIn);
    if (rx < 1e-6 || ry < 1e-6)
    {
        res.xm    = (x1 + x2) * 0.5;
        res.ym    = (y1 + y2) * 0.5;
        res.valid = true;
        if (outSamples) outSamples->emplace_back(x2, y2);
        return res;
    }

    const double phi    = xAxisRotDeg * kPi / 180.0;
    const double cosPhi = std::cos(phi);
    const double sinPhi = std::sin(phi);

    const double dx2 = (x1 - x2) * 0.5;
    const double dy2 = (y1 - y2) * 0.5;
    const double x1p =  cosPhi * dx2 + sinPhi * dy2;
    const double y1p = -sinPhi * dx2 + cosPhi * dy2;

    double rxSq = rx * rx;
    double rySq = ry * ry;
    const double x1pSq = x1p * x1p;
    const double y1pSq = y1p * y1p;
    const double lambda = x1pSq / rxSq + y1pSq / rySq;
    if (lambda > 1.0)
    {
        const double s = std::sqrt(lambda);
        rx *= s;
        ry *= s;
        rxSq = rx * rx;
        rySq = ry * ry;
    }

    double num = rxSq * rySq - rxSq * y1pSq - rySq * x1pSq;
    double den = rxSq * y1pSq + rySq * x1pSq;
    double coef = (den > 1e-12 && num > 0.0) ? std::sqrt(num / den) : 0.0;
    if (largeArc == sweep) coef = -coef;

    const double cxp =  coef * (rx * y1p / ry);
    const double cyp = -coef * (ry * x1p / rx);
    const double cx  = cosPhi * cxp - sinPhi * cyp + (x1 + x2) * 0.5;
    const double cy  = sinPhi * cxp + cosPhi * cyp + (y1 + y2) * 0.5;

    auto vecAngle = [](double ux, double uy, double vx, double vy) -> double
    {
        const double dot = ux * vx + uy * vy;
        const double len = std::hypot(ux, uy) * std::hypot(vx, vy);
        double       c   = (len > 1e-12) ? std::clamp(dot / len, -1.0, 1.0) : 1.0;
        double       ang = std::acos(c);
        if (ux * vy - uy * vx < 0.0) ang = -ang;
        return ang;
    };

    const double ux = ( x1p - cxp) / rx;
    const double uy = ( y1p - cyp) / ry;
    const double vx = (-x1p - cxp) / rx;
    const double vy = (-y1p - cyp) / ry;

    const double theta1 = vecAngle(1.0, 0.0, ux, uy);
    double       dTheta = vecAngle(ux, uy, vx, vy);
    if (!sweep && dTheta > 0.0) dTheta -= 2.0 * kPi;
    else if (sweep && dTheta < 0.0) dTheta += 2.0 * kPi;

    auto evalAt = [&](double t) -> std::pair<double, double>
    {
        const double a  = theta1 + dTheta * t;
        const double ca = std::cos(a);
        const double sa = std::sin(a);
        return {cx + cosPhi * rx * ca - sinPhi * ry * sa,
                cy + sinPhi * rx * ca + cosPhi * ry * sa};
    };

    const auto mid = evalAt(0.5);
    res.xm    = mid.first;
    res.ym    = mid.second;
    res.valid = true;

    if (outSamples)
    {
        const int steps = std::max(4, sampleSteps);
        for (int i = 1; i <= steps; ++i)
        {
            outSamples->push_back(evalAt(static_cast<double>(i) / static_cast<double>(steps)));
        }
    }
    return res;
}

/// Parses an EasyEDA SVG path (`M/m L/l H/h V/v Q/q C/c A/a Z/z`) into 1+ polylines in EasyEDA canvas coordinates.
std::vector<std::vector<std::pair<double, double>>> ParseSvgPathToPolylines(std::string_view pathStr)
{
    std::vector<std::vector<std::pair<double, double>>> result;
    std::vector<std::pair<double, double>> curPoly;

    std::size_t i = 0;
    const std::size_t n = pathStr.size();
    auto skipSep = [&]()
    {
        while (i < n && (std::isspace(static_cast<unsigned char>(pathStr[i])) || pathStr[i] == ',')) ++i;
    };
    auto peekIsNum = [&]() -> bool
    {
        skipSep();
        if (i >= n) return false;
        const char c = pathStr[i];
        return std::isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '+' || c == '.';
    };
    auto readNum = [&](double& out) -> bool
    {
        skipSep();
        if (i >= n) return false;
        char buf[96]{};
        const std::size_t avail = std::min<std::size_t>(sizeof(buf) - 1, n - i);
        std::memcpy(buf, pathStr.data() + i, avail);
        buf[avail]  = '\0';
        char* end   = nullptr;
        out         = std::strtod(buf, &end);
        if (!end || end == buf) return false;
        i += static_cast<std::size_t>(end - buf);
        return std::isfinite(out);
    };

    double cx = 0.0, cy = 0.0;
    double sx = 0.0, sy = 0.0;
    char   cmd = 0;

    while (i < n)
    {
        skipSep();
        if (i >= n) break;
        if (std::isalpha(static_cast<unsigned char>(pathStr[i])))
        {
            cmd = pathStr[i++];
        }
        else if (cmd == 0)
        {
            ++i;
            continue;
        }

        if (cmd == 'Z' || cmd == 'z')
        {
            if (curPoly.size() >= 2)
            {
                if (std::hypot(curPoly.back().first - sx, curPoly.back().second - sy) > 1e-4)
                {
                    curPoly.emplace_back(sx, sy);
                }
                result.push_back(std::move(curPoly));
            }
            curPoly.clear();
            cx = sx; cy = sy;
            cmd = 0;
        }
        else if (cmd == 'M' || cmd == 'm')
        {
            double x = 0.0, y = 0.0;
            if (!readNum(x) || !readNum(y)) { cmd = 0; continue; }
            if (curPoly.size() >= 2) result.push_back(std::move(curPoly));
            curPoly.clear();
            if (cmd == 'm') { cx += x; cy += y; } else { cx = x; cy = y; }
            sx = cx; sy = cy;
            curPoly.emplace_back(cx, cy);
            cmd = (cmd == 'm') ? 'l' : 'L';
        }
        else if (cmd == 'L' || cmd == 'l')
        {
            double x = 0.0, y = 0.0;
            if (!readNum(x) || !readNum(y)) { cmd = 0; continue; }
            if (cmd == 'l') { cx += x; cy += y; } else { cx = x; cy = y; }
            curPoly.emplace_back(cx, cy);
        }
        else if (cmd == 'H' || cmd == 'h')
        {
            double x = 0.0;
            if (!readNum(x)) { cmd = 0; continue; }
            cx = (cmd == 'h') ? (cx + x) : x;
            curPoly.emplace_back(cx, cy);
        }
        else if (cmd == 'V' || cmd == 'v')
        {
            double y = 0.0;
            if (!readNum(y)) { cmd = 0; continue; }
            cy = (cmd == 'v') ? (cy + y) : y;
            curPoly.emplace_back(cx, cy);
        }
        else if (cmd == 'Q' || cmd == 'q')
        {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            if (!readNum(x1) || !readNum(y1) || !readNum(x2) || !readNum(y2)) { cmd = 0; continue; }
            if (cmd == 'q') { x1 += cx; y1 += cy; x2 += cx; y2 += cy; }
            for (int k = 1; k <= 8; ++k)
            {
                const double t  = static_cast<double>(k) / 8.0;
                const double mt = 1.0 - t;
                curPoly.emplace_back(mt * mt * cx + 2.0 * mt * t * x1 + t * t * x2,
                                     mt * mt * cy + 2.0 * mt * t * y1 + t * t * y2);
            }
            cx = x2; cy = y2;
        }
        else if (cmd == 'C' || cmd == 'c')
        {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0, x3 = 0, y3 = 0;
            if (!readNum(x1) || !readNum(y1) || !readNum(x2) || !readNum(y2) || !readNum(x3) || !readNum(y3))
            {
                cmd = 0;
                continue;
            }
            if (cmd == 'c') { x1 += cx; y1 += cy; x2 += cx; y2 += cy; x3 += cx; y3 += cy; }
            for (int k = 1; k <= 10; ++k)
            {
                const double t  = static_cast<double>(k) / 10.0;
                const double mt = 1.0 - t;
                curPoly.emplace_back(mt * mt * mt * cx + 3.0 * mt * mt * t * x1 + 3.0 * mt * t * t * x2 + t * t * t * x3,
                                     mt * mt * mt * cy + 3.0 * mt * mt * t * y1 + 3.0 * mt * t * t * y2 + t * t * t * y3);
            }
            cx = x3; cy = y3;
        }
        else if (cmd == 'A' || cmd == 'a')
        {
            double rx = 0, ry = 0, rot = 0, la = 0, sw = 0, ex = 0, ey = 0;
            if (!readNum(rx) || !readNum(ry) || !readNum(rot) || !readNum(la) || !readNum(sw) || !readNum(ex) || !readNum(ey))
            {
                cmd = 0;
                continue;
            }
            if (cmd == 'a') { ex += cx; ey += cy; }
            (void)ComputeSvgEllipticalArcMidAndSamples(cx, cy, rx, ry, rot, la > 0.5, sw > 0.5, ex, ey, &curPoly, 12);
            cx = ex; cy = ey;
        }
        else
        {
            if (!peekIsNum())
            {
                cmd = 0;
            }
            else
            {
                double dummy = 0;
                if (!readNum(dummy))
                {
                    cmd = 0;
                    if (i < n && !std::isalpha(static_cast<unsigned char>(pathStr[i]))) ++i;
                }
            }
        }
    }

    if (curPoly.size() >= 2)
    {
        result.push_back(std::move(curPoly));
    }
    return result;
}

/// Parses a single EasyEDA `ARC` SVG string (`M x1,y1 A rx,ry xrot largeArc sweep x2,y2`) into 3-point arc coordinates.
SvgArc3Pt ParseEasyEdaSingleArcSvg(std::string_view svg)
{
    SvgArc3Pt out;
    std::size_t i = 0;
    const std::size_t n = svg.size();
    auto skipTo = [&](char target1, char target2) -> bool
    {
        while (i < n && svg[i] != target1 && svg[i] != target2) ++i;
        if (i >= n) return false;
        ++i;
        return true;
    };
    auto readNum = [&](double& v) -> bool
    {
        while (i < n && (std::isspace(static_cast<unsigned char>(svg[i])) || svg[i] == ',')) ++i;
        if (i >= n) return false;
        char buf[96]{};
        const std::size_t avail = std::min<std::size_t>(sizeof(buf) - 1, n - i);
        std::memcpy(buf, svg.data() + i, avail);
        buf[avail] = '\0';
        char* e    = nullptr;
        v          = std::strtod(buf, &e);
        if (!e || e == buf) return false;
        i += static_cast<std::size_t>(e - buf);
        return std::isfinite(v);
    };

    double x1 = 0, y1 = 0, rx = 0, ry = 0, rot = 0, la = 0, sw = 0, x2 = 0, y2 = 0;
    if (!skipTo('M', 'm') || !readNum(x1) || !readNum(y1)) return out;
    if (!skipTo('A', 'a') || !readNum(rx) || !readNum(ry) || !readNum(rot) ||
        !readNum(la) || !readNum(sw) || !readNum(x2) || !readNum(y2))
    {
        return out;
    }
    return ComputeSvgEllipticalArcMidAndSamples(x1, y1, rx, ry, rot, la > 0.5, sw > 0.5, x2, y2);
}

void ParseEasyEdaPinSvgVector(std::string_view pathSvg, double startX, double startY, double eeRotDeg,
                              double& outLenMm, int& outKiCadAngleDeg)
{
    outLenMm = 2.54;
    int normRot = ((static_cast<int>(std::lround(eeRotDeg)) % 360) + 360) % 360;
    outKiCadAngleDeg = (normRot + 180) % 360;

    const auto polys = ParseSvgPathToPolylines(pathSvg);
    if (!polys.empty() && polys[0].size() >= 2)
    {
        const auto& p0 = polys[0].front();
        const auto& p1 = polys[0].back();
        const double dx = p1.first - p0.first;
        const double dy = p1.second - p0.second;  // EasyEDA +Y down
        const double lenEe = std::hypot(dx, dy);
        if (lenEe > 0.1 && lenEe < 80.0)
        {
            outLenMm = std::round(lenEe * kEasyEdaUnitToMm * 1000.0) / 1000.0;
            // KiCad +X right, +Y UP -> vector into body is (dx, -dy)
            if (std::abs(dx) >= std::abs(dy))
                outKiCadAngleDeg = (dx >= 0.0) ? 0 : 180;
            else
                outKiCadAngleDeg = (-dy >= 0.0) ? 90 : 270;
        }
    }
    (void)startX; (void)startY;
}

}  // namespace

namespace lcsc_detail
{
ObjBoundsMm ComputeEasyEdaObjBoundsMm(std::string_view obj_text)
{
    ObjBoundsMm b;
    if (obj_text.empty()) return b;
    std::istringstream iss{std::string(obj_text)};
    std::string line;
    while (std::getline(iss, line))
    {
        line = Trim(line);
        if (line.rfind("v ", 0) != 0) continue;
        std::istringstream ls(line.substr(2));
        double x = 0.0, y = 0.0, z = 0.0;
        if (ls >> x >> y >> z && std::isfinite(x) && std::isfinite(y) && std::isfinite(z))
        {
            if (!b.valid)
            {
                b.valid = true;
                b.min_x = b.max_x = x;
                b.min_y = b.max_y = y;
                b.min_z = b.max_z = z;
            }
            else
            {
                b.min_x = std::min(b.min_x, x);
                b.max_x = std::max(b.max_x, x);
                b.min_y = std::min(b.min_y, y);
                b.max_y = std::max(b.max_y, y);
                b.min_z = std::min(b.min_z, z);
                b.max_z = std::max(b.max_z, z);
            }
        }
    }
    return b;
}

/// Converts EasyEDA footprint JSON `dataStr` into 1:1 KiCad 10 `.kicad_mod` text
/// (PAD incl. POLYGON & oval slots, HOLE, TRACK, CIRCLE incl. Pin-1 layer 101, ARC, RECT, SOLIDREGION, SVGNODE).
bool ConvertEasyEdaFootprintDataStr(const nlohmann::json& dataStr,
                                    std::string_view      fpName,
                                    std::string&          outModText,
                                    EasyEda3dTransform&   out3d)
{
    outModText.clear();
    out3d = EasyEda3dTransform{};

    if (!dataStr.is_object() || !dataStr.contains("shape") || !dataStr["shape"].is_array())
    {
        return false;
    }

    double originX = 0.0, originY = 0.0;
    if (dataStr.contains("head") && dataStr["head"].is_object())
    {
        const auto& h = dataStr["head"];
        originX = JsonDoubleOrStr(h, "x", 0.0);
        originY = JsonDoubleOrStr(h, "y", 0.0);
    }

    auto toMmX = [&](double eeX) { return (eeX - originX) * kEasyEdaUnitToMm; };
    auto toMmY = [&](double eeY) { return (eeY - originY) * kEasyEdaUnitToMm; };

    std::ostringstream padsSs;
    std::ostringstream drawSs;
    int padCount = 0;
    bool hasTht  = false;
    bool hasSmd  = false;
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;

    auto mapLayer = [](const std::string& eeLayer) -> std::string
    {
        if (eeLayer == "1") return "F.Cu";
        if (eeLayer == "2") return "B.Cu";
        if (eeLayer == "3") return "F.SilkS";
        if (eeLayer == "4") return "B.SilkS";
        // This converter imports a component, never a whole board. A package
        // drawing on the outline layer must not silently mill the substrate.
        // Explicit cutouts, slots and NPTH have separate records below.
        if (eeLayer == "10") return "F.Fab";
        if (eeLayer == "12" || eeLayer == "13" || eeLayer == "99") return "F.Fab";
        if (eeLayer == "14") return "B.Fab";
        if (eeLayer == "101") return "F.SilkS";  // Component Marking Layer (Pin-1 dot)
        return {};
    };

    for (const auto& item : dataStr["shape"])
    {
        if (!item.is_string()) continue;
        const std::string line = item.get<std::string>();
        const auto parts = SplitChar(line, '~');
        if (parts.empty()) continue;
        const std::string& kind = parts[0];

        if (kind == "PAD" && parts.size() >= 10)
        {
            // PAD~shape~cx~cy~w~h~layer~net~num~holeRadius~points~rot~id~holeLen...
            const std::string shapeRaw = Upper(parts[1]);
            const double cx   = toMmX(ParseNum(parts[2]));
            const double cy   = toMmY(ParseNum(parts[3]));
            const double wMm  = std::max(0.08, ParseNum(parts[4]) * kEasyEdaUnitToMm);
            const double hMm  = std::max(0.08, ParseNum(parts[5]) * kEasyEdaUnitToMm);
            const std::string layerId = parts[6];
            const std::string padNum  = Trim(parts[8]);
            const double holeRadMm    = ParseNum(parts[9]) * kEasyEdaUnitToMm;
            const std::string ptsRaw  = (parts.size() > 10) ? parts[10] : std::string();
            const double rotDeg       = (parts.size() > 11) ? ParseNum(parts[11]) : 0.0;
            const double holeLenMm    = (parts.size() > 13) ? ParseNum(parts[13]) * kEasyEdaUnitToMm : 0.0;

            const bool isThru = (layerId == "11" || holeRadMm > 0.02);
            if (isThru) hasTht = true; else hasSmd = true;

            // 1:1 Custom Polygon SMD pad (irregular/chamfered/L-shaped pads in EasyEDA!)
            if (shapeRaw == "POLYGON" && !isThru && !ptsRaw.empty())
            {
                std::istringstream pss(ptsRaw);
                std::vector<double> coords;
                double cv = 0.0;
                while (pss >> cv) coords.push_back(cv);
                if (coords.size() >= 6)
                {
                    const std::string side = (layerId == "2") ? "B" : "F";
                    padsSs << "\t(pad \"" << EscapeSexpr(padNum) << "\" smd custom (at " << FmtD(cx) << " " << FmtD(cy)
                           << ") (size 0.1 0.1) (layers \"" << side << ".Cu\" \"" << side << ".Paste\" \"" << side
                           << ".Mask\") (options (clearance outline) (anchor circle)) (primitives (gr_poly (pts";
                    for (std::size_t k = 0; k + 1 < coords.size(); k += 2)
                    {
                        const double vx = toMmX(coords[k]);
                        const double vy = toMmY(coords[k + 1]);
                        padsSs << " (xy " << FmtD(vx - cx) << " " << FmtD(vy - cy) << ")";
                        minX = std::min(minX, vx); maxX = std::max(maxX, vx);
                        minY = std::min(minY, vy); maxY = std::max(maxY, vy);
                    }
                    padsSs << ") (width 0) (fill yes))))\n";
                    ++padCount;
                    continue;
                }
            }

            std::string kiShape = "roundrect";
            if (shapeRaw == "ELLIPSE") kiShape = (std::abs(wMm - hMm) < 0.02) ? "circle" : "oval";
            else if (shapeRaw == "OVAL") kiShape = "oval";
            else if (shapeRaw == "RECT") kiShape = isThru ? "rect" : "roundrect";

            padsSs << "\t(pad \"" << EscapeSexpr(padNum) << "\" " << (isThru ? "thru_hole" : "smd") << " " << kiShape
                   << " (at " << FmtD(cx) << " " << FmtD(cy);
            if (std::abs(rotDeg) > 0.01) padsSs << " " << FmtD(rotDeg, 2);
            padsSs << ") (size " << FmtD(wMm) << " " << FmtD(hMm) << ")";
            if (isThru)
            {
                const double drill = std::max(0.20, holeRadMm * 2.0);
                if (holeLenMm > drill + 0.05)
                {
                    if (wMm > hMm)
                        padsSs << " (drill oval " << FmtD(holeLenMm) << " " << FmtD(drill) << ")";
                    else
                        padsSs << " (drill oval " << FmtD(drill) << " " << FmtD(holeLenMm) << ")";
                }
                else
                {
                    padsSs << " (drill " << FmtD(drill) << ")";
                }
                padsSs << " (layers \"*.Cu\" \"*.Mask\"))\n";
            }
            else
            {
                const std::string side = (layerId == "2") ? "B" : "F";
                padsSs << " (layers \"" << side << ".Cu\" \"" << side << ".Paste\" \"" << side << ".Mask\")";
                if (kiShape == "roundrect") padsSs << " (roundrect_rratio 0.25)";
                padsSs << ")\n";
            }

            minX = std::min(minX, cx - wMm * 0.5);
            maxX = std::max(maxX, cx + wMm * 0.5);
            minY = std::min(minY, cy - hMm * 0.5);
            maxY = std::max(maxY, cy + hMm * 0.5);
            ++padCount;
        }
        else if (kind == "HOLE" && parts.size() >= 4)
        {
            const double cx = toMmX(ParseNum(parts[1]));
            const double cy = toMmY(ParseNum(parts[2]));
            const double d  = std::max(0.3, ParseNum(parts[3]) * 2.0 * kEasyEdaUnitToMm);
            padsSs << "\t(pad \"\" np_thru_hole circle (at " << FmtD(cx) << " " << FmtD(cy)
                   << ") (size " << FmtD(d) << " " << FmtD(d) << ") (drill " << FmtD(d)
                   << ") (layers \"*.Cu\" \"*.Mask\"))\n";
            hasTht = true;
            ++padCount;
        }
        else if (kind == "TRACK" && parts.size() >= 5)
        {
            // TRACK~strokeWidth~layer~net~x1 y1 x2 y2 ...
            const std::string layer = mapLayer(parts[2]);
            if (layer.empty()) continue;
            const double rawW = ParseNum(parts[1]) * kEasyEdaUnitToMm;
            const double strokeW = (layer == "F.SilkS" || layer == "B.SilkS")
                                       ? std::clamp(rawW > 0.02 ? rawW : 0.12, 0.10, 0.25)
                                       : ((layer == "F.Cu" || layer == "B.Cu") ? std::max(0.15, rawW) : 0.08);
            std::istringstream pts(parts[4]);
            std::vector<double> nums;
            double v = 0.0;
            while (pts >> v) nums.push_back(v);
            for (std::size_t i = 0; i + 3 < nums.size(); i += 2)
            {
                drawSs << "\t(fp_line (start " << FmtD(toMmX(nums[i])) << " " << FmtD(toMmY(nums[i + 1]))
                       << ") (end " << FmtD(toMmX(nums[i + 2])) << " " << FmtD(toMmY(nums[i + 3]))
                       << ") (stroke (width " << FmtD(strokeW) << ") (type solid)) (layer \"" << layer << "\"))\n";
            }
        }
        else if (kind == "CIRCLE" && parts.size() >= 6)
        {
            const std::string layer = mapLayer(parts[5]);
            if (layer.empty()) continue;
            const double cx = toMmX(ParseNum(parts[1]));
            const double cy = toMmY(ParseNum(parts[2]));
            const double r  = std::max(0.05, ParseNum(parts[3]) * kEasyEdaUnitToMm);
            const bool isPin1Dot = (parts[5] == "101" && r <= 0.35);
            drawSs << "\t(fp_circle (center " << FmtD(cx) << " " << FmtD(cy) << ") (end " << FmtD(cx + r) << " " << FmtD(cy)
                   << ") (stroke (width 0.10) (type solid)) (fill " << (isPin1Dot ? "yes" : "no")
                   << ") (layer \"" << layer << "\"))\n";
        }
        else if (kind == "ARC" && parts.size() >= 5)
        {
            // ARC~strokeW~layer~net~M x1,y1 A rx,ry xrot largeArc sweep x2,y2~...
            const std::string layer = mapLayer(parts[2]);
            if (layer.empty()) continue;
            const SvgArc3Pt arc = ParseEasyEdaSingleArcSvg(parts[4]);
            if (arc.valid)
            {
                const double strokeW = (layer == "F.SilkS" || layer == "B.SilkS") ? 0.12 : 0.08;
                drawSs << "\t(fp_arc (start " << FmtD(toMmX(arc.x1)) << " " << FmtD(toMmY(arc.y1))
                       << ") (mid " << FmtD(toMmX(arc.xm)) << " " << FmtD(toMmY(arc.ym))
                       << ") (end " << FmtD(toMmX(arc.x2)) << " " << FmtD(toMmY(arc.y2))
                       << ") (stroke (width " << FmtD(strokeW) << ") (type solid)) (layer \"" << layer << "\"))\n";
            }
        }
        else if (kind == "RECT" && parts.size() >= 6)
        {
            // RECT~x~y~w~h~layer~...
            const std::string layer = mapLayer(parts[5]);
            if (layer.empty()) continue;
            const double x1 = toMmX(ParseNum(parts[1]));
            const double y1 = toMmY(ParseNum(parts[2]));
            const double x2 = x1 + ParseNum(parts[3]) * kEasyEdaUnitToMm;
            const double y2 = y1 + ParseNum(parts[4]) * kEasyEdaUnitToMm;
            const double strokeW = (layer == "F.SilkS" || layer == "B.SilkS") ? 0.12 : 0.08;
            drawSs << "\t(fp_rect (start " << FmtD(x1) << " " << FmtD(y1)
                   << ") (end " << FmtD(x2) << " " << FmtD(y2)
                   << ") (stroke (width " << FmtD(strokeW) << ") (type solid)) (fill no) (layer \"" << layer << "\"))\n";
        }
        else if (kind == "SOLIDREGION" && parts.size() >= 5)
        {
            // SOLIDREGION~layer~net~svgPath~type(solid|cutout|npth)~...
            const std::string eeLay  = Trim(parts[1]);
            const std::string srType = Lower(Trim(parts[4]));
            std::string layer;
            bool fillPoly = false;
            double strokeW = 0.08;

            if (srType == "npth" || (srType == "cutout" && (eeLay == "10" || eeLay == "11")))
            {
                layer    = "Edge.Cuts";
                fillPoly = false;
                strokeW  = 0.10;
            }
            else if (srType == "solid")
            {
                if (eeLay == "3" || eeLay == "4")
                {
                    layer    = (eeLay == "4") ? "B.SilkS" : "F.SilkS";
                    fillPoly = true;   // Polarity bands, arrows, silkscreen markers
                    strokeW  = 0.05;
                }
                else if (eeLay == "12" || eeLay == "13" || eeLay == "14" || eeLay == "99")
                {
                    layer    = (eeLay == "14") ? "B.Fab" : "F.Fab";
                    fillPoly = false;  // Crisp component body / assembly outline
                    strokeW  = 0.08;
                }
                else if (eeLay == "1" || eeLay == "2")
                {
                    layer    = (eeLay == "2") ? "B.Cu" : "F.Cu";
                    fillPoly = true;
                    strokeW  = 0.05;
                }
            }

            if (!layer.empty())
            {
                const auto polys = ParseSvgPathToPolylines(parts[3]);
                for (const auto& poly : polys)
                {
                    if (poly.size() < 3) continue;
                    drawSs << "\t(fp_poly (pts";
                    for (const auto& pt : poly)
                    {
                        drawSs << " (xy " << FmtD(toMmX(pt.first)) << " " << FmtD(toMmY(pt.second)) << ")";
                    }
                    drawSs << ") (stroke (width " << FmtD(strokeW) << ") (type solid)) (fill "
                           << (fillPoly ? "yes" : "no") << ") (layer \"" << layer << "\"))\n";
                }
            }
        }
        else if (kind == "SVGNODE" && parts.size() >= 2)
        {
            const auto svgJson = nlohmann::json::parse(parts[1], nullptr, false);
            if (svgJson.is_object() && svgJson.contains("attrs") && svgJson["attrs"].is_object())
            {
                const auto& attrs = svgJson["attrs"];
                if (attrs.contains("uuid") && attrs["uuid"].is_string())
                {
                    const std::string rawUuid = Trim(attrs["uuid"].get<std::string>());
                    const bool validUuid = rawUuid.size() >= 8 && rawUuid.size() <= 64 &&
                                           std::all_of(rawUuid.begin(), rawUuid.end(), [](unsigned char c) {
                                               return std::isxdigit(c) != 0 || c == '-' || c == '_';
                                           });
                    if (validUuid)
                    {
                        out3d.uuid = rawUuid;
                    }
                }
                if (attrs.contains("c_origin") && attrs["c_origin"].is_string())
                {
                    const auto xy = SplitChar(attrs["c_origin"].get<std::string>(), ',');
                    if (xy.size() >= 2)
                    {
                        out3d.has_origin  = true;
                        out3d.origin_x_mm = (ParseNum(xy[0]) - originX) * kEasyEdaUnitToMm;
                        // KiCad 3D Y axis is +Up whereas 2D footprint Y axis is +Down
                        out3d.origin_y_mm = -((ParseNum(xy[1]) - originY) * kEasyEdaUnitToMm);
                    }
                }
                if (attrs.contains("c_rotation") && attrs["c_rotation"].is_string())
                {
                    const auto rxyz = SplitChar(attrs["c_rotation"].get<std::string>(), ',');
                    if (rxyz.size() >= 3)
                    {
                        out3d.rot_x_deg = NormalizeEasyEdaRotToKiCadDeg(ParseNum(rxyz[0]));
                        out3d.rot_y_deg = NormalizeEasyEdaRotToKiCadDeg(ParseNum(rxyz[1]));
                        out3d.rot_z_deg = NormalizeEasyEdaRotToKiCadDeg(ParseNum(rxyz[2]));
                    }
                }
                out3d.z_offset_mm = JsonDoubleOrStr(attrs, "z", 0.0) * kEasyEdaUnitToMm;
            }
        }
    }

    if (padCount == 0) return false;
    if (maxX > minX) out3d.pad_cx_mm = (minX + maxX) * 0.5;
    if (maxY > minY) out3d.pad_cy_mm = -((minY + maxY) * 0.5);

    // Guard against legacy EasyEDA footprints carrying stale c_origin coordinates wildly outside pad bounds
    // (e.g. C20917 c_origin="608,-320" while pads are at 4000,3000 -> ~860mm offset!).
    if (out3d.has_origin && maxX > minX && maxY > minY)
    {
        const double padSpan = std::max(maxX - minX, maxY - minY);
        const double dist    = std::hypot(out3d.origin_x_mm - out3d.pad_cx_mm,
                                          out3d.origin_y_mm - out3d.pad_cy_mm);
        if (dist > std::max(30.0, padSpan * 3.0))
        {
            out3d.has_origin  = false;
            out3d.origin_x_mm = 0.0;
            out3d.origin_y_mm = 0.0;
        }
    }

    const double spanH = (maxY > minY) ? (maxY - minY) : 2.0;
    const double refY  = -(spanH * 0.5 + 0.9);
    const double valY  =  (spanH * 0.5 + 0.9);

    std::ostringstream ss;
    ss << "(footprint \"" << EscapeSexpr(fpName) << "\"\n"
       << "\t(version 20241229)\n"
       << "\t(generator \"lixteen_lcsc_importer\")\n"
       << "\t(generator_version \"10.0\")\n"
       << "\t(layer \"F.Cu\")\n"
       << "\t(property \"Reference\" \"REF**\" (at 0 " << FmtD(refY) << " 0) (layer \"F.SilkS\") (effects (font (size 0.8 0.8) (thickness 0.12))))\n"
       << "\t(property \"Value\" \"" << EscapeSexpr(fpName) << "\" (at 0 " << FmtD(valY) << " 0) (layer \"F.Fab\") (effects (font (size 0.8 0.8) (thickness 0.12))))\n"
       << "\t(attr " << (hasTht && !hasSmd ? "through_hole" : "smd") << ")\n"
       << drawSs.str()
       << padsSs.str()
       << "\t(embedded_fonts no)\n)\n";
    outModText = ss.str();
    return true;
}

/// Helper: parse EasyEDA symbol pin length & direction vector from Section 2 SVG path (`M x y h 10` / `v -10` / `L x2 y2`).
/// 1:1 Direct conversion of EasyEDA official schematic symbol (`result.dataStr` or multi-unit `result.subparts`)
/// into a native KiCad 10 `.kicad_sym` entry, preserving ALL original vector graphics, pin locations, and sub-units!
bool ConvertEasyEdaSymbolToKiCadEntry(const nlohmann::json& resultObj,
                                      std::string_view      symName,
                                      std::string_view      refPrefix,
                                      std::string_view      defaultValue,
                                      std::string_view      footprintFpid,
                                      const LcscFetchedComponent& meta,
                                      std::string&          outSymEntry,
                                      int&                  outPinCount,
                                      int&                  outUnitCount)
{
    outSymEntry.clear();
    outPinCount  = 0;
    outUnitCount = 0;

    std::vector<const nlohmann::json*> unitDataStrs;
    if (resultObj.contains("subparts") && resultObj["subparts"].is_array() && resultObj["subparts"].size() >= 2)
    {
        for (const auto& sp : resultObj["subparts"])
        {
            if (sp.is_object() && sp.contains("dataStr") && sp["dataStr"].is_object() &&
                sp["dataStr"].contains("shape") && sp["dataStr"]["shape"].is_array())
            {
                unitDataStrs.push_back(&sp["dataStr"]);
            }
        }
    }
    if (unitDataStrs.empty() && resultObj.contains("dataStr") && resultObj["dataStr"].is_object() &&
        resultObj["dataStr"].contains("shape") && resultObj["dataStr"]["shape"].is_array())
    {
        unitDataStrs.push_back(&resultObj["dataStr"]);
    }
    if (unitDataStrs.empty()) return false;

    auto classifyFill = [](std::string_view fillRaw, bool largeIcRect) -> std::string
    {
        const std::string fl = Lower(Trim(fillRaw));
        if (fl.empty() || fl == "none" || fl == "transparent")
        {
            return largeIcRect ? "background" : "none";
        }
        if (fl == "#fefefe" || fl == "#ffffff" || fl == "#fff" || fl == "#ffffb0" || fl == "#ffffcc")
        {
            return "background";
        }
        return "outline";
    };

    struct UnitOutput
    {
        std::ostringstream geomSs;
        std::ostringstream pinSs;
        int                pins = 0;
        double             minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
        void expand(double x, double y)
        {
            minX = std::min(minX, x); maxX = std::max(maxX, x);
            minY = std::min(minY, y); maxY = std::max(maxY, y);
        }
    };

    std::vector<UnitOutput> units;
    units.reserve(unitDataStrs.size());

    for (const nlohmann::json* dsPtr : unitDataStrs)
    {
        const auto& ds = *dsPtr;
        double ox = 0.0, oy = 0.0;
        if (ds.contains("head") && ds["head"].is_object())
        {
            ox = JsonDoubleOrStr(ds["head"], "x", 0.0);
            oy = JsonDoubleOrStr(ds["head"], "y", 0.0);
        }

        // Align origin subtly so pin endpoints land cleanly on KiCad 1.27 mm (5 EasyEDA units) schematic grid!
        for (const auto& item : ds["shape"])
        {
            if (!item.is_string()) continue;
            const std::string line = item.get<std::string>();
            if (line.rfind("P~", 0) != 0) continue;
            const std::size_t sep = line.find("^^");
            const auto hf = SplitChar(sep == std::string::npos ? line : line.substr(0, sep), '~');
            if (hf.size() >= 6)
            {
                const double px = ParseNum(hf[4]);
                const double py = ParseNum(hf[5]);
                const double dx = px - ox;
                const double dy = py - oy;
                const double snapDx = std::round(dx / 5.0) * 5.0;
                const double snapDy = std::round(dy / 5.0) * 5.0;
                ox += (dx - snapDx);
                oy += (dy - snapDy);
                break;
            }
        }

        auto toKx = [&](double ex) { return std::round(((ex - ox) * kEasyEdaUnitToMm) * 1000.0) / 1000.0; };
        auto toKy = [&](double ey) { return std::round((-(ey - oy) * kEasyEdaUnitToMm) * 1000.0) / 1000.0; };

        UnitOutput uo;
        for (const auto& item : ds["shape"])
        {
            if (!item.is_string()) continue;
            const std::string line = item.get<std::string>();
            if (line.empty()) continue;

            if (line.rfind("P~", 0) == 0)
            {
                std::vector<std::string> sections;
                std::size_t pos = 0;
                while (pos <= line.size())
                {
                    const std::size_t nxt = line.find("^^", pos);
                    if (nxt == std::string::npos) { sections.push_back(line.substr(pos)); break; }
                    sections.push_back(line.substr(pos, nxt - pos));
                    pos = nxt + 2;
                }
                if (sections.empty()) continue;
                const auto hf = SplitChar(sections[0], '~');
                if (hf.size() < 7) continue;

                const std::string elecType = MapEasyEdaElectricalType(hf[2]);
                std::string       pinNum   = Trim(hf[3]);
                const double      eeX      = ParseNum(hf[4]);
                const double      eeY      = ParseNum(hf[5]);
                const double      eeRot    = ParseNum(hf[6]);

                double pinLenMm = 2.54;
                int    kiAngDeg = 0;
                const std::string pathSvg = (sections.size() > 2) ? SplitChar(sections[2], '~')[0] : std::string();
                ParseEasyEdaPinSvgVector(pathSvg, eeX, eeY, eeRot, pinLenMm, kiAngDeg);

                bool        showName = true;
                std::string pinName;
                if (sections.size() > 3)
                {
                    const auto nf = SplitChar(sections[3], '~');
                    if (!nf.empty() && nf[0] == "0") showName = false;
                    if (nf.size() > 4) pinName = Trim(nf[4]);
                }
                if (pinName.empty()) pinName = "~";

                bool showNum = true;
                if (sections.size() > 4)
                {
                    const auto numf = SplitChar(sections[4], '~');
                    if (!numf.empty() && numf[0] == "0") showNum = false;
                    if (pinNum.empty() && numf.size() > 4) pinNum = Trim(numf[4]);
                }
                if (pinNum.empty()) continue;

                bool isInv = false, isClk = false;
                if (sections.size() > 5)
                {
                    const auto df = SplitChar(sections[5], '~');
                    if (!df.empty() && df[0] == "1") isInv = true;
                }
                if (sections.size() > 6)
                {
                    const auto cf = SplitChar(sections[6], '~');
                    if (!cf.empty() && cf[0] == "1") isClk = true;
                }
                const std::string pinShape = (isInv && isClk) ? "inverted_clock"
                                             : (isInv ? "inverted" : (isClk ? "clock" : "line"));

                const double kx = toKx(eeX);
                const double ky = toKy(eeY);
                const double rad = static_cast<double>(kiAngDeg) * kPi / 180.0;
                uo.expand(kx, ky);
                uo.expand(kx + pinLenMm * std::cos(rad), ky + pinLenMm * std::sin(rad));

                uo.pinSs << "\t\t\t(pin " << elecType << " " << pinShape
                         << " (at " << FmtD(kx) << " " << FmtD(ky) << " " << kiAngDeg << ")"
                         << " (length " << FmtD(pinLenMm) << ")\n"
                         << "\t\t\t\t(name \"" << EscapeSexpr(pinName)
                         << "\" (effects (font (size 1.016 1.016))" << (showName ? "" : " (hide yes)") << "))\n"
                         << "\t\t\t\t(number \"" << EscapeSexpr(pinNum)
                         << "\" (effects (font (size 1.016 1.016))" << (showNum ? "" : " (hide yes)") << "))\n"
                         << "\t\t\t)\n";
                ++uo.pins;
                continue;
            }

            const auto parts = SplitChar(line, '~');
            if (parts.empty()) continue;
            const std::string& kind = parts[0];

            if (kind == "R" && parts.size() >= 11)
            {
                // R~x~y~rx~ry~w~h~strokeCol~strokeW~strokeStyle~fillCol~...
                const double x = ParseNum(parts[1]);
                const double y = ParseNum(parts[2]);
                const double w = ParseNum(parts[5]);
                const double h = ParseNum(parts[6]);
                const double sw = std::clamp(ParseNum(parts[8], 1.0) * kEasyEdaUnitToMm, 0.15, 0.45);
                const std::string fill = classifyFill(parts[10], w >= 20.0 && h >= 15.0);
                const double kx1 = toKx(x), ky1 = toKy(y);
                const double kx2 = toKx(x + w), ky2 = toKy(y + h);
                uo.expand(kx1, ky1); uo.expand(kx2, ky2);
                uo.geomSs << "\t\t\t(rectangle (start " << FmtD(kx1) << " " << FmtD(ky1)
                          << ") (end " << FmtD(kx2) << " " << FmtD(ky2)
                          << ") (stroke (width " << FmtD(sw) << ") (type solid)) (fill (type " << fill << ")))\n";
            }
            else if ((kind == "PL" || kind == "PG") && parts.size() >= 6)
            {
                // PL/PG~pts~strokeCol~strokeW~strokeStyle~fillCol~...
                std::string ptStr = parts[1];
                std::replace(ptStr.begin(), ptStr.end(), ',', ' ');
                std::istringstream iss(ptStr);
                std::vector<double> nums;
                double v = 0.0;
                while (iss >> v) nums.push_back(v);
                if (nums.size() >= 4)
                {
                    const double sw = std::clamp(ParseNum(parts[3], 1.0) * kEasyEdaUnitToMm, 0.15, 0.45);
                    const std::string fill = classifyFill(parts[5], false);
                    uo.geomSs << "\t\t\t(polyline (pts";
                    for (std::size_t k = 0; k + 1 < nums.size(); k += 2)
                    {
                        const double kx = toKx(nums[k]);
                        const double ky = toKy(nums[k + 1]);
                        uo.expand(kx, ky);
                        uo.geomSs << " (xy " << FmtD(kx) << " " << FmtD(ky) << ")";
                    }
                    if (kind == "PG" &&
                        (std::abs(nums[0] - nums[nums.size() - 2]) > 1e-4 ||
                         std::abs(nums[1] - nums[nums.size() - 1]) > 1e-4))
                    {
                        uo.geomSs << " (xy " << FmtD(toKx(nums[0])) << " " << FmtD(toKy(nums[1])) << ")";
                    }
                    uo.geomSs << ") (stroke (width " << FmtD(sw) << ") (type solid)) (fill (type " << fill << ")))\n";
                }
            }
            else if (kind == "C" && parts.size() >= 8)
            {
                // C~cx~cy~r~strokeCol~strokeW~strokeStyle~fillCol~...
                const double kcx = toKx(ParseNum(parts[1]));
                const double kcy = toKy(ParseNum(parts[2]));
                const double rMm = std::max(0.10, ParseNum(parts[3]) * kEasyEdaUnitToMm);
                const double sw  = std::clamp(ParseNum(parts[5], 1.0) * kEasyEdaUnitToMm, 0.15, 0.45);
                const std::string fill = classifyFill(parts[7], false);
                uo.expand(kcx - rMm, kcy - rMm); uo.expand(kcx + rMm, kcy + rMm);
                uo.geomSs << "\t\t\t(circle (center " << FmtD(kcx) << " " << FmtD(kcy)
                          << ") (radius " << FmtD(rMm)
                          << ") (stroke (width " << FmtD(sw) << ") (type solid)) (fill (type " << fill << ")))\n";
            }
            else if (kind == "E" && parts.size() >= 9)
            {
                // E~cx~cy~rx~ry~strokeCol~strokeW~strokeStyle~fillCol~...
                const double kcx = toKx(ParseNum(parts[1]));
                const double kcy = toKy(ParseNum(parts[2]));
                const double rx  = std::max(0.10, ParseNum(parts[3]) * kEasyEdaUnitToMm);
                const double ry  = std::max(0.10, ParseNum(parts[4]) * kEasyEdaUnitToMm);
                const double sw  = std::clamp(ParseNum(parts[6], 1.0) * kEasyEdaUnitToMm, 0.15, 0.45);
                const std::string fill = classifyFill(parts[8], false);
                uo.expand(kcx - rx, kcy - ry); uo.expand(kcx + rx, kcy + ry);
                if (std::abs(rx - ry) <= std::max(0.05, std::min(rx, ry) * 0.15))
                {
                    uo.geomSs << "\t\t\t(circle (center " << FmtD(kcx) << " " << FmtD(kcy)
                              << ") (radius " << FmtD((rx + ry) * 0.5)
                              << ") (stroke (width " << FmtD(sw) << ") (type solid)) (fill (type " << fill << ")))\n";
                }
                else
                {
                    uo.geomSs << "\t\t\t(polyline (pts";
                    constexpr int kSegs = 24;
                    for (int s = 0; s <= kSegs; ++s)
                    {
                        const double a = 2.0 * kPi * static_cast<double>(s) / static_cast<double>(kSegs);
                        uo.geomSs << " (xy " << FmtD(kcx + rx * std::cos(a)) << " " << FmtD(kcy + ry * std::sin(a)) << ")";
                    }
                    uo.geomSs << ") (stroke (width " << FmtD(sw) << ") (type solid)) (fill (type " << fill << ")))\n";
                }
            }
            else if (kind == "A" && parts.size() >= 7)
            {
                // A~svgArc~helper~strokeCol~strokeW~strokeStyle~fillCol~...
                const SvgArc3Pt arc = ParseEasyEdaSingleArcSvg(parts[1]);
                if (arc.valid)
                {
                    const double sw = std::clamp(ParseNum(parts[4], 1.0) * kEasyEdaUnitToMm, 0.15, 0.45);
                    const std::string fill = classifyFill(parts[6], false);
                    const double x1 = toKx(arc.x1), y1 = toKy(arc.y1);
                    const double xm = toKx(arc.xm), ym = toKy(arc.ym);
                    const double x2 = toKx(arc.x2), y2 = toKy(arc.y2);
                    uo.expand(x1, y1); uo.expand(xm, ym); uo.expand(x2, y2);
                    uo.geomSs << "\t\t\t(arc (start " << FmtD(x1) << " " << FmtD(y1)
                              << ") (mid " << FmtD(xm) << " " << FmtD(ym)
                              << ") (end " << FmtD(x2) << " " << FmtD(y2)
                              << ") (stroke (width " << FmtD(sw) << ") (type solid)) (fill (type " << fill << ")))\n";
                }
            }
            else if (kind == "PT" && parts.size() >= 6)
            {
                // PT~svgPath~strokeCol~strokeW~strokeStyle~fillCol~...
                const auto polys = ParseSvgPathToPolylines(parts[1]);
                const double sw = std::clamp(ParseNum(parts[3], 1.0) * kEasyEdaUnitToMm, 0.15, 0.45);
                const std::string fill = classifyFill(parts[5], false);
                for (const auto& poly : polys)
                {
                    if (poly.size() < 2) continue;
                    uo.geomSs << "\t\t\t(polyline (pts";
                    for (const auto& pt : poly)
                    {
                        const double kx = toKx(pt.first), ky = toKy(pt.second);
                        uo.expand(kx, ky);
                        uo.geomSs << " (xy " << FmtD(kx) << " " << FmtD(ky) << ")";
                    }
                    uo.geomSs << ") (stroke (width " << FmtD(sw) << ") (type solid)) (fill (type " << fill << ")))\n";
                }
            }
            else if (kind == "T" && parts.size() >= 13)
            {
                // T~type~x~y~rot~color~font~size~...~text~...
                const std::string tKind = Upper(Trim(parts[1]));
                const std::string txt   = Trim(parts[12]);
                if (tKind == "L" && !txt.empty() && txt != "P" && txt != "N" &&
                    Lower(txt) != Lower(symName) && Lower(txt) != Lower(defaultValue))
                {
                    const double kx = toKx(ParseNum(parts[2]));
                    const double ky = toKy(ParseNum(parts[3]));
                    uo.expand(kx, ky);
                    uo.geomSs << "\t\t\t(text \"" << EscapeSexpr(txt)
                              << "\" (at " << FmtD(kx) << " " << FmtD(ky)
                              << " 0) (effects (font (size 1.016 1.016))))\n";
                }
            }
        }

        outPinCount += uo.pins;
        units.push_back(std::move(uo));
    }

    if (outPinCount == 0 || units.empty()) return false;
    outUnitCount = static_cast<int>(units.size());

    const auto& u0 = units[0];
    const double cx  = (u0.minX < u0.maxX) ? ((u0.minX + u0.maxX) * 0.5) : 0.0;
    const double topY = (u0.minY < u0.maxY) ? (u0.maxY + 1.524) : 5.08;
    const double botY = (u0.minY < u0.maxY) ? (u0.minY - 1.524) : -5.08;

    std::ostringstream ss;
    ss << "\t(symbol \"" << EscapeSexpr(symName) << "\"\n"
       << "\t\t(pin_names (offset 1.016))\n"
       << "\t\t(exclude_from_sim no)\n"
       << "\t\t(in_bom yes)\n"
       << "\t\t(on_board yes)\n"
       << "\t\t(property \"Reference\" \"" << EscapeSexpr(refPrefix) << "\" (at " << FmtD(cx) << " " << FmtD(topY)
       << " 0) (effects (font (size 1.27 1.27))))\n"
       << "\t\t(property \"Value\" \"" << EscapeSexpr(defaultValue) << "\" (at " << FmtD(cx) << " " << FmtD(botY)
       << " 0) (effects (font (size 1.27 1.27))))\n"
       << "\t\t(property \"Footprint\" \"" << EscapeSexpr(footprintFpid)
       << "\" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))\n"
       << "\t\t(property \"Datasheet\" \"" << EscapeSexpr(meta.datasheet_url)
       << "\" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))\n"
       << "\t\t(property \"Description\" \"" << EscapeSexpr(meta.specs.empty() ? meta.title : meta.specs)
       << "\" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))\n";
    if (!meta.mpn.empty())
        ss << "\t\t(property \"MPN\" \"" << EscapeSexpr(meta.mpn)
           << "\" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))\n";
    if (!meta.lcsc_part.empty())
        ss << "\t\t(property \"LCSC\" \"" << EscapeSexpr(meta.lcsc_part)
           << "\" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))\n";
    if (!meta.manufacturer.empty())
        ss << "\t\t(property \"Manufacturer\" \"" << EscapeSexpr(meta.manufacturer)
           << "\" (at 0 0 0) (effects (font (size 1.27 1.27)) (hide yes)))\n";

    for (std::size_t idx = 0; idx < units.size(); ++idx)
    {
        const int uNum = static_cast<int>(idx + 1);
        const std::string gStr = units[idx].geomSs.str();
        const std::string pStr = units[idx].pinSs.str();
        if (units.size() == 1)
        {
            if (!gStr.empty())
            {
                ss << "\t\t(symbol \"" << EscapeSexpr(symName) << "_0_1\"\n" << gStr << "\t\t)\n";
            }
            ss << "\t\t(symbol \"" << EscapeSexpr(symName) << "_1_1\"\n" << pStr << "\t\t)\n";
        }
        else
        {
            ss << "\t\t(symbol \"" << EscapeSexpr(symName) << "_" << uNum << "_1\"\n"
               << gStr << pStr << "\t\t)\n";
        }
    }
    ss << "\t\t(embedded_fonts no)\n"
       << "\t)\n";

    outSymEntry = ss.str();
    return true;
}

/// Returns true ONLY for small standard reusable chip passive/LED footprints where reusing
/// Lixteen's unified standard land pattern keeps the library clean & uniform;
/// ALL ICs, connectors, modules, power inductors, MOSFETs/BJTs, crystals, switches, and special parts
/// return false so they preserve the exact 1:1 EasyEDA/LCSC official footprint file!
bool IsStandardSmallPassiveFootprint(std::string_view category, const StandardizedFootprintName& stdFp)
{
    const std::string lowBase = Lower(stdFp.base_fp_name);
    if (category == "resistor" || category == "capacitor" || category == "inductor")
    {
        if (lowBase == "r_0201" || lowBase == "r_0402" || lowBase == "r_0603" || lowBase == "r_0805" || lowBase == "r_1206" ||
            lowBase == "c_0201" || lowBase == "c_0402" || lowBase == "c_0603" || lowBase == "c_0805" || lowBase == "c_1206" ||
            lowBase == "l_0402" || lowBase == "l_0603" || lowBase == "l_0805" || lowBase == "l_1206" ||
            lowBase == "fb_0402" || lowBase == "fb_0603" || lowBase == "fb_0805" ||
            lowBase == "cp_elec_6.3x5.4" || lowBase == "cp_tant_casea_3216")
        {
            return true;
        }
    }
    if (category == "discrete")
    {
        if (lowBase == "led_0402" || lowBase == "led_0603" || lowBase == "led_0805")
        {
            return true;
        }
    }
    return false;
}

/// Extracts EasyEDA schematic symbol pins from `dataStr.shape` (`P~...`) into tabular pins for clean topology rendering.
std::vector<TabularPinRow> ExtractEasyEdaSymbolPins(const nlohmann::json& dataStr)
{
    std::vector<TabularPinRow> pins;
    if (!dataStr.is_object() || !dataStr.contains("shape") || !dataStr["shape"].is_array()) return pins;

    for (const auto& item : dataStr["shape"])
    {
        if (!item.is_string()) continue;
        const std::string line = item.get<std::string>();
        if (line.rfind("P~", 0) != 0) continue;

        // EasyEDA pin sections are separated by "^^"
        // Section 0: P~show~electric~pinNumber~x~y~rotation~id...
        // Section 3: name~... (index 4 in sub-split)
        // Section 4: pinNumber label...
        std::vector<std::string> sections;
        std::size_t pos = 0;
        while (pos <= line.size())
        {
            const std::size_t nxt = line.find("^^", pos);
            if (nxt == std::string::npos)
            {
                sections.push_back(line.substr(pos));
                break;
            }
            sections.push_back(line.substr(pos, nxt - pos));
            pos = nxt + 2;
        }
        if (sections.empty()) continue;
        const auto headFields = SplitChar(sections[0], '~');
        if (headFields.size() < 4) continue;

        TabularPinRow row;
        row.electrical_type = MapEasyEdaElectricalType(headFields[2]);
        row.number          = Trim(headFields[3]);
        if (sections.size() > 3)
        {
            const auto nameFields = SplitChar(sections[3], '~');
            if (nameFields.size() > 4) row.name = Trim(nameFields[4]);
        }
        if (row.name.empty()) row.name = "PIN" + row.number;
        if (!row.number.empty()) pins.push_back(std::move(row));
    }
    return pins;
}
}  // namespace lcsc_detail

std::string ConvertEasyEdaObjToVrml2(std::string_view obj_text,
                                     double           offset_x_mm,
                                     double           offset_y_mm,
                                     double           offset_z_mm)
{
    if (obj_text.empty()) return {};

    struct Vec3 { double x = 0, y = 0, z = 0; };
    struct Color3 { double r = 0.25, g = 0.26, b = 0.29; };

    std::vector<Vec3>                verts;
    std::map<std::string, Color3>    materials;
    std::map<std::string, std::vector<std::vector<int>>> facesByMat;

    std::string curMtlDef;
    std::string activeMtl = "default";
    materials["default"]  = {0.26, 0.27, 0.30};

    std::istringstream iss{std::string(obj_text)};
    std::string line;
    while (std::getline(iss, line))
    {
        line = Trim(line);
        if (line.empty() || line[0] == '#') continue;

        if (line.rfind("newmtl ", 0) == 0)
        {
            curMtlDef = Trim(line.substr(7));
            if (!curMtlDef.empty() && materials.find(curMtlDef) == materials.end())
            {
                materials[curMtlDef] = {0.26, 0.27, 0.30};
            }
        }
        else if (line.rfind("Kd ", 0) == 0 && !curMtlDef.empty())
        {
            std::istringstream ls(line.substr(3));
            Color3 c;
            if (ls >> c.r >> c.g >> c.b) materials[curMtlDef] = c;
        }
        else if (line.rfind("usemtl ", 0) == 0)
        {
            activeMtl = Trim(line.substr(7));
            if (activeMtl.empty()) activeMtl = "default";
        }
        else if (line.rfind("v ", 0) == 0)
        {
            std::istringstream ls(line.substr(2));
            Vec3 v;
            if (ls >> v.x >> v.y >> v.z)
            {
                // EasyEDA OBJ vertices are in millimeters (1 unit = 1.0 mm);
                // KiCad VRML2 uses 1 unit = 2.54 mm (0.1 inch) -> divide by 2.54 for exact 1:1 scale!
                v.x = (v.x + offset_x_mm) / 2.54;
                v.y = (v.y + offset_y_mm) / 2.54;
                v.z = (v.z + offset_z_mm) / 2.54;
                verts.push_back(v);
            }
        }
        else if (line.rfind("f ", 0) == 0)
        {
            std::istringstream ls(line.substr(2));
            std::string tok;
            std::vector<int> faceIdx;
            while (ls >> tok)
            {
                const std::size_t sl     = tok.find('/');
                const std::string numStr = (sl == std::string::npos ? tok : tok.substr(0, sl));
                long long         idx    = 0;
                const auto [ptr, ec]     = std::from_chars(numStr.data(), numStr.data() + numStr.size(), idx);
                if (ec == std::errc() && ptr == numStr.data() + numStr.size())
                {
                    const long long vSz = static_cast<long long>(verts.size());
                    if (idx > 0 && idx <= vSz)
                    {
                        faceIdx.push_back(static_cast<int>(idx - 1));
                    }
                    else if (idx < 0 && idx >= -vSz)
                    {
                        faceIdx.push_back(static_cast<int>(vSz + idx));
                    }
                }
            }
            if (faceIdx.size() >= 3)
            {
                facesByMat[activeMtl].push_back(std::move(faceIdx));
            }
        }
    }

    if (verts.empty() || facesByMat.empty()) return {};

    std::ostringstream wrl;
    wrl << "#VRML V2.0 utf8\n"
        << "# Lixteen EDA Converted EasyEDA/LCSC 3D Model\n";

    for (const auto& [mtlName, faces] : facesByMat)
    {
        if (faces.empty()) continue;
        const Color3 col = materials.count(mtlName) ? materials[mtlName] : Color3{0.26, 0.27, 0.30};

        // Compact vertices used by this material group
        std::map<int, int> localMap;
        std::vector<Vec3>  localVerts;
        for (const auto& f : faces)
        {
            for (int vi : f)
            {
                if (localMap.find(vi) == localMap.end())
                {
                    localMap[vi] = static_cast<int>(localVerts.size());
                    localVerts.push_back(verts[static_cast<std::size_t>(vi)]);
                }
            }
        }

        wrl << "Shape {\n"
            << "  appearance Appearance {\n"
            << "    material Material {\n"
            << "      diffuseColor " << FmtD(col.r, 3) << " " << FmtD(col.g, 3) << " " << FmtD(col.b, 3) << "\n"
            << "      specularColor 0.35 0.35 0.35\n"
            << "      shininess 0.4\n"
            << "      ambientIntensity 0.25\n"
            << "    }\n"
            << "  }\n"
            << "  geometry IndexedFaceSet {\n"
            << "    creaseAngle 0.5\n"
            << "    coord Coordinate {\n"
            << "      point [\n";
        for (const auto& v : localVerts)
        {
            wrl << "        " << FmtD(v.x, 4) << " " << FmtD(v.y, 4) << " " << FmtD(v.z, 4) << ",\n";
        }
        wrl << "      ]\n"
            << "    }\n"
            << "    coordIndex [\n";
        for (const auto& f : faces)
        {
            wrl << "      ";
            for (int vi : f) wrl << localMap[vi] << ",";
            wrl << "-1,\n";
        }
        wrl << "    ]\n"
            << "  }\n"
            << "}\n";
    }

    return wrl.str();
}

}  // namespace lixteen::library
