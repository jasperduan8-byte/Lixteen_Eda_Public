#include "kicad_wb/lixteen_left_dock_host.h"
#include "kicad_wb/lixteen_mac_widgets.h"

#include <wx/control.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace lixteen::wb
{

class LIXTEEN_LEFT_DOCK_HOST::BottomTabStrip : public wxPanel
{
public:
    explicit BottomTabStrip(LIXTEEN_LEFT_DOCK_HOST* aOwner) :
            wxPanel(aOwner, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                    wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE),
            m_owner(aOwner),
            m_mode(LixteenGetActiveThemeMode())
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        const int stripH = FromDIP(LixteenScaleUiDip(38));
        SetMinSize(wxSize(FromDIP(180), stripH));
        SetMaxSize(wxSize(-1, stripH));
        SetCursor(wxCursor(wxCURSOR_HAND));

        m_labels[0] = wxString::FromUTF8("工程");
        m_labels[1] = wxString::FromUTF8("检查");
        m_labels[2] = wxString::FromUTF8("查找");

        Bind(wxEVT_PAINT, &BottomTabStrip::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_MOTION, &BottomTabStrip::onMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&)
        {
            if (m_hoverIdx != -1)
            {
                m_hoverIdx = -1;
                Refresh(false);
            }
        });
        Bind(wxEVT_LEFT_DOWN, &BottomTabStrip::onLeftDown, this);
        Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt)
        {
            aEvt.Skip();
            RefreshMetrics();
            if (wxWindow* p = GetParent())
            {
                p->Layout();
            }
            Refresh(false);
        });
    }

    void RefreshMetrics()
    {
        const int stripH = FromDIP(LixteenScaleUiDip(38));
        SetMinSize(wxSize(FromDIP(176), stripH));
        SetMaxSize(wxSize(-1, stripH));
        InvalidateBestSize();
    }

    void SetBuiltInVisible(bool aProj, bool aInsp, bool aSearch)
    {
        if (m_builtInVisible[0] != aProj || m_builtInVisible[1] != aInsp || m_builtInVisible[2] != aSearch)
        {
            m_builtInVisible[0] = aProj;
            m_builtInVisible[1] = aInsp;
            m_builtInVisible[2] = aSearch;
            rebuildVisibleSlots();
            Refresh(false);
        }
    }

    void SetActiveLogicalIndex(int aLogicalIdx)
    {
        int visPos = 0;
        for (size_t i = 0; i < m_visibleSlots.size(); ++i)
        {
            if (m_visibleSlots[i] == aLogicalIdx)
            {
                visPos = static_cast<int>(i);
                break;
            }
        }
        if (m_activeIdx != visPos)
        {
            m_activeIdx = visPos;
            Refresh(false);
        }
    }

    void SetExtraTabLabels(const std::vector<wxString>& aShortLabels,
                           const std::vector<wxString>& aTooltips)
    {
        if (m_extraLabels == aShortLabels && m_extraTooltips == aTooltips)
        {
            return;
        }
        m_extraLabels   = aShortLabels;
        m_extraTooltips = aTooltips;
        rebuildVisibleSlots();
        const int total = static_cast<int>(m_visibleSlots.size());
        if (m_activeIdx >= total)
        {
            m_activeIdx = 0;
        }
        Refresh(false);
    }

    void SetCheckBadge(std::size_t aErrors, std::size_t aWarnings)
    {
        if (m_checkErrors != aErrors || m_checkWarnings != aWarnings)
        {
            m_checkErrors   = aErrors;
            m_checkWarnings = aWarnings;
            Refresh(false);
        }
    }

    void SetCheckLabel(const wxString& aLabel)
    {
        const wxString next = aLabel.IsEmpty() ? wxString::FromUTF8("检查") : aLabel;
        if (m_labels[1] != next)
        {
            m_labels[1] = next;
            Refresh(false);
        }
    }

    void ApplyMode(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        RefreshMetrics();
        Refresh(false);
    }

