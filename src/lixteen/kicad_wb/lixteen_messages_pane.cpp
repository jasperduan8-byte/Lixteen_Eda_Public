#include "kicad_wb/lixteen_messages_pane.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"

#include <lixteen_ui_fonts.h>

#include <wx/control.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/vlbox.h>

#include <algorithm>
#include <memory>

namespace
{

wxString FitConsoleTextEndEllipsis(wxGraphicsContext& aGc,
                                   const wxString&    aText,
                                   double             aMaxWidth)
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
    size_t         lo  = 0;
    size_t         hi  = aText.length();
    while (lo < hi)
    {
        const size_t   mid = (lo + hi + 1) / 2;
        const wxString sub = aText.Left(mid) + ell;
        aGc.GetTextExtent(sub, &tw, &th, &td, &te);
        if (tw <= aMaxWidth)
        {
            lo = mid;
        }
        else
        {
            hi = mid - 1;
        }
    }
    return (lo > 0) ? (aText.Left(lo) + ell) : ell;
}

}  // namespace

class LIXTEEN_MESSAGES_PANE::SystemConsoleListBox : public wxVListBox
{
public:
    SystemConsoleListBox(LIXTEEN_MESSAGES_PANE* aOwner, wxWindow* aParent) :
            wxVListBox(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                       wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE),
            m_owner(aOwner)
    {
        ApplyMode(aOwner ? aOwner->m_themeMode : LIXTEEN_THEME_MODE::DARK);

        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& aEvt)
        {
            const wxPoint pos = aEvt.GetPosition();
            const wxSize  csz = GetClientSize();
            const int     hit = (pos.x >= 0 && pos.x < csz.x && pos.y >= 0 && pos.y < csz.y)
                                    ? VirtualHitTest(pos.y)
                                    : wxNOT_FOUND;
            if (hit != wxNOT_FOUND && m_owner &&
                static_cast<size_t>(hit) < m_owner->m_consoleEntries.size())
            {
                SetSelection(hit);
                activateConsoleRow(static_cast<size_t>(hit));
                return;
            }
            aEvt.Skip();
        });

        Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt)
        {
            const int key = aEvt.GetKeyCode();
            if (key == WXK_RETURN || key == WXK_NUMPAD_ENTER)
            {
                const int sel = GetSelection();
                if (sel != wxNOT_FOUND && m_owner &&
                    static_cast<size_t>(sel) < m_owner->m_consoleEntries.size())
                {
                    activateConsoleRow(static_cast<size_t>(sel));
                    return;
                }
            }
            aEvt.Skip();
        });
    }

    void ApplyMode(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(aMode);
        SetBackgroundColour(pal.surfaceBg);
        SetSelectionBackground(pal.accentSoftBg);
        Refresh();
    }

    void SyncRows(bool aScrollToBottom)
    {
        const size_t n = m_owner ? m_owner->m_consoleEntries.size() : 0;
        SetItemCount(n);
        if (aScrollToBottom && n > 0)
        {
            ScrollToRow(n - 1);
        }
        RefreshAll();
    }

