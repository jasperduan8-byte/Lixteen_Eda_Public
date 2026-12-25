#include "kicad_wb/parts_db/parts_db_internal.h"

#include "kicad_wb/assembly_save_path.h"
#include "lixteen/fab/assembly_tables.h"

namespace lixteen::wb
{
using namespace lixteen::wb::parts_db_detail;

// ============================================================================
// Tab 2: Engineering BOM & Schematic Parameter Batch Updater
// ============================================================================
void LIXTEEN_PARTS_DB_DIALOG::reloadSchematicRows()
{
    m_schRows.clear();
    if (!m_host) return;
    nlohmann::json arr;
    if (m_host->ListActiveSchematicComponentsJson(arr) && arr.is_array())
    {
        for (const auto& item : arr)
        {
            if (!item.is_object()) continue;
            SchParamRow r;
            r.uuid             = item.value("uuid", std::string());
            r.ref              = item.value("ref", std::string());
            r.sheet_name       = item.value("sheet_name", std::string());
            r.sheet_path       = item.value("sheet_path", std::string());
            r.lib_id           = item.value("lib_id", std::string());
            r.pin_count        = item.value("pin_count", 0);
            r.is_selected      = item.value("is_selected", false);
            r.value            = item.value("value", std::string());
            r.footprint        = item.value("footprint", std::string());
            r.lcsc_part        = item.value("lcsc_part", std::string());
            r.mpn              = item.value("mpn", std::string());
            r.manufacturer     = item.value("manufacturer", std::string());
            r.package_code     = item.value("package_code", std::string());
            r.specs            = item.value("specs", std::string());
            r.datasheet_url    = item.value("datasheet", std::string());
            r.part_id          = item.value("part_id", std::string());
            r.dnp              = item.value("dnp", false);
            r.exclude_from_bom = item.value("exclude_from_bom", false);
            m_schRows.push_back(std::move(r));
        }
    }
    refreshSchematicConflictStates();
    rebuildSchParamFilteredList();
    updateSchSummaryBadges();
}

void LIXTEEN_PARTS_DB_DIALOG::refreshSchematicConflictStates()
{
    if (!m_host) return;
    const auto& db = m_host->GetPartsDatabase();
    for (auto& r : m_schRows)
    {
        r.has_stale_conflict = false;
        r.conflict_reason.clear();
        if (r.exclude_from_bom) continue;
        library::SchematicComponentSyncInput si;
        si.ref = r.ref; si.lib_id = r.lib_id; si.value = r.value; si.footprint = r.footprint;
        si.lcsc_part = r.lcsc_part; si.mpn = r.mpn; si.manufacturer = r.manufacturer;
        si.package_code = r.package_code; si.specs = r.specs; si.part_id = r.part_id;
        const auto ev = db.EvaluateSchematicSyncStatus(si);
        if (ev.state == library::SchematicSyncStateKind::StaleCopyConflict)
        {
            r.has_stale_conflict = true;
            r.conflict_reason    = ev.diff_summary;
        }
    }
}

void LIXTEEN_PARTS_DB_DIALOG::rebuildSchParamFilteredList()
{
    m_filteredSchIndices.clear();
    const std::string qLow = LowerAscii(TrimAscii(m_schQuery));
    for (std::size_t i = 0; i < m_schRows.size(); ++i)
    {
        const auto& r = m_schRows[i];
        if (m_schFilterMode == 1 && !TrimAscii(r.footprint).empty()) continue;
        if (m_schFilterMode == 2 && !TrimAscii(r.lcsc_part).empty() && !TrimAscii(r.mpn).empty()) continue;
        if (m_schFilterMode == 3 && !r.has_stale_conflict) continue;
        if (m_schFilterMode == 4 && !r.is_selected) continue;
        if (!qLow.empty())
        {
            const std::string hay = LowerAscii(
                r.ref + " " + r.sheet_name + " " + r.value + " " + r.footprint + " " +
                r.lcsc_part + " " + r.mpn + " " + r.manufacturer + " " + r.specs);
            if (hay.find(qLow) == std::string::npos) continue;
        }
        m_filteredSchIndices.push_back(i);
    }
    if (m_schListBox)
    {
        m_schListBox->RefreshCount();
        m_schListBox->SetSelection(m_filteredSchIndices.empty() ? wxNOT_FOUND : 0);
    }
    loadSelectedSchRowIntoEditor();
}

void LIXTEEN_PARTS_DB_DIALOG::updateSchSummaryBadges()
{
    int total = 0, hasFp = 0, hasBom = 0, conflictCnt = 0, dnpCnt = 0, dirtyCnt = 0;
    for (const auto& r : m_schRows)
    {
        if (r.exclude_from_bom) continue;
        ++total;
        if (!TrimAscii(r.footprint).empty()) ++hasFp;
        if (!TrimAscii(r.lcsc_part).empty() || !TrimAscii(r.mpn).empty()) ++hasBom;
        if (r.has_stale_conflict) ++conflictCnt;
        if (r.dnp) ++dnpCnt;
        if (r.dirty) ++dirtyCnt;
    }
    if (m_schTotalBadge) m_schTotalBadge->SetBadge(Wx("器件 " + std::to_string(total)), MacBadgeTone::Neutral, false);
    if (m_schFpBadge) m_schFpBadge->SetBadge(Wx("封装 " + std::to_string(hasFp) + "/" + std::to_string(total)),
                                             (hasFp == total && total > 0) ? MacBadgeTone::Success : MacBadgeTone::Warning, true);
    if (m_schBomBadge) m_schBomBadge->SetBadge(Wx("料号 " + std::to_string(hasBom) + "/" + std::to_string(total)),
                                               (hasBom == total && total > 0) ? MacBadgeTone::Success : MacBadgeTone::Warning, true);
    if (m_schConflictBadge)
        m_schConflictBadge->SetBadge(Wx("冲突 " + std::to_string(conflictCnt)),
                                     conflictCnt > 0 ? MacBadgeTone::Danger : MacBadgeTone::Success, conflictCnt > 0);
    if (m_schDnpBadge) m_schDnpBadge->SetBadge(Wx("DNP " + std::to_string(dnpCnt)), MacBadgeTone::Neutral, false);
    if (m_applySchBtn)
        m_applySchBtn->SetLabel(Wx(dirtyCnt > 0 ? ("应用 " + std::to_string(dirtyCnt) + " 项") : "应用到原理图"));
}

void LIXTEEN_PARTS_DB_DIALOG::loadSelectedSchRowIntoEditor()
{
    if (!m_schListBox || m_mode != Mode::Studio) return;
    const int sel = m_schListBox->GetSelection();
    m_updatingSchEditor = true;
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filteredSchIndices.size())
    {
        if (m_schEditRefLbl) m_schEditRefLbl->SetLabel(Wx("未选择器件"));
        if (m_schEditValCtrl) m_schEditValCtrl->SetValue(wxEmptyString);
        if (m_schEditFpCtrl) m_schEditFpCtrl->SetValue(wxEmptyString);
        if (m_schEditLcscCtrl) m_schEditLcscCtrl->SetValue(wxEmptyString);
        if (m_schEditMpnCtrl) m_schEditMpnCtrl->SetValue(wxEmptyString);
        if (m_schEditMfrCtrl) m_schEditMfrCtrl->SetValue(wxEmptyString);
        if (m_schEditSpecsCtrl) m_schEditSpecsCtrl->SetValue(wxEmptyString);
        m_updatingSchEditor = false;
        return;
    }
    const auto& r = m_schRows[m_filteredSchIndices[static_cast<std::size_t>(sel)]];
    if (m_schEditRefLbl)
    {
        std::string syncTag;
        if (m_host)
        {
            library::SchematicComponentSyncInput si;
            si.ref = r.ref; si.lib_id = r.lib_id; si.value = r.value; si.footprint = r.footprint;
            si.lcsc_part = r.lcsc_part; si.mpn = r.mpn; si.manufacturer = r.manufacturer;
            si.package_code = r.package_code; si.specs = r.specs; si.part_id = r.part_id;
            const auto ev = m_host->GetPartsDatabase().EvaluateSchematicSyncStatus(si);
            syncTag = " · [" + ev.diff_summary + "]";
        }
        m_schEditRefLbl->SetLabel(Wx(r.ref + " · " + r.sheet_name + syncTag));
    }
    if (m_schEditCard) m_schEditCard->Layout();
    if (m_schEditValCtrl) m_schEditValCtrl->ChangeValue(Wx(r.value));
    if (m_schEditFpCtrl) m_schEditFpCtrl->ChangeValue(Wx(r.footprint));
    if (m_schEditLcscCtrl) m_schEditLcscCtrl->ChangeValue(Wx(r.lcsc_part));
    if (m_schEditMpnCtrl) m_schEditMpnCtrl->ChangeValue(Wx(r.mpn));
    if (m_schEditMfrCtrl) m_schEditMfrCtrl->ChangeValue(Wx(r.manufacturer));
    if (m_schEditSpecsCtrl) m_schEditSpecsCtrl->ChangeValue(Wx(r.specs));
    m_updatingSchEditor = false;
}

