#include "kicad_wb/lixteen_sim_dialog.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "kicad_wb/lixteen_workbench_host.h"

#include <lixteen_ui_fonts.h>

#include <wx/dcbuffer.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

namespace lixteen::wb
{
namespace
{

constexpr double kPi = 3.14159265358979323846;

using lixteen::wb::ParseDoubleOr;
using lixteen::wb::StyleInputCtrl;
using lixteen::wb::StyleTextsRecursive;
using lixteen::wb::Wx;
inline std::string Utf8(const wxString& s) { return lixteen::wb::SafeUtf8(s); }

std::string Fmt(double v, int prec = 2)
{
    if (!std::isfinite(v)) return "0";
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(prec) << v;
    return oss.str();
}

std::string PickDefaultNet(const sim::SimBoardSnapshot& snap, bool wantPower)
{
    for (const auto& z : snap.zones)
    {
        if (wantPower && !z.net_name.empty())
        {
            const std::string n = z.net_name;
            if (n.find("3V3") != std::string::npos || n.find("5V") != std::string::npos ||
                n.find("VCC") != std::string::npos || n.find("VDD") != std::string::npos)
                return n;
        }
    }
    for (const auto& t : snap.tracks)
    {
        if (t.net_name.empty()) continue;
        const std::string n = t.net_name;
        const bool isPwr = (n.find("GND") != std::string::npos || n.find("3V3") != std::string::npos ||
                            n.find("5V") != std::string::npos || n.find("VCC") != std::string::npos ||
                            n.find("VDD") != std::string::npos || n.find("1V8") != std::string::npos);
        if (wantPower && isPwr && n.find("GND") == std::string::npos) return n;
        if (!wantPower && !isPwr)
        {
            if (n.find("USB") != std::string::npos || n.find("CLK") != std::string::npos ||
                n.find("SWD") != std::string::npos || n.find("TX") != std::string::npos)
                return n;
        }
    }
    for (const auto& t : snap.tracks)
    {
        if (!t.net_name.empty() && t.net_name.find("GND") == std::string::npos)
            return t.net_name;
    }
    return wantPower ? "+3V3" : "/USB_DP";
}

std::string PickDefaultRfNet(const sim::SimBoardSnapshot& snap)
{
    for (const auto& t : snap.tracks)
    {
        if (t.net_name.empty()) continue;
        std::string up = t.net_name;
        for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (up.find("ANT") != std::string::npos || up.find("RF") != std::string::npos)
            return t.net_name;
    }
    return "RF_ANT";
}

constexpr const char* kThermalHeuristicProvenanceLabel =
    "[估算值 · 基于默认假设功耗，输入实测功耗后方可签核]";
constexpr const char* kRfTemplateProvenanceLabel =
    "[模板参考几何 · 未检出实板馈线，结果仅供选型参考]";
constexpr const char* kThPowerOverrideCtrlName = "LixteenThPowerOverrideCtrl";
constexpr const char* kThThetaOverrideCtrlName = "LixteenThThetaOverrideCtrl";

}  // namespace

// ============================================================================
// High-DPI Double-Buffered Multi-Physics Vector Plot & Heatmap Canvas
// ============================================================================
class SimPlotCanvas : public wxPanel
{
public:
    explicit SimPlotCanvas(wxWindow* aParent) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &SimPlotCanvas::onPaint, this);
        Bind(wxEVT_SIZE, [this](wxSizeEvent& e) { e.Skip(); Refresh(false); });
    }

    void SetTheme(bool aDark)
    {
        m_dark = aDark;
        Refresh(false);
    }

    void SetActiveTab(int aTab)
    {
        m_tab = aTab;
        Refresh(false);
    }

    void SetResults(const sim::SiAnalysisResult*      aSi,
                    const sim::PiAnalysisResult*      aPi,
                    const sim::ThermalAnalysisResult* aTh,
                    const sim::RfAntennaResult*       aRf)
    {
        m_si = aSi;
        m_pi = aPi;
        m_th = aTh;
        m_rf = aRf;
        Refresh(false);
    }

    void SetThermalRevision(unsigned revision) { m_thermalRevision = revision; }

