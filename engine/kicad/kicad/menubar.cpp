/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2017 Jean-Pierre Charras, jp.charras at wanadoo.fr
 * Copyright (C) 2009 Wayne Stambaugh <stambaughw@verizon.net>
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 * Copyright (C) 2019 CERN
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

#include <algorithm>
#include <functional>
#include <settings/common_settings.h>
#include <advanced_config.h>
#include <bitmaps.h>
#include <file_history.h>
#include <lixteen_vector_icons.h>
#include <kiplatform/policy.h>
#include <kiway.h>
#include <local_history.h>
#include <paths.h>
#include <policy_keys.h>
#include <tool/action_manager.h>
#include <tool/action_toolbar.h>
#include <tool/tool_manager.h>
#include <tool/selection.h>
#include <tools/kicad_manager_control.h>
#include <tools/kicad_manager_actions.h>
#include "kicad_manager_frame.h"
#include "pgm_kicad.h"
#include "kicad_id.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "lixteen/workbench/hotkey_keymap.h"
#include <widgets/wx_menubar.h>
#include <wx/dir.h>
#include <wx/utils.h>

namespace
{
class LIXTEEN_MANAGER_MENUBAR : public WX_MENUBAR
{
public:
    using WX_MENUBAR::WX_MENUBAR;

