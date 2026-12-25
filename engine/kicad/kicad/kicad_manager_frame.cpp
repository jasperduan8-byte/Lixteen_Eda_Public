/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2017 Jean-Pierre Charras, jp.charras at wanadoo.fr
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

#include <lixteen_perf_scope.h>
#include "kicad_id.h"
#include "pcm.h"
#include "pgm_kicad.h"
#include "project_tree_pane.h"
#include "local_history_pane.h"
#include "widgets/bitmap_button.h"

#include <advanced_config.h>
#include <background_jobs_monitor.h>
#include <bitmaps.h>
#include <build_version.h>
#include <lixteen_theme_bridge.h>
#include <confirm.h>
#include <dialogs/panel_kicad_launcher.h>
#include <dialogs/panel_jobset.h>
#include <dialogs/dialog_edit_cfg.h>
#include <dialog_shim.h>
#include <wx/weakref.h>
#include <libraries/library_manager.h>
#include <local_history.h>
#include <lixteen_load_status_bridge.h>
#include <widgets/wx_progress_reporters.h>
#include <wx/msgdlg.h>
#include <wx/timer.h>
#include <eda_base_frame.h>
#include <executable_names.h>
#include <file_history.h>
#include <local_history.h>
#include <policy_keys.h>
#include <gestfich.h>
#include <kiplatform/app.h>
#include <kiplatform/environment.h>
#include <kiplatform/ui.h>
#include <kiplatform/policy.h>
#include <build_version.h>
#include <kiway.h>
#include <kiway_mail.h>
#include <launch_ext.h>
#include <lockfile.h>
#include <notifications_manager.h>
#include <reporter.h>
#include <project/project_file.h>
#include <project/project_local_settings.h>
#include <sch_file_versions.h>
#include <settings/common_settings.h>
#include <settings/settings_manager.h>
#include <tool/action_manager.h>
#include <tool/action_toolbar.h>
#include <tool/common_control.h>
#include <tool/tool_dispatcher.h>
#include <tool/tool_manager.h>
#include <tools/kicad_manager_actions.h>
#include <tools/kicad_manager_control.h>
#include <toolbars_kicad_manager.h>
#include <wildcards_and_files_ext.h>
#include <widgets/app_progress_dialog.h>
#include <widgets/kistatusbar.h>
#include <widgets/ui_common.h>
#include <wx/display.h>
#include <wx/ffile.h>
#include <wx/filedlg.h>
#include <wx/dnd.h>
#include <wx/process.h>
#include <wx/snglinst.h>
#include <algorithm>
#include <atomic>
#include <update_manager.h>
#include <jobs/jobset.h>
#include <widgets/wx_aui_art_providers.h>

#include <../pcbnew/pcb_io/kicad_sexpr/pcb_io_kicad_sexpr.h>   // for SEXPR_BOARD_FILE_VERSION def


#ifdef __WXMAC__
#include <MacTypes.h>
#include <ApplicationServices/ApplicationServices.h>
#endif

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

#include "kicad_manager_frame.h"
#include "settings/kicad_settings.h"

#include <project/project_file.h>

#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_context_toolbar.h"
#include "kicad_wb/lixteen_left_dock_host.h"
#include "kicad_wb/lixteen_messages_pane.h"
#include "kicad_wb/lixteen_check_inspector_pane.h"
#include "kicad_wb/lixteen_welcome_panel.h"
#include "kicad_wb/lixteen_agent_pane.h"
#include "kicad_wb/lixteen_global_net_dialog.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_split_workspace.h"


#define EDITORS_CAPTION _( "Editors" )
#define PROJECT_FILES_CAPTION _( "Project Files" )

#define ID_INIT_WATCHED_PATHS 52913

#define SEP()   wxFileName::GetPathSeparator()


// Menubar and toolbar event table
BEGIN_EVENT_TABLE( KICAD_MANAGER_FRAME, EDA_BASE_FRAME )
    // Window events
    EVT_SIZE( KICAD_MANAGER_FRAME::OnSize )
    EVT_IDLE( KICAD_MANAGER_FRAME::OnIdle )

    // Menu events
    EVT_MENU( wxID_EXIT, KICAD_MANAGER_FRAME::OnExit )
    EVT_MENU( ID_EDIT_LOCAL_FILE_IN_TEXT_EDITOR, KICAD_MANAGER_FRAME::OnOpenFileInTextEditor )
    EVT_MENU( ID_EDIT_ADVANCED_CFG, KICAD_MANAGER_FRAME::OnEditAdvancedCfg )
    EVT_MENU( ID_IMPORT_CADSTAR_ARCHIVE_PROJECT, KICAD_MANAGER_FRAME::OnImportCadstarArchiveFiles )
    EVT_MENU( ID_IMPORT_EAGLE_PROJECT, KICAD_MANAGER_FRAME::OnImportEagleFiles )
    EVT_MENU( ID_IMPORT_EASYEDA_PROJECT, KICAD_MANAGER_FRAME::OnImportEasyEdaFiles )
    EVT_MENU( ID_IMPORT_EASYEDAPRO_PROJECT, KICAD_MANAGER_FRAME::OnImportEasyEdaProFiles )
    EVT_MENU( ID_IMPORT_ALTIUM_PROJECT, KICAD_MANAGER_FRAME::OnImportAltiumProjectFiles )
    EVT_MENU( ID_IMPORT_PADS_PROJECT, KICAD_MANAGER_FRAME::OnImportPadsProjectFiles )
    EVT_MENU( ID_IMPORT_GEDA_PROJECT, KICAD_MANAGER_FRAME::OnImportGedaFiles )
    EVT_MENU( ID_LIXTEEN_SMART_IMPORT_FILE, KICAD_MANAGER_FRAME::OnSmartImportFile )
    EVT_MENU( ID_LIXTEEN_SMART_IMPORT_DIR, KICAD_MANAGER_FRAME::OnSmartImportDirectory )
    EVT_MENU( ID_IMPORT_ORCAD_PROJECT, KICAD_MANAGER_FRAME::OnImportOrcadFiles )
    EVT_MENU( ID_IMPORT_ALLEGRO_PROJECT, KICAD_MANAGER_FRAME::OnImportAllegroFiles )
    EVT_MENU( ID_LIXTEEN_RUN_AI_CHECK, KICAD_MANAGER_FRAME::OnRunAiCheck )
    EVT_MENU( ID_LIXTEEN_AI_SETTINGS, KICAD_MANAGER_FRAME::OnOpenAiSettings )
    EVT_MENU( ID_LIXTEEN_EXPORT_REPORT, KICAD_MANAGER_FRAME::OnExportDiagnosticsReport )
    EVT_MENU( ID_SHOW_LIXTEEN_AGENT_PANE, KICAD_MANAGER_FRAME::OnToggleAgentPane )
    EVT_UPDATE_UI( ID_SHOW_LIXTEEN_AGENT_PANE, KICAD_MANAGER_FRAME::OnUpdateAgentPaneMenu )
    EVT_MENU( ID_SHOW_LIXTEEN_GLOBAL_NET_PANE, KICAD_MANAGER_FRAME::OnToggleGlobalNetPane )
    EVT_UPDATE_UI( ID_SHOW_LIXTEEN_GLOBAL_NET_PANE, KICAD_MANAGER_FRAME::OnUpdateGlobalNetPaneMenu )
    EVT_MENU( ID_SHOW_LIXTEEN_CHECK_INSPECTOR_PANE, KICAD_MANAGER_FRAME::OnToggleCheckInspectorPane )
    EVT_UPDATE_UI( ID_SHOW_LIXTEEN_CHECK_INSPECTOR_PANE, KICAD_MANAGER_FRAME::OnUpdateCheckInspectorPaneMenu )
    EVT_MENU_RANGE( ID_LIXTEEN_DOCK_FIRST, ID_LIXTEEN_DOCK_LAST, KICAD_MANAGER_FRAME::OnSelectPaneDockPosition )
    EVT_UPDATE_UI_RANGE( ID_LIXTEEN_DOCK_FIRST, ID_LIXTEEN_DOCK_LAST, KICAD_MANAGER_FRAME::OnUpdatePaneDockPositionMenu )
    EVT_MENU( ID_LIXTEEN_TOGGLE_MCP_SERVER, KICAD_MANAGER_FRAME::OnToggleMcpServer )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_MCP_SERVER, KICAD_MANAGER_FRAME::OnUpdateMcpServerMenu )
    EVT_MENU( ID_LIXTEEN_THEME_LIGHT, KICAD_MANAGER_FRAME::OnLixteenSetThemeLight )
    EVT_MENU( ID_LIXTEEN_THEME_DARK, KICAD_MANAGER_FRAME::OnLixteenSetThemeDark )
    EVT_MENU( ID_LIXTEEN_THEME_EYECARE, KICAD_MANAGER_FRAME::OnLixteenSetThemeEyeCare )
    EVT_UPDATE_UI_RANGE( ID_LIXTEEN_THEME_LIGHT, ID_LIXTEEN_THEME_EYECARE, KICAD_MANAGER_FRAME::OnUpdateLixteenThemeMenu )
    EVT_MENU_RANGE( ID_LIXTEEN_UI_FONT_SMALL, ID_LIXTEEN_UI_FONT_RESET, KICAD_MANAGER_FRAME::OnLixteenSetUiFontScale )
    EVT_UPDATE_UI_RANGE( ID_LIXTEEN_UI_FONT_SMALL, ID_LIXTEEN_UI_FONT_RESET, KICAD_MANAGER_FRAME::OnUpdateLixteenUiFontScaleMenu )
    EVT_UPDATE_UI_RANGE( ID_LIXTEEN_SPLIT_SINGLE, ID_LIXTEEN_SPLIT_TRIPLE, KICAD_MANAGER_FRAME::OnUpdateLixteenSplitMenu )
    EVT_MENU( ID_LIXTEEN_TOGGLE_FP_BADGE, KICAD_MANAGER_FRAME::OnLixteenToggleFpBadge )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_FP_BADGE, KICAD_MANAGER_FRAME::OnUpdateLixteenFpBadgeMenu )
    EVT_MENU( ID_LIXTEEN_TOGGLE_COMPACT_TOOLBARS, KICAD_MANAGER_FRAME::OnLixteenToggleCompactToolbars )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_COMPACT_TOOLBARS, KICAD_MANAGER_FRAME::OnUpdateLixteenCompactToolbarsMenu )
    EVT_MENU( ID_LIXTEEN_TOGGLE_RIGHT_DRAG_PAN, KICAD_MANAGER_FRAME::OnLixteenToggleRightDragPan )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_RIGHT_DRAG_PAN, KICAD_MANAGER_FRAME::OnUpdateLixteenRightDragPanMenu )
    EVT_MENU_RANGE( ID_LIXTEEN_HOTKEY_AD, ID_LIXTEEN_HOTKEY_KICAD, KICAD_MANAGER_FRAME::OnLixteenSelectHotkeyAd )
    EVT_UPDATE_UI_RANGE( ID_LIXTEEN_HOTKEY_AD, ID_LIXTEEN_HOTKEY_KICAD, KICAD_MANAGER_FRAME::OnUpdateLixteenHotkeyMenu )
    EVT_MENU( ID_LIXTEEN_TOGGLE_CROSS_PROBE, KICAD_MANAGER_FRAME::OnLixteenToggleCrossProbe )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_CROSS_PROBE, KICAD_MANAGER_FRAME::OnUpdateLixteenCrossProbeMenu )
    EVT_MENU( ID_LIXTEEN_TOGGLE_QUICK_PARTS_BAR, KICAD_MANAGER_FRAME::OnLixteenToggleQuickPartsBar )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_QUICK_PARTS_BAR, KICAD_MANAGER_FRAME::OnUpdateLixteenQuickPartsBarMenu )
    EVT_MENU( ID_LIXTEEN_EXPORT_FAB_PACKAGE, KICAD_MANAGER_FRAME::OnLixteenExportFabPackage )
    EVT_MENU( ID_LIXTEEN_TOGGLE_PROJECT_TREE, KICAD_MANAGER_FRAME::OnToggleProjectTreePane )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_PROJECT_TREE, KICAD_MANAGER_FRAME::OnUpdateProjectTreePaneMenu )
    EVT_MENU( ID_LIXTEEN_SAVE_ACTIVE, KICAD_MANAGER_FRAME::OnLixteenSaveActive )
    EVT_MENU( ID_LIXTEEN_UNDO_AGENT_BATCH, KICAD_MANAGER_FRAME::OnLixteenUndoAgentBatch )
    EVT_MENU( ID_LIXTEEN_SWITCH_WELCOME, KICAD_MANAGER_FRAME::OnLixteenSwitchWelcome )
    EVT_MENU( ID_LIXTEEN_SWITCH_SCH, KICAD_MANAGER_FRAME::OnLixteenSwitchSch )
    EVT_MENU( ID_LIXTEEN_SWITCH_PCB, KICAD_MANAGER_FRAME::OnLixteenSwitchPcb )
    EVT_MENU( ID_LIXTEEN_SYNC_ECO, KICAD_MANAGER_FRAME::OnLixteenSyncEco )
    EVT_MENU( ID_LIXTEEN_RUN_ERC_DRC, KICAD_MANAGER_FRAME::OnLixteenRunErcDrc )
    EVT_MENU( ID_LIXTEEN_OPEN_3D_VIEWER, KICAD_MANAGER_FRAME::OnLixteenOpen3DViewer )
    EVT_MENU( ID_LIXTEEN_OPEN_BOARD_SETUP, KICAD_MANAGER_FRAME::OnLixteenOpenBoardSetup )
    EVT_MENU( ID_LIXTEEN_ANNOTATE_SCH, KICAD_MANAGER_FRAME::OnLixteenAnnotateSch )
    EVT_MENU( ID_LIXTEEN_HELP_SHORTCUTS, KICAD_MANAGER_FRAME::OnLixteenHelpShortcuts )
    EVT_MENU( ID_LIXTEEN_HELP_GUIDE, KICAD_MANAGER_FRAME::OnLixteenHelpGuide )
    EVT_MENU( ID_LIXTEEN_HELP_ABOUT, KICAD_MANAGER_FRAME::OnLixteenHelpAbout )
    EVT_MENU( ID_LIXTEEN_CHECK_UPDATES, KICAD_MANAGER_FRAME::OnLixteenCheckUpdates )
    EVT_MENU( ID_LIXTEEN_COMMAND_PALETTE, KICAD_MANAGER_FRAME::OnLixteenCommandPalette )
    EVT_MENU( ID_LIXTEEN_TOGGLE_PROPERTIES_PANE, KICAD_MANAGER_FRAME::OnLixteenTogglePropertiesPane )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_PROPERTIES_PANE, KICAD_MANAGER_FRAME::OnUpdateLixteenPropertiesPaneMenu )
    EVT_MENU( ID_LIXTEEN_TOGGLE_SELECTION_FILTER, KICAD_MANAGER_FRAME::OnLixteenToggleSelectionFilter )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_SELECTION_FILTER, KICAD_MANAGER_FRAME::OnUpdateLixteenSelectionFilterMenu )
    EVT_MENU( ID_LIXTEEN_SWITCH_NEXT_PROJECT, KICAD_MANAGER_FRAME::OnLixteenSwitchNextProject )
    EVT_UPDATE_UI( ID_LIXTEEN_SWITCH_NEXT_PROJECT, KICAD_MANAGER_FRAME::OnUpdateLixteenSwitchNextProjectMenu )
    EVT_MENU( ID_LIXTEEN_CLOSE_ALL_PROJECTS, KICAD_MANAGER_FRAME::OnLixteenCloseAllProjects )
    EVT_UPDATE_UI( ID_LIXTEEN_CLOSE_ALL_PROJECTS, KICAD_MANAGER_FRAME::OnUpdateLixteenCloseAllProjectsMenu )
    EVT_MENU( ID_LIXTEEN_TOGGLE_LAYERS_PANE, KICAD_MANAGER_FRAME::OnLixteenToggleLayersPane )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_LAYERS_PANE, KICAD_MANAGER_FRAME::OnUpdateLixteenLayersPaneMenu )
    EVT_MENU( ID_LIXTEEN_TOGGLE_PCB_BOTTOM_LAYERS, KICAD_MANAGER_FRAME::OnLixteenTogglePcbBottomLayers )
    EVT_UPDATE_UI( ID_LIXTEEN_TOGGLE_PCB_BOTTOM_LAYERS, KICAD_MANAGER_FRAME::OnUpdateLixteenPcbBottomLayersMenu )
    EVT_MENU_RANGE( ID_LIXTEEN_CMD_FIRST, ID_LIXTEEN_CMD_LAST, KICAD_MANAGER_FRAME::OnLixteenMenuCommand )
    EVT_MENU_RANGE( ID_LIXTEEN_FONT_FIRST, ID_LIXTEEN_FONT_LAST, KICAD_MANAGER_FRAME::OnLixteenSelectFont )
    EVT_UPDATE_UI_RANGE( ID_LIXTEEN_FONT_FIRST, ID_LIXTEEN_FONT_LAST, KICAD_MANAGER_FRAME::OnUpdateLixteenFontMenu )
    EVT_MENU_RANGE( ID_LIXTEEN_DYNAMIC_FIRST, ID_LIXTEEN_DYNAMIC_LAST, KICAD_MANAGER_FRAME::OnLixteenDynamicCommand )
    EVT_UPDATE_UI_RANGE( ID_LIXTEEN_DYNAMIC_FIRST, ID_LIXTEEN_DYNAMIC_LAST, KICAD_MANAGER_FRAME::OnUpdateLixteenDynamicCommand )

    // Range menu events
    EVT_MENU_RANGE( ID_FILE1, ID_FILEMAX, KICAD_MANAGER_FRAME::OnFileHistory )
    EVT_MENU( ID_FILE_LIST_CLEAR, KICAD_MANAGER_FRAME::OnClearFileHistory )

    // Special functions
    EVT_MENU( ID_INIT_WATCHED_PATHS, KICAD_MANAGER_FRAME::OnChangeWatchedPaths )
    EVT_MENU( ID_SHOW_LIXTEEN_MESSAGES_PANE, KICAD_MANAGER_FRAME::OnToggleMessagesPane )
    EVT_UPDATE_UI( ID_SHOW_LIXTEEN_MESSAGES_PANE, KICAD_MANAGER_FRAME::OnUpdateMessagesPaneMenu )

    // Drop files event
    EVT_DROP_FILES( KICAD_MANAGER_FRAME::OnDropFiles )

