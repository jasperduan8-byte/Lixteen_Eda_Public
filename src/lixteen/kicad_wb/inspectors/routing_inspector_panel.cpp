#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{
class MacLayerPickerBtn : public wxPanel
{
public:
    struct LayerOpt
    {
        int      id = 0;
        wxString name;
        wxColour color;
    };

    MacLayerPickerBtn(wxWindow* aParent, bool aDark, std::function<void(int)> aOnSelect)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_dark(aDark)
        , m_onSelect(std::move(aOnSelect))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(96, 26)));
        Bind(wxEVT_PAINT, &MacLayerPickerBtn::onPaint, this);
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hover = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hover = false; Refresh(false); });
        Bind(wxEVT_LEFT_UP, &MacLayerPickerBtn::onClick, this);
    }

    void SetLayers(std::vector<LayerOpt> aLayers, int aActiveId)
    {
        m_layers = std::move(aLayers);
        SetActiveLayerId(aActiveId);
    }

    void SetActiveLayerId(int aActiveId)
    {
        m_activeId = aActiveId;
        Refresh(false);
    }

    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        Refresh(false);
    }

private:
    const LayerOpt* findActive() const
    {
        for (const auto& ly : m_layers)
        {
            if (ly.id == m_activeId) return &ly;
        }
        return m_layers.empty() ? nullptr : &m_layers.front();
    }

    void onClick(wxMouseEvent&)
    {
        if (m_layers.empty()) return;
        std::vector<LixteenMenuEntry> entries;
        entries.reserve(m_layers.size());
        for (const auto& ly : m_layers)
        {
            LixteenMenuEntry e;
            e.kind        = LixteenMenuEntry::Kind::Action;
            e.label       = ly.name;
            e.swatchColor = ly.color;
            e.checkable   = true;
            e.radio       = true;
            e.checked     = (ly.id == m_activeId);
            const int lid = ly.id;
            e.action      = [this, lid]() {
                m_activeId = lid;
                Refresh(false);
                if (m_onSelect) m_onSelect(lid);
            };
            entries.push_back(std::move(e));
        }
        ShowLixteenPopupMenu(this, entries, wxPoint(0, GetSize().y + FromDIP(2)));
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC        dc(this);
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();
        const wxSize                 sz = GetClientSize();
        dc.SetBackground(wxBrush(c.cardBg));
        dc.Clear();

        const LayerOpt* active = findActive();
        const wxColour  swatch = active && active->color.IsOk() ? active->color : wxColour(216, 48, 42);
        const wxString  label  = active ? active->name : wxString::FromUTF8("Top");

        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            const double r = FromDIP(7);
            gc->SetBrush(gc->CreateBrush(wxBrush(c.inputBg)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_hover ? c.inputFocusBorder : c.inputBorder, 1.0)));
            gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, r);

            // Copper layer color badge square on left
            const double sw = FromDIP(11);
            const double sx = FromDIP(8);
            const double sy = (sz.y - sw) * 0.5;
            gc->SetBrush(gc->CreateBrush(wxBrush(swatch)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                c.dark ? wxColour(255, 255, 255, 65) : wxColour(0, 0, 0, 55), 1.0)));
            gc->DrawRoundedRectangle(sx, sy, sw, sw, FromDIP(2.5));

            // Clean right dropdown chevron
            const double cx = sz.x - FromDIP(12);
            const double cy = sz.y * 0.5 - FromDIP(1.5);
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(c.textSecondary, 1.5).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
            wxPoint2DDouble chev[3] = {
                wxPoint2DDouble(cx - FromDIP(3.5), cy),
                wxPoint2DDouble(cx,                cy + FromDIP(3.5)),
                wxPoint2DDouble(cx + FromDIP(3.5), cy)
            };
            gc->StrokeLines(3, chev);
        }

        // Crisp native GDI layer name
        const wxFont lf = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5);
        dc.SetFont(lf);
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetTextForeground(c.textPrimary);
        int tw = 0, th = 0;
        dc.GetTextExtent(label, &tw, &th);
        dc.DrawText(label, FromDIP(25), (sz.y - th) / 2);
    }

    bool                    m_dark     = true;
    bool                    m_hover    = false;
    int                     m_activeId = 0;
    std::vector<LayerOpt>   m_layers;
    std::function<void(int)> m_onSelect;
};

class AdCornerStyleBar : public wxPanel
{
public:
    AdCornerStyleBar(wxWindow* aParent, bool aDark, std::function<void(const char*)> aOnSelect)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_dark(aDark)
        , m_onSelect(std::move(aOnSelect))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(144, 25)));
        Bind(wxEVT_PAINT, &AdCornerStyleBar::onPaint, this);
        Bind(wxEVT_MOTION, &AdCornerStyleBar::onMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
            if (m_hoverIdx != -1) { m_hoverIdx = -1; Refresh(false); }
        });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& e) {
            const int hit = hitTest(e.GetPosition());
            if (hit >= 0 && hit < 5 && hit != m_selIdx)
            {
                m_selIdx = hit;
                Refresh(false);
                if (m_onSelect) m_onSelect(modeKeyForIndex(hit));
            }
        });
    }

    void SetCornerMode(const std::string& aMode)
    {
        int next = 2;  // 45° default
        if (aMode == "90")         next = 0;
        else if (aMode == "arc90") next = 1;
        else if (aMode == "45")    next = 2;
        else if (aMode == "arc")   next = 3;
        else if (aMode == "free")  next = 4;
        if (m_selIdx != next)
        {
            m_selIdx = next;
            Refresh(false);
        }
    }

    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        Refresh(false);
    }

