#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace lixteen::workbench
{
struct RecentProjectFile
{
    std::filesystem::path           path;
    std::uintmax_t                  bytes = 0;
    std::filesystem::file_time_type modified;
    bool operator==(const RecentProjectFile&) const = default;
};

struct RecentProjectPlan
{
    std::filesystem::path project;
    std::vector<RecentProjectFile> files;
    std::string blocked;
    bool Ready() const { return blocked.empty() && !files.empty(); }
};

// Resolves only the named native files displayed in the confirmation dialog.
// No directory enumeration, backup, linked library or original import source.
RecentProjectPlan PlanRecentProjectRemoval(const std::filesystem::path& project,
                                          const std::vector<std::filesystem::path>& openProjects);

// Recheck the confirmed manifest before invoking the Windows recycle operation.
// On cancellation or partial failure callers must keep the project history.
std::string RecycleRecentProject(const RecentProjectPlan& confirmed,
                                 const std::vector<std::filesystem::path>& openProjects,
                                 void* ownerWindow);
} // namespace lixteen::workbench
