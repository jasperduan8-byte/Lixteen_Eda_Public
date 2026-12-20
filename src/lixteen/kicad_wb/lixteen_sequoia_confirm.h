#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"

#include <lixteen_theme_bridge.h>
#include <lixteen_ui_fonts.h>

#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/listbox.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <sstream>
#include <string>
#include <vector>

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
        LixteenSetWindowFontRole(glyph, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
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
    LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
    textCol->Add(titleLbl, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(8));

    // Split multi-line messages into paragraphs with clean vertical breathing room (6 DIP gap)
    {
        std::istringstream iss(aSpec.message);
        std::string        line;
        bool               firstLine = true;
        while (std::getline(iss, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty())
            {
                textCol->AddSpacer(dlg.FromDIP(4));
                continue;
            }
            auto* msgLbl = new wxStaticText(bodyCard, wxID_ANY, wxString::FromUTF8(line));
            msgLbl->SetBackgroundColour(cardBg);
            msgLbl->SetForegroundColour(pal.textSecondary);
            LixteenSetWindowFontRole(msgLbl, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
            msgLbl->Wrap(dlg.FromDIP(416));
            textCol->Add(msgLbl, 0, wxEXPAND | (firstLine ? 0 : wxTOP), firstLine ? 0 : dlg.FromDIP(5));
            firstLine = false;
        }
    }

    wxCheckBox* optCheck = nullptr;
    if (!aSpec.checkbox_label.empty())
    {
        optCheck = new wxCheckBox(bodyCard, wxID_ANY, wxString::FromUTF8(aSpec.checkbox_label));
        optCheck->SetValue(aSpec.checkbox_initial);
        optCheck->SetBackgroundColour(cardBg);
        optCheck->SetForegroundColour(pal.textPrimary);
        LixteenSetWindowFontRole(optCheck, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        textCol->Add(optCheck, 0, wxEXPAND | wxTOP, dlg.FromDIP(12));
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

/// Silent Sequoia single-button informational/warning notice (replaces native wxMessageBox).
inline void ShowSequoiaNotice(wxWindow*          aParent,
                              const std::string& aTitle,
                              const std::string& aMessage,
                              SequoiaDialogIcon  aIcon = SequoiaDialogIcon::Info)
{
    SequoiaActionDialogSpec spec;
    spec.title             = aTitle;
    spec.message           = aMessage;
    spec.icon              = aIcon;
    spec.primary_label     = "知道了";
    spec.cancel_label      = "";
    spec.default_to_cancel = false;

    const LIXTEEN_THEME_MODE mode    = LixteenGetActiveThemeMode();
    const MacThemePalette    pal     = GetMacPalette(mode);
    const bool               isDark  = pal.dark;
    const wxColour           outerBg = pal.chromeBg;
    const wxColour           cardBg  = isDark ? pal.subBarBg : pal.surfaceBg;

    wxDialog dlg(aParent, wxID_ANY, wxString::FromUTF8(aTitle),
                 wxDefaultPosition, wxDefaultSize,
                 wxCAPTION | wxCLOSE_BOX | wxSTAY_ON_TOP);
    dlg.SetName(wxS("LixteenSkipTheme"));
    ApplyMacWindowTitlebarTheme(&dlg, isDark);
    dlg.SetBackgroundColour(outerBg);
    dlg.SetForegroundColour(pal.textPrimary);

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* bodyCard = new MacCardPanel(&dlg, 12);
    bodyCard->SetCardColours(cardBg, pal.hairline);
    auto* bodyOuter = new wxBoxSizer(wxVERTICAL);
    auto* topRow    = new wxBoxSizer(wxHORIZONTAL);

    auto* iconBadge = new MacCardPanel(bodyCard, 18);
    const wxColour badgeBg = (aIcon == SequoiaDialogIcon::Warning) ? pal.accentAmberSoftBg : pal.accentBlueSoftBg;
    const wxColour badgeFg = (aIcon == SequoiaDialogIcon::Warning) ? pal.accentAmberSoftFg : pal.accentBlueSoftFg;
    const wxString badgeGlyph = (aIcon == SequoiaDialogIcon::Warning) ? wxS("!") : wxS("i");
    iconBadge->SetCardColours(badgeBg, badgeFg.ChangeLightness(isDark ? 70 : 145));
    iconBadge->SetMinSize(dlg.FromDIP(wxSize(36, 36)));
    iconBadge->SetMaxSize(dlg.FromDIP(wxSize(36, 36)));
    {
        auto* iconSz = new wxBoxSizer(wxVERTICAL);
        auto* glyph  = new wxStaticText(iconBadge, wxID_ANY, badgeGlyph,
                                        wxDefaultPosition, wxDefaultSize, wxALIGN_CENTER_HORIZONTAL);
        glyph->SetBackgroundColour(badgeBg);
        glyph->SetForegroundColour(badgeFg);
        LixteenSetWindowFontRole(glyph, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
        iconSz->AddStretchSpacer(1);
        iconSz->Add(glyph, 0, wxALIGN_CENTER_HORIZONTAL);
        iconSz->AddStretchSpacer(1);
        iconBadge->SetSizer(iconSz);
    }
    topRow->Add(iconBadge, 0, wxALIGN_TOP | wxRIGHT, dlg.FromDIP(12));

    auto* textCol  = new wxBoxSizer(wxVERTICAL);
    auto* titleLbl = new wxStaticText(bodyCard, wxID_ANY, wxString::FromUTF8(aTitle));
    titleLbl->SetBackgroundColour(cardBg);
    titleLbl->SetForegroundColour(pal.textPrimary);
    LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
    textCol->Add(titleLbl, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(7));

    std::istringstream iss(aMessage);
    std::string        line;
    bool               firstLine = true;
    while (std::getline(iss, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) { textCol->AddSpacer(dlg.FromDIP(4)); continue; }
        auto* msgLbl = new wxStaticText(bodyCard, wxID_ANY, wxString::FromUTF8(line));
        msgLbl->SetBackgroundColour(cardBg);
        msgLbl->SetForegroundColour(pal.textSecondary);
        LixteenSetWindowFontRole(msgLbl, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
        msgLbl->Wrap(dlg.FromDIP(400));
        textCol->Add(msgLbl, 0, wxEXPAND | (firstLine ? 0 : wxTOP), firstLine ? 0 : dlg.FromDIP(5));
        firstLine = false;
    }

    topRow->Add(textCol, 1, wxEXPAND);
    bodyOuter->Add(topRow, 1, wxEXPAND | wxALL, dlg.FromDIP(16));
    bodyCard->SetSizer(bodyOuter);
    root->Add(bodyCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    auto* footer = new wxBoxSizer(wxHORIZONTAL);
    footer->AddStretchSpacer(1);
    auto* okBtn = new MacToolbarButton(&dlg, wxID_OK, wxString::FromUTF8("知道了"),
                                       MacIconId::None, MacButtonVariant::PrimaryAccent);
    okBtn->SetUseParentBg(true);
    okBtn->SetMinHeightDip(30);
    okBtn->ApplyTheme(isDark);
    okBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    footer->Add(okBtn, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(footer, 0, wxEXPAND | wxALL, dlg.FromDIP(12));

    dlg.SetEscapeId(wxID_OK);
    SyncWindowSubtreeExplorerTheme(&dlg, isDark);
    dlg.SetSizerAndFit(root);
    dlg.SetMinSize(dlg.FromDIP(wxSize(420, 150)));
    dlg.Fit();
    if (aParent) dlg.CentreOnParent(); else dlg.CentreOnScreen();
    okBtn->SetFocus();
    dlg.ShowModal();
}

/// Sequoia styled single-line text prompt (replaces native wxTextEntryDialog).
inline bool ShowSequoiaTextPrompt(wxWindow*          aParent,
                                  const std::string& aTitle,
                                  const std::string& aPrompt,
                                  const std::string& aDefaultValue,
                                  std::string&       aOutValue,
                                  const std::string& aConfirmLabel = "确定")
{
    const LIXTEEN_THEME_MODE mode    = LixteenGetActiveThemeMode();
    const MacThemePalette    pal     = GetMacPalette(mode);
    const bool               isDark  = pal.dark;
    const wxColour           outerBg = pal.chromeBg;
    const wxColour           cardBg  = isDark ? pal.subBarBg : pal.surfaceBg;

    wxDialog dlg(aParent, wxID_ANY, wxString::FromUTF8(aTitle),
                 wxDefaultPosition, wxDefaultSize,
                 wxCAPTION | wxCLOSE_BOX | wxSTAY_ON_TOP);
    dlg.SetName(wxS("LixteenSkipTheme"));
    ApplyMacWindowTitlebarTheme(&dlg, isDark);
    dlg.SetBackgroundColour(outerBg);
    dlg.SetForegroundColour(pal.textPrimary);

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* card = new MacCardPanel(&dlg, 12);
    card->SetCardColours(cardBg, pal.hairline);
    auto* cardSz = new wxBoxSizer(wxVERTICAL);

    auto* titleLbl = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(aTitle));
    titleLbl->SetBackgroundColour(cardBg);
    titleLbl->SetForegroundColour(pal.textPrimary);
    LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
    cardSz->Add(titleLbl, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(6));

    if (!aPrompt.empty())
    {
        auto* promptLbl = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(aPrompt));
        promptLbl->SetBackgroundColour(cardBg);
        promptLbl->SetForegroundColour(pal.textSecondary);
        LixteenSetWindowFontRole(promptLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        promptLbl->Wrap(dlg.FromDIP(420));
        cardSz->Add(promptLbl, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(10));
    }

    auto* input = new wxTextCtrl(card, wxID_ANY, wxString::FromUTF8(aDefaultValue),
                                 wxDefaultPosition,
                                 wxSize(dlg.FromDIP(400), dlg.FromDIP(LixteenScaleUiDip(30))),
                                 wxTE_PROCESS_ENTER | wxBORDER_THEME);
    LixteenSetWindowFontRole(input, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    input->SetBackgroundColour(pal.inputBg);
    input->SetForegroundColour(pal.textPrimary);
    cardSz->Add(input, 0, wxEXPAND);

    auto* cardOuter = new wxBoxSizer(wxVERTICAL);
    cardOuter->Add(cardSz, 1, wxEXPAND | wxALL, dlg.FromDIP(16));
    card->SetSizer(cardOuter);
    root->Add(card, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    auto* footer = new wxBoxSizer(wxHORIZONTAL);
    footer->AddStretchSpacer(1);
    auto* cancelBtn = new MacToolbarButton(&dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
                                           MacIconId::None, MacButtonVariant::QuickChip);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(30);
    cancelBtn->ApplyTheme(isDark);
    cancelBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    footer->Add(cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

    auto* okBtn = new MacToolbarButton(&dlg, wxID_OK, wxString::FromUTF8(aConfirmLabel),
                                       MacIconId::None, MacButtonVariant::PrimaryAccent);
    okBtn->SetUseParentBg(true);
    okBtn->SetMinHeightDip(30);
    okBtn->ApplyTheme(isDark);
    okBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    footer->Add(okBtn, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(footer, 0, wxEXPAND | wxALL, dlg.FromDIP(12));

    input->Bind(wxEVT_TEXT_ENTER, [&](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    dlg.SetEscapeId(wxID_CANCEL);
    SyncWindowSubtreeExplorerTheme(&dlg, isDark);
    dlg.SetSizerAndFit(root);
    dlg.SetMinSize(dlg.FromDIP(wxSize(450, 170)));
    dlg.Fit();
    if (aParent) dlg.CentreOnParent(); else dlg.CentreOnScreen();
    input->SetFocus();
    input->SelectAll();

    if (dlg.ShowModal() != wxID_OK)
    {
        return false;
    }
    const wxScopedCharBuffer utf8 = input->GetValue().ToUTF8();
    aOutValue = utf8 ? std::string(utf8.data(), utf8.length()) : std::string();
    return true;
}

/// Sequoia styled single-choice selector modal (replaces native wxSingleChoiceDialog).
inline int ShowSequoiaChoicePrompt(wxWindow*                       aParent,
                                   const std::string&              aTitle,
                                   const std::string&              aPrompt,
                                   const std::vector<std::string>& aChoices,
                                   int                             aDefaultIdx = 0)
{
    if (aChoices.empty())
    {
        return -1;
    }
    const LIXTEEN_THEME_MODE mode    = LixteenGetActiveThemeMode();
    const MacThemePalette    pal     = GetMacPalette(mode);
    const bool               isDark  = pal.dark;
    const wxColour           outerBg = pal.chromeBg;
    const wxColour           cardBg  = isDark ? pal.subBarBg : pal.surfaceBg;

    wxDialog dlg(aParent, wxID_ANY, wxString::FromUTF8(aTitle),
                 wxDefaultPosition, wxDefaultSize,
                 wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER | wxSTAY_ON_TOP);
    dlg.SetName(wxS("LixteenSkipTheme"));
    ApplyMacWindowTitlebarTheme(&dlg, isDark);
    dlg.SetBackgroundColour(outerBg);
    dlg.SetForegroundColour(pal.textPrimary);

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* card = new MacCardPanel(&dlg, 12);
    card->SetCardColours(cardBg, pal.hairline);
    auto* cardSz = new wxBoxSizer(wxVERTICAL);

    auto* titleLbl = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(aTitle));
    titleLbl->SetBackgroundColour(cardBg);
    titleLbl->SetForegroundColour(pal.textPrimary);
    LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
    cardSz->Add(titleLbl, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(6));

    if (!aPrompt.empty())
    {
        auto* promptLbl = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(aPrompt));
        promptLbl->SetBackgroundColour(cardBg);
        promptLbl->SetForegroundColour(pal.textSecondary);
        LixteenSetWindowFontRole(promptLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        promptLbl->Wrap(dlg.FromDIP(420));
        cardSz->Add(promptLbl, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(10));
    }

    wxArrayString arr;
    for (const auto& s : aChoices) arr.Add(wxString::FromUTF8(s));
    auto* lb = new wxListBox(card, wxID_ANY, wxDefaultPosition,
                             wxSize(dlg.FromDIP(420), dlg.FromDIP(190)), arr, wxLB_SINGLE | wxBORDER_NONE);
    LixteenSetWindowFontRole(lb, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    lb->SetBackgroundColour(pal.inputBg);
    lb->SetForegroundColour(pal.textPrimary);
    lb->SetSelection(std::clamp(aDefaultIdx, 0, static_cast<int>(aChoices.size()) - 1));
    cardSz->Add(lb, 1, wxEXPAND);

    auto* cardOuter = new wxBoxSizer(wxVERTICAL);
    cardOuter->Add(cardSz, 1, wxEXPAND | wxALL, dlg.FromDIP(16));
    card->SetSizer(cardOuter);
    root->Add(card, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    auto* footer = new wxBoxSizer(wxHORIZONTAL);
    footer->AddStretchSpacer(1);
    auto* cancelBtn = new MacToolbarButton(&dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
                                           MacIconId::None, MacButtonVariant::QuickChip);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(30);
    cancelBtn->ApplyTheme(isDark);
    cancelBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    footer->Add(cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

    auto* okBtn = new MacToolbarButton(&dlg, wxID_OK, wxString::FromUTF8("确定"),
                                       MacIconId::None, MacButtonVariant::PrimaryAccent);
    okBtn->SetUseParentBg(true);
    okBtn->SetMinHeightDip(30);
    okBtn->ApplyTheme(isDark);
    okBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    footer->Add(okBtn, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(footer, 0, wxEXPAND | wxALL, dlg.FromDIP(12));

    lb->Bind(wxEVT_LISTBOX_DCLICK, [&](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    dlg.SetEscapeId(wxID_CANCEL);
    SyncWindowSubtreeExplorerTheme(&dlg, isDark);
    dlg.SetSizerAndFit(root);
    dlg.SetMinSize(dlg.FromDIP(wxSize(460, 290)));
    dlg.Fit();
    if (aParent) dlg.CentreOnParent(); else dlg.CentreOnScreen();
    lb->SetFocus();

    if (dlg.ShowModal() != wxID_OK)
    {
        return -1;
    }
    return lb->GetSelection();
}

}  // namespace lixteen::wb
