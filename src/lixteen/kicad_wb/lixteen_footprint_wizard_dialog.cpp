#include "kicad_wb/lixteen_footprint_wizard_dialog.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace lixteen::wb
{

namespace
{

inline std::string Utf8(const wxString& s) { return lixteen::wb::SafeUtf8(s); }
using lixteen::wb::Wx;

std::string FmtD(double v, int prec = 2)
{
    if (std::abs(v) < 1e-6) v = 0.0;
    std::ostringstream os;
    os << std::fixed << std::setprecision(prec) << v;
    std::string s = os.str();
    if (s.find('.') != std::string::npos)
    {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s.empty() ? "0" : s;
}

double ParseDouble(const wxTextCtrl* ctrl, double fallback)
{
    if (!ctrl) return fallback;
    double v = fallback;
    if (ctrl->GetValue().Trim(true).Trim(false).ToCDouble(&v)) return v;
    return fallback;
}

int ParseInt(const wxTextCtrl* ctrl, int fallback)
{
    if (!ctrl) return fallback;
    long v = fallback;
    if (ctrl->GetValue().Trim(true).Trim(false).ToCLong(&v)) return static_cast<int>(v);
    return fallback;
}

}  // namespace

// ============================================================================
// High-DPI Interactive IPC-7351 Land Pattern Preview Canvas
// ============================================================================
class IpcFootprintPreviewCanvas : public wxPanel
{
public:
    IpcFootprintPreviewCanvas(wxWindow* aParent, bool aDark)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_dark(aDark)
    {
        SetMinSize(FromDIP(wxSize(380, 320)));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &IpcFootprintPreviewCanvas::onPaint, this);
    }

    void SetData(const library::IpcFootprintParams& aParams, const library::IpcFootprintResult& aResult)
    {
        m_params = aParams;
        m_result = aResult;
        Refresh(false);
    }

    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        Refresh(false);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        if (sz.GetWidth() < 10 || sz.GetHeight() < 10) return;

        const wxColour bg      = m_dark ? wxColour(17, 20, 27) : wxColour(246, 248, 252);
        const wxColour gridCol = m_dark ? wxColour(34, 40, 52) : wxColour(225, 231, 240);
        const wxColour axisCol = m_dark ? wxColour(52, 62, 82) : wxColour(198, 208, 224);
        dc.SetBrush(wxBrush(bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.GetWidth(), sz.GetHeight());

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const double W = sz.GetWidth();
        const double H = sz.GetHeight();

        // Compute world bounds including courtyard and dimension margins
        const double worldW = std::max(2.0, m_result.crtyd_w_mm + 2.2);
        const double worldH = std::max(2.0, m_result.crtyd_h_mm + 2.2);
        const double padPx  = FromDIP(34);
        const double scale  = std::min((W - 2.0 * padPx) / worldW, (H - 2.0 * padPx) / worldH);
        const double cx     = W * 0.5;
        const double cy     = H * 0.5;

        auto toSx = [&](double xMm) { return cx + xMm * scale; };
        auto toSy = [&](double yMm) { return cy + yMm * scale; };

        // Subtle engineering grid (1.0 mm or 0.5 mm depending on zoom)
        const double gridStepMm = (scale >= 38.0) ? 0.5 : ((scale >= 14.0) ? 1.0 : 2.0);
        gc->SetPen(wxPen(gridCol, 1));
        const int gxMax = static_cast<int>(std::ceil(worldW / gridStepMm)) + 2;
        const int gyMax = static_cast<int>(std::ceil(worldH / gridStepMm)) + 2;
        for (int ix = -gxMax; ix <= gxMax; ++ix)
        {
            const double x = toSx(ix * gridStepMm);
            if (x >= 0.0 && x <= W) gc->StrokeLine(x, 0.0, x, H);
        }
        for (int iy = -gyMax; iy <= gyMax; ++iy)
        {
            const double y = toSy(iy * gridStepMm);
            if (y >= 0.0 && y <= H) gc->StrokeLine(0.0, y, W, y);
        }

        // Crosshair axes
        gc->SetPen(wxPen(axisCol, 1, wxPENSTYLE_DOT));
        gc->StrokeLine(cx, 0.0, cx, H);
        gc->StrokeLine(0.0, cy, W, cy);

        if (!m_result.ok) return;

        // 1. Courtyard (F.CrtYd) dashed green
        {
            const double cw = m_result.crtyd_w_mm * scale;
            const double ch = m_result.crtyd_h_mm * scale;
            gc->SetPen(wxPen(m_dark ? wxColour(74, 212, 134) : wxColour(22, 152, 82), 1, wxPENSTYLE_SHORT_DASH));
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->DrawRectangle(cx - cw * 0.5, cy - ch * 0.5, cw, ch);
        }

        // 2. Body outline (F.Fab) with Pin-1 chamfer
        {
            const double bx = m_result.body_w_mm * 0.5;
            const double by = m_result.body_h_mm * 0.5;
            const double ch = std::clamp(std::min(bx, by) * 0.28, 0.22, 1.00);
            wxGraphicsPath path = gc->CreatePath();
            path.MoveToPoint(toSx(-bx + ch), toSy(-by));
            path.AddLineToPoint(toSx(bx), toSy(-by));
            path.AddLineToPoint(toSx(bx), toSy(by));
            path.AddLineToPoint(toSx(-bx), toSy(by));
            path.AddLineToPoint(toSx(-bx), toSy(-by + ch));
            path.CloseSubpath();
            gc->SetBrush(wxBrush(m_dark ? wxColour(42, 48, 62, 175) : wxColour(210, 220, 236, 150)));
            gc->SetPen(wxPen(m_dark ? wxColour(110, 175, 245) : wxColour(46, 108, 196), 1.4));
            gc->DrawPath(path);
        }

        // 3. Silkscreen Pin-1 indicator dot
        {
            const double dotX = toSx(-m_result.crtyd_w_mm * 0.5 - 0.30);
            const double dotY = toSy(-m_result.crtyd_h_mm * 0.5 + 0.35);
            const double r    = std::clamp(0.22 * scale, 3.0, 7.0);
            gc->SetBrush(wxBrush(m_dark ? wxColour(250, 214, 72) : wxColour(214, 132, 0)));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawEllipse(dotX - r, dotY - r, 2.0 * r, 2.0 * r);
        }

        // 4. Pads: Solder mask halo -> Copper -> Paste aperture -> Drill hole -> Pin label
        const wxColour copperSmd  = m_dark ? wxColour(224, 76, 68) : wxColour(198, 56, 48);
        const wxColour copperTht  = m_dark ? wxColour(228, 174, 58) : wxColour(192, 138, 22);
        const wxColour maskHalo   = m_dark ? wxColour(168, 118, 248, 140) : wxColour(138, 76, 214, 120);
        const wxColour pasteFill  = m_dark ? wxColour(180, 196, 218, 140) : wxColour(104, 122, 148, 130);
        const wxColour holeCol    = m_dark ? wxColour(14, 18, 24) : wxColour(245, 247, 250);

        wxFont pinFont = GetFont();
        pinFont.SetPointSize(7);
        pinFont.SetWeight(wxFONTWEIGHT_BOLD);

        for (const auto& pad : m_result.pads)
        {
            const double px = toSx(pad.x_mm);
            const double py = toSy(pad.y_mm);
            const double pw = std::max(2.0, pad.w_mm * scale);
            const double ph = std::max(2.0, pad.h_mm * scale);

            if (pad.paste_only_aperture)
            {
                gc->SetBrush(wxBrush(pasteFill));
                gc->SetPen(wxPen(m_dark ? wxColour(215, 224, 238) : wxColour(90, 104, 128), 1, wxPENSTYLE_DOT));
                gc->DrawRoundedRectangle(px - pw * 0.5, py - ph * 0.5, pw, ph, std::min(pw, ph) * 0.15);
                continue;
            }

            // Solder mask opening halo
            if (pad.solder_mask_margin_mm > 0.005 && pad.shape != "custom")
            {
                const double sm = pad.solder_mask_margin_mm * scale;
                gc->SetBrush(*wxTRANSPARENT_BRUSH);
                gc->SetPen(wxPen(maskHalo, 1));
                if (pad.shape == "circle")
                    gc->DrawEllipse(px - pw * 0.5 - sm, py - ph * 0.5 - sm, pw + 2 * sm, ph + 2 * sm);
                else
                    gc->DrawRoundedRectangle(px - pw * 0.5 - sm, py - ph * 0.5 - sm,
                                             pw + 2 * sm, ph + 2 * sm, std::min(pw, ph) * 0.25 + sm);
            }

            const bool isTht = (pad.pad_type == "thru_hole" || pad.pad_type == "np_thru_hole");
            gc->SetBrush(wxBrush(isTht ? copperTht : copperSmd));
            gc->SetPen(wxPen(m_dark ? wxColour(255, 255, 255, 70) : wxColour(80, 20, 20, 90), 1));

            if (pad.shape == "custom" && pad.custom_poly_mm.size() >= 3)
            {
                wxGraphicsPath poly = gc->CreatePath();
                poly.MoveToPoint(toSx(pad.x_mm + pad.custom_poly_mm[0].first),
                                 toSy(pad.y_mm + pad.custom_poly_mm[0].second));
                for (size_t i = 1; i < pad.custom_poly_mm.size(); ++i)
                {
                    poly.AddLineToPoint(toSx(pad.x_mm + pad.custom_poly_mm[i].first),
                                        toSy(pad.y_mm + pad.custom_poly_mm[i].second));
                }
                poly.CloseSubpath();
                gc->DrawPath(poly);
            }
            else if (pad.shape == "circle")
            {
                gc->DrawEllipse(px - pw * 0.5, py - ph * 0.5, pw, ph);
            }
            else if (pad.shape == "oval")
            {
                gc->DrawRoundedRectangle(px - pw * 0.5, py - ph * 0.5, pw, ph, std::min(pw, ph) * 0.48);
            }
            else if (pad.shape == "rect")
            {
                gc->DrawRectangle(px - pw * 0.5, py - ph * 0.5, pw, ph);
            }
            else
            {
                gc->DrawRoundedRectangle(px - pw * 0.5, py - ph * 0.5, pw, ph,
                                         std::min(pw, ph) * pad.roundrect_rratio);
            }

            // Drill / Slotted drill cutout
            if (pad.drill_mm > 0.05)
            {
                const double dw = std::max(1.5, pad.drill_mm * scale);
                const double dh = std::max(1.5, (pad.drill_slot_y_mm > 0.05 ? pad.drill_slot_y_mm : pad.drill_mm) * scale);
                gc->SetBrush(wxBrush(holeCol));
                gc->SetPen(*wxTRANSPARENT_PEN);
                if (pad.drill_slot_y_mm > 0.05)
                    gc->DrawRoundedRectangle(px - dw * 0.5, py - dh * 0.5, dw, dh, std::min(dw, dh) * 0.48);
                else
                    gc->DrawEllipse(px - dw * 0.5, py - dh * 0.5, dw, dh);
            }

            // Pin number text if pad is large enough on screen (skip small thermal vias inside EP to keep drills crisp)
            const bool isThermalVia = isTht && pad.shape == "circle" && pad.w_mm < 1.0 && pad.drill_mm > 0.05;
            if (!pad.number.empty() && !isThermalVia && pw >= 13.0 && ph >= 10.0 && m_result.pads.size() <= 96)
            {
                gc->SetFont(pinFont, wxColour(255, 255, 255));
                double tw = 0, th = 0;
                const wxString lbl = Wx(pad.number);
                gc->GetTextExtent(lbl, &tw, &th);
                if (tw <= pw + 4.0)
                    gc->DrawText(lbl, px - tw * 0.5, py - th * 0.5);
            }
        }

        // 5. Crisp Dimension Callout Overlay (Courtyard W x H & Pad L x W)
        wxFont dimFont = GetFont();
        dimFont.SetPointSize(8);
        const wxColour dimCol = m_dark ? wxColour(170, 200, 240) : wxColour(42, 74, 128);
        gc->SetFont(dimFont, dimCol);
        const wxString topTag = wxString::FromUTF8(
            "CrtYd " + FmtD(m_result.crtyd_w_mm, 2) + " × " + FmtD(m_result.crtyd_h_mm, 2) +
            " mm   |   Pad " + FmtD(m_result.pad_length_mm, 2) + " × " + FmtD(m_result.pad_width_mm, 2) +
            " mm   |   3D H=" + FmtD(m_result.body_z_mm, 2) + " mm");
        gc->DrawText(topTag, FromDIP(10), FromDIP(8));

        const wxString legTag = wxString::FromUTF8(
            "■ 红: 焊盘   ■ 紫框: 阻焊   ■ 灰点: 钢网   ■ 绿虚线: CrtYd   ● 黄: 1脚");
        gc->SetFont(dimFont, m_dark ? wxColour(140, 152, 174) : wxColour(94, 106, 126));
        gc->DrawText(legTag, FromDIP(10), H - FromDIP(22));
    }

    bool                        m_dark = true;
    library::IpcFootprintParams m_params;
    library::IpcFootprintResult m_result;
};

// ============================================================================
// LIXTEEN_FOOTPRINT_WIZARD_DIALOG
// ============================================================================
LIXTEEN_FOOTPRINT_WIZARD_DIALOG::LIXTEEN_FOOTPRINT_WIZARD_DIALOG(
    wxWindow*                    aParent,
    LIXTEEN_WORKBENCH_HOST*      aHost,
    library::IpcPackageArchetype aInitialArchetype)
    : wxDialog(aParent, wxID_ANY,
               wxString::FromUTF8("IPC-7351 参数化封装与 3D 建库向导"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    , m_params(library::MakeDefaultIpcFootprintParams(aInitialArchetype))
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Header
    {
        auto* hdr = new wxBoxSizer(wxHORIZONTAL);
        auto* col = new wxBoxSizer(wxVERTICAL);
        m_titleLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("IPC-7351 参数化封装 + 3D 建库向导"));
        wxFont tf = m_titleLbl->GetFont();
        tf.SetPointSize(tf.GetPointSize() + 4);
        tf.SetWeight(wxFONTWEIGHT_BOLD);
        m_titleLbl->SetFont(tf);
        col->Add(m_titleLbl, 0, wxBOTTOM, FromDIP(2));

        m_subLbl = new wxStaticText(this, wxID_ANY,
                                    wxString::FromUTF8("按数据手册尺寸实时依据 IPC-7351A/B/C 生成焊盘、阻焊、钢网、装配边界及 STEP AP214 3D 模型"));
        wxFont sf = m_subLbl->GetFont();
        sf.SetPointSize((std::max)(8, sf.GetPointSize() - 1));
        m_subLbl->SetFont(sf);
        col->Add(m_subLbl, 0);
        hdr->Add(col, 1, wxALIGN_CENTER_VERTICAL);

        m_ipcBadge = new MacStatusBadge(this, wxString::FromUTF8("IPC-7351C · N"), MacBadgeTone::Accent, true);
        hdr->Add(m_ipcBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));
        root->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
    }

    // 2. Main Split Body
    auto* body = new wxBoxSizer(wxHORIZONTAL);

    // Left scrollable parameter column
    m_leftScroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxNO_BORDER);
    m_leftScroll->SetScrollRate(0, FromDIP(14));
    m_leftScroll->SetMinSize(FromDIP(wxSize(468, 480)));
    auto* leftSz = new wxBoxSizer(wxVERTICAL);

    auto makeInput = [&](wxWindow* parent, const char* labelUtf8, wxTextCtrl*& outCtrl, int widthDip = 104) -> wxSizer*
    {
        auto* row = new wxBoxSizer(wxVERTICAL);
        auto* lbl = new wxStaticText(parent, wxID_ANY, wxString::FromUTF8(labelUtf8));
        wxFont lf = lbl->GetFont();
        lf.SetPointSize((std::max)(8, lf.GetPointSize() - 1));
        lbl->SetFont(lf);
        row->Add(lbl, 0, wxBOTTOM, FromDIP(2));

        auto* shell = new MacCardPanel(parent, 6);
        m_inputShells.push_back(shell);
        auto* ssz = new wxBoxSizer(wxHORIZONTAL);
        outCtrl = new wxTextCtrl(shell, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                 FromDIP(wxSize(widthDip, 22)), wxNO_BORDER);
        outCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            if (!m_updatingUi) recomputeAndRefreshPreview();
        });
        ssz->Add(outCtrl, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(4));
        shell->SetSizer(ssz);
        row->Add(shell, 0, wxEXPAND);
        return row;
    };

    // Card 1: Prototype & IPC Density
    m_archCard = new MacCardPanel(m_leftScroll, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);
        auto* sec1 = new wxStaticText(m_archCard, wxID_ANY, wxString::FromUTF8("1. 封装原型与 IPC-7351 密度等级"));
        wxFont sf = sec1->GetFont();
        sf.SetWeight(wxFONTWEIGHT_BOLD);
        sec1->SetFont(sf);
        cs->Add(sec1, 0, wxBOTTOM, FromDIP(6));

        struct ArchDef { library::IpcPackageArchetype a; const char* lbl; };
        const ArchDef row1Defs[] = {
            {library::IpcPackageArchetype::SOP_SOIC, "SOP/SOIC"},
            {library::IpcPackageArchetype::TSSOP,    "TSSOP"},
            {library::IpcPackageArchetype::QFN_DFN,  "QFN/DFN"},
            {library::IpcPackageArchetype::QFP_LQFP, "LQFP"},
            {library::IpcPackageArchetype::BGA,      "BGA"},
        };
        const ArchDef row2Defs[] = {
            {library::IpcPackageArchetype::Chip2Pin,     "阻容感 Chip"},
            {library::IpcPackageArchetype::SOT_SOD,      "SOT/SOD"},
            {library::IpcPackageArchetype::ConnectorTht, "THT排针"},
            {library::IpcPackageArchetype::ConnectorSmd, "SMD接口"},
            {library::IpcPackageArchetype::IrregularPad, "异形/邮票孔"},
        };

        auto addArchRow = [&](const ArchDef* defs, size_t count)
        {
            auto* r = new wxBoxSizer(wxHORIZONTAL);
            for (size_t i = 0; i < count; ++i)
            {
                auto* b = new MacToolbarButton(m_archCard, wxID_ANY, wxString::FromUTF8(defs[i].lbl),
                                               MacIconId::None, MacButtonVariant::Capsule);
                b->SetMinHeightDip(26);
                const auto arch = defs[i].a;
                b->Bind(wxEVT_BUTTON, [this, arch](wxCommandEvent&) { SelectArchetype(arch); });
                r->Add(b, 1, wxRIGHT, i + 1 < count ? FromDIP(4) : 0);
                m_archBtns.push_back(b);
            }
            cs->Add(r, 0, wxEXPAND | wxBOTTOM, FromDIP(5));
        };
        addArchRow(row1Defs, std::size(row1Defs));
        addArchRow(row2Defs, std::size(row2Defs));

        // Irregular pad sub-style row (shown when IrregularPad is active)
        m_irregRowPanel = new wxPanel(m_archCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        {
            auto* ir = new wxBoxSizer(wxHORIZONTAL);
            struct IrDef { library::IrregularPadStyle s; const char* lbl; };
            const IrDef irs[] = {
                {library::IrregularPadStyle::CastellatedModule, "邮票孔模块"},
                {library::IrregularPadStyle::DShapePowerTab,    "D形功率焊盘"},
                {library::IrregularPadStyle::LShapeStepped,     "L形阶梯焊盘"},
                {library::IrregularPadStyle::SlottedShield,     "槽孔屏蔽接口"},
            };
            for (size_t i = 0; i < std::size(irs); ++i)
            {
                auto* b = new MacToolbarButton(m_irregRowPanel, wxID_ANY, wxString::FromUTF8(irs[i].lbl),
                                               MacIconId::None, MacButtonVariant::Ghost);
                b->SetMinHeightDip(24);
                const auto st = irs[i].s;
                b->Bind(wxEVT_BUTTON, [this, st, i](wxCommandEvent&) {
                    m_params.irregular_style = st;
                    for (size_t k = 0; k < m_irregBtns.size(); ++k) m_irregBtns[k]->SetActive(k == i);
                    recomputeAndRefreshPreview();
                });
                ir->Add(b, 1, wxRIGHT, i + 1 < std::size(irs) ? FromDIP(3) : 0);
                m_irregBtns.push_back(b);
            }
            m_irregRowPanel->SetSizer(ir);
        }
        cs->Add(m_irregRowPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        // Density + Revision row
        auto* denRow = new wxBoxSizer(wxHORIZONTAL);
        m_densitySeg = new MacSegmentedControl(
            m_archCard, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("L 紧凑"), wxString::FromUTF8("IPC Level C: 高密度便携板")},
                {MacIconId::None, wxString::FromUTF8("N 标准"), wxString::FromUTF8("IPC Level B: 通用标准焊盘（推荐）")},
                {MacIconId::None, wxString::FromUTF8("M 强焊"), wxString::FromUTF8("IPC Level A: 高可靠/手工易焊")},
            });
        m_densitySeg->SetSegmentMetricsDip(64, 26);
        m_densitySeg->SetSelectedIndex(1);
        m_densitySeg->SetOnChanged([this](int idx) {
            SetDensity(idx == 0 ? library::IpcDensityLevel::Least
                                : (idx == 2 ? library::IpcDensityLevel::Most : library::IpcDensityLevel::Nominal));
        });
        denRow->Add(m_densitySeg, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_revSeg = new MacSegmentedControl(
            m_archCard, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("7351A"), wxString::FromUTF8("IPC-7351A")},
                {MacIconId::None, wxString::FromUTF8("7351B"), wxString::FromUTF8("IPC-7351B")},
                {MacIconId::None, wxString::FromUTF8("7351C"), wxString::FromUTF8("IPC-7351C 圆角推荐")},
            });
        m_revSeg->SetSegmentMetricsDip(52, 26);
        m_revSeg->SetSelectedIndex(2);
        m_revSeg->SetOnChanged([this](int idx) {
            m_params.revision = (idx == 0) ? library::IpcStandardRevision::IPC_7351A
                                           : (idx == 1 ? library::IpcStandardRevision::IPC_7351B
                                                       : library::IpcStandardRevision::IPC_7351C);
            recomputeAndRefreshPreview();
        });
        denRow->Add(m_revSeg, 0, wxALIGN_CENTER_VERTICAL);
        cs->Add(denRow, 0, wxEXPAND);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(cs, 1, wxEXPAND | wxALL, FromDIP(10));
        m_archCard->SetSizer(wrap);
    }
    leftSz->Add(m_archCard, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Card 2: Datasheet Dimensions
    m_dimsCard = new MacCardPanel(m_leftScroll, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);
        auto* sec2 = new wxStaticText(m_dimsCard, wxID_ANY, wxString::FromUTF8("2. 数据手册尺寸与公差 (mm)"));
        wxFont sf = sec2->GetFont();
        sf.SetWeight(wxFONTWEIGHT_BOLD);
        sec2->SetFont(sf);
        cs->Add(sec2, 0, wxBOTTOM, FromDIP(6));

        cs->Add(makeInput(m_dimsCard, "自定义封装名（留空按 IPC-7351 自动命名）", m_nameCtrl, 360),
                0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* g = new wxFlexGridSizer(0, 3, FromDIP(6), FromDIP(8));
        g->AddGrowableCol(0, 1);
        g->AddGrowableCol(1, 1);
        g->AddGrowableCol(2, 1);
        g->Add(makeInput(m_dimsCard, "引脚总数", m_pinsCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "间距 Pitch", m_pitchCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "阻焊扩展", m_maskMargCtrl), 1, wxEXPAND);

        g->Add(makeInput(m_dimsCard, "本体宽 W (X)", m_bodyWCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "本体长 L (Y)", m_bodyHCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "3D 高度 H (Z)", m_bodyZCtrl), 1, wxEXPAND);

        g->Add(makeInput(m_dimsCard, "引脚外跨距 E", m_spanCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "跨距公差 ±", m_spanTolCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "引脚脚长 T", m_leadLCtrl), 1, wxEXPAND);

        g->Add(makeInput(m_dimsCard, "引脚宽/球径 b", m_leadWCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "覆盖焊盘长(0自动)", m_ovrPadLCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "覆盖焊盘宽(0自动)", m_ovrPadWCtrl), 1, wxEXPAND);

        g->Add(makeInput(m_dimsCard, "BGA 行数", m_bgaRowsCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "BGA 列数", m_bgaColsCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_dimsCard, "散热过孔 行x列", m_viaGridCtrl), 1, wxEXPAND);

        cs->Add(g, 0, wxEXPAND);
        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(cs, 1, wxEXPAND | wxALL, FromDIP(10));
        m_dimsCard->SetSizer(wrap);
    }
    leftSz->Add(m_dimsCard, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Card 3: Thermal EP / Connector Options / Destination Library
    m_extraCard = new MacCardPanel(m_leftScroll, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);
        auto* sec3 = new wxStaticText(m_extraCard, wxID_ANY, wxString::FromUTF8("3. 散热焊盘、连接器选项与入库目标"));
        wxFont sf = sec3->GetFont();
        sf.SetWeight(wxFONTWEIGHT_BOLD);
        sec3->SetFont(sf);
        cs->Add(sec3, 0, wxBOTTOM, FromDIP(6));

        auto* togRow = new wxBoxSizer(wxHORIZONTAL);
        m_epToggleBtn = new MacToolbarButton(m_extraCard, wxID_ANY, wxString::FromUTF8("散热焊盘 EP"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        m_epToggleBtn->SetMinHeightDip(26);
        m_epToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_params.has_exposed_pad = !m_params.has_exposed_pad;
            m_epToggleBtn->SetActive(m_params.has_exposed_pad);
            recomputeAndRefreshPreview();
        });
        togRow->Add(m_epToggleBtn, 1, wxRIGHT, FromDIP(5));

        m_dualRowBtn = new MacToolbarButton(m_extraCard, wxID_ANY, wxString::FromUTF8("双排连接器 (2xN)"),
                                            MacIconId::None, MacButtonVariant::Capsule);
        m_dualRowBtn->SetMinHeightDip(26);
        m_dualRowBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_params.conn_rows = (m_params.conn_rows == 2) ? 1 : 2;
            m_dualRowBtn->SetActive(m_params.conn_rows == 2);
            recomputeAndRefreshPreview();
        });
        togRow->Add(m_dualRowBtn, 1, wxRIGHT, FromDIP(5));

        m_shieldPegBtn = new MacToolbarButton(m_extraCard, wxID_ANY, wxString::FromUTF8("定位/屏蔽脚"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        m_shieldPegBtn->SetMinHeightDip(26);
        m_shieldPegBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_params.add_shield_pegs = !m_params.add_shield_pegs;
            m_shieldPegBtn->SetActive(m_params.add_shield_pegs);
            recomputeAndRefreshPreview();
        });
        togRow->Add(m_shieldPegBtn, 1);
        cs->Add(togRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* epRow = new wxBoxSizer(wxHORIZONTAL);
        epRow->Add(makeInput(m_extraCard, "EP 散热宽 (mm)", m_epWCtrl), 1, wxEXPAND | wxRIGHT, FromDIP(8));
        epRow->Add(makeInput(m_extraCard, "EP 散热长 (mm)", m_epHCtrl), 1, wxEXPAND);
        cs->Add(epRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_targetSeg = new MacSegmentedControl(
            m_extraCard, wxID_ANY,
            {
                {MacIconId::PcbBoard, wxString::FromUTF8("写入工程封装库 + SQLite"), wxString::FromUTF8("保存到当前工程 .pretty 并同步注册 fp-lib-table 与本地 SQLite 库")},
                {MacIconId::PartsDb,  wxString::FromUTF8("写入个人全局库 + SQLite"), wxString::FromUTF8("保存到个人用户全局 .pretty，所有工程均可直接调用")},
            });
        m_targetSeg->SetSegmentMetricsDip(160, 28);
        m_targetSeg->SetSelectedIndex(0);
        m_targetSeg->SetOnChanged([this](int idx) { m_targetLibMode = idx; });
        cs->Add(m_targetSeg, 0, wxEXPAND);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(cs, 1, wxEXPAND | wxALL, FromDIP(10));
        m_extraCard->SetSizer(wrap);
    }
    leftSz->Add(m_extraCard, 0, wxEXPAND);

    m_leftScroll->SetSizer(leftSz);
    body->Add(m_leftScroll, 0, wxEXPAND | wxRIGHT, FromDIP(12));

    // Right Column: Live 2D Land Pattern Canvas + Computed Readout
    auto* rightCol = new wxBoxSizer(wxVERTICAL);

    m_previewCard = new MacCardPanel(this, 10);
    {
        auto* ps = new wxBoxSizer(wxVERTICAL);
        m_previewCanvas = new IpcFootprintPreviewCanvas(m_previewCard, m_dark);
        ps->Add(m_previewCanvas, 1, wxEXPAND | wxALL, FromDIP(6));
        m_previewCard->SetSizer(ps);
    }
    rightCol->Add(m_previewCard, 1, wxEXPAND | wxBOTTOM, FromDIP(10));

    m_readoutCard = new MacCardPanel(this, 10);
    {
        auto* rs = new wxBoxSizer(wxVERTICAL);
        m_resolvedNameLbl = new wxStaticText(m_readoutCard, wxID_ANY, wxString::FromUTF8("—"));
        wxFont nf = m_resolvedNameLbl->GetFont();
        nf.SetPointSize(nf.GetPointSize() + 1);
        nf.SetWeight(wxFONTWEIGHT_BOLD);
        m_resolvedNameLbl->SetFont(nf);
        rs->Add(m_resolvedNameLbl, 0, wxBOTTOM, FromDIP(4));

        m_metricsLbl = new wxStaticText(m_readoutCard, wxID_ANY, wxEmptyString);
        rs->Add(m_metricsLbl, 0, wxBOTTOM, FromDIP(4));

        m_warnLbl = new wxStaticText(m_readoutCard, wxID_ANY, wxEmptyString);
        rs->Add(m_warnLbl, 0);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(rs, 1, wxEXPAND | wxALL, FromDIP(10));
        m_readoutCard->SetSizer(wrap);
    }
    rightCol->Add(m_readoutCard, 0, wxEXPAND);

    body->Add(rightCol, 1, wxEXPAND);
    root->Add(body, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    // 3. Footer
    {
        auto* ftr = new wxBoxSizer(wxHORIZONTAL);
        m_statusLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("修改左侧尺寸将实时重算 IPC-7351 焊盘与装配边界"));
        ftr->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_resetBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("恢复原型默认"),
                                          MacIconId::Refresh, MacButtonVariant::Ghost);
        m_resetBtn->SetMinHeightDip(30);
        m_resetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            SelectArchetype(m_params.archetype);
        });
        ftr->Add(m_resetBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_cancelBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("取消"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_cancelBtn->SetMinHeightDip(30);
        m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
        ftr->Add(m_cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_generateBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("一键生成封装 + 3D 模型并入库"),
                                             MacIconId::Save, MacButtonVariant::PrimaryAccent);
        m_generateBtn->SetMinHeightDip(30);
        m_generateBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            std::string err;
            if (TriggerGenerateAndSave(m_targetLibMode == 0, &err))
            {
                EndModal(wxID_OK);
            }
            else
            {
                setStatus(Wx(err.empty() ? "封装生成失败" : err), true);
            }
        });
        ftr->Add(m_generateBtn, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(ftr, 0, wxEXPAND | wxALL, FromDIP(14));
    }

    SetSizer(root);
    SetMinSize(FromDIP(wxSize(920, 620)));
    SetSize(FromDIP(wxSize(1080, 710)));

    SelectArchetype(aInitialArchetype);
    applyTheme(m_dark);
    LixteenApplyAppWindowIcon(this);
    LixteenApplyWindowChromeTheme(this);
    CentreOnParent();
}

