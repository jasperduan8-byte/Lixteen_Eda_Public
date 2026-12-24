#include "lixteen/workbench/messages_model.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace lixteen::workbench
{
namespace
{

std::string EscapeField(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input)
    {
        switch (ch)
        {
            case '\\':
                out += "\\\\";
                break;
            case '\t':
                out += "\\t";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            default:
                out.push_back(static_cast<char>(ch));
                break;
        }
    }
    return out;
}

std::string UnescapeField(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i)
    {
        if (input[i] == '\\' && i + 1 < input.size())
        {
            const char next = input[i + 1];
            if (next == '\\')
            {
                out.push_back('\\');
                ++i;
                continue;
            }
            if (next == 't')
            {
                out.push_back('\t');
                ++i;
                continue;
            }
            if (next == 'n')
            {
                out.push_back('\n');
                ++i;
                continue;
            }
            if (next == 'r')
            {
                out.push_back('\r');
                ++i;
                continue;
            }
        }
        out.push_back(input[i]);
    }
    return out;
}

std::vector<std::string_view> SplitTabs(std::string_view line)
{
    std::vector<std::string_view> fields;
    std::size_t start = 0;
    while (start <= line.size())
    {
        const std::size_t pos = line.find('\t', start);
        if (pos == std::string_view::npos)
        {
            fields.push_back(line.substr(start));
            break;
        }
        fields.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return fields;
}

template <typename IntT>
std::optional<IntT> ParseInt(std::string_view text)
{
    if (text.empty())
    {
        return std::nullopt;
    }
    IntT value = 0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc{} || ptr != end)
    {
        return std::nullopt;
    }
    return value;
}

int EncodeSource(DiagnosticSource s) noexcept
{
    return static_cast<int>(s);
}

std::optional<DiagnosticSource> DecodeSource(int v) noexcept
{
    switch (v)
    {
        case 0:
            return DiagnosticSource::Erc;
        case 1:
            return DiagnosticSource::Drc;
        case 2:
            return DiagnosticSource::Import;
        case 3:
            return DiagnosticSource::AiCheck;
        case 4:
            return DiagnosticSource::System;
        default:
            return std::nullopt;
    }
}

int EncodeSeverity(DiagnosticSeverity s) noexcept
{
    return static_cast<int>(s);
}

std::optional<DiagnosticSeverity> DecodeSeverity(int v) noexcept
{
    switch (v)
    {
        case 0:
            return DiagnosticSeverity::Error;
        case 1:
            return DiagnosticSeverity::Warning;
        case 2:
            return DiagnosticSeverity::Unconnected;
        case 3:
            return DiagnosticSeverity::Info;
        default:
            return std::nullopt;
    }
}

int EncodeDocumentKind(DocumentKind kind) noexcept
{
    return static_cast<int>(kind);
}

std::optional<DocumentKind> DecodeDocumentKind(int v) noexcept
{
    switch (v)
    {
        case 0:
            return DocumentKind::Welcome;
        case 1:
            return DocumentKind::Schematic;
        case 2:
            return DocumentKind::Pcb;
        default:
            return std::nullopt;
    }
}

bool ContainsCaseInsensitive(std::string_view haystack, std::string_view needle)
{
    if (needle.empty())
    {
        return true;
    }
    auto it = std::search(
        haystack.begin(),
        haystack.end(),
        needle.begin(),
        needle.end(),
        [](char a, char b)
        {
            const unsigned char ua = static_cast<unsigned char>(a);
            const unsigned char ub = static_cast<unsigned char>(b);
            if (ua < 0x80 && ub < 0x80)
            {
                return std::tolower(ua) == std::tolower(ub);
            }
            return ua == ub;
        });
    return it != haystack.end();
}

void AppendFocusTargetFields(std::string& out, const FocusTarget& target)
{
    out += std::to_string(EncodeDocumentKind(target.document));
    out.push_back('\t');
    out += EscapeField(target.item_uuid);
    out.push_back('\t');
    out += EscapeField(target.aux_item_uuid);
    out.push_back('\t');
    out += EscapeField(target.sheet_path);
    out.push_back('\t');
    out += std::to_string(target.layer_id);
    out.push_back('\t');
    out += std::to_string(target.pos_x_iu);
    out.push_back('\t');
    out += std::to_string(target.pos_y_iu);
}

