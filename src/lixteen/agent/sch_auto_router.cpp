#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace lixteen::agent
{
namespace
{

using lixteen::util::ToLowerAscii;

struct GridPt
{
    int x = 0;
    int y = 0;

    bool operator==(const GridPt& o) const = default;
    bool operator<(const GridPt& o) const
    {
        return (x != o.x) ? (x < o.x) : (y < o.y);
    }
};

struct GridEdge
{
    int x1 = 0;
    int y1 = 0;
    int x2 = 0;
    int y2 = 0;

    bool is_horiz() const { return y1 == y2; }
};

}  // namespace

std::vector<SchLayoutPlacementResult> ComputeSchematicBlockLayout(
    const std::vector<SchPlacedObstacleBox>& existing_obstacles,
    const std::vector<SchLayoutComponentRequest>& requests)
{
    std::vector<SchPlacedObstacleBox> placed = existing_obstacles;
    std::vector<SchLayoutPlacementResult> out;
    out.reserve(requests.size());

    auto zone_base_xy = [](std::string_view hint) -> std::pair<double, double>
    {
        const std::string low = ToLowerAscii(hint);
        if (low == "input") return {66.04, 86.36};
        if (low == "decoupling") return {96.52, 86.36};
        if (low == "power" || low == "core") return {127.00, 86.36};
        if (low == "indicator") return {157.48, 111.76};
        if (low == "output") return {198.12, 86.36};
        return {96.52, 86.36};
    };

    auto overlaps_any = [&](const SchPlacedObstacleBox& cand) -> bool
    {
        for (const auto& box : placed)
        {
            const bool sep_x = (cand.max_x_mm <= box.min_x_mm) || (cand.min_x_mm >= box.max_x_mm);
            const bool sep_y = (cand.max_y_mm <= box.min_y_mm) || (cand.min_y_mm >= box.max_y_mm);
            if (!sep_x && !sep_y)
            {
                return true;
            }
        }
        return false;
    };

    constexpr double kChannelMarginMm = 10.16;  // 400mil clear channel around symbols, labels, and badges

    for (const auto& req : requests)
    {
        const double half_w = std::max(5.08, req.span_w_mm * 0.5) + kChannelMarginMm;
        const double half_h = std::max(5.08, req.span_h_mm * 0.5) + kChannelMarginMm;

        double chosen_x = 0.0;
        double chosen_y = 0.0;

        if (req.has_explicit_pos)
        {
            chosen_x = SnapToGrid100MilMm(req.explicit_x_mm);
            chosen_y = SnapToGrid100MilMm(req.explicit_y_mm);
            SchPlacedObstacleBox cand{
                req.ref, chosen_x - half_w, chosen_y - half_h, chosen_x + half_w, chosen_y + half_h};
            if (overlaps_any(cand))
            {
                bool found = false;
                for (int dy_step = 0; dy_step < 12 && !found; ++dy_step)
                {
                    for (int dx_step = 0; dx_step < 8 && !found; ++dx_step)
                    {
                        const double tx = chosen_x + dx_step * 25.4;
                        const double ty = chosen_y + dy_step * 20.32;
                        SchPlacedObstacleBox tc{
                            req.ref, tx - half_w, ty - half_h, tx + half_w, ty + half_h};
                        if (!overlaps_any(tc))
                        {
                            chosen_x = tx;
                            chosen_y = ty;
                            found    = true;
                        }
                    }
                }
            }
        }
        else
        {
            const auto [bx, by] = zone_base_xy(req.zone_hint);
            bool found = false;
            for (int row = 0; row < 12 && !found; ++row)
            {
                for (int col = 0; col < 10 && !found; ++col)
                {
                    const double tx = SnapToGrid100MilMm(bx + static_cast<double>(col) * 43.18);
                    const double ty = SnapToGrid100MilMm(by + static_cast<double>(row) * 27.94);
                    if (tx > 259.08 || ty > 177.80)
                    {
                        continue;
                    }
                    SchPlacedObstacleBox tc{
                        req.ref, tx - half_w, ty - half_h, tx + half_w, ty + half_h};
                    if (!overlaps_any(tc))
                    {
                        chosen_x = tx;
                        chosen_y = ty;
                        found    = true;
                    }
                }
            }
            if (!found)
            {
                chosen_x = SnapToGrid100MilMm(bx);
                chosen_y = SnapToGrid100MilMm(by + static_cast<double>(placed.size()) * 20.32);
            }
        }

        placed.push_back({
            req.ref,
            chosen_x - half_w,
            chosen_y - half_h,
            chosen_x + half_w,
            chosen_y + half_h,
        });
        out.push_back({req.ref, chosen_x, chosen_y});
    }

    return out;
}

SchRouterOutput RouteSchematicManhattanConnections(
    const std::vector<SchPlacedObstacleBox>& body_obstacles,
    const std::vector<SchRouterPin>& sheet_pins,
    const std::vector<SchRouterWireSegment>& existing_wires,
    const std::vector<SchRouterConnectionReq>& requests)
{
    SchRouterOutput out;
    out.ok = true;

    // 1. Index pins by normalized "REF.PIN" and "REF.NAME"
    std::vector<GridPt> pin_grids(sheet_pins.size());
    std::map<std::string, std::size_t> pin_lookup;

    int min_gx = 30;
    int max_gx = 210;
    int min_gy = 25;
    int max_gy = 150;

    auto expand_bounds = [&](int gx, int gy)
    {
        min_gx = std::min(min_gx, gx - 14);
        max_gx = std::max(max_gx, gx + 14);
        min_gy = std::min(min_gy, gy - 14);
        max_gy = std::max(max_gy, gy + 14);
    };

    for (std::size_t i = 0; i < sheet_pins.size(); ++i)
    {
        const auto& p = sheet_pins[i];
        pin_grids[i]  = {MmToGrid50Mil(p.x_mm), MmToGrid50Mil(p.y_mm)};
        expand_bounds(pin_grids[i].x, pin_grids[i].y);

        const std::string ref_low = ToLowerAscii(p.ref);
        if (!p.pin_number.empty())
        {
            pin_lookup.try_emplace(ref_low + "." + ToLowerAscii(p.pin_number), i);
        }
        if (!p.pin_name.empty() && p.pin_name != "~")
        {
            pin_lookup.try_emplace(ref_low + "." + ToLowerAscii(p.pin_name), i);
        }
    }

    for (const auto& b : body_obstacles)
    {
        expand_bounds(MmToGrid50Mil(b.min_x_mm), MmToGrid50Mil(b.min_y_mm));
        expand_bounds(MmToGrid50Mil(b.max_x_mm), MmToGrid50Mil(b.max_y_mm));
    }

    const int W = max_gx - min_gx + 1;
    const int H = max_gy - min_gy + 1;
    auto in_bounds = [&](int gx, int gy) -> bool
    {
        return gx >= min_gx && gx <= max_gx && gy >= min_gy && gy <= max_gy;
    };
    auto cell_idx = [&](int gx, int gy) -> int
    {
        return (gy - min_gy) * W + (gx - min_gx);
    };

    // 2. Build obstacle map: block interior of non-power symbol bodies, while keeping pin tips & outward stubs open.
    std::vector<bool> body_blocked(static_cast<std::size_t>(W * H), false);
    for (const auto& b : body_obstacles)
    {
        const int bx1 = MmToGrid50Mil(b.min_x_mm + 0.05);
        const int by1 = MmToGrid50Mil(b.min_y_mm + 0.05);
        const int bx2 = MmToGrid50Mil(b.max_x_mm - 0.05);
        const int by2 = MmToGrid50Mil(b.max_y_mm - 0.05);
        for (int gy = by1; gy <= by2; ++gy)
        {
            for (int gx = bx1; gx <= bx2; ++gx)
            {
                if (in_bounds(gx, gy))
                {
                    body_blocked[static_cast<std::size_t>(cell_idx(gx, gy))] = true;
                }
            }
        }
    }
    for (std::size_t i = 0; i < sheet_pins.size(); ++i)
    {
        const auto& p = sheet_pins[i];
        const int gx  = pin_grids[i].x;
        const int gy  = pin_grids[i].y;
        if (in_bounds(gx, gy))
        {
            body_blocked[static_cast<std::size_t>(cell_idx(gx, gy))] = false;
        }
        for (int step = 1; step <= 2; ++step)
        {
            const int sx = gx + p.out_dx * step;
            const int sy = gy + p.out_dy * step;
            if (in_bounds(sx, sy))
            {
                body_blocked[static_cast<std::size_t>(cell_idx(sx, sy))] = false;
            }
        }
    }

    // Per-net grid ownership tracking:
    // net_id >= 1 for requested/named nets; 0 reserved for anonymous existing wires.
    std::map<std::string, int> net_name_to_id;
    int next_net_id = 1;
    auto assign_net_id = [&](const std::string& name) -> int
    {
        if (name.empty())
        {
            return next_net_id++;
        }
        const auto it = net_name_to_id.find(name);
        if (it != net_name_to_id.end())
        {
            return it->second;
        }
        const int id = next_net_id++;
        net_name_to_id.emplace(name, id);
        return id;
    };

    // Edge maps (horizontal edges: (gx, gy)->(gx+1, gy); vertical edges: (gx, gy)->(gx, gy+1))
    std::vector<int> edge_h(static_cast<std::size_t>(W * H), -1);
    std::vector<int> edge_v(static_cast<std::size_t>(W * H), -1);
    // Vertex owner: -1 empty; >=0 owned by single net; -2 unconnectable pin sentinel; -3 orthogonal crossing
    std::vector<int> vertex_net(static_cast<std::size_t>(W * H), -1);
    std::vector<bool> vertex_is_pin_or_bend(static_cast<std::size_t>(W * H), false);
    std::vector<int> vertex_deg_net(static_cast<std::size_t>(W * H), 0);

    for (std::size_t i = 0; i < sheet_pins.size(); ++i)
    {
        const int idx = cell_idx(pin_grids[i].x, pin_grids[i].y);
        vertex_is_pin_or_bend[static_cast<std::size_t>(idx)] = true;
        vertex_net[static_cast<std::size_t>(idx)] = -2;
    }

    // Seed existing sheet wires into edge maps & remember per-point net IDs
    std::map<GridPt, int> existing_wire_pt_net;
    for (const auto& w : existing_wires)
    {
        const int nid = assign_net_id(w.net_name);
        int x1 = MmToGrid50Mil(w.x1_mm), y1 = MmToGrid50Mil(w.y1_mm);
        int x2 = MmToGrid50Mil(w.x2_mm), y2 = MmToGrid50Mil(w.y2_mm);
        if (y1 == y2 && x1 != x2)
        {
            if (x1 > x2) std::swap(x1, x2);
            for (int gx = x1; gx < x2; ++gx)
            {
                if (!in_bounds(gx, y1)) continue;
                const int idx = cell_idx(gx, y1);
                edge_h[static_cast<std::size_t>(idx)] = nid;
            }
            for (int gx = x1; gx <= x2; ++gx)
            {
                if (!in_bounds(gx, y1)) continue;
                const int idx = cell_idx(gx, y1);
                vertex_net[static_cast<std::size_t>(idx)] = nid;
                ++vertex_deg_net[static_cast<std::size_t>(idx)];
                existing_wire_pt_net.try_emplace({gx, y1}, nid);
            }
        }
        else if (x1 == x2 && y1 != y2)
        {
            if (y1 > y2) std::swap(y1, y2);
            for (int gy = y1; gy < y2; ++gy)
            {
                if (!in_bounds(x1, gy)) continue;
                const int idx = cell_idx(x1, gy);
                edge_v[static_cast<std::size_t>(idx)] = nid;
            }
            for (int gy = y1; gy <= y2; ++gy)
            {
                if (!in_bounds(x1, gy)) continue;
                const int idx = cell_idx(x1, gy);
                vertex_net[static_cast<std::size_t>(idx)] = nid;
                ++vertex_deg_net[static_cast<std::size_t>(idx)];
                existing_wire_pt_net.try_emplace({x1, gy}, nid);
            }
        }
    }

    // Pre-mark vertices that belong to requested connections so target pins aren't marked -2 permanently.
    struct ResolvedReq
    {
        int                      net_id = 0;
        std::string              net_name;
        bool                     has_explicit_net = false;
        std::string              style;
        std::vector<std::size_t> pin_indices;
    };
    std::vector<ResolvedReq> resolved_reqs;
    for (std::size_t r_idx = 0; r_idx < requests.size(); ++r_idx)
    {
        const auto& req = requests[r_idx];
        ResolvedReq r;
        r.net_name         = req.net_name;
        r.has_explicit_net = !req.net_name.empty();
        r.style            = ToLowerAscii(req.style.empty() ? "auto" : req.style);

        int reuse_existing_nid = -1;
        for (const auto& ep : req.endpoints)
        {
            const auto it = pin_lookup.find(ToLowerAscii(ep));
            if (it == pin_lookup.end())
            {
                out.warnings.push_back("未找到目标引脚: " + ep);
                continue;
            }
            const std::size_t pidx = it->second;
            r.pin_indices.push_back(pidx);
            if (r.net_name.empty() && !sheet_pins[pidx].existing_net.empty())
            {
                r.net_name = sheet_pins[pidx].existing_net;
            }
            if (reuse_existing_nid < 0)
            {
                const auto wit = existing_wire_pt_net.find(pin_grids[pidx]);
                if (wit != existing_wire_pt_net.end())
                {
                    reuse_existing_nid = wit->second;
                }
            }
        }
        if (r.net_name.empty() && !req.endpoints.empty())
        {
            r.net_name = "NET_" + req.endpoints.front();
            for (char& ch : r.net_name)
            {
                if (ch == '.') ch = '_';
            }
        }
        r.net_id = (reuse_existing_nid >= 0) ? reuse_existing_nid : assign_net_id(r.net_name);
        for (const std::size_t pidx : r.pin_indices)
        {
            const int cidx = cell_idx(pin_grids[pidx].x, pin_grids[pidx].y);
            if (vertex_net[static_cast<std::size_t>(cidx)] < 0)
            {
                vertex_net[static_cast<std::size_t>(cidx)] = r.net_id;
            }
        }
        if (!r.pin_indices.empty())
        {
            resolved_reqs.push_back(std::move(r));
        }
    }

    // Sort physical wire requests so compact intra-module nets route first as clean direct wires
    // (minimizing wire crossings and preventing isolated label islands inside functional bays).
    std::stable_sort(resolved_reqs.begin(), resolved_reqs.end(),
                     [&](const ResolvedReq& a, const ResolvedReq& b)
                     {
                         const bool aSingleStub = (a.pin_indices.size() == 1);
                         const bool bSingleStub = (b.pin_indices.size() == 1);
                         if (aSingleStub != bSingleStub) return aSingleStub;
                         const bool aLabel = (a.style == "label" || a.style == "global_label");
                         const bool bLabel = (b.style == "label" || b.style == "global_label");
                         if (aLabel != bLabel) return !aLabel;
                         auto spanOf = [&](const ResolvedReq& r) -> int
                         {
                             if (r.pin_indices.size() < 2) return 0;
                             int x0 = pin_grids[r.pin_indices[0]].x, x1 = x0;
                             int y0 = pin_grids[r.pin_indices[0]].y, y1 = y0;
                             for (std::size_t idx : r.pin_indices)
                             {
                                 x0 = std::min(x0, pin_grids[idx].x);
                                 x1 = std::max(x1, pin_grids[idx].x);
                                 y0 = std::min(y0, pin_grids[idx].y);
                                 y1 = std::max(y1, pin_grids[idx].y);
                             }
                             return (x1 - x0) + (y1 - y0);
                         };
                         const int sa = spanOf(a);
                         const int sb = spanOf(b);
                         if (sa != sb) return sa < sb;
                         return a.pin_indices.size() < b.pin_indices.size();
                     });

    // Track placed net-label text footprints so later wires & labels avoid crossing existing labels.
    std::vector<bool> label_blocked(static_cast<std::size_t>(W * H), false);
    auto mark_label_footprint = [&](int gx, int gy, const std::string& text, const std::string& justify)
    {
        const int chars = std::clamp(static_cast<int>(text.size()), 2, 18);
        const int spanX = std::max(2, static_cast<int>(std::ceil(static_cast<double>(chars) * 0.62)));
        int xStart = gx;
        int xEnd   = gx + spanX;
        if (justify == "left")
        {
            xStart = gx - spanX;
            xEnd   = gx;
        }
        else if (justify.empty())
        {
            xStart = gx - spanX / 2;
            xEnd   = gx + (spanX + 1) / 2;
        }
        for (int ly = gy - 1; ly <= gy; ++ly)
        {
            for (int lx = xStart; lx <= xEnd; ++lx)
            {
                if (in_bounds(lx, ly))
                {
                    label_blocked[static_cast<std::size_t>(cell_idx(lx, ly))] = true;
                }
            }
        }
    };

    // Pre-reserve 2-cell outward exit stubs for EVERY pin so a routed net cannot cut across
    // an adjacent pin's stub corridor (eliminating cross-net shorts on dense IC edges).
    std::vector<int> stub_reserved_net(static_cast<std::size_t>(W * H), -1);
    for (std::size_t pidx = 0; pidx < sheet_pins.size(); ++pidx)
    {
        const auto& p    = sheet_pins[pidx];
        const GridPt tip = pin_grids[pidx];
        if (!in_bounds(tip.x, tip.y)) continue;
        const int owner = vertex_net[static_cast<std::size_t>(cell_idx(tip.x, tip.y))];
        const int tag   = (owner >= 0) ? owner : -4;
        const int dx    = p.out_dx;
        const int dy    = p.out_dy;
        if (dx == 0 && dy == 0) continue;
        for (int step = 1; step <= 2; ++step)
        {
            const int sx = tip.x + dx * step;
            const int sy = tip.y + dy * step;
            if (!in_bounds(sx, sy)) break;
            const int sidx = cell_idx(sx, sy);
            if (body_blocked[static_cast<std::size_t>(sidx)]) break;
            if (stub_reserved_net[static_cast<std::size_t>(sidx)] == -1)
            {
                stub_reserved_net[static_cast<std::size_t>(sidx)] = tag;
            }
            else if (stub_reserved_net[static_cast<std::size_t>(sidx)] != tag)
            {
                stub_reserved_net[static_cast<std::size_t>(sidx)] = -5;  // contested corridor
            }
        }
    }

    // Store newly created per-net edges and explicit junctions
    std::map<int, std::vector<GridEdge>> new_net_edges;
    std::set<GridPt> explicit_junction_pts;

    auto count_incident_edges_for_net = [&](const GridPt& p, int nid) -> int
    {
        int cnt = 0;
        if (in_bounds(p.x, p.y))
        {
            if (p.x + 1 <= max_gx && edge_h[static_cast<std::size_t>(cell_idx(p.x, p.y))] == nid) ++cnt;
            if (p.y + 1 <= max_gy && edge_v[static_cast<std::size_t>(cell_idx(p.x, p.y))] == nid) ++cnt;
        }
        if (p.x - 1 >= min_gx && in_bounds(p.x - 1, p.y) &&
            edge_h[static_cast<std::size_t>(cell_idx(p.x - 1, p.y))] == nid)
        {
            ++cnt;
        }
        if (p.y - 1 >= min_gy && in_bounds(p.x, p.y - 1) &&
            edge_v[static_cast<std::size_t>(cell_idx(p.x, p.y - 1))] == nid)
        {
            ++cnt;
        }
        return cnt;
    };

    auto get_edge = [&](const GridPt& a, const GridPt& b) -> int&
    {
        if (a.y == b.y)
        {
            const int x = std::min(a.x, b.x);
            return edge_h[static_cast<std::size_t>(cell_idx(x, a.y))];
        }
        const int y = std::min(a.y, b.y);
        return edge_v[static_cast<std::size_t>(cell_idx(a.x, y))];
    };

    auto record_edge = [&](const GridPt& a, const GridPt& b, int nid)
    {
        int& e = get_edge(a, b);
        if (e != nid)
        {
            e = nid;
            new_net_edges[nid].push_back({a.x, a.y, b.x, b.y});
        }
        for (const GridPt& pt : {a, b})
        {
            const int idx = cell_idx(pt.x, pt.y);
            if (vertex_net[static_cast<std::size_t>(idx)] < 0)
            {
                vertex_net[static_cast<std::size_t>(idx)] = nid;
            }
            else if (vertex_net[static_cast<std::size_t>(idx)] != nid)
            {
                vertex_net[static_cast<std::size_t>(idx)] = -3;  // perpendicular wire crossing
            }
        }
    };

    auto emit_label_stub_for_pin = [&](std::size_t pidx, int net_id, const std::string& net_name,
                                       const std::string& lkind, int desired_len)
    {
        const auto& p    = sheet_pins[pidx];
        const GridPt tip = pin_grids[pidx];
        const int dx     = (p.out_dx != 0 || p.out_dy != 0) ? p.out_dx : -1;
        const int dy     = (p.out_dx != 0 || p.out_dy != 0) ? p.out_dy : 0;
        if (dx != 0 && !net_name.empty())
        {
            desired_len = std::clamp(
                std::max(desired_len, static_cast<int>(std::ceil(static_cast<double>(net_name.size()) * 0.72)) + 1),
                3, 7);
        }
        GridPt cur = tip;
        for (int step = 1; step <= desired_len; ++step)
        {
            GridPt nxt{tip.x + dx * step, tip.y + dy * step};
            if (!in_bounds(nxt.x, nxt.y)) break;
            const int nidx = cell_idx(nxt.x, nxt.y);
            if (step > 1 && body_blocked[static_cast<std::size_t>(nidx)]) break;
            const int v_owner = vertex_net[static_cast<std::size_t>(nidx)];
            if (v_owner != -1 && v_owner != net_id) break;
            const int e_owner = get_edge(cur, nxt);
            if (e_owner != -1 && e_owner != net_id) break;
            record_edge(cur, nxt, net_id);
            cur = nxt;
        }
        // If stub went purely vertically (e.g. top/bottom pin of a vertical resistor),
        // add a short 2-cell horizontal elbow so the net label sits cleanly ABOVE a horizontal wire
        // instead of cutting across a vertical wire!
        std::string justify = (dx < 0) ? "right" : "left";
        if (dx == 0 && dy != 0)
        {
            bool bent = false;
            for (int hdir : {1, -1})
            {
                GridPt h1{cur.x + hdir, cur.y};
                GridPt h2{cur.x + hdir * 2, cur.y};
                if (in_bounds(h1.x, h1.y) && in_bounds(h2.x, h2.y) &&
                    !body_blocked[static_cast<std::size_t>(cell_idx(h1.x, h1.y))] &&
                    !body_blocked[static_cast<std::size_t>(cell_idx(h2.x, h2.y))])
                {
                    const int o1 = vertex_net[static_cast<std::size_t>(cell_idx(h1.x, h1.y))];
                    const int o2 = vertex_net[static_cast<std::size_t>(cell_idx(h2.x, h2.y))];
                    if ((o1 == -1 || o1 == net_id) && (o2 == -1 || o2 == net_id) &&
                        (get_edge(cur, h1) == -1 || get_edge(cur, h1) == net_id) &&
                        (get_edge(h1, h2) == -1 || get_edge(h1, h2) == net_id))
                    {
                        vertex_is_pin_or_bend[static_cast<std::size_t>(cell_idx(cur.x, cur.y))] = true;
                        record_edge(cur, h1, net_id);
                        record_edge(h1, h2, net_id);
                        cur     = h2;
                        justify = (hdir > 0) ? "left" : "right";
                        bent    = true;
                        break;
                    }
                }
            }
            if (!bent)
            {
                justify = "right";
            }
        }
        if (in_bounds(cur.x, cur.y))
        {
            vertex_is_pin_or_bend[static_cast<std::size_t>(cell_idx(cur.x, cur.y))] = true;
        }
        // Place label at tip aligned inward along the horizontal stub so text floats directly above the wire.
        // For a left-going stub (dx < 0), tip is on the left; SPIN_STYLE::RIGHT ("right") draws left-to-right OVER the stub!
        // For a right-going stub (dx > 0), tip is on the right; SPIN_STYLE::LEFT ("left") draws right-to-left OVER the stub!
        out.labels.push_back({
            net_name,
            Grid50MilToMm(cur.x),
            Grid50MilToMm(cur.y),
            lkind,
            0,
            justify,
        });
        mark_label_footprint(cur.x, cur.y, net_name, justify);
    };

    // Route each requested net
    for (const auto& req : resolved_reqs)
    {
        if (req.pin_indices.size() == 1 && !req.net_name.empty())
        {
            // Single-pin net tag: draw safe outward stub and aligned label
            emit_label_stub_for_pin(
                req.pin_indices.front(),
                req.net_id,
                req.net_name,
                req.style == "global_label" ? "global" : "local",
                3);
            ++out.routed_wire_nets;
            continue;
        }

        if (req.style == "label" || req.style == "global_label")
        {
            const std::string lkind = (req.style == "global_label") ? "global" : "local";
            for (const std::size_t pidx : req.pin_indices)
            {
                emit_label_stub_for_pin(pidx, req.net_id, req.net_name, lkind, 3);
            }
            ++out.label_fallback_nets;
            continue;
        }

        // Snapshot grid state before attempting Steiner routing so failed nets roll back cleanly!
        const auto saved_edge_h        = edge_h;
        const auto saved_edge_v        = edge_v;
        const auto saved_vertex_net    = vertex_net;
        const auto saved_pin_or_bend   = vertex_is_pin_or_bend;
        const auto saved_net_edge_cnt  = new_net_edges[req.net_id].size();

        // Physical Manhattan A* Steiner routing across endpoints
        std::vector<GridPt> stub_pts;
        std::set<GridPt> same_net_tree;

        bool stubs_ok = true;
        for (const std::size_t pidx : req.pin_indices)
        {
            const auto& p    = sheet_pins[pidx];
            const GridPt tip = pin_grids[pidx];
            same_net_tree.insert(tip);

            const int dx = (p.out_dx != 0 || p.out_dy != 0) ? p.out_dx : 0;
            const int dy = (p.out_dx != 0 || p.out_dy != 0) ? p.out_dy : 0;
            GridPt s_pt  = tip;
            if (dx != 0 || dy != 0)
            {
                GridPt s1{tip.x + dx, tip.y + dy};
                GridPt s2{tip.x + dx * 2, tip.y + dy * 2};
                if (in_bounds(s1.x, s1.y) && !body_blocked[static_cast<std::size_t>(cell_idx(s1.x, s1.y))])
                {
                    const int owner1 = vertex_net[static_cast<std::size_t>(cell_idx(s1.x, s1.y))];
                    if (owner1 == -1 || owner1 == req.net_id)
                    {
                        record_edge(tip, s1, req.net_id);
                        s_pt = s1;
                        if (in_bounds(s2.x, s2.y) && !body_blocked[static_cast<std::size_t>(cell_idx(s2.x, s2.y))])
                        {
                            const int owner2 = vertex_net[static_cast<std::size_t>(cell_idx(s2.x, s2.y))];
                            if (owner2 == -1 || owner2 == req.net_id)
                            {
                                record_edge(s1, s2, req.net_id);
                                s_pt = s2;
                            }
                        }
                    }
                }
            }
            stub_pts.push_back(s_pt);
            same_net_tree.insert(s_pt);
        }
        (void)stubs_ok;

        std::vector<GridPt> connected_targets;
        connected_targets.push_back(stub_pts.front());

        bool all_pins_routed = true;
        std::vector<GridPt> net_path_cells;
        net_path_cells.push_back(stub_pts.front());

        for (std::size_t k = 1; k < stub_pts.size(); ++k)
        {
            const GridPt start = stub_pts[k];

            // Discover currently connected grid vertices reachable from stub_pts[0] along req.net_id edges.
            std::set<GridPt> comp_set;
            std::queue<GridPt> bfs;
            comp_set.insert(stub_pts.front());
            bfs.push(stub_pts.front());
            while (!bfs.empty())
            {
                const GridPt q = bfs.front();
                bfs.pop();
                static constexpr std::array<int, 4> kBdx = {1, -1, 0, 0};
                static constexpr std::array<int, 4> kBdy = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d)
                {
                    const GridPt nb{q.x + kBdx[d], q.y + kBdy[d]};
                    if (!in_bounds(nb.x, nb.y)) continue;
                    if (get_edge(q, nb) == req.net_id && comp_set.insert(nb).second)
                    {
                        bfs.push(nb);
                    }
                }
            }

            if (comp_set.count(start) > 0)
            {
                continue;
            }

            // Valid attachment targets on existing net component: degree < 3 and not a pin/bend corner.
            std::vector<GridPt> valid_goals;
            for (const GridPt& cand : comp_set)
            {
                const int cidx = cell_idx(cand.x, cand.y);
                const int deg  = count_incident_edges_for_net(cand, req.net_id);
                if (deg < 3 && (!vertex_is_pin_or_bend[static_cast<std::size_t>(cidx)] || deg == 0))
                {
                    valid_goals.push_back(cand);
                }
            }
            if (valid_goals.empty())
            {
                for (const GridPt& cand : comp_set)
                {
                    if (count_incident_edges_for_net(cand, req.net_id) < 3)
                    {
                        valid_goals.push_back(cand);
                    }
                }
            }
            if (valid_goals.empty())
            {
                valid_goals.assign(comp_set.begin(), comp_set.end());
            }

            auto heuristic = [&](int gx, int gy) -> int
            {
                int best = std::numeric_limits<int>::max();
                for (const auto& g : valid_goals)
                {
                    best = std::min(best, std::abs(gx - g.x) + std::abs(gy - g.y));
                }
                return best;
            };

            // A* state: (cell_idx, incoming_dir 0..3 or 4=start)
            const int total_states = W * H * 5;
            std::vector<int> best_g(static_cast<std::size_t>(total_states),
                                    std::numeric_limits<int>::max());
            std::vector<int> parent_state(static_cast<std::size_t>(total_states), -1);

            struct QNode
            {
                int f     = 0;
                int g     = 0;
                int state = 0;
                bool operator>(const QNode& o) const { return f > o.f; }
            };
            std::priority_queue<QNode, std::vector<QNode>, std::greater<QNode>> pq;

            const int start_state = cell_idx(start.x, start.y) * 5 + 4;
            best_g[static_cast<std::size_t>(start_state)] = 0;
            pq.push({heuristic(start.x, start.y), 0, start_state});

            int goal_state = -1;
            static constexpr std::array<int, 4> kDx = {1, -1, 0, 0};
            static constexpr std::array<int, 4> kDy = {0, 0, 1, -1};

            std::set<GridPt> goal_set(valid_goals.begin(), valid_goals.end());

            while (!pq.empty())
            {
                const QNode cur = pq.top();
                pq.pop();
                if (cur.g != best_g[static_cast<std::size_t>(cur.state)])
                {
                    continue;
                }

                const int cidx = cur.state / 5;
                const int dir  = cur.state % 5;
                const int cx   = min_gx + (cidx % W);
                const int cy   = min_gy + (cidx / W);
                const GridPt cp{cx, cy};

                if (cur.g > 0 && goal_set.count(cp) > 0)
                {
                    goal_state = cur.state;
                    break;
                }

                for (int nd = 0; nd < 4; ++nd)
                {
                    const int nx = cx + kDx[nd];
                    const int ny = cy + kDy[nd];
                    if (!in_bounds(nx, ny))
                    {
                        continue;
                    }
                    const int nidx = cell_idx(nx, ny);
                    if (body_blocked[static_cast<std::size_t>(nidx)])
                    {
                        continue;
                    }

                    // Forbid stepping onto another cell if previous vertex was a foreign crossing (must go straight!)
                    if (dir < 4 && vertex_net[static_cast<std::size_t>(cidx)] != -1 &&
                        vertex_net[static_cast<std::size_t>(cidx)] != req.net_id &&
                        nd != dir)
                    {
                        continue;
                    }

                    // Check edge collision
                    const GridPt np{nx, ny};
                    const int e_owner = get_edge(cp, np);
                    if (e_owner != -1 && e_owner != req.net_id)
                    {
                        continue;
                    }

                    // Check next vertex occupancy
                    const int v_owner = vertex_net[static_cast<std::size_t>(nidx)];
                    const bool is_goal_cell = (goal_set.count(np) > 0);
                    int cross_cost = 0;

                    if (v_owner == -2 || v_owner == -3)
                    {
                        continue;
                    }
                    // Avoid trespassing into another pin's reserved exit corridor unless it is our own net.
                    const int rsv_owner = stub_reserved_net[static_cast<std::size_t>(nidx)];
                    if (!is_goal_cell && rsv_owner != -1 && rsv_owner != req.net_id)
                    {
                        continue;
                    }
                    if (v_owner != -1 && v_owner != req.net_id)
                    {
                        // Can only cross perpendicularly through a straight non-pin/non-bend interior foreign wire cell!
                        if (is_goal_cell || vertex_is_pin_or_bend[static_cast<std::size_t>(nidx)])
                        {
                            continue;
                        }
                        const bool has_h =
                            (nx > min_gx && edge_h[static_cast<std::size_t>(cell_idx(nx - 1, ny))] == v_owner) ||
                            (nx < max_gx && edge_h[static_cast<std::size_t>(nidx)] == v_owner);
                        const bool has_v =
                            (ny > min_gy && edge_v[static_cast<std::size_t>(cell_idx(nx, ny - 1))] == v_owner) ||
                            (ny < max_gy && edge_v[static_cast<std::size_t>(nidx)] == v_owner);

                        const bool moving_vert = (kDy[nd] != 0);
                        if ((moving_vert && has_v) || (!moving_vert && has_h) || (has_h && has_v))
                        {
                            continue;
                        }
                        // Also check that cell beyond crossing is open in straight direction so we don't bend/stop there
                        const int nnx = nx + kDx[nd];
                        const int nny = ny + kDy[nd];
                        if (!in_bounds(nnx, nny) ||
                            body_blocked[static_cast<std::size_t>(cell_idx(nnx, nny))] ||
                            get_edge(np, {nnx, nny}) != -1)
                        {
                            continue;
                        }
                        cross_cost = 12;
                    }

                    // Prevent 4-way junction when attaching to goal
                    if (is_goal_cell && count_incident_edges_for_net(np, req.net_id) >= 3)
                    {
                        continue;
                    }

                    const int bend_cost = (dir < 4 && dir != nd) ? 3 : 0;
                    const int label_pen = (!is_goal_cell && label_blocked[static_cast<std::size_t>(nidx)]) ? 14 : 0;
                    const int ng = cur.g + 1 + bend_cost + cross_cost + label_pen;
                    const int nstate = nidx * 5 + nd;
                    if (ng < best_g[static_cast<std::size_t>(nstate)])
                    {
                        best_g[static_cast<std::size_t>(nstate)]       = ng;
                        parent_state[static_cast<std::size_t>(nstate)] = cur.state;
                        pq.push({ng + heuristic(nx, ny), ng, nstate});
                    }
                }
            }

            if (goal_state < 0)
            {
                all_pins_routed = false;
                break;
            }

            std::vector<GridPt> rev_path;
            for (int st = goal_state; st != -1; st = parent_state[static_cast<std::size_t>(st)])
            {
                const int cidx = st / 5;
                rev_path.push_back({min_gx + (cidx % W), min_gy + (cidx / W)});
            }
            std::reverse(rev_path.begin(), rev_path.end());

            for (std::size_t p_i = 0; p_i + 1 < rev_path.size(); ++p_i)
            {
                const GridPt& a = rev_path[p_i];
                const GridPt& b = rev_path[p_i + 1];
                record_edge(a, b, req.net_id);
                connected_targets.push_back(a);
                connected_targets.push_back(b);
                net_path_cells.push_back(a);
                net_path_cells.push_back(b);

                if (p_i > 0 && p_i + 1 < rev_path.size())
                {
                    const int dx1 = rev_path[p_i].x - rev_path[p_i - 1].x;
                    const int dy1 = rev_path[p_i].y - rev_path[p_i - 1].y;
                    const int dx2 = rev_path[p_i + 1].x - rev_path[p_i].x;
                    const int dy2 = rev_path[p_i + 1].y - rev_path[p_i].y;
                    if (dx1 != dx2 || dy1 != dy2)
                    {
                        vertex_is_pin_or_bend[static_cast<std::size_t>(cell_idx(a.x, a.y))] = true;
                    }
                }
            }
        }

        if (!all_pins_routed)
        {
            // Roll back any partial Steiner edges before falling back to clean paired local labels
            edge_h                = saved_edge_h;
            edge_v                = saved_edge_v;
            vertex_net            = saved_vertex_net;
            vertex_is_pin_or_bend = saved_pin_or_bend;
            new_net_edges[req.net_id].resize(saved_net_edge_cnt);

            for (const std::size_t pidx : req.pin_indices)
            {
                emit_label_stub_for_pin(pidx, req.net_id, req.net_name, "local", 3);
            }
            ++out.label_fallback_nets;
            continue;
        }

        // Emit SCH_LABEL near midpoint of the longest unobstructed horizontal run (or vertical run)
        if (req.has_explicit_net && !req.net_name.empty())
        {
            const auto& edges = new_net_edges[req.net_id];
            bool placed_label = false;

            std::vector<GridPt> h_candidates;
            std::vector<GridPt> v_candidates;
            for (const auto& e : edges)
            {
                const GridPt pt{e.x1, e.y1};
                if (!in_bounds(pt.x, pt.y) ||
                    vertex_is_pin_or_bend[static_cast<std::size_t>(cell_idx(pt.x, pt.y))] ||
                    vertex_net[static_cast<std::size_t>(cell_idx(pt.x, pt.y))] != req.net_id)
                {
                    continue;
                }
                if (count_incident_edges_for_net(pt, req.net_id) != 2)
                {
                    continue;
                }
                const bool straight_h =
                    (pt.x > min_gx && edge_h[static_cast<std::size_t>(cell_idx(pt.x - 1, pt.y))] == req.net_id) &&
                    (pt.x < max_gx && edge_h[static_cast<std::size_t>(cell_idx(pt.x, pt.y))] == req.net_id);
                const bool straight_v =
                    (pt.y > min_gy && edge_v[static_cast<std::size_t>(cell_idx(pt.x, pt.y - 1))] == req.net_id) &&
                    (pt.y < max_gy && edge_v[static_cast<std::size_t>(cell_idx(pt.x, pt.y))] == req.net_id);
                if (straight_h)
                {
                    h_candidates.push_back(pt);
                }
                else if (straight_v)
                {
                    v_candidates.push_back(pt);
                }
            }

            if (!h_candidates.empty())
            {
                std::sort(h_candidates.begin(), h_candidates.end(),
                          [](const GridPt& a, const GridPt& b) {
                              return (a.y != b.y) ? (a.y < b.y) : (a.x < b.x);
                          });
                std::size_t bestStart = 0, bestLen = 1;
                std::size_t curStart  = 0;
                for (std::size_t k = 1; k <= h_candidates.size(); ++k)
                {
                    const bool cont = (k < h_candidates.size() &&
                                       h_candidates[k].y == h_candidates[k - 1].y &&
                                       h_candidates[k].x == h_candidates[k - 1].x + 1);
                    if (!cont)
                    {
                        if (k - curStart > bestLen)
                        {
                            bestLen   = k - curStart;
                            bestStart = curStart;
                        }
                        curStart = k;
                    }
                }
                const GridPt midPt = h_candidates[bestStart + bestLen / 2];
                GridPt chosenPt    = midPt;
                for (std::size_t off = 0; off < bestLen; ++off)
                {
                    const std::size_t candIdx = bestStart + ((bestLen / 2 + off) % bestLen);
                    const GridPt& cp = h_candidates[candIdx];
                    if (in_bounds(cp.x, cp.y) && !label_blocked[static_cast<std::size_t>(cell_idx(cp.x, cp.y))])
                    {
                        chosenPt = cp;
                        break;
                    }
                }
                out.labels.push_back({req.net_name, Grid50MilToMm(chosenPt.x), Grid50MilToMm(chosenPt.y), "local"});
                mark_label_footprint(chosenPt.x, chosenPt.y, req.net_name, "");
                placed_label = true;
            }
            else if (!v_candidates.empty())
            {
                const GridPt midPt = v_candidates[v_candidates.size() / 2];
                out.labels.push_back({req.net_name, Grid50MilToMm(midPt.x), Grid50MilToMm(midPt.y), "local"});
                mark_label_footprint(midPt.x, midPt.y, req.net_name, "");
                placed_label = true;
            }
            if (!placed_label && !stub_pts.empty())
            {
                out.labels.push_back({
                    req.net_name,
                    Grid50MilToMm(stub_pts.front().x),
                    Grid50MilToMm(stub_pts.front().y),
                    "local",
                });
                mark_label_footprint(stub_pts.front().x, stub_pts.front().y, req.net_name, "");
            }
        }
        ++out.routed_wire_nets;
    }

    // 3. Coalesce grid edges per net into maximal continuous horizontal/vertical wires & explicit T-junctions
    std::set<GridPt> anchored_pts;
    for (const GridPt& pg : pin_grids)
    {
        anchored_pts.insert(pg);
    }
    for (const auto& lbl : out.labels)
    {
        anchored_pts.insert({MmToGrid50Mil(lbl.x_mm), MmToGrid50Mil(lbl.y_mm)});
    }
    for (const auto& kv : existing_wire_pt_net)
    {
        anchored_pts.insert(kv.first);
    }

    for (const auto& [nid, _] : new_net_edges)
    {
        std::string net_name;
        for (const auto& [nm, id] : net_name_to_id)
        {
            if (id == nid)
            {
                net_name = nm;
                break;
            }
        }

        // Deduplicate unit edges and iteratively prune any unanchored degree-1 wire overhang stubs
        std::set<std::pair<GridPt, GridPt>> unique_edges;
        for (const auto& e : new_net_edges[nid])
        {
            GridPt a{e.x1, e.y1}, b{e.x2, e.y2};
            if (b < a) std::swap(a, b);
            unique_edges.insert({a, b});
        }
        std::vector<std::pair<GridPt, GridPt>> pruned_edges(unique_edges.begin(), unique_edges.end());
        while (!pruned_edges.empty())
        {
            std::map<GridPt, int> deg;
            for (const auto& [a, b] : pruned_edges)
            {
                ++deg[a];
                ++deg[b];
            }
            std::vector<std::pair<GridPt, GridPt>> kept;
            kept.reserve(pruned_edges.size());
            bool removed_any = false;
            for (const auto& [a, b] : pruned_edges)
            {
                const bool dead_a = (deg[a] == 1 && anchored_pts.count(a) == 0);
                const bool dead_b = (deg[b] == 1 && anchored_pts.count(b) == 0);
                if (dead_a || dead_b)
                {
                    removed_any = true;
                    if (in_bounds(a.x, a.y))
                    {
                        if (a.y == b.y)
                        {
                            edge_h[static_cast<std::size_t>(cell_idx(a.x, a.y))] = -1;
                        }
                        else if (a.x == b.x)
                        {
                            edge_v[static_cast<std::size_t>(cell_idx(a.x, a.y))] = -1;
                        }
                    }
                    continue;
                }
                kept.emplace_back(a, b);
            }
            pruned_edges.swap(kept);
            if (!removed_any)
            {
                break;
            }
        }

        // Collect surviving edges in bounds owned by nid (only new ones so we don't duplicate pre-existing wires!)
        std::set<std::pair<GridPt, GridPt>> horiz_set;
        std::set<std::pair<GridPt, GridPt>> vert_set;
        for (const auto& [a, b] : pruned_edges)
        {
            if (a.y == b.y) horiz_set.insert({a, b});
            else vert_set.insert({a, b});
        }

        // Merge collinear horizontal segments
        std::map<int, std::vector<std::pair<int, int>>> h_rows;
        for (const auto& [a, b] : horiz_set) h_rows[a.y].emplace_back(a.x, b.x);
        for (auto& [gy, segs] : h_rows)
        {
            std::sort(segs.begin(), segs.end());
            int s = segs[0].first, e = segs[0].second;
            for (std::size_t i = 1; i < segs.size(); ++i)
            {
                if (segs[i].first <= e)
                {
                    e = std::max(e, segs[i].second);
                }
                else
                {
                    out.wires.push_back({Grid50MilToMm(s), Grid50MilToMm(gy),
                                         Grid50MilToMm(e), Grid50MilToMm(gy), net_name});
                    s = segs[i].first;
                    e = segs[i].second;
                }
            }
            out.wires.push_back({Grid50MilToMm(s), Grid50MilToMm(gy),
                                 Grid50MilToMm(e), Grid50MilToMm(gy), net_name});
        }

        // Merge collinear vertical segments
        std::map<int, std::vector<std::pair<int, int>>> v_cols;
        for (const auto& [a, b] : vert_set) v_cols[a.x].emplace_back(a.y, b.y);
        for (auto& [gx, segs] : v_cols)
        {
            std::sort(segs.begin(), segs.end());
            int s = segs[0].first, e = segs[0].second;
            for (std::size_t i = 1; i < segs.size(); ++i)
            {
                if (segs[i].first <= e)
                {
                    e = std::max(e, segs[i].second);
                }
                else
                {
                    out.wires.push_back({Grid50MilToMm(gx), Grid50MilToMm(s),
                                         Grid50MilToMm(gx), Grid50MilToMm(e), net_name});
                    s = segs[i].first;
                    e = segs[i].second;
                }
            }
            out.wires.push_back({Grid50MilToMm(gx), Grid50MilToMm(s),
                                 Grid50MilToMm(gx), Grid50MilToMm(e), net_name});
        }

        // Emit junctions where incident grid degree for nid >= 3 (T-junction)
        for (const auto& e : new_net_edges[nid])
        {
            for (const GridPt pt : {GridPt{e.x1, e.y1}, GridPt{e.x2, e.y2}})
            {
                if (count_incident_edges_for_net(pt, nid) >= 3)
                {
                    explicit_junction_pts.insert(pt);
                }
            }
        }
    }

    for (const auto& jpt : explicit_junction_pts)
    {
        out.junctions.push_back({Grid50MilToMm(jpt.x), Grid50MilToMm(jpt.y)});
    }

    return out;
}

