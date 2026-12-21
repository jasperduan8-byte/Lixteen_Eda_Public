#include "kicad_wb/lixteen_pdf_export_dialog.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"

#include <lixteen_theme_bridge.h>

#include <wx/checkbox.h>
#include <wx/control.h>
#include <wx/dcbuffer.h>
#include <wx/dirdlg.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <memory>

namespace lixteen::wb
{

namespace
{

wxColour ParseHexColor(const std::string& aHex, const wxColour& aFallback)
{
    if (aHex.size() == 7 && aHex[0] == '#')
    {
        unsigned int r = 0, g = 0, b = 0;
        if (std::sscanf(aHex.c_str() + 1, "%02x%02x%02x", &r, &g, &b) == 3)
            return wxColour(static_cast<unsigned char>(r), static_cast<unsigned char>(g), static_cast<unsigned char>(b));
    }
    return aFallback;
}

std::unique_ptr<wxGraphicsContext> CreateGcSafe(wxDC& aDc)
{
    if (auto* m = dynamic_cast<wxMemoryDC*>(&aDc))
        return std::unique_ptr<wxGraphicsContext>(wxGraphicsContext::Create(*m));
    if (auto* w = dynamic_cast<wxWindowDC*>(&aDc))
        return std::unique_ptr<wxGraphicsContext>(wxGraphicsContext::Create(*w));
    return nullptr;
}

void DrawCheckBoxGlyph(wxDC& aDc, wxGraphicsContext* aGc, const wxRect& aRect, bool aChecked, const LIXTEEN_UI_PALETTE& aPal)
{
    const double r = std::max(3.0, aRect.height * 0.22);
    if (aChecked)
    {
        if (aGc)
        {
            aGc->SetBrush(wxBrush(aPal.accentBlue));
            aGc->SetPen(wxPen(aPal.accentBlue, 1.0));
            aGc->DrawRoundedRectangle(aRect.x + 0.5, aRect.y + 0.5, aRect.width - 1.0, aRect.height - 1.0, r);
            wxGraphicsPenInfo pi(*wxWHITE);
            pi.Width(1.8);
            pi.Cap(wxCAP_ROUND);
            pi.Join(wxJOIN_ROUND);
            aGc->SetPen(aGc->CreatePen(pi));
            wxGraphicsPath p = aGc->CreatePath();
            p.MoveToPoint(aRect.x + aRect.width * 0.23, aRect.y + aRect.height * 0.52);
            p.AddLineToPoint(aRect.x + aRect.width * 0.43, aRect.y + aRect.height * 0.72);
            p.AddLineToPoint(aRect.x + aRect.width * 0.77, aRect.y + aRect.height * 0.30);
            aGc->StrokePath(p);
        }
        else
        {
            aDc.SetBrush(wxBrush(aPal.accentBlue));
            aDc.SetPen(wxPen(aPal.accentBlue, 1));
            aDc.DrawRoundedRectangle(aRect, r);
        }
    }
    else
    {
        if (aGc)
        {
            aGc->SetBrush(wxBrush(aPal.inputBg));
            aGc->SetPen(wxPen(aPal.hairline, 1.1));
            aGc->DrawRoundedRectangle(aRect.x + 0.5, aRect.y + 0.5, aRect.width - 1.0, aRect.height - 1.0, r);
        }
        else
        {
            aDc.SetBrush(wxBrush(aPal.inputBg));
            aDc.SetPen(wxPen(aPal.hairline, 1));
            aDc.DrawRoundedRectangle(aRect, r);
        }
    }
}

std::string FriendlyLayerShortLabel(const PcbPdfLayerInfo& aInfo)
{
    if (aInfo.canonical == "F.Cu") return "Top (F.Cu)";
    if (aInfo.canonical == "B.Cu") return "Bottom (B.Cu)";
    if (aInfo.canonical == "F.SilkS" || aInfo.canonical == "F.Silkscreen") return "顶层丝印 (F.Silk)";
    if (aInfo.canonical == "B.SilkS" || aInfo.canonical == "B.Silkscreen") return "底层丝印 (B.Silk)";
    if (aInfo.canonical == "F.Fab") return "顶层位号/装配 (F.Fab)";
    if (aInfo.canonical == "B.Fab") return "底层位号/装配 (B.Fab)";
    if (aInfo.canonical == "F.Mask") return "顶层焊盘/阻焊 (F.Mask)";
    if (aInfo.canonical == "B.Mask") return "底层焊盘/阻焊 (B.Mask)";
    if (aInfo.canonical == "F.Paste") return "顶层锡膏 (F.Paste)";
    if (aInfo.canonical == "B.Paste") return "底层锡膏 (B.Paste)";
    if (aInfo.canonical == "Edge.Cuts") return "板框 (Edge.Cuts)";
    if (aInfo.canonical == "F.CrtYd" || aInfo.canonical == "F.Courtyard") return "顶层占地区 (F.CrtYd)";
    if (aInfo.canonical == "B.CrtYd" || aInfo.canonical == "B.Courtyard") return "底层占地区 (B.CrtYd)";
    if (aInfo.canonical == "Dwgs.User" || aInfo.canonical == "User.Drawings") return "尺寸标注 (Dwgs.User)";
    if (!aInfo.label.empty() && aInfo.label != aInfo.canonical)
        return aInfo.label + " (" + aInfo.canonical + ")";
    return aInfo.canonical;
}

int LayerGroupBucket(const PcbPdfLayerInfo& aInfo)
{
    if (aInfo.is_copper) return 0;
    const auto& c = aInfo.canonical;
    if (c == "F.SilkS" || c == "B.SilkS" || c == "F.Silkscreen" || c == "B.Silkscreen" ||
        c == "F.Fab" || c == "B.Fab")
        return 1;
    if (c == "F.Mask" || c == "B.Mask" || c == "F.Paste" || c == "B.Paste")
        return 2;
    return 3;
}

}  // namespace

// ============================================================================
// Schematic Sheet Multi-Select List (Shift Range + Ctrl Multi-Select + Checkbox)
// ============================================================================
class LIXTEEN_PDF_EXPORT_DIALOG::SchSheetListCtrl : public wxVListBox
{
public:
    SchSheetListCtrl(wxWindow* aParent, LIXTEEN_PDF_EXPORT_DIALOG* aOwner) :
        wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
        m_owner(aOwner)
    {
        SetMargins(0, 0);
        Bind(wxEVT_LEFT_DOWN, &SchSheetListCtrl::onLeftDown, this);
        Bind(wxEVT_KEY_DOWN, &SchSheetListCtrl::onKeyDown, this);
    }

    void Reload()
    {
        SetItemCount(m_owner ? m_owner->m_filteredSchIdx.size() : 0);
        RefreshAll();
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(38)); }

