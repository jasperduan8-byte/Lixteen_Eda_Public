#include "lixteen/pcb/rigid_flex_model.h"
#include "lixteen/pcb/drc_rule_studio.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <regex>
#include <sstream>

namespace lixteen::pcb
{

namespace
{

constexpr double kPi      = 3.14159265358979323846;
constexpr double kDeg2Rad = kPi / 180.0;

std::string toLowerAscii(std::string_view aText)
{
    std::string out(aText.size(), '\0');
    for (size_t i = 0; i < aText.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(aText[i]);
        out[i]                = (c < 128) ? static_cast<char>(std::tolower(c)) : static_cast<char>(c);
    }
    return out;
}

bool containsAny(const std::string& aHaystackLower, const std::string& aHaystackRaw,
                 std::initializer_list<const char*> aNeedles)
{
    for (const char* n : aNeedles)
    {
        if (!n || !*n)
            continue;
        if (aHaystackLower.find(n) != std::string::npos || aHaystackRaw.find(n) != std::string::npos)
            return true;
    }
    return false;
}

double parseThicknessHintMm(const std::string& aText, double aFallbackMm)
{
    static const std::regex kMmRe(R"(([0-9]+(?:\.[0-9]+)?)\s*(?:mm|MM))");
    std::smatch             m;
    if (std::regex_search(aText, m, kMmRe) && m.size() >= 2)
    {
        try
        {
            const double val = std::stod(m[1].str());
            if (val >= 0.01 && val <= 5.0)
                return val;
        }
        catch (...)
        {
        }
    }
    return aFallbackMm;
}

std::string formatDouble2(double aVal)
{
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "%.2f", aVal);
    return std::string(buf);
}

bool rectsOverlap(double ax0, double ay0, double ax1, double ay1,
                  double bx0, double by0, double bx1, double by1,
                  double aMarginMm = 0.0)
{
    const double al = std::min(ax0, ax1) - aMarginMm;
    const double ar = std::max(ax0, ax1) + aMarginMm;
    const double at = std::min(ay0, ay1) - aMarginMm;
    const double ab = std::max(ay0, ay1) + aMarginMm;

    const double bl = std::min(bx0, bx1);
    const double br = std::max(bx0, bx1);
    const double bt = std::min(by0, by1);
    const double bb = std::max(by0, by1);

    return (al < br) && (ar > bl) && (at < bb) && (ab > bt);
}

bool pointInRect(double x, double y, double x0, double y0, double x1, double y1)
{
    const double l = std::min(x0, x1);
    const double r = std::max(x0, x1);
    const double t = std::min(y0, y1);
    const double b = std::max(y0, y1);
    return x >= l - 1e-4 && x <= r + 1e-4 && y >= t - 1e-4 && y <= b + 1e-4;
}

} // namespace

StiffenerVisualStyle GetStiffenerVisualStyle(StiffenerMaterial aMat) noexcept
{
    switch (aMat)
    {
    case StiffenerMaterial::PI:
        return { 0.68f, 0.42f, 0.04f, 1.0f, false, 0.18, "PI 聚酰亚胺补强", "PI" };
    case StiffenerMaterial::FR4:
        return { 0.30f, 0.50f, 0.31f, 1.0f, false, 0.60, "FR4 玻纤补强", "FR4" };
    case StiffenerMaterial::SUS304:
        return { 0.62f, 0.66f, 0.72f, 1.0f, true, 0.20, "SUS304 不锈钢片", "SUS304" };
    case StiffenerMaterial::Aluminum:
        return { 0.78f, 0.81f, 0.85f, 1.0f, true, 0.30, "铝片补强 (Al)", "Al" };
    case StiffenerMaterial::PSA3M:
        return { 0.89f, 0.91f, 0.94f, 0.78f, false, 0.10, "3M 背胶 (PSA)", "3M胶" };
    case StiffenerMaterial::EmiShield:
        return { 0.15f, 0.17f, 0.20f, 1.0f, true, 0.02, "EMI 电磁屏蔽膜", "EMI" };
    default:
        return { 0.68f, 0.42f, 0.04f, 1.0f, false, 0.18, "PI 聚酰亚胺补强", "PI" };
    }
}

const char* GetBendCurveProfileLabelZh(BendCurveProfile aProfile) noexcept
{
    switch (aProfile)
    {
    case BendCurveProfile::SmoothArc: return "整段圆弧（自然顺滑大弧）";
    case BendCurveProfile::SCurve:    return "S 型圆弧（两端平行错层）";
    case BendCurveProfile::ULoop:     return "U 型自然环（180° 水滴回折）";
    case BendCurveProfile::FoldLine:  return "分段折弯（多段定半径 R）";
    default:                          return "整段圆弧（自然顺滑大弧）";
    }
}

const char* GetFlexBoardModeLabelZh(FlexBoardMode aMode) noexcept
{
    switch (aMode)
    {
    case FlexBoardMode::RigidOnly: return "标准刚性板 (Rigid)";
    case FlexBoardMode::PureFpc:   return "纯软板 (FPC 排线)";
    case FlexBoardMode::RigidFlex: return "软硬结合板 (Rigid-Flex)";
    default:                       return "标准刚性板 (Rigid)";
    }
}

bool ParseHexColorRgb(std::string_view aHex, float& aR, float& aG, float& aB) noexcept
{
    if (!aHex.empty() && aHex[0] == '#')
        aHex.remove_prefix(1);
    if (aHex.size() != 6)
        return false;

    auto hexNib = [](char c) -> int
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };

    int n[6]{};
    for (int i = 0; i < 6; ++i)
    {
        n[i] = hexNib(aHex[static_cast<size_t>(i)]);
        if (n[i] < 0)
            return false;
    }
    aR = static_cast<float>((n[0] << 4) | n[1]) / 255.0f;
    aG = static_cast<float>((n[2] << 4) | n[3]) / 255.0f;
    aB = static_cast<float>((n[4] << 4) | n[5]) / 255.0f;
    return true;
}

// ============================================================================
// RigidFlexBendSolver
// ============================================================================

