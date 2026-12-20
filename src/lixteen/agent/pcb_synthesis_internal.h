#pragma once

#include "lixteen/agent/pcb_synthesis.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace lixteen::agent::pcb_detail
{

inline std::string ToLowerAsciiLocal(std::string_view input)
{
    return lixteen::util::ToLowerAscii(input);
}

inline std::string NormalizeLayerName(const std::string& layer)
{
    const std::string low = ToLowerAsciiLocal(layer);
    if (low == "b.cu" || low == "b_cu" || low == "bottom")
    {
        return "B.Cu";
    }
    if (low == "f.cu" || low == "f_cu" || low == "top")
    {
        return "F.Cu";
    }
    // Support KiCad canonical inner copper layers In1.Cu .. In30.Cu
    if (low.rfind("in", 0) == 0 && low.size() >= 6)
    {
        std::size_t idx = 2;
        int num = 0;
        while (idx < low.size() && std::isdigit(static_cast<unsigned char>(low[idx])))
        {
            num = num * 10 + (low[idx] - '0');
            ++idx;
        }
        const std::string rest = low.substr(idx);
        if (num >= 1 && num <= 30 && (rest == ".cu" || rest == "_cu" || rest.empty()))
        {
            return "In" + std::to_string(num) + ".Cu";
        }
    }
    return "F.Cu";
}

inline bool IsIgnoredNetName(const std::string& net_name)
{
    if (net_name.empty())
    {
        return true;
    }
    const std::string low = ToLowerAsciiLocal(net_name);
    return low == "nc" || low.rfind("unconnected-", 0) == 0;
}

inline double DistSq(double x1, double y1, double x2, double y2)
{
    const double dx = x1 - x2;
    const double dy = y1 - y2;
    return dx * dx + dy * dy;
}

inline double DistPointToSegmentSq(double px, double py, double x1, double y1, double x2, double y2)
{
    const double vx = x2 - x1;
    const double vy = y2 - y1;
    const double len_sq = vx * vx + vy * vy;
    if (len_sq <= 1e-12)
    {
        return DistSq(px, py, x1, y1);
    }
    const double t = std::clamp(((px - x1) * vx + (py - y1) * vy) / len_sq, 0.0, 1.0);
    const double proj_x = x1 + t * vx;
    const double proj_y = y1 + t * vy;
    return DistSq(px, py, proj_x, proj_y);
}

inline double Orient2D(double ax, double ay, double bx, double by, double cx, double cy)
{
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

inline bool SegmentsIntersectOrTouch(double ax, double ay, double bx, double by,
                                     double cx, double cy, double dx, double dy)
{
    if (std::max(ax, bx) + 1e-9 < std::min(cx, dx) || std::max(cx, dx) + 1e-9 < std::min(ax, bx) ||
        std::max(ay, by) + 1e-9 < std::min(cy, dy) || std::max(cy, dy) + 1e-9 < std::min(ay, by))
    {
        return false;
    }
    const double o1 = Orient2D(ax, ay, bx, by, cx, cy);
    const double o2 = Orient2D(ax, ay, bx, by, dx, dy);
    const double o3 = Orient2D(cx, cy, dx, dy, ax, ay);
    const double o4 = Orient2D(cx, cy, dx, dy, bx, by);
    if (((o1 > 1e-9 && o2 < -1e-9) || (o1 < -1e-9 && o2 > 1e-9)) &&
        ((o3 > 1e-9 && o4 < -1e-9) || (o3 < -1e-9 && o4 > 1e-9)))
    {
        return true;
    }
    return DistPointToSegmentSq(cx, cy, ax, ay, bx, by) < 1e-12 ||
           DistPointToSegmentSq(dx, dy, ax, ay, bx, by) < 1e-12 ||
           DistPointToSegmentSq(ax, ay, cx, cy, dx, dy) < 1e-12 ||
           DistPointToSegmentSq(bx, by, cx, cy, dx, dy) < 1e-12;
}

inline double DistSegmentToSegmentSq(double ax, double ay, double bx, double by,
                                     double cx, double cy, double dx, double dy)
{
    if (SegmentsIntersectOrTouch(ax, ay, bx, by, cx, cy, dx, dy))
    {
        return 0.0;
    }
    double best = DistPointToSegmentSq(ax, ay, cx, cy, dx, dy);
    best = std::min(best, DistPointToSegmentSq(bx, by, cx, cy, dx, dy));
    best = std::min(best, DistPointToSegmentSq(cx, cy, ax, ay, bx, by));
    best = std::min(best, DistPointToSegmentSq(dx, dy, ax, ay, bx, by));
    return best;
}

inline double DistPointToBoxSq(double px, double py, const PcbBox2DMm& box)
{
    const double dx = (px < box.min_x_mm) ? (box.min_x_mm - px)
                                          : ((px > box.max_x_mm) ? (px - box.max_x_mm) : 0.0);
    const double dy = (py < box.min_y_mm) ? (box.min_y_mm - py)
                                          : ((py > box.max_y_mm) ? (py - box.max_y_mm) : 0.0);
    return dx * dx + dy * dy;
}

inline double DistSegmentToBoxSq(double x1, double y1, double x2, double y2, const PcbBox2DMm& box)
{
    if (x1 >= box.min_x_mm && x1 <= box.max_x_mm && y1 >= box.min_y_mm && y1 <= box.max_y_mm)
    {
        return 0.0;
    }
    if (x2 >= box.min_x_mm && x2 <= box.max_x_mm && y2 >= box.min_y_mm && y2 <= box.max_y_mm)
    {
        return 0.0;
    }
    if (SegmentsIntersectOrTouch(x1, y1, x2, y2, box.min_x_mm, box.min_y_mm, box.max_x_mm, box.min_y_mm) ||
        SegmentsIntersectOrTouch(x1, y1, x2, y2, box.max_x_mm, box.min_y_mm, box.max_x_mm, box.max_y_mm) ||
        SegmentsIntersectOrTouch(x1, y1, x2, y2, box.max_x_mm, box.max_y_mm, box.min_x_mm, box.max_y_mm) ||
        SegmentsIntersectOrTouch(x1, y1, x2, y2, box.min_x_mm, box.max_y_mm, box.min_x_mm, box.min_y_mm))
    {
        return 0.0;
    }
    double best = DistPointToBoxSq(x1, y1, box);
    best = std::min(best, DistPointToBoxSq(x2, y2, box));
    best = std::min(best, DistSegmentToSegmentSq(x1, y1, x2, y2, box.min_x_mm, box.min_y_mm, box.max_x_mm, box.min_y_mm));
    best = std::min(best, DistSegmentToSegmentSq(x1, y1, x2, y2, box.max_x_mm, box.min_y_mm, box.max_x_mm, box.max_y_mm));
    best = std::min(best, DistSegmentToSegmentSq(x1, y1, x2, y2, box.max_x_mm, box.max_y_mm, box.min_x_mm, box.max_y_mm));
    best = std::min(best, DistSegmentToSegmentSq(x1, y1, x2, y2, box.min_x_mm, box.max_y_mm, box.min_x_mm, box.min_y_mm));
    return best;
}

}  // namespace lixteen::agent::pcb_detail