    void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aRow) const override
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        wxColour bg = (aRow % 2 == 1) ? pal.cardBg : pal.surfaceBg;
        if (m_owner && aRow < m_owner->m_filteredSchIdx.size())
        {
            const auto& sh = m_owner->m_schSheets[m_owner->m_filteredSchIdx[aRow]];
            const bool  sel = m_owner->m_schExportAll || (m_owner->m_selectedSchPages.count(sh.page_number) > 0);
            if (sel)
                bg = m_owner->m_schExportAll ? pal.accentGreenSoftBg : pal.accentBlueSoftBg;
        }
        aDc.SetBrush(wxBrush(bg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRectangle(aRect);
    }

    void OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aRow) const override
    {
        if (!m_owner || aRow >= m_owner->m_filteredSchIdx.size())
            return;

        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const auto& sh  = m_owner->m_schSheets[m_owner->m_filteredSchIdx[aRow]];
        const bool  sel = m_owner->m_schExportAll || (m_owner->m_selectedSchPages.count(sh.page_number) > 0);
        auto        gc  = CreateGcSafe(aDc);

        const int midY = aRect.y + aRect.height / 2;
        if (sel)
        {
            aDc.SetBrush(wxBrush(m_owner->m_schExportAll ? pal.accentGreen : pal.accentBlue));
            aDc.SetPen(*wxTRANSPARENT_PEN);
            aDc.DrawRectangle(aRect.x, aRect.y, FromDIP(3), aRect.height);
        }

        const int cbSz = FromDIP(15);
        const wxRect cbRc(aRect.x + FromDIP(12), midY - cbSz / 2, cbSz, cbSz);
        DrawCheckBoxGlyph(aDc, gc.get(), cbRc, sel, pal);

        const int xNum  = aRect.x + FromDIP(38);
        const int xName = aRect.x + FromDIP(94);
        const int wSize = FromDIP(68);
        const int wFile = std::min(FromDIP(210), std::max(FromDIP(110), aRect.width / 3));
        const int xSize = aRect.GetRight() - wSize - FromDIP(8);
        const int xFile = xSize - wFile - FromDIP(8);
        const int wName = std::max(FromDIP(100), xFile - xName - FromDIP(8));

        aDc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.6));
        aDc.SetTextForeground(pal.textSecondary);
        const wxString pNum = wxString::FromUTF8("P" + sh.page_number);
        wxCoord tw = 0, th = 0;
        aDc.GetTextExtent(pNum, &tw, &th);
        aDc.DrawText(pNum, xNum, midY - th / 2);

        aDc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.4));
        aDc.SetTextForeground(pal.textPrimary);
        const int nameAvail = sh.is_current ? std::max(FromDIP(60), wName - FromDIP(54)) : wName;
        const wxString nameStr = wxControl::Ellipsize(wxString::FromUTF8(sh.sheet_name), aDc, wxELLIPSIZE_END, nameAvail);
        aDc.GetTextExtent(nameStr, &tw, &th);
        aDc.DrawText(nameStr, xName, midY - th / 2);

        if (sh.is_current)
        {
            const wxString curLbl = wxString::FromUTF8("当前页");
            aDc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -1.6));
            wxCoord cw = 0, ch = 0;
            aDc.GetTextExtent(curLbl, &cw, &ch);
            const wxRect badgeRc(xName + tw + FromDIP(6), midY - FromDIP(9), cw + FromDIP(10), FromDIP(18));
            if (gc)
            {
                gc->SetBrush(wxBrush(pal.accentBlueSoftBg));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(badgeRc.x, badgeRc.y, badgeRc.width, badgeRc.height, FromDIP(9));
            }
            aDc.SetTextForeground(pal.accentBlueSoftFg);
            aDc.DrawText(curLbl, badgeRc.x + FromDIP(5), midY - ch / 2);
        }

        aDc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.8));
        aDc.SetTextForeground(pal.textSecondary);
        const wxString fileStr = wxControl::Ellipsize(wxString::FromUTF8(sh.file_name), aDc, wxELLIPSIZE_END, wFile);
        aDc.GetTextExtent(fileStr, &tw, &th);
        aDc.DrawText(fileStr, xFile, midY - th / 2);

        const wxString szStr = wxString::FromUTF8(sh.paper_size);
        aDc.GetTextExtent(szStr, &tw, &th);
        aDc.DrawText(szStr, xSize + std::max(0, wSize - tw), midY - th / 2);

        aDc.SetPen(wxPen(pal.hairline, 1));
        aDc.DrawLine(aRect.x, aRect.GetBottom(), aRect.GetRight(), aRect.GetBottom());
    }

private:
    void onLeftDown(wxMouseEvent& aEvent)
    {
        if (!m_owner || m_owner->m_schExportAll)
            return;

        const int hit = VirtualHitTest(aEvent.GetPosition().y);
        if (hit == wxNOT_FOUND || static_cast<size_t>(hit) >= m_owner->m_filteredSchIdx.size())
            return;

        const std::string& pNum = m_owner->m_schSheets[m_owner->m_filteredSchIdx[static_cast<size_t>(hit)]].page_number;
        const bool isCbClick    = (aEvent.GetPosition().x <= FromDIP(36));

        if (aEvent.ShiftDown())
        {
            const int anchor = std::clamp(m_owner->m_schAnchorVisRow, 0,
                                          static_cast<int>(m_owner->m_filteredSchIdx.size()) - 1);
            const int lo = std::min(anchor, hit);
            const int hi = std::max(anchor, hit);
            if (!aEvent.ControlDown())
                m_owner->m_selectedSchPages.clear();
            for (int r = lo; r <= hi; ++r)
            {
                const auto& sh = m_owner->m_schSheets[m_owner->m_filteredSchIdx[static_cast<size_t>(r)]];
                m_owner->m_selectedSchPages.insert(sh.page_number);
            }
        }
        else if (aEvent.ControlDown() || isCbClick)
        {
            if (m_owner->m_selectedSchPages.count(pNum) > 0)
                m_owner->m_selectedSchPages.erase(pNum);
            else
                m_owner->m_selectedSchPages.insert(pNum);
            m_owner->m_schAnchorVisRow = hit;
        }
        else
        {
            m_owner->m_selectedSchPages.clear();
            m_owner->m_selectedSchPages.insert(pNum);
            m_owner->m_schAnchorVisRow = hit;
        }

        SetFocus();
        RefreshAll();
        m_owner->syncSummaryAndFooter();
    }

    void onKeyDown(wxKeyEvent& aEvent)
    {
        if (!m_owner || m_owner->m_schExportAll)
        {
            aEvent.Skip();
            return;
        }
        if (aEvent.ControlDown() && (aEvent.GetKeyCode() == 'A' || aEvent.GetKeyCode() == 'a'))
        {
            for (size_t idx : m_owner->m_filteredSchIdx)
                m_owner->m_selectedSchPages.insert(m_owner->m_schSheets[idx].page_number);
            RefreshAll();
            m_owner->syncSummaryAndFooter();
            return;
        }
        aEvent.Skip();
    }

    LIXTEEN_PDF_EXPORT_DIALOG* m_owner = nullptr;
};

// ============================================================================
// PCB Composite Pages List (Left Pane of PCB Tab)
// ============================================================================
class LIXTEEN_PDF_EXPORT_DIALOG::PcbCompositeListCtrl : public wxVListBox
{
public:
    PcbCompositeListCtrl(wxWindow* aParent, LIXTEEN_PDF_EXPORT_DIALOG* aOwner) :
        wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
        m_owner(aOwner)
    {
        SetMargins(0, 0);
        Bind(wxEVT_LEFT_DOWN, &PcbCompositeListCtrl::onLeftDown, this);
    }

