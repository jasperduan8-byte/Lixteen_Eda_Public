#include "lixteen/workbench/auto_save_policy.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <vector>
#include <cstdint>
#include <fstream>
#include <iterator>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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
        std::size_t end = 80;
        while (end && (static_cast<unsigned char>(out[end]) & 0xc0) == 0x80)
            --end;
        out.resize(end);
        while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
            out.pop_back();
    }
    return out;
}

std::filesystem::path BuildAutoSaveSnapshotDir(const std::filesystem::path& aCustomRoot,
                                               std::string_view aProjectName,
                                               std::string_view aTimestampStamp,
                                               const std::filesystem::path& aProjectFile)
{
    if (aCustomRoot.empty())
    {
        return {};
    }
    std::string projFolder = SanitizeAutoSaveProjectFolderName(aProjectName);
    if (!aProjectFile.empty())
    {
        // Stable directory discriminator, independent of the display name and process.
        std::uint64_t id = 14695981039346656037ULL;
        for (const auto c : aProjectFile.lexically_normal().generic_u8string())
            id = (id ^ c) * 1099511628211ULL;
        char suffix[20]{};
        std::snprintf(suffix, sizeof(suffix), "-%016llx", static_cast<unsigned long long>(id));
        projFolder += suffix;
    }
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

namespace
{
namespace fs = std::filesystem;
constexpr auto marker = ".lixteen-autosave-v1";

bool plainEntry(const fs::path& path, fs::file_type type)
{
    std::error_code ec;
    if (fs::symlink_status(path, ec).type() != type || ec)
        return false;
#ifdef _WIN32
    const auto attrs = ::GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
        return false;
#endif
    return true;
}

// Do not follow links or trust names read from a manifest as deletion targets.
bool inspectSnapshot(const fs::path& dir, std::vector<fs::path>& docs, std::string& manifest, bool sealed)
{
    const auto stamp = dir.filename().u8string();
    if (stamp.size() != 15 || stamp[8] != '_' || !plainEntry(dir, fs::file_type::directory))
        return false;
    for (std::size_t i = 0; i < stamp.size(); ++i)
        if (i != 8 && (stamp[i] < '0' || stamp[i] > '9'))
            return false;

    std::error_code ec;
    fs::directory_iterator it(dir, ec);
    bool foundMarker = false;
    for (; !ec && it != fs::directory_iterator(); it.increment(ec))
    {
        const auto& file = it->path();
        if (!plainEntry(file, fs::file_type::regular))
            return false;
        if (file.filename() == marker)
        {
            foundMarker = true;
            continue;
        }
        const auto name = file.filename().u8string();
        if (name.size() != 30 ||
            !((name.starts_with(u8"sch_") && name.ends_with(u8".kicad_sch")) ||
              (name.starts_with(u8"pcb_") && name.ends_with(u8".kicad_pcb"))) ||
            name.find_first_not_of(u8"0123456789abcdef", 4) != 20)
            return false;
        docs.push_back(file);
    }
    if (ec || foundMarker != sealed || docs.empty())
        return false;
    std::sort(docs.begin(), docs.end());
    manifest = "Lixteen snapshot v1 " + dir.filename().string() + "\n";
    for (const auto& doc : docs)
    {
        const auto size = fs::file_size(doc, ec);
        if (ec || !size) return false;
        const auto mtime = fs::last_write_time(doc, ec);
        if (ec) return false;
        manifest += doc.filename().string() + " " + std::to_string(size) + " "
                    + std::to_string(static_cast<std::int64_t>(mtime.time_since_epoch().count())) + "\n";
    }
    if (!sealed) return true;
    if (fs::file_size(dir / marker, ec) != manifest.size() || ec) return false;
    std::ifstream input(dir / marker, std::ios::binary);
    std::string stored(manifest.size(), '\0');
    return input.read(stored.data(), stored.size()) && stored == manifest;
}
} // namespace

bool MarkAutoSaveSnapshotComplete(const fs::path& dir)
{
    std::vector<fs::path> docs;
    std::string manifest;
    if (!inspectSnapshot(dir, docs, manifest, false)) return false;
    std::ofstream out(dir / marker, std::ios::binary);
    out << manifest;
    out.close();
    return out.good();
}

std::size_t PruneAutoSaveSnapshots(const fs::path& root, std::size_t maxKeep)
{
    if (root.empty() || !plainEntry(root, fs::file_type::directory)) return 0;
    std::vector<fs::path> dirs;
    std::error_code ec;
    fs::directory_iterator it(root, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec))
    {
        std::vector<fs::path> docs;
        std::string manifest;
        if (inspectSnapshot(it->path(), docs, manifest, true))
            dirs.push_back(it->path());
    }
    if (ec) return 0;
    std::sort(dirs.rbegin(), dirs.rend());
    std::size_t pruned = 0;
    for (std::size_t i = std::max<std::size_t>(1, maxKeep); i < dirs.size(); ++i)
    {
        std::vector<fs::path> docs;
        std::string manifest;
        if (!inspectSnapshot(dirs[i], docs, manifest, true)) continue;
        if (!fs::remove(dirs[i] / marker, ec) || ec) continue;
        for (const auto& doc : docs)
            if (!fs::remove(doc, ec) || ec) break;
        if (!ec && fs::remove(dirs[i], ec) && !ec) ++pruned;
    }
    return pruned;
}

}  // namespace lixteen::workbench
