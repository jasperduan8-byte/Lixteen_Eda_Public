#pragma once

#include <kicommon.h>
#include <widgets/progress_reporter_base.h>

#include <wx/string.h>

#include <chrono>
#include <cstdint>
#include <functional>

class wxWindow;

enum class LIXTEEN_BOTTOM_LOAD_PHASE : int
{
    Idle    = 0,
    Loading = 1,
    Ready   = 2,
    Failed  = 3
};

struct KICOMMON_API LIXTEEN_BOTTOM_LOAD_SNAPSHOT
{
    LIXTEEN_BOTTOM_LOAD_PHASE phase       = LIXTEEN_BOTTOM_LOAD_PHASE::Idle;
    wxString                  docName;
    wxString                  detail;
    double                    progress    = -1.0;  ///< [0.0, 1.0] when known, < 0 when indeterminate
    int                       spinnerStep = 0;     ///< [0..11] 12-petal Sequoia flower angle step
    bool                      canAbort    = false;
    std::uint64_t             seq         = 0;
};

/// Registers (or clears when empty) the workbench bottom-left status bar sink.
KICOMMON_API void LixteenRegisterBottomLoadStatusSink(
        std::function<void( const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& )> aSink );

/// Returns true when the single-window workbench bottom-left load status sink is active.
KICOMMON_API bool LixteenHasBottomLoadStatusSink();

/// Returns a thread-safe copy of the latest bottom-left load status snapshot.
KICOMMON_API LIXTEEN_BOTTOM_LOAD_SNAPSHOT LixteenGetBottomLoadStatusSnapshot();

/// Publishes an explicit load/ready/idle status update (e.g. instant hot-cache restore toast).
KICOMMON_API void LixteenPublishBottomLoadStatus( LIXTEEN_BOTTOM_LOAD_PHASE aPhase,
                                                  const wxString&           aDocName,
                                                  const wxString&           aDetail   = wxEmptyString,
                                                  double                    aProgress = -1.0,
                                                  bool                      aCanAbort = false );

/// Resets the bottom-left load status back to Idle immediately.
KICOMMON_API void LixteenClearBottomLoadStatus();

/**
 * Non-modal, zero-wxYield, reentrancy-safe progress reporter that drives the bottom-left
 * 12-petal Sequoia rotating flower spinner ("xxx 加载中…" -> "✓ xxx 已打开") without popping
 * up a blocking wxProgressDialog or pumping nested UI input events during file parsing.
 */
class KICOMMON_API LIXTEEN_BOTTOM_PROGRESS_REPORTER : public PROGRESS_REPORTER_BASE
{
public:
    LIXTEEN_BOTTOM_PROGRESS_REPORTER( wxWindow*       aParent,
                                      const wxString& aDocName,
                                      int             aNumPhases,
                                      bool            aCanAbort           = true,
                                      bool            aShowReadyOnSuccess = true );

    ~LIXTEEN_BOTTOM_PROGRESS_REPORTER() override;

    void Hide();
    void MarkFailed();
    void SetDocName( const wxString& aDocName );
    void SetTitle( const wxString& aTitle ) override;

protected:
    bool updateUI() override;

private:
    bool checkForegroundEscapeAbort() const;
    void publishNow( LIXTEEN_BOTTOM_LOAD_PHASE aPhase, double aProgress );

    wxWindow*                             m_parent             = nullptr;
    wxString                              m_docName;
    bool                                  m_canAbort           = false;
    bool                                  m_showReadyOnSuccess = true;
    bool                                  m_hiddenOrFailed     = false;
    bool                                  m_escReleasedSeen    = false;
    int                                   m_spinnerStep        = 0;
    int                                   m_nestingDepth       = 0;
    std::chrono::steady_clock::time_point m_startTime;
    std::chrono::steady_clock::time_point m_lastUiTime;
};
