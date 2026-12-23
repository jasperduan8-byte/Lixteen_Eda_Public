#include "kicad_wb/lixteen_agent_pane.h"
#include "kicad_wb/lixteen_ai_http_curl.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/ai/ai_check_engine.h"

#include <wx/app.h>
#include <wx/dirdlg.h>
#include <wx/filedlg.h>
#include <wx/scrolwin.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/weakref.h>
#include <wx/wrapsizer.h>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <thread>

namespace
{

using lixteen::wb::SafeUtf8;

double ColourLuminance(const wxColour& c)
{
    return 0.299 * static_cast<double>(c.Red()) +
           0.587 * static_cast<double>(c.Green()) +
           0.114 * static_cast<double>(c.Blue());
}

bool IsWhiteBg(const wxColour& c)
{
    return c.IsOk() && c.Red() >= 245 && c.Green() >= 245 && c.Blue() >= 245;
}

bool IsEyeCareBg(const wxColour& c)
{
    return c.IsOk() && c.Red() >= 225 && c.Red() <= 248 &&
           c.Green() >= 232 && c.Green() <= 252 &&
           c.Blue() >= 225 && c.Blue() <= 248 &&
           c.Green() >= c.Red();
}

bool IsDarkBg(const wxColour& c)
{
    return c.IsOk() && c.Red() <= 40 && c.Green() <= 45 && c.Blue() <= 55;
}

std::string FormatRgb(const wxColour& c)
{
    if (!c.IsOk())
    {
        return "invalid";
    }
    std::ostringstream oss;
    oss << "(" << static_cast<int>(c.Red()) << ","
        << static_cast<int>(c.Green()) << ","
        << static_cast<int>(c.Blue()) << ")";
    return oss.str();
}

wxString FormatCompactModelLabel(const lixteen::ai::AiEndpointConfig& cfg)
{
    if (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop)
    {
        return wxString::FromUTF8(
            lixteen::ai::FormatAntigravityPlanAndSpeedLabel(cfg.model, true));
    }
    if (cfg.provider == lixteen::ai::AiProviderKind::CodexCli)
    {
        return wxString::FromUTF8(
            lixteen::ai::FormatCodexPlanAndSpeedLabel(cfg.model, true));
    }

    const std::string& m         = cfg.model;
    std::string        shortName = m;
    if (m.empty() || m == "auto")
    {
        switch (cfg.provider)
        {
            case lixteen::ai::AiProviderKind::DeepSeek:
                shortName = "DeepSeek · 智能自动";
                break;
            case lixteen::ai::AiProviderKind::GoogleGemini:
                shortName = "Gemini · 智能自动";
                break;
            case lixteen::ai::AiProviderKind::AnthropicClaude:
                shortName = "Claude · 智能自动";
                break;
            case lixteen::ai::AiProviderKind::OpenAiCompatible:
                shortName = "OpenAI · 智能自动";
                break;
            default:
                shortName = "API · 智能自动";
                break;
        }
    }
    else if (m == "gemini-4-carbon")
    {
        shortName = "Gemini 4 Carbon";
    }
    else if (m == "gemini-4-neon")
    {
        shortName = "Gemini 4 Neon";
    }
    else if (m == "gemini-4-hydrogen")
    {
        shortName = "Gemini 4 Hydrogen";
    }
    else if (m == "gemini-4-argon")
    {
        shortName = "Gemini 4 Argon";
    }
    else if (m == "deepseek-v4.1")
    {
        shortName = "DeepSeek V4.1";
    }
    else if (m == "deepseek-v4.1-reasoner")
    {
        shortName = "DeepSeek V4.1 R";
    }
    else if (m == "deepseek-v4")
    {
        shortName = "DeepSeek V4";
    }
    else if (m == "deepseek-reasoner")
    {
        shortName = "DeepSeek R1";
    }
    else if (m == "deepseek-chat")
    {
        shortName = "DeepSeek V3";
    }
    else if (m == "claude-opus-4-20250514")
    {
        shortName = "Claude Opus 4";
    }
    else if (m == "claude-sonnet-4-5")
    {
        shortName = "Claude Sonnet 4.5";
    }
    else if (m == "claude-sonnet-4-20250514")
    {
        shortName = "Claude Sonnet 4";
    }
    else if (m == "claude-haiku-4-5")
    {
        shortName = "Claude Haiku 4.5";
    }
    else if (m == "gpt-6.3-astra")
    {
        shortName = "GPT-6.3-Astra";
    }
    else if (m == "gpt-6.2-astra")
    {
        shortName = "GPT-6.2-Astra";
    }
    else if (m == "gpt-6.2-sol")
    {
        shortName = "GPT-6.2-Sol";
    }
    else if (m == "gpt-6.1-terra")
    {
        shortName = "GPT-6.1 Terra";
    }
    else if (m == "gpt-6.3")
    {
        shortName = "GPT-6.3";
    }
    else if (m == "gpt-5.4")
    {
        shortName = "GPT-5.4";
    }
    else if (m == "gpt-5.3-codex")
    {
        shortName = "GPT-5.3 Codex";
    }
    else if (m == "gpt-4.1")
    {
        shortName = "GPT-4.1";
    }

    if (shortName.size() > 26)
    {
        shortName = shortName.substr(0, 23) + "...";
    }
    return wxString::FromUTF8(shortName);
}

std::string PromptAgentSingleLineDialog(
    wxWindow* aParent,
    bool aDark,
    const char* aTitleZh,
    const char* aHintZh,
    const char* aOkZh,
    const std::string& aInitialValue)
{
    const auto pal = lixteen::wb::GetMacPalette(aDark);
    wxDialog dlg(aParent, wxID_ANY, wxString::FromUTF8(aTitleZh),
                 wxDefaultPosition, aParent->FromDIP(wxSize(420, 172)),
                 wxDEFAULT_DIALOG_STYLE);
    dlg.SetBackgroundColour(pal.chromeBg);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, aDark);

    auto* sz = new wxBoxSizer(wxVERTICAL);
    auto* hint = new wxStaticText(&dlg, wxID_ANY, wxString::FromUTF8(aHintZh));
    hint->SetForegroundColour(pal.textSecondary);
    hint->SetBackgroundColour(pal.chromeBg);
    sz->Add(hint, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(14));

    auto* card = new lixteen::wb::MacCardPanel(&dlg, 8);
    card->SetCardColours(pal.inputBg, pal.hairline);
    auto* cardSz = new wxBoxSizer(wxVERTICAL);
    auto* input = new wxTextCtrl(card, wxID_ANY, wxString::FromUTF8(aInitialValue),
                                 wxDefaultPosition, dlg.FromDIP(wxSize(-1, 26)),
                                 wxBORDER_NONE | wxTE_PROCESS_ENTER);
    input->SetBackgroundColour(pal.inputBg);
    input->SetForegroundColour(pal.textPrimary);
    cardSz->Add(input, 1, wxEXPAND | wxALL, dlg.FromDIP(6));
    card->SetSizer(cardSz);
    sz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(14));

    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    btnRow->AddStretchSpacer(1);
    auto* cancelBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(28);
    cancelBtn->ApplyTheme(aDark);
    cancelBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    btnRow->Add(cancelBtn, 0, wxRIGHT, dlg.FromDIP(6));

    auto* okBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8(aOkZh),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::PrimaryAccent);
    okBtn->SetUseParentBg(true);
    okBtn->SetMinHeightDip(28);
    okBtn->ApplyTheme(aDark);
    okBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    input->Bind(wxEVT_TEXT_ENTER, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    btnRow->Add(okBtn, 0);
    sz->Add(btnRow, 0, wxEXPAND | wxALL, dlg.FromDIP(14));

    dlg.SetSizer(sz);
    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, aDark);
    dlg.CentreOnParent();
    input->SetFocus();
    if (dlg.ShowModal() != wxID_OK)
    {
        return {};
    }
    std::string out = SafeUtf8(input->GetValue());
    const auto f = out.find_first_not_of(" \t\r\n");
    if (f == std::string::npos)
    {
        return {};
    }
    return out.substr(f, out.find_last_not_of(" \t\r\n") - f + 1);
}

std::string PromptAgentCustomModelDialog(
    wxWindow* aParent,
    bool aDark,
    const std::string& aInitialModel)
{
    return PromptAgentSingleLineDialog(
        aParent, aDark, "自定义模型 ID",
        "输入目标模型标识（如 deepseek-chat、gpt-6.3、gemini-4-carbon）：",
        "确定切换", aInitialModel);
}

}  // namespace

LIXTEEN_AGENT_PANE::~LIXTEEN_AGENT_PANE()
{
    if (m_aliveFlag)
    {
        m_aliveFlag->store(false);
    }
}

