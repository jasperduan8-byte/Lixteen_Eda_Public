#pragma once

#include <stop_token>

#include "lixteen/version.h"
#include "lixteen/agent/mcp_prompt_catalog.h"
#include "lixteen/ai/review_prompt_catalog.h"
#include "lixteen/update/auto_updater.h"
#include "lixteen/workbench/messages_model.h"
#include "lixteen/workspace/git_server_manager.h"
#include "lixteen/agent/pcb_synthesis.h"
#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/pcb/stackup_impedance.h"
#include "lixteen/cad/efficiency_ops.h"
#include "lixteen/fab/fab_exporter.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/sim/pi_solver.h"
#include "lixteen/sim/rf_fdtd_solver.h"
#include "lixteen/sim/si_solver.h"
#include "lixteen/sim/thermal_solver.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_dynamic_command_bridge.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "kicad_wb/lixteen_sim_dialog.h"
#include "kicad_wb/lixteen_calculator_dialog.h"
#include "kicad_wb/lixteen_agent_pane.h"
#include "kicad_wb/lixteen_ai_http_curl.h"
#include "kicad_wb/lixteen_ai_settings_dialog.h"
#include "kicad_wb/lixteen_canvas_tool_dock.h"
#include "kicad_wb/lixteen_editor_bottom_strip.h"
#include "kicad_wb/lixteen_check_inspector_pane.h"
#include "kicad_wb/lixteen_dock_ux_controller.h"
#include "kicad_wb/lixteen_left_dock_host.h"
#include "kicad_wb/lixteen_command_palette.h"
#include "kicad_wb/lixteen_context_toolbar.h"
#include "kicad_wb/lixteen_hotkeys_dialog.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_messages_pane.h"
#include "kicad_wb/lixteen_parts_preview_widgets.h"
#include "kicad_wb/lixteen_prop_lib_dock_host.h"
#include "kicad_wb/lixteen_parts_db_dialog.h"
#include "kicad_wb/lixteen_lcsc_import_dialog.h"
#include "kicad_wb/lixteen_project_lib_ingest_dialog.h"
#include "kicad_wb/lixteen_datasheet_ai_dialog.h"
#include "kicad_wb/lixteen_footprint_wizard_dialog.h"
#include "kicad_wb/lixteen_symbol_wizard_dialog.h"
#include "kicad_wb/lixteen_m92_dialogs.h"
#include "kicad_wb/lixteen_split_workspace.h"
#include "kicad_wb/lixteen_update_dialog.h"
#include "kicad_wb/lixteen_welcome_panel.h"

#include "kicad_manager_frame.h"
#include "project_tree.h"
#include "project_tree_pane.h"
#include "tools/kicad_manager_actions.h"

#include <bitmap_store.h>
#include <bitmaps/bitmap_types.h>
#include <class_draw_panel_gal.h>
#include <confirm.h>
#include <gal/graphics_abstraction_layer.h>
#include <common.h>
#include <eda_draw_frame.h>
#include <env_vars.h>
#include <hotkeys_basic.h>
#include <import_proj_properties.h>
#include <kiid.h>
#include <kiway_player.h>
#include <libraries/library_manager.h>
#include <libraries/library_table.h>
#include <lixteen_library_bridge.h>
#include <lixteen_theme_bridge.h>
#include <mail_type.h>
#include <paths.h>
#include <pcb_io/pcb_io_mgr.h>
#include <pgm_base.h>
#include <project.h>
#include <sch_io/sch_io_mgr.h>
#include <tool/action_manager.h>
#include <tool/actions.h>
#include <tool/selection.h>
#include <tool/tool_dispatcher.h>
#include <tool/tool_manager.h>
#include <view/view_controls.h>
#include <widgets/bitmap_toggle.h>
#include <widgets/color_swatch.h>
#include <widgets/ui_common.h>
#include <widgets/wx_collapsible_pane.h>

#include <font/font.h>
#include <font/glyph.h>
#include <kiplatform/app.h>
#include <kiplatform/ui.h>
#include <mouse_drag_action.h>
#include <settings/app_settings.h>
#include <settings/color_settings.h>
#include <settings/common_settings.h>
#include <settings/settings_manager.h>