END_EVENT_TABLE()

// See below the purpose of this include
#include <wx/xml/xml.h>

KICAD_MANAGER_FRAME::KICAD_MANAGER_FRAME( wxWindow* parent, const wxString& title,
                                          const wxPoint& pos, const wxSize&   size ) :
        EDA_BASE_FRAME( parent, KICAD_MAIN_FRAME_T, title, pos, size,
                        KICAD_DEFAULT_DRAWFRAME_STYLE | wxCLIP_CHILDREN,
                        KICAD_MANAGER_FRAME_NAME, &::Kiway, unityScale ),
        m_openSavedWindows( false ),
        m_lixteenAutoOpenNewProject( false ),
        m_restoredFromHistory( false ),
        m_active_project( false ),
        m_showHistoryPanel( false ),
        m_projectTreePane( nullptr ),
        m_historyPane( nullptr ),
        m_launcher( nullptr ),
        m_lastToolbarIconSize( 0 ),
        m_pcmButton( nullptr ),
        m_pcmUpdateCount( 0 )
{
    LIXTEEN_PERF_SCOPE startup( "app.manager" );
    const int defaultLeftWinWidth = FromDIP( 215 );

    m_leftWinWidth = defaultLeftWinWidth; // Default value
    m_aboutTitle = "ViaLeap";

    // JPC: A very ugly hack to fix an issue on Linux: if the wxbase315u_xml_gcc_custom.so is
    // used **only** in PCM, it is not found in some cases at run time.
    // So just use it in the main module to avoid a not found issue
    // wxbase315u_xml_gcc_custom shared object when launching Kicad
    wxXmlDocument dummy;

    // Create the status line (bottom of the frame).  Left half is for project name; right half
    // is for Reporter (currently used by archiver/unarchiver and PCM).
    // Note: this is a KISTATUSBAR status bar. Therefore the specified number of fields
    // is the extra number of fields, not the full field count.
    // We need here 2 fields: the extra fiels to display the project name, and another field
    // to display a info (specific to Windows) using the FIELD_OFFSET_BGJOB_TEXT id offset (=1)
    // So the extra field count is 1
    CreateStatusBar( 2 );
    Pgm().GetBackgroundJobMonitor().RegisterStatusBar( (KISTATUSBAR*) GetStatusBar() );
    Pgm().GetNotificationsManager().RegisterStatusBar( (KISTATUSBAR*) GetStatusBar() );
    Pgm().RegisterLibraryLoadStatusBar( (KISTATUSBAR*) GetStatusBar() );
    GetStatusBar()->SetFont( KIUI::GetStatusFont( this ) );

    // Detach the unused outer KiCad status bar from wxFrame client-area sizing so wxMSW never
    // reserves an empty ~28px blank strip along the bottom edge of the workbench. All live
    // coordinates, sheet tabs, and grid controls live in LIXTEEN_EDITOR_BOTTOM_STRIP.
    m_detachedStatusBar = GetStatusBar();
    SetStatusBar( nullptr );
    if( m_detachedStatusBar )
        m_detachedStatusBar->Hide();

    // Set custom ViaLeap squircle icon bundle (16..256 px)
    LixteenApplyAppWindowIcon( this );

    // Load the settings
    LoadSettings( config() );

    // Left window: is the box which display tree project
    m_projectTreePane = new PROJECT_TREE_PANE( this );
    startup.Mark( "tree" );

    setupTools();
    setupUIConditions();

    m_toolbarSettings = GetToolbarSettings<KICAD_MANAGER_TOOLBAR_SETTINGS>( "kicad-toolbars" );
    configureToolbars();
    RecreateToolbars();
    ReCreateMenuBar();

    m_auimgr.SetManagedWindow( this );
    m_auimgr.SetFlags( ( wxAUI_MGR_DEFAULT & ~( wxAUI_MGR_RECTANGLE_HINT | wxAUI_MGR_VENETIAN_BLINDS_HINT ) )
                       | wxAUI_MGR_TRANSPARENT_HINT | wxAUI_MGR_ALLOW_ACTIVE_PANE | wxAUI_MGR_LIVE_RESIZE );

    if( m_tbLeft )
        m_tbLeft->Hide();

    m_lixteenHost = std::make_unique<LIXTEEN_WORKBENCH_HOST>( this, nullptr );
    startup.Mark( "host" );
    Kiway().SetEmbeddedHost( m_lixteenHost.get() );

    m_lixteenToolbar = new LIXTEEN_CONTEXT_TOOLBAR( this, m_lixteenHost.get() );
    startup.Mark( "toolbar" );
    m_auimgr.AddPane( m_lixteenToolbar,
                      EDA_PANE().HToolbar().Name( "LixteenContextToolbar" ).Top().Layer( 3 )
                                .Gripper( false ).PaneBorder( false ).CaptionVisible( false )
                                .MinSize( -1, FromDIP( LixteenScaleUiDip( 44 ) ) )
                                .BestSize( -1, FromDIP( LixteenScaleUiDip( 44 ) ) ) );

    // Unified Left Dock Host: bottom switcher tabs (工程 | 检查 | 查找)
    // Right Dock is dedicated exclusively to AI 设计助手 (Agent).
    m_lixteenLeftDockHost = new lixteen::wb::LIXTEEN_LEFT_DOCK_HOST( this );
    const int initLeftDockWidth = std::max( m_leftWinWidth, FromDIP( 268 ) );
    m_auimgr.AddPane( m_lixteenLeftDockHost,
                      EDA_PANE().Palette().Name( "ProjectTree" ).Left().Layer( 1 ).Position( 0 )
                                .Caption( wxString::FromUTF8( "工程 (Projects)" ) ).PaneBorder( false )
                                .MinSize( FromDIP( 200 ), FromDIP( 80 ) )
                                .BestSize( initLeftDockWidth, -1 )
                                .FloatingSize( FromDIP( wxSize( 300, 580 ) ) )
                                .Movable( true ).Floatable( false )
                                .LeftDockable( true ).RightDockable( false ).BottomDockable( false ).TopDockable( false )
                                .CloseButton( true ) );

    m_historyPane = new LOCAL_HISTORY_PANE( this );
    m_auimgr.AddPane( m_historyPane,
                      EDA_PANE().Palette().Name( "LocalHistory" ).Right().Layer( 1 ).Position( 1 )
                                .Caption( _( "Local History" ) ).PaneBorder( false )
                                .FloatingSize( FromDIP( wxSize( 300, 480 ) ) )
                                .Movable( true ).Floatable( true )
                                .LeftDockable( false ).RightDockable( true ).BottomDockable( false ).TopDockable( false )
                                .CloseButton( true ).Hide() );

    if( m_showHistoryPanel )
        m_auimgr.GetPane( m_historyPane ).Show();

    m_workspaceStage = new lixteen::wb::LIXTEEN_WORKSPACE_STAGE( this );
    wxSize client_size = GetClientSize();
    m_notebook = new wxAuiNotebook( m_workspaceStage->GetPrimarySlot(), wxID_ANY, wxPoint( 0, 0 ),
                                    FromDIP( wxSize( 700, 590 ) ),
                                    wxAUI_NB_TOP | wxAUI_NB_CLOSE_ON_ALL_TABS | wxAUI_NB_TAB_MOVE
                                            | wxAUI_NB_SCROLL_BUTTONS | wxNO_BORDER | wxCLIP_CHILDREN );

    m_notebook->SetArtProvider( new WX_AUI_TAB_ART() );

    m_notebook->Bind( wxEVT_AUINOTEBOOK_PAGE_CLOSE, &KICAD_MANAGER_FRAME::onNotebookPageCloseRequest, this );
    m_notebook->Bind( wxEVT_AUINOTEBOOK_PAGE_CLOSED, &KICAD_MANAGER_FRAME::onNotebookPageCountChanged, this );
    m_notebook->Bind( wxEVT_AUINOTEBOOK_PAGE_CHANGED, &KICAD_MANAGER_FRAME::onNotebookPageChanged, this );
    wxWindow* welcomePage = m_lixteenHost->CreateWelcomePanel( m_notebook );
    startup.Mark( "notebook" );

    m_notebook->Freeze();
    m_notebook->AddPage( welcomePage, wxString::FromUTF8( "欢迎页" ), false );
    m_notebook->SetTabCtrlHeight( 0 );
    m_notebook->Thaw();

    m_workspaceStage->SyncChildBounds();
    m_auimgr.AddPane( m_workspaceStage, EDA_PANE().Canvas().Name( "Editors" ).Center().Caption( EDITORS_CAPTION )
                                                  .PaneBorder( false ).MinSize( FromDIP( wxSize( 360, 240 ) ) ) );

    m_lixteenMessagesPane = new LIXTEEN_MESSAGES_PANE( this, m_lixteenHost.get() );
    m_auimgr.AddPane( m_lixteenMessagesPane,
                      EDA_PANE().Palette().Name( "LixteenMessagesPane" ).Right().Layer( 1 ).Position( 2 )
                                .Caption( wxString::FromUTF8( "系统消息 (Messages)" ) )
                                .PaneBorder( false )
                                .MinSize( FromDIP( 220 ), FromDIP( 120 ) )
                                .BestSize( FromDIP( 300 ), FromDIP( 220 ) )
                                .FloatingSize( FromDIP( wxSize( 580, 220 ) ) )
                                .Movable( true ).Floatable( true )
                                .LeftDockable( false ).RightDockable( true ).BottomDockable( false ).TopDockable( false )
                                .CloseButton( true ).Hide() );

    m_lixteenCheckInspectorPane = new lixteen::wb::LIXTEEN_CHECK_INSPECTOR_PANE(
        m_lixteenLeftDockHost->ContentParent(), m_lixteenHost.get() );
    m_lixteenGlobalNetPane = new lixteen::wb::LIXTEEN_GLOBAL_NET_SEARCH_PANE(
        m_lixteenLeftDockHost->ContentParent(), m_lixteenHost.get() );
    m_lixteenLeftDockHost->SetPages(
        m_projectTreePane, m_lixteenCheckInspectorPane, m_lixteenGlobalNetPane );
    m_lixteenLeftDockHost->SetOnTabChanged(
        [this]( lixteen::wb::LeftDockTab aTab )
        {
            if( aTab == lixteen::wb::LeftDockTab::Inspector && m_lixteenCheckInspectorPane )
            {
                if( m_lixteenHost )
                {
                    lixteen::wb::SyncWindowSubtreeExplorerTheme(
                        m_lixteenCheckInspectorPane, m_lixteenHost->IsDarkWorkbenchTheme() );
                    m_lixteenCheckInspectorPane->ApplyTheme( m_lixteenHost->IsDarkWorkbenchTheme() );
                }
                m_lixteenCheckInspectorPane->RefreshFromBoard();
            }
            else if( aTab == lixteen::wb::LeftDockTab::Search && m_lixteenGlobalNetPane )
            {
                if( m_lixteenHost )
                {
                    lixteen::wb::SyncWindowSubtreeExplorerTheme(
                        m_lixteenGlobalNetPane, m_lixteenHost->IsDarkWorkbenchTheme() );
                }
                m_lixteenGlobalNetPane->ApplyTheme();
                m_lixteenGlobalNetPane->ReloadOccurrences();
            }
            SyncLeftDockCaption();
            if( m_lixteenHost )
                m_lixteenHost->SyncToolbarChromeState();
        } );
    m_lixteenLeftDockHost->SetOnExtraTabChanged(
        [this]( const std::string& )
        {
            SyncLeftDockCaption();
            if( m_lixteenHost )
                m_lixteenHost->SyncToolbarChromeState();
        } );

    m_lixteenAgentPane = new LIXTEEN_AGENT_PANE( this, m_lixteenHost.get() );
    startup.Mark( "panes" );
    m_auimgr.AddPane( m_lixteenAgentPane,
                      EDA_PANE().Palette().Name( "LixteenAgentPane" ).Right().Layer( 1 ).Position( 0 )
                                .Caption( wxString::FromUTF8( "AI 设计助手 (Agent)" ) )
                                .PaneBorder( false )
                                .MinSize( FromDIP( 250 ), -1 )
                                .BestSize( FromDIP( 336 ), -1 )
                                .FloatingSize( FromDIP( wxSize( 420, 640 ) ) )
                                .Movable( true ).Floatable( true )
                                .LeftDockable( false ).RightDockable( true ).BottomDockable( false ).TopDockable( false )
                                .CloseButton( true ).Hide() );

    m_lixteenHost->SetWorkspaceStage( m_workspaceStage );
    m_lixteenHost->AttachNotebookAndUi(
            m_notebook, m_lixteenToolbar, m_lixteenMessagesPane, m_lixteenAgentPane,
            m_lixteenGlobalNetPane, m_lixteenCheckInspectorPane );

    Bind( wxEVT_AUI_PANE_CLOSE,
          [this]( wxAuiManagerEvent& aEvent )
          {
              if( m_lixteenLeftDockHost && m_lixteenHost &&
                  aEvent.GetPane() && aEvent.GetPane()->window == m_lixteenLeftDockHost )
              {
                  if( m_lixteenHost->CloseActiveLeftDockTab() )
                  {
                      aEvent.Veto();
                      return;
                  }
              }
              aEvent.Skip();
              CallAfter(
                  [this]()
                  {
                      if( m_isClosing )
                          return;
                      if( m_lixteenLeftDockHost )
                      {
                          m_lixteenLeftDockHost->Layout();
                          m_lixteenLeftDockHost->Refresh( false );
                      }
                      if( m_lixteenAgentPane )
                      {
                          m_lixteenAgentPane->Layout();
                          m_lixteenAgentPane->Refresh( false );
                      }
                      if( m_workspaceStage )
                          m_workspaceStage->SyncChildBounds();
                      if( m_lixteenHost )
                      {
                          m_lixteenHost->SyncToolbarChromeState();
                          m_lixteenHost->NotifyAuiLayoutChanged();
                      }
                  } );
          } );

    Bind( wxEVT_AUI_RENDER,
          [this]( wxAuiManagerEvent& aEvent )
          {
              aEvent.Skip();
              if( m_lixteenHost && !m_isClosing )
                  m_lixteenHost->NotifyAuiLayoutChanged();
          } );

    Bind( wxEVT_DPI_CHANGED,
          [this]( wxDPIChangedEvent& aEvent )
          {
              aEvent.Skip();
              if( m_lixteenHost && !m_isClosing )
                  m_lixteenHost->HandleDpiChanged( aEvent.GetOldDPI().x, aEvent.GetNewDPI().x );
          } );

    Bind( wxEVT_DISPLAY_CHANGED,
          [this]( wxDisplayChangedEvent& aEvent )
          {
              aEvent.Skip();
              if( m_lixteenHost && !m_isClosing )
                  m_lixteenHost->HandleDisplayChanged();
          } );

    Bind( wxEVT_RIGHT_UP,
          [this]( wxMouseEvent& aEvent )
          {
              if( m_lixteenHost )
              {
                  const wxPoint pt   = aEvent.GetPosition();
                  const int     capH = FromDIP( 34 );
                  for( size_t i = 0; i < m_auimgr.GetAllPanes().GetCount(); ++i )
                  {
                      const wxAuiPaneInfo& p = m_auimgr.GetAllPanes().Item( i );
                      if( !p.IsOk() || !p.IsShown() || p.IsToolbar() || p.IsFloating() ||
                          !p.HasCaption() || !p.window )
                      {
                          continue;
                      }
                      const wxRect wr = p.window->GetRect();
                      const wxRect capRect( wr.x - 4, wr.y - capH, wr.width + 8, capH + 2 );
                      if( capRect.Contains( pt ) )
                      {
                          const wxScopedCharBuffer nb = p.name.ToUTF8();
                          const std::string key = nb ? std::string( nb.data(), nb.length() ) : std::string();
                          if( !key.empty() && m_lixteenHost->ShowPaneDockPopupMenu( key, this, pt ) )
                          {
                              return;
                          }
                      }
                  }
              }
              aEvent.Skip();
          } );

    startup.Mark( "attach" );
    m_auimgr.Update();

    // Now the actual left dock size is set, keep flexible min width (200 DIP) for user resizing
    if( m_lixteenLeftDockHost )
        m_auimgr.GetPane( m_lixteenLeftDockHost ).MinSize( FromDIP( 200 ), FromDIP( 80 ) );


    wxSizer* mainSizer = GetSizer();

    {
        int dIdx = wxDisplay::GetFromWindow( this );
        if( dIdx < 0 )
            dIdx = 0;

        wxDisplay disp( static_cast<unsigned>( dIdx ) );
        wxRect    workArea = disp.GetClientArea();
        if( workArea.width <= 0 || workArea.height <= 0 )
            workArea = disp.GetGeometry();

        const bool hasSavedSize = ( config()->m_Window.state.size_x > 0 && config()->m_Window.state.size_y > 0 );
        const wxSize curSz      = GetSize();
        const bool   outOfBounds = ( curSz.x < FromDIP( 920 ) || curSz.y < FromDIP( 560 )
                                     || ( workArea.width > 0 && curSz.x > workArea.width )
                                     || ( workArea.height > 0 && curSz.y > workArea.height ) );
        if( !hasSavedSize || ( !config()->m_Window.state.maximized && outOfBounds ) )
        {
            const int maxW = std::max( 640, workArea.width > 0 ? workArea.width : FromDIP( 1440 ) );
            const int maxH = std::max( 480, workArea.height > 0 ? workArea.height : FromDIP( 900 ) );
            const int fitW = std::clamp( std::min( FromDIP( 1440 ), maxW ), std::min( FromDIP( 960 ), maxW ), maxW );
            const int fitH = std::clamp( std::min( FromDIP( 900 ), maxH ), std::min( FromDIP( 600 ), maxH ), maxH );

            SetSize( fitW, fitH );
            if( mainSizer )
                Layout();
            Center();

            if( !hasSavedSize
                && ( maxW <= FromDIP( 1380 ) || maxH <= FromDIP( 780 ) ) )
            {
                Maximize( true );
            }
        }

        if( !IsMaximized() && workArea.width > 0 && workArea.height > 0 )
        {
            wxPoint p  = GetPosition();
            wxSize  sz = GetSize();
            if( p.x + sz.x > workArea.x + workArea.width )
                p.x = workArea.x + workArea.width - sz.x;
            if( p.y + sz.y > workArea.y + workArea.height )
                p.y = workArea.y + workArea.height - sz.y;
            if( p.x < workArea.x )
                p.x = workArea.x;
            if( p.y < workArea.y )
                p.y = workArea.y;
            SetPosition( p );
        }
    }

    m_auimgr.Update();
    if( m_workspaceStage )
        m_workspaceStage->SyncChildBounds();

    m_lixteenHost->SyncWorkbenchTitle();
    startup.Mark( "layout" );

    // Do not let the messages window have initial focus (only focus when window is actually active)
    if( IsShown() && IsActive() )
        m_projectTreePane->SetFocus();

    // Init for dropping files
    m_acceptedExts.emplace( FILEEXT::ProjectFileExtension, &KICAD_MANAGER_ACTIONS::loadProject );
    m_acceptedExts.emplace( FILEEXT::LegacyProjectFileExtension, &KICAD_MANAGER_ACTIONS::loadProject );

    // Gerber files
    // Note that all gerber files are aliased as GerberFileExtension
    m_acceptedExts.emplace( FILEEXT::GerberFileExtension, &KICAD_MANAGER_ACTIONS::viewDroppedGerbers );
    m_acceptedExts.emplace( FILEEXT::GerberJobFileExtension, &KICAD_MANAGER_ACTIONS::viewDroppedGerbers );
    m_acceptedExts.emplace( FILEEXT::DrillFileExtension, &KICAD_MANAGER_ACTIONS::viewDroppedGerbers );

    DragAcceptFiles( true );
}


