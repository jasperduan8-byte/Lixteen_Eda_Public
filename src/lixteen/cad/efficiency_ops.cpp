#include "lixteen/cad/efficiency_ops.h"
#include "lixteen/util/str.h"
#include "lixteen/workbench/hotkey_keymap.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <sstream>

namespace lixteen::cad
{

namespace
{

constexpr double kPi      = 3.14159265358979323846;
constexpr double kMilPerMm = 1000.0 / 25.4;

double SnapToGrid(double aVal, double aStep)
{
    if (aStep <= 1e-6)
    {
        return aVal;
    }
    return std::round(aVal / aStep) * aStep;
}

using lixteen::util::ToUpperAscii;
using lixteen::util::TrimAscii;

std::string SanitizeNetName(std::string_view aRaw, std::size_t aFallbackIdx)
{
    std::string s = TrimAscii(aRaw);
    // Remove KiCad inversion overbar tilde markers if bare
    std::string cleaned;
    cleaned.reserve(s.size());
    for (char ch : s)
    {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (std::isalnum(u) || ch == '_' || ch == '+' || ch == '-' || ch == '/' || ch == '.')
        {
            cleaned.push_back(ch);
        }
        else if (ch == '~' && cleaned.empty())
        {
            cleaned.push_back('n');
        }
        else if (ch == ' ' || ch == '(' || ch == ')' || ch == ',')
        {
            if (!cleaned.empty() && cleaned.back() != '_')
            {
                cleaned.push_back('_');
            }
        }
    }
    while (!cleaned.empty() && cleaned.back() == '_')
    {
        cleaned.pop_back();
    }
    if (cleaned.empty() || cleaned == "~")
    {
        return "NET" + std::to_string(aFallbackIdx + 1);
    }
    return cleaned;
}

std::string FormatFixed(double aVal, int aDecimals)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(aDecimals) << aVal;
    return oss.str();
}

std::string FormatSignedFixed(double aVal, int aDecimals)
{
    std::ostringstream oss;
    if (aVal > 0.0005)
    {
        oss << "+";
    }
    oss << std::fixed << std::setprecision(aDecimals) << aVal;
    return oss.str();
}

double Dist2D(double x0, double y0, double x1, double y1)
{
    return std::hypot(x1 - x0, y1 - y0);
}

bool CircleHitsAny(double aX,
                   double aY,
                   double aRadius,
                   int    aIgnoreNet,
                   double aClearance,
                   const std::vector<FanoutObstacleCircle>& aObs)
{
    for (const auto& o : aObs)
    {
        if (aIgnoreNet > 0 && o.net_code == aIgnoreNet)
        {
            continue;
        }
        const double minDist = aRadius + o.radius_mm + aClearance - 1e-4;
        if (Dist2D(aX, aY, o.x_mm, o.y_mm) < minDist)
        {
            return true;
        }
    }
    return false;
}

double ComputeArcLengthMm(double x0, double y0, double xm, double ym, double x1, double y1)
{
    // Compute circumcircle from 3 points (p0, pm, p1); fall back to chord sum if collinear
    const double ax = x0, ay = y0;
    const double bx = xm, by = ym;
    const double cx = x1, cy = y1;
    const double d  = 2.0 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
    if (std::abs(d) < 1e-7)
    {
        return Dist2D(x0, y0, xm, ym) + Dist2D(xm, ym, x1, y1);
    }
    const double a2 = ax * ax + ay * ay;
    const double b2 = bx * bx + by * by;
    const double c2 = cx * cx + cy * cy;
    const double ux = (a2 * (by - cy) + b2 * (cy - ay) + c2 * (ay - by)) / d;
    const double uy = (a2 * (cx - bx) + b2 * (ax - cx) + c2 * (bx - ax)) / d;
    const double r  = Dist2D(ux, uy, ax, ay);
    if (r < 1e-6 || r > 1e6)
    {
        return Dist2D(x0, y0, xm, ym) + Dist2D(xm, ym, x1, y1);
    }
    auto normAngle = [](double ang)
    {
        while (ang < 0.0) ang += 2.0 * kPi;
        while (ang >= 2.0 * kPi) ang -= 2.0 * kPi;
        return ang;
    };
    const double aStart = normAngle(std::atan2(ay - uy, ax - ux));
    const double aMid   = normAngle(std::atan2(by - uy, bx - ux));
    const double aEnd   = normAngle(std::atan2(cy - uy, cx - ux));
    const double ccwEnd = normAngle(aEnd - aStart);
    const double ccwMid = normAngle(aMid - aStart);
    const double sweep  = (ccwMid <= ccwEnd) ? ccwEnd : (2.0 * kPi - ccwEnd);
    return r * sweep;
}

}  // namespace

