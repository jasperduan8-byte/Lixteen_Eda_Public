#include "lixteen/ai/prompt_merge.h"

#include "lixteen/agent/mcp_prompt_catalog.h"
#include "lixteen/ai/review_prompt_catalog.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>
#include <unordered_set>

namespace lixteen::ai
{
namespace
{

using lixteen::util::PathFromUtf8;
using lixteen::util::PathToUtf8;
using lixteen::util::ToLowerAscii;
using lixteen::util::TrimAscii;

struct CanonicalPromptDesc
{
    const char* rel_path;
    const char* display_title;
    const char* review_builtin_key;  ///< Only used for PromptSuiteKind::Review
};

static constexpr CanonicalPromptDesc kReviewCanonical[] = {
    {"00_core_discipline.md", "00 · 审查总纲与实证 SOP", "core"},
    {"10_schematic_checklist.md", "10 · 原理图深度审查清单", "schematic"},
    {"15_reference_and_datasheet_audit.md", "15 · 参考目录与原厂手册 6 维核对", "reference"},
    {"20_pcb_checklist.md", "20 · PCB 布局布线与 DFM 清单", "pcb"},
    {"30_cross_domain_and_output.md", "30 · 跨领域一致性与报告契约", "output_and_parity"},
    {"manifest.json", "清单 · manifest.json 版本配置", "manifest"},
};

static constexpr CanonicalPromptDesc kMcpCanonical[] = {
    {"rules/00_core_control_rules.md", "规则 00 · MCP 直操核心红线", ""},
    {"rules/10_intent_routing.md", "规则 10 · 意图三分流路由", ""},
    {"rules/20_codex_delta.md", "规则 20 · Codex 扩展指引", ""},
    {"skill/SKILL.md", "入口 · SKILL.md 工作流总览", ""},
    {"skill/references/10_schematic_design_standards.md", "参考 10 · 原理图可读性与三概览页", ""},
    {"skill/references/20_library_and_footprint_guard.md", "参考 20 · 封装安全红线（防 BGA→QFN）", ""},
    {"skill/references/30_pcb_layout_and_routing.md", "参考 30 · PCB 分区布局布线规范", ""},
    {"skill/references/40_design_review_and_reference.md", "参考 40 · 审图与原厂资料核对", ""},
    {"manifest.json", "清单 · manifest.json 模板装配", ""},
};

std::vector<std::string> SplitLines(std::string_view text)
{
    std::vector<std::string> lines;
    if (text.empty())
    {
        return lines;
    }
    std::size_t pos = 0;
    while (pos < text.size())
    {
        const std::size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos)
        {
            lines.emplace_back(text.substr(pos));
            break;
        }
        lines.emplace_back(text.substr(pos, nl - pos));
        pos = nl + 1;
    }
    return lines;
}

std::string JoinLines(const std::vector<std::string>& lines, bool trailing_newline)
{
    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        out += lines[i];
        if (i + 1 < lines.size() || trailing_newline)
        {
            out.push_back('\n');
        }
    }
    return out;
}

struct LineChangeSpan
{
    std::size_t              b0 = 0;
    std::size_t              b1 = 0;  ///< [b0, b1) in base lines; b0 == b1 means pure insertion before b0
    std::vector<std::string> replacement;
};

