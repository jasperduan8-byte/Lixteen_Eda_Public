#pragma once

#include "lixteen/sim/sim_types.h"

#include <string>
#include <vector>

namespace lixteen::sim
{

struct ThermalPowerSourceSpec
{
    std::string ref;
    double      x_mm           = 0.0;
    double      y_mm           = 0.0;
    double      width_mm       = 4.0;
    double      height_mm      = 4.0;
    int         cu_layer_idx   = 0;
    double      power_w        = 0.5;
    double      r_theta_jb_c_w = 15.0;
    double      tj_max_c       = 125.0;
};

struct ThermalAnalysisRequest
{
    double                              ambient_temp_c        = 25.0;
    double                              h_conv_top_w_m2k      = 10.0;   ///< Natural ~8-12, forced air ~25-60
    double                              h_conv_bot_w_m2k      = 8.0;
    bool                                include_radiation     = true;
    double                              emissivity            = 0.85;
    double                              k_copper_w_mk         = 385.0;
    double                              k_fr4_w_mk            = 0.30;
    int                                 grid_nx               = 36;
    int                                 grid_ny               = 24;
    bool                                run_transient         = true;
    double                              transient_duration_s  = 180.0;
    int                                 transient_steps       = 24;
    bool                                export_calculix_inp   = false;
    std::string                         calculix_inp_path;
    std::vector<ThermalPowerSourceSpec> explicit_sources;
    // Optional Dirichlet fixed-temperature boundary edge (for analytical 1D/2D benchmarks)
    bool                                pin_left_edge_ambient = false;
};

struct ThermalComponentReport
{
    std::string ref;
    double      x_mm           = 0.0;
    double      y_mm           = 0.0;
    double      power_w        = 0.0;
    double      t_board_c      = 25.0;
    double      t_junction_c   = 25.0;
    double      tj_max_c       = 125.0;
    double      margin_c       = 100.0;
    bool        over_temp      = false;
};

struct ThermalAnalysisResult
{
    bool        ok = false;
    std::string solver_engine;
    double      elapsed_ms = 0.0;
    std::string error;

    double ambient_temp_c       = 25.0;
    double total_power_w        = 0.0;
    double max_board_temp_c     = 25.0;
    double min_board_temp_c     = 25.0;
    double avg_board_temp_c     = 25.0;
    double max_junction_temp_c  = 25.0;
    double energy_balance_err_pct = 0.0;
    int    fvm_nodes            = 0;
    int    fvm_layers           = 2;
    int    thermal_vias_modeled = 0;
    int    solver_iterations    = 0;
    double solver_residual      = 0.0;
    int    over_temp_count      = 0;

    std::vector<ThermalComponentReport> component_reports;
    HeatmapGrid2D                       top_temp_heatmap_c;
    HeatmapGrid2D                       bottom_temp_heatmap_c;

    // Transient warm-up curve (Backward Euler)
    std::vector<double> transient_time_s;
    std::vector<double> transient_tmax_c;
    std::vector<double> transient_tavg_c;

    std::string       calculix_inp_excerpt;
    SimOverlayPayload pcb_overlay;
};

ThermalAnalysisResult RunThermalAnalysis(const SimBoardSnapshot& board, const ThermalAnalysisRequest& req);

}  // namespace lixteen::sim
