// Lixteen EDA Workbench Host — Cross-Probe, Quick Find, Global Net & Sheet Navigation domain.
#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_modular_layout_dialog.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include <lixteen/contracts/cross_probe_contract.h>
#include <wx/msgdlg.h>
#include <wx/popupwin.h>
#include <wx/textdlg.h>

using namespace lixteen::wb::host_detail;

void LIXTEEN_WORKBENCH_HOST::ShowCommandPaletteDialog()
{
    ShowQuickFindDialog(lixteen::wb::QuickFindCategory::All, {});
}

void LIXTEEN_WORKBENCH_HOST::ShowQuickFindDialog(lixteen::wb::QuickFindCategory aCategory,
                                                 const std::string& aInitialQuery)
{
    lixteen::wb::ShowMacQuickFindModal(m_managerFrame, this, aCategory, aInitialQuery);
}

std::vector<lixteen::wb::SpotlightCommandItem> LIXTEEN_WORKBENCH_HOST::CollectLiveDesignSearchItems()
{
    std::vector<lixteen::wb::SpotlightCommandItem> out;
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return out;
    }

    const bool schFileExists =
        wxFileExists(m_managerFrame->SchFileName()) || wxFileExists(m_managerFrame->SchLegacyFileName());
    const bool pcbFileExists =
        wxFileExists(m_managerFrame->PcbFileName()) || wxFileExists(m_managerFrame->PcbLegacyFileName());
    const bool preferPcb = (ActiveDocumentKind() == lixteen::workbench::DocumentKind::Pcb);

    struct CompAgg
    {
        std::string ref;
        std::string value;
        std::string footprint;
        std::string sheet_path;
        std::string sheet_title;
        int         page_num = 1;
        std::string sch_uuid;
        std::string pcb_uuid;
        std::string pcb_layer;
        bool        in_sch = false;
        bool        in_pcb = false;
    };
    struct NetAgg
    {
        std::string net_name;
        int         sch_hits    = 0;
        int         sheet_count = 0;
        int         pcb_tracks  = 0;
        std::string first_sheet_path;
        std::string sheets_summary;
        bool        in_sch = false;
        bool        in_pcb = false;
    };
    struct PinAgg
    {
        std::string ref;
        std::string pin_num;
        std::string pin_name;
        std::string net_name;
        std::string sheet_path;
        std::string sheet_title;
        std::string sch_uuid;
        std::string pcb_uuid;
        bool        in_sch = false;
        bool        in_pcb = false;
    };

    std::map<std::string, CompAgg> compMap;
    std::map<std::string, NetAgg>  netMap;
    std::map<std::string, PinAgg>  pinMap;

    if (m_managerFrame->Kiway().Player(FRAME_SCH, false))
    {
        std::string idxPayload = "LIXTEEN_QUERY_SCH_SEARCH_INDEX";
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, idxPayload,
                                            m_managerFrame);
        const nlohmann::json idx = nlohmann::json::parse(idxPayload, nullptr, false);
        if (idx.is_object() && idx.value("ok", false))
        {
            if (idx.contains("symbols") && idx["symbols"].is_array())
            {
                for (const auto& s : idx["symbols"])
                {
                    const std::string ref = s.value("ref", std::string());
                    if (ref.empty())
                    {
                        continue;
                    }
                    auto& c = compMap[ref];
                    c.ref = ref;
                    if (c.value.empty()) c.value = s.value("value", std::string());
                    if (c.footprint.empty()) c.footprint = s.value("footprint", std::string());
                    if (c.sheet_path.empty()) c.sheet_path = s.value("sheet_path", std::string());
                    if (c.sheet_title.empty()) c.sheet_title = s.value("sheet_title", std::string());
                    c.page_num = s.value("page_num", 1);
                    if (c.sch_uuid.empty()) c.sch_uuid = s.value("uuid", std::string());
                    c.in_sch = true;
                }
            }
            if (idx.contains("nets") && idx["nets"].is_array())
            {
                for (const auto& n : idx["nets"])
                {
                    const std::string netName = n.value("net_name", std::string());
                    if (netName.empty())
                    {
                        continue;
                    }
                    auto& na       = netMap[netName];
                    na.net_name    = netName;
                    na.sch_hits    = n.value("total_hits", 0);
                    na.sheet_count = n.value("sheet_count", 0);
                    na.in_sch      = true;
                    if (n.contains("sheets") && n["sheets"].is_array() && !n["sheets"].empty())
                    {
                        na.first_sheet_path = n["sheets"][0].value("sheet_path", std::string());
                        std::string sum;
                        for (size_t si = 0; si < n["sheets"].size() && si < 3; ++si)
                        {
                            if (si > 0) sum += ", ";
                            sum += n["sheets"][si].value("sheet_title", std::string());
                        }
                        if (n["sheets"].size() > 3)
                        {
                            sum += " …";
                        }
                        na.sheets_summary = sum;
                    }
                }
            }
            if (idx.contains("pins") && idx["pins"].is_array())
            {
                for (const auto& p : idx["pins"])
                {
                    const std::string ref    = p.value("ref", std::string());
                    const std::string pinNum = p.value("pin_num", std::string());
                    if (ref.empty() || pinNum.empty())
                    {
                        continue;
                    }
                    const std::string key = ref + "." + pinNum;
                    auto& pa              = pinMap[key];
                    pa.ref                = ref;
                    pa.pin_num            = pinNum;
                    pa.pin_name           = p.value("pin_name", std::string());
                    pa.net_name           = p.value("net_name", std::string());
                    pa.sheet_path         = p.value("sheet_path", std::string());
                    pa.sheet_title        = p.value("sheet_title", std::string());
                    pa.sch_uuid           = p.value("uuid", std::string());
                    pa.in_sch             = true;
                }
            }
        }
    }

    if (m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
    {
        std::string idxPayload = "LIXTEEN_QUERY_PCB_SEARCH_INDEX";
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, idxPayload,
                                            m_managerFrame);
        const nlohmann::json idx = nlohmann::json::parse(idxPayload, nullptr, false);
        if (idx.is_object() && idx.value("ok", false))
        {
            if (idx.contains("footprints") && idx["footprints"].is_array())
            {
                for (const auto& f : idx["footprints"])
                {
                    const std::string ref = f.value("ref", std::string());
                    if (ref.empty())
                    {
                        continue;
                    }
                    auto& c = compMap[ref];
                    c.ref = ref;
                    if (c.value.empty()) c.value = f.value("value", std::string());
                    if (c.footprint.empty()) c.footprint = f.value("fp_id", std::string());
                    c.pcb_uuid  = f.value("uuid", std::string());
                    c.pcb_layer = f.value("layer", std::string());
                    c.in_pcb    = true;
                }
            }
            if (idx.contains("nets") && idx["nets"].is_array())
            {
                for (const auto& n : idx["nets"])
                {
                    const std::string netName = n.value("net_name", std::string());
                    if (netName.empty())
                    {
                        continue;
                    }
                    auto& na      = netMap[netName];
                    na.net_name   = netName;
                    na.pcb_tracks = n.value("track_count", 0);
                    na.in_pcb     = true;
                }
            }
            if (idx.contains("pads") && idx["pads"].is_array())
            {
                for (const auto& p : idx["pads"])
                {
                    const std::string ref    = p.value("ref", std::string());
                    const std::string padNum = p.value("pad_num", std::string());
                    if (ref.empty() || padNum.empty())
                    {
                        continue;
                    }
                    const std::string key = ref + "." + padNum;
                    auto& pa              = pinMap[key];
                    pa.ref                = ref;
                    pa.pin_num            = padNum;
                    if (pa.net_name.empty()) pa.net_name = p.value("net_name", std::string());
                    pa.pcb_uuid = p.value("uuid", std::string());
                    pa.in_pcb   = true;
                }
            }
        }
    }

    // 1. Components
    for (const auto& [k, c] : compMap)
    {
        lixteen::wb::SpotlightCommandItem it;
        it.id       = "find.comp." + c.ref;
        it.kind_cat = lixteen::wb::QuickFindCategory::Component;
        it.ref      = c.ref;
        it.title    = c.ref + (c.value.empty() ? std::string() : (" · " + c.value));
        std::string sub;
        if (!c.footprint.empty()) sub += c.footprint;
        if (!c.sheet_title.empty()) sub += (sub.empty() ? "" : " · ") + c.sheet_title;
        if (!c.pcb_layer.empty()) sub += (sub.empty() ? "" : " · ") + c.pcb_layer;
        it.subtitle = sub;
        it.category = (c.in_sch && c.in_pcb) ? "器件 · SCH+PCB" : (c.in_pcb ? "PCB 封装" : "原理图器件");
        it.keywords = "component symbol footprint 器件 封装 " + c.ref + " " + c.value + " " +
                      c.footprint + " " + c.sheet_title;
        it.icon          = lixteen::wb::MacIconId::PlaceComponent;
        it.has_schematic = c.in_sch || schFileExists;
        it.has_pcb       = c.in_pcb || pcbFileExists;
        it.sheet_path    = c.sheet_path;
        it.sch_uuid      = c.sch_uuid;
        it.pcb_uuid      = c.pcb_uuid;

        const std::string ref = c.ref, sp = c.sheet_path, su = c.sch_uuid, pu = c.pcb_uuid;
        it.execute_sch = [this, ref, sp, su]()
        {
            LocateInSchematic("symbol", ref, "", "", sp, su, true);
        };
        it.execute_pcb = [this, ref, pu]()
        {
            LocateInPcb("footprint", ref, "", "", pu, true);
        };
        if (preferPcb && it.has_pcb)
        {
            it.execute = it.execute_pcb;
        }
        else if (it.has_schematic)
        {
            it.execute = it.execute_sch;
        }
        else
        {
            it.execute = it.execute_pcb;
        }
        out.push_back(std::move(it));
    }

    // 2. Nets
    for (const auto& [k, n] : netMap)
    {
        lixteen::wb::SpotlightCommandItem it;
        it.id       = "find.net." + n.net_name;
        it.kind_cat = lixteen::wb::QuickFindCategory::Net;
        it.net_name = n.net_name;
        it.title    = "⚡ " + n.net_name;
        std::string sub;
        if (n.sheet_count >= 2)
        {
            sub = "跨 " + std::to_string(n.sheet_count) + " 页 (" + std::to_string(n.sch_hits) + " 处)";
            if (!n.sheets_summary.empty()) sub += " · " + n.sheets_summary;
        }
        else if (!n.sheets_summary.empty())
        {
            sub = n.sheets_summary + " (" + std::to_string(n.sch_hits) + " 处)";
        }
        if (n.pcb_tracks > 0)
        {
            sub += (sub.empty() ? "" : " · ") + std::to_string(n.pcb_tracks) + " 段 PCB 走线";
        }
        it.subtitle = sub;
        if (n.sheet_count >= 2)
        {
            it.category = "网络 · 跨 " + std::to_string(n.sheet_count) + " 页";
        }
        else
        {
            it.category = (n.in_sch && n.in_pcb) ? "网络 · SCH+PCB" : "网络";
        }
        it.keywords        = "net signal power wire 网络 信号 " + n.net_name + " " + n.sheets_summary;
        it.icon            = lixteen::wb::MacIconId::HighlightNet;
        it.has_schematic   = n.in_sch || schFileExists;
        it.has_pcb         = n.in_pcb || pcbFileExists;
        it.net_sheet_count = n.sheet_count;
        it.sheet_path      = n.first_sheet_path;

        const std::string nn = n.net_name, sp = n.first_sheet_path;
        it.execute_sch = [this, nn, sp]()
        {
            LocateInSchematic("net", "", "", nn, sp, "", true);
        };
        it.execute_pcb = [this, nn]()
        {
            LocateInPcb("net", "", "", nn, "", true);
        };
        if (preferPcb && it.has_pcb)
        {
            it.execute = it.execute_pcb;
        }
        else if (it.has_schematic)
        {
            it.execute = it.execute_sch;
        }
        else
        {
            it.execute = it.execute_pcb;
        }
        out.push_back(std::move(it));
    }

    // 3. Pins / Pads
    for (const auto& [k, p] : pinMap)
    {
        lixteen::wb::SpotlightCommandItem it;
        it.id         = "find.pin." + k;
        it.kind_cat   = lixteen::wb::QuickFindCategory::Pin;
        it.ref        = p.ref;
        it.pin_or_pad = p.pin_num;
        it.net_name   = p.net_name;
        it.title      = p.ref + "." + p.pin_num +
                        (p.pin_name.empty() || p.pin_name == "~" ? std::string() : (" (" + p.pin_name + ")"));
        std::string sub;
        if (!p.net_name.empty()) sub += "网络: " + p.net_name;
        if (!p.sheet_title.empty()) sub += (sub.empty() ? "" : " · ") + p.sheet_title;
        it.subtitle      = sub;
        it.category      = "引脚 / 焊盘";
        it.keywords      = "pin pad 引脚 焊盘 " + p.ref + " " + p.pin_num + " " + k + " " +
                           p.pin_name + " " + p.net_name;
        it.icon          = lixteen::wb::MacIconId::QuickConnector;
        it.has_schematic = p.in_sch || schFileExists;
        it.has_pcb       = p.in_pcb || pcbFileExists;
        it.sheet_path    = p.sheet_path;
        it.sch_uuid      = p.sch_uuid;
        it.pcb_uuid      = p.pcb_uuid;

        const std::string ref = p.ref, pn = p.pin_num, nn = p.net_name, sp = p.sheet_path,
                          su = p.sch_uuid, pu = p.pcb_uuid;
        it.execute_sch = [this, ref, pn, nn, sp, su]()
        {
            LocateInSchematic("pin", ref, pn, nn, sp, su, true);
        };
        it.execute_pcb = [this, ref, pn, nn, pu]()
        {
            LocateInPcb("pad", ref, pn, nn, pu, true);
        };
        if (preferPcb && it.has_pcb)
        {
            it.execute = it.execute_pcb;
        }
        else if (it.has_schematic)
        {
            it.execute = it.execute_sch;
        }
        else
        {
            it.execute = it.execute_pcb;
        }
        out.push_back(std::move(it));
    }

    if (m_workspaceProjects.size() >= 2)
    {
        const std::string projTag = ActiveProjectDisplayName();
        if (!projTag.empty())
        {
            for (auto& item : out)
            {
                item.subtitle = item.subtitle.empty()
                                    ? ("[" + projTag + "]")
                                    : ("[" + projTag + "] " + item.subtitle);
                item.keywords += " " + projTag;
            }
        }
    }

    return out;
}

