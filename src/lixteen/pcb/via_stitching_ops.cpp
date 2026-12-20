#include "lixteen/pcb/via_stitching_ops.h"

#include <algorithm>
#include <cmath>

namespace lixteen::pcb
{

std::vector<Point2Mm> PlanAreaViaStitching(const ViaStitchAreaParams& aParams,
                                           const PointPredicateFn&    aCanPlace)
{
    std::vector<Point2Mm> out;
    const double px    = std::max(0.4, aParams.pitch_x_mm);
    const double py    = std::max(0.4, aParams.pitch_y_mm);
    const double inset = std::max(0.0, aParams.edge_inset_mm);

    const double x0 = aParams.min_x_mm + inset;
    const double x1 = aParams.max_x_mm - inset;
    const double y0 = aParams.min_y_mm + inset;
    const double y1 = aParams.max_y_mm - inset;
    if (x0 > x1 || y0 > y1)
        return out;

    constexpr size_t kMaxVias = 12000;
    int              row      = 0;
    for (double y = y0; y <= y1 + 1e-6; y += py, ++row)
    {
        const double xShift = (aParams.staggered && (row % 2 == 1)) ? (0.5 * px) : 0.0;
        for (double x = x0 + xShift; x <= x1 + 1e-6; x += px)
        {
            if (x < x0 - 1e-6 || x > x1 + 1e-6)
                continue;
            if (!aCanPlace || aCanPlace(x, y))
            {
                out.push_back({x, y});
                if (out.size() >= kMaxVias)
                    return out;
            }
        }
    }
    return out;
}

std::vector<Point2Mm> PlanViaShieldingFence(const std::vector<std::vector<Point2Mm>>& aPolylines,
                                            const ViaShieldFenceParams&               aParams,
                                            const PointPredicateFn&                   aCanPlace)
{
    std::vector<Point2Mm> out;
    const double pitch   = std::max(0.4, aParams.pitch_mm);
    const double offset  = std::max(0.25, aParams.offset_mm);
    const double minSep2 = std::max(0.2, aParams.min_via_spacing_mm) * std::max(0.2, aParams.min_via_spacing_mm);

    auto tryAdd = [&](double x, double y)
    {
        for (const auto& p : out)
        {
            const double dx = p.x - x, dy = p.y - y;
            if (dx * dx + dy * dy < minSep2)
                return;
        }
        if (!aCanPlace || aCanPlace(x, y))
            out.push_back({x, y});
    };

    auto walkSide = [&](const std::vector<Point2Mm>& poly, double sideSign, double initialPhase)
    {
        if (poly.size() < 2)
            return;
        double acc = initialPhase;
        for (size_t i = 0; i + 1 < poly.size(); ++i)
        {
            const Point2Mm& a = poly[i];
            const Point2Mm& b = poly[i + 1];
            const double    dx = b.x - a.x, dy = b.y - a.y;
            const double    len = std::hypot(dx, dy);
            if (len < 1e-5)
                continue;
            const double ux = dx / len, uy = dy / len;
            const double nx = -uy * sideSign, ny = ux * sideSign;

            while (acc <= len + 1e-6)
            {
                const double t  = std::clamp(acc / len, 0.0, 1.0);
                const double cx = a.x + dx * t + nx * offset;
                const double cy = a.y + dy * t + ny * offset;
                tryAdd(cx, cy);
                acc += pitch;
            }
            acc -= len;
        }
    };

    for (const auto& poly : aPolylines)
    {
        if (aParams.side_mode == ViaShieldSideMode::BothSides || aParams.side_mode == ViaShieldSideMode::LeftOnly)
            walkSide(poly, +1.0, 0.25 * pitch);
        if (aParams.side_mode == ViaShieldSideMode::BothSides || aParams.side_mode == ViaShieldSideMode::RightOnly)
            walkSide(poly, -1.0, aParams.stagger_opposite ? (0.75 * pitch) : (0.25 * pitch));
    }

    return out;
}

}  // namespace lixteen::pcb