void LIXTEEN_PARTS_DB_DIALOG::syncEditorToSelectedSchRow()
{
    if (m_updatingSchEditor || !m_schListBox) return;
    const int sel = m_schListBox->GetSelection();
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filteredSchIndices.size()) return;
    const std::size_t rowIdx = m_filteredSchIndices[static_cast<std::size_t>(sel)];
    if (rowIdx >= m_schRows.size()) return;
    auto& r        = m_schRows[rowIdx];
    if (m_schEditValCtrl) r.value = TrimAscii(SafeUtf8(m_schEditValCtrl->GetValue()));
    if (m_schEditFpCtrl) r.footprint = TrimAscii(SafeUtf8(m_schEditFpCtrl->GetValue()));
    if (m_schEditLcscCtrl) r.lcsc_part = TrimAscii(SafeUtf8(m_schEditLcscCtrl->GetValue()));
    if (m_schEditMpnCtrl) r.mpn = TrimAscii(SafeUtf8(m_schEditMpnCtrl->GetValue()));
    if (m_schEditMfrCtrl) r.manufacturer = TrimAscii(SafeUtf8(m_schEditMfrCtrl->GetValue()));
    if (m_schEditSpecsCtrl) r.specs = TrimAscii(SafeUtf8(m_schEditSpecsCtrl->GetValue()));
    r.dirty        = true;
    m_schListBox->RefreshRow(sel);
    updateSchSummaryBadges();
}