KICAD_MANAGER_FRAME::~KICAD_MANAGER_FRAME()
{
    Unbind( wxEVT_CHAR, &KICAD_MANAGER_FRAME::onWorkbenchKeyEvent, this );
    Unbind( wxEVT_CHAR_HOOK, &KICAD_MANAGER_FRAME::onWorkbenchKeyEvent, this );

    if( m_notebook )
    {
        m_notebook->Unbind( wxEVT_AUINOTEBOOK_PAGE_CLOSE, &KICAD_MANAGER_FRAME::onNotebookPageCloseRequest, this );
        m_notebook->Unbind( wxEVT_AUINOTEBOOK_PAGE_CLOSED, &KICAD_MANAGER_FRAME::onNotebookPageCountChanged, this );
        m_notebook->Unbind( wxEVT_AUINOTEBOOK_PAGE_CHANGED, &KICAD_MANAGER_FRAME::onNotebookPageChanged, this );
    }

    Kiway().SetEmbeddedHost( nullptr );
    m_lixteenHost.reset();
    clearCachedDocMenus();

    if( KISTATUSBAR* sb = static_cast<KISTATUSBAR*>( GetStatusBar() ? GetStatusBar() : m_detachedStatusBar ) )
    {
        Pgm().GetBackgroundJobMonitor().UnregisterStatusBar( sb );
        Pgm().GetNotificationsManager().UnregisterStatusBar( sb );
        Pgm().UnregisterLibraryLoadStatusBar( sb );
    }

    // Shutdown all running tools
    if( m_toolManager )
        m_toolManager->ShutdownAllTools();

    if( m_pcm )
        m_pcm->StopBackgroundUpdate();

    // Stop update manager before tearing down the AUI framework. The update
    // task runs on the thread pool and may call CallAfter on this frame, so it
    // must complete before we uninitialize AUI or destroy child windows.
    m_updateManager.reset();

    delete m_actions;
    delete m_toolManager;
    delete m_toolDispatcher;

    m_auimgr.UnInit();
}

void KICAD_MANAGER_FRAME::HideTabsIfNeeded()
{
    if( m_notebook )
        m_notebook->SetTabCtrlHeight( 0 );
}


void KICAD_MANAGER_FRAME::onNotebookPageCountChanged( wxAuiNotebookEvent& evt )
{
    HideTabsIfNeeded();

    if( m_lixteenHost )
        m_lixteenHost->OnNotebookPageChanged();
}


void KICAD_MANAGER_FRAME::onNotebookPageChanged( wxAuiNotebookEvent& evt )
{
    if( m_lixteenHost )
        m_lixteenHost->OnNotebookPageChanged();

    evt.Skip();
}


void KICAD_MANAGER_FRAME::onWorkbenchKeyEvent( wxKeyEvent& evt )
{
    if( m_lixteenHost && m_lixteenHost->HandleWorkbenchKeyEvent( evt ) )
        return;

    if( m_toolDispatcher )
        m_toolDispatcher->DispatchWxEvent( evt );
    else
        evt.Skip();
}


void KICAD_MANAGER_FRAME::onNotebookPageCloseRequest( wxAuiNotebookEvent& evt )
{
    wxAuiNotebook* notebook = (wxAuiNotebook*) evt.GetEventObject();
    wxWindow*      page = notebook->GetPage( evt.GetSelection() );

    if( m_lixteenHost && m_lixteenHost->HandleNotebookPageCloseRequest( page, evt ) )
        return;

    if( PANEL_NOTEBOOK_BASE* panel = dynamic_cast<PANEL_NOTEBOOK_BASE*>( page ) )
    {
        if( panel->GetClosable() )
        {
            if( !panel->GetCanClose() )
                evt.Veto();

            CallAfter(
                    [this]()
                    {
                        SaveOpenJobSetsToLocalSettings();
                    } );
        }
        else
        {
            evt.Veto();
        }
    }
}


wxStatusBar* KICAD_MANAGER_FRAME::OnCreateStatusBar( int number, long style, wxWindowID id,
                                                     const wxString& name )
{
    KISTATUSBAR* sb = new KISTATUSBAR( number, this, id,
                                       static_cast<KISTATUSBAR::STYLE_FLAGS>( KISTATUSBAR::NOTIFICATION_ICON
                                                                            | KISTATUSBAR::CANCEL_BUTTON
                                                                            | KISTATUSBAR::WARNING_ICON ) );

    size_t sbFieldCnt = static_cast<size_t>( sb->GetFieldsCount() );
    std::vector<int> sbFieldSizes( sbFieldCnt );

    for( size_t i = 0; i < sbFieldCnt; i++ )
        sbFieldSizes[i] = sb->GetStatusWidth( static_cast<int>( i ) );

    // Field 0 (the project path) is the only stretchable field so it uses all the leftover width
    // before ellipsizing. Field 1 gets a fixed width sized to its watcher text; longer content
    // (archive progress) is ellipsized rather than allowed to steal the path's width.
    if( sbFieldCnt > 0 )
        sbFieldSizes[0] = -1;

    if( sbFieldCnt > 1 )
    {
        int margin = KIUI::GetTextSize( wxT( "XX" ), sb ).x;
        int watcherWidth = std::max( KIUI::GetTextSize( _( "Local path: monitoring folder changes" ), sb ).x,
                                     KIUI::GetTextSize( _( "Network path: not monitoring folder changes" ), sb ).x );

        sbFieldSizes[1] = watcherWidth + margin;
    }

    sb->SetStatusWidths( sbFieldCnt, sbFieldSizes.data() );

    return sb;
}


void KICAD_MANAGER_FRAME::CreatePCM()
{
    // creates the PLUGIN_CONTENT_MANAGER, if not exists
    if( m_pcm )
        return;

    m_pcm = std::make_shared<PLUGIN_CONTENT_MANAGER>(
            [this]( int aUpdateCount )
            {
                if( Pgm().m_Quitting )
                    return;

                m_pcmUpdateCount = aUpdateCount;

                if( aUpdateCount > 0 )
                {
                    Pgm().GetNotificationsManager().CreateOrUpdate(
                            wxS( "pcm" ),
                            _( "PCM Updates Available" ),
                            wxString::Format( _( "%d package update(s) available" ), aUpdateCount ),
                            wxT( "" ) );
                }
                else
                {
                    Pgm().GetNotificationsManager().Remove( wxS( "pcm" ) );
                }

                CallAfter(
                        [this]()
                        {
                            updatePcmButtonBadge();
                        } );
            });

    m_pcm->SetRepositoryList( kicadSettings()->m_PcmRepositories );
}


void KICAD_MANAGER_FRAME::setupTools()
{
    // Create the manager
    m_toolManager = new TOOL_MANAGER;
    m_toolManager->SetEnvironment( nullptr, nullptr, nullptr, config(), this );
    m_actions = new KICAD_MANAGER_ACTIONS();

    m_toolDispatcher = new TOOL_DISPATCHER( m_toolManager );

    // Attach the events to the workbench key router (forwards to active embedded editor)
    Bind( wxEVT_CHAR, &KICAD_MANAGER_FRAME::onWorkbenchKeyEvent, this );
    Bind( wxEVT_CHAR_HOOK, &KICAD_MANAGER_FRAME::onWorkbenchKeyEvent, this );

    // Register tools
    m_toolManager->RegisterTool( new COMMON_CONTROL );
    m_toolManager->RegisterTool( new KICAD_MANAGER_CONTROL );
    m_toolManager->InitTools();
}


void KICAD_MANAGER_FRAME::setupUIConditions()
{
    EDA_BASE_FRAME::setupUIConditions();

    ACTION_MANAGER* manager = m_toolManager->GetActionManager();

    wxASSERT( manager );

    auto activeProject =
            [this] ( const SELECTION& )
            {
                return m_active_project;
            };

#define ENABLE( x ) ACTION_CONDITIONS().Enable( x )

    ACTION_CONDITIONS activeProjectCond;
    activeProjectCond.Enable( activeProject );

    manager->SetConditions( ACTIONS::saveAs,                       activeProjectCond );
    manager->SetConditions( KICAD_MANAGER_ACTIONS::closeProject,   activeProjectCond );
    manager->SetConditions( KICAD_MANAGER_ACTIONS::archiveProject, activeProjectCond );
    manager->SetConditions( KICAD_MANAGER_ACTIONS::newJobsetFile,  activeProjectCond );
    manager->SetConditions( KICAD_MANAGER_ACTIONS::openJobsetFile, activeProjectCond );

    auto historyCond =
            [this]( const SELECTION& )
            {
                return HistoryPanelShown();
            };

    manager->SetConditions( KICAD_MANAGER_ACTIONS::showLocalHistory, ACTION_CONDITIONS().Check( historyCond ) );

    // These are just here for text boxes, search boxes, etc. in places such as the standard
    // file dialogs.
    manager->SetConditions( ACTIONS::cut,     ENABLE( SELECTION_CONDITIONS::ShowNever ) );
    manager->SetConditions( ACTIONS::copy,    ENABLE( SELECTION_CONDITIONS::ShowNever ) );
    manager->SetConditions( ACTIONS::paste,   ENABLE( SELECTION_CONDITIONS::ShowNever ) );

#undef ENABLE
}


wxWindow* KICAD_MANAGER_FRAME::GetToolCanvas() const
{
    return m_projectTreePane;
}


APP_SETTINGS_BASE* KICAD_MANAGER_FRAME::config() const
{
    APP_SETTINGS_BASE* ret = PgmTop().PgmSettings();
    wxASSERT( ret );
    return ret;
}


KICAD_SETTINGS* KICAD_MANAGER_FRAME::kicadSettings() const
{
    KICAD_SETTINGS* ret = dynamic_cast<KICAD_SETTINGS*>( config() );
    wxASSERT( ret );
    return ret;
}


void KICAD_MANAGER_FRAME::PreloadAllLibraries()
{
    CallAfter(
            [this]()
            {
                if( IsClosing() || IsBeingDeleted() )
                    return;

                if( !Pgm().GetSettingsManager().IsProjectOpen() )
                    return;

                const bool hasSch     = !SchFileName().IsEmpty() && wxFileExists( SchFileName() );
                const bool schOpen    = ( Kiway().Player( FRAME_SCH, false ) != nullptr );
                const bool pcbOpen    = ( Kiway().Player( FRAME_PCB_EDITOR, false ) != nullptr );
                const bool hasPcb     = !PcbFileName().IsEmpty() && wxFileExists( PcbFileName() );

                // Scheme L1: under Lixteen workbench, do not eagerly load _eeschema/_pcbnew DLLs
                // or parse libraries when mounting a project with no editor opened yet; editors
                // load their libraries on demand the moment the user clicks a sheet or PCB.
                if( m_lixteenHost && !schOpen && !pcbOpen )
                    return;

                // On-demand preload: avoid eagerly loading _pcbnew.kiface (~40MB DLL + Python +
                // footprint libraries) when opening a schematic-first project. PCB libraries will
                // preload automatically once the user switches to PCB or opens a board-only project.
                // A parked editor is a live window, not an open document.
                // Do not cold-start an unrelated KIFACE when switching boards.
                if( m_lixteenHost )
                {
                    if( KIWAY_PLAYER* sch = Kiway().Player( FRAME_SCH, false );
                        sch && sch->HasLoadedProjectDocument() )
                    {
                        if( KIFACE* face = Kiway().KiFACE( KIWAY::FACE_SCH ) )
                            face->PreloadLibraries( &Kiway() );
                    }
                    if( KIWAY_PLAYER* pcb = Kiway().Player( FRAME_PCB_EDITOR, false );
                        pcb && pcb->HasLoadedProjectDocument() )
                    {
                        if( KIFACE* face = Kiway().KiFACE( KIWAY::FACE_PCB ) )
                            face->PreloadLibraries( &Kiway() );
                    }
                    return;
                }

                if( hasSch || schOpen )
                {
                    if( KIFACE* schface = Kiway().KiFACE( KIWAY::FACE_SCH ) )
                        schface->PreloadLibraries( &Kiway() );
                }

                if( pcbOpen || ( !hasSch && hasPcb ) )
                {
                    if( KIFACE* pcbface = Kiway().KiFACE( KIWAY::FACE_PCB ) )
                        pcbface->PreloadLibraries( &Kiway() );
                }
            } );
}


wxString KICAD_MANAGER_FRAME::GetCurrentFileName() const
{
    return GetProjectFileName();
}


const wxString KICAD_MANAGER_FRAME::GetProjectFileName() const
{
    return Pgm().GetSettingsManager().IsProjectOpen() ? Prj().GetProjectFullName()
                                                      : wxString( wxEmptyString );
}


const wxString KICAD_MANAGER_FRAME::SchFileName()
{
    wxFileName fn( GetProjectFileName() );

    fn.SetExt( FILEEXT::KiCadSchematicFileExtension );

    if( fn.FileExists() )
        return fn.GetFullPath();

    if( Pgm().GetSettingsManager().IsProjectOpen() )
    {
        const wxString prjPath = Prj().GetProjectPath();

        for( const TOP_LEVEL_SHEET_INFO& info : Prj().GetProjectFile().GetTopLevelSheets() )
        {
            if( info.filename.IsEmpty() )
                continue;

            wxFileName topFn( info.filename );

            if( !topFn.IsAbsolute() && !prjPath.IsEmpty() )
                topFn.MakeAbsolute( prjPath );

            if( topFn.FileExists() )
                return topFn.GetFullPath();
        }
    }

    return fn.GetFullPath();
}


const wxString KICAD_MANAGER_FRAME::SchLegacyFileName()
{
   wxFileName   fn( GetProjectFileName() );

   fn.SetExt( FILEEXT::LegacySchematicFileExtension );
   return fn.GetFullPath();
}


const wxString KICAD_MANAGER_FRAME::PcbFileName()
{
   wxFileName   fn( GetProjectFileName() );

   fn.SetExt( FILEEXT::PcbFileExtension );
   return fn.GetFullPath();
}


const wxString KICAD_MANAGER_FRAME::PcbLegacyFileName()
{
   wxFileName   fn( GetProjectFileName() );

   fn.SetExt( FILEEXT::LegacyPcbFileExtension );
   return fn.GetFullPath();
}


void KICAD_MANAGER_FRAME::ReCreateTreePrj()
{
    m_projectTreePane->ReCreateTreePrj();
}


const SEARCH_STACK& KICAD_MANAGER_FRAME::sys_search()
{
    return PgmTop().SysSearch();
}


wxString KICAD_MANAGER_FRAME::help_name()
{
    return PgmTop().GetHelpFileName();
}


void KICAD_MANAGER_FRAME::OnSize( wxSizeEvent& event )
{
    event.Skip();
    if( m_lixteenHost )
        m_lixteenHost->OnManagerFrameResized();
}


void KICAD_MANAGER_FRAME::DoWithAcceptedFiles()
{
    // All fileNames are now in m_AcceptedFiles vector.
    // Check if contains a project file name and load project.
    // If not, open files in dedicated app.
    for( const wxFileName& fileName : m_AcceptedFiles )
    {
        wxString ext = fileName.GetExt();

        if( ext == FILEEXT::ProjectFileExtension || ext == FILEEXT::LegacyProjectFileExtension )
        {
            wxString fn = fileName.GetFullPath();
            m_toolManager->RunAction<wxString*>( *m_acceptedExts.at( fileName.GetExt() ), &fn );

            return;
        }
    }

    // Then stock gerber files in gerberFiles and run action for other files.
    wxString gerberFiles;

    // Gerbview editor should be able to open Gerber and drill files
    for( const wxFileName& fileName : m_AcceptedFiles )
    {
        wxString ext = fileName.GetExt();

        if( ext == FILEEXT::GerberJobFileExtension
            || ext == FILEEXT::DrillFileExtension
            || FILEEXT::IsGerberFileExtension( ext ) )
        {
            gerberFiles += wxT( '\"' );
            gerberFiles += fileName.GetFullPath() + wxT( '\"' );
            gerberFiles = gerberFiles.Pad( 1 );
        }
        else
        {
            wxString fn = fileName.GetFullPath();
            m_toolManager->RunAction<wxString*>( *m_acceptedExts.at( fileName.GetExt() ), &fn );
        }
    }

    // Execute Gerbviewer
    if( !gerberFiles.IsEmpty() )
    {
        wxString fullEditorName = FindKicadFile( GERBVIEW_EXE );

        if( wxFileExists( fullEditorName ) )
        {
            wxString command = fullEditorName + " " + gerberFiles;
            m_toolManager->RunAction<wxString*>( *m_acceptedExts.at( FILEEXT::GerberFileExtension ), &command );
        }
    }
}


