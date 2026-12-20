/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2013 CERN (www.cern.ch)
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

#ifndef KICAD_H
#define KICAD_H

#include <array>
#include <kiway_player.h>

class ACTION_MENU;
class ACTION_TOOLBAR;
class BITMAP_BUTTON;
class EDA_BASE_FRAME;
class KICAD_SETTINGS;
class PANEL_KICAD_LAUNCHER;
class PLUGIN_CONTENT_MANAGER;
class PROJECT_TREE;
class PROJECT_TREE_PANE;
class LOCAL_HISTORY_PANE;
class UPDATE_MANAGER;
class LIXTEEN_WORKBENCH_HOST;
class LIXTEEN_CONTEXT_TOOLBAR;
class LIXTEEN_MESSAGES_PANE;
class LIXTEEN_WELCOME_PANEL;
class LIXTEEN_AGENT_PANE;

namespace lixteen::wb
{
class LIXTEEN_WORKSPACE_STAGE;
class LIXTEEN_LEFT_DOCK_HOST;
class LIXTEEN_GLOBAL_NET_SEARCH_PANE;
class LIXTEEN_CHECK_INSPECTOR_PANE;
}

/**
 * The main KiCad project manager frame.  It is not a KIWAY_PLAYER.
 */
class KICAD_MANAGER_FRAME : public EDA_BASE_FRAME
{
public:
    KICAD_MANAGER_FRAME( wxWindow* parent, const wxString& title,
                         const wxPoint& pos, const wxSize& size );

    ~KICAD_MANAGER_FRAME();

    void OnIdle( wxIdleEvent& event );

    bool canCloseWindow( wxCloseEvent& aCloseEvent ) override;
    void doCloseWindow() override;
    void OnSize( wxSizeEvent& event ) override;

    void UnarchiveFiles();
    void RestoreLocalHistory();
    void RestoreCommitFromHistory( const wxString& aHash );
    void ToggleLocalHistory();
    bool HistoryPanelShown();