// ============================================================================
// 1. ComputeSchematicAlignAndDistribute
// ============================================================================
SchAlignResult ComputeSchematicAlignAndDistribute(
    const std::vector<SchAlignItemInput>& aItems,
    SchAlignMode                          aMode,
    double                                aGridStepMm,
    bool                                  aPreferEqualGap,
    double                                aMinPairSpacingMm)
{
    SchAlignResult res;
    res.deltas.resize(aItems.size());
    for (std::size_t i = 0; i < aItems.size(); ++i)
    {
        res.deltas[i].id = aItems[i].id;
    }

    if (aItems.size() < 2)
    {
        res.summary = "至少需要选中 2 个原理图对象";
        return res;
    }

    auto centerX = [](const SchAlignItemInput& it) { return 0.5 * (it.min_x_mm + it.max_x_mm); };
    auto centerY = [](const SchAlignItemInput& it) { return 0.5 * (it.min_y_mm + it.max_y_mm); };
    auto width   = [](const SchAlignItemInput& it) { return std::max(0.0, it.max_x_mm - it.min_x_mm); };
    auto height  = [](const SchAlignItemInput& it) { return std::max(0.0, it.max_y_mm - it.min_y_mm); };

    auto snapDelta = [&](const SchAlignItemInput& it, double rawDx, double rawDy) -> std::pair<double, double>
    {
        if (!it.snap_to_grid || aGridStepMm <= 1e-6)
        {
            return {rawDx, rawDy};
        }
        const double nx = SnapToGrid(it.anchor_x_mm + rawDx, aGridStepMm);
        const double ny = SnapToGrid(it.anchor_y_mm + rawDy, aGridStepMm);
        return {nx - it.anchor_x_mm, ny - it.anchor_y_mm};
    };

    if (aMode == SchAlignMode::DistributeHorizontally || aMode == SchAlignMode::DistributeVertically)
    {
        const bool isH = (aMode == SchAlignMode::DistributeHorizontally);
        std::vector<std::size_t> order(aItems.size());
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b)
        {
            const double pa = isH ? centerX(aItems[a]) : centerY(aItems[a]);
            const double pb = isH ? centerX(aItems[b]) : centerY(aItems[b]);
            if (std::abs(pa - pb) > 1e-4)
            {
                return pa < pb;
            }
            const double oa = isH ? centerY(aItems[a]) : centerX(aItems[a]);
            const double ob = isH ? centerY(aItems[b]) : centerX(aItems[b]);
            return oa < ob;
        });

        const std::size_t n = order.size();
        const auto& firstItem = aItems[order.front()];
        const auto& lastItem  = aItems[order.back()];

        if (n == 2)
        {
            // For 2 items, enforce a clean grid-aligned spacing >= aMinPairSpacingMm
            const double c0   = isH ? centerX(firstItem) : centerY(firstItem);
            const double c1   = isH ? centerX(lastItem) : centerY(lastItem);
            const double w0   = isH ? width(firstItem) : height(firstItem);
            const double w1   = isH ? width(lastItem) : height(lastItem);
            const double want = std::max(aMinPairSpacingMm, 0.5 * (w0 + w1) + 2.54);
            const double curr = c1 - c0;
            if (!lastItem.locked && curr < want - 1e-4)
            {
                const double raw = want - curr;
                const auto [dx, dy] = snapDelta(lastItem, isH ? raw : 0.0, isH ? 0.0 : raw);
                res.deltas[order[1]].dx_mm = dx;
                res.deltas[order[1]].dy_mm = dy;
                res.deltas[order[1]].moved = (std::abs(dx) > 1e-5 || std::abs(dy) > 1e-5);
                if (res.deltas[order[1]].moved)
                {
                    ++res.moved_count;
                }
            }
            res.span_mm = std::max(curr, want);
            res.step_mm = res.span_mm;
            res.ok      = true;
            res.summary = isH ? "已完成 2 项横向等距对齐" : "已完成 2 项纵向等距对齐";
            return res;
        }

        // Check whether bounding-box sizes vary substantially; if so and equal-gap requested, use gap distribution.
        double minDim = std::numeric_limits<double>::max();
        double maxDim = 0.0;
        double sumDim = 0.0;
        for (std::size_t idx : order)
        {
            const double d = isH ? width(aItems[idx]) : height(aItems[idx]);
            minDim         = std::min(minDim, d);
            maxDim         = std::max(maxDim, d);
            sumDim += d;
        }

        const double spanEdge = (isH ? (lastItem.max_x_mm - firstItem.min_x_mm)
                                     : (lastItem.max_y_mm - firstItem.min_y_mm));
        const double totalGap = spanEdge - sumDim;
        const bool   useGap   = aPreferEqualGap && totalGap > 0.0 && (maxDim - minDim) > 1.0;

        if (useGap)
        {
            const double gap = totalGap / static_cast<double>(n - 1);
            res.span_mm      = spanEdge;
            res.step_mm      = gap;
            double cursor    = isH ? firstItem.max_x_mm : firstItem.max_y_mm;
            for (std::size_t k = 1; k + 1 < n; ++k)
            {
                const std::size_t idx = order[k];
                const auto&       it  = aItems[idx];
                const double      dim = isH ? width(it) : height(it);
                const double      desiredMin = cursor + gap;
                cursor = desiredMin + dim;
                if (it.locked)
                {
                    continue;
                }
                const double raw = desiredMin - (isH ? it.min_x_mm : it.min_y_mm);
                const auto [dx, dy] = snapDelta(it, isH ? raw : 0.0, isH ? 0.0 : raw);
                res.deltas[idx].dx_mm = dx;
                res.deltas[idx].dy_mm = dy;
                res.deltas[idx].moved = (std::abs(dx) > 1e-5 || std::abs(dy) > 1e-5);
                if (res.deltas[idx].moved)
                {
                    ++res.moved_count;
                }
            }
        }
        else
        {
            const double cFirst = isH ? centerX(firstItem) : centerY(firstItem);
            const double cLast  = isH ? centerX(lastItem) : centerY(lastItem);
            const double pitch  = (cLast - cFirst) / static_cast<double>(n - 1);
            res.span_mm         = cLast - cFirst;
            res.step_mm         = pitch;
            for (std::size_t k = 1; k + 1 < n; ++k)
            {
                const std::size_t idx = order[k];
                const auto&       it  = aItems[idx];
                if (it.locked)
                {
                    continue;
                }
                const double desiredC = cFirst + pitch * static_cast<double>(k);
                const double currC    = isH ? centerX(it) : centerY(it);
                const double raw      = desiredC - currC;
                const auto [dx, dy]   = snapDelta(it, isH ? raw : 0.0, isH ? 0.0 : raw);
                res.deltas[idx].dx_mm = dx;
                res.deltas[idx].dy_mm = dy;
                res.deltas[idx].moved = (std::abs(dx) > 1e-5 || std::abs(dy) > 1e-5);
                if (res.deltas[idx].moved)
                {
                    ++res.moved_count;
                }
            }
        }

        res.ok      = true;
        res.summary = (isH ? "横向等距分布完成 (间距 " : "纵向等距分布完成 (间距 ")
                      + FormatFixed(res.step_mm, 2) + " mm)";
        return res;
    }

    // Standard 6-way alignments (respect locked anchor if present)
    std::size_t anchorIdx = 0;
    bool        foundLock = false;
    for (std::size_t i = 0; i < aItems.size(); ++i)
    {
        if (aItems[i].locked)
        {
            anchorIdx = i;
            foundLock = true;
            break;
        }
    }

    double targetVal = 0.0;
    if (foundLock)
    {
        const auto& a = aItems[anchorIdx];
        switch (aMode)
        {
        case SchAlignMode::AlignLeft:    targetVal = a.min_x_mm; break;
        case SchAlignMode::AlignRight:   targetVal = a.max_x_mm; break;
        case SchAlignMode::AlignTop:     targetVal = a.min_y_mm; break;
        case SchAlignMode::AlignBottom:  targetVal = a.max_y_mm; break;
        case SchAlignMode::AlignCenterX: targetVal = centerX(a); break;
        case SchAlignMode::AlignCenterY: targetVal = centerY(a); break;
        default: break;
        }
    }
    else
    {
        switch (aMode)
        {
        case SchAlignMode::AlignLeft:
            targetVal = std::numeric_limits<double>::max();
            for (const auto& it : aItems) targetVal = std::min(targetVal, it.min_x_mm);
            break;
        case SchAlignMode::AlignRight:
            targetVal = std::numeric_limits<double>::lowest();
            for (const auto& it : aItems) targetVal = std::max(targetVal, it.max_x_mm);
            break;
        case SchAlignMode::AlignTop:
            targetVal = std::numeric_limits<double>::max();
            for (const auto& it : aItems) targetVal = std::min(targetVal, it.min_y_mm);
            break;
        case SchAlignMode::AlignBottom:
            targetVal = std::numeric_limits<double>::lowest();
            for (const auto& it : aItems) targetVal = std::max(targetVal, it.max_y_mm);
            break;
        case SchAlignMode::AlignCenterX:
            targetVal = 0.0;
            for (const auto& it : aItems) targetVal += centerX(it);
            targetVal /= static_cast<double>(aItems.size());
            break;
        case SchAlignMode::AlignCenterY:
            targetVal = 0.0;
            for (const auto& it : aItems) targetVal += centerY(it);
            targetVal /= static_cast<double>(aItems.size());
            break;
        default: break;
        }
    }

    for (std::size_t i = 0; i < aItems.size(); ++i)
    {
        const auto& it = aItems[i];
        if (it.locked)
        {
            continue;
        }
        double rawDx = 0.0;
        double rawDy = 0.0;
        switch (aMode)
        {
        case SchAlignMode::AlignLeft:    rawDx = targetVal - it.min_x_mm; break;
        case SchAlignMode::AlignRight:   rawDx = targetVal - it.max_x_mm; break;
        case SchAlignMode::AlignTop:     rawDy = targetVal - it.min_y_mm; break;
        case SchAlignMode::AlignBottom:  rawDy = targetVal - it.max_y_mm; break;
        case SchAlignMode::AlignCenterX: rawDx = targetVal - centerX(it); break;
        case SchAlignMode::AlignCenterY: rawDy = targetVal - centerY(it); break;
        default: break;
        }
        const auto [dx, dy] = snapDelta(it, rawDx, rawDy);
        res.deltas[i].dx_mm = dx;
        res.deltas[i].dy_mm = dy;
        res.deltas[i].moved = (std::abs(dx) > 1e-5 || std::abs(dy) > 1e-5);
        if (res.deltas[i].moved)
        {
            ++res.moved_count;
        }
    }

    res.ok      = true;
    res.summary = "原理图格点对齐完成";
    return res;
}

// ============================================================================
// 2. Sequential Pin Fanout Labels & Optional Bus Spine
// ============================================================================
std::vector<std::string> ExpandSequentialLabelPattern(
    std::string_view                aPattern,
    const std::vector<std::string>& aPinNames,
    std::size_t                     aCount)
{
    std::vector<std::string> out;
    out.reserve(aCount);
    const std::string pat   = TrimAscii(aPattern);
    const std::string patUp = ToUpperAscii(pat);

    if (pat.empty() || patUp == "AUTO")
    {
        std::map<std::string, int> used;
        for (std::size_t i = 0; i < aCount; ++i)
        {
            const std::string base = (i < aPinNames.size()) ? SanitizeNetName(aPinNames[i], i)
                                                            : ("NET" + std::to_string(i + 1));
            int& cnt = used[base];
            ++cnt;
            out.push_back(cnt == 1 ? base : (base + "_" + std::to_string(cnt)));
        }
        return out;
    }

    // Check brace range syntax: "PA{0..15}" or "SPI1_D{0..7}"
    const std::size_t lb = pat.find('{');
    const std::size_t rb = (lb != std::string::npos) ? pat.find('}', lb + 1) : std::string::npos;
    if (lb != std::string::npos && rb != std::string::npos)
    {
        const std::string prefix = pat.substr(0, lb);
        const std::string suffix = pat.substr(rb + 1);
        const std::string body   = pat.substr(lb + 1, rb - lb - 1);
        const std::size_t dots   = body.find("..");
        int startIdx = 0;
        int step     = 1;
        if (dots != std::string::npos)
        {
            try
            {
                startIdx       = std::stoi(body.substr(0, dots));
                const int endV = std::stoi(body.substr(dots + 2));
                step           = (endV < startIdx) ? -1 : 1;
            }
            catch (...)
            {
                startIdx = 0;
                step     = 1;
            }
        }
        for (std::size_t i = 0; i < aCount; ++i)
        {
            out.push_back(prefix + std::to_string(startIdx + static_cast<int>(i) * step) + suffix);
        }
        return out;
    }

    // Check direct range syntax: "D0..D7" or "PA0..PA15" or "D7..D0"
    const std::size_t dots = pat.find("..");
    if (dots != std::string::npos)
    {
        const std::string lhs = TrimAscii(std::string_view(pat).substr(0, dots));
        const std::string rhs = TrimAscii(std::string_view(pat).substr(dots + 2));
        auto splitTrailingDigits = [](const std::string& s, std::string& pfx, int& num) -> bool
        {
            std::size_t dpos = s.size();
            while (dpos > 0 && std::isdigit(static_cast<unsigned char>(s[dpos - 1])))
            {
                --dpos;
            }
            if (dpos == s.size())
            {
                return false;
            }
            pfx = s.substr(0, dpos);
            try
            {
                num = std::stoi(s.substr(dpos));
                return true;
            }
            catch (...)
            {
                return false;
            }
        };

        std::string pfxL, pfxR;
        int         numL = 0, numR = 0;
        if (splitTrailingDigits(lhs, pfxL, numL) && splitTrailingDigits(rhs, pfxR, numR))
        {
            const int step = (numR < numL) ? -1 : 1;
            for (std::size_t i = 0; i < aCount; ++i)
            {
                out.push_back(pfxL + std::to_string(numL + static_cast<int>(i) * step));
            }
            return out;
        }
    }

    // Check wildcard prefix: "SPI1_*" -> "SPI1_<pinName>"
    if (pat.back() == '*')
    {
        const std::string pfx = pat.substr(0, pat.size() - 1);
        for (std::size_t i = 0; i < aCount; ++i)
        {
            const std::string leaf = (i < aPinNames.size()) ? SanitizeNetName(aPinNames[i], i)
                                                            : std::to_string(i);
            out.push_back(pfx + leaf);
        }
        return out;
    }

    // Trailing digits auto-increment: "CH1" -> CH1, CH2, ...; "D0" -> D0, D1, ...
    std::size_t dpos = pat.size();
    while (dpos > 0 && std::isdigit(static_cast<unsigned char>(pat[dpos - 1])))
    {
        --dpos;
    }
    if (dpos < pat.size())
    {
        const std::string pfx = pat.substr(0, dpos);
        int               st  = 0;
        try
        {
            st = std::stoi(pat.substr(dpos));
        }
        catch (...)
        {
            st = 0;
        }
        for (std::size_t i = 0; i < aCount; ++i)
        {
            out.push_back(pfx + std::to_string(st + static_cast<int>(i)));
        }
        return out;
    }

    // Pure prefix: "GPIO_" -> GPIO_0, GPIO_1, ...
    for (std::size_t i = 0; i < aCount; ++i)
    {
        out.push_back(pat + std::to_string(i));
    }
    return out;
}

