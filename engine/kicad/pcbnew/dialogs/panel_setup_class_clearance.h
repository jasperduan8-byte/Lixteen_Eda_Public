#pragma once

#include <lixteen/pcb/drc_rule_studio.h>

#include <wx/panel.h>

#include <functional>
#include <vector>

class BOARD;
class PCB_EDIT_FRAME;
class wxButton;
class wxCheckBox;
class wxChoice;
class wxGrid;
class wxGridEvent;
class wxStaticText;

class PANEL_SETUP_CLASS_CLEARANCE : public wxPanel
{
public:
    PANEL_SETUP_CLASS_CLEARANCE( wxWindow* aParentWindow, PCB_EDIT_FRAME* aFrame );
    ~PANEL_SETUP_CLASS_CLEARANCE() override;

    bool TransferDataToWindow() override;
    bool TransferDataFromWindow() override;

    void RefreshClassesFromBoard();
    void ApplyThemeColors( bool aDark );

    // Automation & live sync APIs
    void   SetOnMatrixSyncedCallback( std::function<void()> aCb ) { m_onSyncedCb = std::move( aCb ); }
    size_t GetClassCount() const { return m_cfg.class_names.size(); }
    void   SetMatrixMode( bool aCreepageMode );
    bool   IsCreepageMode() const { return m_creepageMode; }
    bool   AddQuickNetClass( const wxString& aClassName );
    bool   ApplyVoltagePresetByIndex( int aClassIdx, int aPresetIdx );
    bool   SyncMatrixToCustomDru();
    wxString GetStatusSummaryText() const;

private:
    class ClearanceCreepageDiagramPanel;

    void buildUi();
    void rebuildGridFromConfig();
    void refreshTargetClassChoice();
    void updateModeButtonStyles();
    void updateDiagramAndSummary( int aRow = -1, int aCol = -1 );
    void onUnitsChanged( wxCommandEvent& aEvent );
    void onGridCellChanged( wxGridEvent& aEvent );
    void onGridSelectCell( wxGridEvent& aEvent );

    bool     isImperial() const;
    wxString formatLenDisplay( double aMm ) const;
    wxString formatLenCell( double aMm ) const;
    bool     parseUserLengthToMm( const wxString& aText, double& aOutMm ) const;

    PCB_EDIT_FRAME*                          m_frame          = nullptr;
    lixteen::pcb::ClassClearanceMatrixConfig m_cfg;
    bool                                     m_creepageMode   = false;
    bool                                     m_updatingGrid   = false;
    int                                      m_selectedRow    = 0;
    int                                      m_selectedCol    = 0;
    std::function<void()>                    m_onSyncedCb;

    ClearanceCreepageDiagramPanel* m_diagramPanel     = nullptr;
    wxButton*                      m_btnModeClearance = nullptr;
    wxButton*                      m_btnModeCreepage  = nullptr;
    wxCheckBox*                    m_cbCreepOuterOnly = nullptr;
    wxChoice*                      m_targetClassChoice = nullptr;
    wxButton*                      m_btnAddHvClass    = nullptr;
    wxGrid*                        m_matrixGrid       = nullptr;
    wxStaticText*                  m_statusLabel      = nullptr;
    std::vector<wxButton*>         m_presetButtons;
};
