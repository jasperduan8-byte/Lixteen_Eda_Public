#include "kicad_wb/lixteen_command_palette.h"
#include "kicad_wb/lixteen_dynamic_command_bridge.h"
#include "kicad_wb/lixteen_split_workspace.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "lixteen/util/str.h"

#include <unordered_set>

#include <frame_type.h>
#include <json_common.h>
#include <kiway.h>
#include <kiway_player.h>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <iterator>
#include <memory>
#include <utility>

namespace lixteen::wb
{

namespace
{

using lixteen::util::ToLowerAscii;

std::vector<std::string> SplitQueryTokens(std::string_view aQueryUtf8)
{
    std::vector<std::string> tokens;
    std::string              cur;
    for (unsigned char ch : aQueryUtf8)
    {
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
        {
            if (!cur.empty())
            {
                tokens.push_back(ToLowerAscii(cur));
                cur.clear();
            }
        }
        else
        {
            cur.push_back(static_cast<char>(ch));
        }
    }
    if (!cur.empty())
    {
        tokens.push_back(ToLowerAscii(cur));
    }
    return tokens;
}

int ScoreSpotlightItem(const SpotlightCommandItem& aItem,
                       const std::vector<std::string>& aTokens)
{
    if (aTokens.empty())
    {
        if (aItem.kind_cat == QuickFindCategory::Component)
        {
            return 240;
        }
        if (aItem.kind_cat == QuickFindCategory::Net)
        {
            return 220 + std::min(40, aItem.net_sheet_count * 10);
        }
        if (aItem.kind_cat == QuickFindCategory::Sheet)
        {
            return 200;
        }
        return 100;
    }

    const std::string titleLow    = ToLowerAscii(aItem.title);
    const std::string catLow      = ToLowerAscii(aItem.category);
    const std::string keyLow      = ToLowerAscii(aItem.keywords);
    const std::string shortcutLow = ToLowerAscii(aItem.shortcut);
    const std::string refLow      = ToLowerAscii(aItem.ref);
    const std::string netLow      = ToLowerAscii(aItem.net_name);
    const std::string pinLow      = ToLowerAscii(aItem.pin_or_pad);

    int totalScore = 0;
    for (const std::string& tok : aTokens)
    {
        if (!refLow.empty() && refLow == tok)
        {
            totalScore += 260;
        }
        else if (!netLow.empty() && netLow == tok)
        {
            totalScore += 250;
        }
        else if ((!refLow.empty() && refLow.rfind(tok, 0) == 0) ||
                 (!netLow.empty() && netLow.rfind(tok, 0) == 0))
        {
            totalScore += 190;
        }
        else if (!pinLow.empty() && pinLow == tok)
        {
            totalScore += 180;
        }
        else
        {
            const size_t tPos = titleLow.find(tok);
            if (tPos == 0)
            {
                totalScore += 120;
            }
            else if (tPos != std::string::npos)
            {
                totalScore += 80;
            }
            else if (shortcutLow.find(tok) != std::string::npos)
            {
                totalScore += 60;
            }
            else if (keyLow.find(tok) != std::string::npos)
            {
                totalScore += 40;
            }
            else if (catLow.find(tok) != std::string::npos)
            {
                totalScore += 25;
            }
            else
            {
                return -1;
            }
        }
    }

    if (aItem.kind_cat == QuickFindCategory::Component || aItem.kind_cat == QuickFindCategory::Net)
    {
        totalScore += 18;
    }
    if (aItem.has_schematic && aItem.has_pcb)
    {
        totalScore += 8;
    }
    return totalScore;
}

void ComputeRowActionRects(const wxRect& aRowRect,
                           const SpotlightCommandItem& aItem,
                           int aPcbW,
                           int aSchW,
                           int aBtnH,
                           int aRightMargin,
                           int aGap,
                           wxRect* aOutSch,
                           wxRect* aOutPcb)
{
    if (aOutSch)
    {
        *aOutSch = wxRect();
    }
    if (aOutPcb)
    {
        *aOutPcb = wxRect();
    }

    int rx = aRowRect.GetRight() - aRightMargin;
    const int by = aRowRect.y + (aRowRect.height - aBtnH) / 2;

    if (aItem.has_pcb && aItem.execute_pcb)
    {
        rx -= aPcbW;
        if (aOutPcb)
        {
            *aOutPcb = wxRect(rx, by, aPcbW, aBtnH);
        }
        rx -= aGap;
    }
    if (aItem.has_schematic && aItem.execute_sch)
    {
        rx -= aSchW;
        if (aOutSch)
        {
            *aOutSch = wxRect(rx, by, aSchW, aBtnH);
        }
    }
}

class SpotlightCategoryBar : public wxPanel
{
public:
    SpotlightCategoryBar(wxWindow* aParent,
                         bool aDark,
                         QuickFindCategory aInitial,
                         std::function<void(QuickFindCategory)> aOnSelect) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
            m_dark(aDark),
            m_selected(aInitial),
            m_onSelect(std::move(aOnSelect))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &SpotlightCategoryBar::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_MOTION, &SpotlightCategoryBar::onMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, &SpotlightCategoryBar::onLeave, this);
        Bind(wxEVT_LEFT_UP, &SpotlightCategoryBar::onLeftUp, this);
    }

    void SetCounts(int aAll, int aComp, int aNet, int aPin, int aSheet, int aCmd)
    {
        m_counts = {aAll, aComp, aNet, aPin, aSheet, aCmd};
        Refresh(false);
    }

    void SetCategory(QuickFindCategory aCat)
    {
        if (m_selected != aCat)
        {
            m_selected = aCat;
            Refresh(false);
        }
    }

    QuickFindCategory GetCategory() const { return m_selected; }

private:
    struct TabSlot
    {
        QuickFindCategory cat = QuickFindCategory::All;
        wxRect            rect;
    };

    void onMotion(wxMouseEvent& aEvt)
    {
        QuickFindCategory h = QuickFindCategory::All;
        bool              found = false;
        for (const TabSlot& t : m_slots)
        {
            if (t.rect.Contains(aEvt.GetPosition()))
            {
                h     = t.cat;
                found = true;
                break;
            }
        }
        if (found != m_hasHover || (found && m_hovered != h))
        {
            m_hasHover = found;
            m_hovered  = h;
            SetCursor(found ? wxCursor(wxCURSOR_HAND) : wxCursor(wxCURSOR_ARROW));
            Refresh(false);
        }
        aEvt.Skip();
    }

    void onLeave(wxMouseEvent& aEvt)
    {
        if (m_hasHover)
        {
            m_hasHover = false;
            SetCursor(wxCursor(wxCURSOR_ARROW));
            Refresh(false);
        }
        aEvt.Skip();
    }

    void onLeftUp(wxMouseEvent& aEvt)
    {
        for (const TabSlot& t : m_slots)
        {
            if (t.rect.Contains(aEvt.GetPosition()))
            {
                m_selected = t.cat;
                Refresh(false);
                if (m_onSelect)
                {
                    m_onSelect(t.cat);
                }
                return;
            }
        }
        aEvt.Skip();
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(m_dark);

        dc.SetBrush(wxBrush(pal.subBarBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.x, sz.y);

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
        {
            return;
        }

        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
        gc->StrokeLine(0.0, sz.y - 0.5, static_cast<double>(sz.x), sz.y - 0.5);

        struct Def
        {
            QuickFindCategory cat;
            const char*       label;
            int               idx;
        };
        static constexpr Def kDefs[] = {
            {QuickFindCategory::All,       "全部", 0},
            {QuickFindCategory::Component, "器件", 1},
            {QuickFindCategory::Net,       "网络", 2},
            {QuickFindCategory::Pin,       "引脚", 3},
            {QuickFindCategory::Sheet,     "图纸", 4},
            {QuickFindCategory::Command,   "命令", 5},
        };

        m_slots.clear();
        const wxFont f  = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_NORMAL);
        const wxFont fb = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD);

        double curX  = FromDIP(14);
        const double pillH = FromDIP(22);
        const double pillY = (sz.y - pillH) * 0.5;
        const double gap   = FromDIP(6);

        for (const Def& d : kDefs)
        {
            const int cnt = (d.idx >= 0 && d.idx < static_cast<int>(m_counts.size()))
                                ? m_counts[static_cast<size_t>(d.idx)]
                                : 0;
            const std::string txtUtf8 =
                (cnt > 0) ? (std::string(d.label) + " " + std::to_string(cnt)) : std::string(d.label);
            const wxString txt = wxString::FromUTF8(txtUtf8);
            const bool     sel = (m_selected == d.cat);
            const bool     hov = (m_hasHover && m_hovered == d.cat);

            gc->SetFont(sel ? fb : f, sel ? pal.accentSoftFg : pal.textSecondary);
            double tw = 0.0, th = 0.0;
            gc->GetTextExtent(txt, &tw, &th);
            const double pillW = tw + FromDIP(16);
            const wxRect rc(static_cast<int>(curX), static_cast<int>(pillY),
                            static_cast<int>(pillW), static_cast<int>(pillH));

            if (sel || hov)
            {
                gc->SetBrush(gc->CreateBrush(wxBrush(sel ? pal.accent : pal.btnHoverBg)));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(rc.x, rc.y, rc.width, rc.height, FromDIP(6));
            }

            gc->SetFont(sel ? fb : f, sel ? *wxWHITE : (hov ? pal.textPrimary : pal.textSecondary));
            gc->DrawText(txt, rc.x + FromDIP(8), rc.y + (rc.height - th) * 0.5);
            m_slots.push_back({d.cat, rc});
            curX += pillW + gap;
        }
    }

    bool                                 m_dark = true;
    QuickFindCategory                    m_selected = QuickFindCategory::All;
    QuickFindCategory                    m_hovered = QuickFindCategory::All;
    bool                                 m_hasHover = false;
    std::array<int, 6>                   m_counts{};
    std::vector<TabSlot>                 m_slots;
    std::function<void(QuickFindCategory)> m_onSelect;
};

class SpotlightSearchHeaderPanel : public wxPanel
{
public:
    explicit SpotlightSearchHeaderPanel(wxWindow* aParent, bool aDark) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
            m_dark(aDark)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &SpotlightSearchHeaderPanel::onPaint, this);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(m_dark);
        dc.SetBackground(wxBrush(pal.chromeBg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
        {
            return;
        }

        const double iconSz = static_cast<double>(FromDIP(16));
        DrawMacVectorIcon(*gc, MacIconId::SearchSpotlight,
                          FromDIP(16), (sz.y - iconSz) * 0.5,
                          iconSz, pal.accent, 1.75);

        // Right-aligned [ESC] keycap pill
        const int    capW = FromDIP(40);
        const int    capH = FromDIP(20);
        const int    capX = sz.x - FromDIP(14) - capW;
        const int    capY = (sz.y - capH) / 2;
        gc->SetBrush(gc->CreateBrush(wxBrush(pal.btnCapsuleBg)));
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.btnCapsuleBorder, 1.0)));
        gc->DrawRoundedRectangle(capX + 0.5, capY + 0.5, capW - 1.0, capH - 1.0, FromDIP(5));

        const wxFont kf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD);
        gc->SetFont(kf, pal.textSecondary);
        double tw = 0.0, th = 0.0;
        const wxString escTxt = wxS("ESC");
        gc->GetTextExtent(escTxt, &tw, &th);
        gc->DrawText(escTxt, capX + (capW - tw) * 0.5, capY + (capH - th) * 0.5);

        // Bottom hairline
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
        gc->StrokeLine(0.0, sz.y - 0.5, static_cast<double>(sz.x), sz.y - 0.5);
    }

    bool m_dark = true;
};

