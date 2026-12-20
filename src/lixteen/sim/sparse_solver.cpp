#include "lixteen/sim/sparse_solver.h"
#include "lixteen/sim/sim_types.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numeric>

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace lixteen::sim
{

using json = nlohmann::json;

void SimBoardSnapshot::NormalizeStackupAndIndices()
{
    int maxCuSeen = std::max(2, stackup.copper_layer_count);
    for (const auto& t : tracks)
    {
        if (t.cu_layer_idx >= 0) maxCuSeen = std::max(maxCuSeen, t.cu_layer_idx + 1);
    }
    for (const auto& z : zones)
    {
        if (z.cu_layer_idx >= 0) maxCuSeen = std::max(maxCuSeen, z.cu_layer_idx + 1);
    }
    for (const auto& v : vias)
    {
        if (v.top_cu_idx >= 0) maxCuSeen = std::max(maxCuSeen, v.top_cu_idx + 1);
        if (v.bot_cu_idx >= 0) maxCuSeen = std::max(maxCuSeen, v.bot_cu_idx + 1);
    }
    stackup.NormalizeDefaultIfEmpty(maxCuSeen);
    const int nCu = std::max(2, stackup.copper_layer_count);

    auto resolveIdx = [&](const std::string& name, int fallback) -> int
    {
        if (!name.empty())
        {
            const int idx = lixteen::pcb::ResolveCopperLayerIndexByName(stackup, name);
            if (idx >= 0 && idx < nCu) return idx;
        }
        return std::clamp(fallback, 0, nCu - 1);
    };

    for (auto& t : tracks)
    {
        t.cu_layer_idx = resolveIdx(t.layer_name, t.cu_layer_idx);
        if (t.layer_name.empty()) t.layer_name = lixteen::pcb::CopperLayerDisplayName(stackup, t.cu_layer_idx);
    }
    for (auto& z : zones)
    {
        z.cu_layer_idx = resolveIdx(z.layer_name, z.cu_layer_idx);
        if (z.layer_name.empty()) z.layer_name = lixteen::pcb::CopperLayerDisplayName(stackup, z.cu_layer_idx);
    }
    for (auto& v : vias)
    {
        if (v.via_type == "through")
        {
            v.top_cu_idx = 0;
            v.bot_cu_idx = nCu - 1;
            v.top_layer  = "F.Cu";
            v.bot_layer  = "B.Cu";
        }
        else
        {
            v.top_cu_idx = resolveIdx(v.top_layer, v.top_cu_idx);
            v.bot_cu_idx = resolveIdx(v.bot_layer, v.bot_cu_idx);
            if (v.top_cu_idx > v.bot_cu_idx) std::swap(v.top_cu_idx, v.bot_cu_idx);
            if (v.top_cu_idx == v.bot_cu_idx)
            {
                v.top_cu_idx = 0;
                v.bot_cu_idx = nCu - 1;
            }
            v.top_layer = lixteen::pcb::CopperLayerDisplayName(stackup, v.top_cu_idx);
            v.bot_layer = lixteen::pcb::CopperLayerDisplayName(stackup, v.bot_cu_idx);
        }
    }
    for (auto& fp : footprints)
    {
        fp.cu_layer_idx = resolveIdx(fp.layer_name, fp.cu_layer_idx);
    }
    if (max_x_mm <= min_x_mm || max_y_mm <= min_y_mm)
    {
        double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        auto acc = [&](double x, double y)
        {
            x0 = std::min(x0, x);
            y0 = std::min(y0, y);
            x1 = std::max(x1, x);
            y1 = std::max(y1, y);
        };
        for (const auto& pt : board_outline) acc(pt.x_mm, pt.y_mm);
        for (const auto& t : tracks) { acc(t.x1_mm, t.y1_mm); acc(t.x2_mm, t.y2_mm); }
        for (const auto& p : pads) acc(p.x_mm, p.y_mm);
        if (x1 > x0 && y1 > y0)
        {
            min_x_mm = x0;
            min_y_mm = y0;
            max_x_mm = x1;
            max_y_mm = y1;
        }
        else
        {
            min_x_mm = 0.0;
            min_y_mm = 0.0;
            max_x_mm = 60.0;
            max_y_mm = 40.0;
        }
    }
}

void ComputeCopperLayerZRangeMm(const lixteen::pcb::StackupSnapshot& stackupIn,
                                int                                  cuIdx,
                                double&                              outZTopMm,
                                double&                              outZBotMm)
{
    lixteen::pcb::StackupSnapshot s = stackupIn;
    s.NormalizeDefaultIfEmpty(std::max(2, s.copper_layer_count));
    const int n = static_cast<int>(s.copper_layers.size());
    cuIdx = std::clamp(cuIdx, 0, std::max(0, n - 1));

    double z = std::max(0.0, s.top_soldermask_mm);
    for (int i = 0; i < cuIdx; ++i)
    {
        z += std::max(0.005, s.copper_layers[static_cast<std::size_t>(i)].thickness_mm);
        if (i < static_cast<int>(s.dielectrics.size()))
        {
            z += std::max(0.01, s.dielectrics[static_cast<std::size_t>(i)].thickness_mm);
        }
    }
    outZTopMm = z;
    outZBotMm = z + std::max(0.005, s.copper_layers[static_cast<std::size_t>(cuIdx)].thickness_mm);
}

double ComputeLayerToLayerDistanceMm(const lixteen::pcb::StackupSnapshot& stackup,
                                     int                                  cuIdxA,
                                     int                                  cuIdxB)
{
    double tA = 0.0, bA = 0.0, tB = 0.0, bB = 0.0;
    ComputeCopperLayerZRangeMm(stackup, cuIdxA, tA, bA);
    ComputeCopperLayerZRangeMm(stackup, cuIdxB, tB, bB);
    const double midA = 0.5 * (tA + bA);
    const double midB = 0.5 * (tB + bB);
    return std::abs(midB - midA);
}

double ComputeViaStubLengthMm(const lixteen::pcb::StackupSnapshot& stackupIn,
                              const SimVia&                        via,
                              int                                  usedTopCu,
                              int                                  usedBotCu)
{
    lixteen::pcb::StackupSnapshot s = stackupIn;
    s.NormalizeDefaultIfEmpty(std::max(2, s.copper_layer_count));
    const int n = static_cast<int>(s.copper_layers.size());

    int spanTop = std::clamp(via.top_cu_idx, 0, n - 1);
    int spanBot = std::clamp(via.bot_cu_idx, 0, n - 1);
    if (via.via_type == "through")
    {
        spanTop = 0;
        spanBot = n - 1;
    }
    if (spanTop > spanBot) std::swap(spanTop, spanBot);

    if (usedTopCu > usedBotCu) std::swap(usedTopCu, usedBotCu);
    usedTopCu = std::clamp(usedTopCu, spanTop, spanBot);
    usedBotCu = std::clamp(usedBotCu, spanTop, spanBot);

    // Apply physical backdrilling: removes unused barrel from top and/or bottom down to stop layer (+0.15 mm safety stub)
    double upperStubMm = (usedTopCu > spanTop) ? ComputeLayerToLayerDistanceMm(s, spanTop, usedTopCu) : 0.0;
    double lowerStubMm = (spanBot > usedBotCu) ? ComputeLayerToLayerDistanceMm(s, usedBotCu, spanBot) : 0.0;

    if (via.backdrill_mode == "top" || via.backdrill_mode == "both")
    {
        const int stopCu = (via.top_backdrill_cu_idx >= spanTop && via.top_backdrill_cu_idx <= usedTopCu)
                               ? via.top_backdrill_cu_idx
                               : std::max(spanTop, usedTopCu - 1);
        upperStubMm = std::min(upperStubMm, std::max(0.15, ComputeLayerToLayerDistanceMm(s, stopCu, usedTopCu)));
    }
    if (via.backdrill_mode == "bottom" || via.backdrill_mode == "both")
    {
        const int stopCu = (via.bot_backdrill_cu_idx >= usedBotCu && via.bot_backdrill_cu_idx <= spanBot)
                               ? via.bot_backdrill_cu_idx
                               : std::min(spanBot, usedBotCu + 1);
        lowerStubMm = std::min(lowerStubMm, std::max(0.15, ComputeLayerToLayerDistanceMm(s, usedBotCu, stopCu)));
    }

    return std::max(upperStubMm, lowerStubMm);
}

void SampleColormapRgba(std::string_view colormap, double t, double alpha,
                        double& r, double& g, double& b, double& a)
{
    t = std::clamp(t, 0.0, 1.0);
    a = std::clamp(alpha, 0.0, 1.0);

    auto interpStops = [&](const double (*stops)[4], int count)
    {
        for (int i = 0; i + 1 < count; ++i)
        {
            if (t >= stops[i][0] && t <= stops[i + 1][0])
            {
                const double u = (t - stops[i][0]) / std::max(1e-9, stops[i + 1][0] - stops[i][0]);
                r = stops[i][1] + u * (stops[i + 1][1] - stops[i][1]);
                g = stops[i][2] + u * (stops[i + 1][2] - stops[i][2]);
                b = stops[i][3] + u * (stops[i + 1][3] - stops[i][3]);
                return;
            }
        }
        r = stops[count - 1][1];
        g = stops[count - 1][2];
        b = stops[count - 1][3];
    };

    if (colormap == "inferno")
    {
        static constexpr double kInferno[6][4] = {
            {0.00, 0.05, 0.03, 0.16},
            {0.25, 0.34, 0.06, 0.43},
            {0.50, 0.73, 0.21, 0.33},
            {0.75, 0.98, 0.55, 0.04},
            {0.92, 0.99, 0.84, 0.28},
            {1.00, 0.99, 0.99, 0.65},
        };
        interpStops(kInferno, 6);
        return;
    }
    if (colormap == "viridis")
    {
        static constexpr double kViridis[5][4] = {
            {0.00, 0.267, 0.005, 0.329},
            {0.25, 0.229, 0.322, 0.545},
            {0.50, 0.128, 0.567, 0.551},
            {0.75, 0.369, 0.789, 0.383},
            {1.00, 0.993, 0.906, 0.144},
        };
        interpStops(kViridis, 5);
        return;
    }

    // Default: Google Turbo perceptual rainbow (ideal for DCIR / Thermal / RF overlays on dark PCB)
    static constexpr double kTurbo[7][4] = {
        {0.00, 0.190, 0.072, 0.232},
        {0.18, 0.255, 0.490, 0.960},
        {0.36, 0.106, 0.805, 0.720},
        {0.54, 0.580, 0.950, 0.260},
        {0.72, 0.985, 0.680, 0.130},
        {0.88, 0.895, 0.240, 0.080},
        {1.00, 0.480, 0.020, 0.015},
    };
    interpStops(kTurbo, 7);
}

std::string SerializeSimOverlayJson(const SimOverlayPayload& overlay)
{
    json j = {
        {"clear_only", overlay.clear_only},
        {"domain", overlay.domain},
        {"title", overlay.title},
        {"opacity", overlay.opacity},
        {"has_heatmap", overlay.has_heatmap},
    };
    if (overlay.has_heatmap)
    {
        j["heatmap"] = {
            {"nx", overlay.heatmap.nx},
            {"ny", overlay.heatmap.ny},
            {"min_x_mm", overlay.heatmap.min_x_mm},
            {"min_y_mm", overlay.heatmap.min_y_mm},
            {"max_x_mm", overlay.heatmap.max_x_mm},
            {"max_y_mm", overlay.heatmap.max_y_mm},
            {"values", overlay.heatmap.values},
            {"mask", overlay.heatmap.mask},
            {"min_val", overlay.heatmap.min_val},
            {"max_val", overlay.heatmap.max_val},
            {"unit", overlay.heatmap.unit},
            {"title", overlay.heatmap.title},
            {"layer_name", overlay.heatmap.layer_name},
            {"colormap", overlay.heatmap.colormap},
        };
    }
    json segs = json::array();
    for (const auto& s : overlay.risk_segments)
    {
        segs.push_back({
            {"x1_mm", s.x1_mm}, {"y1_mm", s.y1_mm},
            {"x2_mm", s.x2_mm}, {"y2_mm", s.y2_mm},
            {"width_mm", s.width_mm},
            {"layer_name", s.layer_name},
            {"severity", s.severity},
            {"label", s.label},
            {"metric_value", s.metric_value},
        });
    }
    j["risk_segments"] = std::move(segs);

    json spots = json::array();
    for (const auto& h : overlay.hotspots)
    {
        spots.push_back({
            {"x_mm", h.x_mm}, {"y_mm", h.y_mm},
            {"radius_mm", h.radius_mm},
            {"severity", h.severity},
            {"label", h.label},
            {"value_text", h.value_text},
        });
    }
    j["hotspots"] = std::move(spots);
    return j.dump();
}

bool ParseSimOverlayJson(std::string_view json_str, SimOverlayPayload& out)
{
    json j = json::parse(json_str.begin(), json_str.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object())
    {
        return false;
    }
    auto jStr = [](const json& obj, const char* k, std::string def = {}) -> std::string {
        const auto it = obj.find(k);
        return (it != obj.end() && it->is_string()) ? it->get<std::string>() : std::move(def);
    };
    auto jInt = [](const json& obj, const char* k, int def = 0) -> int {
        const auto it = obj.find(k);
        return (it != obj.end() && it->is_number_integer()) ? it->get<int>() : def;
    };
    auto jDbl = [](const json& obj, const char* k, double def = 0.0) -> double {
        const auto it = obj.find(k);
        if (it == obj.end() || !it->is_number()) return def;
        const double v = it->get<double>();
        return std::isfinite(v) ? v : def;
    };
    auto jBool = [](const json& obj, const char* k, bool def = false) -> bool {
        const auto it = obj.find(k);
        return (it != obj.end() && it->is_boolean()) ? it->get<bool>() : def;
    };

    out             = SimOverlayPayload{};
    out.clear_only  = jBool(j, "clear_only", false);
    out.domain      = jStr(j, "domain");
    out.title       = jStr(j, "title");
    out.opacity     = jDbl(j, "opacity", 0.58);
    out.has_heatmap = jBool(j, "has_heatmap", false);

    if (out.has_heatmap)
    {
        if (const auto hmIt = j.find("heatmap"); hmIt != j.end() && hmIt->is_object())
        {
            const auto& hm         = *hmIt;
            out.heatmap.nx         = std::max(0, jInt(hm, "nx", 0));
            out.heatmap.ny         = std::max(0, jInt(hm, "ny", 0));
            out.heatmap.min_x_mm   = jDbl(hm, "min_x_mm", 0.0);
            out.heatmap.min_y_mm   = jDbl(hm, "min_y_mm", 0.0);
            out.heatmap.max_x_mm   = jDbl(hm, "max_x_mm", 0.0);
            out.heatmap.max_y_mm   = jDbl(hm, "max_y_mm", 0.0);
            out.heatmap.min_val    = jDbl(hm, "min_val", 0.0);
            out.heatmap.max_val    = jDbl(hm, "max_val", 0.0);
            out.heatmap.unit       = jStr(hm, "unit");
            out.heatmap.title      = jStr(hm, "title");
            out.heatmap.layer_name = jStr(hm, "layer_name");
            out.heatmap.colormap   = jStr(hm, "colormap", "turbo");
            if (const auto valsIt = hm.find("values"); valsIt != hm.end() && valsIt->is_array())
            {
                out.heatmap.values.reserve(valsIt->size());
                for (const auto& v : *valsIt)
                {
                    const double d = v.is_number() ? v.get<double>() : 0.0;
                    out.heatmap.values.push_back(std::isfinite(d) ? d : 0.0);
                }
            }
            if (const auto maskIt = hm.find("mask"); maskIt != hm.end() && maskIt->is_array())
            {
                out.heatmap.mask.reserve(maskIt->size());
                for (const auto& v : *maskIt)
                {
                    if (v.is_number_integer())
                    {
                        const auto iv = v.get<std::int64_t>();
                        out.heatmap.mask.push_back(static_cast<std::uint8_t>(std::clamp<std::int64_t>(iv, 0, 255)));
                    }
                    else
                    {
                        out.heatmap.mask.push_back(0);
                    }
                }
            }
        }
    }
    if (const auto rsIt = j.find("risk_segments"); rsIt != j.end() && rsIt->is_array())
    {
        for (const auto& s : *rsIt)
        {
            if (!s.is_object()) continue;
            out.risk_segments.push_back({
                jDbl(s, "x1_mm", 0.0), jDbl(s, "y1_mm", 0.0),
                jDbl(s, "x2_mm", 0.0), jDbl(s, "y2_mm", 0.0),
                jDbl(s, "width_mm", 0.35),
                jStr(s, "layer_name", "F.Cu"),
                jStr(s, "severity", "warning"),
                jStr(s, "label"),
                jDbl(s, "metric_value", 0.0),
            });
        }
    }
    if (const auto hsIt = j.find("hotspots"); hsIt != j.end() && hsIt->is_array())
    {
        for (const auto& h : *hsIt)
        {
            if (!h.is_object()) continue;
            out.hotspots.push_back({
                jDbl(h, "x_mm", 0.0), jDbl(h, "y_mm", 0.0),
                jDbl(h, "radius_mm", 0.8),
                jStr(h, "severity", "warning"),
                jStr(h, "label"),
                jStr(h, "value_text"),
            });
        }
    }
    return true;
}

// ============================================================================
// SpdSparseSystem: Real CSR + SSOR Preconditioned Conjugate Gradient Solver
// ============================================================================

SpdSparseSystem::SpdSparseSystem(int num_unknowns)
{
    Reset(num_unknowns);
}

void SpdSparseSystem::Reset(int num_unknowns)
{
    m_n = std::max(0, num_unknowns);
    m_rows.assign(static_cast<std::size_t>(m_n), {});
    m_rhs.assign(static_cast<std::size_t>(m_n), 0.0);
    m_pinned.assign(static_cast<std::size_t>(m_n), false);
    m_pinVal.assign(static_cast<std::size_t>(m_n), 0.0);
}

void SpdSparseSystem::AddConductance(int i, int j, double g)
{
    if (i < 0 || i >= m_n || j < 0 || j >= m_n || i == j || g <= 0.0)
    {
        return;
    }
    m_rows[static_cast<std::size_t>(i)][i] += g;
    m_rows[static_cast<std::size_t>(j)][j] += g;
    m_rows[static_cast<std::size_t>(i)][j] -= g;
    m_rows[static_cast<std::size_t>(j)][i] -= g;
}

void SpdSparseSystem::AddDiagonal(int i, double g)
{
    if (i < 0 || i >= m_n || g == 0.0)
    {
        return;
    }
    m_rows[static_cast<std::size_t>(i)][i] += g;
}

void SpdSparseSystem::AddRhs(int i, double val)
{
    if (i < 0 || i >= m_n || val == 0.0)
    {
        return;
    }
    m_rhs[static_cast<std::size_t>(i)] += val;
}

void SpdSparseSystem::PinDirichlet(int i, double value)
{
    if (i < 0 || i >= m_n)
    {
        return;
    }
    m_pinned[static_cast<std::size_t>(i)] = true;
    m_pinVal[static_cast<std::size_t>(i)] = value;
}

void SpdSparseSystem::MultiplyRaw(const std::vector<double>& x, std::vector<double>& y) const
{
    y.assign(static_cast<std::size_t>(m_n), 0.0);
    for (int i = 0; i < m_n; ++i)
    {
        double sum = 0.0;
        for (const auto& [col, val] : m_rows[static_cast<std::size_t>(i)])
        {
            sum += val * x[static_cast<std::size_t>(col)];
        }
        y[static_cast<std::size_t>(i)] = sum;
    }
}

SparseSolveResult SpdSparseSystem::SolvePcg(double tol, int max_iters, double omega) const
{
    const auto t0 = std::chrono::steady_clock::now();
    SparseSolveResult res;
    if (m_n <= 0)
    {
        res.converged = true;
        res.relative_residual = 0.0;
        return res;
    }

    // Build exact symmetric Dirichlet-eliminated CSR representation:
    // For pinned rows i: row i becomes 1 * x_i = pinVal[i], and off-diagonal A(k, i) * pinVal[i] is moved to b[k].
    std::vector<int>    row_ptr(static_cast<std::size_t>(m_n) + 1, 0);
    std::vector<int>    col_idx;
    std::vector<double> values;
    std::vector<double> diag(static_cast<std::size_t>(m_n), 1.0);
    std::vector<double> b = m_rhs;

    std::size_t approxNnz = 0;
    for (int i = 0; i < m_n; ++i)
    {
        approxNnz += m_rows[static_cast<std::size_t>(i)].size() + 1;
    }
    col_idx.reserve(approxNnz);
    values.reserve(approxNnz);

    for (int i = 0; i < m_n; ++i)
    {
        row_ptr[static_cast<std::size_t>(i)] = static_cast<int>(col_idx.size());
        if (m_pinned[static_cast<std::size_t>(i)])
        {
            col_idx.push_back(i);
            values.push_back(1.0);
            diag[static_cast<std::size_t>(i)] = 1.0;
            b[static_cast<std::size_t>(i)]    = m_pinVal[static_cast<std::size_t>(i)];
            continue;
        }

        double rhsAdjust = 0.0;
        double dVal      = 0.0;
        for (const auto& [col, val] : m_rows[static_cast<std::size_t>(i)])
        {
            if (col == i)
            {
                dVal = val;
            }
            else if (m_pinned[static_cast<std::size_t>(col)])
            {
                rhsAdjust -= val * m_pinVal[static_cast<std::size_t>(col)];
            }
        }
        b[static_cast<std::size_t>(i)] += rhsAdjust;

        // Guard isolated floating islands with tiny regularization conductance so SPD holds
        if (std::abs(dVal) < 1e-18)
        {
            dVal = 1e-12;
        }
        diag[static_cast<std::size_t>(i)] = dVal;

        bool emittedDiag = false;
        for (const auto& [col, val] : m_rows[static_cast<std::size_t>(i)])
        {
            if (col == i)
            {
                col_idx.push_back(i);
                values.push_back(dVal);
                emittedDiag = true;
            }
            else if (!m_pinned[static_cast<std::size_t>(col)] && std::abs(val) > 0.0)
            {
                col_idx.push_back(col);
                values.push_back(val);
            }
        }
        if (!emittedDiag)
        {
            col_idx.push_back(i);
            values.push_back(dVal);
        }
    }
    row_ptr[static_cast<std::size_t>(m_n)] = static_cast<int>(col_idx.size());

    auto spmv = [&](const std::vector<double>& v, std::vector<double>& out)
    {
        for (int i = 0; i < m_n; ++i)
        {
            double s = 0.0;
            for (int k = row_ptr[static_cast<std::size_t>(i)]; k < row_ptr[static_cast<std::size_t>(i) + 1]; ++k)
            {
                s += values[static_cast<std::size_t>(k)] * v[static_cast<std::size_t>(col_idx[static_cast<std::size_t>(k)])];
            }
            out[static_cast<std::size_t>(i)] = s;
        }
    };

    // Symmetric Gauss-Seidel (SSOR) preconditioner M^-1 * r (preserves SPD symmetry for PCG!)
    const double w = std::clamp(omega, 0.5, 1.85);
    std::vector<double> tmp(static_cast<std::size_t>(m_n), 0.0);
    auto applySsor = [&](const std::vector<double>& r, std::vector<double>& z)
    {
        // Forward sweep: (D + w L) tmp = w r
        for (int i = 0; i < m_n; ++i)
        {
            double sum = 0.0;
            for (int k = row_ptr[static_cast<std::size_t>(i)]; k < row_ptr[static_cast<std::size_t>(i) + 1]; ++k)
            {
                const int c = col_idx[static_cast<std::size_t>(k)];
                if (c < i)
                {
                    sum += values[static_cast<std::size_t>(k)] * tmp[static_cast<std::size_t>(c)];
                }
            }
            tmp[static_cast<std::size_t>(i)] = (w * (r[static_cast<std::size_t>(i)] - sum)) / diag[static_cast<std::size_t>(i)];
        }
        // Diagonal scale: D * tmp
        for (int i = 0; i < m_n; ++i)
        {
            tmp[static_cast<std::size_t>(i)] *= diag[static_cast<std::size_t>(i)];
        }
        // Backward sweep: (D + w U) z = tmp
        for (int i = m_n - 1; i >= 0; --i)
        {
            double sum = 0.0;
            for (int k = row_ptr[static_cast<std::size_t>(i)]; k < row_ptr[static_cast<std::size_t>(i) + 1]; ++k)
            {
                const int c = col_idx[static_cast<std::size_t>(k)];
                if (c > i)
                {
                    sum += values[static_cast<std::size_t>(k)] * z[static_cast<std::size_t>(c)];
                }
            }
            z[static_cast<std::size_t>(i)] = (tmp[static_cast<std::size_t>(i)] - w * sum) / diag[static_cast<std::size_t>(i)];
        }
    };

    auto dot = [&](const std::vector<double>& a, const std::vector<double>& c) -> double
    {
        double s = 0.0;
        for (int i = 0; i < m_n; ++i)
        {
            s += a[static_cast<std::size_t>(i)] * c[static_cast<std::size_t>(i)];
        }
        return s;
    };

    // Initial guess: pinned nodes at exact values, free nodes at mean pinned value
    double pinMean = 0.0;
    int    pinCnt  = 0;
    for (int i = 0; i < m_n; ++i)
    {
        if (m_pinned[static_cast<std::size_t>(i)])
        {
            pinMean += m_pinVal[static_cast<std::size_t>(i)];
            ++pinCnt;
        }
    }
    if (pinCnt > 0) pinMean /= static_cast<double>(pinCnt);

    std::vector<double> x(static_cast<std::size_t>(m_n), pinMean);
    for (int i = 0; i < m_n; ++i)
    {
        if (m_pinned[static_cast<std::size_t>(i)])
        {
            x[static_cast<std::size_t>(i)] = m_pinVal[static_cast<std::size_t>(i)];
        }
    }

    std::vector<double> Ax(static_cast<std::size_t>(m_n), 0.0);
    std::vector<double> r(static_cast<std::size_t>(m_n), 0.0);
    std::vector<double> z(static_cast<std::size_t>(m_n), 0.0);
    std::vector<double> p(static_cast<std::size_t>(m_n), 0.0);
    std::vector<double> Ap(static_cast<std::size_t>(m_n), 0.0);

    spmv(x, Ax);
    for (int i = 0; i < m_n; ++i)
    {
        r[static_cast<std::size_t>(i)] = b[static_cast<std::size_t>(i)] - Ax[static_cast<std::size_t>(i)];
    }

    const double bNorm = std::max(1e-15, std::sqrt(dot(b, b)));
    double rNorm = std::sqrt(dot(r, r));
    if (rNorm / bNorm <= tol)
    {
        res.converged         = true;
        res.iterations        = 0;
        res.relative_residual = rNorm / bNorm;
        res.x                 = std::move(x);
        res.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return res;
    }

    applySsor(r, z);
    p = z;
    double rzOld = dot(r, z);

    int iter = 0;
    for (; iter < max_iters; ++iter)
    {
        spmv(p, Ap);
        const double pAp = dot(p, Ap);
        if (pAp <= 1e-30 || !std::isfinite(pAp))
        {
            break;
        }
        const double alpha = rzOld / pAp;
        for (int i = 0; i < m_n; ++i)
        {
            x[static_cast<std::size_t>(i)] += alpha * p[static_cast<std::size_t>(i)];
            r[static_cast<std::size_t>(i)] -= alpha * Ap[static_cast<std::size_t>(i)];
        }
        rNorm = std::sqrt(dot(r, r));
        if (rNorm / bNorm <= tol)
        {
            ++iter;
            break;
        }
        applySsor(r, z);
        const double rzNew = dot(r, z);
        if (std::abs(rzOld) < 1e-35 || !std::isfinite(rzNew))
        {
            break;
        }
        const double beta = rzNew / rzOld;
        for (int i = 0; i < m_n; ++i)
        {
            p[static_cast<std::size_t>(i)] = z[static_cast<std::size_t>(i)] + beta * p[static_cast<std::size_t>(i)];
        }
        rzOld = rzNew;
    }

    // Recompute exact true residual ||b - A*x||_2 / ||b||_2
    spmv(x, Ax);
    double trueResSq = 0.0;
    for (int i = 0; i < m_n; ++i)
    {
        const double d = b[static_cast<std::size_t>(i)] - Ax[static_cast<std::size_t>(i)];
        trueResSq += d * d;
    }
    const double relRes = std::sqrt(trueResSq) / bNorm;

    res.converged         = std::isfinite(relRes) && (relRes <= std::max(tol * 10.0, 1e-7));
    res.iterations        = iter;
    res.relative_residual = relRes;
    res.x                 = std::move(x);
    res.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (!res.converged)
    {
        res.error = "SSOR-PCG did not reach target residual (" + std::to_string(relRes) + ")";
    }
    return res;
}

}  // namespace lixteen::sim
