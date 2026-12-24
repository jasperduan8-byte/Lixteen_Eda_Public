#include "kicad_wb/parts_db/parts_db_internal.h"

namespace lixteen::wb
{
using namespace lixteen::wb::parts_db_detail;

namespace
{

int DrawGdiPillBadge(wxDC&           aDc,
                     const wxFont&   aFont,
                     const wxString& aText,
                     int             aX,
                     int             aY,
                     int             aHeightPx,
                     const wxColour& aBg,
                     const wxColour& aBorder,
                     const wxColour& aFg,
                     int             aPadXPx)
{
    if (aText.IsEmpty()) return 0;
    aDc.SetFont(aFont);
    const wxSize tsz   = aDc.GetTextExtent(aText);
    const int    pillW = (std::max)(aHeightPx, tsz.x + aPadXPx * 2);
    aDc.SetBrush(wxBrush(aBg));
    aDc.SetPen(aBorder.IsOk() ? wxPen(aBorder, 1) : *wxTRANSPARENT_PEN);
    aDc.DrawRoundedRectangle(aX, aY, pillW, aHeightPx, aHeightPx * 0.5);
    aDc.SetBackgroundMode(wxTRANSPARENT);
    aDc.SetTextForeground(aFg);
    aDc.DrawText(aText, aX + (pillW - tsz.x) / 2, aY + (aHeightPx - tsz.y) / 2);
    return pillW;
}

void DrawEllipsizedGdiText(wxDC&           aDc,
                           const wxFont&   aFont,
                           const wxColour& aFg,
                           const wxString& aText,
                           int             aX,
                           int             aY,
                           int             aMaxWidthPx,
                           int*            aOutLineHeight = nullptr)
{
    aDc.SetFont(aFont);
    aDc.SetBackgroundMode(wxTRANSPARENT);
    aDc.SetTextForeground(aFg);
    if (aOutLineHeight)
    {
        *aOutLineHeight = aDc.GetCharHeight();
    }
    if (aText.IsEmpty() || aMaxWidthPx <= 4) return;
    const wxString clipped = wxControl::Ellipsize(aText, aDc, wxELLIPSIZE_END, aMaxWidthPx);
    aDc.DrawText(clipped, aX, aY);
}

}  // namespace

// ============================================================================
// CategoryTreeListBox
// ============================================================================
CategoryTreeListBox::CategoryTreeListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent)
    : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
    , m_owner(aOwner)
{
    ApplyTheme(aOwner->m_dark);
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& aEvt) {
        const int hit = VirtualHitTest(aEvt.GetPosition().y);
        if (hit >= 0 && m_owner && static_cast<size_t>(hit) < m_owner->m_catTreeRows.size())
        {
            const auto row = m_owner->m_catTreeRows[static_cast<size_t>(hit)];
            if (row.has_children && aEvt.GetPosition().x <= FromDIP(24))
            {
                m_owner->toggleCategoryTreeExpand(row.code);
                return;
            }
            SetSelection(hit);
            m_owner->selectCategoryFromTree(row.code);
            return;
        }
        aEvt.Skip();
    });
    Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& aEvt) {
        const int hit = VirtualHitTest(aEvt.GetPosition().y);
        if (hit >= 0 && m_owner && static_cast<size_t>(hit) < m_owner->m_catTreeRows.size())
        {
            const auto row = m_owner->m_catTreeRows[static_cast<size_t>(hit)];
            if (row.has_children) m_owner->toggleCategoryTreeExpand(row.code);
        }
    });
    Bind(wxEVT_RIGHT_DOWN, [this](wxMouseEvent& aEvt) {
        const int hit = VirtualHitTest(aEvt.GetPosition().y);
        if (hit >= 0 && m_owner && static_cast<size_t>(hit) < m_owner->m_catTreeRows.size())
        {
            SetSelection(hit);
            const auto row = m_owner->m_catTreeRows[static_cast<size_t>(hit)];
            m_owner->openCategoryContextMenu(row, ClientToScreen(aEvt.GetPosition()));
        }
    });
}

void CategoryTreeListBox::RefreshCount()
{
    SetItemCount(m_owner ? m_owner->m_catTreeRows.size() : 0);
    Refresh(false);
}

void CategoryTreeListBox::ApplyTheme(bool aDark)
{
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetSelectionBackground(pal.accentSoftBg);
    Refresh(false);
}

wxCoord CategoryTreeListBox::OnMeasureItem(size_t aN) const
{
    if (m_owner && aN < m_owner->m_catTreeRows.size() && m_owner->m_catTreeRows[aN].depth > 0)
        return FromDIP(LixteenScaleUiDip(28));
    return FromDIP(LixteenScaleUiDip(31));
}

