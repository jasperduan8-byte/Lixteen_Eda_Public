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

#ifndef PANEL_SETUP_TUNING_PROFILES_H
#define PANEL_SETUP_TUNING_PROFILES_H

#include <memory>
#include <vector>

#include <board.h>
#include <dialog_shim.h>
#include <dialogs/panel_setup_tuning_profiles_base.h>
#include <project/tuning_profiles.h>

class PANEL_SETUP_TUNING_PROFILE_INFO;
class wxButton;
class wxCheckBox;
class wxChoice;
class wxGrid;
class wxListBox;
class wxPanel;
class wxStaticText;
class wxTextCtrl;

class PANEL_SETUP_TUNING_PROFILES final : public PANEL_SETUP_TUNING_PROFILES_BASE
{
public:
    friend class PANEL_SETUP_TUNING_PROFILE_INFO;

    PANEL_SETUP_TUNING_PROFILES( wxWindow* aParentWindow, PCB_EDIT_FRAME* aFrame, BOARD* aBoard,
                                 std::shared_ptr<TUNING_PROFILES> aTimeDomainParameters );
    ~PANEL_SETUP_TUNING_PROFILES() override;

    void SyncCopperLayers( int aNumCopperLayers );
    bool TransferDataToWindow() override;
    bool TransferDataFromWindow() override;
    std::vector<wxString> GetDelayProfileNames() const;
    void ImportSettingsFrom( const std::shared_ptr<TUNING_PROFILES>& aOtherParameters );
    void OnAddTuningProfileClick( wxCommandEvent& event ) override;
    void OnRemoveTuningProfileClick( wxCommandEvent& event ) override;
    bool Validate() override;
    void UpdateProfileName( PANEL_SETUP_TUNING_PROFILE_INFO* panel, wxString newName ) const;
    void ApplyThemeColors( bool aDark );
    void CreateGroupFromNetclass() { createGroupFromNetclass(); }

private:
    struct XSignalMember
    {
        wxString name;
        wxString srcRef;
        wxString srcPad;
        wxString dstRef;
        wxString dstPad;
        std::vector<wxString> seriesPassives;
        std::vector<wxString> netChain;
        // Live computed metrics
        double   copperLenMm  = 0.0;
        double   viaZLenMm    = 0.0;
        double   passiveLenMm = 0.0;
        double   totalDelayPs = 0.0;
        int      viaCount     = 0;
        bool     fullyRouted  = false;
    };

    struct XSignalMatchGroup
    {
        wxString                   groupName;
        double                     toleranceMm   = 0.50;
        bool                       bridgePassive = true;
        bool                       includeViaZ   = true;
        bool                       enableDrc     = true;
        int                        maxVias       = 0;  // 0 = unlimited
        int                        refMemberIdx  = -1; // -1 = longest routed signal
        std::vector<XSignalMember> members;
    };

    class XSignalDiagramPanel;

    void buildXSignalManagerUi();
    void switchViewMode( bool aShowXSignalMgr );
    void populateWizardChoices();
    void createGroupFromPinToPinWizard();
    void createGroupFromNetclass();
    void recomputeGroupMetrics( XSignalMatchGroup& aGroup );
    void refreshGroupsListUi();
    void refreshActiveGroupGrid();
    void highlightSelectedXSignalOnBoard();
    void autoSyncStackupDelayProfile();
    void loadXSignalGroupsFromDisk();
    void saveXSignalGroupsToDisk() const;
    void syncXSignalsToCustomDru() const;
    wxString resolveXSignalsJsonPath() const;

    std::shared_ptr<TUNING_PROFILES> m_tuningProfileParameters;
    DIALOG_SHIM*                     m_dlg;
    PCB_EDIT_FRAME*                  m_frame;
    BOARD*                           m_board;
    std::unique_ptr<UNITS_PROVIDER>  m_unitsProvider;

    std::map<PCB_LAYER_ID, int>      m_copperLayerIdsToIndex;
    std::map<int, PCB_LAYER_ID>      m_copperIndexToLayerId;
    std::vector<wxString>            m_layerNames;
    std::map<wxString, PCB_LAYER_ID> m_layerNamesToIDs;
    std::map<wxString, PCB_LAYER_ID> m_prevLayerNamesToIDs;

    // AD xSignal + Allegro Match Group UI
    wxPanel*                         m_modeBar             = nullptr;
    wxButton*                        m_btnModeXSignal      = nullptr;
    wxButton*                        m_btnModeRawProfiles  = nullptr;
    wxButton*                        m_btnAutoSyncStackup  = nullptr;
    wxPanel*                         m_xsignalContainer    = nullptr;
    wxChoice*                        m_srcIcChoice         = nullptr;
    wxChoice*                        m_dstIcChoice         = nullptr;
    wxTextCtrl*                      m_groupNameCtrl       = nullptr;
    wxChoice*                        m_ncGroupChoice       = nullptr;
    wxCheckBox*                      m_cbBridgePassives    = nullptr;
    wxCheckBox*                      m_cbIncludeViaZ       = nullptr;
    wxCheckBox*                      m_cbEnableDrc         = nullptr;
    wxTextCtrl*                      m_tolMmCtrl           = nullptr;
    wxTextCtrl*                      m_maxViasCtrl         = nullptr;
    XSignalDiagramPanel*             m_xsignalDiagram      = nullptr;
    wxListBox*                       m_groupsListBox       = nullptr;
    wxGrid*                          m_membersGrid         = nullptr;
    wxStaticText*                    m_groupSummaryLbl     = nullptr;
    std::vector<wxString>            m_icRefOrder;
    std::vector<XSignalMatchGroup>   m_matchGroups;
    bool                             m_showingXSignalView  = true;
};


#endif //PANEL_SETUP_TUNING_PROFILES_H