bool LIXTEEN_WORKBENCH_HOST::LocateInSchematic(const std::string& aKind,
                                               const std::string& aRef,
                                               const std::string& aPin,
                                               const std::string& aNetName,
                                               const std::string& aSheetPath,
                                               const std::string& aUuid,
                                               bool aCrossProbe)
{
    const bool wasLoaded = m_managerFrame &&
                           m_managerFrame->Kiway().Player(FRAME_SCH, false) &&
                           m_managerFrame->Kiway().Player(FRAME_SCH, false)->HasLoadedProjectDocument();
    if (!m_managerFrame)
    {
        return false;
    }
    const bool suppressColdRoot = !wasLoaded && (aKind != "clear");
    {
        const ScopedSuppressRecordOpenSheet suppressRec(m_suppressRecordOpenSheetDepth,
                                                        suppressColdRoot);
        if (!SwitchToOrOpenPlayer(FRAME_SCH))
        {
            return false;
        }
    }

    const nlohmann::json req = {
        {"kind", aKind},
        {"ref", aRef},
        {"pin", aPin},
        {"net_name", aNetName},
        {"sheet_path", aSheetPath},
        {"uuid", aUuid},
        {"cross_probe", aCrossProbe && m_uiPrefs.cross_probing_enabled},
        {"zoom_fit", true},
    };
    const std::string reqDump = req.dump();
    std::string payload = std::string(lixteen::contracts::kMailPrefixSchLocate) + reqDump;
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    const bool ok = reply.is_object() && reply.value("ok", false);

    if (suppressColdRoot)
    {
        recordActiveSchematicSheetIfOpen();
    }

    // Cold-opened Schematic: replay zoom/highlight once canvas layout & GAL StartDrawing settle
    if (!wasLoaded && aKind != "clear" && m_managerFrame)
    {
        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
        m_managerFrame->CallAfter([this, aliveWeak, reqDump]()
        {
            const auto alive = aliveWeak.lock();
            if (!alive || !alive->load() || !m_managerFrame)
                return;
            nlohmann::json replayReq = nlohmann::json::parse(reqDump, nullptr, false);
            if (!replayReq.is_object())
                return;
            replayReq["cross_probe"] = false;
            std::string p = std::string(lixteen::contracts::kMailPrefixSchLocate) + replayReq.dump();
            m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, p, m_managerFrame);
        });
    }
    return ok;
}

bool LIXTEEN_WORKBENCH_HOST::LocateInPcb(const std::string& aKind,
                                         const std::string& aRef,
                                         const std::string& aPad,
                                         const std::string& aNetName,
                                         const std::string& aUuid,
                                         bool aCrossProbe)
{
    const bool wasLoaded = m_managerFrame &&
                           m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false) &&
                           m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false)->HasLoadedProjectDocument();
    if (!m_managerFrame || !SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
    {
        return false;
    }

    const nlohmann::json req = {
        {"kind", aKind},
        {"ref", aRef},
        {"pad", aPad},
        {"net_name", aNetName},
        {"uuid", aUuid},
        {"cross_probe", aCrossProbe && m_uiPrefs.cross_probing_enabled},
        {"zoom_fit", true},
    };
    const std::string reqDump = req.dump();
    std::string payload = std::string(lixteen::contracts::kMailPrefixPcbLocate) + reqDump;
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload,
                                        m_managerFrame);
    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    const bool ok = reply.is_object() && reply.value("ok", false);

    // Cold-opened PCB: replay locate once canvas layout & GAL StartDrawing settle so highlight/beacon/zoom stay sharp!
    if (!wasLoaded && aKind != "clear" && m_managerFrame)
    {
        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
        m_managerFrame->CallAfter([this, aliveWeak, reqDump]()
        {
            const auto alive = aliveWeak.lock();
            if (!alive || !alive->load() || !m_managerFrame)
                return;
            nlohmann::json replayReq = nlohmann::json::parse(reqDump, nullptr, false);
            if (!replayReq.is_object())
                return;
            replayReq["cross_probe"] = false;
            std::string p = std::string(lixteen::contracts::kMailPrefixPcbLocate) + replayReq.dump();
            m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, p, m_managerFrame);
        });
    }
    return ok;
}

void LIXTEEN_WORKBENCH_HOST::RecordQuickFindResults(
    const std::string& aQuery,
    const std::vector<lixteen::wb::SpotlightCommandItem>& aHits,
    int aSelectedIndex)
{
    m_quickFindQuery = aQuery;
    m_quickFindHits  = aHits;
    m_quickFindIndex = aHits.empty()
                           ? -1
                           : std::clamp(aSelectedIndex, 0, static_cast<int>(aHits.size()) - 1);
    refreshLinkBarChrome();
}