void LIXTEEN_FOOTPRINT_WIZARD_DIALOG::SelectArchetype(library::IpcPackageArchetype aArch)
{
    const auto keepDensity  = m_params.density;
    const auto keepRevision = m_params.revision;
    m_params          = library::MakeDefaultIpcFootprintParams(aArch);
    m_params.density  = keepDensity;
    m_params.revision = keepRevision;
    loadParamsIntoControls(m_params);
    updateContextualFieldVisibility();
    recomputeAndRefreshPreview();
}

void LIXTEEN_FOOTPRINT_WIZARD_DIALOG::SetDensity(library::IpcDensityLevel aDensity)
{
    m_params.density = aDensity;
    if (m_densitySeg) m_densitySeg->SetSelectedIndex(static_cast<int>(aDensity));
    recomputeAndRefreshPreview();
}

void LIXTEEN_FOOTPRINT_WIZARD_DIALOG::SetParams(const library::IpcFootprintParams& aParams)
{
    m_params = aParams;
    loadParamsIntoControls(m_params);
    updateContextualFieldVisibility();
    recomputeAndRefreshPreview();
}

void LIXTEEN_FOOTPRINT_WIZARD_DIALOG::loadParamsIntoControls(const library::IpcFootprintParams& p)
{
    m_updatingUi = true;
    const int archIdx = static_cast<int>(p.archetype);
    for (size_t i = 0; i < m_archBtns.size(); ++i)
    {
        const bool sel = (static_cast<int>(i) == archIdx);
        m_archBtns[i]->SetVariant(sel ? MacButtonVariant::TintedAccent : MacButtonVariant::Capsule);
        m_archBtns[i]->SetActive(sel);
    }
    const int irIdx = static_cast<int>(p.irregular_style);
    for (size_t i = 0; i < m_irregBtns.size(); ++i)
    {
        const bool sel = (static_cast<int>(i) == irIdx);
        m_irregBtns[i]->SetVariant(sel ? MacButtonVariant::TintedAccent : MacButtonVariant::Ghost);
        m_irregBtns[i]->SetActive(sel);
    }

    if (m_densitySeg) m_densitySeg->SetSelectedIndex(static_cast<int>(p.density));
    if (m_revSeg) m_revSeg->SetSelectedIndex(static_cast<int>(p.revision));
    if (m_nameCtrl) m_nameCtrl->ChangeValue(Wx(p.custom_name));
    if (m_pinsCtrl) m_pinsCtrl->ChangeValue(wxString::Format("%d", p.pin_count));
    if (m_pitchCtrl) m_pitchCtrl->ChangeValue(Wx(FmtD(p.pitch_mm, 3)));
    if (m_maskMargCtrl) m_maskMargCtrl->ChangeValue(Wx(FmtD(p.solder_mask_margin_mm, 3)));
    if (m_bodyWCtrl) m_bodyWCtrl->ChangeValue(Wx(FmtD(p.body_w_mm, 2)));
    if (m_bodyHCtrl) m_bodyHCtrl->ChangeValue(Wx(FmtD(p.body_h_mm, 2)));
    if (m_bodyZCtrl) m_bodyZCtrl->ChangeValue(Wx(FmtD(p.body_z_mm, 2)));
    if (m_spanCtrl) m_spanCtrl->ChangeValue(Wx(FmtD(p.lead_span_nom_mm, 2)));
    if (m_spanTolCtrl) m_spanTolCtrl->ChangeValue(Wx(FmtD(p.lead_span_tol_mm, 2)));
    if (m_leadLCtrl) m_leadLCtrl->ChangeValue(Wx(FmtD(p.lead_len_nom_mm, 2)));
    if (m_leadWCtrl) m_leadWCtrl->ChangeValue(Wx(FmtD(p.lead_wid_nom_mm, 2)));
    if (m_ovrPadLCtrl) m_ovrPadLCtrl->ChangeValue(Wx(FmtD(p.override_pad_l_mm, 2)));
    if (m_ovrPadWCtrl) m_ovrPadWCtrl->ChangeValue(Wx(FmtD(p.override_pad_w_mm, 2)));
    if (m_bgaRowsCtrl) m_bgaRowsCtrl->ChangeValue(wxString::Format("%d", p.bga_rows));
    if (m_bgaColsCtrl) m_bgaColsCtrl->ChangeValue(wxString::Format("%d", p.bga_cols));
    if (m_epWCtrl) m_epWCtrl->ChangeValue(Wx(FmtD(p.ep_w_mm, 2)));
    if (m_epHCtrl) m_epHCtrl->ChangeValue(Wx(FmtD(p.ep_h_mm, 2)));
    if (m_viaGridCtrl)
        m_viaGridCtrl->ChangeValue(wxString::Format("%dx%d", p.thermal_via_rows, p.thermal_via_cols));

    if (m_epToggleBtn) m_epToggleBtn->SetActive(p.has_exposed_pad);
    if (m_dualRowBtn) m_dualRowBtn->SetActive(p.conn_rows == 2);
    if (m_shieldPegBtn) m_shieldPegBtn->SetActive(p.add_shield_pegs);
    m_updatingUi = false;
}

