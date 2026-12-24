#include "kicad_wb/lixteen_check_launcher_dialog.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"

#include <lixteen_theme_bridge.h>

#include <wx/checkbox.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/scrolwin.h>
#include <wx/stattext.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <unordered_map>

namespace lixteen::wb
{

namespace
{

struct RememberedCheckState
{
    bool                                  initialized   = false;
    int                                   active_preset = 1;
    std::unordered_map<std::string, bool> item_checked;
    bool                                  opt1          = true;
    bool                                  opt2          = false;
};

RememberedCheckState& GetRememberedState(CheckLauncherMode aMode)
{
    static RememberedCheckState sDrcState;
    static RememberedCheckState sErcState;
    return (aMode == CheckLauncherMode::PcbDrc) ? sDrcState : sErcState;
}

void DrawSequoiaCheckbox(wxGraphicsContext& aGc,
                         const wxRect&      aRect,
                         int                aState,  // 0=off, 1=checked, 2=indeterminate
                         const LIXTEEN_UI_PALETTE& aPal)
{
    const double r = std::max(3.5, aRect.height * 0.24);
    if (aState > 0)
    {
        aGc.SetBrush(wxBrush(aPal.accentBlue));
        aGc.SetPen(wxPen(aPal.accentBlue, 1.0));
        aGc.DrawRoundedRectangle(aRect.x + 0.5, aRect.y + 0.5, aRect.width - 1.0, aRect.height - 1.0, r);

        wxGraphicsPenInfo pi(*wxWHITE);
        pi.Width(std::max(1.7, aRect.height * 0.13));
        pi.Cap(wxCAP_ROUND);
        pi.Join(wxJOIN_ROUND);
        aGc.SetPen(aGc.CreatePen(pi));
        if (aState == 1)
        {
            wxGraphicsPath p = aGc.CreatePath();
            p.MoveToPoint(aRect.x + aRect.width * 0.24, aRect.y + aRect.height * 0.52);
            p.AddLineToPoint(aRect.x + aRect.width * 0.43, aRect.y + aRect.height * 0.72);
            p.AddLineToPoint(aRect.x + aRect.width * 0.76, aRect.y + aRect.height * 0.30);
            aGc.StrokePath(p);
        }
        else
        {
            aGc.StrokeLine(aRect.x + aRect.width * 0.25, aRect.y + aRect.height * 0.50,
                           aRect.x + aRect.width * 0.75, aRect.y + aRect.height * 0.50);
        }
    }
    else
    {
        aGc.SetBrush(wxBrush(aPal.surfaceBg));
        aGc.SetPen(wxPen(aPal.hairline, 1.2));
        aGc.DrawRoundedRectangle(aRect.x + 0.5, aRect.y + 0.5, aRect.width - 1.0, aRect.height - 1.0, r);
    }
}

}  // namespace

// ============================================================================
// Blue Rounded Checkmark Icon Badge in Dialog Header
// ============================================================================
class LIXTEEN_CHECK_LAUNCHER_DIALOG::HeaderIconBadge : public wxPanel
{
public:
    explicit HeaderIconBadge(wxWindow* aParent) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(38, 38)));
        SetMaxSize(FromDIP(wxSize(38, 38)));
        Bind(wxEVT_PAINT, &HeaderIconBadge::onPaint, this);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize sz = GetClientSize();
        dc.SetBrush(wxBrush(pal.chromeBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.GetWidth(), sz.GetHeight());

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
            return;

        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        gc->SetBrush(wxBrush(pal.accentBlue));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRoundedRectangle(1, 1, sz.GetWidth() - 2, sz.GetHeight() - 2, FromDIP(10));

        wxGraphicsPenInfo pi(*wxWHITE);
        pi.Width(FromDIP(2.4));
        pi.Cap(wxCAP_ROUND);
        pi.Join(wxJOIN_ROUND);
        gc->SetPen(gc->CreatePen(pi));
        wxGraphicsPath p = gc->CreatePath();
        p.MoveToPoint(sz.GetWidth() * 0.28, sz.GetHeight() * 0.52);
        p.AddLineToPoint(sz.GetWidth() * 0.44, sz.GetHeight() * 0.68);
        p.AddLineToPoint(sz.GetWidth() * 0.73, sz.GetHeight() * 0.34);
        gc->StrokePath(p);
    }
};