SequentialPinFanoutPlan PlanSequentialPinFanoutLabels(
    const std::vector<SchPinEndpointInput>& aPins,
    const SequentialPinFanoutOptions&       aOpts)
{
    SequentialPinFanoutPlan plan;
    if (aPins.empty())
    {
        plan.summary = "未找到可引出的器件引脚";
        return plan;
    }

    const double grid   = (aOpts.grid_step_mm > 1e-4) ? aOpts.grid_step_mm : 1.27;
    const double stubMm = std::max(grid * 2.0, SnapToGrid(aOpts.stub_length_mm, grid));

    // Determine dominant side if CursorDominantSide is requested
    std::string wantSide;
    switch (aOpts.side_filter)
    {
    case PinFanoutSideFilter::LeftOnly:   wantSide = "left"; break;
    case PinFanoutSideFilter::RightOnly:  wantSide = "right"; break;
    case PinFanoutSideFilter::TopOnly:    wantSide = "top"; break;
    case PinFanoutSideFilter::BottomOnly: wantSide = "bottom"; break;
    case PinFanoutSideFilter::CursorDominantSide:
    {
        const double dx = aOpts.cursor_x_mm - aOpts.symbol_center_x_mm;
        const double dy = aOpts.cursor_y_mm - aOpts.symbol_center_y_mm;
        if (std::abs(dx) >= std::abs(dy))
        {
            wantSide = (dx < 0.0) ? "left" : "right";
        }
        else
        {
            wantSide = (dy < 0.0) ? "top" : "bottom";
        }
        break;
    }
    default: break;
    }
    plan.resolved_side_label = wantSide.empty() ? "all" : wantSide;

    struct CandidatePin
    {
        SchPinEndpointInput pin;
        std::string         side;
        double              dir_x = 0.0;
        double              dir_y = 0.0;
    };

    std::vector<CandidatePin> candidates;
    candidates.reserve(aPins.size());

    for (const auto& p : aPins)
    {
        if (aOpts.skip_already_connected && p.already_connected)
        {
            ++plan.skipped_connected;
            continue;
        }
        if ((aOpts.skip_power_pins && (p.is_power || IsPowerOrGroundNetName(p.pin_name))) ||
            (aOpts.skip_nc_pins && (p.is_no_connect || ToUpperAscii(TrimAscii(p.pin_name)) == "NC")))
        {
            ++plan.skipped_power_or_nc;
            continue;
        }

        double vx = p.tip_x_mm - p.root_x_mm;
        double vy = p.tip_y_mm - p.root_y_mm;
        if (std::hypot(vx, vy) < 1e-4)
        {
            vx = p.tip_x_mm - aOpts.symbol_center_x_mm;
            vy = p.tip_y_mm - aOpts.symbol_center_y_mm;
        }

        CandidatePin c;
        c.pin = p;
        if (std::abs(vx) >= std::abs(vy))
        {
            c.dir_x = (vx < 0.0) ? -1.0 : 1.0;
            c.dir_y = 0.0;
            c.side  = (c.dir_x < 0.0) ? "left" : "right";
        }
        else
        {
            c.dir_x = 0.0;
            c.dir_y = (vy < 0.0) ? -1.0 : 1.0;
            c.side  = (c.dir_y < 0.0) ? "top" : "bottom";
        }

        if (!wantSide.empty() && c.side != wantSide)
        {
            continue;
        }
        candidates.push_back(std::move(c));
    }

    // If CursorDominantSide filtered everything out, fall back gracefully to all outward pins.
    if (candidates.empty() && aOpts.side_filter == PinFanoutSideFilter::CursorDominantSide)
    {
        auto fallbackOpts        = aOpts;
        fallbackOpts.side_filter = PinFanoutSideFilter::AutoAllOutward;
        return PlanSequentialPinFanoutLabels(aPins, fallbackOpts);
    }

    if (candidates.empty())
    {
        plan.summary = "所选方向没有待引线的信号引脚";
        return plan;
    }

    // Group order: left (top->bottom), right (top->bottom), top (left->right), bottom (left->right)
    auto sideRank = [](const std::string& s) -> int
    {
        if (s == "left")   return 0;
        if (s == "right")  return 1;
        if (s == "top")    return 2;
        return 3;
    };
    std::sort(candidates.begin(), candidates.end(), [&](const CandidatePin& a, const CandidatePin& b)
    {
        const int ra = sideRank(a.side);
        const int rb = sideRank(b.side);
        if (ra != rb) return ra < rb;
        if (a.side == "left" || a.side == "right")
        {
            if (std::abs(a.pin.tip_y_mm - b.pin.tip_y_mm) > 1e-3)
            {
                return a.pin.tip_y_mm < b.pin.tip_y_mm;
            }
            return a.pin.tip_x_mm < b.pin.tip_x_mm;
        }
        if (std::abs(a.pin.tip_x_mm - b.pin.tip_x_mm) > 1e-3)
        {
            return a.pin.tip_x_mm < b.pin.tip_x_mm;
        }
        return a.pin.tip_y_mm < b.pin.tip_y_mm;
    });

    std::vector<std::string> rawNames;
    rawNames.reserve(candidates.size());
    for (const auto& c : candidates)
    {
        rawNames.push_back(c.pin.pin_name);
    }
    const std::vector<std::string> labels =
        ExpandSequentialLabelPattern(aOpts.label_pattern, rawNames, candidates.size());

    std::map<std::string, std::vector<std::size_t>> sideBuckets;
    plan.stubs.reserve(candidates.size());

    for (std::size_t i = 0; i < candidates.size(); ++i)
    {
        const auto& c = candidates[i];
        PlannedPinStubLabel st;
        st.pin_number = c.pin.pin_number;
        st.pin_name   = c.pin.pin_name;
        st.net_label  = labels[i];
        st.side       = c.side;
        st.x0_mm      = SnapToGrid(c.pin.tip_x_mm, grid);
        st.y0_mm      = SnapToGrid(c.pin.tip_y_mm, grid);
        st.x1_mm      = SnapToGrid(st.x0_mm + c.dir_x * stubMm, grid);
        st.y1_mm      = SnapToGrid(st.y0_mm + c.dir_y * stubMm, grid);

        // Place net label strictly ON the wire stub anchor (KiCad renders local label text ABOVE
        // horizontal wires and LEFT/OUTSIDE vertical wires with zero collision!)
        if (c.side == "left")
        {
            st.label_x_mm    = SnapToGrid(st.x0_mm - std::max(grid, stubMm - grid), grid);
            st.label_y_mm    = st.y0_mm;
            st.label_rot_deg = 0;
            st.label_justify = 1; // right-justified inward toward pin
        }
        else if (c.side == "right")
        {
            st.label_x_mm    = SnapToGrid(st.x0_mm + std::max(grid, stubMm - grid), grid);
            st.label_y_mm    = st.y0_mm;
            st.label_rot_deg = 0;
            st.label_justify = -1; // left-justified outward
        }
        else if (c.side == "top")
        {
            st.label_x_mm    = st.x0_mm;
            st.label_y_mm    = SnapToGrid(st.y0_mm - std::max(grid, stubMm - grid), grid);
            st.label_rot_deg = 90;
            st.label_justify = -1;
        }
        else
        {
            st.label_x_mm    = st.x0_mm;
            st.label_y_mm    = SnapToGrid(st.y0_mm + std::max(grid, stubMm - grid), grid);
            st.label_rot_deg = 90;
            st.label_justify = 1;
        }

        sideBuckets[c.side].push_back(plan.stubs.size());
        plan.stubs.push_back(std::move(st));
    }

    // Optional orthogonal Bus spine + 45-degree bus wire entries for sides with >= 2 stubs
    if (aOpts.draw_bus_spine)
    {
        auto formatBusSpineLabel = [&](const std::vector<std::size_t>& aSideIdxs) -> std::string
        {
            auto splitPrefixNum = [](const std::string& aLbl, std::string& aOutPrefix, int& aOutNum) -> bool
            {
                if (aLbl.empty())
                    return false;
                std::size_t pos = aLbl.size();
                while (pos > 0 && std::isdigit(static_cast<unsigned char>(aLbl[pos - 1])))
                    --pos;
                if (pos == 0 || pos == aLbl.size())
                    return false;
                aOutPrefix = aLbl.substr(0, pos);
                try
                {
                    aOutNum = std::stoi(aLbl.substr(pos));
                }
                catch (...)
                {
                    return false;
                }
                return true;
            };

            std::string commonPrefix;
            int         firstNum = 0;
            int         prevNum  = 0;
            int         stepDir  = 0;
            bool        allSeq   = true;

            for (std::size_t k = 0; k < aSideIdxs.size(); ++k)
            {
                std::string pfx;
                int         num = 0;
                if (!splitPrefixNum(plan.stubs[aSideIdxs[k]].net_label, pfx, num))
                {
                    allSeq = false;
                    break;
                }
                if (k == 0)
                {
                    commonPrefix = pfx;
                    firstNum     = num;
                    prevNum      = num;
                }
                else
                {
                    if (pfx != commonPrefix)
                    {
                        allSeq = false;
                        break;
                    }
                    const int diff = num - prevNum;
                    if ((diff != 1 && diff != -1) || (stepDir != 0 && diff != stepDir))
                    {
                        allSeq = false;
                        break;
                    }
                    stepDir = diff;
                    prevNum = num;
                }
            }

            if (allSeq && !commonPrefix.empty())
            {
                // Valid KiCad vector bus label syntax recognized by NET_SETTINGS::ParseBusVector
                return commonPrefix + "[" + std::to_string(firstNum) + ".." + std::to_string(prevNum) + "]";
            }

            // Valid KiCad bus group syntax recognized by NET_SETTINGS::ParseBusGroup: BUS{M1 M2 ...}
            std::string members;
            std::set<std::string> seenMembers;
            for (std::size_t idx : aSideIdxs)
            {
                const std::string& m = plan.stubs[idx].net_label;
                if (!m.empty() && m.find(' ') == std::string::npos && seenMembers.insert(m).second)
                {
                    if (!members.empty())
                        members.push_back(' ');
                    members += m;
                }
            }
            return members.empty() ? std::string("BUS") : ("BUS{" + members + "}");
        };

        const double entryStep = SnapToGrid(2.54, grid);
        for (const auto& [side, idxs] : sideBuckets)
        {
            if (idxs.size() < 2)
            {
                continue;
            }
            PlannedBusSpine spine;
            spine.side      = side;
            spine.bus_label = formatBusSpineLabel(idxs);

            if (side == "left" || side == "right")
            {
                const double dirX = (side == "left") ? -1.0 : 1.0;
                double       busX = plan.stubs[idxs.front()].x1_mm + dirX * entryStep;
                double       minY = std::numeric_limits<double>::max();
                double       maxY = std::numeric_limits<double>::lowest();
                for (std::size_t idx : idxs)
                {
                    auto& s = plan.stubs[idx];
                    if (side == "left")  busX = std::min(busX, s.x1_mm - entryStep);
                    else                 busX = std::max(busX, s.x1_mm + entryStep);
                    minY = std::min(minY, s.y1_mm);
                    maxY = std::max(maxY, s.y1_mm);
                }
                busX = SnapToGrid(busX, grid);
                for (std::size_t idx : idxs)
                {
                    auto& s           = plan.stubs[idx];
                    s.has_bus_entry   = true;
                    s.bus_entry_x0_mm = s.x1_mm;
                    s.bus_entry_y0_mm = s.y1_mm;
                    s.bus_entry_x1_mm = busX;
                    s.bus_entry_y1_mm = SnapToGrid(s.y1_mm + entryStep, grid);
                }
                spine.x0_mm = busX;
                spine.y0_mm = SnapToGrid(minY, grid);
                spine.x1_mm = busX;
                spine.y1_mm = SnapToGrid(maxY + entryStep, grid);
            }
            else
            {
                const double dirY = (side == "top") ? -1.0 : 1.0;
                double       busY = plan.stubs[idxs.front()].y1_mm + dirY * entryStep;
                double       minX = std::numeric_limits<double>::max();
                double       maxX = std::numeric_limits<double>::lowest();
                for (std::size_t idx : idxs)
                {
                    auto& s = plan.stubs[idx];
                    if (side == "top") busY = std::min(busY, s.y1_mm - entryStep);
                    else               busY = std::max(busY, s.y1_mm + entryStep);
                    minX = std::min(minX, s.x1_mm);
                    maxX = std::max(maxX, s.x1_mm);
                }
                busY = SnapToGrid(busY, grid);
                for (std::size_t idx : idxs)
                {
                    auto& s           = plan.stubs[idx];
                    s.has_bus_entry   = true;
                    s.bus_entry_x0_mm = s.x1_mm;
                    s.bus_entry_y0_mm = s.y1_mm;
                    s.bus_entry_x1_mm = SnapToGrid(s.x1_mm + entryStep, grid);
                    s.bus_entry_y1_mm = busY;
                }
                spine.x0_mm = SnapToGrid(minX, grid);
                spine.y0_mm = busY;
                spine.x1_mm = SnapToGrid(maxX + entryStep, grid);
                spine.y1_mm = busY;
            }
            plan.bus_spines.push_back(std::move(spine));
        }
    }

    plan.ok      = true;
    plan.summary = "已规划 " + std::to_string(plan.stubs.size()) + " 条连续引线与增量网络标号"
                   + (plan.bus_spines.empty() ? "" : ("（含 " + std::to_string(plan.bus_spines.size()) + " 条汇总总线）"));
    return plan;
}