int LIXTEEN_PARTS_DB_DIALOG::TriggerAutoMatchSchematicFromDb()
{
    if (!m_host) return 0;
    const auto& db      = m_host->GetPartsDatabase();
    int         matched = 0;

    for (auto& r : m_schRows)
    {
        if (r.exclude_from_bom) continue;
        if (r.has_stale_conflict)
        {
            const auto rm = db.MatchByValueAndFootprint(
                r.ref.empty() ? r.lib_id : r.ref, r.value, r.footprint,
                r.lcsc_part, r.mpn, r.part_id, r.specs);
            if (rm.best_match)
            {
                const auto* part = rm.best_match;
                r.lcsc_part          = part->lcsc_part;
                r.mpn                = part->mpn;
                r.manufacturer       = part->manufacturer;
                r.package_code       = part->package_code;
                r.specs              = part->specs;
                r.datasheet_url      = part->datasheet_url;
                r.purchase_url       = part->purchase_url;
                r.part_id            = part->part_id;
                r.has_stale_conflict = false;
                r.conflict_reason.clear();
                r.dirty = true;
                ++matched;
                continue;
            }
        }
        const auto* part = db.MatchBestPart(r.ref.empty() ? r.lib_id : r.ref, r.value, r.footprint, r.lcsc_part, r.mpn);
        if (!part) continue;
        bool changed = false;
        if (TrimAscii(r.footprint).empty() && !part->footprint_id.empty())
        {
            r.footprint = m_host->ProvisionDatabaseFootprintForActiveProject(part->footprint_id);
            if (r.footprint.empty()) r.footprint = part->footprint_id;
            changed = true;
        }
        if (TrimAscii(r.lcsc_part).empty() && !part->lcsc_part.empty()) { r.lcsc_part = part->lcsc_part; changed = true; }
        if (TrimAscii(r.mpn).empty() && !part->mpn.empty()) { r.mpn = part->mpn; changed = true; }
        if (TrimAscii(r.manufacturer).empty() && !part->manufacturer.empty()) { r.manufacturer = part->manufacturer; changed = true; }
        if (TrimAscii(r.package_code).empty() && !part->package_code.empty()) { r.package_code = part->package_code; changed = true; }
        if (TrimAscii(r.specs).empty() && !part->specs.empty()) { r.specs = part->specs; changed = true; }
        if (TrimAscii(r.datasheet_url).empty() && !part->datasheet_url.empty()) { r.datasheet_url = part->datasheet_url; changed = true; }
        if (r.part_id.empty() && !part->part_id.empty()) { r.part_id = part->part_id; changed = true; }
        if (changed) { r.dirty = true; ++matched; }
    }
    refreshSchematicConflictStates();
    if (m_schListBox) m_schListBox->Refresh();
    loadSelectedSchRowIntoEditor();
    updateSchSummaryBadges();
    setStatusMessage(Wx("已匹配补全 " + std::to_string(matched) + " 个器件"));
    return matched;
}

