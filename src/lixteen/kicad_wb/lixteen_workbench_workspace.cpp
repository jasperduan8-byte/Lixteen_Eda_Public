#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_editor_bottom_strip.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "kicad_wb/lixteen_server_git_dialog.h"

#include <lixteen_load_status_bridge.h>
#include <paths.h>
#include <wx/choicdlg.h>
#include <wx/dcbuffer.h>
#include <wx/dcscreen.h>
#include <wx/dirdlg.h>
#include <wx/graphics.h>
#include <wx/utils.h>

using namespace lixteen::wb::host_detail;
using lixteen::wb::Wx;

namespace
{
class SeamlessSwitchCurtainPanel final : public wxPanel
{
public:
    SeamlessSwitchCurtainPanel(wxWindow* aParent,
                               const wxRect& aRect,
                               wxBitmap aSnapshot,
                               const wxString& aLabel)
        : wxPanel(aParent, wxID_ANY, aRect.GetPosition(), aRect.GetSize(), wxNO_BORDER)
        , m_snapshot(std::move(aSnapshot))
        , m_label(aLabel)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &SeamlessSwitchCurtainPanel::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz  = GetClientSize();
        const lixteen::wb::MacThemePalette pal =
            lixteen::wb::GetMacPalette(LixteenGetActiveThemeMode());
        if (m_snapshot.IsOk())
        {
            dc.DrawBitmap(m_snapshot, 0, 0, false);
        }
        else
        {
            dc.SetBackground(wxBrush(pal.surfaceBg));
            dc.Clear();
        }
        // Loading indicator is rendered exclusively by the bottom-left 12-petal Sequoia flower pill.
        (void)sz;
        (void)m_label;
    }

    wxBitmap m_snapshot;
    wxString m_label;
};

int NaturalCompareUtf8FileNames(std::string_view aLeft, std::string_view aRight)
{
    size_t i = 0;
    size_t j = 0;
    while (i < aLeft.size() && j < aRight.size())
    {
        const unsigned char c1 = static_cast<unsigned char>(aLeft[i]);
        const unsigned char c2 = static_cast<unsigned char>(aRight[j]);
        const bool          d1 = (c1 >= '0' && c1 <= '9');
        const bool          d2 = (c2 >= '0' && c2 <= '9');
        if (d1 && d2)
        {
            const size_t s1 = i;
            const size_t s2 = j;
            while (i < aLeft.size() && aLeft[i] >= '0' && aLeft[i] <= '9') ++i;
            while (j < aRight.size() && aRight[j] >= '0' && aRight[j] <= '9') ++j;

            size_t nz1 = s1;
            while (nz1 < i && aLeft[nz1] == '0') ++nz1;
            size_t nz2 = s2;
            while (nz2 < j && aRight[nz2] == '0') ++nz2;

            const size_t sig1 = i - nz1;
            const size_t sig2 = j - nz2;
            if (sig1 != sig2)
            {
                return (sig1 < sig2) ? -1 : 1;
            }
            for (size_t k = 0; k < sig1; ++k)
            {
                if (aLeft[nz1 + k] != aRight[nz2 + k])
                {
                    return (aLeft[nz1 + k] < aRight[nz2 + k]) ? -1 : 1;
                }
            }
            const size_t tot1 = i - s1;
            const size_t tot2 = j - s2;
            if (tot1 != tot2)
            {
                return (tot1 < tot2) ? -1 : 1;
            }
            continue;
        }
        const unsigned char l1 = static_cast<unsigned char>(std::tolower(c1));
        const unsigned char l2 = static_cast<unsigned char>(std::tolower(c2));
        if (l1 != l2)
        {
            return (l1 < l2) ? -1 : 1;
        }
        ++i;
        ++j;
    }
    if (i == aLeft.size() && j == aRight.size())
    {
        return 0;
    }
    return (i == aLeft.size()) ? -1 : 1;
}

std::string AsciiLowerCopy(std::string_view aStr)
{
    std::string out;
    out.reserve(aStr.size());
    for (unsigned char ch : aStr)
    {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

void CollectSubSheetsRecursive(const std::filesystem::path& aSheetFile,
                               std::vector<std::filesystem::path>& aOutOrdered,
                               std::unordered_set<std::string>& aVisitedKeys)
{
    std::error_code ec;
    if (aSheetFile.empty() || !std::filesystem::exists(aSheetFile, ec))
    {
        return;
    }
    const std::string key = NormalizeWorkspacePathKey(aSheetFile);
    if (!aVisitedKeys.insert(key).second)
    {
        return;
    }
    aOutOrdered.push_back(std::filesystem::absolute(aSheetFile, ec).lexically_normal());

    std::ifstream ifs(aSheetFile, std::ios::binary);
    if (!ifs)
    {
        return;
    }
    const std::filesystem::path baseDir = aSheetFile.parent_path();
    std::string                 line;
    while (std::getline(ifs, line))
    {
        const size_t pos = line.find("\"Sheetfile\"");
        if (pos == std::string::npos)
        {
            continue;
        }
        const size_t q1 = line.find('"', pos + 11);
        if (q1 == std::string::npos)
        {
            continue;
        }
        const size_t q2 = line.find('"', q1 + 1);
        if (q2 == std::string::npos || q2 <= q1 + 1)
        {
            continue;
        }
        const std::string           relUtf8 = line.substr(q1 + 1, q2 - q1 - 1);
        const std::filesystem::path relPath = PathFromUtf8(relUtf8);
        std::filesystem::path       child =
            relPath.is_absolute() ? relPath : (baseDir / relPath).lexically_normal();
        CollectSubSheetsRecursive(child, aOutOrdered, aVisitedKeys);
    }
}

}  // namespace
const LixteenWorkspaceProjectEntry* LIXTEEN_WORKBENCH_HOST::ActiveWorkspaceProject() const
{
    if (m_activeWorkspaceIdx < 0 ||
        static_cast<size_t>(m_activeWorkspaceIdx) >= m_workspaceProjects.size())
    {
        return nullptr;
    }
    return &m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
}

std::string LIXTEEN_WORKBENCH_HOST::ActiveProjectDisplayName() const
{
    if (const auto* active = ActiveWorkspaceProject(); active && !active->display_name.empty())
    {
        return active->display_name;
    }
    if (m_managerFrame && m_managerFrame->IsProjectActive())
    {
        const wxFileName projFn(m_managerFrame->GetProjectFileName());
        if (projFn.IsOk())
        {
            return SafeUtf8(projFn.GetName());
        }
    }
    return {};
}

int LIXTEEN_WORKBENCH_HOST::ActiveProjectColorSlot() const
{
    if (const auto* active = ActiveWorkspaceProject())
    {
        return active->color_slot;
    }
    return 0;
}

int LIXTEEN_WORKBENCH_HOST::findWorkspaceProjectIndex(const std::filesystem::path& aProjectFile) const
{
    const std::string targetKey = NormalizeWorkspacePathKey(aProjectFile);
    if (targetKey.empty())
    {
        return -1;
    }
    for (size_t i = 0; i < m_workspaceProjects.size(); ++i)
    {
        if (NormalizeWorkspacePathKey(m_workspaceProjects[i].project_file) == targetKey)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void LIXTEEN_WORKBENCH_HOST::recomputeWorkspaceProjectNames()
{
    std::vector<std::string> paths;
    paths.reserve(m_workspaceProjects.size());
    for (const auto& entry : m_workspaceProjects)
    {
        paths.push_back(PathToUtf8(entry.project_file));
    }
    const auto disambiguated = lixteen::workbench::ComputeDisambiguatedProjectNames(paths);
    for (size_t i = 0; i < m_workspaceProjects.size() && i < disambiguated.size(); ++i)
    {
        m_workspaceProjects[i].display_name = disambiguated[i];
    }
}

void LIXTEEN_WORKBENCH_HOST::scanWorkspaceProjectFiles(LixteenWorkspaceProjectEntry& aEntry) const
{
    std::error_code ec;
    aEntry.schematic_files.clear();
    aEntry.pcb_files.clear();
    if (aEntry.project_file.empty())
    {
        return;
    }

    aEntry.project_dir = aEntry.project_file.parent_path();
    aEntry.raw_name    = PathToUtf8(aEntry.project_file.stem());

    std::vector<std::filesystem::path> seedSch;
    std::vector<std::filesystem::path> seedPcb;

    const std::string rawPro = ReadWholeTextFile(aEntry.project_file);
    if (!rawPro.empty())
    {
        const nlohmann::json j = nlohmann::json::parse(rawPro, nullptr, false);
        if (j.is_object())
        {
            if (j.contains("schematic") && j["schematic"].is_object() &&
                j["schematic"].contains("top_level_sheets") &&
                j["schematic"]["top_level_sheets"].is_array())
            {
                for (const auto& item : j["schematic"]["top_level_sheets"])
                {
                    if (!item.is_object()) continue;
                    const std::string fn = item.value("filename", std::string());
                    if (fn.empty()) continue;
                    const std::filesystem::path p = PathFromUtf8(fn);
                    const std::filesystem::path abs =
                        p.is_absolute() ? p : (aEntry.project_dir / p).lexically_normal();
                    if (std::filesystem::exists(abs, ec))
                    {
                        seedSch.push_back(abs);
                    }
                }
            }
            if (j.contains("sheets") && j["sheets"].is_array())
            {
                for (const auto& pair : j["sheets"])
                {
                    std::string fn;
                    if (pair.is_array() && pair.size() >= 2 && pair[1].is_string())
                    {
                        fn = pair[1].get<std::string>();
                    }
                    if (!fn.empty())
                    {
                        const std::filesystem::path p = PathFromUtf8(fn);
                        const std::filesystem::path abs =
                            p.is_absolute() ? p : (aEntry.project_dir / p).lexically_normal();
                        if (std::filesystem::exists(abs, ec))
                        {
                            seedSch.push_back(abs);
                        }
                    }
                }
            }
            if (j.contains("boards") && j["boards"].is_array())
            {
                for (const auto& pair : j["boards"])
                {
                    std::string fn;
                    if (pair.is_array() && pair.size() >= 2 && pair[1].is_string())
                    {
                        fn = pair[1].get<std::string>();
                    }
                    else if (pair.is_string())
                    {
                        fn = pair.get<std::string>();
                    }
                    if (!fn.empty())
                    {
                        const std::filesystem::path p = PathFromUtf8(fn);
                        const std::filesystem::path abs =
                            p.is_absolute() ? p : (aEntry.project_dir / p).lexically_normal();
                        if (std::filesystem::exists(abs, ec))
                        {
                            seedPcb.push_back(abs);
                        }
                    }
                }
            }
        }
    }

    const std::filesystem::path defaultSch =
        aEntry.project_dir / PathFromUtf8(aEntry.raw_name + ".kicad_sch");
    if (std::filesystem::exists(defaultSch, ec))
    {
        seedSch.push_back(defaultSch);
    }
    const std::filesystem::path legacySch =
        aEntry.project_dir / PathFromUtf8(aEntry.raw_name + ".sch");
    if (!std::filesystem::exists(defaultSch, ec) && std::filesystem::exists(legacySch, ec))
    {
        seedSch.push_back(legacySch);
    }

    std::unordered_set<std::string> visitedSch;
    for (const auto& s : seedSch)
    {
        CollectSubSheetsRecursive(s, aEntry.schematic_files, visitedSch);
    }

    const std::filesystem::path defaultPcb =
        aEntry.project_dir / PathFromUtf8(aEntry.raw_name + ".kicad_pcb");
    if (std::filesystem::exists(defaultPcb, ec))
    {
        seedPcb.push_back(defaultPcb);
    }
    const std::filesystem::path legacyPcb =
        aEntry.project_dir / PathFromUtf8(aEntry.raw_name + ".brd");
    if (!std::filesystem::exists(defaultPcb, ec) && std::filesystem::exists(legacyPcb, ec))
    {
        seedPcb.push_back(legacyPcb);
    }

    int                                otherProjCount = 0;
    std::vector<std::filesystem::path> dirSch;
    std::vector<std::filesystem::path> dirPcb;
    const std::string                  selfProKey  = NormalizeWorkspacePathKey(aEntry.project_file);
    const std::string                  rawNameLow  = AsciiLowerCopy(aEntry.raw_name);

    for (auto it = std::filesystem::directory_iterator(aEntry.project_dir, ec);
         !ec && it != std::filesystem::directory_iterator();
         it.increment(ec))
    {
        if (!it->is_regular_file(ec))
        {
            continue;
        }
        const std::filesystem::path p        = it->path();
        const std::string           baseLow  = AsciiLowerCopy(PathToUtf8(p.filename()));
        const std::string           extLow   = AsciiLowerCopy(PathToUtf8(p.extension()));
        if (baseLow.rfind("_autosave-", 0) == 0 || baseLow.rfind("~", 0) == 0)
        {
            continue;
        }
        if (extLow == ".kicad_pro" || extLow == ".pro")
        {
            if (NormalizeWorkspacePathKey(p) != selfProKey)
            {
                const std::string stemLow = AsciiLowerCopy(PathToUtf8(p.stem()));
                if (stemLow != rawNameLow)
                {
                    ++otherProjCount;
                }
            }
            continue;
        }
        if (extLow == ".kicad_sch" || extLow == ".sch")
        {
            dirSch.push_back(std::filesystem::absolute(p, ec).lexically_normal());
        }
        else if (extLow == ".kicad_pcb" || extLow == ".brd")
        {
            dirPcb.push_back(std::filesystem::absolute(p, ec).lexically_normal());
        }
    }

    std::sort(dirSch.begin(), dirSch.end(),
              [](const std::filesystem::path& a, const std::filesystem::path& b)
              {
                  return NaturalCompareUtf8FileNames(PathToUtf8(a.filename()),
                                                     PathToUtf8(b.filename())) < 0;
              });
    std::sort(dirPcb.begin(), dirPcb.end(),
              [](const std::filesystem::path& a, const std::filesystem::path& b)
              {
                  return NaturalCompareUtf8FileNames(PathToUtf8(a.filename()),
                                                     PathToUtf8(b.filename())) < 0;
              });

    if (otherProjCount == 0)
    {
        for (const auto& s : dirSch)
        {
            if (visitedSch.insert(NormalizeWorkspacePathKey(s)).second)
            {
                aEntry.schematic_files.push_back(s);
            }
        }
    }

    std::unordered_set<std::string> visitedPcb;
    for (const auto& p : seedPcb)
    {
        if (std::filesystem::exists(p, ec) && visitedPcb.insert(NormalizeWorkspacePathKey(p)).second)
        {
            aEntry.pcb_files.push_back(std::filesystem::absolute(p, ec).lexically_normal());
        }
    }
    if (otherProjCount == 0)
    {
        for (const auto& p : dirPcb)
        {
            if (visitedPcb.insert(NormalizeWorkspacePathKey(p)).second)
            {
                aEntry.pcb_files.push_back(p);
            }
        }
    }

    std::sort(aEntry.schematic_files.begin(), aEntry.schematic_files.end(),
              [](const std::filesystem::path& a, const std::filesystem::path& b)
              {
                  return NaturalCompareUtf8FileNames(PathToUtf8(a.filename()),
                                                     PathToUtf8(b.filename())) < 0;
              });
}

void LIXTEEN_WORKBENCH_HOST::resetPerProjectSessionState()
{
    m_activeAgentBatch.reset();
    m_completedAgentBatches.clear();
    m_pendingCrossProbe.clear();
    m_beaconActive.clear();
    m_beaconTriggered.clear();
    m_schLinkCtx                         = lixteen::wb::CanvasLinkContext{};
    m_schLinkCtx.editor                  = "schematic";
    m_schLinkCtx.cross_probing_enabled   = m_uiPrefs.cross_probing_enabled;
    m_pcbLinkCtx                         = lixteen::wb::CanvasLinkContext{};
    m_pcbLinkCtx.editor                  = "pcb";
    m_pcbLinkCtx.cross_probing_enabled   = m_uiPrefs.cross_probing_enabled;
    m_schLinkCtxPopulated                = false;
    m_pcbLinkCtxPopulated                = false;
    m_quickFindQuery.clear();
    m_quickFindHits.clear();
    m_quickFindIndex = -1;
    if (m_workspaceProjects.empty())
    {
        SetGlobalNetPaneShown(false);
    }
    RefreshDiagnosticViews();
}

void LIXTEEN_WORKBENCH_HOST::SetProjectSwitchInProgress(bool aInProgress)
{
    if (aInProgress)
    {
        ++m_projectSwitchDepth;
    }
    else if (m_projectSwitchDepth > 0)
    {
        --m_projectSwitchDepth;
    }
}

void LIXTEEN_WORKBENCH_HOST::SnapshotActiveWorkspaceProject()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive() ||
        m_activeWorkspaceIdx < 0 ||
        static_cast<size_t>(m_activeWorkspaceIdx) >= m_workspaceProjects.size())
    {
        return;
    }

    auto& active         = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
    active.last_doc_kind = ActiveDocumentKind();
    if (KIWAY_PLAYER* schPl = LoadedPlayer(FRAME_SCH))
    {
        const wxString fn = schPl->GetActiveViewFileName();
        if (!fn.IsEmpty())
        {
            const std::filesystem::path sp(fn.wc_str());
            if (!m_closingSheetGuard && m_suppressRecordOpenSheetDepth == 0 &&
                m_suppressAutoActivateDepth == 0)
            {
                active.last_active_sch_file = sp;
                const std::string key = NormalizeWorkspacePathKey(sp);
                bool              found = false;
                for (const auto& existing : active.open_schematic_files)
                {
                    if (NormalizeWorkspacePathKey(existing) == key)
                    {
                        found = true;
                        break;
                    }
                }
                if (!found)
                {
                    active.open_schematic_files.push_back(sp);
                }
            }
        }
    }
    active.pcb_open = (LoadedPlayer(FRAME_PCB_EDITOR) != nullptr);
    if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
    {
        active.tree_expanded = treePane->IsWorkspaceProjectExpanded(PathToWx(active.project_file));
        const auto treeSch = treePane->GetSchematicFiles();
        if (!treeSch.empty())
        {
            active.schematic_files.clear();
            for (const wxString& s : treeSch)
            {
                active.schematic_files.emplace_back(s.wc_str());
            }
        }
    }
    if (active.pcb_files.empty())
    {
        scanWorkspaceProjectFiles(active);
    }
}

std::vector<std::filesystem::path> LIXTEEN_WORKBENCH_HOST::ListActiveProjectOpenSchematics() const
{
    std::vector<std::filesystem::path> out;
    if (m_activeWorkspaceIdx >= 0 &&
        static_cast<size_t>(m_activeWorkspaceIdx) < m_workspaceProjects.size())
    {
        out = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)].open_schematic_files;
    }
    if (out.empty() && m_managerFrame)
    {
        if (KIWAY_PLAYER* schPl = LoadedPlayer(FRAME_SCH))
        {
            const wxString fn = schPl->GetActiveViewFileName();
            if (!fn.IsEmpty())
            {
                out.emplace_back(fn.wc_str());
            }
        }
    }
    return out;
}

