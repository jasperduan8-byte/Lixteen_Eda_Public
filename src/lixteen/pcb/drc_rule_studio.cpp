#include "lixteen/pcb/drc_rule_studio.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <map>
#include <sstream>

namespace lixteen::pcb
{

namespace
{

std::string Trim(std::string_view aSv)
{
    size_t b = 0;
    while (b < aSv.size() && std::isspace(static_cast<unsigned char>(aSv[b])))
        ++b;
    size_t e = aSv.size();
    while (e > b && std::isspace(static_cast<unsigned char>(aSv[e - 1])))
        --e;
    return std::string(aSv.substr(b, e - b));
}

std::string ToLowerAscii(std::string_view aSv)
{
    std::string out(aSv);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

std::string EscapeDoubleQuoted(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size() + 4);
    for (char c : aText)
    {
        if (c == '\\' || c == '"')
            out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

std::string EscapeSingleQuoted(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size() + 4);
    for (char c : aText)
    {
        if (c == '\\' || c == '\'')
            out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

std::string SanitizeRuleIdent(std::string_view aName)
{
    std::string out;
    out.reserve(aName.size());
    for (unsigned char c : aName)
    {
        if (std::isalnum(c) || c == '_' || c == '-')
            out.push_back(static_cast<char>(c));
        else if (c >= 0x80)
            out.push_back(static_cast<char>(c)); // keep UTF-8 bytes
        else
            out.push_back('_');
    }
    while (!out.empty() && out.back() == '_')
        out.pop_back();
    if (out.empty())
        out = "Rule";
    return out;
}

std::string FormatMm(double aValMm, int aPrec = 3)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", aPrec, aValMm);
    return std::string(buf);
}

std::string FormatDisplayLen(double aValMm, bool aImperialMil)
{
    char buf[64];
    if (aImperialMil)
    {
        const double mil = aValMm / 0.0254;
        std::snprintf(buf, sizeof(buf), mil >= 20.0 ? "%.1f mil" : "%.2f mil", mil);
    }
    else
    {
        std::snprintf(buf, sizeof(buf), aValMm >= 1.0 ? "%.2f mm" : "%.3f mm", aValMm);
    }
    return std::string(buf);
}

std::vector<std::string> SplitLines(std::string_view aText)
{
    std::vector<std::string> lines;
    size_t                   pos = 0;
    while (pos <= aText.size())
    {
        const size_t nl = aText.find('\n', pos);
        if (nl == std::string_view::npos)
        {
            std::string line(aText.substr(pos));
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            lines.push_back(std::move(line));
            break;
        }
        std::string line(aText.substr(pos, nl - pos));
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        lines.push_back(std::move(line));
        pos = nl + 1;
    }
    return lines;
}

std::string ExtractBlockAndStrip(std::string_view aText,
                                 std::string_view aBeginMarker,
                                 std::string_view aEndMarker,
                                 std::string&     aOutBlock)
{
    aOutBlock.clear();
    const auto lines = SplitLines(aText);
    std::ostringstream remaining;
    std::ostringstream captured;
    bool               inBlock = false;
    bool               firstRem = true;
    bool               firstCap = true;

    for (const std::string& line : lines)
    {
        if (!inBlock && line.find(aBeginMarker) != std::string::npos)
        {
            inBlock = true;
            if (!firstCap)
                captured << '\n';
            captured << line;
            firstCap = false;
            continue;
        }
        if (inBlock)
        {
            if (!firstCap)
                captured << '\n';
            captured << line;
            firstCap = false;
            if (line.find(aEndMarker) != std::string::npos)
                inBlock = false;
            continue;
        }
        if (!firstRem)
            remaining << '\n';
        remaining << line;
        firstRem = false;
    }

    aOutBlock = Trim(captured.str());
    return remaining.str();
}

// Parse a numeric value with optional unit (mm / mil / in / deg) into mm (or raw number if unitless)
bool ParseDruValueToken(std::string_view aRaw, bool aUnitless, double& aOutVal)
{
    std::string s = Trim(aRaw);
    if (s.empty())
        return false;

    size_t idx = 0;
    while (idx < s.size()
           && (std::isdigit(static_cast<unsigned char>(s[idx])) || s[idx] == '.' || s[idx] == '-' || s[idx] == '+'))
    {
        ++idx;
    }
    if (idx == 0)
        return false;

    try
    {
        const double num = std::stod(s.substr(0, idx));
        const std::string unit = ToLowerAscii(Trim(std::string_view(s).substr(idx)));
        if (aUnitless || unit.empty() || unit == "mm" || unit == "deg")
        {
            aOutVal = num;
            return true;
        }
        if (unit == "mil" || unit == "th")
        {
            aOutVal = num * 0.0254;
            return true;
        }
        if (unit == "in")
        {
            aOutVal = num * 25.4;
            return true;
        }
        if (unit == "um")
        {
            aOutVal = num * 0.001;
            return true;
        }
        aOutVal = num;
        return true;
    }
    catch (...)
    {
        return false;
    }
}

// Extract a balanced S-expression starting at aStart ('('), returning end index (exclusive) or npos
size_t FindBalancedSExprEnd(std::string_view aText, size_t aStart)
{
    if (aStart >= aText.size() || aText[aStart] != '(')
        return std::string_view::npos;

    int  depth   = 0;
    bool inQuote = false;
    bool escaped = false;

    for (size_t i = aStart; i < aText.size(); ++i)
    {
        const char c = aText[i];
        if (inQuote)
        {
            if (escaped)
            {
                escaped = false;
            }
            else if (c == '\\')
            {
                escaped = true;
            }
            else if (c == '"')
            {
                inQuote = false;
            }
            continue;
        }
        if (c == '#')
        {
            while (i < aText.size() && aText[i] != '\n')
                ++i;
            continue;
        }
        if (c == '"')
        {
            inQuote = true;
            continue;
        }
        if (c == '(')
            ++depth;
        else if (c == ')')
        {
            --depth;
            if (depth == 0)
                return i + 1;
        }
    }
    return std::string_view::npos;
}

// Read next token (either quoted string or atom) from S-expr interior starting at aPos
bool ReadNextSExprAtom(std::string_view aText, size_t& aPos, std::string& aOut, bool& aWasQuoted)
{
    aOut.clear();
    aWasQuoted = false;
    while (aPos < aText.size())
    {
        const char c = aText[aPos];
        if (std::isspace(static_cast<unsigned char>(c)))
        {
            ++aPos;
            continue;
        }
        if (c == '#')
        {
            while (aPos < aText.size() && aText[aPos] != '\n')
                ++aPos;
            continue;
        }
        break;
    }
    if (aPos >= aText.size() || aText[aPos] == ')' || aText[aPos] == '(')
        return false;

    if (aText[aPos] == '"')
    {
        aWasQuoted = true;
        ++aPos;
        bool esc = false;
        while (aPos < aText.size())
        {
            const char c = aText[aPos++];
            if (esc)
            {
                aOut.push_back(c);
                esc = false;
            }
            else if (c == '\\')
            {
                esc = true;
            }
            else if (c == '"')
            {
                return true;
            }
            else
            {
                aOut.push_back(c);
            }
        }
        return true;
    }

    while (aPos < aText.size() && !std::isspace(static_cast<unsigned char>(aText[aPos]))
           && aText[aPos] != '(' && aText[aPos] != ')')
    {
        aOut.push_back(aText[aPos++]);
    }
    return !aOut.empty();
}

bool ParseSingleRuleSExpr(std::string_view aRuleText, bool aEnabled, std::string_view aOrigin, StudioRuleEntry& aOut)
{
    aOut                = StudioRuleEntry{};
    aOut.enabled        = aEnabled;
    aOut.managed_origin = std::string(aOrigin);
    aOut.raw_sexpr      = Trim(aRuleText);

    if (aOut.raw_sexpr.size() < 6 || aOut.raw_sexpr.front() != '(' || aOut.raw_sexpr.back() != ')')
        return false;

    std::string_view inner = std::string_view(aOut.raw_sexpr).substr(1, aOut.raw_sexpr.size() - 2);
    size_t           pos   = 0;
    std::string      kw;
    bool             quoted = false;
    if (!ReadNextSExprAtom(inner, pos, kw, quoted) || kw != "rule")
        return false;

    std::string ruleName;
    if (!ReadNextSExprAtom(inner, pos, ruleName, quoted))
        return false;
    aOut.name = ruleName;

    int constraintCount = 0;

    while (pos < inner.size())
    {
        while (pos < inner.size() && std::isspace(static_cast<unsigned char>(inner[pos])))
            ++pos;
        if (pos < inner.size() && inner[pos] == '#')
        {
            while (pos < inner.size() && inner[pos] != '\n')
                ++pos;
            continue;
        }
        if (pos >= inner.size() || inner[pos] != '(')
        {
            ++pos;
            continue;
        }

        const size_t subEnd = FindBalancedSExprEnd(inner, pos);
        if (subEnd == std::string_view::npos)
            break;

        const std::string_view sub      = inner.substr(pos + 1, subEnd - pos - 2);
        pos                             = subEnd;
        size_t      spos                = 0;
        std::string subKw;
        if (!ReadNextSExprAtom(sub, spos, subKw, quoted))
            continue;

        if (subKw == "layer")
        {
            std::string lyr;
            if (ReadNextSExprAtom(sub, spos, lyr, quoted))
                aOut.layer = lyr;
        }
        else if (subKw == "severity")
        {
            std::string sev;
            if (ReadNextSExprAtom(sub, spos, sev, quoted))
                aOut.severity = sev;
        }
        else if (subKw == "condition")
        {
            std::string cond;
            if (ReadNextSExprAtom(sub, spos, cond, quoted))
                aOut.condition = cond;
        }
        else if (subKw == "constraint")
        {
            ++constraintCount;
            std::string ctok;
            if (!ReadNextSExprAtom(sub, spos, ctok, quoted))
                continue;

            if (constraintCount > 1)
            {
                aOut.constraint_kind = StudioConstraintKind::CustomRaw;
                continue;
            }

            aOut.constraint_token = ctok;
            aOut.constraint_kind  = ConstraintTokenToKind(ctok);

            if (aOut.constraint_kind == StudioConstraintKind::Disallow)
            {
                std::string tok;
                std::string joined;
                while (ReadNextSExprAtom(sub, spos, tok, quoted))
                {
                    if (!joined.empty())
                        joined.push_back(' ');
                    joined += tok;
                }
                aOut.disallow_tokens = joined;
            }
            else
            {
                const bool unitless = aOut.IsUnitless();
                while (spos < sub.size())
                {
                    while (spos < sub.size() && std::isspace(static_cast<unsigned char>(sub[spos])))
                        ++spos;
                    if (spos >= sub.size() || sub[spos] != '(')
                    {
                        ++spos;
                        continue;
                    }
                    const size_t valEnd = FindBalancedSExprEnd(sub, spos);
                    if (valEnd == std::string_view::npos)
                        break;
                    const std::string_view vsub = sub.substr(spos + 1, valEnd - spos - 2);
                    spos                        = valEnd;
                    size_t      vpos            = 0;
                    std::string vkw;
                    if (!ReadNextSExprAtom(vsub, vpos, vkw, quoted))
                        continue;
                    std::string vrest = Trim(vsub.substr(vpos));
                    double      parsedVal = 0.0;
                    if (vkw == "min" && ParseDruValueToken(vrest, unitless, parsedVal))
                    {
                        aOut.has_min = true;
                        aOut.min_val = parsedVal;
                    }
                    else if (vkw == "opt" && ParseDruValueToken(vrest, unitless, parsedVal))
                    {
                        aOut.has_opt = true;
                        aOut.opt_val = parsedVal;
                    }
                    else if (vkw == "max" && ParseDruValueToken(vrest, unitless, parsedVal))
                    {
                        aOut.has_max = true;
                        aOut.max_val = parsedVal;
                    }
                }
            }
        }
    }

    return true;
}

// Parse all active and # [LIXTEEN_DISABLED] (rule ...) blocks in file order
std::vector<StudioRuleEntry> ExtractRulesInFileOrder(std::string_view aText,
                                                     std::string_view aOrigin,
                                                     int*             aOutVersion,
                                                     std::string*     aOutHeaderComments)
{
    std::vector<StudioRuleEntry> out;
    const auto                   lines = SplitLines(aText);

    // Pre-process lines into logical chunks: either active text or consecutive disabled-rule lines
    std::ostringstream activeBuf;
    std::ostringstream disabledBuf;
    bool               inDisabledChunk = false;
    bool               seenAnyRuleOrVer = false;
    std::ostringstream hdrBuf;

    auto flushDisabled = [&]()
    {
        const std::string txt = Trim(disabledBuf.str());
        disabledBuf.str("");
        disabledBuf.clear();
        inDisabledChunk = false;
        if (txt.empty())
            return;
        size_t p = 0;
        while (p < txt.size())
        {
            const size_t open = txt.find("(rule", p);
            if (open == std::string::npos)
                break;
            const size_t close = FindBalancedSExprEnd(txt, open);
            if (close == std::string_view::npos)
                break;
            StudioRuleEntry entry;
            if (ParseSingleRuleSExpr(std::string_view(txt).substr(open, close - open), false, aOrigin, entry))
                out.push_back(std::move(entry));
            p = close;
        }
    };

    auto flushActive = [&]()
    {
        const std::string txt = activeBuf.str();
        activeBuf.str("");
        activeBuf.clear();
        size_t p = 0;
        while (p < txt.size())
        {
            while (p < txt.size() && std::isspace(static_cast<unsigned char>(txt[p])))
                ++p;
            if (p >= txt.size())
                break;
            if (txt[p] == '#')
            {
                while (p < txt.size() && txt[p] != '\n')
                    ++p;
                continue;
            }
            if (txt[p] == '(')
            {
                const size_t close = FindBalancedSExprEnd(txt, p);
                if (close == std::string_view::npos)
                    break;
                const std::string_view expr = std::string_view(txt).substr(p, close - p);
                p                           = close;

                size_t      epos = 1;
                std::string head;
                bool        quoted = false;
                if (ReadNextSExprAtom(expr, epos, head, quoted))
                {
                    if (head == "version")
                    {
                        std::string vtok;
                        if (aOutVersion && ReadNextSExprAtom(expr, epos, vtok, quoted))
                        {
                            try { *aOutVersion = std::stoi(vtok); } catch (...) {}
                        }
                    }
                    else if (head == "rule")
                    {
                        StudioRuleEntry entry;
                        if (ParseSingleRuleSExpr(expr, true, aOrigin, entry))
                            out.push_back(std::move(entry));
                    }
                }
                continue;
            }
            ++p;
        }
    };

    const std::string_view disPrefix(kDisabledRulePrefix);
    for (const std::string& line : lines)
    {
        const std::string trimmed = Trim(line);
        if (trimmed.rfind(disPrefix, 0) == 0)
        {
            if (!inDisabledChunk)
                flushActive();
            inDisabledChunk  = true;
            seenAnyRuleOrVer = true;
            disabledBuf << trimmed.substr(disPrefix.size()) << '\n';
            continue;
        }

        if (inDisabledChunk)
            flushDisabled();

        if (!seenAnyRuleOrVer && !trimmed.empty() && trimmed[0] == '#'
            && trimmed.rfind("# P", 0) != 0 && trimmed.rfind("# ---", 0) != 0)
        {
            hdrBuf << line << '\n';
            continue;
        }
        if (!trimmed.empty() && trimmed[0] == '(')
            seenAnyRuleOrVer = true;

        activeBuf << line << '\n';
    }

    if (inDisabledChunk)
        flushDisabled();
    flushActive();

    if (aOutHeaderComments)
        *aOutHeaderComments = Trim(hdrBuf.str());

    return out;
}

bool MatchesLayerSpec(std::string_view aRuleLayer, std::string_view aProbeLayer)
{
    const std::string rl = ToLowerAscii(Trim(aRuleLayer));
    const std::string pl = ToLowerAscii(Trim(aProbeLayer));
    if (rl.empty() || rl == "all" || rl == "*" || pl.empty() || pl == "all")
        return true;
    if (rl == pl)
        return true;
    const bool probeOuter = (pl == "f.cu" || pl == "b.cu" || pl == "outer"
                             || pl == "top" || pl == "bottom" || pl == "top layer" || pl == "bottom layer"
                             || pl == "顶层" || pl == "底层");
    const bool probeInner = (pl.rfind("in", 0) == 0 || pl == "inner"
                             || pl.rfind("mid", 0) == 0 || pl.rfind("gnd", 0) == 0
                             || pl.rfind("pwr", 0) == 0 || pl.rfind("内层", 0) == 0);
    if (rl == "outer")
        return probeOuter;
    if (rl == "inner")
        return probeInner;
    return false;
}

bool MatchesSingleSidePredicate(std::string_view           aPred,
                                char                       aSide, // 'A' or 'B'
                                const ConflictProbeObject& aObj,
                                std::string&               aOutDetail)
{
    const std::string p = Trim(aPred);
    if (p.empty())
        return true;

    const std::string prefix(1, aSide);

    // Handle insideArea('Name')
    const std::string areaPrefix = prefix + ".insideArea(";
    if (p.rfind(areaPrefix, 0) == 0)
    {
        const size_t q1 = p.find('\'', areaPrefix.size());
        const size_t q2 = (q1 != std::string::npos) ? p.find('\'', q1 + 1) : std::string::npos;
        if (q1 != std::string::npos && q2 != std::string::npos)
        {
            const std::string target = p.substr(q1 + 1, q2 - q1 - 1);
            const bool        ok     = !aObj.rule_area.empty() && ToLowerAscii(aObj.rule_area) == ToLowerAscii(target);
            aOutDetail               = std::string(1, aSide) + " 位于区域 '" + target + "'";
            return ok;
        }
    }

    // Handle KiCad hasNetclass('Name') / hasNetclass("Name")
    const std::string lowP      = ToLowerAscii(p);
    const std::string lowPrefix = ToLowerAscii(prefix) + ".hasnetclass(";
    if (lowP.rfind(lowPrefix, 0) == 0)
    {
        size_t q1 = p.find('\'', lowPrefix.size());
        char   qch = '\'';
        if (q1 == std::string::npos)
        {
            q1  = p.find('"', lowPrefix.size());
            qch = '"';
        }
        const size_t q2 = (q1 != std::string::npos) ? p.find(qch, q1 + 1) : std::string::npos;
        if (q1 != std::string::npos && q2 != std::string::npos)
        {
            const std::string target = p.substr(q1 + 1, q2 - q1 - 1);
            const bool        ok     = (target == "*") || (ToLowerAscii(aObj.net_class) == ToLowerAscii(target));
            aOutDetail               = std::string(1, aSide) + ".NetClass == '" + target + "'";
            return ok;
        }
    }

    // Handle != or ==
    bool   isNotEq = false;
    size_t opPos   = p.find("!=");
    if (opPos != std::string::npos)
    {
        isNotEq = true;
    }
    else
    {
        opPos = p.find("==");
        if (opPos == std::string::npos)
            return true; // Unknown/complex custom expression: treat conservatively
    }

    const std::string lhs = Trim(std::string_view(p).substr(0, opPos));
    std::string       rhs = Trim(std::string_view(p).substr(opPos + 2));
    if (rhs.size() >= 2 && ((rhs.front() == '\'' && rhs.back() == '\'') || (rhs.front() == '"' && rhs.back() == '"')))
        rhs = rhs.substr(1, rhs.size() - 2);

    if (lhs.size() < 3 || lhs[0] != aSide || lhs[1] != '.')
        return true;

    const std::string field = ToLowerAscii(lhs.substr(2));
    std::string       actual;
    if (field == "netclass")
        actual = aObj.net_class;
    else if (field == "netname")
        actual = aObj.net_name;
    else if (field == "componentclass" || field == "memberof")
        actual = aObj.comp_class;
    else if (field == "type")
    {
        if (ToLowerAscii(aObj.obj_type) == "smd" || ToLowerAscii(aObj.obj_type) == "through-hole")
            actual = "Pad";
        else
            actual = aObj.obj_type;
    }
    else if (field == "pad_type")
    {
        actual = aObj.obj_type;
    }
    else
    {
        return true;
    }

    bool eq = (ToLowerAscii(actual) == ToLowerAscii(rhs));
    if (rhs == "*")
        eq = true;
    const bool ok = isNotEq ? !eq : eq;
    aOutDetail    = lhs + (isNotEq ? " != '" : " == '") + rhs + "'";
    return ok;
}

bool EvaluateConditionPair(std::string_view           aCondition,
                           const ConflictProbeObject& aObjA,
                           const ConflictProbeObject& aObjB,
                           std::string&               aOutReason)
{
    const std::string cond = Trim(aCondition);
    if (cond.empty())
    {
        aOutReason = "无条件规则（全板对象匹配）";
        return true;
    }

    // Split by top-level "||" first, then "&&"
    auto splitOp = [](const std::string& aStr, const std::string& aOp) -> std::vector<std::string>
    {
        std::vector<std::string> parts;
        int                      depth   = 0;
        bool                     inSQuot = false;
        size_t                   start   = 0;
        for (size_t i = 0; i < aStr.size(); ++i)
        {
            const char c = aStr[i];
            if (c == '\'')
                inSQuot = !inSQuot;
            else if (!inSQuot)
            {
                if (c == '(') ++depth;
                else if (c == ')') --depth;
                else if (depth == 0 && i + aOp.size() <= aStr.size() && aStr.compare(i, aOp.size(), aOp) == 0)
                {
                    parts.push_back(Trim(std::string_view(aStr).substr(start, i - start)));
                    i += aOp.size() - 1;
                    start = i + 1;
                }
            }
        }
        parts.push_back(Trim(std::string_view(aStr).substr(start)));
        return parts;
    };

    auto evalOnce = [&](const ConflictProbeObject& xA, const ConflictProbeObject& xB, std::string& why) -> bool
    {
        const auto orBranches = splitOp(cond, "||");
        for (const std::string& branch : orBranches)
        {
            std::string b = Trim(branch);
            if (b.size() >= 2 && b.front() == '(' && b.back() == ')')
                b = Trim(std::string_view(b).substr(1, b.size() - 2));
            const auto andTerms = splitOp(b, "&&");
            bool       allOk    = true;
            std::string matchedNotes;
            for (const std::string& rawTerm : andTerms)
            {
                std::string t = Trim(rawTerm);
                if (t.size() >= 2 && t.front() == '(' && t.back() == ')')
                    t = Trim(std::string_view(t).substr(1, t.size() - 2));
                if (t.empty())
                    continue;
                std::string det;
                bool        ok = true;
                if (t.rfind("A.", 0) == 0)
                    ok = MatchesSingleSidePredicate(t, 'A', xA, det);
                else if (t.rfind("B.", 0) == 0)
                    ok = MatchesSingleSidePredicate(t, 'B', xB, det);
                else if (t.find("A.Parent == B.Parent") != std::string::npos)
                    ok = false; // only matches same-footprint pads
                if (!ok)
                {
                    allOk = false;
                    break;
                }
                if (!det.empty())
                {
                    if (!matchedNotes.empty())
                        matchedNotes += " 且 ";
                    matchedNotes += det;
                }
            }
            if (allOk)
            {
                why = matchedNotes.empty() ? "条件表达式命中" : ("命中：" + matchedNotes);
                return true;
            }
        }
        return false;
    };

    if (evalOnce(aObjA, aObjB, aOutReason))
        return true;

    // KiCad evaluates pairwise rules symmetrically (A,B) or (B,A)
    if (cond.find("B.") != std::string::npos && evalOnce(aObjB, aObjA, aOutReason))
    {
        aOutReason += "（对称匹配 B↔A）";
        return true;
    }

    aOutReason = "条件未命中";
    return false;
}

} // namespace

const char* ConstraintKindToToken(StudioConstraintKind aKind)
{
    switch (aKind)
    {
    case StudioConstraintKind::Clearance:         return "clearance";
    case StudioConstraintKind::Creepage:          return "creepage";
    case StudioConstraintKind::TrackWidth:        return "track_width";
    case StudioConstraintKind::DiffPairGap:       return "diff_pair_gap";
    case StudioConstraintKind::DiffPairUncoupled: return "diff_pair_uncoupled";
    case StudioConstraintKind::ViaCount:          return "via_count";
    case StudioConstraintKind::Length:            return "length";
    case StudioConstraintKind::Skew:              return "skew";
    case StudioConstraintKind::TrackAngle:        return "track_angle";
    case StudioConstraintKind::Disallow:          return "disallow";
    case StudioConstraintKind::PhysicalClearance: return "physical_clearance";
    case StudioConstraintKind::EdgeClearance:     return "edge_clearance";
    case StudioConstraintKind::CustomRaw:
    default:                                      return "custom";
    }
}

StudioConstraintKind ConstraintTokenToKind(std::string_view aToken)
{
    const std::string t = ToLowerAscii(Trim(aToken));
    if (t == "clearance") return StudioConstraintKind::Clearance;
    if (t == "creepage") return StudioConstraintKind::Creepage;
    if (t == "track_width") return StudioConstraintKind::TrackWidth;
    if (t == "diff_pair_gap") return StudioConstraintKind::DiffPairGap;
    if (t == "diff_pair_uncoupled") return StudioConstraintKind::DiffPairUncoupled;
    if (t == "via_count") return StudioConstraintKind::ViaCount;
    if (t == "length") return StudioConstraintKind::Length;
    if (t == "skew") return StudioConstraintKind::Skew;
    if (t == "track_angle") return StudioConstraintKind::TrackAngle;
    if (t == "disallow") return StudioConstraintKind::Disallow;
    if (t == "physical_clearance") return StudioConstraintKind::PhysicalClearance;
    if (t == "edge_clearance") return StudioConstraintKind::EdgeClearance;
    return StudioConstraintKind::CustomRaw;
}

const char* ConstraintKindDisplayZh(StudioConstraintKind aKind)
{
    switch (aKind)
    {
    case StudioConstraintKind::Clearance:         return "最小电气间距 (clearance)";
    case StudioConstraintKind::Creepage:          return "安规爬电距离 (creepage)";
    case StudioConstraintKind::TrackWidth:        return "走线宽度 (track_width)";
    case StudioConstraintKind::DiffPairGap:       return "差分耦合间距 (diff_pair_gap)";
    case StudioConstraintKind::DiffPairUncoupled: return "差分最大非耦合长 (diff_pair_uncoupled)";
    case StudioConstraintKind::ViaCount:          return "单网最大过孔数 (via_count)";
    case StudioConstraintKind::Length:            return "绝对走线长度 (length)";
    case StudioConstraintKind::Skew:              return "组内等长偏差 (skew)";
    case StudioConstraintKind::TrackAngle:        return "最小折角/防酸阱 (track_angle)";
    case StudioConstraintKind::Disallow:          return "禁止布线/过孔/铺铜 (disallow)";
    case StudioConstraintKind::PhysicalClearance: return "器件 3D 实体间距 (physical_clearance)";
    case StudioConstraintKind::EdgeClearance:     return "铜皮距板边安全距 (edge_clearance)";
    case StudioConstraintKind::CustomRaw:
    default:                                      return "复合/自定义约束";
    }
}

bool IsSingleObjectConstraintKind(StudioConstraintKind aKind)
{
    StudioRuleEntry tmp;
    tmp.constraint_kind = aKind;
    return tmp.IsSingleObjectConstraint();
}

std::string BuildScopeExpression(const StudioScopeSpec& aScopeA,
                                 const StudioScopeSpec& aScopeB,
                                 bool                   aSingleObjectConstraint)
{
    auto buildOne = [](const StudioScopeSpec& s, char side) -> std::string
    {
        const std::string p(1, side);
        const std::string v = EscapeSingleQuoted(Trim(s.value));
        switch (s.kind)
        {
        case StudioScopeKind::Any:            return "";
        case StudioScopeKind::NetClass:       return v.empty() ? "" : (p + ".NetClass == '" + v + "'");
        case StudioScopeKind::NetName:        return v.empty() ? "" : (p + ".NetName == '" + v + "'");
        case StudioScopeKind::ComponentClass: return v.empty() ? "" : (p + ".ComponentClass == '" + v + "'");
        case StudioScopeKind::RuleArea:       return v.empty() ? "" : (p + ".insideArea('" + v + "')");
        case StudioScopeKind::ObjTrack:       return p + ".Type == 'Track'";
        case StudioScopeKind::ObjSmdPad:      return p + ".Pad_Type == 'SMD'";
        case StudioScopeKind::ObjThPad:       return p + ".Pad_Type == 'Through-hole'";
        case StudioScopeKind::ObjVia:         return p + ".Type == 'Via'";
        case StudioScopeKind::ObjZone:        return p + ".Type == 'Zone'";
        case StudioScopeKind::BoardEdge:      return p + ".Layer == 'Edge.Cuts'";
        }
        return "";
    };

    const std::string exprA = buildOne(aScopeA, 'A');
    const std::string exprB = aSingleObjectConstraint ? std::string() : buildOne(aScopeB, 'B');

    if (!exprA.empty() && !exprB.empty())
        return exprA + " && " + exprB;
    if (!exprA.empty())
        return exprA;
    if (!exprB.empty())
        return exprB;
    return "";
}

std::string BuildRuleSExpr(const StudioRuleEntry& aRule)
{
    if (aRule.constraint_kind == StudioConstraintKind::CustomRaw && !aRule.raw_sexpr.empty())
        return aRule.raw_sexpr;

    std::ostringstream os;
    const std::string  rname = aRule.name.empty() ? std::string("Lixteen_Custom_Rule") : aRule.name;
    os << "(rule \"" << EscapeDoubleQuoted(rname) << "\"\n";

    if (!aRule.layer.empty() && ToLowerAscii(aRule.layer) != "all")
    {
        const std::string lyrLow = ToLowerAscii(aRule.layer);
        if (lyrLow == "outer" || lyrLow == "inner")
            os << "  (layer " << lyrLow << ")\n";
        else
            os << "  (layer \"" << EscapeDoubleQuoted(aRule.layer) << "\")\n";
    }

    if (!aRule.severity.empty())
        os << "  (severity " << ToLowerAscii(aRule.severity) << ")\n";

    if (!Trim(aRule.condition).empty())
        os << "  (condition \"" << EscapeDoubleQuoted(Trim(aRule.condition)) << "\")\n";

    const char* ctok = ConstraintKindToToken(aRule.constraint_kind);
    if (aRule.constraint_kind == StudioConstraintKind::Disallow)
    {
        const std::string toks = Trim(aRule.disallow_tokens).empty() ? std::string("via track") : Trim(aRule.disallow_tokens);
        os << "  (constraint disallow " << toks << ")\n";
    }
    else if (aRule.constraint_kind == StudioConstraintKind::ViaCount
             || aRule.constraint_kind == StudioConstraintKind::TrackAngle)
    {
        os << "  (constraint " << ctok;
        if (aRule.has_min)
            os << " (min " << static_cast<int>(std::llround(aRule.min_val)) << ")";
        if (aRule.has_max)
            os << " (max " << static_cast<int>(std::llround(aRule.max_val)) << ")";
        os << ")\n";
    }
    else
    {
        os << "  (constraint " << ctok;
        if (aRule.has_min)
            os << " (min " << FormatMm(aRule.min_val) << "mm)";
        if (aRule.has_opt)
            os << " (opt " << FormatMm(aRule.opt_val) << "mm)";
        if (aRule.has_max)
            os << " (max " << FormatMm(aRule.max_val) << "mm)";
        os << ")\n";
    }
    os << ")";
    return os.str();
}

std::string FormatConstraintSummary(const StudioRuleEntry& aRule, bool aImperialMil)
{
    if (aRule.constraint_kind == StudioConstraintKind::Disallow)
        return "禁止: " + (aRule.disallow_tokens.empty() ? std::string("via track") : aRule.disallow_tokens);

    if (aRule.constraint_kind == StudioConstraintKind::ViaCount)
    {
        if (aRule.has_max)
            return "过孔 ≤ " + std::to_string(static_cast<int>(std::llround(aRule.max_val))) + " 个";
        if (aRule.has_min)
            return "过孔 ≥ " + std::to_string(static_cast<int>(std::llround(aRule.min_val))) + " 个";
    }
    if (aRule.constraint_kind == StudioConstraintKind::TrackAngle)
    {
        if (aRule.has_min)
            return "折角 ≥ " + std::to_string(static_cast<int>(std::llround(aRule.min_val))) + "°";
    }

    std::string out;
    if (aRule.has_min)
        out += "最小 " + FormatDisplayLen(aRule.min_val, aImperialMil);
    if (aRule.has_opt)
    {
        if (!out.empty()) out += " / ";
        out += "推荐 " + FormatDisplayLen(aRule.opt_val, aImperialMil);
    }
    if (aRule.has_max)
    {
        if (!out.empty()) out += " / ";
        out += "最大 " + FormatDisplayLen(aRule.max_val, aImperialMil);
    }
    if (out.empty())
        out = aRule.constraint_token.empty() ? "自定义约束" : aRule.constraint_token;
    return out;
}

std::string FormatScopeSummaryZh(std::string_view aCondition)
{
    const std::string c = Trim(aCondition);
    if (c.empty())
        return "全板任意对象";

    auto extractQuoted = [](const std::string& s, size_t start) -> std::string
    {
        size_t q1 = s.find('\'', start);
        char   qc = '\'';
        if (q1 == std::string::npos)
        {
            q1 = s.find('"', start);
            qc = '"';
        }
        if (q1 == std::string::npos)
            return "";
        const size_t q2 = s.find(qc, q1 + 1);
        if (q2 == std::string::npos)
            return "";
        return s.substr(q1 + 1, q2 - q1 - 1);
    };

    auto translateClause = [&](const std::string& term) -> std::string
    {
        const std::string t = Trim(term);
        if (t.empty())
            return "";
        const std::string low = ToLowerAscii(t);

        if (low.find("hasnetclass(") != std::string::npos || low.find(".netclass") != std::string::npos)
        {
            const std::string v = extractQuoted(t, 0);
            if (!v.empty())
                return v + " 类";
        }
        if (low.find(".netname") != std::string::npos)
        {
            const std::string v = extractQuoted(t, 0);
            if (!v.empty())
                return "网络 " + v;
        }
        if (low.find(".componentclass") != std::string::npos)
        {
            const std::string v = extractQuoted(t, 0);
            if (!v.empty())
                return "器件类 " + v;
        }
        if (low.find(".insidearea(") != std::string::npos)
        {
            const std::string v = extractQuoted(t, 0);
            if (!v.empty())
                return "区域 [" + v + "]";
        }
        if (low.find("pad_type") != std::string::npos)
        {
            const std::string v = extractQuoted(t, 0);
            if (ToLowerAscii(v) == "smd") return "贴片焊盘";
            if (ToLowerAscii(v) == "through-hole") return "通孔焊盘";
        }
        if (low.find(".type") != std::string::npos)
        {
            const std::string v = extractQuoted(t, 0);
            const std::string lv = ToLowerAscii(v);
            if (lv == "track") return "走线";
            if (lv == "via") return "过孔";
            if (lv == "pad") return "焊盘";
            if (lv == "zone") return "铺铜";
        }
        if (low.find("edge.cuts") != std::string::npos)
            return "板边轮廓";
        return "";
    };

    if (c.find("A.Reference == B.Reference") != std::string::npos)
        return "同器件内部焊盘之间";

    // Handle multi-net OR list (e.g., xSignal nets: A.NetName == 'N1' || A.NetName == 'N2' ...)
    if (c.find("||") != std::string::npos && c.find("&&") == std::string::npos)
    {
        std::vector<std::string> items;
        size_t                   pos = 0;
        while (pos < c.size())
        {
            const size_t sep = c.find("||", pos);
            const std::string part = (sep == std::string::npos) ? c.substr(pos) : c.substr(pos, sep - pos);
            const std::string tr   = translateClause(part);
            if (!tr.empty())
                items.push_back(tr);
            if (sep == std::string::npos)
                break;
            pos = sep + 2;
        }
        if (!items.empty())
        {
            if (items.size() <= 2)
                return items.size() == 1 ? items[0] : (items[0] + " / " + items[1]);
            return items[0] + "、" + items[1] + " 等 " + std::to_string(items.size()) + " 项";
        }
    }

    // Handle A && B pairwise conditions
    if (c.find("&&") != std::string::npos && c.find("||") == std::string::npos)
    {
        std::vector<std::string> sideA;
        std::vector<std::string> sideB;
        size_t                   pos = 0;
        while (pos < c.size())
        {
            const size_t      sep  = c.find("&&", pos);
            const std::string part = Trim((sep == std::string::npos) ? c.substr(pos) : c.substr(pos, sep - pos));
            const std::string tr   = translateClause(part);
            if (!tr.empty())
            {
                if (part.rfind("B.", 0) == 0)
                    sideB.push_back(tr);
                else
                    sideA.push_back(tr);
            }
            if (sep == std::string::npos)
                break;
            pos = sep + 2;
        }
        auto joinVec = [](const std::vector<std::string>& v)
        {
            std::string s;
            for (size_t i = 0; i < v.size(); ++i)
            {
                if (i > 0) s += " · ";
                s += v[i];
            }
            return s;
        };
        if (!sideA.empty() && !sideB.empty())
            return joinVec(sideA) + " ↔ " + joinVec(sideB);
        if (!sideA.empty())
            return joinVec(sideA);
    }

    const std::string single = translateClause(c);
    if (!single.empty())
        return single;

    return c;
}

DruRuleDocument ParseDruRuleDocument(std::string_view aDruText)
{
    DruRuleDocument doc;
    std::string     rest = ExtractBlockAndStrip(aDruText, kAdMatrixBeginMarker, kAdMatrixEndMarker, doc.ad_matrix_block);
    rest                 = ExtractBlockAndStrip(rest, kClassMatrixBeginMarker, kClassMatrixEndMarker, doc.class_matrix_block);
    rest                 = ExtractBlockAndStrip(rest, kXSignalBeginMarker, kXSignalEndMarker, doc.xsignal_block);

    auto userFileOrder = ExtractRulesInFileOrder(rest, "", &doc.version, &doc.header_comments);
    // Reverse to GUI Priority Order: index 0 = P1 (highest priority = last rule in .kicad_dru)
    std::reverse(userFileOrder.begin(), userFileOrder.end());
    doc.user_rules_priority_order = std::move(userFileOrder);

    // Collect managed rules in priority order (later blocks override earlier blocks in KiCad)
    std::vector<StudioRuleEntry> managedFileOrder;
    auto appendManaged = [&](const std::string& blk, std::string_view origin)
    {
        if (blk.empty())
            return;
        auto rules = ExtractRulesInFileOrder(blk, origin, nullptr, nullptr);
        managedFileOrder.insert(managedFileOrder.end(), rules.begin(), rules.end());
    };
    appendManaged(doc.ad_matrix_block, "ad_matrix");
    appendManaged(doc.class_matrix_block, "class_matrix");
    appendManaged(doc.xsignal_block, "xsignal");
    std::reverse(managedFileOrder.begin(), managedFileOrder.end());
    doc.managed_rules_priority_order = std::move(managedFileOrder);

    return doc;
}

std::string SerializeDruRuleDocument(const DruRuleDocument& aDoc)
{
    std::ostringstream os;
    os << "(version " << (aDoc.version > 0 ? aDoc.version : 1) << ")\n";
    if (!aDoc.header_comments.empty())
        os << aDoc.header_comments << "\n";

    // Managed blocks first (base matrices -> class matrix -> xSignal), then user custom rules
    // so explicit user rules at top of priority list (written last) can always override matrices!
    if (!aDoc.ad_matrix_block.empty())
        os << "\n" << aDoc.ad_matrix_block << "\n";
    if (!aDoc.class_matrix_block.empty())
        os << "\n" << aDoc.class_matrix_block << "\n";
    if (!aDoc.xsignal_block.empty())
        os << "\n" << aDoc.xsignal_block << "\n";

    // Write user rules in reverse priority order: lowest priority first, P1 (index 0) written LAST so it WINS!
    const size_t n = aDoc.user_rules_priority_order.size();
    for (size_t i = n; i > 0; --i)
    {
        const size_t           prioIdx = i - 1;
        const StudioRuleEntry& r       = aDoc.user_rules_priority_order[prioIdx];
        const std::string      sexpr   = BuildRuleSExpr(r);
        os << "\n# P" << (prioIdx + 1) << (prioIdx == 0 ? " (最高优先级 · 最后匹配胜出)" : "") << "\n";
        if (r.enabled)
        {
            os << sexpr << "\n";
        }
        else
        {
            for (const std::string& line : SplitLines(sexpr))
                os << kDisabledRulePrefix << line << "\n";
        }
    }

    return os.str();
}

bool MoveUserRulePriority(DruRuleDocument& aDoc, size_t aPriorityIdx, int aDelta)
{
    if (aDoc.user_rules_priority_order.empty() || aPriorityIdx >= aDoc.user_rules_priority_order.size())
        return false;
    const int target = static_cast<int>(aPriorityIdx) + aDelta;
    if (target < 0 || target >= static_cast<int>(aDoc.user_rules_priority_order.size()))
        return false;
    std::swap(aDoc.user_rules_priority_order[aPriorityIdx],
              aDoc.user_rules_priority_order[static_cast<size_t>(target)]);
    return true;
}

std::string UpsertManagedDruBlock(std::string_view aExistingDru,
                                  std::string_view aBeginMarker,
                                  std::string_view aEndMarker,
                                  std::string_view aNewBlockContent)
{
    std::string dummy;
    std::string cleaned = Trim(ExtractBlockAndStrip(aExistingDru, aBeginMarker, aEndMarker, dummy));
    if (cleaned.find("(version ") == std::string::npos)
    {
        if (cleaned.empty())
            cleaned = "(version 1)";
        else
            cleaned = "(version 1)\n\n" + cleaned;
    }

    const std::string newBlk = Trim(aNewBlockContent);
    if (newBlk.empty())
        return cleaned + "\n";

    // Insert managed block right after (version 1) header so user rules written below retain higher priority
    const size_t verPos = cleaned.find("(version ");
    const size_t verEnd = (verPos != std::string::npos) ? cleaned.find('\n', verPos) : std::string::npos;
    if (verEnd == std::string::npos)
        return cleaned + "\n\n" + newBlk + "\n";

    const std::string head = cleaned.substr(0, verEnd + 1);
    const std::string tail = Trim(std::string_view(cleaned).substr(verEnd + 1));
    if (tail.empty())
        return head + "\n" + newBlk + "\n";
    return head + "\n" + newBlk + "\n\n" + tail + "\n";
}

ConflictResolutionResult EvaluateRuleConflicts(const DruRuleDocument&     aDoc,
                                               StudioConstraintKind       aConstraint,
                                               std::string_view           aLayer,
                                               const ConflictProbeObject& aObjA,
                                               const ConflictProbeObject& aObjB,
                                               bool                       aImperialMil,
                                               std::string_view           aDefaultFallbackText)
{
    ConflictResolutionResult res;
    res.fallback_summary = std::string(aDefaultFallbackText);

    // Build combined evaluation list in exact priority order: user rules (P1..Pn), then managed blocks
    std::vector<const StudioRuleEntry*> ordered;
    for (const auto& r : aDoc.user_rules_priority_order)
        ordered.push_back(&r);
    for (const auto& r : aDoc.managed_rules_priority_order)
        ordered.push_back(&r);

    auto originLabel = [](const std::string& o) -> std::string
    {
        if (o == "ad_matrix") return "对象间距矩阵";
        if (o == "class_matrix") return "类间间距/爬电矩阵";
        if (o == "xsignal") return "xSignal 等长组";
        return "自定义规则";
    };

    const std::string targetTok = ConstraintKindToToken(aConstraint);
    int rank = 0;
    for (const StudioRuleEntry* r : ordered)
    {
        StudioRuleEntry effectiveRule = *r;
        bool            matchesKind   = (r->constraint_kind == aConstraint);

        // Multi-constraint rules (e.g. clearance + track_width in one rule block) are kept as CustomRaw
        // for round-trip fidelity; extract the matching constraint clause here for accurate conflict simulation.
        if (!matchesKind && r->constraint_kind == StudioConstraintKind::CustomRaw && !r->raw_sexpr.empty()
            && !targetTok.empty())
        {
            const std::string needle = "(constraint " + targetTok;
            const size_t      cpos   = r->raw_sexpr.find(needle);
            if (cpos != std::string::npos)
            {
                const size_t cend = FindBalancedSExprEnd(r->raw_sexpr, cpos);
                if (cend != std::string_view::npos)
                {
                    const std::string synthetic = "(rule \"" + EscapeDoubleQuoted(r->name) + "\" "
                                                  + r->raw_sexpr.substr(cpos, cend - cpos) + ")";
                    StudioRuleEntry parsedSub;
                    if (ParseSingleRuleSExpr(synthetic, r->enabled, r->managed_origin, parsedSub))
                    {
                        effectiveRule.constraint_kind  = parsedSub.constraint_kind;
                        effectiveRule.constraint_token = parsedSub.constraint_token;
                        effectiveRule.has_min          = parsedSub.has_min;
                        effectiveRule.has_opt          = parsedSub.has_opt;
                        effectiveRule.has_max          = parsedSub.has_max;
                        effectiveRule.min_val          = parsedSub.min_val;
                        effectiveRule.opt_val          = parsedSub.opt_val;
                        effectiveRule.max_val          = parsedSub.max_val;
                        effectiveRule.disallow_tokens  = parsedSub.disallow_tokens;
                        matchesKind                    = (effectiveRule.constraint_kind == aConstraint);
                    }
                }
            }
        }

        if (!matchesKind)
            continue;

        ++rank;
        ConflictCandidate cand;
        cand.rule_name     = r->name;
        cand.origin        = originLabel(r->managed_origin);
        cand.priority_rank = rank;
        cand.enabled       = r->enabled;
        cand.value_summary = FormatConstraintSummary(effectiveRule, aImperialMil);

        if (!r->enabled)
        {
            cand.matched = false;
            cand.reason  = "已暂停禁用";
        }
        else if (!MatchesLayerSpec(r->layer, aLayer))
        {
            cand.matched = false;
            cand.reason  = "板层不匹配（规则限定层：" + r->layer + "）";
        }
        else
        {
            std::string why;
            cand.matched = EvaluateConditionPair(r->condition, aObjA, aObjB, why);
            cand.reason  = why;
        }

        if (cand.matched)
        {
            if (res.winner_index < 0)
            {
                cand.is_winner   = true;
                res.winner_index = static_cast<int>(res.candidates.size());
            }
            else
            {
                cand.is_overridden = true;
            }
        }
        res.candidates.push_back(std::move(cand));
    }

    return res;
}

const std::vector<SafetyVoltagePreset>& GetSafetyVoltagePresets()
{
    static const std::vector<SafetyVoltagePreset> kPresets = {
        { 48,  "48V DC (低电压)",   0.50, 0.80, "IEC 62368 功能隔离推荐" },
        { 110, "110V AC (市电)",    1.50, 2.20, "基础绝缘（污染等级 2）" },
        { 220, "220V AC (市电)",    2.50, 3.20, "常用 AC-DC 强弱电隔离" },
        { 400, "400V DC (高压母线)", 3.20, 4.50, "PFC / 工业高压母线推荐" }
    };
    return kPresets;
}

void EnsureMatrixClassNames(ClassClearanceMatrixConfig&     aCfg,
                            const std::vector<std::string>& aClassNames)
{
    std::map<std::pair<std::string, std::string>, double> oldClr;
    std::map<std::pair<std::string, std::string>, double> oldCrp;

    const size_t oldN = aCfg.class_names.size();
    for (size_t i = 0; i < oldN; ++i)
    {
        for (size_t j = 0; j < oldN; ++j)
        {
            if (i < aCfg.clearance_mm.size() && j < aCfg.clearance_mm[i].size() && aCfg.clearance_mm[i][j] > 0.0)
                oldClr[{ aCfg.class_names[i], aCfg.class_names[j] }] = aCfg.clearance_mm[i][j];
            if (i < aCfg.creepage_mm.size() && j < aCfg.creepage_mm[i].size() && aCfg.creepage_mm[i][j] > 0.0)
                oldCrp[{ aCfg.class_names[i], aCfg.class_names[j] }] = aCfg.creepage_mm[i][j];
        }
    }

    // Deduplicate while keeping order
    std::vector<std::string> uniqueNames;
    for (const std::string& raw : aClassNames)
    {
        const std::string n = Trim(raw);
        if (n.empty())
            continue;
        if (std::find(uniqueNames.begin(), uniqueNames.end(), n) == uniqueNames.end())
            uniqueNames.push_back(n);
    }
    if (uniqueNames.empty())
        uniqueNames.push_back("Default");

    const size_t newN = uniqueNames.size();
    aCfg.class_names  = uniqueNames;
    aCfg.clearance_mm.assign(newN, std::vector<double>(newN, 0.0));
    aCfg.creepage_mm.assign(newN, std::vector<double>(newN, 0.0));

    for (size_t i = 0; i < newN; ++i)
    {
        for (size_t j = 0; j < newN; ++j)
        {
            auto it1 = oldClr.find({ uniqueNames[i], uniqueNames[j] });
            if (it1 != oldClr.end())
                aCfg.clearance_mm[i][j] = it1->second;
            auto it2 = oldCrp.find({ uniqueNames[i], uniqueNames[j] });
            if (it2 != oldCrp.end())
                aCfg.creepage_mm[i][j] = it2->second;
        }
    }
}

void ApplyVoltagePresetToClass(ClassClearanceMatrixConfig& aCfg,
                               size_t                      aClassIdx,
                               double                      aClearanceMm,
                               double                      aCreepageMm,
                               bool                        aApplySelf)
{
    const size_t n = aCfg.class_names.size();
    if (aClassIdx >= n)
        return;
    for (size_t j = 0; j < n; ++j)
    {
        if (j == aClassIdx && !aApplySelf)
            continue;
        aCfg.clearance_mm[aClassIdx][j] = aClearanceMm;
        aCfg.clearance_mm[j][aClassIdx] = aClearanceMm;
        aCfg.creepage_mm[aClassIdx][j]  = aCreepageMm;
        aCfg.creepage_mm[j][aClassIdx]  = aCreepageMm;
    }
}

bool ParseClassMatrixFromDru(std::string_view aDruText, ClassClearanceMatrixConfig& aOutCfg)
{
    std::string blk;
    (void)ExtractBlockAndStrip(aDruText, kClassMatrixBeginMarker, kClassMatrixEndMarker, blk);
    if (blk.empty())
        return false;

    ClassClearanceMatrixConfig cfg;
    bool                       foundMeta = false;
    for (const std::string& rawLine : SplitLines(blk))
    {
        const std::string line = Trim(rawLine);
        if (line.rfind("# @lixteen_cm_meta ", 0) == 0)
        {
            std::istringstream iss(line.substr(19));
            int                outerOnly = 1;
            if (iss >> outerOnly)
                cfg.creepage_outer_only = (outerOnly != 0);
            foundMeta = true;
        }
        else if (line.rfind("# @lixteen_cm_classes ", 0) == 0)
        {
            std::string              rest = line.substr(22);
            std::vector<std::string> names;
            std::istringstream       iss(rest);
            std::string              tok;
            while (std::getline(iss, tok, '|'))
            {
                const std::string t = Trim(tok);
                if (!t.empty())
                    names.push_back(t);
            }
            EnsureMatrixClassNames(cfg, names);
            foundMeta = true;
        }
        else if (line.rfind("# @lixteen_cm_clr ", 0) == 0)
        {
            std::istringstream iss(line.substr(18));
            size_t             r = 0, c = 0;
            double             v = 0.0;
            if ((iss >> r >> c >> v) && r < cfg.class_names.size() && c < cfg.class_names.size() && v > 0.0)
            {
                cfg.clearance_mm[r][c] = v;
                cfg.clearance_mm[c][r] = v;
            }
        }
        else if (line.rfind("# @lixteen_cm_crp ", 0) == 0)
        {
            std::istringstream iss(line.substr(18));
            size_t             r = 0, c = 0;
            double             v = 0.0;
            if ((iss >> r >> c >> v) && r < cfg.class_names.size() && c < cfg.class_names.size() && v > 0.0)
            {
                cfg.creepage_mm[r][c] = v;
                cfg.creepage_mm[c][r] = v;
            }
        }
    }

    if (!foundMeta)
        return false;

    aOutCfg = std::move(cfg);
    return true;
}

std::string BuildClassMatrixDruBlock(const ClassClearanceMatrixConfig& aCfg)
{
    const size_t n = aCfg.class_names.size();
    bool         hasAny = false;
    for (size_t i = 0; i < n && !hasAny; ++i)
    {
        for (size_t j = i; j < n; ++j)
        {
            if ((i < aCfg.clearance_mm.size() && j < aCfg.clearance_mm[i].size() && aCfg.clearance_mm[i][j] > 0.0001)
                || (i < aCfg.creepage_mm.size() && j < aCfg.creepage_mm[i].size() && aCfg.creepage_mm[i][j] > 0.0001))
            {
                hasAny = true;
                break;
            }
        }
    }
    if (!hasAny)
        return "";

    std::ostringstream os;
    os << kClassMatrixBeginMarker << "\n";
    os << "# @lixteen_cm_meta " << (aCfg.creepage_outer_only ? 1 : 0) << "\n";
    os << "# @lixteen_cm_classes ";
    for (size_t i = 0; i < n; ++i)
    {
        if (i > 0) os << "|";
        os << aCfg.class_names[i];
    }
    os << "\n";

    for (size_t i = 0; i < n; ++i)
    {
        for (size_t j = i; j < n; ++j)
        {
            const double clr = (i < aCfg.clearance_mm.size() && j < aCfg.clearance_mm[i].size()) ? aCfg.clearance_mm[i][j] : 0.0;
            const double crp = (i < aCfg.creepage_mm.size() && j < aCfg.creepage_mm[i].size()) ? aCfg.creepage_mm[i][j] : 0.0;
            if (clr > 0.0001)
                os << "# @lixteen_cm_clr " << i << " " << j << " " << FormatMm(clr) << "\n";
            if (crp > 0.0001)
                os << "# @lixteen_cm_crp " << i << " " << j << " " << FormatMm(crp) << "\n";
        }
    }

    for (size_t i = 0; i < n; ++i)
    {
        for (size_t j = i; j < n; ++j)
        {
            const std::string& ncA = aCfg.class_names[i];
            const std::string& ncB = aCfg.class_names[j];
            const std::string  cond = "A.NetClass == '" + EscapeSingleQuoted(ncA)
                                      + "' && B.NetClass == '" + EscapeSingleQuoted(ncB) + "'";

            const double clr = (i < aCfg.clearance_mm.size() && j < aCfg.clearance_mm[i].size()) ? aCfg.clearance_mm[i][j] : 0.0;
            if (clr > 0.0001)
            {
                os << "(rule \"Lixteen_CC_Clr_" << SanitizeRuleIdent(ncA) << "_" << SanitizeRuleIdent(ncB) << "\"\n"
                   << "  (condition \"" << EscapeDoubleQuoted(cond) << "\")\n"
                   << "  (constraint clearance (min " << FormatMm(clr) << "mm))\n"
                   << ")\n";
            }

            const double crp = (i < aCfg.creepage_mm.size() && j < aCfg.creepage_mm[i].size()) ? aCfg.creepage_mm[i][j] : 0.0;
            if (crp > 0.0001)
            {
                os << "(rule \"Lixteen_CC_Crp_" << SanitizeRuleIdent(ncA) << "_" << SanitizeRuleIdent(ncB) << "\"\n";
                if (aCfg.creepage_outer_only)
                    os << "  (layer outer)\n";
                os << "  (condition \"" << EscapeDoubleQuoted(cond) << "\")\n"
                   << "  (constraint creepage (min " << FormatMm(crp) << "mm))\n"
                   << ")\n";
            }
        }
    }

    os << kClassMatrixEndMarker;
    return os.str();
}

std::string BuildXSignalDruBlock(const std::vector<XSignalGroupDruSpec>& aGroups)
{
    std::ostringstream rulesBody;
    int                emitted = 0;

    for (const auto& g : aGroups)
    {
        if (!g.enable_drc || g.single_hop_nets.empty())
            continue;

        std::string cond;
        for (size_t i = 0; i < g.single_hop_nets.size(); ++i)
        {
            if (g.single_hop_nets[i].empty())
                continue;
            if (!cond.empty())
                cond += " || ";
            cond += "A.NetName == '" + EscapeSingleQuoted(g.single_hop_nets[i]) + "'";
        }
        if (cond.empty())
            continue;

        const std::string gIdent = SanitizeRuleIdent(g.group_name);
        if (g.single_hop_nets.size() >= 2 && g.tolerance_mm > 0.0001)
        {
            rulesBody << "(rule \"Lixteen_XSig_Skew_" << gIdent << "\"\n"
                      << "  (condition \"" << EscapeDoubleQuoted(cond) << "\")\n"
                      << "  (constraint skew (max " << FormatMm(g.tolerance_mm) << "mm))\n"
                      << ")\n";
            ++emitted;
        }
        if (g.max_vias > 0)
        {
            rulesBody << "(rule \"Lixteen_XSig_Via_" << gIdent << "\"\n"
                      << "  (condition \"" << EscapeDoubleQuoted(cond) << "\")\n"
                      << "  (constraint via_count (max " << g.max_vias << "))\n"
                      << ")\n";
            ++emitted;
        }
    }

    if (emitted == 0)
        return "";

    std::ostringstream os;
    os << kXSignalBeginMarker << "\n"
       << "# Auto-synced from xSignal Match Groups (single-hop native rules; cross-passive chains verified by native xSignal DRC provider)\n"
       << rulesBody.str()
       << kXSignalEndMarker;
    return os.str();
}

namespace
{

bool IsNonDiffEnglishWordCollision(const std::string& aUpWord)
{
    // Common electronics / English words where swapping a single P<->N creates an unrelated word
    static const char* const kDeny[] = {
        "CAP", "CAN", "PIN", "NIN", "TOP", "TON", "DIP", "DIN", "SIP", "SIN",
        "MAP", "MAN", "TAP", "TAN", "GAP", "GAN", "PEN", "NEN", "PAN", "NAN",
        "SPI", "SNI", "AMP", "AMN", "OP", "ON", "OPEN", "ONEN", "UP", "UN",
        "PWR", "NWR", "PWM", "NWM", "PGND", "NGND", "PAD", "NAD", "PCB", "NCB",
        "PNP", "NPN", "COMP", "COMN", "TEMP", "TEMN", "LAMP", "LAMN", "RAMP", "RAMN",
        "SLEEP", "SLEEN", "STOP", "STON", "STEP", "STEN", "SKIP", "SKIN", "CHIP", "CHIN",
        "SYNC", "SYPC", "RUN", "RUP", "FAN", "FAP", "VIN", "VIP", "EN", "EP",
        "IN", "IP", "AN", "AP", "GN", "GP", "DN", "DP" // note: standalone DP/DN IS valid, handled explicitly below
    };
    if (aUpWord == "DP" || aUpWord == "DN" || aUpWord == "DM")
        return false;
    for (const char* w : kDeny)
    {
        if (aUpWord == w)
            return true;
    }
    return false;
}

std::string MatchCaseSlice(std::string_view aOrig, std::string_view aUpperRepl)
{
    bool anyAlpha = false;
    bool allLower = true;
    for (char c : aOrig)
    {
        if (std::isalpha(static_cast<unsigned char>(c)))
        {
            anyAlpha = true;
            if (!std::islower(static_cast<unsigned char>(c)))
                allLower = false;
        }
    }
    std::string out(aUpperRepl);
    if (anyAlpha && allLower)
    {
        for (char& c : out)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string ExtractNetLeaf(std::string_view aRaw)
{
    std::string s = Trim(aRaw);
    const size_t slash = s.rfind('/');
    if (slash != std::string::npos)
        s = s.substr(slash + 1);
    return s;
}

bool IsSeparatorChar(char c)
{
    return c == '_' || c == '-' || c == '.' || c == '/' || c == ' ' || c == '[' || c == ']' || c == '(' || c == ')';
}

bool IsDigitChar(char c)
{
    return c >= '0' && c <= '9';
}

bool IsAlphaChar(char c)
{
    return std::isalpha(static_cast<unsigned char>(c)) != 0;
}

std::string ExtractSurroundingAlphaWordUpper(const std::string& aStr, size_t aPos)
{
    size_t l = aPos;
    while (l > 0 && IsAlphaChar(aStr[l - 1]))
        --l;
    size_t r = aPos + 1;
    while (r < aStr.size() && IsAlphaChar(aStr[r]))
        ++r;
    std::string w = aStr.substr(l, r - l);
    for (char& ch : w)
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return w;
}

// Check if a single-character P/N/M/+/- at index i in leaf name sits at a sensible differential polarity boundary
bool IsValidSingleCharPolaritySlot(const std::string& aLeaf, size_t aIdx, int& aOutPol, bool& aOutAllowM)
{
    aOutPol    = 0;
    aOutAllowM = false;
    if (aIdx >= aLeaf.size() || aLeaf.size() < 2)
        return false;

    const char ch   = aLeaf[aIdx];
    const char upCh = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));

    // 1. Explicit '+' / '-' works anywhere (e.g. USB_D+, USB_D+_R, +_SIG)
    if (ch == '+')
    {
        aOutPol = +1;
        return true;
    }
    if (ch == '-')
    {
        // Avoid treating a hyphen separator between words (e.g. SPI-CLK) as minus unless adjacent to alpha/digit+end or D-
        const bool atEnd   = (aIdx + 1 == aLeaf.size());
        const bool nextSep = (!atEnd && (IsSeparatorChar(aLeaf[aIdx + 1]) || IsDigitChar(aLeaf[aIdx + 1])));
        const bool prevOk  = (aIdx > 0 && (IsAlphaChar(aLeaf[aIdx - 1]) || IsDigitChar(aLeaf[aIdx - 1])));
        if (atEnd || (prevOk && nextSep))
        {
            aOutPol = -1;
            return true;
        }
        return false;
    }

    if (upCh != 'P' && upCh != 'N' && upCh != 'M')
        return false;

    // Exclude English word collisions like CAP/CAN, PIN/NIN, TOP/TON, SPI/SNI, PWR/NWR
    const std::string word = ExtractSurroundingAlphaWordUpper(aLeaf, aIdx);
    if (IsNonDiffEnglishWordCollision(word))
        return false;

    const bool atStart  = (aIdx == 0);
    const bool atEnd    = (aIdx + 1 == aLeaf.size());
    const char prev     = atStart ? '\0' : aLeaf[aIdx - 1];
    const char next     = atEnd ? '\0' : aLeaf[aIdx + 1];
    const char prevUp   = static_cast<char>(std::toupper(static_cast<unsigned char>(prev)));
    const bool prevSep  = atStart || IsSeparatorChar(prev);
    const bool nextSep  = atEnd || IsSeparatorChar(next);
    const bool prevDig  = !atStart && IsDigitChar(prev);
    const bool nextDig  = !atEnd && IsDigitChar(next);

    // Case A: Standalone polarity token surrounded by separators or digits: _P_, _P0, P_USB, _N, 0P_C, P0_A
    const bool standaloneBoundary = (prevSep || prevDig) && (nextSep || nextDig);

    // Case B: Compact hardware suffix before separator/digit/end: DP, DN, DM, TXP, TXN, RXP, RXN, CLKP, CLKN,
    //         INP, INN, OUTP, OUTN, SGP/SGN, VOP/VON, D0P_CONN, etc.
    bool compactBoundary = false;
    if (nextSep || nextDig)
    {
        if (prevUp == 'D' || prevUp == 'X' || prevUp == 'K' || prevUp == 'T' || prevUp == 'I'
            || prevUp == 'O' || prevUp == 'S' || prevUp == 'A' || prevUp == 'B' || prevUp == 'Q'
            || prevUp == 'C' || prevUp == 'H' || prevUp == 'L' || prevUp == 'R' || prevUp == 'V')
        {
            // For compact attachment (letter immediately before P/N), require uppercase P/N/M or Dp/Dn/Dm
            // so lowercase English words like "open_1" or "chip_0" are never falsely flagged.
            if (std::isupper(static_cast<unsigned char>(ch))
                || (prevUp == 'D' && (upCh == 'P' || upCh == 'N' || upCh == 'M')))
            {
                compactBoundary = true;
            }
        }
    }

    if (!standaloneBoundary && !compactBoundary)
        return false;

    if (upCh == 'M')
    {
        // Only treat 'M' as minus when preceded by D (DM), X (TXM/RXM), digit (D0M), or separator (_M)
        if (!(prevSep || prevDig || prevUp == 'D' || prevUp == 'X'))
            return false;
        aOutPol = -1;
        return true;
    }

    aOutPol    = (upCh == 'P') ? +1 : -1;
    aOutAllowM = (upCh == 'P') && (prevSep || prevDig || prevUp == 'D' || prevUp == 'X');
    return true;
}

} // namespace

SmartDiffPairMatch AnalyzeSmartDiffPairName(std::string_view aRawNetName)
{
    SmartDiffPairMatch res;
    const std::string  leaf = ExtractNetLeaf(aRawNetName);
    if (leaf.size() < 2 || leaf.rfind("Net-(", 0) == 0 || leaf.rfind("unconnected-(", 0) == 0)
        return res;

    res.leaf_name = leaf;

    auto pushUnique = [&](const std::string& aCand, int aPol)
    {
        if (aCand.empty() || aCand == leaf)
            return;
        if (!res.is_candidate)
        {
            res.is_candidate = true;
            res.polarity     = aPol;
        }
        if (std::find(res.candidate_complements.begin(), res.candidate_complements.end(), aCand)
            == res.candidate_complements.end())
        {
            res.candidate_complements.push_back(aCand);
        }
    };

    const std::string up = [&]()
    {
        std::string u = leaf;
        for (char& ch : u)
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return u;
    }();

    // 1. Multi-character polarity tokens anywhere at token boundaries: POS<->NEG, CANH<->CANL, _H<->_L
    struct TokenSwap
    {
        const char* pos;
        const char* neg;
        bool        requireSep;
    };
    static const TokenSwap kTokSwaps[] = {
        { "POS",  "NEG",  true  },
        { "CANH", "CANL", false },
        { "_H",   "_L",   true  }
    };

    for (const auto& sw : kTokSwaps)
    {
        const std::string posT(sw.pos);
        const std::string negT(sw.neg);

        auto scanToken = [&](const std::string& aFrom, const std::string& aTo, int aPol)
        {
            size_t pos = 0;
            while ((pos = up.find(aFrom, pos)) != std::string::npos)
            {
                const bool leftOk  = !sw.requireSep || pos == 0 || IsSeparatorChar(leaf[pos - 1]) || aFrom[0] == '_';
                const size_t end   = pos + aFrom.size();
                const bool rightOk = !sw.requireSep || end == leaf.size() || IsSeparatorChar(leaf[end]) || IsDigitChar(leaf[end]);
                if (leftOk && rightOk)
                {
                    const std::string repl = MatchCaseSlice(std::string_view(leaf).substr(pos, aFrom.size()), aTo);
                    pushUnique(leaf.substr(0, pos) + repl + leaf.substr(end), aPol);
                }
                pos += 1;
            }
        };
        scanToken(posT, negT, +1);
        scanToken(negT, posT, -1);
    }

    // 2. Smart single-char polarity scan from RIGHT to LEFT (so suffix P/N ranks highest,
    //    then middle P/N like USB_DP_R / PCIE_TXP_C / MIPI_P0_A, then prefix P/N like P_USB!)
    for (size_t i = leaf.size(); i > 0; --i)
    {
        const size_t idx    = i - 1;
        int          pol    = 0;
        bool         allowM = false;
        if (!IsValidSingleCharPolaritySlot(leaf, idx, pol, allowM))
            continue;

        const char ch = leaf[idx];
        if (ch == '+')
        {
            pushUnique(leaf.substr(0, idx) + "-" + leaf.substr(idx + 1), +1);
        }
        else if (ch == '-')
        {
            pushUnique(leaf.substr(0, idx) + "+" + leaf.substr(idx + 1), -1);
        }
        else if (pol > 0)
        {
            const std::string nCh = MatchCaseSlice(std::string_view(leaf).substr(idx, 1), "N");
            pushUnique(leaf.substr(0, idx) + nCh + leaf.substr(idx + 1), +1);
            if (allowM)
            {
                const std::string mCh = MatchCaseSlice(std::string_view(leaf).substr(idx, 1), "M");
                pushUnique(leaf.substr(0, idx) + mCh + leaf.substr(idx + 1), +1);
            }
        }
        else if (pol < 0)
        {
            const std::string pCh = MatchCaseSlice(std::string_view(leaf).substr(idx, 1), "P");
            pushUnique(leaf.substr(0, idx) + pCh + leaf.substr(idx + 1), -1);
        }
    }

    return res;
}

bool AreSmartDiffPairNames(std::string_view aNetA, std::string_view aNetB, int* aOutPolarityA)
{
    const std::string leafA = ExtractNetLeaf(aNetA);
    const std::string leafB = ExtractNetLeaf(aNetB);
    if (leafA.empty() || leafB.empty() || ToLowerAscii(leafA) == ToLowerAscii(leafB))
        return false;

    const SmartDiffPairMatch mA = AnalyzeSmartDiffPairName(leafA);
    if (!mA.is_candidate)
        return false;

    const std::string lowB = ToLowerAscii(leafB);
    for (const std::string& cand : mA.candidate_complements)
    {
        if (ToLowerAscii(cand) == lowB)
        {
            if (aOutPolarityA)
                *aOutPolarityA = mA.polarity;
            return true;
        }
    }
    return false;
}

} // namespace lixteen::pcb