int LIXTEEN_PARTS_DB_DIALOG::TriggerForceRematchByValueAndFootprint(bool aSelectedOnly)
{
    if (!m_host) return 0;
    const auto& db = m_host->GetPartsDatabase();
    int updated = 0, fixedConflicts = 0;

    for (auto& r : m_schRows)
    {
        if (r.exclude_from_bom) continue;
        if (aSelectedOnly && !r.is_selected) continue;

        const auto rm = db.MatchByValueAndFootprint(
            r.ref.empty() ? r.lib_id : r.ref, r.value, r.footprint,
            r.lcsc_part, r.mpn, r.part_id, r.specs);
        if (!rm.best_match) continue;

        const auto* part       = rm.best_match;
        const bool  wasConflict = rm.has_stale_conflict || r.has_stale_conflict;
        bool        changed    = false;
        if (TrimAscii(r.footprint).empty() && !part->footprint_id.empty())
        {
            r.footprint = m_host->ProvisionDatabaseFootprintForActiveProject(part->footprint_id);
            if (r.footprint.empty()) r.footprint = part->footprint_id;
            changed = true;
        }
        if (r.lcsc_part != part->lcsc_part) { r.lcsc_part = part->lcsc_part; changed = true; }
        if (r.mpn != part->mpn) { r.mpn = part->mpn; changed = true; }
        if (r.manufacturer != part->manufacturer) { r.manufacturer = part->manufacturer; changed = true; }
        if (r.package_code != part->package_code) { r.package_code = part->package_code; changed = true; }
        if (r.specs != part->specs) { r.specs = part->specs; changed = true; }
        if (r.datasheet_url != part->datasheet_url) { r.datasheet_url = part->datasheet_url; changed = true; }
        if (r.purchase_url != part->purchase_url) { r.purchase_url = part->purchase_url; changed = true; }
        if (r.part_id != part->part_id) { r.part_id = part->part_id; changed = true; }
        if (changed)
        {
            r.dirty              = true;
            r.has_stale_conflict = false;
            r.conflict_reason.clear();
            ++updated;
            if (wasConflict) ++fixedConflicts;
        }
    }
    refreshSchematicConflictStates();
    if (m_schListBox) m_schListBox->Refresh();
    loadSelectedSchRowIntoEditor();
    updateSchSummaryBadges();
    std::string msg = "按 Value+封装 更新 " + std::to_string(updated) + " 个器件";
    if (fixedConflicts > 0) msg += "（修复 " + std::to_string(fixedConflicts) + " 处冲突）";
    setStatusMessage(Wx(msg));
    return updated;
}

void LIXTEEN_PARTS_DB_DIALOG::propagateSelectedValueGroup()
{
    if (!m_schListBox) return;
    const int sel = m_schListBox->GetSelection();
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filteredSchIndices.size()) return;
    const auto        src    = m_schRows[m_filteredSchIndices[static_cast<std::size_t>(sel)]];
    const std::string srcPfx = ExtractRefPrefix(src.ref);
    const std::string srcVal = library::NormalizeComponentValueToken(src.value);
    if (srcVal.empty()) return;

    int cnt = 0;
    for (auto& r : m_schRows)
    {
        if (ExtractRefPrefix(r.ref) == srcPfx &&
            library::NormalizeComponentValueToken(r.value) == srcVal)
        {
            r.footprint = src.footprint; r.lcsc_part = src.lcsc_part; r.mpn = src.mpn;
            r.manufacturer = src.manufacturer; r.package_code = src.package_code;
            r.specs = src.specs; r.part_id = src.part_id; r.dirty = true;
            ++cnt;
        }
    }
    m_schListBox->Refresh();
    updateSchSummaryBadges();
    setStatusMessage(Wx("已同值联动 " + std::to_string(cnt) + " 个器件"));
}