private:
    void rebuildVisibleSlots()
    {
        m_visibleSlots.clear();
        for (int i = 0; i < 3; ++i)
        {
            if (m_builtInVisible[i])
                m_visibleSlots.push_back(i);
        }
        for (int i = 0; i < static_cast<int>(m_extraLabels.size()); ++i)
        {
            m_visibleSlots.push_back(3 + i);
        }
        if (m_visibleSlots.empty())
        {
            m_visibleSlots.push_back(0);
        }
    }

    int hitTest(const wxPoint& aPos) const
    {
        const wxSize sz = GetClientSize();
        if (sz.x <= 6 || sz.y <= 4 || !GetClientRect().Contains(aPos) || m_visibleSlots.empty())
        {
            return -1;
        }
        const int    total = static_cast<int>(m_visibleSlots.size());
        const int    padX  = FromDIP(6);
        const double w     = static_cast<double>(std::max(1, sz.x - padX * 2)) / static_cast<double>(total);
        const int    idx   = static_cast<int>((aPos.x - padX) / w);
        return std::clamp(idx, 0, total - 1);
    }

    void onMotion(wxMouseEvent& aEvt)
    {
        const int hit = hitTest(aEvt.GetPosition());
        if (hit != m_hoverIdx)
        {
            m_hoverIdx = hit;
            if (hit >= 0 && hit < static_cast<int>(m_visibleSlots.size()))
            {
                const int logical = m_visibleSlots[static_cast<size_t>(hit)];
                if (logical == 0)
                    SetToolTip(wxString::FromUTF8("工程目录与图纸导航"));
                else if (logical == 1)
                    SetToolTip(wxString::FromUTF8("规则检查 (原理图 ERC / PCB DRC 与 AI 审查)"));
                else if (logical == 2)
                    SetToolTip(wxString::FromUTF8("全局网络与器件引脚查找 (Ctrl+Shift+F)"));
                else if (logical >= 3 && (logical - 3) < static_cast<int>(m_extraTooltips.size()))
                    SetToolTip(m_extraTooltips[static_cast<size_t>(logical - 3)]);
            }
            Refresh(false);
        }
    }

    void onLeftDown(wxMouseEvent& aEvt)
    {
        const int hit = hitTest(aEvt.GetPosition());
        if (!m_owner || hit < 0 || hit >= static_cast<int>(m_visibleSlots.size()))
        {
            return;
        }
        const int logical = m_visibleSlots[static_cast<size_t>(hit)];
        if (logical <= 2)
        {
            m_owner->SetActiveTab(static_cast<LeftDockTab>(logical), true);
        }
        else
        {
            m_owner->SetActiveExtraTabByIndex(logical - 3, true);
        }
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const MacThemePalette pal = GetMacPalette(m_mode);
        const wxSize          sz  = GetClientSize();
        if (sz.x <= 4 || sz.y <= 4)
        {
            return;
        }

        dc.SetBackground(wxBrush(pal.chromeBg));
        dc.Clear();

        const int desiredH = FromDIP(LixteenScaleUiDip(38));
        if (GetMinSize().y != desiredH)
        {
            SetMinSize(wxSize(FromDIP(176), desiredH));
            SetMaxSize(wxSize(-1, desiredH));
            InvalidateBestSize();
            if (wxWindow* p = GetParent())
            {
                p->CallAfter([p]()
                {
                    if (p)
                    {
                        p->Layout();
                    }
                });
            }
        }

        std::vector<std::tuple<wxString, wxFont, wxColour, int, int>> textRuns;
        {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(dc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        // Top hairline divider separating content pane from the bottom Sequoia segmented switcher bar
        gc->SetPen(wxPen(pal.hairline, 1.0));
        gc->StrokeLine(0.0, 0.5, static_cast<double>(sz.x), 0.5);

        const double outerX = static_cast<double>(FromDIP(7));
        const double outerY = static_cast<double>(FromDIP(4));
        const double outerW = std::max(40.0, static_cast<double>(sz.x) - outerX * 2.0);
        const double outerH = std::max(22.0, static_cast<double>(sz.y) - static_cast<double>(FromDIP(10)));
        const double trackR = std::min(8.0, outerH * 0.35);

        // Recessed macOS Sequoia segmented track
        gc->SetBrush(wxBrush(pal.pillSlotBg));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRoundedRectangle(outerX, outerY, outerW, outerH, trackR);

        if (m_visibleSlots.empty())
        {
            const_cast<BottomTabStrip*>(this)->rebuildVisibleSlots();
        }
        const int    totalTabs = static_cast<int>(m_visibleSlots.size());
        const double inset     = static_cast<double>(FromDIP(2));
        const double tabH      = std::max(16.0, outerH - inset * 2.0);
        const double tabW      = std::max(20.0, (outerW - inset * 2.0) / static_cast<double>(std::max(1, totalTabs)));
        const double rad       = std::max(4.5, trackR - 1.5);

        // Subtle dividers between inactive adjacent segments
        gc->SetPen(wxPen(pal.hairline, 1.0));
        for (int i = 1; i < totalTabs; ++i)
        {
            if (i == m_activeIdx || (i - 1) == m_activeIdx || i == m_hoverIdx || (i - 1) == m_hoverIdx)
            {
                continue;
            }
            const double dx = outerX + inset + i * tabW;
            gc->StrokeLine(dx, outerY + FromDIP(6), dx, outerY + outerH - FromDIP(6));
        }

        static constexpr std::array<MacIconId, 3> kIcons = {
            MacIconId::SidebarLeft,
            MacIconId::RuleCheck,
            MacIconId::SearchSpotlight,
        };

        for (int i = 0; i < totalTabs; ++i)
        {
            const int    logical = m_visibleSlots[static_cast<size_t>(i)];
            const double tx      = outerX + inset + i * tabW;
            const double ty      = outerY + inset;
            const bool   active  = (i == m_activeIdx);
            const bool   hover   = (i == m_hoverIdx);

            if (active)
            {
                if (!pal.dark)
                {
                    gc->SetBrush(wxBrush(wxColour(0, 0, 0, 20)));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRoundedRectangle(tx, ty + 1.0, tabW, tabH, rad);
                }
                gc->SetBrush(wxBrush(pal.pillActiveBg));
                gc->SetPen(wxPen(pal.dark ? wxColour(255, 255, 255, 24) : wxColour(0, 0, 0, 14), 1.0));
                gc->DrawRoundedRectangle(tx, ty, tabW, tabH, rad);
            }
            else if (hover)
            {
                gc->SetBrush(wxBrush(pal.btnHoverBg));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(tx + 0.5, ty + 0.5, std::max(2.0, tabW - 1.0),
                                         std::max(2.0, tabH - 1.0), rad);
            }

            wxFont font = LixteenMakeUiFont(active ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL,
                                            totalTabs > 3 ? -1.0 : -0.5);

            wxColour fg = active ? pal.accent : (hover ? pal.textPrimary : pal.textToolbarIdle);
            if (active && m_mode == LIXTEEN_THEME_MODE::DARK)
            {
                fg = pal.accentBlueSoftFg;
            }

            const wxString rawLabel = (logical < 3)
                                          ? m_labels[static_cast<size_t>(logical)]
                                          : m_extraLabels[static_cast<size_t>(logical - 3)];
            const bool   showIcon = (logical < 3) && (tabW >= static_cast<double>(FromDIP(LixteenScaleUiDip(68))));
            const double iconSz   = static_cast<double>(FromDIP(LixteenScaleUiDip(13)));
            const double iconGap  = showIcon ? static_cast<double>(FromDIP(4)) : 0.0;

            wxString badgeTxt;
            wxColour badgeBg;
            wxColour badgeFg;
            if (logical == 1 && (m_checkErrors > 0 || m_checkWarnings > 0))
            {
                const std::size_t n = (m_checkErrors > 0) ? m_checkErrors : m_checkWarnings;
                badgeTxt = wxString::FromUTF8(n > 99 ? "99+" : std::to_string(n));
                badgeBg  = (m_checkErrors > 0) ? pal.accentRedSoftBg : pal.accentAmberSoftBg;
                badgeFg  = (m_checkErrors > 0) ? pal.accentRedSoftFg : pal.accentAmberSoftFg;
            }

            double badgeW = 0.0;
            double badgeH = static_cast<double>(FromDIP(LixteenScaleUiDip(16)));
            wxFont badgeFont = LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -2.0);
            int bwI = 0, bhI = 0;
            if (!badgeTxt.IsEmpty())
            {
                dc.SetFont(badgeFont);
                dc.GetTextExtent(badgeTxt, &bwI, &bhI);
                badgeW = std::max(static_cast<double>(FromDIP(16)), bwI + static_cast<double>(FromDIP(7)));
            }
            const double badgeGap = (!badgeTxt.IsEmpty()) ? static_cast<double>(FromDIP(4)) : 0.0;

            dc.SetFont(font);
            const int maxLabelW = std::max(
                FromDIP(16),
                static_cast<int>(tabW - FromDIP(8) - (showIcon ? (iconSz + iconGap) : 0.0) -
                                 (!badgeTxt.IsEmpty() ? (badgeGap + badgeW) : 0.0)));
            const wxString label = wxControl::Ellipsize(rawLabel, dc, wxELLIPSIZE_END, maxLabelW);
            int twI = 0, thI = 0;
            dc.GetTextExtent(label, &twI, &thI);
            const double tw = static_cast<double>(twI);
            const double th = static_cast<double>(thI);

            const double contentW = (showIcon ? iconSz + iconGap : 0.0) + tw + badgeGap + badgeW;
            double       curX     = tx + std::max(static_cast<double>(FromDIP(4)), (tabW - contentW) * 0.5);

            if (showIcon && (curX + iconSz + iconGap + tw <= tx + tabW - FromDIP(3)))
            {
                DrawMacVectorIcon(*gc, kIcons[static_cast<size_t>(logical)],
                                  curX, ty + (tabH - iconSz) * 0.5, iconSz, fg,
                                  active ? 1.65 : 1.35);
                curX += iconSz + iconGap;
            }

            textRuns.emplace_back(label, font, fg,
                                  static_cast<int>(std::lround(curX)),
                                  static_cast<int>(std::lround(ty + (tabH - th) * 0.5)));
            curX += tw + badgeGap;

            if (!badgeTxt.IsEmpty() && (curX + badgeW <= tx + tabW - FromDIP(2)))
            {
                const double by = ty + (tabH - badgeH) * 0.5;
                gc->SetBrush(wxBrush(badgeBg));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(curX, by, badgeW, badgeH, badgeH * 0.5);
                textRuns.emplace_back(badgeTxt, badgeFont, badgeFg,
                                      static_cast<int>(std::lround(curX + (badgeW - bwI) * 0.5)),
                                      static_cast<int>(std::lround(by + (badgeH - bhI) * 0.5)));
            }
        }
        }
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        for (const auto& [txt, fn, col, x, y] : textRuns)
        {
            dc.SetFont(fn);
            dc.SetTextForeground(col);
            dc.DrawText(txt, x, y);
        }
    }

    LIXTEEN_LEFT_DOCK_HOST*  m_owner         = nullptr;
    LIXTEEN_THEME_MODE       m_mode          = LIXTEEN_THEME_MODE::DARK;
    int                      m_activeIdx     = 0;
    int                      m_hoverIdx      = -1;
    std::size_t              m_checkErrors   = 0;
    std::size_t              m_checkWarnings = 0;
    std::array<wxString, 3>  m_labels;
    bool                     m_builtInVisible[3] = {true, true, true};
    std::vector<int>         m_visibleSlots      = {0, 1, 2};
    std::vector<wxString>    m_extraLabels;
    std::vector<wxString>    m_extraTooltips;
};