LIXTEEN_AGENT_PANE::LIXTEEN_AGENT_PANE(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                wxTAB_TRAVERSAL | wxNO_BORDER | wxCLIP_CHILDREN),
        m_host(aHost)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    buildTopControlRow(root);

    // Transcript inside rounded macOS surface card
    m_transcriptCard     = new lixteen::wb::MacCardPanel(this, 10);
    auto* transcriptBox  = new wxBoxSizer(wxVERTICAL);
    m_transcript         = new wxTextCtrl(
        m_transcriptCard, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(240, 175)),
        wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH2 | wxTE_WORDWRAP | wxBORDER_NONE);
    transcriptBox->Add(m_transcript, 1, wxEXPAND | wxALL, FromDIP(5));
    m_transcriptCard->SetSizer(transcriptBox);
    root->Add(m_transcriptCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));

    // Interactive Clickable Confirmation Choice Card (hidden until AI asks user to confirm choices)
    m_choiceCard = new lixteen::wb::MacCardPanel(this, 10);
    auto* choiceOuter = new wxBoxSizer(wxVERTICAL);
    {
        auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
        m_choiceTitleLabel = new wxStaticText(
            m_choiceCard, wxID_ANY, wxString::FromUTF8("请点选确认方案（已预选推荐项）"));
        wxFont tf = m_choiceTitleLabel->GetFont();
        tf.SetWeight(wxFONTWEIGHT_BOLD);
        m_choiceTitleLabel->SetFont(tf);
        hdrRow->Add(m_choiceTitleLabel, 1, wxALIGN_CENTER_VERTICAL);

        m_choiceCloseBtn = new lixteen::wb::MacToolbarButton(
            m_choiceCard, wxID_ANY, wxString::FromUTF8("收起"),
            lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
        m_choiceCloseBtn->SetUseParentBg(true);
        m_choiceCloseBtn->SetMinHeightDip(22);
        m_choiceCloseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { DismissChoiceCard(); });
        m_buttons.push_back(m_choiceCloseBtn);
        hdrRow->Add(m_choiceCloseBtn, 0, wxALIGN_CENTER_VERTICAL);
        choiceOuter->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(7));

        m_choiceScroll = new wxScrolledWindow(
            m_choiceCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxNO_BORDER);
        m_choiceScroll->SetScrollRate(0, FromDIP(14));
        m_choiceItemsSizer = new wxBoxSizer(wxVERTICAL);
        m_choiceScroll->SetSizer(m_choiceItemsSizer);
        choiceOuter->Add(m_choiceScroll, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        m_choiceNoteCtrl = new wxTextCtrl(
            m_choiceCard, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(-1, 26)),
            wxBORDER_THEME | wxTE_PROCESS_ENTER);
        LixteenSetWindowFontRole(m_choiceNoteCtrl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        m_choiceNoteCtrl->SetHint(wxString::FromUTF8("可选补充说明（留空则直接按所选发送）"));
        m_choiceNoteCtrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&)
        {
            submitChoiceSelections(false);
        });
        choiceOuter->Add(m_choiceNoteCtrl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        auto* actRow = new wxBoxSizer(wxHORIZONTAL);
        m_choiceRecBtn = new lixteen::wb::MacToolbarButton(
            m_choiceCard, wxID_ANY, wxString::FromUTF8("按推荐执行"),
            lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::TintedAccent);
        m_choiceRecBtn->SetUseParentBg(true);
        m_choiceRecBtn->SetMinHeightDip(26);
        m_choiceRecBtn->SetToolTip(wxString::FromUTF8("一键按所有推荐选项直接发送并继续执行"));
        m_choiceRecBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            submitChoiceSelections(true);
        });
        m_buttons.push_back(m_choiceRecBtn);
        actRow->Add(m_choiceRecBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        actRow->AddStretchSpacer(1);

        m_choiceConfirmBtn = new lixteen::wb::MacToolbarButton(
            m_choiceCard, wxID_ANY, wxString::FromUTF8("确认并继续"),
            lixteen::wb::MacIconId::RuleCheck, lixteen::wb::MacButtonVariant::PrimaryAccent);
        m_choiceConfirmBtn->SetUseParentBg(true);
        m_choiceConfirmBtn->SetMinHeightDip(26);
        m_choiceConfirmBtn->SetToolTip(wxString::FromUTF8("提交当前点选的方案与补充说明"));
        m_choiceConfirmBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            submitChoiceSelections(false);
        });
        m_buttons.push_back(m_choiceConfirmBtn);
        actRow->Add(m_choiceConfirmBtn, 0, wxALIGN_CENTER_VERTICAL);
        choiceOuter->Add(actRow, 0, wxEXPAND | wxALL, FromDIP(7));
    }
    m_choiceCard->SetSizer(choiceOuter);
    m_choiceCard->Hide();
    root->Add(m_choiceCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));

    // Concurrent Prompt Queue Tray (hidden when queue is empty)
    m_queueCard = new lixteen::wb::MacCardPanel(this, 8);
    auto* queueOuter = new wxBoxSizer(wxVERTICAL);
    {
        auto* qHdr = new wxBoxSizer(wxHORIZONTAL);
        m_queueTitleLabel = new wxStaticText(
            m_queueCard, wxID_ANY, wxString::FromUTF8("待执行队列 (0)"));
        LixteenSetWindowFontRole(m_queueTitleLabel, LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD);
        qHdr->Add(m_queueTitleLabel, 1, wxALIGN_CENTER_VERTICAL);

        m_queueActionBtn = new lixteen::wb::MacToolbarButton(
            m_queueCard, wxID_ANY, wxString::FromUTF8("全部整合"),
            lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::TintedAccent);
        m_queueActionBtn->SetUseParentBg(true);
        m_queueActionBtn->SetMinHeightDip(22);
        m_queueActionBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            if (!m_host || m_promptQueue.empty())
            {
                return;
            }
            if (m_busy)
            {
                std::vector<std::string> allQueued(m_promptQueue.begin(), m_promptQueue.end());
                std::string              inputExtra;
                if (m_input)
                {
                    inputExtra = SafeUtf8(m_input->GetValue());
                    if (inputExtra.find_first_not_of(" \t\r\n") != std::string::npos)
                    {
                        m_input->Clear();
                    }
                    else
                    {
                        inputExtra.clear();
                    }
                }
                m_promptQueue.clear();
                rebuildQueueCard();
                m_host->SteerAgentChatPrompt(inputExtra, allQueued);
            }
            else
            {
                const std::string nextP = PopNextQueuedPrompt();
                if (!nextP.empty())
                {
                    m_host->SendAgentChatPrompt(nextP);
                }
            }
        });
        m_buttons.push_back(m_queueActionBtn);
        qHdr->Add(m_queueActionBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_queueClearBtn = new lixteen::wb::MacToolbarButton(
            m_queueCard, wxID_ANY, wxString::FromUTF8("清空"),
            lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
        m_queueClearBtn->SetUseParentBg(true);
        m_queueClearBtn->SetMinHeightDip(22);
        m_queueClearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { ClearPromptQueue(); });
        m_buttons.push_back(m_queueClearBtn);
        qHdr->Add(m_queueClearBtn, 0, wxALIGN_CENTER_VERTICAL);
        queueOuter->Add(qHdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        m_queueScroll = new wxScrolledWindow(
            m_queueCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxNO_BORDER);
        m_queueScroll->SetScrollRate(0, FromDIP(12));
        m_queueListSizer = new wxBoxSizer(wxVERTICAL);
        m_queueScroll->SetSizer(m_queueListSizer);
        queueOuter->Add(m_queueScroll, 0, wxEXPAND | wxALL, FromDIP(5));
    }
    m_queueCard->SetSizer(queueOuter);
    m_queueCard->Hide();
    root->Add(m_queueCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));

    // Dynamic customizable single-row quick command bar (width-responsive, rebuilt from host user prefs)
    m_quickBarPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    m_quickBarSizer = new wxBoxSizer(wxHORIZONTAL);
    m_quickBarPanel->SetSizer(m_quickBarSizer);
    std::weak_ptr<std::atomic<bool>> quickBarAliveWeak = m_aliveFlag;
    m_quickBarPanel->Bind(wxEVT_SIZE, [this, quickBarAliveWeak](wxSizeEvent& aEvt)
    {
        aEvt.Skip();
        const int curW = m_quickBarPanel ? m_quickBarPanel->GetClientSize().x : 0;
        if (curW > 40 && std::abs(curW - m_lastQuickBarWidth) >= 6)
        {
            m_lastQuickBarWidth = curW;
            wxTheApp->CallAfter([this, quickBarAliveWeak]()
            {
                const auto alive = quickBarAliveWeak.lock();
                if (alive && alive->load() && m_quickBarPanel)
                {
                    RebuildQuickCommandBar();
                }
            });
        }
    });
    root->Add(m_quickBarPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(4));

    // Unified Rounded Composer Card: Hint + +资料/Undo/Clear top row -> Prominent 108dip input -> Footer + Send
    m_composerCard   = new lixteen::wb::MacCardPanel(this, 10);
    auto* compSizer  = new wxBoxSizer(wxVERTICAL);

    auto* compHdrRow = new wxBoxSizer(wxHORIZONTAL);
    // Dedicated label above m_input instead of SetHint() on multiline EDIT (avoids wxTextEntryHintData fg clobber)
    m_inputHintLabel = new wxStaticText(
        m_composerCard, wxID_ANY, wxString::FromUTF8("在此输入需求 (Enter 发送 · Ctrl+Enter 换行)"),
        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    LixteenSetWindowFontRole(m_inputHintLabel, LIXTEEN_FONT_ROLE::CAPTION);
    m_inputHintLabel->SetMinSize(wxSize(0, -1));
    compHdrRow->Add(m_inputHintLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_refBtn = new lixteen::wb::MacToolbarButton(
        m_composerCard, wxID_ANY, wxString::FromUTF8("+ 资料"),
        lixteen::wb::MacIconId::DocumentSheet, lixteen::wb::MacButtonVariant::QuickChip);
    m_refBtn->SetUseParentBg(true);
    m_refBtn->SetHasDropdown(true);
    m_refBtn->SetToolTip(wxString::FromUTF8("添加或管理引用资料文件、目录或芯片网页 URL"));
    m_refBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showReferenceMenu(); });
    m_buttons.push_back(m_refBtn);
    compHdrRow->Add(m_refBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));

    m_undoBtn = new lixteen::wb::MacToolbarButton(
        m_composerCard, wxID_ANY, wxString::FromUTF8("撤回"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_undoBtn->SetUseParentBg(true);
    m_undoBtn->SetToolTip(wxString::FromUTF8("撤销上一步修改"));
    m_undoBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->UndoLastAgentBatch();
        }
    });
    m_buttons.push_back(m_undoBtn);
    compHdrRow->Add(m_undoBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));

    m_clearBtn = new lixteen::wb::MacToolbarButton(
        m_composerCard, wxID_ANY, wxString::FromUTF8("清空"),
        lixteen::wb::MacIconId::DeleteEraser, lixteen::wb::MacButtonVariant::QuickChip);
    m_clearBtn->SetUseParentBg(true);
    m_clearBtn->SetToolTip(wxString::FromUTF8("清空当前对话记录"));
    m_clearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ClearAgentConversation();
        }
        else
        {
            ClearTranscript();
        }
    });
    m_buttons.push_back(m_clearBtn);
    compHdrRow->Add(m_clearBtn, 0, wxALIGN_CENTER_VERTICAL);
    compSizer->Add(compHdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(7));

    m_input = new wxTextCtrl(m_composerCard, wxID_ANY, wxEmptyString, wxDefaultPosition,
                             FromDIP(wxSize(-1, 108)), wxTE_MULTILINE | wxTE_WORDWRAP | wxTE_RICH2 | wxBORDER_NONE);
    LixteenSetWindowFontRole(m_input, LIXTEEN_FONT_ROLE::BODY_PRIMARY);
    m_input->SetToolTip(wxString::FromUTF8(
        "输入设计需求：Enter 发送，Ctrl+Enter 换行，Backspace 删除，Shift+Backspace 选中当前行；"
        "解析中 Enter 加入队列，Shift+Enter 立即整合发送"));
    m_input->Bind(wxEVT_SET_FOCUS, [this](wxFocusEvent& aEvt)
    {
        m_inputFocused = true;
        updateComposerBorder();
        aEvt.Skip();
    });
    m_input->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent& aEvt)
    {
        m_inputFocused = false;
        updateComposerBorder();
        aEvt.Skip();
    });
    m_input->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt)
    {
        const int  key  = aEvt.GetKeyCode();
        const bool ctrl = aEvt.ControlDown();
        const bool shft = aEvt.ShiftDown();
        const bool alt  = aEvt.AltDown();

        if ((key == WXK_RETURN || key == WXK_NUMPAD_ENTER) && !alt)
        {
            if (ctrl && !shft)
            {
                // Ctrl+Enter -> insert newline
                m_input->WriteText(wxS("\n"));
                return;
            }
            if (!ctrl && !shft)
            {
                // Enter -> send prompt (or enqueue while AI is busy)
                if (m_busy)
                {
                    enqueueInputPrompt();
                }
                else
                {
                    submitPrompt();
                }
                return;
            }
            if (shft)
            {
                if (m_busy)
                {
                    steerInputPromptNow();
                }
                else if (ctrl)
                {
                    submitPrompt();
                }
                else
                {
                    m_input->WriteText(wxS("\n"));
                }
                return;
            }
        }

        if (key == WXK_BACK && shft && !ctrl && !alt)
        {
            // Shift+Backspace -> inverse-select (highlight) the entire current logical line without deleting
#ifdef __WXMSW__
            if (HWND hwnd = static_cast<HWND>(m_input->GetHWND()))
            {
                DWORD selStart = 0;
                DWORD selEnd   = 0;
                ::SendMessageW(hwnd, EM_GETSEL,
                               reinterpret_cast<WPARAM>(&selStart),
                               reinterpret_cast<LPARAM>(&selEnd));
                const LRESULT lineIdx   = ::SendMessageW(hwnd, EM_LINEFROMCHAR, static_cast<WPARAM>(selEnd), 0);
                const LRESULT lineStart = ::SendMessageW(hwnd, EM_LINEINDEX, static_cast<WPARAM>(lineIdx), 0);
                if (lineStart >= 0)
                {
                    const LRESULT lineLen = ::SendMessageW(hwnd, EM_LINELENGTH, static_cast<WPARAM>(lineStart), 0);
                    ::SendMessageW(hwnd, EM_SETSEL,
                                   static_cast<WPARAM>(lineStart),
                                   static_cast<LPARAM>(lineStart + std::max<LRESULT>(0, lineLen)));
                    return;
                }
            }
#endif
            long col    = 0;
            long lineNo = 0;
            if (m_input->PositionToXY(m_input->GetInsertionPoint(), &col, &lineNo))
            {
                const long lineStart = m_input->XYToPosition(0, lineNo);
                const long lineLen   = std::max<long>(0L, m_input->GetLineLength(lineNo));
                if (lineStart >= 0)
                {
                    m_input->SetSelection(lineStart, lineStart + lineLen);
                    return;
                }
            }
            return;
        }

        aEvt.Skip();
    });
    m_input->Bind(wxEVT_CHAR, [this](wxKeyEvent& aEvt)
    {
        const int  key  = aEvt.GetKeyCode();
        const bool ctrl = aEvt.ControlDown();
        const bool shft = aEvt.ShiftDown();
        const bool alt  = aEvt.AltDown();

        // Swallow translated WM_CHAR(0x0D / 0x0A) for Enter / Ctrl+Enter and WM_CHAR(0x08) for
        // Shift+Backspace so RICHEDIT50W never inserts a duplicate newline or deletes the selected line.
        if (!alt && (key == WXK_RETURN || key == WXK_NUMPAD_ENTER || (key == 10 && ctrl)))
        {
            return;
        }
        if (key == WXK_BACK && shft && !ctrl && !alt)
        {
            return;
        }
        aEvt.Skip();
    });
    compSizer->Add(m_input, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(7));

    m_composerDivider = new wxPanel(m_composerCard, wxID_ANY, wxDefaultPosition, wxSize(-1, 1), wxNO_BORDER);
    m_composerDivider->SetMinSize(wxSize(-1, 1));
    compSizer->Add(m_composerDivider, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));

    auto* compFootRow = new wxBoxSizer(wxHORIZONTAL);
    m_footerHint      = new wxStaticText(m_composerCard, wxID_ANY,
                                         wxString::FromUTF8("支持引用资料与联网查芯片手册"),
                                         wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    LixteenSetWindowFontRole(m_footerHint, LIXTEEN_FONT_ROLE::CAPTION);
    m_footerHint->SetMinSize(wxSize(0, -1));
    compFootRow->Add(m_footerHint, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_queueAddBtn = new lixteen::wb::MacToolbarButton(
        m_composerCard, wxID_ANY, wxString::FromUTF8("+ 队列"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::TintedAccent);
    m_queueAddBtn->SetUseParentBg(true);
    m_queueAddBtn->SetMinHeightDip(28);
    m_queueAddBtn->SetToolTip(wxString::FromUTF8("加入提示词队列：当前任务完成后按顺序分步自动执行 (Enter)"));
    m_queueAddBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { enqueueInputPrompt(); });
    m_queueAddBtn->Hide();
    m_buttons.push_back(m_queueAddBtn);
    compFootRow->Add(m_queueAddBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_steerNowBtn = new lixteen::wb::MacToolbarButton(
        m_composerCard, wxID_ANY, wxString::FromUTF8("立即整合"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::PrimaryAccent);
    m_steerNowBtn->SetUseParentBg(true);
    m_steerNowBtn->SetMinHeightDip(28);
    m_steerNowBtn->SetToolTip(wxString::FromUTF8("立即发送并由 AI 整合当前任务与新需求后继续推进 (Shift+Enter)"));
    m_steerNowBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { steerInputPromptNow(); });
    m_steerNowBtn->Hide();
    m_buttons.push_back(m_steerNowBtn);
    compFootRow->Add(m_steerNowBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_sendStopBtn = new lixteen::wb::MacToolbarButton(
        m_composerCard, wxID_ANY, wxString::FromUTF8("发送"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::PrimaryAccent);
    m_sendStopBtn->SetUseParentBg(true);
    m_sendStopBtn->SetMinHeightDip(28);
    m_sendStopBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_busy)
        {
            if (m_host)
            {
                m_host->CancelAgentChatTurn();
            }
        }
        else
        {
            submitPrompt();
        }
    });
    m_buttons.push_back(m_sendStopBtn);
    compFootRow->Add(m_sendStopBtn, 0, wxALIGN_CENTER_VERTICAL);
    compSizer->Add(compFootRow, 0, wxEXPAND | wxALL, FromDIP(6));

    m_composerCard->SetSizer(compSizer);
    root->Add(m_composerCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

    SetSizer(root);
    SetMinSize(FromDIP(wxSize(240, 280)));
    std::weak_ptr<std::atomic<bool>> respAliveWeak = m_aliveFlag;
    Bind(wxEVT_SIZE, [this, respAliveWeak](wxSizeEvent& aEvt)
    {
        aEvt.Skip();
        const int curW = GetClientSize().x;
        if (curW > 40 && std::abs(curW - m_lastResponsiveW) >= 6)
        {
            m_lastResponsiveW = curW;
            wxTheApp->CallAfter([this, respAliveWeak]()
            {
                const auto alive = respAliveWeak.lock();
                if (alive && alive->load())
                {
                    updateResponsiveWidthLayout(GetClientSize().x, false);
                }
            });
        }
    });
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt)
    {
        aEvt.Skip();
        m_lastQuickBarWidth = -1;
        RebuildQuickCommandBar();
        updateResponsiveWidthLayout(GetClientSize().x, true);
    });
    const bool initDark = m_host ? m_host->IsDarkWorkbenchTheme() : true;
    m_darkTheme         = initDark;
    RebuildQuickCommandBar();
    ApplyTheme(initDark);
    AppendSystemLine("AI 助手已就绪。");
    RefreshPaneState();
}