void LIXTEEN_PARTS_DB_DIALOG::pickFootprintForSelectedSchRow()
{
    if (!m_host || !m_schListBox) return;
    const int sel = m_schListBox->GetSelection();
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filteredSchIndices.size()) return;
    const std::size_t initRowIdx = m_filteredSchIndices[static_cast<std::size_t>(sel)];
    if (initRowIdx >= m_schRows.size()) return;

    const auto&       srcRow     = m_schRows[initRowIdx];
    const std::string rowUuid    = srcRow.uuid;
    const std::string initFp     = srcRow.footprint;
    const std::string ctxPayload = "@LIXTEEN_CTX:" + nlohmann::json({
        {"ref", srcRow.ref},
        {"lib_id", srcRow.lib_id},
        {"value", srcRow.value},
        {"footprint", srcRow.footprint},
        {"pin_count", srcRow.pin_count}
    }).dump();

    LIXTEEN_PARTS_DB_DIALOG picker(this, m_host, Mode::FootprintPicker, initFp, ctxPayload);
    if (picker.ShowModal() == wxID_OK && !picker.GetSelectedFootprintResult().empty())
    {
        std::size_t liveRowIdx = m_schRows.size();
        if (!rowUuid.empty())
        {
            for (std::size_t i = 0; i < m_schRows.size(); ++i)
            {
                if (m_schRows[i].uuid == rowUuid)
                {
                    liveRowIdx = i;
                    break;
                }
            }
        }
        else if (initRowIdx < m_schRows.size())
        {
            liveRowIdx = initRowIdx;
        }
        if (liveRowIdx >= m_schRows.size()) return;

        auto& r     = m_schRows[liveRowIdx];
        r.footprint = picker.GetSelectedFootprintResult();
        r.dirty     = true;
        loadSelectedSchRowIntoEditor();
        for (std::size_t v = 0; v < m_filteredSchIndices.size(); ++v)
        {
            if (m_filteredSchIndices[v] == liveRowIdx)
            {
                m_schListBox->RefreshRow(static_cast<int>(v));
                break;
            }
        }
        updateSchSummaryBadges();
        setStatusMessage(Wx("已为 " + r.ref + " 选定封装: " + r.footprint));
    }
}

void LIXTEEN_PARTS_DB_DIALOG::matchLibraryPartForSelectedSchRow()
{
    if (!m_host || !m_schListBox) return;
    const int sel = m_schListBox->GetSelection();
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filteredSchIndices.size()) return;
    const std::size_t initRowIdx = m_filteredSchIndices[static_cast<std::size_t>(sel)];
    if (initRowIdx >= m_schRows.size()) return;

    const std::string rowUuid = m_schRows[initRowIdx].uuid;
    const auto&       r       = m_schRows[initRowIdx];

    const auto rm = m_host->GetPartsDatabase().MatchByValueAndFootprint(
        r.ref.empty() ? r.lib_id : r.ref, r.value, r.footprint,
        r.lcsc_part, r.mpn, r.part_id, r.specs);

    auto applyChosenPart = [this, rowUuid, initRowIdx](const library::PartRecord& chosen) {
        if (!m_host || IsBeingDeleted()) return;
        std::size_t liveRowIdx = m_schRows.size();
        if (!rowUuid.empty())
        {
            for (std::size_t i = 0; i < m_schRows.size(); ++i)
            {
                if (m_schRows[i].uuid == rowUuid)
                {
                    liveRowIdx = i;
                    break;
                }
            }
        }
        else if (initRowIdx < m_schRows.size())
        {
            liveRowIdx = initRowIdx;
        }
        if (liveRowIdx >= m_schRows.size()) return;

        auto& row = m_schRows[liveRowIdx];
        if (TrimAscii(row.footprint).empty() && !chosen.footprint_id.empty())
        {
            row.footprint = m_host->ProvisionDatabaseFootprintForActiveProject(chosen.footprint_id);
            if (row.footprint.empty()) row.footprint = chosen.footprint_id;
        }
        row.lcsc_part          = chosen.lcsc_part;
        row.mpn                = chosen.mpn;
        row.manufacturer       = chosen.manufacturer;
        row.package_code       = chosen.package_code;
        row.specs              = chosen.specs;
        row.datasheet_url      = chosen.datasheet_url;
        row.purchase_url       = chosen.purchase_url;
        row.part_id            = chosen.part_id;
        row.has_stale_conflict = false;
        row.conflict_reason.clear();
        row.dirty = true;
        loadSelectedSchRowIntoEditor();
        if (m_schListBox)
        {
            for (std::size_t v = 0; v < m_filteredSchIndices.size(); ++v)
            {
                if (m_filteredSchIndices[v] == liveRowIdx)
                {
                    m_schListBox->RefreshRow(static_cast<int>(v));
                    break;
                }
            }
        }
        updateSchSummaryBadges();
        setStatusMessage(Wx("已匹配 " + row.ref + " → " + chosen.lcsc_part));
    };

    if (rm.multiple_ratings_ambiguous && rm.candidates.size() > 1 && m_schEditMatchBtn)
    {
        std::vector<LixteenMenuEntry> items;
        const size_t nCands = (std::min<size_t>)(rm.candidates.size(), 10);
        for (size_t i = 0; i < nCands; ++i)
        {
            const auto* c = rm.candidates[i];
            if (!c) continue;
            library::PartRecord candCopy = *c;
            LixteenMenuEntry e;
            e.label        = Wx(candCopy.value + "  |  " + candCopy.specs);
            e.shortcutHint = Wx(candCopy.lcsc_part);
            e.action       = [candCopy, applyChosenPart]() { applyChosenPart(candCopy); };
            items.push_back(std::move(e));
        }
        ShowLixteenPopupMenu(m_schEditMatchBtn, items, wxPoint(0, m_schEditMatchBtn->GetSize().y + 2));
        return;
    }

    if (!rm.best_match)
    {
        setStatusMessage(Wx("未找到精确匹配「" + r.value + " + " + r.footprint + "」"), true);
        return;
    }
    const library::PartRecord bestCopy = *rm.best_match;
    applyChosenPart(bestCopy);
}

