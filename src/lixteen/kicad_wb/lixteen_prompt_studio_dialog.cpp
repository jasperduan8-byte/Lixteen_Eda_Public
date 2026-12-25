#include "kicad_wb/lixteen_prompt_studio_dialog.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/agent/mcp_prompt_catalog.h"
#include "lixteen/ai/review_prompt_catalog.h"
#include "lixteen/util/str.h"

#include <lixteen_theme_bridge.h>

#include <wx/display.h>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>

#include <algorithm>
#include <sstream>

namespace
{
using lixteen::wb::SafeUtf8;

std::string StatusPillText(lixteen::ai::PromptFileStatus aStatus, bool aIsDirty)
{
    if (aIsDirty)
    {
        return "● 未保存";
    }
    switch (aStatus)
    {
        case lixteen::ai::PromptFileStatus::PendingConflict:
            return "待合并";
        case lixteen::ai::PromptFileStatus::AutoMerged:
            return "已自动合并";
        case lixteen::ai::PromptFileStatus::Customized:
            return "已自定义";
        case lixteen::ai::PromptFileStatus::UserAdded:
            return "自定义模块";
        case lixteen::ai::PromptFileStatus::OfficialSynced:
        default:
            return "官方同步";
    }
}

wxFont MakeMonoEditorFont(wxWindow* aRef, int aPointDelta = 0)
{
    wxFont base = aRef ? aRef->GetFont() : wxSystemSettings::GetFont(wxSYS_DEFAULT_GUI_FONT);
    const int pt = std::clamp(base.GetPointSize() + aPointDelta, 9, 13);
    wxFont mono(pt, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL, false,
                wxS("Cascadia Mono"));
    if (!mono.IsOk())
    {
        mono = wxFont(pt, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL, false,
                      wxS("Consolas"));
    }
    return mono;
}

std::size_t CountLines(const wxString& aText)
{
    if (aText.IsEmpty())
    {
        return 0;
    }
    std::size_t n = 1;
    for (wxUniChar c : aText)
    {
        if (c == '\n')
        {
            ++n;
        }
    }
    return n;
}
}  // namespace

