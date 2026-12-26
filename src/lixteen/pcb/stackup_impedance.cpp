#include "lixteen/pcb/stackup_impedance.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#ifdef _MSC_VER
#pragma comment(lib, "winhttp.lib")
#endif
#elif defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
#include <curl/curl.h>
#ifdef __APPLE__
#include <CFNetwork/CFNetwork.h>
#include <CoreFoundation/CoreFoundation.h>
#endif
#endif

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

namespace lixteen::pcb
{
namespace
{

constexpr double kPi   = 3.14159265358979323846;
constexpr double kEta0 = 376.730313668; // Free-space wave impedance (ohms)
constexpr double kC0MmPerPs = 0.299792458; // Speed of light in mm/ps

using lixteen::util::ToLowerAscii;
using lixteen::util::ToUpperAscii;

std::string FormatMm(double v, int prec = 3)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(prec) << v;
    return oss.str();
}

std::string FormatOhms(double v)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1) << v;
    return oss.str();
}

// Arithmetic-Geometric Mean ratio K(k) / K(k') with k' = sqrt(1 - k^2)
double EllipticKRatio(double k)
{
    k = std::clamp(k, 1e-12, 1.0 - 1e-12);
    const double kp = std::sqrt(std::max(1e-24, 1.0 - k * k));

    auto agm = [](double b0) -> double
    {
        double a = 1.0;
        double b = std::max(1e-15, b0);
        for (int i = 0; i < 16; ++i)
        {
            const double next_a = 0.5 * (a + b);
            const double next_b = std::sqrt(a * b);
            a = next_a;
            b = next_b;
            if (std::abs(a - b) <= 1e-14 * a)
                break;
        }
        return a;
    };

    // K(k) = pi / (2 * agm(k')), K(k') = pi / (2 * agm(k))
    // => K(k) / K(k') = agm(k) / agm(kp)
    return agm(k) / agm(kp);
}

// Compute effective dielectric spacing and permittivity above and below a given copper layer
struct LayerEnvironment
{
    bool        is_outer_top    = false;
    bool        is_outer_bottom = false;
    int         upper_ref_cu    = -1;
    int         lower_ref_cu    = -1;
    double      h_upper_mm      = 0.0;
    double      er_upper        = 4.2;
    double      h_lower_mm      = 0.0;
    double      er_lower        = 4.2;
    double      copper_t_mm     = 0.035;
    double      soldermask_t_mm = 0.0;
    double      soldermask_er   = 3.5;
    std::string layer_name      = "F.Cu";
    std::string ref_label       = "In1.Cu";
};

LayerEnvironment ExtractLayerEnvironment(
    const StackupSnapshot& stackupIn,
    int                    cuIdx,
    int                    customUpperRef = -1,
    int                    customLowerRef = -1)
{
    StackupSnapshot s = stackupIn;
    s.NormalizeDefaultIfEmpty(std::max(2, s.copper_layer_count));

    const int n = std::max(2, s.copper_layer_count);
    cuIdx       = std::clamp(cuIdx, 0, n - 1);

    LayerEnvironment env;
    env.is_outer_top    = (cuIdx == 0);
    env.is_outer_bottom = (cuIdx == n - 1);
    env.copper_t_mm     = std::max(0.005, s.copper_layers[cuIdx].thickness_mm);
    env.layer_name      = s.copper_layers[cuIdx].layer_name;
    env.soldermask_er   = std::max(1.0, s.soldermask_er);
    if (env.is_outer_top)
        env.soldermask_t_mm = std::max(0.0, s.top_soldermask_mm);
    else if (env.is_outer_bottom)
        env.soldermask_t_mm = std::max(0.0, s.bottom_soldermask_mm);

    auto accumulateDielectricsBetween = [&](int fromCu, int toCu, double& outThicknessMm, double& outHarmonicEr)
    {
        const int lo = std::min(fromCu, toCu);
        const int hi = std::max(fromCu, toCu);
        double totalH = 0.0;
        double seriesCapDenom = 0.0; // sum(h_i / er_i) => series effective er = totalH / sum(h_i / er_i)
        for (int c = lo; c < hi; ++c)
        {
            if (c < static_cast<int>(s.dielectrics.size()))
            {
                const double dh = std::max(0.01, s.dielectrics[c].thickness_mm);
                const double er = std::max(1.0, s.dielectrics[c].epsilon_r);
                totalH += dh;
                seriesCapDenom += dh / er;
            }
            if (c > lo && c < hi && c < static_cast<int>(s.copper_layers.size()))
            {
                // Intermediate non-reference copper thickness contributes to physical spacing
                const double ch = std::max(0.0, s.copper_layers[c].thickness_mm);
                totalH += ch;
                seriesCapDenom += ch / 4.2;
            }
        }
        outThicknessMm = std::max(0.02, totalH);
        outHarmonicEr  = (seriesCapDenom > 1e-9) ? (totalH / seriesCapDenom) : 4.2;
    };

    if (cuIdx > 0)
    {
        env.upper_ref_cu = (customUpperRef >= 0 && customUpperRef < cuIdx) ? customUpperRef : (cuIdx - 1);
        accumulateDielectricsBetween(env.upper_ref_cu, cuIdx, env.h_upper_mm, env.er_upper);
    }
    if (cuIdx + 1 < n)
    {
        env.lower_ref_cu = (customLowerRef > cuIdx && customLowerRef < n) ? customLowerRef : (cuIdx + 1);
        accumulateDielectricsBetween(cuIdx, env.lower_ref_cu, env.h_lower_mm, env.er_lower);
    }

    if (env.is_outer_top)
    {
        env.ref_label = (env.lower_ref_cu >= 0) ? s.copper_layers[env.lower_ref_cu].layer_name : "B.Cu";
    }
    else if (env.is_outer_bottom)
    {
        env.ref_label = (env.upper_ref_cu >= 0) ? s.copper_layers[env.upper_ref_cu].layer_name : "F.Cu";
    }
    else
    {
        std::string up = (env.upper_ref_cu >= 0) ? s.copper_layers[env.upper_ref_cu].layer_name : "F.Cu";
        std::string lo = (env.lower_ref_cu >= 0) ? s.copper_layers[env.lower_ref_cu].layer_name : "B.Cu";
        env.ref_label  = up + " / " + lo;
    }

    return env;
}

// Hammerstad & Jensen (1980) microstrip forward calculation
struct MicrostripCore
{
    double z0    = 50.0;
    double e_eff = 3.2;
};

MicrostripCore CalcHammerstadMicrostrip(double w_mm, double h_mm, double t_mm, double er, double mask_t_mm, double mask_er, bool with_mask)
{
    const double h  = std::max(0.01, h_mm);
    const double w  = std::max(0.01, w_mm);
    const double t  = std::max(0.0, t_mm);
    const double u0 = w / h;

    double u = u0;
    if (t > 1e-5)
    {
        const double th = t / h;
        const double cothArg = std::sqrt(6.517 * u0);
        const double tanhVal = std::tanh(cothArg);
        const double coth2   = 1.0 / std::max(1e-6, tanhVal * tanhVal);
        const double dw1     = (th / kPi) * std::log(1.0 + (4.0 * std::exp(1.0)) / (th * coth2));
        const double dwr     = 0.5 * (1.0 + 1.0 / std::cosh(std::sqrt(std::max(0.0, er - 1.0)))) * dw1;
        u                    = u0 + dwr;
    }

    const double u4 = u * u * u * u;
    const double a  = 1.0
                     + (1.0 / 49.0) * std::log((u4 + (u / 52.0) * (u / 52.0)) / (u4 + 0.432))
                     + (1.0 / 18.7) * std::log(1.0 + std::pow(u / 18.1, 3.0));
    const double b  = 0.564 * std::pow(std::max(0.01, (er - 0.9) / (er + 3.0)), 0.053);

    const double e_eff_bare =
        0.5 * (er + 1.0) + 0.5 * (er - 1.0) * std::pow(1.0 + 10.0 / u, -a * b);

    const double f_u = 6.0 + (2.0 * kPi - 6.0) * std::exp(-std::pow(30.666 / u, 0.7528));
    const double z0_air = (kEta0 / (2.0 * kPi)) * std::log(f_u / u + std::sqrt(1.0 + (2.0 / u) * (2.0 / u)));

    double e_eff = e_eff_bare;
    if (with_mask && mask_t_mm > 1e-4 && mask_er > 1.0)
    {
        // IPC-2141 / conformal solder-mask loading factor (calibrated against Polar Si9000 coated microstrip)
        const double ratio_m = std::min(1.5, mask_t_mm / h);
        const double q_sm =
            0.22 * (1.0 - std::exp(-2.4 * ratio_m)) * (1.0 / (1.0 + 0.14 * u))
            * (1.0 + 0.25 * std::min(1.0, t / std::max(0.01, mask_t_mm)));
        e_eff = e_eff_bare + (mask_er - 1.0) * q_sm;
    }

    MicrostripCore res;
    res.e_eff = std::max(1.0, e_eff);
    res.z0    = z0_air / std::sqrt(res.e_eff);
    return res;
}

// Kirschning & Jansen (1984) edge-coupled microstrip
struct DiffPairCore
{
    double z0e    = 60.0;
    double z0o    = 45.0;
    double zdiff  = 90.0;
    double e_eff_o = 3.1;
};

DiffPairCore CalcKirschningCoupledMicrostrip(
    double w_mm,
    double s_mm,
    double h_mm,
    double t_mm,
    double er,
    double mask_t_mm,
    double mask_er,
    bool   with_mask)
{
    const double h = std::max(0.01, h_mm);
    const double s = std::max(0.01, s_mm);

    // First compute isolated single microstrip (Hammerstad) at W and effective t-adjusted width
    const double u0 = std::max(0.02, w_mm / h);
    double       u  = u0;
    if (t_mm > 1e-5)
    {
        const double th      = t_mm / h;
        const double tanhVal = std::tanh(std::sqrt(6.517 * u0));
        const double coth2   = 1.0 / std::max(1e-6, tanhVal * tanhVal);
        const double dw1     = (th / kPi) * std::log(1.0 + (4.0 * std::exp(1.0)) / (th * coth2));
        const double dwr     = 0.5 * (1.0 + 1.0 / std::cosh(std::sqrt(std::max(0.0, er - 1.0)))) * dw1;
        u                    = std::max(0.02, u0 + dwr);
    }

    // Reduce effective gap slightly when thick copper faces neighbor across soldermask/air
    const double eff_s_mm = std::max(0.015, s - 0.15 * std::min(s * 0.5, t_mm));
    const double g        = std::clamp(eff_s_mm / h, 0.02, 40.0);

    const MicrostripCore single_bare = CalcHammerstadMicrostrip(w_mm, h, t_mm, er, 0.0, 1.0, false);
    const double         z0          = single_bare.z0;
    const double         e_eff       = single_bare.e_eff;

    // Even-mode effective permittivity (Kirschning & Jansen 1984)
    const double v = u * (20.0 + g * g) / (10.0 + g * g) + g * std::exp(-g);
    const double v4 = v * v * v * v;
    const double a_v = 1.0 + (1.0 / 49.0) * std::log((v4 + (v / 52.0) * (v / 52.0)) / (v4 + 0.432))
                       + (1.0 / 18.7) * std::log(1.0 + std::pow(v / 18.1, 3.0));
    const double b_er = 0.564 * std::pow(std::max(0.01, (er - 0.9) / (er + 3.0)), 0.053);
    const double e_eff_e = 0.5 * (er + 1.0) + 0.5 * (er - 1.0) * std::pow(1.0 + 10.0 / v, -a_v * b_er);

    // Odd-mode effective permittivity
    const double d_o = 0.593 + 0.694 * std::exp(-0.562 * u);
    const double b_o = 0.747 * er / (0.15 + er);
    const double c_o = b_o - (b_o - 0.207) * std::exp(-0.414 * u);
    const double a_o = 0.7287 * (e_eff - 0.5 * (er + 1.0)) * (1.0 - std::exp(-0.179 * u));
    double       e_eff_o = (0.5 * (er + 1.0) + a_o - e_eff) * std::exp(-c_o * std::pow(g, d_o)) + e_eff;

    // Even-mode impedance
    const double q1  = 0.8695 * std::pow(u, 0.194);
    const double q2  = 1.0 + 0.7519 * g + 0.189 * std::pow(g, 2.31);
    const double q3  = 0.1975 + std::pow(16.6 + std::pow(8.4 / g, 6.0), -0.387)
                       + (1.0 / 241.0) * std::log(std::pow(g, 10.0) / (1.0 + std::pow(g / 3.4, 10.0)));
    const double q4  = (2.0 * q1 / q2)
                       * (1.0 / (std::exp(-g) * std::pow(u, q3) + (2.0 - std::exp(-g)) * std::pow(u, -q3)));
    const double z0e = z0 * std::sqrt(e_eff / std::max(1.0, e_eff_e))
                       / std::max(0.1, 1.0 - (z0 / kEta0) * std::sqrt(e_eff) * q4);

    // Odd-mode impedance (Kirschning & Jansen)
    const double q5  = 1.794 + 1.14 * std::log(1.0 + 0.638 / (g + 0.517 * std::pow(g, 2.43)));
    const double q6  = 0.2305 + (1.0 / 281.3) * std::log(std::pow(g, 10.0) / (1.0 + std::pow(g / 5.8, 10.0)))
                       + (1.0 / 5.1) * std::log(1.0 + 0.598 * std::pow(g, 1.154));
    const double q7  = (10.0 + 190.0 * g * g) / (1.0 + 82.3 * g * g * g);
    const double q8  = std::exp(-6.5 - 0.95 * std::log(g) - std::pow(g / 0.15, 5.0));
    const double q9  = std::log(q7) * (q8 + 1.0 / 16.5);
    const double q10 = (q2 * q4 - q5 * std::exp(std::log(u) * q6 * std::pow(u, -q9))) / q2;

    double z0o_bare = z0 * std::sqrt(e_eff / std::max(1.0, e_eff_o))
                      / std::max(0.1, 1.0 - (z0 / kEta0) * std::sqrt(e_eff) * q10);

    // Conformal solder-mask coating adjustment (fills between edge-coupled diff traces -> stronger odd-mode coupling!)
    if (with_mask && mask_t_mm > 1e-4 && mask_er > 1.0)
    {
        const double ratio_m = std::min(1.5, mask_t_mm / h);
        // Odd mode has electric field concentrated in the narrow gap S -> extra soldermask loading
        const double gap_fill = std::exp(-0.55 * g);
        const double q_sm_o =
            (0.24 * (1.0 - std::exp(-2.4 * ratio_m)) * (1.0 / (1.0 + 0.14 * u))
             + 0.22 * gap_fill * std::min(1.0, (mask_t_mm + t_mm) / std::max(0.02, s)))
            * 1.0;
        const double e_eff_o_coated = std::max(e_eff_o, e_eff_o + (mask_er - 1.0) * q_sm_o);
        z0o_bare *= std::sqrt(e_eff_o / e_eff_o_coated);
        e_eff_o = e_eff_o_coated;
    }

    DiffPairCore out;
    out.z0e     = z0e;
    out.z0o     = z0o_bare;
    out.zdiff   = 2.0 * z0o_bare;
    out.e_eff_o = e_eff_o;
    return out;
}

// Symmetric stripline (Cohn/Wheeler) for plate-to-plate total dielectric B_no_t + t = b
double CalcSymmetricStriplineZeroThickness(double w_eff_mm, double b_mm, double er)
{
    const double k = std::clamp(std::tanh((kPi * w_eff_mm) / (2.0 * b_mm)), 1e-9, 1.0 - 1e-12);
    const double kr = EllipticKRatio(k); // K(k) / K(k')
    return (kEta0 / (4.0 * std::sqrt(std::max(1.0, er)))) * (1.0 / std::max(1e-9, kr));
}

double StriplineEffectiveWidth(double w_mm, double t_mm, double b_mm)
{
    if (t_mm <= 1e-6)
        return w_mm;
    const double tb = std::clamp(t_mm / std::max(0.01, b_mm), 0.0, 0.45);
    const double x  = std::max(1e-6, 1.0 - tb);
    return std::max(0.01, w_mm + std::min(b_mm * 0.4, (t_mm / kPi) * std::log(1.0 + 2.0 * (1.0 / x))));
}