void LIXTEEN_AGENT_PANE::RebuildQuickCommandBar()
{
    if (!m_quickBarPanel || !m_quickBarSizer)
    {
        return;
    }

    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_darkTheme);
    m_quickBarPanel->Freeze();
    lixteen::wb::SafeClearSizer(m_quickBarSizer);
    m_quickButtons.clear();
    m_quickBarPanel->SetBackgroundColour(pal.chromeBg);

    const std::vector<LixteenAiQuickCommand> cmds =
        m_host ? m_host->GetAiQuickCommands() : LIXTEEN_WORKBENCH_HOST::DefaultAiQuickCommands();

    auto iconForCommand = [](const LixteenAiQuickCommand& c) -> lixteen::wb::MacIconId
    {
        if (c.action_kind == "builtin_fab")
            return lixteen::wb::MacIconId::FabPackage;
        if (c.action_kind == "builtin_inspector")
            return lixteen::wb::MacIconId::RuleCheck;
        if (c.title.find("PCB") != std::string::npos || c.title.find("布线") != std::string::npos ||
            c.title.find("布局") != std::string::npos || c.title.find("差分") != std::string::npos)
            return lixteen::wb::MacIconId::RouteTrack;
        if (c.title.find("手册") != std::string::npos || c.title.find("查") != std::string::npos)
            return lixteen::wb::MacIconId::SearchSpotlight;
        if (c.title.find("审") != std::string::npos || c.title.find("规则") != std::string::npos ||
            c.title.find("ERC") != std::string::npos || c.title.find("DRC") != std::string::npos)
            return lixteen::wb::MacIconId::RuleCheck;
        return lixteen::wb::MacIconId::AiSparkles;
    };

    auto triggerCommand = [this](const LixteenAiQuickCommand& c, bool aForceSend)
    {
        if (c.action_kind == "builtin_fab")
        {
            if (m_host) m_host->PromptManufacturingExportDialog();
            return;
        }
        if (c.action_kind == "builtin_inspector")
        {
            if (m_host) m_host->ShowCheckInspectorPane(-1);
            return;
        }
        if (c.prompt.empty())
        {
            return;
        }
        if (m_busy)
        {
            EnqueuePrompt(c.prompt);
            return;
        }
        if (aForceSend || c.action_kind == "send_now")
        {
            if (m_host)
            {
                m_host->SendAgentChatPrompt(c.prompt);
            }
            return;
        }
        if (m_input)
        {
            m_input->SetValue(wxString::FromUTF8(c.prompt));
            m_input->SetFocus();
            m_input->SetInsertionPointEnd();
        }
    };

    const int availW = m_quickBarPanel->GetClientSize().x > 40
                           ? m_quickBarPanel->GetClientSize().x
                           : std::max(GetClientSize().x - FromDIP(8), FromDIP(280));
    const int gapPx       = FromDIP(2);
    const int customResW  = FromDIP(26);
    const int moreResW    = FromDIP(34);

    // Pre-create candidate chip buttons and greedily keep only those that fit cleanly with zero clipping
    std::vector<lixteen::wb::MacToolbarButton*> candidates;
    candidates.reserve(cmds.size());
    for (size_t i = 0; i < cmds.size(); ++i)
    {
        const LixteenAiQuickCommand cmd = cmds[i];
        auto* qBtn = new lixteen::wb::MacToolbarButton(
            m_quickBarPanel, wxID_ANY, wxString::FromUTF8(cmd.title),
            iconForCommand(cmd), lixteen::wb::MacButtonVariant::QuickChip);
        qBtn->SetUseParentBg(true);
        qBtn->SetMinHeightDip(24);
        qBtn->ApplyTheme(m_darkTheme);

        std::string tip = cmd.prompt;
        if (cmd.action_kind == "builtin_fab")
            tip = "导出 Gerber / Drill ZIP + BOM + 贴片坐标 CPL（右键可编辑或替换）";
        else if (cmd.action_kind == "builtin_inspector")
            tip = "打开规则与 AI 检查面板（右键可编辑或替换）";
        else
            tip += (cmd.action_kind == "send_now" ? "（点击立即发送 · 右键编辑）" : "（点击填入输入框 · 右键编辑）");
        qBtn->SetToolTip(wxString::FromUTF8(tip));

        qBtn->Bind(wxEVT_BUTTON, [triggerCommand, cmd](wxCommandEvent&)
        {
            triggerCommand(cmd, false);
        });
        const int cmdIdx = static_cast<int>(i);
        qBtn->Bind(wxEVT_RIGHT_UP, [this, qBtn, cmdIdx](wxMouseEvent&)
        {
            showQuickCommandContextMenu(qBtn, cmdIdx);
        });
        candidates.push_back(qBtn);
    }

    int totalAllW = 0;
    for (auto* cBtn : candidates)
    {
        totalAllW += cBtn->GetBestSize().x + gapPx;
    }

    size_t inlineCnt = 0;
    if (totalAllW + customResW <= availW)
    {
        inlineCnt = candidates.size();
    }
    else
    {
        int usedW = 0;
        for (size_t i = 0; i < candidates.size(); ++i)
        {
            const int bw       = candidates[i]->GetBestSize().x;
            const int reserveR = customResW + gapPx + moreResW + gapPx;
            if (usedW + bw + reserveR <= availW || inlineCnt == 0)
            {
                usedW += bw + gapPx;
                ++inlineCnt;
            }
            else
            {
                break;
            }
        }
    }

    for (size_t i = 0; i < candidates.size(); ++i)
    {
        if (i < inlineCnt)
        {
            m_quickButtons.push_back(candidates[i]);
            m_quickBarSizer->Add(candidates[i], 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gapPx);
        }
        else
        {
            candidates[i]->Destroy();
        }
    }

    if (cmds.size() > inlineCnt)
    {
        auto* moreBtn = new lixteen::wb::MacToolbarButton(
            m_quickBarPanel, wxID_ANY, wxEmptyString,
            lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
        moreBtn->SetUseParentBg(true);
        moreBtn->SetHasDropdown(true);
        moreBtn->SetMinHeightDip(24);
        moreBtn->ApplyTheme(m_darkTheme);
        moreBtn->SetToolTip(wxString::FromUTF8("展开其余自定义快捷指令"));
        moreBtn->Bind(wxEVT_BUTTON, [this, moreBtn, cmds, inlineCnt, triggerCommand](wxCommandEvent&)
        {
            std::vector<lixteen::wb::LixteenMenuEntry> entries;
            for (size_t i = inlineCnt; i < cmds.size(); ++i)
            {
                const LixteenAiQuickCommand c = cmds[i];
                lixteen::wb::LixteenMenuEntry e;
                e.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
                e.label  = wxString::FromUTF8(c.title);
                e.action = [triggerCommand, c]() { triggerCommand(c, false); };
                entries.push_back(std::move(e));
            }
            lixteen::wb::LixteenMenuEntry sep;
            sep.kind = lixteen::wb::LixteenMenuEntry::Kind::Separator;
            entries.push_back(std::move(sep));
            lixteen::wb::LixteenMenuEntry mgr;
            mgr.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
            mgr.label  = wxString::FromUTF8("管理自定义快捷指令...");
            mgr.action = [this]()
            {
                if (m_host) m_host->OpenAiQuickCommandsManagerDialog(this);
            };
            entries.push_back(std::move(mgr));
            lixteen::wb::ShowLixteenPopupMenu(moreBtn, entries);
        });
        m_quickButtons.push_back(moreBtn);
        m_quickBarSizer->Add(moreBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gapPx);
    }

    m_quickBarSizer->AddStretchSpacer(1);

    auto* customBtn = new lixteen::wb::MacToolbarButton(
        m_quickBarPanel, wxID_ANY, wxEmptyString,
        lixteen::wb::MacIconId::Properties, lixteen::wb::MacButtonVariant::QuickChip);
    customBtn->SetUseParentBg(true);
    customBtn->SetMinHeightDip(24);
    customBtn->ApplyTheme(m_darkTheme);
    customBtn->SetToolTip(wxString::FromUTF8("自定义与管理 AI 快捷指令（右键可快速保存当前输入框）"));
    customBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenAiQuickCommandsManagerDialog(this);
        }
    });
    customBtn->Bind(wxEVT_RIGHT_UP, [this, customBtn](wxMouseEvent&)
    {
        showQuickCommandContextMenu(customBtn, -1);
    });
    m_quickButtons.push_back(customBtn);
    m_quickBarSizer->Add(customBtn, 0, wxALIGN_CENTER_VERTICAL);

    m_quickBarPanel->Layout();
    m_quickBarPanel->Thaw();
    Layout();
    Refresh();
}

bool LIXTEEN_AGENT_PANE::VerifyQuickBarNoClip(std::string* aOutDiag) const
{
    if (!m_quickBarPanel || m_quickButtons.empty())
    {
        if (aOutDiag) *aOutDiag = "quick bar missing";
        return false;
    }
    const int barW = m_quickBarPanel->GetClientSize().x;
    int maxRight   = 0;
    for (const auto* b : m_quickButtons)
    {
        if (b && b->IsShown())
        {
            maxRight = std::max(maxRight, b->GetRect().GetRight());
        }
    }
    const bool ok = (barW > 0 && maxRight <= barW + 1);
    if (aOutDiag)
    {
        *aOutDiag = "bar_w=" + std::to_string(barW) + ", max_right=" + std::to_string(maxRight) +
                    ", btns=" + std::to_string(m_quickButtons.size());
    }
    return ok;
}

std::vector<std::string> LIXTEEN_AGENT_PANE::GetQuickCommandTitles() const
{
    std::vector<std::string> out;
    const auto cmds = m_host ? m_host->GetAiQuickCommands()
                             : LIXTEEN_WORKBENCH_HOST::DefaultAiQuickCommands();
    out.reserve(cmds.size());
    for (const auto& c : cmds)
    {
        out.push_back(c.title);
    }
    return out;
}

void LIXTEEN_AGENT_PANE::showQuickCommandContextMenu(wxWindow* aAnchor, int aCmdIndex)
{
    if (!m_host || !aAnchor)
    {
        return;
    }
    const auto cmds = m_host->GetAiQuickCommands();
    std::vector<lixteen::wb::LixteenMenuEntry> entries;

    if (aCmdIndex >= 0 && static_cast<size_t>(aCmdIndex) < cmds.size())
    {
        const LixteenAiQuickCommand cur = cmds[static_cast<size_t>(aCmdIndex)];
        if (cur.action_kind == "prompt" || cur.action_kind == "send_now")
        {
            lixteen::wb::LixteenMenuEntry runNow;
            runNow.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
            runNow.label  = wxString::FromUTF8("立即发送「" + cur.title + "」");
            runNow.icon   = lixteen::wb::MacIconId::AiSparkles;
            runNow.action = [this, cur]()
            {
                if (m_host && !cur.prompt.empty())
                {
                    if (m_busy)
                    {
                        EnqueuePrompt(cur.prompt);
                    }
                    else
                    {
                        m_host->SendAgentChatPrompt(cur.prompt);
                    }
                }
            };
            entries.push_back(std::move(runNow));
        }

        lixteen::wb::LixteenMenuEntry editItem;
        editItem.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        editItem.label  = wxString::FromUTF8("编辑「" + cur.title + "」...");
        editItem.icon   = lixteen::wb::MacIconId::Properties;
        editItem.action = [this, aCmdIndex]()
        {
            if (m_host) m_host->OpenAiQuickCommandsManagerDialog(this, aCmdIndex);
        };
        entries.push_back(std::move(editItem));

        if (aCmdIndex > 0)
        {
            lixteen::wb::LixteenMenuEntry mvLeft;
            mvLeft.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
            mvLeft.label  = wxString::FromUTF8("向左移动");
            mvLeft.action = [this, aCmdIndex]()
            {
                auto next = m_host->GetAiQuickCommands();
                if (aCmdIndex > 0 && static_cast<size_t>(aCmdIndex) < next.size())
                {
                    std::swap(next[static_cast<size_t>(aCmdIndex - 1)], next[static_cast<size_t>(aCmdIndex)]);
                    m_host->SetAiQuickCommands(std::move(next), true);
                }
            };
            entries.push_back(std::move(mvLeft));
        }
        if (static_cast<size_t>(aCmdIndex + 1) < cmds.size())
        {
            lixteen::wb::LixteenMenuEntry mvRight;
            mvRight.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
            mvRight.label  = wxString::FromUTF8("向右移动");
            mvRight.action = [this, aCmdIndex]()
            {
                auto next = m_host->GetAiQuickCommands();
                if (aCmdIndex >= 0 && static_cast<size_t>(aCmdIndex + 1) < next.size())
                {
                    std::swap(next[static_cast<size_t>(aCmdIndex)], next[static_cast<size_t>(aCmdIndex + 1)]);
                    m_host->SetAiQuickCommands(std::move(next), true);
                }
            };
            entries.push_back(std::move(mvRight));
        }

        if (cmds.size() > 1)
        {
            lixteen::wb::LixteenMenuEntry delItem;
            delItem.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
            delItem.label  = wxString::FromUTF8("删除「" + cur.title + "」");
            delItem.icon   = lixteen::wb::MacIconId::DeleteEraser;
            delItem.action = [this, aCmdIndex]()
            {
                auto next = m_host->GetAiQuickCommands();
                if (aCmdIndex >= 0 && static_cast<size_t>(aCmdIndex) < next.size() && next.size() > 1)
                {
                    next.erase(next.begin() + aCmdIndex);
                    m_host->SetAiQuickCommands(std::move(next), true);
                }
            };
            entries.push_back(std::move(delItem));
        }

        lixteen::wb::LixteenMenuEntry sep;
        sep.kind = lixteen::wb::LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep));
    }

    if (m_input)
    {
        std::string draft = SafeUtf8(m_input->GetValue());
        const auto f = draft.find_first_not_of(" \t\r\n");
        if (f != std::string::npos)
        {
            draft = draft.substr(f, draft.find_last_not_of(" \t\r\n") - f + 1);
            lixteen::wb::LixteenMenuEntry saveDraft;
            saveDraft.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
            saveDraft.label  = wxString::FromUTF8("将当前输入框存为新快捷指令...");
            saveDraft.icon   = lixteen::wb::MacIconId::AiSparkles;
            saveDraft.action = [this, draft]()
            {
                if (m_host) m_host->OpenAiQuickCommandsManagerDialog(this, -1, draft);
            };
            entries.push_back(std::move(saveDraft));
        }
    }

    lixteen::wb::LixteenMenuEntry addNew;
    addNew.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
    addNew.label  = wxString::FromUTF8("管理与自定义全部快捷指令...");
    addNew.icon   = lixteen::wb::MacIconId::Properties;
    addNew.action = [this]()
    {
        if (m_host) m_host->OpenAiQuickCommandsManagerDialog(this);
    };
    entries.push_back(std::move(addNew));

    lixteen::wb::LixteenMenuEntry resetDef;
    resetDef.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
    resetDef.label  = wxString::FromUTF8("恢复默认快捷指令");
    resetDef.action = [this]()
    {
        if (m_host) m_host->ResetAiQuickCommandsToDefault(true);
    };
    entries.push_back(std::move(resetDef));

    lixteen::wb::ShowLixteenPopupMenu(aAnchor, entries);
}