void RigidFlexBendSolver::Build(const RigidFlexConfig& aCfg,
                                double                 aFoldRatio,
                                double                 aBoardMinXmm,
                                double                 aBoardMinYmm,
                                double                 aBoardMaxXmm,
                                double                 aBoardMaxYmm)
{
    m_cfg         = aCfg;
    m_foldRatio   = std::clamp(aFoldRatio, 0.0, 1.0);
    m_active      = aCfg.enabled && (aCfg.board_mode != FlexBoardMode::RigidOnly ||
                                     !aCfg.regions.empty() || !aCfg.stiffeners.empty() || !aCfg.bend_lines.empty());
    m_hasBend     = false;
    m_maxAbsKappa = 0.0;
    m_minRadiusMm = 1e9;
    m_spans.clear();
    m_lut.clear();

    const bool alongX = (aCfg.bend_axis == BendAxisDirection::AlongX);
    const double rawMin = alongX ? std::min(aBoardMinXmm, aBoardMaxXmm) : std::min(aBoardMinYmm, aBoardMaxYmm);
    const double rawMax = alongX ? std::max(aBoardMinXmm, aBoardMaxXmm) : std::max(aBoardMinYmm, aBoardMaxYmm);
    const double spanTotal = std::max(10.0, rawMax - rawMin);
    m_sMin = rawMin - 2.0;
    m_sMax = rawMax + 2.0;

    if (!m_active)
        return;

    // 1. Collect bendable flex spans along primary bend axis (excluding rigid stiffeners at edges)
    auto addClippedFlexSpan = [&](double aS0, double aS1, double aThickMm)
    {
        double s0 = std::min(aS0, aS1);
        double s1 = std::max(aS0, aS1);
        for (const auto& st : aCfg.stiffeners)
        {
            if (!st.enabled || st.material == StiffenerMaterial::PSA3M || st.material == StiffenerMaterial::EmiShield)
                continue;
            const double st0 = alongX ? std::min(st.x0_mm, st.x1_mm) : std::min(st.y0_mm, st.y1_mm);
            const double st1 = alongX ? std::max(st.x0_mm, st.x1_mm) : std::max(st.y0_mm, st.y1_mm);
            if (st0 <= s0 + 0.5 && st1 < s1 - 2.5)
                s0 = std::max(s0, st1 + 0.5);
            if (st1 >= s1 - 0.5 && st0 > s0 + 2.5)
                s1 = std::min(s1, st0 - 0.5);
        }
        if (s1 - s0 > 1.5)
            m_spans.push_back({ s0, s1, std::clamp(aThickMm, 0.05, 1.0) });
    };

    for (const auto& reg : aCfg.regions)
    {
        if (reg.kind != RegionKind::Flex)
            continue;
        const double r0 = alongX ? reg.x0_mm : reg.y0_mm;
        const double r1 = alongX ? reg.x1_mm : reg.y1_mm;
        addClippedFlexSpan(r0, r1, reg.thickness_mm);
    }

    if (m_spans.empty() && aCfg.board_mode == FlexBoardMode::PureFpc)
    {
        addClippedFlexSpan(rawMin, rawMax, 0.13);
    }
    else if (m_spans.empty() && aCfg.board_mode == FlexBoardMode::RigidFlex)
    {
        // Fallback middle 40% flex bridge if user enabled Rigid-Flex without adding explicit flex regions yet
        addClippedFlexSpan(rawMin + spanTotal * 0.30, rawMin + spanTotal * 0.70, 0.14);
    }

    std::sort(m_spans.begin(), m_spans.end(),
              [](const BendSpan1d& a, const BendSpan1d& b) { return a.s0_mm < b.s0_mm; });

    // 2. Precompute explicit segmented fold intervals for BendCurveProfile::FoldLine
    struct FoldInterval
    {
        double s0    = 0.0;
        double s1    = 0.0;
        double kappa = 0.0;
    };
    std::vector<FoldInterval> foldIntervals;
    if (aCfg.curve_profile == BendCurveProfile::FoldLine)
    {
        for (const auto& bl : aCfg.bend_lines)
        {
            if (!bl.enabled)
                continue;
            const double thRad = bl.angle_deg * m_foldRatio * kDeg2Rad;
            if (std::abs(thRad) < 1e-4)
                continue;
            const double r = std::max(0.25, bl.radius_mm);
            const double arcL = r * std::abs(thRad);
            foldIntervals.push_back({ bl.axis_pos_mm - arcL * 0.5,
                                      bl.axis_pos_mm + arcL * 0.5,
                                      (thRad >= 0.0 ? 1.0 : -1.0) / r });
        }
        // If FoldLine selected but no bend lines defined yet, synthesize one centered on first flex span
        if (foldIntervals.empty() && !m_spans.empty() && m_foldRatio > 1e-4)
        {
            const double thRad = aCfg.arc_total_angle_deg * m_foldRatio * kDeg2Rad;
            const double r     = std::max(1.5, (m_spans[0].s1_mm - m_spans[0].s0_mm) * 0.18);
            const double arcL  = r * std::abs(thRad);
            const double mid   = 0.5 * (m_spans[0].s0_mm + m_spans[0].s1_mm);
            if (std::abs(thRad) > 1e-4)
            {
                foldIntervals.push_back({ mid - arcL * 0.5, mid + arcL * 0.5,
                                          (thRad >= 0.0 ? 1.0 : -1.0) / r });
            }
        }
    }

    auto kappaAt = [&](double s) -> double
    {
        if (m_foldRatio < 1e-4)
            return 0.0;

        if (aCfg.curve_profile == BendCurveProfile::FoldLine)
        {
            double k = 0.0;
            for (const auto& iv : foldIntervals)
            {
                if (s >= iv.s0 && s <= iv.s1)
                    k += iv.kappa;
            }
            return k;
        }

        const double softness = std::clamp(aCfg.arc_softness, 0.0, 1.0);
        for (size_t si = 0; si < m_spans.size(); ++si)
        {
            const auto& sp = m_spans[si];
            if (s < sp.s0_mm || s > sp.s1_mm)
                continue;
            const double len = std::max(1e-3, sp.s1_mm - sp.s0_mm);
            const double u   = (s - sp.s0_mm) / len; // [0..1]

            if (aCfg.curve_profile == BendCurveProfile::SmoothArc)
            {
                // Alternate bend direction on second flex span for natural dual-bridge geometry
                const double dir      = (m_spans.size() >= 2 && (si % 2 == 1)) ? -1.0 : 1.0;
                const double totalRad = aCfg.arc_total_angle_deg * m_foldRatio * dir * kDeg2Rad;
                // Integral of (1 - softness * cos(2*pi*u)) over [0,1] is strictly 1.0
                const double weight   = 1.0 - softness * std::cos(2.0 * kPi * u);
                return (totalRad / len) * weight;
            }

            if (aCfg.curve_profile == BendCurveProfile::SCurve)
            {
                const double ampRad = aCfg.s_curve_amplitude_deg * m_foldRatio * kDeg2Rad;
                return (ampRad * kPi / len) * std::sin(2.0 * kPi * u);
            }

            if (aCfg.curve_profile == BendCurveProfile::ULoop)
            {
                const double sign      = (aCfg.u_loop_sign >= 0) ? 1.0 : -1.0;
                const double targetDeg = (m_spans.size() >= 2 && (si % 2 == 1)) ? -90.0 * sign : 180.0 * sign;
                const double totalRad  = targetDeg * m_foldRatio * kDeg2Rad;
                const double weight    = 1.0 - 0.55 * std::cos(2.0 * kPi * u);
                return (totalRad / len) * weight;
            }
        }
        return 0.0;
    };

    // 3. Midpoint (RK2) integration along neutral axis -> strictly arc-length preserving LUT
    constexpr int kSteps = 256;
    m_ds = (m_sMax - m_sMin) / static_cast<double>(kSteps);
    m_lut.resize(static_cast<size_t>(kSteps + 1));

    double ps  = m_sMin;
    double pz  = 0.0;
    double phi = 0.0;
    m_lut[0]   = { m_sMin, ps, pz, phi, 1.0, 0.0, 0.0, 1.0 };

    for (int i = 1; i <= kSteps; ++i)
    {
        const double sm     = m_sMin + (static_cast<double>(i) - 0.5) * m_ds;
        const double km     = kappaAt(sm);
        const double absKm  = std::abs(km);
        if (absKm > m_maxAbsKappa)
            m_maxAbsKappa = absKm;
        const double phiMid = phi + km * m_ds * 0.5;
        ps += std::cos(phiMid) * m_ds;
        pz += std::sin(phiMid) * m_ds;
        phi += km * m_ds;

        const double c = std::cos(phi);
        const double sn = std::sin(phi);
        m_lut[static_cast<size_t>(i)] = { m_sMin + static_cast<double>(i) * m_ds, ps, pz, phi, c, sn, -sn, c };
    }

    m_hasBend     = (m_maxAbsKappa > 1e-5);
    m_minRadiusMm = m_hasBend ? (1.0 / m_maxAbsKappa) : 1e9;
}

RigidFlexBendSolver::LutSample RigidFlexBendSolver::sampleAxis(double aAxisCoordMm) const noexcept
{
    if (m_lut.empty() || !m_hasBend)
        return { aAxisCoordMm, aAxisCoordMm, 0.0, 0.0, 1.0, 0.0, 0.0, 1.0 };

    const double t = (aAxisCoordMm - m_sMin) / m_ds;
    if (t <= 0.0)
    {
        const auto&  f   = m_lut.front();
        const double off = aAxisCoordMm - m_sMin;
        return { aAxisCoordMm, f.ps + off * f.ts, f.pz + off * f.tz, f.phi, f.ts, f.tz, f.ns, f.nz };
    }
    const size_t lastIdx = m_lut.size() - 1;
    if (t >= static_cast<double>(lastIdx))
    {
        const auto&  f   = m_lut.back();
        const double off = aAxisCoordMm - m_sMax;
        return { aAxisCoordMm, f.ps + off * f.ts, f.pz + off * f.tz, f.phi, f.ts, f.tz, f.ns, f.nz };
    }

    const size_t i0   = static_cast<size_t>(t);
    const double frac = t - static_cast<double>(i0);
    const auto&  a    = m_lut[i0];
    const auto&  b    = m_lut[i0 + 1];
    const double phi  = a.phi + (b.phi - a.phi) * frac;
    const double c    = std::cos(phi);
    const double sn   = std::sin(phi);
    return {
        aAxisCoordMm,
        a.ps + (b.ps - a.ps) * frac,
        a.pz + (b.pz - a.pz) * frac,
        phi,
        c,
        sn,
        -sn,
        c
    };
}