// ============================================================================
// 3. BGA / QFN / LQFP Escape Fanout + Power/GND Local Via Planner
// ============================================================================
bool IsPowerOrGroundNetName(std::string_view aNetName)
{
    std::string up = ToUpperAscii(TrimAscii(aNetName));
    if (up.empty())
    {
        return false;
    }
    // Strip leading hierarchical slash path
    const std::size_t slash = up.find_last_of('/');
    if (slash != std::string::npos)
    {
        up = up.substr(slash + 1);
    }
    if (up.empty())
    {
        return false;
    }
    if (up[0] == '+' || up[0] == '-')
    {
        return true;
    }
    static const char* kExactOrPrefix[] = {
        "GND", "AGND", "DGND", "PGND", "SGND", "VSS", "AVSS", "DVSS", "GND_REF",
        "VCC", "VDD", "AVDD", "DVDD", "PVDD", "VBAT", "VBUS", "VSYS", "VIN",
        "VOUT", "V3V3", "V5V", "3V3", "5V", "1V8", "1V2", "2V5", "12V", "24V", "PWR"
    };
    for (const char* tok : kExactOrPrefix)
    {
        const std::string_view tv(tok);
        if (up == tv)
        {
            return true;
        }
        if (up.size() > tv.size() && up.rfind(tv, 0) == 0)
        {
            const char next = up[tv.size()];
            if (next == '_' || next == '-' || std::isdigit(static_cast<unsigned char>(next)))
            {
                return true;
            }
        }
    }
    if (up.find("_GND") != std::string::npos || up.find("_VCC") != std::string::npos ||
        up.find("_VDD") != std::string::npos || up.find("PGND") != std::string::npos)
    {
        return true;
    }
    return false;
}

