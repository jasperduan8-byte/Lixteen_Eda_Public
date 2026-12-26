/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */


#pragma once

#include <widgets/paged_dialog.h>
#include "panel_setup_formatting.h"

#include <vector>
#include <unordered_map>

class PCB_EDIT_FRAME;
class PANEL_SETUP_CONSTRAINTS;
class PANEL_SETUP_CLASS_CLEARANCE;
class PANEL_SETUP_LAYERS;
class PANEL_SETUP_DEFAULTS;
class PANEL_SETUP_NETCLASSES;
class PANEL_SETUP_RULES;
class PANEL_SETUP_TRACKS_AND_VIAS;
class PANEL_SETUP_TEARDROPS;
class PANEL_SETUP_MASK_AND_PASTE;
class PANEL_SETUP_ZONE_HATCH_OFFSETS;
class PANEL_SETUP_BOARD_STACKUP;
class PANEL_SETUP_BOARD_FINISH;
class PANEL_SETUP_SEVERITIES;
class PANEL_TEXT_VARIABLES;
class PANEL_SETUP_TUNING_PROFILES;

class wxButton;
class wxChoice;
class wxPanel;
class wxStaticText;
class wxTextCtrl;


struct DRC_SETUP_TRANSACTION;

class DIALOG_BOARD_SETUP : public PAGED_DIALOG
{
public:
    struct RULE_PAGE_META
    {
        size_t                treebookIndex = 0;
        size_t                categoryIndex = 0;
        wxString              key;
        wxString              categoryTitle;
        wxString              title;
        wxString              subtitle;
        wxString              keywords;
        std::vector<wxString> aliases;
    };

    DIALOG_BOARD_SETUP( PCB_EDIT_FRAME* aFrame, wxWindow* aWindow = nullptr );
    ~DIALOG_BOARD_SETUP();

    void SetInitialPage( const wxString& aPage, const wxString& aParentPage = wxEmptyString ) override;
    bool TransferDataToWindow() override;
    bool TransferDataFromWindow() override;

    // Public APIs for interactive actions and automated desktop verification
    size_t   GetRuleCategoryCount() const;
    size_t   GetRuleLeafPageCount() const;
    bool     SelectRulePageByKey( const wxString& aKey );
    wxString GetActiveRulePageKey() const;
    bool     ApplyBuiltInDfmPreset( int aPresetIdx );
    bool     SaveRulePresetToJson( const wxString& aPath, const wxString& aPresetName );
    bool     LoadRulePresetFromJson( const wxString& aPath );
    void     FilterSidebar( const wxString& aQuery );
    size_t   GetVisibleSidebarItemCount() const;
    bool     HasVisibleLegacyTreeCtrl() const;

    const std::vector<RULE_PAGE_META>& GetRulePageMetas() const { return m_pageMetas; }
    size_t   GetActiveTreebookPage() const { return m_currentPage; }
    void     NotifySidebarItemClicked( size_t aTreebookIdx );
    wxString GetSummaryBadgeText() const;
    int      GetDfmPresetSelection() const;
    bool     CheckVisibleButtonsNoClipping( wxString* aClippedInfo = nullptr ) const;

protected:
    // event handlers
    void onPageChanged( wxBookCtrlEvent& aEvent ) override;
    void onPageChanging( wxBookCtrlEvent& aEvent ) override;
    void onAuxiliaryAction( wxCommandEvent& aEvent ) override;

    void onBuiltInPresetClicked( wxCommandEvent& aEvent );
    void onUnitToggleClicked( wxCommandEvent& aEvent );
    void onUnitsChanged( wxCommandEvent& aEvent );
    void onPresetMenuClicked( wxCommandEvent& aEvent );
    void onSavePresetClicked( wxCommandEvent& aEvent );
    void onLoadPresetClicked( wxCommandEvent& aEvent );
    void onSidebarSearchChanged( wxCommandEvent& aEvent );
    void syncLiveStackupSnapshot();
    void updatePresetSummaryText();
    int  detectMatchingBuiltInPresetIndex() const;
    void syncDfmPresetSelectionFromSettings();