Vec3d RigidFlexBendSolver::EvalPointMm(double aXmm, double aYmm, double aZmm) const noexcept
{
    if (!m_hasBend)
        return { aXmm, aYmm, aZmm };

    if (m_cfg.bend_axis == BendAxisDirection::AlongX)
    {
        const auto f = sampleAxis(aXmm);
        return { f.ps + aZmm * f.ns, aYmm, f.pz + aZmm * f.nz };
    }
    else
    {
        const auto f = sampleAxis(aYmm);
        return { aXmm, f.ps + aZmm * f.ns, f.pz + aZmm * f.nz };
    }
}

BendFrame3d RigidFlexBendSolver::EvalFrameMm(double aXmm, double aYmm) const noexcept
{
    if (!m_hasBend)
    {
        return {
            { aXmm, aYmm, 0.0 },
            { 1.0, 0.0, 0.0 },
            { 0.0, 1.0, 0.0 },
            { 0.0, 0.0, 1.0 }
        };
    }

    if (m_cfg.bend_axis == BendAxisDirection::AlongX)
    {
        const auto f = sampleAxis(aXmm);
        return {
            { f.ps, aYmm, f.pz },
            { f.ts, 0.0, f.tz },
            { 0.0, 1.0, 0.0 },
            { f.ns, 0.0, f.nz }
        };
    }
    else
    {
        const auto f = sampleAxis(aYmm);
        return {
            { aXmm, f.ps, f.pz },
            { 1.0, 0.0, 0.0 },
            { 0.0, f.ts, f.tz },
            { 0.0, f.ns, f.nz }
        };
    }
}

double RigidFlexBendSolver::LocalBoardThicknessMm(double aXmm, double aYmm, double aDefaultThickMm) const noexcept
{
    if (!m_active)
        return aDefaultThickMm;

    for (const auto& r : m_cfg.regions)
    {
        if (pointInRect(aXmm, aYmm, r.x0_mm, r.y0_mm, r.x1_mm, r.y1_mm))
            return std::clamp(r.thickness_mm, 0.04, 6.0);
    }
    if (m_cfg.board_mode == FlexBoardMode::PureFpc)
        return 0.13;
    return aDefaultThickMm;
}

bool RigidFlexBendSolver::IsPointInFlexMm(double aXmm, double aYmm) const noexcept
{
    if (!m_active)
        return false;

    for (const auto& r : m_cfg.regions)
    {
        if (pointInRect(aXmm, aYmm, r.x0_mm, r.y0_mm, r.x1_mm, r.y1_mm))
            return r.kind == RegionKind::Flex;
    }
    return m_cfg.board_mode == FlexBoardMode::PureFpc;
}

bool RigidFlexBendSolver::LocalSurfaceColorRgb(double aXmm, double aYmm, float& aR, float& aG, float& aB) const noexcept
{
    if (!m_active)
        return false;

    for (const auto& r : m_cfg.regions)
    {
        if (pointInRect(aXmm, aYmm, r.x0_mm, r.y0_mm, r.x1_mm, r.y1_mm))
        {
            if (ParseHexColorRgb(r.coverlay_color_hex, aR, aG, aB))
                return true;
            if (r.kind == RegionKind::Flex)
            {
                aR = 0.80f; aG = 0.54f; aB = 0.10f; // Classic amber PI coverlay
                return true;
            }
            return false;
        }
    }
    if (m_cfg.board_mode == FlexBoardMode::PureFpc)
    {
        aR = 0.82f; aG = 0.56f; aB = 0.11f;
        return true;
    }
    return false;
}

// ============================================================================
// Presets (auto-scaled to active board bounding box)
// ============================================================================

RigidFlexConfig MakePresetRigidFlexConfig(std::string_view aPresetId,
                                          double           aBoardMinXmm,
                                          double           aBoardMinYmm,
                                          double           aBoardMaxXmm,
                                          double           aBoardMaxYmm,
                                          double           aBoardThickMm)
{
    RigidFlexConfig cfg;
    const double x0 = std::min(aBoardMinXmm, aBoardMaxXmm);
    const double x1 = std::max(aBoardMinXmm, aBoardMaxXmm);
    const double y0 = std::min(aBoardMinYmm, aBoardMaxYmm);
    const double y1 = std::max(aBoardMinYmm, aBoardMaxYmm);
    const double w  = std::max(12.0, x1 - x0);
    const double h  = std::max(8.0, y1 - y0);

    cfg.enabled              = true;
    cfg.bend_axis            = (w >= h) ? BendAxisDirection::AlongX : BendAxisDirection::AlongY;
    cfg.preview_fold_ratio   = 0.75;
    cfg.auto_play_on_3d_open = true;
    cfg.show_stiffeners_3d   = true;
    cfg.show_psa_3d          = true;
    cfg.show_bend_overlay    = true;
    cfg.bend_subdivisions    = 24;

    auto mkRect = [&](double u0, double u1, double v0, double v1,
                      double& rx0, double& ry0, double& rx1, double& ry1)
    {
        if (cfg.bend_axis == BendAxisDirection::AlongX)
        {
            rx0 = x0 + w * u0; rx1 = x0 + w * u1;
            ry0 = y0 + h * v0; ry1 = y0 + h * v1;
        }
        else
        {
            rx0 = x0 + w * v0; rx1 = x0 + w * v1;
            ry0 = y0 + h * u0; ry1 = y0 + h * u1;
        }
    };
    const double axisStart = (cfg.bend_axis == BendAxisDirection::AlongX) ? x0 : y0;
    const double axisSpan  = (cfg.bend_axis == BendAxisDirection::AlongX) ? w : h;

    if (aPresetId == "pure_fpc_zif" || aPresetId == "fpc")
    {
        cfg.board_mode          = FlexBoardMode::PureFpc;
        cfg.curve_profile       = BendCurveProfile::SmoothArc;
        cfg.arc_total_angle_deg = 140.0;
        cfg.arc_softness        = 0.65;

        BoardRegionSpec f1;
        f1.id                 = "F1";
        f1.name               = "整板柔性排线 (2L PI)";
        f1.kind               = RegionKind::Flex;
        f1.x0_mm              = x0; f1.y0_mm = y0; f1.x1_mm = x1; f1.y1_mm = y1;
        f1.thickness_mm       = 0.12;
        f1.copper_layers      = 2;
        f1.coverlay_color_hex = "#D18E1D";
        cfg.regions.push_back(f1);

        StiffenerSpec s1;
        s1.id = "S1"; s1.name = "ZIF 金手指 PI 补强"; s1.material = StiffenerMaterial::PI;
        s1.side = BoardSide::Bottom; s1.thickness_mm = 0.18;
        mkRect(0.0, 0.16, 0.0, 1.0, s1.x0_mm, s1.y0_mm, s1.x1_mm, s1.y1_mm);
        cfg.stiffeners.push_back(s1);

        StiffenerSpec s2;
        s2.id = "S2"; s2.name = "连接器背面 SUS304 钢片"; s2.material = StiffenerMaterial::SUS304;
        s2.side = BoardSide::Bottom; s2.thickness_mm = 0.20;
        mkRect(0.82, 0.98, 0.08, 0.92, s2.x0_mm, s2.y0_mm, s2.x1_mm, s2.y1_mm);
        cfg.stiffeners.push_back(s2);

        StiffenerSpec s3;
        s3.id = "S3"; s3.name = "固定段 3M 背胶"; s3.material = StiffenerMaterial::PSA3M;
        s3.side = BoardSide::Bottom; s3.thickness_mm = 0.10;
        mkRect(0.18, 0.34, 0.10, 0.90, s3.x0_mm, s3.y0_mm, s3.x1_mm, s3.y1_mm);
        cfg.stiffeners.push_back(s3);

        cfg.bend_lines.push_back({ "B1", "中段折弯 B1", axisStart + axisSpan * 0.50, 150.0, 2.2, true, false });
        cfg.bend_lines.push_back({ "B2", "端头微折 B2", axisStart + axisSpan * 0.72, -65.0, 2.5, true, false });
        return cfg;
    }

    if (aPresetId == "z_fold_dual" || aPresetId == "zfold")
    {
        cfg.board_mode            = FlexBoardMode::RigidFlex;
        cfg.curve_profile         = BendCurveProfile::SCurve;
        cfg.arc_total_angle_deg   = 85.0;
        cfg.s_curve_amplitude_deg = 70.0;
        cfg.arc_softness          = 0.70;

        auto pushReg = [&](const char* id, const char* nm, RegionKind k, double u0, double u1, double t, const char* col)
        {
            BoardRegionSpec r;
            r.id = id; r.name = nm; r.kind = k; r.thickness_mm = t; r.coverlay_color_hex = col;
            r.copper_layers = (k == RegionKind::Rigid) ? 4 : 2;
            mkRect(u0, u1, 0.0, 1.0, r.x0_mm, r.y0_mm, r.x1_mm, r.y1_mm);
            cfg.regions.push_back(r);
        };
        const double rThick = std::clamp(aBoardThickMm, 0.6, 2.4);
        pushReg("R1", "主板刚性区", RegionKind::Rigid, 0.00, 0.28, rThick, "#1E293B");
        pushReg("F1", "柔性桥 1 (2L PI)", RegionKind::Flex, 0.28, 0.48, 0.14, "#CC8A1B");
        pushReg("R2", "中间转接刚性板", RegionKind::Rigid, 0.48, 0.64, std::min(1.0, rThick), "#1E293B");
        pushReg("F2", "柔性桥 2 (2L PI)", RegionKind::Flex, 0.64, 0.82, 0.14, "#CC8A1B");
        pushReg("R3", "端板刚性区", RegionKind::Rigid, 0.82, 1.00, std::min(0.8, rThick), "#1E293B");

        StiffenerSpec s1;
        s1.id = "S1"; s1.name = "端板 FR4 加强补强"; s1.material = StiffenerMaterial::FR4;
        s1.side = BoardSide::Bottom; s1.thickness_mm = 0.40;
        mkRect(0.85, 0.97, 0.12, 0.88, s1.x0_mm, s1.y0_mm, s1.x1_mm, s1.y1_mm);
        cfg.stiffeners.push_back(s1);

        cfg.bend_lines.push_back({ "B1", "向上折弯 B1", axisStart + axisSpan * 0.38, 90.0, 2.5, true, false });
        cfg.bend_lines.push_back({ "B2", "向下折弯 B2", axisStart + axisSpan * 0.73, -90.0, 2.5, true, false });
        return cfg;
    }

    // Default: "rigid_flex_4r2f" (Classic Rigid + Flex Bridge + Rigid)
    cfg.board_mode          = FlexBoardMode::RigidFlex;
    cfg.curve_profile       = BendCurveProfile::SmoothArc;
    cfg.arc_total_angle_deg = 120.0;
    cfg.arc_softness        = 0.72;

    const double rThick = std::clamp(aBoardThickMm, 0.8, 2.4);
    auto pushReg = [&](const char* id, const char* nm, RegionKind k, double u0, double u1, double t, const char* col)
    {
        BoardRegionSpec r;
        r.id = id; r.name = nm; r.kind = k; r.thickness_mm = t; r.coverlay_color_hex = col;
        r.copper_layers = (k == RegionKind::Rigid) ? 4 : 2;
        mkRect(u0, u1, 0.0, 1.0, r.x0_mm, r.y0_mm, r.x1_mm, r.y1_mm);
        cfg.regions.push_back(r);
    };
    pushReg("R1", "主控刚性板 (4L FR4)", RegionKind::Rigid, 0.00, 0.34, rThick, "#1E6B43");
    pushReg("F1", "中间柔性连接桥 (2L PI)", RegionKind::Flex, 0.34, 0.70, 0.14, "#C98518");
    pushReg("R2", "副板刚性区 (2L FR4)", RegionKind::Rigid, 0.70, 1.00, std::min(1.2, rThick), "#1E6B43");

    StiffenerSpec s1;
    s1.id = "S1"; s1.name = "连接器背面 SUS304 钢片"; s1.material = StiffenerMaterial::SUS304;
    s1.side = BoardSide::Bottom; s1.thickness_mm = 0.20;
    mkRect(0.76, 0.94, 0.15, 0.85, s1.x0_mm, s1.y0_mm, s1.x1_mm, s1.y1_mm);
    cfg.stiffeners.push_back(s1);

    StiffenerSpec s2;
    s2.id = "S2"; s2.name = "装配固定 3M 背胶"; s2.material = StiffenerMaterial::PSA3M;
    s2.side = BoardSide::Bottom; s2.thickness_mm = 0.10;
    mkRect(0.06, 0.24, 0.15, 0.85, s2.x0_mm, s2.y0_mm, s2.x1_mm, s2.y1_mm);
    cfg.stiffeners.push_back(s2);

    cfg.bend_lines.push_back({ "B1", "弯折线 B1", axisStart + axisSpan * 0.44, 90.0, 3.0, true, false });
    cfg.bend_lines.push_back({ "B2", "弯折线 B2", axisStart + axisSpan * 0.60, 90.0, 3.0, true, false });
    return cfg;
}

