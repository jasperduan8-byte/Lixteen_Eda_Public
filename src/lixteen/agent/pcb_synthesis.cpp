#include "agent/pcb_synthesis_internal.h"
#include "lixteen/util/net_classify.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <queue>
#include <random>
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lixteen::agent
{

namespace
{

using namespace lixteen::agent::pcb_detail;

constexpr double kPi = 3.14159265358979323846;
constexpr double kSqrt2Half = 0.70710678118654752440;

std::string NormalizeSideLayerName(const std::string& layer)
{
    const std::string low = ToLowerAsciiLocal(layer);
    if (low == "b.cu" || low == "b_cu" || low == "bottom")
    {
        return "B.Cu";
    }
    return "F.Cu";
}


inline bool IsCapacitorRefLocal(std::string_view ref)
{
    const std::string rLow = ToLowerAsciiLocal(ref);
    return (rLow.rfind("c", 0) == 0 && rLow.size() >= 2 &&
            (std::isdigit(static_cast<unsigned char>(rLow[1])) != 0 || rLow[1] == '_'));
}

inline bool IsInductorRefLocal(std::string_view ref)
{
    const std::string rLow = ToLowerAsciiLocal(ref);
    return (rLow.rfind("l", 0) == 0 && rLow.size() >= 2 &&
            (std::isdigit(static_cast<unsigned char>(rLow[1])) != 0 || rLow[1] == '_'));
}

inline bool IsGroundNetName(std::string_view net)
{
    return lixteen::util::IsCanonicalGroundNetName(net);
}

inline bool IsPowerRailNetName(std::string_view net)
{
    return lixteen::util::IsPowerRailNetName(net);
}

inline bool IsSwitchingOrCriticalNetName(std::string_view net)
{
    return lixteen::util::IsSwitchingOrCriticalNetName(net);
}

bool IsCrystalFootprint(const PcbFootprintLayoutInput& fp)
{
    const std::string r = ToLowerAsciiLocal(fp.ref);
    const std::string f = ToLowerAsciiLocal(fp.fpid);
    return (r.rfind("y", 0) == 0 && r.size() >= 2 && std::isdigit(static_cast<unsigned char>(r[1]))) ||
           (r.rfind("x", 0) == 0 && r.size() >= 2 && std::isdigit(static_cast<unsigned char>(r[1]))) ||
           f.find("crystal") != std::string::npos || f.find("xtal") != std::string::npos ||
           f.find("3225") != std::string::npos;
}

bool IsBoardEdgeConnectorFp(const PcbFootprintLayoutInput& fp)
{
    const std::string refLow = ToLowerAsciiLocal(fp.ref);
    const std::string fpLow  = ToLowerAsciiLocal(fp.fpid);
    if (fpLow.find("usb") != std::string::npos || fpLow.find("typec") != std::string::npos ||
        fpLow.find("type-c") != std::string::npos || fpLow.find("hdmi") != std::string::npos ||
        fpLow.find("rj45") != std::string::npos || fpLow.find("sd_") != std::string::npos ||
        fpLow.find("microsd") != std::string::npos || fpLow.find("jack") != std::string::npos ||
        fpLow.find("barrel") != std::string::npos || fpLow.find("dc_power") != std::string::npos ||
        fpLow.find("pinheader") != std::string::npos || fpLow.find("sma") != std::string::npos ||
        fpLow.find("bnc") != std::string::npos || fpLow.find("edge") != std::string::npos ||
        fpLow.find("connector") != std::string::npos || fpLow.find("terminalblock") != std::string::npos ||
        fpLow.find("jst") != std::string::npos || fpLow.find("molex") != std::string::npos ||
        fpLow.find("receptacle") != std::string::npos || fpLow.find("header") != std::string::npos)
    {
        return true;
    }
    if ((refLow.rfind("j", 0) == 0 && refLow.size() >= 2 &&
         (std::isdigit(static_cast<unsigned char>(refLow[1])) != 0 || refLow[1] == '_')) ||
        refLow.rfind("cn", 0) == 0 || refLow.rfind("usb", 0) == 0 || refLow.rfind("con", 0) == 0)
    {
        return true;
    }
    return false;
}

bool IsIcHubFootprint(const PcbFootprintLayoutInput& fp)
{
    const std::string r = ToLowerAsciiLocal(fp.ref);
    return (r.rfind("u", 0) == 0 && r.size() >= 2 && std::isdigit(static_cast<unsigned char>(r[1]))) ||
           (!IsBoardEdgeConnectorFp(fp) && fp.pads.size() >= 4);
}


bool PointInPolygonRaw(double x, double y, const std::vector<PcbPoint2D>& pts)
{
    bool inside = false;
    const std::size_t n = pts.size();
    for (std::size_t i = 0, j = n - 1; i < n; j = i++)
    {
        const double xi = pts[i].x_mm;
        const double yi = pts[i].y_mm;
        const double xj = pts[j].x_mm;
        const double yj = pts[j].y_mm;
        const bool intersect = ((yi > y) != (yj > y)) &&
                               (x < (xj - xi) * (y - yi) / ((yj - yi) == 0.0 ? 1e-12 : (yj - yi)) + xi);
        if (intersect)
        {
            inside = !inside;
        }
    }
    return inside;
}

double ComputeBoxOverlapArea(const PcbBox2DMm& a, const PcbBox2DMm& b, double gap_mm = 0.0)
{
    const double half_gap = 0.5 * std::max(0.0, gap_mm);
    const double ix1 = std::max(a.min_x_mm - half_gap, b.min_x_mm - half_gap);
    const double iy1 = std::max(a.min_y_mm - half_gap, b.min_y_mm - half_gap);
    const double ix2 = std::min(a.max_x_mm + half_gap, b.max_x_mm + half_gap);
    const double iy2 = std::min(a.max_y_mm + half_gap, b.max_y_mm + half_gap);
    if (ix2 <= ix1 + 1e-4 || iy2 <= iy1 + 1e-4)
    {
        return 0.0;
    }
    return (ix2 - ix1) * (iy2 - iy1);
}

bool HasThtPad(const PcbFootprintLayoutInput& fp)
{
    for (const auto& pad : fp.pads)
    {
        if (pad.is_tht)
        {
            return true;
        }
    }
    return false;
}

PcbBox2DMm EnsureNonDegenerateLocalCourtyard(const PcbFootprintLayoutInput& fp)
{
    PcbBox2DMm box = fp.local_crtyd_mm;
    const double w = box.max_x_mm - box.min_x_mm;
    const double h = box.max_y_mm - box.min_y_mm;
    if (w > 0.05 && h > 0.05)
    {
        return box;
    }

    if (!fp.pads.empty())
    {
        double minx = std::numeric_limits<double>::infinity();
        double miny = std::numeric_limits<double>::infinity();
        double maxx = -std::numeric_limits<double>::infinity();
        double maxy = -std::numeric_limits<double>::infinity();
        for (const auto& p : fp.pads)
        {
            const double hx = 0.5 * std::max(0.4, p.size_x_mm) + 0.35;
            const double hy = 0.5 * std::max(0.4, p.size_y_mm) + 0.35;
            minx = std::min(minx, p.local_x_mm - hx);
            miny = std::min(miny, p.local_y_mm - hy);
            maxx = std::max(maxx, p.local_x_mm + hx);
            maxy = std::max(maxy, p.local_y_mm + hy);
        }
        return {minx, miny, maxx, maxy};
    }
    return {-0.8, -0.8, 0.8, 0.8};
}

PcbBox2DMm LocalToWorldCourtyard(const PcbFootprintLayoutInput& fp,
                                 double cx_mm,
                                 double cy_mm,
                                 double angle_deg,
                                 const std::string& layer)
{
    PcbBox2DMm local = EnsureNonDegenerateLocalCourtyard(fp);
    if (NormalizeSideLayerName(layer) == "B.Cu")
    {
        const double tmp_min = -local.max_x_mm;
        const double tmp_max = -local.min_x_mm;
        local.min_x_mm = tmp_min;
        local.max_x_mm = tmp_max;
    }
    const PcbBox2DMm rot = RotatePcbLocalBoxMm(local, angle_deg);
    return {
        cx_mm + rot.min_x_mm,
        cy_mm + rot.min_y_mm,
        cx_mm + rot.max_x_mm,
        cy_mm + rot.max_y_mm
    };
}

PcbPoint2D LocalPadToWorld(const PcbPlacementPadInput& pad,
                           double cx_mm,
                           double cy_mm,
                           double angle_deg,
                           const std::string& layer)
{
    double lx = pad.local_x_mm;
    if (NormalizeSideLayerName(layer) == "B.Cu")
    {
        lx = -lx;
    }
    const PcbPoint2D rot = RotatePcbOffsetMm(lx, pad.local_y_mm, angle_deg);
    return {cx_mm + rot.x_mm, cy_mm + rot.y_mm};
}

double SnapToStep(double v, double origin, double step)
{
    if (step <= 1e-6)
    {
        return v;
    }
    const double n = std::round((v - origin) / step);
    return origin + n * step;
}

double NormalizeAngleDeg(double angle_deg)
{
    double a = std::fmod(angle_deg, 360.0);
    if (a < 0.0)
    {
        a += 360.0;
    }
    if (std::abs(a - 360.0) < 1e-6 || std::abs(a) < 1e-6)
    {
        return 0.0;
    }
    return a;
}

int ParsePinTarget(const std::string& target, std::string& out_ref, std::string& out_pin)
{
    const std::size_t dot = target.find('.');
    if (dot == std::string::npos)
    {
        out_ref = target;
        out_pin.clear();
        return 1;
    }
    out_ref = target.substr(0, dot);
    out_pin = target.substr(dot + 1);
    return 2;
}

}  // namespace

double InferFootprintHeightMm(const std::string& ref, const std::string& fpid)
{
    const std::string r = ToLowerAsciiLocal(ref);
    const std::string f = ToLowerAsciiLocal(fpid);
    if (f.find("mountinghole") != std::string::npos || f.find("testpoint") != std::string::npos) return 0.0;
    if (f.find("pinheader") != std::string::npos || f.find("hdr_") != std::string::npos) return 8.5;
    if (f.find("usb") != std::string::npos || f.find("typec") != std::string::npos ||
        f.find("type-c") != std::string::npos) return 3.4;
    if (f.find("inductor") != std::string::npos || f.find("swpa") != std::string::npos ||
        f.find("cdrh") != std::string::npos ||
        (r.rfind("l", 0) == 0 && r.size() >= 2 && std::isdigit(static_cast<unsigned char>(r[1])) &&
         f.find("0402") == std::string::npos && f.find("0603") == std::string::npos))
        return 2.6;
    if (f.find("sot-223") != std::string::npos || f.find("sot223") != std::string::npos) return 1.80;
    if (f.find("soic") != std::string::npos || f.find("tssop") != std::string::npos ||
        f.find("lqfp") != std::string::npos) return 1.75;
    if (f.find("sod123") != std::string::npos || f.find("sod-123") != std::string::npos ||
        f.find("sma") != std::string::npos) return 1.35;
    if (f.find("crystal") != std::string::npos || f.find("3225") != std::string::npos) return 1.20;
    if (f.find("sot-23") != std::string::npos || f.find("sot23") != std::string::npos) return 1.15;
    if (f.find("qfn") != std::string::npos || f.find("dfn") != std::string::npos) return 0.90;
    if (f.find("1206") != std::string::npos) return 1.15;
    if (f.find("0805") != std::string::npos) return 0.95;
    if (f.find("0603") != std::string::npos) return 0.70;
    if (f.find("0402") != std::string::npos) return 0.50;
    if (f.find("0201") != std::string::npos) return 0.35;
    return 1.20;
}

PcbOutlineGeometryResult BuildPcbOutlinePrimitives(const PcbOutlineSpec& spec)
{
    PcbOutlineGeometryResult result;
    const std::string shape = ToLowerAsciiLocal(spec.shape);

    if (shape == "polygon" && spec.points_mm.size() >= 3)
    {
        double minx = std::numeric_limits<double>::infinity();
        double miny = std::numeric_limits<double>::infinity();
        double maxx = -std::numeric_limits<double>::infinity();
        double maxy = -std::numeric_limits<double>::infinity();
        const std::size_t n = spec.points_mm.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            const PcbPoint2D& p1 = spec.points_mm[i];
            const PcbPoint2D& p2 = spec.points_mm[(i + 1) % n];
            minx = std::min(minx, p1.x_mm);
            miny = std::min(miny, p1.y_mm);
            maxx = std::max(maxx, p1.x_mm);
            maxy = std::max(maxy, p1.y_mm);
            if (DistSq(p1.x_mm, p1.y_mm, p2.x_mm, p2.y_mm) > 1e-8)
            {
                result.segments.push_back({p1.x_mm, p1.y_mm, p2.x_mm, p2.y_mm});
            }
        }
        result.min_x_mm = minx;
        result.min_y_mm = miny;
        result.max_x_mm = maxx;
        result.max_y_mm = maxy;
        return result;
    }

    const double x0 = spec.x_mm;
    const double y0 = spec.y_mm;
    const double w = std::max(4.0, spec.width_mm);
    const double h = std::max(4.0, spec.height_mm);
    const double x1 = x0 + w;
    const double y1 = y0 + h;
    result.min_x_mm = x0;
    result.min_y_mm = y0;
    result.max_x_mm = x1;
    result.max_y_mm = y1;

    double r = (shape == "rounded_rect") ? spec.corner_radius_mm : 0.0;
    r = std::clamp(r, 0.0, 0.45 * std::min(w, h));
    if (r <= 0.01)
    {
        result.segments.push_back({x0, y0, x1, y0});
        result.segments.push_back({x1, y0, x1, y1});
        result.segments.push_back({x1, y1, x0, y1});
        result.segments.push_back({x0, y1, x0, y0});
        return result;
    }

    const double rs = r * kSqrt2Half;
    // Top edge
    if (x1 - r > x0 + r + 1e-6)
    {
        result.segments.push_back({x0 + r, y0, x1 - r, y0});
    }
    // Top-right corner
    result.arcs.push_back({
        x1 - r, y0,
        (x1 - r) + rs, (y0 + r) - rs,
        x1, y0 + r
    });
    // Right edge
    if (y1 - r > y0 + r + 1e-6)
    {
        result.segments.push_back({x1, y0 + r, x1, y1 - r});
    }
    // Bottom-right corner
    result.arcs.push_back({
        x1, y1 - r,
        (x1 - r) + rs, (y1 - r) + rs,
        x1 - r, y1
    });
    // Bottom edge
    if (x1 - r > x0 + r + 1e-6)
    {
        result.segments.push_back({x1 - r, y1, x0 + r, y1});
    }
    // Bottom-left corner
    result.arcs.push_back({
        x0 + r, y1,
        (x0 + r) - rs, (y1 - r) + rs,
        x0, y1 - r
    });
    // Left edge
    if (y1 - r > y0 + r + 1e-6)
    {
        result.segments.push_back({x0, y1 - r, x0, y0 + r});
    }
    // Top-left corner
    result.arcs.push_back({
        x0, y0 + r,
        (x0 + r) - rs, (y0 + r) - rs,
        x0 + r, y0
    });
    return result;
}

