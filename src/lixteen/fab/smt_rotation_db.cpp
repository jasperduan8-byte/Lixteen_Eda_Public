#include "lixteen/fab/smt_rotation_db.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace lixteen::fab
{
namespace
{

using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

constexpr double kPi = 3.14159265358979323846;

bool StartsWith(std::string_view s, std::string_view prefix) noexcept
{
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

bool ContainsToken(std::string_view s, std::string_view needle) noexcept
{
    return s.find(needle) != std::string_view::npos;
}

void SplitFootprintLibAndStem(std::string_view aRawFp, std::string& aOutLibLow, std::string& aOutStemLow)
{
    const std::string trimmed = TrimAscii(aRawFp);
    const std::size_t colon   = trimmed.rfind(':');
    if (colon != std::string::npos)
    {
        aOutLibLow  = ToLowerAscii(TrimAscii(std::string_view(trimmed).substr(0, colon)));
        aOutStemLow = ToLowerAscii(lixteen::library::StripFootprintDensitySuffix(
            TrimAscii(std::string_view(trimmed).substr(colon + 1))));
    }
    else
    {
        aOutLibLow.clear();
        aOutStemLow = ToLowerAscii(lixteen::library::StripFootprintDensitySuffix(trimmed));
    }
}

bool IsStandard2PinChipCode(std::string_view s) noexcept
{
    static constexpr std::string_view kCodes[] = {
        "01005", "0201", "0402", "0603", "0805", "1206", "1210", "1812", "2010", "2512"
    };
    for (const auto code : kCodes)
    {
        if (s == code)
        {
            return true;
        }
    }
    return false;
}

bool IsNumberedPad(std::string_view aPinNum) noexcept
{
    const std::string t = ToLowerAscii(TrimAscii(aPinNum));
    if (t.empty() || t == "~" || t == "mp" || t == "mech" || t == "npth")
    {
        return false;
    }
    return true;
}

}  // namespace

double NormalizeSmtAngle360(double aAngleDeg) noexcept
{
    if (!std::isfinite(aAngleDeg))
    {
        return 0.0;
    }
    double a = std::fmod(aAngleDeg, 360.0);
    if (a < 0.0)
    {
        a += 360.0;
    }
    if (std::abs(a) < 1e-4 || std::abs(a - 360.0) < 1e-4)
    {
        a = 0.0;
    }
    return a;
}

JlcpcbRotationLookupResult LookupJlcpcbPackageRotationOffset(
    std::string_view aFootprintName,
    std::string_view aLcsc) noexcept
{
    (void)aLcsc;
    std::string libLow;
    std::string stem;
    SplitFootprintLibAndStem(aFootprintName, libLow, stem);
    if (stem.empty())
    {
        return {0.0, false, {}};
    }

    // 1. SMD Aluminum Electrolytic Capacitors:
    //    Lixteen fp_synthesis.cpp & KiCad CP_Elec_* place Pad 1 (+ Anode) on Left (-X) and Pad 2 (- Cathode)
    //    on Right (+X); JLCPCB EIA-481 0-deg places black (-) Cathode bevel on Left -> +180 deg offset.
    if (StartsWith(stem, "cp_elec") || StartsWith(stem, "c_elec") ||
        (ContainsToken(libLow, "capacitor") && ContainsToken(stem, "elec")))
    {
        return {180.0, true, "cp_elec"};
    }

    // 2. SMD Molded Tantalum Capacitors:
    //    Lixteen fp_synthesis.cpp & JLCPCB CASE-A/B/C/D both place Pad 1 (+ Anode bar) on Left (-X) -> 0 deg.
    if (StartsWith(stem, "cp_tant") || StartsWith(stem, "cp_eia") || StartsWith(stem, "tant"))
    {
        return {0.0, true, "cp_tant"};
    }

    // 3. 2-pin non-polarized passives (R / C / L / FB / power inductors / 2-pin crystals):
    if (IsStandard2PinChipCode(stem) ||
        StartsWith(stem, "r_") || StartsWith(stem, "c_") || StartsWith(stem, "l_") ||
        StartsWith(stem, "fb_") || StartsWith(stem, "res_") || StartsWith(stem, "cap_") ||
        StartsWith(stem, "ind_") || StartsWith(stem, "r0") || StartsWith(stem, "c0") ||
        StartsWith(stem, "r1") || StartsWith(stem, "c1"))
    {
        return {0.0, true, "chip_2p"};
    }

    // 4. 2-pin polarized diodes & LEDs (SOD-123/323/523, SMA/SMB/SMC, DO-214*, LED_0402..1206):
    //    Verified against Lixteen fp_synthesis.cpp (Pad 1 = K on Left -X, Pad 2 = A on Right +X)
    //    and KiCad IPC-7351B Diode_SMD / LED_SMD -> matches JLCPCB 0-deg (Cathode on Left -X).
    if (StartsWith(stem, "d_sod") || StartsWith(stem, "sod-") || StartsWith(stem, "sod_") ||
        StartsWith(stem, "sod1") || StartsWith(stem, "sod3") || StartsWith(stem, "sod5") ||
        StartsWith(stem, "sod8") || StartsWith(stem, "d_sma") || StartsWith(stem, "d_smb") ||
        StartsWith(stem, "d_smc") || StartsWith(stem, "sma") || StartsWith(stem, "smb") ||
        StartsWith(stem, "smc") || StartsWith(stem, "do-214") || StartsWith(stem, "do_214") ||
        StartsWith(stem, "led_0") || StartsWith(stem, "led_1") || StartsWith(stem, "led-0") ||
        StartsWith(stem, "led-1"))
    {
        return {0.0, true, "diode_led_2p"};
    }

    // 5. Power Tab SMD packages (SOT-223, SOT-89, TO-252 / DPAK, TO-263 / D2PAK):
    //    - Lixteen native `fp_synthesis.cpp` (LX_FP_Discrete:SOT-223*, TO-252*, TO-263*) places
    //      Pad 1 at Bottom-Left (+Y_kicad) and the large thermal tab at Top (-Y_kicad), which is
    //      ALREADY in JLCPCB 0-deg orientation (0 deg offset).
    //    - Upstream KiCad `Package_TO_SOT_SMD:SOT-223* / TO-252* / TO-263* / SOT-89*` places
    //      Pad 1 at Top-Left and tab on Right -> requires -90 deg (+270 deg) offset.
    if (StartsWith(stem, "sot-89") || StartsWith(stem, "sot89"))
    {
        return {-90.0, true, "sot_power"};
    }
    if (StartsWith(stem, "sot-223") || StartsWith(stem, "sot223") ||
        StartsWith(stem, "to-252") || StartsWith(stem, "to252") || StartsWith(stem, "dpak") ||
        StartsWith(stem, "to-263") || StartsWith(stem, "to263") || StartsWith(stem, "d2pak") ||
        StartsWith(stem, "ddpak"))
    {
        if (libLow == "package_to_sot_smd" || ContainsToken(stem, "tabpin"))
        {
            return {-90.0, true, "sot_power_kicad"};
        }
        return {0.0, true, "sot_power_lx"};
    }

    // 6. Small-Outline Transistors & Gate ICs (SOT-23, SOT-23-5, SOT-23-6, SOT-323, SOT-353, SOT-363, SC-70, SOT-523/563):
    //    Verified against Lixteen fp_synthesis.cpp (SOT-23: Pad 1 (-1.1, -0.95) Top-Left, Pad 2 (-1.1, +0.95)
    //    Bottom-Left, Pad 3 (+1.1, 0) Right; SOT-23-5/6: Pad 1 (-1.2, -0.95) Top-Left down Left column).
    //    JLCPCB 0-deg has Pin 1 at Bottom-Left & single/opposite row at Top -> -90 deg (+270 deg).
    if (StartsWith(stem, "sot-23") || StartsWith(stem, "sot23") ||
        StartsWith(stem, "tsot-23") || StartsWith(stem, "tsot23") ||
        StartsWith(stem, "sot-323") || StartsWith(stem, "sot323") ||
        StartsWith(stem, "sot-353") || StartsWith(stem, "sot353") ||
        StartsWith(stem, "sot-363") || StartsWith(stem, "sot363") ||
        StartsWith(stem, "sot-523") || StartsWith(stem, "sot523") ||
        StartsWith(stem, "sot-563") || StartsWith(stem, "sot563") ||
        StartsWith(stem, "sot-663") || StartsWith(stem, "sot-666") ||
        StartsWith(stem, "sot-723") || StartsWith(stem, "sot-143") ||
        StartsWith(stem, "sc-70") || StartsWith(stem, "sc70") || StartsWith(stem, "sc_70"))
    {
        return {-90.0, true, "sot_small"};
    }

    // 7. Dual-row SMD ICs (SOIC, SOP, SSOP, TSSOP, MSOP, VSSOP, TSOP, ESOP, HSOP, DFN, WSON, USON, VSON, SON):
    //    Verified against Lixteen fp_synthesis.cpp & ipc7351_wizard.cpp: Pin 1 at Top-Left (-X, -Y_kicad),
    //    pins 1..N/2 going down Left column -> JLCPCB 0-deg has Pin 1 Bottom-Left -> -90 deg (+270 deg).
    if (StartsWith(stem, "soic") || StartsWith(stem, "sop") || StartsWith(stem, "ssop") ||
        StartsWith(stem, "tssop") || StartsWith(stem, "msop") || StartsWith(stem, "vssop") ||
        StartsWith(stem, "tsop") || StartsWith(stem, "esop") || StartsWith(stem, "hsop") ||
        StartsWith(stem, "qsop") || StartsWith(stem, "so-") || StartsWith(stem, "so_") ||
        StartsWith(stem, "soj") || StartsWith(stem, "dfn") || StartsWith(stem, "tdfn") ||
        StartsWith(stem, "udfn") || StartsWith(stem, "wdfn") || StartsWith(stem, "wson") ||
        StartsWith(stem, "uson") || StartsWith(stem, "vson") || StartsWith(stem, "hson") ||
        StartsWith(stem, "son-") || StartsWith(stem, "son_") ||
        ContainsToken(libLow, "package_so") || ContainsToken(libLow, "lx_fp_soic") ||
        ContainsToken(stem, "_soic-") || ContainsToken(stem, "_tssop-") ||
        ContainsToken(stem, "_ssop-") || ContainsToken(stem, "_msop-") ||
        ContainsToken(stem, "_dfn-"))
    {
        return {-90.0, true, "dual_row_ic"};
    }

    // 8. Quad SMD ICs (QFP, LQFP, TQFP, PQFP, VQFP, QFN, VQFN, WQFN, UQFN, TQFN, HVQFN, LCC, PLCC, BGA, WLCSP):
    //    Verified against Lixteen fp_synthesis.cpp: Pin 1 / A1 at Top-Left (-edge, -span/2 in KiCad Y-down),
    //    pins advancing CCW down Left edge -> JLCPCB 0-deg has Pin 1 Bottom-Left -> -90 deg (+270 deg).
    if (StartsWith(stem, "qfp") || StartsWith(stem, "lqfp") || StartsWith(stem, "tqfp") ||
        StartsWith(stem, "pqfp") || StartsWith(stem, "vqfp") || StartsWith(stem, "mqfp") ||
        StartsWith(stem, "htqfp") || StartsWith(stem, "hlqfp") ||
        StartsWith(stem, "qfn") || StartsWith(stem, "vqfn") || StartsWith(stem, "wqfn") ||
        StartsWith(stem, "uqfn") || StartsWith(stem, "tqfn") || StartsWith(stem, "hvqfn") ||
        StartsWith(stem, "hwqfn") || StartsWith(stem, "ufqfpn") || StartsWith(stem, "vfqfpn") ||
        StartsWith(stem, "dhvqfn") || StartsWith(stem, "mlf") ||
        StartsWith(stem, "plcc") || StartsWith(stem, "lcc") ||
        StartsWith(stem, "bga") || StartsWith(stem, "tfbga") || StartsWith(stem, "vfbga") ||
        StartsWith(stem, "lfbga") || StartsWith(stem, "ufbga") || StartsWith(stem, "wlcsp") ||
        StartsWith(stem, "dsbga") ||
        ContainsToken(libLow, "package_qfp") || ContainsToken(libLow, "package_dfn_qfn") ||
        ContainsToken(libLow, "lx_fp_qfn_qfp") || ContainsToken(libLow, "lx_fp_bga") ||
        ContainsToken(stem, "_lqfp-") || ContainsToken(stem, "_tqfp-") ||
        ContainsToken(stem, "_qfn-") || ContainsToken(stem, "_vqfn-"))
    {
        return {-90.0, true, "quad_ic"};
    }

    // 9. 4-pin SMD Crystals (Lixteen Crystal_SMD_3225_4Pin & KiCad Crystal_SMD_*):
    //    Pad 1 is at (-1.10, +0.85) in KiCad Y-down = Bottom-Left in CAD Y-up -> matches JLCPCB 0-deg.
    if (StartsWith(stem, "crystal") || StartsWith(stem, "xtal") || StartsWith(stem, "osc"))
    {
        return {0.0, true, "crystal_smd"};
    }

    return {0.0, false, {}};
}

double ComputeJlcpcbCplRotationDeg(
    std::string_view aFootprintName,
    std::string_view aLcsc,
    double           aKicadRotationDeg,
    bool             aIsBottomLayer) noexcept
{
    const double normKicad = NormalizeSmtAngle360(aKicadRotationDeg);
    // In KiCad 10, FOOTPRINT::Flip(..., LEFT_RIGHT) mirrors pad X coordinates and sets m_orient = 180 - orient_top.
    // When viewing the physical B.Cu bottom board face directly (flipped horizontally around the Y axis),
    // a footprint with KiCad orientation theta_kicad sits un-mirrored at (180.0 - theta_kicad) CCW relative to 0-deg library pads.
    const double effectiveBoardFaceDeg = aIsBottomLayer ? (180.0 - normKicad) : normKicad;
    const auto   lookup                = LookupJlcpcbPackageRotationOffset(aFootprintName, aLcsc);
    return NormalizeSmtAngle360(effectiveBoardFaceDeg + lookup.offset_deg);
}

Point2DMm ComputeSmdPadCentroidMm(
    const std::vector<SmdPadGeomMm>& aPads,
    Point2DMm                        aFallbackAnchor) noexcept
{
    if (aPads.empty())
    {
        return aFallbackAnchor;
    }

    auto accumulateBounds = [](const std::vector<SmdPadGeomMm>& pads,
                               bool                             requireSmd,
                               bool                             requireNumbered,
                               Point2DMm&                       outCenter) -> bool
    {
        double minX  = std::numeric_limits<double>::infinity();
        double minY  = std::numeric_limits<double>::infinity();
        double maxX  = -std::numeric_limits<double>::infinity();
        double maxY  = -std::numeric_limits<double>::infinity();
        int    count = 0;

        for (const auto& p : pads)
        {
            if (p.is_npth_mech)
            {
                continue;
            }
            if (requireSmd && !p.is_smd)
            {
                continue;
            }
            if (requireNumbered && !IsNumberedPad(p.pin_number))
            {
                continue;
            }
            if (!std::isfinite(p.center_x_mm) || !std::isfinite(p.center_y_mm))
            {
                continue;
            }

            const double sx  = std::max(0.0, std::isfinite(p.size_x_mm) ? p.size_x_mm : 0.0);
            const double sy  = std::max(0.0, std::isfinite(p.size_y_mm) ? p.size_y_mm : 0.0);
            const double rad = (std::isfinite(p.rotation_deg) ? p.rotation_deg : 0.0) * (kPi / 180.0);
            const double c   = std::abs(std::cos(rad));
            const double s   = std::abs(std::sin(rad));
            const double hx  = 0.5 * (sx * c + sy * s);
            const double hy  = 0.5 * (sx * s + sy * c);

            minX = std::min(minX, p.center_x_mm - hx);
            maxX = std::max(maxX, p.center_x_mm + hx);
            minY = std::min(minY, p.center_y_mm - hy);
            maxY = std::max(maxY, p.center_y_mm + hy);
            ++count;
        }

        if (count <= 0)
        {
            return false;
        }
        outCenter.x = 0.5 * (minX + maxX);
        outCenter.y = 0.5 * (minY + maxY);
        return true;
    };

    Point2DMm center{};
    if (accumulateBounds(aPads, true, true, center))
    {
        return center;
    }
    if (accumulateBounds(aPads, false, true, center))
    {
        return center;
    }
    if (accumulateBounds(aPads, true, false, center))
    {
        return center;
    }
    return aFallbackAnchor;
}

SplitPanelOutlineResult SplitPanelOutlineForMouseBiteTabs(
    const std::vector<PanelOutlineSegmentMm>& aSubBoardSegments,
    const std::vector<PanelMouseBiteBridgeMm>& aBridges,
    double                                     aEdgeAlignTolMm)
{
    SplitPanelOutlineResult result;
    const double            tol    = std::max(1e-3, aEdgeAlignTolMm);
    constexpr double        kMinLen = 1e-3;

    std::vector<PanelOutlineSegmentMm> workSegs;
    workSegs.reserve(aSubBoardSegments.size());
    for (const auto& s : aSubBoardSegments)
    {
        if (std::hypot(s.x2 - s.x1, s.y2 - s.y1) >= kMinLen)
        {
            workSegs.push_back(s);
        }
    }

    if (aBridges.empty())
    {
        result.trimmed_board_segments = std::move(workSegs);
        return result;
    }

    for (const auto& br : aBridges)
    {
        if (br.tab_width_mm <= kMinLen)
        {
            continue;
        }
        const double halfW   = 0.5 * br.tab_width_mm;
        const double halfLen = 0.5 * std::max(0.0, br.bridge_length_mm);

        std::vector<PanelOutlineSegmentMm> nextSegs;
        nextSegs.reserve(workSegs.size() + 4);

        if (br.horizontal_bridge)
        {
            // Bridge spans X gap between Left edge xL and Right edge xR over Y interval [yLow, yHigh]
            const double targetXL = br.center_x_mm - halfLen;
            const double targetXR = br.center_x_mm + halfLen;
            const double yLow     = br.center_y_mm - halfW;
            const double yHigh    = br.center_y_mm + halfW;

            double matchedXL   = targetXL;
            double matchedXR   = targetXR;
            bool   hitLeftEdge = false;
            bool   hitRightEdge = false;

            for (const auto& seg : workSegs)
            {
                const bool isVertical = std::abs(seg.x1 - seg.x2) <= 1e-4;
                if (!isVertical)
                {
                    nextSegs.push_back(seg);
                    continue;
                }

                const double xSeg     = 0.5 * (seg.x1 + seg.x2);
                const bool   nearLeft = std::abs(xSeg - targetXL) <= tol;
                const bool   nearRight = std::abs(xSeg - targetXR) <= tol;
                if (!nearLeft && !nearRight)
                {
                    nextSegs.push_back(seg);
                    continue;
                }

                const double sMinY = std::min(seg.y1, seg.y2);
                const double sMaxY = std::max(seg.y1, seg.y2);
                if (yHigh <= sMinY + kMinLen || yLow >= sMaxY - kMinLen)
                {
                    nextSegs.push_back(seg);
                    continue;
                }

                // Opening overlaps this vertical Edge.Cuts segment!
                ++result.opened_gap_count;
                if (nearLeft)
                {
                    matchedXL   = xSeg;
                    hitLeftEdge = true;
                }
                if (nearRight)
                {
                    matchedXR    = xSeg;
                    hitRightEdge = true;
                }

                if (yLow - sMinY >= kMinLen)
                {
                    nextSegs.push_back({xSeg, sMinY, xSeg, yLow});
                }
                if (sMaxY - yHigh >= kMinLen)
                {
                    nextSegs.push_back({xSeg, yHigh, xSeg, sMaxY});
                }
            }

            if ((hitLeftEdge || hitRightEdge) && std::abs(matchedXR - matchedXL) >= kMinLen)
            {
                result.bridge_sidewall_segments.push_back({matchedXL, yLow, matchedXR, yLow});
                result.bridge_sidewall_segments.push_back({matchedXL, yHigh, matchedXR, yHigh});
            }
        }
        else
        {
            // Bridge spans Y gap between Top edge yT and Bottom edge yB over X interval [xLow, xHigh]
            const double targetYT = br.center_y_mm - halfLen;
            const double targetYB = br.center_y_mm + halfLen;
            const double xLow     = br.center_x_mm - halfW;
            const double xHigh    = br.center_x_mm + halfW;

            double matchedYT    = targetYT;
            double matchedYB    = targetYB;
            bool   hitTopEdge   = false;
            bool   hitBottomEdge = false;

            for (const auto& seg : workSegs)
            {
                const bool isHorizontal = std::abs(seg.y1 - seg.y2) <= 1e-4;
                if (!isHorizontal)
                {
                    nextSegs.push_back(seg);
                    continue;
                }

                const double ySeg       = 0.5 * (seg.y1 + seg.y2);
                const bool   nearTop    = std::abs(ySeg - targetYT) <= tol;
                const bool   nearBottom = std::abs(ySeg - targetYB) <= tol;
                if (!nearTop && !nearBottom)
                {
                    nextSegs.push_back(seg);
                    continue;
                }

                const double sMinX = std::min(seg.x1, seg.x2);
                const double sMaxX = std::max(seg.x1, seg.x2);
                if (xHigh <= sMinX + kMinLen || xLow >= sMaxX - kMinLen)
                {
                    nextSegs.push_back(seg);
                    continue;
                }

                ++result.opened_gap_count;
                if (nearTop)
                {
                    matchedYT  = ySeg;
                    hitTopEdge = true;
                }
                if (nearBottom)
                {
                    matchedYB     = ySeg;
                    hitBottomEdge = true;
                }

                if (xLow - sMinX >= kMinLen)
                {
                    nextSegs.push_back({sMinX, ySeg, xLow, ySeg});
                }
                if (sMaxX - xHigh >= kMinLen)
                {
                    nextSegs.push_back({xHigh, ySeg, sMaxX, ySeg});
                }
            }

            if ((hitTopEdge || hitBottomEdge) && std::abs(matchedYB - matchedYT) >= kMinLen)
            {
                result.bridge_sidewall_segments.push_back({xLow, matchedYT, xLow, matchedYB});
                result.bridge_sidewall_segments.push_back({xHigh, matchedYT, xHigh, matchedYB});
            }
        }

        workSegs = std::move(nextSegs);
    }

    result.trimmed_board_segments = std::move(workSegs);
    return result;
}

}  // namespace lixteen::fab
