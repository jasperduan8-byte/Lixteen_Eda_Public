#include "lixteen/pcb/component_dnp_policy.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

namespace lixteen::pcb
{

namespace
{

std::string TrimWhitespace(std::string_view aIn)
{
    size_t start = 0;
    while (start < aIn.size() && std::isspace(static_cast<unsigned char>(aIn[start])))
        ++start;
    size_t end = aIn.size();
    while (end > start && std::isspace(static_cast<unsigned char>(aIn[end - 1])))
        --end;
    return std::string(aIn.substr(start, end - start));
}

std::string ToUpperAscii(std::string_view aIn)
{
    std::string out(aIn);
    for (char& ch : out)
    {
        if (static_cast<unsigned char>(ch) < 128)
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return out;
}

bool IsExactNcTokenUpper(const std::string& aUpper)
{
    return aUpper == "NC" || aUpper == "N.C." || aUpper == "N.C" || aUpper == "N/C" ||
           aUpper == "DNP" || aUpper == "DNI" || aUpper == "NM" || aUpper == "NF" ||
           aUpper == "NOFIT" || aUpper == "NO_FIT" || aUpper == "NO-FIT" || aUpper == "NO FIT" ||
           aUpper == "NOPOP" || aUpper == "NO_POP" || aUpper == "NO-POP" || aUpper == "NO POP" ||
           aUpper == "DO_NOT_POPULATE" || aUpper == "DO NOT POPULATE" ||
           aUpper == "DO_NOT_INSTALL" || aUpper == "DO NOT INSTALL";
}

bool ContainsChineseNcMarker(std::string_view aVal)
{
    return aVal.find("\xE4\xB8\x8D\xE8\xB4\xB4\xE8\xA3\x85") != std::string_view::npos ||  // 不贴装
           aVal.find("\xE4\xB8\x8D\xE8\xB4\xB4") != std::string_view::npos ||              // 不贴
           aVal.find("\xE7\xA9\xBA\xE8\xB4\xB4") != std::string_view::npos ||              // 空贴
           aVal.find("\xE4\xB8\x8D\xE7\x84\x8A") != std::string_view::npos ||              // 不焊
           aVal.find("\xE4\xB8\x8D\xE8\xA3\x85") != std::string_view::npos;                // 不装
}

bool HasDelimitedPrefix(const std::string& aUpper, const char* aToken, size_t& aRestPos)
{
    const std::string tok(aToken);
    if (aUpper.size() <= tok.size() || aUpper.compare(0, tok.size(), tok) != 0)
        return false;
    const char next = aUpper[tok.size()];
    if (next == ' ' || next == '_' || next == '-' || next == '/' || next == ':' || next == '(' || next == '[')
    {
        aRestPos = tok.size();
        return true;
    }
    return false;
}

bool HasDelimitedSuffix(const std::string& aUpper, const char* aToken, size_t& aPrefixLen)
{
    const std::string tok(aToken);
    if (aUpper.size() <= tok.size())
        return false;
    const size_t pos = aUpper.size() - tok.size();
    if (aUpper.compare(pos, tok.size(), tok) != 0)
        return false;
    if (pos == 0)
        return false;
    const char prev = aUpper[pos - 1];
    if (prev == ' ' || prev == '_' || prev == '-' || prev == '/' || prev == ':')
    {
        aPrefixLen = pos - 1;
        return true;
    }
    return false;
}

bool StripWrappedTag(const std::string& aRaw, const std::string& aUpper, std::string& aOutInner)
{
    // Prefix wrapper: "NC(orig)", "DNP(orig)", "DNI[orig]", "N.C.(orig)"
    static constexpr const char* kWrapPrefixes[] = {"NC", "N.C.", "N/C", "DNP", "DNI", "NM"};
    for (const char* p : kWrapPrefixes)
    {
        const std::string tok(p);
        if (aUpper.size() > tok.size() + 2 && aUpper.compare(0, tok.size(), tok) == 0)
        {
            const char openCh  = aUpper[tok.size()];
            const char closeCh = aUpper.back();
            if ((openCh == '(' && closeCh == ')') || (openCh == '[' && closeCh == ']'))
            {
                aOutInner = TrimWhitespace(std::string_view(aRaw).substr(tok.size() + 1,
                                                                         aRaw.size() - tok.size() - 2));
                return true;
            }
        }
    }

    // Suffix parenthesized wrapper: "10k(NC)", "10k (DNP)", "BQ25606RGER[DNI]"
    if (aUpper.size() >= 5 && (aUpper.back() == ')' || aUpper.back() == ']'))
    {
        const char openCh  = (aUpper.back() == ')') ? '(' : '[';
        const size_t openPos = aUpper.rfind(openCh);
        if (openPos != std::string::npos && openPos > 0)
        {
            const std::string tag = TrimWhitespace(std::string_view(aUpper).substr(
                openPos + 1, aUpper.size() - openPos - 2));
            if (IsExactNcTokenUpper(tag) || ContainsChineseNcMarker(tag))
            {
                aOutInner = TrimWhitespace(std::string_view(aRaw).substr(0, openPos));
                return true;
            }
        }
    }

    return false;
}

}  // namespace

bool IsComponentValueMarkedNc(std::string_view aValue)
{
    const std::string trimmed = TrimWhitespace(aValue);
    if (trimmed.empty())
        return false;

    if (ContainsChineseNcMarker(trimmed))
        return true;

    const std::string upper = ToUpperAscii(trimmed);
    if (IsExactNcTokenUpper(upper))
        return true;

    std::string inner;
    if (StripWrappedTag(trimmed, upper, inner))
        return true;

    static constexpr const char* kDelimTokens[] = {"NC", "N.C.", "N/C", "DNP", "DNI"};
    for (const char* tok : kDelimTokens)
    {
        size_t pos = 0;
        if (HasDelimitedPrefix(upper, tok, pos))
            return true;
        if (HasDelimitedSuffix(upper, tok, pos))
            return true;
    }

    return false;
}

std::string ExtractOriginalValueFromNcString(std::string_view aValue)
{
    const std::string trimmed = TrimWhitespace(aValue);
    if (trimmed.empty())
        return {};

    const std::string upper = ToUpperAscii(trimmed);
    if (IsExactNcTokenUpper(upper))
        return {};

    std::string inner;
    if (StripWrappedTag(trimmed, upper, inner))
        return inner;

    static constexpr const char* kDelimTokens[] = {"NC", "N.C.", "N/C", "DNP", "DNI"};
    for (const char* tok : kDelimTokens)
    {
        size_t pos = 0;
        if (HasDelimitedPrefix(upper, tok, pos) && pos + 1 < trimmed.size())
            return TrimWhitespace(std::string_view(trimmed).substr(pos + 1));
        if (HasDelimitedSuffix(upper, tok, pos) && pos > 0)
            return TrimWhitespace(std::string_view(trimmed).substr(0, pos));
    }

    return {};
}

bool FormatValueForNcState(std::string_view aCurrentVal,
                           std::string_view aSavedOrigVal,
                           bool             aEnableDnp,
                           std::string&     aOutNewVal,
                           std::string&     aOutSavedOrigVal)
{
    const std::string cur   = TrimWhitespace(aCurrentVal);
    const std::string saved = TrimWhitespace(aSavedOrigVal);

    if (aEnableDnp)
    {
        if (!cur.empty() && !IsComponentValueMarkedNc(cur))
        {
            aOutSavedOrigVal = cur;
        }
        else if (!saved.empty() && !IsComponentValueMarkedNc(saved))
        {
            aOutSavedOrigVal = saved;
        }
        else
        {
            const std::string extracted = ExtractOriginalValueFromNcString(cur);
            aOutSavedOrigVal = !extracted.empty() ? extracted : saved;
        }
        aOutNewVal = "NC";
    }
    else
    {
        if (!saved.empty() && !IsComponentValueMarkedNc(saved))
        {
            aOutNewVal = saved;
        }
        else if (IsComponentValueMarkedNc(cur))
        {
            const std::string extracted = ExtractOriginalValueFromNcString(cur);
            aOutNewVal = extracted;  // May be empty when original value was never recorded
        }
        else
        {
            aOutNewVal = cur;
        }
        aOutSavedOrigVal.clear();
    }

    return (aOutNewVal != cur) || (aOutSavedOrigVal != saved);
}

std::string DerivePhysicalMountType(int  aSmdPadCount,
                                    int  aPthPadCount,
                                    bool aIsBoardOnly,
                                    bool aAttrSmd,
                                    bool aAttrTht)
{
    if (aSmdPadCount > 0 && aPthPadCount > 0)
        return "\xE6\xB7\xB7\xE8\xA3\x85";  // 混装
    if (aSmdPadCount > 0)
        return "SMD";
    if (aPthPadCount > 0)
        return "THT";
    if (aIsBoardOnly)
        return "\xE7\xBB\x93\xE6\x9E\x84";  // 结构
    if (aAttrSmd && aAttrTht)
        return "\xE6\xB7\xB7\xE8\xA3\x85";
    if (aAttrSmd)
        return "SMD";
    if (aAttrTht)
        return "THT";
    return "\xE7\xBB\x93\xE6\x9E\x84";  // 结构
}

bool ShouldExcludeFromBomOrPos(bool             aDnp,
                               bool             aExcludeFromBom,
                               std::string_view aValue)
{
    return aDnp || aExcludeFromBom || IsComponentValueMarkedNc(aValue);
}

}  // namespace lixteen::pcb