// ============================================================================
// Smart Auto-Detection from Board Stackup & Mechanical/User Layer Hints
// ============================================================================

FlexAutoDetectResult DetectRigidFlexFromHints(const FlexAutoDetectInput& aInput)
{
    FlexAutoDetectResult res;
    const double x0 = std::min(aInput.board_min_x_mm, aInput.board_max_x_mm);
    const double x1 = std::max(aInput.board_min_x_mm, aInput.board_max_x_mm);
    const double y0 = std::min(aInput.board_min_y_mm, aInput.board_max_y_mm);
    const double y1 = std::max(aInput.board_min_y_mm, aInput.board_max_y_mm);
    const double w  = std::max(10.0, x1 - x0);
    const double h  = std::max(6.0, y1 - y0);

    RigidFlexConfig cfg;
    cfg.bend_axis            = (w >= h) ? BendAxisDirection::AlongX : BendAxisDirection::AlongY;
    cfg.curve_profile        = BendCurveProfile::SmoothArc;
    cfg.arc_total_angle_deg  = 110.0;
    cfg.arc_softness         = 0.70;
    cfg.preview_fold_ratio   = 0.75;
    cfg.auto_play_on_3d_open = true;

    const std::string matLow  = toLowerAscii(aInput.dielectric_material);
    const std::string nameLow = toLowerAscii(aInput.board_name_hint);

    const bool thinBoard = (aInput.board_thickness_mm > 0.02 && aInput.board_thickness_mm <= 0.32);
    const bool piMat     = containsAny(matLow, aInput.dielectric_material,
                                       { "polyimide", "kapton", "fpc", "flex", "pi", "聚酰亚胺", "软板" });
    const bool fpcName   = containsAny(nameLow, aInput.board_name_hint,
                                       { "fpc", "flex", "rigid_flex", "rigid-flex", "软板", "排线", "软硬结合" });

    int flexRegionsFound = 0;
    int rigidRegionsFound = 0;
    int stiffenersFound  = 0;
    int bendsFound       = 0;

    for (const auto& hint : aInput.layer_hints)
    {
        const std::string combinedRaw = hint.layer_name + " " + hint.text_hint;
        const std::string combinedLow = toLowerAscii(combinedRaw);

        // 1. Bend Line Hint
        if (hint.is_line_only &&
            containsAny(combinedLow, combinedRaw, { "bend", "fold", "crease", "弯折", "折弯", "折叠" }))
        {
            ++bendsFound;
            BendLineSpec bl;
            bl.id          = "B" + std::to_string(bendsFound);
            bl.name        = "识别弯折线 " + bl.id;
            bl.axis_pos_mm = (cfg.bend_axis == BendAxisDirection::AlongX)
                                 ? 0.5 * (hint.x0_mm + hint.x1_mm)
                                 : 0.5 * (hint.y0_mm + hint.y1_mm);
            bl.angle_deg   = 90.0;
            bl.radius_mm   = 2.5;
            cfg.bend_lines.push_back(bl);
            continue;
        }

        // 2. Stiffener / Adhesive / EMI Hint
        const bool isSteel = containsAny(combinedLow, combinedRaw, { "steel", "sus", "stainless", "钢片", "不锈钢" });
        const bool isAl    = containsAny(combinedLow, combinedRaw, { "aluminum", "aluminium", "铝片", "铝补强" });
        const bool isPsa   = containsAny(combinedLow, combinedRaw, { "3m", "psa", "adhesive", "tape", "背胶", "双面胶", "导电胶" });
        const bool isEmi   = containsAny(combinedLow, combinedRaw, { "emi", "shield", "屏蔽膜" });
        const bool isFr4St = containsAny(combinedLow, combinedRaw, { "fr4", "fr-4" }) &&
                             containsAny(combinedLow, combinedRaw, { "stiff", "补强", "加强" });
        const bool isPiSt  = containsAny(combinedLow, combinedRaw, { "stiff", "stiffener", "补强", "加强板", "pi补强", "pi stiff" });

        if (isSteel || isAl || isPsa || isEmi || isFr4St || isPiSt)
        {
            ++stiffenersFound;
            StiffenerSpec st;
            st.id = "S" + std::to_string(stiffenersFound);
            if (isSteel)
                st.material = StiffenerMaterial::SUS304;
            else if (isAl)
                st.material = StiffenerMaterial::Aluminum;
            else if (isPsa)
                st.material = StiffenerMaterial::PSA3M;
            else if (isEmi)
                st.material = StiffenerMaterial::EmiShield;
            else if (isFr4St)
                st.material = StiffenerMaterial::FR4;
            else
                st.material = StiffenerMaterial::PI;

            const auto style = GetStiffenerVisualStyle(st.material);
            st.name          = std::string(style.label_zh) + " " + st.id;
            st.thickness_mm  = parseThicknessHintMm(combinedRaw, style.default_thickness_mm);
            st.side          = containsAny(combinedLow, combinedRaw, { "top", "front", "顶面", "正面" })
                                   ? BoardSide::Top
                                   : BoardSide::Bottom;
            st.x0_mm         = std::min(hint.x0_mm, hint.x1_mm);
            st.y0_mm         = std::min(hint.y0_mm, hint.y1_mm);
            st.x1_mm         = std::max(hint.x0_mm, hint.x1_mm);
            st.y1_mm         = std::max(hint.y0_mm, hint.y1_mm);
            cfg.stiffeners.push_back(st);
            continue;
        }

        // 3. Explicit Flex / Rigid Board Region Hint
        if (containsAny(combinedLow, combinedRaw, { "flex", "fpc", "coverlay", "软区", "柔性", "软板区" }))
        {
            ++flexRegionsFound;
            BoardRegionSpec reg;
            reg.id                 = "F" + std::to_string(flexRegionsFound);
            reg.name               = "识别柔性区 " + reg.id;
            reg.kind               = RegionKind::Flex;
            reg.x0_mm              = std::min(hint.x0_mm, hint.x1_mm);
            reg.y0_mm              = std::min(hint.y0_mm, hint.y1_mm);
            reg.x1_mm              = std::max(hint.x0_mm, hint.x1_mm);
            reg.y1_mm              = std::max(hint.y0_mm, hint.y1_mm);
            reg.thickness_mm       = parseThicknessHintMm(combinedRaw, thinBoard ? aInput.board_thickness_mm : 0.14);
            reg.copper_layers      = std::min(2, std::max(1, aInput.copper_layers));
            reg.coverlay_color_hex = "#D18E1D";
            cfg.regions.push_back(reg);
            continue;
        }

        if (containsAny(combinedLow, combinedRaw, { "rigid", "刚性", "硬板区" }))
        {
            ++rigidRegionsFound;
            BoardRegionSpec reg;
            reg.id                 = "R" + std::to_string(rigidRegionsFound);
            reg.name               = "识别刚性区 " + reg.id;
            reg.kind               = RegionKind::Rigid;
            reg.x0_mm              = std::min(hint.x0_mm, hint.x1_mm);
            reg.y0_mm              = std::min(hint.y0_mm, hint.y1_mm);
            reg.x1_mm              = std::max(hint.x0_mm, hint.x1_mm);
            reg.y1_mm              = std::max(hint.y0_mm, hint.y1_mm);
            reg.thickness_mm       = parseThicknessHintMm(combinedRaw, std::max(0.8, aInput.board_thickness_mm));
            reg.copper_layers      = std::max(2, aInput.copper_layers);
            reg.coverlay_color_hex = "#1E6B43";
            cfg.regions.push_back(reg);
        }
    }

    const bool anySignal = thinBoard || piMat || fpcName || flexRegionsFound > 0 || stiffenersFound > 0 || bendsFound > 0;
    if (!anySignal)
    {
        res.detected_flex = false;
        res.summary_zh    = "未在板厚、基材或用户机械层中发现软板/补强特征；可手动切换为 FPC 或软硬结合板并套用模板。";
        res.config        = cfg;
        return res;
    }

    cfg.enabled = true;
    if (rigidRegionsFound > 0 || (flexRegionsFound > 0 && !thinBoard))
    {
        cfg.board_mode = FlexBoardMode::RigidFlex;
    }
    else
    {
        cfg.board_mode = FlexBoardMode::PureFpc;
        if (cfg.regions.empty())
        {
            BoardRegionSpec f1;
            f1.id                 = "F1";
            f1.name               = "整板柔性区 (PI)";
            f1.kind               = RegionKind::Flex;
            f1.x0_mm              = x0; f1.y0_mm = y0; f1.x1_mm = x1; f1.y1_mm = y1;
            f1.thickness_mm       = thinBoard ? aInput.board_thickness_mm : 0.13;
            f1.copper_layers      = std::min(2, std::max(1, aInput.copper_layers));
            f1.coverlay_color_hex = "#D18E1D";
            cfg.regions.push_back(f1);
        }
    }

    if (bendsFound > 0)
        cfg.curve_profile = BendCurveProfile::FoldLine;

    std::ostringstream oss;
    oss << "已识别为「" << GetFlexBoardModeLabelZh(cfg.board_mode) << "」："
        << cfg.regions.size() << " 个分区、"
        << cfg.stiffeners.size() << " 处补强/背胶、"
        << cfg.bend_lines.size() << " 条弯折线。";
    res.detected_flex = true;
    res.summary_zh    = oss.str();
    res.config        = std::move(cfg);
    return res;
}