// Computes line-level LCS anchors between base and target, returning minimal change spans on base.
std::vector<LineChangeSpan> ComputeDiffSpans(
    const std::vector<std::string>& base,
    const std::vector<std::string>& target)
{
    const std::size_t m = base.size();
    const std::size_t n = target.size();

    // Trim common prefix & suffix to keep DP matrix tiny and fast.
    std::size_t pref = 0;
    while (pref < m && pref < n && base[pref] == target[pref])
    {
        ++pref;
    }
    std::size_t suff = 0;
    while (suff < (m - pref) && suff < (n - pref) &&
           base[m - 1 - suff] == target[n - 1 - suff])
    {
        ++suff;
    }

    const std::size_t bm = m - pref - suff;
    const std::size_t tn = n - pref - suff;

    std::vector<LineChangeSpan> spans;
    if (bm == 0 && tn == 0)
    {
        return spans;
    }

    // Safety cap on DP memory (4M cells = ~16MB uint32_t; typical prompt files are < 300 lines -> < 360KB).
    if (bm == 0 || tn == 0 || bm * tn > 4000000ULL)
    {
        LineChangeSpan sp;
        sp.b0 = pref;
        sp.b1 = m - suff;
        sp.replacement.assign(target.begin() + static_cast<std::ptrdiff_t>(pref),
                              target.begin() + static_cast<std::ptrdiff_t>(n - suff));
        spans.push_back(std::move(sp));
        return spans;
    }

    const std::size_t          cols = tn + 1;
    std::vector<std::uint32_t> dp((bm + 1) * cols, 0);
    for (std::size_t i = bm; i-- > 0;)
    {
        for (std::size_t j = tn; j-- > 0;)
        {
            if (base[pref + i] == target[pref + j])
            {
                dp[i * cols + j] = dp[(i + 1) * cols + (j + 1)] + 1;
            }
            else
            {
                const std::uint32_t down  = dp[(i + 1) * cols + j];
                const std::uint32_t right = dp[i * cols + (j + 1)];
                dp[i * cols + j]          = (down >= right) ? down : right;
            }
        }
    }

    // Backtrack LCS anchors inside [pref .. m-suff).
    std::vector<std::pair<std::size_t, std::size_t>> anchors;
    std::size_t                                      i = 0;
    std::size_t                                      j = 0;
    while (i < bm && j < tn)
    {
        if (base[pref + i] == target[pref + j])
        {
            anchors.emplace_back(pref + i, pref + j);
            ++i;
            ++j;
        }
        else if (dp[(i + 1) * cols + j] >= dp[i * cols + (j + 1)])
        {
            ++i;
        }
        else
        {
            ++j;
        }
    }
    anchors.emplace_back(m - suff, n - suff);

    std::size_t curB = pref;
    std::size_t curT = pref;
    for (const auto& [ab, at] : anchors)
    {
        if (curB < ab || curT < at)
        {
            LineChangeSpan sp;
            sp.b0 = curB;
            sp.b1 = ab;
            sp.replacement.assign(target.begin() + static_cast<std::ptrdiff_t>(curT),
                                  target.begin() + static_cast<std::ptrdiff_t>(at));
            spans.push_back(std::move(sp));
        }
        curB = ab + 1;
        curT = at + 1;
    }
    return spans;
}

bool SpansConflict(const LineChangeSpan& a, const LineChangeSpan& c)
{
    const bool aIns = (a.b0 == a.b1);
    const bool cIns = (c.b0 == c.b1);
    if (aIns && cIns)
    {
        return a.b0 == c.b0;
    }
    if (aIns)
    {
        return c.b0 < a.b0 && a.b0 < c.b1;
    }
    if (cIns)
    {
        return a.b0 < c.b0 && c.b0 < a.b1;
    }
    return a.b0 < c.b1 && c.b0 < a.b1;
}

void AppendSmartCombinedLines(
    const std::vector<std::string>& base_slice,
    const std::vector<std::string>& local_slice,
    const std::vector<std::string>& incoming_slice,
    std::vector<std::string>&       out_lines)
{
    std::unordered_set<std::string> baseNorm;
    std::unordered_set<std::string> localNorm;
    for (const auto& l : base_slice)
    {
        const std::string t = TrimAscii(l);
        if (!t.empty()) baseNorm.insert(t);
    }
    for (const auto& l : local_slice)
    {
        out_lines.push_back(l);
        const std::string t = TrimAscii(l);
        if (!t.empty()) localNorm.insert(t);
    }
    for (const auto& l : incoming_slice)
    {
        const std::string t = TrimAscii(l);
        if (t.empty())
        {
            continue;
        }
        if (baseNorm.find(t) == baseNorm.end() && localNorm.find(t) == localNorm.end())
        {
            out_lines.push_back(l);
            localNorm.insert(t);
        }
    }
}

std::string ReadUtf8Raw(const std::filesystem::path& p, bool* exists_out = nullptr)
{
    std::error_code ec;
    if (p.empty() || !std::filesystem::is_regular_file(p, ec))
    {
        if (exists_out) *exists_out = false;
        return {};
    }
    if (exists_out) *exists_out = true;
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs.is_open())
    {
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return NormalizePromptText(oss.str());
}

