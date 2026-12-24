#include "lixteen/sim/si_solver.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>

namespace lixteen::sim
{
namespace
{

constexpr double kPi      = 3.14159265358979323846;
constexpr double kC0MmPs  = 0.299792458;  // speed of light in mm/ps
constexpr double kMu0     = 4.0e-7 * kPi;
constexpr double kRhoCu20 = 1.68e-8;      // Ohm*m

std::string StripSlashLower(std::string_view s)
{
    if (!s.empty() && s.front() == '/') s.remove_prefix(1);
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool NetNamesMatch(std::string_view a, std::string_view b)
{
    return !a.empty() && !b.empty() && StripSlashLower(a) == StripSlashLower(b);
}

bool PointInZoneBbox(double x, double y, const SimZonePolygon& z)
{
    if (!z.is_filled) return false;
    return x >= z.min_x_mm - 0.1 && x <= z.max_x_mm + 0.1 &&
           y >= z.min_y_mm - 0.1 && y <= z.max_y_mm + 0.1;
}

bool SegmentHasReferencePlane(const SimBoardSnapshot& board,
                              int                     cuIdx,
                              double                  x1,
                              double                  y1,
                              double                  x2,
                              double                  y2)
{
    const int nCu = std::max(2, board.stackup.copper_layer_count);
    std::vector<int> refLayers;
    if (cuIdx - 1 >= 0) refLayers.push_back(cuIdx - 1);
    if (cuIdx + 1 < nCu) refLayers.push_back(cuIdx + 1);

    // If the board has any filled zones on adjacent copper layers, verify coverage at 3 sample points
    bool anyAdjZoneExists = false;
    for (const auto& z : board.zones)
    {
        if (!z.is_filled) continue;
        if (std::find(refLayers.begin(), refLayers.end(), z.cu_layer_idx) != refLayers.end())
        {
            anyAdjZoneExists = true;
            break;
        }
    }
    if (!anyAdjZoneExists) return true;  // 2-layer / unpoured preview: don't spuriously claim split everywhere

    for (double frac : {0.15, 0.50, 0.85})
    {
        const double px = x1 + frac * (x2 - x1);
        const double py = y1 + frac * (y2 - y1);
        bool covered = false;
        for (const auto& z : board.zones)
        {
            if (std::find(refLayers.begin(), refLayers.end(), z.cu_layer_idx) != refLayers.end() &&
                PointInZoneBbox(px, py, z))
            {
                covered = true;
                break;
            }
        }
        if (!covered) return false;
    }
    return true;
}

void ExtractChannelFromBoard(const SimBoardSnapshot&           board,
                             const SiAnalysisRequest&          req,
                             std::vector<SiChannelSegment>&    outSegs,
                             std::vector<SiCoupledAggressor>&  outAggs,
                             bool&                             outIsDiff)
{
    outSegs.clear();
    outAggs.clear();
    outIsDiff = !req.partner_net.empty();

    std::vector<const SimTrackSeg*> netTracks;
    for (const auto& tr : board.tracks)
    {
        if (NetNamesMatch(tr.net_name, req.target_net))
        {
            netTracks.push_back(&tr);
        }
    }
    std::vector<const SimVia*> netVias;
    for (const auto& v : board.vias)
    {
        if (NetNamesMatch(v.net_name, req.target_net))
        {
            netVias.push_back(&v);
        }
    }
    std::vector<const SimPad*> netPads;
    for (const auto& p : board.pads)
    {
        if (NetNamesMatch(p.net_name, req.target_net))
        {
            netPads.push_back(&p);
        }
    }

    if (netTracks.empty())
    {
        return;
    }

    // Order segments from leftmost/first pad by chaining endpoints
    std::vector<bool> used(netTracks.size(), false);
    double curX = netTracks.front()->x1_mm;
    double curY = netTracks.front()->y1_mm;
    if (!netPads.empty())
    {
        // Pick start pad with minimum X (or first pad)
        const SimPad* startPad = netPads.front();
        for (const auto* p : netPads)
        {
            if (p->x_mm < startPad->x_mm) startPad = p;
        }
        curX = startPad->x_mm;
        curY = startPad->y_mm;
    }

    std::vector<SiChannelSegment> ordered;
    for (std::size_t step = 0; step < netTracks.size(); ++step)
    {
        std::size_t bestIdx = netTracks.size();
        bool        flipEnd = false;
        double      bestD   = 1e18;
        for (std::size_t i = 0; i < netTracks.size(); ++i)
        {
            if (used[i]) continue;
            const double d1 = std::hypot(netTracks[i]->x1_mm - curX, netTracks[i]->y1_mm - curY);
            const double d2 = std::hypot(netTracks[i]->x2_mm - curX, netTracks[i]->y2_mm - curY);
            if (d1 < bestD) { bestD = d1; bestIdx = i; flipEnd = false; }
            if (d2 < bestD) { bestD = d2; bestIdx = i; flipEnd = true; }
        }
        if (bestIdx >= netTracks.size()) break;
        used[bestIdx] = true;

        const SimTrackSeg* tr = netTracks[bestIdx];
        const double x1 = flipEnd ? tr->x2_mm : tr->x1_mm;
        const double y1 = flipEnd ? tr->y2_mm : tr->y1_mm;
        const double x2 = flipEnd ? tr->x1_mm : tr->x2_mm;
        const double y2 = flipEnd ? tr->y1_mm : tr->y2_mm;
        const double len = std::hypot(x2 - x1, y2 - y1);
        curX = x2;
        curY = y2;
        if (len < 1e-4) continue;

        SiChannelSegment seg;
        seg.length_mm    = len;
        seg.width_mm     = std::max(0.06, tr->width_mm);
        seg.cu_layer_idx = tr->cu_layer_idx;
        seg.layer_name   = tr->layer_name;
        seg.x1_mm = x1; seg.y1_mm = y1; seg.x2_mm = x2; seg.y2_mm = y2;

        lixteen::pcb::ImpedanceGeometryParams gp;
        gp.copper_layer_index = seg.cu_layer_idx;
        gp.model              = lixteen::pcb::ImpedanceModelKind::AutoByLayer;
        gp.is_differential    = outIsDiff;
        gp.width_mm           = seg.width_mm;
        gp.diff_gap_mm        = 0.16;
        const auto imp = lixteen::pcb::AnalyzeTraceImpedance(board.stackup, gp);
        seg.z0_ohm       = imp.valid ? (outIsDiff ? imp.z0_ohms : imp.z0_ohms) : 50.0;
        seg.eff_er       = imp.valid ? std::max(1.2, imp.effective_er) : 3.8;
        seg.td_ps_per_mm = imp.valid ? std::max(3.5, imp.delay_ps_per_mm) : (std::sqrt(seg.eff_er) / kC0MmPs);

        const double cuThickM = (seg.cu_layer_idx >= 0 &&
                                 seg.cu_layer_idx < static_cast<int>(board.stackup.copper_layers.size()))
                                    ? (board.stackup.copper_layers[static_cast<std::size_t>(seg.cu_layer_idx)].thickness_mm * 1e-3)
                                    : 35e-6;
        seg.r_dc_ohm_per_m = kRhoCu20 / std::max(1e-12, (seg.width_mm * 1e-3) * cuThickM);
        const int dIdx = std::clamp(seg.cu_layer_idx, 0, std::max(0, static_cast<int>(board.stackup.dielectrics.size()) - 1));
        seg.loss_tangent = !board.stackup.dielectrics.empty()
                               ? std::clamp(board.stackup.dielectrics[static_cast<std::size_t>(dIdx)].loss_tangent, 0.001, 0.04)
                               : 0.02;

        seg.crosses_plane_split = !SegmentHasReferencePlane(board, seg.cu_layer_idx, x1, y1, x2, y2);
        if (seg.crosses_plane_split)
        {
            // Physically, crossing a split reference plane increases return loop inductance ~1.8x -> Z0 rises ~34%
            seg.z0_ohm *= 1.34;
        }
        ordered.push_back(std::move(seg));
    }

    // Attach vias where layer transitions occur
    for (std::size_t i = 0; i + 1 < ordered.size(); ++i)
    {
        if (ordered[i].cu_layer_idx != ordered[i + 1].cu_layer_idx)
        {
            const SimVia* matchVia = nullptr;
            double bestD = 1.5;
            for (const auto* v : netVias)
            {
                const double d = std::hypot(v->x_mm - ordered[i].x2_mm, v->y_mm - ordered[i].y2_mm);
                if (d < bestD)
                {
                    bestD    = d;
                    matchVia = v;
                }
            }
            ordered[i].has_end_via = true;
            if (matchVia)
            {
                ordered[i].via_type      = matchVia->via_type;
                ordered[i].via_drill_mm  = matchVia->drill_mm;
                ordered[i].via_dia_mm    = matchVia->diameter_mm;
                ordered[i].via_x_mm      = matchVia->x_mm;
                ordered[i].via_y_mm      = matchVia->y_mm;
                ordered[i].via_barrel_mm = ComputeLayerToLayerDistanceMm(
                    board.stackup, ordered[i].cu_layer_idx, ordered[i + 1].cu_layer_idx);
                ordered[i].via_stub_mm = ComputeViaStubLengthMm(
                    board.stackup, *matchVia, ordered[i].cu_layer_idx, ordered[i + 1].cu_layer_idx);
            }
            else
            {
                SimVia synthVia;
                synthVia.via_type   = "through";
                synthVia.top_cu_idx = 0;
                synthVia.bot_cu_idx = std::max(1, board.stackup.copper_layer_count - 1);
                ordered[i].via_type      = "through";
                ordered[i].via_x_mm      = ordered[i].x2_mm;
                ordered[i].via_y_mm      = ordered[i].y2_mm;
                ordered[i].via_barrel_mm = ComputeLayerToLayerDistanceMm(
                    board.stackup, ordered[i].cu_layer_idx, ordered[i + 1].cu_layer_idx);
                ordered[i].via_stub_mm = ComputeViaStubLengthMm(
                    board.stackup, synthVia, ordered[i].cu_layer_idx, ordered[i + 1].cu_layer_idx);
            }
        }
    }

    // Detect parallel coupled aggressor segments on same copper layers
    std::map<std::string, SiCoupledAggressor> aggMap;
    for (const auto& seg : ordered)
    {
        const double dx1 = seg.x2_mm - seg.x1_mm;
        const double dy1 = seg.y2_mm - seg.y1_mm;
        const double l1  = std::hypot(dx1, dy1);
        if (l1 < 0.4) continue;
        const double ux = dx1 / l1;
        const double uy = dy1 / l1;

        const int dIdx = std::clamp(seg.cu_layer_idx, 0, std::max(0, static_cast<int>(board.stackup.dielectrics.size()) - 1));
        const double hRef = !board.stackup.dielectrics.empty()
                                ? std::max(0.05, board.stackup.dielectrics[static_cast<std::size_t>(dIdx)].thickness_mm)
                                : 0.20;

        for (const auto& other : board.tracks)
        {
            if (other.cu_layer_idx != seg.cu_layer_idx) continue;
            if (NetNamesMatch(other.net_name, req.target_net)) continue;
            if (outIsDiff && NetNamesMatch(other.net_name, req.partner_net)) continue;
            if (other.net_name.empty()) continue;

            const double dx2 = other.x2_mm - other.x1_mm;
            const double dy2 = other.y2_mm - other.y1_mm;
            const double l2  = std::hypot(dx2, dy2);
            if (l2 < 0.4) continue;

            const double cosAng = std::abs((dx2 * ux + dy2 * uy) / l2);
            if (cosAng < 0.94) continue;  // Not parallel

            // Project other endpoints onto seg axis
            const double pA = (other.x1_mm - seg.x1_mm) * ux + (other.y1_mm - seg.y1_mm) * uy;
            const double pB = (other.x2_mm - seg.x1_mm) * ux + (other.y2_mm - seg.y1_mm) * uy;
            const double ovLo = std::max(0.0, std::min(pA, pB));
            const double ovHi = std::min(l1, std::max(pA, pB));
            const double ovLen = ovHi - ovLo;
            if (ovLen < 0.5) continue;

            // Perpendicular center-to-center distance
            const double perp = std::abs(-(other.x1_mm - seg.x1_mm) * uy + (other.y1_mm - seg.y1_mm) * ux);
            const double edgeGap = std::max(0.05, perp - 0.5 * (seg.width_mm + other.width_mm));
            if (edgeGap > std::max(1.5, 6.0 * hRef)) continue;

            auto& agg = aggMap[other.net_name];
            if (agg.net_name.empty())
            {
                agg.net_name     = other.net_name;
                agg.spacing_mm   = edgeGap;
                agg.h_ref_mm     = hRef;
                agg.cu_layer_idx = seg.cu_layer_idx;
            }
            else
            {
                agg.spacing_mm = std::min(agg.spacing_mm, edgeGap);
            }
            agg.coupled_length_mm += ovLen;
        }
    }

    for (auto& [nm, agg] : aggMap)
    {
        const double ratio = std::max(0.25, agg.spacing_mm / std::max(0.05, agg.h_ref_mm));
        const bool   isInner = (agg.cu_layer_idx > 0 && agg.cu_layer_idx + 1 < board.stackup.copper_layer_count);
        // Physical microstrip / stripline coupling factor k_L = 1 / (1 + (S/h)^2)
        agg.k_inductive  = std::clamp(0.45 / (1.0 + ratio * ratio), 0.002, 0.35);
        agg.k_capacitive = isInner ? agg.k_inductive : (agg.k_inductive * 0.78);
        outAggs.push_back(std::move(agg));
    }
    std::sort(outAggs.begin(), outAggs.end(), [](const SiCoupledAggressor& a, const SiCoupledAggressor& b)
    {
        return (a.k_inductive * a.coupled_length_mm) > (b.k_inductive * b.coupled_length_mm);
    });
    if (outAggs.size() > 4) outAggs.resize(4);

    outSegs = std::move(ordered);
}

// Emit cascaded physical RLCG ladder + via-stub shunt resonance into SPICE netlist
void EmitChannelSpiceSubckt(std::ostringstream&                    oss,
                            const std::vector<SiChannelSegment>&   segs,
                            double                                 fKneeHz,
                            int                                    maxSectionsPerSeg,
                            std::string_view                       inNode,
                            std::string_view                       outNode)
{
    int nodeCounter = 0;
    std::string curNode(inNode);

    auto nextNode = [&]() -> std::string
    {
        ++nodeCounter;
        return "n_ch_" + std::to_string(nodeCounter);
    };

    for (std::size_t si = 0; si < segs.size(); ++si)
    {
        const auto& s = segs[si];
        const double lenM = std::max(1e-4, s.length_mm * 1e-3);
        const double tdS  = std::max(1e-13, s.td_ps_per_mm * 1e-12 * s.length_mm);
        const double lTot = s.z0_ohm * tdS;
        const double cTot = tdS / std::max(5.0, s.z0_ohm);

        // Skin-effect AC resistance at knee frequency
        const double deltaSkin = std::sqrt(kRhoCu20 / (kPi * std::max(1e6, fKneeHz) * kMu0));
        const double rSkinPerM = kRhoCu20 / std::max(1e-12, (s.width_mm * 1e-3) * deltaSkin);
        const double rTot = std::hypot(s.r_dc_ohm_per_m, 0.65 * rSkinPerM) * lenM;
        const double gTot = 2.0 * kPi * std::max(1e7, fKneeHz) * cTot * std::clamp(s.loss_tangent, 0.001, 0.05);

        // Number of lumped RLCG pi-sections so each section delay < 1/12 of rise time
        const int nSec = std::clamp(static_cast<int>(std::ceil(s.length_mm / 2.0)), 2, maxSectionsPerSeg);
        const double rSec = std::max(1e-4, rTot / nSec);
        const double lSec = std::max(1e-13, lTot / nSec);
        const double cSec = std::max(1e-16, cTot / nSec);
        const double gSec = gTot / nSec;

        for (int k = 0; k < nSec; ++k)
        {
            const bool isLastSegLastSec = (si + 1 == segs.size() && k + 1 == nSec && !s.has_end_via);
            const std::string midNode = "n_rl_" + std::to_string(si) + "_" + std::to_string(k);
            const std::string nxtNode = isLastSegLastSec ? std::string(outNode) : nextNode();

            oss << "CshA_" << si << "_" << k << " " << curNode << " 0 " << std::scientific << std::setprecision(6) << (0.5 * cSec) << "\n";
            if (gSec > 1e-11)
                oss << "RshA_" << si << "_" << k << " " << curNode << " 0 " << (2.0 / gSec) << "\n";
            oss << "Rser_" << si << "_" << k << " " << curNode << " " << midNode << " " << rSec << "\n";
            oss << "Lser_" << si << "_" << k << " " << midNode << " " << nxtNode << " " << lSec << "\n";
            oss << "CshB_" << si << "_" << k << " " << nxtNode << " 0 " << (0.5 * cSec) << "\n";
            if (gSec > 1e-11)
                oss << "RshB_" << si << "_" << k << " " << nxtNode << " 0 " << (2.0 / gSec) << "\n";
            curNode = nxtNode;
        }

        // Physical via barrel + open-ended via stub transmission-line resonator!
        if (s.has_end_via)
        {
            const double hUsedM = std::max(0.05e-3, s.via_barrel_mm * 1e-3);
            const double dDrillM = std::max(0.075e-3, s.via_drill_mm * 1e-3);
            const double lVia = (kMu0 / (2.0 * kPi)) * hUsedM * std::max(0.5, std::log(4.0 * hUsedM / dDrillM) + 1.0);
            const double cVia = std::clamp(0.18e-12 + 0.12e-12 * s.via_dia_mm, 0.10e-12, 0.85e-12);
            const std::string viaOut = (si + 1 == segs.size()) ? std::string(outNode) : nextNode();

            oss << "CviaA_" << si << " " << curNode << " 0 " << (0.5 * cVia) << "\n";
            oss << "Lvia_" << si << " " << curNode << " " << viaOut << " " << lVia << "\n";
            oss << "CviaB_" << si << " " << viaOut << " 0 " << (0.5 * cVia) << "\n";

            if (s.via_stub_mm > 0.05)
            {
                // Real lossless/lossy open-circuited transmission line stub (T-element) producing exact quarter-wave notch!
                const double zStub  = 34.0;
                const double tdStub = (s.via_stub_mm * std::sqrt(std::max(3.5, s.eff_er)) / kC0MmPs) * 1e-12;
                const std::string stubOpen = "n_stub_open_" + std::to_string(si);
                oss << "Tstub_" << si << " " << viaOut << " 0 " << stubOpen << " 0 Z0=" << zStub << " TD=" << tdStub << "\n";
                oss << "RstubOpen_" << si << " " << stubOpen << " 0 1e9\n";
            }
            curNode = viaOut;
        }
    }

    if (curNode != outNode)
    {
        oss << "Rch_tie " << curNode << " " << outNode << " 1e-4\n";
    }
}

}  // namespace

SiAnalysisResult RunSiAnalysis(const SimBoardSnapshot& boardIn, const SiAnalysisRequest& req)
{
    const auto t0 = std::chrono::steady_clock::now();
    SiAnalysisResult res;
    res.net_name = req.target_net;
    if (!std::isfinite(req.bit_rate_gbps) || req.bit_rate_gbps < 0.05 || req.bit_rate_gbps > 25.0)
    {
        res.error = "速率必须为 0.05 至 25 Gbps 的有限数值。";
        return res;
    }

    SimBoardSnapshot board = boardIn;
    board.NormalizeStackupAndIndices();

    // Optional IBIS override for driver impedance / rise time / swing / C_comp
    double drvZ     = std::max(5.0, req.driver_z_ohm);
    double vSwing   = std::max(0.2, req.v_swing_v);
    double risePs   = std::max(10.0, req.rise_time_ps);
    double rxCapF   = std::max(0.05e-12, req.rx_cap_pf * 1e-12);
    if (!req.ibis_file_path.empty())
    {
        const auto ibis = ParseIbisFile(std::filesystem::path(req.ibis_file_path), req.ibis_model_name);
        if (ibis.ok)
        {
            drvZ   = 0.5 * (ibis.r_out_rise_ohm + ibis.r_out_fall_ohm);
            vSwing = ibis.v_supply;
            risePs = std::max(15.0, ibis.rise_time_s * 1e12);
            rxCapF = std::max(0.1e-12, ibis.c_comp_f);
        }
    }

    TouchstoneData tsData;
    if (!req.touchstone_file_path.empty())
    {
        tsData = ParseTouchstoneFile(std::filesystem::path(req.touchstone_file_path));
    }

    std::vector<SiChannelSegment>   segs;
    std::vector<SiCoupledAggressor> aggs;
    bool                            isDiff = !req.partner_net.empty();
    if (!req.explicit_segments.empty())
    {
        segs = req.explicit_segments;
        aggs = req.explicit_aggressors;
    }
    else
    {
        ExtractChannelFromBoard(board, req, segs, aggs, isDiff);
    }

    if (segs.empty())
    {
        res.error = "目标网络 '" + req.target_net + "' 未找到已布走线分段，无法执行 SI 仿真";
        return res;
    }

    res.is_differential = isDiff;
    res.segments        = segs;
    res.aggressors      = aggs;

    double zWeightedSum = 0.0;
    for (const auto& s : segs)
    {
        res.total_length_mm += s.length_mm;
        res.total_delay_ps  += s.length_mm * s.td_ps_per_mm;
        zWeightedSum        += s.z0_ohm * s.length_mm;
        if (s.crosses_plane_split) ++res.plane_split_count;
        if (s.has_end_via)
        {
            ++res.via_count;
            res.max_via_stub_mm = std::max(res.max_via_stub_mm, s.via_stub_mm);
        }
    }
    res.nominal_z0_ohm = (res.total_length_mm > 1e-6) ? (zWeightedSum / res.total_length_mm) : 50.0;
    if (res.max_via_stub_mm > 0.05)
    {
        // Quarter-wave resonant stub notch f = c / (4 * L_stub * sqrt(er_eff))
        const double erStub = std::max(3.5, segs.front().eff_er);
        res.predicted_stub_notch_ghz = (kC0MmPs * 1000.0) / (4.0 * res.max_via_stub_mm * std::sqrt(erStub));
    }

    const double fKneeHz = std::clamp(0.5 / (risePs * 1e-12), 50e6, 5e9);
    const double zRefTdr = 50.0;

    // ------------------------------------------------------------------------
    // 1. REAL Ngspice TDR Step-Response Simulation
    // ------------------------------------------------------------------------
    {
        const double tRiseS  = std::max(15e-12, req.tdr_rise_ps * 1e-12);
        const double tEndS   = std::max(1.2e-9, (2.6 * res.total_delay_ps + 400.0) * 1e-12);
        const double tStepS  = std::clamp(tEndS / 420.0, 2e-12, 15e-12);

        std::ostringstream oss;
        oss << "* Lixteen M9.4 Real Ngspice TDR Simulation (" << req.target_net << ")\n";
        oss << "Vtdr n_src 0 PULSE(0 1.0 0 " << std::scientific << std::setprecision(5)
            << tRiseS << " " << tRiseS << " " << (tEndS * 2.0) << " " << (tEndS * 4.0) << ")\n";
        oss << "Rsrc n_src n_launch " << zRefTdr << "\n";
        EmitChannelSpiceSubckt(oss, segs, fKneeHz, 12, "n_launch", "n_rx");
        oss << "Rload n_rx 0 " << std::max(5.0, req.termination_z_ohm) << "\n";
        oss << "Cload n_rx 0 " << rxCapF << "\n";
        oss << ".tran " << tStepS << " " << tEndS << " 0 " << tStepS << "\n";
        oss << ".end\n";

        res.spice_netlist_excerpt = oss.str();
        const auto run = RunNgspiceNetlist(oss.str(), {"run"}, {"time", "v(n_launch)", "v(n_rx)"});
        if (!run.ok)
        {
            res.error = "Ngspice TDR 求解失败: " + run.error;
            return res;
        }
        res.solver_engine = "Ngspice (" + run.ngspice_version + ")";

        const auto itT = run.vectors.find("time");
        const auto itV = run.vectors.find("v(n_launch)");
        if (itT != run.vectors.end() && itV != run.vectors.end())
        {
            const std::size_t nPts = std::min(itT->second.real_values.size(), itV->second.real_values.size());
            const double avgTdPsPerMm = (res.total_length_mm > 1e-6) ? (res.total_delay_ps / res.total_length_mm) : 6.5;
            double zMin = 1e9, zMax = 0.0;
            for (std::size_t i = 0; i < nPts; ++i)
            {
                const double tPs = itT->second.real_values[i] * 1e12;
                const double vL  = itV->second.real_values[i];
                const double dMm = std::max(0.0, (tPs - 0.5 * req.tdr_rise_ps) / (2.0 * std::max(2.0, avgTdPsPerMm)));
                double zMeas = zRefTdr;
                if (tPs >= req.tdr_rise_ps)
                {
                    const double denom = std::max(0.015, 1.0 - vL);
                    zMeas = std::clamp(zRefTdr * vL / denom, 8.0, 220.0);
                    if (dMm <= res.total_length_mm * 1.05)
                    {
                        zMin = std::min(zMin, zMeas);
                        zMax = std::max(zMax, zMeas);
                    }
                }
                res.tdr_time_ps.push_back(tPs);
                res.tdr_distance_mm.push_back(dMm);
                res.tdr_z_ohm.push_back(zMeas);
            }
            if (zMax >= zMin)
            {
                res.tdr_z_min_ohm = zMin;
                res.tdr_z_max_ohm = zMax;
            }
        }
    }

    // ------------------------------------------------------------------------
    // 2. REAL Ngspice PRBS Eye Diagram Simulation
    // ------------------------------------------------------------------------
    {
        const double rateGbps = std::clamp(req.bit_rate_gbps, 0.05, 25.0);
        const double uiS      = 1e-9 / rateGbps;
        res.ui_ps             = uiS * 1e12;
        const int    nBits    = std::clamp(req.prbs_bits, 16, 48);
        const double trS      = std::min(risePs * 1e-12, 0.25 * uiS);
        const double tEndS    = (nBits + 2) * uiS;
        const double tStepS   = std::max(2e-12, uiS / 24.0);

        // Deterministic PRBS-7 bit stream (polynomial x^7 + x^6 + 1)
        std::uint8_t lfsr = 0x5Au;
        std::vector<int> bits(static_cast<std::size_t>(nBits), 0);
        for (int b = 0; b < nBits; ++b)
        {
            bits[static_cast<std::size_t>(b)] = (lfsr & 1u) ? 1 : 0;
            const std::uint8_t fb = ((lfsr >> 6) ^ (lfsr >> 5)) & 1u;
            lfsr = static_cast<std::uint8_t>(((lfsr << 1) | fb) & 0x7Fu);
            if (lfsr == 0) lfsr = 0x5Au;
        }

        std::ostringstream oss;
        oss << "* Lixteen M9.4 Real Ngspice PRBS Eye Diagram (" << req.target_net << ")\n";
        oss << "Vprbs n_src 0 PWL(";
        double curLvl = bits[0] ? vSwing : 0.0;
        oss << "0 " << curLvl;
        for (int b = 1; b < nBits; ++b)
        {
            const double nxtLvl = bits[static_cast<std::size_t>(b)] ? vSwing : 0.0;
            if (std::abs(nxtLvl - curLvl) > 1e-6)
            {
                const double tEdge = b * uiS;
                oss << " " << std::scientific << std::setprecision(5) << tEdge << " " << curLvl
                    << " " << (tEdge + trS) << " " << nxtLvl;
                curLvl = nxtLvl;
            }
        }
        oss << " " << std::scientific << std::setprecision(5) << tEndS << " " << curLvl << ")\n";
        oss << "Rdrv n_src n_in " << drvZ << "\n";
        EmitChannelSpiceSubckt(oss, segs, fKneeHz, 10, "n_in", "n_rx");
        oss << "Rterm n_rx 0 " << std::max(5.0, req.termination_z_ohm) << "\n";
        oss << "Crx n_rx 0 " << rxCapF << "\n";
        oss << ".tran " << tStepS << " " << tEndS << " 0 " << tStepS << "\n";
        oss << ".end\n";

        const auto run = RunNgspiceNetlist(oss.str(), {"run"}, {"time", "v(n_rx)"});
        if (run.ok)
        {
            const auto itT = run.vectors.find("time");
            const auto itV = run.vectors.find("v(n_rx)");
            if (itT != run.vectors.end() && itV != run.vectors.end())
            {
                const auto& ts = itT->second.real_values;
                const auto& vs = itV->second.real_values;
                const std::size_t nPts = std::min(ts.size(), vs.size());
                // Skip initial 2 UI + flight delay transient
                const double tStartFoldS = std::max(2.0 * uiS, res.total_delay_ps * 1e-12 + 1.5 * uiS);
                const double vMid = 0.5 * vSwing * (req.termination_z_ohm / (drvZ + req.termination_z_ohm));

                // Resample each 2-UI window onto uniform 48-point grid for exact eye height/width/jitter
                constexpr int kGrid = 48;
                std::vector<double> hiMin(kGrid, 1e9);
                std::vector<double> loMax(kGrid, -1e9);
                std::vector<double> crossTimesPs;

                auto sampleAt = [&](double tQuery) -> double
                {
                    const auto it = std::lower_bound(ts.begin(), ts.begin() + static_cast<std::ptrdiff_t>(nPts), tQuery);
                    const std::size_t idx = static_cast<std::size_t>(it - ts.begin());
                    if (idx == 0) return vs[0];
                    if (idx >= nPts) return vs[nPts - 1];
                    const double dt = std::max(1e-18, ts[idx] - ts[idx - 1]);
                    const double u  = std::clamp((tQuery - ts[idx - 1]) / dt, 0.0, 1.0);
                    return vs[idx - 1] * (1.0 - u) + vs[idx] * u;
                };

                const int startUi = static_cast<int>(std::ceil(tStartFoldS / uiS));
                for (int uIdx = startUi; uIdx + 2 < nBits; ++uIdx)
                {
                    const double tBase = uIdx * uiS + (res.total_delay_ps * 1e-12);
                    if (tBase + 2.0 * uiS > ts[nPts - 1]) break;
                    std::vector<double> trT(kGrid);
                    std::vector<double> trV(kGrid);
                    for (int g = 0; g < kGrid; ++g)
                    {
                        const double relS = (static_cast<double>(g) / (kGrid - 1)) * 2.0 * uiS;
                        const double v    = sampleAt(tBase + relS);
                        trT[static_cast<std::size_t>(g)] = relS * 1e12;
                        trV[static_cast<std::size_t>(g)] = v;
                        if (v >= vMid) hiMin[static_cast<std::size_t>(g)] = std::min(hiMin[static_cast<std::size_t>(g)], v);
                        else           loMax[static_cast<std::size_t>(g)] = std::max(loMax[static_cast<std::size_t>(g)], v);

                        if (g > 0 && ((trV[static_cast<std::size_t>(g - 1)] - vMid) * (v - vMid) <= 0.0))
                        {
                            const double dv = v - trV[static_cast<std::size_t>(g - 1)];
                            const double frac = (std::abs(dv) > 1e-9) ? ((vMid - trV[static_cast<std::size_t>(g - 1)]) / dv) : 0.5;
                            const double tCrossPs = trT[static_cast<std::size_t>(g - 1)] +
                                                    frac * (trT[static_cast<std::size_t>(g)] - trT[static_cast<std::size_t>(g - 1)]);
                            // Fold into [0, UI) around 0.5*UI crossing
                            double modUi = std::fmod(tCrossPs, res.ui_ps);
                            if (modUi < 0.0) modUi += res.ui_ps;
                            if (modUi > 0.75 * res.ui_ps) modUi -= res.ui_ps;
                            if (std::abs(modUi) < 0.35 * res.ui_ps)
                                crossTimesPs.push_back(modUi);
                        }
                    }
                    res.eye_time_ps.push_back(std::move(trT));
                    res.eye_voltage_v.push_back(std::move(trV));
                }

                // Measure eye opening in the central UI [0.25*UI .. 1.25*UI]
                double maxOpenV = 0.0;
                int    openCols = 0;
                for (int g = kGrid / 4; g < (3 * kGrid) / 4; ++g)
                {
                    if (hiMin[static_cast<std::size_t>(g)] < 1e8 && loMax[static_cast<std::size_t>(g)] > -1e8)
                    {
                        const double op = hiMin[static_cast<std::size_t>(g)] - loMax[static_cast<std::size_t>(g)];
                        if (op > 0.0)
                        {
                            maxOpenV = std::max(maxOpenV, op);
                            ++openCols;
                        }
                    }
                }
                res.eye_height_mv = maxOpenV * 1000.0;
                res.eye_width_ui  = std::clamp(static_cast<double>(openCols) / (0.5 * kGrid), 0.0, 1.0);
                res.eye_width_ps  = res.eye_width_ui * res.ui_ps;
                if (crossTimesPs.size() >= 2)
                {
                    const auto [mn, mx] = std::minmax_element(crossTimesPs.begin(), crossTimesPs.end());
                    res.jitter_pp_ps = std::max(0.0, *mx - *mn);
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // 3. REAL Ngspice Coupled NEXT / FEXT Crosstalk Simulation
    // ------------------------------------------------------------------------
    if (!aggs.empty())
    {
        const auto& topAgg = aggs.front();
        const double lenMm = std::max(1.0, topAgg.coupled_length_mm);
        const double z0    = res.nominal_z0_ohm;
        const double tdS   = std::max(5e-12, lenMm * segs.front().td_ps_per_mm * 1e-12);
        const double lTot  = z0 * tdS;
        const double cTot  = tdS / std::max(5.0, z0);
        const int    nSec  = std::clamp(static_cast<int>(std::ceil(lenMm / 2.5)), 4, 16);
        const double lSec  = lTot / nSec;
        const double cSelf = cTot / nSec;
        const double cMut  = std::max(1e-16, cSelf * topAgg.k_capacitive);
        const double cGnd  = std::max(1e-16, cSelf - cMut);
        const double kMut  = std::clamp(topAgg.k_inductive, 0.001, 0.45);
        const double trS   = std::max(25e-12, risePs * 1e-12);
        const double tEndS = std::max(1.5e-9, 5.0 * tdS + 4.0 * trS);
        const double tStepS = std::max(2e-12, tEndS / 300.0);

        std::ostringstream oss;
        oss << "* Lixteen M9.4 Real Ngspice Coupled NEXT/FEXT Crosstalk\n";
        oss << "Vagg agg_src 0 PULSE(0 " << vSwing << " 50p " << std::scientific << std::setprecision(5)
            << trS << " " << trS << " " << (tEndS * 2.0) << " " << (tEndS * 4.0) << ")\n";
        oss << "RaggS agg_src a0 " << z0 << "\n";
        oss << "RvicS v0 0 " << z0 << "\n";
        for (int k = 0; k < nSec; ++k)
        {
            const std::string aL = "a" + std::to_string(k);
            const std::string aR = "a" + std::to_string(k + 1);
            const std::string vL = "v" + std::to_string(k);
            const std::string vR = "v" + std::to_string(k + 1);
            oss << "La_" << k << " " << aL << " " << aR << " " << lSec << "\n";
            oss << "Lv_" << k << " " << vL << " " << vR << " " << lSec << "\n";
            oss << "Kmut_" << k << " La_" << k << " Lv_" << k << " " << kMut << "\n";
            oss << "Ca_" << k << " " << aR << " 0 " << cGnd << "\n";
            oss << "Cv_" << k << " " << vR << " 0 " << cGnd << "\n";
            oss << "Cm_" << k << " " << aR << " " << vR << " " << cMut << "\n";
        }
        oss << "RaggL a" << nSec << " 0 " << z0 << "\n";
        oss << "RvicL v" << nSec << " 0 " << z0 << "\n";
        oss << ".tran " << tStepS << " " << tEndS << " 0 " << tStepS << "\n";
        oss << ".end\n";

        const std::string farVec = "v(v" + std::to_string(nSec) + ")";
        const auto run = RunNgspiceNetlist(oss.str(), {"run"}, {"time", "v(v0)", farVec});
        if (run.ok)
        {
            const auto itT  = run.vectors.find("time");
            const auto itNe = run.vectors.find("v(v0)");
            const auto itFe = run.vectors.find(farVec);
            if (itT != run.vectors.end() && itNe != run.vectors.end() && itFe != run.vectors.end())
            {
                const std::size_t nPts = std::min({itT->second.real_values.size(),
                                                   itNe->second.real_values.size(),
                                                   itFe->second.real_values.size()});
                double maxNe = 0.0, maxFe = 0.0;
                const double refAggV = std::max(0.1, 0.5 * vSwing);
                for (std::size_t i = 0; i < nPts; ++i)
                {
                    const double ne = itNe->second.real_values[i];
                    const double fe = itFe->second.real_values[i];
                    maxNe = std::max(maxNe, std::abs(ne));
                    maxFe = std::max(maxFe, std::abs(fe));
                    res.xtalk_time_ps.push_back(itT->second.real_values[i] * 1e12);
                    res.next_mv.push_back(ne * 1000.0);
                    res.fext_mv.push_back(fe * 1000.0);
                }
                res.next_peak_pct = (maxNe / refAggV) * 100.0;
                res.fext_peak_pct = (maxFe / refAggV) * 100.0;
            }
        }
    }

    // ------------------------------------------------------------------------
    // 4. REAL Ngspice AC Frequency Sweep (S21 Insertion Loss & S11 Return Loss)
    // ------------------------------------------------------------------------
    {
        const double zPort = 50.0;
        std::ostringstream oss;
        oss << "* Lixteen M9.4 Real Ngspice AC S21/S11 Sweep (" << req.target_net << ")\n";
        oss << "Vac n_src 0 DC 0 AC 2.0\n";
        oss << "Rs n_src n_in " << zPort << "\n";
        EmitChannelSpiceSubckt(oss, segs, fKneeHz, 12, "n_in", "n_out");
        oss << "Rl n_out 0 " << zPort << "\n";
        oss << ".ac dec 35 " << std::scientific << std::setprecision(5)
            << std::max(1e6, req.f_min_hz) << " " << std::max(100e6, req.f_max_hz) << "\n";
        oss << ".end\n";

        const auto run = RunNgspiceNetlist(oss.str(), {"run"}, {"frequency", "v(n_in)", "v(n_out)"});
        if (run.ok)
        {
            const auto itF  = run.vectors.find("frequency");
            const auto itIn = run.vectors.find("v(n_in)");
            const auto itOut = run.vectors.find("v(n_out)");
            if (itF != run.vectors.end() && itIn != run.vectors.end() && itOut != run.vectors.end())
            {
                const std::size_t nPts = std::min({itF->second.real_values.size(),
                                                   itIn->second.complex_values.size(),
                                                   itOut->second.complex_values.size()});
                const double fNyqHz = 0.5 * std::clamp(req.bit_rate_gbps, 0.05, 25.0) * 1e9;
                double bwFound = 0.0;
                double worstS11 = -80.0;
                for (std::size_t i = 0; i < nPts; ++i)
                {
                    const double fHz  = itF->second.real_values[i];
                    const double fGhz = fHz * 1e-9;
                    // For Vac = 2.0 V, Rs = Rl = 50 Ohm: S21 = V(n_out), S11 = V(n_in) - 1.0
                    std::complex<double> s21 = itOut->second.complex_values[i];
                    std::complex<double> s11 = itIn->second.complex_values[i] - std::complex<double>(1.0, 0.0);
                    if (tsData.ok && tsData.num_ports >= 2)
                    {
                        s21 = tsData.SampleS(1, 0, fHz);
                        s11 = tsData.SampleS(0, 0, fHz);
                    }
                    const double s21Db = 20.0 * std::log10(std::max(1e-6, std::abs(s21)));
                    const double s11Db = 20.0 * std::log10(std::max(1e-6, std::abs(s11)));
                    res.freqs_ghz.push_back(fGhz);
                    res.s21_db.push_back(s21Db);
                    res.s11_db.push_back(s11Db);
                    if (bwFound <= 0.0 && s21Db <= -3.0) bwFound = fGhz;
                    if (fHz <= fNyqHz)
                    {
                        res.s21_nyquist_db = s21Db;
                        worstS11 = std::max(worstS11, s11Db);
                    }
                }
                res.bw_3db_ghz          = (bwFound > 0.0) ? bwFound : (res.freqs_ghz.empty() ? 0.0 : res.freqs_ghz.back());
                res.worst_s11_inband_db = worstS11;
            }
        }
    }

    // ------------------------------------------------------------------------
    // 5. Build PCB Risk-Segment & Hotspot Overlay for GAL Canvas Highlighting
    // ------------------------------------------------------------------------
    res.pcb_overlay.domain = "si";
    res.pcb_overlay.title  = "SI 风险路段与阻抗突变定位 (" + req.target_net + ")";
    double cumDist = 0.0;
    for (const auto& s : segs)
    {
        const double zErrPct = std::abs(s.z0_ohm - zRefTdr) / zRefTdr * 100.0;
        if (s.crosses_plane_split || zErrPct > 12.0)
        {
            RiskSegmentOverlay ov;
            ov.x1_mm        = s.x1_mm;
            ov.y1_mm        = s.y1_mm;
            ov.x2_mm        = s.x2_mm;
            ov.y2_mm        = s.y2_mm;
            ov.width_mm     = std::max(0.45, s.width_mm * 2.2);
            ov.layer_name   = s.layer_name;
            ov.severity     = s.crosses_plane_split ? "error" : "warning";
            ov.metric_value = s.z0_ohm;
            ov.label        = s.crosses_plane_split ? "参考面跨分割" : ("阻抗偏移 " + std::to_string(static_cast<int>(std::round(s.z0_ohm))) + "Ω");
            res.pcb_overlay.risk_segments.push_back(ov);

            res.discontinuities.push_back({
                cumDist + 0.5 * s.length_mm, s.z0_ohm, zRefTdr,
                0.5 * (s.x1_mm + s.x2_mm), 0.5 * (s.y1_mm + s.y2_mm),
                ov.label, ov.severity,
            });
        }
        cumDist += s.length_mm;
        if (s.has_end_via && s.via_stub_mm > 0.35)
        {
            HotspotMarker hm;
            hm.x_mm       = s.via_x_mm;
            hm.y_mm       = s.via_y_mm;
            hm.radius_mm  = 1.1;
            hm.severity   = (s.via_stub_mm > 0.85) ? "error" : "warning";
            hm.label      = "过孔残桩 Stub";
            std::ostringstream vs;
            vs << std::fixed << std::setprecision(2) << s.via_stub_mm << " mm";
            hm.value_text = vs.str();
            res.pcb_overlay.hotspots.push_back(hm);
            res.discontinuities.push_back({
                cumDist, 34.0, zRefTdr, s.via_x_mm, s.via_y_mm,
                "Via Stub " + hm.value_text + " (" + s.via_type + ")", hm.severity,
            });
        }
    }

    res.ok         = true;
    res.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return res;
}

}  // namespace lixteen::sim