bool LIXTEEN_WORKBENCH_HOST::StepQuickFindHit(int aDelta)
{
    if (m_quickFindHits.empty())
    {
        return false;
    }
    const int n = static_cast<int>(m_quickFindHits.size());
    if (m_quickFindIndex < 0 || m_quickFindIndex >= n)
    {
        m_quickFindIndex = 0;
    }
    else
    {
        m_quickFindIndex = ((m_quickFindIndex + aDelta) % n + n) % n;
    }
    refreshLinkBarChrome();
    const auto& item = m_quickFindHits[static_cast<size_t>(m_quickFindIndex)];
    if (item.execute)
    {
        item.execute();
    }
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::CycleActiveNetSheet(int aDelta)
{
    if (m_schLinkCtx.net_name.empty() || m_schLinkCtx.net_sheets.size() < 2)
    {
        return false;
    }
    const int n = static_cast<int>(m_schLinkCtx.net_sheets.size());
    int       curIdx = 0;
    for (int i = 0; i < n; ++i)
    {
        if (m_schLinkCtx.net_sheets[static_cast<size_t>(i)].sheet_path ==
            m_schLinkCtx.current_sheet_path)
        {
            curIdx = i;
            break;
        }
    }
    const int nextIdx = ((curIdx + aDelta) % n + n) % n;
    return JumpToNetSheet(m_schLinkCtx.net_name,
                          m_schLinkCtx.net_sheets[static_cast<size_t>(nextIdx)].sheet_path);
}

bool LIXTEEN_WORKBENCH_HOST::JumpToNetSheet(const std::string& aNetName,
                                            const std::string& aSheetPath)
{
    if (aNetName.empty())
    {
        return false;
    }
    return LocateInSchematic("net", "", "", aNetName, aSheetPath, "", true);
}

void LIXTEEN_WORKBENCH_HOST::ShowActiveNetSheetMenu(wxWindow* aAnchor, const wxPoint& aPos)
{
    wxWindow* anchor = aAnchor ? aAnchor : static_cast<wxWindow*>(m_managerFrame);
    if (!anchor || m_schLinkCtx.net_name.empty() || m_schLinkCtx.net_sheets.empty())
    {
        return;
    }

    using lixteen::wb::LixteenMenuEntry;
    using lixteen::wb::MacIconId;
    using lixteen::wb::MacSemanticTint;

    std::vector<LixteenMenuEntry> items;
    const std::string             projLabel = ActiveProjectDisplayName();
    if (!projLabel.empty())
    {
        LixteenMenuEntry hdr;
        hdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
        hdr.label = wxString::FromUTF8("所属项目：" + projLabel + " · 网络 " + m_schLinkCtx.net_name);
        hdr.tint  = MacSemanticTint::Teal;
        items.push_back(std::move(hdr));
    }
    for (size_t i = 0; i < m_schLinkCtx.net_sheets.size(); ++i)
    {
        const auto&       sh        = m_schLinkCtx.net_sheets[i];
        const bool        isCur     = (sh.sheet_path == m_schLinkCtx.current_sheet_path);
        const std::string labelUtf8 =
            "第 " + std::to_string(sh.page_num) + " 页 · " +
            sh.sheet_title + " (" + std::to_string(sh.hit_count) + " 处)";
        LixteenMenuEntry item;
        item.kind      = LixteenMenuEntry::Kind::Action;
        item.label     = wxString::FromUTF8(labelUtf8);
        item.icon      = MacIconId::Schematic;
        item.tint      = MacSemanticTint::Teal;
        item.checkable = true;
        item.radio     = true;
        item.checked   = isCur;
        const std::string netName   = m_schLinkCtx.net_name;
        const std::string sheetPath = sh.sheet_path;
        item.action                 = [this, netName, sheetPath]()
        {
            JumpToNetSheet(netName, sheetPath);
        };
        items.push_back(std::move(item));
    }
    lixteen::wb::ShowLixteenPopupMenu(anchor, items, aPos);
}

std::vector<lixteen::wb::ProjectNetOccurrence> LIXTEEN_WORKBENCH_HOST::CollectProjectNetOccurrences()
{
    std::vector<lixteen::wb::ProjectNetOccurrence> out;
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return out;
    }

    if (!m_managerFrame->Kiway().Player(FRAME_SCH, false))
    {
        (void)SwitchToOrOpenPlayer(FRAME_SCH);
    }

    auto toLowerCopy = [](std::string_view aStr) -> std::string
    {
        std::string r;
        r.reserve(aStr.size());
        for (unsigned char ch : aStr)
        {
            r.push_back((ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a')
                                                 : static_cast<char>(ch));
        }
        return r;
    };

    std::unordered_set<std::string> coveredFiles;
    if (m_managerFrame->Kiway().Player(FRAME_SCH, false))
    {
        std::string payload = "LIXTEEN_QUERY_PROJECT_NET_OCCURRENCES";
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload,
                                            m_managerFrame);
        const nlohmann::json j = nlohmann::json::parse(payload, nullptr, false);
        if (j.is_object() && j.value("ok", false))
        {
            if (j.contains("sheets") && j["sheets"].is_array())
            {
                for (const auto& s : j["sheets"])
                {
                    if (!s.is_object())
                    {
                        continue;
                    }
                    const std::string fp = toLowerCopy(s.value("file_path", std::string()));
                    const std::string fn = toLowerCopy(s.value("file_name", std::string()));
                    if (!fp.empty()) coveredFiles.insert(fp);
                    if (!fn.empty()) coveredFiles.insert(fn);
                }
            }
            if (j.contains("occurrences") && j["occurrences"].is_array())
            {
                for (const auto& r : j["occurrences"])
                {
                    if (!r.is_object())
                    {
                        continue;
                    }
                    lixteen::wb::ProjectNetOccurrence occ;
                    occ.net_name    = r.value("net_name", std::string());
                    occ.kind        = r.value("kind", std::string("net_label"));
                    occ.detail      = r.value("detail", std::string());
                    occ.ref         = r.value("ref", std::string());
                    occ.pin_num     = r.value("pin_num", std::string());
                    occ.sheet_path  = r.value("sheet_path", std::string());
                    occ.sheet_title = r.value("sheet_title", std::string());
                    occ.file_path   = r.value("file_path", std::string());
                    occ.file_name   = r.value("file_name", std::string());
                    occ.page_num    = r.value("page_num", 1);
                    occ.uuid        = r.value("uuid", std::string());
                    occ.aux_uuid    = r.value("aux_uuid", std::string());
                    occ.x_iu        = r.value("x_iu", 0);
                    occ.y_iu        = r.value("y_iu", 0);
                    occ.x_mm        = r.value("x_mm", 0.0);
                    occ.y_mm        = r.value("y_mm", 0.0);
                    occ.wire_island = r.value("wire_island", -1);
                    if (!occ.net_name.empty())
                    {
                        out.push_back(std::move(occ));
                    }
                }
            }
        }
    }

    // Fallback disk scan for any unlinked sheets in active workspace project
    SnapshotActiveWorkspaceProject();
    if (const auto* activeProj = ActiveWorkspaceProject())
    {
        for (size_t sIdx = 0; sIdx < activeProj->schematic_files.size(); ++sIdx)
        {
            const auto&       shPath   = activeProj->schematic_files[sIdx];
            const std::string fpUtf8   = PathToUtf8(shPath);
            const std::string fnUtf8   = PathToUtf8(shPath.filename());
            const std::string stemUtf8 = PathToUtf8(shPath.stem());
            if (coveredFiles.count(toLowerCopy(fpUtf8)) || coveredFiles.count(toLowerCopy(fnUtf8)))
            {
                continue;
            }
            const std::string text = ReadWholeTextFile(shPath);
            if (text.empty())
            {
                continue;
            }
            auto scanTag = [&](const char* aTag, const char* aKind, const char* aDetail)
            {
                const std::string needle = std::string("(") + aTag + " \"";
                std::size_t       pos    = 0;
                while ((pos = text.find(needle, pos)) != std::string::npos)
                {
                    pos += needle.size();
                    std::string netName;
                    while (pos < text.size() && text[pos] != '"')
                    {
                        if (text[pos] == '\\' && (pos + 1) < text.size())
                        {
                            netName.push_back(text[pos + 1]);
                            pos += 2;
                        }
                        else
                        {
                            netName.push_back(text[pos]);
                            ++pos;
                        }
                    }
                    double xMm = 0.0, yMm = 0.0;
                    const std::size_t atPos = text.find("(at ", pos);
                    if (atPos != std::string::npos && atPos < pos + 96)
                    {
                        std::sscanf(text.c_str() + atPos + 4, "%lf %lf", &xMm, &yMm);
                    }
                    if (!netName.empty())
                    {
                        lixteen::wb::ProjectNetOccurrence occ;
                        occ.net_name    = netName;
                        occ.kind        = aKind;
                        occ.detail      = aDetail;
                        occ.sheet_title = stemUtf8.empty() ? fnUtf8 : stemUtf8;
                        occ.file_path   = fpUtf8;
                        occ.file_name   = fnUtf8;
                        occ.page_num    = static_cast<int>(sIdx + 1);
                        occ.x_mm        = xMm;
                        occ.y_mm        = yMm;
                        occ.x_iu        = static_cast<int>(std::llround(xMm * 10000.0));
                        occ.y_iu        = static_cast<int>(std::llround(yMm * 10000.0));
                        out.push_back(std::move(occ));
                    }
                }
            };
            scanTag("label", "net_label", "网络标号");
            scanTag("global_label", "global_label", "全局网络标签");
            scanTag("hierarchical_label", "hier_label", "层次端口标签");
        }
    }

    lixteen::workbench::SortNetOccurrences(out);
    return out;
}

void LIXTEEN_WORKBENCH_HOST::ShowGlobalNetSearchDialog(const std::string& aInitialNet)
{
    if (!m_managerFrame || !m_globalNetPane)
    {
        return;
    }
    m_managerFrame->SetGlobalNetPaneDockLeft(m_uiPrefs.net_search_dock_left);
    m_managerFrame->SetGlobalNetPaneShown(true);
    m_globalNetPane->OpenWithQuery(aInitialNet, aInitialNet.empty());
}

void LIXTEEN_WORKBENCH_HOST::ToggleGlobalNetPane()
{
    if (m_managerFrame)
    {
        m_managerFrame->ToggleGlobalNetPane();
        SyncToolbarChromeState();
    }
}

void LIXTEEN_WORKBENCH_HOST::SetGlobalNetPaneShown(bool aShow)
{
    if (!m_managerFrame)
    {
        return;
    }
    if (aShow && m_globalNetPane)
    {
        ShowGlobalNetSearchDialog({});
        return;
    }
    m_managerFrame->SetGlobalNetPaneShown(false);
    SyncToolbarChromeState();
}

bool LIXTEEN_WORKBENCH_HOST::IsGlobalNetPaneShown() const
{
    return m_managerFrame && m_managerFrame->GlobalNetPaneShown();
}