void CategoryTreeListBox::OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner) return;
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);
    aDc.SetBrush(wxBrush(IsSelected(aN) ? pal.accentSoftBg : pal.surfaceBg));
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.DrawRectangle(aRect);
}

void CategoryTreeListBox::OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner || aN >= m_owner->m_catTreeRows.size()) return;
    const auto&           row = m_owner->m_catTreeRows[aN];
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);
    const bool            sel = IsSelected(aN);

    aDc.SetBackgroundMode(wxTRANSPARENT);

    if (sel)
    {
        aDc.SetBrush(wxBrush(pal.accent));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRoundedRectangle(aRect.x + FromDIP(3), aRect.y + FromDIP(5),
                                 FromDIP(3), (std::max)(4, aRect.height - FromDIP(10)), 1.5);
    }

    const int indent = FromDIP(row.depth > 0 ? 22 : 8);
    const wxFont fn = LixteenMakeRoleFont(
        row.depth > 0 ? LIXTEEN_FONT_ROLE::BODY_SECONDARY : LIXTEEN_FONT_ROLE::CONTROL,
        (sel || row.code.empty()) ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);

    if (row.has_children)
    {
        // Geometric disclosure marks work with fonts missing triangle glyphs.
        const int cx = aRect.x + indent + FromDIP(5);
        const int cy = aRect.y + aRect.height / 2;
        const int r = FromDIP(3);
        const int h = FromDIP(2);
        const wxDCPenChanger pen(aDc, wxPen(sel ? pal.accent : pal.textSecondary, FromDIP(2)));
        if (row.expanded)
        {
            const wxPoint down[] = {{cx - r, cy - h}, {cx, cy + h}, {cx + r, cy - h}};
            aDc.DrawLines(3, down);
        }
        else
        {
            const wxPoint right[] = {{cx - h, cy - r}, {cx + h, cy}, {cx - h, cy + r}};
            aDc.DrawLines(3, right);
        }
    }

    // Count pill on right
    const wxString cntTxt = wxString::Format("%d", row.part_count);
    const wxFont   cntF   = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_NORMAL);
    aDc.SetFont(cntF);
    const wxSize cntSz  = aDc.GetTextExtent(cntTxt);
    const int    rightX = aRect.GetRight() - cntSz.x - FromDIP(10);
    aDc.SetTextForeground(sel ? pal.accentSoftFg : pal.textSecondary);
    aDc.DrawText(cntTxt, rightX, aRect.y + (aRect.height - cntSz.y) / 2);

    const int textX = aRect.x + indent + (row.depth == 0 ? FromDIP(13) : FromDIP(4));
    const int clipW = (std::max)(20, rightX - textX - FromDIP(6));
    aDc.SetFont(fn);
    const int textH = aDc.GetCharHeight();
    DrawEllipsizedGdiText(aDc, fn,
                          sel ? pal.accentSoftFg : (row.depth > 0 ? pal.textToolbarIdle : pal.textPrimary),
                          Wx(row.display_name),
                          textX, aRect.y + (aRect.height - textH) / 2, clipW);
}

// ============================================================================
// GlobalSymbolListBox
// ============================================================================
GlobalSymbolListBox::GlobalSymbolListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent)
    : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
    , m_owner(aOwner)
{
    ApplyTheme(aOwner->m_dark);
    Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
        if (m_owner) m_owner->updateGlobalSymbolInspector();
    });
    Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& aEvt) {
        const int hit = VirtualHitTest(aEvt.GetPosition().y);
        if (hit != wxNOT_FOUND && m_owner &&
            static_cast<size_t>(hit) < m_owner->m_filteredSymbols.size())
        {
            SetSelection(hit);
            m_owner->updateGlobalSymbolInspector();
            const std::string symId = m_owner->m_filteredSymbols[static_cast<size_t>(hit)].symbol_id;
            if (m_owner->m_host)
            {
                if (m_owner->m_host->PlaceGlobalSymbolInSchematic(symId) &&
                    m_owner->m_mode == LIXTEEN_PARTS_DB_DIALOG::Mode::Studio &&
                    m_owner->IsShown())
                {
                    m_owner->Hide();
                    m_owner->m_host->NotifyPartsLibraryWindowHidden();
                }
            }
        }
    });
    Bind(wxEVT_RIGHT_DOWN, [this](wxMouseEvent& aEvt) {
        const wxPoint pos = aEvt.GetPosition();
        const int     hit = VirtualHitTest(pos.y);
        if (hit != wxNOT_FOUND && m_owner &&
            static_cast<size_t>(hit) < m_owner->m_filteredSymbols.size())
        {
            SetSelection(hit);
            m_owner->updateGlobalSymbolInspector();
            const std::string symId = m_owner->m_filteredSymbols[static_cast<size_t>(hit)].symbol_id;
            m_owner->openSymbolRowContextMenu(symId, this, pos);
        }
    });
    Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
        if (aEvt.GetKeyCode() == WXK_DELETE && m_owner)
        {
            m_owner->deleteSelectedGlobalSymbol();
            return;
        }
        aEvt.Skip();
    });
}