LIXTEEN_LEFT_DOCK_HOST::LIXTEEN_LEFT_DOCK_HOST(wxWindow* aParent) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
{
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    auto* root = new wxBoxSizer(wxVERTICAL);

    m_contentHost = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                wxNO_BORDER | wxCLIP_CHILDREN);
    m_contentHost->Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    m_contentHost->SetSizer(new wxBoxSizer(wxVERTICAL));
    root->Add(m_contentHost, 1, wxEXPAND);

    m_tabStrip = new BottomTabStrip(this);
    root->Add(m_tabStrip, 0, wxEXPAND);

    SetSizer(root);
    ApplyTheme(GetMacPalette(LixteenGetActiveThemeMode()).dark);
}

void LIXTEEN_LEFT_DOCK_HOST::SetPages(
    wxWindow* aProjectsPage, wxWindow* aInspectorPage, wxWindow* aSearchPage)
{
    m_projectsPage  = aProjectsPage;
    m_inspectorPage = aInspectorPage;
    m_searchPage    = aSearchPage;

    wxSizer* sz = m_contentHost ? m_contentHost->GetSizer() : nullptr;
    if (!sz)
    {
        return;
    }

    sz->Clear(false);
    auto attachPage = [&](wxWindow* aPage)
    {
        if (!aPage)
        {
            return;
        }
        if (aPage->GetParent() != m_contentHost)
        {
            aPage->Reparent(m_contentHost);
        }
        sz->Add(aPage, 1, wxEXPAND);
    };

    attachPage(m_projectsPage);
    attachPage(m_inspectorPage);
    attachPage(m_searchPage);

    SetActiveTab(m_activeTab, false);
}