bool KICAD_MANAGER_FRAME::canCloseWindow( wxCloseEvent& aEvent )
{
    // If one or more nested modal or quasi-modal wxDialogs are currently running their own event
    // loops on the stack (e.g. Settings Center or AI notice when WM_CLOSE arrives via taskbar/IPC),
    // unwind ONLY the single innermost modal loop and re-post WM_CLOSE to the OS message queue
    // (NOT CallAfter, because wxEventLoopManual::DoRunLoop drains ProcessPendingEvents() BEFORE
    // checking m_shouldExit, whereas PostMessageW(WM_CLOSE) only dispatches in the outer loop
    // AFTER ShowModal() has completely returned and unwound its C++ stack frame).
    static bool  s_unwindingNestedModalForClose = false;
    DIALOG_SHIM* innermostQuasi                 = nullptr;
    wxDialog*    innermostModal                 = nullptr;
    for( wxWindowList::compatibility_iterator node = wxTopLevelWindows.GetLast(); node;
         node = node->GetPrevious() )
    {
        wxWindow* tlw = node->GetData();
        if( !tlw || tlw == this || tlw->IsBeingDeleted() )
            continue;

        if( DIALOG_SHIM* shim = dynamic_cast<DIALOG_SHIM*>( tlw ); shim && shim->IsQuasiModal() )
        {
            innermostQuasi = shim;
            break;
        }
        if( wxDialog* dlg = dynamic_cast<wxDialog*>( tlw ); dlg && dlg->IsModal() )
        {
            innermostModal = dlg;
            break;
        }
    }
    if( innermostQuasi || innermostModal )
    {
        s_unwindingNestedModalForClose = true;
        if( m_lixteenHost )
            m_lixteenHost->SetAppClosing( true );

        if( innermostQuasi )
            innermostQuasi->EndQuasiModal( wxID_CANCEL );
        else if( innermostModal )
            innermostModal->EndModal( wxID_CANCEL );

#ifdef __WXMSW__
        if( HWND hwnd = static_cast<HWND>( GetHWND() ) )
            ::PostMessageW( hwnd, WM_CLOSE, 0, 0 );
#else
        struct DeferredCloseRetryTimer : public wxTimer
        {
            wxWeakRef<KICAD_MANAGER_FRAME> target;
            bool                           force = false;

            void Notify() override
            {
                if( target && !target->IsBeingDeleted() && !target->m_isClosing )
                    target->Close( force );
            }
        };
        static DeferredCloseRetryTimer s_retryTimer;
        s_retryTimer.target = this;
        s_retryTimer.force  = !aEvent.CanVeto();
        s_retryTimer.StartOnce( 25 );
#endif
        return false;
    }

    if( s_unwindingNestedModalForClose )
    {
        s_unwindingNestedModalForClose = false;
        if( m_lixteenHost && !m_lixteenHost->IsPendingUpdateRestart() )
            m_lixteenHost->SetAppClosing( false );
    }

    if( m_lixteenHost && m_lixteenHost->IsPendingUpdateRestart() )
    {
        m_lixteenHost->SetAppClosing( true );
        m_lixteenHost->DetachEmbeddedChildWindowsForExit();
        m_lixteenHost->SaveResumeSessionSnapshot( false, true );
        m_lixteenHost->SetSplitMode( lixteen::wb::WorkbenchSplitMode::Single );
        m_lixteenHost->ClearAllParkedHotDocuments();
        Kiway().PlayersClose( true );
        aEvent.StopPropagation();
        return true;
    }

    if( m_lixteenHost )
        m_lixteenHost->SaveResumeSessionSnapshot( false, false );

    KICAD_SETTINGS* settings = kicadSettings();
    settings->m_OpenProjects = GetSettingsManager()->GetOpenProjects();

    for( size_t i = 0; i < m_notebook->GetPageCount(); i++ )
    {
        wxWindow* page = m_notebook->GetPage( i );

        if( PANEL_NOTEBOOK_BASE* panel = dynamic_cast<PANEL_NOTEBOOK_BASE*>( page ) )
        {
            if( !panel->GetCanClose() )
                return false;
        }
    }

    // Only prompt the unified Save Modified Documents dialog when closing the entire application.
    // All active and background-staged unsaved documents across all workspace projects are listed.
    if( m_lixteenHost )
    {
        if( !m_lixteenHost->ConfirmSaveModifiedDocumentsBeforeClose() )
        {
            if( aEvent.CanVeto() )
                aEvent.Veto();

            return false;
        }
    }

    // Mark app closing while CloseProject runs so CloseProject neither re-stages already-confirmed
    // dirty docs nor queues SwitchToWorkspaceProject() for a second open workspace project.
    bool hidEarlyForExit = false;
    if( m_lixteenHost )
    {
        m_lixteenHost->SetAppClosing( true );

        // All embedded schematic/PCB edits were already confirmed in ConfirmSaveModifiedDocumentsBeforeClose().
        // When no standalone non-embedded sub-editor is open to show its own prompt, detach any
        // embedded macOS child windows and hide the main window BEFORE tearing down large boards /
        // local history so closing feels instantaneous and never leaves orphaned child NSWindows.
        const bool hasStandaloneSubEditor =
                Kiway().Player( FRAME_FOOTPRINT_EDITOR, false ) != nullptr
                || Kiway().Player( FRAME_SCH_SYMBOL_EDITOR, false ) != nullptr
                || Kiway().Player( FRAME_PL_EDITOR, false ) != nullptr
                || Kiway().Player( FRAME_GERBER, false ) != nullptr
                || Kiway().Player( FRAME_SIMULATOR, false ) != nullptr
                || Kiway().Player( FRAME_CVPCB, false ) != nullptr;

        if( !hasStandaloneSubEditor )
        {
            m_lixteenHost->DetachEmbeddedChildWindowsForExit();
            hidEarlyForExit = true;
            Show( false );
#ifdef __WXMSW__
            if( HWND hwnd = static_cast<HWND>( GetHWND() ) )
                ::ShowWindow( hwnd, SW_HIDE );
#endif
        }
    }

    // CloseProject will close any open editors without re-prompting (already confirmed above).
    if( CloseProject( m_lixteenHost == nullptr ) )
    {
        if( m_lixteenHost )
            m_lixteenHost->CleanupSessionStagingDir();

        // Don't propagate event to frames which have already been closed
        aEvent.StopPropagation();

        return true;
    }
    else
    {
        if( m_lixteenHost )
            m_lixteenHost->SetAppClosing( false );

        if( hidEarlyForExit )
        {
            Show( true );
#ifdef __WXMSW__
            if( HWND hwnd = static_cast<HWND>( GetHWND() ) )
                ::ShowWindow( hwnd, SW_SHOW );
#endif
            if( m_lixteenHost )
                m_lixteenHost->SyncActiveTabLayout( true );
        }

        if( aEvent.CanVeto() )
            aEvent.Veto();

        return false;
    }
}


void KICAD_MANAGER_FRAME::doCloseWindow()
{
#ifdef _WINDOWS_
    // For some obscure reason, on Windows, when killing Kicad from the Windows task manager
    // if a editor frame (schematic, library, board editor or fp editor) is open and has
    // some edition to save, OnCloseWindow is run twice *at the same time*, creating race
    // conditions between OnCloseWindow() code.
    // Therefore I added (JPC) a ugly hack to discard the second call (unwanted) during
    // execution of the first call (only one call is right).
    // Note also if there is no change made in editors, this behavior does not happen.
    static std::atomic<unsigned int> lock_close_event( 0 );

    if( ++lock_close_event > 1 )    // Skip extra calls
    {
        return;
    }
#endif

    Pgm().m_Quitting = true;

    // Prepare workbench host before Destroy(): unbind wxTheApp hooks (avoiding WM_ACTIVATEAPP
    // use-after-free during ::DestroyWindow), stop timers, dismiss floating overlays, and
    // force-destroy any hidden/modeless top-level windows (Parts Studio, Help Center, tooltip
    // frames) so wxTopLevelWindowBase::IsLastBeforeExit() never vetoes main-loop exit.
    if( m_lixteenHost )
        m_lixteenHost->PrepareForWindowDestroy();

    if( m_projectTreePane )
        m_projectTreePane->Show( false );

    // Synchronously hide the main frame & dismiss its Windows taskbar entry right away.
    // wxTopLevelWindowBase::Destroy() intentionally skips Hide() when this is the last visible
    // top-level window, which otherwise keeps the window & taskbar icon alive during teardown.
    Show( false );
#ifdef __WXMSW__
    if( HWND hwnd = static_cast<HWND>( GetHWND() ) )
    {
        ::ShowWindow( hwnd, SW_HIDE );
    }
#endif

    Destroy();

    // Explicitly wake the event loop so wxAppBase::ProcessIdle() -> DeletePendingObjects()
    // runs immediately without waiting for another mouse/taskbar message.
    wxWakeUpIdle();
#ifdef __WXMSW__
    ::PostThreadMessageW( ::GetCurrentThreadId(), WM_NULL, 0, 0 );
#endif

#ifdef _WINDOWS_
    lock_close_event = 0;   // Reenable event management
#endif
}


void KICAD_MANAGER_FRAME::SaveOpenJobSetsToLocalSettings( bool aIsExplicitUserSave )
{
    PROJECT_LOCAL_SETTINGS& cfg = Prj().GetLocalSettings();

    if( !aIsExplicitUserSave && !cfg.ShouldAutoSave() )
        return;

    cfg.m_OpenJobSets.clear();

    for( size_t i = 0; i < m_notebook->GetPageCount(); i++ )
    {
        if( PANEL_JOBSET* jobset = dynamic_cast<PANEL_JOBSET*>( m_notebook->GetPage( i ) ) )
        {
            wxFileName jobsetFn( jobset->GetFilePath() );
            jobsetFn.MakeRelativeTo( Prj().GetProjectPath() );
            cfg.m_OpenJobSets.emplace_back( jobsetFn.GetFullPath() );
        }
    }

    cfg.SaveToFile( Prj().GetProjectPath() );
}


void KICAD_MANAGER_FRAME::OnExit( wxCommandEvent& event )
{
    // Menu/accelerator exit must honor Cancel in the unified save dialog,
    // just like the window close button.
    Close( false );
}


bool KICAD_MANAGER_FRAME::CloseProject( bool aSave )
{
    LIXTEEN_PERF_SCOPE perf( "project.close" );
    m_openSavedWindows          = false;
    m_lixteenAutoOpenNewProject = false;

    const bool isSwitching = ( m_lixteenHost && m_lixteenHost->IsProjectSwitchInProgress() );
    const bool appClosing  = m_isClosing || Pgm().m_Quitting
                             || ( m_lixteenHost && m_lixteenHost->IsAppClosing() );

    // Return the reparented live player while the notebook, tabs and AUI panes
    // are all alive. This also covers project switching and a vetoed close.
    if( m_lixteenHost && m_lixteenHost->GetSplitMode() != lixteen::wb::WorkbenchSplitMode::Single )
        m_lixteenHost->SetSplitMode( lixteen::wb::WorkbenchSplitMode::Single );

    // Quiesce background Git workers, timers, and file watchers on the project tree BEFORE
    // touching editor frames or unloading PROJECT, preventing concurrent off-thread Prj() access.
    if( m_projectTreePane )
        m_projectTreePane->PrepareForProjectSwitch();

    // Under Lixteen workbench, never show save prompts during project switch or single-project close;
    // silently stage dirty editors into private session storage so the user can switch seamlessly
    // and decide save/discard once in the unified exit dialog when closing the software.
    if( m_lixteenHost && m_active_project && !appClosing )
    {
        m_lixteenHost->StageActiveProjectModifiedDocuments();
        perf.Mark( "snapshot" );
    }

    const wxString closedProjectFile = m_active_project ? Prj().GetProjectFullName() : wxString();

    if( appClosing && m_lixteenHost )
    {
        // Release all cross-KIFACE parked document bundles BEFORE PlayersClose / OnKiwayEnd.
        m_lixteenHost->ClearAllParkedHotDocuments();
    }

    const bool keepReusableEditorsAlive =
            ( m_lixteenHost != nullptr && !appClosing
              && ( isSwitching || m_lixteenHost->WorkspaceProjects().size() >= 2 ) );

    if( keepReusableEditorsAlive )
    {
        for( FRAME_T transientFt : { FRAME_SIMULATOR, FRAME_CVPCB, FRAME_CVPCB_DISPLAY } )
        {
            if( Kiway().Player( transientFt, false ) )
                Kiway().PlayerClose( transientFt, true );
        }

        if( isSwitching )
        {
            m_lixteenHost->ParkActiveProjectDocumentsForSwitch();
            perf.Mark( "park" );
        }
        else
        {
            if( !closedProjectFile.IsEmpty() )
            {
                m_lixteenHost->EvictParkedHotDocumentsForProject(
                        std::filesystem::path( closedProjectFile.wc_str() ) );
            }
            for( FRAME_T reusableFt : { FRAME_PCB_EDITOR, FRAME_SCH } )
            {
                if( KIWAY_PLAYER* pl = Kiway().Player( reusableFt, false ) )
                    pl->LixteenEnterEmptyStandby();
            }
        }
    }
    else
    {
        if( m_lixteenHost )
        {
            if( appClosing )
            {
                m_lixteenHost->ClearAllParkedHotDocuments();
            }
            else if( !closedProjectFile.IsEmpty() )
            {
                m_lixteenHost->EvictParkedHotDocumentsForProject(
                        std::filesystem::path( closedProjectFile.wc_str() ) );
            }
        }
        if( appClosing && m_lixteenHost )
        {
            // Close non-embedded standalone editors first so unsaved standalone editors
            // (Symbol/Footprint/Drawing Sheet/Simulator) can still prompt normally.
            for( unsigned i = 0; i < KIWAY_PLAYER_COUNT; ++i )
            {
                const FRAME_T ft = FRAME_T( i );
                if( m_lixteenHost->ShouldEmbedFrame( ft ) )
                    continue;
                if( !Kiway().PlayerClose( ft, false ) )
                    return false;
            }
            // Embedded SCH/PCB save/discard decisions were already confirmed and committed in
            // ConfirmSaveModifiedDocumentsBeforeClose(); detach macOS child windows and
            // force-close them so they can never veto exit or pop a hidden prompt.
            m_lixteenHost->DetachEmbeddedChildWindowsForExit();
            for( unsigned i = 0; i < KIWAY_PLAYER_COUNT; ++i )
            {
                const FRAME_T ft = FRAME_T( i );
                if( !m_lixteenHost->ShouldEmbedFrame( ft ) )
                    continue;
                (void) Kiway().PlayerClose( ft, true );
            }
        }
        else if( !Kiway().PlayersClose( false ) )
        {
            return false;
        }
    }

    // Abort and synchronously join any in-progress background preload workers, since they touch
    // adapters owned by the outgoing PROJECT. Pass doLoad=false so closing never cold-loads an
    // unused KIFACE DLL just to cancel preload.
    if( KIFACE* schface = Kiway().KiFACE( KIWAY::FACE_SCH, false ) )
        schface->CancelPreload( true );

    if( KIFACE* pcbface = Kiway().KiFACE( KIWAY::FACE_PCB, false ) )
        pcbface->CancelPreload( true );

    Pgm().CancelPreloadDesignBlockLibraries( true );
    Pgm().GetLibraryManager().AbortAsyncLoads();
    perf.Mark( "stop_background" );

    // Save the project file for the currently loaded project.
    if( m_active_project )
    {
        SETTINGS_MANAGER& mgr = Pgm().GetSettingsManager();

        if( Prj().GetLocalSettings().ShouldAutoSave() && Prj().GetProjectFile().ShouldAutoSave() )
        {
            mgr.TriggerBackupIfNeeded( NULL_REPORTER::GetInstance() );

            if( aSave )
                mgr.SaveProject();
        }

        // Ensure the Last_Save tag is at HEAD before closing. This handles the case where
        // autosave commits were made after the last explicit save - without this, the next
        // project load would offer to restore the autosave state, which is incorrect after
        // a clean close.
        wxString projPath = Prj().GetProjectPath();

        // Wait for any in-flight autosave so the HEAD check below isn't racing it.
        Kiway().LocalHistory().WaitForPendingSave();
        perf.Mark( "wait_save" );

        if( Pgm().GetCommonSettings()->AutosaveUsesLocalHistory()
                && !projPath.IsEmpty() && Kiway().LocalHistory().HistoryExists( projPath ) )
        {
            if( Kiway().LocalHistory().HeadNewerThanLastSave( projPath ) )
            {
                // Tag unconditionally: even on no-op snapshots Last_Save must anchor at HEAD.
                Kiway().LocalHistory().CommitFullProjectSnapshot( projPath, wxS( "Close" ) );
                Kiway().LocalHistory().TagSave( projPath, wxS( "project" ) );
            }
        }

        // The editors clean up autosaves for sheets actually dirtied in their session.
        // Anything still on disk here was deferred by the user in the recovery dialog
        // and must survive so the dialog can offer it again on the next open.

        m_active_project = false;
        // Enforce local history size limit (if enabled) once all pending saves/backups are done.
        if( Pgm().GetCommonSettings()
                && Pgm().GetCommonSettings()->AutosaveUsesLocalHistory() )
        {
            unsigned long long int limit = Pgm().GetCommonSettings()->m_Backup.limit_total_size;

            if( limit > 0 )
            {
                if( appClosing )
                {
                    // Never flash a stray modal progress dialog over an already-hidden exiting frame.
                    Kiway().LocalHistory().EnforceSizeLimit( Prj().GetProjectPath(), (size_t) limit, nullptr );
                }
                else if( LixteenHasBottomLoadStatusSink() )
                {
                    LIXTEEN_BOTTOM_PROGRESS_REPORTER reporter(
                            this, wxString::FromUTF8( "历史快照" ), 3, false, false );
                    Kiway().LocalHistory().EnforceSizeLimit( Prj().GetProjectPath(), (size_t) limit, &reporter );
                }
                else
                {
                    WX_PROGRESS_REPORTER reporter( this, _( "Local History" ), 3, PR_NO_ABORT );
                    Kiway().LocalHistory().EnforceSizeLimit( Prj().GetProjectPath(), (size_t) limit, &reporter );
                }
            }
        }

        // Unregister the project saver before unloading the project to prevent
        // dangling references
        Kiway().LocalHistory().UnregisterSaver( &Prj() );

        mgr.UnloadProject( &Prj() );
        perf.Mark( "unload" );
    }

    SetStatusText( "" );

    // Traverse pages in reverse order so deleting them doesn't mess up our iterator.
    for( int i = (int) m_notebook->GetPageCount() - 1; i >= 0; i-- )
    {
        wxWindow* page = m_notebook->GetPage( i );

        if( PANEL_NOTEBOOK_BASE* panel = dynamic_cast<PANEL_NOTEBOOK_BASE*>( page ) )
        {
            if( panel->GetProjectTied() && dynamic_cast<PANEL_JOBSET*>( page ) != nullptr )
                m_notebook->DeletePage( i );
        }
    }

    if( !isSwitching )
        m_projectTreePane->EmptyTreePrj();
    HideTabsIfNeeded();

    if( m_lixteenHost )
    {
        m_lixteenHost->ClearProjectDiagnostics();

        if( !m_lixteenHost->IsProjectSwitchInProgress() && !closedProjectFile.IsEmpty() )
        {
            const bool autoActivateNext = !appClosing;
            m_lixteenHost->OnActiveProjectClosed(
                    std::filesystem::path( closedProjectFile.wc_str() ), autoActivateNext );
        }
    }

    return true;
}