void LIXTEEN_AGENT_PANE::buildTopControlRow(wxSizer* aRoot)
{
    auto* topRow = new wxBoxSizer(wxHORIZONTAL);

    m_modelPickerBtn = new lixteen::wb::MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("Gemini 4 Carbon"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::Capsule);
    m_modelPickerBtn->SetUseParentBg(true);
    m_modelPickerBtn->SetHasDropdown(true);
    m_modelPickerBtn->SetMinHeightDip(25);
    m_modelPickerBtn->SetFlexibleWidth(true, 84);
    m_modelPickerBtn->SetToolTip(wxString::FromUTF8(
        "选择当前已配置大模型接口下的具体模型；点右侧「配置」切换其他大模型"));
    m_modelPickerBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showModelPickerMenu(); });
    m_buttons.push_back(m_modelPickerBtn);
    topRow->Add(m_modelPickerBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_autoModeBtn = new lixteen::wb::MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("连续"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_autoModeBtn->SetUseParentBg(true);
    m_autoModeBtn->SetMinHeightDip(25);
    m_autoModeBtn->SetToolTip(wxString::FromUTF8(
        "开启后连续执行多步图纸操作；关闭后每次修改前先确认"));
    m_autoModeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (!m_host)
        {
            return;
        }
        auto cfg = m_host->LoadAiEndpointConfig();
        cfg.autonomous_mode = !cfg.autonomous_mode;
        m_host->SaveAiEndpointConfig(cfg);
        RefreshPaneState();
        AppendSystemLine(cfg.autonomous_mode
                             ? "已切换为连续执行模式。"
                             : "已切换为分步确认模式。");
    });
    m_buttons.push_back(m_autoModeBtn);
    topRow->Add(m_autoModeBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_mcpToggleBtn = new lixteen::wb::MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("MCP"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    m_mcpToggleBtn->SetUseParentBg(true);
    m_mcpToggleBtn->SetHasDropdown(true);
    m_mcpToggleBtn->SetMinHeightDip(25);
    m_mcpToggleBtn->SetStatusDot(true, true);
    m_mcpToggleBtn->SetToolTip(wxString::FromUTF8(
        "Antigravity / MCP 服务菜单：启用管道、一键绑定 Antigravity 桌面版或复制 MCP JSON 配置"));
    m_mcpToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { showMcpActionMenu(); });
    m_buttons.push_back(m_mcpToggleBtn);
    topRow->Add(m_mcpToggleBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));

    m_toInspectorBtn = nullptr;

    m_settingsBtn = new lixteen::wb::MacToolbarButton(
        this, wxID_ANY, wxString::FromUTF8("配置"),
        lixteen::wb::MacIconId::SettingsGear, lixteen::wb::MacButtonVariant::QuickChip);
    m_settingsBtn->SetUseParentBg(true);
    m_settingsBtn->SetMinHeightDip(25);
    m_settingsBtn->SetToolTip(wxString::FromUTF8("配置大模型接口 (Antigravity / Codex / DeepSeek / Gemini / Claude / OpenAI)、密钥与资料路径"));
    m_settingsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenAiSettingsDialog(0);
        }
    });
    m_buttons.push_back(m_settingsBtn);
    topRow->Add(m_settingsBtn, 0, wxALIGN_CENTER_VERTICAL);

    aRoot->Add(topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
}

void LIXTEEN_AGENT_PANE::updateResponsiveWidthLayout(int aWidthPx, bool aForce)
{
    const int availW = (aWidthPx > 40) ? aWidthPx : GetClientSize().x;
    if (availW <= 40)
    {
        return;
    }

    const int t1 = FromDIP(::LixteenScaleUiDip(385));
    const int t2 = FromDIP(::LixteenScaleUiDip(325));
    const int nextTier = (availW < t2) ? 2 : (availW < t1 ? 1 : 0);
    if (!aForce && nextTier == m_responsiveTier)
    {
        return;
    }
    m_responsiveTier = nextTier;
    bool changed = false;

    if (m_settingsBtn)
    {
        const wxString lbl = (nextTier >= 1) ? wxString() : wxString::FromUTF8("配置");
        if (m_settingsBtn->GetLabel() != lbl)
        {
            m_settingsBtn->SetLabel(lbl);
            changed = true;
        }
    }
    if (m_clearBtn)
    {
        const wxString lbl = (nextTier >= 1) ? wxString() : wxString::FromUTF8("清空");
        if (m_clearBtn->GetLabel() != lbl)
        {
            m_clearBtn->SetLabel(lbl);
            changed = true;
        }
    }
    if (m_refBtn && m_host)
    {
        const auto        cfg = m_host->LoadAiEndpointConfig();
        const std::string refLbl =
            cfg.reference_sources.empty()
                ? (nextTier >= 2 ? "资料" : "+ 资料")
                : ((nextTier >= 2 ? "资料(" : "+ 资料(") +
                   std::to_string(cfg.reference_sources.size()) + ")");
        const wxString wxRef = wxString::FromUTF8(refLbl);
        if (m_refBtn->GetLabel() != wxRef)
        {
            m_refBtn->SetLabel(wxRef);
            changed = true;
        }
    }
    if (m_inputHintLabel)
    {
        const wxString wantHint =
            (nextTier >= 2)
                ? wxString::FromUTF8(m_busy ? "解析中..." : "输入需求")
                : ((nextTier == 1)
                       ? wxString::FromUTF8(m_busy ? "解析中 · Enter 加队列" : "输入需求 (Enter 发送)")
                       : wxString::FromUTF8(
                             m_busy ? "解析中 · Enter 加队列 · Shift+Enter 立即整合"
                                    : "在此输入需求 (Enter 发送 · Ctrl+Enter 换行)"));
        if (m_inputHintLabel->GetLabel() != wantHint)
        {
            m_inputHintLabel->SetLabel(wantHint);
            changed = true;
        }
    }
    if (changed)
    {
        if (m_composerCard)
        {
            m_composerCard->Layout();
        }
        Layout();
        Refresh(false);
    }
}

