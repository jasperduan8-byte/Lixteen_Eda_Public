#include "lixteen/workbench/hot_doc_cache_policy.h"

#include <algorithm>
#include <chrono>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace lixteen::workbench
{

namespace
{

constexpr std::uint64_t kMinElasticReserveBytes   = 768ULL * 1024ULL * 1024ULL;   // 768 MiB floor for <= 8 GiB hosts
constexpr std::uint64_t kFallbackSchEstimateBytes = 48ULL * 1024ULL * 1024ULL;    // 48 MiB
constexpr std::uint64_t kFallbackPcbEstimateBytes = 160ULL * 1024ULL * 1024ULL;   // 160 MiB

std::string TrimAsciiView(std::string_view aText)
{
    std::size_t first = 0;
    while (first < aText.size() && static_cast<unsigned char>(aText[first]) <= 0x20U)
    {
        ++first;
    }
    std::size_t last = aText.size();
    while (last > first && static_cast<unsigned char>(aText[last - 1]) <= 0x20U)
    {
        --last;
    }
    return std::string(aText.substr(first, last - first));
}

}  // namespace

HotDocRetentionMode ClampHotDocRetentionMode(int aRawMode) noexcept
{
    switch (aRawMode)
    {
        case 1:
            return HotDocRetentionMode::KeepAllOpen;
        case 2:
            return HotDocRetentionMode::LowMemory;
        case 0:
        default:
            return HotDocRetentionMode::ElasticByMemory;
    }
}

SystemMemorySnapshot QuerySystemPhysicalMemory() noexcept
{
    SystemMemorySnapshot snap;
#ifdef _WIN32
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (::GlobalMemoryStatusEx(&ms) != FALSE && ms.ullTotalPhys > 0)
    {
        snap.total_phys_bytes = static_cast<std::uint64_t>(ms.ullTotalPhys);
        snap.avail_phys_bytes = static_cast<std::uint64_t>(ms.ullAvailPhys);
        snap.valid            = true;
    }
#endif
    return snap;
}

int ClampHotDocFreeRamPercent(int aRawPercent) noexcept
{
    return std::clamp(aRawPercent, kMinHotDocFreeRamPercent, kMaxHotDocFreeRamPercent);
}

bool ParseHotDocFreeRamPercentText(std::string_view aRawText, int& aOutClampedPercent) noexcept
{
    // Normalize ASCII/full-width spaces, optional trailing '%'/full-width '％', and full-width digits '０'..'９'.
    std::string ascii;
    ascii.reserve(aRawText.size());
    for (std::size_t i = 0; i < aRawText.size();)
    {
        const auto b0 = static_cast<unsigned char>(aRawText[i]);
        if (b0 <= 0x20U || b0 == '%')
        {
            ++i;
            continue;
        }
        // UTF-8 U+3000 IDEOGRAPHIC SPACE: E3 80 80
        if (b0 == 0xE3U && i + 2 < aRawText.size() &&
            static_cast<unsigned char>(aRawText[i + 1]) == 0x80U &&
            static_cast<unsigned char>(aRawText[i + 2]) == 0x80U)
        {
            i += 3;
            continue;
        }
        // UTF-8 full-width '％' (EF BC 85), '＋' (EF BC 8B), '－' (EF BC 8D), '．' (EF BC 8E), '０'..'９' (EF BC 90..99)
        if (b0 == 0xEFU && i + 2 < aRawText.size() &&
            static_cast<unsigned char>(aRawText[i + 1]) == 0xBCU)
        {
            const auto b2 = static_cast<unsigned char>(aRawText[i + 2]);
            if (b2 == 0x85U)
            {
                i += 3;
                continue;
            }
            if (b2 == 0x8BU)
            {
                ascii.push_back('+');
                i += 3;
                continue;
            }
            if (b2 == 0x8DU)
            {
                ascii.push_back('-');
                i += 3;
                continue;
            }
            if (b2 == 0x8EU)
            {
                ascii.push_back('.');
                i += 3;
                continue;
            }
            if (b2 >= 0x90U && b2 <= 0x99U)
            {
                ascii.push_back(static_cast<char>('0' + (b2 - 0x90U)));
                i += 3;
                continue;
            }
        }
        ascii.push_back(static_cast<char>(b0));
        ++i;
    }

    if (ascii.empty())
    {
        return false;
    }

    std::size_t pos = 0;
    int         sign = 1;
    if (ascii[pos] == '+' || ascii[pos] == '-')
    {
        if (ascii[pos] == '-')
        {
            sign = -1;
        }
        ++pos;
    }
    if (pos >= ascii.size() || ascii[pos] < '0' || ascii[pos] > '9')
    {
        return false;
    }

    long long intPart = 0;
    while (pos < ascii.size() && ascii[pos] >= '0' && ascii[pos] <= '9')
    {
        intPart = std::min<long long>(10000LL, intPart * 10LL + (ascii[pos] - '0'));
        ++pos;
    }

    int roundUp = 0;
    if (pos < ascii.size() && ascii[pos] == '.')
    {
        ++pos;
        if (pos < ascii.size() && ascii[pos] >= '0' && ascii[pos] <= '9')
        {
            if (ascii[pos] >= '5')
            {
                roundUp = 1;
            }
            while (pos < ascii.size() && ascii[pos] >= '0' && ascii[pos] <= '9')
            {
                ++pos;
            }
        }
    }

    if (pos != ascii.size())
    {
        return false;
    }

    const long long signedVal = static_cast<long long>(sign) * (intPart + roundUp);
    aOutClampedPercent        = ClampHotDocFreeRamPercent(static_cast<int>(signedVal));
    return true;
}

std::uint64_t ComputeElasticFreeReserveBytes(std::uint64_t aTotalPhysBytes,
                                             int           aMinFreeRamPercent) noexcept
{
    const auto          pct = static_cast<std::uint64_t>(ClampHotDocFreeRamPercent(aMinFreeRamPercent));
    const std::uint64_t pctBytes =
        (aTotalPhysBytes / 100ULL) * pct + ((aTotalPhysBytes % 100ULL) * pct) / 100ULL;
    return std::max(kMinElasticReserveBytes, pctBytes);
}

std::vector<std::string> ComputeHotDocEvictionPlan(
    HotDocRetentionMode                     aMode,
    const SystemMemorySnapshot&             aMemory,
    const std::vector<CachedHotDocSummary>& aEntries,
    int                                     aMinFreeRamPercent)
{
    std::vector<const CachedHotDocSummary*> candidates;
    candidates.reserve(aEntries.size());
    for (const CachedHotDocSummary& entry : aEntries)
    {
        if (!entry.is_active_project && !entry.cache_key.empty())
        {
            candidates.push_back(&entry);
        }
    }

    if (candidates.empty())
    {
        return {};
    }

    // Prefer evicting clean unmodified documents before modified (staged) ones,
    // and oldest last_access_seq first within each group.
    std::sort(candidates.begin(), candidates.end(),
              [](const CachedHotDocSummary* aLhs, const CachedHotDocSummary* aRhs) {
                  if (aLhs->is_modified != aRhs->is_modified)
                  {
                      return !aLhs->is_modified && aRhs->is_modified;
                  }
                  if (aLhs->last_access_seq != aRhs->last_access_seq)
                  {
                      return aLhs->last_access_seq < aRhs->last_access_seq;
                  }
                  return aLhs->cache_key < aRhs->cache_key;
              });

    std::vector<std::string> plan;
    if (aMode == HotDocRetentionMode::LowMemory)
    {
        plan.reserve(candidates.size());
        for (const CachedHotDocSummary* cand : candidates)
        {
            plan.push_back(cand->cache_key);
        }
        return plan;
    }

    if (!aMemory.valid || aMemory.total_phys_bytes == 0)
    {
        return {};
    }

    const std::uint64_t targetAvailBytes =
        (aMode == HotDocRetentionMode::KeepAllOpen)
            ? kEmergencyOomFloorBytes
            : ComputeElasticFreeReserveBytes(aMemory.total_phys_bytes, aMinFreeRamPercent);

    if (aMemory.avail_phys_bytes >= targetAvailBytes)
    {
        return {};
    }

    std::uint64_t simulatedAvail = aMemory.avail_phys_bytes;
    for (const CachedHotDocSummary* cand : candidates)
    {
        if (simulatedAvail >= targetAvailBytes)
        {
            break;
        }
        plan.push_back(cand->cache_key);
        const std::uint64_t fallbackEst =
            cand->is_pcb ? kFallbackPcbEstimateBytes : kFallbackSchEstimateBytes;
        const std::uint64_t reclaimEst = std::max<std::uint64_t>(cand->estimated_bytes, fallbackEst);
        if (UINT64_MAX - simulatedAvail < reclaimEst)
        {
            simulatedAvail = UINT64_MAX;
        }
        else
        {
            simulatedAvail += reclaimEst;
        }
    }

    return plan;
}

HotDocFileStamp CaptureHotDocFileStamp(const std::filesystem::path& aPath) noexcept
{
    HotDocFileStamp stamp;
    stamp.path = aPath;
    if (aPath.empty())
    {
        return stamp;
    }

    std::error_code ec;
    const auto status = std::filesystem::status(aPath, ec);
    if (ec || !std::filesystem::is_regular_file(status))
    {
        stamp.exists = false;
        return stamp;
    }

    const std::uintmax_t sz = std::filesystem::file_size(aPath, ec);
    if (ec)
    {
        stamp.exists = false;
        return stamp;
    }

    const auto ftime = std::filesystem::last_write_time(aPath, ec);
    if (ec)
    {
        stamp.exists = false;
        return stamp;
    }

    stamp.exists      = true;
    stamp.size_bytes  = static_cast<std::uint64_t>(sz);
    stamp.mtime_ticks = static_cast<std::int64_t>(ftime.time_since_epoch().count());
    return stamp;
}

bool AreHotDocFileStampsFresh(const std::vector<HotDocFileStamp>& aCapturedStamps) noexcept
{
    if (aCapturedStamps.empty())
    {
        return false;
    }

    for (const HotDocFileStamp& oldStamp : aCapturedStamps)
    {
        const HotDocFileStamp curStamp = CaptureHotDocFileStamp(oldStamp.path);
        if (curStamp.exists != oldStamp.exists)
        {
            return false;
        }
        if (oldStamp.exists &&
            (curStamp.size_bytes != oldStamp.size_bytes ||
             curStamp.mtime_ticks != oldStamp.mtime_ticks))
        {
            return false;
        }
    }
    return true;
}

std::string FormatBottomLoadStatusText(BottomLoadPhase  aPhase,
                                       std::string_view aDocDisplayName,
                                       std::string_view aDetail)
{
    std::string doc = TrimAsciiView(aDocDisplayName);
    if (doc.empty())
    {
        doc = "图纸";
    }
    const std::string detail = TrimAsciiView(aDetail);

    switch (aPhase)
    {
        case BottomLoadPhase::Loading:
            if (!detail.empty())
            {
                return "正在加载 " + doc + " · " + detail;
            }
            return "正在加载 " + doc + "…";
        case BottomLoadPhase::Ready:
            return doc + " 已打开";
        case BottomLoadPhase::Failed:
            if (!detail.empty())
            {
                return doc + " 加载失败 · " + detail;
            }
            return doc + " 加载未完成";
        case BottomLoadPhase::Idle:
        default:
            return {};
    }
}

}  // namespace lixteen::workbench