void GlobalSymbolListBox::RefreshCount()
{
    SetItemCount(m_owner ? m_owner->m_filteredSymbols.size() : 0);
    Refresh(false);
}

void GlobalSymbolListBox::ApplyTheme(bool aDark)
{
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetSelectionBackground(pal.accentSoftBg);
    Refresh(false);
}

wxCoord GlobalSymbolListBox::OnMeasureItem(size_t) const { return FromDIP(LixteenScaleUiDip(58)); }

void GlobalSymbolListBox::OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner) return;
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);
    aDc.SetBrush(wxBrush(pal.surfaceBg));
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.DrawRectangle(aRect);
    if (IsSelected(aN))
    {
        aDc.SetBrush(wxBrush(pal.accentSoftBg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRoundedRectangle(aRect.x + FromDIP(6), aRect.y + FromDIP(2),
                                 std::max(4, aRect.width - FromDIP(12)),
                                 std::max(4, aRect.height - FromDIP(4)),
                                 FromDIP(8));
    }
    else
    {
        aDc.SetPen(wxPen(pal.hairline, 1));
        aDc.DrawLine(aRect.x + FromDIP(12), aRect.GetBottom(),
                     aRect.GetRight() - FromDIP(12), aRect.GetBottom());
    }
}

void GlobalSymbolListBox::OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner || aN >= m_owner->m_filteredSymbols.size()) return;
    const auto&           rec = m_owner->m_filteredSymbols[aN];
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);

    const wxFont      badgeFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);
    const std::string pfx       = rec.reference_prefix.empty() ? "U" : rec.reference_prefix;
    const int         bw        = DrawGdiPillBadge(
        aDc, badgeFont, Wx(pfx),
        aRect.x + FromDIP(12), aRect.y + FromDIP(8), FromDIP(18),
        pal.accentSoftBg, wxColour(), pal.accentSoftFg, FromDIP(6));

    int rightCursor = aRect.GetRight() - FromDIP(8);
    auto pushRightPill = [&](const std::string& txt, const wxColour& bg, const wxColour& bd, const wxColour& fg) {
        const wxString wxTxt = Wx(txt);
        aDc.SetFont(badgeFont);
        const wxSize tsz   = aDc.GetTextExtent(wxTxt);
        const int    pillH = FromDIP(17);
        const int    pillW = (std::max)(pillH, tsz.x + FromDIP(12));
        rightCursor -= pillW;
        DrawGdiPillBadge(aDc, badgeFont, wxTxt, rightCursor, aRect.y + FromDIP(8), pillH, bg, bd, fg, FromDIP(6));
        rightCursor -= FromDIP(5);
    };

    const std::string srcTxt = (rec.source_kind == "lcsc") ? "立创" :
                               (rec.source_kind == "ai")   ? "规格书" :
                               (rec.source_kind == "user") ? "自建" : "标准";
    pushRightPill(srcTxt, pal.btnCapsuleBg, pal.btnCapsuleBorder, pal.textSecondary);

    if (rec.verify_status == "error" || rec.verify_status == "unverified")
    {
        const bool isErr = (rec.verify_status == "error");
        pushRightPill(VerifyStatusLabel(rec.verify_status),
                      isErr ? (m_owner->m_dark ? wxColour(82, 24, 28) : wxColour(254, 226, 226))
                            : (m_owner->m_dark ? wxColour(64, 46, 18) : wxColour(254, 243, 199)),
                      wxColour(), isErr ? pal.statusRed : pal.statusAmber);
    }

    const int reuseCnt = m_owner->m_host ? m_owner->m_host->GetPartsDatabase().CountPartsUsingSymbol(rec.symbol_id) : 0;
    if (reuseCnt > 0)
    {
        pushRightPill("复用 " + std::to_string(reuseCnt),
                      m_owner->m_dark ? wxColour(22, 56, 98) : wxColour(219, 234, 254),
                      wxColour(),
                      m_owner->m_dark ? wxColour(147, 197, 253) : wxColour(29, 78, 216));
    }
    if (rec.unit_count > 1)
    {
        pushRightPill(std::to_string(rec.unit_count) + " 分区",
                      m_owner->m_dark ? wxColour(56, 34, 82) : wxColour(237, 233, 254),
                      wxColour(),
                      m_owner->m_dark ? wxColour(196, 152, 255) : wxColour(109, 40, 217));
    }

    wxFont titleFont = GetFont();
    titleFont.SetWeight(wxFONTWEIGHT_BOLD);
    const int textLeft = aRect.x + FromDIP(16) + bw;
    const int y1       = aRect.y + FromDIP(7);
    const int clipW1   = (std::max)(24, rightCursor - textLeft - FromDIP(6));
    int       t1h      = 0;
    DrawEllipsizedGdiText(aDc, titleFont, pal.textPrimary, Wx(rec.display_name), textLeft, y1, clipW1, &t1h);

    const wxFont subFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
    std::string  sub     = rec.symbol_id + " · " + std::to_string(rec.pin_count) + "P";
    if (!rec.default_footprint_id.empty()) sub += " · " + StripLibPrefix(rec.default_footprint_id);
    const int y2     = y1 + t1h + FromDIP(4);
    const int clipW2 = (std::max)(24, aRect.width - bw - FromDIP(26));
    DrawEllipsizedGdiText(aDc, subFont, pal.textSecondary, Wx(sub), textLeft, y2, clipW2);
}