std::optional<FocusTarget> ParseFocusTargetFields(const std::vector<std::string_view>& fields, std::size_t offset)
{
    if (fields.size() < offset + 7)
    {
        return std::nullopt;
    }
    const auto doc_int = ParseInt<int>(fields[offset]);
    const auto layer_int = ParseInt<int>(fields[offset + 4]);
    const auto x_iu = ParseInt<std::int64_t>(fields[offset + 5]);
    const auto y_iu = ParseInt<std::int64_t>(fields[offset + 6]);
    if (!doc_int || !layer_int || !x_iu || !y_iu)
    {
        return std::nullopt;
    }
    const auto doc = DecodeDocumentKind(*doc_int);
    if (!doc)
    {
        return std::nullopt;
    }

    FocusTarget target;
    target.document = *doc;
    target.item_uuid = UnescapeField(fields[offset + 1]);
    target.aux_item_uuid = UnescapeField(fields[offset + 2]);
    target.sheet_path = UnescapeField(fields[offset + 3]);
    target.layer_id = *layer_int;
    target.pos_x_iu = *x_iu;
    target.pos_y_iu = *y_iu;
    return target;
}

}  // namespace

void MessagesBoard::Clear() noexcept
{
    entries_.clear();
}

void MessagesBoard::ClearSource(DiagnosticSource source)
{
    std::erase_if(
        entries_,
        [source](const DiagnosticEntry& entry)
        {
            return entry.source == source;
        });
}

void MessagesBoard::ReplaceSource(DiagnosticSource source, std::vector<DiagnosticEntry> entries)
{
    ClearSource(source);
    for (auto& entry : entries)
    {
        entry.source = source;
        entries_.push_back(std::move(entry));
    }
}

void MessagesBoard::AddEntry(DiagnosticEntry entry)
{
    entries_.push_back(std::move(entry));
}

std::vector<DiagnosticEntry> MessagesBoard::Filter(
    std::optional<DiagnosticSource> source,
    std::optional<DiagnosticSeverity> severity,
    std::string_view search_query) const
{
    std::vector<DiagnosticEntry> result;
    result.reserve(entries_.size());

    for (const auto& entry : entries_)
    {
        if (source && entry.source != *source)
        {
            continue;
        }
        if (severity && entry.severity != *severity)
        {
            continue;
        }
        if (!search_query.empty())
        {
            const bool matched = ContainsCaseInsensitive(entry.code, search_query) ||
                                 ContainsCaseInsensitive(entry.title, search_query) ||
                                 ContainsCaseInsensitive(entry.detail, search_query) ||
                                 ContainsCaseInsensitive(entry.location, search_query) ||
                                 ContainsCaseInsensitive(entry.target.item_uuid, search_query) ||
                                 ContainsCaseInsensitive(entry.target.aux_item_uuid, search_query) ||
                                 ContainsCaseInsensitive(entry.target.sheet_path, search_query);
            if (!matched)
            {
                continue;
            }
        }
        result.push_back(entry);
    }

    return result;
}

DiagnosticCounts MessagesBoard::Counts(std::optional<DiagnosticSource> source) const noexcept
{
    DiagnosticCounts counts;
    for (const auto& entry : entries_)
    {
        if (source && entry.source != *source)
        {
            continue;
        }
        ++counts.total;
        switch (entry.severity)
        {
            case DiagnosticSeverity::Error:
                ++counts.errors;
                break;
            case DiagnosticSeverity::Warning:
                ++counts.warnings;
                break;
            case DiagnosticSeverity::Unconnected:
                ++counts.unconnected;
                break;
            case DiagnosticSeverity::Info:
                ++counts.info;
                break;
        }
    }
    return counts;
}