// ============================================================================
// Grouped Chip Card (Tri-state Group Header + Flow-Wrapped Clickable Pill Chips)
// ============================================================================
class LIXTEEN_CHECK_LAUNCHER_DIALOG::CheckGroupCard : public wxPanel
{
public:
    CheckGroupCard(wxWindow*                 aParent,
                   CheckChipGroup*           aGroup,
                   std::function<void()>     aOnChanged) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
        m_group(aGroup),
        m_onChanged(std::move(aOnChanged))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(340, 108)));

        Bind(wxEVT_PAINT, &CheckGroupCard::onPaint, this);
        Bind(wxEVT_LEFT_DOWN, &CheckGroupCard::onLeftDown, this);
        Bind(wxEVT_MOTION, &CheckGroupCard::onMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, &CheckGroupCard::onLeave, this);
        Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
            recomputeHitRects();
            Refresh(false);
            e.Skip();
        });
    }

    void RefreshCard()
    {
        recomputeHitRects();
        Refresh(false);
    }

private:
    void recomputeHitRects()
    {
        m_chipRects.clear();
        if (!m_group)
            return;

        const wxSize sz = GetClientSize();
        const int    padX = FromDIP(13);
        const int    hdrH = FromDIP(34);
        m_headerRect      = wxRect(FromDIP(6), FromDIP(4), std::max(40, sz.GetWidth() - FromDIP(12)), hdrH);

        const wxFont chipFont = LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6);
        if (m_cachedItemWidths.size() != m_group->items.size() || m_cachedDpiY != GetDPI().y
            || m_cachedFont != chipFont)
        {
            m_cachedDpiY = GetDPI().y;
            m_cachedFont = chipFont;
            m_cachedItemWidths.clear();
            m_cachedItemWidths.reserve(m_group->items.size());
            wxInfoDC dc(this);
            dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6));
            for (const CheckChipItem& item : m_group->items)
            {
                wxCoord tw = 0, th = 0;
                dc.GetTextExtent(wxString::FromUTF8(item.label), &tw, &th);
                m_cachedItemWidths.push_back(tw);
            }
        }

        const int chipH    = FromDIP(28);
        const int gapX     = FromDIP(7);
        const int gapY     = FromDIP(7);
        const int cbArea   = FromDIP(22);
        const int chipPad  = FromDIP(10);
        const int maxRight = std::max(padX + FromDIP(120), sz.GetWidth() - padX);

        int curX = padX;
        int curY = FromDIP(42);

        for (size_t idx = 0; idx < m_group->items.size(); ++idx)
        {
            const int tw = m_cachedItemWidths[idx];
            const int w  = std::min(maxRight - padX, chipPad + cbArea + tw + chipPad);
            if (curX > padX && curX + w > maxRight)
            {
                curX = padX;
                curY += chipH + gapY;
            }
            m_chipRects.emplace_back(curX, curY, w, chipH);
            curX += w + gapX;
        }

        const int neededH = std::max(FromDIP(108), curY + chipH + FromDIP(12));
        if (GetMinHeight() != neededH)
        {
            SetMinSize(wxSize(FromDIP(340), neededH));
            if (auto* scroll = dynamic_cast<wxScrolledWindow*>(GetParent()))
            {
                scroll->CallAfter([scroll]() {
                    if (scroll->IsBeingDeleted() || !scroll->GetSizer())
                        return;
                    const auto pos = scroll->GetViewStart();
                    scroll->FitInside();
                    scroll->Layout();
                    scroll->Scroll(pos.x, pos.y);
                });
            }
        }
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize sz = GetClientSize();

        dc.SetBrush(wxBrush(pal.surfaceBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.GetWidth(), sz.GetHeight());

        if (!m_group)
            return;

        if (m_chipRects.size() != m_group->items.size())
            recomputeHitRects();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
            return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        int checkedCount = 0;
        for (const auto& it : m_group->items)
            if (it.checked) ++checkedCount;
        const int totalCount = static_cast<int>(m_group->items.size());

        // Outer rounded card border (subtle blue tint if any checked)
        const wxColour cardBorder =
            (checkedCount > 0)
                ? (pal.dark ? wxColour(55, 92, 148) : wxColour(186, 214, 249))
                : pal.hairline;
        gc->SetBrush(wxBrush(pal.cardBg));
        gc->SetPen(wxPen(cardBorder, 1.0));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.GetWidth() - 1.0, sz.GetHeight() - 1.0, FromDIP(10));

        // Group header tri-state checkbox + title + N/M counter
        const int cbSize = FromDIP(16);
        const int hdrMidY = FromDIP(22);
        const wxRect grpCbRect(FromDIP(13), hdrMidY - cbSize / 2, cbSize, cbSize);
        const int triState = (checkedCount == totalCount && totalCount > 0)
                                 ? 1
                                 : (checkedCount > 0 ? 2 : 0);
        DrawSequoiaCheckbox(*gc, grpCbRect, triState, pal);

        // Sub-item pill chips (Pass 1: vector rounded pill shapes + checkboxes via GDI+)
        const int subCb = FromDIP(14);
        for (size_t i = 0; i < m_group->items.size() && i < m_chipRects.size(); ++i)
        {
            const CheckChipItem& item = m_group->items[i];
            const wxRect&        rc   = m_chipRects[i];
            const bool           hov  = (static_cast<int>(i) == m_hoverChip);

            wxColour fill = item.checked ? pal.accentBlueSoftBg : pal.surfaceBg;
            wxColour bdr  = item.checked
                                ? (pal.dark ? wxColour(64, 128, 214) : wxColour(156, 198, 250))
                                : pal.hairline;
            if (hov)
            {
                bdr = pal.accentBlue;
                if (!item.checked)
                    fill = pal.btnHoverBg;
            }

            gc->SetBrush(wxBrush(fill));
            gc->SetPen(wxPen(bdr, 1.0));
            gc->DrawRoundedRectangle(rc.x + 0.5, rc.y + 0.5, rc.width - 1.0, rc.height - 1.0, FromDIP(8));

            const wxRect cRect(rc.x + FromDIP(9), rc.y + (rc.height - subCb) / 2, subCb, subCb);
            DrawSequoiaCheckbox(*gc, cRect, item.checked ? 1 : 0, pal);
        }

        // Release GDI+ Graphics before ClearType GDI DrawText on physical-pixel wxMemoryDC.
        gc.reset();

        const wxFont titleFont =
            LixteenScaleFontForMemoryDC(this, dc, LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.2));
        dc.SetFont(titleFont);
        dc.SetTextForeground(pal.textPrimary);
        const wxString titleWx = wxString::FromUTF8(m_group->title);
        wxCoord tw = 0, th = 0;
        dc.GetTextExtent(titleWx, &tw, &th);
        dc.DrawText(titleWx, grpCbRect.GetRight() + FromDIP(9), hdrMidY - th / 2);

        const wxString cntWx = wxString::Format(wxS("%d/%d"), checkedCount, totalCount);
        const wxFont   cntFont =
            LixteenScaleFontForMemoryDC(this, dc, LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.8));
        dc.SetFont(cntFont);
        dc.SetTextForeground(checkedCount > 0 ? pal.accentBlueSoftFg : pal.textSecondary);
        wxCoord cw = 0, ch = 0;
        dc.GetTextExtent(cntWx, &cw, &ch);
        dc.DrawText(cntWx, sz.GetWidth() - FromDIP(14) - cw, hdrMidY - ch / 2);

        const wxFont chipFont =
            LixteenScaleFontForMemoryDC(this, dc, LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.6));
        dc.SetFont(chipFont);

        for (size_t i = 0; i < m_group->items.size() && i < m_chipRects.size(); ++i)
        {
            const CheckChipItem& item = m_group->items[i];
            const wxRect&        rc   = m_chipRects[i];
            const wxRect         cRect(rc.x + FromDIP(9), rc.y + (rc.height - subCb) / 2, subCb, subCb);
            const wxString       lbl = wxString::FromUTF8(item.label);
            dc.SetTextForeground(item.checked ? pal.accentBlueSoftFg : pal.textSecondary);
            wxCoord lw = 0, lh = 0;
            dc.GetTextExtent(lbl, &lw, &lh);
            dc.DrawText(lbl, cRect.GetRight() + FromDIP(7), rc.y + (rc.height - lh) / 2);
        }
    }

    void onLeftDown(wxMouseEvent& aEvent)
    {
        if (!m_group)
            return;
        const wxPoint pt = aEvent.GetPosition();

        for (size_t i = 0; i < m_chipRects.size() && i < m_group->items.size(); ++i)
        {
            if (m_chipRects[i].Contains(pt))
            {
                m_group->items[i].checked = !m_group->items[i].checked;
                Refresh(false);
                if (m_onChanged)
                    m_onChanged();
                return;
            }
        }

        if (m_headerRect.Contains(pt))
        {
            bool anyUnchecked = false;
            for (const auto& it : m_group->items)
            {
                if (!it.checked)
                {
                    anyUnchecked = true;
                    break;
                }
            }
            for (auto& it : m_group->items)
                it.checked = anyUnchecked;
            Refresh(false);
            if (m_onChanged)
                m_onChanged();
        }
    }

    void onMotion(wxMouseEvent& aEvent)
    {
        const wxPoint pt = aEvent.GetPosition();
        int hit = -1;
        for (size_t i = 0; i < m_chipRects.size(); ++i)
        {
            if (m_chipRects[i].Contains(pt))
            {
                hit = static_cast<int>(i);
                break;
            }
        }
        const bool overInteractive = (hit >= 0 || m_headerRect.Contains(pt));
        SetCursor(overInteractive ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
        if (hit != m_hoverChip)
        {
            m_hoverChip = hit;
            Refresh(false);
        }
    }

    void onLeave(wxMouseEvent&)
    {
        if (m_hoverChip != -1)
        {
            m_hoverChip = -1;
            Refresh(false);
        }
        SetCursor(wxNullCursor);
    }

    CheckChipGroup*       m_group      = nullptr;
    std::function<void()> m_onChanged;
    wxRect                m_headerRect;
    std::vector<wxRect>   m_chipRects;
    std::vector<int>      m_cachedItemWidths;
    int                   m_cachedDpiY = 0;
    wxFont                m_cachedFont;
    int                   m_hoverChip  = -1;
};