void LIXTEEN_WORKBENCH_HOST::SetGlobalNetPaneDockLeft(bool aDockLeft)
{
    if (m_uiPrefs.net_search_dock_left != aDockLeft)
    {
        m_uiPrefs.net_search_dock_left = aDockLeft;
    }
    if (m_managerFrame)
    {
        ScopedLayoutSaveSuppress guard(m_suppressLayoutSave);
        m_managerFrame->SetGlobalNetPaneDockLeft(aDockLeft);
    }
    else if (m_globalNetPane)
    {
        m_globalNetPane->SyncDockSideButton(aDockLeft);
    }
    if (!m_suppressLayoutSave)
    {
        CaptureCurrentPaneLayoutsToPrefs();
        SaveUiPreferences();
    }
}

bool LIXTEEN_WORKBENCH_HOST::IsGlobalNetPaneDockedLeft() const
{
    return m_managerFrame ? m_managerFrame->GlobalNetPaneDockedLeft()
                          : m_uiPrefs.net_search_dock_left;
}

bool LIXTEEN_WORKBENCH_HOST::JumpToNetOccurrence(const lixteen::wb::ProjectNetOccurrence& aOcc)
{
    if (!m_managerFrame)
    {
        return false;
    }
    const bool wasSchOpen = (m_managerFrame->Kiway().Player(FRAME_SCH, false) != nullptr);
    {
        const ScopedSuppressRecordOpenSheet suppressRec(m_suppressRecordOpenSheetDepth, !wasSchOpen);
        if (!SwitchToOrOpenPlayer(FRAME_SCH))
        {
            return false;
        }
    }
    if (aOcc.sheet_path.empty() && !aOcc.file_path.empty())
    {
        const std::filesystem::path targetSch = PathFromUtf8(aOcc.file_path);
        if (const auto* activeProj = ActiveWorkspaceProject())
        {
            (void)OpenWorkspaceSchematicSheet(activeProj->project_file, targetSch);
        }
        else
        {
            (void)NavigateToSchematicSheet(targetSch);
        }
    }

    bool ok = false;
    if (aOcc.kind == "pin" && !aOcc.ref.empty())
    {
        ok = LocateInSchematic("pin", aOcc.ref, aOcc.pin_num, "", aOcc.sheet_path, "", false);
    }
    else if (!aOcc.uuid.empty())
    {
        ok = LocateInSchematic("item", "", "", "", aOcc.sheet_path, aOcc.uuid, false);
    }
    else
    {
        const nlohmann::json req = {
            {"kind", "coord"},
            {"sheet_path", aOcc.sheet_path},
            {"x_iu", aOcc.x_iu},
            {"y_iu", aOcc.y_iu},
            {"cross_probe", false},
            {"zoom_fit", true},
        };
        std::string payload = std::string(lixteen::contracts::kMailPrefixSchLocate) + req.dump();
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
        const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
        ok = reply.is_object() && reply.value("ok", false);
    }

    if (ok)
    {
        if (!wasSchOpen)
        {
            recordActiveSchematicSheetIfOpen();
        }
        if (!aOcc.file_path.empty())
        {
            const std::filesystem::path targetSch = PathFromUtf8(aOcc.file_path);
            if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
            {
                treePane->HighlightActiveFile(PathToWx(targetSch));
            }
            if (m_activeWorkspaceIdx >= 0 &&
                static_cast<size_t>(m_activeWorkspaceIdx) < m_workspaceProjects.size())
            {
                auto& activeEntry               = m_workspaceProjects[static_cast<size_t>(m_activeWorkspaceIdx)];
                activeEntry.last_doc_kind        = lixteen::workbench::DocumentKind::Schematic;
                activeEntry.last_active_sch_file = targetSch;
            }
        }
        SyncAllPlayerTitles();
        SyncToolbarChromeState();
        refreshLinkBarChrome();
    }
    return ok;
}

void LIXTEEN_WORKBENCH_HOST::ClearActiveHighlight()
{
    if (!m_managerFrame)
    {
        return;
    }
    if (m_managerFrame->Kiway().Player(FRAME_SCH, false))
    {
        std::string payload = std::string(lixteen::contracts::kMailPrefixSchLocate) +
                              R"({"kind":"clear","cross_probe":false})";
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload,
                                            m_managerFrame);
    }
    if (m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
    {
        std::string payload = std::string(lixteen::contracts::kMailPrefixPcbLocate) +
                              R"({"kind":"clear","cross_probe":false})";
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload,
                                            m_managerFrame);
    }
    if (m_workspaceStage && m_workspaceStage->GetComparePane())
    {
        m_workspaceStage->GetComparePane()->SetHighlightedNet({});
        m_workspaceStage->GetComparePane()->SetHighlightedRef({});
    }
    m_pendingCrossProbe.clear();

    lixteen::contracts::CrossProbeSelectionEvent clearEvt;
    clearEvt.source          = lixteen::contracts::EventSourceDomain::Workbench;
    clearEvt.clear_selection = true;
    (void)m_eventBus.Publish(clearEvt);
}

bool LIXTEEN_WORKBENCH_HOST::ShuttleCrossProbeToCounterpart()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return false;
    }

    auto hasPending2DFocus = [&](FRAME_T aDest) -> bool
    {
        const auto it = m_pendingCrossProbe.find(static_cast<int>(aDest));
        if (it == m_pendingCrossProbe.end())
        {
            return false;
        }
        for (const auto& pkt : it->second)
        {
            if (pkt.command == MAIL_SELECTION || pkt.command == MAIL_SELECTION_FORCE)
            {
                return true;
            }
            if (!lixteen::contracts::Is3DOnlyCrossProbePayload(pkt.payload))
            {
                return true;
            }
        }
        return false;
    };

    const bool isSplitWithPcb =
        (m_splitMode == lixteen::wb::WorkbenchSplitMode::SchPcbHorizontal ||
         m_splitMode == lixteen::wb::WorkbenchSplitMode::SchPcbVertical ||
         m_splitMode == lixteen::wb::WorkbenchSplitMode::TripleSchSchPcb);
    KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
    KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false);
    wxWindow*     focus = wxWindow::FindFocus();

    const auto kind = ActiveDocumentKind();
    bool fromPcb = (kind == lixteen::workbench::DocumentKind::Pcb);
    bool from3DViewer = false;
    if (pcbPl && focus)
    {
        if (wxWindow* v3d = wxWindow::FindWindowByName(QUALIFIED_VIEWER3D_FRAMENAME(pcbPl)))
        {
            if (v3d == focus || IsDescendantOf(focus, v3d))
            {
                fromPcb      = true;
                from3DViewer = true;
            }
        }
    }
    if (!from3DViewer && isSplitWithPcb && pcbPl && focus && IsDescendantOf(focus, pcbPl))
    {
        fromPcb = true;
    }
    else if (!from3DViewer && isSplitWithPcb && schPl && focus && IsDescendantOf(focus, schPl))
    {
        fromPcb = false;
    }

    if (fromPcb)
    {
        if (from3DViewer && pcbPl)
        {
            std::string suspCmd(lixteen::contracts::kMailSuspend3DIfOverlapping);
            m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, suspCmd, m_managerFrame);
            if (m_managerFrame->IsIconized())
            {
                m_managerFrame->Iconize(false);
            }
            m_managerFrame->Raise();
#ifdef __WXMSW__
            if (HWND mainHwnd = reinterpret_cast<HWND>(m_managerFrame->GetHWND()))
            {
                ::SetForegroundWindow(mainHwnd);
            }
#endif
        }
        if (pcbPl && pcbPl->HasLoadedProjectDocument())
        {
            std::string q(lixteen::contracts::kMailQueryLinkContextShuttle);
            m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, q, m_managerFrame);
        }
        const auto ctx          = m_pcbLinkCtx;
        const bool wasSchLoaded = (schPl && schPl->HasLoadedProjectDocument());
        const bool hadPending   = hasPending2DFocus(FRAME_SCH);
        const bool hasLocateTarget = (!ctx.ref.empty() || !ctx.net_name.empty());
        const bool suppressColdRoot = (!wasSchLoaded && hasLocateTarget);
        {
            const ScopedSuppressRecordOpenSheet suppressRec(m_suppressRecordOpenSheetDepth,
                                                            suppressColdRoot);
            if (!isSplitWithPcb)
            {
                if (!SwitchToOrOpenPlayer(FRAME_SCH))
                {
                    return false;
                }
            }
            else if (!openOrEnsurePlayer(FRAME_SCH, false))
            {
                return false;
            }
        }
        if (hadPending && wasSchLoaded && !isSplitWithPcb)
        {
            return true;
        }
        bool ok = true;
        auto doLocateSch = [&](bool aPostLayoutReplay) -> bool
        {
            if (!ctx.ref.empty() && !ctx.pin_or_pad.empty())
            {
                return LocateInSchematic("pin", ctx.ref, ctx.pin_or_pad, ctx.net_name, {}, {}, false);
            }
            if (!ctx.ref.empty())
            {
                return LocateInSchematic("symbol", ctx.ref, "", ctx.net_name, {}, {}, false);
            }
            if (!ctx.net_name.empty())
            {
                return LocateInSchematic("net", "", "", ctx.net_name, {}, {}, false);
            }
            return !aPostLayoutReplay;
        };
        ok = doLocateSch(false);
        if (suppressColdRoot)
        {
            recordActiveSchematicSheetIfOpen();
        }
        if (!wasSchLoaded && (!ctx.ref.empty() || !ctx.net_name.empty()) && m_managerFrame)
        {
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            m_managerFrame->CallAfter([this, aliveWeak, ctx]()
            {
                const auto alive = aliveWeak.lock();
                if (!alive || !alive->load() || !m_managerFrame)
                    return;
                if (!ctx.ref.empty() && !ctx.pin_or_pad.empty())
                    (void)LocateInSchematic("pin", ctx.ref, ctx.pin_or_pad, ctx.net_name, {}, {}, false);
                else if (!ctx.ref.empty())
                    (void)LocateInSchematic("symbol", ctx.ref, "", ctx.net_name, {}, {}, false);
                else if (!ctx.net_name.empty())
                    (void)LocateInSchematic("net", "", "", ctx.net_name, {}, {}, false);
            });
        }
        if (KIWAY_PLAYER* targetSch = m_managerFrame->Kiway().Player(FRAME_SCH, false))
        {
            if (wxWindow* canvas = targetSch->GetToolCanvas())
            {
                canvas->SetFocus();
            }
        }
        return ok;
    }

    // Schematic (or Welcome with cached Schematic selection) -> PCB
    if (schPl && schPl->HasLoadedProjectDocument())
    {
        std::string q(lixteen::contracts::kMailQueryLinkContextShuttle);
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, q, m_managerFrame);
    }
    const auto ctx          = m_schLinkCtx;
    const bool wasPcbLoaded = (pcbPl && pcbPl->HasLoadedProjectDocument());
    const bool hadPending   = hasPending2DFocus(FRAME_PCB_EDITOR);
    if (!isSplitWithPcb)
    {
        if (!SwitchToOrOpenPlayer(FRAME_PCB_EDITOR))
        {
            return false;
        }
    }
    else if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        return false;
    }
    if (hadPending && wasPcbLoaded && !isSplitWithPcb)
    {
        return true;
    }
    bool ok = true;
    if (!ctx.ref.empty() && !ctx.pin_or_pad.empty())
    {
        ok = LocateInPcb("pad", ctx.ref, ctx.pin_or_pad, ctx.net_name, {}, false);
    }
    else if (!ctx.ref.empty())
    {
        ok = LocateInPcb("footprint", ctx.ref, "", ctx.net_name, {}, false);
    }
    else if (!ctx.net_name.empty())
    {
        ok = LocateInPcb("net", "", "", ctx.net_name, {}, false);
    }
    if (!wasPcbLoaded && (!ctx.ref.empty() || !ctx.net_name.empty()) && m_managerFrame)
    {
        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
        m_managerFrame->CallAfter([this, aliveWeak, ctx]()
        {
            const auto alive = aliveWeak.lock();
            if (!alive || !alive->load() || !m_managerFrame)
                return;
            if (!ctx.ref.empty() && !ctx.pin_or_pad.empty())
                (void)LocateInPcb("pad", ctx.ref, ctx.pin_or_pad, ctx.net_name, {}, false);
            else if (!ctx.ref.empty())
                (void)LocateInPcb("footprint", ctx.ref, "", ctx.net_name, {}, false);
            else if (!ctx.net_name.empty())
                (void)LocateInPcb("net", "", "", ctx.net_name, {}, false);
        });
    }
    if (KIWAY_PLAYER* targetPcb = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
    {
        if (wxWindow* canvas = targetPcb->GetToolCanvas())
        {
            canvas->SetFocus();
        }
    }
    return ok;
}