bool LIXTEEN_LEFT_DOCK_HOST::IsExtraTabVisibleInScope(const std::string& aKey) const
{
    if (aKey.rfind("pcb:", 0) == 0)
    {
        return m_allowPcbExtras;
    }
    if (aKey.rfind("sch:", 0) == 0)
    {
        return m_allowSchExtras;
    }
    return true;
}

std::vector<int> LIXTEEN_LEFT_DOCK_HOST::visibleExtraIndices() const
{
    std::vector<int> out;
    out.reserve(m_extraTabs.size());
    for (int i = 0; i < static_cast<int>(m_extraTabs.size()); ++i)
    {
        if (IsExtraTabVisibleInScope(m_extraTabs[static_cast<size_t>(i)].key))
        {
            out.push_back(i);
        }
    }
    return out;
}

void LIXTEEN_LEFT_DOCK_HOST::SetVisibleDocumentScopes(bool aAllowSchExtras, bool aAllowPcbExtras)
{
    const bool prevAllowSch = m_allowSchExtras;
    const bool prevAllowPcb = m_allowPcbExtras;
    if (prevAllowSch == aAllowSchExtras && prevAllowPcb == aAllowPcbExtras)
    {
        return;
    }

    const std::string prevKey = ActiveExtraTabKey();
    // Policy A: snapshot whether user was actively viewing a PCB/SCH extra tab when leaving that scope
    if (prevAllowPcb && !aAllowPcbExtras)
    {
        if (prevKey.rfind("pcb:", 0) == 0)
        {
            m_savedPcbWasExtra = true;
            m_savedPcbExtraKey = prevKey;
        }
        else
        {
            m_savedPcbWasExtra = false;
            m_savedPcbExtraKey.clear();
        }
    }
    if (prevAllowSch && !aAllowSchExtras)
    {
        if (prevKey.rfind("sch:", 0) == 0)
        {
            m_savedSchWasExtra = true;
            m_savedSchExtraKey = prevKey;
        }
        else
        {
            m_savedSchWasExtra = false;
            m_savedSchExtraKey.clear();
        }
    }

    m_allowSchExtras = aAllowSchExtras;
    m_allowPcbExtras = aAllowPcbExtras;

    bool activeChanged = false;
    // Hide any currently active extra tab that no longer belongs to the new document scope
    if (m_activeExtraIdx >= 0 && m_activeExtraIdx < static_cast<int>(m_extraTabs.size()) &&
        !IsExtraTabVisibleInScope(m_extraTabs[static_cast<size_t>(m_activeExtraIdx)].key))
    {
        m_activeExtraIdx = -1;
        m_activeTab      = LeftDockTab::Projects;
        activeChanged    = true;
    }

    // Policy A: automatically restore the user's last PCB/SCH extra tab upon returning to that scope
    if (!prevAllowPcb && aAllowPcbExtras && m_savedPcbWasExtra && !m_savedPcbExtraKey.empty() &&
        m_activeExtraIdx < 0 && m_activeTab == LeftDockTab::Projects)
    {
        for (int i = 0; i < static_cast<int>(m_extraTabs.size()); ++i)
        {
            if (m_extraTabs[static_cast<size_t>(i)].key == m_savedPcbExtraKey &&
                IsExtraTabVisibleInScope(m_savedPcbExtraKey))
            {
                m_activeExtraIdx = i;
                activeChanged    = true;
                break;
            }
        }
    }
    else if (!prevAllowSch && aAllowSchExtras && m_savedSchWasExtra && !m_savedSchExtraKey.empty() &&
             m_activeExtraIdx < 0 && m_activeTab == LeftDockTab::Projects)
    {
        for (int i = 0; i < static_cast<int>(m_extraTabs.size()); ++i)
        {
            if (m_extraTabs[static_cast<size_t>(i)].key == m_savedSchExtraKey &&
                IsExtraTabVisibleInScope(m_savedSchExtraKey))
            {
                m_activeExtraIdx = i;
                activeChanged    = true;
                break;
            }
        }
    }

    syncStripExtraTabs();
    syncVisiblePages();
    if (activeChanged && m_onExtraTabChanged)
    {
        m_onExtraTabChanged(ActiveExtraTabKey());
    }
}