// ============================================================================
// LIXTEEN_CHECK_LAUNCHER_DIALOG Implementation
// ============================================================================
LIXTEEN_CHECK_LAUNCHER_DIALOG::LIXTEEN_CHECK_LAUNCHER_DIALOG(wxWindow*               aParent,
                                                             LIXTEEN_WORKBENCH_HOST* aHost,
                                                             CheckLauncherMode       aMode) :
    wxDialog(aParent,
             wxID_ANY,
             aMode == CheckLauncherMode::PcbDrc
                 ? wxString::FromUTF8("运行 PCB 设计规则检查 (DRC)")
                 : wxString::FromUTF8("运行原理图电气规则检查 (ERC)"),
             wxDefaultPosition,
             wxDefaultSize,
             wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN),
    m_host(aHost),
    m_mode(aMode),
    m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : false)
{
    initDefaultGroups();
    loadRememberedState();

    const LIXTEEN_UI_PALETTE& pal   = LixteenGetActiveUiPalette();
    const bool                isDrc = (m_mode == CheckLauncherMode::PcbDrc);

    SetBackgroundColour(pal.surfaceBg);
    LixteenApplyWindowChromeTheme(this);

    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Header Bar
    auto* headerPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    headerPanel->SetBackgroundColour(pal.chromeBg);
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);

    auto* iconBadge = new HeaderIconBadge(headerPanel);
    auto* titleCol  = new wxBoxSizer(wxVERTICAL);

    auto* titleLbl = new wxStaticText(
        headerPanel, wxID_ANY,
        isDrc ? wxString::FromUTF8("运行 PCB 设计规则检查 (DRC)")
              : wxString::FromUTF8("运行原理图电气规则检查 (ERC)"));
    titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 2.2));
    titleLbl->SetForegroundColour(pal.textPrimary);

    auto* subLbl = new wxStaticText(
        headerPanel, wxID_ANY,
        isDrc ? wxString::FromUTF8("勾选本次运行范围（不影响板卡永久规则）· 完成后自动关闭并同步到左侧「PCB 检查」栏")
              : wxString::FromUTF8("勾选本次运行范围（不影响工程永久规则）· 完成后自动关闭并同步到左侧「ERC 检查」栏"));
    subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.8));
    subLbl->SetForegroundColour(pal.textSecondary);

    titleCol->Add(titleLbl, 0, wxBOTTOM, FromDIP(2));
    titleCol->Add(subLbl, 0);

    hdrRow->Add(iconBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    hdrRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL);

    auto* hdrPad = new wxBoxSizer(wxVERTICAL);
    hdrPad->Add(hdrRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(14));
    headerPanel->SetSizer(hdrPad);
    root->Add(headerPanel, 0, wxEXPAND);

    // Subtle hairline divider
    auto* divTop = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
    divTop->SetBackgroundColour(pal.hairline);
    root->Add(divTop, 0, wxEXPAND);

    // 2. Scene Preset Bar + Count Badge + Select All / Clear
    auto* presetRow = new wxBoxSizer(wxHORIZONTAL);
    auto* presetLbl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("场景预设:"));
    presetLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.5));
    presetLbl->SetForegroundColour(pal.textSecondary);
    presetRow->Add(presetLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    const char* presetLabels[3] = {
        isDrc ? "布线速查" : "画图速查",
        "标准检查 (推荐)",
        isDrc ? "投产全检" : "出网表全检"
    };
    for (int i = 0; i < 3; ++i)
    {
        m_presetBtns[i] = new MacToolbarButton(
            this, wxID_ANY, wxString::FromUTF8(presetLabels[i]),
            MacIconId::None, MacButtonVariant::Capsule);
        m_presetBtns[i]->SetMinHeightDip(28);
        m_presetBtns[i]->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent&) { applyPreset(i); });
        presetRow->Add(m_presetBtns[i], 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    }

    presetRow->AddStretchSpacer(1);

    m_countBadge = new MacStatusBadge(this, wxString::FromUTF8("已选 0 / 0 项"), MacBadgeTone::Accent, false);
    presetRow->Add(m_countBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    m_selectAllBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("全选"),
                                          MacIconId::None, MacButtonVariant::Ghost);
    m_selectAllBtn->SetMinHeightDip(24);
    m_selectAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setAllChecked(true); });
    presetRow->Add(m_selectAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_clearSelBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("清空"),
                                         MacIconId::None, MacButtonVariant::Ghost);
    m_clearSelBtn->SetMinHeightDip(24);
    m_clearSelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setAllChecked(false); });
    presetRow->Add(m_clearSelBtn, 0, wxALIGN_CENTER_VERTICAL);

    root->Add(presetRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    // 3. Pre-run Options Row
    auto* optRow = new wxBoxSizer(wxHORIZONTAL);
    const auto& remembered = GetRememberedState(m_mode);
    if (isDrc)
    {
        m_optCb1 = new wxCheckBox(this, wxID_ANY, wxString::FromUTF8("运行前重新填充所有动态覆铜"));
        m_optCb1->SetValue(remembered.initialized ? remembered.opt1 : true);
        m_optCb1->SetForegroundColour(pal.textPrimary);

        m_optCb2 = new wxCheckBox(this, wxID_ANY, wxString::FromUTF8("报告单根走线的全部违规点（不合并）"));
        m_optCb2->SetValue(remembered.initialized ? remembered.opt2 : false);
        m_optCb2->SetForegroundColour(pal.textPrimary);

        optRow->Add(m_optCb1, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(20));
        optRow->Add(m_optCb2, 0, wxALIGN_CENTER_VERTICAL);
    }
    else
    {
        m_optCb1 = new wxCheckBox(this, wxID_ANY, wxString::FromUTF8("仅检查当前原理图页（默认检查全工程）"));
        m_optCb1->SetValue(remembered.initialized ? remembered.opt1 : false);
        m_optCb1->SetForegroundColour(pal.textPrimary);
        optRow->Add(m_optCb1, 0, wxALIGN_CENTER_VERTICAL);
    }
    root->Add(optRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 4. 2x3 Grid of 6 Grouped Chip Cards
    auto* cards = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                       wxVSCROLL | wxHSCROLL | wxBORDER_NONE);
    cards->SetBackgroundColour(GetBackgroundColour());
    cards->SetScrollRate(FromDIP(12), FromDIP(12));
    auto* gridSizer = new wxFlexGridSizer(0, 2, FromDIP(10), FromDIP(12));
    gridSizer->AddGrowableCol(0, 1);
    gridSizer->AddGrowableCol(1, 1);

    for (auto& grp : m_groups)
    {
        auto* card = new CheckGroupCard(cards, &grp, [this]() {
            m_activePreset = -1;
            syncUiState();
        });
        m_groupCards.push_back(card);
        gridSizer->Add(card, 1, wxEXPAND);
    }
    cards->SetSizer(gridSizer);
    cards->FitInside();
    root->Add(cards, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    // 5. Footer Bar
    auto* divBot = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 1));
    divBot->SetBackgroundColour(pal.hairline);
    root->Add(divBot, 0, wxEXPAND | wxTOP, FromDIP(14));

    auto* footerPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    footerPanel->SetBackgroundColour(pal.chromeBg);
    auto* footRow = new wxBoxSizer(wxHORIZONTAL);

    m_rulesBtn = new MacToolbarButton(
        footerPanel, wxID_ANY,
        isDrc ? wxString::FromUTF8("编辑设计规则与容限...")
              : wxString::FromUTF8("电气检查规则设置..."),
        MacIconId::DesignRules, MacButtonVariant::Capsule);
    m_rulesBtn->SetUseParentBg(true);
    m_rulesBtn->SetMinHeightDip(32);
    m_rulesBtn->Bind(wxEVT_BUTTON, [this, isDrc](wxCommandEvent&) {
        saveRememberedState();
        EndModal(wxID_CANCEL);
        if (m_host)
        {
            if (isDrc)
                m_host->OpenBoardSetupDialog("constraints");
            else
                m_host->OpenSchematicSetupDialog("severities");
        }
    });

    m_clearMarkBtn = new MacToolbarButton(
        footerPanel, wxID_ANY,
        isDrc ? wxString::FromUTF8("清除标记") : wxString::FromUTF8("清空结果"),
        MacIconId::None, MacButtonVariant::DangerSoft);
    m_clearMarkBtn->SetUseParentBg(true);
    m_clearMarkBtn->SetMinHeightDip(32);
    m_clearMarkBtn->Bind(wxEVT_BUTTON, [this, isDrc](wxCommandEvent&) {
        if (m_host)
        {
            if (isDrc)
                m_host->ClearPcbOnlineDrc();
            else
                m_host->ClearInspectionDiagnostics();
        }
    });

    m_cancelBtn = new MacToolbarButton(
        footerPanel, wxID_CANCEL, wxString::FromUTF8("取消"),
        MacIconId::None, MacButtonVariant::Capsule);
    m_cancelBtn->SetUseParentBg(true);
    m_cancelBtn->SetMinHeightDip(32);
    m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });

    m_runBtn = new MacToolbarButton(
        footerPanel, wxID_OK,
        isDrc ? wxString::FromUTF8("▶ 开始运行 DRC") : wxString::FromUTF8("▶ 开始运行 ERC"),
        MacIconId::None, MacButtonVariant::PrimaryAccent);
    m_runBtn->SetUseParentBg(true);
    m_runBtn->SetMinHeightDip(32);
    m_runBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (SelectedItemCount() == 0)
            return;
        saveRememberedState();
        EndModal(wxID_OK);
    });

    footRow->Add(m_rulesBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    footRow->Add(m_clearMarkBtn, 0, wxALIGN_CENTER_VERTICAL);
    footRow->AddStretchSpacer(1);
    footRow->Add(m_cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    footRow->Add(m_runBtn, 0, wxALIGN_CENTER_VERTICAL);

    auto* footPad = new wxBoxSizer(wxVERTICAL);
    footPad->Add(footRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
    footerPanel->SetSizer(footPad);
    root->Add(footerPanel, 0, wxEXPAND);

    SetSizer(root);
    syncUiState();

    LixteenApplyUiFontToWindowTree(this);
    SyncWindowSubtreeExplorerTheme(this, pal.dark);
    FitAndClampDialogToDisplay(this, isDrc ? wxSize(790, 560) : wxSize(760, 510), wxSize(700, 470));
    for (auto* card : m_groupCards)
        card->RefreshCard();
    CentreOnParent();
}

void LIXTEEN_CHECK_LAUNCHER_DIALOG::initDefaultGroups()
{
    m_groups.clear();
    if (m_mode == CheckLauncherMode::PcbDrc)
    {
        m_groups = {
            {
                "① 电气连通",
                {
                    {"connectivity", "未连接与飞线", {"connectivity"}, false, true, true, true},
                    {"zone_conn", "覆铜孤岛与热焊盘", {"zone connections"}, false, true, true, true},
                    {"disallow", "禁布区 (Keepout)", {"disallow"}, false, true, true, true},
                }
            },
            {
                "② 间距安规",
                {
                    {"clearance", "铜箔与焊盘间距", {"clearance"}, false, true, true, true},
                    {"hole_to_hole", "钻孔孔间距", {"hole_to_hole_clearance"}, false, true, true, true},
                    {"edge_clr", "板边安全距离", {"edge_clearance"}, false, true, true, true},
                    {"creepage", "高压爬电距离", {"creepage"}, false, true, false, true},
                }
            },
            {
                "③ 线宽钻孔",
                {
                    {"width", "最小线宽与铜宽", {"width", "copper width", "angle", "segment_length"}, false, true, true, true},
                    {"via_drill", "过孔与钻孔尺寸", {"diameter", "hole_size"}, false, true, true, true},
                    {"annular", "焊环宽度", {"annular_width"}, false, true, true, true},
                }
            },
            {
                "④ 高速阻抗",
                {
                    {"diff_pair", "差分耦合与偏斜", {"diff_pair_coupling"}, false, true, true, true},
                    {"matched_len", "单端与差分等长", {"length"}, false, true, true, true},
                    {"impedance", "目标阻抗校验", {}, true, true, true, true},
                }
            },
            {
                "⑤ 工艺丝印",
                {
                    {"solder_mask", "阻焊桥与开窗", {"solder_mask_issues"}, false, true, false, true},
                    {"silk_clr", "丝印压焊盘/重叠", {"silk_clearance"}, false, true, false, true},
                    {"text_sliver", "字符尺寸与铜毛刺", {"text_dimensions", "text_mirroring", "sliver checker"}, false, true, false, true},
                }
            },
            {
                "⑥ 装配与同步",
                {
                    {"courtyard_phys", "占地区与物理间隙", {"courtyard_clearance", "physical_clearance", "miscellaneous"}, false, true, false, true},
                    {"sch_parity", "原理图一致性", {"schematic_parity"}, false, false, false, false},
                    {"lib_parity", "封装库副本一致性", {"library_parity", "footprint checks"}, false, false, false, false},
                }
            }
        };
    }
    else
    {
        m_groups = {
            {
                "① 引脚连接",
                {
                    {"pin_conflict", "引脚电气冲突", {"pin_conflict"}, false, true, true, true},
                    {"pin_unconnected", "未连接引脚", {"pin_unconnected"}, false, true, true, true},
                    {"wire_dangling", "悬空导线与节点", {"wire_dangling"}, false, true, true, true},
                }
            },
            {
                "② 电源供电",
                {
                    {"power_driven", "电源驱动与供电网", {"power_driven"}, false, true, true, true},
                }
            },
            {
                "③ 标号与总线",
                {
                    {"label_isolated", "单端孤立标号", {"label_isolated"}, false, true, true, true},
                    {"label_similar", "拼写相近防呆", {"label_similar"}, false, true, true, true},
                    {"hier_bus", "层次端口与总线", {"hier_bus"}, false, true, true, true},
                }
            },
            {
                "④ 芯片互连",
                {
                    {"uart_swap", "芯片间串口反接", {"uart_swap"}, false, true, true, true},
                    {"diff_naming", "差分对命名规范", {"diff_naming"}, false, true, true, true},
                }
            },
            {
                "⑤ 编号封装",
                {
                    {"annotation", "未编号与重复位号", {"annotation"}, false, true, false, true},
                    {"footprint_link", "封装关联与匹配", {"footprint_link"}, false, true, false, true},
                }
            },
            {
                "⑥ 符号与图框",
                {
                    {"misc_erc", "图框与杂项检查", {"misc_erc"}, false, true, false, true},
                    {"lib_parity", "符号库版本差异", {"lib_parity"}, false, false, false, false},
                }
            }
        };
    }
}

void LIXTEEN_CHECK_LAUNCHER_DIALOG::loadRememberedState()
{
    const auto& st = GetRememberedState(m_mode);
    if (!st.initialized)
    {
        m_activePreset = 1;
        return;
    }
    m_activePreset = st.active_preset;
    for (auto& g : m_groups)
    {
        for (auto& it : g.items)
        {
            if (auto found = st.item_checked.find(it.id); found != st.item_checked.end())
                it.checked = found->second;
        }
    }
}

void LIXTEEN_CHECK_LAUNCHER_DIALOG::saveRememberedState() const
{
    auto& st         = GetRememberedState(m_mode);
    st.initialized   = true;
    st.active_preset = m_activePreset;
    st.item_checked.clear();
    for (const auto& g : m_groups)
    {
        for (const auto& it : g.items)
            st.item_checked[it.id] = it.checked;
    }
    if (m_optCb1)
        st.opt1 = m_optCb1->GetValue();
    if (m_optCb2)
        st.opt2 = m_optCb2->GetValue();
}

void LIXTEEN_CHECK_LAUNCHER_DIALOG::applyPreset(int aPresetIdx)
{
    m_activePreset = aPresetIdx;
    for (auto& g : m_groups)
    {
        for (auto& it : g.items)
        {
            if (aPresetIdx == 0)
                it.checked = it.in_fast;
            else if (aPresetIdx == 1)
                it.checked = it.in_standard;
            else
                it.checked = true;
        }
    }
    if (m_mode == CheckLauncherMode::PcbDrc && m_optCb1)
    {
        m_optCb1->SetValue(aPresetIdx != 0);
    }
    for (auto* card : m_groupCards)
        card->RefreshCard();
    syncUiState();
}

void LIXTEEN_CHECK_LAUNCHER_DIALOG::setAllChecked(bool aChecked)
{
    m_activePreset = aChecked ? 2 : -1;
    for (auto& g : m_groups)
    {
        for (auto& it : g.items)
            it.checked = aChecked;
    }
    for (auto* card : m_groupCards)
        card->RefreshCard();
    syncUiState();
}

int LIXTEEN_CHECK_LAUNCHER_DIALOG::SelectedItemCount() const
{
    int cnt = 0;
    for (const auto& g : m_groups)
        for (const auto& it : g.items)
            if (it.checked) ++cnt;
    return cnt;
}

void LIXTEEN_CHECK_LAUNCHER_DIALOG::syncUiState()
{
    int total = 0, selected = 0;
    for (const auto& g : m_groups)
    {
        for (const auto& it : g.items)
        {
            ++total;
            if (it.checked) ++selected;
        }
    }

    for (int i = 0; i < 3; ++i)
    {
        if (m_presetBtns[i])
        {
            m_presetBtns[i]->SetActive(m_activePreset == i);
            m_presetBtns[i]->ApplyTheme(m_dark);
        }
    }

    if (m_countBadge)
    {
        m_countBadge->SetBadge(
            wxString::Format(wxString::FromUTF8("已选 %d / %d 项"), selected, total),
            selected > 0 ? MacBadgeTone::Accent : MacBadgeTone::Warning,
            false);
        m_countBadge->ApplyTheme(m_dark);
    }

    if (m_runBtn)
        m_runBtn->Enable(selected > 0);
}

SelectiveDrcRunRequest LIXTEEN_CHECK_LAUNCHER_DIALOG::BuildDrcRequest() const
{
    SelectiveDrcRunRequest req;
    req.run_impedance           = false;
    req.refill_zones            = m_optCb1 ? m_optCb1->GetValue() : true;
    req.report_all_track_errors = m_optCb2 ? m_optCb2->GetValue() : false;
    req.test_footprints         = false;

    std::unordered_set<std::string> seen;
    for (const auto& g : m_groups)
    {
        for (const auto& it : g.items)
        {
            if (!it.checked)
                continue;
            if (it.is_impedance)
                req.run_impedance = true;
            for (const std::string& p : it.providers)
            {
                if (seen.insert(p).second)
                    req.enabled_providers.push_back(p);
                if (p == "library_parity" || p == "footprint checks")
                    req.test_footprints = true;
            }
        }
    }
    return req;
}

SelectiveErcRunRequest LIXTEEN_CHECK_LAUNCHER_DIALOG::BuildErcRequest() const
{
    SelectiveErcRunRequest req;
    req.current_sheet_only = m_optCb1 ? m_optCb1->GetValue() : false;
    std::unordered_set<std::string> seen;
    for (const auto& g : m_groups)
    {
        for (const auto& it : g.items)
        {
            if (!it.checked)
                continue;
            for (const std::string& grp : it.providers)
            {
                if (seen.insert(grp).second)
                    req.enabled_groups.push_back(grp);
            }
        }
    }
    return req;
}

}  // namespace lixteen::wb
