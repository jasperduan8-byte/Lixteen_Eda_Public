#include <lixteen/cad/sch_pro_ops.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>

namespace lixteen::cad
{
namespace
{

int64_t SnapToGrid(int64_t aVal, int64_t aGrid)
{
    if (aGrid <= 1)
        return aVal;
    const double scaled = static_cast<double>(aVal) / static_cast<double>(aGrid);
    return static_cast<int64_t>(std::llround(scaled)) * aGrid;
}

std::string ToLowerAscii(std::string_view aStr)
{
    std::string out;
    out.reserve(aStr.size());
    for (unsigned char c : aStr)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::string TrimAscii(std::string_view aStr)
{
    std::size_t b = 0;
    while (b < aStr.size() && std::isspace(static_cast<unsigned char>(aStr[b])))
        ++b;
    std::size_t e = aStr.size();
    while (e > b && std::isspace(static_cast<unsigned char>(aStr[e - 1])))
        --e;
    return std::string(aStr.substr(b, e - b));
}

bool IsZeroLength(const SchPointI& a, const SchPointI& b, int64_t aTol)
{
    return std::llabs(a.x - b.x) <= aTol && std::llabs(a.y - b.y) <= aTol;
}

// Projects point p onto the infinite line (a -> b).
// Returns {ok_collinear, t_along_axis, perp_distance_iu} where t is in [0, len] on [a, b].
struct LineProjection
{
    bool   valid     = false;
    double t         = 0.0;  // Distance along unit vector u from a
    double perp_dist = 0.0;
    double seg_len   = 0.0;
    double ux        = 0.0;
    double uy        = 0.0;
};

LineProjection ProjectOntoLine(const SchPointI& a, const SchPointI& b, const SchPointI& p)
{
    LineProjection res;
    const double   dx  = static_cast<double>(b.x - a.x);
    const double   dy  = static_cast<double>(b.y - a.y);
    const double   len = std::hypot(dx, dy);
    if (len < 1.0)
        return res;

    res.valid     = true;
    res.seg_len   = len;
    res.ux        = dx / len;
    res.uy        = dy / len;
    const double px = static_cast<double>(p.x - a.x);
    const double py = static_cast<double>(p.y - a.y);
    res.t         = px * res.ux + py * res.uy;
    res.perp_dist = std::fabs(px * (-res.uy) + py * res.ux);
    return res;
}

SchPointI PointAtT(const SchPointI& a, const SchPointI& b, double aT, double aSegLen)
{
    if (aSegLen < 1.0)
        return a;
    const double frac = aT / aSegLen;
    return SchPointI{
        a.x + static_cast<int64_t>(std::llround(static_cast<double>(b.x - a.x) * frac)),
        a.y + static_cast<int64_t>(std::llround(static_cast<double>(b.y - a.y) * frac))
    };
}

// Checks whether a set of 1D intervals [s, e] continuously covers [0, targetLen].
bool IntervalsCoverSpan(std::vector<std::pair<double, double>> aIntervals,
                        double                                 aTargetLen,
                        double                                 aTol)
{
    if (aIntervals.empty())
        return false;

    std::sort(aIntervals.begin(), aIntervals.end(),
              [](const auto& lhs, const auto& rhs)
              {
                  return lhs.first < rhs.first;
              });

    double coveredEnd = -1e18;
    bool   started    = false;

    for (const auto& [lo, hi] : aIntervals)
    {
        if (hi < -aTol)
            continue;
        if (!started)
        {
            if (lo > aTol)
                return false;
            started    = true;
            coveredEnd = hi;
        }
        else
        {
            if (lo > coveredEnd + aTol)
                return false;
            if (hi > coveredEnd)
                coveredEnd = hi;
        }
        if (coveredEnd >= aTargetLen - aTol)
            return true;
    }

    return started && coveredEnd >= aTargetLen - aTol;
}

int64_t BoxOverlapArea(const SchBoxI& a, const SchBoxI& b)
{
    const int64_t ox = std::min(a.max_x, b.max_x) - std::max(a.min_x, b.min_x);
    const int64_t oy = std::min(a.max_y, b.max_y) - std::max(a.min_y, b.min_y);
    if (ox <= 0 || oy <= 0)
        return 0;
    return ox * oy;
}

bool PointInExpandedBox(const SchPointI& p, const SchBoxI& b, int64_t pad)
{
    return p.x >= b.min_x - pad && p.x <= b.max_x + pad &&
           p.y >= b.min_y - pad && p.y <= b.max_y + pad;
}

bool IsDigitOnlyDifference(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    bool hasDiff = false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        const unsigned char ca = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(a[i])));
        const unsigned char cb = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(b[i])));
        if (ca != cb)
        {
            if (!std::isdigit(ca) || !std::isdigit(cb))
                return false;
            hasDiff = true;
        }
    }
    return hasDiff;
}

bool IsDiffPairSibling(std::string_view a, std::string_view b)
{
    const std::string la = ToLowerAscii(a);
    const std::string lb = ToLowerAscii(b);

    static constexpr std::array<std::pair<std::string_view, std::string_view>, 8> kPairs = {{
        {"_p", "_n"}, {"_n", "_p"},
        {"_dp", "_dn"}, {"_dn", "_dp"},
        {"+", "-"}, {"-", "+"},
        {"_tx", "_rx"}, {"_rx", "_tx"}
    }};

    for (const auto& [sa, sb] : kPairs)
    {
        if (la.size() > sa.size() && lb.size() > sb.size() &&
            la.ends_with(sa) && lb.ends_with(sb) &&
            la.substr(0, la.size() - sa.size()) == lb.substr(0, lb.size() - sb.size()))
        {
            return true;
        }
    }

    // Also handle trailing single P/N like DP vs DN or D+ vs D-
    if (la.size() >= 2 && la.size() == lb.size() &&
        la.substr(0, la.size() - 1) == lb.substr(0, lb.size() - 1))
    {
        const char ca = la.back();
        const char cb = lb.back();
        if ((ca == 'p' && cb == 'n') || (ca == 'n' && cb == 'p') ||
            (ca == 'p' && cb == 'm') || (ca == 'm' && cb == 'p'))
        {
            return true;
        }
    }

    return false;
}

}  // namespace