protected:
    wxCoord OnMeasureItem(size_t) const override { return FromDIP(LixteenScaleUiDip(30)); }

    void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aN) const override
    {
        const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_mode);
        const bool sel = IsSelected(aN);
        aDc.SetBrush(wxBrush(pal.surfaceBg));
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.DrawRectangle(aRect);
        if (sel)
        {
            if (std::unique_ptr<wxGraphicsContext> gc{wxGraphicsContext::CreateFromUnknownDC(aDc)})
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(wxBrush(pal.accentSoftBg));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawRoundedRectangle(aRect.x + FromDIP(4), aRect.y + FromDIP(2),
                                         std::max(4, aRect.width - FromDIP(8)),
                                         std::max(4, aRect.height - FromDIP(4)),
                                         FromDIP(6));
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
        if (!m_owner || aN >= m_owner->m_consoleEntries.size())
        {
            return;
        }
        const auto&                        entry = m_owner->m_consoleEntries[aN];
        const lixteen::wb::MacThemePalette pal   = lixteen::wb::GetMacPalette(m_mode);

        const wxFont tsFont    = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        const wxFont titleFont = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_SEMIBOLD);
        const wxFont detFont   = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_SECONDARY);

        int x = aRect.x + FromDIP(10);
        int tsX = x;
        int tsY = aRect.y;
        wxString tsWx;
        if (!entry.timestamp.empty())
        {
            tsWx = wxString::FromUTF8(entry.timestamp);
            aDc.SetFont(tsFont);
            int tw = 0, th = 0;
            aDc.GetTextExtent(tsWx, &tw, &th);
            tsY = aRect.y + (aRect.height - th) / 2;
            x += tw + FromDIP(9);
        }

        // Semantic status dot (drawn via GC before crisp native GDI text runs)
        wxColour dotCol = pal.accentBlue;
        if (entry.severity == lixteen::workbench::DiagnosticSeverity::Error)
            dotCol = pal.statusRed;
        else if (entry.severity == lixteen::workbench::DiagnosticSeverity::Warning ||
                 entry.severity == lixteen::workbench::DiagnosticSeverity::Unconnected)
            dotCol = pal.statusAmber;
        else if (entry.code == "fab_package_exported" || entry.code == "check_summary_clean")
            dotCol = pal.statusGreen;
        else if (entry.code == "ai_review_summary")
            dotCol = pal.accentViolet;

        const double dotR = static_cast<double>(FromDIP(3));
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(wxBrush(dotCol));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawEllipse(static_cast<double>(x), aRect.y + aRect.height * 0.5 - dotR,
                                dotR * 2.0, dotR * 2.0);
            }
        }
        x += static_cast<int>(std::lround(dotR * 2.0)) + FromDIP(8);

        aDc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        if (!tsWx.IsEmpty())
        {
            aDc.SetFont(tsFont);
            aDc.SetTextForeground(pal.textSecondary);
            aDc.DrawText(tsWx, tsX, tsY);
        }

        // Concise event title (crisp native rounded font, zero GDI+ distortion)
        const std::string titleStr = !entry.title.empty() ? entry.title : entry.code;
        aDc.SetFont(titleFont);
        aDc.SetTextForeground(pal.textPrimary);
        const int      maxTitleW = std::max(40, aRect.GetRight() - x - FromDIP(10));
        const wxString titleDraw = wxControl::Ellipsize(wxString::FromUTF8(titleStr), aDc, wxELLIPSIZE_END, maxTitleW);
        int            tw = 0, th = 0;
        aDc.GetTextExtent(titleDraw, &tw, &th);
        aDc.DrawText(titleDraw, x, aRect.y + (aRect.height - th) / 2);
        x += tw + FromDIP(12);

        // Muted detail tail
        if (!entry.detail.empty() && x + FromDIP(24) < aRect.GetRight() - FromDIP(8))
        {
            std::string singleDetail = entry.detail;
            std::replace(singleDetail.begin(), singleDetail.end(), '\n', ' ');
            std::replace(singleDetail.begin(), singleDetail.end(), '\r', ' ');

            aDc.SetFont(detFont);
            aDc.SetTextForeground(pal.textSecondary);
            const int      remW    = aRect.GetRight() - x - FromDIP(10);
            const wxString detDraw = wxControl::Ellipsize(wxString::FromUTF8(singleDetail), aDc, wxELLIPSIZE_END, remW);
            int            dtw = 0, dth = 0;
            aDc.GetTextExtent(detDraw, &dtw, &dth);
            aDc.DrawText(detDraw, x, aRect.y + (aRect.height - dth) / 2);
        }
    }

