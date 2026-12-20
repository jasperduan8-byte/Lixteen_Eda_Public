#pragma once

#include "lixteen/sim/ngspice_runner.h"
#include "lixteen/sim/sim_types.h"

#include <string>
#include <vector>

namespace lixteen::sim
{

struct SiChannelSegment
{
    double      length_mm           = 0.0;
    double      width_mm            = 0.20;
    int         cu_layer_idx        = 0;
    std::string layer_name          = "F.Cu";
    double      z0_ohm              = 50.0;
    double      eff_er              = 3.8;
    double      td_ps_per_mm        = 6.5;
    double      r_dc_ohm_per_m      = 2.5;
    double      loss_tangent        = 0.02;
    bool        crosses_plane_split = false;
    double      x1_mm = 0.0, y1_mm = 0.0, x2_mm = 0.0, y2_mm = 0.0;
    // Optional via transition at the end of this segment
    bool        has_end_via       = false;
    std::string via_type          = "through";
    double      via_stub_mm       = 0.0;
    double      via_barrel_mm     = 0.0;
    double      via_drill_mm      = 0.25;
    double      via_dia_mm        = 0.55;
    double      via_x_mm          = 0.0;
    double      via_y_mm          = 0.0;
};

struct SiCoupledAggressor
{
    std::string net_name;
    double      coupled_length_mm = 0.0;
    double      spacing_mm        = 0.20;
    double      h_ref_mm          = 0.15;
    double      k_inductive       = 0.0;
    double      k_capacitive      = 0.0;
    int         cu_layer_idx      = 0;
};

struct SiAnalysisRequest
{
    std::string target_net;
    std::string partner_net;        ///< Optional diff-pair partner net
    double      bit_rate_gbps     = 1.0;
    double      v_swing_v         = 1.8;
    double      rise_time_ps      = 80.0;
    double      driver_z_ohm      = 50.0;
    double      termination_z_ohm = 50.0;
    double      rx_cap_pf         = 1.5;
    double      tdr_rise_ps       = 35.0;
    int         prbs_bits         = 28;
    double      f_min_hz          = 10e6;
    double      f_max_hz          = 10e9;
    std::string ibis_file_path;
    std::string ibis_model_name;
    std::string touchstone_file_path;
    // Optional direct channel override for analytical benchmark verification
    std::vector<SiChannelSegment>   explicit_segments;
    std::vector<SiCoupledAggressor> explicit_aggressors;
};

struct SiDiscontinuity
{
    double      distance_mm = 0.0;
    double      z_measured_ohm = 50.0;
    double      z_expected_ohm = 50.0;
    double      x_mm = 0.0;
    double      y_mm = 0.0;
    std::string cause;
    std::string severity = "warning";
};

struct SiAnalysisResult
{
    bool        ok = false;
    std::string solver_engine;
    double      elapsed_ms = 0.0;
    std::string error;

    std::string net_name;
    bool        is_differential        = false;
    double      total_length_mm        = 0.0;
    double      total_delay_ps         = 0.0;
    double      nominal_z0_ohm         = 50.0;
    int         via_count              = 0;
    double      max_via_stub_mm        = 0.0;
    double      predicted_stub_notch_ghz = 0.0;
    int         plane_split_count      = 0;

    // Real ngspice TDR step-response waveform
    std::vector<double> tdr_time_ps;
    std::vector<double> tdr_distance_mm;
    std::vector<double> tdr_z_ohm;
    double              tdr_z_min_ohm = 50.0;
    double              tdr_z_max_ohm = 50.0;

    // Real ngspice PRBS Eye Diagram (folded over 2 UI)
    double                           ui_ps = 1000.0;
    std::vector<std::vector<double>> eye_time_ps;     ///< folded traces x in [0, 2*UI]
    std::vector<std::vector<double>> eye_voltage_v;
    double                           eye_height_mv = 0.0;
    double                           eye_width_ps  = 0.0;
    double                           eye_width_ui  = 0.0;
    double                           jitter_pp_ps  = 0.0;

    // Real ngspice NEXT / FEXT crosstalk
    std::vector<SiCoupledAggressor> aggressors;
    double                          next_peak_pct = 0.0;
    double                          fext_peak_pct = 0.0;
    std::vector<double>             xtalk_time_ps;
    std::vector<double>             next_mv;
    std::vector<double>             fext_mv;

    // Real ngspice AC S21 / S11 frequency response
    std::vector<double> freqs_ghz;
    std::vector<double> s21_db;
    std::vector<double> s11_db;
    double              bw_3db_ghz         = 0.0;
    double              s21_nyquist_db     = 0.0;
    double              worst_s11_inband_db = -30.0;

    std::vector<SiChannelSegment> segments;
    std::vector<SiDiscontinuity>  discontinuities;
    SimOverlayPayload             pcb_overlay;
    std::string                   spice_netlist_excerpt;
};

SiAnalysisResult RunSiAnalysis(const SimBoardSnapshot& board, const SiAnalysisRequest& req);

}  // namespace lixteen::sim
