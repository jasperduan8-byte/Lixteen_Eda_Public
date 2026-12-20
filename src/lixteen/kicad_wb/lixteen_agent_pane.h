#pragma once

#include "lixteen/agent/agent_interaction.h"

#include <wx/panel.h>

#include <atomic>
#include <deque>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class wxBoxSizer;
class wxColour;
class wxKeyEvent;
class wxScrolledWindow;
class wxStaticText;
class wxTextCtrl;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{
class MacCardPanel;
class MacToolbarButton;
}  // namespace lixteen::wb

/**
 * Built-in macOS-styled AI Design Agent Copilot panel ("AI 设计助手").
 * Connects to the shared LIXTEEN_WORKBENCH_HOST tool gateway and displays
 * external MCP IPC readiness alongside multi-turn design synthesis & undo controls.
 */
class LIXTEEN_AGENT_PANE : public wxPanel
{
public:
    LIXTEEN_AGENT_PANE(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost);
    ~LIXTEEN_AGENT_PANE() override;

    void RefreshPaneState();
    void RebuildQuickCommandBar();
    std::vector<std::string> GetQuickCommandTitles() const;
    bool VerifyQuickBarNoClip(std::string* aOutDiag = nullptr) const;
    void ApplyTheme(bool aDark);
    void SetChatRunning(bool aRunning);

    void AppendSystemLine(std::string_view aText);
    void AppendUserMessage(std::string_view aPrompt);
    void AppendToolStep(std::string_view aLine);
    void AppendAssistantReply(std::string_view aReply);
    void AppendAssistantStreamDelta(std::string_view aDelta);
    void FinalizeAssistantStream();
    bool IsAssistantStreaming() const { return m_streamingAssistant; }
    void ClearTranscript();
    void DismissChoiceCard();
    void EnqueuePrompt(std::string_view aPrompt);
    bool HasQueuedPrompts() const { return !m_promptQueue.empty(); }
    size_t QueuedPromptCount() const { return m_promptQueue.size(); }
    std::string PopNextQueuedPrompt();
    void ClearPromptQueue();
    bool HasActiveChoiceCard() const { return !m_activeChoices.questions.empty(); }
    std::string GetTranscriptUtf8() const;
    bool VerifyThemeContrast(bool aExpectedDark, std::string* aOutDiag = nullptr) const;
    wxTextCtrl* TranscriptCtrl() const { return m_transcript; }
    wxTextCtrl* InputCtrl() const { return m_input; }
    std::string GetSendButtonLabelUtf8() const;
    std::string GetModelPickerLabelUtf8() const;

private:
    enum class LineRole
    {
        System,
        User,
        Tool,
        Assistant
    };

    struct TranscriptEntry
    {
        LineRole    role = LineRole::System;
        wxString    prefix;
        std::string body;
    };

    void buildTopControlRow(wxSizer* aRoot);
    void updateResponsiveWidthLayout(int aWidthPx, bool aForce = false);
    void showModelPickerMenu();
    void showMcpActionMenu();
    void showReferenceMenu();
    void showQuickCommandContextMenu(wxWindow* aAnchor, int aCmdIndex);
    void updateComposerBorder();
    bool syncModelAndModeButtons();
    wxColour editBgColour() const;
    wxColour bodyTextColour() const;
    wxColour rolePrefixColour(LineRole aRole) const;
    void writeStyledSpan(const wxString& aText, const wxColour& aFg, const wxColour& aBg, bool aBold);
    void rebuildTranscript();
    void presentChoicesFromAssistantReply(std::string_view aReply);
    void rebuildChoiceCard();
    void submitChoiceSelections(bool aUseRecommendedOnly);
    void rebuildQueueCard();
    void submitPrompt();
    void enqueueInputPrompt();
    void steerInputPromptNow();
    void appendLine(LineRole aRole, const wxString& aPrefix, std::string_view aBody);