namespace
{

double SnapToE24ResistorKohm(double target_kohm)
{
    static constexpr double kE24[] = {
        1.0, 1.1, 1.2, 1.3, 1.5, 1.6, 1.8, 2.0, 2.2, 2.4, 2.7, 3.0,
        3.3, 3.6, 3.9, 4.3, 4.7, 5.1, 5.6, 6.2, 6.8, 7.5, 8.2, 9.1,
    };
    static constexpr double kE96Common[] = {
        1.00, 1.05, 1.10, 1.15, 1.21, 1.24, 1.30, 1.37, 1.43, 1.50, 1.58, 1.62,
        1.69, 1.78, 1.82, 1.91, 2.00, 2.10, 2.21, 2.32, 2.43, 2.49, 2.61, 2.74,
        2.87, 3.01, 3.16, 3.32, 3.48, 3.65, 3.83, 4.02, 4.22, 4.42, 4.64, 4.87,
        4.99, 5.11, 5.36, 5.62, 5.90, 6.19, 6.49, 6.81, 7.15, 7.50, 7.87, 8.25,
        8.66, 9.09, 9.53,
    };
    (void)kE24;
    if (target_kohm <= 0.05) return 1.0;
    double decade = 1.0;
    double norm   = target_kohm;
    while (norm >= 10.0) { norm /= 10.0; decade *= 10.0; }
    while (norm < 1.0)   { norm *= 10.0; decade /= 10.0; }
    double best = 1.0;
    double bestErr = 1e9;
    for (double v : kE96Common)
    {
        const double err = std::abs(v - norm);
        if (err < bestErr) { bestErr = err; best = v; }
    }
    if (std::abs(10.0 - norm) < bestErr) { best = 10.0; }
    return best * decade;
}

std::string FormatKohmLabel(double kohm)
{
    char buf[48] = {};
    if (kohm >= 100.0)
        std::snprintf(buf, sizeof(buf), "%.0fk", kohm);
    else if (std::abs(kohm - std::round(kohm)) < 0.05)
        std::snprintf(buf, sizeof(buf), "%.0fk", std::round(kohm));
    else if (std::abs(kohm * 10.0 - std::round(kohm * 10.0)) < 0.05)
        std::snprintf(buf, sizeof(buf), "%.1fk", kohm);
    else
        std::snprintf(buf, sizeof(buf), "%.2fk", kohm);
    return std::string(buf);
}

std::string FormatFreqMhzLabel(double mhz)
{
    char buf[32] = {};
    if (std::abs(mhz - std::round(mhz)) < 0.05)
        std::snprintf(buf, sizeof(buf), "%.0fMHz", std::round(mhz));
    else
        std::snprintf(buf, sizeof(buf), "%.1fMHz", mhz);
    return std::string(buf);
}

}  // namespace