// ============================================================================
// FootprintListBox
// ============================================================================
FootprintListBox::FootprintListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent)
    : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
    , m_owner(aOwner)
{
    ApplyTheme(aOwner->m_dark);
    Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
        if (m_owner) m_owner->updateFootprintInspector();
    });
    Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& aEvt) {
        const wxPoint pos = aEvt.GetPosition();
        const wxSize  csz = GetClientSize();
        const int     hit = (pos.x >= 0 && pos.x < csz.x && pos.y >= 0 && pos.y < csz.y)
                                ? VirtualHitTest(pos.y)
                                : wxNOT_FOUND;
        if (hit != wxNOT_FOUND && m_owner &&
            static_cast<size_t>(hit) < m_owner->m_filteredFootprints.size())
        {
            SetSelection(hit);
            m_owner->updateFootprintInspector();
        }
        if (m_owner) m_owner->applySelectedFootprintOrPick();
    });
    Bind(wxEVT_RIGHT_DOWN, [this](wxMouseEvent& aEvt) {
        const wxPoint pos = aEvt.GetPosition();
        const int     hit = VirtualHitTest(pos.y);
        if (hit != wxNOT_FOUND && m_owner &&
            static_cast<size_t>(hit) < m_owner->m_filteredFootprints.size())
        {
            SetSelection(hit);
            m_owner->updateFootprintInspector();
            const std::string fpId = m_owner->m_filteredFootprints[static_cast<size_t>(hit)].footprint_id;
            m_owner->openFootprintRowContextMenu(fpId, this, pos);
        }
    });
    Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
        if (aEvt.GetKeyCode() == WXK_DELETE && m_owner)
        {
            m_owner->deleteSelectedGlobalFootprint();
            return;
        }
        aEvt.Skip();
    });
}

void FootprintListBox::RefreshCount()
{
    SetItemCount(m_owner ? m_owner->m_filteredFootprints.size() : 0);
    Refresh(false);
}

void FootprintListBox::ApplyTheme(bool aDark)
{
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetSelectionBackground(pal.accentSoftBg);
    Refresh(false);
}

wxCoord FootprintListBox::OnMeasureItem(size_t) const { return FromDIP(LixteenScaleUiDip(58)); }