// ============================================================================
// Rigid-Flex DRC Evaluation
// ============================================================================

std::vector<FlexDrcIssue> EvaluateRigidFlexDrc(const RigidFlexConfig&                  aCfg,
                                               double                                  aFoldRatio,
                                               double                                  aBoardMinXmm,
                                               double                                  aBoardMinYmm,
                                               double                                  aBoardMaxXmm,
                                               double                                  aBoardMaxYmm,
                                               const std::vector<FlexBoardObstacleMm>& aObstacles,
                                               std::size_t                             aMaxObstacleIssues)
{
    std::vector<FlexDrcIssue> out;
    if (!aCfg.enabled || aCfg.board_mode == FlexBoardMode::RigidOnly)
    {
        out.push_back({ FlexDrcSeverity::Pass, "RIGID_MODE", "当前为标准刚性板模式，无需软板弯折规则校验。" });
        return out;
    }

    RigidFlexBendSolver solver;
    solver.Build(aCfg, aFoldRatio, aBoardMinXmm, aBoardMinYmm, aBoardMaxXmm, aBoardMaxYmm);

    // Determine effective flex thickness
    double flexThickMm = 0.13;
    for (const auto& r : aCfg.regions)
    {
        if (r.kind == RegionKind::Flex)
        {
            flexThickMm = std::clamp(r.thickness_mm, 0.05, 1.0);
            break;
        }
    }

    // 1. Minimum Bend Radius Check (IPC-2223: static >= 6T~10T, dynamic >= 20T)
    const double factor  = aCfg.is_dynamic_application ? 20.0 : 6.0;
    const double minSafe = flexThickMm * factor;
    if (solver.HasNonZeroBend())
    {
        const double actualR = solver.MinCurvatureRadiusMm();
        if (actualR < minSafe)
        {
            double focusX = 0.5 * (aBoardMinXmm + aBoardMaxXmm);
            double focusY = 0.5 * (aBoardMinYmm + aBoardMaxYmm);
            if (!aCfg.bend_lines.empty())
            {
                if (aCfg.bend_axis == BendAxisDirection::AlongX)
                    focusX = aCfg.bend_lines.front().axis_pos_mm;
                else
                    focusY = aCfg.bend_lines.front().axis_pos_mm;
            }
            out.push_back({
                FlexDrcSeverity::Error,
                "MIN_BEND_RADIUS",
                "当前最小曲率半径 Rmin=" + formatDouble2(actualR) + " mm 小于安全下限 " +
                    formatDouble2(minSafe) + " mm（" + std::to_string(static_cast<int>(factor)) +
                    "×柔区厚 " + formatDouble2(flexThickMm) + " mm），铜箔存在断裂风险。",
                {},
                focusX,
                focusY,
                true
            });
        }
        else
        {
            out.push_back({
                FlexDrcSeverity::Pass,
                "MIN_BEND_RADIUS_OK",
                "最小曲率半径 Rmin=" + formatDouble2(actualR) + " mm ≥ " + formatDouble2(minSafe) +
                    " mm（满足" + (aCfg.is_dynamic_application ? "动态" : "静态") + "弯折安全规范）。"
            });
        }
    }
    else
    {
        out.push_back({ FlexDrcSeverity::Pass, "FLAT_STATE", "当前处于 0% 展平态；可拖动折叠进度或调大弯折角进行曲率核验。" });
    }

    // Build active bend zone rectangles in board XY coordinates
    struct BendZoneRect { double x0, y0, x1, y1; std::string label; };
    std::vector<BendZoneRect> bendZones;
    const bool alongX = (aCfg.bend_axis == BendAxisDirection::AlongX);
    const double bx0 = std::min(aBoardMinXmm, aBoardMaxXmm);
    const double bx1 = std::max(aBoardMinXmm, aBoardMaxXmm);
    const double by0 = std::min(aBoardMinYmm, aBoardMaxYmm);
    const double by1 = std::max(aBoardMinYmm, aBoardMaxYmm);

    if (aCfg.curve_profile == BendCurveProfile::FoldLine)
    {
        for (const auto& bl : aCfg.bend_lines)
        {
            if (!bl.enabled || std::abs(bl.angle_deg) < 1.0)
                continue;
            const double arcL = std::max(0.5, bl.radius_mm) * std::abs(bl.angle_deg) * kDeg2Rad;
            const double s0   = bl.axis_pos_mm - arcL * 0.5;
            const double s1   = bl.axis_pos_mm + arcL * 0.5;
            if (alongX)
                bendZones.push_back({ s0, by0, s1, by1, bl.name });
            else
                bendZones.push_back({ bx0, s0, bx1, s1, bl.name });
        }
    }
    else
    {
        for (size_t i = 0; i < solver.ActiveFlexSpans().size(); ++i)
        {
            const auto& sp = solver.ActiveFlexSpans()[i];
            if (alongX)
                bendZones.push_back({ sp.s0_mm, by0, sp.s1_mm, by1, "柔弧区 " + std::to_string(i + 1) });
            else
                bendZones.push_back({ bx0, sp.s0_mm, bx1, sp.s1_mm, "柔弧区 " + std::to_string(i + 1) });
        }
    }

    // 2. Stiffener vs Bend Zone Clearance Check (skip PSA/EMI which are flexible)
    for (const auto& st : aCfg.stiffeners)
    {
        if (!st.enabled || st.material == StiffenerMaterial::PSA3M || st.material == StiffenerMaterial::EmiShield)
            continue;
        for (const auto& bz : bendZones)
        {
            if (rectsOverlap(st.x0_mm, st.y0_mm, st.x1_mm, st.y1_mm, bz.x0, bz.y0, bz.x1, bz.y1, 0.0))
            {
                const double cx = 0.5 * (std::max(st.x0_mm, bz.x0) + std::min(st.x1_mm, bz.x1));
                const double cy = 0.5 * (std::max(st.y0_mm, bz.y0) + std::min(st.y1_mm, bz.y1));
                out.push_back({
                    FlexDrcSeverity::Warning,
                    "STIFFENER_IN_BEND",
                    "补强「" + st.name + "」与「" + bz.label + "」存在重叠，建议保持 ≥ 1.0 mm 过渡避让防止撕裂。",
                    {},
                    cx,
                    cy,
                    true
                });
            }
        }
    }

    // 3. Footprint / Via Obstacles in Bend Zone
    const std::size_t maxObsOut    = (aMaxObstacleIssues == 0) ? static_cast<std::size_t>(-1) : aMaxObstacleIssues;
    std::size_t       obstacleHits = 0;
    for (const auto& obs : aObstacles)
    {
        for (const auto& bz : bendZones)
        {
            if (rectsOverlap(obs.x0_mm, obs.y0_mm, obs.x1_mm, obs.y1_mm, bz.x0, bz.y0, bz.x1, bz.y1, 0.0))
            {
                ++obstacleHits;
                if (obstacleHits <= maxObsOut)
                {
                    out.push_back({
                        FlexDrcSeverity::Error,
                        "ITEM_IN_BEND_ZONE",
                        "器件/过孔「" + obs.label + "」落入「" + bz.label + "」内部，弯折易导致焊点开裂或孔壁断裂。",
                        obs.item_uuid,
                        0.5 * (obs.x0_mm + obs.x1_mm),
                        0.5 * (obs.y0_mm + obs.y1_mm),
                        true
                    });
                }
                break;
            }
        }
    }
    if (obstacleHits > maxObsOut)
    {
        out.push_back({
            FlexDrcSeverity::Error,
            "ITEM_IN_BEND_ZONE_MORE",
            "另有 " + std::to_string(obstacleHits - maxObsOut) + " 个器件或过孔落入弯折区域内。"
        });
    }

    // 4. ZIF PI Stiffener Combined Thickness Advisory
    for (const auto& st : aCfg.stiffeners)
    {
        if (!st.enabled || st.material != StiffenerMaterial::PI)
            continue;
        const double totalMm = flexThickMm + st.thickness_mm;
        const bool   nearZif = (totalMm >= 0.27 && totalMm <= 0.33);
        out.push_back({
            nearZif ? FlexDrcSeverity::Pass : FlexDrcSeverity::Warning,
            "ZIF_STACK_THICKNESS",
            "「" + st.name + "」叠合总厚 = 柔区 " + formatDouble2(flexThickMm) + " + 补强 " +
                formatDouble2(st.thickness_mm) + " = " + formatDouble2(totalMm) + " mm" +
                (nearZif ? "（匹配标准 0.30±0.03 mm ZIF 插接厚）。" : "（若用于标准 0.30 mm ZIF 连接器建议调整补强厚）。")
        });
    }

    return out;
}