bool LIXTEEN_WORKBENCH_HOST::WasEditorBeaconTriggered(FRAME_T aFrameType) const
{
    const auto it = m_beaconTriggered.find(static_cast<int>(aFrameType));
    return it != m_beaconTriggered.end() && it->second;
}

void LIXTEEN_WORKBENCH_HOST::ResetEditorBeaconTriggered(FRAME_T aFrameType)
{
    m_beaconTriggered[static_cast<int>(aFrameType)] = false;
}

bool LIXTEEN_WORKBENCH_HOST::InterceptCrossProbeMail(FRAME_T aDestination,
                                                     MAIL_T aCommand,
                                                     const std::string& aPayload,
                                                     wxWindow*)
{
    if (m_bypassCrossProbeIntercept)
    {
        return false;
    }
    if (aDestination != FRAME_SCH && aDestination != FRAME_PCB_EDITOR)
    {
        return false;
    }
    if (!m_uiPrefs.cross_probing_enabled && aCommand != MAIL_SELECTION_FORCE)
    {
        return true;
    }

    KIWAY_PLAYER* active = ActivePlayer();
    const bool destIsVisibleActive =
        (active != nullptr && active->GetFrameType() == aDestination &&
         m_managerFrame && m_managerFrame->Kiway().Player(aDestination, false) == active);
    LIXTEEN_EDITOR_TAB_PANEL* destTab = FindTabByFrameType(aDestination);
    KIWAY_PLAYER* destPlayer = m_managerFrame ? m_managerFrame->Kiway().Player(aDestination, false) : nullptr;
    const bool destSplitVisible =
        (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single) &&
        ((destTab && destTab->IsSplitBorrowed()) ||
         (destPlayer && destPlayer->IsShownOnScreen()));
    bool dest3dViewerOpen = false;
    if (aDestination == FRAME_PCB_EDITOR && destPlayer)
    {
        if (wxWindow* v3d = wxWindow::FindWindowByName(QUALIFIED_VIEWER3D_FRAMENAME(destPlayer)))
        {
            dest3dViewerOpen = v3d->IsShown();
        }
    }
    if (destIsVisibleActive || destSplitVisible || dest3dViewerOpen)
    {
        return false;
    }

    // Keep at most the latest selection packet and the latest net/cross-probe packet
    auto& queue = m_pendingCrossProbe[static_cast<int>(aDestination)];
    const bool isSel = (aCommand == MAIL_SELECTION || aCommand == MAIL_SELECTION_FORCE);
    queue.erase(
        std::remove_if(queue.begin(), queue.end(),
                       [isSel](const PendingCrossProbeMail& p)
                       {
                           const bool pSel =
                               (p.command == MAIL_SELECTION || p.command == MAIL_SELECTION_FORCE);
                           return pSel == isSel;
                       }),
        queue.end());
    queue.push_back({aCommand, aPayload});
    if (aCommand == MAIL_SELECTION_FORCE && m_managerFrame)
    {
        std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
        m_managerFrame->CallAfter([this, aliveWeak, aDestination]()
        {
            const auto alive = aliveWeak.lock();
            if (!alive || !alive->load() || !m_managerFrame)
            {
                return;
            }
            (void)SwitchToOrOpenPlayer(aDestination);
        });
    }
    return true;
}