void LIXTEEN_AGENT_PANE::showModelPickerMenu()
{
    if (!m_host || !m_modelPickerBtn || m_busy)
    {
        return;
    }

    const auto curCfg = m_host->LoadAiEndpointConfig();
    std::vector<lixteen::wb::LixteenMenuEntry> entries;

    auto addHeader = [&](const char* title)
    {
        lixteen::wb::LixteenMenuEntry hdr;
        hdr.kind  = lixteen::wb::LixteenMenuEntry::Kind::SectionHeader;
        hdr.label = wxString::FromUTF8(title);
        entries.push_back(std::move(hdr));
    };
    auto addSep = [&]()
    {
        lixteen::wb::LixteenMenuEntry sep;
        sep.kind = lixteen::wb::LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep));
    };
    auto providerKeyBadge = [](lixteen::ai::AiProviderKind provider) -> std::string
    {
        const auto st = lixteen::ai::GetProviderApiKeyStatus(provider);
        if (st == lixteen::ai::ModelApiKeyStatus::Enabled)
        {
            return "● 密钥已启用";
        }
        if (st == lixteen::ai::ModelApiKeyStatus::Disabled)
        {
            return "○ 密钥已禁用";
        }
        return "未配密钥";
    };

    auto addPreset = [&](const char* label,
                         lixteen::ai::AiProviderKind provider,
                         const char* baseUrl,
                         const char* model,
                         const char* hint = "")
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label        = wxString::FromUTF8(label);
        const bool isAutoModel = (std::string_view(model) == "auto");
        e.shortcutHint = wxString::FromUTF8(
            isAutoModel ? (hint && *hint ? std::string(hint) : std::string("自动切换"))
                        : ((hint && *hint) ? std::string(hint) : std::string()));
        e.radio        = true;
        e.checkable    = true;
        e.checked      = isAutoModel
                             ? (curCfg.provider == provider && (curCfg.model.empty() || curCfg.model == "auto"))
                             : (curCfg.provider == provider && curCfg.model == model);
        const std::string baseCopy(baseUrl);
        const std::string modelCopy(model);
        e.action = [this, provider, baseCopy, modelCopy, isAutoModel]()
        {
            if (!m_host)
            {
                return;
            }
            auto next     = m_host->LoadAiEndpointConfig();
            next.provider = provider;
            if (!baseCopy.empty())
            {
                next.base_url = baseCopy;
            }
            next.model = modelCopy;
            m_host->SaveAiEndpointConfig(next);
            RefreshPaneState();
            const std::string provName = std::string(lixteen::ai::ProviderName(provider));
            const auto        st       = lixteen::ai::GetProviderApiKeyStatus(provider);
            if (isAutoModel)
            {
                AppendSystemLine("已切换至 " + provName +
                                 " 智能自动模式（仅在该服务商内按复杂度自动切换，复用统一密钥）。");
                return;
            }
            if (st == lixteen::ai::ModelApiKeyStatus::Enabled)
            {
                AppendSystemLine("已切换至 " + provName + " / " + modelCopy +
                                 "（复用 " + provName + " 通用密钥）。");
            }
            else if (st == lixteen::ai::ModelApiKeyStatus::Disabled)
            {
                AppendSystemLine("已切换至 " + provName + " / " + modelCopy +
                                 "（注意：该服务商密钥当前处于禁用状态，请点击「配置」启用）。");
            }
            else
            {
                AppendSystemLine("已切换至 " + provName + " / " + modelCopy +
                                 "（" + provName + " 尚未保存 API Key，点击「配置」录入一次即可通用全部模型）。");
            }
        };
        entries.push_back(std::move(e));
    };

    // STRICTLY provider-scoped model list: only show models under the currently configured provider!
    if (curCfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop)
    {
        addHeader("Antigravity 客户端 · 当前可用模型");
        auto addAgyTier = [&](const char* lbl, const char* tierVal, const char* hint)
        {
            lixteen::wb::LixteenMenuEntry deskEntry;
            deskEntry.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
            deskEntry.label        = wxString::FromUTF8(lbl);
            deskEntry.shortcutHint = wxString::FromUTF8(hint);
            deskEntry.icon         = lixteen::wb::MacIconId::AiSparkles;
            deskEntry.radio        = true;
            deskEntry.checkable    = true;
            const std::string curSlug = lixteen::ai::NormalizeAntigravityModelSlug(curCfg.model);
            deskEntry.checked      = (curSlug == tierVal);
            const std::string tierCopy(tierVal);
            deskEntry.action       = [this, tierCopy]()
            {
                if (!m_host)
                {
                    return;
                }
                auto       next           = m_host->LoadAiEndpointConfig();
                const bool firstSelectAgy =
                    (next.provider != lixteen::ai::AiProviderKind::AntigravityDesktop);
                next.provider = lixteen::ai::AiProviderKind::AntigravityDesktop;
                next.base_url = "antigravity://desktop";
                next.model    = tierCopy;
                if (firstSelectAgy)
                {
                    next.enable_external_mcp = true;
                }
                m_host->SaveAiEndpointConfig(next);
                if (next.enable_external_mcp)
                {
                    if (!m_host->IsExternalMcpEnabled())
                    {
                        m_host->SetExternalMcpEnabled(true);
                    }
                    else
                    {
                        (void)m_host->SyncAntigravityPluginAndMcpSilent();
                    }
                }
                RefreshPaneState();
            };
            entries.push_back(std::move(deskEntry));
        };
        addAgyTier("智能自动（Antigravity 内自动切换）", "auto", "推荐");
        for (const auto& m : lixteen::ai::DiscoverLocalCliModels(lixteen::ai::AiProviderKind::AntigravityDesktop))
        {
            addAgyTier((m.display_name.empty() ? m.id : m.display_name).c_str(), m.id.c_str(), "账号可用");
        }
    }
    else if (curCfg.provider == lixteen::ai::AiProviderKind::CodexCli)
    {
        addHeader("OpenAI Codex 客户端 · 当前可用模型");
        auto addCodexTier = [&](const char* lbl, const char* tierVal, const char* hint)
        {
            lixteen::wb::LixteenMenuEntry codexEntry;
            codexEntry.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
            codexEntry.label        = wxString::FromUTF8(lbl);
            codexEntry.shortcutHint = wxString::FromUTF8(hint);
            codexEntry.icon         = lixteen::wb::MacIconId::CommandKey;
            codexEntry.radio        = true;
            codexEntry.checkable    = true;
            const std::string curSlug = lixteen::ai::NormalizeCodexModelSlug(curCfg.model);
            codexEntry.checked      = (curSlug == tierVal);
            const std::string tierCopy(tierVal);
            codexEntry.action       = [this, tierCopy]()
            {
                if (!m_host)
                {
                    return;
                }
                auto       next             = m_host->LoadAiEndpointConfig();
                const bool firstSelectCodex =
                    (next.provider != lixteen::ai::AiProviderKind::CodexCli);
                next.provider = lixteen::ai::AiProviderKind::CodexCli;
                next.base_url = "codex://cli";
                next.model    = tierCopy;
                if (firstSelectCodex)
                {
                    next.enable_external_mcp = true;
                }
                m_host->SaveAiEndpointConfig(next);
                if (next.enable_external_mcp)
                {
                    if (!m_host->IsExternalMcpEnabled())
                    {
                        m_host->SetExternalMcpEnabled(true);
                    }
                    else
                    {
                        (void)m_host->SyncCodexMcpConfigSilent();
                    }
                }
                RefreshPaneState();
            };
            entries.push_back(std::move(codexEntry));
        };
        addCodexTier("智能自动（Codex 内自动切换）", "auto", "推荐");
        for (const auto& m : lixteen::ai::DiscoverLocalCliModels(lixteen::ai::AiProviderKind::CodexCli))
        {
            addCodexTier((m.display_name.empty() ? m.id : m.display_name).c_str(), m.id.c_str(), "本机/Codex");
        }
    }
    else if (curCfg.provider == lixteen::ai::AiProviderKind::DeepSeek)
    {
        const std::string base = curCfg.base_url.empty() ? "https://api.deepseek.com/v1" : curCfg.base_url;
        addHeader(("DeepSeek · 当前可用模型（" + providerKeyBadge(curCfg.provider) + "）").c_str());
        addPreset("智能自动（DeepSeek 内自动切换）", lixteen::ai::AiProviderKind::DeepSeek,
                  base.c_str(), "auto", "自动切换");
        addPreset("DeepSeek V4.1 (旗舰均衡)", lixteen::ai::AiProviderKind::DeepSeek,
                  base.c_str(), "deepseek-v4.1", "推荐");
        addPreset("DeepSeek V4.1 Reasoner (深度推理)", lixteen::ai::AiProviderKind::DeepSeek,
                  base.c_str(), "deepseek-v4.1-reasoner", "推理");
        addPreset("DeepSeek V4 (通用)", lixteen::ai::AiProviderKind::DeepSeek,
                  base.c_str(), "deepseek-v4");
        addPreset("DeepSeek Reasoner (R1)", lixteen::ai::AiProviderKind::DeepSeek,
                  base.c_str(), "deepseek-reasoner");
        addPreset("DeepSeek Chat (V3)", lixteen::ai::AiProviderKind::DeepSeek,
                  base.c_str(), "deepseek-chat");
    }
    else if (curCfg.provider == lixteen::ai::AiProviderKind::GoogleGemini)
    {
        const std::string base =
            curCfg.base_url.empty() ? "https://generativelanguage.googleapis.com/v1beta/openai" : curCfg.base_url;
        addHeader(("Google Gemini 4 · 当前可用模型（" + providerKeyBadge(curCfg.provider) + "）").c_str());
        addPreset("智能自动（Gemini 内自动切换）", lixteen::ai::AiProviderKind::GoogleGemini,
                  base.c_str(), "auto", "自动切换");
        addPreset("Gemini 4 Carbon (旗舰推理)", lixteen::ai::AiProviderKind::GoogleGemini,
                  base.c_str(), "gemini-4-carbon", "推荐");
        addPreset("Gemini 4 Neon (均衡高速)", lixteen::ai::AiProviderKind::GoogleGemini,
                  base.c_str(), "gemini-4-neon");
        addPreset("Gemini 4 Hydrogen (极速执行)", lixteen::ai::AiProviderKind::GoogleGemini,
                  base.c_str(), "gemini-4-hydrogen");
        addPreset("Gemini 4 Argon (前沿推理)", lixteen::ai::AiProviderKind::GoogleGemini,
                  base.c_str(), "gemini-4-argon");
    }
    else if (curCfg.provider == lixteen::ai::AiProviderKind::AnthropicClaude)
    {
        const std::string base = curCfg.base_url.empty() ? "https://api.anthropic.com/v1" : curCfg.base_url;
        addHeader(("Anthropic Claude · 当前可用模型（" + providerKeyBadge(curCfg.provider) + "）").c_str());
        addPreset("智能自动（Claude 内自动切换）", lixteen::ai::AiProviderKind::AnthropicClaude,
                  base.c_str(), "auto", "自动切换");
        addPreset("Claude Opus 4 (旗舰深度)", lixteen::ai::AiProviderKind::AnthropicClaude,
                  base.c_str(), "claude-opus-4-20250514");
        addPreset("Claude Sonnet 4.5 (工程推荐)", lixteen::ai::AiProviderKind::AnthropicClaude,
                  base.c_str(), "claude-sonnet-4-5", "推荐");
        addPreset("Claude Sonnet 4", lixteen::ai::AiProviderKind::AnthropicClaude,
                  base.c_str(), "claude-sonnet-4-20250514");
        addPreset("Claude Haiku 4.5 (极速轻量)", lixteen::ai::AiProviderKind::AnthropicClaude,
                  base.c_str(), "claude-haiku-4-5");
    }
    else
    {
        const std::string base = curCfg.base_url.empty() ? "https://api.openai.com/v1" : curCfg.base_url;
        addHeader(("OpenAI / 兼容接口 · 当前可用模型（" + providerKeyBadge(curCfg.provider) + "）").c_str());
        addPreset("智能自动（当前接口内自动切换）", lixteen::ai::AiProviderKind::OpenAiCompatible,
                  base.c_str(), "auto", "自动切换");
        addPreset("OpenAI GPT-6.3-Astra (最新旗舰)", lixteen::ai::AiProviderKind::OpenAiCompatible,
                  base.c_str(), "gpt-6.3-astra", "推荐");
        addPreset("OpenAI GPT-6.2-Astra", lixteen::ai::AiProviderKind::OpenAiCompatible,
                  base.c_str(), "gpt-6.2-astra");
        addPreset("OpenAI GPT-6.2-Sol (高速均衡)", lixteen::ai::AiProviderKind::OpenAiCompatible,
                  base.c_str(), "gpt-6.2-sol", "高速");
        addPreset("OpenAI GPT-6.1 Terra", lixteen::ai::AiProviderKind::OpenAiCompatible,
                  base.c_str(), "gpt-6.1-terra");
        addPreset("OpenAI GPT-5.4", lixteen::ai::AiProviderKind::OpenAiCompatible,
                  base.c_str(), "gpt-5.4");
        addPreset("OpenAI GPT-4.1", lixteen::ai::AiProviderKind::OpenAiCompatible,
                  base.c_str(), "gpt-4.1");
        addPreset("OpenAI GPT-4o", lixteen::ai::AiProviderKind::OpenAiCompatible,
                  base.c_str(), "gpt-4o");
    }

    const bool isCliProvider =
        (curCfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop ||
         curCfg.provider == lixteen::ai::AiProviderKind::CodexCli);
    if (!isCliProvider)
    {
        const auto cachedModels = lixteen::ai::LoadCachedProviderModels(curCfg.provider, curCfg.base_url);
        if (!cachedModels.empty())
        {
            addSep();
            addHeader("当前接口在线同步模型 (/models)");
            for (const auto& lm : cachedModels)
            {
                addPreset(lm.id.c_str(), curCfg.provider, curCfg.base_url.c_str(), lm.id.c_str(), "在线同步");
            }
        }
    }

    addSep();
    {
        lixteen::wb::LixteenMenuEntry syncNow;
        syncNow.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        syncNow.label  = wxString::FromUTF8(
            isCliProvider ? "刷新本机客户端可用模型" : "在线实时获取当前接口最新模型 (/models)");
        syncNow.icon   = lixteen::wb::MacIconId::Refresh;
        syncNow.action = [this]()
        {
            if (!m_host)
            {
                return;
            }
            auto cfg = m_host->LoadAiEndpointConfig();
            if (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop ||
                cfg.provider == lixteen::ai::AiProviderKind::CodexCli)
            {
                const auto cliModels = lixteen::ai::DiscoverLocalCliModels(cfg.provider);
                AppendSystemLine("已刷新本地客户端可用模型（共 " + std::to_string(cliModels.size()) +
                                 " 个）；如需使用其他模型 ID，可点击「自定义输入模型 ID」。");
                return;
            }
            std::string key;
            (void)lixteen::ai::LoadApiKeyForProvider(cfg.provider, key, true);
            if (key.empty())
            {
                AppendSystemLine("当前接口尚未保存有效 API Key，请先点击「配置」保存密钥后再在线拉取可用模型。");
                m_host->OpenAiSettingsDialog(0);
                return;
            }
            AppendSystemLine("正在查询当前接口在线可用模型列表...");
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            std::thread([this, aliveWeak, cfg, key = std::move(key)]() mutable {
                lixteen::ai::ProviderModelDiscoveryResult res;
                try
                {
                    res = lixteen::ai::FetchProviderModels(
                        cfg, key, LixteenLibCurlHttpTransport, nullptr, 15);
                    if (res.ok && !res.models.empty())
                    {
                        lixteen::ai::SaveCachedProviderModels(cfg.provider, cfg.base_url, res.models);
                    }
                }
                catch (const std::exception& ex)
                {
                    res.ok            = false;
                    res.error_message = ex.what();
                }
                catch (...)
                {
                    res.ok            = false;
                    res.error_message = "在线刷新模型时发生未知异常";
                }
                std::fill(key.begin(), key.end(), '\0');
                key.clear();
                wxTheApp->CallAfter([this, aliveWeak, res]() {
                    const auto alive = aliveWeak.lock();
                    if (!alive || !alive->load())
                    {
                        return;
                    }
                    if (res.ok)
                    {
                        std::string preview;
                        for (size_t i = 0; i < res.models.size() && i < 6; ++i)
                        {
                            if (i > 0) preview += ", ";
                            preview += res.models[i].id;
                        }
                        if (res.models.size() > 6) preview += " ...";
                        AppendSystemLine("在线同步完成（共 " + std::to_string(res.models.size()) +
                                         " 个模型）: " + preview);
                    }
                    else
                    {
                        AppendSystemLine("在线刷新模型失败: " + res.error_message);
                    }
                });
            }).detach();
        };
        entries.push_back(std::move(syncNow));

        lixteen::wb::LixteenMenuEntry customModel;
        customModel.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        customModel.label  = wxString::FromUTF8("自定义输入模型 ID (如 deepseek-v4.1 / gpt-6.3)...");
        customModel.action = [this, curCfg]()
        {
            if (!m_host)
            {
                return;
            }
            const std::string entered = PromptAgentCustomModelDialog(
                this, m_darkTheme, curCfg.model == "auto" ? "" : curCfg.model);
            if (entered.empty())
            {
                return;
            }
            auto next  = m_host->LoadAiEndpointConfig();
            next.model = entered;
            m_host->SaveAiEndpointConfig(next);
            RefreshPaneState();
            AppendSystemLine("已切换至自定义模型: " + entered);
        };
        entries.push_back(std::move(customModel));
    }

    addSep();
    {
        lixteen::wb::LixteenMenuEntry autoRouteToggle;
        autoRouteToggle.kind      = lixteen::wb::LixteenMenuEntry::Kind::Action;
        autoRouteToggle.label     = wxString::FromUTF8("智能自动：按复杂度在当前模型内切换");
        autoRouteToggle.checkable = true;
        autoRouteToggle.checked   = curCfg.auto_route_by_complexity;
        autoRouteToggle.action    = [this]()
        {
            if (!m_host)
            {
                return;
            }
            auto next = m_host->LoadAiEndpointConfig();
            next.auto_route_by_complexity = !next.auto_route_by_complexity;
            m_host->SaveAiEndpointConfig(next);
            RefreshPaneState();
        };
        entries.push_back(std::move(autoRouteToggle));
    }
    lixteen::wb::LixteenMenuEntry effortSub;
    effortSub.kind  = lixteen::wb::LixteenMenuEntry::Kind::Submenu;
    const bool isOpenAiEffort = lixteen::ai::IsOpenAiOrCodexModel(curCfg.provider, curCfg.model);
    auto effortDisplayName = [&](const std::string& e) -> std::string {
        if (isOpenAiEffort)
        {
            return lixteen::ai::FormatOpenAiEffortLabel(e, true);
        }
        if (e == "low") return "轻量 low";
        if (e == "medium") return "均衡 medium";
        if (e == "xhigh") return "超深 xhigh";
        return "深度 high";
    };
    effortSub.label = wxString::FromUTF8("思考深度 (" + effortDisplayName(curCfg.reasoning_effort) + ")");
    auto addEffort = [&](const std::string& lbl, const std::string& val)
    {
        lixteen::wb::LixteenMenuEntry ee;
        ee.kind      = lixteen::wb::LixteenMenuEntry::Kind::Action;
        ee.label     = wxString::FromUTF8(lbl);
        ee.radio     = true;
        ee.checkable = true;
        ee.checked   = (curCfg.reasoning_effort == val);
        ee.action = [this, val]()
        {
            if (!m_host)
            {
                return;
            }
            auto next = m_host->LoadAiEndpointConfig();
            next.reasoning_effort = val;
            m_host->SaveAiEndpointConfig(next);
            RefreshPaneState();
        };
        effortSub.children.push_back(std::move(ee));
    };
    if (isOpenAiEffort)
    {
        for (const auto& eff : lixteen::ai::SupportedCodexReasoningEfforts(curCfg.model))
        {
            addEffort(lixteen::ai::FormatOpenAiEffortLabel(eff, false), eff);
        }
    }
    else
    {
        addEffort("轻量 · 极速响应 (low)", "low");
        addEffort("均衡 · 日常工程 (medium)", "medium");
        addEffort("深度 · 推荐默认 (high)", "high");
        addEffort("超深 · 极限推理 (xhigh)", "xhigh");
    }
    entries.push_back(std::move(effortSub));

    addSep();
    {
        lixteen::wb::LixteenMenuEntry openDlg;
        openDlg.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        openDlg.label  = wxString::FromUTF8("配置 / 切换其他大模型接口...");
        openDlg.icon   = lixteen::wb::MacIconId::SettingsGear;
        openDlg.action = [this]()
        {
            if (m_host)
            {
                m_host->OpenAiSettingsDialog(0);
            }
        };
        entries.push_back(std::move(openDlg));
    }
    {
        lixteen::wb::LixteenMenuEntry openVault;
        openVault.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        openVault.label  = wxString::FromUTF8("模型 API 密钥管理（启用/禁用/更改/删除）...");
        openVault.icon   = lixteen::wb::MacIconId::CommandKey;
        openVault.action = [this]()
        {
            if (m_host)
            {
                m_host->OpenAiSettingsDialog(1);
            }
        };
        entries.push_back(std::move(openVault));
    }

    lixteen::wb::ShowLixteenPopupMenu(m_modelPickerBtn, entries);
}

void LIXTEEN_AGENT_PANE::showMcpActionMenu()
{
    if (!m_host || !m_mcpToggleBtn)
    {
        return;
    }
    const bool mcpOn = m_host->IsExternalMcpEnabled();

    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    {
        lixteen::wb::LixteenMenuEntry syncPlug;
        syncPlug.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        syncPlug.label  = wxString::FromUTF8("同步 Antigravity 插件与 MCP 配置 (~/.gemini/config)");
        syncPlug.icon   = lixteen::wb::MacIconId::AiSparkles;
        syncPlug.tint   = lixteen::wb::MacSemanticTint::Green;
        syncPlug.action = [this]()
        {
            if (m_host)
            {
                if (m_host->BindAntigravityGlobalMcpConfig())
                {
                    AppendSystemLine("已同步 Lixteen EDA 全局插件规则 (~/.gemini/config/plugins/lixteen-eda) 与 MCP 配置。");
                }
            }
        };
        entries.push_back(std::move(syncPlug));
    }
    {
        lixteen::wb::LixteenMenuEntry launchDesk;
        launchDesk.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        launchDesk.label  = wxString::FromUTF8("打开外部 Antigravity 桌面端窗口（可选）");
        launchDesk.icon   = lixteen::wb::MacIconId::OpenFolder;
        launchDesk.action = [this]()
        {
            if (m_host)
            {
                (void)m_host->LaunchAndLinkAntigravityDesktop("", false);
            }
        };
        entries.push_back(std::move(launchDesk));
    }
    {
        lixteen::wb::LixteenMenuEntry sep;
        sep.kind = lixteen::wb::LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep));
    }
    {
        lixteen::wb::LixteenMenuEntry toggleEntry;
        toggleEntry.kind      = lixteen::wb::LixteenMenuEntry::Kind::Action;
        toggleEntry.label     = wxString::FromUTF8("启用本机 MCP 管道服务");
        toggleEntry.checkable = true;
        toggleEntry.checked   = mcpOn;
        toggleEntry.action    = [this, mcpOn]()
        {
            if (m_host)
            {
                m_host->SetExternalMcpEnabled(!mcpOn);
            }
        };
        entries.push_back(std::move(toggleEntry));
    }
    {
        lixteen::wb::LixteenMenuEntry bindGlobal;
        bindGlobal.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        bindGlobal.label  = wxString::FromUTF8("同步到 Antigravity 全局配置 (~/.gemini/config/mcp_config.json)");
        bindGlobal.icon   = lixteen::wb::MacIconId::AiSparkles;
        bindGlobal.action = [this]()
        {
            if (m_host)
            {
                m_host->BindAntigravityGlobalMcpConfig();
            }
        };
        entries.push_back(std::move(bindGlobal));
    }
    {
        lixteen::wb::LixteenMenuEntry bindCodex;
        bindCodex.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        bindCodex.label  = wxString::FromUTF8("同步到 OpenAI Codex CLI 配置 (~/.codex/config.toml)");
        bindCodex.icon   = lixteen::wb::MacIconId::CommandKey;
        bindCodex.action = [this]()
        {
            if (m_host)
            {
                m_host->BindCodexGlobalMcpConfig();
            }
        };
        entries.push_back(std::move(bindCodex));
    }
    {
        lixteen::wb::LixteenMenuEntry bindWs;
        bindWs.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        bindWs.label  = wxString::FromUTF8("写入当前工程 .agents/mcp_config.json");
        bindWs.icon   = lixteen::wb::MacIconId::DocumentSheet;
        bindWs.action = [this]()
        {
            if (m_host)
            {
                m_host->BindAntigravityWorkspaceMcpConfig();
            }
        };
        entries.push_back(std::move(bindWs));
    }
    {
        lixteen::wb::LixteenMenuEntry copyEntry;
        copyEntry.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        copyEntry.label  = wxString::FromUTF8("复制 MCP JSON 配置到剪贴板");
        copyEntry.action = [this]()
        {
            if (m_host)
            {
                m_host->CopyMcpClientConfigToClipboard();
            }
        };
        entries.push_back(std::move(copyEntry));
    }
    {
        lixteen::wb::LixteenMenuEntry sep2;
        sep2.kind = lixteen::wb::LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep2));
    }
    {
        lixteen::wb::LixteenMenuEntry vaultEntry;
        vaultEntry.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        vaultEntry.label  = wxString::FromUTF8("模型 API 密钥管理...");
        vaultEntry.icon   = lixteen::wb::MacIconId::CommandKey;
        vaultEntry.action = [this]()
        {
            if (m_host)
            {
                m_host->OpenAiSettingsDialog(1);
            }
        };
        entries.push_back(std::move(vaultEntry));
    }

    lixteen::wb::ShowLixteenPopupMenu(m_mcpToggleBtn, entries);
}