void LIXTEEN_PARTS_DB_DIALOG::toggleDensityForSelectedSchRow()
{
    if (!m_host || !m_schListBox) return;
    const int sel = m_schListBox->GetSelection();
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filteredSchIndices.size()) return;
    auto& r = m_schRows[m_filteredSchIndices[static_cast<std::size_t>(sel)]];
    if (TrimAscii(r.footprint).empty())
    {
        setStatusMessage(Wx("请先指定封装"), true);
        return;
    }
    const std::string curTier = library::ExtractFootprintDensityTier(r.footprint);
    const std::string newTier = (curTier == "HD") ? "N" : "HD";
    const std::string toggled = library::ApplyFootprintDensitySuffix(r.footprint, newTier);
    const std::string prov    = m_host->ProvisionDatabaseFootprintForActiveProject(toggled);
    r.footprint               = !prov.empty() ? prov : toggled;
    r.dirty                   = true;
    loadSelectedSchRowIntoEditor();
    m_schListBox->RefreshRow(sel);
    updateSchSummaryBadges();
    setStatusMessage(Wx("已切换 " + r.ref + " 封装为 " + r.footprint));
}

void LIXTEEN_PARTS_DB_DIALOG::toggleDnpForSelectedSchRow()
{
    if (!m_schListBox) return;
    const int sel = m_schListBox->GetSelection();
    if (sel < 0 || static_cast<std::size_t>(sel) >= m_filteredSchIndices.size()) return;
    auto& r = m_schRows[m_filteredSchIndices[static_cast<std::size_t>(sel)]];
    r.dnp   = !r.dnp;
    r.dirty = true;
    m_schListBox->RefreshRow(sel);
    updateSchSummaryBadges();
}

bool LIXTEEN_PARTS_DB_DIALOG::ApplySchematicChangesToEditor(bool aSyncToPcb)
{
    if (!m_host) return false;
    nlohmann::json updates = nlohmann::json::array();
    for (auto& r : m_schRows)
    {
        if (!r.dirty) continue;
        std::string resolvedFp = r.footprint;
        if (!resolvedFp.empty() && resolvedFp.find(':') == std::string::npos)
        {
            const std::string prov = m_host->ProvisionDatabaseFootprintForActiveProject(resolvedFp);
            if (!prov.empty()) { resolvedFp = prov; r.footprint = prov; }
        }
        updates.push_back({
            {"uuid", r.uuid}, {"ref", r.ref}, {"value", r.value}, {"footprint", resolvedFp},
            {"lcsc_part", r.lcsc_part}, {"mpn", r.mpn}, {"manufacturer", r.manufacturer},
            {"package_code", r.package_code}, {"specs", r.specs}, {"part_id", r.part_id},
            {"dnp", r.dnp}, {"exclude_from_bom", r.exclude_from_bom},
        });
    }

    if (!updates.empty())
    {
        int n = 0;
        if (!m_host->BatchUpdateActiveSchematicComponentsJson(updates, "Lixteen 批量更新原理图参数", &n))
        {
            setStatusMessage(Wx("请确保原理图已打开"), true);
            return false;
        }
        int wbCount = 0;
        if (m_schAutoWritebackToDb) wbCount = WritebackDirtyOrSelectedSchematicToDb(false);
        for (auto& r : m_schRows) r.dirty = false;
        if (m_schListBox) m_schListBox->Refresh();
        if (wbCount > 0) rebuildPartList();
        loadSelectedSchRowIntoEditor();
        updateSchSummaryBadges();
        setStatusMessage(Wx("已提交 " + std::to_string(n) + " 项修改"));
    }

    if (aSyncToPcb)
        m_host->RunEditorAction(FRAME_SCH, "common.Control.updatePcbFromSchematic", true);
    return true;
}