void LIXTEEN_WORKBENCH_HOST::flushDeferredCrossProbeMail(FRAME_T aFrameType, KIWAY_PLAYER* aPlayer)
{
    // Critical: NEVER drain queued cross-probe mail before OpenProjectFiles finishes loading the document!
    if (!m_managerFrame || !aPlayer || !aPlayer->HasLoadedProjectDocument())
    {
        return;
    }
    const int key = static_cast<int>(aFrameType);
    auto      it  = m_pendingCrossProbe.find(key);
    if (it == m_pendingCrossProbe.end() || it->second.empty())
    {
        return;
    }
    std::vector<PendingCrossProbeMail> packets = std::move(it->second);
    it->second.clear();

    struct BypassGuard
    {
        bool& flag;
        explicit BypassGuard(bool& f) : flag(f) { flag = true; }
        ~BypassGuard() { flag = false; }
    } guard(m_bypassCrossProbeIntercept);

    for (auto& pkt : packets)
    {
        m_managerFrame->Kiway().ExpressMail(aFrameType, pkt.command, pkt.payload, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::NotifyEditorLinkContext(FRAME_T aSourceFrame,
                                                     const std::string& aContextJson)
{
    const nlohmann::json j = nlohmann::json::parse(aContextJson, nullptr, false);
    if (!j.is_object())
    {
        return;
    }

    const std::string action = j.value("action", std::string());
    if (aSourceFrame == FRAME_PCB_EDITOR && action == "open_drc_config")
    {
        if (m_managerFrame)
        {
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            m_managerFrame->CallAfter([this, aliveWeak]() {
                const auto alive = aliveWeak.lock();
                if (!alive || !alive->load() || !m_managerFrame) return;
                OpenPcbDrcConfigDialog();
            });
        }
        return;
    }
    if (aSourceFrame == FRAME_PCB_EDITOR && action == "drc_markers_changed")
    {
        if (m_managerFrame)
        {
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            m_managerFrame->CallAfter([this, aliveWeak]() {
                const auto alive = aliveWeak.lock();
                if (!alive || !alive->load() || !m_managerFrame) return;
                SyncExistingPcbDrcToSidebar(false);
            });
        }
        return;
    }
    if (aSourceFrame == FRAME_PCB_EDITOR &&
        (action == "modular_reuse" || action == "modular_library" ||
         action == "modular_save" || action == "modular_group" ||
         action == "modular_auto_cluster"))
    {
        if (m_managerFrame)
        {
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            m_managerFrame->CallAfter([this, aliveWeak, action]() {
                const auto alive = aliveWeak.lock();
                if (!alive || !alive->load() || !m_managerFrame) return;
                if (action == "modular_reuse")
                    OpenModularLayoutDialog(0);
                else if (action == "modular_library")
                    OpenModularLayoutDialog(1);
                else if (action == "modular_save")
                    PromptSaveSelectedAsModularTemplate();
                else if (action == "modular_group")
                    ModularGroupSelectedPcbItems();
                else if (action == "modular_auto_cluster")
                    ModularAutoClusterPcbBoard();
            });
        }
        return;
    }

    if (aSourceFrame == FRAME_PCB_DISPLAY3D && action == "jump_to_schematic_from_3d")
    {
        const std::string refStr = j.value("ref", std::string());
        const std::string netStr = j.value("net_name", std::string());

        {
            lixteen::contracts::CrossProbeSelectionEvent evt;
            evt.source           = lixteen::contracts::EventSourceDomain::Viewer3D;
            if (!refStr.empty())
            {
                evt.refs.push_back(refStr);
            }
            evt.net_name         = netStr;
            evt.force_switch_tab = true;
            evt.clear_selection  = refStr.empty() && netStr.empty();
            (void)m_eventBus.Publish(evt);
        }
        if (m_managerFrame)
        {
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            m_managerFrame->CallAfter([this, aliveWeak, refStr, netStr]()
            {
                const auto alive = aliveWeak.lock();
                if (!alive || !alive->load() || !m_managerFrame)
                    return;

                if (m_managerFrame->IsIconized())
                    m_managerFrame->Iconize(false);
                m_managerFrame->Raise();
#ifdef __WXMSW__
                if (HWND mainHwnd = reinterpret_cast<HWND>(m_managerFrame->GetHWND()))
                    ::SetForegroundWindow(mainHwnd);
#endif
                if (!SwitchToOrOpenPlayer(FRAME_SCH))
                    return;

                if (!refStr.empty())
                    (void)LocateInSchematic("symbol", refStr, "", netStr, {}, {}, false);
                else if (!netStr.empty())
                    (void)LocateInSchematic("net", "", "", netStr, {}, {}, false);

                if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false))
                {
                    if (wxWindow* schCanvas = schPl->GetToolCanvas())
                        schCanvas->SetFocus();
                    else
                        schPl->SetFocus();
                }
            });
        }
        return;
    }

    if ((aSourceFrame == FRAME_SCH || aSourceFrame == FRAME_PCB_EDITOR) &&
        action == "global_find_net")
    {
        const std::string initialNet = j.value("net_name", std::string());
        if (m_managerFrame)
        {
            std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
            m_managerFrame->CallAfter([this, aliveWeak, initialNet]()
            {
                if (const auto alive = aliveWeak.lock(); alive && alive->load())
                {
                    ShowGlobalNetSearchDialog(initialNet);
                }
            });
        }
        return;
    }

    lixteen::wb::CanvasLinkContext ctx;
    ctx.editor                = j.value("editor", aSourceFrame == FRAME_PCB_EDITOR ? "pcb" : "schematic");
    ctx.ref                   = j.value("ref", std::string());
    ctx.pin_or_pad            = j.value("pin", j.value("pad", std::string()));
    ctx.value                 = j.value("value", std::string());
    ctx.net_name              = j.value("net_name", std::string());
    ctx.layer_name            = j.value("layer_name", std::string());
    ctx.current_sheet_path    = j.value("current_sheet_path", std::string());
    ctx.current_sheet_title   = j.value("current_sheet_title", std::string());
    ctx.current_page_num      = j.value("current_page_num", 1);
    ctx.cross_probing_enabled = m_uiPrefs.cross_probing_enabled;
    const std::string fallbackPageLbl =
        aSourceFrame == FRAME_PCB_EDITOR
            ? (m_pcbLinkCtx.page_label.empty() ? std::string("A4") : m_pcbLinkCtx.page_label)
            : (m_schLinkCtx.page_label.empty() ? std::string("A4") : m_schLinkCtx.page_label);
    ctx.page_label   = j.value("page_label", fallbackPageLbl);
    ctx.page_protect = j.value("page_protect", m_uiPrefs.sch_page_protect);
    ctx.page_warn    = j.value("page_warn", false);
    ctx.show_frame   = j.value("show_frame", true);
    ctx.find_query            = m_quickFindQuery;
    ctx.find_hit_index        = m_quickFindIndex;
    ctx.find_hit_count        = static_cast<int>(m_quickFindHits.size());

    if (j.contains("net_sheets") && j["net_sheets"].is_array())
    {
        for (const auto& s : j["net_sheets"])
        {
            lixteen::wb::CanvasNetSheetEntry sh;
            sh.sheet_path  = s.value("sheet_path", std::string());
            sh.sheet_title = s.value("sheet_title", std::string());
            sh.page_num    = s.value("page_num", 1);
            sh.hit_count   = s.value("hit_count", 0);
            sh.focus_x_iu  = s.value("focus_x_iu", 0);
            sh.focus_y_iu  = s.value("focus_y_iu", 0);
            sh.item_uuid   = s.value("item_uuid", std::string());
            ctx.net_sheets.push_back(std::move(sh));
        }
    }

    populateProjectLinkMeta(aSourceFrame, ctx);

    if (aSourceFrame == FRAME_PCB_EDITOR)
    {
        m_pcbLinkCtx          = ctx;
        m_pcbLinkCtxPopulated = true;
    }
    else
    {
        m_schLinkCtx          = ctx;
        m_schLinkCtxPopulated = true;
    }

    if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(aSourceFrame))
    {
        if (lixteen::wb::LIXTEEN_CANVAS_LINK_BAR* bar = tab->GetLinkBar())
        {
            bar->SetContext(ctx);
        }
    }
    if (m_workspaceStage && m_workspaceStage->GetComparePane() &&
        m_workspaceStage->GetComparePane()->IsShown())
    {
        m_workspaceStage->GetComparePane()->SetHighlightedNet(ctx.net_name);
        m_workspaceStage->GetComparePane()->SetHighlightedRef(ctx.ref);
    }

    {
        lixteen::contracts::CrossProbeSelectionEvent evt;
        evt.source = (aSourceFrame == FRAME_PCB_EDITOR)
                         ? lixteen::contracts::EventSourceDomain::Pcb2D
                         : lixteen::contracts::EventSourceDomain::Schematic;
        if (!ctx.ref.empty())
        {
            evt.refs.push_back(ctx.ref);
        }
        evt.pin_or_pad      = ctx.pin_or_pad;
        evt.net_name        = ctx.net_name;
        evt.clear_selection = ctx.ref.empty() && ctx.net_name.empty();
        (void)m_eventBus.Publish(evt);
    }

    const std::string preAction = j.value("action", std::string());
    if (aSourceFrame == FRAME_SCH && preAction == "alt_net_jump" && !ctx.net_name.empty())
    {
        if (ctx.net_sheets.size() == 2)
        {
            if (m_managerFrame)
            {
                std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
                m_managerFrame->CallAfter([this, aliveWeak]() {
                    if (const auto alive = aliveWeak.lock(); alive && alive->load()) CycleActiveNetSheet(+1);
                });
            }
        }
        else if (ctx.net_sheets.size() >= 3)
        {
            if (m_managerFrame)
            {
                std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
                m_managerFrame->CallAfter([this, aliveWeak]()
                {
                    const auto alive = aliveWeak.lock();
                    if (!alive || !alive->load() || !m_managerFrame)
                    {
                        return;
                    }
                    const wxPoint clientPt = m_managerFrame->ScreenToClient(wxGetMousePosition());
                    ShowActiveNetSheetMenu(m_managerFrame, clientPt);
                });
            }
        }
        else if (ctx.net_sheets.size() == 1)
        {
            const std::string nn = ctx.net_name;
            const std::string sp = ctx.current_sheet_path;
            if (m_managerFrame)
            {
                std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
                m_managerFrame->CallAfter([this, aliveWeak, nn, sp]() {
                    if (const auto alive = aliveWeak.lock(); alive && alive->load()) JumpToNetSheet(nn, sp);
                });
            }
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::NotifyTargetBeaconState(FRAME_T aSourceFrame, bool aActive)
{
    const int key        = static_cast<int>(aSourceFrame);
    m_beaconActive[key]  = aActive;
    if (aActive)
    {
        m_beaconTriggered[key] = true;
    }
}

void LIXTEEN_WORKBENCH_HOST::populateProjectLinkMeta(FRAME_T aFt,
                                                     lixteen::wb::CanvasLinkContext& aCtx) const
{
    aCtx.project_display_name.clear();
    aCtx.project_full_path.clear();
    aCtx.project_index      = 0;
    aCtx.project_count      = 0;
    aCtx.project_color_slot = 0;
    aCtx.doc_short_label.clear();

    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return;
    }

    aCtx.project_display_name = ActiveProjectDisplayName();
    if (const auto* active = ActiveWorkspaceProject())
    {
        aCtx.project_full_path  = PathToUtf8(active->project_file);
        aCtx.project_index      = std::max(0, m_activeWorkspaceIdx);
        aCtx.project_count      = static_cast<int>(m_workspaceProjects.size());
        aCtx.project_color_slot = active->color_slot;
    }
    else
    {
        aCtx.project_full_path = SafeUtf8(m_managerFrame->GetProjectFileName());
        aCtx.project_index     = 0;
        aCtx.project_count     = 1;
    }

    auto normalizeLower = [](std::string s)
    {
        for (char& ch : s)
        {
            if (ch == '/')
            {
                ch = '\\';
            }
            else if (ch >= 'A' && ch <= 'Z')
            {
                ch = static_cast<char>(ch - 'A' + 'a');
            }
        }
        return s;
    };

    if (aFt == FRAME_SCH)
    {
        std::string activePath;
        if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(FRAME_SCH, false))
        {
            activePath = SafeUtf8(pl->GetActiveViewFileName());
        }
        if (activePath.empty())
        {
            activePath = SafeUtf8(m_managerFrame->SchFileName());
        }

        const std::filesystem::path sheetFs = PathFromUtf8(activePath);
        std::string                 stem    = PathToUtf8(sheetFs.stem());
        if (stem.empty())
        {
            stem = PathToUtf8(sheetFs.filename());
        }
        if (stem.empty() && !aCtx.current_sheet_title.empty())
        {
            stem = aCtx.current_sheet_title;
        }
        const std::string targetNorm = normalizeLower(activePath);
        const auto        sheets     = ListActiveProjectSchematics();
        int               idx        = -1;
        for (size_t i = 0; i < sheets.size(); ++i)
        {
            if (normalizeLower(PathToUtf8(sheets[i])) == targetNorm)
            {
                idx = static_cast<int>(i);
                break;
            }
        }
        if (!stem.empty())
        {
            const int total = static_cast<int>(sheets.size());
            const int cur   = (idx >= 0 ? idx + 1 : std::max(1, aCtx.current_page_num));
            if (total > 1)
            {
                aCtx.doc_short_label = stem + " (" + std::to_string(cur) + "/" +
                                       std::to_string(total) + ")";
            }
            else
            {
                aCtx.doc_short_label = stem;
            }
        }
    }
    else if (aFt == FRAME_PCB_EDITOR)
    {
        wxString pcbPath;
        if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
        {
            pcbPath = pl->GetActiveViewFileName();
        }
        if (pcbPath.IsEmpty())
        {
            pcbPath = m_managerFrame->PcbFileName();
        }
        const wxFileName pcbFn(pcbPath);
        std::string      stem = SafeUtf8(pcbFn.GetName());
        if (stem.empty())
        {
            stem = SafeUtf8(pcbFn.GetFullName());
        }
        if (!stem.empty())
        {
            aCtx.doc_short_label = "PCB: " + stem;
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::refreshLinkBarChrome()
{
    auto syncOne = [this](FRAME_T aFt, lixteen::wb::CanvasLinkContext& aCtx, const char* aEditor,
                          bool aSkipProjectMeta)
    {
        aCtx.editor                = aEditor;
        aCtx.cross_probing_enabled = m_uiPrefs.cross_probing_enabled;
        aCtx.show_quick_parts_bar  = m_uiPrefs.show_quick_parts_bar;
        aCtx.page_protect          = m_uiPrefs.sch_page_protect;
        aCtx.split_active          = (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single);
        aCtx.find_query            = m_quickFindQuery;
        aCtx.find_hit_index        = m_quickFindIndex;
        aCtx.find_hit_count        = static_cast<int>(m_quickFindHits.size());
        if (!aSkipProjectMeta)
        {
            populateProjectLinkMeta(aFt, aCtx);
        }
        if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(aFt))
        {
            if (lixteen::wb::LIXTEEN_CANVAS_LINK_BAR* bar = tab->GetLinkBar())
            {
                bar->SetContext(aCtx);
            }
        }
    };
    if (m_inTabSwitch && m_splitMode == lixteen::wb::WorkbenchSplitMode::Single)
    {
        const auto kind            = ActiveDocumentKind();
        const int  expectedProjIdx = std::max(0, m_activeWorkspaceIdx);
        const int  expectedProjCnt = m_workspaceProjects.empty()
                                         ? 1
                                         : static_cast<int>(m_workspaceProjects.size());
        if (kind == lixteen::workbench::DocumentKind::Schematic)
        {
            const bool skipMeta =
                (m_schLinkCtxPopulated && !m_schLinkCtx.doc_short_label.empty() &&
                 m_schLinkCtx.project_index == expectedProjIdx &&
                 m_schLinkCtx.project_count == expectedProjCnt);
            syncOne(FRAME_SCH, m_schLinkCtx, "schematic", skipMeta);
        }
        else if (kind == lixteen::workbench::DocumentKind::Pcb)
        {
            const bool skipMeta =
                (m_pcbLinkCtxPopulated && !m_pcbLinkCtx.doc_short_label.empty() &&
                 m_pcbLinkCtx.project_index == expectedProjIdx &&
                 m_pcbLinkCtx.project_count == expectedProjCnt);
            syncOne(FRAME_PCB_EDITOR, m_pcbLinkCtx, "pcb", skipMeta);
        }
        return;
    }
    syncOne(FRAME_SCH, m_schLinkCtx, "schematic", false);
    syncOne(FRAME_PCB_EDITOR, m_pcbLinkCtx, "pcb", false);
}

std::vector<std::filesystem::path> LIXTEEN_WORKBENCH_HOST::ListActiveProjectSchematics() const
{
    std::vector<std::filesystem::path> out;
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return out;
    }

    if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
    {
        for (const wxString& s : treePane->GetSchematicFiles())
        {
            std::filesystem::path p(s.wc_str());
            if (!p.empty())
            {
                out.push_back(std::move(p));
            }
        }
    }
    return out;
}

std::string LIXTEEN_WORKBENCH_HOST::ActiveDocumentBreadcrumbText() const
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return {};
    }

    const std::string projDisp = ActiveProjectDisplayName();
    const auto        kind     = ActiveDocumentKind();
    if (kind == lixteen::workbench::DocumentKind::Welcome)
    {
        return lixteen::workbench::FormatProjectScopedDocumentLabel(
            projDisp, kind, {}, 1, 1, 30);
    }

    if (kind == lixteen::workbench::DocumentKind::Schematic)
    {
        wxString activePath;
        if (KIWAY_PLAYER* pl = ActivePlayer())
        {
            activePath = pl->GetActiveViewFileName();
        }
        if (activePath.IsEmpty())
        {
            activePath = m_managerFrame->SchFileName();
        }

        const wxFileName activeFn(activePath);
        std::string      stem = SafeUtf8(activeFn.GetName());
        if (stem.empty())
        {
            stem = SafeUtf8(activeFn.GetFullName());
        }

        auto normalizeLower = [](std::string s)
        {
            for (char& ch : s)
            {
                if (ch == '/')
                {
                    ch = '\\';
                }
                else if (ch >= 'A' && ch <= 'Z')
                {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
            }
            return s;
        };
        const std::string targetNorm = normalizeLower(SafeUtf8(activeFn.GetFullPath()));
        const auto        sheets     = ListActiveProjectSchematics();
        int               idx        = -1;
        for (size_t i = 0; i < sheets.size(); ++i)
        {
            if (normalizeLower(PathToUtf8(sheets[i])) == targetNorm)
            {
                idx = static_cast<int>(i);
                break;
            }
        }
        return lixteen::workbench::FormatProjectScopedDocumentLabel(
            projDisp, kind, stem, (idx >= 0 ? idx + 1 : 1), static_cast<int>(sheets.size()), 32);
    }

    wxString pcbPath;
    if (KIWAY_PLAYER* pl = ActivePlayer())
    {
        pcbPath = pl->GetActiveViewFileName();
    }
    if (pcbPath.IsEmpty())
    {
        pcbPath = m_managerFrame->PcbFileName();
    }
    const wxFileName pcbFn(pcbPath);
    std::string      stem = SafeUtf8(pcbFn.GetName());
    if (stem.empty())
    {
        stem = SafeUtf8(pcbFn.GetFullName());
    }
    return lixteen::workbench::FormatProjectScopedDocumentLabel(
        projDisp, kind, stem, 1, 1, 30);
}

bool LIXTEEN_WORKBENCH_HOST::NavigateToSchematicSheet(const std::filesystem::path& aSheetPath)
{
    if (!m_managerFrame || aSheetPath.empty())
    {
        return false;
    }
    const bool wasSchOpen = (m_managerFrame->Kiway().Player(FRAME_SCH, false) != nullptr);
    {
        // Cold-starting FRAME_SCH loads the project's root sheet (page 1) before we can
        // navigate to aSheetPath. Suppress recording page 1 so multi-sheet projects only
        // record the sheet the user actually selected.
        const ScopedSuppressRecordOpenSheet suppressRec(m_suppressRecordOpenSheetDepth, !wasSchOpen);
        if (!openOrEnsurePlayer(FRAME_SCH, true))
        {
            return false;
        }
    }

    std::string payload = PathToUtf8(aSheetPath);
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_SCH_NAVIGATE_TO_SHEET, payload, m_managerFrame);
    const bool navigated = (payload == "success");
    if (navigated)
    {
        if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
        {
            treePane->HighlightActiveFile(PathToWx(aSheetPath));
        }
        RecordOpenSchematicSheet(aSheetPath);
        SyncAllPlayerTitles();
        SyncToolbarChromeState();
        refreshLinkBarChrome();
        RefreshEditorBottomStrips(false);
    }
    return navigated;
}