private:
    unsigned m_thermalRevision = 0;
    struct PlotRect { double x, y, w, h; };

    wxFont makeCanvasFont(const wxDC& dc, LIXTEEN_FONT_ROLE role, wxFontWeight weight = wxFONTWEIGHT_INVALID) const
    {
        return LixteenScaleFontForMemoryDC(this, dc, LixteenMakeRoleFont(role, weight));
    }

    void drawPanelBox(const wxDC& dc, wxGraphicsContext* gc, const PlotRect& r, const std::string& title, const MacThemePalette& pal) const
    {
        const wxColour bg = m_dark ? wxColour(17, 22, 30) : wxColour(250, 252, 255);
        const wxColour bd = pal.hairline;
        gc->SetBrush(wxBrush(bg));
        gc->SetPen(wxPen(bd, 1));
        gc->DrawRoundedRectangle(r.x, r.y, r.w, r.h, 8.0);
        gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD), pal.textPrimary);
        gc->DrawText(Wx(title), r.x + 12.0, r.y + 8.0);
    }

    PlotRect graphArea(const PlotRect& panel, double footer = 0.0) const
    {
        const double left = std::min(panel.w * 0.4, double(FromDIP(LixteenScaleUiDip(82))));
        const double top = FromDIP(LixteenScaleUiDip(42));
        const double bottom = FromDIP(LixteenScaleUiDip(32)) + footer;
        return {panel.x + left, panel.y + top, std::max(1.0, panel.w - left - 16.0),
                std::max(1.0, panel.h - top - bottom)};
    }

    void drawGridAxes(const wxDC&        dc,
                      wxGraphicsContext* gc,
                      const PlotRect&    inR,
                      double             xMin,
                      double             xMax,
                      double             yMin,
                      double             yMax,
                      const std::string& xUnit,
                      const std::string& yUnit,
                      const MacThemePalette& pal,
                      bool               logX = false,
                      bool               logY = false) const
    {
        const wxColour gridCol = m_dark ? wxColour(40, 48, 62) : wxColour(220, 226, 236);
        gc->SetPen(wxPen(gridCol, 1));
        for (int i = 0; i <= 4; ++i)
        {
            const double f  = i / 4.0;
            const double gx = inR.x + f * inR.w;
            const double gy = inR.y + (1.0 - f) * inR.h;
            gc->StrokeLine(gx, inR.y, gx, inR.y + inR.h);
            gc->StrokeLine(inR.x, gy, inR.x + inR.w, gy);
        }
        gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL), pal.textSecondary);
        const double yMid = logY ? std::sqrt(std::max(1e-9, yMin * yMax)) : 0.5 * (yMin + yMax);
        const double xMid = logX ? std::sqrt(std::max(1e-9, xMin * xMax)) : 0.5 * (xMin + xMax);
        auto drawTick = [&](const wxString& text, double x, double y, double align) {
            double width = 0.0, height = 0.0;
            gc->GetTextExtent(text, &width, &height);
            gc->DrawText(text, x - align * width, y - height * 0.5);
        };
        drawTick(Wx(Fmt(yMax, 1) + " " + yUnit), inR.x - 6, inR.y, 1.0);
        drawTick(Wx(Fmt(yMid, 1)), inR.x - 6, inR.y + 0.5 * inR.h, 1.0);
        drawTick(Wx(Fmt(yMin, 1)), inR.x - 6, inR.y + inR.h, 1.0);
        const double baseline = inR.y + inR.h + FromDIP(LixteenScaleUiDip(14));
        const auto xLeft = Wx(Fmt(xMin, 1));
        const auto xRight = Wx(Fmt(xMax, 1) + " " + xUnit);
        double lw, rw, mw, h;
        gc->GetTextExtent(xLeft, &lw, &h);
        gc->GetTextExtent(xRight, &rw, &h);
        gc->GetTextExtent(Wx(Fmt(xMid, 1)), &mw, &h);
        drawTick(xLeft, inR.x, baseline, 0.0);
        if (std::max(lw, rw) + 0.5 * mw + 4.0 < 0.5 * inR.w)
            drawTick(Wx(Fmt(xMid, 1)), inR.x + 0.5 * inR.w, baseline, 0.5);
        drawTick(xRight, inR.x + inR.w, baseline, 1.0);
    }

    void drawPolyline(wxGraphicsContext*         gc,
                      const PlotRect&            inR,
                      const std::vector<double>& xs,
                      const std::vector<double>& ys,
                      double                     xMin,
                      double                     xMax,
                      double                     yMin,
                      double                     yMax,
                      const wxColour&            col,
                      double                     penW = 1.8,
                      bool                       logX = false,
                      bool                       logY = false) const
    {
        const std::size_t n = std::min(xs.size(), ys.size());
        if (n < 2) return;
        const double lx0 = logX ? std::log10(std::max(1e-9, xMin)) : xMin;
        const double lx1 = logX ? std::log10(std::max(1e-9, xMax)) : xMax;
        const double ly0 = logY ? std::log10(std::max(1e-9, yMin)) : yMin;
        const double ly1 = logY ? std::log10(std::max(1e-9, yMax)) : yMax;
        const double dx  = std::max(1e-9, lx1 - lx0);
        const double dy  = std::max(1e-9, ly1 - ly0);

        wxGraphicsPath path = gc->CreatePath();
        bool started = false;
        for (std::size_t i = 0; i < n; ++i)
        {
            const double xv = logX ? std::log10(std::max(1e-9, xs[i])) : xs[i];
            const double yv = logY ? std::log10(std::max(1e-9, ys[i])) : ys[i];
            const double px = inR.x + std::clamp((xv - lx0) / dx, 0.0, 1.0) * inR.w;
            const double py = inR.y + (1.0 - std::clamp((yv - ly0) / dy, 0.0, 1.0)) * inR.h;
            if (!started) { path.MoveToPoint(px, py); started = true; }
            else          { path.AddLineToPoint(px, py); }
        }
        gc->SetPen(wxPen(col, static_cast<int>(std::round(penW))));
        gc->StrokePath(path);
    }

    void drawHeatmapInRect(const wxDC&                   dc,
                           wxGraphicsContext*            gc,
                           const PlotRect&               r,
                           const sim::HeatmapGrid2D&     hm,
                           const std::vector<sim::HotspotMarker>& spots,
                           const MacThemePalette&        pal) const
    {
        if (hm.nx <= 0 || hm.ny <= 0 || static_cast<int>(hm.values.size()) != hm.nx * hm.ny)
            return;
        gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL), pal.textSecondary);
        double minW, maxW, unitW, textH;
        gc->GetTextExtent(Wx(Fmt(hm.min_val, 1)), &minW, &textH);
        gc->GetTextExtent(Wx(Fmt(hm.max_val, 1)), &maxW, &textH);
        gc->GetTextExtent(Wx(hm.unit), &unitW, &textH);
        const double barReserve = std::max({minW, maxW, unitW, 40.0}) + 36.0;
        const double availW = std::max(40.0, r.w - 28.0 - barReserve);
        const double availH = std::max(40.0, r.h - 46.0);
        const double bW = std::max(1.0, hm.max_x_mm - hm.min_x_mm);
        const double bH = std::max(1.0, hm.max_y_mm - hm.min_y_mm);
        const double sc = std::min(availW / bW, availH / bH);
        const double drawW = bW * sc;
        const double drawH = bH * sc;
        const double ox = r.x + 14.0 + 0.5 * (availW - drawW);
        const double oy = r.y + 32.0 + 0.5 * (availH - drawH);

        // Board backdrop
        gc->SetBrush(wxBrush(m_dark ? wxColour(24, 34, 44) : wxColour(232, 238, 246)));
        gc->SetPen(wxPen(pal.hairline, 1));
        gc->DrawRectangle(ox, oy, drawW, drawH);

        // Render nx*ny heatmap into a tiny wxImage pixel buffer and blit via single gc->DrawBitmap
        // instead of 10,000+ per-cell GDI+ SetBrush/DrawRectangle calls during window resize!
        const double vSpan = std::max(1e-6, hm.max_val - hm.min_val);
        wxImage      img(hm.nx, hm.ny, false);
        img.InitAlpha();
        unsigned char* rgb   = img.GetData();
        unsigned char* alpha = img.GetAlpha();
        const wxColour backdrop = m_dark ? wxColour(24, 34, 44) : wxColour(232, 238, 246);
        for (int hy = 0; hy < hm.ny; ++hy)
        {
            for (int hx = 0; hx < hm.nx; ++hx)
            {
                const std::size_t idx = static_cast<std::size_t>(hy * hm.nx + hx);
                const std::size_t p3  = idx * 3u;
                if (idx < hm.mask.size() && hm.mask[idx] == 0)
                {
                    rgb[p3 + 0] = backdrop.Red();
                    rgb[p3 + 1] = backdrop.Green();
                    rgb[p3 + 2] = backdrop.Blue();
                    alpha[idx]  = 0;
                    continue;
                }
                const double t = (hm.values[idx] - hm.min_val) / vSpan;
                double cr = 0, cg = 0, cb = 0, ca = 0;
                sim::SampleColormapRgba(hm.colormap, t, 0.92, cr, cg, cb, ca);
                rgb[p3 + 0] = static_cast<unsigned char>(std::clamp(cr * 255.0, 0.0, 255.0));
                rgb[p3 + 1] = static_cast<unsigned char>(std::clamp(cg * 255.0, 0.0, 255.0));
                rgb[p3 + 2] = static_cast<unsigned char>(std::clamp(cb * 255.0, 0.0, 255.0));
                alpha[idx]  = static_cast<unsigned char>(std::clamp(ca * 255.0, 0.0, 255.0));
            }
        }
        wxBitmap hmBmp(img);
        if (hmBmp.IsOk())
        {
            gc->DrawBitmap(hmBmp, ox, oy, drawW, drawH);
        }

        // Hotspot callout rings
        for (const auto& hs : spots)
        {
            const double px = ox + (hs.x_mm - hm.min_x_mm) * sc;
            const double py = oy + (hs.y_mm - hm.min_y_mm) * sc;
            if (px < ox || px > ox + drawW || py < oy || py > oy + drawH) continue;
            const wxColour hc = (hs.severity == "error") ? wxColour(255, 76, 76) : wxColour(255, 212, 64);
            gc->SetPen(wxPen(hc, 2));
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->DrawEllipse(px - 6.0, py - 6.0, 12.0, 12.0);
        }

        // Colorbar
        const double bx = r.x + r.w - barReserve + 6.0;
        const double by = r.y + FromDIP(LixteenScaleUiDip(34)) + textH;
        const double bh = std::max(1.0, r.y + r.h - by - textH - 4.0);
        const double bw = 14.0;
        gc->SetPen(*wxTRANSPARENT_PEN);
        for (int k = 0; k < 40; ++k)
        {
            const double t = 1.0 - (k / 39.0);
            double cr = 0, cg = 0, cb = 0, ca = 0;
            sim::SampleColormapRgba(hm.colormap, t, 1.0, cr, cg, cb, ca);
            gc->SetBrush(wxBrush(wxColour(static_cast<unsigned char>(cr * 255.0),
                                          static_cast<unsigned char>(cg * 255.0),
                                          static_cast<unsigned char>(cb * 255.0))));
            gc->DrawRectangle(bx, by + k * (bh / 40.0), bw, (bh / 40.0) + 1.0);
        }
        gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL), pal.textSecondary);
        gc->DrawText(Wx(hm.unit), bx, by - textH - 6.0);
        gc->DrawText(Wx(Fmt(hm.max_val, 1)), bx + bw + 4.0, by - 4.0);
        gc->DrawText(Wx(Fmt(0.5 * (hm.min_val + hm.max_val), 1)), bx + bw + 4.0, by + 0.5 * bh - 6.0);
        gc->DrawText(Wx(Fmt(hm.min_val, 1)), bx + bw + 4.0, by + bh - 10.0);
    }

    void drawSiTab(const wxDC& dc, wxGraphicsContext* gc, double W, double H, const MacThemePalette& pal) const
    {
        const double gap = 10.0;
        const double cw  = 0.5 * (W - gap);
        const double ch  = 0.5 * (H - gap);
        PlotRect r0{0, 0, cw, ch};
        PlotRect r1{cw + gap, 0, cw, ch};
        PlotRect r2{0, ch + gap, cw, ch};
        PlotRect r3{cw + gap, ch + gap, cw, ch};

        drawPanelBox(dc, gc, r0, "TDR 阻抗剖面 Z_TDR(mm) · Ngspice 瞬态仿真", pal);
        drawPanelBox(dc, gc, r1, "PRBS 眼图 (Eye Diagram) · Ngspice 瞬态仿真", pal);
        drawPanelBox(dc, gc, r2, "宽带插损 S21 / 回损 S11 (dB vs GHz)", pal);
        drawPanelBox(dc, gc, r3, "近端 NEXT / 远端 FEXT 串扰与通道诊断", pal);

        if (!m_si || !m_si->ok) return;

        // 1. TDR plot
        {
            PlotRect in = graphArea(r0);
            const double xMax = std::max(10.0, m_si->total_length_mm * 1.25);
            const double yMin = std::max(10.0, std::floor((std::min(35.0, m_si->tdr_z_min_ohm) - 5.0) / 5.0) * 5.0);
            const double yMax = std::min(160.0, std::ceil((std::max(70.0, m_si->tdr_z_max_ohm) + 8.0) / 5.0) * 5.0);
            drawGridAxes(dc, gc, in, 0.0, xMax, yMin, yMax, "mm", "Ω", pal);
            // 50 Ohm +/-10% reference band
            const double y45 = in.y + (1.0 - std::clamp((45.0 - yMin) / (yMax - yMin), 0.0, 1.0)) * in.h;
            const double y55 = in.y + (1.0 - std::clamp((55.0 - yMin) / (yMax - yMin), 0.0, 1.0)) * in.h;
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->SetBrush(wxBrush(wxColour(48, 209, 88, m_dark ? 32 : 42)));
            gc->DrawRectangle(in.x, y55, in.w, std::max(2.0, y45 - y55));
            drawPolyline(gc, in, m_si->tdr_distance_mm, m_si->tdr_z_ohm, 0.0, xMax, yMin, yMax, wxColour(56, 189, 248), 2.0);
        }

        // 2. Eye Diagram
        {
            PlotRect in = graphArea(r1);
            const double xMax = std::max(100.0, 2.0 * m_si->ui_ps);
            double yMax = 1.2;
            for (const auto& tr : m_si->eye_voltage_v)
                for (double v : tr) yMax = std::max(yMax, v * 1.15);
            drawGridAxes(dc, gc, in, 0.0, xMax, -0.1, yMax, "ps", "V", pal);
            const wxColour eyeCol = m_dark ? wxColour(52, 211, 153, 185) : wxColour(16, 145, 95, 185);
            for (std::size_t i = 0; i < m_si->eye_time_ps.size(); ++i)
            {
                drawPolyline(gc, in, m_si->eye_time_ps[i], m_si->eye_voltage_v[i], 0.0, xMax, -0.1, yMax, eyeCol, 1.3);
            }
            gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD), pal.accentAmber);
            gc->DrawText(Wx("Eye H=" + Fmt(m_si->eye_height_mv, 0) + "mV · W=" + Fmt(m_si->eye_width_ui, 2) +
                            "UI · Jitter=" + Fmt(m_si->jitter_pp_ps, 1) + "ps"),
                         in.x + 4.0, in.y + 4.0);
        }

        // 3. S21 & S11
        {
            PlotRect in = graphArea(r2);
            const double xMax = m_si->freqs_ghz.empty() ? 10.0 : m_si->freqs_ghz.back();
            drawGridAxes(dc, gc, in, 0.0, xMax, -40.0, 0.0, "GHz", "dB", pal);
            drawPolyline(gc, in, m_si->freqs_ghz, m_si->s21_db, 0.0, xMax, -40.0, 0.0, wxColour(52, 211, 153), 2.0);
            drawPolyline(gc, in, m_si->freqs_ghz, m_si->s11_db, 0.0, xMax, -40.0, 0.0, wxColour(251, 146, 60), 1.8);
            const wxString s21Txt = Wx("S21 (BW-3dB=" + Fmt(m_si->bw_3db_ghz, 2) + "GHz)");
            const wxString s11Txt = Wx("S11 (Max=" + Fmt(m_si->worst_s11_inband_db, 1) + "dB)");
            gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD), wxColour(52, 211, 153));
            double s21W = 140.0, s21H = 12.0;
            gc->GetTextExtent(s21Txt, &s21W, &s21H);
            gc->DrawText(s21Txt, in.x + 6.0, in.y + 4.0);
            gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD), wxColour(251, 146, 60));
            gc->DrawText(s11Txt, in.x + 6.0 + s21W + 18.0, in.y + 4.0);
        }

        // 4. Crosstalk & Diagnostics
        {
            if (!m_si->xtalk_time_ps.empty())
            {
                PlotRect in = graphArea(r3);
                const double xMax = m_si->xtalk_time_ps.back();
                double pk = 20.0;
                for (double v : m_si->xtalk_time_ps.empty() ? std::vector<double>{} : m_si->next_mv) pk = std::max(pk, std::abs(v) * 1.25);
                for (double v : m_si->fext_mv) pk = std::max(pk, std::abs(v) * 1.25);
                drawGridAxes(dc, gc, in, 0.0, xMax, -pk, pk, "ps", "mV", pal);
                drawPolyline(gc, in, m_si->xtalk_time_ps, m_si->next_mv, 0.0, xMax, -pk, pk, wxColour(248, 113, 113), 1.8);
                drawPolyline(gc, in, m_si->xtalk_time_ps, m_si->fext_mv, 0.0, xMax, -pk, pk, wxColour(167, 139, 250), 1.8);
                gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD), wxColour(248, 113, 113));
                gc->DrawText(Wx("NEXT=" + Fmt(m_si->next_peak_pct, 2) + "% · FEXT=" + Fmt(m_si->fext_peak_pct, 2) + "%"),
                             in.x + 6.0, in.y + 4.0);
            }
            else
            {
                gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_NORMAL), pal.textSecondary);
                double ty = r3.y + 42.0;
                gc->DrawText(Wx("并行耦合攻击网络：无显著近距并行走线（NEXT/FEXT < 0.5%）"), r3.x + 16.0, ty); ty += 22.0;
                gc->DrawText(Wx("走线总长：" + Fmt(m_si->total_length_mm, 2) + " mm · 传播延迟：" + Fmt(m_si->total_delay_ps, 1) + " ps"), r3.x + 16.0, ty); ty += 22.0;
                gc->DrawText(Wx("换层过孔数：" + std::to_string(m_si->via_count) + " · 最大残桩 Stub：" + Fmt(m_si->max_via_stub_mm, 3) + " mm"), r3.x + 16.0, ty); ty += 22.0;
                if (m_si->predicted_stub_notch_ghz > 0.1)
                {
                    gc->DrawText(Wx("预计过孔 Stub 1/4 波长谐振陷波：" + Fmt(m_si->predicted_stub_notch_ghz, 2) + " GHz"), r3.x + 16.0, ty); ty += 22.0;
                }
                gc->DrawText(Wx("参考平面跨分割路段：" + std::to_string(m_si->plane_split_count) + " 处"), r3.x + 16.0, ty);
            }
        }
    }

    void drawPiTab(const wxDC& dc, wxGraphicsContext* gc, double W, double H, const MacThemePalette& pal) const
    {
        const double gap = 10.0;
        const double cw  = 0.5 * (W - gap);
        PlotRect rL{0, 0, cw, H};
        PlotRect rR{cw + gap, 0, cw, H};
        drawPanelBox(dc, gc, rL, "DCIR 直流压降伪彩云图 (CSR 2.5D FVM · α=0.00393/K)", pal);
        drawPanelBox(dc, gc, rR, "AC PDN 阻抗曲线 |Z_PDN(f)| vs 目标阻抗红线 (Ngspice)", pal);

        if (!m_pi || !m_pi->ok) return;

        drawHeatmapInRect(dc, gc, rL, m_pi->ir_drop_heatmap_mv, m_pi->pcb_overlay.hotspots, pal);

        PlotRect in = graphArea(rR, 48.0);
        const double fMin = m_pi->pdn_freqs_hz.empty() ? 1e4 : m_pi->pdn_freqs_hz.front();
        const double fMax = m_pi->pdn_freqs_hz.empty() ? 1e9 : m_pi->pdn_freqs_hz.back();
        const double zMin = 1e-3;
        double zMax = std::max(1.0, m_pi->z_target_ohm * 6.0);
        for (double z : m_pi->pdn_z_ohm) zMax = std::max(zMax, z * 1.5);
        zMax = std::min(100.0, zMax);
        drawGridAxes(dc, gc, in, fMin * 1e-6, fMax * 1e-6, zMin, zMax, "MHz", "Ω", pal, true, true);

        // Target impedance red dashed line
        const double ly0 = std::log10(zMin), ly1 = std::log10(zMax);
        const double yTgt = in.y + (1.0 - std::clamp((std::log10(std::max(zMin, m_pi->z_target_ohm)) - ly0) / (ly1 - ly0), 0.0, 1.0)) * in.h;
        wxPen redDash(wxColour(248, 81, 73), 2, wxPENSTYLE_LONG_DASH);
        gc->SetPen(redDash);
        gc->StrokeLine(in.x, yTgt, in.x + in.w, yTgt);
        gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD), wxColour(248, 81, 73));
        gc->DrawText(Wx("Z_target = " + Fmt(m_pi->z_target_ohm * 1000.0, 1) + " mΩ"), in.x + 8.0, yTgt - 15.0);

        drawPolyline(gc, in, m_pi->pdn_freqs_hz, m_pi->pdn_z_ohm, fMin, fMax, zMin, zMax, wxColour(56, 189, 248), 2.2, true, true);

        gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL), pal.textSecondary);
        const double fy = rR.y + rR.h - 42.0;
        gc->DrawText(Wx("最大压降: " + Fmt(m_pi->max_ir_drop_mv, 2) + " mV (" + Fmt(m_pi->max_ir_drop_pct, 2) +
                        "%) · 等效 Rdc: " + Fmt(m_pi->effective_dc_r_mohm, 2) + " mΩ · 过孔过载: " +
                        std::to_string(m_pi->overloaded_via_count) + " 颗"),
                     rR.x + 14.0, fy);
        gc->DrawText(Wx("PDN 峰值: " + Fmt(m_pi->z_peak_ohm * 1000.0, 1) + " mΩ @ " + Fmt(m_pi->z_peak_freq_mhz, 2) +
                        " MHz · 平面电容: " + Fmt(m_pi->plane_cap_nf, 2) + " nF · 去耦电容: " +
                        std::to_string(m_pi->decap_count) + " 颗"),
                     rR.x + 14.0, fy + 18.0);
    }

    void drawThermalTab(const wxDC& dc, wxGraphicsContext* gc, double W, double H, const MacThemePalette& pal) const
    {
        const double gap = 10.0;
        const double cw  = 0.5 * (W - gap);
        PlotRect rL{0, 0, cw, H};
        PlotRect rR{cw + gap, 0, cw, H};
        const auto revision = m_th && m_th->ok ? " · v" + std::to_string(m_thermalRevision) : "";
        drawPanelBox(dc, gc, rL, "板面温度 (F.Cu · °C)" + revision, pal);
        drawPanelBox(dc, gc, rR, "温升曲线与结温预警" + revision, pal);

        if (!m_th || !m_th->ok) return;

        drawHeatmapInRect(dc, gc, rL, m_th->top_temp_heatmap_c, m_th->pcb_overlay.hotspots, pal);

        PlotRect in = graphArea(rR);
        in.h = std::min(in.h, H * 0.42);
        const double tEnd = m_th->transient_time_s.empty() ? 180.0 : m_th->transient_time_s.back();
        const double yMin = std::floor(m_th->ambient_temp_c);
        const double yMax = std::ceil(std::max(m_th->ambient_temp_c + 15.0, m_th->max_board_temp_c + 8.0));
        drawGridAxes(dc, gc, in, 0.0, tEnd, yMin, yMax, "s", "°C", pal);
        drawPolyline(gc, in, m_th->transient_time_s, m_th->transient_tmax_c, 0.0, tEnd, yMin, yMax, wxColour(251, 113, 133), 2.2);
        drawPolyline(gc, in, m_th->transient_time_s, m_th->transient_tavg_c, 0.0, tEnd, yMin, yMax, wxColour(251, 191, 36), 1.8);

        // Junction temperature table + Honest Power Provenance Callout
        // Leave the same space as drawGridAxes for the time-axis ticks,
        // including their descenders at the current UI scale.
        auto textHeight = [&]() {
            double width = 0, height = 0;
            gc->GetTextExtent(Wx("温度 0.0 s"), &width, &height);
            return std::ceil(height);
        };
        const double gapY = FromDIP(LixteenScaleUiDip(4));
        double ty = in.y + in.h + FromDIP(LixteenScaleUiDip(14)) + textHeight() / 2 + gapY;
        if (m_th->pcb_overlay.uses_assumed_power)
        {
            gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD), pal.accentAmber);
            gc->DrawText(Wx(kThermalHeuristicProvenanceLabel), rR.x + 14.0, ty);
        }
        else
        {
            const wxColour okCol = m_dark ? wxColour(74, 222, 128) : wxColour(22, 163, 74);
            gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD), okCol);
            gc->DrawText(Wx("[实测功耗输入 · 总功耗 " + Fmt(m_th->total_power_w, 2) + "W 已载入求解]"), rR.x + 14.0, ty);
        }
        ty += textHeight() + gapY;
        gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD), pal.textPrimary);
        gc->DrawText(Wx("核心热源结温清单 (总功耗 " + Fmt(m_th->total_power_w, 2) + "W · 能量守恒误差 " +
                        Fmt(m_th->energy_balance_err_pct, 3) + "%)"),
                     rR.x + 14.0, ty);
        ty += textHeight() + gapY;
        int shown = 0;
        for (const auto& cr : m_th->component_reports)
        {
            if (shown >= 6 || ty + 18.0 > rR.y + rR.h) break;
            const wxColour col = cr.over_temp ? wxColour(248, 81, 73) : pal.textPrimary;
            gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, cr.over_temp ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL), col);
            const wxString left = Wx(cr.ref + "  " + Fmt(cr.power_w, 2) + " W  板温 " +
                                     Fmt(cr.t_board_c, 1) + " °C");
            const wxString right = Wx("结温 " + Fmt(cr.t_junction_c, 1) + " °C  限值 " +
                                      Fmt(cr.tj_max_c, 0) + " °C");
            double width = 0, height = 0;
            gc->GetTextExtent(left + "   " + right, &width, &height);
            const double row = std::max(19.0, std::ceil(height) + 3.0);
            const bool wrap = width > rR.w - 32.0;
            if (ty + row * (wrap ? 2 : 1) > rR.y + rR.h) break;
            gc->DrawText(wrap ? left : left + "   " + right, rR.x + 16.0, ty);
            ty += row;
            if (wrap)
            {
                gc->DrawText(right, rR.x + 16.0, ty);
                ty += row;
            }
            ++shown;
        }
    }

    void drawRfTab(const wxDC& dc, wxGraphicsContext* gc, double W, double H, const MacThemePalette& pal) const
    {
        const double gap = 10.0;
        const double cw  = 0.5 * (W - gap);
        const double ch  = 0.5 * (H - gap);
        PlotRect r0{0, 0, cw, ch};
        PlotRect r1{cw + gap, 0, cw, ch};
        PlotRect r2{0, ch + gap, cw, ch};
        PlotRect r3{cw + gap, ch + gap, cw, ch};

        drawPanelBox(dc, gc, r0, "回波损耗 S11 (dB) · 3D Yee Maxwell FDTD", pal);
        drawPanelBox(dc, gc, r1, "复数输入阻抗史密斯圆图 (Smith Chart)", pal);
        drawPanelBox(dc, gc, r2, "2D E面 / H面 远场辐射方向图 (dBi)", pal);
        drawPanelBox(dc, gc, r3,
                     (m_rf && m_rf->ok && m_rf->pcb_overlay.uses_template_geometry)
                         ? std::string("天线近场 |E| 分布 · 模板参考几何")
                         : std::string("天线近场 |E| 伪彩分布与辐射效率"),
                     pal);

        if (!m_rf || !m_rf->ok) return;

        // 1. S11(dB)
        {
            PlotRect in = graphArea(r0);
            const double f0 = m_rf->freqs_ghz.empty() ? 1.5 : m_rf->freqs_ghz.front();
            const double f1 = m_rf->freqs_ghz.empty() ? 3.5 : m_rf->freqs_ghz.back();
            drawGridAxes(dc, gc, in, f0, f1, -30.0, 0.0, "GHz", "dB", pal);
            // -10 dB line
            const double y10 = in.y + (1.0 - ((-10.0 - (-30.0)) / 30.0)) * in.h;
            gc->SetPen(wxPen(wxColour(248, 81, 73), 1, wxPENSTYLE_LONG_DASH));
            gc->StrokeLine(in.x, y10, in.x + in.w, y10);
            drawPolyline(gc, in, m_rf->freqs_ghz, m_rf->s11_db, f0, f1, -30.0, 0.0, wxColour(56, 189, 248), 2.2);
            gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD), pal.accentAmber);
            gc->DrawText(Wx("f0=" + Fmt(m_rf->resonant_freq_ghz, 3) + "GHz · Min S11=" + Fmt(m_rf->min_s11_db, 1) +
                            "dB · VSWR=" + Fmt(m_rf->min_vswr, 2)),
                         in.x + 6.0, in.y + 4.0);
            if (m_rf->pcb_overlay.uses_template_geometry)
            {
                gc->DrawText(Wx(kRfTemplateProvenanceLabel), in.x + 6.0, in.y + 20.0);
            }
        }

        // 2. Real Smith Chart
        {
            const double rad = std::min(r1.w - 50.0, r1.h - 54.0) * 0.46;
            const double cx  = r1.x + 0.5 * r1.w;
            const double cy  = r1.y + 32.0 + 0.5 * (r1.h - 42.0);
            const wxColour gCol = m_dark ? wxColour(56, 68, 88) : wxColour(198, 208, 224);
            gc->SetPen(wxPen(gCol, 1));
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->DrawEllipse(cx - rad, cy - rad, 2.0 * rad, 2.0 * rad);
            gc->StrokeLine(cx - rad, cy, cx + rad, cy);
            // Constant resistance circles r = 0.5, 1.0, 2.0
            for (double rv : {0.5, 1.0, 2.0})
            {
                const double cr = rad / (1.0 + rv);
                const double ccx = cx + (rv / (1.0 + rv)) * rad;
                gc->DrawEllipse(ccx - cr, cy - cr, 2.0 * cr, 2.0 * cr);
            }
            if (m_rf->gamma_smith.size() >= 2)
            {
                wxGraphicsPath sp = gc->CreatePath();
                for (std::size_t i = 0; i < m_rf->gamma_smith.size(); ++i)
                {
                    const double px = cx + std::clamp(m_rf->gamma_smith[i].real(), -1.0, 1.0) * rad;
                    const double py = cy - std::clamp(m_rf->gamma_smith[i].imag(), -1.0, 1.0) * rad;
                    if (i == 0) sp.MoveToPoint(px, py);
                    else        sp.AddLineToPoint(px, py);
                }
                gc->SetPen(wxPen(wxColour(52, 211, 153), 2));
                gc->StrokePath(sp);
            }
            gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL), pal.textSecondary);
            gc->DrawText(Wx("Z(f0)=" + Fmt(m_rf->z_at_resonance_r, 1) + (m_rf->z_at_resonance_x >= 0 ? "+j" : "-j") +
                            Fmt(std::abs(m_rf->z_at_resonance_x), 1) + "Ω"),
                         r1.x + 12.0, r1.y + r1.h - 20.0);
        }

        // 3. Polar 2D E-Plane & H-Plane Pattern
        {
            const double rad = std::min(r2.w - 50.0, r2.h - 54.0) * 0.45;
            const double cx  = r2.x + 0.5 * r2.w;
            const double cy  = r2.y + 32.0 + 0.5 * (r2.h - 42.0);
            const wxColour gCol = m_dark ? wxColour(52, 64, 82) : wxColour(200, 210, 224);
            gc->SetPen(wxPen(gCol, 1));
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            for (double rf : {0.33, 0.66, 1.0})
                gc->DrawEllipse(cx - rad * rf, cy - rad * rf, 2.0 * rad * rf, 2.0 * rad * rf);
            gc->StrokeLine(cx - rad, cy, cx + rad, cy);
            gc->StrokeLine(cx, cy - rad, cx, cy + rad);

            auto plotPolar = [&](const std::vector<double>& gains, const wxColour& col)
            {
                if (gains.size() != m_rf->pattern_angles_deg.size() || gains.size() < 2) return;
                const double gMax = std::max(3.0, m_rf->peak_directivity_dbi + 1.0);
                const double gMin = gMax - 24.0;
                wxGraphicsPath p = gc->CreatePath();
                for (std::size_t i = 0; i < gains.size(); ++i)
                {
                    const double norm = std::clamp((gains[i] - gMin) / (gMax - gMin), 0.05, 1.0);
                    const double ang  = (m_rf->pattern_angles_deg[i] - 90.0) * (kPi / 180.0);
                    const double px   = cx + norm * rad * std::cos(ang);
                    const double py   = cy + norm * rad * std::sin(ang);
                    if (i == 0) p.MoveToPoint(px, py);
                    else        p.AddLineToPoint(px, py);
                }
                gc->SetPen(wxPen(col, 2));
                gc->StrokePath(p);
            };
            plotPolar(m_rf->e_plane_gain_dbi, wxColour(56, 189, 248));
            plotPolar(m_rf->h_plane_gain_dbi, wxColour(251, 146, 60));
            gc->SetFont(makeCanvasFont(dc, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD), wxColour(56, 189, 248));
            gc->DrawText(Wx("E面(蓝) · H面(橙) · Gain=" + Fmt(m_rf->peak_gain_dbi, 2) + "dBi · η=" +
                            Fmt(m_rf->radiation_efficiency_pct, 1) + "%"),
                         r2.x + 12.0, r2.y + r2.h - 20.0);
        }

        // 4. Near-field |E| Heatmap
        drawHeatmapInRect(dc, gc, r3, m_rf->efield_heatmap_vm, m_rf->pcb_overlay.hotspots, pal);
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(m_dark);
        dc.SetBackground(wxBrush(pal.surfaceBg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        const wxSize sz = GetClientSize();
        const double W  = static_cast<double>(sz.GetWidth());
        const double H  = static_cast<double>(sz.GetHeight());
        if (W < 60.0 || H < 60.0) return;

        switch (m_tab)
        {
        case 0: drawSiTab(dc, gc.get(), W, H, pal); break;
        case 1: drawPiTab(dc, gc.get(), W, H, pal); break;
        case 2: drawThermalTab(dc, gc.get(), W, H, pal); break;
        case 3: drawRfTab(dc, gc.get(), W, H, pal); break;
        default: break;
        }
    }

    bool                             m_dark = true;
    int                              m_tab  = 0;
    const sim::SiAnalysisResult*      m_si   = nullptr;
    const sim::PiAnalysisResult*      m_pi   = nullptr;
    const sim::ThermalAnalysisResult* m_th   = nullptr;
    const sim::RfAntennaResult*       m_rf   = nullptr;
};