void LIXTEEN_PARTS_DB_DIALOG::SetAutoWritebackToDbEnabled(bool aEnabled)
{
    m_schAutoWritebackToDb = aEnabled;
    if (m_schWritebackToggleBtn) m_schWritebackToggleBtn->SetActive(aEnabled);
}

int LIXTEEN_PARTS_DB_DIALOG::WritebackDirtyOrSelectedSchematicToDb(bool aAllNonExcluded)
{
    if (!m_host) return 0;
    std::vector<std::size_t> targets;
    for (std::size_t i = 0; i < m_schRows.size(); ++i)
    {
        if (m_schRows[i].exclude_from_bom) continue;
        if (aAllNonExcluded || m_schRows[i].dirty) targets.push_back(i);
    }
    if (targets.empty() && m_schListBox)
    {
        const int sel = m_schListBox->GetSelection();
        if (sel >= 0 && static_cast<std::size_t>(sel) < m_filteredSchIndices.size())
            targets.push_back(m_filteredSchIndices[static_cast<std::size_t>(sel)]);
    }

    int written = 0;
    for (std::size_t idx : targets)
    {
        auto& r = m_schRows[idx];
        library::SchematicComponentSyncInput si;
        si.ref = r.ref; si.lib_id = r.lib_id; si.value = r.value; si.footprint = r.footprint;
        si.lcsc_part = r.lcsc_part; si.mpn = r.mpn; si.manufacturer = r.manufacturer;
        si.package_code = r.package_code; si.specs = r.specs; si.part_id = r.part_id;
        std::string newPartId;
        int         newRev = 1;
        if (m_host->GetPartsDatabase().WritebackFromSchematicComponent(si, &newPartId, &newRev, nullptr))
        {
            if (!newPartId.empty()) r.part_id = newPartId;
            ++written;
        }
    }
    loadSelectedSchRowIntoEditor();
    return written;
}