bool LIXTEEN_AGENT_PANE::syncModelAndModeButtons()
{
    if (!m_host)
    {
        return false;
    }
    bool layoutDirty = false;
    const auto cfg   = m_host->LoadAiEndpointConfig();
    if (m_modelPickerBtn)
    {
        const wxString modelLbl = FormatCompactModelLabel(cfg);
        if (m_modelPickerBtn->GetLabel() != modelLbl)
        {
            m_modelPickerBtn->SetLabel(modelLbl);
            layoutDirty = true;
        }
    }
    if (m_autoModeBtn)
    {
        const wxString autoLbl = wxString::FromUTF8(cfg.autonomous_mode ? "连续" : "确认");
        if (m_autoModeBtn->GetLabel() != autoLbl)
        {
            m_autoModeBtn->SetLabel(autoLbl);
            layoutDirty = true;
        }
        m_autoModeBtn->SetActive(cfg.autonomous_mode);
        const auto wantVar = cfg.autonomous_mode
                                 ? lixteen::wb::MacButtonVariant::TintedAccent
                                 : lixteen::wb::MacButtonVariant::QuickChip;
        if (m_autoModeBtn->GetVariant() != wantVar)
        {
            m_autoModeBtn->SetVariant(wantVar);
        }
    }
    if (m_footerHint)
    {
        wxString footLbl;
        if (cfg.provider == lixteen::ai::AiProviderKind::AntigravityDesktop)
        {
            footLbl = wxString::FromUTF8("Antigravity · 支持 Ctrl+Z 撤销");
        }
        else if (cfg.provider == lixteen::ai::AiProviderKind::CodexCli)
        {
            footLbl = wxString::FromUTF8("Codex · 支持 Ctrl+Z 撤销");
        }
        else
        {
            footLbl = wxString::FromUTF8(
                cfg.autonomous_mode
                    ? "连续执行 · 支持 Ctrl+Z 撤销"
                    : "分步确认 · 支持 Ctrl+Z 撤销");
        }
        if (m_footerHint->GetLabel() != footLbl)
        {
            m_footerHint->SetLabel(footLbl);
            layoutDirty = true;
        }
    }
    return layoutDirty;
}

wxColour LIXTEEN_AGENT_PANE::editBgColour() const
{
    return lixteen::wb::GetMacPalette(m_darkTheme).surfaceBg;
}

wxColour LIXTEEN_AGENT_PANE::bodyTextColour() const
{
    return lixteen::wb::GetMacPalette(m_darkTheme).textPrimary;
}

wxColour LIXTEEN_AGENT_PANE::rolePrefixColour(LineRole aRole) const
{
    switch (aRole)
    {
    case LineRole::System:
        return m_darkTheme ? wxColour(190, 198, 212) : wxColour(42, 52, 66);
    case LineRole::User:
        return m_darkTheme ? wxColour(96, 165, 250) : wxColour(29, 78, 216);
    case LineRole::Tool:
        return m_darkTheme ? wxColour(251, 191, 36) : wxColour(180, 83, 9);
    case LineRole::Assistant:
        return m_darkTheme ? wxColour(52, 211, 153) : wxColour(4, 120, 87);
    }
    return bodyTextColour();
}

void LIXTEEN_AGENT_PANE::writeStyledSpan(const wxString& aText,
                                         const wxColour& aFg,
                                         const wxColour& aBg,
                                         bool aBold)
{
    if (!m_transcript || aText.IsEmpty())
    {
        return;
    }

    wxFont font = m_transcript->GetFont();
    font.SetWeight(aBold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
    const wxTextAttr attr(aFg, aBg, font);

    m_transcript->SetInsertionPointEnd();
    const long startPos = m_transcript->GetLastPosition();
    m_transcript->SetDefaultStyle(attr);
    m_transcript->AppendText(aText);
    const long endPos = m_transcript->GetLastPosition();
    if (endPos > startPos)
    {
        m_transcript->SetStyle(startPos, endPos, attr);
    }
}

void LIXTEEN_AGENT_PANE::rebuildTranscript()
{
    if (!m_transcript)
    {
        return;
    }

    const wxColour editBg     = editBgColour();
    const wxColour bodyCol    = bodyTextColour();
    wxFont         normalFont = m_transcript->GetFont();
    normalFont.SetWeight(wxFONTWEIGHT_NORMAL);

    m_transcript->Freeze();
    m_transcript->Clear();
    m_transcript->SetBackgroundColour(editBg);
    m_transcript->SetDefaultStyle(wxTextAttr(bodyCol, editBg, normalFont));

    for (std::size_t i = 0; i < m_entries.size(); ++i)
    {
        if (i > 0)
        {
            writeStyledSpan(wxS("\n"), bodyCol, editBg, false);
        }
        const auto& entry = m_entries[i];
        writeStyledSpan(entry.prefix, rolePrefixColour(entry.role), editBg, true);
        writeStyledSpan(wxString::FromUTF8(entry.body) + wxS("\n"), bodyCol, editBg, false);
    }

    if (m_streamingAssistant)
    {
        if (!m_entries.empty())
        {
            writeStyledSpan(wxS("\n"), bodyCol, editBg, false);
        }
        writeStyledSpan(wxString::FromUTF8("[助手] "), rolePrefixColour(LineRole::Assistant), editBg, true);
        if (!m_streamingBuffer.empty())
        {
            writeStyledSpan(wxString::FromUTF8(m_streamingBuffer), bodyCol, editBg, false);
        }
    }

    m_transcript->SetDefaultStyle(wxTextAttr(bodyCol, editBg, normalFont));
    m_transcript->Thaw();
    m_transcript->ShowPosition(m_transcript->GetLastPosition());
    m_transcript->Refresh();
}

void LIXTEEN_AGENT_PANE::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    const lixteen::wb::MacThemePalette pal    = lixteen::wb::GetMacPalette(aDark);
    const wxColour                     editBg = editBgColour();
    const wxColour                     fgCol  = bodyTextColour();

    SetBackgroundColour(pal.chromeBg);

    if (m_transcriptCard)
    {
        m_transcriptCard->SetCardColours(editBg, pal.hairline);
    }
    if (m_choiceCard)
    {
        m_choiceCard->SetCardColours(pal.surfaceBg, pal.accent);
        if (m_choiceTitleLabel)
        {
            m_choiceTitleLabel->SetBackgroundColour(pal.surfaceBg);
            m_choiceTitleLabel->SetForegroundColour(pal.textPrimary);
        }
        if (m_choiceScroll)
        {
            m_choiceScroll->SetBackgroundColour(pal.surfaceBg);
        }
        if (m_choiceNoteCtrl)
        {
            m_choiceNoteCtrl->SetBackgroundColour(editBg);
            m_choiceNoteCtrl->SetForegroundColour(fgCol);
        }
        if (!m_activeChoices.questions.empty())
        {
            rebuildChoiceCard();
        }
    }
    if (m_queueCard)
    {
        m_queueCard->SetCardColours(pal.surfaceBg, pal.hairline);
        if (m_queueTitleLabel)
        {
            m_queueTitleLabel->SetBackgroundColour(pal.surfaceBg);
            m_queueTitleLabel->SetForegroundColour(pal.textSecondary);
        }
        if (m_queueScroll)
        {
            m_queueScroll->SetBackgroundColour(pal.surfaceBg);
        }
        if (!m_promptQueue.empty())
        {
            rebuildQueueCard();
        }
    }
    if (m_composerCard)
    {
        updateComposerBorder();
    }
    if (m_composerDivider)
    {
        m_composerDivider->SetBackgroundColour(pal.hairline);
        m_composerDivider->Refresh();
    }
    if (m_inputHintLabel)
    {
        m_inputHintLabel->SetBackgroundColour(editBg);
        m_inputHintLabel->SetForegroundColour(pal.textSecondary);
    }
    if (m_footerHint)
    {
        m_footerHint->SetBackgroundColour(editBg);
        m_footerHint->SetForegroundColour(pal.textSecondary);
    }
    if (m_transcript)
    {
        rebuildTranscript();
    }
    if (m_input)
    {
        m_input->SetBackgroundColour(editBg);
        m_input->SetForegroundColour(fgCol);
        m_input->Refresh();
    }
    if (m_quickBarPanel)
    {
        m_quickBarPanel->SetBackgroundColour(pal.chromeBg);
    }
    for (lixteen::wb::MacToolbarButton* b : m_quickButtons)
    {
        if (b)
        {
            b->ApplyTheme(aDark);
        }
    }
    for (lixteen::wb::MacToolbarButton* b : m_buttons)
    {
        if (b)
        {
            b->ApplyTheme(aDark);
        }
    }
    updateResponsiveWidthLayout(GetClientSize().x, true);
    Refresh();
}

void LIXTEEN_AGENT_PANE::updateComposerBorder()
{
    if (!m_composerCard)
    {
        return;
    }
    const lixteen::wb::MacThemePalette pal    = lixteen::wb::GetMacPalette(m_darkTheme);
    const wxColour                     editBg = editBgColour();
    m_composerCard->SetCardColours(editBg, m_inputFocused ? pal.accent : pal.btnCapsuleBorder);
}

void LIXTEEN_AGENT_PANE::showReferenceMenu()
{
    if (!m_host || !m_refBtn)
    {
        return;
    }
    auto cfg = m_host->LoadAiEndpointConfig();
    std::vector<lixteen::wb::LixteenMenuEntry> entries;

    {
        lixteen::wb::LixteenMenuEntry hdr;
        hdr.kind  = lixteen::wb::LixteenMenuEntry::Kind::SectionHeader;
        hdr.label = wxString::FromUTF8("参考资料引用");
        entries.push_back(std::move(hdr));
    }
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label  = wxString::FromUTF8("+ 添加本地文件 (PDF / 文档)...");
        e.icon   = lixteen::wb::MacIconId::DocumentSheet;
        e.action = [this]()
        {
            if (!m_host) return;
            wxFileDialog dlg(this, wxString::FromUTF8("添加参考资料文件"), wxEmptyString, wxEmptyString,
                             wxString::FromUTF8("资料文件 (*.pdf;*.md;*.txt;*.csv;*.json;*.html;*.htm)|*.pdf;*.md;*.txt;*.csv;*.json;*.html;*.htm|全部文件 (*.*)|*.*"),
                             wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
            if (dlg.ShowModal() == wxID_OK)
            {
                auto next = m_host->LoadAiEndpointConfig();
                wxArrayString paths;
                dlg.GetPaths(paths);
                for (const wxString& p : paths)
                {
                    const std::string u8 = SafeUtf8(p);
                    if (!u8.empty() &&
                        std::find(next.reference_sources.begin(), next.reference_sources.end(), u8) ==
                            next.reference_sources.end())
                    {
                        next.reference_sources.push_back(u8);
                    }
                }
                m_host->SaveAiEndpointConfig(next);
                RefreshPaneState();
            }
        };
        entries.push_back(std::move(e));
    }
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label  = wxString::FromUTF8("+ 添加本地资料文件夹...");
        e.icon   = lixteen::wb::MacIconId::OpenFolder;
        e.action = [this]()
        {
            if (!m_host) return;
            wxDirDialog dlg(this, wxString::FromUTF8("选择参考资料目录"), wxEmptyString,
                            wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
            if (dlg.ShowModal() == wxID_OK)
            {
                const std::string u8 = SafeUtf8(dlg.GetPath());
                if (!u8.empty())
                {
                    auto next = m_host->LoadAiEndpointConfig();
                    if (std::find(next.reference_sources.begin(), next.reference_sources.end(), u8) ==
                        next.reference_sources.end())
                    {
                        next.reference_sources.push_back(u8);
                        m_host->SaveAiEndpointConfig(next);
                        RefreshPaneState();
                    }
                }
            }
        };
        entries.push_back(std::move(e));
    }
    {
        lixteen::wb::LixteenMenuEntry e;
        e.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
        e.label  = wxString::FromUTF8("+ 添加芯片手册或参考网址...");
        e.icon   = lixteen::wb::MacIconId::AiSparkles;
        e.action = [this]()
        {
            if (!m_host) return;
            const std::string url = PromptAgentSingleLineDialog(
                this, m_darkTheme, "添加在线参考网址",
                "输入公开 http(s):// 数据手册或技术文档网址：", "确定添加", "https://");
            if (url.size() > 8 && (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0))
            {
                auto next = m_host->LoadAiEndpointConfig();
                if (std::find(next.reference_sources.begin(), next.reference_sources.end(), url) ==
                    next.reference_sources.end())
                {
                    next.reference_sources.push_back(url);
                    m_host->SaveAiEndpointConfig(next);
                    RefreshPaneState();
                }
            }
        };
        entries.push_back(std::move(e));
    }

    if (!cfg.reference_sources.empty())
    {
        lixteen::wb::LixteenMenuEntry sep;
        sep.kind = lixteen::wb::LixteenMenuEntry::Kind::Separator;
        entries.push_back(std::move(sep));

        for (std::size_t i = 0; i < cfg.reference_sources.size() && i < 10; ++i)
        {
            std::string disp = cfg.reference_sources[i];
            if (disp.size() > 42)
            {
                disp = "..." + disp.substr(disp.size() - 39);
            }
            lixteen::wb::LixteenMenuEntry rem;
            rem.kind         = lixteen::wb::LixteenMenuEntry::Kind::Action;
            rem.label        = wxString::FromUTF8("移除: " + disp);
            rem.icon         = lixteen::wb::MacIconId::DeleteEraser;
            const std::size_t idx = i;
            rem.action       = [this, idx]()
            {
                if (!m_host) return;
                auto next = m_host->LoadAiEndpointConfig();
                if (idx < next.reference_sources.size())
                {
                    next.reference_sources.erase(next.reference_sources.begin() + static_cast<std::ptrdiff_t>(idx));
                    m_host->SaveAiEndpointConfig(next);
                    RefreshPaneState();
                }
            };
            entries.push_back(std::move(rem));
        }
    }
    lixteen::wb::ShowLixteenPopupMenu(m_refBtn, entries);
}

void LIXTEEN_AGENT_PANE::submitPrompt()
{
    if (!m_host || !m_input)
    {
        return;
    }
    if (m_busy)
    {
        enqueueInputPrompt();
        return;
    }
    const std::string prompt = SafeUtf8(m_input->GetValue());
    if (prompt.find_first_not_of(" \t\r\n") == std::string::npos)
    {
        return;
    }
    m_input->Clear();
    DismissChoiceCard();
    m_host->SendAgentChatPrompt(prompt);
}

void LIXTEEN_AGENT_PANE::enqueueInputPrompt()
{
    if (!m_input)
    {
        return;
    }
    const std::string prompt = SafeUtf8(m_input->GetValue());
    if (prompt.find_first_not_of(" \t\r\n") == std::string::npos)
    {
        return;
    }
    m_input->Clear();
    EnqueuePrompt(prompt);
}

