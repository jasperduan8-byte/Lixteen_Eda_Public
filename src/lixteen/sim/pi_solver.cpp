#include "lixteen/sim/pi_solver.h"
#include "lixteen/sim/ngspice_runner.h"
#include "lixteen/sim/sparse_solver.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <sstream>

namespace lixteen::sim
{
namespace
{

constexpr double kPi        = 3.14159265358979323846;
constexpr double kEps0      = 8.8541878128e-12;
constexpr double kRhoCu20   = 1.68e-8;     // Ohm * m at 20 C
constexpr double kAlphaCu   = 0.00393;     // 1/K

std::string StripSlashLower(std::string_view s)
{
    if (!s.empty() && s.front() == '/') s.remove_prefix(1);
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool NetMatch(std::string_view a, std::string_view b)
{
    return !a.empty() && !b.empty() && StripSlashLower(a) == StripSlashLower(b);
}

double DistPointToSeg(double px, double py, double x1, double y1, double x2, double y2)
{
    const double dx = x2 - x1;
    const double dy = y2 - y1;
    const double l2 = dx * dx + dy * dy;
    if (l2 < 1e-12) return std::hypot(px - x1, py - y1);
    const double t = std::clamp(((px - x1) * dx + (py - y1) * dy) / l2, 0.0, 1.0);
    return std::hypot(px - (x1 + t * dx), py - (y1 + t * dy));
}

bool ParseCapValueFarads(std::string_view valStr, double& outF)
{
    std::string s(valStr);
    std::string low;
    for (char ch : s) low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    // Extract first numeric token and unit suffix
    std::size_t pos = 0;
    while (pos < low.size() && !std::isdigit(static_cast<unsigned char>(low[pos])) && low[pos] != '.') ++pos;
    if (pos >= low.size()) return false;
    std::size_t end = pos;
    while (end < low.size() && (std::isdigit(static_cast<unsigned char>(low[end])) || low[end] == '.')) ++end;
    double num = 0.0;
    try { num = std::stod(low.substr(pos, end - pos)); } catch (...) { return false; }
    if (num <= 0.0) return false;
    const std::string rem = low.substr(end);
    if (rem.find("uf") != std::string::npos || rem.find("μf") != std::string::npos || rem.find("u") == 0)
    {
        outF = num * 1e-6;
        return true;
    }
    if (rem.find("nf") != std::string::npos || rem.find("n") == 0)
    {
        outF = num * 1e-9;
        return true;
    }
    if (rem.find("pf") != std::string::npos || rem.find("p") == 0)
    {
        outF = num * 1e-12;
        return true;
    }
    return false;
}

}  // namespace

double CopperResistivityOhmM(double temp_c) noexcept
{
    return kRhoCu20 * (1.0 + kAlphaCu * (temp_c - 20.0));
}

double ComputeViaBarrelResistanceOhm(double span_height_mm,
                                     double drill_mm,
                                     double plating_mm,
                                     double temp_c) noexcept
{
    const double hM    = std::max(0.03e-3, span_height_mm * 1e-3);
    const double dM    = std::max(0.075e-3, drill_mm * 1e-3);
    const double tPlM  = std::clamp(plating_mm * 1e-3, 10e-6, 0.45 * dM);
    const double areaM2 = kPi * tPlM * std::max(0.1 * dM, dM - tPlM);
    return CopperResistivityOhmM(temp_c) * hM / areaM2;
}

PiAnalysisResult RunPiAnalysis(const SimBoardSnapshot& boardIn, const PiAnalysisRequest& req)
{
    const auto t0 = std::chrono::steady_clock::now();
    PiAnalysisResult res;
    res.power_net         = req.power_net;
    res.nominal_voltage_v = std::max(0.3, req.nominal_voltage_v);
    res.copper_rho_ohm_m  = CopperResistivityOhmM(req.board_temp_c);

    SimBoardSnapshot board = boardIn;
    board.NormalizeStackupAndIndices();
    const int nCu = std::max(2, board.stackup.copper_layer_count);

    // ------------------------------------------------------------------------
    // 1. Multi-Layer (2..32L) 2.5D Finite-Volume Copper Grid Assembly
    // ------------------------------------------------------------------------
    const double minX = board.min_x_mm;
    const double minY = board.min_y_mm;
    const double maxX = std::max(minX + 2.0, board.max_x_mm);
    const double maxY = std::max(minY + 2.0, board.max_y_mm);
    const int    nx   = std::clamp(req.grid_nx, 10, 96);
    const int    ny   = std::clamp(req.grid_ny, 8, 80);
    const double dxMm = (maxX - minX) / static_cast<double>(nx);
    const double dyMm = (maxY - minY) / static_cast<double>(ny);
    const double dxM  = dxMm * 1e-3;
    const double dyM  = dyMm * 1e-3;

    // Identify which copper layers carry this power net (zones, tracks, or pads)
    std::vector<bool> layerHasNet(static_cast<std::size_t>(nCu), false);
    std::vector<const SimZonePolygon*> railZones;
    std::vector<const SimTrackSeg*>    railTracks;
    std::vector<const SimPad*>         railPads;
    std::vector<const SimVia*>         railVias;

    for (const auto& z : board.zones)
    {
        if (z.is_filled && NetMatch(z.net_name, req.power_net))
        {
            railZones.push_back(&z);
            layerHasNet[static_cast<std::size_t>(std::clamp(z.cu_layer_idx, 0, nCu - 1))] = true;
        }
    }
    for (const auto& t : board.tracks)
    {
        if (NetMatch(t.net_name, req.power_net))
        {
            railTracks.push_back(&t);
            layerHasNet[static_cast<std::size_t>(std::clamp(t.cu_layer_idx, 0, nCu - 1))] = true;
        }
    }
    for (const auto& p : board.pads)
    {
        if (NetMatch(p.net_name, req.power_net))
        {
            railPads.push_back(&p);
            for (int l : p.cu_layer_indices)
            {
                if (l >= 0 && l < nCu) layerHasNet[static_cast<std::size_t>(l)] = true;
            }
            if (p.cu_layer_indices.empty()) layerHasNet[0] = true;
        }
    }
    for (const auto& v : board.vias)
    {
        if (NetMatch(v.net_name, req.power_net))
        {
            railVias.push_back(&v);
        }
    }

    std::vector<int> activeCuLayers;
    for (int l = 0; l < nCu; ++l)
    {
        if (layerHasNet[static_cast<std::size_t>(l)]) activeCuLayers.push_back(l);
    }
    if (activeCuLayers.empty())
    {
        res.error = "目标电源网络 '" + req.power_net + "' 未找到覆铜/走线/焊盘几何体";
        return res;
    }

    std::map<int, int> cuToActiveIdx;
    for (int i = 0; i < static_cast<int>(activeCuLayers.size()); ++i)
    {
        cuToActiveIdx[activeCuLayers[static_cast<std::size_t>(i)]] = i;
    }
    const int nAct = static_cast<int>(activeCuLayers.size());

    // Rasterize active copper cells per active layer (storing effective copper width fraction [0..1])
    const std::size_t stride = static_cast<std::size_t>(nx * ny);
    std::vector<double> cellCuFill(static_cast<std::size_t>(nAct) * stride, 0.0);

    auto cellIndex = [&](int ai, int ix, int iy) -> std::size_t
    {
        return static_cast<std::size_t>(ai) * stride + static_cast<std::size_t>(iy * nx + ix);
    };
    auto cellCenterX = [&](int ix) -> double { return minX + (ix + 0.5) * dxMm; };
    auto cellCenterY = [&](int iy) -> double { return minY + (iy + 0.5) * dyMm; };
    auto toIx = [&](double x) -> int { return std::clamp(static_cast<int>(std::floor((x - minX) / dxMm)), 0, nx - 1); };
    auto toIy = [&](double y) -> int { return std::clamp(static_cast<int>(std::floor((y - minY) / dyMm)), 0, ny - 1); };

    // 1a. Mark solid copper zones (fill = 1.0)
    for (const auto* z : railZones)
    {
        const auto it = cuToActiveIdx.find(z->cu_layer_idx);
        if (it == cuToActiveIdx.end()) continue;
        const int ai = it->second;
        const int ix0 = toIx(z->min_x_mm), ix1 = toIx(z->max_x_mm);
        const int iy0 = toIy(z->min_y_mm), iy1 = toIy(z->max_y_mm);
        for (int iy = iy0; iy <= iy1; ++iy)
        {
            const double cy = cellCenterY(iy);
            for (int ix = ix0; ix <= ix1; ++ix)
            {
                const double cx = cellCenterX(ix);
                if (cx >= z->min_x_mm - 0.5 * dxMm && cx <= z->max_x_mm + 0.5 * dxMm &&
                    cy >= z->min_y_mm - 0.5 * dyMm && cy <= z->max_y_mm + 0.5 * dyMm)
                {
                    cellCuFill[cellIndex(ai, ix, iy)] = 1.0;
                }
            }
        }
    }

    // 1b. Mark routed tracks (effective fill = min(1.0, track_width / cell_pitch) so narrow tracks keep exact R = rho*L/(w*t)!)
    for (const auto* tr : railTracks)
    {
        const auto it = cuToActiveIdx.find(tr->cu_layer_idx);
        if (it == cuToActiveIdx.end()) continue;
        const int ai = it->second;
        const double halfW = 0.5 * std::max(0.08, tr->width_mm);
        const double reach = halfW + 0.55 * std::hypot(dxMm, dyMm);
        const int ix0 = toIx(std::min(tr->x1_mm, tr->x2_mm) - reach);
        const int ix1 = toIx(std::max(tr->x1_mm, tr->x2_mm) + reach);
        const int iy0 = toIy(std::min(tr->y1_mm, tr->y2_mm) - reach);
        const int iy1 = toIy(std::max(tr->y1_mm, tr->y2_mm) + reach);
        const double trackFill = std::clamp(tr->width_mm / std::min(dxMm, dyMm), 0.10, 1.0);
        for (int iy = iy0; iy <= iy1; ++iy)
        {
            const double cy = cellCenterY(iy);
            for (int ix = ix0; ix <= ix1; ++ix)
            {
                const double cx = cellCenterX(ix);
                if (DistPointToSeg(cx, cy, tr->x1_mm, tr->y1_mm, tr->x2_mm, tr->y2_mm) <= halfW + 0.52 * std::min(dxMm, dyMm))
                {
                    double& f = cellCuFill[cellIndex(ai, ix, iy)];
                    f = std::max(f, trackFill);
                }
            }
        }
    }

    // 1c. Mark rail pads & power via cells (ensuring every via anchors copper across all pierced layers)
    for (const auto* pd : railPads)
    {
        std::vector<int> ls = pd->cu_layer_indices;
        if (ls.empty()) ls.push_back(0);
        for (int l : ls)
        {
            const auto it = cuToActiveIdx.find(l);
            if (it == cuToActiveIdx.end()) continue;
            const int ai = it->second;
            const int ix = toIx(pd->x_mm);
            const int iy = toIy(pd->y_mm);
            cellCuFill[cellIndex(ai, ix, iy)] = std::max(cellCuFill[cellIndex(ai, ix, iy)], 1.0);
        }
    }
    for (const auto* v : railVias)
    {
        const int ix = toIx(v->x_mm);
        const int iy = toIy(v->y_mm);
        for (int ai = 0; ai < nAct; ++ai)
        {
            const int cuIdx = activeCuLayers[static_cast<std::size_t>(ai)];
            if (cuIdx < v->top_cu_idx || cuIdx > v->bot_cu_idx) continue;
            cellCuFill[cellIndex(ai, ix, iy)] = std::max(cellCuFill[cellIndex(ai, ix, iy)], 0.85);
        }
    }

    // Assign compact unknown IDs to all active copper cells
    std::vector<int> nodeOfCell(static_cast<std::size_t>(nAct) * stride, -1);
    int numUnknowns = 0;
    for (std::size_t idx = 0; idx < cellCuFill.size(); ++idx)
    {
        if (cellCuFill[idx] > 0.0)
        {
            nodeOfCell[idx] = numUnknowns++;
        }
    }
    if (numUnknowns == 0)
    {
        res.error = "电源网格无有效铜箔单元";
        return res;
    }

    SpdSparseSystem sys(numUnknowns);
    std::vector<std::vector<int>> adj(static_cast<std::size_t>(numUnknowns));
    auto addEdge = [&](int u, int v, double g)
    {
        sys.AddConductance(u, v, g);
        adj[static_cast<std::size_t>(u)].push_back(v);
        adj[static_cast<std::size_t>(v)].push_back(u);
    };
    const double rho = res.copper_rho_ohm_m;

    // 1d. Horizontal in-plane FVM sheet conductances G = (t_cu / rho) * (cross_width / pitch)
    for (int ai = 0; ai < nAct; ++ai)
    {
        const int cuIdx = activeCuLayers[static_cast<std::size_t>(ai)];
        const double tCuM = std::max(5e-6, board.stackup.copper_layers[static_cast<std::size_t>(cuIdx)].thickness_mm * 1e-3);
        const double sigmaSheet = tCuM / rho;  // Siemens per square (1 / R_sq)

        for (int iy = 0; iy < ny; ++iy)
        {
            for (int ix = 0; ix < nx; ++ix)
            {
                const int u = nodeOfCell[cellIndex(ai, ix, iy)];
                if (u < 0) continue;
                const double fu = cellCuFill[cellIndex(ai, ix, iy)];

                if (ix + 1 < nx)
                {
                    const int v = nodeOfCell[cellIndex(ai, ix + 1, iy)];
                    if (v >= 0)
                    {
                        const double fv = cellCuFill[cellIndex(ai, ix + 1, iy)];
                        const double fEff = 2.0 * fu * fv / std::max(1e-9, fu + fv);
                        const double gX   = sigmaSheet * (dyM * fEff) / dxM;
                        addEdge(u, v, gX);
                    }
                }
                if (iy + 1 < ny)
                {
                    const int v = nodeOfCell[cellIndex(ai, ix, iy + 1)];
                    if (v >= 0)
                    {
                        const double fv = cellCuFill[cellIndex(ai, ix, iy + 1)];
                        const double fEff = 2.0 * fu * fv / std::max(1e-9, fu + fv);
                        const double gY   = sigmaSheet * (dxM * fEff) / dyM;
                        addEdge(u, v, gY);
                    }
                }
            }
        }
    }

    // 1e. Vertical inter-layer via barrel conductances (honoring exact Through/Blind/Buried/Microvia spans!)
    struct ViaBranch
    {
        const SimVia* via;
        int           node_a;
        int           node_b;
        double        g_siemens;
        double        r_ohm;
    };
    std::vector<ViaBranch> viaBranches;

    for (const auto* v : railVias)
    {
        const int ix = toIx(v->x_mm);
        const int iy = toIy(v->y_mm);
        std::vector<std::pair<int, int>> piercedNodes;  // (cuIdx, unknownId)
        for (int ai = 0; ai < nAct; ++ai)
        {
            const int cuIdx = activeCuLayers[static_cast<std::size_t>(ai)];
            if (cuIdx < v->top_cu_idx || cuIdx > v->bot_cu_idx) continue;
            const int u = nodeOfCell[cellIndex(ai, ix, iy)];
            if (u >= 0) piercedNodes.emplace_back(cuIdx, u);
        }
        for (std::size_t k = 0; k + 1 < piercedNodes.size(); ++k)
        {
            const double spanH = ComputeLayerToLayerDistanceMm(board.stackup, piercedNodes[k].first, piercedNodes[k + 1].first);
            const double rVia  = ComputeViaBarrelResistanceOhm(spanH, v->drill_mm, v->plating_mm, req.board_temp_c);
            const double gVia  = 1.0 / std::max(1e-6, rVia);
            addEdge(piercedNodes[k].second, piercedNodes[k + 1].second, gVia);
            viaBranches.push_back({v, piercedNodes[k].second, piercedNodes[k + 1].second, gVia, rVia});
        }
    }
    // Also connect THT pads across all active rail layers
    for (const auto* pd : railPads)
    {
        if (!pd->is_tht) continue;
        const int ix = toIx(pd->x_mm);
        const int iy = toIy(pd->y_mm);
        std::vector<std::pair<int, int>> pierced;
        for (int ai = 0; ai < nAct; ++ai)
        {
            const int u = nodeOfCell[cellIndex(ai, ix, iy)];
            if (u >= 0) pierced.emplace_back(activeCuLayers[static_cast<std::size_t>(ai)], u);
        }
        for (std::size_t k = 0; k + 1 < pierced.size(); ++k)
        {
            const double spanH = ComputeLayerToLayerDistanceMm(board.stackup, pierced[k].first, pierced[k + 1].first);
            const double rPth  = ComputeViaBarrelResistanceOhm(spanH, std::max(0.5, pd->drill_mm), 0.025, req.board_temp_c);
            addEdge(pierced[k].second, pierced[k + 1].second, 1.0 / std::max(1e-6, rPth));
        }
    }

    // Helper: find nearest active node to (x, y) on preferred layer (optionally constrained to a reachability mask)
    auto findNearestNode = [&](double x, double y, int prefCuIdx,
                               const std::vector<std::uint8_t>* reqReachable = nullptr) -> int
    {
        int bestNode = -1;
        double bestD = 1e18;
        for (int ai = 0; ai < nAct; ++ai)
        {
            const int cuIdx = activeCuLayers[static_cast<std::size_t>(ai)];
            const double layerPen = (prefCuIdx >= 0 && cuIdx != prefCuIdx) ? 0.5 : 0.0;
            for (int iy = 0; iy < ny; ++iy)
            {
                for (int ix = 0; ix < nx; ++ix)
                {
                    const int u = nodeOfCell[cellIndex(ai, ix, iy)];
                    if (u < 0) continue;
                    if (reqReachable && !(*reqReachable)[static_cast<std::size_t>(u)]) continue;
                    const double d = std::hypot(cellCenterX(ix) - x, cellCenterY(iy) - y) + layerPen;
                    if (d < bestD)
                    {
                        bestD    = d;
                        bestNode = u;
                    }
                }
            }
        }
        return bestNode;
    };

    // 1f. Identify ALL VRM source node(s) belonging to vrmRef (Dirichlet V = V_nom) and load sink currents
    std::vector<int> vrmNodes;
    std::string vrmRef = req.vrm_source_ref;
    if (!vrmRef.empty())
    {
        for (const auto* pd : railPads)
        {
            if (pd->ref == vrmRef)
            {
                const int prefCu = pd->cu_layer_indices.empty() ? 0 : pd->cu_layer_indices.front();
                const int nd = findNearestNode(pd->x_mm, pd->y_mm, prefCu);
                if (nd >= 0) vrmNodes.push_back(nd);
            }
        }
    }
    if (vrmNodes.empty())
    {
        // Auto-select power source component: prefer U1/L1/J1 (buck/LDO/connector)
        const SimPad* srcPad = nullptr;
        for (const auto* pd : railPads)
        {
            if (!pd->ref.empty() && (pd->ref[0] == 'L' || pd->ref[0] == 'J' || pd->ref == "U1"))
            {
                srcPad = pd;
                break;
            }
        }
        if (!srcPad && !railPads.empty()) srcPad = railPads.front();
        if (srcPad)
        {
            vrmRef = srcPad->ref;
            for (const auto* pd : railPads)
            {
                if (pd->ref == vrmRef)
                {
                    const int prefCu = pd->cu_layer_indices.empty() ? 0 : pd->cu_layer_indices.front();
                    const int nd = findNearestNode(pd->x_mm, pd->y_mm, prefCu);
                    if (nd >= 0) vrmNodes.push_back(nd);
                }
            }
        }
        else
        {
            vrmNodes.push_back(0);
        }
    }
    for (int vn : vrmNodes)
    {
        sys.PinDirichlet(vn, res.nominal_voltage_v);
    }

    // BFS from all VRM Dirichlet nodes to determine the physically connected copper domain
    // (prevents coarse-grid pad-to-via offsets from injecting load current into floating islands!)
    std::vector<std::uint8_t> reachable(static_cast<std::size_t>(numUnknowns), 0);
    {
        std::queue<int> q;
        for (int vn : vrmNodes)
        {
            if (vn >= 0 && vn < numUnknowns && !reachable[static_cast<std::size_t>(vn)])
            {
                reachable[static_cast<std::size_t>(vn)] = 1;
                q.push(vn);
            }
        }
        while (!q.empty())
        {
            const int u = q.front();
            q.pop();
            for (int nb : adj[static_cast<std::size_t>(u)])
            {
                if (!reachable[static_cast<std::size_t>(nb)])
                {
                    reachable[static_cast<std::size_t>(nb)] = 1;
                    q.push(nb);
                }
            }
        }
        // If the chosen VRM pad landed on a tiny isolated 1-cell SMD pad (e.g., thermal relief smaller than dxMm),
        // bridge it to the largest connected copper component (typically the power plane) via its nearest copper neighbor.
        int reachCount = 0;
        for (auto f : reachable) reachCount += f;
        if (reachCount < std::max(4, numUnknowns / 4))
        {
            // Find the largest connected component in the copper graph
            std::vector<int> compId(static_cast<std::size_t>(numUnknowns), -1);
            int bestComp = -1, bestSize = 0, curComp = 0;
            for (int i = 0; i < numUnknowns; ++i)
            {
                if (compId[static_cast<std::size_t>(i)] >= 0) continue;
                int sz = 0;
                std::queue<int> cq;
                compId[static_cast<std::size_t>(i)] = curComp;
                cq.push(i);
                while (!cq.empty())
                {
                    int u = cq.front(); cq.pop(); ++sz;
                    for (int nb : adj[static_cast<std::size_t>(u)])
                    {
                        if (compId[static_cast<std::size_t>(nb)] < 0)
                        {
                            compId[static_cast<std::size_t>(nb)] = curComp;
                            cq.push(nb);
                        }
                    }
                }
                if (sz > bestSize) { bestSize = sz; bestComp = curComp; }
                ++curComp;
            }
            if (bestComp >= 0 && bestSize > reachCount)
            {
                std::vector<std::uint8_t> mainMask(static_cast<std::size_t>(numUnknowns), 0);
                for (int i = 0; i < numUnknowns; ++i)
                    if (compId[static_cast<std::size_t>(i)] == bestComp) mainMask[static_cast<std::size_t>(i)] = 1;
                double vrmX = 0.5 * (minX + maxX), vrmY = 0.5 * (minY + maxY);
                for (const auto* pd : railPads)
                {
                    if (pd->ref == vrmRef) { vrmX = pd->x_mm; vrmY = pd->y_mm; break; }
                }
                const int planeVrm = findNearestNode(vrmX, vrmY, -1, &mainMask);
                if (planeVrm >= 0)
                {
                    vrmNodes.push_back(planeVrm);
                    sys.PinDirichlet(planeVrm, res.nominal_voltage_v);
                    for (int i = 0; i < numUnknowns; ++i)
                        if (mainMask[static_cast<std::size_t>(i)]) reachable[static_cast<std::size_t>(i)] = 1;
                }
            }
        }
    }

    std::vector<PiLoadSinkSpec> sinks = req.explicit_sinks;
    if (sinks.empty())
    {
        // Distribute total_load_a across non-VRM IC/connector pads (or farthest rail pad)
        std::vector<const SimPad*> loadPads;
        for (const auto* pd : railPads)
        {
            if (pd->ref == vrmRef) continue;
            if (!pd->ref.empty() && (pd->ref[0] == 'U' || pd->ref[0] == 'J'))
            {
                loadPads.push_back(pd);
            }
        }
        if (loadPads.empty())
        {
            for (const auto* pd : railPads)
            {
                if (pd->ref != vrmRef) loadPads.push_back(pd);
            }
        }
        if (!loadPads.empty())
        {
            const double iEach = std::max(0.05, req.total_load_a) / static_cast<double>(loadPads.size());
            for (const auto* pd : loadPads)
            {
                sinks.push_back({pd->ref, pd->x_mm, pd->y_mm,
                                 pd->cu_layer_indices.empty() ? 0 : pd->cu_layer_indices.front(), iEach});
            }
        }
        else
        {
            // Fallback: place load at opposite corner of active copper
            sinks.push_back({"LOAD", maxX - dxMm, maxY - dyMm, activeCuLayers.front(), std::max(0.1, req.total_load_a)});
        }
    }

    std::vector<int> sinkNodes;
    sinkNodes.reserve(sinks.size());
    for (const auto& sk : sinks)
    {
        int sn = findNearestNode(sk.x_mm, sk.y_mm, sk.cu_layer_idx, &reachable);
        const bool isVrmNode = std::find(vrmNodes.begin(), vrmNodes.end(), sn) != vrmNodes.end();
        if (sn < 0 || isVrmNode)
        {
            // Pick another reachable non-VRM node closest to sink
            int fallback = -1;
            double bestD = 1e18;
            for (int ai = 0; ai < nAct; ++ai)
            {
                for (int iy = 0; iy < ny; ++iy)
                {
                    for (int ix = 0; ix < nx; ++ix)
                    {
                        const int u = nodeOfCell[cellIndex(ai, ix, iy)];
                        if (u < 0 || !reachable[static_cast<std::size_t>(u)]) continue;
                        if (std::find(vrmNodes.begin(), vrmNodes.end(), u) != vrmNodes.end()) continue;
                        const double d = std::hypot(cellCenterX(ix) - sk.x_mm, cellCenterY(iy) - sk.y_mm);
                        if (d < bestD) { bestD = d; fallback = u; }
                    }
                }
            }
            sn = (fallback >= 0) ? fallback : (vrmNodes.empty() ? 0 : vrmNodes.front());
        }
        sys.AddRhs(sn, -std::abs(sk.current_a));  // Outgoing load current
        res.total_current_a += std::abs(sk.current_a);
        sinkNodes.push_back(sn);
    }

    // 1g. Solve sparse linear system G * V = I via SSOR-PCG!
    const auto sol = sys.SolvePcg(1e-10, 8000, 1.35);
    res.dcir_unknowns   = numUnknowns;
    res.dcir_iterations = sol.iterations;
    res.dcir_residual   = sol.relative_residual;
    if (!sol.converged)
    {
        res.error = "DCIR 稀疏线性求解未收敛: " + sol.error;
        return res;
    }

    // Extract sink voltages & worst IR drop (restricted strictly to VRM-reachable copper)
    double minV = res.nominal_voltage_v;
    for (std::size_t i = 0; i < sinks.size(); ++i)
    {
        const double v = sol.x[static_cast<std::size_t>(sinkNodes[i])];
        const double dropMv = std::max(0.0, (res.nominal_voltage_v - v) * 1000.0);
        const double dropPct = (dropMv / 1000.0) / res.nominal_voltage_v * 100.0;
        minV = std::min(minV, v);
        res.sink_reports.push_back({sinks[i].ref, sinks[i].x_mm, sinks[i].y_mm, sinks[i].current_a, v, dropMv, dropPct});
    }
    for (int u = 0; u < numUnknowns; ++u)
    {
        if (!reachable[static_cast<std::size_t>(u)]) continue;
        const double v = sol.x[static_cast<std::size_t>(u)];
        if (v < minV) minV = v;
    }
    res.min_voltage_v       = minV;
    res.max_ir_drop_mv      = std::max(0.0, (res.nominal_voltage_v - minV) * 1000.0);
    res.max_ir_drop_pct     = (res.max_ir_drop_mv / 1000.0) / res.nominal_voltage_v * 100.0;
    res.effective_dc_r_mohm = (res.total_current_a > 1e-6) ? (res.max_ir_drop_mv / res.total_current_a) : 0.0;

    // Extract via branch currents & overload hotspots
    std::map<const SimVia*, double> viaMaxCur;
    std::map<const SimVia*, double> viaMinR;
    for (const auto& vb : viaBranches)
    {
        const double iv = std::abs(sol.x[static_cast<std::size_t>(vb.node_a)] - sol.x[static_cast<std::size_t>(vb.node_b)]) * vb.g_siemens;
        viaMaxCur[vb.via] = std::max(viaMaxCur[vb.via], iv);
        viaMinR[vb.via]   = (viaMinR.count(vb.via) == 0) ? vb.r_ohm : std::min(viaMinR[vb.via], vb.r_ohm);
    }
    for (const auto& [vPtr, curA] : viaMaxCur)
    {
        const double limA = (vPtr->via_type == "microvia") ? std::min(req.via_current_limit_a, 0.55) : req.via_current_limit_a;
        const bool   over = (curA > limA);
        if (over) ++res.overloaded_via_count;
        res.via_reports.push_back({
            vPtr->x_mm, vPtr->y_mm, vPtr->via_type, vPtr->top_layer, vPtr->bot_layer,
            curA, limA, viaMinR[vPtr] * 1000.0, over,
        });
    }

    // Build 2D worst-across-layers IR Drop (mV) and Current Density (A/mm²) Heatmaps
    auto initHm = [&](HeatmapGrid2D& hm, const std::string& unit, const std::string& title, const std::string& cmap)
    {
        hm.nx = nx; hm.ny = ny;
        hm.min_x_mm = minX; hm.min_y_mm = minY;
        hm.max_x_mm = maxX; hm.max_y_mm = maxY;
        hm.values.assign(stride, 0.0);
        hm.mask.assign(stride, 0);
        hm.unit = unit;
        hm.title = title;
        hm.layer_name = lixteen::pcb::CopperLayerDisplayName(board.stackup, activeCuLayers.front());
        hm.colormap = cmap;
    };
    initHm(res.ir_drop_heatmap_mv, "mV", "DCIR 压降云图 (" + req.power_net + ")", "turbo");
    initHm(res.current_density_heatmap, "A/mm²", "铜箔电流密度云图 (" + req.power_net + ")", "inferno");

    double maxJ = 0.0;
    for (int iy = 0; iy < ny; ++iy)
    {
        for (int ix = 0; ix < nx; ++ix)
        {
            const std::size_t c2d = static_cast<std::size_t>(iy * nx + ix);
            double cellDropMv = 0.0;
            double cellJ      = 0.0;
            bool   hasCopper  = false;

            for (int ai = 0; ai < nAct; ++ai)
            {
                const int u = nodeOfCell[cellIndex(ai, ix, iy)];
                if (u < 0 || !reachable[static_cast<std::size_t>(u)]) continue;
                hasCopper = true;
                const double vu = sol.x[static_cast<std::size_t>(u)];
                cellDropMv = std::max(cellDropMv, std::max(0.0, (res.nominal_voltage_v - vu) * 1000.0));

                // Electric field |grad V| -> J = |E| / rho (A/m² -> *1e-6 A/mm²)
                double ex = 0.0, ey = 0.0;
                const int uR = (ix + 1 < nx) ? nodeOfCell[cellIndex(ai, ix + 1, iy)] : -1;
                const int uL = (ix > 0) ? nodeOfCell[cellIndex(ai, ix - 1, iy)] : -1;
                const int uD = (iy + 1 < ny) ? nodeOfCell[cellIndex(ai, ix, iy + 1)] : -1;
                const int uU = (iy > 0) ? nodeOfCell[cellIndex(ai, ix, iy - 1)] : -1;
                if (uR >= 0 && reachable[static_cast<std::size_t>(uR)])
                    ex = (vu - sol.x[static_cast<std::size_t>(uR)]) / dxM;
                else if (uL >= 0 && reachable[static_cast<std::size_t>(uL)])
                    ex = (sol.x[static_cast<std::size_t>(uL)] - vu) / dxM;

                if (uD >= 0 && reachable[static_cast<std::size_t>(uD)])
                    ey = (vu - sol.x[static_cast<std::size_t>(uD)]) / dyM;
                else if (uU >= 0 && reachable[static_cast<std::size_t>(uU)])
                    ey = (sol.x[static_cast<std::size_t>(uU)] - vu) / dyM;

                const double jAmm2 = (std::hypot(ex, ey) / rho) * 1e-6;
                cellJ = std::max(cellJ, jAmm2);
            }
            if (hasCopper)
            {
                res.ir_drop_heatmap_mv.mask[c2d]       = 1;
                res.ir_drop_heatmap_mv.values[c2d]     = cellDropMv;
                res.current_density_heatmap.mask[c2d]  = 1;
                res.current_density_heatmap.values[c2d] = cellJ;
                maxJ = std::max(maxJ, cellJ);
            }
        }
    }
    res.max_current_density_a_mm2     = maxJ;
    res.ir_drop_heatmap_mv.min_val    = 0.0;
    res.ir_drop_heatmap_mv.max_val    = std::max(0.1, res.max_ir_drop_mv);
    res.current_density_heatmap.min_val = 0.0;
    res.current_density_heatmap.max_val = std::max(0.1, maxJ);

    // ------------------------------------------------------------------------
    // 2. REAL Ngspice AC PDN Impedance Z_PDN(f) Sweep
    // ------------------------------------------------------------------------
    res.z_target_ohm = (res.nominal_voltage_v * (req.max_ripple_pct / 100.0)) / std::max(0.05, req.transient_step_a);

    // Estimate real parallel-plate inter-plane capacitance between power zone and nearest GND plane
    double planeCapF = 0.0;
    for (const auto* pz : railZones)
    {
        for (const auto& gz : board.zones)
        {
            if (!gz.is_filled || !NetMatch(gz.net_name, req.return_net)) continue;
            const double ox = std::max(0.0, std::min(pz->max_x_mm, gz.max_x_mm) - std::max(pz->min_x_mm, gz.min_x_mm));
            const double oy = std::max(0.0, std::min(pz->max_y_mm, gz.max_y_mm) - std::max(pz->min_y_mm, gz.min_y_mm));
            const double areaM2 = (ox * oy) * 1e-6;
            if (areaM2 <= 1e-8) continue;
            const double hM = std::max(0.04e-3, ComputeLayerToLayerDistanceMm(board.stackup, pz->cu_layer_idx, gz.cu_layer_idx) * 1e-3);
            const double er = 4.2;
            planeCapF += kEps0 * er * areaM2 / hM;
        }
    }
    res.plane_cap_nf = planeCapF * 1e9;

    std::vector<PiDecapSpec> decaps = req.explicit_decaps;
    if (decaps.empty())
    {
        // Auto-extract capacitors connected to target power_net from footprints + pads
        std::set<std::string> railRefs;
        for (const auto* pd : railPads) railRefs.insert(pd->ref);
        for (const auto& fp : board.footprints)
        {
            if (railRefs.count(fp.ref) == 0) continue;
            if (fp.decap_c_f > 0.0)
            {
                decaps.push_back({fp.ref, fp.decap_c_f, fp.decap_esr_ohm, fp.decap_esl_h, 0.35e-9});
                continue;
            }
            if (!fp.ref.empty() && (fp.ref[0] == 'C' || fp.ref[0] == 'c'))
            {
                double cF = 0.0;
                if (ParseCapValueFarads(fp.value, cF))
                {
                    const double esr = (cF >= 4e-6) ? 0.015 : ((cF >= 0.5e-6) ? 0.025 : 0.045);
                    const double esl = (cF >= 4e-6) ? 0.65e-9 : 0.42e-9;
                    decaps.push_back({fp.ref, cF, esr, esl, 0.35e-9});
                }
            }
        }
    }
    res.decap_count = static_cast<int>(decaps.size());

    {
        std::ostringstream oss;
        oss << "* Lixteen M9.4 Real Ngspice AC PDN Impedance Sweep (" << req.power_net << ")\n";
        oss << "Iexc pdn_bus 0 DC 0 AC 1.0\n";
        // VRM source branch (R_vrm + L_vrm + board spreading R_dc)
        const double rBulk = std::max(1e-3, req.vrm_r_ohm + 0.5 * (res.effective_dc_r_mohm * 1e-3));
        oss << "Rvrm pdn_bus n_vrm " << std::scientific << std::setprecision(5) << rBulk << "\n";
        oss << "Lvrm n_vrm 0 " << std::max(0.5e-9, req.vrm_l_nh * 1e-9) << "\n";

        if (planeCapF > 1e-13)
        {
            oss << "Cplane pdn_bus n_pl " << planeCapF << "\n";
            oss << "Rplane n_pl 0 0.015\n";
        }
        for (std::size_t i = 0; i < decaps.size(); ++i)
        {
            const auto& dc = decaps[i];
            const std::string n1 = "ndc_r_" + std::to_string(i);
            const std::string n2 = "ndc_l_" + std::to_string(i);
            oss << "Rdc_" << i << " pdn_bus " << n1 << " " << std::max(1e-4, dc.esr_ohm) << "\n";
            oss << "Ldc_" << i << " " << n1 << " " << n2 << " " << std::max(1e-12, dc.esl_h + dc.mount_l_h) << "\n";
            oss << "Cdc_" << i << " " << n2 << " 0 " << std::max(1e-13, dc.c_f) << "\n";
        }
        oss << ".ac dec 40 " << std::max(1e2, req.f_min_hz) << " " << std::max(1e6, req.f_max_hz) << "\n";
        oss << ".end\n";

        const auto run = RunNgspiceNetlist(oss.str(), {"run"}, {"frequency", "v(pdn_bus)"});
        if (run.ok)
        {
            res.solver_engine = "CSR SSOR-PCG + Ngspice (" + run.ngspice_version + ")";
            const auto itF = run.vectors.find("frequency");
            const auto itV = run.vectors.find("v(pdn_bus)");
            if (itF != run.vectors.end() && itV != run.vectors.end())
            {
                const std::size_t nPts = std::min(itF->second.real_values.size(), itV->second.complex_values.size());
                for (std::size_t i = 0; i < nPts; ++i)
                {
                    const double fHz = itF->second.real_values[i];
                    const double zMag = std::abs(itV->second.complex_values[i]);
                    res.pdn_freqs_hz.push_back(fHz);
                    res.pdn_z_ohm.push_back(zMag);
                    if (fHz <= 300e6 && zMag > res.z_peak_ohm)
                    {
                        res.z_peak_ohm      = zMag;
                        res.z_peak_freq_mhz = fHz * 1e-6;
                    }
                }
                res.pdn_meets_target = (res.z_peak_ohm <= res.z_target_ohm);
            }
        }
        else
        {
            res.solver_engine = "CSR SSOR-PCG (DCIR)";
        }
    }

    // Build PCB GAL pseudo-color overlay
    res.pcb_overlay.domain      = "pi";
    res.pcb_overlay.title       = "PI DCIR 压降云图 (" + req.power_net + ")";
    res.pcb_overlay.opacity     = 0.56;
    res.pcb_overlay.has_heatmap = true;
    res.pcb_overlay.heatmap     = res.ir_drop_heatmap_mv;
    for (const auto& vr : res.via_reports)
    {
        if (vr.overloaded)
        {
            std::ostringstream vs;
            vs << std::fixed << std::setprecision(2) << vr.current_a << "A > " << vr.limit_a << "A";
            res.pcb_overlay.hotspots.push_back({vr.x_mm, vr.y_mm, 1.0, "error", "过孔载流过载", vs.str()});
        }
    }
    for (const auto& sr : res.sink_reports)
    {
        if (sr.drop_pct > req.max_ripple_pct)
        {
            std::ostringstream vs;
            vs << "-" << std::fixed << std::setprecision(1) << sr.drop_mv << " mV";
            res.pcb_overlay.hotspots.push_back({sr.x_mm, sr.y_mm, 1.2, "warning", sr.ref + " 压降偏大", vs.str()});
        }
    }

    res.ok         = true;
    res.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return res;
}

}  // namespace lixteen::sim
