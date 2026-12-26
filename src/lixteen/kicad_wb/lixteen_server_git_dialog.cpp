#include "kicad_wb/lixteen_server_git_dialog.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/util/str.h"

#include <wx/dirdlg.h>
#include <wx/filedlg.h>
#include <wx/listbox.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>

namespace
{

using namespace lixteen::wb;
using namespace lixteen::workspace;

std::string InferRepoNameFromUrl(std::string_view remote)
{
    std::string s = lixteen::util::TrimAscii(remote);
    while (!s.empty() && (s.back() == '/' || s.back() == '\\'))
    {
        s.pop_back();
    }
    if (lixteen::util::EndsWithInsensitiveAscii(s, ".git"))
    {
        s.resize(s.size() - 4);
    }
    const std::size_t slash = s.find_last_of("/\\:");
    std::string stem = (slash == std::string::npos) ? s : s.substr(slash + 1);
    return stem.empty() ? std::string("repo") : stem;
}

std::string DeriveServerOriginFromRepoUrl(std::string_view remote, ServerKind& out_kind)
{
    const std::string s   = lixteen::util::TrimAscii(remote);
    const std::string low = lixteen::util::ToLowerAscii(s);
    if (low.starts_with("http://") || low.starts_with("https://"))
    {
        out_kind = ServerKind::GitHttp;
        const std::size_t authStart = s.find("://") + 3;
        const std::size_t slash     = s.find_first_of("/?#", authStart);
        return (slash == std::string::npos) ? s : s.substr(0, slash);
    }
    if (low.starts_with("ssh://") ||
        (s.find('@') != std::string::npos && s.find(':') != std::string::npos &&
         s.find("://") == std::string::npos))
    {
        out_kind = ServerKind::GitSsh;
        const std::size_t colon = low.starts_with("ssh://")
                                      ? s.find('/', 6)
                                      : s.find(':');
        return (colon == std::string::npos) ? s : s.substr(0, colon);
    }
    if (IsNetworkOrUncPathSpec(s))
    {
        out_kind = ServerKind::SmbShare;
        // Extract \\server\share root
        const std::size_t p1 = s.find_first_of("/\\", 2);
        if (p1 != std::string::npos)
        {
            const std::size_t p2 = s.find_first_of("/\\", p1 + 1);
            return (p2 == std::string::npos) ? s : s.substr(0, p2);
        }
        return s;
    }
    return {};
}

void SyncTogglePill(
    MacToolbarButton* aBtn,
    bool              aOn,
    const char*       aOnText,
    const char*       aOffText)
{
    if (!aBtn) return;
    aBtn->SetVariant(aOn ? MacButtonVariant::TintedAccent : MacButtonVariant::QuickChip);
    aBtn->SetStatusDot(true, aOn);
    aBtn->SetLabel(Wx(aOn ? aOnText : aOffText));
}

LixteenMenuEntry MakeAction(std::string_view aLabel, std::function<void()> aFn)
{
    LixteenMenuEntry entry;
    entry.kind   = LixteenMenuEntry::Kind::Action;
    entry.label  = Wx(aLabel);
    entry.action = std::move(aFn);
    return entry;
}

}  // namespace

LIXTEEN_SERVER_GIT_DIALOG::LIXTEEN_SERVER_GIT_DIALOG(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    bool                    aDarkTheme,
    int                     aInitialTab) :
    wxDialog(aParent,
             wxID_ANY,
             Wx("本地服务器与 Git 仓库中心"),
             wxDefaultPosition,
             wxDefaultSize,
             wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX),
    m_host(aHost),
    m_darkTheme(aDarkTheme),
    m_activeTab(std::clamp(aInitialTab, 0, 2))
{
    SetName(wxS("LixteenCustomStyledDialog"));
    SetSize(FromDIP(wxSize(920, 620)));
    SetMinSize(FromDIP(wxSize(780, 520)));
    (void)LoadTrustedSourcesConfig(m_config);

    auto* rootSz = new wxBoxSizer(wxVERTICAL);

    // ---- Header bar ----
    m_headerPanel = new wxPanel(this, wxID_ANY);
    auto* hdrSz = new wxBoxSizer(wxVERTICAL);

    auto* titleRow = new wxBoxSizer(wxHORIZONTAL);
    m_titleLbl     = new wxStaticText(m_headerPanel, wxID_ANY, Wx("本地服务器与 Git 仓库协同中心"));
    LixteenSetWindowFontRole(m_titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
    titleRow->Add(m_titleLbl, 1, wxALIGN_CENTER_VERTICAL);

    m_gitReadyPill = new MacStatusBadge(
        m_headerPanel,
        Wx("正在检测 Git 环境..."),
        MacBadgeTone::Neutral,
        true);
    m_badges.push_back(m_gitReadyPill);
    titleRow->Add(m_gitReadyPill, 0, wxALIGN_CENTER_VERTICAL);
    {
        wxWeakRef<LIXTEEN_SERVER_GIT_DIALOG> selfRef(this);
        std::thread([selfRef]()
        {
            std::filesystem::path gitExe;
            std::string           gitVer;
            const bool            gitOk = DetectGitExecutable(gitExe, &gitVer);
            if (!wxTheApp) return;
            wxTheApp->CallAfter([selfRef, gitOk, gitVer]()
            {
                if (!selfRef || selfRef->IsBeingDeleted() || !selfRef->m_gitReadyPill) return;
                selfRef->m_gitReadyPill->SetBadge(
                    Wx(gitOk ? (gitVer.empty() ? "Git 已就绪" : gitVer)
#ifdef __WXMSW__
                             : "未检测到 git.exe（仅支持 SMB/HTTP）"),
#else
                             : "未检测到 git（仅支持共享目录/HTTP）"),
#endif
                    gitOk ? MacBadgeTone::Success : MacBadgeTone::Warning,
                    true);
                if (selfRef->m_headerPanel) selfRef->m_headerPanel->Layout();
            });
        }).detach();
    }
    hdrSz->Add(titleRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    m_gitEnvBadge = new wxStaticText(
        m_headerPanel,
        wxID_ANY,
#ifdef __WXMSW__
        Wx("支持从企业内部 Gitea/GitLab、SSH、NAS/SMB 共享目录打开工程与同步团队库；密码与 PAT 令牌仅通过 Windows 凭据管理器加密存储。"));
#elif defined(__WXOSX__)
        Wx("支持从企业内部 Gitea/GitLab、SSH、NAS/SMB 共享目录打开工程与同步团队库；密码与 PAT 令牌仅通过 macOS 钥匙串加密存储。"));
#else
        Wx("支持从企业内部 Gitea/GitLab、SSH、NAS/SMB 共享目录打开工程与同步团队库；密码与 PAT 令牌仅通过本机安全凭据库加密存储。"));