// Asymmetric/Symmetric Stripline single-ended (IPC-2141 / Wadell dual-plane capacitance synthesis)
double CalcStriplineZ0(double w_mm, double t_mm, double h1_mm, double er1, double h2_mm, double er2, double& outEffEr)
{
    const double h1 = std::max(0.02, h1_mm);
    const double h2 = std::max(0.02, h2_mm);
    const double b1 = 2.0 * h1 + t_mm;
    const double b2 = 2.0 * h2 + t_mm;

    const double wEff1 = StriplineEffectiveWidth(w_mm, t_mm, b1);
    const double wEff2 = StriplineEffectiveWidth(w_mm, t_mm, b2);

    const double z1 = CalcSymmetricStriplineZeroThickness(wEff1, b1, er1);
    const double z2 = CalcSymmetricStriplineZeroThickness(wEff2, b2, er2);

    // Parallel plate + fringing capacitance to top & bottom reference planes adds in parallel:
    // Y_total = 0.5 * Y_sym(2*h1) + 0.5 * Y_sym(2*h2)
    // Verify: when h1 == h2 and er1 == er2, z1 == z2 => 0.5*(1/z1 + 1/z1) = 1/z1 (EXACT match!)
    // When h1 << h2 (highly offset), upper plane carries (1/z1) share of capacitance
    const double y_tot = 0.5 * (1.0 / std::max(0.1, z1) + 1.0 / std::max(0.1, z2));

    // Effective homogeneous er weighted by capacitance conductance (1/h1 vs 1/h2)
    const double w1 = 1.0 / h1;
    const double w2 = 1.0 / h2;
    outEffEr        = (w1 * er1 + w2 * er2) / (w1 + w2);
    return 1.0 / std::max(1e-6, y_tot);
}

// Cohn (1955) Coupled Stripline Odd/Even Mode supporting symmetric and offset planes
DiffPairCore CalcCoupledStripline(
    double w_mm,
    double s_mm,
    double t_mm,
    double h1_mm,
    double er1,
    double h2_mm,
    double er2)
{
    const double h1 = std::max(0.02, h1_mm);
    const double h2 = std::max(0.02, h2_mm);
    const double s  = std::max(0.015, s_mm);

    auto symCoupledOdd = [&](double h_sym, double er_sym) -> std::pair<double, double>
    {
        const double b    = 2.0 * h_sym + t_mm;
        const double wEff = StriplineEffectiveWidth(w_mm, t_mm, b);
        const double sEff = std::max(0.01, s - std::min(s * 0.4, 0.35 * t_mm));

        const double tw = std::tanh((kPi * wEff) / (2.0 * b));
        const double ts = std::tanh((kPi * (wEff + sEff)) / (2.0 * b));

        const double ke = std::clamp(tw * ts, 1e-9, 1.0 - 1e-12);
        const double ko = std::clamp(tw / std::max(1e-9, ts), 1e-9, 1.0 - 1e-12);

        const double z0e = (kEta0 / (4.0 * std::sqrt(std::max(1.0, er_sym)))) * (1.0 / std::max(1e-9, EllipticKRatio(ke)));
        const double z0o = (kEta0 / (4.0 * std::sqrt(std::max(1.0, er_sym)))) * (1.0 / std::max(1e-9, EllipticKRatio(ko)));
        return {z0e, z0o};
    };

    const auto [z0e_1, z0o_1] = symCoupledOdd(h1, er1);
    const auto [z0e_2, z0o_2] = symCoupledOdd(h2, er2);

    const double y0e = 0.5 * (1.0 / std::max(0.1, z0e_1) + 1.0 / std::max(0.1, z0e_2));
    const double y0o = 0.5 * (1.0 / std::max(0.1, z0o_1) + 1.0 / std::max(0.1, z0o_2));

    const double w1 = 1.0 / h1;
    const double w2 = 1.0 / h2;

    DiffPairCore out;
    out.z0e     = 1.0 / std::max(1e-6, y0e);
    out.z0o     = 1.0 / std::max(1e-6, y0o);
    out.zdiff   = 2.0 * out.z0o;
    out.e_eff_o = (w1 * er1 + w2 * er2) / (w1 + w2);
    return out;
}

// Grounded Coplanar Waveguide Single (Ghione & Naldi conformal mapping)
MicrostripCore CalcGcpwSingle(
    double w_mm,
    double g_mm,
    double h_mm,
    double t_mm,
    double er,
    double mask_t_mm,
    double mask_er,
    bool   with_mask)
{
    const double h = std::max(0.015, h_mm);
    const double g = std::max(0.025, g_mm);
    const double w = std::max(0.02, w_mm);

    // Thick copper pulls trace and coplanar ground walls closer effectively
    const double dt = (t_mm > 1e-5) ? (t_mm / kPi) * std::log(1.0 + 4.0 * kPi * g / t_mm) * 0.25 : 0.0;
    const double wt = w + dt;
    const double gt = std::max(0.015, g - dt);

    const double a0 = wt * 0.5;
    const double b0 = a0 + gt;

    const double k0 = std::clamp(a0 / b0, 1e-9, 1.0 - 1e-12);
    const double k1 = std::clamp(std::tanh((kPi * a0) / (2.0 * h)) / std::max(1e-9, std::tanh((kPi * b0) / (2.0 * h))),
                                 1e-9, 1.0 - 1e-12);

    const double r0 = EllipticKRatio(k0); // K(k0) / K(k0')
    const double r1 = EllipticKRatio(k1); // K(k1) / K(k1')

    // Effective dielectric constant
    const double q_sub = (r1 / std::max(1e-9, r0)) / (1.0 + r1 / std::max(1e-9, r0));
    double e_eff       = 1.0 + (er - 1.0) * q_sub;

    if (with_mask && mask_t_mm > 1e-4 && mask_er > 1.0)
    {
        const double slot_fill = 0.28 * (1.0 - std::exp(-2.2 * (mask_t_mm + t_mm) / std::max(0.02, g)));
        e_eff += (mask_er - 1.0) * slot_fill * (1.0 - q_sub);
    }

    const double z0 = (kEta0 / (2.0 * std::sqrt(std::max(1.0, e_eff)))) * (1.0 / std::max(1e-9, r0 + r1));

    MicrostripCore out;
    out.z0    = z0;
    out.e_eff = std::max(1.0, e_eff);
    return out;
}

bool WildcardMatchIcase(std::string_view pat, std::string_view text)
{
    const std::string p = ToLowerAscii(pat);
    const std::string s = ToLowerAscii(text);
    size_t            pi = 0, si = 0, star = std::string::npos, match = 0;
    while (si < s.size())
    {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == s[si]))
        {
            ++pi;
            ++si;
        }
        else if (pi < p.size() && p[pi] == '*')
        {
            star  = pi++;
            match = si;
        }
        else if (star != std::string::npos)
        {
            pi = star + 1;
            si = ++match;
        }
        else
        {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '*')
    {
        ++pi;
    }
    return pi == p.size();
}

} // namespace

double StackupSnapshot::TotalThicknessMm() const noexcept
{
    double sum = std::max(0.0, top_soldermask_mm) + std::max(0.0, bottom_soldermask_mm);
    for (const auto& cu : copper_layers)
    {
        sum += std::max(0.0, cu.thickness_mm);
    }
    for (const auto& di : dielectrics)
    {
        sum += std::max(0.0, di.thickness_mm);
    }
    return sum;
}

void StackupSnapshot::NormalizeDefaultIfEmpty(int aCopperLayers)
{
    int raw = (copper_layer_count >= 2) ? copper_layer_count : aCopperLayers;
    raw     = std::clamp(raw, 2, kMaxCopperLayers);
    const int n = std::clamp(((raw + 1) / 2) * 2, 2, kMaxCopperLayers);
    copper_layer_count = n;
    if (static_cast<int>(copper_layers.size()) != n)
    {
        copper_layers.clear();
        for (int i = 0; i < n; ++i)
        {
            StackupCopperLayer cu;
            cu.copper_index = i;
            if (i == 0)
                cu.layer_name = "F.Cu";
            else if (i == n - 1)
                cu.layer_name = "B.Cu";
            else
                cu.layer_name = "In" + std::to_string(i) + ".Cu";
            cu.thickness_mm = (i == 0 || i == n - 1) ? 0.035 : 0.0175;
            if (n == 2)
                cu.is_plane_hint = (i == 1);
            else if (n == 4)
                cu.is_plane_hint = (i == 1 || i == 2);
            else
                cu.is_plane_hint = (i == 1 || i == n - 2 || (i >= 3 && i <= n - 4 && (i % 3 == 0 || i == n / 2 || i == n / 2 - 1)));
            copper_layers.push_back(std::move(cu));
        }
    }
    if (static_cast<int>(dielectrics.size()) != std::max(1, n - 1))
    {
        dielectrics.clear();
        const int nd = std::max(1, n - 1);
        const double targetBoardMm = (n <= 6) ? 1.60 : (n <= 12 ? 1.60 : (n <= 20 ? 2.00 : (n <= 24 ? 2.40 : 3.00)));
        const double cuTotalMm     = 2.0 * 0.035 + std::max(0, n - 2) * 0.0175 + 0.05;
        const double remDielMm     = std::max(0.25, targetBoardMm - cuTotalMm);
        const int    ppCount       = (nd + 1) / 2;
        const int    coreCount     = std::max(1, nd - ppCount);
        const double ppThick       = (n <= 8) ? 0.0994 : (n <= 16 ? 0.088 : 0.0764);
        const double coreThick     = std::clamp((remDielMm - ppCount * ppThick) / coreCount, 0.065, 1.265);
        for (int i = 0; i < nd; ++i)
        {
            StackupDielectricLayer d;
            if (n == 2)
            {
                d.type_name    = "core";
                d.material     = "FR4 Core";
                d.thickness_mm = 1.53;
                d.epsilon_r    = 4.5;
            }
            else if (i % 2 == 0)
            {
                d.type_name    = "prepreg";
                d.material     = (ppThick <= 0.08) ? "FR4-PP 1080" : "FR4-PP 3313";
                d.thickness_mm = ppThick;
                d.epsilon_r    = (ppThick <= 0.08) ? 3.91 : 4.10;
            }
            else
            {
                d.type_name    = "core";
                d.material     = "FR4-Core";
                d.thickness_mm = (n == 4) ? 1.265 : coreThick;
                d.epsilon_r    = 4.6;
            }
            d.loss_tangent = (n >= 10) ? 0.014 : 0.02;
            dielectrics.push_back(std::move(d));
        }
    }
}

std::vector<HdiViaSpanPreset> BuildDefaultHdiViaSpans(int aCopperLayers, std::string_view aHdiMode)
{
    const int n = std::clamp(((std::max(2, aCopperLayers) + 1) / 2) * 2, 2, kMaxCopperLayers);
    auto layerName = [&](int idx) -> std::string
    {
        if (idx <= 0) return "F.Cu";
        if (idx >= n - 1) return "B.Cu";
        return "In" + std::to_string(idx) + ".Cu";
    };

    const std::string mode = ToLowerAscii(aHdiMode);
    std::vector<HdiViaSpanPreset> spans;
    spans.push_back({"through", "F.Cu", "B.Cu", (n >= 10 ? 0.45 : 0.55), (n >= 10 ? 0.20 : 0.25), 1.0});

    if (n < 4 || mode.empty() || mode == "none" || mode == "standard" || mode == "pth")
    {
        return spans;
    }

    if (mode == "1_n_1" || mode == "1-n-1" || mode == "hdi1" || mode == "blind_buried")
    {
        spans.push_back({"microvia", layerName(0), layerName(1), 0.22, 0.10, 0.72});
        spans.push_back({"microvia", layerName(n - 2), layerName(n - 1), 0.22, 0.10, 0.72});
        if (n >= 4)
        {
            spans.push_back({"buried", layerName(1), layerName(n - 2), 0.40, 0.20, 0.85});
        }
        return spans;
    }

    if (mode == "2_n_2" || mode == "2-n-2" || mode == "hdi2")
    {
        spans.push_back({"microvia", layerName(0), layerName(1), 0.20, 0.10, 0.68});
        spans.push_back({"microvia", layerName(n - 2), layerName(n - 1), 0.20, 0.10, 0.68});
        if (n >= 6)
        {
            spans.push_back({"microvia", layerName(1), layerName(2), 0.20, 0.10, 0.74});
            spans.push_back({"microvia", layerName(n - 3), layerName(n - 2), 0.20, 0.10, 0.74});
            spans.push_back({"blind", layerName(0), layerName(2), 0.35, 0.15, 0.80});
            spans.push_back({"blind", layerName(n - 3), layerName(n - 1), 0.35, 0.15, 0.80});
            spans.push_back({"buried", layerName(2), layerName(n - 3), 0.40, 0.20, 0.86});
        }
        else
        {
            spans.push_back({"buried", layerName(1), layerName(n - 2), 0.40, 0.20, 0.85});
        }
        return spans;
    }

    if (mode == "any_layer" || mode == "any-layer" || mode == "anv" || mode == "hdi_any")
    {
        for (int i = 0; i + 1 < n; ++i)
        {
            const bool isOuterAdj = (i == 0 || i + 1 == n - 1);
            spans.push_back({
                isOuterAdj ? "microvia" : "buried",
                layerName(i),
                layerName(i + 1),
                0.20,
                0.10,
                isOuterAdj ? 0.65 : 0.72,
            });
        }
        if (n >= 6)
        {
            spans.push_back({"blind", layerName(0), layerName(2), 0.32, 0.15, 0.82});
            spans.push_back({"blind", layerName(n - 3), layerName(n - 1), 0.32, 0.15, 0.82});
            spans.push_back({"buried", layerName(1), layerName(n - 2), 0.38, 0.20, 0.88});
        }
        return spans;
    }

    return spans;
}

