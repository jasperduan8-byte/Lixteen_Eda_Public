#include "lixteen/pcb/diff_pair_grouping.h"
#include "lixteen/util/str.h"
#include "lixteen/workbench/net_occurrence_dedup.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace lixteen::pcb
{

namespace
{

std::string ToUpperAsciiLocal(std::string_view aIn)
{
    std::string out(aIn);
    for (char& ch : out)
    {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return out;
}

bool ContainsAnyUpper(const std::string& aUpper, std::initializer_list<const char*> aNeedles)
{
    for (const char* n : aNeedles)
    {
        if (aUpper.find(n) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

bool EndsWithIcase(std::string_view aText, std::string_view aSuffix)
{
    if (aText.size() < aSuffix.size())
    {
        return false;
    }
    const std::string_view tail = aText.substr(aText.size() - aSuffix.size());
    for (size_t i = 0; i < aSuffix.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(tail[i])) !=
            std::tolower(static_cast<unsigned char>(aSuffix[i])))
        {
            return false;
        }
    }
    return true;
}

// Match case of aReplacement to aOriginalSlice (all-lower -> lower, otherwise upper/verbatim)
std::string PreserveCaseLike(std::string_view aOriginalSlice, std::string_view aUpperReplacement)
{
    bool anyAlpha = false;
    bool allLower = true;
    for (char ch : aOriginalSlice)
    {
        if (std::isalpha(static_cast<unsigned char>(ch)))
        {
            anyAlpha = true;
            if (!std::islower(static_cast<unsigned char>(ch)))
            {
                allLower = false;
            }
        }
    }
    std::string out(aUpperReplacement);
    if (anyAlpha && allLower)
    {
        for (char& ch : out)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
    }
    return out;
}

int MatchLeafSuffix(std::string_view aLeaf, std::string& aOutComplementLeaf)
{
    if (aLeaf.size() < 2)
    {
        return 0;
    }

    // Strip optional trailing digits/underscores so e.g. TX_P0 <-> TX_N0 or USB_DP_1 <-> USB_DM_1 work
    size_t coreLen = aLeaf.size();
    while (coreLen > 1 && (std::isdigit(static_cast<unsigned char>(aLeaf[coreLen - 1])) ||
                           aLeaf[coreLen - 1] == '_'))
    {
        --coreLen;
    }
    const std::string_view core     = aLeaf.substr(0, coreLen);
    const std::string_view trailing = aLeaf.substr(coreLen);

    auto makeRes = [&](size_t aSufLen, std::string_view aUpperRepl, int aPol) -> int
    {
        const std::string_view origSuf = core.substr(core.size() - aSufLen);
        aOutComplementLeaf = std::string(core.substr(0, core.size() - aSufLen)) +
                             PreserveCaseLike(origSuf, aUpperRepl) + std::string(trailing);
        return aPol;
    };

    // 1. Explicit multi-character differential suffixes (case-insensitive)
    struct PairRule
    {
        const char* pos;
        const char* neg;
        bool        requireNonEmptyStem;
    };
    static const PairRule kMultiRules[] = {
        {"_POS", "_NEG", true},
        {"_DP", "_DM", true},
        {"_DP", "_DN", true},
        {"_H", "_L", true},
        {"_P", "_N", true},
        {"_P", "_M", true},
        {"_+", "_-", true},
        {"CANH", "CANL", false},
        {"USBDP", "USBDM", false},
        {"DP", "DM", false},
        {"DP", "DN", false},
    };

    for (const auto& r : kMultiRules)
    {
        const size_t posLen = std::char_traits<char>::length(r.pos);
        const size_t negLen = std::char_traits<char>::length(r.neg);
        if (EndsWithIcase(core, r.pos) &&
            (r.requireNonEmptyStem ? (core.size() > posLen) : (core.size() >= posLen)))
        {
            return makeRes(posLen, r.neg, +1);
        }
        if (EndsWithIcase(core, r.neg) &&
            (r.requireNonEmptyStem ? (core.size() > negLen) : (core.size() >= negLen)))
        {
            return makeRes(negLen, r.pos, -1);
        }
    }

    // 2. KiCad standard single-character suffixes: '+', '-', uppercase 'P', 'N'
    const char last = core.back();
    if (last == '+')
    {
        return makeRes(1, "-", +1);
    }
    if (last == '-')
    {
        return makeRes(1, "+", -1);
    }
    if (last == 'P')
    {
        return makeRes(1, "N", +1);
    }
    if (last == 'N')
    {
        return makeRes(1, "P", -1);
    }
    if (last == 'M' && core.size() >= 2)
    {
        const unsigned char p = static_cast<unsigned char>(std::toupper(static_cast<unsigned char>(core[core.size() - 2])));
        if ((p >= '0' && p <= '9') || p == '_' || p == '-' || p == 'D' || p == 'X')
        {
            return makeRes(1, "P", -1);
        }
    }

    return 0;
}

double InferTargetOhms(std::string_view aName)
{
    const std::string up = ToUpperAsciiLocal(aName);
    if (up.find("85") != std::string::npos || ContainsAnyUpper(up, {"PCIE", "SATA", "SAS"}))
    {
        return 85.0;
    }
    if (up.find("90") != std::string::npos || ContainsAnyUpper(up, {"USB"}))
    {
        return 90.0;
    }
    if (up.find("120") != std::string::npos || ContainsAnyUpper(up, {"CAN", "RS485", "485"}))
    {
        return 120.0;
    }
    return 100.0;
}

void ChooseGroupClassAndOhms(const std::string&              aPosNet,
                             const std::string&              aNegNet,
                             const std::vector<std::string>& aClassesA,
                             const std::vector<std::string>& aClassesB,
                             std::string&                    aOutClassName,
                             double&                         aOutOhms)
{
    // Prefer an explicit user-chosen differential class name other than the generic "DIFF_PAIR"
    auto findSpecific = [](const std::vector<std::string>& classes) -> std::string
    {
        for (const auto& c : classes)
        {
            if (IsDiffPairDirectiveClassName(c) && ToUpperAsciiLocal(c) != "DIFF_PAIR")
            {
                return c;
            }
        }
        return {};
    };

    std::string specific = findSpecific(aClassesA);
    if (specific.empty())
    {
        specific = findSpecific(aClassesB);
    }
    if (!specific.empty())
    {
        aOutClassName = specific;
        aOutOhms      = InferTargetOhms(specific);
        return;
    }

    const std::string joined = ToUpperAsciiLocal(aPosNet + " " + aNegNet);
    if (ContainsAnyUpper(joined, {"USB"}))
    {
        aOutClassName = "DIFF_90R";
        aOutOhms      = 90.0;
    }
    else if (ContainsAnyUpper(joined, {"PCIE", "SATA", "SAS"}))
    {
        aOutClassName = "DIFF_85R";
        aOutOhms      = 85.0;
    }
    else if (ContainsAnyUpper(joined, {"CAN", "RS485", "485"}))
    {
        aOutClassName = "DIFF_120R";
        aOutOhms      = 120.0;
    }
    else if (ContainsAnyUpper(joined, {"ETH", "RGMII", "SGMII", "MDI", "HDMI", "TMDS",
                                       "LVDS", "MIPI", "CSI", "DSI", "DDR", "SERDES"}))
    {
        aOutClassName = "DIFF_100R";
        aOutOhms      = 100.0;
    }
    else
    {
        aOutClassName = "DIFF_PAIR";
        aOutOhms      = 100.0;
    }
}

std::string SheetPrefixOf(std::string_view aNetName)
{
    const size_t slash = aNetName.find_last_of('/');
    return (slash != std::string_view::npos) ? std::string(aNetName.substr(0, slash + 1))
                                             : std::string();
}

}  // namespace

bool IsDiffPairDirectiveClassName(std::string_view aClassName)
{
    if (aClassName.empty())
    {
        return false;
    }
    const std::string up = ToUpperAsciiLocal(aClassName);
    if (up == "DEFAULT")
    {
        return false;
    }
    return ContainsAnyUpper(up, {"DIFF", "USB", "ETH", "HDMI", "PCIE", "LVDS", "MIPI",
                                 "CAN", "RS485", "SATA", "TMDS", "SERDES", "90R", "100R",
                                 "85R", "120R"}) ||
           up.find("Ω") != std::string::npos;
}

int MatchDiffPairNetSuffix(std::string_view aNetName, std::string& aOutComplement)
{
    aOutComplement.clear();
    if (aNetName.size() < 2)
    {
        return 0;
    }

    // Handle KiCad auto-generated net names like "Net-(U1-D+)" or "Net-(U1-TX_P)"
    if (aNetName.size() > 6 && aNetName.substr(0, 5) == "Net-(" && aNetName.back() == ')')
    {
        const std::string_view inner = aNetName.substr(5, aNetName.size() - 6);
        std::string            compInner;
        const int              pol = MatchLeafSuffix(inner, compInner);
        if (pol != 0)
        {
            aOutComplement = "Net-(" + compInner + ")";
            return pol;
        }
        return 0;
    }

    const size_t           slash  = aNetName.find_last_of('/');
    const std::string_view prefix = (slash != std::string_view::npos)
                                        ? aNetName.substr(0, slash + 1)
                                        : std::string_view();
    const std::string_view leaf   = (slash != std::string_view::npos)
                                        ? aNetName.substr(slash + 1)
                                        : aNetName;

    std::string compLeaf;
    const int   pol = MatchLeafSuffix(leaf, compLeaf);
    if (pol != 0)
    {
        aOutComplement = std::string(prefix) + compLeaf;
    }
    return pol;
}

std::vector<ResolvedDiffPairGroup> BuildDiffPairGroupsFromDirectives(
    const std::vector<std::string>&            aAllBoardNets,
    const std::vector<DiffPairDirectiveInput>& aDirectiveNets)
{
    std::vector<ResolvedDiffPairGroup> out;

    // Build exact + case-insensitive lookup of board nets
    std::unordered_map<std::string, std::string> boardNetByLower;
    boardNetByLower.reserve(aAllBoardNets.size() * 2 + 1);
    for (const auto& n : aAllBoardNets)
    {
        if (!n.empty())
        {
            boardNetByLower.try_emplace(lixteen::util::ToLowerAscii(n), n);
        }
    }

    // Collect board nets carrying at least one diff-pair schematic directive
    std::unordered_map<std::string, std::vector<std::string>> markedClasses;
    std::vector<std::string>                                  markedOrder;

    for (const auto& inp : aDirectiveNets)
    {
        if (inp.net_name.empty())
        {
            continue;
        }
        std::vector<std::string> diffClasses;
        for (const auto& cls : inp.directive_classes)
        {
            if (IsDiffPairDirectiveClassName(cls))
            {
                diffClasses.push_back(cls);
            }
        }
        if (diffClasses.empty())
        {
            continue;
        }

        // Resolve canonical net name present on the PCB (supporting "/NET" <-> "NET" seamlessly)
        std::string canonical;
        auto        itExact = boardNetByLower.find(lixteen::util::ToLowerAscii(inp.net_name));
        if (itExact != boardNetByLower.end())
        {
            canonical = itExact->second;
        }
        else if (!inp.net_name.empty() && inp.net_name.front() == '/')
        {
            auto itNoSlash = boardNetByLower.find(lixteen::util::ToLowerAscii(inp.net_name.substr(1)));
            if (itNoSlash != boardNetByLower.end())
            {
                canonical = itNoSlash->second;
            }
        }
        else
        {
            auto itSlash = boardNetByLower.find(lixteen::util::ToLowerAscii("/" + inp.net_name));
            if (itSlash != boardNetByLower.end())
            {
                canonical = itSlash->second;
            }
        }

        if (canonical.empty())
        {
            continue;
        }

        auto& vec = markedClasses[canonical];
        if (vec.empty())
        {
            markedOrder.push_back(canonical);
        }
        for (const auto& c : diffClasses)
        {
            if (std::find(vec.begin(), vec.end(), c) == vec.end())
            {
                vec.push_back(c);
            }
        }
    }

    if (markedOrder.empty())
    {
        return out;
    }

    std::sort(markedOrder.begin(), markedOrder.end(),
              [](const std::string& a, const std::string& b)
              {
                  return lixteen::workbench::NaturalCompareAscii(a, b) < 0;
              });

    std::unordered_map<std::string, std::string> markedByLower;
    for (const auto& n : markedOrder)
    {
        markedByLower[lixteen::util::ToLowerAscii(n)] = n;
    }

    std::unordered_set<std::string> paired;
    auto addPair = [&](const std::string& aPos, const std::string& aNeg, bool aNonStandard)
    {
        if (aPos.empty() || aNeg.empty() || aPos == aNeg)
        {
            return;
        }
        if (paired.count(aPos) || paired.count(aNeg))
        {
            return;
        }
        paired.insert(aPos);
        paired.insert(aNeg);

        ResolvedDiffPairGroup grp;
        grp.pos_net                        = aPos;
        grp.neg_net                        = aNeg;
        grp.from_explicit_nonstandard_pair = aNonStandard;

        const std::vector<std::string> emptyCls;
        const auto                     itA = markedClasses.find(aPos);
        const auto                     itB = markedClasses.find(aNeg);
        ChooseGroupClassAndOhms(aPos, aNeg,
                                itA != markedClasses.end() ? itA->second : emptyCls,
                                itB != markedClasses.end() ? itB->second : emptyCls,
                                grp.group_class_name, grp.target_ohms);
        out.push_back(std::move(grp));
    };

    // Pass 1: Both nets carry diff-pair symbols AND have complementary suffixes
    for (const auto& net : markedOrder)
    {
        if (paired.count(net))
        {
            continue;
        }
        std::string comp;
        const int   pol = MatchDiffPairNetSuffix(net, comp);
        if (pol == 0 || comp.empty())
        {
            continue;
        }
        auto it = markedByLower.find(lixteen::util::ToLowerAscii(comp));
        if (it != markedByLower.end() && !paired.count(it->second))
        {
            if (pol > 0)
                addPair(net, it->second, false);
            else
                addPair(it->second, net, false);
        }
    }

    // Pass 2: One net carries a diff-pair symbol AND its natural complement exists on the board
    for (const auto& net : markedOrder)
    {
        if (paired.count(net))
        {
            continue;
        }
        std::string comp;
        const int   pol = MatchDiffPairNetSuffix(net, comp);
        if (pol == 0 || comp.empty())
        {
            continue;
        }
        auto it = boardNetByLower.find(lixteen::util::ToLowerAscii(comp));
        if (it != boardNetByLower.end() && !paired.count(it->second))
        {
            if (pol > 0)
                addPair(net, it->second, false);
            else
                addPair(it->second, net, false);
        }
    }

    // Pass 3: Remaining unpaired marked nets without standard +/- or P/N suffixes
    // (e.g., two unnamed wires Net-(U1-Pad3) & Net-(U1-Pad4), or SIG_A & SIG_B)
    std::map<std::string, std::vector<std::string>> buckets;
    for (const auto& net : markedOrder)
    {
        if (paired.count(net))
        {
            continue;
        }
        std::string clsKey = "DIFF_PAIR";
        const auto  it     = markedClasses.find(net);
        if (it != markedClasses.end() && !it->second.empty())
        {
            clsKey = ToUpperAsciiLocal(it->second.front());
        }
        buckets[SheetPrefixOf(net) + "\x1f" + clsKey].push_back(net);
    }

    for (auto& [bKey, members] : buckets)
    {
        (void)bKey;
        std::sort(members.begin(), members.end(),
                  [](const std::string& a, const std::string& b)
                  {
                      return lixteen::workbench::NaturalCompareAscii(a, b) < 0;
                  });
        for (size_t i = 0; i + 1 < members.size(); i += 2)
        {
            addPair(members[i], members[i + 1], true);
        }
    }

    return out;
}

}  // namespace lixteen::pcb