    wxMenu* ReplacePopupMenuSilent( size_t aPos, wxMenu* aMenu, const wxString& aTitle )
    {
        wxFrame* savedFrame = m_menuBarFrame;
        m_menuBarFrame      = nullptr;
        wxMenu* oldMenu     = wxMenuBar::Replace( aPos, aMenu, aTitle );
        m_menuBarFrame      = savedFrame;
        return oldMenu;
    }
};


ACTION_MENU* getSharedOpenRecentMenu( FILE_HISTORY& aFileHistory, KICAD_MANAGER_CONTROL* aControlTool )
{
    static ACTION_MENU* s_openRecentMenu = nullptr;
    if( !s_openRecentMenu )
    {
        s_openRecentMenu = new ACTION_MENU( false, aControlTool );
        s_openRecentMenu->SetIcon( BITMAPS::recent );
        aFileHistory.UseMenu( s_openRecentMenu );
        aFileHistory.AddFilesToMenu();
        s_openRecentMenu->SetTitle( wxString::FromUTF8( "最近打开的工程" ) );
    }
    return s_openRecentMenu;
}

wxString FormatMenuShortcutLabel( LIXTEEN_WORKBENCH_HOST* aHost,
                                  const char*             aBaseUtf8,
                                  const char*             aWbHotkeyId,
                                  bool                    aForceParen = false )
{
    std::string key = aHost ? aHost->GetEffectiveShortcut( aWbHotkeyId ) : std::string();
    std::string out( aBaseUtf8 );
    if( !key.empty() )
    {
        if( !aForceParen && lixteen::workbench::IsSafeMenuAcceleratorShortcut( key ) )
            out += "\t" + key;
        else
            out += " (" + key + ")";
    }
    return wxString::FromUTF8( out );
}

// aDocKind: 0 = Welcome, 1 = Schematic, 2 = Pcb
void populateMenuBarColumns( const std::function<void( ACTION_MENU* )>& aAddLangListFn,
                             KICAD_MANAGER_CONTROL*                     aControlTool,
                             LIXTEEN_WORKBENCH_HOST*                    aHost,
                             FILE_HISTORY&                              aFileHistory,
                             ACTION_MENU*                               aOpenRecentMenu,
                             ACTION_MENU*                               fileMenu,
                             ACTION_MENU*                               editMenu,
                             ACTION_MENU*                               viewMenu,
                             ACTION_MENU*                               designMenu,
                             ACTION_MENU*                               settingsMenu,
                             ACTION_MENU*                               toolsMenu,
                             int                                        aDocKind )
{
    const bool isWelcome = ( aDocKind == 0 );
    const bool isSch     = ( aDocKind == 1 );
    const bool isPcb     = ( aDocKind == 2 );

    auto scMenuLabel = [&]( const char* aBaseUtf8, const char* aWbHotkeyId,
                            bool aForceParen = false ) -> wxString
    {
        return FormatMenuShortcutLabel( aHost, aBaseUtf8, aWbHotkeyId, aForceParen );
    };

    //-- File menu (AD + Allegro clean categorized hierarchy) ----------------
    ACTION_MENU* newMenu = new ACTION_MENU( false, aControlTool );
    newMenu->SetTitle( wxString::FromUTF8( "新建" ) );
    newMenu->SetIcon( BITMAPS::new_project );
    newMenu->Add( KICAD_MANAGER_ACTIONS::newProject, false,
                  wxString::FromUTF8( "新建工程..." ) );
    newMenu->Add( wxString::FromUTF8( "新建原理图图纸页..." ),
                  wxString::FromUTF8( "在当前工程中新建一张原理图图纸页" ),
                  ID_LIXTEEN_NEW_SCH_SHEET,
                  BITMAPS::add_hierarchical_subsheet );
    fileMenu->Add( newMenu );

    fileMenu->Add( KICAD_MANAGER_ACTIONS::openProject, false,
                   wxString::FromUTF8( "打开工程..." ) );

    wxMenuItem* recentItem = fileMenu->Add( aOpenRecentMenu->Clone() );
    if( recentItem )
        recentItem->Enable( aFileHistory.GetCount() > 0 );

    ACTION_MENU* importMenu = new ACTION_MENU( false, aControlTool );
    importMenu->SetTitle( wxString::FromUTF8( "导入外部工程" ) );
    importMenu->SetIcon( BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "智能识别导入文件 (支持多选合并)..." ),
                     wxString::FromUTF8( "自动识别 Altium / 嘉立创 / OrCAD / Allegro / PADS / Eagle，支持 Ctrl 同时多选原理图与 PCB" ),
                     ID_LIXTEEN_SMART_IMPORT_FILE,
                     BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "智能扫描导入目录..." ),
                     wxString::FromUTF8( "扫描外部工程目录，自动配对原理图与 PCB" ),
                     ID_LIXTEEN_SMART_IMPORT_DIR,
                     BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "组合导入 / 补充合并到当前工程..." ),
                     wxString::FromUTF8( "跨目录手动配对原理图与 PCB 合并为单个工程，或向当前工程补充导入原理图 / PCB" ),
                     ID_IMPORT_ALLEGRO_PROJECT,
                     BITMAPS::import_project );
    importMenu->AppendSeparator();
    importMenu->Add( wxString::FromUTF8( "Altium Designer (*.PrjPcb)..." ),
                     wxString::FromUTF8( "导入 Altium 多页原理图与 PCB 工程" ),
                     ID_IMPORT_ALTIUM_PROJECT,
                     BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "嘉立创 EDA 专业版 (*.epro)..." ),
                     wxString::FromUTF8( "导入嘉立创 EDA 专业版工程" ),
                     ID_IMPORT_EASYEDAPRO_PROJECT,
                     BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "嘉立创 EDA 标准版 (*.zip / *.json)..." ),
                     wxString::FromUTF8( "导入嘉立创 EDA 标准版多页原理图与 PCB" ),
                     ID_IMPORT_EASYEDA_PROJECT,
                     BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "Cadence (OrCAD 原理图 + Allegro PCB)..." ),
                     wxString::FromUTF8( "一步组合导入 OrCAD Capture (*.dsn) 与 Cadence Allegro (*.brd) 为单个工程，自动配对并支持多版本选择" ),
                     ID_IMPORT_ORCAD_PROJECT,
                     BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "PADS / PADS Logic (*.asc / *.txt)..." ),
                     wxString::FromUTF8( "导入 PADS Logic 原理图与 ASCII PCB" ),
                     ID_IMPORT_PADS_PROJECT,
                     BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "EAGLE CAD (*.sch / *.brd)..." ),
                     wxString::FromUTF8( "导入 EAGLE XML 原理图与 PCB" ),
                     ID_IMPORT_EAGLE_PROJECT,
                     BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "CADSTAR Archive (*.csa / *.cpa)..." ),
                     wxString::FromUTF8( "导入 CADSTAR Archive 原理图与 PCB" ),
                     ID_IMPORT_CADSTAR_ARCHIVE_PROJECT,
                     BITMAPS::import_project );
    importMenu->Add( wxString::FromUTF8( "gEDA / Lepton EDA..." ),
                     wxString::FromUTF8( "导入 gEDA / Lepton 工程" ),
                     ID_IMPORT_GEDA_PROJECT,
                     BITMAPS::import_project );
    fileMenu->Add( importMenu );

    fileMenu->AppendSeparator();
    fileMenu->Add( scMenuLabel( "保存", "lixteen.save_active_doc", true ),
                   wxString::FromUTF8( "保存当前激活的文档" ),
                   ID_LIXTEEN_SAVE_ACTIVE,
                   BITMAPS::save );
    fileMenu->Add( scMenuLabel( "全部保存", "lixteen.save_all_docs", true ),
                   wxString::FromUTF8( "保存全部修改过的原理图与 PCB" ),
                   ID_LIXTEEN_SAVE_ALL,
                   BITMAPS::save );
    fileMenu->Add( ACTIONS::saveAs, false, wxString::FromUTF8( "另存为..." ) );

    fileMenu->AppendSeparator();

    // Categorized AD-style Export / Fabrication / Assembly Outputs submenu
    ACTION_MENU* exportMenu = new ACTION_MENU( false, aControlTool );
    exportMenu->SetTitle( wxString::FromUTF8( "制板与导出" ) );
    exportMenu->SetIcon( BITMAPS::fabrication );
    if( isPcb || isWelcome )
    {
        exportMenu->Add( scMenuLabel( "一键制板包 (Gerber / 钻孔 / BOM / 坐标)...", "lixteen.export_fab_package" ),
                         wxString::FromUTF8( "一键生成制板厂所需 Gerber、钻孔、BOM 与贴片坐标" ),
                         ID_LIXTEEN_EXPORT_FAB_PACKAGE,
                         BITMAPS::fabrication );
    }
    exportMenu->Add( wxString::FromUTF8( "导出 Altium 工程 (.PrjPcb / .SchDoc / .PcbDoc)..." ),
                     wxString::FromUTF8( "导出为 Altium Designer ASCII 工程包" ),
                     ID_LIXTEEN_EXPORT_ALTIUM,
                     BITMAPS::export_file );
    exportMenu->AppendSeparator();

    ACTION_MENU* pdfOutMenu = new ACTION_MENU( false, aControlTool );
    pdfOutMenu->SetTitle( wxString::FromUTF8( "PDF 图纸输出" ) );
    pdfOutMenu->SetIcon( BITMAPS::file_pdf );
    if( isSch || isWelcome )
    {
        pdfOutMenu->Add( wxString::FromUTF8( "全套原理图 PDF..." ),
                         wxString::FromUTF8( "导出多页清晰原理图 PDF" ),
                         ID_LIXTEEN_EXPORT_SCH_PDF,
                         BITMAPS::file_pdf );
    }
    if( isPcb || isWelcome )
    {
        pdfOutMenu->Add( wxString::FromUTF8( "PCB 装配位号图 PDF..." ),
                         wxString::FromUTF8( "导出顶层/底层位号装配图 PDF" ),
                         ID_LIXTEEN_EXPORT_PCB_REFDES_PDF,
                         BITMAPS::file_pdf );
        pdfOutMenu->Add( wxString::FromUTF8( "PCB 分层图纸 PDF..." ),
                         wxString::FromUTF8( "逐层导出铜皮、丝印与阻焊图纸 PDF" ),
                         ID_LIXTEEN_EXPORT_PCB_LAYERED_PDF,
                         BITMAPS::file_pdf );
    }
    exportMenu->Add( pdfOutMenu );

    ACTION_MENU* bomMenu = new ACTION_MENU( false, aControlTool );
    bomMenu->SetTitle( wxString::FromUTF8( "装配清单 (BOM / 坐标)" ) );
    bomMenu->SetIcon( BITMAPS::file_bom );
    bomMenu->Add( wxString::FromUTF8( "导出标准 BOM 清单 (.csv)..." ),
                  wxString::FromUTF8( "导出标准化物料清单 BOM" ),
                  ID_LIXTEEN_EXPORT_BOM_CSV,
                  BITMAPS::file_bom );
    bomMenu->Add( wxString::FromUTF8( "导出 SMT 贴片坐标 (.csv)..." ),
                  wxString::FromUTF8( "导出标准 XY 贴片坐标 (CPL)" ),
                  ID_LIXTEEN_EXPORT_CPL_CSV,
                  BITMAPS::export_file );
    exportMenu->Add( bomMenu );

    if( isPcb || isWelcome )
    {
        ACTION_MENU* mechMenu = new ACTION_MENU( false, aControlTool );
        mechMenu->SetTitle( wxString::FromUTF8( "结构模型 (3D STEP / 2D DXF)" ) );
        mechMenu->SetIcon( BITMAPS::export_step );
        mechMenu->Add( wxString::FromUTF8( "导出整板 3D 模型 (.step)..." ),
                       wxString::FromUTF8( "导出含 3D 封装的 STEP 模型" ),
                       ID_LIXTEEN_EXPORT_PCB_STEP,
                       BITMAPS::export_step );
        mechMenu->Add( wxString::FromUTF8( "导出 2D 结构外框 (.dxf)..." ),
                       wxString::FromUTF8( "导出机械配合外框与安装孔 DXF" ),
                       ID_LIXTEEN_EXPORT_PCB_DXF,
                       BITMAPS::plot );
        exportMenu->Add( mechMenu );
    }

    exportMenu->AppendSeparator();
    exportMenu->Add( wxString::FromUTF8( "导出检查与 AI 审查报告..." ),
                     wxString::FromUTF8( "将规则检查与 AI 审查结果导出为报告" ),
                     ID_LIXTEEN_EXPORT_REPORT,
                     BITMAPS::export_file );

    ACTION_MENU* subExportMenu = new ACTION_MENU( false, aControlTool );
    subExportMenu->SetTitle( wxString::FromUTF8( "高级光绘 / 钻孔 / 网表设置" ) );
    subExportMenu->SetIcon( BITMAPS::plot );
    if( isSch || isWelcome )
    {
        subExportMenu->Add( wxString::FromUTF8( "原理图原生 BOM 工具..." ),
                            wxString::FromUTF8( "原生脚本导出原理图 BOM" ),
                            ID_LIXTEEN_SCH_BOM,
                            BITMAPS::post_bom );
        subExportMenu->Add( wxString::FromUTF8( "原理图绘图 (PDF / SVG / DXF)..." ),
                            wxString::FromUTF8( "自定义线宽与颜色映射输出" ),
                            ID_LIXTEEN_SCH_PLOT,
                            BITMAPS::plot );
        subExportMenu->Add( wxString::FromUTF8( "导出网表 (Netlist / SPICE)..." ),
                            wxString::FromUTF8( "导出 KiCad / SPICE 网表" ),
                            ID_LIXTEEN_SCH_NETLIST,
                            BITMAPS::netlist );
    }
    if( isWelcome )
        subExportMenu->AppendSeparator();
    if( isPcb || isWelcome )
    {
        subExportMenu->Add( wxString::FromUTF8( "PCB 光绘 / Gerber 设置..." ),
                            wxString::FromUTF8( "自定义各层 Gerber / PDF / DXF 光绘" ),
                            ID_LIXTEEN_PCB_PLOT,
                            BITMAPS::plot );
        subExportMenu->Add( wxString::FromUTF8( "钻孔文件与钻孔表..." ),
                            wxString::FromUTF8( "导出通孔/盲埋孔钻孔文件" ),
                            ID_LIXTEEN_PCB_DRILL,
                            BITMAPS::gerber_file );
        subExportMenu->Add( wxString::FromUTF8( "贴片坐标高级设置..." ),
                            wxString::FromUTF8( "自定义 POS 坐标格式" ),
                            ID_LIXTEEN_PCB_POS,
                            BITMAPS::export_file );
        subExportMenu->Add( wxString::FromUTF8( "3D 导出高级设置 (STEP / VRML)..." ),
                            wxString::FromUTF8( "带自定义原点的原生 3D 导出" ),
                            ID_LIXTEEN_PCB_STEP,
                            BITMAPS::three_d );
    }
    exportMenu->Add( subExportMenu );
    fileMenu->Add( exportMenu );

    ACTION_MENU* pagePrintMenu = new ACTION_MENU( false, aControlTool );
    pagePrintMenu->SetTitle( wxString::FromUTF8( "页面与打印" ) );
    pagePrintMenu->SetIcon( BITMAPS::print_button );
    pagePrintMenu->Add( wxString::FromUTF8( "图纸幅面与标题栏..." ),
                        wxString::FromUTF8( "设置纸张幅面与标题栏文字" ),
                        ID_LIXTEEN_PAGE_SETTINGS,
                        BITMAPS::sheetset );
    pagePrintMenu->Add( wxString::FromUTF8( "打印当前图纸..." ),
                        wxString::FromUTF8( "打印当前视图" ),
                        ID_LIXTEEN_PRINT_ACTIVE,
                        BITMAPS::print_button );
    fileMenu->Add( pagePrintMenu );

    fileMenu->Add( KICAD_MANAGER_ACTIONS::openProjectDirectory, false,
                   wxString::FromUTF8( "打开工程所在目录" ) );

    fileMenu->AppendSeparator();
    fileMenu->Add( scMenuLabel( "切换已打开工程", "lixteen.cycle_next_project" ),
                   wxString::FromUTF8( "在多个已打开工程之间切换" ),
                   ID_LIXTEEN_SWITCH_NEXT_PROJECT,
                   BITMAPS::open_project );
    fileMenu->Add( KICAD_MANAGER_ACTIONS::closeProject, false,
                   wxString::FromUTF8( "关闭当前工程" ) );
    fileMenu->Add( wxString::FromUTF8( "关闭全部工程" ),
                   wxString::FromUTF8( "关闭全部已打开工程" ),
                   ID_LIXTEEN_CLOSE_ALL_PROJECTS,
                   BITMAPS::trash );
    fileMenu->AddQuitOrClose( nullptr, wxS( "Lixteen EDA" ) );

    //-- Edit menu (AD + Allegro streamlined) --------------------------------
    editMenu->Add( wxString::FromUTF8( "撤销 (Ctrl+Z)" ),
                   wxString::FromUTF8( "撤销当前画布上一步编辑" ),
                   ID_LIXTEEN_EDIT_UNDO,
                   BITMAPS::undo );
    editMenu->Add( wxString::FromUTF8( "重做 (Ctrl+Y)" ),
                   wxString::FromUTF8( "恢复刚才撤销的操作" ),
                   ID_LIXTEEN_EDIT_REDO,
                   BITMAPS::redo );
    editMenu->Add( wxString::FromUTF8( "撤销上一轮 AI 修改" ),
                   wxString::FromUTF8( "回滚最近一轮 AI 批量改动" ),
                   ID_LIXTEEN_UNDO_AGENT_BATCH,
                   BITMAPS::undo );
    editMenu->AppendSeparator();
    editMenu->Add( wxString::FromUTF8( "剪切 (Ctrl+X)" ),
                   wxString::FromUTF8( "剪切选中对象" ),
                   ID_LIXTEEN_EDIT_CUT,
                   BITMAPS::cut );
    editMenu->Add( wxString::FromUTF8( "复制 (Ctrl+C)" ),
                   wxString::FromUTF8( "复制选中对象" ),
                   ID_LIXTEEN_EDIT_COPY,
                   BITMAPS::copy );
    if( isPcb )
    {
        editMenu->Add( wxString::FromUTF8( "带参考点复制 (Ctrl+Shift+C)" ),
                       wxString::FromUTF8( "以指定基准点复制，便于跨板或精确粘贴" ),
                       ID_LIXTEEN_PCB_COPY_WITH_REF,
                       BITMAPS::copy );
    }
    editMenu->Add( wxString::FromUTF8( "粘贴 (Ctrl+V)" ),
                   wxString::FromUTF8( "粘贴剪贴板对象" ),
                   ID_LIXTEEN_EDIT_PASTE,
                   BITMAPS::paste );
    if( isPcb )
    {
        editMenu->Add( wxString::FromUTF8( "特殊粘贴 (带网络/跨板 · Ctrl+Alt+V)" ),
                       wxString::FromUTF8( "保留原网络名粘贴，支持跨 PCB 复制粘贴" ),
                       ID_LIXTEEN_PCB_PASTE_SPECIAL,
                       BITMAPS::paste );
    }
    editMenu->Add( wxString::FromUTF8( "删除 (Del)" ),
                   wxString::FromUTF8( "删除当前选中对象" ),
                   ID_LIXTEEN_EDIT_DELETE,
                   BITMAPS::trash );
    editMenu->AppendSeparator();
    editMenu->Add( wxString::FromUTF8( "全选 (Ctrl+A)" ),
                   wxString::FromUTF8( "选中当前画布全部可编辑对象" ),
                   ID_LIXTEEN_EDIT_SELECT_ALL,
                   BITMAPS::select_w_layer );
    editMenu->Add( wxString::FromUTF8( "取消选择" ),
                   wxString::FromUTF8( "清除当前选中状态" ),
                   ID_LIXTEEN_EDIT_UNSELECT_ALL,
                   BITMAPS::cancel );
    editMenu->AppendSeparator();

    ACTION_MENU* findMenu = new ACTION_MENU( false, aControlTool );
    findMenu->SetTitle( wxString::FromUTF8( "查找与替换" ) );
    findMenu->SetIcon( BITMAPS::find );
    findMenu->Add( scMenuLabel( "快捷查找 (器件 / 网络 / 引脚)...", "lixteen.quick_find" ),
                   wxString::FromUTF8( "查找定位器件、网络或命令" ),
                   ID_LIXTEEN_QUICK_FIND,
                   BITMAPS::find );
    findMenu->Add( scMenuLabel( "全局网络查找侧边栏", "lixteen.toggle_global_net_pane" ),
                   wxString::FromUTF8( "列出全项目网络连接并跨页跳转" ),
                   ID_LIXTEEN_GLOBAL_NET_SEARCH,
                   BITMAPS::find );
    if( isSch || isWelcome )
    {
        findMenu->Add( wxString::FromUTF8( "原理图文本查找与替换..." ),
                       wxString::FromUTF8( "批量替换位号、参数值或网络标号" ),
                       ID_LIXTEEN_SCH_FIND_REPLACE,
                       BITMAPS::find_replace );
    }
    editMenu->Add( findMenu );

    if( isPcb )
    {
        ACTION_MENU* moveAlignMenu = new ACTION_MENU( false, aControlTool );
        moveAlignMenu->SetTitle( wxString::FromUTF8( "移动、对齐与阵列 (AD / Allegro)" ) );
        moveAlignMenu->SetIcon( BITMAPS::move );
        moveAlignMenu->Add( wxString::FromUTF8( "精确坐标移动 (Shift+M)..." ),
                            wxString::FromUTF8( "按 X/Y 增量或旋转角度精确移动对象" ),
                            ID_LIXTEEN_PCB_MOVE_EXACT,
                            BITMAPS::move );
        moveAlignMenu->Add( wxString::FromUTF8( "相对参考点定位 (Shift+P)..." ),
                            wxString::FromUTF8( "相对基准点精确摆放器件或过孔" ),
                            ID_LIXTEEN_PCB_POS_RELATIVE,
                            BITMAPS::move );
        moveAlignMenu->Add( wxString::FromUTF8( "创建过孔 / 器件阵列 (Ctrl+T)..." ),
                            wxString::FromUTF8( "快速生成矩形或圆形过孔/器件阵列" ),
                            ID_LIXTEEN_PCB_CREATE_ARRAY,
                            BITMAPS::add_via );
        moveAlignMenu->AppendSeparator();
        moveAlignMenu->Add( wxString::FromUTF8( "左对齐" ), wxString::FromUTF8( "选中对象左边缘对齐" ),
                            ID_LIXTEEN_PCB_ALIGN_LEFT, BITMAPS::align_items_left );
        moveAlignMenu->Add( wxString::FromUTF8( "右对齐" ), wxString::FromUTF8( "选中对象右边缘对齐" ),
                            ID_LIXTEEN_PCB_ALIGN_RIGHT, BITMAPS::align_items_right );
        moveAlignMenu->Add( wxString::FromUTF8( "顶对齐" ), wxString::FromUTF8( "选中对象顶边缘对齐" ),
                            ID_LIXTEEN_PCB_ALIGN_TOP, BITMAPS::align_items_top );
        moveAlignMenu->Add( wxString::FromUTF8( "底对齐" ), wxString::FromUTF8( "选中对象底边缘对齐" ),
                            ID_LIXTEEN_PCB_ALIGN_BOTTOM, BITMAPS::align_items_bottom );
        moveAlignMenu->Add( wxString::FromUTF8( "水平等距分布" ), wxString::FromUTF8( "选中对象水平均匀分布" ),
                            ID_LIXTEEN_PCB_DISTRIBUTE_H, BITMAPS::distribute_horizontal_centers );
        moveAlignMenu->Add( wxString::FromUTF8( "垂直等距分布" ), wxString::FromUTF8( "选中对象垂直均匀分布" ),
                            ID_LIXTEEN_PCB_DISTRIBUTE_V, BITMAPS::distribute_vertical_centers );
        editMenu->Add( moveAlignMenu );
    }

    if( isSch || isWelcome )
    {
        ACTION_MENU* schBatchEditMenu = new ACTION_MENU( false, aControlTool );
        schBatchEditMenu->SetTitle( wxString::FromUTF8( "批量修改 (原理图)" ) );
        schBatchEditMenu->SetIcon( BITMAPS::eeschema );
        schBatchEditMenu->Add( scMenuLabel( "器件参数与 BOM 批量更新...", "lixteen.open_param_manager", true ),
                               wxString::FromUTF8( "批量核对修改封装、参数与料号" ),
                               ID_LIXTEEN_SCH_PARAM_MANAGER,
                               BITMAPS::post_bom );
        schBatchEditMenu->Add( wxString::FromUTF8( "批量编辑器件属性表..." ),
                               wxString::FromUTF8( "表格化修改位号、参数与封装" ),
                               ID_LIXTEEN_SCH_EDIT_FIELDS,
                               BITMAPS::datasheet );
        schBatchEditMenu->Add( wxString::FromUTF8( "批量调整文字与线条样式..." ),
                               wxString::FromUTF8( "统一修改字号与颜色" ),
                               ID_LIXTEEN_SCH_EDIT_TEXT_GFX,
                               BITMAPS::text );
        schBatchEditMenu->Add( wxString::FromUTF8( "批量替换器件符号..." ),
                               wxString::FromUTF8( "批量更换同类器件符号" ),
                               ID_LIXTEEN_SCH_CHANGE_SYMBOLS,
                               BITMAPS::add_component );
        schBatchEditMenu->Add( wxString::FromUTF8( "修复符号库链接来源..." ),
                               wxString::FromUTF8( "重新绑定器件对应符号库" ),
                               ID_LIXTEEN_SCH_EDIT_LIB_LINKS,
                               BITMAPS::library_table );
        editMenu->Add( schBatchEditMenu );
    }

    if( isPcb || isWelcome )
    {
        ACTION_MENU* pcbBatchEditMenu = new ACTION_MENU( false, aControlTool );
        pcbBatchEditMenu->SetTitle( wxString::FromUTF8( "批量修改与清理 (PCB)" ) );
        pcbBatchEditMenu->SetIcon( BITMAPS::pcbnew );
        pcbBatchEditMenu->Add( wxString::FromUTF8( "批量改线宽与过孔..." ),
                               wxString::FromUTF8( "按网络或区域修改线宽与过孔" ),
                               ID_LIXTEEN_PCB_EDIT_TRACKS_VIAS,
                               BITMAPS::width_track_via );
        pcbBatchEditMenu->Add( wxString::FromUTF8( "批量改丝印文字与线条..." ),
                               wxString::FromUTF8( "统一调整丝印高度与线宽" ),
                               ID_LIXTEEN_PCB_EDIT_TEXT_GFX,
                               BITMAPS::text );
        pcbBatchEditMenu->Add( wxString::FromUTF8( "批量添加/调整泪滴..." ),
                               wxString::FromUTF8( "为焊盘与过孔一键生成泪滴" ),
                               ID_LIXTEEN_PCB_EDIT_TEARDROPS,
                               BITMAPS::add_via );
        pcbBatchEditMenu->Add( wxString::FromUTF8( "批量更换封装..." ),
                               wxString::FromUTF8( "批量替换为新版封装" ),
                               ID_LIXTEEN_PCB_CHANGE_FPS,
                               BITMAPS::module );
        pcbBatchEditMenu->Add( wxString::FromUTF8( "批量换层..." ),
                               wxString::FromUTF8( "将选中图元迁移到目标层" ),
                               ID_LIXTEEN_PCB_SWAP_LAYERS,
                               BITMAPS::swap_layer );
        pcbBatchEditMenu->AppendSeparator();
        pcbBatchEditMenu->Add( wxString::FromUTF8( "清理悬空走线与重复过孔..." ),
                               wxString::FromUTF8( "移除悬空残线与重叠过孔" ),
                               ID_LIXTEEN_PCB_CLEANUP_TRACKS,
                               BITMAPS::cleanup_tracks_and_vias );
        pcbBatchEditMenu->Add( wxString::FromUTF8( "清理重复图形与边框..." ),
                               wxString::FromUTF8( "修复外框闭合与零长线段" ),
                               ID_LIXTEEN_PCB_CLEANUP_GFX,
                               BITMAPS::trash );
        pcbBatchEditMenu->Add( wxString::FromUTF8( "按条件批量删除..." ),
                               wxString::FromUTF8( "按类型与层条件清理板内对象" ),
                               ID_LIXTEEN_PCB_GLOBAL_DELETE,
                               BITMAPS::trash );
        editMenu->Add( pcbBatchEditMenu );
    }

    wxString editCfgEnv;
    if( wxGetEnv( wxS( "KICAD_EDIT_ADVANCED_CFG" ), &editCfgEnv ); editCfgEnv == wxS( "1" ) )
    {
        editMenu->AppendSeparator();
        editMenu->Add( _( "Edit Advanced Config..." ),
                       _( "Edit advanced settings" ),
                       ID_EDIT_ADVANCED_CFG,
                       BITMAPS::editor );
    }

    //-- View menu (Clean categorized view & panels) -------------------------
    viewMenu->Add( wxString::FromUTF8( "欢迎主页" ),
                   wxString::FromUTF8( "显示工程概览主页" ),
                   ID_LIXTEEN_SWITCH_WELCOME,
                   BITMAPS::info );
    viewMenu->Add( scMenuLabel( "原理图", "lixteen.switch_sch" ),
                   wxString::FromUTF8( "打开或切换到原理图画布" ),
                   ID_LIXTEEN_SWITCH_SCH,
                   BITMAPS::eeschema );
    viewMenu->Add( scMenuLabel( "PCB", "lixteen.switch_pcb" ),
                   wxString::FromUTF8( "打开或切换到 PCB 画布" ),
                   ID_LIXTEEN_SWITCH_PCB,
                   BITMAPS::pcbnew );
    viewMenu->Add( scMenuLabel( "原理图 ⇄ PCB 联动定位跳转", "lixteen.cross_probe_shuttle" ),
                   wxString::FromUTF8( "立即切换到对应原理图/PCB 并居中锁定高亮当前选中器件、引脚或网络" ),
                   ID_LIXTEEN_CROSS_PROBE_SHUTTLE,
                   BITMAPS::select_same_sheet );
    if( isPcb || isWelcome )
    {
        viewMenu->Add( scMenuLabel( "3D 预览", "lixteen.open_3d_viewer" ),
                       wxString::FromUTF8( "三维查看当前 PCB 与器件装配" ),
                       ID_LIXTEEN_OPEN_3D_VIEWER,
                       BITMAPS::three_d );
    }

    ACTION_MENU* splitMenu = new ACTION_MENU( false, aControlTool );
    splitMenu->SetTitle( wxString::FromUTF8( "分屏对照布局" ) );
    splitMenu->AppendRadioItem( ID_LIXTEEN_SPLIT_SINGLE,
                                wxString::FromUTF8( "单视图 (默认)" ) );
    splitMenu->AppendRadioItem( ID_LIXTEEN_SPLIT_SCH_PCB,
                                scMenuLabel( "原理图 ⇄ PCB 左右双屏", "lixteen.toggle_split_view" ) );
    splitMenu->AppendRadioItem( ID_LIXTEEN_SPLIT_SCH_PCB_VERT,
                                wxString::FromUTF8( "原理图 ⇅ PCB 上下双屏" ) );
    splitMenu->AppendRadioItem( ID_LIXTEEN_SPLIT_DUAL_SCH,
                                wxString::FromUTF8( "双原理图左右对比" ) );
    splitMenu->AppendRadioItem( ID_LIXTEEN_SPLIT_TRIPLE,
                                wxString::FromUTF8( "双原理图 + PCB 三联视图" ) );
    viewMenu->Add( splitMenu );

    viewMenu->AppendSeparator();
    ACTION_MENU* zoomMenu = new ACTION_MENU( false, aControlTool );
    zoomMenu->SetTitle( wxString::FromUTF8( "缩放与聚焦" ) );
    zoomMenu->SetIcon( BITMAPS::zoom_fit_in_page );
    zoomMenu->Add( wxString::FromUTF8( "适配整张图纸 / 板卡" ),
                   wxString::FromUTF8( "居中缩放至整个设计" ),
                   ID_LIXTEEN_ZOOM_FIT,
                   BITMAPS::zoom_fit_in_page );
    zoomMenu->Add( wxString::FromUTF8( "聚焦到选中对象" ),
                   wxString::FromUTF8( "放大居中显示选中内容" ),
                   ID_LIXTEEN_ZOOM_SELECTION,
                   BITMAPS::zoom_selection );
    zoomMenu->Add( wxString::FromUTF8( "放大" ), wxString::FromUTF8( "放大视图" ),
                   ID_LIXTEEN_ZOOM_IN, BITMAPS::zoom_in );
    zoomMenu->Add( wxString::FromUTF8( "缩小" ), wxString::FromUTF8( "缩小视图" ),
                   ID_LIXTEEN_ZOOM_OUT, BITMAPS::zoom_out );
    zoomMenu->Add( ACTIONS::zoomRedraw, false, wxString::FromUTF8( "重绘刷新" ) );
    viewMenu->Add( zoomMenu );

    if( isSch || isPcb )
    {
        viewMenu->Add( wxString::FromUTF8( "切换全局大十字光标" ),
                       wxString::FromUTF8( "在全屏大十字与小十字光标间切换" ),
                       ID_LIXTEEN_TOGGLE_CROSSHAIR,
                       BITMAPS::cursor_shape );
    }

    if( isSch || isWelcome )
    {
        ACTION_MENU* schViewMenu = new ACTION_MENU( false, aControlTool );
        schViewMenu->SetTitle( wxString::FromUTF8( "原理图显示选项" ) );
        schViewMenu->SetIcon( BITMAPS::eeschema );
        schViewMenu->Add( wxString::FromUTF8( "显隐隐藏引脚" ),
                          wxString::FromUTF8( "显示或隐藏隐藏电源脚" ),
                          ID_LIXTEEN_SCH_TOGGLE_HIDDEN_PINS,
                          BITMAPS::hidden_pin );
        schViewMenu->Add( wxString::FromUTF8( "显隐附加属性字段" ),
                          wxString::FromUTF8( "显示或隐藏封装与料号字段" ),
                          ID_LIXTEEN_SCH_TOGGLE_HIDDEN_FIELDS,
                          BITMAPS::datasheet );
        schViewMenu->Add( wxString::FromUTF8( "显隐网络类规则标记" ),
                          wxString::FromUTF8( "显示或隐藏规则指令框" ),
                          ID_LIXTEEN_SCH_TOGGLE_DIRECTIVES,
                          BITMAPS::add_glabel );
        schViewMenu->Add( wxString::FromUTF8( "显隐 ERC 错误标记" ),
                          wxString::FromUTF8( "显示或隐藏电气检查箭头" ),
                          ID_LIXTEEN_SCH_TOGGLE_ERC_MARKERS,
                          BITMAPS::erc );
        viewMenu->Add( schViewMenu );
    }

    if( isPcb || isWelcome )
    {
        ACTION_MENU* pcbViewMenu = new ACTION_MENU( false, aControlTool );
        pcbViewMenu->SetTitle( wxString::FromUTF8( "PCB 显示与覆铜" ) );
        pcbViewMenu->SetIcon( BITMAPS::pcbnew );
        pcbViewMenu->Add( wxString::FromUTF8( "正反面镜像翻转" ),
                          wxString::FromUTF8( "背面透视视角查看底层" ),
                          ID_LIXTEEN_PCB_FLIP_BOARD,
                          BITMAPS::flip_board );
        pcbViewMenu->Add( wxString::FromUTF8( "单层高对比度显示" ),
                          wxString::FromUTF8( "暗化非当前布线层" ),
                          ID_LIXTEEN_PCB_HIGH_CONTRAST,
                          BITMAPS::contrast_mode );
        pcbViewMenu->Add( wxString::FromUTF8( "显隐全板飞线" ),
                          wxString::FromUTF8( "开关未连接网络飞线" ),
                          ID_LIXTEEN_PCB_TOGGLE_RATSNEST,
                          BITMAPS::general_ratsnest );
        pcbViewMenu->AppendSeparator();
        pcbViewMenu->Add( wxString::FromUTF8( "覆铜显示：实心填充" ),
                          wxString::FromUTF8( "显示完整覆铜区域" ),
                          ID_LIXTEEN_PCB_ZONE_FILLED,
                          BITMAPS::show_zone );
        pcbViewMenu->Add( wxString::FromUTF8( "覆铜显示：仅轮廓" ),
                          wxString::FromUTF8( "仅显示铜皮边框" ),
                          ID_LIXTEEN_PCB_ZONE_OUTLINE,
                          BITMAPS::show_zone_disable );
        pcbViewMenu->AppendSeparator();
        pcbViewMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_PCB_BOTTOM_LAYERS,
                                      wxString::FromUTF8( "显示底部板层栏" ) );
        viewMenu->Add( pcbViewMenu );
    }

    viewMenu->AppendSeparator();
    ACTION_MENU* panelsMenu = new ACTION_MENU( false, aControlTool );
    panelsMenu->SetTitle( wxString::FromUTF8( "工作台面板" ) );
    panelsMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_PROJECT_TREE,
                                 wxString::FromUTF8( "工程目录栏" ) );
    panelsMenu->AppendCheckItem( ID_SHOW_LIXTEEN_CHECK_INSPECTOR_PANE,
                                 scMenuLabel( "ERC / DRC 检查栏", "lixteen.toggle_check_inspector_pane" ) );
    panelsMenu->AppendCheckItem( ID_SHOW_LIXTEEN_GLOBAL_NET_PANE,
                                 scMenuLabel( "全局网络查找栏", "lixteen.toggle_global_net_pane" ) );
    panelsMenu->AppendCheckItem( ID_SHOW_LIXTEEN_AGENT_PANE,
                                 scMenuLabel( "AI 设计助手栏", "lixteen.toggle_ai_pane" ) );
    panelsMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_PROPERTIES_PANE,
                                 wxString::FromUTF8( "属性与元件库栏" ) );
    if( isPcb || isWelcome )
    {
        panelsMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_LAYERS_PANE,
                                     wxString::FromUTF8( "PCB 图层与外观栏" ) );
        panelsMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_PCB_BOTTOM_LAYERS,
                                     wxString::FromUTF8( "PCB 底部板层栏" ) );
    }
    panelsMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_SELECTION_FILTER,
                                 wxString::FromUTF8( "选择筛选器" ) );
    panelsMenu->AppendCheckItem( ID_SHOW_LIXTEEN_MESSAGES_PANE,
                                 wxString::FromUTF8( "底部消息栏" ) );
    panelsMenu->Add( KICAD_MANAGER_ACTIONS::showLocalHistory, ACTION_MENU::CHECK,
                     wxString::FromUTF8( "本地历史版本记录" ) );
    panelsMenu->AppendSeparator();

    ACTION_MENU* dockPosMenu = new ACTION_MENU( false, aControlTool );
    dockPosMenu->SetTitle( wxString::FromUTF8( "停靠位置调整" ) );
    static constexpr const char* kDockPaneLabels[] = {
        "工程目录栏",
        "ERC / DRC 检查栏",
        "底部消息栏",
        "全局网络查找栏",
        "AI 设计助手栏",
        "属性与元件库栏",
        "PCB 图层与外观栏",
    };
    static constexpr const char* kDockDirLabels[] = {
        "并入左侧单栏",
        "停靠右侧",
        "停靠底部",
        "独立浮动窗口",
    };
    for( int p = 0; p < 7; ++p )
    {
        if( p == 6 && isSch )
            continue;
        ACTION_MENU* pMenu = new ACTION_MENU( false, aControlTool );
        pMenu->SetTitle( wxString::FromUTF8( kDockPaneLabels[p] ) );
        for( int d = 0; d < 4; ++d )
        {
            if( d == 2 )
                continue;  // 底栏固定保留给原理图页码 / PCB 板层与坐标栅格
            pMenu->AppendRadioItem( ID_LIXTEEN_DOCK_FIRST + p * 4 + d,
                                    wxString::FromUTF8( kDockDirLabels[d] ) );
        }
        dockPosMenu->Add( pMenu );
    }
    panelsMenu->Add( dockPosMenu );
    panelsMenu->Add( wxString::FromUTF8( "恢复默认布局" ),
                     wxString::FromUTF8( "还原默认面板布局" ),
                     ID_LIXTEEN_RESET_WORKBENCH_LAYOUT,
                     BITMAPS::undo );
    viewMenu->Add( panelsMenu );

    ACTION_MENU* themeMenu = new ACTION_MENU( false, aControlTool );
    themeMenu->SetTitle( wxString::FromUTF8( "主题与字体" ) );
    themeMenu->AppendRadioItem( ID_LIXTEEN_THEME_LIGHT,
                                wxString::FromUTF8( "亮色" ) );
    themeMenu->AppendRadioItem( ID_LIXTEEN_THEME_DARK,
                                wxString::FromUTF8( "暗色" ) );
    themeMenu->AppendRadioItem( ID_LIXTEEN_THEME_EYECARE,
                                wxString::FromUTF8( "护眼" ) );
    themeMenu->AppendSeparator();
    themeMenu->Append( ID_LIXTEEN_UI_FONT_SLIDER,
                       wxString::FromUTF8( "无级调节界面字号 (9–14pt 滑动条)..." ) );
    themeMenu->Append( ID_LIXTEEN_UI_FONT_INCREASE,
                       wxString::FromUTF8( "增大界面字号 (+0.5pt)" ) );
    themeMenu->Append( ID_LIXTEEN_UI_FONT_DECREASE,
                       wxString::FromUTF8( "减小界面字号 (-0.5pt)" ) );
    themeMenu->Append( ID_LIXTEEN_UI_FONT_RESET,
                       wxString::FromUTF8( "恢复默认界面字号 (按分辨率自适应)" ) );
    themeMenu->AppendSeparator();

    const auto& fonts = LIXTEEN_WORKBENCH_HOST::SupportedCanvasFonts();
    for( size_t i = 0; i < fonts.size() && i < 16; ++i )
    {
        std::string lbl = fonts[i];
        if( fonts[i] == "Sarasa UI SC" )
            lbl += " (更纱黑体 · 默认)";
        else if( fonts[i] == "Microsoft YaHei" )
            lbl += " (微软雅黑)";

        themeMenu->AppendRadioItem( ID_LIXTEEN_FONT_FIRST + static_cast<int>( i ),
                                    wxString::FromUTF8( lbl ) );
    }

    themeMenu->AppendSeparator();
    themeMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_COMPACT_TOOLBARS,
                                wxString::FromUTF8( "隐藏底部状态栏" ) );
    viewMenu->Add( themeMenu );

    //-- Design menu (AD Design + Allegro Setup/Route clean grouping) --------
    if( isSch )
    {
        designMenu->Add( scMenuLabel( "更新到 PCB...", "lixteen.sync_sch_to_pcb", true ),
                         wxString::FromUTF8( "将原理图器件与网络同步到 PCB" ),
                         ID_LIXTEEN_SYNC_ECO,
                         BITMAPS::export_to_pcbnew );
        designMenu->AppendSeparator();

        ACTION_MENU* schRulesMenu = new ACTION_MENU( false, aControlTool );
        schRulesMenu->SetTitle( wxString::FromUTF8( "原理图规则" ) );
        schRulesMenu->SetIcon( BITMAPS::config );
        schRulesMenu->Add( wxString::FromUTF8( "图纸与编号规则..." ),
                           wxString::FromUTF8( "配置图纸、编号与工程变量" ),
                           ID_LIXTEEN_OPEN_SCH_SETUP, BITMAPS::config );
        schRulesMenu->Add( wxString::FromUTF8( "网络对与阻抗..." ),
                           wxString::FromUTF8( "设置网络类、导线颜色与目标阻抗" ),
                           ID_LIXTEEN_OPEN_SCH_SETUP_NETCLASSES, BITMAPS::add_glabel );
        schRulesMenu->Add( wxString::FromUTF8( "ERC 检查级别..." ),
                           wxString::FromUTF8( "设置 ERC 报错、警告或忽略级别" ),
                           ID_LIXTEEN_OPEN_SCH_SETUP_ERC, BITMAPS::erc );
        schRulesMenu->Add( wxString::FromUTF8( "引脚冲突矩阵..." ),
                           wxString::FromUTF8( "设置引脚电气类型互连矩阵" ),
                           ID_LIXTEEN_OPEN_SCH_SETUP_PINMAP, BITMAPS::pin_show_etype );
        designMenu->Add( schRulesMenu );

        designMenu->Add( wxString::FromUTF8( "运行 ERC 检查 (F7)" ),
                         wxString::FromUTF8( "检查原理图电气连接规则" ),
                         ID_LIXTEEN_RUN_ERC_ONLY,
                         BITMAPS::erc );
        designMenu->AppendSeparator();
        designMenu->Add( wxString::FromUTF8( "位号自动编号..." ),
                         wxString::FromUTF8( "自动分配器件位号" ),
                         ID_LIXTEEN_ANNOTATE_SCH,
                         BITMAPS::annotate );
        designMenu->Add( wxString::FromUTF8( "批量分配封装..." ),
                         wxString::FromUTF8( "批量匹配器件封装" ),
                         ID_LIXTEEN_ASSIGN_FOOTPRINTS,
                         BITMAPS::module );
        designMenu->Add( scMenuLabel( "器件选型库...", "lixteen.open_parts_db", true ),
                         wxString::FromUTF8( "检索元器件并生成 BOM" ),
                         ID_LIXTEEN_PARTS_DB_CENTER,
                         BITMAPS::module );
        designMenu->Add( wxString::FromUTF8( "刷新符号样式..." ),
                         wxString::FromUTF8( "从符号库更新原理图符号" ),
                         ID_LIXTEEN_SCH_UPDATE_SYMBOLS,
                         BITMAPS::reload );
        designMenu->AppendSeparator();
        designMenu->Add( wxString::FromUTF8( "2D 测量" ),
                         wxString::FromUTF8( "测量原理图两点距离与坐标差" ),
                         ID_LIXTEEN_MEASURE_TOOL,
                         BITMAPS::measurement );
        designMenu->Add( wxString::FromUTF8( "电路仿真 (SPICE)..." ),
                         wxString::FromUTF8( "运行电路仿真分析" ),
                         ID_LIXTEEN_SCH_SIMULATOR,
                         BITMAPS::simulator );
    }
    else if( isPcb )
    {
        ACTION_MENU* ecoMenu = new ACTION_MENU( false, aControlTool );
        ecoMenu->SetTitle( wxString::FromUTF8( "设计同步 (ECO)" ) );
        ecoMenu->SetIcon( BITMAPS::export_to_pcbnew );
        ecoMenu->Add( scMenuLabel( "从原理图更新到 PCB...", "lixteen.sync_sch_to_pcb", true ),
                      wxString::FromUTF8( "将原理图器件、网络与规则同步到 PCB" ),
                      ID_LIXTEEN_SYNC_ECO, BITMAPS::export_to_pcbnew );
        ecoMenu->Add( wxString::FromUTF8( "反向更新回原理图..." ),
                      wxString::FromUTF8( "将 PCB 修改同步回原理图" ),
                      ID_LIXTEEN_REVERSE_ECO, BITMAPS::update_pcb_from_sch );
        ecoMenu->Add( wxString::FromUTF8( "从封装库刷新板载封装..." ),
                      wxString::FromUTF8( "更新板上已有器件封装" ),
                      ID_LIXTEEN_PCB_UPDATE_FPS, BITMAPS::reload );
        designMenu->Add( ecoMenu );

        ACTION_MENU* pcbRulesMenu = new ACTION_MENU( false, aControlTool );
        pcbRulesMenu->SetTitle( wxString::FromUTF8( "规则与层叠 (AD / Allegro)" ) );
        pcbRulesMenu->SetIcon( BITMAPS::drc );
        pcbRulesMenu->Add( wxString::FromUTF8( "安全间距与铺铜连接 (AD 矩阵)..." ),
                           wxString::FromUTF8( "7×7 对象间距矩阵、热焊盘/全连接铺铜与制板底线" ),
                           ID_LIXTEEN_OPEN_BOARD_SETUP_CONSTRAINTS, BITMAPS::drc );
        pcbRulesMenu->Add( wxString::FromUTF8( "网络对与阻抗 (Allegro 约束视图)..." ),
                           wxString::FromUTF8( "全板网络约束总览、差分对与实时叠构阻抗计算" ),
                           ID_LIXTEEN_OPEN_BOARD_SETUP_NETCLASSES, BITMAPS::width_track_via );
        pcbRulesMenu->Add( wxString::FromUTF8( "线宽、过孔与盲埋孔..." ),
                           wxString::FromUTF8( "盲埋孔/HDI 微孔快捷配置与常用线宽过孔预设" ),
                           ID_LIXTEEN_OPEN_BOARD_SETUP_TRACKS, BITMAPS::width_track );
        pcbRulesMenu->Add( wxString::FromUTF8( "等长组与 xSignal (跨串阻/过孔 Z 轴)..." ),
                           wxString::FromUTF8( "端到端 Pin-to-Pin xSignal 与高速等长组管理" ),
                           ID_LIXTEEN_OPEN_BOARD_SETUP_XSIGNALS, BITMAPS::ps_tune_length );
        pcbRulesMenu->Add( wxString::FromUTF8( "器件与图纸分组..." ),
                           wxString::FromUTF8( "按图纸或 PCB 器件浏览一键创建元件类" ),
                           ID_LIXTEEN_OPEN_BOARD_SETUP_COMPCLASSES, BITMAPS::module );
        pcbRulesMenu->AppendSeparator();
        pcbRulesMenu->Add( wxString::FromUTF8( "层叠设置 (多铜层 / 嘉立创叠构)..." ),
                           wxString::FromUTF8( "铜层数量、介质厚度与板材参数" ),
                           ID_LIXTEEN_OPEN_BOARD_SETUP_STACKUP, BITMAPS::layers_manager );
        pcbRulesMenu->Add( wxString::FromUTF8( "DRC 检查级别..." ),
                           wxString::FromUTF8( "设置各项 DRC 规则为错误/警告/忽略" ),
                           ID_LIXTEEN_OPEN_BOARD_SETUP_DRC, BITMAPS::erc );
        pcbRulesMenu->Add( wxString::FromUTF8( "自定义规则 (.kicad_dru)..." ),
                           wxString::FromUTF8( "编写高级条件表达式规则" ),
                           ID_LIXTEEN_OPEN_BOARD_SETUP_DRU, BITMAPS::editor );
        designMenu->Add( pcbRulesMenu );

        designMenu->AppendSeparator();

        ACTION_MENU* drcMenu = new ACTION_MENU( false, aControlTool );
        drcMenu->SetTitle( wxString::FromUTF8( "设计规则检查 (DRC)" ) );
        drcMenu->SetIcon( BITMAPS::drc );
        drcMenu->Add( wxString::FromUTF8( "运行 DRC 检查 (F7)" ),
                      wxString::FromUTF8( "检查间距、开路/短路与阻抗规则" ),
                      ID_LIXTEEN_RUN_DRC_ONLY, BITMAPS::drc );
        drcMenu->Add( wxString::FromUTF8( "一键清除在线 DRC" ),
                      wxString::FromUTF8( "清除当前 PCB 在线 DRC 标记" ),
                      ID_LIXTEEN_CLEAR_PCB_DRC, BITMAPS::trash );
        drcMenu->Add( scMenuLabel( "联合检查 (ERC + DRC)", "lixteen.run_erc_drc", true ),
                      wxString::FromUTF8( "同时运行原理图 ERC 与 PCB DRC" ),
                      ID_LIXTEEN_RUN_ERC_DRC, BITMAPS::drc );
        designMenu->Add( drcMenu );

        ACTION_MENU* pourMenu = new ACTION_MENU( false, aControlTool );
        pourMenu->SetTitle( wxString::FromUTF8( "覆铜与泪滴" ) );
        pourMenu->SetIcon( BITMAPS::fill_zone );
        pourMenu->Add( wxString::FromUTF8( "重填全部覆铜 (B)" ),
                       wxString::FromUTF8( "重新灌注全板覆铜" ),
                       ID_LIXTEEN_PCB_FILL_ZONES, BITMAPS::fill_zone );
        pourMenu->Add( wxString::FromUTF8( "隐藏全部覆铜 (Ctrl+B)" ),
                       wxString::FromUTF8( "隐藏铜皮填充以便查线" ),
                       ID_LIXTEEN_PCB_UNFILL_ZONES, BITMAPS::zone_unfill );
        pourMenu->Add( wxString::FromUTF8( "覆铜区域管理..." ),
                       wxString::FromUTF8( "管理覆铜网络与优先级" ),
                       ID_LIXTEEN_PCB_ZONES_MANAGER, BITMAPS::add_zone );
        pourMenu->Add( wxString::FromUTF8( "生成/调整焊盘泪滴..." ),
                       wxString::FromUTF8( "为焊盘与过孔生成泪滴" ),
                       ID_LIXTEEN_PCB_EDIT_TEARDROPS, BITMAPS::add_via );
        designMenu->Add( pourMenu );

        ACTION_MENU* measMenu = new ACTION_MENU( false, aControlTool );
        measMenu->SetTitle( wxString::FromUTF8( "测量、单位与统计" ) );
        measMenu->SetIcon( BITMAPS::measurement );
        measMenu->Add( wxString::FromUTF8( "2D 测量 (Ctrl+Shift+M)" ),
                       wxString::FromUTF8( "测量两点距离、角度与抓取中心" ),
                       ID_LIXTEEN_MEASURE_TOOL, BITMAPS::measurement );
        measMenu->Add( wxString::FromUTF8( "切换单位 (mm ⇄ mil)" ),
                       wxString::FromUTF8( "一键切换 PCB 画布单位" ),
                       ID_LIXTEEN_TOGGLE_PCB_UNITS, BITMAPS::unit_mm );
        measMenu->Add( wxString::FromUTF8( "mm ⇄ mil 换算器..." ),
                       wxString::FromUTF8( "毫米、密耳与铜厚换算" ),
                       ID_LIXTEEN_UNIT_CONVERTER, BITMAPS::info );
        measMenu->Add( wxString::FromUTF8( "板卡统计..." ),
                       wxString::FromUTF8( "查看板框尺寸、过孔数与总走线长" ),
                       ID_LIXTEEN_PCB_BOARD_STATS, BITMAPS::info );
        designMenu->Add( measMenu );

        designMenu->AppendSeparator();
        designMenu->Add( scMenuLabel( "封装与元器件库...", "lixteen.open_parts_db", true ),
                         wxString::FromUTF8( "检索封装、3D 模型与物料数据" ),
                         ID_LIXTEEN_PARTS_DB_CENTER,
                         BITMAPS::module );
    }
    else
    {
        designMenu->Add( scMenuLabel( "同步到 PCB...", "lixteen.sync_sch_to_pcb", true ),
                         wxString::FromUTF8( "将原理图同步到 PCB" ),
                         ID_LIXTEEN_SYNC_ECO,
                         BITMAPS::export_to_pcbnew );
        designMenu->Add( scMenuLabel( "联合检查 (ERC + DRC)", "lixteen.run_erc_drc", true ),
                         wxString::FromUTF8( "检查原理图 ERC 与 PCB DRC" ),
                         ID_LIXTEEN_RUN_ERC_DRC,
                         BITMAPS::erc );
        designMenu->Add( wxString::FromUTF8( "原理图规则设置..." ),
                         wxString::FromUTF8( "配置原理图编号、网络类与 ERC 规则" ),
                         ID_LIXTEEN_OPEN_SCH_SETUP,
                         BITMAPS::eeschema );
        designMenu->Add( wxString::FromUTF8( "PCB 规则与层叠..." ),
                         wxString::FromUTF8( "配置 PCB 层叠、网络对、xSignal 与 DRC 规则" ),
                         ID_LIXTEEN_OPEN_BOARD_SETUP,
                         BITMAPS::pcbnew );
        designMenu->AppendSeparator();
        designMenu->Add( scMenuLabel( "器件选型库...", "lixteen.open_parts_db", true ),
                         wxString::FromUTF8( "管理封装、物料与 BOM" ),
                         ID_LIXTEEN_PARTS_DB_CENTER,
                         BITMAPS::module );
    }

    //-- Settings menu (Clean Preferences + 5 EDA Migration Profiles) --------
    settingsMenu->Add( wxString::FromUTF8( "通用设置..." ),
                       wxString::FromUTF8( "软件通用界面、缩放与自动保存偏好" ),
                       ID_LIXTEEN_OPEN_COMMON_PREFS,
                       BITMAPS::preference );
    if( isSch || isWelcome )
    {
        settingsMenu->Add( wxString::FromUTF8( "原理图设置..." ),
                           wxString::FromUTF8( "原理图配色、栅格与绘制偏好" ),
                           ID_LIXTEEN_OPEN_SCH_PREFS,
                           BITMAPS::eeschema );
    }
    if( isPcb || isWelcome )
    {
        settingsMenu->Add( wxString::FromUTF8( "PCB 设置..." ),
                           wxString::FromUTF8( "PCB 显示、交互与 3D 偏好" ),
                           ID_LIXTEEN_OPEN_PCB_PREFS,
                           BITMAPS::pcbnew );
        settingsMenu->Add( wxString::FromUTF8( "交互布线器偏好..." ),
                           wxString::FromUTF8( "推挤布线、避让过孔与拐角模式" ),
                           ID_LIXTEEN_OPEN_PCB_ROUTER_SETTINGS,
                           BITMAPS::ps_router );
    }
    if( isSch )
    {
        settingsMenu->AppendSeparator();
        settingsMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_FP_BADGE,
                                       wxString::FromUTF8( "显示器件封装角标" ) );
        settingsMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_QUICK_PARTS_BAR,
                                       wxString::FromUTF8( "显示快捷器件条" ) );
    }

    settingsMenu->AppendSeparator();

    ACTION_MENU* interactionMenu = new ACTION_MENU( false, aControlTool );
    interactionMenu->SetTitle( wxString::FromUTF8( "操作习惯与迁移预设 (0 学习成本)" ) );
    interactionMenu->SetIcon( BITMAPS::hotkeys );
    interactionMenu->AppendRadioItem( ID_LIXTEEN_HOTKEY_AD,
                                      wxString::FromUTF8( "Altium Designer 习惯 (默认 · 空格旋转/右键平移)" ) );
    interactionMenu->AppendRadioItem( ID_LIXTEEN_HOTKEY_ALLEGRO,
                                      wxString::FromUTF8( "Cadence Allegro 习惯 (F3布线/F4移动/ix iy坐标)" ) );
    interactionMenu->AppendRadioItem( ID_LIXTEEN_HOTKEY_PADS,
                                      wxString::FromUTF8( "PADS 习惯 (F2走线/Ctrl+E移动/Ctrl+R旋转)" ) );
    interactionMenu->AppendRadioItem( ID_LIXTEEN_HOTKEY_LCEDA,
                                      wxString::FromUTF8( "立创 EDA 习惯 (W连线/Alt+W布线/空格旋转)" ) );
    interactionMenu->AppendRadioItem( ID_LIXTEEN_HOTKEY_KICAD,
                                      wxString::FromUTF8( "KiCad 原生习惯" ) );
    interactionMenu->AppendSeparator();
    interactionMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_RIGHT_DRAG_PAN,
                                      wxString::FromUTF8( "右键拖动平移画布" ) );
    interactionMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_CROSS_PROBE,
                                      wxString::FromUTF8( "原理图 ⇄ PCB 交叉高亮与 3D 同步" ) );
    settingsMenu->Add( interactionMenu );

    settingsMenu->Add( scMenuLabel( "快捷键中心...", "lixteen.open_hotkeys_dialog" ),
                       wxString::FromUTF8( "统一查看与自定义全部快捷键" ),
                       ID_LIXTEEN_CUSTOM_HOTKEYS,
                       BITMAPS::hotkeys );
    settingsMenu->Add( wxString::FromUTF8( "AI 模型与密钥..." ),
                       wxString::FromUTF8( "配置大模型接入、参考资料路径与密钥" ),
                       ID_LIXTEEN_AI_SETTINGS,
                       BITMAPS::preference );

    settingsMenu->AppendSeparator();
    ACTION_MENU* libPathsMenu = new ACTION_MENU( false, aControlTool );
    libPathsMenu->SetTitle( wxString::FromUTF8( "库表与环境变量" ) );
    libPathsMenu->SetIcon( BITMAPS::library_table );
    libPathsMenu->Add( ACTIONS::showSymbolLibTable, false,
                       wxString::FromUTF8( "符号库表管理..." ) );
    libPathsMenu->Add( ACTIONS::showFootprintLibTable, false,
                       wxString::FromUTF8( "封装库表管理..." ) );
    libPathsMenu->Add( ACTIONS::configurePaths, false,
                       wxString::FromUTF8( "路径与环境变量..." ) );
    settingsMenu->Add( libPathsMenu );

    //-- Tools & AI menu (Clean grouped engineering tools) -------------------
    toolsMenu->Add( scMenuLabel( "命令面板 / 坐标指令 (mx/ix)...", "lixteen.command_palette" ),
                    wxString::FromUTF8( "执行任意命令或直接输入 mx/my/ix/iy/xy 坐标指令" ),
                    ID_LIXTEEN_COMMAND_PALETTE,
                    BITMAPS::find );
    toolsMenu->AppendSeparator();
    toolsMenu->Add( scMenuLabel( "AI 智能设计审查", "lixteen.ai_design_review" ),
                    wxString::FromUTF8( "对原理图或 PCB 执行深度工程规范审查" ),
                    ID_LIXTEEN_RUN_AI_CHECK,
                    BITMAPS::erc );
    toolsMenu->Add( scMenuLabel( "AI 设计助手对话栏", "lixteen.toggle_ai_pane" ),
                    wxString::FromUTF8( "展开或收起右侧 AI 设计助手" ),
                    ID_SHOW_LIXTEEN_AGENT_PANE,
                    BITMAPS::editor );
    toolsMenu->AppendCheckItem( ID_LIXTEEN_TOGGLE_MCP_SERVER,
                                wxString::FromUTF8( "启用外部 MCP 接口 (Antigravity / Codex)" ),
                                wxString::FromUTF8( "允许桌面 AI 工具直接联动当前工程" ) );

    toolsMenu->AppendSeparator();
    toolsMenu->Add( KICAD_MANAGER_ACTIONS::showCalculator, false,
                    wxString::FromUTF8( "硬件工程计算器 (RC/分压/滤波/DCDC/阻抗/换算)..." ) );
    toolsMenu->Add( wxString::FromUTF8( "多物理场仿真 (SI / PI / 热 / RF)..." ),
                    wxString::FromUTF8( "运行信号完整性、电源完整性、热分布与射频仿真" ),
                    ID_LIXTEEN_MULTIPHYSICS_SIM,
                    BITMAPS::simulator );

    ACTION_MENU* advToolsMenu = new ACTION_MENU( false, aControlTool );
    advToolsMenu->SetTitle( wxString::FromUTF8( "独立编辑器与辅助工具" ) );
    advToolsMenu->SetIcon( BITMAPS::tools );
    advToolsMenu->Add( KICAD_MANAGER_ACTIONS::editSymbols, false,
                       wxString::FromUTF8( "符号库编辑器" ) );
    advToolsMenu->Add( KICAD_MANAGER_ACTIONS::editFootprints, false,
                       wxString::FromUTF8( "封装库编辑器" ) );
    if( isPcb || isWelcome )
    {
        advToolsMenu->Add( KICAD_MANAGER_ACTIONS::viewGerbers, false,
                           wxString::FromUTF8( "Gerber 光绘查看器" ) );
    }
    advToolsMenu->AppendSeparator();
    advToolsMenu->Add( KICAD_MANAGER_ACTIONS::convertImage, false,
                       wxString::FromUTF8( "位图转丝印/封装..." ) );
    advToolsMenu->Add( KICAD_MANAGER_ACTIONS::editDrawingSheet, false,
                       wxString::FromUTF8( "图框与标题栏模板编辑器" ) );
    advToolsMenu->Add( wxString::FromUTF8( "文本编辑器打开工程文件..." ),
                       wxString::FromUTF8( "查看底层工程配置文件" ),
                       ID_EDIT_LOCAL_FILE_IN_TEXT_EDITOR,
                       BITMAPS::editor );
    advToolsMenu->AppendSeparator();
    if( aAddLangListFn )
        aAddLangListFn( advToolsMenu );
    toolsMenu->Add( advToolsMenu );
}
} // namespace


