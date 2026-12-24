#include "kicad_wb/lixteen_global_net_dialog.h"
#include <lixteen_ui_fonts.h>
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/str.h"

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/time.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <unordered_set>

namespace lixteen::wb
{

namespace
{

inline std::string Utf8Str(const wxString& aStr) { return lixteen::wb::SafeUtf8(aStr); }
inline std::string TrimAsciiStr(std::string_view aText) { return lixteen::util::TrimAscii(aText); }

wxString FitWxTextEndEllipsis(wxGraphicsContext& aGc, const wxString& aText, double aMaxWidth)
{
    if (aMaxWidth <= 4.0 || aText.IsEmpty())
    {
        return wxEmptyString;
    }
    double tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
    aGc.GetTextExtent(aText, &tw, &th, &td, &te);
    if (tw <= aMaxWidth)
    {
        return aText;
    }

    const wxString ell = wxString::FromUTF8("…");
    // Fast proportional single-shot estimate + at most 2 adjustments instead of 14x binary-search GDI+ calls!
    wxArrayDouble partials;
    aGc.GetPartialTextExtents(aText, partials);
    if (partials.size() == aText.length())
    {
        double ellW = 0.0, ellH = 0.0;
        aGc.GetTextExtent(ell, &ellW, &ellH, &td, &te);
        const double limit = std::max(0.0, aMaxWidth - ellW);
        auto it = std::upper_bound(partials.begin(), partials.end(), limit);
        const size_t n = static_cast<size_t>(it - partials.begin());
        return (n > 0) ? (aText.Left(n) + ell) : ell;
    }

    size_t est = std::clamp<size_t>(
        static_cast<size_t>((aMaxWidth / std::max(1.0, tw)) * static_cast<double>(aText.length())),
        1u, aText.length());
    while (est > 0)
    {
        const wxString sub = aText.Left(est) + ell;
        aGc.GetTextExtent(sub, &tw, &th, &td, &te);
        if (tw <= aMaxWidth)
            return sub;
        est = (est > 3) ? (est - 2) : (est - 1);
    }
    return ell;
}

void DrawNetKindBadge(wxGraphicsContext& aGc,
                      const wxFont&      aFont,
                      const wxString&    aText,
                      double             aX,
                      double             aY,
                      double             aHeight,
                      const wxColour&    aFill,
                      const wxColour&    aBorder,
                      const wxColour&    aTextFg,
                      double             aPadX,
                      double             aMaxPillW,
                      double*            aOutWidth)
{
    aGc.SetFont(aFont, aTextFg);
    wxString drawTxt = aText;
    double   tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
    aGc.GetTextExtent(drawTxt, &tw, &th, &td, &te);
    double w = tw + aPadX * 2.0;
    if (aMaxPillW > 0.0 && w > aMaxPillW)
    {
        drawTxt = FitWxTextEndEllipsis(aGc, drawTxt, std::max(8.0, aMaxPillW - aPadX * 2.0));
        aGc.GetTextExtent(drawTxt, &tw, &th, &td, &te);
        w = std::min(aMaxPillW, tw + aPadX * 2.0);
    }
    aGc.SetBrush(wxBrush(aFill));
    aGc.SetPen(aBorder.IsOk() ? wxPen(aBorder, 1.0) : *wxTRANSPARENT_PEN);
    aGc.DrawRoundedRectangle(aX, aY, w, aHeight, aHeight * 0.5);
    aGc.Clip(aX + 1.0, aY, std::max(1.0, w - 2.0), aHeight);
    aGc.DrawText(drawTxt, aX + aPadX, aY + (aHeight - th) * 0.5);
    aGc.ResetClip();
    if (aOutWidth)
    {
        *aOutWidth = w;
    }
}

std::string StripSchExt(std::string aName)
{
    constexpr std::string_view kExt = ".kicad_sch";
    if (aName.size() > kExt.size() &&
        aName.compare(aName.size() - kExt.size(), kExt.size(), kExt) == 0)
    {
        aName.resize(aName.size() - kExt.size());
    }
    return aName;
}

}  // namespace

class LIXTEEN_GLOBAL_NET_SEARCH_PANE::OccurrenceListBox : public wxVListBox
{
public:
    OccurrenceListBox(LIXTEEN_GLOBAL_NET_SEARCH_PANE* aOwner, wxWindow* aParent) :
            wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
            m_owner(aOwner)
    {
        ApplyMode(aOwner ? aOwner->m_themeMode : LIXTEEN_THEME_MODE::DARK);
        Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
            if (m_owner)
            {
                m_owner->updateSelectionButtons();
            }
        });
        Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) {
            const int sel = GetSelection();
            if (sel != m_lastActivateRow ||
                (wxGetLocalTimeMillis() - m_lastActivateMs) > 120)
            {
                TriggerRowJump(sel);
            }
        });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& aEvt) {
            const wxPoint    pos = aEvt.GetPosition();
            const int        hit = HitRowAt(pos);
            const wxLongLong now = wxGetLocalTimeMillis();
            const int dclickMs = std::clamp(wxSystemSettings::GetMetric(wxSYS_DCLICK_MSEC), 180, 900);
            const int dxMax    = std::max(4, wxSystemSettings::GetMetric(wxSYS_DCLICK_X));
            const int dyMax    = std::max(4, wxSystemSettings::GetMetric(wxSYS_DCLICK_Y));

            if (hit != wxNOT_FOUND && hit == m_lastClickRow &&
                (now - m_lastClickMs) <= dclickMs &&
                (hit != m_lastActivateRow || (now - m_lastActivateMs) > dclickMs) &&
                std::abs(pos.x - m_lastClickPos.x) <= dxMax &&
                std::abs(pos.y - m_lastClickPos.y) <= dyMax)
            {
                TriggerRowJump(hit);
                return;
            }
            m_lastClickRow = hit;
            m_lastClickMs  = now;
            m_lastClickPos = pos;
            aEvt.Skip();
        });
        Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& aEvt) {
            const wxPoint pos = aEvt.GetPosition();
            int           hit = HitRowAt(pos);
            if (hit == wxNOT_FOUND && m_owner)
            {
                const int cur = GetSelection();
                if (cur >= 0 && static_cast<size_t>(cur) < m_owner->m_filtered.size() &&
                    GetItemRect(static_cast<size_t>(cur)).Contains(pos))
                {
                    hit = cur;
                }
            }
            if (hit != wxNOT_FOUND)
            {
                if (hit != m_lastActivateRow ||
                    (wxGetLocalTimeMillis() - m_lastActivateMs) > 120)
                {
                    TriggerRowJump(hit);
                }
                return;
            }
            aEvt.Skip();
        });
        Bind(wxEVT_MOTION, [this](wxMouseEvent& aEvt) {
            const int hov = HitRowAt(aEvt.GetPosition());
            if (hov != m_hoverRow)
            {
                m_hoverRow = hov;
                SetCursor(wxCursor(hov != wxNOT_FOUND ? wxCURSOR_HAND : wxCURSOR_ARROW));
                Refresh(false);
            }
            aEvt.Skip();
        });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent& aEvt) {
            if (m_hoverRow != wxNOT_FOUND)
            {
                m_hoverRow = wxNOT_FOUND;
                SetCursor(wxCursor(wxCURSOR_ARROW));
                Refresh(false);
            }
            aEvt.Skip();
        });
        Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
            const int key = aEvt.GetKeyCode();
            if (key == WXK_RETURN || key == WXK_NUMPAD_ENTER)
            {
                if (m_owner)
                {
                    m_owner->activateRow(GetSelection());
                }
                return;
            }
            if (key == WXK_ESCAPE)
            {
                if (m_owner && m_owner->m_host)
                {
                    m_owner->m_host->SetGlobalNetPaneShown(false);
                }
                return;
            }
            aEvt.Skip();
        });
    }

    int HitRowAt(const wxPoint& aPos) const
    {
        const wxSize csz = GetClientSize();
        if (aPos.x < 0 || aPos.x >= csz.x || aPos.y < 0 || aPos.y >= csz.y)
        {
            return wxNOT_FOUND;
        }
        const int row = VirtualHitTest(aPos.y);
        if (row == wxNOT_FOUND || !m_owner ||
            static_cast<size_t>(row) >= m_owner->m_filtered.size())
        {
            return wxNOT_FOUND;
        }
        return row;
    }

    void TriggerRowJump(int aRow)
    {
        if (!m_owner || aRow < 0 || static_cast<size_t>(aRow) >= m_owner->m_filtered.size())
        {
            return;
        }
        SetSelection(aRow);
        m_lastActivateRow = aRow;
        m_lastActivateMs  = wxGetLocalTimeMillis();
        m_lastClickRow    = wxNOT_FOUND;
        m_owner->updateSelectionButtons();
        m_owner->activateRow(aRow);
    }

    void RefreshCount()
    {
        m_hoverRow     = wxNOT_FOUND;
        m_lastClickRow = wxNOT_FOUND;
        SetItemCount(m_owner ? m_owner->m_filtered.size() : 0);
        Refresh();
    }

    void ApplyMode(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        const MacThemePalette pal = GetMacPalette(aMode);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);
        Refresh();
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(58)); }

    void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override
    {
        const MacThemePalette pal     = GetMacPalette(m_mode);
        const bool            sel     = IsSelected(aN);
        const bool            hovered = (m_hoverRow == static_cast<int>(aN));
        aDc.SetBrush(wxBrush(pal.surfaceBg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRectangle(aRect);
        if (sel || hovered)
        {
            if (std::unique_ptr<wxGraphicsContext> gc{wxGraphicsContext::CreateFromUnknownDC(aDc)})
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(wxBrush(sel ? pal.accentSoftBg : pal.btnHoverBg));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(aRect.x + FromDIP(4), aRect.y + FromDIP(2),
                                         std::max(4, aRect.width - FromDIP(8)),
                                         std::max(4, aRect.height - FromDIP(4)),
                                         FromDIP(7));
            }
        }
        else
        {
            aDc.SetPen(wxPen(pal.hairline, 1));
            aDc.DrawLine(aRect.x + FromDIP(10), aRect.GetBottom(),
                         aRect.GetRight() - FromDIP(10), aRect.GetBottom());
        }
    }

    void OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const override
    {
        if (!m_owner || aN >= m_owner->m_filtered.size())
        {
            return;
        }
        const auto&           occ = m_owner->m_filtered[aN];
        const MacThemePalette pal = GetMacPalette(m_mode);
        const bool            sel = IsSelected(aN);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        if (sel)
        {
            gc->SetBrush(wxBrush(pal.accent));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(aRect.x + FromDIP(3), aRect.y + FromDIP(7),
                                     FromDIP(3), aRect.height - FromDIP(14), 1.5);
        }

        wxString kindLabel = wxString::FromUTF8("标号");
        wxColour kFill     = pal.accentBlueSoftBg;
        wxColour kFg       = pal.accentBlueSoftFg;
        if (occ.kind == "global_label")
        {
            kindLabel = wxString::FromUTF8("全局");
            kFill     = pal.accentVioletSoftBg;
            kFg       = pal.accentVioletSoftFg;
        }
        else if (occ.kind == "hier_label")
        {
            kindLabel = wxString::FromUTF8("层次");
            kFill     = pal.accentTealSoftBg;
            kFg       = pal.accentTealSoftFg;
        }
        else if (occ.kind == "sheet_pin")
        {
            kindLabel = wxString::FromUTF8("端口");
            kFill     = pal.accentAmberSoftBg;
            kFg       = pal.accentAmberSoftFg;
        }
        else if (occ.kind == "power_port")
        {
            kindLabel = wxString::FromUTF8("电源");
            kFill     = pal.accentRedSoftBg;
            kFg       = pal.accentRedSoftFg;
        }
        else if (occ.kind == "pin")
        {
            kindLabel = wxString::FromUTF8("引脚");
            kFill     = pal.accentGreenSoftBg;
            kFg       = pal.accentGreenSoftFg;
        }

        const wxFont badgeFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);

        double kindW = 0.0;
        DrawNetKindBadge(*gc, badgeFont, kindLabel,
                         aRect.x + FromDIP(10), aRect.y + FromDIP(6), FromDIP(18),
                         kFill, wxColour(), kFg, FromDIP(5), 0.0, &kindW);

        // Compact right page pill fitted for sidebar widths (260..350 DIP)
        std::string rawSheet = !occ.sheet_title.empty() ? occ.sheet_title : occ.file_name;
        if (rawSheet == "/" && !occ.file_name.empty())
        {
            rawSheet = occ.file_name;
        }
        rawSheet = StripSchExt(rawSheet);
        const std::string pageTxt = "P" + std::to_string(std::max(1, occ.page_num)) +
                                    (rawSheet.empty() ? std::string() : (" · " + rawSheet));
        const wxString    pageWx  = wxString::FromUTF8(pageTxt);
        const double      maxRightW =
            std::min<double>(FromDIP(128), std::max<double>(FromDIP(68), aRect.width * 0.42));

        gc->SetFont(badgeFont, pal.textSecondary);
        double ptw = 0.0, pth = 0.0, pd = 0.0, pe = 0.0;
        gc->GetTextExtent(pageWx, &ptw, &pth, &pd, &pe);
        const double rawPageBoxW = ptw + FromDIP(12);
        const double actualPageW = std::min(maxRightW, rawPageBoxW);
        const double pageX       = aRect.GetRight() - actualPageW - FromDIP(8);

        DrawNetKindBadge(*gc, badgeFont, pageWx,
                         pageX, aRect.y + FromDIP(6), FromDIP(18),
                         pal.btnCapsuleBg, pal.btnCapsuleBorder, pal.textSecondary,
                         FromDIP(6), maxRightW, nullptr);

        // Bold Net Name on Top Line
        const wxFont titleFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_SEMIBOLD);
        gc->SetFont(titleFont, pal.textPrimary);
        const double nameX = aRect.x + FromDIP(15) + kindW;
        const double nameW = std::max(32.0, pageX - nameX - FromDIP(6));
        const wxString netDraw =
            FitWxTextEndEllipsis(*gc, wxString::FromUTF8(occ.net_name), nameW);
        double nw1 = 0.0, nh1 = 0.0;
        gc->GetTextExtent(netDraw, &nw1, &nh1);
        const double y1 = aRect.y + FromDIP(6);
        gc->Clip(nameX, aRect.y + FromDIP(2), nameW, nh1 + FromDIP(8));
        gc->DrawText(netDraw, nameX, y1);
        gc->ResetClip();

        // Bottom line: primary detail (e.g. U1.23 (PMID)) + optional merged-tag + coordinates
        const wxFont detailFont = LixteenMakeRoleFont(
            LIXTEEN_FONT_ROLE::CAPTION,
            occ.kind == "pin" ? wxFONTWEIGHT_MEDIUM : wxFONTWEIGHT_NORMAL);
        const wxFont metaFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);

        const std::string primaryTxt = occ.detail.empty() ? occ.kind : occ.detail;
        std::string       foldedTag;
        if (occ.kind == "pin" && (occ.folded_labels > 0 || occ.folded_powers > 0))
        {
            if (occ.folded_labels > 0 && occ.folded_powers > 0)
            {
                foldedTag = " · 含标号/电源";
            }
            else if (occ.folded_labels > 0)
            {
                foldedTag = " · 含标号";
            }
            else
            {
                foldedTag = " · 含电源";
            }
        }
        char coordBuf[64]{};
        std::snprintf(coordBuf, sizeof(coordBuf), " · (%.1f, %.1f mm)", occ.x_mm, occ.y_mm);

        const double subX = aRect.x + FromDIP(10);
        const double subY = y1 + nh1 + FromDIP(4);
        const double subW = std::max(40.0, static_cast<double>(aRect.width - FromDIP(18)));
        gc->Clip(subX, subY - FromDIP(2), subW, std::max(16.0, aRect.GetBottom() - subY + FromDIP(2)));

        double cursorX = subX;
        double remW    = subW;

        // 1) Primary detail (component/pin or label description)
        gc->SetFont(detailFont, occ.kind == "pin" ? pal.textPrimary : pal.textSecondary);
        const wxString primaryDraw = FitWxTextEndEllipsis(*gc, wxString::FromUTF8(primaryTxt), remW);
        double         pw = 0.0, ph = 0.0, pd2 = 0.0, pe2 = 0.0;
        gc->GetTextExtent(primaryDraw, &pw, &ph, &pd2, &pe2);
        gc->DrawText(primaryDraw, cursorX, subY);
        cursorX += pw;
        remW -= pw;

        // 2) Subtle folded indicator (when redundant same-wire label/power was merged into this pin)
        if (!foldedTag.empty() && remW > FromDIP(24))
        {
            gc->SetFont(metaFont, pal.accentBlueSoftFg);
            const wxString tagDraw = FitWxTextEndEllipsis(*gc, wxString::FromUTF8(foldedTag), remW);
            double         tw2 = 0.0, th2 = 0.0, td2 = 0.0, te2 = 0.0;
            gc->GetTextExtent(tagDraw, &tw2, &th2, &td2, &te2);
            gc->DrawText(tagDraw, cursorX, subY);
            cursorX += tw2;
            remW -= tw2;
        }

        // 3) Coordinates suffix
        if (remW > FromDIP(28))
        {
            gc->SetFont(metaFont, pal.textSecondary);
            const wxString coordDraw = FitWxTextEndEllipsis(*gc, wxString::FromUTF8(coordBuf), remW);
            gc->DrawText(coordDraw, cursorX, subY);
        }
        gc->ResetClip();
    }