private:
    static const char* modeKeyForIndex(int aIdx)
    {
        switch (aIdx)
        {
            case 0: return "90";
            case 1: return "arc90";
            case 3: return "arc";
            case 4: return "free";
            case 2:
            default: return "45";
        }
    }

    int hitTest(const wxPoint& aPos) const
    {
        const wxSize sz = GetClientSize();
        if (sz.x <= 4 || aPos.x < 0 || aPos.x >= sz.x || aPos.y < 0 || aPos.y >= sz.y)
            return -1;
        const int idx = static_cast<int>((static_cast<double>(aPos.x) / sz.x) * 5.0);
        return std::clamp(idx, 0, 4);
    }

    void onMotion(wxMouseEvent& e)
    {
        const int hit = hitTest(e.GetPosition());
        if (hit != m_hoverIdx)
        {
            m_hoverIdx = hit;
            static const char* kTips[5] = {
                "90° 直角拐角 (MITERED 90)",
                "90° 圆弧拐角 (ROUNDED 90)",
                "45° 标准斜角 (MITERED 45)",
                "45° 圆弧拐角 (ROUNDED 45)",
                "任意角度布线 (Any Angle)"
            };
            if (hit >= 0 && hit < 5)
                SetToolTip(wxString::FromUTF8(kTips[hit]));
            Refresh(false);
        }
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(m_dark);
        const wxSize sz = GetClientSize();
        dc.SetBackground(wxBrush(pal.cardBg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const wxColour trackBg = pal.dark ? wxColour(38, 42, 50) : wxColour(235, 237, 242);
        gc->SetBrush(gc->CreateBrush(wxBrush(trackBg)));
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP(7));

        const double inset = FromDIP(2);
        const double segW  = (sz.x - 2.0 * inset) / 5.0;
        const double segH  = sz.y - 2.0 * inset;

        // Dividers
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
        for (int i = 1; i < 5; ++i)
        {
            if (i == m_selIdx || (i - 1) == m_selIdx || i == m_hoverIdx || (i - 1) == m_hoverIdx)
                continue;
            const double sx = inset + i * segW;
            gc->StrokeLine(sx, FromDIP(6), sx, sz.y - FromDIP(6));
        }

        for (int i = 0; i < 5; ++i)
        {
            const double rx     = inset + i * segW;
            const bool   active = (i == m_selIdx);
            const bool   hover  = (i == m_hoverIdx && !active);
            if (active)
            {
                gc->SetBrush(gc->CreateBrush(wxBrush(pal.accentBlue)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.accentBlue.ChangeLightness(92), 1.0)));
                gc->DrawRoundedRectangle(rx + 0.5, inset + 0.3, segW - 1.0, segH - 0.8, FromDIP(5.5));
            }
            else if (hover)
            {
                gc->SetBrush(gc->CreateBrush(wxBrush(pal.btnHoverBg)));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(rx + 1.0, inset + 1.0, segW - 2.0, segH - 2.0, FromDIP(5));
            }

            const wxColour fg = active ? *wxWHITE : pal.textPrimary;
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(fg, 1.8).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
            gc->SetBrush(*wxTRANSPARENT_BRUSH);

            const double cx = rx + segW * 0.5;
            const double cy = sz.y * 0.5;
            const double d  = FromDIP(6);

            wxGraphicsPath path = gc->CreatePath();
            if (i == 0)  // 90° sharp corner
            {
                path.MoveToPoint(cx - d, cy - d * 0.8);
                path.AddLineToPoint(cx + d * 0.7, cy - d * 0.8);
                path.AddLineToPoint(cx + d * 0.7, cy + d * 0.85);
            }
            else if (i == 1)  // 90° rounded arc corner
            {
                const double rArc = d * 0.95;
                path.MoveToPoint(cx - d, cy - d * 0.75);
                path.AddLineToPoint(cx + d * 0.7 - rArc, cy - d * 0.75);
                path.AddQuadCurveToPoint(cx + d * 0.7, cy - d * 0.75, cx + d * 0.7, cy - d * 0.75 + rArc);
                path.AddLineToPoint(cx + d * 0.7, cy + d * 0.85);
            }
            else if (i == 2)  // 45° chamfer bend
            {
                path.MoveToPoint(cx - d, cy + d * 0.55);
                path.AddLineToPoint(cx - d * 0.15, cy + d * 0.55);
                path.AddLineToPoint(cx + d * 0.85, cy - d * 0.65);
            }
            else if (i == 3)  // 45° rounded arc bend
            {
                path.MoveToPoint(cx - d, cy + d * 0.55);
                path.AddLineToPoint(cx - d * 0.35, cy + d * 0.55);
                path.AddQuadCurveToPoint(cx + d * 0.05, cy + d * 0.55, cx + d * 0.45, cy);
                path.AddLineToPoint(cx + d * 0.85, cy - d * 0.55);
            }
            else  // Any-angle S/diagonal flow
            {
                path.MoveToPoint(cx - d, cy + d * 0.6);
                path.AddCurveToPoint(cx - d * 0.1, cy + d * 0.6, cx + d * 0.1, cy - d * 0.6, cx + d, cy - d * 0.6);
            }
            gc->StrokePath(path);
        }
    }

    bool                             m_dark     = true;
    int                              m_selIdx   = 2;
    int                              m_hoverIdx = -1;
    std::function<void(const char*)> m_onSelect;
};

class ViaTrackDiagramCanvas : public wxPanel
{
public:
    ViaTrackDiagramCanvas(wxWindow* aParent, bool aDark)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_dark(aDark)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(68, 112)));
        Bind(wxEVT_PAINT, &ViaTrackDiagramCanvas::onPaint, this);
    }

    void SetMetrics(double aViaD, double aDrill, double aWidth)
    {
        m_viaD = aViaD;
        m_drill = aDrill;
        m_width = aWidth;
        Refresh(false);
    }
    void ApplyTheme(bool aDark) { m_dark = aDark; Refresh(false); }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(m_dark);
        const wxSize sz = GetClientSize();
        dc.SetBackground(wxBrush(pal.cardBg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        // Proportional golden brass Via + bottom track stub matching AD schematic preview
        const double cx    = FromDIP(22);
        const double cy    = FromDIP(44);
        const double rOut  = FromDIP(17);
        const double ratio = (m_viaD > 0.05) ? std::clamp(m_drill / m_viaD, 0.25, 0.70) : 0.48;
        const double rIn   = rOut * ratio;
        const double tw    = std::clamp((m_viaD > 0.05 ? (m_width / m_viaD) : 0.40) * rOut * 1.55,
                                        static_cast<double>(FromDIP(5)), static_cast<double>(FromDIP(14)));

        const wxColour copper     = pal.dark ? wxColour(220, 174, 48) : wxColour(208, 152, 24);
        const wxColour copperRim  = copper.ChangeLightness(82);
        const wxColour holeFill   = pal.cardBg;
        const wxColour guide      = pal.textSecondary;

        // 1. Track stub extending down from via center
        const double trkBottom = sz.y - FromDIP(4);
        gc->SetBrush(gc->CreateBrush(wxBrush(copper)));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRectangle(cx - tw * 0.5, cy, tw, std::max(0.0, trkBottom - cy));

        // 2. Outer via copper pad
        gc->SetBrush(gc->CreateBrush(wxBrush(copper)));
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(copperRim, 1.0)));
        gc->DrawEllipse(cx - rOut, cy - rOut, rOut * 2.0, rOut * 2.0);

        // 3. Inner via drill hole
        gc->SetBrush(gc->CreateBrush(wxBrush(holeFill)));
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(copperRim, 1.0)));
        gc->DrawEllipse(cx - rIn, cy - rIn, rIn * 2.0, rIn * 2.0);

        // 4. Clean AD dimension leader lines aligned 1:1 with the 3 input rows on the right
        const double rightX = sz.x - FromDIP(2);
        const double yTop   = FromDIP(20);
        const double yMid   = FromDIP(58);
        const double yBot   = FromDIP(96);

        auto drawLeader = [&](double x0, double y0, double kneeX, double yRow) {
            wxPoint2DDouble pts[3] = {
                wxPoint2DDouble(x0, y0),
                wxPoint2DDouble(kneeX, yRow),
                wxPoint2DDouble(rightX, yRow)
            };
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(guide, 1.1).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
            gc->StrokeLines(3, pts);
            gc->SetBrush(gc->CreateBrush(wxBrush(guide)));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawEllipse(x0 - FromDIP(1.8), y0 - FromDIP(1.8), FromDIP(3.6), FromDIP(3.6));
        };

        // Top arrow -> outer via rim -> Via Diameter row
        drawLeader(cx + rOut * 0.68, cy - rOut * 0.72, cx + rOut + FromDIP(6), yTop);
        // Mid arrow -> inner hole rim -> Via Hole Size row
        drawLeader(cx + rIn * 0.85,  cy + rIn * 0.25,  cx + rOut + FromDIP(8), yMid);
        // Bot arrow -> track edge -> Width row
        drawLeader(cx + tw * 0.5,    yBot,             cx + rOut + FromDIP(6), yBot);
    }

    bool   m_dark  = true;
    double m_viaD  = 0.6;
    double m_drill = 0.3;
    double m_width = 0.2;
};