// ============================================================================
// 1. PlanTwoPinWireCuts
// ============================================================================
WireCutPlan PlanTwoPinWireCuts(
    const SchPointI&                    aPinA,
    const SchPointI&                    aPinB,
    const std::vector<SchWireSegInput>& aWires,
    const std::vector<SchPointI>&       aForbiddenInteriorNodes,
    int64_t                             aToleranceIU)
{
    WireCutPlan plan;
    plan.pin_a = aPinA;
    plan.pin_b = aPinB;

    if (IsZeroLength(aPinA, aPinB, aToleranceIU))
        return plan;

    const LineProjection baseProj = ProjectOntoLine(aPinA, aPinB, aPinB);
    if (!baseProj.valid)
        return plan;

    const double spanLen = baseProj.seg_len;
    const double tol     = static_cast<double>(std::max<int64_t>(1, aToleranceIU));

    // Guard: refuse to sever a T-junction or unrelated third pin strictly inside (pinA, pinB)
    for (const SchPointI& node : aForbiddenInteriorNodes)
    {
        const LineProjection np = ProjectOntoLine(aPinA, aPinB, node);
        if (np.valid && np.perp_dist <= tol && np.t > tol && np.t < spanLen - tol)
            return plan;
    }

    struct CollinearSeg
    {
        SchWireSegInput seg;
        double          t_lo = 0.0;
        double          t_hi = 0.0;
        SchPointI       pt_lo;
        SchPointI       pt_hi;
    };

    std::vector<CollinearSeg> collinear;
    std::vector<std::pair<double, double>> coverage;

    for (const SchWireSegInput& w : aWires)
    {
        if (IsZeroLength(w.start, w.end, aToleranceIU))
            continue;

        const LineProjection ps = ProjectOntoLine(aPinA, aPinB, w.start);
        const LineProjection pe = ProjectOntoLine(aPinA, aPinB, w.end);

        if (!ps.valid || !pe.valid)
            continue;

        if (ps.perp_dist > tol || pe.perp_dist > tol)
        {
            // Non-collinear wire: check if one of its endpoints lands strictly inside (pinA, pinB)
            // (which would be an active T-branch off the wire segment we're about to remove).
            if ((ps.perp_dist <= tol && ps.t > tol && ps.t < spanLen - tol) ||
                (pe.perp_dist <= tol && pe.t > tol && pe.t < spanLen - tol))
            {
                return plan;
            }
            continue;
        }

        double    tLo  = ps.t;
        double    tHi  = pe.t;
        SchPointI ptLo = w.start;
        SchPointI ptHi = w.end;

        if (tLo > tHi)
        {
            std::swap(tLo, tHi);
            std::swap(ptLo, ptHi);
        }

        // Collect all collinear segments that touch or overlap [0, spanLen]
        if (tHi < -tol || tLo > spanLen + tol)
            continue;

        coverage.emplace_back(tLo, tHi);

        // Only segments with strict positive interior overlap with (0, spanLen) need cutting
        if (tHi > tol && tLo < spanLen - tol)
        {
            collinear.push_back(CollinearSeg{ w, tLo, tHi, ptLo, ptHi });
        }
    }

    if (collinear.empty())
        return plan;

    // Require that the existing wire actually continuously spans [pinA, pinB]
    if (!IntervalsCoverSpan(coverage, spanLen, tol))
        return plan;

    plan.can_cut = true;

    for (const CollinearSeg& cs : collinear)
    {
        plan.remove_ids.push_back(cs.seg.id);

        // Surviving remainder before pinA (t < 0)
        if (cs.t_lo < -tol)
        {
            const SchPointI cutPt = (cs.t_hi <= tol) ? cs.pt_hi : aPinA;
            if (!IsZeroLength(cs.pt_lo, cutPt, aToleranceIU))
                plan.add_segments.emplace_back(cs.pt_lo, cutPt);
        }

        // Surviving remainder after pinB (t > spanLen)
        if (cs.t_hi > spanLen + tol)
        {
            const SchPointI cutPt = (cs.t_lo >= spanLen - tol) ? cs.pt_lo : aPinB;
            if (!IsZeroLength(cutPt, cs.pt_hi, aToleranceIU))
                plan.add_segments.emplace_back(cutPt, cs.pt_hi);
        }
    }

    return plan;
}

// ============================================================================
// 1b. ComputeTwoPinWireAxisSnap
// ============================================================================
WireAxisSnapResult ComputeTwoPinWireAxisSnap(
    const SchPointI&                    aPinA,
    const SchPointI&                    aPinB,
    const std::vector<SchWireSegInput>& aWires,
    int64_t                             aMaxSnapDistIU,
    int64_t                             aGridStepIU,
    const std::vector<SchPointI>&       aForbiddenInteriorNodes)
{
    WireAxisSnapResult best;

    const bool isHoriz = (aPinA.y == aPinB.y && aPinA.x != aPinB.x);
    const bool isVert  = (aPinA.x == aPinB.x && aPinA.y != aPinB.y);
    if (!isHoriz && !isVert)
        return best;

    // Collect distinct candidate wire axes within aMaxSnapDistIU
    std::set<int64_t> candidateAxes;
    for (const SchWireSegInput& w : aWires)
    {
        if (isHoriz && w.start.y == w.end.y && w.start.x != w.end.x)
        {
            if (std::llabs(w.start.y - aPinA.y) <= aMaxSnapDistIU)
                candidateAxes.insert(w.start.y);
        }
        else if (isVert && w.start.x == w.end.x && w.start.y != w.end.y)
        {
            if (std::llabs(w.start.x - aPinA.x) <= aMaxSnapDistIU)
                candidateAxes.insert(w.start.x);
        }
    }

    int64_t bestDist = std::numeric_limits<int64_t>::max();

    for (int64_t axisCoord : candidateAxes)
    {
        const int64_t perpDist = isHoriz ? std::llabs(axisCoord - aPinA.y)
                                         : std::llabs(axisCoord - aPinA.x);
        if (perpDist > aMaxSnapDistIU || perpDist >= bestDist)
            continue;

        // First try snapping perpendicular only (preserving current along-axis position, grid aligned)
        SchPointI candA = aPinA;
        SchPointI candB = aPinB;
        if (isHoriz)
        {
            candA.y = axisCoord;
            candB.y = axisCoord;
        }
        else
        {
            candA.x = axisCoord;
            candB.x = axisCoord;
        }

        // Also test clamping slightly into the wire span if pins overshoot by <= gridStep
        const WireCutPlan directPlan = PlanTwoPinWireCuts(candA, candB, aWires, aForbiddenInteriorNodes);
        if (directPlan.can_cut)
        {
            bestDist           = perpDist;
            best.snapped       = true;
            best.delta         = { candA.x - aPinA.x, candA.y - aPinA.y };
            best.snapped_pin_a = candA;
            best.snapped_pin_b = candB;
            continue;
        }

        // Find merged interval along axisCoord to see if a small grid-aligned axial shift (<= 1 grid) fits
        int64_t minAlong = std::numeric_limits<int64_t>::max();
        int64_t maxAlong = std::numeric_limits<int64_t>::min();
        for (const SchWireSegInput& w : aWires)
        {
            if (isHoriz && w.start.y == axisCoord && w.end.y == axisCoord)
            {
                minAlong = std::min({ minAlong, w.start.x, w.end.x });
                maxAlong = std::max({ maxAlong, w.start.x, w.end.x });
            }
            else if (isVert && w.start.x == axisCoord && w.end.x == axisCoord)
            {
                minAlong = std::min({ minAlong, w.start.y, w.end.y });
                maxAlong = std::max({ maxAlong, w.start.y, w.end.y });
            }
        }

        if (minAlong >= maxAlong)
            continue;

        const int64_t pLo = isHoriz ? std::min(candA.x, candB.x) : std::min(candA.y, candB.y);
        const int64_t pHi = isHoriz ? std::max(candA.x, candB.x) : std::max(candA.y, candB.y);
        int64_t       axialShift = 0;

        if (pLo < minAlong && (minAlong - pLo) <= aMaxSnapDistIU)
            axialShift = minAlong - pLo;
        else if (pHi > maxAlong && (pHi - maxAlong) <= aMaxSnapDistIU)
            axialShift = maxAlong - pHi;
        else
            continue;

        if (aGridStepIU > 1)
            axialShift = SnapToGrid(axialShift, aGridStepIU);

        SchPointI shiftedA = candA;
        SchPointI shiftedB = candB;
        if (isHoriz)
        {
            shiftedA.x += axialShift;
            shiftedB.x += axialShift;
        }
        else
        {
            shiftedA.y += axialShift;
            shiftedB.y += axialShift;
        }

        const int64_t totalDist = perpDist + std::llabs(axialShift);
        if (totalDist < bestDist &&
            PlanTwoPinWireCuts(shiftedA, shiftedB, aWires, aForbiddenInteriorNodes).can_cut)
        {
            bestDist           = totalDist;
            best.snapped       = true;
            best.delta         = { shiftedA.x - aPinA.x, shiftedA.y - aPinA.y };
            best.snapped_pin_a = shiftedA;
            best.snapped_pin_b = shiftedB;
        }
    }

    return best;
}