SchModuleSynthesisResult SynthesizeSchematicModuleTopology(
    const SchModuleSynthesisSpec& spec,
    const std::vector<std::string>& existing_refs)
{
    SchModuleSynthesisResult out;
    const std::string kind = ToLowerAscii(spec.module_kind);
    out.module_kind        = kind;

    std::set<std::string> usedRefs;
    for (const auto& er : existing_refs)
    {
        usedRefs.insert(ToLowerAscii(er));
    }

    auto allocRef = [&](const std::string& prefix) -> std::string
    {
        int n = std::max(1, spec.start_index);
        while (true)
        {
            const std::string cand = prefix + spec.instance_prefix + std::to_string(n);
            if (usedRefs.insert(ToLowerAscii(cand)).second)
            {
                return cand;
            }
            ++n;
        }
    };

    const std::string vinNet  = spec.vin_net.empty() ? "+5V" : spec.vin_net;
    const std::string voutNet = spec.vout_net.empty() ? "+3V3" : spec.vout_net;
    const std::string gndNet  = spec.gnd_net.empty() ? "GND" : spec.gnd_net;
    const std::string interStyle = spec.use_global_intermodule_labels ? "global_label" : "label";

    // Tidy AD+ multi-bay sheet grid (A4/A3 drafting columns with generous >=17.78 mm inter-bay corridors)
    double bx = 66.04;
    double by = 68.58;
    if (spec.has_explicit_origin)
    {
        bx = SnapToGrid100MilMm(spec.origin_x_mm);
        by = SnapToGrid100MilMm(spec.origin_y_mm);
    }
    else
    {
        const int col = spec.bay_index % 2;
        const int row = spec.bay_index / 2;
        bx = SnapToGrid100MilMm(58.42 + static_cast<double>(col) * 116.84);
        by = SnapToGrid100MilMm(66.04 + static_cast<double>(row) * 76.20);
    }

    auto updateBayBounds = [&](double x, double y, double hw, double hh)
    {
        if (out.components.size() == 1)
        {
            out.bay_min_x_mm = x - hw;
            out.bay_min_y_mm = y - hh;
            out.bay_max_x_mm = x + hw;
            out.bay_max_y_mm = y + hh;
        }
        else
        {
            out.bay_min_x_mm = std::min(out.bay_min_x_mm, x - hw);
            out.bay_min_y_mm = std::min(out.bay_min_y_mm, y - hh);
            out.bay_max_x_mm = std::max(out.bay_max_x_mm, x + hw);
            out.bay_max_y_mm = std::max(out.bay_max_y_mm, y + hh);
        }
    };

    auto addComp = [&](const std::string& lib_id,
                       const std::string& ref,
                       const std::string& value,
                       const std::string& fp,
                       double x_mm,
                       double y_mm,
                       int angle_deg = 0)
    {
        const double sx = SnapToGrid100MilMm(x_mm);
        const double sy = SnapToGrid100MilMm(y_mm);
        out.components.push_back({lib_id, ref, value, fp, sx, sy, angle_deg});
        updateBayBounds(sx, sy, 10.16, 10.16);
    };

    if (kind == "usb_c_pd_esd" || kind == "usb_c" || kind == "usb_c_esd")
    {
        const std::string symName = spec.ic_part_name.empty() ? "USB_C_USB2_8P" : spec.ic_part_name;
        const std::string fpName  = "USB_C_Receptacle_USB2_8P";

        SynthSymbolSpec usbSym;
        usbSym.name              = symName;
        usbSym.archetype         = "connector";
        usbSym.reference_prefix  = "J";
        usbSym.default_value     = symName;
        usbSym.default_footprint = fpName;
        usbSym.description       = "USB Type-C 2.0 Power + Data Receptacle (CC1/CC2 + D+/D- + Shield)";
        usbSym.pins              = {
            {"1", "VBUS", "power_out", "right"},
            {"3", "CC1", "passive", "right"},
            {"4", "CC2", "passive", "right"},
            {"5", "D+", "bidirectional", "right"},
            {"6", "D-", "bidirectional", "right"},
            {"7", "SBU1", "passive", "right"},
            {"8", "SBU2", "passive", "right"},
            {"2", "GND", "power_in", "bottom"},
            {"SH", "SHIELD", "passive", "bottom"},
        };
        out.custom_symbols.push_back(usbSym);

        SynthFootprintSpec usbFp;
        usbFp.name         = fpName;
        usbFp.package_type = "usb_c_power";
        usbFp.pin_count    = 8;
        usbFp.pitch_mm     = 0.50;
        out.custom_footprints.push_back(usbFp);

        const std::string jRef   = allocRef("J");
        const std::string dRef   = allocRef("D");
        const std::string cBulk  = allocRef("C");
        const std::string cHf    = allocRef("C");
        const std::string rCc1   = allocRef("R");
        const std::string rCc2   = allocRef("R");

        addComp(symName, jRef, "USB-C-16P", fpName, bx + 5.08, by + 12.70, 0);
        addComp("D_TVS", dRef, "PESD5V0", "D_SOD123", bx + 33.02, by + 2.54, 270);
        addComp("C", cBulk, "4.7uF", "C_0805", bx + 45.72, by + 2.54, 270);
        addComp("C", cHf, "100nF", "C_0603", bx + 58.42, by + 2.54, 270);
        addComp("R", rCc1, "5.1k", "R_0603", bx + 33.02, by + 22.86, 270);
        addComp("R", rCc2, "5.1k", "R_0603", bx + 45.72, by + 22.86, 270);

        out.connections.push_back({{jRef + ".1", dRef + ".1", cBulk + ".1", cHf + ".1"}, vinNet, "wire"});
        out.connections.push_back({{jRef + ".3", rCc1 + ".1"}, "USB_CC1", "wire"});
        out.connections.push_back({{jRef + ".4", rCc2 + ".1"}, "USB_CC2", "wire"});
        out.connections.push_back({{jRef + ".5"}, "USB_DP", interStyle});
        out.connections.push_back({{jRef + ".6"}, "USB_DM", interStyle});

        out.power_attachments.push_back({cHf + ".1", vinNet, false});
        out.power_attachments.push_back({dRef + ".2", gndNet, false});
        out.power_attachments.push_back({cBulk + ".2", gndNet, false});
        out.power_attachments.push_back({cHf + ".2", gndNet, false});
        out.power_attachments.push_back({rCc1 + ".2", gndNet, false});
        out.power_attachments.push_back({rCc2 + ".2", gndNet, false});
        out.power_attachments.push_back({jRef + ".2", gndNet, true});
        out.power_attachments.push_back({jRef + ".SH", gndNet, false});

        out.no_connect_pins.push_back(jRef + ".7");
        out.no_connect_pins.push_back(jRef + ".8");

        out.ok           = true;
        out.summary_note = "USB-C PD/ESD 输入模块 (" + jRef + ", 5.1k CC1/CC2 Rd, PESD5V0 TVS, USB_DP/DM 90Ω 差分)";
        return out;
    }

    if (kind == "buck_converter" || kind == "buck")
    {
        const double vTarget = std::clamp(spec.vout_target_v > 0.5 ? spec.vout_target_v : 3.3, 1.0, 24.0);
        const double vFb     = std::clamp(spec.vfb_ref_v > 0.2 ? spec.vfb_ref_v : 0.765, 0.4, 1.5);
        const double rBotK   = 10.0;
        const double rTopRaw = std::max(0.5, rBotK * ((vTarget / vFb) - 1.0));
        const double rTopK   = SnapToE24ResistorKohm(rTopRaw);
        const double achievedV = vFb * (1.0 + rTopK / rBotK);

        out.r_fb_top_kohm   = rTopK;
        out.r_fb_bot_kohm   = rBotK;
        out.achieved_vout_v = achievedV;

        const std::string uRef   = allocRef("U");
        const std::string cIn1   = allocRef("C");
        const std::string cIn2   = allocRef("C");
        const std::string rEn    = allocRef("R");
        const std::string cBst   = allocRef("C");
        const std::string lSw    = allocRef("L");
        const std::string rFbTop = allocRef("R");
        const std::string rFbBot = allocRef("R");
        const std::string cOut1  = allocRef("C");
        const std::string cOut2  = allocRef("C");

        const std::string icVal = spec.ic_part_name.empty() ? "TPS563201" : spec.ic_part_name;
        // Left input decoupling + EN pull-up
        addComp("C", cIn1, "10uF", "C_0805", bx + 2.54, by + 12.70, 270);
        addComp("C", cIn2, "100nF", "C_0603", bx + 15.24, by + 12.70, 270);
        addComp("R", rEn, "100k", "R_0603", bx + 25.40, by + 2.54, 270);
        // Core synchronous buck regulator
        addComp("TPS563201", uRef, icVal, "SOT-23-6", bx + 43.18, by + 10.16, 0);
        // Right switching loop: bootstrap cap, power inductor, feedback divider & output filter
        addComp("C", cBst, "100nF", "C_0603", bx + 63.50, by - 2.54, 0);
        addComp("L", lSw, "4.7uH", "L_0805", bx + 68.58, by + 10.16, 0);
        addComp("R", rFbTop, FormatKohmLabel(rTopK), "R_0603", bx + 78.74, by + 22.86, 270);
        addComp("R", rFbBot, FormatKohmLabel(rBotK), "R_0603", bx + 78.74, by + 38.10, 270);
        addComp("C", cOut1, "22uF", "C_0805", bx + 91.44, by + 20.32, 270);
        addComp("C", cOut2, "100nF", "C_0603", bx + 101.60, by + 20.32, 270);

        const std::string pfx = uRef + "_";
        out.connections.push_back({{cIn1 + ".1", cIn2 + ".1", rEn + ".1", uRef + ".3"}, vinNet, "wire"});
        out.connections.push_back({{rEn + ".2", uRef + ".5"}, pfx + "EN", "wire"});
        out.connections.push_back({{uRef + ".6", cBst + ".1"}, pfx + "BST", "wire"});
        out.connections.push_back({{uRef + ".2", cBst + ".2", lSw + ".1"}, pfx + "SW", "wire"});
        out.connections.push_back({{lSw + ".2", rFbTop + ".1", cOut1 + ".1", cOut2 + ".1"}, voutNet, "wire"});
        out.connections.push_back({{uRef + ".4", rFbTop + ".2", rFbBot + ".1"}, pfx + "FB", "wire"});

        out.power_attachments.push_back({cIn1 + ".1", vinNet, false});
        out.power_attachments.push_back({cOut2 + ".1", voutNet, true});
        out.power_attachments.push_back({cIn1 + ".2", gndNet, false});
        out.power_attachments.push_back({cIn2 + ".2", gndNet, false});
        out.power_attachments.push_back({uRef + ".1", gndNet, false});
        out.power_attachments.push_back({rFbBot + ".2", gndNet, false});
        out.power_attachments.push_back({cOut1 + ".2", gndNet, false});
        out.power_attachments.push_back({cOut2 + ".2", gndNet, false});

        char buf[160] = {};
        std::snprintf(buf, sizeof(buf),
                      "同步降压 Buck 电源 (%s: %s -> %s, 目标 %.2fV, E96 分压 %s/%s => 实算 %.3fV)",
                      uRef.c_str(), vinNet.c_str(), voutNet.c_str(), vTarget,
                      FormatKohmLabel(rTopK).c_str(), FormatKohmLabel(rBotK).c_str(), achievedV);
        out.ok           = true;
        out.summary_note = buf;
        return out;
    }

    if (kind == "boost_converter" || kind == "boost")
    {
        const double vTarget = std::clamp(spec.vout_target_v > 1.0 ? spec.vout_target_v : 12.0, 3.3, 28.0);
        const double vFb     = std::clamp(spec.vfb_ref_v > 0.2 ? spec.vfb_ref_v : 0.60, 0.4, 1.5);
        const double rBotK   = 10.0;
        const double rTopK   = SnapToE24ResistorKohm(std::max(1.0, rBotK * ((vTarget / vFb) - 1.0)));
        const double achievedV = vFb * (1.0 + rTopK / rBotK);

        out.r_fb_top_kohm   = rTopK;
        out.r_fb_bot_kohm   = rBotK;
        out.achieved_vout_v = achievedV;

        const std::string symName = spec.ic_part_name.empty() ? "MT3608_Boost" : spec.ic_part_name;
        SynthSymbolSpec boostSym;
        boostSym.name              = symName;
        boostSym.archetype         = "ic";
        boostSym.reference_prefix  = "U";
        boostSym.default_value     = symName;
        boostSym.default_footprint = "SOT-23-6";
        boostSym.description       = "2A 1.2MHz Step-Up Boost Converter";
        boostSym.pins              = {
            {"5", "IN", "power_in", "left"},
            {"4", "EN", "input", "left"},
            {"1", "SW", "power_out", "right"},
            {"3", "FB", "input", "right"},
            {"6", "NC", "no_connect", "right"},
            {"2", "GND", "power_in", "bottom"},
        };
        out.custom_symbols.push_back(boostSym);

        const std::string uRef   = allocRef("U");
        const std::string cIn    = allocRef("C");
        const std::string lBst   = allocRef("L");
        const std::string dSch   = allocRef("D");
        const std::string rFbTop = allocRef("R");
        const std::string rFbBot = allocRef("R");
        const std::string cOut   = allocRef("C");

        addComp("C", cIn, "10uF", "C_0805", bx + 5.08, by + 12.70, 270);
        addComp("L", lBst, "4.7uH", "L_0805", bx + 22.86, by + 2.54, 0);
        addComp(symName, uRef, symName, "SOT-23-6", bx + 43.18, by + 12.70, 0);
        addComp("D", dSch, "SS34", "D_SOD123", bx + 68.58, by + 2.54, 180);
        addComp("R", rFbTop, FormatKohmLabel(rTopK), "R_0603", bx + 78.74, by + 17.78, 270);
        addComp("R", rFbBot, FormatKohmLabel(rBotK), "R_0603", bx + 78.74, by + 33.02, 270);
        addComp("C", cOut, "22uF", "C_0805", bx + 93.98, by + 17.78, 270);

        const std::string pfx = uRef + "_";
        out.connections.push_back({{cIn + ".1", lBst + ".1", uRef + ".5", uRef + ".4"}, vinNet, "wire"});
        out.connections.push_back({{lBst + ".2", uRef + ".1", dSch + ".2"}, pfx + "SW", "wire"});
        out.connections.push_back({{dSch + ".1", rFbTop + ".1", cOut + ".1"}, voutNet, "wire"});
        out.connections.push_back({{uRef + ".3", rFbTop + ".2", rFbBot + ".1"}, pfx + "FB", "wire"});

        out.power_attachments.push_back({cIn + ".1", vinNet, false});
        out.power_attachments.push_back({cOut + ".1", voutNet, true});
        out.power_attachments.push_back({cIn + ".2", gndNet, false});
        out.power_attachments.push_back({uRef + ".2", gndNet, false});
        out.power_attachments.push_back({rFbBot + ".2", gndNet, false});
        out.power_attachments.push_back({cOut + ".2", gndNet, false});
        out.no_connect_pins.push_back(uRef + ".6");

        char buf[160] = {};
        std::snprintf(buf, sizeof(buf),
                      "升压 Boost 电源 (%s: %s -> %s, 目标 %.2fV, E96 分压 %s/%s => 实算 %.3fV)",
                      uRef.c_str(), vinNet.c_str(), voutNet.c_str(), vTarget,
                      FormatKohmLabel(rTopK).c_str(), FormatKohmLabel(rBotK).c_str(), achievedV);
        out.ok           = true;
        out.summary_note = buf;
        return out;
    }

    if (kind == "ldo_regulator" || kind == "ldo")
    {
        const std::string uRef  = allocRef("U");
        const std::string cIn   = allocRef("C");
        const std::string cOut  = allocRef("C");
        const std::string rLed  = allocRef("R");
        const std::string dLed  = allocRef("D");
        const std::string icVal = spec.ic_part_name.empty() ? "AMS1117-3.3" : spec.ic_part_name;

        addComp("C", cIn, "10uF", "C_0805", bx + 7.62, by + 12.70, 270);
        addComp("AMS1117-3.3", uRef, icVal, "SOT-223-3", bx + 33.02, by + 7.62, 0);
        addComp("C", cOut, "10uF", "C_0805", bx + 58.42, by + 12.70, 270);
        addComp("R", rLed, "1k", "R_0603", bx + 73.66, by + 7.62, 270);
        addComp("LED", dLed, "PWR_LED", "LED_0603", bx + 73.66, by + 22.86, 270);

        out.connections.push_back({{cIn + ".1", uRef + ".3"}, vinNet, "wire"});
        out.connections.push_back({{uRef + ".2", cOut + ".1", rLed + ".1"}, voutNet, "wire"});
        out.connections.push_back({{rLed + ".2", dLed + ".2"}, uRef + "_LED_A", "wire"});

        out.power_attachments.push_back({cIn + ".1", vinNet, false});
        out.power_attachments.push_back({cOut + ".1", voutNet, false});
        out.power_attachments.push_back({cIn + ".2", gndNet, false});
        out.power_attachments.push_back({uRef + ".1", gndNet, false});
        out.power_attachments.push_back({cOut + ".2", gndNet, false});
        out.power_attachments.push_back({dLed + ".1", gndNet, false});

        out.achieved_vout_v = spec.vout_target_v > 0.5 ? spec.vout_target_v : 3.3;
        out.ok              = true;
        out.summary_note    = "LDO 线性稳压与电源指示模块 (" + uRef + ": " + vinNet + " -> " + voutNet + ")";
        return out;
    }

    if (kind == "mcu_minimal_system" || kind == "mcu")
    {
        const std::string symName = spec.ic_part_name.empty() ? "STM32G031G8U6" : spec.ic_part_name;
        const std::string fpName  = "QFN-20-1EP_4x4mm_P0.5mm";
        const double      mhz     = std::clamp(spec.crystal_mhz > 1.0 ? spec.crystal_mhz : 8.0, 4.0, 48.0);

        SynthSymbolSpec mcuSym;
        mcuSym.name              = symName;
        mcuSym.archetype         = "ic";
        mcuSym.reference_prefix  = "U";
        mcuSym.default_value     = symName;
        mcuSym.default_footprint = fpName;
        mcuSym.description       = "ARM Cortex-M0+ MCU (QFN-20-1EP, HSE Crystal + SWD + USB)";
        mcuSym.pins              = {
            // Top power
            {"1", "VDD", "power_in", "top"},
            {"10", "VDDA", "power_in", "top"},
            // Left: Reset + Crystal + USB diff pair
            {"4", "NRST", "input", "left"},
            {"2", "OSC_IN", "input", "left"},
            {"3", "OSC_OUT", "output", "left"},
            {"11", "USB_DP", "bidirectional", "left"},
            {"12", "USB_DM", "bidirectional", "left"},
            // Right: SWD + Status LED + GPIO
            {"13", "SWDIO", "bidirectional", "right"},
            {"14", "SWCLK", "input", "right"},
            {"15", "PB0_LED", "output", "right"},
            {"6", "PA0", "bidirectional", "right"},
            {"7", "PA1", "bidirectional", "right"},
            {"8", "PA2", "bidirectional", "right"},
            {"9", "PA3", "bidirectional", "right"},
            // Bottom: Ground + unused GPIO
            {"5", "VSS", "power_in", "bottom"},
            {"21", "EP", "power_in", "bottom"},
            {"16", "PB1", "bidirectional", "bottom"},
            {"17", "PB2", "bidirectional", "bottom"},
            {"18", "PA8", "bidirectional", "bottom"},
            {"19", "PA9", "bidirectional", "bottom"},
            {"20", "PA10", "bidirectional", "bottom"},
        };
        out.custom_symbols.push_back(mcuSym);

        SynthFootprintSpec mcuFp;
        mcuFp.name               = fpName;
        mcuFp.package_type       = "qfn";
        mcuFp.pin_count          = 20;
        mcuFp.pitch_mm           = 0.50;
        mcuFp.body_width_mm      = 4.0;
        mcuFp.body_height_mm     = 4.0;
        mcuFp.exposed_pad_w_mm   = 2.2;
        mcuFp.exposed_pad_h_mm   = 2.2;
        mcuFp.exposed_pad_number = "21";
        out.custom_footprints.push_back(mcuFp);

        const std::string uRef   = allocRef("U");
        const std::string yRef   = allocRef("Y");
        const std::string cOsc1  = allocRef("C");
        const std::string cOsc2  = allocRef("C");
        const std::string rRst   = allocRef("R");
        const std::string cRst   = allocRef("C");
        const std::string cVdd1  = allocRef("C");
        const std::string cVdd2  = allocRef("C");
        const std::string jSwd   = allocRef("J");
        const std::string rLed   = allocRef("R");
        const std::string dLed   = allocRef("D");

        const std::string vddRail = voutNet;  // MCU typically powered from +3V3

        // Core MCU center
        addComp(symName, uRef, symName, fpName, bx + 53.34, by + 22.86, 0);
        // Top-left VDD/VDDA decoupling caps
        addComp("C", cVdd1, "100nF", "C_0402", bx + 22.86, by - 5.08, 270);
        addComp("C", cVdd2, "4.7uF", "C_0603", bx + 33.02, by - 5.08, 270);
        // Left NRST RC reset network
        addComp("R", rRst, "10k", "R_0603", bx + 12.70, by + 7.62, 270);
        addComp("C", cRst, "100nF", "C_0603", bx + 2.54, by + 20.32, 270);
        // Left HSE Crystal + matched 20pF load caps
        addComp("Crystal", yRef, FormatFreqMhzLabel(mhz), "Crystal_SMD_3225_2Pin", bx + 15.24, by + 35.56, 0);
        addComp("C", cOsc1, "20pF", "C_0402", bx + 7.62, by + 48.26, 270);
        addComp("C", cOsc2, "20pF", "C_0402", bx + 22.86, by + 48.26, 270);
        // Right SWD 1x4 debug header + PB0 status LED
        addComp("Conn_01x04", jSwd, "SWD_DBG", "PinHeader_1x04_P2.54mm_Vertical", bx + 99.06, by + 17.78, 0);
        addComp("R", rLed, "1k", "R_0603", bx + 83.82, by + 38.10, 0);
        addComp("LED", dLed, "RUN_LED", "LED_0603", bx + 99.06, by + 38.10, 180);

        out.connections.push_back({{uRef + ".1", uRef + ".10", cVdd1 + ".1", cVdd2 + ".1"}, vddRail, "wire"});
        out.connections.push_back({{uRef + ".4", rRst + ".2", cRst + ".1"}, "MCU_NRST", "wire"});
        out.connections.push_back({{uRef + ".2", yRef + ".1", cOsc1 + ".1"}, "OSC_IN", "wire"});
        out.connections.push_back({{uRef + ".3", yRef + ".2", cOsc2 + ".1"}, "OSC_OUT", "wire"});
        out.connections.push_back({{uRef + ".11"}, "USB_DP", interStyle});
        out.connections.push_back({{uRef + ".12"}, "USB_DM", interStyle});
        out.connections.push_back({{uRef + ".13", jSwd + ".2"}, "SWDIO", "wire"});
        out.connections.push_back({{uRef + ".14", jSwd + ".3"}, "SWCLK", "wire"});
        out.connections.push_back({{uRef + ".15", rLed + ".1"}, "MCU_LED", "wire"});
        out.connections.push_back({{rLed + ".2", dLed + ".2"}, "MCU_LED_A", "wire"});

        out.power_attachments.push_back({cVdd1 + ".1", vddRail, false});
        out.power_attachments.push_back({rRst + ".1", vddRail, false});
        out.power_attachments.push_back({jSwd + ".1", vddRail, false});
        out.power_attachments.push_back({cVdd1 + ".2", gndNet, false});
        out.power_attachments.push_back({cVdd2 + ".2", gndNet, false});
        out.power_attachments.push_back({cRst + ".2", gndNet, false});
        out.power_attachments.push_back({cOsc1 + ".2", gndNet, false});
        out.power_attachments.push_back({cOsc2 + ".2", gndNet, false});
        out.power_attachments.push_back({uRef + ".5", gndNet, false});
        out.power_attachments.push_back({uRef + ".21", gndNet, false});
        out.power_attachments.push_back({jSwd + ".4", gndNet, false});
        out.power_attachments.push_back({dLed + ".1", gndNet, false});

        for (const char* ncPin : {"6", "7", "8", "9", "16", "17", "18", "19", "20"})
        {
            out.no_connect_pins.push_back(uRef + "." + ncPin);
        }

        out.ok           = true;
        out.summary_note = "MCU 最小系统 (" + uRef + " " + symName + ", " + FormatFreqMhzLabel(mhz) +
                           " 晶振+20pF, NRST 复位, SWD 调试口 " + jSwd + ", 状态指示灯)";
        return out;
    }

    out.error = "未知模块模板类型: " + spec.module_kind +
                "（支持 usb_c_pd_esd | buck_converter | boost_converter | ldo_regulator | mcu_minimal_system）";
    return out;
}

}  // namespace lixteen::agent