bool WriteUtf8Atomic(const std::filesystem::path& p, std::string_view content, std::string* err_out = nullptr)
{
    std::error_code ec;
    if (p.has_parent_path())
    {
        std::filesystem::create_directories(p.parent_path(), ec);
        if (ec)
        {
            if (err_out) *err_out = "无法创建目录: " + PathToUtf8(p.parent_path()) + " (" + ec.message() + ")";
            return false;
        }
    }
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open())
    {
        if (err_out) *err_out = "无法写入文件: " + PathToUtf8(p);
        return false;
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    ofs.flush();
    if (!ofs.good())
    {
        if (err_out) *err_out = "写入文件失败: " + PathToUtf8(p);
        return false;
    }
    return true;
}

bool IsSafeRelPath(std::string_view raw, std::string& norm_out)
{
    norm_out.clear();
    std::string s = TrimAscii(raw);
    if (s.empty()) return false;
    std::replace(s.begin(), s.end(), '\\', '/');
    if (s.front() == '/' || s.find(':') != std::string::npos) return false;
    std::vector<std::string> parts;
    std::size_t              pos = 0;
    while (pos <= s.size())
    {
        const std::size_t slash = s.find('/', pos);
        const std::string seg =
            (slash == std::string::npos) ? s.substr(pos) : s.substr(pos, slash - pos);
        if (seg == ".." || seg == ".base")
        {
            return false;
        }
        if (!seg.empty() && seg != ".")
        {
            parts.push_back(seg);
        }
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    if (parts.empty()) return false;
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (i > 0) norm_out.push_back('/');
        norm_out += parts[i];
    }
    return true;
}

std::string SanitizeModuleStem(std::string_view hint)
{
    std::string s = TrimAscii(hint);
    if (s.size() >= 3 && ToLowerAscii(s.substr(s.size() - 3)) == ".md")
    {
        s.resize(s.size() - 3);
    }
    std::string out;
    for (unsigned char ch : s)
    {
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch >= 0x80)
        {
            out.push_back(static_cast<char>(ch));
        }
        else if (ch == ' ')
        {
            out.push_back('_');
        }
    }
    if (out.empty())
    {
        out = "custom_rule";
    }
    return out;
}

}  // namespace

std::string NormalizePromptText(std::string_view raw)
{
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB &&
        static_cast<unsigned char>(raw[2]) == 0xBF)
    {
        raw.remove_prefix(3);
    }
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i)
    {
        if (raw[i] == '\r')
        {
            if (i + 1 < raw.size() && raw[i + 1] == '\n')
            {
                continue;
            }
            out.push_back('\n');
        }
        else
        {
            out.push_back(raw[i]);
        }
    }
    return out;
}