#include <json_common.h>
#include <lixteen_load_status_bridge.h>
#include <cstdio>
#include <ctime>
#include <wx/app.h>
#include <wx/aui/auibook.h>
#include <wx/aui/dockart.h>
#include <wx/aui/framemanager.h>
#include <wx/bitmap.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/clipbrd.h>
#include <wx/collpane.h>
#include <wx/combobox.h>
#include <wx/dataobj.h>
#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/dialog.h>
#include <wx/display.h>
#include <wx/dirdlg.h>
#include <wx/evtloop.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/grid.h>
#include <wx/image.h>
#include <wx/listctrl.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/notebook.h>
#include <wx/propgrid/propgrid.h>
#include <wx/radiobox.h>
#include <wx/richmsgdlg.h>
#include <wx/scrolwin.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/thread.h>
#include <wx/timer.h>
#include <wx/utils.h>
#include <wx/wfstream.h>
#include <wx/wrapsizer.h>
#include <wx/zipstrm.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl_core.h>
#include <propkey.h>
#include <propvarutil.h>
#include <winver.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <queue>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lixteen::wb::host_detail
{

using lixteen::util::IsPathWithinDir;
using lixteen::util::IsUncOrDevicePath;
using lixteen::util::PathFromUtf8;
using lixteen::util::PathToUtf8;
using lixteen::wb::PathToWx;
using lixteen::wb::SafeUtf8;

// The native reporter starts only after the editor DLL and canvas are ready.
// Never clear a newer reporter's status when this early phase leaves scope.
struct PcbStartupStatus
{
    explicit PcbStartupStatus(const wxString& file)
    {
        LixteenPublishBottomLoadStatus(LIXTEEN_BOTTOM_LOAD_PHASE::Loading, file,
                                        wxString::FromUTF8("正在打开 PCB 编辑器"));
        seq = LixteenGetBottomLoadStatusSnapshot().seq;
    }
    ~PcbStartupStatus()
    {
        if (LixteenGetBottomLoadStatusSnapshot().seq == seq)
            LixteenClearBottomLoadStatus();
    }
    std::uint64_t seq;
};

struct FileDigest
{
    std::uintmax_t size  = 0;
    std::uint64_t  fnv1a = 0;

    bool operator==(const FileDigest& other) const = default;
};

struct ResolvedAuiPane
{
    wxAuiManager* aui          = nullptr;
    wxWindow*     hostWin      = nullptr;
    std::string   storageKey;
    wxString      paneName;
    int           defaultLayer = 1;
};

FileDigest ComputeFileDigest(const std::filesystem::path& filePath);
std::map<std::string, FileDigest> SnapshotSourceDigests(const std::filesystem::path& sourcePath);
std::map<std::string, FileDigest> SnapshotSourceDigests(const std::filesystem::path& sourcePath,
                                                        std::stop_token stop);
std::string ReadWholeTextFile(const std::filesystem::path& filePath);
void WriteWholeTextFile(const std::filesystem::path& filePath, std::string_view content);
int CountFilesWithExtension(const std::filesystem::path& dir, std::string_view ext);
void RemoveDirCleanly(const std::filesystem::path& dir);
bool IsDescendantOf(wxWindow* candidate, wxWindow* ancestor);
std::filesystem::path FindMcpServerExePath();
bool CaptureWindowToPng(wxWindow* aTopWnd, wxWindow* aTargetWnd, const std::filesystem::path& aOutPath);
bool BuildSynthSpecFromDbFootprint(const lixteen::library::FootprintRecord& aRec,
                                     const std::string& aItemName,
                                     int aHintPinCount,
                                     lixteen::agent::SynthFootprintSpec& aOutSpec);
nlohmann::json ParsePaneLayoutsObject(const std::string& aJsonStr);
ResolvedAuiPane ResolveWorkbenchAuiPane(LIXTEEN_WORKBENCH_HOST* aHost, const std::string& aPaneKey);
std::string NormalizeWorkspacePathKey(const std::filesystem::path& aPath);
void CollectLegacyControlsInSubtree(wxWindow* aRoot,
                                    const char* aRootName,
                                    std::vector<std::string>& aOutFound);
void InvalidateDesignEvidenceCache();

unsigned int SanitizeSmoothAuiFlags(unsigned int aFlags);
void ApplyWorkbenchAuiDockTheme(wxAuiManager& aAui, bool aDark);
void StripNotebookBordersAndSyncTheme(wxAuiNotebook* aNotebook, bool aDark);
void SyncAllFloatingFramesChrome(LIXTEEN_WORKBENCH_HOST* aHost, bool aDark);
void StyleStatusBarMac(wxStatusBar* aSb, const lixteen::wb::MacThemePalette& aPal);
bool DispatchToolbarActionWithoutCursorPrime(TOOL_MANAGER* aTm, const std::string& aActionName);
bool ApplySavedEntryToAuiPane(wxAuiPaneInfo& aPane, const nlohmann::json& aEntry);

struct ScopedLayoutSaveSuppress
{
    explicit ScopedLayoutSaveSuppress(bool& aFlag) : m_flag(aFlag), m_prev(aFlag) { m_flag = true; }
    ~ScopedLayoutSaveSuppress() { m_flag = m_prev; }
    bool& m_flag;
    bool  m_prev;
};

class WorkbenchRedrawLock
{
public:
    explicit WorkbenchRedrawLock(wxWindow* aWin)
    {
#ifdef __WXMSW__
        if (aWin && aWin->IsShown())
        {
            m_hwnd = static_cast<HWND>(aWin->GetHWND());
            if (m_hwnd)
            {
                ::SendMessageW(m_hwnd, WM_SETREDRAW, FALSE, 0);
            }
        }
#else
        (void)aWin;
#endif
    }

    ~WorkbenchRedrawLock()
    {
#ifdef __WXMSW__
        if (m_hwnd)
        {
            ::SendMessageW(m_hwnd, WM_SETREDRAW, TRUE, 0);
            ::RedrawWindow(m_hwnd, nullptr, nullptr,
                           RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
        }
#endif
    }

    WorkbenchRedrawLock(const WorkbenchRedrawLock&)            = delete;
    WorkbenchRedrawLock& operator=(const WorkbenchRedrawLock&) = delete;

private:
#ifdef __WXMSW__
    HWND m_hwnd = nullptr;
#endif
};

}  // namespace lixteen::wb::host_detail
