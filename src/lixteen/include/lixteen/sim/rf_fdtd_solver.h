#pragma once

#include "lixteen/sim/sim_types.h"

#include <complex>
#include <string>
#include <vector>

namespace lixteen::sim
{

enum class RfAntennaTopology : int
{
    AutoFromBoard  = 0,  ///< Extract copper tracks/zones on antenna_net + board ground keepout
    Ifa24Ghz       = 1,  ///< 2.45 GHz Inverted-F PCB Trace Antenna over FR4 keepout
    Meander24Ghz   = 2,  ///< 2.45 GHz Meander Monopole PCB Antenna
    MicrostripPatch = 3, ///< Microstrip Rectangular Patch Antenna over continuous ground plane
    HalfWaveDipole = 4,  ///< Canonical Half-Wave Dipole (analytical benchmark f0 = c / (2*L_eff))
};

struct RfAntennaRequest
{
    std::string       antenna_net          = "RF_ANT";
    std::string       ground_net           = "GND";
    RfAntennaTopology topology             = RfAntennaTopology::AutoFromBoard;
    double            center_freq_ghz      = 2.45;
    double            f_min_ghz            = 1.50;
    double            f_max_ghz            = 3.50;
    int               num_freq_points      = 81;
    double            port_z0_ohm          = 50.0;
    double            substrate_er         = 4.2;
    double            substrate_tan_d      = 0.02;
    double            substrate_h_mm       = 1.6;
    // Parametric dimensions (used when topology != AutoFromBoard or board lacks RF tracks)
    double            antenna_length_mm    = 28.0;
    double            antenna_width_mm     = 1.6;
    double            ground_keepout_mm    = 8.0;
    bool              include_via_fence    = true;
    int               fdtd_steps           = 520;
    double            cell_mm              = 1.5;   ///< 3D Yee grid spatial step (mm)
    bool              export_openems_xml   = false;
    std::string       openems_xml_path;
};

struct RfAntennaResult
{
    bool        ok = false;
    std::string solver_engine;
    double      elapsed_ms = 0.0;
    std::string error;

    // 3D Yee-Grid FDTD solver metrics
    int    grid_nx       = 0;
    int    grid_ny       = 0;
    int    grid_nz       = 0;
    double dt_ps         = 0.0;
    double cfl_ratio     = 0.0;
    int    time_steps    = 0;
    bool   stable        = true;
    int    pec_cells     = 0;
    int    via_fence_cnt = 0;

    // Broadband Frequency Sweep (DFT of Yee-Grid port V(t), I(t))
    std::vector<double>               freqs_ghz;
    std::vector<double>               s11_db;
    std::vector<double>               vswr;
    std::vector<std::complex<double>> z_in_ohm;
    std::vector<std::complex<double>> gamma_smith;  ///< Complex reflection coefficient for Smith Chart

    double resonant_freq_ghz  = 2.45;
    double min_s11_db         = 0.0;
    double min_vswr           = 99.0;
    double bw_10db_mhz        = 0.0;
    double z_at_resonance_r   = 50.0;
    double z_at_resonance_x   = 0.0;

    // 2D E-Plane & H-Plane Far-Field Radiation Patterns (0..360 deg, 5-deg steps)
    std::vector<double> pattern_angles_deg;
    std::vector<double> e_plane_gain_dbi;
    std::vector<double> h_plane_gain_dbi;
    // 3D Far-field grid (theta in [0..180], phi in [0..360])
    int                 ff_ntheta = 0;
    int                 ff_nphi   = 0;
    std::vector<double> ff_gain_3d_dbi;
    double              peak_directivity_dbi   = 0.0;
    double              peak_gain_dbi          = 0.0;
    double              radiation_efficiency_pct = 0.0;

    // Near-field |E(x, y)| top-surface heatmap for PCB GAL overlay
    HeatmapGrid2D     efield_heatmap_vm;
    std::string       openems_csx_xml;
    SimOverlayPayload pcb_overlay;
};

RfAntennaResult RunRfAntennaFdtd(const SimBoardSnapshot& board, const RfAntennaRequest& req);

}  // namespace lixteen::sim