std::string_view DiagnosticSourceLabel(DiagnosticSource source) noexcept
{
    switch (source)
    {
        case DiagnosticSource::Erc:
            return "原理图 ERC";
        case DiagnosticSource::Drc:
            return "PCB DRC";
        case DiagnosticSource::Import:
            return "导入诊断";
        case DiagnosticSource::AiCheck:
            return "AI 检查";
        case DiagnosticSource::System:
            return "系统";
    }
    return "未知";
}

std::string_view DiagnosticSeverityLabel(DiagnosticSeverity severity) noexcept
{
    switch (severity)
    {
        case DiagnosticSeverity::Error:
            return "错误";
        case DiagnosticSeverity::Warning:
            return "警告";
        case DiagnosticSeverity::Unconnected:
            return "未连接";
        case DiagnosticSeverity::Info:
            return "提示";
    }
    return "提示";
}

namespace
{

int SeverityPriority(DiagnosticSeverity severity) noexcept
{
    switch (severity)
    {
        case DiagnosticSeverity::Error:
            return 0;
        case DiagnosticSeverity::Warning:
            return 1;
        case DiagnosticSeverity::Unconnected:
            return 2;
        case DiagnosticSeverity::Info:
            return 3;
    }
    return 4;
}

using lixteen::util::ToLowerAscii;

}  // namespace

std::string FriendlyDiagnosticRuleTitle(
    DiagnosticSource source,
    std::string_view code,
    std::string_view fallback_title)
{
    const std::string lc = ToLowerAscii(code);

    struct CodeLabelPair
    {
        const char* code_match;
        const char* chinese_title;
    };

    static constexpr CodeLabelPair kExactOrPrefixMap[] = {
        {"pin_not_connected", "引脚未连接"},
        {"pin_not_driven", "输入引脚无有效驱动"},
        {"power_pin_not_driven", "电源引脚无电源驱动"},
        {"pin_to_pin", "引脚电气类型冲突"},
        {"similar_labels", "相似网络标号疑似拼写差异"},
        {"similar_label", "相似网络标号疑似拼写差异"},
        {"hierarchical_label_mismatch", "层次标签不匹配或悬空"},
        {"label_not_connected", "网络标号悬空未连接"},
        {"same_local_global_label", "局部与全局标号同名冲突"},
        {"multiple_net_names", "同导线挂载多个冲突网络名"},
        {"unannotated", "器件位号未完成编号"},
        {"duplicate_reference", "器件位号重复冲突"},
        {"different_unit_net", "多单元器件共享引脚网络不一致"},
        {"different_unit_footprint", "多单元器件封装属性不一致"},
        {"lib_symbol_issues", "符号与库定义存在差异"},
        {"lib_symbol_mismatch", "符号与库定义存在差异"},
        {"wire_dangling", "原理图导线末端悬空"},
        {"bus_entry_needed", "导线接入总线缺少总线入口"},
        {"bus_to_bus_conflict", "总线定义冲突"},
        {"endpoint_off_grid", "端点未对齐栅格"},
        {"unconnected_items", "未连接飞线 (Unconnected)"},
        {"unconnected", "未连接飞线 (Unconnected)"},
        {"clearance", "安全间距违规 (Clearance)"},
        {"hole_clearance", "钻孔与铜箔间距违规"},
        {"hole_to_hole", "钻孔中心距过近"},
        {"track_width", "走线宽度低于最小约束"},
        {"track_dangling", "悬空线段 / 未闭合走线"},
        {"via_dangling", "孤立或悬空过孔"},
        {"isolated_copper", "孤立死铜区域"},
        {"copper_sliver", "细长碎铜间距风险"},
        {"silk_over_copper", "丝印压覆焊盘或裸铜"},
        {"silk_overlap", "丝印文字或框线互相重叠"},
        {"courtyard_overlap", "器件装配边界重叠"},
        {"courtyard_missing", "封装缺少边界定义"},
        {"solder_mask_bridge", "阻焊桥过窄 / 开窗桥接"},
        {"annular_width", "孔环 (Annular Ring) 宽度不足"},
        {"annular_ring", "孔环 (Annular Ring) 宽度不足"},
        {"footprint_symbol_mismatch", "PCB 封装与原理图不匹配"},
        {"extra_footprint", "PCB 存在多余封装"},
        {"missing_footprint", "PCB 缺失对应封装"},
        {"shorting_items", "不同网络短路违规"},
        {"microvia_drill_size", "微孔/过孔孔径越限"},
        {"via_diameter", "过孔外径越限"},
        {"edge_clearance", "对象距板框边距不足"},
        {"zone_unfilled", "敷铜区未重铺或已过时"},
        {"import_discovery_warning", "外部工程导入提示"},
        {"import_ignored_noise", "已忽略的非工程辅助文件"},
        {"import_unrecognized", "未识别的源工程格式"},
        {"kicad_missing_pro", "缺少 .kicad_pro 工程配置文件"},
        {"antigravity_cli_unready", "Antigravity CLI 尚未就绪"},
        {"ai_review_running", "AI 设计审查进行中"},
        {"ai_cancelled", "AI 审查已取消"},
        {"ai_error", "AI 审查调用异常"},
        {"no_project", "尚未打开工程"},
    };

    for (const auto& entry : kExactOrPrefixMap)
    {
        if (lc == entry.code_match ||
            (!lc.empty() && lc.find(entry.code_match) != std::string::npos))
        {
            return entry.chinese_title;
        }
    }

    if (!fallback_title.empty())
    {
        return std::string(fallback_title);
    }
    if (!code.empty())
    {
        return std::string(code);
    }
    return std::string(DiagnosticSourceLabel(source));
}