library::IpcFootprintParams LIXTEEN_FOOTPRINT_WIZARD_DIALOG::readParamsFromControls() const
{
    library::IpcFootprintParams p = m_params;
    if (m_nameCtrl) p.custom_name = Utf8(m_nameCtrl->GetValue().Trim(true).Trim(false));
    p.pin_count             = std::clamp(ParseInt(m_pinsCtrl, p.pin_count), 1, 512);
    p.pitch_mm              = std::clamp(ParseDouble(m_pitchCtrl, p.pitch_mm), 0.25, 10.0);
    p.solder_mask_margin_mm = std::clamp(ParseDouble(m_maskMargCtrl, p.solder_mask_margin_mm), -0.15, 0.20);
    p.body_w_mm             = std::clamp(ParseDouble(m_bodyWCtrl, p.body_w_mm), 0.30, 120.0);
    p.body_h_mm             = std::clamp(ParseDouble(m_bodyHCtrl, p.body_h_mm), 0.30, 120.0);
    p.body_z_mm             = std::clamp(ParseDouble(m_bodyZCtrl, p.body_z_mm), 0.20, 40.0);
    p.lead_span_nom_mm      = std::clamp(ParseDouble(m_spanCtrl, p.lead_span_nom_mm), 0.30, 140.0);
    p.lead_span_tol_mm      = std::clamp(ParseDouble(m_spanTolCtrl, p.lead_span_tol_mm), 0.0, 2.0);
    p.lead_len_nom_mm       = std::clamp(ParseDouble(m_leadLCtrl, p.lead_len_nom_mm), 0.10, 10.0);
    p.lead_wid_nom_mm       = std::clamp(ParseDouble(m_leadWCtrl, p.lead_wid_nom_mm), 0.08, 6.0);
    p.override_pad_l_mm     = std::max(0.0, ParseDouble(m_ovrPadLCtrl, 0.0));
    p.override_pad_w_mm     = std::max(0.0, ParseDouble(m_ovrPadWCtrl, 0.0));
    p.bga_rows              = std::clamp(ParseInt(m_bgaRowsCtrl, p.bga_rows), 2, 32);
    p.bga_cols              = std::clamp(ParseInt(m_bgaColsCtrl, p.bga_cols), 2, 32);
    p.ep_w_mm               = std::clamp(ParseDouble(m_epWCtrl, p.ep_w_mm), 0.40, 40.0);
    p.ep_h_mm               = std::clamp(ParseDouble(m_epHCtrl, p.ep_h_mm), 0.40, 40.0);

    if (m_viaGridCtrl)
    {
        const std::string vg = Utf8(m_viaGridCtrl->GetValue());
        const size_t      xp = vg.find_first_of("xX*×,");
        if (xp != std::string::npos)
        {
            try
            {
                p.thermal_via_rows = std::clamp(std::stoi(vg.substr(0, xp)), 0, 5);
                p.thermal_via_cols = std::clamp(std::stoi(vg.substr(xp + 1)), 0, 5);
            }
            catch (...) {}
        }
    }
    return p;
}

