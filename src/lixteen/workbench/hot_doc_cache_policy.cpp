#include "lixteen/workbench/hot_doc_cache_policy.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <fstream>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#endif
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
#elif defined(__APPLE__)
    std::uint64_t totalMem = 0;
    std::size_t   memSz    = sizeof(totalMem);
    int           mib[2]   = {CTL_HW, HW_MEMSIZE};
    if (::sysctl(mib, 2, &totalMem, &memSz, nullptr, 0) == 0 && totalMem > 0)
    {
        snap.total_phys_bytes = totalMem;
        vm_size_t pageSize    = 0;
        const mach_port_t hostPort = mach_host_self();
        vm_statistics64_data_t vmStat{};
        mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
        if (host_page_size(hostPort, &pageSize) == KERN_SUCCESS && pageSize > 0 &&
            host_statistics64(hostPort, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vmStat), &count) == KERN_SUCCESS)
        {
            const std::uint64_t availPages =
                static_cast<std::uint64_t>(vmStat.free_count) +
                static_cast<std::uint64_t>(vmStat.inactive_count) +
                static_cast<std::uint64_t>(vmStat.speculative_count) +
                static_cast<std::uint64_t>(vmStat.purgeable_count);
            const std::uint64_t availBytes = availPages * static_cast<std::uint64_t>(pageSize);
            snap.avail_phys_bytes = (std::min<std::uint64_t>)(availBytes, totalMem);
            snap.valid            = true;
        }
    }
#elif defined(__linux__)
    try
    {
        std::ifstream ifs("/proc/meminfo");
        if (ifs.is_open())
        {
            std::uint64_t memTotalKb = 0;
            std::uint64_t memAvailKb = 0;
            std::uint64_t memFreeKb  = 0;
            std::string   line;
            while (std::getline(ifs, line))
            {
                auto parseKb = [&](std::string_view prefix, std::uint64_t& dst) {
                    if (line.size() <= prefix.size() || line.compare(0, prefix.size(), prefix) != 0)
                    {
                        return;
                    }
                    std::size_t pos = prefix.size();
                    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
                    std::uint64_t val = 0;
                    bool          any = false;
                    while (pos < line.size() && line[pos] >= '0' && line[pos] <= '9')
                    {
                        val = val * 10ULL + static_cast<std::uint64_t>(line[pos] - '0');
                        any = true;
                        ++pos;
                    }
                    if (any) dst = val;
                };
                parseKb("MemTotal:", memTotalKb);
                parseKb("MemAvailable:", memAvailKb);
                parseKb("MemFree:", memFreeKb);
            }
            if (memTotalKb > 0)
            {
                const std::uint64_t availKb = (memAvailKb > 0) ? memAvailKb : memFreeKb;
                snap.total_phys_bytes       = memTotalKb * static_cast<std::uint64_t>(1024);
                snap.avail_phys_bytes       = (std::min<std::uint64_t>)(
                    availKb * static_cast<std::uint64_t>(1024), snap.total_phys_bytes);
                snap.valid                  = true;
            }
        }
    }
    catch (...)
    {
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

std::uint64_t ComputeHotDocFileHash64(const std::filesystem::path& aPath,
                                      bool*                        aOutOk) noexcept
{
    if (aOutOk)
    {
        *aOutOk = false;
    }
    if (aPath.empty())
    {
        return 0;
    }

    constexpr std::uint64_t kFnvOffset64 = 14695981039346656037ULL;
    constexpr std::uint64_t kFnvPrime64  = 1099511628211ULL;
    std::uint64_t           hash         = kFnvOffset64;

#ifdef _WIN32
    HANDLE hFile = ::CreateFileW(aPath.c_str(),
                                 GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr,
                                 OPEN_EXISTING,
                                 FILE_FLAG_SEQUENTIAL_SCAN,
                                 nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
    {
        return 0;
    }

    std::array<unsigned char, 65536> buf{};
    DWORD                            bytesRead = 0;
    bool                             readOk    = true;
    while (true)
    {
        if (!::ReadFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr))
        {
            readOk = false;
            break;
        }
        if (bytesRead == 0)
        {
            break;
        }
        for (DWORD i = 0; i < bytesRead; ++i)
        {
            hash ^= static_cast<std::uint64_t>(buf[i]);
            hash *= kFnvPrime64;
        }
    }
    ::CloseHandle(hFile);
    if (!readOk)
    {
        return 0;
    }
#else
    std::ifstream ifs(aPath, std::ios::binary);
    if (!ifs.is_open())
    {
        return 0;
    }
    std::array<char, 65536> buf{};
    while (ifs.good())
    {
        ifs.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = ifs.gcount();
        if (got <= 0)
        {
            break;
        }
        for (std::streamsize i = 0; i < got; ++i)
        {
            hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(buf[static_cast<std::size_t>(i)]));
            hash *= kFnvPrime64;
        }
    }
    if (ifs.bad())
    {
        return 0;
    }
#endif

    if (hash == 0)
    {
        hash = 1ULL;
    }
    if (aOutOk)
    {
        *aOutOk = true;
    }
    return hash;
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

    bool                hashOk = false;
    const std::uint64_t hash64 = ComputeHotDocFileHash64(aPath, &hashOk);
    if (!hashOk)
    {
        stamp.exists = false;
        return stamp;
    }

    stamp.exists         = true;
    stamp.size_bytes     = static_cast<std::uint64_t>(sz);
    stamp.mtime_ticks    = static_cast<std::int64_t>(ftime.time_since_epoch().count());
    stamp.content_hash64 = hash64;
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
        if (oldStamp.exists)
        {
            if (curStamp.size_bytes != oldStamp.size_bytes ||
                curStamp.mtime_ticks != oldStamp.mtime_ticks)
            {
                return false;
            }
            if (oldStamp.content_hash64 != 0 &&
                curStamp.content_hash64 != oldStamp.content_hash64)
            {
                return false;
            }
        }
    }
    return true;
}