void FootprintListBox::OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner) return;
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);
    aDc.SetBrush(wxBrush(pal.surfaceBg));
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.DrawRectangle(aRect);
    if (IsSelected(aN))
    {
        aDc.SetBrush(wxBrush(pal.accentSoftBg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRoundedRectangle(aRect.x + FromDIP(6), aRect.y + FromDIP(2),
                                 std::max(4, aRect.width - FromDIP(12)),
                                 std::max(4, aRect.height - FromDIP(4)),
                                 FromDIP(8));
    }
    else
    {
        aDc.SetPen(wxPen(pal.hairline, 1));
        aDc.DrawLine(aRect.x + FromDIP(12), aRect.GetBottom(),
                     aRect.GetRight() - FromDIP(12), aRect.GetBottom());
    }
}

void FootprintListBox::OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner || aN >= m_owner->m_filteredFootprints.size()) return;
    const auto&           rec = m_owner->m_filteredFootprints[aN];
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);

    const wxFont badgeFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);

    wxColour mountBg = pal.accentSoftBg;
    wxColour mountFg = pal.accentSoftFg;
    if (rec.mount_type == "THT")
    {
        mountBg = m_owner->m_dark ? wxColour(64, 48, 18) : wxColour(254, 243, 199);
        mountFg = m_owner->m_dark ? wxColour(251, 191, 36) : wxColour(180, 83, 9);
    }
    const int bw = DrawGdiPillBadge(
        aDc, badgeFont, Wx(rec.mount_type),
        aRect.x + FromDIP(12), aRect.y + FromDIP(8), FromDIP(18),
        mountBg, wxColour(), mountFg, FromDIP(6));

    int rightCursor = aRect.GetRight() - FromDIP(8);
    auto pushRightPill = [&](const std::string& txt, const wxColour& bg, const wxColour& bd, const wxColour& fg) {
        const wxString wxTxt = Wx(txt);
        aDc.SetFont(badgeFont);
        const wxSize tsz   = aDc.GetTextExtent(wxTxt);
        const int    pillH = FromDIP(17);
        const int    pillW = (std::max)(pillH, tsz.x + FromDIP(12));
        rightCursor -= pillW;
        DrawGdiPillBadge(aDc, badgeFont, wxTxt, rightCursor, aRect.y + FromDIP(8), pillH, bg, bd, fg, FromDIP(6));
        rightCursor -= FromDIP(5);
    };

    if (!rec.model_3d_path.empty() || rec.source_kind == "builtin")
    {
        const std::string ext = LowerAscii(PathToUtf8(rec.model_3d_path.extension()));
        pushRightPill(ext == ".wrl" ? "WRL" : "STEP",
                      m_owner->m_dark ? wxColour(18, 56, 36) : wxColour(220, 252, 231),
                      wxColour(), pal.statusGreen);
    }
    if (rec.body_z_mm > 0.01)
    {
        pushRightPill("H " + FormatMm(rec.body_z_mm) + "mm",
                      pal.btnCapsuleBg, pal.btnCapsuleBorder, pal.textSecondary);
    }
    if (rec.density_tier == "HD" || rec.ipc_density == "L")
    {
        pushRightPill("HD",
                      m_owner->m_dark ? wxColour(56, 34, 82) : wxColour(237, 233, 254),
                      wxColour(),
                      m_owner->m_dark ? wxColour(196, 152, 255) : wxColour(109, 40, 217));
    }
    const int reuseCnt = m_owner->m_host ? m_owner->m_host->GetPartsDatabase().CountPartsUsingFootprint(rec.footprint_id) : 0;
    if (reuseCnt > 0)
    {
        pushRightPill("复用 " + std::to_string(reuseCnt),
                      m_owner->m_dark ? wxColour(22, 56, 98) : wxColour(219, 234, 254),
                      wxColour(),
                      m_owner->m_dark ? wxColour(147, 197, 253) : wxColour(29, 78, 216));
    }

    wxFont titleFont = GetFont();
    titleFont.SetWeight(wxFONTWEIGHT_BOLD);
    const int textLeft = aRect.x + FromDIP(16) + bw;
    const int y1       = aRect.y + FromDIP(7);
    const int clipW1   = (std::max)(24, rightCursor - textLeft - FromDIP(6));
    int       t1h      = 0;
    DrawEllipsizedGdiText(aDc, titleFont, pal.textPrimary, Wx(rec.standard_code), textLeft, y1, clipW1, &t1h);

    const wxFont subFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
    std::string  sub     = std::to_string(rec.pin_count) + "P";
    if (rec.pitch_mm > 0.05) sub += " · P" + FormatMm(rec.pitch_mm) + "mm";
    if (rec.body_w_mm > 0.05 && rec.body_h_mm > 0.05)
        sub += " · " + FormatMm(rec.body_w_mm) + "×" + FormatMm(rec.body_h_mm) + "mm";
    if (!rec.kicad_fpid.empty() && rec.kicad_fpid != rec.standard_code)
        sub += " · " + rec.kicad_fpid;
    const int y2     = y1 + t1h + FromDIP(4);
    const int clipW2 = (std::max)(24, aRect.width - bw - FromDIP(24));
    DrawEllipsizedGdiText(aDc, subFont, pal.textSecondary, Wx(sub), textLeft, y2, clipW2);
}