void LIXTEEN_FOOTPRINT_WIZARD_DIALOG::updateContextualFieldVisibility()
{
    if (m_irregRowPanel)
    {
        m_irregRowPanel->Show(m_params.archetype == library::IpcPackageArchetype::IrregularPad);
    }
    if (m_archCard) m_archCard->Layout();
    if (m_leftScroll) m_leftScroll->FitInside();
}

void LIXTEEN_FOOTPRINT_WIZARD_DIALOG::recomputeAndRefreshPreview()
{
    const library::IpcFootprintParams cur = readParamsFromControls();
    m_lastResult = library::ComputeIpc7351Footprint(cur);

    if (m_previewCanvas) m_previewCanvas->SetData(cur, m_lastResult);

    const char* revStr = (cur.revision == library::IpcStandardRevision::IPC_7351A)
                             ? "IPC-7351A"
                             : (cur.revision == library::IpcStandardRevision::IPC_7351B ? "IPC-7351B" : "IPC-7351C");
    if (m_ipcBadge)
    {
        m_ipcBadge->SetBadge(wxString::FromUTF8(std::string(revStr) + " · " + m_lastResult.ipc_density_code),
                             MacBadgeTone::Accent, true);
    }

    if (m_resolvedNameLbl)
    {
        m_resolvedNameLbl->SetLabel(Wx("封装标准名：" + m_lastResult.resolved_name));
    }
    if (m_metricsLbl)
    {
        std::ostringstream os;
        os << "焊盘: " << FmtD(m_lastResult.pad_length_mm, 2) << " × " << FmtD(m_lastResult.pad_width_mm, 2)
           << " mm   |   外跨距 Z_max: " << FmtD(m_lastResult.z_max_mm, 2)
           << " mm   |   内距 G_min: " << FmtD(m_lastResult.g_min_mm, 2) << " mm\n"
           << "信号焊盘: " << m_lastResult.signal_pad_count
           << (m_lastResult.thermal_via_count > 0 ? (" + 散热过孔 " + std::to_string(m_lastResult.thermal_via_count)) : "")
           << "   |   装配边界 CrtYd: " << FmtD(m_lastResult.crtyd_w_mm, 2) << " × " << FmtD(m_lastResult.crtyd_h_mm, 2)
           << " mm   |   最小间距: " << FmtD(m_lastResult.min_pad_gap_mm, 2)
           << " mm（阻焊桥 " << FmtD(m_lastResult.solder_mask_dam_mm, 3) << " mm）\n"
           << "同步导出 3D 模型: ISO-10303-21 STEP AP214 (.step) + VRML 2.0 (.wrl)";
        m_metricsLbl->SetLabel(Wx(os.str()));
    }
    if (m_warnLbl)
    {
        if (m_lastResult.warnings.empty())
        {
            m_warnLbl->SetLabel(wxString::FromUTF8("✓ IPC-7351 焊盘与阻焊桥校验通过，可直接生成并入库"));
            const auto pal = GetMacPalette(m_dark);
            m_warnLbl->SetForegroundColour(pal.statusGreen);
        }
        else
        {
            m_warnLbl->SetLabel(Wx("⚠ " + m_lastResult.warnings.front()));
            const auto pal = GetMacPalette(m_dark);
            m_warnLbl->SetForegroundColour(pal.statusAmber);
        }
    }
    if (m_readoutCard) m_readoutCard->Layout();
}

