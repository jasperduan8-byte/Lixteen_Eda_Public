#include "lixteen/pcb/modular_layout_engine.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <limits>
#include <queue>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace lixteen::pcb
{

namespace
{

constexpr double kPi = 3.14159265358979323846;

std::string ToUpperAscii(std::string_view aS)
{
    std::string out(aS);
    for (char& ch : out)
    {
        if (static_cast<unsigned char>(ch) < 128)
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::string ExtractRefPrefix(std::string_view aRef)
{
    std::string pfx;
    for (char ch : aRef)
    {
        if (std::isalpha(static_cast<unsigned char>(ch)))
            pfx.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        else if (!pfx.empty())
            break;
    }
    return pfx;
}

int ExtractRefNumber(std::string_view aRef)
{
    int num = 0;
    bool inNum = false;
    for (char ch : aRef)
    {
        if (std::isdigit(static_cast<unsigned char>(ch)))
        {
            inNum = true;
            num = num * 10 + (ch - '0');
        }
        else if (inNum)
        {
            break;
        }
    }
    return inNum ? num : 999999;
}

std::string ShortFpName(std::string_view aFpId)
{
    const size_t col = aFpId.rfind(':');
    const std::string_view base = (col == std::string_view::npos) ? aFpId : aFpId.substr(col + 1);
    return ToUpperAscii(base);
}

std::string NormalizeValKey(std::string_view aVal)
{
    std::string out;
    for (char ch : aVal)
    {
        if (!std::isspace(static_cast<unsigned char>(ch)))
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    }
    return out;
}

double NormalizeAngleDeg(double aDeg)
{
    double r = std::fmod(aDeg, 360.0);
    if (r < 0.0) r += 360.0;
    if (std::fabs(r - 360.0) < 1e-4 || std::fabs(r) < 1e-4) r = 0.0;
    return r;
}

/// Applies mirror (horizontal X flip when flipping PCB Top<->Bottom) then CCW/CW rotation
/// in KiCad PCB coordinates (+X right, +Y down, positive orientation = CCW in screen/board).
std::pair<double, double> TransformPointMm(double aRelX, double aRelY, double aRotDeg, bool aMirrorBottom)
{
    double x = aMirrorBottom ? -aRelX : aRelX;
    double y = aRelY;
    // In KiCad PCB (+X right, +Y down), positive footprint angle rotates counter-clockwise visually:
    // x' = x*cos(a) + y*sin(a), y' = -x*sin(a) + y*cos(a)
    const double rad = aRotDeg * kPi / 180.0;
    const double c   = std::cos(rad);
    const double s   = std::sin(rad);
    return {x * c + y * s, -x * s + y * c};
}

int MapCopperLayer(int aLayerId, bool aMirrorBottom, int aTopCu, int aBotCu)
{
    if (!aMirrorBottom) return aLayerId;
    if (aLayerId == aTopCu) return aBotCu;
    if (aLayerId == aBotCu) return aTopCu;
    return aLayerId;
}

int AnchorPriorityScore(const ModFootprintSnap& aFp)
{
    const std::string pfx = ExtractRefPrefix(aFp.ref);
    int score = static_cast<int>(aFp.pad_nets.size()) * 10;
    if (pfx == "U" || pfx == "IC") score += 200;
    else if (pfx == "Q" || pfx == "M" || pfx == "T") score += 120;
    else if (pfx == "J" || pfx == "CN" || pfx == "CON" || pfx == "P") score += 100;
    else if (pfx == "L") score += 80;
    else if (pfx == "D" || pfx == "LED" || pfx == "TVS") score += 50;
    return score;
}

double ComponentSimilarityScore(const ModFootprintSnap& aSlot, const ModFootprintSnap& aCand)
{
    const std::string pfxA = ExtractRefPrefix(aSlot.ref);
    const std::string pfxB = ExtractRefPrefix(aCand.ref);
    const std::string fpA  = ShortFpName(aSlot.footprint_id);
    const std::string fpB  = ShortFpName(aCand.footprint_id);
    const std::string valA = NormalizeValKey(aSlot.value);
    const std::string valB = NormalizeValKey(aCand.value);

    // Hard prefix compatibility check (e.g. never match a resistor R to an IC U)
    if (!pfxA.empty() && !pfxB.empty() && pfxA != pfxB)
    {
        // Allow U <-> IC, J <-> CN/P, D <-> LED/TVS
        auto normFamily = [](const std::string& p) -> std::string {
            if (p == "IC") return "U";
            if (p == "CN" || p == "CON" || p == "P" || p == "XS") return "J";
            if (p == "LED" || p == "TVS" || p == "ZD") return "D";
            if (p == "M") return "Q";
            return p;
        };
        if (normFamily(pfxA) != normFamily(pfxB))
            return -1.0;
    }

    // Pad count must be close (exact for ICs / multi-pin parts)
    const int padsA = static_cast<int>(aSlot.pad_nets.size());
    const int padsB = static_cast<int>(aCand.pad_nets.size());
    if (padsA >= 3 && padsB >= 3 && padsA != padsB)
        return -1.0;

    double score = 0.0;
    if (!fpA.empty() && fpA == fpB)
        score += 50.0;
    else if (!fpA.empty() && !fpB.empty() && (fpA.find(fpB) != std::string::npos || fpB.find(fpA) != std::string::npos))
        score += 32.0;
    else if (padsA == padsB && padsA > 0)
        score += 12.0;
    else
        return -1.0;

    if (!valA.empty() && valA == valB)
        score += 40.0;
    else if (!valA.empty() && !valB.empty() && (valA.find(valB) != std::string::npos || valB.find(valA) != std::string::npos))
        score += 18.0;

    if (padsA == padsB)
        score += 10.0;

    return score;
}

std::string MakeSlugId(std::string_view aName)
{
    std::string out;
    for (unsigned char ch : aName)
    {
        if (std::isalnum(ch))
            out.push_back(static_cast<char>(std::tolower(ch)));
        else if (ch == ' ' || ch == '-' || ch == '_')
        {
            if (!out.empty() && out.back() != '_') out.push_back('_');
        }
    }
    if (out.empty()) out = "module";
    const std::time_t now = std::time(nullptr);
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "_%lld", static_cast<long long>(now));
    return out + buf;
}

std::string SanitizeFilename(std::string_view aId)
{
    std::string out;
    for (unsigned char ch : aId)
    {
        if (std::isalnum(ch) || ch == '_' || ch == '-')
            out.push_back(static_cast<char>(ch));
        else
            out.push_back('_');
    }
    if (out.empty()) out = "module";
    return out + ".lxmod.json";
}

}  // namespace

bool IsGlobalPowerOrGroundNet(std::string_view aNetName)
{
    if (aNetName.empty()) return false;
    std::string u = ToUpperAscii(aNetName);
    // Strip leading hierarchical slash '/'
    while (!u.empty() && u.front() == '/') u.erase(u.begin());
    if (u.empty()) return false;

    if (u == "GND" || u == "PGND" || u == "AGND" || u == "DGND" || u == "SGND" ||
        u == "GNDD" || u == "GNDA" || u == "GNDP" || u == "VSS" || u == "VEE" ||
        u == "EARTH" || u == "PE" || u == "CHASSIS" || u == "0V")
        return true;

    if (u.rfind("GND", 0) == 0 || (u.size() >= 4 && u.compare(u.size() - 3, 3, "GND") == 0))
        return true;

    if (u == "VCC" || u == "VDD" || u == "VBUS" || u == "VBAT" || u == "VSYS" || u == "VIN" ||
        u == "AVCC" || u == "DVCC" || u == "AVDD" || u == "DVDD" || u == "VDDIO" || u == "VREF")
        return true;

    if (u.front() == '+' || u.front() == '-')
    {
        if (u.find('V') != std::string::npos) return true;
    }
    if (u.rfind("3V3", 0) == 0 || u.rfind("5V", 0) == 0 || u.rfind("12V", 0) == 0 ||
        u.rfind("24V", 0) == 0 || u.rfind("1V8", 0) == 0 || u.rfind("2V5", 0) == 0)
        return true;

    return false;
}

ModularTemplate BuildNormalizedModularTemplate(
    const std::string&                   aName,
    const std::string&                   aCategory,
    const std::vector<ModFootprintSnap>& aFootprints,
    const std::vector<ModTrackSnap>&     aTracks,
    const std::vector<ModViaSnap>&       aVias,
    const std::vector<ModZoneSnap>&      aZones)
{
    ModularTemplate tpl;
    tpl.id       = MakeSlugId(aName);
    tpl.name     = aName.empty() ? "未命名模块" : aName;
    tpl.category = aCategory.empty() ? "常用模块" : aCategory;

    if (aFootprints.empty())
        return tpl;

    // 1. Choose anchor footprint (highest priority score: IC > Inductor/Connector > Passive)
    int bestIdx = 0;
    int bestScore = AnchorPriorityScore(aFootprints[0]);
    for (int i = 1; i < static_cast<int>(aFootprints.size()); ++i)
    {
        const int sc = AnchorPriorityScore(aFootprints[i]);
        if (sc > bestScore)
        {
            bestScore = sc;
            bestIdx   = i;
        }
    }
    tpl.anchor_slot_idx = bestIdx;

    const double ax = aFootprints[bestIdx].x_mm;
    const double ay = aFootprints[bestIdx].y_mm;

    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
    auto expand = [&](double x, double y) {
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
    };

    tpl.footprints.reserve(aFootprints.size());
    for (const auto& fp : aFootprints)
    {
        ModFootprintSnap rel = fp;
        rel.x_mm -= ax;
        rel.y_mm -= ay;
        expand(rel.x_mm - rel.bbox_w_mm * 0.5, rel.y_mm - rel.bbox_h_mm * 0.5);
        expand(rel.x_mm + rel.bbox_w_mm * 0.5, rel.y_mm + rel.bbox_h_mm * 0.5);
        tpl.footprints.push_back(std::move(rel));
    }

    tpl.tracks.reserve(aTracks.size());
    for (const auto& t : aTracks)
    {
        ModTrackSnap rel = t;
        rel.x1_mm    -= ax;
        rel.y1_mm    -= ay;
        rel.x2_mm    -= ax;
        rel.y2_mm    -= ay;
        rel.mid_x_mm -= ax;
        rel.mid_y_mm -= ay;
        expand(rel.x1_mm, rel.y1_mm);
        expand(rel.x2_mm, rel.y2_mm);
        tpl.tracks.push_back(std::move(rel));
    }

    tpl.vias.reserve(aVias.size());
    for (const auto& v : aVias)
    {
        ModViaSnap rel = v;
        rel.x_mm -= ax;
        rel.y_mm -= ay;
        expand(rel.x_mm, rel.y_mm);
        tpl.vias.push_back(std::move(rel));
    }

    tpl.zones.reserve(aZones.size());
    for (const auto& z : aZones)
    {
        ModZoneSnap rel = z;
        for (auto& pt : rel.outline_mm)
        {
            pt.first  -= ax;
            pt.second -= ay;
            expand(pt.first, pt.second);
        }
        for (auto& hole : rel.holes_mm)
        {
            for (auto& pt : hole)
            {
                pt.first  -= ax;
                pt.second -= ay;
            }
        }
        tpl.zones.push_back(std::move(rel));
    }

    tpl.bbox_w_mm = (maxX > minX) ? std::max(2.0, maxX - minX) : 10.0;
    tpl.bbox_h_mm = (maxY > minY) ? std::max(2.0, maxY - minY) : 10.0;
    return tpl;
}

std::vector<ModularChannelMatch> MatchTemplateAgainstBoard(
    const ModularTemplate&               aTemplate,
    const std::vector<ModFootprintSnap>& aBoardFootprints,
    const std::vector<std::string>&      aExcludeRefs)
{
    std::vector<ModularChannelMatch> results;
    if (aTemplate.footprints.empty() || aBoardFootprints.empty())
        return results;

    const int nSlots = static_cast<int>(aTemplate.footprints.size());
    const int anchorIdx = std::clamp(aTemplate.anchor_slot_idx, 0, nSlots - 1);
    const ModFootprintSnap& anchorSlot = aTemplate.footprints[anchorIdx];

    std::unordered_set<std::string> usedRefs(aExcludeRefs.begin(), aExcludeRefs.end());

    // Build lookup by ref
    std::unordered_map<std::string, size_t> refToBoardIdx;
    for (size_t i = 0; i < aBoardFootprints.size(); ++i)
        refToBoardIdx[aBoardFootprints[i].ref] = i;

    // ------------------------------------------------------------------------
    // Engine 1: Hierarchical Sheet Matching (exact sub-sheet instance parity)
    // ------------------------------------------------------------------------
    if (!anchorSlot.sheetfile.empty())
    {
        std::map<std::string, std::vector<size_t>> sheetPathToFps;
        for (size_t i = 0; i < aBoardFootprints.size(); ++i)
        {
            const auto& bf = aBoardFootprints[i];
            if (usedRefs.count(bf.ref)) continue;
            if (bf.sheetfile == anchorSlot.sheetfile && !bf.sheetpath.empty() && bf.sheetpath != anchorSlot.sheetpath)
            {
                sheetPathToFps[bf.sheetpath].push_back(i);
            }
        }

        for (const auto& [sp, fpIdxs] : sheetPathToFps)
        {
            ModularChannelMatch m;
            m.match_method = "hierarchical_sheet";
            m.total_slots  = nSlots;
            std::unordered_set<size_t> takenLocal;

            // Pass 1: exact leaf_uuid match
            for (int si = 0; si < nSlots; ++si)
            {
                const auto& slot = aTemplate.footprints[si];
                if (slot.leaf_uuid.empty()) continue;
                for (size_t bi : fpIdxs)
                {
                    if (takenLocal.count(bi)) continue;
                    if (!aBoardFootprints[bi].leaf_uuid.empty() &&
                        aBoardFootprints[bi].leaf_uuid == slot.leaf_uuid)
                    {
                        m.slot_to_ref[si] = aBoardFootprints[bi].ref;
                        takenLocal.insert(bi);
                        break;
                    }
                }
            }

            // Pass 2: best similarity match inside same sheet instance
            for (int si = 0; si < nSlots; ++si)
            {
                if (m.slot_to_ref.count(si)) continue;
                double bestSc = -1.0;
                size_t bestBi = std::string::npos;
                for (size_t bi : fpIdxs)
                {
                    if (takenLocal.count(bi)) continue;
                    const double sc = ComponentSimilarityScore(aTemplate.footprints[si], aBoardFootprints[bi]);
                    if (sc > bestSc)
                    {
                        bestSc = sc;
                        bestBi = bi;
                    }
                }
                if (bestBi != std::string::npos && bestSc >= 20.0)
                {
                    m.slot_to_ref[si] = aBoardFootprints[bestBi].ref;
                    takenLocal.insert(bestBi);
                }
            }

            if (m.slot_to_ref.count(anchorIdx) && static_cast<int>(m.slot_to_ref.size()) >= std::max(1, (nSlots + 1) / 2))
            {
                m.matched_count = static_cast<int>(m.slot_to_ref.size());
                m.confidence    = static_cast<double>(m.matched_count) / static_cast<double>(nSlots);
                m.anchor_ref    = m.slot_to_ref[anchorIdx];
                const auto& abf = aBoardFootprints[refToBoardIdx[m.anchor_ref]];
                m.anchor_cur_x_mm = abf.x_mm;
                m.anchor_cur_y_mm = abf.y_mm;
                m.label = "通道 " + m.anchor_ref;
                for (const auto& [si, r] : m.slot_to_ref)
                    usedRefs.insert(r);
                results.push_back(std::move(m));
            }
        }
    }

    // ------------------------------------------------------------------------
    // Engine 2: Flat Schematic Graph-Topology Auto-Matching
    // ------------------------------------------------------------------------
    // Precompute source internal net adjacency: slot_a -> list of (pad_a, slot_b, pad_b, net_name)
    struct SlotEdge
    {
        int         other_slot = -1;
        std::string my_pad;
        std::string other_pad;
        std::string src_net;
        bool        is_global = false;
    };
    std::vector<std::vector<SlotEdge>> slotAdj(nSlots);
    for (int i = 0; i < nSlots; ++i)
    {
        for (const auto& [pA, netA] : aTemplate.footprints[i].pad_nets)
        {
            if (netA.empty()) continue;
            const bool isGlob = IsGlobalPowerOrGroundNet(netA);
            for (int j = 0; j < nSlots; ++j)
            {
                if (i == j) continue;
                for (const auto& [pB, netB] : aTemplate.footprints[j].pad_nets)
                {
                    if (netA == netB)
                    {
                        slotAdj[i].push_back({j, pA, pB, netA, isGlob});
                    }
                }
            }
        }
    }

    // Precompute board net -> list of (boardIdx, padNum)
    std::unordered_map<std::string, std::vector<std::pair<size_t, std::string>>> boardNetToPins;
    for (size_t bi = 0; bi < aBoardFootprints.size(); ++bi)
    {
        for (const auto& [pNum, netNm] : aBoardFootprints[bi].pad_nets)
        {
            if (!netNm.empty())
                boardNetToPins[netNm].emplace_back(bi, pNum);
        }
    }

    // Find all candidate anchor footprints on the board
    std::vector<std::pair<double, size_t>> anchorCandidates;
    for (size_t bi = 0; bi < aBoardFootprints.size(); ++bi)
    {
        if (usedRefs.count(aBoardFootprints[bi].ref)) continue;
        const double sc = ComponentSimilarityScore(anchorSlot, aBoardFootprints[bi]);
        if (sc >= 30.0)
            anchorCandidates.emplace_back(sc, bi);
    }
    std::sort(anchorCandidates.begin(), anchorCandidates.end(),
              [&](const auto& a, const auto& b) {
                  if (std::fabs(a.first - b.first) > 1e-3) return a.first > b.first;
                  return ExtractRefNumber(aBoardFootprints[a.second].ref) <
                         ExtractRefNumber(aBoardFootprints[b.second].ref);
              });

    for (const auto& [ancScore, ancBi] : anchorCandidates)
    {
        if (usedRefs.count(aBoardFootprints[ancBi].ref)) continue;

        ModularChannelMatch m;
        m.match_method = "topology_graph";
        m.total_slots  = nSlots;
        m.anchor_ref   = aBoardFootprints[ancBi].ref;
        m.anchor_cur_x_mm = aBoardFootprints[ancBi].x_mm;
        m.anchor_cur_y_mm = aBoardFootprints[ancBi].y_mm;

        std::map<int, size_t> slotToBi;
        std::unordered_set<size_t> localUsedBi;
        slotToBi[anchorIdx] = ancBi;
        localUsedBi.insert(ancBi);

        // Iteratively expand matched slots using non-global net topology first, then global net + proximity
        bool progressed = true;
        while (progressed && static_cast<int>(slotToBi.size()) < nSlots)
        {
            progressed = false;
            int    bestSlot = -1;
            size_t bestBi   = std::string::npos;
            double bestScore = -1.0;

            for (int si = 0; si < nSlots; ++si)
            {
                if (slotToBi.count(si)) continue;

                // Gather board candidates connected via non-global nets to already-matched slots
                std::unordered_map<size_t, double> candTopoBonus;
                for (const auto& edge : slotAdj[si])
                {
                    auto itMatched = slotToBi.find(edge.other_slot);
                    if (itMatched == slotToBi.end()) continue;
                    const auto& matchedFp = aBoardFootprints[itMatched->second];
                    auto itPadNet = matchedFp.pad_nets.find(edge.other_pad);
                    if (itPadNet == matchedFp.pad_nets.end() || itPadNet->second.empty()) continue;

                    const std::string& dstNet = itPadNet->second;
                    auto itNetPins = boardNetToPins.find(dstNet);
                    if (itNetPins == boardNetToPins.end()) continue;

                    for (const auto& [candBi, candPad] : itNetPins->second)
                    {
                        if (localUsedBi.count(candBi) || usedRefs.count(aBoardFootprints[candBi].ref))
                            continue;
                        double bonus = edge.is_global ? 8.0 : 90.0;
                        if (candPad == edge.my_pad)
                            bonus += edge.is_global ? 4.0 : 25.0;
                        candTopoBonus[candBi] += bonus;
                    }
                }

                for (const auto& [candBi, topoBonus] : candTopoBonus)
                {
                    const double sim = ComponentSimilarityScore(aTemplate.footprints[si], aBoardFootprints[candBi]);
                    if (sim < 12.0) continue;
                    const double total = sim + topoBonus;
                    if (total > bestScore)
                    {
                        bestScore = total;
                        bestSlot  = si;
                        bestBi    = candBi;
                    }
                }
            }

            if (bestSlot >= 0 && bestBi != std::string::npos)
            {
                slotToBi[bestSlot] = bestBi;
                localUsedBi.insert(bestBi);
                progressed = true;
            }
        }

        // Accept match if >= 50% slots matched (or 100% for single-component template)
        const int matched = static_cast<int>(slotToBi.size());
        const int minReq  = (nSlots <= 2) ? nSlots : std::max(2, (nSlots + 1) / 2);
        if (matched >= minReq)
        {
            for (const auto& [si, bi] : slotToBi)
            {
                m.slot_to_ref[si] = aBoardFootprints[bi].ref;
                usedRefs.insert(aBoardFootprints[bi].ref);
            }
            m.matched_count = matched;
            m.confidence    = static_cast<double>(matched) / static_cast<double>(nSlots);
            m.label         = "通道 " + m.anchor_ref;
            results.push_back(std::move(m));
        }
    }

    // Sort matches cleanly by natural anchor ref number
    std::sort(results.begin(), results.end(),
              [](const ModularChannelMatch& a, const ModularChannelMatch& b) {
                  return ExtractRefNumber(a.anchor_ref) < ExtractRefNumber(b.anchor_ref);
              });
    return results;
}

std::map<std::string, std::string> BuildSafeNetRemap(
    const ModularTemplate&               aTemplate,
    const ModularChannelMatch&           aMatch,
    const std::vector<ModFootprintSnap>& aBoardFootprints)
{
    std::unordered_map<std::string, const ModFootprintSnap*> refMap;
    for (const auto& bf : aBoardFootprints)
        refMap[bf.ref] = &bf;

    // Vote table: srcNet -> {dstNet -> count}
    std::map<std::string, std::map<std::string, int>> votes;
    for (const auto& [slotIdx, targetRef] : aMatch.slot_to_ref)
    {
        if (slotIdx < 0 || slotIdx >= static_cast<int>(aTemplate.footprints.size()))
            continue;
        auto itFp = refMap.find(targetRef);
        if (itFp == refMap.end())
            continue;
        const ModFootprintSnap& srcSlot = aTemplate.footprints[slotIdx];
        const ModFootprintSnap& dstFp   = *itFp->second;

        for (const auto& [padNum, srcNet] : srcSlot.pad_nets)
        {
            if (srcNet.empty()) continue;
            auto itDstPad = dstFp.pad_nets.find(padNum);
            if (itDstPad != dstFp.pad_nets.end() && !itDstPad->second.empty())
            {
                votes[srcNet][itDstPad->second] += 1;
            }
        }
    }

    std::map<std::string, std::string> remap;
    for (const auto& [srcNet, dstCounts] : votes)
    {
        if (dstCounts.size() == 1)
        {
            remap[srcNet] = dstCounts.begin()->first;
        }
        else if (dstCounts.size() > 1)
        {
            // Pick clear majority only if strictly dominant (>= 2x runner-up), else omit to prevent shorts
            int bestC = 0, secondC = 0;
            std::string bestNet;
            for (const auto& [dn, cnt] : dstCounts)
            {
                if (cnt > bestC)
                {
                    secondC = bestC;
                    bestC   = cnt;
                    bestNet = dn;
                }
                else if (cnt > secondC)
                {
                    secondC = cnt;
                }
            }
            if (bestC >= 2 && bestC >= secondC * 2)
                remap[srcNet] = bestNet;
        }
    }

    // Ensure global power/ground rails referenced by template tracks/zones remain mapped when present on board
    std::unordered_set<std::string> boardNets;
    for (const auto& bf : aBoardFootprints)
        for (const auto& [p, nn] : bf.pad_nets)
            if (!nn.empty()) boardNets.insert(nn);

    auto ensureGlobal = [&](const std::string& aNet) {
        if (!aNet.empty() && remap.find(aNet) == remap.end() &&
            IsGlobalPowerOrGroundNet(aNet) && boardNets.count(aNet))
        {
            remap[aNet] = aNet;
        }
    };
    for (const auto& t : aTemplate.tracks) ensureGlobal(t.net_name);
    for (const auto& v : aTemplate.vias)   ensureGlobal(v.net_name);
    for (const auto& z : aTemplate.zones)  ensureGlobal(z.net_name);

    return remap;
}

std::vector<ModularReuseTargetPlan> BuildModularReusePlans(
    const ModularTemplate&                  aTemplate,
    const std::vector<ModularChannelMatch>& aSelectedMatches,
    const std::vector<ModFootprintSnap>&    aBoardFootprints,
    const ModularReuseOptions&              aOptions,
    int                                     aTopCuLayerId,
    int                                     aBotCuLayerId)
{
    std::vector<ModularReuseTargetPlan> plans;
    if (aTemplate.footprints.empty() || aSelectedMatches.empty())
        return plans;

    const double stepX = std::max(4.0, aTemplate.bbox_w_mm) + std::max(1.0, aOptions.gap_mm);
    const double stepY = std::max(4.0, aTemplate.bbox_h_mm) + std::max(1.0, aOptions.gap_mm);
    const int    cols  = std::max(1, aOptions.grid_cols);

    for (size_t mi = 0; mi < aSelectedMatches.size(); ++mi)
    {
        const ModularChannelMatch& match = aSelectedMatches[mi];
        ModularReuseTargetPlan plan;
        plan.group_name = aTemplate.name + " · " + match.anchor_ref;
        plan.net_remap  = BuildSafeNetRemap(aTemplate, match, aBoardFootprints);

        double targetAnchorX = aOptions.origin_x_mm;
        double targetAnchorY = aOptions.origin_y_mm;

        if (aOptions.arrange_mode == ModularArrangeMode::InPlaceOnAnchor)
        {
            targetAnchorX = match.anchor_cur_x_mm;
            targetAnchorY = match.anchor_cur_y_mm;
        }
        else if (aOptions.arrange_mode == ModularArrangeMode::Grid2D)
        {
            // Slot 0 is source module at (origin_x, origin_y); matches occupy index 1..N
            const int cellIdx = static_cast<int>(mi) + 1;
            const int c       = cellIdx % cols;
            const int r       = cellIdx / cols;
            targetAnchorX     = aOptions.origin_x_mm + c * stepX;
            targetAnchorY     = aOptions.origin_y_mm + r * stepY;
        }
        else  // RowArray
        {
            targetAnchorX = aOptions.origin_x_mm + static_cast<double>(mi + 1) * stepX;
            targetAnchorY = aOptions.origin_y_mm;
        }

        // 1. Footprints
        for (const auto& [slotIdx, dstRef] : match.slot_to_ref)
        {
            if (slotIdx < 0 || slotIdx >= static_cast<int>(aTemplate.footprints.size()))
                continue;
            const ModFootprintSnap& src = aTemplate.footprints[slotIdx];
            const auto [dx, dy] = TransformPointMm(src.x_mm, src.y_mm, aOptions.rotation_deg, aOptions.mirror_bottom);

            PlannedFootprintPlacement fp;
            fp.ref          = dstRef;
            fp.x_mm         = targetAnchorX + dx;
            fp.y_mm         = targetAnchorY + dy;
            fp.bottom_layer = aOptions.mirror_bottom ? !src.bottom_layer : src.bottom_layer;
            const double baseRot = aOptions.mirror_bottom ? NormalizeAngleDeg(180.0 - src.rot_deg) : src.rot_deg;
            fp.rot_deg      = NormalizeAngleDeg(baseRot + aOptions.rotation_deg);
            fp.sync_silk    = aOptions.sync_silk;
            const auto [rx, ry] = TransformPointMm(src.ref_rel_x_mm, src.ref_rel_y_mm, aOptions.rotation_deg, aOptions.mirror_bottom);
            const auto [vx, vy] = TransformPointMm(src.val_rel_x_mm, src.val_rel_y_mm, aOptions.rotation_deg, aOptions.mirror_bottom);
            fp.ref_rel_x_mm = rx;
            fp.ref_rel_y_mm = ry;
            fp.ref_rot_deg  = NormalizeAngleDeg(src.ref_rot_deg + aOptions.rotation_deg);
            fp.val_rel_x_mm = vx;
            fp.val_rel_y_mm = vy;
            fp.val_rot_deg  = NormalizeAngleDeg(src.val_rot_deg + aOptions.rotation_deg);
            plan.footprints.push_back(std::move(fp));
        }

        // 2. Tracks & Arcs (with strict safe net remapping)
        if (aOptions.copy_tracks)
        {
            for (const auto& t : aTemplate.tracks)
            {
                std::string dstNet;
                if (!t.net_name.empty())
                {
                    auto itN = plan.net_remap.find(t.net_name);
                    if (itN == plan.net_remap.end())
                    {
                        ++plan.skipped_ambiguous_tracks;
                        continue;  // Never copy track onto wrong net!
                    }
                    dstNet = itN->second;
                }
                const auto [x1, y1] = TransformPointMm(t.x1_mm, t.y1_mm, aOptions.rotation_deg, aOptions.mirror_bottom);
                const auto [x2, y2] = TransformPointMm(t.x2_mm, t.y2_mm, aOptions.rotation_deg, aOptions.mirror_bottom);
                const auto [mx, my] = TransformPointMm(t.mid_x_mm, t.mid_y_mm, aOptions.rotation_deg, aOptions.mirror_bottom);

                ModTrackSnap nt = t;
                nt.x1_mm    = targetAnchorX + x1;
                nt.y1_mm    = targetAnchorY + y1;
                nt.x2_mm    = targetAnchorX + x2;
                nt.y2_mm    = targetAnchorY + y2;
                nt.mid_x_mm = targetAnchorX + mx;
                nt.mid_y_mm = targetAnchorY + my;
                nt.layer_id = MapCopperLayer(t.layer_id, aOptions.mirror_bottom, aTopCuLayerId, aBotCuLayerId);
                nt.net_name = dstNet;
                plan.tracks.push_back(std::move(nt));
            }
        }

        // 3. Vias
        if (aOptions.copy_vias)
        {
            for (const auto& v : aTemplate.vias)
            {
                std::string dstNet;
                if (!v.net_name.empty())
                {
                    auto itN = plan.net_remap.find(v.net_name);
                    if (itN == plan.net_remap.end())
                        continue;
                    dstNet = itN->second;
                }
                const auto [vx, vy] = TransformPointMm(v.x_mm, v.y_mm, aOptions.rotation_deg, aOptions.mirror_bottom);
                ModViaSnap nv = v;
                nv.x_mm     = targetAnchorX + vx;
                nv.y_mm     = targetAnchorY + vy;
                nv.net_name = dstNet;
                plan.vias.push_back(std::move(nv));
            }
        }

        // 4. Local Copper Zones
        if (aOptions.copy_zones)
        {
            for (const auto& z : aTemplate.zones)
            {
                std::string dstNet;
                if (!z.net_name.empty())
                {
                    auto itN = plan.net_remap.find(z.net_name);
                    if (itN == plan.net_remap.end())
                        continue;
                    dstNet = itN->second;
                }
                ModZoneSnap nz = z;
                nz.layer_id = MapCopperLayer(z.layer_id, aOptions.mirror_bottom, aTopCuLayerId, aBotCuLayerId);
                nz.net_name = dstNet;
                for (auto& pt : nz.outline_mm)
                {
                    const auto [px, py] = TransformPointMm(pt.first, pt.second, aOptions.rotation_deg, aOptions.mirror_bottom);
                    pt = {targetAnchorX + px, targetAnchorY + py};
                }
                for (auto& hole : nz.holes_mm)
                {
                    for (auto& pt : hole)
                    {
                        const auto [px, py] = TransformPointMm(pt.first, pt.second, aOptions.rotation_deg, aOptions.mirror_bottom);
                        pt = {targetAnchorX + px, targetAnchorY + py};
                    }
                }
                plan.zones.push_back(std::move(nz));
            }
        }

        plans.push_back(std::move(plan));
    }

    return plans;
}

std::vector<FunctionalClusterBlock> ComputeFunctionalClusters(
    const std::vector<ModFootprintSnap>& aBoardFootprints,
    double                               aOriginXMm,
    double                               aOriginYMm,
    double                               aBlockGapMm)
{
    std::vector<FunctionalClusterBlock> blocks;
    if (aBoardFootprints.empty())
        return blocks;

    // 1. Check if board has multiple distinct hierarchical sheetpaths
    std::map<std::string, std::vector<size_t>> sheetGroups;
    for (size_t i = 0; i < aBoardFootprints.size(); ++i)
    {
        const std::string key = !aBoardFootprints[i].sheetpath.empty()
                                    ? aBoardFootprints[i].sheetpath
                                    : aBoardFootprints[i].sheetfile;
        if (!key.empty())
            sheetGroups[key].push_back(i);
    }

    std::vector<std::pair<std::string, std::vector<size_t>>> rawClusters;
    if (sheetGroups.size() >= 2)
    {
        int idx = 1;
        for (const auto& [sk, idxs] : sheetGroups)
        {
            std::string nm = aBoardFootprints[idxs[0]].sheetfile;
            if (nm.empty()) nm = "子模块 " + std::to_string(idx);
            else
            {
                const size_t dot = nm.rfind('.');
                if (dot != std::string::npos) nm = nm.substr(0, dot);
                nm += " #" + std::to_string(idx);
            }
            rawClusters.emplace_back(nm, idxs);
            ++idx;
        }
    }
    else
    {
        // 2. Flat schematic: connected components over non-power/ground signal nets
        const size_t n = aBoardFootprints.size();
        std::unordered_map<std::string, std::vector<size_t>> netToFps;
        for (size_t i = 0; i < n; ++i)
        {
            std::unordered_set<std::string> seen;
            for (const auto& [p, nn] : aBoardFootprints[i].pad_nets)
            {
                if (nn.empty() || IsGlobalPowerOrGroundNet(nn)) continue;
                if (seen.insert(nn).second)
                    netToFps[nn].push_back(i);
            }
        }
        std::vector<std::vector<size_t>> adj(n);
        for (const auto& [nn, fps] : netToFps)
        {
            // Ignore ultra-high-fanout global buses/clocks (> 14 parts) to avoid collapsing whole board
            if (fps.size() < 2 || fps.size() > 14) continue;
            for (size_t a = 0; a < fps.size(); ++a)
            {
                for (size_t b = a + 1; b < fps.size(); ++b)
                {
                    adj[fps[a]].push_back(fps[b]);
                    adj[fps[b]].push_back(fps[a]);
                }
            }
        }

        std::vector<bool> visited(n, false);
        std::vector<size_t> singletons;
        for (size_t i = 0; i < n; ++i)
        {
            if (visited[i]) continue;
            std::vector<size_t> comp;
            std::queue<size_t> q;
            q.push(i);
            visited[i] = true;
            while (!q.empty())
            {
                const size_t u = q.front();
                q.pop();
                comp.push_back(u);
                for (size_t v : adj[u])
                {
                    if (!visited[v])
                    {
                        visited[v] = true;
                        q.push(v);
                    }
                }
            }
            if (comp.size() == 1)
                singletons.push_back(comp[0]);
            else
            {
                // Name cluster by its highest-priority anchor component (e.g. "模块 U1 (BQ25606)")
                size_t bestI = comp[0];
                int bestSc = AnchorPriorityScore(aBoardFootprints[bestI]);
                for (size_t ci : comp)
                {
                    const int sc = AnchorPriorityScore(aBoardFootprints[ci]);
                    if (sc > bestSc) { bestSc = sc; bestI = ci; }
                }
                const auto& anc = aBoardFootprints[bestI];
                std::string label = "模块 " + anc.ref;
                if (!anc.value.empty() && anc.value.size() <= 16)
                    label += " (" + anc.value + ")";
                rawClusters.emplace_back(label, std::move(comp));
            }
        }
        if (!singletons.empty())
            rawClusters.emplace_back("独立器件 / 电源去耦", std::move(singletons));
    }

    // Sort larger modules first
    std::sort(rawClusters.begin(), rawClusters.end(),
              [](const auto& a, const auto& b) { return a.second.size() > b.second.size(); });

    // Pack each cluster internally into a clean compact grid, then pack blocks in rows
    double curBlockX = aOriginXMm;
    double curBlockY = aOriginYMm;
    double rowMaxH   = 0.0;
    const double maxRowW = 140.0;

    for (const auto& [name, idxs] : rawClusters)
    {
        FunctionalClusterBlock blk;
        blk.name = name;

        // Sort components inside cluster: anchor IC first, then by size descending
        std::vector<size_t> sorted = idxs;
        std::sort(sorted.begin(), sorted.end(), [&](size_t a, size_t b) {
            return AnchorPriorityScore(aBoardFootprints[a]) > AnchorPriorityScore(aBoardFootprints[b]);
        });

        const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(sorted.size())))));
        double cellPitchX = 5.0;
        double cellPitchY = 5.0;
        for (size_t idx : sorted)
        {
            cellPitchX = std::max(cellPitchX, aBoardFootprints[idx].bbox_w_mm + 2.2);
            cellPitchY = std::max(cellPitchY, aBoardFootprints[idx].bbox_h_mm + 2.2);
        }
        cellPitchX = std::min(cellPitchX, 24.0);
        cellPitchY = std::min(cellPitchY, 24.0);

        const int rows = (static_cast<int>(sorted.size()) + cols - 1) / cols;
        blk.width_mm   = cols * cellPitchX + 2.0;
        blk.height_mm  = rows * cellPitchY + 2.0;

        if (curBlockX > aOriginXMm && (curBlockX - aOriginXMm) + blk.width_mm > maxRowW)
        {
            curBlockX = aOriginXMm;
            curBlockY += rowMaxH + aBlockGapMm;
            rowMaxH   = 0.0;
        }

        blk.target_x_mm = curBlockX;
        blk.target_y_mm = curBlockY;

        for (size_t k = 0; k < sorted.size(); ++k)
        {
            const auto& fp = aBoardFootprints[sorted[k]];
            const int c    = static_cast<int>(k) % cols;
            const int r    = static_cast<int>(k) / cols;
            blk.refs.push_back(fp.ref);
            blk.ref_positions_mm[fp.ref] = {
                curBlockX + 1.0 + (c + 0.5) * cellPitchX,
                curBlockY + 1.0 + (r + 0.5) * cellPitchY
            };
        }

        curBlockX += blk.width_mm + aBlockGapMm;
        rowMaxH = std::max(rowMaxH, blk.height_mm);
        blocks.push_back(std::move(blk));
    }

    return blocks;
}