// ============================================================================
// PartsListBox
// ============================================================================
PartsListBox::PartsListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent)
    : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
    , m_owner(aOwner)
{
    ApplyTheme(aOwner->m_dark);
    Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
        if (m_owner) m_owner->updatePartInspector(true);
    });
    Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& aEvt) {
        const wxPoint pos = aEvt.GetPosition();
        const int     hit = VirtualHitTest(pos.y);
        if (hit != wxNOT_FOUND && m_owner &&
            static_cast<size_t>(hit) < m_owner->m_filteredParts.size() &&
            pos.x >= FromDIP(6) && pos.x <= FromDIP(30))
        {
            const std::string pid = m_owner->m_filteredParts[static_cast<size_t>(hit)].part_id;
            m_owner->toggleFavoritePartById(pid);
            return;
        }
        aEvt.Skip();
    });
    Bind(wxEVT_RIGHT_DOWN, [this](wxMouseEvent& aEvt) {
        const wxPoint pos = aEvt.GetPosition();
        const int     hit = VirtualHitTest(pos.y);
        if (hit != wxNOT_FOUND && m_owner &&
            static_cast<size_t>(hit) < m_owner->m_filteredParts.size())
        {
            SetSelection(hit);
            m_owner->updatePartInspector(true);
            const std::string pid = m_owner->m_filteredParts[static_cast<size_t>(hit)].part_id;
            m_owner->openPartRowContextMenu(pid, this, pos);
        }
    });
    Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
        if (aEvt.GetKeyCode() == WXK_DELETE && m_owner)
        {
            m_owner->deleteSelectedPart();
            return;
        }
        aEvt.Skip();
    });
    Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent& aEvt) {
        const wxPoint pos = aEvt.GetPosition();
        if (pos.x >= FromDIP(6) && pos.x <= FromDIP(30)) return;
        const wxSize  csz = GetClientSize();
        const int     hit = (pos.x >= 0 && pos.x < csz.x && pos.y >= 0 && pos.y < csz.y)
                                ? VirtualHitTest(pos.y)
                                : wxNOT_FOUND;
        if (hit != wxNOT_FOUND && m_owner &&
            static_cast<size_t>(hit) < m_owner->m_filteredParts.size())
        {
            SetSelection(hit);
            m_owner->updatePartInspector(true);
        }
        if (m_owner)
        {
            if (m_owner->m_mode == LIXTEEN_PARTS_DB_DIALOG::Mode::FootprintPicker)
                m_owner->applySelectedFootprintOrPick();
            else
                m_owner->placeSelectedPartOnSchematicCanvas(false);
        }
    });
}

void PartsListBox::RefreshCount()
{
    SetItemCount(m_owner ? m_owner->m_filteredParts.size() : 0);
    Refresh(false);
}

void PartsListBox::ApplyTheme(bool aDark)
{
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetSelectionBackground(pal.accentSoftBg);
    Refresh(false);
}

wxCoord PartsListBox::OnMeasureItem(size_t) const { return FromDIP(LixteenScaleUiDip(62)); }

void PartsListBox::OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner) return;
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);
    aDc.SetBrush(wxBrush(pal.surfaceBg));
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.DrawRectangle(aRect);
    if (IsSelected(aN))
    {
        aDc.SetBrush(wxBrush(pal.accentSoftBg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRoundedRectangle(aRect.x + FromDIP(6), aRect.y + FromDIP(2),
                                 std::max(4, aRect.width - FromDIP(12)),
                                 std::max(4, aRect.height - FromDIP(4)),
                                 FromDIP(8));
    }
    else
    {
        aDc.SetPen(wxPen(pal.hairline, 1));
        aDc.DrawLine(aRect.x + FromDIP(12), aRect.GetBottom(),
                     aRect.GetRight() - FromDIP(12), aRect.GetBottom());
    }
}

void PartsListBox::OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner || aN >= m_owner->m_filteredParts.size()) return;
    const auto&           p   = m_owner->m_filteredParts[aN];
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);

    const wxFont badgeFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);

    int rightCursor = aRect.GetRight() - FromDIP(8);
    auto pushRightPill = [&](const std::string& txt, const wxColour& bg, const wxColour& bd, const wxColour& fg) {
        const wxString wxTxt = Wx(txt);
        aDc.SetFont(badgeFont);
        const wxSize tsz   = aDc.GetTextExtent(wxTxt);
        const int    pillH = FromDIP(17);
        const int    pillW = (std::max)(pillH, tsz.x + FromDIP(12));
        rightCursor -= pillW;
        DrawGdiPillBadge(aDc, badgeFont, wxTxt, rightCursor, aRect.y + FromDIP(8), pillH, bg, bd, fg, FromDIP(6));
        rightCursor -= FromDIP(5);
    };

    if (!p.lcsc_part.empty())
    {
        const bool isBasic = (LowerAscii(p.jlcpcb_class) == "basic");
        pushRightPill(p.lcsc_part,
                      isBasic ? (m_owner->m_dark ? wxColour(18, 56, 36) : wxColour(220, 252, 231))
                              : (m_owner->m_dark ? wxColour(64, 46, 18) : wxColour(254, 243, 199)),
                      wxColour(), isBasic ? pal.statusGreen : pal.statusAmber);
    }
    if (p.height_mm > 0.01)
    {
        pushRightPill("H " + FormatMm(p.height_mm) + "mm",
                      pal.btnCapsuleBg, pal.btnCapsuleBorder, pal.textSecondary);
    }
    const std::string effVerify = p.footprint_id.empty() ? "error" : p.verify_status;
    if (effVerify == "error" || effVerify == "unverified")
    {
        const bool isErr = (effVerify == "error");
        pushRightPill(VerifyStatusLabel(effVerify),
                      isErr ? (m_owner->m_dark ? wxColour(82, 24, 28) : wxColour(254, 226, 226))
                            : (m_owner->m_dark ? wxColour(64, 46, 18) : wxColour(254, 243, 199)),
                      wxColour(), isErr ? pal.statusRed : pal.statusAmber);
    }

    // Clickable shortcut favorite star (★ / ☆) at left column
    {
        const wxFont starFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_NORMAL);
        aDc.SetFont(starFont);
        aDc.SetBackgroundMode(wxTRANSPARENT);
        aDc.SetTextForeground(p.is_favorite ? wxColour(245, 158, 11) : pal.textSecondary);
        aDc.DrawText(Wx(p.is_favorite ? "★" : "☆"), aRect.x + FromDIP(11), aRect.y + FromDIP(7));
    }

    // Line 1: Bold clean component name ONLY
    const int          textLeft  = aRect.x + FromDIP(31);
    const wxFont       titleFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_BOLD);
    const std::string  head      = FormatCleanPartDisplayName(p);
    const int          y1        = aRect.y + FromDIP(7);
    const int          clipW1    = (std::max)(24, rightCursor - textLeft - FromDIP(6));
    int                h1h       = 0;
    DrawEllipsizedGdiText(aDc, titleFont, pal.textPrimary, Wx(head), textLeft, y1, clipW1, &h1h);

    // Line 2: [Package] + concise specs + O(1) AVL vendor count
    const int         y2     = y1 + h1h + FromDIP(4);
    const std::string pkgTxt = p.package_code.empty() ? StripLibPrefix(p.footprint_id) : p.package_code;
    int               pkgW   = 0;
    if (!pkgTxt.empty())
    {
        pkgW = DrawGdiPillBadge(aDc, badgeFont, Wx(pkgTxt),
                                textLeft, y2, FromDIP(LixteenScaleUiDip(16)),
                                pal.btnCapsuleBg, pal.btnCapsuleBorder, pal.accentSoftFg, FromDIP(5));
        pkgW += FromDIP(6);
    }

    const wxFont subFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
    std::string  sub     = FormatCleanPartSubtitle(p);
    if (m_owner->m_host)
    {
        const int altCnt = m_owner->m_host->GetPartsDatabase().CountPartAlternates(p.part_id);
        if (altCnt > 1)
        {
            if (!sub.empty()) sub += " · ";
            sub += "含 " + std::to_string(altCnt) + " 家厂商";
        }
    }
    const int clipW2 = (std::max)(20, aRect.width - FromDIP(31) - pkgW - FromDIP(10));
    DrawEllipsizedGdiText(aDc, subFont, pal.textSecondary, Wx(sub), textLeft + pkgW, y2, clipW2);
}

