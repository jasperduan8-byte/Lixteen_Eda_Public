#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_server_git_dialog.h"

#include <paths.h>
#include <wx/choicdlg.h>
#include <wx/dcbuffer.h>
#include <wx/dirdlg.h>
#include <wx/graphics.h>
#include <wx/file.h>
#include <wx/utils.h>

using namespace lixteen::wb::host_detail;
using lixteen::wb::Wx;


bool LIXTEEN_WORKBENCH_HOST::ShowNewProjectModal(bool aAutoCancelForTest,
                                                 bool* aOutZeroLegacyControls)
{
    if (aOutZeroLegacyControls)
    {
        *aOutZeroLegacyControls = false;
    }
    if (!m_managerFrame)
    {
        return false;
    }

    // ---- Custom crisp vector-drawn controls for 3-column Create Project dialog ----
    class NewProjectLocationPanel : public wxPanel
    {
    public:
        NewProjectLocationPanel(wxWindow* aParent,
                                const lixteen::wb::MacThemePalette& aPal,
                                bool aDark,
                                std::function<void(int)> aOnSelect)
            : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
              m_pal(aPal),
              m_dark(aDark),
              m_onSelect(std::move(aOnSelect))
        {
            SetBackgroundStyle(wxBG_STYLE_PAINT);
            SetBackgroundColour(m_pal.chromeBg);
            SetMinSize(wxSize(FromDIP(166), FromDIP(240)));
            Bind(wxEVT_PAINT, &NewProjectLocationPanel::onPaint, this);
            Bind(wxEVT_MOTION, &NewProjectLocationPanel::onMotion, this);
            Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
                if (m_hoverIdx != -1) { m_hoverIdx = -1; Refresh(false); }
            });
            Bind(wxEVT_LEFT_DOWN, &NewProjectLocationPanel::onClick, this);
        }

        void SetSelected(int aIdx)
        {
            if (aIdx >= 0 && aIdx < 3 && m_selectedIdx != aIdx)
            {
                m_selectedIdx = aIdx;
                Refresh(false);
            }
        }
        int GetSelected() const { return m_selectedIdx; }

    private:
        wxRect rowRect(int aIdx) const
        {
            const int topY = FromDIP(26);
            const int rowH = FromDIP(40);
            const int gap  = FromDIP(4);
            const int w    = std::max(FromDIP(120), GetClientSize().GetWidth() - FromDIP(4));
            return wxRect(FromDIP(2), topY + aIdx * (rowH + gap), w, rowH);
        }

        int hitTest(const wxPoint& aPt) const
        {
            for (int i = 0; i < 3; ++i)
            {
                if (rowRect(i).Contains(aPt)) return i;
            }
            return -1;
        }

        void onMotion(wxMouseEvent& aEvt)
        {
            const int h = hitTest(aEvt.GetPosition());
            if (h != m_hoverIdx)
            {
                m_hoverIdx = h;
                SetCursor(h >= 0 ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
                Refresh(false);
            }
        }

        void onClick(wxMouseEvent& aEvt)
        {
            const int h = hitTest(aEvt.GetPosition());
            if (h >= 0)
            {
                m_selectedIdx = h;
                Refresh(false);
                if (m_onSelect) m_onSelect(h);
            }
        }

        void drawLocationIcon(wxGraphicsContext* aGc, int aIdx, double aX, double aY, double aS) const
        {
            if (aIdx == 0)
            {
                // Cloud / Trusted Server icon (soft azure blue)
                aGc->SetPen(wxNullPen);
                aGc->SetBrush(wxBrush(wxColour(46, 152, 236)));
                wxGraphicsPath p = aGc->CreatePath();
                p.AddCircle(aX + aS * 0.36, aY + aS * 0.56, aS * 0.24);
                p.AddCircle(aX + aS * 0.54, aY + aS * 0.42, aS * 0.28);
                p.AddCircle(aX + aS * 0.72, aY + aS * 0.58, aS * 0.21);
                p.AddRoundedRectangle(aX + aS * 0.16, aY + aS * 0.54, aS * 0.68, aS * 0.26, aS * 0.12);
                aGc->FillPath(p);
                // Crisp subtle highlight
                aGc->SetBrush(wxBrush(wxColour(106, 194, 255, 160)));
                aGc->DrawEllipse(aX + aS * 0.38, aY + aS * 0.26, aS * 0.22, aS * 0.16);
            }
            else if (aIdx == 1)
            {
                // Version Control (Git): warm amber folder + cyan upward arrow
                aGc->SetPen(wxNullPen);
                aGc->SetBrush(wxBrush(wxColour(240, 184, 52)));
                aGc->DrawRoundedRectangle(aX + aS * 0.10, aY + aS * 0.22, aS * 0.34, aS * 0.18, aS * 0.06);
                aGc->DrawRoundedRectangle(aX + aS * 0.10, aY + aS * 0.30, aS * 0.78, aS * 0.52, aS * 0.09);
                aGc->SetBrush(wxBrush(wxColour(250, 206, 86)));
                aGc->DrawRoundedRectangle(aX + aS * 0.10, aY + aS * 0.38, aS * 0.78, aS * 0.44, aS * 0.08);
                // Upward sync arrow
                aGc->SetBrush(wxBrush(wxColour(32, 144, 224)));
                wxGraphicsPath arr = aGc->CreatePath();
                arr.MoveToPoint(aX + aS * 0.58, aY + aS * 0.44);
                arr.AddLineToPoint(aX + aS * 0.78, aY + aS * 0.64);
                arr.AddLineToPoint(aX + aS * 0.65, aY + aS * 0.64);
                arr.AddLineToPoint(aX + aS * 0.65, aY + aS * 0.88);
                arr.AddLineToPoint(aX + aS * 0.51, aY + aS * 0.88);
                arr.AddLineToPoint(aX + aS * 0.51, aY + aS * 0.64);
                arr.AddLineToPoint(aX + aS * 0.38, aY + aS * 0.64);
                arr.CloseSubpath();
                aGc->FillPath(arr);
            }
            else
            {
                // Local Projects: crisp monitor display + stand
                const wxColour frameCol = m_dark ? wxColour(210, 220, 232) : wxColour(36, 44, 56);
                aGc->SetPen(wxNullPen);
                aGc->SetBrush(wxBrush(frameCol));
                aGc->DrawRoundedRectangle(aX + aS * 0.10, aY + aS * 0.16, aS * 0.80, aS * 0.56, aS * 0.08);
                // Screen glow
                aGc->SetBrush(wxBrush(wxColour(54, 166, 228)));
                aGc->DrawRoundedRectangle(aX + aS * 0.18, aY + aS * 0.24, aS * 0.64, aS * 0.40, aS * 0.04);
                // Stand
                aGc->SetBrush(wxBrush(frameCol));
                aGc->DrawRectangle(aX + aS * 0.44, aY + aS * 0.72, aS * 0.12, aS * 0.10);
                aGc->DrawRoundedRectangle(aX + aS * 0.28, aY + aS * 0.80, aS * 0.44, aS * 0.08, aS * 0.04);
            }
        }

        void onPaint(wxPaintEvent&)
        {
            wxAutoBufferedPaintDC dc(this);
            const wxSize          sz = GetClientSize();
            dc.SetBrush(wxBrush(m_pal.chromeBg));
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));

            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;

            const wxFont capFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD);
            gc->SetFont(capFont, m_pal.textSecondary);
            gc->DrawText(Wx("存储位置"), FromDIP(8), FromDIP(4));

            static const char* const kLabels[3] = {
                "可信服务器",
                "版本控制 (Git)",
                "本地工程",
            };

            wxFont itemFont = GetFont();
            itemFont.SetWeight(wxFONTWEIGHT_NORMAL);
            wxFont selFont = itemFont;
            selFont.SetWeight(wxFONTWEIGHT_SEMIBOLD);

            const wxColour selBg = m_dark ? wxColour(48, 56, 70) : wxColour(222, 226, 234);
            const wxColour hovBg = m_dark ? wxColour(38, 44, 56) : wxColour(234, 238, 244);

            for (int i = 0; i < 3; ++i)
            {
                const wxRect r = rowRect(i);
                if (i == m_selectedIdx)
                {
                    gc->SetPen(wxNullPen);
                    gc->SetBrush(wxBrush(selBg));
                    gc->DrawRoundedRectangle(r.x, r.y, r.width, r.height, FromDIP(8));
                }
                else if (i == m_hoverIdx)
                {
                    gc->SetPen(wxNullPen);
                    gc->SetBrush(wxBrush(hovBg));
                    gc->DrawRoundedRectangle(r.x, r.y, r.width, r.height, FromDIP(8));
                }

                const double icoSz = FromDIP(22);
                const double icoX  = r.x + FromDIP(10);
                const double icoY  = r.y + (r.height - icoSz) * 0.5;
                drawLocationIcon(gc.get(), i, icoX, icoY, icoSz);

                const wxString lbl = Wx(kLabels[i]);
                gc->SetFont(i == m_selectedIdx ? selFont : itemFont, m_pal.textPrimary);
                double tw = 0.0, th = 0.0;
                gc->GetTextExtent(lbl, &tw, &th);
                gc->DrawText(lbl, icoX + icoSz + FromDIP(10), r.y + (r.height - th) * 0.5);
            }
        }

        lixteen::wb::MacThemePalette m_pal;
        bool                         m_dark        = false;
        int                          m_selectedIdx = 2;  // Local Projects default
        int                          m_hoverIdx    = -1;
        std::function<void(int)>     m_onSelect;
    };

    class NewProjectTypeTreePanel : public wxPanel
    {
    public:
        enum class ProjectKind
        {
            PcbEmpty = 0,     // Schematic + PCB
            SchematicOnly,    // Schematic only (no PCB yet)
            MultiSheetEmpty,  // Root Schematic + SubSheet_1 + PCB
        };

        NewProjectTypeTreePanel(wxWindow* aParent,
                                const lixteen::wb::MacThemePalette& aPal,
                                bool aDark,
                                std::function<void(ProjectKind)> aOnSelect,
                                std::function<void()> aOnActivate)
            : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
              m_pal(aPal),
              m_dark(aDark),
              m_onSelect(std::move(aOnSelect)),
              m_onActivate(std::move(aOnActivate))
        {
            SetBackgroundStyle(wxBG_STYLE_PAINT);
            SetBackgroundColour(m_pal.surfaceBg);
            SetMinSize(wxSize(FromDIP(210), FromDIP(260)));
            Bind(wxEVT_PAINT, &NewProjectTypeTreePanel::onPaint, this);
            Bind(wxEVT_MOTION, &NewProjectTypeTreePanel::onMotion, this);
            Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
                if (m_hoverRow != -1) { m_hoverRow = -1; Refresh(false); }
            });
            Bind(wxEVT_LEFT_DOWN, &NewProjectTypeTreePanel::onClick, this);
            Bind(wxEVT_LEFT_DCLICK, &NewProjectTypeTreePanel::onDClick, this);
        }

        ProjectKind GetSelectedKind() const { return m_selectedKind; }

    private:
        struct VisualRow
        {
            bool        is_group = false;
            int         group_id = 0;
            ProjectKind kind     = ProjectKind::PcbEmpty;
            std::string label;
        };

        std::vector<VisualRow> buildRows() const
        {
            std::vector<VisualRow> rows;
            rows.push_back({true, 0, ProjectKind::PcbEmpty, "PCB 工程"});
            if (m_groupExpanded[0])
            {
                rows.push_back({false, 0, ProjectKind::PcbEmpty, "<空白工程>"});
                rows.push_back({false, 0, ProjectKind::SchematicOnly, "仅原理图"});
            }
            rows.push_back({true, 1, ProjectKind::MultiSheetEmpty, "多页层次工程"});
            if (m_groupExpanded[1])
            {
                rows.push_back({false, 1, ProjectKind::MultiSheetEmpty, "<空白多页工程>"});
            }
            return rows;
        }

        int rowIndexAt(const wxPoint& aPt, const std::vector<VisualRow>& aRows) const
        {
            const int headerH = FromDIP(34);
            const int rowH    = FromDIP(28);
            const int topPad  = FromDIP(6);
            if (aPt.y < headerH + topPad) return -1;
            const int idx = (aPt.y - headerH - topPad) / rowH;
            if (idx < 0 || idx >= static_cast<int>(aRows.size())) return -1;
            return idx;
        }

        void onMotion(wxMouseEvent& aEvt)
        {
            const auto rows = buildRows();
            const int  h    = rowIndexAt(aEvt.GetPosition(), rows);
            if (h != m_hoverRow)
            {
                m_hoverRow = h;
                SetCursor(h >= 0 ? wxCursor(wxCURSOR_HAND) : wxNullCursor);
                Refresh(false);
            }
        }

        void onClick(wxMouseEvent& aEvt)
        {
            const auto rows = buildRows();
            const int  idx  = rowIndexAt(aEvt.GetPosition(), rows);
            if (idx < 0) return;
            const auto& r = rows[static_cast<std::size_t>(idx)];
            if (r.is_group)
            {
                m_groupExpanded[r.group_id] = !m_groupExpanded[r.group_id];
                Refresh(false);
            }
            else
            {
                m_selectedKind = r.kind;
                Refresh(false);
                if (m_onSelect) m_onSelect(m_selectedKind);
            }
        }

        void onDClick(wxMouseEvent& aEvt)
        {
            const auto rows = buildRows();
            const int  idx  = rowIndexAt(aEvt.GetPosition(), rows);
            if (idx < 0) return;
            const auto& r = rows[static_cast<std::size_t>(idx)];
            if (!r.is_group)
            {
                m_selectedKind = r.kind;
                Refresh(false);
                if (m_onSelect) m_onSelect(m_selectedKind);
                if (m_onActivate) m_onActivate();
            }
        }

        void onPaint(wxPaintEvent&)
        {
            wxAutoBufferedPaintDC dc(this);
            const wxSize          sz = GetClientSize();
            dc.SetBrush(wxBrush(m_pal.surfaceBg));
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));

            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;

            const int      headerH  = FromDIP(34);
            const wxColour headerBg = m_dark ? wxColour(38, 43, 52) : wxColour(243, 245, 248);
            gc->SetPen(wxNullPen);
            gc->SetBrush(wxBrush(headerBg));
            gc->DrawRectangle(0, 0, sz.GetWidth(), headerH);
            gc->SetPen(wxPen(m_pal.hairline, 1));
            gc->StrokeLine(0, headerH - 0.5, sz.GetWidth(), headerH - 0.5);

            wxFont hdrFont = GetFont();
            hdrFont.SetWeight(wxFONTWEIGHT_SEMIBOLD);
            gc->SetFont(hdrFont, m_pal.textPrimary);
            double tw = 0.0, th = 0.0;
            const wxString hdrTxt = Wx("工程类型");
            gc->GetTextExtent(hdrTxt, &tw, &th);
            gc->DrawText(hdrTxt, FromDIP(12), (headerH - th) * 0.5);

            const auto rows   = buildRows();
            const int  rowH   = FromDIP(28);
            const int  topPad = FromDIP(6);

            wxFont grpFont = GetFont();
            grpFont.SetWeight(wxFONTWEIGHT_BOLD);
            wxFont itemFont = GetFont();

            const wxColour selBg = m_dark ? wxColour(42, 118, 210) : wxColour(74, 144, 212);
            const wxColour hovBg = m_dark ? wxColour(44, 52, 64) : wxColour(236, 242, 249);

            for (int i = 0; i < static_cast<int>(rows.size()); ++i)
            {
                const auto& r = rows[static_cast<std::size_t>(i)];
                const int   y = headerH + topPad + i * rowH;

                if (r.is_group)
                {
                    // Draw crisp disclosure triangle
                    const bool   exp = m_groupExpanded[r.group_id];
                    const double cx  = FromDIP(14);
                    const double cy  = y + rowH * 0.5;
                    const double tri = FromDIP(3.5);
                    gc->SetPen(wxNullPen);
                    gc->SetBrush(wxBrush(m_pal.textPrimary));
                    wxGraphicsPath tp = gc->CreatePath();
                    if (exp)
                    {
                        // Small down-right filled triangle (matching AD style)
                        tp.MoveToPoint(cx + tri, cy - tri);
                        tp.AddLineToPoint(cx + tri, cy + tri);
                        tp.AddLineToPoint(cx - tri, cy + tri);
                    }
                    else
                    {
                        tp.MoveToPoint(cx - tri * 0.5, cy - tri);
                        tp.AddLineToPoint(cx + tri, cy);
                        tp.AddLineToPoint(cx - tri * 0.5, cy + tri);
                    }
                    tp.CloseSubpath();
                    gc->FillPath(tp);

                    const wxString gLbl = Wx(r.label);
                    gc->SetFont(grpFont, m_pal.textPrimary);
                    gc->GetTextExtent(gLbl, &tw, &th);
                    gc->DrawText(gLbl, FromDIP(24), y + (rowH - th) * 0.5);
                }
                else
                {
                    const bool selected = (r.kind == m_selectedKind);
                    const int  padX     = FromDIP(6);
                    if (selected)
                    {
                        gc->SetPen(wxNullPen);
                        gc->SetBrush(wxBrush(selBg));
                        gc->DrawRoundedRectangle(padX, y + FromDIP(1),
                                                 sz.GetWidth() - padX * 2, rowH - FromDIP(2),
                                                 FromDIP(6));
                    }
                    else if (i == m_hoverRow)
                    {
                        gc->SetPen(wxNullPen);
                        gc->SetBrush(wxBrush(hovBg));
                        gc->DrawRoundedRectangle(padX, y + FromDIP(1),
                                                 sz.GetWidth() - padX * 2, rowH - FromDIP(2),
                                                 FromDIP(6));
                    }
                    const wxString iLbl = Wx(r.label);
                    gc->SetFont(itemFont, selected ? *wxWHITE : m_pal.textPrimary);
                    gc->GetTextExtent(iLbl, &tw, &th);
                    gc->DrawText(iLbl, FromDIP(32), y + (rowH - th) * 0.5);
                }
            }
        }

        lixteen::wb::MacThemePalette     m_pal;
        bool                             m_dark             = false;
        bool                             m_groupExpanded[2] = {true, true};
        ProjectKind                      m_selectedKind     = ProjectKind::PcbEmpty;
        int                              m_hoverRow         = -1;
        std::function<void(ProjectKind)> m_onSelect;
        std::function<void()>            m_onActivate;
    };

    class ParametersDisclosureBar : public wxPanel
    {
    public:
        ParametersDisclosureBar(wxWindow* aParent,
                                const lixteen::wb::MacThemePalette& aPal,
                                bool aDark,
                                std::function<void(bool)> aOnToggle)
            : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
              m_pal(aPal),
              m_dark(aDark),
              m_onToggle(std::move(aOnToggle))
        {
            SetBackgroundStyle(wxBG_STYLE_PAINT);
            SetBackgroundColour(m_pal.surfaceBg);
            SetMinSize(wxSize(FromDIP(160), FromDIP(30)));
            Bind(wxEVT_PAINT, &ParametersDisclosureBar::onPaint, this);
            Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) {
                m_hovered = true;
                SetCursor(wxCursor(wxCURSOR_HAND));
                Refresh(false);
            });
            Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
                m_hovered = false;
                SetCursor(wxNullCursor);
                Refresh(false);
            });
            Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
                m_expanded = !m_expanded;
                Refresh(false);
                if (m_onToggle) m_onToggle(m_expanded);
            });
        }

    private:
        void onPaint(wxPaintEvent&)
        {
            wxAutoBufferedPaintDC dc(this);
            const wxSize          sz = GetClientSize();
            dc.SetBrush(wxBrush(m_pal.surfaceBg));
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));

            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;

            const wxColour barBg = m_dark
                                       ? (m_hovered ? wxColour(54, 60, 72) : wxColour(44, 49, 60))
                                       : (m_hovered ? wxColour(216, 220, 228) : wxColour(226, 229, 235));
            gc->SetPen(wxNullPen);
            gc->SetBrush(wxBrush(barBg));
            gc->DrawRoundedRectangle(0, 0, sz.GetWidth(), sz.GetHeight(), FromDIP(6));

            const double cx  = FromDIP(13);
            const double cy  = sz.GetHeight() * 0.5;
            const double tri = FromDIP(3.5);
            gc->SetBrush(wxBrush(m_pal.textPrimary));
            wxGraphicsPath tp = gc->CreatePath();
            if (m_expanded)
            {
                tp.MoveToPoint(cx - tri, cy - tri * 0.6);
                tp.AddLineToPoint(cx + tri, cy - tri * 0.6);
                tp.AddLineToPoint(cx, cy + tri);
            }
            else
            {
                tp.MoveToPoint(cx - tri * 0.6, cy - tri);
                tp.AddLineToPoint(cx + tri, cy);
                tp.AddLineToPoint(cx - tri * 0.6, cy + tri);
            }
            tp.CloseSubpath();
            gc->FillPath(tp);

            wxFont f = GetFont();
            f.SetWeight(wxFONTWEIGHT_SEMIBOLD);
            gc->SetFont(f, m_pal.textPrimary);
            const wxString txt = Wx("工程参数");
            double         tw = 0.0, th = 0.0;
            gc->GetTextExtent(txt, &tw, &th);
            gc->DrawText(txt, FromDIP(24), (sz.GetHeight() - th) * 0.5);
        }

        lixteen::wb::MacThemePalette m_pal;
        bool                         m_dark     = false;
        bool                         m_expanded = false;
        bool                         m_hovered  = false;
        std::function<void(bool)>    m_onToggle;
    };

    class InlineDotsBrowseBtn : public wxPanel
    {
    public:
        InlineDotsBrowseBtn(wxWindow* aParent,
                            const lixteen::wb::MacThemePalette& aPal,
                            bool aDark,
                            std::function<void()> aOnClick)
            : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE),
              m_pal(aPal),
              m_dark(aDark),
              m_onClick(std::move(aOnClick))
        {
            SetBackgroundStyle(wxBG_STYLE_PAINT);
            SetBackgroundColour(m_pal.inputBg);
            SetMinSize(wxSize(FromDIP(30), FromDIP(24)));
            SetToolTip(Wx("浏览目录..."));
            Bind(wxEVT_PAINT, &InlineDotsBrowseBtn::onPaint, this);
            Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) {
                m_hovered = true;
                SetCursor(wxCursor(wxCURSOR_HAND));
                Refresh(false);
            });
            Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
                m_hovered = false;
                SetCursor(wxNullCursor);
                Refresh(false);
            });
            Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
                if (m_onClick) m_onClick();
            });
        }

    private:
        void onPaint(wxPaintEvent&)
        {
            wxAutoBufferedPaintDC dc(this);
            const wxSize          sz = GetClientSize();
            dc.SetBrush(wxBrush(m_pal.inputBg));
            dc.SetPen(*wxTRANSPARENT_PEN);
            dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));

            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;

            if (m_hovered)
            {
                const wxColour hov = m_dark ? wxColour(60, 68, 82) : wxColour(230, 235, 242);
                gc->SetPen(wxNullPen);
                gc->SetBrush(wxBrush(hov));
                gc->DrawRoundedRectangle(FromDIP(2), FromDIP(2),
                                         sz.GetWidth() - FromDIP(4), sz.GetHeight() - FromDIP(4),
                                         FromDIP(5));
            }
            const double cy  = sz.GetHeight() * 0.5;
            const double cx  = sz.GetWidth() * 0.5;
            const double rad = FromDIP(1.6);
            const double sp  = FromDIP(5.0);
            gc->SetPen(wxNullPen);
            gc->SetBrush(wxBrush(m_pal.textPrimary));
            gc->DrawEllipse(cx - sp - rad, cy - rad, rad * 2.0, rad * 2.0);
            gc->DrawEllipse(cx - rad, cy - rad, rad * 2.0, rad * 2.0);
            gc->DrawEllipse(cx + sp - rad, cy - rad, rad * 2.0, rad * 2.0);
        }

        lixteen::wb::MacThemePalette m_pal;
        bool                         m_dark    = false;
        bool                         m_hovered = false;
        std::function<void()>        m_onClick;
    };

    auto hasKicadProInDir = [](const std::filesystem::path& aDir) -> bool
    {
        std::error_code ec;
        if (!std::filesystem::is_directory(aDir, ec)) return false;
        for (const auto& ent : std::filesystem::directory_iterator(aDir, ec))
        {
            if (ent.is_regular_file(ec))
            {
                std::string ext = PathToUtf8(ent.path().extension());
                for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (ext == ".kicad_pro") return true;
            }
        }
        return false;
    };

    // Resolve smart default parent folder (avoid nesting inside an existing project folder)
    std::filesystem::path defaultBaseDir;
    {
        std::error_code ec;
        const wxString  mruWx = m_managerFrame->GetMruPath();
        if (!mruWx.IsEmpty())
        {
            std::filesystem::path mruPath(mruWx.wc_str());
            if (std::filesystem::is_regular_file(mruPath, ec)) mruPath = mruPath.parent_path();
            if (std::filesystem::is_directory(mruPath, ec))
            {
                if (hasKicadProInDir(mruPath) && mruPath.has_parent_path() &&
                    mruPath.parent_path() != mruPath &&
                    std::filesystem::is_directory(mruPath.parent_path(), ec))
                {
                    defaultBaseDir = mruPath.parent_path();
                }
                else
                {
                    defaultBaseDir = mruPath;
                }
            }
        }
        if (defaultBaseDir.empty())
        {
            const wxString userDef = PATHS::GetDefaultUserProjectsPath();
            defaultBaseDir         = !userDef.IsEmpty()
                                         ? std::filesystem::path(userDef.wc_str())
                                         : std::filesystem::temp_directory_path();
        }
    }

    // Smart non-colliding default name (PCB_Project, PCB_Project_2, ...)
    std::string defaultProjName = "PCB_Project";
    {
        std::error_code ec;
        for (int idx = 1; idx <= 999; ++idx)
        {
            const std::string cand    = (idx == 1) ? "PCB_Project" : ("PCB_Project_" + std::to_string(idx));
            const auto        dirCand = defaultBaseDir / PathFromUtf8(cand);
            const auto        proCand = defaultBaseDir / PathFromUtf8(cand + ".kicad_pro");
            if (!std::filesystem::exists(dirCand, ec) && !std::filesystem::exists(proCand, ec))
            {
                defaultProjName = cand;
                break;
            }
        }
    }

    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_uiPrefs.dark_ui);
    wxDialog dlg(m_managerFrame, wxID_ANY,
                 Wx("新建工程"),
                 wxDefaultPosition,
                 wxSize(m_managerFrame->FromDIP(840), m_managerFrame->FromDIP(500)),
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetMinSize(wxSize(m_managerFrame->FromDIP(720), m_managerFrame->FromDIP(420)));
    dlg.SetBackgroundColour(pal.chromeBg);
    dlg.SetEscapeId(wxID_CANCEL);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, m_uiPrefs.dark_ui);

    auto* root = new wxBoxSizer(wxVERTICAL);

    // ---- Main 3-Column Body ----
    auto* bodyRow = new wxBoxSizer(wxHORIZONTAL);

    int                                  selectedLocation = 2;  // 0=Server, 1=Git, 2=Local
    NewProjectTypeTreePanel::ProjectKind selectedKind     = NewProjectTypeTreePanel::ProjectKind::PcbEmpty;
    bool                                 optCreateSubdir  = true;
    bool                                 optOpenSchematic = true;
    bool                                 optGitInit       = true;
    int                                  copperLayerIdx   = 0;  // 0->2L, 1->4L, 2->6L, 3->8L

    std::function<void()> refreshRightPaneFn;
    std::function<void()> tryAcceptFn;

    // Column 1: Locations Sidebar
    auto* locPanel = new NewProjectLocationPanel(
        &dlg, pal, m_uiPrefs.dark_ui,
        [&](int aLoc)
        {
            selectedLocation = aLoc;
            if (refreshRightPaneFn) refreshRightPaneFn();
        });
    bodyRow->Add(locPanel, 0, wxEXPAND | wxRIGHT, dlg.FromDIP(10));

    // Column 2: Project Type Tree Card
    auto* typeCard = new lixteen::wb::MacCardPanel(&dlg, 8);
    typeCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* typeTree = new NewProjectTypeTreePanel(
        typeCard, pal, m_uiPrefs.dark_ui,
        [&](NewProjectTypeTreePanel::ProjectKind aKind)
        {
            selectedKind = aKind;
            if (refreshRightPaneFn) refreshRightPaneFn();
        },
        [&]()
        {
            if (tryAcceptFn) tryAcceptFn();
        });
    auto* typeOuter = new wxBoxSizer(wxVERTICAL);
    typeOuter->Add(typeTree, 1, wxEXPAND | wxALL, dlg.FromDIP(1));
    typeCard->SetSizer(typeOuter);
    bodyRow->Add(typeCard, 0, wxEXPAND | wxRIGHT, dlg.FromDIP(10));

    // Column 3: Right Form Card
    auto* formCard = new lixteen::wb::MacCardPanel(&dlg, 8);
    formCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* formSizer = new wxBoxSizer(wxVERTICAL);

    auto attachFocusRing = [pal](lixteen::wb::MacCardPanel* aShell, wxTextCtrl* aCtrl)
    {
        aCtrl->Bind(wxEVT_SET_FOCUS, [aShell, pal](wxFocusEvent& e) {
            aShell->SetCardColours(pal.inputBg, pal.accent);
            aShell->Refresh(false);
            e.Skip();
        });
        aCtrl->Bind(wxEVT_KILL_FOCUS, [aShell, pal](wxFocusEvent& e) {
            aShell->SetCardColours(pal.inputBg, pal.hairline);
            aShell->Refresh(false);
            e.Skip();
        });
    };

    // Project Name
    auto* nameLbl = new wxStaticText(formCard, wxID_ANY, Wx("工程名称"));
    nameLbl->SetBackgroundColour(pal.surfaceBg);
    nameLbl->SetForegroundColour(pal.textPrimary);
    formSizer->Add(nameLbl, 0, wxBOTTOM, dlg.FromDIP(6));

    auto* nameShell = new lixteen::wb::MacCardPanel(formCard, 7);
    nameShell->SetCardColours(pal.inputBg, pal.hairline);
    auto* nameShellSizer = new wxBoxSizer(wxHORIZONTAL);
    auto* nameCtrl       = new wxTextCtrl(
        nameShell, wxID_ANY, Wx(defaultProjName),
        wxDefaultPosition, wxSize(dlg.FromDIP(300), dlg.FromDIP(22)),
        wxBORDER_NONE | wxTE_PROCESS_ENTER);
    nameCtrl->SetBackgroundColour(pal.inputBg);
    nameCtrl->SetForegroundColour(pal.textPrimary);
    nameShellSizer->Add(nameCtrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(6));
    nameShell->SetSizer(nameShellSizer);
    attachFocusRing(nameShell, nameCtrl);
    formSizer->Add(nameShell, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(14));

    // Folder (with inline `...` button inside right edge of the input box, just like AD)
    auto* dirLbl = new wxStaticText(formCard, wxID_ANY, Wx("保存目录"));
    dirLbl->SetBackgroundColour(pal.surfaceBg);
    dirLbl->SetForegroundColour(pal.textPrimary);
    formSizer->Add(dirLbl, 0, wxBOTTOM, dlg.FromDIP(6));

    auto* dirShell = new lixteen::wb::MacCardPanel(formCard, 7);
    dirShell->SetCardColours(pal.inputBg, pal.hairline);
    auto* dirShellSizer = new wxBoxSizer(wxHORIZONTAL);
    auto* dirCtrl       = new wxTextCtrl(
        dirShell, wxID_ANY, PathToWx(defaultBaseDir),
        wxDefaultPosition, wxSize(dlg.FromDIP(260), dlg.FromDIP(22)),
        wxBORDER_NONE);
    dirCtrl->SetBackgroundColour(pal.inputBg);
    dirCtrl->SetForegroundColour(pal.textPrimary);
    dirShellSizer->Add(dirCtrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, dlg.FromDIP(6));

    auto* inlineBrowseBtn = new InlineDotsBrowseBtn(
        dirShell, pal, m_uiPrefs.dark_ui,
        [&]()
        {
            wxDirDialog dd(&dlg, Wx("选择工程保存目录"), dirCtrl->GetValue());
            if (dd.ShowModal() == wxID_OK)
            {
                dirCtrl->SetValue(dd.GetPath());
                if (refreshRightPaneFn) refreshRightPaneFn();
            }
        });
    dirShellSizer->Add(inlineBrowseBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(3));
    dirShell->SetSizer(dirShellSizer);
    attachFocusRing(dirShell, dirCtrl);
    formSizer->Add(dirShell, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(6));

    // Live generated path / validation line
    auto* previewLbl = new wxStaticText(formCard, wxID_ANY, wxEmptyString,
                                        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE);
    LixteenSetWindowFontRole(previewLbl, LIXTEEN_FONT_ROLE::CAPTION);
    previewLbl->SetBackgroundColour(pal.surfaceBg);
    previewLbl->SetForegroundColour(pal.textSecondary);
    formSizer->Add(previewLbl, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(14));

    // Contextual panel for Git Version Control (shown only when Location == Git)
    auto* gitPanel = new wxPanel(formCard, wxID_ANY);
    gitPanel->SetBackgroundColour(pal.surfaceBg);
    auto* gitSizer = new wxBoxSizer(wxVERTICAL);

    auto* gitInitBtn = new lixteen::wb::MacToolbarButton(
        gitPanel, wxID_ANY, Wx("自动初始化本地 Git 仓库 (git init + .gitignore)"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    gitInitBtn->SetUseParentBg(true);
    gitInitBtn->SetMinHeightDip(30);
    gitInitBtn->SetStatusDot(true, optGitInit);
    gitInitBtn->SetActive(optGitInit);
    gitInitBtn->ApplyTheme(m_uiPrefs.dark_ui);
    gitInitBtn->Bind(wxEVT_BUTTON, [&, gitInitBtn](wxCommandEvent&) {
        optGitInit = !optGitInit;
        gitInitBtn->SetStatusDot(true, optGitInit);
        gitInitBtn->SetActive(optGitInit);
    });
    gitSizer->Add(gitInitBtn, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(8));

    auto* gitRemoteLbl = new wxStaticText(gitPanel, wxID_ANY, Wx("远端仓库地址（可选）"));
    LixteenSetWindowFontRole(gitRemoteLbl, LIXTEEN_FONT_ROLE::CAPTION);
    gitRemoteLbl->SetBackgroundColour(pal.surfaceBg);
    gitRemoteLbl->SetForegroundColour(pal.textSecondary);
    gitSizer->Add(gitRemoteLbl, 0, wxBOTTOM, dlg.FromDIP(4));

    auto* gitRemoteRow   = new wxBoxSizer(wxHORIZONTAL);
    auto* gitRemoteShell = new lixteen::wb::MacCardPanel(gitPanel, 7);
    gitRemoteShell->SetCardColours(pal.inputBg, pal.hairline);
    auto* gitRemoteShellSizer = new wxBoxSizer(wxHORIZONTAL);
    auto* gitRemoteCtrl       = new wxTextCtrl(
        gitRemoteShell, wxID_ANY, wxEmptyString,
        wxDefaultPosition, wxSize(dlg.FromDIP(180), dlg.FromDIP(20)),
        wxBORDER_NONE);
    gitRemoteCtrl->SetHint(Wx("https://... 或 git@..."));
    gitRemoteCtrl->SetBackgroundColour(pal.inputBg);
    gitRemoteCtrl->SetForegroundColour(pal.textPrimary);
    gitRemoteShellSizer->Add(gitRemoteCtrl, 1, wxALIGN_CENTER_VERTICAL | wxALL, dlg.FromDIP(5));
    gitRemoteShell->SetSizer(gitRemoteShellSizer);
    attachFocusRing(gitRemoteShell, gitRemoteCtrl);
    gitRemoteRow->Add(gitRemoteShell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

    auto* openGitMgrBtn = new lixteen::wb::MacToolbarButton(
        gitPanel, wxID_ANY, Wx("管理 Git..."),
        lixteen::wb::MacIconId::SettingsGear, lixteen::wb::MacButtonVariant::Capsule);
    openGitMgrBtn->SetUseParentBg(true);
    openGitMgrBtn->SetMinHeightDip(28);
    openGitMgrBtn->ApplyTheme(m_uiPrefs.dark_ui);
    openGitMgrBtn->Bind(wxEVT_BUTTON, [this, &dlg](wxCommandEvent&) {
        OpenServerAndGitDialog(0, &dlg);
    });
    gitRemoteRow->Add(openGitMgrBtn, 0, wxALIGN_CENTER_VERTICAL);
    gitSizer->Add(gitRemoteRow, 0, wxEXPAND);
    gitPanel->SetSizer(gitSizer);
    gitPanel->Hide();
    formSizer->Add(gitPanel, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(12));

    // Contextual panel for Trusted Server (shown only when Location == Server)
    auto* srvPanel = new wxPanel(formCard, wxID_ANY);
    srvPanel->SetBackgroundColour(pal.surfaceBg);
    auto* srvSizer   = new wxBoxSizer(wxVERTICAL);
    auto* srvInfoLbl = new wxStaticText(srvPanel, wxID_ANY, wxEmptyString);
    srvInfoLbl->SetBackgroundColour(pal.surfaceBg);
    srvInfoLbl->SetForegroundColour(pal.textSecondary);
    srvSizer->Add(srvInfoLbl, 0, wxBOTTOM, dlg.FromDIP(8));
    auto* openSrvMgrBtn = new lixteen::wb::MacToolbarButton(
        srvPanel, wxID_ANY, Wx("配置 / 管理可信服务器..."),
        lixteen::wb::MacIconId::SettingsGear, lixteen::wb::MacButtonVariant::Capsule);
    openSrvMgrBtn->SetUseParentBg(true);
    openSrvMgrBtn->SetMinHeightDip(30);
    openSrvMgrBtn->ApplyTheme(m_uiPrefs.dark_ui);
    openSrvMgrBtn->Bind(wxEVT_BUTTON, [this, &dlg, srvInfoLbl](wxCommandEvent&) {
        OpenServerAndGitDialog(1, &dlg);
        const std::size_t n = m_trustedSources.servers.size();
        srvInfoLbl->SetLabel(Wx(n > 0
                                    ? ("已配置 " + std::to_string(n) + " 台可信服务器，新建工程将在上方本地目录创建并支持一键同步。")
                                    : "当前尚未配置可信服务器，可先在本地创建工程或点击下方按钮添加服务器。"));
        dlg.Layout();
    });
    srvSizer->Add(openSrvMgrBtn, 0);
    srvPanel->SetSizer(srvSizer);
    srvPanel->Hide();
    formSizer->Add(srvPanel, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(12));

    // Collapsible `▸ 工程参数` bar (collapsed by default, matching screenshot's `▸ Parameters`)
    auto* paramsBody = new wxPanel(formCard, wxID_ANY);
    paramsBody->SetBackgroundColour(pal.surfaceBg);
    auto* paramsSizer = new wxBoxSizer(wxVERTICAL);

    auto* toggleRow = new wxBoxSizer(wxHORIZONTAL);
    auto makePillToggle = [&](const std::string& aText, bool& aFlag) -> lixteen::wb::MacToolbarButton*
    {
        auto* btn = new lixteen::wb::MacToolbarButton(
            paramsBody, wxID_ANY, Wx(aText),
            lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(28);
        btn->SetStatusDot(true, aFlag);
        btn->SetActive(aFlag);
        btn->ApplyTheme(m_uiPrefs.dark_ui);
        return btn;
    };
    auto* subdirBtn  = makePillToggle("独立同名文件夹", optCreateSubdir);
    auto* openSchBtn = makePillToggle("创建后打开原理图", optOpenSchematic);
    toggleRow->Add(subdirBtn, 1, wxRIGHT, dlg.FromDIP(8));
    toggleRow->Add(openSchBtn, 1);
    paramsSizer->Add(toggleRow, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(10));

    // Copper layers row (shown only when PCB is included)
    auto* layerRowPanel = new wxPanel(paramsBody, wxID_ANY);
    layerRowPanel->SetBackgroundColour(pal.surfaceBg);
    auto* layerRow = new wxBoxSizer(wxHORIZONTAL);
    auto* layerLbl = new wxStaticText(layerRowPanel, wxID_ANY, Wx("PCB 层数"));
    layerLbl->SetBackgroundColour(pal.surfaceBg);
    layerLbl->SetForegroundColour(pal.textSecondary);
    layerRow->Add(layerLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(10));

    std::vector<lixteen::wb::MacSegmentedControl::SegmentItem> layerSegItems = {
        {lixteen::wb::MacIconId::None, Wx("2 层"), wxEmptyString},
        {lixteen::wb::MacIconId::None, Wx("4 层"), wxEmptyString},
        {lixteen::wb::MacIconId::None, Wx("6 层"), wxEmptyString},
        {lixteen::wb::MacIconId::None, Wx("8 层"), wxEmptyString},
    };
    auto* layerSeg = new lixteen::wb::MacSegmentedControl(layerRowPanel, wxID_ANY, std::move(layerSegItems));
    layerSeg->SetUseParentBg(true);
    layerSeg->SetSegmentMetricsDip(62, 26);
    layerSeg->ApplyTheme(m_uiPrefs.dark_ui);
    layerSeg->SetSelectedIndex(0);
    layerSeg->SetOnChanged([&copperLayerIdx](int aIdx) { copperLayerIdx = std::clamp(aIdx, 0, 3); });
    layerRow->Add(layerSeg, 0, wxALIGN_CENTER_VERTICAL);
    layerRowPanel->SetSizer(layerRow);
    paramsSizer->Add(layerRowPanel, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(10));

    // Title-block metadata row: Author & Revision
    auto* metaRow = new wxBoxSizer(wxHORIZONTAL);
    auto makeMetaField = [&](const std::string& aLabel, const std::string& aDefaultVal,
                             const std::string& aHint, wxTextCtrl*& aOutCtrl) -> wxBoxSizer*
    {
        auto* col = new wxBoxSizer(wxVERTICAL);
        auto* lbl = new wxStaticText(paramsBody, wxID_ANY, Wx(aLabel));
        LixteenSetWindowFontRole(lbl, LIXTEEN_FONT_ROLE::CAPTION);
        lbl->SetBackgroundColour(pal.surfaceBg);
        lbl->SetForegroundColour(pal.textSecondary);
        col->Add(lbl, 0, wxBOTTOM, dlg.FromDIP(4));
        auto* sh = new lixteen::wb::MacCardPanel(paramsBody, 6);
        sh->SetCardColours(pal.inputBg, pal.hairline);
        auto* shs = new wxBoxSizer(wxHORIZONTAL);
        aOutCtrl  = new wxTextCtrl(sh, wxID_ANY, Wx(aDefaultVal),
                                  wxDefaultPosition, wxSize(dlg.FromDIP(100), dlg.FromDIP(20)),
                                  wxBORDER_NONE);
        aOutCtrl->SetHint(Wx(aHint));
        aOutCtrl->SetBackgroundColour(pal.inputBg);
        aOutCtrl->SetForegroundColour(pal.textPrimary);
        shs->Add(aOutCtrl, 1, wxALIGN_CENTER_VERTICAL | wxALL, dlg.FromDIP(5));
        sh->SetSizer(shs);
        attachFocusRing(sh, aOutCtrl);
        col->Add(sh, 0, wxEXPAND);
        return col;
    };

    wxTextCtrl* authorCtrl = nullptr;
    wxTextCtrl* revCtrl    = nullptr;
    metaRow->Add(makeMetaField("设计者 (可选)", "", "写入原理图标题栏", authorCtrl), 2, wxEXPAND | wxRIGHT, dlg.FromDIP(8));
    metaRow->Add(makeMetaField("版本", "V1.0", "V1.0", revCtrl), 1, wxEXPAND);
    paramsSizer->Add(metaRow, 0, wxEXPAND);
    paramsBody->SetSizer(paramsSizer);
    paramsBody->Hide();

    auto* paramsBar = new ParametersDisclosureBar(
        formCard, pal, m_uiPrefs.dark_ui,
        [&, paramsBody, formCard](bool aExpanded)
        {
            paramsBody->Show(aExpanded);
            formCard->Layout();
            dlg.Layout();
        });
    formSizer->Add(paramsBar, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(8));
    formSizer->Add(paramsBody, 0, wxEXPAND);
    formSizer->AddStretchSpacer(1);

    auto* formOuter = new wxBoxSizer(wxVERTICAL);
    formOuter->Add(formSizer, 1, wxEXPAND | wxALL, dlg.FromDIP(18));
    formCard->SetSizer(formOuter);
    bodyRow->Add(formCard, 1, wxEXPAND);

    root->Add(bodyRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(14));

    // ---- Footer Row (Create on left, Cancel on right — matching reference screenshot) ----
    auto* footerRow = new wxBoxSizer(wxHORIZONTAL);
    footerRow->AddStretchSpacer(1);

    auto* createBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, Wx("创建"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::PrimaryAccent);
    createBtn->SetUseParentBg(true);
    createBtn->SetMinHeightDip(30);
    createBtn->SetMinSize(wxSize(dlg.FromDIP(90), dlg.FromDIP(30)));
    createBtn->ApplyTheme(m_uiPrefs.dark_ui);
    footerRow->Add(createBtn, 0, wxRIGHT, dlg.FromDIP(10));

    auto* cancelBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, Wx("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(30);
    cancelBtn->SetMinSize(wxSize(dlg.FromDIP(90), dlg.FromDIP(30)));
    cancelBtn->ApplyTheme(m_uiPrefs.dark_ui);
    cancelBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    footerRow->Add(cancelBtn, 0);

    root->Add(footerRow, 0, wxEXPAND | wxALL, dlg.FromDIP(14));

    // ---- Validation & live state refresh ----
    auto trimStr = [](std::string s) -> std::string
    {
        const auto first = s.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return {};
        const auto last = s.find_last_not_of(" \t\r\n");
        return s.substr(first, last - first + 1);
    };

    auto hasIllegalNameChars = [](const std::string& aName) -> bool
    {
        if (aName.empty() || aName == "." || aName == ".." || aName.back() == '.') return true;
        return aName.find_first_of("\\/:*?\"<>|") != std::string::npos;
    };

    auto computeTargetPaths = [&](std::filesystem::path& aOutBaseDir,
                                  std::filesystem::path& aOutProPath,
                                  std::string& aOutErr) -> bool
    {
        aOutErr.clear();
        std::string nm = trimStr(SafeUtf8(nameCtrl->GetValue()));
        if (nm.size() > 10)
        {
            std::string tail = nm.substr(nm.size() - 10);
            for (char& ch : tail) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (tail == ".kicad_pro") nm.resize(nm.size() - 10);
        }
        if (nm.empty())
        {
            aOutErr = "请输入工程名称。";
            return false;
        }
        if (hasIllegalNameChars(nm))
        {
            aOutErr = "工程名称不能包含 \\ / : * ? \" < > | 等非法字符。";
            return false;
        }
        const std::string dirStr = trimStr(SafeUtf8(dirCtrl->GetValue()));
        if (dirStr.empty())
        {
            aOutErr = "请选择保存目录。";
            return false;
        }
        aOutBaseDir = PathFromUtf8(dirStr);
        const std::filesystem::path projDir = optCreateSubdir ? (aOutBaseDir / PathFromUtf8(nm)) : aOutBaseDir;
        aOutProPath                         = projDir / PathFromUtf8(nm + ".kicad_pro");
        std::error_code ec;
        if (std::filesystem::exists(aOutProPath, ec))
        {
            aOutErr = "该位置已存在同名工程：" + PathToUtf8(aOutProPath);
            return false;
        }
        return true;
    };

    refreshRightPaneFn = [&]()
    {
        gitPanel->Show(selectedLocation == 1);
        srvPanel->Show(selectedLocation == 0);
        if (selectedLocation == 0)
        {
            const std::size_t n = m_trustedSources.servers.size();
            srvInfoLbl->SetLabel(Wx(n > 0
                                        ? ("已配置 " + std::to_string(n) + " 台可信服务器，新建工程将落地至本地目录并支持同步。")
                                        : "当前尚未配置可信服务器，可在本地创建工程或点击下方添加服务器。"));
        }
        layerRowPanel->Show(selectedKind != NewProjectTypeTreePanel::ProjectKind::SchematicOnly);

        std::filesystem::path baseDir, proPath;
        std::string           err;
        if (computeTargetPaths(baseDir, proPath, err))
        {
            previewLbl->SetForegroundColour(pal.textSecondary);
            previewLbl->SetLabel(Wx(PathToUtf8(proPath)));
        }
        else
        {
            previewLbl->SetForegroundColour(m_uiPrefs.dark_ui ? wxColour(255, 118, 110) : wxColour(200, 42, 34));
            previewLbl->SetLabel(Wx(err));
        }
        paramsBody->Layout();
        formCard->Layout();
        dlg.Layout();
    };

    tryAcceptFn = [&]()
    {
        std::filesystem::path baseDir, proPath;
        std::string           err;
        if (!computeTargetPaths(baseDir, proPath, err))
        {
            refreshRightPaneFn();
            LixteenShowMessageBox(Wx(err), Wx("新建工程"), wxOK | wxICON_WARNING, &dlg);
            return;
        }
        dlg.EndModal(wxID_OK);
    };

    nameCtrl->Bind(wxEVT_TEXT, [&](wxCommandEvent&) { refreshRightPaneFn(); });
    nameCtrl->Bind(wxEVT_TEXT_ENTER, [&](wxCommandEvent&) { tryAcceptFn(); });
    dirCtrl->Bind(wxEVT_TEXT, [&](wxCommandEvent&) { refreshRightPaneFn(); });
    createBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { tryAcceptFn(); });

    subdirBtn->Bind(wxEVT_BUTTON, [&, subdirBtn](wxCommandEvent&) {
        optCreateSubdir = !optCreateSubdir;
        subdirBtn->SetStatusDot(true, optCreateSubdir);
        subdirBtn->SetActive(optCreateSubdir);
        refreshRightPaneFn();
    });
    openSchBtn->Bind(wxEVT_BUTTON, [&, openSchBtn](wxCommandEvent&) {
        optOpenSchematic = !optOpenSchematic;
        openSchBtn->SetStatusDot(true, optOpenSchematic);
        openSchBtn->SetActive(optOpenSchematic);
    });

    dlg.SetSizer(root);
    dlg.Layout();
    refreshRightPaneFn();
    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, m_uiPrefs.dark_ui);
    dlg.CentreOnParent();

    if (aOutZeroLegacyControls)
    {
        std::vector<std::string> legacyInModal;
        CollectLegacyControlsInSubtree(&dlg, "new_project_modal", legacyInModal);
        *aOutZeroLegacyControls = legacyInModal.empty();
    }

    if (aAutoCancelForTest)
    {
        dlg.CallAfter([&dlg]() {
            if (dlg.IsModal()) dlg.EndModal(wxID_CANCEL);
        });
        const int rc = dlg.ShowModal();
        return (rc == wxID_CANCEL) && (!aOutZeroLegacyControls || *aOutZeroLegacyControls);
    }

    nameCtrl->SetFocus();
    nameCtrl->SelectAll();

    if (dlg.ShowModal() != wxID_OK)
    {
        return false;
    }

    std::filesystem::path baseDir;
    std::filesystem::path proPath;
    std::string           valErr;
    if (!computeTargetPaths(baseDir, proPath, valErr))
    {
        LixteenShowMessageBox(Wx(valErr), Wx("新建工程"), wxOK | wxICON_ERROR, m_managerFrame);
        return false;
    }

    std::error_code             ec;
    const std::filesystem::path projDir = proPath.parent_path();
    std::filesystem::create_directories(projDir, ec);
    if (ec || !std::filesystem::is_directory(projDir, ec))
    {
        LixteenShowMessageBox(Wx("无法创建工程目录：\n" + PathToUtf8(projDir) + "\n请检查磁盘权限后重试。"),
                     Wx("新建工程"), wxOK | wxICON_ERROR, m_managerFrame);
        return false;
    }

    const wxFileName targetProFn(PathToWx(proPath));
    if (!targetProFn.IsDirWritable())
    {
        LixteenShowMessageBox(Wx("目标目录没有写入权限：\n" + PathToUtf8(projDir) + "\n请选择其他有写入权限的文件夹。"),
                     Wx("新建工程"), wxOK | wxICON_ERROR, m_managerFrame);
        return false;
    }

    m_managerFrame->CreateNewProject(targetProFn, true);

    // Post-process created files according to Project Type & Parameters
    std::filesystem::path schPath = proPath;
    schPath.replace_extension(".kicad_sch");
    std::filesystem::path pcbPath = proPath;
    pcbPath.replace_extension(".kicad_pcb");

    auto escapeSExprStr = [](std::string_view s) -> std::string
    {
        std::string out;
        out.reserve(s.size());
        for (char c : s)
        {
            if (c == '\\' || c == '"') out.push_back('\\');
            if (c != '\r' && c != '\n') out.push_back(c);
        }
        return out;
    };

    // 1. Optional title_block metadata & Multi-sheet initial subsheet
    const std::string authorStr = trimStr(SafeUtf8(authorCtrl->GetValue()));
    const std::string revStr    = trimStr(SafeUtf8(revCtrl->GetValue()));
    if (std::filesystem::is_regular_file(schPath, ec))
    {
        std::ifstream ifs(schPath, std::ios::binary);
        std::string   schContent((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ifs.close();
        bool schModified = false;

        if ((!authorStr.empty() || (!revStr.empty() && revStr != "V1.0")) &&
            schContent.find("(title_block") == std::string::npos)
        {
            const std::size_t paperPos = schContent.find("(paper ");
            const std::size_t insertAt =
                (paperPos != std::string::npos) ? schContent.find('\n', paperPos) : std::string::npos;
            if (insertAt != std::string::npos)
            {
                std::string tb = "\n\t(title_block\n";
                tb += "\t\t(title \"" + escapeSExprStr(PathToUtf8(proPath.stem())) + "\")\n";
                if (!revStr.empty()) tb += "\t\t(rev \"" + escapeSExprStr(revStr) + "\")\n";
                if (!authorStr.empty()) tb += "\t\t(comment 1 \"Author: " + escapeSExprStr(authorStr) + "\")\n";
                tb += "\t)";
                schContent.insert(insertAt, tb);
                schModified = true;
            }
        }

        if (selectedKind == NewProjectTypeTreePanel::ProjectKind::MultiSheetEmpty)
        {
            const std::filesystem::path subPath = projDir / "SubSheet_1.kicad_sch";
            // Use the UUID of the engine-created root, not the sheet symbol's or
            // the child file's. The instance path identifies the *parent* sheet.
            const auto uidPos = schContent.find("(uuid ");
            const auto uidEnd = schContent.find(')', uidPos);
            const auto rootPage = schContent.find("(sheet_instances");
            const auto fonts = schContent.find("(embedded_fonts", rootPage);
            if (uidPos == std::string::npos || uidEnd == std::string::npos ||
                rootPage == std::string::npos || fonts == std::string::npos ||
                std::filesystem::exists(subPath, ec) || ec)
            {
                LixteenShowMessageBox(Wx("根页模板缺少 UUID 或页码信息，或子页路径已被占用。未写入多页结构。"),
                                      Wx("新建工程"), wxOK | wxICON_ERROR, m_managerFrame);
                return false;
            }
            std::string rootUid = schContent.substr(uidPos + 6, uidEnd - uidPos - 6);
            if (rootUid.size() >= 2 && rootUid.front() == '"' && rootUid.back() == '"')
                rootUid = rootUid.substr(1, rootUid.size() - 2);
            std::string subContent = schContent;
            subContent.erase(rootPage, fonts - rootPage);
            subContent.replace(uidPos + 6, uidEnd - uidPos - 6, SafeUtf8(KIID().AsString()));
            const std::string sheetUid = SafeUtf8(KIID().AsString());
            const std::string sheetBlock =
                "\t(sheet\n"
                "\t\t(at 50.8 50.8)\n"
                "\t\t(size 38.1 25.4)\n"
                "\t\t(fields_autoplaced yes)\n"
                "\t\t(stroke (width 0.1524) (type solid))\n"
                "\t\t(fill (color 0 0 0 0.0000))\n"
                "\t\t(uuid \"" + sheetUid + "\")\n"
                "\t\t(property \"Sheetname\" \"SubSheet_1\" (at 50.8 50.0884 0) (effects (font (size 1.27 1.27)) (justify left bottom)))\n"
                "\t\t(property \"Sheetfile\" \"SubSheet_1.kicad_sch\" (at 50.8 76.7846 0) (effects (font (size 1.27 1.27)) (justify left top)))\n"
                "\t\t(instances (project \"" + escapeSExprStr(PathToUtf8(proPath.stem())) +
                "\" (path \"/" + rootUid + "\" (page \"2\"))))\n"
                "\t)\n";
            schContent.insert(rootPage, sheetBlock + "\t");
            wxTempFile child(PathToWx(subPath));
            wxTempFile root(PathToWx(schPath));
            if (!child.IsOpened() || !root.IsOpened() ||
                !child.Write(subContent.data(), subContent.size()) ||
                !root.Write(schContent.data(), schContent.size()) ||
                !child.Commit() || !root.Commit())
            {
                LixteenShowMessageBox(Wx("写入多页模板失败，请检查磁盘空间和目标目录。"),
                                      Wx("新建工程"), wxOK | wxICON_ERROR, m_managerFrame);
                return false;
            }
            schModified = false;
        }

        if (schModified)
        {
            std::ofstream ofs(schPath, std::ios::binary | std::ios::trunc);
            ofs.write(schContent.data(), static_cast<std::streamsize>(schContent.size()));
        }
    }

    // 2. Schematic-only mode vs Multi-layer PCB layer table
    if (selectedKind == NewProjectTypeTreePanel::ProjectKind::SchematicOnly)
    {
        std::filesystem::remove(pcbPath, ec);
    }
    else if (copperLayerIdx > 0 && std::filesystem::is_regular_file(pcbPath, ec))
    {
        static const int kLayersByIdx[4] = {2, 4, 6, 8};
        const int        nCopper         = kLayersByIdx[copperLayerIdx];
        std::ifstream    ifs(pcbPath, std::ios::binary);
        std::string      pcbContent((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ifs.close();
        const std::size_t closePos = pcbContent.rfind(')');
        if (closePos != std::string::npos && pcbContent.find("(layers") == std::string::npos)
        {
            std::string layerBlk = "\t(layers\n\t\t(0 \"F.Cu\" signal)\n";
            for (int l = 1; l <= nCopper - 2; ++l)
            {
                layerBlk += "\t\t(" + std::to_string(l) + " \"In" + std::to_string(l) + ".Cu\" signal)\n";
            }
            layerBlk +=
                "\t\t(31 \"B.Cu\" signal)\n"
                "\t\t(32 \"B.Adhes\" user \"B.Adhesive\")\n"
                "\t\t(33 \"F.Adhes\" user \"F.Adhesive\")\n"
                "\t\t(34 \"B.Paste\" user)\n"
                "\t\t(35 \"F.Paste\" user)\n"
                "\t\t(36 \"B.SilkS\" user \"B.Silkscreen\")\n"
                "\t\t(37 \"F.SilkS\" user \"F.Silkscreen\")\n"
                "\t\t(38 \"B.Mask\" user)\n"
                "\t\t(39 \"F.Mask\" user)\n"
                "\t\t(44 \"Edge.Cuts\" user)\n"
                "\t\t(45 \"Margin\" user)\n"
                "\t\t(46 \"B.CrtYd\" user \"B.Courtyard\")\n"
                "\t\t(47 \"F.CrtYd\" user \"F.Courtyard\")\n"
                "\t\t(48 \"B.Fab\" user)\n"
                "\t\t(49 \"F.Fab\" user)\n"
                "\t)\n";
            pcbContent.insert(closePos, layerBlk);
            std::ofstream ofs(pcbPath, std::ios::binary | std::ios::trunc);
            ofs.write(pcbContent.data(), static_cast<std::streamsize>(pcbContent.size()));
        }
    }

    // 3. Optional Git initialization when Location == Version Control (Git)
    if (selectedLocation == 1 && optGitInit)
    {
        const std::filesystem::path giPath = projDir / ".gitignore";
        if (!std::filesystem::exists(giPath, ec))
        {
            std::ofstream gi(giPath, std::ios::binary | std::ios::trunc);
            gi << "*-backups/\n*.kicad_prl\nfp-info-cache\n*.lck\n_autosave-*\n";
        }
        wxExecuteEnv env;
        env.cwd = PathToWx(projDir);
        wxArrayString outLines, errLines;
        (void)wxExecute(Wx("git init"), outLines, errLines, wxEXEC_NODISABLE | wxEXEC_HIDE_CONSOLE, &env);
        const std::string remoteUrl = trimStr(SafeUtf8(gitRemoteCtrl->GetValue()));
        if (!remoteUrl.empty())
        {
            (void)wxExecute(Wx("git remote add origin \"" + remoteUrl + "\""),
                            outLines, errLines, wxEXEC_NODISABLE | wxEXEC_HIDE_CONSOLE, &env);
        }
    }

    m_managerFrame->SuppressOpenSavedWindows();
    m_managerFrame->LoadProject(targetProFn);
    m_managerFrame->SuppressOpenSavedWindows();
    m_managerFrame->SetMruPath(PathToWx(baseDir));
    m_managerFrame->ReCreateTreePrj();
    SyncWorkbenchTitle();
    RefreshWelcomePanel();

    if (optOpenSchematic)
    {
        SwitchToOrOpenPlayer(FRAME_SCH);
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::PromptNewProject()
{
    return ShowNewProjectModal(false, nullptr);
}