private:
    void activateConsoleRow(size_t aRow)
    {
        if (!m_owner || !m_owner->m_host || aRow >= m_owner->m_consoleEntries.size())
        {
            return;
        }
        const auto& entry = m_owner->m_consoleEntries[aRow];
        if (entry.code == "check_summary" || entry.code == "check_summary_clean" ||
            entry.code == "ai_review_summary" ||
            entry.target.document == lixteen::workbench::DocumentKind::Welcome)
        {
            m_owner->m_host->ShowCheckInspectorPane(entry.code == "ai_review_summary" ? 3 : -1);
            return;
        }
        m_owner->m_host->NavigateToDiagnostic(entry);
    }

    LIXTEEN_MESSAGES_PANE* m_owner = nullptr;
    LIXTEEN_THEME_MODE     m_mode  = LIXTEEN_THEME_MODE::DARK;
};

LIXTEEN_MESSAGES_PANE::LIXTEEN_MESSAGES_PANE(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN),
        m_host(aHost)
{
    SetMinSize(FromDIP(wxSize(220, 88)));

    auto* rootSizer = new wxBoxSizer(wxVERTICAL);

    // Slim 30 DIP macOS System Console Header Bar
    m_barPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(-1, FromDIP(30)), wxNO_BORDER);
    m_barPanel->SetMinSize(wxSize(-1, FromDIP(30)));
    auto* barSizer = new wxBoxSizer(wxHORIZONTAL);

    m_diagAlertBtn = new lixteen::wb::MacToolbarButton(
        m_barPanel, wxID_ANY, wxString::FromUTF8("检查正常 · 0 错误"),
        lixteen::wb::MacIconId::RuleCheck, lixteen::wb::MacButtonVariant::QuickChip);
    m_diagAlertBtn->SetUseParentBg(true);
    m_diagAlertBtn->SetMinHeightDip(23);
    m_diagAlertBtn->SetStatusDot(true, true);
    m_diagAlertBtn->SetToolTip(wxString::FromUTF8("点击打开/跳转到「规则与 AI 检查」侧边栏 (Ctrl+Alt+C)"));
    m_diagAlertBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ShowCheckInspectorPane(-1);
        }
    });
    m_buttons.push_back(m_diagAlertBtn);
    barSizer->Add(m_diagAlertBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(6));

    barSizer->AddStretchSpacer(1);

    m_inspectorBtn = new lixteen::wb::MacToolbarButton(
        m_barPanel, wxID_ANY, wxString::FromUTF8("检查侧栏"),
        lixteen::wb::MacIconId::RuleCheck, lixteen::wb::MacButtonVariant::Capsule);
    m_inspectorBtn->SetUseParentBg(true);
    m_inspectorBtn->SetMinHeightDip(23);
    m_inspectorBtn->SetToolTip(wxString::FromUTF8("展开 / 收起规则与 AI 检查侧边栏 (Ctrl+Alt+C)"));
    m_inspectorBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ToggleCheckInspectorPane();
        }
    });
    m_buttons.push_back(m_inspectorBtn);
    barSizer->Add(m_inspectorBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_posBtn = new lixteen::wb::MacToolbarButton(
        m_barPanel, wxID_ANY, wxString::FromUTF8("⇄ 位置"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    m_posBtn->SetUseParentBg(true);
    m_posBtn->SetMinHeightDip(23);
    m_posBtn->SetToolTip(wxString::FromUTF8("自定义系统消息栏停靠位置 (并入左侧单栏 / 停靠右侧 / 独立浮动)"));
    m_posBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ShowPaneDockPopupMenu("LixteenMessagesPane", m_posBtn);
        }
    });
    m_buttons.push_back(m_posBtn);
    barSizer->Add(m_posBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));

    m_clearBtn = new lixteen::wb::MacToolbarButton(
        m_barPanel, wxID_ANY, wxString::FromUTF8("清空"),
        lixteen::wb::MacIconId::DeleteEraser, lixteen::wb::MacButtonVariant::Ghost);
    m_clearBtn->SetUseParentBg(true);
    m_clearBtn->SetMinHeightDip(23);
    m_clearBtn->SetToolTip(wxString::FromUTF8("清空系统操作消息"));
    m_clearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ClearSystemConsoleMessages();
        }
    });
    m_buttons.push_back(m_clearBtn);
    barSizer->Add(m_clearBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_barPanel->SetSizer(barSizer);
    rootSizer->Add(m_barPanel, 0, wxEXPAND);

    m_barDivider = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 1), wxNO_BORDER);
    m_barDivider->SetMinSize(wxSize(-1, 1));
    rootSizer->Add(m_barDivider, 0, wxEXPAND);

    m_consoleList = new SystemConsoleListBox(this, this);
    rootSizer->Add(m_consoleList, 1, wxEXPAND);

    SetSizer(rootSizer);
    ApplyTheme(m_host ? m_host->IsDarkWorkbenchTheme() : true);
}

