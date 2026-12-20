#include "lixteen/agent/agent_interaction.h"
#include "lixteen/util/str.h"

#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif

#include <algorithm>
#include <cctype>
#include <sstream>

namespace lixteen::agent
{

namespace
{

std::string TrimUtf8(std::string_view aText)
{
    return lixteen::util::TrimAscii(aText);
}

bool ContainsAny(std::string_view aHay, std::initializer_list<const char*> aNeedles)
{
    for (const char* n : aNeedles)
    {
        if (aHay.find(n) != std::string_view::npos)
        {
            return true;
        }
    }
    return false;
}

std::string StripMarkdownInline(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size());
    for (size_t i = 0; i < aText.size(); ++i)
    {
        if (i + 1 < aText.size() && aText[i] == '*' && aText[i + 1] == '*')
        {
            ++i;
            continue;
        }
        if (aText[i] == '`')
        {
            continue;
        }
        out.push_back(aText[i]);
    }
    return TrimUtf8(out);
}

std::string TruncateUtf8Chars(std::string_view aText, size_t aMaxCodepoints)
{
    size_t count = 0;
    size_t i     = 0;
    while (i < aText.size() && count < aMaxCodepoints)
    {
        const unsigned char c = static_cast<unsigned char>(aText[i]);
        size_t              step = 1;
        if ((c & 0xE0) == 0xC0) step = 2;
        else if ((c & 0xF0) == 0xE0) step = 3;
        else if ((c & 0xF8) == 0xF0) step = 4;
        if (i + step > aText.size())
        {
            break;
        }
        i += step;
        ++count;
    }
    if (i >= aText.size())
    {
        return std::string(aText);
    }
    return std::string(aText.substr(0, i)) + "…";
}

bool EndsWithQuestionMark(std::string_view aLine)
{
    const std::string t = TrimUtf8(aLine);
    if (t.empty())
    {
        return false;
    }
    if (t.back() == '?')
    {
        return true;
    }
    constexpr std::string_view kCnQ = "？";
    return t.size() >= kCnQ.size() && t.compare(t.size() - kCnQ.size(), kCnQ.size(), kCnQ) == 0;
}

std::string StripTrailingQuestionPunct(std::string aText)
{
    aText = TrimUtf8(aText);
    while (!aText.empty())
    {
        if (aText.back() == '?' || aText.back() == ':' || aText.back() == ';')
        {
            aText.pop_back();
            aText = TrimUtf8(aText);
            continue;
        }
        auto stripEnd = [&](std::string_view suf) -> bool
        {
            if (aText.size() >= suf.size() &&
                aText.compare(aText.size() - suf.size(), suf.size(), suf) == 0)
            {
                aText.resize(aText.size() - suf.size());
                aText = TrimUtf8(aText);
                return true;
            }
            return false;
        };
        if (stripEnd("？") || stripEnd("：") || stripEnd("。") || stripEnd("；"))
        {
            continue;
        }
        break;
    }
    return aText;
}

std::string StripLeadingVerb(std::string aText)
{
    aText = TrimUtf8(aText);
    static const char* kPrefixes[] = {
        "请确认是否采用", "请确认选用", "确认选用", "确认采用", "确认使用",
        "是否选用", "是否采用", "是否使用", "默认选用", "默认采用",
        "建议采用", "建议选用", "优先选用", "采用", "选用", "使用",
    };
    for (const char* p : kPrefixes)
    {
        const std::string_view pv(p);
        if (aText.size() > pv.size() && aText.compare(0, pv.size(), pv) == 0)
        {
            aText = TrimUtf8(aText.substr(pv.size()));
            break;
        }
    }
    return aText;
}

bool SplitTitleAndBody(std::string_view aCleanLine, std::string& aOutTitle, std::string& aOutBody)
{
    // Prefer Chinese colon "：" or ASCII ": "
    size_t posCn = aCleanLine.find("：");
    size_t posEn = aCleanLine.find(": ");
    size_t sep   = std::string_view::npos;
    size_t sepLen = 0;

    if (posCn != std::string_view::npos && (posEn == std::string_view::npos || posCn < posEn))
    {
        sep    = posCn;
        sepLen = 3; // UTF-8 length of "："
    }
    else if (posEn != std::string_view::npos)
    {
        sep    = posEn;
        sepLen = 2;
    }

    if (sep == std::string_view::npos || sep == 0 || sep > 140)
    {
        return false;
    }

    aOutTitle = StripTrailingQuestionPunct(StripMarkdownInline(aCleanLine.substr(0, sep)));
    aOutBody  = TrimUtf8(aCleanLine.substr(sep + sepLen));
    return !aOutTitle.empty();
}

bool TryParseStructuredChoicesBlock(std::string_view aReply, ParsedAgentChoices& aOut)
{
    static const char* kTags[] = {"```lixteen-choices", "```lixteen_choices"};
    size_t             start   = std::string_view::npos;
    size_t             tagLen  = 0;

    for (const char* tag : kTags)
    {
        const size_t pos = aReply.rfind(tag);
        if (pos != std::string_view::npos)
        {
            start  = pos;
            tagLen = std::char_traits<char>::length(tag);
            break;
        }
    }
    if (start == std::string_view::npos)
    {
        return false;
    }

    const size_t nl = aReply.find('\n', start + tagLen);
    if (nl == std::string_view::npos)
    {
        return false;
    }
    const size_t endFence = aReply.find("```", nl + 1);
    if (endFence == std::string_view::npos)
    {
        return false;
    }

    const std::string jsonBody(aReply.substr(nl + 1, endFence - nl - 1));
    const nlohmann::json j = nlohmann::json::parse(jsonBody, nullptr, false);
    if (j.is_discarded() || (!j.is_object() && !j.is_array()))
    {
        return false;
    }

    const nlohmann::json* qArr = nullptr;
    if (j.is_object())
    {
        aOut.summary_title = j.value("title", std::string());
        if (j.contains("questions") && j["questions"].is_array())
        {
            qArr = &j["questions"];
        }
    }
    else if (j.is_array())
    {
        qArr = &j;
    }

    if (!qArr || qArr->empty())
    {
        return false;
    }

    int qIdx = 0;
    for (const auto& qObj : *qArr)
    {
        if (!qObj.is_object() || !qObj.contains("options") || !qObj["options"].is_array())
        {
            continue;
        }
        ChoiceQuestionGroup grp;
        grp.id           = qObj.value("id", "q" + std::to_string(++qIdx));
        grp.title        = TrimUtf8(qObj.value("title", qObj.value("question", std::string())));
        grp.multi_select = qObj.value("multi_select", false);
        if (grp.title.empty())
        {
            grp.title = "选项 " + std::to_string(qIdx);
        }

        bool anyRec = false;
        for (const auto& oVal : qObj["options"])
        {
            ChoiceOptionItem opt;
            if (oVal.is_string())
            {
                opt.label = TrimUtf8(oVal.get<std::string>());
                opt.value = opt.label;
            }
            else if (oVal.is_object())
            {
                opt.label       = TrimUtf8(oVal.value("label", oVal.value("text", std::string())));
                opt.detail      = TrimUtf8(oVal.value("detail", oVal.value("description", std::string())));
                opt.value       = TrimUtf8(oVal.value("value", opt.label));
                opt.recommended = oVal.value("recommended", false);
            }
            if (opt.label.empty())
            {
                continue;
            }
            if (!opt.recommended && ContainsAny(opt.label, {"推荐", "(Recommended)", "（推荐）", "默认推荐"}))
            {
                opt.recommended = true;
            }
            anyRec = anyRec || opt.recommended;
            grp.options.push_back(std::move(opt));
        }

        if (grp.options.size() >= 2)
        {
            if (!anyRec)
            {
                grp.options.front().recommended = true;
            }
            aOut.questions.push_back(std::move(grp));
        }
    }

    if (aOut.questions.empty())
    {
        return false;
    }

    // Strip the fenced block cleanly from cleaned_reply
    std::string before(aReply.substr(0, start));
    std::string after(aReply.substr(endFence + 3));
    before = TrimUtf8(before);
    after  = TrimUtf8(after);
    if (!before.empty() && !after.empty())
    {
        aOut.cleaned_reply = before + "\n\n" + after;
    }
    else
    {
        aOut.cleaned_reply = !before.empty() ? before : after;
    }
    if (aOut.summary_title.empty())
    {
        aOut.summary_title = "请点选确认方案（已预选推荐项）";
    }
    aOut.from_structured_block = true;
    return true;
}

struct MdLine
{
    int         indent = 0;
    bool        is_heading = false;
    bool        is_numbered = false;
    bool        is_bullet = false;
    std::string raw;
    std::string content;
};

std::vector<MdLine> SplitMarkdownLines(std::string_view aText)
{
    std::vector<MdLine> lines;
    size_t              pos = 0;
    while (pos <= aText.size())
    {
        size_t nl = aText.find('\n', pos);
        if (nl == std::string_view::npos)
        {
            nl = aText.size();
        }
        std::string_view sv = aText.substr(pos, nl - pos);
        if (!sv.empty() && sv.back() == '\r')
        {
            sv.remove_suffix(1);
        }

        MdLine ml;
        ml.raw = std::string(sv);
        size_t p = 0;
        while (p < sv.size() && (sv[p] == ' ' || sv[p] == '\t'))
        {
            ml.indent += (sv[p] == '\t') ? 4 : 1;
            ++p;
        }
        std::string_view rest = sv.substr(p);
        if (!rest.empty() && rest.front() == '#')
        {
            ml.is_heading = true;
            size_t h = 0;
            while (h < rest.size() && (rest[h] == '#' || rest[h] == ' '))
            {
                ++h;
            }
            ml.content = TrimUtf8(rest.substr(h));
        }
        else if (rest.size() >= 2 && (rest[0] == '-' || rest[0] == '*') && rest[1] == ' ')
        {
            ml.is_bullet = true;
            ml.content   = TrimUtf8(rest.substr(2));
        }
        else if (rest.size() >= 4 && rest.compare(0, 3, "•") == 0 && rest[3] == ' ')
        {
            ml.is_bullet = true;
            ml.content   = TrimUtf8(rest.substr(4));
        }
        else
        {
            size_t d = 0;
            while (d < rest.size() && std::isdigit(static_cast<unsigned char>(rest[d])))
            {
                ++d;
            }
            if (d > 0 && d + 1 < rest.size() && (rest[d] == '.' || rest[d] == ')') && rest[d + 1] == ' ')
            {
                ml.is_numbered = true;
                ml.content     = TrimUtf8(rest.substr(d + 2));
            }
            else
            {
                ml.content = TrimUtf8(rest);
            }
        }
        lines.push_back(std::move(ml));
        if (nl >= aText.size())
        {
            break;
        }
        pos = nl + 1;
    }
    return lines;
}

bool IsChoicePrefixLine(std::string_view aCleanText)
{
    return ContainsAny(aCleanText, {"路径 1", "路径 2", "路径 3", "路径1", "路径2", "路径3",
                                    "方案 1", "方案 2", "方案 3", "方案1", "方案2", "方案3",
                                    "方案 A", "方案 B", "方案 C", "方案A", "方案B", "方案C",
                                    "选项 1", "选项 2", "选项 A", "选项 B",
                                    "方式 1", "方式 2", "模式 1", "模式 2",
                                    "Path 1", "Path 2", "Option 1", "Option 2",
                                    "Option A", "Option B"});
}

bool TryBuildInlineQuestion(const std::string&   aCleanLine,
                            int&                 aNextId,
                            ChoiceQuestionGroup& aOutGrp)
{
    if (!EndsWithQuestionMark(aCleanLine) &&
        !ContainsAny(aCleanLine, {"还是", "二选一", "三选一", "或指定"}))
    {
        return false;
    }

    std::string title;
    std::string body;
    if (!SplitTitleAndBody(aCleanLine, title, body))
    {
        return false;
    }
    body = StripTrailingQuestionPunct(StripMarkdownInline(body));
    if (body.empty())
    {
        return false;
    }

    aOutGrp       = {};
    aOutGrp.id    = "md_q" + std::to_string(++aNextId);
    aOutGrp.title = TruncateUtf8Chars(title, 26);

    // Pattern 1: "A，还是 B（或指定...）"
    const size_t haishiPos = body.find("还是");
    if (haishiPos != std::string::npos)
    {
        std::string leftPart  = StripLeadingVerb(body.substr(0, haishiPos));
        std::string rightPart = body.substr(haishiPos + std::string("还是").size());

        // Trim trailing comma/punctuation from leftPart
        auto stripTrailComma = [](std::string s) -> std::string
        {
            s = TrimUtf8(s);
            for (const char* p : {"，", ",", "、", "；", ";"})
            {
                const std::string_view pv(p);
                if (s.size() >= pv.size() && s.compare(s.size() - pv.size(), pv.size(), pv) == 0)
                {
                    s.resize(s.size() - pv.size());
                    s = TrimUtf8(s);
                }
            }
            return s;
        };
        leftPart  = stripTrailComma(leftPart);
        rightPart = StripLeadingVerb(rightPart);

        // If rightPart has trailing "或指定..." / "或其它..." / "或其他...", split off a third custom option
        std::string thirdOpt;
        for (const char* sep : {"或指定", "或其他", "或其它", "或者指定", "或者其他"})
        {
            const std::string_view sv(sep);
            const size_t           p = rightPart.find(sv);
            if (p != std::string::npos && p > 2)
            {
                const size_t dropLen = (sv.size() >= 6 && sv.compare(0, 6, "或者") == 0) ? 6 : 3;
                thirdOpt             = TrimUtf8(rightPart.substr(p + dropLen));
                rightPart            = stripTrailComma(rightPart.substr(0, p));
                break;
            }
        }

        if (!leftPart.empty() && !rightPart.empty())
        {
            ChoiceOptionItem opt1;
            opt1.label       = TruncateUtf8Chars(leftPart, 34);
            opt1.detail      = leftPart;
            opt1.value       = leftPart;
            opt1.recommended = true;
            aOutGrp.options.push_back(std::move(opt1));

            ChoiceOptionItem opt2;
            opt2.label       = TruncateUtf8Chars(rightPart, 34);
            opt2.detail      = rightPart;
            opt2.value       = rightPart;
            opt2.recommended = false;
            if (ContainsAny(rightPart, {"推荐", "建议", "优先"}) &&
                !ContainsAny(leftPart, {"推荐", "建议", "优先"}))
            {
                aOutGrp.options[0].recommended = false;
                opt2.recommended               = true;
            }
            aOutGrp.options.push_back(std::move(opt2));

            if (!thirdOpt.empty())
            {
                ChoiceOptionItem opt3;
                opt3.label  = "自定义 / " + TruncateUtf8Chars(thirdOpt, 18);
                opt3.detail = thirdOpt;
                opt3.value  = "需要调整：" + thirdOpt;
                aOutGrp.options.push_back(std::move(opt3));
            }
            return true;
        }
    }

    // Pattern 2: Yes/No confirmation question (e.g. "确认选用 LPDDR4X (...)？")
    if (EndsWithQuestionMark(aCleanLine))
    {
        const std::string proposal = StripLeadingVerb(body);
        if (!proposal.empty())
        {
            ChoiceOptionItem yesOpt;
            yesOpt.label       = "确认：" + TruncateUtf8Chars(proposal, 28);
            yesOpt.detail      = proposal;
            yesOpt.value       = "确认采用 " + proposal;
            yesOpt.recommended = true;

            ChoiceOptionItem noOpt;
            noOpt.label       = "不采用 / 需调整";
            noOpt.detail      = "暂不采用该项默认建议，稍后补充具体要求";
            noOpt.value       = "不采用默认方案，需修改";
            noOpt.recommended = false;

            aOutGrp.options.push_back(std::move(yesOpt));
            aOutGrp.options.push_back(std::move(noOpt));
            return true;
        }
    }

    return false;
}

void TryParseMarkdownFallback(std::string_view aReply, ParsedAgentChoices& aOut)
{
    const auto lines = SplitMarkdownLines(aReply);
    if (lines.empty())
    {
        return;
    }

    // Find the start of the confirmation section (prefer explicit confirmation heading near the end)
    size_t scanStart = lines.size();
    for (size_t i = lines.size(); i-- > 0;)
    {
        const std::string clean = StripMarkdownInline(lines[i].content);
        if (lines[i].is_heading &&
            ContainsAny(clean, {"确认", "选择", "选型", "拍板", "下一步", "推进方式", "方案选择"}))
        {
            scanStart = i;
            aOut.summary_title = StripTrailingQuestionPunct(clean);
            break;
        }
    }

    if (scanStart == lines.size())
    {
        // Search the latter half for an explicit confirmation cue sentence
        const size_t half = lines.size() / 2;
        for (size_t i = half; i < lines.size(); ++i)
        {
            const std::string clean = StripMarkdownInline(lines[i].content);
            if (ContainsAny(clean, {"请确认", "请您确认", "请先确认", "请选择", "请拍板", "二选一", "三选一"}))
            {
                scanStart = i;
                aOut.summary_title = "请点选确认方案（已预选推荐项）";
                break;
            }
        }
    }

    if (scanStart == lines.size())
    {
        return;
    }

    int nextId = 0;
    for (size_t i = scanStart; i < lines.size() && aOut.questions.size() < 6; ++i)
    {
        const auto& ln = lines[i];
        if (ln.content.empty())
        {
            continue;
        }

        // Case A: A numbered item or sub-heading with child bullets representing options (e.g. "2. 落地路径（二选一）")
        if (ln.is_numbered || ln.is_heading)
        {
            std::vector<size_t> childBullets;
            size_t              j = i + 1;
            while (j < lines.size())
            {
                if (lines[j].content.empty())
                {
                    ++j;
                    continue;
                }
                if (lines[j].is_bullet)
                {
                    childBullets.push_back(j);
                    ++j;
                    continue;
                }
                break;
            }

            if (childBullets.size() >= 2)
            {
                const std::string parentClean = StripTrailingQuestionPunct(StripMarkdownInline(ln.content));
                bool              childrenAreOptions =
                    ContainsAny(parentClean, {"二选一", "三选一", "选择", "落地路径", "推进方式", "方案"}) ||
                    IsChoicePrefixLine(StripMarkdownInline(lines[childBullets[0]].content));

                if (childrenAreOptions && childBullets.size() <= 5)
                {
                    ChoiceQuestionGroup grp;
                    grp.id    = "md_q" + std::to_string(++nextId);
                    grp.title = TruncateUtf8Chars(parentClean, 30);

                    bool anyRec = false;
                    for (size_t bIdx : childBullets)
                    {
                        const std::string bClean = StripMarkdownInline(lines[bIdx].content);
                        std::string       optTitle;
                        std::string       optDetail;
                        ChoiceOptionItem  opt;
                        if (SplitTitleAndBody(bClean, optTitle, optDetail))
                        {
                            opt.label  = TruncateUtf8Chars(optTitle, 36);
                            opt.detail = optDetail;
                            opt.value  = optTitle;
                        }
                        else
                        {
                            opt.label  = TruncateUtf8Chars(bClean, 36);
                            opt.detail = bClean;
                            opt.value  = bClean;
                        }
                        if (ContainsAny(bClean, {"推荐", "建议优先", "默认"}))
                        {
                            opt.recommended = true;
                            anyRec          = true;
                        }
                        grp.options.push_back(std::move(opt));
                    }

                    if (!anyRec && !grp.options.empty())
                    {
                        grp.options.front().recommended = true;
                    }
                    aOut.questions.push_back(std::move(grp));
                    i = childBullets.back();
                    continue;
                }

                // Otherwise, each child bullet may itself be an individual confirmation question!
                for (size_t bIdx : childBullets)
                {
                    if (aOut.questions.size() >= 6)
                    {
                        break;
                    }
                    ChoiceQuestionGroup subGrp;
                    if (TryBuildInlineQuestion(StripMarkdownInline(lines[bIdx].content), nextId, subGrp))
                    {
                        aOut.questions.push_back(std::move(subGrp));
                    }
                }
                i = childBullets.back();
                continue;
            }
        }

        // Case B: Standalone bullet or numbered confirmation question
        if (ln.is_bullet || ln.is_numbered)
        {
            ChoiceQuestionGroup grp;
            if (TryBuildInlineQuestion(StripMarkdownInline(ln.content), nextId, grp))
            {
                aOut.questions.push_back(std::move(grp));
            }
        }
    }

    if (aOut.summary_title.empty() && !aOut.questions.empty())
    {
        aOut.summary_title = "请点选确认方案（已预选推荐项）";
    }
}

}  // namespace