// ============================================================================
// LIXTEEN_MULTIPHYSICS_SIM_DIALOG Implementation
// ============================================================================

LIXTEEN_MULTIPHYSICS_SIM_DIALOG::LIXTEEN_MULTIPHYSICS_SIM_DIALOG(
        wxWindow*                    aParent,
        LIXTEEN_WORKBENCH_HOST*      aHost,
        const sim::SimBoardSnapshot& aSnapshot,
        int                          aInitialTab) :
        wxDialog(aParent,
                 wxID_ANY,
                 Wx("Lixteen 多物理场真实仿真工作室 (SI / PI / 热 / RF)"),
                 wxDefaultPosition,
                 wxSize(1080, 740),
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
        m_host(aHost),
        m_snapshot(aSnapshot),
        m_dark(aHost ? aHost->GetUiPreferences().dark_ui : true),
        m_activeTab(std::clamp(aInitialTab, 0, 3))
{
    m_snapshot.NormalizeStackupAndIndices();
    SetMinSize(FromDIP(wxSize(920, 640)));

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Header row
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
    auto* titleCol = new wxBoxSizer(wxVERTICAL);
    m_titleLbl = new wxStaticText(this, wxID_ANY, Wx("PCB 多物理场真实仿真工作室"));
    LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE, wxFONTWEIGHT_BOLD);
    m_subLbl = new wxStaticText(
        this, wxID_ANY,
        Wx(std::to_string(m_snapshot.stackup.copper_layer_count) + " 层板叠构 · " +
           std::to_string(m_snapshot.tracks.size()) + " 段走线 · " +
           std::to_string(m_snapshot.vias.size()) + " 颗过孔 · " +
           std::to_string(m_snapshot.zones.size()) + " 块真实覆铜多边形"));
    LixteenSetWindowFontRole(m_subLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    titleCol->Add(m_titleLbl, 0, wxBOTTOM, FromDIP(2));
    titleCol->Add(m_subLbl, 0);
    hdrRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL);

    m_engineBadge = new MacStatusBadge(this, Wx("真实求解器就绪"), MacBadgeTone::Accent, true);
    hdrRow->Add(m_engineBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(16));

    // Domain switcher segmented control
    m_domainSeg = new MacSegmentedControl(this, wxID_ANY, {
        {MacIconId::DiffPair,    Wx("高速 SI 信号"),    Wx("Ngspice 瞬态 TDR / 眼图 / NEXT-FEXT / S21")},
        {MacIconId::CopperZone,  Wx("PI 电源完整性"),   Wx("CSR 稀疏矩阵 DCIR 压降 + Ngspice AC PDN")},
        {MacIconId::RuleCheck,   Wx("3D 热仿真"),      Wx("分层各向异性 FVM 稳态/瞬态 + CalculiX")},
        {MacIconId::HighlightNet, Wx("RF 天线全波"),    Wx("3D Yee 网格 Maxwell FDTD + openEMS")},
    });
    m_domainSeg->SetSegmentMetricsDip(130, 32);
    m_domainSeg->SetSelectedIndex(m_activeTab);
    m_domainSeg->SetOnChanged([this](int idx) { SelectDomainTab(idx); });
    root->Add(m_domainSeg, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    // Parameter bar card
    m_paramCard = new MacCardPanel(this, 10);
    auto* paramWrap = new wxBoxSizer(wxVERTICAL);

    auto addField = [&](wxWindow* parent, wxBoxSizer* row, const std::string& lbl, const std::string& defVal, int wDip) -> wxTextCtrl*
    {
        auto* st = new wxStaticText(parent, wxID_ANY, Wx(lbl));
        LixteenSetWindowFontRole(st, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        row->Add(st, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        auto* tc = new wxTextCtrl(parent, wxID_ANY, Wx(defVal), wxDefaultPosition, FromDIP(wxSize(wDip, 26)));
        LixteenSetWindowFontRole(tc, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        row->Add(tc, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
        return tc;
    };

    // SI parameter pane
    m_siPane = new wxPanel(m_paramCard);
    {
        auto* r = new wxBoxSizer(wxHORIZONTAL);
        m_siNetCtrl     = addField(m_siPane, r, "目标网络:", PickDefaultNet(m_snapshot, false), 120);
        m_siRateCtrl    = addField(m_siPane, r, "速率(Gbps):", "1.25", 64);
        m_siRiseCtrl    = addField(m_siPane, r, "上升沿(ps):", "75", 56);
        m_siTermCtrl    = addField(m_siPane, r, "端接(Ω):", "50", 52);
        m_siExtPathCtrl = addField(m_siPane, r, "IBIS/S2P:", "", 180);
        m_siPane->SetSizer(r);
    }
    paramWrap->Add(m_siPane, 0, wxEXPAND | wxALL, FromDIP(10));

    // PI parameter pane
    m_piPane = new wxPanel(m_paramCard);
    {
        auto* r = new wxBoxSizer(wxHORIZONTAL);
        m_piNetCtrl  = addField(m_piPane, r, "电源网络:", PickDefaultNet(m_snapshot, true), 110);
        m_piVoltCtrl = addField(m_piPane, r, "标称电压(V):", "3.3", 58);
        m_piCurrCtrl = addField(m_piPane, r, "总负载(A):", "2.0", 58);
        m_piTempCtrl = addField(m_piPane, r, "铜温(°C):", "55", 54);
        m_piRipCtrl  = addField(m_piPane, r, "纹波预算(%):", "5.0", 54);
        m_piPane->SetSizer(r);
    }
    paramWrap->Add(m_piPane, 0, wxEXPAND | wxALL, FromDIP(10));

    // Thermal parameter pane (includes measured total/IC power W and θJB/θJA override fields!)
    m_thPane = new wxPanel(m_paramCard);
    {
        auto* r = new wxBoxSizer(wxHORIZONTAL);
        m_thAmbCtrl = addField(m_thPane, r, "环温(°C):", "25", 48);
        auto* coolLbl = new wxStaticText(m_thPane, wxID_ANY, Wx("散热:"));
        LixteenSetWindowFontRole(coolLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        r->Add(coolLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
        m_thCoolSeg = new MacSegmentedControl(m_thPane, wxID_ANY, {
            {MacIconId::None, Wx("自然对流 10"), Wx("自然对流 h=10 W/(m²·K)")},
            {MacIconId::None, Wx("中等风冷 25"), Wx("强迫风冷 h=25 W/(m²·K)")},
            {MacIconId::None, Wx("强力风冷 50"), Wx("强风冷 h=50 W/(m²·K)")},
        });
        m_thCoolSeg->SetSegmentMetricsDip(88, 26);
        m_thCoolSeg->SetSelectedIndex(0);
        r->Add(m_thCoolSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
        m_thDurCtrl = addField(m_thPane, r, "时长(s):", "180", 52);

        auto* pwrOverrideCtrl = addField(m_thPane, r, "实测功耗(W):", "", 66);
        pwrOverrideCtrl->SetName(Wx(kThPowerOverrideCtrlName));
        pwrOverrideCtrl->SetHint(Wx("留空估算"));
        pwrOverrideCtrl->SetToolTip(Wx("输入实测总功耗/核心 IC 功耗 (W)；留空时使用默认假设功耗并标注 [估算值]"));

        auto* thetaOverrideCtrl = addField(m_thPane, r, "θJB(°C/W):", "", 56);
        thetaOverrideCtrl->SetName(Wx(kThThetaOverrideCtrlName));
        thetaOverrideCtrl->SetHint(Wx("默认18"));
        thetaOverrideCtrl->SetToolTip(Wx("可选：覆盖器件结板/结环热阻 θJB / θJA (°C/W)"));

        m_thPane->SetSizer(r);
    }
    paramWrap->Add(m_thPane, 0, wxEXPAND | wxALL, FromDIP(10));

    // RF parameter pane ("auto" real-board copper extraction as index 0 default!)
    m_rfPane = new wxPanel(m_paramCard);
    {
        auto* r = new wxBoxSizer(wxHORIZONTAL);
        m_rfNetCtrl = addField(m_rfPane, r, "天线网络:", PickDefaultRfNet(m_snapshot), 70);
        m_rfTopoSeg = new MacSegmentedControl(m_rfPane, wxID_ANY, {
            {MacIconId::None, Wx("实板自动"), Wx("实板走线自动提取（未检出时停止计算）")},
            {MacIconId::None, Wx("2.4G IFA"), Wx("2.45 GHz 倒 F 板载参考模板天线")},
            {MacIconId::None, Wx("蛇形单极"),  Wx("2.45 GHz 蛇形单极参考模板天线")},
            {MacIconId::None, Wx("微带贴片"),  Wx("微带矩形贴片参考模板天线")},
            {MacIconId::None, Wx("半波偶极"),  Wx("半波偶极子解析基准模板")},
        });
        m_rfTopoSeg->SetSegmentMetricsDip(62, 26);
        m_rfTopoSeg->SetSelectedIndex(0);
        r->Add(m_rfTopoSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_rfFminCtrl = addField(m_rfPane, r, "起频(GHz):", "1.8", 46);
        m_rfFmaxCtrl = addField(m_rfPane, r, "止频(GHz):", "3.2", 46);
        m_rfLenCtrl  = addField(m_rfPane, r, "臂长(mm):", "26.0", 48);
        m_rfPane->SetSizer(r);
    }
    paramWrap->Add(m_rfPane, 0, wxEXPAND | wxALL, FromDIP(10));

    m_paramCard->SetSizer(paramWrap);
    root->Add(m_paramCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // Main vector visualization area
    m_plotCard = new MacCardPanel(this, 10);
    auto* plotSizer = new wxBoxSizer(wxVERTICAL);
    m_plotCanvas = new SimPlotCanvas(m_plotCard);
    m_plotCanvas->SetActiveTab(m_activeTab);
    m_plotCanvas->SetResults(&m_siRes, &m_piRes, &m_thRes, &m_rfRes);
    plotSizer->Add(m_plotCanvas, 1, wxEXPAND | wxALL, FromDIP(8));
    m_plotCard->SetSizer(plotSizer);
    root->Add(m_plotCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // Footer bar: summary + actions
    auto* footRow = new wxBoxSizer(wxHORIZONTAL);
    m_summaryLbl = new wxStaticText(this, wxID_ANY, Wx("点击「运行真实求解」启动当前物理场计算。"),
                                    wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    m_summaryLbl->SetMinSize(wxSize(FromDIP(160), -1));
    footRow->Add(m_summaryLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

    m_runBtn     = new MacToolbarButton(this, wxID_ANY, Wx("运行真实求解"), MacIconId::AiSparkles, MacButtonVariant::PrimaryAccent);
    m_overlayBtn = new MacToolbarButton(this, wxID_ANY, Wx("叠加云图至 PCB"), MacIconId::LayersStack, MacButtonVariant::TintedAccent);
    m_clearOvBtn = new MacToolbarButton(this, wxID_ANY, Wx("清除叠加"), MacIconId::DeleteEraser, MacButtonVariant::Capsule);
    m_exportBtn  = new MacToolbarButton(this, wxID_ANY, Wx("导出求解器文件"), MacIconId::Save, MacButtonVariant::Capsule);
    m_closeBtn   = new MacToolbarButton(this, wxID_ANY, Wx("关闭"), MacIconId::None, MacButtonVariant::Capsule);

    footRow->Add(m_runBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    footRow->Add(m_overlayBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    footRow->Add(m_clearOvBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    footRow->Add(m_exportBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    footRow->Add(m_closeBtn, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(footRow, 0, wxEXPAND | wxALL, FromDIP(12));

    auto invalidate = [this](int domain) {
        if (domain == m_appliedOverlayDomain)
            ClearPcbOverlay();
        const std::string reason = "参数已修改，请重新计算。";
        switch (domain)
        {
        case 0: m_siRes = {}; m_siRes.error = reason; break;
        case 1: m_piRes = {}; m_piRes.error = reason; break;
        case 2: m_thRes = {}; m_thRes.error = reason; break;
        case 3: m_rfRes = {}; m_rfRes.error = reason; break;
        }
        if (domain == m_activeTab)
        {
            m_plotCanvas->Refresh(false);
            updateSummaryReadout();
        }
    };
    int domain = 0;
    for (auto* pane : {m_siPane, m_piPane, m_thPane, m_rfPane})
    {
        pane->Bind(wxEVT_TEXT, [invalidate, domain](wxCommandEvent& event) {
            invalidate(domain);
            event.Skip();
        });
        ++domain;
    }
    m_thCoolSeg->SetOnChanged([invalidate](int) { invalidate(2); });
    m_rfTopoSeg->SetOnChanged([invalidate](int) { invalidate(3); });
    m_runBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { (void)RunActiveDomainNow(); });
    m_overlayBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { (void)ApplyActiveOverlayToPcb(); });
    m_clearOvBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ClearPcbOverlay(); });
    m_exportBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { exportExternalSolverDeck(); });
    m_closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });

    SetSizer(root);
    rebuildParamVisibility();
    ApplyTheme(m_dark);
    Layout();
    CentreOnParent();
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::ApplyTheme(bool aDark)
{
    m_dark = aDark;
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetForegroundColour(pal.textPrimary);

    m_paramCard->SetCardColours(pal.cardBg, pal.hairline);
    m_plotCard->SetCardColours(pal.cardBg, pal.hairline);
    for (wxPanel* p : {m_siPane, m_piPane, m_thPane, m_rfPane})
    {
        if (p) p->SetBackgroundColour(pal.cardBg);
    }

    StyleTextsRecursive(this, pal);
    m_subLbl->SetForegroundColour(pal.textSecondary);
    m_summaryLbl->SetForegroundColour(pal.textSecondary);

    m_engineBadge->ApplyTheme(aDark);
    m_domainSeg->ApplyTheme(aDark);
    m_thCoolSeg->ApplyTheme(aDark);
    m_rfTopoSeg->ApplyTheme(aDark);
    m_plotCanvas->SetTheme(aDark);
    for (MacToolbarButton* b : {m_runBtn, m_overlayBtn, m_clearOvBtn, m_exportBtn, m_closeBtn})
    {
        if (b) b->ApplyTheme(aDark);
    }

    ApplyMacWindowTitlebarTheme(this, aDark);
    SyncWindowSubtreeExplorerTheme(this, aDark);
    LixteenApplyUiFontToWindowTree(this);
    LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE, wxFONTWEIGHT_BOLD);
    LixteenSetWindowFontRole(m_subLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    LixteenSetWindowFontRole(m_summaryLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    LixteenApplyWindowChromeTheme(this);
    Refresh(true);
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::SelectDomainTab(int aTabIndex)
{
    m_activeTab = std::clamp(aTabIndex, 0, 3);
    if (m_domainSeg && m_domainSeg->GetSelectedIndex() != m_activeTab)
    {
        m_domainSeg->SetSelectedIndex(m_activeTab);
    }
    rebuildParamVisibility();
    m_plotCanvas->SetActiveTab(m_activeTab);
    updateSummaryReadout();
    Layout();
    Refresh(false);
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::rebuildParamVisibility()
{
    m_siPane->Show(m_activeTab == 0);
    m_piPane->Show(m_activeTab == 1);
    m_thPane->Show(m_activeTab == 2);
    m_rfPane->Show(m_activeTab == 3);
    m_paramCard->Layout();
}

bool LIXTEEN_MULTIPHYSICS_SIM_DIALOG::RunActiveDomainNow()
{
    wxBusyCursor wait;
    switch (m_activeTab)
    {
    case 0: runSi(); return m_siRes.ok;
    case 1: runPi(); return m_piRes.ok;
    case 2: runThermal(); return m_thRes.ok;
    case 3: runRf(); return m_rfRes.ok;
    default: return false;
    }
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::runSi()
{
    sim::SiAnalysisRequest req;
    req.target_net        = Utf8(m_siNetCtrl->GetValue());
    auto readNumber = [](wxTextCtrl* ctrl, double lo, double hi, double& value) {
        wxString text = ctrl->GetValue();
        return text.Trim().Trim(false).ToCDouble(&value) && std::isfinite(value)
               && value >= lo && value <= hi;
    };
    if (!readNumber(m_siRateCtrl, 0.05, 25.0, req.bit_rate_gbps) ||
        !readNumber(m_siRiseCtrl, 15.0, 2000.0, req.rise_time_ps) ||
        !readNumber(m_siTermCtrl, 10.0, 200.0, req.termination_z_ohm))
    {
        m_siRes = {};
        m_siRes.error = "请核对速率 0.05–25 Gbps、上升沿 15–2000 ps 和端接 10–200 Ω。";
        m_plotCanvas->Refresh(false);
        updateSummaryReadout();
        return;
    }
    const std::string extP = Utf8(m_siExtPathCtrl->GetValue());
    if (!extP.empty())
    {
        if (extP.find(".ibs") != std::string::npos) req.ibis_file_path = extP;
        else                                        req.touchstone_file_path = extP;
    }
    m_siRes = sim::RunSiAnalysis(m_snapshot, req);
    m_plotCanvas->Refresh(false);
    updateSummaryReadout();
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::runPi()
{
    sim::PiAnalysisRequest req;
    req.power_net         = Utf8(m_piNetCtrl->GetValue());
    req.nominal_voltage_v = std::clamp(ParseDoubleOr(m_piVoltCtrl, 3.3), 0.5, 48.0);
    req.total_load_a      = std::clamp(ParseDoubleOr(m_piCurrCtrl, 2.0), 0.05, 100.0);
    req.board_temp_c      = std::clamp(ParseDoubleOr(m_piTempCtrl, 55.0), 0.0, 150.0);
    req.max_ripple_pct    = std::clamp(ParseDoubleOr(m_piRipCtrl, 5.0), 0.5, 20.0);
    req.transient_step_a  = std::max(0.2, 0.5 * req.total_load_a);
    m_piRes = sim::RunPiAnalysis(m_snapshot, req);
    m_plotCanvas->Refresh(false);
    updateSummaryReadout();
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::runThermal()
{
    sim::ThermalAnalysisRequest req;
    req.ambient_temp_c       = std::clamp(ParseDoubleOr(m_thAmbCtrl, 25.0), -40.0, 100.0);
    const int coolIdx        = m_thCoolSeg ? m_thCoolSeg->GetSelectedIndex() : 0;
    req.h_conv_top_w_m2k     = (coolIdx == 2) ? 50.0 : (coolIdx == 1 ? 25.0 : 10.0);
    req.h_conv_bot_w_m2k     = req.h_conv_top_w_m2k * 0.8;
    req.transient_duration_s = std::clamp(ParseDoubleOr(m_thDurCtrl, 180.0), 10.0, 1200.0);
    req.run_transient        = true;

    const auto* pwrCtrl = dynamic_cast<const wxTextCtrl*>(
        m_thPane ? wxWindow::FindWindowByName(Wx(kThPowerOverrideCtrlName), m_thPane) : nullptr);
    const auto* thetaCtrl = dynamic_cast<const wxTextCtrl*>(
        m_thPane ? wxWindow::FindWindowByName(Wx(kThThetaOverrideCtrlName), m_thPane) : nullptr);

    double customPowerW = -1.0;
    if (pwrCtrl)
    {
        wxString s = pwrCtrl->GetValue();
        s.Trim(true).Trim(false);
        double v = 0.0;
        if (!s.IsEmpty() && s.ToCDouble(&v) && v > 0.0)
            customPowerW = std::clamp(v, 0.005, 500.0);
    }

    double customThetaCW = -1.0;
    if (thetaCtrl)
    {
        wxString s = thetaCtrl->GetValue();
        s.Trim(true).Trim(false);
        double v = 0.0;
        if (!s.IsEmpty() && s.ToCDouble(&v) && v > 0.0)
            customThetaCW = std::clamp(v, 0.2, 250.0);
    }

    sim::SimBoardSnapshot thSnap = m_snapshot;
    if (customThetaCW > 0.0)
    {
        for (auto& fp : thSnap.footprints)
            fp.r_theta_jb_c_w = customThetaCW;
    }

    if (customPowerW > 0.0)
    {
        const int nCu = std::max(2, thSnap.stackup.copper_layer_count);
        std::vector<const sim::SimFootprintInfo*> activeFps;
        for (const auto& fp : thSnap.footprints)
        {
            if (fp.ref.empty()) continue;
            const char c0 = static_cast<char>(std::toupper(static_cast<unsigned char>(fp.ref[0])));
            if (c0 == 'U' || c0 == 'Q' || c0 == 'L' || c0 == 'D')
                activeFps.push_back(&fp);
        }
        if (!activeFps.empty())
        {
            const double perFpW = customPowerW / static_cast<double>(activeFps.size());
            for (const auto* fp : activeFps)
            {
                sim::ThermalPowerSourceSpec sp;
                sp.ref            = fp->ref;
                sp.x_mm           = fp->x_mm;
                sp.y_mm           = fp->y_mm;
                sp.width_mm       = std::max(1.5, fp->max_x_mm - fp->min_x_mm);
                sp.height_mm      = std::max(1.5, fp->max_y_mm - fp->min_y_mm);
                sp.cu_layer_idx   = (fp->cu_layer_idx >= nCu - 1) ? (nCu - 1) : 0;
                sp.power_w        = perFpW;
                sp.r_theta_jb_c_w = (customThetaCW > 0.0) ? customThetaCW : fp->r_theta_jb_c_w;
                sp.tj_max_c       = fp->tj_max_c;
                req.explicit_sources.push_back(std::move(sp));
            }
        }
        else
        {
            req.explicit_sources.push_back({
                "MEASURED_LOAD",
                0.5 * (thSnap.min_x_mm + thSnap.max_x_mm),
                0.5 * (thSnap.min_y_mm + thSnap.max_y_mm),
                6.0,
                6.0,
                0,
                customPowerW,
                (customThetaCW > 0.0) ? customThetaCW : 18.0,
                125.0,
            });
        }
    }

    if (m_appliedOverlayDomain == 2)
        ClearPcbOverlay();
    m_thRes = sim::RunThermalAnalysis(thSnap, req);
    if (m_thRes.ok)
    {
        const auto version = "v" + std::to_string(++m_thermalRevision);
        m_plotCanvas->SetThermalRevision(m_thermalRevision);
        m_thRes.pcb_overlay.title += " · " + version;
        if (!m_thRes.calculix_inp_excerpt.empty())
            m_thRes.calculix_inp_excerpt.insert(0, "** Lixteen thermal " + version +
                " ambient_C=" + Fmt(req.ambient_temp_c, 3) + " duration_s=" + Fmt(req.transient_duration_s, 3) +
                " h_top_W_m2K=" + Fmt(req.h_conv_top_w_m2k, 3) +
                " power_W=" + Fmt(m_thRes.total_power_w, 5) +
                " theta_JB_C_W=" + (customThetaCW > 0 ? Fmt(customThetaCW, 3) : "auto") + "\n");
    }
    m_plotCanvas->Refresh(false);
    updateSummaryReadout();
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::runRf()
{
    sim::RfAntennaRequest req;
    req.antenna_net  = Utf8(m_rfNetCtrl->GetValue());
    const int topoI  = m_rfTopoSeg ? m_rfTopoSeg->GetSelectedIndex() : 0;
    req.topology     = (topoI == 4) ? sim::RfAntennaTopology::HalfWaveDipole
                                    : (topoI == 3 ? sim::RfAntennaTopology::MicrostripPatch
                                                  : (topoI == 2 ? sim::RfAntennaTopology::Meander24Ghz
                                                                : (topoI == 1 ? sim::RfAntennaTopology::Ifa24Ghz
                                                                              : sim::RfAntennaTopology::AutoFromBoard)));
    req.f_min_ghz    = std::clamp(ParseDoubleOr(m_rfFminCtrl, 1.8), 0.2, 20.0);
    req.f_max_ghz    = std::clamp(ParseDoubleOr(m_rfFmaxCtrl, 3.2), req.f_min_ghz + 0.2, 30.0);
    req.center_freq_ghz = 0.5 * (req.f_min_ghz + req.f_max_ghz);
    req.antenna_length_mm = std::clamp(ParseDoubleOr(m_rfLenCtrl, 26.0), 8.0, 120.0);
    m_rfRes = sim::RunRfAntennaFdtd(m_snapshot, req);
    m_plotCanvas->Refresh(false);
    updateSummaryReadout();
}

bool LIXTEEN_MULTIPHYSICS_SIM_DIALOG::ApplyActiveOverlayToPcb()
{
    if (!m_host) return false;
    const sim::SimOverlayPayload* ov = nullptr;
    if (m_activeTab == 0 && m_siRes.ok)      ov = &m_siRes.pcb_overlay;
    else if (m_activeTab == 1 && m_piRes.ok) ov = &m_piRes.pcb_overlay;
    else if (m_activeTab == 2 && m_thRes.ok) ov = &m_thRes.pcb_overlay;
    else if (m_activeTab == 3 && m_rfRes.ok) ov = &m_rfRes.pcb_overlay;
    if (!ov) return false;
    const bool ok = m_host->PushMultiphysicsOverlayToPcb(*ov);
    if (ok) m_appliedOverlayDomain = m_activeTab;
    if (ok) m_summaryLbl->SetLabel(Wx("已将 " + ov->title + " 实时叠加渲染至 PCB GAL 画布。"));
    return ok;
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::ClearPcbOverlay()
{
    if (!m_host) return;
    sim::SimOverlayPayload clr;
    clr.clear_only = true;
    if (!m_host->PushMultiphysicsOverlayToPcb(clr))
    {
        m_summaryLbl->SetLabel(Wx("未能清除旧云图，请检查 PCB 窗口。"));
        return;
    }
    m_appliedOverlayDomain = -1;
    m_summaryLbl->SetLabel(Wx("已清除 PCB 画布多物理场云图叠加层。"));
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::exportExternalSolverDeck()
{
    std::string content;
    std::string defName;
    std::string wild;
    if (m_activeTab == 0 && m_siRes.ok)
    {
        content = m_siRes.spice_netlist_excerpt;
        defName = "si_channel_ngspice.cir";
        wild    = "SPICE Netlist (*.cir)|*.cir";
    }
    else if (m_activeTab == 2 && m_thRes.ok)
    {
        content = m_thRes.calculix_inp_excerpt;
        defName = "pcb_thermal_calculix.inp";
        wild    = "CalculiX Input (*.inp)|*.inp";
    }
    else if (m_activeTab == 3 && m_rfRes.ok)
    {
        content = m_rfRes.openems_csx_xml;
        defName = "antenna_openems_csx.xml";
        wild    = "openEMS CSXCAD XML (*.xml)|*.xml";
    }
    else
    {
        m_summaryLbl->SetLabel(Wx("请先运行当前域仿真，再导出对应的 SPICE / CalculiX / openEMS 求解器输入文件。"));
        return;
    }

    wxFileDialog dlg(this, Wx("导出标准外部求解器输入文件"), wxEmptyString, Wx(defName), Wx(wild),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK) return;
    std::ofstream ofs(std::filesystem::path(dlg.GetPath().wc_str()));
    if (ofs)
    {
        ofs << content;
        m_summaryLbl->SetLabel(Wx("已导出外部求解器输入文件：" + Utf8(dlg.GetPath())));
    }
}

void LIXTEEN_MULTIPHYSICS_SIM_DIALOG::updateSummaryReadout()
{
    const bool ok = m_activeTab == 0 ? m_siRes.ok : m_activeTab == 1 ? m_piRes.ok :
                    m_activeTab == 2 ? m_thRes.ok : m_rfRes.ok;
    m_overlayBtn->Enable(ok);
    m_exportBtn->Enable(ok && m_activeTab != 1);
    m_engineBadge->SetBadge(Wx("待计算"), MacBadgeTone::Neutral, true);
    m_summaryLbl->SetLabel(Wx("请核对输入并运行仿真。"));
    if (m_activeTab == 0)
    {
        if (m_siRes.ok)
        {
            m_engineBadge->SetBadge(Wx(m_siRes.solver_engine), MacBadgeTone::Success, true);
            m_summaryLbl->SetLabel(Wx("SI 完成 (" + Fmt(m_siRes.elapsed_ms, 0) + "ms) · Z_TDR=[" +
                                      Fmt(m_siRes.tdr_z_min_ohm, 1) + "," + Fmt(m_siRes.tdr_z_max_ohm, 1) +
                                      "]Ω · 眼高 " + Fmt(m_siRes.eye_height_mv, 0) + "mV · Stub=" +
                                      Fmt(m_siRes.max_via_stub_mm, 2) + "mm"));
        }
        else if (!m_siRes.error.empty())
        {
            m_engineBadge->SetBadge(Wx("SI 未执行"), MacBadgeTone::Warning, true);
            m_summaryLbl->SetLabel(Wx(m_siRes.error));
        }
    }
    else if (m_activeTab == 1)
    {
        if (m_piRes.ok)
        {
            m_engineBadge->SetBadge(Wx(m_piRes.solver_engine),
                                    m_piRes.pdn_meets_target && m_piRes.overloaded_via_count == 0
                                        ? MacBadgeTone::Success
                                        : MacBadgeTone::Warning,
                                    true);
            m_summaryLbl->SetLabel(Wx("PI 完成 (" + Fmt(m_piRes.elapsed_ms, 0) + "ms · 残差 " +
                                      Fmt(m_piRes.dcir_residual * 1e9, 2) + "e-9) · 最大压降 " +
                                      Fmt(m_piRes.max_ir_drop_mv, 2) + "mV · PDN 峰 " +
                                      Fmt(m_piRes.z_peak_ohm * 1000.0, 1) + "mΩ"));
        }
        else if (!m_piRes.error.empty())
        {
            m_engineBadge->SetBadge(Wx("PI 异常"), MacBadgeTone::Danger, true);
            m_summaryLbl->SetLabel(Wx(m_piRes.error));
        }
    }
    else if (m_activeTab == 2)
    {
        if (m_thRes.ok)
        {
            const MacBadgeTone tone =
                (m_thRes.over_temp_count > 0)
                    ? MacBadgeTone::Danger
                    : (m_thRes.pcb_overlay.uses_assumed_power ? MacBadgeTone::Warning : MacBadgeTone::Success);
            m_engineBadge->SetBadge(
                Wx(m_thRes.pcb_overlay.uses_assumed_power ? "3D 分层 FVM 热求解 · 默认估算功耗"
                                                          : "3D 分层 FVM 热求解 · 实测功耗"),
                tone,
                true);
            std::string sum = "热仿真 v" + std::to_string(m_thermalRevision) + " (" + Fmt(m_thRes.elapsed_ms, 0) + "ms · " +
                              std::to_string(m_thRes.fvm_layers) + "层/" +
                              std::to_string(m_thRes.fvm_nodes) + "体元) · 最高板温 " +
                              Fmt(m_thRes.max_board_temp_c, 1) + "°C · 最高结温 " +
                              Fmt(m_thRes.max_junction_temp_c, 1) + "°C";
            if (m_thRes.pcb_overlay.uses_assumed_power)
                sum += std::string(" ") + kThermalHeuristicProvenanceLabel;
            m_summaryLbl->SetLabel(Wx(sum));
        }
        else if (!m_thRes.error.empty())
        {
            m_engineBadge->SetBadge(Wx("热仿真异常"), MacBadgeTone::Danger, true);
            m_summaryLbl->SetLabel(Wx(m_thRes.error));
        }
    }
    else if (m_activeTab == 3)
    {
        if (m_rfRes.ok)
        {
            const MacBadgeTone tone =
                m_rfRes.pcb_overlay.uses_template_geometry
                    ? MacBadgeTone::Warning
                    : (m_rfRes.min_s11_db <= -10.0 ? MacBadgeTone::Success : MacBadgeTone::Warning);
            m_engineBadge->SetBadge(
                Wx(m_rfRes.pcb_overlay.uses_template_geometry ? "3D Yee FDTD 全波 · 模板参考几何"
                                                              : "3D Yee FDTD 全波 · 实板走线提取"),
                tone,
                true);
            std::string sum = "RF FDTD 完成 (" + Fmt(m_rfRes.elapsed_ms, 0) + "ms · " +
                              std::to_string(m_rfRes.grid_nx) + "x" + std::to_string(m_rfRes.grid_ny) + "x" +
                              std::to_string(m_rfRes.grid_nz) + ") · f0=" + Fmt(m_rfRes.resonant_freq_ghz, 3) +
                              "GHz · S11=" + Fmt(m_rfRes.min_s11_db, 1) + "dB · Gain=" +
                              Fmt(m_rfRes.peak_gain_dbi, 2) + "dBi";
            if (m_rfRes.pcb_overlay.uses_template_geometry)
                sum += std::string(" ") + kRfTemplateProvenanceLabel;
            m_summaryLbl->SetLabel(Wx(sum));
        }
        else if (!m_rfRes.error.empty())
        {
            m_engineBadge->SetBadge(Wx("RF 异常"), MacBadgeTone::Danger, true);
            m_summaryLbl->SetLabel(Wx(m_rfRes.error));
        }
    }
    Layout();
    Refresh(false);
}

}  // namespace lixteen::wb