bool LIXTEEN_PARTS_DB_DIALOG::ExportVerifiedSchematicBomCsv(const std::filesystem::path& aCsvPath,
                                                            bool                         aJlcpcbFormat)
{
    if (!m_host) return false;
    if (m_schRows.empty()) reloadSchematicRows();
    std::vector<fab::FabComponentInput> inputs;
    inputs.reserve(m_schRows.size());
    for (const auto& r : m_schRows)
    {
        fab::FabComponentInput ci;
        ci.ref = r.ref; ci.value = r.value; ci.footprint = r.footprint;
        ci.lcsc_part = r.lcsc_part; ci.mpn = r.mpn; ci.manufacturer = r.manufacturer;
        ci.specs = r.specs; ci.datasheet_url = r.datasheet_url; ci.purchase_url = r.purchase_url;
        ci.dnp = r.dnp; ci.exclude_from_bom = r.exclude_from_bom;
        inputs.push_back(std::move(ci));
    }

    (void)fab::EnrichBomInputsFromDatabase(inputs, m_host->GetPartsDatabase(), true);
    const auto        prof     = aJlcpcbFormat ? fab::FabVendorProfile::Jlcpcb : fab::FabVendorProfile::Generic;
    const auto        rows     = fab::BuildNormalizedBomRows(inputs, prof, true);
    if (wxString(aCsvPath.extension().wstring()).CmpNoCase(".xlsx") == 0)
        return fab::WriteBomXlsx(aCsvPath, rows, prof);
    const std::string csvBytes = fab::FormatBomCsvUtf8Bom(rows, prof);

    std::error_code ec;
    if (aCsvPath.has_parent_path()) std::filesystem::create_directories(aCsvPath.parent_path(), ec);
    std::ofstream ofs(aCsvPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(csvBytes.data(), static_cast<std::streamsize>(csvBytes.size()));
    return ofs.good();
}

void LIXTEEN_PARTS_DB_DIALOG::promptExportPrecisionBom()
{
    if (!m_host || !m_exportBomBtn) return;
    auto doExport = [this](bool isJlc) {
        wxFileDialog dlg(this, Wx(isJlc ? "保存嘉立创 BOM" : "保存通用采购 BOM"),
                         wxEmptyString,
                         Wx(isJlc ? "Lixteen_BOM_JLCPCB" : "Lixteen_BOM_Detail"),
                         Wx("CSV 文件 (*.csv)|*.csv|Excel 工作簿 (*.xlsx)|*.xlsx"),
                         wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dlg.ShowModal() != wxID_OK) return;
        const auto path = AssemblySavePath(this, dlg, dlg.GetFilterIndex() == 1 ? L".xlsx" : L".csv");
        if (path.empty()) return;
        if (ExportVerifiedSchematicBomCsv(path, isJlc))
            setStatusMessage(Wx("已导出 BOM 文件 ") + wxString::FromUTF8(lixteen::util::PathToUtf8(path.filename())));
        else
            setStatusMessage(Wx("BOM 导出失败，请检查保存路径或文件占用情况。"));
    };
    std::vector<LixteenMenuEntry> items;
    {
        LixteenMenuEntry e;
        e.label  = Wx("导出嘉立创 SMT BOM (自动合并 N/_HD)...");
        e.action = [doExport]() { doExport(true); };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("导出通用采购 BOM (自动合并 N/_HD)...");
        e.action = [doExport]() { doExport(false); };
        items.push_back(std::move(e));
    }
    ShowLixteenPopupMenu(m_exportBomBtn, items, wxPoint(0, m_exportBomBtn->GetSize().y + 2));
}

void LIXTEEN_PARTS_DB_DIALOG::promptImportOrExportCatalog()
{
    if (!m_host || !m_ioJsonBtn) return;
    std::vector<LixteenMenuEntry> items;
    {
        LixteenMenuEntry e;
        e.label  = Wx("导入 JSON 备份...");
        e.action = [this]() {
            if (!m_host) return;
            wxFileDialog dlg(this, Wx("导入数据库 JSON"), wxEmptyString, wxEmptyString,
                             Wx("JSON 文件 (*.json)|*.json"), wxFD_OPEN | wxFD_FILE_MUST_EXIST);
            if (dlg.ShowModal() == wxID_OK)
            {
                int cnt = 0;
                std::string err;
                if (m_host->GetPartsDatabase().ImportCatalogJson(std::filesystem::path(dlg.GetPath().wc_str()), &cnt, &err))
                {
                    RefreshDatabaseViews();
                    setStatusMessage(Wx("已导入 " + std::to_string(cnt) + " 条记录"));
                }
            }
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("导出 JSON 备份...");
        e.action = [this]() {
            if (!m_host) return;
            wxFileDialog dlg(this, Wx("导出数据库 JSON"), wxEmptyString,
                             Wx("lixteen_parts_db_backup.json"),
                             Wx("JSON 文件 (*.json)|*.json"), wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
            if (dlg.ShowModal() == wxID_OK &&
                m_host->GetPartsDatabase().ExportCatalogJson(std::filesystem::path(dlg.GetPath().wc_str()), false))
                setStatusMessage(Wx("已导出 JSON 备份"));
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("导出全库器件清单 CSV...");
        e.action = [this]() {
            if (!m_host) return;
            wxFileDialog dlg(this, Wx("导出器件清单 CSV"), wxEmptyString,
                             Wx("Lixteen_Parts_Catalog.csv"),
                             Wx("CSV 文件 (*.csv)|*.csv"), wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
            if (dlg.ShowModal() == wxID_OK &&
                m_host->GetPartsDatabase().ExportPartsCsvUtf8Bom(std::filesystem::path(dlg.GetPath().wc_str())))
                setStatusMessage(Wx("已导出器件清单 CSV"));
        };
        items.push_back(std::move(e));
    }
    {
        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(std::move(sep));
    }
    {
        LixteenMenuEntry e;
        e.label  = Wx("导出便携整库包 (.lxlib.zip)...");
        e.action = [this]() {
            if (!m_host) return;
            wxFileDialog dlg(this, Wx("导出便携整库包"), wxEmptyString,
                             Wx("Lixteen_Library_Bundle.lxlib.zip"),
                             Wx("Lixteen 便携库包 (*.lxlib.zip;*.zip)|*.lxlib.zip;*.zip"),
                             wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
            if (dlg.ShowModal() == wxID_OK)
            {
                std::string err;
                if (m_host->GetPartsDatabase().ExportPortableLibraryBundleZip(
                        std::filesystem::path(dlg.GetPath().wc_str()), m_host->GetUserLibraryRoot(), &err))
                    setStatusMessage(Wx("已导出便携库包 (.lxlib.zip)"));
                else
                    setStatusMessage(Wx("导出失败: " + err), true);
            }
        };
        items.push_back(std::move(e));
    }
    ShowLixteenPopupMenu(m_ioJsonBtn, items, wxPoint(0, m_ioJsonBtn->GetSize().y + 2));
}

}  // namespace lixteen::wb
