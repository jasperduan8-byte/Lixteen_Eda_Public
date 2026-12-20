#pragma once

#include <complex>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::sim
{

struct NgspiceVectorData
{
    std::string                       name;
    bool                              is_complex = false;
    std::vector<double>               real_values;
    std::vector<std::complex<double>> complex_values;
};

struct NgspiceRunResult
{
    bool                                    ok = false;
    std::string                             dll_path;
    std::string                             ngspice_version;
    double                                  elapsed_ms = 0.0;
    std::map<std::string, NgspiceVectorData> vectors;
    std::vector<std::string>                stdout_lines;
    std::string                             error;
};

/// Check whether shared ngspice.dll can be resolved and initialized on this machine.
bool IsNgspiceAvailable(std::string* outDllPath = nullptr);

/// Execute a real SPICE netlist in ngspice.dll (thread-safe, C-locale guarded) and extract vectors.
NgspiceRunResult RunNgspiceNetlist(const std::string&              netlist_text,
                                   const std::vector<std::string>& commands,
                                   const std::vector<std::string>& vector_names);

// ============================================================================
// Touchstone (.s1p / .s2p / .s4p) S-Parameter Parser
// ============================================================================

struct TouchstoneData
{
    bool                                           ok = false;
    int                                            num_ports = 2;
    double                                         ref_ohms  = 50.0;
    std::string                                    format    = "RI";  ///< RI | MA | DB
    std::vector<double>                            freqs_hz;
    /// s_params[freq_idx][row * num_ports + col]
    std::vector<std::vector<std::complex<double>>> s_params;
    std::string                                    error;

    /// Linearly interpolate complex S(row, col) at frequency f_hz (0-indexed ports).
    std::complex<double> SampleS(int row, int col, double f_hz) const;
};

TouchstoneData ParseTouchstoneText(std::string_view text, int port_hint = 2);
TouchstoneData ParseTouchstoneFile(const std::filesystem::path& path);

// ============================================================================
// IBIS (.ibs) Buffer Model Parser
// ============================================================================

struct IbisModelSummary
{
    bool                                      ok = false;
    std::string                               component_name;
    std::string                               model_name;
    std::string                               model_type = "I/O";
    double                                    c_comp_f   = 1.8e-12;
    double                                    v_supply   = 3.3;
    double                                    v_meas     = 1.65;
    double                                    r_out_rise_ohm = 38.0;
    double                                    r_out_fall_ohm = 36.0;
    double                                    rise_time_s    = 0.35e-9;
    double                                    fall_time_s    = 0.35e-9;
    std::vector<std::pair<double, double>>    rising_vt;   ///< (time_s, voltage_v)
    std::vector<std::pair<double, double>>    falling_vt;  ///< (time_s, voltage_v)
    std::string                               error;
};

IbisModelSummary ParseIbisText(std::string_view text, std::string_view preferred_model = {});
IbisModelSummary ParseIbisFile(const std::filesystem::path& path, std::string_view preferred_model = {});

}  // namespace lixteen::sim