LIXTEEN_PROMPT_STUDIO_DIALOG::LIXTEEN_PROMPT_STUDIO_DIALOG(
    wxWindow*                    aParent,
    lixteen::ai::PromptSuiteKind aInitialSuite,
    LIXTEEN_WORKBENCH_HOST*      aHost)
    : wxDialog(aParent,
               wxID_ANY,
               wxString::FromUTF8("Lixteen 提示词与规范工作台"),
               wxDefaultPosition,
               wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxMAXIMIZE_BOX),
      m_host(aHost),
      m_suite(aInitialSuite)
{
    SetName(wxS("LixteenSkipTheme"));
    const LIXTEEN_THEME_MODE            mode    = LixteenGetActiveThemeMode();
    const lixteen::wb::MacThemePalette  pal     = lixteen::wb::GetMacPalette(mode);
    m_darkTheme                                 = pal.dark;
    const wxColour outerBg                      = pal.chromeBg;
    const wxColour cardBg                       = m_darkTheme ? pal.subBarBg : pal.surfaceBg;
    const wxColour inputBg                      = m_darkTheme ? pal.surfaceBg : pal.inputBg;

    lixteen::wb::ApplyMacWindowTitlebarTheme(this, m_darkTheme);
    SetBackgroundColour(outerBg);
    SetForegroundColour(pal.textPrimary);

    auto makeLbl = [&](wxWindow* p, const std::string& txt, const wxColour& bg, const wxColour& fg,
                       int ptDelta = 0, bool bold = false) -> wxStaticText* {
        auto* l = new wxStaticText(p, wxID_ANY, wxString::FromUTF8(txt));
        l->SetBackgroundColour(bg);
        l->SetForegroundColour(fg);
        LixteenSetWindowFontDelta(l, static_cast<double>(ptDelta) - 0.5,
                                  bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
        return l;
    };

    auto makeMiniInput = [&](wxWindow* p, const std::string& hint, int widthDip,
                             wxTextCtrl** outCtrl) -> lixteen::wb::MacCardPanel* {
        auto* wrap = new lixteen::wb::MacCardPanel(p, 7);
        wrap->SetCardColours(inputBg, pal.hairline);
        auto* sz   = new wxBoxSizer(wxHORIZONTAL);
        auto* ctrl = new wxTextCtrl(wrap, wxID_ANY, wxEmptyString,
                                    wxDefaultPosition, FromDIP(wxSize(widthDip, -1)),
                                    wxBORDER_NONE | wxTE_PROCESS_ENTER);
        ctrl->SetHint(wxString::FromUTF8(hint));
        ctrl->SetBackgroundColour(inputBg);
        ctrl->SetForegroundColour(pal.textPrimary);
        sz->Add(ctrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(7));
        wrap->SetSizer(sz);
        wrap->SetMinSize(FromDIP(wxSize(widthDip + 14, 28)));
        *outCtrl = ctrl;
        return wrap;
    };

    auto* root = new wxBoxSizer(wxVERTICAL);

    // 1. Top Header Bar
    auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
    hdrRow->Add(makeLbl(this, "Lixteen 提示词与规范工作台", outerBg, pal.textPrimary, 2, true),
                0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(14));

    m_suiteSeg = new lixteen::wb::MacSegmentedControl(
        this, wxID_ANY,
        {
            {lixteen::wb::MacIconId::RuleCheck, wxString::FromUTF8("审查提示词库"), wxString::FromUTF8("原理图 / PCB / 参考资料审查清单 (.md)")},
            {lixteen::wb::MacIconId::AiSparkles, wxString::FromUTF8("MCP 规范模板"), wxString::FromUTF8("AGENTS.md / SKILL.md 与工程参考模块 (.md)")},
        });
    m_suiteSeg->SetUseParentBg(true);
    m_suiteSeg->SetSegmentMetricsDip(132, 28);
    m_suiteSeg->SetSelectedIndex(m_suite == lixteen::ai::PromptSuiteKind::Mcp ? 1 : 0);
    m_suiteSeg->ApplyTheme(m_darkTheme);
    m_suiteSeg->SetOnChanged([this](int aIdx) {
        const auto targetSuite = (aIdx == 1) ? lixteen::ai::PromptSuiteKind::Mcp
                                             : lixteen::ai::PromptSuiteKind::Review;
        if (targetSuite == m_suite)
        {
            return;
        }
        if (!confirmDiscardOrSaveIfDirty())
        {
            m_suiteSeg->SetSelectedIndex(m_suite == lixteen::ai::PromptSuiteKind::Mcp ? 1 : 0);
            return;
        }
        loadSuite(targetSuite);
    });
    hdrRow->Add(m_suiteSeg, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    hdrRow->AddStretchSpacer(1);

    m_suiteBadge = new lixteen::wb::MacStatusBadge(
        this, wxString::FromUTF8("加载中"), lixteen::wb::MacBadgeTone::Neutral, true);
    m_suiteBadge->ApplyTheme(m_darkTheme);
    hdrRow->Add(m_suiteBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    m_openFolderBtn = new lixteen::wb::MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("打开本地目录"),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::QuickChip);
    m_openFolderBtn->SetUseParentBg(true);
    m_openFolderBtn->SetMinHeightDip(28);
    m_openFolderBtn->ApplyTheme(m_darkTheme);
    m_openFolderBtn->SetToolTip(wxString::FromUTF8("在系统文件管理器中打开当前用户定制目录"));
    m_openFolderBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { openCurrentFolderInExplorer(); });
    hdrRow->Add(m_openFolderBtn, 0, wxALIGN_CENTER_VERTICAL);

    root->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    // 2. Main Master-Detail Split Area
    auto* mainRow = new wxBoxSizer(wxHORIZONTAL);

    // 2A. Left Sidebar (Rule Modules List)
    m_sidebarCard = new lixteen::wb::MacCardPanel(this, 11);
    m_sidebarCard->SetCardColours(cardBg, pal.hairline);
    m_sidebarCard->SetMinSize(FromDIP(wxSize(278, -1)));
    m_sidebarCard->SetMaxSize(FromDIP(wxSize(310, -1)));
    auto* sideOuter = new wxBoxSizer(wxVERTICAL);

    auto* sideHdr = new wxBoxSizer(wxHORIZONTAL);
    sideHdr->Add(makeLbl(m_sidebarCard, "规则模块（点击切换）", cardBg, pal.textPrimary, 0, true),
                 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_newModuleBtn = new lixteen::wb::MacToolbarButton(
        m_sidebarCard, wxID_ANY, wxString::FromUTF8("+ 新建"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::TintedAccent);
    m_newModuleBtn->SetUseParentBg(true);
    m_newModuleBtn->SetMinHeightDip(25);
    m_newModuleBtn->ApplyTheme(m_darkTheme);
    m_newModuleBtn->SetToolTip(wxString::FromUTF8("新建扩展 .md 规则模块（下次审查或同步自动生效）"));
    m_newModuleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { createNewModule(); });
    sideHdr->Add(m_newModuleBtn, 0, wxALIGN_CENTER_VERTICAL);
    sideOuter->Add(sideHdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(11));

    m_fileListScroll = new wxScrolledWindow(
        m_sidebarCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxNO_BORDER);
    m_fileListScroll->SetBackgroundColour(cardBg);
    m_fileListScroll->SetScrollRate(0, FromDIP(14));
    m_fileListScroll->SetSizer(new wxBoxSizer(wxVERTICAL));
    sideOuter->Add(m_fileListScroll, 1, wxEXPAND | wxALL, FromDIP(8));

    m_sidebarCard->SetSizer(sideOuter);
    mainRow->Add(m_sidebarCard, 0, wxEXPAND | wxRIGHT, FromDIP(10));

    // 2B. Right Workspace (Toolbar + Merge Conflict Banner + Markdown Editor)
    m_editorCard = new lixteen::wb::MacCardPanel(this, 11);
    m_editorCard->SetCardColours(cardBg, pal.hairline);
    auto* edOuter = new wxBoxSizer(wxVERTICAL);

    // Editor Top Toolbar: Find / Replace / Save / Sync / Restore
    auto* toolRow = new wxBoxSizer(wxHORIZONTAL);
    toolRow->Add(makeMiniInput(m_editorCard, "查找关键词 (Ctrl+F)...", 156, &m_findCtrl),
                 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
    toolRow->Add(makeMiniInput(m_editorCard, "替换为...", 116, &m_replaceCtrl),
                 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    m_findCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { findMatch(false); });
    m_findCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
        if (!m_editorCtrl || !m_findCountLbl) return;
        const wxString q = m_findCtrl->GetValue();
        if (q.IsEmpty())
        {
            m_findCountLbl->SetLabel(wxEmptyString);
            return;
        }
        const wxString hay = m_editorCtrl->GetValue().Lower();
        const wxString ndl = q.Lower();
        int cnt = 0;
        size_t pos = 0;
        while ((pos = hay.find(ndl, pos)) != wxString::npos)
        {
            ++cnt;
            pos += ndl.length();
        }
        m_findCountLbl->SetLabel(wxString::FromUTF8(cnt > 0 ? ("共 " + std::to_string(cnt) + " 处") : "无匹配"));
    });

    auto* findBtn = new lixteen::wb::MacToolbarButton(
        m_editorCard, wxID_ANY, wxString::FromUTF8("查找"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    findBtn->SetUseParentBg(true);
    findBtn->SetMinHeightDip(27);
    findBtn->ApplyTheme(m_darkTheme);
    findBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { findMatch(false); });
    toolRow->Add(findBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    auto* replBtn = new lixteen::wb::MacToolbarButton(
        m_editorCard, wxID_ANY, wxString::FromUTF8("替换"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    replBtn->SetUseParentBg(true);
    replBtn->SetMinHeightDip(27);
    replBtn->ApplyTheme(m_darkTheme);
    replBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { replaceCurrentOrNext(); });
    toolRow->Add(replBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    auto* replAllBtn = new lixteen::wb::MacToolbarButton(
        m_editorCard, wxID_ANY, wxString::FromUTF8("全替"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    replAllBtn->SetUseParentBg(true);
    replAllBtn->SetMinHeightDip(27);
    replAllBtn->ApplyTheme(m_darkTheme);
    replAllBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { replaceAllMatches(); });
    toolRow->Add(replAllBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_findCountLbl = makeLbl(m_editorCard, "", cardBg, pal.textSecondary, -1, false);
    toolRow->Add(m_findCountLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    toolRow->AddStretchSpacer(1);

    m_saveBtn = new lixteen::wb::MacToolbarButton(
        m_editorCard, wxID_ANY, wxString::FromUTF8("保存"),
        lixteen::wb::MacIconId::Save, lixteen::wb::MacButtonVariant::PrimaryAccent);
    m_saveBtn->SetUseParentBg(true);
    m_saveBtn->SetMinHeightDip(27);
    m_saveBtn->ApplyTheme(m_darkTheme);
    m_saveBtn->SetToolTip(wxString::FromUTF8("保存当前 Markdown 文件并立即热加载生效 (Ctrl+S)"));
    m_saveBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { (void)saveCurrentFile(false); });
    toolRow->Add(m_saveBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    m_syncMcpBtn = new lixteen::wb::MacToolbarButton(
        m_editorCard, wxID_ANY, wxString::FromUTF8("同步 agy/Codex"),
        lixteen::wb::MacIconId::Refresh, lixteen::wb::MacButtonVariant::TintedAccent);
    m_syncMcpBtn->SetUseParentBg(true);
    m_syncMcpBtn->SetMinHeightDip(27);
    m_syncMcpBtn->ApplyTheme(m_darkTheme);
    m_syncMcpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { syncMcpToClients(); });
    toolRow->Add(m_syncMcpBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    m_restoreBtn = new lixteen::wb::MacToolbarButton(
        m_editorCard, wxID_ANY, wxString::FromUTF8("恢复官方"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::DangerSoft);
    m_restoreBtn->SetUseParentBg(true);
    m_restoreBtn->SetMinHeightDip(27);
    m_restoreBtn->ApplyTheme(m_darkTheme);
    m_restoreBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { restoreCurrentToOfficial(); });
    toolRow->Add(m_restoreBtn, 0, wxALIGN_CENTER_VERTICAL);

    edOuter->Add(toolRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(11));

    // Conditional 3-Way Diff Merge Conflict Banner
    m_conflictCard = new lixteen::wb::MacCardPanel(m_editorCard, 9);
    m_conflictCard->SetCardColours(pal.accentVioletSoftBg, pal.accentViolet);
    auto* cfOuter = new wxBoxSizer(wxVERTICAL);

    auto* cfHdr = new wxBoxSizer(wxHORIZONTAL);
    m_conflictTitle = makeLbl(
        m_conflictCard,
        "检测到软件官方提示词有新版本更新，您的自定义内容已安全保留，请确认合并方式：",
        pal.accentVioletSoftBg, pal.accentVioletSoftFg, 0, true);
    cfHdr->Add(m_conflictTitle, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

    auto* btnSmart = new lixteen::wb::MacToolbarButton(
        m_conflictCard, wxID_ANY, wxString::FromUTF8("智能合并（保留我的+吸收新版）"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::PrimaryAccent);
    btnSmart->SetUseParentBg(true);
    btnSmart->SetMinHeightDip(26);
    btnSmart->ApplyTheme(m_darkTheme);
    btnSmart->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { resolveConflictSmartMerge(); });
    cfHdr->Add(btnSmart, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    auto* btnKeep = new lixteen::wb::MacToolbarButton(
        m_conflictCard, wxID_ANY, wxString::FromUTF8("仅保留我的"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    btnKeep->SetUseParentBg(true);
    btnKeep->SetMinHeightDip(26);
    btnKeep->ApplyTheme(m_darkTheme);
    btnKeep->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { resolveConflictKeepMine(); });
    cfHdr->Add(btnKeep, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    auto* btnOff = new lixteen::wb::MacToolbarButton(
        m_conflictCard, wxID_ANY, wxString::FromUTF8("采用官方新版"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::DangerSoft);
    btnOff->SetUseParentBg(true);
    btnOff->SetMinHeightDip(26);
    btnOff->ApplyTheme(m_darkTheme);
    btnOff->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { resolveConflictTakeOfficial(); });
    cfHdr->Add(btnOff, 0, wxALIGN_CENTER_VERTICAL);
    cfOuter->Add(cfHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    auto* diffGrid = new wxBoxSizer(wxHORIZONTAL);
    auto makeDiffCol = [&](const std::string& caption, const wxColour& borderCol, wxTextCtrl** outBox) {
        auto* col = new wxBoxSizer(wxVERTICAL);
        col->Add(makeLbl(m_conflictCard, caption, pal.accentVioletSoftBg, pal.textPrimary, -1, true),
                 0, wxBOTTOM, FromDIP(3));
        auto* wrap = new lixteen::wb::MacCardPanel(m_conflictCard, 6);
        wrap->SetCardColours(inputBg, borderCol);
        auto* wsz = new wxBoxSizer(wxVERTICAL);
        auto* box = new wxTextCtrl(wrap, wxID_ANY, wxEmptyString,
                                   wxDefaultPosition, FromDIP(wxSize(-1, 96)),
                                   wxTE_MULTILINE | wxTE_READONLY | wxBORDER_NONE);
        box->SetBackgroundColour(inputBg);
        box->SetForegroundColour(pal.textPrimary);
        box->SetFont(MakeMonoEditorFont(this, -1));
        wsz->Add(box, 1, wxEXPAND | wxALL, FromDIP(5));
        wrap->SetSizer(wsz);
        col->Add(wrap, 1, wxEXPAND);
        *outBox = box;
        return col;
    };
    diffGrid->Add(makeDiffCol("我的自定义版本（冲突段）", pal.accentBlue, &m_conflictLocal),
                  1, wxEXPAND | wxRIGHT, FromDIP(8));
    diffGrid->Add(makeDiffCol("软件官方新版（冲突段）", pal.accentGreen, &m_conflictOff),
                  1, wxEXPAND);
    cfOuter->Add(diffGrid, 0, wxEXPAND);

    auto* cfPad = new wxBoxSizer(wxVERTICAL);
    cfPad->Add(cfOuter, 1, wxEXPAND | wxALL, FromDIP(10));
    m_conflictCard->SetSizer(cfPad);
    m_conflictCard->Hide();
    edOuter->Add(m_conflictCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // Active file path + char/line metadata strip
    auto* metaRow = new wxBoxSizer(wxHORIZONTAL);
    m_filePathLbl = makeLbl(m_editorCard, "", cardBg, pal.textSecondary, -1, true);
    m_filePathLbl->SetFont(MakeMonoEditorFont(this, -1));
    metaRow->Add(m_filePathLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    m_fileMetaLbl = makeLbl(m_editorCard, "", cardBg, pal.textSecondary, -1, false);
    metaRow->Add(m_fileMetaLbl, 0, wxALIGN_CENTER_VERTICAL);
    edOuter->Add(metaRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    // Main Markdown Text Editor
    auto* edWrap = new lixteen::wb::MacCardPanel(m_editorCard, 8);
    edWrap->SetCardColours(inputBg, pal.hairline);
    auto* edWrapSz = new wxBoxSizer(wxVERTICAL);
    m_editorCtrl = new wxTextCtrl(
        edWrap, wxID_ANY, wxEmptyString,
        wxDefaultPosition, wxDefaultSize,
        wxTE_MULTILINE | wxTE_RICH2 | wxTE_PROCESS_TAB | wxBORDER_NONE);
    m_editorCtrl->SetBackgroundColour(inputBg);
    m_editorCtrl->SetForegroundColour(pal.textPrimary);
    m_editorCtrl->SetFont(MakeMonoEditorFont(this, 0));
    m_editorCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
        if (m_suppressTextEvt)
        {
            return;
        }
        if (!m_dirty)
        {
            m_dirty = true;
            rebuildFileListUi();
        }
        updateHeaderAndMetaUi();
    });
    edWrapSz->Add(m_editorCtrl, 1, wxEXPAND | wxALL, FromDIP(8));
    edWrap->SetSizer(edWrapSz);
    edOuter->Add(edWrap, 1, wxEXPAND | wxALL, FromDIP(10));

    m_editorCard->SetSizer(edOuter);
    mainRow->Add(m_editorCard, 1, wxEXPAND);

    root->Add(mainRow, 1, wxEXPAND | wxALL, FromDIP(12));

    // 3. Bottom Status & Close Bar
    auto* footRow = new wxBoxSizer(wxHORIZONTAL);
    m_statusLbl   = makeLbl(
        this,
        "提示：支持 Ctrl+S 即时保存生效、Ctrl+F 查找替换；软件升级时通过 .base/ 基线自动三方差异合并，绝不覆盖自定义规则。",
        outerBg, pal.textSecondary, -1, false);
    footRow->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

    auto* closeBtn = new lixteen::wb::MacToolbarButton(
        this, wxID_CANCEL, wxString::FromUTF8("关闭"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    closeBtn->SetUseParentBg(true);
    closeBtn->SetMinHeightDip(28);
    closeBtn->ApplyTheme(m_darkTheme);
    closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (confirmDiscardOrSaveIfDirty())
        {
            EndModal(wxID_OK);
        }
    });
    footRow->Add(closeBtn, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(footRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

    // Global Keyboard Shortcuts inside Prompt Studio
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& aEvt) {
        const int key = aEvt.GetKeyCode();
        if (aEvt.ControlDown() && (key == 'S' || key == 's'))
        {
            (void)saveCurrentFile(false);
            return;
        }
        if (aEvt.ControlDown() && (key == 'F' || key == 'f'))
        {
            if (m_findCtrl)
            {
                m_findCtrl->SetFocus();
                m_findCtrl->SelectAll();
            }
            return;
        }
        if (key == WXK_F3)
        {
            findMatch(aEvt.ShiftDown());
            return;
        }
        if (key == WXK_ESCAPE)
        {
            if (confirmDiscardOrSaveIfDirty())
            {
                EndModal(wxID_OK);
            }
            return;
        }
        aEvt.Skip();
    });

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& aEvt) {
        if (!confirmDiscardOrSaveIfDirty())
        {
            aEvt.Veto();
            return;
        }
        aEvt.Skip();
    });

    lixteen::wb::SyncWindowSubtreeExplorerTheme(this, m_darkTheme);
    SetSizer(root);
    SetMinSize(FromDIP(wxSize(840, 540)));

    const int    dispIdx  = wxDisplay::GetFromWindow(aParent ? aParent : static_cast<wxWindow*>(this));
    const wxRect workArea = wxDisplay(dispIdx != wxNOT_FOUND ? static_cast<unsigned>(dispIdx) : 0U).GetClientArea();
    const wxSize wantSz   = FromDIP(wxSize(1060, 700));
    const wxSize finalSz(
        workArea.GetWidth() > 0 ? std::min(wantSz.x, workArea.GetWidth() - FromDIP(48)) : wantSz.x,
        workArea.GetHeight() > 0 ? std::min(wantSz.y, workArea.GetHeight() - FromDIP(48)) : wantSz.y);
    SetSize(finalSz);
    if (aParent) CentreOnParent();
    else CentreOnScreen();

    loadSuite(m_suite);
}

std::filesystem::path LIXTEEN_PROMPT_STUDIO_DIALOG::resolveSuiteUserDir(
    lixteen::ai::PromptSuiteKind aSuite) const
{
    if (aSuite == lixteen::ai::PromptSuiteKind::Mcp)
    {
        auto p = lixteen::agent::GetUserMcpPromptOverrideRoot();
        return !p.empty() ? p : lixteen::agent::ResolveBundledMcpPromptDir();
    }
    auto p = lixteen::ai::GetUserReviewPromptOverrideRoot();
    return !p.empty() ? p : lixteen::ai::ResolveBundledReviewPromptDir();
}

bool LIXTEEN_PROMPT_STUDIO_DIALOG::confirmDiscardOrSaveIfDirty()
{
    if (!m_dirty)
    {
        return true;
    }
    lixteen::wb::SequoiaActionDialogSpec spec;
    spec.title             = "当前规则文件有未保存的修改";
    spec.message           = "是否在离开前保存对当前 Markdown 文件的修改？";
    spec.icon              = lixteen::wb::SequoiaDialogIcon::Warning;
    spec.primary_label     = "保存并继续";
    spec.primary_variant   = lixteen::wb::MacButtonVariant::PrimaryAccent;
    spec.secondary_label   = "放弃修改";
    spec.secondary_variant = lixteen::wb::MacButtonVariant::DangerSoft;
    spec.cancel_label      = "取消";
    spec.default_to_cancel = false;
    const auto res = lixteen::wb::ShowSequoiaActionDialog(this, spec);
    if (res.action == lixteen::wb::SequoiaDialogAction::Cancel)
    {
        return false;
    }
    if (res.action == lixteen::wb::SequoiaDialogAction::Primary)
    {
        return saveCurrentFile(false);
    }
    m_dirty = false;
    return true;
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::loadSuite(
    lixteen::ai::PromptSuiteKind aSuite,
    const std::string&           aSelectRelPath)
{
    m_suite     = aSuite;
    m_activeDir = resolveSuiteUserDir(aSuite);
    m_dirty     = false;
    m_entries.clear();
    m_lastSummary = {};

    if (m_suiteSeg)
    {
        m_suiteSeg->SetSelectedIndex(aSuite == lixteen::ai::PromptSuiteKind::Mcp ? 1 : 0);
    }
    if (m_syncMcpBtn)
    {
        m_syncMcpBtn->Show(aSuite == lixteen::ai::PromptSuiteKind::Mcp);
    }

    std::string err;
    if (!m_activeDir.empty())
    {
        if (!lixteen::ai::SyncAndListPromptSuite(aSuite, m_activeDir, m_entries, &m_lastSummary, &err))
        {
            setStatusToast(err.empty() ? "加载提示词目录失败" : err, true);
        }
    }

    int targetIdx = 0;
    if (!aSelectRelPath.empty())
    {
        for (int i = 0; i < static_cast<int>(m_entries.size()); ++i)
        {
            if (m_entries[static_cast<std::size_t>(i)].rel_path == aSelectRelPath)
            {
                targetIdx = i;
                break;
            }
        }
    }
    else
    {
        // Auto-focus first PendingConflict file if software upgrade detected a conflict!
        for (int i = 0; i < static_cast<int>(m_entries.size()); ++i)
        {
            if (m_entries[static_cast<std::size_t>(i)].status == lixteen::ai::PromptFileStatus::PendingConflict)
            {
                targetIdx = i;
                break;
            }
        }
    }

    m_selectedIdx = -1;
    if (!m_entries.empty())
    {
        selectFileIndex(targetIdx, false);  // selectFileIndex already calls rebuildFileListUi()!
    }
    else
    {
        rebuildFileListUi();
        if (m_editorCtrl)
        {
            m_suppressTextEvt = true;
            m_editorCtrl->Clear();
            m_suppressTextEvt = false;
        }
    }

    if (m_lastSummary.conflict_count > 0)
    {
        setStatusToast(
            "⚡ 检测到软件官方提示词更新，有 " + std::to_string(m_lastSummary.conflict_count) +
            " 个文件存在同行冲突（您的自定义改动已完整保留，请在上方选择合并方式）。");
    }
    else if (m_lastSummary.auto_merged_count > 0 || m_lastSummary.fast_forward_count > 0)
    {
        setStatusToast(
            "✅ 已完成软件更新差异同步：自动三方合并 " + std::to_string(m_lastSummary.auto_merged_count) +
            " 项，无感更新未改文件 " + std::to_string(m_lastSummary.fast_forward_count) + " 项。");
    }
    updateHeaderAndMetaUi();
    if (m_editorCard) m_editorCard->Layout();
    Layout();
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::rebuildFileListUi()
{
    if (!m_fileListScroll)
    {
        return;
    }
    const LIXTEEN_THEME_MODE           mode   = LixteenGetActiveThemeMode();
    const lixteen::wb::MacThemePalette pal    = lixteen::wb::GetMacPalette(mode);
    const wxColour                     cardBg = m_darkTheme ? pal.subBarBg : pal.surfaceBg;
    const wxColour                     itemBg = m_darkTheme ? pal.surfaceBg : pal.chromeBg;

    m_fileListScroll->Freeze();
    m_fileListScroll->DestroyChildren();
    auto* listSz = dynamic_cast<wxBoxSizer*>(m_fileListScroll->GetSizer());
    if (!listSz)
    {
        listSz = new wxBoxSizer(wxVERTICAL);
        m_fileListScroll->SetSizer(listSz);
    }

    for (int i = 0; i < static_cast<int>(m_entries.size()); ++i)
    {
        const auto& e      = m_entries[static_cast<std::size_t>(i)];
        const bool  isSel  = (i == m_selectedIdx);
        const bool  isDirt = (isSel && m_dirty);

        auto* rowCard = new lixteen::wb::MacCardPanel(m_fileListScroll, 8);
        const wxColour bg  = isSel ? pal.accentBlueSoftBg : itemBg;
        const wxColour brd = isSel ? pal.accentBlue : pal.hairline;
        rowCard->SetCardColours(bg, brd);
        rowCard->SetCursor(wxCursor(wxCURSOR_HAND));

        auto* rowOuter = new wxBoxSizer(wxVERTICAL);
        auto* topLine  = new wxBoxSizer(wxHORIZONTAL);

        auto* titleLbl = new wxStaticText(rowCard, wxID_ANY, wxString::FromUTF8(e.display_title));
        titleLbl->SetBackgroundColour(bg);
        titleLbl->SetForegroundColour(isSel ? pal.accentBlueSoftFg : pal.textPrimary);
        wxFont tf = GetFont();
        if (isSel) tf.SetWeight(wxFONTWEIGHT_BOLD);
        titleLbl->SetFont(tf);
        topLine->Add(titleLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        const std::string pillStr = StatusPillText(e.status, isDirt);
        wxColour          pillFg  = pal.accentGreenSoftFg;
        if (isDirt)
        {
            pillFg = pal.accentAmberSoftFg;
        }
        else if (e.status == lixteen::ai::PromptFileStatus::PendingConflict)
        {
            pillFg = pal.accentVioletSoftFg;
        }
        else if (e.status == lixteen::ai::PromptFileStatus::Customized ||
                 e.status == lixteen::ai::PromptFileStatus::UserAdded)
        {
            pillFg = pal.accentBlueSoftFg;
        }

        auto* statusLbl = new wxStaticText(rowCard, wxID_ANY, wxString::FromUTF8(pillStr));
        statusLbl->SetBackgroundColour(bg);
        statusLbl->SetForegroundColour(pillFg);
        LixteenSetWindowFontRole(statusLbl, LIXTEEN_FONT_ROLE::BADGE_MICRO);
        topLine->Add(statusLbl, 0, wxALIGN_CENTER_VERTICAL);
        rowOuter->Add(topLine, 0, wxEXPAND | wxBOTTOM, FromDIP(2));

        auto* pathLbl = new wxStaticText(rowCard, wxID_ANY, wxString::FromUTF8(e.rel_path));
        pathLbl->SetBackgroundColour(bg);
        pathLbl->SetForegroundColour(pal.textSecondary);
        pathLbl->SetFont(MakeMonoEditorFont(this, -2));
        rowOuter->Add(pathLbl, 0, wxEXPAND);

        auto* padSz = new wxBoxSizer(wxVERTICAL);
        padSz->Add(rowOuter, 1, wxEXPAND | wxALL, FromDIP(8));
        rowCard->SetSizer(padSz);

        auto bindClick = [this, i](wxWindow* w) {
            w->SetCursor(wxCursor(wxCURSOR_HAND));
            w->Bind(wxEVT_LEFT_DOWN, [this, i](wxMouseEvent&) { selectFileIndex(i, true); });
        };
        bindClick(rowCard);
        bindClick(titleLbl);
        bindClick(statusLbl);
        bindClick(pathLbl);

        listSz->Add(rowCard, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
    }

    m_fileListScroll->SetBackgroundColour(cardBg);
    m_fileListScroll->Layout();
    m_fileListScroll->FitInside();
    m_fileListScroll->Thaw();
    m_fileListScroll->Refresh();
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::selectFileIndex(int aIndex, bool aPromptIfDirty)
{
    if (aIndex < 0 || static_cast<std::size_t>(aIndex) >= m_entries.size())
    {
        return;
    }
    if (aIndex == m_selectedIdx)
    {
        return;
    }
    if (aPromptIfDirty && !confirmDiscardOrSaveIfDirty())
    {
        return;
    }

    m_selectedIdx = aIndex;
    m_dirty       = false;
    const auto& entry = m_entries[static_cast<std::size_t>(m_selectedIdx)];

    if (m_editorCtrl)
    {
        m_suppressTextEvt = true;
        m_editorCtrl->ChangeValue(wxString::FromUTF8(entry.local_content));
        m_editorCtrl->SetInsertionPoint(0);
        m_suppressTextEvt = false;
    }
    if (m_restoreBtn)
    {
        m_restoreBtn->Enable(entry.is_canonical);
    }

    rebuildFileListUi();
    updateConflictBannerUi();
    updateHeaderAndMetaUi();
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::updateHeaderAndMetaUi()
{
    int conflicts = 0;
    int customCnt = 0;
    for (const auto& e : m_entries)
    {
        if (e.status == lixteen::ai::PromptFileStatus::PendingConflict) ++conflicts;
        if (e.status == lixteen::ai::PromptFileStatus::Customized ||
            e.status == lixteen::ai::PromptFileStatus::UserAdded) ++customCnt;
    }

    if (m_suiteBadge)
    {
        if (conflicts > 0)
        {
            m_suiteBadge->SetBadge(
                wxString::FromUTF8(std::to_string(conflicts) + " 项官方更新待合并"),
                lixteen::wb::MacBadgeTone::Warning, true);
        }
        else if (customCnt > 0)
        {
            m_suiteBadge->SetBadge(
                wxString::FromUTF8("已生效 · " + std::to_string(customCnt) + " 项自定义"),
                lixteen::wb::MacBadgeTone::Accent, true);
        }
        else
        {
            m_suiteBadge->SetBadge(
                wxString::FromUTF8("与官方最新规则同步"),
                lixteen::wb::MacBadgeTone::Success, true);
        }
    }

    if (m_selectedIdx >= 0 && static_cast<std::size_t>(m_selectedIdx) < m_entries.size())
    {
        const auto& e = m_entries[static_cast<std::size_t>(m_selectedIdx)];
        if (m_filePathLbl)
        {
            const std::string prefix =
                (m_suite == lixteen::ai::PromptSuiteKind::Mcp) ? "prompts/mcp/" : "prompts/review/";
            m_filePathLbl->SetLabel(wxString::FromUTF8(prefix + e.rel_path + (m_dirty ? "  ● 未保存" : "")));
        }
        if (m_fileMetaLbl && m_editorCtrl)
        {
            const wxString    val   = m_editorCtrl->GetValue();
            const std::size_t lines = CountLines(val);
            m_fileMetaLbl->SetLabel(wxString::FromUTF8(
                std::to_string(lines) + " 行 · " + std::to_string(val.length()) + " 字符 · 修改保存即时生效"));
        }
    }
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::updateConflictBannerUi()
{
    if (!m_conflictCard)
    {
        return;
    }
    const bool hasConflict =
        (m_selectedIdx >= 0 &&
         static_cast<std::size_t>(m_selectedIdx) < m_entries.size() &&
         m_entries[static_cast<std::size_t>(m_selectedIdx)].status ==
             lixteen::ai::PromptFileStatus::PendingConflict);

    m_conflictCard->Show(hasConflict);
    if (hasConflict)
    {
        const auto& e = m_entries[static_cast<std::size_t>(m_selectedIdx)];
        if (m_conflictTitle)
        {
            const int cnt = std::max(1, e.merge_result.conflict_count);
            m_conflictTitle->SetLabel(wxString::FromUTF8(
                "检测到官方规则更新（" + std::to_string(cnt) +
                " 处同行差异），您的自定义内容已安全保留，请一键选择处理方式："));
        }
        std::ostringstream localDiff;
        std::ostringstream offDiff;
        if (!e.merge_result.conflicts.empty())
        {
            for (std::size_t i = 0; i < e.merge_result.conflicts.size(); ++i)
            {
                const auto& h = e.merge_result.conflicts[i];
                if (i > 0)
                {
                    localDiff << "\n---\n";
                    offDiff << "\n---\n";
                }
                localDiff << "[第 " << h.base_start_line << " 行附近]\n" << h.local_text;
                offDiff << "[第 " << h.base_start_line << " 行附近]\n" << h.incoming_text;
            }
        }
        else
        {
            localDiff << e.local_content;
            offDiff << e.official_content;
        }
        if (m_conflictLocal) m_conflictLocal->ChangeValue(wxString::FromUTF8(localDiff.str()));
        if (m_conflictOff) m_conflictOff->ChangeValue(wxString::FromUTF8(offDiff.str()));
    }
    if (m_editorCard)
    {
        m_editorCard->Layout();
    }
    Layout();
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::setStatusToast(const std::string& aMsg, bool aIsError)
{
    if (!m_statusLbl)
    {
        return;
    }
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(LixteenGetActiveThemeMode());
    m_statusLbl->SetForegroundColour(aIsError ? pal.accentRed : pal.textSecondary);
    m_statusLbl->SetLabel(wxString::FromUTF8(aMsg));
    m_statusLbl->Refresh();
}

bool LIXTEEN_PROMPT_STUDIO_DIALOG::saveCurrentFile(bool aUpdateBaseToOfficial)
{
    if (m_selectedIdx < 0 || static_cast<std::size_t>(m_selectedIdx) >= m_entries.size() || !m_editorCtrl)
    {
        return false;
    }
    auto&             entry   = m_entries[static_cast<std::size_t>(m_selectedIdx)];
    const std::string content = lixteen::ai::NormalizePromptText(SafeUtf8(m_editorCtrl->GetValue()));
    std::string       err;
    if (!lixteen::ai::SavePromptFileContent(
            m_suite, m_activeDir, entry.rel_path, content, aUpdateBaseToOfficial, &err))
    {
        setStatusToast(err.empty() ? "保存失败" : err, true);
        return false;
    }

    entry.local_content = content;
    if (aUpdateBaseToOfficial)
    {
        entry.base_content = entry.official_content;
    }
    if (!entry.is_canonical)
    {
        entry.status = lixteen::ai::PromptFileStatus::UserAdded;
    }
    else if (content == entry.official_content)
    {
        entry.status = lixteen::ai::PromptFileStatus::OfficialSynced;
    }
    else if (aUpdateBaseToOfficial || entry.status != lixteen::ai::PromptFileStatus::PendingConflict)
    {
        entry.status = lixteen::ai::PromptFileStatus::Customized;
    }
    m_dirty = false;
    rebuildFileListUi();
    updateConflictBannerUi();
    updateHeaderAndMetaUi();
    setStatusToast("✅ 已保存 " + entry.rel_path + "，下一次 AI 审查或同步立即热加载生效。");
    return true;
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::findMatch(bool aBackward)
{
    if (!m_findCtrl || !m_editorCtrl)
    {
        return;
    }
    const wxString query = m_findCtrl->GetValue();
    if (query.IsEmpty())
    {
        return;
    }
    const wxString hay = m_editorCtrl->GetValue().Lower();
    const wxString ndl = query.Lower();
    long           selFrom = 0;
    long           selTo   = 0;
    m_editorCtrl->GetSelection(&selFrom, &selTo);

    size_t pos = wxString::npos;
    if (!aBackward)
    {
        const size_t start = static_cast<size_t>(std::max<long>(0, selTo));
        pos = hay.find(ndl, start);
        if (pos == wxString::npos)
        {
            pos = hay.find(ndl, 0);
        }
    }
    else
    {
        if (selFrom > 0)
        {
            pos = hay.rfind(ndl, static_cast<size_t>(selFrom - 1));
        }
        if (pos == wxString::npos)
        {
            pos = hay.rfind(ndl);
        }
    }

    if (pos != wxString::npos)
    {
        m_editorCtrl->SetFocus();
        m_editorCtrl->SetSelection(static_cast<long>(pos), static_cast<long>(pos + ndl.length()));
        m_editorCtrl->ShowPosition(static_cast<long>(pos));
    }
    else
    {
        setStatusToast("未找到关键词「" + SafeUtf8(query) + "」。");
    }
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::replaceCurrentOrNext()
{
    if (!m_findCtrl || !m_replaceCtrl || !m_editorCtrl)
    {
        return;
    }
    const wxString query = m_findCtrl->GetValue();
    if (query.IsEmpty())
    {
        return;
    }
    const wxString repl = m_replaceCtrl->GetValue();
    long           selFrom = 0;
    long           selTo   = 0;
    m_editorCtrl->GetSelection(&selFrom, &selTo);
    const wxString selected = m_editorCtrl->GetStringSelection();
    if (selected.Lower() == query.Lower() && selTo > selFrom)
    {
        m_editorCtrl->Replace(selFrom, selTo, repl);
        m_editorCtrl->SetSelection(selFrom, selFrom + static_cast<long>(repl.length()));
        setStatusToast("已替换当前匹配项。");
    }
    findMatch(false);
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::replaceAllMatches()
{
    if (!m_findCtrl || !m_replaceCtrl || !m_editorCtrl)
    {
        return;
    }
    const wxString query = m_findCtrl->GetValue();
    if (query.IsEmpty())
    {
        return;
    }
    const wxString repl = m_replaceCtrl->GetValue();
    wxString       text = m_editorCtrl->GetValue();
    const wxString lowQ = query.Lower();
    wxString       out;
    out.reserve(text.length());
    size_t pos = 0;
    int    cnt = 0;
    const wxString lowText = text.Lower();
    while (pos < text.length())
    {
        const size_t hit = lowText.find(lowQ, pos);
        if (hit == wxString::npos)
        {
            out += text.Mid(pos);
            break;
        }
        out += text.Mid(pos, hit - pos);
        out += repl;
        pos = hit + query.length();
        ++cnt;
    }
    if (cnt > 0)
    {
        m_editorCtrl->SetValue(out);
        setStatusToast("已全部替换 " + std::to_string(cnt) + " 处匹配项（请按 Ctrl+S 保存）。");
    }
    else
    {
        setStatusToast("未找到可替换的关键词。");
    }
}

std::string LIXTEEN_PROMPT_STUDIO_DIALOG::promptNewModuleNameDialog()
{
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(LixteenGetActiveThemeMode());
    wxDialog dlg(this, wxID_ANY, wxString::FromUTF8("新建自定义规则模块 (.md)"),
                 wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX);
    dlg.SetName(wxS("LixteenSkipTheme"));
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, pal.dark);
    dlg.SetBackgroundColour(pal.chromeBg);

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* hint = new wxStaticText(
        &dlg, wxID_ANY,
        wxString::FromUTF8(
            m_suite == lixteen::ai::PromptSuiteKind::Mcp
                ? "输入新 MCP 参考模块文件名（将创建于 skill/references/*.md 并自动同步）："
                : "输入新审查规则模块文件名（将创建于 prompts/review/*.md 并自动加载）："));
    hint->SetBackgroundColour(pal.chromeBg);
    hint->SetForegroundColour(pal.textPrimary);
    root->Add(hint, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    auto* wrap = new lixteen::wb::MacCardPanel(&dlg, 7);
    wrap->SetCardColours(pal.dark ? pal.surfaceBg : pal.inputBg, pal.accent);
    auto* wsz = new wxBoxSizer(wxHORIZONTAL);
    auto* inp = new wxTextCtrl(
        wrap, wxID_ANY,
        wxString::FromUTF8(m_suite == lixteen::ai::PromptSuiteKind::Mcp ? "50_custom_playbook" : "40_company_rules"),
        wxDefaultPosition, FromDIP(wxSize(340, -1)), wxBORDER_NONE | wxTE_PROCESS_ENTER);
    inp->SetBackgroundColour(pal.dark ? pal.surfaceBg : pal.inputBg);
    inp->SetForegroundColour(pal.textPrimary);
    wsz->Add(inp, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));
    wrap->SetSizer(wsz);
    wrap->SetMinSize(FromDIP(wxSize(360, 30)));
    root->Add(wrap, 0, wxEXPAND | wxALL, FromDIP(14));

    auto* row = new wxBoxSizer(wxHORIZONTAL);
    row->AddStretchSpacer(1);
    auto* cancelBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(28);
    cancelBtn->ApplyTheme(pal.dark);
    cancelBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    row->Add(cancelBtn, 0, wxRIGHT, FromDIP(6));

    auto* okBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8("创建模块"),
        lixteen::wb::MacIconId::Save, lixteen::wb::MacButtonVariant::PrimaryAccent);
    okBtn->SetUseParentBg(true);
    okBtn->SetMinHeightDip(28);
    okBtn->ApplyTheme(pal.dark);
    okBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    inp->Bind(wxEVT_TEXT_ENTER, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    row->Add(okBtn, 0);
    root->Add(row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(14));

    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, pal.dark);
    dlg.SetSizerAndFit(root);
    dlg.CentreOnParent();
    inp->SetFocus();
    inp->SelectAll();
    if (dlg.ShowModal() == wxID_OK)
    {
        return lixteen::util::TrimAscii(SafeUtf8(inp->GetValue()));
    }
    return {};
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::createNewModule()
{
    if (!confirmDiscardOrSaveIfDirty())
    {
        return;
    }
    const std::string stem = promptNewModuleNameDialog();
    if (stem.empty())
    {
        return;
    }
    std::string createdRel;
    std::string err;
    if (!lixteen::ai::CreateCustomPromptModule(m_suite, m_activeDir, stem, "", &createdRel, &err))
    {
        setStatusToast(err.empty() ? "创建模块失败" : err, true);
        return;
    }
    loadSuite(m_suite, createdRel);
    setStatusToast("✅ 已新建自定义规则模块 " + createdRel + "，编辑保存后立即生效。");
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::restoreCurrentToOfficial()
{
    if (m_selectedIdx < 0 || static_cast<std::size_t>(m_selectedIdx) >= m_entries.size())
    {
        return;
    }
    const auto& entry = m_entries[static_cast<std::size_t>(m_selectedIdx)];
    if (!entry.is_canonical)
    {
        return;
    }
    lixteen::wb::SequoiaActionDialogSpec spec;
    spec.title             = "恢复为软件官方默认规则";
    spec.message           = "确定将「" + entry.rel_path + "」恢复为当前软件内置的官方最新版本吗？\n\n您对该文件的自定义修改将被替换。";
    spec.icon              = lixteen::wb::SequoiaDialogIcon::Warning;
    spec.primary_label     = "确认恢复官方";
    spec.primary_variant   = lixteen::wb::MacButtonVariant::DangerSoft;
    spec.cancel_label      = "取消";
    spec.default_to_cancel = true;
    if (lixteen::wb::ShowSequoiaActionDialog(this, spec).action != lixteen::wb::SequoiaDialogAction::Primary)
    {
        return;
    }

    std::string err;
    if (!lixteen::ai::RestorePromptFileToOfficial(m_suite, m_activeDir, entry.rel_path, &err))
    {
        setStatusToast(err.empty() ? "恢复失败" : err, true);
        return;
    }
    const std::string keepRel = entry.rel_path;
    loadSuite(m_suite, keepRel);
    setStatusToast("✅ 已将 " + keepRel + " 恢复为软件官方最新版本。");
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::syncMcpToClients()
{
    if (m_dirty && !saveCurrentFile(false))
    {
        return;
    }
    if (!m_host)
    {
        setStatusToast("已保存模板（独立预览模式下未连接外部客户端）。");
        return;
    }
    std::string agyErr;
    std::string codexErr;
    const bool  agyOk   = m_host->SyncAntigravityPluginAndMcpSilent(&agyErr);
    const bool  codexOk = m_host->SyncCodexMcpConfigSilent(&codexErr);
    std::string msg     = "✅ 已热同步 MCP 规范模板：";
    msg += agyOk ? "Antigravity(✓) " : "Antigravity(跳过) ";
    msg += codexOk ? "Codex(✓)" : "Codex(跳过)";
    setStatusToast(msg, !agyOk && !codexOk);
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::openCurrentFolderInExplorer()
{
    if (!m_activeDir.empty())
    {
        wxLaunchDefaultApplication(lixteen::wb::PathToWx(m_activeDir));
    }
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::resolveConflictSmartMerge()
{
    if (m_selectedIdx < 0 || static_cast<std::size_t>(m_selectedIdx) >= m_entries.size() || !m_editorCtrl)
    {
        return;
    }
    const auto& entry  = m_entries[static_cast<std::size_t>(m_selectedIdx)];
    const std::string combined = !entry.merge_result.smart_combined_text.empty()
                                     ? entry.merge_result.smart_combined_text
                                     : entry.local_content;
    m_suppressTextEvt = true;
    m_editorCtrl->ChangeValue(wxString::FromUTF8(combined));
    m_suppressTextEvt = false;
    if (saveCurrentFile(true))
    {
        setStatusToast("✅ 已完成三方智能合并（保留您的自定义修改 + 吸收官方新增条款）并更新 .base/ 基线！");
    }
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::resolveConflictKeepMine()
{
    if (saveCurrentFile(true))
    {
        setStatusToast("✅ 已保留您的自定义版本并更新 .base/ 基线，后续官方更新将继续基于当前版本三方合并。");
    }
}

void LIXTEEN_PROMPT_STUDIO_DIALOG::resolveConflictTakeOfficial()
{
    if (m_selectedIdx < 0 || static_cast<std::size_t>(m_selectedIdx) >= m_entries.size() || !m_editorCtrl)
    {
        return;
    }
    const auto& entry = m_entries[static_cast<std::size_t>(m_selectedIdx)];
    m_suppressTextEvt = true;
    m_editorCtrl->ChangeValue(wxString::FromUTF8(entry.official_content));
    m_suppressTextEvt = false;
    if (saveCurrentFile(true))
    {
        setStatusToast("✅ 已采用软件官方最新版本并同步 .base/ 基线。");
    }
}
