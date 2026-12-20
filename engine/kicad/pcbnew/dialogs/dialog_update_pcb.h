/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

#pragma once

#include <dialog_update_pcb_base.h>
#include <netlist_reader/board_netlist_updater.h>

#include <string>
#include <unordered_set>
#include <vector>

class NETLIST;
class PCB_EDIT_FRAME;
class wxButton;
class wxCheckBox;
class wxPanel;
class wxStaticText;
class wxTextCtrl;

class DIALOG_UPDATE_PCB : public DIALOG_UPDATE_PCB_BASE
{
public:
    enum class EcoValidateState
    {
        Pending = 0,
        Passed,
        Warning,
        Failed
    };

    enum class EcoExecuteState
    {
        NotRun = 0,
        Synced,
        Failed,
        Skipped
    };

    struct EcoEntry
    {
        LIXTEEN_ECO_CHANGE_ITEM item;
        bool                    checked       = true;
        EcoValidateState        validateState = EcoValidateState::Pending;
        EcoExecuteState         executeState  = EcoExecuteState::NotRun;
        wxString                runtimeDetail;
    };

    struct EcoSummaryStats
    {
        int  total          = 0;
        int  checked        = 0;
        int  passed         = 0;
        int  warning        = 0;
        int  failed         = 0;
        int  pending        = 0;
        int  synced         = 0;
        int  syncFailed     = 0;
        bool hasValidated   = false;
        bool hasSynced      = false;
    };

    DIALOG_UPDATE_PCB( PCB_EDIT_FRAME* aParent, NETLIST* aNetlist );
    ~DIALOG_UPDATE_PCB();

    void PerformUpdate( bool aDryRun );

private:
    class EcoSummaryPanel;
    class EcoHeaderBar;
    class EcoListCtrl;

    bool TransferDataToWindow() override;
    void OnOptionChanged( wxCommandEvent& event ) override;
    void OnUpdateClick( wxCommandEvent& event ) override;

    void buildSequoiaLayout();
    void applySequoiaTheme();
    void discoverEcoChanges();
    void runValidation();
    void runSyncExecution();
    void rebuildVisibleRows();
    void refreshSummaryAndFooter();
    void updateDetailStrip();
    EcoSummaryStats computeStats() const;

    void toggleEntryChecked( size_t aEntryIdx );
    void toggleCategoryChecked( LIXTEEN_ECO_CATEGORY aCategory );
    void selectEntry( int aEntryIdx );

    void onValidateClick( wxCommandEvent& aEvent );
    void onSelectAllClick( wxCommandEvent& aEvent );
    void onSelectNoneClick( wxCommandEvent& aEvent );
    void onSkipFailedClick( wxCommandEvent& aEvent );
    void onToggleLogClick( wxCommandEvent& aEvent );
    void onToggleAdvancedClick( wxCommandEvent& aEvent );
    void onSearchTextChanged( wxCommandEvent& aEvent );
    void onUncheckSelectedClick( wxCommandEvent& aEvent );

private:
    PCB_EDIT_FRAME* m_frame;
    NETLIST*        m_netlist;
    bool            m_initialized;
    bool            m_runDragCommand;

    wxPanel*         m_headerPanel        = nullptr;
    EcoSummaryPanel* m_summaryPanel       = nullptr;
    wxPanel*         m_optionsCard        = nullptr;
    wxPanel*         m_advancedPanel      = nullptr;
    wxCheckBox*      m_cbSyncDiffAndImp   = nullptr;
    wxButton*        m_advancedToggleBtn  = nullptr;
    wxPanel*         m_filterBarPanel     = nullptr;
    wxButton*        m_selectAllBtn       = nullptr;
    wxButton*        m_selectNoneBtn      = nullptr;
    wxButton*        m_skipFailedBtn      = nullptr;
    wxButton*        m_toggleLogBtn       = nullptr;
    wxTextCtrl*      m_searchCtrl         = nullptr;
    wxPanel*         m_tableCard          = nullptr;
    EcoHeaderBar*    m_tableHeader        = nullptr;
    EcoListCtrl*     m_ecoList            = nullptr;
    wxPanel*         m_detailPanel        = nullptr;
    wxStaticText*    m_detailLabel        = nullptr;
    wxButton*        m_uncheckSelectedBtn = nullptr;
    wxPanel*         m_footerPanel        = nullptr;
    wxStaticText*    m_footerStatusText   = nullptr;
    wxButton*        m_validateBtn        = nullptr;

    std::vector<EcoEntry>           m_entries;
    std::unordered_set<std::string> m_userExcludedIds;
    bool                            m_hasValidated       = false;
    bool                            m_hasSynced          = false;
    bool                            m_showAdvanced       = false;
    bool                            m_showRawLog         = false;
    int                             m_selectedEntryIndex = -1;
};