#endif
    hdrSz->Add(m_gitEnvBadge, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    m_tabBar = new MacSegmentedControl(
        m_headerPanel,
        wxID_ANY,
        {
            {MacIconId::OpenFolder, Wx("服务器 / Git 工程"), {}},
            {MacIconId::PartsDb, Wx("团队封装与符号库同步"), {}},
            {MacIconId::SettingsGear, Wx("可信服务器与安全白名单"), {}},
        });
    m_tabBar->SetOnChanged([this](int idx) { switchTab(idx); });
    hdrSz->Add(m_tabBar, 0, wxALIGN_LEFT | wxALL, FromDIP(12));
    m_headerPanel->SetSizer(hdrSz);
    rootSz->Add(m_headerPanel, 0, wxEXPAND);

    // ---- Pages Host ----
    m_pagesHost  = new wxPanel(this, wxID_ANY);
    auto* pagesSz = new wxBoxSizer(wxVERTICAL);

    auto addFormLabel = [&](wxWindow* parent, wxSizer* sizer, const char* txt)
    {
        auto* lbl = new wxStaticText(parent, wxID_ANY, Wx(txt));
        sizer->Add(lbl, 0, wxTOP | wxBOTTOM, FromDIP(3));
        return lbl;
    };
    auto addInput = [&](wxWindow* parent, wxSizer* sizer, const char* hint, long style = 0)
    {
        auto* tc = new wxTextCtrl(parent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, style);
        if (hint && *hint)
        {
            tc->SetHint(Wx(hint));
        }
        sizer->Add(tc, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
        return tc;
    };
    auto makeBtn = [&](wxWindow* parent, const char* label, MacIconId icon, MacButtonVariant var, std::function<void()> cb)
    {
        auto* b = new MacToolbarButton(parent, wxID_ANY, Wx(label), icon, var);
        b->SetUseParentBg(true);
        b->SetMinHeightDip(28);
        b->Bind(wxEVT_BUTTON, [fn = std::move(cb)](wxCommandEvent&) { fn(); });
        m_buttons.push_back(b);
        return b;
    };

    // ==================== TAB 0: Projects ====================
    m_projPage = new wxPanel(m_pagesHost, wxID_ANY);
    {
        auto* rowSz = new wxBoxSizer(wxHORIZONTAL);
        auto* leftCol = new wxBoxSizer(wxVERTICAL);
        leftCol->Add(new wxStaticText(m_projPage, wxID_ANY, Wx("已登记的远程 / Git 工程")), 0, wxBOTTOM, FromDIP(4));
        m_projList = new wxListBox(m_projPage, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(260), -1));
        m_projList->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&)
        {
            const int sel = m_projList->GetSelection();
            if (sel >= 0 && static_cast<std::size_t>(sel) < m_projRepoIndices.size())
            {
                loadProjectForm(m_projRepoIndices[static_cast<std::size_t>(sel)]);
            }
        });
        leftCol->Add(m_projList, 1, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* leftAct = new wxBoxSizer(wxHORIZONTAL);
        leftAct->Add(makeBtn(m_projPage, "新增空行", MacIconId::NewProject, MacButtonVariant::Capsule,
                             [this]() { loadProjectForm(-1); }),
                     1, wxRIGHT, FromDIP(6));
        leftAct->Add(makeBtn(m_projPage, "移除项", MacIconId::DeleteEraser, MacButtonVariant::DangerSoft,
                             [this]() { deleteSelectedProject(false); }),
                     1);
        leftCol->Add(leftAct, 0, wxEXPAND);
        rowSz->Add(leftCol, 0, wxEXPAND | wxALL, FromDIP(12));

        m_projFormCard = new MacCardPanel(m_projPage);
        m_cards.push_back(m_projFormCard);
        auto* formSz = new wxBoxSizer(wxVERTICAL);

        auto* topSrvRow = new wxBoxSizer(wxHORIZONTAL);
        m_projSrvPickBtn = makeBtn(m_projFormCard, "关联可信服务器: (自动匹配)", MacIconId::SettingsGear,
                                   MacButtonVariant::QuickChip, [this]() { pickProjectServerMenu(); });
        m_projSrvPickBtn->SetHasDropdown(true);
        topSrvRow->Add(m_projSrvPickBtn, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP(8));
        m_projAiToggleBtn = makeBtn(m_projFormCard, "允许 AI 读取目录: 开启", MacIconId::AiSparkles,
                                    MacButtonVariant::TintedAccent, [this]()
                                    {
                                        m_projAiAllow = !m_projAiAllow;
                                        SyncTogglePill(m_projAiToggleBtn, m_projAiAllow,
                                                       "允许 AI 读取目录: 开启",
                                                       "允许 AI 读取目录: 关闭");
                                    });
        topSrvRow->Add(m_projAiToggleBtn, 0, wxALIGN_CENTER_VERTICAL);
        formSz->Add(topSrvRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        addFormLabel(m_projFormCard, formSz, "工程仓库地址 / 共享目录 (Git URL / ssh:// / \\\\server\\share)");
        auto* urlRow = new wxBoxSizer(wxHORIZONTAL);
        m_projRemoteEdit = new wxTextCtrl(m_projFormCard, wxID_ANY);
        m_projRemoteEdit->SetHint(Wx("例如 https://git.corp.local/hw/mainboard.git 或 \\\\nas\\hw\\board1"));
        urlRow->Add(m_projRemoteEdit, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        urlRow->Add(makeBtn(m_projFormCard, "浏览目录", MacIconId::OpenFolder, MacButtonVariant::Capsule, [this]()
        {
            wxDirDialog dlg(this, Wx("选择局域网共享或本地 Git 工程目录"));
            if (dlg.ShowModal() == wxID_OK)
            {
                m_projRemoteEdit->SetValue(dlg.GetPath());
            }
        }), 0, wxALIGN_CENTER_VERTICAL);
        formSz->Add(urlRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        addFormLabel(m_projFormCard, formSz, "显示名称与默认分支（留空按远程默认分支）");
        auto* nbRow = new wxBoxSizer(wxHORIZONTAL);
        m_projNameEdit = new wxTextCtrl(m_projFormCard, wxID_ANY);
        m_projNameEdit->SetHint(Wx("工程名称（留空自动识别）"));
        m_projBranchEdit = new wxTextCtrl(m_projFormCard, wxID_ANY);
        m_projBranchEdit->SetHint(Wx("分支（如 main）"));
        nbRow->Add(m_projNameEdit, 2, wxRIGHT, FromDIP(6));
        nbRow->Add(m_projBranchEdit, 1);
        formSz->Add(nbRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        addFormLabel(m_projFormCard, formSz, "托管本地缓存工作区目录");
        auto* cacheRow = new wxBoxSizer(wxHORIZONTAL);
        m_projCacheEdit = new wxTextCtrl(m_projFormCard, wxID_ANY);
#ifdef __WXMSW__
        m_projCacheEdit->SetHint(Wx("留空自动托管到 %LOCALAPPDATA%\\LixteenEDA\\ServerCache\\Projects"));
#elif defined(__WXOSX__)
        m_projCacheEdit->SetHint(Wx("留空自动托管到 ~/Library/Caches/LixteenEDA/ServerCache/Projects"));
#else
        m_projCacheEdit->SetHint(Wx("留空自动托管到 ~/.cache/LixteenEDA/ServerCache/Projects"));
#endif
        cacheRow->Add(m_projCacheEdit, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        cacheRow->Add(makeBtn(m_projFormCard, "选择...", MacIconId::OpenFolder, MacButtonVariant::Capsule, [this]()
        {
            wxDirDialog dlg(this, Wx("选择本地工作区缓存位置"));
            if (dlg.ShowModal() == wxID_OK) m_projCacheEdit->SetValue(dlg.GetPath());
        }), 0, wxALIGN_CENTER_VERTICAL);
        formSz->Add(cacheRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        m_projGitStateLbl = new wxStaticText(m_projFormCard, wxID_ANY, Wx("状态：未同步"));
        formSz->Add(m_projGitStateLbl, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));

        auto* actRow1 = new wxBoxSizer(wxHORIZONTAL);
        actRow1->Add(makeBtn(m_projFormCard, "克隆/拉取并打开工程", MacIconId::OpenFolder, MacButtonVariant::PrimaryAccent,
                             [this]() { clonePullAndOpenSelectedProject(); }),
                     0, wxRIGHT, FromDIP(6));
        actRow1->Add(makeBtn(m_projFormCard, "仅 Pull 拉取更新", MacIconId::Refresh, MacButtonVariant::TintedAccent,
                             [this]() { pullSelectedProject(); }),
                     0, wxRIGHT, FromDIP(6));
        actRow1->Add(makeBtn(m_projFormCard, "保存列表项", MacIconId::Save, MacButtonVariant::Capsule,
                             [this]() { addOrUpdateProjectFromForm(); }),
                     0);
        formSz->Add(actRow1, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(8));

        addFormLabel(m_projFormCard, formSz, "提交并推送回服务器 (Git Commit & Push)");
        auto* pushRow = new wxBoxSizer(wxHORIZONTAL);
        m_projCommitEdit = new wxTextCtrl(m_projFormCard, wxID_ANY);
        m_projCommitEdit->SetHint(Wx("输入提交说明（例如：更新电源布局与 BOM 封装）"));
        pushRow->Add(m_projCommitEdit, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        pushRow->Add(makeBtn(m_projFormCard, "Commit & Push", MacIconId::SyncEco, MacButtonVariant::TintedAccent,
                             [this]() { commitPushSelectedProject(); }),
                     0, wxALIGN_CENTER_VERTICAL);
        formSz->Add(pushRow, 0, wxEXPAND);

        auto* cardWrap = new wxBoxSizer(wxVERTICAL);
        cardWrap->Add(formSz, 1, wxEXPAND | wxALL, FromDIP(14));
        m_projFormCard->SetSizer(cardWrap);
        rowSz->Add(m_projFormCard, 1, wxEXPAND | wxTOP | wxRIGHT | wxBOTTOM, FromDIP(12));
        m_projPage->SetSizer(rowSz);
    }

    // ==================== TAB 1: Team Libraries ====================
    m_libPage = new wxPanel(m_pagesHost, wxID_ANY);
    {
        auto* rowSz = new wxBoxSizer(wxHORIZONTAL);
        auto* leftCol = new wxBoxSizer(wxVERTICAL);
        leftCol->Add(new wxStaticText(m_libPage, wxID_ANY, Wx("团队封装 / 符号 / 3D 库源")), 0, wxBOTTOM, FromDIP(4));
        m_libList = new wxListBox(m_libPage, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(260), -1));
        m_libList->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&)
        {
            const int sel = m_libList->GetSelection();
            if (sel >= 0 && static_cast<std::size_t>(sel) < m_libRepoIndices.size())
            {
                loadLibraryForm(m_libRepoIndices[static_cast<std::size_t>(sel)]);
            }
        });
        leftCol->Add(m_libList, 1, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* leftAct = new wxBoxSizer(wxHORIZONTAL);
        leftAct->Add(makeBtn(m_libPage, "新增库源", MacIconId::PartsDb, MacButtonVariant::Capsule,
                             [this]() { loadLibraryForm(-1); }),
                     1, wxRIGHT, FromDIP(6));
        leftAct->Add(makeBtn(m_libPage, "卸载并移除", MacIconId::DeleteEraser, MacButtonVariant::DangerSoft,
                             [this]() { deleteSelectedLibrary(false); }),
                     1);
        leftCol->Add(leftAct, 0, wxEXPAND);
        rowSz->Add(leftCol, 0, wxEXPAND | wxALL, FromDIP(12));

        m_libFormCard = new MacCardPanel(m_libPage);
        m_cards.push_back(m_libFormCard);
        auto* formSz = new wxBoxSizer(wxVERTICAL);

        auto* topRow = new wxBoxSizer(wxHORIZONTAL);
        m_libSrvPickBtn = makeBtn(m_libFormCard, "关联可信服务器: (自动匹配)", MacIconId::SettingsGear,
                                  MacButtonVariant::QuickChip, [this]() { pickLibraryServerMenu(); });
        m_libSrvPickBtn->SetHasDropdown(true);
        topRow->Add(m_libSrvPickBtn, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP(6));

        m_libMountToggle = makeBtn(m_libFormCard, "自动挂载到 KiCad 全局库表: 开启", MacIconId::LayersStack,
                                   MacButtonVariant::TintedAccent, [this]()
                                   {
                                       m_libMountEnabled = !m_libMountEnabled;
                                       SyncTogglePill(m_libMountToggle, m_libMountEnabled,
                                                      "自动挂载到 KiCad 全局库表: 开启",
                                                      "自动挂载到 KiCad 全局库表: 关闭");
                                   });
        topRow->Add(m_libMountToggle, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP(6));

        m_libAiToggle = makeBtn(m_libFormCard, "允许 AI 读取库文档: 开启", MacIconId::AiSparkles,
                                MacButtonVariant::TintedAccent, [this]()
                                {
                                    m_libAiAllow = !m_libAiAllow;
                                    SyncTogglePill(m_libAiToggle, m_libAiAllow,
                                                   "允许 AI 读取库文档: 开启",
                                                   "允许 AI 读取库文档: 关闭");
                                });
        topRow->Add(m_libAiToggle, 0, wxALIGN_CENTER_VERTICAL);
        formSz->Add(topRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        addFormLabel(m_libFormCard, formSz, "封装库 Git 地址或共享目录（支持 *.kicad_sym / *.pretty / *.3dshapes / JSON 物料库）");
        auto* urlRow = new wxBoxSizer(wxHORIZONTAL);
        m_libRemoteEdit = new wxTextCtrl(m_libFormCard, wxID_ANY);
        m_libRemoteEdit->SetHint(Wx("例如 https://git.corp.local/hw/corp-kicad-libs.git 或 \\\\nas\\eda\\libs"));
        urlRow->Add(m_libRemoteEdit, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        urlRow->Add(makeBtn(m_libFormCard, "浏览共享目录", MacIconId::OpenFolder, MacButtonVariant::Capsule, [this]()
        {
            wxDirDialog dlg(this, Wx("选择局域网共享封装库目录"));
            if (dlg.ShowModal() == wxID_OK) m_libRemoteEdit->SetValue(dlg.GetPath());
        }), 0, wxALIGN_CENTER_VERTICAL);
        formSz->Add(urlRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        addFormLabel(m_libFormCard, formSz, "库显示名称 / 命名空间前缀 / 分支");
        auto* metaRow = new wxBoxSizer(wxHORIZONTAL);
        m_libNameEdit   = new wxTextCtrl(m_libFormCard, wxID_ANY);
        m_libNsEdit     = new wxTextCtrl(m_libFormCard, wxID_ANY);
        m_libBranchEdit = new wxTextCtrl(m_libFormCard, wxID_ANY);
        m_libNameEdit->SetHint(Wx("显示名称（如 公司标准库）"));
        m_libNsEdit->SetHint(Wx("库昵称前缀（如 CORP）"));
        m_libBranchEdit->SetHint(Wx("分支（可选）"));
        metaRow->Add(m_libNameEdit, 2, wxRIGHT, FromDIP(6));
        metaRow->Add(m_libNsEdit, 1, wxRIGHT, FromDIP(6));
        metaRow->Add(m_libBranchEdit, 1);
        formSz->Add(metaRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        addFormLabel(m_libFormCard, formSz, "本地缓存目录");
#ifdef __WXMSW__
        m_libCacheEdit = addInput(m_libFormCard, formSz, "留空自动缓存到 %LOCALAPPDATA%\\LixteenEDA\\ServerCache\\Libraries");
#elif defined(__WXOSX__)
        m_libCacheEdit = addInput(m_libFormCard, formSz, "留空自动缓存到 ~/Library/Caches/LixteenEDA/ServerCache/Libraries");
#else
        m_libCacheEdit = addInput(m_libFormCard, formSz, "留空自动缓存到 ~/.cache/LixteenEDA/ServerCache/Libraries");
#endif

        m_libMountInfoLbl = new wxStaticText(m_libFormCard, wxID_ANY, Wx("挂载详情：尚未扫描"));
        formSz->Add(m_libMountInfoLbl, 1, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

        auto* libActRow = new wxBoxSizer(wxHORIZONTAL);
        libActRow->Add(makeBtn(m_libFormCard, "拉取并挂载当前库", MacIconId::Refresh, MacButtonVariant::PrimaryAccent,
                               [this]() { syncAndMountSelectedLibrary(); }),
                       0, wxRIGHT, FromDIP(6));
        libActRow->Add(makeBtn(m_libFormCard, "一键同步全部团队库", MacIconId::SyncEco, MacButtonVariant::TintedAccent,
                               [this]() { syncAllTeamLibraries(); }),
                       0, wxRIGHT, FromDIP(6));
        libActRow->Add(makeBtn(m_libFormCard, "保存库配置", MacIconId::Save, MacButtonVariant::Capsule,
                               [this]() { addOrUpdateLibraryFromForm(); }),
                       0);
        formSz->Add(libActRow, 0, wxEXPAND);

        auto* cardWrap = new wxBoxSizer(wxVERTICAL);
        cardWrap->Add(formSz, 1, wxEXPAND | wxALL, FromDIP(14));
        m_libFormCard->SetSizer(cardWrap);
        rowSz->Add(m_libFormCard, 1, wxEXPAND | wxTOP | wxRIGHT | wxBOTTOM, FromDIP(12));
        m_libPage->SetSizer(rowSz);
    }

    // ==================== TAB 2: Trusted Servers & AI Allowlist ====================
    m_srvPage = new wxPanel(m_pagesHost, wxID_ANY);
    {
        auto* rowSz = new wxBoxSizer(wxHORIZONTAL);
        auto* leftCol = new wxBoxSizer(wxVERTICAL);
        leftCol->Add(new wxStaticText(m_srvPage, wxID_ANY, Wx("可信服务器 / 共享白名单")), 0, wxBOTTOM, FromDIP(4));
        m_srvList = new wxListBox(m_srvPage, wxID_ANY, wxDefaultPosition, wxSize(FromDIP(260), -1));
        m_srvList->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&)
        {
            loadServerForm(m_srvList->GetSelection());
        });
        leftCol->Add(m_srvList, 1, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* leftAct = new wxBoxSizer(wxHORIZONTAL);
        leftAct->Add(makeBtn(m_srvPage, "新增服务器", MacIconId::NewProject, MacButtonVariant::Capsule,
                             [this]() { loadServerForm(-1); }),
                     1, wxRIGHT, FromDIP(6));
        leftAct->Add(makeBtn(m_srvPage, "删除", MacIconId::DeleteEraser, MacButtonVariant::DangerSoft,
                             [this]() { deleteSelectedServer(); }),
                     1);
        leftCol->Add(leftAct, 0, wxEXPAND);
        rowSz->Add(leftCol, 0, wxEXPAND | wxALL, FromDIP(12));

        m_srvFormCard = new MacCardPanel(m_srvPage);
        m_cards.push_back(m_srvFormCard);
        auto* formSz = new wxBoxSizer(wxVERTICAL);

        auto* topRow = new wxBoxSizer(wxHORIZONTAL);
        m_srvKindBtn = makeBtn(m_srvFormCard, "类型: HTTP(S) Git", MacIconId::SettingsGear,
                               MacButtonVariant::QuickChip, [this]() { pickServerKindMenu(); });
        m_srvKindBtn->SetHasDropdown(true);
        topRow->Add(m_srvKindBtn, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP(6));

        m_srvEnableBtn = makeBtn(m_srvFormCard, "启用白名单: 开启", MacIconId::RuleCheck,
                                 MacButtonVariant::TintedAccent, [this]()
                                 {
                                     m_srvEnabledVal = !m_srvEnabledVal;
                                     SyncTogglePill(m_srvEnableBtn, m_srvEnabledVal,
                                                    "启用白名单: 开启", "启用白名单: 停用");
                                 });
        topRow->Add(m_srvEnableBtn, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP(6));

        m_srvAiToggleBtn = makeBtn(m_srvFormCard, "允许 AI 读取: 开启", MacIconId::AiSparkles,
                                   MacButtonVariant::TintedAccent, [this]()
                                   {
                                       m_srvAiAllowVal = !m_srvAiAllowVal;
                                       SyncTogglePill(m_srvAiToggleBtn, m_srvAiAllowVal,
                                                      "允许 AI 读取: 开启", "允许 AI 读取: 关闭");
                                   });
        topRow->Add(m_srvAiToggleBtn, 0, wxALIGN_CENTER_VERTICAL);
        formSz->Add(topRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        addFormLabel(m_srvFormCard, formSz, "服务器显示名称与主机根路径");
        m_srvNameEdit = addInput(m_srvFormCard, formSz, "例如：研发中心 Gitea / 硬件库 NAS");

        auto* addrRow = new wxBoxSizer(wxHORIZONTAL);
        m_srvUrlEdit = new wxTextCtrl(m_srvFormCard, wxID_ANY);
        m_srvUrlEdit->SetHint(Wx("例如 https://git.corp.local:3000、git@192.168.1.10:hw、\\\\192.168.1.20\\eda 或 http://192.168.1.30:8080/docs"));
        addrRow->Add(m_srvUrlEdit, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_srvBrowseBtn = makeBtn(m_srvFormCard, "选共享目录", MacIconId::OpenFolder, MacButtonVariant::Capsule, [this]()
        {
            wxDirDialog dlg(this, Wx("选择局域网共享或本地根目录"));
            if (dlg.ShowModal() == wxID_OK)
            {
                m_srvUrlEdit->SetValue(dlg.GetPath());
                m_srvKindVal = ServerKind::SmbShare;
                m_srvKindBtn->SetLabel(Wx("类型: " + ServerKindDisplayZh(m_srvKindVal)));
            }
        });
        addrRow->Add(m_srvBrowseBtn, 0, wxALIGN_CENTER_VERTICAL);
        formSz->Add(addrRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        addFormLabel(m_srvFormCard, formSz, "HTTP(S) 账号与访问令牌 PAT / 密码（留空不修改已保存凭据）");
        auto* credRow = new wxBoxSizer(wxHORIZONTAL);
        m_srvUserEdit  = new wxTextCtrl(m_srvFormCard, wxID_ANY);
        m_srvTokenEdit = new wxTextCtrl(m_srvFormCard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PASSWORD);
        m_srvUserEdit->SetHint(Wx("用户名（Gitea/GitLab 可填账号或 token）"));
        m_srvTokenEdit->SetHint(Wx("个人访问令牌 PAT 或密码（加密存系统凭据库）"));
        credRow->Add(m_srvUserEdit, 1, wxRIGHT, FromDIP(6));
        credRow->Add(m_srvTokenEdit, 2);
        formSz->Add(credRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        addFormLabel(m_srvFormCard, formSz, "SSH 私钥文件（可选，仅 SSH Git 使用）");
        auto* sshRow = new wxBoxSizer(wxHORIZONTAL);
        m_srvSshKeyEdit = new wxTextCtrl(m_srvFormCard, wxID_ANY);
        m_srvSshKeyEdit->SetHint(Wx("例如 C:\\Users\\...\\.ssh\\id_ed25519"));
        sshRow->Add(m_srvSshKeyEdit, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_srvBrowseKeyBtn = makeBtn(m_srvFormCard, "选私钥", MacIconId::CommandKey, MacButtonVariant::Capsule, [this]()
        {
            wxFileDialog dlg(this, Wx("选择 OpenSSH 私钥文件"), wxEmptyString, wxEmptyString,
                             Wx("全部文件 (*.*)|*.*"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
            if (dlg.ShowModal() == wxID_OK) m_srvSshKeyEdit->SetValue(dlg.GetPath());
        });
        sshRow->Add(m_srvBrowseKeyBtn, 0, wxRIGHT | wxALIGN_CENTER_VERTICAL, FromDIP(6));
        m_srvStrictBtn = makeBtn(m_srvFormCard, "SSH 首次接受指纹", MacIconId::RuleCheck, MacButtonVariant::TintedAccent,
                                 [this]()
                                 {
                                     m_srvStrictSshVal = !m_srvStrictSshVal;
                                     SyncTogglePill(m_srvStrictBtn, m_srvStrictSshVal,
                                                    "SSH 校验指纹: 严格(accept-new)",
                                                    "SSH 校验指纹: 宽松");
                                 });
        sshRow->Add(m_srvStrictBtn, 0, wxALIGN_CENTER_VERTICAL);
        formSz->Add(sshRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        m_srvCredStateLbl = new wxStaticText(m_srvFormCard, wxID_ANY, Wx("凭据状态：未保存凭据；未列入此白名单的内网 IP 与 UNC 共享默认禁止 AI 访问。"));
        formSz->Add(m_srvCredStateLbl, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

        auto* srvActRow = new wxBoxSizer(wxHORIZONTAL);
        srvActRow->Add(makeBtn(m_srvFormCard, "保存可信服务器", MacIconId::Save, MacButtonVariant::PrimaryAccent,
                               [this]() { saveOrAddServerFromForm(); }),
                       0, wxRIGHT, FromDIP(6));
        srvActRow->Add(makeBtn(m_srvFormCard, "测试连接", MacIconId::Refresh, MacButtonVariant::TintedAccent,
                               [this]() { testSelectedOrFormServer(); }),
                       0, wxRIGHT, FromDIP(6));
        srvActRow->Add(makeBtn(m_srvFormCard, "清除已存凭据", MacIconId::DeleteEraser, MacButtonVariant::DangerSoft,
                               [this]() { clearServerCredClicked(); }),
                       0);
        formSz->Add(srvActRow, 0, wxEXPAND);

        auto* cardWrap = new wxBoxSizer(wxVERTICAL);
        cardWrap->Add(formSz, 1, wxEXPAND | wxALL, FromDIP(14));
        m_srvFormCard->SetSizer(cardWrap);
        rowSz->Add(m_srvFormCard, 1, wxEXPAND | wxTOP | wxRIGHT | wxBOTTOM, FromDIP(12));
        m_srvPage->SetSizer(rowSz);
    }

    pagesSz->Add(m_projPage, 1, wxEXPAND);
    pagesSz->Add(m_libPage, 1, wxEXPAND);
    pagesSz->Add(m_srvPage, 1, wxEXPAND);
    m_pagesHost->SetSizer(pagesSz);
    rootSz->Add(m_pagesHost, 1, wxEXPAND);

    // ---- Footer status + Close ----
    m_footerPanel = new wxPanel(this, wxID_ANY);
    auto* ftrSz = new wxBoxSizer(wxHORIZONTAL);
    m_statusLbl = new wxStaticText(m_footerPanel, wxID_ANY, Wx("就绪。所有未加入可信白名单的私有 IP 与陌生 UNC 共享均受安全隔离。"));
    ftrSz->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    m_closeBtn = makeBtn(m_footerPanel, "完成", MacIconId::Save, MacButtonVariant::PrimaryAccent, [this]()
    {
        (void)persistConfigQuiet();
        EndModal(wxID_OK);
    });
    ftrSz->Add(m_closeBtn, 0, wxALIGN_CENTER_VERTICAL);
    auto* ftrWrap = new wxBoxSizer(wxVERTICAL);
    ftrWrap->Add(ftrSz, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
    m_footerPanel->SetSizer(ftrWrap);
    rootSz->Add(m_footerPanel, 0, wxEXPAND);

    SetSizer(rootSz);

    reloadServerList();
    reloadProjectList();
    reloadLibraryList();
    m_tabBar->SetSelectedIndex(m_activeTab);
    switchTab(m_activeTab);
    applyTheme(m_darkTheme);
    CentreOnParent();
}

void LIXTEEN_SERVER_GIT_DIALOG::applyTheme(bool aDark)
{
    m_darkTheme = aDark;
    const auto pal = GetMacPalette(aDark);
    ApplyMacWindowTitlebarTheme(this, aDark);
    SetBackgroundColour(pal.surfaceBg);
    m_headerPanel->SetBackgroundColour(pal.chromeBg);
    m_pagesHost->SetBackgroundColour(pal.surfaceBg);
    m_projPage->SetBackgroundColour(pal.surfaceBg);
    m_libPage->SetBackgroundColour(pal.surfaceBg);
    m_srvPage->SetBackgroundColour(pal.surfaceBg);
    m_footerPanel->SetBackgroundColour(pal.chromeBg);

    m_tabBar->ApplyTheme(aDark);
    for (auto* c : m_cards)
    {
        if (c) c->SetCardColours(pal.cardBg, pal.hairline);
    }
    for (auto* b : m_badges)
    {
        if (b) b->ApplyTheme(aDark);
    }
    for (auto* btn : m_buttons)
    {
        if (btn) btn->ApplyTheme(aDark);
    }

    auto styleList = [&pal](wxListBox* lb)
    {
        if (!lb) return;
        lb->SetBackgroundColour(pal.inputBg);
        lb->SetForegroundColour(pal.textPrimary);
    };
    styleList(m_projList);
    styleList(m_libList);
    styleList(m_srvList);

    StyleTextsRecursive(this, pal);
    if (m_gitEnvBadge) m_gitEnvBadge->SetForegroundColour(pal.textSecondary);
    if (m_statusLbl) m_statusLbl->SetForegroundColour(pal.textSecondary);
    Refresh();
}

void LIXTEEN_SERVER_GIT_DIALOG::switchTab(int aTabIndex)
{
    m_activeTab = std::clamp(aTabIndex, 0, 2);
    m_projPage->Show(m_activeTab == 0);
    m_libPage->Show(m_activeTab == 1);
    m_srvPage->Show(m_activeTab == 2);
    m_pagesHost->Layout();
    Layout();
}

void LIXTEEN_SERVER_GIT_DIALOG::setStatusBanner(const std::string& aMsg, bool aIsError)
{
    if (!m_statusLbl) return;
    const auto pal = GetMacPalette(m_darkTheme);
    m_statusLbl->SetLabel(Wx(aMsg));
    m_statusLbl->SetForegroundColour(aIsError ? pal.statusRed : pal.statusGreen);
    m_footerPanel->Layout();
}

bool LIXTEEN_SERVER_GIT_DIALOG::persistConfigQuiet(std::string* aOutErr)
{
    if (m_host)
    {
        return m_host->SaveAndApplyTrustedSourcesConfig(m_config, aOutErr);
    }
    return SaveTrustedSourcesConfig(m_config, aOutErr);
}

void LIXTEEN_SERVER_GIT_DIALOG::reloadProjectList()
{
    m_projRepoIndices.clear();
    m_projList->Clear();
    for (std::size_t i = 0; i < m_config.repos.size(); ++i)
    {
        const auto& r = m_config.repos[i];
        if (r.purpose != RepoPurpose::Project) continue;
        m_projRepoIndices.push_back(static_cast<int>(i));
        const std::string title =
            (r.name.empty() ? InferRepoNameFromUrl(r.remote_url) : r.name) +
            (r.last_status_summary.empty() ? std::string() : ("  [" + r.last_status_summary + "]"));
        m_projList->Append(Wx(title));
    }
    if (!m_projRepoIndices.empty())
    {
        const int targetSel = (m_selProjRepoIdx >= 0)
                                  ? static_cast<int>(std::find(m_projRepoIndices.begin(), m_projRepoIndices.end(), m_selProjRepoIdx) -
                                                     m_projRepoIndices.begin())
                                  : 0;
        const int clamped = (targetSel >= 0 && static_cast<std::size_t>(targetSel) < m_projRepoIndices.size()) ? targetSel : 0;
        m_projList->SetSelection(clamped);
        loadProjectForm(m_projRepoIndices[static_cast<std::size_t>(clamped)]);
    }
    else
    {
        loadProjectForm(-1);
    }
}

void LIXTEEN_SERVER_GIT_DIALOG::loadProjectForm(int aRepoVecIdx)
{
    m_selProjRepoIdx = aRepoVecIdx;
    if (aRepoVecIdx < 0 || static_cast<std::size_t>(aRepoVecIdx) >= m_config.repos.size())
    {
        m_projNameEdit->Clear();
        m_projRemoteEdit->Clear();
        m_projBranchEdit->Clear();
        m_projCacheEdit->Clear();
        m_projAiAllow = true;
        m_projServerId.clear();
        m_projSrvPickBtn->SetLabel(Wx("关联可信服务器: (自动匹配)"));
        SyncTogglePill(m_projAiToggleBtn, true, "允许 AI 读取目录: 开启", "允许 AI 读取目录: 关闭");
        m_projGitStateLbl->SetLabel(Wx("状态：新登记项"));
        return;
    }
    const auto& r = m_config.repos[static_cast<std::size_t>(aRepoVecIdx)];
    m_projNameEdit->SetValue(Wx(r.name));
    m_projRemoteEdit->SetValue(Wx(r.remote_url));
    m_projBranchEdit->SetValue(Wx(r.branch));
    m_projCacheEdit->SetValue(Wx(r.local_dir));
    m_projAiAllow  = r.allow_ai_read;
    m_projServerId = r.server_id;
    std::string srvLabel = "(自动匹配)";
    for (const auto& s : m_config.servers)
    {
        if (s.id == r.server_id)
        {
            srvLabel = s.name.empty() ? s.url_or_path : s.name;
            break;
        }
    }
    m_projSrvPickBtn->SetLabel(Wx("关联可信服务器: " + srvLabel));
    SyncTogglePill(m_projAiToggleBtn, m_projAiAllow, "允许 AI 读取目录: 开启", "允许 AI 读取目录: 关闭");
    std::string st = "状态：";
    st += r.last_status_summary.empty() ? "待同步" : r.last_status_summary;
    if (!r.last_branch.empty()) st += " | 分支: " + r.last_branch;
    if (!r.last_commit.empty()) st += " | HEAD: " + r.last_commit;
    m_projGitStateLbl->SetLabel(Wx(st));
}

void LIXTEEN_SERVER_GIT_DIALOG::addOrUpdateProjectFromForm()
{
    const std::string remote = lixteen::util::TrimAscii(SafeUtf8(m_projRemoteEdit->GetValue()));
    std::string       specErr;
    if (!ValidateGitRemoteSpec(remote, &specErr))
    {
        setStatusBanner(specErr, true);
        return;
    }

    // If remote requires a trusted server that isn't configured yet, prompt user cleanly.
    std::string matchedId;
    if (!IsGitRemoteTrustedByConfig(m_config, remote, &matchedId))
    {
        ServerKind  autoKind = ServerKind::GitHttp;
        std::string origin   = DeriveServerOriginFromRepoUrl(remote, autoKind);
        if (!origin.empty())
        {
            const int rc = LixteenShowMessageBox(
                Wx("远程仓库属于尚未加入白名单的地址：\n" + origin +
                   "\n\n是否将其添加为可信服务器（允许工程同步与 AI 读取）并继续？"),
                Wx("授权可信服务器"), wxYES_NO | wxICON_QUESTION, this);
            if (rc != wxYES)
            {
                setStatusBanner("已取消：请先在「可信服务器」标签页中配置授权。", true);
                return;
            }
            TrustedServerEntry srv;
            srv.url_or_path = origin;
            srv.kind        = autoKind;
            srv.name        = origin;
            srv.id          = MakeStableEntryId("srv", origin);
            srv.allow_ai_read = true;
            srv.enabled     = true;
            matchedId       = srv.id;
            m_config.servers.push_back(std::move(srv));
            reloadServerList();
        }
    }

    ManagedGitRepoEntry entry;
    if (m_selProjRepoIdx >= 0 && static_cast<std::size_t>(m_selProjRepoIdx) < m_config.repos.size())
    {
        entry = m_config.repos[static_cast<std::size_t>(m_selProjRepoIdx)];
    }
    entry.purpose       = RepoPurpose::Project;
    entry.remote_url    = remote;
    entry.name          = lixteen::util::TrimAscii(SafeUtf8(m_projNameEdit->GetValue()));
    if (entry.name.empty()) entry.name = InferRepoNameFromUrl(remote);
    entry.branch        = lixteen::util::TrimAscii(SafeUtf8(m_projBranchEdit->GetValue()));
    entry.local_dir     = lixteen::util::TrimAscii(SafeUtf8(m_projCacheEdit->GetValue()));
    entry.allow_ai_read = m_projAiAllow;
    entry.server_id     = m_projServerId.empty() ? matchedId : m_projServerId;
    if (entry.id.empty()) entry.id = MakeStableEntryId("repo", remote);
    if (entry.local_dir.empty())
    {
        entry.local_dir = lixteen::util::PathToUtf8(
            ResolveManagedRepoCacheDir(m_config, RepoPurpose::Project, entry.name, entry.id));
    }

    if (m_selProjRepoIdx >= 0 && static_cast<std::size_t>(m_selProjRepoIdx) < m_config.repos.size())
    {
        m_config.repos[static_cast<std::size_t>(m_selProjRepoIdx)] = entry;
    }
    else
    {
        m_selProjRepoIdx = static_cast<int>(m_config.repos.size());
        m_config.repos.push_back(entry);
    }

    std::string err;
    (void)persistConfigQuiet(&err);
    reloadProjectList();
    setStatusBanner("已保存远程工程项：" + entry.name);
}

void LIXTEEN_SERVER_GIT_DIALOG::clonePullAndOpenSelectedProject()
{
    addOrUpdateProjectFromForm();
    if (m_selProjRepoIdx < 0 || static_cast<std::size_t>(m_selProjRepoIdx) >= m_config.repos.size())
    {
        return;
    }
    auto& repo = m_config.repos[static_cast<std::size_t>(m_selProjRepoIdx)];
    const GitCommandResult syncRes = CloneOrPullManagedRepo(m_config, repo);
    (void)persistConfigQuiet();
    reloadProjectList();
    if (!syncRes.ok)
    {
        setStatusBanner("拉取工程失败：" + syncRes.error_message, true);
        LixteenShowMessageBox(Wx(syncRes.error_message), Wx("克隆 / 拉取失败"), wxOK | wxICON_ERROR, this);
        return;
    }

    if (!m_host)
    {
        setStatusBanner("工程已拉取到：" + repo.local_dir);
        return;
    }

    std::string openErr;
    if (!m_host->OpenProjectFromManagedRepo(repo.id, &openErr, this))
    {
        setStatusBanner("工程同步成功，但打开失败：" + openErr, true);
        LixteenShowMessageBox(Wx(openErr), Wx("打开工程提示"), wxOK | wxICON_WARNING, this);
        return;
    }
    setStatusBanner("工程已同步并打开：" + repo.name);
    EndModal(wxID_OK);
}

void LIXTEEN_SERVER_GIT_DIALOG::pullSelectedProject()
{
    if (m_selProjRepoIdx < 0 || static_cast<std::size_t>(m_selProjRepoIdx) >= m_config.repos.size())
    {
        setStatusBanner("请先选择或保存一个工程。", true);
        return;
    }
    auto& repo = m_config.repos[static_cast<std::size_t>(m_selProjRepoIdx)];
    const GitCommandResult res = CloneOrPullManagedRepo(m_config, repo);
    (void)persistConfigQuiet();
    reloadProjectList();
    setStatusBanner(res.ok ? ("拉取成功：" + repo.last_status_summary) : ("Pull 失败：" + res.error_message),
                    !res.ok);
}

void LIXTEEN_SERVER_GIT_DIALOG::commitPushSelectedProject()
{
    if (m_selProjRepoIdx < 0 || static_cast<std::size_t>(m_selProjRepoIdx) >= m_config.repos.size())
    {
        setStatusBanner("请先选择一个 Git 工程。", true);
        return;
    }
    const std::string msg = lixteen::util::TrimAscii(SafeUtf8(m_projCommitEdit->GetValue()));
    if (msg.empty())
    {
        setStatusBanner("请输入 Commit 提交说明后再推送。", true);
        return;
    }
    auto& repo = m_config.repos[static_cast<std::size_t>(m_selProjRepoIdx)];
    const GitCommandResult res = CommitAndPushManagedRepo(m_config, repo, msg, true);
    (void)persistConfigQuiet();
    reloadProjectList();
    if (!res.ok)
    {
        setStatusBanner("推送失败：" + res.error_message, true);
        LixteenShowMessageBox(Wx(res.error_message), Wx("Commit & Push 失败"), wxOK | wxICON_ERROR, this);
        return;
    }
    m_projCommitEdit->Clear();
    setStatusBanner("Commit & Push 成功：" + repo.last_status_summary);
}

void LIXTEEN_SERVER_GIT_DIALOG::deleteSelectedProject(bool)
{
    if (m_selProjRepoIdx < 0 || static_cast<std::size_t>(m_selProjRepoIdx) >= m_config.repos.size())
    {
        return;
    }
    m_config.repos.erase(m_config.repos.begin() + m_selProjRepoIdx);
    m_selProjRepoIdx = -1;
    (void)persistConfigQuiet();
    reloadProjectList();
    setStatusBanner("已移除工程配置（本地缓存目录已保留）。");
}

void LIXTEEN_SERVER_GIT_DIALOG::pickProjectServerMenu()
{
    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeAction("(自动按 URL 匹配)", [this]()
    {
        m_projServerId.clear();
        m_projSrvPickBtn->SetLabel(Wx("关联可信服务器: (自动匹配)"));
    }));
    for (const auto& s : m_config.servers)
    {
        if (!s.enabled || !s.allow_projects) continue;
        const std::string lbl = (s.name.empty() ? s.url_or_path : s.name) + " (" + ServerKindDisplayZh(s.kind) + ")";
        items.push_back(MakeAction(lbl, [this, id = s.id, name = (s.name.empty() ? s.url_or_path : s.name)]()
        {
            m_projServerId = id;
            m_projSrvPickBtn->SetLabel(Wx("关联可信服务器: " + name));
        }));
    }
    ShowLixteenPopupMenu(m_projSrvPickBtn, items);
}

// ==================== TAB 1: Team Libraries ====================

void LIXTEEN_SERVER_GIT_DIALOG::reloadLibraryList()
{
    m_libRepoIndices.clear();
    m_libList->Clear();
    for (std::size_t i = 0; i < m_config.repos.size(); ++i)
    {
        const auto& r = m_config.repos[i];
        if (r.purpose != RepoPurpose::Library) continue;
        m_libRepoIndices.push_back(static_cast<int>(i));
        const std::string title =
            (r.name.empty() ? InferRepoNameFromUrl(r.remote_url) : r.name) +
            (r.lib_mount_enabled ? " [已挂载]" : " [未挂载]");
        m_libList->Append(Wx(title));
    }
    if (!m_libRepoIndices.empty())
    {
        const int targetSel = (m_selLibRepoIdx >= 0)
                                  ? static_cast<int>(std::find(m_libRepoIndices.begin(), m_libRepoIndices.end(), m_selLibRepoIdx) -
                                                     m_libRepoIndices.begin())
                                  : 0;
        const int clamped = (targetSel >= 0 && static_cast<std::size_t>(targetSel) < m_libRepoIndices.size()) ? targetSel : 0;
        m_libList->SetSelection(clamped);
        loadLibraryForm(m_libRepoIndices[static_cast<std::size_t>(clamped)]);
    }
    else
    {
        loadLibraryForm(-1);
    }
}

void LIXTEEN_SERVER_GIT_DIALOG::loadLibraryForm(int aRepoVecIdx)
{
    m_selLibRepoIdx = aRepoVecIdx;
    if (aRepoVecIdx < 0 || static_cast<std::size_t>(aRepoVecIdx) >= m_config.repos.size())
    {
        m_libNameEdit->Clear();
        m_libRemoteEdit->Clear();
        m_libBranchEdit->Clear();
        m_libNsEdit->Clear();
        m_libCacheEdit->Clear();
        m_libMountEnabled = true;
        m_libAiAllow      = true;
        m_libServerId.clear();
        m_libSrvPickBtn->SetLabel(Wx("关联可信服务器: (自动匹配)"));
        SyncTogglePill(m_libMountToggle, true, "自动挂载到 KiCad 全局库表: 开启", "自动挂载到 KiCad 全局库表: 关闭");
        SyncTogglePill(m_libAiToggle, true, "允许 AI 读取库文档: 开启", "允许 AI 读取库文档: 关闭");
        m_libMountInfoLbl->SetLabel(Wx("挂载详情：填写封装/符号 Git 仓库或共享路径后点击“拉取并挂载当前库”。"));
        return;
    }

    const auto& r = m_config.repos[static_cast<std::size_t>(aRepoVecIdx)];
    m_libNameEdit->SetValue(Wx(r.name));
    m_libRemoteEdit->SetValue(Wx(r.remote_url));
    m_libBranchEdit->SetValue(Wx(r.branch));
    m_libNsEdit->SetValue(Wx(r.lib_namespace));
    m_libCacheEdit->SetValue(Wx(r.local_dir));
    m_libMountEnabled = r.lib_mount_enabled;
    m_libAiAllow      = r.allow_ai_read;
    m_libServerId     = r.server_id;
    std::string srvLabel = "(自动匹配)";
    for (const auto& s : m_config.servers)
    {
        if (s.id == r.server_id)
        {
            srvLabel = s.name.empty() ? s.url_or_path : s.name;
            break;
        }
    }
    m_libSrvPickBtn->SetLabel(Wx("关联可信服务器: " + srvLabel));
    SyncTogglePill(m_libMountToggle, m_libMountEnabled, "自动挂载到 KiCad 全局库表: 开启", "自动挂载到 KiCad 全局库表: 关闭");
    SyncTogglePill(m_libAiToggle, m_libAiAllow, "允许 AI 读取库文档: 开启", "允许 AI 读取库文档: 关闭");

    const auto inv = ScanSyncedLibraryDirectory(lixteen::util::PathFromUtf8(r.local_dir));
    m_libMountInfoLbl->SetLabel(Wx(
        "缓存扫描：" + std::to_string(inv.symbol_libs.size()) + " 个符号库 (.kicad_sym)，" +
        std::to_string(inv.footprint_dirs.size()) + " 个封装库 (.pretty)，" +
        std::to_string(inv.model3d_dirs.size()) + " 个 3D 目录，" +
        std::to_string(inv.catalog_files.size()) + " 个物料表；状态：" +
        (r.last_status_summary.empty() ? std::string("待同步") : r.last_status_summary)));
}

void LIXTEEN_SERVER_GIT_DIALOG::addOrUpdateLibraryFromForm()
{
    const std::string remote = lixteen::util::TrimAscii(SafeUtf8(m_libRemoteEdit->GetValue()));
    std::string       specErr;
    if (!ValidateGitRemoteSpec(remote, &specErr))
    {
        setStatusBanner(specErr, true);
        return;
    }
    std::string matchedId;
    if (!IsGitRemoteTrustedByConfig(m_config, remote, &matchedId))
    {
        ServerKind  autoKind = ServerKind::GitHttp;
        std::string origin   = DeriveServerOriginFromRepoUrl(remote, autoKind);
        if (!origin.empty())
        {
            const int rc = LixteenShowMessageBox(
                Wx("封装库来源所属服务器尚未加入白名单：\n" + origin + "\n\n是否将其添加为可信服务器并继续？"),
                Wx("授权可信库服务器"), wxYES_NO | wxICON_QUESTION, this);
            if (rc != wxYES)
            {
                setStatusBanner("已取消：未添加可信服务器。", true);
                return;
            }
            TrustedServerEntry srv;
            srv.url_or_path   = origin;
            srv.kind          = autoKind;
            srv.name          = origin;
            srv.id            = MakeStableEntryId("srv", origin);
            srv.allow_ai_read = true;
            srv.enabled       = true;
            matchedId         = srv.id;
            m_config.servers.push_back(std::move(srv));
            reloadServerList();
        }
    }

    ManagedGitRepoEntry entry;
    if (m_selLibRepoIdx >= 0 && static_cast<std::size_t>(m_selLibRepoIdx) < m_config.repos.size())
    {
        entry = m_config.repos[static_cast<std::size_t>(m_selLibRepoIdx)];
    }
    entry.purpose           = RepoPurpose::Library;
    entry.remote_url        = remote;
    entry.name              = lixteen::util::TrimAscii(SafeUtf8(m_libNameEdit->GetValue()));
    if (entry.name.empty()) entry.name = InferRepoNameFromUrl(remote);
    entry.branch            = lixteen::util::TrimAscii(SafeUtf8(m_libBranchEdit->GetValue()));
    entry.lib_namespace     = lixteen::util::TrimAscii(SafeUtf8(m_libNsEdit->GetValue()));
    entry.local_dir         = lixteen::util::TrimAscii(SafeUtf8(m_libCacheEdit->GetValue()));
    entry.lib_mount_enabled = m_libMountEnabled;
    entry.allow_ai_read     = m_libAiAllow;
    entry.server_id         = m_libServerId.empty() ? matchedId : m_libServerId;
    if (entry.id.empty()) entry.id = MakeStableEntryId("lib", remote);
    if (entry.local_dir.empty())
    {
        entry.local_dir = lixteen::util::PathToUtf8(
            ResolveManagedRepoCacheDir(m_config, RepoPurpose::Library, entry.name, entry.id));
    }

    if (m_selLibRepoIdx >= 0 && static_cast<std::size_t>(m_selLibRepoIdx) < m_config.repos.size())
    {
        m_config.repos[static_cast<std::size_t>(m_selLibRepoIdx)] = entry;
    }
    else
    {
        m_selLibRepoIdx = static_cast<int>(m_config.repos.size());
        m_config.repos.push_back(entry);
    }

    (void)persistConfigQuiet();
    reloadLibraryList();
    setStatusBanner("已保存团队库源：" + entry.name);
}

void LIXTEEN_SERVER_GIT_DIALOG::syncAndMountSelectedLibrary()
{
    addOrUpdateLibraryFromForm();
    if (m_selLibRepoIdx < 0 || static_cast<std::size_t>(m_selLibRepoIdx) >= m_config.repos.size() || !m_host)
    {
        return;
    }
    const std::string repoId = m_config.repos[static_cast<std::size_t>(m_selLibRepoIdx)].id;
    std::string       summary;
    const bool        ok = m_host->SyncAndMountTeamLibraries(repoId, &summary);
    m_config             = m_host->GetTrustedSourcesConfig();
    reloadLibraryList();
    setStatusBanner(summary, !ok);
}

void LIXTEEN_SERVER_GIT_DIALOG::syncAllTeamLibraries()
{
    if (!m_host) return;
    (void)persistConfigQuiet();
    std::string summary;
    const bool  ok = m_host->SyncAndMountTeamLibraries({}, &summary);
    m_config       = m_host->GetTrustedSourcesConfig();
    reloadLibraryList();
    setStatusBanner(summary, !ok);
}

void LIXTEEN_SERVER_GIT_DIALOG::deleteSelectedLibrary(bool)
{
    if (m_selLibRepoIdx < 0 || static_cast<std::size_t>(m_selLibRepoIdx) >= m_config.repos.size())
    {
        return;
    }
    const std::string repoId = m_config.repos[static_cast<std::size_t>(m_selLibRepoIdx)].id;
    if (m_host)
    {
        std::string err;
        (void)m_host->UnmountTeamLibraryRepo(repoId, &err);
    }
    m_config.repos.erase(m_config.repos.begin() + m_selLibRepoIdx);
    m_selLibRepoIdx = -1;
    (void)persistConfigQuiet();
    reloadLibraryList();
    setStatusBanner("已卸载团队库表项并移除库源配置。");
}

void LIXTEEN_SERVER_GIT_DIALOG::pickLibraryServerMenu()
{
    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeAction("(自动按 URL 匹配)", [this]()
    {
        m_libServerId.clear();
        m_libSrvPickBtn->SetLabel(Wx("关联可信服务器: (自动匹配)"));
    }));
    for (const auto& s : m_config.servers)
    {
        if (!s.enabled || !s.allow_libraries) continue;
        const std::string lbl = (s.name.empty() ? s.url_or_path : s.name) + " (" + ServerKindDisplayZh(s.kind) + ")";
        items.push_back(MakeAction(lbl, [this, id = s.id, name = (s.name.empty() ? s.url_or_path : s.name)]()
        {
            m_libServerId = id;
            m_libSrvPickBtn->SetLabel(Wx("关联可信服务器: " + name));
        }));
    }
    ShowLixteenPopupMenu(m_libSrvPickBtn, items);
}

// ==================== TAB 2: Trusted Servers ====================

void LIXTEEN_SERVER_GIT_DIALOG::reloadServerList()
{
    m_srvList->Clear();
    for (const auto& s : m_config.servers)
    {
        const std::string label =
            "[" + ServerKindDisplayZh(s.kind) + (s.enabled ? "" : "·停用") + "] " +
            (s.name.empty() ? s.url_or_path : s.name);
        m_srvList->Append(Wx(label));
    }
    if (!m_config.servers.empty())
    {
        const int idx = (m_selServerIdx >= 0 && static_cast<std::size_t>(m_selServerIdx) < m_config.servers.size())
                            ? m_selServerIdx
                            : 0;
        m_srvList->SetSelection(idx);
        loadServerForm(idx);
    }
    else
    {
        loadServerForm(-1);
    }
}

void LIXTEEN_SERVER_GIT_DIALOG::loadServerForm(int aServerIdx)
{
    m_selServerIdx = aServerIdx;
    m_srvTokenEdit->Clear();
    if (aServerIdx < 0 || static_cast<std::size_t>(aServerIdx) >= m_config.servers.size())
    {
        m_srvKindVal      = ServerKind::GitHttp;
        m_srvEnabledVal   = true;
        m_srvAiAllowVal   = true;
        m_srvStrictSshVal = true;
        m_srvNameEdit->Clear();
        m_srvUrlEdit->Clear();
        m_srvUserEdit->Clear();
        m_srvSshKeyEdit->Clear();
        m_srvKindBtn->SetLabel(Wx("类型: " + ServerKindDisplayZh(m_srvKindVal)));
        SyncTogglePill(m_srvEnableBtn, true, "启用白名单: 开启", "启用白名单: 停用");
        SyncTogglePill(m_srvAiToggleBtn, true, "允许 AI 读取: 开启", "允许 AI 读取: 关闭");
        SyncTogglePill(m_srvStrictBtn, true, "SSH 校验指纹: 严格(accept-new)", "SSH 校验指纹: 宽松");
        m_srvCredStateLbl->SetLabel(Wx("凭据状态：未保存凭据；添加服务器后支持 Git 认证、局域网打开与 AI 安全读取。"));
        return;
    }

    const auto& s     = m_config.servers[static_cast<std::size_t>(aServerIdx)];
    m_srvKindVal      = s.kind;
    m_srvEnabledVal   = s.enabled;
    m_srvAiAllowVal   = s.allow_ai_read;
    m_srvStrictSshVal = s.ssh_strict_host_key;
    m_srvNameEdit->SetValue(Wx(s.name));
    m_srvUrlEdit->SetValue(Wx(s.url_or_path));
    m_srvUserEdit->SetValue(Wx(s.username));
    m_srvSshKeyEdit->SetValue(Wx(s.ssh_key_path));
    m_srvKindBtn->SetLabel(Wx("类型: " + ServerKindDisplayZh(m_srvKindVal)));
    SyncTogglePill(m_srvEnableBtn, m_srvEnabledVal, "启用白名单: 开启", "启用白名单: 停用");
    SyncTogglePill(m_srvAiToggleBtn, m_srvAiAllowVal, "允许 AI 读取: 开启", "允许 AI 读取: 关闭");
    SyncTogglePill(m_srvStrictBtn, m_srvStrictSshVal, "SSH 校验指纹: 严格(accept-new)", "SSH 校验指纹: 宽松");

    const bool hasCred = HasServerCredential(s.id);
    m_srvCredStateLbl->SetLabel(Wx(
        std::string("凭据状态：") +
#ifdef __WXMSW__
        (hasCred ? "已通过 Windows 凭据管理器加密保存 PAT/密码（令牌文本框留空将保留原凭据）" : "未保存系统凭据") +
#elif defined(__WXOSX__)
        (hasCred ? "已通过 macOS 钥匙串加密保存 PAT/密码（令牌文本框留空将保留原凭据）" : "未保存系统凭据") +
#else
        (hasCred ? "已通过本机安全凭据库加密保存 PAT/密码（令牌文本框留空将保留原凭据）" : "未保存系统凭据") +
#endif
        (s.last_error.empty() ? "" : ("\n最近检测：" + s.last_error))));
}

void LIXTEEN_SERVER_GIT_DIALOG::saveOrAddServerFromForm()
{
    const std::string addr = lixteen::util::TrimAscii(SafeUtf8(m_srvUrlEdit->GetValue()));
    if (addr.empty())
    {
        setStatusBanner("服务器地址或共享路径不能为空。", true);
        return;
    }
    if (m_srvKindVal == ServerKind::GitHttp || m_srvKindVal == ServerKind::HttpService)
    {
        std::string specErr;
        if (!ValidateGitRemoteSpec(addr, &specErr))
        {
            setStatusBanner(specErr, true);
            return;
        }
        const std::string low = lixteen::util::ToLowerAscii(addr);
        if (!low.starts_with("http://") && !low.starts_with("https://"))
        {
            setStatusBanner("HTTP(S) 服务器必须以 http:// 或 https:// 开头。", true);
            return;
        }
    }
    else if (m_srvKindVal == ServerKind::GitSsh)
    {
        std::string specErr;
        if (!ValidateGitRemoteSpec(addr, &specErr))
        {
            setStatusBanner(specErr, true);
            return;
        }
        const std::string keyPath = lixteen::util::TrimAscii(SafeUtf8(m_srvSshKeyEdit->GetValue()));
        std::string       keyErr;
        if (!ValidateSshKeyPath(keyPath, &keyErr))
        {
            setStatusBanner(keyErr, true);
            return;
        }
    }
    else if (m_srvKindVal == ServerKind::SmbShare)
    {
        std::string specErr;
        if (!ValidateGitRemoteSpec(addr, &specErr))
        {
            setStatusBanner(specErr, true);
            return;
        }
    }

    TrustedServerEntry srv;
    if (m_selServerIdx >= 0 && static_cast<std::size_t>(m_selServerIdx) < m_config.servers.size())
    {
        srv = m_config.servers[static_cast<std::size_t>(m_selServerIdx)];
    }
    srv.kind                = m_srvKindVal;
    srv.url_or_path         = addr;
    srv.name                = lixteen::util::TrimAscii(SafeUtf8(m_srvNameEdit->GetValue()));
    if (srv.name.empty()) srv.name = addr;
    srv.username            = lixteen::util::TrimAscii(SafeUtf8(m_srvUserEdit->GetValue()));
    srv.ssh_key_path        = lixteen::util::TrimAscii(SafeUtf8(m_srvSshKeyEdit->GetValue()));
    srv.ssh_strict_host_key = m_srvStrictSshVal;
    srv.allow_ai_read       = m_srvAiAllowVal;
    srv.enabled             = m_srvEnabledVal;
    if (srv.id.empty()) srv.id = MakeStableEntryId("srv", addr);

    const std::string newTok = lixteen::util::TrimAscii(SafeUtf8(m_srvTokenEdit->GetValue()));
    if (!newTok.empty())
    {
        std::string credErr;
        if (!StoreServerCredential(srv.id, srv.username, newTok, &credErr))
        {
            setStatusBanner(credErr, true);
            return;
        }
        m_srvTokenEdit->Clear();
    }

    if (m_selServerIdx >= 0 && static_cast<std::size_t>(m_selServerIdx) < m_config.servers.size())
    {
        m_config.servers[static_cast<std::size_t>(m_selServerIdx)] = srv;
    }
    else
    {
        m_selServerIdx = static_cast<int>(m_config.servers.size());
        m_config.servers.push_back(srv);
    }

    (void)persistConfigQuiet();
    reloadServerList();
    setStatusBanner("已保存可信服务器并生效白名单：" + srv.name);
}

void LIXTEEN_SERVER_GIT_DIALOG::testSelectedOrFormServer()
{
    saveOrAddServerFromForm();
    if (m_selServerIdx < 0 || static_cast<std::size_t>(m_selServerIdx) >= m_config.servers.size())
    {
        return;
    }
    auto& srv = m_config.servers[static_cast<std::size_t>(m_selServerIdx)];
    const GitCommandResult res = TestServerConnection(srv, 15000);
    srv.last_error             = res.ok ? "最近连接正常" : res.error_message;
    (void)persistConfigQuiet();
    loadServerForm(m_selServerIdx);
    setStatusBanner(res.ok ? ("连接测试通过：" + srv.name) : ("连接失败：" + res.error_message), !res.ok);
}

void LIXTEEN_SERVER_GIT_DIALOG::deleteSelectedServer()
{
    if (m_selServerIdx < 0 || static_cast<std::size_t>(m_selServerIdx) >= m_config.servers.size())
    {
        return;
    }
    const std::string id = m_config.servers[static_cast<std::size_t>(m_selServerIdx)].id;
    (void)DeleteServerCredential(id);
    m_config.servers.erase(m_config.servers.begin() + m_selServerIdx);
    m_selServerIdx = -1;
    (void)persistConfigQuiet();
    reloadServerList();
    setStatusBanner("已删除该服务器白名单及关联系统凭据。");
}

void LIXTEEN_SERVER_GIT_DIALOG::clearServerCredClicked()
{
    if (m_selServerIdx < 0 || static_cast<std::size_t>(m_selServerIdx) >= m_config.servers.size())
    {
        return;
    }
    const std::string id = m_config.servers[static_cast<std::size_t>(m_selServerIdx)].id;
    (void)DeleteServerCredential(id);
    loadServerForm(m_selServerIdx);
#ifdef __WXMSW__
    setStatusBanner("已从 Windows 凭据管理器清除该服务器令牌。");
#elif defined(__WXOSX__)
    setStatusBanner("已从 macOS 钥匙串清除该服务器令牌。");
#else
    setStatusBanner("已从本机安全凭据库清除该服务器令牌。");
#endif
}

void LIXTEEN_SERVER_GIT_DIALOG::pickServerKindMenu()
{
    std::vector<LixteenMenuEntry> items;
    for (ServerKind k : {ServerKind::GitHttp, ServerKind::GitSsh, ServerKind::SmbShare, ServerKind::HttpService})
    {
        items.push_back(MakeAction(ServerKindDisplayZh(k), [this, k]()
        {
            m_srvKindVal = k;
            m_srvKindBtn->SetLabel(Wx("类型: " + ServerKindDisplayZh(k)));
        }));
    }
    ShowLixteenPopupMenu(m_srvKindBtn, items);
}
