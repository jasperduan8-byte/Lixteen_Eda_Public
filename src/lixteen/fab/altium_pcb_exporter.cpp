#include "fab/altium_exporter_internal.h"
#include "lixteen/pcb/diff_pair_grouping.h"

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4127 4251 4456 4458 4459 4702)
#endif
#ifdef LIXTEEN_USE_KICAD_JSON_COMMON
#include <json_common.h>
#else
#include <nlohmann/json.hpp>
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lixteen::fab::altium_detail
{
namespace
{

using json = nlohmann::json;

struct ProjectRulesBundle
{
    double min_clearance_mm       = 0.15;
    double min_track_width_mm     = 0.15;
    double min_via_diam_mm        = 0.45;
    double min_via_drill_mm       = 0.20;
    double min_via_annular_mm     = 0.10;
    double min_hole_diam_mm       = 0.20;
    double min_hole_clearance_mm  = 0.25;
    double min_edge_clearance_mm  = 0.30;
    double solder_mask_exp_mm     = 0.05;
    double paste_mask_exp_mm      = 0.0;

    struct NetClassSpec
    {
        std::string              name;
        double                   clearance_mm = 0.0;
        double                   track_w_mm   = 0.0;
        double                   via_diam_mm  = 0.0;
        double                   via_drill_mm = 0.0;
        double                   dp_width_mm  = 0.0;
        double                   dp_gap_mm    = 0.0;
        std::vector<std::string> members;
        std::vector<std::string> patterns;
    };
    std::vector<NetClassSpec> net_classes;
};

bool WildcardMatchSimple(std::string_view aPattern, std::string_view aText)
{
    std::size_t p = 0, t = 0;
    std::size_t starP = std::string_view::npos, matchT = 0;
    while (t < aText.size())
    {
        if (p < aPattern.size() && (aPattern[p] == '?' || aPattern[p] == aText[t]))
        {
            ++p;
            ++t;
        }
        else if (p < aPattern.size() && aPattern[p] == '*')
        {
            starP  = p++;
            matchT = t;
        }
        else if (starP != std::string_view::npos)
        {
            p = starP + 1;
            t = ++matchT;
        }
        else
        {
            return false;
        }
    }
    while (p < aPattern.size() && aPattern[p] == '*')
    {
        ++p;
    }
    return p == aPattern.size();
}

void LoadProjectRulesFromKicadPro(const std::filesystem::path& aProPath, ProjectRulesBundle& aOut)
{
    std::string raw;
    if (aProPath.empty() || !ReadWholeFileUtf8(aProPath, raw))
    {
        return;
    }
    const json j = json::parse(raw.begin(), raw.end(), nullptr, false);
    if (!j.is_object())
    {
        return;
    }

    auto readPosNum = [](const json& obj, const char* key, double& dst) {
        if (obj.is_object() && obj.contains(key) && obj[key].is_number())
        {
            const double v = obj[key].get<double>();
            if (v >= 0.0)
            {
                dst = v;
            }
        }
    };

    if (j.contains("board") && j["board"].is_object())
    {
        const auto& b = j["board"];
        if (b.contains("design_settings") && b["design_settings"].is_object())
        {
            const auto& ds = b["design_settings"];
            if (ds.contains("rules") && ds["rules"].is_object())
            {
                const auto& r = ds["rules"];
                readPosNum(r, "min_clearance", aOut.min_clearance_mm);
                readPosNum(r, "min_track_width", aOut.min_track_width_mm);
                readPosNum(r, "min_via_diameter", aOut.min_via_diam_mm);
                readPosNum(r, "min_via_annular_width", aOut.min_via_annular_mm);
                readPosNum(r, "min_through_hole_diameter", aOut.min_hole_diam_mm);
                readPosNum(r, "min_hole_clearance", aOut.min_hole_clearance_mm);
                readPosNum(r, "min_copper_edge_clearance", aOut.min_edge_clearance_mm);
            }
            if (ds.contains("defaults") && ds["defaults"].is_object())
            {
                const auto& df = ds["defaults"];
                readPosNum(df, "solder_mask_clearance", aOut.solder_mask_exp_mm);
                readPosNum(df, "solder_paste_margin", aOut.paste_mask_exp_mm);
            }
        }
    }

    if (j.contains("net_settings") && j["net_settings"].is_object())
    {
        const auto& ns = j["net_settings"];
        std::map<std::string, std::size_t> classIdx;
        if (ns.contains("classes") && ns["classes"].is_array())
        {
            for (const auto& c : ns["classes"])
            {
                if (!c.is_object()) continue;
                ProjectRulesBundle::NetClassSpec nc;
                nc.name = c.value("name", std::string());
                if (nc.name.empty()) continue;
                readPosNum(c, "clearance", nc.clearance_mm);
                readPosNum(c, "track_width", nc.track_w_mm);
                readPosNum(c, "via_diameter", nc.via_diam_mm);
                readPosNum(c, "via_drill", nc.via_drill_mm);
                readPosNum(c, "diff_pair_width", nc.dp_width_mm);
                readPosNum(c, "diff_pair_gap", nc.dp_gap_mm);
                if (nc.name == "Default")
                {
                    if (nc.clearance_mm > 0.0) aOut.min_clearance_mm = std::min(aOut.min_clearance_mm, nc.clearance_mm);
                    if (nc.via_drill_mm > 0.0) aOut.min_via_drill_mm = nc.via_drill_mm;
                }
                classIdx[nc.name] = aOut.net_classes.size();
                aOut.net_classes.push_back(std::move(nc));
            }
        }
        if (ns.contains("netclass_assignments") && ns["netclass_assignments"].is_object())
        {
            for (auto it = ns["netclass_assignments"].begin(); it != ns["netclass_assignments"].end(); ++it)
            {
                const std::string netName = it.key();
                auto assignClass = [&](const std::string& clsName) {
                    auto ci = classIdx.find(clsName);
                    if (ci != classIdx.end())
                    {
                        aOut.net_classes[ci->second].members.push_back(netName);
                    }
                };
                if (it.value().is_string())
                {
                    assignClass(it.value().get<std::string>());
                }
                else if (it.value().is_array())
                {
                    for (const auto& elem : it.value())
                    {
                        if (elem.is_string())
                        {
                            assignClass(elem.get<std::string>());
                        }
                    }
                }
            }
        }
        if (ns.contains("netclass_patterns") && ns["netclass_patterns"].is_array())
        {
            for (const auto& p : ns["netclass_patterns"])
            {
                if (!p.is_object()) continue;
                const std::string pat = p.value("pattern", std::string());
                const std::string cls = p.value("netclass", std::string());
                auto              ci  = classIdx.find(cls);
                if (!pat.empty() && ci != classIdx.end())
                {
                    aOut.net_classes[ci->second].patterns.push_back(pat);
                }
            }
        }
    }
}

std::string MapKiCadPcbLayerToAltium(std::string_view aLayer)
{
    if (aLayer == "F.Cu") return "TOP";
    if (aLayer == "B.Cu") return "BOTTOM";
    if (aLayer.size() > 5 && aLayer.rfind("In", 0) == 0 && aLayer.ends_with(".Cu"))
    {
        const std::string numStr(aLayer.substr(2, aLayer.size() - 5));
        const int         n = std::atoi(numStr.c_str());
        if (n >= 1 && n <= 30)
        {
            return "MID" + std::to_string(n);
        }
    }
    if (aLayer == "F.SilkS" || aLayer == "F.Silkscreen") return "TOPOVERLAY";
    if (aLayer == "B.SilkS" || aLayer == "B.Silkscreen") return "BOTTOMOVERLAY";
    if (aLayer == "F.Paste") return "TOPPASTE";
    if (aLayer == "B.Paste") return "BOTTOMPASTE";
    if (aLayer == "F.Mask") return "TOPSOLDER";
    if (aLayer == "B.Mask") return "BOTTOMSOLDER";
    if (aLayer == "Edge.Cuts") return "KEEPOUT";
    if (aLayer == "Margin") return "KEEPOUT";
    if (aLayer == "F.Fab") return "MECHANICAL13";
    if (aLayer == "B.Fab") return "MECHANICAL14";
    if (aLayer == "F.CrtYd" || aLayer == "F.Courtyard") return "MECHANICAL15";
    if (aLayer == "B.CrtYd" || aLayer == "B.Courtyard") return "MECHANICAL16";
    if (aLayer == "Dwgs.User" || aLayer == "User.Drawings") return "MECHANICAL1";
    if (aLayer == "Cmts.User" || aLayer == "User.Comments") return "MECHANICAL2";
    if (aLayer == "Eco1.User") return "MECHANICAL3";
    if (aLayer == "Eco2.User") return "MECHANICAL4";
    if (aLayer == "*.Cu") return "MULTILAYER";
    return {};
}

struct PcbStackLayerInfo
{
    int         alt_layer_id   = 1;     // 1=Top, 2..31=Mid1..Mid30, 32=Bottom
    std::string display_name   = "Top Layer";
    double      copper_mm      = 0.035;
    double      diel_height_mm = 0.0;
    double      diel_er        = 4.5;
    std::string diel_material  = "FR-4";
    int         diel_type      = 0;     // 0=NotUsed, 1=Core, 2=Prepreg
};

std::string BuildAltiumBoardStackupRecords(
    const std::vector<std::pair<double, double>>& aOutlinePtsMil,
    const std::vector<PcbStackLayerInfo>&         aCopperStack,
    double                                        aSheetWidthMm,
    double                                        aSheetHeightMm)
{
    std::ostringstream oss;
    oss << "|RECORD=Board|KIND=Protel_Advanced_PCB|VERSION=5.00"
        << "|SHEETX=0mil|SHEETY=0mil"
        << "|SHEETWIDTH=" << FmtMil(std::max(100.0, aSheetWidthMm))
        << "|SHEETHEIGHT=" << FmtMil(std::max(100.0, aSheetHeightMm))
        << "|DISPLAYUNIT=0|CURRENTLAYER=TOP";

    // Board outline vertices (closed loop in Altium Y-up mil)
    for (std::size_t i = 0; i < aOutlinePtsMil.size(); ++i)
    {
        oss << "|KIND" << i << "=0"
            << "|VX" << i << "=" << FmtNum(aOutlinePtsMil[i].first, 4) << "mil"
            << "|VY" << i << "=" << FmtNum(aOutlinePtsMil[i].second, 4) << "mil"
            << "|CX" << i << "=0mil|CY" << i << "=0mil|SA" << i << "=0|EA" << i << "=0|R" << i << "=0mil";
    }
    oss << "\r\n";

    // Build lookup from alt_layer_id (1..32) to stackup linked-list entry
    std::map<int, std::size_t> idToStackIdx;
    for (std::size_t i = 0; i < aCopperStack.size(); ++i)
    {
        idToStackIdx[aCopperStack[i].alt_layer_id] = i;
    }

    auto layerBaseName = [&](int id) -> std::string {
        if (id == 1) return "Top Layer";
        if (id >= 2 && id <= 31) return "Mid-Layer " + std::to_string(id - 1);
        if (id == 32) return "Bottom Layer";
        switch (id)
        {
        case 33: return "Top Overlay";
        case 34: return "Bottom Overlay";
        case 35: return "Top Paste";
        case 36: return "Bottom Paste";
        case 37: return "Top Solder";
        case 38: return "Bottom Solder";
        case 55: return "Drill Guide";
        case 56: return "Keep-Out Layer";
        case 73: return "Drill Drawing";
        case 74: return "Multi-Layer";
        case 75: return "Connections";
        case 76: return "Background";
        case 77: return "DRC Error Markers";
        case 78: return "Selections";
        case 79: return "Visible Grid 1";
        case 80: return "Visible Grid 2";
        case 81: return "Pad Holes";
        case 82: return "Via Holes";
        default: break;
        }
        if (id >= 39 && id <= 54) return "Internal Plane " + std::to_string(id - 38);
        if (id >= 57 && id <= 72) return "Mechanical " + std::to_string(id - 56);
        return "Layer " + std::to_string(id);
    };

    // Emit LAYER1..LAYER82 in grouped |RECORD=Board| lines (matching Altium PCB 5.0/6.0 ASCII)
    for (int base = 1; base <= 82; base += 10)
    {
        oss << "|RECORD=Board";
        const int end = std::min(82, base + 9);
        for (int id = base; id <= end; ++id)
        {
            const std::string p = "|LAYER" + std::to_string(id);
            auto              it = idToStackIdx.find(id);
            if (it != idToStackIdx.end())
            {
                const std::size_t si   = it->second;
                const auto&       st   = aCopperStack[si];
                const int         prev = (si > 0) ? aCopperStack[si - 1].alt_layer_id : 0;
                const int         next = (si + 1 < aCopperStack.size()) ? aCopperStack[si + 1].alt_layer_id : 0;
                oss << p << "NAME=" << SanitizePipeValue(st.display_name)
                    << p << "PREV=" << prev
                    << p << "NEXT=" << next
                    << p << "COPTHICK=" << FmtMil(st.copper_mm)
                    << p << "DIELTYPE=" << st.diel_type
                    << p << "DIELCONST=" << FmtNum(st.diel_er, 3)
                    << p << "DIELHEIGHT=" << FmtMil(st.diel_height_mm > 0.0 ? st.diel_height_mm : 0.32)
                    << p << "DIELMATERIAL=" << SanitizePipeValue(st.diel_material);
            }
            else
            {
                oss << p << "NAME=" << layerBaseName(id)
                    << p << "PREV=0"
                    << p << "NEXT=0"
                    << p << "DIELTYPE=0"
                    << p << "DIELCONST=4.500"
                    << p << "DIELHEIGHT=12.6mil"
                    << p << "DIELMATERIAL=FR-4";
                if (id >= 57 && id <= 72)
                {
                    oss << p << "MECHENABLED=" << ((id == 57 || id >= 69) ? "TRUE" : "FALSE");
                }
            }
        }
        oss << "\r\n";
    }
    return oss.str();
}
}  // namespace

bool ExportPcbToAltiumAscii(
    const std::filesystem::path&                        aPcbPath,
    const std::filesystem::path&                        aProPath,
    const std::filesystem::path&                        aOutPcbDocPath,
    const std::unordered_map<std::string, std::string>& aRefToSchUid,
    AltiumExportStats&                                  aStats,
    std::vector<AltiumExportDiagnostic>&                aDiags,
    std::string&                                        aOutContent,
    std::string*                                        aOutErr)
{
    std::string srcText;
    if (!ReadWholeFileUtf8(aPcbPath, srcText))
    {
        if (aOutErr)
        {
            *aOutErr = "无法读取 PCB 文件: " + PathToUtf8(aPcbPath);
        }
        return false;
    }

    SExprNode root;
    if (!ParseSExprRoot(srcText, root) || root.Head() != "kicad_pcb")
    {
        if (aOutErr)
        {
            *aOutErr = "PCB S-Expression 格式无效: " + PathToUtf8(aPcbPath);
        }
        return false;
    }

    ProjectRulesBundle projRules;
    LoadProjectRulesFromKicadPro(aProPath, projRules);

    // 1. Parse copper layers & stackup
    std::vector<int> copperLayerIds;  // Altium IDs: 1 (F.Cu), 2..31 (In1..In30), 32 (B.Cu)
    std::map<int, std::string> copperLayerNames;
    if (const SExprNode* layersNode = FindChild(root, "layers"))
    {
        for (std::size_t i = 1; i < layersNode->children.size(); ++i)
        {
            const auto& ln = layersNode->children[i];
            if (!ln.is_list) continue;
            const std::string lname = AtomAt(ln, 1);
            const std::string ltype = AtomAt(ln, 2);
            if (lname == "F.Cu")
            {
                copperLayerIds.push_back(1);
                copperLayerNames[1] = "Top Layer";
            }
            else if (lname == "B.Cu")
            {
                copperLayerIds.push_back(32);
                copperLayerNames[32] = "Bottom Layer";
            }
            else if (lname.size() > 5 && lname.rfind("In", 0) == 0 && lname.ends_with(".Cu"))
            {
                const int n = std::atoi(lname.substr(2, lname.size() - 5).c_str());
                if (n >= 1 && n <= 30)
                {
                    copperLayerIds.push_back(n + 1);
                    copperLayerNames[n + 1] = "Mid-Layer " + std::to_string(n);
                }
            }
            (void)ltype;
        }
    }
    if (copperLayerIds.empty())
    {
        copperLayerIds       = {1, 32};
        copperLayerNames[1]  = "Top Layer";
        copperLayerNames[32] = "Bottom Layer";
    }
    std::sort(copperLayerIds.begin(), copperLayerIds.end());
    copperLayerIds.erase(std::unique(copperLayerIds.begin(), copperLayerIds.end()), copperLayerIds.end());

    std::vector<PcbStackLayerInfo> stackup;
    for (int id : copperLayerIds)
    {
        PcbStackLayerInfo st;
        st.alt_layer_id = id;
        st.display_name = copperLayerNames[id];
        st.copper_mm    = 0.035;
        st.diel_er      = 4.5;
        st.diel_height_mm = (copperLayerIds.size() <= 2) ? 1.53 : 0.36;
        st.diel_type    = (id == 32) ? 0 : 1;
        stackup.push_back(std::move(st));
    }

    // Refine copper & dielectric parameters from KiCad (setup (stackup ...))
    if (const SExprNode* setup = FindChild(root, "setup"))
    {
        if (const SExprNode* stNode = FindChild(*setup, "stackup"))
        {
            int curCopperIdx = -1;
            for (std::size_t i = 1; i < stNode->children.size(); ++i)
            {
                const auto& ln = stNode->children[i];
                if (!ln.is_list || ln.Head() != "layer") continue;
                const std::string lname = AtomAt(ln, 1);
                const std::string ltype = FindChild(ln, "type") ? ToLowerAscii(AtomAt(*FindChild(ln, "type"), 1)) : "";
                const double      thick = FindChild(ln, "thickness") ? DoubleAtOr(*FindChild(ln, "thickness"), 1, 0.0) : 0.0;
                const double      er    = FindChild(ln, "epsilon_r") ? DoubleAtOr(*FindChild(ln, "epsilon_r"), 1, 4.5) : 4.5;
                const std::string mat   = FindChild(ln, "material") ? AtomAt(*FindChild(ln, "material"), 1, "FR-4") : "FR-4";

                if (lname == "F.Cu" || lname == "B.Cu" ||
                    (lname.size() > 5 && lname.rfind("In", 0) == 0 && lname.ends_with(".Cu")))
                {
                    int targetId = (lname == "F.Cu") ? 1 : ((lname == "B.Cu") ? 32 : (std::atoi(lname.substr(2, lname.size() - 5).c_str()) + 1));
                    for (std::size_t si = 0; si < stackup.size(); ++si)
                    {
                        if (stackup[si].alt_layer_id == targetId)
                        {
                            curCopperIdx = static_cast<int>(si);
                            if (thick > 0.0) stackup[si].copper_mm = thick;
                            break;
                        }
                    }
                }
                else if ((ltype == "core" || ltype == "prepreg" || lname.rfind("dielectric", 0) == 0) &&
                         curCopperIdx >= 0 && static_cast<std::size_t>(curCopperIdx) < stackup.size())
                {
                    auto& dst = stackup[static_cast<std::size_t>(curCopperIdx)];
                    if (thick > 0.0) dst.diel_height_mm = thick;
                    if (er > 0.0) dst.diel_er = er;
                    if (!mat.empty()) dst.diel_material = mat;
                    dst.diel_type = (ltype == "prepreg") ? 2 : 1;
                }
            }
        }
    }
    aStats.pcb_copper_layers = static_cast<int>(stackup.size());

    // 2. Parse nets (KiCad net 0 = unconnected; Altium Net IDs are 0-based for connected nets)
    std::map<int, int>                  kicadNetToAltId;
    std::map<std::string, int>          netNameToAltId;
    std::vector<std::string>            altNetNames;
    for (std::size_t i = 1; i < root.children.size(); ++i)
    {
        const auto& n = root.children[i];
        if (!n.is_list || n.Head() != "net") continue;
        const int         kId  = static_cast<int>(std::lround(DoubleAtOr(n, 1, 0.0)));
        const std::string name = AtomAt(n, 2);
        if (kId <= 0 || name.empty()) continue;
        if (netNameToAltId.find(name) == netNameToAltId.end())
        {
            const int altId         = static_cast<int>(altNetNames.size());
            altNetNames.push_back(name);
            netNameToAltId[name]    = altId;
            kicadNetToAltId[kId]    = altId;
        }
        else
        {
            kicadNetToAltId[kId] = netNameToAltId[name];
        }
    }
    aStats.pcb_nets = static_cast<int>(altNetNames.size());

    auto resolveAltNetId = [&](const SExprNode& aItem) -> int {
        const SExprNode* netN = FindChild(aItem, "net");
        if (!netN) return -1;
        double idD = 0.0;
        if (DoubleAt(*netN, 1, idD))
        {
            const int kId = static_cast<int>(std::lround(idD));
            auto      it  = kicadNetToAltId.find(kId);
            if (it != kicadNetToAltId.end()) return it->second;
            const std::string nm = AtomAt(*netN, 2);
            if (!nm.empty())
            {
                auto ni = netNameToAltId.find(nm);
                if (ni != netNameToAltId.end()) return ni->second;
            }
        }
        else
        {
            const std::string nm = AtomAt(*netN, 1);
            auto              ni = netNameToAltId.find(nm);
            if (ni != netNameToAltId.end()) return ni->second;
        }
        return -1;
    };

    // 3. First pass: compute board bounding box from Edge.Cuts (fallback to all footprints/tracks)
    double minX = std::numeric_limits<double>::infinity();
    double minY = std::numeric_limits<double>::infinity();
    double maxX = -std::numeric_limits<double>::infinity();
    double maxY = -std::numeric_limits<double>::infinity();
    auto expandBbox = [&](double x, double y) {
        minX = std::min(minX, x);
        minY = std::min(minY, y);
        maxX = std::max(maxX, x);
        maxY = std::max(maxY, y);
    };

    struct EdgeSeg
    {
        double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
    };
    std::vector<EdgeSeg>                                edgeSegs;
    std::vector<std::vector<std::pair<double, double>>> candidateOutlinePolys;
    bool                                                hasEdgeCuts = false;

    for (std::size_t i = 1; i < root.children.size(); ++i)
    {
        const auto& n = root.children[i];
        if (!n.is_list) continue;
        const std::string& h     = n.Head();
        const SExprNode*   layN  = FindChild(n, "layer");
        const std::string  layer = layN ? AtomAt(*layN, 1) : std::string();
        if (layer != "Edge.Cuts") continue;

        if (h == "gr_rect")
        {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            if (ParseXYNode(n, "start", x1, y1) && ParseXYNode(n, "end", x2, y2))
            {
                hasEdgeCuts = true;
                expandBbox(x1, y1);
                expandBbox(x2, y2);
                const double lx = std::min(x1, x2), rx = std::max(x1, x2);
                const double ty = std::min(y1, y2), by = std::max(y1, y2);
                candidateOutlinePolys.push_back({{lx, ty}, {rx, ty}, {rx, by}, {lx, by}});
            }
        }
        else if (h == "gr_line")
        {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            if (ParseXYNode(n, "start", x1, y1) && ParseXYNode(n, "end", x2, y2))
            {
                hasEdgeCuts = true;
                expandBbox(x1, y1);
                expandBbox(x2, y2);
                edgeSegs.push_back({x1, y1, x2, y2});
            }
        }
        else if (h == "gr_arc")
        {
            double sx = 0, sy = 0, mx = 0, my = 0, ex = 0, ey = 0;
            if (ParseXYNode(n, "start", sx, sy) && ParseXYNode(n, "mid", mx, my) && ParseXYNode(n, "end", ex, ey))
            {
                hasEdgeCuts = true;
                expandBbox(sx, sy);
                expandBbox(mx, my);
                expandBbox(ex, ey);
                // Approximate arc into 6 chords for the board polygon contour (exact Arc still emitted on KEEPOUT!)
                const auto arc = SolveAltiumArcFromThreePointsYUp(sx, -sy, mx, -my, ex, -ey);
                if (arc.valid)
                {
                    const double aS = std::atan2(-sy - arc.cy, sx - arc.cx);
                    const double aM = std::atan2(-my - arc.cy, mx - arc.cx);
                    const double aE = std::atan2(-ey - arc.cy, ex - arc.cx);
                    auto normPos = [](double a) {
                        while (a < 0.0) a += 2.0 * kPi;
                        while (a >= 2.0 * kPi) a -= 2.0 * kPi;
                        return a;
                    };
                    const double dM = normPos(aM - aS);
                    const double dE = normPos(aE - aS);
                    const double sweep = (dM <= dE) ? dE : -(2.0 * kPi - dE);
                    constexpr int kSteps = 6;
                    double px = sx, py = sy;
                    for (int s = 1; s <= kSteps; ++s)
                    {
                        const double ang = aS + sweep * (static_cast<double>(s) / kSteps);
                        const double nx  = (s == kSteps) ? ex : (arc.cx + arc.radius * std::cos(ang));
                        const double ny  = (s == kSteps) ? ey : -(arc.cy + arc.radius * std::sin(ang));
                        expandBbox(nx, ny);
                        edgeSegs.push_back({px, py, nx, ny});
                        px = nx;
                        py = ny;
                    }
                }
                else
                {
                    edgeSegs.push_back({sx, sy, ex, ey});
                }
            }
        }
        else if (h == "gr_poly")
        {
            if (const SExprNode* pts = FindChild(n, "pts"))
            {
                std::vector<std::pair<double, double>> poly;
                for (std::size_t k = 1; k < pts->children.size(); ++k)
                {
                    if (pts->children[k].is_list && pts->children[k].Head() == "xy")
                    {
                        double x = 0, y = 0;
                        if (DoubleAt(pts->children[k], 1, x) && DoubleAt(pts->children[k], 2, y))
                        {
                            hasEdgeCuts = true;
                            expandBbox(x, y);
                            poly.emplace_back(x, y);
                        }
                    }
                }
                if (poly.size() >= 3)
                {
                    candidateOutlinePolys.push_back(std::move(poly));
                }
            }
        }
        else if (h == "gr_circle")
        {
            double cx = 0, cy = 0, ex = 0, ey = 0;
            if (ParseXYNode(n, "center", cx, cy) && ParseXYNode(n, "end", ex, ey))
            {
                const double r = std::hypot(ex - cx, ey - cy);
                if (r > 0.0)
                {
                    hasEdgeCuts = true;
                    expandBbox(cx - r, cy - r);
                    expandBbox(cx + r, cy + r);
                    std::vector<std::pair<double, double>> circPoly;
                    circPoly.reserve(32);
                    for (int k = 0; k < 32; ++k)
                    {
                        const double ang = 2.0 * kPi * static_cast<double>(k) / 32.0;
                        circPoly.emplace_back(cx + r * std::cos(ang), cy + r * std::sin(ang));
                    }
                    candidateOutlinePolys.push_back(std::move(circPoly));
                }
            }
        }
    }

    if (!hasEdgeCuts)
    {
        for (std::size_t i = 1; i < root.children.size(); ++i)
        {
            const auto& n = root.children[i];
            if (!n.is_list) continue;
            double x = 0, y = 0;
            if (ParseAtXYAngle(n, x, y)) expandBbox(x, y);
            if (ParseXYNode(n, "start", x, y)) expandBbox(x, y);
            if (ParseXYNode(n, "end", x, y)) expandBbox(x, y);
        }
        if (!std::isfinite(minX))
        {
            minX = 0.0; minY = 0.0; maxX = 100.0; maxY = 80.0;
        }
        else
        {
            minX -= 5.0; minY -= 5.0; maxX += 5.0; maxY += 5.0;
        }
        aDiags.push_back({
            "warning",
            "pcb",
            "NO_EDGE_CUTS",
            "PCB 未检测到 Edge.Cuts 板框，已按元件/走线外包络自动生成 Altium 矩形板框，请在 AD 中核对板框外形。"});
    }

    // Shift board into Altium positive quadrant starting at (1000mil, 1000mil) = (25.4mm, 25.4mm)
    constexpr double kOriginOffsetMil = 1000.0;
    auto toAltXMil = [&](double xMm) -> double { return kOriginOffsetMil + (xMm - minX) / kMmPerMil; };
    auto toAltYMil = [&](double yMm) -> double { return kOriginOffsetMil + (maxY - yMm) / kMmPerMil; };
    auto fmtAltX   = [&](double xMm) -> std::string { return FmtNum(toAltXMil(xMm), 4) + "mil"; };
    auto fmtAltY   = [&](double yMm) -> std::string { return FmtNum(toAltYMil(yMm), 4) + "mil"; };

    // Chain every Edge.Cuts component and select largest-area closed loop as RECORD=Board perimeter
    if (!edgeSegs.empty())
    {
        std::vector<bool> used(edgeSegs.size(), false);
        constexpr double  kSnapTol = 0.05;
        for (std::size_t seed = 0; seed < edgeSegs.size(); ++seed)
        {
            if (used[seed]) continue;
            used[seed] = true;
            std::vector<std::pair<double, double>> chain = {{edgeSegs[seed].x1, edgeSegs[seed].y1},
                                                            {edgeSegs[seed].x2, edgeSegs[seed].y2}};
            for (std::size_t step = 0; step < edgeSegs.size(); ++step)
            {
                const auto [cx, cy] = chain.back();
                bool found          = false;
                for (std::size_t j = 0; j < edgeSegs.size(); ++j)
                {
                    if (used[j]) continue;
                    if (std::hypot(edgeSegs[j].x1 - cx, edgeSegs[j].y1 - cy) <= kSnapTol)
                    {
                        used[j] = true;
                        chain.emplace_back(edgeSegs[j].x2, edgeSegs[j].y2);
                        found = true;
                        break;
                    }
                    if (std::hypot(edgeSegs[j].x2 - cx, edgeSegs[j].y2 - cy) <= kSnapTol)
                    {
                        used[j] = true;
                        chain.emplace_back(edgeSegs[j].x1, edgeSegs[j].y1);
                        found = true;
                        break;
                    }
                }
                if (!found) break;
            }
            if (chain.size() >= 3)
            {
                candidateOutlinePolys.push_back(std::move(chain));
            }
        }
    }

    auto polyAbsArea = [](const std::vector<std::pair<double, double>>& pts) -> double {
        if (pts.size() < 3) return 0.0;
        double sum = 0.0;
        for (std::size_t i = 0; i < pts.size(); ++i)
        {
            const auto& a = pts[i];
            const auto& b = pts[(i + 1) % pts.size()];
            sum += (a.first * b.second - b.first * a.second);
        }
        return std::abs(sum) * 0.5;
    };

    std::vector<std::pair<double, double>> outlineMil;
    if (!candidateOutlinePolys.empty())
    {
        std::size_t bestIdx  = 0;
        double      bestArea = -1.0;
        for (std::size_t ci = 0; ci < candidateOutlinePolys.size(); ++ci)
        {
            const double area = polyAbsArea(candidateOutlinePolys[ci]);
            if (area > bestArea)
            {
                bestArea = area;
                bestIdx  = ci;
            }
        }
        for (const auto& pt : candidateOutlinePolys[bestIdx])
        {
            outlineMil.emplace_back(toAltXMil(pt.first), toAltYMil(pt.second));
        }
    }
    if (outlineMil.size() < 3)
    {
        outlineMil = {
            {toAltXMil(minX), toAltYMil(maxY)},
            {toAltXMil(maxX), toAltYMil(maxY)},
            {toAltXMil(maxX), toAltYMil(minY)},
            {toAltXMil(minX), toAltYMil(minY)},
        };
    }
    if (outlineMil.front() != outlineMil.back())
    {
        outlineMil.push_back(outlineMil.front());
    }

    // 4. Begin assembling Altium PCB 5.0/6.0 ASCII stream
    std::ostringstream out;
    out << BuildAltiumBoardStackupRecords(outlineMil, stackup, (maxX - minX) + 80.0, (maxY - minY) + 80.0);

    // 5. Nets (RECORD=Net)
    for (std::size_t idx = 0; idx < altNetNames.size(); ++idx)
    {
        out << "|RECORD=Net|ID=" << idx
            << "|NAME=" << SanitizePipeValue(altNetNames[idx])
            << "|VISIBLE=FALSE|JUMPERSVISIBLE=FALSE\r\n";
    }

    // 6. Net Classes (RECORD=Class) + Differential Pairs (RECORD=DifferentialPair)
    std::set<std::pair<std::string, std::string>> emittedDiffPairs;
    std::map<std::string, std::vector<std::string>> dpClassMembers;

    for (auto& nc : projRules.net_classes)
    {
        // Expand wildcard netclass patterns against real board nets
        std::set<std::string> members(nc.members.begin(), nc.members.end());
        for (const auto& pat : nc.patterns)
        {
            for (const auto& netName : altNetNames)
            {
                if (WildcardMatchSimple(pat, netName))
                {
                    members.insert(netName);
                }
            }
        }
        if (nc.name != "Default" && !members.empty())
        {
            out << "|RECORD=Class|KIND=0|NAME=" << SanitizePipeValue(nc.name)
                << "|UNIQUEID=" << MakeAltiumUid8("NC:" + nc.name);
            int mi = 0;
            for (const auto& m : members)
            {
                out << "|M" << mi++ << "=" << SanitizePipeValue(m);
            }
            out << "\r\n";
            ++aStats.pcb_net_classes;
        }

        // Pair diff nets inside diff-pair classes or matching standard diff suffixes
        const bool isDiffClass =
            lixteen::pcb::IsDiffPairDirectiveClassName(nc.name) || nc.dp_gap_mm > 0.0;
        if (isDiffClass)
        {
            for (const auto& m : members)
            {
                std::string comp;
                const int   pol = lixteen::pcb::MatchDiffPairNetSuffix(m, comp);
                if (pol > 0 && netNameToAltId.count(comp))
                {
                    if (emittedDiffPairs.insert({m, comp}).second)
                    {
                        std::string dpStem = m;
                        if (dpStem.size() > 2 &&
                            (dpStem.ends_with("_P") || dpStem.ends_with("_p") || dpStem.ends_with("_H")))
                        {
                            dpStem.resize(dpStem.size() - 2);
                        }
                        else if (dpStem.size() > 1 && dpStem.back() == '+')
                        {
                            dpStem.pop_back();
                        }
                        if (dpStem.empty()) dpStem = m;
                        out << "|RECORD=DifferentialPair|NAME=" << SanitizePipeValue(dpStem)
                            << "|POSITIVENETNAME=" << SanitizePipeValue(m)
                            << "|NEGATIVENETNAME=" << SanitizePipeValue(comp)
                            << "|ENABLED=TRUE\r\n";
                        dpClassMembers[nc.name].push_back(dpStem);
                        ++aStats.pcb_diff_pairs;
                    }
                }
            }
        }
    }

    // Also auto-detect any remaining board diff pairs by naming convention (USB_D+/D-, ETH_TX_P/N, etc.)
    for (const auto& netName : altNetNames)
    {
        std::string comp;
        const int   pol = lixteen::pcb::MatchDiffPairNetSuffix(netName, comp);
        if (pol > 0 && netNameToAltId.count(comp))
        {
            if (emittedDiffPairs.insert({netName, comp}).second)
            {
                std::string dpStem = netName;
                if (dpStem.size() > 2 &&
                    (dpStem.ends_with("_P") || dpStem.ends_with("_p") || dpStem.ends_with("_H")))
                {
                    dpStem.resize(dpStem.size() - 2);
                }
                else if (dpStem.size() > 1 && dpStem.back() == '+')
                {
                    dpStem.pop_back();
                }
                if (dpStem.empty()) dpStem = netName;
                out << "|RECORD=DifferentialPair|NAME=" << SanitizePipeValue(dpStem)
                    << "|POSITIVENETNAME=" << SanitizePipeValue(netName)
                    << "|NEGATIVENETNAME=" << SanitizePipeValue(comp)
                    << "|ENABLED=TRUE\r\n";
                ++aStats.pcb_diff_pairs;
            }
        }
    }

    // Emit Differential Pair Classes (KIND=6)
    for (const auto& [clsName, dpNames] : dpClassMembers)
    {
        if (clsName == "Default" || dpNames.empty()) continue;
        out << "|RECORD=Class|KIND=6|NAME=" << SanitizePipeValue(clsName)
            << "|UNIQUEID=" << MakeAltiumUid8("DPC:" + clsName);
        for (std::size_t k = 0; k < dpNames.size(); ++k)
        {
            out << "|M" << k << "=" << SanitizePipeValue(dpNames[k]);
        }
        out << "\r\n";
    }

    // 7. Design Rules (RECORD=Rule)
    auto emitRule = [&](const std::string& body) {
        out << "|RECORD=Rule|SELECTION=FALSE|ENABLED=TRUE" << body << "\r\n";
        ++aStats.pcb_rules;
    };
    emitRule("|NAME=Clearance|RULEKIND=Clearance|PRIORITY=1|SCOPE1EXPRESSION=All|SCOPE2EXPRESSION=All|GAP=" +
             FmtMil(projRules.min_clearance_mm));
    emitRule("|NAME=Width|RULEKIND=Width|PRIORITY=1|SCOPE1EXPRESSION=All|SCOPE2EXPRESSION=All|MINLIMIT=" +
             FmtMil(projRules.min_track_width_mm) + "|PREFERREDWIDTH=" +
             FmtMil(std::max(projRules.min_track_width_mm, 0.25)) + "|MAXLIMIT=200mil");
    emitRule("|NAME=RoutingVias|RULEKIND=RoutingVias|PRIORITY=1|SCOPE1EXPRESSION=All|SCOPE2EXPRESSION=All|WIDTH=" +
             FmtMil(std::max(projRules.min_via_diam_mm, 0.50)) + "|MINWIDTH=" +
             FmtMil(projRules.min_via_diam_mm) + "|MAXWIDTH=80mil|HOLEWIDTH=" +
             FmtMil(std::max(projRules.min_via_drill_mm, 0.25)) + "|MINHOLEWIDTH=" +
             FmtMil(projRules.min_via_drill_mm) + "|MAXHOLEWIDTH=40mil");
    emitRule("|NAME=HoleSize|RULEKIND=HoleSize|PRIORITY=1|SCOPE1EXPRESSION=All|SCOPE2EXPRESSION=All|MINLIMIT=" +
             FmtMil(projRules.min_hole_diam_mm) + "|MAXLIMIT=400mil");
    emitRule("|NAME=HoleToHoleClearance|RULEKIND=HoleToHoleClearance|PRIORITY=1|SCOPE1EXPRESSION=All|SCOPE2EXPRESSION=All|GAP=" +
             FmtMil(projRules.min_hole_clearance_mm));
    emitRule("|NAME=BoardOutlineClearance|RULEKIND=BoardOutlineClearance|PRIORITY=1|SCOPE1EXPRESSION=All|SCOPE2EXPRESSION=All|GAP=" +
             FmtMil(projRules.min_edge_clearance_mm));
    emitRule("|NAME=MinimumAnnularRing|RULEKIND=MinimumAnnularRing|PRIORITY=1|SCOPE1EXPRESSION=All|SCOPE2EXPRESSION=All|MINLIMIT=" +
             FmtMil(projRules.min_via_annular_mm));
    emitRule("|NAME=SolderMaskExpansion|RULEKIND=SolderMaskExpansion|PRIORITY=1|SCOPE1EXPRESSION=All|SCOPE2EXPRESSION=All|EXPANSION=" +
             FmtMil(projRules.solder_mask_exp_mm));
    emitRule("|NAME=PasteMaskExpansion|RULEKIND=PasteMaskExpansion|PRIORITY=1|SCOPE1EXPRESSION=All|SCOPE2EXPRESSION=All|EXPANSION=" +
             FmtMil(projRules.paste_mask_exp_mm));

    int rulePrio = 2;
    for (const auto& nc : projRules.net_classes)
    {
        if (nc.name == "Default") continue;
        const std::string scope = "InNetClass('" + SanitizePipeValue(nc.name) + "')";
        if (nc.clearance_mm > 0.0)
        {
            emitRule("|NAME=Clearance_" + SanitizePipeValue(nc.name) +
                     "|RULEKIND=Clearance|PRIORITY=" + std::to_string(rulePrio++) +
                     "|SCOPE1EXPRESSION=" + scope + "|SCOPE2EXPRESSION=All|GAP=" +
                     FmtMil(nc.clearance_mm));
        }
        if (nc.track_w_mm > 0.0)
        {
            emitRule("|NAME=Width_" + SanitizePipeValue(nc.name) +
                     "|RULEKIND=Width|PRIORITY=" + std::to_string(rulePrio++) +
                     "|SCOPE1EXPRESSION=" + scope + "|SCOPE2EXPRESSION=All|MINLIMIT=" +
                     FmtMil(std::min(projRules.min_track_width_mm, nc.track_w_mm)) +
                     "|PREFERREDWIDTH=" + FmtMil(nc.track_w_mm) +
                     "|MAXLIMIT=" + FmtMil(std::max(nc.track_w_mm * 2.0, 2.5)));
        }
        if (nc.dp_width_mm > 0.0 && nc.dp_gap_mm > 0.0)
        {
            const std::string dpScope = dpClassMembers.count(nc.name)
                                            ? ("InDifferentialPairClass('" + SanitizePipeValue(nc.name) + "')")
                                            : scope;
            emitRule("|NAME=DiffPairs_" + SanitizePipeValue(nc.name) +
                     "|RULEKIND=DiffPairsRouting|PRIORITY=" + std::to_string(rulePrio++) +
                     "|SCOPE1EXPRESSION=" + dpScope + "|SCOPE2EXPRESSION=All|MINGAP=" +
                     FmtMil(nc.dp_gap_mm * 0.9) + "|GAP=" + FmtMil(nc.dp_gap_mm) +
                     "|MAXGAP=" + FmtMil(nc.dp_gap_mm * 1.1) + "|MINLIMIT=" +
                     FmtMil(nc.dp_width_mm * 0.9) + "|PREFERREDWIDTH=" + FmtMil(nc.dp_width_mm) +
                     "|MAXLIMIT=" + FmtMil(nc.dp_width_mm * 1.1));
        }
    }

    // 8. Components & their Pads, Texts, and Graphics
    int stepModelCount    = 0;
    int customPadCount    = 0;
    int teardropItemCount = 0;

    auto emitTrack = [&](const std::string& aLayer, double x1Mm, double y1Mm, double x2Mm, double y2Mm,
                         double wMm, int aNetId, int aCompId, bool aKeepout = false) {
        if (aLayer.empty()) return;
        out << "|RECORD=Track|SELECTION=FALSE|LAYER=" << aLayer
            << "|LOCKED=FALSE|POLYGONOUTLINE=" << (aKeepout ? "TRUE" : "FALSE");
        if (aCompId >= 0) out << "|COMPONENT=" << aCompId;
        if (aNetId >= 0) out << "|NET=" << aNetId;
        if (aKeepout) out << "|KEEPOUT=TRUE";
        out << "|X1=" << fmtAltX(x1Mm) << "|Y1=" << fmtAltY(y1Mm)
            << "|X2=" << fmtAltX(x2Mm) << "|Y2=" << fmtAltY(y2Mm)
            << "|WIDTH=" << FmtMil(std::max(0.05, wMm)) << "\r\n";
        ++aStats.pcb_tracks;
    };

    auto emitArc = [&](const std::string& aLayer, double cxMm, double cyMm, double rMm,
                       double startDeg, double endDeg, double wMm, int aNetId, int aCompId, bool aKeepout = false) {
        if (aLayer.empty() || rMm <= 1e-6) return;
        out << "|RECORD=Arc|SELECTION=FALSE|LAYER=" << aLayer << "|LOCKED=FALSE";
        if (aCompId >= 0) out << "|COMPONENT=" << aCompId;
        if (aNetId >= 0) out << "|NET=" << aNetId;
        out << "|KEEPOUT=" << (aKeepout ? "TRUE" : "FALSE")
            << "|LOCATION.X=" << fmtAltX(cxMm) << "|LOCATION.Y=" << fmtAltY(cyMm)
            << "|RADIUS=" << FmtMil(rMm) << "|SECONDARYRADIUS=" << FmtMil(rMm)
            << "|STARTANGLE=" << FmtNum(startDeg, 3) << "|ENDANGLE=" << FmtNum(endDeg, 3)
            << "|WIDTH=" << FmtMil(std::max(0.05, wMm)) << "\r\n";
        ++aStats.pcb_arcs;
    };

    auto emitText = [&](const std::string& aLayer, const std::string& aText, double xMm, double yMm,
                        double heightMm, double strokeMm, double rotDeg, bool aMirror,
                        int aCompId, bool aIsDesignator, bool aIsComment) {
        if (aLayer.empty() || aText.empty()) return;
        out << "|RECORD=Text|SELECTION=FALSE|LAYER=" << aLayer << "|LOCKED=FALSE";
        if (aCompId >= 0) out << "|COMPONENT=" << aCompId;
        if (aIsDesignator) out << "|DESIGNATOR=True";
        if (aIsComment) out << "|COMMENT=True";
        out << "|FONTNAME=Arial|USETTFONTS=FALSE"
            << "|TEXT=" << AsciiFallbackForProp(aText)
            << "|WIDESTRING=" << FormatAltiumWideString(aText)
            << "|WIDTH=" << FmtMil(std::max(0.10, strokeMm))
            << "|HEIGHT=" << FmtMil(std::max(0.50, heightMm))
            << "|ROTATION=" << FmtNum(NormalizeDeg360(rotDeg), 2)
            << "|MIRROR=" << (aMirror ? "TRUE" : "FALSE")
            << "|X=" << fmtAltX(xMm) << "|Y=" << fmtAltY(yMm) << "\r\n";
        ++aStats.pcb_texts;
    };

    for (std::size_t i = 1; i < root.children.size(); ++i)
    {
        const auto& n = root.children[i];
        if (!n.is_list) continue;
        const std::string& h = n.Head();

        // --- Footprint -> RECORD=Component + Pads + Texts + Graphics ---
        if (h == "footprint" || h == "module")
        {
            const std::string fpFull = AtomAt(n, 1);
            const std::string fpName = StripLibPrefix(fpFull);
            const std::string fpLay  = FindChild(n, "layer") ? AtomAt(*FindChild(n, "layer"), 1, "F.Cu") : "F.Cu";
            const bool        isBot  = (fpLay == "B.Cu");
            double            fx = 0.0, fy = 0.0, frot = 0.0;
            (void)ParseAtXYAngle(n, fx, fy, &frot);
            const bool locked = HasFlag(n, "locked");

            // Extract Reference & Value from KiCad 8/9/10 (property ...) or legacy (fp_text ...)
            struct FpFieldInfo
            {
                std::string text;
                std::string layer;
                double      lx = 0.0, ly = 0.0, ang = 0.0;
                double      h = 1.0, stroke = 0.15;
                bool        hidden = false;
                bool        present = false;
            };
            FpFieldInfo refField, valField;
            std::string fpUuid;
            if (const SExprNode* uu = FindChild(n, "uuid")) fpUuid = AtomAt(*uu, 1);

            for (std::size_t k = 1; k < n.children.size(); ++k)
            {
                const auto& ch = n.children[k];
                if (!ch.is_list) continue;
                const std::string& chH = ch.Head();
                if (chH == "property" || chH == "fp_text")
                {
                    const std::string key = AtomAt(ch, 1);
                    const std::string val = AtomAt(ch, 2);
                    FpFieldInfo*      dst = nullptr;
                    if (key == "Reference" || key == "reference") dst = &refField;
                    else if (key == "Value" || key == "value") dst = &valField;
                    if (dst)
                    {
                        dst->present = true;
                        dst->text    = val;
                        (void)ParseAtXYAngle(ch, dst->lx, dst->ly, &dst->ang);
                        dst->layer   = FindChild(ch, "layer") ? AtomAt(*FindChild(ch, "layer"), 1, isBot ? "B.SilkS" : "F.SilkS")
                                                              : (isBot ? "B.SilkS" : "F.SilkS");
                        dst->hidden  = HasFlag(ch, "hide");
                        if (const SExprNode* eff = FindChild(ch, "effects"))
                        {
                            if (HasFlag(*eff, "hide")) dst->hidden = true;
                            if (const SExprNode* font = FindChild(*eff, "font"))
                            {
                                double fw = 1.0, fh = 1.0;
                                if (ParseXYNode(*font, "size", fw, fh)) dst->h = fh;
                                if (const SExprNode* th = FindChild(*font, "thickness")) dst->stroke = DoubleAtOr(*th, 1, 0.15);
                            }
                        }
                    }
                }
                else if (chH == "model")
                {
                    ++stepModelCount;
                }
            }

            // Local footprint (lx, ly) [KiCad Y-down] -> board (wx, wy) [KiCad Y-down]
            const double rad = frot * kDegToRad;
            const double cs  = std::cos(rad);
            const double sn  = std::sin(rad);
            auto fpPtToBoard = [&](double lx, double ly) -> std::pair<double, double> {
                return {fx + lx * cs + ly * sn, fy - lx * sn + ly * cs};
            };

            std::string srcUid = MakeAltiumUid8(fpUuid.empty() ? (refField.text + ":" + fpName) : fpUuid);
            if (!refField.text.empty())
            {
                auto it = aRefToSchUid.find(refField.text);
                if (it != aRefToSchUid.end())
                {
                    srcUid = it->second;
                }
            }

            const int compId = aStats.pcb_components++;
            out << "|RECORD=Component|ID=" << compId
                << "|LAYER=" << (isBot ? "BOTTOM" : "TOP")
                << "|X=" << fmtAltX(fx) << "|Y=" << fmtAltY(fy)
                << "|ROTATION=" << FmtNum(NormalizeDeg360(frot), 2)
                << "|LOCKED=" << (locked ? "TRUE" : "FALSE")
                << "|PATTERN=" << SanitizePipeValue(fpName.empty() ? "FOOTPRINT" : fpName)
                << "|SOURCEDESIGNATOR=" << SanitizePipeValue(refField.text)
                << "|SOURCELIBREFERENCE=" << SanitizePipeValue(valField.text)
                << "|NAMEON=" << ((refField.present && !refField.hidden) ? "TRUE" : "FALSE")
                << "|COMMENTON=" << ((valField.present && !valField.hidden) ? "TRUE" : "FALSE")
                << "|SOURCEUNIQUEID=" << srcUid << "\r\n";

            // Emit Component Designator & Comment Text records
            if (refField.present && !refField.text.empty())
            {
                const auto [wx, wy] = fpPtToBoard(refField.lx, refField.ly);
                std::string lay     = MapKiCadPcbLayerToAltium(refField.layer);
                if (lay.empty()) lay = isBot ? "BOTTOMOVERLAY" : "TOPOVERLAY";
                emitText(lay, refField.text, wx, wy, refField.h, refField.stroke, refField.ang, isBot,
                         compId, true, false);
            }
            if (valField.present && !valField.text.empty())
            {
                const auto [wx, wy] = fpPtToBoard(valField.lx, valField.ly);
                std::string lay     = MapKiCadPcbLayerToAltium(valField.layer);
                if (lay.empty()) lay = isBot ? "BOTTOMOVERLAY" : "TOPOVERLAY";
                emitText(lay, valField.text, wx, wy, valField.h, valField.stroke, valField.ang, isBot,
                         compId, false, true);
            }

            // Emit Footprint Pads & Graphics
            for (std::size_t k = 1; k < n.children.size(); ++k)
            {
                const auto& ch = n.children[k];
                if (!ch.is_list) continue;
                const std::string& chH = ch.Head();

                if (chH == "pad")
                {
                    const std::string padName  = AtomAt(ch, 1);
                    const std::string padType  = AtomAt(ch, 2, "smd");
                    const std::string padShape = AtomAt(ch, 3, "rect");
                    double            plx = 0.0, ply = 0.0, pang = 0.0;
                    (void)ParseAtXYAngle(ch, plx, ply, &pang);
                    double sxMm = 1.0, syMm = 1.0;
                    (void)ParseXYNode(ch, "size", sxMm, syMm);
                    const auto [wx, wy] = fpPtToBoard(plx, ply);
                    const int netId     = resolveAltNetId(ch);

                    // Determine pad layer
                    std::string altPadLayer = isBot ? "BOTTOM" : "TOP";
                    if (padType == "thru_hole" || padType == "np_thru_hole")
                    {
                        altPadLayer = "MULTILAYER";
                    }
                    else if (const SExprNode* lays = FindChild(ch, "layers"))
                    {
                        bool hasF = false, hasB = false, hasStar = false;
                        for (std::size_t li = 1; li < lays->children.size(); ++li)
                        {
                            const std::string l = AtomAt(*lays, li);
                            if (l == "*.Cu") hasStar = true;
                            else if (l == "F.Cu") hasF = true;
                            else if (l == "B.Cu") hasB = true;
                        }
                        if (hasStar || (hasF && hasB)) altPadLayer = "MULTILAYER";
                        else if (hasB && !hasF) altPadLayer = "BOTTOM";
                        else if (hasF) altPadLayer = "TOP";
                    }

                    // Determine drill hole
                    double drillX = 0.0, drillY = 0.0;
                    bool   isSlot = false;
                    if (const SExprNode* dr = FindChild(ch, "drill"))
                    {
                        std::size_t idx = 1;
                        if (AtomAt(*dr, 1) == "oval")
                        {
                            isSlot = true;
                            idx    = 2;
                        }
                        drillX = DoubleAtOr(*dr, idx, 0.0);
                        drillY = DoubleAtOr(*dr, idx + 1, drillX);
                        if (isSlot && std::abs(drillX - drillY) < 1e-4)
                        {
                            isSlot = false;
                        }
                    }

                    // Determine Altium pad shape & corner radius %
                    std::string altShape = "RECTANGLE";
                    int         crPct    = 0;
                    if (padShape == "circle" || padShape == "oval")
                    {
                        altShape = "ROUND";
                    }
                    else if (padShape == "roundrect")
                    {
                        altShape = "ROUNDEDRECTANGLE";
                        double ratio = 0.25;
                        if (const SExprNode* rr = FindChild(ch, "roundrect_rratio"))
                        {
                            ratio = DoubleAtOr(*rr, 1, 0.25);
                        }
                        crPct = std::clamp(static_cast<int>(std::lround(ratio * 200.0)), 1, 100);
                    }
                    else if (padShape == "trapezoid" || padShape == "custom")
                    {
                        altShape = "RECTANGLE";
                        ++customPadCount;
                    }

                    const bool plated = (padType != "np_thru_hole");
                    const double holeDiaMm = isSlot ? std::min(drillX, drillY) : drillX;
                    const double slotLenMm = isSlot ? std::max(drillX, drillY) : holeDiaMm;
                    const double slotRot   = (isSlot && drillY > drillX) ? 90.0 : 0.0;

                    out << "|RECORD=Pad|COMPONENT=" << compId;
                    if (netId >= 0) out << "|NET=" << netId;
                    out << "|LAYER=" << altPadLayer
                        << "|ROTATION=" << FmtNum(NormalizeDeg360(pang), 2)
                        << "|NAME=" << SanitizePipeValue(padName)
                        << "|HOLESIZE=" << FmtMil(holeDiaMm)
                        << "|PLATED=" << (plated ? "TRUE" : "FALSE")
                        << "|LOCKED=FALSE"
                        << "|HOLETYPE=" << (isSlot ? 2 : 0)
                        << "|HOLEWIDTH=" << FmtMil(slotLenMm)
                        << "|HOLEROTATION=" << FmtNum(slotRot, 1)
                        << "|PADXOFFSET0=0mil|PADYOFFSET0=0mil"
                        << "|X=" << fmtAltX(wx) << "|Y=" << fmtAltY(wy)
                        << "|TOPSHAPE=" << altShape
                        << "|TOPXSIZE=" << FmtMil(sxMm) << "|TOPYSIZE=" << FmtMil(syMm)
                        << "|TOPLAYERCRPCT=" << crPct
                        << "|MIDSHAPE=" << altShape
                        << "|MIDXSIZE=" << FmtMil(sxMm) << "|MIDYSIZE=" << FmtMil(syMm)
                        << "|MIDLAYER1CRPCT=" << crPct
                        << "|BOTSHAPE=" << altShape
                        << "|BOTXSIZE=" << FmtMil(sxMm) << "|BOTYSIZE=" << FmtMil(syMm)
                        << "|BOTTOMLAYERCRPCT=" << crPct
                        << "|PADMODE=0|SHAPE=" << altShape
                        << "|XSIZE=" << FmtMil(sxMm) << "|YSIZE=" << FmtMil(syMm);

                    if (const SExprNode* sm = FindChild(ch, "solder_mask_margin"))
                    {
                        const double v = DoubleAtOr(*sm, 1, 0.0);
                        out << "|SOLDERMASKEXPANSIONMODE=Manual|SOLDERMASKEXPANSION_MANUAL=" << FmtMil(v);
                    }
                    else
                    {
                        out << "|SOLDERMASKEXPANSIONMODE=Rule";
                    }
                    if (const SExprNode* pm = FindChild(ch, "solder_paste_margin"))
                    {
                        const double v = DoubleAtOr(*pm, 1, 0.0);
                        out << "|PASTEMASKEXPANSIONMODE=Manual|PASTEMASKEXPANSION_MANUAL=" << FmtMil(v);
                    }
                    else
                    {
                        out << "|PASTEMASKEXPANSIONMODE=Rule";
                    }
                    out << "\r\n";
                    ++aStats.pcb_pads;
                }
                else if (chH == "fp_line")
                {
                    double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
                    if (ParseXYNode(ch, "start", x1, y1) && ParseXYNode(ch, "end", x2, y2))
                    {
                        const std::string lay = MapKiCadPcbLayerToAltium(
                            FindChild(ch, "layer") ? AtomAt(*FindChild(ch, "layer"), 1) : "");
                        const auto [wx1, wy1] = fpPtToBoard(x1, y1);
                        const auto [wx2, wy2] = fpPtToBoard(x2, y2);
                        emitTrack(lay, wx1, wy1, wx2, wy2, ParseStrokeWidthMm(ch, 0.12), -1, compId);
                    }
                }
                else if (chH == "fp_rect")
                {
                    double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
                    if (ParseXYNode(ch, "start", x1, y1) && ParseXYNode(ch, "end", x2, y2))
                    {
                        const std::string lay = MapKiCadPcbLayerToAltium(
                            FindChild(ch, "layer") ? AtomAt(*FindChild(ch, "layer"), 1) : "");
                        const double w        = ParseStrokeWidthMm(ch, 0.12);
                        const auto   p1       = fpPtToBoard(x1, y1);
                        const auto   p2       = fpPtToBoard(x2, y1);
                        const auto   p3       = fpPtToBoard(x2, y2);
                        const auto   p4       = fpPtToBoard(x1, y2);
                        emitTrack(lay, p1.first, p1.second, p2.first, p2.second, w, -1, compId);
                        emitTrack(lay, p2.first, p2.second, p3.first, p3.second, w, -1, compId);
                        emitTrack(lay, p3.first, p3.second, p4.first, p4.second, w, -1, compId);
                        emitTrack(lay, p4.first, p4.second, p1.first, p1.second, w, -1, compId);
                    }
                }
                else if (chH == "fp_circle")
                {
                    double cx = 0, cy = 0, ex = 0, ey = 0;
                    if (ParseXYNode(ch, "center", cx, cy) && ParseXYNode(ch, "end", ex, ey))
                    {
                        const std::string lay = MapKiCadPcbLayerToAltium(
                            FindChild(ch, "layer") ? AtomAt(*FindChild(ch, "layer"), 1) : "");
                        const auto [wcx, wcy] = fpPtToBoard(cx, cy);
                        const double r        = std::hypot(ex - cx, ey - cy);
                        emitArc(lay, wcx, wcy, r, 0.0, 360.0, ParseStrokeWidthMm(ch, 0.12), -1, compId);
                    }
                }
                else if (chH == "fp_arc")
                {
                    double sx = 0, sy = 0, mx = 0, my = 0, ex = 0, ey = 0;
                    if (ParseXYNode(ch, "start", sx, sy) && ParseXYNode(ch, "mid", mx, my) &&
                        ParseXYNode(ch, "end", ex, ey))
                    {
                        const std::string lay = MapKiCadPcbLayerToAltium(
                            FindChild(ch, "layer") ? AtomAt(*FindChild(ch, "layer"), 1) : "");
                        const auto pS  = fpPtToBoard(sx, sy);
                        const auto pM  = fpPtToBoard(mx, my);
                        const auto pE  = fpPtToBoard(ex, ey);
                        const auto arc = SolveAltiumArcFromThreePointsYUp(
                            toAltXMil(pS.first), toAltYMil(pS.second),
                            toAltXMil(pM.first), toAltYMil(pM.second),
                            toAltXMil(pE.first), toAltYMil(pE.second));
                        if (arc.valid)
                        {
                            const double cxMm = minX + (arc.cx - kOriginOffsetMil) * kMmPerMil;
                            const double cyMm = maxY - (arc.cy - kOriginOffsetMil) * kMmPerMil;
                            emitArc(lay, cxMm, cyMm, arc.radius * kMmPerMil,
                                    arc.start_deg_ccw, arc.end_deg_ccw,
                                    ParseStrokeWidthMm(ch, 0.12), -1, compId);
                        }
                    }
                }
                else if (chH == "fp_poly")
                {
                    const std::string lay = MapKiCadPcbLayerToAltium(
                        FindChild(ch, "layer") ? AtomAt(*FindChild(ch, "layer"), 1) : "");
                    if (const SExprNode* pts = FindChild(ch, "pts"); pts && !lay.empty())
                    {
                        std::vector<std::pair<double, double>> wpts;
                        for (std::size_t pi = 1; pi < pts->children.size(); ++pi)
                        {
                            if (pts->children[pi].is_list && pts->children[pi].Head() == "xy")
                            {
                                double x = 0, y = 0;
                                if (DoubleAt(pts->children[pi], 1, x) && DoubleAt(pts->children[pi], 2, y))
                                {
                                    wpts.push_back(fpPtToBoard(x, y));
                                }
                            }
                        }
                        if (wpts.size() >= 3)
                        {
                            out << "|RECORD=Region|COMPONENT=" << compId
                                << "|SELECTION=FALSE|LAYER=" << lay
                                << "|LOCKED=FALSE|POLYGONOUTLINE=FALSE|ISSHAPEBASED=TRUE|KIND=0"
                                << "|MAINCONTOURVERTEXCOUNT=" << wpts.size();
                            for (std::size_t vi = 0; vi < wpts.size(); ++vi)
                            {
                                out << "|KIND" << vi << "=0|VX" << vi << "=" << fmtAltX(wpts[vi].first)
                                    << "|VY" << vi << "=" << fmtAltY(wpts[vi].second)
                                    << "|CX" << vi << "=0mil|CY" << vi << "=0mil|SA" << vi
                                    << "=0|EA" << vi << "=0|R" << vi << "=0mil";
                            }
                            out << "\r\n";
                        }
                    }
                }
            }
        }
        // --- Routed Copper Track Segment ---
        else if (h == "segment")
        {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            if (ParseXYNode(n, "start", x1, y1) && ParseXYNode(n, "end", x2, y2))
            {
                const std::string lay = MapKiCadPcbLayerToAltium(
                    FindChild(n, "layer") ? AtomAt(*FindChild(n, "layer"), 1) : "F.Cu");
                const double w = FindChild(n, "width") ? DoubleAtOr(*FindChild(n, "width"), 1, 0.25) : 0.25;
                emitTrack(lay, x1, y1, x2, y2, w, resolveAltNetId(n), -1);
            }
        }
        // --- Routed Copper Arc ---
        else if (h == "arc")
        {
            double sx = 0, sy = 0, mx = 0, my = 0, ex = 0, ey = 0;
            if (ParseXYNode(n, "start", sx, sy) && ParseXYNode(n, "mid", mx, my) &&
                ParseXYNode(n, "end", ex, ey))
            {
                const std::string lay = MapKiCadPcbLayerToAltium(
                    FindChild(n, "layer") ? AtomAt(*FindChild(n, "layer"), 1) : "F.Cu");
                const double w   = FindChild(n, "width") ? DoubleAtOr(*FindChild(n, "width"), 1, 0.25) : 0.25;
                const auto   arc = SolveAltiumArcFromThreePointsYUp(
                    toAltXMil(sx), toAltYMil(sy),
                    toAltXMil(mx), toAltYMil(my),
                    toAltXMil(ex), toAltYMil(ey));
                if (arc.valid)
                {
                    const double cxMm = minX + (arc.cx - kOriginOffsetMil) * kMmPerMil;
                    const double cyMm = maxY - (arc.cy - kOriginOffsetMil) * kMmPerMil;
                    emitArc(lay, cxMm, cyMm, arc.radius * kMmPerMil,
                            arc.start_deg_ccw, arc.end_deg_ccw, w, resolveAltNetId(n), -1);
                }
            }
        }
        // --- Via (Through-Hole, Blind, Buried, Microvia) ---
        else if (h == "via")
        {
            double x = 0.0, y = 0.0;
            if (!ParseAtXYAngle(n, x, y)) continue;
            const double sizeMm  = FindChild(n, "size") ? DoubleAtOr(*FindChild(n, "size"), 1, 0.6) : 0.6;
            const double drillMm = FindChild(n, "drill") ? DoubleAtOr(*FindChild(n, "drill"), 1, 0.3) : 0.3;
            std::string  startL  = "TOP";
            std::string  endL    = "BOTTOM";
            if (const SExprNode* lays = FindChild(n, "layers"))
            {
                const std::string l1 = MapKiCadPcbLayerToAltium(AtomAt(*lays, 1, "F.Cu"));
                const std::string l2 = MapKiCadPcbLayerToAltium(AtomAt(*lays, 2, "B.Cu"));
                if (!l1.empty()) startL = l1;
                if (!l2.empty()) endL = l2;
            }
            const int netId = resolveAltNetId(n);
            out << "|RECORD=Via|SELECTION=FALSE|LAYER=MULTILAYER|LOCKED=FALSE";
            if (netId >= 0) out << "|NET=" << netId;
            out << "|X=" << fmtAltX(x) << "|Y=" << fmtAltY(y)
                << "|DIAMETER=" << FmtMil(sizeMm)
                << "|HOLESIZE=" << FmtMil(drillMm)
                << "|STARTLAYER=" << startL << "|ENDLAYER=" << endL
                << "|TENTINGTOP=FALSE|TENTINGBOTTOM=FALSE|DIAMETER_STACKMODE=0\r\n";
            ++aStats.pcb_vias;
        }
        // --- Copper Pour Zone / Keepout Zone ---
        else if (h == "zone")
        {
            if (HasFlag(n, "teardrop"))
            {
                ++teardropItemCount;
                continue;
            }
            const SExprNode* poly = FindChild(n, "polygon");
            const SExprNode* pts  = poly ? FindChild(*poly, "pts") : nullptr;
            if (!pts) continue;

            std::vector<std::pair<double, double>> zpts;
            for (std::size_t pi = 1; pi < pts->children.size(); ++pi)
            {
                if (pts->children[pi].is_list && pts->children[pi].Head() == "xy")
                {
                    double x = 0, y = 0;
                    if (DoubleAt(pts->children[pi], 1, x) && DoubleAt(pts->children[pi], 2, y))
                    {
                        zpts.emplace_back(x, y);
                    }
                }
            }
            if (zpts.size() < 3) continue;

            // Resolve one or multiple layers (KiCad zones can specify (layer "F.Cu") or (layers "F.Cu" "B.Cu"))
            std::vector<std::string> zLayers;
            if (const SExprNode* ln = FindChild(n, "layer"))
            {
                const std::string al = MapKiCadPcbLayerToAltium(AtomAt(*ln, 1));
                if (!al.empty()) zLayers.push_back(al);
            }
            else if (const SExprNode* lns = FindChild(n, "layers"))
            {
                for (std::size_t li = 1; li < lns->children.size(); ++li)
                {
                    const std::string rawL = AtomAt(*lns, li);
                    if (rawL == "*.Cu")
                    {
                        for (const auto& st : stackup)
                        {
                            zLayers.push_back(st.alt_layer_id == 1 ? "TOP"
                                              : (st.alt_layer_id == 32 ? "BOTTOM"
                                                 : ("MID" + std::to_string(st.alt_layer_id - 1))));
                        }
                    }
                    else
                    {
                        const std::string al = MapKiCadPcbLayerToAltium(rawL);
                        if (!al.empty()) zLayers.push_back(al);
                    }
                }
            }

            const bool isKeepout = (FindChild(n, "keepout") != nullptr);
            const int  netId     = resolveAltNetId(n);
            const int  priority  = FindChild(n, "priority")
                                       ? static_cast<int>(std::lround(DoubleAtOr(*FindChild(n, "priority"), 1, 0.0)))
                                       : 0;
            const double minThick = FindChild(n, "min_thickness")
                                        ? DoubleAtOr(*FindChild(n, "min_thickness"), 1, 0.25)
                                        : 0.25;

            for (const auto& altLayer : zLayers)
            {
                if (isKeepout)
                {
                    out << "|RECORD=Region|SELECTION=FALSE|LAYER=" << altLayer
                        << "|LOCKED=FALSE|KEEPOUT=TRUE|KEEPOUTRESTRIC=31|ISSHAPEBASED=TRUE|KIND=1"
                        << "|MAINCONTOURVERTEXCOUNT=" << zpts.size();
                    for (std::size_t vi = 0; vi < zpts.size(); ++vi)
                    {
                        out << "|KIND" << vi << "=0|VX" << vi << "=" << fmtAltX(zpts[vi].first)
                            << "|VY" << vi << "=" << fmtAltY(zpts[vi].second)
                            << "|CX" << vi << "=0mil|CY" << vi << "=0mil|SA" << vi
                            << "=0|EA" << vi << "=0|R" << vi << "=0mil";
                    }
                    out << "\r\n";
                }
                else
                {
                    out << "|RECORD=Polygon|SELECTION=FALSE|LAYER=" << altLayer << "|LOCKED=FALSE";
                    if (netId >= 0) out << "|NET=" << netId;
                    out << "|POLYGONTYPE=Polygon|HATCHSTYLE=Solid|POURINDEX=" << priority
                        << "|POUROVER=SameNet|REMOVEDEAD=TRUE|REMOVENECKS=TRUE"
                        << "|TRACKWIDTH=" << FmtMil(minThick) << "|GRIDSIZE=10mil|MINPRIMLENGTH=3mil"
                        << "|USEOCTAGONS=FALSE|SHELVED=FALSE";
                    for (std::size_t vi = 0; vi < zpts.size(); ++vi)
                    {
                        out << "|KIND" << vi << "=0|VX" << vi << "=" << fmtAltX(zpts[vi].first)
                            << "|VY" << vi << "=" << fmtAltY(zpts[vi].second)
                            << "|CX" << vi << "=0mil|CY" << vi << "=0mil|SA" << vi
                            << "=0|EA" << vi << "=0|R" << vi << "=0mil";
                    }
                    out << "\r\n";
                }
                ++aStats.pcb_zones;
            }
        }
        // --- Board-level Graphics (including Edge.Cuts outlines -> KEEPOUT) ---
        else if (h == "gr_line")
        {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            if (ParseXYNode(n, "start", x1, y1) && ParseXYNode(n, "end", x2, y2))
            {
                const std::string rawLay = FindChild(n, "layer") ? AtomAt(*FindChild(n, "layer"), 1) : "";
                const std::string lay    = MapKiCadPcbLayerToAltium(rawLay);
                emitTrack(lay, x1, y1, x2, y2, ParseStrokeWidthMm(n, 0.15), -1, -1, rawLay == "Edge.Cuts");
            }
        }
        else if (h == "gr_rect")
        {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
            if (ParseXYNode(n, "start", x1, y1) && ParseXYNode(n, "end", x2, y2))
            {
                const std::string rawLay = FindChild(n, "layer") ? AtomAt(*FindChild(n, "layer"), 1) : "";
                const std::string lay    = MapKiCadPcbLayerToAltium(rawLay);
                const double      w      = ParseStrokeWidthMm(n, 0.15);
                const bool        ko     = (rawLay == "Edge.Cuts");
                emitTrack(lay, x1, y1, x2, y1, w, -1, -1, ko);
                emitTrack(lay, x2, y1, x2, y2, w, -1, -1, ko);
                emitTrack(lay, x2, y2, x1, y2, w, -1, -1, ko);
                emitTrack(lay, x1, y2, x1, y1, w, -1, -1, ko);
            }
        }
        else if (h == "gr_circle")
        {
            double cx = 0, cy = 0, ex = 0, ey = 0;
            if (ParseXYNode(n, "center", cx, cy) && ParseXYNode(n, "end", ex, ey))
            {
                const std::string rawLay = FindChild(n, "layer") ? AtomAt(*FindChild(n, "layer"), 1) : "";
                const std::string lay    = MapKiCadPcbLayerToAltium(rawLay);
                emitArc(lay, cx, cy, std::hypot(ex - cx, ey - cy), 0.0, 360.0,
                        ParseStrokeWidthMm(n, 0.15), -1, -1, rawLay == "Edge.Cuts");
            }
        }
        else if (h == "gr_arc")
        {
            double sx = 0, sy = 0, mx = 0, my = 0, ex = 0, ey = 0;
            if (ParseXYNode(n, "start", sx, sy) && ParseXYNode(n, "mid", mx, my) &&
                ParseXYNode(n, "end", ex, ey))
            {
                const std::string rawLay = FindChild(n, "layer") ? AtomAt(*FindChild(n, "layer"), 1) : "";
                const std::string lay    = MapKiCadPcbLayerToAltium(rawLay);
                const auto        arc    = SolveAltiumArcFromThreePointsYUp(
                    toAltXMil(sx), toAltYMil(sy),
                    toAltXMil(mx), toAltYMil(my),
                    toAltXMil(ex), toAltYMil(ey));
                if (arc.valid)
                {
                    const double cxMm = minX + (arc.cx - kOriginOffsetMil) * kMmPerMil;
                    const double cyMm = maxY - (arc.cy - kOriginOffsetMil) * kMmPerMil;
                    emitArc(lay, cxMm, cyMm, arc.radius * kMmPerMil,
                            arc.start_deg_ccw, arc.end_deg_ccw,
                            ParseStrokeWidthMm(n, 0.15), -1, -1, rawLay == "Edge.Cuts");
                }
            }
        }
        else if (h == "gr_text")
        {
            const std::string txt = AtomAt(n, 1);
            double            x = 0, y = 0, ang = 0;
            if (!txt.empty() && ParseAtXYAngle(n, x, y, &ang))
            {
                const std::string rawLay = FindChild(n, "layer") ? AtomAt(*FindChild(n, "layer"), 1) : "F.SilkS";
                const std::string lay    = MapKiCadPcbLayerToAltium(rawLay);
                double            fh = 1.0, stroke = 0.15;
                bool              mir = (rawLay.rfind("B.", 0) == 0);
                if (const SExprNode* eff = FindChild(n, "effects"))
                {
                    if (const SExprNode* font = FindChild(*eff, "font"))
                    {
                        double fw = 1.0;
                        (void)ParseXYNode(*font, "size", fw, fh);
                        if (const SExprNode* th = FindChild(*font, "thickness")) stroke = DoubleAtOr(*th, 1, 0.15);
                    }
                    if (const SExprNode* jst = FindChild(*eff, "justify"))
                    {
                        if (HasFlag(*jst, "mirror")) mir = true;
                    }
                }
                emitText(lay, txt, x, y, fh, stroke, ang, mir, -1, false, false);
            }
        }
        else if (h == "gr_poly")
        {
            const std::string rawLay = FindChild(n, "layer") ? AtomAt(*FindChild(n, "layer"), 1) : "";
            if (rawLay != "Edge.Cuts")
            {
                if (const SExprNode* pts = FindChild(n, "pts"))
                {
                    std::vector<std::pair<double, double>> poly;
                    for (std::size_t k = 1; k < pts->children.size(); ++k)
                    {
                        if (pts->children[k].is_list && pts->children[k].Head() == "xy")
                        {
                            double x = 0, y = 0;
                            if (DoubleAt(pts->children[k], 1, x) && DoubleAt(pts->children[k], 2, y))
                            {
                                poly.emplace_back(x, y);
                            }
                        }
                    }
                    if (poly.size() >= 3)
                    {
                        const std::string lay = MapKiCadPcbLayerToAltium(rawLay);
                        if (lay.empty())
                        {
                            aDiags.push_back({
                                "info",
                                "pcb",
                                "UNMAPPED_POLY_LAYER_SKIPPED",
                                "已跳过未映射至 Altium 的多边形图层: " + rawLay});
                        }
                        else
                        {
                            out << "|RECORD=Region|SELECTION=FALSE|LAYER=" << lay
                                << "|LOCKED=FALSE|POLYGONOUTLINE=FALSE|USERROUTED=TRUE|UNIONINDEX=0|PRIMITIVELOCK=TRUE"
                                << "|KIND=0|ISSHAPEBASED=FALSE|MAINCONTOURVERTEXCOUNT=" << poly.size();
                            for (std::size_t k = 0; k < poly.size(); ++k)
                            {
                                out << "|MAINCONTOURX" << k << "=" << FmtMil(toAltXMil(poly[k].first) * kMmPerMil)
                                    << "|MAINCONTOURY" << k << "=" << FmtMil(toAltYMil(poly[k].second) * kMmPerMil);
                            }
                            out << "\r\n";
                        }
                    }
                }
            }
        }
    }

    // Honest engineering diagnostics
    if (aStats.pcb_zones > 0)
    {
        aDiags.push_back({
            "info",
            "pcb",
            "POLYGON_REPOUR_REQUIRED",
            "已导出 " + std::to_string(aStats.pcb_zones) +
                " 个覆铜/禁布区轮廓。在 Altium Designer 中打开 .PcbDoc 后，请执行 Tools -> Polygon Pours -> Repour All 重新生成铺铜填充。"});
    }
    if (stepModelCount > 0)
    {
        aDiags.push_back({
            "warning",
            "pcb",
            "STEP_3D_NOT_EMBEDDED",
            "原 PCB 引用了 " + std::to_string(stepModelCount) +
                " 个 3D 封装模型；Altium ASCII .PcbDoc 格式不支持内嵌二进制 STEP 流，如需 3D 结构配合请同步导出整板 STEP 模型。"});
    }
    if (customPadCount > 0)
    {
        aDiags.push_back({
            "warning",
            "pcb",
            "CUSTOM_PAD_FALLBACK",
            "有 " + std::to_string(customPadCount) +
                " 个异形/自定义焊盘（trapezoid/custom）已降级映射为等效矩形焊盘，请在 AD 中核对焊盘外形。"});
    }
    if (teardropItemCount > 0)
    {
        aDiags.push_back({
            "info",
            "pcb",
            "TEARDROPS_OMITTED",
            "已跳过 " + std::to_string(teardropItemCount) +
                " 处 KiCad 泪滴区域，可在 Altium Designer 中通过 Tools -> Teardrops 一键重新生成。"});
    }

    std::error_code druEc;
    std::filesystem::path druPath = aPcbPath;
    druPath.replace_extension(".kicad_dru");
    if (std::filesystem::exists(druPath, druEc))
    {
        aDiags.push_back({
            "warning",
            "pcb",
            "CUSTOM_DRU_NOT_MAPPED",
            "检测到自定义规则文件 " + PathToUtf8(druPath.filename()) +
                "，基础间距/线宽/过孔/差分对规则已自动迁移，复杂自定义表达式规则需在 AD Design -> Rules 中人工核对。"});
    }

    aOutContent = out.str();
    return WriteWholeFileBinary(aOutPcbDocPath, aOutContent, aOutErr);
}

}  // namespace lixteen::fab::altium_detail