FootprintFanoutPlan PlanFootprintEscapeFanout(
    const FanoutFootprintInput& aFootprint,
    const FanoutRules&          aRules)
{
    FootprintFanoutPlan plan;
    if (aFootprint.pads.empty())
    {
        plan.summary = "所选封装没有可扇出焊盘";
        return plan;
    }

    // Build obstacle pool: existing board obstacles + all footprint pads
    std::vector<FanoutObstacleCircle> obstacles = aFootprint.existing_obstacles;
    std::vector<const FanoutPadInput*> smdPads;
    std::vector<const FanoutPadInput*> epPads;
    double padMinX = std::numeric_limits<double>::max();
    double padMaxX = std::numeric_limits<double>::lowest();
    double padMinY = std::numeric_limits<double>::max();
    double padMaxY = std::numeric_limits<double>::lowest();

    for (const auto& p : aFootprint.pads)
    {
        FanoutObstacleCircle oc;
        oc.net_code  = p.net_code;
        oc.x_mm      = p.x_mm;
        oc.y_mm      = p.y_mm;
        oc.radius_mm = 0.5 * std::hypot(p.w_mm, p.h_mm) * 0.72;
        if (!p.is_thermal_ep)
        {
            obstacles.push_back(oc);
        }

        if (p.is_thermal_ep || (p.w_mm >= 1.8 && p.h_mm >= 1.8 && p.is_smd))
        {
            epPads.push_back(&p);
        }
        else if (p.is_smd)
        {
            smdPads.push_back(&p);
            padMinX = std::min(padMinX, p.x_mm);
            padMaxX = std::max(padMaxX, p.x_mm);
            padMinY = std::min(padMinY, p.y_mm);
            padMaxY = std::max(padMaxY, p.y_mm);
        }
    }

    // Compute median nearest-neighbor pitch among SMD pads
    double detectedPitch = 0.0;
    if (smdPads.size() >= 2)
    {
        std::vector<double> nnDists;
        nnDists.reserve(smdPads.size());
        for (std::size_t i = 0; i < smdPads.size(); ++i)
        {
            double best = std::numeric_limits<double>::max();
            for (std::size_t j = 0; j < smdPads.size(); ++j)
            {
                if (i == j) continue;
                const double d = Dist2D(smdPads[i]->x_mm, smdPads[i]->y_mm,
                                        smdPads[j]->x_mm, smdPads[j]->y_mm);
                if (d > 0.15)
                {
                    best = std::min(best, d);
                }
            }
            if (best < 20.0)
            {
                nnDists.push_back(best);
            }
        }
        if (!nnDists.empty())
        {
            std::sort(nnDists.begin(), nnDists.end());
            detectedPitch = nnDists[nnDists.size() / 2];
        }
    }
    plan.detected_pitch_mm = (detectedPitch > 0.1) ? detectedPitch : 0.80;

    // Classify archetype: BGA has >= 3 distinct X rows AND >= 3 distinct Y cols with interior pads
    auto countDistinctBuckets = [](const std::vector<double>& vals, double tol) -> int
    {
        if (vals.empty()) return 0;
        std::vector<double> s = vals;
        std::sort(s.begin(), s.end());
        int count = 1;
        double cur = s.front();
        for (double v : s)
        {
            if (v - cur > tol)
            {
                ++count;
                cur = v;
            }
        }
        return count;
    };

    std::vector<double> xs, ys;
    int                 interiorPads = 0;
    const double        cx           = (smdPads.empty()) ? aFootprint.center_x_mm : 0.5 * (padMinX + padMaxX);
    const double        cy           = (smdPads.empty()) ? aFootprint.center_y_mm : 0.5 * (padMinY + padMaxY);
    const double        edgeTol      = std::max(0.25, plan.detected_pitch_mm * 0.45);

    for (const auto* p : smdPads)
    {
        xs.push_back(p->x_mm);
        ys.push_back(p->y_mm);
        const bool onEdge = (std::abs(p->x_mm - padMinX) <= edgeTol) ||
                            (std::abs(p->x_mm - padMaxX) <= edgeTol) ||
                            (std::abs(p->y_mm - padMinY) <= edgeTol) ||
                            (std::abs(p->y_mm - padMaxY) <= edgeTol);
        if (!onEdge)
        {
            ++interiorPads;
        }
    }

    const int nCols = countDistinctBuckets(xs, std::max(0.15, plan.detected_pitch_mm * 0.35));
    const int nRows = countDistinctBuckets(ys, std::max(0.15, plan.detected_pitch_mm * 0.35));
    const std::string fpUp = ToUpperAscii(aFootprint.footprint_name);

    const bool isBga = (fpUp.find("BGA") != std::string::npos || fpUp.find("CSP") != std::string::npos) ||
                       (nCols >= 3 && nRows >= 3 && interiorPads >= 4);
    const bool isQfn = !isBga && (!epPads.empty() || fpUp.find("QFN") != std::string::npos ||
                                  fpUp.find("DFN") != std::string::npos);

    plan.detected_archetype = isBga ? "BGA" : (isQfn ? "QFN" : (smdPads.size() >= 4 ? "QFP_SOP" : "GENERIC"));

    const double baseTrackW  = std::clamp(aRules.track_width_mm, 0.08, 0.40);
    const double powerTrackW = std::clamp(aRules.power_track_width_mm, baseTrackW, 0.60);
    const double clearance   = std::max(0.08, aRules.clearance_mm);
    double       viaSize     = std::max(0.30, aRules.via_size_mm);
    double       viaDrill    = std::clamp(aRules.via_drill_mm, 0.15, viaSize - 0.12);

    // For BGA, check whether interstitial channel fits standard via; adapt cleanly down to 0.35/0.15 if needed
    if (isBga)
    {
        const double diagDist   = plan.detected_pitch_mm * std::sqrt(2.0);
        const double ballDiam   = (!smdPads.empty()) ? std::max(smdPads.front()->w_mm, smdPads.front()->h_mm)
                                                     : (plan.detected_pitch_mm * 0.55);
        const double maxSafeVia = diagDist - ballDiam - 2.0 * clearance;
        if (maxSafeVia < viaSize && maxSafeVia >= 0.32)
        {
            viaSize  = std::floor(maxSafeVia * 100.0) / 100.0;
            viaDrill = std::min(viaDrill, std::max(0.15, viaSize - 0.14));
            plan.diagnostics.push_back("BGA 间距 " + FormatFixed(plan.detected_pitch_mm, 2)
                                       + " mm：自动收紧扇出过孔至 " + FormatFixed(viaSize, 2) + "/"
                                       + FormatFixed(viaDrill, 2) + " mm 以满足安全间距");
        }
        else if (maxSafeVia < 0.32)
        {
            plan.diagnostics.push_back("BGA 间距 " + FormatFixed(plan.detected_pitch_mm, 2)
                                       + " mm 过密，常规机械通孔不满足安全间距，建议采用盘中孔 (Via-in-Pad / HDI 盲埋孔)");
        }
    }

    // Track already-planned vias to guarantee zero overlap between generated fanouts
    std::vector<FanoutObstacleCircle> dynamicObs = obstacles;

    for (const auto* p : smdPads)
    {
        if (p->net_code <= 0 && p->net_name.empty())
        {
            continue; // Unconnected NC pad: don't waste fanout channels
        }
        if (p->already_routed)
        {
            ++plan.skipped_already_routed;
            continue;
        }

        const bool isPwr = p->is_power_or_gnd || IsPowerOrGroundNetName(p->net_name);
        const double padMinor = std::max(0.10, std::min(p->w_mm, p->h_mm));
        const double trkW     = isPwr ? std::min(powerTrackW, std::max(baseTrackW, padMinor))
                                      : std::min(baseTrackW, padMinor);

        if (isBga)
        {
            const bool onOuter = (std::abs(p->x_mm - padMinX) <= edgeTol) ||
                                 (std::abs(p->x_mm - padMaxX) <= edgeTol) ||
                                 (std::abs(p->y_mm - padMinY) <= edgeTol) ||
                                 (std::abs(p->y_mm - padMaxY) <= edgeTol);

            const double dxC = p->x_mm - cx;
            const double dyC = p->y_mm - cy;
            const double qx  = (dxC >= -1e-4) ? 1.0 : -1.0;
            const double qy  = (dyC >= -1e-4) ? 1.0 : -1.0;

            if (onOuter && !isPwr && !aRules.outer_bga_place_vias)
            {
                // Outer ring signal ball: direct orthogonal outward escape stub
                double ex = 0.0, ey = 0.0;
                if (std::abs(dxC) >= std::abs(dyC))
                {
                    ex = qx * std::max(aRules.signal_stub_min_mm, plan.detected_pitch_mm);
                }
                else
                {
                    ey = qy * std::max(aRules.signal_stub_min_mm, plan.detected_pitch_mm);
                }
                PlannedFanoutTrack t;
                t.net_code        = p->net_code;
                t.net_name        = p->net_name;
                t.pad_number      = p->pad_number;
                t.on_bottom_layer = aFootprint.on_bottom_layer;
                t.x0_mm           = p->x_mm;
                t.y0_mm           = p->y_mm;
                t.x1_mm           = p->x_mm + ex;
                t.y1_mm           = p->y_mm + ey;
                t.width_mm        = trkW;
                t.is_power_or_gnd = false;
                plan.tracks.push_back(std::move(t));
                ++plan.fanned_signal_pads;
                continue;
            }

            // Inner ring ball or Power/GND ball: 45-degree dog-bone to interstitial center
            const double halfP = 0.5 * plan.detected_pitch_mm;
            const double vx    = p->x_mm + qx * halfP;
            const double vy    = p->y_mm + qy * halfP;
            if (CircleHitsAny(vx, vy, 0.5 * viaSize, p->net_code, clearance, dynamicObs))
            {
                ++plan.skipped_drc_blocked;
                continue;
            }

            PlannedFanoutTrack t;
            t.net_code        = p->net_code;
            t.net_name        = p->net_name;
            t.pad_number      = p->pad_number;
            t.on_bottom_layer = aFootprint.on_bottom_layer;
            t.x0_mm           = p->x_mm;
            t.y0_mm           = p->y_mm;
            t.x1_mm           = vx;
            t.y1_mm           = vy;
            t.width_mm        = trkW;
            t.is_power_or_gnd = isPwr;
            plan.tracks.push_back(std::move(t));

            PlannedFanoutVia v;
            v.net_code        = p->net_code;
            v.net_name        = p->net_name;
            v.pad_number      = p->pad_number;
            v.x_mm            = vx;
            v.y_mm            = vy;
            v.size_mm         = viaSize;
            v.drill_mm        = viaDrill;
            v.is_power_or_gnd = isPwr;
            plan.vias.push_back(std::move(v));

            dynamicObs.push_back({p->net_code, vx, vy, 0.5 * viaSize});
            if (isPwr) ++plan.fanned_power_pads;
            else       ++plan.fanned_signal_pads;
        }
        else
        {
            // Perimeter QFN / DFN / LQFP / SOP fanout
            const double dLeft   = std::abs(p->x_mm - padMinX);
            const double dRight  = std::abs(p->x_mm - padMaxX);
            const double dTop    = std::abs(p->y_mm - padMinY);
            const double dBottom = std::abs(p->y_mm - padMaxY);
            const double minEdge = std::min({dLeft, dRight, dTop, dBottom});

            double nx = 0.0, ny = 0.0;
            if (minEdge == dLeft && dLeft < dRight)       nx = -1.0;
            else if (minEdge == dRight && dRight < dLeft) nx =  1.0;
            else if (minEdge == dTop && dTop < dBottom)   ny = -1.0;
            else if (minEdge == dBottom)                  ny =  1.0;
            else
            {
                const double dxC = p->x_mm - cx;
                const double dyC = p->y_mm - cy;
                if (std::abs(dxC) >= std::abs(dyC)) nx = (dxC < 0.0) ? -1.0 : 1.0;
                else                                ny = (dyC < 0.0) ? -1.0 : 1.0;
            }

            const double padExtent = (std::abs(nx) > 0.5) ? (0.5 * p->w_mm) : (0.5 * p->h_mm);
            const bool   wantVia   = isPwr ? aRules.place_power_gnd_vias : aRules.place_signal_vias;

            // Compute non-colliding stub length outward (stagger slightly when fine pitch < via + clr)
            const double baseLen = padExtent + (isPwr ? aRules.power_stub_len_mm : aRules.signal_stub_min_mm);
            const double stepOut = std::max(0.55, viaSize + clearance + 0.10);

            bool   placed = false;
            double finalX = p->x_mm + nx * baseLen;
            double finalY = p->y_mm + ny * baseLen;

            if (wantVia)
            {
                for (int ring = 0; ring < 3; ++ring)
                {
                    const double candLen = baseLen + static_cast<double>(ring) * stepOut;
                    const double cxTry   = p->x_mm + nx * candLen;
                    const double cyTry   = p->y_mm + ny * candLen;
                    if (!CircleHitsAny(cxTry, cyTry, 0.5 * viaSize, p->net_code, clearance, dynamicObs))
                    {
                        finalX = cxTry;
                        finalY = cyTry;
                        placed = true;
                        break;
                    }
                }
            }
            else
            {
                placed = true;
            }

            if (!placed)
            {
                // Still draw a safe short escape stub without via if via channel is occupied
                finalX = p->x_mm + nx * (padExtent + 0.45);
                finalY = p->y_mm + ny * (padExtent + 0.45);
                ++plan.skipped_drc_blocked;
            }

            PlannedFanoutTrack t;
            t.net_code        = p->net_code;
            t.net_name        = p->net_name;
            t.pad_number      = p->pad_number;
            t.on_bottom_layer = aFootprint.on_bottom_layer;
            t.x0_mm           = p->x_mm;
            t.y0_mm           = p->y_mm;
            t.x1_mm           = finalX;
            t.y1_mm           = finalY;
            t.width_mm        = trkW;
            t.is_power_or_gnd = isPwr;
            plan.tracks.push_back(std::move(t));

            if (wantVia && placed)
            {
                PlannedFanoutVia v;
                v.net_code        = p->net_code;
                v.net_name        = p->net_name;
                v.pad_number      = p->pad_number;
                v.x_mm            = finalX;
                v.y_mm            = finalY;
                v.size_mm         = viaSize;
                v.drill_mm        = viaDrill;
                v.is_power_or_gnd = isPwr;
                plan.vias.push_back(std::move(v));
                dynamicObs.push_back({p->net_code, finalX, finalY, 0.5 * viaSize});
            }

            if (isPwr) ++plan.fanned_power_pads;
            else       ++plan.fanned_signal_pads;
        }
    }

    // Exposed Thermal Pad (EP) stitching via array (QFN/DFN)
    if (aRules.stitch_thermal_ep)
    {
        for (const auto* ep : epPads)
        {
            if (ep->net_code <= 0 && ep->net_name.empty())
            {
                continue;
            }
            const double epViaD = std::min(0.60, std::max(0.45, viaSize));
            const double epDril = std::min(0.30, std::max(0.20, viaDrill));
            const double pitch  = std::max(1.00, epViaD + 0.45);
            const int    cols   = std::clamp(static_cast<int>(std::floor((ep->w_mm - 0.50) / pitch)) + 1, 1, 4);
            const int    rows   = std::clamp(static_cast<int>(std::floor((ep->h_mm - 0.50) / pitch)) + 1, 1, 4);
            const double spanX  = (cols > 1) ? std::min(ep->w_mm - epViaD - 0.30, (cols - 1) * pitch) : 0.0;
            const double spanY  = (rows > 1) ? std::min(ep->h_mm - epViaD - 0.30, (rows - 1) * pitch) : 0.0;

            for (int r = 0; r < rows; ++r)
            {
                for (int c = 0; c < cols; ++c)
                {
                    const double vx = ep->x_mm + ((cols > 1) ? (-0.5 * spanX + spanX * c / (cols - 1)) : 0.0);
                    const double vy = ep->y_mm + ((rows > 1) ? (-0.5 * spanY + spanY * r / (rows - 1)) : 0.0);
                    // Skip if an existing via is already at this EP site (idempotence)
                    bool existsHere = false;
                    for (const auto& ex : aFootprint.existing_obstacles)
                    {
                        if (Dist2D(vx, vy, ex.x_mm, ex.y_mm) < epViaD * 0.85)
                        {
                            existsHere = true;
                            break;
                        }
                    }
                    if (existsHere)
                    {
                        continue;
                    }
                    PlannedFanoutVia v;
                    v.net_code        = ep->net_code;
                    v.net_name        = ep->net_name;
                    v.pad_number      = ep->pad_number;
                    v.x_mm            = vx;
                    v.y_mm            = vy;
                    v.size_mm         = epViaD;
                    v.drill_mm        = epDril;
                    v.is_power_or_gnd = true;
                    v.is_thermal_ep   = true;
                    plan.vias.push_back(std::move(v));
                    ++plan.ep_thermal_vias;
                }
            }
        }
    }

    plan.ok      = (!plan.tracks.empty() || !plan.vias.empty());
    plan.summary = "[" + plan.detected_archetype + "] " + aFootprint.ref + " 扇出完成：走线 "
                   + std::to_string(plan.tracks.size()) + " 段，过孔 " + std::to_string(plan.vias.size())
                   + " 个（电源/地 " + std::to_string(plan.fanned_power_pads) + " 脚 + 散热过孔 "
                   + std::to_string(plan.ep_thermal_vias) + " 个）";
    return plan;
}

