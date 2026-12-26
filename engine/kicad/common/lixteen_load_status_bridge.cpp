#include <lixteen_load_status_bridge.h>

#include <wx/app.h>
#include <wx/thread.h>
#include <wx/utils.h>
#include <wx/window.h>

#ifdef __WXMSW__
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>
#include <mutex>

namespace
{

std::mutex                                                 g_loadStatusMutex;
std::function<void( const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& )> g_loadStatusSink;
LIXTEEN_BOTTOM_LOAD_SNAPSHOT                               g_latestLoadSnapshot;
std::uint64_t                                              g_loadStatusSeq = 0;

struct NestedReporterFrame
{
    wxString docName;
    bool     canAbort = false;
};

thread_local std::vector<NestedReporterFrame> tl_reporterStack;

void DispatchLoadSnapshot( LIXTEEN_BOTTOM_LOAD_SNAPSHOT aSnap )
{
    std::function<void( const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& )> sinkCopy;
    {
        std::lock_guard<std::mutex> lk( g_loadStatusMutex );
        aSnap.seq            = ++g_loadStatusSeq;
        g_latestLoadSnapshot = aSnap;
        sinkCopy             = g_loadStatusSink;
    }

    if( sinkCopy && wxThread::IsMain() )
    {
        sinkCopy( aSnap );
    }
}

#ifdef __WXMSW__
bool IsEscapeCurrentlyDown()
{
    return ( ::GetAsyncKeyState( VK_ESCAPE ) & 0x8000 ) != 0;
}

bool IsCurrentProcessForeground()
{
    HWND fg = ::GetForegroundWindow();
    if( !fg )
        return false;

    DWORD fgPid = 0;
    ::GetWindowThreadProcessId( fg, &fgPid );
    return fgPid == ::GetCurrentProcessId();
}
#else
bool IsEscapeCurrentlyDown()
{
    return wxThread::IsMain() && wxGetKeyState( WXK_ESCAPE );
}

bool IsCurrentProcessForeground()
{
    return wxTheApp && wxTheApp->IsActive();
}
#endif

}  // namespace

void LixteenRegisterBottomLoadStatusSink(
        std::function<void( const LIXTEEN_BOTTOM_LOAD_SNAPSHOT& )> aSink )
{
    std::lock_guard<std::mutex> lk( g_loadStatusMutex );
    g_loadStatusSink = std::move( aSink );
    if( !g_loadStatusSink )
    {
        g_latestLoadSnapshot = LIXTEEN_BOTTOM_LOAD_SNAPSHOT{};
    }
}

bool LixteenHasBottomLoadStatusSink()
{
    std::lock_guard<std::mutex> lk( g_loadStatusMutex );
    return static_cast<bool>( g_loadStatusSink );
}

LIXTEEN_BOTTOM_LOAD_SNAPSHOT LixteenGetBottomLoadStatusSnapshot()
{
    std::lock_guard<std::mutex> lk( g_loadStatusMutex );
    return g_latestLoadSnapshot;
}

void LixteenPublishBottomLoadStatus( LIXTEEN_BOTTOM_LOAD_PHASE aPhase,
                                     const wxString&           aDocName,
                                     const wxString&           aDetail,
                                     double                    aProgress,
                                     bool                      aCanAbort )
{
    LIXTEEN_BOTTOM_LOAD_SNAPSHOT snap;
    snap.phase       = aPhase;
    snap.docName     = aDocName;
    snap.detail      = aDetail;
    snap.progress    = aProgress;
    snap.spinnerStep = 0;
    snap.canAbort    = aCanAbort;
    DispatchLoadSnapshot( std::move( snap ) );
}

void LixteenClearBottomLoadStatus()
{
    LIXTEEN_BOTTOM_LOAD_SNAPSHOT snap;
    snap.phase = LIXTEEN_BOTTOM_LOAD_PHASE::Idle;
    DispatchLoadSnapshot( std::move( snap ) );
}

LIXTEEN_BOTTOM_PROGRESS_REPORTER::LIXTEEN_BOTTOM_PROGRESS_REPORTER(
        wxWindow*       aParent,
        const wxString& aDocName,
        int             aNumPhases,
        bool            aCanAbort,
        bool            aShowReadyOnSuccess ) :
        PROGRESS_REPORTER_BASE( aNumPhases ),
        m_parent( aParent ),
        m_docName( aDocName ),
        m_canAbort( aCanAbort ),
        m_showReadyOnSuccess( aShowReadyOnSuccess ),
        m_escReleasedSeen( !IsEscapeCurrentlyDown() ),
        m_startTime( std::chrono::steady_clock::now() ),
        m_lastUiTime{}
{
    if( wxThread::IsMain() )
    {
        tl_reporterStack.push_back( { m_docName, m_canAbort } );
        m_nestingDepth = static_cast<int>( tl_reporterStack.size() );
    }
    publishNow( LIXTEEN_BOTTOM_LOAD_PHASE::Loading, 0.0 );
}