    void ToggleMessagesPane();
    bool MessagesPaneShown() const;
    void OnToggleMessagesPane( wxCommandEvent& aEvent );
    void OnUpdateMessagesPaneMenu( wxUpdateUIEvent& aEvent );
    bool ProjectTreePaneShown() const;
    void ToggleProjectTreePane();
    void OnToggleProjectTreePane( wxCommandEvent& aEvent );
    void OnUpdateProjectTreePaneMenu( wxUpdateUIEvent& aEvent );
    void ToggleAgentPane();
    void SetAgentPaneShown( bool aShow );
    bool AgentPaneShown() const;
    void OnToggleAgentPane( wxCommandEvent& aEvent );
    void OnUpdateAgentPaneMenu( wxUpdateUIEvent& aEvent );
    void ToggleGlobalNetPane();
    void SetGlobalNetPaneShown( bool aShow );
    bool GlobalNetPaneShown() const;
    void SetGlobalNetPaneDockLeft( bool aDockLeft );
    bool GlobalNetPaneDockedLeft() const;
    void OnToggleGlobalNetPane( wxCommandEvent& aEvent );
    void OnUpdateGlobalNetPaneMenu( wxUpdateUIEvent& aEvent );
    void ToggleCheckInspectorPane();
    void SetCheckInspectorPaneShown( bool aShow );
    bool CheckInspectorPaneShown() const;
    void OnToggleCheckInspectorPane( wxCommandEvent& aEvent );
    void OnUpdateCheckInspectorPaneMenu( wxUpdateUIEvent& aEvent );
    lixteen::wb::LIXTEEN_LEFT_DOCK_HOST* GetLeftDockHost() const { return m_lixteenLeftDockHost; }
    void SyncLeftDockCaption();
    void OnSelectPaneDockPosition( wxCommandEvent& aEvent );
    void OnUpdatePaneDockPositionMenu( wxUpdateUIEvent& aEvent );
    void OnToggleMcpServer( wxCommandEvent& aEvent );
    void OnUpdateMcpServerMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenSetThemeDark( wxCommandEvent& aEvent );
    void OnLixteenSetThemeLight( wxCommandEvent& aEvent );
    void OnLixteenSetThemeEyeCare( wxCommandEvent& aEvent );
    void OnUpdateLixteenThemeMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenSetUiFontScale( wxCommandEvent& aEvent );
    void OnUpdateLixteenUiFontScaleMenu( wxUpdateUIEvent& aEvent );
    void OnUpdateLixteenSplitMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenSelectFont( wxCommandEvent& aEvent );
    void OnUpdateLixteenFontMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenToggleFpBadge( wxCommandEvent& aEvent );
    void OnUpdateLixteenFpBadgeMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenToggleCompactToolbars( wxCommandEvent& aEvent );
    void OnUpdateLixteenCompactToolbarsMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenToggleRightDragPan( wxCommandEvent& aEvent );
    void OnUpdateLixteenRightDragPanMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenSelectHotkeyAd( wxCommandEvent& aEvent );
    void OnUpdateLixteenHotkeyMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenToggleCrossProbe( wxCommandEvent& aEvent );
    void OnUpdateLixteenCrossProbeMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenToggleQuickPartsBar( wxCommandEvent& aEvent );
    void OnUpdateLixteenQuickPartsBarMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenExportFabPackage( wxCommandEvent& aEvent );
    void OnLixteenSaveActive( wxCommandEvent& aEvent );
    void OnLixteenUndoAgentBatch( wxCommandEvent& aEvent );
    void OnLixteenSwitchWelcome( wxCommandEvent& aEvent );
    void OnLixteenSwitchSch( wxCommandEvent& aEvent );
    void OnLixteenSwitchPcb( wxCommandEvent& aEvent );
    void OnLixteenSyncEco( wxCommandEvent& aEvent );
    void OnLixteenRunErcDrc( wxCommandEvent& aEvent );
    void OnLixteenOpen3DViewer( wxCommandEvent& aEvent );
    void OnLixteenOpenBoardSetup( wxCommandEvent& aEvent );
    void OnLixteenAnnotateSch( wxCommandEvent& aEvent );
    void OnLixteenHelpShortcuts( wxCommandEvent& aEvent );
    void OnLixteenHelpGuide( wxCommandEvent& aEvent );
    void OnLixteenHelpAbout( wxCommandEvent& aEvent );
    void OnLixteenCheckUpdates( wxCommandEvent& aEvent );
    void OnLixteenCommandPalette( wxCommandEvent& aEvent );
    void OnLixteenTogglePropertiesPane( wxCommandEvent& aEvent );
    void OnUpdateLixteenPropertiesPaneMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenToggleSelectionFilter( wxCommandEvent& aEvent );
    void OnUpdateLixteenSelectionFilterMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenSwitchNextProject( wxCommandEvent& aEvent );
    void OnUpdateLixteenSwitchNextProjectMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenCloseAllProjects( wxCommandEvent& aEvent );
    void OnUpdateLixteenCloseAllProjectsMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenToggleLayersPane( wxCommandEvent& aEvent );
    void OnUpdateLixteenLayersPaneMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenTogglePcbBottomLayers( wxCommandEvent& aEvent );
    void OnUpdateLixteenPcbBottomLayersMenu( wxUpdateUIEvent& aEvent );
    void OnLixteenMenuCommand( wxCommandEvent& aEvent );
    void OnLixteenDynamicCommand( wxCommandEvent& aEvent );
    void OnUpdateLixteenDynamicCommand( wxUpdateUIEvent& aEvent );
    void SyncMenuBarForDocumentKind( int aDocKind );
    int  ActiveMenuDocKind() const { return m_activeMenuDocKind; }
    LIXTEEN_WORKBENCH_HOST* GetLixteenWorkbenchHost() const { return m_lixteenHost.get(); }
    PROJECT_TREE_PANE*      GetProjectTreePane() const { return m_projectTreePane; }

    void OnOpenFileInTextEditor( wxCommandEvent& event );
    void OnEditAdvancedCfg( wxCommandEvent& event );

    void OnFileHistory( wxCommandEvent& event );
    void OnClearFileHistory( wxCommandEvent& aEvent );
    void OnExit( wxCommandEvent& event );

    /** Create the status line (like a wxStatusBar). This is actually a KISTATUSBAR status bar.
     * the specified number of fields is the extra number of fields, not the full field count.
     * @return a KISTATUSBAR (derived from wxStatusBar)
     */
    wxStatusBar* OnCreateStatusBar( int number, long style, wxWindowID id,
                                    const wxString& name ) override;