std::string SerializeModularTemplateJson(const ModularTemplate& aTpl)
{
    nlohmann::json j;
    j["format"]          = "lixteen.modular_layout.v1";
    j["id"]              = aTpl.id;
    j["name"]            = aTpl.name;
    j["category"]        = aTpl.category;
    j["description"]     = aTpl.description;
    j["created_at"]      = aTpl.created_at;
    j["anchor_slot_idx"] = aTpl.anchor_slot_idx;
    j["bbox_w_mm"]       = aTpl.bbox_w_mm;
    j["bbox_h_mm"]       = aTpl.bbox_h_mm;

    nlohmann::json fps = nlohmann::json::array();
    for (const auto& f : aTpl.footprints)
    {
        nlohmann::json pn = nlohmann::json::object();
        for (const auto& [k, v] : f.pad_nets) pn[k] = v;
        fps.push_back({
            {"ref", f.ref}, {"value", f.value}, {"footprint_id", f.footprint_id},
            {"sheetfile", f.sheetfile}, {"sheetpath", f.sheetpath}, {"leaf_uuid", f.leaf_uuid},
            {"x_mm", f.x_mm}, {"y_mm", f.y_mm}, {"rot_deg", f.rot_deg},
            {"bottom_layer", f.bottom_layer},
            {"ref_rel_x_mm", f.ref_rel_x_mm}, {"ref_rel_y_mm", f.ref_rel_y_mm},
            {"ref_rot_deg", f.ref_rot_deg}, {"ref_visible", f.ref_visible},
            {"val_rel_x_mm", f.val_rel_x_mm}, {"val_rel_y_mm", f.val_rel_y_mm},
            {"val_rot_deg", f.val_rot_deg}, {"val_visible", f.val_visible},
            {"bbox_w_mm", f.bbox_w_mm}, {"bbox_h_mm", f.bbox_h_mm},
            {"pad_nets", std::move(pn)}
        });
    }
    j["footprints"] = std::move(fps);

    nlohmann::json trks = nlohmann::json::array();
    for (const auto& t : aTpl.tracks)
    {
        trks.push_back({
            {"x1", t.x1_mm}, {"y1", t.y1_mm}, {"x2", t.x2_mm}, {"y2", t.y2_mm},
            {"mx", t.mid_x_mm}, {"my", t.mid_y_mm}, {"arc", t.is_arc},
            {"w", t.width_mm}, {"layer", t.layer_id}, {"net", t.net_name}
        });
    }
    j["tracks"] = std::move(trks);

    nlohmann::json vias = nlohmann::json::array();
    for (const auto& v : aTpl.vias)
    {
        vias.push_back({
            {"x", v.x_mm}, {"y", v.y_mm}, {"dia", v.dia_mm}, {"drill", v.drill_mm},
            {"type", v.via_type}, {"net", v.net_name}
        });
    }
    j["vias"] = std::move(vias);

    nlohmann::json zones = nlohmann::json::array();
    for (const auto& z : aTpl.zones)
    {
        nlohmann::json pts = nlohmann::json::array();
        for (const auto& pt : z.outline_mm) pts.push_back({pt.first, pt.second});
        nlohmann::json holes = nlohmann::json::array();
        for (const auto& h : z.holes_mm)
        {
            nlohmann::json hp = nlohmann::json::array();
            for (const auto& pt : h) hp.push_back({pt.first, pt.second});
            holes.push_back(std::move(hp));
        }
        zones.push_back({
            {"layer", z.layer_id}, {"priority", z.priority}, {"net", z.net_name},
            {"outline", std::move(pts)}, {"holes", std::move(holes)}
        });
    }
    j["zones"] = std::move(zones);
    return j.dump(2);
}

