#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::workbench
{

/**
 * Multi-project in-memory document retention strategy.
 *
 * - ElasticByMemory (default): Zero hardcoded document count cap; retains all opened projects'
 *   BOARD / SCHEMATIC models in memory while available physical RAM stays above the user-configured
 *   dynamic safety reserve max(768 MiB, N% of total RAM) (default N = 8%), and evicts oldest
 *   non-active LRU documents only when available RAM drops below that watermark.
 * - KeepAllOpen: Retains all opened non-active documents without routine eviction, except an
 *   emergency < 512 MiB OOM safety guard that prevents std::bad_alloc process crashes.
 * - LowMemory: Releases non-active cached documents immediately on project switch.
 */
enum class HotDocRetentionMode : int
{
    ElasticByMemory = 0,
    KeepAllOpen     = 1,
    LowMemory       = 2
};

HotDocRetentionMode ClampHotDocRetentionMode(int aRawMode) noexcept;

struct SystemMemorySnapshot
{
    std::uint64_t total_phys_bytes = 0;
    std::uint64_t avail_phys_bytes = 0;
    bool          valid            = false;
};

SystemMemorySnapshot QuerySystemPhysicalMemory() noexcept;

constexpr int kDefaultHotDocFreeRamPercent = 8;
constexpr int kMinHotDocFreeRamPercent     = 2;
constexpr int kMaxHotDocFreeRamPercent     = 50;

int  ClampHotDocFreeRamPercent(int aRawPercent) noexcept;
bool ParseHotDocFreeRamPercentText(std::string_view aRawText, int& aOutClampedPercent) noexcept;

/**
 * Dynamic free physical-memory safety reserve:
 *   max(768 MiB, N% of total_phys_bytes)  (default N = 8%, clamped to [2%..50%])
 * With an emergency hard floor of 512 MiB used even in KeepAllOpen mode to prevent OOM crashes.
 */
std::uint64_t ComputeElasticFreeReserveBytes(
    std::uint64_t aTotalPhysBytes,
    int           aMinFreeRamPercent = kDefaultHotDocFreeRamPercent) noexcept;
constexpr std::uint64_t kEmergencyOomFloorBytes = 512ULL * 1024ULL * 1024ULL;

struct CachedHotDocSummary
{
    std::string   cache_key;
    std::string   project_key;
    bool          is_pcb            = false;
    bool          is_active_project = false;
    bool          is_modified       = false;
    std::uint64_t last_access_seq   = 0;
    std::uint64_t estimated_bytes   = 0;
};

/**
 * Computes the ordered list of cache_keys to evict right now.
 * Active-project entries (is_active_project == true) are NEVER evicted.
 */
std::vector<std::string> ComputeHotDocEvictionPlan(
    HotDocRetentionMode                     aMode,
    const SystemMemorySnapshot&             aMemory,
    const std::vector<CachedHotDocSummary>& aEntries,
    int                                     aMinFreeRamPercent = kDefaultHotDocFreeRamPercent);

struct HotDocFileStamp
{
    std::filesystem::path path;
    bool                  exists         = false;
    std::uint64_t         size_bytes     = 0;
    std::int64_t          mtime_ticks    = 0;
    std::uint64_t         content_hash64 = 0;
};

std::uint64_t   ComputeHotDocFileHash64(const std::filesystem::path& aPath,
                                        bool*                        aOutOk = nullptr) noexcept;
HotDocFileStamp CaptureHotDocFileStamp(const std::filesystem::path& aPath) noexcept;
bool            AreHotDocFileStampsFresh(const std::vector<HotDocFileStamp>& aCapturedStamps) noexcept;

/**
 * Checks whether a foreign/external `.lck` lock file conflicts with `aDocPath`
 * (checking KiCad `~<filename>.lck`, `<filename>.lck`, and `aDocPath` itself if `.lck`).
 * If a lock file carries an explicit `"pid"` integer matching `aSelfPid` (or current process ID
 * when `aSelfPid == 0`), it is NOT treated as a foreign lock conflict.
 */
bool HasForeignLockFile(const std::filesystem::path& aDocPath,
                        std::uint32_t                aSelfPid = 0) noexcept;

/**
 * Canonical normalized comparison key for target root `.kicad_sch` / `.kicad_pcb` path checks.
 */
std::string NormalizeCanonicalHotDocPathKey(const std::filesystem::path& aPath) noexcept;

/**
 * Verifies that a parked document bundle (`aParkedPrimaryPath` + `aParkedTrackedPaths`)
 * matches `aExpectedRootPath` (when non-empty) and `aRequestedViewPath` (when non-empty).
 * Prevents multi-top-sheet projects from restoring Sheet A when asked to open standalone Sheet B.
 */
bool DoesHotDocBundleMatchTargetPath(
    const std::filesystem::path&              aParkedPrimaryPath,
    const std::vector<std::filesystem::path>& aParkedTrackedPaths,
    const std::filesystem::path&              aExpectedRootPath,
    const std::filesystem::path&              aRequestedViewPath = {}) noexcept;

/**
 * Atomically replaces `aTargetPath` with the contents of `aSourcePath` using a flushed sibling
 * temp file + Win32 `ReplaceFileW` / `MoveFileExW(MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`.
 */
bool AtomicReplaceFileFromSource(const std::filesystem::path& aSourcePath,
                                 const std::filesystem::path& aTargetPath,
                                 std::string*                 aOutError = nullptr) noexcept;

enum class BottomLoadPhase : int
{
    Idle    = 0,
    Loading = 1,
    Ready   = 2,
    Failed  = 3
};

std::string FormatBottomLoadStatusText(BottomLoadPhase  aPhase,
                                       std::string_view aDocDisplayName,
                                       std::string_view aDetail = {});

}  // namespace lixteen::workbench
