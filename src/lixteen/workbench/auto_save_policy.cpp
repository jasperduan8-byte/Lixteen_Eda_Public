#include "lixteen/workbench/auto_save_policy.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <vector>

namespace lixteen::workbench
{

std::string SanitizeAutoSaveProjectFolderName(std::string_view aProjectName)
{
    std::string out;
    out.reserve(aProjectName.size());
    for (unsigned char c : aProjectName)
    {
        if (c < 0x20 || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*')
        {
            out.push_back('_');
        }
        else
        {
            out.push_back(static_cast<char>(c));
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
    {
        out.pop_back();
    }
    while (!out.empty() && (out.front() == ' ' || out.front() == '.'))
    {
        out.erase(out.begin());
    }
    if (out.empty())
    {
        return "Untitled_Project";
    }
    if (out.size() > 80)
    {
        out.resize(80);
    }
    return out;
}

std::filesystem::path BuildAutoSaveSnapshotDir(const std::filesystem::path& aCustomRoot,
                                               std::string_view aProjectName,
                                               std::string_view aTimestampStamp)
{
    if (aCustomRoot.empty())
    {
        return {};
    }
    const std::string projFolder = SanitizeAutoSaveProjectFolderName(aProjectName);
    const std::string stamp = aTimestampStamp.empty()
                                  ? FormatAutoSaveTimestampNow()
                                  : SanitizeAutoSaveProjectFolderName(aTimestampStamp);
    const auto utf8ToPath = [](const std::string& aUtf8) -> std::filesystem::path {
        return std::filesystem::path(
            std::u8string(reinterpret_cast<const char8_t*>(aUtf8.data()), aUtf8.size()));
    };
    return aCustomRoot / utf8ToPath(projFolder) / utf8ToPath(stamp);
}

std::string FormatAutoSaveTimestampNow()
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d_%02d%02d%02d",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    return std::string(buf);
}

std::size_t PruneAutoSaveSnapshots(const std::filesystem::path& aProjectRoot,
                                   std::size_t aMaxKeep)
{
    std::error_code ec;
    if (aProjectRoot.empty() || !std::filesystem::exists(aProjectRoot, ec) ||
        !std::filesystem::is_directory(aProjectRoot, ec))
    {
        return 0;
    }

    const std::size_t keep = std::max<std::size_t>(1, aMaxKeep);
    std::vector<std::filesystem::path> dirs;
    for (const auto& entry : std::filesystem::directory_iterator(aProjectRoot, ec))
    {
        if (ec) break;
        std::error_code de;
        if (entry.is_directory(de))
        {
            dirs.push_back(entry.path());
        }
    }
    if (dirs.size() <= keep)
    {
        return 0;
    }

    std::sort(dirs.begin(), dirs.end(),
              [](const std::filesystem::path& aA, const std::filesystem::path& aB) {
                  return aA.filename().wstring() < aB.filename().wstring();
              });

    const std::size_t removeCount = dirs.size() - keep;
    std::size_t       pruned      = 0;
    for (std::size_t i = 0; i < removeCount; ++i)
    {
        std::error_code re;
        std::filesystem::remove_all(dirs[i], re);
        if (!re)
        {
            ++pruned;
        }
    }
    return pruned;
}

}  // namespace lixteen::workbench
