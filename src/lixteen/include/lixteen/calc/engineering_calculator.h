#pragma once

#include "lixteen/pcb/stackup_impedance.h"

#include <string>
#include <utility>
#include <vector>

namespace lixteen::calc
{

/// Standard E-series value snapping helpers (exact IEC 60063 E12 / E24 / E96 tables).
double SnapToE96(double value_ohms);
double SnapToE24(double value_ohms);
double SnapToE12(double value);

struct StandardPairSuggestion
{
    double r1_ohm    = 0.0;
    double r2_ohm    = 0.0;
    double actual_v  = 0.0;
    double error_pct = 0.0;
    double iq_ma     = 0.0;
};

/// Search best E96 standard resistor pairs for a target ratio k = Vout / Vin (divider) or Vout / Vfb = 1 + Rtop/Rbot (DCDC).
std::vector<StandardPairSuggestion> FindBestE96DividerPairs(
    double vin_v,
    double vout_target_v,
    double target_r_total_ohm = 20000.0,
    int    max_results        = 3);

std::vector<StandardPairSuggestion> FindBestE96DcdcFbPairs(
    double vfb_v,
    double vout_target_v,
    double rbot_pref_ohm = 10000.0,
    int    max_results   = 3);

// ============================================================================
// 1. RC Delay / Charging Time
// ============================================================================
enum class RcDelaySolveMode : int
{
    ForwardTime = 0,  ///< Given R, C, Vin, Vth -> solve tau, t_delay, t_10_90, fc
    ReverseR    = 1,  ///< Given t_delay, C, Vin, Vth -> solve R (+ E96)
    ReverseC    = 2,  ///< Given t_delay, R, Vin, Vth -> solve C (+ E12)
};

struct RcDelayInput
{
    RcDelaySolveMode mode      = RcDelaySolveMode::ForwardTime;
    double           r_ohm     = 10000.0;
    double           c_f       = 100e-9;
    double           vin_v     = 3.3;
    double           vth_v     = 2.0;
    double           t_delay_s = 1.0e-3;
};

struct RcDelayResult
{
    bool        ok = false;
    std::string error;
    double      r_ohm         = 0.0;
    double      r_e96_ohm     = 0.0;
    double      c_f           = 0.0;
    double      c_e12_f       = 0.0;
    double      tau_s         = 0.0;
    double      t_delay_s     = 0.0;
    double      t_10_90_s     = 0.0;
    double      fc_hz         = 0.0;
    double      vth_ratio_pct = 0.0;
    // Sampled step response V(t) for live plotting (t in [0, 5*tau])
    std::vector<double> curve_t_s;
    std::vector<double> curve_v;
};

RcDelayResult SolveRcDelay(const RcDelayInput& in);

// ============================================================================
// 2. Crystal Load / Bypass Capacitor
// ============================================================================
enum class CrystalCapSolveMode : int
{
    ReverseC1C2 = 0,  ///< Given target CL, Cstray -> solve symmetric C1 = C2 (+ E12)
    ForwardCL   = 1,  ///< Given C1, C2, Cstray -> solve effective CL
};

struct CrystalCapInput
{
    CrystalCapSolveMode mode        = CrystalCapSolveMode::ReverseC1C2;
    double              cl_target_pf = 12.0;
    double              c1_pf       = 18.0;
    double              c2_pf       = 18.0;
    double              c_stray_pf  = 3.0;
    double              freq_mhz    = 16.0;
    double              esr_ohm     = 60.0;
};

struct CrystalCapResult
{
    bool        ok = false;
    std::string error;
    double      cl_effective_pf = 0.0;
    double      c1_pf           = 0.0;
    double      c2_pf           = 0.0;
    double      c_std_e12_pf    = 0.0;
    double      cl_with_e12_pf  = 0.0;
    double      cl_err_pf       = 0.0;
    double      gm_crit_ms      = 0.0;  ///< Approximate critical transconductance (mA/V)
};

CrystalCapResult SolveCrystalLoadCap(const CrystalCapInput& in);

// ============================================================================
// 3. Resistor Voltage Divider (with optional load RL)
// ============================================================================
enum class DividerSolveMode : int
{
    ForwardVout = 0,  ///< Given Vin, R1, R2 (, RL) -> solve Vout, Iq, Rth, P1, P2
    ReverseR1   = 1,  ///< Given Vin, Vout, R2 (, RL) -> solve R1 (+ E96)
    ReverseR2   = 2,  ///< Given Vin, Vout, R1 (, RL) -> solve R2 (+ E96)
    AutoE96Pair = 3,  ///< Given Vin, Vout, Rtotal_pref -> best E96 (R1, R2) pairs
};

struct DividerInput
{
    DividerSolveMode mode        = DividerSolveMode::ForwardVout;
    double           vin_v       = 12.0;
    double           vout_v      = 3.3;
    double           r1_ohm      = 27000.0;
    double           r2_ohm      = 10000.0;
    double           r_load_ohm  = 0.0;    ///< <= 0 means open circuit (infinite load)
    double           r_total_pref_ohm = 30000.0;
};

struct DividerResult
{
    bool        ok = false;
    std::string error;
    double      r1_ohm       = 0.0;
    double      r2_ohm       = 0.0;
    double      r1_e96_ohm   = 0.0;
    double      r2_e96_ohm   = 0.0;
    double      vout_v       = 0.0;
    double      vout_e96_v   = 0.0;
    double      vout_err_pct = 0.0;
    double      r_thevenin_ohm = 0.0;
    double      iq_ma        = 0.0;
    double      p_r1_mw      = 0.0;
    double      p_r2_mw      = 0.0;
    double      attenuation_db = 0.0;
    std::vector<StandardPairSuggestion> e96_pairs;
};

DividerResult SolveResistorDivider(const DividerInput& in);

// ============================================================================
// 4. Parallel Equivalent Resistor
// ============================================================================
enum class ParallelRSolveMode : int
{
    ForwardReq = 0,  ///< Given R1, R2 (, R3, R4) -> solve Req
    ReverseR2  = 1,  ///< Given R1, Req_target (< R1) -> solve shunt R2 (+ E96)
};

struct ParallelRInput
{
    ParallelRSolveMode mode          = ParallelRSolveMode::ForwardReq;
    double             r1_ohm        = 10000.0;
    double             r2_ohm        = 10000.0;
    double             r3_ohm        = 0.0;   ///< <= 0 unused
    double             r4_ohm        = 0.0;   ///< <= 0 unused
    double             r_target_ohm  = 3300.0;
    double             v_applied_v   = 5.0;
};

struct ParallelRResult
{
    bool        ok = false;
    std::string error;
    double      r_eq_ohm       = 0.0;
    double      r_series_ohm   = 0.0;
    double      r2_solved_ohm  = 0.0;
    double      r2_e96_ohm     = 0.0;
    double      r_eq_with_e96  = 0.0;
    double      err_pct        = 0.0;
    double      total_i_ma     = 0.0;
    double      total_p_mw     = 0.0;
    int         active_count   = 2;
};

ParallelRResult SolveParallelResistor(const ParallelRInput& in);

// ============================================================================
// 5. Parallel / Series Equivalent Capacitor
// ============================================================================
enum class CapCombSolveMode : int
{
    ForwardBoth   = 0,  ///< Given C1, C2 (, C3, C4) -> solve C_parallel & C_series
    ReverseParC2  = 1,  ///< Given C1, C_target (> C1) -> solve parallel C2
    ReverseSerC2  = 2,  ///< Given C1, C_target (< C1) -> solve series C2
};

struct CapCombInput
{
    CapCombSolveMode mode        = CapCombSolveMode::ForwardBoth;
    double           c1_f        = 100e-9;
    double           c2_f        = 100e-9;
    double           c3_f        = 0.0;   ///< <= 0 unused
    double           c4_f        = 0.0;   ///< <= 0 unused
    double           c_target_f  = 150e-9;
};

struct CapCombResult
{
    bool        ok = false;
    std::string error;
    double      c_parallel_f   = 0.0;
    double      c_series_f     = 0.0;
    double      c2_solved_f    = 0.0;
    double      c2_e12_f       = 0.0;
    double      c_with_e12_f   = 0.0;
    double      err_pct        = 0.0;
    int         active_count   = 2;
};

CapCombResult SolveCapacitorCombination(const CapCombInput& in);

// ============================================================================
// 6. LED Current-Limiting Resistor & I2C Pull-Up Bounds
// ============================================================================
enum class LedI2cMode : int
{
    LedForwardR = 0,  ///< Given Vs, Vf, If -> solve R (+ E24), P_R
    LedReverseI = 1,  ///< Given Vs, Vf, R -> solve If, P_R
    I2cPullup   = 2,  ///< Given Vdd, Vol, Iol, Cbus, tr_max -> solve Rmin, Rmax, R_rec
};

struct LedI2cInput
{
    LedI2cMode mode        = LedI2cMode::LedForwardR;
    double     vs_v        = 3.3;
    double     vf_v        = 2.0;
    double     if_ma       = 10.0;
    double     r_ohm       = 130.0;
    // I2C params
    double     vol_max_v   = 0.4;
    double     iol_ma      = 3.0;
    double     cbus_pf     = 100.0;
    double     tr_max_ns   = 300.0;  ///< Fast-mode 400kHz = 300ns, Standard 100kHz = 1000ns
};

struct LedI2cResult
{
    bool        ok = false;
    std::string error;
    double      r_exact_ohm  = 0.0;
    double      r_e24_ohm    = 0.0;
    double      if_ma        = 0.0;
    double      p_res_mw     = 0.0;
    double      p_led_mw     = 0.0;
    // I2C outputs
    double      i2c_rmin_ohm = 0.0;
    double      i2c_rmax_ohm = 0.0;
    double      i2c_rrec_ohm = 0.0;
};

LedI2cResult SolveLedOrI2c(const LedI2cInput& in);

// ============================================================================
// 7. LC Resonance Frequency & Tank Impedance
// ============================================================================
enum class LcResSolveMode : int
{
    ForwardF0 = 0,  ///< Given L, C (, R_series) -> solve f0, Z0, Q, BW
    ReverseL  = 1,  ///< Given f0, C -> solve L
    ReverseC  = 2,  ///< Given f0, L -> solve C
};

enum class LcTopology { Series, Parallel };

struct LcResInput
{
    LcResSolveMode mode      = LcResSolveMode::ForwardF0;
    double         l_h       = 10e-6;
    double         c_f       = 100e-9;
    double         f0_hz     = 159154.94;
    double         r_ser_ohm = 1.0;
    LcTopology     topology = LcTopology::Series; // Existing calls used a series resistance.
    double         r_parallel_ohm = 10e3;         // Shunt loss across the ideal parallel tank.
};

struct LcResResult
{
    bool        ok = false;
    std::string error;
    double      l_h       = 0.0;
    double      c_f       = 0.0;
    double      f0_hz     = 0.0;
    double      z0_ohm    = 0.0;
    double      q_factor  = 0.0;
    double      bw_hz     = 0.0;
    double      xl_at_f0  = 0.0;
};

LcResResult SolveLcResonance(const LcResInput& in);

// ============================================================================
// 8. 1st-Order Low-Pass / High-Pass Filter (RC LPF / RC HPF / RL LPF / RL HPF)
// ============================================================================
enum class SimpleFilterKind : int
{
    RcLowPass  = 0,
    RcHighPass = 1,
    RlLowPass  = 2,
    RlHighPass = 3,
};

enum class SimpleFilterSolveMode : int
{
    ForwardFc  = 0,  ///< Given R, C (or L) -> solve fc, gain/phase at f_test
    ReverseR   = 1,  ///< Given fc, C (or L) -> solve R (+ E96)
    ReverseCL  = 2,  ///< Given fc, R -> solve C or L (+ E12)
};

struct SimpleFilterInput
{
    SimpleFilterKind      kind      = SimpleFilterKind::RcLowPass;
    SimpleFilterSolveMode mode      = SimpleFilterSolveMode::ForwardFc;
    double                r_ohm     = 1000.0;
    double                c_f       = 100e-9;
    double                l_h       = 10e-6;
    double                fc_hz     = 1591.55;
    double                f_test_hz = 10000.0;
};

struct SimpleFilterResult
{
    bool        ok = false;
    std::string error;
    double      r_ohm          = 0.0;
    double      r_e96_ohm      = 0.0;
    double      c_f            = 0.0;
    double      c_e12_f        = 0.0;
    double      l_h            = 0.0;
    double      fc_hz          = 0.0;
    double      tau_s          = 0.0;
    double      gain_test_db   = 0.0;
    double      phase_test_deg = 0.0;
    // Bode plot curve (log-spaced from fc/50 to fc*50)
    std::vector<double> bode_freqs_hz;
    std::vector<double> bode_mag_db;
    std::vector<double> bode_phase_deg;
};

SimpleFilterResult SolveSimpleFilter(const SimpleFilterInput& in);

// ============================================================================
// 9. Pi-Type Bandpass Filter (3rd-Order Coupled LC Resonator Pi Topology)
// ============================================================================
enum class PiBpfSolveMode : int
{
    SynthesizeFromSpec = 0,  ///< Reverse: Given f0, BW, Z0, response -> synthesize Cp1, Lp1, Ls, Cs, Cp2, Lp2
    AnalyzeComponents  = 1,  ///< Forward: Given Cp1, Lp1, Ls, Cs, Cp2, Lp2, Z0 -> exact ABCD S21(f), f0, fL, fH, BW
};

enum class PiBpfApprox : int
{
    Butterworth  = 0,  ///< Maximally flat (g1=1.0, g2=2.0, g3=1.0)
    Chebyshev01  = 1,  ///< 0.1 dB ripple (g1=1.0316, g2=1.1474, g3=1.0316)
    Chebyshev05  = 2,  ///< 0.5 dB ripple (g1=1.5963, g2=1.0967, g3=1.5963)
};

struct PiBpfInput
{
    PiBpfSolveMode mode    = PiBpfSolveMode::SynthesizeFromSpec;
    PiBpfApprox    approx  = PiBpfApprox::Butterworth;
    double         f0_hz   = 100e6;
    double         bw_hz   = 20e6;
    double         z0_ohm  = 50.0;
    // Component inputs for AnalyzeComponents mode
    double         cp1_f   = 159.15e-12;
    double         lp1_h   = 15.915e-9;
    double         ls_h    = 795.77e-9;
    double         cs_f    = 3.183e-12;
    double         cp2_f   = 159.15e-12;
    double         lp2_h   = 15.915e-9;
};

struct PiBpfResult
{
    bool        ok = false;
    std::string error;
    double      cp1_f      = 0.0;
    double      lp1_h      = 0.0;
    double      ls_h       = 0.0;
    double      cs_f       = 0.0;
    double      cp2_f      = 0.0;
    double      lp2_h      = 0.0;
    double      f0_hz      = 0.0;
    double      fl_3db_hz  = 0.0;
    double      fh_3db_hz  = 0.0;
    double      bw_3db_hz  = 0.0;
    double      q_loaded   = 0.0;
    double      il_at_f0_db = 0.0;
    double      rej_2f0_db  = 0.0;
    // Exact ABCD cascade transfer response |S21(f)| (dB)
    std::vector<double> freqs_hz;
    std::vector<double> s21_db;
    std::vector<double> s11_db;
};

PiBpfResult SolvePiBandpassFilter(const PiBpfInput& in);

// ============================================================================
// 10. DC-DC Output Voltage & FB Divider (with Cff & optional DAC/PWM margining)
// ============================================================================
enum class DcdcFbSolveMode : int
{
    ForwardVout = 0,  ///< Given Vfb, Rtop, Rbot -> solve Vout, tolerance band, Ifb
    ReverseRtop = 1,  ///< Given Vout, Vfb, Rbot -> solve Rtop (+ E96)
    ReverseRbot = 2,  ///< Given Vout, Vfb, Rtop -> solve Rbot (+ E96)
    AutoE96Pair = 3,  ///< Given Vout, Vfb, Rbot_pref -> best E96 (Rtop, Rbot) pairs
};

struct DcdcFbInput
{
    DcdcFbSolveMode mode         = DcdcFbSolveMode::ReverseRtop;
    double          vfb_v        = 0.80;
    double          vout_v       = 3.30;
    double          rtop_ohm     = 31250.0;
    double          rbot_ohm     = 10000.0;
    double          tol_pct      = 1.0;     ///< Resistor tolerance (+/- %)
    double          cff_pf       = 22.0;    ///< Optional feedforward capacitor across Rtop
    double          r_inj_ohm    = 0.0;     ///< Optional DAC/PWM injection resistor to FB (>0 to enable)
    double          vdac_v       = 0.0;
};

struct DcdcFbResult
{
    bool        ok = false;
    std::string error;
    double      rtop_ohm       = 0.0;
    double      rbot_ohm       = 0.0;
    double      rtop_e96_ohm   = 0.0;
    double      rbot_e96_ohm   = 0.0;
    double      vout_v         = 0.0;
    double      vout_e96_v     = 0.0;
    double      vout_err_pct   = 0.0;
    double      vout_min_tol_v = 0.0;
    double      vout_max_tol_v = 0.0;
    double      ifb_ua         = 0.0;
    double      p_div_mw       = 0.0;
    double      cff_fz_khz     = 0.0;
    double      cff_fp_khz     = 0.0;
    std::vector<StandardPairSuggestion> e96_pairs;
};

DcdcFbResult SolveDcdcFbDivider(const DcdcFbInput& in);

// ============================================================================
// 11. DC-DC Buck / Boost Inductor & Ripple Current Sizing
// ============================================================================
enum class DcdcPowerTopo : int
{
    Buck  = 0,
    Boost = 1,
};

enum class DcdcPowerSolveMode : int
{
    ReverseInductor = 0,  ///< Given Vin, Vout, Iout, fsw, ripple_ratio -> solve L, Ipeak, Irms, Cout_min
    ForwardRipple   = 1,  ///< Given Vin, Vout, Iout, fsw, L -> solve dIL, ripple_ratio, Ipeak, CCM/DCM
};

struct DcdcPowerInput
{
    DcdcPowerTopo      topo          = DcdcPowerTopo::Buck;
    DcdcPowerSolveMode mode          = DcdcPowerSolveMode::ReverseInductor;
    double             vin_v         = 12.0;
    double             vout_v        = 3.3;
    double             iout_a        = 2.0;
    double             fsw_hz        = 500e3;
    double             ripple_pct    = 30.0;   ///< Target dIL / IL_avg (%)
    double             l_h           = 6.8e-6;
    double             efficiency    = 0.90;
    double             vripple_mv    = 20.0;
};

struct DcdcPowerResult
{
    bool        ok = false;
    std::string error;
    double      duty_cycle    = 0.0;
    double      l_h           = 0.0;
    double      l_std_h       = 0.0;
    double      il_avg_a      = 0.0;
    double      delta_il_a    = 0.0;
    double      ripple_pct    = 0.0;
    double      i_peak_a      = 0.0;
    double      i_rms_a       = 0.0;
    double      i_sat_rec_a   = 0.0;
    double      cout_min_uf   = 0.0;
    bool        is_ccm        = true;
};

DcdcPowerResult SolveDcdcInductor(const DcdcPowerInput& in);

// ============================================================================
// 12. PCB Transmission Line Impedance (delegates directly to stackup_impedance.cpp)
// ============================================================================
enum class PcbImpSolveMode : int
{
    ForwardZ0    = 0,  ///< Given W (, S), H, T, Er -> compute Z0 / Zdiff, Zodd, Zeven, td
    ReverseWidth = 1,  ///< Given target Z0 / Zdiff, S, H, T, Er -> solve exact W
};

struct PcbImpInput
{
    PcbImpSolveMode              mode             = PcbImpSolveMode::ReverseWidth;
    lixteen::pcb::ImpedanceModelKind model        = lixteen::pcb::ImpedanceModelKind::CoatedMicrostrip;
    bool                         is_differential  = false;
    double                       target_ohms      = 50.0;
    double                       width_mm         = 0.25;
    double                       gap_mm           = 0.20;
    double                       h1_mm            = 0.20;   ///< Distance to primary reference plane
    double                       h2_mm            = 0.20;   ///< Distance to secondary plane (stripline)
    double                       cu_thickness_mm  = 0.035;
    double                       er               = 4.2;
    double                       cpw_ground_gap_mm = 0.25;
    double                       soldermask_mm    = 0.025;
    double                       soldermask_er    = 3.5;
};

struct PcbImpResult
{
    bool        ok = false;
    std::string error;
    double      width_mm       = 0.0;
    double      width_mil      = 0.0;
    double      gap_mm         = 0.0;
    double      gap_mil        = 0.0;
    double      z_ohms         = 0.0;
    double      z_single_ohms  = 0.0;
    double      z_odd_ohms     = 0.0;
    double      z_even_ohms    = 0.0;
    double      eff_er         = 0.0;
    double      delay_ps_mm    = 0.0;
    double      err_pct        = 0.0;
};

PcbImpResult SolvePcbImpedance(const PcbImpInput& in);

// ============================================================================
// 13. PCB Trace Current Capacity & Temperature Rise (IPC-2221 / IPC-2152)
// ============================================================================
enum class TraceCurrentSolveMode : int
{
    ReverseWidth   = 0,  ///< Given Current, TempRise, CuOz, Layer -> solve min W (mm / mil), R, dV
    ForwardCurrent = 1,  ///< Given Width, TempRise, CuOz, Layer -> solve max Current, R, dV
};

struct TraceCurrentInput
{
    TraceCurrentSolveMode mode          = TraceCurrentSolveMode::ReverseWidth;
    bool                  is_internal   = false;
    double                current_a     = 2.0;
    double                width_mm      = 0.50;
    double                copper_oz     = 1.0;
    double                temp_rise_c   = 10.0;
    double                ambient_c     = 25.0;
    double                length_mm     = 50.0;
};

struct TraceCurrentResult
{
    bool        ok = false;
    std::string error;
    double      width_mm       = 0.0;
    double      width_mil      = 0.0;
    double      current_a      = 0.0;
    double      area_mil2      = 0.0;
    double      resistance_mohm = 0.0;
    double      voltage_drop_mv = 0.0;
    double      power_loss_mw  = 0.0;
    double      current_density_a_mm2 = 0.0;
};

TraceCurrentResult SolvePcbTraceCurrent(const TraceCurrentInput& in);

// ============================================================================
// 14. Engineering Unit Conversions (Length/Copper, dBm/W/V, Freq/Period/Lambda)
// ============================================================================
struct LengthUnitResult
{
    double mm    = 0.0;
    double mil   = 0.0;
    double inch  = 0.0;
    double um    = 0.0;
    double cu_oz = 0.0;
};

LengthUnitResult ConvertLengthFromMm(double mm);

struct RfPowerUnitResult
{
    double dbm     = 0.0;
    double mw      = 0.0;
    double w       = 0.0;
    double v_rms   = 0.0;
    double v_pp    = 0.0;
    double z0_ohm  = 50.0;
};

RfPowerUnitResult ConvertRfPowerFromDbm(double dbm, double z0_ohm = 50.0);
RfPowerUnitResult ConvertRfPowerFromMw(double mw, double z0_ohm = 50.0);
RfPowerUnitResult ConvertRfPowerFromVrms(double vrms, double z0_ohm = 50.0);

struct FreqWaveUnitResult
{
    double freq_hz          = 0.0;
    double period_s         = 0.0;
    double lambda0_mm       = 0.0;
    double lambda_fr4_mm    = 0.0;
    double quarter_fr4_mm   = 0.0;
    double tenth_fr4_mm     = 0.0;
};

FreqWaveUnitResult ConvertFreqFromHz(double freq_hz, double er = 4.2);

}  // namespace lixteen::calc
