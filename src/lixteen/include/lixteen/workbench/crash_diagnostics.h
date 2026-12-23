#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::workbench
{

struct CrashDiagnosticsConfig
{
    std::filesystem::path diagnostics_dir;
    std::string           app_version;
    int                   dpi_percent = 100;
    std::size_t           max_ring_entries = 64;
};

// Initializes local redacted breadcrumb ring buffer and Win32 unhandled exception minidump handler.
void InitializeCrashDiagnostics(const CrashDiagnosticsConfig& aConfig);

// Records a redacted breadcrumb (command ID, editor switch, or lifecycle milestone; strips secrets/paths if needed).
void RecordDiagnosticBreadcrumb(std::string_view aCategory, std::string_view aDetail);

// Scrubs sensitive API keys, Bearer tokens, or credential fragments from diagnostic strings.
std::string RedactDiagnosticText(std::string_view aRaw);

// Returns the most recent redacted breadcrumbs in chronological order.
std::vector<std::string> GetRecentDiagnosticBreadcrumbs();

// Exports a redacted diagnostic report text/JSON summary into aOutputDir and returns the written summary file path.
std::filesystem::path ExportDiagnosticReportSummary(const std::filesystem::path& aOutputDir);

// Returns the configured local crash/diagnostics directory.
std::filesystem::path GetCrashDiagnosticsDirectory();

} // namespace lixteen::workbench
