#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "lixteen/workbench/auto_save_policy.h"
#include <lixteen_vector_icons.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>

using namespace lixteen::wb::host_detail;

void LIXTEEN_WORKBENCH_HOST::SaveAllOpenDocuments()
{
    if (!m_managerFrame)
    {
        return;
    }
    int savedCount = 0;
    for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
    {
        if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false))
        {
            if (pl->HasLoadedProjectDocument() && pl->GetToolManager())
            {
                if (pl->GetToolManager()->RunAction("common.Control.save"))
                {
                    ++savedCount;
                }
            }
        }
    }

    pruneStaleStagedDocs();
    if (!m_stagedModifiedDocs.empty())
    {
        std::vector<LixteenStagedModifiedDoc> remaining;
        for (const auto& st : m_stagedModifiedDocs)
        {
            if (commitStagedDocToRealPath(st))
            {
                LixteenClearSessionStageRedirect(PathToWx(st.real_path), true);
                RefreshParkedHotDocAfterDiskCommit(st.project_file, st.frame_type);
                ++savedCount;
            }
            else
            {
                remaining.push_back(st);
            }
        }
        m_stagedModifiedDocs = std::move(remaining);
        if (m_managerFrame && m_workspaceProjects.size() >= 2)
        {
            m_managerFrame->ReCreateTreePrj();
        }
    }

    SyncAllPlayerTitles();
    m_managerFrame->SetStatusText(
        wxString::FromUTF8(savedCount > 0 ? "已保存工作区全部已打开文档" : "当前无待保存的打开文档"), 0);
}

void LIXTEEN_WORKBENCH_HOST::ConfigureAutoSaveTimer()
{
    if (!m_managerFrame)
    {
        return;
    }
    if (!m_autoSaveTimer)
    {
        m_autoSaveTimer = new wxTimer();
        m_autoSaveTimer->Bind(wxEVT_TIMER, [this](wxTimerEvent&)
        {
            RunAutoSaveTick(false);
        });
        if (wxTheApp && !m_activateAppBound)
        {
            wxTheApp->Bind(wxEVT_ACTIVATE_APP, &LIXTEEN_WORKBENCH_HOST::onAppActivateEvent, this);
            m_activateAppBound = true;
        }
    }

    m_autoSaveTimer->Stop();
    if (m_uiPrefs.auto_save_enabled && !isAutoTestModeActive())
    {
        const int mins = std::clamp(m_uiPrefs.auto_save_interval_min, 1, 60);
        m_autoSaveTimer->Start(mins * 60 * 1000, wxTIMER_CONTINUOUS);
    }
}

void LIXTEEN_WORKBENCH_HOST::onAppActivateEvent(wxActivateEvent& aEvt)
{
    aEvt.Skip();
    if (m_appClosing || !m_aliveFlag || !m_aliveFlag->load())
    {
        return;
    }
    if (!m_managerFrame || m_managerFrame->IsBeingDeleted() || m_managerFrame->IsClosing())
    {
        return;
    }
    if (PgmOrNull() && Pgm().m_Quitting)
    {
        return;
    }
    if (!aEvt.GetActive() && m_uiPrefs.auto_save_enabled && m_uiPrefs.auto_save_on_deactivate)
    {
        RunAutoSaveTick(true);
    }
}

void LIXTEEN_WORKBENCH_HOST::RunAutoSaveTick(bool aFromDeactivate)
{
    if (m_appClosing || !m_aliveFlag || !m_aliveFlag->load() ||
        !m_managerFrame || m_managerFrame->IsBeingDeleted() || m_managerFrame->IsClosing() ||
        (PgmOrNull() && Pgm().m_Quitting) ||
        !m_uiPrefs.auto_save_enabled || isAutoTestModeActive())
    {
        return;
    }
    // Never interrupt an active modal dialog or active mouse drag/capture.
    if (wxWindow::GetCapture() != nullptr)
    {
        return;
    }
    for (wxWindowList::compatibility_iterator node = wxTopLevelWindows.GetFirst(); node; node = node->GetNext())
    {
        if (auto* dlg = dynamic_cast<wxDialog*>(node->GetData()); dlg && dlg->IsShown() && dlg->IsModal())
        {
            return;
        }
    }

    // Check which open editors currently have unsaved modifications via LIXTEEN_LIST_MODIFIED_DOCS.
    auto isFrameDirty = [this](FRAME_T aFt) -> bool {
        KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(aFt, false);
        if (!pl || !pl->HasLoadedProjectDocument())
        {
            return false;
        }
        std::string req = "LIXTEEN_LIST_MODIFIED_DOCS";
        m_managerFrame->Kiway().ExpressMail(aFt, MAIL_LIXTEEN_RUN_CHECK, req, m_managerFrame);
        const nlohmann::json resp = nlohmann::json::parse(req, nullptr, false);
        return resp.is_object() && resp.value("ok", false) &&
               resp.contains("docs") && resp["docs"].is_array() && !resp["docs"].empty();
    };

    const bool schDirty = isFrameDirty(FRAME_SCH);
    const bool pcbDirty = isFrameDirty(FRAME_PCB_EDITOR);
    if (!schDirty && !pcbDirty)
    {
        return;
    }

    int savedCount = 0;
    if (m_uiPrefs.auto_save_use_custom_dir && !m_uiPrefs.auto_save_custom_dir.empty())
    {
        const std::filesystem::path customRoot = PathFromUtf8(m_uiPrefs.auto_save_custom_dir);
        std::string projName = ActiveProjectDisplayName();
        if (projName.empty()) projName = "Untitled_Project";
        const std::filesystem::path snapDir =
            lixteen::workbench::BuildAutoSaveSnapshotDir(
                customRoot, projName, lixteen::workbench::FormatAutoSaveTimestampNow());

        std::error_code ec;
        std::filesystem::create_directories(snapDir, ec);
        if (!ec)
        {
            for (const auto& [ft, dirty] : std::array<std::pair<FRAME_T, bool>, 2>{
                     {{FRAME_PCB_EDITOR, pcbDirty}, {FRAME_SCH, schDirty}}})
            {
                if (!dirty) continue;
                std::string req = "LIXTEEN_STAGE_MODIFIED_DOCS:" +
                                  nlohmann::json{
                                      {"stage_dir", PathToUtf8(snapDir)},
                                      {"clear_dirty", false},
                                  }.dump();
                m_managerFrame->Kiway().ExpressMail(ft, MAIL_LIXTEEN_RUN_CHECK, req, m_managerFrame);
                const nlohmann::json resp = nlohmann::json::parse(req, nullptr, false);
                if (resp.is_object() && resp.contains("staged") && resp["staged"].is_array())
                {
                    savedCount += static_cast<int>(resp["staged"].size());
                }
            }
            if (savedCount > 0)
            {
                const std::filesystem::path projRoot = snapDir.parent_path();
                lixteen::workbench::PruneAutoSaveSnapshots(
                    projRoot, static_cast<std::size_t>(std::clamp(m_uiPrefs.auto_save_keep_count, 1, 100)));
            }
            else
            {
                std::filesystem::remove(snapDir, ec);
            }
        }
    }
    else
    {
        for (const auto& [ft, dirty] : std::array<std::pair<FRAME_T, bool>, 2>{
                 {{FRAME_SCH, schDirty}, {FRAME_PCB_EDITOR, pcbDirty}}})
        {
            if (!dirty) continue;
            if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false))
            {
                if (pl->HasLoadedProjectDocument() && pl->GetToolManager())
                {
                    if (pl->GetToolManager()->RunAction("common.Control.save"))
                    {
                        ++savedCount;
                    }
                }
            }
        }
    }

    if (savedCount > 0)
    {
        SyncAllPlayerTitles();
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Info,
            aFromDeactivate ? "autosave_deactivate" : "autosave_timer",
            aFromDeactivate ? "切换窗口自动保存已完成" : "定时自动保存已完成",
            m_uiPrefs.auto_save_use_custom_dir
                ? ("已静默写入自定义快照目录：" + m_uiPrefs.auto_save_custom_dir)
                : ("已静默保存 " + std::to_string(savedCount) + " 份已修改图纸至原工程位置。"));
    }
}