    void buildMacRulesShell();
    void registerPageMeta( size_t aTreebookIdx, size_t aCategoryIdx, const wxString& aKey,
                           const wxString& aCategoryTitle, const wxString& aTitle,
                           const wxString& aSubtitle, const wxString& aKeywords,
                           std::vector<wxString> aAliases );
    int  resolvePageAliasIndex( const wxString& aPageOrAlias ) const;
    bool isGroupHeaderPage( size_t aTreebookIdx ) const;
    void syncHeaderAndSidebar( size_t aTreebookIdx );
    void refreshSummaryBadges();
    void applyShellTheme();
    void applyThemeToResolvedPage( wxWindow* aPage );

    PCB_EDIT_FRAME*                     m_frame;
    std::unique_ptr<DRC_SETUP_TRANSACTION> m_ruleDraft;
    PANEL_SETUP_LAYERS*                 m_layers;
    PANEL_SETUP_BOARD_FINISH*           m_boardFinish;
    PANEL_SETUP_BOARD_STACKUP*          m_physicalStackup;
    PANEL_SETUP_ZONE_HATCH_OFFSETS*     m_zoneHatchOffsets;
    PANEL_SETUP_TUNING_PROFILES*        m_tuningProfiles;
    PANEL_SETUP_NETCLASSES*             m_netClasses;
    PANEL_SETUP_CONSTRAINTS*            m_constraints;
    PANEL_SETUP_CLASS_CLEARANCE*        m_classClearance;
    PANEL_SETUP_TRACKS_AND_VIAS*        m_tracksAndVias;
    PANEL_SETUP_TEARDROPS*              m_teardrops;
    PANEL_SETUP_RULES*                  m_customRules;
    PANEL_SETUP_SEVERITIES*             m_severities;

private:
    class SIDEBAR_CANVAS;

    size_t m_currentPage;              // the current page index
    size_t m_layersPage;
    size_t m_physicalStackupPage;
    size_t m_boardFinishPage;
    size_t m_defaultsPage;
    size_t m_formattingPage;
    size_t m_maskAndPastePage;
    size_t m_zoneHatchOffsetsPage;
    size_t m_constraintsPage;
    size_t m_classClearancePage;
    size_t m_tracksAndViasPage;
    size_t m_teardropsPage;
    size_t m_tuningPatternsPage;
    size_t m_netclassesPage;
    size_t m_componentClassesPage;
    size_t m_customRulesPage;
    size_t m_severitiesPage;
    size_t m_embeddedFilesPage;
    size_t m_tuningProfilesPage;

    std::vector<RULE_PAGE_META> m_pageMetas;
    std::vector<size_t>         m_groupHeaderPages;
    wxString                    m_requestedInitialPage;

    wxPanel*                    m_headerPanel;
    wxStaticText*               m_headerCatText;
    wxStaticText*               m_headerTitleText;
    wxStaticText*               m_headerDescText;
    wxPanel*                    m_summaryBadgePanel;
    wxStaticText*               m_summaryBadgeText;
    wxPanel*                    m_presetStripPanel;
    wxChoice*                   m_dfmPresetChoice;
    wxButton*                   m_applyPresetBtn;
    wxStaticText*               m_presetSummaryText;
    wxButton*                   m_unitToggleBtn;
    wxButton*                   m_presetMenuBtn;
    wxButton*                   m_savePresetBtn;
    wxButton*                   m_loadPresetBtn;

    wxPanel*                    m_sidebarPane;
    wxTextCtrl*                 m_sidebarSearch;
    SIDEBAR_CANVAS*             m_sidebarCanvas;
    wxPanel*                    m_sidebarDivider;
    std::unordered_map<wxWindow*, int> m_themedPageModes;
};
