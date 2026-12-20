#include "kicad_wb/lixteen_symbol_wizard_dialog.h"
#include "kicad_wb/lixteen_footprint_wizard_dialog.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"

#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/menu.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace lixteen::wb
{

namespace
{

inline std::string Utf8(const wxString& s) { return lixteen::wb::SafeUtf8(s); }
using lixteen::wb::Wx;

wxColour PinGroupAccent(const std::string& grp, bool dark)
{
    if (grp == "Power" || grp == "PowerOut") return dark ? wxColour(244, 108, 102) : wxColour(204, 48, 42);
    if (grp == "GND") return dark ? wxColour(146, 160, 180) : wxColour(94, 106, 124);
    if (grp == "DiffPair" || grp == "USB") return dark ? wxColour(188, 126, 255) : wxColour(134, 62, 212);
    if (grp == "Clock" || grp == "Control" || grp == "Debug") return dark ? wxColour(245, 182, 66) : wxColour(188, 120, 0);
    if (grp == "I2C" || grp == "SPI" || grp == "UART") return dark ? wxColour(64, 198, 212) : wxColour(12, 138, 156);
    if (grp == "NC") return dark ? wxColour(118, 124, 136) : wxColour(142, 148, 160);
    return dark ? wxColour(86, 174, 255) : wxColour(28, 106, 206);
}

}  // namespace

// ============================================================================
// Virtual Pin Table List with Click-to-Cycle Side & Group Badges
// ============================================================================
class TabularPinsListBox : public wxVListBox
{
public:
    TabularPinsListBox(LIXTEEN_SYMBOL_WIZARD_DIALOG* aOwner, wxWindow* aParent)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
        , m_owner(aOwner)
    {
        SetMinSize(FromDIP(wxSize(380, 155)));
        Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& e) {
            const int row = VirtualHitTest(e.GetPosition().y);
            if (row >= 0 && m_owner && static_cast<size_t>(row) < m_owner->m_pins.size())
            {
                auto& p = m_owner->m_pins[static_cast<size_t>(row)];
                if (p.side == "left") p.side = "right";
                else if (p.side == "right") p.side = "top";
                else if (p.side == "top") p.side = "bottom";
                else p.side = "left";
                m_owner->refreshPinListAndPreview();
            }
        });
    }

    void RefreshCount()
    {
        SetItemCount(m_owner ? m_owner->m_pins.size() : 0);
        Refresh(false);
    }

    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        const auto pal = GetMacPalette(aDark);
        SetBackgroundColour(pal.cardBg);
        Refresh(false);
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(28)); }

    void OnDrawBackground(wxDC& dc, const wxRect& rect, size_t n) const override
    {
        const auto pal = GetMacPalette(m_dark);
        wxColour bg = (n % 2 == 0) ? pal.cardBg
                                   : (m_dark ? wxColour(32, 36, 44) : wxColour(244, 246, 250));
        if (IsSelected(n)) bg = pal.accentSoftBg;
        dc.SetBrush(wxBrush(bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(rect);
    }

    void OnDrawItem(wxDC& dc, const wxRect& rect, size_t n) const override
    {
        if (!m_owner || n >= m_owner->m_pins.size()) return;
        const auto& p   = m_owner->m_pins[n];
        const auto  pal = GetMacPalette(m_dark);

        wxFont f = GetFont();
        f.SetPointSize(8);
        dc.SetFont(f);

        const int yMid = rect.y + (rect.height - dc.GetCharHeight()) / 2;
        const int x0   = rect.x + FromDIP(8);

        // Pin number
        dc.SetTextForeground(pal.textSecondary);
        dc.DrawText(Wx(p.number), x0, yMid);

        // Pin name (bold)
        wxFont fb = f;
        fb.SetWeight(wxFONTWEIGHT_BOLD);
        dc.SetFont(fb);
        dc.SetTextForeground(pal.textPrimary);
        dc.DrawText(Wx(p.name), x0 + FromDIP(40), yMid);

        // Electrical type
        dc.SetFont(f);
        dc.SetTextForeground(pal.textSecondary);
        dc.DrawText(Wx(p.electrical_type), x0 + FromDIP(165), yMid);

        // Side
        const std::string sideCn = (p.side == "left") ? "左"
                                   : (p.side == "right" ? "右"
                                                        : (p.side == "top" ? "顶" : (p.side == "bottom" ? "底" : "自动")));
        dc.DrawText(Wx(sideCn), x0 + FromDIP(262), yMid);

        // Group badge pill
        const wxColour grpCol = PinGroupAccent(p.group, m_dark);
        const wxString grpLbl = Wx(p.is_diff_pair ? (p.group + " ±") : p.group);
        dc.SetTextForeground(grpCol);
        dc.DrawText(grpLbl, x0 + FromDIP(302), yMid);
    }

private:
    LIXTEEN_SYMBOL_WIZARD_DIALOG* m_owner = nullptr;
    bool                          m_dark  = true;
};

// ============================================================================
// High-DPI Live Schematic Symbol Preview Canvas (Lixteen Transparent Red-Border Style)
// ============================================================================
class SymbolLivePreviewCanvas : public wxPanel
{
public:
    SymbolLivePreviewCanvas(wxWindow* aParent, bool aDark)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_dark(aDark)
    {
        SetMinSize(FromDIP(wxSize(380, 360)));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &SymbolLivePreviewCanvas::onPaint, this);
    }

    void SetData(const std::string& aSymName,
                 const std::string& aPrefix,
                 const std::string& aValue,
                 const library::SymbolPreviewGeometry& aGeom)
    {
        m_symName = aSymName;
        m_prefix  = aPrefix;
        m_value   = aValue;
        m_geom    = aGeom;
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

        const wxColour bg      = m_dark ? wxColour(17, 20, 27) : wxColour(250, 251, 253);
        const wxColour gridCol = m_dark ? wxColour(32, 38, 48) : wxColour(230, 235, 242);
        dc.SetBrush(wxBrush(bg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.GetWidth(), sz.GetHeight());

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const double W = sz.GetWidth();
        const double H = sz.GetHeight();

        // Compute world bounds around body + pins + labels (leave headroom for Ref/Value above top pins)
        double minX = -m_geom.body_w_mm * 0.5 - 8.0;
        double maxX =  m_geom.body_w_mm * 0.5 + 8.0;
        double minY = -m_geom.body_h_mm * 0.5 - 10.0;
        double maxY =  m_geom.body_h_mm * 0.5 + 8.0;
        for (const auto& p : m_geom.pins)
        {
            minX = std::min(minX, p.x_mm - 5.0);
            maxX = std::max(maxX, p.x_mm + 5.0);
            minY = std::min(minY, p.y_mm - 7.5);
            maxY = std::max(maxY, p.y_mm + 5.5);
        }

        const double padPx = FromDIP(24);
        const double scale = std::min((W - 2.0 * padPx) / std::max(10.0, maxX - minX),
                                      (H - 2.0 * padPx) / std::max(10.0, maxY - minY));
        const double cx = W * 0.5 - (minX + maxX) * 0.5 * scale;
        const double cy = H * 0.5 - (minY + maxY) * 0.5 * scale;
        auto toSx = [&](double xMm) { return cx + xMm * scale; };
        auto toSy = [&](double yMm) { return cy + yMm * scale; };

        // Subtle 2.54mm (100mil) schematic grid dots
        gc->SetPen(wxPen(gridCol, 1));
        const double step = 2.54;
        for (double x = std::floor(minX / step) * step; x <= maxX; x += step)
        {
            const double sx = toSx(x);
            if (sx >= 0 && sx <= W) gc->StrokeLine(sx, 0, sx, H);
        }
        for (double y = std::floor(minY / step) * step; y <= maxY; y += step)
        {
            const double sy = toSy(y);
            if (sy >= 0 && sy <= H) gc->StrokeLine(0, sy, W, sy);
        }

        // Lixteen transparent body with classic #800000 crimson border
        const double bx0 = toSx(-m_geom.body_w_mm * 0.5);
        const double by0 = toSy(-m_geom.body_h_mm * 0.5);
        const double bw  = m_geom.body_w_mm * scale;
        const double bh  = m_geom.body_h_mm * scale;

        gc->SetBrush(wxBrush(m_dark ? wxColour(36, 26, 30, 80) : wxColour(255, 252, 248, 120)));
        gc->SetPen(wxPen(m_dark ? wxColour(220, 84, 84) : wxColour(128, 0, 0), 2.0));
        gc->DrawRectangle(bx0, by0, bw, bh);

        // Reference & Value header placed cleanly above top pin tips (never colliding with top stems)
        double topClearY = by0;
        for (const auto& p : m_geom.pins)
        {
            if (p.side == "top")
                topClearY = std::min(topClearY, toSy(p.y_mm));
        }
        wxFont hdrFont = GetFont();
        hdrFont.SetPointSize(9);
        hdrFont.SetWeight(wxFONTWEIGHT_BOLD);
        gc->SetFont(hdrFont, m_dark ? wxColour(114, 186, 255) : wxColour(22, 62, 138));
        const wxString refStr = Wx((m_prefix.empty() ? "U" : m_prefix) + "?  " + (m_value.empty() ? m_symName : m_value));
        double tw = 0, th = 0;
        gc->GetTextExtent(refStr, &tw, &th);
        gc->DrawText(refStr, bx0 + (bw - tw) * 0.5, std::max(4.0, topClearY - th - FromDIP(6)));

        // Draw every pin with group tint & diff-pair badge
        wxFont pinFont = GetFont();
        pinFont.SetPointSize(std::clamp(static_cast<int>(scale * 0.95), 6, 9));
        wxFont numFont = pinFont;
        numFont.SetPointSize(std::max(6, pinFont.GetPointSize() - 1));

        for (const auto& p : m_geom.pins)
        {
            const double px = toSx(p.x_mm);
            const double py = toSy(p.y_mm);
            const double ax = toSx(p.body_x_mm);
            const double ay = toSy(p.body_y_mm);

            const wxColour pCol = PinGroupAccent(p.group, m_dark);
            gc->SetPen(wxPen(m_dark ? wxColour(210, 218, 232) : wxColour(26, 30, 38), 1.4));
            gc->StrokeLine(px, py, ax, ay);

            // Pin tip dot
            gc->SetBrush(wxBrush(pCol));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawEllipse(px - 2.2, py - 2.2, 4.4, 4.4);

            // Pin number + name
            const wxString nLbl = Wx(p.name);
            const wxString pNum = Wx(p.number);
            double nw = 0, nh = 0, mw = 0, mh = 0;
            gc->SetFont(pinFont, pCol);
            gc->GetTextExtent(nLbl, &nw, &nh);
            gc->SetFont(numFont, m_dark ? wxColour(156, 166, 184) : wxColour(94, 102, 118));
            gc->GetTextExtent(pNum, &mw, &mh);

            if (p.side == "left")
            {
                gc->SetFont(pinFont, pCol);
                gc->DrawText(nLbl, ax + 3.0, ay - nh * 0.5);
                gc->SetFont(numFont, m_dark ? wxColour(156, 166, 184) : wxColour(94, 102, 118));
                gc->DrawText(pNum, px + (ax - px) * 0.5 - mw * 0.5, ay - mh - 1.5);
            }
            else if (p.side == "right")
            {
                gc->SetFont(pinFont, pCol);
                gc->DrawText(nLbl, ax - nw - 3.0, ay - nh * 0.5);
                gc->SetFont(numFont, m_dark ? wxColour(156, 166, 184) : wxColour(94, 102, 118));
                gc->DrawText(pNum, ax + (px - ax) * 0.5 - mw * 0.5, ay - mh - 1.5);
            }
            else if (p.side == "top")
            {
                constexpr double kHalfPi = 1.5707963267948966;
                gc->SetFont(pinFont, pCol);
                gc->PushState();
                gc->Translate(ax, ay + 3.5 + nw);
                gc->Rotate(-kHalfPi);
                gc->DrawText(nLbl, 0.0, -nh * 0.5);
                gc->PopState();
                gc->SetFont(numFont, m_dark ? wxColour(156, 166, 184) : wxColour(94, 102, 118));
                gc->DrawText(pNum, ax - mw - 2.5, py + (ay - py) * 0.5 - mh * 0.5);
            }
            else
            {
                constexpr double kHalfPi = 1.5707963267948966;
                gc->SetFont(pinFont, pCol);
                gc->PushState();
                gc->Translate(ax, ay - 3.5);
                gc->Rotate(-kHalfPi);
                gc->DrawText(nLbl, 0.0, -nh * 0.5);
                gc->PopState();
                gc->SetFont(numFont, m_dark ? wxColour(156, 166, 184) : wxColour(94, 102, 118));
                gc->DrawText(pNum, ax - mw - 2.5, ay + (py - ay) * 0.5 - mh * 0.5);
            }
        }

        // Bottom legend
        wxFont lgFont = GetFont();
        lgFont.SetPointSize(8);
        gc->SetFont(lgFont, m_dark ? wxColour(140, 152, 174) : wxColour(94, 106, 126));
        gc->DrawText(wxString::FromUTF8("● 红: 电源   ● 紫: 差分/USB   ● 黄: 时钟/控制/调试   ● 青: 总线   ● 蓝: GPIO   （双击左侧引脚行可切换方位）"),
                     FromDIP(10), H - FromDIP(20));
    }

    bool                           m_dark = true;
    std::string                    m_symName;
    std::string                    m_prefix;
    std::string                    m_value;
    library::SymbolPreviewGeometry m_geom;
};

// ============================================================================
// LIXTEEN_SYMBOL_WIZARD_DIALOG
// ============================================================================
LIXTEEN_SYMBOL_WIZARD_DIALOG::LIXTEEN_SYMBOL_WIZARD_DIALOG(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    const std::string&      aInitialPreset)
    : wxDialog(aParent, wxID_ANY,
               wxString::FromUTF8("芯片快速制表建库向导（CSV/粘贴 · 智能分组排脚 · 关联封装）"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Header
    {
        auto* hdr = new wxBoxSizer(wxHORIZONTAL);
        auto* col = new wxBoxSizer(wxVERTICAL);
        m_titleLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("芯片快速制表建库向导"));
        wxFont tf = m_titleLbl->GetFont();
        tf.SetPointSize(tf.GetPointSize() + 4);
        tf.SetWeight(wxFONTWEIGHT_BOLD);
        m_titleLbl->SetFont(tf);
        col->Add(m_titleLbl, 0, wxBOTTOM, FromDIP(2));

        m_subLbl = new wxStaticText(this, wxID_ANY,
                                    wxString::FromUTF8("支持数据手册/Excel 表格粘贴，自动识别电源、地、时钟、差分对与 GPIO 分组排脚并绑定封装入库"));
        wxFont sf = m_subLbl->GetFont();
        sf.SetPointSize((std::max)(8, sf.GetPointSize() - 1));
        m_subLbl->SetFont(sf);
        col->Add(m_subLbl, 0);
        hdr->Add(col, 1, wxALIGN_CENTER_VERTICAL);

        m_pinBadge = new MacStatusBadge(this, wxString::FromUTF8("0 引脚"), MacBadgeTone::Accent, true);
        hdr->Add(m_pinBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_diffBadge = new MacStatusBadge(this, wxString::FromUTF8("0 差分对"), MacBadgeTone::Neutral, false);
        hdr->Add(m_diffBadge, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
    }

    auto makeInput = [&](wxWindow* parent, const char* lblUtf8, wxTextCtrl*& outCtrl, int wDip = 110) -> wxSizer*
    {
        auto* v = new wxBoxSizer(wxVERTICAL);
        auto* l = new wxStaticText(parent, wxID_ANY, wxString::FromUTF8(lblUtf8));
        wxFont lf = l->GetFont();
        lf.SetPointSize((std::max)(8, lf.GetPointSize() - 1));
        l->SetFont(lf);
        v->Add(l, 0, wxBOTTOM, FromDIP(2));

        auto* sh = new MacCardPanel(parent, 6);
        m_inputShells.push_back(sh);
        auto* ss = new wxBoxSizer(wxHORIZONTAL);
        outCtrl = new wxTextCtrl(sh, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                 FromDIP(wxSize(wDip, 22)), wxNO_BORDER);
        outCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            if (!m_updatingUi) refreshPinListAndPreview();
        });
        ss->Add(outCtrl, 1, wxEXPAND | wxALL, FromDIP(4));
        sh->SetSizer(ss);
        v->Add(sh, 0, wxEXPAND);
        return v;
    };

    // 2. Main Split Body
    auto* body    = new wxBoxSizer(wxHORIZONTAL);
    auto* leftCol = new wxBoxSizer(wxVERTICAL);
    leftCol->SetMinSize(FromDIP(wxSize(510, 500)));

    // Card 1: Symbol & BOM Metadata + Linked Footprint
    m_metaCard = new MacCardPanel(this, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);
        auto* sec = new wxStaticText(m_metaCard, wxID_ANY, wxString::FromUTF8("1. 符号信息、BOM 料号与关联封装"));
        wxFont sf = sec->GetFont();
        sf.SetWeight(wxFONTWEIGHT_BOLD);
        sec->SetFont(sf);
        cs->Add(sec, 0, wxBOTTOM, FromDIP(6));

        auto* g = new wxFlexGridSizer(0, 3, FromDIP(5), FromDIP(8));
        g->AddGrowableCol(0, 1);
        g->AddGrowableCol(1, 1);
        g->AddGrowableCol(2, 1);
        g->Add(makeInput(m_metaCard, "符号名", m_symNameCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_metaCard, "位号前缀", m_prefixCtrl, 60), 1, wxEXPAND);
        g->Add(makeInput(m_metaCard, "默认值/型号", m_valueCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_metaCard, "MPN 厂商料号", m_mpnCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_metaCard, "LCSC 编号", m_lcscCtrl), 1, wxEXPAND);
        g->Add(makeInput(m_metaCard, "制造商", m_mfrCtrl), 1, wxEXPAND);
        cs->Add(g, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* fpRow = new wxBoxSizer(wxHORIZONTAL);
        fpRow->Add(makeInput(m_metaCard, "关联 PCB 封装 (库:封装名)", m_fpCtrl, 220), 1, wxEXPAND | wxRIGHT, FromDIP(6));

        auto* fpBtnsCol = new wxBoxSizer(wxVERTICAL);
        fpBtnsCol->AddSpacer(FromDIP(16));
        auto* fpBtns = new wxBoxSizer(wxHORIZONTAL);
        m_pickFpBtn = new MacToolbarButton(m_metaCard, wxID_ANY, wxString::FromUTF8("选封装"),
                                           MacIconId::PcbBoard, MacButtonVariant::Capsule);
        m_pickFpBtn->SetMinHeightDip(28);
        m_pickFpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { pickFootprintForSymbol(); });
        fpBtns->Add(m_pickFpBtn, 0, wxRIGHT, FromDIP(4));

        m_ipcFpBtn = new MacToolbarButton(m_metaCard, wxID_ANY, wxString::FromUTF8("IPC新建"),
                                          MacIconId::PartsDb, MacButtonVariant::TintedAccent);
        m_ipcFpBtn->SetMinHeightDip(28);
        m_ipcFpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openIpcFootprintWizardForSymbol(); });
        fpBtns->Add(m_ipcFpBtn, 0);
        fpBtnsCol->Add(fpBtns, 0);
        fpRow->Add(fpBtnsCol, 0, wxALIGN_BOTTOM);
        cs->Add(fpRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        cs->Add(makeInput(m_metaCard, "Datasheet 数据手册链接（可选）", m_dsCtrl, 360), 0, wxEXPAND);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(cs, 1, wxEXPAND | wxALL, FromDIP(10));
        m_metaCard->SetSizer(wrap);
    }
    leftCol->Add(m_metaCard, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Card 2: CSV / Clipboard Paste + Smart Grouping
    m_pasteCard = new MacCardPanel(this, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);
        auto* topRow = new wxBoxSizer(wxHORIZONTAL);
        auto* sec = new wxStaticText(m_pasteCard, wxID_ANY, wxString::FromUTF8("2. 引脚表粘贴 (CSV / Excel / 手册表格)"));
        wxFont sf = sec->GetFont();
        sf.SetWeight(wxFONTWEIGHT_BOLD);
        sec->SetFont(sf);
        topRow->Add(sec, 1, wxALIGN_CENTER_VERTICAL);

        struct PresetDef { const char* id; const char* lbl; };
        const PresetDef presets[] = {
            {"mcu_32",  "MCU 32P"},
            {"buck_24", "快充 24P"},
            {"usbc_16", "USB-C"},
            {"opamp_8", "双运放"},
        };
        for (const auto& pr : presets)
        {
            auto* b = new MacToolbarButton(m_pasteCard, wxID_ANY, wxString::FromUTF8(pr.lbl),
                                           MacIconId::None, MacButtonVariant::Ghost);
            b->SetMinHeightDip(22);
            std::string pid = pr.id;
            b->Bind(wxEVT_BUTTON, [this, pid](wxCommandEvent&) { LoadPreset(pid); });
            topRow->Add(b, 0, wxLEFT, FromDIP(2));
            m_presetBtns.push_back(b);
        }
        cs->Add(topRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* csvShell = new MacCardPanel(m_pasteCard, 6);
        m_inputShells.push_back(csvShell);
        auto* csvSz = new wxBoxSizer(wxHORIZONTAL);
        m_csvCtrl = new wxTextCtrl(csvShell, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   FromDIP(wxSize(460, 88)), wxTE_MULTILINE | wxNO_BORDER);
        csvSz->Add(m_csvCtrl, 1, wxEXPAND | wxALL, FromDIP(4));
        csvShell->SetSizer(csvSz);
        cs->Add(csvShell, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* actRow = new wxBoxSizer(wxHORIZONTAL);
        m_pasteClipBtn = new MacToolbarButton(m_pasteCard, wxID_ANY, wxString::FromUTF8("粘贴剪贴板"),
                                              MacIconId::DocumentSheet, MacButtonVariant::Capsule);
        m_pasteClipBtn->SetMinHeightDip(26);
        m_pasteClipBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { importFromClipboard(); });
        actRow->Add(m_pasteClipBtn, 0, wxRIGHT, FromDIP(5));

        m_parseBtn = new MacToolbarButton(m_pasteCard, wxID_ANY, wxString::FromUTF8("解析表格"),
                                          MacIconId::Refresh, MacButtonVariant::Capsule);
        m_parseBtn->SetMinHeightDip(26);
        m_parseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            PastePinTableText(Utf8(m_csvCtrl->GetValue()), false);
        });
        actRow->Add(m_parseBtn, 0, wxRIGHT, FromDIP(5));

        m_autoGroupBtn = new MacToolbarButton(m_pasteCard, wxID_ANY, wxString::FromUTF8("智能分组排脚"),
                                              MacIconId::AiSparkles, MacButtonVariant::TintedAccent);
        m_autoGroupBtn->SetMinHeightDip(26);
        m_autoGroupBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { TriggerAutoGroup(); });
        actRow->Add(m_autoGroupBtn, 0, wxRIGHT, FromDIP(6));

        m_styleSeg = new MacSegmentedControl(
            m_pasteCard, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("电源顶/地底"), wxString::FromUTF8("电源置顶、GND 置底、信号左右排布")},
                {MacIconId::None, wxString::FromUTF8("全左右均衡"), wxString::FromUTF8("所有引脚按功能组均衡排布于左右两侧")},
            });
        m_styleSeg->SetSegmentMetricsDip(72, 26);
        m_styleSeg->SetSelectedIndex(0);
        m_styleSeg->SetOnChanged([this](int idx) {
            m_arrangeStyle = (idx == 0) ? library::PinArrangementStyle::PowerTopGndBottom
                                        : library::PinArrangementStyle::LeftRightOnly;
            TriggerAutoGroup();
        });
        actRow->Add(m_styleSeg, 1, wxALIGN_CENTER_VERTICAL);
        cs->Add(actRow, 0, wxEXPAND);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(cs, 1, wxEXPAND | wxALL, FromDIP(10));
        m_pasteCard->SetSizer(wrap);
    }
    leftCol->Add(m_pasteCard, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    // Card 3: Parsed & Grouped Pin Table
    m_tableCard = new MacCardPanel(this, 10);
    {
        auto* cs = new wxBoxSizer(wxVERTICAL);
        auto* hdrLbl = new wxStaticText(m_tableCard, wxID_ANY,
                                        wxString::FromUTF8("脚号      引脚名称                  电气类型              方位    功能分组"));
        wxFont hf = hdrLbl->GetFont();
        hf.SetPointSize(8);
        hf.SetWeight(wxFONTWEIGHT_BOLD);
        hdrLbl->SetFont(hf);
        cs->Add(hdrLbl, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        m_pinListBox = new TabularPinsListBox(this, m_tableCard);
        cs->Add(m_pinListBox, 1, wxEXPAND | wxALL, FromDIP(4));
        m_tableCard->SetSizer(cs);
    }
    leftCol->Add(m_tableCard, 1, wxEXPAND);

    body->Add(leftCol, 0, wxEXPAND | wxRIGHT, FromDIP(12));

    // Right Column: Live 2D Schematic Symbol Preview + Target Library
    auto* rightCol = new wxBoxSizer(wxVERTICAL);

    m_previewCard = new MacCardPanel(this, 10);
    {
        auto* ps = new wxBoxSizer(wxVERTICAL);
        m_previewCanvas = new SymbolLivePreviewCanvas(m_previewCard, m_dark);
        ps->Add(m_previewCanvas, 1, wxEXPAND | wxALL, FromDIP(6));
        m_previewCard->SetSizer(ps);
    }
    rightCol->Add(m_previewCard, 1, wxEXPAND | wxBOTTOM, FromDIP(8));

    m_summaryCard = new MacCardPanel(this, 10);
    {
        auto* ss = new wxBoxSizer(wxVERTICAL);
        m_summaryLbl = new wxStaticText(m_summaryCard, wxID_ANY, wxEmptyString);
        ss->Add(m_summaryLbl, 0, wxBOTTOM, FromDIP(8));

        m_targetSeg = new MacSegmentedControl(
            m_summaryCard, wxID_ANY,
            {
                {MacIconId::Schematic, wxString::FromUTF8("写入工程符号库 + SQLite BOM"), wxString::FromUTF8("写入当前工程 .kicad_sym 并注册 sym-lib-table 与 SQLite 物料库")},
                {MacIconId::PartsDb,   wxString::FromUTF8("写入个人全局库 + SQLite BOM"), wxString::FromUTF8("写入个人全局符号库，跨工程复用")},
            });
        m_targetSeg->SetSegmentMetricsDip(168, 28);
        m_targetSeg->SetSelectedIndex(0);
        m_targetSeg->SetOnChanged([this](int idx) { m_targetLibMode = idx; });
        ss->Add(m_targetSeg, 0, wxEXPAND);

        auto* wrap = new wxBoxSizer(wxVERTICAL);
        wrap->Add(ss, 1, wxEXPAND | wxALL, FromDIP(10));
        m_summaryCard->SetSizer(wrap);
    }
    rightCol->Add(m_summaryCard, 0, wxEXPAND);

    body->Add(rightCol, 1, wxEXPAND);
    root->Add(body, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    // 3. Footer
    {
        auto* ftr = new wxBoxSizer(wxHORIZONTAL);
        m_statusLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("粘贴引脚表后自动分组排脚，一键写入 .kicad_sym 并同步 BOM 库"));
        ftr->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_cancelBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("取消"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_cancelBtn->SetMinHeightDip(30);
        m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
        ftr->Add(m_cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_saveAndPlaceBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("入库并立即放置"),
                                                 MacIconId::PlaceComponent, MacButtonVariant::TintedAccent);
        m_saveAndPlaceBtn->SetMinHeightDip(30);
        m_saveAndPlaceBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            std::string err;
            if (TriggerGenerateAndSave(m_targetLibMode == 0, true, &err))
                EndModal(wxID_OK);
            else
                setStatus(Wx(err.empty() ? "建库失败" : err), true);
        });
        ftr->Add(m_saveAndPlaceBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_saveBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("一键生成符号并入 BOM 库"),
                                         MacIconId::Save, MacButtonVariant::PrimaryAccent);
        m_saveBtn->SetMinHeightDip(30);
        m_saveBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            std::string err;
            if (TriggerGenerateAndSave(m_targetLibMode == 0, false, &err))
                EndModal(wxID_OK);
            else
                setStatus(Wx(err.empty() ? "建库失败" : err), true);
        });
        ftr->Add(m_saveBtn, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(ftr, 0, wxEXPAND | wxALL, FromDIP(14));
    }

    SetSizer(root);
    SetMinSize(FromDIP(wxSize(960, 640)));
    SetSize(FromDIP(wxSize(1120, 730)));

    LoadPreset(aInitialPreset);
    applyTheme(m_dark);
    LixteenApplyAppWindowIcon(this);
    LixteenApplyWindowChromeTheme(this);
    CentreOnParent();
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::LoadPreset(const std::string& aPresetId)
{
    loadSpecIntoUi(library::MakePresetSymbolTableSpec(aPresetId));
    setStatus(wxString::FromUTF8("✓ 已载入预设模板并自动完成功能分组与差分对配对"));
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::loadSpecIntoUi(const library::SymbolTableSpec& s)
{
    m_updatingUi   = true;
    m_arrangeStyle = s.arrangement;
    m_pins         = s.pins;
    if (m_symNameCtrl) m_symNameCtrl->ChangeValue(Wx(s.symbol_name));
    if (m_prefixCtrl) m_prefixCtrl->ChangeValue(Wx(s.reference_prefix));
    if (m_valueCtrl) m_valueCtrl->ChangeValue(Wx(s.default_value));
    if (m_fpCtrl) m_fpCtrl->ChangeValue(Wx(s.footprint_fpid));
    if (m_mpnCtrl) m_mpnCtrl->ChangeValue(Wx(s.mpn));
    if (m_lcscCtrl) m_lcscCtrl->ChangeValue(Wx(s.lcsc_part));
    if (m_mfrCtrl) m_mfrCtrl->ChangeValue(Wx(s.manufacturer));
    if (m_dsCtrl) m_dsCtrl->ChangeValue(Wx(s.datasheet_url));
    if (m_csvCtrl) m_csvCtrl->ChangeValue(Wx(library::FormatPinTableCsv(m_pins)));
    if (m_styleSeg) m_styleSeg->SetSelectedIndex(static_cast<int>(m_arrangeStyle));
    m_updatingUi = false;
    refreshPinListAndPreview();
}

library::SymbolTableSpec LIXTEEN_SYMBOL_WIZARD_DIALOG::collectSpecFromUi() const
{
    library::SymbolTableSpec s;
    if (m_symNameCtrl) s.symbol_name = Utf8(m_symNameCtrl->GetValue().Trim(true).Trim(false));
    if (m_prefixCtrl) s.reference_prefix = Utf8(m_prefixCtrl->GetValue().Trim(true).Trim(false));
    if (m_valueCtrl) s.default_value = Utf8(m_valueCtrl->GetValue().Trim(true).Trim(false));
    if (m_fpCtrl) s.footprint_fpid = Utf8(m_fpCtrl->GetValue().Trim(true).Trim(false));
    if (m_mpnCtrl) s.mpn = Utf8(m_mpnCtrl->GetValue().Trim(true).Trim(false));
    if (m_lcscCtrl) s.lcsc_part = Utf8(m_lcscCtrl->GetValue().Trim(true).Trim(false));
    if (m_mfrCtrl) s.manufacturer = Utf8(m_mfrCtrl->GetValue().Trim(true).Trim(false));
    if (m_dsCtrl) s.datasheet_url = Utf8(m_dsCtrl->GetValue().Trim(true).Trim(false));
    if (s.symbol_name.empty()) s.symbol_name = s.default_value.empty() ? "Lixteen_Custom_IC" : s.default_value;
    if (s.default_value.empty()) s.default_value = s.symbol_name;
    if (s.reference_prefix.empty()) s.reference_prefix = "U";
    s.arrangement = m_arrangeStyle;
    s.pins        = m_pins;
    return s;
}

bool LIXTEEN_SYMBOL_WIZARD_DIALOG::PastePinTableText(const std::string& aRawText, bool aAutoGroupNow)
{
    const auto parsed = library::ParsePinTableText(aRawText);
    if (!parsed.ok)
    {
        setStatus(Wx(parsed.warnings.empty() ? "未能解析有效引脚" : parsed.warnings.front()), true);
        return false;
    }
    m_pins = aAutoGroupNow ? library::AutoGroupAndArrangePins(parsed.pins, m_arrangeStyle, false)
                           : parsed.pins;
    if (m_csvCtrl)
    {
        m_updatingUi = true;
        m_csvCtrl->ChangeValue(Wx(library::FormatPinTableCsv(m_pins)));
        m_updatingUi = false;
    }
    refreshPinListAndPreview();
    setStatus(Wx("✓ 已按 " + parsed.detected_delimiter + " 格式解析 " + std::to_string(m_pins.size()) +
                 " 个引脚（检出 " + std::to_string(parsed.detected_diff_pairs) + " 组差分对）"));
    return true;
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::TriggerAutoGroup()
{
    if (m_pins.empty()) return;
    m_pins = library::AutoGroupAndArrangePins(m_pins, m_arrangeStyle, false);
    if (m_csvCtrl)
    {
        m_updatingUi = true;
        m_csvCtrl->ChangeValue(Wx(library::FormatPinTableCsv(m_pins)));
        m_updatingUi = false;
    }
    refreshPinListAndPreview();
    setStatus(wxString::FromUTF8("✓ 已完成智能功能域分组与差分对相邻重排"));
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::SetMetadata(const std::string& aSymName,
                                               const std::string& aPrefix,
                                               const std::string& aValue,
                                               const std::string& aFootprintFpid,
                                               const std::string& aMpn,
                                               const std::string& aLcsc,
                                               const std::string& aManufacturer)
{
    m_updatingUi = true;
    if (m_symNameCtrl) m_symNameCtrl->ChangeValue(Wx(aSymName));
    if (m_prefixCtrl) m_prefixCtrl->ChangeValue(Wx(aPrefix));
    if (m_valueCtrl) m_valueCtrl->ChangeValue(Wx(aValue));
    if (m_fpCtrl) m_fpCtrl->ChangeValue(Wx(aFootprintFpid));
    if (m_mpnCtrl) m_mpnCtrl->ChangeValue(Wx(aMpn));
    if (m_lcscCtrl) m_lcscCtrl->ChangeValue(Wx(aLcsc));
    if (m_mfrCtrl) m_mfrCtrl->ChangeValue(Wx(aManufacturer));
    m_updatingUi = false;
    refreshPinListAndPreview();
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::refreshPinListAndPreview()
{
    const auto spec = collectSpecFromUi();
    (void)library::BuildSynthSymbolSpecFromTable(spec, &m_previewGeom);

    if (m_pinListBox) m_pinListBox->RefreshCount();
    if (m_previewCanvas)
        m_previewCanvas->SetData(spec.symbol_name, spec.reference_prefix, spec.default_value, m_previewGeom);

    if (m_pinBadge)
    {
        m_pinBadge->SetBadge(wxString::FromUTF8(std::to_string(m_pins.size()) + " 引脚"),
                             MacBadgeTone::Accent, true);
    }
    if (m_diffBadge)
    {
        m_diffBadge->SetBadge(wxString::FromUTF8(std::to_string(m_previewGeom.diff_pair_count) + " 差分对"),
                              m_previewGeom.diff_pair_count > 0 ? MacBadgeTone::Success : MacBadgeTone::Neutral,
                              m_previewGeom.diff_pair_count > 0);
    }
    if (m_summaryLbl)
    {
        std::ostringstream os;
        os << "排脚分布：左 " << m_previewGeom.left_count << "  ·  右 " << m_previewGeom.right_count
           << "  ·  顶(电源) " << m_previewGeom.top_count << "  ·  底(GND) " << m_previewGeom.bottom_count
           << "   |   符号框 " << static_cast<int>(std::round(m_previewGeom.body_w_mm))
           << "×" << static_cast<int>(std::round(m_previewGeom.body_h_mm)) << " mm\n"
           << "关联封装：" << (spec.footprint_fpid.empty() ? "未指定（可点击左侧「选封装」或「IPC新建」自动绑定）" : spec.footprint_fpid);
        m_summaryLbl->SetLabel(Wx(os.str()));
    }
    if (m_summaryCard) m_summaryCard->Layout();
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::importFromClipboard()
{
    if (!wxTheClipboard->Open())
    {
        setStatus(wxString::FromUTF8("无法读取系统剪贴板"), true);
        return;
    }
    wxTextDataObject data;
    const bool got = wxTheClipboard->GetData(data);
    wxTheClipboard->Close();
    if (!got || data.GetText().empty())
    {
        setStatus(wxString::FromUTF8("剪贴板中没有可粘贴的文本表格"), true);
        return;
    }
    PastePinTableText(Utf8(data.GetText()), true);
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::pickFootprintForSymbol()
{
    if (!m_host) return;
    std::string chosen;
    bool        fallback = false;
    std::string hintNl;
    for (size_t i = 0; i < m_pins.size(); ++i)
    {
        if (i > 0) hintNl.push_back('\t');
        hintNl += m_pins[i].number + " " + m_pins[i].name;
    }
    const std::string curFp = m_fpCtrl ? Utf8(m_fpCtrl->GetValue()) : std::string();
    if (m_host->ShowFootprintPickerModal(this, curFp, hintNl, chosen, &fallback) && !chosen.empty())
    {
        if (m_fpCtrl) m_fpCtrl->SetValue(Wx(chosen));
        setStatus(Wx("✓ 已关联封装：" + chosen));
    }
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::openIpcFootprintWizardForSymbol()
{
    if (!m_host) return;
    const int n = static_cast<int>(m_pins.size());
    auto initArch = library::IpcPackageArchetype::QFN_DFN;
    if (n <= 8) initArch = library::IpcPackageArchetype::SOP_SOIC;
    else if (n >= 48) initArch = library::IpcPackageArchetype::QFP_LQFP;

    LIXTEEN_FOOTPRINT_WIZARD_DIALOG dlg(this, m_host, initArch);
    auto prm = library::MakeDefaultIpcFootprintParams(initArch);
    if (n >= 4) prm.pin_count = n;
    dlg.SetParams(prm);
    if (dlg.ShowModal() == wxID_OK && !dlg.GetCreatedFootprintId().empty())
    {
        if (m_fpCtrl) m_fpCtrl->SetValue(Wx(dlg.GetCreatedFootprintId()));
        setStatus(Wx("✓ 已新建 IPC-7351 封装并自动关联：" + dlg.GetCreatedFootprintId()));
    }
}

bool LIXTEEN_SYMBOL_WIZARD_DIALOG::TriggerGenerateAndSave(bool aWriteToProjectLib,
                                                          bool aPlaceOnSchematic,
                                                          std::string* aOutErr)
{
    if (!m_host)
    {
        if (aOutErr) *aOutErr = "工作台宿主未就绪";
        return false;
    }
    const auto spec = collectSpecFromUi();
    std::string symLibId, partId, err;
    std::filesystem::path symLibPath;
    if (!m_host->GenerateAndRegisterTabularSymbol(
            spec, aWriteToProjectLib, symLibId, partId, symLibPath, &err))
    {
        if (aOutErr) *aOutErr = err;
        return false;
    }
    m_createdSymLibId   = symLibId;
    m_createdPartId     = partId;
    m_createdSymLibPath = symLibPath;
    if (aPlaceOnSchematic && !partId.empty())
    {
        (void)m_host->PlaceDatabasePartInSchematic(partId, false);
    }
    setStatus(Wx("✓ 已生成符号 " + symLibId + " 并写入本地 SQLite BOM 物料库 (" + partId + ")"));
    return true;
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::setStatus(const wxString& aMsg, bool aWarn)
{
    if (!m_statusLbl) return;
    const auto pal = GetMacPalette(m_dark);
    m_statusLbl->SetLabel(aMsg);
    m_statusLbl->SetForegroundColour(aWarn ? pal.statusAmber : pal.textSecondary);
}

void LIXTEEN_SYMBOL_WIZARD_DIALOG::applyTheme(bool aDark)
{
    m_dark = aDark;
    const auto pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);

    auto sc = [&](MacCardPanel* c) { if (c) c->SetCardColours(pal.cardBg, pal.hairline); };
    sc(m_metaCard);
    sc(m_pasteCard);
    sc(m_tableCard);
    sc(m_previewCard);
    sc(m_summaryCard);

    for (auto* sh : m_inputShells)
        if (sh) sh->SetCardColours(pal.inputBg, pal.btnCapsuleBorder);

    auto se = [&](wxTextCtrl* e) {
        if (!e) return;
        e->SetBackgroundColour(pal.inputBg);
        e->SetForegroundColour(pal.textPrimary);
    };
    se(m_symNameCtrl);
    se(m_prefixCtrl);
    se(m_valueCtrl);
    se(m_fpCtrl);
    se(m_mpnCtrl);
    se(m_lcscCtrl);
    se(m_mfrCtrl);
    se(m_dsCtrl);
    se(m_csvCtrl);

    if (m_titleLbl) m_titleLbl->SetForegroundColour(pal.textPrimary);
    if (m_subLbl) m_subLbl->SetForegroundColour(pal.textSecondary);
    if (m_summaryLbl) m_summaryLbl->SetForegroundColour(pal.textSecondary);
    if (m_statusLbl) m_statusLbl->SetForegroundColour(pal.textSecondary);

    for (auto* b : m_presetBtns) if (b) b->ApplyTheme(aDark);
    if (m_pickFpBtn) m_pickFpBtn->ApplyTheme(aDark);
    if (m_ipcFpBtn) m_ipcFpBtn->ApplyTheme(aDark);
    if (m_pasteClipBtn) m_pasteClipBtn->ApplyTheme(aDark);
    if (m_parseBtn) m_parseBtn->ApplyTheme(aDark);
    if (m_autoGroupBtn) m_autoGroupBtn->ApplyTheme(aDark);
    if (m_styleSeg) m_styleSeg->ApplyTheme(aDark);
    if (m_targetSeg) m_targetSeg->ApplyTheme(aDark);
    if (m_pinBadge) m_pinBadge->ApplyTheme(aDark);
    if (m_diffBadge) m_diffBadge->ApplyTheme(aDark);
    if (m_pinListBox) m_pinListBox->ApplyTheme(aDark);
    if (m_previewCanvas) m_previewCanvas->ApplyTheme(aDark);
    if (m_cancelBtn) m_cancelBtn->ApplyTheme(aDark);
    if (m_saveAndPlaceBtn) m_saveAndPlaceBtn->ApplyTheme(aDark);
    if (m_saveBtn) m_saveBtn->ApplyTheme(aDark);

    std::function<void(wxWindow*)> syncLabels = [&](wxWindow* w)
    {
        if (!w) return;
        for (wxWindow* ch : w->GetChildren())
        {
            if (auto* st = dynamic_cast<wxStaticText*>(ch))
            {
                if (st != m_subLbl && st != m_summaryLbl && st != m_statusLbl)
                    st->SetForegroundColour(pal.textPrimary);
            }
            syncLabels(ch);
        }
    };
    syncLabels(this);
    Refresh(true);
}

}  // namespace lixteen::wb