std::filesystem::path LIXTEEN_WORKBENCH_HOST::ensureSessionStagingDir()
{
    std::error_code ec;
    if (!m_sessionStagingDir.empty())
    {
        std::filesystem::create_directories(m_sessionStagingDir, ec);
        return m_sessionStagingDir;
    }
    const std::filesystem::path baseDir(PATHS::GetUserSettingsPath().wc_str());
    const unsigned long         pid = static_cast<unsigned long>(wxGetProcessId());
    m_sessionStagingDir = baseDir / "session_staging" / ("pid_" + std::to_string(pid));
    std::filesystem::create_directories(m_sessionStagingDir, ec);
    return m_sessionStagingDir;
}

void LIXTEEN_WORKBENCH_HOST::pruneStaleStagedDocs()
{
    std::error_code ec;
    m_stagedModifiedDocs.erase(
        std::remove_if(m_stagedModifiedDocs.begin(), m_stagedModifiedDocs.end(),
                       [&](const LixteenStagedModifiedDoc& d)
                       {
                           if (d.real_path.empty() || d.staged_path.empty())
                               return true;
                           if (!std::filesystem::exists(d.staged_path, ec))
                               return true;
                           if (!LixteenHasSessionStageRedirect(PathToWx(d.real_path)))
                               return true;
                           return false;
                       }),
        m_stagedModifiedDocs.end());
}

void LIXTEEN_WORKBENCH_HOST::removeStagedDocForRealPath(const std::filesystem::path& aRealPath,
                                                        bool aDeleteStagedFile)
{
    const std::string key = NormalizeWorkspacePathKey(aRealPath);
    if (key.empty())
        return;

    LixteenClearSessionStageRedirect(PathToWx(aRealPath), aDeleteStagedFile);
    m_stagedModifiedDocs.erase(
        std::remove_if(m_stagedModifiedDocs.begin(), m_stagedModifiedDocs.end(),
                       [&](const LixteenStagedModifiedDoc& d)
                       {
                           return NormalizeWorkspacePathKey(d.real_path) == key;
                       }),
        m_stagedModifiedDocs.end());
}

bool LIXTEEN_WORKBENCH_HOST::commitStagedDocToRealPath(const LixteenStagedModifiedDoc& aDoc)
{
    std::error_code ec;
    if (aDoc.real_path.empty() || aDoc.staged_path.empty() ||
        !std::filesystem::exists(aDoc.staged_path, ec))
    {
        return false;
    }

    if (!aDoc.real_path.parent_path().empty())
    {
        std::filesystem::create_directories(aDoc.real_path.parent_path(), ec);
    }

    // Clear read-only attribute on target if needed
    if (std::filesystem::exists(aDoc.real_path, ec))
    {
        std::filesystem::permissions(
            aDoc.real_path,
            std::filesystem::perms::owner_write,
            std::filesystem::perm_options::add, ec);
        ec.clear();
    }

    const std::filesystem::path tmpTarget = aDoc.real_path.wstring() + L".lixteen_commit_tmp";
    std::filesystem::copy_file(aDoc.staged_path, tmpTarget,
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        return false;
    }

    std::filesystem::rename(tmpTarget, aDoc.real_path, ec);
    if (ec)
    {
        // Fallback overwrite copy if rename across existing locked/cross-FS target fails
        ec.clear();
        std::filesystem::copy_file(aDoc.staged_path, aDoc.real_path,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        std::error_code rmEc;
        std::filesystem::remove(tmpTarget, rmEc);
        if (ec)
        {
            return false;
        }
    }
    return true;
}

void LIXTEEN_WORKBENCH_HOST::StageActiveProjectModifiedDocuments()
{
    if (!m_managerFrame)
    {
        return;
    }

    const std::filesystem::path stageDir = ensureSessionStagingDir();
    if (stageDir.empty())
    {
        return;
    }

    std::filesystem::path activeProFile;
    std::string           activeProjName = ActiveProjectDisplayName();
    int                   activeSlot     = ActiveProjectColorSlot();

    if (const auto* ap = ActiveWorkspaceProject())
    {
        activeProFile = ap->project_file;
        if (!ap->display_name.empty())
            activeProjName = ap->display_name;
        activeSlot = ap->color_slot;
    }
    else if (m_managerFrame->IsProjectActive())
    {
        activeProFile = std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str());
        if (activeProjName.empty() && !activeProFile.stem().empty())
            activeProjName = PathToUtf8(activeProFile.stem());
    }
    if (activeProjName.empty())
    {
        activeProjName = "当前项目";
    }

    for (FRAME_T ft : {FRAME_PCB_EDITOR, FRAME_SCH})
    {
        KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false);
        if (!pl || !pl->HasLoadedProjectDocument())
        {
            continue;
        }

        std::string req = "LIXTEEN_STAGE_MODIFIED_DOCS:" +
                          nlohmann::json{
                              {"stage_dir", PathToUtf8(stageDir)},
                              {"clear_dirty", true},
                          }.dump();
        m_managerFrame->Kiway().ExpressMail(ft, MAIL_LIXTEEN_RUN_CHECK, req, m_managerFrame);
        const nlohmann::json resp = nlohmann::json::parse(req, nullptr, false);
        if (!resp.is_object())
        {
            continue;
        }

        if (resp.contains("clean_paths") && resp["clean_paths"].is_array())
        {
            for (const auto& cp : resp["clean_paths"])
            {
                if (cp.is_string())
                {
                    removeStagedDocForRealPath(PathFromUtf8(cp.get<std::string>()), true);
                }
            }
        }

        if (resp.contains("staged") && resp["staged"].is_array())
        {
            for (const auto& sd : resp["staged"])
            {
                if (!sd.is_object())
                    continue;
                const std::filesystem::path realFs   = PathFromUtf8(sd.value("path", std::string()));
                const std::filesystem::path stagedFs = PathFromUtf8(sd.value("staged_path", std::string()));
                if (realFs.empty() || stagedFs.empty())
                    continue;

                LixteenStagedModifiedDoc entry;
                entry.frame_type         = ft;
                entry.category           = sd.value("category", std::string(ft == FRAME_PCB_EDITOR ? "PCB 文档" : "原理图文档"));
                entry.name               = sd.value("name", PathToUtf8(realFs.filename()));
                entry.real_path          = realFs;
                entry.staged_path        = stagedFs;
                entry.project_file       = activeProFile;
                entry.project_name       = activeProjName;
                entry.project_color_slot = activeSlot;

                const std::string key = NormalizeWorkspacePathKey(realFs);
                bool              updated = false;
                for (auto& existing : m_stagedModifiedDocs)
                {
                    if (NormalizeWorkspacePathKey(existing.real_path) == key)
                    {
                        existing = entry;
                        updated  = true;
                        break;
                    }
                }
                if (!updated)
                {
                    m_stagedModifiedDocs.push_back(std::move(entry));
                }
            }
        }
    }
    pruneStaleStagedDocs();
}