class SpotlightResultsList : public wxVListBox
{
public:
    SpotlightResultsList(wxWindow* aParent,
                         bool aDark,
                         std::vector<SpotlightCommandItem>* aFiltered) :
            wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
            m_dark(aDark),
            m_filtered(aFiltered)
    {
        const MacThemePalette pal = GetMacPalette(m_dark);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);
    }

    void SetHoveredRow(int aRow, int aActionZone = 0)
    {
        if (m_hoverRow != aRow || m_hoverAction != aActionZone)
        {
            m_hoverRow    = aRow;
            m_hoverAction = aActionZone;
            Refresh();
        }
    }

    int HitActionZone(const wxPoint& aPos, int aRow) const
    {
        if (!m_filtered || aRow < 0 || static_cast<size_t>(aRow) >= m_filtered->size())
        {
            return 0;
        }
        const wxRect rowRc = GetItemRect(static_cast<size_t>(aRow));
        wxRect       schRc, pcbRc;
        ComputeRowActionRects(rowRc, (*m_filtered)[static_cast<size_t>(aRow)],
                              FromDIP(42), FromDIP(54), FromDIP(22), FromDIP(16), FromDIP(6),
                              &schRc, &pcbRc);
        if (!schRc.IsEmpty() && schRc.Contains(aPos))
        {
            return 1;
        }
        if (!pcbRc.IsEmpty() && pcbRc.Contains(aPos))
        {
            return 2;
        }
        return 0;
    }

protected:
    void OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aItem) const override
    {
        if (!m_filtered || aItem >= m_filtered->size())
        {
            return;
        }

        const SpotlightCommandItem& item = (*m_filtered)[aItem];
        const MacThemePalette       pal  = GetMacPalette(m_dark);
        const bool selected = (GetSelection() == static_cast<int>(aItem));
        const bool hovered  = (m_hoverRow == static_cast<int>(aItem));

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        if (selected || hovered)
        {
            const wxRect pill(aRect.x + FromDIP(8), aRect.y + FromDIP(2),
                              aRect.width - FromDIP(16), aRect.height - FromDIP(4));
            gc->SetBrush(gc->CreateBrush(wxBrush(selected ? pal.accent : pal.btnHoverBg)));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(pill.x, pill.y, pill.width, pill.height, FromDIP(8));
        }

        const double iconSz = static_cast<double>(FromDIP(16));
        const double iconX  = aRect.x + FromDIP(20);
        const double iconY  = aRect.y + (aRect.height - iconSz) * 0.5;
        DrawMacVectorIcon(*gc, item.icon, iconX, iconY, iconSz,
                          selected ? *wxWHITE : pal.textSecondary, 1.55);

        int rightBound = aRect.GetRight() - FromDIP(16);

        // Inline [原理图] / [PCB] quick locator pills for live design entities
        wxRect schRc, pcbRc;
        ComputeRowActionRects(aRect, item, FromDIP(42), FromDIP(54), FromDIP(22), FromDIP(16), FromDIP(6),
                              &schRc, &pcbRc);
        auto drawRowPill = [&](const wxRect& aRc, const char* aTxt, bool aBtnHover)
        {
            if (aRc.IsEmpty())
            {
                return;
            }
            const wxFont bf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_SEMIBOLD);
            const wxString wxTxt = wxString::FromUTF8(aTxt);
            double bw = 0.0, bh = 0.0;
            const wxColour pillFg = selected
                                        ? *wxWHITE
                                        : (aBtnHover ? pal.accentSoftFg : pal.textPrimary);
            const wxColour pillFill = selected
                                          ? wxColour(255, 255, 255, aBtnHover ? 72 : 42)
                                          : (aBtnHover ? pal.accentSoftBg : pal.btnCapsuleBg);
            const wxColour pillEdge = selected
                                          ? wxColour(255, 255, 255, 92)
                                          : (aBtnHover ? pal.accent : pal.btnCapsuleBorder);
            gc->SetFont(bf, pillFg);
            gc->GetTextExtent(wxTxt, &bw, &bh);
            gc->SetBrush(gc->CreateBrush(wxBrush(pillFill)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pillEdge, 1.0)));
            gc->DrawRoundedRectangle(aRc.x + 0.5, aRc.y + 0.5, aRc.width - 1.0, aRc.height - 1.0,
                                     FromDIP(5));
            gc->DrawText(wxTxt, aRc.x + (aRc.width - bw) * 0.5, aRc.y + (aRc.height - bh) * 0.5);
        };
        if (!pcbRc.IsEmpty())
        {
            drawRowPill(pcbRc, "PCB", hovered && m_hoverAction == 2);
            rightBound = pcbRc.x - FromDIP(6);
        }
        if (!schRc.IsEmpty())
        {
            drawRowPill(schRc, "原理图", hovered && m_hoverAction == 1);
            rightBound = schRc.x - FromDIP(6);
        }

        if (!item.shortcut.empty())
        {
            const wxFont sf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_MEDIUM);
            const wxString scTxt = wxString::FromUTF8(item.shortcut);
            double         stw = 0.0, sth = 0.0;
            gc->SetFont(sf, selected ? wxColour(255, 255, 255, 224) : pal.textSecondary);
            gc->GetTextExtent(scTxt, &stw, &sth);

            const int badgeW = static_cast<int>(stw) + FromDIP(14);
            const int badgeH = FromDIP(20);
            const int badgeX = rightBound - badgeW;
            const int badgeY = aRect.y + (aRect.height - badgeH) / 2;

            gc->SetBrush(gc->CreateBrush(wxBrush(selected ? wxColour(255, 255, 255, 36) : pal.btnCapsuleBg)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                selected ? wxColour(255, 255, 255, 72) : pal.btnCapsuleBorder, 1.0)));
            gc->DrawRoundedRectangle(badgeX + 0.5, badgeY + 0.5,
                                     badgeW - 1.0, badgeH - 1.0, FromDIP(5));
            gc->DrawText(scTxt, badgeX + FromDIP(7), badgeY + (badgeH - sth) * 0.5);
            rightBound = badgeX - FromDIP(8);
        }

        if (!item.category.empty())
        {
            const wxFont cf = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
            const wxString catTxt = wxString::FromUTF8(item.category);
            double         ctw = 0.0, cth = 0.0;
            const wxColour catFg = selected
                                       ? wxColour(255, 255, 255, 224)
                                       : (item.net_sheet_count >= 2 ? pal.accentSoftFg : pal.textSecondary);
            gc->SetFont(cf, catFg);
            gc->GetTextExtent(catTxt, &ctw, &cth);

            const int catW = static_cast<int>(ctw) + FromDIP(12);
            const int catH = FromDIP(18);
            const int catX = rightBound - catW;
            const int catY = aRect.y + (aRect.height - catH) / 2;
            if (catX > aRect.x + FromDIP(165))
            {
                gc->SetBrush(gc->CreateBrush(wxBrush(
                    selected ? wxColour(255, 255, 255, 36)
                             : (item.net_sheet_count >= 2 ? pal.accentSoftBg : pal.pillSlotBg))));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(catX, catY, catW, catH, FromDIP(5));
                gc->DrawText(catTxt, catX + FromDIP(6), catY + (catH - cth) * 0.5);
                rightBound = catX - FromDIP(10);
            }
        }

        wxFont tf = GetFont();
        tf.SetWeight(selected ? wxFONTWEIGHT_SEMIBOLD : wxFONTWEIGHT_MEDIUM);
        const wxString titleTxt = wxString::FromUTF8(item.title);
        double         ttw = 0.0, tth = 0.0;
        const wxColour titleCol = selected ? *wxWHITE : pal.textPrimary;
        const wxColour subCol   = selected ? wxColour(255, 255, 255, 210) : pal.textSecondary;
        gc->SetFont(tf, titleCol);
        gc->GetTextExtent(titleTxt, &ttw, &tth);
        const double titleX = iconX + iconSz + FromDIP(12);
        gc->Clip(titleX, aRect.y, std::max(20.0, rightBound - titleX), aRect.height);

        if (!item.subtitle.empty())
        {
            const wxFont subF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
            const wxString subTxt = wxString::FromUTF8(item.subtitle);
            double sw = 0.0, sh = 0.0;
            gc->SetFont(subF, subCol);
            gc->GetTextExtent(subTxt, &sw, &sh);
            const double topY = aRect.y + std::max<double>(FromDIP(4), (aRect.height - (tth + sh + FromDIP(2))) * 0.5);
            gc->SetFont(tf, titleCol);
            gc->DrawText(titleTxt, titleX, topY);
            gc->SetFont(subF, subCol);
            gc->DrawText(subTxt, titleX, topY + tth + FromDIP(1));
        }
        else
        {
            const double titleY = aRect.y + (aRect.height - tth) * 0.5;
            gc->DrawText(titleTxt, titleX, titleY);
        }
        gc->ResetClip();
    }

    void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t) const override
    {
        const MacThemePalette pal = GetMacPalette(m_dark);
        aDc.SetBrush(wxBrush(pal.surfaceBg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRectangle(aRect);
    }

    wxCoord OnMeasureItem(size_t) const override
    {
        return FromDIP(LixteenScaleUiDip(52));
    }

private:
    bool                               m_dark = true;
    int                                m_hoverRow = -1;
    int                                m_hoverAction = 0;
    std::vector<SpotlightCommandItem>* m_filtered = nullptr;
};

class SpotlightFooterPanel : public wxPanel
{
public:
    explicit SpotlightFooterPanel(wxWindow* aParent, bool aDark) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
            m_dark(aDark)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &SpotlightFooterPanel::onPaint, this);
    }

    void SetMatchCount(int aCount)
    {
        m_count = aCount;
        Refresh();
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const MacThemePalette pal = GetMacPalette(m_dark);
        dc.SetBackground(wxBrush(pal.subBarBg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
        {
            return;
        }

        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
        gc->StrokeLine(0.0, 0.5, static_cast<double>(sz.x), 0.5);

        const wxFont f = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        gc->SetFont(f, pal.textSecondary);

        const wxString leftTxt = wxString::FromUTF8("匹配 " + std::to_string(m_count) + " 项对象 / 图纸 / 命令");
        double         ltw = 0.0, lth = 0.0;
        gc->GetTextExtent(leftTxt, &ltw, &lth);
        gc->DrawText(leftTxt, FromDIP(14), (sz.y - lth) * 0.5);

        const wxString rightTxt = wxString::FromUTF8("↑↓ 选择 · Tab 分类 · Enter 定位 · F3 下一个 · Esc");
        double         rtw = 0.0, rth = 0.0;
        gc->GetTextExtent(rightTxt, &rtw, &rth);
        gc->DrawText(rightTxt, sz.x - FromDIP(14) - rtw, (sz.y - rth) * 0.5);
    }

    bool m_dark = true;
    int  m_count = 0;
};

}  // namespace