LIXTEEN_BOTTOM_PROGRESS_REPORTER::~LIXTEEN_BOTTOM_PROGRESS_REPORTER()
{
    if( wxThread::IsMain() && !tl_reporterStack.empty() )
    {
        tl_reporterStack.pop_back();
    }

    if( wxThread::IsMain() && !tl_reporterStack.empty() )
    {
        // Restore outer loading indicator cleanly when a nested reporter finishes.
        const NestedReporterFrame& outer = tl_reporterStack.back();
        LIXTEEN_BOTTOM_LOAD_SNAPSHOT snap;
        snap.phase       = LIXTEEN_BOTTOM_LOAD_PHASE::Loading;
        snap.docName     = outer.docName;
        snap.progress    = -1.0;
        snap.spinnerStep = ( m_spinnerStep + 1 ) % 12;
        snap.canAbort    = outer.canAbort;
        DispatchLoadSnapshot( std::move( snap ) );
        return;
    }

    if( !m_cancelled && !m_hiddenOrFailed && m_showReadyOnSuccess && !m_docName.IsEmpty() )
    {
        publishNow( LIXTEEN_BOTTOM_LOAD_PHASE::Ready, 1.0 );
    }
    else if( !m_hiddenOrFailed )
    {
        LixteenClearBottomLoadStatus();
    }
}

void LIXTEEN_BOTTOM_PROGRESS_REPORTER::Hide()
{
    m_hiddenOrFailed = true;
    if( !wxThread::IsMain() || tl_reporterStack.size() <= 1 )
    {
        LixteenClearBottomLoadStatus();
    }
}

void LIXTEEN_BOTTOM_PROGRESS_REPORTER::MarkFailed()
{
    Hide();
}

void LIXTEEN_BOTTOM_PROGRESS_REPORTER::SetDocName( const wxString& aDocName )
{
    m_docName = aDocName;
    if( wxThread::IsMain() && !tl_reporterStack.empty() )
    {
        tl_reporterStack.back().docName = aDocName;
    }
}

void LIXTEEN_BOTTOM_PROGRESS_REPORTER::SetTitle( const wxString& aTitle )
{
    if( m_docName.IsEmpty() && !aTitle.IsEmpty() )
    {
        SetDocName( aTitle );
    }
}

bool LIXTEEN_BOTTOM_PROGRESS_REPORTER::checkForegroundEscapeAbort() const
{
    if( !m_canAbort || !wxThread::IsMain() )
        return false;

    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - m_startTime )
                                   .count();
    if( elapsedMs < 180 )
        return false;

    if( !IsCurrentProcessForeground() )
        return false;

    return IsEscapeCurrentlyDown();
}

void LIXTEEN_BOTTOM_PROGRESS_REPORTER::publishNow( LIXTEEN_BOTTOM_LOAD_PHASE aPhase, double aProgress )
{
    wxString detailCopy;
    {
        std::lock_guard<std::mutex> lk( m_mutex );
        detailCopy = m_rptMessage;
    }

    LIXTEEN_BOTTOM_LOAD_SNAPSHOT snap;
    snap.phase       = aPhase;
    snap.docName     = m_docName;
    snap.detail      = detailCopy;
    snap.progress    = aProgress;
    snap.spinnerStep = m_spinnerStep % 12;
    snap.canAbort    = m_canAbort;
    m_lastUiTime     = std::chrono::steady_clock::now();
    DispatchLoadSnapshot( std::move( snap ) );
}

bool LIXTEEN_BOTTOM_PROGRESS_REPORTER::updateUI()
{
    if( m_hiddenOrFailed )
        return !m_cancelled;

    if( !m_escReleasedSeen && !IsEscapeCurrentlyDown() )
        m_escReleasedSeen = true;

    if( m_escReleasedSeen && checkForegroundEscapeAbort() )
    {
        m_cancelled      = true;
        m_hiddenOrFailed = true;
        LixteenClearBottomLoadStatus();
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    const auto dtMs =
            std::chrono::duration_cast<std::chrono::milliseconds>( now - m_lastUiTime ).count();
    const bool msgDirty = m_messageChanged.exchange( false );
    if( m_lastUiTime.time_since_epoch().count() != 0 && dtMs < 33 && !msgDirty )
    {
        return !m_cancelled;
    }

    m_spinnerStep    = ( m_spinnerStep + 1 ) % 12;
    const int permil = std::clamp( CurrentProgress(), 0, 1000 );
    publishNow( LIXTEEN_BOTTOM_LOAD_PHASE::Loading, static_cast<double>( permil ) / 1000.0 );
    return !m_cancelled;
}
