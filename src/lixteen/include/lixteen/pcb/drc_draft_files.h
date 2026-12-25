#pragma once

#include "lixteen/pcb/drc_check_profile.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <system_error>

namespace lixteen::pcb
{
// Only the paths explicitly registered by Board Setup are redirected. All pages
// share one draft, including the netclass panel built in a different DLL.
class DrcDraftFiles;
LIXTEEN_DRC_PROFILE_API DrcDraftFiles*& CurrentDrcDraft();

class DrcDraftFiles
{
    using Path = std::filesystem::path;
    struct Entry
    {
        Path draft, staged, backup;
        std::optional<std::string> original;
        bool replaced = false;
    };
    std::map<Path, Entry> files;
    Path directory;
    DrcDraftFiles* previous = nullptr;
    bool ready = false;

    static std::optional<std::string> Read(const Path& path)
    {
        if (!std::filesystem::exists(path))
            return std::nullopt;
        std::ifstream in(path, std::ios::binary);
        if (!in.is_open() || !std::filesystem::is_regular_file(path))
            throw std::ios_base::failure("Cannot read DRC settings");
        std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        if (in.bad())
            throw std::ios_base::failure("Incomplete DRC settings");
        return text;
    }

public:
    DrcDraftFiles()
    {
        previous = CurrentDrcDraft();
        CurrentDrcDraft() = this;
        std::error_code ec;
        auto temp = std::filesystem::temp_directory_path(ec);
        if (ec)
            return;
        for (int i = 0; i < 16; ++i)
        {
            auto name = "via-drc-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
            if (std::filesystem::create_directory(temp / name, ec))
            {
                directory = temp / name;
                ready = true;
                break;
            }
        }
    }

    DrcDraftFiles(const DrcDraftFiles&) = delete;
    DrcDraftFiles& operator=(const DrcDraftFiles&) = delete;

    ~DrcDraftFiles()
    {
        CurrentDrcDraft() = previous;
        std::error_code ec;
        for (const auto& [path, file] : files)
        {
            std::filesystem::remove(file.draft, ec);
            if (!file.staged.empty())
                std::filesystem::remove(file.staged, ec);
        }
        if (!directory.empty())
            std::filesystem::remove(directory, ec);
    }

    bool Ready() const { return ready; }

    void Track(const Path& path)
    {
        if (!ready || path.empty())
            return;
        try
        {
            const auto key = std::filesystem::absolute(path).lexically_normal();
            if (files.count(key))
                return;
            auto& f = files[key];
            f.draft = directory / std::to_string(files.size());
            f.draft += key.extension();
            f.original = Read(key);
            if (f.original)
                std::filesystem::copy_file(key, f.draft);
        }
        catch (const std::exception&)
        {
            ready = false;
        }
    }

    Path Resolve(const Path& path) const
    {
        if (path.empty())
            return path;
        const auto it = files.find(std::filesystem::absolute(path).lexically_normal());
        return it == files.end() ? path : it->second.draft;
    }

    // Preflight all files before the first replacement. Keep recoverable sibling
    // backups until all renames finish. Never overwrite a concurrent edit.
    bool Commit()
    {
        if (!ready)
            return false;
        std::error_code ec;
        try
        {
            for (auto& [path, f] : files)
            {
                if (Read(path) != f.original)
                    throw std::ios_base::failure("DRC settings changed outside this dialog");
                auto value = Read(f.draft);
                if (value == f.original)
                    continue;
                if (!value)
                    throw std::ios_base::failure("Missing DRC draft");
                const Path stem = path.parent_path() / directory.filename();
                auto staged = stem;
                staged += f.draft.filename();
                std::filesystem::copy_file(f.draft, staged);
                f.staged = staged;
                if (f.original)
                {
                    auto backup = staged;
                    backup += ".bak";
                    std::filesystem::copy_file(path, backup);
                    f.backup = backup;
                }
            }
            for (auto& [path, f] : files)
            {
                if (f.staged.empty())
                    continue;
                if (Read(path) != f.original)
                    throw std::ios_base::failure("DRC settings changed during apply");
                std::filesystem::rename(f.staged, path);
                f.replaced = true;
            }
        }
        catch (const std::exception&)
        {
            for (auto& [path, f] : files)
            {
                if (f.replaced && f.original)
                    std::filesystem::rename(f.backup, path, ec);
                else if (f.replaced)
                    std::filesystem::remove(path, ec);
                else if (!f.backup.empty())
                    std::filesystem::remove(f.backup, ec);
                if (!f.staged.empty())
                    std::filesystem::remove(f.staged, ec);
                f.staged.clear();
                f.backup.clear();
                f.replaced = false;
            }
            return false;
        }
        for (auto& [path, f] : files)
        {
            if (!f.backup.empty())
                std::filesystem::remove(f.backup, ec);
            f.staged.clear();
        }
        return true;
    }
};

inline std::filesystem::path DrcDraftPath(const std::filesystem::path& path)
{
    auto* draft = CurrentDrcDraft();
    return draft ? draft->Resolve(path) : path;
}
} // namespace lixteen::pcb