void LIXTEEN_WORKBENCH_HOST::CleanupSessionStagingDir()
{
    m_stagedModifiedDocs.clear();
    LixteenClearAllSessionStageRedirects(true);
    if (!m_sessionStagingDir.empty())
    {
        std::error_code ec;
        std::filesystem::remove_all(m_sessionStagingDir, ec);
        m_sessionStagingDir.clear();
    }
}

size_t LIXTEEN_WORKBENCH_HOST::CountWorkspaceProjectDirtyDocs(
    const std::filesystem::path& aProjectFile) const
{
    const std::string projKey = NormalizeWorkspacePathKey(aProjectFile);
    if (projKey.empty())
        return 0;

    std::error_code ec;
    size_t          count = 0;
    for (const auto& d : m_stagedModifiedDocs)
    {
        if (NormalizeWorkspacePathKey(d.project_file) == projKey &&
            !d.staged_path.empty() &&
            std::filesystem::exists(d.staged_path, ec) &&
            LixteenHasSessionStageRedirect(PathToWx(d.real_path)))
        {
            ++count;
        }
    }
    return count;
}

namespace
{

std::string NormalizeDisplayPathWin(const std::string& aPath)
{
    std::string out = aPath;
#ifdef _WIN32
    for (char& ch : out)
    {
        if (ch == '/')
            ch = '\\';
    }
#endif
    return out;
}

struct ModifiedSaveDocEntry
{
    FRAME_T               frameType        = FRAME_SCH;
    std::string           category;
    std::string           name;
    std::string           path;            // normalized display path
    std::string           rawPath;         // raw path for editor IPC / disk commit
    std::string           projectKey;
    std::string           projectName;
    int                   projectColorSlot = 0;
    bool                  isActiveProject  = true;
    bool                  isStaged         = false;
    std::filesystem::path stagedPath;
    bool                  save             = true;
};

class SequoiaColorDot : public wxControl
{
public:
    SequoiaColorDot(wxWindow* aParent, const wxColour& aDotCol, int aSizeDip = 10) :
            wxControl(aParent, wxID_ANY, wxDefaultPosition,
                      aParent->FromDIP(wxSize(aSizeDip, aSizeDip)), wxNO_BORDER),
            m_dotCol(aDotCol)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(aSizeDip, aSizeDip)));
        Bind(wxEVT_PAINT, &SequoiaColorDot::onPaint, this);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
            return;

        wxColour bg = GetParent() ? GetParent()->GetBackgroundColour() : *wxWHITE;
        if (!bg.IsOk())
            bg = lixteen::wb::GetMacPalette(LixteenGetActiveThemeMode()).subBarBg;
        dc.SetBackground(wxBrush(bg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
            return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
        const double d = static_cast<double>(std::min(sz.x, sz.y)) - 2.0;
        const double x = (sz.x - d) * 0.5;
        const double y = (sz.y - d) * 0.5;
        gc->SetBrush(gc->CreateBrush(wxBrush(m_dotCol)));
        gc->SetPen(*wxTRANSPARENT_PEN);
        gc->DrawEllipse(x, y, d, d);
    }

    wxColour m_dotCol;
};

class SequoiaDocIconBadge : public wxControl
{
public:
    SequoiaDocIconBadge(wxWindow* aParent,
                        lixteen::wb::MacIconId aIcon,
                        const wxColour& aFill,
                        const wxColour& aBorder,
                        const wxColour& aGlyph,
                        int aBoxDip,
                        int aIconDip,
                        bool aCircular = false) :
            wxControl(aParent, wxID_ANY, wxDefaultPosition,
                      aParent->FromDIP(wxSize(aBoxDip, aBoxDip)), wxNO_BORDER),
            m_icon(aIcon),
            m_fill(aFill),
            m_border(aBorder),
            m_glyph(aGlyph),
            m_boxDip(aBoxDip),
            m_iconDip(aIconDip),
            m_circular(aCircular)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(aBoxDip, aBoxDip)));
        Bind(wxEVT_PAINT, &SequoiaDocIconBadge::onPaint, this);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
            return;

        wxColour parentBg = GetParent() ? GetParent()->GetBackgroundColour() : *wxWHITE;
        if (!parentBg.IsOk())
            parentBg = lixteen::wb::GetMacPalette(LixteenGetActiveThemeMode()).chromeBg;
        dc.SetBackground(wxBrush(parentBg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
            return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const double w = static_cast<double>(sz.x);
        const double h = static_cast<double>(sz.y);
        const double rad = m_circular ? (std::min(w, h) * 0.5 - 0.5)
                                      : static_cast<double>(FromDIP(7));
        gc->SetBrush(gc->CreateBrush(wxBrush(m_fill)));
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_border, 1.0)));
        gc->DrawRoundedRectangle(0.5, 0.5, w - 1.0, h - 1.0, rad);

        const double ic = static_cast<double>(FromDIP(m_iconDip));
        lixteen::wb::DrawMacVectorIcon(*gc, m_icon, (w - ic) * 0.5, (h - ic) * 0.5,
                                       ic, m_glyph, 1.65);
    }

    lixteen::wb::MacIconId m_icon;
    wxColour               m_fill;
    wxColour               m_border;
    wxColour               m_glyph;
    int                    m_boxDip;
    int                    m_iconDip;
    bool                   m_circular;
};