const std::vector<JlcpcbStackupPreset>& BuiltInJlcpcbStackupPresets()
{
    static const std::vector<JlcpcbStackupPreset> kPresets = []()
    {
        std::vector<JlcpcbStackupPreset> v;

        auto make2L = [&](std::string id, double thickMm, double cuOz, std::string name, std::string badge)
        {
            JlcpcbStackupPreset p;
            p.id                   = std::move(id);
            p.display_name         = std::move(name);
            p.short_badge          = std::move(badge);
            p.copper_layers        = 2;
            p.nominal_thickness_mm = thickMm;
            p.outer_copper_oz      = cuOz;
            p.inner_copper_oz      = 0.0;
            const double cuMm      = (cuOz >= 1.8) ? 0.070 : 0.035;
            const double coreMm    = std::max(0.20, thickMm - 2.0 * cuMm);
            p.stackup.copper_layer_count   = 2;
            p.stackup.top_soldermask_mm    = 0.025;
            p.stackup.bottom_soldermask_mm = 0.025;
            p.stackup.soldermask_er        = 3.5;
            p.stackup.copper_layers = {
                {0, "F.Cu", cuMm, false},
                {1, "B.Cu", cuMm, true},
            };
            p.stackup.dielectrics = {
                {"core", "FR4 TG135 Core", coreMm, 4.5, 0.02},
            };
            v.push_back(std::move(p));
        };

        make2L("JLC0216-FR4", 1.6, 1.0, "JLC0216 · 2层 1.6mm 标准板 (1oz)", "双面板 1.6mm · 外层 1oz(0.035mm) · FR4 Core(εr=4.5)");
        make2L("JLC0216-2OZ", 1.6, 2.0, "JLC0216-2OZ · 2层 1.6mm 厚铜电源板 (2oz)", "双面板 1.6mm · 外层 2oz(0.070mm) · 大电流优选");
        make2L("JLC0212-FR4", 1.2, 1.0, "JLC0212 · 2层 1.2mm 紧凑板 (1oz)", "双面板 1.2mm · 外层 1oz · FR4 Core(εr=4.5)");
        make2L("JLC0210-FR4", 1.0, 1.0, "JLC0210 · 2层 1.0mm 薄板 (1oz)", "双面板 1.0mm · 外层 1oz · FR4 Core(εr=4.5)");
        make2L("JLC0208-FR4", 0.8, 1.0, "JLC0208 · 2层 0.8mm 超薄板 (1oz)", "双面板 0.8mm · 外层 1oz · FR4 Core(εr=4.5)");
        make2L("JLC0220-FR4", 2.0, 1.0, "JLC0220 · 2层 2.0mm 加厚板 (1oz)", "双面板 2.0mm · 外层 1oz · 高强度工业板");

        auto make4L = [&](std::string id,
                          double      thickMm,
                          double      outerOz,
                          double      innerOz,
                          std::string ppMat,
                          double      ppMm,
                          double      ppEr,
                          double      coreMm,
                          double      coreEr,
                          std::string name,
                          std::string badge)
        {
            JlcpcbStackupPreset p;
            p.id                   = std::move(id);
            p.display_name         = std::move(name);
            p.short_badge          = std::move(badge);
            p.copper_layers        = 4;
            p.nominal_thickness_mm = thickMm;
            p.outer_copper_oz      = outerOz;
            p.inner_copper_oz      = innerOz;
            const double oMm       = (outerOz >= 1.8) ? 0.070 : 0.035;
            const double iMm       = (innerOz >= 0.9) ? 0.035 : 0.0175;
            p.stackup.copper_layer_count   = 4;
            p.stackup.top_soldermask_mm    = 0.025;
            p.stackup.bottom_soldermask_mm = 0.025;
            p.stackup.soldermask_er        = 3.5;
            p.stackup.copper_layers = {
                {0, "F.Cu", oMm, false},
                {1, "In1.Cu", iMm, true},
                {2, "In2.Cu", iMm, true},
                {3, "B.Cu", oMm, false},
            };
            p.stackup.dielectrics = {
                {"prepreg", ppMat, ppMm, ppEr, 0.02},
                {"core", "FR4 Core", coreMm, coreEr, 0.02},
                {"prepreg", ppMat, ppMm, ppEr, 0.02},
            };
            v.push_back(std::move(p));
        };

        make4L("JLC04161H-3313", 1.6, 1.0, 0.5, "PP 3313", 0.0994, 4.10, 1.265, 4.60,
               "JLC04161H-3313 · 4层 1.6mm 高速细线优选 (3313 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 3313 PP 0.0994mm (εr=4.1) + Core 1.265mm · 50Ω/90Ω/100Ω 推荐");
        make4L("JLC04161H-7628", 1.6, 1.0, 0.5, "PP 7628", 0.2104, 4.40, 1.065, 4.60,
               "JLC04161H-7628 · 4层 1.6mm 通用免费/经济打样 (7628 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 7628 PP 0.2104mm (εr=4.4) + Core 1.065mm · 宽线距低成本");
        make4L("JLC04161H-2116", 1.6, 1.0, 0.5, "PP 2116", 0.1168, 4.16, 1.265, 4.60,
               "JLC04161H-2116 · 4层 1.6mm 均衡阻抗优选 (2116 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 2116 PP 0.1168mm (εr=4.16) + Core 1.265mm");
        make4L("JLC04161H-1080", 1.6, 1.0, 0.5, "PP 1080", 0.0764, 3.91, 1.310, 4.60,
               "JLC04161H-1080 · 4层 1.6mm 高密BGA超薄介质 (1080 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 1080 PP 0.0764mm (εr=3.91) + Core 1.31mm · BGA 细线宽");
        make4L("JLC04161H-3313A", 1.6, 1.0, 0.5, "PP 3313*2", 0.1988, 4.10, 1.065, 4.60,
               "JLC04161H-3313A · 4层 1.6mm 双张3313高耐压 (3313*2 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 3313*2 PP 0.1988mm (εr=4.1) + Core 1.065mm");
        make4L("JLC04161H-7628A", 1.6, 1.0, 0.5, "PP 7628*2", 0.4208, 4.40, 0.665, 4.60,
               "JLC04161H-7628A · 4层 1.6mm 双张7628厚介质 (7628*2 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 7628*2 PP 0.4208mm (εr=4.4) + Core 0.665mm");
        make4L("JLC04162H-7628", 1.6, 2.0, 1.0, "PP 7628", 0.2104, 4.40, 0.950, 4.60,
               "JLC04162H-7628 · 4层 1.6mm 厚铜动力板 (外2oz/内1oz)",
               "L1/L4 2oz(70μm) · L2/L3 1oz(35μm) · 7628 PP 0.2104mm + Core 0.95mm");
        make4L("JLC04162H-3313", 1.6, 2.0, 1.0, "PP 3313", 0.0994, 4.10, 1.150, 4.60,
               "JLC04162H-3313 · 4层 1.6mm 厚铜阻抗板 (外2oz/内1oz)",
               "L1/L4 2oz(70μm) · L2/L3 1oz(35μm) · 3313 PP 0.0994mm + Core 1.15mm");
        make4L("JLC04121H-3313", 1.2, 1.0, 0.5, "PP 3313", 0.0994, 4.10, 0.865, 4.60,
               "JLC04121H-3313 · 4层 1.2mm 阻抗叠构 (3313 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 3313 PP 0.0994mm + Core 0.865mm");
        make4L("JLC04121H-7628", 1.2, 1.0, 0.5, "PP 7628", 0.2104, 4.40, 0.665, 4.60,
               "JLC04121H-7628 · 4层 1.2mm 通用叠构 (7628 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 7628 PP 0.2104mm + Core 0.665mm");
        make4L("JLC04101H-3313", 1.0, 1.0, 0.5, "PP 3313", 0.0994, 4.10, 0.665, 4.60,
               "JLC04101H-3313 · 4层 1.0mm 薄板阻抗叠构 (3313 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 3313 PP 0.0994mm + Core 0.665mm");
        make4L("JLC04081H-3313", 0.8, 1.0, 0.5, "PP 3313", 0.0994, 4.10, 0.465, 4.60,
               "JLC04081H-3313 · 4层 0.8mm 超薄阻抗叠构 (3313 PP)",
               "L1/L4 1oz · L2/L3 0.5oz · 3313 PP 0.0994mm + Core 0.465mm");
        make4L("JLC04201H-7628", 2.0, 1.0, 1.0, "PP 7628", 0.2104, 4.40, 1.400, 4.60,
               "JLC04201H-7628 · 4层 2.0mm 加厚板 (7628 PP)",
               "L1/L4 1oz · L2/L3 1oz · 7628 PP 0.2104mm + Core 1.40mm");

        auto make6L = [&](std::string id,
                          double      thickMm,
                          double      ppOuterMm,
                          double      ppOuterEr,
                          std::string ppMat,
                          double      coreMm,
                          double      ppMidMm,
                          std::string name,
                          std::string badge)
        {
            JlcpcbStackupPreset p;
            p.id                   = std::move(id);
            p.display_name         = std::move(name);
            p.short_badge          = std::move(badge);
            p.copper_layers        = 6;
            p.nominal_thickness_mm = thickMm;
            p.outer_copper_oz      = 1.0;
            p.inner_copper_oz      = 0.5;
            p.stackup.copper_layer_count   = 6;
            p.stackup.top_soldermask_mm    = 0.025;
            p.stackup.bottom_soldermask_mm = 0.025;
            p.stackup.soldermask_er        = 3.5;
            p.stackup.copper_layers = {
                {0, "F.Cu", 0.035, false},
                {1, "In1.Cu", 0.0175, true},
                {2, "In2.Cu", 0.0175, false},
                {3, "In3.Cu", 0.0175, false},
                {4, "In4.Cu", 0.0175, true},
                {5, "B.Cu", 0.035, false},
            };
            p.stackup.dielectrics = {
                {"prepreg", ppMat, ppOuterMm, ppOuterEr, 0.02},
                {"core", "FR4 Core", coreMm, 4.60, 0.02},
                {"prepreg", "PP 2116", ppMidMm, 4.25, 0.02},
                {"core", "FR4 Core", coreMm, 4.60, 0.02},
                {"prepreg", ppMat, ppOuterMm, ppOuterEr, 0.02},
            };
            v.push_back(std::move(p));
        };

        make6L("JLC06161H-3313", 1.6, 0.0994, 4.10, "PP 3313", 0.550, 0.132,
               "JLC06161H-3313 · 6层 1.6mm 标准阻抗叠构 (3313 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 3313 PP 0.0994mm + Core 0.55mm + PP 0.132mm · L3/L4 内层带状线参考 L2/L5");
        make6L("JLC06161H-2116", 1.6, 0.1168, 4.20, "PP 2116", 0.500, 0.180,
               "JLC06161H-2116 · 6层 1.6mm 通用阻抗叠构 (2116 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 2116 PP 0.1168mm + Core 0.50mm + PP 0.180mm");
        make6L("JLC06161H-7628", 1.6, 0.2104, 4.40, "PP 7628", 0.400, 0.2104,
               "JLC06161H-7628 · 6层 1.6mm 常规经济叠构 (7628 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 7628 PP 0.2104mm + Core 0.40mm");
        make6L("JLC06161H-1080", 1.6, 0.0764, 3.91, "PP 1080", 0.565, 0.132,
               "JLC06161H-1080 · 6层 1.6mm 高密细线叠构 (1080 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 1080 PP 0.0764mm + Core 0.565mm");
        make6L("JLC06121H-3313", 1.2, 0.0994, 4.10, "PP 3313", 0.360, 0.1168,
               "JLC06121H-3313 · 6层 1.2mm 紧凑阻抗叠构 (3313 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 3313 PP 0.0994mm + Core 0.36mm + PP 0.1168mm");
        make6L("JLC06201H-3313", 2.0, 0.0994, 4.10, "PP 3313", 0.700, 0.2104,
               "JLC06201H-3313 · 6层 2.0mm 加厚阻抗叠构 (3313 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 3313 PP 0.0994mm + Core 0.70mm");

        auto make8L = [&](std::string id, double thickMm, double ppOuterMm, double ppOuterEr, double coreOuterMm, double coreMidMm, std::string name, std::string badge)
        {
            JlcpcbStackupPreset p;
            p.id                   = std::move(id);
            p.display_name         = std::move(name);
            p.short_badge          = std::move(badge);
            p.copper_layers        = 8;
            p.nominal_thickness_mm = thickMm;
            p.outer_copper_oz      = 1.0;
            p.inner_copper_oz      = 0.5;
            p.stackup.copper_layer_count   = 8;
            p.stackup.top_soldermask_mm    = 0.025;
            p.stackup.bottom_soldermask_mm = 0.025;
            p.stackup.soldermask_er        = 3.5;
            p.stackup.copper_layers = {
                {0, "F.Cu", 0.035, false},
                {1, "In1.Cu", 0.0175, true},
                {2, "In2.Cu", 0.0175, false},
                {3, "In3.Cu", 0.0175, true},
                {4, "In4.Cu", 0.0175, true},
                {5, "In5.Cu", 0.0175, false},
                {6, "In6.Cu", 0.0175, true},
                {7, "B.Cu", 0.035, false},
            };
            p.stackup.dielectrics = {
                {"prepreg", "PP 3313", ppOuterMm, ppOuterEr, 0.02},
                {"core", "FR4 Core", coreOuterMm, 4.60, 0.02},
                {"prepreg", "PP 2116", 0.132, 4.25, 0.02},
                {"core", "FR4 Core", coreMidMm, 4.60, 0.02},
                {"prepreg", "PP 2116", 0.132, 4.25, 0.02},
                {"core", "FR4 Core", coreOuterMm, 4.60, 0.02},
                {"prepreg", "PP 3313", ppOuterMm, ppOuterEr, 0.02},
            };
            v.push_back(std::move(p));
        };

        make8L("JLC08161H-3313", 1.6, 0.0994, 4.10, 0.200, 0.500,
               "JLC08161H-3313 · 8层 1.6mm 高速多层叠构 (3313 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 外PP 0.0994mm + 双Core 0.20/0.50mm · 高速 DDR/PCIe 首选");
        make8L("JLC08161H-2116", 1.6, 0.1168, 4.16, 0.200, 0.450,
               "JLC08161H-2116 · 8层 1.6mm 均衡阻抗叠构 (2116 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 外PP 0.1168mm + Core 0.20/0.45mm");
        make8L("JLC08161H-1080", 1.6, 0.0764, 3.91, 0.200, 0.560,
               "JLC08161H-1080 · 8层 1.6mm 细线 BGA 叠构 (1080 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 外PP 0.0764mm + Core 0.20/0.56mm");
        make8L("JLC08121H-1080", 1.2, 0.0764, 3.91, 0.130, 0.350,
               "JLC08121H-1080 · 8层 1.2mm 薄板高速叠构 (1080 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 外PP 0.0764mm + 薄Core 0.13/0.35mm");
        make8L("JLC08201H-2116", 2.0, 0.1168, 4.20, 0.300, 0.620,
               "JLC08201H-2116 · 8层 2.0mm 服务器/核心板叠构 (2116 PP)",
               "Top/Bot 1oz · 内层 0.5oz · 外PP 0.1168mm + Core 0.30/0.62mm");

        auto makeHighLayer = [&](std::string id,
                                 int         layers,
                                 double      thickMm,
                                 double      ppOuterMm,
                                 double      ppOuterEr,
                                 std::string ppMat,
                                 double      lossTan,
                                 std::string hdiTier,
                                 std::string name,
                                 std::string badge)
        {
            JlcpcbStackupPreset p;
            p.id                   = std::move(id);
            p.display_name         = std::move(name);
            p.short_badge          = std::move(badge);
            p.copper_layers        = layers;
            p.nominal_thickness_mm = thickMm;
            p.outer_copper_oz      = 1.0;
            p.inner_copper_oz      = 0.5;
            p.hdi_tier             = hdiTier;
            p.via_spans            = BuildDefaultHdiViaSpans(layers, hdiTier);
            p.stackup.copper_layer_count   = layers;
            p.stackup.top_soldermask_mm    = 0.020;
            p.stackup.bottom_soldermask_mm = 0.020;
            p.stackup.soldermask_er        = 3.5;
            p.stackup.NormalizeDefaultIfEmpty(layers);

            const int    nd      = std::max(1, layers - 1);
            const double cuSum   = 2.0 * 0.035 + std::max(0, layers - 2) * 0.0175 + 0.04;
            const int    ppCount = (nd + 1) / 2;
            const int    coCount = std::max(1, nd - ppCount);
            const double coreMm  = std::clamp((thickMm - cuSum - ppCount * ppOuterMm) / coCount, 0.060, 0.550);
            for (int i = 0; i < nd; ++i)
            {
                auto& d = p.stackup.dielectrics[static_cast<std::size_t>(i)];
                if (i % 2 == 0)
                {
                    d.type_name    = "prepreg";
                    d.material     = ppMat;
                    d.thickness_mm = ppOuterMm;
                    d.epsilon_r    = ppOuterEr;
                }
                else
                {
                    d.type_name    = "core";
                    d.material     = (lossTan <= 0.010) ? "Low-Loss Core (TU-872/M6)" : "FR4 High-Tg Core";
                    d.thickness_mm = coreMm;
                    d.epsilon_r    = (lossTan <= 0.010) ? 3.80 : 4.45;
                }
                d.loss_tangent = lossTan;
            }
            v.push_back(std::move(p));
        };

        makeHighLayer("JLC06161H-HDI1", 6, 1.6, 0.0764, 3.91, "PP 1080", 0.018, "1_n_1",
                      "JLC06161H-HDI1 · 6层 1.6mm 1阶 HDI (1-4-1 盲埋孔)",
                      "L1-L2/L5-L6 激光微孔(0.10mm) + L2-L5 埋孔 + 通孔 · 0.4mm BGA 扇出");
        makeHighLayer("JLC08161H-HDI2", 8, 1.6, 0.0764, 3.91, "PP 1080", 0.016, "2_n_2",
                      "JLC08161H-HDI2 · 8层 1.6mm 2阶 HDI (2-4-2 盲埋孔)",
                      "L1-L2/L2-L3/L6-L7/L7-L8 激光微孔 + L1-L3/L6-L8 盲孔 + L3-L6 埋孔");
        makeHighLayer("JLC10161H-3313", 10, 1.6, 0.0994, 4.10, "PP 3313", 0.016, "standard",
                      "JLC10161H-3313 · 10层 1.6mm 标准高速叠构 (3313 PP)",
                      "Top/Bot 1oz · 内层 0.5oz · 10层双内信号对 + 完整参考地 · SoC/FPGA 核心板");
        makeHighLayer("JLC10161H-2313", 10, 1.6, 0.1039, 4.31, "PP 2313", 0.016, "standard",
                      "JLC10161H-2313 · 10层 1.6mm 生益S1000标准叠构 (2313 PP)",
                      "10层 1.6mm · 生益 S1000-2M 高Tg基材 · 2313 PP (εr=4.31)");
        makeHighLayer("JLC10161H-1080", 10, 1.6, 0.0841, 3.99, "PP 1080", 0.016, "standard",
                      "JLC10161H-1080 · 10层 1.6mm 高密细线叠构 (1080 PP)",
                      "10层 1.6mm · 生益 S1000-2M · 1080 PP (εr=3.99) · 细间距 BGA");
        makeHighLayer("JLC10121H-1080", 10, 1.2, 0.0841, 3.99, "PP 1080", 0.016, "standard",
                      "JLC10121H-1080 · 10层 1.2mm 紧凑轻薄叠构 (1080 PP)",
                      "10层 1.2mm · 生益 S1000-2M · 轻薄嵌入式/核心板");
        makeHighLayer("JLC10201H-2313", 10, 2.0, 0.1039, 4.31, "PP 2313", 0.016, "standard",
                      "JLC10201H-2313 · 10层 2.0mm 加厚工业主板叠构 (2313 PP)",
                      "10层 2.0mm · 生益 S1000-2M · 高刚度工业/工控主板");
        makeHighLayer("JLC10161H-HDI2", 10, 1.6, 0.0764, 3.91, "PP 1080", 0.014, "2_n_2",
                      "JLC10161H-HDI2 · 10层 1.6mm 2阶 HDI (2-6-2 盲埋孔)",
                      "2阶激光微孔 + 盲孔 + L3-L8 埋孔 · LPDDR4/5 & PCIe Gen4 高密封装");

        makeHighLayer("JLC12161H-1080", 12, 1.6, 0.0841, 3.99, "PP 1080", 0.014, "standard",
                      "JLC12161H-1080 · 12层 1.6mm 标准高速叠构 (1080 PP)",
                      "12层 1.6mm · 生益 S1000-2M · 多电源域 + 6 内层高速带状线");
        makeHighLayer("JLC12161H-2313", 12, 1.6, 0.1039, 4.31, "PP 2313", 0.014, "standard",
                      "JLC12161H-2313 · 12层 1.6mm 通用高速叠构 (2313 PP)",
                      "12层 1.6mm · 生益 S1000-2M · 2313 PP (εr=4.31)");
        makeHighLayer("JLC12201H-2313", 12, 2.0, 0.1039, 4.31, "PP 2313", 0.014, "standard",
                      "JLC12201H-2313 · 12层 2.0mm 稳健高速叠构 (2313 PP)",
                      "12层 2.0mm · 生益 S1000-2M · DDR4/PCIe 推荐");
        makeHighLayer("JLC12251H-2313", 12, 2.5, 0.1039, 4.31, "PP 2313", 0.014, "standard",
                      "JLC12251H-2313 · 12层 2.5mm 加厚背板叠构 (2313 PP)",
                      "12层 2.5mm · 生益 S1000-2M · 高刚度服务器/测试底板");
        makeHighLayer("JLC12161H-HDI2", 12, 1.6, 0.0764, 3.91, "PP 1080", 0.012, "2_n_2",
                      "JLC12161H-HDI2 · 12层 1.6mm 2阶 HDI (2-8-2 盲埋孔)",
                      "2阶激光微孔(0.10mm) + L1-L3/L10-L12 盲孔 + L3-L10 埋孔 · 服务器/AI 加速卡");

        makeHighLayer("JLC14161H-2313", 14, 1.6, 0.1039, 4.31, "PP 2313", 0.014, "standard",
                      "JLC14161H-2313 · 14层 1.6mm 标准高速叠构 (2313 PP)",
                      "14层 1.6mm · 生益 S1000-2M · FPGA/Zynq 高速板优选");
        makeHighLayer("JLC14161H-1080", 14, 1.6, 0.0841, 3.99, "PP 1080", 0.014, "standard",
                      "JLC14161H-1080 · 14层 1.6mm 高密细线叠构 (1080 PP)",
                      "14层 1.6mm · 生益 S1000-2M · 1080 PP (εr=3.99) · 精密 BGA 扇出");
        makeHighLayer("JLC14201H-2313", 14, 2.0, 0.1039, 4.31, "PP 2313", 0.013, "standard",
                      "JLC14201H-2313 · 14层 2.0mm 标准高速叠构 (2313 PP)",
                      "14层 2.0mm · 生益 S1000-2M · 高速互连 + 完整电源地平面");
        makeHighLayer("JLC14201H-HDI2", 14, 2.0, 0.0764, 3.91, "PP 1080", 0.012, "2_n_2",
                      "JLC14201H-HDI2 · 14层 2.0mm 2阶 HDI 高速板",
                      "14层 2.0mm · 2阶盲埋孔 + 低损耗介质 · 10G/25G 高速互连");
        makeHighLayer("JLC14251H-2313", 14, 2.5, 0.1039, 4.31, "PP 2313", 0.013, "standard",
                      "JLC14251H-2313 · 14层 2.5mm 加厚高多层叠构 (2313 PP)",
                      "14层 2.5mm · 生益 S1000-2M · 大尺寸抗板翘优选");

        makeHighLayer("JLC16161H-2313", 16, 1.6, 0.1039, 4.31, "PP 2313", 0.013, "standard",
                      "JLC16161H-2313 · 16层 1.6mm 标准高多层叠构 (2313 PP)",
                      "16层 1.6mm · 生益 S1000-2M · 高密通信/FPGA 核心板");
        makeHighLayer("JLC16201H-2313", 16, 2.0, 0.1039, 4.31, "PP 2313", 0.012, "standard",
                      "JLC16201H-2313 · 16层 2.0mm 标准高速叠构 (2313 PP)",
                      "16层 2.0mm · 生益 S1000-2M · 高速信号全屏蔽带状线");
        makeHighLayer("JLC16201H-HDI2", 16, 2.0, 0.0764, 3.85, "PP 1080 Low-Loss", 0.008, "2_n_2",
                      "JLC16201H-HDI2 · 16层 2.0mm 2阶 HDI 低损耗高速板",
                      "16层 2.0mm · TU-872/M6 低损耗基材 (tanδ=0.008) + 2阶盲埋孔 + 反钻支持");
        makeHighLayer("JLC16251H-2313", 16, 2.5, 0.1039, 4.31, "PP 2313", 0.012, "standard",
                      "JLC16251H-2313 · 16层 2.5mm 服务器主板叠构 (2313 PP)",
                      "16层 2.5mm · 生益 S1000-2M · 服务器/计算卡优选");

        makeHighLayer("JLC18161H-1080", 18, 1.6, 0.0841, 3.99, "PP 1080", 0.012, "standard",
                      "JLC18161H-1080 · 18层 1.6mm 薄型高多层叠构 (1080 PP)",
                      "18层 1.6mm · 生益 S1000-2M · 1080 PP 超薄高密叠层");
        makeHighLayer("JLC18201H-2313", 18, 2.0, 0.1039, 4.31, "PP 2313", 0.012, "standard",
                      "JLC18201H-2313 · 18层 2.0mm 标准高多层叠构 (2313 PP)",
                      "18层 2.0mm · 生益 S1000-2M · 多高速通道隔离");
        makeHighLayer("JLC18251H-2313", 18, 2.5, 0.1039, 4.31, "PP 2313", 0.011, "standard",
                      "JLC18251H-2313 · 18层 2.5mm 服务器/交换机叠构 (2313 PP)",
                      "18层 2.5mm · 生益 S1000-2M · 均衡对称抗翘曲");

        makeHighLayer("JLC20201H-2313", 20, 2.0, 0.1039, 4.31, "PP 2313", 0.011, "standard",
                      "JLC20201H-2313 · 20层 2.0mm 官方标准叠构 (2313 PP)",
                      "20层 2.0mm · 生益 S1000-2M · 嘉立创高多层标准量产规格");
        makeHighLayer("JLC20251H-2313", 20, 2.5, 0.1039, 4.31, "PP 2313", 0.010, "standard",
                      "JLC20251H-2313 · 20层 2.5mm 高速背板叠构 (2313 PP)",
                      "20层 2.5mm · 生益 S1000-2M · 25G/56G 高速互连");
        makeHighLayer("JLC20301H-2313", 20, 3.0, 0.1039, 4.31, "PP 2313", 0.010, "standard",
                      "JLC20301H-2313 · 20层 3.0mm 加厚背板/测试卡叠构 (2313 PP)",
                      "20层 3.0mm · 高刚度大型背板/ATE 测试板");
        makeHighLayer("JLC20241H-HDI", 20, 2.4, 0.0764, 3.80, "PP 1080 Low-Loss", 0.006, "2_n_2",
                      "JLC20241H-HDI · 20层 2.4mm 服务器/背板 HDI 叠构",
                      "20层 2.4mm · 超低损耗介质 + 2阶盲埋孔 · 56G/112G PAM4 SerDes");

        makeHighLayer("JLC22251H-2313", 22, 2.5, 0.1039, 4.31, "PP 2313", 0.010, "standard",
                      "JLC22251H-2313 · 22层 2.5mm 高多层官方叠构 (2313 PP)",
                      "22层 2.5mm · 生益 S1000-2M · 高密通信/计算背板");
        makeHighLayer("JLC22301H-2313", 22, 3.0, 0.1039, 4.31, "PP 2313", 0.010, "standard",
                      "JLC22301H-2313 · 22层 3.0mm 加厚高多层叠构 (2313 PP)",
                      "22层 3.0mm · 生益 S1000-2M · 大尺寸抗翘曲");

        makeHighLayer("JLC24251H-2313", 24, 2.5, 0.0841, 3.99, "PP 1080", 0.009, "standard",
                      "JLC24251H-2313 · 24层 2.5mm 高多层标准叠构 (1080 PP)",
                      "24层 2.5mm · 生益 S1000-2M · GPU/交换机核心主板");
        makeHighLayer("JLC24321H-2313", 24, 3.2, 0.1039, 4.31, "PP 2313", 0.009, "standard",
                      "JLC24321H-2313 · 24层 3.2mm 标准背板叠构 (2313 PP)",
                      "24层 3.2mm · 生益 S1000-2M · 高速通信背板");
        makeHighLayer("JLC24261H-ANY", 24, 2.6, 0.0680, 3.75, "PP 1067 Low-Loss", 0.006, "any_layer",
                      "JLC24261H-ANY · 24层 2.6mm 任意层互连 (Any-Layer HDI)",
                      "24层 2.6mm · 任意相邻层激光微孔 + 埋孔 · 超高密 BGA / GPU 主板");

        makeHighLayer("JLC26251H-1080", 26, 2.5, 0.0841, 3.99, "PP 1080", 0.009, "standard",
                      "JLC26251H-1080 · 26层 2.5mm 高多层标准叠构 (1080 PP)",
                      "26层 2.5mm · 生益 S1000-2M · 高速多通道核心板");
        makeHighLayer("JLC26301H-2313", 26, 3.0, 0.1039, 4.31, "PP 2313", 0.009, "standard",
                      "JLC26301H-2313 · 26层 3.0mm 稳健背板叠构 (2313 PP)",
                      "26层 3.0mm · 生益 S1000-2M · 大型系统主板");

        makeHighLayer("JLC28301H-1080", 28, 3.0, 0.0841, 3.99, "PP 1080", 0.008, "standard",
                      "JLC28301H-1080 · 28层 3.0mm 官方高多层叠构 (1080 PP)",
                      "28层 3.0mm · 生益 S1000-2M · 超大规模芯片验证/AI 载板");

        makeHighLayer("JLC30301H-1080", 30, 3.0, 0.0841, 3.99, "PP 1080", 0.008, "standard",
                      "JLC30301H-1080 · 30层 3.0mm 高多层叠构 (1080 PP)",
                      "30层 3.0mm · 生益 S1000-2M · 高密通信与服务器背板");

        makeHighLayer("JLC32301H-1080", 32, 3.0, 0.0841, 3.99, "PP 1080", 0.007, "standard",
                      "JLC32301H-1080 · 32层 3.0mm 嘉立创满层标准叠构 (1080 PP)",
                      "32层 3.0mm · 嘉立创常规最高工艺层数 · 支持盘中孔与精密阻抗控制");
        makeHighLayer("LIXTEEN-32L-ANY", 32, 3.2, 0.0650, 3.70, "PP 1067 Ultra-Low-Loss", 0.005, "any_layer",
                      "LIXTEEN-32L-ANY · 32层 3.2mm 内核满层任意阶 HDI 旗舰叠构",
                      "32层(F.Cu+In1..In30+B.Cu) · 内核最大铜层上限 · Any-Layer HDI + 反钻支持");

        for (auto& p : v)
        {
            if (p.via_spans.empty())
            {
                p.via_spans = BuildDefaultHdiViaSpans(p.copper_layers, p.hdi_tier);
            }
        }

        return v;
    }();
    return kPresets;
}

