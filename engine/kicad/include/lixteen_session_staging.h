#pragma once

#include <kicommon.h>

#include <wx/string.h>

// Session-scoped multi-project draft staging redirect registry.
// Allows seamless project switching without popping save dialogs or overwriting
// real on-disk project files until the user explicitly confirms on app exit.
KICOMMON_API void     LixteenSetSessionStageRedirect( const wxString& aRealPath,
                                                      const wxString& aStagedPath );
KICOMMON_API wxString LixteenResolveSessionStageReadPath( const wxString& aRealPath );
KICOMMON_API bool     LixteenHasSessionStageRedirect( const wxString& aRealPath );
KICOMMON_API void     LixteenClearSessionStageRedirect( const wxString& aRealPath,
                                                        bool            aDeleteStagedFile = false );
KICOMMON_API void     LixteenClearAllSessionStageRedirects( bool aDeleteStagedFiles = false );