ParsedAgentChoices ExtractInteractiveChoicesFromReply(std::string_view aReplyText)
{
    ParsedAgentChoices out;
    out.cleaned_reply = std::string(aReplyText);
    if (aReplyText.empty())
    {
        return out;
    }
    if (TryParseStructuredChoicesBlock(aReplyText, out))
    {
        return out;
    }
    TryParseMarkdownFallback(aReplyText, out);
    return out;
}

std::string FormatChoiceSelectionsPrompt(
    const ParsedAgentChoices&            aParsed,
    const std::vector<std::vector<int>>& aSelectedIndices,
    std::string_view                     aCustomNote)
{
    std::ostringstream ss;
    ss << "已确认以下选择，请直接按所选方案执行：\n";
    for (size_t qi = 0; qi < aParsed.questions.size(); ++qi)
    {
        const auto& q = aParsed.questions[qi];
        ss << (qi + 1) << ". " << q.title << "：";

        bool first = true;
        if (qi < aSelectedIndices.size())
        {
            for (int oi : aSelectedIndices[qi])
            {
                if (oi >= 0 && static_cast<size_t>(oi) < q.options.size())
                {
                    if (!first)
                    {
                        ss << "；";
                    }
                    const auto& opt = q.options[static_cast<size_t>(oi)];
                    ss << (opt.value.empty() ? opt.label : opt.value);
                    first = false;
                }
            }
        }
        if (first && !q.options.empty())
        {
            // Fallback to recommended option or first option
            size_t defIdx = 0;
            for (size_t oi = 0; oi < q.options.size(); ++oi)
            {
                if (q.options[oi].recommended)
                {
                    defIdx = oi;
                    break;
                }
            }
            const auto& opt = q.options[defIdx];
            ss << (opt.value.empty() ? opt.label : opt.value);
        }
        ss << "\n";
    }

    const std::string note = TrimUtf8(aCustomNote);
    if (!note.empty())
    {
        ss << "补充说明：" << note << "\n";
    }
    return ss.str();
}

std::string BuildIntegratedSteeringPrompt(
    std::string_view                aInFlightPrompt,
    std::string_view                aNewUserPrompt,
    const std::vector<std::string>& aPendingQueuedPrompts)
{
    std::ostringstream ss;
    ss << "【实时整合指令】请先整合以下正在进行中的任务与用户最新补充要求（若新要求覆盖旧设定，以最新要求为准；已落地的画布工具操作请直接沿用，无需重复执行），然后一次性连贯推进：\n";
    const std::string cur = TrimUtf8(aInFlightPrompt);
    if (!cur.empty())
    {
        ss << "- 原进行中任务：" << cur << "\n";
    }
    for (size_t i = 0; i < aPendingQueuedPrompts.size(); ++i)
    {
        const std::string q = TrimUtf8(aPendingQueuedPrompts[i]);
        if (!q.empty())
        {
            ss << "- 队列补充 #" << (i + 1) << "：" << q << "\n";
        }
    }
    const std::string nw = TrimUtf8(aNewUserPrompt);
    if (!nw.empty())
    {
        ss << "- 最新即时指令：" << nw << "\n";
    }
    return ss.str();
}

}  // namespace lixteen::agent
