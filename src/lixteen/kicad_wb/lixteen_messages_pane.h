#pragma once

#include "lixteen/workbench/messages_model.h"

#include <lixteen_theme_bridge.h>

#include <wx/panel.h>

#include <vector>

class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{
class MacToolbarButton;
}  // namespace lixteen::wb

/**
 * Slim macOS-styled System Console dock ("系统消息 (Messages)") dedicated
 * to chronological operational events (project lifecycle, import summaries,
 * ECO sync, manufacturing exports, and 1-line check summaries), plus a
 * high-salience clickable diagnostic summary button linking directly to the
 * sidebar Check Inspector.
 */
class LIXTEEN_MESSAGES_PANE : public wxPanel
{
public:
    LIXTEEN_MESSAGES_PANE(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost);

    void RefreshFromBoard();
    void ApplyTheme(bool aDark);
    int  DisplayedRowCount() const;
    void SetAiReviewRunning(bool aRunning);
    void SetSourceFilterSelection(int aSelection);

private:
    class SystemConsoleListBox;

    void updateDiagnosticBannerButton(const lixteen::workbench::DiagnosticCounts& aCounts);

    LIXTEEN_WORKBENCH_HOST*                          m_host      = nullptr;
    LIXTEEN_THEME_MODE                               m_themeMode = LIXTEEN_THEME_MODE::DARK;
    bool                                             m_darkTheme = true;
    bool                                             m_aiRunning = false;
    wxPanel*                                         m_barPanel  = nullptr;
    wxPanel*                                         m_barDivider = nullptr;
    lixteen::wb::MacToolbarButton*                   m_diagAlertBtn = nullptr;
    lixteen::wb::MacToolbarButton*                   m_inspectorBtn = nullptr;
    lixteen::wb::MacToolbarButton*                   m_posBtn       = nullptr;
    lixteen::wb::MacToolbarButton*                   m_clearBtn     = nullptr;
    SystemConsoleListBox*                            m_consoleList  = nullptr;
    std::vector<lixteen::wb::MacToolbarButton*>      m_buttons;
    std::vector<lixteen::workbench::DiagnosticEntry> m_consoleEntries;
};