bool DeserializeModularTemplateJson(std::string_view aJsonText, ModularTemplate& aOutTpl)
{
    aOutTpl = ModularTemplate{};
    const nlohmann::json j = nlohmann::json::parse(aJsonText.begin(), aJsonText.end(), nullptr, false);
    if (!j.is_object())
        return false;

    aOutTpl.id              = j.value("id", std::string());
    aOutTpl.name            = j.value("name", std::string("未命名模块"));
    aOutTpl.category        = j.value("category", std::string("常用模块"));
    aOutTpl.description     = j.value("description", std::string());
    aOutTpl.created_at      = j.value("created_at", std::string());
    aOutTpl.anchor_slot_idx = j.value("anchor_slot_idx", 0);
    aOutTpl.bbox_w_mm       = j.value("bbox_w_mm", 10.0);
    aOutTpl.bbox_h_mm       = j.value("bbox_h_mm", 10.0);

    if (j.contains("footprints") && j["footprints"].is_array())
    {
        for (const auto& f : j["footprints"])
        {
            if (!f.is_object()) continue;
            ModFootprintSnap fp;
            fp.ref          = f.value("ref", std::string());
            fp.value        = f.value("value", std::string());
            fp.footprint_id = f.value("footprint_id", std::string());
            fp.sheetfile    = f.value("sheetfile", std::string());
            fp.sheetpath     = f.value("sheetpath", std::string());
            fp.leaf_uuid    = f.value("leaf_uuid", std::string());
            fp.x_mm         = f.value("x_mm", 0.0);
            fp.y_mm         = f.value("y_mm", 0.0);
            fp.rot_deg      = f.value("rot_deg", 0.0);
            fp.bottom_layer = f.value("bottom_layer", false);
            fp.ref_rel_x_mm = f.value("ref_rel_x_mm", 0.0);
            fp.ref_rel_y_mm = f.value("ref_rel_y_mm", -1.5);
            fp.ref_rot_deg  = f.value("ref_rot_deg", 0.0);
            fp.ref_visible  = f.value("ref_visible", true);
            fp.val_rel_x_mm = f.value("val_rel_x_mm", 0.0);
            fp.val_rel_y_mm = f.value("val_rel_y_mm", 1.5);
            fp.val_rot_deg  = f.value("val_rot_deg", 0.0);
            fp.val_visible  = f.value("val_visible", false);
            fp.bbox_w_mm    = f.value("bbox_w_mm", 2.0);
            fp.bbox_h_mm    = f.value("bbox_h_mm", 2.0);
            if (f.contains("pad_nets") && f["pad_nets"].is_object())
            {
                for (auto it = f["pad_nets"].begin(); it != f["pad_nets"].end(); ++it)
                    if (it.value().is_string()) fp.pad_nets[it.key()] = it.value().get<std::string>();
            }
            aOutTpl.footprints.push_back(std::move(fp));
        }
    }

    if (j.contains("tracks") && j["tracks"].is_array())
    {
        for (const auto& t : j["tracks"])
        {
            if (!t.is_object()) continue;
            ModTrackSnap tr;
            tr.x1_mm    = t.value("x1", 0.0); tr.y1_mm = t.value("y1", 0.0);
            tr.x2_mm    = t.value("x2", 0.0); tr.y2_mm = t.value("y2", 0.0);
            tr.mid_x_mm = t.value("mx", 0.0); tr.mid_y_mm = t.value("my", 0.0);
            tr.is_arc   = t.value("arc", false);
            tr.width_mm = t.value("w", 0.25);
            tr.layer_id = t.value("layer", 0);
            tr.net_name = t.value("net", std::string());
            aOutTpl.tracks.push_back(std::move(tr));
        }
    }

    if (j.contains("vias") && j["vias"].is_array())
    {
        for (const auto& v : j["vias"])
        {
            if (!v.is_object()) continue;
            ModViaSnap vi;
            vi.x_mm     = v.value("x", 0.0); vi.y_mm = v.value("y", 0.0);
            vi.dia_mm   = v.value("dia", 0.6); vi.drill_mm = v.value("drill", 0.3);
            vi.via_type = v.value("type", 0);
            vi.net_name = v.value("net", std::string());
            aOutTpl.vias.push_back(std::move(vi));
        }
    }

    if (j.contains("zones") && j["zones"].is_array())
    {
        for (const auto& z : j["zones"])
        {
            if (!z.is_object()) continue;
            ModZoneSnap zo;
            zo.layer_id = z.value("layer", 0);
            zo.priority = z.value("priority", 0);
            zo.net_name = z.value("net", std::string());
            if (z.contains("outline") && z["outline"].is_array())
            {
                for (const auto& pt : z["outline"])
                    if (pt.is_array() && pt.size() >= 2)
                        zo.outline_mm.emplace_back(pt[0].get<double>(), pt[1].get<double>());
            }
            if (z.contains("holes") && z["holes"].is_array())
            {
                for (const auto& h : z["holes"])
                {
                    if (!h.is_array()) continue;
                    std::vector<std::pair<double, double>> hp;
                    for (const auto& pt : h)
                        if (pt.is_array() && pt.size() >= 2)
                            hp.emplace_back(pt[0].get<double>(), pt[1].get<double>());
                    if (hp.size() >= 3) zo.holes_mm.push_back(std::move(hp));
                }
            }
            if (zo.outline_mm.size() >= 3) aOutTpl.zones.push_back(std::move(zo));
        }
    }

    return !aOutTpl.footprints.empty();
}