private:
    LIXTEEN_GLOBAL_NET_SEARCH_PANE* m_owner = nullptr;
    LIXTEEN_THEME_MODE              m_mode = LIXTEEN_THEME_MODE::DARK;
    int                             m_hoverRow = wxNOT_FOUND;
    int                             m_lastClickRow = wxNOT_FOUND;
    wxLongLong                      m_lastClickMs = 0;
    wxPoint                         m_lastClickPos;
    int                             m_lastActivateRow = wxNOT_FOUND;
    wxLongLong                      m_lastActivateMs = 0;
};

LIXTEEN_GLOBAL_NET_SEARCH_PANE::LIXTEEN_GLOBAL_NET_SEARCH_PANE(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN),
        m_host(aHost),
        m_themeMode(LixteenGetActiveThemeMode()),
        m_dark(GetMacPalette(m_themeMode).dark)
{
    SetMinSize(FromDIP(wxSize(180, 200)));
    Bind(wxEVT_SHOW, [this](wxShowEvent& event) {
        event.Skip();
        if (event.IsShown() && !IsBeingDeleted())
            ensureControls();
    });
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::ensureControls()
{
    if (m_summaryBadge)
        return;
    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Compact Sidebar Top Strip (summary badge + dock-side switch + refresh)
    {
        auto* topRow = new wxBoxSizer(wxHORIZONTAL);
        m_summaryBadge = new MacStatusBadge(
            this, wxString::FromUTF8("共 0 处 · 0 页"), MacBadgeTone::Accent, true);
        topRow->Add(m_summaryBadge, 0, wxALIGN_CENTER_VERTICAL);
        topRow->AddStretchSpacer(1);

        m_dockSideBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("⇤ 左栏"),
                                             MacIconId::None, MacButtonVariant::Ghost);
        m_dockSideBtn->SetMinHeightDip(24);
        m_dockSideBtn->Hide();
        topRow->Add(m_dockSideBtn, 0, wxALIGN_CENTER_VERTICAL);

        m_dedupBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("去重"),
                                          MacIconId::None, MacButtonVariant::Ghost);
        m_dedupBtn->SetMinHeightDip(24);
        m_dedupBtn->SetUseParentBg(true);
        m_dedupBtn->SetActive(m_smartMerge);
        m_dedupBtn->SetToolTip(wxString::FromUTF8(
            "智能合并同导线上的重复标号、电源符号与同器件并接引脚；关闭后显示全部原始对象"));
        m_dedupBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_smartMerge = !m_smartMerge;
            if (m_dedupBtn)
            {
                m_dedupBtn->SetActive(m_smartMerge);
            }
            applyFilters();
        });
        topRow->Add(m_dedupBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_refreshBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("刷新"),
                                            MacIconId::SyncEco, MacButtonVariant::Capsule);
        m_refreshBtn->SetMinHeightDip(24);
        m_refreshBtn->SetToolTip(wxString::FromUTF8("重新扫描全项目所有原理图图纸的网络连接"));
        m_refreshBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ReloadOccurrences(); });
        topRow->Add(m_refreshBtn, 0, wxALIGN_CENTER_VERTICAL);

        root->Add(topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));
    }

    // 2. Search Input & Compact Category Pills Card
    {
        m_searchCard = new MacCardPanel(this, 8);
        auto* cardSz = new wxBoxSizer(wxVERTICAL);

        auto* inputRow = new wxBoxSizer(wxHORIZONTAL);
        m_lensPanel    = new MacSearchIcon(m_searchCard, m_themeMode, 13, 1.55);
        inputRow->Add(m_lensPanel, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(6));

        m_searchDebounceTimer.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            if (!IsBeingDeleted())
                applyFilters();
        }, m_searchDebounceTimer.GetId());

        m_queryCtrl = new wxTextCtrl(m_searchCard, wxID_ANY, wxEmptyString,
                                     wxDefaultPosition, wxDefaultSize,
                                     wxBORDER_NONE | wxTE_PROCESS_ENTER);
        m_queryCtrl->SetHint(wxString::FromUTF8("搜索网络 / 器件 / 引脚 / 图纸..."));
        m_queryCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
            m_searchDebounceTimer.StartOnce(110);
        });
        m_queryCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
            if (m_searchDebounceTimer.IsRunning())
            {
                m_searchDebounceTimer.Stop();
                applyFilters();
            }
            if (m_listBox && !m_filtered.empty())
            {
                int sel = m_listBox->GetSelection();
                if (sel < 0)
                {
                    sel = 0;
                }
                activateRow(sel);
            }
        });
        m_queryCtrl->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
            const int key = aEvt.GetKeyCode();
            if (key == WXK_DOWN)
            {
                stepSelection(+1);
                return;
            }
            if (key == WXK_UP)
            {
                stepSelection(-1);
                return;
            }
            if (key == WXK_ESCAPE)
            {
                if (!m_queryCtrl->GetValue().IsEmpty())
                {
                    m_queryCtrl->SetValue(wxEmptyString);
                }
                else if (m_host)
                {
                    m_host->SetGlobalNetPaneShown(false);
                }
                return;
            }
            aEvt.Skip();
        });
        inputRow->Add(m_queryCtrl, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, FromDIP(5));

        m_exactBtn = new MacToolbarButton(m_searchCard, wxID_ANY, wxString::FromUTF8("精确"),
                                          MacIconId::FilterFunnel, MacButtonVariant::Ghost);
        m_exactBtn->SetMinHeightDip(24);
        m_exactBtn->SetUseParentBg(true);
        m_exactBtn->SetToolTip(wxString::FromUTF8("开启或关闭网络名称精确全字匹配"));
        m_exactBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_exactMatch = !m_exactMatch;
            if (m_exactBtn)
            {
                m_exactBtn->SetActive(m_exactMatch);
            }
            applyFilters();
        });
        inputRow->Add(m_exactBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(4));
        cardSz->Add(inputRow, 0, wxEXPAND | wxTOP, FromDIP(2));

        // Category pills row (compact labels for 280..350 DIP sidebars)
        auto* catRow = new wxBoxSizer(wxHORIZONTAL);
        auto makeCatBtn = [&](const char* aLbl, KindFilter aKind, bool aInitActive) -> MacToolbarButton*
        {
            auto* b = new MacToolbarButton(m_searchCard, wxID_ANY, wxString::FromUTF8(aLbl),
                                           MacIconId::None, MacButtonVariant::Ghost);
            b->SetMinHeightDip(24);
            b->SetUseParentBg(true);
            b->SetActive(aInitActive);
            b->Bind(wxEVT_BUTTON, [this, aKind](wxCommandEvent&) {
                m_kindFilter = aKind;
                if (m_catAllBtn)   m_catAllBtn->SetActive(m_kindFilter == KindFilter::All);
                if (m_catLabelBtn) m_catLabelBtn->SetActive(m_kindFilter == KindFilter::LabelsAndPorts);
                if (m_catPinBtn)   m_catPinBtn->SetActive(m_kindFilter == KindFilter::ComponentPins);
                if (m_catPowerBtn) m_catPowerBtn->SetActive(m_kindFilter == KindFilter::PowerPorts);
                applyFilters();
            });
            catRow->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
            return b;
        };
        m_catAllBtn   = makeCatBtn("全部", KindFilter::All, true);
        m_catLabelBtn = makeCatBtn("标号/端口", KindFilter::LabelsAndPorts, false);
        m_catPinBtn   = makeCatBtn("引脚", KindFilter::ComponentPins, false);
        m_catPowerBtn = makeCatBtn("电源", KindFilter::PowerPorts, false);
        cardSz->Add(catRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

        m_searchCard->SetSizer(cardSz);
        root->Add(m_searchCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));
    }

    // 3. Results Card
    {
        m_listCard = new MacCardPanel(this, 8);
        auto* lcSz = new wxBoxSizer(wxVERTICAL);

        m_headerStrip = new wxPanel(m_listCard, wxID_ANY, wxDefaultPosition,
                                    wxSize(-1, FromDIP(24)), wxNO_BORDER);
        m_headerStrip->SetMinSize(wxSize(-1, FromDIP(24)));
        m_headerStrip->SetBackgroundStyle(wxBG_STYLE_PAINT);
        m_headerStrip->Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        m_headerStrip->Bind(wxEVT_PAINT, [this](wxPaintEvent&) {
            wxAutoBufferedPaintDC dc(m_headerStrip);
            const MacThemePalette pal = GetMacPalette(m_themeMode);
            dc.SetBackground(wxBrush(pal.subBarBg));
            dc.Clear();
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc)
            {
                return;
            }
            const wxSize sz = m_headerStrip->GetClientSize();
            const wxFont hf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD);
            gc->SetFont(hf, pal.textSecondary);
            gc->DrawText(wxString::FromUTF8("类型 / 网络"), FromDIP(12), FromDIP(5));

            const wxString rightHdr = wxString::FromUTF8("所属图纸");
            double         tw = 0.0, th = 0.0, td = 0.0, te = 0.0;
            gc->GetTextExtent(rightHdr, &tw, &th, &td, &te);
            const double rx = std::max<double>(FromDIP(110), sz.x - tw - FromDIP(12));
            gc->DrawText(rightHdr, rx, FromDIP(5));

            gc->SetPen(wxPen(pal.hairline, 1));
            gc->StrokeLine(0, sz.y - 1, sz.x, sz.y - 1);
        });
        lcSz->Add(m_headerStrip, 0, wxEXPAND);

        m_listBox = new OccurrenceListBox(this, m_listCard);
        lcSz->Add(m_listBox, 1, wxEXPAND | wxALL, FromDIP(2));
        m_listCard->SetSizer(lcSz);
        root->Add(m_listCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));
    }

    // 4. Compact Sidebar Action Bar
    {
        auto* footCol = new wxBoxSizer(wxVERTICAL);
        m_hintLbl = new wxStaticText(
            this, wxID_ANY, wxString::FromUTF8("双击条目跨页直达 · 下方按钮按需高亮或定位 PCB"));
        LixteenSetWindowFontRole(m_hintLbl, LIXTEEN_FONT_ROLE::CAPTION);
        footCol->Add(m_hintLbl, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
        m_jumpBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("定位"),
                                         MacIconId::CrossProbe, MacButtonVariant::PrimaryAccent);
        m_jumpBtn->SetMinHeightDip(26);
        m_jumpBtn->SetToolTip(wxString::FromUTF8("跳转到当前选中条目所在的原理图图纸与坐标 (Enter)"));
        m_jumpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_listBox)
            {
                activateRow(m_listBox->GetSelection());
            }
        });
        btnRow->Add(m_jumpBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_highlightNetBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("高亮"),
                                                 MacIconId::HighlightNet, MacButtonVariant::Capsule);
        m_highlightNetBtn->SetMinHeightDip(26);
        m_highlightNetBtn->SetToolTip(wxString::FromUTF8("按需高亮该网络全部电气连线并同步对侧"));
        m_highlightNetBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { highlightSelectedNet(); });
        btnRow->Add(m_highlightNetBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_clearHighlightBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("清除"),
                                                   MacIconId::None, MacButtonVariant::Ghost);
        m_clearHighlightBtn->SetMinHeightDip(26);
        m_clearHighlightBtn->SetToolTip(wxString::FromUTF8("清除当前画布与对侧高亮网络"));
        m_clearHighlightBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_host)
            {
                m_host->ClearActiveHighlight();
            }
        });
        btnRow->Add(m_clearHighlightBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_locatePcbBtn = new MacToolbarButton(this, wxID_ANY, wxString::FromUTF8("PCB"),
                                              MacIconId::PcbBoard, MacButtonVariant::Capsule);
        m_locatePcbBtn->SetMinHeightDip(26);
        m_locatePcbBtn->SetToolTip(wxString::FromUTF8("在 PCB 编辑器中定位并高亮该网络走线与焊盘"));
        m_locatePcbBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { locateSelectedNetInPcb(); });
        btnRow->Add(m_locatePcbBtn, 0, wxALIGN_CENTER_VERTICAL);

        footCol->Add(btnRow, 0, wxEXPAND);
        root->Add(footCol, 0, wxEXPAND | wxALL, FromDIP(8));
    }

    SetSizer(root);
    ApplyTheme();
    LixteenApplyUiFontToWindowTree(this);
    Layout();
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::OpenWithQuery(const std::string& aInitialNet,
                                                   bool aPreserveQueryIfEmpty)
{
    ensureControls();
    ApplyTheme();
    const std::string trimmed = TrimAsciiStr(aInitialNet);
    if (m_queryCtrl && (!trimmed.empty() || !aPreserveQueryIfEmpty))
    {
        m_queryCtrl->ChangeValue(wxString::FromUTF8(trimmed));
    }
    ReloadOccurrences();
    if (m_queryCtrl)
    {
        m_queryCtrl->SetFocus();
        m_queryCtrl->SetSelection(-1, -1);
    }
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::ReloadOccurrences()
{
    ensureControls();
    m_allOccurrences.clear();
    if (m_host)
    {
        m_allOccurrences = m_host->CollectProjectNetOccurrences();
    }
    applyFilters();
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::SyncDockSideButton(bool aDockedLeft)
{
    if (!m_dockSideBtn)
    {
        return;
    }
    m_dockSideBtn->SetLabel(wxString::FromUTF8(aDockedLeft ? "⇥ 右栏" : "⇤ 左栏"));
    Layout();
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::SetFilterForTesting(const std::string& aQuery, bool aExact)
{
    ensureControls();
    m_exactMatch = aExact;
    if (m_exactBtn)
    {
        m_exactBtn->SetActive(m_exactMatch);
    }
    if (m_queryCtrl)
    {
        m_queryCtrl->ChangeValue(wxString::FromUTF8(aQuery));
    }
    applyFilters();
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::SetSmartMergeForTesting(bool aEnable)
{
    ensureControls();
    m_smartMerge = aEnable;
    if (m_dedupBtn)
    {
        m_dedupBtn->SetActive(m_smartMerge);
    }
    applyFilters();
}

bool LIXTEEN_GLOBAL_NET_SEARCH_PANE::ActivateOccurrenceForTesting(size_t aFilteredIdx)
{
    if (aFilteredIdx >= m_filtered.size() || !m_host)
    {
        return false;
    }
    if (m_listBox)
    {
        m_listBox->SetSelection(static_cast<int>(aFilteredIdx));
    }
    return m_host->JumpToNetOccurrence(m_filtered[aFilteredIdx]);
}

bool LIXTEEN_GLOBAL_NET_SEARCH_PANE::SimulateDoubleClickRowForTesting(size_t aFilteredIdx)
{
    if (!m_listBox || aFilteredIdx >= m_filtered.size())
    {
        return false;
    }
    Layout();
    m_listBox->ScrollToRow(aFilteredIdx);
    m_listBox->Update();
    const wxRect  rc = m_listBox->GetItemRect(aFilteredIdx);
    const wxPoint pt = rc.IsEmpty()
                           ? wxPoint(16, 12)
                           : wxPoint(rc.x + std::min(24, std::max(4, rc.width / 3)),
                                     rc.y + rc.height / 2);
    wxMouseEvent dclick(wxEVT_LEFT_DCLICK);
    dclick.m_x = pt.x;
    dclick.m_y = pt.y;
    dclick.SetEventObject(m_listBox);
    dclick.SetId(m_listBox->GetId());
    (void)m_listBox->GetEventHandler()->ProcessEvent(dclick);
    return m_listBox->GetSelection() == static_cast<int>(aFilteredIdx);
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::ApplyTheme()
{
    m_themeMode = LixteenGetActiveThemeMode();
    const MacThemePalette pal = GetMacPalette(m_themeMode);
    m_dark = pal.dark;

    SetBackgroundColour(pal.chromeBg);

    std::function<void(wxWindow*, const wxColour&)> themeWalk =
        [&](wxWindow* win, const wxColour& parentBg)
    {
        if (!win)
        {
            return;
        }
        wxColour myBg = parentBg;
        if (auto* card = dynamic_cast<MacCardPanel*>(win))
        {
            myBg = pal.surfaceBg;
            card->SetCardColours(myBg, pal.hairline);
        }
        else if (win == m_headerStrip)
        {
            myBg = pal.subBarBg;
            win->SetBackgroundColour(myBg);
        }
        else if (auto* btn = dynamic_cast<MacToolbarButton*>(win))
        {
            btn->SetBackgroundColour(parentBg);
            btn->ApplyTheme(m_dark);
        }
        else if (auto* bdg = dynamic_cast<MacStatusBadge*>(win))
        {
            bdg->SetBackgroundColour(parentBg);
            bdg->ApplyTheme(m_dark);
        }
        else if (auto* lbl = dynamic_cast<wxStaticText*>(win))
        {
            lbl->SetBackgroundColour(parentBg);
            lbl->SetForegroundColour((lbl == m_hintLbl) ? pal.textSecondary : pal.textPrimary);
        }
        else if (auto* txt = dynamic_cast<wxTextCtrl*>(win))
        {
            txt->SetBackgroundColour(pal.surfaceBg);
            txt->SetForegroundColour(pal.textPrimary);
        }
        else if (auto* lens = dynamic_cast<MacSearchIcon*>(win))
        {
            lens->ApplyMode(m_themeMode);
        }
        else if (auto* lb = dynamic_cast<OccurrenceListBox*>(win))
        {
            lb->ApplyMode(m_themeMode);
        }

        for (wxWindowList::compatibility_iterator node = win->GetChildren().GetFirst();
             node;
             node = node->GetNext())
        {
            themeWalk(node->GetData(), myBg);
        }
    };

    themeWalk(this, pal.chromeBg);
    SyncWindowSubtreeExplorerTheme(this, m_dark);
    Refresh();
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::applyFilters()
{
    const std::string qRaw = m_queryCtrl ? TrimAsciiStr(Utf8Str(m_queryCtrl->GetValue())) : std::string();
    const auto res = lixteen::workbench::FilterAndDeduplicateNetOccurrences(
        m_allOccurrences, m_kindFilter, qRaw, m_exactMatch, m_smartMerge);

    m_filtered         = res.items;
    m_foldedCount      = res.folded_count;
    m_foldedLabelCount = res.folded_label_count;
    m_foldedPowerCount = res.folded_power_count;
    m_mergedPinExtras  = res.merged_pin_extras;

    if (m_listBox)
    {
        m_listBox->RefreshCount();
        m_listBox->SetSelection(m_filtered.empty() ? wxNOT_FOUND : 0);
    }
    updateSummaryBadge();
    updateSelectionButtons();
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::updateSummaryBadge()
{
    if (!m_summaryBadge)
    {
        return;
    }
    std::unordered_set<std::string> sheets;
    for (const auto& occ : m_filtered)
    {
        const std::string key = !occ.sheet_path.empty() ? occ.sheet_path : occ.file_path;
        if (!key.empty())
        {
            sheets.insert(key);
        }
    }
    const wxString txt = wxString::FromUTF8(
        "共 " + std::to_string(m_filtered.size()) + " 处 · " +
        std::to_string(sheets.size()) + " 页");
    m_summaryBadge->SetBadge(txt,
                             m_filtered.empty() ? MacBadgeTone::Warning : MacBadgeTone::Accent,
                             true);

    if (m_smartMerge && m_foldedCount > 0)
    {
        std::string tip = "当前显示 " + std::to_string(m_filtered.size()) + " 处（已自动合并 " +
                          std::to_string(m_foldedCount) + " 项重复：";
        bool firstPart = true;
        if (m_foldedLabelCount > 0)
        {
            tip += std::to_string(m_foldedLabelCount) + " 个同线标号";
            firstPart = false;
        }
        if (m_foldedPowerCount > 0)
        {
            if (!firstPart) tip += "、";
            tip += std::to_string(m_foldedPowerCount) + " 个同线电源符号";
            firstPart = false;
        }
        if (m_mergedPinExtras > 0)
        {
            if (!firstPart) tip += "、";
            tip += std::to_string(m_mergedPinExtras) + " 个同器件并接引脚";
        }
        tip += "）";
        m_summaryBadge->SetToolTip(wxString::FromUTF8(tip));
        if (m_hintLbl)
        {
            m_hintLbl->SetLabel(wxString::FromUTF8(
                "已合并 " + std::to_string(m_foldedCount) +
                " 项同线重复 · 点「去重」可查看全部"));
        }
    }
    else
    {
        m_summaryBadge->SetToolTip(wxString::FromUTF8("当前筛选结果数量与涉及原理图页数"));
        if (m_hintLbl)
        {
            m_hintLbl->SetLabel(
                wxString::FromUTF8("双击条目跨页直达 · 下方按钮按需高亮或定位 PCB"));
        }
    }
    Layout();
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::updateSelectionButtons()
{
    const int  sel   = m_listBox ? m_listBox->GetSelection() : wxNOT_FOUND;
    const bool valid = (sel >= 0 && static_cast<size_t>(sel) < m_filtered.size());
    if (m_jumpBtn)
    {
        m_jumpBtn->Enable(valid);
    }
    if (m_highlightNetBtn)
    {
        m_highlightNetBtn->Enable(valid);
    }
    if (m_locatePcbBtn)
    {
        m_locatePcbBtn->Enable(valid);
    }
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::activateRow(int aRowIdx)
{
    if (!m_host || aRowIdx < 0 || static_cast<size_t>(aRowIdx) >= m_filtered.size())
    {
        return;
    }
    m_host->JumpToNetOccurrence(m_filtered[static_cast<size_t>(aRowIdx)]);
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::highlightSelectedNet()
{
    if (!m_host || !m_listBox)
    {
        return;
    }
    const int sel = m_listBox->GetSelection();
    if (sel < 0 || static_cast<size_t>(sel) >= m_filtered.size())
    {
        return;
    }
    const auto& occ = m_filtered[static_cast<size_t>(sel)];
    m_host->LocateInSchematic("net", "", "", occ.net_name, occ.sheet_path, "", true);
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::locateSelectedNetInPcb()
{
    if (!m_host || !m_listBox)
    {
        return;
    }
    const int sel = m_listBox->GetSelection();
    if (sel < 0 || static_cast<size_t>(sel) >= m_filtered.size())
    {
        return;
    }
    const auto& occ = m_filtered[static_cast<size_t>(sel)];
    m_host->LocateInPcb("net", "", "", occ.net_name, "", false);
}

void LIXTEEN_GLOBAL_NET_SEARCH_PANE::stepSelection(int aDelta)
{
    if (!m_listBox || m_filtered.empty())
    {
        return;
    }
    const int cur = m_listBox->GetSelection();
    const int cnt = static_cast<int>(m_filtered.size());
    int       nxt = (cur < 0) ? 0 : (cur + aDelta);
    nxt           = std::clamp(nxt, 0, cnt - 1);
    m_listBox->SetSelection(nxt);
    m_listBox->ScrollToRow(static_cast<size_t>(nxt));
    updateSelectionButtons();
}

}  // namespace lixteen::wb