DiagnosticCounts CountInspectionDiagnostics(const MessagesBoard& board) noexcept
{
    DiagnosticCounts counts;
    for (const auto& entry : board.Entries())
    {
        if (entry.source == DiagnosticSource::System)
        {
            continue;
        }
        ++counts.total;
        switch (entry.severity)
        {
            case DiagnosticSeverity::Error:
                ++counts.errors;
                break;
            case DiagnosticSeverity::Warning:
                ++counts.warnings;
                break;
            case DiagnosticSeverity::Unconnected:
                ++counts.unconnected;
                break;
            case DiagnosticSeverity::Info:
                ++counts.info;
                break;
        }
    }
    return counts;
}

std::vector<DiagnosticRuleGroup> GroupInspectionDiagnostics(
    const MessagesBoard& board,
    std::optional<DiagnosticSource> source_filter,
    std::optional<DiagnosticSeverity> severity_filter,
    std::string_view search_query)
{
    std::vector<DiagnosticRuleGroup> groups;
    if (source_filter && *source_filter == DiagnosticSource::System)
    {
        return groups;
    }

    const auto filtered = board.Filter(source_filter, severity_filter, search_query);
    for (const auto& entry : filtered)
    {
        if (entry.source == DiagnosticSource::System)
        {
            continue;
        }

        const std::string keyId = !entry.code.empty() ? entry.code : entry.title;
        const std::string groupKey =
            std::to_string(EncodeSource(entry.source)) + ":" + keyId;

        auto it = std::find_if(
            groups.begin(),
            groups.end(),
            [&groupKey](const DiagnosticRuleGroup& g)
            {
                return g.group_key == groupKey;
            });

        if (it == groups.end())
        {
            DiagnosticRuleGroup grp;
            grp.group_key      = groupKey;
            grp.source         = entry.source;
            grp.worst_severity = entry.severity;
            grp.code           = entry.code;
            grp.display_title  = FriendlyDiagnosticRuleTitle(entry.source, entry.code, entry.title);
            groups.push_back(std::move(grp));
            it = std::prev(groups.end());
        }

        if (SeverityPriority(entry.severity) < SeverityPriority(it->worst_severity))
        {
            it->worst_severity = entry.severity;
        }

        ++it->counts.total;
        switch (entry.severity)
        {
            case DiagnosticSeverity::Error:
                ++it->counts.errors;
                break;
            case DiagnosticSeverity::Warning:
                ++it->counts.warnings;
                break;
            case DiagnosticSeverity::Unconnected:
                ++it->counts.unconnected;
                break;
            case DiagnosticSeverity::Info:
                ++it->counts.info;
                break;
        }
        it->items.push_back(entry);
    }

    for (auto& grp : groups)
    {
        std::stable_sort(
            grp.items.begin(),
            grp.items.end(),
            [](const DiagnosticEntry& a, const DiagnosticEntry& b)
            {
                return SeverityPriority(a.severity) < SeverityPriority(b.severity);
            });
    }

    std::sort(
        groups.begin(),
        groups.end(),
        [](const DiagnosticRuleGroup& a, const DiagnosticRuleGroup& b)
        {
            const int pa = SeverityPriority(a.worst_severity);
            const int pb = SeverityPriority(b.worst_severity);
            if (pa != pb)
            {
                return pa < pb;
            }
            if (a.counts.total != b.counts.total)
            {
                return a.counts.total > b.counts.total;
            }
            return a.group_key < b.group_key;
        });

    return groups;
}