    LIXTEEN_WORKBENCH_HOST*                    m_host               = nullptr;
    lixteen::wb::MacToolbarButton*             m_modelPickerBtn     = nullptr;
    lixteen::wb::MacToolbarButton*             m_autoModeBtn        = nullptr;
    lixteen::wb::MacToolbarButton*             m_mcpToggleBtn       = nullptr;
    lixteen::wb::MacToolbarButton*             m_toInspectorBtn     = nullptr;
    lixteen::wb::MacToolbarButton*             m_settingsBtn        = nullptr;
    lixteen::wb::MacCardPanel*                 m_transcriptCard     = nullptr;
    wxTextCtrl*                                m_transcript         = nullptr;

    // Interactive clickable confirmation choice card (shown when AI asks user to confirm options)
    lixteen::wb::MacCardPanel*                 m_choiceCard         = nullptr;
    wxStaticText*                              m_choiceTitleLabel   = nullptr;
    lixteen::wb::MacToolbarButton*             m_choiceCloseBtn     = nullptr;
    wxScrolledWindow*                          m_choiceScroll       = nullptr;
    wxBoxSizer*                                m_choiceItemsSizer   = nullptr;
    wxTextCtrl*                                m_choiceNoteCtrl     = nullptr;
    lixteen::wb::MacToolbarButton*             m_choiceRecBtn       = nullptr;
    lixteen::wb::MacToolbarButton*             m_choiceConfirmBtn   = nullptr;
    std::vector<std::vector<lixteen::wb::MacToolbarButton*>> m_choiceOptionButtons;
    lixteen::agent::ParsedAgentChoices         m_activeChoices;
    std::vector<std::vector<int>>              m_choiceSelections;

    // Concurrent prompt queue tray (shown when user queues follow-up prompts while AI is running)
    lixteen::wb::MacCardPanel*                 m_queueCard          = nullptr;
    wxStaticText*                              m_queueTitleLabel    = nullptr;
    lixteen::wb::MacToolbarButton*             m_queueActionBtn     = nullptr;
    lixteen::wb::MacToolbarButton*             m_queueClearBtn      = nullptr;
    wxScrolledWindow*                          m_queueScroll        = nullptr;
    wxBoxSizer*                                m_queueListSizer     = nullptr;
    std::vector<lixteen::wb::MacToolbarButton*> m_queueRowButtons;
    std::deque<std::string>                    m_promptQueue;

    lixteen::wb::MacCardPanel*                 m_composerCard       = nullptr;
    wxPanel*                                   m_composerDivider    = nullptr;
    lixteen::wb::MacToolbarButton*             m_refBtn             = nullptr;
    lixteen::wb::MacToolbarButton*             m_clearBtn           = nullptr;
    lixteen::wb::MacToolbarButton*             m_undoBtn            = nullptr;
    wxStaticText*                              m_inputHintLabel     = nullptr;
    wxTextCtrl*                                m_input              = nullptr;
    lixteen::wb::MacToolbarButton*             m_queueAddBtn        = nullptr;
    lixteen::wb::MacToolbarButton*             m_steerNowBtn        = nullptr;
    lixteen::wb::MacToolbarButton*             m_sendStopBtn        = nullptr;
    wxStaticText*                              m_footerHint         = nullptr;
    wxPanel*                                   m_quickBarPanel      = nullptr;
    wxBoxSizer*                                m_quickBarSizer      = nullptr;
    std::vector<lixteen::wb::MacToolbarButton*> m_quickButtons;
    std::vector<lixteen::wb::MacToolbarButton*> m_buttons;
    std::vector<TranscriptEntry>               m_entries;
    std::string                                m_streamingBuffer;
    bool                                       m_darkTheme          = true;
    bool                                       m_busy               = false;
    bool                                       m_streamingAssistant = false;
    bool                                       m_inputFocused       = false;
    int                                        m_lastQuickBarWidth  = -1;
    int                                        m_lastResponsiveW    = -1;
    int                                        m_responsiveTier     = 0;
    std::shared_ptr<std::atomic<bool>>         m_aliveFlag          = std::make_shared<std::atomic<bool>>(true);
};