bool LIXTEEN_FOOTPRINT_WIZARD_DIALOG::TriggerGenerateAndSave(bool aWriteToProjectLib, std::string* aOutErr)
{
    if (!m_host)
    {
        if (aOutErr) *aOutErr = "工作台宿主未就绪";
        return false;
    }
    const library::IpcFootprintParams cur = readParamsFromControls();
    std::string fpid, fpName, err;
    std::filesystem::path modPath, stepPath;
    if (!m_host->GenerateAndRegisterIpc7351Footprint(
            cur, aWriteToProjectLib, fpid, fpName, modPath, stepPath, &err))
    {
        if (aOutErr) *aOutErr = err;
        return false;
    }
    m_createdFpid     = fpid;
    m_createdFpName   = fpName;
    m_createdModPath  = modPath;
    m_createdStepPath = stepPath;
    setStatus(Wx("✓ 已生成封装 " + fpid + " 与 3D STEP 模型并写入 SQLite 库"));
    return true;
}

void LIXTEEN_FOOTPRINT_WIZARD_DIALOG::setStatus(const wxString& aMsg, bool aWarn)
{
    if (!m_statusLbl) return;
    const auto pal = GetMacPalette(m_dark);
    m_statusLbl->SetLabel(aMsg);
    m_statusLbl->SetForegroundColour(aWarn ? pal.statusAmber : pal.textSecondary);
}

