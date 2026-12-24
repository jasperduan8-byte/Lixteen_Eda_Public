#pragma once

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

// Optional local timing only. Keep project names and document contents out of
// the trace. Nested scopes use one monotonic clock across the manager and KIFACEs.
// Configure the destination before launch. Ordinary launches do no file I/O.
class LIXTEEN_PERF_SCOPE
{
    using Clock = std::chrono::steady_clock;

public:
    explicit LIXTEEN_PERF_SCOPE( const char* aStage ) noexcept :
            m_stage( aStage ), m_start( Enabled() ? Clock::now() : Clock::time_point{} ),
            m_previous( m_start )
    {}

    ~LIXTEEN_PERF_SCOPE() { Mark( "end" ); }

    void Mark( const char* aPhase ) noexcept
    {
        if( !Enabled() )
            return;
        const auto now = Clock::now();
        using Us = std::chrono::microseconds;
        try
        {
            std::ofstream log( Path(), std::ios::app );
            log << std::chrono::duration_cast<Us>( now.time_since_epoch() ).count() << ','
                << m_stage << ',' << aPhase << ','
                << std::chrono::duration_cast<Us>( now - m_previous ).count() << ','
                << std::chrono::duration_cast<Us>( now - m_start ).count() << '\n';
        }
        catch( ... )
        {
            // A diagnostic destination must never prevent editing or saving.
        }
        m_previous = Clock::now();
    }

    static bool Enabled() noexcept { return !Path().empty(); }

private:
    static const std::filesystem::path& Path() noexcept
    {
        static const std::filesystem::path path = []() -> std::filesystem::path {
            try
            {
#ifdef _WIN32
                const auto* dir = _wgetenv( L"LIXTEEN_PERF_DIR" );
#else
                const auto* dir = std::getenv( "LIXTEEN_PERF_DIR" );
#endif
                if( dir && *dir && std::filesystem::is_regular_file(
                        std::filesystem::path( dir ) / "fixture.marker" ) )
                    return std::filesystem::path( dir ) / "stages.csv";
            }
            catch( ... ) {}
            return {};
        }();
        return path;
    }

    const char* m_stage;
    Clock::time_point m_start;
    Clock::time_point m_previous;
};