void KICAD_MANAGER_FRAME::OpenJobsFile( const wxFileName& aFileName, bool aCreate, bool aResaveProjectPreferences )
{
    for( size_t i = 0; i < m_notebook->GetPageCount(); i++ )
    {
        if( PANEL_JOBSET* panel = dynamic_cast<PANEL_JOBSET*>( m_notebook->GetPage( i ) ) )
        {
            if( aFileName.GetFullPath() == panel->GetFilePath() )
            {
                m_notebook->SetSelection( i );
                return;
            }
        }
    }

    try
    {
        std::unique_ptr<JOBSET> jobsFile = std::make_unique<JOBSET>( aFileName.GetFullPath().ToStdString() );

        jobsFile->LoadFromFile();

        if( aCreate && !aFileName.FileExists() )
        {
            JOBSET_DESTINATION* dest = jobsFile->AddNewDestination( JOBSET_DESTINATION_T::FOLDER );
            dest->m_outputHandler->SetOutputPath( aFileName.GetName() );
            jobsFile->SaveToFile( wxEmptyString, true );
        }

        PANEL_JOBSET* jobPanel = new PANEL_JOBSET( m_notebook, this, std::move( jobsFile ) );
        jobPanel->SetProjectTied( true );
        jobPanel->SetClosable( true );
        const bool selectJobTab = !( m_lixteenHost && m_lixteenHost->IsProjectSwitchInProgress() );
        m_notebook->AddPage( jobPanel, aFileName.GetFullName(), selectJobTab );
        HideTabsIfNeeded();

        if( aResaveProjectPreferences )
            SaveOpenJobSetsToLocalSettings();
    }
    catch( ... )
    {
        DisplayErrorMessage( this, _( "Error opening jobs file" ) );
    }
}


bool KICAD_MANAGER_FRAME::LoadProject( const wxFileName& aProjectFileName )
{
    LIXTEEN_PERF_SCOPE perf( "project.load" );
    // The project file should be valid by the time we get here or something has gone wrong.
    if( !aProjectFileName.Exists() )
        return false;

    wxString fullPath = aProjectFileName.GetFullPath();

    // Check if a lock file already exists BEFORE we try to acquire it. We only want to warn
    // the user if the lock file pre-existed, not if we're about to create it ourselves.
    // The actual lock acquisition happens in SETTINGS_MANAGER::LoadProject().
    wxFileName lockFn( fullPath );
    lockFn.SetName( FILEEXT::LockFilePrefix + lockFn.GetName() );
    lockFn.SetExt( lockFn.GetExt() + wxS( "." ) + FILEEXT::LockFileExtension );
    bool lockFilePreExisted = lockFn.FileExists();

    bool lockOverrideGranted = false;

    if( lockFilePreExisted )
    {
        // A lock file exists. Create a LOCKFILE to read who owns it and decide what to do.
        LOCKFILE lockFile( fullPath );

        if( !lockFile.Valid() && lockFile.IsLockedByMe() )
        {
            // If we cannot acquire the lock but we appear to be the one who locked it, check to
            // see if there is another KiCad instance running. If not, then we can override the
            // lock. This could happen if KiCad crashed or was interrupted.
            if( !Pgm().SingleInstance()->IsAnotherRunning() )
                lockFile.OverrideLock();
        }

        if( !lockFile.Valid() )
        {
            wxString msg;
            msg.Printf( _( "Project '%s' is already open by '%s' at '%s'." ),
                        fullPath,
                        lockFile.GetUsername(),
                        lockFile.GetHostname() );

            if( !AskOverrideLock( this, msg ) )
                return false;  // User clicked Cancel - abort project loading entirely

            lockFile.OverrideLock();
            lockOverrideGranted = true;
        }

        // The LOCKFILE goes out of scope here and releases/removes the lock file.
        // SETTINGS_MANAGER::LoadProject() will create the actual persistent lock.
    }

    // Any open KIFACE's must be closed if they are not part of the new project.
    // Under Lixteen workbench, stage unsaved edits silently so switching projects never prompts
    // and never loses edits or prematurely overwrites real disk files.
    const bool wasOuterProjectSwitch =
            ( m_lixteenHost && m_lixteenHost->IsProjectSwitchInProgress() );
    if( m_lixteenHost )
    {
        m_lixteenHost->SnapshotActiveWorkspaceProject();
        // CloseProject stages dirty documents before detaching the editors.
        m_lixteenHost->SetProjectSwitchInProgress( true );
    }

    if( !CloseProject( m_lixteenHost == nullptr ) )
    {
        if( m_lixteenHost )
            m_lixteenHost->SetProjectSwitchInProgress( false );

        return false;
    }

    m_active_project = true;
    perf.Mark( "previous_closed" );

    // NB: when loading a legacy project SETTINGS_MANAGER::LoadProject() will convert it to
    // current extension. Be very careful with aProjectFileName vs. Prj().GetProjectPath()
    // from here on out.

    Pgm().GetSettingsManager().LoadProject( fullPath );
    perf.Mark( "settings" );

    // Propagate lock override decision to the loaded project
    if( lockOverrideGranted )
        Prj().SetLockOverrideGranted( true );

    if( !m_lixteenHost )
        LoadWindowState( aProjectFileName.GetFullName() );

    if( aProjectFileName.IsDirWritable() )
        SetMruPath( Prj().GetProjectPath() );

    if( !( m_lixteenHost && m_lixteenHost->IsProjectSwitchInProgress() )
            && Pgm().GetCommonSettings()->AutosaveUsesLocalHistory()
            && Kiway().LocalHistory().HeadNewerThanLastSave( Prj().GetProjectPath() ) )
    {
        wxString head = Kiway().LocalHistory().GetHeadHash( Prj().GetProjectPath() );

        KICAD_MESSAGE_DIALOG dlg( this, _( "KiCad found unsaved changes from your last session that are newer than "
                                           "the saved project files." ),
                                  _( "Recover Unsaved Changes" ), wxYES_NO | wxICON_QUESTION );

        dlg.SetExtendedMessage( _( "This can happen if your previous session ended unexpectedly.\n\n"
                                   "Choose 'Restore' to recover those changes, or 'Discard' to keep the "
                                   "currently saved files." ) );

        dlg.SetYesNoLabels( _( "Restore" ), _( "Discard" ) );

        if( dlg.ShowModal() == wxID_YES )
        {
            // The dialog above is the confirmation, skip RestoreCommit's own prompt.
            Kiway().LocalHistory().RestoreCommit( Prj().GetProjectPath(), head, this, false );
        }
        else
        {
            // User declined; commit on-disk state and tag unconditionally so Last_Save anchors
            // at HEAD even if no new commit was needed.
            Kiway().LocalHistory().CommitFullProjectSnapshot( Prj().GetProjectPath(), wxS( "Declined restore" ) );
            Kiway().LocalHistory().TagSave( Prj().GetProjectPath(), wxS( "project" ) );
        }
    }

    // Save history & window state to disk now (defer during hot Lixteen project switches to avoid blocking switch latency).
    if( !wasOuterProjectSwitch )
    {
        KICAD_SETTINGS* settings = kicadSettings();
        SaveSettings( settings );
        settings->SaveToFile( Pgm().GetSettingsManager().GetPathForSettingsFile( settings ) );
    }

    if( m_lixteenHost )
    {
        m_lixteenHost->RegisterOrActivateWorkspaceProject(
                std::filesystem::path( Prj().GetProjectFullName().wc_str() ) );
        m_lixteenHost->SetProjectSwitchInProgress( false );
    }

    m_projectTreePane->ReCreateTreePrj();
    perf.Mark( "tree" );
    if( !m_lixteenHost || HistoryPanelShown() )
        m_historyPane->RefreshHistory( Prj().GetProjectPath() );

    for( const wxString& jobset : Prj().GetLocalSettings().m_OpenJobSets )
    {
        wxFileName jobsetFn( jobset );
        jobsetFn.MakeAbsolute( Prj().GetProjectPath() );

        if( jobsetFn.Exists() )
            OpenJobsFile( jobsetFn.GetFullPath(), false, false );
    }

    // Always start with the apps page (skip during outer Lixteen project switch to avoid Welcome flash)
    if( !wasOuterProjectSwitch )
    {
        m_notebook->SetSelection( 0 );
        if( m_lixteenHost )
            m_lixteenHost->FlushUiBeforeBlockingLoad();
    }

    // Rebuild the list of watched paths.
    // however this is possible only when the main loop event handler is running,
    // so we use it to run the rebuild function.
    wxCommandEvent cmd( wxEVT_COMMAND_MENU_SELECTED, ID_INIT_WATCHED_PATHS );

    wxPostEvent( this, cmd );

    PrintPrjInfo();

    if( !wasOuterProjectSwitch )
    {
        KIPLATFORM::APP::RegisterApplicationRestart( aProjectFileName.GetFullPath() );
        KIPLATFORM::ENV::AddToRecentDocs( aProjectFileName.GetFullPath() );
    }
    // Scheme L1: opening an existing project mounts it cleanly in the Project Tree without
    // eagerly auto-opening all schematics or the PCB editor.
    m_lixteenAutoOpenNewProject = false;
    m_openSavedWindows          = ( m_lixteenHost == nullptr );

    // Now that we have a new project, trigger a library preload, which will load in any
    // project-specific symbol and footprint libraries into the manager
    PreloadAllLibraries();
    return true;
}


void KICAD_MANAGER_FRAME::CreateNewProject( const wxFileName& aProjectFileName, bool aCreateStubFiles )
{
    wxCHECK_RET( aProjectFileName.DirExists() && aProjectFileName.IsDirWritable(),
                 "Project folder must exist and be writable to create a new project." );

    // If the project is legacy, convert it
    if( !aProjectFileName.FileExists() )
    {
        wxFileName legacyPro( aProjectFileName );
        legacyPro.SetExt( FILEEXT::LegacyProjectFileExtension );

        if( legacyPro.FileExists() )
        {
            GetSettingsManager()->LoadProject( legacyPro.GetFullPath() );
            GetSettingsManager()->SaveProject();

            wxRemoveFile( legacyPro.GetFullPath() );
        }
        else
        {
            // Copy template project file from template folder.
            wxString srcFileName = sys_search().FindValidPath( "kicad.kicad_pro" );

            wxFileName destFileName( aProjectFileName );
            destFileName.SetExt( FILEEXT::ProjectFileExtension );

            // Create a minimal project file if the template project file could not be copied
            if( !wxFileName::FileExists( srcFileName )
                || !wxCopyFile( srcFileName, destFileName.GetFullPath() ) )
            {
                wxFFile file( destFileName.GetFullPath(), "wb" );

                if( file.IsOpened() )
                {
                    file.Write( wxString::Format(
                            wxS( "{\n  \"meta\": {\n    \"filename\": \"%s\",\n    \"version\": 3\n  }\n}\n" ),
                            destFileName.GetFullName() ) );
                }

                // wxFFile dtor will close the file
            }
        }
    }

    // Create a "stub" for a schematic root sheet and a board if requested.
    // It will avoid messages from the schematic editor or the board editor to create a new file
    // And forces the user to create main files under the right name for the project manager
    if( aCreateStubFiles )
    {
        wxFileName fn( aProjectFileName.GetFullPath() );
        fn.SetExt( FILEEXT::KiCadSchematicFileExtension );

        // If a <project>.kicad_sch file does not exist, create a "stub" file ( minimal schematic
        // file ).
        if( !fn.FileExists() )
        {
            wxFFile file( fn.GetFullPath(), "wb" );

            if( file.IsOpened() )
            {
                file.Write( wxString::Format( "(kicad_sch\n"
                                              "\t(version %d)\n"
                                              "\t(generator \"eeschema\")\n"
                                              "\t(generator_version \"%s\")\n"
                                              "\t(uuid %s)\n"
                                              "\t(paper \"A4\")\n"
                                              "\t(lib_symbols)\n"
                                              "\t(sheet_instances\n"
                                              "\t\t(path \"/\"\n"
                                              "\t\t\t(page \"1\")\n"
                                              "\t\t)\n"
                                              "\t)\n"
                                              "\t(embedded_fonts no)\n"
                                              ")",
                                              SEXPR_SCHEMATIC_FILE_VERSION,
                                              GetMajorMinorVersion(),
                                              KIID().AsString() ) );
            }

            // wxFFile dtor will close the file
        }

        // If a <project>.kicad_pcb or <project>.brd file does not exist,
        // create a .kicad_pcb "stub" file
        fn.SetExt( FILEEXT::KiCadPcbFileExtension );
        wxFileName leg_fn( fn );
        leg_fn.SetExt( FILEEXT::LegacyPcbFileExtension );

        if( !fn.FileExists() && !leg_fn.FileExists() )
        {
            wxFFile file( fn.GetFullPath(), "wb" );

            if( file.IsOpened() )
            {
                // Create a small dummy file as a stub for pcbnew:
                file.Write( wxString::Format( "(kicad_pcb (version %d) (generator \"pcbnew\") (generator_version \"%s\")\n)",
                                              SEXPR_BOARD_FILE_VERSION, GetMajorMinorVersion() ) );
            }

            // wxFFile dtor will close the file
        }
    }

    // Save history & window state to disk now.  Don't wait around for a crash.
    KICAD_SETTINGS* settings = kicadSettings();
    SaveSettings( settings );
    settings->SaveToFile( Pgm().GetSettingsManager().GetPathForSettingsFile( settings ) );

    m_lixteenAutoOpenNewProject = true;
    m_openSavedWindows          = true;
}


void KICAD_MANAGER_FRAME::OnOpenFileInTextEditor( wxCommandEvent& event )
{
    // show all files in file dialog (in Kicad all files are editable texts):
    wxString wildcard = FILEEXT::AllFilesWildcard();

    wxString default_dir = Prj().GetProjectPath();

    wxFileDialog dlg( this, _( "Edit File in Text Editor" ), default_dir,  wxEmptyString, wildcard,
                      wxFD_OPEN );

    KIPLATFORM::UI::AllowNetworkFileSystems( &dlg );

    if( dlg.ShowModal() == wxID_CANCEL )
        return;

    wxString filename = dlg.GetPath();

    if( !dlg.GetPath().IsEmpty() && !Pgm().GetTextEditor().IsEmpty() )
        m_toolManager->RunAction<wxString*>( KICAD_MANAGER_ACTIONS::openTextEditor, &filename );
}


void KICAD_MANAGER_FRAME::OnEditAdvancedCfg( wxCommandEvent& WXUNUSED( event ) )
{
    DIALOG_EDIT_CFG dlg( this );
    dlg.ShowModal();
}


void KICAD_MANAGER_FRAME::RefreshProjectTree()
{
    m_projectTreePane->ReCreateTreePrj();
}


void KICAD_MANAGER_FRAME::ShowChangedLanguage()
{
    // call my base class
    EDA_BASE_FRAME::ShowChangedLanguage();

    // tooltips in toolbars
    RecreateToolbars();
    if( m_launcher )
    {
        m_launcher->CreateLaunchers();

        // update captions
        int pageId = m_notebook->FindPage( m_launcher );

        if( pageId != wxNOT_FOUND )
            m_notebook->SetPageText( pageId, EDITORS_CAPTION );
    }
    if( m_lixteenHost )
    {
        m_lixteenHost->RefreshWelcomePanel();
    }

    SyncLeftDockCaption();
    m_auimgr.Update();

    m_projectTreePane->FileWatcherReset();

    PrintPrjInfo();
}


void KICAD_MANAGER_FRAME::CommonSettingsChanged( int aFlags )
{
    EDA_BASE_FRAME::CommonSettingsChanged( aFlags );

    if( m_pcm && ( aFlags & ENVVARS_CHANGED ) )
        m_pcm->ReadEnvVar();

    COMMON_SETTINGS* settings = Pgm().GetCommonSettings();

    if( m_lastToolbarIconSize == 0
        || m_lastToolbarIconSize != settings->m_Appearance.toolbar_icon_size )
    {
        onToolbarSizeChanged();
        m_lastToolbarIconSize = settings->m_Appearance.toolbar_icon_size;
    }

    m_projectTreePane->ReCreateTreePrj();
}


void KICAD_MANAGER_FRAME::ProjectChanged()
{
    wxString file = GetProjectFileName();

    // empty file string means no project loaded
    if( !Prj().IsNullProject() &&
        Prj().GetProjectLock() == nullptr )
    {
        LOCKFILE lockFile( file );

        if( !lockFile.Valid() && lockFile.IsLockedByMe() )
        {
            // If we cannot acquire the lock but we appear to be the one who
            // locked it, check to see if there is another KiCad instance running.
            // If there is not, then we can override the lock.  This could happen if
            // KiCad crashed or was interrupted
            if( !Pgm().SingleInstance()->IsAnotherRunning() )
            {
                lockFile.OverrideLock();
            }
        }

        if( !lockFile.Valid() )
        {
            wxString msg;
            msg.Printf( _( "Project '%s' is already open by '%s' at '%s'." ),
                        file,
                        lockFile.GetUsername(),
                        lockFile.GetHostname() );

            if( AskOverrideLock( this, msg ) )
            {
                lockFile.OverrideLock();
            }
        }

        Prj().SetReadOnly( !lockFile.Valid() || Prj().GetProjectFile().IsReadOnly() );
        Prj().SetProjectLock( new LOCKFILE( std::move( lockFile ) ) );
    }

    wxString title;

    if( !file.IsEmpty() )
    {
        wxFileName fn( file );

        title = fn.GetName();

        if( Prj().IsReadOnly() )
            title += wxS( " " ) + _( "[Read Only]" );
    }
    else
    {
        title = _( "[no project loaded]" );
    }

    if( ADVANCED_CFG::GetCfg().m_HideVersionFromTitle )
        title += wxT( " \u2014 " ) + wxString( wxS( "KiCad" ) );
    else
        title += wxT( " \u2014 " ) + wxString( wxS( "KiCad " ) ) + GetMajorMinorVersion();

    SetTitle( title );

    // Register project file saver. Ensures project file participates in
    // autosave history commits without affecting dirty state.
    Kiway().LocalHistory().RegisterSaver( &Prj(),
            [this]( const wxString& aProjectPath, std::vector<HISTORY_FILE_DATA>& aFileData )
            {
                Prj().SaveToHistory( aProjectPath, aFileData );
            },
            Prj().GetHistoryLifetimeToken() );
}