void LIXTEEN_WORKBENCH_HOST::RecordOpenSchematicSheet(const std::filesystem::path& aSheetPath)
{
    if (m_closingSheetGuard || m_suppressRecordOpenSheetDepth > 0 ||
        m_suppressAutoActivateDepth > 0 || aSheetPath.empty() || m_activeWorkspaceIdx < 0 ||
        static_cast<size_t>(m_activeWorkspaceIdx) >= m_workspaceProjects.size())
    {
        return;
    }
    auto&             active = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
    const std::string key    = NormalizeWorkspacePathKey(aSheetPath);
    bool              found  = false;
    for (const auto& existing : active.open_schematic_files)
    {
        if (NormalizeWorkspacePathKey(existing) == key)
        {
            found = true;
            break;
        }
    }
    if (!found)
    {
        active.open_schematic_files.push_back(aSheetPath);
    }
    active.last_active_sch_file = aSheetPath;
    active.last_doc_kind        = lixteen::workbench::DocumentKind::Schematic;
}

void LIXTEEN_WORKBENCH_HOST::recordActiveSchematicSheetIfOpen()
{
    if (!m_managerFrame)
    {
        return;
    }
    if (KIWAY_PLAYER* schPl = LoadedPlayer(FRAME_SCH))
    {
        const wxString fn = schPl->GetActiveViewFileName();
        if (!fn.IsEmpty())
        {
            RecordOpenSchematicSheet(std::filesystem::path(fn.wc_str()));
            if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
            {
                treePane->HighlightActiveFile(fn);
            }
            SyncAllPlayerTitles();
            SyncToolbarChromeState();
            refreshLinkBarChrome();
            RefreshEditorBottomStrips(false);
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::RecordOpenPcb()
{
    if (m_activeWorkspaceIdx < 0 ||
        static_cast<size_t>(m_activeWorkspaceIdx) >= m_workspaceProjects.size())
    {
        return;
    }
    auto& active         = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
    active.pcb_open      = true;
    active.last_doc_kind = lixteen::workbench::DocumentKind::Pcb;
}

bool LIXTEEN_WORKBENCH_HOST::IsWorkspaceSheetOpen(const std::filesystem::path& aProjectFile,
                                                  const std::filesystem::path& aSheetPath) const
{
    if (aSheetPath.empty())
    {
        return false;
    }
    const int idx = aProjectFile.empty() ? m_activeWorkspaceIdx : findWorkspaceProjectIndex(aProjectFile);
    if (idx < 0 || static_cast<size_t>(idx) >= m_workspaceProjects.size())
    {
        return false;
    }
    const std::string targetKey = NormalizeWorkspacePathKey(aSheetPath);
    const auto&       entry     = m_workspaceProjects[static_cast<size_t>(idx)];
    for (const auto& s : entry.open_schematic_files)
    {
        if (NormalizeWorkspacePathKey(s) == targetKey)
        {
            return true;
        }
    }
    if (idx == m_activeWorkspaceIdx && m_managerFrame)
    {
        if (KIWAY_PLAYER* schPl = LoadedPlayer(FRAME_SCH))
        {
            const wxString cur = schPl->GetActiveViewFileName();
            if (!cur.IsEmpty() && NormalizeWorkspacePathKey(std::filesystem::path(cur.wc_str())) == targetKey)
            {
                return true;
            }
        }
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::HasAnyOpenWorkspaceSchematic(const std::filesystem::path& aProjectFile) const
{
    const int idx = aProjectFile.empty() ? m_activeWorkspaceIdx : findWorkspaceProjectIndex(aProjectFile);
    if (idx < 0 || static_cast<size_t>(idx) >= m_workspaceProjects.size())
    {
        return false;
    }
    if (!m_workspaceProjects[static_cast<size_t>(idx)].open_schematic_files.empty())
    {
        return true;
    }
    return (idx == m_activeWorkspaceIdx && LoadedPlayer(FRAME_SCH) != nullptr);
}

bool LIXTEEN_WORKBENCH_HOST::IsWorkspacePcbOpen(const std::filesystem::path& aProjectFile) const
{
    const int idx = aProjectFile.empty() ? m_activeWorkspaceIdx : findWorkspaceProjectIndex(aProjectFile);
    if (idx < 0 || static_cast<size_t>(idx) >= m_workspaceProjects.size())
    {
        return false;
    }
    if (idx == m_activeWorkspaceIdx && m_managerFrame)
    {
        return LoadedPlayer(FRAME_PCB_EDITOR) != nullptr;
    }
    return m_workspaceProjects[static_cast<size_t>(idx)].pcb_open;
}

bool LIXTEEN_WORKBENCH_HOST::IsWorkspaceProjectTreeExpanded(const std::filesystem::path& aProjectFile) const
{
    if (m_managerFrame && !aProjectFile.empty())
    {
        if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
        {
            return treePane->IsWorkspaceProjectExpanded(PathToWx(aProjectFile));
        }
    }
    const int idx = findWorkspaceProjectIndex(aProjectFile);
    if (idx >= 0 && static_cast<size_t>(idx) < m_workspaceProjects.size())
    {
        return m_workspaceProjects[static_cast<size_t>(idx)].tree_expanded;
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::SetWorkspaceProjectTreeExpanded(const std::filesystem::path& aProjectFile,
                                                             bool aExpanded)
{
    const int idx = findWorkspaceProjectIndex(aProjectFile);
    if (idx >= 0 && static_cast<size_t>(idx) < m_workspaceProjects.size())
    {
        m_workspaceProjects[static_cast<size_t>(idx)].tree_expanded = aExpanded;
    }
    if (m_managerFrame && !aProjectFile.empty())
    {
        if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
        {
            return treePane->SetWorkspaceProjectExpanded(PathToWx(aProjectFile), aExpanded);
        }
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::CloseWorkspaceSchematicSheet(const std::filesystem::path& aProjectFile,
                                                          const std::filesystem::path& aSheetPath)
{
    if (!m_managerFrame || aSheetPath.empty())
    {
        return false;
    }
    const int idx = aProjectFile.empty() ? m_activeWorkspaceIdx : findWorkspaceProjectIndex(aProjectFile);
    if (idx < 0 || static_cast<size_t>(idx) >= m_workspaceProjects.size())
    {
        return false;
    }

    auto&             entry     = m_workspaceProjects[static_cast<size_t>(idx)];
    const std::string targetKey = NormalizeWorkspacePathKey(aSheetPath);
    const bool        isActProj = (idx == m_activeWorkspaceIdx);

    // Ensure current live sheet is represented before computing remaining sheets
    if (isActProj && entry.open_schematic_files.empty())
    {
        if (KIWAY_PLAYER* schPl = LoadedPlayer(FRAME_SCH))
        {
            const wxString cur = schPl->GetActiveViewFileName();
            if (!cur.IsEmpty())
            {
                entry.open_schematic_files.emplace_back(cur.wc_str());
            }
        }
    }

    size_t removedPos = entry.open_schematic_files.size();
    for (size_t i = 0; i < entry.open_schematic_files.size(); ++i)
    {
        if (NormalizeWorkspacePathKey(entry.open_schematic_files[i]) == targetKey)
        {
            removedPos = i;
            break;
        }
    }
    if (removedPos == entry.open_schematic_files.size())
    {
        return false;
    }

    const std::vector<std::filesystem::path> prevOpen = entry.open_schematic_files;
    const std::filesystem::path              prevLast = entry.last_active_sch_file;
    entry.open_schematic_files.erase(entry.open_schematic_files.begin() +
                                     static_cast<std::ptrdiff_t>(removedPos));

    if (!isActProj)
    {
        if (NormalizeWorkspacePathKey(entry.last_active_sch_file) == targetKey)
        {
            entry.last_active_sch_file =
                entry.open_schematic_files.empty() ? std::filesystem::path()
                                                   : entry.open_schematic_files.back();
        }
        if (entry.open_schematic_files.empty() &&
            entry.last_doc_kind == lixteen::workbench::DocumentKind::Schematic)
        {
            entry.last_doc_kind = entry.pcb_open ? lixteen::workbench::DocumentKind::Pcb
                                                 : lixteen::workbench::DocumentKind::Welcome;
        }
        SyncToolbarChromeState();
        return true;
    }

    struct ClosingGuard
    {
        bool& flag;
        explicit ClosingGuard(bool& f) : flag(f) { flag = true; }
        ~ClosingGuard() { flag = false; }
    } guard(m_closingSheetGuard);

    if (entry.open_schematic_files.empty())
    {
        entry.last_active_sch_file.clear();
        StageActiveProjectModifiedDocuments();
        m_parkedHotDocs.erase(NormalizeWorkspacePathKey(entry.project_file) + "|sch");
        if (KIWAY_PLAYER* schPl = LoadedPlayer(FRAME_SCH))
        {
            if (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single)
            {
                SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
            }
            schPl->LixteenEnterEmptyStandby();
        }
        if (LoadedPlayer(FRAME_PCB_EDITOR) != nullptr)
        {
            SwitchToDocumentKind(lixteen::workbench::DocumentKind::Pcb);
        }
        else
        {
            SwitchToDocumentKind(lixteen::workbench::DocumentKind::Welcome);
        }
        SyncWorkbenchTitle();
        SyncToolbarChromeState();
        RefreshEditorBottomStrips(false);
        return true;
    }

    wxString activeViewFile;
    if (KIWAY_PLAYER* schPl = LoadedPlayer(FRAME_SCH))
    {
        activeViewFile = schPl->GetActiveViewFileName();
    }
    const bool wasViewingClosed =
        !activeViewFile.IsEmpty() &&
        NormalizeWorkspacePathKey(std::filesystem::path(activeViewFile.wc_str())) == targetKey;
    if (wasViewingClosed)
    {
        const size_t nextIdx =
            (removedPos < entry.open_schematic_files.size())
                ? removedPos
                : (entry.open_schematic_files.size() - 1);
        const std::filesystem::path nextSheet = entry.open_schematic_files[nextIdx];
        entry.last_active_sch_file            = nextSheet;
        m_closingSheetGuard                   = false;
        (void)NavigateToSchematicSheet(nextSheet);
    }
    else
    {
        SyncAllPlayerTitles();
        SyncToolbarChromeState();
        RefreshEditorBottomStrips(false);
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::CloseOtherActiveSchematicSheets(const std::filesystem::path& aKeepSheetPath)
{
    if (aKeepSheetPath.empty() || m_activeWorkspaceIdx < 0 ||
        static_cast<size_t>(m_activeWorkspaceIdx) >= m_workspaceProjects.size())
    {
        return false;
    }
    auto& entry = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
    entry.open_schematic_files.clear();
    entry.open_schematic_files.push_back(aKeepSheetPath);
    entry.last_active_sch_file = aKeepSheetPath;
    (void)NavigateToSchematicSheet(aKeepSheetPath);
    RefreshEditorBottomStrips(false);
    SyncToolbarChromeState();
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::CloseAllActiveSchematicSheets()
{
    if (!m_managerFrame || m_activeWorkspaceIdx < 0 ||
        static_cast<size_t>(m_activeWorkspaceIdx) >= m_workspaceProjects.size())
    {
        return false;
    }
    auto&                                    entry    = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
    const std::vector<std::filesystem::path> prevOpen = entry.open_schematic_files;
    const std::filesystem::path              prevLast = entry.last_active_sch_file;

    struct ClosingGuard
    {
        bool& flag;
        explicit ClosingGuard(bool& f) : flag(f) { flag = true; }
        ~ClosingGuard() { flag = false; }
    } guard(m_closingSheetGuard);

    entry.open_schematic_files.clear();
    entry.last_active_sch_file.clear();
    StageActiveProjectModifiedDocuments();
    m_parkedHotDocs.erase(NormalizeWorkspacePathKey(entry.project_file) + "|sch");
    if (KIWAY_PLAYER* schPl = LoadedPlayer(FRAME_SCH))
    {
        if (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single)
        {
            SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
        }
        schPl->LixteenEnterEmptyStandby();
    }
    if (LoadedPlayer(FRAME_PCB_EDITOR) != nullptr)
    {
        SwitchToDocumentKind(lixteen::workbench::DocumentKind::Pcb);
    }
    else
    {
        SwitchToDocumentKind(lixteen::workbench::DocumentKind::Welcome);
    }
    SyncWorkbenchTitle();
    SyncToolbarChromeState();
    RefreshEditorBottomStrips(false);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::CloseWorkspacePcb(const std::filesystem::path& aProjectFile)
{
    if (!m_managerFrame)
    {
        return false;
    }
    const int idx = aProjectFile.empty() ? m_activeWorkspaceIdx : findWorkspaceProjectIndex(aProjectFile);
    if (idx < 0 || static_cast<size_t>(idx) >= m_workspaceProjects.size())
    {
        return false;
    }
    auto&      entry     = m_workspaceProjects[static_cast<size_t>(idx)];
    const bool isActProj = (idx == m_activeWorkspaceIdx);

    if (!isActProj)
    {
        entry.pcb_open = false;
        m_parkedHotDocs.erase(NormalizeWorkspacePathKey(entry.project_file) + "|pcb");
        if (entry.last_doc_kind == lixteen::workbench::DocumentKind::Pcb)
        {
            entry.last_doc_kind = entry.open_schematic_files.empty()
                                      ? lixteen::workbench::DocumentKind::Welcome
                                      : lixteen::workbench::DocumentKind::Schematic;
        }
        SyncToolbarChromeState();
        return true;
    }

    StageActiveProjectModifiedDocuments();
    m_parkedHotDocs.erase(NormalizeWorkspacePathKey(entry.project_file) + "|pcb");
    if (KIWAY_PLAYER* pcbPl = LoadedPlayer(FRAME_PCB_EDITOR))
    {
        if (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single)
        {
            SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
        }
        pcbPl->LixteenEnterEmptyStandby();
    }
    entry.pcb_open = false;
    if (LoadedPlayer(FRAME_SCH) != nullptr)
    {
        SwitchToDocumentKind(lixteen::workbench::DocumentKind::Schematic);
    }
    else
    {
        SwitchToDocumentKind(lixteen::workbench::DocumentKind::Welcome);
    }
    SyncWorkbenchTitle();
    SyncToolbarChromeState();
    RefreshEditorBottomStrips(false);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::CloseActiveDocument()
{
    if (!m_managerFrame)
    {
        return false;
    }
    const auto* active = ActiveWorkspaceProject();
    const std::filesystem::path activeProj = active ? active->project_file : std::filesystem::path();
    const auto kind = ActiveDocumentKind();
    if (kind == lixteen::workbench::DocumentKind::Schematic)
    {
        std::filesystem::path activeSheet;
        if (KIWAY_PLAYER* pl = ActivePlayer())
        {
            const wxString fn = pl->GetActiveViewFileName();
            if (!fn.IsEmpty())
            {
                activeSheet = std::filesystem::path(fn.wc_str());
            }
        }
        if (activeSheet.empty() && active && !active->last_active_sch_file.empty())
        {
            activeSheet = active->last_active_sch_file;
        }
        if (!activeSheet.empty() && !activeProj.empty())
        {
            return CloseWorkspaceSchematicSheet(activeProj, activeSheet);
        }
        RequestCloseTab(FRAME_SCH);
        return true;
    }
    if (kind == lixteen::workbench::DocumentKind::Pcb)
    {
        if (!activeProj.empty())
        {
            return CloseWorkspacePcb(activeProj);
        }
        RequestCloseTab(FRAME_PCB_EDITOR);
        return true;
    }
    return false;
}

void LIXTEEN_WORKBENCH_HOST::RegisterOrActivateWorkspaceProject(
    const std::filesystem::path& aProjectFile)
{
    if (aProjectFile.empty())
    {
        return;
    }

    std::error_code ec;
    const std::filesystem::path absProj = std::filesystem::absolute(aProjectFile, ec).lexically_normal();
    const std::string           newKey  = NormalizeWorkspacePathKey(absProj);
    const std::string           oldKey =
        (m_activeWorkspaceIdx >= 0 &&
         static_cast<size_t>(m_activeWorkspaceIdx) < m_workspaceProjects.size())
            ? NormalizeWorkspacePathKey(
                  m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)].project_file)
            : std::string();

    // Keep M2 multi-format sequential test fixtures strictly isolated to single-project tree layout
    if (isM2AutoTestScheduled())
    {
        m_workspaceProjects.erase(
            std::remove_if(m_workspaceProjects.begin(), m_workspaceProjects.end(),
                           [&](const LixteenWorkspaceProjectEntry& e)
                           {
                               return NormalizeWorkspacePathKey(e.project_file) != newKey;
                           }),
            m_workspaceProjects.end());
        m_activeWorkspaceIdx = m_workspaceProjects.empty() ? -1 : 0;
    }

    int idx = findWorkspaceProjectIndex(absProj);
    if (idx >= 0)
    {
        m_activeWorkspaceIdx = idx;
        scanWorkspaceProjectFiles(m_workspaceProjects[static_cast<size_t>(idx)]);
    }
    else
    {
        bool used[6]{};
        for (const auto& e : m_workspaceProjects)
        {
            used[((e.color_slot % 6) + 6) % 6] = true;
        }
        int chosenSlot = static_cast<int>(m_workspaceProjects.size()) % 6;
        for (int s = 0; s < 6; ++s)
        {
            if (!used[s])
            {
                chosenSlot = s;
                break;
            }
        }

        LixteenWorkspaceProjectEntry entry;
        entry.project_file = absProj;
        entry.project_dir  = absProj.parent_path();
        entry.raw_name     = PathToUtf8(absProj.stem());
        entry.color_slot   = chosenSlot;
        scanWorkspaceProjectFiles(entry);
        m_workspaceProjects.push_back(std::move(entry));
        m_activeWorkspaceIdx = static_cast<int>(m_workspaceProjects.size()) - 1;
    }

    recomputeWorkspaceProjectNames();
    if (oldKey != newKey)
    {
        resetPerProjectSessionState();
        if (m_managerFrame && m_globalNetPane && IsGlobalNetPaneShown())
        {
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            m_managerFrame->CallAfter([this, aliveWeak]()
            {
                const auto alive = aliveWeak.lock();
                if (alive && alive->load() && m_globalNetPane && IsGlobalNetPaneShown())
                {
                    m_globalNetPane->ReloadOccurrences();
                }
            });
        }
    }
    SyncWorkbenchTitle();
    SyncToolbarChromeState();
    refreshLinkBarChrome();
    RefreshWelcomePanel();
}

void LIXTEEN_WORKBENCH_HOST::OnActiveProjectClosed(const std::filesystem::path& aProjectFile,
                                                   bool aAutoActivateNext)
{
    const int idx = findWorkspaceProjectIndex(aProjectFile);
    if (idx >= 0)
    {
        m_workspaceProjects.erase(m_workspaceProjects.begin() + idx);
    }
    m_activeWorkspaceIdx = -1;
    recomputeWorkspaceProjectNames();
    resetPerProjectSessionState();

    if (aAutoActivateNext && !m_suppressAutoActivateOnClose &&
        !m_workspaceProjects.empty() && m_managerFrame)
    {
        const int nextIdx = std::clamp(idx >= 0 ? idx : 0, 0,
                                       static_cast<int>(m_workspaceProjects.size()) - 1);
        const std::filesystem::path nextProj =
            m_workspaceProjects[static_cast<size_t>(nextIdx)].project_file;
        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
        m_managerFrame->CallAfter([this, aliveWeak, nextProj]()
        {
            if (const auto alive = aliveWeak.lock(); alive && alive->load())
            {
                SwitchToWorkspaceProject(nextProj, true);
            }
        });
        return;
    }

    SyncWorkbenchTitle();
    SyncToolbarChromeState();
    refreshLinkBarChrome();
    RefreshWelcomePanel();
}

bool LIXTEEN_WORKBENCH_HOST::hasFreshHotCachedDocForSwitch(
    const std::filesystem::path& aProjectFile,
    std::optional<FRAME_T>       aFrameHint) const
{
    if (aProjectFile.empty())
    {
        return false;
    }
    const std::string projKey = NormalizeWorkspacePathKey(aProjectFile);
    if (projKey.empty())
    {
        return false;
    }

    auto resolveExpectedDefaultDoc = [&](FRAME_T aFt) -> std::filesystem::path
    {
        const int wsIdx = findWorkspaceProjectIndex(aProjectFile);
        if (wsIdx >= 0 && wsIdx < static_cast<int>(m_workspaceProjects.size()))
        {
            const auto& wsEntry = m_workspaceProjects[static_cast<std::size_t>(wsIdx)];
            if (aFt == FRAME_SCH && !wsEntry.last_active_sch_file.empty())
            {
                return wsEntry.last_active_sch_file;
            }
            if (aFt == FRAME_PCB_EDITOR && !wsEntry.pcb_files.empty())
            {
                return wsEntry.pcb_files.front();
            }
        }
        std::filesystem::path fallback = aProjectFile;
        fallback.replace_extension(aFt == FRAME_PCB_EDITOR ? ".kicad_pcb" : ".kicad_sch");
        return fallback;
    };

    auto checkSlot = [&](FRAME_T aFt) -> bool
    {
        const std::string key = projKey + (aFt == FRAME_PCB_EDITOR ? "|pcb" : "|sch");
        const auto        it  = m_parkedHotDocs.find(key);
        if (it == m_parkedHotDocs.end() || it->second.bundle == nullptr)
        {
            return false;
        }

        const wxString                     primaryWx = it->second.bundle->GetPrimaryFilePath();
        const std::filesystem::path        primaryPath =
            primaryWx.IsEmpty() ? std::filesystem::path() : std::filesystem::path(primaryWx.wc_str());
        std::vector<std::filesystem::path> trackedPaths;
        for (const wxString& wfp : it->second.bundle->GetTrackedFilePaths())
        {
            if (!wfp.IsEmpty())
            {
                trackedPaths.emplace_back(wfp.wc_str());
            }
        }

        const std::filesystem::path targetDoc = resolveExpectedDefaultDoc(aFt);
        const std::filesystem::path expectedRoot =
            (aFt == FRAME_PCB_EDITOR) ? targetDoc : std::filesystem::path();
        if (!lixteen::workbench::DoesHotDocBundleMatchTargetPath(
                primaryPath, trackedPaths, expectedRoot, targetDoc))
        {
            return false;
        }

        if (!primaryPath.empty() && lixteen::workbench::HasForeignLockFile(primaryPath))
        {
            return false;
        }
        for (const auto& tp : trackedPaths)
        {
            if (lixteen::workbench::HasForeignLockFile(tp))
            {
                return false;
            }
        }

        return lixteen::workbench::AreHotDocFileStampsFresh(it->second.file_stamps);
    };

    if (aFrameHint.has_value())
    {
        return checkSlot(*aFrameHint);
    }
    return checkSlot(FRAME_SCH) || checkSlot(FRAME_PCB_EDITOR);
}

void LIXTEEN_WORKBENCH_HOST::beginSeamlessSwitchCurtain(const std::string& aTargetLabelUtf8)
{
    ++m_seamlessCurtainDepth;
    ++m_projectSwitchDepth;
    if (m_seamlessCurtainDepth != 1)
    {
        return;
    }
    if (!m_notebook || !m_managerFrame || m_managerFrame->IsBeingDeleted() || m_appClosing ||
        !m_managerFrame->IsShown() || m_managerFrame->IsIconized())
    {
        return;
    }
    // Only engage the seamless canvas curtain when switching AWAY from an active editor
    // (never needed if already sitting on the Welcome page, and skipped when a hot-cached
    // target document will swap in place in < 50 ms!).
    if (ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome ||
        aTargetLabelUtf8 == "__HOT_FAST_SWITCH__")
    {
        return;
    }

    wxWindow*    slotParent = m_notebook->GetParent();
    const wxRect nbRect     = m_notebook->GetRect();
    if (!slotParent || nbRect.width < 40 || nbRect.height < 40)
    {
        return;
    }

    // Dismiss any open popup menu BEFORE taking a clean backdrop so floating menu rectangles
    // can never be captured into the transition curtain as frozen color blocks!
    LixteenDismissAllFloatingOverlays();

    wxBitmap snapshot;
#ifdef __WXMSW__
    if (HWND nbHwnd = static_cast<HWND>(m_notebook->GetHWND()))
    {
        wxBitmap candidate(nbRect.width, nbRect.height, 24);
        if (candidate.IsOk())
        {
            wxMemoryDC memDc(candidate);
            HDC        hdc = static_cast<HDC>(memDc.GetHDC());
            if (hdc && ::PrintWindow(nbHwnd, hdc, PW_RENDERFULLCONTENT))
            {
                memDc.SelectObject(wxNullBitmap);
                snapshot = std::move(candidate);
            }
        }
    }
#endif

    auto* curtain = new SeamlessSwitchCurtainPanel(slotParent, nbRect, std::move(snapshot), wxEmptyString);
    m_switchCurtainPanel = curtain;
    curtain->Show();
    curtain->Raise();
#ifdef __WXMSW__
    if (HWND ch = static_cast<HWND>(curtain->GetHWND()))
    {
        ::SetWindowPos(ch, HWND_TOP, nbRect.x, nbRect.y, nbRect.width, nbRect.height,
                       SWP_SHOWWINDOW | SWP_NOACTIVATE);
        ::RedrawWindow(ch, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    }
#else
    curtain->Refresh(false);
    curtain->Update();
#endif
}

void LIXTEEN_WORKBENCH_HOST::endSeamlessSwitchCurtain()
{
    if (m_seamlessCurtainDepth > 0)
    {
        --m_seamlessCurtainDepth;
    }
    if (m_projectSwitchDepth > 0)
    {
        --m_projectSwitchDepth;
    }
    if (m_seamlessCurtainDepth > 0)
    {
        return;
    }

    bool hadCurtain = false;
    if (wxWindow* curtain = m_switchCurtainPanel.get())
    {
        hadCurtain           = true;
        m_switchCurtainPanel = nullptr;
        curtain->Hide();
        curtain->Destroy();
    }
    syncFloatingBottomLoadPill(LixteenGetBottomLoadStatusSnapshot(), false);

    if (m_managerFrame && !m_managerFrame->IsBeingDeleted() && !m_appClosing)
    {
        if (ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome &&
            m_welcomePanel && !m_welcomePanel->IsShown())
        {
            (void)SwitchToDocumentKind(lixteen::workbench::DocumentKind::Welcome);
        }
        else
        {
            SyncActiveTabLayout(false);
            if (KIWAY_PLAYER* pl = ActivePlayer())
            {
                if (wxWindow* canvas = pl->GetToolCanvas())
                {
                    canvas->Refresh(false);
                }
            }
        }
#ifdef __WXMSW__
        // Only invalidate the central editor stage (NEVER RDW_ERASE on m_managerFrame, which
        // previously wiped LIXTEEN_LEFT_DOCK_HOST / PROJECT_TREE_PANE / SysTreeView32 and caused
        // visible sidebar background flicker on every project switch!).
        if (hadCurtain && m_notebook)
        {
            if (HWND nbHwnd = static_cast<HWND>(m_notebook->GetHWND()))
            {
                ::RedrawWindow(nbHwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
            }
        }
#else
        (void)hadCurtain;
#endif
    }
}

void LIXTEEN_WORKBENCH_HOST::ParkActiveProjectDocumentsForSwitch()
{
    if (!m_managerFrame)
    {
        return;
    }

    std::filesystem::path activeProj;
    if (const auto* ap = ActiveWorkspaceProject())
    {
        activeProj = ap->project_file;
    }
    else if (m_managerFrame->IsProjectActive())
    {
        activeProj = std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str());
    }

    const std::string projKey = NormalizeWorkspacePathKey(activeProj);
    const auto        mode =
        lixteen::workbench::ClampHotDocRetentionMode(m_uiPrefs.hot_doc_retention_mode);

    if (projKey.empty() || mode == lixteen::workbench::HotDocRetentionMode::LowMemory)
    {
        m_parkedHotDocs.clear();
        for (FRAME_T ft : {FRAME_PCB_EDITOR, FRAME_SCH})
        {
            if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false))
            {
                pl->LixteenEnterEmptyStandby();
            }
        }
        return;
    }

    for (FRAME_T ft : {FRAME_PCB_EDITOR, FRAME_SCH})
    {
        KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false);
        if (!pl || !pl->HasLoadedProjectDocument())
        {
            continue;
        }

        std::unique_ptr<LIXTEEN_PARKED_DOC_BUNDLE> bundle =
            pl->LixteenParkCurrentDocumentForSwitch();
        if (!bundle)
        {
            continue;
        }

        ParkedHotDocEntry entry;
        entry.cache_key       = projKey + (ft == FRAME_PCB_EDITOR ? "|pcb" : "|sch");
        entry.project_key     = projKey;
        entry.project_file    = activeProj;
        entry.frame_type      = ft;
        entry.last_access_seq = ++m_hotDocAccessCounter;
        for (const wxString& wfp : bundle->GetTrackedFilePaths())
        {
            if (!wfp.IsEmpty())
            {
                entry.file_stamps.push_back(
                    lixteen::workbench::CaptureHotDocFileStamp(
                        std::filesystem::path(wfp.wc_str())));
            }
        }
        entry.bundle                      = std::move(bundle);
        m_parkedHotDocs[entry.cache_key]  = std::move(entry);
    }

    EnforceHotDocMemoryPolicy();
}

bool LIXTEEN_WORKBENCH_HOST::TryRestoreHotProjectDocument(
    FRAME_T                      aFrameType,
    const std::filesystem::path& aProjectFile,
    const std::filesystem::path& aTargetViewFile,
    bool                         aActivate)
{
    if (!m_managerFrame || aProjectFile.empty() ||
        (aFrameType != FRAME_SCH && aFrameType != FRAME_PCB_EDITOR))
    {
        return false;
    }

    const std::string projKey  = NormalizeWorkspacePathKey(aProjectFile);
    const std::string cacheKey = projKey + (aFrameType == FRAME_PCB_EDITOR ? "|pcb" : "|sch");
    auto              it       = m_parkedHotDocs.find(cacheKey);
    if (it == m_parkedHotDocs.end() || !it->second.bundle)
    {
        return false;
    }

    const wxString              parkedPrimaryWx = it->second.bundle->GetPrimaryFilePath();
    const std::filesystem::path parkedPrimaryPath =
        parkedPrimaryWx.IsEmpty() ? std::filesystem::path()
                                  : std::filesystem::path(parkedPrimaryWx.wc_str());
    std::vector<std::filesystem::path> parkedTrackedPaths;
    for (const wxString& wfp : it->second.bundle->GetTrackedFilePaths())
    {
        if (!wfp.IsEmpty())
        {
            parkedTrackedPaths.emplace_back(wfp.wc_str());
        }
    }

    // Resolve canonical default root document when caller omitted explicit aTargetViewFile.
    std::filesystem::path effectiveTargetView = aTargetViewFile;
    std::filesystem::path expectedRootPath;
    if (effectiveTargetView.empty())
    {
        if (m_managerFrame->IsProjectActive() &&
            NormalizeWorkspacePathKey(
                std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str())) == projKey)
        {
            const wxString mgrDoc = (aFrameType == FRAME_PCB_EDITOR)
                                        ? m_managerFrame->PcbFileName()
                                        : m_managerFrame->SchFileName();
            if (!mgrDoc.IsEmpty())
            {
                effectiveTargetView = std::filesystem::path(mgrDoc.wc_str());
            }
        }
        if (effectiveTargetView.empty())
        {
            effectiveTargetView = aProjectFile;
            effectiveTargetView.replace_extension(
                aFrameType == FRAME_PCB_EDITOR ? ".kicad_pcb" : ".kicad_sch");
        }
        expectedRootPath = effectiveTargetView;
    }
    else if (aFrameType == FRAME_PCB_EDITOR)
    {
        expectedRootPath = effectiveTargetView;
    }

    // Layer 1 (R-03): Target root/sheet path exact match. Do NOT erase parked bundle on mismatch
    // so multi-top-sheet projects preserve parked Sheet A (+ Undo stack) when cold-opening Sheet B.
    if (!lixteen::workbench::DoesHotDocBundleMatchTargetPath(
            parkedPrimaryPath, parkedTrackedPaths, expectedRootPath, effectiveTargetView))
    {
        return false;
    }

    // Layer 2 (R-06): Foreign `.lck` lock conflict guard. Refuse hot restore non-destructively
    // so cold load handles lock resolution without losing the parked model or stealing a lock.
    if ((!parkedPrimaryPath.empty() && lixteen::workbench::HasForeignLockFile(parkedPrimaryPath)) ||
        (!effectiveTargetView.empty() && lixteen::workbench::HasForeignLockFile(effectiveTargetView)))
    {
        return false;
    }
    for (const std::filesystem::path& tp : parkedTrackedPaths)
    {
        if (lixteen::workbench::HasForeignLockFile(tp))
        {
            return false;
        }
    }

    // Layer 3 (R-04): Content hash + size + mtime freshness check.
    if (!lixteen::workbench::AreHotDocFileStampsFresh(it->second.file_stamps))
    {
        m_parkedHotDocs.erase(it);
        return false;
    }

    // Layer 4 (R-06): Non-destructive restore-before-erase — verify player readiness before
    // transferring bundle ownership, and only erase cache slot once restore validation completes.
    KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(aFrameType, true);
    if (!pl || pl->IsBeingDeleted())
    {
        return false;
    }

    const wxString targetViewWx =
        effectiveTargetView.empty() ? wxString() : PathToWx(effectiveTargetView);
    const bool restoredOk =
        pl->LixteenRestoreParkedDocument(std::move(it->second.bundle), targetViewWx);
    m_parkedHotDocs.erase(it);
    if (!restoredOk)
    {
        return false;
    }

    ++m_hotDocAccessCounter;
    if (aFrameType == FRAME_SCH)
    {
        std::string pCmd = std::string("LIXTEEN_SET_SCH_PAGE_PROTECT:") +
                           (m_uiPrefs.sch_page_protect ? "1" : "0");
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, pCmd,
                                            m_managerFrame);
    }

    if (aActivate)
    {
        ActivatePlayer(pl, aFrameType);
        pl->Raise();
        flushDeferredCrossProbeMail(aFrameType, pl);

        wxString readyName = !targetViewWx.IsEmpty()
                                 ? wxFileName(targetViewWx).GetFullName()
                                 : wxFileName(pl->GetActiveViewFileName()).GetFullName();
        if (!readyName.IsEmpty())
        {
            LixteenPublishBottomLoadStatus(LIXTEEN_BOTTOM_LOAD_PHASE::Ready, readyName);
        }
    }
    else
    {
        if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(aFrameType))
        {
            const int idx = findTabIndex(tab);
            if (idx != wxNOT_FOUND && m_notebook)
            {
                m_notebook->SetPageText(static_cast<size_t>(idx),
                                        computeTabLabel(pl, aFrameType));
            }
        }
    }

    EnforceHotDocMemoryPolicy();
    return true;
}

void LIXTEEN_WORKBENCH_HOST::EvictParkedHotDocumentsForProject(
    const std::filesystem::path& aProjectFile)
{
    const std::string projKey = NormalizeWorkspacePathKey(aProjectFile);
    if (projKey.empty())
    {
        return;
    }
    m_parkedHotDocs.erase(projKey + "|pcb");
    m_parkedHotDocs.erase(projKey + "|sch");
}

void LIXTEEN_WORKBENCH_HOST::ClearAllParkedHotDocuments()
{
    m_parkedHotDocs.clear();
}

void LIXTEEN_WORKBENCH_HOST::EnforceHotDocMemoryPolicy()
{
    if (m_parkedHotDocs.empty())
    {
        return;
    }

    std::string activeProjKey;
    if (const auto* ap = ActiveWorkspaceProject())
    {
        activeProjKey = NormalizeWorkspacePathKey(ap->project_file);
    }
    else if (m_managerFrame && m_managerFrame->IsProjectActive())
    {
        activeProjKey = NormalizeWorkspacePathKey(
            std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str()));
    }

    std::vector<lixteen::workbench::CachedHotDocSummary> summaries;
    summaries.reserve(m_parkedHotDocs.size());
    for (const auto& [key, entry] : m_parkedHotDocs)
    {
        if (!entry.bundle)
        {
            continue;
        }
        lixteen::workbench::CachedHotDocSummary s;
        s.cache_key         = key;
        s.project_key       = entry.project_key;
        s.is_pcb            = (entry.frame_type == FRAME_PCB_EDITOR);
        s.is_active_project = (!activeProjKey.empty() && entry.project_key == activeProjKey);
        s.is_modified       = entry.bundle->IsModified();
        s.last_access_seq   = entry.last_access_seq;
        s.estimated_bytes   = entry.bundle->GetEstimatedBytes();
        summaries.push_back(std::move(s));
    }

    const auto mode =
        lixteen::workbench::ClampHotDocRetentionMode(m_uiPrefs.hot_doc_retention_mode);
    const int  freeRamPct =
        lixteen::workbench::ClampHotDocFreeRamPercent(m_uiPrefs.hot_doc_free_ram_percent);
    const auto memSnap = lixteen::workbench::QuerySystemPhysicalMemory();
    const auto toEvict =
        lixteen::workbench::ComputeHotDocEvictionPlan(mode, memSnap, summaries, freeRamPct);

    for (const std::string& evictKey : toEvict)
    {
        m_parkedHotDocs.erase(evictKey);
    }
}

void LIXTEEN_WORKBENCH_HOST::RefreshParkedHotDocAfterDiskCommit(
    const std::filesystem::path& aProjectFile,
    FRAME_T                      aFrameType)
{
    const std::string projKey = NormalizeWorkspacePathKey(aProjectFile);
    if (projKey.empty())
    {
        return;
    }
    const std::string cacheKey = projKey + (aFrameType == FRAME_PCB_EDITOR ? "|pcb" : "|sch");
    auto              it       = m_parkedHotDocs.find(cacheKey);
    if (it == m_parkedHotDocs.end() || !it->second.bundle)
    {
        return;
    }
    it->second.bundle->ClearModifiedFlag();
    it->second.file_stamps.clear();
    for (const wxString& wfp : it->second.bundle->GetTrackedFilePaths())
    {
        if (!wfp.IsEmpty())
        {
            it->second.file_stamps.push_back(
                lixteen::workbench::CaptureHotDocFileStamp(
                    std::filesystem::path(wfp.wc_str())));
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::syncSplitCounterpartAfterProjectSwitch()
{
    if (!m_managerFrame || m_splitMode == lixteen::wb::WorkbenchSplitMode::Single)
    {
        return;
    }

    const bool wantPcbSide =
        (m_splitMode == lixteen::wb::WorkbenchSplitMode::SchPcbHorizontal ||
         m_splitMode == lixteen::wb::WorkbenchSplitMode::SchPcbVertical ||
         m_splitMode == lixteen::wb::WorkbenchSplitMode::TripleSchSchPcb);
    const bool wantCompareSide =
        (m_splitMode == lixteen::wb::WorkbenchSplitMode::DualSchematic ||
         m_splitMode == lixteen::wb::WorkbenchSplitMode::TripleSchSchPcb);

    if (!LoadedPlayer(FRAME_SCH))
    {
        if (!openOrEnsurePlayer(FRAME_SCH, true))
        {
            SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
            return;
        }
    }

    if (wantPcbSide)
    {
        if (!LoadedPlayer(FRAME_PCB_EDITOR))
        {
            if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
            {
                SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
                return;
            }
        }
        if (KIWAY_PLAYER* pcbPl = LoadedPlayer(FRAME_PCB_EDITOR))
        {
            if (m_workspaceStage)
            {
                m_workspaceStage->AttachLivePcbPlayer(pcbPl);
            }
            RecordOpenPcb();
        }
    }

    if (wantCompareSide)
    {
        syncComparePaneSheetsAndHighlight();
    }
}

bool LIXTEEN_WORKBENCH_HOST::SwitchToWorkspaceProject(const std::filesystem::path& aProjectFile,
                                                      bool aRestoreLastDoc)
{
    if (!m_managerFrame || aProjectFile.empty())
    {
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::exists(aProjectFile, ec))
    {
        const int missingIdx = findWorkspaceProjectIndex(aProjectFile);
        if (missingIdx >= 0)
        {
            m_workspaceProjects.erase(m_workspaceProjects.begin() + missingIdx);
            if (m_activeWorkspaceIdx == missingIdx)
            {
                m_activeWorkspaceIdx = -1;
            }
            else if (m_activeWorkspaceIdx > missingIdx)
            {
                --m_activeWorkspaceIdx;
            }
            recomputeWorkspaceProjectNames();
        }
        return false;
    }

    const std::string targetKey = NormalizeWorkspacePathKey(aProjectFile);
    const auto*       curActive = ActiveWorkspaceProject();
    if (curActive && m_managerFrame->IsProjectActive() &&
        NormalizeWorkspacePathKey(curActive->project_file) == targetKey)
    {
        if (aRestoreLastDoc && ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome)
        {
            // Scheme L1: only restore previously opened documents; never auto-open unopened sheets/PCB.
            if (curActive->last_doc_kind == lixteen::workbench::DocumentKind::Pcb &&
                curActive->pcb_open && !curActive->pcb_files.empty())
            {
                return OpenWorkspacePcb(curActive->project_file, curActive->pcb_files.front());
            }
            if (!curActive->open_schematic_files.empty())
            {
                const std::filesystem::path targetSch =
                    (!curActive->last_active_sch_file.empty() &&
                     std::filesystem::exists(curActive->last_active_sch_file, ec))
                        ? curActive->last_active_sch_file
                        : curActive->open_schematic_files.front();
                if (std::filesystem::exists(targetSch, ec))
                {
                    return OpenWorkspaceSchematicSheet(curActive->project_file, targetSch);
                }
            }
            if (curActive->pcb_open && !curActive->pcb_files.empty())
            {
                return OpenWorkspacePcb(curActive->project_file, curActive->pcb_files.front());
            }
        }
        return true;
    }

    const auto prevDocKind = ActiveDocumentKind();
    SnapshotActiveWorkspaceProject();

    const bool hotFast = hasFreshHotCachedDocForSwitch(aProjectFile);
    struct ScopedSeamlessGuard
    {
        LIXTEEN_WORKBENCH_HOST* host = nullptr;
        ScopedSeamlessGuard(LIXTEEN_WORKBENCH_HOST* aHost, const std::string& aLabel) : host(aHost)
        {
            if (host) host->beginSeamlessSwitchCurtain(aLabel);
        }
        ~ScopedSeamlessGuard()
        {
            if (host) host->endSeamlessSwitchCurtain();
        }
    } seamlessGuard(this, hotFast ? std::string("__HOT_FAST_SWITCH__")
                                  : PathToUtf8(aProjectFile.stem()));

    if (!m_managerFrame->LoadProject(wxFileName(PathToWx(aProjectFile))))
    {
        return false;
    }
    m_managerFrame->SuppressOpenSavedWindows();

    const int newIdx = findWorkspaceProjectIndex(aProjectFile);
    if (aRestoreLastDoc && newIdx >= 0)
    {
        const LixteenWorkspaceProjectEntry copy =
            m_workspaceProjects[static_cast<size_t>(newIdx)];
        const bool preferSchForSplit =
            (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single) &&
            (!copy.open_schematic_files.empty() || !copy.schematic_files.empty());
        bool restoredDoc = false;
        if (!preferSchForSplit &&
            copy.last_doc_kind == lixteen::workbench::DocumentKind::Pcb &&
            copy.pcb_open && !copy.pcb_files.empty())
        {
            restoredDoc = OpenWorkspacePcb(copy.project_file, copy.pcb_files.front());
        }
        else if (!copy.open_schematic_files.empty())
        {
            const std::filesystem::path targetSch =
                (!copy.last_active_sch_file.empty() &&
                 std::filesystem::exists(copy.last_active_sch_file, ec))
                    ? copy.last_active_sch_file
                    : copy.open_schematic_files.front();
            if (std::filesystem::exists(targetSch, ec))
            {
                restoredDoc = OpenWorkspaceSchematicSheet(copy.project_file, targetSch);
            }
        }
        else if (copy.pcb_open && !copy.pcb_files.empty())
        {
            restoredDoc = OpenWorkspacePcb(copy.project_file, copy.pcb_files.front());
        }

        // Altium-style seamless continuity: when switching projects directly from an active
        // Schematic/PCB editor and the target project has no remembered tab yet, open its
        // matching PCB or root Schematic seamlessly instead of bouncing back to Welcome!
        if (!restoredDoc && prevDocKind != lixteen::workbench::DocumentKind::Welcome)
        {
            if (prevDocKind == lixteen::workbench::DocumentKind::Pcb &&
                !copy.pcb_files.empty() && std::filesystem::exists(copy.pcb_files.front(), ec))
            {
                restoredDoc = OpenWorkspacePcb(copy.project_file, copy.pcb_files.front());
            }
            else if (!copy.schematic_files.empty() &&
                     std::filesystem::exists(copy.schematic_files.front(), ec))
            {
                restoredDoc = OpenWorkspaceSchematicSheet(copy.project_file, copy.schematic_files.front());
            }
            else if (!copy.pcb_files.empty() &&
                     std::filesystem::exists(copy.pcb_files.front(), ec))
            {
                restoredDoc = OpenWorkspacePcb(copy.project_file, copy.pcb_files.front());
            }
        }

        if (!restoredDoc)
        {
            (void)SwitchToDocumentKind(lixteen::workbench::DocumentKind::Welcome);
        }
    }

    if (aRestoreLastDoc)
    {
        syncSplitCounterpartAfterProjectSwitch();
        SyncWorkbenchTitle();
        SyncToolbarChromeState();
        refreshLinkBarChrome();
        RefreshWelcomePanel();
    }
    if (m_managerFrame && m_globalNetPane && IsGlobalNetPaneShown())
    {
        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
        m_managerFrame->CallAfter([this, aliveWeak]()
        {
            const auto alive = aliveWeak.lock();
            if (alive && alive->load() && m_globalNetPane && IsGlobalNetPaneShown())
            {
                m_globalNetPane->ReloadOccurrences();
            }
        });
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::OpenWorkspaceSchematicSheet(const std::filesystem::path& aProjectFile,
                                                         const std::filesystem::path& aSheetPath)
{
    if (!m_managerFrame || aProjectFile.empty() || aSheetPath.empty())
    {
        return false;
    }

    const std::string targetKey = NormalizeWorkspacePathKey(aProjectFile);
    const auto*       curActive = ActiveWorkspaceProject();
    const bool        crossProj = !curActive || !m_managerFrame->IsProjectActive() ||
                                  NormalizeWorkspacePathKey(curActive->project_file) != targetKey;

    const bool hotSchFast = hasFreshHotCachedDocForSwitch(aProjectFile, FRAME_SCH);
    struct ScopedSeamlessGuard
    {
        LIXTEEN_WORKBENCH_HOST* host = nullptr;
        ScopedSeamlessGuard(LIXTEEN_WORKBENCH_HOST* aHost, bool aActive, const std::string& aLabel)
            : host(aActive ? aHost : nullptr)
        {
            if (host) host->beginSeamlessSwitchCurtain(aLabel);
        }
        ~ScopedSeamlessGuard()
        {
            if (host) host->endSeamlessSwitchCurtain();
        }
    } seamlessGuard(this, crossProj,
                    hotSchFast ? std::string("__HOT_FAST_SWITCH__")
                               : PathToUtf8(aSheetPath.filename()));

    if (crossProj)
    {
        if (!SwitchToWorkspaceProject(aProjectFile, false))
        {
            return false;
        }
    }

    // Fast path: instant in-memory hot restore directly onto the requested schematic sheet!
    if (TryRestoreHotProjectDocument(FRAME_SCH, aProjectFile, aSheetPath, true))
    {
        if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
        {
            treePane->HighlightActiveFile(PathToWx(aSheetPath));
        }
        RecordOpenSchematicSheet(aSheetPath);
        syncSplitCounterpartAfterProjectSwitch();
        SyncWorkbenchTitle();
        SyncAllPlayerTitles();
        SyncToolbarChromeState();
        refreshLinkBarChrome();
        RefreshEditorBottomStrips(false);
        return true;
    }

    bool ok = NavigateToSchematicSheet(aSheetPath);
    if (!ok)
    {
        std::error_code ec;
        if (std::filesystem::exists(aSheetPath, ec))
        {
            FlushUiBeforeBlockingLoad();
            if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, true))
            {
                std::vector<wxString> files{PathToWx(aSheetPath)};
                if (schPl->OpenProjectFiles(files))
                {
                    std::string pCmd = std::string("LIXTEEN_SET_SCH_PAGE_PROTECT:") +
                                       (m_uiPrefs.sch_page_protect ? "1" : "0");
                    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, pCmd,
                                                        m_managerFrame);
                    EnforceHotDocMemoryPolicy();
                    ActivatePlayer(schPl, FRAME_SCH);
                    ok = NavigateToSchematicSheet(aSheetPath);
                }
            }
        }
    }
    if (ok)
    {
        syncSplitCounterpartAfterProjectSwitch();
        SyncWorkbenchTitle();
        SyncToolbarChromeState();
        refreshLinkBarChrome();
    }
    return ok;
}

bool LIXTEEN_WORKBENCH_HOST::OpenWorkspacePcb(const std::filesystem::path& aProjectFile,
                                              const std::filesystem::path& aPcbPath)
{
    if (!m_managerFrame || aProjectFile.empty())
    {
        return false;
    }

    const std::string targetKey = NormalizeWorkspacePathKey(aProjectFile);
    const auto*       curActive = ActiveWorkspaceProject();
    const bool        crossProj = !curActive || !m_managerFrame->IsProjectActive() ||
                                  NormalizeWorkspacePathKey(curActive->project_file) != targetKey;
    const std::string targetLbl =
        PathToUtf8((aPcbPath.empty() ? aProjectFile : aPcbPath).filename());

    const bool hotPcbFast = hasFreshHotCachedDocForSwitch(aProjectFile, FRAME_PCB_EDITOR);
    struct ScopedSeamlessGuard
    {
        LIXTEEN_WORKBENCH_HOST* host = nullptr;
        ScopedSeamlessGuard(LIXTEEN_WORKBENCH_HOST* aHost, bool aActive, const std::string& aLabel)
            : host(aActive ? aHost : nullptr)
        {
            if (host) host->beginSeamlessSwitchCurtain(aLabel);
        }
        ~ScopedSeamlessGuard()
        {
            if (host) host->endSeamlessSwitchCurtain();
        }
    } seamlessGuard(this, crossProj,
                    hotPcbFast ? std::string("__HOT_FAST_SWITCH__") : targetLbl);

    if (crossProj)
    {
        if (!SwitchToWorkspaceProject(aProjectFile, false))
        {
            return false;
        }
    }

    if (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single)
    {
        SetSplitMode(lixteen::wb::WorkbenchSplitMode::Single);
    }

    std::error_code       ec;
    std::filesystem::path effectivePcb = aPcbPath;
    if (effectivePcb.empty() || !std::filesystem::exists(effectivePcb, ec))
    {
        if (const auto* ap = ActiveWorkspaceProject(); ap && !ap->pcb_files.empty())
        {
            effectivePcb = ap->pcb_files.front();
        }
        else if (wxFileExists(m_managerFrame->PcbFileName()))
        {
            effectivePcb = std::filesystem::path(m_managerFrame->PcbFileName().wc_str());
        }
        else if (wxFileExists(m_managerFrame->PcbLegacyFileName()))
        {
            effectivePcb = std::filesystem::path(m_managerFrame->PcbLegacyFileName().wc_str());
        }
    }

    bool ok = false;
    if (KIWAY_PLAYER* loadedPcb = LoadedPlayer(FRAME_PCB_EDITOR))
    {
        const std::string curPcbKey = NormalizeWorkspacePathKey(
            std::filesystem::path(loadedPcb->GetActiveViewFileName().wc_str()));
        if (effectivePcb.empty() || curPcbKey == NormalizeWorkspacePathKey(effectivePcb))
        {
            ActivatePlayer(loadedPcb, FRAME_PCB_EDITOR);
            loadedPcb->Raise();
            ok = true;
        }
    }

    if (!ok && TryRestoreHotProjectDocument(FRAME_PCB_EDITOR, aProjectFile, effectivePcb, true))
    {
        ok = true;
    }

    if (!ok && !effectivePcb.empty() && std::filesystem::exists(effectivePcb, ec))
    {
        FlushUiBeforeBlockingLoad();
        if (KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, true))
        {
            std::vector<wxString> files{PathToWx(effectivePcb)};
            if (pcbPl->OpenProjectFiles(files))
            {
                EnforceHotDocMemoryPolicy();
                ActivatePlayer(pcbPl, FRAME_PCB_EDITOR);
                pcbPl->Raise();
                ok = true;
            }
        }
    }
    else if (!ok)
    {
        ok = SwitchToOrOpenPlayer(FRAME_PCB_EDITOR);
    }

    if (ok)
    {
        RecordOpenPcb();
        if (KIWAY_PLAYER* pcbPl = LoadedPlayer(FRAME_PCB_EDITOR))
        {
            if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
            {
                treePane->HighlightActiveFile(pcbPl->GetActiveViewFileName());
            }
        }
        SyncWorkbenchTitle();
        SyncAllPlayerTitles();
        SyncToolbarChromeState();
        refreshLinkBarChrome();
    }
    return ok;
}

bool LIXTEEN_WORKBENCH_HOST::CycleWorkspaceProject(int aDelta)
{
    if (m_workspaceProjects.size() < 2)
    {
        return false;
    }
    const int n       = static_cast<int>(m_workspaceProjects.size());
    const int curIdx  = (m_activeWorkspaceIdx >= 0 && m_activeWorkspaceIdx < n) ? m_activeWorkspaceIdx : 0;
    const int nextIdx = ((curIdx + aDelta) % n + n) % n;
    return SwitchToWorkspaceProject(m_workspaceProjects[static_cast<size_t>(nextIdx)].project_file,
                                    true);
}

bool LIXTEEN_WORKBENCH_HOST::CloseWorkspaceProject(const std::filesystem::path& aProjectFile,
                                                   bool aSave)
{
    (void)aSave;
    if (!m_managerFrame)
    {
        return false;
    }
    const int idx = findWorkspaceProjectIndex(aProjectFile);
    if (idx < 0)
    {
        return false;
    }

    const bool closingActive = (idx == m_activeWorkspaceIdx);
    if (!closingActive)
    {
        EvictParkedHotDocumentsForProject(m_workspaceProjects[static_cast<size_t>(idx)].project_file);
        m_workspaceProjects.erase(m_workspaceProjects.begin() + idx);
        if (m_activeWorkspaceIdx > idx)
        {
            --m_activeWorkspaceIdx;
        }
        recomputeWorkspaceProjectNames();
        m_managerFrame->ReCreateTreePrj();
        SyncWorkbenchTitle();
        SyncToolbarChromeState();
        refreshLinkBarChrome();
        RefreshWelcomePanel();
        return true;
    }

    m_suppressAutoActivateOnClose = true;
    const bool closed             = m_managerFrame->CloseProject(false);
    m_suppressAutoActivateOnClose = false;
    if (!closed)
    {
        return false;
    }

    if (!m_workspaceProjects.empty())
    {
        const int nextIdx = std::clamp(idx, 0, static_cast<int>(m_workspaceProjects.size()) - 1);
        return SwitchToWorkspaceProject(m_workspaceProjects[static_cast<size_t>(nextIdx)].project_file,
                                        true);
    }

    SyncWorkbenchTitle();
    SyncToolbarChromeState();
    refreshLinkBarChrome();
    RefreshWelcomePanel();
    if (m_managerFrame && m_globalNetPane && IsGlobalNetPaneShown())
    {
        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
        m_managerFrame->CallAfter([this, aliveWeak]()
        {
            const auto alive = aliveWeak.lock();
            if (alive && alive->load() && m_globalNetPane && IsGlobalNetPaneShown())
            {
                m_globalNetPane->ReloadOccurrences();
            }
        });
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::CloseAllWorkspaceProjects(bool aSave)
{
    (void)aSave;
    if (!m_managerFrame)
    {
        return false;
    }
    if (m_managerFrame->IsProjectActive())
    {
        m_suppressAutoActivateOnClose = true;
        const bool closed             = m_managerFrame->CloseProject(false);
        m_suppressAutoActivateOnClose = false;
        if (!closed)
        {
            return false;
        }
    }
    ClearAllParkedHotDocuments();
    m_workspaceProjects.clear();
    m_activeWorkspaceIdx = -1;
    resetPerProjectSessionState();
    if (m_managerFrame->GetProjectTreePane())
    {
        m_managerFrame->GetProjectTreePane()->EmptyTreePrj();
    }
    SyncWorkbenchTitle();
    SyncToolbarChromeState();
    refreshLinkBarChrome();
    RefreshWelcomePanel();
    if (m_managerFrame && m_globalNetPane && IsGlobalNetPaneShown())
    {
        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
        m_managerFrame->CallAfter([this, aliveWeak]()
        {
            const auto alive = aliveWeak.lock();
            if (alive && alive->load() && m_globalNetPane && IsGlobalNetPaneShown())
            {
                m_globalNetPane->ReloadOccurrences();
            }
        });
    }
    return true;
}

void LIXTEEN_WORKBENCH_HOST::ShowWorkspaceProjectsMenu(wxWindow* aAnchor, const wxPoint& aPos)
{
    wxWindow* anchor = aAnchor ? aAnchor : static_cast<wxWindow*>(m_managerFrame);
    if (!anchor)
    {
        return;
    }

    SnapshotActiveWorkspaceProject();
    std::vector<lixteen::wb::LixteenMenuEntry> items;
    using lixteen::wb::LixteenMenuEntry;
    using lixteen::wb::MacIconId;
    using lixteen::wb::MacSemanticTint;

    LixteenMenuEntry hdr;
    hdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
    hdr.label = wxString::FromUTF8("工作区已打开工程");
    hdr.tint  = MacSemanticTint::Blue;
    items.push_back(std::move(hdr));

    if (m_workspaceProjects.empty())
    {
        LixteenMenuEntry emptyIt;
        emptyIt.label   = wxString::FromUTF8("当前工作区暂无打开工程");
        emptyIt.enabled = false;
        items.push_back(std::move(emptyIt));
    }
    else
    {
        for (size_t i = 0; i < m_workspaceProjects.size() && i < 32; ++i)
        {
            const auto& entry    = m_workspaceProjects[i];
            const bool  isActive = (static_cast<int>(i) == m_activeWorkspaceIdx);
            const size_t dirtyCnt = CountWorkspaceProjectDirtyDocs(entry.project_file);
            std::string label =
                "[" + std::to_string(i + 1) + "/" + std::to_string(m_workspaceProjects.size()) + "] " +
                entry.display_name + "  (" + std::to_string(entry.schematic_files.size()) + " 页原理图";
            if (!entry.pcb_files.empty())
            {
                label += " · PCB";
            }
            label += ")";
            if (dirtyCnt > 0)
            {
                label += "  ● " + std::to_string(dirtyCnt) + " 未保存";
            }

            LixteenMenuEntry mi;
            mi.label     = wxString::FromUTF8(label);
            mi.icon      = MacIconId::OpenFolder;
            mi.tint      = isActive ? MacSemanticTint::Blue : MacSemanticTint::None;
            mi.checkable = true;
            mi.radio     = true;
            mi.checked   = isActive;
            const std::filesystem::path targetProj = entry.project_file;
            mi.action                              = [this, targetProj]() { SwitchToWorkspaceProject(targetProj, true); };
            items.push_back(std::move(mi));
        }
    }

    items.push_back({LixteenMenuEntry::Kind::Separator});
    {
        LixteenMenuEntry nxt;
        nxt.label        = wxString::FromUTF8("切换到下一个工程");
        nxt.shortcutHint = wxString::FromUTF8("Ctrl+Alt+P");
        nxt.icon         = MacIconId::SyncEco;
        nxt.enabled      = (m_workspaceProjects.size() >= 2);
        nxt.action       = [this]() { CycleWorkspaceProject(+1); };
        items.push_back(std::move(nxt));
    }
    {
        LixteenMenuEntry op;
        op.label        = wxString::FromUTF8("打开并添加另一个工程...");
        op.shortcutHint = wxString::FromUTF8("Ctrl+O");
        op.icon         = MacIconId::OpenFolder;
        op.tint         = MacSemanticTint::Blue;
        op.action       = [this]() { RunActiveEditorAction("kicad.Control.openProject"); };
        items.push_back(std::move(op));
    }

    if (const auto* active = ActiveWorkspaceProject())
    {
        items.push_back({LixteenMenuEntry::Kind::Separator});
        const std::filesystem::path activeProj = active->project_file;
        LixteenMenuEntry cl;
        cl.label  = wxString::FromUTF8("关闭当前工程：" + active->display_name);
        cl.tint   = MacSemanticTint::Red;
        cl.action = [this, activeProj]() { CloseWorkspaceProject(activeProj, true); };
        items.push_back(std::move(cl));
    }
    if (m_workspaceProjects.size() >= 2)
    {
        LixteenMenuEntry clAll;
        clAll.label  = wxString::FromUTF8("关闭工作区全部工程");
        clAll.tint   = MacSemanticTint::Red;
        clAll.action = [this]() { CloseAllWorkspaceProjects(true); };
        items.push_back(std::move(clAll));
    }

    lixteen::wb::ShowLixteenPopupMenu(anchor, items, aPos);
}

std::vector<lixteen::wb::LixteenMenuEntry> LIXTEEN_WORKBENCH_HOST::buildProjectGroupedDocumentEntries()
{
    SnapshotActiveWorkspaceProject();
    std::vector<lixteen::wb::LixteenMenuEntry> items;
    using lixteen::wb::LixteenMenuEntry;
    using lixteen::wb::MacIconId;
    using lixteen::wb::MacSemanticTint;

    const auto  curKind = ActiveDocumentKind();
    std::string activeDocKey;
    if (KIWAY_PLAYER* pl = ActivePlayer())
    {
        activeDocKey = NormalizeWorkspacePathKey(
            std::filesystem::path(pl->GetActiveViewFileName().wc_str()));
    }

    auto makeRebuildCb = [this]() -> std::function<std::vector<LixteenMenuEntry>()>
    {
        return [this]() -> std::vector<LixteenMenuEntry>
        {
            return buildProjectGroupedDocumentEntries();
        };
    };

    auto appendSeparatedProjectEntries =
        [&](std::vector<LixteenMenuEntry>& aOut, const LixteenWorkspaceProjectEntry& entry, bool isActiveProj)
    {
        const std::filesystem::path pf         = entry.project_file;
        const size_t                totalSch   = entry.schematic_files.size();
        const bool                  pcbOpen    = IsWorkspacePcbOpen(pf);
        const bool                  darkTheme  = (LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::DARK);
        const wxColour              openDotCol = darkTheme ? wxColour(52, 211, 153) : wxColour(22, 163, 74);

        // 1. Separated Schematic Sheets Section (Teal)
        if (!entry.schematic_files.empty())
        {
            LixteenMenuEntry schHdr;
            schHdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
            schHdr.label = wxString::FromUTF8("原理图图纸 (" + std::to_string(totalSch) + " 页)");
            schHdr.tint  = MacSemanticTint::Teal;
            aOut.push_back(std::move(schHdr));

            auto makeSheetEntry = [&](size_t aIdx, const std::filesystem::path& aSh, bool aAllowInlineClose)
            {
                const std::string stem     = PathToUtf8(aSh.stem().empty() ? aSh.filename() : aSh.stem());
                const bool        isStaged = LixteenHasSessionStageRedirect(PathToWx(aSh));
                const bool        isOpen   = IsWorkspaceSheetOpen(pf, aSh);
                const bool        isCur    = (isActiveProj &&
                                              curKind == lixteen::workbench::DocumentKind::Schematic &&
                                              !activeDocKey.empty() &&
                                              NormalizeWorkspacePathKey(aSh) == activeDocKey);
                const std::string itemLbl  = std::to_string(aIdx + 1) + ". " + stem + (isStaged ? " *" : "");

                LixteenMenuEntry mi;
                mi.label     = wxString::FromUTF8(itemLbl);
                mi.icon      = MacIconId::Schematic;
                mi.tint      = MacSemanticTint::Teal;
                mi.checkable = true;
                mi.radio     = true;
                mi.checked   = isCur;
                if (isOpen)
                {
                    mi.statusDotColor = openDotCol;
                }
                mi.action = [this, pf, aSh]() { OpenWorkspaceSchematicSheet(pf, aSh); };
                if (aAllowInlineClose && isOpen)
                {
                    mi.trailingCloseTooltip = wxString::FromUTF8("关闭此原理图页");
                    mi.trailingCloseAction  = [this, pf, aSh]()
                    {
                        (void)CloseWorkspaceSchematicSheet(pf, aSh);
                    };
                    mi.rebuildMenuAfterTrailingClose = makeRebuildCb();
                }
                return mi;
            };

            if (totalSch <= 16)
            {
                for (size_t i = 0; i < totalSch; ++i)
                {
                    aOut.push_back(makeSheetEntry(i, entry.schematic_files[i], true));
                }
            }
            else
            {
                // Large multi-sheet project (e.g. 109 sheets): show currently opened sheets inline
                // with direct close ('×') buttons, plus a compact submenu for all sheets.
                for (size_t i = 0; i < totalSch; ++i)
                {
                    if (IsWorkspaceSheetOpen(pf, entry.schematic_files[i]))
                    {
                        aOut.push_back(makeSheetEntry(i, entry.schematic_files[i], true));
                    }
                }
                LixteenMenuEntry allSub;
                allSub.kind         = LixteenMenuEntry::Kind::Submenu;
                allSub.label        = wxString::FromUTF8("全部原理图页 (" + std::to_string(totalSch) + " 页)");
                allSub.icon         = MacIconId::DocumentSheet;
                allSub.tint         = MacSemanticTint::Teal;
                allSub.shortcutHint = wxString::FromUTF8("按需打开");
                for (size_t i = 0; i < totalSch && i < 128; ++i)
                {
                    allSub.children.push_back(makeSheetEntry(i, entry.schematic_files[i], false));
                }
                aOut.push_back(std::move(allSub));
            }
        }

        // 2. Separated PCB Boards Section (Green)
        if (!entry.pcb_files.empty())
        {
            LixteenMenuEntry pcbHdr;
            pcbHdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
            pcbHdr.label = wxString::FromUTF8("PCB 电路板 (" + std::to_string(entry.pcb_files.size()) + ")");
            pcbHdr.tint  = MacSemanticTint::Green;
            aOut.push_back(std::move(pcbHdr));

            for (const auto& pcbPath : entry.pcb_files)
            {
                const std::string stem     = PathToUtf8(pcbPath.stem().empty() ? pcbPath.filename() : pcbPath.stem());
                const bool        isStaged = LixteenHasSessionStageRedirect(PathToWx(pcbPath));
                const bool        isCur    = (isActiveProj && curKind == lixteen::workbench::DocumentKind::Pcb);

                LixteenMenuEntry mi;
                mi.label     = wxString::FromUTF8(stem + (isStaged ? " *" : ""));
                mi.icon      = MacIconId::PcbBoard;
                mi.tint      = MacSemanticTint::Green;
                mi.checkable = true;
                mi.radio     = true;
                mi.checked   = isCur;
                if (pcbOpen)
                {
                    mi.statusDotColor = openDotCol;
                }
                mi.action = [this, pf, pcbPath]() { OpenWorkspacePcb(pf, pcbPath); };
                if (pcbOpen)
                {
                    mi.trailingCloseTooltip = wxString::FromUTF8("关闭 PCB 视图");
                    mi.trailingCloseAction  = [this, pf]()
                    {
                        (void)CloseWorkspacePcb(pf);
                    };
                    mi.rebuildMenuAfterTrailingClose = makeRebuildCb();
                }
                aOut.push_back(std::move(mi));
            }
        }

        if (entry.schematic_files.empty() && entry.pcb_files.empty())
        {
            LixteenMenuEntry sw;
            sw.label  = wxString::FromUTF8("切换到该项目 [" + entry.display_name + "]");
            sw.icon   = MacIconId::OpenFolder;
            sw.action = [this, pf]() { SwitchToWorkspaceProject(pf, true); };
            aOut.push_back(std::move(sw));
        }
    };

    // Scheme D2 + Bidirectional Collapse Sync:
    // Every project header mirrors left Project Tree expand/collapse state, and clicking the
    // header toggles BOTH the dropdown group AND the left Project Tree in real time.
    auto appendProjectBlock = [&](const LixteenWorkspaceProjectEntry& entry, bool isActiveProj)
    {
        const std::filesystem::path pf       = entry.project_file;
        const bool                  expanded = IsWorkspaceProjectTreeExpanded(pf);
        const size_t                dirtyCnt = CountWorkspaceProjectDirtyDocs(pf);
        size_t                      openCnt  = IsWorkspacePcbOpen(pf) ? 1 : 0;
        for (const auto& sh : entry.schematic_files)
        {
            if (IsWorkspaceSheetOpen(pf, sh))
            {
                ++openCnt;
            }
        }

        LixteenMenuEntry projHdr;
        projHdr.kind          = LixteenMenuEntry::Kind::Action;
        projHdr.isGroupHeader = true;
        projHdr.tint          = isActiveProj ? MacSemanticTint::Blue : MacSemanticTint::None;
        std::string hdrLbl    = expanded ? "▾ " : "▸ ";
        if (isActiveProj)
        {
            hdrLbl += "★ ";
        }
        hdrLbl += entry.display_name;
        projHdr.label = wxString::FromUTF8(hdrLbl);

        std::string summary;
        if (!expanded)
        {
            summary = "已折叠 · ";
        }
        summary += std::to_string(entry.schematic_files.size()) + " 图 / " +
                   std::to_string(entry.pcb_files.size()) + " 板";
        if (dirtyCnt > 0)
        {
            summary += " · ● " + std::to_string(dirtyCnt);
        }
        projHdr.shortcutHint = wxString::FromUTF8(summary);
        if (openCnt > 0)
        {
            const bool darkTheme   = (LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::DARK);
            projHdr.statusDotColor = darkTheme ? wxColour(52, 211, 153) : wxColour(22, 163, 74);
        }
        projHdr.action       = [this, pf, nextExpanded = !expanded]()
        {
            (void)SetWorkspaceProjectTreeExpanded(pf, nextExpanded);
        };
        projHdr.rebuildMenuAfterAction = makeRebuildCb();
        items.push_back(std::move(projHdr));

        if (expanded)
        {
            appendSeparatedProjectEntries(items, entry, isActiveProj);
        }
    };

    if (m_activeWorkspaceIdx >= 0 &&
        static_cast<size_t>(m_activeWorkspaceIdx) < m_workspaceProjects.size())
    {
        appendProjectBlock(m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)], true);
    }

    for (size_t i = 0; i < m_workspaceProjects.size(); ++i)
    {
        if (static_cast<int>(i) == m_activeWorkspaceIdx)
        {
            continue;
        }
        items.push_back({LixteenMenuEntry::Kind::Separator});
        appendProjectBlock(m_workspaceProjects[i], false);
    }

    return items;
}

void LIXTEEN_WORKBENCH_HOST::ShowProjectGroupedDocumentMenu(wxWindow* aAnchor, const wxPoint& aPos)
{
    wxWindow* anchor = aAnchor ? aAnchor : static_cast<wxWindow*>(m_managerFrame);
    if (!anchor)
    {
        return;
    }

    SnapshotActiveWorkspaceProject();
    if (m_workspaceProjects.empty())
    {
        using lixteen::wb::LixteenMenuEntry;
        using lixteen::wb::MacIconId;
        using lixteen::wb::MacSemanticTint;

        std::vector<LixteenMenuEntry> fallbackEntries;
        const auto                    sheets  = ListActiveProjectSchematics();
        const auto                    curKind = ActiveDocumentKind();
        wxString                      activeSheet;
        if (KIWAY_PLAYER* pl = ActivePlayer())
        {
            activeSheet = pl->GetActiveViewFileName();
        }
        const wxFileName activeFn(activeSheet);

        if (!sheets.empty())
        {
            LixteenMenuEntry schHdr;
            schHdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
            schHdr.label = wxString::FromUTF8("原理图图纸 (" + std::to_string(sheets.size()) + " 页)");
            schHdr.tint  = MacSemanticTint::Teal;
            fallbackEntries.push_back(std::move(schHdr));

            for (size_t i = 0; i < sheets.size() && i < 64; ++i)
            {
                const wxFileName  fn(PathToWx(sheets[i]));
                const std::string stem = PathToUtf8(
                    sheets[i].stem().empty() ? sheets[i].filename() : sheets[i].stem());
                LixteenMenuEntry mi;
                mi.label     = wxString::FromUTF8(std::to_string(i + 1) + ". " + stem);
                mi.icon      = MacIconId::Schematic;
                mi.tint      = MacSemanticTint::Teal;
                mi.checkable = true;
                mi.radio     = true;
                mi.checked   = (curKind == lixteen::workbench::DocumentKind::Schematic &&
                                !activeSheet.IsEmpty() && activeFn.SameAs(fn));
                const auto sp = sheets[i];
                mi.action     = [this, sp]() { NavigateToSchematicSheet(sp); };
                fallbackEntries.push_back(std::move(mi));
            }
        }
        if (m_managerFrame && m_managerFrame->IsProjectActive())
        {
            LixteenMenuEntry pcbHdr;
            pcbHdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
            pcbHdr.label = wxString::FromUTF8("PCB 电路板");
            pcbHdr.tint  = MacSemanticTint::Green;
            fallbackEntries.push_back(std::move(pcbHdr));

            std::string pcbLabel = ActiveProjectDisplayName();
            if (pcbLabel.empty())
            {
                pcbLabel = "PCB 电路板";
            }
            LixteenMenuEntry mi;
            mi.label     = wxString::FromUTF8(pcbLabel);
            mi.icon      = MacIconId::PcbBoard;
            mi.tint      = MacSemanticTint::Green;
            mi.checkable = true;
            mi.radio     = true;
            mi.checked   = (curKind == lixteen::workbench::DocumentKind::Pcb);
            mi.action    = [this]() { SwitchToOrOpenPlayer(FRAME_PCB_EDITOR); };
            fallbackEntries.push_back(std::move(mi));
        }
        if (!fallbackEntries.empty())
        {
            lixteen::wb::ShowLixteenPopupMenu(anchor, fallbackEntries, aPos);
        }
        return;
    }

    const auto entries = buildProjectGroupedDocumentEntries();
    lixteen::wb::ShowLixteenPopupMenu(anchor, entries, aPos);
}

bool LIXTEEN_WORKBENCH_HOST::VerifyProjectGroupedMenuSeparation(std::string* aOutDiag)
{
    const auto entries      = buildProjectGroupedDocumentEntries();
    int        schHdrIdx    = -1;
    int        pcbHdrIdx    = -1;
    bool       hasSplit     = false;
    bool       hasNonSwitch = false;

    auto scanEntry = [&](const auto& aSelf, const lixteen::wb::LixteenMenuEntry& aEntry) -> void
    {
        const std::string lbl = SafeUtf8(aEntry.label);
        if (lbl.find("分屏") != std::string::npos)
        {
            hasSplit = true;
        }
        if (lbl.find("打开并添加") != std::string::npos || lbl.find("关闭") != std::string::npos)
        {
            hasNonSwitch = true;
        }
        for (const auto& ch : aEntry.children)
        {
            aSelf(aSelf, ch);
        }
    };

    for (int i = 0; i < static_cast<int>(entries.size()); ++i)
    {
        const auto&       e   = entries[static_cast<size_t>(i)];
        const std::string lbl = SafeUtf8(e.label);
        if (e.kind == lixteen::wb::LixteenMenuEntry::Kind::SectionHeader)
        {
            if (schHdrIdx < 0 && lbl.find("原理图图纸") != std::string::npos)
                schHdrIdx = i;
            if (pcbHdrIdx < 0 && lbl.find("PCB 电路板") != std::string::npos)
                pcbHdrIdx = i;
        }
        scanEntry(scanEntry, e);
    }
    const bool ok = (schHdrIdx >= 0) && (pcbHdrIdx > schHdrIdx) && !hasSplit && !hasNonSwitch;
    if (aOutDiag)
    {
        *aOutDiag = "entries=" + std::to_string(entries.size()) +
                    " schHdr=" + std::to_string(schHdrIdx) +
                    " pcbHdr=" + std::to_string(pcbHdrIdx) +
                    " hasSplit=" + (hasSplit ? "1" : "0") +
                    " nonSwitch=" + (hasNonSwitch ? "1" : "0");
    }
    return ok;
}

void LIXTEEN_WORKBENCH_HOST::PromptCreateNewSchematicSheet(const std::filesystem::path& aTargetProjectFile)
{
    if (!m_managerFrame)
    {
        return;
    }
    if (!aTargetProjectFile.empty())
    {
        const auto* cur = ActiveWorkspaceProject();
        if (!cur || NormalizeWorkspacePathKey(cur->project_file) != NormalizeWorkspacePathKey(aTargetProjectFile))
        {
            (void)SwitchToWorkspaceProject(aTargetProjectFile, false);
        }
    }
    if (!m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开或新建一个工程，再创建原理图图纸页。"),
                     wxString::FromUTF8("新建原理图图纸页"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }

    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    std::string rawName;
    if (!lixteen::wb::ShowSequoiaTextPrompt(
            m_managerFrame, "新建原理图图纸页",
            "请输入新建原理图图纸文件名（无需输入 .kicad_sch 扩展名）：",
            "Power_SubSheet", rawName, "创建"))
    {
        return;
    }
    while (!rawName.empty() && (rawName.back() == ' ' || rawName.back() == '\t')) rawName.pop_back();
    while (!rawName.empty() && (rawName.front() == ' ' || rawName.front() == '\t')) rawName.erase(rawName.begin());
    if (rawName.empty())
    {
        return;
    }

    std::filesystem::path newPath = projDir / PathFromUtf8(rawName);
    if (newPath.extension() != ".kicad_sch")
    {
        newPath.replace_extension(".kicad_sch");
    }

    std::error_code ec;
    if (std::filesystem::exists(newPath, ec))
    {
        LixteenShowMessageBox(wxString::FromUTF8("同名原理图文件已存在：\n" + PathToUtf8(newPath) +
                                        "\n将直接为您打开该图纸页。"),
                     wxString::FromUTF8("提示"), wxOK | wxICON_INFORMATION, m_managerFrame);
    }
    else
    {
        const std::string uuidStr = KIID().AsString().ToStdString();
        const std::string content =
            "(kicad_sch\n"
            "\t(version 20260306)\n"
            "\t(generator \"eeschema\")\n"
            "\t(generator_version \"10.0\")\n"
            "\t(uuid \"" + uuidStr + "\")\n"
            "\t(paper \"A4\")\n"
            "\t(lib_symbols)\n"
            "\t(sheet_instances\n"
            "\t\t(path \"/\"\n"
            "\t\t\t(page \"1\")\n"
            "\t\t)\n"
            "\t)\n"
            ")\n";
        WriteWholeTextFile(newPath, content);
    }

    const std::filesystem::path proFile = aTargetProjectFile.empty()
        ? std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str())
        : aTargetProjectFile;
    RegisterOrActivateWorkspaceProject(proFile);
    m_managerFrame->ReCreateTreePrj();
    (void)OpenWorkspaceSchematicSheet(proFile, newPath);
}