std::vector<SpotlightCommandItem> BuildSpotlightCommandCatalog(
    LIXTEEN_WORKBENCH_HOST* aHost)
{
    std::vector<SpotlightCommandItem> items;
    if (!aHost)
    {
        return items;
    }

    // 0. Live design objects from active Schematic & PCB editors (Components, Nets, Pins)
    {
        std::vector<SpotlightCommandItem> liveItems = aHost->CollectLiveDesignSearchItems();
        items.insert(items.end(),
                     std::make_move_iterator(liveItems.begin()),
                     std::make_move_iterator(liveItems.end()));
    }

    auto pathToU8 = [](const std::filesystem::path& p) -> std::string
    {
        const std::u8string u8 = p.u8string();
        return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
    };

    // 1. Dynamic schematic sheet & PCB jump items grouped across all open workspace projects
    const auto& workspaceProjects = aHost->WorkspaceProjects();
    if (!workspaceProjects.empty())
    {
        const int  activeIdx = aHost->ActiveWorkspaceProjectIndex();
        const bool multiProj = workspaceProjects.size() >= 2;
        for (size_t pIdx = 0; pIdx < workspaceProjects.size(); ++pIdx)
        {
            const auto& proj         = workspaceProjects[pIdx];
            const bool  isActiveProj = (static_cast<int>(pIdx) == activeIdx);
            const std::string projTag = proj.display_name.empty() ? proj.raw_name : proj.display_name;
            const std::string projDirU8 = pathToU8(proj.project_dir);

            for (size_t sIdx = 0; sIdx < proj.schematic_files.size(); ++sIdx)
            {
                const std::filesystem::path& sheetPath = proj.schematic_files[sIdx];
                const std::string            fileName  = pathToU8(sheetPath.filename());
                const std::string            stemName  = pathToU8(sheetPath.stem());

                SpotlightCommandItem sheetItem;
                sheetItem.id = "sheet.jump." + std::to_string(pIdx) + "." + std::to_string(sIdx);
                sheetItem.category = multiProj ? ("图纸 · " + projTag) : "图纸跳转";
                sheetItem.title    = multiProj ? ("[" + projTag + "] " + fileName)
                                               : ("跳转原理图页：" + fileName);
                sheetItem.subtitle = multiProj
                                         ? ((isActiveProj ? std::string("当前项目 · ")
                                                          : std::string("跨项目切换 · ")) +
                                            projDirU8)
                                         : std::string();
                sheetItem.keywords = "sheet page sch schematic 图纸 跳转 " + projTag + " " +
                                     proj.raw_name + " " + fileName + " " + stemName;
                sheetItem.shortcut = std::to_string(sIdx + 1) + "/" +
                                     std::to_string(proj.schematic_files.size());
                sheetItem.icon          = MacIconId::DocumentSheet;
                sheetItem.kind_cat      = QuickFindCategory::Sheet;
                sheetItem.has_schematic = true;
                sheetItem.sheet_path    = pathToU8(sheetPath);
                const std::filesystem::path projFile = proj.project_file;
                sheetItem.execute = [aHost, projFile, sheetPath]()
                {
                    aHost->OpenWorkspaceSchematicSheet(projFile, sheetPath);
                };
                items.push_back(std::move(sheetItem));
            }

            for (size_t bIdx = 0; bIdx < proj.pcb_files.size(); ++bIdx)
            {
                const std::filesystem::path& pcbPath  = proj.pcb_files[bIdx];
                const std::string            fileName = pathToU8(pcbPath.filename());
                const std::string            stemName = pathToU8(pcbPath.stem());

                SpotlightCommandItem pcbItem;
                pcbItem.id       = "pcb.jump." + std::to_string(pIdx) + "." + std::to_string(bIdx);
                pcbItem.category = multiProj ? ("图纸 · " + projTag) : "图纸跳转";
                pcbItem.title    = multiProj ? ("[" + projTag + "] PCB: " + fileName)
                                             : ("跳转 PCB 文档：" + fileName);
                pcbItem.subtitle = multiProj
                                       ? ((isActiveProj ? std::string("当前项目 · ")
                                                        : std::string("跨项目切换 · ")) +
                                          projDirU8)
                                       : std::string();
                pcbItem.keywords = "pcb board layout 图纸 电路板 跳转 " + projTag + " " +
                                   proj.raw_name + " " + fileName + " " + stemName;
                pcbItem.shortcut      = "PCB";
                pcbItem.icon          = MacIconId::PcbBoard;
                pcbItem.kind_cat      = QuickFindCategory::Sheet;
                pcbItem.has_pcb       = true;
                const std::filesystem::path projFile = proj.project_file;
                pcbItem.execute = [aHost, projFile, pcbPath]()
                {
                    aHost->OpenWorkspacePcb(projFile, pcbPath);
                };
                items.push_back(std::move(pcbItem));
            }
        }

        if (multiProj)
        {
            for (size_t pIdx = 0; pIdx < workspaceProjects.size(); ++pIdx)
            {
                const auto&       proj         = workspaceProjects[pIdx];
                const bool        isActiveProj = (static_cast<int>(pIdx) == activeIdx);
                const std::string projTag      = proj.display_name.empty() ? proj.raw_name : proj.display_name;
                SpotlightCommandItem switchItem;
                switchItem.id       = "project.switch." + std::to_string(pIdx);
                switchItem.category = "多项目管理";
                switchItem.title    = "切换活动项目：" + projTag;
                switchItem.subtitle = pathToU8(proj.project_file);
                switchItem.keywords = "project switch workspace 项目 切换 工作区 " + projTag + " " +
                                      proj.raw_name + " " + pathToU8(proj.project_dir);
                switchItem.shortcut = isActiveProj
                                          ? "当前"
                                          : (std::to_string(pIdx + 1) + "/" +
                                             std::to_string(workspaceProjects.size()));
                switchItem.icon     = MacIconId::OpenFolder;
                switchItem.kind_cat = QuickFindCategory::Command;
                const std::filesystem::path projFile = proj.project_file;
                switchItem.execute = [aHost, projFile]()
                {
                    aHost->SwitchToWorkspaceProject(projFile, true);
                };
                items.push_back(std::move(switchItem));
            }

            SpotlightCommandItem cycleItem;
            cycleItem.id       = "project.cycle_next";
            cycleItem.category = "多项目管理";
            cycleItem.title    = "切换到下一个已打开工程";
            cycleItem.subtitle = "按工作区顺序循环切换已打开工程";
            cycleItem.keywords = "project cycle next switch 项目 切换 下一个";
            cycleItem.shortcut = aHost->GetEffectiveShortcut("lixteen.cycle_next_project");
            cycleItem.icon     = MacIconId::OpenFolder;
            cycleItem.kind_cat = QuickFindCategory::Command;
            cycleItem.execute  = [aHost]() { aHost->CycleWorkspaceProject(+1); };
            items.push_back(std::move(cycleItem));
        }
    }
    else
    {
        const auto sheets = aHost->ListActiveProjectSchematics();
        for (size_t i = 0; i < sheets.size(); ++i)
        {
            const std::filesystem::path sheetPath = sheets[i];
            const std::string           fileName  = pathToU8(sheetPath.filename());
            const std::string           stemName  = pathToU8(sheetPath.stem());
            SpotlightCommandItem        sheetItem;
            sheetItem.id            = "sheet.jump." + std::to_string(i);
            sheetItem.category      = "图纸跳转";
            sheetItem.title         = "跳转原理图页：" + fileName;
            sheetItem.keywords      = "sheet page sch schematic 图纸 跳转 " + fileName + " " + stemName;
            sheetItem.shortcut      = std::to_string(i + 1) + "/" + std::to_string(sheets.size());
            sheetItem.icon          = MacIconId::DocumentSheet;
            sheetItem.kind_cat      = QuickFindCategory::Sheet;
            sheetItem.has_schematic = true;
            sheetItem.execute       = [aHost, sheetPath]() { aHost->NavigateToSchematicSheet(sheetPath); };
            items.push_back(std::move(sheetItem));
        }
    }

    // 2. View & Workspace switchers
    items.push_back({
        "view.welcome", "视图切换", "切换到工程欢迎主页",
        "welcome home start 欢迎 主页", "", MacIconId::HomeWelcome,
        [aHost]() { aHost->SwitchToDocumentKind(lixteen::workbench::DocumentKind::Welcome); }
    });
    items.push_back({
        "view.schematic", "视图切换", "切换到原理图编辑器",
        "schematic sch editor 原理图", "", MacIconId::Schematic,
        [aHost]() { aHost->SwitchToOrOpenPlayer(FRAME_SCH); }
    });
    items.push_back({
        "view.pcb", "视图切换", "切换到 PCB 编辑器",
        "pcb board layout editor 电路板", "", MacIconId::PcbBoard,
        [aHost]() { aHost->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR); }
    });

    // 3. Project I/O, Smart Import, Gerber/BOM/CPL Export
    items.push_back({
        "file.new", "工程管理", "新建 Lixteen EDA 工程",
        "new project create 新建 工程", "Ctrl+N", MacIconId::NewProject,
        [aHost]() { aHost->RunActiveEditorAction("kicad.Control.newProject"); }
    });
    items.push_back({
        "file.open", "工程管理", "打开本地 KiCad 工程 (.kicad_pro)",
        "open project load 打开 工程", "Ctrl+O", MacIconId::OpenFolder,
        [aHost]() { aHost->RunActiveEditorAction("kicad.Control.openProject"); }
    });
    items.push_back({
        "import.file", "智能导入", "一键智能识别导入外部设计文件...",
        "import altium easyeda orcad allegro pads eagle 导入 嘉立创", "", MacIconId::SmartImport,
        [aHost]() { aHost->PromptSmartImportFile(); }
    });
    items.push_back({
        "import.dir", "智能导入", "一键智能扫描并导入外部工程目录...",
        "import directory folder scan 目录 导入", "", MacIconId::SmartImport,
        [aHost]() { aHost->PromptSmartImportDirectory(); }
    });
    items.push_back({
        "file.save", "工程管理", "保存当前激活文档",
        "save 保存 文档", aHost->GetEffectiveShortcut("lixteen.save_active_doc"), MacIconId::Save,
        [aHost]() { aHost->RunActiveEditorAction("common.Control.save"); }
    });
    items.push_back({
        "fab.export", "生产制造", "一键导出 Gerber / 钻孔 / BOM / CPL 制板包...",
        "gerber drill bom cpl jlcpcb fab manufacturing 制板 贴片 嘉立创",
        aHost->GetEffectiveShortcut("lixteen.export_fab_package"), MacIconId::FabPackage,
        [aHost]() { aHost->PromptManufacturingExportDialog(); }
    });
    items.push_back({
        "export.altium", "生产制造", "一键导出 Altium Designer 工程 (.PrjPcb / .SchDoc / .PcbDoc)...",
        "altium ad prjpcb schdoc pcbdoc protel export convert 导出 转换 兼容",
        "", MacIconId::SmartImport,
        [aHost]() { aHost->PromptExportAltiumProject(); }
    });
    items.push_back({
        "report.export", "工程管理", "导出诊断与 AI 审查报告 (Markdown / JSON)...",
        "export report markdown json 报告 导出", "", MacIconId::Save,
        [aHost]() { aHost->PromptExportDiagnosticsReport(); }
    });

    // 4. ECO, Verification & AI Assistant
    items.push_back({
        "eco.update_pcb", "同步检查", "原理图 → PCB 同步与变更审查 (ECO)...",
        "eco update pcb sync review validate 更新 同步 审查 变更", aHost->GetEffectiveShortcut("lixteen.sync_sch_to_pcb"), MacIconId::SyncEco,
        [aHost]() { (void)aHost->OpenInteractiveEcoSyncDialog(true); }
    });
    items.push_back({
        "verify.erc_drc", "同步检查", "运行规则检查 (配置检查项 · DRC / ERC)...",
        "erc drc verify check 规则 检查", aHost->GetEffectiveShortcut("lixteen.run_erc_drc"), MacIconId::RuleCheck,
        [aHost]() {
            if (aHost->ActiveDocumentKind() == lixteen::workbench::DocumentKind::Schematic)
                aHost->OpenInteractiveErcDialog();
            else
                aHost->OpenInteractiveDrcDialog();
        }
    });
    items.push_back({
        "ai.review", "设计助手", "启动设计规范深度检查",
        "ai review audit design 审查 智能 检查", aHost->GetEffectiveShortcut("lixteen.ai_design_review"), MacIconId::AiSparkles,
        [aHost]() { aHost->TriggerAiDesignReview(); }
    });
    items.push_back({
        "ai.undo_batch", "设计助手", "撤销上一轮修改",
        "ai undo rollback batch 撤销 回滚", "", MacIconId::AiSparkles,
        [aHost]() { aHost->UndoLastAgentBatch(); }
    });
    items.push_back({
        "ai.settings", "设计助手", "配置模型接口、密钥与客户端联动...",
        "ai settings api key model endpoint antigravity 设置 模型", "", MacIconId::AiSparkles,
        [aHost]() { aHost->OpenAiSettingsDialog(0); }
    });
    items.push_back({
        "ai.key_vault", "设计助手", "模型 API 密钥管理（启用 / 禁用 / 更改 / 删除）...",
        "ai key vault manage disable enable delete 密钥 管理", "", MacIconId::CommandKey,
        [aHost]() { aHost->OpenAiSettingsDialog(1); }
    });
    items.push_back({
        "ai.link_desktop", "设计助手", "连接并打开本机 Antigravity 客户端",
        "antigravity desktop mcp launch link 桌面端 联动", "", MacIconId::OpenFolder,
        [aHost]() { (void)aHost->LaunchAndLinkAntigravityDesktop("", true); }
    });

    // 5. Schematic Authoring & PCB Layout Tools
    items.push_back({
        "sch.place_symbol", "原理图", "放置器件符号",
        "place symbol component 放置 器件 符号 sch",
        aHost->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawing.placeSymbol", "A"), MacIconId::PlaceComponent,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_SCH))
                aHost->RunActiveEditorAction("eeschema.InteractiveDrawing.placeSymbol");
        }
    });
    items.push_back({
        "sch.draw_wire", "原理图", "绘制电气连线",
        "wire draw net 连线 导线 sch",
        aHost->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawingLineWireBus.drawWires", "W"), MacIconId::DrawWire,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_SCH))
                aHost->RunActiveEditorAction("eeschema.InteractiveDrawingLineWireBus.drawWires");
        }
    });
    items.push_back({
        "sch.draw_bus", "原理图", "绘制多线总线 (Bus)",
        "bus draw 总线 sch",
        aHost->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawingLineWireBus.drawBuses", "B"), MacIconId::DrawBus,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_SCH))
                aHost->RunActiveEditorAction("eeschema.InteractiveDrawingLineWireBus.drawBuses");
        }
    });
    items.push_back({
        "sch.place_label", "原理图", "放置局部网络标号",
        "label net 网络 标签 标号 sch",
        aHost->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawing.placeLabel", "L"), MacIconId::NetLabel,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_SCH))
                aHost->RunActiveEditorAction("eeschema.InteractiveDrawing.placeLabel");
        }
    });
    items.push_back({
        "sch.place_global_label", "原理图", "放置跨页全局网络标签",
        "global label cross sheet 全局 标签 sch",
        aHost->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawing.placeGlobalLabel", "Ctrl+L"), MacIconId::NetLabel,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_SCH))
                aHost->RunActiveEditorAction("eeschema.InteractiveDrawing.placeGlobalLabel");
        }
    });
    items.push_back({
        "sch.place_power", "原理图", "放置电源 / 地端口符号",
        "power port gnd vcc 电源 sch",
        aHost->GetEffectiveKicadActionShortcut("eeschema.InteractiveDrawing.placePowerSymbol", "P"), MacIconId::PowerPort,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_SCH))
                aHost->RunActiveEditorAction("eeschema.InteractiveDrawing.placePowerSymbol");
        }
    });
    items.push_back({
        "sch.annotate", "原理图", "自动器件位号标注 (Annotate)",
        "annotate reference 位号 编号 sch",
        aHost->GetEffectiveKicadActionShortcut("eeschema.EditorControl.annotate", ""), MacIconId::Annotate,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_SCH))
                aHost->RunActiveEditorAction("eeschema.EditorControl.annotate");
        }
    });
    items.push_back({
        "net.global_find_project", "网络导航", "全局查找项目网络 (打开侧边栏)",
        "net global find search sidebar 网络 全局 查找 跨页 跳转 侧边栏 sch",
        aHost->GetEffectiveShortcut("lixteen.toggle_global_net_pane"), MacIconId::HighlightNet,
        [aHost]()
        {
            aHost->ShowGlobalNetSearchDialog("");
        }
    });

    items.push_back({
        "pcb.route", "PCB 布线", "单线推挤交互布线",
        "route track shove 布线 走线 pcb",
        aHost->GetEffectiveKicadActionShortcut("pcbnew.InteractiveRouter.SingleTrack", "X"), MacIconId::RouteTrack,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
                aHost->RunActiveEditorAction("pcbnew.InteractiveRouter.SingleTrack");
        }
    });
    items.push_back({
        "pcb.diffpair", "PCB 布线", "差分对交互布线",
        "diff pair differential route 差分 布线 pcb",
        aHost->GetEffectiveKicadActionShortcut("pcbnew.InteractiveRouter.DiffPair", "6"), MacIconId::DiffPair,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
                aHost->RunActiveEditorAction("pcbnew.InteractiveRouter.DiffPair");
        }
    });
    items.push_back({
        "pcb.tune", "PCB 布线", "单线蛇形等长调谐",
        "length tune meander 蛇形 等长 调谐 pcb",
        aHost->GetEffectiveKicadActionShortcut("pcbnew.LengthTuner.TuneSingleTrack", "7"), MacIconId::DiffPair,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
                aHost->RunActiveEditorAction("pcbnew.LengthTuner.TuneSingleTrack");
        }
    });
    items.push_back({
        "pcb.via", "PCB 布线", "放置独立过孔",
        "via 过孔 pcb",
        aHost->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.via", "Ctrl+Shift+X"), MacIconId::PlaceVia,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
                aHost->RunActiveEditorAction("pcbnew.InteractiveDrawing.via");
        }
    });
    items.push_back({
        "pcb.zone", "PCB 覆铜", "绘制动态覆铜区",
        "zone polygon pour copper 覆铜 铺铜 pcb",
        aHost->GetEffectiveKicadActionShortcut("pcbnew.InteractiveDrawing.zone", "Ctrl+Shift+Z"), MacIconId::CopperZone,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
                aHost->RunActiveEditorAction("pcbnew.InteractiveDrawing.zone");
        }
    });
    items.push_back({
        "pcb.fill_zones", "PCB 覆铜", "一键重新填充所有覆铜区",
        "fill zones pour 填充 重铺 pcb",
        aHost->GetEffectiveKicadActionShortcut("pcbnew.ZoneFiller.zoneFillAll", "B"), MacIconId::FillZone,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
                aHost->RunActiveEditorAction("pcbnew.ZoneFiller.zoneFillAll");
        }
    });
    items.push_back({
        "pcb.3d", "PCB 视图", "打开 3D 立体渲染预览",
        "3d viewer render 立体 预览 pcb",
        aHost->GetEffectiveKicadActionShortcut("common.Control.show3DViewer", "Alt+3"), MacIconId::View3D,
        [aHost]()
        {
            if (aHost->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
                aHost->RunActiveEditorAction("common.Control.show3DViewer");
        }
    });
    items.push_back({
        "sch.setup", "原理图规则", "原理图工程与电气规则设置 (Schematic Setup)...",
        "schematic setup erc rules netclass pin map 原理图 设置 电气规则", "", MacIconId::DesignRules,
        [aHost]() { aHost->OpenSchematicSetupDialog(); }
    });
    items.push_back({
        "sch.prefs", "原理图设置", "原理图编辑器专属偏好设置...",
        "schematic preferences options colors hotkeys 原理图 偏好 快捷键", "", MacIconId::SettingsGear,
        [aHost]() { aHost->OpenSchematicPreferencesDialog(); }
    });
    items.push_back({
        "sch.cvpcb", "原理图工具", "批量分配器件封装 (CvPcb)...",
        "cvpcb assign footprints 分配 封装 原理图", "", MacIconId::ChipIc,
        [aHost]() { aHost->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.assignFootprints"); }
    });
    items.push_back({
        "eco.reverse", "工程同步", "从 PCB 反向同步更新回原理图...",
        "reverse eco update schematic from pcb 反向 同步", "", MacIconId::SyncEco,
        [aHost]() { aHost->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.updateSchematicFromPCB"); }
    });
    items.push_back({
        "pcb.setup", "PCB 规则", "电路板叠层与设计规则设置...",
        "board setup rules stackup netclass 规则 叠层 pcb", "", MacIconId::DesignRules,
        [aHost]() { aHost->OpenBoardSetupDialog(); }
    });
    items.push_back({
        "pcb.prefs", "PCB 设置", "PCB 编辑器专属偏好设置...",
        "pcb preferences options colors origin hotkeys 偏好 快捷键", "", MacIconId::SettingsGear,
        [aHost]() { aHost->OpenPcbPreferencesDialog(); }
    });
    items.push_back({
        "wb.prefs", "全局设置", "工作台通用与全局偏好设置...",
        "workbench common preferences settings 通用 全局 设置 偏好", "", MacIconId::SettingsGear,
        [aHost]() { aHost->OpenWorkbenchCommonPreferencesDialog(); }
    });
    items.push_back({
        "settings.hotkeys", "全局设置", "自定义快捷键中心...",
        "hotkeys shortcuts customize keymap 快捷键 自定义 按键",
        aHost->GetEffectiveShortcut("lixteen.open_hotkeys_dialog"), MacIconId::CommandKey,
        [aHost]() { aHost->ShowShortcutsDialog(); }
    });
    items.push_back({
        "library.parts_db", "封装与器件库", "打开统一封装与元器件数据库中心 (分离浮动窗口 · 可连续放置)...",
        "footprint library database package lcsc mpn bom 封装库 元器件 数据库 选型 分离",
        aHost->GetEffectiveShortcut("lixteen.open_parts_db"), MacIconId::PcbBoard,
        [aHost]() { aHost->OpenPartsDatabaseDialog("parts"); }
    });
    items.push_back({
        "library.dock_sidebar", "封装与器件库", "固定元件库到侧栏 (与属性面板共用下方切换 · 可自由拖动)",
        "dock sidebar library properties continuous place 侧栏 固定 属性 元件库 连续放置",
        "", MacIconId::SidebarRight,
        [aHost]() { aHost->DockPartsLibraryToSidebar(); }
    });
    items.push_back({
        "library.ipc7351_wizard", "封装与器件库", "IPC-7351 参数化封装与 3D 模型建库向导...",
        "ipc7351 footprint wizard qfn bga sop step 3d 封装 向导 建库 焊盘",
        "", MacIconId::DesignRules,
        [aHost]() { (void)aHost->OpenIpcFootprintWizardDialog(); }
    });
    items.push_back({
        "library.symbol_table_wizard", "封装与器件库", "芯片快速制表建库向导 (CSV/剪贴板粘贴)...",
        "symbol wizard table csv paste pin group bom 符号 制表 建库 排脚",
        "", MacIconId::ChipIc,
        [aHost]() { (void)aHost->OpenSymbolTableWizardDialog(); }
    });
    items.push_back({
        "library.lcsc_import", "封装与器件库", "立创商城 / EasyEDA 一键导入 (符号 + 封装 + 3D + 实时行情)...",
        "lcsc easyeda import 3d symbol footprint stock price 立创 导入 3D 封装 库存 单价",
        "", MacIconId::SmartImport,
        [aHost]() { aHost->OpenLcscImportDialog(); }
    });
    items.push_back({
        "library.project_ingest", "封装与器件库", "工程器件与封装选择性入库 (缺失默认勾选/可选替换)...",
        "project ingest import library sync 工程 入库 导入 封装库 符号库",
        "", MacIconId::OpenFolder,
        [aHost]() { aHost->OpenProjectLibraryIngestDialog(); }
    });
    items.push_back({
        "library.ai_datasheet_builder", "封装与器件库", "AI 规格书识别建库与 3D 封装自动生成...",
        "ai datasheet pdf build symbol footprint 3d step 规格书 AI 建库 3D 生成",
        "", MacIconId::AiSparkles,
        [aHost]() { aHost->OpenDatasheetAiDialog(); }
    });
    items.push_back({
        "library.param_manager", "原理图设计", "原理图器件参数批量更新与精准 BOM 核验...",
        "schematic parameter update bom lcsc footprint 原理图 器件 参数 批量更新 封装 物料",
        aHost->GetEffectiveShortcut("lixteen.open_param_manager"), MacIconId::RuleCheck,
        [aHost]() { aHost->OpenPartsDatabaseDialog("params"); }
    });
    items.push_back({
        "sch.force_rematch_value_fp", "原理图效率", "按 Value+封装 一键重匹配库信息 (修复复制改值旧料号)",
        "rematch sync value footprint copy stale lcsc mpn bom 复制 重匹配 同步 库信息",
        "", MacIconId::AiSparkles,
        [aHost]() { (void)aHost->ForceRematchActiveSchematicByValueAndFootprint(false); }
    });
    items.push_back({
        "sch.toggle_hd_density", "原理图效率", "选中器件一键切换标准 / 高密 (_HD) 封装 (BOM 自动合并)",
        "high density hd ipc-l compact footprint toggle 高密 封装 切换 焊盘",
        "", MacIconId::PcbBoard,
        [aHost]() { (void)aHost->ToggleSelectedSchematicFootprintDensity(); }
    });
    items.push_back({
        "sch.quick_swap_part", "原理图效率", "快速换封装与 LCSC 料号 (原位修改零断线)...",
        "quick swap footprint lcsc mpn package 替换 封装 料号 原理图",
        aHost->GetEffectiveShortcut("lixteen.sch.quick_swap_part"), MacIconId::PartsDb,
        [aHost]() { aHost->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenQuickSwapPart", true); }
    });
    items.push_back({
        "sch.auto_pin_stubs", "原理图效率", "一键连续引线与自动增量网络标号 (D0..D7 / AUTO)",
        "auto pin stubs wire label fanout bus 连续 引线 标号 增量 原理图",
        aHost->GetEffectiveShortcut("lixteen.sch.auto_pin_stubs"), MacIconId::NetLabel,
        [aHost]() { aHost->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenAutoPinStubs", true); }
    });
    items.push_back({
        "sch.custom_pin_stubs", "原理图效率", "自定义连续引线 / 总线汇总标号向导...",
        "custom pin stubs bus pattern d0 pa0 总线 连续 引线 标号 向导",
        aHost->GetEffectiveShortcut("lixteen.sch.custom_pin_stubs"), MacIconId::DrawBus,
        [aHost]() { aHost->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenCustomPinStubs", true); }
    });
    items.push_back({
        "sch.distribute_h", "原理图效率", "横向等距分布选中器件 (50 mil 格点吸附)",
        "distribute horizontal align grid 等距 分布 横向 对齐 原理图",
        aHost->GetEffectiveShortcut("lixteen.sch.distribute_h"), MacIconId::GridUnit,
        [aHost]() { aHost->RunEditorAction(FRAME_SCH, "eeschema.Align.distributeHorizontally", true); }
    });
    items.push_back({
        "sch.distribute_v", "原理图效率", "纵向等距分布选中器件 (50 mil 格点吸附)",
        "distribute vertical align grid 等距 分布 纵向 对齐 原理图",
        aHost->GetEffectiveShortcut("lixteen.sch.distribute_v"), MacIconId::GridUnit,
        [aHost]() { aHost->RunEditorAction(FRAME_SCH, "eeschema.Align.distributeVertically", true); }
    });
    items.push_back({
        "pcb.fanout_footprint", "PCB 效率", "一键扇出封装 (BGA/QFN + 电源地过孔与散热孔阵)",
        "fanout bga qfn lqfp via power gnd thermal 扇出 过孔 电源 地 pcb",
        aHost->GetEffectiveShortcut("lixteen.pcb.fanout_footprint"), MacIconId::PlaceVia,
        [aHost]() { aHost->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenFanoutFootprint", true); }
    });
    items.push_back({
        "pcb.zone_refill_region", "PCB 效率", "局部重灌选区铜皮 (不重算整板)",
        "zone refill region local copper pour 局部 重灌 铺铜 覆铜 pcb",
        aHost->GetEffectiveShortcut("lixteen.pcb.zone_refill_region"), MacIconId::FillZone,
        [aHost]() { aHost->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.lixteenZoneRefillRegion", true); }
    });
    items.push_back({
        "pcb.zone_clear_region", "PCB 效率", "局部清除选区铜皮",
        "zone clear unfill region local 局部 清除 隐藏 覆铜 pcb",
        aHost->GetEffectiveShortcut("lixteen.pcb.zone_clear_region"), MacIconId::HighContrast,
        [aHost]() { aHost->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.lixteenZoneClearRegion", true); }
    });
    items.push_back({
        "pcb.dxf_outline_origin", "PCB 效率", "非正交 DXF 板框导入与高精度原点定位...",
        "dxf outline edge cuts origin anchor align non-orthogonal 板框 原点 导入 pcb",
        aHost->GetEffectiveShortcut("lixteen.pcb.dxf_outline_origin"), MacIconId::GraphicShapes,
        [aHost]() { aHost->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.lixteenDxfOutlineOrigin", true); }
    });
    items.push_back({
        "tools.engineering_calculator", "工程计算与仿真", "打开 Lixteen 硬件工程计算器工作室 (RC/晶振/分压/滤波/DCDC/阻抗)...",
        "calculator rc delay crystal divider parallel lc filter pi bandpass dcdc fb impedance trace current 计算器 晶振 分压 并联 滤波 带通 阻抗 载流",
        "", MacIconId::DesignRules,
        [aHost]() { aHost->OpenEngineeringCalculatorDialog("rc_delay"); }
    });
    items.push_back({
        "tools.unit_converter", "工程计算与仿真", "打开工程单位换算 (mm ⇄ mil / dBm ⇄ mW / 波长)...",
        "unit converter mil mm inch oz dbm mw wavelength 单位 换算 密耳 毫米 铜厚",
        "", MacIconId::MeasureRuler,
        [aHost]() { aHost->OpenEngineeringCalculatorDialog("unit_converter"); }
    });
    items.push_back({
        "tools.multiphysics_sim", "工程计算与仿真", "打开多物理场仿真工作室 (SI / PI / 3D热 / RF FDTD)...",
        "simulation si pi thermal rf fdtd s-parameter eye diagram 仿真 眼图 压降 热分析 天线",
        "", MacIconId::HighlightNet,
        [aHost]() { aHost->OpenMultiphysicsSimDialog(0); }
    });

    // 6. Panels, Appearance & Preferences
    items.push_back({
        "panel.tree", "面板布局", "展开 / 收起左侧工程导航树",
        "project tree sidebar left 工程树 侧边栏", "", MacIconId::SidebarLeft,
        [aHost]() { aHost->ToggleProjectTreePane(); }
    });
    items.push_back({
        "panel.agent", "面板布局", "展开 / 收起右侧 AI 设计助手",
        "ai agent chat right 助手 对话", aHost->GetEffectiveShortcut("lixteen.toggle_ai_pane"), MacIconId::SidebarRight,
        [aHost]() { aHost->ToggleAgentPane(); }
    });
    items.push_back({
        "panel.check_inspector", "面板布局", "打开 / 收起规则与 AI 检查侧边栏",
        "erc drc ai check inspector sidebar 规则 检查 侧边栏 分组",
        aHost->GetEffectiveShortcut("lixteen.toggle_check_inspector_pane"), MacIconId::RuleCheck,
        [aHost]() { aHost->ToggleCheckInspectorPane(); }
    });
    items.push_back({
        "panel.reset_layout", "面板布局", "恢复默认工作台面板布局",
        "reset layout dock sidebar default 布局 恢复 默认 停靠 面板",
        "", MacIconId::SplitScreen,
        [aHost]() { aHost->ResetWorkbenchLayoutToDefault(); }
    });
    items.push_back({
        "panel.properties", "面板布局", "展开 / 收起当前编辑器属性检查器",
        "properties inspector right 属性 检查器", "", MacIconId::Properties,
        [aHost]() { aHost->ToggleActivePropertiesPane(); }
    });
    items.push_back({
        "panel.layers", "面板布局", "展开 / 收起 PCB 图层与外观面板",
        "layers appearance panel 图层 外观", "", MacIconId::LayersStack,
        [aHost]() { aHost->ToggleActiveLayersPane(); }
    });
    items.push_back({
        "panel.filter", "面板布局", "展开 / 收起对象选择筛选器面板",
        "selection filter panel 筛选 过滤", "", MacIconId::FilterFunnel,
        [aHost]() { aHost->ToggleActiveSelectionFilter(); }
    });
    items.push_back({
        "theme.light", "外观主题", "切换到 亮色 主题",
        "light clear theme appearance 亮色 浅色 日间 白天 主题", "", MacIconId::Appearance,
        [aHost]() { aHost->SetWorkbenchThemeMode(LIXTEEN_THEME_MODE::LIGHT); }
    });
    items.push_back({
        "theme.dark", "外观主题", "切换到 暗色 主题",
        "dark theme appearance 暗色 夜间 主题", "", MacIconId::Appearance,
        [aHost]() { aHost->SetWorkbenchThemeMode(LIXTEEN_THEME_MODE::DARK); }
    });
    items.push_back({
        "theme.eyecare", "外观主题", "切换到 护眼 主题",
        "eyecare sage mist anti fatigue green theme appearance 护眼 青灰 低疲劳 主题", "", MacIconId::Appearance,
        [aHost]() { aHost->SetWorkbenchThemeMode(LIXTEEN_THEME_MODE::EYECARE); }
    });
    items.push_back({
        "theme.cycle", "外观主题", "循环切换主题 (亮色 / 暗色 / 护眼)",
        "cycle theme appearance 循环 切换 主题", aHost->GetEffectiveShortcut("lixteen.toggle_theme"), MacIconId::Appearance,
        [aHost]() { aHost->CycleWorkbenchThemeMode(); }
    });
    items.push_back({
        "ui.font.slider", "界面字号", "无级调节界面字号 (9–14pt 滑动条 · 按分辨率自适应默认)",
        "ui font size slider 字体 字号 滑动条 进度条 无级 调节 分辨率", "", MacIconId::TextLabel,
        [aHost]() { aHost->OpenAppearanceMenu(); }
    });
    items.push_back({
        "ui.font.increase", "界面字号", "增大界面字号 (+0.5pt · 最大 14pt)",
        "ui font size larger bigger zoom in 字体 字号 增大 放大", "", MacIconId::TextLabel,
        [aHost]() { aHost->SetUiFontPt(aHost->GetUiFontPt() + 0.5, true); }
    });
    items.push_back({
        "ui.font.decrease", "界面字号", "减小界面字号 (-0.5pt · 最小 9pt)",
        "ui font size smaller zoom out 字体 字号 减小 缩小", "", MacIconId::TextLabel,
        [aHost]() { aHost->SetUiFontPt(aHost->GetUiFontPt() - 0.5, true); }
    });
    items.push_back({
        "ui.font.reset", "界面字号", "恢复默认界面字号 (4K 11.5pt / 2K 11pt / 1080p 10.5pt)",
        "ui font size default reset 字体 字号 恢复默认 默认 分辨率", "", MacIconId::TextLabel,
        [aHost]() { aHost->ResetUiFontPt(); }
    });
    items.push_back({
        "view.split_sch_pcb", "分屏对照", "开启原理图 ⇄ PCB 左右对照分屏",
        "split dual schematic pcb horizontal 分屏 对照 左右 并排",
        aHost->GetEffectiveShortcut("lixteen.toggle_split_view"), MacIconId::SplitScreen,
        [aHost]() { aHost->SetSplitMode(WorkbenchSplitMode::SchPcbHorizontal); }
    });
    items.push_back({
        "view.split_sch_pcb_vert", "分屏对照", "开启原理图 ⇅ PCB 上下对照分屏",
        "split schematic pcb vertical 上下 分屏 对照", "", MacIconId::SplitScreen,
        [aHost]() { aHost->SetSplitMode(WorkbenchSplitMode::SchPcbVertical); }
    });
    items.push_back({
        "view.split_dual_sch", "分屏对照", "开启双原理图图纸同屏对比 (跨页 / 跨项目)",
        "split dual schematic compare 双原理图 对比 分屏 跨页", "", MacIconId::SplitScreen,
        [aHost]() { aHost->SetSplitMode(WorkbenchSplitMode::DualSchematic); }
    });
    items.push_back({
        "view.split_triple", "分屏对照", "开启双原理图 + PCB 三联全景工作台",
        "split triple schematic pcb 三联 全景 分屏", "", MacIconId::SplitScreen,
        [aHost]() { aHost->SetSplitMode(WorkbenchSplitMode::TripleSchSchPcb); }
    });
    items.push_back({
        "view.split_single", "分屏对照", "退出分屏，恢复单视图全屏编辑",
        "single view unsplit exit split 单视图 全屏 退出 分屏", "", MacIconId::SplitScreen,
        [aHost]() { aHost->SetSplitMode(WorkbenchSplitMode::Single); }
    });
    items.push_back({
        "pref.compact_toolbars", "外观主题", "切换精简现代工具栏 vs 经典全量工具栏",
        "compact toolbar tool dock 精简 工具栏 布局", "", MacIconId::Properties,
        [aHost]() { aHost->SetCompactToolbars(!aHost->GetUiPreferences().compact_toolbars); }
    });
    items.push_back({
        "pref.cross_probe", "交互设置", "切换原理图 ⇄ PCB 交叉高亮定位联动",
        "cross probe sync highlight 交叉 联动", "", MacIconId::CrossProbe,
        [aHost]() { aHost->SetCrossProbingEnabled(!aHost->GetUiPreferences().cross_probing_enabled); }
    });
    items.push_back({
        "pref.quick_bar", "交互设置", "显示 / 隐藏原理图高频基础器件快捷条",
        "quick parts bar 快捷器件 放置条", "", MacIconId::PlaceComponent,
        [aHost]() { aHost->SetShowQuickPartsBar(!aHost->GetUiPreferences().show_quick_parts_bar); }
    });
    items.push_back({
        "pref.fp_badge", "交互设置", "开启 / 关闭原理图封装角标 ([0603])",
        "footprint badge 封装 角标", "", MacIconId::PlaceComponent,
        [aHost]() { aHost->SetShowFootprintBadge(!aHost->GetUiPreferences().show_footprint_badge); }
    });
    items.push_back({
        "help.center", "帮助指南", "打开帮助中心与交互教程 (F1)...",
        "help center guide manual tutorial demo quickstart 帮助 教程 指南 演示 上手 快捷键",
        aHost->GetEffectiveShortcut("lixteen.open_help_center"), MacIconId::HomeWelcome,
        [aHost]() { aHost->ShowHelpCenterDialog("quickstart"); }
    });
    items.push_back({
        "help.shortcuts", "帮助指南", "打开快捷键速查与自定义中心...",
        "help shortcuts keymap ad 快捷键 帮助 自定义",
        aHost->GetEffectiveShortcut("lixteen.open_hotkeys_dialog"), MacIconId::CommandKey,
        [aHost]() { aHost->ShowShortcutsDialog(); }
    });
    items.push_back({
        "help.check_updates", "帮助指南", "检查软件更新...",
        "help update upgrade version 检查 更新 升级 版本",
        "", MacIconId::Refresh,
        [aHost]() { aHost->ShowUpdateDialog(true); }
    });

    // 6.5. Data-driven dynamic commands registered in contracts::CommandRegistry
    {
        std::unordered_set<std::string> existingIds;
        existingIds.reserve(items.size() + 32);
        for (const auto& it : items)
        {
            existingIds.insert(it.id);
        }

        int docIdx = 0;
        const auto activeKind = aHost->ActiveDocumentKind();
        if (activeKind == lixteen::workbench::DocumentKind::Schematic)
        {
            docIdx = 1;
        }
        else if (activeKind == lixteen::workbench::DocumentKind::Pcb)
        {
            docIdx = 2;
        }

        lixteen::contracts::CommandExecutionContext uiCtx;
        uiCtx.active_doc_kind = docIdx;
        uiCtx.host_opaque     = aHost;

        auto menuGroupBadge = [](std::string_view aGroup) -> std::string
        {
            if (aGroup == "File") return "文件操作";
            if (aGroup == "Edit") return "编辑操作";
            if (aGroup == "View") return "视图布局";
            if (aGroup == "Design") return "设计工程";
            if (aGroup == "Tools") return "扩展工具";
            if (aGroup == "Settings") return "系统设置";
            if (aGroup == "Help") return "帮助指南";
            return "工作台命令";
        };

        auto menuGroupIcon = [](std::string_view aGroup) -> MacIconId
        {
            if (aGroup == "File") return MacIconId::DocumentSheet;
            if (aGroup == "View") return MacIconId::SplitScreen;
            if (aGroup == "Design") return MacIconId::PcbBoard;
            if (aGroup == "Settings") return MacIconId::SettingsGear;
            if (aGroup == "Help") return MacIconId::CommandKey;
            return MacIconId::Properties;
        };

        auto& registry = aHost->CommandRegistry();
        for (const auto& entry : registry.ListForDocument(docIdx))
        {
            if (entry.spec.id.empty() || entry.spec.label.empty())
            {
                continue;
            }
            if (existingIds.contains(entry.spec.id))
            {
                continue;
            }
            if (const auto ui = registry.QueryUiById(entry.spec.id, uiCtx);
                ui.has_value() && !ui->enabled)
            {
                continue;
            }

            std::string kw = entry.spec.id + " " + entry.spec.menu_group + " " + entry.spec.label;
            if (!entry.spec.tooltip.empty())
            {
                kw += " " + entry.spec.tooltip;
            }
            if (!entry.spec.keywords.empty())
            {
                kw += " " + entry.spec.keywords;
            }

            SpotlightCommandItem dynItem;
            dynItem.id       = entry.spec.id;
            dynItem.category = menuGroupBadge(entry.spec.menu_group);
            dynItem.title    = entry.spec.label;
            dynItem.subtitle = entry.spec.tooltip;
            dynItem.keywords = std::move(kw);
            dynItem.shortcut = ResolveDynamicCommandShortcut(entry.spec, aHost);
            dynItem.icon     = menuGroupIcon(entry.spec.menu_group);
            dynItem.kind_cat = QuickFindCategory::Command;
            const std::string cmdId = entry.spec.id;
            dynItem.execute = [aHost, cmdId]()
            {
                (void)DispatchDynamicCommandById(
                    cmdId, aHost, aHost->CommandRegistry(), aHost->EventBus());
            };
            existingIds.insert(cmdId);
            items.push_back(std::move(dynItem));
        }
    }

    // 7. Quick-place categorized schematic components directly from Spotlight
    for (const auto& preset : LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartPresets())
    {
        MacIconId ic = MacIconId::QuickPassive;
        std::string catBadge = "快捷器件 · 基础";
        if (preset.category == "mos")
        {
            ic       = MacIconId::MosTransistor;
            catBadge = "快捷器件 · MOS";
        }
        else if (preset.category == "ic")
        {
            ic       = MacIconId::ChipIc;
            catBadge = "快捷器件 · IC";
        }
        else if (preset.category == "power")
        {
            ic       = (preset.id == "GND" || preset.id == "AGND") ? MacIconId::QuickGround : MacIconId::QuickPower;
            catBadge = "快捷器件 · 电源";
        }
        else if (preset.category == "connector")
        {
            ic       = MacIconId::QuickConnector;
            catBadge = "快捷器件 · 接口";
        }
        else if (preset.id == "D" || preset.id == "LED" || preset.id == "TVS")
        {
            ic = MacIconId::QuickSemicon;
        }

        const std::string pid       = preset.id;
        const std::string titleText = preset.menu_label.empty()
                                          ? ("快捷放置：" + preset.label)
                                          : ("快捷放置：" + preset.menu_label);
        items.push_back({
            "quick." + pid,
            catBadge,
            titleText,
            "quick place part component symbol 放置 " + preset.category + " " + preset.id + " " +
                preset.label + " " + preset.menu_label + " " + preset.lib_id + " " + preset.value + " " +
                preset.footprint + " " + preset.tooltip,
            "",
            ic,
            [aHost, pid]() { aHost->TriggerQuickPlaceSchematicPart(pid, false); }
        });
    }

    return items;
}

std::vector<SpotlightCommandItem> FilterQuickFindItems(
    const std::vector<SpotlightCommandItem>& aAll,
    std::string_view aQueryUtf8,
    QuickFindCategory aCategory)
{
    const std::vector<std::string> tokens = SplitQueryTokens(aQueryUtf8);

    struct Scored
    {
        int                  score = 0;
        size_t               index = 0;
        SpotlightCommandItem item;
    };
    std::vector<Scored> ranked;
    ranked.reserve(aAll.size());

    for (size_t i = 0; i < aAll.size(); ++i)
    {
        const auto& item = aAll[i];
        if (aCategory != QuickFindCategory::All && item.kind_cat != aCategory)
        {
            continue;
        }
        // Keep empty All list uncluttered by excluding fine-grained pin items until user types or picks 引脚
        if (aCategory == QuickFindCategory::All && tokens.empty() &&
            item.kind_cat == QuickFindCategory::Pin)
        {
            continue;
        }
        const int sc = ScoreSpotlightItem(item, tokens);
        if (sc >= 0)
        {
            ranked.push_back({sc, i, item});
        }
    }

    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const Scored& a, const Scored& b)
                     {
                         if (a.score != b.score)
                         {
                             return a.score > b.score;
                         }
                         return a.index < b.index;
                     });

    std::vector<SpotlightCommandItem> out;
    out.reserve(ranked.size());
    for (auto& r : ranked)
    {
        out.push_back(std::move(r.item));
    }
    return out;
}

std::vector<SpotlightCommandItem> FilterSpotlightCommands(
    const std::vector<SpotlightCommandItem>& aAll,
    std::string_view aQueryUtf8)
{
    return FilterQuickFindItems(aAll, aQueryUtf8, QuickFindCategory::All);
}

bool VerifyQuickFindDesignSearch(LIXTEEN_WORKBENCH_HOST* aHost, std::string* aOutDiag)
{
    const auto all       = BuildSpotlightCommandCatalog(aHost);
    const auto compHits  = FilterQuickFindItems(all, "R1", QuickFindCategory::Component);
    const auto netHits   = FilterQuickFindItems(all, "SIG_M63", QuickFindCategory::Net);
    const auto pinHits   = FilterQuickFindItems(all, "R1", QuickFindCategory::Pin);
    const auto sheetHits = FilterQuickFindItems(all, "", QuickFindCategory::Sheet);
    const auto cmdHits   = FilterQuickFindItems(all, "gerber", QuickFindCategory::Command);

    const bool ok = !compHits.empty() && !netHits.empty() &&
                    !pinHits.empty() && !sheetHits.empty() && !cmdHits.empty();
    if (aOutDiag)
    {
        *aOutDiag = "all=" + std::to_string(all.size()) +
                    ", comp=" + std::to_string(compHits.size()) +
                    ", net=" + std::to_string(netHits.size()) +
                    ", pin=" + std::to_string(pinHits.size()) +
                    ", sheet=" + std::to_string(sheetHits.size()) +
                    ", cmd=" + std::to_string(cmdHits.size());
    }
    return ok;
}

bool VerifySpotlightCommandCatalog(LIXTEEN_WORKBENCH_HOST* aHost, std::string* aOutDiag)
{
    const auto all = BuildSpotlightCommandCatalog(aHost);
    if (all.size() < 40)
    {
        if (aOutDiag)
        {
            *aOutDiag = "catalog_too_small=" + std::to_string(all.size());
        }
        return false;
    }

    const auto gerberHits = FilterSpotlightCommands(all, "gerber jlc");
    const auto ercHits    = FilterSpotlightCommands(all, "erc drc");
    const auto gndHits    = FilterSpotlightCommands(all, "gnd");
    const auto darkHits   = FilterSpotlightCommands(all, "dark theme");
    const auto mosHits    = FilterSpotlightCommands(all, "mos ao3400");
    const auto ldoHits    = FilterSpotlightCommands(all, "ldo ams1117");

    const bool ok = !gerberHits.empty() && !ercHits.empty() &&
                    !gndHits.empty() && !darkHits.empty() &&
                    !mosHits.empty() && !ldoHits.empty();
    if (aOutDiag)
    {
        *aOutDiag = "catalog=" + std::to_string(all.size()) +
                    ", gerber_hits=" + std::to_string(gerberHits.size()) +
                    ", erc_hits=" + std::to_string(ercHits.size()) +
                    ", gnd_hits=" + std::to_string(gndHits.size()) +
                    ", mos_hits=" + std::to_string(mosHits.size()) +
                    ", ldo_hits=" + std::to_string(ldoHits.size()) +
                    ", dark_hits=" + std::to_string(darkHits.size());
    }
    return ok;
}

void ShowMacCommandPaletteModal(wxWindow* aParent,
                                LIXTEEN_WORKBENCH_HOST* aHost)
{
    ShowMacQuickFindModal(aParent, aHost, QuickFindCategory::All, {});
}

void ShowMacQuickFindModal(wxWindow* aParent,
                           LIXTEEN_WORKBENCH_HOST* aHost,
                           QuickFindCategory aInitialCategory,
                           const std::string& aInitialQuery)
{
    if (!aHost)
    {
        return;
    }

    const bool            dark = aHost->IsDarkWorkbenchTheme();
    const MacThemePalette pal  = GetMacPalette(dark);

    wxDialog dlg(aParent, wxID_ANY, wxString::FromUTF8("快捷查找与定位"),
                 wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    dlg.SetName(wxS("LixteenCustomStyledDialog"));
    dlg.SetBackgroundColour(pal.hairline);

    const std::vector<SpotlightCommandItem> allItems = BuildSpotlightCommandCatalog(aHost);
    QuickFindCategory                       activeCategory = aInitialCategory;
    std::vector<SpotlightCommandItem>       filtered =
        FilterQuickFindItems(allItems, aInitialQuery, activeCategory);

    // 1-px outer hairline wrapper
    auto* frameWrap = new wxPanel(&dlg, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    frameWrap->SetBackgroundColour(pal.surfaceBg);

    auto* wrapSizer = new wxBoxSizer(wxVERTICAL);

    // Search header
    auto* headerPanel = new SpotlightSearchHeaderPanel(frameWrap, dark);
    headerPanel->SetMinSize(wxSize(-1, dlg.FromDIP(46)));
    auto* searchCtrl = new wxTextCtrl(headerPanel, wxID_ANY, wxString::FromUTF8(aInitialQuery),
                                      wxDefaultPosition, wxDefaultSize,
                                      wxTE_PROCESS_ENTER | wxBORDER_NONE);
    searchCtrl->SetBackgroundColour(pal.chromeBg);
    searchCtrl->SetForegroundColour(pal.textPrimary);
    LixteenSetWindowFontRole(searchCtrl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_NORMAL);
    searchCtrl->SetHint(wxString::FromUTF8("输入位号(U1/R12)、网络(VCC_3V3)、引脚、图纸或命令..."));
    if (!aInitialQuery.empty())
    {
        searchCtrl->SelectAll();
    }

    auto* hdrSizer = new wxBoxSizer(wxHORIZONTAL);
    hdrSizer->AddSpacer(dlg.FromDIP(42));
    hdrSizer->Add(searchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, dlg.FromDIP(8));
    hdrSizer->AddSpacer(dlg.FromDIP(64));
    headerPanel->SetSizer(hdrSizer);
    wrapSizer->Add(headerPanel, 0, wxEXPAND);

    SpotlightCategoryBar* categoryBar = nullptr;
    SpotlightResultsList* listCtrl    = nullptr;
    SpotlightFooterPanel* footer      = nullptr;

    auto refreshQuery = [&](const wxString& aTxt)
    {
        const auto utf8 = aTxt.ToUTF8();
        const std::string_view qView(utf8.data() ? utf8.data() : "", utf8.length());
        const auto allQ = FilterQuickFindItems(allItems, qView, QuickFindCategory::All);
        if (activeCategory == QuickFindCategory::All)
        {
            filtered = allQ;
        }
        else
        {
            filtered.clear();
            filtered.reserve(allQ.size());
            for (const auto& it : allQ)
            {
                if (it.kind_cat == activeCategory)
                {
                    filtered.push_back(it);
                }
            }
        }

        // Live Precision Move Command recognition (AD mx/my/m/xy/r + Allegro ix/iy/x/ixy/ph/pv)
        {
            std::string qStr(qView);
            const auto a = qStr.find_first_not_of(" \t\r\n");
            if (a != std::string::npos)
            {
                const auto b = qStr.find_last_not_of(" \t\r\n");
                qStr = qStr.substr(a, b - a + 1);
            }
            else
            {
                qStr.clear();
            }
            std::string firstTok;
            const auto sp = qStr.find_first_of(" \t,;");
            if (sp != std::string::npos)
            {
                firstTok = ToLowerAscii(qStr.substr(0, sp));
            }
            if (!firstTok.empty() &&
                (firstTok == "mx" || firstTok == "my" || firstTok == "ix" || firstTok == "iy" ||
                 firstTok == "m" || firstTok == "ixy" || firstTok == "x" || firstTok == "xy" ||
                 firstTok == "r" || firstTok == "rot" || firstTok == "ph" || firstTok == "pv"))
            {
                SpotlightCommandItem cmdItem;
                cmdItem.id       = "pcb.quick_move_cmd";
                cmdItem.category = "精准坐标移动指令";
                cmdItem.title    = "执行坐标移动指令: " + qStr;
                cmdItem.keywords = qStr;
                cmdItem.shortcut = "Enter";
                cmdItem.icon     = MacIconId::CrossProbe;
                cmdItem.kind_cat = QuickFindCategory::Command;
                cmdItem.execute  = [aHost, cmdStr = qStr]()
                {
                    if (!aHost) return;
                    KIWAY_PLAYER* pl = aHost->ActivePlayer();
                    if (pl && pl->GetFrameType() == FRAME_PCB_EDITOR)
                    {
                        std::string err;
                        aHost->ApplyActiveInspectorPropJson(
                            pl, nlohmann::json{{"target", "move_cmd"}, {"cmd", cmdStr}}, &err);
                    }
                };
                filtered.insert(filtered.begin(), std::move(cmdItem));
            }
        }

        if (categoryBar)
        {
            int compN = 0, netN = 0, pinN = 0, sheetN = 0, cmdN = 0;
            for (const auto& it : allQ)
            {
                switch (it.kind_cat)
                {
                case QuickFindCategory::Component: ++compN; break;
                case QuickFindCategory::Net:       ++netN; break;
                case QuickFindCategory::Pin:       ++pinN; break;
                case QuickFindCategory::Sheet:     ++sheetN; break;
                case QuickFindCategory::Command:   ++cmdN; break;
                case QuickFindCategory::All:       break;
                }
            }
            categoryBar->SetCounts(static_cast<int>(allQ.size()), compN, netN, pinN, sheetN, cmdN);
        }
        listCtrl->SetItemCount(filtered.size());
        listCtrl->SetHoveredRow(-1, 0);
        if (!filtered.empty())
        {
            listCtrl->SetSelection(0);
            listCtrl->ScrollToRow(0);
        }
        else
        {
            listCtrl->SetSelection(wxNOT_FOUND);
        }
        footer->SetMatchCount(static_cast<int>(filtered.size()));
        listCtrl->Refresh();
    };

    // Category filter pill strip
    categoryBar = new SpotlightCategoryBar(
        frameWrap, dark, activeCategory,
        [&](QuickFindCategory aCat)
        {
            activeCategory = aCat;
            refreshQuery(searchCtrl->GetValue());
            searchCtrl->SetFocus();
        });
    categoryBar->SetMinSize(wxSize(-1, dlg.FromDIP(32)));
    wrapSizer->Add(categoryBar, 0, wxEXPAND);

    // Filtered results list
    listCtrl = new SpotlightResultsList(frameWrap, dark, &filtered);
    listCtrl->SetItemCount(filtered.size());
    if (!filtered.empty())
    {
        listCtrl->SetSelection(0);
    }
    wrapSizer->Add(listCtrl, 1, wxEXPAND | wxTOP | wxBOTTOM, dlg.FromDIP(4));

    // Footer bar
    footer = new SpotlightFooterPanel(frameWrap, dark);
    footer->SetMinSize(wxSize(-1, dlg.FromDIP(28)));
    footer->SetMatchCount(static_cast<int>(filtered.size()));
    wrapSizer->Add(footer, 0, wxEXPAND);

    refreshQuery(searchCtrl->GetValue());

    frameWrap->SetSizer(wrapSizer);

    auto* dlgSizer = new wxBoxSizer(wxVERTICAL);
    dlgSizer->Add(frameWrap, 1, wxEXPAND | wxALL, 1);
    dlg.SetSizer(dlgSizer);
    SyncWindowSubtreeExplorerTheme(&dlg, dark);
    dlg.SetSize(dlg.FromDIP(wxSize(700, 480)));

    if (aParent)
    {
        const wxRect prc = aParent->GetScreenRect();
        const wxSize dsz = dlg.GetSize();
        const int    px  = prc.x + (prc.width - dsz.x) / 2;
        const int    py  = prc.y + std::max(dlg.FromDIP(64), prc.height / 8);
        dlg.SetPosition(wxPoint(px, py));
    }
    else
    {
        dlg.CentreOnParent();
    }

    int chosenIndex      = -1;
    int chosenActionMode = 0;  // 0: default execute, 1: execute_sch, 2: execute_pcb

    auto commitSelection = [&](int aActionMode = 0)
    {
        const int sel = listCtrl->GetSelection();
        if (sel >= 0 && static_cast<size_t>(sel) < filtered.size())
        {
            chosenIndex      = sel;
            chosenActionMode = aActionMode;
            dlg.EndModal(wxID_OK);
        }
    };

    searchCtrl->Bind(wxEVT_TEXT, [&](wxCommandEvent&)
    {
        refreshQuery(searchCtrl->GetValue());
    });
    searchCtrl->Bind(wxEVT_TEXT_ENTER, [&](wxCommandEvent&)
    {
        commitSelection(0);
    });

    listCtrl->Bind(wxEVT_LISTBOX_DCLICK, [&](wxCommandEvent&)
    {
        commitSelection(0);
    });
    listCtrl->Bind(wxEVT_LEFT_UP, [&](wxMouseEvent& aEvt)
    {
        const int row = listCtrl->VirtualHitTest(aEvt.GetPosition().y);
        if (row != wxNOT_FOUND && static_cast<size_t>(row) < filtered.size())
        {
            const int zone = listCtrl->HitActionZone(aEvt.GetPosition(), row);
            listCtrl->SetSelection(row);
            commitSelection(zone);
            return;
        }
        aEvt.Skip();
    });
    listCtrl->Bind(wxEVT_MOTION, [&](wxMouseEvent& aEvt)
    {
        const int row  = listCtrl->VirtualHitTest(aEvt.GetPosition().y);
        const int zone = (row != wxNOT_FOUND) ? listCtrl->HitActionZone(aEvt.GetPosition(), row) : 0;
        listCtrl->SetHoveredRow(row, zone);
        aEvt.Skip();
    });
    listCtrl->Bind(wxEVT_LEAVE_WINDOW, [&](wxMouseEvent&)
    {
        listCtrl->SetHoveredRow(-1, 0);
    });

    dlg.Bind(wxEVT_CHAR_HOOK, [&](wxKeyEvent& aEvt)
    {
        const int code = aEvt.GetKeyCode();
        if (code == WXK_ESCAPE)
        {
            dlg.EndModal(wxID_CANCEL);
            return;
        }
        if (code == WXK_RETURN || code == WXK_NUMPAD_ENTER)
        {
            commitSelection(0);
            return;
        }
        if (code == WXK_TAB)
        {
            static constexpr QuickFindCategory kOrder[] = {
                QuickFindCategory::All, QuickFindCategory::Component, QuickFindCategory::Net,
                QuickFindCategory::Pin, QuickFindCategory::Sheet, QuickFindCategory::Command,
            };
            int curPos = 0;
            for (int i = 0; i < 6; ++i)
            {
                if (kOrder[i] == activeCategory)
                {
                    curPos = i;
                    break;
                }
            }
            const int nextPos = (curPos + (aEvt.ShiftDown() ? 5 : 1)) % 6;
            activeCategory    = kOrder[nextPos];
            categoryBar->SetCategory(activeCategory);
            refreshQuery(searchCtrl->GetValue());
            return;
        }
        const int count = static_cast<int>(filtered.size());
        if (count > 0 && (code == WXK_UP || code == WXK_DOWN ||
                          code == WXK_PAGEUP || code == WXK_PAGEDOWN))
        {
            int cur = listCtrl->GetSelection();
            if (cur == wxNOT_FOUND)
            {
                cur = 0;
            }
            if (code == WXK_UP)
            {
                cur = std::max(0, cur - 1);
            }
            else if (code == WXK_DOWN)
            {
                cur = std::min(count - 1, cur + 1);
            }
            else if (code == WXK_PAGEUP)
            {
                cur = std::max(0, cur - 6);
            }
            else if (code == WXK_PAGEDOWN)
            {
                cur = std::min(count - 1, cur + 6);
            }
            listCtrl->SetSelection(cur);
            listCtrl->Refresh();
            return;
        }
        aEvt.Skip();
    });

    searchCtrl->SetFocus();
    if (dlg.ShowModal() == wxID_OK && chosenIndex >= 0 &&
        static_cast<size_t>(chosenIndex) < filtered.size())
    {
        const auto& chosenItem = filtered[static_cast<size_t>(chosenIndex)];
        if (chosenItem.kind_cat == QuickFindCategory::Component ||
            chosenItem.kind_cat == QuickFindCategory::Net ||
            chosenItem.kind_cat == QuickFindCategory::Pin ||
            chosenItem.kind_cat == QuickFindCategory::Sheet)
        {
            std::vector<SpotlightCommandItem> designHits;
            int designSel = 0;
            for (size_t i = 0; i < filtered.size(); ++i)
            {
                const auto& it = filtered[i];
                if (it.kind_cat == QuickFindCategory::Component ||
                    it.kind_cat == QuickFindCategory::Net ||
                    it.kind_cat == QuickFindCategory::Pin ||
                    it.kind_cat == QuickFindCategory::Sheet)
                {
                    if (static_cast<int>(i) == chosenIndex)
                    {
                        designSel = static_cast<int>(designHits.size());
                    }
                    designHits.push_back(it);
                }
            }
            const std::string qUtf8 = searchCtrl->GetValue().utf8_string();
            aHost->RecordQuickFindResults(qUtf8, designHits, designSel);
        }

        std::function<void()> execFn = chosenItem.execute;
        if (chosenActionMode == 1 && chosenItem.execute_sch)
        {
            execFn = chosenItem.execute_sch;
        }
        else if (chosenActionMode == 2 && chosenItem.execute_pcb)
        {
            execFn = chosenItem.execute_pcb;
        }
        if (execFn)
        {
            execFn();
        }
    }
}

}  // namespace lixteen::wb