void KICAD_MANAGER_FRAME::LoadSettings( APP_SETTINGS_BASE* aCfg )
{
    EDA_BASE_FRAME::LoadSettings( aCfg );

    auto settings = dynamic_cast<KICAD_SETTINGS*>( aCfg );

    wxCHECK( settings, /*void*/ );

    m_leftWinWidth = settings->m_LeftWinWidth;
    m_showHistoryPanel = settings->m_ShowHistoryPanel;
}


void KICAD_MANAGER_FRAME::SaveSettings( APP_SETTINGS_BASE* aCfg )
{
    EDA_BASE_FRAME::SaveSettings( aCfg );

    KICAD_SETTINGS* settings = dynamic_cast<KICAD_SETTINGS*>( aCfg );

    wxCHECK( settings, /*void*/ );

    settings->m_LeftWinWidth = m_lixteenLeftDockHost ? m_lixteenLeftDockHost->GetSize().x
                                                     : m_projectTreePane->GetSize().x;
    settings->m_ShowHistoryPanel = m_historyPane && m_auimgr.GetPane( m_historyPane ).IsShown();

    if( !m_isClosing )
        settings->m_OpenProjects = GetSettingsManager()->GetOpenProjects();

    if( m_lixteenHost && !m_isClosing )
        m_lixteenHost->FlushAuiLayoutPersistence();
}


void KICAD_MANAGER_FRAME::PrintPrjInfo()
{
    wxString status = wxString::Format( _( "Project: %s" ), Prj().GetProjectFullName() );
    SetStatusText( status, 0 );
}


bool KICAD_MANAGER_FRAME::IsProjectActive()
{
    return m_active_project;
}


void KICAD_MANAGER_FRAME::OnIdle( wxIdleEvent& aEvent )
{
    if( m_lixteenHost )
        m_lixteenHost->OnManagerIdle();

    /**
     * We start loading the saved previously open windows on idle to avoid locking up the GUI
     * earlier in project loading. This gives us the visual effect of a opened KiCad project but
     * with a "busy" progress reporter
     */
    if( !m_openSavedWindows )
        return;

    m_openSavedWindows = false;

    if( !m_lixteenHost && Pgm().GetCommonSettings()->m_Session.remember_open_files )
    {
        int previousOpenCount = std::count_if( Prj().GetLocalSettings().m_files.begin(),
                                               Prj().GetLocalSettings().m_files.end(),
                [&]( const PROJECT_FILE_STATE& f )
                {
                    return !f.fileName.EndsWith( FILEEXT::ProjectFileExtension ) && f.open;
                } );

        if( previousOpenCount > 0 )
        {
            APP_PROGRESS_DIALOG progressReporter( _( "Restoring session" ), wxEmptyString, previousOpenCount, this );

            // We don't currently support opening more than one view per file
            std::set<wxString> openedFiles;

            int i = 0;

            for( const PROJECT_FILE_STATE& file : Prj().GetLocalSettings().m_files )
            {
                if( file.open && !openedFiles.count( file.fileName ) )
                {
                    progressReporter.Update( i++, wxString::Format( _( "Restoring '%s'" ), file.fileName ) );

                    openedFiles.insert( file.fileName );
                    wxFileName fn( file.fileName );

                    if( fn.GetExt() == FILEEXT::LegacySchematicFileExtension
                        || fn.GetExt() == FILEEXT::KiCadSchematicFileExtension )
                    {
                        GetToolManager()->RunAction( KICAD_MANAGER_ACTIONS::editSchematic );
                    }
                    else if( fn.GetExt() == FILEEXT::LegacyPcbFileExtension
                             || fn.GetExt() == FILEEXT::KiCadPcbFileExtension )
                    {
                        GetToolManager()->RunAction( KICAD_MANAGER_ACTIONS::editPCB );
                    }
                }

                wxYield();
            }
        }
    }

    // clear file states regardless if we opened windows or not due to setting
    Prj().GetLocalSettings().ClearFileState();

    // Scheme L1: only auto-open the initial blank schematic when creating a brand-new project;
    // opening an existing project leaves editors unopened until the user clicks a sheet or PCB.
    if( m_active_project && m_lixteenHost )
    {
        const bool shouldAutoOpenNew = m_lixteenAutoOpenNewProject;
        m_lixteenAutoOpenNewProject  = false;

        if( shouldAutoOpenNew )
        {
            const bool hasSch = wxFileExists( SchFileName() ) || wxFileExists( SchLegacyFileName() );
            const bool hasPcb = wxFileExists( PcbFileName() ) || wxFileExists( PcbLegacyFileName() );

            if( !Kiway().Player( FRAME_SCH, false ) && !Kiway().Player( FRAME_PCB_EDITOR, false ) )
            {
                if( hasSch )
                    GetToolManager()->RunAction( KICAD_MANAGER_ACTIONS::editSchematic );
                else if( hasPcb )
                    GetToolManager()->RunAction( KICAD_MANAGER_ACTIONS::editPCB );
            }

            if( KIWAY_PLAYER* sch = Kiway().Player( FRAME_SCH, false ) )
                sch->Raise();
            else if( KIWAY_PLAYER* pcb = Kiway().Player( FRAME_PCB_EDITOR, false ) )
                pcb->Raise();
        }

        m_lixteenHost->SyncWorkbenchTitle();
        m_lixteenHost->SyncToolbarChromeState();
    }

    // After restore from history, mark open editors as dirty so user is prompted to save
    if( m_restoredFromHistory )
    {
        m_restoredFromHistory = false;

        // Mark schematic editor as dirty if open
        if( KIWAY_PLAYER* schFrame = Kiway().Player( FRAME_SCH, false ) )
            schFrame->OnModify();

        // Mark PCB editor as dirty if open
        if( KIWAY_PLAYER* pcbFrame = Kiway().Player( FRAME_PCB_EDITOR, false ) )
            pcbFrame->OnModify();
    }

    KICAD_SETTINGS* settings = kicadSettings();

    if( KIPLATFORM::POLICY::GetPolicyBool( POLICY_KEY_PCM ) != KIPLATFORM::POLICY::PBOOL::DISABLED
        && settings->m_PcmUpdateCheck )
    {
        if( !m_pcm )
            CreatePCM();

        m_pcm->RunBackgroundUpdate();
    }

#ifdef KICAD_UPDATE_CHECK
    if( !m_updateManager && settings->m_KiCadUpdateCheck )
    {
        m_updateManager = std::make_unique<UPDATE_MANAGER>();
        m_updateManager->CheckForUpdate( this );
    }
#endif

#ifdef __WXMAC__
    // This little diddy is needed to get the window put into the Mac dock icon's context menu.
    Raise();
#endif
}


void KICAD_MANAGER_FRAME::SetPcmButton( BITMAP_BUTTON* aButton )
{
    m_pcmButton = aButton;

    updatePcmButtonBadge();
}


void KICAD_MANAGER_FRAME::updatePcmButtonBadge()
{
    if( m_pcmButton )
    {
        if( m_pcmUpdateCount > 0 )
        {
            m_pcmButton->SetShowBadge( true );
            m_pcmButton->SetBadgeText( wxString::Format( "%d", m_pcmUpdateCount ) );
        }
        else
        {
            m_pcmButton->SetShowBadge( false );
        }

        m_pcmButton->Refresh();
    }
}


void KICAD_MANAGER_FRAME::onToolbarSizeChanged()
{
    if( m_tbLeft )
    {
        m_auimgr.DetachPane( m_tbLeft );
        delete m_tbLeft;
        m_tbLeft = nullptr;
        RecreateToolbars();
        if( m_tbLeft )
            m_tbLeft->Hide();
    }

    m_auimgr.Update();
}


void KICAD_MANAGER_FRAME::ToggleMessagesPane()
{
    if( m_lixteenHost )
    {
        m_lixteenHost->ToggleMessagesPane();
        return;
    }

    if( !m_lixteenMessagesPane )
        return;

    wxAuiPaneInfo& pane = m_auimgr.GetPane( m_lixteenMessagesPane );
    if( pane.IsOk() )
    {
        pane.Show( !pane.IsShown() );
        m_auimgr.Update();
    }
}


bool KICAD_MANAGER_FRAME::MessagesPaneShown() const
{
    if( m_lixteenHost )
        return m_lixteenHost->IsMessagesPaneShown();

    if( !m_lixteenMessagesPane )
        return false;

    const wxAuiPaneInfo& pane = const_cast<wxAuiManager&>( m_auimgr ).GetPane( m_lixteenMessagesPane );
    return pane.IsOk() && pane.IsShown();
}


void KICAD_MANAGER_FRAME::OnToggleMessagesPane( wxCommandEvent& )
{
    ToggleMessagesPane();
}


void KICAD_MANAGER_FRAME::OnUpdateMessagesPaneMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( MessagesPaneShown() );
}


void KICAD_MANAGER_FRAME::SyncLeftDockCaption()
{
    if( !m_lixteenLeftDockHost )
        return;

    wxAuiPaneInfo& pane = m_auimgr.GetPane( m_lixteenLeftDockHost );
    if( !pane.IsOk() )
        return;

    wxString nextCap = m_lixteenLeftDockHost->ActiveCaptionOverride();
    if( nextCap.IsEmpty() )
    {
        nextCap = wxString::FromUTF8( "工程 (Projects)" );
        const auto tab = m_lixteenLeftDockHost->ActiveTab();
        if( tab == lixteen::wb::LeftDockTab::Inspector )
        {
            if( m_lixteenCheckInspectorPane )
            {
                const auto ctx = m_lixteenCheckInspectorPane->CurrentCheckContext();
                if( ctx == lixteen::wb::LIXTEEN_CHECK_INSPECTOR_PANE::EditorCheckContext::SchematicErc )
                    nextCap = wxString::FromUTF8( "原理图检查 (ERC)" );
                else if( ctx == lixteen::wb::LIXTEEN_CHECK_INSPECTOR_PANE::EditorCheckContext::PcbDrc )
                    nextCap = wxString::FromUTF8( "PCB 检查 (DRC)" );
                else
                    nextCap = wxString::FromUTF8( "规则检查 (Inspector)" );
            }
            else
            {
                nextCap = wxString::FromUTF8( "规则检查 (Inspector)" );
            }
        }
        else if( tab == lixteen::wb::LeftDockTab::Search )
        {
            nextCap = wxString::FromUTF8( "网络查找 (Find)" );
        }
    }

    if( pane.caption != nextCap )
    {
        pane.Caption( nextCap );
        Refresh( false );
    }
}


bool KICAD_MANAGER_FRAME::ProjectTreePaneShown() const
{
    wxWindow* hostWin = m_lixteenLeftDockHost ? static_cast<wxWindow*>( m_lixteenLeftDockHost )
                                              : static_cast<wxWindow*>( m_projectTreePane );
    if( !hostWin )
        return false;

    const wxAuiPaneInfo& pane = const_cast<wxAuiManager&>( m_auimgr ).GetPane( hostWin );
    return pane.IsOk() && pane.IsShown();
}


void KICAD_MANAGER_FRAME::ToggleProjectTreePane()
{
    wxWindow* hostWin = m_lixteenLeftDockHost ? static_cast<wxWindow*>( m_lixteenLeftDockHost )
                                              : static_cast<wxWindow*>( m_projectTreePane );
    if( !hostWin )
        return;

    wxAuiPaneInfo& pane = m_auimgr.GetPane( hostWin );
    if( pane.IsOk() )
    {
        pane.Show( !pane.IsShown() );
        m_auimgr.Update();
        if( m_lixteenHost )
            m_lixteenHost->SyncToolbarChromeState();
    }
}


void KICAD_MANAGER_FRAME::OnToggleProjectTreePane( wxCommandEvent& )
{
    ToggleProjectTreePane();
}


void KICAD_MANAGER_FRAME::OnUpdateProjectTreePaneMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( ProjectTreePaneShown() );
}


void KICAD_MANAGER_FRAME::SetAgentPaneShown( bool aShow )
{
    if( m_lixteenHost )
    {
        m_lixteenHost->SetAgentPaneShown( aShow );
        return;
    }

    if( !m_lixteenAgentPane )
        return;

    wxAuiPaneInfo& pane = m_auimgr.GetPane( m_lixteenAgentPane );
    if( pane.IsOk() )
    {
        if( aShow )
            m_lixteenAgentPane->RefreshPaneState();

        // Right Dock is dedicated exclusively to AI Design Assistant; never auto-hide left dock tabs.
        pane.Show( aShow );
        m_auimgr.Update();
    }
}


void KICAD_MANAGER_FRAME::ToggleAgentPane()
{
    SetAgentPaneShown( !AgentPaneShown() );
}


bool KICAD_MANAGER_FRAME::AgentPaneShown() const
{
    if( m_lixteenHost )
        return m_lixteenHost->IsAgentPaneShown();

    if( !m_lixteenAgentPane )
        return false;

    const wxAuiPaneInfo& pane = const_cast<wxAuiManager&>( m_auimgr ).GetPane( m_lixteenAgentPane );
    return pane.IsOk() && pane.IsShown();
}


void KICAD_MANAGER_FRAME::OnToggleAgentPane( wxCommandEvent& )
{
    ToggleAgentPane();
}


void KICAD_MANAGER_FRAME::OnUpdateAgentPaneMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( AgentPaneShown() );
}


void KICAD_MANAGER_FRAME::SetGlobalNetPaneShown( bool aShow )
{
    if( !m_lixteenGlobalNetPane || !m_lixteenLeftDockHost )
        return;

    wxAuiPaneInfo& pane = m_auimgr.GetPane( m_lixteenLeftDockHost );
    if( pane.IsOk() )
    {
        const bool wasShown = pane.IsShown();
        if( aShow )
        {
            static int s_lastNetPaneTheme = -1;
            const int  curTheme           = static_cast<int>( LixteenGetActiveThemeMode() );
            if( s_lastNetPaneTheme != curTheme )
            {
                if( m_lixteenHost )
                    lixteen::wb::SyncWindowSubtreeExplorerTheme( m_lixteenGlobalNetPane, m_lixteenHost->IsDarkWorkbenchTheme() );
                m_lixteenGlobalNetPane->ApplyTheme();
                s_lastNetPaneTheme = curTheme;
            }
            m_lixteenLeftDockHost->SetActiveTab( lixteen::wb::LeftDockTab::Search, false );
            pane.Show( true );
        }
        else if( m_lixteenLeftDockHost->ActiveTab() == lixteen::wb::LeftDockTab::Search )
        {
            m_lixteenLeftDockHost->SetActiveTab( lixteen::wb::LeftDockTab::Projects, false );
        }

        SyncLeftDockCaption();
        if( pane.IsShown() != wasShown )
            m_auimgr.Update();
        if( m_lixteenHost )
            m_lixteenHost->SyncToolbarChromeState();
    }
}


void KICAD_MANAGER_FRAME::ToggleGlobalNetPane()
{
    if( GlobalNetPaneShown() )
    {
        SetGlobalNetPaneShown( false );
    }
    else if( m_lixteenHost )
    {
        m_lixteenHost->ShowGlobalNetSearchDialog();
    }
    else
    {
        SetGlobalNetPaneShown( true );
    }
}


bool KICAD_MANAGER_FRAME::GlobalNetPaneShown() const
{
    if( !m_lixteenGlobalNetPane || !m_lixteenLeftDockHost )
        return false;

    const wxAuiPaneInfo& pane =
        const_cast<wxAuiManager&>( m_auimgr ).GetPane( m_lixteenLeftDockHost );
    return pane.IsOk() && pane.IsShown() &&
           m_lixteenLeftDockHost->ActiveTab() == lixteen::wb::LeftDockTab::Search;
}


void KICAD_MANAGER_FRAME::SetGlobalNetPaneDockLeft( bool aDockLeft )
{
    (void)aDockLeft;
    if( m_lixteenGlobalNetPane )
        m_lixteenGlobalNetPane->SyncDockSideButton( true );
}


bool KICAD_MANAGER_FRAME::GlobalNetPaneDockedLeft() const
{
    if( !m_lixteenLeftDockHost )
        return true;

    const wxAuiPaneInfo& pane =
        const_cast<wxAuiManager&>( m_auimgr ).GetPane( m_lixteenLeftDockHost );
    return pane.IsOk() && pane.dock_direction == wxAUI_DOCK_LEFT;
}


void KICAD_MANAGER_FRAME::OnToggleGlobalNetPane( wxCommandEvent& )
{
    ToggleGlobalNetPane();
}


void KICAD_MANAGER_FRAME::OnUpdateGlobalNetPaneMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( GlobalNetPaneShown() );
}


void KICAD_MANAGER_FRAME::SetCheckInspectorPaneShown( bool aShow )
{
    if( !m_lixteenCheckInspectorPane || !m_lixteenLeftDockHost )
        return;

    wxAuiPaneInfo& pane = m_auimgr.GetPane( m_lixteenLeftDockHost );
    if( pane.IsOk() )
    {
        const bool wasShown = pane.IsShown();
        if( aShow )
        {
            static int s_lastCheckPaneTheme = -1;
            const int  curTheme             = static_cast<int>( LixteenGetActiveThemeMode() );
            if( s_lastCheckPaneTheme != curTheme && m_lixteenHost )
            {
                lixteen::wb::SyncWindowSubtreeExplorerTheme(
                    m_lixteenCheckInspectorPane, m_lixteenHost->IsDarkWorkbenchTheme() );
                m_lixteenCheckInspectorPane->ApplyTheme( m_lixteenHost->IsDarkWorkbenchTheme() );
                s_lastCheckPaneTheme = curTheme;
            }
            m_lixteenCheckInspectorPane->RefreshFromBoard();
            m_lixteenLeftDockHost->SetActiveTab( lixteen::wb::LeftDockTab::Inspector, false );
            pane.Show( true );
        }
        else if( m_lixteenLeftDockHost->ActiveTab() == lixteen::wb::LeftDockTab::Inspector )
        {
            m_lixteenLeftDockHost->SetActiveTab( lixteen::wb::LeftDockTab::Projects, false );
        }

        SyncLeftDockCaption();
        if( pane.IsShown() != wasShown )
            m_auimgr.Update();
        if( m_lixteenHost )
            m_lixteenHost->SyncToolbarChromeState();
    }
}