// ============================================================================
// 1c. PlanDeleteAndHealWire
// ============================================================================
DeleteHealPlan PlanDeleteAndHealWire(
    const SchPointI&                    aPinA,
    const SchPointI&                    aPinB,
    const std::vector<SchWireSegInput>& aWires,
    int64_t                             aToleranceIU)
{
    DeleteHealPlan plan;
    if (IsZeroLength(aPinA, aPinB, aToleranceIU))
        return plan;

    const LineProjection baseProj = ProjectOntoLine(aPinA, aPinB, aPinB);
    if (!baseProj.valid)
        return plan;

    const double tol = static_cast<double>(std::max<int64_t>(1, aToleranceIU));

    bool hasTouchA = false;
    bool hasTouchB = false;

    std::optional<SchWireSegInput> collinearA;
    std::optional<SchWireSegInput> collinearB;
    SchPointI                      outerA = aPinA;
    SchPointI                      outerB = aPinB;

    for (const SchWireSegInput& w : aWires)
    {
        if (IsZeroLength(w.start, w.end, aToleranceIU))
            continue;

        const bool sAtA = IsZeroLength(w.start, aPinA, aToleranceIU);
        const bool eAtA = IsZeroLength(w.end, aPinA, aToleranceIU);
        const bool sAtB = IsZeroLength(w.start, aPinB, aToleranceIU);
        const bool eAtB = IsZeroLength(w.end, aPinB, aToleranceIU);

        // Already bridged by a wire directly connecting pinA and pinB
        if ((sAtA && eAtB) || (eAtA && sAtB))
            return plan;

        if (sAtA || eAtA)
            hasTouchA = true;
        if (sAtB || eAtB)
            hasTouchB = true;

        const LineProjection ps = ProjectOntoLine(aPinA, aPinB, w.start);
        const LineProjection pe = ProjectOntoLine(aPinA, aPinB, w.end);

        if (ps.valid && pe.valid && ps.perp_dist <= tol && pe.perp_dist <= tol)
        {
            if (sAtA && pe.t < -tol && !collinearA)
            {
                collinearA = w;
                outerA     = w.end;
            }
            else if (eAtA && ps.t < -tol && !collinearA)
            {
                collinearA = w;
                outerA     = w.start;
            }
            else if (sAtB && pe.t > baseProj.seg_len + tol && !collinearB)
            {
                collinearB = w;
                outerB     = w.end;
            }
            else if (eAtB && ps.t > baseProj.seg_len + tol && !collinearB)
            {
                collinearB = w;
                outerB     = w.start;
            }
        }
    }

    if (!hasTouchA || !hasTouchB)
        return plan;

    plan.can_heal = true;

    if (collinearA)
        plan.remove_ids.push_back(collinearA->id);
    if (collinearB)
        plan.remove_ids.push_back(collinearB->id);

    plan.add_segments.emplace_back(outerA, outerB);
    return plan;
}

// ============================================================================
// 2. FilterFuzzyNetNames & DetectNetTypoSuggestion
// ============================================================================
std::vector<std::string> FilterFuzzyNetNames(
    const std::vector<std::string>& aAllNets,
    std::string_view                aQuery,
    std::size_t                     aMaxResults)
{
    std::vector<std::string> dedup;
    dedup.reserve(aAllNets.size());
    std::set<std::string> seen;

    for (const std::string& net : aAllNets)
    {
        const std::string t = TrimAscii(net);
        if (t.empty())
            continue;
        if (seen.insert(t).second)
            dedup.push_back(t);
    }

    const std::string q = ToLowerAscii(TrimAscii(aQuery));

    if (q.empty())
    {
        std::sort(dedup.begin(), dedup.end());
        if (dedup.size() > aMaxResults)
            dedup.resize(aMaxResults);
        return dedup;
    }

    struct Scored
    {
        int         tier = 99;
        std::size_t pos  = 0;
        std::string name;
    };

    std::vector<Scored> matches;
    matches.reserve(dedup.size());

    for (const std::string& net : dedup)
    {
        const std::string ln = ToLowerAscii(net);
        if (ln == q)
        {
            matches.push_back({ 0, 0, net });
            continue;
        }
        if (ln.rfind(q, 0) == 0)
        {
            matches.push_back({ 1, 0, net });
            continue;
        }

        const std::size_t subPos = ln.find(q);
        if (subPos != std::string::npos)
        {
            const bool isBoundary = (subPos == 0 || ln[subPos - 1] == '_' ||
                                     ln[subPos - 1] == '-' || ln[subPos - 1] == '/' ||
                                     ln[subPos - 1] == '.');
            matches.push_back({ isBoundary ? 2 : 3, subPos, net });
            continue;
        }

        // Ordered subsequence match for 3+ char abbreviations (e.g. "u1t" -> "UART1_TX");
        // skip for 1-2 char queries so "tx" does not noisily match "UART1_RX".
        if (q.size() >= 3)
        {
            std::size_t qi = 0;
            std::size_t firstHit = std::string::npos;
            for (std::size_t ni = 0; ni < ln.size() && qi < q.size(); ++ni)
            {
                if (ln[ni] == q[qi])
                {
                    if (firstHit == std::string::npos)
                        firstHit = ni;
                    ++qi;
                }
            }
            if (qi == q.size())
            {
                matches.push_back({ 4, firstHit, net });
            }
        }
    }

    std::sort(matches.begin(), matches.end(),
              [](const Scored& a, const Scored& b)
              {
                  if (a.tier != b.tier)
                      return a.tier < b.tier;
                  if (a.pos != b.pos)
                      return a.pos < b.pos;
                  if (a.name.size() != b.name.size())
                      return a.name.size() < b.name.size();
                  return a.name < b.name;
              });

    std::vector<std::string> out;
    out.reserve(std::min(matches.size(), aMaxResults));
    for (std::size_t i = 0; i < matches.size() && i < aMaxResults; ++i)
        out.push_back(std::move(matches[i].name));

    return out;
}

int ComputeDamerauLevenshtein(std::string_view aLeft, std::string_view aRight)
{
    const std::size_t m = aLeft.size();
    const std::size_t n = aRight.size();
    if (m == 0)
        return static_cast<int>(n);
    if (n == 0)
        return static_cast<int>(m);

    std::vector<std::vector<int>> dp(m + 1, std::vector<int>(n + 1, 0));
    for (std::size_t i = 0; i <= m; ++i)
        dp[i][0] = static_cast<int>(i);
    for (std::size_t j = 0; j <= n; ++j)
        dp[0][j] = static_cast<int>(j);

    for (std::size_t i = 1; i <= m; ++i)
    {
        for (std::size_t j = 1; j <= n; ++j)
        {
            const int cost = (aLeft[i - 1] == aRight[j - 1]) ? 0 : 1;
            int       val  = std::min({ dp[i - 1][j] + 1, dp[i][j - 1] + 1, dp[i - 1][j - 1] + cost });

            if (i > 1 && j > 1 &&
                aLeft[i - 1] == aRight[j - 2] &&
                aLeft[i - 2] == aRight[j - 1])
            {
                val = std::min(val, dp[i - 2][j - 2] + 1);
            }
            dp[i][j] = val;
        }
    }

    return dp[m][n];
}

