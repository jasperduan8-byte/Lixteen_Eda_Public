#include <lixteen_snap_runtime.h>

#include <atomic>
#include <mutex>

namespace
{

std::mutex& SnapConfigMutex()
{
    static std::mutex s_mtx;
    return s_mtx;
}

lixteen::contracts::SnapConfigState& SnapConfigStorage()
{
    static lixteen::contracts::SnapConfigState s_cfg = lixteen::contracts::MakeDefaultSnapConfig();
    return s_cfg;
}

std::atomic<std::uint64_t>& SnapConfigVersionCounter()
{
    static std::atomic<std::uint64_t> s_ver{ 1 };
    return s_ver;
}

}  // namespace


lixteen::contracts::SnapConfigState LixteenGetSnapConfig()
{
    std::lock_guard<std::mutex> lock( SnapConfigMutex() );
    return SnapConfigStorage();
}


void LixteenSetSnapConfig( const lixteen::contracts::SnapConfigState& aConfig )
{
    lixteen::contracts::SnapConfigState clean = aConfig;
    lixteen::contracts::SanitizeSnapConfig( clean );

    {
        std::lock_guard<std::mutex> lock( SnapConfigMutex() );
        SnapConfigStorage() = clean;
    }

    SnapConfigVersionCounter().fetch_add( 1, std::memory_order_release );
}


bool LixteenToggleSnapMasterEnabled()
{
    bool nextState = true;
    {
        std::lock_guard<std::mutex> lock( SnapConfigMutex() );
        SnapConfigStorage().master_enabled = !SnapConfigStorage().master_enabled;
        nextState = SnapConfigStorage().master_enabled;
    }

    SnapConfigVersionCounter().fetch_add( 1, std::memory_order_release );
    return nextState;
}


std::uint64_t LixteenGetSnapConfigVersion()
{
    return SnapConfigVersionCounter().load( std::memory_order_acquire );
}