int RunConfirmSaveModifiedDocsDialog(wxWindow* aParent,
                                     std::vector<ModifiedSaveDocEntry>& aDocs,
                                     const std::filesystem::path* aAutotestCapturePng = nullptr)
{
    const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
    const bool dark = (mode == LIXTEEN_THEME_MODE::DARK);
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(mode);

    // Group document indices by project while preserving order (active project first)
    struct ProjectGroup
    {
        std::string         key;
        std::string         name;
        int                 colorSlot       = 0;
        bool                isActiveProject = false;
        std::vector<size_t> docIndices;
        bool                collapsed       = false;
    };
    std::vector<ProjectGroup> groups;
    for (size_t i = 0; i < aDocs.size(); ++i)
    {
        const std::string pkey = !aDocs[i].projectKey.empty() ? aDocs[i].projectKey : aDocs[i].projectName;
        auto it = std::find_if(groups.begin(), groups.end(),
                               [&](const ProjectGroup& g) { return g.key == pkey; });
        if (it == groups.end())
        {
            ProjectGroup g;
            g.key             = pkey;
            g.name            = !aDocs[i].projectName.empty() ? aDocs[i].projectName : std::string("当前项目");
            g.colorSlot       = aDocs[i].projectColorSlot;
            g.isActiveProject = aDocs[i].isActiveProject;
            g.docIndices.push_back(i);
            groups.push_back(std::move(g));
        }
        else
        {
            it->isActiveProject = it->isActiveProject || aDocs[i].isActiveProject;
            it->docIndices.push_back(i);
        }
    }

    const int naturalListDip = std::clamp(
        static_cast<int>(groups.size()) * 46 + static_cast<int>(aDocs.size()) * 56 + 26,
        132, 390);
    const int prefHeightDip = std::clamp(naturalListDip + 178, 306, 568);
    const int prefWidthDip  = 690;

    const wxString winTitle = (groups.size() >= 2)
        ? wxString::Format(wxString::FromUTF8("关闭软件 — 确认保存修改的文档 (%zu 项 · %zu 个项目)"),
                           aDocs.size(), groups.size())
        : wxString::Format(wxString::FromUTF8("关闭软件 — 确认保存修改的文档 (%zu 项)"),
                           aDocs.size());

    wxDialog dlg(aParent, wxID_ANY, winTitle, wxDefaultPosition,
                 aParent ? aParent->FromDIP(wxSize(prefWidthDip, prefHeightDip))
                         : wxSize(prefWidthDip, prefHeightDip),
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetBackgroundColour(pal.chromeBg);
    dlg.SetForegroundColour(pal.textPrimary);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, dark);

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Header
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
    auto* hdrIcon = new SequoiaDocIconBadge(
        &dlg, lixteen::wb::MacIconId::Save,
        pal.accentAmberSoftBg, pal.accentAmber, pal.accentAmberSoftFg,
        36, 18, true);
    hdrRow->Add(hdrIcon, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(12));

    auto* hdrTextCol = new wxBoxSizer(wxVERTICAL);
    const wxString headTxt = (groups.size() >= 2)
        ? wxString::Format(wxString::FromUTF8("以下 %zu 个文档存在未保存的修改（来自 %zu 个项目）"),
                           aDocs.size(), groups.size())
        : wxString::Format(wxString::FromUTF8("以下 %zu 个文档存在未保存的修改"), aDocs.size());
    auto* titleLbl = new wxStaticText(&dlg, wxID_ANY, headTxt);
    titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 1.5));
    titleLbl->SetBackgroundColour(pal.chromeBg);
    titleLbl->SetForegroundColour(pal.textPrimary);

    auto* subLbl = new wxStaticText(
        &dlg, wxID_ANY,
        wxString::FromUTF8("点「全部保存 / 全部不保存」仅切换勾选与状态，仅点击「确定」才执行并关闭软件。"));
    subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
    subLbl->SetBackgroundColour(pal.chromeBg);
    subLbl->SetForegroundColour(pal.textSecondary);

    hdrTextCol->Add(titleLbl, 0, wxBOTTOM, dlg.FromDIP(3));
    hdrTextCol->Add(subLbl, 0);
    hdrRow->Add(hdrTextCol, 1, wxALIGN_CENTER_VERTICAL);

    auto* summaryBadge = new lixteen::wb::MacStatusBadge(
        &dlg,
        wxString::Format(wxString::FromUTF8("Save · 全部保存 (%zu / %zu 项)"), aDocs.size(), aDocs.size()),
        lixteen::wb::MacBadgeTone::Accent, true);
    summaryBadge->SetFontDeltaPt(0);
    summaryBadge->ApplyTheme(dark);
    hdrRow->Add(summaryBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP(10));

    root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(16));
    root->AddSpacer(dlg.FromDIP(10));

    // Scrollable Project-Grouped Checklist Card
    auto* listCard = new lixteen::wb::MacCardPanel(&dlg, 10);
    listCard->SetCardColours(pal.cardBg, pal.hairline);
    auto* scroll = new wxScrolledWindow(listCard, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER);
    scroll->SetScrollRate(0, dlg.FromDIP(14));
    scroll->ShowScrollbars(wxSHOW_SB_NEVER, wxSHOW_SB_DEFAULT);
    scroll->SetBackgroundColour(pal.cardBg);
    scroll->SetForegroundColour(pal.textPrimary);
    auto* listSz = new wxBoxSizer(wxVERTICAL);

    struct RowWidgets
    {
        wxCheckBox*                  chk     = nullptr;
        lixteen::wb::MacStatusBadge* badge   = nullptr;
        wxStaticText*                nameLbl = nullptr;
        wxStaticText*                pathLbl = nullptr;
    };
    struct GroupWidgets
    {
        wxCheckBox*   projChk     = nullptr;
        wxStaticText* statLbl     = nullptr;
        wxPanel*      rowsWrap    = nullptr;
        wxStaticText* collapseLbl = nullptr;
    };
    std::vector<RowWidgets>   rowWidgets(aDocs.size());
    std::vector<GroupWidgets> groupWidgets(groups.size());

    lixteen::wb::MacToolbarButton* saveAllBtn  = nullptr;
    lixteen::wb::MacToolbarButton* saveNoneBtn = nullptr;

    auto syncSummaryAndFooter = [&]() {
        size_t saveCnt = 0;
        for (const auto& d : aDocs)
            if (d.save) ++saveCnt;

        if (saveCnt == aDocs.size())
        {
            summaryBadge->SetBadge(
                wxString::Format(wxString::FromUTF8("Save · 全部保存 (%zu / %zu 项)"), saveCnt, aDocs.size()),
                lixteen::wb::MacBadgeTone::Accent, true);
        }
        else if (saveCnt == 0)
        {
            summaryBadge->SetBadge(
                wxString::Format(wxString::FromUTF8("全部不保存 (放弃全部 %zu 项)"), aDocs.size()),
                lixteen::wb::MacBadgeTone::Danger, true);
        }
        else
        {
            summaryBadge->SetBadge(
                wxString::Format(wxString::FromUTF8("部分保存 (%zu / %zu 项)"), saveCnt, aDocs.size()),
                lixteen::wb::MacBadgeTone::Accent, true);
        }

        if (saveAllBtn)
        {
            saveAllBtn->SetVariant(saveCnt == aDocs.size()
                                       ? lixteen::wb::MacButtonVariant::TintedAccent
                                       : lixteen::wb::MacButtonVariant::Capsule);
        }
        if (saveNoneBtn)
        {
            saveNoneBtn->SetVariant(saveCnt == 0
                                        ? lixteen::wb::MacButtonVariant::DangerSoft
                                        : lixteen::wb::MacButtonVariant::Capsule);
        }
        dlg.Layout();
    };

    auto syncGroupVisual = [&](size_t gIdx) {
        const auto& g = groups[gIdx];
        auto&       gw = groupWidgets[gIdx];
        size_t      gSave = 0;
        for (size_t di : g.docIndices)
            if (aDocs[di].save) ++gSave;

        if (gw.projChk)
        {
            const wxCheckBoxState desired =
                (gSave == g.docIndices.size()) ? wxCHK_CHECKED
                : (gSave == 0)                 ? wxCHK_UNCHECKED
                                               : wxCHK_UNDETERMINED;
            if (gw.projChk->Get3StateValue() != desired)
                gw.projChk->Set3StateValue(desired);
        }
        if (gw.statLbl)
        {
            if (gSave == g.docIndices.size())
            {
                gw.statLbl->SetLabel(wxString::Format(wxString::FromUTF8("Save · %zu/%zu"),
                                                      gSave, g.docIndices.size()));
                gw.statLbl->SetForegroundColour(pal.accent);
            }
            else if (gSave == 0)
            {
                gw.statLbl->SetLabel(wxString::FromUTF8("本项目全部不保存"));
                gw.statLbl->SetForegroundColour(pal.accentRedSoftFg);
            }
            else
            {
                gw.statLbl->SetLabel(wxString::Format(wxString::FromUTF8("保存 %zu/%zu 项"),
                                                      gSave, g.docIndices.size()));
                gw.statLbl->SetForegroundColour(pal.accentBlueSoftFg);
            }
            gw.statLbl->GetParent()->Layout();
        }
    };

    auto syncRowVisual = [&](size_t idx, size_t gIdx, bool aSyncSummary = true) {
        const bool sv = aDocs[idx].save;
        auto&      rw = rowWidgets[idx];
        if (rw.chk && rw.chk->GetValue() != sv)
            rw.chk->SetValue(sv);
        if (rw.badge)
        {
            rw.badge->SetBadge(
                wxString::FromUTF8(sv ? "Save（保存）" : "不保存"),
                sv ? lixteen::wb::MacBadgeTone::Accent : lixteen::wb::MacBadgeTone::Danger,
                true);
            rw.badge->GetParent()->Layout();
        }
        if (rw.nameLbl)
        {
            rw.nameLbl->SetForegroundColour(sv ? pal.textPrimary : pal.textSecondary);
            rw.nameLbl->Refresh(false);
        }
        if (rw.pathLbl)
        {
            rw.pathLbl->SetForegroundColour(sv ? pal.textSecondary : pal.textToolbarIdle);
            rw.pathLbl->Refresh(false);
        }
        syncGroupVisual(gIdx);
        if (aSyncSummary)
            syncSummaryAndFooter();
    };

    for (size_t gi = 0; gi < groups.size(); ++gi)
    {
        const auto& g = groups[gi];
        auto* grpCard = new lixteen::wb::MacCardPanel(scroll, 8);
        grpCard->SetCardColours(pal.cardBg, pal.hairline);
        auto* grpSz = new wxBoxSizer(wxVERTICAL);

        // Project Group Header Bar
        auto* grpHdr = new wxPanel(grpCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        grpHdr->SetBackgroundColour(pal.subBarBg);
        grpHdr->SetMinSize(wxSize(-1, dlg.FromDIP(36)));
        auto* ghSz = new wxBoxSizer(wxHORIZONTAL);

        auto* pChk = new wxCheckBox(grpHdr, wxID_ANY, wxEmptyString,
                                    wxDefaultPosition, wxDefaultSize, wxCHK_3STATE);
        pChk->Set3StateValue(wxCHK_CHECKED);
        pChk->SetBackgroundColour(pal.subBarBg);

        const wxColour projCol = lixteen::wb::GetProjectAccentColour(g.colorSlot, dark);
        auto* dot = new SequoiaColorDot(grpHdr, projCol, 10);

        auto* pNameLbl = new wxStaticText(
            grpHdr, wxID_ANY, wxString::FromUTF8(g.name),
            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        pNameLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        pNameLbl->SetBackgroundColour(pal.subBarBg);
        pNameLbl->SetForegroundColour(pal.textPrimary);

        auto* scopeBadge = new lixteen::wb::MacStatusBadge(
            grpHdr,
            wxString::FromUTF8(g.isActiveProject ? "当前项目" : "后台暂存"),
            g.isActiveProject ? lixteen::wb::MacBadgeTone::Accent : lixteen::wb::MacBadgeTone::Warning,
            false);
        scopeBadge->SetFontDeltaPt(-1);
        scopeBadge->ApplyTheme(dark);

        auto* statLbl = new wxStaticText(
            grpHdr, wxID_ANY,
            wxString::Format(wxString::FromUTF8("Save · %zu/%zu"), g.docIndices.size(), g.docIndices.size()));
        statLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0));
        statLbl->SetBackgroundColour(pal.subBarBg);
        statLbl->SetForegroundColour(pal.accent);

        auto* colLbl = new wxStaticText(grpHdr, wxID_ANY, wxString::FromUTF8("▾"));
        colLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        colLbl->SetBackgroundColour(pal.subBarBg);
        colLbl->SetForegroundColour(pal.textSecondary);
        colLbl->SetCursor(wxCursor(wxCURSOR_HAND));
        colLbl->SetToolTip(wxString::FromUTF8("展开 / 收起此项目文件列表"));

        ghSz->Add(pChk,       0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP(10));
        ghSz->Add(dot,        0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP(6));
        ghSz->Add(pNameLbl,   0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP(6));
        ghSz->Add(scopeBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP(8));
        ghSz->AddStretchSpacer(1);
        ghSz->Add(statLbl,    0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));
        ghSz->Add(colLbl,     0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(10));
        grpHdr->SetSizer(ghSz);
        grpSz->Add(grpHdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 1);

        auto* rowsWrap = new wxPanel(grpCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        rowsWrap->SetBackgroundColour(pal.cardBg);
        auto* rowsSz = new wxBoxSizer(wxVERTICAL);

        groupWidgets[gi] = {pChk, statLbl, rowsWrap, colLbl};

        auto setProjectAll = [&, gi](bool aSave) {
            for (size_t di : groups[gi].docIndices)
            {
                aDocs[di].save = aSave;
                syncRowVisual(di, gi, false);
            }
            syncSummaryAndFooter();
        };

        auto toggleProjectAll = [&, gi]() {
            bool allChecked = true;
            for (size_t di : groups[gi].docIndices)
            {
                if (!aDocs[di].save)
                {
                    allChecked = false;
                    break;
                }
            }
            setProjectAll(!allChecked);
        };

        pChk->Bind(wxEVT_CHECKBOX, [&, gi](wxCommandEvent&) {
            const bool wantSave = (groupWidgets[gi].projChk->Get3StateValue() == wxCHK_CHECKED);
            setProjectAll(wantSave);
        });
        pNameLbl->SetCursor(wxCursor(wxCURSOR_HAND));
        pNameLbl->Bind(wxEVT_LEFT_DOWN, [toggleProjectAll](wxMouseEvent&) { toggleProjectAll(); });
        dot->Bind(wxEVT_LEFT_DOWN, [toggleProjectAll](wxMouseEvent&) { toggleProjectAll(); });
        statLbl->SetCursor(wxCursor(wxCURSOR_HAND));
        statLbl->Bind(wxEVT_LEFT_DOWN, [toggleProjectAll](wxMouseEvent&) { toggleProjectAll(); });

        colLbl->Bind(wxEVT_LEFT_DOWN, [&, gi](wxMouseEvent&) {
            groups[gi].collapsed = !groups[gi].collapsed;
            if (groupWidgets[gi].rowsWrap)
                groupWidgets[gi].rowsWrap->Show(!groups[gi].collapsed);
            if (groupWidgets[gi].collapseLbl)
                groupWidgets[gi].collapseLbl->SetLabel(wxString::FromUTF8(groups[gi].collapsed ? "▸" : "▾"));
            scroll->FitInside();
            scroll->Layout();
            dlg.Layout();
        });

        for (size_t ri = 0; ri < g.docIndices.size(); ++ri)
        {
            const size_t i = g.docIndices[ri];
            auto* rowSep = new wxPanel(rowsWrap, wxID_ANY, wxDefaultPosition, wxSize(-1, 1), wxNO_BORDER);
            rowSep->SetBackgroundColour(pal.hairline);
            rowsSz->Add(rowSep, 0, wxEXPAND | wxLEFT | wxRIGHT, ri == 0 ? 0 : dlg.FromDIP(12));

            auto* rowP = new wxPanel(rowsWrap, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
            rowP->SetBackgroundColour(pal.cardBg);
            rowP->SetMinSize(wxSize(-1, dlg.FromDIP(50)));
            auto* rSz = new wxBoxSizer(wxHORIZONTAL);

            auto* chk = new wxCheckBox(rowP, wxID_ANY, wxEmptyString);
            chk->SetValue(aDocs[i].save);
            chk->SetBackgroundColour(pal.cardBg);

            const bool isPcb = (aDocs[i].frameType == FRAME_PCB_EDITOR);
            auto* typeBadge = new SequoiaDocIconBadge(
                rowP,
                isPcb ? lixteen::wb::MacIconId::PcbBoard : lixteen::wb::MacIconId::Schematic,
                isPcb ? pal.accentGreenSoftBg : pal.accentBlueSoftBg,
                pal.hairline,
                isPcb ? pal.accentGreenSoftFg : pal.accentBlueSoftFg,
                28, 15, false);

            auto* infoCol = new wxBoxSizer(wxVERTICAL);
            auto* nameLbl = new wxStaticText(
                rowP, wxID_ANY, wxString::FromUTF8(aDocs[i].name),
                wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE | wxST_NO_AUTORESIZE);
            nameLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
            nameLbl->SetBackgroundColour(pal.cardBg);
            nameLbl->SetForegroundColour(pal.textPrimary);
            nameLbl->SetMinSize(wxSize(0, -1));

            auto* pathLbl = new wxStaticText(
                rowP, wxID_ANY, wxString::FromUTF8(aDocs[i].path),
                wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_MIDDLE | wxST_NO_AUTORESIZE);
            pathLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
            pathLbl->SetBackgroundColour(pal.cardBg);
            pathLbl->SetForegroundColour(pal.textSecondary);
            pathLbl->SetMinSize(wxSize(0, -1));

            infoCol->Add(nameLbl, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(2));
            infoCol->Add(pathLbl, 0, wxEXPAND);

            auto* decBadge = new lixteen::wb::MacStatusBadge(
                rowP,
                wxString::FromUTF8(aDocs[i].save ? "Save（保存）" : "不保存"),
                aDocs[i].save ? lixteen::wb::MacBadgeTone::Accent : lixteen::wb::MacBadgeTone::Danger,
                true);
            decBadge->SetFontDeltaPt(0);
            decBadge->ApplyTheme(dark);
            decBadge->SetCursor(wxCursor(wxCURSOR_HAND));

            rowWidgets[i] = {chk, decBadge, nameLbl, pathLbl};

            auto toggleRow = [&, i, gi]() {
                aDocs[i].save = !aDocs[i].save;
                syncRowVisual(i, gi, true);
            };
            chk->Bind(wxEVT_CHECKBOX, [&, i, gi](wxCommandEvent&) {
                aDocs[i].save = rowWidgets[i].chk->GetValue();
                syncRowVisual(i, gi, true);
            });
            decBadge->Bind(wxEVT_LEFT_DOWN, [toggleRow](wxMouseEvent&) { toggleRow(); });
            rowP->Bind(wxEVT_LEFT_DOWN, [toggleRow](wxMouseEvent&) { toggleRow(); });
            typeBadge->Bind(wxEVT_LEFT_DOWN, [toggleRow](wxMouseEvent&) { toggleRow(); });
            nameLbl->Bind(wxEVT_LEFT_DOWN, [toggleRow](wxMouseEvent&) { toggleRow(); });
            pathLbl->Bind(wxEVT_LEFT_DOWN, [toggleRow](wxMouseEvent&) { toggleRow(); });

            rSz->Add(chk,       0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP(20));
            rSz->Add(typeBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, dlg.FromDIP(6));
            rSz->Add(infoCol,   1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, dlg.FromDIP(10));
            rSz->Add(decBadge,  0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(10));
            rowP->SetSizer(rSz);
            rowsSz->Add(rowP, 0, wxEXPAND);
        }

        rowsWrap->SetSizer(rowsSz);
        grpSz->Add(rowsWrap, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 1);
        grpCard->SetSizer(grpSz);
        listSz->Add(grpCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(6));
    }

    listSz->AddSpacer(dlg.FromDIP(6));
    scroll->SetSizer(listSz);
    scroll->FitInside();
    auto* cardSz = new wxBoxSizer(wxVERTICAL);
    cardSz->Add(scroll, 1, wxEXPAND | wxALL, dlg.FromDIP(4));
    listCard->SetSizer(cardSz);
    root->Add(listCard, 1, wxEXPAND | wxLEFT | wxRIGHT, dlg.FromDIP(16));

    // Hairline separator above footer
    root->AddSpacer(dlg.FromDIP(10));
    auto* footSep = new wxPanel(&dlg, wxID_ANY, wxDefaultPosition, wxSize(-1, 1), wxNO_BORDER);
    footSep->SetBackgroundColour(pal.hairline);
    root->Add(footSep, 0, wxEXPAND | wxLEFT | wxRIGHT, dlg.FromDIP(16));

    // Footer Buttons (Save All | Save None  ......  Cancel | OK)
    // Clicking Save All or Save None ONLY updates checkboxes & status pills; ONLY OK closes the app!
    auto* footSz = new wxBoxSizer(wxHORIZONTAL);
    auto makeFooterBtn = [&](const char* aLbl, lixteen::wb::MacIconId aIcon,
                             lixteen::wb::MacButtonVariant aVar, int aMinWDip) {
        auto* btn = new lixteen::wb::MacToolbarButton(
            &dlg, wxID_ANY, wxString::FromUTF8(aLbl), aIcon, aVar);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(34);
        btn->SetFontDeltaPt(1);
        btn->SetBoldFont(true);
        btn->ApplyTheme(dark);
        if (aMinWDip > 0)
        {
            const wxSize best = btn->GetBestSize();
            btn->SetMinSize(wxSize(std::max(best.x + dlg.FromDIP(10), dlg.FromDIP(aMinWDip)), best.y));
        }
        return btn;
    };

    saveAllBtn  = makeFooterBtn("全部保存",   lixteen::wb::MacIconId::Save,
                                lixteen::wb::MacButtonVariant::TintedAccent, 108);
    saveNoneBtn = makeFooterBtn("全部不保存", lixteen::wb::MacIconId::None,
                                lixteen::wb::MacButtonVariant::Capsule, 112);
    auto* cancelBtn = makeFooterBtn("取消",   lixteen::wb::MacIconId::None,
                                    lixteen::wb::MacButtonVariant::Capsule, 86);
    auto* okBtn     = makeFooterBtn("确定",   lixteen::wb::MacIconId::None,
                                    lixteen::wb::MacButtonVariant::PrimaryAccent, 96);

    saveAllBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        for (size_t gi = 0; gi < groups.size(); ++gi)
        {
            for (size_t di : groups[gi].docIndices)
            {
                aDocs[di].save = true;
                syncRowVisual(di, gi, false);
            }
        }
        syncSummaryAndFooter();
    });
    saveNoneBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        for (size_t gi = 0; gi < groups.size(); ++gi)
        {
            for (size_t di : groups[gi].docIndices)
            {
                aDocs[di].save = false;
                syncRowVisual(di, gi, false);
            }
        }
        syncSummaryAndFooter();
    });
    okBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    cancelBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });

    dlg.Bind(wxEVT_CHAR_HOOK, [&](wxKeyEvent& aEvt) {
        if (aEvt.GetKeyCode() == WXK_ESCAPE)
        {
            dlg.EndModal(wxID_CANCEL);
            return;
        }
        if (aEvt.GetKeyCode() == WXK_RETURN || aEvt.GetKeyCode() == WXK_NUMPAD_ENTER)
        {
            dlg.EndModal(wxID_OK);
            return;
        }
        aEvt.Skip();
    });

    footSz->Add(saveAllBtn,  0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));
    footSz->Add(saveNoneBtn, 0, wxALIGN_CENTER_VERTICAL);
    footSz->AddStretchSpacer(1);
    footSz->Add(cancelBtn,   0, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));
    footSz->Add(okBtn,       0, wxALIGN_CENTER_VERTICAL);
    root->Add(footSz, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(14));

    syncSummaryAndFooter();

    dlg.SetSizer(root);
    lixteen::wb::FitAndClampDialogToDisplay(&dlg, wxSize(prefWidthDip, prefHeightDip),
                                            wxSize(540, 260));
    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, dark);
    dlg.Layout();
    dlg.CentreOnParent();

    if (aAutotestCapturePng)
    {
        dlg.Show(true);
        dlg.Refresh(true);
        dlg.Update();
        wxYield();
        (void)lixteen::wb::host_detail::CaptureWindowToPng(&dlg, &dlg, *aAutotestCapturePng);
        dlg.Show(false);
        return wxID_CANCEL;
    }

    return dlg.ShowModal();
}

}  // namespace