namespace
{

// Thread-safe, pointer-stable runtime cache of live-fetched JLCPCB official stackups.
struct LiveJlcpcbCatalogState
{
    std::mutex                                          mtx;
    std::deque<JlcpcbStackupPreset>                     storage;       // append-only -> stable const pointers forever
    std::unordered_map<std::string, const JlcpcbStackupPreset*> byUpperId;
    std::vector<std::string>                            orderUpperIds;
};

LiveJlcpcbCatalogState& LiveCatalog()
{
    static LiveJlcpcbCatalogState s;
    return s;
}

double ParseLeadingMmValue(const std::string& aRaw, double aFallback)
{
    std::string num;
    bool        seenDot = false;
    for (char ch : aRaw)
    {
        if (ch >= '0' && ch <= '9')
        {
            num.push_back(ch);
        }
        else if (ch == '.' && !seenDot)
        {
            seenDot = true;
            num.push_back(ch);
        }
        else if (!num.empty())
        {
            break;
        }
    }
    if (num.empty())
    {
        return aFallback;
    }
    try
    {
        const double v = std::stod(num);
        return (std::isfinite(v) && v > 0.0001) ? v : aFallback;
    }
    catch (...)
    {
        return aFallback;
    }
}

double ResolveJlcpcbPrepregDk(const std::string& aPreMaterial, int aLayers)
{
    const bool s1000 = (aLayers >= 10);
    if (aPreMaterial.find("7628") != std::string::npos) return 4.40;
    if (aPreMaterial.find("2313") != std::string::npos) return 4.31;
    if (aPreMaterial.find("2116") != std::string::npos) return s1000 ? 4.29 : 4.16;
    if (aPreMaterial.find("3313") != std::string::npos || aPreMaterial.find("3311") != std::string::npos)
        return 4.10;
    if (aPreMaterial.find("1080") != std::string::npos) return s1000 ? 3.99 : 3.91;
    if (aPreMaterial.find("106") != std::string::npos) return 3.92;
    return s1000 ? 4.15 : 4.20;
}

void MergeLivePresetsLocked(LiveJlcpcbCatalogState& aState, const std::vector<JlcpcbStackupPreset>& aIncoming)
{
    for (const auto& p : aIncoming)
    {
        if (p.id.empty() || p.copper_layers < 2)
        {
            continue;
        }
        const std::string key = ToUpperAscii(p.id);
        aState.storage.push_back(p);
        const JlcpcbStackupPreset* ptr = &aState.storage.back();
        if (aState.byUpperId.find(key) == aState.byUpperId.end())
        {
            aState.orderUpperIds.push_back(key);
        }
        aState.byUpperId[key] = ptr;
    }
}

#ifdef _WIN32
std::string DetectSystemProxyForStackupWinHttp()
{
    HKEY hKey = nullptr;
    if (::RegOpenKeyExW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
                        0, KEY_READ, &hKey) == ERROR_SUCCESS)
    {
        DWORD enabled = 0;
        DWORD sz      = sizeof(enabled);
        if (::RegQueryValueExW(hKey, L"ProxyEnable", nullptr, nullptr,
                               reinterpret_cast<LPBYTE>(&enabled), &sz) == ERROR_SUCCESS &&
            enabled != 0)
        {
            wchar_t buf[512]{};
            DWORD   bufSz = sizeof(buf);
            if (::RegQueryValueExW(hKey, L"ProxyServer", nullptr, nullptr,
                                   reinterpret_cast<LPBYTE>(buf), &bufSz) == ERROR_SUCCESS)
            {
                ::RegCloseKey(hKey);
                const int n = ::WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
                if (n > 1)
                {
                    std::string out(static_cast<std::size_t>(n - 1), '\0');
                    ::WideCharToMultiByte(CP_UTF8, 0, buf, -1, out.data(), n - 1, nullptr, nullptr);
                    return out;
                }
            }
        }
        ::RegCloseKey(hKey);
    }
    for (const char* env : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy"})
    {
        char*  buf = nullptr;
        size_t len = 0;
        if (_dupenv_s(&buf, &len, env) == 0 && buf != nullptr)
        {
            std::string val(buf);
            std::free(buf);
            if (!val.empty())
            {
                return val;
            }
        }
    }
    return {};
}

bool WinHttpPostJlcpcbJson(const std::string& aBody, int aTimeoutMs, std::string& aOutResp, std::string& aOutErr)
{
    aOutResp.clear();
    aOutErr.clear();

    const std::string proxyRaw = DetectSystemProxyForStackupWinHttp();
    std::wstring      proxyW;
    if (!proxyRaw.empty())
    {
        std::string cleaned = proxyRaw;
        if (cleaned.rfind("https://", 0) == 0) cleaned = cleaned.substr(8);
        else if (cleaned.rfind("http://", 0) == 0) cleaned = cleaned.substr(7);
        while (!cleaned.empty() && (cleaned.back() == '/' || cleaned.back() == ' ')) cleaned.pop_back();
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, cleaned.data(), static_cast<int>(cleaned.size()), nullptr, 0);
        if (n > 0)
        {
            proxyW.resize(static_cast<std::size_t>(n));
            ::MultiByteToWideChar(CP_UTF8, 0, cleaned.data(), static_cast<int>(cleaned.size()), proxyW.data(), n);
        }
    }

    const DWORD accessType = proxyW.empty() ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY : WINHTTP_ACCESS_TYPE_NAMED_PROXY;
    HINTERNET   hSession   = ::WinHttpOpen(L"LixteenEDA/2.0",
                                           accessType,
                                           proxyW.empty() ? WINHTTP_NO_PROXY_NAME : proxyW.c_str(),
                                           proxyW.empty() ? WINHTTP_NO_PROXY_BYPASS : L"<local>",
                                           0);
    if (!hSession)
    {
        aOutErr = "WinHttpOpen failed";
        return false;
    }

