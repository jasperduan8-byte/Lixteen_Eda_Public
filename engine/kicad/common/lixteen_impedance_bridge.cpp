#include <lixteen_impedance_bridge.h>

#include <mutex>
#include <lixteen/pcb/drc_draft_files.h>
#include <optional>

namespace
{
std::mutex                                  g_liveStackupMu;
std::optional<lixteen::pcb::StackupSnapshot> g_liveStackup;
} // namespace

void LixteenSetLiveDialogStackup( const lixteen::pcb::StackupSnapshot* aSnapshot )
{
    std::lock_guard<std::mutex> lk( g_liveStackupMu );
    if( aSnapshot )
        g_liveStackup = *aSnapshot;
    else
        g_liveStackup.reset();
}

bool LixteenGetLiveDialogStackup( lixteen::pcb::StackupSnapshot& aOutSnapshot )
{
    std::lock_guard<std::mutex> lk( g_liveStackupMu );
    if( !g_liveStackup.has_value() )
        return false;
    aOutSnapshot = *g_liveStackup;
    return true;
}

std::filesystem::path LixteenResolveProjectImpedanceJsonPath( const wxString& aProjectFullPath )
{
    if( aProjectFullPath.IsEmpty() )
        return {};
    std::filesystem::path p( aProjectFullPath.wc_str() );
    return lixteen::pcb::DrcDraftPath( lixteen::pcb::ProjectImpedanceConfigPath( p ) );
}