class RoutingInspectorPanelImpl final : public LIXTEEN_ROUTING_INSPECTOR_PANEL
{
public:
    RoutingInspectorPanelImpl(wxWindow*               aParent,
                                    LIXTEEN_WORKBENCH_HOST* aHost,
                                    KIWAY_PLAYER*           aOwnerPlayer)
        : LIXTEEN_ROUTING_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    {
        SetName(wxS("LixteenSkipTheme"));
        auto* root = new wxBoxSizer(wxVERTICAL);

        m_headerPanel = new wxPanel(this, wxID_ANY);
        auto* hdrRow  = new wxBoxSizer(wxHORIZONTAL);
        auto* tCol    = new wxBoxSizer(wxVERTICAL);
        m_titleLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("交互布线 · Routing"),
                                      wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_titleLbl->SetMinSize(wxSize(0, -1));
        m_titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.5));
        m_subLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("点击焊盘走线 · V/双击放孔"),
                                    wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_subLbl->SetMinSize(wxSize(0, -1));
        m_subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
        tCol->Add(m_titleLbl, 0, wxEXPAND);
        tCol->Add(m_subLbl, 0, wxEXPAND | wxTOP, FromDIP(2));
        hdrRow->Add(tCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_exitBtn = new MacToolbarButton(m_headerPanel, wxID_ANY, wxString::FromUTF8("结束 Esc"),
                                         MacIconId::None, MacButtonVariant::Capsule);
        m_exitBtn->SetMinHeightDip(23);
        m_exitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            sendRoutingPatch({{"action", "exit"}});
        });
        hdrRow->Add(m_exitBtn, 0, wxALIGN_CENTER_VERTICAL);

        auto* hdrOut = new wxBoxSizer(wxVERTICAL);
        hdrOut->Add(hdrRow, 0, wxEXPAND | wxALL, FromDIP(7));
        m_headerPanel->SetSizer(hdrOut);
        root->Add(m_headerPanel, 0, wxEXPAND);

        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
        m_scroll->SetScrollRate(0, FromDIP(14));
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        auto makeCard = [&](const char* title, wxBoxSizer*& outInner) -> MacCardPanel* {
            auto* card = new MacCardPanel(m_scroll, 10);
            auto* hdr  = new InspectorSectionHeader(m_scroll, title, m_dark, true,
                [this, card](bool aExp) { ToggleInspectorSectionSmooth(m_scroll, this, card, aExp); },
                !m_secHeaders.empty());
            sSz->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
            sSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(3));
            m_secHeaders.push_back(hdr);
            m_cards.push_back(card);
            auto* out = new wxBoxSizer(wxVERTICAL);
            outInner  = new wxBoxSizer(wxVERTICAL);
            out->Add(outInner, 1, wxEXPAND | wxALL, FromDIP(9));
            card->SetSizer(out);
            return card;
        };

        auto makeCardMuted = [&](wxWindow* p, const char* txt, int ptSize = 8) {
            auto* st = new wxStaticText(p, wxID_ANY, wxString::FromUTF8(txt));
            wxFont f = st->GetFont(); f.SetPointSize(ptSize); st->SetFont(f);
            m_mutedLabels.push_back(st);
            return st;
        };

        auto makeCardPrimary = [&](wxWindow* p, const char* txt, int ptSize = 9, bool bold = true) {
            auto* st = new wxStaticText(p, wxID_ANY, wxString::FromUTF8(txt),
                                        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
            LixteenSetWindowFontDelta(st, static_cast<double>(ptSize) - 9.5,
                                      bold ? wxFONTWEIGHT_SEMIBOLD : wxFONTWEIGHT_NORMAL);
            m_primaryLabels.push_back(st);
            return st;
        };

        // Card 1: Compact AD-style 2x2 Net Information grid
        wxBoxSizer* netSz = nullptr;
        auto* netCard = makeCard("网络信息 (Net Information)", netSz);
        auto* netGrid = new wxFlexGridSizer(2, 2, FromDIP(6), FromDIP(10));
        netGrid->AddGrowableCol(0, 1);
        netGrid->AddGrowableCol(1, 1);

        auto makeStatCell = [&](const char* cap, wxStaticText*& outVal) {
            auto* col = new wxBoxSizer(wxVERTICAL);
            col->Add(makeCardMuted(netCard, cap, 7), 0);
            outVal = makeCardPrimary(netCard, "—", 9, true);
            col->Add(outVal, 0, wxEXPAND | wxTOP, FromDIP(1));
            return col;
        };
        netGrid->Add(makeStatCell("网络 (Net)",     m_netNameLbl),  1, wxEXPAND);
        netGrid->Add(makeStatCell("网络类 (Class)", m_netClassLbl), 1, wxEXPAND);
        netGrid->Add(makeStatCell("走线长度",       m_lengthLbl),   1, wxEXPAND);
        netGrid->Add(makeStatCell("时延 / 阻抗",    m_delayLbl),    1, wxEXPAND);
        netSz->Add(netGrid, 0, wxEXPAND);

        // Card 2: Properties (Layer + Hotkey Hint + AD Visual Via/Track Diagram + Width Preset Dropdown)
        wxBoxSizer* propSz = nullptr;
        auto* propCard = makeCard("走线与过孔参数 (Properties)", propSz);

        auto* layHdr = new wxBoxSizer(wxHORIZONTAL);
        layHdr->Add(makeCardMuted(propCard, "目标层", 8), 1, wxALIGN_CENTER_VERTICAL);
        auto* layHK = makeCardMuted(propCard, "Num -/+", 7);
        layHdr->Add(layHK, 0, wxALIGN_CENTER_VERTICAL);
        propSz->Add(layHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(3));

        m_layerBtn = new MacLayerPickerBtn(propCard, m_dark, [this](int aLid) {
            sendRoutingPatch({{"active_layer_id", aLid}});
        });
        propSz->Add(m_layerBtn, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* diagRow = new wxBoxSizer(wxHORIZONTAL);
        m_viaDiag = new ViaTrackDiagramCanvas(propCard, m_dark);
        diagRow->Add(m_viaDiag, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

        auto* dimCol = new wxBoxSizer(wxVERTICAL);
        auto addDimInp = [&](const char* lbl, const char* tip, RoundedInputBox& outInp, const char* jsonKey, int presetKind) {
            auto* cap = makeCardMuted(propCard, lbl, 7);
            cap->SetToolTip(wxString::FromUTF8(tip));
            dimCol->Add(cap, 0, wxBOTTOM, FromDIP(1));

            auto* r = new wxBoxSizer(wxHORIZONTAL);
            outInp = MakeRoundedInput(propCard, m_dark, "mm", [this, k = std::string(jsonKey), &outInp]() {
                double v = 0.0;
                if (ParseDoubleFlexible(SafeUtf8(outInp.ctrl->GetValue()), v) && v > 0.0)
                {
                    const double mm = m_imperial ? (v * 0.0254) : v;
                    nlohmann::json p;
                    p[k] = mm;
                    sendRoutingPatch(p);
                }
            }, 38);
            m_inputs.push_back(outInp);
            r->Add(outInp.shell, 1, wxALIGN_CENTER_VERTICAL);

            if (presetKind == 1)
            {
                m_viaPresetBtn = new MacToolbarButton(propCard, wxID_ANY, wxEmptyString,
                                                      MacIconId::None, MacButtonVariant::Capsule);
                m_viaPresetBtn->SetHasDropdown(true);
                m_viaPresetBtn->SetMinHeightDip(23);
                m_viaPresetBtn->SetMinSize(FromDIP(wxSize(25, 23)));
                m_viaPresetBtn->SetToolTip(wxString::FromUTF8("从板级规则与嘉立创默认预设选择过孔孔径"));
                m_viaPresetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                    openViaPresetMenu();
                });
                r->Add(m_viaPresetBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(3));
            }
            else if (presetKind == 2)
            {
                m_widthPresetBtn = new MacToolbarButton(propCard, wxID_ANY, wxEmptyString,
                                                        MacIconId::None, MacButtonVariant::Capsule);
                m_widthPresetBtn->SetHasDropdown(true);
                m_widthPresetBtn->SetMinHeightDip(23);
                m_widthPresetBtn->SetMinSize(FromDIP(wxSize(25, 23)));
                m_widthPresetBtn->SetToolTip(wxString::FromUTF8("选择设计规则线宽预设"));
                m_widthPresetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
                    openWidthPresetMenu();
                });
                r->Add(m_widthPresetBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(3));
            }
            dimCol->Add(r, 0, wxEXPAND | wxBOTTOM, (presetKind == 2) ? 0 : FromDIP(4));
        };
        addDimInp("过孔外径", "Via Diameter（右侧 ▾ 可快选规则/嘉立创过孔）", m_viaDInput,  "via_diameter_mm", 1);
        addDimInp("过孔钻孔", "Via Hole Size",                              m_viaHInput,  "via_drill_mm",    0);
        addDimInp("走线宽度", "Track / Diff Width",                         m_widthInput, "track_width_mm",  2);
        diagRow->Add(dimCol, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        propSz->Add(diagRow, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        // Differential Pair Gap & Via Gap row (shown dynamically in Diff-Pair routing mode)
        m_diffRowPanel = new wxPanel(propCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_diffRowPanel->SetName(wxS("LixteenSkipTheme"));
        auto* diffRowSz = new wxBoxSizer(wxHORIZONTAL);
        auto addDiffCell = [&](const char* capTxt, const char* tipTxt, RoundedInputBox& outBox, const char* jsonKey, bool rightGap) {
            auto* cBox = new wxBoxSizer(wxVERTICAL);
            auto* cap = makeCardMuted(m_diffRowPanel, capTxt, 7);
            cap->SetToolTip(wxString::FromUTF8(tipTxt));
            cBox->Add(cap, 0, wxBOTTOM, FromDIP(1));
            outBox = MakeRoundedInput(m_diffRowPanel, m_dark, "mm", [this, k = std::string(jsonKey), &outBox]() {
                double v = 0.0;
                if (ParseDoubleFlexible(SafeUtf8(outBox.ctrl->GetValue()), v) && v > 0.0)
                {
                    const double mm = m_imperial ? (v * 0.0254) : v;
                    nlohmann::json p;
                    p[k] = mm;
                    sendRoutingPatch(p);
                }
            }, 38);
            m_inputs.push_back(outBox);
            cBox->Add(outBox.shell, 0, wxEXPAND);
            diffRowSz->Add(cBox, 1, wxEXPAND | (rightGap ? wxRIGHT : 0), rightGap ? FromDIP(6) : 0);
        };
        addDiffCell("差分间距 (Gap)", "Differential Pair Coupling Gap", m_diffGapInput, "diff_gap_mm", true);
        addDiffCell("过孔间距 (Via Gap)", "Differential Pair Via Gap", m_diffViaGapInput, "diff_via_gap_mm", false);
        m_diffRowPanel->SetSizer(diffRowSz);
        m_diffRowPanel->Hide();
        propSz->Add(m_diffRowPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        // Quick Via Preset Strip (JLCPCB defaults 12-20 / 10-16 / 8-12 mil + board rule presets)
        auto* viaPreHdr = new wxBoxSizer(wxHORIZONTAL);
        viaPreHdr->Add(makeCardMuted(propCard, "快捷过孔 (钻孔-外径)", 7), 1, wxALIGN_CENTER_VERTICAL);
        viaPreHdr->Add(makeCardMuted(propCard, "嘉立创 / 规则", 7), 0, wxALIGN_CENTER_VERTICAL);
        propSz->Add(viaPreHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        m_viaQuickPanel = new wxPanel(propCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_viaQuickPanel->SetName(wxS("LixteenSkipTheme"));
        m_viaQuickSizer = new wxFlexGridSizer(0, 3, FromDIP(4), FromDIP(4));
        m_viaQuickSizer->AddGrowableCol(0, 1);
        m_viaQuickSizer->AddGrowableCol(1, 1);
        m_viaQuickSizer->AddGrowableCol(2, 1);
        m_viaQuickPanel->SetSizer(m_viaQuickSizer);
        m_presetVias = defaultJlcViaPresets();
        rebuildViaQuickChips();
        propSz->Add(m_viaQuickPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        m_viaTypeSeg = new MacSegmentedControl(propCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("通孔"),   wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("盲埋孔"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("微孔"),   wxEmptyString},
        });
        m_viaTypeSeg->SetUseParentBg(true);
        m_viaTypeSeg->SetAccentHighlight(true);
        m_viaTypeSeg->SetProportionalSegments(true);
        m_viaTypeSeg->SetSegmentMetricsDip(32, 24);
        m_viaTypeSeg->SetFlexibleWidth(true, 96);
        m_viaTypeSeg->SetOnChanged([this](int aIdx) {
            const char* vt = (aIdx == 1) ? "blind" : (aIdx == 2 ? "micro" : "through");
            sendRoutingPatch({{"via_type", vt}});
        });
        m_segs.push_back(m_viaTypeSeg);
        propSz->Add(m_viaTypeSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* viaActRow = new wxBoxSizer(wxHORIZONTAL);
        m_placeViaBtn = new MacToolbarButton(propCard, wxID_ANY, wxString::FromUTF8("放置过孔 (V)"),
                                             MacIconId::None, MacButtonVariant::QuickChip);
        m_placeViaBtn->SetMinHeightDip(26);
        m_placeViaBtn->SetToolTip(wxString::FromUTF8("布线时立即打孔换层（快捷键 V / 双击 / 小键盘 *）"));
        m_placeViaBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            sendRoutingPatch({{"action", "place_via"}});
        });
        viaActRow->Add(m_placeViaBtn, 1, wxEXPAND | wxRIGHT, FromDIP(5));

        m_viaRulesBtn = new MacToolbarButton(propCard, wxID_ANY, wxString::FromUTF8("过孔规则..."),
                                             MacIconId::None, MacButtonVariant::Capsule);
        m_viaRulesBtn->SetMinHeightDip(26);
        m_viaRulesBtn->SetToolTip(wxString::FromUTF8("打开电路板设置 → 预设尺寸，新增或管理自定义过孔孔径预设"));
        m_viaRulesBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            openViaRulesDialog();
        });
        viaActRow->Add(m_viaRulesBtn, 0, wxALIGN_CENTER_VERTICAL);
        propSz->Add(viaActRow, 0, wxEXPAND);

        // Card 3: Interactive Routing Options (AD Layout: Label + Hotkey Right, Geometric Corner Bar, Clean Checkboxes)
        wxBoxSizer* optSz = nullptr;
        auto* optCard = makeCard("推挤与拐角选项 (Routing Options)", optSz);

        auto addHeaderWithHint = [&](const char* lbl, const char* shortcut) {
            auto* r = new wxBoxSizer(wxHORIZONTAL);
            auto* st = makeCardMuted(optCard, lbl, 8);
            st->SetMinSize(wxSize(FromDIP(40), -1));
            r->Add(st, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            if (shortcut && shortcut[0])
                r->Add(makeCardMuted(optCard, shortcut, 7), 0, wxALIGN_CENTER_VERTICAL);
            optSz->Add(r, 0, wxEXPAND | wxBOTTOM, FromDIP(3));
        };

        auto addSegRow = [&](const char* lbl, const char* shortcut, MacSegmentedControl*& seg,
                             std::vector<MacSegmentedControl::SegmentItem> items,
                             std::function<void(int)> cb) {
            addHeaderWithHint(lbl, shortcut);
            seg = new MacSegmentedControl(optCard, wxID_ANY, std::move(items));
            seg->SetUseParentBg(true);
            seg->SetAccentHighlight(true);
            seg->SetSegmentMetricsDip(32, 24);
            seg->SetFlexibleWidth(true, 92);
            seg->SetOnChanged(std::move(cb));
            m_segs.push_back(seg);
            optSz->Add(seg, 0, wxEXPAND | wxBOTTOM, FromDIP(7));
        };

        addSegRow("冲突与推挤模式", "Shift+R", m_modeSeg, {
            {MacIconId::None, wxString::FromUTF8("推挤避让"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("绕行避让"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("高亮冲突"), wxEmptyString},
        }, [this](int aIdx) {
            const char* m = (aIdx == 1) ? "walkaround" : (aIdx == 2 ? "highlight" : "shove");
            sendRoutingPatch({{"mode", m}});
        });

        addHeaderWithHint("拐角样式", "Shift+Space");
        m_cornerBar = new AdCornerStyleBar(optCard, m_dark, [this](const char* cm) {
            sendRoutingPatch({{"corner_mode", cm}});
        });
        optSz->Add(m_cornerBar, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        addSegRow("走线平滑与优化", "Shift+Ctrl+G", m_glossSeg, {
            {MacIconId::None, wxString::FromUTF8("柔和"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("均衡"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("强力"), wxEmptyString},
        }, [this](int aIdx) {
            const char* g = (aIdx == 0) ? "low" : (aIdx == 2 ? "full" : "medium");
            sendRoutingPatch({{"gloss", g}});
        });

        auto addChk = [&](const char* lbl, const char* tip, const char* shortcut, const char* key, wxCheckBox*& outChk) {
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            outChk = new wxCheckBox(optCard, wxID_ANY, wxString::FromUTF8(lbl));
            LixteenSetWindowFontRole(outChk, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
            outChk->SetMinSize(wxSize(FromDIP(60), -1));
            outChk->SetToolTip(wxString::FromUTF8(tip));
            outChk->Bind(wxEVT_CHECKBOX, [this, k = std::string(key), outChk](wxCommandEvent&) {
                nlohmann::json p;
                p[k] = outChk->GetValue();
                sendRoutingPatch(p);
            });
            m_checks.push_back(outChk);
            row->Add(outChk, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            if (shortcut && shortcut[0])
                row->Add(makeCardMuted(optCard, shortcut, 7), 0, wxALIGN_CENTER_VERTICAL);
            optSz->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(5));
        };

        addChk("允许推挤过孔",   "Shove existing Vias while routing",         "",        "shove_vias",     m_shoveViasChk);
        addChk("自动消除环路",   "Automatically Remove Redundant Loops",      "Shift+D", "remove_loops",   m_removeLoopsChk);
        addChk("推挤时平滑拐角", "Smooth dragged traces during push & shove", "",        "smooth_dragged", m_smoothDragChk);
        addChk("显示安全间距线", "Display Clearance Boundaries while routing",  "Alt+C",   "show_clearance", m_showClrChk);

        m_autoRetGndChk = new wxCheckBox(optCard, wxID_ANY, wxString::FromUTF8("差分换层自动附带双侧回流 GND 过孔"));
        {
            LixteenSetWindowFontRole(m_autoRetGndChk, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
            m_autoRetGndChk->SetMinSize(wxSize(FromDIP(60), -1));
            m_autoRetGndChk->SetToolTip(wxString::FromUTF8("高速差分对按 V / 双击 / * 换层打孔时，自动在两侧安全间距位置附带对称 GND 回流地孔"));
            m_autoRetGndChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
                sendRoutingPatch({{"auto_return_gnd_vias", m_autoRetGndChk->GetValue()}});
            });
            m_autoRetGndChk->Hide();
            m_checks.push_back(m_autoRetGndChk);
            optSz->Add(m_autoRetGndChk, 0, wxEXPAND | wxBOTTOM, FromDIP(5));
        }

        m_tipLbl = makeCardMuted(optCard,
            "选点 · V/双击/* 换层 · 1~9 直切层 · Shift+W 线宽 · Esc 退出", 7);
        m_tipLbl->SetMinSize(wxSize(FromDIP(60), -1));
        m_tipLbl->Wrap(FromDIP(196));
        optSz->Add(m_tipLbl, 0, wxEXPAND | wxTOP, FromDIP(2));

        sSz->AddSpacer(FromDIP(10));
        m_scroll->SetSizer(sSz);
        BindScrollWidthClamp(m_scroll);
        root->Add(m_scroll, 1, wxEXPAND);

        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.contains("routing") || !aState["routing"].is_object()) return;
        const auto& r = aState["routing"];
        m_syncing = true;
        m_imperial = (aState.value("unit_system", std::string("mm")) == "mil");

        const bool inProg = r.value("in_progress", false);
        const bool isDiff = r.value("is_diff_pair", false);
        m_isDiffPair      = isDiff;
        bool layoutChanged = false;
        SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8(isDiff ? "差分对布线 · Diff Pair" : "交互布线 · Routing"));
        SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8(
            inProg ? "走线中 · 双击 / V / * 放孔换层" : "点击焊盘或起点开始走线"));

        const std::string net = r.value("net_name", std::string());
        const std::string cls = r.value("net_class", std::string());
        const std::string dp  = r.value("diff_pair", std::string());
        SetStaticTextIfChanged(m_netNameLbl, wxString::FromUTF8(!dp.empty() ? dp : (net.empty() ? "待选取网络" : net)));
        const std::string dispCls = (cls.empty() || cls == "Default") ? std::string("默认网络类") : cls;
        SetStaticTextIfChanged(m_netClassLbl, wxString::FromUTF8(dispCls));

        const double lenMm = r.value("length_mm", 0.0);
        const double delPs = r.value("delay_ps", 0.0);
        const double zOhm  = r.value("z_ohm", 0.0);
        SetStaticTextIfChanged(m_lengthLbl, m_imperial
            ? wxString::Format("%.1f mil", lenMm / 0.0254)
            : wxString::Format("%.3f mm", lenMm));
        if (zOhm > 1.0)
            SetStaticTextIfChanged(m_delayLbl, wxString::Format("%.1f ps · %.1f Ω", delPs, zOhm));
        else
            SetStaticTextIfChanged(m_delayLbl, wxString::Format("%.2f ps", delPs));

        if (r.contains("copper_layers") && r["copper_layers"].is_array() && m_layerBtn)
        {
            const std::string lsig     = r["copper_layers"].dump();
            const int         activeId = r.value("active_layer_id", 0);
            if (lsig != m_lastLayerSig)
            {
                m_lastLayerSig = lsig;
                std::vector<MacLayerPickerBtn::LayerOpt> opts;
                for (const auto& ly : r["copper_layers"])
                {
                    MacLayerPickerBtn::LayerOpt opt;
                    opt.id    = ly.value("id", 0);
                    opt.name  = wxString::FromUTF8(ly.value("name", std::string("Top")));
                    opt.color = wxColour(ly.value("r", 216), ly.value("g", 48), ly.value("b", 42));
                    opts.push_back(std::move(opt));
                }
                m_layerBtn->SetLayers(std::move(opts), activeId);
            }
            else
            {
                m_layerBtn->SetActiveLayerId(activeId);
            }
        }

        if (r.contains("preset_widths_mm") && r["preset_widths_mm"].is_array())
        {
            m_presetWidthsMm.clear();
            for (const auto& w : r["preset_widths_mm"])
            {
                if (w.is_number())
                {
                    const double val = w.get<double>();
                    if (val > 0.01) m_presetWidthsMm.push_back(val);
                }
            }
        }

        if (r.contains("diff_presets") && r["diff_presets"].is_array())
        {
            m_diffPresets.clear();
            for (const auto& d : r["diff_presets"])
            {
                if (d.is_object())
                {
                    DiffPresetItem item;
                    item.wMm  = d.value("width_mm", 0.2);
                    item.gMm  = d.value("gap_mm", 0.15);
                    item.vgMm = d.value("via_gap_mm", item.gMm);
                    if (item.wMm > 0.01) m_diffPresets.push_back(item);
                }
            }
        }

        if (r.contains("preset_vias") && r["preset_vias"].is_array())
        {
            const std::string vsig = r["preset_vias"].dump();
            if (vsig != m_lastViaPresetSig)
            {
                m_lastViaPresetSig = vsig;
                m_presetVias.clear();
                for (const auto& vp : r["preset_vias"])
                {
                    if (!vp.is_object()) continue;
                    ViaPresetItem item;
                    item.dMm        = vp.value("diameter_mm", 0.0);
                    item.hMm        = vp.value("drill_mm", 0.0);
                    item.label      = vp.value("label", std::string());
                    item.fromRule   = (vp.value("source", std::string()) == "rule");
                    item.builtinJlc = vp.value("builtin_jlc", false);
                    if (item.dMm > 0.05 && item.hMm > 0.02)
                        m_presetVias.push_back(std::move(item));
                }
                if (m_presetVias.empty())
                    m_presetVias = defaultJlcViaPresets();
                rebuildViaQuickChips();
                layoutChanged = true;
            }
        }

        const double viaD = r.value("via_diameter_mm", 0.6);
        const double viaH = r.value("via_drill_mm", 0.3);
        const double trkW = isDiff ? r.value("diff_width_mm", r.value("track_width_mm", 0.2))
                                   : r.value("track_width_mm", 0.2);
        const double dGap = r.value("diff_gap_mm", 0.15);
        const double dVGap = r.value("diff_via_gap_mm", dGap);
        m_currentViaD     = viaD;
        m_currentViaH     = viaH;
        m_currentTrackW   = trkW;
        if (m_viaDiag) m_viaDiag->SetMetrics(viaD, viaH, trkW);
        syncActiveViaQuickChips();

        auto setNum = [this](wxTextCtrl* c, double mm) {
            if (!c || wxWindow::FindFocus() == c) return;
            const std::string s = FormatCoordForUnit(mm, m_imperial) + (m_imperial ? " mil" : " mm");
            const wxString wxs = wxString::FromUTF8(s);
            if (c->GetValue() != wxs) c->ChangeValue(wxs);
        };
        setNum(m_viaDInput.ctrl, viaD);
        setNum(m_viaHInput.ctrl, viaH);
        setNum(m_widthInput.ctrl, trkW);
        setNum(m_diffGapInput.ctrl, dGap);
        setNum(m_diffViaGapInput.ctrl, dVGap);
        if (SetWindowShownIfChanged(m_diffRowPanel, isDiff)) layoutChanged = true;

        const std::string vt = r.value("via_type", std::string("through"));
        m_viaTypeSeg->SetSelectedIndex(vt == "blind" ? 1 : (vt == "micro" ? 2 : 0));

        const std::string mode = r.value("mode", std::string("shove"));
        m_modeSeg->SetSelectedIndex(mode == "walkaround" ? 1 : (mode == "highlight" ? 2 : 0));

        const std::string cm = r.value("corner_mode", std::string("45"));
        if (m_cornerBar) m_cornerBar->SetCornerMode(cm);

        const std::string gl = r.value("gloss", std::string("medium"));
        m_glossSeg->SetSelectedIndex(gl == "low" ? 0 : (gl == "full" ? 2 : 1));

        SetCheckBoxIfChanged(m_shoveViasChk, r.value("shove_vias", true));
        SetCheckBoxIfChanged(m_removeLoopsChk, r.value("remove_loops", true));
        SetCheckBoxIfChanged(m_smoothDragChk, r.value("smooth_dragged", true));
        SetCheckBoxIfChanged(m_showClrChk, r.value("show_clearance", false));
        if (m_autoRetGndChk)
        {
            SetCheckBoxIfChanged(m_autoRetGndChk, r.value("auto_return_gnd_vias", false));
            if (SetWindowShownIfChanged(m_autoRetGndChk, isDiff)) layoutChanged = true;
        }

        m_syncing = false;
        if (layoutChanged)
        {
            RefreshSequoiaVerticalScroll(m_scroll);
        }
    }

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        SetBackgroundColour(c.chromeBg);
        if (m_headerPanel) m_headerPanel->SetBackgroundColour(c.chromeBg);
        if (m_scroll) m_scroll->SetBackgroundColour(c.chromeBg);
        if (m_titleLbl)
        {
            m_titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.5));
            m_titleLbl->SetForegroundColour(c.textPrimary);
            m_titleLbl->SetBackgroundColour(c.chromeBg);
        }
        if (m_subLbl)
        {
            m_subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
            m_subLbl->SetForegroundColour(c.textSecondary);
            m_subLbl->SetBackgroundColour(c.chromeBg);
        }
        if (m_exitBtn) { m_exitBtn->SetBackgroundColour(c.chromeBg); m_exitBtn->ApplyTheme(aDark); }
        if (m_viaPresetBtn) { m_viaPresetBtn->SetBackgroundColour(c.cardBg); m_viaPresetBtn->ApplyTheme(aDark); }
        if (m_widthPresetBtn) { m_widthPresetBtn->SetBackgroundColour(c.cardBg); m_widthPresetBtn->ApplyTheme(aDark); }
        if (m_placeViaBtn) { m_placeViaBtn->SetBackgroundColour(c.cardBg); m_placeViaBtn->ApplyTheme(aDark); }
        if (m_viaRulesBtn) { m_viaRulesBtn->SetBackgroundColour(c.cardBg); m_viaRulesBtn->ApplyTheme(aDark); }
        if (m_viaQuickPanel) m_viaQuickPanel->SetBackgroundColour(c.cardBg);
        for (const auto& qb : m_viaQuickBtns)
        {
            if (qb.btn)
            {
                qb.btn->SetBackgroundColour(c.cardBg);
                qb.btn->ApplyTheme(aDark);
            }
        }
        if (m_layerBtn) m_layerBtn->ApplyTheme(aDark);
        if (m_cornerBar) m_cornerBar->ApplyTheme(aDark);
        if (m_viaDiag) m_viaDiag->ApplyTheme(aDark);
        if (m_diffRowPanel) m_diffRowPanel->SetBackgroundColour(c.cardBg);
        for (auto* h : m_secHeaders) h->ApplyTheme(aDark);
        for (auto* card : m_cards) card->SetCardColours(c.cardBg, c.cardBorder);
        for (auto* l : m_mutedLabels)
        {
            l->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            l->SetForegroundColour(c.textSecondary);
            l->SetBackgroundColour(c.cardBg);
        }
        for (auto* l : m_primaryLabels)
        {
            l->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
            l->SetForegroundColour(c.textPrimary);
            l->SetBackgroundColour(c.cardBg);
        }
        for (auto* s : m_segs)
        {
            s->SetBackgroundColour(c.cardBg);
            s->ApplyTheme(aDark);
        }
        for (auto* ck : m_checks)
        {
            ck->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            ck->SetForegroundColour(c.textPrimary);
            ck->SetBackgroundColour(c.cardBg);
        }
        for (auto& inp : m_inputs) ApplyRoundedInputTheme(inp, aDark);
        SyncScrollWidthClamp(m_scroll);
        Refresh(false);
    }

private:
    struct ViaPresetItem
    {
        double      dMm        = 0.5080;
        double      hMm        = 0.3048;
        std::string label;
        bool        fromRule   = false;
        bool        builtinJlc = false;
    };

    struct ViaQuickChip
    {
        MacToolbarButton* btn = nullptr;
        double            dMm = 0.0;
        double            hMm = 0.0;
    };

    static std::vector<ViaPresetItem> defaultJlcViaPresets()
    {
        return {
            {0.5080, 0.3048, "12-20", false, true},
            {0.4064, 0.2540, "10-16", false, true},
            {0.3048, 0.2032, "8-12",  false, true},
        };
    }

    static bool viaMatches(double aD1, double aH1, double aD2, double aH2)
    {
        return std::abs(aD1 - aD2) <= 0.012 && std::abs(aH1 - aH2) <= 0.012;
    }

    static std::string formatViaShortLabel(const ViaPresetItem& aItem)
    {
        if (!aItem.label.empty())
            return aItem.label;
        const double hMil = aItem.hMm / 0.0254;
        const double dMil = aItem.dMm / 0.0254;
        char buf[48]{};
        if (std::abs(hMil - std::round(hMil)) < 0.15 && std::abs(dMil - std::round(dMil)) < 0.15)
            std::snprintf(buf, sizeof(buf), "%.0f-%.0f", std::round(hMil), std::round(dMil));
        else
            std::snprintf(buf, sizeof(buf), "%.2f/%.2f", aItem.hMm, aItem.dMm);
        return std::string(buf);
    }

    void rebuildViaQuickChips()
    {
        if (!m_viaQuickPanel || !m_viaQuickSizer) return;
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        m_viaQuickPanel->Freeze();
        m_viaQuickSizer->Clear(true);
        m_viaQuickBtns.clear();

        const size_t maxChips = std::min<size_t>(m_presetVias.size(), 6);
        for (size_t i = 0; i < maxChips; ++i)
        {
            const auto& vp = m_presetVias[i];
            const std::string chipText = formatViaShortLabel(vp);
            auto* b = new MacToolbarButton(m_viaQuickPanel, wxID_ANY, wxString::FromUTF8(chipText),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinHeightDip(23);
            b->SetBackgroundColour(c.cardBg);
            b->ApplyTheme(m_dark);
            b->SetActive(viaMatches(vp.dMm, vp.hMm, m_currentViaD, m_currentViaH));

            const char* tag = vp.builtinJlc ? "嘉立创常规" : (vp.fromRule ? "板级规则" : "预设");
            b->SetToolTip(wxString::Format(
                wxString::FromUTF8("钻孔 %.1f mil (%.3f mm) / 外径 %.1f mil (%.3f mm) · %s"),
                vp.hMm / 0.0254, vp.hMm, vp.dMm / 0.0254, vp.dMm, wxString::FromUTF8(tag)));
            b->Bind(wxEVT_BUTTON, [this, d = vp.dMm, h = vp.hMm](wxCommandEvent&) {
                sendRoutingPatch({{"via_diameter_mm", d}, {"via_drill_mm", h}});
            });
            m_viaQuickBtns.push_back({b, vp.dMm, vp.hMm});
            m_viaQuickSizer->Add(b, 1, wxEXPAND);
        }

        m_viaQuickPanel->SetBackgroundColour(c.cardBg);
        m_viaQuickPanel->Layout();
        m_viaQuickPanel->Thaw();
    }

    void syncActiveViaQuickChips()
    {
        for (const auto& qb : m_viaQuickBtns)
        {
            if (qb.btn)
                qb.btn->SetActive(viaMatches(qb.dMm, qb.hMm, m_currentViaD, m_currentViaH));
        }
    }

    void openViaRulesDialog()
    {
        if (!m_host) return;
        m_host->OpenBoardSetupDialog("tracks_vias");
        if (m_ownerPlayer)
        {
            nlohmann::json st;
            if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
                UpdateFromStateJson(st);
        }
    }

    void openViaPresetMenu()
    {
        if (!m_viaPresetBtn) return;
        const std::vector<ViaPresetItem>& list =
            m_presetVias.empty() ? defaultJlcViaPresets() : m_presetVias;
        std::vector<LixteenMenuEntry> entries;
        for (const auto& vp : list)
        {
            LixteenMenuEntry e;
            e.kind      = LixteenMenuEntry::Kind::Action;
            const std::string tag = vp.builtinJlc ? "嘉立创常规" : "板级规则";
            e.label     = wxString::Format(
                wxString::FromUTF8("%s mil  (%.2f / %.2f mm)  · %s"),
                wxString::FromUTF8(formatViaShortLabel(vp)),
                vp.hMm, vp.dMm, wxString::FromUTF8(tag));
            e.checkable = true;
            e.radio     = true;
            e.checked   = viaMatches(vp.dMm, vp.hMm, m_currentViaD, m_currentViaH);
            e.action    = [this, d = vp.dMm, h = vp.hMm]() {
                sendRoutingPatch({{"via_diameter_mm", d}, {"via_drill_mm", h}});
            };
            entries.push_back(std::move(e));
        }
        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep));

        LixteenMenuEntry manage;
        manage.kind   = LixteenMenuEntry::Kind::Action;
        manage.label  = wxString::FromUTF8("在规则中管理过孔预设...");
        manage.action = [this]() { openViaRulesDialog(); };
        entries.push_back(std::move(manage));

        ShowLixteenPopupMenu(m_viaPresetBtn, entries, wxPoint(-FromDIP(160), m_viaPresetBtn->GetSize().y + FromDIP(2)));
    }

    void openWidthPresetMenu()
    {
        if (!m_widthPresetBtn) return;
        std::vector<LixteenMenuEntry> entries;
        if (m_isDiffPair && !m_diffPresets.empty())
        {
            for (const auto& dp : m_diffPresets)
            {
                LixteenMenuEntry e;
                e.kind      = LixteenMenuEntry::Kind::Action;
                e.label     = wxString::Format("W %.3f / G %.3f mm (%.1f/%.1f mil)",
                                               dp.wMm, dp.gMm, dp.wMm / 0.0254, dp.gMm / 0.0254);
                e.checkable = true;
                e.radio     = true;
                e.checked   = (std::abs(dp.wMm - m_currentTrackW) < 0.005);
                e.action    = [this, dp]() {
                    sendRoutingPatch({{"diff_width_mm", dp.wMm}, {"diff_gap_mm", dp.gMm}, {"diff_via_gap_mm", dp.vgMm}});
                };
                entries.push_back(std::move(e));
            }
            ShowLixteenPopupMenu(m_widthPresetBtn, entries, wxPoint(-FromDIP(110), m_widthPresetBtn->GetSize().y + FromDIP(2)));
            return;
        }
        std::vector<double> candidates = m_presetWidthsMm;
        if (candidates.empty())
            candidates = {0.15, 0.20, 0.25, 0.30, 0.40, 0.50, 0.80, 1.00};
        else
        {
            for (double d : {0.15, 0.20, 0.25, 0.30, 0.50, 0.80})
            {
                bool dup = false;
                for (double x : candidates)
                {
                    if (std::abs(x - d) < 0.005) { dup = true; break; }
                }
                if (!dup) candidates.push_back(d);
            }
            std::sort(candidates.begin(), candidates.end());
        }

        for (double wMm : candidates)
        {
            LixteenMenuEntry e;
            e.kind      = LixteenMenuEntry::Kind::Action;
            e.label     = wxString::Format("%.3f mm  (%.1f mil)", wMm, wMm / 0.0254);
            e.checkable = true;
            e.radio     = true;
            e.checked   = (std::abs(wMm - m_currentTrackW) < 0.005);
            e.action    = [this, wMm]() {
                sendRoutingPatch({{m_isDiffPair ? "diff_width_mm" : "track_width_mm", wMm}});
            };
            entries.push_back(std::move(e));
        }
        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep));
        LixteenMenuEntry manage;
        manage.kind   = LixteenMenuEntry::Kind::Action;
        manage.label  = wxString::FromUTF8("在规则中管理线宽与过孔预设...");
        manage.action = [this]() { openViaRulesDialog(); };
        entries.push_back(std::move(manage));
        ShowLixteenPopupMenu(m_widthPresetBtn, entries, wxPoint(-FromDIP(120), m_widthPresetBtn->GetSize().y + FromDIP(2)));
    }

    void sendRoutingPatch(nlohmann::json aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        aPatch["target"] = "routing";
        std::string err;
        m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err);
        nlohmann::json st;
        if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
            UpdateFromStateJson(st);
        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas())
            canvas->SetFocus();
    }

    LIXTEEN_WORKBENCH_HOST*       m_host          = nullptr;
    KIWAY_PLAYER*                 m_ownerPlayer   = nullptr;
    bool                          m_dark          = true;
    bool                          m_syncing       = false;
    bool                          m_imperial      = false;
    bool                          m_isDiffPair    = false;
    double                        m_currentViaD   = 0.5080;
    double                        m_currentViaH   = 0.3048;
    double                        m_currentTrackW = 0.25;
    std::string                   m_lastLayerSig;
    std::string                   m_lastViaPresetSig;
    std::vector<double>           m_presetWidthsMm;
    std::vector<ViaPresetItem>    m_presetVias;
    struct DiffPresetItem { double wMm = 0.2, gMm = 0.15, vgMm = 0.15; };
    std::vector<DiffPresetItem>   m_diffPresets;
    wxPanel*                      m_diffRowPanel  = nullptr;
    RoundedInputBox               m_diffGapInput;
    RoundedInputBox               m_diffViaGapInput;
    wxPanel*                      m_headerPanel   = nullptr;
    wxStaticText*                 m_titleLbl      = nullptr;
    wxStaticText*                 m_subLbl        = nullptr;
    MacToolbarButton*             m_exitBtn       = nullptr;
    wxScrolledWindow*             m_scroll        = nullptr;
    wxStaticText*                 m_netNameLbl    = nullptr;
    wxStaticText*                 m_netClassLbl   = nullptr;
    wxStaticText*                 m_lengthLbl     = nullptr;
    wxStaticText*                 m_delayLbl      = nullptr;
    MacLayerPickerBtn*            m_layerBtn      = nullptr;
    ViaTrackDiagramCanvas*        m_viaDiag       = nullptr;
    RoundedInputBox               m_viaDInput;
    RoundedInputBox               m_viaHInput;
    RoundedInputBox               m_widthInput;
    MacToolbarButton*             m_viaPresetBtn   = nullptr;
    MacToolbarButton*             m_widthPresetBtn = nullptr;
    wxPanel*                      m_viaQuickPanel  = nullptr;
    wxFlexGridSizer*              m_viaQuickSizer  = nullptr;
    std::vector<ViaQuickChip>     m_viaQuickBtns;
    MacSegmentedControl*          m_viaTypeSeg    = nullptr;
    MacToolbarButton*             m_placeViaBtn   = nullptr;
    MacToolbarButton*             m_viaRulesBtn   = nullptr;
    MacSegmentedControl*          m_modeSeg       = nullptr;
    AdCornerStyleBar*             m_cornerBar     = nullptr;
    MacSegmentedControl*          m_glossSeg      = nullptr;
    wxCheckBox*                   m_shoveViasChk  = nullptr;
    wxCheckBox*                   m_removeLoopsChk = nullptr;
    wxCheckBox*                   m_smoothDragChk = nullptr;
    wxCheckBox*                   m_showClrChk    = nullptr;
    wxCheckBox*                   m_autoRetGndChk = nullptr;
    wxStaticText*                 m_tipLbl        = nullptr;
    std::vector<InspectorSectionHeader*> m_secHeaders;
    std::vector<MacCardPanel*>    m_cards;
    std::vector<wxStaticText*>    m_mutedLabels;
    std::vector<wxStaticText*>    m_primaryLabels;
    std::vector<MacSegmentedControl*> m_segs;
    std::vector<wxCheckBox*>      m_checks;
    std::vector<RoundedInputBox>  m_inputs;
};

}  // namespace

LIXTEEN_ROUTING_INSPECTOR_PANEL* CreateRoutingInspectorPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer)
{
    return new RoutingInspectorPanelImpl(aParent, aHost, aOwnerPlayer);
}

}  // namespace lixteen::wb