// =============================================================================
// Modular PCB Layout Reuse, Cross-Project Library & Functional Clustering
// =============================================================================

namespace
{

lixteen::pcb::ModFootprintSnap ParseBoardFpJson(const nlohmann::json& j)
{
    lixteen::pcb::ModFootprintSnap s;
    s.ref          = j.value("ref", std::string());
    s.value        = j.value("value", std::string());
    s.footprint_id = j.value("footprint_id", std::string());
    s.sheetfile    = j.value("sheetfile", std::string());
    s.sheetpath     = j.value("sheetpath", std::string());
    s.leaf_uuid    = j.value("leaf_uuid", std::string());
    s.x_mm         = j.value("x_mm", 0.0);
    s.y_mm         = j.value("y_mm", 0.0);
    s.rot_deg      = j.value("rot_deg", 0.0);
    s.bottom_layer = j.value("bottom_layer", false);
    s.ref_rel_x_mm = j.value("ref_rel_x_mm", 0.0);
    s.ref_rel_y_mm = j.value("ref_rel_y_mm", -1.5);
    s.ref_rot_deg  = j.value("ref_rot_deg", 0.0);
    s.ref_visible  = j.value("ref_visible", true);
    s.val_rel_x_mm = j.value("val_rel_x_mm", 0.0);
    s.val_rel_y_mm = j.value("val_rel_y_mm", 1.5);
    s.val_rot_deg  = j.value("val_rot_deg", 0.0);
    s.val_visible  = j.value("val_visible", false);
    s.bbox_w_mm    = j.value("bbox_w_mm", 2.0);
    s.bbox_h_mm    = j.value("bbox_h_mm", 2.0);
    if (j.contains("pad_nets") && j["pad_nets"].is_object())
    {
        for (auto it = j["pad_nets"].begin(); it != j["pad_nets"].end(); ++it)
        {
            if (it.value().is_string())
                s.pad_nets[it.key()] = it.value().get<std::string>();
        }
    }
    return s;
}

bool QueryModularContextFromPcb(KICAD_MANAGER_FRAME* aMgr,
                                lixteen::wb::ModularDialogContext& aOutCtx,
                                std::string& aOutErr)
{
    if (!aMgr || !aMgr->Kiway().Player(FRAME_PCB_EDITOR, false))
    {
        aOutErr = "请先打开 PCB 编辑器。";
        return false;
    }

    std::string payload = "LIXTEEN_MODULAR_GET_CONTEXT";
    aMgr->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, aMgr);
    const nlohmann::json j = nlohmann::json::parse(payload, nullptr, false);
    if (!j.is_object() || !j.value("ok", false))
    {
        aOutErr = j.is_object() ? j.value("error", std::string("读取 PCB 上下文失败")) : "读取 PCB 上下文失败";
        return false;
    }

    aOutCtx = lixteen::wb::ModularDialogContext{};
    aOutCtx.selection_fp_count    = j.value("selection_fp_count", 0);
    aOutCtx.selection_track_count = j.value("selection_track_count", 0);
    aOutCtx.selection_via_count   = j.value("selection_via_count", 0);
    aOutCtx.selection_zone_count  = j.value("selection_zone_count", 0);
    aOutCtx.anchor_x_mm           = j.value("anchor_x_mm", 100.0);
    aOutCtx.anchor_y_mm           = j.value("anchor_y_mm", 80.0);
    aOutCtx.board_center_x_mm     = j.value("board_center_x_mm", 100.0);
    aOutCtx.board_center_y_mm     = j.value("board_center_y_mm", 80.0);