bool IsPointInsidePcbOutline(double x_mm,
                             double y_mm,
                             const PcbOutlineSpec& spec,
                             double edge_margin_mm)
{
    const std::string shape = ToLowerAsciiLocal(spec.shape);
    const double margin = std::max(0.0, edge_margin_mm);
    if (shape == "polygon" && spec.points_mm.size() >= 3)
    {
        if (!PointInPolygonRaw(x_mm, y_mm, spec.points_mm))
        {
            return false;
        }
        if (margin <= 1e-9)
        {
            return true;
        }
        const double req_sq = (margin - 1e-6) * (margin - 1e-6);
        const std::size_t n = spec.points_mm.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            const PcbPoint2D& p1 = spec.points_mm[i];
            const PcbPoint2D& p2 = spec.points_mm[(i + 1) % n];
            if (DistPointToSegmentSq(x_mm, y_mm, p1.x_mm, p1.y_mm, p2.x_mm, p2.y_mm) < req_sq)
            {
                return false;
            }
        }
        return true;
    }

    const double x0 = spec.x_mm;
    const double y0 = spec.y_mm;
    const double w = std::max(4.0, spec.width_mm);
    const double h = std::max(4.0, spec.height_mm);
    const double x1 = x0 + w;
    const double y1 = y0 + h;

    if (x_mm < x0 + margin - 1e-6 || x_mm > x1 - margin + 1e-6 ||
        y_mm < y0 + margin - 1e-6 || y_mm > y1 - margin + 1e-6)
    {
        return false;
    }

    double r = (shape == "rounded_rect") ? spec.corner_radius_mm : 0.0;
    r = std::clamp(r, 0.0, 0.45 * std::min(w, h));
    if (r <= 0.01)
    {
        return true;
    }
    const double inner_r = std::max(0.0, r - margin);
    const double ir_sq = (inner_r + 1e-6) * (inner_r + 1e-6);
    if (x_mm < x0 + r && y_mm < y0 + r)
    {
        return DistSq(x_mm, y_mm, x0 + r, y0 + r) <= ir_sq;
    }
    if (x_mm > x1 - r && y_mm < y0 + r)
    {
        return DistSq(x_mm, y_mm, x1 - r, y0 + r) <= ir_sq;
    }
    if (x_mm > x1 - r && y_mm > y1 - r)
    {
        return DistSq(x_mm, y_mm, x1 - r, y1 - r) <= ir_sq;
    }
    if (x_mm < x0 + r && y_mm > y1 - r)
    {
        return DistSq(x_mm, y_mm, x0 + r, y1 - r) <= ir_sq;
    }
    return true;
}

bool IsBoxInsidePcbOutline(double min_x_mm,
                           double min_y_mm,
                           double max_x_mm,
                           double max_y_mm,
                           const PcbOutlineSpec& spec,
                           double edge_margin_mm)
{
    if (min_x_mm > max_x_mm || min_y_mm > max_y_mm)
    {
        return false;
    }
    if (!IsPointInsidePcbOutline(min_x_mm, min_y_mm, spec, edge_margin_mm) ||
        !IsPointInsidePcbOutline(max_x_mm, min_y_mm, spec, edge_margin_mm) ||
        !IsPointInsidePcbOutline(max_x_mm, max_y_mm, spec, edge_margin_mm) ||
        !IsPointInsidePcbOutline(min_x_mm, max_y_mm, spec, edge_margin_mm))
    {
        return false;
    }
    const std::string shape = ToLowerAsciiLocal(spec.shape);
    if (shape == "polygon" && spec.points_mm.size() >= 3)
    {
        const PcbBox2DMm box{min_x_mm, min_y_mm, max_x_mm, max_y_mm};
        const double req_sq = std::max(0.0, edge_margin_mm - 1e-6) * std::max(0.0, edge_margin_mm - 1e-6);
        const std::size_t n = spec.points_mm.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            const PcbPoint2D& p1 = spec.points_mm[i];
            const PcbPoint2D& p2 = spec.points_mm[(i + 1) % n];
            if (DistSegmentToBoxSq(p1.x_mm, p1.y_mm, p2.x_mm, p2.y_mm, box) < req_sq)
            {
                return false;
            }
        }
    }
    return true;
}

PcbPoint2D RotatePcbOffsetMm(double dx_mm, double dy_mm, double angle_deg)
{
    const double a = NormalizeAngleDeg(angle_deg);
    double c = 0.0;
    double s = 0.0;
    if (std::abs(a) < 1e-6)
    {
        return {dx_mm, dy_mm};
    }
    if (std::abs(a - 90.0) < 1e-6)
    {
        return {dy_mm, -dx_mm};
    }
    if (std::abs(a - 180.0) < 1e-6)
    {
        return {-dx_mm, -dy_mm};
    }
    if (std::abs(a - 270.0) < 1e-6)
    {
        return {-dy_mm, dx_mm};
    }
    const double rad = a * kPi / 180.0;
    c = std::cos(rad);
    s = std::sin(rad);
    return {dy_mm * s + dx_mm * c, dy_mm * c - dx_mm * s};
}

PcbBox2DMm RotatePcbLocalBoxMm(const PcbBox2DMm& local_box, double angle_deg)
{
    const std::array<PcbPoint2D, 4> corners = {
        RotatePcbOffsetMm(local_box.min_x_mm, local_box.min_y_mm, angle_deg),
        RotatePcbOffsetMm(local_box.max_x_mm, local_box.min_y_mm, angle_deg),
        RotatePcbOffsetMm(local_box.max_x_mm, local_box.max_y_mm, angle_deg),
        RotatePcbOffsetMm(local_box.min_x_mm, local_box.max_y_mm, angle_deg)
    };
    PcbBox2DMm out{
        corners[0].x_mm, corners[0].y_mm,
        corners[0].x_mm, corners[0].y_mm
    };
    for (std::size_t i = 1; i < corners.size(); ++i)
    {
        out.min_x_mm = std::min(out.min_x_mm, corners[i].x_mm);
        out.min_y_mm = std::min(out.min_y_mm, corners[i].y_mm);
        out.max_x_mm = std::max(out.max_x_mm, corners[i].x_mm);
        out.max_y_mm = std::max(out.max_y_mm, corners[i].y_mm);
    }
    return out;
}