ThreeWayMergeResult ThreeWayMergeText(
    std::string_view base_raw,
    std::string_view local_raw,
    std::string_view incoming_raw)
{
    const std::string base     = NormalizePromptText(base_raw);
    const std::string local    = NormalizePromptText(local_raw);
    const std::string incoming = NormalizePromptText(incoming_raw);

    ThreeWayMergeResult res;
    if (local == incoming)
    {
        res.outcome             = MergeOutcome::AlreadySynced;
        res.merged_text         = local;
        res.smart_combined_text = local;
        return res;
    }
    if (local == base)
    {
        res.outcome             = MergeOutcome::FastForward;
        res.incoming_hunks      = 1;
        res.merged_text         = incoming;
        res.smart_combined_text = incoming;
        return res;
    }
    if (incoming == base)
    {
        res.outcome             = MergeOutcome::KeptLocal;
        res.local_hunks         = 1;
        res.merged_text         = local;
        res.smart_combined_text = local;
        return res;
    }

    const bool trailingNl = (!local.empty() && local.back() == '\n') ||
                            (!incoming.empty() && incoming.back() == '\n');
    const auto baseLines     = SplitLines(base);
    const auto localLines    = SplitLines(local);
    const auto incomingLines = SplitLines(incoming);

    const auto localSpans    = ComputeDiffSpans(baseLines, localLines);
    const auto incomingSpans = ComputeDiffSpans(baseLines, incomingLines);

    std::vector<std::string> mergedLines;
    std::vector<std::string> smartLines;

    std::size_t bPos = 0;
    std::size_t li   = 0;
    std::size_t ri   = 0;

    auto emitBaseUntil = [&](std::size_t targetB) {
        while (bPos < targetB && bPos < baseLines.size())
        {
            mergedLines.push_back(baseLines[bPos]);
            smartLines.push_back(baseLines[bPos]);
            ++bPos;
        }
    };

    while (li < localSpans.size() || ri < incomingSpans.size())
    {
        const bool hasL = (li < localSpans.size());
        const bool hasR = (ri < incomingSpans.size());

        if (hasL && hasR && SpansConflict(localSpans[li], incomingSpans[ri]))
        {
            // Expand cluster of mutually overlapping spans from both sides.
            std::size_t clB0 = std::min(localSpans[li].b0, incomingSpans[ri].b0);
            std::size_t clB1 = std::max(localSpans[li].b1, incomingSpans[ri].b1);
            std::size_t lEnd = li + 1;
            std::size_t rEnd = ri + 1;
            bool        grew = true;
            while (grew)
            {
                grew = false;
                while (lEnd < localSpans.size() &&
                       (localSpans[lEnd].b0 < clB1 ||
                        (localSpans[lEnd].b0 == clB1 && localSpans[lEnd].b0 == localSpans[lEnd].b1 && clB0 == clB1)))
                {
                    clB1 = std::max(clB1, localSpans[lEnd].b1);
                    ++lEnd;
                    grew = true;
                }
                while (rEnd < incomingSpans.size() &&
                       (incomingSpans[rEnd].b0 < clB1 ||
                        (incomingSpans[rEnd].b0 == clB1 && incomingSpans[rEnd].b0 == incomingSpans[rEnd].b1 && clB0 == clB1)))
                {
                    clB1 = std::max(clB1, incomingSpans[rEnd].b1);
                    ++rEnd;
                    grew = true;
                }
            }

            emitBaseUntil(clB0);

            auto materializeCluster = [&](const std::vector<LineChangeSpan>& spans,
                                          std::size_t                        fromIdx,
                                          std::size_t                        toIdx) {
                std::vector<std::string> chunk;
                std::size_t              cur = clB0;
                for (std::size_t k = fromIdx; k < toIdx; ++k)
                {
                    while (cur < spans[k].b0 && cur < baseLines.size())
                    {
                        chunk.push_back(baseLines[cur++]);
                    }
                    chunk.insert(chunk.end(), spans[k].replacement.begin(), spans[k].replacement.end());
                    cur = spans[k].b1;
                }
                while (cur < clB1 && cur < baseLines.size())
                {
                    chunk.push_back(baseLines[cur++]);
                }
                return chunk;
            };

            const auto lChunk = materializeCluster(localSpans, li, lEnd);
            const auto rChunk = materializeCluster(incomingSpans, ri, rEnd);
            std::vector<std::string> bChunk;
            for (std::size_t k = clB0; k < clB1 && k < baseLines.size(); ++k)
            {
                bChunk.push_back(baseLines[k]);
            }

            if (lChunk == rChunk)
            {
                mergedLines.insert(mergedLines.end(), lChunk.begin(), lChunk.end());
                smartLines.insert(smartLines.end(), lChunk.begin(), lChunk.end());
                ++res.local_hunks;
                ++res.incoming_hunks;
            }
            else
            {
                ++res.conflict_count;
                MergeConflictHunk hunk;
                hunk.base_start_line = static_cast<int>(clB0) + 1;
                hunk.base_text       = JoinLines(bChunk, false);
                hunk.local_text      = JoinLines(lChunk, false);
                hunk.incoming_text   = JoinLines(rChunk, false);
                res.conflicts.push_back(std::move(hunk));

                mergedLines.push_back("<<<<<<< 我的自定义版本 (Local)");
                mergedLines.insert(mergedLines.end(), lChunk.begin(), lChunk.end());
                mergedLines.push_back("=======");
                mergedLines.insert(mergedLines.end(), rChunk.begin(), rChunk.end());
                mergedLines.push_back(">>>>>>> 官方新版 (Official)");

                AppendSmartCombinedLines(bChunk, lChunk, rChunk, smartLines);
            }

            bPos = clB1;
            li   = lEnd;
            ri   = rEnd;
            continue;
        }

        // Non-conflicting span: pick whichever starts earlier in base (pure insertion at b0 goes before replacement starting at b0).
        bool pickLeft = false;
        if (hasL && !hasR)
        {
            pickLeft = true;
        }
        else if (hasL && hasR)
        {
            const auto& ls = localSpans[li];
            const auto& rs = incomingSpans[ri];
            if (ls.b0 != rs.b0)
            {
                pickLeft = (ls.b0 < rs.b0);
            }
            else
            {
                pickLeft = (ls.b0 == ls.b1);
            }
        }

        if (pickLeft)
        {
            const auto& ls = localSpans[li++];
            emitBaseUntil(ls.b0);
            mergedLines.insert(mergedLines.end(), ls.replacement.begin(), ls.replacement.end());
            smartLines.insert(smartLines.end(), ls.replacement.begin(), ls.replacement.end());
            bPos = ls.b1;
            ++res.local_hunks;
        }
        else
        {
            const auto& rs = incomingSpans[ri++];
            emitBaseUntil(rs.b0);
            mergedLines.insert(mergedLines.end(), rs.replacement.begin(), rs.replacement.end());
            smartLines.insert(smartLines.end(), rs.replacement.begin(), rs.replacement.end());
            bPos = rs.b1;
            ++res.incoming_hunks;
        }
    }

    emitBaseUntil(baseLines.size());

    res.merged_text         = JoinLines(mergedLines, trailingNl);
    res.smart_combined_text = JoinLines(smartLines, trailingNl);
    res.outcome             = (res.conflict_count > 0) ? MergeOutcome::Conflict : MergeOutcome::AutoMerged;
    return res;
}

