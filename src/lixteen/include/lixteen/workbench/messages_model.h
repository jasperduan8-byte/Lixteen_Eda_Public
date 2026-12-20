#pragma once

#include "lixteen/workbench/workbench_layout.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lixteen::workbench
{

/// Source category for entries displayed in the bottom "Messages & AI Check" dock.
enum class DiagnosticSource
{
    Erc,
    Drc,
    Import,
    AiCheck,
    System,
};

/// Unified severity levels across ERC, DRC, M2 import diagnostics, and M3 AI findings.
enum class DiagnosticSeverity
{
    Error,
    Warning,
    Unconnected,
    Info,
};

/// In-window editor jump target for cross-probing directly from any diagnostic row.
struct FocusTarget
{
    DocumentKind document = DocumentKind::Welcome;
    std::string item_uuid;
    std::string aux_item_uuid;
    std::string sheet_path;
    int layer_id = -1;
    std::int64_t pos_x_iu = 0;
    std::int64_t pos_y_iu = 0;
};

/// Single diagnostic row stored in MessagesBoard.
struct DiagnosticEntry
{
    DiagnosticSource source = DiagnosticSource::System;
    DiagnosticSeverity severity = DiagnosticSeverity::Info;
    std::string code;
    std::string title;
    std::string detail;
    std::string location;
    std::string timestamp;
    FocusTarget target;
};

/// Summary counters for badge updates in the messages panel and status bar.
struct DiagnosticCounts
{
    std::size_t total = 0;
    std::size_t errors = 0;
    std::size_t warnings = 0;
    std::size_t unconnected = 0;
    std::size_t info = 0;
};

/// Rule-grouped diagnostics bucket for the high-depth sidebar Check Inspector.
struct DiagnosticRuleGroup
{
    std::string group_key;
    DiagnosticSource source = DiagnosticSource::Erc;
    DiagnosticSeverity worst_severity = DiagnosticSeverity::Info;
    std::string code;
    std::string display_title;
    DiagnosticCounts counts;
    std::vector<DiagnosticEntry> items;
};

/// Pure C++20 in-memory diagnostic store aggregating ERC, DRC, Import, and AI findings.
class MessagesBoard
{
public:
    void Clear() noexcept;
    void ClearSource(DiagnosticSource source);
    void ReplaceSource(DiagnosticSource source, std::vector<DiagnosticEntry> entries);
    void AddEntry(DiagnosticEntry entry);

    const std::vector<DiagnosticEntry>& Entries() const noexcept { return entries_; }

    std::vector<DiagnosticEntry> Filter(
        std::optional<DiagnosticSource> source,
        std::optional<DiagnosticSeverity> severity,
        std::string_view search_query = {}) const;

    DiagnosticCounts Counts(std::optional<DiagnosticSource> source = std::nullopt) const noexcept;

private:
    std::vector<DiagnosticEntry> entries_;
};

/// Returns concise Chinese display labels for diagnostic sources and severities.
std::string_view DiagnosticSourceLabel(DiagnosticSource source) noexcept;
std::string_view DiagnosticSeverityLabel(DiagnosticSeverity severity) noexcept;

/// Maps KiCad ERC/DRC/Import/AI diagnostic codes to concise Chinese rule titles.
std::string FriendlyDiagnosticRuleTitle(
    DiagnosticSource source,
    std::string_view code,
    std::string_view fallback_title = {});

/// Aggregates inspection diagnostics (Erc, Drc, AiCheck, Import), excluding System console logs.
DiagnosticCounts CountInspectionDiagnostics(const MessagesBoard& board) noexcept;

/// Groups non-System diagnostics by (source, code/title), sorted by worst severity then count descending.
std::vector<DiagnosticRuleGroup> GroupInspectionDiagnostics(
    const MessagesBoard& board,
    std::optional<DiagnosticSource> source_filter = std::nullopt,
    std::optional<DiagnosticSeverity> severity_filter = std::nullopt,
    std::string_view search_query = {});

/// Dependency-free wire serialization helpers for KIWAY ExpressMail payloads.
std::string SerializeEntriesPayload(const std::vector<DiagnosticEntry>& entries);
std::vector<DiagnosticEntry> DeserializeEntriesPayload(std::string_view payload);

std::string SerializeFocusTargetPayload(const FocusTarget& target);
std::optional<FocusTarget> DeserializeFocusTargetPayload(std::string_view payload);

}  // namespace lixteen::workbench