namespace
{

bool TryExtractLockFilePid(std::string_view aLockContent, std::uint32_t& aOutPid) noexcept
{
    const std::size_t keyPos = aLockContent.find("\"pid\"");
    if (keyPos == std::string_view::npos)
    {
        return false;
    }
    std::size_t pos = aLockContent.find(':', keyPos + 5);
    if (pos == std::string_view::npos)
    {
        return false;
    }
    ++pos;
    while (pos < aLockContent.size() &&
           (aLockContent[pos] == ' ' || aLockContent[pos] == '\t' ||
            aLockContent[pos] == '\r' || aLockContent[pos] == '\n' ||
            aLockContent[pos] == '"'))
    {
        ++pos;
    }
    if (pos >= aLockContent.size() || aLockContent[pos] < '0' || aLockContent[pos] > '9')
    {
        return false;
    }
    std::uint64_t val = 0;
    while (pos < aLockContent.size() && aLockContent[pos] >= '0' && aLockContent[pos] <= '9')
    {
        val = val * 10ULL + static_cast<std::uint64_t>(aLockContent[pos] - '0');
        if (val > 0xFFFFFFFFULL)
        {
            return false;
        }
        ++pos;
    }
    if (val == 0)
    {
        return false;
    }
    aOutPid = static_cast<std::uint32_t>(val);
    return true;
}

}  // namespace