    const int clampedMs = std::clamp(aTimeoutMs, 1500, 15000);
    ::WinHttpSetTimeouts(hSession, clampedMs, clampedMs, clampedMs, clampedMs);

    HINTERNET hConnect = ::WinHttpConnect(hSession, L"cart.jlcpcb.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect)
    {
        ::WinHttpCloseHandle(hSession);
        aOutErr = "连接 cart.jlcpcb.com 失败";
        return false;
    }

    HINTERNET hReq = ::WinHttpOpenRequest(
        hConnect,
        L"POST",
        L"/api/overseas-shop-cart/v1/shoppingCart/getImpedanceTemplateSettings",
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE);
    if (!hReq)
    {
        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);
        aOutErr = "创建 HTTPS 请求失败";
        return false;
    }

    const wchar_t* headers = L"Content-Type: application/json\r\nAccept: application/json\r\n";
    BOOL           ok      = ::WinHttpSendRequest(
        hReq,
        headers,
        static_cast<DWORD>(-1),
        const_cast<char*>(aBody.data()),
        static_cast<DWORD>(aBody.size()),
        static_cast<DWORD>(aBody.size()),
        0);
    if (ok)
    {
        ok = ::WinHttpReceiveResponse(hReq, nullptr);
    }

    DWORD statusCode = 0;
    DWORD statusSz   = sizeof(statusCode);
    if (ok)
    {
        ::WinHttpQueryHeaders(hReq,
                              WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                              WINHTTP_HEADER_NAME_BY_INDEX,
                              &statusCode,
                              &statusSz,
                              WINHTTP_NO_HEADER_INDEX);
    }

    if (!ok || statusCode != 200)
    {
        aOutErr = ok ? ("嘉立创接口返回 HTTP " + std::to_string(statusCode)) : "网络超时或无法访问嘉立创服务";
        ::WinHttpCloseHandle(hReq);
        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);
        return false;
    }

    for (;;)
    {
        DWORD avail = 0;
        if (!::WinHttpQueryDataAvailable(hReq, &avail) || avail == 0)
        {
            break;
        }
        if (aOutResp.size() + avail > 8u * 1024u * 1024u)
        {
            break;
        }
        const std::size_t oldSz = aOutResp.size();
        aOutResp.resize(oldSz + avail);
        DWORD readBytes = 0;
        if (!::WinHttpReadData(hReq, aOutResp.data() + oldSz, avail, &readBytes) || readBytes == 0)
        {
            aOutResp.resize(oldSz);
            break;
        }
        aOutResp.resize(oldSz + readBytes);
    }

    ::WinHttpCloseHandle(hReq);
    ::WinHttpCloseHandle(hConnect);
    ::WinHttpCloseHandle(hSession);
    return !aOutResp.empty();
}
#elif defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL
std::string DetectSystemProxyForStackupPosix()
{
    for (const char* env : {"HTTPS_PROXY", "https_proxy", "HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"})
    {
        if (const char* val = std::getenv(env); val && *val)
        {
            return std::string(val);
        }
    }
#ifdef __APPLE__
    CFDictionaryRef proxies = CFNetworkCopySystemProxySettings();
    if (proxies)
    {
        auto readHostPort = [&](CFStringRef enableKey, CFStringRef hostKey, CFStringRef portKey,
                                const char* scheme) -> std::string
        {
            const void* enVal = CFDictionaryGetValue(proxies, enableKey);
            int         enabled = 0;
            if (!enVal || CFGetTypeID(enVal) != CFNumberGetTypeID() ||
                !CFNumberGetValue(static_cast<CFNumberRef>(enVal), kCFNumberIntType, &enabled) ||
                enabled == 0)
            {
                return {};
            }
            const void* hostVal = CFDictionaryGetValue(proxies, hostKey);
            if (!hostVal || CFGetTypeID(hostVal) != CFStringGetTypeID())
            {
                return {};
            }
            char hostBuf[512]{};
            if (!CFStringGetCString(static_cast<CFStringRef>(hostVal), hostBuf, sizeof(hostBuf),
                                    kCFStringEncodingUTF8) ||
                hostBuf[0] == '\0')
            {
                return {};
            }
            int         port    = 0;
            const void* portVal = CFDictionaryGetValue(proxies, portKey);
            if (portVal && CFGetTypeID(portVal) == CFNumberGetTypeID())
            {
                CFNumberGetValue(static_cast<CFNumberRef>(portVal), kCFNumberIntType, &port);
            }
            std::string out = std::string(scheme) + hostBuf;
            if (port > 0 && port <= 65535)
            {
                out += ":" + std::to_string(port);
            }
            return out;
        };

        std::string found = readHostPort(
            kCFNetworkProxiesHTTPSEnable, kCFNetworkProxiesHTTPSProxy, kCFNetworkProxiesHTTPSPort, "http://");
        if (found.empty())
        {
            found = readHostPort(
                kCFNetworkProxiesHTTPEnable, kCFNetworkProxiesHTTPProxy, kCFNetworkProxiesHTTPPort, "http://");
        }
        if (found.empty())
        {
            found = readHostPort(
                kCFNetworkProxiesSOCKSEnable, kCFNetworkProxiesSOCKSProxy, kCFNetworkProxiesSOCKSPort, "socks5h://");
        }
        CFRelease(proxies);
        return found;
    }
#endif
    return {};
}

bool CurlPostJlcpcbJson(const std::string& aBody, int aTimeoutMs, std::string& aOutResp, std::string& aOutErr)
{
    aOutResp.clear();
    aOutErr.clear();

    static std::once_flag s_curlInitOnce;
    std::call_once(s_curlInitOnce, []() { curl_global_init(CURL_GLOBAL_DEFAULT); });

    CURL* curl = curl_easy_init();
    if (!curl)
    {
        aOutErr = "curl_easy_init 失败";
        return false;
    }

    struct WriteCtx
    {
        std::string* out = nullptr;
        bool         overflow = false;
    };
    WriteCtx wctx{&aOutResp, false};
    auto writeCb = +[](char* ptr, std::size_t size, std::size_t nmemb, void* userdata) -> std::size_t
    {
        auto* ctx = static_cast<WriteCtx*>(userdata);
        if (!ctx || !ctx->out) return 0;
        const std::size_t bytes = size * nmemb;
        if (ctx->out->size() + bytes > 8u * 1024u * 1024u)
        {
            ctx->overflow = true;
            return 0;
        }
        ctx->out->append(ptr, bytes);
        return bytes;
    };

    curl_slist* hdrs = nullptr;
    hdrs = curl_slist_append(hdrs, "Content-Type: application/json");
    hdrs = curl_slist_append(hdrs, "Accept: application/json");

    const long timeoutMs = static_cast<long>(std::clamp(aTimeoutMs, 1500, 15000));
    curl_easy_setopt(curl, CURLOPT_URL,
                     "https://cart.jlcpcb.com/api/overseas-shop-cart/v1/shoppingCart/getImpedanceTemplateSettings");
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "LixteenEDA/2.0");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, aBody.data());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(aBody.size()));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, timeoutMs);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeoutMs);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
#ifdef CURLSSLOPT_NATIVE_CA
    curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
#endif
    const std::string sysProxy = DetectSystemProxyForStackupPosix();
    if (!sysProxy.empty())
    {
        curl_easy_setopt(curl, CURLOPT_PROXY, sysProxy.c_str());
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &wctx);

    const CURLcode cc       = curl_easy_perform(curl);
    long           httpCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);

    if (cc != CURLE_OK)
    {
        aOutErr = std::string("网络超时或无法访问嘉立创服务 (") + curl_easy_strerror(cc) + ")";
        return false;
    }
    if (httpCode != 200)
    {
        aOutErr = "嘉立创接口返回 HTTP " + std::to_string(httpCode);
        return false;
    }
    return !aOutResp.empty();
}
#endif

} // namespace

std::vector<int> SupportedJlcpcbLayerCounts()
{
    return {2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30, 32};
}

std::vector<double> SupportedJlcpcbThicknessesForLayers(int aCopperLayers)
{
    if (aCopperLayers <= 2) return {0.6, 0.8, 1.0, 1.2, 1.6, 2.0};
    if (aCopperLayers == 4) return {0.8, 1.0, 1.2, 1.6, 2.0};
    if (aCopperLayers <= 8) return {1.0, 1.2, 1.6, 2.0};
    if (aCopperLayers == 10) return {1.2, 1.6, 2.0, 2.5};
    if (aCopperLayers <= 14) return {1.2, 1.6, 2.0, 2.5, 3.0};
    if (aCopperLayers <= 18) return {1.6, 2.0, 2.5, 3.0};
    if (aCopperLayers == 20) return {2.0, 2.4, 2.5, 3.0};
    if (aCopperLayers <= 26) return {2.5, 2.6, 3.0, 3.2};
    return {3.0, 3.2};
}

std::vector<JlcpcbStackupPreset> ParseJlcpcbImpedanceTemplateJson(
    std::string_view aJsonText,
    int              aFallbackLayers)
{
    std::vector<JlcpcbStackupPreset> out;
    if (aJsonText.empty())
    {
        return out;
    }

    nlohmann::json root;
    try
    {
        root = nlohmann::json::parse(aJsonText.begin(), aJsonText.end());
    }
    catch (...)
    {
        return out;
    }

    if (!root.is_object() || !root.contains("data") || !root["data"].is_array())
    {
        return out;
    }
    if (root.contains("code") && root["code"].is_number_integer() && root["code"].get<int>() != 200)
    {
        return out;
    }

    // Track deduplication by templateName (API often emits two rows with the same templateName:
    // one with showName=="No requirement" & defaultFlag==true, and one with showName==templateName).
    std::unordered_map<std::string, std::size_t> seenByUpperId;

    for (const auto& item : root["data"])
    {
        if (!item.is_object())
        {
            continue;
        }
        if (item.contains("enableFlag") && item["enableFlag"].is_boolean() && !item["enableFlag"].get<bool>())
        {
            continue;
        }

        const std::string tplName = item.value("templateName", std::string());
        if (tplName.empty())
        {
            continue;
        }
        const bool        isDefault = item.value("defaultFlag", false);
        const std::string showName  = item.value("showName", std::string());
        const std::string upperKey  = ToUpperAscii(tplName);

        if (auto it = seenByUpperId.find(upperKey); it != seenByUpperId.end())
        {
            // Merge defaultFlag onto already-parsed template instead of duplicating
            if (isDefault && out[it->second].display_name.find("推荐") == std::string::npos)
            {
                out[it->second].display_name += " ★推荐";
            }
            continue;
        }

        const int    layers   = item.value("stencilLayer", aFallbackLayers);
        const double thickMm  = item.value("stencilPly", 1.6);
        const double outerOz  = item.value("cuprumThickness", 1.0);
        const double innerOz  = item.value("insideCuprumThickness", 0.5);
        const double compMm   = item.value("compressionThickness", thickMm);
        if (layers < 2 || layers > 32)
        {
            continue;
        }

        JlcpcbStackupPreset p;
        p.id                   = tplName;
        p.copper_layers        = layers;
        p.nominal_thickness_mm = thickMm;
        p.outer_copper_oz      = outerOz;
        p.inner_copper_oz      = innerOz;
        p.hdi_tier             = "standard";
        p.via_spans            = BuildDefaultHdiViaSpans(layers, "standard");

        p.stackup.copper_layer_count   = layers;
        p.stackup.top_soldermask_mm    = 0.025;
        p.stackup.bottom_soldermask_mm = 0.025;
        p.stackup.soldermask_er        = 3.5;

        std::string firstPpLabel;
        double      firstPpMm = 0.0;
        double      firstPpEr = 4.2;
        double      firstCoreMm = 0.0;

        if (item.contains("iaminationList") && item["iaminationList"].is_array())
        {
            std::vector<nlohmann::json> lams(item["iaminationList"].begin(), item["iaminationList"].end());
            std::sort(lams.begin(), lams.end(), [](const nlohmann::json& a, const nlohmann::json& b)
            {
                return a.value("sort", 0) < b.value("sort", 0);
            });

            int cuIdx = 0;
            auto makeCuLayerName = [&](int idx) -> std::string
            {
                if (idx == 0) return "F.Cu";
                if (idx == layers - 1) return "B.Cu";
                return "In" + std::to_string(idx) + ".Cu";
            };
            auto isLikelyPlane = [&](int idx) -> bool
            {
                return (idx == 1 || idx == layers - 2);
            };

            for (const auto& lam : lams)
            {
                const int         lType   = lam.value("iaminationType", 0);
                const std::string rawBody = lam.value("content", std::string());
                nlohmann::json    c;
                try
                {
                    if (!rawBody.empty())
                    {
                        c = nlohmann::json::parse(rawBody);
                    }
                }
                catch (...)
                {
                    continue;
                }
                if (!c.is_object())
                {
                    continue;
                }

                if (lType == 1)
                {
                    const double cuMm = ParseLeadingMmValue(
                        c.value("LineThickness", std::string()),
                        (outerOz >= 1.8) ? 0.070 : 0.035);
                    p.stackup.copper_layers.push_back(
                        {cuIdx, makeCuLayerName(cuIdx), cuMm, isLikelyPlane(cuIdx)});
                    ++cuIdx;
                }
                else if (lType == 2)
                {
                    const std::string preMat = c.value("preMaterialType", std::string("PP"));
                    const double      ppMm   = ParseLeadingMmValue(c.value("preThickness", std::string()), 0.10);
                    const double      ppEr   = ResolveJlcpcbPrepregDk(preMat, layers);
                    if (firstPpLabel.empty())
                    {
                        firstPpLabel = preMat;
                        firstPpMm    = ppMm;
                        firstPpEr    = ppEr;
                    }
                    p.stackup.dielectrics.push_back(
                        {"prepreg", "PP " + preMat, ppMm, ppEr, (layers >= 10) ? 0.016 : 0.020});
                }
                else if (lType == 3)
                {
                    const double cu1Mm  = ParseLeadingMmValue(c.value("coreBoardThickness1", std::string()), 0.0152);
                    const double coreMm = ParseLeadingMmValue(c.value("coreBoardThickness2", std::string()), 0.20);
                    const double cu3Mm  = ParseLeadingMmValue(c.value("coreBoardThickness3", std::string()), 0.0152);
                    const std::string remark = c.value("coreBoardRemark", std::string());
                    if (firstCoreMm <= 0.0)
                    {
                        firstCoreMm = coreMm;
                    }
                    p.stackup.copper_layers.push_back(
                        {cuIdx, makeCuLayerName(cuIdx), cu1Mm, isLikelyPlane(cuIdx)});
                    ++cuIdx;

                    const std::string coreMat = (layers >= 10)
                                                    ? (remark.empty() ? "S1000-2M Core" : ("S1000-2M Core " + remark))
                                                    : (remark.empty() ? "FR4 Core" : ("FR4 Core " + remark));
                    p.stackup.dielectrics.push_back(
                        {"core", coreMat, coreMm, (layers >= 10) ? 4.50 : 4.60, (layers >= 10) ? 0.016 : 0.020});

                    p.stackup.copper_layers.push_back(
                        {cuIdx, makeCuLayerName(cuIdx), cu3Mm, isLikelyPlane(cuIdx)});
                    ++cuIdx;
                }
            }
        }

        if (static_cast<int>(p.stackup.copper_layers.size()) != layers ||
            static_cast<int>(p.stackup.dielectrics.size()) != layers - 1)
        {
            p.stackup.copper_layers.clear();
            p.stackup.dielectrics.clear();
            p.stackup.NormalizeDefaultIfEmpty(layers);
        }

        std::ostringstream nameOss;
        nameOss << tplName << " · " << layers << "层 " << FormatMm(thickMm, 1) << "mm";
        if (!firstPpLabel.empty())
        {
            nameOss << " (" << firstPpLabel << " PP)";
        }
        if (innerOz >= 0.9)
        {
            nameOss << " [内1oz]";
        }
        if (isDefault)
        {
            nameOss << " ★推荐";
        }
        p.display_name = nameOss.str();

        std::ostringstream badgeOss;
        badgeOss << "外层 " << FormatMm(outerOz, 0) << "oz / 内层 "
                 << ((innerOz >= 0.9) ? "1oz" : "0.5oz");
        if (!firstPpLabel.empty())
        {
            badgeOss << " · " << firstPpLabel << " PP " << FormatMm(firstPpMm, 4)
                     << "mm (εr=" << FormatMm(firstPpEr, 2) << ")";
        }
        if (firstCoreMm > 0.0)
        {
            badgeOss << " · Core " << FormatMm(firstCoreMm, 3) << "mm";
        }
        badgeOss << " · 压合总厚 " << FormatMm(compMm > 0.2 ? compMm : thickMm, 2) << "mm";
        if (!showName.empty() && showName != "No requirement" && showName != tplName)
        {
            badgeOss << " · " << showName;
        }
        p.short_badge = badgeOss.str();

        seenByUpperId[upperKey] = out.size();
        out.push_back(std::move(p));
    }

    return out;
}