    /**
     * Hides the tabs for Editor notebook if there is only 1 page
     */
    void HideTabsIfNeeded();

    wxString GetCurrentFileName() const override;

    /**
     * @brief Creates a project and imports a non-KiCad Schematic and PCB
     * @param aWindowTitle to display to the user when opening the files
     * @param aFilesWildcard that includes both PCB and Schematic files (from
     * wildcards_and_files_ext.h)
     * @param aSchFileExtensions e.g. { "sch" } or { "csa" }. Specify { "INPUT" } to copy input file.
     * @param aPcbFileExtensions e.g. { "brd" } or { "cpa" }. Specify { "INPUT" } to copy input file.
     * @param aSchFileType Type of Schematic File to import (from SCH_IO_MGR::SCH_FILE_T)
     * @param aPcbFileType Type of PCB File to import (from IO_MGR::PCB_FILE_T)
    */
    void ImportNonKiCadProject( const wxString& aWindowTitle, const wxString& aFilesWildcard,
                                const std::vector<std::string>& aSchFileExtensions,
                                const std::vector<std::string>& aPcbFileExtensions,
                                int aSchFileType, int aPcbFileType );

    /**
     * Open dialog to import Altium project files.
     */
    void OnImportAltiumProjectFiles( wxCommandEvent& event );

    /**
     *  Open dialog to import CADSTAR Schematic and PCB Archive files.
     */
    void OnImportCadstarArchiveFiles( wxCommandEvent& event );

    /**
     *  Open dialog to import Eagle schematic and board files.
     */
    void OnImportEagleFiles( wxCommandEvent& event );

    /**
     *  Open dialog to import EasyEDA Std schematic and board files.
     */
    void OnImportEasyEdaFiles( wxCommandEvent& event );

    /**
     *  Open dialog to import EasyEDA Pro schematic and board files.
     */
    void OnImportEasyEdaProFiles( wxCommandEvent& event );

    /**
     *  Open dialog to import PADS Logic schematic and PCB files.
     */
    void OnImportPadsProjectFiles( wxCommandEvent& event );

    /**
     *  Open dialog to import gEDA/gaf schematic and PCB files.
     */
    void OnImportGedaFiles( wxCommandEvent& event );

    void OnSmartImportFile( wxCommandEvent& event );
    void OnSmartImportDirectory( wxCommandEvent& event );
    void OnImportOrcadFiles( wxCommandEvent& event );
    void OnImportAllegroFiles( wxCommandEvent& event );
    void OnRunAiCheck( wxCommandEvent& event );
    void OnOpenAiSettings( wxCommandEvent& event );
    void OnExportDiagnosticsReport( wxCommandEvent& event );

    void SuppressOpenSavedWindows()
    {
        m_openSavedWindows          = false;
        m_lixteenAutoOpenNewProject = false;
    }
    void FinalizeInitialWorkbenchLayout();

    /**
     * Prints the current working directory name and the project name on the text panel.
     */
    void PrintPrjInfo();

    void RefreshProjectTree();

    /**
     * Creates a new project by setting up and initial project, schematic, and board files.
     *
     * The project file is copied from the kicad.pro template file if possible.  Otherwise,
     * a minimal project file is created from an empty project.  A minimal schematic and
     * board file are created to prevent the schematic and board editors from complaining.
     * If any of these files already exist, they are not overwritten.
     *
     * @param aProjectFileName is the absolute path of the project file name.
     * @param aCreateStubFiles specifies if an empty PCB and schematic should be created
     */
    void CreateNewProject( const wxFileName& aProjectFileName, bool aCreateStubFiles = true );

    /**
     * Closes the project, and saves it if aSave is true;
     */
    bool CloseProject( bool aSave );

    /**
     * Loads a new project
     * @param aProjectFileName is the path to the project to load
     * @return true if the project was successfully loaded
     */
    bool LoadProject( const wxFileName& aProjectFileName );

    void OpenJobsFile( const wxFileName& aFileName, bool aCreate = false,
                       bool aResaveProjectPreferences = true );


    void LoadSettings( APP_SETTINGS_BASE* aCfg ) override;

    void SaveSettings( APP_SETTINGS_BASE* aCfg ) override;

    void ShowChangedLanguage() override;
    void CommonSettingsChanged( int aFlags ) override;
    void ProjectChanged() override;

    void PreloadAllLibraries();