void LIXTEEN_MESSAGES_PANE::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    m_themeMode = LixteenGetActiveThemeMode();
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_themeMode);

    SetBackgroundColour(pal.chromeBg);
    if (m_barPanel)
    {
        m_barPanel->SetBackgroundColour(pal.chromeBg);
        m_barPanel->Refresh();
    }
    if (m_barDivider)
    {
        m_barDivider->SetBackgroundColour(pal.hairline);
        m_barDivider->Refresh();
    }
    for (lixteen::wb::MacToolbarButton* b : m_buttons)
    {
        if (b)
        {
            b->ApplyTheme(aDark);
        }
    }
    if (m_consoleList)
    {
        m_consoleList->ApplyMode(m_themeMode);
    }
    if (m_host)
    {
        using DocKind = lixteen::workbench::DocumentKind;
        using Src     = lixteen::workbench::DiagnosticSource;
        using Sev     = lixteen::workbench::DiagnosticSeverity;
        const auto kind  = m_host->ActiveDocumentKind();
        const bool isSch = (kind == DocKind::Schematic);
        const bool isPcb = (kind == DocKind::Pcb);
        lixteen::workbench::DiagnosticCounts scoped;
        for (const auto& entry : m_host->MessagesBoard().Entries())
        {
            if (entry.source == Src::System) continue;
            if (isSch && entry.source == Src::Drc) continue;
            if (isPcb && entry.source == Src::Erc) continue;
            ++scoped.total;
            switch (entry.severity)
            {
                case Sev::Error: ++scoped.errors; break;
                case Sev::Warning: ++scoped.warnings; break;
                case Sev::Unconnected: ++scoped.unconnected; break;
                default: ++scoped.info; break;
            }
        }
        updateDiagnosticBannerButton(scoped);
    }
    Refresh();
}