bool LIXTEEN_WORKBENCH_HOST::CaptureSaveModifiedDocsDialogPreview(
    const std::filesystem::path& aOutPngPath)
{
    if (!m_managerFrame)
    {
        return false;
    }
    std::vector<ModifiedSaveDocEntry> sampleDocs;
    {
        ModifiedSaveDocEntry e;
        e.frameType        = FRAME_PCB_EDITOR;
        e.category         = "PCB 文档";
        e.name             = "USB_FastCharge_PowerPath_v2.kicad_pcb";
        e.path             = "D:\\work\\USB_FastCharge_PowerPath_v2\\USB_FastCharge_PowerPath_v2.kicad_pcb";
        e.rawPath          = e.path;
        e.projectKey       = "usb_fastcharge";
        e.projectName      = "USB_FastCharge_PowerPath_v2";
        e.projectColorSlot = 0;
        e.isActiveProject  = true;
        e.save             = true;
        sampleDocs.push_back(std::move(e));
    }
    {
        ModifiedSaveDocEntry e;
        e.frameType        = FRAME_SCH;
        e.category         = "原理图文档";
        e.name             = "RV1126B_CoreBoard_42x42.kicad_sch";
        e.path             = "D:\\work\\RV1126B_CoreBoard_42x42\\RV1126B_CoreBoard_42x42.kicad_sch";
        e.rawPath          = e.path;
        e.projectKey       = "rv1126b";
        e.projectName      = "RV1126B_CoreBoard_42x42";
        e.projectColorSlot = 1;
        e.isActiveProject  = false;
        e.isStaged         = true;
        e.save             = true;
        sampleDocs.push_back(std::move(e));
    }
    (void)RunConfirmSaveModifiedDocsDialog(m_managerFrame, sampleDocs, &aOutPngPath);
    std::error_code ec;
    return std::filesystem::exists(aOutPngPath, ec) &&
           std::filesystem::file_size(aOutPngPath, ec) > 4096;
}