void LIXTEEN_AGENT_PANE::steerInputPromptNow()
{
    if (!m_host || !m_input)
    {
        return;
    }
    const std::string prompt = SafeUtf8(m_input->GetValue());
    if (prompt.find_first_not_of(" \t\r\n") == std::string::npos)
    {
        // If input is empty but prompts are queued, integrate the entire queue right now
        if (!m_promptQueue.empty())
        {
            std::vector<std::string> allQueued(m_promptQueue.begin(), m_promptQueue.end());
            m_promptQueue.clear();
            rebuildQueueCard();
            m_host->SteerAgentChatPrompt({}, allQueued);
        }
        return;
    }
    m_input->Clear();
    DismissChoiceCard();
    m_host->SteerAgentChatPrompt(prompt);
}

void LIXTEEN_AGENT_PANE::EnqueuePrompt(std::string_view aPrompt)
{
    std::string trimmed(aPrompt);
    const auto  first = trimmed.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
    {
        return;
    }
    const auto last = trimmed.find_last_not_of(" \t\r\n");
    trimmed         = trimmed.substr(first, last - first + 1);
    m_promptQueue.push_back(trimmed);
    rebuildQueueCard();

    std::string preview = trimmed;
    for (char& ch : preview)
    {
        if (ch == '\r' || ch == '\n') ch = ' ';
    }
    if (preview.size() > 72)
    {
        // Trim safely on UTF-8 boundary
        size_t cut = 72;
        while (cut > 0 && (static_cast<unsigned char>(preview[cut]) & 0xC0) == 0x80) --cut;
        preview = preview.substr(0, cut) + "…";
    }
    AppendSystemLine("已加入待执行队列 (#" + std::to_string(m_promptQueue.size()) + ")：" + preview);
}

std::string LIXTEEN_AGENT_PANE::PopNextQueuedPrompt()
{
    if (m_promptQueue.empty())
    {
        return {};
    }
    std::string next = std::move(m_promptQueue.front());
    m_promptQueue.pop_front();
    rebuildQueueCard();
    return next;
}

void LIXTEEN_AGENT_PANE::ClearPromptQueue()
{
    if (m_promptQueue.empty())
    {
        return;
    }
    m_promptQueue.clear();
    rebuildQueueCard();
}

void LIXTEEN_AGENT_PANE::DismissChoiceCard()
{
    m_activeChoices = {};
    m_choiceSelections.clear();
    m_choiceOptionButtons.clear();
    if (m_choiceItemsSizer)
    {
        lixteen::wb::SafeClearSizer(m_choiceItemsSizer);
    }
    if (m_choiceNoteCtrl)
    {
        m_choiceNoteCtrl->Clear();
    }
    if (m_choiceCard && m_choiceCard->IsShown())
    {
        m_choiceCard->Hide();
        Layout();
    }
}

void LIXTEEN_AGENT_PANE::presentChoicesFromAssistantReply(std::string_view aReply)
{
    const auto parsed = lixteen::agent::ExtractInteractiveChoicesFromReply(aReply);
    if (parsed.from_structured_block && !m_entries.empty() &&
        m_entries.back().role == LineRole::Assistant)
    {
        m_entries.back().body = parsed.cleaned_reply;
        rebuildTranscript();
    }

    if (parsed.questions.empty())
    {
        DismissChoiceCard();
        return;
    }

    m_activeChoices = parsed;
    m_choiceSelections.clear();
    m_choiceSelections.resize(m_activeChoices.questions.size());
    for (size_t qi = 0; qi < m_activeChoices.questions.size(); ++qi)
    {
        const auto& q = m_activeChoices.questions[qi];
        int         recIdx = 0;
        for (size_t oi = 0; oi < q.options.size(); ++oi)
        {
            if (q.options[oi].recommended)
            {
                recIdx = static_cast<int>(oi);
                break;
            }
        }
        if (!q.options.empty())
        {
            m_choiceSelections[qi].push_back(recIdx);
        }
    }
    if (m_choiceNoteCtrl)
    {
        m_choiceNoteCtrl->Clear();
    }
    rebuildChoiceCard();
}

void LIXTEEN_AGENT_PANE::rebuildChoiceCard()
{
    if (!m_choiceCard || !m_choiceScroll || !m_choiceItemsSizer)
    {
        return;
    }
    if (m_activeChoices.questions.empty())
    {
        m_choiceCard->Hide();
        Layout();
        return;
    }

    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_darkTheme);
    m_choiceCard->Freeze();
    m_choiceCard->SetCardColours(pal.surfaceBg, pal.accent);
    if (m_choiceTitleLabel)
    {
        const std::string ttl = m_activeChoices.summary_title.empty()
                                    ? "请点选确认方案（已预选推荐项）"
                                    : m_activeChoices.summary_title;
        m_choiceTitleLabel->SetLabel(wxString::FromUTF8(ttl));
        m_choiceTitleLabel->SetBackgroundColour(pal.surfaceBg);
        m_choiceTitleLabel->SetForegroundColour(pal.textPrimary);
    }
    m_choiceScroll->SetBackgroundColour(pal.surfaceBg);
    lixteen::wb::SafeClearSizer(m_choiceItemsSizer);
    m_choiceOptionButtons.clear();
    m_choiceOptionButtons.resize(m_activeChoices.questions.size());

    auto isSelected = [this](size_t qi, int oi) -> bool
    {
        if (qi >= m_choiceSelections.size()) return false;
        const auto& v = m_choiceSelections[qi];
        return std::find(v.begin(), v.end(), oi) != v.end();
    };

    for (size_t qi = 0; qi < m_activeChoices.questions.size(); ++qi)
    {
        const auto& q = m_activeChoices.questions[qi];
        std::string qHdr = std::to_string(qi + 1) + ". " + q.title +
                           (q.multi_select ? "（可多选）" : "");
        auto* qLbl = new wxStaticText(m_choiceScroll, wxID_ANY, wxString::FromUTF8(qHdr));
        wxFont qf  = qLbl->GetFont();
        qf.SetPointSize(std::max(8, qf.GetPointSize() - 1));
        qf.SetWeight(wxFONTWEIGHT_BOLD);
        qLbl->SetFont(qf);
        qLbl->SetBackgroundColour(pal.surfaceBg);
        qLbl->SetForegroundColour(pal.textPrimary);
        m_choiceItemsSizer->Add(qLbl, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(3));

        auto* wrap = new wxWrapSizer(wxHORIZONTAL, wxWRAPSIZER_DEFAULT_FLAGS);
        for (size_t oi = 0; oi < q.options.size(); ++oi)
        {
            const auto& opt = q.options[oi];
            std::string btnText = opt.label;
            if (opt.recommended && btnText.find("推荐") == std::string::npos)
            {
                btnText += " · 推荐";
            }
            const bool sel = isSelected(qi, static_cast<int>(oi));
            auto*      btn = new lixteen::wb::MacToolbarButton(
                m_choiceScroll, wxID_ANY, wxString::FromUTF8(btnText),
                lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
            btn->SetUseParentBg(true);
            btn->SetMinHeightDip(24);
            btn->SetStatusDot(true, sel);
            btn->SetActive(sel);
            btn->ApplyTheme(m_darkTheme);
            if (!opt.detail.empty())
            {
                btn->SetToolTip(wxString::FromUTF8(opt.detail));
            }
            btn->Bind(wxEVT_BUTTON, [this, qi, oi](wxCommandEvent&)
            {
                if (qi >= m_activeChoices.questions.size() || qi >= m_choiceSelections.size())
                {
                    return;
                }
                const bool multi = m_activeChoices.questions[qi].multi_select;
                auto&      selVec = m_choiceSelections[qi];
                const int  idx    = static_cast<int>(oi);
                if (multi)
                {
                    auto it = std::find(selVec.begin(), selVec.end(), idx);
                    if (it != selVec.end())
                    {
                        if (selVec.size() > 1) selVec.erase(it);
                    }
                    else
                    {
                        selVec.push_back(idx);
                    }
                }
                else
                {
                    selVec = {idx};
                }
                // Update visual active states in place without rebuilding scroll
                if (qi < m_choiceOptionButtons.size())
                {
                    for (size_t k = 0; k < m_choiceOptionButtons[qi].size(); ++k)
                    {
                        auto* b = m_choiceOptionButtons[qi][k];
                        if (!b) continue;
                        const bool on = std::find(selVec.begin(), selVec.end(), static_cast<int>(k)) != selVec.end();
                        b->SetStatusDot(true, on);
                        b->SetActive(on);
                    }
                }
            });
            m_choiceOptionButtons[qi].push_back(btn);
            wrap->Add(btn, 0, wxRIGHT | wxBOTTOM, FromDIP(4));
        }
        m_choiceItemsSizer->Add(wrap, 0, wxEXPAND | wxBOTTOM, FromDIP(3));
    }

    m_choiceScroll->FitInside();
    const wxSize bestInner = m_choiceItemsSizer->CalcMin();
    const int    targetH   = std::clamp(bestInner.y + FromDIP(6), FromDIP(68), FromDIP(205));
    m_choiceScroll->SetMinSize(wxSize(-1, targetH));
    m_choiceScroll->SetMaxSize(wxSize(-1, FromDIP(210)));
    m_choiceCard->Show();
    m_choiceCard->Thaw();
    Layout();
    Refresh();
}

void LIXTEEN_AGENT_PANE::submitChoiceSelections(bool aUseRecommendedOnly)
{
    if (!m_host || m_activeChoices.questions.empty())
    {
        return;
    }

    std::vector<std::vector<int>> chosen = m_choiceSelections;
    if (aUseRecommendedOnly)
    {
        chosen.clear();
        chosen.resize(m_activeChoices.questions.size());
        for (size_t qi = 0; qi < m_activeChoices.questions.size(); ++qi)
        {
            const auto& q = m_activeChoices.questions[qi];
            int         recIdx = 0;
            for (size_t oi = 0; oi < q.options.size(); ++oi)
            {
                if (q.options[oi].recommended)
                {
                    recIdx = static_cast<int>(oi);
                    break;
                }
            }
            if (!q.options.empty())
            {
                chosen[qi].push_back(recIdx);
            }
        }
    }

    const std::string customNote =
        (m_choiceNoteCtrl && !aUseRecommendedOnly) ? SafeUtf8(m_choiceNoteCtrl->GetValue()) : std::string();
    const std::string prompt =
        lixteen::agent::FormatChoiceSelectionsPrompt(m_activeChoices, chosen, customNote);

    DismissChoiceCard();
    if (m_busy)
    {
        m_host->SteerAgentChatPrompt(prompt);
    }
    else
    {
        m_host->SendAgentChatPrompt(prompt);
    }
}

