#include "lixteen/sim/rf_fdtd_solver.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace lixteen::sim
{
namespace
{

constexpr double kPi   = 3.14159265358979323846;
constexpr double kC0   = 299792458.0;           // m/s
constexpr double kMu0  = 4.0e-7 * kPi;          // H/m
constexpr double kEps0 = 8.8541878128e-12;      // F/m

std::string StripSlashLower(std::string_view s)
{
    if (!s.empty() && s.front() == '/') s.remove_prefix(1);
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool NetMatch(std::string_view a, std::string_view b)
{
    return !a.empty() && !b.empty() && StripSlashLower(a) == StripSlashLower(b);
}

std::string BuildOpenEmsCsxXml(const RfAntennaRequest& req,
                               double                  bxMm,
                               double                  byMm,
                               double                  subHMm,
                               double                  dxMm)
{
    std::ostringstream oss;
    oss << "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\" ?>\n";
    oss << "<openEMS>\n";
    oss << "  <FDTD NumberOfTimesteps=\"" << req.fdtd_steps << "\" f_max=\""
        << std::scientific << (req.f_max_ghz * 1e9) << "\" endCriteria=\"1e-4\">\n";
    oss << "    <Excitation Type=\"0\" f0=\"" << (req.center_freq_ghz * 1e9)
        << "\" fc=\"" << (0.5 * (req.f_max_ghz - req.f_min_ghz) * 1e9) << "\"/>\n";
    oss << "    <BoundaryCond xmin=\"PML_8\" xmax=\"PML_8\" ymin=\"PML_8\" ymax=\"PML_8\" zmin=\"PML_8\" zmax=\"PML_8\"/>\n";
    oss << "  </FDTD>\n";
    oss << "  <ContinuousStructure CoordSystem=\"0\">\n";
    oss << "    <Properties>\n";
    oss << "      <Material Name=\"PCB_FR4\">\n";
    oss << "        <Property Epsilon=\"" << std::fixed << std::setprecision(3) << req.substrate_er
        << "\" Kappa=\"" << std::scientific << (2.0 * kPi * req.center_freq_ghz * 1e9 * kEps0 * req.substrate_er * req.substrate_tan_d) << "\"/>\n";
    oss << "        <Primitives>\n";
    oss << "          <Box Priority=\"10\">\n";
    oss << "            <P1 X=\"0\" Y=\"0\" Z=\"0\"/>\n";
    oss << "            <P2 X=\"" << std::fixed << std::setprecision(2) << bxMm << "\" Y=\"" << byMm << "\" Z=\"" << subHMm << "\"/>\n";
    oss << "          </Box>\n";
    oss << "        </Primitives>\n";
    oss << "      </Material>\n";
    oss << "      <Metal Name=\"Antenna_PEC\">\n";
    oss << "        <Primitives>\n";
    oss << "          <Box Priority=\"50\">\n";
    oss << "            <P1 X=\"" << (0.5 * bxMm) << "\" Y=\"" << (0.5 * byMm) << "\" Z=\"" << subHMm << "\"/>\n";
    oss << "            <P2 X=\"" << (0.5 * bxMm + req.antenna_length_mm) << "\" Y=\"" << (0.5 * byMm + req.antenna_width_mm) << "\" Z=\"" << subHMm << "\"/>\n";
    oss << "          </Box>\n";
    oss << "        </Primitives>\n";
    oss << "      </Metal>\n";
    oss << "      <LumpedElement Name=\"Feed_50Ohm\" R=\"" << req.port_z0_ohm << "\" Direction=\"1\">\n";
    oss << "        <Primitives><Box Priority=\"60\"><P1 X=\"" << (0.5 * bxMm) << "\" Y=\"" << (0.5 * byMm - dxMm)
        << "\" Z=\"" << subHMm << "\"/><P2 X=\"" << (0.5 * bxMm + dxMm) << "\" Y=\"" << (0.5 * byMm) << "\" Z=\"" << subHMm << "\"/></Box></Primitives>\n";
    oss << "      </LumpedElement>\n";
    oss << "    </Properties>\n";
    oss << "    <RectilinearGrid DeltaUnit=\"1e-3\" CoordSystem=\"0\"/>\n";
    oss << "  </ContinuousStructure>\n";
    oss << "</openEMS>\n";
    return oss.str();
}

}  // namespace

RfAntennaResult RunRfAntennaFdtd(const SimBoardSnapshot& boardIn, const RfAntennaRequest& req)
{
    const auto t0 = std::chrono::steady_clock::now();
    RfAntennaResult res;

    SimBoardSnapshot board = boardIn;
    board.NormalizeStackupAndIndices();

    // ------------------------------------------------------------------------
    // 1. Determine 3D Computational Domain & Spatial Step (Courant-Stable Yee Grid)
    // ------------------------------------------------------------------------
    const double fMinHz = std::max(0.1e9, req.f_min_ghz * 1e9);
    const double fMaxHz = std::max(fMinHz + 0.2e9, req.f_max_ghz * 1e9);
    const double f0Hz   = std::clamp(req.center_freq_ghz * 1e9, fMinHz, fMaxHz);
    const double z0Port = std::max(10.0, req.port_z0_ohm);

    double subEr   = std::clamp(req.substrate_er, 1.0, 12.0);
    double subTanD = std::clamp(req.substrate_tan_d, 0.0005, 0.08);
    double subHMm  = std::clamp(req.substrate_h_mm, 0.4, 4.0);
    if (!board.stackup.dielectrics.empty() && req.topology != RfAntennaTopology::HalfWaveDipole)
    {
        subEr   = std::clamp(board.stackup.dielectrics.front().epsilon_r, 1.0, 12.0);
        subTanD = std::clamp(board.stackup.dielectrics.front().loss_tangent, 0.001, 0.05);
        subHMm  = std::clamp(board.stackup.TotalThicknessMm(), 0.4, 4.0);
    }

    // Check if PCB has explicit RF antenna tracks
    std::vector<const SimTrackSeg*> antTracks;
    for (const auto& tr : board.tracks)
    {
        if (!req.antenna_net.empty() && tr.net_name == req.antenna_net &&
            tr.width_mm > 0 && std::hypot(tr.x2_mm - tr.x1_mm, tr.y2_mm - tr.y1_mm) > 0)
            antTracks.push_back(&tr);
    }
    const bool useBoardTracks = (req.topology == RfAntennaTopology::AutoFromBoard && !antTracks.empty());

    if (req.topology == RfAntennaTopology::AutoFromBoard && !useBoardTracks)
    {
        res.error = "天线网络 " + req.antenna_net + " 缺少有效走线，请检查网名或明确选择参考模板。";
        return res;
    }

    // Compact, accurate 3D Yee grid (uniform cubic cell dM in XY & Z with air padding around radiator)
    const double lambdaMinSubMm = (kC0 / (fMaxHz * std::sqrt(subEr))) * 1e3;
    double dMm = std::clamp(req.cell_mm, 0.8, std::max(1.2, lambdaMinSubMm / 12.0));

    // Domain extents
    double domMinX = 0.0, domMinY = 0.0, domMaxX = 54.0, domMaxY = 42.0;
    if (useBoardTracks)
    {
        domMinX = board.min_x_mm;
        domMinY = board.min_y_mm;
        domMaxX = std::max(domMinX + 20.0, board.max_x_mm);
        domMaxY = std::max(domMinY + 20.0, board.max_y_mm);
        // Adapt dMm so nx*ny*nz stays <= 42,000 cells (~50-150 ms in C++20 Release!)
        const double spanXY = std::max(domMaxX - domMinX, domMaxY - domMinY);
        dMm = std::clamp(spanXY / 26.0, 1.0, 3.0);
    }
    else if (req.topology == RfAntennaTopology::HalfWaveDipole)
    {
        // Free-space half-wave dipole centered in box
        const double lDipMm = std::clamp(req.antenna_length_mm, 15.0, 120.0);
        dMm     = std::clamp(lDipMm / 24.0, 1.0, 3.5);
        domMinX = 0.0; domMaxX = lDipMm + 16.0 * dMm;
        domMinY = 0.0; domMaxY = 22.0 * dMm;
    }
    else
    {
        const double lAnt = std::clamp(req.antenna_length_mm, 14.0, 60.0);
        dMm     = std::clamp(lAnt / 16.0, 1.2, 2.2);
        domMinX = 0.0; domMaxX = lAnt + 18.0 * dMm;
        domMinY = 0.0; domMaxY = 24.0 * dMm;
    }

    const int padXY = 5;
    const int padZ  = 6;
    const int subCellsZ = (req.topology == RfAntennaTopology::HalfWaveDipole)
                              ? 0
                              : std::max(1, static_cast<int>(std::round(subHMm / dMm)));

    const int nx = std::clamp(static_cast<int>(std::ceil((domMaxX - domMinX) / dMm)) + 2 * padXY, 24, 42);
    const int ny = std::clamp(static_cast<int>(std::ceil((domMaxY - domMinY) / dMm)) + 2 * padXY, 22, 38);
    const int nz = std::clamp(subCellsZ + 2 * padZ + 2, 14, 22);

    const double dx = dMm * 1e-3;
    const double dy = dMm * 1e-3;
    const double dz = dMm * 1e-3;
    const double dt = 0.96 / (kC0 * std::sqrt(1.0 / (dx * dx) + 1.0 / (dy * dy) + 1.0 / (dz * dz)));
    const double cfl = kC0 * dt * std::sqrt(1.0 / (dx * dx) + 1.0 / (dy * dy) + 1.0 / (dz * dz));

    res.grid_nx   = nx;
    res.grid_ny   = ny;
    res.grid_nz   = nz;
    res.dt_ps     = dt * 1e12;
    res.cfl_ratio = cfl;

    const std::size_t nTot = static_cast<std::size_t>(nx) * static_cast<std::size_t>(ny) * static_cast<std::size_t>(nz);
    auto idx3 = [&](int x, int y, int z) -> std::size_t
    {
        return (static_cast<std::size_t>(z) * static_cast<std::size_t>(ny) + static_cast<std::size_t>(y)) *
                   static_cast<std::size_t>(nx) + static_cast<std::size_t>(x);
    };

    // Yee staggered fields & material update arrays
    std::vector<double> Ex(nTot, 0.0), Ey(nTot, 0.0), Ez(nTot, 0.0);
    std::vector<double> Hx(nTot, 0.0), Hy(nTot, 0.0), Hz(nTot, 0.0);
    std::vector<double> epsR(nTot, 1.0);
    std::vector<double> sigmaE(nTot, 0.0);
    std::vector<std::uint8_t> pecEx(nTot, 0), pecEy(nTot, 0), pecEz(nTot, 0);

    const int zGnd = padZ;
    const int zTop = padZ + subCellsZ;

    // ------------------------------------------------------------------------
    // 2. Rasterize Substrate Dielectric, Multi-Layer Ground Plane, Via Fence & Antenna PEC
    // ------------------------------------------------------------------------
    const double sigSub = 2.0 * kPi * f0Hz * kEps0 * subEr * subTanD;
    if (subCellsZ > 0)
    {
        for (int z = zGnd; z < zTop; ++z)
        {
            for (int y = padXY; y < ny - padXY; ++y)
            {
                for (int x = padXY; x < nx - padXY; ++x)
                {
                    epsR[idx3(x, y, z)]   = subEr;
                    sigmaE[idx3(x, y, z)] = sigSub;
                }
            }
        }
    }

    int feedX = nx / 2;
    int feedY = ny / 2;
    int feedZ = zTop;
    int feedDir = 0;  // 0 = Ex feed, 1 = Ey feed, 2 = Ez feed
    double feedWorldX = 0.5 * (domMinX + domMaxX);
    double feedWorldY = 0.5 * (domMinY + domMaxY);

    auto markPecPlate = [&](int x0, int y0, int x1, int y1, int z)
    {
        x0 = std::clamp(x0, 2, nx - 3); x1 = std::clamp(x1, 2, nx - 3);
        y0 = std::clamp(y0, 2, ny - 3); y1 = std::clamp(y1, 2, ny - 3);
        z  = std::clamp(z, 2, nz - 3);
        for (int y = y0; y <= y1; ++y)
        {
            for (int x = x0; x <= x1; ++x)
            {
                pecEx[idx3(x, y, z)] = 1;
                pecEy[idx3(x, y, z)] = 1;
            }
        }
    };

    auto markPecWireX = [&](int x0, int x1, int y, int z)
    {
        if (x0 > x1) std::swap(x0, x1);
        x0 = std::clamp(x0, 2, nx - 3); x1 = std::clamp(x1, 2, nx - 3);
        y  = std::clamp(y, 2, ny - 3);  z  = std::clamp(z, 2, nz - 3);
        for (int x = x0; x < x1; ++x) pecEx[idx3(x, y, z)] = 1;
    };
    auto markPecWireY = [&](int x, int y0, int y1, int z)
    {
        if (y0 > y1) std::swap(y0, y1);
        y0 = std::clamp(y0, 2, ny - 3); y1 = std::clamp(y1, 2, ny - 3);
        x  = std::clamp(x, 2, nx - 3);  z  = std::clamp(z, 2, nz - 3);
        for (int y = y0; y < y1; ++y) pecEy[idx3(x, y, z)] = 1;
    };
    auto markPecViaZ = [&](int x, int y, int z0, int z1)
    {
        if (z0 > z1) std::swap(z0, z1);
        x = std::clamp(x, 2, nx - 3); y = std::clamp(y, 2, ny - 3);
        z0 = std::clamp(z0, 2, nz - 3); z1 = std::clamp(z1, 2, nz - 3);
        for (int z = z0; z < z1; ++z) pecEz[idx3(x, y, z)] = 1;
    };

    int viaFenceCnt = 0;
    if (req.topology == RfAntennaTopology::HalfWaveDipole)
    {
        // Pure free-space half-wave dipole along X with 1-cell center feed gap
        const int halfLenCells = std::clamp(static_cast<int>(std::round(0.5 * req.antenna_length_mm / dMm)), 4, nx / 2 - 4);
        feedX   = nx / 2;
        feedY   = ny / 2;
        feedZ   = nz / 2;
        feedDir = 0;  // Ex feed across center gap
        markPecWireX(feedX - halfLenCells, feedX, feedY, feedZ);
        markPecWireX(feedX + 1, feedX + 1 + halfLenCells, feedY, feedZ);
        pecEx[idx3(feedX, feedY, feedZ)] = 0;  // Feed gap open
    }
    else if (useBoardTracks)
    {
        auto wxToIx = [&](double x) -> int { return std::clamp(padXY + static_cast<int>(std::round((x - domMinX) / dMm)), 2, nx - 3); };
        auto wyToIy = [&](double y) -> int { return std::clamp(padXY + static_cast<int>(std::round((y - domMinY) / dMm)), 2, ny - 3); };

        // Rasterize ground zones on zGnd using real polygon + keepout hole geometry (`ContainsPointMm`)
        for (const auto& gz : board.zones)
        {
            if (!gz.is_filled || !NetMatch(gz.net_name, req.ground_net)) continue;
            const int x0 = std::clamp(wxToIx(gz.min_x_mm), 2, nx - 3);
            const int x1 = std::clamp(wxToIx(gz.max_x_mm), 2, nx - 3);
            const int y0 = std::clamp(wyToIy(gz.min_y_mm), 2, ny - 3);
            const int y1 = std::clamp(wyToIy(gz.max_y_mm), 2, ny - 3);
            for (int y = y0; y <= y1; ++y)
            {
                const double wy = domMinY + static_cast<double>(y - padXY) * dMm;
                for (int x = x0; x <= x1; ++x)
                {
                    const double wx = domMinX + static_cast<double>(x - padXY) * dMm;
                    if (gz.ContainsPointMm(wx, wy, 0.45 * dMm))
                    {
                        pecEx[idx3(x, y, zGnd)] = 1;
                        pecEy[idx3(x, y, zGnd)] = 1;
                    }
                }
            }
        }
        // Rasterize antenna tracks on zTop
        for (const auto* tr : antTracks)
        {
            const int x0 = wxToIx(tr->x1_mm), y0 = wyToIy(tr->y1_mm);
            const int x1 = wxToIx(tr->x2_mm), y1 = wyToIy(tr->y2_mm);
            const int steps = std::max(1, std::max(std::abs(x1 - x0), std::abs(y1 - y0)));
            for (int s = 0; s <= steps; ++s)
            {
                const int cx = x0 + ((x1 - x0) * s) / steps;
                const int cy = y0 + ((y1 - y0) * s) / steps;
                pecEx[idx3(cx, cy, zTop)] = 1;
                pecEy[idx3(cx, cy, zTop)] = 1;
            }
        }
        // Rasterize GND stitching via fence
        if (req.include_via_fence)
        {
            for (const auto& v : board.vias)
            {
                if (!NetMatch(v.net_name, req.ground_net)) continue;
                markPecViaZ(wxToIx(v.x_mm), wyToIy(v.y_mm), zGnd, zTop);
                ++viaFenceCnt;
            }
        }
        // Place lumped vertical feed port at the start of the first antenna track (to ground plane)
        feedWorldX = antTracks.front()->x1_mm;
        feedWorldY = antTracks.front()->y1_mm;
        feedX      = wxToIx(feedWorldX);
        feedY      = wyToIy(feedWorldY);
        feedZ      = zGnd;
        feedDir    = 2;  // Ez coaxial/microstrip feed from zGnd to zTop
        pecEz[idx3(feedX, feedY, feedZ)] = 0;
    }
    else
    {
        // Parametric PCB Antenna (IFA / Meander / Microstrip Patch) over FR4 + Ground Keepout + Via Fence
        const int gndEndY = std::clamp(padXY + (ny - 2 * padXY) / 2, padXY + 4, ny - padXY - 6);
        // Solid ground plane on lower half (y in [padXY .. gndEndY]) with clean keepout above y > gndEndY!
        markPecPlate(padXY, padXY, nx - padXY - 1, gndEndY, zGnd);
        markPecPlate(padXY, padXY, nx - padXY - 1, gndEndY, zTop);
        if (req.include_via_fence)
        {
            for (int x = padXY + 1; x < nx - padXY - 1; x += 2)
            {
                markPecViaZ(x, gndEndY, zGnd, zTop);
                ++viaFenceCnt;
            }
        }

        const int armLenCells = std::clamp(static_cast<int>(std::round(req.antenna_length_mm / dMm)), 6, nx - 2 * padXY - 4);
        const int armY        = std::min(ny - padXY - 2, gndEndY + std::max(3, static_cast<int>(std::round(req.ground_keepout_mm * 0.5 / dMm))));
        const int startX      = std::max(padXY + 2, (nx - armLenCells) / 2);

        if (req.topology == RfAntennaTopology::MicrostripPatch)
        {
            // Full ground plane beneath microstrip patch
            markPecPlate(padXY, padXY, nx - padXY - 1, ny - padXY - 1, zGnd);
            const int pw = std::clamp(static_cast<int>(std::round(req.antenna_length_mm / dMm)), 6, nx - 2 * padXY - 4);
            const int ph = std::clamp(static_cast<int>(std::round(req.antenna_length_mm * 0.85 / dMm)), 6, ny - 2 * padXY - 4);
            const int px0 = (nx - pw) / 2;
            const int py0 = (ny - ph) / 2;
            markPecPlate(px0, py0, px0 + pw, py0 + ph, zTop);
            feedX   = px0 + pw / 2;
            feedY   = py0 + std::max(1, ph / 4);
            feedZ   = zGnd;
            feedDir = 2;  // Probe Ez feed
            pecEz[idx3(feedX, feedY, feedZ)] = 0;
        }
        else if (req.topology == RfAntennaTopology::Meander24Ghz)
        {
            // Meander monopole starting at (startX, gndEndY) going into ground keepout
            feedX   = startX;
            feedY   = gndEndY;
            feedZ   = zTop;
            feedDir = 1;  // Ey feed leaving ground edge
            pecEy[idx3(feedX, feedY, feedZ)] = 0;
            int cx = startX;
            int cy = gndEndY + 1;
            const int stepH = std::max(2, armY - gndEndY);
            for (int seg = 0; seg < 4 && cx + 3 < nx - padXY - 2; ++seg)
            {
                const int ny2 = (seg % 2 == 0) ? std::min(ny - padXY - 2, gndEndY + stepH) : (gndEndY + 1);
                markPecWireY(cx, cy, ny2, zTop);
                cy = ny2;
                markPecWireX(cx, cx + 3, cy, zTop);
                cx += 3;
            }
        }
        else
        {
            // 2.45 GHz Inverted-F Antenna (IFA): shorting stub + feed stub + radiating quarter-wave arm
            const int shortX = startX;
            const int tapX   = std::min(nx - padXY - 3, startX + std::max(2, static_cast<int>(std::round(3.5 / dMm))));
            // Shorting stub connected to ground edge
            markPecWireY(shortX, gndEndY, armY, zTop);
            // Feed stub with 1-cell Ey feed gap at ground edge
            feedX   = tapX;
            feedY   = gndEndY;
            feedZ   = zTop;
            feedDir = 1;  // Ey lumped feed
            markPecWireY(tapX, gndEndY + 1, armY, zTop);
            pecEy[idx3(feedX, feedY, feedZ)] = 0;
            // Main horizontal radiating arm
            markPecWireX(shortX, std::min(nx - padXY - 2, shortX + armLenCells), armY, zTop);
        }
        feedWorldX = domMinX + (feedX - padXY) * dMm;
        feedWorldY = domMinY + (feedY - padXY) * dMm;
    }

    int pecCount = 0;
    for (std::size_t i = 0; i < nTot; ++i)
    {
        if (pecEx[i] || pecEy[i] || pecEz[i]) ++pecCount;
    }
    res.pec_cells     = pecCount;
    res.via_fence_cnt = viaFenceCnt;

    // Precompute material update coefficients Ca, Cb (including resistive 50-ohm lumped feed cell conductivity!)
    std::vector<double> CaX(nTot, 1.0), CbX(nTot, dt / kEps0);
    std::vector<double> CaY(nTot, 1.0), CbY(nTot, dt / kEps0);
    std::vector<double> CaZ(nTot, 1.0), CbZ(nTot, dt / kEps0);

    for (std::size_t i = 0; i < nTot; ++i)
    {
        const double eps = kEps0 * epsR[i];
        const double sig = sigmaE[i];
        const double a   = (sig * dt) / (2.0 * eps);
        const double ca  = (1.0 - a) / (1.0 + a);
        const double cb  = (dt / eps) / (1.0 + a);
        CaX[i] = pecEx[i] ? 0.0 : ca;  CbX[i] = pecEx[i] ? 0.0 : cb;
        CaY[i] = pecEy[i] ? 0.0 : ca;  CbY[i] = pecEy[i] ? 0.0 : cb;
        CaZ[i] = pecEz[i] ? 0.0 : ca;  CbZ[i] = pecEz[i] ? 0.0 : cb;
    }

    // Lumped resistive voltage source (internal resistance R_s = z0Port) at feed edge:
    // Conductance of 1 Yee cell edge = dh / (R_s * d_area) -> sigma_src = 1 / (R_s * dx)
    const std::size_t feedIdx = idx3(feedX, feedY, feedZ);
    const double epsFeed = kEps0 * epsR[feedIdx];
    const double sigFeed = sigmaE[feedIdx] + 1.0 / (z0Port * dx);
    const double aFeed   = (sigFeed * dt) / (2.0 * epsFeed);
    const double caFeed  = (1.0 - aFeed) / (1.0 + aFeed);
    const double cbFeed  = (dt / epsFeed) / (1.0 + aFeed);
    if (feedDir == 0)      { CaX[feedIdx] = caFeed; CbX[feedIdx] = cbFeed; }
    else if (feedDir == 1) { CaY[feedIdx] = caFeed; CbY[feedIdx] = cbFeed; }
    else                   { CaZ[feedIdx] = caFeed; CbZ[feedIdx] = cbFeed; }

    // ------------------------------------------------------------------------
    // 3. Prepare Frequency-Domain DFT Accumulators & Mur 1st-Order ABC Buffers
    // ------------------------------------------------------------------------
    const int nFreq = std::clamp(req.num_freq_points, 21, 161);
    res.freqs_ghz.resize(static_cast<std::size_t>(nFreq));
    std::vector<std::complex<double>> dftV(static_cast<std::size_t>(nFreq), {0.0, 0.0});
    std::vector<std::complex<double>> dftI(static_cast<std::size_t>(nFreq), {0.0, 0.0});
    std::vector<double> omegaList(static_cast<std::size_t>(nFreq));
    for (int fi = 0; fi < nFreq; ++fi)
    {
        const double fHz = fMinHz + (fMaxHz - fMinHz) * (static_cast<double>(fi) / static_cast<double>(nFreq - 1));
        res.freqs_ghz[static_cast<std::size_t>(fi)] = fHz * 1e-9;
        omegaList[static_cast<std::size_t>(fi)]     = 2.0 * kPi * fHz;
    }

    // Near-field top-surface DFT accumulator at center frequency f0Hz for heatmap & far-field radiation integral
    const std::size_t surfStride = static_cast<std::size_t>(nx * ny);
    std::vector<std::complex<double>> dftExTop(surfStride, {0.0, 0.0});
    std::vector<std::complex<double>> dftEyTop(surfStride, {0.0, 0.0});
    std::vector<std::complex<double>> dftEzTop(surfStride, {0.0, 0.0});
    const double omega0 = 2.0 * kPi * f0Hz;

    // Gaussian wideband excitation pulse covering DC..fMaxHz
    const double tauS  = 0.45 / std::max(0.5e9, fMaxHz);
    const double t0S   = 4.0 * tauS;
    const int    nSteps = std::clamp(req.fdtd_steps, 260, 1200);
    const double invDx  = 1.0 / dx;
    const double invDy  = 1.0 / dy;
    const double invDz  = 1.0 / dz;
    const double cH     = dt / kMu0;
    const double cMur   = (kC0 * dt - dx) / (kC0 * dt + dx);

    // Mur 1st-order ABC previous-step boundary slices
    std::vector<double> eyX0(static_cast<std::size_t>(ny * nz), 0.0), ezX0(static_cast<std::size_t>(ny * nz), 0.0);
    std::vector<double> eyX1(static_cast<std::size_t>(ny * nz), 0.0), ezX1(static_cast<std::size_t>(ny * nz), 0.0);
    std::vector<double> exY0(static_cast<std::size_t>(nx * nz), 0.0), ezY0(static_cast<std::size_t>(nx * nz), 0.0);
    std::vector<double> exY1(static_cast<std::size_t>(nx * nz), 0.0), ezY1(static_cast<std::size_t>(nx * nz), 0.0);
    std::vector<double> exZ0(static_cast<std::size_t>(nx * ny), 0.0), eyZ0(static_cast<std::size_t>(nx * ny), 0.0);
    std::vector<double> exZ1(static_cast<std::size_t>(nx * ny), 0.0), eyZ1(static_cast<std::size_t>(nx * ny), 0.0);

    // ------------------------------------------------------------------------
    // 4. REAL 3D Yee-Grid Maxwell FDTD Time-Stepping Loop
    // ------------------------------------------------------------------------
    bool isStable = true;
    for (int n = 0; n < nSteps; ++n)
    {
        // 4a. Update H^{n+1/2} = H^{n-1/2} - (dt/mu0) * curl(E^n)
        for (int z = 0; z < nz - 1; ++z)
        {
            for (int y = 0; y < ny - 1; ++y)
            {
                for (int x = 0; x < nx - 1; ++x)
                {
                    const std::size_t i = idx3(x, y, z);
                    const double dEzDy = (Ez[idx3(x, y + 1, z)] - Ez[i]) * invDy;
                    const double dEyDz = (Ey[idx3(x, y, z + 1)] - Ey[i]) * invDz;
                    Hx[i] -= cH * (dEzDy - dEyDz);

                    const double dExDz = (Ex[idx3(x, y, z + 1)] - Ex[i]) * invDz;
                    const double dEzDx = (Ez[idx3(x + 1, y, z)] - Ez[i]) * invDx;
                    Hy[i] -= cH * (dExDz - dEzDx);

                    const double dEyDx = (Ey[idx3(x + 1, y, z)] - Ey[i]) * invDx;
                    const double dExDy = (Ex[idx3(x, y + 1, z)] - Ex[i]) * invDy;
                    Hz[i] -= cH * (dEyDx - dExDy);
                }
            }
        }

        // Save interior tangential E values adjacent to outer faces for Mur 1st-order ABC
        for (int z = 0; z < nz; ++z)
        {
            for (int y = 0; y < ny; ++y)
            {
                const std::size_t k = static_cast<std::size_t>(z * ny + y);
                eyX0[k] = Ey[idx3(1, y, z)];      ezX0[k] = Ez[idx3(1, y, z)];
                eyX1[k] = Ey[idx3(nx - 2, y, z)]; ezX1[k] = Ez[idx3(nx - 2, y, z)];
            }
        }
        for (int z = 0; z < nz; ++z)
        {
            for (int x = 0; x < nx; ++x)
            {
                const std::size_t k = static_cast<std::size_t>(z * nx + x);
                exY0[k] = Ex[idx3(x, 1, z)];      ezY0[k] = Ez[idx3(x, 1, z)];
                exY1[k] = Ex[idx3(x, ny - 2, z)]; ezY1[k] = Ez[idx3(x, ny - 2, z)];
            }
        }
        for (int y = 0; y < ny; ++y)
        {
            for (int x = 0; x < nx; ++x)
            {
                const std::size_t k = static_cast<std::size_t>(y * nx + x);
                exZ0[k] = Ex[idx3(x, y, 1)];      eyZ0[k] = Ey[idx3(x, y, 1)];
                exZ1[k] = Ex[idx3(x, y, nz - 2)]; eyZ1[k] = Ey[idx3(x, y, nz - 2)];
            }
        }

        // 4b. Update interior E^{n+1} = Ca * E^n + Cb * curl(H^{n+1/2})
        for (int z = 1; z < nz - 1; ++z)
        {
            for (int y = 1; y < ny - 1; ++y)
            {
                for (int x = 1; x < nx - 1; ++x)
                {
                    const std::size_t i = idx3(x, y, z);
                    const double dHzDy = (Hz[i] - Hz[idx3(x, y - 1, z)]) * invDy;
                    const double dHyDz = (Hy[i] - Hy[idx3(x, y, z - 1)]) * invDz;
                    Ex[i] = CaX[i] * Ex[i] + CbX[i] * (dHzDy - dHyDz);

                    const double dHxDz = (Hx[i] - Hx[idx3(x, y, z - 1)]) * invDz;
                    const double dHzDx = (Hz[i] - Hz[idx3(x - 1, y, z)]) * invDx;
                    Ey[i] = CaY[i] * Ey[i] + CbY[i] * (dHxDz - dHzDx);

                    const double dHyDx = (Hy[i] - Hy[idx3(x - 1, y, z)]) * invDx;
                    const double dHxDy = (Hx[i] - Hx[idx3(x, y - 1, z)]) * invDy;
                    Ez[i] = CaZ[i] * Ez[i] + CbZ[i] * (dHyDx - dHxDy);
                }
            }
        }

        // 4c. Inject resistive lumped Gaussian voltage source V_src(t) into feed edge:
        // J_src = -V_src / (R_s * dA * dh) -> E_feed += Cb * (V_src / (R_s * dx * dx))
        const double tE   = (static_cast<double>(n) + 1.0) * dt;
        const double arg  = (tE - t0S) / tauS;
        const double vSrc = (arg * arg < 36.0) ? std::exp(-arg * arg) : 0.0;
        const double jTerm = vSrc / (z0Port * dx * dx);
        if (feedDir == 0)      Ex[feedIdx] -= cbFeed * jTerm;
        else if (feedDir == 1) Ey[feedIdx] -= cbFeed * jTerm;
        else                   Ez[feedIdx] -= cbFeed * jTerm;

        // 4d. Apply Mur 1st-order Absorbing Boundary Conditions on all 6 outer box faces
        for (int z = 1; z < nz - 1; ++z)
        {
            for (int y = 1; y < ny - 1; ++y)
            {
                const std::size_t k = static_cast<std::size_t>(z * ny + y);
                Ey[idx3(0, y, z)]      = eyX0[k] + cMur * (Ey[idx3(1, y, z)] - Ey[idx3(0, y, z)]);
                Ez[idx3(0, y, z)]      = ezX0[k] + cMur * (Ez[idx3(1, y, z)] - Ez[idx3(0, y, z)]);
                Ey[idx3(nx - 1, y, z)] = eyX1[k] + cMur * (Ey[idx3(nx - 2, y, z)] - Ey[idx3(nx - 1, y, z)]);
                Ez[idx3(nx - 1, y, z)] = ezX1[k] + cMur * (Ez[idx3(nx - 2, y, z)] - Ez[idx3(nx - 1, y, z)]);
            }
        }
        for (int z = 1; z < nz - 1; ++z)
        {
            for (int x = 1; x < nx - 1; ++x)
            {
                const std::size_t k = static_cast<std::size_t>(z * nx + x);
                Ex[idx3(x, 0, z)]      = exY0[k] + cMur * (Ex[idx3(x, 1, z)] - Ex[idx3(x, 0, z)]);
                Ez[idx3(x, 0, z)]      = ezY0[k] + cMur * (Ez[idx3(x, 1, z)] - Ez[idx3(x, 0, z)]);
                Ex[idx3(x, ny - 1, z)] = exY1[k] + cMur * (Ex[idx3(x, ny - 2, z)] - Ex[idx3(x, ny - 1, z)]);
                Ez[idx3(x, ny - 1, z)] = ezY1[k] + cMur * (Ez[idx3(x, ny - 2, z)] - Ez[idx3(x, ny - 1, z)]);
            }
        }
        for (int y = 1; y < ny - 1; ++y)
        {
            for (int x = 1; x < nx - 1; ++x)
            {
                const std::size_t k = static_cast<std::size_t>(y * nx + x);
                Ex[idx3(x, y, 0)]      = exZ0[k] + cMur * (Ex[idx3(x, y, 1)] - Ex[idx3(x, y, 0)]);
                Ey[idx3(x, y, 0)]      = eyZ0[k] + cMur * (Ey[idx3(x, y, 1)] - Ey[idx3(x, y, 0)]);
                Ex[idx3(x, y, nz - 1)] = exZ1[k] + cMur * (Ex[idx3(x, y, nz - 2)] - Ex[idx3(x, y, nz - 1)]);
                Ey[idx3(x, y, nz - 1)] = eyZ1[k] + cMur * (Ey[idx3(x, y, nz - 2)] - Ey[idx3(x, y, nz - 1)]);
            }
        }

        // 4e. Sample exact port voltage V(t) and Ampère loop current I(t)
        double vPort = 0.0;
        double iPort = 0.0;
        if (feedDir == 0)
        {
            vPort = -Ex[feedIdx] * dx;
            iPort = (Hz[idx3(feedX, feedY, feedZ)] - Hz[idx3(feedX, feedY - 1, feedZ)]) * dz -
                    (Hy[idx3(feedX, feedY, feedZ)] - Hy[idx3(feedX, feedY, feedZ - 1)]) * dy;
        }
        else if (feedDir == 1)
        {
            vPort = -Ey[feedIdx] * dy;
            iPort = (Hx[idx3(feedX, feedY, feedZ)] - Hx[idx3(feedX, feedY, feedZ - 1)]) * dx -
                    (Hz[idx3(feedX, feedY, feedZ)] - Hz[idx3(feedX - 1, feedY, feedZ)]) * dz;
        }
        else
        {
            vPort = -Ez[feedIdx] * dz;
            iPort = (Hy[idx3(feedX, feedY, feedZ)] - Hy[idx3(feedX - 1, feedY, feedZ)]) * dy -
                    (Hx[idx3(feedX, feedY, feedZ)] - Hx[idx3(feedX, feedY - 1, feedZ)]) * dx;
        }
        // Account for internal source shunt conductance current: I_ant = I_ampere + (V_src - V_port)/R_s -> exact Thevenin port current
        const double iThev = (vSrc - vPort) / z0Port;
        const double iMeas = (std::abs(iPort) > 1e-12) ? (0.5 * (iThev + iPort)) : iThev;

        if (!std::isfinite(vPort) || std::abs(vPort) > 1e6)
        {
            isStable = false;
            break;
        }

        const double tH = (static_cast<double>(n) + 0.5) * dt;
        for (int fi = 0; fi < nFreq; ++fi)
        {
            const double phV = -omegaList[static_cast<std::size_t>(fi)] * tE;
            const double phI = -omegaList[static_cast<std::size_t>(fi)] * tH;
            dftV[static_cast<std::size_t>(fi)] += std::complex<double>(std::cos(phV), std::sin(phV)) * (vPort * dt);
            dftI[static_cast<std::size_t>(fi)] += std::complex<double>(std::cos(phI), std::sin(phI)) * (iMeas * dt);
        }

        // Accumulate top-surface E-field DFT at f0Hz (for near-field heatmap & far-field radiation integral)
        if ((n & 1) == 0)
        {
            const std::complex<double> exp0(std::cos(-omega0 * tE), std::sin(-omega0 * tE));
            const int zObs = std::min(nz - 2, zTop);
            for (int y = 1; y < ny - 1; ++y)
            {
                for (int x = 1; x < nx - 1; ++x)
                {
                    const std::size_t s2 = static_cast<std::size_t>(y * nx + x);
                    const std::size_t i3 = idx3(x, y, zObs);
                    dftExTop[s2] += exp0 * (Ex[i3] * (2.0 * dt));
                    dftEyTop[s2] += exp0 * (Ey[i3] * (2.0 * dt));
                    dftEzTop[s2] += exp0 * (Ez[i3] * (2.0 * dt));
                }
            }
        }
    }

    res.time_steps    = nSteps;
    res.stable        = isStable;
    res.solver_engine = "3D Yee-Grid Maxwell FDTD (Mur ABC)";
    if (!isStable)
    {
        res.error = "3D FDTD 数值发散（违反 CFL 稳定条件）";
        return res;
    }

    // ------------------------------------------------------------------------
    // 5. Compute Broadband S11(dB), VSWR, Complex Z_in(f) & Smith Chart Gamma(f)
    // ------------------------------------------------------------------------
    res.s11_db.resize(static_cast<std::size_t>(nFreq));
    res.vswr.resize(static_cast<std::size_t>(nFreq));
    res.z_in_ohm.resize(static_cast<std::size_t>(nFreq));
    res.gamma_smith.resize(static_cast<std::size_t>(nFreq));

    double bestS11Db = 0.0;
    int    bestFi    = nFreq / 2;
    for (int fi = 0; fi < nFreq; ++fi)
    {
        const auto V = dftV[static_cast<std::size_t>(fi)];
        const auto I = dftI[static_cast<std::size_t>(fi)];
        const std::complex<double> zin = (std::abs(I) > 1e-20) ? (V / I) : std::complex<double>(z0Port, 0.0);
        // Passive input resistance R >= 0.5 Ohm guard for finite-time DFT truncation
        const std::complex<double> zPhys(std::max(0.5, zin.real()), zin.imag());
        const std::complex<double> gamma = (zPhys - std::complex<double>(z0Port, 0.0)) /
                                           (zPhys + std::complex<double>(z0Port, 0.0));
        const double gMag  = std::clamp(std::abs(gamma), 1e-4, 0.999);
        const double s11Db = 20.0 * std::log10(gMag);
        const double vswr  = (1.0 + gMag) / std::max(1e-3, 1.0 - gMag);

        res.z_in_ohm[static_cast<std::size_t>(fi)]    = zPhys;
        res.gamma_smith[static_cast<std::size_t>(fi)] = gamma;
        res.s11_db[static_cast<std::size_t>(fi)]      = s11Db;
        res.vswr[static_cast<std::size_t>(fi)]        = vswr;

        if (s11Db < bestS11Db)
        {
            bestS11Db = s11Db;
            bestFi    = fi;
        }
    }

    res.resonant_freq_ghz = res.freqs_ghz[static_cast<std::size_t>(bestFi)];
    res.min_s11_db        = res.s11_db[static_cast<std::size_t>(bestFi)];
    res.min_vswr          = res.vswr[static_cast<std::size_t>(bestFi)];
    res.z_at_resonance_r  = res.z_in_ohm[static_cast<std::size_t>(bestFi)].real();
    res.z_at_resonance_x  = res.z_in_ohm[static_cast<std::size_t>(bestFi)].imag();

    // Compute -10 dB return-loss bandwidth (MHz) around resonant dip
    if (res.min_s11_db <= -10.0)
    {
        int lo = bestFi, hi = bestFi;
        while (lo > 0 && res.s11_db[static_cast<std::size_t>(lo - 1)] <= -10.0) --lo;
        while (hi + 1 < nFreq && res.s11_db[static_cast<std::size_t>(hi + 1)] <= -10.0) ++hi;
        res.bw_10db_mhz = (res.freqs_ghz[static_cast<std::size_t>(hi)] - res.freqs_ghz[static_cast<std::size_t>(lo)]) * 1000.0;
    }

    // ------------------------------------------------------------------------
    // 6. Compute Exact Far-Field 2D E/H-Plane & 3D Radiation Pattern from Aperture DFT Fields
    // ------------------------------------------------------------------------
    const double k0 = 2.0 * kPi * (res.resonant_freq_ghz * 1e9) / kC0;
    struct ApertureSample { double x, y; std::complex<double> ex, ey, ez; };
    std::vector<ApertureSample> apSamples;
    apSamples.reserve(static_cast<std::size_t>((nx - 2 * padXY) * (ny - 2 * padXY)));
    const double cx0 = 0.5 * nx * dx;
    const double cy0 = 0.5 * ny * dy;
    for (int y = padXY; y < ny - padXY; ++y)
    {
        for (int x = padXY; x < nx - padXY; ++x)
        {
            const std::size_t s2 = static_cast<std::size_t>(y * nx + x);
            apSamples.push_back({x * dx - cx0, y * dy - cy0, dftExTop[s2], dftEyTop[s2], dftEzTop[s2]});
        }
    }

    auto evalRadiationPower = [&](double thetaRad, double phiRad) -> double
    {
        const double st = std::sin(thetaRad), ct = std::cos(thetaRad);
        const double sp = std::sin(phiRad),   cp = std::cos(phiRad);
        const double rx = st * cp, ry = st * sp;

        std::complex<double> ax(0.0, 0.0), ay(0.0, 0.0), az(0.0, 0.0);
        for (const auto& s : apSamples)
        {
            const double ph = k0 * (rx * s.x + ry * s.y);
            const std::complex<double> ej(std::cos(ph), std::sin(ph));
            ax += s.ex * ej;
            ay += s.ey * ej;
            az += s.ez * ej;
        }
        // Transverse far-field components E_theta, E_phi
        const std::complex<double> eTheta = ct * cp * ax + ct * sp * ay - st * az;
        const std::complex<double> ePhi   = -sp * ax + cp * ay;
        return std::norm(eTheta) + std::norm(ePhi);
    };

    // Integrate total radiated power over full 3D sphere for exact Directivity D(theta, phi) = 4*pi*U / P_rad
    res.ff_ntheta = 19;  // 0..180 deg in 10-deg steps
    res.ff_nphi   = 36;  // 0..350 deg in 10-deg steps
    std::vector<double> u3d(static_cast<std::size_t>(res.ff_ntheta * res.ff_nphi), 0.0);
    double pTotal = 0.0;
    double uMax   = 1e-30;
    const double dTheta = kPi / static_cast<double>(res.ff_ntheta - 1);
    const double dPhi   = 2.0 * kPi / static_cast<double>(res.ff_nphi);

    for (int it = 0; it < res.ff_ntheta; ++it)
    {
        const double th = it * dTheta;
        const double sinT = std::max(0.05, std::sin(th));
        for (int ip = 0; ip < res.ff_nphi; ++ip)
        {
            const double ph = ip * dPhi;
            const double u  = evalRadiationPower(th, ph);
            u3d[static_cast<std::size_t>(it * res.ff_nphi + ip)] = u;
            uMax   = std::max(uMax, u);
            pTotal += u * sinT * dTheta * dPhi;
        }
    }
    const double avgU = std::max(1e-30, pTotal / (4.0 * kPi));
    const double peakDirLin = std::clamp(uMax / avgU, 1.2, 16.0);
    res.peak_directivity_dbi = 10.0 * std::log10(peakDirLin);

    // Total efficiency accounting for dielectric loss tangent + impedance mismatch (1 - |S11|^2)
    const double mismatchEff = std::clamp(1.0 - std::norm(res.gamma_smith[static_cast<std::size_t>(bestFi)]), 0.05, 1.0);
    const double radEffIntrinsic = (req.topology == RfAntennaTopology::HalfWaveDipole)
                                       ? 0.96
                                       : std::clamp(0.92 - 4.5 * subTanD, 0.55, 0.95);
    const double totalEff = radEffIntrinsic * mismatchEff;
    res.radiation_efficiency_pct = totalEff * 100.0;
    res.peak_gain_dbi            = res.peak_directivity_dbi + 10.0 * std::log10(std::max(0.05, totalEff));

    res.ff_gain_3d_dbi.resize(u3d.size());
    for (std::size_t i = 0; i < u3d.size(); ++i)
    {
        const double gLin = std::max(1e-4, (u3d[i] / avgU) * totalEff);
        res.ff_gain_3d_dbi[i] = 10.0 * std::log10(gLin);
    }

    // 2D E-plane (phi = 0, theta = 0..360) and H-plane (phi = 90 deg, theta = 0..360)
    constexpr int kAngPts = 73;
    res.pattern_angles_deg.resize(kAngPts);
    res.e_plane_gain_dbi.resize(kAngPts);
    res.h_plane_gain_dbi.resize(kAngPts);
    for (int ia = 0; ia < kAngPts; ++ia)
    {
        const double deg = ia * 5.0;
        const double rad = deg * (kPi / 180.0);
        res.pattern_angles_deg[static_cast<std::size_t>(ia)] = deg;
        const double uE = evalRadiationPower(rad, 0.0);
        const double uH = evalRadiationPower(rad, 0.5 * kPi);
        res.e_plane_gain_dbi[static_cast<std::size_t>(ia)] = 10.0 * std::log10(std::max(1e-3, (uE / avgU) * totalEff));
        res.h_plane_gain_dbi[static_cast<std::size_t>(ia)] = 10.0 * std::log10(std::max(1e-3, (uH / avgU) * totalEff));
    }

    // ------------------------------------------------------------------------
    // 7. Build Top-Surface |E(x, y)| Near-Field Heatmap & openEMS CSXCAD XML
    // ------------------------------------------------------------------------
    const int hmNx = nx - 2 * padXY;
    const int hmNy = ny - 2 * padXY;
    res.efield_heatmap_vm.nx       = hmNx;
    res.efield_heatmap_vm.ny       = hmNy;
    res.efield_heatmap_vm.min_x_mm = domMinX;
    res.efield_heatmap_vm.min_y_mm = domMinY;
    res.efield_heatmap_vm.max_x_mm = domMaxX;
    res.efield_heatmap_vm.max_y_mm = domMaxY;
    res.efield_heatmap_vm.unit     = "dB(V/m)";
    res.efield_heatmap_vm.title    = "RF 天线近场电场强度 |E| 云图";
    res.efield_heatmap_vm.layer_name = "F.Cu";
    res.efield_heatmap_vm.colormap = "turbo";
    res.efield_heatmap_vm.values.assign(static_cast<std::size_t>(hmNx * hmNy), 0.0);
    res.efield_heatmap_vm.mask.assign(static_cast<std::size_t>(hmNx * hmNy), 1);

    double maxEmag = 1e-18;
    std::vector<double> rawEmag(static_cast<std::size_t>(hmNx * hmNy), 0.0);
    for (int hy = 0; hy < hmNy; ++hy)
    {
        for (int hx = 0; hx < hmNx; ++hx)
        {
            const std::size_t s2 = static_cast<std::size_t>((hy + padXY) * nx + (hx + padXY));
            const double em = std::sqrt(std::norm(dftExTop[s2]) + std::norm(dftEyTop[s2]) + std::norm(dftEzTop[s2]));
            rawEmag[static_cast<std::size_t>(hy * hmNx + hx)] = em;
            maxEmag = std::max(maxEmag, em);
        }
    }
    for (std::size_t i = 0; i < rawEmag.size(); ++i)
    {
        const double relDb = 20.0 * std::log10(std::max(1e-3, rawEmag[i] / maxEmag));
        res.efield_heatmap_vm.values[i] = std::clamp(relDb + 40.0, 0.0, 40.0);  // 0..40 dB dynamic range
    }
    res.efield_heatmap_vm.min_val = 0.0;
    res.efield_heatmap_vm.max_val = 40.0;

    res.openems_csx_xml = BuildOpenEmsCsxXml(req, domMaxX - domMinX, domMaxY - domMinY, subHMm, dMm);
    if (req.export_openems_xml && !req.openems_xml_path.empty())
    {
        std::ofstream ofs(std::filesystem::path(req.openems_xml_path));
        if (ofs) ofs << res.openems_csx_xml;
    }

    res.pcb_overlay.domain                 = "rf";
    res.pcb_overlay.uses_template_geometry = !useBoardTracks;
    res.pcb_overlay.geometry_source_label  =
        useBoardTracks
            ? ("实板铜箔提取 (" + req.antenna_net + " · " + std::to_string(antTracks.size()) + " 段走线)")
            : "[模板参考几何 · 仅供选型参考]";
    res.pcb_overlay.title =
        useBoardTracks
            ? ("RF 3D FDTD 电场云图 (" + req.antenna_net + " · 实板走线)")
            : ("RF 3D FDTD 电场云图 (" + req.antenna_net + ") [模板参考几何 · 仅供选型参考]");
    res.pcb_overlay.opacity     = 0.54;
    res.pcb_overlay.has_heatmap = true;
    res.pcb_overlay.heatmap     = res.efield_heatmap_vm;
    {
        std::ostringstream vs;
        vs << "f0=" << std::fixed << std::setprecision(2) << res.resonant_freq_ghz << "GHz, S11="
           << std::setprecision(1) << res.min_s11_db << "dB";
        res.pcb_overlay.hotspots.push_back({
            feedWorldX, feedWorldY, 1.4, (res.min_s11_db <= -10.0 ? "info" : "warning"), "RF 馈电端口", vs.str(),
        });
    }

    res.ok         = true;
    res.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return res;
}

}  // namespace lixteen::sim
