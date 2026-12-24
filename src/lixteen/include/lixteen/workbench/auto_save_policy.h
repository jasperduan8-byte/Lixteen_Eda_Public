#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace lixteen::workbench
{

/// Sanitizes a project name into a safe single-segment Windows/POSIX folder name.
std::string SanitizeAutoSaveProjectFolderName(std::string_view aProjectName);

/// Computes the snapshot directory `<aCustomRoot>/<sanitized_project>/<aTimestampStamp>`.
std::filesystem::path BuildAutoSaveSnapshotDir(const std::filesystem::path& aCustomRoot,
                                               std::string_view aProjectName,
                                               std::string_view aTimestampStamp,
                                               const std::filesystem::path& aProjectFile = {});

/// Seal a fresh, successfully written staging directory. Unsealed backups are never rotated.
bool MarkAutoSaveSnapshotComplete(const std::filesystem::path& aSnapshot);

/// Formats a filesystem-safe local timestamp stamp like `20261220_124530`.
std::string FormatAutoSaveTimestampNow();

/// Prunes oldest lexicographically-ordered snapshot subdirectories under `<aProjectRoot>`
/// keeping at most `aMaxKeep` entries (minimum 1). Returns the number of pruned directories.
std::size_t PruneAutoSaveSnapshots(const std::filesystem::path& aProjectRoot,
                                   std::size_t aMaxKeep);

}  // namespace lixteen::workbench
