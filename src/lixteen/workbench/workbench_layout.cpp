#include "lixteen/workbench/workbench_layout.h"

#include <algorithm>
#include <cctype>
#include <unordered_map>

namespace lixteen::workbench
{

namespace
{

std::string AsciiLower(std::string_view aText)
{
    std::string out;
    out.reserve(aText.size());
    for (unsigned char ch : aText)
    {
        if (ch >= 'A' && ch <= 'Z')
        {
            out.push_back(static_cast<char>(ch - 'A' + 'a'));
        }
        else
        {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

std::size_t Utf8CodepointCount(std::string_view aText)
{
    std::size_t count = 0;
    for (unsigned char b : aText)
    {
        if ((b & 0xC0U) != 0x80U)
        {
            ++count;
        }
    }
    return count;
}

std::string EllipsizeUtf8Chars(std::string_view aText, std::size_t aMaxChars)
{
    if (aMaxChars == 0)
    {
        return {};
    }
    if (Utf8CodepointCount(aText) <= aMaxChars)
    {
        return std::string(aText);
    }
    if (aMaxChars <= 1)
    {
        return "…";
    }

    const std::size_t keep  = aMaxChars - 1;
    std::size_t       count = 0;
    std::size_t       cut   = 0;
    for (std::size_t i = 0; i < aText.size(); ++i)
    {
        const unsigned char b = static_cast<unsigned char>(aText[i]);
        if ((b & 0xC0U) != 0x80U)
        {
            if (count == keep)
            {
                cut = i;
                break;
            }
            ++count;
        }
        cut = i + 1;
    }

    std::string out(aText.substr(0, cut));
    out += "…";
    return out;
}

struct ParsedProjPath
{
    std::string              stem;
    std::string              stem_lower;
    std::vector<std::string> dirs;  // outer -> inner
};

ParsedProjPath ParseProjectPathUtf8(std::string_view aPath)
{
    ParsedProjPath parsed;
    while (!aPath.empty() && (aPath.back() == '/' || aPath.back() == '\\'))
    {
        aPath.remove_suffix(1);
    }

    const std::size_t lastSlash = aPath.find_last_of("/\\");
    const std::string_view base =
        (lastSlash == std::string_view::npos) ? aPath : aPath.substr(lastSlash + 1);
    const std::string_view dirPart =
        (lastSlash == std::string_view::npos) ? std::string_view{} : aPath.substr(0, lastSlash);

    const std::string baseLow = AsciiLower(base);
    if (baseLow.size() > 10 && baseLow.compare(baseLow.size() - 10, 10, ".kicad_pro") == 0)
    {
        parsed.stem = std::string(base.substr(0, base.size() - 10));
    }
    else if (baseLow.size() > 4 && baseLow.compare(baseLow.size() - 4, 4, ".pro") == 0)
    {
        parsed.stem = std::string(base.substr(0, base.size() - 4));
    }
    else
    {
        parsed.stem = std::string(base);
    }
    if (parsed.stem.empty())
    {
        parsed.stem = base.empty() ? "Unnamed" : std::string(base);
    }
    parsed.stem_lower = AsciiLower(parsed.stem);

    std::size_t start = 0;
    while (start < dirPart.size())
    {
        const std::size_t next = dirPart.find_first_of("/\\", start);
        const std::string_view seg =
            (next == std::string_view::npos) ? dirPart.substr(start) : dirPart.substr(start, next - start);
        if (!seg.empty())
        {
            parsed.dirs.emplace_back(seg);
        }
        if (next == std::string_view::npos)
        {
            break;
        }
        start = next + 1;
    }
    return parsed;
}

std::string JoinLastDirSegments(const std::vector<std::string>& aDirs, std::size_t aDepth)
{
    if (aDirs.empty() || aDepth == 0)
    {
        return {};
    }
    const std::size_t count = std::min(aDepth, aDirs.size());
    const std::size_t begin = aDirs.size() - count;
    std::string       out;
    for (std::size_t k = begin; k < aDirs.size(); ++k)
    {
        if (!out.empty())
        {
            out.push_back('/');
        }
        out += aDirs[k];
    }
    return out;
}

std::string EllipsizeProjectDisplayName(std::string_view aName, std::size_t aMaxChars)
{
    if (Utf8CodepointCount(aName) <= aMaxChars)
    {
        return std::string(aName);
    }

    if (!aName.empty() && aName.back() == ']')
    {
        const std::size_t br = aName.rfind(" [");
        if (br != std::string_view::npos && br > 0)
        {
            const std::string_view base   = aName.substr(0, br);
            const std::string_view suffix = aName.substr(br);
            const std::size_t      sufCp  = Utf8CodepointCount(suffix);
            if (aMaxChars >= sufCp + 3)
            {
                return EllipsizeUtf8Chars(base, aMaxChars - sufCp) + std::string(suffix);
            }
        }
    }

    return EllipsizeUtf8Chars(aName, aMaxChars);
}

}  // namespace

WorkbenchLayoutSpec DefaultWorkbenchSpec()
{
    WorkbenchLayoutSpec spec;
    spec.window_title = "Lixteen EDA";

    spec.docks = {
        {
            .id = "projects_dock",
            .title = "Projects",
            .region = DockRegion::LeftProjects,
            .default_size_px = 260,
            .visible_by_default = true,
        },
        {
            .id = "document_tabs",
            .title = "Documents",
            .region = DockRegion::CenterDocumentTabs,
            .default_size_px = 900,
            .visible_by_default = true,
        },
        {
            .id = "properties_dock",
            .title = "Properties",
            .region = DockRegion::RightProperties,
            .default_size_px = 300,
            .visible_by_default = true,
        },
        {
            .id = "messages_ai_dock",
            .title = "Messages & AI Check",
            .region = DockRegion::BottomMessagesAndAiCheck,
            .default_size_px = 240,
            .visible_by_default = true,
        },
    };

    spec.common_file_actions = {
        {
            .id = "file.new_project",
            .label = "新建工程",
            .shortcut = "Ctrl+N",
            .kicad_action = "kicad.Control.newProject",
            .context = DocumentKind::Welcome,
        },
        {
            .id = "file.open_project",
            .label = "打开工程",
            .shortcut = "Ctrl+O",
            .kicad_action = "kicad.Control.openProject",
            .context = DocumentKind::Welcome,
        },
        {
            .id = "file.import_any",
            .label = "导入工程",
            .shortcut = "Ctrl+I",
            .kicad_action = "",
            .context = DocumentKind::Welcome,
        },
        {
            .id = "file.save",
            .label = "保存",
            .shortcut = "Ctrl+S",
            .kicad_action = "common.Control.save",
            .context = DocumentKind::Welcome,
        },
    };

    spec.schematic_authoring_actions = {
        {
            .id = "sch.place_symbol",
            .label = "放置器件",
            .shortcut = "A",
            .kicad_action = "eeschema.InteractiveDrawing.placeSymbol",
            .context = DocumentKind::Schematic,
        },
        {
            .id = "sch.place_wire",
            .label = "绘制连线",
            .shortcut = "W",
            .kicad_action = "eeschema.InteractiveDrawingLineWireBus.drawWires",
            .context = DocumentKind::Schematic,
        },
        {
            .id = "sch.place_net_label",
            .label = "网络标号",
            .shortcut = "N",
            .kicad_action = "eeschema.InteractiveDrawing.placeLabel",
            .context = DocumentKind::Schematic,
        },
        {
            .id = "sch.place_power",
            .label = "电源端口",
            .shortcut = "P",
            .kicad_action = "eeschema.InteractiveDrawing.placePowerSymbol",
            .context = DocumentKind::Schematic,
        },
        {
            .id = "sch.annotate",
            .label = "器件编号",
            .shortcut = "",
            .kicad_action = "eeschema.EditorControl.annotate",
            .context = DocumentKind::Schematic,
        },
    };

    spec.pcb_layout_actions = {
        {
            .id = "pcb.route_interactive",
            .label = "推挤布线",
            .shortcut = "X",
            .kicad_action = "pcbnew.InteractiveRouter.SingleTrack",
            .context = DocumentKind::Pcb,
        },
        {
            .id = "pcb.place_via",
            .label = "放置过孔",
            .shortcut = "Ctrl+Shift+V",
            .kicad_action = "pcbnew.InteractiveDrawing.via",
            .context = DocumentKind::Pcb,
        },
        {
            .id = "pcb.add_zone",
            .label = "动态铺铜",
            .shortcut = "Ctrl+Shift+Z",
            .kicad_action = "pcbnew.InteractiveDrawing.zone",
            .context = DocumentKind::Pcb,
        },
        {
            .id = "pcb.fill_zones",
            .label = "填充铺铜",
            .shortcut = "B",
            .kicad_action = "pcbnew.ZoneFiller.zoneFillAll",
            .context = DocumentKind::Pcb,
        },
        {
            .id = "pcb.view_3d",
            .label = "3D 预览",
            .shortcut = "Alt+3",
            .kicad_action = "common.Control.show3DViewer",
            .context = DocumentKind::Pcb,
        },
        {
            .id = "pcb.edit_rules",
            .label = "设计规则",
            .shortcut = "",
            .kicad_action = "pcbnew.EditorControl.boardSetup",
            .context = DocumentKind::Pcb,
        },
    };

    spec.verification_and_eco_actions = {
        {
            .id = "eco.update_pcb",
            .label = "更新到 PCB (ECO)",
            .shortcut = "F8",
            .kicad_action = "common.Control.updatePcbFromSchematic",
            .context = DocumentKind::Schematic,
        },
        {
            .id = "verify.erc_drc",
            .label = "ERC / DRC 检查",
            .shortcut = "F7",
            .kicad_action = "",
            .context = DocumentKind::Welcome,
        },
        {
            .id = "verify.ai_check",
            .label = "AI 智能检查",
            .shortcut = "F9",
            .kicad_action = "",
            .context = DocumentKind::Welcome,
        },
        {
            .id = "view.properties",
            .label = "属性面板",
            .shortcut = "",
            .kicad_action = "common.Control.showProperties",
            .context = DocumentKind::Welcome,
        },
    };

    return spec;
}

std::string_view DockRegionName(DockRegion region) noexcept
{
    switch (region)
    {
        case DockRegion::LeftProjects:
            return "LeftProjects";
        case DockRegion::CenterDocumentTabs:
            return "CenterDocumentTabs";
        case DockRegion::RightProperties:
            return "RightProperties";
        case DockRegion::BottomMessagesAndAiCheck:
            return "BottomMessagesAndAiCheck";
    }
    return "Unknown";
}

std::string FormatWorkbenchTitle(std::string_view project_name, std::string_view active_doc_label)
{
    std::string title = "Lixteen EDA";
    if (!project_name.empty())
    {
        title += " — ";
        title += project_name;
    }
    if (!active_doc_label.empty())
    {
        title += " [";
        title += active_doc_label;
        title += "]";
    }
    return title;
}

std::string FormatDocumentTabTitle(DocumentKind kind, std::string_view filename, bool modified)
{
    std::string label;
    switch (kind)
    {
        case DocumentKind::Welcome:
            label = filename.empty() ? "欢迎页" : std::string(filename);
            break;
        case DocumentKind::Schematic:
            label = "原理图";
            if (!filename.empty())
            {
                label += ": ";
                label += filename;
            }
            break;
        case DocumentKind::Pcb:
            label = "PCB";
            if (!filename.empty())
            {
                label += ": ";
                label += filename;
            }
            break;
    }

    if (modified)
    {
        label += " *";
    }
    return label;
}

std::vector<std::string> ComputeDisambiguatedProjectNames(
    const std::vector<std::string>& project_paths_utf8)
{
    const std::size_t n = project_paths_utf8.size();
    std::vector<std::string> results(n);
    if (n == 0)
    {
        return results;
    }

    std::vector<ParsedProjPath> parsed;
    parsed.reserve(n);
    std::unordered_map<std::string, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < n; ++i)
    {
        parsed.push_back(ParseProjectPathUtf8(project_paths_utf8[i]));
        groups[parsed.back().stem_lower].push_back(i);
    }

    for (const auto& [stemKey, indices] : groups)
    {
        (void)stemKey;
        if (indices.size() == 1)
        {
            const std::size_t idx = indices[0];
            results[idx]          = parsed[idx].stem;
            continue;
        }

        std::size_t maxDepth = 0;
        for (const std::size_t idx : indices)
        {
            maxDepth = std::max(maxDepth, parsed[idx].dirs.size());
        }

        for (std::size_t idx : indices)
        {
            const auto&       dirs = parsed[idx].dirs;
            std::string       chosenSuffix;
            const std::size_t limit = std::min(maxDepth, dirs.size());

            for (std::size_t d = 1; d <= limit; ++d)
            {
                const std::string cand      = JoinLastDirSegments(dirs, d);
                const std::string candLower = AsciiLower(cand);
                bool              unique    = true;
                for (const std::size_t other : indices)
                {
                    if (other == idx)
                    {
                        continue;
                    }
                    const std::string otherCand =
                        AsciiLower(JoinLastDirSegments(parsed[other].dirs, d));
                    if (otherCand == candLower)
                    {
                        unique = false;
                        break;
                    }
                }
                chosenSuffix = cand;
                if (unique)
                {
                    break;
                }
            }

            if (chosenSuffix.empty())
            {
                chosenSuffix = JoinLastDirSegments(dirs, dirs.size());
            }
            if (!chosenSuffix.empty())
            {
                results[idx] = parsed[idx].stem + " [" + chosenSuffix + "]";
            }
            else
            {
                results[idx] = parsed[idx].stem;
            }
        }

        // Last-resort disambiguation if identical suffixes still remain
        std::unordered_map<std::string, int> finalCounts;
        for (std::size_t idx : indices)
        {
            const std::string key = AsciiLower(results[idx]);
            const int         occ = ++finalCounts[key];
            if (occ > 1)
            {
                results[idx] += " #" + std::to_string(occ);
            }
        }
    }

    return results;
}

std::string FormatProjectScopedDocumentLabel(std::string_view project_display_name,
                                             DocumentKind kind,
                                             std::string_view doc_stem,
                                             int page_num,
                                             int total_pages,
                                             std::size_t max_chars)
{
    const std::size_t effMax = std::max<std::size_t>(12, max_chars);

    if (kind == DocumentKind::Welcome)
    {
        if (project_display_name.empty())
        {
            return "当前工程";
        }
        return EllipsizeProjectDisplayName(project_display_name, effMax);
    }

    std::string projRaw(project_display_name);
    if (const std::size_t br = projRaw.find(" ["); br != std::string::npos)
    {
        projRaw.resize(br);
    }

    std::string docPart;
    if (kind == DocumentKind::Pcb)
    {
        if (doc_stem.empty() || AsciiLower(doc_stem) == AsciiLower(projRaw))
        {
            docPart = "PCB";
        }
        else
        {
            docPart = "PCB:" + std::string(doc_stem);
        }
    }
    else
    {
        std::string pageSuffix;
        if (total_pages > 1)
        {
            pageSuffix =
                " (" + std::to_string(std::max(1, page_num)) + "/" + std::to_string(total_pages) + ")";
        }

        const std::string baseDoc = doc_stem.empty() ? std::string("原理图") : std::string(doc_stem);
        if (project_display_name.empty())
        {
            const std::size_t pageCp = Utf8CodepointCount(pageSuffix);
            const std::size_t keepDoc = (effMax > pageCp + 4) ? (effMax - pageCp) : effMax;
            return EllipsizeUtf8Chars(baseDoc, keepDoc) + pageSuffix;
        }
        docPart = baseDoc + pageSuffix;
    }

    if (project_display_name.empty())
    {
        return EllipsizeUtf8Chars(docPart, effMax);
    }

    const std::string sep = " · ";
    if (Utf8CodepointCount(project_display_name) + Utf8CodepointCount(sep) + Utf8CodepointCount(docPart) <=
        effMax)
    {
        return std::string(project_display_name) + sep + docPart;
    }

    // Preserve page suffix first, then share remaining budget between project name and doc stem.
    std::string pageSuffix;
    std::string docCore = docPart;
    if (kind == DocumentKind::Schematic && total_pages > 1)
    {
        const std::size_t pos = docPart.rfind(" (");
        if (pos != std::string::npos)
        {
            pageSuffix = docPart.substr(pos);
            docCore    = docPart.substr(0, pos);
        }
    }

    const std::size_t fixedCp = Utf8CodepointCount(sep) + Utf8CodepointCount(pageSuffix);
    const std::size_t budget  = (effMax > fixedCp + 6) ? (effMax - fixedCp) : 6;
    const std::size_t projCp  = Utf8CodepointCount(project_display_name);
    const std::size_t docCp   = Utf8CodepointCount(docCore);

    std::size_t docCap  = std::min(docCp, std::max<std::size_t>(4, budget / 3));
    std::size_t projCap = (budget > docCap) ? std::min(projCp, budget - docCap) : 4;
    if (projCap + docCap < budget && docCp > docCap)
    {
        docCap = std::min(docCp, budget - projCap);
    }

    return EllipsizeProjectDisplayName(project_display_name, projCap) + sep +
           EllipsizeUtf8Chars(docCore, docCap) + pageSuffix;
}

}  // namespace lixteen::workbench