    /**
     * Called by sending a event with id = ID_INIT_WATCHED_PATHS
     * rebuild the list of watched paths
     */
    void OnChangeWatchedPaths( wxCommandEvent& aEvent );

    const wxString GetProjectFileName() const;

    bool IsProjectActive();
    // read only accessors
    const wxString SchFileName();
    const wxString SchLegacyFileName();
    const wxString PcbFileName();
    const wxString PcbLegacyFileName();

    void ReCreateTreePrj();

    /**
     * @param aIsExplicitUserSave is true to indicate the user ran a Save Project action explicitly
     *        Note that this parameter should currently *always* be false, because there is no
     *        explicit Save Project action in the project manager.  This means that anytime the
     *        project manager saves project local settings, it is an implicit save (and should not
     *        actually save the file if it was migrated)
     */
    void SaveOpenJobSetsToLocalSettings( bool aIsExplicitUserSave = false );

    wxWindow* GetToolCanvas() const override;

    std::shared_ptr<PLUGIN_CONTENT_MANAGER> GetPcm() { return m_pcm; };

    void SetPcmButton( BITMAP_BUTTON* aButton );

    void CreatePCM();   // creates the PLUGIN_CONTENT_MANAGER

    // Used only on Windows: stores the info message about file watcher
    wxString m_FileWatcherInfo;

    DECLARE_EVENT_TABLE()

protected:
    virtual void setupUIConditions() override;

    void doReCreateMenuBar() override;

    void onToolbarSizeChanged();

    void onNotebookPageCloseRequest( wxAuiNotebookEvent& evt );

    void onNotebookPageCountChanged( wxAuiNotebookEvent& evt );

    void onNotebookPageChanged( wxAuiNotebookEvent& evt );

    void onWorkbenchKeyEvent( wxKeyEvent& evt );

private:
    void setupTools();
    void setupActions();

    void DoWithAcceptedFiles() override;

    APP_SETTINGS_BASE* config() const override;

    KICAD_SETTINGS* kicadSettings() const;

    const SEARCH_STACK& sys_search() override;

    wxString help_name() override;

    void updatePcmButtonBadge();
    void clearCachedDocMenus();

private:
    bool                  m_openSavedWindows;
    bool                  m_lixteenAutoOpenNewProject = false;
    bool                  m_restoredFromHistory;  ///< Set after restore to mark editors dirty
    int                   m_leftWinWidth;
    bool                  m_active_project;
    bool                  m_showHistoryPanel;
    int                   m_activeMenuDocKind = 0;
    std::array<std::array<ACTION_MENU*, 7>, 3> m_cachedDocMenus{};

    PROJECT_TREE_PANE*    m_projectTreePane;
    LOCAL_HISTORY_PANE*   m_historyPane;
    wxAuiNotebook*        m_notebook;
    PANEL_KICAD_LAUNCHER* m_launcher;
    int                   m_lastToolbarIconSize;

    std::shared_ptr<PLUGIN_CONTENT_MANAGER> m_pcm;
    BITMAP_BUTTON*                          m_pcmButton;
    int                                     m_pcmUpdateCount;
    std::unique_ptr<UPDATE_MANAGER>         m_updateManager;

    std::unique_ptr<LIXTEEN_WORKBENCH_HOST> m_lixteenHost;
    wxStatusBar*                            m_detachedStatusBar = nullptr;
    LIXTEEN_CONTEXT_TOOLBAR*                m_lixteenToolbar = nullptr;
    LIXTEEN_MESSAGES_PANE*                  m_lixteenMessagesPane = nullptr;
    LIXTEEN_AGENT_PANE*                     m_lixteenAgentPane = nullptr;
    lixteen::wb::LIXTEEN_LEFT_DOCK_HOST*         m_lixteenLeftDockHost = nullptr;
    lixteen::wb::LIXTEEN_GLOBAL_NET_SEARCH_PANE* m_lixteenGlobalNetPane = nullptr;
    lixteen::wb::LIXTEEN_CHECK_INSPECTOR_PANE*   m_lixteenCheckInspectorPane = nullptr;
    lixteen::wb::LIXTEEN_WORKSPACE_STAGE*   m_workspaceStage = nullptr;
};


// The C++ project manager includes a single PROJECT in its link image.
class PROJECT;
extern PROJECT& Prj();

#endif