// ============================================================================
// SchParamsListBox
// ============================================================================
SchParamsListBox::SchParamsListBox(LIXTEEN_PARTS_DB_DIALOG* aOwner, wxWindow* aParent)
    : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
    , m_owner(aOwner)
{
    ApplyTheme(aOwner->m_dark);
    Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
        if (m_owner) m_owner->loadSelectedSchRowIntoEditor();
    });
    Bind(wxEVT_LEFT_DOWN, &SchParamsListBox::onLeftDown, this);
}

void SchParamsListBox::RefreshCount()
{
    SetItemCount(m_owner ? m_owner->m_filteredSchIndices.size() : 0);
    Refresh(false);
}

void SchParamsListBox::ApplyTheme(bool aDark)
{
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.surfaceBg);
    SetSelectionBackground(pal.accentSoftBg);
    Refresh(false);
}

wxCoord SchParamsListBox::OnMeasureItem(size_t) const { return FromDIP(LixteenScaleUiDip(40)); }

void SchParamsListBox::OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner) return;
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);
    aDc.SetBrush(wxBrush(IsSelected(aN) ? pal.accentSoftBg : pal.surfaceBg));
    aDc.SetPen(*wxTRANSPARENT_PEN);
    aDc.DrawRectangle(aRect);
    aDc.SetPen(wxPen(pal.hairline, 1));
    aDc.DrawLine(aRect.x + FromDIP(8), aRect.GetBottom(),
                 aRect.GetRight() - FromDIP(8), aRect.GetBottom());
}

