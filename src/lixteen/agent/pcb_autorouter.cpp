#include "agent/pcb_synthesis_internal.h"
#include "lixteen/util/net_classify.h"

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
#include <set>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lixteen::agent
{

using namespace lixteen::agent::pcb_detail;

namespace
{

struct RouterPadWorld
{
    PcbBox2DMm       bbox;
    double           cx_mm       = 0.0;
    double           cy_mm       = 0.0;
    double           half_w_mm   = 0.4;
    double           half_h_mm   = 0.4;
    double           drill_r_mm  = 0.0;
    bool             is_tht      = false;
    bool             is_npth     = false;
    std::vector<int> layer_indices;
    std::uint32_t    cu_layer_mask = 0u;
    std::string      net_name;
    double           net_clr_mm  = 0.20;
};

struct RouterTrackObst
{
    double      x1_mm      = 0.0;
    double      y1_mm      = 0.0;
    double      x2_mm      = 0.0;
    double      y2_mm      = 0.0;
    double      half_w_mm  = 0.125;
    int         layer_idx  = 0;
    std::string net_name;
    double      net_clr_mm = 0.20;
};

struct RouterViaObst
{
    double        x_mm               = 0.0;
    double        y_mm               = 0.0;
    double        outer_r_mm         = 0.3;
    double        drill_r_mm         = 0.15;
    std::string   net_name;
    double        net_clr_mm         = 0.20;
    std::uint32_t cu_span_mask       = 0xFFFFFFFFu;
    std::uint32_t routing_layer_mask = 0xFFFFFFFFu;
    bool          is_microvia        = false;
};

inline std::uint32_t BuildLayerRangeMask(int lo, int hi) noexcept
{
    lo = std::clamp(lo, 0, 31);
    hi = std::clamp(hi, 0, 31);
    if (lo > hi) std::swap(lo, hi);
    const std::uint64_t width = static_cast<std::uint64_t>(hi - lo + 1);
    const std::uint64_t ones  = (width >= 32u) ? 0xFFFFFFFFull : ((1ull << width) - 1ull);
    return static_cast<std::uint32_t>((ones << static_cast<std::uint64_t>(lo)) & 0xFFFFFFFFull);
}

PcbNetRoutingRule ResolveNetRule(const std::string& net, const PcbAutorouteOptions& options)
{
    PcbNetRoutingRule rule;
    rule.net_name = net;
    rule.track_width_mm = std::max(0.10, options.default_track_width_mm);
    rule.clearance_mm = std::max(0.10, options.default_clearance_mm);
    rule.via_diameter_mm = std::max(0.40, options.default_via_diameter_mm);
    rule.via_drill_mm = std::max(0.20, options.default_via_drill_mm);
    for (const auto& nr : options.net_rules)
    {
        if (nr.net_name == net)
        {
            if (nr.track_width_mm > 0.05)
            {
                rule.track_width_mm = nr.track_width_mm;
            }
            if (nr.clearance_mm > 0.05)
            {
                rule.clearance_mm = nr.clearance_mm;
            }
            if (nr.via_diameter_mm > 0.20)
            {
                rule.via_diameter_mm = nr.via_diameter_mm;
            }
            if (nr.via_drill_mm > 0.10)
            {
                rule.via_drill_mm = nr.via_drill_mm;
            }
            rule.priority = nr.priority;
            break;
        }
    }
    if (rule.via_diameter_mm < rule.via_drill_mm + 0.25)
    {
        rule.via_diameter_mm = rule.via_drill_mm + 0.25;
    }
    return rule;
}

double DistSegToPadSq(double x1, double y1, double x2, double y2, const RouterPadWorld& pad)
{
    return DistSegmentToBoxSq(x1, y1, x2, y2, pad.bbox);
}

class RouterSpatialIndex
{
public:
    RouterSpatialIndex(double min_x, double min_y, double max_x, double max_y, double cell_mm = 2.5) :
            m_minX(min_x - 5.0),
            m_minY(min_y - 5.0),
            m_cell(std::max(0.5, cell_mm))
    {
        const double span_x = std::max(1.0, (max_x + 5.0) - m_minX);
        const double span_y = std::max(1.0, (max_y + 5.0) - m_minY);
        m_cols = std::max(1, static_cast<int>(std::ceil(span_x / m_cell)) + 1);
        m_rows = std::max(1, static_cast<int>(std::ceil(span_y / m_cell)) + 1);
        const std::size_t ncells = static_cast<std::size_t>(m_cols) * static_cast<std::size_t>(m_rows);
        m_padCells.resize(ncells);
        m_trackCells.resize(ncells);
        m_viaCells.resize(ncells);
    }

    void InsertPad(int idx, const RouterPadWorld& pad)
    {
        if (idx < 0)
        {
            return;
        }
        if (static_cast<std::size_t>(idx) >= m_seenPad.size())
        {
            m_seenPad.resize(static_cast<std::size_t>(idx) + 1, 0);
        }
        const double margin = std::max(pad.net_clr_mm, pad.drill_r_mm) + 0.05;
        insertBox(m_padCells, idx, pad.bbox.min_x_mm - margin, pad.bbox.min_y_mm - margin,
                  pad.bbox.max_x_mm + margin, pad.bbox.max_y_mm + margin);
    }

    void InsertTrack(int idx, const RouterTrackObst& tr)
    {
        if (idx < 0)
        {
            return;
        }
        if (static_cast<std::size_t>(idx) >= m_seenTrack.size())
        {
            m_seenTrack.resize(static_cast<std::size_t>(idx) + 1, 0);
        }
        const double margin = tr.half_w_mm + tr.net_clr_mm + 0.05;
        insertBox(m_trackCells, idx,
                  std::min(tr.x1_mm, tr.x2_mm) - margin,
                  std::min(tr.y1_mm, tr.y2_mm) - margin,
                  std::max(tr.x1_mm, tr.x2_mm) + margin,
                  std::max(tr.y1_mm, tr.y2_mm) + margin);
    }

    void InsertVia(int idx, const RouterViaObst& v)
    {
        if (idx < 0)
        {
            return;
        }
        if (static_cast<std::size_t>(idx) >= m_seenVia.size())
        {
            m_seenVia.resize(static_cast<std::size_t>(idx) + 1, 0);
        }
        const double margin = v.outer_r_mm + v.net_clr_mm + 0.05;
        insertBox(m_viaCells, idx,
                  v.x_mm - margin, v.y_mm - margin,
                  v.x_mm + margin, v.y_mm + margin);
    }

    template <typename Fn>
    bool VisitPads(double min_x, double min_y, double max_x, double max_y, Fn&& visitor) const
    {
        return visitCells(m_padCells, m_seenPad, min_x, min_y, max_x, max_y, std::forward<Fn>(visitor));
    }

    template <typename Fn>
    bool VisitTracks(double min_x, double min_y, double max_x, double max_y, Fn&& visitor) const
    {
        return visitCells(m_trackCells, m_seenTrack, min_x, min_y, max_x, max_y, std::forward<Fn>(visitor));
    }

    template <typename Fn>
    bool VisitVias(double min_x, double min_y, double max_x, double max_y, Fn&& visitor) const
    {
        return visitCells(m_viaCells, m_seenVia, min_x, min_y, max_x, max_y, std::forward<Fn>(visitor));
    }

private:
    int cellX(double x) const
    {
        return std::clamp(static_cast<int>(std::floor((x - m_minX) / m_cell)), 0, m_cols - 1);
    }

    int cellY(double y) const
    {
        return std::clamp(static_cast<int>(std::floor((y - m_minY) / m_cell)), 0, m_rows - 1);
    }

    void insertBox(std::vector<std::vector<int>>& cells,
                   int idx,
                   double min_x,
                   double min_y,
                   double max_x,
                   double max_y)
    {
        const int x0 = cellX(min_x);
        const int x1 = cellX(max_x);
        const int y0 = cellY(min_y);
        const int y1 = cellY(max_y);
        for (int cy = y0; cy <= y1; ++cy)
        {
            const std::size_t row_off = static_cast<std::size_t>(cy) * static_cast<std::size_t>(m_cols);
            for (int cx = x0; cx <= x1; ++cx)
            {
                cells[row_off + static_cast<std::size_t>(cx)].push_back(idx);
            }
        }
    }

    template <typename Fn>
    bool visitCells(const std::vector<std::vector<int>>& cells,
                    std::vector<int>& seen,
                    double min_x,
                    double min_y,
                    double max_x,
                    double max_y,
                    Fn&& visitor) const
    {
        if (m_stamp >= 1000000000)
        {
            std::fill(m_seenPad.begin(), m_seenPad.end(), 0);
            std::fill(m_seenTrack.begin(), m_seenTrack.end(), 0);
            std::fill(m_seenVia.begin(), m_seenVia.end(), 0);
            m_stamp = 1;
        }
        const int cur = ++m_stamp;
        const int x0 = cellX(min_x);
        const int x1 = cellX(max_x);
        const int y0 = cellY(min_y);
        const int y1 = cellY(max_y);
        for (int cy = y0; cy <= y1; ++cy)
        {
            const std::size_t row_off = static_cast<std::size_t>(cy) * static_cast<std::size_t>(m_cols);
            for (int cx = x0; cx <= x1; ++cx)
            {
                for (const int idx : cells[row_off + static_cast<std::size_t>(cx)])
                {
                    if (seen[static_cast<std::size_t>(idx)] == cur)
                    {
                        continue;
                    }
                    seen[static_cast<std::size_t>(idx)] = cur;
                    if (!visitor(idx))
                    {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    double                        m_minX = 0.0;
    double                        m_minY = 0.0;
    double                        m_cell = 2.5;
    int                           m_cols = 1;
    int                           m_rows = 1;
    std::vector<std::vector<int>> m_padCells;
    std::vector<std::vector<int>> m_trackCells;
    std::vector<std::vector<int>> m_viaCells;
    mutable std::vector<int>      m_seenPad;
    mutable std::vector<int>      m_seenTrack;
    mutable std::vector<int>      m_seenVia;
    mutable int                   m_stamp = 1;
};

bool SegmentClearsObstacles(double x1,
                            double y1,
                            double x2,
                            double y2,
                            int layer_idx,
                            const std::string& net,
                            double half_w,
                            double net_clr,
                            const PcbOutlineSpec& outline,
                            const PcbAutorouteOptions& options,
                            const std::vector<RouterPadWorld>& pads,
                            const std::vector<RouterTrackObst>& tracks,
                            const std::vector<RouterViaObst>& vias,
                            const RouterSpatialIndex& spatial)
{
    constexpr double kEps = 0.025;
    const double edge_req = options.copper_edge_clearance_mm + half_w + kEps;
    if (!IsPointInsidePcbOutline(x1, y1, outline, edge_req) ||
        !IsPointInsidePcbOutline(x2, y2, outline, edge_req) ||
        !IsPointInsidePcbOutline(0.5 * (x1 + x2), 0.5 * (y1 + y2), outline, edge_req))
    {
        return false;
    }

    const double sminx = std::min(x1, x2);
    const double smaxx = std::max(x1, x2);
    const double sminy = std::min(y1, y2);
    const double smaxy = std::max(y1, y2);

    const double pad_q = half_w + std::max(net_clr, options.hole_clearance_mm) + 0.05;
    const bool pads_clear = spatial.VisitPads(
        sminx - pad_q, sminy - pad_q, smaxx + pad_q, smaxy + pad_q,
        [&](int idx) -> bool
        {
            const auto& pad = pads[static_cast<std::size_t>(idx)];
            if (pad.is_npth)
            {
                const double req = pad.drill_r_mm + half_w + std::max(options.hole_clearance_mm, net_clr) + kEps;
                return DistPointToSegmentSq(pad.cx_mm, pad.cy_mm, x1, y1, x2, y2) >= req * req;
            }
            if (pad.net_name == net)
            {
                return true;
            }
            const bool same_layer = std::find(pad.layer_indices.begin(), pad.layer_indices.end(), layer_idx) !=
                                    pad.layer_indices.end();
            if (same_layer)
            {
                const double req = half_w + std::max(net_clr, pad.net_clr_mm) + kEps;
                return DistSegToPadSq(x1, y1, x2, y2, pad) >= req * req;
            }
            if (pad.is_tht && pad.drill_r_mm > 0.0)
            {
                const double req = pad.drill_r_mm + half_w + std::max(options.hole_clearance_mm, net_clr) + kEps;
                return DistPointToSegmentSq(pad.cx_mm, pad.cy_mm, x1, y1, x2, y2) >= req * req;
            }
            return true;
        });
    if (!pads_clear)
    {
        return false;
    }

    const double tr_q = half_w + net_clr + 0.05;
    const bool tracks_clear = spatial.VisitTracks(
        sminx - tr_q, sminy - tr_q, smaxx + tr_q, smaxy + tr_q,
        [&](int idx) -> bool
        {
            const auto& tr = tracks[static_cast<std::size_t>(idx)];
            if (tr.layer_idx != layer_idx || tr.net_name == net)
            {
                return true;
            }
            const double req = half_w + tr.half_w_mm + std::max(net_clr, tr.net_clr_mm) + kEps;
            return DistSegmentToSegmentSq(x1, y1, x2, y2, tr.x1_mm, tr.y1_mm, tr.x2_mm, tr.y2_mm) >= req * req;
        });
    if (!tracks_clear)
    {
        return false;
    }

    const double via_q = half_w + net_clr + 0.05;
    const bool vias_clear = spatial.VisitVias(
        sminx - via_q, sminy - via_q, smaxx + via_q, smaxy + via_q,
        [&](int idx) -> bool
        {
            const auto& v = vias[static_cast<std::size_t>(idx)];
            if (v.net_name == net)
            {
                return true;
            }
            if (layer_idx >= 0 && layer_idx < 32 &&
                ((v.routing_layer_mask & (1u << static_cast<unsigned>(layer_idx))) == 0u))
            {
                return true;
            }
            const double req = half_w + v.outer_r_mm + std::max(net_clr, v.net_clr_mm) + kEps;
            return DistPointToSegmentSq(v.x_mm, v.y_mm, x1, y1, x2, y2) >= req * req;
        });
    return vias_clear;
}

std::string StripLeadingSlashLocal(const std::string& net)
{
    if (!net.empty() && net.front() == '/')
    {
        return net.substr(1);
    }
    return net;
}

std::string NetLeafUpperLocal(const std::string& net)
{
    const std::size_t slash = net.find_last_of('/');
    std::string leaf = (slash != std::string::npos) ? net.substr(slash + 1) : net;
    for (char& ch : leaf)
    {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return leaf;
}

bool EndsWithIcaseLocal(const std::string& s, const char* suf)
{
    const std::size_t slen = std::strlen(suf);
    if (s.size() < slen)
    {
        return false;
    }
    const std::size_t off = s.size() - slen;
    for (std::size_t i = 0; i < slen; ++i)
    {
        if (std::tolower(static_cast<unsigned char>(s[off + i])) !=
            std::tolower(static_cast<unsigned char>(suf[i])))
        {
            return false;
        }
    }
    return true;
}

std::string CanonicalDiffPairStemLocal(const std::string& net, char& out_polarity)
{
    out_polarity = 0;
    if (net.empty())
    {
        return {};
    }
    const std::size_t slash = net.find_last_of('/');
    const std::string prefix = (slash != std::string::npos) ? net.substr(0, slash + 1) : std::string();
    const std::string leaf   = (slash != std::string::npos) ? net.substr(slash + 1) : net;
    if (leaf.size() < 2)
    {
        return {};
    }
    struct SuffixPair
    {
        const char* pos;
        const char* neg;
        const char* keep;
    };
    static constexpr SuffixPair kPairs[] = {
        {"_DP", "_DM", ""},
        {"_D_P", "_D_N", "_D"},
        {"_P", "_N", ""},
        {"_+", "_-", ""},
        {"+", "-", ""},
        {"TXP", "TXN", "TX"},
        {"RXP", "RXN", "RX"},
        {"CLKP", "CLKN", "CLK"},
        {"DP", "DM", ""},
    };
    for (const auto& sp : kPairs)
    {
        if (EndsWithIcaseLocal(leaf, sp.pos))
        {
            const std::size_t slen = std::strlen(sp.pos);
            if (leaf.size() > slen)
            {
                const std::string stem = leaf.substr(0, leaf.size() - slen);
                if (stem.empty() || (sp.pos[0] == '+' && (stem == "3V3" || stem == "5V" || stem == "12V" || stem == "1V8")))
                {
                    continue;
                }
                out_polarity = 'P';
                return ToLowerAsciiLocal(prefix + stem + sp.keep);
            }
        }
        if (EndsWithIcaseLocal(leaf, sp.neg))
        {
            const std::size_t slen = std::strlen(sp.neg);
            if (leaf.size() > slen)
            {
                const std::string stem = leaf.substr(0, leaf.size() - slen);
                if (stem.empty() || (sp.neg[0] == '-' && (stem == "3V3" || stem == "5V" || stem == "12V" || stem == "1V8")))
                {
                    continue;
                }
                out_polarity = 'N';
                return ToLowerAsciiLocal(prefix + stem + sp.keep);
            }
        }
    }
    return {};
}

bool IsCrystalNetNameLocal(const std::string& net, const std::vector<std::string>& explicit_crystal_nets)
{
    const std::string stripped = ToLowerAsciiLocal(StripLeadingSlashLocal(net));
    for (const auto& cn : explicit_crystal_nets)
    {
        if (ToLowerAsciiLocal(StripLeadingSlashLocal(cn)) == stripped)
        {
            return true;
        }
    }
    const std::string leaf = NetLeafUpperLocal(net);
    return leaf.rfind("OSC", 0) == 0 || leaf.rfind("XTAL", 0) == 0 ||
           leaf.rfind("XIN", 0) == 0 || leaf.rfind("XOUT", 0) == 0 ||
           leaf.find("XTAL") != std::string::npos || leaf.find("OSC_") != std::string::npos;
}

bool IsCriticalTimingOrSwitchingNetLocal(const std::string& net, const std::vector<std::string>& explicit_crystal_nets)
{
    if (IsCrystalNetNameLocal(net, explicit_crystal_nets))
    {
        return true;
    }
    const std::string leaf = NetLeafUpperLocal(net);
    if (leaf == "SW" || leaf.rfind("SW_", 0) == 0 ||
        leaf == "BST" || leaf == "BTST" || leaf.rfind("BST_", 0) == 0 || leaf.rfind("BTST_", 0) == 0 ||
        leaf == "FB" || leaf.rfind("FB_", 0) == 0 || leaf.rfind("VFB", 0) == 0)
    {
        return true;
    }
    if (leaf.find("MCLK") != std::string::npos || leaf.find("SDIO") != std::string::npos ||
        leaf.find("QSPI") != std::string::npos || leaf.find("50R") != std::string::npos ||
        leaf.rfind("RF_", 0) == 0 || leaf.rfind("ANT", 0) == 0)
    {
        return true;
    }
    return false;
}

bool IsHighSpeedSingleEnded50OhmNetLocal(const std::string& net, double& out_target_ohms)
{
    bool   is_diff = false;
    double target  = 0.0;
    if (lixteen::pcb::TryInferImpedanceFromIdentifier(net, is_diff, target) && !is_diff && target >= 25.0)
    {
        out_target_ohms = target;
        return true;
    }
    const std::string leaf = NetLeafUpperLocal(net);
    if (leaf.find("MCLK") != std::string::npos || leaf.find("SDIO") != std::string::npos ||
        leaf.find("QSPI") != std::string::npos || leaf.rfind("RF_", 0) == 0 ||
        leaf.rfind("ANT", 0) == 0 || leaf.find("50R") != std::string::npos)
    {
        out_target_ohms = 50.0;
        return true;
    }
    return false;
}

bool IsPowerTrunkNetLocal(const std::string& net)
{
    const std::string leaf = NetLeafUpperLocal(net);
    if (leaf.empty() || leaf == "GND" || leaf == "AGND" || leaf == "DGND" || leaf == "PGND")
    {
        return false;
    }
    if (leaf.front() == '+')
    {
        return true;
    }
    return leaf == "VBUS" || leaf == "VSYS" || leaf == "VBAT" || leaf == "VIN" || leaf == "VOUT" ||
           leaf == "PMID" || leaf == "3V3" || leaf == "5V" || leaf == "1V8" || leaf == "12V" ||
           leaf.rfind("VBUS_", 0) == 0 || leaf.rfind("VCC", 0) == 0 || leaf.rfind("VDD", 0) == 0 ||
           leaf.rfind("AVDD", 0) == 0 || leaf.rfind("DVDD", 0) == 0 || leaf.rfind("PWR_", 0) == 0;
}

bool SegmentCrossesAnyBoxLocal(double x1,
                               double y1,
                               double x2,
                               double y2,
                               const std::vector<PcbBox2DMm>& boxes,
                               double inflate_mm)
{
    const double r_sq = inflate_mm * inflate_mm;
    for (const auto& b : boxes)
    {
        if (DistSegmentToBoxSq(x1, y1, x2, y2, b) < r_sq)
        {
            return true;
        }
    }
    return false;
}

bool PointInsideAnyBoxLocal(double x, double y, const std::vector<PcbBox2DMm>& boxes)
{
    for (const auto& b : boxes)
    {
        if (x >= b.min_x_mm && x <= b.max_x_mm && y >= b.min_y_mm && y <= b.max_y_mm)
        {
            return true;
        }
    }
    return false;
}

void CleanupRoutedTracksGeometry(
    std::vector<PcbRoutedTrackSeg>& net_tracks,
    const std::string& net,
    double net_clr,
    bool is_crystal_net,
    const std::vector<std::size_t>& job_pad_indices,
    const std::vector<PcbRoutedVia>& net_vias,
    const std::vector<RouterViaObst>& base_vias,
    const std::vector<RouterPadWorld>& world_pads,
    const std::vector<std::string>& layers,
    const std::unordered_map<std::string, int>& layer_map,
    const std::vector<bool>& layer_blocks_crystal,
    const PcbOutlineSpec& outline,
    const PcbAutorouteOptions& options,
    const std::vector<RouterTrackObst>& active_tracks,
    const std::vector<RouterViaObst>& active_vias,
    const RouterSpatialIndex& spatial,
    int& out_corners_mitered,
    int& out_acute_beveled)
{
    constexpr double kPtTol = 1e-3;
    constexpr double kCos89 = 0.01745240643728351;  // cos(89 deg)

    auto ptsNear = [&](double x1, double y1, double x2, double y2) -> bool
    {
        return std::hypot(x2 - x1, y2 - y1) <= kPtTol;
    };

    auto isPinnedAnchor = [&](double px, double py) -> bool
    {
        for (const std::size_t pi : job_pad_indices)
        {
            const auto& pd = world_pads[pi];
            if (std::hypot(px - pd.cx_mm, py - pd.cy_mm) <= 0.08)
            {
                return true;
            }
        }
        for (const auto& vi : net_vias)
        {
            if (std::hypot(px - vi.x_mm, py - vi.y_mm) <= 0.08)
            {
                return true;
            }
        }
        for (const auto& vi : base_vias)
        {
            if (vi.net_name == net && std::hypot(px - vi.x_mm, py - vi.y_mm) <= 0.08)
            {
                return true;
            }
        }
        return false;
    };

    // Pass 1: Merge collinear adjacent segments at degree-2 unpinned vertices
    bool merged = true;
    int merge_guard = 0;
    while (merged && merge_guard < 128)
    {
        merged = false;
        ++merge_guard;
        for (std::size_t i = 0; i < net_tracks.size() && !merged; ++i)
        {
            const auto& sa = net_tracks[i];
            const double la = std::hypot(sa.x2_mm - sa.x1_mm, sa.y2_mm - sa.y1_mm);
            if (la < 1e-4)
            {
                net_tracks.erase(net_tracks.begin() + static_cast<std::ptrdiff_t>(i));
                merged = true;
                break;
            }
            for (std::size_t j = i + 1; j < net_tracks.size(); ++j)
            {
                const auto& sb = net_tracks[j];
                if (sa.layer != sb.layer || std::abs(sa.width_mm - sb.width_mm) > 1e-4)
                {
                    continue;
                }
                const double lb = std::hypot(sb.x2_mm - sb.x1_mm, sb.y2_mm - sb.y1_mm);
                if (lb < 1e-4)
                {
                    continue;
                }
                double vx = 0.0, vy = 0.0, ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
                bool shared = false;
                if (ptsNear(sa.x2_mm, sa.y2_mm, sb.x1_mm, sb.y1_mm))
                {
                    vx = sa.x2_mm; vy = sa.y2_mm; ax = sa.x1_mm; ay = sa.y1_mm; bx = sb.x2_mm; by = sb.y2_mm; shared = true;
                }
                else if (ptsNear(sa.x2_mm, sa.y2_mm, sb.x2_mm, sb.y2_mm))
                {
                    vx = sa.x2_mm; vy = sa.y2_mm; ax = sa.x1_mm; ay = sa.y1_mm; bx = sb.x1_mm; by = sb.y1_mm; shared = true;
                }
                else if (ptsNear(sa.x1_mm, sa.y1_mm, sb.x1_mm, sb.y1_mm))
                {
                    vx = sa.x1_mm; vy = sa.y1_mm; ax = sa.x2_mm; ay = sa.y2_mm; bx = sb.x2_mm; by = sb.y2_mm; shared = true;
                }
                else if (ptsNear(sa.x1_mm, sa.y1_mm, sb.x2_mm, sb.y2_mm))
                {
                    vx = sa.x1_mm; vy = sa.y1_mm; ax = sa.x2_mm; ay = sa.y2_mm; bx = sb.x1_mm; by = sb.y1_mm; shared = true;
                }
                if (!shared || isPinnedAnchor(vx, vy))
                {
                    continue;
                }
                int deg = 0;
                for (const auto& sc : net_tracks)
                {
                    if (sc.layer != sa.layer) continue;
                    if (ptsNear(sc.x1_mm, sc.y1_mm, vx, vy) || ptsNear(sc.x2_mm, sc.y2_mm, vx, vy))
                    {
                        ++deg;
                    }
                }
                if (deg != 2) continue;

                const double u1x = (ax - vx) / la, u1y = (ay - vy) / la;
                const double u2x = (bx - vx) / lb, u2y = (by - vy) / lb;
                const double dot = u1x * u2x + u1y * u2y;
                if (dot < -0.9995)
                {
                    PcbRoutedTrackSeg comb = sa;
                    comb.x1_mm = ax;
                    comb.y1_mm = ay;
                    comb.x2_mm = bx;
                    comb.y2_mm = by;
                    net_tracks[i] = comb;
                    net_tracks.erase(net_tracks.begin() + static_cast<std::ptrdiff_t>(j));
                    merged = true;
                    break;
                }
            }
        }
    }

    // Pass 2: Bevel acute (< 89 deg) corners and miter orthogonal (90 deg) corners with obstacle verification
    bool changed = true;
    int miter_guard = 0;
    while (changed && miter_guard < 96)
    {
        changed = false;
        ++miter_guard;
        for (std::size_t i = 0; i < net_tracks.size() && !changed; ++i)
        {
            for (std::size_t j = i + 1; j < net_tracks.size(); ++j)
            {
                const auto sa = net_tracks[i];
                const auto sb = net_tracks[j];
                if (sa.layer != sb.layer)
                {
                    continue;
                }
                const auto lit = layer_map.find(sa.layer);
                if (lit == layer_map.end())
                {
                    continue;
                }
                const int l_idx = lit->second;
                const double la = std::hypot(sa.x2_mm - sa.x1_mm, sa.y2_mm - sa.y1_mm);
                const double lb = std::hypot(sb.x2_mm - sb.x1_mm, sb.y2_mm - sb.y1_mm);
                if (la < 0.08 || lb < 0.08)
                {
                    continue;
                }

                double vx = 0.0, vy = 0.0, ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
                int shared_case = 0;
                if (ptsNear(sa.x2_mm, sa.y2_mm, sb.x1_mm, sb.y1_mm))
                {
                    vx = sa.x2_mm; vy = sa.y2_mm; ax = sa.x1_mm; ay = sa.y1_mm; bx = sb.x2_mm; by = sb.y2_mm; shared_case = 1;
                }
                else if (ptsNear(sa.x2_mm, sa.y2_mm, sb.x2_mm, sb.y2_mm))
                {
                    vx = sa.x2_mm; vy = sa.y2_mm; ax = sa.x1_mm; ay = sa.y1_mm; bx = sb.x1_mm; by = sb.y1_mm; shared_case = 2;
                }
                else if (ptsNear(sa.x1_mm, sa.y1_mm, sb.x1_mm, sb.y1_mm))
                {
                    vx = sa.x1_mm; vy = sa.y1_mm; ax = sa.x2_mm; ay = sa.y2_mm; bx = sb.x2_mm; by = sb.y2_mm; shared_case = 3;
                }
                else if (ptsNear(sa.x1_mm, sa.y1_mm, sb.x2_mm, sb.y2_mm))
                {
                    vx = sa.x1_mm; vy = sa.y1_mm; ax = sa.x2_mm; ay = sa.y2_mm; bx = sb.x1_mm; by = sb.y1_mm; shared_case = 4;
                }
                if (shared_case == 0)
                {
                    continue;
                }

                const double u1x = (ax - vx) / la, u1y = (ay - vy) / la;
                const double u2x = (bx - vx) / lb, u2y = (by - vy) / lb;
                const double dot = u1x * u2x + u1y * u2y;

                const bool is_acute = (dot > kCos89 && dot < 0.9998);
                const bool is_right = (std::abs(dot) < 0.05 && std::abs(sa.width_mm - sb.width_mm) < 1e-4 &&
                                       la >= 0.45 && lb >= 0.45);
                if (!is_acute && !is_right)
                {
                    continue;
                }
                if (isPinnedAnchor(vx, vy))
                {
                    continue;
                }
                int deg = 0;
                for (const auto& sc : net_tracks)
                {
                    if (sc.layer != sa.layer) continue;
                    if (ptsNear(sc.x1_mm, sc.y1_mm, vx, vy) || ptsNear(sc.x2_mm, sc.y2_mm, vx, vy))
                    {
                        ++deg;
                    }
                }
                if (deg != 2)
                {
                    continue;
                }

                const double check_half_w = 0.5 * std::max(sa.width_mm, sb.width_mm);
                const double bevel_w      = std::min(sa.width_mm, sb.width_mm);
                const double max_cut      = is_acute ? std::min({0.45 * la, 0.45 * lb, 0.65})
                                                     : std::min({0.35 * la, 0.35 * lb, 0.55});
                const double cuts[2] = {max_cut, 0.55 * max_cut};
                for (const double c : cuts)
                {
                    if (c < 0.05) continue;
                    const double p1x = vx + c * u1x;
                    const double p1y = vy + c * u1y;
                    const double p2x = vx + c * u2x;
                    const double p2y = vy + c * u2y;
                    if (std::hypot(p2x - p1x, p2y - p1y) < 0.04)
                    {
                        continue;
                    }
                    if (!SegmentClearsObstacles(p1x, p1y, p2x, p2y, l_idx, net, check_half_w, net_clr,
                                                outline, options, world_pads, active_tracks, active_vias, spatial))
                    {
                        continue;
                    }
                    if (!is_crystal_net && !options.crystal_keepouts.empty() &&
                        l_idx >= 0 && l_idx < static_cast<int>(layer_blocks_crystal.size()) &&
                        layer_blocks_crystal[static_cast<std::size_t>(l_idx)] &&
                        SegmentCrossesAnyBoxLocal(p1x, p1y, p2x, p2y, options.crystal_keepouts, check_half_w + net_clr + 0.025))
                    {
                        continue;
                    }

                    // Apply bevel/miter cleanly: A becomes (a_other -> p1), B becomes (p2 -> b_other), add (p1 -> p2)
                    net_tracks[i].x1_mm = ax;
                    net_tracks[i].y1_mm = ay;
                    net_tracks[i].x2_mm = p1x;
                    net_tracks[i].y2_mm = p1y;
                    net_tracks[j].x1_mm = p2x;
                    net_tracks[j].y1_mm = p2y;
                    net_tracks[j].x2_mm = bx;
                    net_tracks[j].y2_mm = by;
                    net_tracks.push_back({p1x, p1y, p2x, p2y, bevel_w, sa.layer, net});
                    if (is_acute)
                    {
                        ++out_acute_beveled;
                    }
                    else
                    {
                        ++out_corners_mitered;
                    }
                    changed = true;
                    break;
                }
            }
        }
    }
    (void)layers;
}

}  // namespace

int CountAcuteTrackAngles(const std::vector<PcbRoutedTrackSeg>& tracks)
{
    constexpr double kPtTol = 1e-3;
    constexpr double kCos89 = 0.01745240643728351;  // cos(89 deg)

    std::map<std::pair<std::string, std::string>, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < tracks.size(); ++i)
    {
        const double len = std::hypot(tracks[i].x2_mm - tracks[i].x1_mm, tracks[i].y2_mm - tracks[i].y1_mm);
        if (len < 1e-3)
        {
            continue;
        }
        groups[{tracks[i].net_name, NormalizeLayerName(tracks[i].layer)}].push_back(i);
    }

    int acute_count = 0;
    for (const auto& [key, idxs] : groups)
    {
        (void)key;
        for (std::size_t a = 0; a < idxs.size(); ++a)
        {
            const auto& sa = tracks[idxs[a]];
            const double la = std::hypot(sa.x2_mm - sa.x1_mm, sa.y2_mm - sa.y1_mm);
            for (std::size_t b = a + 1; b < idxs.size(); ++b)
            {
                const auto& sb = tracks[idxs[b]];
                const double lb = std::hypot(sb.x2_mm - sb.x1_mm, sb.y2_mm - sb.y1_mm);

                double vx = 0.0, vy = 0.0, ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
                bool shared = false;
                if (std::hypot(sa.x1_mm - sb.x1_mm, sa.y1_mm - sb.y1_mm) <= kPtTol)
                {
                    vx = sa.x1_mm; vy = sa.y1_mm; ax = sa.x2_mm; ay = sa.y2_mm; bx = sb.x2_mm; by = sb.y2_mm; shared = true;
                }
                else if (std::hypot(sa.x1_mm - sb.x2_mm, sa.y1_mm - sb.y2_mm) <= kPtTol)
                {
                    vx = sa.x1_mm; vy = sa.y1_mm; ax = sa.x2_mm; ay = sa.y2_mm; bx = sb.x1_mm; by = sb.y1_mm; shared = true;
                }
                else if (std::hypot(sa.x2_mm - sb.x1_mm, sa.y2_mm - sb.y1_mm) <= kPtTol)
                {
                    vx = sa.x2_mm; vy = sa.y2_mm; ax = sa.x1_mm; ay = sa.y1_mm; bx = sb.x2_mm; by = sb.y2_mm; shared = true;
                }
                else if (std::hypot(sa.x2_mm - sb.x2_mm, sa.y2_mm - sb.y2_mm) <= kPtTol)
                {
                    vx = sa.x2_mm; vy = sa.y2_mm; ax = sa.x1_mm; ay = sa.y1_mm; bx = sb.x1_mm; by = sb.y1_mm; shared = true;
                }
                if (!shared)
                {
                    continue;
                }
                const double dot = ((ax - vx) * (bx - vx) + (ay - vy) * (by - vy)) / (la * lb);
                if (dot > kCos89 && dot < 0.9998)
                {
                    ++acute_count;
                }
            }
        }
    }
    return acute_count;
}

PcbAutorouteResult AutoroutePcbNets(
    const PcbOutlineSpec& outline,
    const std::vector<PcbRouterPadInput>& pads_in,
    const std::vector<PcbExistingTrackInput>& existing_tracks,
    const std::vector<PcbExistingViaInput>& existing_vias,
    const PcbAutorouteOptions& options)
{
    PcbAutorouteResult result;

    std::unordered_set<std::string> plane_set;
    for (const auto& pl : options.plane_layers)
    {
        if (!pl.empty())
        {
            plane_set.insert(NormalizeLayerName(pl));
        }
    }

    std::vector<std::string> all_cu_layers;
    {
        std::unordered_set<std::string> seen;
        const std::vector<std::string> src = options.layer_names.empty()
                                                 ? std::vector<std::string>{"F.Cu", "B.Cu"}
                                                 : options.layer_names;
        for (const auto& l : src)
        {
            const std::string nl = NormalizeLayerName(l);
            if (seen.insert(nl).second)
            {
                all_cu_layers.push_back(nl);
            }
        }
        for (const auto& pl : plane_set)
        {
            if (seen.insert(pl).second)
            {
                all_cu_layers.push_back(pl);
            }
        }
    }

    std::vector<std::string> layers;
    for (const auto& l : all_cu_layers)
    {
        if (plane_set.count(l) == 0)
        {
            layers.push_back(l);
        }
    }
    if (layers.empty())
    {
        layers = all_cu_layers;
    }

    std::unordered_map<std::string, int> layer_map;
    for (int i = 0; i < static_cast<int>(layers.size()); ++i)
    {
        layer_map[layers[static_cast<std::size_t>(i)]] = i;
    }
    const int num_layers = static_cast<int>(layers.size());

    // Build effective stackup snapshot for impedance & reference-plane queries (2..32 copper layers)
    lixteen::pcb::StackupSnapshot eff_stackup = options.stackup;
    if (eff_stackup.copper_layers.empty())
    {
        int inferred_cu = std::max<int>(2, static_cast<int>(all_cu_layers.size()));
        if (inferred_cu > 2 && (inferred_cu % 2) != 0)
        {
            ++inferred_cu;
        }
        inferred_cu = std::clamp(inferred_cu, 2, lixteen::pcb::kMaxCopperLayers);
        eff_stackup.NormalizeDefaultIfEmpty(inferred_cu);
    }
    else
    {
        eff_stackup.NormalizeDefaultIfEmpty(eff_stackup.copper_layer_count);
    }

    std::vector<int> routing_cu_idx(static_cast<std::size_t>(num_layers), 0);
    std::vector<bool> layer_has_adj_plane(static_cast<std::size_t>(num_layers), false);
    std::vector<bool> layer_blocks_crystal(static_cast<std::size_t>(num_layers), false);
    for (int l = 0; l < num_layers; ++l)
    {
        const int cu_idx = lixteen::pcb::ResolveCopperLayerIndexByName(eff_stackup, layers[static_cast<std::size_t>(l)]);
        routing_cu_idx[static_cast<std::size_t>(l)] = std::clamp(cu_idx, 0, 31);
        layer_blocks_crystal[static_cast<std::size_t>(l)] = (layers[static_cast<std::size_t>(l)] == "F.Cu" || cu_idx <= 1);
        for (int delta : {-1, 1})
        {
            const int adj = cu_idx + delta;
            if (adj >= 0 && adj < static_cast<int>(eff_stackup.copper_layers.size()))
            {
                const auto& adj_cu = eff_stackup.copper_layers[static_cast<std::size_t>(adj)];
                if (adj_cu.is_plane_hint || plane_set.count(NormalizeLayerName(adj_cu.layer_name)) > 0)
                {
                    layer_has_adj_plane[static_cast<std::size_t>(l)] = true;
                }
            }
        }
    }

    auto computeRoutingMaskForCuMask = [&](std::uint32_t cu_mask) -> std::uint32_t
    {
        std::uint32_t rmask = 0u;
        for (int l = 0; l < num_layers && l < 32; ++l)
        {
            if ((cu_mask & (1u << static_cast<unsigned>(routing_cu_idx[static_cast<std::size_t>(l)]))) != 0u)
            {
                rmask |= (1u << static_cast<unsigned>(l));
            }
        }
        return rmask;
    };

    struct ResolvedViaSpan
    {
        std::string   via_type = "through";
        std::string   top_layer = "F.Cu";
        std::string   bot_layer = "B.Cu";
        int           top_cu_idx = 0;
        int           bot_cu_idx = 1;
        std::uint32_t cu_span_mask = 0xFFFFFFFFu;
        std::uint32_t routing_layer_mask = 0xFFFFFFFFu;
        double        diameter_mm = 0.60;
        double        drill_mm    = 0.30;
        double        cost_weight = 1.0;
        bool          is_microvia = false;
        bool          is_through  = true;
    };

    std::vector<lixteen::pcb::HdiViaSpanPreset> raw_spans = options.via_spans;
    if (raw_spans.empty())
    {
        raw_spans = lixteen::pcb::BuildDefaultHdiViaSpans(eff_stackup.copper_layer_count, options.hdi_mode);
    }

    std::vector<ResolvedViaSpan> resolved_spans;
    for (const auto& sp : raw_spans)
    {
        const std::string tl = NormalizeLayerName(sp.top_layer);
        const std::string bl = NormalizeLayerName(sp.bot_layer);
        int tcu = lixteen::pcb::ResolveCopperLayerIndexByName(eff_stackup, tl);
        int bcu = lixteen::pcb::ResolveCopperLayerIndexByName(eff_stackup, bl);
        if (tcu == bcu) continue;
        if (tcu > bcu) std::swap(tcu, bcu);

        ResolvedViaSpan r;
        r.via_type    = ToLowerAsciiLocal(sp.via_type);
        r.is_microvia = (r.via_type == "microvia" || r.via_type == "micro");
        r.is_through  = (r.via_type == "through" || (tcu == 0 && bcu == eff_stackup.copper_layer_count - 1));
        if (r.is_through)
        {
            r.via_type  = "through";
            r.top_layer = "F.Cu";
            r.bot_layer = "B.Cu";
            tcu = 0;
            bcu = std::max(1, eff_stackup.copper_layer_count - 1);
        }
        else
        {
            r.top_layer = eff_stackup.copper_layers[static_cast<std::size_t>(tcu)].layer_name;
            r.bot_layer = eff_stackup.copper_layers[static_cast<std::size_t>(bcu)].layer_name;
            if (!r.is_microvia)
            {
                r.via_type = (tcu == 0 || bcu == eff_stackup.copper_layer_count - 1) ? "blind" : "buried";
            }
        }
        r.top_cu_idx         = tcu;
        r.bot_cu_idx         = bcu;
        r.cu_span_mask       = BuildLayerRangeMask(tcu, bcu);
        r.routing_layer_mask = computeRoutingMaskForCuMask(r.cu_span_mask);
        r.diameter_mm        = std::max(r.is_microvia ? 0.15 : 0.25, sp.diameter_mm);
        r.drill_mm           = std::max(r.is_microvia ? 0.075 : 0.12, sp.drill_mm);
        r.cost_weight        = std::clamp(sp.cost_weight, 0.25, 4.0);
        resolved_spans.push_back(std::move(r));
    }
    if (resolved_spans.empty())
    {
        ResolvedViaSpan def;
        def.via_type           = "through";
        def.top_layer          = "F.Cu";
        def.bot_layer          = "B.Cu";
        def.top_cu_idx         = 0;
        def.bot_cu_idx         = std::max(1, eff_stackup.copper_layer_count - 1);
        def.cu_span_mask       = BuildLayerRangeMask(0, def.bot_cu_idx);
        def.routing_layer_mask = computeRoutingMaskForCuMask(def.cu_span_mask);
        def.diameter_mm        = options.default_via_diameter_mm;
        def.drill_mm           = options.default_via_drill_mm;
        def.cost_weight        = 1.0;
        def.is_through         = true;
        resolved_spans.push_back(std::move(def));
    }
    const int num_spans = static_cast<int>(resolved_spans.size());

    const PcbOutlineGeometryResult bounds = BuildPcbOutlinePrimitives(outline);
    double step = std::clamp(options.grid_step_mm, 0.125, 0.5);
    const double bw = std::max(4.0, bounds.max_x_mm - bounds.min_x_mm);
    const double bh = std::max(4.0, bounds.max_y_mm - bounds.min_y_mm);
    while ((bw / step + 1.0) * (bh / step + 1.0) * num_layers > 900000.0 && step < 0.5)
    {
        step += 0.05;
    }

    const double origin_x = bounds.min_x_mm;
    const double origin_y = bounds.min_y_mm;
    const int nx = static_cast<int>(std::floor(bw / step)) + 1;
    const int ny = static_cast<int>(std::floor(bh / step)) + 1;
    const int layer_stride = nx * ny;
    const int total_nodes = num_layers * layer_stride;

    std::vector<double> xs(static_cast<std::size_t>(nx));
    for (int ix = 0; ix < nx; ++ix)
    {
        xs[static_cast<std::size_t>(ix)] = origin_x + ix * step;
    }
    std::vector<double> ys(static_cast<std::size_t>(ny));
    for (int iy = 0; iy < ny; ++iy)
    {
        ys[static_cast<std::size_t>(iy)] = origin_y + iy * step;
    }
    auto node_x = [&](int ix) -> double { return xs[static_cast<std::size_t>(ix)]; };
    auto node_y = [&](int iy) -> double { return ys[static_cast<std::size_t>(iy)]; };
    auto encode_node = [&](int l, int ix, int iy) -> int { return l * layer_stride + iy * nx + ix; };

    // Build obstacle pads (include outline mounting holes as NPTH obstacles)
    std::vector<RouterPadWorld> world_pads;
    world_pads.reserve(pads_in.size() + outline.mounting_holes.size());
    std::map<std::string, std::vector<std::size_t>> net_pad_indices;

    for (const auto& p : pads_in)
    {
        RouterPadWorld wp;
        wp.cx_mm = p.x_mm;
        wp.cy_mm = p.y_mm;
        wp.half_w_mm = 0.5 * std::max(0.2, p.size_x_mm);
        wp.half_h_mm = 0.5 * std::max(0.2, p.size_y_mm);
        wp.bbox = {p.x_mm - wp.half_w_mm, p.y_mm - wp.half_h_mm,
                   p.x_mm + wp.half_w_mm, p.y_mm + wp.half_h_mm};
        wp.drill_r_mm = 0.5 * std::max(0.0, p.drill_mm);
        wp.is_tht = p.is_tht;
        wp.is_npth = p.is_npth;
        wp.net_name = p.net_name;
        wp.net_clr_mm = ResolveNetRule(p.net_name, options).clearance_mm;

        if (!p.is_npth)
        {
            if (p.copper_layers.empty())
            {
                if (p.is_tht)
                {
                    for (int li = 0; li < num_layers; ++li)
                    {
                        wp.layer_indices.push_back(li);
                    }
                }
                else
                {
                    wp.layer_indices.push_back(0);
                }
            }
            else
            {
                for (const auto& cl : p.copper_layers)
                {
                    const auto it = layer_map.find(NormalizeLayerName(cl));
                    if (it != layer_map.end())
                    {
                        wp.layer_indices.push_back(it->second);
                    }
                }
                if (wp.layer_indices.empty())
                {
                    wp.layer_indices.push_back(0);
                }
            }
            for (const int li : wp.layer_indices)
            {
                if (li >= 0 && li < num_layers)
                {
                    wp.cu_layer_mask |= (1u << static_cast<unsigned>(routing_cu_idx[static_cast<std::size_t>(li)]));
                }
            }
            if (p.is_tht)
            {
                wp.cu_layer_mask = BuildLayerRangeMask(0, std::max(1, eff_stackup.copper_layer_count - 1));
            }
        }

        const std::size_t idx = world_pads.size();
        world_pads.push_back(wp);
        if (!p.is_npth && !IsIgnoredNetName(p.net_name))
        {
            net_pad_indices[p.net_name].push_back(idx);
        }
    }

    for (const auto& mh : outline.mounting_holes)
    {
        RouterPadWorld wp;
        wp.cx_mm = mh.x_mm;
        wp.cy_mm = mh.y_mm;
        wp.drill_r_mm = 0.5 * std::max(1.0, mh.drill_mm);
        wp.half_w_mm = wp.drill_r_mm;
        wp.half_h_mm = wp.drill_r_mm;
        wp.bbox = {mh.x_mm - wp.half_w_mm, mh.y_mm - wp.half_h_mm,
                   mh.x_mm + wp.half_w_mm, mh.y_mm + wp.half_h_mm};
        wp.is_npth = true;
        world_pads.push_back(wp);
    }

    std::vector<RouterTrackObst> base_tracks;
    base_tracks.reserve(existing_tracks.size());
    for (const auto& t : existing_tracks)
    {
        const auto it = layer_map.find(NormalizeLayerName(t.layer));
        if (it == layer_map.end())
        {
            continue;
        }
        RouterTrackObst rt;
        rt.x1_mm = t.x1_mm;
        rt.y1_mm = t.y1_mm;
        rt.x2_mm = t.x2_mm;
        rt.y2_mm = t.y2_mm;
        rt.half_w_mm = 0.5 * std::max(0.1, t.width_mm);
        rt.layer_idx = it->second;
        rt.net_name = t.net_name;
        rt.net_clr_mm = ResolveNetRule(t.net_name, options).clearance_mm;
        base_tracks.push_back(rt);
    }

    std::vector<RouterViaObst> base_vias;
    base_vias.reserve(existing_vias.size());
    for (const auto& v : existing_vias)
    {
        RouterViaObst rv;
        rv.x_mm = v.x_mm;
        rv.y_mm = v.y_mm;
        const std::string vtLow = ToLowerAsciiLocal(v.via_type);
        rv.is_microvia = (vtLow == "microvia" || vtLow == "micro");
        rv.outer_r_mm = 0.5 * std::max(rv.is_microvia ? 0.15 : 0.25, v.diameter_mm);
        rv.drill_r_mm = 0.5 * std::max(rv.is_microvia ? 0.075 : 0.12, v.drill_mm);
        rv.net_name = v.net_name;
        rv.net_clr_mm = ResolveNetRule(v.net_name, options).clearance_mm;
        int tcu = 0;
        int bcu = std::max(1, eff_stackup.copper_layer_count - 1);
        if (!v.top_layer.empty() && !v.bot_layer.empty() && vtLow != "through")
        {
            tcu = lixteen::pcb::ResolveCopperLayerIndexByName(eff_stackup, NormalizeLayerName(v.top_layer));
            bcu = lixteen::pcb::ResolveCopperLayerIndexByName(eff_stackup, NormalizeLayerName(v.bot_layer));
        }
        rv.cu_span_mask       = BuildLayerRangeMask(tcu, bcu);
        rv.routing_layer_mask = computeRoutingMaskForCuMask(rv.cu_span_mask);
        base_vias.push_back(rv);
    }

    // Filter target / skip nets
    std::unordered_set<std::string> target_set(options.target_nets.begin(), options.target_nets.end());
    std::unordered_set<std::string> skip_set(options.skip_nets.begin(), options.skip_nets.end());

    // Auto-detect differential pairs (e.g. USB_DP/USB_DM, ETH_TXP/TXN) if enabled
    std::vector<PcbDiffPairRoutingReq> eff_diff_pairs = options.diff_pairs;
    if (options.auto_detect_diff_pairs)
    {
        std::unordered_set<std::string> claimed_dp_nets;
        for (const auto& dp : eff_diff_pairs)
        {
            claimed_dp_nets.insert(ToLowerAsciiLocal(StripLeadingSlashLocal(dp.pos_net)));
            claimed_dp_nets.insert(ToLowerAsciiLocal(StripLeadingSlashLocal(dp.neg_net)));
        }
        std::map<std::string, std::pair<std::string, std::string>> stems;
        for (const auto& [net, pidxs] : net_pad_indices)
        {
            if (pidxs.size() < 2) continue;
            if (!target_set.empty() && target_set.count(net) == 0) continue;
            if (skip_set.count(net) > 0) continue;
            if (claimed_dp_nets.count(ToLowerAsciiLocal(StripLeadingSlashLocal(net))) > 0) continue;
            char pol = 0;
            const std::string stem = CanonicalDiffPairStemLocal(net, pol);
            if (stem.empty()) continue;
            if (pol == 'P' && stems[stem].first.empty()) stems[stem].first = net;
            else if (pol == 'N' && stems[stem].second.empty()) stems[stem].second = net;
        }
        for (const auto& [stem, pn] : stems)
        {
            (void)stem;
            if (!pn.first.empty() && !pn.second.empty())
            {
                eff_diff_pairs.push_back({pn.first, pn.second, 0.0, 0.0, 0.0});
            }
        }
    }

    // Track differential-pair member nets so Phase-2 fallback prioritizes them alongside critical nets
    std::unordered_set<std::string> diff_pair_member_nets;
    for (const auto& dp : eff_diff_pairs)
    {
        diff_pair_member_nets.insert(ToLowerAsciiLocal(StripLeadingSlashLocal(dp.pos_net)));
        diff_pair_member_nets.insert(ToLowerAsciiLocal(StripLeadingSlashLocal(dp.neg_net)));
    }

    // Track nets with explicit width rules so auto-impedance / power-trunk sizing never overrides explicit user widths
    std::unordered_set<std::string> explicit_width_nets;
    for (const auto& nr : options.net_rules)
    {
        if (nr.track_width_mm > 0.05)
        {
            explicit_width_nets.insert(ToLowerAsciiLocal(StripLeadingSlashLocal(nr.net_name)));
        }
    }

    int se_impedance_tuned = 0;

    // Lookup dedicated solid inner-plane zones (e.g. In1.Cu GND, In2.Cu +3V3) for 1-via plane stitching
    auto findPlaneZoneBoxes = [&](const std::string& netName) -> std::vector<PcbBox2DMm>
    {
        std::vector<PcbBox2DMm> boxes;
        if (options.plane_zone_boxes_by_net.empty())
        {
            return boxes;
        }
        const std::string targetNorm = ToLowerAsciiLocal(StripLeadingSlashLocal(netName));
        for (const auto& [zn, zlist] : options.plane_zone_boxes_by_net)
        {
            if (zn == netName || ToLowerAsciiLocal(StripLeadingSlashLocal(zn)) == targetNorm)
            {
                for (const auto& b : zlist)
                {
                    if ((b.max_x_mm - b.min_x_mm) > 2.5 && (b.max_y_mm - b.min_y_mm) > 2.5)
                    {
                        boxes.push_back({b.min_x_mm + 0.90, b.min_y_mm + 0.90, b.max_x_mm - 0.90, b.max_y_mm - 0.90});
                    }
                }
            }
        }
        return boxes;
    };

    struct NetJob
    {
        std::string              net_name;
        PcbNetRoutingRule        rule;
        std::vector<std::size_t> pad_indices;
        double                   hpwl_mm = 0.0;
        bool                     is_crystal = false;
    };
    std::vector<NetJob> jobs;
    for (const auto& [net, pidxs] : net_pad_indices)
    {
        if (pidxs.size() < 2)
        {
            continue;
        }
        if (!target_set.empty() && target_set.count(net) == 0)
        {
            continue;
        }
        if (skip_set.count(net) > 0)
        {
            continue;
        }
        double minx = std::numeric_limits<double>::infinity();
        double miny = std::numeric_limits<double>::infinity();
        double maxx = -std::numeric_limits<double>::infinity();
        double maxy = -std::numeric_limits<double>::infinity();
        for (const std::size_t pi : pidxs)
        {
            minx = std::min(minx, world_pads[pi].cx_mm);
            miny = std::min(miny, world_pads[pi].cy_mm);
            maxx = std::max(maxx, world_pads[pi].cx_mm);
            maxy = std::max(maxy, world_pads[pi].cy_mm);
        }
        NetJob job;
        job.net_name   = net;
        job.rule       = ResolveNetRule(net, options);
        job.pad_indices = pidxs;
        job.hpwl_mm    = (maxx - minx) + (maxy - miny);
        job.is_crystal = IsCrystalNetNameLocal(net, options.crystal_nets);

        const std::string normNetLow = ToLowerAsciiLocal(StripLeadingSlashLocal(net));
        const bool has_explicit_w = explicit_width_nets.count(normNetLow) > 0;
        const bool is_plane_zone_net = (options.allow_vias && num_layers > 1 && !findPlaneZoneBoxes(net).empty());
        if (job.rule.priority == 0)
        {
            if (is_plane_zone_net)
            {
                // Route inner solid-plane nets (GND / +3V3 on In1.Cu/In2.Cu) LAST via 1-via local stitching
                // so signal & non-plane power nets claim fine-pitch IC escape corridors cleanly first!
                job.rule.priority = 10;
            }
            else if (diff_pair_member_nets.count(normNetLow) > 0)
            {
                job.rule.priority = 210;
            }
            else if (IsCriticalTimingOrSwitchingNetLocal(net, options.crystal_nets))
            {
                job.rule.priority = 200;
            }
            else if (IsPowerTrunkNetLocal(net))
            {
                job.rule.priority = 100;
                if (!has_explicit_w && job.rule.track_width_mm <= 0.26)
                {
                    job.rule.track_width_mm = 0.45;
                }
            }
        }

        double se_target_ohms = 0.0;
        if (options.auto_impedance && !has_explicit_w && IsHighSpeedSingleEnded50OhmNetLocal(net, se_target_ohms))
        {
            int pref_l = 0;
            for (int l = 0; l < num_layers; ++l)
            {
                if (layer_has_adj_plane[static_cast<std::size_t>(l)])
                {
                    pref_l = l;
                    break;
                }
            }
            lixteen::pcb::ImpedanceSynthesisRequest sreq;
            sreq.copper_layer_index = lixteen::pcb::ResolveCopperLayerIndexByName(
                eff_stackup, layers[static_cast<std::size_t>(pref_l)]);
            sreq.model              = lixteen::pcb::ImpedanceModelKind::AutoByLayer;
            sreq.is_differential    = false;
            sreq.target_ohms        = se_target_ohms;
            sreq.min_width_mm       = 0.12;
            sreq.max_width_mm       = 0.55;
            const auto sres = lixteen::pcb::SynthesizeImpedanceGeometry(eff_stackup, sreq);
            if (sres.ok)
            {
                job.rule.track_width_mm = std::clamp(sres.width_mm, 0.12, 0.55);
                if (job.rule.priority < 180)
                {
                    job.rule.priority = 180;
                }
                ++se_impedance_tuned;
            }
        }

        jobs.push_back(std::move(job));
    }

    // Order nets: higher explicit priority first, then shorter HPWL / smaller pin count first
    std::sort(jobs.begin(), jobs.end(), [](const NetJob& a, const NetJob& b)
    {
        if (a.rule.priority != b.rule.priority)
        {
            return a.rule.priority > b.rule.priority;
        }
        if (std::abs(a.hpwl_mm - b.hpwl_mm) > 1.0)
        {
            return a.hpwl_mm < b.hpwl_mm;
        }
        return a.pad_indices.size() < b.pad_indices.size();
    });

    if (jobs.empty())
    {
        return result;
    }

    struct PassOutcome
    {
        std::vector<PcbRoutedTrackSeg>  tracks;
        std::vector<PcbRoutedVia>       vias;
        std::vector<PcbNetRouteSummary> summaries;
        int                             routed_count         = 0;
        double                          total_len_mm         = 0.0;
        int                             corners_mitered      = 0;
        int                             acute_angles_beveled = 0;
        int                             dp_impedance_tuned   = 0;
        std::vector<std::string>        failed_nets;
    };

    std::map<std::int64_t, std::vector<std::uint8_t>> outline_mask_cache;
    auto get_outline_mask = [&](double edge_req) -> const std::vector<std::uint8_t>&
    {
        const std::int64_t key = static_cast<std::int64_t>(std::llround(edge_req * 10000.0));
        auto               it  = outline_mask_cache.find(key);
        if (it != outline_mask_cache.end())
        {
            return it->second;
        }
        std::vector<std::uint8_t> mask(static_cast<std::size_t>(layer_stride), 0);
        for (int iy = 0; iy < ny; ++iy)
        {
            const double py = ys[static_cast<std::size_t>(iy)];
            const std::size_t row = static_cast<std::size_t>(iy) * static_cast<std::size_t>(nx);
            for (int ix = 0; ix < nx; ++ix)
            {
                if (IsPointInsidePcbOutline(xs[static_cast<std::size_t>(ix)], py, outline, edge_req))
                {
                    mask[row + static_cast<std::size_t>(ix)] = 1;
                }
            }
        }
        return outline_mask_cache.emplace(key, std::move(mask)).first->second;
    };

    auto run_routing_pass = [&](const std::vector<NetJob>& ordered_jobs) -> PassOutcome
    {
        PassOutcome out;
        std::vector<RouterTrackObst> active_tracks = base_tracks;
        std::vector<RouterViaObst> active_vias = base_vias;

        RouterSpatialIndex spatial(bounds.min_x_mm, bounds.min_y_mm, bounds.max_x_mm, bounds.max_y_mm, 2.5);
        for (std::size_t pi = 0; pi < world_pads.size(); ++pi)
        {
            spatial.InsertPad(static_cast<int>(pi), world_pads[pi]);
        }
        for (std::size_t ti = 0; ti < active_tracks.size(); ++ti)
        {
            spatial.InsertTrack(static_cast<int>(ti), active_tracks[ti]);
        }
        for (std::size_t vi = 0; vi < active_vias.size(); ++vi)
        {
            spatial.InsertVia(static_cast<int>(vi), active_vias[vi]);
        }

        std::vector<std::uint8_t> track_ok(static_cast<std::size_t>(total_nodes), 0);
        std::vector<std::uint8_t> via_span_ok(static_cast<std::size_t>(num_spans * layer_stride), 0);
        std::vector<std::uint8_t> pad_halo_track(static_cast<std::size_t>(total_nodes), 0);
        std::vector<std::uint8_t> pad_halo_via(static_cast<std::size_t>(layer_stride), 0);
        std::vector<double> g_score(static_cast<std::size_t>(total_nodes), 0.0);
        std::vector<int> parent(static_cast<std::size_t>(total_nodes), -1);
        std::vector<int> parent_via_span(static_cast<std::size_t>(total_nodes), -1);
        std::vector<int> seen_gen(static_cast<std::size_t>(total_nodes), 0);
        std::vector<int> tree_mark(static_cast<std::size_t>(total_nodes), 0);
        int gen_counter = 1;
        int tree_counter = 1;

        auto block_rect_grid = [&](int l, double bminx, double bminy, double bmaxx, double bmaxy,
                                   const auto& dist_fn, double req, std::vector<std::uint8_t>& grid_arr, int stride_l)
        {
            const double r_sq = req * req;
            const int ix0 = std::max(0, static_cast<int>(std::floor((bminx - req - origin_x) / step)));
            const int ix1 = std::min(nx - 1, static_cast<int>(std::ceil((bmaxx + req - origin_x) / step)));
            const int iy0 = std::max(0, static_cast<int>(std::floor((bminy - req - origin_y) / step)));
            const int iy1 = std::min(ny - 1, static_cast<int>(std::ceil((bmaxy + req - origin_y) / step)));
            for (int iy = iy0; iy <= iy1; ++iy)
            {
                const double py = node_y(iy);
                for (int ix = ix0; ix <= ix1; ++ix)
                {
                    const double px = node_x(ix);
                    if (dist_fn(px, py) < r_sq)
                    {
                        grid_arr[static_cast<std::size_t>(l * stride_l + iy * nx + ix)] = 0;
                    }
                }
            }
        };

        auto mark_halo_grid = [&](int l, double bminx, double bminy, double bmaxx, double bmaxy,
                                  const auto& dist_fn, double req, std::vector<std::uint8_t>& grid_arr, int stride_l)
        {
            const double r_sq = req * req;
            const int ix0 = std::max(0, static_cast<int>(std::floor((bminx - req - origin_x) / step)));
            const int ix1 = std::min(nx - 1, static_cast<int>(std::ceil((bmaxx + req - origin_x) / step)));
            const int iy0 = std::max(0, static_cast<int>(std::floor((bminy - req - origin_y) / step)));
            const int iy1 = std::min(ny - 1, static_cast<int>(std::ceil((bmaxy + req - origin_y) / step)));
            for (int iy = iy0; iy <= iy1; ++iy)
            {
                const double py = node_y(iy);
                for (int ix = ix0; ix <= ix1; ++ix)
                {
                    const double px = node_x(ix);
                    if (dist_fn(px, py) < r_sq)
                    {
                        grid_arr[static_cast<std::size_t>(l * stride_l + iy * nx + ix)] = 1;
                    }
                }
            }
        };

        // -----------------------------------------------------------------
        // Phase 1: Coupled Differential Pair Routing (routed FIRST so no
        // power or single-ended trace can ever split a differential pair!)
        // -----------------------------------------------------------------
        std::unordered_set<std::string> coupled_routed_nets;
        std::unordered_map<std::string, const NetJob*> job_by_net;
        for (const auto& j : ordered_jobs)
        {
            job_by_net[j.net_name] = &j;
        }

        auto findJobByNet = [&](const std::string& rawName) -> const NetJob*
        {
            auto it = job_by_net.find(rawName);
            if (it != job_by_net.end()) return it->second;
            if (!rawName.empty() && rawName.front() != '/')
            {
                it = job_by_net.find("/" + rawName);
                if (it != job_by_net.end()) return it->second;
            }
            else if (rawName.size() > 1 && rawName.front() == '/')
            {
                it = job_by_net.find(rawName.substr(1));
                if (it != job_by_net.end()) return it->second;
            }
            return nullptr;
        };

        for (const auto& dpReq : eff_diff_pairs)
        {
            const NetJob* pJobPtr = findJobByNet(dpReq.pos_net);
            const NetJob* nJobPtr = findJobByNet(dpReq.neg_net);
            if (!pJobPtr || !nJobPtr || pJobPtr->net_name == nJobPtr->net_name)
            {
                continue;
            }
            const NetJob& posJob = *pJobPtr;
            const NetJob& negJob = *nJobPtr;
            const std::string& posNet = posJob.net_name;
            const std::string& negNet = negJob.net_name;
            if (coupled_routed_nets.count(posNet) > 0 || coupled_routed_nets.count(negNet) > 0)
            {
                continue;
            }

            // Cluster nearby same-net pads (e.g., USB-C A6/B6 on D+ and A7/B7 on D-) into endpoint groups
            auto buildClusters = [&](const std::vector<std::size_t>& pidxs) -> std::vector<std::vector<std::size_t>>
            {
                std::vector<std::vector<std::size_t>> clusters;
                std::vector<bool> used(pidxs.size(), false);
                for (std::size_t i = 0; i < pidxs.size(); ++i)
                {
                    if (used[i]) continue;
                    std::vector<std::size_t> grp;
                    std::vector<std::size_t> q = {i};
                    used[i] = true;
                    while (!q.empty())
                    {
                        const std::size_t cur = q.back();
                        q.pop_back();
                        grp.push_back(pidxs[cur]);
                        const auto& pc = world_pads[pidxs[cur]];
                        for (std::size_t j = 0; j < pidxs.size(); ++j)
                        {
                            if (used[j]) continue;
                            const auto& pj = world_pads[pidxs[j]];
                            if (std::hypot(pc.cx_mm - pj.cx_mm, pc.cy_mm - pj.cy_mm) <= 3.2)
                            {
                                used[j] = true;
                                q.push_back(j);
                            }
                        }
                    }
                    clusters.push_back(std::move(grp));
                }
                return clusters;
            };

            const auto posClusters = buildClusters(posJob.pad_indices);
            const auto negClusters = buildClusters(negJob.pad_indices);
            if (posClusters.size() != 2 || negClusters.size() != 2)
            {
                continue;
            }

            auto clusterCentroid = [&](const std::vector<std::size_t>& grp) -> PcbPoint2D
            {
                double sx = 0.0, sy = 0.0;
                for (const std::size_t pi : grp)
                {
                    sx += world_pads[pi].cx_mm;
                    sy += world_pads[pi].cy_mm;
                }
                return {sx / static_cast<double>(grp.size()), sy / static_cast<double>(grp.size())};
            };

            const PcbPoint2D pC0 = clusterCentroid(posClusters[0]);
            const PcbPoint2D pC1 = clusterCentroid(posClusters[1]);
            const PcbPoint2D nC0 = clusterCentroid(negClusters[0]);
            const PcbPoint2D nC1 = clusterCentroid(negClusters[1]);

            const double dDirect = std::hypot(pC0.x_mm - nC0.x_mm, pC0.y_mm - nC0.y_mm) +
                                   std::hypot(pC1.x_mm - nC1.x_mm, pC1.y_mm - nC1.y_mm);
            const double dSwap   = std::hypot(pC0.x_mm - nC1.x_mm, pC0.y_mm - nC1.y_mm) +
                                   std::hypot(pC1.x_mm - nC0.x_mm, pC1.y_mm - nC0.y_mm);

            const std::vector<std::size_t>& posEndA = posClusters[0];
            const std::vector<std::size_t>& negEndA = (dDirect <= dSwap) ? negClusters[0] : negClusters[1];
            const std::vector<std::size_t>& posEndB = posClusters[1];
            const std::vector<std::size_t>& negEndB = (dDirect <= dSwap) ? negClusters[1] : negClusters[0];
            const PcbPoint2D                cPosA   = pC0;
            const PcbPoint2D                cNegA   = (dDirect <= dSwap) ? nC0 : nC1;
            const PcbPoint2D                cPosB   = pC1;
            const PcbPoint2D                cNegB   = (dDirect <= dSwap) ? nC1 : nC0;

            const double dp_clr = std::max(0.12, std::min(posJob.rule.clearance_mm, negJob.rule.clearance_mm));

            // Determine target differential impedance (default 90 ohm for USB, 100 ohm otherwise)
            double dp_target_ohms = dpReq.target_ohms;
            if (dp_target_ohms <= 10.0)
            {
                bool   inf_diff = false;
                double inf_z    = 0.0;
                if (lixteen::pcb::TryInferImpedanceFromIdentifier(posNet, inf_diff, inf_z) && inf_diff && inf_z > 20.0)
                {
                    dp_target_ohms = inf_z;
                }
                else
                {
                    const std::string up = NetLeafUpperLocal(posNet);
                    dp_target_ohms = (up.find("USB") != std::string::npos || up.find("D+") != std::string::npos ||
                                      up.find("DP") != std::string::npos) ? 90.0 : 100.0;
                }
            }

            // Determine shared preferred copper layers (prioritize layers adjacent to solid reference planes!)
            std::vector<int> cand_layers;
            for (int l = 0; l < num_layers; ++l)
            {
                auto clusterOnLayer = [&](const std::vector<std::size_t>& grp) -> bool
                {
                    for (const std::size_t pi : grp)
                    {
                        const auto& li = world_pads[pi].layer_indices;
                        if (std::find(li.begin(), li.end(), l) == li.end()) return false;
                    }
                    return true;
                };
                if (clusterOnLayer(posEndA) && clusterOnLayer(negEndA) &&
                    clusterOnLayer(posEndB) && clusterOnLayer(negEndB))
                {
                    cand_layers.push_back(l);
                }
            }
            if (cand_layers.empty())
            {
                cand_layers.push_back(0);
            }
            std::stable_sort(cand_layers.begin(), cand_layers.end(), [&](int a, int b)
            {
                const bool pa = layer_has_adj_plane[static_cast<std::size_t>(a)];
                const bool pb = layer_has_adj_plane[static_cast<std::size_t>(b)];
                if (pa != pb) return pa;
                return a < b;
            });

            const PcbPoint2D midA{0.5 * (cPosA.x_mm + cNegA.x_mm), 0.5 * (cPosA.y_mm + cNegA.y_mm)};
            const PcbPoint2D midB{0.5 * (cPosB.x_mm + cNegB.x_mm), 0.5 * (cPosB.y_mm + cNegB.y_mm)};

            bool dpRoutedOk = false;
            std::vector<PcbRoutedTrackSeg> dpPosSegs;
            std::vector<PcbRoutedTrackSeg> dpNegSegs;
            double dpPosLen = 0.0;
            double dpNegLen = 0.0;

            for (const int dpLayer : cand_layers)
            {
                double dp_w = std::clamp(
                    dpReq.width_mm > 0.05 ? dpReq.width_mm : std::min(posJob.rule.track_width_mm, negJob.rule.track_width_mm),
                    0.12, 0.65);
                double dp_gap = std::clamp(
                    dpReq.gap_mm > 0.05 ? dpReq.gap_mm : std::max(0.15, std::min(posJob.rule.clearance_mm, negJob.rule.clearance_mm)),
                    0.12, 0.80);
                bool dp_stackup_tuned = false;
                double dp_achieved_z  = 0.0;

                if (options.auto_impedance && (dpReq.width_mm <= 0.05 || dpReq.gap_mm <= 0.05))
                {
                    lixteen::pcb::ImpedanceSynthesisRequest sreq;
                    sreq.copper_layer_index = lixteen::pcb::ResolveCopperLayerIndexByName(
                        eff_stackup, layers[static_cast<std::size_t>(dpLayer)]);
                    sreq.model            = lixteen::pcb::ImpedanceModelKind::AutoByLayer;
                    sreq.is_differential  = true;
                    sreq.target_ohms      = dp_target_ohms;
                    sreq.preferred_gap_mm = (dpReq.gap_mm > 0.05) ? dpReq.gap_mm : std::max(0.15, dp_clr);
                    sreq.min_width_mm     = 0.12;
                    sreq.max_width_mm     = 0.65;
                    const auto sres = lixteen::pcb::SynthesizeImpedanceGeometry(eff_stackup, sreq);
                    if (sres.ok)
                    {
                        if (dpReq.width_mm <= 0.05) dp_w = std::clamp(sres.width_mm, 0.12, 0.65);
                        if (dpReq.gap_mm <= 0.05)   dp_gap = std::clamp(std::max(sres.gap_mm, dp_clr), 0.12, 0.80);
                        dp_stackup_tuned = true;
                        dp_achieved_z    = sres.achieved_ohms;
                    }
                }

                const double dp_half_w  = 0.5 * dp_w;
                const double pair_pitch = dp_w + dp_gap;
                const double half_pitch = 0.5 * pair_pitch;
                const double env_half_w = 0.5 * (2.0 * dp_w + dp_gap);

                // Build coupled-envelope clearance mask on dpLayer (excluding posNet and negNet)
                const double env_edge_req = options.copper_edge_clearance_mm + env_half_w + 0.03;
                const auto&  base_dp_mask = get_outline_mask(env_edge_req);
                std::memcpy(track_ok.data() + static_cast<std::size_t>(dpLayer * layer_stride),
                            base_dp_mask.data(),
                            static_cast<std::size_t>(layer_stride));

                if (!options.crystal_keepouts.empty() && layer_blocks_crystal[static_cast<std::size_t>(dpLayer)])
                {
                    const double kb_req = env_half_w + dp_clr + 0.03;
                    for (const auto& kb : options.crystal_keepouts)
                    {
                        block_rect_grid(dpLayer, kb.min_x_mm, kb.min_y_mm, kb.max_x_mm, kb.max_y_mm,
                                        [&](double px, double py) { return DistPointToBoxSq(px, py, kb); },
                                        kb_req, track_ok, layer_stride);
                    }
                }
                for (const auto& pad : world_pads)
                {
                    if (pad.is_npth)
                    {
                        const double req_t = pad.drill_r_mm + env_half_w + std::max(options.hole_clearance_mm, dp_clr) + 0.03;
                        block_rect_grid(dpLayer, pad.cx_mm, pad.cy_mm, pad.cx_mm, pad.cy_mm,
                                        [&](double px, double py) { return DistSq(px, py, pad.cx_mm, pad.cy_mm); },
                                        req_t, track_ok, layer_stride);
                        continue;
                    }
                    if (pad.net_name == posNet || pad.net_name == negNet)
                    {
                        continue;
                    }
                    const double req_t = env_half_w + std::max(dp_clr, pad.net_clr_mm) + 0.03;
                    const bool pad_on_dp_layer = std::find(pad.layer_indices.begin(), pad.layer_indices.end(), dpLayer) != pad.layer_indices.end();
                    if (pad_on_dp_layer)
                    {
                        block_rect_grid(dpLayer, pad.bbox.min_x_mm, pad.bbox.min_y_mm, pad.bbox.max_x_mm, pad.bbox.max_y_mm,
                                        [&](double px, double py) { return DistPointToBoxSq(px, py, pad.bbox); },
                                        req_t, track_ok, layer_stride);
                    }
                    else if (pad.is_tht && pad.drill_r_mm > 0.0)
                    {
                        const double req_h = pad.drill_r_mm + env_half_w + std::max(options.hole_clearance_mm, dp_clr) + 0.03;
                        block_rect_grid(dpLayer, pad.cx_mm, pad.cy_mm, pad.cx_mm, pad.cy_mm,
                                        [&](double px, double py) { return DistSq(px, py, pad.cx_mm, pad.cy_mm); },
                                        req_h, track_ok, layer_stride);
                    }
                }
                for (const auto& tr : active_tracks)
                {
                    if (tr.net_name == posNet || tr.net_name == negNet || tr.layer_idx != dpLayer)
                    {
                        continue;
                    }
                    const double req_t = env_half_w + tr.half_w_mm + std::max(dp_clr, tr.net_clr_mm) + 0.03;
                    block_rect_grid(dpLayer, std::min(tr.x1_mm, tr.x2_mm), std::min(tr.y1_mm, tr.y2_mm),
                                    std::max(tr.x1_mm, tr.x2_mm), std::max(tr.y1_mm, tr.y2_mm),
                                    [&](double px, double py)
                                    { return DistPointToSegmentSq(px, py, tr.x1_mm, tr.y1_mm, tr.x2_mm, tr.y2_mm); },
                                    req_t, track_ok, layer_stride);
                }
                for (const auto& v : active_vias)
                {
                    if (v.net_name == posNet || v.net_name == negNet)
                    {
                        continue;
                    }
                    if (dpLayer >= 0 && dpLayer < 32 &&
                        ((v.routing_layer_mask & (1u << static_cast<unsigned>(dpLayer))) == 0u))
                    {
                        continue;
                    }
                    const double req_vt = env_half_w + v.outer_r_mm + std::max(dp_clr, v.net_clr_mm) + 0.03;
                    block_rect_grid(dpLayer, v.x_mm, v.y_mm, v.x_mm, v.y_mm,
                                    [&](double px, double py) { return DistSq(px, py, v.x_mm, v.y_mm); },
                                    req_vt, track_ok, layer_stride);
                }
                auto gatherCenterPortals = [&](const PcbPoint2D& mid,
                                               const PcbPoint2D& pPos,
                                               const PcbPoint2D& pNeg,
                                               const PcbPoint2D& otherMid) -> std::vector<int>
                {
                    const int cx = std::clamp(static_cast<int>(std::round((mid.x_mm - origin_x) / step)), 0, nx - 1);
                    const int cy = std::clamp(static_cast<int>(std::round((mid.y_mm - origin_y) / step)), 0, ny - 1);
                    const int rad = std::max(10, static_cast<int>(std::ceil(4.5 / step)));
                    const double pdx = pPos.x_mm - pNeg.x_mm;
                    const double pdy = pPos.y_mm - pNeg.y_mm;
                    const double plen = std::hypot(pdx, pdy);
                    const double tx = (plen > 1e-6) ? (pdx / plen) : 0.0;
                    const double ty = (plen > 1e-6) ? (pdy / plen) : 0.0;
                    struct PCand { int nid; double score; };
                    std::vector<PCand> cands;
                    for (int dy = -rad; dy <= rad; ++dy)
                    {
                        for (int dx = -rad; dx <= rad; ++dx)
                        {
                            const int gx = cx + dx;
                            const int gy = cy + dy;
                            if (gx < 0 || gx >= nx || gy < 0 || gy >= ny) continue;
                            const int nid = encode_node(dpLayer, gx, gy);
                            if (!track_ok[static_cast<std::size_t>(nid)]) continue;
                            const double px = node_x(gx);
                            const double py = node_y(gy);
                            const double dMid = std::hypot(px - mid.x_mm, py - mid.y_mm);
                            if (dMid < 0.7 || dMid > 5.0) continue;
                            const double lat = std::abs((px - mid.x_mm) * tx + (py - mid.y_mm) * ty);
                            const double dOther = std::hypot(px - otherMid.x_mm, py - otherMid.y_mm);
                            const double fwdDot = (px - mid.x_mm) * (otherMid.x_mm - mid.x_mm) +
                                                  (py - mid.y_mm) * (otherMid.y_mm - mid.y_mm);
                            cands.push_back({nid, dMid + 2.8 * lat + 0.12 * dOther + (fwdDot < 0.0 ? 1.2 : 0.0)});
                        }
                    }
                    std::sort(cands.begin(), cands.end(), [](const PCand& a, const PCand& b) { return a.score < b.score; });
                    std::vector<int> res;
                    for (std::size_t i = 0; i < std::min<std::size_t>(cands.size(), 24); ++i)
                    {
                        res.push_back(cands[i].nid);
                    }
                    return res;
                };

                const std::vector<int> startPortals = gatherCenterPortals(midA, cPosA, cNegA, midB);
                const std::vector<int> endPortals   = gatherCenterPortals(midB, cPosB, cNegB, midA);
                if (startPortals.empty() || endPortals.empty())
                {
                    continue;
                }

                // Mark end portals
                ++tree_counter;
                const int dpGoalMark = tree_counter;
                for (const int en : endPortals)
                {
                    tree_mark[static_cast<std::size_t>(en)] = dpGoalMark;
                }

                // A* on coupled centerline bitmap (single-layer, high straightness bias)
                ++gen_counter;
                const int dpGen = gen_counter;
                struct DpHeap { double f; double g; int node; bool operator>(const DpHeap& o) const { return f > o.f; } };
                std::priority_queue<DpHeap, std::vector<DpHeap>, std::greater<DpHeap>> pq;

                auto dpHeur = [&](double px, double py) -> double
                {
                    const double dx = std::abs(px - midB.x_mm);
                    const double dy = std::abs(py - midB.y_mm);
                    const double dg = std::min(dx, dy);
                    return (std::max(dx, dy) - dg) + dg * 1.41421356237;
                };

                for (const int sn : startPortals)
                {
                    const double sx = node_x(sn % nx);
                    const double sy = node_y((sn % layer_stride) / nx);
                    const double g0 = std::hypot(sx - midA.x_mm, sy - midA.y_mm);
                    seen_gen[static_cast<std::size_t>(sn)] = dpGen;
                    g_score[static_cast<std::size_t>(sn)] = g0;
                    parent[static_cast<std::size_t>(sn)] = -1;
                    pq.push({g0 + dpHeur(sx, sy), g0, sn});
                }

                static constexpr int kDx8[8] = {1, -1, 0, 0, 1, 1, -1, -1};
                static constexpr int kDy8[8] = {0, 0, 1, -1, 1, -1, 1, -1};
                const double diag_c = step * 1.41421356237;
                int goalNode = -1;

                while (!pq.empty())
                {
                    const DpHeap top = pq.top();
                    pq.pop();
                    const int u = top.node;
                    if (tree_mark[static_cast<std::size_t>(u)] == dpGoalMark)
                    {
                        goalNode = u;
                        break;
                    }
                    if (top.g > g_score[static_cast<std::size_t>(u)] + 1e-9)
                    {
                        continue;
                    }
                    const int rem = u % layer_stride;
                    const int iy = rem / nx;
                    const int ix = rem % nx;
                    for (int dir = 0; dir < 8; ++dir)
                    {
                        const int nix = ix + kDx8[dir];
                        const int niy = iy + kDy8[dir];
                        if (nix < 0 || nix >= nx || niy < 0 || niy >= ny) continue;
                        const int v = encode_node(dpLayer, nix, niy);
                        if (!track_ok[static_cast<std::size_t>(v)]) continue;
                        if (dir >= 4)
                        {
                            const int c1 = encode_node(dpLayer, nix, iy);
                            const int c2 = encode_node(dpLayer, ix, niy);
                            if (!track_ok[static_cast<std::size_t>(c1)] || !track_ok[static_cast<std::size_t>(c2)])
                                continue;
                        }
                        double sc = (dir < 4) ? step : diag_c;
                        if (parent[static_cast<std::size_t>(u)] >= 0)
                        {
                            const int pu = parent[static_cast<std::size_t>(u)];
                            const int prem = pu % layer_stride;
                            const int pdx = ix - (prem % nx);
                            const int pdy = iy - (prem / nx);
                            if (pdx != kDx8[dir] || pdy != kDy8[dir])
                            {
                                // Discourage sharp 90°/135° turns on differential pairs, prefer gentle 45° bends
                                const int dotDir = pdx * kDx8[dir] + pdy * kDy8[dir];
                                if (dotDir < 0) continue;  // Never make acute >90° hairpin turns in a diff pair
                                sc += (dotDir == 0) ? (0.45 * step) : (0.20 * step);
                            }
                        }
                        const double ng = top.g + sc;
                        if (seen_gen[static_cast<std::size_t>(v)] != dpGen || ng < g_score[static_cast<std::size_t>(v)] - 1e-9)
                        {
                            seen_gen[static_cast<std::size_t>(v)] = dpGen;
                            g_score[static_cast<std::size_t>(v)] = ng;
                            parent[static_cast<std::size_t>(v)] = u;
                            pq.push({ng + dpHeur(node_x(nix), node_y(niy)), ng, v});
                        }
                    }
                }

                if (goalNode < 0)
                {
                    continue;
                }

                // Reconstruct and simplify collinear vertices of centerline
                std::vector<int> rawPath;
                for (int cur = goalNode; cur >= 0; cur = parent[static_cast<std::size_t>(cur)])
                {
                    rawPath.push_back(cur);
                }
                std::reverse(rawPath.begin(), rawPath.end());

                std::vector<PcbPoint2D> centerVerts;
                for (std::size_t i = 0; i < rawPath.size(); ++i)
                {
                    const int rem = rawPath[i] % layer_stride;
                    const PcbPoint2D pt{node_x(rem % nx), node_y(rem / nx)};
                    if (centerVerts.size() >= 2)
                    {
                        const auto& a = centerVerts[centerVerts.size() - 2];
                        const auto& b = centerVerts[centerVerts.size() - 1];
                        const double cross = (b.x_mm - a.x_mm) * (pt.y_mm - b.y_mm) -
                                             (b.y_mm - a.y_mm) * (pt.x_mm - b.x_mm);
                        if (std::abs(cross) < 1e-6)
                        {
                            centerVerts.back() = pt;
                            continue;
                        }
                    }
                    centerVerts.push_back(pt);
                }
                if (centerVerts.size() < 2)
                {
                    continue;
                }

                // Evaluate both parallel offset signs (+1 and -1) and pick the non-crossing polarity
                const std::string& dpLayerStr = layers[static_cast<std::size_t>(dpLayer)];
                auto tryPolarity = [&](double sign,
                                       std::vector<PcbRoutedTrackSeg>& outPos,
                                       std::vector<PcbRoutedTrackSeg>& outNeg) -> bool
                {
                    outPos.clear();
                    outNeg.clear();
                    const std::size_t m = centerVerts.size();
                    std::vector<PcbPoint2D> norms(m - 1);
                    for (std::size_t i = 0; i + 1 < m; ++i)
                    {
                        const double dx = centerVerts[i + 1].x_mm - centerVerts[i].x_mm;
                        const double dy = centerVerts[i + 1].y_mm - centerVerts[i].y_mm;
                        const double len = std::hypot(dx, dy);
                        if (len < 1e-6) return false;
                        norms[i] = {(-dy / len) * sign, (dx / len) * sign};
                    }

                    std::vector<PcbPoint2D> pVerts(m), nVerts(m);
                    pVerts[0] = {centerVerts[0].x_mm + half_pitch * norms[0].x_mm,
                                 centerVerts[0].y_mm + half_pitch * norms[0].y_mm};
                    nVerts[0] = {centerVerts[0].x_mm - half_pitch * norms[0].x_mm,
                                 centerVerts[0].y_mm - half_pitch * norms[0].y_mm};
                    for (std::size_t i = 1; i + 1 < m; ++i)
                    {
                        const double dot = norms[i - 1].x_mm * norms[i].x_mm + norms[i - 1].y_mm * norms[i].y_mm;
                        const double denom = std::max(0.5, 1.0 + dot);
                        const double mx = (norms[i - 1].x_mm + norms[i].x_mm) * (half_pitch / denom);
                        const double my = (norms[i - 1].y_mm + norms[i].y_mm) * (half_pitch / denom);
                        pVerts[i] = {centerVerts[i].x_mm + mx, centerVerts[i].y_mm + my};
                        nVerts[i] = {centerVerts[i].x_mm - mx, centerVerts[i].y_mm - my};
                    }
                    pVerts[m - 1] = {centerVerts[m - 1].x_mm + half_pitch * norms[m - 2].x_mm,
                                     centerVerts[m - 1].y_mm + half_pitch * norms[m - 2].y_mm};
                    nVerts[m - 1] = {centerVerts[m - 1].x_mm - half_pitch * norms[m - 2].x_mm,
                                     centerVerts[m - 1].y_mm - half_pitch * norms[m - 2].y_mm};

                    // Add coupled trunk segments
                    for (std::size_t i = 0; i + 1 < m; ++i)
                    {
                        if (std::hypot(pVerts[i + 1].x_mm - pVerts[i].x_mm, pVerts[i + 1].y_mm - pVerts[i].y_mm) >= 1e-4)
                            outPos.push_back({pVerts[i].x_mm, pVerts[i].y_mm, pVerts[i + 1].x_mm, pVerts[i + 1].y_mm, dp_w, dpLayerStr, posNet});
                        if (std::hypot(nVerts[i + 1].x_mm - nVerts[i].x_mm, nVerts[i + 1].y_mm - nVerts[i].y_mm) >= 1e-4)
                            outNeg.push_back({nVerts[i].x_mm, nVerts[i].y_mm, nVerts[i + 1].x_mm, nVerts[i + 1].y_mm, dp_w, dpLayerStr, negNet});
                    }

                    // Helper: connect a pad cluster (1 or 2 closely spaced same-net pads) to its portal tip
                    auto connectClusterToTip = [&](const std::vector<std::size_t>& grp,
                                                   const PcbPoint2D& tip,
                                                   const std::string& netName,
                                                   std::vector<PcbRoutedTrackSeg>& dest) -> bool
                    {
                        // Pick primary pad closest to tip
                        std::size_t bestIdx = grp.front();
                        double bestD = std::numeric_limits<double>::infinity();
                        for (const std::size_t pi : grp)
                        {
                            const double d = std::hypot(world_pads[pi].cx_mm - tip.x_mm, world_pads[pi].cy_mm - tip.y_mm);
                            if (d < bestD) { bestD = d; bestIdx = pi; }
                        }
                        auto addFanout = [&](double x1, double y1, double x2, double y2) -> bool
                        {
                            if (std::hypot(x2 - x1, y2 - y1) < 1e-4) return true;
                            const std::array<double, 3> candWidths = {
                                dp_w,
                                std::min(dp_w, 0.16),
                                std::min(dp_w, 0.13),
                            };
                            for (std::size_t wi = 0; wi < candWidths.size(); ++wi)
                            {
                                const double fw = candWidths[wi];
                                if (wi > 0 && std::abs(fw - candWidths[wi - 1]) < 1e-4) continue;
                                const double fhw = 0.5 * fw;
                                if (SegmentClearsObstacles(x1, y1, x2, y2, dpLayer, netName, fhw, dp_clr,
                                                           outline, options, world_pads, active_tracks, active_vias, spatial))
                                {
                                    dest.push_back({x1, y1, x2, y2, fw, dpLayerStr, netName});
                                    return true;
                                }
                                // Try 2-segment Manhattan L fanout (horizontal-first or vertical-first)
                                if (SegmentClearsObstacles(x1, y1, x2, y1, dpLayer, netName, fhw, dp_clr,
                                                           outline, options, world_pads, active_tracks, active_vias, spatial) &&
                                    SegmentClearsObstacles(x2, y1, x2, y2, dpLayer, netName, fhw, dp_clr,
                                                           outline, options, world_pads, active_tracks, active_vias, spatial))
                                {
                                    dest.push_back({x1, y1, x2, y1, fw, dpLayerStr, netName});
                                    dest.push_back({x2, y1, x2, y2, fw, dpLayerStr, netName});
                                    return true;
                                }
                                if (SegmentClearsObstacles(x1, y1, x1, y2, dpLayer, netName, fhw, dp_clr,
                                                           outline, options, world_pads, active_tracks, active_vias, spatial) &&
                                    SegmentClearsObstacles(x1, y2, x2, y2, dpLayer, netName, fhw, dp_clr,
                                                           outline, options, world_pads, active_tracks, active_vias, spatial))
                                {
                                    dest.push_back({x1, y1, x1, y2, fw, dpLayerStr, netName});
                                    dest.push_back({x1, y2, x2, y2, fw, dpLayerStr, netName});
                                    return true;
                                }
                            }
                            return false;
                        };
                        const auto& p0 = world_pads[bestIdx];
                        if (!addFanout(p0.cx_mm, p0.cy_mm, tip.x_mm, tip.y_mm))
                        {
                            return false;
                        }
                        for (const std::size_t pi : grp)
                        {
                            if (pi == bestIdx) continue;
                            const auto& ps = world_pads[pi];
                            if (!addFanout(ps.cx_mm, ps.cy_mm, p0.cx_mm, p0.cy_mm) &&
                                !addFanout(ps.cx_mm, ps.cy_mm, tip.x_mm, tip.y_mm))
                            {
                                return false;
                            }
                        }
                        return true;
                    };

                    if (!connectClusterToTip(posEndA, pVerts[0], posNet, outPos) ||
                        !connectClusterToTip(negEndA, nVerts[0], negNet, outNeg) ||
                        !connectClusterToTip(posEndB, pVerts[m - 1], posNet, outPos) ||
                        !connectClusterToTip(negEndB, nVerts[m - 1], negNet, outNeg))
                    {
                        return false;
                    }

                    // Strict DRC verification: every pos & neg segment clears existing board obstacles,
                    // AND pos vs neg segments maintain >= min(dp_gap, dp_clr) separation everywhere!
                    for (const auto& s : outPos)
                    {
                        const double shw = 0.5 * s.width_mm;
                        if (!SegmentClearsObstacles(s.x1_mm, s.y1_mm, s.x2_mm, s.y2_mm, dpLayer, posNet,
                                                    shw, dp_clr, outline, options, world_pads, active_tracks, active_vias, spatial))
                            return false;
                        if (!options.crystal_keepouts.empty() && layer_blocks_crystal[static_cast<std::size_t>(dpLayer)] &&
                            SegmentCrossesAnyBoxLocal(s.x1_mm, s.y1_mm, s.x2_mm, s.y2_mm, options.crystal_keepouts, shw + dp_clr + 0.025))
                            return false;
                    }
                    for (const auto& s : outNeg)
                    {
                        const double shw = 0.5 * s.width_mm;
                        if (!SegmentClearsObstacles(s.x1_mm, s.y1_mm, s.x2_mm, s.y2_mm, dpLayer, negNet,
                                                    shw, dp_clr, outline, options, world_pads, active_tracks, active_vias, spatial))
                            return false;
                        if (!options.crystal_keepouts.empty() && layer_blocks_crystal[static_cast<std::size_t>(dpLayer)] &&
                            SegmentCrossesAnyBoxLocal(s.x1_mm, s.y1_mm, s.x2_mm, s.y2_mm, options.crystal_keepouts, shw + dp_clr + 0.025))
                            return false;
                    }
                    for (const auto& sp : outPos)
                    {
                        for (const auto& sn : outNeg)
                        {
                            const double reqPairCenterDist = 0.5 * (sp.width_mm + sn.width_mm) + std::min(dp_gap, dp_clr) - 0.015;
                            if (DistSegmentToSegmentSq(sp.x1_mm, sp.y1_mm, sp.x2_mm, sp.y2_mm,
                                                       sn.x1_mm, sn.y1_mm, sn.x2_mm, sn.y2_mm) <
                                reqPairCenterDist * reqPairCenterDist)
                            {
                                return false;
                            }
                        }
                    }
                    return true;
                };

                // Pick preferred sign based on natural pad orientation first
                const double s0dx = centerVerts[1].x_mm - centerVerts[0].x_mm;
                const double s0dy = centerVerts[1].y_mm - centerVerts[0].y_mm;
                const double s0len = std::max(1e-6, std::hypot(s0dx, s0dy));
                const double nx0 = -s0dy / s0len;
                const double ny0 = s0dx / s0len;
                const double prefSign = ((cPosA.x_mm - cNegA.x_mm) * nx0 + (cPosA.y_mm - cNegA.y_mm) * ny0 >= 0.0) ? 1.0 : -1.0;

                std::vector<PcbRoutedTrackSeg> candPos, candNeg;
                if (tryPolarity(prefSign, candPos, candNeg) || tryPolarity(-prefSign, candPos, candNeg))
                {
                    dpPosSegs = std::move(candPos);
                    dpNegSegs = std::move(candNeg);
                    dpPosLen = 0.0;
                    for (const auto& s : dpPosSegs) dpPosLen += std::hypot(s.x2_mm - s.x1_mm, s.y2_mm - s.y1_mm);
                    dpNegLen = 0.0;
                    for (const auto& s : dpNegSegs) dpNegLen += std::hypot(s.x2_mm - s.x1_mm, s.y2_mm - s.y1_mm);

                    const std::size_t commitStart = active_tracks.size();
                    for (const auto& s : dpPosSegs)
                    {
                        active_tracks.push_back({s.x1_mm, s.y1_mm, s.x2_mm, s.y2_mm, dp_half_w, dpLayer, posNet, dp_clr});
                        out.tracks.push_back(s);
                    }
                    for (const auto& s : dpNegSegs)
                    {
                        active_tracks.push_back({s.x1_mm, s.y1_mm, s.x2_mm, s.y2_mm, dp_half_w, dpLayer, negNet, dp_clr});
                        out.tracks.push_back(s);
                    }
                    for (std::size_t ti = commitStart; ti < active_tracks.size(); ++ti)
                    {
                        spatial.InsertTrack(static_cast<int>(ti), active_tracks[ti]);
                    }

                    coupled_routed_nets.insert(posNet);
                    coupled_routed_nets.insert(negNet);
                    out.routed_count += 2;
                    out.total_len_mm += dpPosLen + dpNegLen;
                    if (dp_stackup_tuned)
                    {
                        out.dp_impedance_tuned += 2;
                    }

                    std::ostringstream noteOss;
                    noteOss.setf(std::ios::fixed);
                    noteOss.precision(2);
                    noteOss << "Coupled differential pair (" << dp_w << " mm / " << dp_gap << " mm gap, "
                            << dpLayerStr;
                    if (dp_stackup_tuned && dp_achieved_z > 1.0)
                    {
                        noteOss << ", Zdiff=" << dp_achieved_z << " ohm";
                    }
                    noteOss << ")";
                    const std::string dpNote = noteOss.str();

                    PcbNetRouteSummary sumP;
                    sumP.net_name    = posNet;
                    sumP.pad_count   = static_cast<int>(posJob.pad_indices.size());
                    sumP.routed      = true;
                    sumP.track_count = static_cast<int>(dpPosSegs.size());
                    sumP.via_count   = 0;
                    sumP.length_mm   = dpPosLen;
                    sumP.note        = dpNote;
                    out.summaries.push_back(std::move(sumP));

                    PcbNetRouteSummary sumN;
                    sumN.net_name    = negNet;
                    sumN.pad_count   = static_cast<int>(negJob.pad_indices.size());
                    sumN.routed      = true;
                    sumN.track_count = static_cast<int>(dpNegSegs.size());
                    sumN.via_count   = 0;
                    sumN.length_mm   = dpNegLen;
                    sumN.note        = dpNote;
                    out.summaries.push_back(std::move(sumN));

                    dpRoutedOk = true;
                    break;
                }
            }
            if (!dpRoutedOk)
            {
                result.warnings.push_back("Differential pair (" + dpReq.pos_net + " / " + dpReq.neg_net +
                                          ") could not complete coupled routing; falling back to single-ended routing.");
            }
        }

        for (const auto& job : ordered_jobs)
        {
            const std::string& net = job.net_name;
            if (coupled_routed_nets.count(net) > 0)
            {
                continue;
            }
            const double w = job.rule.track_width_mm;
            const double half_w = 0.5 * w;
            const double clr = job.rule.clearance_mm;
            const double via_d = job.rule.via_diameter_mm;
            const double via_r = 0.5 * via_d;
            const double via_drill_r = 0.5 * job.rule.via_drill_mm;

            auto spanDiaMm = [&](int si) -> double
            {
                const auto& sp = resolved_spans[static_cast<std::size_t>(si)];
                return sp.is_through ? via_d : sp.diameter_mm;
            };
            auto spanDrillMm = [&](int si) -> double
            {
                const auto& sp = resolved_spans[static_cast<std::size_t>(si)];
                return sp.is_through ? job.rule.via_drill_mm : sp.drill_mm;
            };

            // Populate bitmaps for this net from cached board-edge masks
            const double edge_track_req = options.copper_edge_clearance_mm + half_w + 0.025;
            const auto&  base_tr_mask   = get_outline_mask(edge_track_req);
            for (int l = 0; l < num_layers; ++l)
            {
                std::memcpy(track_ok.data() + static_cast<std::size_t>(l * layer_stride),
                            base_tr_mask.data(),
                            static_cast<std::size_t>(layer_stride));
            }
            if (options.allow_vias && num_layers > 1)
            {
                for (int si = 0; si < num_spans; ++si)
                {
                    const double edge_via_req = options.copper_edge_clearance_mm + 0.5 * spanDiaMm(si) + 0.03;
                    const auto&  base_v_mask  = get_outline_mask(edge_via_req);
                    std::memcpy(via_span_ok.data() + static_cast<std::size_t>(si * layer_stride),
                                base_v_mask.data(),
                                static_cast<std::size_t>(layer_stride));
                }
            }
            else
            {
                std::fill(via_span_ok.begin(), via_span_ok.end(), 0);
            }

            auto block_rect = [&](int l, double bminx, double bminy, double bmaxx, double bmaxy,
                                  const auto& dist_fn, double req, std::vector<std::uint8_t>& grid_arr, int stride_l)
            {
                const double r_sq = req * req;
                const int ix0 = std::max(0, static_cast<int>(std::floor((bminx - req - origin_x) / step)));
                const int ix1 = std::min(nx - 1, static_cast<int>(std::ceil((bmaxx + req - origin_x) / step)));
                const int iy0 = std::max(0, static_cast<int>(std::floor((bminy - req - origin_y) / step)));
                const int iy1 = std::min(ny - 1, static_cast<int>(std::ceil((bmaxy + req - origin_y) / step)));
                for (int iy = iy0; iy <= iy1; ++iy)
                {
                    const double py = node_y(iy);
                    for (int ix = ix0; ix <= ix1; ++ix)
                    {
                        const double px = node_x(ix);
                        if (dist_fn(px, py) < r_sq)
                        {
                            grid_arr[static_cast<std::size_t>(l * stride_l + iy * nx + ix)] = 0;
                        }
                    }
                }
            };

            // Block under-crystal keepout boxes for non-crystal signals on top/adjacent copper layers
            if (!job.is_crystal && !options.crystal_keepouts.empty())
            {
                const double kb_tr_req = half_w + clr + 0.025;
                for (const auto& kb : options.crystal_keepouts)
                {
                    for (int l = 0; l < num_layers; ++l)
                    {
                        if (layer_blocks_crystal[static_cast<std::size_t>(l)])
                        {
                            block_rect(l, kb.min_x_mm, kb.min_y_mm, kb.max_x_mm, kb.max_y_mm,
                                       [&](double px, double py) { return DistPointToBoxSq(px, py, kb); },
                                       kb_tr_req, track_ok, layer_stride);
                        }
                    }
                    if (options.allow_vias && num_layers > 1)
                    {
                        for (int si = 0; si < num_spans; ++si)
                        {
                            if (resolved_spans[static_cast<std::size_t>(si)].top_cu_idx <= 1)
                            {
                                const double kb_via_req = 0.5 * spanDiaMm(si) + clr + 0.03;
                                block_rect(si, kb.min_x_mm, kb.min_y_mm, kb.max_x_mm, kb.max_y_mm,
                                           [&](double px, double py) { return DistPointToBoxSq(px, py, kb); },
                                           kb_via_req, via_span_ok, layer_stride);
                            }
                        }
                    }
                }
            }

            // Mark pad obstacles & soft other-net SMD pad-escape halo
            std::fill(pad_halo_track.begin(), pad_halo_track.end(), 0);
            std::fill(pad_halo_via.begin(), pad_halo_via.end(), 0);
            for (const auto& pad : world_pads)
            {
                if (pad.is_npth)
                {
                    const double req_t = pad.drill_r_mm + half_w + std::max(options.hole_clearance_mm, clr) + 0.025;
                    for (int l = 0; l < num_layers; ++l)
                    {
                        block_rect(l, pad.cx_mm, pad.cy_mm, pad.cx_mm, pad.cy_mm,
                                   [&](double px, double py) { return DistSq(px, py, pad.cx_mm, pad.cy_mm); },
                                   req_t, track_ok, layer_stride);
                    }
                    if (options.allow_vias && num_layers > 1)
                    {
                        for (int si = 0; si < num_spans; ++si)
                        {
                            const double sr = 0.5 * spanDiaMm(si);
                            const double sd = 0.5 * spanDrillMm(si);
                            const double req_v = std::max(
                                pad.drill_r_mm + sd + options.hole_to_hole_mm,
                                pad.drill_r_mm + sr + std::max(options.hole_clearance_mm, clr)) + 0.03;
                            block_rect(si, pad.cx_mm, pad.cy_mm, pad.cx_mm, pad.cy_mm,
                                       [&](double px, double py) { return DistSq(px, py, pad.cx_mm, pad.cy_mm); },
                                       req_v, via_span_ok, layer_stride);
                        }
                    }
                    continue;
                }

                // THT pad holes block ALL holes including same-net vias from overlapping hole_to_hole!
                if (options.allow_vias && num_layers > 1 && pad.drill_r_mm > 0.0)
                {
                    for (int si = 0; si < num_spans; ++si)
                    {
                        const double sd = 0.5 * spanDrillMm(si);
                        const double req_hh = pad.drill_r_mm + sd + options.hole_to_hole_mm + 0.03;
                        block_rect(si, pad.cx_mm, pad.cy_mm, pad.cx_mm, pad.cy_mm,
                                   [&](double px, double py) { return DistSq(px, py, pad.cx_mm, pad.cy_mm); },
                                   req_hh, via_span_ok, layer_stride);
                    }
                }

                if (pad.net_name == net)
                {
                    continue;
                }

                const double req_t = half_w + std::max(clr, pad.net_clr_mm) + 0.025;
                for (const int pl : pad.layer_indices)
                {
                    if (pl >= 0 && pl < num_layers)
                    {
                        block_rect(pl, pad.bbox.min_x_mm, pad.bbox.min_y_mm, pad.bbox.max_x_mm, pad.bbox.max_y_mm,
                                   [&](double px, double py) { return DistPointToBoxSq(px, py, pad.bbox); },
                                   req_t, track_ok, layer_stride);
                        if (!pad.net_name.empty())
                        {
                            mark_halo_grid(pl, pad.bbox.min_x_mm, pad.bbox.min_y_mm, pad.bbox.max_x_mm, pad.bbox.max_y_mm,
                                           [&](double px, double py) { return DistPointToBoxSq(px, py, pad.bbox); },
                                           req_t + 1.65, pad_halo_track, layer_stride);
                        }
                    }
                }
                if (pad.is_tht && pad.drill_r_mm > 0.0)
                {
                    const double req_h = pad.drill_r_mm + half_w + std::max(options.hole_clearance_mm, clr) + 0.025;
                    for (int l = 0; l < num_layers; ++l)
                    {
                        if (std::find(pad.layer_indices.begin(), pad.layer_indices.end(), l) == pad.layer_indices.end())
                        {
                            block_rect(l, pad.cx_mm, pad.cy_mm, pad.cx_mm, pad.cy_mm,
                                       [&](double px, double py) { return DistSq(px, py, pad.cx_mm, pad.cy_mm); },
                                       req_h, track_ok, layer_stride);
                        }
                    }
                }
                if (options.allow_vias && num_layers > 1)
                {
                    for (int si = 0; si < num_spans; ++si)
                    {
                        const auto& sp = resolved_spans[static_cast<std::size_t>(si)];
                        if ((sp.cu_span_mask & pad.cu_layer_mask) == 0u && !pad.is_tht)
                        {
                            continue;  // Blind/buried/microvia does not pierce this SMD pad's layer!
                        }
                        const double sr = 0.5 * spanDiaMm(si);
                        const double sd = 0.5 * spanDrillMm(si);
                        const double req_v = std::max(sr + std::max(clr, pad.net_clr_mm),
                                                      sd + std::max(options.hole_clearance_mm, clr)) + 0.03;
                        block_rect(si, pad.bbox.min_x_mm, pad.bbox.min_y_mm, pad.bbox.max_x_mm, pad.bbox.max_y_mm,
                                   [&](double px, double py) { return DistPointToBoxSq(px, py, pad.bbox); },
                                   req_v, via_span_ok, layer_stride);
                    }
                    if (!pad.net_name.empty())
                    {
                        const double req_v0 = std::max(via_r + std::max(clr, pad.net_clr_mm),
                                                       via_drill_r + std::max(options.hole_clearance_mm, clr)) + 0.03;
                        mark_halo_grid(0, pad.bbox.min_x_mm, pad.bbox.min_y_mm, pad.bbox.max_x_mm, pad.bbox.max_y_mm,
                                       [&](double px, double py) { return DistPointToBoxSq(px, py, pad.bbox); },
                                       req_v0 + 1.45, pad_halo_via, layer_stride);
                    }
                }
            }

            // Mark track & via obstacles from other nets (and same-net via hole spacing)
            for (const auto& tr : active_tracks)
            {
                if (tr.net_name == net || tr.layer_idx < 0 || tr.layer_idx >= num_layers)
                {
                    continue;
                }
                const double req_t = half_w + tr.half_w_mm + std::max(clr, tr.net_clr_mm) + 0.025;
                block_rect(tr.layer_idx, std::min(tr.x1_mm, tr.x2_mm), std::min(tr.y1_mm, tr.y2_mm),
                           std::max(tr.x1_mm, tr.x2_mm), std::max(tr.y1_mm, tr.y2_mm),
                           [&](double px, double py)
                           { return DistPointToSegmentSq(px, py, tr.x1_mm, tr.y1_mm, tr.x2_mm, tr.y2_mm); },
                           req_t, track_ok, layer_stride);
                if (options.allow_vias && num_layers > 1)
                {
                    const std::uint32_t trBit = (tr.layer_idx < 32) ? (1u << static_cast<unsigned>(tr.layer_idx)) : 0u;
                    for (int si = 0; si < num_spans; ++si)
                    {
                        if ((resolved_spans[static_cast<std::size_t>(si)].routing_layer_mask & trBit) == 0u)
                        {
                            continue;
                        }
                        const double req_v = 0.5 * spanDiaMm(si) + tr.half_w_mm + std::max(clr, tr.net_clr_mm) + 0.03;
                        block_rect(si, std::min(tr.x1_mm, tr.x2_mm), std::min(tr.y1_mm, tr.y2_mm),
                                   std::max(tr.x1_mm, tr.x2_mm), std::max(tr.y1_mm, tr.y2_mm),
                                   [&](double px, double py)
                                   { return DistPointToSegmentSq(px, py, tr.x1_mm, tr.y1_mm, tr.x2_mm, tr.y2_mm); },
                                   req_v, via_span_ok, layer_stride);
                    }
                }
            }
            for (const auto& v : active_vias)
            {
                if (options.allow_vias && num_layers > 1)
                {
                    for (int si = 0; si < num_spans; ++si)
                    {
                        const auto& sp = resolved_spans[static_cast<std::size_t>(si)];
                        const bool spansOverlap = ((sp.cu_span_mask & v.cu_span_mask) != 0u);
                        const bool bothMech     = (!sp.is_microvia && !v.is_microvia);
                        if (bothMech || spansOverlap)
                        {
                            const double req_hh = 0.5 * spanDrillMm(si) + v.drill_r_mm + options.hole_to_hole_mm + 0.03;
                            block_rect(si, v.x_mm, v.y_mm, v.x_mm, v.y_mm,
                                       [&](double px, double py) { return DistSq(px, py, v.x_mm, v.y_mm); },
                                       req_hh, via_span_ok, layer_stride);
                        }
                        if (v.net_name != net && spansOverlap)
                        {
                            const double req_vv = 0.5 * spanDiaMm(si) + v.outer_r_mm + std::max(clr, v.net_clr_mm) + 0.03;
                            block_rect(si, v.x_mm, v.y_mm, v.x_mm, v.y_mm,
                                       [&](double px, double py) { return DistSq(px, py, v.x_mm, v.y_mm); },
                                       req_vv, via_span_ok, layer_stride);
                        }
                    }
                }
                if (v.net_name != net)
                {
                    const double req_vt = half_w + v.outer_r_mm + std::max(clr, v.net_clr_mm) + 0.025;
                    for (int l = 0; l < num_layers; ++l)
                    {
                        if (l < 32 && ((v.routing_layer_mask & (1u << static_cast<unsigned>(l))) == 0u))
                        {
                            continue;
                        }
                        block_rect(l, v.x_mm, v.y_mm, v.x_mm, v.y_mm,
                                   [&](double px, double py) { return DistSq(px, py, v.x_mm, v.y_mm); },
                                   req_vt, track_ok, layer_stride);
                    }
                }
            }

            // Build portal nodes for each pad of this net (verifying exact stub clearance,
            // with automatic fine-pitch pad-entry neckdown for wide power trunks!)
            struct PadPortal
            {
                int    grid_node     = -1;
                double stub_x_mm     = 0.0;
                double stub_y_mm     = 0.0;
                int    layer_idx     = 0;
                bool   has_elbow     = false;
                double elbow_x_mm    = 0.0;
                double elbow_y_mm    = 0.0;
                double stub_width_mm = 0.0;
            };
            std::vector<std::vector<PadPortal>> pad_portals(job.pad_indices.size());
            for (std::size_t pi = 0; pi < job.pad_indices.size(); ++pi)
            {
                const RouterPadWorld& pad = world_pads[job.pad_indices[pi]];
                const int cx_idx = std::clamp(static_cast<int>(std::round((pad.cx_mm - origin_x) / step)), 0, nx - 1);
                const int cy_idx = std::clamp(static_cast<int>(std::round((pad.cy_mm - origin_y) / step)), 0, ny - 1);

                struct Cand
                {
                    int    ix, iy, l;
                    double dist;
                };
                auto searchPortalsWithWidth = [&](int searchRad, double stubW)
                {
                    const double stubHalfW = 0.5 * stubW;
                    std::vector<Cand> cands;
                    for (const int pl : pad.layer_indices)
                    {
                        if (pl < 0 || pl >= num_layers)
                        {
                            continue;
                        }
                        for (int dy = -searchRad; dy <= searchRad; ++dy)
                        {
                            for (int dx = -searchRad; dx <= searchRad; ++dx)
                            {
                                const int gx = cx_idx + dx;
                                const int gy = cy_idx + dy;
                                if (gx < 0 || gx >= nx || gy < 0 || gy >= ny)
                                {
                                    continue;
                                }
                                const int nid = encode_node(pl, gx, gy);
                                if (track_ok[static_cast<std::size_t>(nid)])
                                {
                                    const double d = std::hypot(node_x(gx) - pad.cx_mm, node_y(gy) - pad.cy_mm);
                                    cands.push_back({gx, gy, pl, d});
                                }
                            }
                        }
                    }
                    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.dist < b.dist; });
                    for (const auto& c : cands)
                    {
                        const double gx = node_x(c.ix);
                        const double gy = node_y(c.iy);
                        auto stubClearsCrystal = [&](double sx1, double sy1, double sx2, double sy2) -> bool
                        {
                            if (job.is_crystal || options.crystal_keepouts.empty() ||
                                !layer_blocks_crystal[static_cast<std::size_t>(c.l)])
                            {
                                return true;
                            }
                            return !SegmentCrossesAnyBoxLocal(sx1, sy1, sx2, sy2, options.crystal_keepouts, stubHalfW + clr + 0.025);
                        };
                        // Try straight stub first
                        if (stubClearsCrystal(pad.cx_mm, pad.cy_mm, gx, gy) &&
                            SegmentClearsObstacles(pad.cx_mm, pad.cy_mm, gx, gy, c.l, net, stubHalfW, clr,
                                                   outline, options, world_pads, active_tracks, active_vias, spatial))
                        {
                            pad_portals[pi].push_back({encode_node(c.l, c.ix, c.iy), pad.cx_mm, pad.cy_mm, c.l, false, 0.0, 0.0, stubW});
                        }
                        else
                        {
                            // Try 2-segment Manhattan L escape (useful for fine-pitch IC pins)
                            const double ex1 = gx;
                            const double ey1 = pad.cy_mm;
                            const double ex2 = pad.cx_mm;
                            const double ey2 = gy;
                            if (stubClearsCrystal(pad.cx_mm, pad.cy_mm, ex1, ey1) &&
                                stubClearsCrystal(ex1, ey1, gx, gy) &&
                                SegmentClearsObstacles(pad.cx_mm, pad.cy_mm, ex1, ey1, c.l, net, stubHalfW, clr,
                                                       outline, options, world_pads, active_tracks, active_vias, spatial) &&
                                SegmentClearsObstacles(ex1, ey1, gx, gy, c.l, net, stubHalfW, clr,
                                                       outline, options, world_pads, active_tracks, active_vias, spatial))
                            {
                                pad_portals[pi].push_back({encode_node(c.l, c.ix, c.iy), pad.cx_mm, pad.cy_mm, c.l, true, ex1, ey1, stubW});
                            }
                            else if (stubClearsCrystal(pad.cx_mm, pad.cy_mm, ex2, ey2) &&
                                     stubClearsCrystal(ex2, ey2, gx, gy) &&
                                     SegmentClearsObstacles(pad.cx_mm, pad.cy_mm, ex2, ey2, c.l, net, stubHalfW, clr,
                                                            outline, options, world_pads, active_tracks, active_vias, spatial) &&
                                     SegmentClearsObstacles(ex2, ey2, gx, gy, c.l, net, stubHalfW, clr,
                                                            outline, options, world_pads, active_tracks, active_vias, spatial))
                            {
                                pad_portals[pi].push_back({encode_node(c.l, c.ix, c.iy), pad.cx_mm, pad.cy_mm, c.l, true, ex2, ey2, stubW});
                            }
                        }
                        if (pad_portals[pi].size() >= 6)
                        {
                            break;
                        }
                    }
                };

                // 1. Try full trunk width first
                searchPortalsWithWidth(4, w);

                // 2. Fine-pitch pad-entry neckdown: if wide power/signal trunk couldn't enter a
                //    narrow QFN/USB-C/TSSOP pad cleanly, escape the short pad-entry stub with
                //    neckdown width onto a full-width trunk portal right outside the pin row!
                if (pad_portals[pi].empty() && w > 0.125)
                {
                    const double padMinDim = std::min(pad.half_w_mm, pad.half_h_mm) * 2.0;
                    const double autoNeck  = std::clamp(padMinDim * 0.65, 0.125, 0.22);
                    const double neckW     = std::min(w, (options.neckdown_width_mm > 0.05)
                                                             ? std::clamp(options.neckdown_width_mm, 0.12, w)
                                                             : autoNeck);
                    searchPortalsWithWidth(std::max(6, static_cast<int>(std::ceil(2.2 / step))), neckW);
                    if (pad_portals[pi].empty() && neckW > 0.126)
                    {
                        searchPortalsWithWidth(std::max(8, static_cast<int>(std::ceil(3.0 / step))), 0.125);
                    }
                    if (pad_portals[pi].empty())
                    {
                        searchPortalsWithWidth(std::max(14, static_cast<int>(std::ceil(4.5 / step))), 0.125);
                    }
                }
            }

            // Connect pads sequentially using direct 1-via solid-plane stitching (for dedicated inner-plane nets)
            // + nearest-remaining greedy Steiner A* fallback
            const std::size_t k = job.pad_indices.size();
            std::vector<bool> pad_connected(k, false);
            bool net_ok = true;

            std::vector<PcbRoutedTrackSeg> net_tracks;
            std::vector<PcbRoutedVia> net_vias;
            double net_len = 0.0;
            int via_used = 0;

            const std::vector<PcbBox2DMm> plane_zboxes =
                (options.allow_vias && num_layers > 1) ? findPlaneZoneBoxes(net) : std::vector<PcbBox2DMm>{};

            if (!plane_zboxes.empty())
            {
                auto emitStitchSeg = [&](double x1, double y1, double x2, double y2, int lidx, double sw)
                {
                    const double slen = std::hypot(x2 - x1, y2 - y1);
                    if (slen < 1e-4) return;
                    net_tracks.push_back({x1, y1, x2, y2, sw, layers[static_cast<std::size_t>(lidx)], net});
                    active_tracks.push_back({x1, y1, x2, y2, 0.5 * sw, lidx, net, clr});
                    net_len += slen;
                };

                // 1. PTH pads inside the solid inner plane already pierce and stitch to it directly
                for (std::size_t pi = 0; pi < k; ++pi)
                {
                    const RouterPadWorld& pad = world_pads[job.pad_indices[pi]];
                    if (pad.is_tht && PointInsideAnyBoxLocal(pad.cx_mm, pad.cy_mm, plane_zboxes))
                    {
                        pad_connected[pi] = true;
                    }
                }

                // 2. Stitch each SMD pad directly to a nearby plane via (or share an adjacent same-net stitch via)
                const std::array<double, 3> stitchWidths = {
                    std::min(w, 0.25),
                    std::min(w, 0.16),
                    std::min(w, 0.125),
                };
                const int stitchRad = std::max(12, static_cast<int>(std::ceil(3.2 / step)));
                for (std::size_t pi = 0; pi < k; ++pi)
                {
                    if (pad_connected[pi]) continue;
                    const RouterPadWorld& pad = world_pads[job.pad_indices[pi]];

                    // 2a. Share an already-placed same-net stitch via within 2.4 mm if straight stub clears cleanly
                    bool stitched = false;
                    double bestShareD = 2.4;
                    double shareVx = 0.0, shareVy = 0.0, shareW = 0.0;
                    int    shareL  = -1;
                    for (const auto& nv : net_vias)
                    {
                        const double d = std::hypot(nv.x_mm - pad.cx_mm, nv.y_mm - pad.cy_mm);
                        if (d >= bestShareD) continue;
                        for (const int pl : pad.layer_indices)
                        {
                            if (pl < 0 || pl >= num_layers) continue;
                            for (const double sw : stitchWidths)
                            {
                                if (SegmentClearsObstacles(pad.cx_mm, pad.cy_mm, nv.x_mm, nv.y_mm, pl, net, 0.5 * sw, clr,
                                                           outline, options, world_pads, active_tracks, active_vias, spatial))
                                {
                                    bestShareD = d;
                                    shareVx = nv.x_mm;
                                    shareVy = nv.y_mm;
                                    shareW  = sw;
                                    shareL  = pl;
                                    stitched = true;
                                    break;
                                }
                            }
                            if (stitched && bestShareD == d) break;
                        }
                    }
                    if (stitched && shareL >= 0)
                    {
                        emitStitchSeg(pad.cx_mm, pad.cy_mm, shareVx, shareVy, shareL, shareW);
                        pad_connected[pi] = true;
                        continue;
                    }

                    // 2b. Drop a dedicated local stitch via (prefer stub-free blind/microvia if HDI span connects pad to plane!)
                    std::uint32_t targetPlaneMask = 0u;
                    {
                        const std::string nlNet = ToLowerAsciiLocal(StripLeadingSlashLocal(net));
                        for (const auto& [kn, zls] : options.plane_zone_layers_by_net)
                        {
                            if (kn == net || ToLowerAsciiLocal(StripLeadingSlashLocal(kn)) == nlNet)
                            {
                                for (const auto& zl : zls)
                                {
                                    const int pcu = lixteen::pcb::ResolveCopperLayerIndexByName(eff_stackup, NormalizeLayerName(zl));
                                    if (pcu >= 0 && pcu < 32)
                                        targetPlaneMask |= (1u << static_cast<unsigned>(pcu));
                                }
                            }
                        }
                    }
                    const int cx_idx = std::clamp(static_cast<int>(std::round((pad.cx_mm - origin_x) / step)), 0, nx - 1);
                    const int cy_idx = std::clamp(static_cast<int>(std::round((pad.cy_mm - origin_y) / step)), 0, ny - 1);
                    struct ViaCand
                    {
                        int    ix, iy;
                        int    span_idx;
                        int    halo;
                        double score;
                    };
                    std::vector<ViaCand> vcands;
                    for (int dy = -stitchRad; dy <= stitchRad; ++dy)
                    {
                        for (int dx = -stitchRad; dx <= stitchRad; ++dx)
                        {
                            const int gx = cx_idx + dx;
                            const int gy = cy_idx + dy;
                            if (gx < 0 || gx >= nx || gy < 0 || gy >= ny) continue;
                            const std::size_t ridx = static_cast<std::size_t>(gy * nx + gx);
                            const double vx = node_x(gx);
                            const double vy = node_y(gy);
                            if (!PointInsideAnyBoxLocal(vx, vy, plane_zboxes)) continue;
                            const double d = std::hypot(vx - pad.cx_mm, vy - pad.cy_mm);
                            if (d > 3.4) continue;

                            int bestSpan = -1;
                            double bestSpanCost = 1e9;
                            for (int si = 0; si < num_spans; ++si)
                            {
                                const auto& sp = resolved_spans[static_cast<std::size_t>(si)];
                                if ((sp.cu_span_mask & pad.cu_layer_mask) == 0u) continue;
                                if (targetPlaneMask != 0u && (sp.cu_span_mask & targetPlaneMask) == 0u) continue;
                                if (targetPlaneMask == 0u && !sp.is_through) continue;
                                if (!via_span_ok[static_cast<std::size_t>(si * layer_stride) + ridx]) continue;

                                bool holeOk = true;
                                const double sd = 0.5 * spanDrillMm(si);
                                for (const auto& av : active_vias)
                                {
                                    const bool spansOverlap = ((sp.cu_span_mask & av.cu_span_mask) != 0u);
                                    if ((!sp.is_microvia && !av.is_microvia) || spansOverlap)
                                    {
                                        const double reqHH = sd + av.drill_r_mm + options.hole_to_hole_mm + 0.04;
                                        if (DistSq(vx, vy, av.x_mm, av.y_mm) < reqHH * reqHH)
                                        {
                                            holeOk = false;
                                            break;
                                        }
                                    }
                                }
                                if (!holeOk) continue;
                                if (sp.cost_weight < bestSpanCost)
                                {
                                    bestSpanCost = sp.cost_weight;
                                    bestSpan = si;
                                }
                            }
                            if (bestSpan >= 0)
                            {
                                vcands.push_back({gx, gy, bestSpan, pad_halo_via[ridx] ? 1 : 0, d + 0.4 * bestSpanCost});
                            }
                        }
                    }
                    std::sort(vcands.begin(), vcands.end(), [](const ViaCand& a, const ViaCand& b)
                    {
                        if (a.halo != b.halo) return a.halo < b.halo;
                        return a.score < b.score;
                    });

                    for (const auto& vc : vcands)
                    {
                        const double vx = node_x(vc.ix);
                        const double vy = node_y(vc.iy);
                        const auto&  sp = resolved_spans[static_cast<std::size_t>(vc.span_idx)];
                        for (const int pl : pad.layer_indices)
                        {
                            if (pl < 0 || pl >= num_layers) continue;
                            if (pl < 32 && ((sp.routing_layer_mask & (1u << static_cast<unsigned>(pl))) == 0u)) continue;
                            for (const double sw : stitchWidths)
                            {
                                const double shw = 0.5 * sw;
                                if (SegmentClearsObstacles(pad.cx_mm, pad.cy_mm, vx, vy, pl, net, shw, clr,
                                                           outline, options, world_pads, active_tracks, active_vias, spatial))
                                {
                                    emitStitchSeg(pad.cx_mm, pad.cy_mm, vx, vy, pl, sw);
                                    stitched = true;
                                }
                                else if (SegmentClearsObstacles(pad.cx_mm, pad.cy_mm, vx, pad.cy_mm, pl, net, shw, clr,
                                                                outline, options, world_pads, active_tracks, active_vias, spatial) &&
                                         SegmentClearsObstacles(vx, pad.cy_mm, vx, vy, pl, net, shw, clr,
                                                                outline, options, world_pads, active_tracks, active_vias, spatial))
                                {
                                    emitStitchSeg(pad.cx_mm, pad.cy_mm, vx, pad.cy_mm, pl, sw);
                                    emitStitchSeg(vx, pad.cy_mm, vx, vy, pl, sw);
                                    stitched = true;
                                }
                                else if (SegmentClearsObstacles(pad.cx_mm, pad.cy_mm, pad.cx_mm, vy, pl, net, shw, clr,
                                                                outline, options, world_pads, active_tracks, active_vias, spatial) &&
                                         SegmentClearsObstacles(pad.cx_mm, vy, vx, vy, pl, net, shw, clr,
                                                                outline, options, world_pads, active_tracks, active_vias, spatial))
                                {
                                    emitStitchSeg(pad.cx_mm, pad.cy_mm, pad.cx_mm, vy, pl, sw);
                                    emitStitchSeg(pad.cx_mm, vy, vx, vy, pl, sw);
                                    stitched = true;
                                }
                                if (stitched)
                                {
                                    const double useVD = spanDiaMm(vc.span_idx);
                                    const double useVDr = spanDrillMm(vc.span_idx);
                                    net_vias.push_back({vx, vy, useVD, useVDr, sp.top_layer, sp.bot_layer, net, sp.via_type});
                                    active_vias.push_back({vx, vy, 0.5 * useVD, 0.5 * useVDr, net, clr,
                                                           sp.cu_span_mask, sp.routing_layer_mask, sp.is_microvia});
                                    ++via_used;
                                    for (int osi = 0; osi < num_spans; ++osi)
                                    {
                                        const auto& osp = resolved_spans[static_cast<std::size_t>(osi)];
                                        if ((!sp.is_microvia && !osp.is_microvia) || ((sp.cu_span_mask & osp.cu_span_mask) != 0u))
                                        {
                                            const double reqHH = 0.5 * spanDrillMm(osi) + 0.5 * useVDr + options.hole_to_hole_mm + 0.04;
                                            block_rect(osi, vx, vy, vx, vy,
                                                       [&](double px, double py) { return DistSq(px, py, vx, vy); },
                                                       reqHH, via_span_ok, layer_stride);
                                        }
                                    }
                                    pad_connected[pi] = true;
                                    break;
                                }
                            }
                            if (stitched) break;
                        }
                        if (stitched) break;
                    }
                }
            }

            for (std::size_t pi = 0; pi < k; ++pi)
            {
                if (!pad_connected[pi] && pad_portals[pi].empty())
                {
                    net_ok = false;
                    break;
                }
            }

            if (net_ok)
            {
                ++tree_counter;
                const int cur_tree = tree_counter;
                std::vector<int> tree_nodes;
                std::vector<PcbPoint2D> tree_pts;
                bool anySeeded = false;
                for (std::size_t pi = 0; pi < k; ++pi)
                {
                    if (!pad_connected[pi]) continue;
                    anySeeded = true;
                    for (const auto& pt : pad_portals[pi])
                    {
                        tree_mark[static_cast<std::size_t>(pt.grid_node)] = cur_tree;
                        tree_nodes.push_back(pt.grid_node);
                        tree_pts.push_back({node_x(pt.grid_node % nx), node_y((pt.grid_node % layer_stride) / nx)});
                    }
                    tree_pts.push_back({world_pads[job.pad_indices[pi]].cx_mm, world_pads[job.pad_indices[pi]].cy_mm});
                }
                for (const auto& nv : net_vias)
                {
                    const int vix = std::clamp(static_cast<int>(std::round((nv.x_mm - origin_x) / step)), 0, nx - 1);
                    const int viy = std::clamp(static_cast<int>(std::round((nv.y_mm - origin_y) / step)), 0, ny - 1);
                    for (int l = 0; l < num_layers; ++l)
                    {
                        const int nid = encode_node(l, vix, viy);
                        if (track_ok[static_cast<std::size_t>(nid)])
                        {
                            tree_mark[static_cast<std::size_t>(nid)] = cur_tree;
                            tree_nodes.push_back(nid);
                        }
                    }
                    tree_pts.push_back({nv.x_mm, nv.y_mm});
                }
                if (!anySeeded)
                {
                    pad_connected[0] = true;
                    for (const auto& pt : pad_portals[0])
                    {
                        tree_mark[static_cast<std::size_t>(pt.grid_node)] = cur_tree;
                        tree_nodes.push_back(pt.grid_node);
                        tree_pts.push_back({node_x(pt.grid_node % nx), node_y((pt.grid_node % layer_stride) / nx)});
                    }
                    const auto& pad0 = world_pads[job.pad_indices[0]];
                    tree_pts.push_back({pad0.cx_mm, pad0.cy_mm});
                }

                // Seed also existing tracks/vias on this net into tree_nodes
                for (const auto& t : active_tracks)
                {
                    if (t.net_name == net)
                    {
                        const int ix1 = std::clamp(static_cast<int>(std::round((t.x1_mm - origin_x) / step)), 0, nx - 1);
                        const int iy1 = std::clamp(static_cast<int>(std::round((t.y1_mm - origin_y) / step)), 0, ny - 1);
                        const int nid1 = encode_node(t.layer_idx, ix1, iy1);
                        if (track_ok[static_cast<std::size_t>(nid1)])
                        {
                            tree_mark[static_cast<std::size_t>(nid1)] = cur_tree;
                            tree_nodes.push_back(nid1);
                        }
                    }
                }

                std::size_t connected_cnt = anySeeded ? 2 : 1;
                while (std::find(pad_connected.begin(), pad_connected.end(), false) != pad_connected.end())
                {
                    // Pick unconnected pad closest to current connected tree
                    std::size_t best_pi = k;
                    double best_est = std::numeric_limits<double>::infinity();
                    for (std::size_t pi = 0; pi < k; ++pi)
                    {
                        if (pad_connected[pi])
                        {
                            continue;
                        }
                        const auto& pw = world_pads[job.pad_indices[pi]];
                        for (const auto& tp : tree_pts)
                        {
                            const double d = std::hypot(pw.cx_mm - tp.x_mm, pw.cy_mm - tp.y_mm);
                            if (d < best_est)
                            {
                                best_est = d;
                                best_pi = pi;
                            }
                        }
                    }
                    if (best_pi == k)
                    {
                        net_ok = false;
                        break;
                    }

                    // Run multi-source A* from all valid portals of best_pi to ANY node with tree_mark == cur_tree!
                    ++gen_counter;
                    const int cur_gen = gen_counter;

                    // Target bounding box for admissible heuristic
                    double tgt_minx = std::numeric_limits<double>::infinity();
                    double tgt_miny = std::numeric_limits<double>::infinity();
                    double tgt_maxx = -std::numeric_limits<double>::infinity();
                    double tgt_maxy = -std::numeric_limits<double>::infinity();
                    for (const auto& tp : tree_pts)
                    {
                        tgt_minx = std::min(tgt_minx, tp.x_mm);
                        tgt_miny = std::min(tgt_miny, tp.y_mm);
                        tgt_maxx = std::max(tgt_maxx, tp.x_mm);
                        tgt_maxy = std::max(tgt_maxy, tp.y_mm);
                    }
                    auto heur = [&](double px, double py) -> double
                    {
                        const double dx = (px < tgt_minx) ? (tgt_minx - px) : ((px > tgt_maxx) ? (px - tgt_maxx) : 0.0);
                        const double dy = (py < tgt_miny) ? (tgt_miny - py) : ((py > tgt_maxy) ? (py - tgt_maxy) : 0.0);
                        const double diag = std::min(dx, dy);
                        const double straight = std::max(dx, dy) - diag;
                        return straight + diag * 1.41421356237;
                    };

                    struct HeapItem
                    {
                        double f;
                        double g;
                        int    node;
                        bool operator>(const HeapItem& o) const { return f > o.f; }
                    };
                    std::priority_queue<HeapItem, std::vector<HeapItem>, std::greater<HeapItem>> pq;

                    for (std::size_t si = 0; si < pad_portals[best_pi].size(); ++si)
                    {
                        const int sn = pad_portals[best_pi][si].grid_node;
                        const double s_stub = std::hypot(
                            node_x(sn % nx) - pad_portals[best_pi][si].stub_x_mm,
                            node_y((sn % layer_stride) / nx) - pad_portals[best_pi][si].stub_y_mm);
                        if (seen_gen[static_cast<std::size_t>(sn)] != cur_gen || s_stub < g_score[static_cast<std::size_t>(sn)])
                        {
                            seen_gen[static_cast<std::size_t>(sn)] = cur_gen;
                            g_score[static_cast<std::size_t>(sn)] = s_stub;
                            parent[static_cast<std::size_t>(sn)] = -1;
                            const double f = s_stub + heur(node_x(sn % nx), node_y((sn % layer_stride) / nx));
                            pq.push({f, s_stub, sn});
                        }
                    }

                    int reached_goal = -1;
                    static constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
                    static constexpr int kDy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
                    const double diag_cost = step * 1.41421356237;
                    const double via_penalty = (job.rule.priority >= 150) ? 16.0
                                             : ((job.rule.priority >= 80) ? 10.0 : 8.0);
                    const bool high_speed_ref_bias = (job.rule.priority >= 150);

                    while (!pq.empty())
                    {
                        const HeapItem top = pq.top();
                        pq.pop();
                        const int u = top.node;
                        if (tree_mark[static_cast<std::size_t>(u)] == cur_tree)
                        {
                            reached_goal = u;
                            break;
                        }
                        const double cur_g = g_score[static_cast<std::size_t>(u)];
                        if (top.g > cur_g + 1e-9)
                        {
                            continue;
                        }
                        const int l = u / layer_stride;
                        const int rem = u % layer_stride;
                        const int iy = rem / nx;
                        const int ix = rem % nx;

                        // Alternating H/V layer preference across multi-layer signal stack + reference-plane affinity
                        const bool   prefer_horiz = ((l % 2) == 0);
                        const double l_cost_extra = (0.008 * static_cast<double>(l) +
                                                     (high_speed_ref_bias && !layer_has_adj_plane[static_cast<std::size_t>(l)] ? 0.12 : 0.0)) * step;

                        for (int dir = 0; dir < 8; ++dir)
                        {
                            const int nix = ix + kDx[dir];
                            const int niy = iy + kDy[dir];
                            if (nix < 0 || nix >= nx || niy < 0 || niy >= ny)
                            {
                                continue;
                            }
                            const int v = encode_node(l, nix, niy);
                            if (!track_ok[static_cast<std::size_t>(v)])
                            {
                                continue;
                            }
                            if (dir >= 4)
                            {
                                // Strict corner-cut clearance guard: both adjacent grid cells must be clear
                                const int c1 = encode_node(l, nix, iy);
                                const int c2 = encode_node(l, ix, niy);
                                if (!track_ok[static_cast<std::size_t>(c1)] ||
                                    !track_ok[static_cast<std::size_t>(c2)])
                                {
                                    continue;
                                }
                            }
                            double seg_cost = (dir < 4) ? step : diag_cost;
                            if (prefer_horiz && kDy[dir] != 0 && kDx[dir] == 0)
                            {
                                seg_cost += 0.02 * step;
                            }
                            else if (!prefer_horiz && kDx[dir] != 0 && kDy[dir] == 0)
                            {
                                seg_cost += 0.02 * step;
                            }
                            seg_cost += l_cost_extra;
                            if (pad_halo_track[static_cast<std::size_t>(v)])
                            {
                                seg_cost += 12.0 * step;
                            }

                            if (high_speed_ref_bias && !options.reference_plane_boxes.empty() &&
                                !PointInsideAnyBoxLocal(node_x(nix), node_y(niy), options.reference_plane_boxes))
                            {
                                seg_cost += 0.35 * step;
                            }

                            // Bend penalty + strict ban on acute (< 90 deg) hairpin turns
                            if (parent[static_cast<std::size_t>(u)] >= 0)
                            {
                                const int pu = parent[static_cast<std::size_t>(u)];
                                if (pu / layer_stride == l)
                                {
                                    const int prem = pu % layer_stride;
                                    const int pdy = iy - (prem / nx);
                                    const int pdx = ix - (prem % nx);
                                    if (pdx != kDx[dir] || pdy != kDy[dir])
                                    {
                                        const int dot_dir = pdx * kDx[dir] + pdy * kDy[dir];
                                        if (dot_dir < 0)
                                        {
                                            continue;
                                        }
                                        seg_cost += (dot_dir == 0) ? (0.22 * step) : (0.12 * step);
                                    }
                                }
                            }

                            const double ng = cur_g + seg_cost;
                            if (seen_gen[static_cast<std::size_t>(v)] != cur_gen ||
                                ng < g_score[static_cast<std::size_t>(v)] - 1e-9)
                            {
                                seen_gen[static_cast<std::size_t>(v)] = cur_gen;
                                g_score[static_cast<std::size_t>(v)] = ng;
                                parent[static_cast<std::size_t>(v)] = u;
                                pq.push({ng + heur(node_x(nix), node_y(niy)), ng, v});
                            }
                        }

                        // Via transition to other copper layers using best allowed HDI / through span
                        if (options.allow_vias && num_layers > 1)
                        {
                            const std::uint32_t fromBit = (l < 32) ? (1u << static_cast<unsigned>(l)) : 0u;
                            for (int nl = 0; nl < num_layers; ++nl)
                            {
                                if (nl == l)
                                {
                                    continue;
                                }
                                const int nv = encode_node(nl, ix, iy);
                                if (!track_ok[static_cast<std::size_t>(nv)])
                                {
                                    continue;
                                }
                                const std::uint32_t pairMask = fromBit | ((nl < 32) ? (1u << static_cast<unsigned>(nl)) : 0u);
                                int bestSpan = -1;
                                double bestSpanWeight = 1e9;
                                for (int si = 0; si < num_spans; ++si)
                                {
                                    const auto& sp = resolved_spans[static_cast<std::size_t>(si)];
                                    if ((sp.routing_layer_mask & pairMask) != pairMask) continue;
                                    if (!via_span_ok[static_cast<std::size_t>(si * layer_stride + rem)]) continue;
                                    if (sp.cost_weight < bestSpanWeight)
                                    {
                                        bestSpanWeight = sp.cost_weight;
                                        bestSpan = si;
                                    }
                                }
                                if (bestSpan < 0)
                                {
                                    continue;
                                }
                                const auto& chosenSp = resolved_spans[static_cast<std::size_t>(bestSpan)];
                                const bool applyHalo = pad_halo_via[static_cast<std::size_t>(rem)] &&
                                                       (chosenSp.top_cu_idx == 0 || chosenSp.bot_cu_idx == eff_stackup.copper_layer_count - 1);
                                const double eff_via_pen = via_penalty * bestSpanWeight + (applyHalo ? 140.0 : 0.0);
                                const double ng = cur_g + eff_via_pen;
                                if (seen_gen[static_cast<std::size_t>(nv)] != cur_gen ||
                                    ng < g_score[static_cast<std::size_t>(nv)] - 1e-9)
                                {
                                    seen_gen[static_cast<std::size_t>(nv)] = cur_gen;
                                    g_score[static_cast<std::size_t>(nv)] = ng;
                                    parent[static_cast<std::size_t>(nv)] = u;
                                    parent_via_span[static_cast<std::size_t>(nv)] = bestSpan;
                                    pq.push({ng + heur(node_x(ix), node_y(iy)), ng, nv});
                                }
                            }
                        }
                    }

                    if (reached_goal < 0)
                    {
                        net_ok = false;
                        break;
                    }

                    std::vector<int> initial_p0_portals;
                    if (connected_cnt == 1)
                    {
                        for (const auto& pp0 : pad_portals[0])
                        {
                            initial_p0_portals.push_back(pp0.grid_node);
                        }
                    }

                    // Reconstruct path from start portal -> reached_goal
                    std::vector<int> path;
                    int cur = reached_goal;
                    while (cur >= 0)
                    {
                        path.push_back(cur);
                        cur = parent[static_cast<std::size_t>(cur)];
                    }
                    std::reverse(path.begin(), path.end());
                    const PadPortal* used_start_ptr = &pad_portals[best_pi].front();
                    for (const auto& pp : pad_portals[best_pi])
                    {
                        if (pp.grid_node == path.front())
                        {
                            used_start_ptr = &pp;
                            break;
                        }
                    }
                    const PadPortal& used_start = *used_start_ptr;

                    // Remove any unused root portals from tree_mark so subsequent branches only join actual copper
                    if (connected_cnt == 1)
                    {
                        bool hit_p0_portal = false;
                        for (const int p0n : initial_p0_portals)
                        {
                            if (p0n == reached_goal)
                            {
                                hit_p0_portal = true;
                                break;
                            }
                        }
                        if (hit_p0_portal)
                        {
                            for (const int p0n : initial_p0_portals)
                            {
                                if (p0n != reached_goal)
                                {
                                    tree_mark[static_cast<std::size_t>(p0n)] = 0;
                                }
                            }
                        }
                    }

                    // Add pad escape stub(s) (honoring neckdown stub_width_mm while keeping trunk at full width w!)
                    const double start_gx = node_x(path.front() % nx);
                    const double start_gy = node_y((path.front() % layer_stride) / nx);
                    const std::string& start_layer_str = layers[static_cast<std::size_t>(used_start.layer_idx)];
                    auto emit_seg = [&](double x1, double y1, double x2, double y2, int l_idx, double seg_w = -1.0)
                    {
                        const double d = std::hypot(x2 - x1, y2 - y1);
                        if (d < 1e-4)
                        {
                            return;
                        }
                        const double use_w = (seg_w > 0.05) ? seg_w : w;
                        const std::string& l_str = layers[static_cast<std::size_t>(l_idx)];
                        net_tracks.push_back({x1, y1, x2, y2, use_w, l_str, net});
                        active_tracks.push_back({x1, y1, x2, y2, 0.5 * use_w, l_idx, net, clr});
                        net_len += d;
                    };

                    const double startStubW = (used_start.stub_width_mm > 0.05) ? used_start.stub_width_mm : w;
                    if (used_start.has_elbow)
                    {
                        emit_seg(used_start.stub_x_mm, used_start.stub_y_mm,
                                 used_start.elbow_x_mm, used_start.elbow_y_mm, used_start.layer_idx, startStubW);
                        emit_seg(used_start.elbow_x_mm, used_start.elbow_y_mm,
                                 start_gx, start_gy, used_start.layer_idx, startStubW);
                    }
                    else
                    {
                        emit_seg(used_start.stub_x_mm, used_start.stub_y_mm,
                                 start_gx, start_gy, used_start.layer_idx, startStubW);
                    }

                    // Merge collinear same-layer segments along grid path
                    std::size_t run_start = 0;
                    for (std::size_t i = 0; i < path.size(); ++i)
                    {
                        const int u = path[i];
                        const int ul = u / layer_stride;
                        const int urem = u % layer_stride;
                        const int uiy = urem / nx;
                        const int uix = urem % nx;
                        tree_mark[static_cast<std::size_t>(u)] = cur_tree;
                        tree_nodes.push_back(u);
                        tree_pts.push_back({node_x(uix), node_y(uiy)});

                        if (i + 1 >= path.size())
                        {
                            if (i > run_start)
                            {
                                const int a = path[run_start];
                                const int al = a / layer_stride;
                                const int arem = a % layer_stride;
                                emit_seg(node_x(arem % nx), node_y(arem / nx), node_x(uix), node_y(uiy), al);
                            }
                            break;
                        }

                        const int v = path[i + 1];
                        const int vl = v / layer_stride;
                        const int vrem = v % layer_stride;
                        const int viy = vrem / nx;
                        const int vix = vrem % nx;

                        if (vl != ul)
                        {
                            if (i > run_start)
                            {
                                const int a = path[run_start];
                                const int arem = a % layer_stride;
                                emit_seg(node_x(arem % nx), node_y(arem / nx), node_x(uix), node_y(uiy), ul);
                            }
                            const double vx = node_x(uix);
                            const double vy = node_y(uiy);
                            int useSpanIdx = parent_via_span[static_cast<std::size_t>(v)];
                            if (useSpanIdx < 0 || useSpanIdx >= num_spans)
                            {
                                useSpanIdx = 0;
                            }
                            const auto& sp = resolved_spans[static_cast<std::size_t>(useSpanIdx)];
                            const double useVD  = spanDiaMm(useSpanIdx);
                            const double useVDr = spanDrillMm(useSpanIdx);
                            net_vias.push_back({vx, vy, useVD, useVDr, sp.top_layer, sp.bot_layer, net, sp.via_type});
                            active_vias.push_back({vx, vy, 0.5 * useVD, 0.5 * useVDr, net, clr,
                                                   sp.cu_span_mask, sp.routing_layer_mask, sp.is_microvia});
                            ++via_used;
                            run_start = i + 1;
                            continue;
                        }

                        if (i > run_start)
                        {
                            const int prev = path[i - 1];
                            const int prem = prev % layer_stride;
                            const int dx1 = uix - (prem % nx);
                            const int dy1 = uiy - (prem / nx);
                            const int dx2 = vix - uix;
                            const int dy2 = viy - uiy;
                            if (dx1 != dx2 || dy1 != dy2)
                            {
                                const int a = path[run_start];
                                const int arem = a % layer_stride;
                                emit_seg(node_x(arem % nx), node_y(arem / nx), node_x(uix), node_y(uiy), ul);
                                run_start = i;
                            }
                        }
                    }

                    // If reached_goal was a portal of the 0th pad (the root pad), ensure stub to pad0 exists cleanly
                    if (reached_goal == pad_portals[0][0].grid_node ||
                        std::find_if(pad_portals[0].begin(), pad_portals[0].end(),
                                     [reached_goal](const PadPortal& p) { return p.grid_node == reached_goal; }) !=
                            pad_portals[0].end())
                    {
                        for (const auto& pp0 : pad_portals[0])
                        {
                            if (pp0.grid_node == reached_goal)
                            {
                                const double gx0 = node_x(pp0.grid_node % nx);
                                const double gy0 = node_y((pp0.grid_node % layer_stride) / nx);
                                const double p0StubW = (pp0.stub_width_mm > 0.05) ? pp0.stub_width_mm : w;
                                if (pp0.has_elbow)
                                {
                                    emit_seg(gx0, gy0, pp0.elbow_x_mm, pp0.elbow_y_mm, pp0.layer_idx, p0StubW);
                                    emit_seg(pp0.elbow_x_mm, pp0.elbow_y_mm, pp0.stub_x_mm, pp0.stub_y_mm, pp0.layer_idx, p0StubW);
                                }
                                else
                                {
                                    emit_seg(gx0, gy0, pp0.stub_x_mm, pp0.stub_y_mm, pp0.layer_idx, p0StubW);
                                }
                                break;
                            }
                        }
                    }

                    pad_connected[best_pi] = true;
                    ++connected_cnt;
                    tree_pts.push_back({world_pads[job.pad_indices[best_pi]].cx_mm,
                                        world_pads[job.pad_indices[best_pi]].cy_mm});
                    (void)start_layer_str;
                }
            }

            PcbNetRouteSummary sum;
            sum.net_name = net;
            sum.pad_count = static_cast<int>(k);
            sum.routed = net_ok;
            if (net_ok)
            {
                // Prune any zero-branch dead-end micro-stubs not anchored to a pad or via
                const std::size_t committed_track_start = active_tracks.size() - net_tracks.size();
                auto isAnchoredPt = [&](double px, double py, const std::string& layStr, std::size_t skipIdx) -> bool
                {
                    for (const std::size_t pi : job.pad_indices)
                    {
                        const auto& pd = world_pads[pi];
                        if (std::abs(px - pd.cx_mm) <= pd.half_w_mm + 0.05 &&
                            std::abs(py - pd.cy_mm) <= pd.half_h_mm + 0.05)
                            return true;
                    }
                    for (const auto& vi : net_vias)
                    {
                        if (std::hypot(px - vi.x_mm, py - vi.y_mm) <= 0.12) return true;
                    }
                    for (const auto& vi : base_vias)
                    {
                        if (vi.net_name == net && std::hypot(px - vi.x_mm, py - vi.y_mm) <= 0.12) return true;
                    }
                    for (const auto& bt : base_tracks)
                    {
                        if (bt.net_name == net && bt.layer_idx >= 0 && bt.layer_idx < num_layers &&
                            layers[static_cast<std::size_t>(bt.layer_idx)] == layStr &&
                            DistPointToSegmentSq(px, py, bt.x1_mm, bt.y1_mm, bt.x2_mm, bt.y2_mm) <= 0.04 * 0.04)
                            return true;
                    }
                    for (std::size_t oi = 0; oi < net_tracks.size(); ++oi)
                    {
                        if (oi == skipIdx || net_tracks[oi].layer != layStr) continue;
                        const auto& ot = net_tracks[oi];
                        if (DistPointToSegmentSq(px, py, ot.x1_mm, ot.y1_mm, ot.x2_mm, ot.y2_mm) <= 0.04 * 0.04)
                            return true;
                    }
                    return false;
                };
                bool pruned = true;
                while (pruned && !net_tracks.empty())
                {
                    pruned = false;
                    for (std::size_t ti = 0; ti < net_tracks.size(); ++ti)
                    {
                        const auto& seg = net_tracks[ti];
                        const bool a1 = isAnchoredPt(seg.x1_mm, seg.y1_mm, seg.layer, ti);
                        const bool a2 = isAnchoredPt(seg.x2_mm, seg.y2_mm, seg.layer, ti);
                        if (!a1 || !a2)
                        {
                            net_len -= std::hypot(seg.x2_mm - seg.x1_mm, seg.y2_mm - seg.y1_mm);
                            net_tracks.erase(net_tracks.begin() + static_cast<std::ptrdiff_t>(ti));
                            active_tracks.erase(active_tracks.begin() + static_cast<std::ptrdiff_t>(committed_track_start + ti));
                            pruned = true;
                            break;
                        }
                    }
                }

                if (options.cleanup_geometry && !net_tracks.empty())
                {
                    CleanupRoutedTracksGeometry(
                        net_tracks, net, clr, job.is_crystal, job.pad_indices, net_vias, base_vias,
                        world_pads, layers, layer_map, layer_blocks_crystal,
                        outline, options, active_tracks, active_vias, spatial,
                        out.corners_mitered, out.acute_angles_beveled);

                    // Sync active_tracks tail & recompute exact length after geometry cleanup
                    active_tracks.resize(committed_track_start);
                    net_len = 0.0;
                    for (const auto& s : net_tracks)
                    {
                        const auto lit = layer_map.find(s.layer);
                        const int li = (lit != layer_map.end()) ? lit->second : 0;
                        active_tracks.push_back({s.x1_mm, s.y1_mm, s.x2_mm, s.y2_mm, 0.5 * s.width_mm, li, net, clr});
                        net_len += std::hypot(s.x2_mm - s.x1_mm, s.y2_mm - s.y1_mm);
                    }
                }

                for (std::size_t ti = committed_track_start; ti < active_tracks.size(); ++ti)
                {
                    spatial.InsertTrack(static_cast<int>(ti), active_tracks[ti]);
                }
                const std::size_t committed_via_start = active_vias.size() - net_vias.size();
                for (std::size_t vi = committed_via_start; vi < active_vias.size(); ++vi)
                {
                    spatial.InsertVia(static_cast<int>(vi), active_vias[vi]);
                }

                sum.track_count = static_cast<int>(net_tracks.size());
                sum.via_count = via_used;
                sum.length_mm = net_len;
                out.tracks.insert(out.tracks.end(), net_tracks.begin(), net_tracks.end());
                out.vias.insert(out.vias.end(), net_vias.begin(), net_vias.end());
                ++out.routed_count;
                out.total_len_mm += net_len;
            }
            else
            {
                // Roll back partially emitted net tracks/vias from active_tracks/vias
                active_tracks.resize(active_tracks.size() - net_tracks.size());
                active_vias.resize(active_vias.size() - net_vias.size());
                sum.note = "No DRC-clean path found on current net order.";
                out.failed_nets.push_back(net);
            }
            out.summaries.push_back(std::move(sum));
        }

        return out;
    };

    PassOutcome best_outcome = run_routing_pass(jobs);
    if (!best_outcome.failed_nets.empty())
    {
        // Cumulative rip-up & promote retry (up to 4 passes): move failed nets ahead so
        // fine-pitch pads (QFN/USB-C) escape before outer-row traces seal their corridor.
        std::vector<std::string>        promoted_order;
        std::unordered_set<std::string> promoted_set;
        PassOutcome                     last_outcome = best_outcome;
        for (int retry_pass = 0; retry_pass < 4 && !best_outcome.failed_nets.empty(); ++retry_pass)
        {
            bool added_new = false;
            for (const auto& fn : last_outcome.failed_nets)
            {
                if (promoted_set.insert(fn).second)
                {
                    promoted_order.insert(promoted_order.begin(), fn);
                    added_new = true;
                }
            }
            if (!added_new && retry_pass > 0)
            {
                // Rotate failed nets to very front to break cyclic blocking order
                std::vector<std::string> next_order;
                std::unordered_set<std::string> seen_rot;
                for (const auto& fn : last_outcome.failed_nets)
                {
                    if (seen_rot.insert(fn).second) next_order.push_back(fn);
                }
                for (const auto& fn : promoted_order)
                {
                    if (seen_rot.insert(fn).second) next_order.push_back(fn);
                }
                promoted_order.swap(next_order);
            }

            std::unordered_map<std::string, int> promo_rank;
            for (std::size_t idx = 0; idx < promoted_order.size(); ++idx)
            {
                promo_rank[promoted_order[idx]] = static_cast<int>(idx);
            }
            std::vector<NetJob> retry_jobs = jobs;
            std::stable_sort(retry_jobs.begin(), retry_jobs.end(),
                             [&](const NetJob& a, const NetJob& b)
                             {
                                 const auto ia = promo_rank.find(a.net_name);
                                 const auto ib = promo_rank.find(b.net_name);
                                 const bool pa = (ia != promo_rank.end());
                                 const bool pb = (ib != promo_rank.end());
                                 if (pa != pb) return pa;
                                 if (pa && pb) return ia->second < ib->second;
                                 return false;
                             });

            last_outcome = run_routing_pass(retry_jobs);
            if (last_outcome.routed_count > best_outcome.routed_count ||
                (last_outcome.routed_count == best_outcome.routed_count &&
                 last_outcome.total_len_mm < best_outcome.total_len_mm))
            {
                best_outcome = last_outcome;
            }
        }
    }

    if (best_outcome.routed_count < static_cast<int>(jobs.size()) && options.grid_step_mm > 0.205)
    {
        PcbAutorouteOptions fine_opts = options;
        fine_opts.grid_step_mm        = 0.20;
        PcbAutorouteResult fine_res =
            AutoroutePcbNets(outline, pads_in, existing_tracks, existing_vias, fine_opts);
        if (fine_res.routed_nets > best_outcome.routed_count)
        {
            return fine_res;
        }
    }

    result.tracks               = std::move(best_outcome.tracks);
    result.vias                 = std::move(best_outcome.vias);
    result.net_summaries        = std::move(best_outcome.summaries);
    result.total_nets           = static_cast<int>(jobs.size());
    result.routed_nets          = best_outcome.routed_count;
    result.unrouted_nets        = result.total_nets - result.routed_nets;
    result.corners_mitered      = best_outcome.corners_mitered;
    result.acute_angles_beveled = best_outcome.acute_angles_beveled;
    result.impedance_nets_tuned = se_impedance_tuned + best_outcome.dp_impedance_tuned;
    if (result.unrouted_nets > 0)
    {
        result.warnings.push_back("Some nets could not be completely routed without DRC conflicts.");
    }
    return result;
}

}  // namespace lixteen::agent