NetTypoSuggestion DetectNetTypoSuggestion(
    std::string_view                            aCandidateNet,
    const std::unordered_map<std::string, int>& aNetOccurrenceCounts,
    int                                         aMaxDistance)
{
    NetTypoSuggestion res;
    const std::string cand = TrimAscii(aCandidateNet);
    if (cand.size() < 3 || aMaxDistance < 1)
        return res;

    // If the candidate already exists 2+ times, it's an established connected net
    auto selfIt = aNetOccurrenceCounts.find(cand);
    if (selfIt != aNetOccurrenceCounts.end() && selfIt->second >= 2)
        return res;

    const std::string candLow = ToLowerAscii(cand);
    // Allow distance 1 for short names (3..5 chars), up to aMaxDistance for longer names (6+)
    const int effectiveMax = (cand.size() <= 5) ? 1 : aMaxDistance;

    int         bestDist  = effectiveMax + 1;
    int         bestCount = -1;
    std::string bestNet;

    for (const auto& [otherNet, count] : aNetOccurrenceCounts)
    {
        if (count <= 0)
            continue;
        const std::string otherTrim = TrimAscii(otherNet);
        if (otherTrim.empty())
            continue;

        const std::string otherLow = ToLowerAscii(otherTrim);
        if (otherLow == candLow)
            continue;

        // Suppress legitimate numbered channels (SPI1_CS0 vs SPI1_CS1) and diff-pair siblings
        if (IsDigitOnlyDifference(candLow, otherLow) || IsDiffPairSibling(candLow, otherLow))
            continue;

        if (std::abs(static_cast<int>(candLow.size()) - static_cast<int>(otherLow.size())) > effectiveMax)
            continue;

        const int d = ComputeDamerauLevenshtein(candLow, otherLow);
        if (d > 0 && d <= effectiveMax)
        {
            if (d < bestDist || (d == bestDist && count > bestCount))
            {
                bestDist  = d;
                bestCount = count;
                bestNet   = otherTrim;
            }
        }
    }

    if (!bestNet.empty())
    {
        res.has_suggestion  = true;
        res.typed_net       = cand;
        res.suggested_net   = bestNet;
        res.edit_distance   = bestDist;
        res.suggested_count = bestCount;
    }

    return res;
}

// ============================================================================
// 3. Smart Paste (Multiline Signal List -> Global Label / Wire Stub Array)
// ============================================================================
namespace
{

void ExpandSignalToken(const std::string& aToken, bool aExpandRanges, std::vector<std::string>& aOut)
{
    if (!aExpandRanges)
    {
        aOut.push_back(aToken);
        return;
    }

    // Form 1: PREFIX[0..7]SUFFIX or PREFIX{0..7}SUFFIX
    const std::size_t dots = aToken.find("..");
    if (dots != std::string::npos)
    {
        const std::size_t lBrk = aToken.find_last_of("[{", dots);
        const std::size_t rBrk = aToken.find_first_of("]}", dots + 2);
        if (lBrk != std::string::npos && rBrk != std::string::npos && lBrk < dots && rBrk > dots + 2)
        {
            const std::string prefix = aToken.substr(0, lBrk);
            const std::string suffix = aToken.substr(rBrk + 1);
            const std::string sStart = TrimAscii(aToken.substr(lBrk + 1, dots - lBrk - 1));
            const std::string sEnd   = TrimAscii(aToken.substr(dots + 2, rBrk - dots - 2));
            try
            {
                const int startIdx = std::stoi(sStart);
                const int endIdx   = std::stoi(sEnd);
                const int step     = (endIdx >= startIdx) ? 1 : -1;
                const int count    = std::abs(endIdx - startIdx) + 1;
                if (count > 0 && count <= 256)
                {
                    for (int k = 0; k < count; ++k)
                        aOut.push_back(prefix + std::to_string(startIdx + k * step) + suffix);
                    return;
                }
            }
            catch (...) {}
        }

        // Form 2: LED1..LED4 or D0..D7
        const std::string lhs = TrimAscii(aToken.substr(0, dots));
        const std::string rhs = TrimAscii(aToken.substr(dots + 2));
        auto splitAlphaNum = [](const std::string& s, std::string& pfx, int& num) -> bool
        {
            std::size_t i = s.size();
            while (i > 0 && std::isdigit(static_cast<unsigned char>(s[i - 1])))
                --i;
            if (i == s.size())
                return false;
            pfx = s.substr(0, i);
            try
            {
                num = std::stoi(s.substr(i));
                return true;
            }
            catch (...) { return false; }
        };

        std::string pfxL, pfxR;
        int         numL = 0, numR = 0;
        if (splitAlphaNum(lhs, pfxL, numL) && splitAlphaNum(rhs, pfxR, numR) &&
            (pfxR.empty() || pfxL == pfxR))
        {
            const int step  = (numR >= numL) ? 1 : -1;
            const int count = std::abs(numR - numL) + 1;
            if (count > 0 && count <= 256)
            {
                for (int k = 0; k < count; ++k)
                    aOut.push_back(pfxL + std::to_string(numL + k * step));
                return;
            }
        }
    }

    aOut.push_back(aToken);
}

}  // namespace

