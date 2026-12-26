#include "kicad_wb/lixteen_welcome_panel.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include <lixteen/workbench/recent_project.h>
#include <wx/wupdlock.h>
#include "kicad_wb/cloud/lixteen_cloud_account_panel.h"
#include "kicad_wb/cloud/lixteen_cloud_avatar_widgets.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"

#include "lixteen/ai/ai_check_engine.h"
#include "lixteen/version.h"

#include "kicad_manager_frame.h"

#include <file_history.h>
#include <frame_type.h>
#include <paths.h>
#include <lixteen_ui_fonts.h>
#include <wx/control.h>
#include <wx/dcbuffer.h>
#include <wx/dnd.h>
#include <wx/filename.h>
#include <wx/font.h>
#include <wx/graphics.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/utils.h>
#include <wx/vlbox.h>
#include <wx/weakref.h>
#include <wx/wrapsizer.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <sstream>

namespace
{

class LixteenWelcomeDropTarget : public wxFileDropTarget
{
public:
    explicit LixteenWelcomeDropTarget(LIXTEEN_WORKBENCH_HOST* aHost) : m_host(aHost) {}

    bool OnDropFiles(wxCoord, wxCoord, const wxArrayString& aFilenames) override
    {
        if (!m_host || aFilenames.IsEmpty())
        {
            return false;
        }
        if (aFilenames.GetCount() == 1)
        {
            const wxFileName fn(aFilenames[0]);
            const wxString   ext = fn.GetExt().Lower();
            if (!wxDirExists(aFilenames[0]) && (ext == wxS("kicad_pro") || ext == wxS("pro")))
            {
                if (KICAD_MANAGER_FRAME* mgr = m_host->ManagerFrame())
                {
                    mgr->LoadProject(fn);
                    return true;
                }
            }
            m_host->ImportExternalDesign(std::filesystem::path(aFilenames[0].wc_str()), {}, false);
            return true;
        }

        LIXTEEN_WORKBENCH_HOST::ExternalImportRequest req;
        req.source_paths.reserve(aFilenames.GetCount());
        for (const wxString& item : aFilenames)
        {
            if (!item.IsEmpty())
            {
                req.source_paths.emplace_back(item.wc_str());
            }
        }
        req.open_editors = false;
        m_host->ImportExternalDesignBatch(req);
        return true;
    }

private:
    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
};

class LixteenBrandBadgeCtrl : public wxControl
{
public:
    explicit LixteenBrandBadgeCtrl(wxWindow* aParent) :
            wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &LixteenBrandBadgeCtrl::onPaint, this);
    }

protected:
    wxSize DoGetBestSize() const override
    {
        return FromDIP(wxSize(52, 52));
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }
        wxColour bg(21, 22, 25);
        if (GetParent() && GetParent()->GetBackgroundColour().IsOk())
        {
            bg = GetParent()->GetBackgroundColour();
        }
        dc.SetBackground(wxBrush(bg));
        dc.Clear();

        const int dim = std::min(sz.x, sz.y);
        if (!m_cachedBmp.IsOk() || m_cachedDim != dim || m_cachedMode != LixteenGetActiveThemeMode())
        {
            m_cachedBmp = lixteen::wb::RenderLixteenBrandBitmap(dim);
            m_cachedDim = dim;
            m_cachedMode = LixteenGetActiveThemeMode();
        }
        if (m_cachedBmp.IsOk())
        {
            dc.DrawBitmap(m_cachedBmp, (sz.x - dim) / 2, (sz.y - dim) / 2, true);
        }
    }

    LIXTEEN_THEME_MODE m_cachedMode = LIXTEEN_THEME_MODE::LIGHT;
    wxBitmap m_cachedBmp;
    int      m_cachedDim = 0;
};

void WrapCjkTextToWidth(wxStaticText* aCtrl, const wxString& aText, int aMaxWidthPx)
{
    if (!aCtrl || aMaxWidthPx <= 0)
    {
        return;
    }

    wxInfoDC dc(aCtrl);
    dc.SetFont(aCtrl->GetFont());

    auto isBreakable = [](wxUniChar c) -> bool
    {
        const unsigned int v = static_cast<unsigned int>(c.GetValue());
        return c == wxS(' ') || c == wxS('\t') || c == wxS('/') || c == wxS(',') ||
               c == wxS(';') || v == 0x3001 || v == 0xFF0C || v == 0x3002 || v == 0xFF1B ||
               v >= 0x4E00;
    };

    wxString out;
    wxString line;
    size_t   lastBreakLen = wxString::npos;

    auto flushLine = [&](const wxString& aLine)
    {
        if (!out.IsEmpty())
        {
            out += wxS('\n');
        }
        out += aLine;
    };

    for (size_t i = 0; i < aText.length(); ++i)
    {
        const wxUniChar ch = aText[i];
        if (ch == wxS('\r'))
        {
            continue;
        }
        if (ch == wxS('\n'))
        {
            flushLine(line);
            line.Clear();
            lastBreakLen = wxString::npos;
            continue;
        }

        const wxString nextLine = line + ch;
        int            tw       = 0;
        int            th       = 0;
        dc.GetTextExtent(nextLine, &tw, &th);
        if (!line.IsEmpty() && tw > aMaxWidthPx)
        {
            if (lastBreakLen != wxString::npos && lastBreakLen > 0)
            {
                const wxString prefix = line.Left(lastBreakLen);
                wxString       rest   = line.Mid(lastBreakLen);
                while (!rest.IsEmpty() && rest[0] == wxS(' '))
                {
                    rest.Remove(0, 1);
                }
                flushLine(prefix);
                line = rest + ch;
            }
            else
            {
                flushLine(line);
                line = (ch == wxS(' ')) ? wxString() : wxString(ch);
            }
            lastBreakLen = isBreakable(ch) ? line.length() : wxString::npos;
            continue;
        }

        line = nextLine;
        if (isBreakable(ch))
        {
            lastBreakLen = line.length();
        }
    }
    if (!line.IsEmpty() || out.IsEmpty())
    {
        flushLine(line);
    }

    aCtrl->SetLabel(out);
    aCtrl->InvalidateBestSize();
}

}  // namespace

// Crisp custom-painted Apple Recent Projects List: reliable single-click highlight + double-click open
class RecentProjectsVList : public wxVListBox
{
public:
    RecentProjectsVList(wxWindow* aParent, std::function<void()> aOnSelectChanged,
                        std::function<void()> aOnOpenSelected)
        : wxVListBox(aParent, wxID_ANY, wxDefaultPosition, aParent->FromDIP(wxSize(120, 180)),
                     wxNO_BORDER | wxVSCROLL)
        , m_onSelectChanged(std::move(aOnSelectChanged))
        , m_onOpenSelected(std::move(aOnOpenSelected))
    {
        SetMinSize(aParent->FromDIP(wxSize(120, 180)));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_LEFT_DOWN, &RecentProjectsVList::onLeftDown, this);
        Bind(wxEVT_LEFT_DCLICK, &RecentProjectsVList::onLeftDClick, this);
        Bind(wxEVT_MOTION, &RecentProjectsVList::onMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
            if (m_hoverRow != wxNOT_FOUND) { m_hoverRow = wxNOT_FOUND; Refresh(); }
        });
        Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) {
            if (e.GetKeyCode() == WXK_RETURN || e.GetKeyCode() == WXK_NUMPAD_ENTER)
            {
                if (m_onOpenSelected) m_onOpenSelected();
                return;
            }
            e.Skip();
        });
        Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) {
            if (m_onSelectChanged) m_onSelectChanged();
        });
    }

    void SetProjects(const std::vector<wxString>& aPaths)
    {
        m_items = aPaths;
        SetItemCount(m_items.size());
        m_hoverRow = wxNOT_FOUND;
        if (!m_items.empty())
            SetSelection(0);
        else
            SetSelection(wxNOT_FOUND);
        RefreshAll();
        if (m_onSelectChanged) m_onSelectChanged();
    }

    size_t   GetCount() const { return m_items.size(); }
    wxString GetPathAt(int aIdx) const
    {
        return (aIdx >= 0 && static_cast<size_t>(aIdx) < m_items.size()) ? m_items[static_cast<size_t>(aIdx)] : wxString();
    }
    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        const auto pal = lixteen::wb::GetMacPalette(aDark);
        SetBackgroundColour(pal.surfaceBg);
        Refresh();
    }