    void Reload()
    {
        SetItemCount(m_owner ? m_owner->m_pcbPages.size() : 0);
        RefreshAll();
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(56)); }

    void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aRow) const override
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const bool active = (m_owner && static_cast<int>(aRow) == m_owner->m_selectedPcbPage);
        aDc.SetBrush(wxBrush(active ? pal.accentBlueSoftBg : ((aRow % 2 == 1) ? pal.cardBg : pal.surfaceBg)));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRectangle(aRect);
    }

    void OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aRow) const override
    {
        if (!m_owner || aRow >= m_owner->m_pcbPages.size())
            return;
        const LIXTEEN_UI_PALETTE& pal    = LixteenGetActiveUiPalette();
        const auto&               pg     = m_owner->m_pcbPages[aRow];
        const bool                active = (static_cast<int>(aRow) == m_owner->m_selectedPcbPage);
        auto                      gc     = CreateGcSafe(aDc);

        if (active)
        {
            aDc.SetBrush(wxBrush(pal.accentBlue));
            aDc.SetPen(*wxTRANSPARENT_PEN);
            aDc.DrawRectangle(aRect.x, aRect.y, FromDIP(3), aRect.height);
        }

        const int cbSz = FromDIP(15);
        DrawCheckBoxGlyph(aDc, gc.get(), wxRect(aRect.x + FromDIP(10), aRect.y + FromDIP(10), cbSz, cbSz), pg.checked, pal);

        const int xText = aRect.x + FromDIP(33);
        const int wText = std::max(FromDIP(80), aRect.width - FromDIP(42));

        aDc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.4));
        aDc.SetTextForeground(pg.checked ? pal.textPrimary : pal.textSecondary);
        const wxString title = wxControl::Ellipsize(
            wxString::Format(wxS("%zu. %s"), aRow + 1, wxString::FromUTF8(pg.title)),
            aDc, wxELLIPSIZE_END, wText);
        wxCoord tw1 = 0, th1 = 0;
        aDc.GetTextExtent(title, &tw1, &th1);
        const int y1 = aRect.y + FromDIP(7);
        aDc.DrawText(title, xText, y1);

        std::string layerSummary;
        for (size_t i = 0; i < pg.layers.size(); ++i)
        {
            if (i > 0) layerSummary += " + ";
            layerSummary += pg.layers[i];
        }
        if (pg.mirror) layerSummary += " · 镜像";
        if (pg.show_ref) layerSummary += " · 位号";
        if (pg.show_val) layerSummary += " · 数值";
        if (layerSummary.empty()) layerSummary = "未选择图层";

        aDc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.2));
        aDc.SetTextForeground(pal.textSecondary);
        const wxString sub = wxControl::Ellipsize(wxString::FromUTF8(layerSummary), aDc, wxELLIPSIZE_END, wText);
        aDc.DrawText(sub, xText, y1 + th1 + FromDIP(4));

        aDc.SetPen(wxPen(pal.hairline, 1));
        aDc.DrawLine(aRect.x, aRect.GetBottom(), aRect.GetRight(), aRect.GetBottom());
    }

private:
    void onLeftDown(wxMouseEvent& aEvent)
    {
        if (!m_owner)
            return;
        const int hit = VirtualHitTest(aEvent.GetPosition().y);
        if (hit == wxNOT_FOUND || static_cast<size_t>(hit) >= m_owner->m_pcbPages.size())
            return;

        m_owner->m_selectedPcbPage = hit;
        if (aEvent.GetPosition().x <= FromDIP(32))
        {
            m_owner->m_pcbPages[static_cast<size_t>(hit)].checked =
                !m_owner->m_pcbPages[static_cast<size_t>(hit)].checked;
        }
        RefreshAll();
        m_owner->syncPcbEditorFromSelected();
        m_owner->syncSummaryAndFooter();
    }

    LIXTEEN_PDF_EXPORT_DIALOG* m_owner = nullptr;
};

// ============================================================================
// PCB Layer Chips Editor Panel (Right Pane of PCB Tab)
// ============================================================================
class LIXTEEN_PDF_EXPORT_DIALOG::LayerChipsPanel : public wxPanel
{
public:
    LayerChipsPanel(wxWindow* aParent, LIXTEEN_PDF_EXPORT_DIALOG* aOwner) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
        m_owner(aOwner)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(380, 210)));
        Bind(wxEVT_PAINT, &LayerChipsPanel::onPaint, this);
        Bind(wxEVT_LEFT_DOWN, &LayerChipsPanel::onLeftDown, this);
        Bind(wxEVT_MOTION, &LayerChipsPanel::onMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
            if (m_hoverIdx != -1) { m_hoverIdx = -1; Refresh(false); }
            SetCursor(wxNullCursor);
        });
        Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
            recomputeLayout();
            Refresh(false);
            e.Skip();
        });
    }

    void RefreshChips()
    {
        recomputeLayout();
        Refresh(false);
    }

private:
    struct ChipHit
    {
        wxRect      rect;
        std::string canonical;
        std::string label;
        wxColour    swatch;
    };

    void recomputeLayout()
    {
        m_hits.clear();
        m_groupHeaders.clear();
        if (!m_owner)
            return;

        static const char* kGroupNames[4] = {
            "布线铜层 (自动匹配当前工程层叠)",
            "丝印、位号与装配层",
            "焊盘、阻焊开窗与锡膏层",
            "板框、占地区与机械标注"
        };

        const wxSize sz = GetClientSize();
        const int    maxW = std::max(FromDIP(260), sz.GetWidth() - FromDIP(8));
        const int    chipH = FromDIP(26);
        const int    gapX = FromDIP(6);
        const int    gapY = FromDIP(5);

        wxClientDC dc(this);
        dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.9));

        int curY = FromDIP(2);
        for (int b = 0; b < 4; ++b)
        {
            std::vector<const PcbPdfLayerInfo*> bucket;
            for (const auto& l : m_owner->m_pcbLayers)
            {
                if (LayerGroupBucket(l) == b)
                    bucket.push_back(&l);
            }
            if (bucket.empty())
                continue;

            m_groupHeaders.emplace_back(curY, wxString::FromUTF8(kGroupNames[b]));
            curY += FromDIP(18);

            int curX = 0;
            for (const PcbPdfLayerInfo* lay : bucket)
            {
                const std::string lbl = FriendlyLayerShortLabel(*lay);
                wxCoord tw = 0, th = 0;
                dc.GetTextExtent(wxString::FromUTF8(lbl), &tw, &th);
                const int w = std::min(maxW, FromDIP(26) + tw + FromDIP(10));
                if (curX > 0 && curX + w > maxW)
                {
                    curX = 0;
                    curY += chipH + gapY;
                }
                m_hits.push_back({wxRect(curX, curY, w, chipH), lay->canonical, lbl,
                                  ParseHexColor(lay->color_hex, wxColour(100, 116, 139))});
                curX += w + gapX;
            }
            curY += chipH + FromDIP(9);
        }
        SetMinSize(wxSize(FromDIP(380), std::max(FromDIP(200), curY + FromDIP(4))));
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize sz = GetClientSize();
        dc.SetBrush(wxBrush(pal.cardBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(0, 0, sz.GetWidth(), sz.GetHeight());

        if (!m_owner || m_owner->m_selectedPcbPage < 0 ||
            static_cast<size_t>(m_owner->m_selectedPcbPage) >= m_owner->m_pcbPages.size())
            return;

        if (m_hits.empty() && !m_owner->m_pcbLayers.empty())
            recomputeLayout();

        const auto& pg = m_owner->m_pcbPages[static_cast<size_t>(m_owner->m_selectedPcbPage)];
        auto        gc = CreateGcSafe(dc);

        dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.2));
        dc.SetTextForeground(pal.textSecondary);
        for (const auto& [y, title] : m_groupHeaders)
            dc.DrawText(title, 0, y);

        dc.SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.9));
        for (size_t i = 0; i < m_hits.size(); ++i)
        {
            const auto& h  = m_hits[i];
            const bool  on = std::find(pg.layers.begin(), pg.layers.end(), h.canonical) != pg.layers.end();
            const bool  hv = (static_cast<int>(i) == m_hoverIdx);

            const wxColour fill = on ? pal.accentBlueSoftBg : (hv ? pal.btnHoverBg : pal.surfaceBg);
            const wxColour bdr  = (on || hv) ? pal.accentBlue : pal.hairline;
            if (gc)
            {
                gc->SetBrush(wxBrush(fill));
                gc->SetPen(wxPen(bdr, 1.0));
                gc->DrawRoundedRectangle(h.rect.x + 0.5, h.rect.y + 0.5, h.rect.width - 1.0, h.rect.height - 1.0, FromDIP(7));
                gc->SetBrush(wxBrush(h.swatch));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(h.rect.x + FromDIP(8), h.rect.y + (h.rect.height - FromDIP(9)) / 2,
                                         FromDIP(9), FromDIP(9), FromDIP(2.5));
            }
            dc.SetTextForeground(on ? pal.accentBlueSoftFg : pal.textPrimary);
            wxCoord tw = 0, th = 0;
            const wxString txt = wxString::FromUTF8(h.label);
            dc.GetTextExtent(txt, &tw, &th);
            dc.DrawText(txt, h.rect.x + FromDIP(21), h.rect.y + (h.rect.height - th) / 2);
        }
    }

    void onLeftDown(wxMouseEvent& aEvent)
    {
        if (!m_owner || m_owner->m_selectedPcbPage < 0 ||
            static_cast<size_t>(m_owner->m_selectedPcbPage) >= m_owner->m_pcbPages.size())
            return;

        auto& pg = m_owner->m_pcbPages[static_cast<size_t>(m_owner->m_selectedPcbPage)];
        for (const auto& h : m_hits)
        {
            if (h.rect.Contains(aEvent.GetPosition()))
            {
                auto it = std::find(pg.layers.begin(), pg.layers.end(), h.canonical);
                if (it != pg.layers.end())
                    pg.layers.erase(it);
                else
                    pg.layers.push_back(h.canonical);
                Refresh(false);
                if (m_owner->m_pcbList)
                    m_owner->m_pcbList->RefreshAll();
                m_owner->syncSummaryAndFooter();
                return;
            }
        }
    }

    void onMotion(wxMouseEvent& aEvent)
    {
        int hit = -1;
        for (size_t i = 0; i < m_hits.size(); ++i)
        {
            if (m_hits[i].rect.Contains(aEvent.GetPosition()))
            {
                hit = static_cast<int>(i);
                break;
            }
        }
        SetCursor(hit >= 0 ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
        if (hit != m_hoverIdx)
        {
            m_hoverIdx = hit;
            Refresh(false);
        }
    }

    LIXTEEN_PDF_EXPORT_DIALOG*               m_owner = nullptr;
    std::vector<ChipHit>                     m_hits;
    std::vector<std::pair<int, wxString>>    m_groupHeaders;
    int                                      m_hoverIdx = -1;
};

