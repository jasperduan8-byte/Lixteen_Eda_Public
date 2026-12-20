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


void LIXTEEN_WORKBENCH_HOST::ReloadTrustedSourcesConfig()
{
    (void)lixteen::workspace::LoadTrustedSourcesConfig(m_trustedSources);
}

bool LIXTEEN_WORKBENCH_HOST::SaveAndApplyTrustedSourcesConfig(
    const lixteen::workspace::TrustedSourcesConfig& aCfg,
    std::string*                                    aOutErr)
{
    if (!lixteen::workspace::SaveTrustedSourcesConfig(aCfg, aOutErr))
    {
        return false;
    }
    m_trustedSources = aCfg;
    if (m_toolbar)
    {
        m_toolbar->InvalidateDynamicTooltips();
    }
    RefreshPartsDatabaseWorkspaceScan();
    return true;
}

void LIXTEEN_WORKBENCH_HOST::OpenServerAndGitDialog(int aInitialTab, wxWindow* aParent)
{
    ReloadTrustedSourcesConfig();
    wxWindow* parent = aParent ? aParent : static_cast<wxWindow*>(m_managerFrame);
    LIXTEEN_SERVER_GIT_DIALOG dlg(parent, this, IsDarkWorkbenchTheme(), aInitialTab);
    dlg.ShowModal();
    (void)SaveAndApplyTrustedSourcesConfig(dlg.GetConfig());
    SyncWorkbenchTitle();
    if (m_welcomePanel)
    {
        m_welcomePanel->RefreshWelcomeState();
    }
}

