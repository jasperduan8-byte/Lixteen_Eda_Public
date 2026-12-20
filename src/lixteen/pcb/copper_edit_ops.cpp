#include "lixteen/pcb/copper_edit_ops.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace lixteen::pcb
{

namespace
{

constexpr double kPi = 3.14159265358979323846;

double dist2(const Point2Mm& a, const Point2Mm& b)
{
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    return dx * dx + dy * dy;
}

double dist(const Point2Mm& a, const Point2Mm& b)
{
    return std::sqrt(dist2(a, b));
}

struct BoundaryProjection
{
    int      edgeIndex = -1;
    double   tOnEdge   = 0.0; // [0, 1]
    double   arcDist   = 0.0; // distance along perimeter from vertex 0
    double   perpDist  = 1e18;
    Point2Mm projected;
};

std::vector<double> buildCumulativeLengths(const std::vector<Point2Mm>& aPoly)
{
    std::vector<double> cum(aPoly.size() + 1, 0.0);
    for (size_t i = 0; i < aPoly.size(); ++i)
    {
        const Point2Mm& p0 = aPoly[i];
        const Point2Mm& p1 = aPoly[(i + 1) % aPoly.size()];
        cum[i + 1]         = cum[i] + dist(p0, p1);
    }
    return cum;
}

BoundaryProjection projectOntoBoundary(const std::vector<Point2Mm>& aPoly,
                                       const std::vector<double>&   aCum,
                                       const Point2Mm&              aPt)
{
    BoundaryProjection best;
    const size_t       n = aPoly.size();
    for (size_t i = 0; i < n; ++i)
    {
        const Point2Mm& a  = aPoly[i];
        const Point2Mm& b  = aPoly[(i + 1) % n];
        const double    vx = b.x - a.x;
        const double    vy = b.y - a.y;
        const double    l2 = vx * vx + vy * vy;
        double          t  = 0.0;
        if (l2 > 1e-12)
        {
            t = ((aPt.x - a.x) * vx + (aPt.y - a.y) * vy) / l2;
            t = std::clamp(t, 0.0, 1.0);
        }
        const Point2Mm pr{a.x + t * vx, a.y + t * vy};
        const double   d = dist(aPt, pr);
        if (d < best.perpDist)
        {
            best.perpDist  = d;
            best.edgeIndex = static_cast<int>(i);
            best.tOnEdge   = t;
            best.projected = pr;
            best.arcDist   = aCum[i] + t * std::sqrt(l2);
        }
    }
    return best;
}

// Extract forward perimeter polyline from projection A to projection B along polygon winding.
std::vector<Point2Mm> extractForwardArc(const std::vector<Point2Mm>& aPoly,
                                        const BoundaryProjection&    aFrom,
                                        const BoundaryProjection&    aTo)
{
    std::vector<Point2Mm> pts;
    const size_t          n = aPoly.size();
    pts.push_back(aFrom.projected);

    if (aFrom.edgeIndex == aTo.edgeIndex && aFrom.tOnEdge <= aTo.tOnEdge)
    {
        pts.push_back(aTo.projected);
        return pts;
    }

    size_t idx = (static_cast<size_t>(aFrom.edgeIndex) + 1) % n;
    size_t guard = 0;
    while (guard <= n)
    {
        pts.push_back(aPoly[idx]);
        if (static_cast<int>(idx) == aTo.edgeIndex)
            break;
        idx = (idx + 1) % n;
        ++guard;
    }
    pts.push_back(aTo.projected);
    return pts;
}

std::vector<Point2Mm> cleanPolygon(const std::vector<Point2Mm>& aPts)
{
    std::vector<Point2Mm> out;
    out.reserve(aPts.size());
    for (const auto& p : aPts)
    {
        if (out.empty() || dist(out.back(), p) > 1e-4)
            out.push_back(p);
    }
    while (out.size() > 2 && dist(out.front(), out.back()) <= 1e-4)
        out.pop_back();

    // Remove strictly collinear intermediate points
    if (out.size() >= 4)
    {
        std::vector<Point2Mm> simp;
        const size_t          n = out.size();
        for (size_t i = 0; i < n; ++i)
        {
            const Point2Mm& prev = out[(i + n - 1) % n];
            const Point2Mm& cur  = out[i];
            const Point2Mm& next = out[(i + 1) % n];
            const double    ux = cur.x - prev.x, uy = cur.y - prev.y;
            const double    vx = next.x - cur.x, vy = next.y - cur.y;
            const double    lu = std::hypot(ux, uy);
            const double    lv = std::hypot(vx, vy);
            if (lu < 1e-5 || lv < 1e-5)
                continue;
            const double cross = std::fabs(ux * vy - uy * vx) / (lu * lv);
            const double dot   = (ux * vx + uy * vy) / (lu * lv);
            if (cross < 1e-4 && dot > 0.999)
                continue;
            simp.push_back(cur);
        }
        if (simp.size() >= 3)
            return simp;
    }
    return out;
}

}  // namespace

double ComputePolygonSignedAreaMm2(const std::vector<Point2Mm>& aPoly)
{
    if (aPoly.size() < 3)
        return 0.0;
    double area2 = 0.0;
    const size_t n = aPoly.size();
    for (size_t i = 0; i < n; ++i)
    {
        const Point2Mm& p0 = aPoly[i];
        const Point2Mm& p1 = aPoly[(i + 1) % n];
        area2 += (p0.x * p1.y - p1.x * p0.y);
    }
    return 0.5 * area2;
}

BoundaryReshapeResult ReshapePolygonByBoundaryDetour(const std::vector<Point2Mm>& aPoly,
                                                     const std::vector<Point2Mm>& aDetour,
                                                     double                       aEndpointSnapTolMm)
{
    BoundaryReshapeResult res;
    if (aPoly.size() < 3 || aDetour.size() < 2)
        return res;

    const std::vector<double> cum   = buildCumulativeLengths(aPoly);
    const double              perim = cum.back();
    if (perim < 1e-4)
        return res;

    const BoundaryProjection pStart = projectOntoBoundary(aPoly, cum, aDetour.front());
    const BoundaryProjection pEnd   = projectOntoBoundary(aPoly, cum, aDetour.back());

    if (pStart.edgeIndex < 0 || pEnd.edgeIndex < 0)
        return res;
    if (aEndpointSnapTolMm > 0.0 &&
        (pStart.perpDist > aEndpointSnapTolMm || pEnd.perpDist > aEndpointSnapTolMm))
        return res;
    if (dist(pStart.projected, pEnd.projected) < 1e-3)
        return res;

    // Two arcs along the original boundary between pStart and pEnd:
    // Forward arc: pStart -> pEnd, Backward arc: pEnd -> pStart
    double fwdLen = pEnd.arcDist - pStart.arcDist;
    if (fwdLen < 0.0)
        fwdLen += perim;
    const double bwdLen = perim - fwdLen;

    // Allegro unified rule: replace the SHORTER original boundary arc with the user's detour,
    // keeping the LONGER original boundary arc intact!
    std::vector<Point2Mm> combined;
    if (fwdLen <= bwdLen)
    {
        // Keep backward arc (pEnd -> pStart) + detour (pStart -> pEnd)
        const auto keepArc = extractForwardArc(aPoly, pEnd, pStart);
        combined.insert(combined.end(), keepArc.begin(), keepArc.end());
        for (size_t i = 1; i + 1 < aDetour.size(); ++i)
            combined.push_back(aDetour[i]);
    }
    else
    {
        // Keep forward arc (pStart -> pEnd) + reversed detour (pEnd -> pStart)
        const auto keepArc = extractForwardArc(aPoly, pStart, pEnd);
        combined.insert(combined.end(), keepArc.begin(), keepArc.end());
        for (size_t i = aDetour.size() - 1; i >= 2; --i)
            combined.push_back(aDetour[i - 1]);
    }

    combined = cleanPolygon(combined);
    if (combined.size() < 3)
        return res;

    const double origAbsArea = std::fabs(ComputePolygonSignedAreaMm2(aPoly));
    const double newAbsArea  = std::fabs(ComputePolygonSignedAreaMm2(combined));
    if (newAbsArea < 1e-4)
        return res;

    // Preserve original winding sign
    if (ComputePolygonSignedAreaMm2(aPoly) * ComputePolygonSignedAreaMm2(combined) < 0.0)
        std::reverse(combined.begin(), combined.end());

    res.ok           = true;
    res.polygon      = std::move(combined);
    res.is_extension = (newAbsArea > origAbsArea);
    return res;
}

std::vector<Point2Mm> BuildSliceCutRibbon(const std::vector<Point2Mm>& aCutLine,
                                          double                       aGapMm,
                                          double                       aEndExtendMm)
{
    if (aCutLine.size() < 2)
        return {};

    // Deduplicate input points
    std::vector<Point2Mm> line;
    for (const auto& p : aCutLine)
    {
        if (line.empty() || dist(line.back(), p) > 1e-4)
            line.push_back(p);
    }
    if (line.size() < 2)
        return {};

    const double halfW = std::max(0.02, 0.5 * aGapMm);
    const double ext   = std::max(0.0, aEndExtendMm);

    // Extend first and last endpoints outward so the ribbon cuts cleanly across outer edges
    if (ext > 0.0)
    {
        const double d0 = dist(line[0], line[1]);
        if (d0 > 1e-6)
        {
            line[0].x -= (line[1].x - line[0].x) / d0 * ext;
            line[0].y -= (line[1].y - line[0].y) / d0 * ext;
        }
        const size_t m  = line.size();
        const double d1 = dist(line[m - 2], line[m - 1]);
        if (d1 > 1e-6)
        {
            line[m - 1].x += (line[m - 1].x - line[m - 2].x) / d1 * ext;
            line[m - 1].y += (line[m - 1].y - line[m - 2].y) / d1 * ext;
        }
    }

    std::vector<Point2Mm> leftSide, rightSide;
    const size_t          n = line.size();
    for (size_t i = 0; i < n; ++i)
    {
        Point2Mm normal{0.0, 1.0};
        if (i == 0)
        {
            const double dx = line[1].x - line[0].x, dy = line[1].y - line[0].y;
            const double l = std::hypot(dx, dy);
            if (l > 1e-9) normal = {-dy / l, dx / l};
        }
        else if (i + 1 == n)
        {
            const double dx = line[i].x - line[i - 1].x, dy = line[i].y - line[i - 1].y;
            const double l = std::hypot(dx, dy);
            if (l > 1e-9) normal = {-dy / l, dx / l};
        }
        else
        {
            double dx1 = line[i].x - line[i - 1].x, dy1 = line[i].y - line[i - 1].y;
            double l1 = std::hypot(dx1, dy1);
            double dx2 = line[i + 1].x - line[i].x, dy2 = line[i + 1].y - line[i].y;
            double l2 = std::hypot(dx2, dy2);
            if (l1 > 1e-9 && l2 > 1e-9)
            {
                const double n1x = -dy1 / l1, n1y = dx1 / l1;
                const double n2x = -dy2 / l2, n2y = dx2 / l2;
                double       bx = n1x + n2x, by = n1y + n2y;
                const double bl = std::hypot(bx, by);
                if (bl > 1e-6)
                {
                    bx /= bl;
                    by /= bl;
                    const double cosHalf = std::max(0.35, bx * n1x + by * n1y);
                    normal               = {bx / cosHalf, by / cosHalf};
                }
                else
                {
                    normal = {n1x, n1y};
                }
            }
        }
        leftSide.push_back({line[i].x + normal.x * halfW, line[i].y + normal.y * halfW});
        rightSide.push_back({line[i].x - normal.x * halfW, line[i].y - normal.y * halfW});
    }

    std::vector<Point2Mm> ribbon = leftSide;
    for (size_t i = rightSide.size(); i > 0; --i)
        ribbon.push_back(rightSide[i - 1]);
    return cleanPolygon(ribbon);
}

std::vector<Point2Mm> ApplyCornerChamferOrFillet(const std::vector<Point2Mm>& aPoly,
                                                 OutlineCornerStyle           aStyle,
                                                 double                       aRadiusOrDxMm,
                                                 double                       aDyMm,
                                                 int                          aArcSegments)
{
    if (aPoly.size() < 3 || aStyle == OutlineCornerStyle::Square || aRadiusOrDxMm <= 1e-5)
        return aPoly;

    const double d1Req = std::max(0.0, aRadiusOrDxMm);
    const double d2Req = (aStyle == OutlineCornerStyle::ChamferAsym && aDyMm > 1e-5) ? aDyMm : d1Req;
    const int    segs  = std::clamp(aArcSegments, 3, 32);

    std::vector<Point2Mm> out;
    const size_t          n = aPoly.size();
    for (size_t i = 0; i < n; ++i)
    {
        const Point2Mm& prev = aPoly[(i + n - 1) % n];
        const Point2Mm& cur  = aPoly[i];
        const Point2Mm& next = aPoly[(i + 1) % n];

        const double ux = prev.x - cur.x, uy = prev.y - cur.y;
        const double vx = next.x - cur.x, vy = next.y - cur.y;
        const double lu = std::hypot(ux, uy);
        const double lv = std::hypot(vx, vy);
        if (lu < 1e-5 || lv < 1e-5)
        {
            out.push_back(cur);
            continue;
        }
        const double u1x = ux / lu, u1y = uy / lu;
        const double v1x = vx / lv, v1y = vy / lv;
        const double dot = std::clamp(u1x * v1x + u1y * v1y, -1.0, 1.0);
        const double ang = std::acos(dot);

        // Nearly straight corner: keep as-is
        if (ang > kPi - 0.05 || ang < 0.05)
        {
            out.push_back(cur);
            continue;
        }

        if (aStyle == OutlineCornerStyle::Chamfer45 || aStyle == OutlineCornerStyle::ChamferAsym)
        {
            const double cutU = std::min(d1Req, lu * 0.45);
            const double cutV = std::min(d2Req, lv * 0.45);
            out.push_back({cur.x + u1x * cutU, cur.y + u1y * cutU});
            out.push_back({cur.x + v1x * cutV, cur.y + v1y * cutV});
        }
        else // Fillet
        {
            const double halfAng = 0.5 * ang;
            const double tanHalf = std::tan(halfAng);
            if (tanHalf < 1e-4)
            {
                out.push_back(cur);
                continue;
            }
            const double maxSetback = std::min(lu, lv) * 0.45;
            const double setback    = std::min(d1Req / tanHalf, maxSetback);
            const double effR       = setback * tanHalf;
            const Point2Mm pA{cur.x + u1x * setback, cur.y + u1y * setback};
            const Point2Mm pB{cur.x + v1x * setback, cur.y + v1y * setback};

            // Bisector from cur toward arc center
            double bx = u1x + v1x, by = u1y + v1y;
            const double bl = std::hypot(bx, by);
            if (bl < 1e-6)
            {
                out.push_back(cur);
                continue;
            }
            bx /= bl;
            by /= bl;
            const double distCenter = effR / std::sin(halfAng);
            const Point2Mm center{cur.x + bx * distCenter, cur.y + by * distCenter};

            const double a0 = std::atan2(pA.y - center.y, pA.x - center.x);
            const double a1 = std::atan2(pB.y - center.y, pB.x - center.x);
            double       da = a1 - a0;
            while (da > kPi) da -= 2.0 * kPi;
            while (da < -kPi) da += 2.0 * kPi;

            for (int k = 0; k <= segs; ++k)
            {
                const double theta = a0 + da * (static_cast<double>(k) / segs);
                out.push_back({center.x + effR * std::cos(theta), center.y + effR * std::sin(theta)});
            }
        }
    }
    return cleanPolygon(out);
}

std::vector<Point2Mm> GenerateParametricBoardOutline(double             aCenterXMm,
                                                     double             aCenterYMm,
                                                     double             aWidthMm,
                                                     double             aHeightMm,
                                                     OutlineCornerStyle aCornerStyle,
                                                     double             aRadiusOrDxMm,
                                                     double             aDyMm,
                                                     int                aArcSegments)
{
    const double hw = std::max(0.5, 0.5 * aWidthMm);
    const double hh = std::max(0.5, 0.5 * aHeightMm);
    const std::vector<Point2Mm> rect = {
        {aCenterXMm - hw, aCenterYMm - hh},
        {aCenterXMm + hw, aCenterYMm - hh},
        {aCenterXMm + hw, aCenterYMm + hh},
        {aCenterXMm - hw, aCenterYMm + hh},
    };
    return ApplyCornerChamferOrFillet(rect, aCornerStyle, aRadiusOrDxMm, aDyMm, aArcSegments);
}

std::vector<Point2Mm> GenerateMilledSlotOutline(double aCenterXMm,
                                                double aCenterYMm,
                                                double aLengthMm,
                                                double aWidthMm,
                                                double aAngleDeg,
                                                int    aArcSegments)
{
    const double w = std::max(0.2, aWidthMm);
    const double l = std::max(w, aLengthMm);
    const double r = 0.5 * w;
    const double straightHalf = std::max(0.0, 0.5 * (l - w));
    const int    segs = std::clamp(aArcSegments, 6, 36);

    const double rad = aAngleDeg * kPi / 180.0;
    const double cs  = std::cos(rad);
    const double sn  = std::sin(rad);

    auto xform = [&](double lx, double ly) -> Point2Mm {
        return {aCenterXMm + lx * cs - ly * sn, aCenterYMm + lx * sn + ly * cs};
    };

    std::vector<Point2Mm> pts;
    // Right semicircle: -90 deg to +90 deg
    for (int i = 0; i <= segs; ++i)
    {
        const double th = -0.5 * kPi + kPi * (static_cast<double>(i) / segs);
        pts.push_back(xform(straightHalf + r * std::cos(th), r * std::sin(th)));
    }
    // Left semicircle: +90 deg to +270 deg
    for (int i = 0; i <= segs; ++i)
    {
        const double th = 0.5 * kPi + kPi * (static_cast<double>(i) / segs);
        pts.push_back(xform(-straightHalf + r * std::cos(th), r * std::sin(th)));
    }
    return cleanPolygon(pts);
}

}  // namespace lixteen::pcb