// ============================================================================
// JSON Persistence (<board>.lixteen_flex.json)
// ============================================================================

std::filesystem::path RigidFlexConfigPathForBoard(const std::filesystem::path& aBoardPath)
{
    if (aBoardPath.empty())
        return {};
    std::filesystem::path p = aBoardPath;
    p += ".lixteen_flex.json";
    return p;
}

std::string SerializeRigidFlexConfigJson(const RigidFlexConfig& aCfg)
{
    nlohmann::json j;
    j["schema_version"]         = 1;
    j["enabled"]                = aCfg.enabled;
    j["board_mode"]             = static_cast<int>(aCfg.board_mode);
    j["curve_profile"]          = static_cast<int>(aCfg.curve_profile);
    j["bend_axis"]              = static_cast<int>(aCfg.bend_axis);
    j["arc_total_angle_deg"]    = aCfg.arc_total_angle_deg;
    j["arc_softness"]           = aCfg.arc_softness;
    j["s_curve_amplitude_deg"]  = aCfg.s_curve_amplitude_deg;
    j["u_loop_sign"]            = aCfg.u_loop_sign;
    j["is_dynamic_application"] = aCfg.is_dynamic_application;
    j["preview_fold_ratio"]     = aCfg.preview_fold_ratio;
    j["bend_subdivisions"]      = aCfg.bend_subdivisions;
    j["auto_play_on_3d_open"]   = aCfg.auto_play_on_3d_open;
    j["show_stiffeners_3d"]     = aCfg.show_stiffeners_3d;
    j["show_psa_3d"]            = aCfg.show_psa_3d;
    j["show_bend_overlay"]      = aCfg.show_bend_overlay;

    j["regions"] = nlohmann::json::array();
    for (const auto& r : aCfg.regions)
    {
        j["regions"].push_back({
            { "id", r.id },
            { "name", r.name },
            { "kind", static_cast<int>(r.kind) },
            { "x0_mm", r.x0_mm },
            { "y0_mm", r.y0_mm },
            { "x1_mm", r.x1_mm },
            { "y1_mm", r.y1_mm },
            { "thickness_mm", r.thickness_mm },
            { "copper_layers", r.copper_layers },
            { "coverlay_color_hex", r.coverlay_color_hex }
        });
    }

    j["stiffeners"] = nlohmann::json::array();
    for (const auto& s : aCfg.stiffeners)
    {
        j["stiffeners"].push_back({
            { "id", s.id },
            { "name", s.name },
            { "material", static_cast<int>(s.material) },
            { "side", static_cast<int>(s.side) },
            { "x0_mm", s.x0_mm },
            { "y0_mm", s.y0_mm },
            { "x1_mm", s.x1_mm },
            { "y1_mm", s.y1_mm },
            { "thickness_mm", s.thickness_mm },
            { "enabled", s.enabled }
        });
    }

    j["bend_lines"] = nlohmann::json::array();
    for (const auto& b : aCfg.bend_lines)
    {
        j["bend_lines"].push_back({
            { "id", b.id },
            { "name", b.name },
            { "axis_pos_mm", b.axis_pos_mm },
            { "angle_deg", b.angle_deg },
            { "radius_mm", b.radius_mm },
            { "enabled", b.enabled },
            { "is_dynamic", b.is_dynamic }
        });
    }

    return j.dump(2);
}

