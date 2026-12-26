#include "lixteen/calc/engineering_calculator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <limits>

namespace lixteen::calc
{
namespace
{

constexpr double kPi      = 3.14159265358979323846;
constexpr double kC0      = 299792458.0;  // m/s
constexpr double kRhoCu20 = 1.68e-8;      // Ohm*m at 20 C
constexpr double kAlphaCu = 0.00393;      // 1/K

constexpr std::array<double, 12> kE12 = {
    1.0, 1.2, 1.5, 1.8, 2.2, 2.7, 3.3, 3.9, 4.7, 5.6, 6.8, 8.2
};

constexpr std::array<double, 24> kE24 = {
    1.0, 1.1, 1.2, 1.3, 1.5, 1.6, 1.8, 2.0, 2.2, 2.4, 2.7, 3.0,
    3.3, 3.6, 3.9, 4.3, 4.7, 5.1, 5.6, 6.2, 6.8, 7.5, 8.2, 9.1
};

constexpr std::array<double, 96> kE96 = {
    1.00, 1.02, 1.05, 1.07, 1.10, 1.13, 1.15, 1.18, 1.21, 1.24, 1.27, 1.30,
    1.33, 1.37, 1.40, 1.43, 1.47, 1.50, 1.54, 1.58, 1.62, 1.65, 1.69, 1.74,
    1.78, 1.82, 1.87, 1.91, 1.96, 2.00, 2.05, 2.10, 2.15, 2.21, 2.26, 2.32,
    2.37, 2.43, 2.49, 2.55, 2.61, 2.67, 2.74, 2.80, 2.87, 2.94, 3.01, 3.09,
    3.16, 3.24, 3.32, 3.40, 3.48, 3.57, 3.65, 3.74, 3.83, 3.92, 4.02, 4.12,
    4.22, 4.32, 4.42, 4.53, 4.64, 4.75, 4.87, 4.99, 5.11, 5.23, 5.36, 5.49,
    5.62, 5.76, 5.90, 6.04, 6.19, 6.34, 6.49, 6.65, 6.81, 6.98, 7.15, 7.32,
    7.50, 7.68, 7.87, 8.06, 8.25, 8.45, 8.66, 8.87, 9.09, 9.31, 9.53, 9.76
};

template <std::size_t N>
double SnapToSeries(double val, const std::array<double, N>& series)
{
    if (!std::isfinite(val) || val <= 0.0) return 0.0;
    const double exp10 = std::floor(std::log10(val));
    const double scale = std::pow(10.0, exp10);
    double best = series.front() * scale;
    double bestErr = std::numeric_limits<double>::max();
    for (double m : series)
    {
        const double cand = m * scale;
        const double err  = std::abs(cand - val) / val;
        if (err < bestErr) { bestErr = err; best = cand; }
    }
    const double up = series.front() * scale * 10.0;
    if (std::abs(up - val) / val < bestErr) best = up;
    return best;
}

// Merged standard 1% resistor mantissas (E96 U E24, ~112 values/decade, stocked by Yageo/UniOhm/LCSC)
const std::vector<double>& Standard1PctMantissas()
{
    static const std::vector<double> kMerged = []() {
        std::vector<double> v(kE96.begin(), kE96.end());
        for (double m : kE24)
        {
            bool dup = false;
            for (double e : v)
            {
                if (std::abs(e - m) < 1e-4) { dup = true; break; }
            }
            if (!dup) v.push_back(m);
        }
        std::sort(v.begin(), v.end());
        return v;
    }();
    return kMerged;
}

double SnapToStandard1Pct(double val)
{
    if (!std::isfinite(val) || val <= 0.0) return 0.0;
    const auto& series = Standard1PctMantissas();
    const double exp10 = std::floor(std::log10(val));
    const double scale = std::pow(10.0, exp10);
    double best = series.front() * scale;
    double bestErr = std::numeric_limits<double>::max();
    for (double m : series)
    {
        const double cand = m * scale;
        const double err  = std::abs(cand - val) / val;
        if (err < bestErr) { bestErr = err; best = cand; }
    }
    const double up = series.front() * scale * 10.0;
    if (std::abs(up - val) / val < bestErr) best = up;
    return best;
}

struct Abcd2x2
{
    std::complex<double> A{1.0, 0.0}, B{0.0, 0.0};
    std::complex<double> C{0.0, 0.0}, D{1.0, 0.0};
};

Abcd2x2 MulAbcd(const Abcd2x2& m1, const Abcd2x2& m2)
{
    return {
        m1.A * m2.A + m1.B * m2.C,
        m1.A * m2.B + m1.B * m2.D,
        m1.C * m2.A + m1.D * m2.C,
        m1.C * m2.B + m1.D * m2.D,
    };
}

}  // namespace

double SnapToE96(double value_ohms) { return SnapToSeries(value_ohms, kE96); }
double SnapToE24(double value_ohms) { return SnapToSeries(value_ohms, kE24); }
double SnapToE12(double value)      { return SnapToSeries(value, kE12); }

std::vector<StandardPairSuggestion> FindBestE96DividerPairs(
    double vin_v,
    double vout_target_v,
    double target_r_total_ohm,
    int    max_results)
{
    std::vector<StandardPairSuggestion> out;
    if (vin_v <= 0.0 || vout_target_v <= 0.0 || vout_target_v >= vin_v) return out;
    const double rTotPref = std::clamp(target_r_total_ohm, 200.0, 5e6);
    const double ratio    = vout_target_v / vin_v;  // R2 / (R1 + R2)
    const double r2Ideal  = rTotPref * ratio;
    const double baseExp  = std::floor(std::log10(std::max(10.0, r2Ideal)));

    const auto& std1 = Standard1PctMantissas();
    for (int de = -1; de <= 1; ++de)
    {
        const double sc = std::pow(10.0, baseExp + de);
        for (double m : std1)
        {
            const double r2 = m * sc;
            if (r2 < 10.0 || r2 > 1e7) continue;
            const double r1Exact = r2 * (vin_v / vout_target_v - 1.0);
            const double r1      = SnapToStandard1Pct(r1Exact);
            if (r1 <= 0.0) continue;
            const double vAct = vin_v * r2 / (r1 + r2);
            const double err  = (vAct - vout_target_v) / vout_target_v * 100.0;
            const double iq   = (vin_v / (r1 + r2)) * 1000.0;
            out.push_back({r1, r2, vAct, err, iq});
        }
    }
    auto scorePair = [&](const StandardPairSuggestion& x) -> double {
        const double decDist = std::abs(std::log10(std::max(1.0, x.r1_ohm + x.r2_ohm) / rTotPref));
        return std::abs(x.error_pct) + 0.015 * decDist;
    };
    std::sort(out.begin(), out.end(), [&](const StandardPairSuggestion& a, const StandardPairSuggestion& b)
    {
        return scorePair(a) < scorePair(b);
    });
    if (static_cast<int>(out.size()) > max_results)
        out.resize(static_cast<std::size_t>(std::max(1, max_results)));
    return out;
}

std::vector<StandardPairSuggestion> FindBestE96DcdcFbPairs(
    double vfb_v,
    double vout_target_v,
    double rbot_pref_ohm,
    int    max_results)
{
    std::vector<StandardPairSuggestion> out;
    if (vfb_v <= 0.0 || vout_target_v <= vfb_v) return out;
    const double rBotPref = std::clamp(rbot_pref_ohm, 500.0, 500000.0);
    const double baseExp  = std::floor(std::log10(rBotPref));

    const auto& std1 = Standard1PctMantissas();
    for (int de = -1; de <= 1; ++de)
    {
        const double sc = std::pow(10.0, baseExp + de);
        for (double m : std1)
        {
            const double rBot = m * sc;
            if (rBot < 100.0 || rBot > 1e6) continue;
            const double rTopExact = rBot * (vout_target_v / vfb_v - 1.0);
            const double rTop      = SnapToStandard1Pct(rTopExact);
            if (rTop <= 0.0) continue;
            const double vAct = vfb_v * (1.0 + rTop / rBot);
            const double err  = (vAct - vout_target_v) / vout_target_v * 100.0;
            const double iq   = (vout_target_v / (rTop + rBot)) * 1000.0;
            out.push_back({rTop, rBot, vAct, err, iq});
        }
    }
    auto scoreFb = [&](const StandardPairSuggestion& x) -> double {
        const double decDist = std::abs(std::log10(std::max(1.0, x.r2_ohm) / rBotPref));
        return std::abs(x.error_pct) + 0.015 * decDist;
    };
    std::sort(out.begin(), out.end(), [&](const StandardPairSuggestion& a, const StandardPairSuggestion& b)
    {
        return scoreFb(a) < scoreFb(b);
    });
    if (static_cast<int>(out.size()) > max_results)
        out.resize(static_cast<std::size_t>(std::max(1, max_results)));
    return out;
}

// ============================================================================
// 1. RC Delay / Charging Time
// ============================================================================
RcDelayResult SolveRcDelay(const RcDelayInput& in)
{
    RcDelayResult res;
    if (in.vin_v <= 0.0 || in.vth_v <= 0.0 || in.vth_v >= in.vin_v)
    {
        res.error = "需满足 0 < 阈值电压 Vth < 输入电压 Vin";
        return res;
    }
    const double kFactor = -std::log(1.0 - in.vth_v / in.vin_v);  // t / (R*C)
    double R = in.r_ohm;
    double C = in.c_f;
    double t = in.t_delay_s;

    if (in.mode == RcDelaySolveMode::ForwardTime)
    {
        if (R <= 0.0 || C <= 0.0) { res.error = "R 与 C 必须大于 0"; return res; }
        t = R * C * kFactor;
    }
    else if (in.mode == RcDelaySolveMode::ReverseR)
    {
        if (t <= 0.0 || C <= 0.0) { res.error = "目标延迟时间与 C 必须大于 0"; return res; }
        R = t / (C * kFactor);
    }
    else
    {
        if (t <= 0.0 || R <= 0.0) { res.error = "目标延迟时间与 R 必须大于 0"; return res; }
        C = t / (R * kFactor);
    }

    res.ok            = true;
    res.r_ohm         = R;
    res.r_e96_ohm     = SnapToE96(R);
    res.c_f           = C;
    res.c_e12_f       = SnapToE12(C);
    res.tau_s         = R * C;
    res.t_delay_s     = t;
    res.t_10_90_s     = std::log(9.0) * res.tau_s;  // 2.197224577 * RC
    res.fc_hz         = 1.0 / (2.0 * kPi * res.tau_s);
    res.vth_ratio_pct = (in.vth_v / in.vin_v) * 100.0;

    const double tEnd = std::max(5.0 * res.tau_s, 1.35 * res.t_delay_s);
    const int nPts = 80;
    res.curve_t_s.reserve(nPts);
    res.curve_v.reserve(nPts);
    for (int i = 0; i < nPts; ++i)
    {
        const double ti = tEnd * static_cast<double>(i) / static_cast<double>(nPts - 1);
        res.curve_t_s.push_back(ti);
        res.curve_v.push_back(in.vin_v * (1.0 - std::exp(-ti / res.tau_s)));
    }
    return res;
}

// ============================================================================
// 2. Crystal Load / Bypass Capacitor
// ============================================================================
CrystalCapResult SolveCrystalLoadCap(const CrystalCapInput& in)
{
    CrystalCapResult res;
    if (in.c_stray_pf < 0.0 || in.c_stray_pf > 30.0)
    {
        res.error = "寄生电容 Cstray 应在 0~30 pF 范围内";
        return res;
    }

    if (in.mode == CrystalCapSolveMode::ReverseC1C2)
    {
        if (in.cl_target_pf <= in.c_stray_pf + 0.5)
        {
            res.error = "目标负载电容 CL 必须大于寄生电容 Cstray";
            return res;
        }
        const double cExact = 2.0 * (in.cl_target_pf - in.c_stray_pf);
        const double cStd   = SnapToE12(cExact);
        res.ok              = true;
        res.c1_pf           = cExact;
        res.c2_pf           = cExact;
        res.cl_effective_pf = in.cl_target_pf;
        res.c_std_e12_pf    = cStd;
        res.cl_with_e12_pf  = 0.5 * cStd + in.c_stray_pf;
        res.cl_err_pf       = res.cl_with_e12_pf - in.cl_target_pf;
    }
    else
    {
        if (in.c1_pf <= 0.0 || in.c2_pf <= 0.0)
        {
            res.error = "匹配电容 C1 与 C2 必须大于 0";
            return res;
        }
        const double cl = (in.c1_pf * in.c2_pf) / (in.c1_pf + in.c2_pf) + in.c_stray_pf;
        res.ok              = true;
        res.c1_pf           = in.c1_pf;
        res.c2_pf           = in.c2_pf;
        res.cl_effective_pf = cl;
        res.c_std_e12_pf    = SnapToE12(0.5 * (in.c1_pf + in.c2_pf));
        res.cl_with_e12_pf  = cl;
        res.cl_err_pf       = 0.0;
    }

    // Approximate critical transconductance: gm_crit = 4 * ESR * (2*pi*f)^2 * (C0 + CL)^2 (assume C0 ~ 5 pF)
    const double fHz = std::max(0.032768e6, in.freq_mhz * 1e6);
    const double esr = std::max(1.0, in.esr_ohm);
    const double cTotF = (res.cl_effective_pf + 5.0) * 1e-12;
    const double w = 2.0 * kPi * fHz;
    res.gm_crit_ms = 4.0 * esr * (w * w) * (cTotF * cTotF) * 1000.0;  // mA/V
    return res;
}

// ============================================================================
// 3. Resistor Voltage Divider
// ============================================================================
DividerResult SolveResistorDivider(const DividerInput& in)
{
    DividerResult res;
    if (in.vin_v <= 0.0)
    {
        res.error = "输入电压 Vin 必须大于 0";
        return res;
    }

    auto effectiveLower = [&](double r2) -> double
    {
        if (in.r_load_ohm > 0.0)
            return (r2 * in.r_load_ohm) / (r2 + in.r_load_ohm);
        return r2;
    };

    double r1 = in.r1_ohm;
    double r2 = in.r2_ohm;
    double vout = in.vout_v;

    if (in.mode == DividerSolveMode::ForwardVout)
    {
        if (r1 <= 0.0 || r2 <= 0.0) { res.error = "R1 与 R2 必须大于 0"; return res; }
        const double rLow = effectiveLower(r2);
        vout = in.vin_v * rLow / (r1 + rLow);
    }
    else if (in.mode == DividerSolveMode::ReverseR1)
    {
        if (vout <= 0.0 || vout >= in.vin_v || r2 <= 0.0)
        {
            res.error = "需满足 0 < Vout < Vin 且 R2 > 0";
            return res;
        }
        const double rLow = effectiveLower(r2);
        r1 = rLow * (in.vin_v / vout - 1.0);
    }
    else if (in.mode == DividerSolveMode::ReverseR2)
    {
        if (vout <= 0.0 || vout >= in.vin_v || r1 <= 0.0)
        {
            res.error = "需满足 0 < Vout < Vin 且 R1 > 0";
            return res;
        }
        const double rLowReq = r1 * vout / (in.vin_v - vout);
        if (in.r_load_ohm > 0.0)
        {
            if (in.r_load_ohm <= rLowReq)
            {
                res.error = "负载电阻 RL 过小，即使去掉 R2 也无法达到目标 Vout";
                return res;
            }
            r2 = (rLowReq * in.r_load_ohm) / (in.r_load_ohm - rLowReq);
        }
        else
        {
            r2 = rLowReq;
        }
    }
    else  // AutoE96Pair
    {
        if (vout <= 0.0 || vout >= in.vin_v)
        {
            res.error = "需满足 0 < Vout < Vin";
            return res;
        }
        res.e96_pairs = FindBestE96DividerPairs(in.vin_v, vout, in.r_total_pref_ohm, 3);
        if (res.e96_pairs.empty()) { res.error = "未找到匹配的 E96 分压组合"; return res; }
        r1   = res.e96_pairs.front().r1_ohm;
        r2   = res.e96_pairs.front().r2_ohm;
        vout = res.e96_pairs.front().actual_v;
    }

    const double r1Std  = SnapToE96(r1);
    const double r2Std  = SnapToE96(r2);
    const double rLow   = effectiveLower(r2);
    const double rLowStd = effectiveLower(r2Std);
    const double vStd   = in.vin_v * rLowStd / (r1Std + rLowStd);
    const double iTotA  = in.vin_v / (r1 + rLow);

    res.ok             = true;
    res.r1_ohm         = r1;
    res.r2_ohm         = r2;
    res.r1_e96_ohm     = r1Std;
    res.r2_e96_ohm     = r2Std;
    res.vout_v         = vout;
    res.vout_e96_v     = vStd;
    res.vout_err_pct   = (in.mode == DividerSolveMode::AutoE96Pair)
                             ? res.e96_pairs.front().error_pct
                             : ((vStd - vout) / std::max(1e-9, vout) * 100.0);
    res.r_thevenin_ohm = (r1 * rLow) / (r1 + rLow);
    res.iq_ma          = iTotA * 1000.0;
    res.p_r1_mw        = (in.vin_v - vout) * (in.vin_v - vout) / r1 * 1000.0;
    res.p_r2_mw        = (vout * vout) / r2 * 1000.0;
    res.attenuation_db = 20.0 * std::log10(std::max(1e-12, vout / in.vin_v));
    if (res.e96_pairs.empty() && vout > 0.0 && vout < in.vin_v)
        res.e96_pairs = FindBestE96DividerPairs(in.vin_v, vout, r1 + r2, 3);
    return res;
}

// ============================================================================
// 4. Parallel Equivalent Resistor
// ============================================================================
ParallelRResult SolveParallelResistor(const ParallelRInput& in)
{
    ParallelRResult res;
    if (in.mode == ParallelRSolveMode::ForwardReq)
    {
        double invSum = 0.0;
        double serSum = 0.0;
        int cnt = 0;
        for (double r : {in.r1_ohm, in.r2_ohm, in.r3_ohm, in.r4_ohm})
        {
            if (r > 0.0)
            {
                invSum += 1.0 / r;
                serSum += r;
                ++cnt;
            }
        }
        if (cnt < 2) { res.error = "至少需要输入 2 颗有效正阻值电阻"; return res; }
        res.ok           = true;
        res.r_eq_ohm     = 1.0 / invSum;
        res.r_series_ohm = serSum;
        res.r2_solved_ohm = in.r2_ohm;
        res.r2_e96_ohm   = SnapToE96(res.r_eq_ohm);
        res.r_eq_with_e96 = res.r_eq_ohm;
        res.active_count = cnt;
    }
    else  // ReverseR2
    {
        if (in.r1_ohm <= 0.0 || in.r_target_ohm <= 0.0 || in.r_target_ohm >= in.r1_ohm)
        {
            res.error = "反推并联电阻需满足 0 < 目标阻值 Req < 现有电阻 R1";
            return res;
        }
        const double r2    = (in.r1_ohm * in.r_target_ohm) / (in.r1_ohm - in.r_target_ohm);
        const double r2Std = SnapToE96(r2);
        const double reqStd = (in.r1_ohm * r2Std) / (in.r1_ohm + r2Std);
        res.ok            = true;
        res.r_eq_ohm      = in.r_target_ohm;
        res.r_series_ohm  = in.r1_ohm + r2;
        res.r2_solved_ohm = r2;
        res.r2_e96_ohm    = r2Std;
        res.r_eq_with_e96 = reqStd;
        res.err_pct       = (reqStd - in.r_target_ohm) / in.r_target_ohm * 100.0;
        res.active_count  = 2;
    }

    if (in.v_applied_v > 0.0 && res.r_eq_ohm > 0.0)
    {
        res.total_i_ma = (in.v_applied_v / res.r_eq_ohm) * 1000.0;
        res.total_p_mw = (in.v_applied_v * in.v_applied_v / res.r_eq_ohm) * 1000.0;
    }
    return res;
}

// ============================================================================
// 5. Parallel / Series Equivalent Capacitor
// ============================================================================
CapCombResult SolveCapacitorCombination(const CapCombInput& in)
{
    CapCombResult res;
    if (in.mode == CapCombSolveMode::ForwardBoth)
    {
        double parSum = 0.0;
        double invSum = 0.0;
        int cnt = 0;
        for (double c : {in.c1_f, in.c2_f, in.c3_f, in.c4_f})
        {
            if (c > 0.0)
            {
                parSum += c;
                invSum += 1.0 / c;
                ++cnt;
            }
        }
        if (cnt < 2) { res.error = "至少需要输入 2 颗有效正容值电容"; return res; }
        res.ok           = true;
        res.c_parallel_f = parSum;
        res.c_series_f   = 1.0 / invSum;
        res.c2_solved_f  = in.c2_f;
        res.c2_e12_f     = SnapToE12(parSum);
        res.c_with_e12_f = parSum;
        res.active_count = cnt;
    }
    else if (in.mode == CapCombSolveMode::ReverseParC2)
    {
        if (in.c1_f <= 0.0 || in.c_target_f <= in.c1_f)
        {
            res.error = "反推并联补容需满足 目标容值 Ctarget > 现有容值 C1";
            return res;
        }
        const double c2    = in.c_target_f - in.c1_f;
        const double c2Std = SnapToE12(c2);
        const double cAct  = in.c1_f + c2Std;
        res.ok           = true;
        res.c_parallel_f = in.c_target_f;
        res.c_series_f   = (in.c1_f * c2) / (in.c1_f + c2);
        res.c2_solved_f  = c2;
        res.c2_e12_f     = c2Std;
        res.c_with_e12_f = cAct;
        res.err_pct      = (cAct - in.c_target_f) / in.c_target_f * 100.0;
        res.active_count = 2;
    }
    else  // ReverseSerC2
    {
        if (in.c1_f <= 0.0 || in.c_target_f <= 0.0 || in.c_target_f >= in.c1_f)
        {
            res.error = "反推串联降容需满足 0 < 目标容值 Ctarget < 现有容值 C1";
            return res;
        }
        const double c2    = (in.c1_f * in.c_target_f) / (in.c1_f - in.c_target_f);
        const double c2Std = SnapToE12(c2);
        const double cAct  = (in.c1_f * c2Std) / (in.c1_f + c2Std);
        res.ok           = true;
        res.c_parallel_f = in.c1_f + c2;
        res.c_series_f   = in.c_target_f;
        res.c2_solved_f  = c2;
        res.c2_e12_f     = c2Std;
        res.c_with_e12_f = cAct;
        res.err_pct      = (cAct - in.c_target_f) / in.c_target_f * 100.0;
        res.active_count = 2;
    }
    return res;
}

// ============================================================================
// 6. LED Current-Limiting Resistor & I2C Pull-Up
// ============================================================================
LedI2cResult SolveLedOrI2c(const LedI2cInput& in)
{
    LedI2cResult res;
    if (in.mode == LedI2cMode::I2cPullup)
    {
        if (in.vs_v <= in.vol_max_v || in.iol_ma <= 0.0 || in.cbus_pf <= 0.0 || in.tr_max_ns <= 0.0)
        {
            res.error = "I2C 参数需满足 VDD > VOL 且 IOL / Cbus / tr > 0";
            return res;
        }
        // Standard NXP UM10204 I2C spec:
        // Rmin = (VDD - VOL_max) / IOL
        // Rmax = tr_max / (0.8473 * Cbus)
        const double rMin = (in.vs_v - in.vol_max_v) / (in.iol_ma * 1e-3);
        const double rMax = (in.tr_max_ns * 1e-9) / (0.8473 * in.cbus_pf * 1e-12);
        res.ok           = true;
        res.i2c_rmin_ohm = rMin;
        res.i2c_rmax_ohm = rMax;
        if (rMax < rMin)
        {
            res.error = "总线电容 Cbus 过大或驱动能力不足，导致 Rmax < Rmin";
            res.i2c_rrec_ohm = SnapToE24(rMin);
        }
        else
        {
            const double rGeom = std::sqrt(rMin * rMax);
            res.i2c_rrec_ohm   = SnapToE24(rGeom);
        }
        return res;
    }

    if (in.vs_v <= in.vf_v || in.vf_v < 0.0)
    {
        res.error = "电源电压 Vs 必须大于 LED 正向压降 Vf";
        return res;
    }
    if (in.mode == LedI2cMode::LedForwardR)
    {
        if (in.if_ma <= 0.0) { res.error = "目标电流 If 必须大于 0"; return res; }
        const double r   = (in.vs_v - in.vf_v) / (in.if_ma * 1e-3);
        const double r24 = SnapToE24(r);
        res.ok          = true;
        res.r_exact_ohm = r;
        res.r_e24_ohm   = r24;
        res.if_ma       = in.if_ma;
        res.p_res_mw    = (in.vs_v - in.vf_v) * in.if_ma;
        res.p_led_mw    = in.vf_v * in.if_ma;
    }
    else
    {
        if (in.r_ohm <= 0.0) { res.error = "限流电阻 R 必须大于 0"; return res; }
        const double iMa = (in.vs_v - in.vf_v) / in.r_ohm * 1000.0;
        res.ok          = true;
        res.r_exact_ohm = in.r_ohm;
        res.r_e24_ohm   = SnapToE24(in.r_ohm);
        res.if_ma       = iMa;
        res.p_res_mw    = (in.vs_v - in.vf_v) * iMa;
        res.p_led_mw    = in.vf_v * iMa;
    }
    return res;
}

// ============================================================================
// 7. LC Resonance Frequency
// ============================================================================
LcResResult SolveLcResonance(const LcResInput& in)
{
    LcResResult res;
    double L  = in.l_h;
    double C  = in.c_f;
    double f0 = in.f0_hz;

    if (in.mode == LcResSolveMode::ForwardF0)
    {
        if (L <= 0.0 || C <= 0.0) { res.error = "电感 L 与电容 C 必须大于 0"; return res; }
        f0 = 1.0 / (2.0 * kPi * std::sqrt(L * C));
    }
    else if (in.mode == LcResSolveMode::ReverseL)
    {
        if (f0 <= 0.0 || C <= 0.0) { res.error = "目标频率 f0 与电容 C 必须大于 0"; return res; }
        const double w = 2.0 * kPi * f0;
        L = 1.0 / (w * w * C);
    }
    else
    {
        if (f0 <= 0.0 || L <= 0.0) { res.error = "目标频率 f0 与电感 L 必须大于 0"; return res; }
        const double w = 2.0 * kPi * f0;
        C = 1.0 / (w * w * L);
    }

    const double z0 = std::sqrt(L / C);
    const bool parallel = in.topology == LcTopology::Parallel;
    const double loss = parallel ? in.r_parallel_ohm : in.r_ser_ohm;
    if (!(loss > 0.0) || !std::isfinite(loss))
    {
        res.error = parallel ? "并联电阻 Rp 必须大于 0" : "串联电阻 Rs 必须大于 0";
        return res;
    }
    const double q = parallel ? loss / z0 : z0 / loss;
    if (!(q > 0.0 && f0 > 0.0) || !std::isfinite(q) || !std::isfinite(f0 / q))
    {
        res.error = "请核对频率、电感和电容范围";
        return res;
    }

    res.ok       = true;
    res.l_h      = L;
    res.c_f      = C;
    res.f0_hz    = f0;
    res.z0_ohm   = z0;
    res.q_factor = q;
    res.bw_hz    = f0 / q;
    res.xl_at_f0 = 2.0 * kPi * f0 * L;
    return res;
}

// ============================================================================
// 8. 1st-Order Low-Pass / High-Pass Filter (RC & RL)
// ============================================================================
SimpleFilterResult SolveSimpleFilter(const SimpleFilterInput& in)
{
    SimpleFilterResult res;
    const bool isRc = (in.kind == SimpleFilterKind::RcLowPass || in.kind == SimpleFilterKind::RcHighPass);
    const bool isLp = (in.kind == SimpleFilterKind::RcLowPass || in.kind == SimpleFilterKind::RlLowPass);

    double R  = in.r_ohm;
    double C  = in.c_f;
    double L  = in.l_h;
    double fc = in.fc_hz;

    if (isRc)
    {
        if (in.mode == SimpleFilterSolveMode::ForwardFc)
        {
            if (R <= 0.0 || C <= 0.0) { res.error = "R 与 C 必须大于 0"; return res; }
            fc = 1.0 / (2.0 * kPi * R * C);
        }
        else if (in.mode == SimpleFilterSolveMode::ReverseR)
        {
            if (fc <= 0.0 || C <= 0.0) { res.error = "目标截止频率 fc 与 C 必须大于 0"; return res; }
            R = 1.0 / (2.0 * kPi * fc * C);
        }
        else
        {
            if (fc <= 0.0 || R <= 0.0) { res.error = "目标截止频率 fc 与 R 必须大于 0"; return res; }
            C = 1.0 / (2.0 * kPi * fc * R);
        }
        res.tau_s = R * C;
    }
    else  // RL filter: fc = R / (2*pi*L)
    {
        if (in.mode == SimpleFilterSolveMode::ForwardFc)
        {
            if (R <= 0.0 || L <= 0.0) { res.error = "R 与 L 必须大于 0"; return res; }
            fc = R / (2.0 * kPi * L);
        }
        else if (in.mode == SimpleFilterSolveMode::ReverseR)
        {
            if (fc <= 0.0 || L <= 0.0) { res.error = "目标截止频率 fc 与 L 必须大于 0"; return res; }
            R = 2.0 * kPi * fc * L;
        }
        else
        {
            if (fc <= 0.0 || R <= 0.0) { res.error = "目标截止频率 fc 与 R 必须大于 0"; return res; }
            L = R / (2.0 * kPi * fc);
        }
        res.tau_s = L / R;
    }

    auto evalTransfer = [&](double fHz, double& outDb, double& outPhaseDeg)
    {
        const double r = std::max(1e-12, fHz / fc);
        if (isLp)
        {
            const double mag = 1.0 / std::sqrt(1.0 + r * r);
            outDb       = 20.0 * std::log10(std::max(1e-12, mag));
            outPhaseDeg = -std::atan(r) * 180.0 / kPi;
        }
        else
        {
            const double mag = r / std::sqrt(1.0 + r * r);
            outDb       = 20.0 * std::log10(std::max(1e-12, mag));
            outPhaseDeg = (0.5 * kPi - std::atan(r)) * 180.0 / kPi;
        }
    };

    res.ok        = true;
    res.r_ohm     = R;
    res.r_e96_ohm = SnapToE96(R);
    res.c_f       = C;
    res.c_e12_f   = SnapToE12(C);
    res.l_h       = L;
    res.fc_hz     = fc;
    evalTransfer(std::max(1e-3, in.f_test_hz), res.gain_test_db, res.phase_test_deg);

    const int nPts = 96;
    const double fStart = fc / 50.0;
    const double fStop  = fc * 50.0;
    const double log0   = std::log10(fStart);
    const double log1   = std::log10(fStop);
    res.bode_freqs_hz.reserve(nPts);
    res.bode_mag_db.reserve(nPts);
    res.bode_phase_deg.reserve(nPts);
    for (int i = 0; i < nPts; ++i)
    {
        const double fi = std::pow(10.0, log0 + (log1 - log0) * static_cast<double>(i) / static_cast<double>(nPts - 1));
        double db = 0.0, ph = 0.0;
        evalTransfer(fi, db, ph);
        res.bode_freqs_hz.push_back(fi);
        res.bode_mag_db.push_back(db);
        res.bode_phase_deg.push_back(ph);
    }
    return res;
}

// ============================================================================
// 9. Pi-Type Bandpass Filter (Exact 3rd-Order Synthesis + Exact ABCD Cascade S21/S11)
// ============================================================================
PiBpfResult SolvePiBandpassFilter(const PiBpfInput& in)
{
    PiBpfResult res;
    if (in.z0_ohm <= 0.0)
    {
        res.error = "特征阻抗 Z0 必须大于 0";
        return res;
    }

    double cp1 = in.cp1_f, lp1 = in.lp1_h;
    double ls  = in.ls_h,  cs  = in.cs_f;
    double cp2 = in.cp2_f, lp2 = in.lp2_h;
    double f0Center = in.f0_hz;
    double bwEst    = in.bw_hz;

    if (in.mode == PiBpfSolveMode::SynthesizeFromSpec)
    {
        if (in.f0_hz <= 0.0 || in.bw_hz <= 0.0 || in.bw_hz >= 1.5 * in.f0_hz)
        {
            res.error = "需满足 0 < 带宽 BW < 1.5 × 中心频率 f0";
            return res;
        }
        // Standard 3rd-order low-pass prototype coefficients (shunt-first Pi topology):
        double g1 = 1.0, g2 = 2.0, g3 = 1.0;
        if (in.approx == PiBpfApprox::Chebyshev01)      { g1 = 1.0316; g2 = 1.1474; g3 = 1.0316; }
        else if (in.approx == PiBpfApprox::Chebyshev05) { g1 = 1.5963; g2 = 1.0967; g3 = 1.5963; }

        const double w0  = 2.0 * kPi * in.f0_hz;
        const double dw  = 2.0 * kPi * in.bw_hz;  // angular bandwidth
        const double z0  = in.z0_ohm;

        // Lowpass-to-Bandpass exact transformation (Pi topology):
        // Shunt arm 1 (parallel resonator): Cp1 = g1 / (Z0 * dw),  Lp1 = Z0 * dw / (g1 * w0^2)
        // Series arm 2 (series resonator):  Ls  = g2 * Z0 / dw,    Cs  = dw / (g2 * Z0 * w0^2)
        // Shunt arm 3 (parallel resonator): Cp2 = g3 / (Z0 * dw),  Lp2 = Z0 * dw / (g3 * w0^2)
        cp1 = g1 / (z0 * dw);
        lp1 = (z0 * dw) / (g1 * w0 * w0);
        ls  = (g2 * z0) / dw;
        cs  = dw / (g2 * z0 * w0 * w0);
        cp2 = g3 / (z0 * dw);
        lp2 = (z0 * dw) / (g3 * w0 * w0);
    }
    else
    {
        if (cp1 <= 0.0 || lp1 <= 0.0 || ls <= 0.0 || cs <= 0.0 || cp2 <= 0.0 || lp2 <= 0.0)
        {
            res.error = "Π 型带通全部 6 颗元件（Cp1, Lp1, Ls, Cs, Cp2, Lp2）均须大于 0";
            return res;
        }
        const double f1 = 1.0 / (2.0 * kPi * std::sqrt(lp1 * cp1));
        const double f2 = 1.0 / (2.0 * kPi * std::sqrt(ls * cs));
        const double f3 = 1.0 / (2.0 * kPi * std::sqrt(lp2 * cp2));
        f0Center = std::cbrt(f1 * f2 * f3);
        // Approximate bandwidth from series resonator loaded Q: dw ~ 2*Z0 / Ls (for g2=2)
        bwEst = std::clamp(in.z0_ohm / (kPi * ls), 0.02 * f0Center, 1.2 * f0Center);
    }

    // Exact 2x2 complex ABCD cascade analysis of Pi network (Shunt Y1 -> Series Z2 -> Shunt Y3)
    auto evalPiS = [&](double fHz, double& outS21Db, double& outS11Db)
    {
        const double w = 2.0 * kPi * fHz;
        const std::complex<double> j(0.0, 1.0);
        const std::complex<double> y1 = j * w * cp1 + 1.0 / (j * w * lp1);
        const std::complex<double> z2 = j * w * ls + 1.0 / (j * w * cs);
        const std::complex<double> y3 = j * w * cp2 + 1.0 / (j * w * lp2);

        const Abcd2x2 m1{{1.0, 0.0}, {0.0, 0.0}, y1, {1.0, 0.0}};
        const Abcd2x2 m2{{1.0, 0.0}, z2, {0.0, 0.0}, {1.0, 0.0}};
        const Abcd2x2 m3{{1.0, 0.0}, {0.0, 0.0}, y3, {1.0, 0.0}};
        const Abcd2x2 m  = MulAbcd(MulAbcd(m1, m2), m3);

        const double z0 = in.z0_ohm;
        const std::complex<double> denom = m.A + m.B / z0 + m.C * z0 + m.D;
        const std::complex<double> s21   = 2.0 / denom;
        const std::complex<double> s11   = (m.A + m.B / z0 - m.C * z0 - m.D) / denom;
        outS21Db = 20.0 * std::log10(std::max(1e-9, std::abs(s21)));
        outS11Db = 20.0 * std::log10(std::max(1e-9, std::abs(s11)));
    };

    const double fSpan = std::max(bwEst * 3.5, f0Center * 0.65);
    const double fMin  = std::max(f0Center * 0.15, f0Center - fSpan);
    const double fMax  = std::max(f0Center * 2.20, f0Center + fSpan);
    const int nPts = 241;
    res.freqs_hz.reserve(nPts);
    res.s21_db.reserve(nPts);
    res.s11_db.reserve(nPts);

    double peakS21 = -1e9;
    int    peakIdx = nPts / 2;
    for (int i = 0; i < nPts; ++i)
    {
        const double fi = fMin + (fMax - fMin) * static_cast<double>(i) / static_cast<double>(nPts - 1);
        double s21 = 0.0, s11 = 0.0;
        evalPiS(fi, s21, s11);
        res.freqs_hz.push_back(fi);
        res.s21_db.push_back(s21);
        res.s11_db.push_back(s11);
        if (s21 > peakS21) { peakS21 = s21; peakIdx = i; }
    }

    // Refine exact -3 dB cutoff frequencies fL and fH by linear interpolation around peakS21 - 3.0103 dB
    const double threshDb = peakS21 - 3.0103;
    double fL = res.freqs_hz.front();
    double fH = res.freqs_hz.back();
    for (int i = peakIdx; i > 0; --i)
    {
        if (res.s21_db[static_cast<std::size_t>(i - 1)] <= threshDb &&
            res.s21_db[static_cast<std::size_t>(i)] > threshDb)
        {
            const double y0 = res.s21_db[static_cast<std::size_t>(i - 1)];
            const double y1 = res.s21_db[static_cast<std::size_t>(i)];
            const double t  = (threshDb - y0) / std::max(1e-12, y1 - y0);
            fL = res.freqs_hz[static_cast<std::size_t>(i - 1)] +
                 t * (res.freqs_hz[static_cast<std::size_t>(i)] - res.freqs_hz[static_cast<std::size_t>(i - 1)]);
            break;
        }
    }
    for (int i = peakIdx; i + 1 < nPts; ++i)
    {
        if (res.s21_db[static_cast<std::size_t>(i)] > threshDb &&
            res.s21_db[static_cast<std::size_t>(i + 1)] <= threshDb)
        {
            const double y0 = res.s21_db[static_cast<std::size_t>(i)];
            const double y1 = res.s21_db[static_cast<std::size_t>(i + 1)];
            const double t  = (threshDb - y0) / std::min(-1e-12, y1 - y0);
            fH = res.freqs_hz[static_cast<std::size_t>(i)] +
                 t * (res.freqs_hz[static_cast<std::size_t>(i + 1)] - res.freqs_hz[static_cast<std::size_t>(i)]);
            break;
        }
    }

    double s21F0 = 0.0, s11F0 = 0.0, s212F0 = 0.0, s112F0 = 0.0;
    const double f0Meas = std::sqrt(std::max(1.0, fL * fH));
    evalPiS(f0Meas, s21F0, s11F0);
    evalPiS(2.0 * f0Meas, s212F0, s112F0);

    res.ok          = true;
    res.cp1_f       = cp1;
    res.lp1_h       = lp1;
    res.ls_h        = ls;
    res.cs_f        = cs;
    res.cp2_f       = cp2;
    res.lp2_h       = lp2;
    res.f0_hz       = f0Meas;
    res.fl_3db_hz   = fL;
    res.fh_3db_hz   = fH;
    res.bw_3db_hz   = std::max(0.0, fH - fL);
    res.q_loaded    = (res.bw_3db_hz > 1e-3) ? (f0Meas / res.bw_3db_hz) : 0.0;
    res.il_at_f0_db = -s21F0;
    res.rej_2f0_db  = -s212F0;
    return res;
}

// ============================================================================
// 10. DC-DC Output Voltage & FB Divider
// ============================================================================
DcdcFbResult SolveDcdcFbDivider(const DcdcFbInput& in)
{
    DcdcFbResult res;
    if (in.vfb_v <= 0.0)
    {
        res.error = "基准反馈电压 Vfb 必须大于 0";
        return res;
    }

    const bool useInj = (in.r_inj_ohm > 0.0);
    auto calcVout = [&](double rTop, double rBot) -> double
    {
        // KCL at FB node: (Vout - Vfb)/Rtop + (Vdac - Vfb)/Rinj = Vfb/Rbot
        double v = in.vfb_v * (1.0 + rTop / rBot);
        if (useInj)
            v += rTop * (in.vfb_v - in.vdac_v) / in.r_inj_ohm;
        return v;
    };

    double rTop = in.rtop_ohm;
    double rBot = in.rbot_ohm;
    double vout = in.vout_v;

    if (in.mode == DcdcFbSolveMode::ForwardVout)
    {
        if (rTop < 0.0 || rBot <= 0.0) { res.error = "Rtop >= 0 且 Rbot > 0"; return res; }
        vout = calcVout(rTop, rBot);
    }
    else if (in.mode == DcdcFbSolveMode::ReverseRtop)
    {
        if (rBot <= 0.0 || vout < in.vfb_v)
        {
            res.error = "需满足 目标 Vout >= Vfb 且 Rbot > 0";
            return res;
        }
        const double iNeeded = in.vfb_v / rBot + (useInj ? (in.vfb_v - in.vdac_v) / in.r_inj_ohm : 0.0);
        if (iNeeded <= 1e-12) { res.error = "注入电流过大，无法反推正阻值 Rtop"; return res; }
        rTop = (vout - in.vfb_v) / iNeeded;
    }
    else if (in.mode == DcdcFbSolveMode::ReverseRbot)
    {
        if (rTop <= 0.0 || vout <= in.vfb_v)
        {
            res.error = "需满足 目标 Vout > Vfb 且 Rtop > 0";
            return res;
        }
        const double iTop = (vout - in.vfb_v) / rTop;
        const double iBot = iTop + (useInj ? (in.vdac_v - in.vfb_v) / in.r_inj_ohm : 0.0);
        if (iBot <= 1e-12) { res.error = "Rbot 支路电流 <= 0，无法反推"; return res; }
        rBot = in.vfb_v / iBot;
    }
    else  // AutoE96Pair
    {
        if (vout <= in.vfb_v) { res.error = "目标 Vout 必须大于 Vfb"; return res; }
        res.e96_pairs = FindBestE96DcdcFbPairs(in.vfb_v, vout, std::max(1000.0, in.rbot_ohm), 3);
        if (res.e96_pairs.empty()) { res.error = "未找到匹配的 E96 FB 反馈电阻对"; return res; }
        rTop = res.e96_pairs.front().r1_ohm;
        rBot = res.e96_pairs.front().r2_ohm;
        vout = calcVout(rTop, rBot);
    }

    const double rTopStd = SnapToE96(rTop);
    const double rBotStd = SnapToE96(rBot);
    const double vStd    = calcVout(rTopStd, rBotStd);
    const double tol     = std::clamp(in.tol_pct, 0.0, 10.0) / 100.0;
    const double vMinTol = calcVout(rTop * (1.0 - tol), rBot * (1.0 + tol));
    const double vMaxTol = calcVout(rTop * (1.0 + tol), rBot * (1.0 - tol));

    res.ok             = true;
    res.rtop_ohm       = rTop;
    res.rbot_ohm       = rBot;
    res.rtop_e96_ohm   = rTopStd;
    res.rbot_e96_ohm   = rBotStd;
    res.vout_v         = vout;
    res.vout_e96_v     = vStd;
    res.vout_err_pct   = (vStd - vout) / std::max(1e-9, vout) * 100.0;
    res.vout_min_tol_v = vMinTol;
    res.vout_max_tol_v = vMaxTol;
    res.ifb_ua         = (in.vfb_v / std::max(1.0, rBot)) * 1e6;
    res.p_div_mw       = (vout * vout / std::max(1.0, rTop + rBot)) * 1000.0;
    if (in.cff_pf > 0.0 && rTop > 0.0 && rBot > 0.0)
    {
        const double cffF = in.cff_pf * 1e-12;
        const double rPar = (rTop * rBot) / (rTop + rBot);
        res.cff_fz_khz    = 1.0 / (2.0 * kPi * rTop * cffF) * 1e-3;
        res.cff_fp_khz    = 1.0 / (2.0 * kPi * rPar * cffF) * 1e-3;
    }
    if (res.e96_pairs.empty() && vout > in.vfb_v && !useInj)
        res.e96_pairs = FindBestE96DcdcFbPairs(in.vfb_v, vout, rBot, 3);
    return res;
}

// ============================================================================
// 11. DC-DC Buck / Boost Inductor & Ripple
// ============================================================================
DcdcPowerResult SolveDcdcInductor(const DcdcPowerInput& in)
{
    DcdcPowerResult res;
    if (in.vin_v <= 0.0 || in.vout_v <= 0.0 || in.iout_a <= 0.0 || in.fsw_hz <= 0.0)
    {
        res.error = "Vin, Vout, Iout, fsw 均须大于 0";
        return res;
    }
    const double eta = std::clamp(in.efficiency, 0.5, 0.99);
    double D = 0.5, ilAvg = in.iout_a, vOn = 0.0;

    if (in.topo == DcdcPowerTopo::Buck)
    {
        if (in.vout_v >= in.vin_v) { res.error = "Buck 降压需满足 Vout < Vin"; return res; }
        D     = in.vout_v / (in.vin_v * eta);
        D     = std::clamp(D, 0.02, 0.98);
        ilAvg = in.iout_a;
        vOn   = (in.vin_v - in.vout_v) * (in.vout_v / in.vin_v);  // = (Vin-Vout)*D_ideal
    }
    else  // Boost
    {
        if (in.vout_v <= in.vin_v) { res.error = "Boost 升压需满足 Vout > Vin"; return res; }
        D     = 1.0 - (in.vin_v * eta) / in.vout_v;
        D     = std::clamp(D, 0.02, 0.95);
        ilAvg = (in.vout_v * in.iout_a) / (in.vin_v * eta);
        vOn   = in.vin_v * D;
    }

    double L = in.l_h;
    double dIL = 0.0;
    if (in.mode == DcdcPowerSolveMode::ReverseInductor)
    {
        const double rFrac = std::clamp(in.ripple_pct, 5.0, 150.0) / 100.0;
        dIL = ilAvg * rFrac;
        L   = vOn / (in.fsw_hz * dIL);
    }
    else
    {
        if (L <= 0.0) { res.error = "电感 L 必须大于 0"; return res; }
        dIL = vOn / (in.fsw_hz * L);
    }

    const double iPeak = ilAvg + 0.5 * dIL;
    const double iRms  = std::sqrt(ilAvg * ilAvg + (dIL * dIL) / 12.0);
    const double vRipV = std::max(1e-3, in.vripple_mv * 1e-3);
    const double coutF = (in.topo == DcdcPowerTopo::Buck)
                             ? (dIL / (8.0 * in.fsw_hz * vRipV))
                             : ((in.iout_a * D) / (in.fsw_hz * vRipV));

    res.ok          = true;
    res.duty_cycle  = D;
    res.l_h         = L;
    res.l_std_h     = SnapToE12(L);
    res.il_avg_a    = ilAvg;
    res.delta_il_a  = dIL;
    res.ripple_pct  = (dIL / std::max(1e-9, ilAvg)) * 100.0;
    res.i_peak_a    = iPeak;
    res.i_rms_a     = iRms;
    res.i_sat_rec_a = iPeak * 1.30;
    res.cout_min_uf = coutF * 1e6;
    res.is_ccm      = (ilAvg > 0.5 * dIL);
    return res;
}

// ============================================================================
// 12. PCB Transmission Line Impedance (Real stackup_impedance.cpp solver)
// ============================================================================
PcbImpResult SolvePcbImpedance(const PcbImpInput& in)
{
    PcbImpResult res;
    if (in.h1_mm <= 0.01 || in.cu_thickness_mm <= 0.004 || in.er <= 1.0)
    {
        res.error = "介质厚 H、铜厚 T 须 > 0 且介电常数 Er > 1";
        return res;
    }

    const bool isStripline = (in.model == lixteen::pcb::ImpedanceModelKind::InnerStripline ||
                              in.model == lixteen::pcb::ImpedanceModelKind::InnerDiffStripline);
    const bool isDiff      = in.is_differential ||
                             in.model == lixteen::pcb::ImpedanceModelKind::OuterDiffMicrostrip ||
                             in.model == lixteen::pcb::ImpedanceModelKind::InnerDiffStripline ||
                             in.model == lixteen::pcb::ImpedanceModelKind::OuterGcpwDiff;

    lixteen::pcb::StackupSnapshot st;
    st.top_soldermask_mm    = in.soldermask_mm;
    st.bottom_soldermask_mm = in.soldermask_mm;
    st.soldermask_er        = in.soldermask_er;

    int targetCuIdx = 0;
    if (isStripline)
    {
        st.copper_layer_count = 4;
        st.copper_layers = {
            {0, "F.Cu",   0.035, true},
            {1, "In1.Cu", in.cu_thickness_mm, false},
            {2, "In2.Cu", 0.035, true},
            {3, "B.Cu",   0.035, true},
        };
        st.dielectrics = {
            {"prepreg", "FR4", in.h1_mm, in.er, 0.02},
            {"core",    "FR4", std::max(0.02, in.h2_mm), in.er, 0.02},
            {"prepreg", "FR4", in.h1_mm, in.er, 0.02},
        };
        targetCuIdx = 1;
    }
    else
    {
        st.copper_layer_count = 2;
        st.copper_layers = {
            {0, "F.Cu", in.cu_thickness_mm, false},
            {1, "B.Cu", 0.035, true},
        };
        st.dielectrics = {
            {"core", "FR4", in.h1_mm, in.er, 0.02},
        };
        targetCuIdx = 0;
    }

    double wMm = in.width_mm;
    if (in.mode == PcbImpSolveMode::ReverseWidth)
    {
        if (in.target_ohms < 10.0 || in.target_ohms > 250.0)
        {
            res.error = "目标阻抗需在 10~250 Ω 范围内";
            return res;
        }
        lixteen::pcb::ImpedanceSynthesisRequest sreq;
        sreq.copper_layer_index = targetCuIdx;
        sreq.model              = in.model;
        sreq.is_differential    = isDiff;
        sreq.target_ohms        = in.target_ohms;
        sreq.preferred_gap_mm   = (in.model == lixteen::pcb::ImpedanceModelKind::OuterGcpwSingle)
                                      ? in.cpw_ground_gap_mm
                                      : in.gap_mm;
        sreq.min_width_mm       = 0.04;
        sreq.max_width_mm       = 6.0;
        sreq.include_soldermask = (in.model != lixteen::pcb::ImpedanceModelKind::OuterMicrostrip);
        const auto sres = lixteen::pcb::SynthesizeImpedanceGeometry(st, sreq);
        if (!sres.ok)
        {
            res.error = sres.note.empty() ? "当前叠构无法收敛到目标阻抗" : sres.note;
            return res;
        }
        wMm = sres.width_mm;
    }

    lixteen::pcb::ImpedanceGeometryParams g;
    g.copper_layer_index  = targetCuIdx;
    g.model               = in.model;
    g.is_differential     = isDiff;
    g.width_mm            = std::max(0.03, wMm);
    g.diff_gap_mm         = std::max(0.05, in.gap_mm);
    g.coplanar_gnd_gap_mm = std::max(0.05, in.cpw_ground_gap_mm);
    g.include_soldermask  = (in.model != lixteen::pcb::ImpedanceModelKind::OuterMicrostrip);
    const auto ares = lixteen::pcb::AnalyzeTraceImpedance(st, g);
    if (!ares.valid)
    {
        res.error = ares.warning.empty() ? "阻抗几何求解失败" : ares.warning;
        return res;
    }

    const double zMain = isDiff ? ares.zdiff_ohms : ares.z0_ohms;
    res.ok            = true;
    res.width_mm      = g.width_mm;
    res.width_mil     = g.width_mm / 0.0254;
    res.gap_mm        = g.diff_gap_mm;
    res.gap_mil       = g.diff_gap_mm / 0.0254;
    res.z_ohms        = zMain;
    res.z_single_ohms = ares.z0_ohms;
    res.z_odd_ohms    = isDiff ? (0.5 * ares.zdiff_ohms) : ares.z0_ohms;
    res.z_even_ohms   = ares.zeven_ohms;
    res.eff_er        = ares.effective_er;
    res.delay_ps_mm   = ares.delay_ps_per_mm;
    res.err_pct       = (in.mode == PcbImpSolveMode::ReverseWidth && in.target_ohms > 0.0)
                            ? ((zMain - in.target_ohms) / in.target_ohms * 100.0)
                            : 0.0;
    return res;
}

// ============================================================================
// 13. PCB Trace Current Capacity (IPC-2221)
// ============================================================================
TraceCurrentResult SolvePcbTraceCurrent(const TraceCurrentInput& in)
{
    TraceCurrentResult res;
    if (in.copper_oz <= 0.0 || in.temp_rise_c <= 0.0)
    {
        res.error = "铜厚 (oz) 与允许温升 ΔT 必须大于 0";
        return res;
    }
    // IPC-2221 standard: I = k * (dT^0.44) * (A_mil2^0.725)
    // k = 0.048 (external), k = 0.024 (internal)
    const double k        = in.is_internal ? 0.024 : 0.048;
    const double thickMil = in.copper_oz * 1.378;  // 1 oz ~= 35 um ~= 1.378 mil
    const double thickMm  = in.copper_oz * 0.035;
    double wMm = in.width_mm;
    double curA = in.current_a;
    double areaMil2 = 0.0;

    if (in.mode == TraceCurrentSolveMode::ReverseWidth)
    {
        if (curA <= 0.0) { res.error = "目标电流必须大于 0"; return res; }
        areaMil2 = std::pow(curA / (k * std::pow(in.temp_rise_c, 0.44)), 1.0 / 0.725);
        const double wMil = areaMil2 / thickMil;
        wMm = wMil * 0.0254;
    }
    else
    {
        if (wMm <= 0.0) { res.error = "走线宽度必须大于 0"; return res; }
        const double wMil = wMm / 0.0254;
        areaMil2 = wMil * thickMil;
        curA     = k * std::pow(in.temp_rise_c, 0.44) * std::pow(areaMil2, 0.725);
    }

    const double tempOp = in.ambient_c + in.temp_rise_c;
    const double rhoT   = kRhoCu20 * (1.0 + kAlphaCu * (tempOp - 20.0));
    const double areaM2 = (wMm * 1e-3) * (thickMm * 1e-3);
    const double lenM   = std::max(0.0, in.length_mm) * 1e-3;
    const double rOhm   = (areaM2 > 1e-18) ? (rhoT * lenM / areaM2) : 0.0;

    res.ok                    = true;
    res.width_mm              = wMm;
    res.width_mil             = wMm / 0.0254;
    res.current_a             = curA;
    res.area_mil2             = areaMil2;
    res.resistance_mohm       = rOhm * 1000.0;
    res.voltage_drop_mv       = curA * rOhm * 1000.0;
    res.power_loss_mw         = curA * curA * rOhm * 1000.0;
    res.current_density_a_mm2 = (wMm * thickMm > 1e-12) ? (curA / (wMm * thickMm)) : 0.0;
    return res;
}

// ============================================================================
// 14. Engineering Unit Conversions
// ============================================================================
LengthUnitResult ConvertLengthFromMm(double mm)
{
    return {mm, mm / 0.0254, mm / 25.4, mm * 1000.0, mm / 0.035};
}

RfPowerUnitResult ConvertRfPowerFromDbm(double dbm, double z0_ohm)
{
    const double z0  = std::max(1.0, z0_ohm);
    const double mw  = std::pow(10.0, dbm / 10.0);
    const double w   = mw * 1e-3;
    const double vrm = std::sqrt(w * z0);
    return {dbm, mw, w, vrm, vrm * 2.0 * std::sqrt(2.0), z0};
}

RfPowerUnitResult ConvertRfPowerFromMw(double mw, double z0_ohm)
{
    const double m   = std::max(1e-15, mw);
    const double dbm = 10.0 * std::log10(m);
    return ConvertRfPowerFromDbm(dbm, z0_ohm);
}

RfPowerUnitResult ConvertRfPowerFromVrms(double vrms, double z0_ohm)
{
    const double z0 = std::max(1.0, z0_ohm);
    const double v  = std::max(1e-12, vrms);
    const double mw = (v * v / z0) * 1000.0;
    return ConvertRfPowerFromMw(mw, z0);
}

FreqWaveUnitResult ConvertFreqFromHz(double freq_hz, double er)
{
    const double f   = std::max(1e-6, freq_hz);
    const double e   = std::max(1.0, er);
    const double lam0 = (kC0 / f) * 1000.0;  // mm
    const double lamG = lam0 / std::sqrt(e);
    return {f, 1.0 / f, lam0, lamG, 0.25 * lamG, 0.10 * lamG};
}

}  // namespace lixteen::calc
