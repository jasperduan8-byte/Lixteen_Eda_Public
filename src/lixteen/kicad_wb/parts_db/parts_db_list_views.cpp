#include "kicad_wb/parts_db/parts_db_internal.h"

namespace lixteen::wb
{
using namespace lixteen::wb::parts_db_detail;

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

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    if (sel)
    {
        gc->SetBrush(wxBrush(pal.accent));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawRoundedRectangle(aRect.x + FromDIP(3), aRect.y + FromDIP(5),
                                 FromDIP(3), aRect.height - FromDIP(10), 1.5);
    }

    const int indent = FromDIP(row.depth > 0 ? 22 : 8);
    const wxFont fn = LixteenMakeRoleFont(
        row.depth > 0 ? LIXTEEN_FONT_ROLE::BODY_SECONDARY : LIXTEEN_FONT_ROLE::CONTROL,
        (sel || row.code.empty()) ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);

    if (row.has_children)
    {
        const wxFont chevF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        gc->SetFont(chevF, pal.textSecondary);
        gc->DrawText(Wx(row.expanded ? "▾" : "▸"), aRect.x + indent, aRect.y + FromDIP(6));
    }

    // Count pill on right
    const wxString cntTxt = wxString::Format("%d", row.part_count);
    const wxFont cntF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_NORMAL);
    gc->SetFont(cntF, sel ? pal.accentSoftFg : pal.textSecondary);
    double cw = 0, ch = 0, cd = 0, ce = 0;
    gc->GetTextExtent(cntTxt, &cw, &ch, &cd, &ce);
    const double rightX = aRect.GetRight() - cw - FromDIP(10);
    gc->DrawText(cntTxt, rightX, aRect.y + (aRect.height - ch) * 0.5);

    const double textX = aRect.x + indent + (row.depth == 0 ? FromDIP(13) : FromDIP(4));
    const double clipW = (std::max)(20.0, rightX - textX - FromDIP(6));
    gc->SetFont(fn, sel ? pal.accentSoftFg : (row.depth > 0 ? pal.textToolbarIdle : pal.textPrimary));
    gc->Clip(textX, aRect.y, clipW, aRect.height);
    double tw = 0, th = 0;
    gc->GetTextExtent(Wx(row.display_name), &tw, &th, &cd, &ce);
    gc->DrawText(Wx(row.display_name), textX, aRect.y + (aRect.height - th) * 0.5);
    gc->ResetClip();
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
                (void)m_owner->m_host->PlaceGlobalSymbolInSchematic(symId);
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
        if (std::unique_ptr<wxGraphicsContext> gc{wxGraphicsContext::CreateFromUnknownDC(aDc)})
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetBrush(wxBrush(pal.accentSoftBg));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(aRect.x + FromDIP(6), aRect.y + FromDIP(2),
                                     std::max(4, aRect.width - FromDIP(12)),
                                     std::max(4, aRect.height - FromDIP(4)),
                                     FromDIP(8));
        }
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

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    const wxFont badgeFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);

    const std::string pfx = rec.reference_prefix.empty() ? "U" : rec.reference_prefix;
    double bw = 0.0;
    DrawPillBadge(*gc, badgeFont, Wx(pfx),
                  aRect.x + FromDIP(12), aRect.y + FromDIP(8), FromDIP(18),
                  pal.accentSoftBg, wxColour(), pal.accentSoftFg, FromDIP(6), &bw);

    double rightCursor = aRect.GetRight() - FromDIP(8);
    auto pushRightPill = [&](const std::string& txt, const wxColour& bg, const wxColour& bd, const wxColour& fg) {
        gc->SetFont(badgeFont, fg);
        double tw = 0, th = 0, td = 0, te = 0;
        gc->GetTextExtent(Wx(txt), &tw, &th, &td, &te);
        const double w = tw + FromDIP(12);
        rightCursor -= w;
        DrawPillBadge(*gc, badgeFont, Wx(txt), rightCursor, aRect.y + FromDIP(8), FromDIP(17),
                      bg, bd, fg, FromDIP(6));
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
    gc->SetFont(titleFont, pal.textPrimary);
    double t1w = 0.0, t1h = 0.0;
    gc->GetTextExtent(Wx(rec.display_name), &t1w, &t1h);
    const double y1    = aRect.y + FromDIP(7);
    const double clipW = (std::max)(24.0, rightCursor - (aRect.x + FromDIP(16) + bw) - FromDIP(6));
    gc->Clip(aRect.x + FromDIP(16) + bw, aRect.y + FromDIP(2), clipW, t1h + FromDIP(8));
    gc->DrawText(Wx(rec.display_name), aRect.x + FromDIP(16) + bw, y1);
    gc->ResetClip();

    const wxFont subFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
    gc->SetFont(subFont, pal.textSecondary);
    std::string sub = rec.symbol_id + " · " + std::to_string(rec.pin_count) + "P";
    if (!rec.default_footprint_id.empty()) sub += " · " + StripLibPrefix(rec.default_footprint_id);
    const double y2 = y1 + t1h + FromDIP(4);
    gc->Clip(aRect.x + FromDIP(16) + bw, y2 - FromDIP(2),
             (std::max)(24.0, static_cast<double>(aRect.width) - bw - FromDIP(26)),
             (std::max)(16.0, aRect.GetBottom() - y2 + FromDIP(2)));
    gc->DrawText(Wx(sub), aRect.x + FromDIP(16) + bw, y2);
    gc->ResetClip();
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
        if (std::unique_ptr<wxGraphicsContext> gc{wxGraphicsContext::CreateFromUnknownDC(aDc)})
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetBrush(wxBrush(pal.accentSoftBg));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(aRect.x + FromDIP(6), aRect.y + FromDIP(2),
                                     std::max(4, aRect.width - FromDIP(12)),
                                     std::max(4, aRect.height - FromDIP(4)),
                                     FromDIP(8));
        }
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

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    const wxFont badgeFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);

    wxColour mountBg = pal.accentSoftBg;
    wxColour mountFg = pal.accentSoftFg;
    if (rec.mount_type == "THT")
    {
        mountBg = m_owner->m_dark ? wxColour(64, 48, 18) : wxColour(254, 243, 199);
        mountFg = m_owner->m_dark ? wxColour(251, 191, 36) : wxColour(180, 83, 9);
    }
    double bw = 0.0;
    DrawPillBadge(*gc, badgeFont, Wx(rec.mount_type),
                  aRect.x + FromDIP(12), aRect.y + FromDIP(8), FromDIP(18),
                  mountBg, wxColour(), mountFg, FromDIP(6), &bw);

    double rightCursor = aRect.GetRight() - FromDIP(8);
    auto pushRightPill = [&](const std::string& txt, const wxColour& bg, const wxColour& bd, const wxColour& fg) {
        gc->SetFont(badgeFont, fg);
        double tw = 0, th = 0, td = 0, te = 0;
        gc->GetTextExtent(Wx(txt), &tw, &th, &td, &te);
        const double w = tw + FromDIP(12);
        rightCursor -= w;
        DrawPillBadge(*gc, badgeFont, Wx(txt), rightCursor, aRect.y + FromDIP(8), FromDIP(17),
                      bg, bd, fg, FromDIP(6));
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
    gc->SetFont(titleFont, pal.textPrimary);
    double t1w = 0.0, t1h = 0.0;
    gc->GetTextExtent(Wx(rec.standard_code), &t1w, &t1h);
    const double y1    = aRect.y + FromDIP(7);
    const double clipW = (std::max)(24.0, rightCursor - (aRect.x + FromDIP(16) + bw) - FromDIP(6));
    gc->Clip(aRect.x + FromDIP(16) + bw, aRect.y + FromDIP(2), clipW, t1h + FromDIP(8));
    gc->DrawText(Wx(rec.standard_code), aRect.x + FromDIP(16) + bw, y1);
    gc->ResetClip();

    const wxFont subFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
    gc->SetFont(subFont, pal.textSecondary);
    std::string sub = std::to_string(rec.pin_count) + "P";
    if (rec.pitch_mm > 0.05) sub += " · P" + FormatMm(rec.pitch_mm) + "mm";
    if (rec.body_w_mm > 0.05 && rec.body_h_mm > 0.05)
        sub += " · " + FormatMm(rec.body_w_mm) + "×" + FormatMm(rec.body_h_mm) + "mm";
    if (!rec.kicad_fpid.empty() && rec.kicad_fpid != rec.standard_code)
        sub += " · " + rec.kicad_fpid;
    const double y2 = y1 + t1h + FromDIP(4);
    gc->Clip(aRect.x + FromDIP(16) + bw, y2 - FromDIP(2),
             (std::max)(24.0, static_cast<double>(aRect.width) - bw - FromDIP(24)),
             (std::max)(16.0, aRect.GetBottom() - y2 + FromDIP(2)));
    gc->DrawText(Wx(sub), aRect.x + FromDIP(16) + bw, y2);
    gc->ResetClip();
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
        if (m_owner) m_owner->placeSelectedPartOnSchematicCanvas(false);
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
        if (std::unique_ptr<wxGraphicsContext> gc{wxGraphicsContext::CreateFromUnknownDC(aDc)})
        {
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
            gc->SetBrush(wxBrush(pal.accentSoftBg));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(aRect.x + FromDIP(6), aRect.y + FromDIP(2),
                                     std::max(4, aRect.width - FromDIP(12)),
                                     std::max(4, aRect.height - FromDIP(4)),
                                     FromDIP(8));
        }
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

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

    const wxFont badgeFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BADGE_MICRO);

    double rightCursor = aRect.GetRight() - FromDIP(8);
    auto pushRightPill = [&](const std::string& txt, const wxColour& bg, const wxColour& bd, const wxColour& fg) {
        gc->SetFont(badgeFont, fg);
        double tw = 0, th = 0, td = 0, te = 0;
        gc->GetTextExtent(Wx(txt), &tw, &th, &td, &te);
        const double w = tw + FromDIP(12);
        rightCursor -= w;
        DrawPillBadge(*gc, badgeFont, Wx(txt), rightCursor, aRect.y + FromDIP(8), FromDIP(17),
                      bg, bd, fg, FromDIP(6));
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
        gc->SetFont(starFont, p.is_favorite ? wxColour(245, 158, 11) : pal.textSecondary);
        gc->DrawText(Wx(p.is_favorite ? "★" : "☆"), aRect.x + FromDIP(11), aRect.y + FromDIP(7));
    }

    // Line 1: Bold clean component name ONLY
    const int textLeft = aRect.x + FromDIP(31);
    const wxFont titleFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_BOLD);
    gc->SetFont(titleFont, pal.textPrimary);
    const std::string head = FormatCleanPartDisplayName(p);
    double h1w = 0.0, h1h = 0.0;
    gc->GetTextExtent(Wx(head), &h1w, &h1h);
    const double y1    = aRect.y + FromDIP(7);
    const double clipW = (std::max)(24.0, rightCursor - textLeft - FromDIP(6));
    gc->Clip(textLeft, aRect.y + FromDIP(2), clipW, h1h + FromDIP(8));
    gc->DrawText(Wx(head), textLeft, y1);
    gc->ResetClip();

    // Line 2: [Package] + concise specs + AVL vendor count
    const double y2 = y1 + h1h + FromDIP(4);
    const std::string pkgTxt = p.package_code.empty() ? StripLibPrefix(p.footprint_id) : p.package_code;
    double pkgW = 0.0;
    if (!pkgTxt.empty())
    {
        DrawPillBadge(*gc, badgeFont, Wx(pkgTxt),
                      textLeft, y2, FromDIP(LixteenScaleUiDip(16)),
                      pal.btnCapsuleBg, pal.btnCapsuleBorder, pal.accentSoftFg, FromDIP(5), &pkgW);
        pkgW += FromDIP(6);
    }

    const wxFont subFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
    gc->SetFont(subFont, pal.textSecondary);
    std::string sub = FormatCleanPartSubtitle(p);
    if (m_owner->m_host)
    {
        const auto alts = m_owner->m_host->GetPartsDatabase().GetPartAlternates(p.part_id);
        if (alts.size() > 1)
        {
            if (!sub.empty()) sub += " · ";
            sub += "含 " + std::to_string(alts.size()) + " 家厂商";
        }
    }
    gc->Clip(textLeft + pkgW, y2 - FromDIP(2),
             (std::max)(20.0, static_cast<double>(aRect.width) - FromDIP(31) - pkgW - FromDIP(10)),
             (std::max)(16.0, aRect.GetBottom() - y2 + FromDIP(2)));
    gc->DrawText(Wx(sub), textLeft + pkgW, y2);
    gc->ResetClip();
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

    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
    if (!gc) return;
    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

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
    wxFont normFont = GetFont();
    const wxFont smFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY);

    auto drawCell = [&](const std::string& txt, int cx, int cw, const wxFont& fn, const wxColour& fg) {
        gc->SetFont(fn, fg);
        gc->Clip(cx, aRect.y, cw - FromDIP(6), aRect.height);
        gc->DrawText(Wx(txt), cx, aRect.y + FromDIP(11));
        gc->ResetClip();
    };

    drawCell(row.ref, xRef, wRef, boldFont, row.is_selected ? pal.accent : pal.textPrimary);
    drawCell(row.sheet_name, xSheet, wSheet, smFont, pal.textSecondary);
    drawCell(row.value, xVal, wVal, normFont, pal.textPrimary);

    const bool     hasFp = !TrimAscii(row.footprint).empty();
    const wxColour fpBg  = hasFp ? pal.btnCapsuleBg
                                 : (m_owner->m_dark ? wxColour(64, 42, 16) : wxColour(254, 243, 199));
    const wxColour fpBd  = hasFp ? pal.btnCapsuleBorder : pal.statusAmber;
    const wxColour fpFg  = hasFp ? pal.textPrimary : pal.statusAmber;
    gc->SetBrush(wxBrush(fpBg));
    gc->SetPen(wxPen(fpBd, 1.0));
    gc->DrawRoundedRectangle(xFp, aRect.y + FromDIP(7), wFp - FromDIP(10), FromDIP(24), FromDIP(6));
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
    DrawPillBadge(*gc, smFont, Wx(statTxt),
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