JlcpcbLiveRefreshResult FetchLiveJlcpcbStackups(
    int    aCopperLayers,
    double aNominalThicknessMm,
    double aOuterOz,
    double aInnerOz,
    int    aTimeoutMs)
{
    JlcpcbLiveRefreshResult res;
    if (aCopperLayers < 4 || aCopperLayers > 32)
    {
        res.ok           = true;
        res.presets      = FilterJlcpcbPresets(aCopperLayers, aNominalThicknessMm, aOuterOz);
        res.fetched_count = static_cast<int>(res.presets.size());
        res.source_label = "双面板使用标准 FR4 内置库";
        return res;
    }

#if !defined(_WIN32) && !(defined(LIXTEEN_HAS_CURL) && LIXTEEN_HAS_CURL)
    res.ok            = false;
    res.error_message = "当前平台未启用 WinHTTP 或 libcurl 在线同步";
    return res;
#else
    std::vector<double> innerTrials;
    if (aInnerOz > 0.1)
    {
        innerTrials.push_back(aInnerOz);
    }
    else
    {
        innerTrials.push_back(0.5);
        if (aCopperLayers >= 4 && aCopperLayers <= 16)
        {
            innerTrials.push_back(1.0);
        }
    }

    std::unordered_set<std::string> seenIds;
    bool                            anyHttpOk = false;
    std::string                     lastErr;

    for (double inOz : innerTrials)
    {
        nlohmann::json reqBody = {
            {"stencilLayer", aCopperLayers},
            {"stencilPly", aNominalThicknessMm},
            {"cuprumThickness", aOuterOz > 0.1 ? aOuterOz : 1.0},
            {"insideCuprumThickness", inOz},
        };
        std::string respText;
        std::string errMsg;
#ifdef _WIN32
        const bool postOk = WinHttpPostJlcpcbJson(reqBody.dump(), aTimeoutMs, respText, errMsg);
#else
        const bool postOk = CurlPostJlcpcbJson(reqBody.dump(), aTimeoutMs, respText, errMsg);
#endif
        if (!postOk)
        {
            lastErr = errMsg;
            continue;
        }
        anyHttpOk = true;
        auto parsed = ParseJlcpcbImpedanceTemplateJson(respText, aCopperLayers);
        for (auto& p : parsed)
        {
            const std::string key = ToUpperAscii(p.id);
            if (seenIds.insert(key).second)
            {
                res.presets.push_back(std::move(p));
            }
        }
    }

    if (!anyHttpOk)
    {
        res.ok            = false;
        res.error_message = lastErr.empty() ? "无法连接嘉立创叠构接口" : lastErr;
        res.source_label  = "离线内置基线";
        return res;
    }

    if (!res.presets.empty())
    {
        auto& cat = LiveCatalog();
        std::lock_guard<std::mutex> lk(cat.mtx);
        MergeLivePresetsLocked(cat, res.presets);
    }

    res.ok            = true;
    res.fetched_count = static_cast<int>(res.presets.size());
    res.source_label  = res.fetched_count > 0
                            ? ("嘉立创官网实时同步 (" + std::to_string(res.fetched_count) + "项)")
                            : "官网无此板厚标准模板（已保留内置参考）";
    return res;
#endif
}

bool SaveJlcpcbLiveCacheToFile(const std::filesystem::path& aCachePath)
{
    if (aCachePath.empty())
    {
        return false;
    }
    try
    {
        if (aCachePath.has_parent_path())
        {
            std::filesystem::create_directories(aCachePath.parent_path());
        }
        nlohmann::json arr = nlohmann::json::array();
        {
            auto& cat = LiveCatalog();
            std::lock_guard<std::mutex> lk(cat.mtx);
            for (const auto& key : cat.orderUpperIds)
            {
                auto it = cat.byUpperId.find(key);
                if (it == cat.byUpperId.end() || !it->second)
                {
                    continue;
                }
                const auto& p = *it->second;
                nlohmann::json jp;
                jp["id"]                   = p.id;
                jp["display_name"]         = p.display_name;
                jp["short_badge"]          = p.short_badge;
                jp["copper_layers"]        = p.copper_layers;
                jp["nominal_thickness_mm"] = p.nominal_thickness_mm;
                jp["outer_copper_oz"]      = p.outer_copper_oz;
                jp["inner_copper_oz"]      = p.inner_copper_oz;
                jp["hdi_tier"]             = p.hdi_tier;
                jp["cu"]                   = nlohmann::json::array();
                for (const auto& c : p.stackup.copper_layers)
                {
                    jp["cu"].push_back({{"idx", c.copper_index}, {"name", c.layer_name}, {"mm", c.thickness_mm}, {"plane", c.is_plane_hint}});
                }
                jp["diel"] = nlohmann::json::array();
                for (const auto& d : p.stackup.dielectrics)
                {
                    jp["diel"].push_back({{"type", d.type_name}, {"mat", d.material}, {"mm", d.thickness_mm},
                                          {"er", d.epsilon_r}, {"lt", d.loss_tangent}});
                }
                arr.push_back(std::move(jp));
            }
        }
        nlohmann::json doc = {{"version", 1}, {"presets", std::move(arr)}};
        std::ofstream  ofs(aCachePath, std::ios::binary | std::ios::trunc);
        if (!ofs)
        {
            return false;
        }
        ofs << doc.dump(2);
        return ofs.good();
    }
    catch (...)
    {
        return false;
    }
}

bool LoadJlcpcbLiveCacheFromFile(const std::filesystem::path& aCachePath)
{
    if (aCachePath.empty() || !std::filesystem::exists(aCachePath))
    {
        return false;
    }
    try
    {
        std::ifstream ifs(aCachePath, std::ios::binary);
        if (!ifs)
        {
            return false;
        }
        nlohmann::json doc = nlohmann::json::parse(ifs);
        if (!doc.is_object() || !doc.contains("presets") || !doc["presets"].is_array())
        {
            return false;
        }
        std::vector<JlcpcbStackupPreset> loaded;
        for (const auto& jp : doc["presets"])
        {
            if (!jp.is_object()) continue;
            JlcpcbStackupPreset p;
            p.id                   = jp.value("id", std::string());
            p.display_name         = jp.value("display_name", std::string());
            p.short_badge          = jp.value("short_badge", std::string());
            p.copper_layers        = jp.value("copper_layers", 0);
            p.nominal_thickness_mm = jp.value("nominal_thickness_mm", 1.6);
            p.outer_copper_oz      = jp.value("outer_copper_oz", 1.0);
            p.inner_copper_oz      = jp.value("inner_copper_oz", 0.5);
            p.hdi_tier             = jp.value("hdi_tier", std::string("standard"));
            if (p.id.empty() || p.copper_layers < 2 || p.copper_layers > 32) continue;
            p.via_spans                    = BuildDefaultHdiViaSpans(p.copper_layers, p.hdi_tier);
            p.stackup.copper_layer_count   = p.copper_layers;
            p.stackup.top_soldermask_mm    = 0.025;
            p.stackup.bottom_soldermask_mm = 0.025;
            p.stackup.soldermask_er        = 3.5;
            if (jp.contains("cu") && jp["cu"].is_array())
            {
                for (const auto& c : jp["cu"])
                {
                    p.stackup.copper_layers.push_back(
                        {c.value("idx", 0), c.value("name", std::string()),
                         c.value("mm", 0.035), c.value("plane", false)});
                }
            }
            if (jp.contains("diel") && jp["diel"].is_array())
            {
                for (const auto& d : jp["diel"])
                {
                    p.stackup.dielectrics.push_back(
                        {d.value("type", std::string("prepreg")), d.value("mat", std::string("FR4")),
                         d.value("mm", 0.10), d.value("er", 4.2), d.value("lt", 0.02)});
                }
            }
            if (static_cast<int>(p.stackup.copper_layers.size()) != p.copper_layers)
            {
                p.stackup.copper_layers.clear();
                p.stackup.dielectrics.clear();
                p.stackup.NormalizeDefaultIfEmpty(p.copper_layers);
            }
            loaded.push_back(std::move(p));
        }
        if (!loaded.empty())
        {
            auto& cat = LiveCatalog();
            std::lock_guard<std::mutex> lk(cat.mtx);
            MergeLivePresetsLocked(cat, loaded);
        }
        return !loaded.empty();
    }
    catch (...)
    {
        return false;
    }
}

std::vector<JlcpcbStackupPreset> GetAllJlcpcbStackupPresets()
{
    std::vector<JlcpcbStackupPreset>             out;
    std::unordered_map<std::string, std::size_t> idxByUpperId;

    // Seed with built-in catalog first (preserving canonical default order)
    for (const auto& p : BuiltInJlcpcbStackupPresets())
    {
        const std::string key = ToUpperAscii(p.id);
        idxByUpperId[key]     = out.size();
        out.push_back(p);
    }

    // Overlay live-fetched official stackups (updating existing IDs with fresh factory geometry,
    // and appending every additional official factory variant!)
    {
        auto& cat = LiveCatalog();
        std::lock_guard<std::mutex> lk(cat.mtx);
        for (const auto& key : cat.orderUpperIds)
        {
            auto it = cat.byUpperId.find(key);
            if (it == cat.byUpperId.end() || !it->second)
            {
                continue;
            }
            if (auto ex = idxByUpperId.find(key); ex != idxByUpperId.end())
            {
                out[ex->second] = *it->second;
            }
            else
            {
                idxByUpperId[key] = out.size();
                out.push_back(*it->second);
            }
        }
    }

    return out;
}

std::vector<JlcpcbStackupPreset> FilterJlcpcbPresets(int aCopperLayers, double aNominalThicknessMm, double aOuterOz)
{
    std::vector<JlcpcbStackupPreset> out;
    for (const auto& p : GetAllJlcpcbStackupPresets())
    {
        if (aCopperLayers > 0 && p.copper_layers != aCopperLayers)
            continue;
        if (aNominalThicknessMm > 0.05 && std::abs(p.nominal_thickness_mm - aNominalThicknessMm) > 0.08)
            continue;
        if (aOuterOz > 0.1 && std::abs(p.outer_copper_oz - aOuterOz) > 0.2)
            continue;
        out.push_back(p);
    }
    return out;
}

const JlcpcbStackupPreset* FindJlcpcbPresetById(std::string_view aPresetId)
{
    const std::string upper = ToUpperAscii(aPresetId);
    {
        auto& cat = LiveCatalog();
        std::lock_guard<std::mutex> lk(cat.mtx);
        if (auto it = cat.byUpperId.find(upper); it != cat.byUpperId.end())
        {
            return it->second;
        }
    }
    for (const auto& p : BuiltInJlcpcbStackupPresets())
    {
        if (ToUpperAscii(p.id) == upper)
            return &p;
    }
    return nullptr;
}

std::string MatchClosestJlcpcbPresetId(const StackupSnapshot& aStackup)
{
    const double targetThick = aStackup.TotalThicknessMm();
    const double outerCuOz   = (!aStackup.copper_layers.empty() && aStackup.copper_layers.front().thickness_mm >= 0.055) ? 2.0 : 1.0;

    std::string bestId = "CUSTOM";
    double      bestScore = 1e9;
    for (const auto& p : GetAllJlcpcbStackupPresets())
    {
        if (p.copper_layers != aStackup.copper_layer_count)
            continue;
        if (std::abs(p.outer_copper_oz - outerCuOz) > 0.3)
            continue;
        double score = std::abs(p.nominal_thickness_mm - targetThick) * 5.0;
        if (!aStackup.dielectrics.empty() && !p.stackup.dielectrics.empty())
        {
            score += std::abs(aStackup.dielectrics.front().thickness_mm - p.stackup.dielectrics.front().thickness_mm) * 20.0;
            score += std::abs(aStackup.dielectrics.front().epsilon_r - p.stackup.dielectrics.front().epsilon_r) * 1.5;
        }
        if (score < bestScore)
        {
            bestScore = score;
            bestId    = p.id;
        }
    }
    return (bestScore < 0.85) ? bestId : std::string("CUSTOM");
}

std::string_view ImpedanceModelDisplayName(ImpedanceModelKind aModel)
{
    switch (aModel)
    {
    case ImpedanceModelKind::AutoByLayer: return "按层自动匹配";
    case ImpedanceModelKind::OuterMicrostrip: return "外层裸铜微带线 (Microstrip)";
    case ImpedanceModelKind::CoatedMicrostrip: return "外层阻焊微带线 (Coated Microstrip)";
    case ImpedanceModelKind::InnerStripline: return "内层带状线 (Stripline 含非对称)";
    case ImpedanceModelKind::OuterDiffMicrostrip: return "外层边缘耦合差分微带线";
    case ImpedanceModelKind::InnerDiffStripline: return "内层边缘耦合差分带状线";
    case ImpedanceModelKind::OuterGcpwSingle: return "带地共面波导单端 (GCPW)";
    case ImpedanceModelKind::OuterGcpwDiff: return "带地共面波导差分 (Diff-GCPW)";
    }
    return "按层自动匹配";
}

ImpedanceModelKind ResolveEffectiveModel(
    const StackupSnapshot& aStackup,
    int                    aCopperLayerIndex,
    bool                   aIsDifferential,
    ImpedanceModelKind     aRequestedModel)
{
    StackupSnapshot s = aStackup;
    s.NormalizeDefaultIfEmpty();
    const int n      = std::max(2, s.copper_layer_count);
    const int cuIdx  = std::clamp(aCopperLayerIndex, 0, n - 1);
    const bool outer = (cuIdx == 0 || cuIdx == n - 1);

    if (aRequestedModel == ImpedanceModelKind::AutoByLayer)
    {
        if (aIsDifferential)
            return outer ? ImpedanceModelKind::OuterDiffMicrostrip : ImpedanceModelKind::InnerDiffStripline;
        if (!outer)
            return ImpedanceModelKind::InnerStripline;
        const double sm = (cuIdx == 0) ? s.top_soldermask_mm : s.bottom_soldermask_mm;
        return (sm > 0.002) ? ImpedanceModelKind::CoatedMicrostrip : ImpedanceModelKind::OuterMicrostrip;
    }

    if (aIsDifferential)
    {
        if (aRequestedModel == ImpedanceModelKind::OuterMicrostrip ||
            aRequestedModel == ImpedanceModelKind::CoatedMicrostrip)
            return ImpedanceModelKind::OuterDiffMicrostrip;
        if (aRequestedModel == ImpedanceModelKind::InnerStripline)
            return ImpedanceModelKind::InnerDiffStripline;
        if (aRequestedModel == ImpedanceModelKind::OuterGcpwSingle)
            return ImpedanceModelKind::OuterGcpwDiff;
    }
    return aRequestedModel;
}