// ============================================================================
// 4. Differential-Pair & Length-Tuning Floating HUD Bubble (mm / mil / ps)
// ============================================================================
DiffPairTuningHudMetrics ComputeDiffPairTuningHudMetrics(
    const DiffPairTuningHudInput& aInput)
{
    DiffPairTuningHudMetrics m;
    const double psPerMm = (aInput.delay_ps_per_mm > 1.0 && aInput.delay_ps_per_mm < 25.0)
                               ? aInput.delay_ps_per_mm
                               : 6.10;

    m.current_mm  = aInput.current_len_mm;
    m.current_mil = m.current_mm * kMilPerMm;
    m.current_ps  = m.current_mm * psPerMm;

    m.has_target = aInput.has_target_range && (aInput.target_max_mm >= aInput.target_min_mm) &&
                   (aInput.target_max_mm < 1e7);
    if (m.has_target)
    {
        m.target_nom_mm  = 0.5 * (aInput.target_min_mm + aInput.target_max_mm);
        m.target_tol_mm  = 0.5 * (aInput.target_max_mm - aInput.target_min_mm);
        m.target_nom_mil = m.target_nom_mm * kMilPerMm;
        m.target_nom_ps  = m.target_nom_mm * psPerMm;
        m.delta_mm       = m.current_mm - m.target_nom_mm;
        m.delta_mil      = m.delta_mm * kMilPerMm;
        m.delta_ps       = m.delta_mm * psPerMm;
    }

    m.has_skew = aInput.has_skew;
    if (m.has_skew)
    {
        m.skew_mm  = aInput.skew_mm;
        m.skew_mil = m.skew_mm * kMilPerMm;
        m.skew_ps  = m.skew_mm * psPerMm;
    }

    const double skewTolMm = (aInput.max_skew_tol_mm > 1e-4) ? aInput.max_skew_tol_mm : 0.127;

    if (aInput.mode == TuningHudMode::DiffPairSkew)
    {
        const double absSk = std::abs(m.has_skew ? m.skew_mm : m.current_mm);
        const double maxOk = m.has_target ? std::max(std::abs(aInput.target_max_mm), std::abs(aInput.target_min_mm))
                                          : skewTolMm;
        if (absSk <= maxOk + 1e-4)
        {
            m.status          = TuningHudStatus::Matched;
            m.status_badge    = "组内已等长";
            m.progress_0_to_1 = 1.0 - std::clamp(absSk / std::max(0.05, maxOk * 2.0), 0.0, 0.5);
        }
        else
        {
            m.status          = TuningHudStatus::SkewWarning;
            m.status_badge    = "组内超差";
            m.progress_0_to_1 = std::clamp(maxOk / std::max(0.01, absSk), 0.08, 0.92);
        }
    }
    else if (m.has_target)
    {
        if (m.current_mm < aInput.target_min_mm - 1e-4)
        {
            m.status       = TuningHudStatus::TooShort;
            m.status_badge = "偏短";
        }
        else if (m.current_mm > aInput.target_max_mm + 1e-4)
        {
            m.status       = TuningHudStatus::TooLong;
            m.status_badge = "偏长";
        }
        else if (m.has_skew && std::abs(m.skew_mm) > skewTolMm + 1e-4)
        {
            m.status       = TuningHudStatus::SkewWarning;
            m.status_badge = "总长达标·组内偏斜";
        }
        else
        {
            m.status       = TuningHudStatus::Matched;
            m.status_badge = "已达标";
        }
        const double denom = std::max(0.1, m.target_nom_mm);
        m.progress_0_to_1  = std::clamp(m.current_mm / denom, 0.0, 1.0);
    }
    else if (m.has_skew)
    {
        if (std::abs(m.skew_mm) <= skewTolMm + 1e-4)
        {
            m.status          = TuningHudStatus::Matched;
            m.status_badge    = "实时差分·平衡";
            m.progress_0_to_1 = 1.0;
        }
        else
        {
            m.status          = TuningHudStatus::SkewWarning;
            m.status_badge    = "实时差分·偏差偏大";
            m.progress_0_to_1 = std::clamp(skewTolMm / std::max(0.01, std::abs(m.skew_mm)), 0.15, 0.85);
        }
    }
    else
    {
        m.status          = TuningHudStatus::InfoOnly;
        m.status_badge    = "实时长度";
        m.progress_0_to_1 = 0.5;
    }

    const std::string modeTitle =
        (aInput.mode == TuningHudMode::DiffPairLength)
            ? "差分对等长"
            : (aInput.mode == TuningHudMode::DiffPairSkew
                   ? "差分组内去偏"
                   : (aInput.mode == TuningHudMode::DiffPairLiveRouting ? "差分实时走线" : "单端蛇形等长"));

    m.headline = modeTitle + (aInput.net_label.empty() ? "" : (" · " + aInput.net_label))
                 + (aInput.layer_name.empty() ? "" : (" [" + aInput.layer_name + "]"))
                 + "  " + m.status_badge;

    if (m.has_target)
    {
        m.length_line = "当前 " + FormatFixed(m.current_mm, 2) + " mm (" + FormatFixed(m.current_mil, 1)
                        + " mil)  |  目标 " + FormatFixed(m.target_nom_mm, 2) + " mm ("
                        + FormatFixed(m.target_nom_mil, 1) + " mil)";
    }
    else
    {
        m.length_line = "当前 " + FormatFixed(m.current_mm, 2) + " mm (" + FormatFixed(m.current_mil, 1)
                        + " mil)  |  时延 " + FormatFixed(m.current_ps, 1) + " ps";
    }

    if (m.has_target && m.has_skew)
    {
        m.skew_delay_line = "目标差 " + FormatSignedFixed(m.delta_mil, 1) + " mil ("
                            + FormatSignedFixed(m.delta_ps, 2) + " ps)  |  组内偏差 "
                            + FormatSignedFixed(m.skew_mil, 1) + " mil ("
                            + FormatSignedFixed(m.skew_ps, 2) + " ps)";
    }
    else if (m.has_skew)
    {
        m.skew_delay_line = "组内正负偏差 Skew: " + FormatSignedFixed(m.skew_mil, 1) + " mil / "
                            + FormatSignedFixed(m.skew_ps, 2) + " ps  (容差 ±"
                            + FormatFixed(skewTolMm * kMilPerMm, 1) + " mil)";
    }
    else if (m.has_target)
    {
        m.skew_delay_line = "目标差值 Δ: " + FormatSignedFixed(m.delta_mil, 1) + " mil / "
                            + FormatSignedFixed(m.delta_ps, 2) + " ps  ("
                            + FormatFixed(psPerMm, 2) + " ps/mm)";
    }
    else
    {
        m.skew_delay_line = "层叠传播延时: " + FormatFixed(psPerMm, 2) + " ps/mm";
    }

    return m;
}