void LIXTEEN_FOOTPRINT_WIZARD_DIALOG::applyTheme(bool aDark)
{
    m_dark = aDark;
    const auto pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    if (m_leftScroll) m_leftScroll->SetBackgroundColour(pal.surfaceBg);

    auto styleCard = [&](MacCardPanel* c) {
        if (c) c->SetCardColours(pal.cardBg, pal.hairline);
    };
    styleCard(m_archCard);
    styleCard(m_dimsCard);
    styleCard(m_extraCard);
    styleCard(m_previewCard);
    styleCard(m_readoutCard);

    for (auto* sh : m_inputShells)
    {
        if (sh) sh->SetCardColours(pal.inputBg, pal.btnCapsuleBorder);
    }

    auto styleEdit = [&](wxTextCtrl* ed) {
        if (!ed) return;
        ed->SetBackgroundColour(pal.inputBg);
        ed->SetForegroundColour(pal.textPrimary);
    };
    styleEdit(m_nameCtrl);
    styleEdit(m_pinsCtrl);
    styleEdit(m_pitchCtrl);
    styleEdit(m_bgaRowsCtrl);
    styleEdit(m_bgaColsCtrl);
    styleEdit(m_bodyWCtrl);
    styleEdit(m_bodyHCtrl);
    styleEdit(m_bodyZCtrl);
    styleEdit(m_spanCtrl);
    styleEdit(m_spanTolCtrl);
    styleEdit(m_leadLCtrl);
    styleEdit(m_leadWCtrl);
    styleEdit(m_ovrPadLCtrl);
    styleEdit(m_ovrPadWCtrl);
    styleEdit(m_maskMargCtrl);
    styleEdit(m_epWCtrl);
    styleEdit(m_epHCtrl);
    styleEdit(m_viaGridCtrl);

    if (m_irregRowPanel) m_irregRowPanel->SetBackgroundColour(pal.cardBg);
    if (m_titleLbl) m_titleLbl->SetForegroundColour(pal.textPrimary);
    if (m_subLbl) m_subLbl->SetForegroundColour(pal.textSecondary);
    if (m_resolvedNameLbl) m_resolvedNameLbl->SetForegroundColour(pal.textPrimary);
    if (m_metricsLbl) m_metricsLbl->SetForegroundColour(pal.textSecondary);
    if (m_statusLbl) m_statusLbl->SetForegroundColour(pal.textSecondary);

    for (auto* b : m_archBtns) if (b) b->ApplyTheme(aDark);
    for (auto* b : m_irregBtns) if (b) b->ApplyTheme(aDark);
    if (m_epToggleBtn) m_epToggleBtn->ApplyTheme(aDark);
    if (m_dualRowBtn) m_dualRowBtn->ApplyTheme(aDark);
    if (m_shieldPegBtn) m_shieldPegBtn->ApplyTheme(aDark);
    if (m_densitySeg) m_densitySeg->ApplyTheme(aDark);
    if (m_revSeg) m_revSeg->ApplyTheme(aDark);
    if (m_targetSeg) m_targetSeg->ApplyTheme(aDark);
    if (m_ipcBadge) m_ipcBadge->ApplyTheme(aDark);
    if (m_previewCanvas) m_previewCanvas->ApplyTheme(aDark);
    if (m_resetBtn) m_resetBtn->ApplyTheme(aDark);
    if (m_cancelBtn) m_cancelBtn->ApplyTheme(aDark);
    if (m_generateBtn) m_generateBtn->ApplyTheme(aDark);

    // Ensure all section & field labels pick up theme text color
    std::function<void(wxWindow*)> syncLabels = [&](wxWindow* w)
    {
        if (!w) return;
        for (wxWindow* ch : w->GetChildren())
        {
            if (auto* st = dynamic_cast<wxStaticText*>(ch))
            {
                if (st != m_warnLbl && st != m_subLbl && st != m_metricsLbl && st != m_statusLbl)
                    st->SetForegroundColour(pal.textPrimary);
            }
            syncLabels(ch);
        }
    };
    syncLabels(m_leftScroll);
    recomputeAndRefreshPreview();
    Refresh(true);
}

}  // namespace lixteen::wb
