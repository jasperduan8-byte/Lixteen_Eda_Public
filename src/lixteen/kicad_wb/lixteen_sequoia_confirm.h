#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"

#include <lixteen_theme_bridge.h>

#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <string>

namespace lixteen::wb
{

enum class SequoiaDialogIcon
{
    Info = 0,
    Warning,
    SwitchAccount,
};

enum class SequoiaDialogAction
{
    Cancel = 0,
    Primary,
    Secondary,
};

struct SequoiaActionDialogSpec
{
    std::string       title;
    std::string       message;
    SequoiaDialogIcon icon               = SequoiaDialogIcon::Warning;
    std::string       primary_label      = "确定";
    MacButtonVariant  primary_variant    = MacButtonVariant::PrimaryAccent;
    std::string       secondary_label;  ///< Optional 3rd action button (e.g., "仅退出登录")
    MacButtonVariant  secondary_variant  = MacButtonVariant::DangerSoft;
    std::string       cancel_label       = "取消";
    std::string       checkbox_label;   ///< Optional checkbox inside dialog body
    bool              checkbox_initial   = false;
    bool              default_to_cancel  = true;
};

struct SequoiaActionDialogResult
{
    SequoiaDialogAction action           = SequoiaDialogAction::Cancel;
    bool                checkbox_checked = false;
};

inline SequoiaActionDialogResult ShowSequoiaActionDialog(
    wxWindow*                      aParent,
    const SequoiaActionDialogSpec& aSpec)
{
    SequoiaActionDialogResult out;

    const LIXTEEN_THEME_MODE mode    = LixteenGetActiveThemeMode();
    const MacThemePalette    pal     = GetMacPalette(mode);
    const bool               isDark  = pal.dark;
    const wxColour           outerBg = pal.chromeBg;
    const wxColour           cardBg  = isDark ? pal.subBarBg : pal.surfaceBg;

    wxDialog dlg(aParent, wxID_ANY, wxString::FromUTF8(aSpec.title),
                 wxDefaultPosition, wxDefaultSize,
                 wxCAPTION | wxCLOSE_BOX | wxSTAY_ON_TOP);
    dlg.SetName(wxS("LixteenSkipTheme"));
    ApplyMacWindowTitlebarTheme(&dlg, isDark);
    dlg.SetBackgroundColour(outerBg);
    dlg.SetForegroundColour(pal.textPrimary);

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Rounded Sequoia card body
    auto* bodyCard = new MacCardPanel(&dlg, 12);
    bodyCard->SetCardColours(cardBg, pal.hairline);
    auto* bodyOuter = new wxBoxSizer(wxVERTICAL);
    auto* topRow    = new wxBoxSizer(wxHORIZONTAL);

    // Semantic circular badge icon (drawn cleanly via MacStatusBadge-like rounded pill or styled static)
    auto* iconBadge = new MacCardPanel(bodyCard, 18);
    wxColour badgeBg = pal.accentBlueSoftBg;
    wxColour badgeFg = pal.accentBlueSoftFg;
    wxString badgeGlyph = wxString::FromUTF8("i");
    if (aSpec.icon == SequoiaDialogIcon::Warning)
    {
        badgeBg    = pal.accentAmberSoftBg;
        badgeFg    = pal.accentAmberSoftFg;
        badgeGlyph = wxString::FromUTF8("!");
    }
    else if (aSpec.icon == SequoiaDialogIcon::SwitchAccount)
    {
        badgeBg    = pal.accentBlueSoftBg;
        badgeFg    = pal.accentBlueSoftFg;
        badgeGlyph = wxString::FromUTF8("⇄");
    }
    iconBadge->SetCardColours(badgeBg, badgeFg.ChangeLightness(isDark ? 70 : 145));
    iconBadge->SetMinSize(dlg.FromDIP(wxSize(36, 36)));
    iconBadge->SetMaxSize(dlg.FromDIP(wxSize(36, 36)));
    {
        auto* iconSz = new wxBoxSizer(wxVERTICAL);
        auto* glyph  = new wxStaticText(iconBadge, wxID_ANY, badgeGlyph,
                                        wxDefaultPosition, wxDefaultSize, wxALIGN_CENTER_HORIZONTAL);
        glyph->SetBackgroundColour(badgeBg);
        glyph->SetForegroundColour(badgeFg);
        wxFont gf = dlg.GetFont();
        gf.SetPointSize(gf.GetPointSize() + 3);
        gf.SetWeight(wxFONTWEIGHT_BOLD);
        glyph->SetFont(gf);
        iconSz->AddStretchSpacer(1);
        iconSz->Add(glyph, 0, wxALIGN_CENTER_HORIZONTAL);
        iconSz->AddStretchSpacer(1);
        iconBadge->SetSizer(iconSz);
    }
    topRow->Add(iconBadge, 0, wxALIGN_TOP | wxRIGHT, dlg.FromDIP(12));

    auto* textCol = new wxBoxSizer(wxVERTICAL);
    auto* titleLbl = new wxStaticText(bodyCard, wxID_ANY, wxString::FromUTF8(aSpec.title));
    titleLbl->SetBackgroundColour(cardBg);
    titleLbl->SetForegroundColour(pal.textPrimary);
    {
        wxFont tf = dlg.GetFont();
        tf.SetPointSize(tf.GetPointSize() + 1);
        tf.SetWeight(wxFONTWEIGHT_BOLD);
        titleLbl->SetFont(tf);
    }
    textCol->Add(titleLbl, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(6));

    auto* msgLbl = new wxStaticText(bodyCard, wxID_ANY, wxString::FromUTF8(aSpec.message));
    msgLbl->SetBackgroundColour(cardBg);
    msgLbl->SetForegroundColour(pal.textSecondary);
    msgLbl->Wrap(dlg.FromDIP(410));
    textCol->Add(msgLbl, 0, wxEXPAND);

    wxCheckBox* optCheck = nullptr;
    if (!aSpec.checkbox_label.empty())
    {
        optCheck = new wxCheckBox(bodyCard, wxID_ANY, wxString::FromUTF8(aSpec.checkbox_label));
        optCheck->SetValue(aSpec.checkbox_initial);
        optCheck->SetBackgroundColour(cardBg);
        optCheck->SetForegroundColour(pal.textPrimary);
        textCol->Add(optCheck, 0, wxEXPAND | wxTOP, dlg.FromDIP(10));
    }

    topRow->Add(textCol, 1, wxEXPAND);
    bodyOuter->Add(topRow, 1, wxEXPAND | wxALL, dlg.FromDIP(16));
    bodyCard->SetSizer(bodyOuter);
    root->Add(bodyCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    // Footer action row
    auto* footerRow = new wxBoxSizer(wxHORIZONTAL);
    footerRow->AddStretchSpacer(1);

    SequoiaDialogAction chosen = SequoiaDialogAction::Cancel;

    auto* cancelBtn = new MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8(aSpec.cancel_label.empty() ? "取消" : aSpec.cancel_label),
        MacIconId::None, MacButtonVariant::QuickChip);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(30);
    cancelBtn->ApplyTheme(isDark);
    cancelBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        chosen = SequoiaDialogAction::Cancel;
        dlg.EndModal(wxID_CANCEL);
    });
    footerRow->Add(cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

    if (!aSpec.secondary_label.empty())
    {
        auto* secBtn = new MacToolbarButton(
            &dlg, wxID_NO, wxString::FromUTF8(aSpec.secondary_label),
            MacIconId::None, aSpec.secondary_variant);
        secBtn->SetUseParentBg(true);
        secBtn->SetMinHeightDip(30);
        secBtn->ApplyTheme(isDark);
        secBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
            chosen = SequoiaDialogAction::Secondary;
            dlg.EndModal(wxID_NO);
        });
        footerRow->Add(secBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));
    }

    auto* primaryBtn = new MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8(aSpec.primary_label.empty() ? "确定" : aSpec.primary_label),
        MacIconId::None, aSpec.primary_variant);
    primaryBtn->SetUseParentBg(true);
    primaryBtn->SetMinHeightDip(30);
    primaryBtn->ApplyTheme(isDark);
    primaryBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        chosen = SequoiaDialogAction::Primary;
        dlg.EndModal(wxID_OK);
    });
    footerRow->Add(primaryBtn, 0, wxALIGN_CENTER_VERTICAL);

    root->Add(footerRow, 0, wxEXPAND | wxALL, dlg.FromDIP(12));

    dlg.SetEscapeId(wxID_CANCEL);
    dlg.Bind(wxEVT_CHAR_HOOK, [&](wxKeyEvent& aEvt) {
        if (aEvt.GetKeyCode() == WXK_ESCAPE)
        {
            chosen = SequoiaDialogAction::Cancel;
            dlg.EndModal(wxID_CANCEL);
            return;
        }
        aEvt.Skip();
    });

    SyncWindowSubtreeExplorerTheme(&dlg, isDark);
    dlg.SetSizerAndFit(root);
    dlg.SetMinSize(dlg.FromDIP(wxSize(460, 160)));
    dlg.Fit();
    if (aParent)
    {
        dlg.CentreOnParent();
    }
    else
    {
        dlg.CentreOnScreen();
    }

    if (aSpec.default_to_cancel)
    {
        cancelBtn->SetFocus();
    }
    else
    {
        primaryBtn->SetFocus();
    }

    dlg.ShowModal();
    out.action           = chosen;
    out.checkbox_checked = (optCheck && optCheck->GetValue());
    return out;
}

}  // namespace lixteen::wb