void LIXTEEN_AGENT_PANE::rebuildQueueCard()
{
    if (!m_queueCard || !m_queueScroll || !m_queueListSizer)
    {
        return;
    }
    if (m_promptQueue.empty())
    {
        m_queueRowButtons.clear();
        lixteen::wb::SafeClearSizer(m_queueListSizer);
        m_queueCard->Hide();
        Layout();
        return;
    }

    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_darkTheme);
    m_queueCard->Freeze();
    m_queueCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_queueTitleLabel)
    {
        const std::string hdr =
            "待执行队列 (" + std::to_string(m_promptQueue.size()) +
            (m_busy ? ") · 按序分步执行" : ") · 已暂停");
        m_queueTitleLabel->SetLabel(wxString::FromUTF8(hdr));
        m_queueTitleLabel->SetBackgroundColour(pal.surfaceBg);
        m_queueTitleLabel->SetForegroundColour(pal.textSecondary);
    }
    if (m_queueActionBtn)
    {
        m_queueActionBtn->SetLabel(wxString::FromUTF8(m_busy ? "全部整合" : "继续执行"));
        m_queueActionBtn->SetToolTip(wxString::FromUTF8(
            m_busy ? "中止当前思考并将进行中任务与全部队列提示词整合后立即发送"
                   : "从队首继续按顺序执行队列中的提示词"));
    }

    m_queueScroll->SetBackgroundColour(pal.surfaceBg);
    lixteen::wb::SafeClearSizer(m_queueListSizer);
    m_queueRowButtons.clear();

    for (size_t idx = 0; idx < m_promptQueue.size(); ++idx)
    {
        auto* row = new wxBoxSizer(wxHORIZONTAL);

        std::string oneLine = m_promptQueue[idx];
        for (char& ch : oneLine)
        {
            if (ch == '\r' || ch == '\n') ch = ' ';
        }
        std::string disp = std::to_string(idx + 1) + ". " + oneLine;
        if (disp.size() > 64)
        {
            size_t cut = 64;
            while (cut > 0 && (static_cast<unsigned char>(disp[cut]) & 0xC0) == 0x80) --cut;
            disp = disp.substr(0, cut) + "…";
        }

        auto* lbl = new wxStaticText(
            m_queueScroll, wxID_ANY, wxString::FromUTF8(disp),
            wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        wxFont lf = lbl->GetFont();
        lf.SetPointSize(std::max(8, lf.GetPointSize() - 1));
        lbl->SetFont(lf);
        lbl->SetBackgroundColour(pal.surfaceBg);
        lbl->SetForegroundColour(pal.textPrimary);
        lbl->SetToolTip(wxString::FromUTF8(m_promptQueue[idx]));
        row->Add(lbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        auto* steerOne = new lixteen::wb::MacToolbarButton(
            m_queueScroll, wxID_ANY, wxString::FromUTF8("整合"),
            lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
        steerOne->SetUseParentBg(true);
        steerOne->SetMinHeightDip(20);
        steerOne->ApplyTheme(m_darkTheme);
        steerOne->SetToolTip(wxString::FromUTF8("立即取出本条并与当前任务整合发送"));
        steerOne->Bind(wxEVT_BUTTON, [this, idx](wxCommandEvent&)
        {
            if (IsBeingDeleted() || !m_host || idx >= m_promptQueue.size()) return;
            const std::string chosen = m_promptQueue[idx];
            m_promptQueue.erase(m_promptQueue.begin() + static_cast<std::ptrdiff_t>(idx));
            rebuildQueueCard();
            wxWeakRef<LIXTEEN_AGENT_PANE> self(this);
            CallAfter([self, chosen]()
            {
                if (self && !self->IsBeingDeleted() && self->m_host)
                {
                    self->m_host->SteerAgentChatPrompt(chosen);
                }
            });
        });
        m_queueRowButtons.push_back(steerOne);
        row->Add(steerOne, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

        auto* delOne = new lixteen::wb::MacToolbarButton(
            m_queueScroll, wxID_ANY, wxString::FromUTF8("×"),
            lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
        delOne->SetUseParentBg(true);
        delOne->SetMinHeightDip(20);
        delOne->ApplyTheme(m_darkTheme);
        delOne->SetToolTip(wxString::FromUTF8("从队列中移除"));
        delOne->Bind(wxEVT_BUTTON, [this, idx](wxCommandEvent&)
        {
            if (IsBeingDeleted() || idx >= m_promptQueue.size()) return;
            m_promptQueue.erase(m_promptQueue.begin() + static_cast<std::ptrdiff_t>(idx));
            rebuildQueueCard();
        });
        m_queueRowButtons.push_back(delOne);
        row->Add(delOne, 0, wxALIGN_CENTER_VERTICAL);

        m_queueListSizer->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(2));
    }

    m_queueScroll->FitInside();
    const int rowH    = FromDIP(24);
    const int targetH = std::min(FromDIP(96), std::max(rowH, static_cast<int>(m_promptQueue.size()) * rowH + FromDIP(4)));
    m_queueScroll->SetMinSize(wxSize(-1, targetH));
    m_queueScroll->SetMaxSize(wxSize(-1, FromDIP(100)));
    m_queueCard->Show();
    m_queueCard->Thaw();
    Layout();
    Refresh();
}

void LIXTEEN_AGENT_PANE::appendLine(LineRole aRole, const wxString& aPrefix, std::string_view aBody)
{
    if (m_streamingAssistant)
    {
        FinalizeAssistantStream();
    }
    const bool needLeadingBreak = !m_entries.empty();
    m_entries.push_back(TranscriptEntry{aRole, aPrefix, std::string(aBody)});

    if (!m_transcript)
    {
        return;
    }

    const wxColour editBg  = editBgColour();
    const wxColour bodyCol = bodyTextColour();
    if (needLeadingBreak)
    {
        writeStyledSpan(wxS("\n"), bodyCol, editBg, false);
    }
    writeStyledSpan(aPrefix, rolePrefixColour(aRole), editBg, true);
    writeStyledSpan(wxString::FromUTF8(std::string(aBody)) + wxS("\n"), bodyCol, editBg, false);
    m_transcript->ShowPosition(m_transcript->GetLastPosition());
}

void LIXTEEN_AGENT_PANE::AppendSystemLine(std::string_view aText)
{
    appendLine(LineRole::System, wxString::FromUTF8("[系统] "), aText);
}

void LIXTEEN_AGENT_PANE::AppendUserMessage(std::string_view aPrompt)
{
    appendLine(LineRole::User, wxString::FromUTF8("[我] "), aPrompt);
}

void LIXTEEN_AGENT_PANE::AppendToolStep(std::string_view aLine)
{
    appendLine(LineRole::Tool, wxString::FromUTF8("  [工具] "), aLine);
}

void LIXTEEN_AGENT_PANE::AppendAssistantReply(std::string_view aReply)
{
    appendLine(LineRole::Assistant, wxString::FromUTF8("[助手] "), aReply);
    presentChoicesFromAssistantReply(aReply);
}

void LIXTEEN_AGENT_PANE::AppendAssistantStreamDelta(std::string_view aDelta)
{
    if (!m_transcript || aDelta.empty())
    {
        return;
    }

    const wxColour editBg  = editBgColour();
    const wxColour bodyCol = bodyTextColour();
    if (!m_streamingAssistant)
    {
        if (!m_entries.empty())
        {
            writeStyledSpan(wxS("\n"), bodyCol, editBg, false);
        }
        m_streamingBuffer.clear();
        writeStyledSpan(wxString::FromUTF8("[助手] "), rolePrefixColour(LineRole::Assistant), editBg, true);
        m_streamingAssistant = true;
    }

    m_streamingBuffer.append(aDelta);
    writeStyledSpan(wxString::FromUTF8(std::string(aDelta)), bodyCol, editBg, false);
    m_transcript->ShowPosition(m_transcript->GetLastPosition());
}

void LIXTEEN_AGENT_PANE::FinalizeAssistantStream()
{
    if (!m_streamingAssistant)
    {
        return;
    }
    m_streamingAssistant = false;
    const std::string completed = std::move(m_streamingBuffer);
    m_entries.push_back(TranscriptEntry{
        LineRole::Assistant,
        wxString::FromUTF8("[助手] "),
        completed,
    });
    m_streamingBuffer.clear();
    if (m_transcript)
    {
        writeStyledSpan(wxS("\n"), bodyTextColour(), editBgColour(), false);
        m_transcript->ShowPosition(m_transcript->GetLastPosition());
    }
    presentChoicesFromAssistantReply(completed);
}

void LIXTEEN_AGENT_PANE::ClearTranscript()
{
    m_streamingAssistant = false;
    m_entries.clear();
    m_streamingBuffer.clear();
    DismissChoiceCard();
    ClearPromptQueue();
    if (m_transcript)
    {
        const wxColour editBg     = editBgColour();
        const wxColour bodyCol    = bodyTextColour();
        wxFont         normalFont = m_transcript->GetFont();
        normalFont.SetWeight(wxFONTWEIGHT_NORMAL);
        m_transcript->Clear();
        m_transcript->SetBackgroundColour(editBg);
        m_transcript->SetDefaultStyle(wxTextAttr(bodyCol, editBg, normalFont));
    }
}

std::string LIXTEEN_AGENT_PANE::GetTranscriptUtf8() const
{
    return m_transcript ? SafeUtf8(m_transcript->GetValue()) : std::string();
}

bool LIXTEEN_AGENT_PANE::VerifyThemeContrast(bool aExpectedDark, std::string* aOutDiag) const
{
    auto failWith = [&](const std::string& reason) -> bool
    {
        if (aOutDiag)
        {
            *aOutDiag = reason;
        }
        return false;
    };

    if (!m_transcript || !m_input)
    {
        return failWith("transcript or input control is null");
    }
    if (m_darkTheme != aExpectedDark)
    {
        return failWith("m_darkTheme flag mismatch");
    }
    if (!m_input->GetHint().IsEmpty())
    {
        return failWith("multiline input unexpectedly uses wxTextEntry::SetHint");
    }

    const bool isEyeCare = !aExpectedDark &&
                           (LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::EYECARE);
    auto isExpectedBg = [&](const wxColour& c) -> bool
    {
        if (aExpectedDark)
        {
            return IsDarkBg(c);
        }
        return isEyeCare ? IsEyeCareBg(c) : IsWhiteBg(c);
    };

    const wxColour ctrlBg = m_transcript->GetBackgroundColour();
    if (!isExpectedBg(ctrlBg))
    {
        return failWith("transcript background out of range: " + FormatRgb(ctrlBg));
    }

    const long lastPos = m_transcript->GetLastPosition();
    if (lastPos <= 0)
    {
        return failWith("transcript is empty during contrast check");
    }

    int        checkedChars = 0;
    const long step         = std::max(1L, lastPos / 128L);
    auto checkOffset        = [&](long pos) -> bool
    {
        if (pos < 0 || pos >= lastPos)
        {
            return true;
        }
        const wxString ch = m_transcript->GetRange(pos, pos + 1);
        if (ch.IsEmpty() || ch == wxS("\r") || ch == wxS("\n") || ch == wxS(" ") || ch == wxS("\t"))
        {
            return true;
        }

        wxTextAttr attr;
        if (!m_transcript->GetStyle(pos, attr))
        {
            return failWith("GetStyle failed at pos " + std::to_string(pos));
        }
        if (!attr.HasTextColour())
        {
            return failWith("missing text colour at pos " + std::to_string(pos));
        }
        if (!attr.HasBackgroundColour())
        {
            return failWith("missing explicit span background colour at pos " + std::to_string(pos));
        }

        const wxColour spanFg = attr.GetTextColour();
        const wxColour spanBg = attr.GetBackgroundColour();
        if (!isExpectedBg(spanBg))
        {
            return failWith("span bg mismatch at pos " + std::to_string(pos) + ": " + FormatRgb(spanBg));
        }

        const double fgLum = ColourLuminance(spanFg);
        const double bgLum = ColourLuminance(spanBg);
        if (!aExpectedDark)
        {
            if (fgLum >= 125.0 || std::abs(bgLum - fgLum) < 130.0)
            {
                return failWith("light text contrast too low at pos " + std::to_string(pos) +
                                " fg=" + FormatRgb(spanFg) + " bg=" + FormatRgb(spanBg));
            }
        }
        else
        {
            if (fgLum <= 135.0 || std::abs(fgLum - bgLum) < 110.0)
            {
                return failWith("dark text contrast too low at pos " + std::to_string(pos) +
                                " fg=" + FormatRgb(spanFg) + " bg=" + FormatRgb(spanBg));
            }
        }

        ++checkedChars;
        return true;
    };

    for (long pos = 0; pos < std::min(lastPos, 48L); ++pos)
    {
        if (!checkOffset(pos))
        {
            return false;
        }
    }
    for (long pos = 0; pos < lastPos; pos += step)
    {
        if (!checkOffset(pos))
        {
            return false;
        }
    }
    for (long pos = std::max(0L, lastPos - 48L); pos < lastPos; ++pos)
    {
        if (!checkOffset(pos))
        {
            return false;
        }
    }
    if (checkedChars == 0)
    {
        return failWith("no visible glyph positions sampled in transcript");
    }

    auto verifyInputColours = [&](const char* phase) -> bool
    {
        const wxColour inBg = m_input->GetBackgroundColour();
        const wxColour inFg = m_input->GetForegroundColour();
        if (!isExpectedBg(inBg))
        {
            return failWith(std::string(phase) + " input bg mismatch: " + FormatRgb(inBg));
        }
        const double bgLum = ColourLuminance(inBg);
        const double fgLum = ColourLuminance(inFg);
        if (std::abs(fgLum - bgLum) < 180.0)
        {
            return failWith(std::string(phase) + " input fg/bg contrast < 180: fg=" +
                            FormatRgb(inFg) + " bg=" + FormatRgb(inBg));
        }
        return true;
    };

    if (!verifyInputColours("pre-focus"))
    {
        return false;
    }

    if (m_input->IsShownOnScreen() && m_input->IsEnabled())
    {
        wxWindow* prevFocus = wxWindow::FindFocus();
        const_cast<wxTextCtrl*>(m_input)->SetFocus();
        if (!verifyInputColours("post-focus"))
        {
            if (prevFocus && prevFocus != m_input)
            {
                prevFocus->SetFocus();
            }
            return false;
        }
        if (prevFocus && prevFocus != m_input)
        {
            prevFocus->SetFocus();
        }
    }

    if (aOutDiag)
    {
        *aOutDiag = "ok (checked_chars=" + std::to_string(checkedChars) +
                    ", ctrl_bg=" + FormatRgb(ctrlBg) +
                    ", input_bg=" + FormatRgb(m_input->GetBackgroundColour()) +
                    ", input_fg=" + FormatRgb(m_input->GetForegroundColour()) + ")";
    }
    return true;
}

void LIXTEEN_AGENT_PANE::SetChatRunning(bool aRunning)
{
    m_busy = aRunning;
    RefreshPaneState();
}

void LIXTEEN_AGENT_PANE::RefreshPaneState()
{
    bool layoutDirty = false;
    if (m_host)
    {
        layoutDirty |= syncModelAndModeButtons();
        const bool mcpOn = m_host->IsExternalMcpEnabled();
        if (m_mcpToggleBtn)
        {
            const wxString mcpLbl = wxString::FromUTF8("MCP");
            if (m_mcpToggleBtn->GetLabel() != mcpLbl)
            {
                m_mcpToggleBtn->SetLabel(mcpLbl);
                layoutDirty = true;
            }
            m_mcpToggleBtn->SetStatusDot(true, mcpOn);
        }
        if (m_undoBtn)
        {
            m_undoBtn->Enable(!m_busy && m_host->GetUndoableAgentBatchCount() > 0);
        }
        if (m_refBtn)
        {
            const auto        cfg = m_host->LoadAiEndpointConfig();
            const bool        compactRef = (m_responsiveTier >= 2);
            const std::string refLbl =
                cfg.reference_sources.empty()
                    ? (compactRef ? "资料" : "+ 资料")
                    : ((compactRef ? "资料(" : "+ 资料(") +
                       std::to_string(cfg.reference_sources.size()) + ")");
            const wxString wxRef = wxString::FromUTF8(refLbl);
            if (m_refBtn->GetLabel() != wxRef)
            {
                m_refBtn->SetLabel(wxRef);
                layoutDirty = true;
            }
        }
    }

    if (m_modelPickerBtn)
    {
        m_modelPickerBtn->Enable(!m_busy);
    }
    if (m_autoModeBtn)
    {
        m_autoModeBtn->Enable(!m_busy);
    }
    if (m_clearBtn)
    {
        m_clearBtn->Enable(!m_busy);
    }
    if (m_input)
    {
        // Keep input ALWAYS active so the user can queue follow-up prompts or steer mid-turn
        m_input->Enable(true);
    }
    if (m_inputHintLabel)
    {
        const wxString wantHint =
            (m_responsiveTier >= 2)
                ? wxString::FromUTF8(m_busy ? "解析中..." : "输入需求")
                : ((m_responsiveTier == 1)
                       ? wxString::FromUTF8(m_busy ? "解析中 · Enter 加队列" : "输入需求 (Enter 发送)")
                       : wxString::FromUTF8(
                             m_busy ? "解析中 · Enter 加队列 · Shift+Enter 立即整合"
                                    : "在此输入需求 (Enter 发送 · Ctrl+Enter 换行)"));
        if (m_inputHintLabel->GetLabel() != wantHint)
        {
            m_inputHintLabel->SetLabel(wantHint);
            layoutDirty = true;
        }
    }
    if (m_footerHint)
    {
        const wxString wantFoot =
            wxString::FromUTF8(m_busy ? "" : "支持引用资料与联网查芯片手册");
        if (m_footerHint->GetLabel() != wantFoot)
        {
            m_footerHint->SetLabel(wantFoot);
            layoutDirty = true;
        }
    }
    if (m_queueAddBtn)
    {
        if (m_queueAddBtn->IsShown() != m_busy)
        {
            m_queueAddBtn->Show(m_busy);
            layoutDirty = true;
        }
    }
    if (m_steerNowBtn)
    {
        if (m_steerNowBtn->IsShown() != m_busy)
        {
            m_steerNowBtn->Show(m_busy);
            layoutDirty = true;
        }
    }
    if (!m_promptQueue.empty())
    {
        rebuildQueueCard();
    }
    if (m_sendStopBtn)
    {
        const auto wantSendVar = m_busy ? lixteen::wb::MacButtonVariant::DangerSoft
                                        : lixteen::wb::MacButtonVariant::PrimaryAccent;
        if (m_sendStopBtn->GetVariant() != wantSendVar)
        {
            m_sendStopBtn->SetVariant(wantSendVar);
        }
        const wxString sendLbl = wxString::FromUTF8(m_busy ? "停止" : "发送");
        if (m_sendStopBtn->GetLabel() != sendLbl)
        {
            m_sendStopBtn->SetLabel(sendLbl);
            layoutDirty = true;
        }
    }
    if (layoutDirty)
    {
        if (m_composerCard)
        {
            m_composerCard->Layout();
        }
        Layout();
    }
    updateResponsiveWidthLayout(GetClientSize().x, false);
}

std::string LIXTEEN_AGENT_PANE::GetSendButtonLabelUtf8() const
{
    return m_sendStopBtn ? m_sendStopBtn->GetLabel().utf8_string() : std::string();
}

std::string LIXTEEN_AGENT_PANE::GetModelPickerLabelUtf8() const
{
    return m_modelPickerBtn ? m_modelPickerBtn->GetLabel().utf8_string() : std::string();
}