void KICAD_MANAGER_FRAME::ToggleCheckInspectorPane()
{
    SetCheckInspectorPaneShown( !CheckInspectorPaneShown() );
}


bool KICAD_MANAGER_FRAME::CheckInspectorPaneShown() const
{
    if( !m_lixteenCheckInspectorPane || !m_lixteenLeftDockHost )
        return false;

    const wxAuiPaneInfo& pane =
        const_cast<wxAuiManager&>( m_auimgr ).GetPane( m_lixteenLeftDockHost );
    return pane.IsOk() && pane.IsShown() &&
           m_lixteenLeftDockHost->ActiveTab() == lixteen::wb::LeftDockTab::Inspector;
}


void KICAD_MANAGER_FRAME::OnToggleCheckInspectorPane( wxCommandEvent& )
{
    ToggleCheckInspectorPane();
}


void KICAD_MANAGER_FRAME::OnUpdateCheckInspectorPaneMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( CheckInspectorPaneShown() );
}


namespace
{
constexpr const char* kMenuDockPaneKeys[] = {
    "ProjectTree",
    "LixteenCheckInspectorPane",
    "LixteenMessagesPane",
    "LixteenGlobalNetPane",
    "LixteenAgentPane",
    "ActiveProperties",
    "ActiveLayers",
};
}  // namespace


void KICAD_MANAGER_FRAME::OnSelectPaneDockPosition( wxCommandEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    const int rel  = aEvent.GetId() - ID_LIXTEEN_DOCK_FIRST;
    const int pIdx = rel / 4;
    const int dIdx = rel % 4;
    if( pIdx < 0 || pIdx >= 7 || dIdx < 0 || dIdx >= 4 )
        return;

    m_lixteenHost->SetWorkbenchPaneDock(
        kMenuDockPaneKeys[pIdx], static_cast<LixteenPaneDockTarget>( dIdx ) );
}


void KICAD_MANAGER_FRAME::OnUpdatePaneDockPositionMenu( wxUpdateUIEvent& aEvent )
{
    if( !m_lixteenHost )
    {
        aEvent.Enable( false );
        return;
    }

    const int rel  = aEvent.GetId() - ID_LIXTEEN_DOCK_FIRST;
    const int pIdx = rel / 4;
    const int dIdx = rel % 4;
    if( pIdx < 0 || pIdx >= 7 || dIdx < 0 || dIdx >= 4 )
        return;

    const auto cur = m_lixteenHost->GetWorkbenchPaneDock( kMenuDockPaneKeys[pIdx] );
    aEvent.Enable( cur.has_value() );
    aEvent.Check( cur.has_value() && static_cast<int>( *cur ) == dIdx );
}


void KICAD_MANAGER_FRAME::OnToggleMcpServer( wxCommandEvent& aEvent )
{
    if( m_lixteenHost )
        m_lixteenHost->SetExternalMcpEnabled( aEvent.IsChecked() );
}


void KICAD_MANAGER_FRAME::OnUpdateMcpServerMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->IsExternalMcpEnabled() );
}


void KICAD_MANAGER_FRAME::ToggleLocalHistory()
{
    if( m_lixteenHost )
    {
        const bool show = !m_lixteenHost->IsLocalHistoryPaneShown();
        if( show && m_historyPane )
            m_historyPane->RefreshHistory( Prj().GetProjectPath() );
        m_lixteenHost->SetLocalHistoryPaneShown( show );
        return;
    }

    wxAuiPaneInfo& pane = m_auimgr.GetPane( m_historyPane );
    bool show = !pane.IsShown();
    pane.Show( show );

    if( show )
        m_historyPane->RefreshHistory( Prj().GetProjectPath() );

    m_auimgr.Update();
}


void KICAD_MANAGER_FRAME::RestoreCommitFromHistory( const wxString& aHash )
{
    if( m_lixteenHost )
        m_lixteenHost->SetSplitMode( lixteen::wb::WorkbenchSplitMode::Single );

    if( !Kiway().PlayersClose( true ) )
        return;

    if( Kiway().LocalHistory().RestoreCommit( Prj().GetProjectPath(), aHash, this ) )
    {
        m_restoredFromHistory = true;  // Mark editors dirty when they reopen
    }

    m_projectTreePane->ReCreateTreePrj();
    m_openSavedWindows = true;
    m_historyPane->RefreshHistory( Prj().GetProjectPath() );
}


bool KICAD_MANAGER_FRAME::HistoryPanelShown()
{
    if( m_lixteenHost )
        return m_lixteenHost->IsLocalHistoryPaneShown();

    return m_historyPane && m_auimgr.GetPane( m_historyPane ).IsShown();
}


void KICAD_MANAGER_FRAME::OnSmartImportFile( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->PromptSmartImportFile();
}


void KICAD_MANAGER_FRAME::OnSmartImportDirectory( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->PromptSmartImportDirectory();
}


void KICAD_MANAGER_FRAME::OnImportOrcadFiles( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->PromptCombinedImportDialog( wxS( "cadence" ), false );
}


void KICAD_MANAGER_FRAME::OnImportAllegroFiles( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->PromptCombinedImportDialog( wxEmptyString, IsProjectActive() );
}


void KICAD_MANAGER_FRAME::OnRunAiCheck( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->TriggerAiDesignReview();
}


void KICAD_MANAGER_FRAME::OnOpenAiSettings( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->OpenAiSettingsDialog();
}


void KICAD_MANAGER_FRAME::OnExportDiagnosticsReport( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->PromptExportDiagnosticsReport();
}


void KICAD_MANAGER_FRAME::OnLixteenSetThemeDark( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->SetWorkbenchThemeMode( LIXTEEN_THEME_MODE::DARK );
}


void KICAD_MANAGER_FRAME::OnLixteenSetThemeLight( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->SetWorkbenchThemeMode( LIXTEEN_THEME_MODE::LIGHT );
}


void KICAD_MANAGER_FRAME::OnLixteenSetThemeEyeCare( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->SetWorkbenchThemeMode( LIXTEEN_THEME_MODE::EYECARE );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenThemeMenu( wxUpdateUIEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    const LIXTEEN_THEME_MODE mode = m_lixteenHost->GetWorkbenchThemeMode();
    if( aEvent.GetId() == ID_LIXTEEN_THEME_DARK )
        aEvent.Check( mode == LIXTEEN_THEME_MODE::DARK );
    else if( aEvent.GetId() == ID_LIXTEEN_THEME_LIGHT )
        aEvent.Check( mode == LIXTEEN_THEME_MODE::LIGHT );
    else if( aEvent.GetId() == ID_LIXTEEN_THEME_EYECARE )
        aEvent.Check( mode == LIXTEEN_THEME_MODE::EYECARE );
}


void KICAD_MANAGER_FRAME::OnLixteenSetUiFontScale( wxCommandEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    const int id = aEvent.GetId();
    if( id == ID_LIXTEEN_UI_FONT_SLIDER )
    {
        m_lixteenHost->OpenAppearanceMenu();
    }
    else if( id == ID_LIXTEEN_UI_FONT_INCREASE )
    {
        m_lixteenHost->SetUiFontPt( m_lixteenHost->GetUiFontPt() + 0.5, true );
    }
    else if( id == ID_LIXTEEN_UI_FONT_DECREASE )
    {
        m_lixteenHost->SetUiFontPt( m_lixteenHost->GetUiFontPt() - 0.5, true );
    }
    else if( id == ID_LIXTEEN_UI_FONT_RESET )
    {
        m_lixteenHost->ResetUiFontPt();
    }
    else if( id == ID_LIXTEEN_UI_FONT_SMALL )
    {
        m_lixteenHost->SetUiFontPt( kLixteenUiFontMinPt, true );
    }
    else if( id == ID_LIXTEEN_UI_FONT_LARGE )
    {
        m_lixteenHost->SetUiFontPt( kLixteenUiFontMaxPt, true );
    }
    else
    {
        m_lixteenHost->ResetUiFontPt();
    }
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenUiFontScaleMenu( wxUpdateUIEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    const int    id    = aEvent.GetId();
    const double pt    = m_lixteenHost->GetUiFontPt();
    const double recPt = m_lixteenHost->GetRecommendedDefaultUiFontPt();
    if( id == ID_LIXTEEN_UI_FONT_INCREASE )
        aEvent.Enable( pt < kLixteenUiFontMaxPt - 0.05 );
    else if( id == ID_LIXTEEN_UI_FONT_DECREASE )
        aEvent.Enable( pt > kLixteenUiFontMinPt + 0.05 );
    else if( id == ID_LIXTEEN_UI_FONT_RESET )
        aEvent.Enable( std::abs( pt - recPt ) >= 0.05 );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenSplitMenu( wxUpdateUIEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    using lixteen::wb::WorkbenchSplitMode;
    const WorkbenchSplitMode mode = m_lixteenHost->GetSplitMode();
    switch( aEvent.GetId() )
    {
    case ID_LIXTEEN_SPLIT_SINGLE:
        aEvent.Check( mode == WorkbenchSplitMode::Single );
        break;
    case ID_LIXTEEN_SPLIT_SCH_PCB:
        aEvent.Check( mode == WorkbenchSplitMode::SchPcbHorizontal );
        break;
    case ID_LIXTEEN_SPLIT_SCH_PCB_VERT:
        aEvent.Check( mode == WorkbenchSplitMode::SchPcbVertical );
        break;
    case ID_LIXTEEN_SPLIT_DUAL_SCH:
        aEvent.Check( mode == WorkbenchSplitMode::DualSchematic );
        break;
    case ID_LIXTEEN_SPLIT_TRIPLE:
        aEvent.Check( mode == WorkbenchSplitMode::TripleSchSchPcb );
        break;
    default:
        break;
    }
}


void KICAD_MANAGER_FRAME::OnLixteenSelectFont( wxCommandEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    const int   idx   = aEvent.GetId() - ID_LIXTEEN_FONT_FIRST;
    const auto& fonts = LIXTEEN_WORKBENCH_HOST::SupportedCanvasFonts();
    if( idx >= 0 && static_cast<size_t>( idx ) < fonts.size() )
        m_lixteenHost->SetCanvasFont( fonts[static_cast<size_t>( idx )] );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenFontMenu( wxUpdateUIEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    const int   idx   = aEvent.GetId() - ID_LIXTEEN_FONT_FIRST;
    const auto& fonts = LIXTEEN_WORKBENCH_HOST::SupportedCanvasFonts();
    const bool  match = ( idx >= 0 && static_cast<size_t>( idx ) < fonts.size()
                          && m_lixteenHost->GetUiPreferences().canvas_font
                                     == fonts[static_cast<size_t>( idx )] );
    aEvent.Check( match );
}


void KICAD_MANAGER_FRAME::OnLixteenToggleFpBadge( wxCommandEvent& aEvent )
{
    if( m_lixteenHost )
        m_lixteenHost->SetShowFootprintBadge( aEvent.IsChecked() );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenFpBadgeMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->GetUiPreferences().show_footprint_badge );
}


void KICAD_MANAGER_FRAME::OnLixteenToggleCompactToolbars( wxCommandEvent& aEvent )
{
    if( m_lixteenHost )
        m_lixteenHost->SetCompactToolbars( aEvent.IsChecked() );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenCompactToolbarsMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->GetUiPreferences().compact_toolbars );
}


void KICAD_MANAGER_FRAME::OnLixteenToggleRightDragPan( wxCommandEvent& aEvent )
{
    if( m_lixteenHost )
        m_lixteenHost->SetAdRightDragPan( aEvent.IsChecked() );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenRightDragPanMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->GetUiPreferences().ad_right_drag_pan );
}


void KICAD_MANAGER_FRAME::OnLixteenSelectHotkeyAd( wxCommandEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    switch( aEvent.GetId() )
    {
    case ID_LIXTEEN_HOTKEY_ALLEGRO: m_lixteenHost->SetHotkeyProfile( "allegro" ); break;
    case ID_LIXTEEN_HOTKEY_PADS:    m_lixteenHost->SetHotkeyProfile( "pads" ); break;
    case ID_LIXTEEN_HOTKEY_LCEDA:   m_lixteenHost->SetHotkeyProfile( "lceda" ); break;
    case ID_LIXTEEN_HOTKEY_KICAD:   m_lixteenHost->SetHotkeyProfile( "kicad" ); break;
    case ID_LIXTEEN_HOTKEY_AD:
    default:                        m_lixteenHost->SetHotkeyProfile( "ad" ); break;
    }
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenHotkeyMenu( wxUpdateUIEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    const std::string& p = m_lixteenHost->GetUiPreferences().hotkey_profile;
    bool checked = false;
    switch( aEvent.GetId() )
    {
    case ID_LIXTEEN_HOTKEY_AD:      checked = ( p.empty() || p == "ad" ); break;
    case ID_LIXTEEN_HOTKEY_ALLEGRO: checked = ( p == "allegro" ); break;
    case ID_LIXTEEN_HOTKEY_PADS:    checked = ( p == "pads" ); break;
    case ID_LIXTEEN_HOTKEY_LCEDA:   checked = ( p == "lceda" ); break;
    case ID_LIXTEEN_HOTKEY_KICAD:   checked = ( p == "kicad" ); break;
    default: break;
    }
    aEvent.Check( checked );
}


void KICAD_MANAGER_FRAME::OnLixteenToggleCrossProbe( wxCommandEvent& aEvent )
{
    if( m_lixteenHost )
        m_lixteenHost->SetCrossProbingEnabled( aEvent.IsChecked() );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenCrossProbeMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->GetUiPreferences().cross_probing_enabled );
}


void KICAD_MANAGER_FRAME::OnLixteenToggleQuickPartsBar( wxCommandEvent& aEvent )
{
    if( m_lixteenHost )
        m_lixteenHost->SetShowQuickPartsBar( aEvent.IsChecked() );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenQuickPartsBarMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->GetUiPreferences().show_quick_parts_bar );
}


void KICAD_MANAGER_FRAME::OnLixteenExportFabPackage( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->PromptManufacturingExportDialog();
}


void KICAD_MANAGER_FRAME::OnLixteenSaveActive( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->RunActiveEditorAction( "common.Control.save" );
}


void KICAD_MANAGER_FRAME::OnLixteenUndoAgentBatch( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->UndoLastAgentBatch();
}


void KICAD_MANAGER_FRAME::OnLixteenSwitchWelcome( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->SwitchToDocumentKind( lixteen::workbench::DocumentKind::Welcome );
}


void KICAD_MANAGER_FRAME::OnLixteenSwitchSch( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->SwitchToOrOpenPlayer( FRAME_SCH );
}


void KICAD_MANAGER_FRAME::OnLixteenSwitchPcb( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->SwitchToOrOpenPlayer( FRAME_PCB_EDITOR );
}


void KICAD_MANAGER_FRAME::OnLixteenSyncEco( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->RunActiveEditorAction( "common.Control.updatePcbFromSchematic" );
}


void KICAD_MANAGER_FRAME::OnLixteenRunErcDrc( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->RunLiveChecks( true, true );
}


void KICAD_MANAGER_FRAME::OnLixteenOpen3DViewer( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->RunActiveEditorAction( "common.Control.show3DViewer" );
}


void KICAD_MANAGER_FRAME::OnLixteenOpenBoardSetup( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->OpenBoardSetupDialog();
}


void KICAD_MANAGER_FRAME::OnLixteenAnnotateSch( wxCommandEvent& )
{
    if( m_lixteenHost )
    {
        if( m_lixteenHost->SwitchToOrOpenPlayer( FRAME_SCH ) )
            m_lixteenHost->RunActiveEditorAction( "eeschema.EditorControl.annotate" );
    }
}


void KICAD_MANAGER_FRAME::OnLixteenHelpShortcuts( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->ShowShortcutsDialog();
}


void KICAD_MANAGER_FRAME::OnLixteenHelpGuide( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->ShowQuickGuideDialog();
}


void KICAD_MANAGER_FRAME::OnLixteenHelpAbout( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->ShowAboutLixteenDialog();
}


void KICAD_MANAGER_FRAME::OnLixteenCheckUpdates( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->ShowUpdateDialog( true );
}


void KICAD_MANAGER_FRAME::OnLixteenCommandPalette( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->ShowCommandPaletteDialog();
}


void KICAD_MANAGER_FRAME::OnLixteenTogglePropertiesPane( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->ToggleActivePropertiesPane();
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenPropertiesPaneMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->IsActivePropertiesPaneShown() );
}


void KICAD_MANAGER_FRAME::OnLixteenToggleSelectionFilter( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->ToggleActiveSelectionFilter();
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenSelectionFilterMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->IsActiveSelectionFilterShown() );
}


void KICAD_MANAGER_FRAME::OnLixteenSwitchNextProject( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->CycleWorkspaceProject( +1 );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenSwitchNextProjectMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Enable( m_lixteenHost && m_lixteenHost->WorkspaceProjects().size() >= 2 );
}


void KICAD_MANAGER_FRAME::OnLixteenCloseAllProjects( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->CloseAllWorkspaceProjects( true );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenCloseAllProjectsMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Enable( m_lixteenHost && !m_lixteenHost->WorkspaceProjects().empty() );
}


void KICAD_MANAGER_FRAME::OnLixteenToggleLayersPane( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->ToggleActiveLayersPane();
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenLayersPaneMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->IsActiveLayersPaneShown() );
}