bool SaveModularTemplateToDir(const std::filesystem::path& aDir,
                              const ModularTemplate&       aTpl,
                              std::filesystem::path*       aOutFilePath)
{
    std::error_code ec;
    std::filesystem::create_directories(aDir, ec);
    if (ec) return false;

    const std::string id = aTpl.id.empty() ? MakeSlugId(aTpl.name) : aTpl.id;
    const std::filesystem::path filePath = aDir / SanitizeFilename(id);
    std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    const std::string text = SerializeModularTemplateJson(aTpl);
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!ofs.good()) return false;
    if (aOutFilePath) *aOutFilePath = filePath;
    return true;
}

std::vector<ModularTemplate> LoadModularTemplatesFromDir(const std::filesystem::path& aDir)
{
    std::vector<ModularTemplate> out;
    std::error_code ec;
    if (!std::filesystem::exists(aDir, ec) || !std::filesystem::is_directory(aDir, ec))
        return out;

    for (const auto& ent : std::filesystem::directory_iterator(aDir, ec))
    {
        if (!ent.is_regular_file()) continue;
        const auto u8 = ent.path().filename().u8string();
        const std::string fn(reinterpret_cast<const char*>(u8.data()), u8.size());
        if (fn.size() < 11 || fn.compare(fn.size() - 11, 11, ".lxmod.json") != 0)
            continue;
        std::ifstream ifs(ent.path(), std::ios::binary);
        if (!ifs.is_open()) continue;
        const std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ModularTemplate tpl;
        if (DeserializeModularTemplateJson(content, tpl))
            out.push_back(std::move(tpl));
    }
    return out;
}

bool DeleteModularTemplateFromDir(const std::filesystem::path& aDir, const std::string& aTemplateId)
{
    if (aTemplateId.empty()) return false;
    std::error_code ec;
    const std::filesystem::path direct = aDir / SanitizeFilename(aTemplateId);
    if (std::filesystem::exists(direct, ec))
        return std::filesystem::remove(direct, ec);

    if (!std::filesystem::exists(aDir, ec)) return false;
    for (const auto& ent : std::filesystem::directory_iterator(aDir, ec))
    {
        if (!ent.is_regular_file()) continue;
        std::ifstream ifs(ent.path(), std::ios::binary);
        if (!ifs.is_open()) continue;
        const std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ModularTemplate tpl;
        if (DeserializeModularTemplateJson(content, tpl) && tpl.id == aTemplateId)
        {
            ifs.close();
            return std::filesystem::remove(ent.path(), ec);
        }
    }
    return false;
}

}  // namespace lixteen::pcb