PcbLayoutSolveResult ComputePcbConstraintLayout(
    const PcbOutlineSpec& outline,
    const std::vector<PcbFootprintLayoutInput>& footprints,
    const std::vector<PcbExplicitPlacementReq>& explicit_placements,
    const std::vector<PcbPlacementConstraintReq>& constraints,
    const PcbLayoutSolveOptions& options)
{
    PcbLayoutSolveResult result;
    const PcbOutlineGeometryResult bounds = BuildPcbOutlinePrimitives(outline);
    const double step = std::clamp(options.grid_step_mm, 0.25, 2.0);
    const double cx_board = 0.5 * (bounds.min_x_mm + bounds.max_x_mm);
    const double cy_board = 0.5 * (bounds.min_y_mm + bounds.max_y_mm);

    std::unordered_map<std::string, PcbExplicitPlacementReq> explicit_map;
    for (const auto& ep : explicit_placements)
    {
        explicit_map[ep.ref] = ep;
    }

    std::vector<PcbBox2DMm> global_keepouts;
    std::unordered_map<std::string, std::vector<PcbBox2DMm>> ref_keepouts;
    std::unordered_map<std::string, PcbPlacementConstraintReq> edge_locks;
    std::unordered_map<std::string, std::vector<PcbPlacementConstraintReq>> near_reqs;
    struct AutoDecouplingLink
    {
        std::size_t cap_idx     = 0;
        std::size_t cap_pwr_pad = 0;
        std::size_t cap_gnd_pad = 1;
        std::size_t ic_idx      = 0;
        std::size_t ic_pwr_pad  = 0;
    };
    std::vector<AutoDecouplingLink> auto_decoupling_links;
    std::vector<std::pair<std::size_t, std::size_t>> auto_crystal_links;  // (xtal_idx, mcu_idx)

    for (const auto& c : constraints)
    {
        const std::string t = ToLowerAsciiLocal(c.type);
        if (t == "keepout")
        {
            const PcbBox2DMm kb{
                std::min(c.min_x_mm, c.max_x_mm),
                std::min(c.min_y_mm, c.max_y_mm),
                std::max(c.min_x_mm, c.max_x_mm),
                std::max(c.min_y_mm, c.max_y_mm)
            };
            if (c.ref.empty())
            {
                global_keepouts.push_back(kb);
            }
            else
            {
                ref_keepouts[c.ref].push_back(kb);
            }
        }
        else if (t == "edge_lock" && !c.ref.empty())
        {
            edge_locks[c.ref] = c;
        }
        else if ((t == "near_pin" || t == "near_ref") && !c.ref.empty())
        {
            near_reqs[c.ref].push_back(c);
        }
    }

    // M9.3 Semantic Hardware Clustering & Auto-Constraint Inference (preserves all explicit placements/constraints!)
    std::vector<double> fp_heights(footprints.size(), 1.0);
    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        fp_heights[i] = (footprints[i].height_mm > 0.01)
                            ? footprints[i].height_mm
                            : InferFootprintHeightMm(footprints[i].ref, footprints[i].fpid);
    }

    auto inferOutwardConnectorAngle = [&](const PcbFootprintLayoutInput& fp, const std::string& edge) -> double
    {
        // Generic geometry-based outward orientation:
        // 1) For directional connectors whose electrical pads are offset from courtyard center,
        //    pick the rotation pointing the pad-centroid vector INWARD toward board interior.
        // 2) For symmetric connectors (e.g. vertical pin headers), align the long axis parallel to the edge.
        const std::string ed = ToLowerAsciiLocal(edge);
        double inX = 0.0, inY = 0.0;
        if (ed == "left")        inX =  1.0;
        else if (ed == "right")  inX = -1.0;
        else if (ed == "top")    inY =  1.0;
        else if (ed == "bottom") inY = -1.0;

        const PcbBox2DMm lbox = EnsureNonDegenerateLocalCourtyard(fp);
        const double lcx = 0.5 * (lbox.min_x_mm + lbox.max_x_mm);
        const double lcy = 0.5 * (lbox.min_y_mm + lbox.max_y_mm);
        double pxSum = 0.0, pySum = 0.0;
        int pCnt = 0;
        for (const auto& pd : fp.pads)
        {
            if (pd.is_npth) continue;
            pxSum += pd.local_x_mm;
            pySum += pd.local_y_mm;
            ++pCnt;
        }
        if (pCnt > 0)
        {
            double dxLoc = (pxSum / static_cast<double>(pCnt)) - lcx;
            double dyLoc = (pySum / static_cast<double>(pCnt)) - lcy;
            if (std::hypot(dxLoc, dyLoc) >= 0.20 && (inX != 0.0 || inY != 0.0))
            {
                if (NormalizeSideLayerName(fp.cur_layer) == "B.Cu") dxLoc = -dxLoc;
                double bestAngle = 0.0;
                double bestDot   = -std::numeric_limits<double>::infinity();
                for (double ang : {0.0, 90.0, 180.0, 270.0})
                {
                    const PcbPoint2D rw = RotatePcbOffsetMm(dxLoc, dyLoc, ang);
                    const double dot = rw.x_mm * inX + rw.y_mm * inY;
                    if (dot > bestDot + 1e-6)
                    {
                        bestDot   = dot;
                        bestAngle = ang;
                    }
                }
                return bestAngle;
            }
        }

        const double lw = lbox.max_x_mm - lbox.min_x_mm;
        const double lh = lbox.max_y_mm - lbox.min_y_mm;
        if (ed == "top" || ed == "bottom")
        {
            return (lw >= lh) ? 0.0 : 90.0;
        }
        return (lh >= lw) ? 0.0 : 90.0;
    };

    // Ensure explicit edge_locks on connectors without explicit angle_deg still orient outward!
    for (auto& [eref, ec] : edge_locks)
    {
        if (ec.has_angle) continue;
        for (const auto& fp : footprints)
        {
            if (fp.ref == eref && !fp.is_board_only && IsBoardEdgeConnectorFp(fp))
            {
                ec.has_angle = true;
                ec.angle_deg = inferOutwardConnectorAngle(fp, ec.edge);
                break;
            }
        }
    }

    if (options.enable_hybrid_sa)
    {
        // 1. Auto edge-lock unconstrained connectors (USB/power input -> left, debug/IO headers -> right/bottom)
        bool leftUsed = false;
        bool rightUsed = false;
        for (const auto& [eref, ec] : edge_locks)
        {
            (void)eref;
            const std::string e = ToLowerAsciiLocal(ec.edge);
            if (e == "left") leftUsed = true;
            if (e == "right") rightUsed = true;
        }
        for (std::size_t i = 0; i < footprints.size(); ++i)
        {
            const auto& fp = footprints[i];
            if (fp.is_board_only || fp.locked || explicit_map.count(fp.ref) > 0 || edge_locks.count(fp.ref) > 0)
            {
                continue;
            }
            if (!IsBoardEdgeConnectorFp(fp)) continue;
            const std::string fpLow = ToLowerAsciiLocal(fp.fpid);
            const std::string valLow = ToLowerAsciiLocal(fp.value);
            std::string chosenEdge = "right";
            if ((fpLow.find("usb") != std::string::npos || valLow.find("usb") != std::string::npos ||
                 valLow.find("in") != std::string::npos) && !leftUsed)
            {
                chosenEdge = "left";
                leftUsed = true;
            }
            else if (!rightUsed)
            {
                chosenEdge = "right";
                rightUsed = true;
            }
            else
            {
                chosenEdge = "bottom";
            }
            PcbPlacementConstraintReq autoEl;
            autoEl.type      = "edge_lock";
            autoEl.ref       = fp.ref;
            autoEl.edge      = chosenEdge;
            autoEl.has_angle = true;
            autoEl.angle_deg = inferOutwardConnectorAngle(fp, chosenEdge);
            edge_locks[fp.ref] = autoEl;
        }

        // 2. Auto-detect Crystals (Y*/X*), Decoupling Caps (C* on Power+GND), and Switching Loops (L*/C* on SW/BST)
        std::vector<std::size_t> icIndices;
        for (std::size_t i = 0; i < footprints.size(); ++i)
        {
            if (!footprints[i].is_board_only && IsIcHubFootprint(footprints[i]))
            {
                icIndices.push_back(i);
            }
        }

        std::unordered_map<std::string, std::size_t> crystalByNet;
        for (std::size_t i = 0; i < footprints.size(); ++i)
        {
            const auto& fp = footprints[i];
            if (fp.is_board_only || !IsCrystalFootprint(fp)) continue;
            for (const auto& pd : fp.pads)
            {
                if (!IsIgnoredNetName(pd.net_name) && !IsGroundNetName(pd.net_name))
                {
                    crystalByNet[pd.net_name] = i;
                }
            }
            if (near_reqs.count(fp.ref) == 0 && explicit_map.count(fp.ref) == 0)
            {
                for (std::size_t icIdx : icIndices)
                {
                    const auto& ic = footprints[icIdx];
                    for (const auto& ip : ic.pads)
                    {
                        for (const auto& xp : fp.pads)
                        {
                            if (!IsIgnoredNetName(xp.net_name) && !IsGroundNetName(xp.net_name) &&
                                xp.net_name == ip.net_name)
                            {
                                PcbPlacementConstraintReq nr;
                                nr.type        = "near_pin";
                                nr.ref         = fp.ref;
                                nr.target      = ic.ref + "." + ip.pad_number;
                                nr.max_dist_mm = 3.2;
                                near_reqs[fp.ref].push_back(nr);
                                auto_crystal_links.emplace_back(i, icIdx);
                                break;
                            }
                        }
                        if (!near_reqs[fp.ref].empty()) break;
                    }
                    if (!near_reqs[fp.ref].empty()) break;
                }
            }
        }

        std::map<std::pair<std::size_t, std::size_t>, int> decoupPadLoad;
        for (std::size_t i = 0; i < footprints.size(); ++i)
        {
            const auto& fp = footprints[i];
            if (fp.is_board_only || fp.locked || explicit_map.count(fp.ref) > 0 ||
                edge_locks.count(fp.ref) > 0 || near_reqs.count(fp.ref) > 0)
            {
                continue;
            }
            const bool isCap = IsCapacitorRefLocal(fp.ref);
            const bool isInd = IsInductorRefLocal(fp.ref);
            if (!isCap && !isInd) continue;

            // Crystal load caps (20pF etc. sharing an OSC net with a crystal) -> hug the crystal!
            bool boundCrystalCap = false;
            if (isCap)
            {
                for (const auto& pd : fp.pads)
                {
                    auto cit = crystalByNet.find(pd.net_name);
                    if (cit != crystalByNet.end())
                    {
                        PcbPlacementConstraintReq nr;
                        nr.type        = "near_ref";
                        nr.ref         = fp.ref;
                        nr.target      = footprints[cit->second].ref;
                        nr.max_dist_mm = 2.8;
                        near_reqs[fp.ref].push_back(nr);
                        boundCrystalCap = true;
                        break;
                    }
                }
            }
            if (boundCrystalCap) continue;

            // Switching inductor or bootstrap cap sharing SW / BST net with a regulator IC
            bool boundSw = false;
            for (const auto& pd : fp.pads)
            {
                if (IsSwitchingOrCriticalNetName(pd.net_name))
                {
                    for (std::size_t icIdx : icIndices)
                    {
                        for (const auto& ip : footprints[icIdx].pads)
                        {
                            if (ip.net_name == pd.net_name)
                            {
                                PcbPlacementConstraintReq nr;
                                nr.type        = "near_pin";
                                nr.ref         = fp.ref;
                                nr.target      = footprints[icIdx].ref + "." + ip.pad_number;
                                nr.max_dist_mm = 3.5;
                                near_reqs[fp.ref].push_back(nr);
                                boundSw = true;
                                break;
                            }
                        }
                        if (boundSw) break;
                    }
                }
                if (boundSw) break;
            }
            if (boundSw) continue;

            // Decoupling capacitor across PowerRail + GND -> hug the IC pad on that PowerRail (2-3mm loop!)
            if (isCap && fp.pads.size() == 2)
            {
                std::string pwrNet;
                int capPwrPad = -1;
                int capGndPad = -1;
                for (int pi = 0; pi < 2; ++pi)
                {
                    const std::string& pnn = fp.pads[static_cast<std::size_t>(pi)].net_name;
                    if (IsGroundNetName(pnn)) capGndPad = pi;
                    else if (IsPowerRailNetName(pnn))
                    {
                        pwrNet    = pnn;
                        capPwrPad = pi;
                    }
                }
                if (capGndPad >= 0 && capPwrPad >= 0 && !pwrNet.empty())
                {
                    // Balance decoupling caps across individual IC power pins (ic_idx, pad_idx)
                    std::size_t bestIc = footprints.size();
                    std::size_t bestPad = 0;
                    int bestLoad = 9999;
                    for (std::size_t icIdx : icIndices)
                    {
                        for (std::size_t pi = 0; pi < footprints[icIdx].pads.size(); ++pi)
                        {
                            if (footprints[icIdx].pads[pi].net_name == pwrNet)
                            {
                                const int curLoad = decoupPadLoad[{icIdx, pi}];
                                if (curLoad < bestLoad)
                                {
                                    bestLoad = curLoad;
                                    bestIc   = icIdx;
                                    bestPad  = pi;
                                }
                            }
                        }
                    }
                    if (bestIc < footprints.size())
                    {
                        ++decoupPadLoad[{bestIc, bestPad}];
                        PcbPlacementConstraintReq nr;
                        nr.type        = "near_pin";
                        nr.ref         = fp.ref;
                        nr.target      = footprints[bestIc].ref + "." + footprints[bestIc].pads[bestPad].pad_number;
                        nr.max_dist_mm = 2.6;
                        near_reqs[fp.ref].push_back(nr);
                        auto_decoupling_links.push_back({
                            i,
                            static_cast<std::size_t>(capPwrPad),
                            static_cast<std::size_t>(capGndPad),
                            bestIc,
                            bestPad
                        });
                    }
                }
            }
        }
    }

    struct HoleCircle
    {
        double     x_mm = 0.0;
        double     y_mm = 0.0;
        PcbBox2DMm box;
    };
    std::vector<HoleCircle> hole_obstacles;
    for (const auto& mh : outline.mounting_holes)
    {
        const double r = 0.5 * std::max({mh.pad_diameter_mm, mh.drill_mm, 2.0}) + 1.1;
        hole_obstacles.push_back({mh.x_mm, mh.y_mm, {mh.x_mm - r, mh.y_mm - r, mh.x_mm + r, mh.y_mm + r}});
    }
    for (const auto& fp : footprints)
    {
        if (!fp.is_board_only)
        {
            continue;
        }
        for (const auto& pad : fp.pads)
        {
            const PcbPoint2D wp = LocalPadToWorld(pad, fp.cur_x_mm, fp.cur_y_mm, fp.cur_angle_deg, fp.cur_layer);
            const double r = 0.5 * std::max({pad.size_x_mm, pad.size_y_mm, pad.drill_mm, 2.0}) + 1.1;
            hole_obstacles.push_back({wp.x_mm, wp.y_mm, {wp.x_mm - r, wp.y_mm - r, wp.x_mm + r, wp.y_mm + r}});
        }
    }

    struct PlacedState
    {
        bool                       placed = false;
        PcbFootprintPoseOutput     pose;
        bool                       has_tht = false;
        bool                       is_board_only = false;
        std::vector<PcbPoint2D>    world_pads;
    };
    std::vector<PlacedState> states(footprints.size());
    std::unordered_map<std::string, std::size_t> ref_to_idx;
    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        ref_to_idx[footprints[i].ref] = i;
        states[i].has_tht = HasThtPad(footprints[i]);
        states[i].is_board_only = footprints[i].is_board_only;
    }

    auto commit_state = [&](std::size_t idx, double x_mm, double y_mm, double angle_deg, const std::string& layer)
    {
        const auto& fp = footprints[idx];
        PlacedState& st = states[idx];
        st.placed = true;
        st.pose.ref = fp.ref;
        st.pose.x_mm = x_mm;
        st.pose.y_mm = y_mm;
        st.pose.angle_deg = NormalizeAngleDeg(angle_deg);
        st.pose.layer = NormalizeLayerName(layer);
        st.pose.world_crtyd_mm = LocalToWorldCourtyard(fp, x_mm, y_mm, st.pose.angle_deg, st.pose.layer);
        st.world_pads.resize(fp.pads.size());
        for (std::size_t p = 0; p < fp.pads.size(); ++p)
        {
            st.world_pads[p] = LocalPadToWorld(fp.pads[p], x_mm, y_mm, st.pose.angle_deg, st.pose.layer);
        }
    };

    // Track tightly-coupled footprint pairs (near_reqs / decoupling / crystal) so they can hug closely
    std::vector<std::unordered_set<std::size_t>> tight_coupling_adj(footprints.size());
    std::unordered_map<std::string, std::vector<std::size_t>> satellites_by_target;
    for (const auto& [nref, nlist] : near_reqs)
    {
        auto itA = ref_to_idx.find(nref);
        if (itA == ref_to_idx.end()) continue;
        for (const auto& nr : nlist)
        {
            std::string tr, tp;
            ParsePinTarget(nr.target, tr, tp);
            auto itB = ref_to_idx.find(tr);
            if (itB != ref_to_idx.end() && itA->second != itB->second)
            {
                tight_coupling_adj[itA->second].insert(itB->second);
                tight_coupling_adj[itB->second].insert(itA->second);
                if (footprints[itA->second].pads.size() <= 2)
                {
                    satellites_by_target[tr].push_back(itA->second);
                }
            }
        }
    }
    for (const auto& [tr, slist] : satellites_by_target)
    {
        (void)tr;
        for (std::size_t a = 0; a < slist.size(); ++a)
        {
            for (std::size_t b = a + 1; b < slist.size(); ++b)
            {
                tight_coupling_adj[slist[a]].insert(slist[b]);
                tight_coupling_adj[slist[b]].insert(slist[a]);
            }
        }
    }
    for (const auto& dl : auto_decoupling_links)
    {
        tight_coupling_adj[dl.cap_idx].insert(dl.ic_idx);
        tight_coupling_adj[dl.ic_idx].insert(dl.cap_idx);
    }
    for (const auto& xl : auto_crystal_links)
    {
        tight_coupling_adj[xl.first].insert(xl.second);
        tight_coupling_adj[xl.second].insert(xl.first);
    }

    // Pass 1: Fixed (board_only, locked unless explicit, and explicit placements)
    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        const auto& fp = footprints[i];
        const auto exp_it = explicit_map.find(fp.ref);
        if (exp_it != explicit_map.end())
        {
            const auto& ep = exp_it->second;
            const double x = ep.has_pos ? ep.x_mm : fp.cur_x_mm;
            const double y = ep.has_pos ? ep.y_mm : fp.cur_y_mm;
            const double a = ep.has_angle ? ep.angle_deg : fp.cur_angle_deg;
            const std::string l = ep.layer.empty() ? fp.cur_layer : ep.layer;
            commit_state(i, x, y, a, l);
        }
        else if (fp.is_board_only || fp.locked)
        {
            commit_state(i, fp.cur_x_mm, fp.cur_y_mm, fp.cur_angle_deg, fp.cur_layer);
        }
    }

    // Build queue of movable footprints sorted cleanly:
    // tier 0: edge_lock
    // tier 1: primary IC hubs (6+ pads or explicit near_reqs targets)
    // tier 2: near_ref / near_pin satellites (tightest max_dist_mm first so critical pins aren't blocked)
    // tier 3: secondary multi-pad power devices & remaining passives
    std::unordered_set<std::size_t> near_target_indices;
    for (const auto& [nref, nlist] : near_reqs)
    {
        (void)nref;
        for (const auto& nr : nlist)
        {
            std::string tr, tp;
            ParsePinTarget(nr.target, tr, tp);
            auto itT = ref_to_idx.find(tr);
            if (itT != ref_to_idx.end())
            {
                near_target_indices.insert(itT->second);
            }
        }
    }
    std::vector<std::size_t> movable;
    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        if (!states[i].placed)
        {
            movable.push_back(i);
        }
    }
    auto compute_tier = [&](std::size_t idx) -> int
    {
        const std::string& r = footprints[idx].ref;
        if (edge_locks.count(r) > 0)
        {
            return 0;
        }
        const auto nrIt = near_reqs.find(r);
        if (nrIt != near_reqs.end() && !nrIt->second.empty())
        {
            // If this satellite anchors to an already-placed/edge-locked part (e.g. ESD near USB-C),
            // place it right after tier 0 before internal IC hubs claim the connector's front clearance!
            bool anchorsToEdgeOrFixed = true;
            for (const auto& nr : nrIt->second)
            {
                std::string tr, tp;
                ParsePinTarget(nr.target, tr, tp);
                auto itT = ref_to_idx.find(tr);
                if (itT == ref_to_idx.end() || (!states[itT->second].placed && edge_locks.count(tr) == 0))
                {
                    anchorsToEdgeOrFixed = false;
                    break;
                }
            }
            return anchorsToEdgeOrFixed ? 1 : 3;
        }
        if (near_target_indices.count(idx) > 0 || footprints[idx].pads.size() >= 6)
        {
            return 2;
        }
        return 4;
    };
    auto min_near_dist = [&](std::size_t idx) -> double
    {
        auto it = near_reqs.find(footprints[idx].ref);
        if (it == near_reqs.end() || it->second.empty()) return 1e9;
        double md = 1e9;
        for (const auto& r : it->second) md = std::min(md, r.max_dist_mm);
        return md;
    };
    auto courtyard_area = [&](std::size_t idx) -> double
    {
        const PcbBox2DMm b = EnsureNonDegenerateLocalCourtyard(footprints[idx]);
        return (b.max_x_mm - b.min_x_mm) * (b.max_y_mm - b.min_y_mm);
    };
    std::stable_sort(movable.begin(), movable.end(), [&](std::size_t a, std::size_t b)
    {
        const int ta = compute_tier(a);
        const int tb = compute_tier(b);
        if (ta != tb)
        {
            return ta < tb;
        }
        if (ta == 1 || ta == 3)
        {
            const double da = min_near_dist(a);
            const double db = min_near_dist(b);
            if (std::abs(da - db) > 1e-6) return da < db;
        }
        if (footprints[a].pads.size() != footprints[b].pads.size())
        {
            return footprints[a].pads.size() > footprints[b].pads.size();
        }
        return courtyard_area(a) > courtyard_area(b);
    });

    auto check_candidate_valid = [&](std::size_t idx,
                                     double cx_mm,
                                     double cy_mm,
                                     double angle_deg,
                                     const std::string& layer,
                                     double edge_margin_override,
                                     double crtyd_gap_override) -> bool
    {
        const PcbBox2DMm wbox = LocalToWorldCourtyard(footprints[idx], cx_mm, cy_mm, angle_deg, layer);
        if (!IsBoxInsidePcbOutline(wbox.min_x_mm, wbox.min_y_mm, wbox.max_x_mm, wbox.max_y_mm,
                                   outline, edge_margin_override))
        {
            return false;
        }
        for (const auto& kb : global_keepouts)
        {
            if (ComputeBoxOverlapArea(wbox, kb, 0.0) > 0.0)
            {
                return false;
            }
        }
        const std::string norm_layer = NormalizeSideLayerName(layer);
        for (const auto& hk : options.height_keepouts)
        {
            if (fp_heights[idx] <= hk.max_height_mm + 1e-6)
            {
                continue;
            }
            if (!hk.layer.empty() && NormalizeSideLayerName(hk.layer) != norm_layer)
            {
                continue;
            }
            const PcbBox2DMm hbox{
                std::min(hk.min_x_mm, hk.max_x_mm),
                std::min(hk.min_y_mm, hk.max_y_mm),
                std::max(hk.min_x_mm, hk.max_x_mm),
                std::max(hk.min_y_mm, hk.max_y_mm)
            };
            if (ComputeBoxOverlapArea(wbox, hbox, 0.0) > 0.0)
            {
                return false;
            }
        }
        const auto rk_it = ref_keepouts.find(footprints[idx].ref);
        if (rk_it != ref_keepouts.end())
        {
            for (const auto& kb : rk_it->second)
            {
                if (ComputeBoxOverlapArea(wbox, kb, 0.0) > 0.0)
                {
                    return false;
                }
            }
        }
        for (const auto& hole : hole_obstacles)
        {
            if (ComputeBoxOverlapArea(wbox, hole.box, 0.0) > 0.0)
            {
                return false;
            }
        }
        const bool self_tht = states[idx].has_tht;
        for (std::size_t j = 0; j < states.size(); ++j)
        {
            if (j == idx || !states[j].placed || states[j].is_board_only)
            {
                continue;
            }
            const bool same_layer = (states[j].pose.layer == norm_layer) || self_tht || states[j].has_tht;
            if (!same_layer)
            {
                continue;
            }
            const bool isTightPair = (tight_coupling_adj[idx].count(j) > 0);
            const auto isBulkPowerOrBig = [&](std::size_t k) {
                const PcbBox2DMm lb = EnsureNonDegenerateLocalCourtyard(footprints[k]);
                const double area = (lb.max_x_mm - lb.min_x_mm) * (lb.max_y_mm - lb.min_y_mm);
                return footprints[k].pads.size() >= 4 || area >= 18.0;
            };
            double effPairGap = crtyd_gap_override;
            if (isTightPair && crtyd_gap_override > 0.0)
            {
                effPairGap = std::min(crtyd_gap_override, 0.35);
            }
            else if (footprints[idx].pads.size() >= 12 && footprints[j].pads.size() >= 12 && crtyd_gap_override > 0.0)
            {
                effPairGap = std::max(crtyd_gap_override, 3.6);
            }
            else if (footprints[idx].pads.size() >= 6 && footprints[j].pads.size() >= 6 && crtyd_gap_override > 0.0)
            {
                effPairGap = std::max(crtyd_gap_override, 2.8);
            }
            else if (crtyd_gap_override > 0.0 &&
                     ((near_target_indices.count(idx) > 0 && footprints[idx].pads.size() >= 6 && isBulkPowerOrBig(j)) ||
                      (near_target_indices.count(j) > 0 && footprints[j].pads.size() >= 6 && isBulkPowerOrBig(idx))))
            {
                // Preserve escape/satellite corridor around IC hubs that host near_pin passives
                effPairGap = std::max(crtyd_gap_override, 2.5);
            }
            if (ComputeBoxOverlapArea(wbox, states[j].pose.world_crtyd_mm, effPairGap) > 0.0)
            {
                return false;
            }
        }
        return true;
    };

    auto score_candidate = [&](std::size_t idx,
                               double cx_mm,
                               double cy_mm,
                               double angle_deg,
                               const std::string& layer,
                               double anchor_x,
                               double anchor_y) -> double
    {
        const auto& fp = footprints[idx];
        double cost = 0.0;

        // Wirelength to already-placed pads sharing nets
        for (std::size_t p = 0; p < fp.pads.size(); ++p)
        {
            const std::string& net = fp.pads[p].net_name;
            if (IsIgnoredNetName(net))
            {
                continue;
            }
            const PcbPoint2D wp = LocalPadToWorld(fp.pads[p], cx_mm, cy_mm, angle_deg, layer);
            double min_net_dist = std::numeric_limits<double>::infinity();
            for (std::size_t j = 0; j < states.size(); ++j)
            {
                if (!states[j].placed || j == idx)
                {
                    continue;
                }
                for (std::size_t q = 0; q < footprints[j].pads.size(); ++q)
                {
                    if (footprints[j].pads[q].net_name == net)
                    {
                        const PcbPoint2D& op = states[j].world_pads[q];
                        const double d = std::abs(wp.x_mm - op.x_mm) + std::abs(wp.y_mm - op.y_mm);
                        min_net_dist = std::min(min_net_dist, d);
                    }
                }
            }
            if (std::isfinite(min_net_dist))
            {
                cost += 2.5 * min_net_dist;
            }
        }

        // Edge lock preference
        const auto el_it = edge_locks.find(fp.ref);
        if (el_it != edge_locks.end())
        {
            const PcbBox2DMm wbox = LocalToWorldCourtyard(fp, cx_mm, cy_mm, angle_deg, layer);
            const std::string e = ToLowerAsciiLocal(el_it->second.edge);
            if (e == "left")
            {
                cost += 12.0 * std::abs(wbox.min_x_mm - (bounds.min_x_mm + options.edge_margin_mm));
            }
            else if (e == "right")
            {
                cost += 12.0 * std::abs((bounds.max_x_mm - options.edge_margin_mm) - wbox.max_x_mm);
            }
            else if (e == "top")
            {
                cost += 12.0 * std::abs(wbox.min_y_mm - (bounds.min_y_mm + options.edge_margin_mm));
            }
            else if (e == "bottom")
            {
                cost += 12.0 * std::abs((bounds.max_y_mm - options.edge_margin_mm) - wbox.max_y_mm);
            }
        }

        // Near pin / ref preference
        const auto nr_it = near_reqs.find(fp.ref);
        if (nr_it != near_reqs.end())
        {
            for (const auto& nr : nr_it->second)
            {
                std::string tgt_ref;
                std::string tgt_pin;
                ParsePinTarget(nr.target, tgt_ref, tgt_pin);
                const auto idx_it = ref_to_idx.find(tgt_ref);
                if (idx_it == ref_to_idx.end() || !states[idx_it->second].placed)
                {
                    continue;
                }
                const std::size_t tidx = idx_it->second;
                double tx = states[tidx].pose.x_mm;
                double ty = states[tidx].pose.y_mm;
                std::string tgt_net;
                if (!tgt_pin.empty())
                {
                    for (std::size_t q = 0; q < footprints[tidx].pads.size(); ++q)
                    {
                        if (footprints[tidx].pads[q].pad_number == tgt_pin)
                        {
                            tx = states[tidx].world_pads[q].x_mm;
                            ty = states[tidx].world_pads[q].y_mm;
                            tgt_net = footprints[tidx].pads[q].net_name;
                            break;
                        }
                    }
                }
                const double d_center = std::hypot(cx_mm - tx, cy_mm - ty);
                double d_pad = d_center;
                bool has_pad_match = false;
                if (!tgt_net.empty() && !IsIgnoredNetName(tgt_net) && !IsGroundNetName(tgt_net))
                {
                    for (std::size_t p = 0; p < fp.pads.size(); ++p)
                    {
                        if (fp.pads[p].net_name == tgt_net)
                        {
                            const PcbPoint2D wp = LocalPadToWorld(fp.pads[p], cx_mm, cy_mm, angle_deg, layer);
                            const double dp = std::hypot(wp.x_mm - tx, wp.y_mm - ty);
                            if (!has_pad_match || dp < d_pad)
                            {
                                d_pad = dp;
                                has_pad_match = true;
                            }
                        }
                    }
                }
                const double d_thresh = has_pad_match ? std::min(d_center, d_pad) : d_center;
                const double d_smooth = has_pad_match ? (0.65 * d_pad + 0.35 * d_center) : d_center;
                if (d_thresh > nr.max_dist_mm)
                {
                    cost += 90.0 * (d_thresh - nr.max_dist_mm) + 4.5 * d_smooth;
                }
                else
                {
                    cost += 4.5 * d_smooth;
                }
            }
        }
        // Decoupling pad-level orientation reward in greedy pass
        for (const auto& dl : auto_decoupling_links)
        {
            if (dl.cap_idx != idx || !states[dl.ic_idx].placed) continue;
            const PcbPoint2D capPwr = LocalPadToWorld(fp.pads[dl.cap_pwr_pad], cx_mm, cy_mm, angle_deg, layer);
            const PcbPoint2D capGnd = LocalPadToWorld(fp.pads[dl.cap_gnd_pad], cx_mm, cy_mm, angle_deg, layer);
            const PcbPoint2D& icPad = states[dl.ic_idx].world_pads[dl.ic_pwr_pad];
            const double dPwr = std::hypot(capPwr.x_mm - icPad.x_mm, capPwr.y_mm - icPad.y_mm);
            const double dGnd = std::hypot(capGnd.x_mm - icPad.x_mm, capGnd.y_mm - icPad.y_mm);
            cost += 5.0 * dPwr + (dPwr > 2.4 ? 18.0 * (dPwr - 2.4) : 0.0);
            if (dGnd + 0.15 < dPwr)
            {
                cost += 22.0 * (dPwr - dGnd + 0.25);
            }
        }

        cost += 0.15 * std::hypot(cx_mm - anchor_x, cy_mm - anchor_y);
        const double norm_a = NormalizeAngleDeg(angle_deg);
        if (std::abs(norm_a) > 1e-3 && std::abs(norm_a - 90.0) > 1e-3)
        {
            cost += 0.08;
        }
        else if (std::abs(norm_a - 90.0) < 1e-3)
        {
            cost += 0.02;
        }
        return cost;
    };

    // Stage 1: Analytical Force-Directed Equilibrium Warm-Start
    // Computes global functional-module cluster positions before collision-free grid legalization.
    std::vector<PcbPoint2D> fd_pos(footprints.size(), {cx_board, cy_board});
    std::vector<double>     fd_radius(footprints.size(), 2.0);
    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        const PcbBox2DMm lb = EnsureNonDegenerateLocalCourtyard(footprints[i]);
        fd_radius[i] = 0.5 * std::hypot(lb.max_x_mm - lb.min_x_mm, lb.max_y_mm - lb.min_y_mm) + 0.6;
        if (states[i].placed)
        {
            fd_pos[i] = {states[i].pose.x_mm, states[i].pose.y_mm};
        }
        else
        {
            // Seed deterministic initial spread by role/edge so symmetrical hubs never collapse onto (cx, cy)
            const double angle = 2.0 * kPi * (static_cast<double>(i) / std::max<std::size_t>(1, footprints.size()));
            double ix = cx_board + 0.18 * (bounds.max_x_mm - bounds.min_x_mm) * std::cos(angle);
            double iy = cy_board + 0.18 * (bounds.max_y_mm - bounds.min_y_mm) * std::sin(angle);
            const auto el_it = edge_locks.find(footprints[i].ref);
            if (el_it != edge_locks.end())
            {
                const std::string e = ToLowerAsciiLocal(el_it->second.edge);
                if (e == "left")        { ix = bounds.min_x_mm + options.edge_margin_mm + fd_radius[i]; iy = cy_board; }
                else if (e == "right")  { ix = bounds.max_x_mm - options.edge_margin_mm - fd_radius[i]; iy = cy_board; }
                else if (e == "top")    { ix = cx_board; iy = bounds.min_y_mm + options.edge_margin_mm + fd_radius[i]; }
                else if (e == "bottom") { ix = cx_board; iy = bounds.max_y_mm - options.edge_margin_mm - fd_radius[i]; }
            }
            fd_pos[i] = {ix, iy};
        }
    }

    if (options.enable_hybrid_sa && movable.size() >= 2)
    {
        struct FdEdge { std::size_t a; std::size_t b; double weight; };
        std::vector<FdEdge> fdEdges;
        std::map<std::string, std::vector<std::size_t>> netToFps;
        for (std::size_t i = 0; i < footprints.size(); ++i)
        {
            if (footprints[i].is_board_only) continue;
            std::set<std::string> seenNet;
            for (const auto& pd : footprints[i].pads)
            {
                if (IsIgnoredNetName(pd.net_name) || IsGroundNetName(pd.net_name)) continue;
                if (seenNet.insert(pd.net_name).second)
                {
                    netToFps[pd.net_name].push_back(i);
                }
            }
        }
        for (const auto& [net, fps] : netToFps)
        {
            if (fps.size() < 2 || fps.size() > 12) continue;
            double w = IsSwitchingOrCriticalNetName(net) ? 4.5 : (IsPowerRailNetName(net) ? 2.4 : 1.5);
            w /= static_cast<double>(fps.size() - 1);
            for (std::size_t a = 0; a < fps.size(); ++a)
            {
                for (std::size_t b = a + 1; b < fps.size(); ++b)
                {
                    fdEdges.push_back({fps[a], fps[b], w});
                }
            }
        }
        for (const auto& [ref, nlist] : near_reqs)
        {
            auto itA = ref_to_idx.find(ref);
            if (itA == ref_to_idx.end()) continue;
            for (const auto& nr : nlist)
            {
                std::string tr, tp;
                ParsePinTarget(nr.target, tr, tp);
                auto itB = ref_to_idx.find(tr);
                if (itB != ref_to_idx.end() && itA->second != itB->second)
                {
                    fdEdges.push_back({itA->second, itB->second, 7.5});
                }
            }
        }

        const double bwSpan = std::max(8.0, bounds.max_x_mm - bounds.min_x_mm);
        const double bhSpan = std::max(8.0, bounds.max_y_mm - bounds.min_y_mm);
        const double kStep0 = 0.045;
        for (int iter = 0; iter < 60; ++iter)
        {
            std::vector<double> fx(footprints.size(), 0.0);
            std::vector<double> fy(footprints.size(), 0.0);
            // Spring attraction along shared nets & semantic affinities
            for (const auto& e : fdEdges)
            {
                const double dx = fd_pos[e.b].x_mm - fd_pos[e.a].x_mm;
                const double dy = fd_pos[e.b].y_mm - fd_pos[e.a].y_mm;
                fx[e.a] += e.weight * dx;
                fy[e.a] += e.weight * dy;
                fx[e.b] -= e.weight * dx;
                fy[e.b] -= e.weight * dy;
            }
            // Pairwise repulsion preventing module overlap
            for (std::size_t i = 0; i < footprints.size(); ++i)
            {
                if (footprints[i].is_board_only) continue;
                for (std::size_t j = i + 1; j < footprints.size(); ++j)
                {
                    if (footprints[j].is_board_only) continue;
                    double dx = fd_pos[i].x_mm - fd_pos[j].x_mm;
                    double dy = fd_pos[i].y_mm - fd_pos[j].y_mm;
                    const double d = std::hypot(dx, dy);
                    const double minD = fd_radius[i] + fd_radius[j] + options.courtyard_gap_mm * 0.5;
                    if (d < minD)
                    {
                        if (d < 1e-4) { dx = 0.1; dy = 0.05; }
                        const double inv = (d < 1e-4) ? 10.0 : (1.0 / d);
                        const double mag = 8.0 * (minD - d);
                        fx[i] += mag * dx * inv;
                        fy[i] += mag * dy * inv;
                        fx[j] -= mag * dx * inv;
                        fy[j] -= mag * dy * inv;
                    }
                }
                // Repel from mounting holes & violating height keepouts
                for (const auto& hole : hole_obstacles)
                {
                    const double dx = fd_pos[i].x_mm - hole.x_mm;
                    const double dy = fd_pos[i].y_mm - hole.y_mm;
                    const double d  = std::hypot(dx, dy);
                    const double minD = fd_radius[i] + 0.5 * (hole.box.max_x_mm - hole.box.min_x_mm) + 0.5;
                    if (d < minD && d > 1e-4)
                    {
                        const double mag = 14.0 * (minD - d) / d;
                        fx[i] += mag * dx;
                        fy[i] += mag * dy;
                    }
                }
                for (const auto& hk : options.height_keepouts)
                {
                    if (fp_heights[i] <= hk.max_height_mm + 1e-6) continue;
                    const double hcx = 0.5 * (hk.min_x_mm + hk.max_x_mm);
                    const double hcy = 0.5 * (hk.min_y_mm + hk.max_y_mm);
                    const double hrad = 0.5 * std::hypot(hk.max_x_mm - hk.min_x_mm, hk.max_y_mm - hk.min_y_mm) + fd_radius[i];
                    const double dx = fd_pos[i].x_mm - hcx;
                    const double dy = fd_pos[i].y_mm - hcy;
                    const double d  = std::hypot(dx, dy);
                    if (d < hrad)
                    {
                        const double inv = (d < 1e-4) ? 1.0 : (1.0 / d);
                        const double mag = 16.0 * (hrad - d);
                        fx[i] += mag * (d < 1e-4 ? 1.0 : dx * inv);
                        fy[i] += mag * (d < 1e-4 ? 0.0 : dy * inv);
                    }
                }
                // Edge-lock spring pull
                const auto el_it = edge_locks.find(footprints[i].ref);
                if (el_it != edge_locks.end())
                {
                    const std::string e = ToLowerAsciiLocal(el_it->second.edge);
                    if (e == "left")        fx[i] += 14.0 * ((bounds.min_x_mm + options.edge_margin_mm + fd_radius[i]) - fd_pos[i].x_mm);
                    else if (e == "right")  fx[i] += 14.0 * ((bounds.max_x_mm - options.edge_margin_mm - fd_radius[i]) - fd_pos[i].x_mm);
                    else if (e == "top")    fy[i] += 14.0 * ((bounds.min_y_mm + options.edge_margin_mm + fd_radius[i]) - fd_pos[i].y_mm);
                    else if (e == "bottom") fy[i] += 14.0 * ((bounds.max_y_mm - options.edge_margin_mm - fd_radius[i]) - fd_pos[i].y_mm);
                }
            }
            const double damp = kStep0 * (1.0 - 0.65 * (static_cast<double>(iter) / 60.0));
            const double maxMove = std::min(bwSpan, bhSpan) * 0.08;
            for (const std::size_t idx : movable)
            {
                const double mx = std::clamp(fx[idx] * damp, -maxMove, maxMove);
                const double my = std::clamp(fy[idx] * damp, -maxMove, maxMove);
                fd_pos[idx].x_mm = std::clamp(fd_pos[idx].x_mm + mx,
                                              bounds.min_x_mm + options.edge_margin_mm,
                                              bounds.max_x_mm - options.edge_margin_mm);
                fd_pos[idx].y_mm = std::clamp(fd_pos[idx].y_mm + my,
                                              bounds.min_y_mm + options.edge_margin_mm,
                                              bounds.max_y_mm - options.edge_margin_mm);
            }
        }
    }

    for (const std::size_t idx : movable)
    {
        const auto& fp = footprints[idx];
        const std::string layer = NormalizeSideLayerName(fp.cur_layer);

        // Determine candidate angles
        std::vector<double> candidate_angles;
        bool forced_angle = false;
        const auto el_it = edge_locks.find(fp.ref);
        if (el_it != edge_locks.end() && el_it->second.has_angle)
        {
            candidate_angles.push_back(NormalizeAngleDeg(el_it->second.angle_deg));
            forced_angle = true;
        }
        const auto nr_it = near_reqs.find(fp.ref);
        if (!forced_angle && nr_it != near_reqs.end())
        {
            for (const auto& nr : nr_it->second)
            {
                if (nr.has_angle)
                {
                    candidate_angles.push_back(NormalizeAngleDeg(nr.angle_deg));
                    forced_angle = true;
                    break;
                }
            }
        }
        if (!forced_angle)
        {
            const std::array<double, 4> base_angles = {NormalizeAngleDeg(fp.cur_angle_deg), 0.0, 90.0, 180.0};
            for (double a : base_angles)
            {
                const double na = NormalizeAngleDeg(a);
                if (std::find_if(candidate_angles.begin(), candidate_angles.end(),
                                 [na](double v) { return std::abs(v - na) < 1e-3; }) == candidate_angles.end())
                {
                    candidate_angles.push_back(na);
                }
            }
            if (std::find_if(candidate_angles.begin(), candidate_angles.end(),
                             [](double v) { return std::abs(v - 270.0) < 1e-3; }) == candidate_angles.end())
            {
                candidate_angles.push_back(270.0);
            }
        }

        // Compute ideal anchor (ax, ay) seeded by Stage 1 Force-Directed coordinates
        double anchor_x = options.enable_hybrid_sa ? fd_pos[idx].x_mm : cx_board;
        double anchor_y = options.enable_hybrid_sa ? fd_pos[idx].y_mm : cy_board;
        int anchor_weight = 0;

        if (nr_it != near_reqs.end())
        {
            double sx = 0.0;
            double sy = 0.0;
            for (const auto& nr : nr_it->second)
            {
                std::string tgt_ref;
                std::string tgt_pin;
                ParsePinTarget(nr.target, tgt_ref, tgt_pin);
                const auto idx_it = ref_to_idx.find(tgt_ref);
                if (idx_it != ref_to_idx.end() && states[idx_it->second].placed)
                {
                    const std::size_t tidx = idx_it->second;
                    double tx = states[tidx].pose.x_mm;
                    double ty = states[tidx].pose.y_mm;
                    if (!tgt_pin.empty())
                    {
                        for (std::size_t q = 0; q < footprints[tidx].pads.size(); ++q)
                        {
                            if (footprints[tidx].pads[q].pad_number == tgt_pin)
                            {
                                tx = states[tidx].world_pads[q].x_mm;
                                ty = states[tidx].world_pads[q].y_mm;
                                break;
                            }
                        }
                    }
                    sx += tx;
                    sy += ty;
                    ++anchor_weight;
                }
            }
            if (anchor_weight > 0)
            {
                anchor_x = sx / anchor_weight;
                anchor_y = sy / anchor_weight;
            }
        }

        if (anchor_weight == 0)
        {
            // Centroid of already-placed connected net pads
            double sx = 0.0;
            double sy = 0.0;
            int cnt = 0;
            for (const auto& p : fp.pads)
            {
                if (IsIgnoredNetName(p.net_name))
                {
                    continue;
                }
                for (std::size_t j = 0; j < states.size(); ++j)
                {
                    if (!states[j].placed || j == idx)
                    {
                        continue;
                    }
                    for (std::size_t q = 0; q < footprints[j].pads.size(); ++q)
                    {
                        if (footprints[j].pads[q].net_name == p.net_name)
                        {
                            sx += states[j].world_pads[q].x_mm;
                            sy += states[j].world_pads[q].y_mm;
                            ++cnt;
                        }
                    }
                }
            }
            if (cnt > 0)
            {
                anchor_x = sx / cnt;
                anchor_y = sy / cnt;
            }
        }

        if (el_it != edge_locks.end())
        {
            const std::string e = ToLowerAsciiLocal(el_it->second.edge);
            const PcbBox2DMm b0 = LocalToWorldCourtyard(fp, 0.0, 0.0, candidate_angles.front(), layer);
            if (e == "left")
            {
                anchor_x = bounds.min_x_mm + options.edge_margin_mm - b0.min_x_mm;
            }
            else if (e == "right")
            {
                anchor_x = bounds.max_x_mm - options.edge_margin_mm - b0.max_x_mm;
            }
            else if (e == "top")
            {
                anchor_y = bounds.min_y_mm + options.edge_margin_mm - b0.min_y_mm;
            }
            else if (e == "bottom")
            {
                anchor_y = bounds.max_y_mm - options.edge_margin_mm - b0.max_y_mm;
            }
        }

        double best_cost = std::numeric_limits<double>::infinity();
        double best_x = anchor_x;
        double best_y = anchor_y;
        double best_a = candidate_angles.front();
        bool found = false;

        auto search_with_margins = [&](double edge_m, double crtyd_g) -> bool
        {
            const double raw_search_step = std::max(step,
                std::max(bounds.max_x_mm - bounds.min_x_mm, bounds.max_y_mm - bounds.min_y_mm) / 140.0);
            const double search_step = std::max(1.0, std::round(raw_search_step / step)) * step;
            const int nx = static_cast<int>(std::ceil((bounds.max_x_mm - bounds.min_x_mm) / search_step)) + 1;
            const int ny = static_cast<int>(std::ceil((bounds.max_y_mm - bounds.min_y_mm) / search_step)) + 1;
            const double base_x = SnapToStep(anchor_x, bounds.min_x_mm, step);
            const double base_y = SnapToStep(anchor_y, bounds.min_y_mm, step);

            // Fast local spiral around anchor first, then coarse grid sweep over board
            std::vector<PcbPoint2D> candidates;
            candidates.reserve(static_cast<std::size_t>(nx * ny));
            const int local_r = 16;
            for (int dy = -local_r; dy <= local_r; ++dy)
            {
                for (int dx = -local_r; dx <= local_r; ++dx)
                {
                    const double px = base_x + dx * step;
                    const double py = base_y + dy * step;
                    if (px >= bounds.min_x_mm && px <= bounds.max_x_mm &&
                        py >= bounds.min_y_mm && py <= bounds.max_y_mm)
                    {
                        candidates.push_back({px, py});
                    }
                }
            }
            for (int iy = 0; iy <= ny; ++iy)
            {
                const double py = bounds.min_y_mm + iy * search_step;
                for (int ix = 0; ix <= nx; ++ix)
                {
                    const double px = bounds.min_x_mm + ix * search_step;
                    if (std::abs(px - base_x) > local_r * step || std::abs(py - base_y) > local_r * step)
                    {
                        candidates.push_back({px, py});
                    }
                }
            }

            for (double a : candidate_angles)
            {
                for (const auto& pt : candidates)
                {
                    if (!check_candidate_valid(idx, pt.x_mm, pt.y_mm, a, layer, edge_m, crtyd_g))
                    {
                        continue;
                    }
                    const double c = score_candidate(idx, pt.x_mm, pt.y_mm, a, layer, anchor_x, anchor_y);
                    if (c < best_cost)
                    {
                        best_cost = c;
                        best_x = pt.x_mm;
                        best_y = pt.y_mm;
                        best_a = a;
                        found = true;
                    }
                }
            }
            return found;
        };

        if (!search_with_margins(options.edge_margin_mm, options.courtyard_gap_mm))
        {
            if (search_with_margins(std::min(options.edge_margin_mm, 0.8), std::min(options.courtyard_gap_mm, 0.5)))
            {
                result.warnings.push_back("Footprint " + fp.ref + " required relaxed courtyard/edge margin to fit.");
            }
            else if (search_with_margins(0.3, 0.0))
            {
                result.warnings.push_back("Footprint " + fp.ref + " placed with zero extra courtyard gap.");
            }
            else
            {
                result.warnings.push_back("Footprint " + fp.ref + " could not find collision-free spot inside board; clamped to board interior.");
                best_x = std::clamp(anchor_x, bounds.min_x_mm + 2.0, bounds.max_x_mm - 2.0);
                best_y = std::clamp(anchor_y, bounds.min_y_mm + 2.0, bounds.max_y_mm - 2.0);
            }
        }

        commit_state(idx, best_x, best_y, best_a, layer);
    }

    // Helper: compute exact total non-GND HPWL & SA energy across all footprints
    struct SaNetLink
    {
        std::string                                        net_name;
        double                                             weight = 1.0;
        std::vector<std::pair<std::size_t, std::size_t>>   fp_pad_pairs;
    };
    std::vector<SaNetLink> sa_nets;
    {
        std::map<std::string, std::vector<std::pair<std::size_t, std::size_t>>> byNet;
        for (std::size_t i = 0; i < footprints.size(); ++i)
        {
            if (footprints[i].is_board_only) continue;
            for (std::size_t p = 0; p < footprints[i].pads.size(); ++p)
            {
                const std::string& nn = footprints[i].pads[p].net_name;
                if (IsIgnoredNetName(nn)) continue;
                byNet[nn].emplace_back(i, p);
            }
        }
        for (auto& [nn, list] : byNet)
        {
            if (list.size() < 2) continue;
            double w = 1.0;
            if (IsGroundNetName(nn)) w = 0.20;
            else if (IsSwitchingOrCriticalNetName(nn)) w = 3.5;
            else if (IsPowerRailNetName(nn)) w = 1.8;
            sa_nets.push_back({nn, w, std::move(list)});
        }
    }

    auto computeRawHpwl = [&](const std::vector<PlacedState>& curStates) -> double
    {
        double total = 0.0;
        for (const auto& sn : sa_nets)
        {
            double minx = 1e9, miny = 1e9, maxx = -1e9, maxy = -1e9;
            for (const auto& [fi, pi] : sn.fp_pad_pairs)
            {
                const PcbPoint2D& wp = curStates[fi].world_pads[pi];
                minx = std::min(minx, wp.x_mm);
                miny = std::min(miny, wp.y_mm);
                maxx = std::max(maxx, wp.x_mm);
                maxy = std::max(maxy, wp.y_mm);
            }
            total += (maxx - minx) + (maxy - miny);
        }
        return total;
    };

    auto computeSaEnergy = [&](const std::vector<PlacedState>& curStates) -> double
    {
        double e = 0.0;
        for (const auto& sn : sa_nets)
        {
            double minx = 1e9, miny = 1e9, maxx = -1e9, maxy = -1e9;
            for (const auto& [fi, pi] : sn.fp_pad_pairs)
            {
                const PcbPoint2D& wp = curStates[fi].world_pads[pi];
                minx = std::min(minx, wp.x_mm);
                miny = std::min(miny, wp.y_mm);
                maxx = std::max(maxx, wp.x_mm);
                maxy = std::max(maxy, wp.y_mm);
            }
            e += sn.weight * ((maxx - minx) + (maxy - miny));
        }
        // Explicit near_pin / near_ref constraints (enforced throughout SA with pad-level alignment!)
        for (const auto& [nref, nlist] : near_reqs)
        {
            auto itSrc = ref_to_idx.find(nref);
            if (itSrc == ref_to_idx.end()) continue;
            const std::size_t sidx = itSrc->second;
            for (const auto& nr : nlist)
            {
                std::string tgt_ref, tgt_pin;
                ParsePinTarget(nr.target, tgt_ref, tgt_pin);
                auto itTgt = ref_to_idx.find(tgt_ref);
                if (itTgt == ref_to_idx.end()) continue;
                const std::size_t tidx = itTgt->second;
                double tx = curStates[tidx].pose.x_mm;
                double ty = curStates[tidx].pose.y_mm;
                std::string tgt_net;
                if (!tgt_pin.empty())
                {
                    for (std::size_t q = 0; q < footprints[tidx].pads.size(); ++q)
                    {
                        if (footprints[tidx].pads[q].pad_number == tgt_pin)
                        {
                            tx      = curStates[tidx].world_pads[q].x_mm;
                            ty      = curStates[tidx].world_pads[q].y_mm;
                            tgt_net = footprints[tidx].pads[q].net_name;
                            break;
                        }
                    }
                }
                const double d_center = std::hypot(curStates[sidx].pose.x_mm - tx, curStates[sidx].pose.y_mm - ty);
                double d_pad = d_center;
                bool has_pad_match = false;
                if (!tgt_net.empty() && !IsIgnoredNetName(tgt_net) && !IsGroundNetName(tgt_net))
                {
                    for (std::size_t p = 0; p < footprints[sidx].pads.size(); ++p)
                    {
                        if (footprints[sidx].pads[p].net_name == tgt_net)
                        {
                            const double dp = std::hypot(curStates[sidx].world_pads[p].x_mm - tx,
                                                         curStates[sidx].world_pads[p].y_mm - ty);
                            if (!has_pad_match || dp < d_pad)
                            {
                                d_pad = dp;
                                has_pad_match = true;
                            }
                        }
                    }
                }
                const double d_thresh = has_pad_match ? std::min(d_center, d_pad) : d_center;
                const double d_smooth = has_pad_match ? (0.65 * d_pad + 0.35 * d_center) : d_center;
                e += 4.5 * d_smooth + (d_thresh > nr.max_dist_mm ? 90.0 * (d_thresh - nr.max_dist_mm) : 0.0);
            }
        }
        // Decoupling capacitor pad-level loop & anti-reverse orientation penalty
        for (const auto& dl : auto_decoupling_links)
        {
            const PcbPoint2D& capPwr = curStates[dl.cap_idx].world_pads[dl.cap_pwr_pad];
            const PcbPoint2D& capGnd = curStates[dl.cap_idx].world_pads[dl.cap_gnd_pad];
            const PcbPoint2D& icPad  = curStates[dl.ic_idx].world_pads[dl.ic_pwr_pad];
            const double dPwr = std::hypot(capPwr.x_mm - icPad.x_mm, capPwr.y_mm - icPad.y_mm);
            const double dGnd = std::hypot(capGnd.x_mm - icPad.x_mm, capGnd.y_mm - icPad.y_mm);
            e += 5.0 * dPwr + (dPwr > 2.4 ? 18.0 * (dPwr - 2.4) : 0.0);
            if (dGnd + 0.15 < dPwr)
            {
                e += 22.0 * (dPwr - dGnd + 0.25);
            }
        }
        // Crystal hugging MCU penalty
        for (const auto& [xtIdx, mcuIdx] : auto_crystal_links)
        {
            const double d = std::hypot(curStates[xtIdx].pose.x_mm - curStates[mcuIdx].pose.x_mm,
                                        curStates[xtIdx].pose.y_mm - curStates[mcuIdx].pose.y_mm);
            e += 3.0 * d + (d > 4.0 ? 15.0 * (d - 4.0) : 0.0);
        }
        // Edge-lock alignment penalty
        for (const auto& [eref, ec] : edge_locks)
        {
            auto it = ref_to_idx.find(eref);
            if (it == ref_to_idx.end()) continue;
            const PcbBox2DMm& wb = curStates[it->second].pose.world_crtyd_mm;
            const std::string ed = ToLowerAsciiLocal(ec.edge);
            if (ed == "left")        e += 12.0 * std::abs(wb.min_x_mm - (bounds.min_x_mm + options.edge_margin_mm));
            else if (ed == "right")  e += 12.0 * std::abs((bounds.max_x_mm - options.edge_margin_mm) - wb.max_x_mm);
            else if (ed == "top")    e += 12.0 * std::abs(wb.min_y_mm - (bounds.min_y_mm + options.edge_margin_mm));
            else if (ed == "bottom") e += 12.0 * std::abs((bounds.max_y_mm - options.edge_margin_mm) - wb.max_y_mm);
        }
        return e;
    };

    result.initial_wirelength_mm = computeRawHpwl(states);

    // Stage 2: Deterministic Seeded Simulated Annealing (Translation + 90° Rotation + Passive Swap)
    if (options.enable_hybrid_sa && movable.size() >= 2 && options.sa_iterations > 0)
    {
        std::mt19937_64 rng(options.random_seed);
        std::uniform_real_distribution<double> u01(0.0, 1.0);

        const double saEdgeM = std::min(options.edge_margin_mm, 1.2);
        const double saCrtydG = std::min(options.courtyard_gap_mm, 0.8);

        double curEnergy  = computeSaEnergy(states);
        double bestEnergy = curEnergy;
        std::vector<PlacedState> bestStates = states;

        const double tStart = 12.0;
        const double tEnd   = 0.12;
        const int    nIter  = std::clamp(options.sa_iterations, 100, 6000);

        // Precompute movable generic 2-pin passives eligible for swap moves
        // (skip parts bound to specific near_reqs pins so SA never swaps a pinned satellite out of its corridor)
        std::vector<std::size_t> swappablePassives;
        for (const std::size_t idx : movable)
        {
            if (footprints[idx].pads.size() == 2 &&
                edge_locks.count(footprints[idx].ref) == 0 &&
                near_reqs.count(footprints[idx].ref) == 0)
            {
                swappablePassives.push_back(idx);
            }
        }

        for (int iter = 0; iter < nIter; ++iter)
        {
            const double progress = static_cast<double>(iter) / static_cast<double>(nIter);
            const double temp     = tStart * std::pow(tEnd / tStart, progress);
            const double movePick = u01(rng);

            if (movePick < 0.15 && swappablePassives.size() >= 2)
            {
                // Move C: Swap centers of two movable 2-pin passives
                const std::size_t ia = swappablePassives[rng() % swappablePassives.size()];
                const std::size_t ib = swappablePassives[rng() % swappablePassives.size()];
                if (ia == ib || states[ia].pose.layer != states[ib].pose.layer) continue;

                const PlacedState savedA = states[ia];
                const PlacedState savedB = states[ib];
                states[ia].placed = false;
                states[ib].placed = false;
                if (check_candidate_valid(ia, savedB.pose.x_mm, savedB.pose.y_mm, savedA.pose.angle_deg, savedA.pose.layer, saEdgeM, saCrtydG))
                {
                    commit_state(ia, savedB.pose.x_mm, savedB.pose.y_mm, savedA.pose.angle_deg, savedA.pose.layer);
                    if (check_candidate_valid(ib, savedA.pose.x_mm, savedA.pose.y_mm, savedB.pose.angle_deg, savedB.pose.layer, saEdgeM, saCrtydG))
                    {
                        commit_state(ib, savedA.pose.x_mm, savedA.pose.y_mm, savedB.pose.angle_deg, savedB.pose.layer);
                        const double nextE = computeSaEnergy(states);
                        const double dE    = nextE - curEnergy;
                        if (dE <= 0.0 || u01(rng) < std::exp(-dE / std::max(1e-6, temp)))
                        {
                            curEnergy = nextE;
                            if (curEnergy < bestEnergy)
                            {
                                bestEnergy = curEnergy;
                                bestStates = states;
                            }
                            continue;
                        }
                    }
                }
                states[ia] = savedA;
                states[ib] = savedB;
                continue;
            }

            const std::size_t idx = movable[rng() % movable.size()];
            const PlacedState saved = states[idx];
            double nx = saved.pose.x_mm;
            double ny = saved.pose.y_mm;
            double na = saved.pose.angle_deg;

            const auto el_it = edge_locks.find(footprints[idx].ref);
            bool forcedAng = (el_it != edge_locks.end() && el_it->second.has_angle);
            const auto nrChk = near_reqs.find(footprints[idx].ref);
            if (!forcedAng && nrChk != near_reqs.end())
            {
                for (const auto& nr : nrChk->second)
                {
                    if (nr.has_angle) { forcedAng = true; break; }
                }
            }

            if (nrChk != near_reqs.end() && !nrChk->second.empty() && movePick < 0.30)
            {
                // Move D: Target-orbit jump for near_pin / near_ref satellites trapped on the far side of an IC
                const auto& nr = nrChk->second.front();
                std::string tr, tp;
                ParsePinTarget(nr.target, tr, tp);
                auto itT = ref_to_idx.find(tr);
                if (itT != ref_to_idx.end())
                {
                    double tx = states[itT->second].pose.x_mm;
                    double ty = states[itT->second].pose.y_mm;
                    if (!tp.empty())
                    {
                        for (std::size_t q = 0; q < footprints[itT->second].pads.size(); ++q)
                        {
                            if (footprints[itT->second].pads[q].pad_number == tp)
                            {
                                tx = states[itT->second].world_pads[q].x_mm;
                                ty = states[itT->second].world_pads[q].y_mm;
                                break;
                            }
                        }
                    }
                    const int orbitR = std::max(2, static_cast<int>(std::round(std::min(5.0, nr.max_dist_mm + 1.5) / step)));
                    const int odx = static_cast<int>(rng() % (2 * orbitR + 1)) - orbitR;
                    const int ody = static_cast<int>(rng() % (2 * orbitR + 1)) - orbitR;
                    nx = SnapToStep(tx + odx * step, bounds.min_x_mm, step);
                    ny = SnapToStep(ty + ody * step, bounds.min_y_mm, step);
                    if (!forcedAng)
                    {
                        static constexpr double kAngles[4] = {0.0, 90.0, 180.0, 270.0};
                        na = kAngles[rng() % 4];
                    }
                }
            }
            else if (movePick < 0.55 && !forcedAng)
            {
                // Move B: 90° rotation refinement (untwists diff-pairs & aligns decoupling/signal pads)
                static constexpr double kAngles[4] = {0.0, 90.0, 180.0, 270.0};
                na = kAngles[rng() % 4];
                if (std::abs(na - saved.pose.angle_deg) < 1e-3)
                {
                    na = NormalizeAngleDeg(saved.pose.angle_deg + 90.0);
                }
            }
            else
            {
                // Move A: Local grid translation step shrinking smoothly with temperature
                const int maxGridDelta = std::max(1, static_cast<int>(std::round(8.0 * (1.0 - 0.7 * progress))));
                const int dgx = static_cast<int>(rng() % (2 * maxGridDelta + 1)) - maxGridDelta;
                const int dgy = static_cast<int>(rng() % (2 * maxGridDelta + 1)) - maxGridDelta;
                if (dgx == 0 && dgy == 0) continue;
                nx = SnapToStep(saved.pose.x_mm + dgx * step, bounds.min_x_mm, step);
                ny = SnapToStep(saved.pose.y_mm + dgy * step, bounds.min_y_mm, step);
            }

            if (!check_candidate_valid(idx, nx, ny, na, saved.pose.layer, saEdgeM, saCrtydG))
            {
                continue;
            }
            commit_state(idx, nx, ny, na, saved.pose.layer);
            const double nextE = computeSaEnergy(states);
            const double dE    = nextE - curEnergy;
            if (dE <= 0.0 || u01(rng) < std::exp(-dE / std::max(1e-6, temp)))
            {
                curEnergy = nextE;
                if (curEnergy < bestEnergy)
                {
                    bestEnergy = curEnergy;
                    bestStates = states;
                }
            }
            else
            {
                states[idx] = saved;
            }
        }
        states = std::move(bestStates);
        curEnergy = computeSaEnergy(states);

        // Deterministic post-SA local-orbit polish for near_reqs / decoupling satellites
        // (eliminates random-sampling misses when an IC's adjacent edge opens up mid-SA).
        std::vector<std::size_t> polishIndices;
        for (const std::size_t idx : movable)
        {
            if (near_reqs.count(footprints[idx].ref) > 0)
            {
                polishIndices.push_back(idx);
            }
        }
        for (int pass = 0; pass < 2 && !polishIndices.empty(); ++pass)
        {
            bool anyImproved = false;
            for (const std::size_t idx : polishIndices)
            {
                const auto nrIt = near_reqs.find(footprints[idx].ref);
                if (nrIt == near_reqs.end() || nrIt->second.empty()) continue;
                const auto& nr = nrIt->second.front();
                std::string tr, tp;
                ParsePinTarget(nr.target, tr, tp);
                auto itT = ref_to_idx.find(tr);
                if (itT == ref_to_idx.end()) continue;
                double tx = states[itT->second].pose.x_mm;
                double ty = states[itT->second].pose.y_mm;
                if (!tp.empty())
                {
                    for (std::size_t q = 0; q < footprints[itT->second].pads.size(); ++q)
                    {
                        if (footprints[itT->second].pads[q].pad_number == tp)
                        {
                            tx = states[itT->second].world_pads[q].x_mm;
                            ty = states[itT->second].world_pads[q].y_mm;
                            break;
                        }
                    }
                }
                const auto el_it = edge_locks.find(footprints[idx].ref);
                bool forcedAng = (el_it != edge_locks.end() && el_it->second.has_angle);
                if (!forcedAng)
                {
                    for (const auto& r : nrIt->second)
                    {
                        if (r.has_angle) { forcedAng = true; break; }
                    }
                }
                const std::vector<double> angs = forcedAng
                    ? std::vector<double>{states[idx].pose.angle_deg}
                    : std::vector<double>{0.0, 90.0, 180.0, 270.0};

                const PlacedState saved = states[idx];
                double bestLocalE = curEnergy;
                PlacedState bestLocalState = saved;
                const int scanR = std::max(4, static_cast<int>(std::round(std::min(5.5, nr.max_dist_mm + 2.5) / step)));
                const double baseTx = SnapToStep(tx, bounds.min_x_mm, step);
                const double baseTy = SnapToStep(ty, bounds.min_y_mm, step);
                for (double ang : angs)
                {
                    for (int dy = -scanR; dy <= scanR; ++dy)
                    {
                        for (int dx = -scanR; dx <= scanR; ++dx)
                        {
                            const double px = baseTx + dx * step;
                            const double py = baseTy + dy * step;
                            if (!check_candidate_valid(idx, px, py, ang, saved.pose.layer, saEdgeM, saCrtydG))
                            {
                                continue;
                            }
                            commit_state(idx, px, py, ang, saved.pose.layer);
                            const double candE = computeSaEnergy(states);
                            if (candE < bestLocalE - 1e-6)
                            {
                                bestLocalE = candE;
                                bestLocalState = states[idx];
                                anyImproved = true;
                            }
                        }
                    }
                }
                states[idx] = bestLocalState;
                curEnergy   = bestLocalE;
            }
            if (!anyImproved) break;
        }
    }

    result.optimized_wirelength_mm = computeRawHpwl(states);
    double maxDecoupLoop = 0.0;
    for (const auto& dl : auto_decoupling_links)
    {
        const PcbPoint2D& capPwr = states[dl.cap_idx].world_pads[dl.cap_pwr_pad];
        const PcbPoint2D& icPad  = states[dl.ic_idx].world_pads[dl.ic_pwr_pad];
        const double d = std::hypot(capPwr.x_mm - icPad.x_mm, capPwr.y_mm - icPad.y_mm);
        maxDecoupLoop = std::max(maxDecoupLoop, d);
    }
    result.max_decoupling_loop_mm = maxDecoupLoop;

    // Emit crystal under-body routing keepout guides for all placed crystals
    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        if (!footprints[i].is_board_only && IsCrystalFootprint(footprints[i]))
        {
            const PcbBox2DMm& wb = states[i].pose.world_crtyd_mm;
            const double shrinkX = std::min(0.25, 0.20 * (wb.max_x_mm - wb.min_x_mm));
            const double shrinkY = std::min(0.25, 0.20 * (wb.max_y_mm - wb.min_y_mm));
            result.crystal_keepouts.push_back({
                wb.min_x_mm + shrinkX, wb.min_y_mm + shrinkY,
                wb.max_x_mm - shrinkX, wb.max_y_mm - shrinkY
            });
        }
    }

    result.placements.reserve(footprints.size());
    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        result.placements.push_back(states[i].pose);
    }
    return result;
}