protected:
    wxCoord OnMeasureItem(size_t) const override
    {
        return FromDIP(LixteenScaleUiDip(60));
    }

    void OnDrawBackground(wxDC& aDc, const wxRect& aRect, size_t aItem) const override
    {
        const auto pal = lixteen::wb::GetMacPalette(m_dark);
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.SetBrush(wxBrush(pal.surfaceBg));
        aDc.DrawRectangle(aRect);

        const bool selected = IsSelected(aItem);
        const bool hovered  = (static_cast<int>(aItem) == m_hoverRow);
        if (!selected && !hovered) return;

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(aDc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const wxRect card = aRect.Deflate(FromDIP(4), FromDIP(3));
        gc->SetBrush(wxBrush(selected ? pal.accentBlueSoftBg : pal.btnHoverBg));
        gc->SetPen(wxPen(selected ? pal.accentBlue : pal.hairline, selected ? 1.4 : 1.0));
        gc->DrawRoundedRectangle(card.x, card.y, card.width, card.height, FromDIP(8));

        if (selected)
        {
            // Crisp left Apple accent bar
            gc->SetBrush(wxBrush(pal.accentBlue));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(card.x + FromDIP(2), card.y + FromDIP(7),
                                     FromDIP(3), std::max(4, card.height - FromDIP(14)), FromDIP(1.5));
        }
    }

    void OnDrawItem(wxDC& aDc, const wxRect& aRect, size_t aItem) const override
    {
        if (aItem >= m_items.size()) return;
        const auto pal = lixteen::wb::GetMacPalette(m_dark);
        const bool selected = IsSelected(aItem);
        const bool hovered  = (static_cast<int>(aItem) == m_hoverRow);

        const wxString fullPath = m_items[aItem];
        wxFileName fn(fullPath);
        wxString projName = fn.GetName();
        if (projName.IsEmpty()) projName = fn.GetFullName();
        if (projName.IsEmpty()) projName = fullPath;
        const wxString dirText = fn.GetPath().IsEmpty() ? fullPath : fn.GetPath();

        const wxRect card = aRect.Deflate(FromDIP(4), FromDIP(3));
        const int leftPad = card.x + FromDIP(14);
        const int rightPad = card.GetRight() - FromDIP(44);
        const int menuCenter = card.GetRight() - FromDIP(21);
        aDc.SetPen(*wxTRANSPARENT_PEN);
        aDc.SetBrush(wxBrush(selected ? pal.accentBlue : pal.textSecondary));
        for (int i : {-1, 0, 1})
            aDc.DrawCircle(menuCenter + FromDIP(i * 6), card.GetY() + card.GetHeight() / 2,
                           std::max(1, FromDIP(2)));
        const wxString hint = wxString::FromUTF8("双击打开 ▸");
        const wxFont hintF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD);
        aDc.SetFont(hintF);
        int hw = 0, hh = 0;
        aDc.GetTextExtent(hint, &hw, &hh);
        const bool showAction = (selected || hovered) && rightPad - leftPad >= hw + FromDIP(96);
        const int availW = std::max(0, rightPad - leftPad - (showAction ? hw + FromDIP(10) : 0));

        const wxFont titleF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::BODY_PRIMARY, wxFONTWEIGHT_BOLD);
        aDc.SetFont(titleF);
        aDc.SetTextForeground(selected ? pal.accentBlue : pal.textPrimary);
        const wxString titleClip = wxControl::Ellipsize(projName, aDc, wxELLIPSIZE_MIDDLE, availW);
        int tw1 = 0, th1 = 0;
        aDc.GetTextExtent(titleClip, &tw1, &th1);
        const int y1 = card.y + FromDIP(6);
        aDc.DrawText(titleClip, leftPad, y1);

        const wxFont pathF = LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CAPTION);
        aDc.SetFont(pathF);
        aDc.SetTextForeground(pal.textSecondary);
        const wxString pathClip = wxControl::Ellipsize(dirText, aDc, wxELLIPSIZE_MIDDLE,
                                                       std::max(FromDIP(60), rightPad - leftPad));
        aDc.DrawText(pathClip, leftPad, y1 + th1 + FromDIP(4));

        if (showAction)
        {
            aDc.SetFont(hintF);
            aDc.SetTextForeground(selected ? pal.accentBlue : pal.textSecondary);
            aDc.DrawText(hint, rightPad - hw, card.y + FromDIP(8));
        }

        // Subtle separator line below unselected rows
        if (!selected && !hovered && aItem + 1 < m_items.size())
        {
            aDc.SetPen(wxPen(pal.hairline, 1));
            aDc.DrawLine(leftPad, aRect.GetBottom(), rightPad, aRect.GetBottom());
        }
    }

private:
    void onLeftDown(wxMouseEvent& aEvt)
    {
        const int hit = VirtualHitTest(aEvt.GetPosition().y);
        if (hit != wxNOT_FOUND && static_cast<size_t>(hit) < m_items.size())
        {
            SetFocus();
            SetSelection(hit);
            Refresh();
            if (m_onSelectChanged) m_onSelectChanged();
            if (aEvt.GetX() >= GetClientSize().x - FromDIP(44))
            {
                wxContextMenuEvent menu(wxEVT_CONTEXT_MENU, GetId(), ClientToScreen(aEvt.GetPosition()));
                menu.SetEventObject(this);
                GetEventHandler()->ProcessEvent(menu);
            }
            return;
        }
        aEvt.Skip();
    }

    void onLeftDClick(wxMouseEvent& aEvt)
    {
        const int hit = VirtualHitTest(aEvt.GetPosition().y);
        if (hit != wxNOT_FOUND && static_cast<size_t>(hit) < m_items.size())
        {
            SetSelection(hit);
            Refresh();
            if (aEvt.GetX() < GetClientSize().x - FromDIP(44) && m_onOpenSelected)
                m_onOpenSelected();
            return;
        }
        aEvt.Skip();
    }

    void onMotion(wxMouseEvent& aEvt)
    {
        const int hit = VirtualHitTest(aEvt.GetPosition().y);
        if (hit != m_hoverRow)
        {
            m_hoverRow = hit;
            SetCursor(hit != wxNOT_FOUND ? wxCursor(wxCURSOR_HAND) : wxCursor(wxCURSOR_ARROW));
            Refresh();
        }
        aEvt.Skip();
    }

    std::vector<wxString> m_items;
    int                   m_hoverRow = wxNOT_FOUND;
    bool                  m_dark     = true;
    std::function<void()> m_onSelectChanged;
    std::function<void()> m_onOpenSelected;
};

LIXTEEN_WELCOME_PANEL::LIXTEEN_WELCOME_PANEL(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost) :
        PANEL_NOTEBOOK_BASE(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                            wxTAB_TRAVERSAL | wxNO_BORDER | wxCLIP_CHILDREN),
        m_host(aHost)
{
    SetClosable(false);
    SetProjectTied(false);

    // Restoring a document needs a notebook page, not the welcome controls,
    // recent-file list or account state. Invalid snapshots fall back to home.
    std::error_code ec;
    if (std::filesystem::is_regular_file(std::filesystem::path(PATHS::GetUserSettingsPath().wc_str())
                                        / "lixteen_resume_session.json", ec))
    {
        Bind(wxEVT_IDLE, &LIXTEEN_WELCOME_PANEL::onFirstVisibleIdle, this);
        return;
    }
    buildContents();
}