bool LIXTEEN_WORKBENCH_HOST::OpenProjectFromManagedRepo(
    const std::string& aRepoIdOrRemote,
    std::string*       aOutErr,
    wxWindow*          aDialogParent)
{
    using namespace lixteen::workspace;
    ReloadTrustedSourcesConfig();

    ManagedGitRepoEntry* targetRepo = nullptr;
    for (auto& r : m_trustedSources.repos)
    {
        if (r.id == aRepoIdOrRemote || r.remote_url == aRepoIdOrRemote ||
            r.local_dir == aRepoIdOrRemote)
        {
            targetRepo = &r;
            break;
        }
    }
    if (!targetRepo)
    {
        if (aOutErr) *aOutErr = "未在已登记仓库列表中找到指定工程。";
        return false;
    }

    const std::filesystem::path localDir = PathFromUtf8(targetRepo->local_dir);
    std::error_code             ec;
    if (localDir.empty() || !std::filesystem::exists(localDir, ec))
    {
        const GitCommandResult syncRes = CloneOrPullManagedRepo(m_trustedSources, *targetRepo);
        (void)SaveAndApplyTrustedSourcesConfig(m_trustedSources);
        if (!syncRes.ok)
        {
            if (aOutErr) *aOutErr = syncRes.error_message;
            return false;
        }
    }

    const auto discovered = DiscoverProjectsInDirectory(PathFromUtf8(targetRepo->local_dir));
    if (discovered.empty())
    {
        if (aOutErr)
        {
            *aOutErr = "仓库已拉取至本地目录，但未扫描到 .kicad_pro、.PrjPcb 或 .epro 工程文件：\n" +
                       targetRepo->local_dir;
        }
        return false;
    }

    std::vector<std::filesystem::path> kicadPros;
    std::vector<std::filesystem::path> extPros;
    for (const auto& p : discovered)
    {
        const std::string ext = lixteen::util::ToLowerAscii(p.extension().string());
        if (ext == ".kicad_pro") kicadPros.push_back(p);
        else extPros.push_back(p);
    }

    if (!kicadPros.empty())
    {
        std::filesystem::path chosen = kicadPros.front();
        if (kicadPros.size() > 1)
        {
            wxArrayString choices;
            for (const auto& kp : kicadPros)
            {
                const std::filesystem::path rel =
                    kp.lexically_relative(PathFromUtf8(targetRepo->local_dir));
                choices.Add(PathToWx(rel.empty() ? kp : rel));
            }
            wxWindow* parentWnd = aDialogParent ? aDialogParent : static_cast<wxWindow*>(m_managerFrame);
            wxSingleChoiceDialog pick(parentWnd,
                                      Wx("仓库中存在多个 KiCad 工程，请选择要打开的项目："),
                                      Wx("选择工程"),
                                      choices);
            if (pick.ShowModal() != wxID_OK)
            {
                if (aOutErr) *aOutErr = "用户已取消选择工程。";
                return false;
            }
            const int selIdx = pick.GetSelection();
            if (selIdx >= 0 && static_cast<std::size_t>(selIdx) < kicadPros.size())
            {
                chosen = kicadPros[static_cast<std::size_t>(selIdx)];
            }
        }
        if (!SwitchToWorkspaceProject(chosen, true))
        {
            if (aOutErr) *aOutErr = "打开 KiCad 工程失败：" + PathToUtf8(chosen);
            return false;
        }
        RefreshPartsDatabaseWorkspaceScan();
        SyncWorkbenchTitle();
        return true;
    }

    // External CAD project (.PrjPcb / .epro): invoke smart import cleanly from local cache.
    const auto impRes = ImportExternalDesign(extPros.front(), {}, true);
    if (!impRes.ok)
    {
        if (aOutErr)
        {
            *aOutErr = impRes.diagnostics.empty()
                           ? std::string("智能导入外部工程失败。")
                           : (impRes.diagnostics.front().title +
                              (impRes.diagnostics.front().detail.empty()
                                   ? std::string()
                                   : (": " + impRes.diagnostics.front().detail)));
        }
        return false;
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::SyncAndMountTeamLibraries(
    const std::string& aOptionalRepoId,
    std::string*       aOutSummary)
{
    using namespace lixteen::workspace;
    ReloadTrustedSourcesConfig();

    int         reposSynced  = 0;
    int         symMounted   = 0;
    int         fpMounted    = 0;
    int         models3dSeen = 0;
    bool        anyError     = false;
    std::string firstError;

    LIBRARY_MANAGER* mgrPtr = PgmOrNull() ? &Pgm().GetLibraryManager() : nullptr;
    if (mgrPtr)
    {
        mgrPtr->AbortAsyncLoads();
    }

    bool anySymChanged = false;
    bool anyFpChanged  = false;

    for (auto& repo : m_trustedSources.repos)
    {
        if (repo.purpose != RepoPurpose::Library) continue;
        if (!aOptionalRepoId.empty() && repo.id != aOptionalRepoId) continue;

        const GitCommandResult syncRes = CloneOrPullManagedRepo(m_trustedSources, repo);
        if (!syncRes.ok)
        {
            anyError = true;
            if (firstError.empty()) firstError = repo.name + ": " + syncRes.error_message;
            repo.last_status_summary = "同步失败";
            continue;
        }
        ++reposSynced;

        const std::filesystem::path localDir = PathFromUtf8(repo.local_dir);
        const LibraryInventoryScan  inv      = ScanSyncedLibraryDirectory(localDir);
        models3dSeen += static_cast<int>(inv.model3d_dirs.size());

        // Import optional JSON component catalog into unified PartsDatabase if compatible.
        for (const auto& catFile : inv.catalog_files)
        {
            if (lixteen::util::ToLowerAscii(catFile.extension().string()) == ".json")
            {
                int         cnt = 0;
                std::string impErr;
                (void)GetPartsDatabase().ImportCatalogJson(catFile, &cnt, &impErr);
            }
        }

        if (!repo.lib_mount_enabled || !mgrPtr)
        {
            continue;
        }

        auto mountOneTable = [&](LIBRARY_TABLE_TYPE                      aType,
                                 const std::vector<std::filesystem::path>& aItems,
                                 bool                                    aIsSymbol,
                                 int&                                    aOutCount) -> bool
        {
            std::optional<LIBRARY_TABLE*> optTbl = mgrPtr->Table(aType, LIBRARY_TABLE_SCOPE::GLOBAL);
            if (!optTbl || !*optTbl)
            {
                (void)LIBRARY_MANAGER::CreateGlobalTable(aType, false);
                mgrPtr->LoadGlobalTables({aType});
                optTbl = mgrPtr->Table(aType, LIBRARY_TABLE_SCOPE::GLOBAL);
            }
            if (!optTbl || !*optTbl)
            {
                return false;
            }
            LIBRARY_TABLE* tbl = *optTbl;
            bool           changed = false;
            const std::string tagPrefix = "LixteenTeamLib:" + repo.id;

            // Remove stale entries previously mounted from this repo if deleted upstream.
            auto& rows = tbl->Rows();
            const std::size_t oldSz = rows.size();
            rows.erase(std::remove_if(rows.begin(), rows.end(),
                                      [&](const LIBRARY_TABLE_ROW& row)
                                      {
                                          const std::string desc = SafeUtf8(row.Description());
                                          if (!desc.starts_with(tagPrefix)) return false;
                                          const std::filesystem::path p =
                                              PathFromUtf8(SafeUtf8(mgrPtr->GetFullURI(&row, true)));
                                          std::error_code ec;
                                          return !std::filesystem::exists(p, ec);
                                      }),
                       rows.end());
            if (rows.size() != oldSz)
            {
                changed = true;
            }

            std::set<std::string> usedNicks;
            for (const auto& r : rows)
            {
                usedNicks.insert(SafeUtf8(r.Nickname()));
            }

            for (const auto& itemPath : aItems)
            {
                const std::string uriUtf8 = PathToUtf8(itemPath);
                const wxString    wxUri   = Wx(uriUtf8);
                if (auto existing = mgrPtr->FindRowByURI(aType, wxUri, LIBRARY_TABLE_SCOPE::GLOBAL))
                {
                    if (*existing && (*existing)->Disabled())
                    {
                        (*existing)->SetDisabled(false);
                        changed = true;
                    }
                    ++aOutCount;
                    continue;
                }

                const std::string baseNick = SuggestTeamLibraryNickname(repo, itemPath, aIsSymbol);
                std::string       nick     = baseNick;
                int               suffix   = 2;
                while (usedNicks.count(nick) != 0)
                {
                    nick = baseNick + "_" + std::to_string(suffix++);
                }
                usedNicks.insert(nick);

                LIBRARY_TABLE_ROW& newRow = tbl->InsertRow();
                newRow.SetNickname(Wx(nick));
                newRow.SetType(wxS("KiCad"));
                newRow.SetURI(wxUri);
                newRow.SetDisabled(false);
                newRow.SetScope(LIBRARY_TABLE_SCOPE::GLOBAL);
                newRow.SetDescription(Wx(tagPrefix + " | " + repo.name));
                newRow.SetOk();
                changed = true;
                ++aOutCount;
            }

            if (changed)
            {
                (void)tbl->Save();
            }
            return changed;
        };

        if (mountOneTable(LIBRARY_TABLE_TYPE::SYMBOL, inv.symbol_libs, true, symMounted))
        {
            anySymChanged = true;
        }
        if (mountOneTable(LIBRARY_TABLE_TYPE::FOOTPRINT, inv.footprint_dirs, false, fpMounted))
        {
            anyFpChanged = true;
        }
    }

    if (mgrPtr && (anySymChanged || anyFpChanged))
    {
        mgrPtr->LoadGlobalTables({LIBRARY_TABLE_TYPE::SYMBOL, LIBRARY_TABLE_TYPE::FOOTPRINT});
        mgrPtr->ReloadTables(LIBRARY_TABLE_SCOPE::GLOBAL,
                             {LIBRARY_TABLE_TYPE::SYMBOL, LIBRARY_TABLE_TYPE::FOOTPRINT});
    }

    (void)SaveAndApplyTrustedSourcesConfig(m_trustedSources);

    if (aOutSummary)
    {
        if (reposSynced == 0 && !anyError)
        {
            *aOutSummary = "当前未配置需要同步的团队封装/符号库。";
        }
        else if (anyError && reposSynced == 0)
        {
            *aOutSummary = firstError;
        }
        else
        {
            *aOutSummary = "已同步 " + std::to_string(reposSynced) + " 个团队库源，挂载 " +
                           std::to_string(symMounted) + " 个符号库、" +
                           std::to_string(fpMounted) + " 个封装库（3D 模型目录 " +
                           std::to_string(models3dSeen) + " 个）" +
                           (anyError ? ("；部分失败: " + firstError) : "");
        }
    }
    return !anyError;
}

bool LIXTEEN_WORKBENCH_HOST::UnmountTeamLibraryRepo(const std::string& aRepoId, std::string* aOutErr)
{
    if (!PgmOrNull() || aRepoId.empty())
    {
        return true;
    }
    LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
    mgr.AbortAsyncLoads();
    const std::string tagPrefix = "LixteenTeamLib:" + aRepoId;

    auto pruneTable = [&](LIBRARY_TABLE_TYPE aType) -> bool
    {
        std::optional<LIBRARY_TABLE*> optTbl = mgr.Table(aType, LIBRARY_TABLE_SCOPE::GLOBAL);
        if (!optTbl || !*optTbl) return false;
        LIBRARY_TABLE* tbl  = *optTbl;
        auto&          rows = tbl->Rows();
        const auto     old  = rows.size();
        rows.erase(std::remove_if(rows.begin(), rows.end(),
                                  [&](const LIBRARY_TABLE_ROW& row)
                                  {
                                      return SafeUtf8(row.Description()).starts_with(tagPrefix);
                                  }),
                   rows.end());
        if (rows.size() != old)
        {
            (void)tbl->Save();
            return true;
        }
        return false;
    };

    const bool symChanged = pruneTable(LIBRARY_TABLE_TYPE::SYMBOL);
    const bool fpChanged  = pruneTable(LIBRARY_TABLE_TYPE::FOOTPRINT);
    if (symChanged || fpChanged)
    {
        mgr.LoadGlobalTables({LIBRARY_TABLE_TYPE::SYMBOL, LIBRARY_TABLE_TYPE::FOOTPRINT});
        mgr.ReloadTables(LIBRARY_TABLE_SCOPE::GLOBAL,
                             {LIBRARY_TABLE_TYPE::SYMBOL, LIBRARY_TABLE_TYPE::FOOTPRINT});
    }
    RefreshPartsDatabaseWorkspaceScan();
    if (aOutErr) aOutErr->clear();
    return true;
}

std::optional<lixteen::workspace::ManagedGitRepoEntry>
LIXTEEN_WORKBENCH_HOST::FindManagedRepoForActiveProject() const
{
    using namespace lixteen::workspace;
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return std::nullopt;
    }
    const std::filesystem::path projFile(m_managerFrame->GetProjectFileName().wc_str());
    const std::filesystem::path projDir = projFile.parent_path();

    for (const auto& r : m_trustedSources.repos)
    {
        if (r.local_dir.empty()) continue;
        if (IsPathWithinDir(projFile, PathFromUtf8(r.local_dir)))
        {
            return r;
        }
    }

    // Fallback: detect local Git repo root directly for already-cloned local projects.
    std::error_code       ec;
    std::filesystem::path cur = projDir;
    for (int up = 0; up < 4 && !cur.empty(); ++up)
    {
        if (std::filesystem::exists(cur / ".git", ec))
        {
            ManagedGitRepoEntry entry;
            entry.name      = PathToUtf8(cur.filename());
            entry.purpose   = RepoPurpose::Project;
            entry.local_dir = PathToUtf8(cur);
            const GitCommandResult st = InspectGitWorkingTree(cur);
            if (st.ok)
            {
                entry.remote_url  = st.remote_origin_url;
                entry.last_branch = st.current_branch;
                entry.last_commit = st.head_commit;
            }
            return entry;
        }
        const std::filesystem::path parent = cur.parent_path();
        if (parent == cur) break;
        cur = parent;
    }
    return std::nullopt;
}

bool LIXTEEN_WORKBENCH_HOST::PullActiveProjectFromGit(
    std::string* aOutSummary,
    wxWindow*    aDialogParent)
{
    using namespace lixteen::workspace;
    auto optRepo = FindManagedRepoForActiveProject();
    if (!optRepo)
    {
        if (aOutSummary) *aOutSummary = "当前打开的工程未绑定 Git 仓库或服务器工作区。";
        return false;
    }

    ManagedGitRepoEntry repo = *optRepo;
    GitCommandResult    res;
    if (repo.remote_url.empty())
    {
        // Local git repo without registered remote_url: inspect status or run pull directly in local_dir
        repo.remote_url = repo.local_dir;
    }
    res = CloneOrPullManagedRepo(m_trustedSources, repo);
    for (auto& stored : m_trustedSources.repos)
    {
        if (stored.id == repo.id)
        {
            stored = repo;
            (void)SaveAndApplyTrustedSourcesConfig(m_trustedSources);
            break;
        }
    }
    if (!res.ok)
    {
        if (aOutSummary) *aOutSummary = res.error_message;
        return false;
    }

    if (m_managerFrame && m_managerFrame->IsProjectActive())
    {
        const std::filesystem::path activePro(m_managerFrame->GetProjectFileName().wc_str());
        (void)m_managerFrame->LoadProject(wxFileName(PathToWx(activePro)));
        m_managerFrame->SuppressOpenSavedWindows();
        SyncWorkbenchTitle();
    }
    (void)aDialogParent;
    if (aOutSummary)
    {
        *aOutSummary = "拉取成功 (" +
                       (repo.last_commit.empty() ? std::string("已更新") : repo.last_commit) + ")";
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::CommitAndPushActiveProjectToGit(
    const std::string& aCommitMessage,
    std::string*       aOutSummary,
    wxWindow*          aDialogParent)
{
    using namespace lixteen::workspace;
    auto optRepo = FindManagedRepoForActiveProject();
    if (!optRepo)
    {
        if (aOutSummary) *aOutSummary = "当前打开的工程未位于 Git 仓库中。";
        return false;
    }
    (void)aDialogParent;
    ManagedGitRepoEntry    repo = *optRepo;
    const GitCommandResult res =
        CommitAndPushManagedRepo(m_trustedSources, repo, aCommitMessage, true);
    for (auto& stored : m_trustedSources.repos)
    {
        if (stored.id == repo.id)
        {
            stored = repo;
            (void)SaveAndApplyTrustedSourcesConfig(m_trustedSources);
            break;
        }
    }
    if (!res.ok)
    {
        if (aOutSummary) *aOutSummary = res.error_message;
        return false;
    }
    if (aOutSummary) *aOutSummary = "Commit & Push 成功：" + repo.last_status_summary;
    return true;
}

void LIXTEEN_WORKBENCH_HOST::PromptQuickActiveProjectGitPull()
{
    std::string summary;
    const bool  ok = PullActiveProjectFromGit(&summary, m_managerFrame);
    LixteenShowMessageBox(Wx(summary),
                 Wx(ok ? "Git 拉取完成" : "Git 拉取失败"),
                 wxOK | (ok ? wxICON_INFORMATION : wxICON_ERROR),
                 m_managerFrame);
}

void LIXTEEN_WORKBENCH_HOST::PromptQuickActiveProjectGitPush()
{
    const auto optRepo = FindManagedRepoForActiveProject();
    if (!optRepo)
    {
        OpenServerAndGitDialog(0);
        return;
    }
    const auto st = lixteen::workspace::InspectGitWorkingTree(PathFromUtf8(optRepo->local_dir));
    std::string info = "工作区: " + optRepo->local_dir;
    if (!st.current_branch.empty()) info += "\n当前分支: " + st.current_branch;
    info += "\n变更文件数: " + std::to_string(st.changed_files.size());

    wxTextEntryDialog ask(m_managerFrame,
                          Wx(info + "\n\n请输入提交说明 (Commit Message)："),
                          Wx("Git 提交并推送 (Commit & Push)"));
    if (ask.ShowModal() != wxID_OK)
    {
        return;
    }
    std::string summary;
    const bool  ok = CommitAndPushActiveProjectToGit(SafeUtf8(ask.GetValue()), &summary, m_managerFrame);
    LixteenShowMessageBox(Wx(summary),
                 Wx(ok ? "Git 推送完成" : "Git 推送失败"),
                 wxOK | (ok ? wxICON_INFORMATION : wxICON_ERROR),
                 m_managerFrame);
}
