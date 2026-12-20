#include <lixteen_session_staging.h>

#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/log.h>

#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
std::mutex& LixteenStageRegistryMutex()
{
    static std::mutex s_mtx;
    return s_mtx;
}

std::unordered_map<std::wstring, wxString>& LixteenStageRegistryMap()
{
    static std::unordered_map<std::wstring, wxString> s_map;
    return s_map;
}

std::wstring NormalizeStagePathKey( const wxString& aPath )
{
    if( aPath.IsEmpty() )
        return {};

    wxFileName fn( aPath );
    fn.Normalize( wxPATH_NORM_DOTS | wxPATH_NORM_ABSOLUTE );
    wxString norm = fn.GetFullPath();
    if( norm.IsEmpty() )
        norm = aPath;

#ifdef _WIN32
    norm.Replace( wxS( "/" ), wxS( "\\" ) );
    norm.MakeLower();
#endif
    return std::wstring( norm.wc_str() );
}
} // namespace


void LixteenSetSessionStageRedirect( const wxString& aRealPath, const wxString& aStagedPath )
{
    const std::wstring key = NormalizeStagePathKey( aRealPath );
    if( key.empty() )
        return;

    std::lock_guard<std::mutex> lock( LixteenStageRegistryMutex() );
    if( aStagedPath.IsEmpty() )
    {
        LixteenStageRegistryMap().erase( key );
    }
    else
    {
        LixteenStageRegistryMap()[key] = aStagedPath;
    }
}


wxString LixteenResolveSessionStageReadPath( const wxString& aRealPath )
{
    const std::wstring key = NormalizeStagePathKey( aRealPath );
    if( key.empty() )
        return wxEmptyString;

    wxString staged;
    {
        std::lock_guard<std::mutex> lock( LixteenStageRegistryMutex() );
        auto&                       reg = LixteenStageRegistryMap();
        auto                        it  = reg.find( key );
        if( it == reg.end() )
            return wxEmptyString;
        staged = it->second;
    }

    if( !staged.IsEmpty() && wxFileExists( staged ) )
        return staged;

    return wxEmptyString;
}


bool LixteenHasSessionStageRedirect( const wxString& aRealPath )
{
    return !LixteenResolveSessionStageReadPath( aRealPath ).IsEmpty();
}


void LixteenClearSessionStageRedirect( const wxString& aRealPath, bool aDeleteStagedFile )
{
    const std::wstring key = NormalizeStagePathKey( aRealPath );
    if( key.empty() )
        return;

    wxString oldStaged;
    {
        std::lock_guard<std::mutex> lock( LixteenStageRegistryMutex() );
        auto&                       reg = LixteenStageRegistryMap();
        auto                        it  = reg.find( key );
        if( it != reg.end() )
        {
            oldStaged = it->second;
            reg.erase( it );
        }
    }

    if( aDeleteStagedFile && !oldStaged.IsEmpty() && wxFileExists( oldStaged ) )
    {
        wxLogNull suppress;
        wxRemoveFile( oldStaged );
    }
}


void LixteenClearAllSessionStageRedirects( bool aDeleteStagedFiles )
{
    std::vector<wxString> toDelete;
    {
        std::lock_guard<std::mutex> lock( LixteenStageRegistryMutex() );
        auto&                       reg = LixteenStageRegistryMap();
        if( aDeleteStagedFiles )
        {
            toDelete.reserve( reg.size() );
            for( const auto& kv : reg )
            {
                if( !kv.second.IsEmpty() )
                    toDelete.push_back( kv.second );
            }
        }
        reg.clear();
    }

    if( aDeleteStagedFiles )
    {
        wxLogNull suppress;
        for( const wxString& p : toDelete )
        {
            if( wxFileExists( p ) )
                wxRemoveFile( p );
        }
    }
}