std::vector<std::string> ParseSmartPasteSignalList(
    std::string_view aClipboardText,
    bool             aStripLeadingPinNumbers,
    bool             aExpandRanges)
{
    std::vector<std::string> signals;
    std::string              text(aClipboardText);

    // Split by newlines first
    std::stringstream ss(text);
    std::string       line;
    while (std::getline(ss, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        std::string trimmed = TrimAscii(line);
        if (trimmed.empty())
            continue;
        if (trimmed.rfind("//", 0) == 0 || trimmed.rfind("#", 0) == 0)
            continue;

        // If line contains tab (e.g. tabular pin list "12\tUART1_TX\tIO"), pick the signal column
        if (trimmed.find('\t') != std::string::npos)
        {
            std::vector<std::string> cols;
            std::stringstream        cs(trimmed);
            std::string              cell;
            while (std::getline(cs, cell, '\t'))
            {
                std::string tc = TrimAscii(cell);
                if (!tc.empty() && tc.size() >= 2 && tc.front() == '"' && tc.back() == '"')
                    tc = TrimAscii(tc.substr(1, tc.size() - 2));
                if (!tc.empty())
                    cols.push_back(tc);
            }

            if (cols.empty())
                continue;

            std::string picked = cols[0];
            if (aStripLeadingPinNumbers && cols.size() >= 2)
            {
                bool allDigitsOrPin = true;
                for (unsigned char c : cols[0])
                {
                    if (!std::isdigit(c))
                    {
                        allDigitsOrPin = false;
                        break;
                    }
                }
                if (allDigitsOrPin)
                    picked = cols[1];
            }

            ExpandSignalToken(picked, aExpandRanges, signals);
            continue;
        }

        // Otherwise split on comma or semicolon
        std::string cur;
        for (std::size_t i = 0; i <= trimmed.size(); ++i)
        {
            const bool isSep = (i == trimmed.size() || trimmed[i] == ',' || trimmed[i] == ';');
            if (isSep)
            {
                std::string tok = TrimAscii(cur);
                cur.clear();
                if (tok.size() >= 2 && tok.front() == '"' && tok.back() == '"')
                    tok = TrimAscii(tok.substr(1, tok.size() - 2));

                // Optional leading pin number separated by space ("12 UART1_TX" -> "UART1_TX")
                if (aStripLeadingPinNumbers)
                {
                    const std::size_t sp = tok.find(' ');
                    if (sp != std::string::npos)
                    {
                        const std::string first  = tok.substr(0, sp);
                        const std::string second = TrimAscii(tok.substr(sp + 1));
                        bool              firstIsDigits = !first.empty();
                        for (unsigned char c : first)
                        {
                            if (!std::isdigit(c))
                            {
                                firstIsDigits = false;
                                break;
                            }
                        }
                        if (firstIsDigits && !second.empty() && second.find(' ') == std::string::npos)
                            tok = second;
                    }
                }

                if (!tok.empty())
                    ExpandSignalToken(tok, aExpandRanges, signals);
            }
            else
            {
                cur.push_back(trimmed[i]);
            }
        }
    }

    return signals;
}

std::vector<PlannedSmartPasteItem> PlanSmartPasteArray(
    const std::vector<std::string>& aSignals,
    const SchPointI&                aOrigin,
    const SmartPasteOptions&        aOptions)
{
    std::vector<PlannedSmartPasteItem> items;
    items.reserve(aSignals.size());

    const int64_t pitch   = std::max<int64_t>(12700, aOptions.pitch_iu);
    const int64_t stubLen = std::max<int64_t>(25400, aOptions.stub_length_iu);

    for (std::size_t i = 0; i < aSignals.size(); ++i)
    {
        PlannedSmartPasteItem item;
        item.net_name = aSignals[i];

        SchPointI anchor = aOrigin;
        switch (aOptions.direction)
        {
        case SmartPasteDirection::VerticalDown:
            anchor.y += static_cast<int64_t>(i) * pitch;
            break;
        case SmartPasteDirection::VerticalUp:
            anchor.y -= static_cast<int64_t>(i) * pitch;
            break;
        case SmartPasteDirection::HorizontalRight:
            anchor.x += static_cast<int64_t>(i) * pitch;
            break;
        }

        if (aOptions.mode == SmartPasteMode::WireStubsWithNetLabels)
        {
            item.has_wire   = true;
            item.wire_start = anchor;
            if (aOptions.direction == SmartPasteDirection::HorizontalRight)
            {
                item.wire_end         = { anchor.x, anchor.y - stubLen };
                item.label_pos        = item.wire_end;
                item.label_spin_style = 1;  // UP
            }
            else
            {
                const int64_t dirSign = aOptions.stub_to_right ? 1 : -1;
                item.wire_end         = { anchor.x + dirSign * stubLen, anchor.y };
                // Place label nicely on the stub (25% back from end or at end, right/left aligned)
                item.label_pos        = item.wire_end;
                item.label_spin_style = aOptions.stub_to_right ? 2 : 0;  // 2=LEFT (text extends left along stub) / 0=RIGHT
            }
        }
        else
        {
            item.has_wire         = false;
            item.label_pos        = anchor;
            item.label_spin_style = (aOptions.direction == SmartPasteDirection::HorizontalRight)
                                        ? 1
                                        : (aOptions.stub_to_right ? 0 : 2);
        }

        items.push_back(std::move(item));
    }

    return items;
}

// ============================================================================
// 4. PlanMultiPinAutoConnect (Facing-Pin Zero-Crossing Orthogonal Channels)
// ============================================================================
MultiPinAutoConnectPlan PlanMultiPinAutoConnect(
    const std::vector<AutoConnectPinInput>& aPins,
    int64_t                                 aChannelSpacingIU,
    int64_t                                 aMinStubIU)
{
    MultiPinAutoConnectPlan plan;

    std::vector<AutoConnectPinInput> rightFacing;
    std::vector<AutoConnectPinInput> leftFacing;
    std::vector<AutoConnectPinInput> downFacing;
    std::vector<AutoConnectPinInput> upFacing;

    for (const AutoConnectPinInput& p : aPins)
    {
        if (p.already_connected)
            continue;
        switch (p.outward_dir)
        {
        case PinOutwardDir::Right: rightFacing.push_back(p); break;
        case PinOutwardDir::Left:  leftFacing.push_back(p); break;
        case PinOutwardDir::Down:  downFacing.push_back(p); break;
        case PinOutwardDir::Up:    upFacing.push_back(p); break;
        }
    }

    auto routeHorizontalPairs = [&](std::vector<AutoConnectPinInput>& aLeftSide,
                                    std::vector<AutoConnectPinInput>& aRightSide) -> int
    {
        if (aLeftSide.empty() || aRightSide.empty())
            return 0;

        // Filter to pairs where leftSide.x < rightSide.x and different owners
        int64_t maxLeftX  = std::numeric_limits<int64_t>::min();
        int64_t minRightX = std::numeric_limits<int64_t>::max();
        for (const auto& p : aLeftSide)
            maxLeftX = std::max(maxLeftX, p.pos.x);
        for (const auto& p : aRightSide)
            minRightX = std::min(minRightX, p.pos.x);

        if (maxLeftX >= minRightX)
            return 0;

        std::sort(aLeftSide.begin(), aLeftSide.end(),
                  [](const auto& a, const auto& b) { return a.pos.y < b.pos.y; });
        std::sort(aRightSide.begin(), aRightSide.end(),
                  [](const auto& a, const auto& b) { return a.pos.y < b.pos.y; });

        const std::size_t pairCount = std::min(aLeftSide.size(), aRightSide.size());
        const int64_t     spacing   = std::max<int64_t>(12700, aChannelSpacingIU);
        const int64_t     corridorLo = maxLeftX + aMinStubIU;
        const int64_t     corridorHi = minRightX - aMinStubIU;
        const int64_t     centerX    = SnapToGrid((maxLeftX + minRightX) / 2, spacing);

        // Count how many non-straight (bent) wires need distinct X channels
        std::vector<std::size_t> bentIndices;
        for (std::size_t i = 0; i < pairCount; ++i)
        {
            if (aLeftSide[i].owner_id != aRightSide[i].owner_id &&
                aLeftSide[i].pos.y != aRightSide[i].pos.y)
            {
                bentIndices.push_back(i);
            }
        }

        // Assign monotonic X tracks so crossing is mathematically impossible:
        // If pairs go downward (yR > yL), earlier pairs take rightward tracks;
        // if pairs go upward (yR < yL), earlier pairs take leftward tracks.
        int       bentRank = 0;
        const int totalBent = static_cast<int>(bentIndices.size());
        int       added     = 0;

        for (std::size_t i = 0; i < pairCount; ++i)
        {
            const auto& pL = aLeftSide[i];
            const auto& pR = aRightSide[i];
            if (pL.owner_id == pR.owner_id)
                continue;

            PlannedAutoConnectWire wire;
            if (pL.pos.y == pR.pos.y)
            {
                wire.polyline = { pL.pos, pR.pos };
            }
            else
            {
                // Direction-aware monotonic track ordering prevents vertical trunk crossings
                const bool goingDown = (pR.pos.y > pL.pos.y);
                const int  slot      = goingDown ? (totalBent - 1 - bentRank) : bentRank;
                ++bentRank;

                const int64_t halfSpan = static_cast<int64_t>(totalBent - 1) * spacing / 2;
                int64_t       midX     = centerX - halfSpan + static_cast<int64_t>(slot) * spacing;
                if (corridorLo <= corridorHi)
                    midX = std::clamp(midX, corridorLo, corridorHi);
                else
                    midX = centerX;

                wire.polyline = {
                    pL.pos,
                    SchPointI{ midX, pL.pos.y },
                    SchPointI{ midX, pR.pos.y },
                    pR.pos
                };
            }

            plan.wires.push_back(std::move(wire));
            ++added;
        }

        return added;
    };

    auto routeVerticalPairs = [&](std::vector<AutoConnectPinInput>& aTopSide,
                                  std::vector<AutoConnectPinInput>& aBottomSide) -> int
    {
        if (aTopSide.empty() || aBottomSide.empty())
            return 0;

        int64_t maxTopY    = std::numeric_limits<int64_t>::min();
        int64_t minBottomY = std::numeric_limits<int64_t>::max();
        for (const auto& p : aTopSide)
            maxTopY = std::max(maxTopY, p.pos.y);
        for (const auto& p : aBottomSide)
            minBottomY = std::min(minBottomY, p.pos.y);

        if (maxTopY >= minBottomY)
            return 0;

        std::sort(aTopSide.begin(), aTopSide.end(),
                  [](const auto& a, const auto& b) { return a.pos.x < b.pos.x; });
        std::sort(aBottomSide.begin(), aBottomSide.end(),
                  [](const auto& a, const auto& b) { return a.pos.x < b.pos.x; });

        const std::size_t pairCount  = std::min(aTopSide.size(), aBottomSide.size());
        const int64_t     spacing    = std::max<int64_t>(12700, aChannelSpacingIU);
        const int64_t     corridorLo = maxTopY + aMinStubIU;
        const int64_t     corridorHi = minBottomY - aMinStubIU;
        const int64_t     centerY    = SnapToGrid((maxTopY + minBottomY) / 2, spacing);

        int totalBent = 0;
        for (std::size_t i = 0; i < pairCount; ++i)
        {
            if (aTopSide[i].owner_id != aBottomSide[i].owner_id &&
                aTopSide[i].pos.x != aBottomSide[i].pos.x)
            {
                ++totalBent;
            }
        }

        int bentRank = 0;
        int added    = 0;

        for (std::size_t i = 0; i < pairCount; ++i)
        {
            const auto& pT = aTopSide[i];
            const auto& pB = aBottomSide[i];
            if (pT.owner_id == pB.owner_id)
                continue;

            PlannedAutoConnectWire wire;
            if (pT.pos.x == pB.pos.x)
            {
                wire.polyline = { pT.pos, pB.pos };
            }
            else
            {
                const bool    goingRight = (pB.pos.x > pT.pos.x);
                const int     slot       = goingRight ? (totalBent - 1 - bentRank) : bentRank;
                ++bentRank;

                const int64_t halfSpan = static_cast<int64_t>(totalBent - 1) * spacing / 2;
                int64_t       midY     = centerY - halfSpan + static_cast<int64_t>(slot) * spacing;
                if (corridorLo <= corridorHi)
                    midY = std::clamp(midY, corridorLo, corridorHi);
                else
                    midY = centerY;

                wire.polyline = {
                    pT.pos,
                    SchPointI{ pT.pos.x, midY },
                    SchPointI{ pB.pos.x, midY },
                    pB.pos
                };
            }

            plan.wires.push_back(std::move(wire));
            ++added;
        }

        return added;
    };

    const int hPaired = routeHorizontalPairs(rightFacing, leftFacing);
    const int vPaired = (hPaired == 0) ? routeVerticalPairs(downFacing, upFacing) : 0;

    plan.paired_count = hPaired + vPaired;
    plan.ok           = (plan.paired_count > 0);
    plan.summary      = plan.ok
                            ? ("Auto-connected " + std::to_string(plan.paired_count) + " pin pairs")
                            : "No facing unconnected pin pairs found";
    return plan;
}

// ============================================================================
// 5. PlanSmartFieldAutoTidy (Collision-Aware Horizontal Ref/Value Placement)
// ============================================================================
SmartFieldTidyResult PlanSmartFieldAutoTidy(const SmartFieldTidyInput& aInput)
{
    const SchBoxI& body = aInput.body_box;
    const int64_t  cx   = (body.min_x + body.max_x) / 2;
    const int64_t  cy   = (body.min_y + body.max_y) / 2;
    const int64_t  m    = std::max<int64_t>(6350, aInput.margin_iu);
    const int64_t  gap  = std::max<int64_t>(aInput.line_gap_iu,
                                            (aInput.ref_height_iu + aInput.val_height_iu) / 2 + 6350);
    const int64_t  g    = std::max<int64_t>(1, aInput.grid_step_iu);

    struct Candidate
    {
        SchPointI ref_pos;
        SchPointI val_pos;
        int       ref_justify = 0;
        int       val_justify = 0;
        int64_t   base_bonus  = 0;  // Lower is more preferred
    };

    auto makeBox = [](const SchPointI& p, int64_t w, int64_t h, int justify) -> SchBoxI
    {
        int64_t x0 = p.x - w / 2;
        int64_t x1 = p.x + w / 2;
        if (justify < 0)
        {
            x0 = p.x;
            x1 = p.x + w;
        }
        else if (justify > 0)
        {
            x0 = p.x - w;
            x1 = p.x;
        }
        return SchBoxI{ x0, p.y - h / 2, x1, p.y + h / 2 };
    };

    const bool isHorizTwoPin =
        (aInput.pin_positions.size() == 2) &&
        (std::abs(aInput.pin_positions[0].y - aInput.pin_positions[1].y) <= 6350) &&
        (std::abs(aInput.pin_positions[0].x - aInput.pin_positions[1].x) >= 25400);

    SchBoxI coreBox = body;
    SchBoxI leadBox = body;
    bool    useSplitTwoPinBody = false;

    std::vector<Candidate> candidates;
    candidates.reserve(10);

    if (isHorizTwoPin)
    {
        const int64_t leftPinX  = std::min(aInput.pin_positions[0].x, aInput.pin_positions[1].x);
        const int64_t rightPinX = std::max(aInput.pin_positions[0].x, aInput.pin_positions[1].x);
        const int64_t pinY      = (aInput.pin_positions[0].y + aInput.pin_positions[1].y) / 2;

        if (aInput.has_core_box && aInput.core_box.max_x > aInput.core_box.min_x)
        {
            coreBox = aInput.core_box;
        }
        else
        {
            const int64_t estHalfW = std::clamp((rightPinX - leftPinX) / 5, int64_t(6350), int64_t(19050));
            coreBox = SchBoxI{ cx - estHalfW, body.min_y, cx + estHalfW, body.max_y };
        }
        leadBox            = SchBoxI{ leftPinX, pinY - 1524, rightPinX, pinY + 1524 };
        useSplitTwoPinBody = true;

        const int64_t maxH     = std::max(aInput.ref_height_iu, aInput.val_height_iu);
        const int64_t sideGapX = 6350;  // 25 mil clear of plates / zig-zag core
        const int64_t leadGapY = 4445;  // 17.5 mil clear above horizontal lead wire
        const int64_t flankRefX = coreBox.min_x - sideGapX;
        const int64_t flankValX = coreBox.max_x + sideGapX;
        const int64_t topFlankY = pinY - leadGapY - maxH / 2;
        const int64_t botFlankY = pinY + leadGapY + maxH / 2;

        // Primary AD/Lixteen symmetric flanking style ("C1 | | 4.7uF" / "R1 /\/\/ 100R"):
        // Ref top-left above left lead (right-aligned) & Value top-right above right lead
        // (left-aligned) on the exact same horizontal Y baseline!
        candidates.push_back({
            { flankRefX, topFlankY },
            { flankValX, topFlankY },
            +1, -1, 0
        });
        // Symmetric flanking below leads if wires/components block the top side
        candidates.push_back({
            { flankRefX, botFlankY },
            { flankValX, botFlankY },
            +1, -1, 8
        });
    }

    // Classic fallback candidates for vertical passives, multi-pin ICs, and crowded sheets
    candidates.push_back({
        // Ref centered above top, Val centered below bottom
        { SnapToGrid(cx, g), SnapToGrid(coreBox.min_y - m - aInput.ref_height_iu / 2, g) },
        { SnapToGrid(cx, g), SnapToGrid(coreBox.max_y + m + aInput.val_height_iu / 2, g) },
        0, 0, isHorizTwoPin ? 14 : 0
    });
    candidates.push_back({
        // Right-side stacked (classic vertical resistor/capacitor/inductor)
        { SnapToGrid(body.max_x + m, g), SnapToGrid(cy - gap / 2, g) },
        { SnapToGrid(body.max_x + m, g), SnapToGrid(cy + gap / 2, g) },
        -1, -1, 10
    });
    candidates.push_back({
        // Left-side stacked
        { SnapToGrid(body.min_x - m, g), SnapToGrid(cy - gap / 2, g) },
        { SnapToGrid(body.min_x - m, g), SnapToGrid(cy + gap / 2, g) },
        +1, +1, 20
    });
    candidates.push_back({
        // Both stacked above top
        { SnapToGrid(cx, g), SnapToGrid(coreBox.min_y - m - aInput.val_height_iu / 2 - gap, g) },
        { SnapToGrid(cx, g), SnapToGrid(coreBox.min_y - m - aInput.val_height_iu / 2, g) },
        0, 0, 25
    });
    candidates.push_back({
        // Both stacked below bottom
        { SnapToGrid(cx, g), SnapToGrid(coreBox.max_y + m + aInput.ref_height_iu / 2, g) },
        { SnapToGrid(cx, g), SnapToGrid(coreBox.max_y + m + aInput.ref_height_iu / 2 + gap, g) },
        0, 0, 30
    });
    candidates.push_back({
        // Top-right corner
        { SnapToGrid(body.max_x + m, g), SnapToGrid(body.min_y - m, g) },
        { SnapToGrid(body.max_x + m, g), SnapToGrid(body.min_y - m + gap, g) },
        -1, -1, 40
    });
    candidates.push_back({
        // Top-left corner
        { SnapToGrid(body.min_x - m, g), SnapToGrid(body.min_y - m, g) },
        { SnapToGrid(body.min_x - m, g), SnapToGrid(body.min_y - m + gap, g) },
        +1, +1, 45
    });
    candidates.push_back({
        // Bottom-right corner
        { SnapToGrid(body.max_x + m, g), SnapToGrid(body.max_y + m, g) },
        { SnapToGrid(body.max_x + m, g), SnapToGrid(body.max_y + m + gap, g) },
        -1, -1, 50
    });

    SmartFieldTidyResult best;
    int64_t              bestScore = std::numeric_limits<int64_t>::max();
    const int64_t        pinClear  = isHorizTwoPin ? 3810 : 12700;

    for (const Candidate& c : candidates)
    {
        const SchBoxI refBox = makeBox(c.ref_pos, aInput.ref_width_iu, aInput.ref_height_iu, c.ref_justify);
        const SchBoxI valBox = makeBox(c.val_pos, aInput.val_width_iu, aInput.val_height_iu, c.val_justify);

        int64_t score = c.base_bonus;

        // Heavy penalty for overlapping symbol body (using split core+lead geometry for horizontal 2-pin parts)
        if (useSplitTwoPinBody)
        {
            const int64_t coreOv = BoxOverlapArea(refBox, coreBox) + BoxOverlapArea(valBox, coreBox);
            const int64_t leadOv = BoxOverlapArea(refBox, leadBox) + BoxOverlapArea(valBox, leadBox);
            score += (coreOv + leadOv) / 1000 * 50;
        }
        else
        {
            score += (BoxOverlapArea(refBox, body) + BoxOverlapArea(valBox, body)) / 1000 * 50;
        }

        // Heavy penalty for Ref & Value overlapping each other
        const int64_t selfOv = BoxOverlapArea(refBox, valBox);
        if (selfOv > 0)
            score += 200000 + selfOv / 1000;

        // Heavy penalty for touching pin connection points
        for (const SchPointI& pin : aInput.pin_positions)
        {
            if (PointInExpandedBox(pin, refBox, pinClear))
                score += 100000;
            if (PointInExpandedBox(pin, valBox, pinClear))
                score += 100000;
        }

        // Obstacle collisions (wires, labels, adjacent symbols)
        for (const SchBoxI& obs : aInput.obstacle_boxes)
        {
            const int64_t ovRef = BoxOverlapArea(refBox, obs);
            const int64_t ovVal = BoxOverlapArea(valBox, obs);
            if (ovRef > 0)
                score += 20000 + ovRef / 10000;
            if (ovVal > 0)
                score += 20000 + ovVal / 10000;
        }

        if (score < bestScore)
        {
            bestScore              = score;
            best.ref_pos           = c.ref_pos;
            best.val_pos           = c.val_pos;
            best.horiz_justify     = (c.ref_justify == c.val_justify) ? c.ref_justify : 0;
            best.ref_horiz_justify = c.ref_justify;
            best.val_horiz_justify = c.val_justify;
            best.angle_deg         = 0;
            best.collision_score   = score;
        }
    }

    return best;
}

// ============================================================================
// 6. E24 Standard Value Stepper & Repeat Vector Learner
// ============================================================================
StandardValueStepResult StepStandardComponentValue(std::string_view aValueStr, int aStepDelta)
{
    StandardValueStepResult res;
    if (aStepDelta == 0)
        return res;

    const std::string raw = TrimAscii(aValueStr);
    if (raw.empty())
        return res;

    // Split leading value token from trailing annotation (e.g. "100nF 25V X7R" -> "100nF", " 25V X7R")
    std::size_t tokEnd = 0;
    while (tokEnd < raw.size() && !std::isspace(static_cast<unsigned char>(raw[tokEnd])))
        ++tokEnd;

    const std::string token  = raw.substr(0, tokEnd);
    const std::string suffix = raw.substr(tokEnd);

    // Parse number + multiplier + optional unit family (Ohm / F / H)
    // Supports standard forms ("10k", "4.7k", "100nF", "2.2uH", "10R", "10µF")
    // AND European RKM forms ("4K7", "2R2", "4u7", "100n")
    double      valNum = 0.0;
    int         exp10  = 0;
    char        family = 0;  // 'R', 'F', 'H'
    bool        parsed = false;

    auto multFromChar = [](char c, int& outExp) -> bool
    {
        switch (c)
        {
        case 'p': case 'P': outExp = -12; return true;
        case 'n': case 'N': outExp = -9; return true;
        case 'u': case 'U': outExp = -6; return true;
        case 'm':           outExp = -3; return true;
        case 'r': case 'R': outExp = 0; return true;
        case 'k': case 'K': outExp = 3; return true;
        case 'M':           outExp = 6; return true;
        case 'g': case 'G': outExp = 9; return true;
        default: return false;
        }
    };

    // Normalize UTF-8 micro sign (µ = 0xC2 0xB5 or μ = 0xCE 0xBC) and Ohm sign (Ω = 0xCE 0xA9)
    std::string norm;
    for (std::size_t i = 0; i < token.size(); )
    {
        const unsigned char c0 = static_cast<unsigned char>(token[i]);
        if (i + 1 < token.size())
        {
            const unsigned char c1 = static_cast<unsigned char>(token[i + 1]);
            if ((c0 == 0xC2 && c1 == 0xB5) || (c0 == 0xCE && c1 == 0xBC))
            {
                norm.push_back('u');
                i += 2;
                continue;
            }
            if (c0 == 0xCE && c1 == 0xA9)
            {
                norm.push_back('R');
                i += 2;
                continue;
            }
        }
        norm.push_back(token[i]);
        ++i;
    }

    // Parse leading digits + optional decimal
    std::size_t idx = 0;
    while (idx < norm.size() && (std::isdigit(static_cast<unsigned char>(norm[idx])) || norm[idx] == '.'))
        ++idx;

    if (idx == 0)
        return res;

    const std::string numPart = norm.substr(0, idx);
    const std::string rest    = norm.substr(idx);

    if (rest.empty())
        return res;  // Bare number like "12" without unit/multiplier -> don't guess

    int mExp = 0;
    if (multFromChar(rest[0], mExp))
    {
        const std::string afterMult = rest.substr(1);
        // Check RKM notation like "4K7" -> 4.7k
        if (!afterMult.empty() && std::isdigit(static_cast<unsigned char>(afterMult[0])) &&
            numPart.find('.') == std::string::npos)
        {
            std::size_t dEnd = 0;
            while (dEnd < afterMult.size() && std::isdigit(static_cast<unsigned char>(afterMult[dEnd])))
                ++dEnd;
            const std::string tail = afterMult.substr(dEnd);
            if (tail.empty() || tail == "F" || tail == "f" || tail == "H" || tail == "h")
            {
                try
                {
                    valNum = std::stod(numPart + "." + afterMult.substr(0, dEnd));
                    exp10  = mExp;
                    if (!tail.empty())
                        family = static_cast<char>(std::toupper(static_cast<unsigned char>(tail[0])));
                    else if (rest[0] == 'R' || rest[0] == 'r' || rest[0] == 'k' || rest[0] == 'K' || rest[0] == 'M')
                        family = 'R';
                    else
                        family = 'F';
                    parsed = true;
                }
                catch (...) {}
            }
        }
        else if (afterMult.empty() || afterMult == "R" || afterMult == "r" ||
                 afterMult == "F" || afterMult == "f" ||
                 afterMult == "H" || afterMult == "h" ||
                 afterMult == "Ohm" || afterMult == "ohm")
        {
            try
            {
                valNum = std::stod(numPart);
                exp10  = mExp;
                if (afterMult == "F" || afterMult == "f")
                    family = 'F';
                else if (afterMult == "H" || afterMult == "h")
                    family = 'H';
                else if (afterMult == "R" || afterMult == "r" || afterMult == "Ohm" || afterMult == "ohm" ||
                         rest[0] == 'R' || rest[0] == 'r' || rest[0] == 'k' || rest[0] == 'K' || rest[0] == 'M')
                    family = 'R';
                else
                    family = 'F';
                parsed = true;
            }
            catch (...) {}
        }
    }
    else if (rest == "F" || rest == "f" || rest == "H" || rest == "h")
    {
        try
        {
            valNum = std::stod(numPart);
            exp10  = 0;
            family = static_cast<char>(std::toupper(static_cast<unsigned char>(rest[0])));
            parsed = true;
        }
        catch (...) {}
    }

    if (!parsed || valNum <= 0.0 || !std::isfinite(valNum))
        return res;

    // E24 mantissa series in [1.0, 10.0)
    static constexpr std::array<double, 24> kE24 = {
        1.0, 1.1, 1.2, 1.3, 1.5, 1.6, 1.8, 2.0,
        2.2, 2.4, 2.7, 3.0, 3.3, 3.6, 3.9, 4.3,
        4.7, 5.1, 5.6, 6.2, 6.8, 7.5, 8.2, 9.1
    };

    const double baseVal = valNum * std::pow(10.0, exp10);
    if (baseVal <= 0.0 || !std::isfinite(baseVal))
        return res;

    const double logV   = std::log10(baseVal);
    int          decade = static_cast<int>(std::floor(logV + 1e-9));
    double       mant   = baseVal / std::pow(10.0, decade);

    if (mant < 1.0 - 1e-6)
    {
        mant *= 10.0;
        --decade;
    }
    else if (mant >= 10.0 - 1e-6)
    {
        mant /= 10.0;
        ++decade;
    }

    // Find nearest E24 index
    int    bestIdx = 0;
    double bestErr = std::numeric_limits<double>::max();
    for (int i = 0; i < 24; ++i)
    {
        const double err = std::fabs(kE24[i] - mant);
        if (err < bestErr)
        {
            bestErr = err;
            bestIdx = i;
        }
    }

    int linearIndex = decade * 24 + bestIdx + aStepDelta;

    // Clamp to sensible engineering bounds per family
    const int minDecade = (family == 'R') ? 0 : (family == 'F' ? -12 : -9);
    const int maxDecade = (family == 'R') ? 7 : (family == 'F' ? -2 : -2);
    linearIndex         = std::clamp(linearIndex, minDecade * 24, maxDecade * 24);

    // Floor division for possibly negative linearIndex
    int newDecade = linearIndex / 24;
    int newIdx    = linearIndex % 24;
    if (newIdx < 0)
    {
        newIdx += 24;
        --newDecade;
    }

    const double newVal = kE24[newIdx] * std::pow(10.0, newDecade);

    // Pick best SI prefix in multiples of 3
    int engExp = static_cast<int>(std::floor(static_cast<double>(newDecade) / 3.0)) * 3;
    if (family == 'R' && engExp < 0)
        engExp = 0;
    const double scaled = newVal / std::pow(10.0, engExp);

    std::string prefixStr;
    switch (engExp)
    {
    case -12: prefixStr = "p"; break;
    case -9:  prefixStr = "n"; break;
    case -6:  prefixStr = "u"; break;
    case -3:  prefixStr = "m"; break;
    case 0:   prefixStr = (family == 'R') ? "R" : ""; break;
    case 3:   prefixStr = "k"; break;
    case 6:   prefixStr = "M"; break;
    case 9:   prefixStr = "G"; break;
    default:  prefixStr = ""; break;
    }

    std::ostringstream oss;
    const double rounded = std::round(scaled * 100.0) / 100.0;
    if (std::fabs(rounded - std::round(rounded)) < 1e-6)
        oss << static_cast<long long>(std::llround(rounded));
    else if (std::fabs(rounded * 10.0 - std::round(rounded * 10.0)) < 1e-6)
        oss << std::fixed << std::setprecision(1) << rounded;
    else
        oss << std::fixed << std::setprecision(2) << rounded;

    oss << prefixStr;
    if (family == 'F')
        oss << "F";
    else if (family == 'H')
        oss << "H";
    oss << suffix;

    res.changed         = (oss.str() != raw);
    res.formatted_value = oss.str();
    return res;
}

SchPointI LearnRepeatStepVector(
    const SchPointI& aPreviousPos,
    const SchPointI& aCurrentPos,
    const SchPointI& aFallbackStep,
    int64_t          aMaxLearnDistIU)
{
    const int64_t dx = aCurrentPos.x - aPreviousPos.x;
    const int64_t dy = aCurrentPos.y - aPreviousPos.y;
    if ((dx == 0 && dy == 0) || std::llabs(dx) > aMaxLearnDistIU || std::llabs(dy) > aMaxLearnDistIU)
        return aFallbackStep;
    return SchPointI{ dx, dy };
}

}  // namespace lixteen::cad