bool HasForeignLockFile(const std::filesystem::path& aDocPath, std::uint32_t aSelfPid) noexcept
{
    if (aDocPath.empty())
    {
        return false;
    }

    const std::uint32_t effectiveSelfPid =
#ifdef _WIN32
        (aSelfPid != 0) ? aSelfPid : static_cast<std::uint32_t>(::GetCurrentProcessId());
#else
        (aSelfPid != 0) ? aSelfPid : static_cast<std::uint32_t>(::getpid());
#endif

    std::vector<std::filesystem::path> candidates;
    candidates.reserve(3);

    const std::filesystem::path parentDir = aDocPath.parent_path();
#ifdef _WIN32
    const std::wstring fileNameW = aDocPath.filename().wstring();
    if (!fileNameW.empty())
    {
        // KiCad canonical lockfile format: ~<filename>.lck
        candidates.push_back(parentDir / (L"~" + fileNameW + L".lck"));
        // Direct sibling lockfile format: <filename>.lck
        candidates.push_back(std::filesystem::path(aDocPath.wstring() + L".lck"));
    }

    std::wstring extW = aDocPath.extension().wstring();
    for (wchar_t& ch : extW)
    {
        if (ch >= L'A' && ch <= L'Z')
        {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
    }
    if (extW == L".lck")
    {
        candidates.push_back(aDocPath);
    }
#else
    const std::string fileName = aDocPath.filename().string();
    if (!fileName.empty())
    {
        // KiCad canonical lockfile format: ~<filename>.lck
        candidates.push_back(parentDir / ("~" + fileName + ".lck"));
        // Direct sibling lockfile format: <filename>.lck
        candidates.push_back(std::filesystem::path(aDocPath.string() + ".lck"));
    }

    std::string ext = aDocPath.extension().string();
    for (char& ch : ext)
    {
        if (ch >= 'A' && ch <= 'Z')
        {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    if (ext == ".lck")
    {
        candidates.push_back(aDocPath);
    }
#endif

    for (const std::filesystem::path& lockPath : candidates)
    {
        std::error_code ec;
        if (!std::filesystem::exists(lockPath, ec) || ec)
        {
            continue;
        }

        std::string lockText;
#ifdef _WIN32
        HANDLE hLock = ::CreateFileW(lockPath.c_str(),
                                     GENERIC_READ,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     nullptr,
                                     OPEN_EXISTING,
                                     FILE_ATTRIBUTE_NORMAL,
                                     nullptr);
        if (hLock == INVALID_HANDLE_VALUE)
        {
            // An exclusively locked `.lck` file held by another process is definitely foreign.
            return true;
        }
        char  buf[4096]{};
        DWORD bytesRead = 0;
        if (::ReadFile(hLock, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0)
        {
            lockText.assign(buf, bytesRead);
        }
        ::CloseHandle(hLock);
#else
        std::ifstream ifs(lockPath, std::ios::binary);
        if (!ifs.is_open())
        {
            return true;
        }
        char buf[4096]{};
        ifs.read(buf, sizeof(buf));
        if (ifs.gcount() > 0)
        {
            lockText.assign(buf, static_cast<std::size_t>(ifs.gcount()));
        }
#endif

        std::uint32_t lockPid = 0;
        if (effectiveSelfPid != 0 && TryExtractLockFilePid(lockText, lockPid) &&
            lockPid == effectiveSelfPid)
        {
            continue;
        }
        return true;
    }

    return false;
}

std::string NormalizeCanonicalHotDocPathKey(const std::filesystem::path& aPath) noexcept
{
    if (aPath.empty())
    {
        return {};
    }

    std::error_code       ec;
    std::filesystem::path norm = std::filesystem::weakly_canonical(aPath, ec);
    if (ec || norm.empty())
    {
        ec.clear();
        norm = std::filesystem::absolute(aPath, ec);
        if (ec || norm.empty())
        {
            norm = aPath;
        }
        norm = norm.lexically_normal();
    }

#ifdef _WIN32
    std::wstring w = norm.wstring();
    for (wchar_t& ch : w)
    {
        if (ch == L'/')
        {
            ch = L'\\';
        }
    }
    while (w.size() > 3 && w.back() == L'\\')
    {
        w.pop_back();
    }
    if (!w.empty())
    {
        ::CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
    }
    const int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0)
    {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(needed), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, w.data(), static_cast<int>(w.size()), utf8.data(), needed, nullptr, nullptr);
    return utf8;
#else
    return norm.generic_string();
#endif
}

bool DoesHotDocBundleMatchTargetPath(
    const std::filesystem::path&              aParkedPrimaryPath,
    const std::vector<std::filesystem::path>& aParkedTrackedPaths,
    const std::filesystem::path&              aExpectedRootPath,
    const std::filesystem::path&              aRequestedViewPath) noexcept
{
    const std::string primaryKey = NormalizeCanonicalHotDocPathKey(aParkedPrimaryPath);
    if (primaryKey.empty())
    {
        return false;
    }

    if (!aExpectedRootPath.empty())
    {
        const std::string expectedRootKey = NormalizeCanonicalHotDocPathKey(aExpectedRootPath);
        if (expectedRootKey.empty() || primaryKey != expectedRootKey)
        {
            return false;
        }
    }

    if (!aRequestedViewPath.empty())
    {
        const std::string reqViewKey = NormalizeCanonicalHotDocPathKey(aRequestedViewPath);
        if (reqViewKey.empty())
        {
            return false;
        }
        if (reqViewKey == primaryKey)
        {
            return true;
        }
        for (const std::filesystem::path& tracked : aParkedTrackedPaths)
        {
            if (NormalizeCanonicalHotDocPathKey(tracked) == reqViewKey)
            {
                return true;
            }
        }
        return false;
    }

    return true;
}

bool AtomicReplaceFileFromSource(const std::filesystem::path& aSourcePath,
                                 const std::filesystem::path& aTargetPath,
                                 std::string*                 aOutError) noexcept
{
    if (aOutError)
    {
        aOutError->clear();
    }

    std::error_code ec;
    if (aSourcePath.empty() || aTargetPath.empty() ||
        !std::filesystem::is_regular_file(aSourcePath, ec) || ec)
    {
        if (aOutError)
        {
            *aOutError = "源暂存文件不存在或目标路径为空";
        }
        return false;
    }

    const std::filesystem::path parentDir = aTargetPath.parent_path();
    if (!parentDir.empty())
    {
        std::filesystem::create_directories(parentDir, ec);
        if (ec)
        {
            if (aOutError)
            {
                *aOutError = "无法创建目标父目录";
            }
            return false;
        }
    }

#ifdef _WIN32
    const DWORD pid  = ::GetCurrentProcessId();
    const auto  tick = static_cast<unsigned long long>(::GetTickCount64());
    const std::filesystem::path tmpTarget =
        parentDir / (aTargetPath.filename().wstring() + L".lixteen_atomic_" +
                     std::to_wstring(pid) + L"_" + std::to_wstring(tick) + L".tmp");

    HANDLE hSrc = ::CreateFileW(aSourcePath.c_str(),
                                GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr,
                                OPEN_EXISTING,
                                FILE_FLAG_SEQUENTIAL_SCAN,
                                nullptr);
    if (hSrc == INVALID_HANDLE_VALUE)
    {
        if (aOutError)
        {
            *aOutError = "无法打开源暂存文件读取";
        }
        return false;
    }

    HANDLE hTmp = ::CreateFileW(tmpTarget.c_str(),
                                GENERIC_WRITE,
                                0,
                                nullptr,
                                CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL,
                                nullptr);
    if (hTmp == INVALID_HANDLE_VALUE)
    {
        ::CloseHandle(hSrc);
        if (aOutError)
        {
            *aOutError = "无法在目标目录创建原子写入临时文件";
        }
        return false;
    }

    std::array<char, 65536> buf{};
    DWORD                   bytesRead = 0;
    bool                    copyOk    = true;
    while (true)
    {
        if (!::ReadFile(hSrc, buf.data(), static_cast<DWORD>(buf.size()), &bytesRead, nullptr))
        {
            copyOk = false;
            break;
        }
        if (bytesRead == 0)
        {
            break;
        }
        DWORD totalWritten = 0;
        while (totalWritten < bytesRead)
        {
            DWORD chunkWritten = 0;
            if (!::WriteFile(hTmp,
                             buf.data() + totalWritten,
                             bytesRead - totalWritten,
                             &chunkWritten,
                             nullptr) ||
                chunkWritten == 0)
            {
                copyOk = false;
                break;
            }
            totalWritten += chunkWritten;
        }
        if (!copyOk)
        {
            break;
        }
    }

    if (copyOk && !::FlushFileBuffers(hTmp))
    {
        copyOk = false;
    }
    ::CloseHandle(hTmp);
    ::CloseHandle(hSrc);

    if (!copyOk)
    {
        ::DeleteFileW(tmpTarget.c_str());
        if (aOutError)
        {
            *aOutError = "写入并刷盘原子临时文件失败";
        }
        return false;
    }

    const DWORD targetAttrs = ::GetFileAttributesW(aTargetPath.c_str());
    const bool  targetExists =
        (targetAttrs != INVALID_FILE_ATTRIBUTES) && ((targetAttrs & FILE_ATTRIBUTE_DIRECTORY) == 0);
    if (targetExists && (targetAttrs & FILE_ATTRIBUTE_READONLY) != 0)
    {
        ::DeleteFileW(tmpTarget.c_str());
        if (aOutError)
            *aOutError = "目标文件为只读，请另存或解除只读后再试";
        return false;
    }

    bool replaced = false;
    if (targetExists)
    {
        replaced = (::ReplaceFileW(aTargetPath.c_str(),
                                   tmpTarget.c_str(),
                                   nullptr,
                                   REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_IGNORE_ACL_ERRORS,
                                   nullptr,
                                   nullptr) != FALSE);
    }
    if (!replaced)
    {
        replaced = (::MoveFileExW(tmpTarget.c_str(),
                                  aTargetPath.c_str(),
                                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE);
    }

    if (!replaced)
    {
        const DWORD lastErr = ::GetLastError();
        ::DeleteFileW(tmpTarget.c_str());
        if (aOutError)
        {
            *aOutError = "原子替换目标文件失败 (Win32 error=" + std::to_string(lastErr) + ")";
        }
        return false;
    }
    return true;
#else
    using perms = std::filesystem::perms;
    const auto status = std::filesystem::status(aTargetPath, ec);
    if ((ec && ec != std::errc::no_such_file_or_directory) ||
        (std::filesystem::exists(status) &&
         (status.permissions() & (perms::owner_write | perms::group_write | perms::others_write)) == perms::none))
    {
        if (aOutError)
            *aOutError = "目标文件为只读或无法读取目标权限";
        return false;
    }
    ec.clear();
    const auto tickNs = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path tmpTarget =
        parentDir / (aTargetPath.filename().string() + ".lixteen_atomic_" +
                     std::to_string(static_cast<long long>(::getpid())) + "_" +
                     std::to_string(static_cast<long long>(tickNs)) + ".tmp");
    std::filesystem::copy_file(aSourcePath, tmpTarget,
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        if (aOutError)
        {
            *aOutError = "写入临时文件失败 (" + ec.message() + ")";
        }
        std::error_code rmEc;
        std::filesystem::remove(tmpTarget, rmEc);
        return false;
    }
    if (const int fd = ::open(tmpTarget.c_str(), O_RDONLY); fd >= 0)
    {
        (void)::fsync(fd);
        ::close(fd);
    }
    std::filesystem::rename(tmpTarget, aTargetPath, ec);
    if (ec)
    {
        if (aOutError)
        {
            *aOutError = "原子替换目标文件失败 (" + ec.message() + ")";
        }
        std::error_code rmEc;
        std::filesystem::remove(tmpTarget, rmEc);
        return false;
    }
    return true;
#endif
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