void LIXTEEN_MESSAGES_PANE::updateDiagnosticBannerButton(
    const lixteen::workbench::DiagnosticCounts& aCounts)
{
    if (!m_diagAlertBtn)
    {
        return;
    }

    const lixteen::wb::MacThemePalette pal     = lixteen::wb::GetMacPalette(m_themeMode);
    const size_t                       warnSum = aCounts.warnings + aCounts.unconnected;

    if (m_aiRunning)
    {
        m_diagAlertBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
        m_diagAlertBtn->SetSemanticTint(lixteen::wb::MacSemanticTint::Violet);
        m_diagAlertBtn->SetStatusDot(true, true);
        m_diagAlertBtn->SetCustomDotColour(pal.accentViolet);
        m_diagAlertBtn->SetLabel(wxString::FromUTF8("AI 正在审查设计规范 — 查看检查侧栏 ▸"));
    }
    else if (aCounts.errors > 0)
    {
        m_diagAlertBtn->SetVariant(lixteen::wb::MacButtonVariant::DangerSoft);
        m_diagAlertBtn->SetSemanticTint(lixteen::wb::MacSemanticTint::Red);
        m_diagAlertBtn->SetStatusDot(true, true);
        m_diagAlertBtn->SetCustomDotColour(pal.statusRed);
        std::string txt = "发现 " + std::to_string(aCounts.errors) + " 项错误";
        if (warnSum > 0)
        {
            txt += " · " + std::to_string(warnSum) + " 项警告";
        }
        txt += " — 打开检查侧栏 ▸";
        m_diagAlertBtn->SetLabel(wxString::FromUTF8(txt));
    }
    else if (warnSum > 0)
    {
        m_diagAlertBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
        m_diagAlertBtn->SetSemanticTint(lixteen::wb::MacSemanticTint::Amber);
        m_diagAlertBtn->SetStatusDot(true, true);
        m_diagAlertBtn->SetCustomDotColour(pal.statusAmber);
        m_diagAlertBtn->SetLabel(wxString::FromUTF8(
            "0 错误 · " + std::to_string(warnSum) + " 项警告/未连接 — 查看检查侧栏 ▸"));
    }
    else if (aCounts.info > 0)
    {
        m_diagAlertBtn->SetVariant(lixteen::wb::MacButtonVariant::TintedAccent);
        m_diagAlertBtn->SetSemanticTint(lixteen::wb::MacSemanticTint::Violet);
        m_diagAlertBtn->SetStatusDot(true, true);
        m_diagAlertBtn->SetCustomDotColour(pal.accentViolet);
        m_diagAlertBtn->SetLabel(wxString::FromUTF8(
            "AI / 导入提示 " + std::to_string(aCounts.info) + " 条 — 查看检查侧栏 ▸"));
    }
    else
    {
        m_diagAlertBtn->SetVariant(lixteen::wb::MacButtonVariant::QuickChip);
        m_diagAlertBtn->SetSemanticTint(lixteen::wb::MacSemanticTint::Green);
        m_diagAlertBtn->SetStatusDot(true, true);
        m_diagAlertBtn->SetCustomDotColour(pal.statusGreen);
        m_diagAlertBtn->SetLabel(wxString::FromUTF8("检查正常 · 0 错误"));
    }
}

void LIXTEEN_MESSAGES_PANE::RefreshFromBoard()
{
    if (!m_host)
    {
        return;
    }

    const size_t prevCount = m_consoleEntries.size();
    m_consoleEntries       = m_host->SystemConsoleEntries();

    const bool grew = m_consoleEntries.size() > prevCount;
    if (m_consoleList)
    {
        m_consoleList->SyncRows(grew);
    }

    lixteen::workbench::DiagnosticCounts inspCounts;
    {
        using DocKind = lixteen::workbench::DocumentKind;
        using Src     = lixteen::workbench::DiagnosticSource;
        using Sev     = lixteen::workbench::DiagnosticSeverity;
        const auto kind  = m_host->ActiveDocumentKind();
        const bool isSch = (kind == DocKind::Schematic);
        const bool isPcb = (kind == DocKind::Pcb);
        for (const auto& entry : m_host->MessagesBoard().Entries())
        {
            if (entry.source == Src::System) continue;
            if (isSch && entry.source == Src::Drc) continue;
            if (isPcb && entry.source == Src::Erc) continue;
            ++inspCounts.total;
            switch (entry.severity)
            {
                case Sev::Error: ++inspCounts.errors; break;
                case Sev::Warning: ++inspCounts.warnings; break;
                case Sev::Unconnected: ++inspCounts.unconnected; break;
                default: ++inspCounts.info; break;
            }
        }
    }
    updateDiagnosticBannerButton(inspCounts);

    if (m_barPanel)
    {
        m_barPanel->Layout();
    }
    Layout();
}

int LIXTEEN_MESSAGES_PANE::DisplayedRowCount() const
{
    return static_cast<int>(m_consoleEntries.size());
}

void LIXTEEN_MESSAGES_PANE::SetAiReviewRunning(bool aRunning)
{
    m_aiRunning = aRunning;
    RefreshFromBoard();
}

void LIXTEEN_MESSAGES_PANE::SetSourceFilterSelection(int aSelection)
{
    if (m_host)
    {
        m_host->ShowCheckInspectorPane(aSelection);
    }
}