ImpedanceAnalysisResult AnalyzeTraceImpedance(
    const StackupSnapshot&         aStackup,
    const ImpedanceGeometryParams& aParams)
{
    StackupSnapshot s = aStackup;
    s.NormalizeDefaultIfEmpty();

    ImpedanceAnalysisResult res;
    const LayerEnvironment env = ExtractLayerEnvironment(
        s, aParams.copper_layer_index, aParams.custom_ref_upper_cu, aParams.custom_ref_lower_cu);
    const ImpedanceModelKind effModel = ResolveEffectiveModel(
        s, aParams.copper_layer_index, aParams.is_differential, aParams.model);

    const double w = std::clamp(aParams.width_mm, 0.01, 20.0);
    const double d = std::clamp(aParams.diff_gap_mm, 0.015, 20.0);
    const double g = std::clamp(aParams.coplanar_gnd_gap_mm, 0.02, 20.0);

    // Determine primary h and er for outer models (Top references Lower plane; Bottom references Upper plane)
    double hOuter  = env.is_outer_bottom ? env.h_upper_mm : env.h_lower_mm;
    double erOuter = env.is_outer_bottom ? env.er_upper : env.er_lower;
    if (hOuter < 0.01)
    {
        hOuter  = std::max(0.05, std::max(env.h_upper_mm, env.h_lower_mm));
        erOuter = 4.2;
    }

    const bool useMask = aParams.include_soldermask && (env.is_outer_top || env.is_outer_bottom) && (env.soldermask_t_mm > 0.001);

    res.valid                  = true;
    res.resolved_model         = effModel;
    res.resolved_model_label   = std::string(ImpedanceModelDisplayName(effModel));
    res.reference_layers_label = env.ref_label;
    res.copper_t_mm            = env.copper_t_mm;

    switch (effModel)
    {
    case ImpedanceModelKind::OuterMicrostrip:
    case ImpedanceModelKind::CoatedMicrostrip:
    {
        const bool applyMask = (effModel == ImpedanceModelKind::CoatedMicrostrip) && useMask;
        const auto m = CalcHammerstadMicrostrip(
            w, hOuter, env.copper_t_mm, erOuter, env.soldermask_t_mm, env.soldermask_er, applyMask);
        res.z0_ohms          = m.z0;
        res.zdiff_ohms       = aParams.is_differential ? 2.0 * m.z0 : 0.0;
        res.effective_er     = m.e_eff;
        res.dielectric_h1_mm = hOuter;
        res.effective_er_base = erOuter;
        break;
    }
    case ImpedanceModelKind::InnerStripline:
    {
        const double h1 = (env.h_upper_mm > 0.01) ? env.h_upper_mm : hOuter;
        const double e1 = (env.h_upper_mm > 0.01) ? env.er_upper : erOuter;
        const double h2 = (env.h_lower_mm > 0.01) ? env.h_lower_mm : hOuter;
        const double e2 = (env.h_lower_mm > 0.01) ? env.er_lower : erOuter;
        double       effEr = 4.2;
        res.z0_ohms       = CalcStriplineZ0(w, env.copper_t_mm, h1, e1, h2, e2, effEr);
        res.zdiff_ohms    = aParams.is_differential ? 2.0 * res.z0_ohms : 0.0;
        res.effective_er  = effEr;
        res.dielectric_h1_mm = h1;
        res.dielectric_h2_mm = h2;
        res.effective_er_base = effEr;
        break;
    }
    case ImpedanceModelKind::OuterDiffMicrostrip:
    {
        const auto dp = CalcKirschningCoupledMicrostrip(
            w, d, hOuter, env.copper_t_mm, erOuter, env.soldermask_t_mm, env.soldermask_er, useMask);
        res.z0_ohms          = dp.z0o;
        res.zeven_ohms       = dp.z0e;
        res.zdiff_ohms       = dp.zdiff;
        res.effective_er     = dp.e_eff_o;
        res.dielectric_h1_mm = hOuter;
        res.effective_er_base = erOuter;
        break;
    }
    case ImpedanceModelKind::InnerDiffStripline:
    {
        const double h1 = (env.h_upper_mm > 0.01) ? env.h_upper_mm : hOuter;
        const double e1 = (env.h_upper_mm > 0.01) ? env.er_upper : erOuter;
        const double h2 = (env.h_lower_mm > 0.01) ? env.h_lower_mm : hOuter;
        const double e2 = (env.h_lower_mm > 0.01) ? env.er_lower : erOuter;
        const auto dp = CalcCoupledStripline(w, d, env.copper_t_mm, h1, e1, h2, e2);
        res.z0_ohms          = dp.z0o;
        res.zeven_ohms       = dp.z0e;
        res.zdiff_ohms       = dp.zdiff;
        res.effective_er     = dp.e_eff_o;
        res.dielectric_h1_mm = h1;
        res.dielectric_h2_mm = h2;
        res.effective_er_base = dp.e_eff_o;
        break;
    }
    case ImpedanceModelKind::OuterGcpwSingle:
    {
        const auto cpw = CalcGcpwSingle(
            w, g, hOuter, env.copper_t_mm, erOuter, env.soldermask_t_mm, env.soldermask_er, useMask);
        res.z0_ohms          = cpw.z0;
        res.zdiff_ohms       = aParams.is_differential ? 2.0 * cpw.z0 : 0.0;
        res.effective_er     = cpw.e_eff;
        res.dielectric_h1_mm = hOuter;
        res.effective_er_base = erOuter;
        break;
    }
    case ImpedanceModelKind::OuterGcpwDiff:
    {
        // Combine edge-coupled odd-mode microstrip admittance + coplanar ground-slot shunt delta
        const auto dp  = CalcKirschningCoupledMicrostrip(
            w, d, hOuter, env.copper_t_mm, erOuter, env.soldermask_t_mm, env.soldermask_er, useMask);
        const auto ms  = CalcHammerstadMicrostrip(
            w, hOuter, env.copper_t_mm, erOuter, env.soldermask_t_mm, env.soldermask_er, useMask);
        const auto cpw = CalcGcpwSingle(
            w, g, hOuter, env.copper_t_mm, erOuter, env.soldermask_t_mm, env.soldermask_er, useMask);

        const double y_gcpw_delta = std::max(0.0, (1.0 / std::max(1.0, cpw.z0)) - (1.0 / std::max(1.0, ms.z0)));
        const double y_o_total    = (1.0 / std::max(1.0, dp.z0o)) + y_gcpw_delta;
        const double z0o_gcpw     = 1.0 / std::max(1e-6, y_o_total);

        res.z0_ohms          = z0o_gcpw;
        res.zeven_ohms       = dp.z0e;
        res.zdiff_ohms       = 2.0 * z0o_gcpw;
        res.effective_er     = 0.5 * (dp.e_eff_o + cpw.e_eff);
        res.dielectric_h1_mm = hOuter;
        res.effective_er_base = erOuter;
        break;
    }
    default:
        break;
    }

    res.delay_ps_per_mm = std::sqrt(std::max(1.0, res.effective_er)) / kC0MmPerPs;
    return res;
}

ImpedanceSynthesisResult SynthesizeImpedanceGeometry(
    const StackupSnapshot&           aStackup,
    const ImpedanceSynthesisRequest& aReq)
{
    StackupSnapshot s = aStackup;
    s.NormalizeDefaultIfEmpty();

    ImpedanceSynthesisResult out;
    const double target = std::clamp(aReq.target_ohms, 15.0, 200.0);
    const double minW   = std::clamp(aReq.min_width_mm, 0.05, 1.0);
    const double maxW   = std::max(minW + 0.5, aReq.max_width_mm);
    double       gapMm  = std::clamp(aReq.preferred_gap_mm, 0.075, 1.5);

    auto evalWidth = [&](double w, double curGap) -> ImpedanceAnalysisResult
    {
        ImpedanceGeometryParams p;
        p.copper_layer_index  = aReq.copper_layer_index;
        p.model               = aReq.model;
        p.is_differential     = aReq.is_differential;
        p.width_mm            = w;
        p.diff_gap_mm         = curGap;
        p.coplanar_gnd_gap_mm = curGap;
        p.include_soldermask  = aReq.include_soldermask;
        return AnalyzeTraceImpedance(s, p);
    };

    auto metric = [&](const ImpedanceAnalysisResult& ar) -> double
    {
        return aReq.is_differential ? ar.zdiff_ohms : ar.z0_ohms;
    };

    auto solveWidthForGap = [&](double curGap, double& solvedW, ImpedanceAnalysisResult& solvedRes) -> bool
    {
        // Impedance decreases monotonically as W increases
        const auto resMin = evalWidth(minW, curGap);
        const auto resMax = evalWidth(maxW, curGap);
        const double zHi  = metric(resMin);
        const double zLo  = metric(resMax);

        if (target >= zHi)
        {
            solvedW   = minW;
            solvedRes = resMin;
            return false; // Hit minimum width ceiling
        }
        if (target <= zLo)
        {
            solvedW   = maxW;
            solvedRes = resMax;
            return false;
        }

        double lo = minW;
        double hi = maxW;
        for (int it = 0; it < 48; ++it)
        {
            const double mid = 0.5 * (lo + hi);
            const auto   mr  = evalWidth(mid, curGap);
            const double mz  = metric(mr);
            if (mz > target)
                lo = mid;
            else
                hi = mid;
        }
        solvedW   = 0.5 * (lo + hi);
        // Round to practical 0.005 mm PCB manufacturing grid and re-evaluate
        solvedW   = std::max(minW, std::round(solvedW * 200.0) / 200.0);
        solvedRes = evalWidth(solvedW, curGap);
        return true;
    };

    double                  bestW = minW;
    ImpedanceAnalysisResult bestR;
    const bool              inBounds = solveWidthForGap(gapMm, bestW, bestR);

    // If differential pair hit min_width_mm and measured Zdiff is still below target (common on 2-layer or 7628 4L),
    // automatically widen differential gap S (reducing odd-mode coupling) until target is reached!
    if (!inBounds && aReq.is_differential && metric(bestR) < target - 0.5)
    {
        double gLo = gapMm;
        double gHi = 1.20;
        if (metric(evalWidth(minW, gHi)) >= target)
        {
            for (int it = 0; it < 36; ++it)
            {
                const double gMid = 0.5 * (gLo + gHi);
                const double zMid = metric(evalWidth(minW, gMid));
                if (zMid < target)
                    gLo = gMid;
                else
                    gHi = gMid;
            }
            gapMm = std::round((0.5 * (gLo + gHi)) * 200.0) / 200.0;
            solveWidthForGap(gapMm, bestW, bestR);
        }
    }

    // Similarly for GCPW, if W hit minW and Z0 is too low, widen ground-gap G
    if (!inBounds && !aReq.is_differential &&
        (bestR.resolved_model == ImpedanceModelKind::OuterGcpwSingle) &&
        metric(bestR) < target - 0.5)
    {
        double gLo = gapMm;
        double gHi = 2.00;
        if (metric(evalWidth(minW, gHi)) >= target)
        {
            for (int it = 0; it < 36; ++it)
            {
                const double gMid = 0.5 * (gLo + gHi);
                if (metric(evalWidth(minW, gMid)) < target)
                    gLo = gMid;
                else
                    gHi = gMid;
            }
            gapMm = std::round((0.5 * (gLo + gHi)) * 200.0) / 200.0;
            solveWidthForGap(gapMm, bestW, bestR);
        }
    }

    out.achieved_ohms          = metric(bestR);
    out.z0_single_ohms         = bestR.z0_ohms;
    out.width_mm               = bestW;
    out.gap_mm                 = gapMm;
    out.effective_er           = bestR.effective_er;
    out.delay_ps_per_mm        = bestR.delay_ps_per_mm;
    out.resolved_model         = bestR.resolved_model;
    out.resolved_model_label   = bestR.resolved_model_label;
    out.reference_layers_label = bestR.reference_layers_label;
    out.ok                     = (std::abs(out.achieved_ohms - target) <= std::max(2.5, target * 0.05));

    if (!out.ok)
    {
        out.note = "当前层叠介质下受最小线宽(" + FormatMm(minW, 3) + "mm)限制，最接近可达 "
                   + FormatOhms(out.achieved_ohms) + " Ω（建议换用更厚介质或 3313/7628 叠构）";
    }
    else
    {
        out.note = out.resolved_model_label + " · 参考层 " + out.reference_layers_label;
    }
    return out;
}

int ResolveCopperLayerIndexByName(const StackupSnapshot& aStackup, std::string_view aLayerName)
{
    StackupSnapshot s = aStackup;
    s.NormalizeDefaultIfEmpty();
    const std::string q = ToLowerAscii(aLayerName);
    for (int i = 0; i < static_cast<int>(s.copper_layers.size()); ++i)
    {
        if (ToLowerAscii(s.copper_layers[i].layer_name) == q)
            return i;
    }
    if (q == "f.cu" || q == "top" || q == "l1")
        return 0;
    if (q == "b.cu" || q == "bottom")
        return static_cast<int>(s.copper_layers.size()) - 1;
    if (q.rfind("in", 0) == 0)
    {
        try
        {
            const int inIdx = std::stoi(q.substr(2));
            if (inIdx >= 1 && inIdx < static_cast<int>(s.copper_layers.size()) - 1)
                return inIdx;
        }
        catch (...)
        {
        }
    }
    return 0;
}

std::string CopperLayerDisplayName(const StackupSnapshot& aStackup, int aCopperLayerIndex)
{
    StackupSnapshot s = aStackup;
    s.NormalizeDefaultIfEmpty();
    const int idx = std::clamp(aCopperLayerIndex, 0, static_cast<int>(s.copper_layers.size()) - 1);
    return s.copper_layers[idx].layer_name;
}

bool TryInferImpedanceFromIdentifier(
    std::string_view aNameOrDirective,
    bool&            aOutIsDiff,
    double&          aOutTargetOhms)
{
    const std::string s = ToUpperAscii(aNameOrDirective);
    if (s.empty())
        return false;

    const bool hasDiffWord =
        (s.find("DIFF") != std::string::npos || s.find("_DP") != std::string::npos ||
         s.find("_DM") != std::string::npos || s.find("USB") != std::string::npos ||
         s.find("HDMI") != std::string::npos || s.find("PCIE") != std::string::npos ||
         s.find("MIPI") != std::string::npos || s.find("LVDS") != std::string::npos ||
         s.find("ETH") != std::string::npos ||
         (s.find("RGMII") == std::string::npos && s.find("MDI") != std::string::npos) ||
         s.find("SATA") != std::string::npos || s.find("TMDS") != std::string::npos ||
         s.find("_P") != std::string::npos || s.find("_N") != std::string::npos);

    // 1. Explicit ohm / impedance token scan: e.g. "90R", "90OHM", "100Ω", "Z0=50", "IMP:90", "IMP_100"
    auto tryParseNumAt = [&](size_t pos) -> double
    {
        if (pos >= s.size() || !std::isdigit(static_cast<unsigned char>(s[pos])))
            return -1.0;
        size_t end = pos;
        bool   dot = false;
        while (end < s.size())
        {
            if (std::isdigit(static_cast<unsigned char>(s[end])))
                ++end;
            else if (!dot && s[end] == '.' && end + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[end + 1])))
            {
                dot = true;
                ++end;
            }
            else
                break;
        }
        try
        {
            const double val = std::stod(s.substr(pos, end - pos));
            return (val >= 20.0 && val <= 160.0) ? val : -1.0;
        }
        catch (...)
        {
            return -1.0;
        }
    };

    // Guard against false positives on passive designators/values like R100, C50, VCC_5V
    auto isStandaloneTokenStart = [&](size_t pos) -> bool
    {
        if (pos == 0)
            return true;
        const char prev = s[pos - 1];
        return !std::isalnum(static_cast<unsigned char>(prev));
    };

    for (size_t i = 0; i < s.size(); ++i)
    {
        if (!std::isdigit(static_cast<unsigned char>(s[i])) || !isStandaloneTokenStart(i))
            continue;
        const double val = tryParseNumAt(i);
        if (val < 0.0)
            continue;
        size_t end = i;
        while (end < s.size() && (std::isdigit(static_cast<unsigned char>(s[end])) || s[end] == '.'))
            ++end;
        const std::string_view tail(s.data() + end, s.size() - end);
        const bool explicitOhmSuffix =
            (tail.rfind("R", 0) == 0 && (tail.size() == 1 || !std::isalnum(static_cast<unsigned char>(tail[1])))) ||
            (tail.rfind("OHM", 0) == 0) ||
            (tail.rfind("Ω", 0) == 0);
        const bool explicitImpPrefix =
            (i >= 3 && s.substr(i - 3, 3) == "Z0=") ||
            (i >= 4 && (s.substr(i - 4, 4) == "IMP:" || s.substr(i - 4, 4) == "IMP=" || s.substr(i - 4, 4) == "IMP_")) ||
            (i >= 5 && (s.substr(i - 5, 5) == "DIFF_" || s.substr(i - 5, 5) == "ZDIFF"));

        if (explicitOhmSuffix || explicitImpPrefix)
        {
            aOutTargetOhms = val;
            if (s.find("SE_") != std::string::npos || s.find("SINGLE") != std::string::npos)
            {
                aOutIsDiff = false;
            }
            else if (hasDiffWord)
            {
                aOutIsDiff = true;
            }
            else if (val >= 82.0 && val <= 125.0)
            {
                aOutIsDiff = true;
            }
            else
            {
                aOutIsDiff = false;
            }
            return true;
        }
    }

    // Check UTF-8 omega suffix ("90Ω")
    const size_t omegaPos = s.find("Ω");
    if (omegaPos != std::string::npos && omegaPos > 0)
    {
        size_t start = omegaPos;
        while (start > 0 && (std::isdigit(static_cast<unsigned char>(s[start - 1])) || s[start - 1] == '.'))
            --start;
        if (start < omegaPos)
        {
            const double val = tryParseNumAt(start);
            if (val > 0.0)
            {
                aOutTargetOhms = val;
                aOutIsDiff     = hasDiffWord || (val >= 82.0);
                return true;
            }
        }
    }

    // Standard high-speed differential net/class keywords without explicit number
    if (s == "USB" || s == "USB_DP" || s == "USB_DN" || s == "USB_DM" ||
        s == "USB_D+" || s == "USB_D-" || s.find("USB_90") != std::string::npos)
    {
        aOutIsDiff     = true;
        aOutTargetOhms = 90.0;
        return true;
    }
    if (s == "HDMI" || s == "ETH" || s == "MIPI" || s == "LVDS" || s == "SATA" ||
        s == "DIFF_100" || s.find("100_DIFF") != std::string::npos || s.find("100OHM_DIFF") != std::string::npos)
    {
        aOutIsDiff     = true;
        aOutTargetOhms = 100.0;
        return true;
    }
    if (s == "PCIE_GEN4" || s == "PCIE4" || s == "DIFF_85")
    {
        aOutIsDiff     = true;
        aOutTargetOhms = 85.0;
        return true;
    }
    if (s == "RF" || s == "ANT" || s == "SE_50" || s == "RF_50")
    {
        aOutIsDiff     = false;
        aOutTargetOhms = 50.0;
        return true;
    }

    return false;
}