bool LIXTEEN_WORKBENCH_HOST::ConfirmSaveModifiedDocumentsBeforeClose()
{
    if (!m_managerFrame)
    {
        return true;
    }

    pruneStaleStagedDocs();

    std::filesystem::path activeProFile;
    std::string           activeProjName = ActiveProjectDisplayName();
    int                   activeSlot     = ActiveProjectColorSlot();
    if (const auto* ap = ActiveWorkspaceProject())
    {
        activeProFile = ap->project_file;
        if (!ap->display_name.empty())
            activeProjName = ap->display_name;
        activeSlot = ap->color_slot;
    }
    else if (m_managerFrame->IsProjectActive())
    {
        activeProFile = std::filesystem::path(m_managerFrame->GetProjectFileName().wc_str());
        if (activeProjName.empty() && !activeProFile.stem().empty())
            activeProjName = PathToUtf8(activeProFile.stem());
    }
    if (activeProjName.empty())
        activeProjName = "当前项目";
    const std::string activeProKey = NormalizeWorkspacePathKey(activeProFile);

    std::vector<ModifiedSaveDocEntry> docs;
    std::unordered_set<std::string>   seenLiveKeys;

    // 1. Live unsaved documents in currently active editors
    for (FRAME_T ft : {FRAME_PCB_EDITOR, FRAME_SCH})
    {
        KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false);
        if (!pl || !pl->HasLoadedProjectDocument())
        {
            continue;
        }
        std::string req = "LIXTEEN_LIST_MODIFIED_DOCS";
        m_managerFrame->Kiway().ExpressMail(ft, MAIL_LIXTEEN_RUN_CHECK, req, m_managerFrame);
        const nlohmann::json resp = nlohmann::json::parse(req, nullptr, false);
        if (resp.is_object() && resp.value("ok", false) &&
            resp.contains("docs") && resp["docs"].is_array())
        {
            for (const auto& d : resp["docs"])
            {
                const std::string rawP = d.value("path", std::string());
                if (rawP.empty())
                    continue;
                const std::string normKey = NormalizeWorkspacePathKey(PathFromUtf8(rawP));
                if (!seenLiveKeys.insert(normKey).second)
                    continue;

                ModifiedSaveDocEntry e;
                e.frameType        = ft;
                e.category         = d.value("category", std::string(ft == FRAME_PCB_EDITOR ? "PCB 文档" : "原理图文档"));
                e.name             = d.value("name", std::string());
                e.rawPath          = rawP;
                e.path             = NormalizeDisplayPathWin(rawP);
                e.projectKey       = !activeProKey.empty() ? activeProKey : activeProjName;
                e.projectName      = activeProjName;
                e.projectColorSlot = activeSlot;
                e.isActiveProject  = true;
                e.isStaged         = false;
                e.save             = true;
                docs.push_back(std::move(e));
            }
        }
    }

    // 2. Background staged unsaved documents across all other workspace (or closed-in-session) projects
    for (const auto& st : m_stagedModifiedDocs)
    {
        const std::string normKey = NormalizeWorkspacePathKey(st.real_path);
        if (normKey.empty() || seenLiveKeys.contains(normKey))
            continue;

        std::string projDisp = st.project_name;
        int         slot     = st.project_color_slot;
        const int   wsIdx    = findWorkspaceProjectIndex(st.project_file);
        if (wsIdx >= 0 && static_cast<size_t>(wsIdx) < m_workspaceProjects.size())
        {
            const auto& ws = m_workspaceProjects[static_cast<size_t>(wsIdx)];
            if (!ws.display_name.empty())
                projDisp = ws.display_name;
            slot = ws.color_slot;
        }
        if (projDisp.empty())
            projDisp = !st.project_file.stem().empty() ? PathToUtf8(st.project_file.stem()) : std::string("工作区项目");

        const std::string pkey = NormalizeWorkspacePathKey(st.project_file);
        const std::string rawP = PathToUtf8(st.real_path);

        ModifiedSaveDocEntry e;
        e.frameType        = st.frame_type;
        e.category         = st.category;
        e.name             = st.name;
        e.rawPath          = rawP;
        e.path             = NormalizeDisplayPathWin(rawP);
        e.projectKey       = !pkey.empty() ? pkey : projDisp;
        e.projectName      = projDisp;
        e.projectColorSlot = slot;
        e.isActiveProject  = (!activeProKey.empty() && pkey == activeProKey);
        e.isStaged         = true;
        e.stagedPath       = st.staged_path;
        e.save             = true;
        docs.push_back(std::move(e));
    }

    if (docs.empty())
    {
        return true;
    }

    if (RunConfirmSaveModifiedDocsDialog(m_managerFrame, docs) != wxID_OK)
    {
        return false;
    }

    // Commit live active-editor decisions first
    bool allCommitted = true;
    for (FRAME_T ft : {FRAME_PCB_EDITOR, FRAME_SCH})
    {
        nlohmann::json savePaths = nlohmann::json::array();
        bool hasDocsForFrame = false;
        for (const auto& d : docs)
        {
            if (d.isStaged || d.frameType != ft) continue;
            hasDocsForFrame = true;
            if (d.save) savePaths.push_back(d.rawPath);
        }
        if (!hasDocsForFrame) continue;

        std::string cmd = "LIXTEEN_COMMIT_CLOSE_SAVE:" +
                          nlohmann::json{{"save_paths", std::move(savePaths)}}.dump();
        m_managerFrame->Kiway().ExpressMail(ft, MAIL_LIXTEEN_RUN_CHECK, cmd, m_managerFrame);
        const nlohmann::json resp = nlohmann::json::parse(cmd, nullptr, false);
        if (!resp.is_object() || !resp.value("ok", false))
        {
            allCommitted = false;
        }
    }

    // Commit or discard background staged documents cleanly
    for (const auto& d : docs)
    {
        const std::filesystem::path realFs = PathFromUtf8(d.rawPath);
        if (!d.isStaged)
        {
            removeStagedDocForRealPath(realFs, true);
            continue;
        }

        if (d.save)
        {
            LixteenStagedModifiedDoc tmp;
            tmp.real_path   = realFs;
            tmp.staged_path = d.stagedPath;
            if (!commitStagedDocToRealPath(tmp))
            {
                allCommitted = false;
            }
        }
        removeStagedDocForRealPath(realFs, true);
    }

    SyncAllPlayerTitles();
    return allCommitted;
}