std::string SerializeEntriesPayload(const std::vector<DiagnosticEntry>& entries)
{
    std::string out = "LIXTEEN_DIAG_V1\n";
    for (const auto& entry : entries)
    {
        out += std::to_string(EncodeSource(entry.source));
        out.push_back('\t');
        out += std::to_string(EncodeSeverity(entry.severity));
        out.push_back('\t');
        out += EscapeField(entry.code);
        out.push_back('\t');
        out += EscapeField(entry.title);
        out.push_back('\t');
        out += EscapeField(entry.detail);
        out.push_back('\t');
        out += EscapeField(entry.location);
        out.push_back('\t');
        AppendFocusTargetFields(out, entry.target);
        out.push_back('\n');
    }
    return out;
}

std::vector<DiagnosticEntry> DeserializeEntriesPayload(std::string_view payload)
{
    std::vector<DiagnosticEntry> entries;
    constexpr std::string_view header = "LIXTEEN_DIAG_V1\n";
    if (!payload.starts_with(header))
    {
        return entries;
    }

    std::size_t pos = header.size();
    while (pos < payload.size())
    {
        const std::size_t eol = payload.find('\n', pos);
        const std::string_view line =
            (eol == std::string_view::npos) ? payload.substr(pos) : payload.substr(pos, eol - pos);
        pos = (eol == std::string_view::npos) ? payload.size() : (eol + 1);

        if (line.empty())
        {
            continue;
        }

        const auto fields = SplitTabs(line);
        if (fields.size() != 13)
        {
            continue;
        }

        const auto src_int = ParseInt<int>(fields[0]);
        const auto sev_int = ParseInt<int>(fields[1]);
        if (!src_int || !sev_int)
        {
            continue;
        }
        const auto src = DecodeSource(*src_int);
        const auto sev = DecodeSeverity(*sev_int);
        const auto target = ParseFocusTargetFields(fields, 6);
        if (!src || !sev || !target)
        {
            continue;
        }

        DiagnosticEntry entry;
        entry.source = *src;
        entry.severity = *sev;
        entry.code = UnescapeField(fields[2]);
        entry.title = UnescapeField(fields[3]);
        entry.detail = UnescapeField(fields[4]);
        entry.location = UnescapeField(fields[5]);
        entry.target = *target;
        entries.push_back(std::move(entry));
    }

    return entries;
}

std::string SerializeFocusTargetPayload(const FocusTarget& target)
{
    std::string out = "LIXTEEN_FOCUS_V1\n";
    AppendFocusTargetFields(out, target);
    out.push_back('\n');
    return out;
}

std::optional<FocusTarget> DeserializeFocusTargetPayload(std::string_view payload)
{
    constexpr std::string_view header = "LIXTEEN_FOCUS_V1\n";
    if (!payload.starts_with(header))
    {
        return std::nullopt;
    }

    std::string_view line = payload.substr(header.size());
    if (const std::size_t eol = line.find('\n'); eol != std::string_view::npos)
    {
        line = line.substr(0, eol);
    }

    const auto fields = SplitTabs(line);
    if (fields.size() != 7)
    {
        return std::nullopt;
    }
    return ParseFocusTargetFields(fields, 0);
}

}  // namespace lixteen::workbench