bool MatchNetOrClassScope(std::string_view aPattern, std::string_view aCandidate)
{
    if (aPattern.empty() || aCandidate.empty())
        return false;
    if (ToLowerAscii(aPattern) == ToLowerAscii(aCandidate))
        return true;
    if (aPattern.find('*') != std::string_view::npos || aPattern.find('?') != std::string_view::npos)
        return WildcardMatchIcase(aPattern, aCandidate);
    return false;
}

std::filesystem::path ProjectImpedanceConfigPath(const std::filesystem::path& aProjectFileOrDir)
{
    if (aProjectFileOrDir.empty())
        return {};
    std::filesystem::path p = aProjectFileOrDir;
    std::error_code       ec;
    if (std::filesystem::is_directory(p, ec))
        return p / "lixteen_impedance.json";
    std::filesystem::path stem = p.stem();
    if (stem.empty())
        return p.parent_path() / "lixteen_impedance.json";
    return p.parent_path() / (stem.string() + ".lixteen_impedance.json");
}

bool LoadProjectImpedanceConfig(const std::filesystem::path& aConfigPath, ProjectImpedanceConfig& aOutConfig)
{
    aOutConfig = ProjectImpedanceConfig{};
    if (aConfigPath.empty())
        return false;

    std::ifstream ifs(aConfigPath, std::ios::binary);
    if (!ifs.is_open())
        return false;

    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    const nlohmann::json j = nlohmann::json::parse(raw, nullptr, false);
    if (!j.is_object())
        return false;

    aOutConfig.active_stackup_preset_id    = j.value("active_stackup_preset_id", std::string());
    aOutConfig.drc_check_enabled           = j.value("drc_check_enabled", true);
    aOutConfig.drc_tolerance_pct           = std::clamp(j.value("drc_tolerance_pct", 10.0), 1.0, 50.0);
    aOutConfig.drc_severity                = j.value("drc_severity", std::string("error"));
    if (aOutConfig.drc_severity != "warning")
        aOutConfig.drc_severity = "error";
    aOutConfig.auto_calc_on_import_and_eco = j.value("auto_calc_on_import_and_eco", true);

    if (j.contains("rules") && j["rules"].is_array())
    {
        for (const auto& rj : j["rules"])
        {
            if (!rj.is_object())
                continue;
            NetImpedanceRule r;
            r.id                = rj.value("id", std::string());
            r.scope_kind        = rj.value("scope_kind", std::string("netclass"));
            r.scope_name        = rj.value("scope_name", std::string());
            r.is_differential   = rj.value("is_differential", false);
            r.target_ohms       = std::clamp(rj.value("target_ohms", 50.0), 15.0, 200.0);
            r.model             = static_cast<ImpedanceModelKind>(
                std::clamp(rj.value("model", 0), 0, static_cast<int>(ImpedanceModelKind::OuterGcpwDiff)));
            r.preferred_layer   = rj.value("preferred_layer", std::string("F.Cu"));
            r.preferred_gap_mm  = std::clamp(rj.value("preferred_gap_mm", 0.15), 0.05, 2.0);
            r.computed_width_mm = std::max(0.0, rj.value("computed_width_mm", 0.0));
            r.computed_gap_mm   = std::max(0.0, rj.value("computed_gap_mm", 0.0));
            r.enabled           = rj.value("enabled", true);
            if (!r.scope_name.empty())
                aOutConfig.rules.push_back(std::move(r));
        }
    }
    return true;
}

bool SaveProjectImpedanceConfig(const std::filesystem::path& aConfigPath, const ProjectImpedanceConfig& aConfig)
{
    if (aConfigPath.empty())
        return false;

    std::error_code ec;
    if (aConfigPath.has_parent_path())
        std::filesystem::create_directories(aConfigPath.parent_path(), ec);

    nlohmann::json j = nlohmann::json::object();
    j["version"]                    = 1;
    j["active_stackup_preset_id"]   = aConfig.active_stackup_preset_id;
    j["drc_check_enabled"]          = aConfig.drc_check_enabled;
    j["drc_tolerance_pct"]          = std::clamp(aConfig.drc_tolerance_pct, 1.0, 50.0);
    j["drc_severity"]               = (aConfig.drc_severity == "warning") ? "warning" : "error";
    j["auto_calc_on_import_and_eco"] = aConfig.auto_calc_on_import_and_eco;

    nlohmann::json arr = nlohmann::json::array();
    for (const auto& r : aConfig.rules)
    {
        if (r.scope_name.empty())
            continue;
        arr.push_back({
            {"id", r.id.empty() ? (r.scope_kind + ":" + r.scope_name) : r.id},
            {"scope_kind", r.scope_kind},
            {"scope_name", r.scope_name},
            {"is_differential", r.is_differential},
            {"target_ohms", r.target_ohms},
            {"model", static_cast<int>(r.model)},
            {"preferred_layer", r.preferred_layer},
            {"preferred_gap_mm", r.preferred_gap_mm},
            {"computed_width_mm", r.computed_width_mm},
            {"computed_gap_mm", r.computed_gap_mm},
            {"enabled", r.enabled},
        });
    }
    j["rules"] = std::move(arr);

    std::ofstream ofs(aConfigPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
        return false;
    ofs << j.dump(2);
    return ofs.good();
}

std::vector<ImpedanceDrcFinding> EvaluateRoutedTracksImpedance(
    const StackupSnapshot&                aStackup,
    const ProjectImpedanceConfig&         aConfig,
    const std::vector<RoutedTrackSample>& aSamples)
{
    size_t evaluated = 0;
    return EvaluateRoutedTracksImpedanceWithCount(aStackup, aConfig, aSamples, evaluated);
}

std::vector<ImpedanceDrcFinding> EvaluateRoutedTracksImpedanceWithCount(
    const StackupSnapshot&                aStackup,
    const ProjectImpedanceConfig&         aConfig,
    const std::vector<RoutedTrackSample>& aSamples,
    size_t&                               aEvaluated)
{
    aEvaluated = 0;
    std::vector<ImpedanceDrcFinding> findings;
    if (!aConfig.drc_check_enabled || aConfig.rules.empty() || aSamples.empty())
        return findings;

    StackupSnapshot s = aStackup;
    s.NormalizeDefaultIfEmpty();
    const double tolPct = std::clamp(aConfig.drc_tolerance_pct, 0.5, 50.0);

    // Match each sample against the highest-priority enabled rule (exact net rule > pattern net rule > netclass rule)
    auto findRuleForSample = [&](const RoutedTrackSample& smp) -> const NetImpedanceRule*
    {
        const NetImpedanceRule* best      = nullptr;
        int                     bestScore = -1;
        for (const auto& rule : aConfig.rules)
        {
            if (!rule.enabled || rule.target_ohms < 15.0)
                continue;
            if (rule.scope_kind == "net")
            {
                if (ToLowerAscii(rule.scope_name) == ToLowerAscii(smp.net_name))
                {
                    if (bestScore < 30)
                    {
                        best      = &rule;
                        bestScore = 30;
                    }
                }
                else if (MatchNetOrClassScope(rule.scope_name, smp.net_name) && bestScore < 20)
                {
                    best      = &rule;
                    bestScore = 20;
                }
            }
            else
            {
                if (MatchNetOrClassScope(rule.scope_name, smp.netclass_name) && bestScore < 10)
                {
                    best      = &rule;
                    bestScore = 10;
                }
            }
        }
        return best;
    };

    // Group matched samples by (rule_id, net_or_pair_key, copper_layer_index)
    struct GroupBucket
    {
        const NetImpedanceRule*        rule = nullptr;
        int                            cu_layer = 0;
        std::string                    layer_name;
        std::string                    display_net;
        std::string                    partner_net;
        std::vector<RoutedTrackSample> long_segments;
        std::vector<RoutedTrackSample> all_segments;
        bool                           any_missing_ref = false;
    };

    std::map<std::string, GroupBucket> buckets;

    auto canonicalPairKey = [](const std::string& a, const std::string& b) -> std::string
    {
        if (b.empty())
            return a;
        return (ToLowerAscii(a) <= ToLowerAscii(b)) ? (a + " / " + b) : (b + " / " + a);
    };

    for (const auto& smp : aSamples)
    {
        if (smp.length_mm <= 0.01 || smp.width_mm <= 0.005)
            continue;
        const NetImpedanceRule* rule = findRuleForSample(smp);
        if (!rule)
            continue;

        const std::string pairName = rule->is_differential
                                         ? canonicalPairKey(smp.net_name, smp.partner_net_name)
                                         : smp.net_name;
        const std::string key = rule->scope_name + "|" + pairName + "|" + std::to_string(smp.copper_layer_index);
        GroupBucket&      b   = buckets[key];
        b.rule                = rule;
        b.cu_layer            = smp.copper_layer_index;
        b.layer_name          = smp.layer_name.empty() ? CopperLayerDisplayName(s, smp.copper_layer_index) : smp.layer_name;
        b.display_net         = pairName;
        if (b.partner_net.empty() && !smp.partner_net_name.empty())
            b.partner_net = smp.partner_net_name;
        if (!smp.has_reference_plane)
            b.any_missing_ref = true;
        b.all_segments.push_back(smp);
        if (smp.length_mm >= 0.80)
            b.long_segments.push_back(smp);
    }

    for (const auto& [key, b] : buckets)
    {
        (void)key;
        const auto& segs = b.long_segments.empty() ? b.all_segments : b.long_segments;
        if (segs.empty() || !b.rule)
            continue;

        // Pick dominant routed width/gap by total routed length, and track the worst violating segment for click-to-focus
        double totalLen      = 0.0;
        double weightedW     = 0.0;
        double gapWeightLen  = 0.0;
        double weightedGap   = 0.0;
        double cpwGapLen     = 0.0;
        double weightedCpwG  = 0.0;

        for (const auto& sg : segs)
        {
            totalLen += sg.length_mm;
            weightedW += sg.width_mm * sg.length_mm;
            if (b.rule->is_differential && sg.measured_diff_gap_mm > 0.01)
            {
                gapWeightLen += sg.length_mm;
                weightedGap  += sg.measured_diff_gap_mm * sg.length_mm;
            }
            if (sg.coplanar_gnd_gap_mm > 0.01)
            {
                cpwGapLen   += sg.length_mm;
                weightedCpwG += sg.coplanar_gnd_gap_mm * sg.length_mm;
            }
        }

        if (totalLen <= 0.05)
            continue;

        const double avgW   = weightedW / totalLen;
        const double avgGap = (gapWeightLen > 0.05) ? (weightedGap / gapWeightLen) : b.rule->preferred_gap_mm;
        const double avgCpw = (cpwGapLen > 0.05) ? (weightedCpwG / cpwGapLen) : b.rule->preferred_gap_mm;

        ImpedanceGeometryParams evalP;
        evalP.copper_layer_index  = b.cu_layer;
        evalP.model               = b.rule->model;
        evalP.is_differential     = b.rule->is_differential;
        evalP.width_mm            = avgW;
        evalP.diff_gap_mm         = avgGap;
        evalP.coplanar_gnd_gap_mm = avgCpw;
        evalP.include_soldermask  = true;

        const ImpedanceAnalysisResult measured = AnalyzeTraceImpedance(s, evalP);
        const double actualOhms   = b.rule->is_differential ? measured.zdiff_ohms : measured.z0_ohms;
        if (measured.valid && std::isfinite(actualOhms) && actualOhms > 0)
            ++aEvaluated;
        const double devPct       = ((actualOhms - b.rule->target_ohms) / b.rule->target_ohms) * 100.0;
        const bool   exceedsTol   = std::abs(devPct) > tolPct;
        const bool   diffUncoupled = b.rule->is_differential && gapWeightLen <= 0.05 && totalLen >= 2.0;

        if (!exceedsTol && !b.any_missing_ref && !diffUncoupled)
            continue;

        // Synthesize recommended width on this exact layer
        ImpedanceSynthesisRequest synReq;
        synReq.copper_layer_index = b.cu_layer;
        synReq.model              = b.rule->model;
        synReq.is_differential    = b.rule->is_differential;
        synReq.target_ohms        = b.rule->target_ohms;
        synReq.preferred_gap_mm   = (gapWeightLen > 0.05) ? avgGap : b.rule->preferred_gap_mm;
        const ImpedanceSynthesisResult rec = SynthesizeImpedanceGeometry(s, synReq);

        // Locate representative segment with largest deviation (or longest segment) for exact canvas jump
        const RoutedTrackSample* focusSeg = &segs.front();
        double                   worstScore = -1.0;
        for (const auto& sg : segs)
        {
            ImpedanceGeometryParams sp = evalP;
            sp.width_mm    = sg.width_mm;
            sp.diff_gap_mm = (sg.measured_diff_gap_mm > 0.01) ? sg.measured_diff_gap_mm : avgGap;
            const auto sr  = AnalyzeTraceImpedance(s, sp);
            const double sz = b.rule->is_differential ? sr.zdiff_ohms : sr.z0_ohms;
            const double sc = std::abs(sz - b.rule->target_ohms) * 10.0 + std::min(10.0, sg.length_mm);
            if (sc > worstScore)
            {
                worstScore = sc;
                focusSeg   = &sg;
            }
        }

        ImpedanceDrcFinding f;
        f.rule_scope_name         = b.rule->scope_name;
        f.net_name                = b.display_net;
        f.partner_net_name        = b.partner_net;
        f.layer_name              = b.layer_name;
        f.is_differential         = b.rule->is_differential;
        f.missing_reference_plane = b.any_missing_ref;
        f.target_ohms             = b.rule->target_ohms;
        f.measured_ohms           = actualOhms;
        f.deviation_pct           = devPct;
        f.tolerance_pct           = tolPct;
        f.actual_width_mm         = avgW;
        f.actual_gap_mm           = avgGap;
        f.recommended_width_mm    = rec.width_mm;
        f.recommended_gap_mm      = rec.gap_mm;
        f.model_label             = measured.resolved_model_label;
        f.item_uuid               = focusSeg->item_uuid;
        f.x_mm                    = focusSeg->x_mm;
        f.y_mm                    = focusSeg->y_mm;

        const std::string signPrefix = (devPct >= 0.0) ? "+" : "";
        if (b.any_missing_ref && !exceedsTol)
        {
            f.title  = (f.is_differential ? "差分阻抗网络缺少邻近完整参考地层" : "阻抗网络缺少邻近完整参考地层");
            f.detail = "网络「" + f.net_name + "」位于 " + f.layer_name + "（规则 " + f.rule_scope_name + " 目标 " + FormatOhms(f.target_ohms)
                       + " Ω），按理想相邻平面计算为 " + FormatOhms(actualOhms)
                       + " Ω，但相邻参考层未检测到有效铺铜参考平面，实际回流路径不连续。";
        }
        else if (diffUncoupled && !exceedsTol)
        {
            f.title  = "差分对未检测到邻近耦合走线段";
            f.detail = "差分网络「" + f.net_name + "」在 " + f.layer_name + " 已布线 " + FormatMm(totalLen, 1)
                       + " mm，但 P/N 两根线未形成平行等距耦合，建议以差分线宽 "
                       + FormatMm(rec.width_mm, 3) + " mm / 间距 " + FormatMm(rec.gap_mm, 3) + " mm 重新并行走线。";
        }
        else
        {
            f.title = (f.is_differential ? "差分阻抗超出允许误差" : "单端阻抗超出允许误差")
                      + std::string(" (") + signPrefix + FormatOhms(devPct) + "%)";
            f.detail = "网络「" + f.net_name + "」在 " + f.layer_name + " 实测"
                       + (f.is_differential ? "差分" : "单端") + "阻抗 " + FormatOhms(actualOhms)
                       + " Ω（目标 " + FormatOhms(f.target_ohms) + " Ω，偏差 " + signPrefix + FormatOhms(devPct)
                       + "%，超出允许误差 ±" + FormatOhms(tolPct) + "%；模型：" + f.model_label + "）。"
                       + "当前平均线宽 " + FormatMm(avgW, 3) + " mm"
                       + (f.is_differential ? (" / 实测耦合间距 " + FormatMm(avgGap, 3) + " mm") : "")
                       + (b.any_missing_ref ? "（且相邻层缺少参考地铜皮）" : "")
                       + "；按当前叠构建议调整为线宽 " + FormatMm(rec.width_mm, 3) + " mm"
                       + (f.is_differential ? (" / 间距 " + FormatMm(rec.gap_mm, 3) + " mm") : "") + "。";
        }

        findings.push_back(std::move(f));
    }

    return findings;
}

} // namespace lixteen::pcb