void KICAD_MANAGER_FRAME::doReCreateMenuBar()
{
    KICAD_MANAGER_CONTROL* controlTool = m_toolManager->GetTool<KICAD_MANAGER_CONTROL>();
    wxMenuBar*             oldMenuBar  = GetMenuBar();
    WX_MENUBAR*            menuBar     = new LIXTEEN_MANAGER_MENUBAR();

    auto scMenuLabel = [&]( const char* aBaseUtf8, const char* aWbHotkeyId,
                            bool aForceParen = false ) -> wxString
    {
        return FormatMenuShortcutLabel( m_lixteenHost.get(), aBaseUtf8, aWbHotkeyId, aForceParen );
    };

    FILE_HISTORY& fileHistory = GetFileHistory();
    fileHistory.SetClearText( wxString::FromUTF8( "清空最近工程记录" ) );
    ACTION_MENU* openRecentMenu = getSharedOpenRecentMenu( fileHistory, controlTool );

    // Release any detached cached menus from previous ReCreateMenuBar() (currently attached
    // menus are still owned by oldMenuBar and deleted with oldMenuBar below).
    for( int k = 0; k < 3; ++k )
    {
        for( size_t col = 0; col < 7; ++col )
        {
            ACTION_MENU* cached = m_cachedDocMenus[k][col];
            if( cached && !cached->IsAttached() )
                delete cached;
            m_cachedDocMenus[k][col] = nullptr;
        }
    }

    auto addLangFn = [this, controlTool]( ACTION_MENU* aM ) { AddMenuLanguageList( aM, controlTool ); };
    for( int k = 0; k < 3; ++k )
    {
        m_cachedDocMenus[k][0] = new ACTION_MENU( false, controlTool );
        m_cachedDocMenus[k][1] = new ACTION_MENU( false, controlTool );
        m_cachedDocMenus[k][2] = new ACTION_MENU( false, controlTool );
        m_cachedDocMenus[k][3] = new ACTION_MENU( false, controlTool );
        m_cachedDocMenus[k][4] = new ACTION_MENU( false, controlTool );
        m_cachedDocMenus[k][5] = new ACTION_MENU( false, controlTool );

        m_cachedDocMenus[k][0]->SetTitle( wxString::FromUTF8( "文件" ) );
        m_cachedDocMenus[k][1]->SetTitle( wxString::FromUTF8( "编辑" ) );
        m_cachedDocMenus[k][2]->SetTitle( wxString::FromUTF8( "视图" ) );
        m_cachedDocMenus[k][3]->SetTitle( wxString::FromUTF8( "设计" ) );
        m_cachedDocMenus[k][4]->SetTitle( wxString::FromUTF8( "设置" ) );
        m_cachedDocMenus[k][5]->SetTitle( wxString::FromUTF8( "AI 与工具" ) );

        populateMenuBarColumns( addLangFn, controlTool, m_lixteenHost.get(), fileHistory, openRecentMenu,
                                m_cachedDocMenus[k][0], m_cachedDocMenus[k][1], m_cachedDocMenus[k][2],
                                m_cachedDocMenus[k][3], m_cachedDocMenus[k][4], m_cachedDocMenus[k][5],
                                k );

        if( m_lixteenHost )
        {
            m_lixteenHost->AppendDynamicCommandsToMenu( m_cachedDocMenus[k][0], "File", k );
            m_lixteenHost->AppendDynamicCommandsToMenu( m_cachedDocMenus[k][1], "Edit", k );
            m_lixteenHost->AppendDynamicCommandsToMenu( m_cachedDocMenus[k][2], "View", k );
            m_lixteenHost->AppendDynamicCommandsToMenu( m_cachedDocMenus[k][3], "Design", k );
            m_lixteenHost->AppendDynamicCommandsToMenu( m_cachedDocMenus[k][4], "Settings", k );
            m_lixteenHost->AppendDynamicCommandsToMenu( m_cachedDocMenus[k][5], "Tools", k );
        }
    }

    const int activeK = std::clamp( m_activeMenuDocKind, 0, 2 );
    ACTION_MENU* fileMenu     = m_cachedDocMenus[activeK][0];
    ACTION_MENU* editMenu     = m_cachedDocMenus[activeK][1];
    ACTION_MENU* viewMenu     = m_cachedDocMenus[activeK][2];
    ACTION_MENU* designMenu   = m_cachedDocMenus[activeK][3];
    ACTION_MENU* settingsMenu = m_cachedDocMenus[activeK][4];
    ACTION_MENU* toolsMenu    = m_cachedDocMenus[activeK][5];
    ACTION_MENU* helpMenu     = new ACTION_MENU( false, controlTool );

    helpMenu->SetTitle( wxString::FromUTF8( "帮助" ) );

    helpMenu->Add( scMenuLabel( "快捷键速查与自定义...", "lixteen.open_hotkeys_dialog", true ),
                   wxString::FromUTF8( "查看并一键修改快捷键" ),
                   ID_LIXTEEN_HELP_SHORTCUTS,
                   BITMAPS::hotkeys );
    helpMenu->Add( wxString::FromUTF8( "工程导入与功能指南..." ),
                   wxString::FromUTF8( "查看多格式工程导入、快捷键与常用操作说明" ),
                   ID_LIXTEEN_HELP_GUIDE,
                   BITMAPS::help );
    helpMenu->AppendSeparator();
    helpMenu->Add( wxString::FromUTF8( "检查软件更新..." ),
                   wxString::FromUTF8( "检查 Lixteen EDA 最新正式版本并自动下载升级" ),
                   ID_LIXTEEN_CHECK_UPDATES,
                   BITMAPS::reload );
    helpMenu->Add( wxString::FromUTF8( "关于 Lixteen EDA..." ),
                   wxString::FromUTF8( "查看 Lixteen EDA 版本与许可声明" ),
                   ID_LIXTEEN_HELP_ABOUT,
                   BITMAPS::about );
    if( m_lixteenHost )
        m_lixteenHost->AppendDynamicCommandsToMenu( helpMenu, "Help", activeK );

    menuBar->Append( fileMenu,     wxString::FromUTF8( "文件" ) );
    menuBar->Append( editMenu,     wxString::FromUTF8( "编辑" ) );
    menuBar->Append( viewMenu,     wxString::FromUTF8( "视图" ) );
    menuBar->Append( designMenu,   wxString::FromUTF8( "设计" ) );
    menuBar->Append( settingsMenu, wxString::FromUTF8( "设置" ) );
    menuBar->Append( toolsMenu,    wxString::FromUTF8( "AI 与工具" ) );
    menuBar->Append( helpMenu,     wxString::FromUTF8( "帮助" ) );

    SetMenuBar( menuBar );
    delete oldMenuBar;
}