void LIXTEEN_WELCOME_PANEL::onFirstVisibleIdle(wxIdleEvent& event)
{
    event.Skip();
    if (!IsShownOnScreen() || IsBeingDeleted())
        return;
    Unbind(wxEVT_IDLE, &LIXTEEN_WELCOME_PANEL::onFirstVisibleIdle, this);
    buildContents();
    LixteenApplyUiFontToWindowTree(this);
    Layout();
    reflowResponsiveLayout(true);
}

void LIXTEEN_WELCOME_PANEL::buildContents()
{

    auto* outerSizer = new wxBoxSizer(wxVERTICAL);
    m_scroll         = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                            wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
    m_scroll->SetScrollRate(0, FromDIP(12));
    m_scroll->SetMinSize(FromDIP(wxSize(220, 220)));
    m_scroll->SetDropTarget(new LixteenWelcomeDropTarget(m_host));

    m_pageSizer = new wxBoxSizer(wxVERTICAL);

    // Top macOS Hero Banner
    auto* heroRow = new wxBoxSizer(wxHORIZONTAL);
    m_brandBadge  = new LixteenBrandBadgeCtrl(m_scroll);
    heroRow->Add(m_brandBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(14));

    auto* heroTextCol  = new wxBoxSizer(wxVERTICAL);
    auto* heroTitleRow = new wxBoxSizer(wxHORIZONTAL);
    m_titleText        = new wxStaticText(m_scroll, wxID_ANY, wxString::FromUTF8("ViaLeap 跃迁"));
    LixteenSetWindowFontRole(m_titleText, LIXTEEN_FONT_ROLE::HERO_TITLE);
    heroTitleRow->Add(m_titleText, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

    const std::string verStr = "v" + std::string(lixteen::kVersion);
    m_versionBadge = new lixteen::wb::MacStatusBadge(
        m_scroll, wxString::FromUTF8(verStr), lixteen::wb::MacBadgeTone::Accent, false);
    m_badges.push_back(m_versionBadge);
    heroTitleRow->Add(m_versionBadge, 0, wxALIGN_CENTER_VERTICAL);
    heroTextCol->Add(heroTitleRow, 0, wxBOTTOM, FromDIP(4));

    m_subtitleText = new wxStaticText(
        m_scroll, wxID_ANY,
        wxString::FromUTF8(
            "从图到板，始终相连。   /   原理图 · PCB · 3D"),
        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
    m_subtitleText->SetMinSize(wxSize(FromDIP(120), m_subtitleText->GetCharHeight() + FromDIP(2)));
    heroTextCol->Add(m_subtitleText, 0, wxEXPAND);
    heroRow->Add(heroTextCol, 1, wxALIGN_CENTER_VERTICAL);

    m_helpCenterBtn = new lixteen::wb::MacToolbarButton(
        m_scroll, wxID_ANY, wxString::FromUTF8("帮助中心 (F1)"),
        lixteen::wb::MacIconId::CommandKey, lixteen::wb::MacButtonVariant::Capsule);
    m_helpCenterBtn->SetUseParentBg(true);
    m_helpCenterBtn->SetMinHeightDip(32);
    m_helpCenterBtn->SetToolTip(wxString::FromUTF8("打开全模块功能介绍、交互演示与实时快捷键速查中心 (F1)"));
    m_helpCenterBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ShowHelpCenterDialog("quickstart");
        }
    });
    m_buttons.push_back(m_helpCenterBtn);
    heroRow->Add(m_helpCenterBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));

    m_cloudAccountBtn = new lixteen::wb::LixteenTopbarAvatarButton(m_scroll, true);
    m_cloudAccountBtn->SetSignedOut(true, "登录 ViaLeap 账号");
    m_cloudAccountBtn->SetToolTip(wxString::FromUTF8("与 Lixteen Browser 共用账号与同步头像 · 点击打开账号卡片"));
    m_cloudAccountBtn->SetOnClick([this]()
    {
        if (!m_host || !m_cloudAccountBtn) return;
        wxWeakRef<LIXTEEN_WELCOME_PANEL> weakSelf(this);
        const bool opened = lixteen::wb::ShowLixteenCloudAccountPopover(
            m_cloudAccountBtn, m_host,
            [weakSelf]()
            {
                if (auto* self = weakSelf.get())
                {
                    if (self->m_cloudAccountBtn) self->m_cloudAccountBtn->SetActive(false);
                    self->RefreshWelcomeState();
                }
            });
        m_cloudAccountBtn->SetActive(opened);
    });
    heroRow->Add(m_cloudAccountBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));

    m_pageSizer->Add(heroRow, 0, wxEXPAND | wxTOP | wxLEFT | wxRIGHT, FromDIP(18));

    m_heroDivider = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxSize(-1, 1), wxNO_BORDER);
    m_heroDivider->SetMinSize(wxSize(-1, 1));
    m_pageSizer->Add(m_heroDivider, 0, wxEXPAND | wxTOP | wxBOTTOM | wxLEFT | wxRIGHT, FromDIP(14));

    // Responsive Two-Column (or 1-Column below 650 DIP) Bento Grid
    m_colsSizer = new wxGridSizer(0, 2, FromDIP(14), FromDIP(14));

    auto makeCardHeader = [&](lixteen::wb::MacCardPanel* card,
                              wxBoxSizer* cardSizer,
                              const char* titleUtf8,
                              lixteen::wb::MacStatusBadge* rightBadge)
    {
        auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
        auto* hdrLbl = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(titleUtf8),
                                        wxDefaultPosition, wxDefaultSize,
                                        wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
        LixteenSetWindowFontRole(hdrLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_SEMIBOLD);
        hdrLbl->SetMinSize(wxSize(FromDIP(90), hdrLbl->GetCharHeight() + FromDIP(4)));
        m_cardTitles.push_back(hdrLbl);
        hdrRow->Add(hdrLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        if (rightBadge)
        {
            hdrRow->Add(rightBadge, 0, wxALIGN_CENTER_VERTICAL);
        }
        cardSizer->Add(hdrRow, 0, wxEXPAND | wxBOTTOM, FromDIP(10));
    };

    // Left Column: Start, Smart Import & Active Project Quick Actions
    m_leftCol = new wxBoxSizer(wxVERTICAL);

    m_quickCard = new lixteen::wb::MacCardPanel(m_scroll, 12);
    m_cards.push_back(m_quickCard);
    auto* quickOuter = new wxBoxSizer(wxVERTICAL);
    auto* quickInner = new wxBoxSizer(wxVERTICAL);

    m_dropBadge = new lixteen::wb::MacStatusBadge(
        m_quickCard, wxString::FromUTF8("拖拽即导入"), lixteen::wb::MacBadgeTone::Accent, false);
    m_badges.push_back(m_dropBadge);
    makeCardHeader(m_quickCard, quickInner, "快速开始与工程导入", m_dropBadge);

    auto* quickGrid   = new wxGridSizer(0, 2, FromDIP(8), FromDIP(8));
    auto  addQuickBtn = [&](const char* label,
                           const char* tip,
                           lixteen::wb::MacIconId icon,
                           lixteen::wb::MacButtonVariant variant,
                           std::function<void()> fn)
    {
        auto* btn = new lixteen::wb::MacToolbarButton(
            m_quickCard, wxID_ANY, wxString::FromUTF8(label), icon, variant);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(34);
        btn->SetToolTip(wxString::FromUTF8(tip));
        btn->Bind(wxEVT_BUTTON, [fn = std::move(fn)](wxCommandEvent&) { fn(); });
        quickGrid->Add(btn, 1, wxEXPAND);
        m_buttons.push_back(btn);
        return btn;
    };

    addQuickBtn("新建工程 (Ctrl+N)",
                "创建空白电子设计工程",
                lixteen::wb::MacIconId::NewProject,
                lixteen::wb::MacButtonVariant::PrimaryAccent,
                [this]()
                {
                    if (m_host)
                    {
                        m_host->RunActiveEditorAction("kicad.Control.newProject");
                    }
                });
    addQuickBtn("打开工程 (Ctrl+O)",
                "打开已有 .kicad_pro 工程",
                lixteen::wb::MacIconId::OpenFolder,
                lixteen::wb::MacButtonVariant::Capsule,
                [this]()
                {
                    if (m_host)
                    {
                        m_host->RunActiveEditorAction("kicad.Control.openProject");
                    }
                });
    addQuickBtn("智能导入文件...",
                "自动识别 Altium、嘉立创 EDA、OrCAD、Allegro、PADS 与 Eagle 工程文件",
                lixteen::wb::MacIconId::SmartImport,
                lixteen::wb::MacButtonVariant::TintedAccent,
                [this]()
                {
                    if (m_host)
                    {
                        m_host->PromptSmartImportFile();
                    }
                });
    addQuickBtn("扫描导入目录...",
                "扫描外部工程目录并自动配对原理图与 PCB",
                lixteen::wb::MacIconId::OpenFolder,
                lixteen::wb::MacButtonVariant::Capsule,
                [this]()
                {
                    if (m_host)
                    {
                        m_host->PromptSmartImportDirectory();
                    }
                });
    addQuickBtn("从服务器 / Git 打开...",
                "连接企业 Git 仓库或 SMB 共享服务器，克隆/拉取并打开工程",
                lixteen::wb::MacIconId::SyncEco,
                lixteen::wb::MacButtonVariant::Capsule,
                [this]()
                {
                    if (m_host)
                    {
                        m_host->OpenServerAndGitDialog(0);
                    }
                });
    addQuickBtn("同步团队封装库...",
                "从服务器 / Git 同步团队符号库、封装库与 3D 模型并自动挂载",
                lixteen::wb::MacIconId::PartsDb,
                lixteen::wb::MacButtonVariant::Capsule,
                [this]()
                {
                    if (m_host)
                    {
                        m_host->OpenServerAndGitDialog(1);
                    }
                });

    quickInner->Add(quickGrid, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    auto* formatRow = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
    for (const char* fmtName : {"Altium", "嘉立创 EDA", "OrCAD / Allegro", "PADS / Eagle", "KiCad 10", "Git / 团队库"})
    {
        auto* fmtBadge = new lixteen::wb::MacStatusBadge(
            m_quickCard, wxString::FromUTF8(fmtName), lixteen::wb::MacBadgeTone::Neutral, false);
        m_badges.push_back(fmtBadge);
        formatRow->Add(fmtBadge, 0, wxRIGHT | wxBOTTOM, FromDIP(5));
    }
    quickInner->Add(formatRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

    m_rawImportHint =
        "支持直接导入 .PrjPcb/.SchDoc/.PcbDoc、嘉立创、OrCAD、Allegro、PADS 与 Eagle 工程，"
        "自动提取本地符号与封装库，不修改原文件。";
    m_importHint = new wxStaticText(m_quickCard, wxID_ANY, wxString::FromUTF8(m_rawImportHint));
    m_importHint->SetMinSize(wxSize(FromDIP(80), -1));
    quickInner->Add(m_importHint, 0, wxEXPAND);

    quickOuter->Add(quickInner, 1, wxEXPAND | wxALL, FromDIP(14));
    m_quickCard->SetSizer(quickOuter);
    m_leftCol->Add(m_quickCard, 0, wxEXPAND | wxBOTTOM, FromDIP(14));

    // Left Column Bottom Card: Active Project & Checks
    m_activeCard = new lixteen::wb::MacCardPanel(m_scroll, 12);
    m_cards.push_back(m_activeCard);
    auto* activeOuter = new wxBoxSizer(wxVERTICAL);
    auto* activeInner = new wxBoxSizer(wxVERTICAL);

    m_projectStatusBadge = new lixteen::wb::MacStatusBadge(
        m_activeCard, wxString::FromUTF8("未打开工程"), lixteen::wb::MacBadgeTone::Neutral, true);
    m_badges.push_back(m_projectStatusBadge);
    makeCardHeader(m_activeCard, activeInner, "当前工程与设计审查", m_projectStatusBadge);

    m_activeProjectText = new wxStaticText(
        m_activeCard, wxID_ANY, wxString::FromUTF8("当前未打开工程"),
        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE | wxST_NO_AUTORESIZE);
    wxFont actFont = m_activeProjectText->GetFont();
    actFont.SetWeight(wxFONTWEIGHT_SEMIBOLD);
    m_activeProjectText->SetFont(actFont);
    m_activeProjectText->SetMinSize(wxSize(FromDIP(80), m_activeProjectText->GetCharHeight() + FromDIP(3)));
    activeInner->Add(m_activeProjectText, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    auto* activeGrid   = new wxGridSizer(2, 2, FromDIP(8), FromDIP(8));
    auto  addActiveBtn = [&](const char* label,
                            lixteen::wb::MacIconId icon,
                            lixteen::wb::MacButtonVariant variant,
                            std::function<void()> fn)
    {
        auto* btn = new lixteen::wb::MacToolbarButton(
            m_activeCard, wxID_ANY, wxString::FromUTF8(label), icon, variant);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(32);
        btn->Bind(wxEVT_BUTTON, [fn = std::move(fn)](wxCommandEvent&) { fn(); });
        activeGrid->Add(btn, 1, wxEXPAND);
        m_buttons.push_back(btn);
        return btn;
    };

    m_openSchBtn = addActiveBtn("打开原理图",
                                lixteen::wb::MacIconId::Schematic,
                                lixteen::wb::MacButtonVariant::Capsule,
                                [this]()
                                {
                                    if (m_host)
                                    {
                                        m_host->SwitchToOrOpenPlayer(FRAME_SCH);
                                    }
                                });
    m_openPcbBtn = addActiveBtn("打开 PCB 版图",
                                lixteen::wb::MacIconId::PcbBoard,
                                lixteen::wb::MacButtonVariant::Capsule,
                                [this]()
                                {
                                    if (m_host)
                                    {
                                        m_host->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR);
                                    }
                                });
    m_runChecksBtn = addActiveBtn("运行 ERC + DRC",
                                  lixteen::wb::MacIconId::RuleCheck,
                                  lixteen::wb::MacButtonVariant::Capsule,
                                  [this]()
                                  {
                                      if (m_host)
                                      {
                                          m_host->RunLiveChecks(true, true);
                                      }
                                  });
    m_runAiBtn = addActiveBtn("设计规范检查",
                              lixteen::wb::MacIconId::AiSparkles,
                              lixteen::wb::MacButtonVariant::TintedAccent,
                              [this]()
                              {
                                  if (m_host)
                                  {
                                      m_host->TriggerAiDesignReview();
                                  }
                              });

    activeInner->Add(activeGrid, 0, wxEXPAND);
    activeOuter->Add(activeInner, 1, wxEXPAND | wxALL, FromDIP(14));
    m_activeCard->SetSizer(activeOuter);
    m_leftCol->Add(m_activeCard, 0, wxEXPAND);
    m_colsSizer->Add(m_leftCol, 1, wxEXPAND);

    // Right Column: Recent Projects & AI Readiness Card
    m_rightCol = new wxBoxSizer(wxVERTICAL);

    m_recentCard = new lixteen::wb::MacCardPanel(m_scroll, 12);
    m_cards.push_back(m_recentCard);
    auto* recentOuter = new wxBoxSizer(wxVERTICAL);
    auto* recentInner = new wxBoxSizer(wxVERTICAL);

    m_recentCountBadge = new lixteen::wb::MacStatusBadge(
        m_recentCard, wxString::FromUTF8("0 项"), lixteen::wb::MacBadgeTone::Neutral, false);
    m_badges.push_back(m_recentCountBadge);
    makeCardHeader(m_recentCard, recentInner, "最近工程", m_recentCountBadge);

    m_recentListSlot = new lixteen::wb::MacCardPanel(m_recentCard, 8);
    auto* slotSizer  = new wxBoxSizer(wxVERTICAL);
    m_recentList     = new RecentProjectsVList(
        m_recentListSlot,
        [this]()
        {
            if (m_openRecentBtn && m_recentList)
            {
                m_openRecentBtn->Enable(m_recentList->GetSelection() != wxNOT_FOUND);
            }
        },
        [this]()
        {
            openSelectedRecentProject();
        });
    m_recentList->Bind(wxEVT_CONTEXT_MENU, [this](wxContextMenuEvent& aEvt)
    {
        showRecentContextMenu(aEvt.GetPosition());
    });
    slotSizer->Add(m_recentList, 1, wxEXPAND | wxALL, FromDIP(4));
    m_recentListSlot->SetSizer(slotSizer);
    recentInner->Add(m_recentListSlot, 1, wxEXPAND | wxBOTTOM, FromDIP(10));

    auto* recentBtnRow = new wxWrapSizer(wxHORIZONTAL);
    m_undoRecentBtn = new lixteen::wb::MacToolbarButton(
        m_recentCard, wxID_ANY, wxString::FromUTF8("撤销移除"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    m_undoRecentBtn->SetUseParentBg(true);
    m_undoRecentBtn->SetMinHeightDip(30);
    m_undoRecentBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { undoRecentRemoval(); });
    m_undoRecentBtn->Hide();
    m_buttons.push_back(m_undoRecentBtn);
    recentBtnRow->Add(m_undoRecentBtn, 0, wxRIGHT, FromDIP(8));
    m_openRecentBtn = new lixteen::wb::MacToolbarButton(
        m_recentCard, wxID_ANY, wxString::FromUTF8("打开选中工程"),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::Capsule);
    m_openRecentBtn->SetUseParentBg(true);
    m_openRecentBtn->SetMinHeightDip(30);
    m_openRecentBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        openSelectedRecentProject();
    });
    m_buttons.push_back(m_openRecentBtn);
    recentBtnRow->Add(m_openRecentBtn, 0);
    recentInner->Add(recentBtnRow, 0, wxALIGN_RIGHT);

    recentOuter->Add(recentInner, 1, wxEXPAND | wxALL, FromDIP(14));
    m_recentCard->SetSizer(recentOuter);
    m_rightCol->Add(m_recentCard, 1, wxEXPAND | wxBOTTOM, FromDIP(14));

    // Right Column Bottom Card: AI Readiness & Security
    m_aiCard = new lixteen::wb::MacCardPanel(m_scroll, 12);
    m_cards.push_back(m_aiCard);
    auto* aiOuter = new wxBoxSizer(wxVERTICAL);
    auto* aiInner = new wxBoxSizer(wxVERTICAL);

    m_aiKeyBadge = new lixteen::wb::MacStatusBadge(
        m_aiCard, wxString::FromUTF8("未配置密钥"), lixteen::wb::MacBadgeTone::Warning, true);
    m_badges.push_back(m_aiKeyBadge);
    makeCardHeader(m_aiCard, aiInner, "设计助手与模型接口", m_aiKeyBadge);

    m_aiEndpointText  = new wxStaticText(m_aiCard, wxID_ANY, wxEmptyString);
    m_aiKeyStatusText = new wxStaticText(m_aiCard, wxID_ANY, wxEmptyString);
    m_aiEndpointText->SetMinSize(wxSize(FromDIP(80), -1));
    m_aiKeyStatusText->SetMinSize(wxSize(FromDIP(80), -1));
    aiInner->Add(m_aiEndpointText, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
    aiInner->Add(m_aiKeyStatusText, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    auto* aiBtnRow = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
    auto  addAiBtn = [&](const char* label,
                        lixteen::wb::MacIconId icon,
                        lixteen::wb::MacButtonVariant variant,
                        std::function<void()> fn)
    {
        auto* btn = new lixteen::wb::MacToolbarButton(
            m_aiCard, wxID_ANY, wxString::FromUTF8(label), icon, variant);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(29);
        btn->Bind(wxEVT_BUTTON, [fn = std::move(fn)](wxCommandEvent&) { fn(); });
        aiBtnRow->Add(btn, 0, wxRIGHT | wxBOTTOM, FromDIP(6));
        m_buttons.push_back(btn);
    };

    addAiBtn("AI 接口与密钥...",
             lixteen::wb::MacIconId::Properties,
             lixteen::wb::MacButtonVariant::Capsule,
             [this]()
             {
                 if (m_host)
                 {
                     m_host->OpenAiSettingsDialog(0);
                 }
             });
    addAiBtn("模型密钥管理...",
             lixteen::wb::MacIconId::CommandKey,
             lixteen::wb::MacButtonVariant::Capsule,
             [this]()
             {
                 if (m_host)
                 {
                     m_host->OpenAiSettingsDialog(1);
                 }
             });
    addAiBtn("联动 Antigravity",
             lixteen::wb::MacIconId::OpenFolder,
             lixteen::wb::MacButtonVariant::Capsule,
             [this]()
             {
                 if (m_host)
                 {
                     (void)m_host->LaunchAndLinkAntigravityDesktop("", true);
                 }
             });
    addAiBtn("AI 设计助手",
             lixteen::wb::MacIconId::AiSparkles,
             lixteen::wb::MacButtonVariant::TintedAccent,
             [this]()
             {
                 if (m_host)
                 {
                     m_host->ToggleAgentPane();
                 }
             });
    aiInner->Add(aiBtnRow, 0, wxEXPAND);

    aiOuter->Add(aiInner, 1, wxEXPAND | wxALL, FromDIP(14));
    m_aiCard->SetSizer(aiOuter);
    m_rightCol->Add(m_aiCard, 0, wxEXPAND);

    m_colsSizer->Add(m_rightCol, 1, wxEXPAND);

    m_pageSizer->Add(m_colsSizer, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(18));
    m_scroll->SetSizer(m_pageSizer);

    m_scroll->Bind(wxEVT_SIZE, [this](wxSizeEvent& aEvt)
    {
        aEvt.Skip();
        reflowResponsiveLayout(false);
    });

    outerSizer->Add(m_scroll, 1, wxEXPAND);
    SetSizer(outerSizer);
    ApplyTheme(m_host ? m_host->IsDarkWorkbenchTheme() : true);
    RefreshWelcomeState();
}

void LIXTEEN_WELCOME_PANEL::reflowResponsiveLayout(bool aForce)
{
    if (!m_scroll || !m_colsSizer || !m_pageSizer)
    {
        return;
    }

    int availW = m_scroll->GetClientSize().x;
    if (availW <= 0)
    {
        availW = GetClientSize().x;
    }
    if (availW <= FromDIP(120))
    {
        return;
    }

    int       cols     = (availW < FromDIP(LixteenScaleUiDip(740))) ? 1 : 2;
    const int outerPad = FromDIP(18) * 2;
    int       colGap   = (cols == 2) ? FromDIP(14) : 0;
    int       colW     = std::max(FromDIP(180), (availW - outerPad - colGap) / cols);
    int       innerW   = std::max(FromDIP(150), colW - FromDIP(32));

    auto applyColsAndWrap = [&](int aCols)
    {
        cols   = aCols;
        colGap = (cols == 2) ? FromDIP(14) : 0;
        colW   = std::max(FromDIP(180), (availW - outerPad - colGap) / cols);
        innerW = std::max(FromDIP(150), colW - FromDIP(32));
        if (m_colsSizer->GetCols() != cols)
        {
            m_colsSizer->SetCols(cols);
            m_currentCols = cols;
        }
        const int wrapW = std::max(FromDIP(140), innerW - FromDIP(8));
        m_lastWrapWidth = wrapW;
        if (m_importHint)
        {
            WrapCjkTextToWidth(m_importHint, wxString::FromUTF8(m_rawImportHint), wrapW);
            m_importHint->SetMinSize(wxSize(FromDIP(80), -1));
        }
        if (m_aiEndpointText)
        {
            WrapCjkTextToWidth(m_aiEndpointText, wxString::FromUTF8(m_rawAiEndpoint), wrapW);
            m_aiEndpointText->SetMinSize(wxSize(FromDIP(80), -1));
        }
        if (m_aiKeyStatusText)
        {
            WrapCjkTextToWidth(m_aiKeyStatusText, wxString::FromUTF8(m_rawAiKeyStatus), wrapW);
            m_aiKeyStatusText->SetMinSize(wxSize(FromDIP(80), -1));
        }
        for (lixteen::wb::MacCardPanel* card : m_cards)
        {
            if (card)
            {
                card->InvalidateBestSize();
                card->Layout();
            }
        }
        m_pageSizer->Layout();
        m_scroll->Layout();
        m_scroll->FitInside();
    };

    const int wrapW = std::max(FromDIP(140), innerW - FromDIP(8));
    if (aForce || (m_colsSizer->GetCols() != cols) || m_lastWrapWidth < 0 || std::abs(wrapW - m_lastWrapWidth) >= 4)
    {
        applyColsAndWrap(cols);
        // Overflow guard: if two side-by-side cards exceed client width (e.g. at Large font
        // scale or narrow center viewport), fall back cleanly to 1 full-width column.
        if (cols == 2 && m_pageSizer->GetMinSize().x > availW)
        {
            applyColsAndWrap(1);
        }
        const wxSize virtSz = m_scroll->GetVirtualSize();
        if (virtSz.x > availW)
        {
            m_scroll->SetVirtualSize(availW, std::max(virtSz.y, m_pageSizer->GetMinSize().y));
            m_scroll->Layout();
        }
    }
}

void LIXTEEN_WELCOME_PANEL::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(aDark);

    const wxColour canvasBg = aDark ? pal.surfaceBg : pal.chromeBg;
    const wxColour cardBg   = aDark ? pal.chromeBg : pal.surfaceBg;
    const wxColour slotBg   = pal.surfaceBg;

    SetBackgroundColour(canvasBg);
    if (m_scroll)
    {
        m_scroll->SetBackgroundColour(canvasBg);
    }
    if (m_titleText)
    {
        m_titleText->SetBackgroundColour(canvasBg);
        m_titleText->SetForegroundColour(pal.textPrimary);
    }
    if (m_subtitleText)
    {
        m_subtitleText->SetBackgroundColour(canvasBg);
        m_subtitleText->SetForegroundColour(pal.textSecondary);
    }
    if (m_heroDivider)
    {
        m_heroDivider->SetBackgroundColour(pal.hairline);
        m_heroDivider->Refresh();
    }
    if (m_brandBadge)
    {
        m_brandBadge->Refresh();
    }
    for (lixteen::wb::MacCardPanel* card : m_cards)
    {
        if (card)
        {
            card->SetCardColours(cardBg, pal.hairline);
        }
    }
    if (m_recentListSlot)
    {
        m_recentListSlot->SetCardColours(slotBg, pal.hairline);
    }
    for (wxStaticText* hdr : m_cardTitles)
    {
        if (hdr)
        {
            hdr->SetBackgroundColour(cardBg);
            hdr->SetForegroundColour(pal.textPrimary);
        }
    }
    if (m_importHint)
    {
        m_importHint->SetBackgroundColour(cardBg);
        m_importHint->SetForegroundColour(pal.textSecondary);
    }
    if (m_activeProjectText)
    {
        m_activeProjectText->SetBackgroundColour(cardBg);
        m_activeProjectText->SetForegroundColour(pal.accentSoftFg);
    }
    if (m_aiEndpointText)
    {
        m_aiEndpointText->SetBackgroundColour(cardBg);
        m_aiEndpointText->SetForegroundColour(pal.textPrimary);
    }
    if (m_aiKeyStatusText)
    {
        m_aiKeyStatusText->SetBackgroundColour(cardBg);
        m_aiKeyStatusText->SetForegroundColour(pal.textSecondary);
    }
    if (m_recentList)
    {
        m_recentList->ApplyTheme(aDark);
    }
    for (lixteen::wb::MacStatusBadge* badge : m_badges)
    {
        if (badge)
        {
            badge->ApplyTheme(aDark);
        }
    }
    for (lixteen::wb::MacToolbarButton* btn : m_buttons)
    {
        if (btn)
        {
            btn->ApplyTheme(aDark);
        }
    }
    if (m_cloudAccountBtn)
    {
        m_cloudAccountBtn->ApplyTheme(aDark);
    }
    Refresh();
}

void LIXTEEN_WELCOME_PANEL::RefreshWelcomeState()
{
    if (!m_host || !m_scroll)
    {
        return;
    }

    KICAD_MANAGER_FRAME* mgr          = m_host->ManagerFrame();
    const bool           active       = mgr && mgr->IsProjectActive();
    const wxString       curProjPath  = active ? mgr->GetProjectFileName() : wxString();
    const int            wsCount      = static_cast<int>(m_host->WorkspaceProjects().size());
    const int            wsIdx        = m_host->ActiveWorkspaceProjectIndex();
    const std::string    projDispName = m_host->ActiveProjectDisplayName();
    bool                 anyChanged   = !m_hasStateCache;

    if (!m_hasStateCache || m_lastProjectActive != active || m_lastProjectPath != curProjPath ||
        m_lastWorkspaceCount != wsCount || m_lastWorkspaceIdx != wsIdx ||
        m_lastProjectDispName != projDispName)
    {
        m_lastProjectActive   = active;
        m_lastProjectPath     = curProjPath;
        m_lastWorkspaceCount  = wsCount;
        m_lastWorkspaceIdx    = wsIdx;
        m_lastProjectDispName = projDispName;
        anyChanged            = true;

        if (m_projectStatusBadge)
        {
            std::string badgeUtf8 = active ? "工程已就绪" : "未打开工程";
            if (active && wsCount >= 2 && wsIdx >= 0)
            {
                badgeUtf8 = "已开 " + std::to_string(wsCount) + " 项 · 当前 " +
                            std::to_string(wsIdx + 1) + "/" + std::to_string(wsCount);
            }
            m_projectStatusBadge->SetBadge(
                wxString::FromUTF8(badgeUtf8),
                active ? lixteen::wb::MacBadgeTone::Success : lixteen::wb::MacBadgeTone::Neutral,
                true);
        }
        if (m_activeProjectText)
        {
            wxString labelText;
            if (!active)
            {
                labelText = wxString::FromUTF8("当前未打开工程（可从上方新建、打开或导入外部工程）");
            }
            else if (wsCount >= 2 && !projDispName.empty())
            {
                labelText = wxString::FromUTF8("当前活动项目：" + projDispName + "  (") + curProjPath +
                            wxS(")");
            }
            else
            {
                labelText = wxString::FromUTF8("已打开工程：") + curProjPath;
            }
            m_activeProjectText->SetLabel(labelText);
            m_activeProjectText->SetToolTip(labelText);
        }

        if (m_openSchBtn)
        {
            m_openSchBtn->Enable(active);
        }
        if (m_openPcbBtn)
        {
            m_openPcbBtn->Enable(active);
        }
        if (m_runChecksBtn)
        {
            m_runChecksBtn->Enable(active);
        }
        if (m_runAiBtn)
        {
            m_runAiBtn->Enable(active);
        }
    }

    std::vector<wxString> curRecent;
    if (mgr)
    {
        FILE_HISTORY& history = mgr->GetFileHistory();
        const size_t  cnt     = history.GetCount();
        curRecent.reserve(cnt);
        std::set<wxString> seenNorm;
        for (size_t i = 0; i < cnt; ++i)
        {
            wxString p = history.GetHistoryFile(i).Trim(true).Trim(false);
            if (p.IsEmpty()) continue;
            wxString norm = p.Lower();
            norm.Replace(wxS("/"), wxS("\\"));
            if (!seenNorm.insert(norm).second) continue;
            curRecent.push_back(p);
        }
    }
    if (!m_hasStateCache || curRecent != m_lastRecentFiles)
    {
        if (!m_beforeRemoval.empty() && curRecent != m_afterRemoval)
        {
            m_beforeRemoval.clear();
            m_afterRemoval.clear();
        }
        if (m_undoRecentBtn)
            m_undoRecentBtn->Show(!m_beforeRemoval.empty());
        m_lastRecentFiles = curRecent;
        anyChanged        = true;
        if (m_recentList)
        {
            m_recentList->SetProjects(curRecent);

            if (m_recentCountBadge)
            {
                m_recentCountBadge->SetBadge(
                    wxString::FromUTF8(std::to_string(curRecent.size()) + " 项"),
                    lixteen::wb::MacBadgeTone::Neutral,
                    false);
            }
        }
        if (m_openRecentBtn && m_recentList)
        {
            m_openRecentBtn->Enable(m_recentList->GetCount() > 0 &&
                                    m_recentList->GetSelection() != wxNOT_FOUND);
        }
    }

    if (!m_hasStateCache || !m_aiCacheValid)
    {
        anyChanged = true;
        if (!m_aiCacheValid)
        {
            m_cachedAiCfg     = m_host->LoadAiEndpointConfig();
            m_cachedKeyStatus = lixteen::ai::GetProviderApiKeyStatus(m_cachedAiCfg.provider);
            m_cachedHasKey    = (m_cachedKeyStatus == lixteen::ai::ModelApiKeyStatus::Enabled);
            m_aiCacheValid    = true;
        }
        const auto& cfg       = m_cachedAiCfg;
        const auto  keySt     = m_cachedKeyStatus;
        const bool  isDesktop = (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop);
        const bool  isCodex   = (cfg.provider == lixteen::ai::AiProviderKind::CodexCli);
        if (m_aiKeyBadge)
        {
            if (isDesktop)
            {
                m_aiKeyBadge->SetBadge(
                    wxString::FromUTF8("已关联 Antigravity"),
                    lixteen::wb::MacBadgeTone::Accent,
                    true);
            }
            else if (isCodex)
            {
                m_aiKeyBadge->SetBadge(
                    wxString::FromUTF8("已关联 Codex"),
                    lixteen::wb::MacBadgeTone::Accent,
                    true);
            }
            else if (keySt == lixteen::ai::ModelApiKeyStatus::Enabled)
            {
                m_aiKeyBadge->SetBadge(
                    wxString::FromUTF8("密钥已启用"),
                    lixteen::wb::MacBadgeTone::Success,
                    true);
            }
            else if (keySt == lixteen::ai::ModelApiKeyStatus::Disabled)
            {
                m_aiKeyBadge->SetBadge(
                    wxString::FromUTF8("密钥已停用"),
                    lixteen::wb::MacBadgeTone::Warning,
                    true);
            }
            else
            {
                m_aiKeyBadge->SetBadge(
                    wxString::FromUTF8("未配置密钥"),
                    lixteen::wb::MacBadgeTone::Warning,
                    true);
            }
        }
        const std::string dispUrl =
            (cfg.base_url.size() > 38) ? (cfg.base_url.substr(0, 35) + "...") : cfg.base_url;
        m_rawAiEndpoint =
            "方式：" + std::string(lixteen::ai::ProviderName(cfg.provider)) +
            "  |  模型：" + cfg.model + "\n接口：" + dispUrl;
        if (m_aiEndpointText)
        {
            const std::string fullTip =
                "方式：" + std::string(lixteen::ai::ProviderName(cfg.provider)) +
                "\n模型：" + cfg.model + "\n接口：" + cfg.base_url;
            m_aiEndpointText->SetToolTip(wxString::FromUTF8(fullTip));
        }
        if (isDesktop)
        {
            m_rawAiKeyStatus =
                "已关联本机 Antigravity 客户端，可在右侧助手面板直接协同操作。";
        }
        else if (isCodex)
        {
            m_rawAiKeyStatus =
                "已关联本机 Codex 客户端，可在右侧助手面板直接协同操作。";
        }
        else if (keySt == lixteen::ai::ModelApiKeyStatus::Enabled)
        {
            m_rawAiKeyStatus =
                "当前模型（「" + cfg.model + "」）独立密钥已加密启用，可在“模型密钥管理...”禁用、更改或删除";
        }
        else if (keySt == lixteen::ai::ModelApiKeyStatus::Disabled)
        {
            m_rawAiKeyStatus =
                "当前模型（「" + cfg.model + "」）的 API 密钥处于禁用状态，请点击“模型密钥管理...”一键启用";
        }
        else
        {
            m_rawAiKeyStatus =
                "当前模型（「" + cfg.model + "」）尚未保存密钥：请点击“AI 接口与密钥...”为该模型保存新密钥";
        }
    }

    if (m_cloudAccountBtn && m_host)
    {
        const auto   sess     = m_host->GetCloudAccountSession();
        const bool   signedIn = sess.has_value() && !sess->session_token.empty();
        const wxSize prevBest = m_cloudAccountBtn->GetBestSize();
        if (signedIn)
        {
            using Dot = lixteen::wb::LixteenTopbarAvatarButton::SyncDotTone;
            Dot tone  = Dot::SyncedGreen;
            if (m_host->IsCloudSyncBusy())
                tone = Dot::SyncingBlue;
            else if (m_host->HasCloudSyncConflict())
                tone = Dot::ConflictAmber;

            const std::string suffix = m_host->HasCloudSyncConflict() ? " · 云端冲突" : " · 已同步";
            m_cloudAccountBtn->SetSignedIn(sess->user.name, sess->user.email, sess->user.image, tone, true, suffix);
            m_cloudAccountBtn->SetToolTip(wxString::FromUTF8(
                "已登录 ViaLeap 账号：" + sess->user.email + "\n" + m_host->GetCloudSyncStatusSummary() +
                "\n头像与 Lixteen Browser 同步 · 点击打开账号卡片"));
        }
        else
        {
            m_cloudAccountBtn->SetSignedOut(true, "登录 ViaLeap 账号");
            m_cloudAccountBtn->SetToolTip(wxString::FromUTF8(
                "与 Lixteen Browser 共用账号与同步头像 · 登录开启设置与全域快捷键云同步"));
        }
        if (m_cloudAccountBtn->GetBestSize() != prevBest)
        {
            anyChanged = true;
        }
    }

    m_hasStateCache = true;
    if (anyChanged)
    {
        reflowResponsiveLayout(true);
        Layout();
    }
}

int LIXTEEN_WELCOME_PANEL::RecentProjectCount() const
{
    return m_recentList ? static_cast<int>(m_recentList->GetCount()) : 0;
}

bool LIXTEEN_WELCOME_PANEL::VerifyResponsiveBounds(std::string* aOutDiag) const
{
    const wxSize clientSz = GetClientSize();
    if (clientSz.x <= 0 || clientSz.y <= 0)
    {
        if (aOutDiag)
        {
            *aOutDiag = "welcome panel client size invalid";
        }
        return false;
    }

    struct CardCheck
    {
        const char*                name;
        lixteen::wb::MacCardPanel* card;
    };
    const CardCheck cards[] = {
        {"quick_card", m_quickCard},
        {"active_card", m_activeCard},
        {"recent_card", m_recentCard},
        {"ai_card", m_aiCard},
    };

    const int          minCardW = FromDIP(180);
    std::ostringstream diag;
    diag << "client=(" << clientSz.x << "x" << clientSz.y << "), cols=" << m_currentCols;

    for (const auto& c : cards)
    {
        if (!c.card)
        {
            if (aOutDiag)
            {
                *aOutDiag = std::string(c.name) + " is null";
            }
            return false;
        }
        const wxPoint pt   = ScreenToClient(c.card->GetScreenPosition());
        const wxSize  sz   = c.card->GetSize();
        const wxSize  best = c.card->GetBestSize();
        diag << ", " << c.name << "=[" << pt.x << ".." << (pt.x + sz.x)
             << ", h=" << sz.y << "/" << best.y << "]";
        if (sz.x < minCardW || pt.x < -1 || pt.x + sz.x > clientSz.x + 2 || sz.y + 2 < best.y)
        {
            if (aOutDiag)
            {
                *aOutDiag = "overflow/underflow in " + diag.str();
            }
            return false;
        }
    }

    if (aOutDiag)
    {
        *aOutDiag = diag.str();
    }
    return true;
}

void LIXTEEN_WELCOME_PANEL::openSelectedRecentProject()
{
    if (!m_host || !m_recentList || m_host->IsImportInProgress() || m_recycling)
    {
        return;
    }

    const int sel = m_recentList->GetSelection();
    if (sel == wxNOT_FOUND)
    {
        return;
    }

    const wxString path = m_recentList->GetPathAt(sel);
    if (path.IsEmpty() || !wxFileExists(path))
    {
        LixteenShowMessageBox(wxString::FromUTF8("该最近工程文件已不存在：") + path,
                     wxString::FromUTF8("ViaLeap"),
                     wxOK | wxICON_WARNING, this);
        return;
    }

    if (KICAD_MANAGER_FRAME* mgr = m_host->ManagerFrame())
    {
        mgr->LoadProject(wxFileName(path));
    }
}

namespace
{
std::vector<std::filesystem::path> OpenRecentProjects(LIXTEEN_WORKBENCH_HOST& host)
{
    std::vector<std::filesystem::path> open;
    if (auto* mgr = host.ManagerFrame(); mgr && mgr->IsProjectActive())
        open.emplace_back(mgr->GetProjectFileName().ToStdWstring());
    for (const auto& project : host.WorkspaceProjects())
        open.push_back(project.project_file);
    return open;
}

bool SameRecentRecord(wxString a, wxString b)
{
    a.Replace(wxS("/"), wxS("\\"));
    b.Replace(wxS("/"), wxS("\\"));
    return a.Trim().Trim(false).IsSameAs(b.Trim().Trim(false), false);
}
} // namespace

void LIXTEEN_WELCOME_PANEL::removeRecentRecord(const wxString& path, bool allowUndo)
{
    auto* mgr = m_host->ManagerFrame();
    if (!mgr || m_host->IsImportInProgress() || (allowUndo && m_recycling))
        return;

    auto& history = mgr->GetFileHistory();
    const auto count = history.GetCount();
    for (size_t i = count; i > 0; --i)
        if (SameRecentRecord(history.GetHistoryFile(i - 1), path))
            history.RemoveFileFromHistory(i - 1);
    if (history.GetCount() == count)
        return;

    m_beforeRemoval.clear();
    m_afterRemoval.clear();
    if (allowUndo)
    {
        m_beforeRemoval = m_lastRecentFiles;
        for (const auto& file : m_beforeRemoval)
            if (!SameRecentRecord(file, path))
                m_afterRemoval.push_back(file);
    }
    RefreshWelcomeState();
}

void LIXTEEN_WELCOME_PANEL::undoRecentRemoval()
{
    if (!m_host || !m_host->ManagerFrame() || m_host->IsImportInProgress() || m_recycling)
        return;
    RefreshWelcomeState();
    if (m_beforeRemoval.empty() || m_lastRecentFiles != m_afterRemoval)
        return;
    auto& history = m_host->ManagerFrame()->GetFileHistory();
    for (auto it = m_beforeRemoval.rbegin(); it != m_beforeRemoval.rend(); ++it)
        history.AddFileToHistory(*it);
    m_beforeRemoval.clear();
    m_afterRemoval.clear();
    RefreshWelcomeState();
}

void LIXTEEN_WELCOME_PANEL::recycleRecentProject(const wxString& path)
{
    using namespace lixteen::wb;
    if (m_recycling || !m_host || !m_host->ManagerFrame() || m_host->IsImportInProgress()
        || m_host->IsProjectSwitchInProgress())
        return;
    const auto plan = lixteen::workbench::PlanRecentProjectRemoval(
        std::filesystem::path(path.ToStdWstring()), OpenRecentProjects(*m_host));
    if (!plan.Ready())
    {
        ShowSequoiaNotice(this, "无法删除工程数据", plan.blocked, SequoiaDialogIcon::Warning);
        return;
    }

    SequoiaActionDialogSpec spec;
#ifdef __APPLE__
    spec.title = "将工程数据移到废纸篓？";
    spec.message = wxFileName(path).GetPath().ToStdString(wxConvUTF8)
                   + "\n\n以下 " + std::to_string(plan.files.size()) + " 个文件将移到废纸篓：\n";
#else
    spec.title = "将工程数据移到回收站？";
    spec.message = wxFileName(path).GetPath().ToStdString(wxConvUTF8)
                   + "\n\n以下 " + std::to_string(plan.files.size()) + " 个文件将移到 Windows 回收站：\n";
#endif
    for (const auto& file : plan.files)
        spec.message += "\n•  " + wxString(file.path.filename().wstring()).ToStdString(wxConvUTF8);
    spec.message += "\n\n同时移除最近记录。保留所在文件夹、其他文件、备份和外部导入原件。";
#ifdef __APPLE__
    spec.primary_label = "移到废纸篓";
#else
    spec.primary_label = "移到回收站";
#endif
    spec.primary_variant = MacButtonVariant::DangerSoft;
    spec.default_to_cancel = true;
    m_recycling = true;
    const auto action = ShowSequoiaActionDialog(this, spec).action;
    if (action == SequoiaDialogAction::Primary && !m_host->IsImportInProgress()
        && !m_host->IsProjectSwitchInProgress())
    {
        const auto error = lixteen::workbench::RecycleRecentProject(plan, OpenRecentProjects(*m_host), GetHandle());
        if (error.empty())
            removeRecentRecord(path, false);
        else
#ifdef __APPLE__
            ShowSequoiaNotice(this, "移到废纸篓未完成", error, SequoiaDialogIcon::Warning);
#else
            ShowSequoiaNotice(this, "移到回收站未完成", error, SequoiaDialogIcon::Warning);
#endif
    }
    m_recycling = false;
}

void LIXTEEN_WELCOME_PANEL::showRecentContextMenu(const wxPoint& aPos)
{
    if (!m_recentList || !m_host || !m_host->ManagerFrame() || m_recycling
        || m_host->IsImportInProgress() || m_host->IsProjectSwitchInProgress())
        return;

    const bool keyboard = aPos == wxDefaultPosition;
    const wxPoint pt = keyboard ? FromDIP(wxPoint(12, 12)) : m_recentList->ScreenToClient(aPos);
    const int hit = keyboard ? m_recentList->GetSelection() : m_recentList->VirtualHitTest(pt.y);
    if (hit == wxNOT_FOUND || static_cast<size_t>(hit) >= m_recentList->GetCount())
        return;

    m_recentList->SetSelection(hit);
    m_recentList->Refresh();
    const wxString path = m_recentList->GetPathAt(hit);
    if (path.empty())
        return;

    wxMenu menu;
    auto* open = menu.Append(wxID_ANY, wxString::FromUTF8("打开该工程"));
    auto* dir = menu.Append(wxID_ANY, wxString::FromUTF8("打开所在文件夹"));
    menu.AppendSeparator();
    auto* forget = menu.Append(wxID_ANY, wxString::FromUTF8("从最近工程移除"));
    auto* recycle = menu.Append(wxID_ANY, wxString::FromUTF8("删除工程数据…"));
    const auto plan = lixteen::workbench::PlanRecentProjectRemoval(
        std::filesystem::path(path.ToStdWstring()), OpenRecentProjects(*m_host));
    if (!plan.Ready())
    {
        recycle->Enable(false);
        menu.Append(wxID_ANY, wxString::FromUTF8(plan.blocked))->Enable(false);
    }
    const int choice = m_recentList->GetPopupMenuSelectionFromUser(menu, pt);
    if (choice == wxID_NONE || m_host->IsImportInProgress() || m_host->IsProjectSwitchInProgress())
        return;
    if (choice == forget->GetId())
        removeRecentRecord(path, true);
    else if (choice == recycle->GetId())
        recycleRecentProject(path);
    else if (choice == dir->GetId())
    {
        const auto folder = wxFileName(path).GetPath();
        if (!folder.empty())
            wxLaunchDefaultApplication(folder);
    }
    else if (choice == open->GetId() && m_recentList->GetPathAt(m_recentList->GetSelection()) == path)
        openSelectedRecentProject();
}