PcbPlacementEvalResult EvaluatePcbPlacement(
    const PcbOutlineSpec& outline,
    const std::vector<PcbFootprintLayoutInput>& footprints,
    double edge_margin_mm,
    const std::vector<PcbHeightKeepoutSpec>& height_keepouts,
    const std::vector<PcbPlacementConstraintReq>& constraints)
{
    PcbPlacementEvalResult eval;
    const PcbOutlineGeometryResult bounds = BuildPcbOutlinePrimitives(outline);
    std::vector<PcbBox2DMm> world_boxes(footprints.size());
    std::vector<std::vector<PcbPoint2D>> world_pads(footprints.size());
    std::vector<bool> has_tht(footprints.size(), false);
    std::unordered_map<std::string, std::size_t> ref_to_idx;
    std::map<std::string, std::vector<PcbPoint2D>> net_pads;

    auto isBoardEdgeConnector = [](const PcbFootprintLayoutInput& fp) -> bool
    {
        return IsBoardEdgeConnectorFp(fp);
    };

    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        const auto& fp = footprints[i];
        ref_to_idx[fp.ref] = i;
        world_boxes[i] = LocalToWorldCourtyard(fp, fp.cur_x_mm, fp.cur_y_mm, fp.cur_angle_deg, fp.cur_layer);
        has_tht[i] = HasThtPad(fp);
        world_pads[i].resize(fp.pads.size());
        for (std::size_t p = 0; p < fp.pads.size(); ++p)
        {
            world_pads[i][p] = LocalPadToWorld(fp.pads[p], fp.cur_x_mm, fp.cur_y_mm, fp.cur_angle_deg, fp.cur_layer);
        }
        const double req_margin = fp.is_board_only ? 0.0 : edge_margin_mm;
        if (!IsBoxInsidePcbOutline(world_boxes[i].min_x_mm, world_boxes[i].min_y_mm,
                                   world_boxes[i].max_x_mm, world_boxes[i].max_y_mm,
                                   outline, req_margin))
        {
            bool allowConnectorOverhang = false;
            if (!fp.is_board_only && isBoardEdgeConnector(fp) && !fp.pads.empty())
            {
                bool allCopperPadsInside = true;
                int  copperPadCount      = 0;
                for (std::size_t p = 0; p < fp.pads.size(); ++p)
                {
                    if (fp.pads[p].is_npth)
                    {
                        continue;
                    }
                    ++copperPadCount;
                    const PcbPoint2D& wp = world_pads[i][p];
                    if (!IsPointInsidePcbOutline(wp.x_mm, wp.y_mm, outline, 0.0))
                    {
                        allCopperPadsInside = false;
                        break;
                    }
                }
                if (copperPadCount > 0 && allCopperPadsInside)
                {
                    allowConnectorOverhang = true;
                }
            }
            if (!allowConnectorOverhang)
            {
                eval.out_of_board_refs.push_back(fp.ref);
            }
        }
        // Check against height-restricted structural keepout zones
        if (!fp.is_board_only && !height_keepouts.empty())
        {
            const double fpH = (fp.height_mm > 0.01) ? fp.height_mm : InferFootprintHeightMm(fp.ref, fp.fpid);
            const std::string fpSide = NormalizeSideLayerName(fp.cur_layer);
            for (const auto& hk : height_keepouts)
            {
                if (fpH <= hk.max_height_mm + 1e-6) continue;
                if (!hk.layer.empty() && NormalizeSideLayerName(hk.layer) != fpSide) continue;
                const PcbBox2DMm hbox{
                    std::min(hk.min_x_mm, hk.max_x_mm),
                    std::min(hk.min_y_mm, hk.max_y_mm),
                    std::max(hk.min_x_mm, hk.max_x_mm),
                    std::max(hk.min_y_mm, hk.max_y_mm)
                };
                if (ComputeBoxOverlapArea(world_boxes[i], hbox, 0.0) > 0.0)
                {
                    eval.height_keepout_violations.push_back(fp.ref);
                    break;
                }
            }
        }
        for (std::size_t p = 0; p < fp.pads.size(); ++p)
        {
            if (IsIgnoredNetName(fp.pads[p].net_name))
            {
                continue;
            }
            net_pads[fp.pads[p].net_name].push_back(world_pads[i][p]);
        }
    }

    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        for (std::size_t j = i + 1; j < footprints.size(); ++j)
        {
            const bool a_hole = footprints[i].is_board_only;
            const bool b_hole = footprints[j].is_board_only;
            if (a_hole && b_hole)
            {
                continue;
            }
            if (a_hole || b_hole)
            {
                const double ov = ComputeBoxOverlapArea(world_boxes[i], world_boxes[j], 0.0);
                if (ov > 0.0)
                {
                    eval.hole_courtyard_collisions.push_back({footprints[i].ref, footprints[j].ref, ov});
                }
                continue;
            }
            const bool same_layer = (NormalizeLayerName(footprints[i].cur_layer) ==
                                     NormalizeLayerName(footprints[j].cur_layer)) ||
                                    has_tht[i] || has_tht[j];
            if (!same_layer)
            {
                continue;
            }
            const double ov = ComputeBoxOverlapArea(world_boxes[i], world_boxes[j], 0.0);
            if (ov > 0.0)
            {
                eval.courtyard_collisions.push_back({footprints[i].ref, footprints[j].ref, ov});
            }
        }
        // Check against outline-defined mounting holes
        if (!footprints[i].is_board_only)
        {
            for (std::size_t h = 0; h < outline.mounting_holes.size(); ++h)
            {
                const auto& mh = outline.mounting_holes[h];
                const double r = 0.5 * std::max({mh.pad_diameter_mm, mh.drill_mm, 2.0}) + 0.5;
                const PcbBox2DMm hbox{mh.x_mm - r, mh.y_mm - r, mh.x_mm + r, mh.y_mm + r};
                const double ov = ComputeBoxOverlapArea(world_boxes[i], hbox, 0.0);
                if (ov > 0.0)
                {
                    const std::string hname = mh.ref.empty() ? ("Hole#" + std::to_string(h + 1)) : mh.ref;
                    eval.hole_courtyard_collisions.push_back({footprints[i].ref, hname, ov});
                }
            }
        }
    }

    // Evaluate explicit placement constraints (near_pin / near_ref / edge_lock / keepout)
    for (const auto& c : constraints)
    {
        const std::string t = ToLowerAsciiLocal(c.type);
        if (t == "keepout")
        {
            const PcbBox2DMm kb{
                std::min(c.min_x_mm, c.max_x_mm),
                std::min(c.min_y_mm, c.max_y_mm),
                std::max(c.min_x_mm, c.max_x_mm),
                std::max(c.min_y_mm, c.max_y_mm)
            };
            for (std::size_t i = 0; i < footprints.size(); ++i)
            {
                if (footprints[i].is_board_only) continue;
                if (!c.ref.empty() && footprints[i].ref != c.ref) continue;
                const double ov = ComputeBoxOverlapArea(world_boxes[i], kb, 0.0);
                if (ov > 0.0)
                {
                    eval.constraint_violations.push_back({
                        "keepout", footprints[i].ref, "", ov, 0.0,
                        "Footprint overlaps explicit keepout region"
                    });
                }
            }
        }
        else if (t == "edge_lock" && !c.ref.empty())
        {
            auto it = ref_to_idx.find(c.ref);
            if (it == ref_to_idx.end()) continue;
            const PcbBox2DMm& wb = world_boxes[it->second];
            const std::string ed = ToLowerAsciiLocal(c.edge);
            double edgeDist = 0.0;
            if (ed == "left")        edgeDist = std::max(0.0, wb.min_x_mm - bounds.min_x_mm);
            else if (ed == "right")  edgeDist = std::max(0.0, bounds.max_x_mm - wb.max_x_mm);
            else if (ed == "top")    edgeDist = std::max(0.0, wb.min_y_mm - bounds.min_y_mm);
            else if (ed == "bottom") edgeDist = std::max(0.0, bounds.max_y_mm - wb.max_y_mm);
            const double limit = edge_margin_mm + 2.5;
            if (edgeDist > limit)
            {
                eval.constraint_violations.push_back({
                    "edge_lock", c.ref, c.edge, edgeDist, limit,
                    "Edge-locked component is too far from locked board edge"
                });
            }
        }
        else if ((t == "near_pin" || t == "near_ref") && !c.ref.empty())
        {
            auto itSrc = ref_to_idx.find(c.ref);
            if (itSrc == ref_to_idx.end()) continue;
            std::string tgt_ref;
            std::string tgt_pin;
            ParsePinTarget(c.target, tgt_ref, tgt_pin);
            auto itTgt = ref_to_idx.find(tgt_ref);
            if (itTgt == ref_to_idx.end()) continue;
            const std::size_t sidx = itSrc->second;
            const std::size_t tidx = itTgt->second;
            double tx = footprints[tidx].cur_x_mm;
            double ty = footprints[tidx].cur_y_mm;
            std::string tgt_net;
            if (!tgt_pin.empty())
            {
                for (std::size_t q = 0; q < footprints[tidx].pads.size(); ++q)
                {
                    if (footprints[tidx].pads[q].pad_number == tgt_pin)
                    {
                        tx      = world_pads[tidx][q].x_mm;
                        ty      = world_pads[tidx][q].y_mm;
                        tgt_net = footprints[tidx].pads[q].net_name;
                        break;
                    }
                }
            }
            const double d_center = std::hypot(footprints[sidx].cur_x_mm - tx, footprints[sidx].cur_y_mm - ty);
            double d_check = d_center;
            if (!tgt_net.empty() && !IsIgnoredNetName(tgt_net) && !IsGroundNetName(tgt_net))
            {
                for (std::size_t p = 0; p < footprints[sidx].pads.size(); ++p)
                {
                    if (footprints[sidx].pads[p].net_name == tgt_net)
                    {
                        const double dp = std::hypot(world_pads[sidx][p].x_mm - tx, world_pads[sidx][p].y_mm - ty);
                        d_check = std::min(d_check, dp);
                    }
                }
            }
            if (d_check > c.max_dist_mm + 0.05)
            {
                eval.constraint_violations.push_back({
                    t, c.ref, c.target, d_check, c.max_dist_mm,
                    "Component exceeds near constraint distance limit"
                });
            }
        }
    }

    // Evaluate decoupling capacitor pad-level distance and orientation relative to paired IC power pin
    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        const auto& fp = footprints[i];
        if (fp.is_board_only || fp.pads.size() != 2 || !IsCapacitorRefLocal(fp.ref)) continue;
        int pwrPadIdx = -1;
        int gndPadIdx = -1;
        std::string pwrNet;
        for (int p = 0; p < 2; ++p)
        {
            const std::string& nn = fp.pads[static_cast<std::size_t>(p)].net_name;
            if (IsGroundNetName(nn))
            {
                gndPadIdx = p;
            }
            else if (IsPowerRailNetName(nn))
            {
                pwrPadIdx = p;
                pwrNet    = nn;
            }
        }
        if (pwrPadIdx < 0 || gndPadIdx < 0 || pwrNet.empty())
        {
            continue;
        }
        std::size_t bestIc  = footprints.size();
        std::size_t bestPad = 0;
        double      bestD   = std::numeric_limits<double>::infinity();
        const PcbPoint2D& capPwrPt = world_pads[i][static_cast<std::size_t>(pwrPadIdx)];
        const PcbPoint2D& capGndPt = world_pads[i][static_cast<std::size_t>(gndPadIdx)];
        for (std::size_t j = 0; j < footprints.size(); ++j)
        {
            if (j == i || footprints[j].is_board_only || !IsIcHubFootprint(footprints[j])) continue;
            for (std::size_t q = 0; q < footprints[j].pads.size(); ++q)
            {
                if (footprints[j].pads[q].net_name == pwrNet)
                {
                    const double d = std::hypot(capPwrPt.x_mm - world_pads[j][q].x_mm,
                                                capPwrPt.y_mm - world_pads[j][q].y_mm);
                    if (d < bestD)
                    {
                        bestD   = d;
                        bestIc  = j;
                        bestPad = q;
                    }
                }
            }
        }
        if (bestIc < footprints.size())
        {
            ++eval.decoupling_cap_count;
            eval.max_decoupling_pad_dist_mm = std::max(eval.max_decoupling_pad_dist_mm, bestD);
            const PcbPoint2D& icPadPt = world_pads[bestIc][bestPad];
            const double d_gnd = std::hypot(capGndPt.x_mm - icPadPt.x_mm, capGndPt.y_mm - icPadPt.y_mm);
            if (d_gnd + 0.15 < bestD)
            {
                ++eval.decoupling_reversed_count;
                eval.decoupling_reversed_refs.push_back(fp.ref);
            }
        }
    }

    // Evaluate outward orientation of directional edge connectors against nearest Edge.Cuts inward normal
    for (std::size_t i = 0; i < footprints.size(); ++i)
    {
        const auto& fp = footprints[i];
        if (fp.is_board_only || !IsBoardEdgeConnectorFp(fp) || fp.pads.empty()) continue;

        const PcbBox2DMm lbox = EnsureNonDegenerateLocalCourtyard(fp);
        const double lcx = 0.5 * (lbox.min_x_mm + lbox.max_x_mm);
        const double lcy = 0.5 * (lbox.min_y_mm + lbox.max_y_mm);
        double pxSum = 0.0, pySum = 0.0;
        int pCnt = 0;
        for (const auto& pd : fp.pads)
        {
            if (pd.is_npth) continue;
            pxSum += pd.local_x_mm;
            pySum += pd.local_y_mm;
            ++pCnt;
        }
        if (pCnt == 0) continue;
        double dxLoc = (pxSum / static_cast<double>(pCnt)) - lcx;
        double dyLoc = (pySum / static_cast<double>(pCnt)) - lcy;
        if (std::hypot(dxLoc, dyLoc) < 0.25) continue;  // Symmetric connector (e.g. vertical pin header)

        if (NormalizeSideLayerName(fp.cur_layer) == "B.Cu") dxLoc = -dxLoc;
        const PcbPoint2D vWorld = RotatePcbOffsetMm(dxLoc, dyLoc, fp.cur_angle_deg);
        const double vLen = std::hypot(vWorld.x_mm, vWorld.y_mm);
        if (vLen < 1e-6) continue;

        const double bw = world_boxes[i].max_x_mm - world_boxes[i].min_x_mm;
        const double bh = world_boxes[i].max_y_mm - world_boxes[i].min_y_mm;
        double bestEdgeD2 = std::numeric_limits<double>::infinity();
        double inNx = 0.0, inNy = 0.0;
        bool hasEdgeNormal = false;

        for (const auto& seg : bounds.segments)
        {
            const double vx = seg.x2_mm - seg.x1_mm;
            const double vy = seg.y2_mm - seg.y1_mm;
            const double segL = std::hypot(vx, vy);
            if (segL < 1e-4) continue;
            const double t = std::clamp(((fp.cur_x_mm - seg.x1_mm) * vx + (fp.cur_y_mm - seg.y1_mm) * vy) / (segL * segL), 0.0, 1.0);
            const double qx = seg.x1_mm + t * vx;
            const double qy = seg.y1_mm + t * vy;
            const double d2 = DistSq(fp.cur_x_mm, fp.cur_y_mm, qx, qy);
            if (d2 < bestEdgeD2)
            {
                const double n1x = -vy / segL;
                const double n1y =  vx / segL;
                const bool n1In = IsPointInsidePcbOutline(qx + n1x * 0.25, qy + n1y * 0.25, outline, 0.0);
                const bool n2In = IsPointInsidePcbOutline(qx - n1x * 0.25, qy - n1y * 0.25, outline, 0.0);
                if (n1In != n2In)
                {
                    bestEdgeD2 = d2;
                    inNx = n1In ? n1x : -n1x;
                    inNy = n1In ? n1y : -n1y;
                    hasEdgeNormal = true;
                }
            }
        }

        if (hasEdgeNormal && std::sqrt(bestEdgeD2) <= 0.5 * std::max(bw, bh) + 4.5)
        {
            const double dot = (vWorld.x_mm * inNx + vWorld.y_mm * inNy) / vLen;
            if (dot < 0.35)
            {
                eval.misaligned_connector_refs.push_back(fp.ref);
            }
        }
    }

    // Prim MST wirelength per net + rat's-nest crossing count across distinct non-GND nets
    struct MstSeg
    {
        std::string net;
        double x1, y1, x2, y2;
    };
    std::vector<MstSeg> mst_segs;

    for (const auto& [net, pts] : net_pads)
    {
        if (pts.size() < 2)
        {
            continue;
        }
        const std::size_t k = pts.size();
        std::vector<bool> in_tree(k, false);
        std::vector<double> best_d(k, std::numeric_limits<double>::infinity());
        std::vector<std::size_t> parent_pt(k, 0);
        best_d[0] = 0.0;
        double total = 0.0;
        const bool trackCrossing = !IsGroundNetName(net);
        for (std::size_t iter = 0; iter < k; ++iter)
        {
            std::size_t u = k;
            for (std::size_t v = 0; v < k; ++v)
            {
                if (!in_tree[v] && (u == k || best_d[v] < best_d[u]))
                {
                    u = v;
                }
            }
            if (u == k)
            {
                break;
            }
            in_tree[u] = true;
            total += best_d[u];
            if (trackCrossing && iter > 0)
            {
                const PcbPoint2D& pa = pts[parent_pt[u]];
                const PcbPoint2D& pb = pts[u];
                if (DistSq(pa.x_mm, pa.y_mm, pb.x_mm, pb.y_mm) > 1e-4)
                {
                    mst_segs.push_back({net, pa.x_mm, pa.y_mm, pb.x_mm, pb.y_mm});
                }
            }
            for (std::size_t v = 0; v < k; ++v)
            {
                if (!in_tree[v])
                {
                    const double d = std::abs(pts[u].x_mm - pts[v].x_mm) + std::abs(pts[u].y_mm - pts[v].y_mm);
                    if (d < best_d[v])
                    {
                        best_d[v] = d;
                        parent_pt[v] = u;
                    }
                }
            }
        }
        eval.net_wirelengths_mm.emplace_back(net, total);
        eval.total_manhattan_wirelength_mm += total;
    }

    for (std::size_t a = 0; a < mst_segs.size(); ++a)
    {
        const auto& sa = mst_segs[a];
        for (std::size_t b = a + 1; b < mst_segs.size(); ++b)
        {
            const auto& sb = mst_segs[b];
            if (sa.net == sb.net) continue;
            if (std::max(sa.x1, sa.x2) <= std::min(sb.x1, sb.x2) ||
                std::max(sb.x1, sb.x2) <= std::min(sa.x1, sa.x2) ||
                std::max(sa.y1, sa.y2) <= std::min(sb.y1, sb.y2) ||
                std::max(sb.y1, sb.y2) <= std::min(sa.y1, sa.y2))
            {
                continue;
            }
            const double o1 = Orient2D(sa.x1, sa.y1, sa.x2, sa.y2, sb.x1, sb.y1);
            const double o2 = Orient2D(sa.x1, sa.y1, sa.x2, sa.y2, sb.x2, sb.y2);
            const double o3 = Orient2D(sb.x1, sb.y1, sb.x2, sb.y2, sa.x1, sa.y1);
            const double o4 = Orient2D(sb.x1, sb.y1, sb.x2, sb.y2, sa.x2, sa.y2);
            if (((o1 > 1e-6 && o2 < -1e-6) || (o1 < -1e-6 && o2 > 1e-6)) &&
                ((o3 > 1e-6 && o4 < -1e-6) || (o3 < -1e-6 && o4 > 1e-6)))
            {
                ++eval.estimated_ratsnest_crossings;
            }
        }
    }
    return eval;
}

}  // namespace lixteen::agent
