#pragma once

#include "lixteen/pcb/stackup_impedance.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lixteen::sim
{

struct SimPoint2D
{
    double x_mm = 0.0;
    double y_mm = 0.0;
};

struct SimTrackSeg
{
    std::string uuid;
    std::string net_name;
    std::string layer_name = "F.Cu";
    int         cu_layer_idx = 0;  ///< 0..31 in stackup order
    double      x1_mm = 0.0;
    double      y1_mm = 0.0;
    double      x2_mm = 0.0;
    double      y2_mm = 0.0;
    double      width_mm = 0.20;
};

struct SimVia
{
    std::string uuid;
    std::string net_name;
    double      x_mm = 0.0;
    double      y_mm = 0.0;
    double      diameter_mm = 0.55;
    double      drill_mm    = 0.25;
    double      plating_mm  = 0.025;  ///< Copper barrel plating thickness (default 25 um)
    std::string via_type    = "through";  ///< through | blind | buried | microvia
    std::string top_layer   = "F.Cu";
    std::string bot_layer   = "B.Cu";
    int         top_cu_idx  = 0;
    int         bot_cu_idx  = 1;
    std::string backdrill_mode = "none";  ///< none | top | bottom | both
    int         top_backdrill_cu_idx = -1;
    int         bot_backdrill_cu_idx = -1;
};

struct SimPad
{
    std::string      ref;
    std::string      pad_number;
    std::string      net_name;
    double           x_mm = 0.0;
    double           y_mm = 0.0;
    double           size_x_mm = 0.6;
    double           size_y_mm = 0.6;
    double           drill_mm  = 0.0;
    bool             is_tht    = false;
    bool             is_npth   = false;
    std::vector<int> cu_layer_indices;
};

struct SimZonePolygon
{
    std::string                          uuid;
    std::string                          net_name;
    std::string                          layer_name   = "In1.Cu";
    int                                  cu_layer_idx = 1;
    bool                                 is_filled    = true;
    double                               min_x_mm     = 0.0;
    double                               min_y_mm     = 0.0;
    double                               max_x_mm     = 0.0;
    double                               max_y_mm     = 0.0;
    std::vector<SimPoint2D>              outline_pts;
    std::vector<std::vector<SimPoint2D>> holes = {};

    /// Exact polygon + cutout-hole containment check (with edge tolerance `pad_tol_mm`),
    /// falling back to axis-aligned bounding box only when `outline_pts` has fewer than 3 vertices.
    bool ContainsPointMm(double x_mm, double y_mm, double pad_tol_mm = 0.0) const noexcept
    {
        if (!is_filled)
            return false;
        const double tol = std::max(0.0, pad_tol_mm);
        if (x_mm < min_x_mm - tol || x_mm > max_x_mm + tol ||
            y_mm < min_y_mm - tol || y_mm > max_y_mm + tol)
        {
            return false;
        }
        if (outline_pts.size() < 3)
            return true;

        auto pointInRing = [](double px, double py, const std::vector<SimPoint2D>& ring) noexcept -> bool
        {
            bool inside = false;
            const std::size_t n = ring.size();
            for (std::size_t i = 0, j = n - 1; i < n; j = i++)
            {
                const double xi = ring[i].x_mm, yi = ring[i].y_mm;
                const double xj = ring[j].x_mm, yj = ring[j].y_mm;
                const bool intersect = ((yi > py) != (yj > py)) &&
                                       (px < (xj - xi) * (py - yi) / ((yj - yi) + ((yj >= yi) ? 1e-18 : -1e-18)) + xi);
                if (intersect)
                    inside = !inside;
            }
            return inside;
        };

        auto minDistToRing = [](double px, double py, const std::vector<SimPoint2D>& ring) noexcept -> double
        {
            double best = 1e18;
            const std::size_t n = ring.size();
            for (std::size_t i = 0, j = n - 1; i < n; j = i++)
            {
                const double x1 = ring[j].x_mm, y1 = ring[j].y_mm;
                const double x2 = ring[i].x_mm, y2 = ring[i].y_mm;
                const double dx = x2 - x1;
                const double dy = y2 - y1;
                const double l2 = dx * dx + dy * dy;
                double d = 0.0;
                if (l2 < 1e-18)
                {
                    d = std::hypot(px - x1, py - y1);
                }
                else
                {
                    const double t = std::clamp(((px - x1) * dx + (py - y1) * dy) / l2, 0.0, 1.0);
                    d = std::hypot(px - (x1 + t * dx), py - (y1 + t * dy));
                }
                if (d < best)
                    best = d;
            }
            return best;
        };

        const bool inOuter = pointInRing(x_mm, y_mm, outline_pts) ||
                             (tol > 0.0 && minDistToRing(x_mm, y_mm, outline_pts) <= tol);
        if (!inOuter)
            return false;

        for (const auto& hole : holes)
        {
            if (hole.size() < 3)
                continue;
            if (pointInRing(x_mm, y_mm, hole) && minDistToRing(x_mm, y_mm, hole) > tol)
                return false;
        }
        return true;
    }
};

struct SimFootprintInfo
{
    std::string ref;
    std::string value;
    std::string fpid;
    double      x_mm = 0.0;
    double      y_mm = 0.0;
    double      min_x_mm = 0.0;
    double      min_y_mm = 0.0;
    double      max_x_mm = 0.0;
    double      max_y_mm = 0.0;
    std::string layer_name = "F.Cu";
    int         cu_layer_idx = 0;
    // Optional physics overrides (auto-inferred from ref/value if <= 0)
    double      power_w          = 0.0;
    double      r_theta_jb_c_w   = 18.0;
    double      tj_max_c         = 125.0;
    double      decap_c_f        = 0.0;   ///< >0 for capacitor decoupling model
    double      decap_esr_ohm    = 0.025;
    double      decap_esl_h      = 0.45e-9;
};

struct SimBoardSnapshot
{
    std::string                   project_name;
    lixteen::pcb::StackupSnapshot stackup;
    double                        min_x_mm = 0.0;
    double                        min_y_mm = 0.0;
    double                        max_x_mm = 60.0;
    double                        max_y_mm = 40.0;
    std::vector<SimPoint2D>       board_outline;
    std::vector<SimTrackSeg>      tracks;
    std::vector<SimVia>           vias;
    std::vector<SimPad>           pads;
    std::vector<SimZonePolygon>   zones;
    std::vector<SimFootprintInfo> footprints;

    void NormalizeStackupAndIndices();
};

/// Compute physical Z elevation (mm from board top surface) for copper layer cuIdx (0..N-1).
void ComputeCopperLayerZRangeMm(const lixteen::pcb::StackupSnapshot& stackup,
                                int                                  cuIdx,
                                double&                              outZTopMm,
                                double&                              outZBotMm);

/// Compute physical dielectric + copper distance (mm) between two copper layers.
double ComputeLayerToLayerDistanceMm(const lixteen::pcb::StackupSnapshot& stackup,
                                     int                                  cuIdxA,
                                     int                                  cuIdxB);

/// Compute remaining stub length (mm) for a via connecting signal layers [usedTopCu .. usedBotCu].
double ComputeViaStubLengthMm(const lixteen::pcb::StackupSnapshot& stackup,
                              const SimVia&                        via,
                              int                                  usedTopCu,
                              int                                  usedBotCu);

struct HeatmapGrid2D
{
    int                       nx = 0;
    int                       ny = 0;
    double                    min_x_mm = 0.0;
    double                    min_y_mm = 0.0;
    double                    max_x_mm = 0.0;
    double                    max_y_mm = 0.0;
    std::vector<double>       values;  ///< size == nx * ny (row-major y * nx + x)
    std::vector<std::uint8_t> mask;    ///< 1 = active copper/board cell, 0 = transparent
    double                    min_val = 0.0;
    double                    max_val = 0.0;
    std::string               unit;        ///< "mV", "V", "A/mm²", "°C", "V/m"
    std::string               title;
    std::string               layer_name;
    std::string               colormap = "turbo";  ///< turbo | inferno | viridis
};

struct RiskSegmentOverlay
{
    double      x1_mm = 0.0;
    double      y1_mm = 0.0;
    double      x2_mm = 0.0;
    double      y2_mm = 0.0;
    double      width_mm = 0.35;
    std::string layer_name = "F.Cu";
    std::string severity   = "warning";  ///< info | warning | error
    std::string label;
    double      metric_value = 0.0;
};

struct HotspotMarker
{
    double      x_mm = 0.0;
    double      y_mm = 0.0;
    double      radius_mm = 0.8;
    std::string severity  = "warning";  ///< info | warning | error
    std::string label;
    std::string value_text;
};

struct SimOverlayPayload
{
    bool                            clear_only = false;
    std::string                     domain;  ///< si | pi | thermal | rf
    std::string                     title;
    double                          opacity = 0.58;
    bool                            has_heatmap = false;
    HeatmapGrid2D                   heatmap;
    std::vector<RiskSegmentOverlay> risk_segments;
    std::vector<HotspotMarker>      hotspots;
    // Honest provenance flags (DeepSeek P0 #3: distinguish measured/board inputs from heuristic/template fallbacks)
    bool                            uses_assumed_power     = false;
    bool                            uses_template_geometry = false;
    std::string                     geometry_source_label;
};

/// Map normalized t in [0, 1] to RGBA (0..1) using perceptual Turbo / Inferno / Viridis palette.
void SampleColormapRgba(std::string_view colormap, double t, double alpha,
                        double& r, double& g, double& b, double& a);

std::string SerializeSimOverlayJson(const SimOverlayPayload& overlay);
bool        ParseSimOverlayJson(std::string_view json_str, SimOverlayPayload& out);

}  // namespace lixteen::sim
