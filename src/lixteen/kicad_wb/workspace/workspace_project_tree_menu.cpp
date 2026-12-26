#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_server_git_dialog.h"

#include <paths.h>
#include <wx/choicdlg.h>
#include <wx/dcbuffer.h>
#include <wx/dirdlg.h>
#include <wx/graphics.h>
#include <wx/utils.h>

using namespace lixteen::wb::host_detail;
using lixteen::wb::Wx;


std::vector<lixteen::wb::LixteenMenuEntry> LIXTEEN_WORKBENCH_HOST::BuildProjectTreeContextMenuEntries(
    PROJECT_TREE_PANE* aPane,
    wxTreeItemId       aItemId)
{
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    if (!aPane || !aItemId.IsOk() || !m_managerFrame)
    {
        return entries;
    }

    PROJECT_TREE_ITEM* item = aPane->GetTreeItemData(aItemId);
    if (!item)
    {
        return entries;
    }

    using lixteen::wb::LixteenMenuEntry;
    using lixteen::wb::MacIconId;
    using lixteen::wb::MacSemanticTint;

    auto toFsPath = [](const wxString& aWs) -> std::filesystem::path
    {
        if (aWs.IsEmpty())
        {
            return {};
        }
        return std::filesystem::path(aWs.wc_str());
    };

    const wxString              itemPathWx   = item->GetFileName();
    const std::filesystem::path itemFsPath   = toFsPath(itemPathWx);
    const wxString              itemBaseWx   = wxFileNameFromPath(itemPathWx);
    const std::string           itemBaseUtf8 = SafeUtf8(itemBaseWx.IsEmpty() ? itemPathWx : itemBaseWx);

    wxString proPathWx = item->GetOwningProjectFile();
    if (proPathWx.IsEmpty() && m_managerFrame)
    {
        proPathWx = m_managerFrame->GetProjectFileName();
    }
    const std::filesystem::path targetProj = toFsPath(proPathWx);

    bool isCurrentActiveProject = true;
    if (!targetProj.empty() && m_managerFrame && !m_managerFrame->GetProjectFileName().IsEmpty())
    {
        const std::filesystem::path curProj = toFsPath(m_managerFrame->GetProjectFileName());
        isCurrentActiveProject =
            (NormalizeWorkspacePathKey(curProj) == NormalizeWorkspacePathKey(targetProj));
    }

    auto resolveProjectDisplayName = [&]() -> std::string
    {
        if (!targetProj.empty())
        {
            const std::string targetKey = NormalizeWorkspacePathKey(targetProj);
            for (const auto& ws : m_workspaceProjects)
            {
                if (NormalizeWorkspacePathKey(ws.project_file) == targetKey && !ws.display_name.empty())
                {
                    return ws.display_name;
                }
            }
            if (!targetProj.stem().empty())
            {
                return PathToUtf8(targetProj.stem());
            }
        }
        const std::string activeName = ActiveProjectDisplayName();
        return activeName.empty() ? std::string("当前工程") : activeName;
    };

    auto ensureTargetProjectActive = [this, targetProj]() -> bool
    {
        if (targetProj.empty())
        {
            return m_managerFrame && m_managerFrame->IsProjectActive();
        }
        if (m_managerFrame && !m_managerFrame->GetProjectFileName().IsEmpty())
        {
            const std::filesystem::path curProj(m_managerFrame->GetProjectFileName().wc_str());
            if (NormalizeWorkspacePathKey(curProj) == NormalizeWorkspacePathKey(targetProj) &&
                m_managerFrame->IsProjectActive())
            {
                return true;
            }
        }
        return SwitchToWorkspaceProject(targetProj, false);
    };

    auto closeTargetProject = [this, targetProj]()
    {
        if (!targetProj.empty() && findWorkspaceProjectIndex(targetProj) >= 0)
        {
            (void)CloseWorkspaceProject(targetProj, true);
            return;
        }
        if (m_managerFrame && m_managerFrame->IsProjectActive())
        {
            (void)m_managerFrame->CloseProject(true);
        }
    };

    auto copyPathToClipboard = [](const wxString& aPathText)
    {
        if (aPathText.IsEmpty() || !wxTheClipboard)
        {
            return;
        }
        if (wxTheClipboard->Open())
        {
            wxTheClipboard->SetData(new wxTextDataObject(aPathText));
            wxTheClipboard->Close();
        }
    };

    auto revealTargetInExplorer = [this, aPane, itemFsPath, targetProj, isDir = (item->GetType() == TREE_FILE_TYPE::DIRECTORY), isCat = item->IsVirtualCategory(), isGrp = item->IsProjectGroupRoot()]()
    {
        std::error_code ec;
#ifdef __WXMSW__
        if (!isCat && !isGrp && !isDir && !itemFsPath.empty() && std::filesystem::exists(itemFsPath, ec))
        {
            const std::wstring w = itemFsPath.lexically_normal().wstring();
            ::wxExecute(wxString::Format(wxS("explorer.exe /select,\"%s\""), w), wxEXEC_ASYNC);
            return;
        }
#elif defined(__WXOSX__)
        if (!isCat && !isGrp && !isDir && !itemFsPath.empty() && std::filesystem::exists(itemFsPath, ec))
        {
            const std::string p = itemFsPath.lexically_normal().string();
            const char* argv[]  = {"open", "-R", p.c_str(), nullptr};
            ::wxExecute(const_cast<char**>(argv), wxEXEC_ASYNC);
            return;
        }
#endif
        std::filesystem::path dirToOpen;
        if (!isCat && !isGrp && isDir && !itemFsPath.empty() && std::filesystem::exists(itemFsPath, ec))
        {
            dirToOpen = itemFsPath;
        }
        else if (!targetProj.empty() && std::filesystem::exists(targetProj.parent_path(), ec))
        {
            dirToOpen = targetProj.parent_path();
        }
        else if (m_managerFrame && !m_managerFrame->GetProjectFileName().IsEmpty())
        {
            dirToOpen = std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str()).parent_path();
        }
        if (!dirToOpen.empty())
        {
            wxLaunchDefaultApplication(PathToWx(dirToOpen));
            return;
        }
        if (aPane)
        {
            aPane->TriggerOpenDirectoryOrRevealFile(nullptr);
        }
    };

    auto makeHeader = [](const std::string& aUtf8, MacSemanticTint aTint)
    {
        LixteenMenuEntry h;
        h.kind  = LixteenMenuEntry::Kind::SectionHeader;
        h.label = wxString::FromUTF8(aUtf8);
        h.tint  = aTint;
        return h;
    };

    auto makeAction = [](const std::string& aUtf8,
                         MacIconId aIcon,
                         MacSemanticTint aTint,
                         std::function<void()> aFn,
                         const std::string& aShortcut = {},
                         bool aEnabled = true)
    {
        LixteenMenuEntry e;
        e.kind         = LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(aUtf8);
        e.shortcutHint = wxString::FromUTF8(aShortcut);
        e.icon         = aIcon;
        e.tint         = aTint;
        e.enabled      = aEnabled;
        e.action       = std::move(aFn);
        return e;
    };

    auto makeSplitSubmenu = [&]() -> LixteenMenuEntry
    {
        LixteenMenuEntry sub;
        sub.kind  = LixteenMenuEntry::Kind::Submenu;
        sub.label = wxString::FromUTF8("分屏对照视图");
        sub.icon  = MacIconId::SplitScreen;
        sub.tint  = MacSemanticTint::Blue;
        sub.children.push_back(makeAction(
            "原理图 ⇄ PCB 左右实时双屏",
            MacIconId::SplitScreen, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)SetSplitMode(lixteen::wb::WorkbenchSplitMode::SchPcbHorizontal);
                }
            },
            GetEffectiveShortcut("lixteen.toggle_split_view")));
        sub.children.push_back(makeAction(
            "原理图 ⇄ PCB 上下实时双屏",
            MacIconId::SplitScreen, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)SetSplitMode(lixteen::wb::WorkbenchSplitMode::SchPcbVertical);
                }
            }));
        sub.children.push_back(makeAction(
            "双原理图图纸同屏对比",
            MacIconId::DocumentSheet, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)SetSplitMode(lixteen::wb::WorkbenchSplitMode::DualSchematic);
                }
            }));
        sub.children.push_back(makeAction(
            "单视图全屏模式",
            MacIconId::ZoomFit, MacSemanticTint::None,
            [this]() { (void)SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single); }));
        return sub;
    };

    auto makeExportSubmenu = [&](bool aSchPrimary, bool aPcbPrimary) -> LixteenMenuEntry
    {
        LixteenMenuEntry sub;
        sub.kind  = LixteenMenuEntry::Kind::Submenu;
        sub.label = wxString::FromUTF8(
            aPcbPrimary ? "分项导出 PCB 制造文件"
                        : (aSchPrimary ? "分项导出原理图文件"
                                       : "分项导出工程文件 (BOM / PDF / 网表 / STEP)"));
        sub.icon = MacIconId::FabPackage;
        sub.tint = MacSemanticTint::Amber;

        if (!aPcbPrimary)
        {
            sub.children.push_back(makeAction(
                "导出全套原理图 PDF...",
                MacIconId::DocumentSheet, MacSemanticTint::Blue,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)PromptExportSchematicPdf();
                    }
                }));
            sub.children.push_back(makeAction(
                "导出 BOM 物料清单 (Excel / CSV)...",
                MacIconId::PartsDb, MacSemanticTint::Teal,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)PromptExportStandaloneBomCsv();
                    }
                }));
            sub.children.push_back(makeAction(
                "KiCad 原生 BOM 脚本导出...",
                MacIconId::PartsDb, MacSemanticTint::None,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)RunEditorAction(FRAME_SCH, "eeschema.EditorControl.generateBOM", true);
                    }
                }));
            sub.children.push_back(makeAction(
                "原理图高级绘图设置 (PDF / SVG / DXF)...",
                MacIconId::DocumentSheet, MacSemanticTint::None,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)RunEditorAction(FRAME_SCH, "common.Control.plot", true);
                    }
                }));
            sub.children.push_back(makeAction(
                "导出原理图网表 (Netlist / SPICE)...",
                MacIconId::Schematic, MacSemanticTint::None,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)RunEditorAction(FRAME_SCH, "eeschema.EditorControl.exportNetlist", true);
                    }
                }));
        }
        if (!aSchPrimary && !aPcbPrimary)
        {
            sub.children.push_back({LixteenMenuEntry::Kind::Separator});
        }
        if (!aSchPrimary)
        {
            sub.children.push_back(makeAction(
                "导出 PCB 正反面位号装配图 PDF...",
                MacIconId::DocumentSheet, MacSemanticTint::Copper,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)PromptExportPcbAssemblyRefDesPdf();
                    }
                }));
            sub.children.push_back(makeAction(
                "导出 PCB 分层图纸 PDF...",
                MacIconId::LayersStack, MacSemanticTint::Blue,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)PromptExportPcbLayeredPdf();
                    }
                }));
            sub.children.push_back(makeAction(
                "导出整板 3D STEP 模型 (.step)...",
                MacIconId::View3D, MacSemanticTint::Green,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)PromptExportPcb3dModel();
                    }
                }));
            sub.children.push_back(makeAction(
                "导出整板 2D 结构外框 DXF (.dxf)...",
                MacIconId::GraphicShapes, MacSemanticTint::Amber,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)PromptExportPcbMechanicalDxf();
                    }
                }));
            sub.children.push_back(makeAction(
                "导出贴片坐标 (TXT / CSV)...",
                MacIconId::PlaceComponent, MacSemanticTint::Teal,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)PromptExportStandaloneCplCsv();
                    }
                }));
            sub.children.push_back(makeAction(
                "PCB 光绘 / Gerber 自定义设置...",
                MacIconId::PcbBoard, MacSemanticTint::Green,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)RunEditorAction(FRAME_PCB_EDITOR, "common.Control.plot", true);
                    }
                }));
            sub.children.push_back(makeAction(
                "导出 Excellon 钻孔文件...",
                MacIconId::PlaceVia, MacSemanticTint::Copper,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.EditorControl.generateDrillFiles", true);
                    }
                }));
            sub.children.push_back(makeAction(
                "PCB 贴片坐标自定义设置...",
                MacIconId::PlaceComponent, MacSemanticTint::None,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.EditorControl.generatePosFile", true);
                    }
                }));
            sub.children.push_back(makeAction(
                "PCB 3D 导出高级设置 (STEP / VRML)...",
                MacIconId::View3D, MacSemanticTint::None,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.EditorControl.exportSTEP", true);
                    }
                }));
        }
        sub.children.push_back({LixteenMenuEntry::Kind::Separator});
        sub.children.push_back(makeAction(
            "导出诊断与 AI 审查报告...",
            MacIconId::AiSparkles, MacSemanticTint::Violet,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    PromptExportDiagnosticsReport();
                }
            }));
        return sub;
    };

    // Role A: Workspace Root
    if (item->IsWorkspaceRoot())
    {
        entries.push_back(makeHeader("工作区工程管理", MacSemanticTint::Blue));
        entries.push_back(makeAction(
            "新建工程...",
            MacIconId::NewProject, MacSemanticTint::Blue,
            [this]() { (void)RunSuiteManagerAction("kicad.Control.newProject"); },
            "Ctrl+N"));
        entries.push_back(makeAction(
            "打开并添加工程...",
            MacIconId::OpenFolder, MacSemanticTint::None,
            [this]() { (void)RunSuiteManagerAction("kicad.Control.openProject"); },
            "Ctrl+O"));
        entries.push_back(makeAction(
            "智能导入外部工程 (支持多选)...",
            MacIconId::SmartImport, MacSemanticTint::Teal,
            [this]() { PromptSmartImportFile(); }));
        entries.push_back(makeAction(
            "组合导入 Cadence / 分离式工程 (原理图 + PCB)...",
            MacIconId::SmartImport, MacSemanticTint::Blue,
            [this]() { PromptCombinedImportDialog(wxS("cadence"), false); }));
        entries.push_back(makeAction(
            "刷新项目目录树",
            MacIconId::Schematic, MacSemanticTint::None,
            [this]()
            {
                if (m_managerFrame)
                {
                    m_managerFrame->ReCreateTreePrj();
                }
            }));
        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeAction(
            "保存工作区全部文档",
            MacIconId::Save, MacSemanticTint::None,
            [this]() { SaveAllOpenDocuments(); },
            GetEffectiveShortcut("lixteen.save_all_docs")));
        entries.push_back(makeAction(
            "编译与检查当前活动项目 (ERC + DRC)",
            MacIconId::RuleCheck, MacSemanticTint::Teal,
            [this]() { RunLiveChecks(true, true); },
            GetEffectiveShortcut("lixteen.run_erc_drc")));
        entries.push_back(makeAction(
            "快速替换与参数一致性管理...",
            MacIconId::PartsDb, MacSemanticTint::Violet,
            [this]() { OpenProjectPartAuditDialog(true); }));
        entries.push_back(makeAction(
            "一键导出当前项目制板包 (Gerber/BOM/CPL)...",
            MacIconId::FabPackage, MacSemanticTint::Green,
            [this]() { PromptManufacturingExportDialog(); },
            GetEffectiveShortcut("lixteen.export_fab_package")));
        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeAction(
            "关闭工作区全部项目",
            MacIconId::DeleteEraser, MacSemanticTint::Red,
            [this]() { (void)CloseAllWorkspaceProjects(true); }));
        return entries;
    }

    const TREE_FILE_TYPE itemType = item->GetType();
    const bool isProjectRoot =
        item->IsProjectGroupRoot() ||
        (!item->IsVirtualCategory() &&
         (itemType == TREE_FILE_TYPE::JSON_PROJECT || itemType == TREE_FILE_TYPE::LEGACY_PROJECT));

    // Role B: Project Root (.kicad_pro or Multi-Project Group Root)
    if (isProjectRoot)
    {
        const std::string projDisp = resolveProjectDisplayName();
        entries.push_back(makeHeader("项目：" + projDisp, MacSemanticTint::Blue));

        if (!isCurrentActiveProject && !targetProj.empty())
        {
            entries.push_back(makeAction(
                "设为当前活动项目",
                MacIconId::OpenFolder, MacSemanticTint::Blue,
                [this, targetProj]() { (void)SwitchToWorkspaceProject(targetProj, true); }));
            entries.push_back({LixteenMenuEntry::Kind::Separator});
        }

        entries.push_back(makeAction(
            "打开原理图设计",
            MacIconId::Schematic, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive, targetProj]()
            {
                if (!ensureTargetProjectActive())
                {
                    return;
                }
                const auto* ws = ActiveWorkspaceProject();
                if (ws && !ws->last_active_sch_file.empty())
                {
                    (void)OpenWorkspaceSchematicSheet(targetProj, ws->last_active_sch_file);
                }
                else if (ws && !ws->schematic_files.empty())
                {
                    (void)OpenWorkspaceSchematicSheet(targetProj, ws->schematic_files.front());
                }
                else
                {
                    (void)SwitchToOrOpenPlayer(FRAME_SCH);
                }
            }));
        entries.push_back(makeAction(
            "打开 PCB 设计",
            MacIconId::PcbBoard, MacSemanticTint::Green,
            [this, ensureTargetProjectActive, targetProj]()
            {
                if (!ensureTargetProjectActive())
                {
                    return;
                }
                const auto* ws = ActiveWorkspaceProject();
                const std::filesystem::path pcbPath =
                    (ws && !ws->pcb_files.empty()) ? ws->pcb_files.front() : std::filesystem::path();
                if (!targetProj.empty())
                {
                    (void)OpenWorkspacePcb(targetProj, pcbPath);
                }
                else
                {
                    (void)SwitchToOrOpenPlayer(FRAME_PCB_EDITOR);
                }
            }));
        entries.push_back(makeAction(
            "新建原理图图纸页...",
            MacIconId::DocumentSheet, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptCreateNewSchematicSheet();
                }
            }));
        entries.push_back(makeAction(
            "刷新项目目录树",
            MacIconId::OpenFolder, MacSemanticTint::None,
            [this]()
            {
                if (m_managerFrame)
                {
                    m_managerFrame->ReCreateTreePrj();
                }
            }));
        entries.push_back(makeSplitSubmenu());

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeHeader("编译 · 检查 · 同步", MacSemanticTint::Teal));
        entries.push_back(makeAction(
            "编译与联合检查项目 (ERC + DRC)",
            MacIconId::RuleCheck, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    RunLiveChecks(true, true);
                }
            },
            GetEffectiveShortcut("lixteen.run_erc_drc")));
        entries.push_back(makeAction(
            "仅编译检查原理图 (ERC)",
            MacIconId::RuleCheck, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    RunLiveChecks(true, false);
                }
            }));
        entries.push_back(makeAction(
            "仅检查 PCB 设计规则 (DRC)",
            MacIconId::RuleCheck, MacSemanticTint::Green,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    RunLiveChecks(false, true);
                }
            }));
        entries.push_back(makeAction(
            "设计规范深度检查",
            MacIconId::AiSparkles, MacSemanticTint::Violet,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    TriggerAiDesignReview();
                }
            },
            GetEffectiveShortcut("lixteen.ai_design_review")));
        entries.push_back(makeAction(
            "更新原理图到 PCB (正向 ECO)",
            MacIconId::SyncEco, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)RunEditorAction(FRAME_SCH, "common.Control.updatePcbFromSchematic", true);
                }
            },
            GetEffectiveShortcut("lixteen.sync_sch_to_pcb")));
        entries.push_back(makeAction(
            "快速替换与参数一致性管理...",
            MacIconId::PartsDb, MacSemanticTint::Violet,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    OpenProjectPartAuditDialog(true);
                }
            }));

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeHeader("导出与制板", MacSemanticTint::Green));
        entries.push_back(makeAction(
            "一键导出制板与贴片包 (Gerber / BOM / CPL)...",
            MacIconId::FabPackage, MacSemanticTint::Green,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    PromptManufacturingExportDialog();
                }
            },
            GetEffectiveShortcut("lixteen.export_fab_package")));
        entries.push_back(makeAction(
            "导出全套原理图 PDF...",
            MacIconId::DocumentSheet, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportSchematicPdf();
                }
            }));
        entries.push_back(makeAction(
            "导出 PCB 正反面位号装配图 PDF...",
            MacIconId::DocumentSheet, MacSemanticTint::Copper,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportPcbAssemblyRefDesPdf();
                }
            }));
        entries.push_back(makeAction(
            "导出整板 3D STEP 模型 (.step)...",
            MacIconId::View3D, MacSemanticTint::Green,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportPcb3dModel();
                }
            }));
        entries.push_back(makeExportSubmenu(false, false));

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        {
            LixteenMenuEntry cfgSub;
            cfgSub.kind  = LixteenMenuEntry::Kind::Submenu;
            cfgSub.label = wxString::FromUTF8("工程规则与器件库设置");
            cfgSub.icon  = MacIconId::SettingsGear;
            cfgSub.tint  = MacSemanticTint::Amber;
            cfgSub.children.push_back(makeAction(
                "原理图工程与规则设置...",
                MacIconId::Schematic, MacSemanticTint::Teal,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)OpenSchematicSetupDialog("formatting");
                    }
                }));
            cfgSub.children.push_back(makeAction(
                "PCB 层叠与设计规则设置...",
                MacIconId::DesignRules, MacSemanticTint::Blue,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)OpenBoardSetupDialog();
                    }
                }));
            cfgSub.children.push_back(makeAction(
                "统一封装与元器件数据库中心...",
                MacIconId::PartsDb, MacSemanticTint::Violet,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        OpenPartsDatabaseDialog("footprints");
                    }
                }));
            cfgSub.children.push_back(makeAction(
                "原理图器件参数批量更新与 BOM 核验...",
                MacIconId::Properties, MacSemanticTint::Amber,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        OpenPartsDatabaseDialog("params");
                    }
                }));
            cfgSub.children.push_back({LixteenMenuEntry::Kind::Separator});
            cfgSub.children.push_back(makeAction(
                "补充导入外部原理图 / PCB 到本工程...",
                MacIconId::SmartImport, MacSemanticTint::Teal,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        PromptCombinedImportDialog(wxEmptyString, true);
                    }
                }));
            cfgSub.children.push_back(makeAction(
                "组合导入 Cadence / 外部工程 (新建项目)...",
                MacIconId::SmartImport, MacSemanticTint::Blue,
                [this]() { PromptCombinedImportDialog(wxS("cadence"), false); }));
            cfgSub.children.push_back(makeAction(
                "智能导入外部工程到工作区...",
                MacIconId::SmartImport, MacSemanticTint::Blue,
                [this]() { PromptSmartImportFile(); }));
            entries.push_back(std::move(cfgSub));
        }
        entries.push_back(makeAction(
            "补充导入外部原理图 / PCB 到本工程...",
            MacIconId::SmartImport, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    PromptCombinedImportDialog(wxEmptyString, true);
                }
            }));
        entries.push_back(makeAction(
            "保存项目全部文档",
            MacIconId::Save, MacSemanticTint::None,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    SaveAllOpenDocuments();
                }
            },
            GetEffectiveShortcut("lixteen.save_all_docs")));
        if (isCurrentActiveProject)
        {
            entries.push_back(makeAction(
                "新建子文件夹...",
                MacIconId::OpenFolder, MacSemanticTint::None,
                [aPane]() { aPane->TriggerNewDirectory(); }));
        }
        entries.push_back(makeAction(
#ifdef __WXOSX__
            "在访达中打开项目目录",
#elif defined(__WXMSW__)
            "在文件资源管理器中打开项目目录",
#else
            "在文件管理器中打开项目目录",
#endif
            MacIconId::OpenFolder, MacSemanticTint::None,
            revealTargetInExplorer));
        entries.push_back(makeAction(
            "复制项目文件路径",
            MacIconId::DocumentSheet, MacSemanticTint::None,
            [copyPathToClipboard, proPathWx, itemPathWx]()
            {
                copyPathToClipboard(!proPathWx.IsEmpty() ? proPathWx : itemPathWx);
            }));

        if (isCurrentActiveProject && !item->IsProjectGroupRoot())
        {
            aPane->AppendGitContextMenuEntries(entries);
        }

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeAction(
            (m_workspaceProjects.size() >= 2) ? ("从工作区关闭项目 (" + projDisp + ")")
                                             : ("关闭当前项目 (" + projDisp + ")"),
            MacIconId::DeleteEraser, MacSemanticTint::Red,
            closeTargetProject));
        if (m_workspaceProjects.size() >= 2)
        {
            entries.push_back(makeAction(
                "关闭工作区其他项目",
                MacIconId::DeleteEraser, MacSemanticTint::None,
                [this, targetProj]()
                {
                    std::vector<std::filesystem::path> others;
                    for (const auto& ws : m_workspaceProjects)
                    {
                        if (NormalizeWorkspacePathKey(ws.project_file) != NormalizeWorkspacePathKey(targetProj))
                        {
                            others.push_back(ws.project_file);
                        }
                    }
                    for (const auto& o : others)
                    {
                        (void)CloseWorkspaceProject(o, true);
                    }
                    if (!targetProj.empty())
                    {
                        (void)SwitchToWorkspaceProject(targetProj, true);
                    }
                }));
            entries.push_back(makeAction(
                "关闭工作区全部项目",
                MacIconId::DeleteEraser, MacSemanticTint::Red,
                [this]() { (void)CloseAllWorkspaceProjects(true); }));
        }
        return entries;
    }

    const PROJECT_TREE_CATEGORY vcat         = item->GetVirtualCategory();
    const bool                  isSchCategory = (vcat == PROJECT_TREE_CATEGORY::SCHEMATIC);
    const bool                  isPcbCategory = (vcat == PROJECT_TREE_CATEGORY::PCB);
    const bool                  isLibCategory = (vcat == PROJECT_TREE_CATEGORY::LIBRARY);
    const bool                  isOutCategory = (vcat == PROJECT_TREE_CATEGORY::OUTPUTS);
    const bool                  isSchFile =
        !item->IsVirtualCategory() &&
        (itemType == TREE_FILE_TYPE::SEXPR_SCHEMATIC || itemType == TREE_FILE_TYPE::LEGACY_SCHEMATIC);
    const bool isPcbFile =
        !item->IsVirtualCategory() &&
        (itemType == TREE_FILE_TYPE::SEXPR_PCB || itemType == TREE_FILE_TYPE::LEGACY_PCB);

    // Role C: Schematic Sheet or Schematic Category
    if (isSchFile || isSchCategory)
    {
        entries.push_back(makeHeader(isSchCategory ? "原理图设计" : ("原理图：" + itemBaseUtf8), MacSemanticTint::Teal));
        entries.push_back(makeAction(
            isSchCategory ? "打开活动原理图页" : "打开此原理图页",
            MacIconId::Schematic, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive, isSchCategory, targetProj, itemFsPath]()
            {
                if (!isSchCategory && !targetProj.empty() && !itemFsPath.empty())
                {
                    (void)OpenWorkspaceSchematicSheet(targetProj, itemFsPath);
                    return;
                }
                if (ensureTargetProjectActive())
                {
                    (void)SwitchToOrOpenPlayer(FRAME_SCH);
                }
            }));
        if (!isSchCategory && !itemFsPath.empty() && IsWorkspaceSheetOpen(targetProj, itemFsPath))
        {
            entries.push_back(makeAction(
                "关闭此原理图页",
                MacIconId::DeleteEraser, MacSemanticTint::Red,
                [this, targetProj, itemFsPath]()
                {
                    (void)CloseWorkspaceSchematicSheet(targetProj, itemFsPath);
                }));
        }
        else if (isSchCategory && HasAnyOpenWorkspaceSchematic(targetProj))
        {
            entries.push_back(makeAction(
                "关闭全部已开原理图",
                MacIconId::DeleteEraser, MacSemanticTint::Red,
                [this, ensureTargetProjectActive]()
                {
                    if (ensureTargetProjectActive())
                    {
                        (void)CloseAllActiveSchematicSheets();
                    }
                }));
        }
        entries.push_back(makeAction(
            "新建原理图图纸页...",
            MacIconId::DocumentSheet, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptCreateNewSchematicSheet();
                }
            }));
        entries.push_back(makeAction(
            "在副屏对照打开 (双原理图分屏)",
            MacIconId::DocumentSheet, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive, isSchCategory, itemFsPath]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)SetSplitMode(lixteen::wb::WorkbenchSplitMode::DualSchematic,
                                       (!isSchCategory && !itemFsPath.empty()) ? itemFsPath
                                                                               : std::filesystem::path());
                }
            }));
        entries.push_back(makeAction(
            "原理图 ⇄ PCB 左右实时双屏",
            MacIconId::SplitScreen, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive, isSchCategory, targetProj, itemFsPath]()
            {
                if (!ensureTargetProjectActive())
                {
                    return;
                }
                if (!isSchCategory && !targetProj.empty() && !itemFsPath.empty())
                {
                    (void)OpenWorkspaceSchematicSheet(targetProj, itemFsPath);
                }
                (void)SetSplitMode(lixteen::wb::WorkbenchSplitMode::SchPcbHorizontal);
            }));

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeHeader("编译 · 检查 · 同步", MacSemanticTint::Teal));
        entries.push_back(makeAction(
            "编译与检查原理图 (ERC)",
            MacIconId::RuleCheck, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    RunLiveChecks(true, false);
                }
            }));
        entries.push_back(makeAction(
            "编译与联合检查项目 (ERC + DRC)",
            MacIconId::RuleCheck, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    RunLiveChecks(true, true);
                }
            },
            GetEffectiveShortcut("lixteen.run_erc_drc")));
        entries.push_back(makeAction(
            "更新原理图到 PCB (正向 ECO)",
            MacIconId::SyncEco, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)RunEditorAction(FRAME_SCH, "common.Control.updatePcbFromSchematic", true);
                }
            },
            GetEffectiveShortcut("lixteen.sync_sch_to_pcb")));
        entries.push_back(makeAction(
            "全局查找项目网络...",
            MacIconId::SearchSpotlight, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    ShowGlobalNetSearchDialog();
                }
            }));
        entries.push_back(makeAction(
            "器件自动编号 (Annotate)...",
            MacIconId::Annotate, MacSemanticTint::Amber,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)RunEditorAction(FRAME_SCH, "eeschema.EditorControl.annotate", true);
                }
            }));
        entries.push_back(makeAction(
            "快速替换与参数一致性管理...",
            MacIconId::PartsDb, MacSemanticTint::Violet,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    OpenProjectPartAuditDialog(true);
                }
            }));
        entries.push_back(makeAction(
            "器件参数批量更新与 BOM 核验...",
            MacIconId::PartsDb, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    OpenPartsDatabaseDialog("params");
                }
            }));

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeHeader("导出", MacSemanticTint::Green));
        entries.push_back(makeAction(
            "导出全套原理图 PDF...",
            MacIconId::DocumentSheet, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportSchematicPdf();
                }
            }));
        entries.push_back(makeAction(
            "导出 BOM 物料清单 (Excel / CSV)...",
            MacIconId::PartsDb, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportStandaloneBomCsv();
                }
            }));
        entries.push_back(makeAction(
            "一键导出制板与贴片包 (Gerber / BOM / CPL)...",
            MacIconId::FabPackage, MacSemanticTint::Green,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    PromptManufacturingExportDialog();
                }
            }));
        entries.push_back(makeExportSubmenu(true, false));

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeAction(
            "保存项目全部文档",
            MacIconId::Save, MacSemanticTint::None,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    SaveAllOpenDocuments();
                }
            }));

        if (!isSchCategory)
        {
            if (isCurrentActiveProject && item->CanRename())
            {
                entries.push_back(makeAction(
                    "重命名原理图文件...",
                    MacIconId::Properties, MacSemanticTint::None,
                    [aPane]() { aPane->TriggerRenameItem(); }));
            }
            if (isCurrentActiveProject)
            {
                entries.push_back(makeAction(
                    "使用文本编辑器打开",
                    MacIconId::DocumentSheet, MacSemanticTint::None,
                    [aPane]() { aPane->TriggerOpenInTextEditor(); }));
            }
            entries.push_back(makeAction(
#ifdef __WXOSX__
                "在访达中定位",
#elif defined(__WXMSW__)
                "在文件资源管理器中定位",
#else
                "在文件管理器中定位",
#endif
                MacIconId::OpenFolder, MacSemanticTint::None,
                revealTargetInExplorer));
            entries.push_back(makeAction(
                "复制文件路径",
                MacIconId::DocumentSheet, MacSemanticTint::None,
                [copyPathToClipboard, itemPathWx]() { copyPathToClipboard(itemPathWx); }));
            if (isCurrentActiveProject)
            {
                aPane->AppendGitContextMenuEntries(entries);
            }
            if (isCurrentActiveProject && item->CanDelete())
            {
                entries.push_back({LixteenMenuEntry::Kind::Separator});
                entries.push_back(makeAction(
                    "删除此原理图页",
                    MacIconId::DeleteEraser, MacSemanticTint::Red,
                    [aPane]() { aPane->TriggerDeleteItem(); }));
            }
        }
        else
        {
            entries.push_back(makeAction(
#ifdef __WXOSX__
                "在访达中打开目录",
#elif defined(__WXMSW__)
                "在文件资源管理器中打开目录",
#else
                "在文件管理器中打开目录",
#endif
                MacIconId::OpenFolder, MacSemanticTint::None,
                revealTargetInExplorer));
        }

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeAction(
            "关闭所属项目",
            MacIconId::DeleteEraser, MacSemanticTint::Red,
            closeTargetProject));
        return entries;
    }

    // Role D: PCB File or PCB Category
    if (isPcbFile || isPcbCategory)
    {
        entries.push_back(makeHeader(isPcbCategory ? "PCB 电路板设计" : ("PCB：" + itemBaseUtf8), MacSemanticTint::Green));
        entries.push_back(makeAction(
            "打开 PCB 设计",
            MacIconId::PcbBoard, MacSemanticTint::Green,
            [this, ensureTargetProjectActive, isPcbCategory, targetProj, itemFsPath]()
            {
                if (!targetProj.empty())
                {
                    (void)OpenWorkspacePcb(targetProj, !isPcbCategory ? itemFsPath : std::filesystem::path());
                    return;
                }
                if (ensureTargetProjectActive())
                {
                    (void)SwitchToOrOpenPlayer(FRAME_PCB_EDITOR);
                }
            }));
        if (IsWorkspacePcbOpen(targetProj))
        {
            entries.push_back(makeAction(
                "关闭 PCB 视图",
                MacIconId::DeleteEraser, MacSemanticTint::Red,
                [this, targetProj]()
                {
                    (void)CloseWorkspacePcb(targetProj);
                }));
        }
        entries.push_back(makeAction(
            "原理图 ⇄ PCB 左右实时双屏",
            MacIconId::SplitScreen, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive, isPcbCategory, targetProj, itemFsPath]()
            {
                if (!ensureTargetProjectActive())
                {
                    return;
                }
                if (!isPcbCategory && !targetProj.empty() && !itemFsPath.empty())
                {
                    (void)OpenWorkspacePcb(targetProj, itemFsPath);
                }
                (void)SetSplitMode(lixteen::wb::WorkbenchSplitMode::SchPcbHorizontal);
            }));
        entries.push_back(makeAction(
            "打开 3D 板卡预览",
            MacIconId::View3D, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)RunEditorAction(FRAME_PCB_EDITOR, "common.Control.show3DViewer", true);
                }
            }));

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeHeader("检查 · 同步 · 规则", MacSemanticTint::Green));
        entries.push_back(makeAction(
            "运行 PCB 设计规则检查 (DRC)",
            MacIconId::RuleCheck, MacSemanticTint::Green,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    RunLiveChecks(false, true);
                }
            }));
        entries.push_back(makeAction(
            "编译与联合检查项目 (ERC + DRC)",
            MacIconId::RuleCheck, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    RunLiveChecks(true, true);
                }
            },
            GetEffectiveShortcut("lixteen.run_erc_drc")));
        entries.push_back(makeAction(
            "从原理图更新到 PCB (正向 ECO)",
            MacIconId::SyncEco, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)RunEditorAction(FRAME_SCH, "common.Control.updatePcbFromSchematic", true);
                }
            }));
        entries.push_back(makeAction(
            "一键重铺全部铜皮",
            MacIconId::FillZone, MacSemanticTint::Amber,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.ZoneFiller.zoneFillAll", true);
                }
            }));
        entries.push_back(makeAction(
            "PCB 层叠与设计规则设置...",
            MacIconId::DesignRules, MacSemanticTint::Amber,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)OpenBoardSetupDialog();
                }
            }));

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeHeader("导出制板", MacSemanticTint::Green));
        entries.push_back(makeAction(
            "一键导出制板与贴片包 (Gerber / BOM / CPL)...",
            MacIconId::FabPackage, MacSemanticTint::Green,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    PromptManufacturingExportDialog();
                }
            },
            GetEffectiveShortcut("lixteen.export_fab_package")));
        entries.push_back(makeAction(
            "导出 PCB 正反面位号装配图 PDF...",
            MacIconId::DocumentSheet, MacSemanticTint::Copper,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportPcbAssemblyRefDesPdf();
                }
            }));
        entries.push_back(makeAction(
            "导出整板 3D STEP 模型 (.step)...",
            MacIconId::View3D, MacSemanticTint::Green,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportPcb3dModel();
                }
            }));
        entries.push_back(makeAction(
            "导出整板 2D 结构外框 DXF (.dxf)...",
            MacIconId::GraphicShapes, MacSemanticTint::Amber,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportPcbMechanicalDxf();
                }
            }));
        entries.push_back(makeExportSubmenu(false, true));

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeAction(
            "保存项目全部文档",
            MacIconId::Save, MacSemanticTint::None,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    SaveAllOpenDocuments();
                }
            }));

        if (!isPcbCategory)
        {
            if (isCurrentActiveProject && item->CanRename())
            {
                entries.push_back(makeAction(
                    "重命名 PCB 文件...",
                    MacIconId::Properties, MacSemanticTint::None,
                    [aPane]() { aPane->TriggerRenameItem(); }));
            }
            if (isCurrentActiveProject)
            {
                entries.push_back(makeAction(
                    "使用文本编辑器打开",
                    MacIconId::DocumentSheet, MacSemanticTint::None,
                    [aPane]() { aPane->TriggerOpenInTextEditor(); }));
            }
            entries.push_back(makeAction(
#ifdef __WXOSX__
                "在访达中定位",
#elif defined(__WXMSW__)
                "在文件资源管理器中定位",
#else
                "在文件管理器中定位",
#endif
                MacIconId::OpenFolder, MacSemanticTint::None,
                revealTargetInExplorer));
            entries.push_back(makeAction(
                "复制文件路径",
                MacIconId::DocumentSheet, MacSemanticTint::None,
                [copyPathToClipboard, itemPathWx]() { copyPathToClipboard(itemPathWx); }));
            if (isCurrentActiveProject)
            {
                aPane->AppendGitContextMenuEntries(entries);
            }
            if (isCurrentActiveProject && item->CanDelete())
            {
                entries.push_back({LixteenMenuEntry::Kind::Separator});
                entries.push_back(makeAction(
                    "删除此文件",
                    MacIconId::DeleteEraser, MacSemanticTint::Red,
                    [aPane]() { aPane->TriggerDeleteItem(); }));
            }
        }
        else
        {
            entries.push_back(makeAction(
#ifdef __WXOSX__
                "在访达中打开目录",
#elif defined(__WXMSW__)
                "在文件资源管理器中打开目录",
#else
                "在文件管理器中打开目录",
#endif
                MacIconId::OpenFolder, MacSemanticTint::None,
                revealTargetInExplorer));
        }

        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeAction(
            "关闭所属项目",
            MacIconId::DeleteEraser, MacSemanticTint::Red,
            closeTargetProject));
        return entries;
    }

    // Role E: Library / Outputs Categories, Directories, Jobsets, & Other Files
    const bool isDirectory = !item->IsVirtualCategory() && (itemType == TREE_FILE_TYPE::DIRECTORY);
    const bool isLibraryItem =
        isLibCategory ||
        itemType == TREE_FILE_TYPE::SCHEMATIC_LIBFILE ||
        itemType == TREE_FILE_TYPE::SEXPR_SYMBOL_LIB_FILE ||
        itemType == TREE_FILE_TYPE::FOOTPRINT_FILE ||
        (isDirectory && itemPathWx.Lower().EndsWith(wxS(".pretty")));

    entries.push_back(makeHeader(
        isLibCategory ? "设计库与器件"
                      : (isOutCategory ? "文档与制造输出" : itemBaseUtf8),
        isLibraryItem ? MacSemanticTint::Violet
                      : (isOutCategory ? MacSemanticTint::Green : MacSemanticTint::Blue)));

    if (itemType == TREE_FILE_TYPE::JOBSET_FILE && !item->IsVirtualCategory())
    {
        entries.push_back(makeAction(
            "运行批处理任务 (Run Jobs)",
            MacIconId::SyncEco, MacSemanticTint::Blue,
            [aPane]() { aPane->TriggerRunJobsFile(); }));
    }
    else if (!isDirectory && !item->IsVirtualCategory())
    {
        entries.push_back(makeAction(
            "打开 / 预览文件",
            MacIconId::DocumentSheet, MacSemanticTint::Blue,
            [itemPathWx, aPane]()
            {
                if (!itemPathWx.IsEmpty())
                {
                    wxLaunchDefaultApplication(itemPathWx);
                }
                else
                {
                    aPane->TriggerOpenInTextEditor();
                }
            }));
    }

    if (isLibraryItem)
    {
        entries.push_back(makeAction(
            "打开统一封装与元器件数据库...",
            MacIconId::PartsDb, MacSemanticTint::Violet,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    OpenPartsDatabaseDialog("footprints");
                }
            }));
        entries.push_back(makeAction(
            "器件参数批量更新与 BOM 核验...",
            MacIconId::Properties, MacSemanticTint::Amber,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    OpenPartsDatabaseDialog("params");
                }
            }));
        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeAction(
            "立创 / LCSC 器件与 3D 封装一键导入...",
            MacIconId::SmartImport, MacSemanticTint::Blue,
            [this]() { OpenLcscImportDialog(); }));
        entries.push_back(makeAction(
            "将当前工程封装/符号选择性入库...",
            MacIconId::OpenFolder, MacSemanticTint::Teal,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    OpenProjectLibraryIngestDialog();
                }
            }));
        entries.push_back(makeAction(
            "AI 规格书识别建库与 3D 自动生成...",
            MacIconId::AiSparkles, MacSemanticTint::Violet,
            [this]() { OpenDatasheetAiDialog(); }));
    }

    if (isOutCategory)
    {
        entries.push_back(makeAction(
            "一键导出制板与贴片包 (Gerber / BOM / CPL)...",
            MacIconId::FabPackage, MacSemanticTint::Green,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    PromptManufacturingExportDialog();
                }
            }));
        entries.push_back(makeAction(
            "导出全套原理图 PDF...",
            MacIconId::DocumentSheet, MacSemanticTint::Blue,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportSchematicPdf();
                }
            }));
        entries.push_back(makeAction(
            "导出 PCB 正反面位号装配图 PDF...",
            MacIconId::DocumentSheet, MacSemanticTint::Copper,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportPcbAssemblyRefDesPdf();
                }
            }));
        entries.push_back(makeAction(
            "导出整板 3D STEP 模型 (.step)...",
            MacIconId::View3D, MacSemanticTint::Green,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportPcb3dModel();
                }
            }));
        entries.push_back(makeAction(
            "导出整板 2D 结构外框 DXF (.dxf)...",
            MacIconId::GraphicShapes, MacSemanticTint::Amber,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    (void)PromptExportPcbMechanicalDxf();
                }
            }));
        entries.push_back(makeAction(
            "导出诊断与 AI 审查报告...",
            MacIconId::AiSparkles, MacSemanticTint::Violet,
            [this, ensureTargetProjectActive]()
            {
                if (ensureTargetProjectActive())
                {
                    PromptExportDiagnosticsReport();
                }
            }));
    }

    entries.push_back(makeAction(
        "编译与联合检查项目 (ERC + DRC)",
        MacIconId::RuleCheck, MacSemanticTint::Teal,
        [this, ensureTargetProjectActive]()
        {
            if (ensureTargetProjectActive())
            {
                RunLiveChecks(true, true);
            }
        }));
    entries.push_back(makeExportSubmenu(false, false));

    entries.push_back({LixteenMenuEntry::Kind::Separator});
    if (isDirectory && isCurrentActiveProject)
    {
        entries.push_back(makeAction(
            "新建子文件夹...",
            MacIconId::OpenFolder, MacSemanticTint::None,
            [aPane]() { aPane->TriggerNewDirectory(); }));
    }
    if (!isDirectory && !item->IsVirtualCategory() &&
        itemType != TREE_FILE_TYPE::ZIP_ARCHIVE && itemType != TREE_FILE_TYPE::PDF &&
        isCurrentActiveProject)
    {
        entries.push_back(makeAction(
            "使用文本编辑器打开",
            MacIconId::DocumentSheet, MacSemanticTint::None,
            [aPane]() { aPane->TriggerOpenInTextEditor(); }));
    }
    entries.push_back(makeAction(
#ifdef __WXOSX__
        (!isDirectory && !item->IsVirtualCategory()) ? "在访达中定位"
                                                     : "在访达中打开目录",
#elif defined(__WXMSW__)
        (!isDirectory && !item->IsVirtualCategory()) ? "在文件资源管理器中定位"
                                                     : "在文件资源管理器中打开目录",
#else
        (!isDirectory && !item->IsVirtualCategory()) ? "在文件管理器中定位"
                                                     : "在文件管理器中打开目录",
#endif
        MacIconId::OpenFolder, MacSemanticTint::None,
        revealTargetInExplorer));
    if (!item->IsVirtualCategory())
    {
        entries.push_back(makeAction(
            "复制路径",
            MacIconId::DocumentSheet, MacSemanticTint::None,
            [copyPathToClipboard, itemPathWx]() { copyPathToClipboard(itemPathWx); }));
    }
    if (isCurrentActiveProject && !item->IsVirtualCategory() && item->CanRename())
    {
        entries.push_back(makeAction(
            "重命名...",
            MacIconId::Properties, MacSemanticTint::None,
            [aPane]() { aPane->TriggerRenameItem(); }));
    }
    if (isCurrentActiveProject && !item->IsVirtualCategory())
    {
        aPane->AppendGitContextMenuEntries(entries);
    }
    if (isCurrentActiveProject && !item->IsVirtualCategory() && item->CanDelete())
    {
        entries.push_back({LixteenMenuEntry::Kind::Separator});
        entries.push_back(makeAction(
            "删除",
            MacIconId::DeleteEraser, MacSemanticTint::Red,
            [aPane]() { aPane->TriggerDeleteItem(); }));
    }

    entries.push_back({LixteenMenuEntry::Kind::Separator});
    entries.push_back(makeAction(
        "关闭所属项目",
        MacIconId::DeleteEraser, MacSemanticTint::Red,
        closeTargetProject));
    return entries;
}

void LIXTEEN_WORKBENCH_HOST::ShowProjectTreeContextMenu(PROJECT_TREE_PANE* aPane,
                                                        wxTreeItemId       aItemId,
                                                        const wxPoint&     aTreeLocalPos)
{
    if (!aPane || !aPane->GetTree() || !aItemId.IsOk())
    {
        return;
    }

    const auto entries = BuildProjectTreeContextMenuEntries(aPane, aItemId);
    if (entries.empty())
    {
        return;
    }

    PROJECT_TREE* tree     = aPane->GetTree();
    wxPoint       localPos = aTreeLocalPos;
    if (localPos == wxDefaultPosition)
    {
        wxRect itemRc;
        if (tree->GetBoundingRect(aItemId, itemRc, true))
        {
            localPos = wxPoint(itemRc.x + tree->FromDIP(24), itemRc.y + itemRc.height / 2);
        }
        else
        {
            localPos = wxPoint(tree->FromDIP(20), tree->FromDIP(24));
        }
    }

    lixteen::wb::ShowLixteenPopupMenu(tree, entries, localPos);
}
