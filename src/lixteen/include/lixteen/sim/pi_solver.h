#pragma once

#include "lixteen/sim/sim_types.h"

#include <string>
#include <vector>

namespace lixteen::sim
{

struct PiLoadSinkSpec
{
    std::string ref;
    double      x_mm      = 0.0;
    double      y_mm      = 0.0;
    int         cu_layer_idx = 0;
    double      current_a = 0.5;
};

struct PiDecapSpec
{
    std::string ref;
    double      c_f      = 100e-9;
    double      esr_ohm  = 0.025;
    double      esl_h    = 0.45e-9;
    double      mount_l_h = 0.30e-9;
};

struct PiAnalysisRequest
{
    std::string                 power_net          = "+3V3";
    std::string                 return_net         = "GND";
    double                      nominal_voltage_v  = 3.3;
    double                      total_load_a       = 2.0;
    double                      ambient_temp_c     = 25.0;
    double                      board_temp_c       = 55.0;   ///< Copper operating temperature for alpha=0.00393/K
    double                      max_ripple_pct     = 5.0;    ///< Target PDN ripple budget (%)
    double                      transient_step_a   = 1.0;    ///< Transient current step for Z_target
    double                      vrm_r_ohm          = 0.012;
    double                      vrm_l_nh           = 15.0;
    int                         grid_nx            = 48;
    int                         grid_ny            = 32;
    std::string                 vrm_source_ref;              ///< Optional explicit VRM ref (e.g. U1)
    std::vector<PiLoadSinkSpec> explicit_sinks;
    std::vector<PiDecapSpec>    explicit_decaps;
    double                      f_min_hz           = 10e3;
    double                      f_max_hz           = 1e9;
    double                      via_current_limit_a = 1.2;
};

struct PiViaCurrentReport
{
    double      x_mm        = 0.0;
    double      y_mm        = 0.0;
    std::string via_type    = "through";
    std::string top_layer   = "F.Cu";
    std::string bot_layer   = "B.Cu";
    double      current_a   = 0.0;
    double      limit_a     = 1.2;
    double      r_via_mohm  = 0.0;
    bool        overloaded  = false;
};

struct PiSinkVoltageReport
{
    std::string ref;
    double      x_mm        = 0.0;
    double      y_mm        = 0.0;
    double      current_a   = 0.0;
    double      voltage_v   = 0.0;
    double      drop_mv     = 0.0;
    double      drop_pct    = 0.0;
};

struct PiAnalysisResult
{
    bool        ok = false;
    std::string solver_engine;
    double      elapsed_ms = 0.0;
    std::string error;

    std::string power_net;
    double      nominal_voltage_v     = 3.3;
    double      copper_rho_ohm_m      = 1.68e-8;
    double      total_current_a       = 0.0;
    double      effective_dc_r_mohm   = 0.0;
    double      min_voltage_v         = 3.3;
    double      max_ir_drop_mv        = 0.0;
    double      max_ir_drop_pct       = 0.0;
    double      max_current_density_a_mm2 = 0.0;
    int         dcir_unknowns         = 0;
    int         dcir_iterations       = 0;
    double      dcir_residual         = 0.0;
    int         overloaded_via_count  = 0;

    std::vector<PiSinkVoltageReport> sink_reports;
    std::vector<PiViaCurrentReport>  via_reports;
    HeatmapGrid2D                    ir_drop_heatmap_mv;
    HeatmapGrid2D                    current_density_heatmap;

    // Real Ngspice AC PDN Impedance Z(f)
    double              z_target_ohm      = 0.165;
    double              z_peak_ohm        = 0.0;
    double              z_peak_freq_mhz   = 0.0;
    double              plane_cap_nf      = 0.0;
    int                 decap_count       = 0;
    bool                pdn_meets_target  = true;
    std::vector<double> pdn_freqs_hz;
    std::vector<double> pdn_z_ohm;

    SimOverlayPayload   pcb_overlay;
};

/// Compute temperature-adjusted copper resistivity: rho(T) = 1.68e-8 * (1 + 0.00393 * (T - 20)).
double CopperResistivityOhmM(double temp_c) noexcept;

/// Compute plated copper barrel resistance (Ohm) of a via with span height h_mm, drill d_mm, plating t_mm.
double ComputeViaBarrelResistanceOhm(double span_height_mm,
                                     double drill_mm,
                                     double plating_mm,
                                     double temp_c) noexcept;

PiAnalysisResult RunPiAnalysis(const SimBoardSnapshot& board, const PiAnalysisRequest& req);

}  // namespace lixteen::sim