bool DeserializeRigidFlexConfigJson(std::string_view aJson, RigidFlexConfig& aOutCfg)
{
    try
    {
        const auto j = nlohmann::json::parse(aJson.begin(), aJson.end());
        if (!j.is_object())
            return false;

        RigidFlexConfig cfg;
        cfg.enabled                = j.value("enabled", false);
        cfg.board_mode             = static_cast<FlexBoardMode>(std::clamp(j.value("board_mode", 0), 0, 2));
        cfg.curve_profile          = static_cast<BendCurveProfile>(std::clamp(j.value("curve_profile", 0), 0, 3));
        cfg.bend_axis              = static_cast<BendAxisDirection>(std::clamp(j.value("bend_axis", 0), 0, 1));
        cfg.arc_total_angle_deg    = std::clamp(j.value("arc_total_angle_deg", 120.0), -180.0, 180.0);
        cfg.arc_softness           = std::clamp(j.value("arc_softness", 0.72), 0.0, 1.0);
        cfg.s_curve_amplitude_deg  = std::clamp(j.value("s_curve_amplitude_deg", 75.0), -110.0, 110.0);
        cfg.u_loop_sign            = (j.value("u_loop_sign", 1) >= 0) ? 1 : -1;
        cfg.is_dynamic_application = j.value("is_dynamic_application", false);
        cfg.preview_fold_ratio     = std::clamp(j.value("preview_fold_ratio", 0.75), 0.0, 1.0);
        cfg.bend_subdivisions      = std::clamp(j.value("bend_subdivisions", 24), 8, 64);
        cfg.auto_play_on_3d_open   = j.value("auto_play_on_3d_open", true);
        cfg.show_stiffeners_3d     = j.value("show_stiffeners_3d", true);
        cfg.show_psa_3d            = j.value("show_psa_3d", true);
        cfg.show_bend_overlay      = j.value("show_bend_overlay", true);

        if (j.contains("regions") && j["regions"].is_array())
        {
            for (const auto& jr : j["regions"])
            {
                if (!jr.is_object()) continue;
                BoardRegionSpec r;
                r.id                 = jr.value("id", "R1");
                r.name               = jr.value("name", "板区");
                r.kind               = static_cast<RegionKind>(std::clamp(jr.value("kind", 0), 0, 1));
                r.x0_mm              = jr.value("x0_mm", 0.0);
                r.y0_mm              = jr.value("y0_mm", 0.0);
                r.x1_mm              = jr.value("x1_mm", 40.0);
                r.y1_mm              = jr.value("y1_mm", 20.0);
                r.thickness_mm       = std::clamp(jr.value("thickness_mm", 1.6), 0.04, 6.0);
                r.copper_layers      = std::clamp(jr.value("copper_layers", 2), 1, 32);
                r.coverlay_color_hex = jr.value("coverlay_color_hex", "#1E6B43");
                cfg.regions.push_back(std::move(r));
            }
        }

        if (j.contains("stiffeners") && j["stiffeners"].is_array())
        {
            for (const auto& js : j["stiffeners"])
            {
                if (!js.is_object()) continue;
                StiffenerSpec s;
                s.id           = js.value("id", "S1");
                s.name         = js.value("name", "补强");
                s.material     = static_cast<StiffenerMaterial>(std::clamp(js.value("material", 0), 0, 5));
                s.side         = static_cast<BoardSide>(std::clamp(js.value("side", 1), 0, 1));
                s.x0_mm        = js.value("x0_mm", 0.0);
                s.y0_mm        = js.value("y0_mm", 0.0);
                s.x1_mm        = js.value("x1_mm", 10.0);
                s.y1_mm        = js.value("y1_mm", 10.0);
                s.thickness_mm = std::clamp(js.value("thickness_mm", 0.18), 0.01, 4.0);
                s.enabled      = js.value("enabled", true);
                cfg.stiffeners.push_back(std::move(s));
            }
        }

        if (j.contains("bend_lines") && j["bend_lines"].is_array())
        {
            for (const auto& jb : j["bend_lines"])
            {
                if (!jb.is_object()) continue;
                BendLineSpec b;
                b.id          = jb.value("id", "B1");
                b.name        = jb.value("name", "弯折线");
                b.axis_pos_mm = jb.value("axis_pos_mm", 0.0);
                b.angle_deg   = std::clamp(jb.value("angle_deg", 90.0), -180.0, 180.0);
                b.radius_mm   = std::clamp(jb.value("radius_mm", 2.5), 0.25, 50.0);
                b.enabled     = jb.value("enabled", true);
                b.is_dynamic  = jb.value("is_dynamic", false);
                cfg.bend_lines.push_back(std::move(b));
            }
        }

        aOutCfg = std::move(cfg);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool LoadRigidFlexConfig(const std::filesystem::path& aBoardPath, RigidFlexConfig& aOutCfg)
{
    const auto cfgPath = RigidFlexConfigPathForBoard(aBoardPath);
    if (cfgPath.empty())
        return false;
    std::error_code ec;
    if (!std::filesystem::exists(cfgPath, ec))
        return false;
    std::ifstream ifs(cfgPath, std::ios::binary);
    if (!ifs.is_open())
        return false;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return DeserializeRigidFlexConfigJson(oss.str(), aOutCfg);
}

bool SaveRigidFlexConfig(const std::filesystem::path& aBoardPath, const RigidFlexConfig& aCfg)
{
    const auto cfgPath = RigidFlexConfigPathForBoard(aBoardPath);
    if (cfgPath.empty())
        return false;
    std::ofstream ofs(cfgPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
        return false;
    const std::string data = SerializeRigidFlexConfigJson(aCfg);
    ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
    return ofs.good();
}

namespace
{

std::string trimAsciiWhitespace(std::string_view aStr)
{
    size_t b = 0;
    size_t e = aStr.size();
    while (b < e && std::isspace(static_cast<unsigned char>(aStr[b])))
        ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(aStr[e - 1])))
        --e;
    return std::string(aStr.substr(b, e - b));
}

std::string sanitizeRuleIdent(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size());
    for (char c : aText)
    {
        if (c == '"' || c == '\\' || c == '\r' || c == '\n')
            out.push_back('_');
        else
            out.push_back(c);
    }
    return out;
}

std::string escapeSingleQuotes(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size());
    for (char c : aText)
    {
        if (c == '\'' || c == '\\')
            out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

std::string canonicalKiCadCopperLayerName(int aCopperIndex, int aTotalCopperLayers)
{
    if (aCopperIndex <= 0)
        return "F.Cu";
    if (aTotalCopperLayers >= 2 && aCopperIndex >= aTotalCopperLayers - 1)
        return "B.Cu";
    return "In" + std::to_string(aCopperIndex) + ".Cu";
}

} // namespace

bool IsWildcardOrRegexNetPattern(std::string_view             aPattern,
                                 const std::set<std::string>* aKnownExactNets)
{
    const std::string pat = trimAsciiWhitespace(aPattern);
    if (pat.empty())
        return false;

    if (aKnownExactNets && aKnownExactNets->count(pat) > 0)
        return false;

    const std::string low = toLowerAscii(pat);
    if (low.rfind("regex:", 0) == 0 || low.rfind("re:", 0) == 0)
        return true;

    if (pat.size() >= 3 && pat.front() == '/' && pat.back() == '/')
        return true;

    for (size_t i = 0; i < pat.size(); ++i)
    {
        const char c = pat[i];
        if (c == '*' || c == '?' || c == '^' || c == '$' || c == '|' || c == '\\')
            return true;
        if (c == '[' && pat.find(']', i + 1) != std::string::npos)
            return true;
        if (c == '{' && pat.find('}', i + 1) != std::string::npos)
            return true;
        if (c == '.' && i + 1 < pat.size() && (pat[i + 1] == '*' || pat[i + 1] == '+' || pat[i + 1] == '?'))
            return true;
    }

    return false;
}

std::vector<std::pair<std::string, std::string>> OrderExactBeforeWildcardNetAssignments(
    const std::vector<std::pair<std::string, std::string>>& aAssignments,
    const std::set<std::string>*                            aKnownExactNets)
{
    std::vector<std::pair<std::string, std::string>> ordered;
    ordered.reserve(aAssignments.size());
    for (const auto& kv : aAssignments)
    {
        const std::string pat = trimAsciiWhitespace(kv.first);
        const std::string nc  = trimAsciiWhitespace(kv.second);
        if (!pat.empty() && !nc.empty())
            ordered.emplace_back(pat, nc);
    }

    std::stable_partition(ordered.begin(), ordered.end(),
                          [aKnownExactNets](const std::pair<std::string, std::string>& item)
                          {
                              return !IsWildcardOrRegexNetPattern(item.first, aKnownExactNets);
                          });
    return ordered;
}

std::string BuildPerLayerImpedanceDruBlock(const StackupSnapshot&        aStackup,
                                           const ProjectImpedanceConfig& aConfig)
{
    StackupSnapshot snap = aStackup;
    if (snap.copper_layers.size() < 2)
        snap.NormalizeDefaultIfEmpty(std::max(2, snap.copper_layer_count));

    const int cuCount = static_cast<int>(snap.copper_layers.size());
    if (cuCount < 2)
        return {};

    std::ostringstream oss;
    int                emittedRules = 0;

    oss << kImpedanceLayerBeginMarker << "\n";
    oss << "# Auto-generated per-layer controlled impedance rules (outer microstrip vs inner stripline)\n";

    for (const auto& rule : aConfig.rules)
    {
        if (!rule.enabled || rule.scope_kind != "netclass")
            continue;
        const std::string ncName = trimAsciiWhitespace(rule.scope_name);
        if (ncName.empty() || rule.target_ohms < 10.0 || rule.target_ohms > 250.0)
            continue;

        const std::string condExpr = "A.hasNetclass('" + escapeSingleQuotes(ncName) + "')";
        const std::string safeNc   = sanitizeRuleIdent(ncName);

        for (int cuIdx = 0; cuIdx < cuCount; ++cuIdx)
        {
            const bool isInner = (cuIdx > 0 && cuIdx < cuCount - 1);
            ImpedanceSynthesisRequest req;
            req.copper_layer_index = cuIdx;
            req.is_differential    = rule.is_differential;
            req.target_ohms        = rule.target_ohms;
            req.preferred_gap_mm   = (rule.preferred_gap_mm > 0.04)
                                         ? rule.preferred_gap_mm
                                         : (rule.is_differential ? 0.15 : 0.20);
            // Inner copper layers always resolve to inner stripline geometry even if outer UI showed microstrip
            if (isInner)
            {
                req.model = ImpedanceModelKind::AutoByLayer;
            }
            else if (rule.model == ImpedanceModelKind::InnerStripline
                     || rule.model == ImpedanceModelKind::InnerDiffStripline)
            {
                req.model = ImpedanceModelKind::AutoByLayer;
            }
            else
            {
                req.model = rule.model;
            }

            const ImpedanceSynthesisResult syn = SynthesizeImpedanceGeometry(snap, req);
            if (syn.width_mm <= 0.02)
                continue;

            const std::string canonLayer = canonicalKiCadCopperLayerName(cuIdx, cuCount);

            StudioRuleEntry wRule;
            wRule.name            = "LX_Imp_" + safeNc + "_" + canonLayer + (rule.is_differential ? "_W" : "");
            wRule.layer           = canonLayer;
            wRule.condition       = condExpr;
            wRule.constraint_kind = StudioConstraintKind::TrackWidth;
            wRule.has_opt         = true;
            wRule.opt_val         = syn.width_mm;
            oss << BuildRuleSExpr(wRule) << "\n";
            ++emittedRules;

            if (rule.is_differential && syn.gap_mm > 0.02)
            {
                StudioRuleEntry gRule;
                gRule.name            = "LX_Imp_" + safeNc + "_" + canonLayer + "_G";
                gRule.layer           = canonLayer;
                gRule.condition       = condExpr;
                gRule.constraint_kind = StudioConstraintKind::DiffPairGap;
                gRule.has_opt         = true;
                gRule.opt_val         = syn.gap_mm;
                oss << BuildRuleSExpr(gRule) << "\n";
                ++emittedRules;
            }
        }
    }

    oss << kImpedanceLayerEndMarker;
    if (emittedRules == 0)
        return {};
    return oss.str();
}

bool CompareReferenceDesignatorNatural(std::string_view aLhs, std::string_view aRhs) noexcept
{
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < aLhs.size() && j < aRhs.size())
    {
        const unsigned char ca = static_cast<unsigned char>(aLhs[i]);
        const unsigned char cb = static_cast<unsigned char>(aRhs[j]);
        const bool          da = (ca >= '0' && ca <= '9');
        const bool          db = (cb >= '0' && cb <= '9');

        if (da && db)
        {
            std::size_t za = i;
            while (za < aLhs.size() && aLhs[za] == '0')
                ++za;
            std::size_t ea = za;
            while (ea < aLhs.size() && aLhs[ea] >= '0' && aLhs[ea] <= '9')
                ++ea;

            std::size_t zb = j;
            while (zb < aRhs.size() && aRhs[zb] == '0')
                ++zb;
            std::size_t eb = zb;
            while (eb < aRhs.size() && aRhs[eb] >= '0' && aRhs[eb] <= '9')
                ++eb;

            const std::size_t lenA = ea - za;
            const std::size_t lenB = eb - zb;
            if (lenA != lenB)
                return lenA < lenB;

            for (std::size_t k = 0; k < lenA; ++k)
            {
                if (aLhs[za + k] != aRhs[zb + k])
                    return aLhs[za + k] < aRhs[zb + k];
            }

            // Tie-break leading zeros (fewer leading zeros first, e.g. R1 before R01)
            const std::size_t fullLenA = ea - i;
            const std::size_t fullLenB = eb - j;
            if (fullLenA != fullLenB)
                return fullLenA < fullLenB;

            i = ea;
            j = eb;
            continue;
        }

        const unsigned char ua = (ca >= 'a' && ca <= 'z') ? static_cast<unsigned char>(ca - 'a' + 'A') : ca;
        const unsigned char ub = (cb >= 'a' && cb <= 'z') ? static_cast<unsigned char>(cb - 'a' + 'A') : cb;
        if (ua != ub)
            return ua < ub;

        ++i;
        ++j;
    }

    if (aLhs.size() != aRhs.size())
        return aLhs.size() < aRhs.size();
    return aLhs < aRhs;
}