void SchParamsListBox::OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aN) const
{
    if (!m_owner || aN >= m_owner->m_filteredSchIndices.size()) return;
    const auto&           row = m_owner->m_schRows[m_owner->m_filteredSchIndices[aN]];
    const MacThemePalette pal = GetMacPalette(m_owner->m_dark);

    const int x0     = aRect.x + FromDIP(10);
    const int wRef   = FromDIP(60);
    const int wSheet = FromDIP(90);
    const int wVal   = FromDIP(95);
    const int wFp    = FromDIP(185);
    const int wLcsc  = FromDIP(92);
    const int wMpn   = FromDIP(165);
    const int wStat  = FromDIP(74);
    const int xRef   = x0;
    const int xSheet = xRef + wRef;
    const int xVal   = xSheet + wSheet;
    const int xFp    = xVal + wVal;
    const int xLcsc  = xFp + wFp;
    const int xMpn   = xLcsc + wLcsc;
    const int xSpecs = xMpn + wMpn;
    const int xStat  = aRect.GetRight() - FromDIP(10) - wStat;
    const int wSpecs = (std::max)(40, xStat - xSpecs - FromDIP(6));

    wxFont boldFont = GetFont();
    boldFont.SetWeight(wxFONTWEIGHT_SEMIBOLD);
    wxFont       normFont = GetFont();
    const wxFont smFont   = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY);

    auto drawCell = [&](const std::string& txt, int cx, int cw, const wxFont& fn, const wxColour& fg) {
        DrawEllipsizedGdiText(aDc, fn, fg, Wx(txt), cx, aRect.y + FromDIP(11), cw - FromDIP(6));
    };

    drawCell(row.ref, xRef, wRef, boldFont, row.is_selected ? pal.accent : pal.textPrimary);
    drawCell(row.sheet_name, xSheet, wSheet, smFont, pal.textSecondary);
    drawCell(row.value, xVal, wVal, normFont, pal.textPrimary);

    const bool     hasFp = !TrimAscii(row.footprint).empty();
    const wxColour fpBg  = hasFp ? pal.btnCapsuleBg
                                 : (m_owner->m_dark ? wxColour(64, 42, 16) : wxColour(254, 243, 199));
    const wxColour fpBd  = hasFp ? pal.btnCapsuleBorder : pal.statusAmber;
    const wxColour fpFg  = hasFp ? pal.textPrimary : pal.statusAmber;
    aDc.SetBrush(wxBrush(fpBg));
    aDc.SetPen(wxPen(fpBd, 1));
    aDc.DrawRoundedRectangle(xFp, aRect.y + FromDIP(7), wFp - FromDIP(10), FromDIP(24), FromDIP(6));
    const std::string fpDisp = StripLibPrefix(row.footprint);
    drawCell(hasFp ? fpDisp : "未指派 · 点选", xFp + FromDIP(7), wFp - FromDIP(16), smFont, fpFg);

    drawCell(row.lcsc_part.empty() ? "-" : row.lcsc_part,
             xLcsc, wLcsc, boldFont,
             row.lcsc_part.empty() ? pal.textSecondary : pal.statusGreen);
    std::string mpnTxt = row.mpn;
    if (!row.manufacturer.empty()) mpnTxt += (mpnTxt.empty() ? "" : " / ") + row.manufacturer;
    drawCell(mpnTxt.empty() ? "-" : mpnTxt, xMpn, wMpn, smFont, pal.textSecondary);
    drawCell(row.specs.empty() ? "-" : row.specs, xSpecs, wSpecs, smFont, pal.textSecondary);

    std::string statTxt = "待补全";
    wxColour    statBg  = pal.btnCapsuleBg;
    wxColour    statFg  = pal.textSecondary;
    if (row.dnp)
    {
        statTxt = "DNP";
        statBg  = m_owner->m_dark ? wxColour(64, 42, 16) : wxColour(254, 243, 199);
        statFg  = pal.statusAmber;
    }
    else if (row.has_stale_conflict)
    {
        statTxt = "复制冲突";
        statBg  = m_owner->m_dark ? wxColour(82, 24, 28) : wxColour(254, 226, 226);
        statFg  = pal.statusRed;
    }
    else if (row.dirty)
    {
        statTxt = "待应用";
        statBg  = pal.accentSoftBg;
        statFg  = pal.accentSoftFg;
    }
    else if (hasFp && !row.lcsc_part.empty())
    {
        statTxt = "已完整";
        statBg  = m_owner->m_dark ? wxColour(18, 56, 36) : wxColour(220, 252, 231);
        statFg  = pal.statusGreen;
    }
    DrawGdiPillBadge(aDc, smFont, Wx(statTxt),
                     xStat, aRect.y + FromDIP(9), FromDIP(20), statBg, wxColour(), statFg, FromDIP(8));
}

void SchParamsListBox::onLeftDown(wxMouseEvent& aEvt)
{
    const int hit = VirtualHitTest(aEvt.GetPosition().y);
    if (hit >= 0 && m_owner)
    {
        SetSelection(hit);
        m_owner->loadSelectedSchRowIntoEditor();
        const int xFpLeft  = FromDIP(10 + 60 + 90 + 95);
        const int xFpRight = xFpLeft + FromDIP(185 - 10);
        if (aEvt.GetPosition().x >= xFpLeft && aEvt.GetPosition().x <= xFpRight)
        {
            m_owner->pickFootprintForSelectedSchRow();
            return;
        }
    }
    aEvt.Skip();
}

}  // namespace lixteen::wb