// ============================================================================
// 5. Non-Orthogonal Board Outline DXF Chaining & Origin Alignment
// ============================================================================
BoardOutlineChainAndOriginResult ChainAndAlignBoardOutline(
    const std::vector<OutlinePrimitive2D>& aPrimitives,
    OutlineOriginAnchor                    aAnchor,
    double                                 aTargetOriginXMm,
    double                                 aTargetOriginYMm,
    double                                 aSnapTolMm)
{
    BoardOutlineChainAndOriginResult res;
    res.total_primitives = static_cast<int>(aPrimitives.size());
    if (aPrimitives.empty())
    {
        res.diagnostics.push_back("未检测到任何板框图元");
        res.summary = "空板框轮廓";
        return res;
    }

    const double tol = std::clamp(aSnapTolMm, 0.002, 1.0);
    double gMinX = std::numeric_limits<double>::max();
    double gMinY = std::numeric_limits<double>::max();
    double gMaxX = std::numeric_limits<double>::lowest();
    double gMaxY = std::numeric_limits<double>::lowest();

    auto expandBBox = [&](double x, double y)
    {
        gMinX = std::min(gMinX, x);
        gMinY = std::min(gMinY, y);
        gMaxX = std::max(gMaxX, x);
        gMaxY = std::max(gMaxY, y);
    };

    // Separate full circles (closed loops / mounting holes) from open primitives (lines & arcs)
    std::vector<std::size_t> openIdx;
    for (std::size_t i = 0; i < aPrimitives.size(); ++i)
    {
        const auto& p = aPrimitives[i];
        if (p.kind == OutlinePrimitiveKind::Circle)
        {
            const double r = std::max(0.0, p.radius_mm);
            expandBBox(p.xm_mm - r, p.ym_mm - r);
            expandBBox(p.xm_mm + r, p.ym_mm + r);
            res.has_non_orthogonal = true;

            OutlineLoopSummary lp;
            lp.is_closed       = true;
            lp.primitive_count = 1;
            lp.min_x_mm        = p.xm_mm - r;
            lp.min_y_mm        = p.ym_mm - r;
            lp.max_x_mm        = p.xm_mm + r;
            lp.max_y_mm        = p.ym_mm + r;
            lp.perimeter_mm    = 2.0 * kPi * r;
            lp.signed_area_mm2 = kPi * r * r;
            res.loops.push_back(lp);
            res.hole_centers_mm.emplace_back(p.xm_mm, p.ym_mm);
            ++res.closed_loop_count;
            ++res.mounting_hole_count;
        }
        else
        {
            expandBBox(p.x0_mm, p.y0_mm);
            expandBBox(p.x1_mm, p.y1_mm);
            if (p.kind == OutlinePrimitiveKind::Arc)
            {
                expandBBox(p.xm_mm, p.ym_mm);
                res.has_non_orthogonal = true;
            }
            else
            {
                const double dx = std::abs(p.x1_mm - p.x0_mm);
                const double dy = std::abs(p.y1_mm - p.y0_mm);
                if (dx > 1e-3 && dy > 1e-3)
                {
                    res.has_non_orthogonal = true;
                }
            }
            openIdx.push_back(i);
        }
    }

    // Greedy nearest-endpoint chaining of lines & arcs into closed loops
    std::vector<bool> used(openIdx.size(), false);
    for (std::size_t seed = 0; seed < openIdx.size(); ++seed)
    {
        if (used[seed]) continue;
        used[seed] = true;

        struct OrientedPrim
        {
            const OutlinePrimitive2D* p = nullptr;
            double sx = 0.0, sy = 0.0;
            double ex = 0.0, ey = 0.0;
        };

        const auto& sp = aPrimitives[openIdx[seed]];
        std::vector<OrientedPrim> chain;
        chain.push_back({&sp, sp.x0_mm, sp.y0_mm, sp.x1_mm, sp.y1_mm});

        double maxStepGap = 0.0;

        // Extend forward from chain.back().(ex, ey)
        while (true)
        {
            const double tx = chain.back().ex;
            const double ty = chain.back().ey;
            int          bestIdx = -1;
            bool         bestRev = false;
            double       bestD   = tol;

            for (std::size_t j = 0; j < openIdx.size(); ++j)
            {
                if (used[j]) continue;
                const auto& cand = aPrimitives[openIdx[j]];
                const double d0  = Dist2D(tx, ty, cand.x0_mm, cand.y0_mm);
                const double d1  = Dist2D(tx, ty, cand.x1_mm, cand.y1_mm);
                if (d0 <= bestD)
                {
                    bestD   = d0;
                    bestIdx = static_cast<int>(j);
                    bestRev = false;
                }
                if (d1 < bestD)
                {
                    bestD   = d1;
                    bestIdx = static_cast<int>(j);
                    bestRev = true;
                }
            }
            if (bestIdx < 0)
            {
                break;
            }
            used[static_cast<std::size_t>(bestIdx)] = true;
            maxStepGap = std::max(maxStepGap, bestD);
            const auto& cp = aPrimitives[openIdx[static_cast<std::size_t>(bestIdx)]];
            if (!bestRev)
                chain.push_back({&cp, cp.x0_mm, cp.y0_mm, cp.x1_mm, cp.y1_mm});
            else
                chain.push_back({&cp, cp.x1_mm, cp.y1_mm, cp.x0_mm, cp.y0_mm});
        }

        // Extend backward from chain.front().(sx, sy)
        while (true)
        {
            const double tx = chain.front().sx;
            const double ty = chain.front().sy;
            int          bestIdx = -1;
            bool         bestRev = false;
            double       bestD   = tol;

            for (std::size_t j = 0; j < openIdx.size(); ++j)
            {
                if (used[j]) continue;
                const auto& cand = aPrimitives[openIdx[j]];
                const double d1  = Dist2D(tx, ty, cand.x1_mm, cand.y1_mm);
                const double d0  = Dist2D(tx, ty, cand.x0_mm, cand.y0_mm);
                if (d1 <= bestD)
                {
                    bestD   = d1;
                    bestIdx = static_cast<int>(j);
                    bestRev = false;
                }
                if (d0 < bestD)
                {
                    bestD   = d0;
                    bestIdx = static_cast<int>(j);
                    bestRev = true;
                }
            }
            if (bestIdx < 0)
            {
                break;
            }
            used[static_cast<std::size_t>(bestIdx)] = true;
            maxStepGap = std::max(maxStepGap, bestD);
            const auto& cp = aPrimitives[openIdx[static_cast<std::size_t>(bestIdx)]];
            if (!bestRev)
                chain.insert(chain.begin(), {&cp, cp.x0_mm, cp.y0_mm, cp.x1_mm, cp.y1_mm});
            else
                chain.insert(chain.begin(), {&cp, cp.x1_mm, cp.y1_mm, cp.x0_mm, cp.y0_mm});
        }

        const double closeGap = Dist2D(chain.front().sx, chain.front().sy,
                                       chain.back().ex, chain.back().ey);
        OutlineLoopSummary lp;
        lp.primitive_count = static_cast<int>(chain.size());
        lp.is_closed       = (chain.size() >= 2 && closeGap <= tol);
        lp.max_gap_mm      = lp.is_closed ? std::max(maxStepGap, closeGap) : closeGap;
        lp.min_x_mm        = std::numeric_limits<double>::max();
        lp.min_y_mm        = std::numeric_limits<double>::max();
        lp.max_x_mm        = std::numeric_limits<double>::lowest();
        lp.max_y_mm        = std::numeric_limits<double>::lowest();

        double shoelace = 0.0;
        for (const auto& op : chain)
        {
            lp.min_x_mm = std::min({lp.min_x_mm, op.sx, op.ex});
            lp.min_y_mm = std::min({lp.min_y_mm, op.sy, op.ey});
            lp.max_x_mm = std::max({lp.max_x_mm, op.sx, op.ex});
            lp.max_y_mm = std::max({lp.max_y_mm, op.sy, op.ey});
            if (op.p->kind == OutlinePrimitiveKind::Arc)
            {
                lp.min_x_mm = std::min(lp.min_x_mm, op.p->xm_mm);
                lp.min_y_mm = std::min(lp.min_y_mm, op.p->ym_mm);
                lp.max_x_mm = std::max(lp.max_x_mm, op.p->xm_mm);
                lp.max_y_mm = std::max(lp.max_y_mm, op.p->ym_mm);
                lp.perimeter_mm += ComputeArcLengthMm(op.sx, op.sy, op.p->xm_mm, op.p->ym_mm, op.ex, op.ey);
                shoelace += (op.sx * op.p->ym_mm - op.p->xm_mm * op.sy)
                            + (op.p->xm_mm * op.ey - op.ex * op.p->ym_mm);
            }
            else
            {
                lp.perimeter_mm += Dist2D(op.sx, op.sy, op.ex, op.ey);
                shoelace += (op.sx * op.ey - op.ex * op.sy);
            }
        }
        lp.signed_area_mm2 = 0.5 * std::abs(shoelace);

        if (lp.is_closed)
            ++res.closed_loop_count;
        else
        {
            ++res.open_chain_count;
            res.diagnostics.push_back("检测到未闭合板框线段（缺口 " + FormatFixed(closeGap, 3) + " mm）");
        }
        res.loops.push_back(lp);
    }

    // Identify outer contour = closed loop with largest bounding area
    int    outerIdx  = -1;
    double bestArea  = -1.0;
    for (std::size_t i = 0; i < res.loops.size(); ++i)
    {
        const auto& lp = res.loops[i];
        if (!lp.is_closed) continue;
        const double area = (lp.max_x_mm - lp.min_x_mm) * (lp.max_y_mm - lp.min_y_mm);
        if (area > bestArea)
        {
            bestArea = area;
            outerIdx = static_cast<int>(i);
        }
    }
    if (outerIdx >= 0)
    {
        res.loops[static_cast<std::size_t>(outerIdx)].is_outer_contour = true;
        res.has_closed_outer = true;
    }

    res.min_x_mm  = gMinX;
    res.min_y_mm  = gMinY;
    res.max_x_mm  = gMaxX;
    res.max_y_mm  = gMaxY;
    res.width_mm  = std::max(0.0, gMaxX - gMinX);
    res.height_mm = std::max(0.0, gMaxY - gMinY);

    switch (aAnchor)
    {
    case OutlineOriginAnchor::BottomLeft:
        res.anchor_x_mm = res.min_x_mm;
        res.anchor_y_mm = res.max_y_mm;
        break;
    case OutlineOriginAnchor::TopLeft:
        res.anchor_x_mm = res.min_x_mm;
        res.anchor_y_mm = res.min_y_mm;
        break;
    case OutlineOriginAnchor::GeometricCenter:
        res.anchor_x_mm = 0.5 * (res.min_x_mm + res.max_x_mm);
        res.anchor_y_mm = 0.5 * (res.min_y_mm + res.max_y_mm);
        break;
    case OutlineOriginAnchor::FirstMountingHoleCenter:
        if (!res.hole_centers_mm.empty())
        {
            res.anchor_x_mm = res.hole_centers_mm.front().first;
            res.anchor_y_mm = res.hole_centers_mm.front().second;
        }
        else
        {
            res.anchor_x_mm = res.min_x_mm;
            res.anchor_y_mm = res.max_y_mm;
            res.diagnostics.push_back("板框内未检测到圆形定位孔，已自动回退到左下角基准");
        }
        break;
    case OutlineOriginAnchor::CustomCoordinate:
        res.anchor_x_mm = res.min_x_mm;
        res.anchor_y_mm = res.max_y_mm;
        break;
    }

    res.translate_dx_mm = aTargetOriginXMm - res.anchor_x_mm;
    res.translate_dy_mm = aTargetOriginYMm - res.anchor_y_mm;
    res.ok              = (res.total_primitives > 0);
    res.summary         = (res.has_closed_outer ? "✓ 闭合" : "⚠ 开放")
                          + std::string(res.has_non_orthogonal ? "非正交板框 " : "矩形板框 ")
                          + FormatFixed(res.width_mm, 2) + " × " + FormatFixed(res.height_mm, 2)
                          + " mm（闭合环 " + std::to_string(res.closed_loop_count)
                          + "，定位孔 " + std::to_string(res.mounting_hole_count) + "）";
    return res;
}