std::string FormatRigidFlexMainDrcCode(std::string_view aIssueCode)
{
    std::string lower;
    lower.reserve(aIssueCode.size());
    for (char ch : aIssueCode)
    {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc >= 'A' && uc <= 'Z')
            lower.push_back(static_cast<char>(uc - 'A' + 'a'));
        else if ((uc >= 'a' && uc <= 'z') || (uc >= '0' && uc <= '9'))
            lower.push_back(ch);
        else
            lower.push_back('_');
    }
    if (lower.empty())
        lower = "violation";
    return "rigid_flex_" + lower;
}

std::string FormatRigidFlexMainDrcTitleZh(std::string_view aIssueCode)
{
    if (aIssueCode == "ITEM_IN_BEND_ZONE" || aIssueCode == "ITEM_IN_BEND_ZONE_MORE")
        return "动态折弯区内存在器件或过孔 (Rigid-Flex)";
    if (aIssueCode == "MIN_BEND_RADIUS")
        return "刚挠折弯半径小于 IPC-2223 下限 (Rigid-Flex)";
    if (aIssueCode == "STIFFENER_IN_BEND")
        return "补强板侵入动态折弯区 (Rigid-Flex)";
    if (aIssueCode == "NO_BEND_SPAN")
        return "折弯线未命中有挠性区 (Rigid-Flex)";
    if (aIssueCode == "ZIF_STACK_THICKNESS")
        return "ZIF 金手指补强叠合总厚提示 (Rigid-Flex)";
    return "刚挠结合设计规则检查 (Rigid-Flex)";
}

} // namespace lixteen::pcb