void KICAD_MANAGER_FRAME::clearCachedDocMenus()
{
    for( int k = 0; k < 3; ++k )
    {
        for( size_t col = 0; col < 7; ++col )
        {
            ACTION_MENU* cached = m_cachedDocMenus[k][col];
            if( cached && !cached->IsAttached() )
                delete cached;
            m_cachedDocMenus[k][col] = nullptr;
        }
    }
}


void KICAD_MANAGER_FRAME::SyncMenuBarForDocumentKind( int aDocKind )
{
    const int prevKind = std::clamp( m_activeMenuDocKind, 0, 2 );
    const int nextKind = std::clamp( aDocKind, 0, 2 );
    if( prevKind == nextKind )
        return;

    LIXTEEN_MANAGER_MENUBAR* mb = dynamic_cast<LIXTEEN_MANAGER_MENUBAR*>( GetMenuBar() );
    if( !mb || mb->GetMenuCount() < 7 || !m_cachedDocMenus[nextKind][0] )
    {
        m_activeMenuDocKind = nextKind;
        ReCreateMenuBar();
        return;
    }

    const bool mcpChecked = mb->FindItem( ID_LIXTEEN_TOGGLE_MCP_SERVER )
                            && mb->IsChecked( ID_LIXTEEN_TOGGLE_MCP_SERVER );

    static const size_t kCols[6]   = { 0, 1, 2, 3, 4, 5 };
    static const char*  kTitles[6] = { "文件", "编辑", "视图", "设计", "设置", "AI 与工具" };

    for( size_t i = 0; i < 6; ++i )
    {
        const size_t col      = kCols[i];
        ACTION_MENU* nextMenu = m_cachedDocMenus[nextKind][col];
        if( !nextMenu || nextMenu == mb->GetMenu( col ) )
            continue;
        wxMenu* oldDetached = mb->ReplacePopupMenuSilent( col, nextMenu, wxString::FromUTF8( kTitles[i] ) );
        m_cachedDocMenus[prevKind][col] = dynamic_cast<ACTION_MENU*>( oldDetached );
        LixteenRefreshActionMenuIcons( nextMenu );
    }

    m_activeMenuDocKind = nextKind;
    if( wxMenuItem* mcpItem = mb->FindItem( ID_LIXTEEN_TOGGLE_MCP_SERVER ) )
        mcpItem->Check( mcpChecked );
}