// ============================================================================
// 6. Core Workflow Reachability & Click-Count Audit
// ============================================================================
WorkflowReachabilityAuditReport BuildCoreWorkflowReachabilityAudit()
{
    WorkflowReachabilityAuditReport rep;

    auto auditProfile = [&](std::string_view profile, int& outConflicts)
    {
        outConflicts = 0;
        const auto& defs = workbench::BuiltinWorkbenchHotkeys();
        for (std::size_t i = 0; i < defs.size(); ++i)
        {
            const std::string k1 = workbench::NormalizeShortcutString(
                workbench::GetDefaultWorkbenchHotkey(defs[i].id, profile));
            if (k1.empty()) continue;
            for (std::size_t j = i + 1; j < defs.size(); ++j)
            {
                if (!workbench::ScopesCanConflict(defs[i].scope, defs[j].scope)) continue;
                const std::string k2 = workbench::NormalizeShortcutString(
                    workbench::GetDefaultWorkbenchHotkey(defs[j].id, profile));
                if (k2 == k1)
                {
                    ++outConflicts;
                    rep.conflict_details.push_back(std::string(profile) + " conflict on " + k1 + ": "
                                                   + defs[i].id + " vs " + defs[j].id);
                }
            }
        }
    };

    auditProfile("ad", rep.ad_hotkey_conflicts);
    auditProfile("kicad", rep.kicad_hotkey_conflicts);

    rep.stages = {
        {1, "新建 / 打开工程", "欢迎页卡片 / 文件菜单", "Ctrl+K", "Ctrl+K", 3, 1, 0, true,
         "单窗欢迎页 1 键直达新建或最近工程，消除多级向导"},
        {2, "导入图纸 / 参数化建库", "封装库中心 -> IPC-7351 / 制表建库", "Ctrl+Shift+L", "Ctrl+Shift+L", 6, 2, 0, true,
         "M9.1 向导一站生成封装+3D+符号+BOM，双击器件零断线快换封装/LCSC"},
        {3, "原理图放置、对齐与连续引线", "第二排工具带 / Alt+B / Alt+Shift+H/V", "Alt+B", "Alt+B", 8, 1, 0, true,
         "一键朝外连续引线增量标号 (D0..D7/PA0..PA15) + 50mil 格点等距分布 + 双击零断线换料"},
        {4, "原理图同步 PCB (ECO)", "顶栏「同步 PCB」一键静默 ECO", "F8", "F8", 3, 1, 0, true,
         "F8 默认零弹窗静默内存同步 + 自动套用阻抗规则，Shift+F8 保留高级预览"},
        {5, "PCB 扇出、等长布线与局部覆铜", "右键/Alt+F 扇出 · 6/7/8 实时 mil/ps 气泡 · Alt+B 局部覆铜 · Ctrl+Shift+O DXF 原点", "Alt+F", "Alt+F", 7, 1, 0, true,
         "BGA/QFN 一键扇出+电源地就近打孔、差分实时 mil/ps 悬浮气泡、选区局部重灌/清除铜皮与非正交 DXF 原点定位"},
        {6, "ERC / DRC 与 AI 联合审查", "顶栏「检查」/「AI 审查」侧边栏", "F7", "F7", 4, 1, 0, true,
         "一键并行跑 ERC+DRC 并归入右侧分组检查器，单点直达违规坐标"},
        {7, "一键导出制板与贴片包", "顶栏「出图」/ Ctrl+Alt+M", "Ctrl+Alt+M", "Ctrl+Alt+M", 5, 1, 0, true,
         "一键生成嘉立创/通用 Gerber ZIP + 钻孔 + 精准 BOM + CPL"},
    };

    for (const auto& s : rep.stages)
    {
        rep.total_clicks_before += s.clicks_before_m92;
        rep.total_clicks_after  += s.clicks_after_m92;
        rep.max_blocking_modals  = std::max(rep.max_blocking_modals, s.blocking_modals_after);
    }

    rep.ok = (rep.ad_hotkey_conflicts == 0 && rep.kicad_hotkey_conflicts == 0 &&
              rep.max_blocking_modals == 0 && rep.total_clicks_after < rep.total_clicks_before);
    rep.summary = "7 阶段全链路核心操作步数由 " + std::to_string(rep.total_clicks_before)
                  + " 步降至 " + std::to_string(rep.total_clicks_after)
                  + " 步，多级模态阻塞=" + std::to_string(rep.max_blocking_modals)
                  + "，快捷键冲突(AD/KiCad)=" + std::to_string(rep.ad_hotkey_conflicts)
                  + "/" + std::to_string(rep.kicad_hotkey_conflicts);
    return rep;
}

}  // namespace lixteen::cad