void LIXTEEN_LEFT_DOCK_HOST::syncVisiblePages()
{
    const auto visExtras = visibleExtraIndices();
    int        visPos    = -1;
    if (m_activeExtraIdx >= 0 && m_activeExtraIdx < static_cast<int>(m_extraTabs.size()))
    {
        for (int v = 0; v < static_cast<int>(visExtras.size()); ++v)
        {
            if (visExtras[static_cast<size_t>(v)] == m_activeExtraIdx)
            {
                visPos = v;
                break;
            }
        }
    }
    const bool builtInActive = (visPos < 0);

    std::vector<std::pair<wxWindow*, bool>> targets;
    targets.reserve(3 + m_extraTabs.size());
    targets.emplace_back(m_projectsPage, builtInActive && m_activeTab == LeftDockTab::Projects);
    targets.emplace_back(m_inspectorPage, builtInActive && m_activeTab == LeftDockTab::Inspector);
    targets.emplace_back(m_searchPage, builtInActive && m_activeTab == LeftDockTab::Search);
    for (int i = 0; i < static_cast<int>(m_extraTabs.size()); ++i)
    {
        if (wxWindow* w = m_extraTabs[static_cast<size_t>(i)].window)
        {
            const bool showThis = (!builtInActive && i == m_activeExtraIdx &&
                                   IsExtraTabVisibleInScope(m_extraTabs[static_cast<size_t>(i)].key));
            targets.emplace_back(w, showThis);
        }
    }

    bool      pageVisibilityChanged = false;
    wxWindow* newlyShownPage        = nullptr;
    for (const auto& [w, wantShow] : targets)
    {
        if (w && w->IsShown() != wantShow)
        {
            pageVisibilityChanged = true;
            if (wantShow)
                newlyShownPage = w;
        }
    }

    if (m_tabStrip)
    {
        m_tabStrip->SetBuiltInVisible(m_builtInVisible[0], m_builtInVisible[1], m_builtInVisible[2]);
        m_tabStrip->SetActiveLogicalIndex(builtInActive ? static_cast<int>(m_activeTab) : (3 + visPos));
    }

    // Never blast WM_ERASEBKGND / RedrawWindow(RDW_ERASE) onto an already-visible page (especially
    // PROJECT_TREE_PANE / SysTreeView32) when only document scope or bottom tab pills updated!
    if (!pageVisibilityChanged)
    {
        if (m_tabStrip)
            m_tabStrip->Refresh(false);
        return;
    }

    // Show & size the incoming page BEFORE hiding outgoing pages inside WM_SETREDRAW(FALSE..TRUE)
    // and synchronously flush RDW_UPDATENOW so DWM NEVER composites an exposed gray m_contentHost
    // frame when switching between PCB (图层) and Schematic (工程)!
#ifdef __WXMSW__
    const HWND hostHwnd = m_contentHost ? reinterpret_cast<HWND>(m_contentHost->GetHandle()) : nullptr;
    const bool lockHost = (hostHwnd != nullptr && ::IsWindowVisible(hostHwnd) != FALSE);
    if (lockHost)
        ::SendMessageW(hostHwnd, WM_SETREDRAW, FALSE, 0);
#endif

    if (newlyShownPage)
    {
        if (m_contentHost)
            newlyShownPage->SetSize(m_contentHost->GetClientRect());
        newlyShownPage->Show(true);
        newlyShownPage->Layout();
    }
    for (const auto& [w, wantShow] : targets)
    {
        if (w && !wantShow && w->IsShown())
            w->Show(false);
    }

    if (m_contentHost)
        m_contentHost->Layout();
    Layout();

#ifdef __WXMSW__
    if (lockHost)
    {
        ::SendMessageW(hostHwnd, WM_SETREDRAW, TRUE, 0);
        ::RedrawWindow(hostHwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    }
    if (m_tabStrip)
    {
        m_tabStrip->Refresh(false);
        m_tabStrip->Update();
    }
#else
    if (newlyShownPage)
        newlyShownPage->Refresh(false);
    if (m_tabStrip)
        m_tabStrip->Refresh(false);
#endif
}

void LIXTEEN_LEFT_DOCK_HOST::syncStripExtraTabs()
{
    if (!m_tabStrip)
    {
        return;
    }
    const auto            visExtras = visibleExtraIndices();
    std::vector<wxString> labels;
    std::vector<wxString> tips;
    labels.reserve(visExtras.size());
    tips.reserve(visExtras.size());
    for (int idx : visExtras)
    {
        const auto& e = m_extraTabs[static_cast<size_t>(idx)];
        labels.push_back(e.shortLabel);
        tips.push_back(e.captionTitle + wxString::FromUTF8("（已并入左侧单栏，按住顶部标题栏可拖回右侧或浮动）"));
    }
    m_tabStrip->SetExtraTabLabels(labels, tips);
}

void LIXTEEN_LEFT_DOCK_HOST::SetBuiltInTabVisible(LeftDockTab aTab, bool aVisible)
{
    const int idx = static_cast<int>(aTab);
    if (idx < 0 || idx > 2)
        return;
    m_builtInVisible[idx] = aVisible;
    if (!aVisible && m_activeExtraIdx < 0 && m_activeTab == aTab)
    {
        bool switched = false;
        for (int cand : {0, 1, 2})
        {
            if (m_builtInVisible[cand])
            {
                m_activeTab = static_cast<LeftDockTab>(cand);
                switched    = true;
                break;
            }
        }
        if (!switched)
        {
            const auto visExtras = visibleExtraIndices();
            if (!visExtras.empty())
            {
                m_activeExtraIdx = visExtras.front();
            }
            else
            {
                m_builtInVisible[0] = true;
                m_activeTab         = LeftDockTab::Projects;
            }
        }
    }
    syncStripExtraTabs();
    syncVisiblePages();
}

bool LIXTEEN_LEFT_DOCK_HOST::IsBuiltInTabVisible(LeftDockTab aTab) const
{
    const int idx = static_cast<int>(aTab);
    return (idx >= 0 && idx <= 2) ? m_builtInVisible[idx] : false;
}

int LIXTEEN_LEFT_DOCK_HOST::VisibleTabCount() const
{
    int cnt = 0;
    for (int i = 0; i < 3; ++i)
        if (m_builtInVisible[i]) ++cnt;
    cnt += static_cast<int>(visibleExtraIndices().size());
    return cnt;
}

bool LIXTEEN_LEFT_DOCK_HOST::CloseActiveBuiltInTab()
{
    if (m_activeExtraIdx >= 0)
        return false;
    if (VisibleTabCount() <= 1)
        return false;
    SetBuiltInTabVisible(m_activeTab, false);
    if (m_onTabChanged)
        m_onTabChanged(m_activeTab);
    if (m_onExtraTabChanged)
        m_onExtraTabChanged(ActiveExtraTabKey());
    return true;
}

void LIXTEEN_LEFT_DOCK_HOST::SetActiveTab(LeftDockTab aTab, bool aNotify)
{
    const int tabIdx = static_cast<int>(aTab);
    if (tabIdx >= 0 && tabIdx <= 2)
    {
        m_builtInVisible[tabIdx] = true;
    }
    const int  prevExtraIdx = m_activeExtraIdx;
    const bool changed      = (m_activeTab != aTab) || (m_activeExtraIdx >= 0);
    m_activeTab             = aTab;
    m_activeExtraIdx        = -1;

    syncVisiblePages();

    if (changed && aNotify && m_onTabChanged)
    {
        m_onTabChanged(aTab);
    }
    if (prevExtraIdx >= 0 && aNotify && m_onExtraTabChanged)
    {
        m_onExtraTabChanged(std::string());
    }
}

bool LIXTEEN_LEFT_DOCK_HOST::AttachExtraPanelTab(const std::string& aKey,
                                                 const wxString& aShortLabel,
                                                 const wxString& aCaptionTitle,
                                                 wxWindow* aWindow,
                                                 bool aActivate)
{
    if (aKey.empty() || !aWindow || !m_contentHost || !m_contentHost->GetSizer())
    {
        return false;
    }
    for (int i = 0; i < static_cast<int>(m_extraTabs.size()); ++i)
    {
        if (m_extraTabs[static_cast<size_t>(i)].key == aKey)
        {
            m_extraTabs[static_cast<size_t>(i)].shortLabel   = aShortLabel;
            m_extraTabs[static_cast<size_t>(i)].captionTitle = aCaptionTitle;
            m_extraTabs[static_cast<size_t>(i)].window       = aWindow;
            if (aWindow->GetParent() != m_contentHost)
            {
                aWindow->Reparent(m_contentHost);
            }
            if (!m_contentHost->GetSizer()->GetItem(aWindow))
            {
                m_contentHost->GetSizer()->Add(aWindow, 1, wxEXPAND);
            }
            syncStripExtraTabs();
            if (aActivate && IsExtraTabVisibleInScope(aKey))
            {
                m_activeExtraIdx = i;
                syncVisiblePages();
                if (m_onExtraTabChanged)
                {
                    m_onExtraTabChanged(aKey);
                }
            }
            else
            {
                if (aActivate && aKey.rfind("pcb:", 0) == 0)
                {
                    m_savedPcbWasExtra = true;
                    m_savedPcbExtraKey = aKey;
                }
                else if (aActivate && aKey.rfind("sch:", 0) == 0)
                {
                    m_savedSchWasExtra = true;
                    m_savedSchExtraKey = aKey;
                }
                syncVisiblePages();
            }
            return true;
        }
    }

    if (aWindow->GetParent() != m_contentHost)
    {
        aWindow->Reparent(m_contentHost);
    }
    m_contentHost->GetSizer()->Add(aWindow, 1, wxEXPAND);
    m_extraTabs.push_back({aKey, aShortLabel, aCaptionTitle, aWindow});
    syncStripExtraTabs();
    if (aActivate && IsExtraTabVisibleInScope(aKey))
    {
        m_activeExtraIdx = static_cast<int>(m_extraTabs.size()) - 1;
        syncVisiblePages();
        if (m_onExtraTabChanged)
        {
            m_onExtraTabChanged(aKey);
        }
    }
    else
    {
        if (aActivate && aKey.rfind("pcb:", 0) == 0)
        {
            m_savedPcbWasExtra = true;
            m_savedPcbExtraKey = aKey;
        }
        else if (aActivate && aKey.rfind("sch:", 0) == 0)
        {
            m_savedSchWasExtra = true;
            m_savedSchExtraKey = aKey;
        }
        syncVisiblePages();
    }
    return true;
}

wxWindow* LIXTEEN_LEFT_DOCK_HOST::DetachExtraPanelTab(const std::string& aKey)
{
    for (int i = 0; i < static_cast<int>(m_extraTabs.size()); ++i)
    {
        if (m_extraTabs[static_cast<size_t>(i)].key == aKey)
        {
            wxWindow* w = m_extraTabs[static_cast<size_t>(i)].window;
            if (w && m_contentHost && m_contentHost->GetSizer())
            {
                m_contentHost->GetSizer()->Detach(w);
            }
            m_extraTabs.erase(m_extraTabs.begin() + i);
            if (m_activeExtraIdx == i)
            {
                m_activeExtraIdx = -1;
            }
            else if (m_activeExtraIdx > i)
            {
                --m_activeExtraIdx;
            }
            syncStripExtraTabs();
            syncVisiblePages();
            if (m_onExtraTabChanged)
            {
                m_onExtraTabChanged(ActiveExtraTabKey());
            }
            return w;
        }
    }
    return nullptr;
}

bool LIXTEEN_LEFT_DOCK_HOST::HasExtraPanelTab(const std::string& aKey) const
{
    for (const auto& e : m_extraTabs)
    {
        if (e.key == aKey)
        {
            return true;
        }
    }
    return false;
}

void LIXTEEN_LEFT_DOCK_HOST::SetActiveExtraTabByIndex(int aExtraIdx, bool aNotify)
{
    const auto visExtras = visibleExtraIndices();
    if (aExtraIdx < 0 || aExtraIdx >= static_cast<int>(visExtras.size()))
    {
        SetActiveTab(LeftDockTab::Projects, aNotify);
        return;
    }
    const int realIdx  = visExtras[static_cast<size_t>(aExtraIdx)];
    const bool changed = (m_activeExtraIdx != realIdx);
    m_activeExtraIdx   = realIdx;
    syncVisiblePages();
    if (changed && aNotify && m_onExtraTabChanged)
    {
        m_onExtraTabChanged(m_extraTabs[static_cast<size_t>(realIdx)].key);
    }
}

void LIXTEEN_LEFT_DOCK_HOST::SetActiveExtraTabByKey(const std::string& aKey, bool aNotify)
{
    if (!IsExtraTabVisibleInScope(aKey))
    {
        return;
    }
    for (int i = 0; i < static_cast<int>(m_extraTabs.size()); ++i)
    {
        if (m_extraTabs[static_cast<size_t>(i)].key == aKey)
        {
            const bool changed = (m_activeExtraIdx != i);
            m_activeExtraIdx   = i;
            syncVisiblePages();
            if (changed && aNotify && m_onExtraTabChanged)
            {
                m_onExtraTabChanged(aKey);
            }
            return;
        }
    }
}

std::string LIXTEEN_LEFT_DOCK_HOST::ActiveExtraTabKey() const
{
    if (m_activeExtraIdx >= 0 && m_activeExtraIdx < static_cast<int>(m_extraTabs.size()) &&
        IsExtraTabVisibleInScope(m_extraTabs[static_cast<size_t>(m_activeExtraIdx)].key))
    {
        return m_extraTabs[static_cast<size_t>(m_activeExtraIdx)].key;
    }
    return std::string();
}

wxString LIXTEEN_LEFT_DOCK_HOST::ActiveCaptionOverride() const
{
    if (m_activeExtraIdx >= 0 && m_activeExtraIdx < static_cast<int>(m_extraTabs.size()) &&
        IsExtraTabVisibleInScope(m_extraTabs[static_cast<size_t>(m_activeExtraIdx)].key))
    {
        return m_extraTabs[static_cast<size_t>(m_activeExtraIdx)].captionTitle;
    }
    return wxEmptyString;
}

void LIXTEEN_LEFT_DOCK_HOST::SetCheckBadge(std::size_t aErrors, std::size_t aWarnings)
{
    if (m_tabStrip)
    {
        m_tabStrip->SetCheckBadge(aErrors, aWarnings);
    }
}

void LIXTEEN_LEFT_DOCK_HOST::SetCheckTabLabel(const wxString& aLabel)
{
    if (m_tabStrip)
    {
        m_tabStrip->SetCheckLabel(aLabel);
    }
}

void LIXTEEN_LEFT_DOCK_HOST::ApplyTheme(bool aDark)
{
    (void)aDark;
    const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
    const MacThemePalette    pal  = GetMacPalette(mode);
    SetBackgroundColour(pal.chromeBg);
    if (m_contentHost)
    {
        m_contentHost->SetBackgroundColour(pal.chromeBg);
    }
    if (m_tabStrip)
    {
        m_tabStrip->ApplyMode(mode);
    }
    Layout();
    Refresh(false);
}

}  // namespace lixteen::wb