    if (j.contains("source_template") && j["source_template"].is_object())
    {
        if (lixteen::pcb::DeserializeModularTemplateJson(j["source_template"].dump(), aOutCtx.source_template)
            && !aOutCtx.source_template.footprints.empty())
        {
            aOutCtx.has_source_template = true;
        }
    }

    if (j.contains("board_footprints") && j["board_footprints"].is_array())
    {
        for (const auto& fj : j["board_footprints"])
        {
            if (fj.is_object())
                aOutCtx.board_footprints.push_back(ParseBoardFpJson(fj));
        }
    }
    return true;
}

}  // namespace

std::filesystem::path LIXTEEN_WORKBENCH_HOST::GetModularLibraryDir() const
{
    std::filesystem::path root = GetUserLibraryRoot();
    if (root.empty())
        root = std::filesystem::current_path();
    return root / "modules";
}

void LIXTEEN_WORKBENCH_HOST::OpenModularLayoutDialog(int aInitialTab)
{
    if (!m_managerFrame)
        return;

    lixteen::wb::ModularDialogContext ctx;
    std::string                       err;
    if (!QueryModularContextFromPcb(m_managerFrame, ctx, err))
    {
        lixteen::wb::ShowSequoiaNotice(m_managerFrame, "模块化布局", err, lixteen::wb::SequoiaDialogIcon::Info);
        return;
    }

    auto onApply = [this](const lixteen::wb::ModularApplyRequest& aReq, std::string& aMsg) -> bool {
        if (!m_managerFrame)
            return false;

        nlohmann::json matchArr = nlohmann::json::array();
        for (const auto& m : aReq.matches)
        {
            nlohmann::json slotMap = nlohmann::json::object();
            for (const auto& [si, ref] : m.slot_to_ref)
                slotMap[std::to_string(si)] = ref;
            matchArr.push_back({
                {"label", m.label},
                {"anchor_ref", m.anchor_ref},
                {"match_method", m.match_method},
                {"anchor_cur_x_mm", m.anchor_cur_x_mm},
                {"anchor_cur_y_mm", m.anchor_cur_y_mm},
                {"slot_to_ref", slotMap},
            });
        }

        const int amode = (aReq.options.arrange_mode == lixteen::pcb::ModularArrangeMode::Grid2D) ? 1
                        : (aReq.options.arrange_mode == lixteen::pcb::ModularArrangeMode::InPlaceOnAnchor) ? 2 : 0;
        nlohmann::json reqJson = {
            {"template", nlohmann::json::parse(lixteen::pcb::SerializeModularTemplateJson(aReq.tpl))},
            {"matches", matchArr},
            {"options", {
                {"arrange_mode", amode},
                {"origin_x_mm", aReq.options.origin_x_mm},
                {"origin_y_mm", aReq.options.origin_y_mm},
                {"gap_mm", aReq.options.gap_mm},
                {"grid_cols", aReq.options.grid_cols},
                {"rotation_deg", aReq.options.rotation_deg},
                {"mirror_bottom", aReq.options.mirror_bottom},
                {"copy_tracks", aReq.options.copy_tracks},
                {"copy_vias", aReq.options.copy_vias},
                {"copy_zones", aReq.options.copy_zones},
                {"sync_silk", aReq.options.sync_silk},
                {"create_group", aReq.options.create_group},
                {"also_group_source", aReq.also_group_source},
                {"source_refs", aReq.source_refs},
            }},
        };

        std::string payload = "LIXTEEN_MODULAR_APPLY_REUSE:" + reqJson.dump();
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);

        const nlohmann::json rep = nlohmann::json::parse(payload, nullptr, false);
        if (!rep.is_object() || !rep.value("ok", false))
        {
            aMsg = rep.is_object() ? rep.value("error", std::string("复用失败")) : "复用失败";
            return false;
        }

        char buf[256]{};
        std::snprintf(buf, sizeof(buf),
                      "模块化复用完成：%d 个通道（移动 %d 器件 · 复制 %d 走线 · %d 过孔 · %d 覆铜 · %d 模块组），可按 Ctrl+Z 一步撤销",
                      rep.value("applied_channels", 0),
                      rep.value("moved_footprints", 0),
                      rep.value("created_tracks", 0),
                      rep.value("created_vias", 0),
                      rep.value("created_zones", 0),
                      rep.value("created_groups", 0));
        aMsg = buf;
        if (m_managerFrame)
            m_managerFrame->SetStatusText(wxString::FromUTF8(aMsg));
        SyncAllPlayerTitles();
        return true;
    };

    lixteen::wb::LixteenModularLayoutDialog dlg(
        m_managerFrame, ctx, GetModularLibraryDir(), aInitialTab, onApply);
    dlg.ShowModal();
}

void LIXTEEN_WORKBENCH_HOST::PromptSaveSelectedAsModularTemplate()
{
    if (!m_managerFrame)
        return;

    lixteen::wb::ModularDialogContext ctx;
    std::string                       err;
    if (!QueryModularContextFromPcb(m_managerFrame, ctx, err))
    {
        lixteen::wb::ShowSequoiaNotice(m_managerFrame, "保存为复用模块", err, lixteen::wb::SequoiaDialogIcon::Info);
        return;
    }
    if (!ctx.has_source_template)
    {
        lixteen::wb::ShowSequoiaNotice(m_managerFrame, "保存为复用模块",
                                       "请先在 PCB 画布中框选要保存为模块的器件与走线。",
                                       lixteen::wb::SequoiaDialogIcon::Info);
        return;
    }

    std::string rawName;
    if (!lixteen::wb::ShowSequoiaTextPrompt(m_managerFrame, "保存为跨工程复用模块",
                                            "输入模块名称（保存后可在任意新工程复用）：",
                                            ctx.source_template.name, rawName, "保存"))
        return;

    const std::string name = lixteen::util::TrimAscii(rawName);
    if (name.empty())
        return;

    lixteen::pcb::ModularTemplate tpl = ctx.source_template;
    tpl.name = name;
    std::string slug;
    for (char ch : name)
    {
        if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-')
            slug.push_back(ch);
        else if (ch == ' ')
            slug.push_back('_');
    }
    if (slug.empty()) slug = "module";
    tpl.id = slug + "_" + std::to_string(static_cast<long long>(std::time(nullptr)));

    if (lixteen::pcb::SaveModularTemplateToDir(GetModularLibraryDir(), tpl))
    {
        m_managerFrame->SetStatusText(wxString::FromUTF8("已存入跨工程复用模块库：" + tpl.name));
    }
    else
    {
        lixteen::wb::ShowSequoiaNotice(m_managerFrame, "保存失败",
                                       "保存模块文件失败，请检查用户库目录权限。",
                                       lixteen::wb::SequoiaDialogIcon::Warning);
    }
}

void LIXTEEN_WORKBENCH_HOST::ModularGroupSelectedPcbItems()
{
    if (!m_managerFrame || !m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
        return;

    std::string rawName;
    if (!lixteen::wb::ShowSequoiaTextPrompt(m_managerFrame, "将选中项创建为模块组",
                                            "请输入模块组名称（如：DC_DC_5V / 电机驱动_CH1）：",
                                            "功能模块_1", rawName, "创建"))
        return;

    const std::string name = lixteen::util::TrimAscii(rawName);
    if (name.empty())
        return;

    nlohmann::json req = {{"name", name}, {"lock", false}};
    std::string    payload = "LIXTEEN_MODULAR_GROUP_SELECTION:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json rep = nlohmann::json::parse(payload, nullptr, false);
    if (!rep.is_object() || !rep.value("ok", false))
    {
        lixteen::wb::ShowSequoiaNotice(
            m_managerFrame, "创建模块组",
            rep.is_object() ? rep.value("error", std::string("创建模块组失败")) : "创建模块组失败",
            lixteen::wb::SequoiaDialogIcon::Info);
    }
    else
    {
        m_managerFrame->SetStatusText(wxString::Format(
            wxString::FromUTF8("已创建模块组「%s」（含 %d 个成员，支持整体拖动与 Ctrl+Z 撤销）"),
            wxString::FromUTF8(name), rep.value("member_count", 0)));
    }
}

void LIXTEEN_WORKBENCH_HOST::ModularAutoClusterPcbBoard()
{
    if (!m_managerFrame || !m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
        return;

    std::string payload = "LIXTEEN_MODULAR_AUTO_CLUSTER";
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json rep = nlohmann::json::parse(payload, nullptr, false);
    if (!rep.is_object() || !rep.value("ok", false))
    {
        lixteen::wb::ShowSequoiaNotice(
            m_managerFrame, "按功能一键分块",
            rep.is_object() ? rep.value("error", std::string("自动分块失败")) : "自动分块失败",
            lixteen::wb::SequoiaDialogIcon::Info);
        return;
    }

    m_managerFrame->SetStatusText(wxString::Format(
        wxString::FromUTF8("按功能一键分块完成：已整理为 %d 个功能模块（共 %d 个器件 · %d 个命名模块组），支持 Ctrl+Z 一步撤销"),
        rep.value("cluster_count", 0), rep.value("moved_footprints", 0), rep.value("created_groups", 0)));
    SyncAllPlayerTitles();
}

void LIXTEEN_WORKBENCH_HOST::ModularTransformSelectedPcbGroup(const std::string& aAction)
{
    if (!m_managerFrame || !m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
        return;

    nlohmann::json req     = {{"action", aAction}};
    std::string    payload = "LIXTEEN_MODULAR_TRANSFORM_GROUP:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json rep = nlohmann::json::parse(payload, nullptr, false);
    if (!rep.is_object() || !rep.value("ok", false))
    {
        lixteen::wb::ShowSequoiaNotice(
            m_managerFrame, "模块整块操作",
            rep.is_object() ? rep.value("error", std::string("模块操作失败")) : "模块操作失败",
            lixteen::wb::SequoiaDialogIcon::Info);
        return;
    }
    SyncAllPlayerTitles();
}