void KICAD_MANAGER_FRAME::OnLixteenTogglePcbBottomLayers( wxCommandEvent& )
{
    if( m_lixteenHost )
        m_lixteenHost->TogglePcbLayersAtBottom();
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenPcbBottomLayersMenu( wxUpdateUIEvent& aEvent )
{
    aEvent.Check( m_lixteenHost && m_lixteenHost->IsPcbLayersAtBottom() );
}


void KICAD_MANAGER_FRAME::OnLixteenMenuCommand( wxCommandEvent& aEvent )
{
    if( !m_lixteenHost )
        return;

    switch( aEvent.GetId() )
    {
    //-- File ----------------------------------------------------------------
    case ID_LIXTEEN_SAVE_ALL:
        m_lixteenHost->SaveAllOpenDocuments();
        break;
    case ID_LIXTEEN_PAGE_SETTINGS:
        m_lixteenHost->RunActiveEditorAction( "common.Control.pageSettings" );
        break;
    case ID_LIXTEEN_PRINT_ACTIVE:
        m_lixteenHost->RunActiveEditorAction( "common.Control.print" );
        break;
    case ID_LIXTEEN_SCH_PLOT:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "common.Control.plot", true );
        break;
    case ID_LIXTEEN_SCH_BOM:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.generateBOM", true );
        break;
    case ID_LIXTEEN_SCH_NETLIST:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.exportNetlist", true );
        break;
    case ID_LIXTEEN_PCB_PLOT:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "common.Control.plot", true );
        break;
    case ID_LIXTEEN_PCB_DRILL:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.EditorControl.generateDrillFiles", true );
        break;
    case ID_LIXTEEN_PCB_POS:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.EditorControl.generatePosFile", true );
        break;
    case ID_LIXTEEN_PCB_STEP:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.EditorControl.exportSTEP", true );
        break;
    case ID_LIXTEEN_EXPORT_PROJECT_PDF_CENTER:
    {
        const bool isPcbActive =
                ( m_lixteenHost->ActiveDocumentKind() == lixteen::workbench::DocumentKind::Pcb );
        m_lixteenHost->OpenProjectPdfExportDialog( true, true, isPcbActive ? 1 : 0 );
        break;
    }
    case ID_LIXTEEN_EXPORT_SCH_PDF:
        m_lixteenHost->PromptQuickExportAllSchematicPdf();
        break;
    case ID_LIXTEEN_EXPORT_PCB_REFDES_PDF:
        m_lixteenHost->PromptExportPcbAssemblyRefDesPdf();
        break;
    case ID_LIXTEEN_EXPORT_PCB_LAYERED_PDF:
        m_lixteenHost->PromptExportPcbLayeredPdf();
        break;
    case ID_LIXTEEN_EXPORT_PCB_DXF:
        m_lixteenHost->PromptExportPcbMechanicalDxf();
        break;
    case ID_LIXTEEN_EXPORT_PCB_STEP:
        m_lixteenHost->PromptExportPcb3dModel();
        break;
    case ID_LIXTEEN_EXPORT_BOM_CSV:
        m_lixteenHost->PromptExportStandaloneBomCsv();
        break;
    case ID_LIXTEEN_EXPORT_CPL_CSV:
        m_lixteenHost->PromptExportStandaloneCplCsv();
        break;
    case ID_LIXTEEN_EXPORT_ALTIUM:
        m_lixteenHost->PromptExportAltiumProject();
        break;
    case ID_LIXTEEN_NEW_SCH_SHEET:
        m_lixteenHost->PromptCreateNewSchematicSheet();
        break;

    //-- Edit ----------------------------------------------------------------
    case ID_LIXTEEN_EDIT_UNDO:
        m_lixteenHost->RunActiveEditorAction( "common.Interactive.undo" );
        break;
    case ID_LIXTEEN_EDIT_REDO:
        m_lixteenHost->RunActiveEditorAction( "common.Interactive.redo" );
        break;
    case ID_LIXTEEN_EDIT_CUT:
        m_lixteenHost->RunActiveEditorAction( "common.Interactive.cut" );
        break;
    case ID_LIXTEEN_EDIT_COPY:
        m_lixteenHost->RunActiveEditorAction( "common.Interactive.copy" );
        break;
    case ID_LIXTEEN_EDIT_PASTE:
        m_lixteenHost->RunActiveEditorAction( "common.Interactive.paste" );
        break;
    case ID_LIXTEEN_EDIT_DELETE:
        m_lixteenHost->RunActiveEditorAction( "common.Interactive.delete" );
        break;
    case ID_LIXTEEN_EDIT_SELECT_ALL:
        m_lixteenHost->RunActiveEditorAction( "common.Interactive.selectAll" );
        break;
    case ID_LIXTEEN_EDIT_UNSELECT_ALL:
        m_lixteenHost->RunActiveEditorAction( "common.Interactive.unselectAll" );
        break;
    case ID_LIXTEEN_QUICK_FIND:
        m_lixteenHost->ShowQuickFindDialog();
        break;
    case ID_LIXTEEN_GLOBAL_NET_SEARCH:
        m_lixteenHost->ShowGlobalNetSearchDialog();
        break;
    case ID_LIXTEEN_SCH_FIND_REPLACE:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "common.Interactive.findAndReplace", true );
        break;
    case ID_LIXTEEN_SCH_EDIT_FIELDS:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.editSymbolFields", true );
        break;
    case ID_LIXTEEN_SCH_EDIT_TEXT_GFX:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.InteractiveEdit.editTextAndGraphics", true );
        break;
    case ID_LIXTEEN_SCH_CHANGE_SYMBOLS:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.InteractiveEdit.changeSymbols", true );
        break;
    case ID_LIXTEEN_SCH_EDIT_LIB_LINKS:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.editSymbolLibraryLinks", true );
        break;
    case ID_LIXTEEN_PCB_EDIT_TRACKS_VIAS:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.editTracksAndVias", true );
        break;
    case ID_LIXTEEN_PCB_EDIT_TEXT_GFX:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.editTextAndGraphics", true );
        break;
    case ID_LIXTEEN_PCB_EDIT_TEARDROPS:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.editTeardrops", true );
        break;
    case ID_LIXTEEN_PCB_CHANGE_FPS:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.changeFootprints", true );
        break;
    case ID_LIXTEEN_PCB_SWAP_LAYERS:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.swapLayers", true );
        break;
    case ID_LIXTEEN_PCB_CLEANUP_TRACKS:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.cleanupTracksAndVias", true );
        break;
    case ID_LIXTEEN_PCB_CLEANUP_GFX:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.cleanupGraphics", true );
        break;
    case ID_LIXTEEN_PCB_GLOBAL_DELETE:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.globalDeletions", true );
        break;

    //-- View ----------------------------------------------------------------
    case ID_LIXTEEN_ZOOM_IN:
        m_lixteenHost->RunActiveEditorAction( "common.Control.zoomInCenter" );
        break;
    case ID_LIXTEEN_ZOOM_OUT:
        m_lixteenHost->RunActiveEditorAction( "common.Control.zoomOutCenter" );
        break;
    case ID_LIXTEEN_ZOOM_FIT:
        m_lixteenHost->RunActiveEditorAction( "common.Control.zoomFitScreen" );
        break;
    case ID_LIXTEEN_ZOOM_SELECTION:
        m_lixteenHost->RunActiveEditorAction( "common.Control.zoomFitSelection" );
        break;
    case ID_LIXTEEN_SCH_TOGGLE_HIDDEN_PINS:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.showHiddenPins", true );
        break;
    case ID_LIXTEEN_SCH_TOGGLE_HIDDEN_FIELDS:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.showHiddenFields", true );
        break;
    case ID_LIXTEEN_SCH_TOGGLE_DIRECTIVES:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.showDirectiveLabels", true );
        break;
    case ID_LIXTEEN_SCH_TOGGLE_ERC_MARKERS:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.showERCErrors", true );
        break;
    case ID_LIXTEEN_PCB_FLIP_BOARD:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.Control.flipBoard", true );
        break;
    case ID_LIXTEEN_PCB_HIGH_CONTRAST:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "common.Control.highContrastMode", true );
        break;
    case ID_LIXTEEN_PCB_TOGGLE_RATSNEST:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.Control.showRatsnest", true );
        break;
    case ID_LIXTEEN_PCB_ZONE_FILLED:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.Control.zoneDisplayEnable", true );
        break;
    case ID_LIXTEEN_PCB_ZONE_OUTLINE:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.Control.zoneDisplayDisable", true );
        break;

    //-- Design --------------------------------------------------------------
    case ID_LIXTEEN_REVERSE_ECO:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "common.Control.updateSchematicFromPCB", true );
        break;
    case ID_LIXTEEN_RUN_ERC_ONLY:
        m_lixteenHost->RunLiveChecks( true, false );
        break;
    case ID_LIXTEEN_RUN_DRC_ONLY:
        m_lixteenHost->RunLiveChecks( false, true );
        break;
    case ID_LIXTEEN_ASSIGN_FOOTPRINTS:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.assignFootprints", true );
        break;
    case ID_LIXTEEN_PARTS_DB_CENTER:
        m_lixteenHost->OpenPartsDatabaseDialog(
                m_lixteenHost->ActiveDocumentKind() == lixteen::workbench::DocumentKind::Pcb
                        ? "footprints"
                        : "parts" );
        break;
    case ID_LIXTEEN_SCH_PARAM_MANAGER:
        m_lixteenHost->OpenPartsDatabaseDialog( "params" );
        break;
    case ID_LIXTEEN_SCH_UPDATE_SYMBOLS:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.InteractiveEdit.updateSymbols", true );
        break;
    case ID_LIXTEEN_PCB_FILL_ZONES:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.zoneFillAll", true );
        break;
    case ID_LIXTEEN_PCB_UNFILL_ZONES:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.zoneUnfillAll", true );
        break;
    case ID_LIXTEEN_PCB_ZONES_MANAGER:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.Control.zonesManager", true );
        break;
    case ID_LIXTEEN_PCB_UPDATE_FPS:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.updateFootprints", true );
        break;
    case ID_LIXTEEN_PCB_BOARD_STATS:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.InspectionTool.ShowBoardStatistics", true );
        break;
    case ID_LIXTEEN_SCH_SIMULATOR:
        m_lixteenHost->RunEditorAction( FRAME_SCH, "eeschema.EditorControl.showSimulator", true );
        break;

    //-- Settings (Cleanly Separated Schematic vs PCB vs Common) -------------
    case ID_LIXTEEN_OPEN_SCH_SETUP:
        m_lixteenHost->OpenSchematicSetupDialog( "formatting" );
        break;
    case ID_LIXTEEN_OPEN_SCH_SETUP_ERC:
        m_lixteenHost->OpenSchematicSetupDialog( "severities" );
        break;
    case ID_LIXTEEN_OPEN_SCH_SETUP_PINMAP:
        m_lixteenHost->OpenSchematicSetupDialog( "pin_map" );
        break;
    case ID_LIXTEEN_OPEN_SCH_SETUP_NETCLASSES:
        m_lixteenHost->OpenSchematicSetupDialog( "netclasses" );
        break;
    case ID_LIXTEEN_OPEN_SCH_PREFS:
        m_lixteenHost->OpenSchematicPreferencesDialog();
        break;
    case ID_LIXTEEN_OPEN_BOARD_SETUP_STACKUP:
        m_lixteenHost->OpenBoardSetupDialog( "stackup" );
        break;
    case ID_LIXTEEN_OPEN_BOARD_SETUP_NETCLASSES:
        m_lixteenHost->OpenBoardSetupDialog( "netclasses" );
        break;
    case ID_LIXTEEN_OPEN_BOARD_SETUP_TRACKS:
        m_lixteenHost->OpenBoardSetupDialog( "tracks_vias" );
        break;
    case ID_LIXTEEN_OPEN_BOARD_SETUP_CONSTRAINTS:
        m_lixteenHost->OpenBoardSetupDialog( "constraints" );
        break;
    case ID_LIXTEEN_OPEN_BOARD_SETUP_DRU:
        m_lixteenHost->OpenBoardSetupDialog( "custom_rules" );
        break;
    case ID_LIXTEEN_OPEN_BOARD_SETUP_DRC:
        m_lixteenHost->OpenBoardSetupDialog( "severities" );
        break;
    case ID_LIXTEEN_OPEN_PCB_ROUTER_SETTINGS:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.InteractiveRouter.SettingsDialog", true );
        break;
    case ID_LIXTEEN_OPEN_PCB_PREFS:
        m_lixteenHost->OpenPcbPreferencesDialog();
        break;
    case ID_LIXTEEN_OPEN_COMMON_PREFS:
        m_lixteenHost->OpenWorkbenchCommonPreferencesDialog();
        break;
    case ID_LIXTEEN_CUSTOM_HOTKEYS:
        m_lixteenHost->ShowShortcutsDialog();
        break;
    case ID_LIXTEEN_OPEN_SCH_HOTKEYS:
        m_lixteenHost->ShowShortcutsDialog( "schematic" );
        break;
    case ID_LIXTEEN_OPEN_PCB_HOTKEYS:
        m_lixteenHost->ShowShortcutsDialog( "pcb" );
        break;
    case ID_LIXTEEN_SPLIT_SINGLE:
        m_lixteenHost->SetSplitMode( lixteen::wb::WorkbenchSplitMode::Single );
        break;
    case ID_LIXTEEN_SPLIT_SCH_PCB:
        m_lixteenHost->SetSplitMode( lixteen::wb::WorkbenchSplitMode::SchPcbHorizontal );
        break;
    case ID_LIXTEEN_SPLIT_SCH_PCB_VERT:
        m_lixteenHost->SetSplitMode( lixteen::wb::WorkbenchSplitMode::SchPcbVertical );
        break;
    case ID_LIXTEEN_SPLIT_DUAL_SCH:
        m_lixteenHost->SetSplitMode( lixteen::wb::WorkbenchSplitMode::DualSchematic );
        break;
    case ID_LIXTEEN_SPLIT_TRIPLE:
        m_lixteenHost->SetSplitMode( lixteen::wb::WorkbenchSplitMode::TripleSchSchPcb );
        break;
    case ID_LIXTEEN_RESET_WORKBENCH_LAYOUT:
        m_lixteenHost->ResetWorkbenchLayoutToDefault();
        break;
    case ID_LIXTEEN_CLEAR_PCB_DRC:
        m_lixteenHost->ClearPcbOnlineDrc();
        break;
    case ID_LIXTEEN_TOGGLE_PCB_UNITS:
        m_lixteenHost->ToggleActiveEditorUnits();
        break;
    case ID_LIXTEEN_UNIT_CONVERTER:
        m_lixteenHost->ShowUnitConverterDialog();
        break;
    case ID_LIXTEEN_MEASURE_TOOL:
        m_lixteenHost->RunActiveEditorAction( "common.Interactive.measureTool" );
        break;
    case ID_LIXTEEN_OPEN_BOARD_SETUP_XSIGNALS:
        m_lixteenHost->OpenBoardSetupDialog( "tuning_profiles" );
        break;
    case ID_LIXTEEN_OPEN_BOARD_SETUP_COMPCLASSES:
        m_lixteenHost->OpenBoardSetupDialog( "component_classes" );
        break;
    case ID_LIXTEEN_PCB_COPY_WITH_REF:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.InteractiveMove.copyWithReference", true );
        break;
    case ID_LIXTEEN_PCB_PASTE_SPECIAL:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "common.Interactive.pasteSpecial", true );
        break;
    case ID_LIXTEEN_PCB_MOVE_EXACT:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.InteractiveEdit.moveExact", true );
        break;
    case ID_LIXTEEN_PCB_POS_RELATIVE:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.PositionRelative.positionRelative", true );
        break;
    case ID_LIXTEEN_PCB_CREATE_ARRAY:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.Array.createArray", true );
        break;
    case ID_LIXTEEN_PCB_ALIGN_LEFT:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignLeft", true );
        break;
    case ID_LIXTEEN_PCB_ALIGN_RIGHT:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignRight", true );
        break;
    case ID_LIXTEEN_PCB_ALIGN_TOP:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignTop", true );
        break;
    case ID_LIXTEEN_PCB_ALIGN_BOTTOM:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.alignBottom", true );
        break;
    case ID_LIXTEEN_PCB_DISTRIBUTE_H:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.distributeHorizontallyCenters", true );
        break;
    case ID_LIXTEEN_PCB_DISTRIBUTE_V:
        m_lixteenHost->RunEditorAction( FRAME_PCB_EDITOR, "pcbnew.AlignAndDistribute.distributeVerticallyCenters", true );
        break;
    case ID_LIXTEEN_TOGGLE_CROSSHAIR:
        m_lixteenHost->RunActiveEditorAction( "common.Control.toggleCursor" );
        break;
    case ID_LIXTEEN_MULTIPHYSICS_SIM:
        m_lixteenHost->OpenMultiphysicsSimDialog( 0 );
        break;
    case ID_LIXTEEN_CROSS_PROBE_SHUTTLE:
        m_lixteenHost->ShuttleCrossProbeToCounterpart();
        break;

    default:
        break;
    }
}


void KICAD_MANAGER_FRAME::OnLixteenDynamicCommand( wxCommandEvent& aEvent )
{
    if( m_lixteenHost )
        (void) m_lixteenHost->DispatchDynamicCommand( aEvent.GetId() );
}


void KICAD_MANAGER_FRAME::OnUpdateLixteenDynamicCommand( wxUpdateUIEvent& aEvent )
{
    if( m_lixteenHost )
        m_lixteenHost->UpdateDynamicCommandUi( aEvent );
    else
        aEvent.Enable( false );
}


void KICAD_MANAGER_FRAME::FinalizeInitialWorkbenchLayout()
{
    if( !IsMaximized() && !IsIconized() )
        ensureWindowIsOnScreen();

    m_auimgr.Update();
    if( m_workspaceStage )
        m_workspaceStage->SyncChildBounds();
    if( m_lixteenHost )
        m_lixteenHost->SyncActiveTabLayout( true );

    Layout();
    Refresh();

    CallAfter(
        [this]()
        {
            if( m_isClosing || IsBeingDeleted() )
                return;

            m_auimgr.Update();
            if( m_workspaceStage )
                m_workspaceStage->SyncChildBounds();
            if( m_lixteenHost )
                m_lixteenHost->SyncActiveTabLayout( true );
            Layout();
            Refresh( true );
            if( m_lixteenHost )
            {
                m_lixteenHost->MaybeRestoreResumeSessionOnStartup();
                m_lixteenHost->StartStartupUpdateCheck();
            }
        } );
}