// ============================================================================
// LIXTEEN_PDF_EXPORT_DIALOG Implementation
// ============================================================================
LIXTEEN_PDF_EXPORT_DIALOG::LIXTEEN_PDF_EXPORT_DIALOG(wxWindow*                           aParent,
                                                     LIXTEEN_WORKBENCH_HOST*             aHost,
                                                     const std::vector<SchPdfSheetInfo>& aSchSheets,
                                                     const std::vector<PcbPdfLayerInfo>& aPcbLayers,
                                                     const std::filesystem::path&        aDefaultDir,
                                                     const std::string&                  aProjectStem,
                                                     bool                                aDefaultIncludeSch,
                                                     bool                                aDefaultIncludePcb,
                                                     int                                 aInitialTab) :
    wxDialog(aParent, wxID_ANY, wxString::FromUTF8("导出工程 PDF 图纸"),
             wxDefaultPosition, wxDefaultSize,
             wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN),
    m_host(aHost),
    m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : false),
    m_defaultDir(aDefaultDir),
    m_projectStem(aProjectStem.empty() ? "project" : aProjectStem),
    m_schSheets(aSchSheets),
    m_pcbLayers(aPcbLayers),
    m_includeSch(aDefaultIncludeSch && !aSchSheets.empty()),
    m_includePcb(aDefaultIncludePcb && !aPcbLayers.empty()),
    m_activeTab(aInitialTab)
{
    if (!m_includeSch && !m_includePcb)
    {
        m_includeSch = !m_schSheets.empty();
        m_includePcb = !m_includeSch && !m_pcbLayers.empty();
    }

    // Default pre-select active schematic sheet (with Export All UNCHECKED by default!)
    m_schExportAll = false;
    for (size_t i = 0; i < m_schSheets.size(); ++i)
    {
        if (m_schSheets[i].is_current)
        {
            m_selectedSchPages.insert(m_schSheets[i].page_number);
            m_schAnchorVisRow = static_cast<int>(i);
            break;
        }
    }
    if (m_selectedSchPages.empty() && !m_schSheets.empty())
    {
        m_selectedSchPages.insert(m_schSheets.front().page_number);
    }

    initDefaultPcbPages();

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    SetBackgroundColour(pal.surfaceBg);
    LixteenApplyWindowChromeTheme(this);

    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Header
    auto* hdrPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    hdrPanel->SetBackgroundColour(pal.chromeBg);
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
    auto* titleCol = new wxBoxSizer(wxVERTICAL);

    auto* titleLbl = new wxStaticText(hdrPanel, wxID_ANY, wxString::FromUTF8("导出工程 PDF 图纸"));
    titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 2.2));
    titleLbl->SetForegroundColour(pal.textPrimary);

    auto* subLbl = new wxStaticText(
        hdrPanel, wxID_ANY,
        wxString::FromUTF8("可单独导出原理图（默认按页自由选择，支持 Shift/Ctrl 多选），也可勾选 PCB 自定义组合层联合导出"));
    subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.8));
    subLbl->SetForegroundColour(pal.textSecondary);

    titleCol->Add(titleLbl, 0, wxBOTTOM, FromDIP(2));
    titleCol->Add(subLbl, 0);

    m_headerBadge = new MacStatusBadge(hdrPanel, wxString::FromUTF8("合计 0 页"), MacBadgeTone::Accent, true);
    hdrRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    hdrRow->Add(m_headerBadge, 0, wxALIGN_CENTER_VERTICAL);

    auto* hdrPad = new wxBoxSizer(wxVERTICAL);
    hdrPad->Add(hdrRow, 1, wxEXPAND | wxALL, FromDIP(12));
    hdrPanel->SetSizer(hdrPad);
    root->Add(hdrPanel, 0, wxEXPAND);

    // 2. Scope & Output Card
    auto* cfgCard = new MacCardPanel(this, 10);
    auto* cfgSizer = new wxBoxSizer(wxVERTICAL);

    auto* scopeRow = new wxBoxSizer(wxHORIZONTAL);
    m_cbIncludeSch = new wxCheckBox(cfgCard, wxID_ANY, wxString::FromUTF8("包含原理图图纸"));
    m_cbIncludeSch->SetValue(m_includeSch);
    m_cbIncludeSch->Enable(!m_schSheets.empty());
    m_cbIncludeSch->SetForegroundColour(pal.textPrimary);
    m_cbIncludeSch->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        m_includeSch = m_cbIncludeSch->GetValue();
        if (m_includeSch && !m_includePcb) switchTab(0);
        syncScopeAndPathUi();
        syncSummaryAndFooter();
    });

    m_cbIncludePcb = new wxCheckBox(cfgCard, wxID_ANY, wxString::FromUTF8("同时导出 PCB 组合层图纸"));
    m_cbIncludePcb->SetValue(m_includePcb);
    m_cbIncludePcb->Enable(!m_pcbLayers.empty());
    m_cbIncludePcb->SetForegroundColour(pal.textPrimary);
    m_cbIncludePcb->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        m_includePcb = m_cbIncludePcb->GetValue();
        if (m_includePcb && !m_includeSch) switchTab(1);
        syncScopeAndPathUi();
        syncSummaryAndFooter();
    });

    m_mergeSeg = new MacSegmentedControl(
        cfgCard, wxID_ANY,
        {
            {MacIconId::None, wxString::FromUTF8("合并为单份工程 PDF"), wxString::FromUTF8("将原理图与 PCB 组合层合并到同一个 PDF")},
            {MacIconId::None, wxString::FromUTF8("分别导出 (原理图 + PCB)"), wxString::FromUTF8("在同一目录下分别生成原理图 PDF 和 PCB 图纸 PDF")},
        });
    m_mergeSeg->SetSegmentMetricsDip(120, 26);
    m_mergeSeg->SetSelectedIndex(0);
    m_mergeSeg->SetOnChanged([this](int aIdx) {
        m_mergeSingle = (aIdx == 0);
        syncScopeAndPathUi();
        syncSummaryAndFooter();
    });

    scopeRow->Add(m_cbIncludeSch, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(16));
    scopeRow->Add(m_cbIncludePcb, 0, wxALIGN_CENTER_VERTICAL);
    scopeRow->AddStretchSpacer(1);
    scopeRow->Add(m_mergeSeg, 0, wxALIGN_CENTER_VERTICAL);
    cfgSizer->Add(scopeRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    auto* pathRow = new wxBoxSizer(wxHORIZONTAL);
    m_pathLabel = new wxStaticText(cfgCard, wxID_ANY, wxString::FromUTF8("输出文件"));
    m_pathLabel->SetForegroundColour(pal.textSecondary);
    m_pathInput = new wxTextCtrl(cfgCard, wxID_ANY, wxEmptyString);
    m_browseBtn = new MacToolbarButton(cfgCard, wxID_ANY, wxString::FromUTF8("浏览..."),
                                       MacIconId::OpenFolder, MacButtonVariant::Capsule);
    m_browseBtn->SetUseParentBg(true);
    m_browseBtn->SetMinHeightDip(26);
    m_browseBtn->Bind(wxEVT_BUTTON, &LIXTEEN_PDF_EXPORT_DIALOG::onBrowseOutput, this);

    pathRow->Add(m_pathLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    pathRow->Add(m_pathInput, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    pathRow->Add(m_browseBtn, 0, wxALIGN_CENTER_VERTICAL);
    cfgSizer->Add(pathRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    auto* optRow = new wxBoxSizer(wxHORIZONTAL);
    m_colorSeg = new MacSegmentedControl(
        cfgCard, wxID_ANY,
        {
            {MacIconId::None, wxString::FromUTF8("彩色矢量"), wxString::FromUTF8("保留清晰彩色图纸线条")},
            {MacIconId::None, wxString::FromUTF8("黑白打印"), wxString::FromUTF8("黑白高对比度打印输出")},
        });
    m_colorSeg->SetSegmentMetricsDip(78, 24);
    m_colorSeg->SetSelectedIndex(0);
    m_colorSeg->SetOnChanged([this](int aIdx) {
        m_blackAndWhite = (aIdx == 1);
        syncSummaryAndFooter();
    });

    m_cbFrame = new wxCheckBox(cfgCard, wxID_ANY, wxString::FromUTF8("包含图框与标题栏"));
    m_cbFrame->SetValue(true);
    m_cbFrame->SetForegroundColour(pal.textPrimary);
    m_cbFrame->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { syncSummaryAndFooter(); });

    m_cbOpenDir = new wxCheckBox(cfgCard, wxID_ANY, wxString::FromUTF8("导出后打开所在目录"));
    m_cbOpenDir->SetValue(true);
    m_cbOpenDir->SetForegroundColour(pal.textPrimary);

    optRow->Add(m_colorSeg, 0, wxALIGN_CENTER_VERTICAL);
    optRow->AddStretchSpacer(1);
    optRow->Add(m_cbFrame, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(14));
    optRow->Add(m_cbOpenDir, 0, wxALIGN_CENTER_VERTICAL);
    cfgSizer->Add(optRow, 0, wxEXPAND | wxALL, FromDIP(10));

    cfgCard->SetSizer(cfgSizer);
    root->Add(cfgCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    // 3. Tab Switcher
    auto* tabRow = new wxBoxSizer(wxHORIZONTAL);
    m_tabSeg = new MacSegmentedControl(
        this, wxID_ANY,
        {
            {MacIconId::Schematic, wxString::FromUTF8("原理图图纸页"), wxString::FromUTF8("选择需要导出的原理图页码")},
            {MacIconId::PcbBoard, wxString::FromUTF8("PCB 自定义组合层"), wxString::FromUTF8("自定义每页导出的 PCB 组合层（位号/丝印/焊盘/布线层）")},
        });
    m_tabSeg->SetSegmentMetricsDip(132, 28);
    m_tabSeg->SetOnChanged([this](int aIdx) { switchTab(aIdx); });
    tabRow->Add(m_tabSeg, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(tabRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 4A. Tab 1 — Schematic Pages Panel
    m_schPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    m_schPanel->SetBackgroundColour(pal.surfaceBg);
    auto* schSizer = new wxBoxSizer(wxVERTICAL);

    auto* schBar = new wxBoxSizer(wxHORIZONTAL);
    m_cbSchAllPages = new wxCheckBox(
        m_schPanel, wxID_ANY,
        wxString::Format(wxString::FromUTF8("全页导出（全部 %zu 页）"), m_schSheets.size()));
    m_cbSchAllPages->SetValue(false);  // Default UNCHECKED as requested!
    m_cbSchAllPages->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.4));
    m_cbSchAllPages->SetForegroundColour(pal.textPrimary);
    m_cbSchAllPages->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        m_schExportAll = m_cbSchAllPages->GetValue();
        const bool enableSel = !m_schExportAll;
        m_btnSchAll->Enable(enableSel);
        m_btnSchCur->Enable(enableSel);
        m_btnSchInv->Enable(enableSel);
        m_btnSchClear->Enable(enableSel);
        if (m_schList) m_schList->RefreshAll();
        syncSummaryAndFooter();
    });

    m_btnSchAll   = new MacToolbarButton(m_schPanel, wxID_ANY, wxString::FromUTF8("全选"), MacIconId::None, MacButtonVariant::Capsule);
    m_btnSchCur   = new MacToolbarButton(m_schPanel, wxID_ANY, wxString::FromUTF8("仅当前页"), MacIconId::None, MacButtonVariant::Capsule);
    m_btnSchInv   = new MacToolbarButton(m_schPanel, wxID_ANY, wxString::FromUTF8("反选"), MacIconId::None, MacButtonVariant::Capsule);
    m_btnSchClear = new MacToolbarButton(m_schPanel, wxID_ANY, wxString::FromUTF8("清空"), MacIconId::None, MacButtonVariant::Capsule);
    for (auto* b : {m_btnSchAll, m_btnSchCur, m_btnSchInv, m_btnSchClear})
        b->SetMinHeightDip(24);

    m_btnSchAll->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        for (size_t idx : m_filteredSchIdx)
            m_selectedSchPages.insert(m_schSheets[idx].page_number);
        if (m_schList) m_schList->RefreshAll();
        syncSummaryAndFooter();
    });
    m_btnSchCur->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_selectedSchPages.clear();
        for (const auto& s : m_schSheets)
            if (s.is_current) m_selectedSchPages.insert(s.page_number);
        if (m_schList) m_schList->RefreshAll();
        syncSummaryAndFooter();
    });
    m_btnSchInv->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        for (size_t idx : m_filteredSchIdx)
        {
            const auto& pn = m_schSheets[idx].page_number;
            if (m_selectedSchPages.count(pn) > 0) m_selectedSchPages.erase(pn);
            else m_selectedSchPages.insert(pn);
        }
        if (m_schList) m_schList->RefreshAll();
        syncSummaryAndFooter();
    });
    m_btnSchClear->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_selectedSchPages.clear();
        if (m_schList) m_schList->RefreshAll();
        syncSummaryAndFooter();
    });

    m_schSearchCtrl = new wxTextCtrl(m_schPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(200, 24)));
    m_schSearchCtrl->SetHint(wxString::FromUTF8("筛选页码 / 图纸名 / 文件名..."));
    m_schSearchCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { rebuildFilteredSchIndices(); });

    schBar->Add(m_cbSchAllPages, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    schBar->Add(m_btnSchAll, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    schBar->Add(m_btnSchCur, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    schBar->Add(m_btnSchInv, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    schBar->Add(m_btnSchClear, 0, wxALIGN_CENTER_VERTICAL);
    schBar->AddStretchSpacer(1);
    schBar->Add(m_schSearchCtrl, 0, wxALIGN_CENTER_VERTICAL);
    schSizer->Add(schBar, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* kbdTip = new wxStaticText(
        m_schPanel, wxID_ANY,
        wxString::FromUTF8("选择技巧：单击选中单页 · 按住 Shift 单击批量连选区间 · 按住 Ctrl 单击多选/取消 · 点左侧复选框独立切换 · Ctrl+A 全选"));
    kbdTip->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
    kbdTip->SetForegroundColour(pal.accentBlueSoftFg);
    schSizer->Add(kbdTip, 0, wxBOTTOM, FromDIP(6));

    m_schList = new SchSheetListCtrl(m_schPanel, this);
    schSizer->Add(m_schList, 1, wxEXPAND);
    m_schPanel->SetSizer(schSizer);
    root->Add(m_schPanel, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 4B. Tab 2 — PCB Custom Layer Composites Panel
    m_pcbPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    m_pcbPanel->SetBackgroundColour(pal.surfaceBg);
    auto* pcbSplit = new wxBoxSizer(wxHORIZONTAL);

    // Left: PCB Pages list
    auto* pcbLeft = new wxBoxSizer(wxVERTICAL);
    auto* pcbLeftHdr = new wxBoxSizer(wxHORIZONTAL);
    auto* pcbListTitle = new wxStaticText(m_pcbPanel, wxID_ANY, wxString::FromUTF8("PCB 组合层导出页清单"));
    pcbListTitle->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_SEMIBOLD, -0.5));
    pcbListTitle->SetForegroundColour(pal.textSecondary);
    m_btnAddPcbPage = new MacToolbarButton(m_pcbPanel, wxID_ANY, wxString::FromUTF8("+ 新增组合页"),
                                           MacIconId::None, MacButtonVariant::Capsule);
    m_btnAddPcbPage->SetMinHeightDip(24);
    m_btnAddPcbPage->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        PcbPdfCompositePageSpec np;
        np.checked    = true;
        np.title      = "自定义组合层 " + std::to_string(m_pcbPages.size() + 1);
        np.layers     = {"Edge.Cuts", "F.Cu", "F.SilkS", "F.Mask"};
        np.show_ref   = true;
        np.show_drill = true;
        m_pcbPages.push_back(std::move(np));
        m_selectedPcbPage = static_cast<int>(m_pcbPages.size()) - 1;
        if (m_pcbList) m_pcbList->Reload();
        syncPcbEditorFromSelected();
        syncSummaryAndFooter();
    });
    pcbLeftHdr->Add(pcbListTitle, 1, wxALIGN_CENTER_VERTICAL);
    pcbLeftHdr->Add(m_btnAddPcbPage, 0, wxALIGN_CENTER_VERTICAL);
    pcbLeft->Add(pcbLeftHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_pcbList = new PcbCompositeListCtrl(m_pcbPanel, this);
    m_pcbList->SetMinSize(FromDIP(wxSize(270, 260)));
    pcbLeft->Add(m_pcbList, 1, wxEXPAND);

    // Right: Selected PCB Page Layer Combiner
    auto* pcbRightCard = new MacCardPanel(m_pcbPanel, 10);
    auto* pcbRight     = new wxBoxSizer(wxVERTICAL);

    auto* nameRow = new wxBoxSizer(wxHORIZONTAL);
    auto* nmLbl   = new wxStaticText(pcbRightCard, wxID_ANY, wxString::FromUTF8("本页名称"));
    nmLbl->SetForegroundColour(pal.textSecondary);
    m_pcbTitleInput = new wxTextCtrl(pcbRightCard, wxID_ANY, wxEmptyString);
    m_pcbTitleInput->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
        if (m_selectedPcbPage >= 0 && static_cast<size_t>(m_selectedPcbPage) < m_pcbPages.size())
        {
            m_pcbPages[static_cast<size_t>(m_selectedPcbPage)].title = SafeUtf8(m_pcbTitleInput->GetValue());
            if (m_pcbList) m_pcbList->RefreshAll();
        }
    });
    m_btnDelPcbPage = new MacToolbarButton(pcbRightCard, wxID_ANY, wxString::FromUTF8("删除此页"),
                                           MacIconId::None, MacButtonVariant::DangerSoft);
    m_btnDelPcbPage->SetUseParentBg(true);
    m_btnDelPcbPage->SetMinHeightDip(24);
    m_btnDelPcbPage->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (m_pcbPages.size() <= 1 || m_selectedPcbPage < 0)
            return;
        m_pcbPages.erase(m_pcbPages.begin() + m_selectedPcbPage);
        m_selectedPcbPage = std::clamp(m_selectedPcbPage, 0, static_cast<int>(m_pcbPages.size()) - 1);
        if (m_pcbList) m_pcbList->Reload();
        syncPcbEditorFromSelected();
        syncSummaryAndFooter();
    });
    nameRow->Add(nmLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    nameRow->Add(m_pcbTitleInput, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    nameRow->Add(m_btnDelPcbPage, 0, wxALIGN_CENTER_VERTICAL);
    pcbRight->Add(nameRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // Quick layer combination buttons
    auto* qComboRow = new wxBoxSizer(wxHORIZONTAL);
    auto addComboBtn = [&](const char* aLabel, const char* aTitle, std::vector<std::string> aLayers, bool aMirror, bool aRef) {
        auto* btn = new MacToolbarButton(pcbRightCard, wxID_ANY, wxString::FromUTF8(aLabel),
                                         MacIconId::None, MacButtonVariant::Capsule);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(22);
        btn->Bind(wxEVT_BUTTON, [this, title = std::string(aTitle), layers = std::move(aLayers), aMirror, aRef](wxCommandEvent&) {
            if (m_selectedPcbPage < 0 || static_cast<size_t>(m_selectedPcbPage) >= m_pcbPages.size())
                return;
            auto& pg   = m_pcbPages[static_cast<size_t>(m_selectedPcbPage)];
            pg.title   = title;
            pg.layers  = layers;
            pg.mirror  = aMirror;
            pg.show_ref = aRef;
            if (m_pcbList) m_pcbList->RefreshAll();
            syncPcbEditorFromSelected();
            syncSummaryAndFooter();
        });
        qComboRow->Add(btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
    };
    addComboBtn("正面 位号+丝印+焊盘", "正面位号 + 丝印 + 焊盘层", {"Edge.Cuts", "F.Fab", "F.SilkS", "F.Mask"}, false, true);
    addComboBtn("背面镜像 位号+丝印+焊盘", "背面镜像位号 + 丝印 + 焊盘层", {"Edge.Cuts", "B.Fab", "B.SilkS", "B.Mask"}, true, true);
    addComboBtn("Top 布线+丝印", "顶层布线层 (Top / F.Cu)", {"Edge.Cuts", "F.Cu", "F.SilkS"}, false, true);
    addComboBtn("Bottom 布线+丝印", "底层布线层 (Bottom / B.Cu)", {"Edge.Cuts", "B.Cu", "B.SilkS"}, false, true);
    pcbRight->Add(qComboRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    m_layerChips = new LayerChipsPanel(pcbRightCard, this);
    pcbRight->Add(m_layerChips, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    auto* pcbOptsRow = new wxBoxSizer(wxHORIZONTAL);
    m_cbPcbRef    = new wxCheckBox(pcbRightCard, wxID_ANY, wxString::FromUTF8("显示位号 (RefDes)"));
    m_cbPcbVal    = new wxCheckBox(pcbRightCard, wxID_ANY, wxString::FromUTF8("显示器件值"));
    m_cbPcbMirror = new wxCheckBox(pcbRightCard, wxID_ANY, wxString::FromUTF8("镜像翻转 (背面)"));
    m_cbPcbDrill  = new wxCheckBox(pcbRightCard, wxID_ANY, wxString::FromUTF8("钻孔标记"));
    for (auto* cb : {m_cbPcbRef, m_cbPcbVal, m_cbPcbMirror, m_cbPcbDrill})
    {
        cb->SetForegroundColour(pal.textPrimary);
        cb->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            if (m_selectedPcbPage < 0 || static_cast<size_t>(m_selectedPcbPage) >= m_pcbPages.size())
                return;
            auto& pg      = m_pcbPages[static_cast<size_t>(m_selectedPcbPage)];
            pg.show_ref   = m_cbPcbRef->GetValue();
            pg.show_val   = m_cbPcbVal->GetValue();
            pg.mirror     = m_cbPcbMirror->GetValue();
            pg.show_drill = m_cbPcbDrill->GetValue();
            if (m_pcbList) m_pcbList->RefreshAll();
            syncSummaryAndFooter();
        });
    }
    pcbOptsRow->Add(m_cbPcbRef, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    pcbOptsRow->Add(m_cbPcbVal, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    pcbOptsRow->Add(m_cbPcbMirror, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    pcbOptsRow->Add(m_cbPcbDrill, 0, wxALIGN_CENTER_VERTICAL);
    pcbRight->Add(pcbOptsRow, 0, wxEXPAND | wxALL, FromDIP(10));

    pcbRightCard->SetSizer(pcbRight);

    pcbSplit->Add(pcbLeft, 0, wxEXPAND | wxRIGHT, FromDIP(10));
    pcbSplit->Add(pcbRightCard, 1, wxEXPAND);
    m_pcbPanel->SetSizer(pcbSplit);
    root->Add(m_pcbPanel, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // 5. Footer
    auto* footPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    footPanel->SetBackgroundColour(pal.chromeBg);
    auto* footRow = new wxBoxSizer(wxHORIZONTAL);

    m_footerHint = new wxStaticText(footPanel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    m_footerHint->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.6));
    m_footerHint->SetForegroundColour(pal.textSecondary);

    m_cancelBtn = new MacToolbarButton(footPanel, wxID_CANCEL, wxString::FromUTF8("取消"),
                                       MacIconId::None, MacButtonVariant::Capsule);
    m_cancelBtn->SetUseParentBg(true);
    m_cancelBtn->SetMinHeightDip(32);
    m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });

    m_exportBtn = new MacToolbarButton(footPanel, wxID_OK, wxString::FromUTF8("导出 PDF"),
                                       MacIconId::FabPackage, MacButtonVariant::PrimaryAccent);
    m_exportBtn->SetUseParentBg(true);
    m_exportBtn->SetMinHeightDip(32);
    m_exportBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });

    footRow->Add(m_footerHint, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    footRow->Add(m_cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    footRow->Add(m_exportBtn, 0, wxALIGN_CENTER_VERTICAL);

    auto* footPad = new wxBoxSizer(wxVERTICAL);
    footPad->Add(footRow, 1, wxEXPAND | wxALL, FromDIP(12));
    footPanel->SetSizer(footPad);
    root->Add(footPanel, 0, wxEXPAND | wxTOP, FromDIP(10));

    SetSizer(root);

    rebuildFilteredSchIndices();
    if (m_pcbList) m_pcbList->Reload();
    syncPcbEditorFromSelected();
    syncScopeAndPathUi();
    switchTab((aInitialTab == 1 && !m_pcbLayers.empty()) ? 1 : 0);
    syncSummaryAndFooter();

    SetMinSize(FromDIP(wxSize(820, 580)));
    SetSize(FromDIP(wxSize(940, 680)));
    CentreOnParent();
}

void LIXTEEN_PDF_EXPORT_DIALOG::initDefaultPcbPages()
{
    m_pcbPages.clear();
    if (m_pcbLayers.empty())
        return;

    m_pcbPages.push_back({true, "正面位号 + 丝印 + 焊盘层", {"Edge.Cuts", "F.Fab", "F.SilkS", "F.Mask"}, true, false, false, true});
    m_pcbPages.push_back({true, "背面镜像位号 + 丝印 + 焊盘层", {"Edge.Cuts", "B.Fab", "B.SilkS", "B.Mask"}, true, false, true, true});

    for (const auto& lay : m_pcbLayers)
    {
        if (!lay.is_copper)
            continue;
        PcbPdfCompositePageSpec pg;
        pg.checked    = true;
        pg.show_drill = true;
        if (lay.canonical == "F.Cu")
        {
            pg.title    = "顶层布线层 (Top / F.Cu)";
            pg.layers   = {"Edge.Cuts", "F.Cu", "F.SilkS"};
            pg.show_ref = true;
        }
        else if (lay.canonical == "B.Cu")
        {
            pg.title    = "底层布线层 (Bottom / B.Cu)";
            pg.layers   = {"Edge.Cuts", "B.Cu", "B.SilkS"};
            pg.show_ref = true;
        }
        else
        {
            pg.title    = "内层布线层 (" + FriendlyLayerShortLabel(lay) + ")";
            pg.layers   = {"Edge.Cuts", lay.canonical};
            pg.show_ref = false;
        }
        m_pcbPages.push_back(std::move(pg));
    }

    m_pcbPages.push_back({false, "顶层器件值与占地区装配图", {"Edge.Cuts", "F.Fab", "F.CrtYd", "Dwgs.User"}, true, true, false, false});
}

void LIXTEEN_PDF_EXPORT_DIALOG::rebuildFilteredSchIndices()
{
    m_filteredSchIdx.clear();
    const wxString kw = m_schSearchCtrl ? m_schSearchCtrl->GetValue().Trim(true).Trim(false).Lower() : wxString();
    for (size_t i = 0; i < m_schSheets.size(); ++i)
    {
        const auto& sh = m_schSheets[i];
        if (!kw.IsEmpty())
        {
            const wxString hay = wxString::FromUTF8("p" + sh.page_number + " " + sh.page_number + " " +
                                                    sh.sheet_name + " " + sh.file_name + " " + sh.paper_size).Lower();
            if (hay.Find(kw) == wxNOT_FOUND)
                continue;
        }
        m_filteredSchIdx.push_back(i);
    }
    if (m_schList)
        m_schList->Reload();
}

void LIXTEEN_PDF_EXPORT_DIALOG::switchTab(int aTabIdx)
{
    m_activeTab = (aTabIdx == 1) ? 1 : 0;
    if (m_tabSeg)
        m_tabSeg->SetSelectedIndex(m_activeTab);
    if (m_schPanel)
        m_schPanel->Show(m_activeTab == 0);
    if (m_pcbPanel)
        m_pcbPanel->Show(m_activeTab == 1);
    Layout();
    if (m_activeTab == 1 && m_layerChips)
        m_layerChips->RefreshChips();
}

void LIXTEEN_PDF_EXPORT_DIALOG::syncScopeAndPathUi()
{
    const bool both = m_includeSch && m_includePcb;
    if (m_mergeSeg)
        m_mergeSeg->Show(both);

    const bool dirMode = both && !m_mergeSingle;
    if (m_pathLabel)
        m_pathLabel->SetLabel(wxString::FromUTF8(dirMode ? "输出目录" : "输出文件"));

    if (m_pathInput)
    {
        if (dirMode)
        {
            m_pathInput->SetValue(wxString(m_defaultDir.wstring()));
        }
        else
        {
            const std::string suffix = both ? "_工程图纸.pdf" : (m_includeSch ? "_原理图.pdf" : "_PCB组合层图纸.pdf");
            const auto fullPath      = m_defaultDir / std::filesystem::path(wxString::FromUTF8(m_projectStem + suffix).wc_str());
            m_pathInput->SetValue(wxString(fullPath.wstring()));
        }
    }
    Layout();
}

void LIXTEEN_PDF_EXPORT_DIALOG::syncPcbEditorFromSelected()
{
    if (m_selectedPcbPage < 0 || static_cast<size_t>(m_selectedPcbPage) >= m_pcbPages.size())
        return;
    const auto& pg = m_pcbPages[static_cast<size_t>(m_selectedPcbPage)];
    if (m_pcbTitleInput) m_pcbTitleInput->ChangeValue(wxString::FromUTF8(pg.title));
    if (m_cbPcbRef)      m_cbPcbRef->SetValue(pg.show_ref);
    if (m_cbPcbVal)      m_cbPcbVal->SetValue(pg.show_val);
    if (m_cbPcbMirror)   m_cbPcbMirror->SetValue(pg.mirror);
    if (m_cbPcbDrill)    m_cbPcbDrill->SetValue(pg.show_drill);
    if (m_btnDelPcbPage) m_btnDelPcbPage->Enable(m_pcbPages.size() > 1);
    if (m_layerChips)    m_layerChips->RefreshChips();
}

std::string LIXTEEN_PDF_EXPORT_DIALOG::summarizeSchSelection() const
{
    if (!m_includeSch) return {};
    if (m_schExportAll) return "原理图全部 " + std::to_string(m_schSheets.size()) + " 页";

    std::vector<std::string> picked;
    for (const auto& s : m_schSheets)
        if (m_selectedSchPages.count(s.page_number) > 0)
            picked.push_back("P" + s.page_number);

    if (picked.empty()) return "原理图 0 页";
    if (picked.size() <= 5)
    {
        std::string r = "原理图 ";
        for (size_t i = 0; i < picked.size(); ++i)
        {
            if (i > 0) r += ",";
            r += picked[i];
        }
        return r;
    }
    return "原理图 " + picked.front() + ".." + picked.back() + " 等 " + std::to_string(picked.size()) + " 页";
}

void LIXTEEN_PDF_EXPORT_DIALOG::syncSummaryAndFooter()
{
    const int schCnt = m_includeSch ? (m_schExportAll ? static_cast<int>(m_schSheets.size())
                                                      : static_cast<int>(m_selectedSchPages.size()))
                                    : 0;
    int pcbCnt = 0;
    if (m_includePcb)
    {
        for (const auto& pg : m_pcbPages)
            if (pg.checked && !pg.layers.empty()) ++pcbCnt;
    }
    const int total = schCnt + pcbCnt;

    if (m_headerBadge)
    {
        wxString txt;
        if (m_includeSch && m_includePcb)
            txt = wxString::Format(wxString::FromUTF8("原理图 %d 页 · PCB %d 页 · 合计 %d 页"), schCnt, pcbCnt, total);
        else if (m_includeSch)
            txt = wxString::Format(wxString::FromUTF8(m_schExportAll ? "全页导出 · 共 %d 页" : "原理图已选 %d / %zu 页"),
                                   schCnt, m_schSheets.size());
        else if (m_includePcb)
            txt = wxString::Format(wxString::FromUTF8("PCB 已选 %d 个组合层页"), pcbCnt);
        else
            txt = wxString::FromUTF8("未勾选导出内容");

        m_headerBadge->SetBadge(txt, total > 0 ? MacBadgeTone::Accent : MacBadgeTone::Warning, true);
        m_headerBadge->ApplyTheme(m_dark);
    }

    if (m_exportBtn)
    {
        m_exportBtn->Enable(total > 0);
        wxString btnLbl;
        if (m_includeSch && m_includePcb && m_mergeSingle)
            btnLbl = wxString::Format(wxString::FromUTF8("导出合并工程 PDF (%d 页)"), total);
        else if (m_includeSch && m_includePcb)
            btnLbl = wxString::Format(wxString::FromUTF8("分别导出 2 份 PDF (%d 页)"), total);
        else if (m_includeSch)
            btnLbl = wxString::Format(wxString::FromUTF8("导出原理图 PDF (%d 页)"), schCnt);
        else
            btnLbl = wxString::Format(wxString::FromUTF8("导出 PCB PDF (%d 页)"), pcbCnt);
        m_exportBtn->SetLabel(btnLbl);
    }

    if (m_footerHint)
    {
        if (total == 0)
        {
            m_footerHint->SetLabel(wxString::FromUTF8("请至少勾选 1 张原理图页（或勾选「全页导出」）或 1 个 PCB 组合层页。"));
        }
        else
        {
            std::string desc = "本次导出：";
            if (m_includeSch && schCnt > 0) desc += summarizeSchSelection();
            if (m_includeSch && schCnt > 0 && m_includePcb && pcbCnt > 0) desc += " + ";
            if (m_includePcb && pcbCnt > 0) desc += "PCB " + std::to_string(pcbCnt) + " 个组合层页";
            desc += m_blackAndWhite ? " · 黑白打印" : " · 彩色矢量";
            desc += (m_cbFrame && m_cbFrame->GetValue()) ? " · 含图框" : " · 无图框";
            m_footerHint->SetLabel(wxString::FromUTF8(desc));
        }
    }
}

void LIXTEEN_PDF_EXPORT_DIALOG::onBrowseOutput(wxCommandEvent&)
{
    const bool dirMode = (m_includeSch && m_includePcb && !m_mergeSingle);
    if (dirMode)
    {
        wxDirDialog dlg(this, wxString::FromUTF8("选择 PDF 输出目录"), m_pathInput->GetValue());
        if (dlg.ShowModal() == wxID_OK)
            m_pathInput->SetValue(dlg.GetPath());
    }
    else
    {
        const std::filesystem::path cur(m_pathInput->GetValue().wc_str());
        const wxString dir  = cur.has_parent_path() ? wxString(cur.parent_path().wstring()) : wxString();
        const wxString name = cur.has_filename() ? wxString(cur.filename().wstring()) : wxString::FromUTF8("export.pdf");
        wxFileDialog dlg(this, wxString::FromUTF8("选择 PDF 保存位置"), dir, name,
                         wxString::FromUTF8("PDF 矢量图纸 (*.pdf)|*.pdf"),
                         wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dlg.ShowModal() == wxID_OK)
        {
            wxString p = dlg.GetPath();
            if (!p.Lower().EndsWith(wxS(".pdf")))
                p += wxS(".pdf");
            m_pathInput->SetValue(p);
        }
    }
}

ProjectPdfExportPlan LIXTEEN_PDF_EXPORT_DIALOG::BuildExportPlan() const
{
    ProjectPdfExportPlan plan;
    plan.include_schematic = m_includeSch;
    plan.include_pcb       = m_includePcb;
    plan.merge_single_pdf  = m_mergeSingle;
    plan.sch_export_all    = m_schExportAll;
    plan.black_and_white   = m_blackAndWhite;
    plan.plot_frame        = m_cbFrame ? m_cbFrame->GetValue() : true;
    plan.open_folder_after = m_cbOpenDir ? m_cbOpenDir->GetValue() : true;

    if (m_pathInput)
        plan.output_path = std::filesystem::path(m_pathInput->GetValue().wc_str());

    if (m_includeSch && !m_schExportAll)
    {
        for (const auto& s : m_schSheets)
        {
            if (m_selectedSchPages.count(s.page_number) > 0)
                plan.sch_page_numbers.push_back(s.page_number);
        }
    }
    if (m_includePcb)
    {
        for (const auto& pg : m_pcbPages)
        {
            if (pg.checked && !pg.layers.empty())
                plan.pcb_pages.push_back(pg);
        }
    }
    return plan;
}

}  // namespace lixteen::wb
