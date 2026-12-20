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

#include <memory>
#include <vector>
#include <widgets/paged_dialog.h>

class SCH_EDIT_FRAME;
class PANEL_SETUP_SEVERITIES;
class PANEL_TEMPLATE_FIELDNAMES;
class PANEL_SETUP_FORMATTING;
class PANEL_SETUP_PINMAP;
class PANEL_TEXT_VARIABLES;
class PANEL_SETUP_NETCLASSES;
class PANEL_SETUP_BUSES;
class ERC_ITEM;

class wxButton;
class wxCheckBox;
class wxChoice;
class wxPanel;
class wxStaticText;
class wxTextCtrl;


class DIALOG_SCHEMATIC_SETUP : public PAGED_DIALOG
{
public:
    struct SCH_PAGE_META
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

    DIALOG_SCHEMATIC_SETUP( SCH_EDIT_FRAME* aFrame );
    ~DIALOG_SCHEMATIC_SETUP() = default;

    void SetInitialPage( const wxString& aPage, const wxString& aParentPage = wxEmptyString ) override;
    bool TransferDataToWindow() override;

    // Public APIs for interactive actions and automated desktop verification
    size_t   GetSetupCategoryCount() const;
    size_t   GetSetupLeafPageCount() const;
    bool     SelectSetupPageByKey( const wxString& aKey );
    wxString GetActiveSetupPageKey() const;
    bool     ApplyBuiltInErcPreset( int aPresetIdx );
    void     FilterSidebar( const wxString& aQuery );
    size_t   GetVisibleSidebarItemCount() const;
    bool     HasVisibleLegacyTreeCtrl() const;
    bool     CheckVisibleButtonsNoClipping( wxString* aOutFirstClipped = nullptr ) const;
    PANEL_SETUP_SEVERITIES* GetSeveritiesPanel() const { return m_severitiesPanel; }
    PANEL_SETUP_PINMAP*     GetPinMapPanel() const { return m_pinMapPanel; }

    const std::vector<SCH_PAGE_META>& GetSetupPageMetas() const { return m_pageMetas; }
    size_t GetActiveTreebookPage() const { return m_currentPage; }
    void   NotifySidebarItemClicked( size_t aTreebookIdx );

protected:
    // event handlers
    void onPageChanged( wxBookCtrlEvent& aEvent ) override;
    void onAuxiliaryAction( wxCommandEvent& aEvent ) override;

    void onSidebarSearchChanged( wxCommandEvent& aEvent );

    void buildMacSchematicShell();
    void registerPageMeta( size_t aTreebookIdx, size_t aCategoryIdx, const wxString& aKey,
                           const wxString& aCategoryTitle, const wxString& aTitle,
                           const wxString& aSubtitle, const wxString& aKeywords,
                           std::vector<wxString> aAliases );
    int  resolvePageAliasIndex( const wxString& aPageOrAlias ) const;
    bool isGroupHeaderPage( size_t aTreebookIdx ) const;
    void syncHeaderAndSidebar( size_t aTreebookIdx );
    void refreshSummaryBadge();
    void applyShellTheme();
    void applyThemeToResolvedPage( wxWindow* aPage );

protected:
    class SIDEBAR_CANVAS;

    SCH_EDIT_FRAME*           m_frame;

    std::shared_ptr<ERC_ITEM> m_pinToPinError;

    size_t                    m_currentPage = 0;
    size_t                    m_formattingPage = 0;
    size_t                    m_annotationPage = 0;
    size_t                    m_fieldNameTemplatesPage = 0;
    size_t                    m_bomPresetsPage = 0;
    size_t                    m_pinMapPage = 0;
    size_t                    m_busesPage = 0;
    size_t                    m_textVarsPage = 0;
    size_t                    m_severitiesPage = 0;
    size_t                    m_netclassesPage = 0;
    size_t                    m_embeddedFilesPage = 0;

    std::vector<SCH_PAGE_META> m_pageMetas;
    std::vector<size_t>        m_groupHeaderPages;
    wxString                   m_requestedInitialPage;

    wxPanel*                   m_headerPanel = nullptr;
    wxStaticText*              m_headerCatText = nullptr;
    wxStaticText*              m_headerTitleText = nullptr;
    wxStaticText*              m_headerDescText = nullptr;
    wxPanel*                   m_summaryBadgePanel = nullptr;
    wxStaticText*              m_summaryBadgeText = nullptr;
    wxPanel*                   m_presetStripPanel = nullptr;
    wxChoice*                  m_ercPresetChoice  = nullptr;
    wxButton*                  m_applyErcPresetBtn = nullptr;
    wxStaticText*              m_ercPresetDescText = nullptr;

    wxPanel*                   m_sidebarPane = nullptr;
    wxTextCtrl*                m_sidebarSearch = nullptr;
    SIDEBAR_CANVAS*            m_sidebarCanvas = nullptr;
    wxPanel*                   m_sidebarDivider = nullptr;

    PANEL_SETUP_SEVERITIES*    m_severitiesPanel    = nullptr;
    PANEL_SETUP_PINMAP*        m_pinMapPanel        = nullptr;
    wxCheckBox*                m_cbAutoPowerDrive   = nullptr;
    wxCheckBox*                m_cbPassThruPassives = nullptr;
    wxCheckBox*                m_cbUartIcReversal   = nullptr;
    wxPanel*                   m_ercGuideCanvas     = nullptr;
};