std::string LoadOfficialPromptContent(PromptSuiteKind suite, std::string_view rel_path)
{
    std::string norm;
    if (!IsSafeRelPath(rel_path, norm))
    {
        return {};
    }

    if (suite == PromptSuiteKind::Review)
    {
        const auto bundledDir = ResolveBundledReviewPromptDir();
        if (!bundledDir.empty())
        {
            bool exists = false;
            const std::string txt = ReadUtf8Raw(bundledDir / PathFromUtf8(norm), &exists);
            if (exists && !txt.empty())
            {
                return txt;
            }
        }
        for (const auto& c : kReviewCanonical)
        {
            if (norm == c.rel_path)
            {
                return NormalizePromptText(BuiltinReviewPromptContent(c.review_builtin_key));
            }
        }
        return {};
    }

    const auto bundledDir = lixteen::agent::ResolveBundledMcpPromptDir();
    if (!bundledDir.empty())
    {
        bool exists = false;
        const std::string txt = ReadUtf8Raw(bundledDir / PathFromUtf8(norm), &exists);
        if (exists && !txt.empty())
        {
            return txt;
        }
    }
    return NormalizePromptText(lixteen::agent::BuiltinMcpPromptContent(norm));
}

bool SyncAndListPromptSuite(
    PromptSuiteKind               suite,
    const std::filesystem::path&  user_dir,
    std::vector<PromptFileEntry>& out_entries,
    PromptSyncSummary*            out_summary,
    std::string*                  err_out)
{
    out_entries.clear();
    PromptSyncSummary summary;

    if (user_dir.empty())
    {
        if (err_out) *err_out = "目标提示词目录为空";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(user_dir, ec);
    if (ec)
    {
        if (err_out) *err_out = "无法创建目录: " + PathToUtf8(user_dir) + " (" + ec.message() + ")";
        return false;
    }

    const std::filesystem::path baseDir = user_dir / ".base";
    std::set<std::string>       canonicalPaths;

    auto processCanonical = [&](const CanonicalPromptDesc& desc) -> bool {
        const std::string           rel(desc.rel_path);
        const std::filesystem::path dst      = user_dir / PathFromUtf8(rel);
        const std::filesystem::path basePath = baseDir / PathFromUtf8(rel);
        const std::string           official = LoadOfficialPromptContent(suite, rel);
        canonicalPaths.insert(ToLowerAscii(rel));

        bool              localExists = false;
        const std::string local       = ReadUtf8Raw(dst, &localExists);
        bool              baseExists  = false;
        const std::string base        = ReadUtf8Raw(basePath, &baseExists);

        PromptFileEntry entry;
        entry.rel_path         = rel;
        entry.display_title    = desc.display_title;
        entry.user_file_path   = dst;
        entry.official_content = official;
        entry.base_content     = base;
        entry.is_canonical     = true;

        if (!localExists)
        {
            if (!WriteUtf8Atomic(dst, official, err_out))
            {
                return false;
            }
            (void)WriteUtf8Atomic(basePath, official);
            entry.local_content = official;
            entry.base_content  = official;
            entry.status        = PromptFileStatus::OfficialSynced;
            ++summary.seeded_count;
            out_entries.push_back(std::move(entry));
            return true;
        }

        if (local == official)
        {
            if (!baseExists || base != official)
            {
                (void)WriteUtf8Atomic(basePath, official);
            }
            entry.local_content = local;
            entry.base_content  = official;
            entry.status        = PromptFileStatus::OfficialSynced;
            out_entries.push_back(std::move(entry));
            return true;
        }

        if (!baseExists)
        {
            // Legacy user customization before `.base/` existed: never overwrite!
            // Compute a diff against empty base or mark PendingConflict if official differs significantly.
            entry.local_content             = local;
            entry.merge_result              = ThreeWayMergeText("", local, official);
            entry.merge_result.outcome      = MergeOutcome::Conflict;
            entry.merge_result.conflict_count = std::max(1, entry.merge_result.conflict_count);
            if (entry.merge_result.conflicts.empty())
            {
                MergeConflictHunk h;
                h.base_start_line = 1;
                h.local_text      = local;
                h.incoming_text   = official;
                entry.merge_result.conflicts.push_back(std::move(h));
            }
            entry.status = PromptFileStatus::PendingConflict;
            ++summary.conflict_count;
            out_entries.push_back(std::move(entry));
            return true;
        }

        const auto merged = ThreeWayMergeText(base, local, official);
        entry.merge_result = merged;

        if (merged.outcome == MergeOutcome::FastForward)
        {
            if (!WriteUtf8Atomic(dst, merged.merged_text, err_out))
            {
                return false;
            }
            (void)WriteUtf8Atomic(basePath, official);
            entry.local_content = merged.merged_text;
            entry.base_content  = official;
            entry.status        = PromptFileStatus::OfficialSynced;
            ++summary.fast_forward_count;
        }
        else if (merged.outcome == MergeOutcome::KeptLocal)
        {
            entry.local_content = local;
            entry.status        = PromptFileStatus::Customized;
            ++summary.kept_local_count;
        }
        else if (merged.outcome == MergeOutcome::AutoMerged)
        {
            if (!WriteUtf8Atomic(dst, merged.merged_text, err_out))
            {
                return false;
            }
            (void)WriteUtf8Atomic(basePath, official);
            entry.local_content = merged.merged_text;
            entry.base_content  = official;
            entry.status        = PromptFileStatus::AutoMerged;
            ++summary.auto_merged_count;
        }
        else if (merged.outcome == MergeOutcome::AlreadySynced)
        {
            (void)WriteUtf8Atomic(basePath, official);
            entry.local_content = local;
            entry.base_content  = official;
            entry.status        = PromptFileStatus::OfficialSynced;
        }
        else
        {
            // Conflict: NEVER overwrite user's file on disk. Present visual resolution in Prompt Studio.
            entry.local_content = local;
            entry.status        = PromptFileStatus::PendingConflict;
            ++summary.conflict_count;
        }
        out_entries.push_back(std::move(entry));
        return true;
    };

    if (suite == PromptSuiteKind::Review)
    {
        for (const auto& c : kReviewCanonical)
        {
            if (!processCanonical(c)) return false;
        }
        // Discover extra user-added *.md files directly under user_dir
        std::vector<std::filesystem::path> extras;
        for (const auto& de : std::filesystem::directory_iterator(user_dir, ec))
        {
            if (ec || !de.is_regular_file(ec)) continue;
            const std::string ext = ToLowerAscii(PathToUtf8(de.path().extension()));
            if (ext != ".md") continue;
            const std::string fname = PathToUtf8(de.path().filename());
            if (canonicalPaths.find(ToLowerAscii(fname)) == canonicalPaths.end())
            {
                extras.push_back(de.path());
            }
        }
        std::sort(extras.begin(), extras.end());
        for (const auto& p : extras)
        {
            const std::string fname = PathToUtf8(p.filename());
            PromptFileEntry   e;
            e.rel_path       = fname;
            e.display_title  = "扩展 · " + PathToUtf8(p.stem());
            e.user_file_path = p;
            e.local_content  = ReadUtf8Raw(p);
            e.status         = PromptFileStatus::UserAdded;
            e.is_canonical   = false;
            ++summary.user_added_count;
            out_entries.push_back(std::move(e));
        }
    }
    else
    {
        for (const auto& c : kMcpCanonical)
        {
            if (!processCanonical(c)) return false;
        }
        // Discover extra user-added *.md files under skill/references/ and rules/
        auto scanSubdir = [&](const std::string& subRel) {
            const std::filesystem::path subDir = user_dir / PathFromUtf8(subRel);
            if (!std::filesystem::is_directory(subDir, ec)) return;
            std::vector<std::filesystem::path> extras;
            for (const auto& de : std::filesystem::directory_iterator(subDir, ec))
            {
                if (ec || !de.is_regular_file(ec)) continue;
                if (ToLowerAscii(PathToUtf8(de.path().extension())) != ".md") continue;
                const std::string rel = subRel + "/" + PathToUtf8(de.path().filename());
                if (canonicalPaths.find(ToLowerAscii(rel)) == canonicalPaths.end())
                {
                    extras.push_back(de.path());
                }
            }
            std::sort(extras.begin(), extras.end());
            for (const auto& p : extras)
            {
                const std::string rel = subRel + "/" + PathToUtf8(p.filename());
                PromptFileEntry   e;
                e.rel_path       = rel;
                e.display_title  = "扩展 · " + PathToUtf8(p.stem());
                e.user_file_path = p;
                e.local_content  = ReadUtf8Raw(p);
                e.status         = PromptFileStatus::UserAdded;
                e.is_canonical   = false;
                ++summary.user_added_count;
                out_entries.push_back(std::move(e));
            }
        };
        scanSubdir("rules");
        scanSubdir("skill/references");
    }

    if (out_summary)
    {
        *out_summary = summary;
    }
    return true;
}

bool SavePromptFileContent(
    PromptSuiteKind              suite,
    const std::filesystem::path& user_dir,
    std::string_view             rel_path,
    std::string_view             new_content,
    bool                         update_base_to_official,
    std::string*                 err_out)
{
    std::string norm;
    if (user_dir.empty() || !IsSafeRelPath(rel_path, norm))
    {
        if (err_out) *err_out = "无效的提示词路径";
        return false;
    }
    const std::string normalized = NormalizePromptText(new_content);
    if (!WriteUtf8Atomic(user_dir / PathFromUtf8(norm), normalized, err_out))
    {
        return false;
    }
    if (update_base_to_official)
    {
        const std::string official = LoadOfficialPromptContent(suite, norm);
        if (!official.empty())
        {
            (void)WriteUtf8Atomic(user_dir / ".base" / PathFromUtf8(norm), official);
        }
    }
    return true;
}

bool RestorePromptFileToOfficial(
    PromptSuiteKind              suite,
    const std::filesystem::path& user_dir,
    std::string_view             rel_path,
    std::string*                 err_out)
{
    std::string norm;
    if (user_dir.empty() || !IsSafeRelPath(rel_path, norm))
    {
        if (err_out) *err_out = "无效的提示词路径";
        return false;
    }
    const std::string official = LoadOfficialPromptContent(suite, norm);
    if (official.empty())
    {
        if (err_out) *err_out = "该自定义模块没有官方基线版本";
        return false;
    }
    if (!WriteUtf8Atomic(user_dir / PathFromUtf8(norm), official, err_out))
    {
        return false;
    }
    (void)WriteUtf8Atomic(user_dir / ".base" / PathFromUtf8(norm), official);
    return true;
}

bool CreateCustomPromptModule(
    PromptSuiteKind              suite,
    const std::filesystem::path& user_dir,
    std::string_view             filename_hint,
    std::string_view             initial_content,
    std::string*                 out_rel_path,
    std::string*                 err_out)
{
    if (user_dir.empty())
    {
        if (err_out) *err_out = "目标提示词目录为空";
        return false;
    }
    const std::string stem   = SanitizeModuleStem(filename_hint);
    const std::string prefix = (suite == PromptSuiteKind::Mcp) ? "skill/references/" : "";

    std::error_code ec;
    std::string     rel = prefix + stem + ".md";
    for (int suffix = 2; std::filesystem::exists(user_dir / PathFromUtf8(rel), ec); ++suffix)
    {
        rel = prefix + stem + "_" + std::to_string(suffix) + ".md";
    }

    const std::string body =
        !TrimAscii(initial_content).empty()
            ? NormalizePromptText(initial_content)
            : ("# " + stem + "\n\n- 在此编写您的公司或项目专属硬件设计/审查规则...\n");

    if (!WriteUtf8Atomic(user_dir / PathFromUtf8(rel), body, err_out))
    {
        return false;
    }
    if (out_rel_path)
    {
        *out_rel_path = rel;
    }
    return true;
}

}  // namespace lixteen::ai
