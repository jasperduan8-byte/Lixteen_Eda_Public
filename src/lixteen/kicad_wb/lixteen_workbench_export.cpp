#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_pdf_export_dialog.h"
#include "kicad_wb/lixteen_sequoia_confirm.h"
#include "kicad_wb/lixteen_settings_widgets.h"
#include "lixteen/agent/agent_core.h"
#include "kicad_wb/assembly_save_path.h"
#include "lixteen/fab/assembly_tables.h"
#include "lixteen/fab/pdf_merger.h"
#include "lixteen/fab/smt_rotation_db.h"
#include "lixteen/library/naming_standard.h"
#include <wx/utils.h>
#include "lixteen/fab/altium_exporter.h"
#include "lixteen/pcb/component_dnp_policy.h"

#include <wx/utils.h>

using namespace lixteen::wb::host_detail;

namespace
{

void AppendFabComponentsFromJsonArray(const nlohmann::json& aArr,
                                      std::vector<lixteen::fab::FabComponentInput>& aOutComps)
{
    if (!aArr.is_array())
    {
        return;
    }
    for (const auto& c : aArr)
    {
        if (!c.is_object())
        {
            continue;
        }
        lixteen::fab::FabComponentInput item;
        item.ref              = c.value("ref", std::string());
        item.value            = c.value("value", std::string());
        item.footprint        = c.value("footprint", std::string());
        item.lcsc_part        = c.value("lcsc_part", std::string());
        item.mpn              = c.value("mpn", std::string());
        item.manufacturer     = c.value("manufacturer", std::string());
        item.specs            = c.value("specs", std::string());
        item.layer            = c.value("layer", std::string("F.Cu"));
        item.x_mm             = c.value("x_mm", 0.0);
        item.y_mm             = c.value("y_mm", 0.0);
        item.rotation_deg     = c.value("rotation_deg", 0.0);
        item.is_smd           = c.value("is_smd", false);
        item.is_tht           = c.value("is_tht", false);
        item.dnp              = c.value("dnp", false) || lixteen::pcb::IsComponentValueMarkedNc(item.value);
        item.exclude_from_bom = c.value("exclude_from_bom", false) || item.dnp;
        item.exclude_from_board = c.value("exclude_from_board", false);
        item.exclude_from_pos = c.value("exclude_from_pos", false);
        aOutComps.push_back(std::move(item));
    }
}

void MergeSchematicBomAttrsIntoFabComponents(
    const nlohmann::json& aSchArr,
    std::vector<lixteen::fab::FabComponentInput>& aComps)
{
    if (!aSchArr.is_array())
    {
        return;
    }
    std::map<std::string, nlohmann::json> schByRef;
    for (const auto& s : aSchArr)
    {
        if (s.is_object())
        {
            const std::string ref = s.value("ref", std::string());
            if (!ref.empty())
            {
                schByRef[ref] = s;
            }
        }
    }
    for (auto& comp : aComps)
    {
        const auto itSch = schByRef.find(comp.ref);
        if (itSch == schByRef.end())
        {
            continue;
        }
        const auto&       s      = itSch->second;
        const std::string schVal = s.value("value", std::string());
        const std::string schFp  = s.value("footprint", std::string());
        const bool valChangedOnSch = !schVal.empty() &&
            lixteen::library::NormalizeComponentValueToken(schVal) !=
                lixteen::library::NormalizeComponentValueToken(comp.value);
        const bool fpChangedOnSch = !schFp.empty() && !comp.footprint.empty() &&
            lixteen::library::NormalizeBomBasePackage(schFp, false) !=
                lixteen::library::NormalizeBomBasePackage(comp.footprint, false);

        if (!schVal.empty())
        {
            comp.value = schVal;
        }
        if (!schFp.empty() && fpChangedOnSch)
        {
            comp.footprint = schFp;
        }

        // Schematic is authoritative for SKU attributes: if schematic value/footprint diverged or cleared
        // a stale LCSC, overwrite PCB's stale LCSC instead of keeping it via one-way non-empty fallback!
        const std::string schLcsc  = s.value("lcsc_part", std::string());
        const std::string schMpn   = s.value("mpn", std::string());
        const std::string schMfr   = s.value("manufacturer", std::string());
        const std::string schSpecs = s.value("specs", std::string());
        if (valChangedOnSch || fpChangedOnSch || !schLcsc.empty() || !schMpn.empty())
        {
            comp.lcsc_part    = schLcsc;
            comp.mpn          = schMpn;
            comp.manufacturer = schMfr;
            comp.specs        = schSpecs;
        }

        // Two-way DNP / NC synchronization (unlatches stale PCB FP_DNP when schematic cleared DNP)
        const bool schValNc   = lixteen::pcb::IsComponentValueMarkedNc(comp.value);
        const bool schDnp     = s.value("dnp", false) || schValNc;
        comp.dnp              = schDnp;
        comp.exclude_from_bom = s.value("exclude_from_bom", false) || schDnp;
        comp.exclude_from_pos = schDnp || comp.exclude_from_pos;
    }
}

}  // namespace

bool LIXTEEN_WORKBENCH_HOST::ExportManufacturingPackage(
    const std::string& aProfile,
    const std::string& aOutputDirOverride,
    bool aRefillZones,
    bool aSmdOnlyCpl,
    bool aExcludeDnp,
    std::string& aOutResultJson,
    std::string& aOutError)
{
    aOutResultJson.clear();
    aOutError.clear();

    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutError = "当前未打开工程，无法导出制板生产包。";
        return false;
    }

    if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        aOutError = "当前工程未找到可用的 PCB 文件或无法打开 PCB 编辑器。";
        return false;
    }

    const auto        profile    = lixteen::fab::ParseVendorProfile(aProfile);
    const std::string slug(lixteen::fab::VendorProfileSlug(profile));
    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    std::string projStem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (projStem.empty())
    {
        projStem = "project";
    }

    std::filesystem::path outDir;
    if (aOutputDirOverride.empty())
    {
        outDir = projDir / "fab_output" / slug;
    }
    else
    {
        std::filesystem::path rawOut(wxString::FromUTF8(aOutputDirOverride).wc_str());
        outDir = rawOut.is_absolute() ? rawOut : (projDir / rawOut);
    }

    // Keep stale drills and optional documents from previous exports out of this run.
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    outDir /= "fab-" + slug + "-" + lixteen::agent::GenerateSessionTokenHex(6);
    const std::filesystem::path gerberDir = outDir / "gerbers";
    if (ec || !std::filesystem::create_directory(outDir, ec) ||
        !std::filesystem::create_directory(gerberDir, ec))
    {
        aOutError = "无法创建输出目录: " + PathToUtf8(gerberDir);
        return false;
    }

    const nlohmann::json fabReq = {
        {"output_dir", PathToUtf8(gerberDir)},
        {"protel_extensions", profile == lixteen::fab::FabVendorProfile::Jlcpcb},
        {"create_gerber_job", profile == lixteen::fab::FabVendorProfile::Generic},
        {"refill_zones", aRefillZones},
    };

    std::string mailPayload = "LIXTEEN_EXPORT_FAB:" + fabReq.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                         mailPayload, m_managerFrame);

    const nlohmann::json pcbReply = nlohmann::json::parse(mailPayload, nullptr, false);
    if (!pcbReply.is_object() || !pcbReply.value("ok", false))
    {
        aOutError = pcbReply.is_object()
                        ? pcbReply.value("error", std::string("PCB 引擎 Gerber/Drill 导出失败。"))
                        : std::string("PCB 引擎未返回有效的制板导出响应。");
        return false;
    }

    std::vector<std::pair<std::string, std::string>> archiveEntries;
    int gerberCount = 0;
    int drillCount  = 0;

    auto collectFiles = [&](const char* key, bool drill)
    {
        if (!pcbReply.contains(key) || !pcbReply[key].is_array())
            return false;
        for (const auto& entry : pcbReply[key])
        {
            if (!entry.is_string())
                return false;
            const auto path = PathFromUtf8(entry.get<std::string>());
            const auto size = std::filesystem::file_size(path, ec);
            if (ec || !size)
                return false;
            auto bytes = ReadWholeTextFile(path);
            if (bytes.size() != size)
                return false;
            archiveEntries.emplace_back(PathToUtf8(path.filename()), std::move(bytes));
            if (!drill)
                ++gerberCount;
            else if (path.extension() == ".drl" || path.extension() == ".DRL")
                ++drillCount;
        }
        return true;
    };
    if (!collectFiles("gerber_files", false) || !gerberCount || !collectFiles("drill_files", true))
    {
        aOutError = "Gerber 或钻孔文件清单缺失、文件为空或未能完整回读，已停止打包。";
        return false;
    }

    const std::filesystem::path zipPath = outDir / PathFromUtf8(projStem + "_Gerber_Drill.zip");
    std::string zipErr;
    if (!lixteen::fab::WriteZipArchive(zipPath, archiveEntries, &zipErr))
    {
        aOutError = zipErr.empty() ? "打包 Gerber ZIP 失败。" : zipErr;
        return false;
    }

    std::vector<lixteen::fab::FabComponentInput> comps;
    if (pcbReply.contains("components"))
    {
        AppendFabComponentsFromJsonArray(pcbReply["components"], comps);
    }

    std::vector<lixteen::fab::FabComponentInput> expected;
    bool schematicAvailable = false;
    // Merge latest schematic BOM attributes so parameter edits reflect even before ECO re-sync
    // Restoring a PCB session does not instantiate the schematic player.
    // Resolve the active project's actual schematic before comparing sets.
    // Never create an empty schematic for a board-only project.
    const wxString sourceSch = m_managerFrame->SchFileName();
    if (LoadedPlayer(FRAME_SCH) || (!sourceSch.empty() && wxFileExists(sourceSch)))
    {
        nlohmann::json schArr;
        if (ListActiveSchematicComponentsJson(schArr) && schArr.is_array())
        {
            schematicAvailable = true;
            AppendFabComponentsFromJsonArray(schArr, expected);
            MergeSchematicBomAttrsIntoFabComponents(schArr, comps);
        }
    }

    auto& partsDb = GetPartsDatabase();
    lixteen::library::PartsDatabase::SetGlobalActiveInstance(&partsDb);

    lixteen::fab::FabBomEnrichReport enrichReport;
    (void)lixteen::fab::EnrichBomInputsFromDatabase(comps, partsDb, false, &enrichReport);

    const auto bomRows      = lixteen::fab::BuildNormalizedBomRows(comps, profile, aExcludeDnp);
    const std::string bomCsv = lixteen::fab::FormatBomCsvUtf8Bom(bomRows, profile);
    const std::string cplCsv = lixteen::fab::FormatCplCsvUtf8Bom(comps, profile, aSmdOnlyCpl, aExcludeDnp);
    const int smtCompensatedCount =
        (profile == lixteen::fab::FabVendorProfile::Jlcpcb)
            ? lixteen::fab::CountJlcpcbRotationCompensatedComponents(comps, aSmdOnlyCpl, aExcludeDnp)
            : 0;

    const std::filesystem::path bomPath = outDir / PathFromUtf8(projStem + "_BOM_" + slug + ".csv");
    const std::filesystem::path cplPath = outDir / PathFromUtf8(projStem + "_CPL_" + slug + ".csv");
    WriteWholeTextFile(bomPath, bomCsv);
    WriteWholeTextFile(cplPath, cplCsv);

    int bomTotalParts = 0;
    for (const auto& row : bomRows)
    {
        bomTotalParts += row.quantity;
    }

    int cplRowCount = 0;
    for (std::size_t idx = 0; idx < cplCsv.size(); ++idx)
    {
        if (cplCsv[idx] == '\n')
        {
            ++cplRowCount;
        }
    }
    if (cplRowCount > 0)
    {
        --cplRowCount;  // subtract header row
    }

    nlohmann::json mismatchArr = nlohmann::json::array();
    for (const auto& w : enrichReport.sku_mismatch_warnings)
    {
        mismatchArr.push_back({
            {"ref", w.ref},
            {"value", w.schematic_value},
            {"footprint", w.schematic_footprint},
            {"stale_lcsc", w.stale_lcsc},
            {"resolved_lcsc", w.resolved_lcsc},
            {"message", w.message},
        });
    }

    std::error_code szEc;
    const auto zipSize = std::filesystem::file_size(zipPath, szEc);

    const auto check = schematicAvailable
        ? lixteen::fab::CheckAssembly(expected, comps, bomRows, aSmdOnlyCpl, aExcludeDnp)
        : lixteen::fab::AssemblyCheck{};
    const bool assemblyOk = schematicAvailable && check.verified && mismatchArr.empty() &&
                            check.review_refs.empty();
    const auto reviewPath = outDir / PathFromUtf8(projStem + "_assembly_check_" + slug + ".json");
    const nlohmann::json resultObj = {
        {"ok", true},
        {"profile", slug},
        {"release_ready", false}, // File export is not electrical or DFM sign-off.
        {"assembly_check_passed", assemblyOk},
        {"schematic_available", schematicAvailable},
        {"assembly_check_status", !schematicAvailable ? "not_checked" : assemblyOk ? "verified" : "needs_review"},
        {"missing_refs", check.missing_refs}, {"extra_refs", check.extra_refs},
        {"duplicate_refs", check.duplicate_refs}, {"missing_bom_refs", check.missing_bom},
        {"extra_bom_refs", check.extra_bom}, {"invalid_quantity_rows", check.invalid_quantity_rows},
        {"missing_cpl_refs", check.missing_cpl}, {"excluded_refs", check.excluded_refs},
        {"manual_refs", check.manual_refs}, {"review_refs", check.review_refs},
        {"assembly_check_path", PathToUtf8(reviewPath)},
        {"output_dir", PathToUtf8(outDir)},
        {"gerber_dir", PathToUtf8(gerberDir)},
        {"zip_path", PathToUtf8(zipPath)},
        {"zip_size_bytes", szEc ? 0ULL : static_cast<unsigned long long>(zipSize)},
        {"gerber_file_count", gerberCount},
        {"drill_file_count", drillCount},
        {"has_vcut_gerber", pcbReply.value("has_vcut_gerber", false)},
        {"bom_csv_path", PathToUtf8(bomPath)},
        {"bom_group_count", static_cast<int>(bomRows.size())},
        {"bom_total_parts", bomTotalParts},
        {"cpl_csv_path", PathToUtf8(cplPath)},
        {"cpl_component_count", cplRowCount},
        {"smt_rotation_compensated_count", smtCompensatedCount},
        {"sku_mismatch_count", static_cast<int>(enrichReport.sku_mismatch_warnings.size())},
        {"sku_mismatch_warnings", std::move(mismatchArr)},
        {"board_width_mm", pcbReply.value("board_width_mm", 0.0)},
        {"board_height_mm", pcbReply.value("board_height_mm", 0.0)},
        {"copper_layers", pcbReply.value("copper_layers", 2)},
    };
    const std::string reviewText = resultObj.dump(2);
    WriteWholeTextFile(reviewPath, reviewText);
    if (ReadWholeTextFile(reviewPath) != reviewText || ReadWholeTextFile(bomPath) != bomCsv ||
        ReadWholeTextFile(cplPath) != cplCsv)
    {
        aOutError = "制造清单写入或回读校验失败，请检查目录权限与剩余空间。";
        return false;
    }
    aOutResultJson = resultObj.dump();

    lixteen::workbench::FocusTarget fabTarget;
    fabTarget.document = lixteen::workbench::DocumentKind::Pcb;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        "fab_package_exported",
        (!schematicAvailable ? "仅导出草稿，原理图不可用，装配未核对 (" :
            assemblyOk ? "制板与贴片包已导出 (" : "仅导出草稿，装配核对未通过 (") + slug + ")",
        "Gerber+Drill ZIP (" + std::to_string(gerberCount + drillCount) +
            " 文件): " + PathToUtf8(zipPath) +
            " | BOM (" + std::to_string(bomRows.size()) + " 组 / " +
            std::to_string(bomTotalParts) + " 颗): " + PathToUtf8(bomPath) +
            " | CPL (" + std::to_string(cplRowCount) + " 颗 · Pin-1/B.Cu 极性角校准 " +
            std::to_string(smtCompensatedCount) + " 颗): " + PathToUtf8(cplPath),
        fabTarget);

    if (!enrichReport.sku_mismatch_warnings.empty())
    {
        std::string warnSummary;
        const std::size_t maxShow = std::min<std::size_t>(enrichReport.sku_mismatch_warnings.size(), 4);
        for (std::size_t wi = 0; wi < maxShow; ++wi)
        {
            if (wi > 0) warnSummary += " ; ";
            warnSummary += enrichReport.sku_mismatch_warnings[wi].message;
        }
        if (enrichReport.sku_mismatch_warnings.size() > maxShow)
        {
            warnSummary += " 等共 " + std::to_string(enrichReport.sku_mismatch_warnings.size()) + " 项";
        }
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Warning,
            "fab_bom_sku_mismatch_guarded",
            "BOM 料号防错门禁拦截到 " + std::to_string(enrichReport.sku_mismatch_warnings.size()) + " 项陈旧料号冲突",
            warnSummary,
            fabTarget);
    }

    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ShowManufacturingExportModal(bool aAutoCancelForTest,
                                                          bool* aOutZeroLegacyControls)
{
    if (aOutZeroLegacyControls)
    {
        *aOutZeroLegacyControls = false;
    }
    if (!m_managerFrame)
    {
        return false;
    }
    if (!aAutoCancelForTest && !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开一个包含 PCB 的工程，再导出制板与贴片包。"),
                     wxString::FromUTF8("一键制板包"),
                     wxOK | wxICON_INFORMATION, m_managerFrame);
        return false;
    }

    const std::string defaultDir = m_managerFrame->IsProjectActive()
        ? PathToUtf8(std::filesystem::path(m_managerFrame->Prj().GetProjectPath().wc_str()) / "fab_output")
        : PathToUtf8(std::filesystem::temp_directory_path() / "fab_output");

    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_uiPrefs.dark_ui);
    wxDialog dlg(m_managerFrame, wxID_ANY,
                 wxString::FromUTF8("一键导出制板与贴片生产包 (Gerber + Drill + BOM + CPL + 图纸)"),
                 wxDefaultPosition, wxDefaultSize,
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetBackgroundColour(pal.chromeBg);
    dlg.SetEscapeId(wxID_CANCEL);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, m_uiPrefs.dark_ui);

    auto* root = new wxBoxSizer(wxVERTICAL);

    auto* headerRow = new wxBoxSizer(wxHORIZONTAL);
    auto* titleLbl  = new wxStaticText(&dlg, wxID_ANY,
                                       wxString::FromUTF8("一键导出制板与贴片生产包"));
    LixteenSetWindowFontRole(titleLbl, LIXTEEN_FONT_ROLE::DIALOG_TITLE);
    titleLbl->SetBackgroundColour(pal.chromeBg);
    titleLbl->SetForegroundColour(pal.textPrimary);
    headerRow->Add(titleLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(10));

    auto* fabBadge = new lixteen::wb::MacStatusBadge(
        &dlg, wxString::FromUTF8("Gerber · Drill · BOM · CPL"),
        lixteen::wb::MacBadgeTone::Accent, true);
    fabBadge->SetBackgroundColour(pal.chromeBg);
    fabBadge->ApplyTheme(m_uiPrefs.dark_ui);
    headerRow->Add(fabBadge, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(headerRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(16));

    // Profile & output path card
    auto* profileCard = new lixteen::wb::MacCardPanel(&dlg, 12);
    profileCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* profileSizer = new wxBoxSizer(wxVERTICAL);

    auto* profHead = new wxStaticText(profileCard, wxID_ANY, wxString::FromUTF8("制造输出规范"));
    LixteenSetWindowFontRole(profHead, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
    profHead->SetBackgroundColour(pal.surfaceBg);
    profHead->SetForegroundColour(pal.textPrimary);
    profileSizer->Add(profHead, 0, wxBOTTOM, dlg.FromDIP(8));

    int selectedProfileIdx = 0;
    std::vector<lixteen::wb::MacSegmentedControl::SegmentItem> profItems = {
        {lixteen::wb::MacIconId::FabPackage, wxString::FromUTF8("嘉立创 JLCPCB / SMT"), wxEmptyString},
        {lixteen::wb::MacIconId::LayersStack, wxString::FromUTF8("通用 PCB / PCBA 厂"), wxEmptyString},
    };
    auto* profileSeg = new lixteen::wb::MacSegmentedControl(profileCard, wxID_ANY, std::move(profItems));
    profileSeg->SetUseParentBg(true);
    profileSeg->SetSegmentMetricsDip(210, 32);
    profileSeg->ApplyTheme(m_uiPrefs.dark_ui);
    profileSeg->SetSelectedIndex(0);
    profileSizer->Add(profileSeg, 0, wxEXPAND | wxBOTTOM, dlg.FromDIP(8));

    auto* profileNote = new wxStaticText(
        profileCard, wxID_ANY,
        wxString::FromUTF8("Protel 扩展名 Gerber + Excellon 钻孔 + JLC 格式 BOM / CPL（含 IPC→JLC Pin-1 零位角补偿、B.Cu 背面镜像、SMD 焊盘几何中心与 BOM 料号防错门禁）"));
    profileNote->SetName(wxS("LixteenMacMuted"));
    LixteenSetWindowFontRole(profileNote, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    profileNote->SetBackgroundColour(pal.surfaceBg);
    profileNote->SetForegroundColour(pal.textSecondary);
    profileSizer->Add(profileNote, 0, wxBOTTOM, dlg.FromDIP(12));

    auto* dirLabel = new wxStaticText(profileCard, wxID_ANY, wxString::FromUTF8("输出目录"));
    LixteenSetWindowFontRole(dirLabel, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
    dirLabel->SetBackgroundColour(pal.surfaceBg);
    dirLabel->SetForegroundColour(pal.textPrimary);
    profileSizer->Add(dirLabel, 0, wxBOTTOM, dlg.FromDIP(6));

    auto* dirRow  = new wxBoxSizer(wxHORIZONTAL);
    auto* dirCtrl = new wxTextCtrl(
        profileCard, wxID_ANY,
        wxString::FromUTF8(defaultDir + "\\jlcpcb"),
        wxDefaultPosition, wxSize(dlg.FromDIP(360), dlg.FromDIP(LixteenScaleUiDip(30))),
        wxBORDER_THEME);
    LixteenSetWindowFontRole(dirCtrl, LIXTEEN_FONT_ROLE::MONO_CODE);
    dirCtrl->SetBackgroundColour(pal.inputBg);
    dirCtrl->SetForegroundColour(pal.textPrimary);
    dirRow->Add(dirCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

    auto* browseBtn = new lixteen::wb::MacToolbarButton(
        profileCard, wxID_ANY, wxString::FromUTF8("浏览..."),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::Capsule);
    browseBtn->SetUseParentBg(true);
    browseBtn->SetMinHeightDip(30);
    browseBtn->ApplyTheme(m_uiPrefs.dark_ui);
    dirRow->Add(browseBtn, 0, wxALIGN_CENTER_VERTICAL);
    profileSizer->Add(dirRow, 0, wxEXPAND);

    auto* cardOuter1 = new wxBoxSizer(wxVERTICAL);
    cardOuter1->Add(profileSizer, 1, wxEXPAND | wxALL, dlg.FromDIP(14));
    profileCard->SetSizer(cardOuter1);
    root->Add(profileCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(14));

    profileSeg->SetOnChanged([&selectedProfileIdx, profileNote, dirCtrl, defaultDir](int aIdx)
    {
        selectedProfileIdx = (aIdx == 1) ? 1 : 0;
        const std::string p0 = defaultDir + "\\jlcpcb";
        const std::string p1 = defaultDir + "\\generic";
        const std::string cur = SafeUtf8(dirCtrl->GetValue());
        if (cur == p0 || cur == p1 || cur.empty())
        {
            dirCtrl->SetValue(wxString::FromUTF8(selectedProfileIdx == 0 ? p0 : p1));
        }
        profileNote->SetLabel(wxString::FromUTF8(
            selectedProfileIdx == 0
                ? "Protel 扩展名 Gerber + Excellon 钻孔 + JLC 格式 BOM / CPL（含 IPC→JLC Pin-1 零位角补偿、B.Cu 背面镜像、SMD 焊盘几何中心与 BOM 料号防错门禁）"
                : "标准 Gerber X2 + 制板工程清单 (Jobfile) + 通用 CSV BOM / CPL（含 B.Cu 背面镜像、SMD 焊盘几何中心与 BOM 料号防错门禁）"));
    });

    browseBtn->Bind(wxEVT_BUTTON, [&dlg, dirCtrl](wxCommandEvent&)
    {
        wxDirDialog dd(&dlg, wxString::FromUTF8("选择制板文件输出目录"), dirCtrl->GetValue());
        if (dd.ShowModal() == wxID_OK)
        {
            dirCtrl->SetValue(dd.GetPath());
        }
    });

    // Options card with Apple Sequoia Switch rows + dynamic Fit() height (zero row squishing!)
    auto* optionsCard = new lixteen::wb::MacCardPanel(&dlg, 12);
    optionsCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* optSizer = new wxBoxSizer(wxVERTICAL);

    auto* optHead = new wxStaticText(optionsCard, wxID_ANY, wxString::FromUTF8("生产前处理选项"));
    LixteenSetWindowFontRole(optHead, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD);
    optHead->SetBackgroundColour(pal.surfaceBg);
    optHead->SetForegroundColour(pal.textPrimary);
    optSizer->Add(optHead, 0, wxBOTTOM, dlg.FromDIP(10));

    bool optRefillZones    = true;
    bool optSmdOnlyCpl     = false;
    bool optExcludeDnp     = true;
    bool optBundleSchPdf   = true;
    bool optBundleRefDes   = true;
    bool optBundleMcad     = false;

    auto addSwitchOpt = [&](const char* aTitle, const char* aSub, bool& aFlag, bool aTopDiv)
    {
        lixteen::wb::AddSequoiaSwitchRow(
            optionsCard, optSizer,
            wxString::FromUTF8(aTitle),
            wxString::FromUTF8(aSub),
            aFlag,
            [&aFlag](bool v) { aFlag = v; },
            aTopDiv);
    };

    addSwitchOpt("导出前自动重灌铜箔 (Refill Copper Zones)",
                 "确保所有铺铜网络与最新走线间距同步", optRefillZones, false);
    addSwitchOpt("坐标文件 (CPL) 仅保留贴片 SMD 器件",
                 "跳过插件 THT 焊盘，适配纯 SMT 贴片产线", optSmdOnlyCpl, true);
    addSwitchOpt("BOM 与坐标自动排除不贴装器件",
                 "自动过滤 DNP / #虚拟件 / 定位孔", optExcludeDnp, true);
    addSwitchOpt("附带导出全套原理图 PDF（多页矢量图纸）",
                 "内嵌圆润字体轮廓，任意设备清晰可读", optBundleSchPdf, true);
    addSwitchOpt("附带导出 PCB 正反面位号装配图 PDF",
                 "用于 SMT 首件检验与手工焊接调试", optBundleRefDes, true);
    addSwitchOpt("附带导出整板 3D STEP 与 2D 结构 DXF",
                 "同步交付结构件装配模型 (.step / .dxf)", optBundleMcad, true);

    auto* cardOuter2 = new wxBoxSizer(wxVERTICAL);
    cardOuter2->Add(optSizer, 1, wxEXPAND | wxALL, dlg.FromDIP(14));
    optionsCard->SetSizer(cardOuter2);
    root->Add(optionsCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    btnRow->AddStretchSpacer(1);
    auto* cancelBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(32);
    cancelBtn->ApplyTheme(m_uiPrefs.dark_ui);
    cancelBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    btnRow->Add(cancelBtn, 0, wxRIGHT, dlg.FromDIP(10));

    auto* exportBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8("立即导出制板包"),
        lixteen::wb::MacIconId::FabPackage, lixteen::wb::MacButtonVariant::PrimaryAccent);
    exportBtn->SetUseParentBg(true);
    exportBtn->SetMinHeightDip(32);
    exportBtn->ApplyTheme(m_uiPrefs.dark_ui);
    exportBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    btnRow->Add(exportBtn, 0);
    root->Add(btnRow, 0, wxEXPAND | wxALL, dlg.FromDIP(16));

    dlg.SetSizer(root);
    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, m_uiPrefs.dark_ui);
    LixteenApplyUiFontToWindowTree(&dlg);
    dlg.Fit();
    const wxSize fitDip = dlg.ToDIP(dlg.GetBestSize());
    const wxSize prefDip(std::max(640, fitDip.x), std::max(560, fitDip.y));
    const wxSize minDip(std::max(580, fitDip.x), std::max(500, fitDip.y));
    lixteen::wb::FitAndClampDialogToDisplay(&dlg, prefDip, minDip);
    dlg.CentreOnParent();

    if (aOutZeroLegacyControls)
    {
        std::vector<std::string> legacyInModal;
        CollectLegacyControlsInSubtree(&dlg, "fab_modal", legacyInModal);
        *aOutZeroLegacyControls = legacyInModal.empty();
    }

    if (aAutoCancelForTest)
    {
        dlg.CallAfter([&dlg]()
        {
            if (dlg.IsModal())
            {
                dlg.EndModal(wxID_CANCEL);
            }
        });
        const int rc = dlg.ShowModal();
        return (rc == wxID_CANCEL) && (!aOutZeroLegacyControls || *aOutZeroLegacyControls);
    }

    if (dlg.ShowModal() != wxID_OK)
    {
        return false;
    }

    const std::string prof   = (selectedProfileIdx == 0) ? "jlcpcb" : "generic";
    const std::string outDir = SafeUtf8(dirCtrl->GetValue());
    std::string       resJson;
    std::string       errMsg;
    if (!ExportManufacturingPackage(prof, outDir, optRefillZones,
                                    optSmdOnlyCpl, optExcludeDnp,
                                    resJson, errMsg))
    {
        LixteenShowMessageBox(wxString::FromUTF8("导出失败：" + errMsg),
                     wxString::FromUTF8("一键制板包"),
                     wxOK | wxICON_ERROR, m_managerFrame);
        return false;
    }

    const nlohmann::json res = nlohmann::json::parse(resJson, nullptr, false);
    const std::filesystem::path bundleDir(wxString::FromUTF8(res.value("output_dir", outDir)).wc_str());
    std::string projStem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (projStem.empty())
    {
        projStem = "project";
    }

    std::string extraSummary;
    auto tryBundleDoc = [&](bool aEnabled, const std::string& aLabel, const std::filesystem::path& aPath,
                            const std::function<bool(std::string&)>& aFn)
    {
        if (!aEnabled)
        {
            return;
        }
        std::string subErr;
        if (aFn(subErr))
        {
            extraSummary += "\n" + aLabel + "：" + PathToUtf8(aPath);
        }
        else if (!subErr.empty())
        {
            extraSummary += "\n" + aLabel + " (跳过：" + subErr + ")";
        }
    };

    const std::filesystem::path schPdfPath = bundleDir / PathFromUtf8(projStem + "_原理图.pdf");
    tryBundleDoc(optBundleSchPdf, "全套原理图 PDF", schPdfPath, [&](std::string& e)
    {
        int pages = 0;
        return ExportSchematicPdf(schPdfPath, false, e, &pages);
    });

    const std::filesystem::path refDesPdfPath = bundleDir / PathFromUtf8(projStem + "_PCB位号装配图.pdf");
    tryBundleDoc(optBundleRefDes, "PCB 正反面位号图", refDesPdfPath, [&](std::string& e)
    {
        return ExportPcbAssemblyRefDesPdf(refDesPdfPath, false, e);
    });

    const std::filesystem::path stepPath = bundleDir / PathFromUtf8(projStem + "_整板3D模型.step");
    tryBundleDoc(optBundleMcad, "整板 3D STEP", stepPath, [&](std::string& e)
    {
        return ExportPcb3dModel(stepPath, "step", true, e);
    });

    const std::filesystem::path dxfPath = bundleDir / PathFromUtf8(projStem + "_整板结构.dxf");
    tryBundleDoc(optBundleMcad, "整板结构 DXF", dxfPath, [&](std::string& e)
    {
        return ExportPcbMechanicalDxf(dxfPath, true, e);
    });

    const int skuMismatchCount    = res.value("sku_mismatch_count", 0);
    const int smtCompensatedCount = res.value("smt_rotation_compensated_count", 0);
    const int cplCompCount        = res.value("cpl_component_count", 0);

    std::string smtGuardSummary =
        "\n\nSMT 贴片极性角与中心校准：已计算 SMD 焊盘几何中心";
    if (res.value("profile", prof) == "jlcpcb")
    {
        smtGuardSummary += "，并完成 " + std::to_string(smtCompensatedCount) + " / " +
                           std::to_string(cplCompCount) + " 颗器件的嘉立创 Pin-1 零位角及 B.Cu 背面镜像补偿";
    }
    if (res.value("has_vcut_gerber", false))
    {
        smtGuardSummary += "\n拼板 V-CUT 图层：已包含独立 V-CUT 分板 Gerber 文件";
    }

    if (skuMismatchCount > 0)
    {
        smtGuardSummary += "\nBOM 料号防错门禁：检测到 " +
                           std::to_string(skuMismatchCount) + " 项采购信息冲突";
        if (res.contains("sku_mismatch_warnings") && res["sku_mismatch_warnings"].is_array())
        {
            const auto& arr = res["sku_mismatch_warnings"];
            const std::size_t nShow = std::min<std::size_t>(arr.size(), 3);
            for (std::size_t i = 0; i < nShow; ++i)
            {
                if (arr[i].is_object())
                {
                    smtGuardSummary += "\n  • " + arr[i].value("message", std::string());
                }
            }
            if (arr.size() > nShow)
            {
                smtGuardSummary += "\n  • … 等共 " + std::to_string(arr.size()) + " 项（详见系统控制台）";
            }
        }
    }
    else
    {
        smtGuardSummary += "\nBOM 料号防错核查：0 项料号与数值/封装冲突";
    }

    const bool assemblyOk = res.value("assembly_check_passed", false);
    const std::string msg =
        std::string(assemblyOk ? "已导出资料，仍需完成电气与工艺复核。\n"
                               : "仅供草稿核对，请勿投产。请检查原理图、位号与采购信息。\n") +
        "板上缺失：" + res.at("missing_refs").dump() +
        "\n装配核对表：" + res.value("assembly_check_path", std::string()) +
        "\n规范：" + res.value("profile", prof) + "\n"
        "Gerber/钻孔 ZIP：" + res.value("zip_path", std::string()) + "\n"
        "BOM 清单：" + res.value("bom_csv_path", std::string()) +
        " (" + std::to_string(res.value("bom_group_count", 0)) + " 组 / " +
        std::to_string(res.value("bom_total_parts", 0)) + " 颗)\n"
        "CPL 坐标：" + res.value("cpl_csv_path", std::string()) +
        " (" + std::to_string(cplCompCount) + " 颗)" + extraSummary + smtGuardSummary;

    lixteen::wb::ShowSequoiaNotice(
        m_managerFrame,
        "一键制板包导出完成",
        msg,
        !assemblyOk ? lixteen::wb::SequoiaDialogIcon::Warning
                             : lixteen::wb::SequoiaDialogIcon::Info);
    return true;
}

void LIXTEEN_WORKBENCH_HOST::PromptManufacturingExportDialog()
{
    (void)ShowManufacturingExportModal(false, nullptr);
}

bool LIXTEEN_WORKBENCH_HOST::ExportSchematicPdf(const std::filesystem::path& aOutPdf,
                                                bool aBlackAndWhite,
                                                std::string& aOutError,
                                                int* aOutPages)
{
    aOutError.clear();
    if (aOutPages)
    {
        *aOutPages = 0;
    }
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutError = "当前未打开工程，无法导出原理图 PDF。";
        return false;
    }
    if (aOutPdf.empty())
    {
        aOutError = "目标 PDF 路径不能为空。";
        return false;
    }
    if (!openOrEnsurePlayer(FRAME_SCH, false))
    {
        aOutError = "未找到可用的原理图文件或无法打开原理图编辑器。";
        return false;
    }

    const nlohmann::json req = {
        {"output_file", PathToUtf8(aOutPdf)},
        {"black_and_white", aBlackAndWhite},
        {"plot_all", true},
        {"plot_drawing_sheet", true},
    };
    std::string payload = "LIXTEEN_EXPORT_SCH_PDF:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                         payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false))
    {
        aOutError = reply.is_object()
                        ? reply.value("error", std::string("原理图 PDF 导出失败。"))
                        : std::string("原理图引擎未返回有效 PDF 导出响应。");
        return false;
    }

    if (aOutPages)
    {
        *aOutPages = reply.value("page_count", 0);
    }

    lixteen::workbench::FocusTarget t;
    t.document = lixteen::workbench::DocumentKind::Schematic;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        "sch_pdf_exported",
        "全套原理图 PDF 已导出",
        "输出：" + PathToUtf8(aOutPdf) + "（共 " +
            std::to_string(reply.value("page_count", 1)) + " 页）",
        t);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ExportPcbAssemblyRefDesPdf(const std::filesystem::path& aOutPdf,
                                                        bool aIncludeValues,
                                                        std::string& aOutError)
{
    aOutError.clear();
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutError = "当前未打开工程，无法导出 PCB 位号装配图 PDF。";
        return false;
    }
    if (aOutPdf.empty())
    {
        aOutError = "目标 PDF 路径不能为空。";
        return false;
    }
    if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        aOutError = "未找到可用的 PCB 文件或无法打开 PCB 编辑器。";
        return false;
    }

    const nlohmann::json req = {
        {"kind", "assembly_refdes_pdf"},
        {"output_file", PathToUtf8(aOutPdf)},
        {"include_values", aIncludeValues},
        {"black_and_white", false},
        {"fit_page", true},
    };
    std::string payload = "LIXTEEN_EXPORT_PCB_DOC:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                         payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false))
    {
        aOutError = reply.is_object()
                        ? reply.value("error", std::string("PCB 位号装配图 PDF 导出失败。"))
                        : std::string("PCB 引擎未返回有效位号图响应。");
        return false;
    }

    lixteen::workbench::FocusTarget t;
    t.document = lixteen::workbench::DocumentKind::Pcb;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        "pcb_refdes_pdf_exported",
        "PCB 正反面位号装配图 PDF 已导出",
        "包含正面 + 背面镜像两页矢量装配位号图：" + PathToUtf8(aOutPdf),
        t);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ExportPcbLayeredPdf(const std::filesystem::path& aOutPdf,
                                                 std::string& aOutError)
{
    aOutError.clear();
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutError = "当前未打开工程，无法导出 PCB 分层图纸 PDF。";
        return false;
    }
    if (aOutPdf.empty())
    {
        aOutError = "目标 PDF 路径不能为空。";
        return false;
    }
    if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        aOutError = "未找到可用的 PCB 文件或无法打开 PCB 编辑器。";
        return false;
    }

    const nlohmann::json req = {
        {"kind", "pcb_layered_pdf"},
        {"output_file", PathToUtf8(aOutPdf)},
        {"black_and_white", false},
    };
    std::string payload = "LIXTEEN_EXPORT_PCB_DOC:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                         payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false))
    {
        aOutError = reply.is_object()
                        ? reply.value("error", std::string("PCB 分层图纸 PDF 导出失败。"))
                        : std::string("PCB 引擎未返回有效 PDF 导出响应。");
        return false;
    }

    lixteen::workbench::FocusTarget t;
    t.document = lixteen::workbench::DocumentKind::Pcb;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        "pcb_layered_pdf_exported",
        "PCB 分层图纸 PDF 已导出",
        "输出：" + PathToUtf8(aOutPdf) + "（共 " +
            std::to_string(reply.value("page_count", 1)) + " 页）",
        t);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ExportPcbMechanicalDxf(const std::filesystem::path& aOutDxf,
                                                    bool aIncludeFabOutlines,
                                                    std::string& aOutError)
{
    aOutError.clear();
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutError = "当前未打开工程，无法导出整板结构 DXF。";
        return false;
    }
    if (aOutDxf.empty())
    {
        aOutError = "目标 DXF 路径不能为空。";
        return false;
    }
    if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        aOutError = "未找到可用的 PCB 文件或无法打开 PCB 编辑器。";
        return false;
    }

    const nlohmann::json req = {
        {"kind", "board_dxf"},
        {"output_file", PathToUtf8(aOutDxf)},
        {"include_fab_outlines", aIncludeFabOutlines},
    };
    std::string payload = "LIXTEEN_EXPORT_PCB_DOC:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                         payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false))
    {
        aOutError = reply.is_object()
                        ? reply.value("error", std::string("整板 2D 结构 DXF 导出失败。"))
                        : std::string("PCB 引擎未返回有效 DXF 导出响应。");
        return false;
    }

    lixteen::workbench::FocusTarget t;
    t.document = lixteen::workbench::DocumentKind::Pcb;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        "pcb_dxf_exported",
        "整板 2D 结构外框 DXF 已导出",
        "单位：mm（含 Edge.Cuts / 装配外形图层）：" + PathToUtf8(aOutDxf),
        t);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ExportPcb3dModel(const std::filesystem::path& aOutFile,
                                              const std::string& aFormat,
                                              bool aIncludeComponents,
                                              std::string& aOutError)
{
    aOutError.clear();
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutError = "当前未打开工程，无法导出整板 3D 模型。";
        return false;
    }
    if (aOutFile.empty())
    {
        aOutError = "目标 3D 文件路径不能为空。";
        return false;
    }
    if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        aOutError = "未找到可用的 PCB 文件或无法打开 PCB 编辑器。";
        return false;
    }

    const nlohmann::json req = {
        {"kind", "board_3d"},
        {"format", aFormat.empty() ? std::string("step") : aFormat},
        {"output_file", PathToUtf8(aOutFile)},
        {"export_components", aIncludeComponents},
        {"include_dnp", false},
        {"export_copper", false},
    };
    std::string payload = "LIXTEEN_EXPORT_PCB_DOC:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                         payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false))
    {
        aOutError = reply.is_object()
                        ? reply.value("error", std::string("整板 3D 模型导出失败。"))
                        : std::string("PCB 引擎未返回有效 3D 导出响应。");
        return false;
    }

    lixteen::workbench::FocusTarget t;
    t.document = lixteen::workbench::DocumentKind::Pcb;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        "pcb_3d_exported",
        "整板 3D CAD 模型已导出",
        "输出：" + PathToUtf8(aOutFile),
        t);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ExportStandaloneBomCsv(const std::filesystem::path& aOutCsv,
                                                    const std::string& aProfile,
                                                    std::string& aOutError,
                                                    int* aOutGroups,
                                                    int* aOutTotalParts)
{
    aOutError.clear();
    if (aOutGroups) *aOutGroups = 0;
    if (aOutTotalParts) *aOutTotalParts = 0;
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutError = "当前未打开工程，无法导出 BOM 物料表。";
        return false;
    }

    std::vector<lixteen::fab::FabComponentInput> comps;
    if (openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        std::string payload = R"(LIXTEEN_EXPORT_PCB_DOC:{"kind":"list_components"})";
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                             payload, m_managerFrame);
        const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
        if (reply.is_object() && reply.value("ok", false) && reply.contains("components"))
        {
            AppendFabComponentsFromJsonArray(reply["components"], comps);
        }
    }

    nlohmann::json schArr;
    std::vector<lixteen::fab::FabComponentInput> expected;
    const bool fromBoard = !comps.empty();
    if (ListActiveSchematicComponentsJson(schArr))
    {
        AppendFabComponentsFromJsonArray(schArr, expected);
        if (fromBoard)
            MergeSchematicBomAttrsIntoFabComponents(schArr, comps);
        else
            comps = expected;
    }

    if (comps.empty())
    {
        aOutError = "当前工程未扫描到任何可用元器件，无法生成 BOM。";
        return false;
    }

    lixteen::fab::FabBomEnrichReport report;
    (void)lixteen::fab::EnrichBomInputsFromDatabase(comps, GetPartsDatabase(), false, &report);
    if (!report.sku_mismatch_warnings.empty())
    {
        aOutError = "采购信息冲突，已停止导出。请核对：" + report.sku_mismatch_warnings.front().message;
        return false;
    }
    const auto        profile = lixteen::fab::ParseVendorProfile(aProfile);
    const auto        bomRows = lixteen::fab::BuildNormalizedBomRows(comps, profile, true);
    if (fromBoard && !expected.empty())
    {
        const auto check = lixteen::fab::CheckAssembly(expected, comps, bomRows, false, true);
        if (!check.verified)
        {
            aOutError = "原理图、板上位号与 BOM 不一致，已停止单独导出。请在制造包中查看装配核对表。";
            return false;
        }
    }
    const bool excel = wxString(aOutCsv.extension().wstring()).CmpNoCase(".xlsx") == 0;
    if (excel)
    {
        if (!lixteen::fab::WriteBomXlsx(aOutCsv, bomRows, profile, &aOutError))
            return false;
    }
    else
    {
        const std::string csv = lixteen::fab::FormatBomCsvUtf8Bom(bomRows, profile);
        std::error_code ec;
        if (aOutCsv.has_parent_path())
            std::filesystem::create_directories(aOutCsv.parent_path(), ec);
        WriteWholeTextFile(aOutCsv, csv);
        if (ec || ReadWholeTextFile(aOutCsv) != csv)
        {
            aOutError = "BOM 文件写入或回读失败。";
            return false;
        }
    }

    int totalParts = 0;
    for (const auto& r : bomRows) totalParts += r.quantity;
    if (aOutGroups) *aOutGroups = static_cast<int>(bomRows.size());
    if (aOutTotalParts) *aOutTotalParts = totalParts;

    lixteen::workbench::FocusTarget t;
    t.document = lixteen::workbench::DocumentKind::Schematic;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        excel ? "bom_xlsx_exported" : "bom_csv_exported",
        "标准化 BOM 物料表已导出",
        PathToUtf8(aOutCsv) + "（" + std::to_string(bomRows.size()) + " 组 / " +
            std::to_string(totalParts) + " 颗器件）",
        t);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ExportStandaloneCplCsv(const std::filesystem::path& aOutCsv,
                                                    const std::string& aProfile,
                                                    std::string& aOutError,
                                                    int* aOutCount)
{
    aOutError.clear();
    if (aOutCount) *aOutCount = 0;
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        aOutError = "当前未打开工程，无法导出贴片坐标表 (CPL)。";
        return false;
    }
    if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
    {
        aOutError = "未找到可用的 PCB 文件，无法计算贴片坐标。";
        return false;
    }

    std::string payload = R"(LIXTEEN_EXPORT_PCB_DOC:{"kind":"list_components"})";
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK,
                                         payload, m_managerFrame);
    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false) || !reply.contains("components"))
    {
        aOutError = "无法从 PCB 采集贴片封装坐标。";
        return false;
    }

    std::vector<lixteen::fab::FabComponentInput> comps;
    AppendFabComponentsFromJsonArray(reply["components"], comps);
    const auto profile = lixteen::fab::ParseVendorProfile(aProfile);
    nlohmann::json schArr;
    if (ListActiveSchematicComponentsJson(schArr) && !schArr.empty())
    {
        std::vector<lixteen::fab::FabComponentInput> expected;
        AppendFabComponentsFromJsonArray(schArr, expected);
        MergeSchematicBomAttrsIntoFabComponents(schArr, comps);
        const auto bom = lixteen::fab::BuildNormalizedBomRows(comps, profile, true);
        const auto check = lixteen::fab::CheckAssembly(expected, comps, bom, false, true);
        if (!check.verified)
        {
            aOutError = "原理图与 PCB 装配位号不一致，已停止单独导出 CPL。请在制造包中查看装配核对表。";
            return false;
        }
    }
    const bool txt = wxString(aOutCsv.extension().wstring()).CmpNoCase(".txt") == 0;
    const std::string cplCsv = txt ? lixteen::fab::FormatCplTxt(comps, profile)
                                   : lixteen::fab::FormatCplCsvUtf8Bom(comps, profile, false, true);
    std::error_code   ec;
    if (aOutCsv.has_parent_path())
        std::filesystem::create_directories(aOutCsv.parent_path(), ec);
    WriteWholeTextFile(aOutCsv, cplCsv);
    if (ec || ReadWholeTextFile(aOutCsv) != cplCsv)
    {
        aOutError = "CPL 文件写入或回读失败。";
        return false;
    }

    int rowCount = 0;
    for (char ch : cplCsv)
    {
        if (ch == '\n') ++rowCount;
    }
    if (rowCount > 0) --rowCount;
    if (aOutCount) *aOutCount = rowCount;

    lixteen::workbench::FocusTarget t;
    t.document = lixteen::workbench::DocumentKind::Pcb;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        txt ? "cpl_txt_exported" : "cpl_csv_exported",
        "SMT 贴片坐标表 (CPL) 已导出",
        PathToUtf8(aOutCsv) + "（" + std::to_string(rowCount) + " 颗器件）",
        t);
    return true;
}

void LIXTEEN_WORKBENCH_HOST::OpenProjectPdfExportDialog(bool aDefaultIncludeSch,
                                                        bool aDefaultIncludePcb,
                                                        int  aInitialTab)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开一个工程后再导出 PDF 图纸。"),
                              wxString::FromUTF8("导出工程 PDF 图纸"),
                              wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }

    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path defDir = projDir / "fab_output";
    std::string stem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (stem.empty()) stem = "project";

    std::vector<lixteen::wb::SchPdfSheetInfo> schSheets;
    if (openOrEnsurePlayer(FRAME_SCH, false))
    {
        std::string payload = "LIXTEEN_LIST_SCH_SHEETS";
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
        const nlohmann::json rep = nlohmann::json::parse(payload, nullptr, false);
        if (rep.is_object() && rep.value("ok", false) && rep.contains("sheets") && rep["sheets"].is_array())
        {
            for (const auto& s : rep["sheets"])
            {
                if (!s.is_object()) continue;
                lixteen::wb::SchPdfSheetInfo info;
                info.page_number = s.value("page_number", std::string());
                info.sheet_name  = s.value("sheet_name", std::string());
                info.file_name   = s.value("file_name", std::string());
                info.paper_size  = s.value("paper_size", std::string("A4"));
                info.is_current  = s.value("is_current", false);
                if (!info.page_number.empty())
                    schSheets.push_back(std::move(info));
            }
        }
    }

    std::vector<lixteen::wb::PcbPdfLayerInfo> pcbLayers;
    const auto pcbPath = projDir / PathFromUtf8(stem + ".kicad_pcb");
    std::error_code pcbEc;
    if (LoadedPlayer(FRAME_PCB_EDITOR) ||
        aDefaultIncludePcb ||
        std::filesystem::exists(pcbPath, pcbEc))
    {
        if (openOrEnsurePlayer(FRAME_PCB_EDITOR, false))
        {
            std::string payload = "LIXTEEN_LIST_PCB_LAYERS";
            m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
            const nlohmann::json rep = nlohmann::json::parse(payload, nullptr, false);
            if (rep.is_object() && rep.value("ok", false) && rep.contains("layers") && rep["layers"].is_array())
            {
                for (const auto& l : rep["layers"])
                {
                    if (!l.is_object()) continue;
                    lixteen::wb::PcbPdfLayerInfo info;
                    info.id        = l.value("id", 0);
                    info.canonical = l.value("canonical", std::string());
                    info.label     = l.value("label", std::string());
                    info.color_hex = l.value("color", std::string("#64748b"));
                    info.is_copper = l.value("is_copper", false);
                    if (!info.canonical.empty())
                        pcbLayers.push_back(std::move(info));
                }
            }
        }
    }

    if (schSheets.empty() && pcbLayers.empty())
    {
        LixteenShowMessageBox(wxString::FromUTF8("当前工程未找到可导出的原理图页或 PCB 图层。"),
                              wxString::FromUTF8("导出工程 PDF 图纸"),
                              wxOK | wxICON_WARNING, m_managerFrame);
        return;
    }

    lixteen::wb::LIXTEEN_PDF_EXPORT_DIALOG dlg(
        m_managerFrame, this, schSheets, pcbLayers, defDir, stem,
        aDefaultIncludeSch, aDefaultIncludePcb, aInitialTab);
    if (dlg.ShowModal() != wxID_OK)
        return;

    const auto plan = dlg.BuildExportPlan();
    if ((!plan.include_schematic || (!plan.sch_export_all && plan.sch_page_numbers.empty())) &&
        (!plan.include_pcb || plan.pcb_pages.empty()))
    {
        return;
    }

    wxBusyCursor wait;
    const bool doSch = plan.include_schematic && (plan.sch_export_all || !plan.sch_page_numbers.empty());
    const bool doPcb = plan.include_pcb && !plan.pcb_pages.empty();
    const bool doMerge = doSch && doPcb && plan.merge_single_pdf;

    std::filesystem::path schOutPath;
    std::filesystem::path pcbOutPath;
    std::filesystem::path mergedOutPath = plan.output_path;
    std::filesystem::path openDir;
    std::error_code ec;

    if (doMerge)
    {
        if (!mergedOutPath.has_extension()) mergedOutPath += L".pdf";
        openDir    = mergedOutPath.parent_path();
        schOutPath = openDir / PathFromUtf8("._lixteen_tmp_sch.pdf");
        pcbOutPath = openDir / PathFromUtf8("._lixteen_tmp_pcb.pdf");
    }
    else if (doSch && doPcb)
    {
        openDir = plan.output_path;
        if (openDir.extension() == L".pdf")
            openDir = openDir.parent_path();
        std::filesystem::create_directories(openDir, ec);
        schOutPath = openDir / PathFromUtf8(stem + "_原理图.pdf");
        pcbOutPath = openDir / PathFromUtf8(stem + "_PCB组合层图纸.pdf");
    }
    else if (doSch)
    {
        schOutPath = plan.output_path;
        if (!schOutPath.has_extension()) schOutPath += L".pdf";
        openDir = schOutPath.parent_path();
    }
    else
    {
        pcbOutPath = plan.output_path;
        if (!pcbOutPath.has_extension()) pcbOutPath += L".pdf";
        openDir = pcbOutPath.parent_path();
    }

    int schPages = 0;
    int pcbPages = 0;
    std::string errMsg;

    if (doSch)
    {
        nlohmann::json req = {
            {"output_file", PathToUtf8(schOutPath)},
            {"black_and_white", plan.black_and_white},
            {"plot_all", plan.sch_export_all},
            {"plot_drawing_sheet", plan.plot_frame},
        };
        if (!plan.sch_export_all)
            req["page_numbers"] = plan.sch_page_numbers;

        std::string payload = "LIXTEEN_EXPORT_SCH_PDF:" + req.dump();
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
        const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
        if (!reply.is_object() || !reply.value("ok", false))
        {
            errMsg = reply.is_object()
                         ? reply.value("error", std::string("原理图 PDF 导出失败"))
                         : std::string("原理图引擎未返回有效 PDF 响应");
            LixteenShowMessageBox(wxString::FromUTF8("导出失败：" + errMsg),
                                  wxString::FromUTF8("导出 PDF 失败"), wxOK | wxICON_ERROR, m_managerFrame);
            return;
        }
        schPages = reply.value("page_count", 0);
    }

    if (doPcb)
    {
        nlohmann::json pagesArr = nlohmann::json::array();
        for (const auto& pg : plan.pcb_pages)
        {
            pagesArr.push_back({
                {"title", pg.title},
                {"layers", pg.layers},
                {"show_ref", pg.show_ref},
                {"show_val", pg.show_val},
                {"mirror", pg.mirror},
                {"show_drill", pg.show_drill},
            });
        }
        nlohmann::json req = {
            {"kind", "pcb_custom_composites_pdf"},
            {"output_file", PathToUtf8(pcbOutPath)},
            {"black_and_white", plan.black_and_white},
            {"plot_frame", plan.plot_frame},
            {"fit_page", true},
            {"pages", std::move(pagesArr)},
        };
        std::string payload = "LIXTEEN_EXPORT_PCB_DOC:" + req.dump();
        m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
        const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
        if (!reply.is_object() || !reply.value("ok", false))
        {
            errMsg = reply.is_object()
                         ? reply.value("error", std::string("PCB 组合层 PDF 导出失败"))
                         : std::string("PCB 引擎未返回有效 PDF 响应");
            LixteenShowMessageBox(wxString::FromUTF8("导出失败：" + errMsg),
                                  wxString::FromUTF8("导出 PDF 失败"), wxOK | wxICON_ERROR, m_managerFrame);
            return;
        }
        pcbPages = reply.value("page_count", 0);
    }

    std::string resultMsg;
    if (doMerge)
    {
        int mergedPages = 0;
        if (!lixteen::fab::MergePdfFiles({schOutPath, pcbOutPath}, mergedOutPath, &errMsg, &mergedPages))
        {
            LixteenShowMessageBox(wxString::FromUTF8("合并原理图与 PCB PDF 失败：" + errMsg),
                                  wxString::FromUTF8("合并失败"), wxOK | wxICON_ERROR, m_managerFrame);
            return;
        }
        std::filesystem::remove(schOutPath, ec);
        std::filesystem::remove(pcbOutPath, ec);
        resultMsg = "工程合并 PDF 导出成功（原理图 " + std::to_string(schPages) + " 页 + PCB " +
                    std::to_string(pcbPages) + " 页，共 " + std::to_string(mergedPages) + " 页）：\n" +
                    PathToUtf8(mergedOutPath);
    }
    else if (doSch && doPcb)
    {
        resultMsg = "工程图纸 PDF 导出成功：\n· 原理图（" + std::to_string(schPages) + " 页）：" +
                    PathToUtf8(schOutPath) + "\n· PCB 组合层（" + std::to_string(pcbPages) + " 页）：" +
                    PathToUtf8(pcbOutPath);
    }
    else if (doSch)
    {
        resultMsg = "原理图 PDF 导出成功（共 " + std::to_string(schPages) + " 页）：\n" + PathToUtf8(schOutPath);
    }
    else
    {
        resultMsg = "PCB 组合层 PDF 导出成功（共 " + std::to_string(pcbPages) + " 页）：\n" + PathToUtf8(pcbOutPath);
    }

    lixteen::workbench::FocusTarget ft;
    ft.document = doSch ? lixteen::workbench::DocumentKind::Schematic : lixteen::workbench::DocumentKind::Pcb;
    AppendSystemConsoleMessage(lixteen::workbench::DiagnosticSeverity::Info,
                               "project_pdf_exported", "工程 PDF 图纸已导出", resultMsg, ft);

    if (plan.open_folder_after && !openDir.empty() && std::filesystem::exists(openDir, ec))
    {
        wxLaunchDefaultApplication(PathToWx(openDir));
    }

    LixteenShowMessageBox(wxString::FromUTF8(resultMsg),
                          wxString::FromUTF8("导出完成"), wxOK | wxICON_INFORMATION, m_managerFrame);
}

void LIXTEEN_WORKBENCH_HOST::PromptQuickExportAllSchematicPdf()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开包含原理图的工程。"),
                     wxString::FromUTF8("导出全套原理图 PDF"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }
    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path defDir = projDir / "fab_output";
    std::string stem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (stem.empty()) stem = "schematic";

    wxFileDialog dlg(m_managerFrame, wxString::FromUTF8("快捷导出全套原理图 PDF"),
                     PathToWx(defDir), wxString::FromUTF8(stem + "_原理图.pdf"),
                     wxString::FromUTF8("PDF 矢量图纸 (*.pdf)|*.pdf|黑白打印 PDF (*.pdf)|*.pdf"),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK) return;

    std::filesystem::path outPath(dlg.GetPath().wc_str());
    if (!outPath.has_extension()) outPath += L".pdf";
    const bool bw = (dlg.GetFilterIndex() == 1);

    wxBusyCursor wait;
    std::string  err;
    int          pages = 0;
    if (ExportSchematicPdf(outPath, bw, err, &pages))
    {
        LixteenShowMessageBox(wxString::FromUTF8("全套原理图 PDF 导出成功（共 " + std::to_string(pages) +
                                        " 页）：\n" + PathToUtf8(outPath)),
                     wxString::FromUTF8("导出完成"), wxOK | wxICON_INFORMATION, m_managerFrame);
    }
    else
    {
        LixteenShowMessageBox(wxString::FromUTF8("导出原理图 PDF 失败：" + err),
                     wxString::FromUTF8("导出失败"), wxOK | wxICON_ERROR, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::PromptExportSchematicPdf()
{
    OpenProjectPdfExportDialog(true, false, 0);
}

void LIXTEEN_WORKBENCH_HOST::PromptExportPcbAssemblyRefDesPdf()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开包含 PCB 的工程。"),
                     wxString::FromUTF8("导出 PCB 位号装配图"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }
    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path defDir = projDir / "fab_output";
    std::string stem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (stem.empty()) stem = "board";

    wxFileDialog dlg(m_managerFrame, wxString::FromUTF8("导出 PCB 正反面位号装配图 PDF (焊接 / 调试用)"),
                     PathToWx(defDir), wxString::FromUTF8(stem + "_PCB位号装配图.pdf"),
                     wxString::FromUTF8("清晰位号装配图 PDF (仅位号与边框)|*.pdf|含器件值装配图 PDF (位号+参数)|*.pdf"),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK) return;

    std::filesystem::path outPath(dlg.GetPath().wc_str());
    if (!outPath.has_extension()) outPath += L".pdf";
    const bool includeValues = (dlg.GetFilterIndex() == 1);

    wxBusyCursor wait;
    std::string  err;
    if (ExportPcbAssemblyRefDesPdf(outPath, includeValues, err))
    {
        LixteenShowMessageBox(wxString::FromUTF8("PCB 正反面位号装配图 PDF 导出成功：\n"
                                        "· 第 1 页：正面位号图 (Top View)\n"
                                        "· 第 2 页：背面镜像位号图 (Bottom Mirrored)\n\n" +
                                        PathToUtf8(outPath)),
                     wxString::FromUTF8("导出完成"), wxOK | wxICON_INFORMATION, m_managerFrame);
    }
    else
    {
        LixteenShowMessageBox(wxString::FromUTF8("导出位号装配图失败：" + err),
                     wxString::FromUTF8("导出失败"), wxOK | wxICON_ERROR, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::PromptExportPcbLayeredPdf()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开包含 PCB 的工程。"),
                     wxString::FromUTF8("导出 PCB 分层图纸 PDF"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }
    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path defDir = projDir / "fab_output";
    std::string stem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (stem.empty()) stem = "board";

    wxFileDialog dlg(m_managerFrame, wxString::FromUTF8("导出 PCB 分层图纸 PDF"),
                     PathToWx(defDir), wxString::FromUTF8(stem + "_PCB分层图纸.pdf"),
                     wxString::FromUTF8("PCB 多页分层 PDF (*.pdf)|*.pdf"),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK) return;

    std::filesystem::path outPath(dlg.GetPath().wc_str());
    if (!outPath.has_extension()) outPath += L".pdf";

    wxBusyCursor wait;
    std::string  err;
    if (ExportPcbLayeredPdf(outPath, err))
    {
        LixteenShowMessageBox(wxString::FromUTF8("PCB 分层图纸 PDF 导出成功：\n" + PathToUtf8(outPath)),
                     wxString::FromUTF8("导出完成"), wxOK | wxICON_INFORMATION, m_managerFrame);
    }
    else
    {
        LixteenShowMessageBox(wxString::FromUTF8("导出 PCB PDF 失败：" + err),
                     wxString::FromUTF8("导出失败"), wxOK | wxICON_ERROR, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::PromptExportPcbMechanicalDxf()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开包含 PCB 的工程。"),
                     wxString::FromUTF8("导出整板 2D 结构 DXF"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }
    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path defDir = projDir / "fab_output";
    std::string stem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (stem.empty()) stem = "board";

    wxFileDialog dlg(m_managerFrame, wxString::FromUTF8("导出整板 2D 结构外框 DXF (毫米制 CAD)"),
                     PathToWx(defDir), wxString::FromUTF8(stem + "_整板结构.dxf"),
                     wxString::FromUTF8("整板结构含装配外框 (*.dxf)|*.dxf|仅 Edge.Cuts 板框与定位孔 (*.dxf)|*.dxf"),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK) return;

    std::filesystem::path outPath(dlg.GetPath().wc_str());
    if (!outPath.has_extension()) outPath += L".dxf";
    const bool includeFab = (dlg.GetFilterIndex() == 0);

    wxBusyCursor wait;
    std::string  err;
    if (ExportPcbMechanicalDxf(outPath, includeFab, err))
    {
        LixteenShowMessageBox(wxString::FromUTF8("整板 2D 结构 DXF 导出成功（毫米单位）：\n" + PathToUtf8(outPath)),
                     wxString::FromUTF8("导出完成"), wxOK | wxICON_INFORMATION, m_managerFrame);
    }
    else
    {
        LixteenShowMessageBox(wxString::FromUTF8("导出结构 DXF 失败：" + err),
                     wxString::FromUTF8("导出失败"), wxOK | wxICON_ERROR, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::PromptExportPcb3dModel(const std::string& aDefaultFormat)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开包含 PCB 的工程。"),
                     wxString::FromUTF8("导出整板 3D 模型"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }
    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path defDir = projDir / "fab_output";
    std::string stem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (stem.empty()) stem = "board";

    std::string fmt = aDefaultFormat;
    for (char& ch : fmt) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const std::string defExt = (fmt == "glb") ? ".glb" : ((fmt == "stl") ? ".stl" : ".step");

    wxFileDialog dlg(m_managerFrame, wxString::FromUTF8("导出整板 3D 结构装配模型"),
                     PathToWx(defDir), wxString::FromUTF8(stem + "_整板3D模型" + defExt),
                     wxString::FromUTF8("STEP 工业三维实体 (*.step;*.stp)|*.step;*.stp|"
                                        "GLB 轻量实时 3D 模型 (*.glb)|*.glb|"
                                        "STL 3D 打印网格 (*.stl)|*.stl"),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (fmt == "glb") dlg.SetFilterIndex(1);
    else if (fmt == "stl") dlg.SetFilterIndex(2);
    if (dlg.ShowModal() != wxID_OK) return;

    std::filesystem::path outPath(dlg.GetPath().wc_str());
    std::string ext = SafeUtf8(wxString(outPath.extension().c_str()));
    for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

    std::string resolvedFmt = "step";
    if (ext == ".glb" || (ext.empty() && dlg.GetFilterIndex() == 1))
    {
        resolvedFmt = "glb";
        if (ext.empty()) outPath += L".glb";
    }
    else if (ext == ".stl" || (ext.empty() && dlg.GetFilterIndex() == 2))
    {
        resolvedFmt = "stl";
        if (ext.empty()) outPath += L".stl";
    }
    else
    {
        resolvedFmt = "step";
        if (ext.empty()) outPath += L".step";
    }

    wxBusyCursor wait;
    std::string  err;
    if (ExportPcb3dModel(outPath, resolvedFmt, true, err))
    {
        LixteenShowMessageBox(wxString::FromUTF8("整板 3D CAD 模型导出成功：\n" + PathToUtf8(outPath)),
                     wxString::FromUTF8("导出完成"), wxOK | wxICON_INFORMATION, m_managerFrame);
    }
    else
    {
        LixteenShowMessageBox(wxString::FromUTF8("导出整板 3D 模型失败：" + err),
                     wxString::FromUTF8("导出失败"), wxOK | wxICON_ERROR, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::PromptExportStandaloneBomCsv()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开工程后再导出 BOM 物料清单。"),
                     wxString::FromUTF8("导出 BOM 清单"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }
    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path defDir = projDir / "fab_output";
    std::string stem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (stem.empty()) stem = "project";

    wxFileDialog dlg(m_managerFrame, wxString::FromUTF8("导出 BOM 物料清单"),
                     PathToWx(defDir), wxString::FromUTF8(stem + "_BOM"),
                     wxString::FromUTF8("嘉立创 SMT BOM (*.csv)|*.csv|通用 BOM (*.csv)|*.csv|"
                                        "嘉立创 SMT BOM Excel (*.xlsx)|*.xlsx|通用 BOM Excel (*.xlsx)|*.xlsx"),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK) return;

    const auto outPath = lixteen::wb::AssemblySavePath(m_managerFrame, dlg,
                                                        dlg.GetFilterIndex() >= 2 ? L".xlsx" : L".csv");
    if (outPath.empty()) return;
    const std::string profile = (dlg.GetFilterIndex() % 2 == 1) ? "generic" : "jlcpcb";

    wxBusyCursor wait;
    std::string  err;
    int          groups = 0;
    int          total  = 0;
    if (ExportStandaloneBomCsv(outPath, profile, err, &groups, &total))
    {
        LixteenShowMessageBox(wxString::FromUTF8("BOM 清单导出成功（" + std::to_string(groups) + " 组 / " +
                                        std::to_string(total) + " 颗器件）：\n" + PathToUtf8(outPath)),
                     wxString::FromUTF8("导出完成"), wxOK | wxICON_INFORMATION, m_managerFrame);
    }
    else
    {
        LixteenShowMessageBox(wxString::FromUTF8("导出 BOM 失败：" + err),
                     wxString::FromUTF8("导出失败"), wxOK | wxICON_ERROR, m_managerFrame);
    }
}

void LIXTEEN_WORKBENCH_HOST::PromptExportStandaloneCplCsv()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开包含 PCB 的工程。"),
                     wxString::FromUTF8("导出贴片坐标表"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }
    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path defDir = projDir / "fab_output";
    std::string stem = SafeUtf8(m_managerFrame->Prj().GetProjectName());
    if (stem.empty()) stem = "project";

    wxFileDialog dlg(m_managerFrame, wxString::FromUTF8("导出 SMT 贴片坐标表"),
                     PathToWx(defDir), wxString::FromUTF8(stem + "_CPL"),
                     wxString::FromUTF8("嘉立创 SMT 贴片坐标 (*.csv)|*.csv|通用 贴片坐标 (*.csv)|*.csv|"
                                        "嘉立创 SMT 贴片坐标 TXT (*.txt)|*.txt|通用 贴片坐标 TXT (*.txt)|*.txt"),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK) return;

    const auto outPath = lixteen::wb::AssemblySavePath(m_managerFrame, dlg,
                                                        dlg.GetFilterIndex() >= 2 ? L".txt" : L".csv");
    if (outPath.empty()) return;
    const std::string profile = (dlg.GetFilterIndex() % 2 == 1) ? "generic" : "jlcpcb";

    wxBusyCursor wait;
    std::string  err;
    int          cnt = 0;
    if (ExportStandaloneCplCsv(outPath, profile, err, &cnt))
    {
        LixteenShowMessageBox(wxString::FromUTF8("SMT 贴片坐标表导出成功（" + std::to_string(cnt) +
                                        " 颗器件）：\n" + PathToUtf8(outPath)),
                     wxString::FromUTF8("导出完成"), wxOK | wxICON_INFORMATION, m_managerFrame);
    }
    else
    {
        LixteenShowMessageBox(wxString::FromUTF8("导出 CPL 坐标失败：" + err),
                     wxString::FromUTF8("导出失败"), wxOK | wxICON_ERROR, m_managerFrame);
    }
}

bool LIXTEEN_WORKBENCH_HOST::ShowAltiumExportModal(bool aAutoCancelForTest,
                                                   bool* aOutZeroLegacyControls)
{
    if (aOutZeroLegacyControls)
    {
        *aOutZeroLegacyControls = false;
    }
    if (!m_managerFrame)
    {
        return false;
    }
    if (!aAutoCancelForTest && !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开一个工程，再导出 Altium Designer 工程包。"),
                     wxString::FromUTF8("一键导出 Altium Designer 工程"),
                     wxOK | wxICON_INFORMATION, m_managerFrame);
        return false;
    }

    std::filesystem::path projectDir;
    std::filesystem::path projectProPath;
    std::filesystem::path rootSchPath;
    std::filesystem::path pcbPath;
    std::string           projStem = "project";

    if (m_managerFrame->IsProjectActive())
    {
        projectDir     = std::filesystem::path(m_managerFrame->Prj().GetProjectPath().wc_str());
        projectProPath = std::filesystem::path(m_managerFrame->Prj().GetProjectFullName().wc_str());
        projStem       = SafeUtf8(m_managerFrame->Prj().GetProjectName());
        if (projStem.empty())
        {
            projStem = "project";
        }
        std::error_code ec;
        const std::filesystem::path candSch = projectDir / PathFromUtf8(projStem + ".kicad_sch");
        if (std::filesystem::is_regular_file(candSch, ec))
        {
            rootSchPath = candSch;
        }
        const std::filesystem::path candPcb = projectDir / PathFromUtf8(projStem + ".kicad_pcb");
        if (std::filesystem::is_regular_file(candPcb, ec))
        {
            pcbPath = candPcb;
        }
    }
    else
    {
        projectDir = std::filesystem::temp_directory_path();
    }

    const std::string defaultOutDir = PathToUtf8(projectDir / "altium_export" / PathFromUtf8(projStem + "_Altium"));
    const bool        hasSch        = !rootSchPath.empty();
    const bool        hasPcb        = !pcbPath.empty();

    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_uiPrefs.dark_ui);
    wxDialog dlg(m_managerFrame, wxID_ANY,
                 wxString::FromUTF8("一键导出 Altium Designer 工程 (.PrjPcb / .SchDoc / .PcbDoc)"),
                 wxDefaultPosition,
                 wxSize(m_managerFrame->FromDIP(600), m_managerFrame->FromDIP(585)),
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetBackgroundColour(pal.chromeBg);
    dlg.SetEscapeId(wxID_CANCEL);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, m_uiPrefs.dark_ui);

    auto* root = new wxBoxSizer(wxVERTICAL);

    // Header
    auto* headerRow = new wxBoxSizer(wxHORIZONTAL);
    auto* titleLbl  = new wxStaticText(&dlg, wxID_ANY,
                                       wxString::FromUTF8("一键导出 Altium Designer 工程"));
    wxFont tf = titleLbl->GetFont();
    tf.SetPointSize(tf.GetPointSize() + 3);
    tf.SetWeight(wxFONTWEIGHT_BOLD);
    titleLbl->SetFont(tf);
    titleLbl->SetBackgroundColour(pal.chromeBg);
    titleLbl->SetForegroundColour(pal.textPrimary);
    headerRow->Add(titleLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(10));

    std::string detectBadgeText = "AD ASCII 5.0 / 6.0";
    if (hasSch && hasPcb)
    {
        detectBadgeText = "已检测：原理图 + PCB";
    }
    else if (hasSch)
    {
        detectBadgeText = "已检测：仅原理图";
    }
    else if (hasPcb)
    {
        detectBadgeText = "已检测：仅 PCB";
    }
    auto* badge = new lixteen::wb::MacStatusBadge(
        &dlg, wxString::FromUTF8(detectBadgeText),
        (hasSch || hasPcb) ? lixteen::wb::MacBadgeTone::Success : lixteen::wb::MacBadgeTone::Accent,
        true);
    badge->SetBackgroundColour(pal.chromeBg);
    badge->ApplyTheme(m_uiPrefs.dark_ui);
    headerRow->Add(badge, 0, wxALIGN_CENTER_VERTICAL);
    root->Add(headerRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(16));

    auto* subLbl = new wxStaticText(
        &dlg, wxID_ANY,
        wxString::FromUTF8("保持本工程原生 .kicad_* 文件不变，另行生成 Altium Designer 可直接打开的 ASCII 工程包与映射报告。"));
    subLbl->SetBackgroundColour(pal.chromeBg);
    subLbl->SetForegroundColour(pal.textSecondary);
    subLbl->Wrap(dlg.FromDIP(560));
    root->Add(subLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(8));

    // Output folder card
    auto* pathCard = new lixteen::wb::MacCardPanel(&dlg, 12);
    pathCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* pathSizer = new wxBoxSizer(wxVERTICAL);

    auto* dirLabel = new wxStaticText(pathCard, wxID_ANY, wxString::FromUTF8("导出目录"));
    wxFont secFont = dirLabel->GetFont();
    secFont.SetWeight(wxFONTWEIGHT_SEMIBOLD);
    dirLabel->SetFont(secFont);
    dirLabel->SetBackgroundColour(pal.surfaceBg);
    dirLabel->SetForegroundColour(pal.textPrimary);
    pathSizer->Add(dirLabel, 0, wxBOTTOM, dlg.FromDIP(8));

    auto* dirRow     = new wxBoxSizer(wxHORIZONTAL);
    auto* inputShell = new lixteen::wb::MacCardPanel(pathCard, 8);
    inputShell->SetCardColours(pal.inputBg, pal.hairline);
    auto* inputShellSizer = new wxBoxSizer(wxHORIZONTAL);
    auto* dirCtrl         = new wxTextCtrl(
        inputShell, wxID_ANY,
        wxString::FromUTF8(defaultOutDir),
        wxDefaultPosition, wxSize(dlg.FromDIP(350), dlg.FromDIP(22)),
        wxBORDER_NONE);
    dirCtrl->SetBackgroundColour(pal.inputBg);
    dirCtrl->SetForegroundColour(pal.textPrimary);
    inputShellSizer->Add(dirCtrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, dlg.FromDIP(5));
    inputShell->SetSizer(inputShellSizer);
    dirRow->Add(inputShell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, dlg.FromDIP(8));

    auto* browseBtn = new lixteen::wb::MacToolbarButton(
        pathCard, wxID_ANY, wxString::FromUTF8("浏览..."),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::Capsule);
    browseBtn->SetUseParentBg(true);
    browseBtn->SetMinHeightDip(32);
    browseBtn->ApplyTheme(m_uiPrefs.dark_ui);
    dirRow->Add(browseBtn, 0, wxALIGN_CENTER_VERTICAL);
    pathSizer->Add(dirRow, 0, wxEXPAND);

    auto* pathOuter = new wxBoxSizer(wxVERTICAL);
    pathOuter->Add(pathSizer, 1, wxEXPAND | wxALL, dlg.FromDIP(14));
    pathCard->SetSizer(pathOuter);
    root->Add(pathCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    browseBtn->Bind(wxEVT_BUTTON, [&dlg, dirCtrl](wxCommandEvent&)
    {
        wxDirDialog dd(&dlg, wxString::FromUTF8("选择 Altium Designer 工程导出目录"), dirCtrl->GetValue());
        if (dd.ShowModal() == wxID_OK)
        {
            dirCtrl->SetValue(dd.GetPath());
        }
    });

    // Options card (Apple pill toggles, zero legacy checkboxes)
    auto* optCard = new lixteen::wb::MacCardPanel(&dlg, 12);
    optCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* optSizer = new wxBoxSizer(wxVERTICAL);

    auto* optHead = new wxStaticText(optCard, wxID_ANY, wxString::FromUTF8("导出内容与兼容性选项"));
    optHead->SetFont(secFont);
    optHead->SetBackgroundColour(pal.surfaceBg);
    optHead->SetForegroundColour(pal.textPrimary);
    optSizer->Add(optHead, 0, wxBOTTOM, dlg.FromDIP(8));

    bool optSaveBeforeExport = true;
    bool optExportPrj        = true;
    bool optExportSch        = hasSch || !hasPcb;
    bool optExportPcb        = hasPcb;
    bool optExportReport     = true;
    bool optExportZip        = true;

    auto makeOptionToggle = [&](const std::string& aText, bool& aFlag, int aBottomGapDip)
    {
        auto* btn = new lixteen::wb::MacToolbarButton(
            optCard, wxID_ANY, wxString::FromUTF8(aText),
            lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(31);
        btn->SetStatusDot(true, aFlag);
        btn->SetActive(aFlag);
        btn->ApplyTheme(m_uiPrefs.dark_ui);
        btn->Bind(wxEVT_BUTTON, [btn, &aFlag](wxCommandEvent&)
        {
            aFlag = !aFlag;
            btn->SetStatusDot(true, aFlag);
            btn->SetActive(aFlag);
        });
        optSizer->Add(btn, 0, wxEXPAND | (aBottomGapDip > 0 ? wxBOTTOM : 0),
                      aBottomGapDip > 0 ? dlg.FromDIP(aBottomGapDip) : 0);
    };

    makeOptionToggle("导出前自动保存当前打开的原理图与 PCB 修改", optSaveBeforeExport, 6);
    makeOptionToggle("导出 AD 工程索引文件 (.PrjPcb · 全局网络作用域)", optExportPrj, 6);
    makeOptionToggle(hasSch ? "导出全部原理图 (.SchDoc ASCII 5.0 · 含层级子页 / 差分对 / 中文)"
                            : "导出原理图 (.SchDoc · 当前工程未检测到 .kicad_sch)",
                     optExportSch, 6);
    makeOptionToggle(hasPcb ? "导出 PCB 版图 (.PcbDoc ASCII 5.0/6.0 · 含叠层 / 焊盘走线 / 覆铜 / 规则)"
                            : "导出 PCB 版图 (.PcbDoc · 当前工程尚未生成 .kicad_pcb)",
                     optExportPcb, 6);
    makeOptionToggle("附带生成转换诊断清单 (_Altium_Export_Report.md · 诚实标注差异项)", optExportReport, 6);
    makeOptionToggle("同步打包单文件 ZIP 归档 (_Altium.zip · 方便交付协作)", optExportZip, 0);

    auto* optOuter = new wxBoxSizer(wxVERTICAL);
    optOuter->Add(optSizer, 1, wxEXPAND | wxALL, dlg.FromDIP(14));
    optCard->SetSizer(optOuter);
    root->Add(optCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    // Engineering tip line
    auto* tipLbl = new wxStaticText(
        &dlg, wxID_ANY,
        wxString::FromUTF8("提示：若板内含覆铜区，在 Altium Designer 中打开 .PcbDoc 后执行 Tools -> Polygon Pours -> Repour All 即可完成铺铜重建。"));
    tipLbl->SetBackgroundColour(pal.chromeBg);
    tipLbl->SetForegroundColour(pal.textSecondary);
    tipLbl->Wrap(dlg.FromDIP(560));
    root->Add(tipLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(10));

    // Action row
    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    btnRow->AddStretchSpacer(1);
    auto* cancelBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    cancelBtn->SetUseParentBg(true);
    cancelBtn->SetMinHeightDip(32);
    cancelBtn->ApplyTheme(m_uiPrefs.dark_ui);
    cancelBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });
    btnRow->Add(cancelBtn, 0, wxRIGHT, dlg.FromDIP(10));

    auto* exportBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8("立即导出 AD 工程"),
        lixteen::wb::MacIconId::SmartImport, lixteen::wb::MacButtonVariant::PrimaryAccent);
    exportBtn->SetUseParentBg(true);
    exportBtn->SetMinHeightDip(32);
    exportBtn->ApplyTheme(m_uiPrefs.dark_ui);
    exportBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });
    btnRow->Add(exportBtn, 0);
    root->Add(btnRow, 0, wxEXPAND | wxALL, dlg.FromDIP(16));

    dlg.SetSizer(root);
    dlg.Layout();
    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, m_uiPrefs.dark_ui);
    dlg.CentreOnParent();

    if (aOutZeroLegacyControls)
    {
        std::vector<std::string> legacyInModal;
        CollectLegacyControlsInSubtree(&dlg, "altium_export_modal", legacyInModal);
        *aOutZeroLegacyControls = legacyInModal.empty();
    }

    if (aAutoCancelForTest)
    {
        dlg.CallAfter([&dlg]()
        {
            if (dlg.IsModal())
            {
                dlg.EndModal(wxID_CANCEL);
            }
        });
        const int rc = dlg.ShowModal();
        return (rc == wxID_CANCEL) && (!aOutZeroLegacyControls || *aOutZeroLegacyControls);
    }

    if (dlg.ShowModal() != wxID_OK)
    {
        return false;
    }

    if (!optExportSch && !optExportPcb)
    {
        LixteenShowMessageBox(wxString::FromUTF8("请至少勾选“导出原理图”或“导出 PCB 版图”其中一项。"),
                     wxString::FromUTF8("一键导出 Altium Designer 工程"),
                     wxOK | wxICON_INFORMATION, m_managerFrame);
        return false;
    }

    if (optSaveBeforeExport)
    {
        SaveAllOpenDocuments();
    }

    lixteen::fab::AltiumExportOptions opts;
    opts.project_file        = !projectProPath.empty() ? projectProPath
                                                       : (!rootSchPath.empty() ? rootSchPath : pcbPath);
    opts.project_name        = projStem;
    opts.output_dir          = PathFromUtf8(SafeUtf8(dirCtrl->GetValue()));
    opts.export_schematics   = optExportSch;
    opts.export_pcb          = optExportPcb;
    opts.export_project_file = optExportPrj;
    opts.export_zip_bundle   = optExportZip;
    opts.export_report       = optExportReport;

    lixteen::fab::AltiumExportResult res;
    {
        wxBusyCursor wait;
        res = lixteen::fab::ExportAltiumDesignerProject(opts);
    }

    if (!res.ok)
    {
        LixteenShowMessageBox(wxString::FromUTF8("导出 Altium Designer 工程失败：\n" + res.error_message),
                     wxString::FromUTF8("导出失败"),
                     wxOK | wxICON_ERROR, m_managerFrame);
        return false;
    }

    // Log summary to system messages console
    {
        std::ostringstream logDetail;
        logDetail << "输出目录：" << PathToUtf8(res.output_dir)
                  << " | 原理图 " << res.stats.schematic_sheets << " 页（"
                  << res.stats.schematic_symbols << " 器件 / "
                  << res.stats.schematic_wires << " 连线）"
                  << " | PCB " << res.stats.pcb_copper_layers << " 层（"
                  << res.stats.pcb_components << " 封装 / "
                  << res.stats.pcb_tracks << " 走线 / "
                  << res.stats.pcb_vias << " 过孔 / "
                  << res.stats.pcb_rules << " 条规则）";
        lixteen::workbench::FocusTarget t;
        t.document = hasPcb ? lixteen::workbench::DocumentKind::Pcb : lixteen::workbench::DocumentKind::Schematic;
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Info,
            "altium_project_exported",
            "Altium Designer 工程已导出",
            logDetail.str(),
            t);
    }

    // Apple-styled completion summary dialog with one-click Open Folder
    wxDialog doneDlg(m_managerFrame, wxID_ANY,
                     wxString::FromUTF8("Altium Designer 工程导出完成"),
                     wxDefaultPosition,
                     wxSize(m_managerFrame->FromDIP(580), m_managerFrame->FromDIP(460)),
                     wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    doneDlg.SetBackgroundColour(pal.chromeBg);
    doneDlg.SetEscapeId(wxID_CLOSE);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&doneDlg, m_uiPrefs.dark_ui);

    auto* doneRoot = new wxBoxSizer(wxVERTICAL);

    auto* doneHeader = new wxBoxSizer(wxHORIZONTAL);
    auto* doneTitle  = new wxStaticText(&doneDlg, wxID_ANY, wxString::FromUTF8("导出成功"));
    doneTitle->SetFont(tf);
    doneTitle->SetBackgroundColour(pal.chromeBg);
    doneTitle->SetForegroundColour(pal.textPrimary);
    doneHeader->Add(doneTitle, 1, wxALIGN_CENTER_VERTICAL);

    auto* okBadge = new lixteen::wb::MacStatusBadge(
        &doneDlg,
        wxString::FromUTF8(std::to_string(res.schdoc_paths.size()) + " SchDoc · " +
                           (res.pcbdoc_path.empty() ? "0" : "1") + " PcbDoc"),
        lixteen::wb::MacBadgeTone::Success, true);
    okBadge->SetBackgroundColour(pal.chromeBg);
    okBadge->ApplyTheme(m_uiPrefs.dark_ui);
    doneHeader->Add(okBadge, 0, wxALIGN_CENTER_VERTICAL);
    doneRoot->Add(doneHeader, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, doneDlg.FromDIP(16));

    std::ostringstream summaryText;
    summaryText << "输出目录：" << PathToUtf8(res.output_dir) << "\n";
    if (!res.prjpcb_path.empty())
    {
        summaryText << "工程文件：" << PathToUtf8(res.prjpcb_path.filename()) << "\n";
    }
    if (!res.schdoc_paths.empty())
    {
        summaryText << "原理图 (" << res.schdoc_paths.size() << " 页)：";
        for (std::size_t i = 0; i < res.schdoc_paths.size(); ++i)
        {
            if (i > 0) summaryText << ", ";
            summaryText << PathToUtf8(res.schdoc_paths[i].filename());
        }
        summaryText << "\n  统计：" << res.stats.schematic_symbols << " 器件 · "
                    << res.stats.schematic_pins << " 引脚 · "
                    << res.stats.schematic_wires << " 连线 · "
                    << res.stats.schematic_labels << " 标号 · "
                    << res.stats.schematic_diff_pairs << " 差分标识\n";
    }
    if (!res.pcbdoc_path.empty())
    {
        summaryText << "PCB 文件：" << PathToUtf8(res.pcbdoc_path.filename()) << "\n"
                    << "  统计：" << res.stats.pcb_copper_layers << " 铜层 · "
                    << res.stats.pcb_components << " 封装 · "
                    << res.stats.pcb_pads << " 焊盘 · "
                    << res.stats.pcb_tracks << " 走线 · "
                    << res.stats.pcb_arcs << " 圆弧 · "
                    << res.stats.pcb_vias << " 过孔 · "
                    << res.stats.pcb_zones << " 覆铜/禁布 · "
                    << res.stats.pcb_rules << " 条规则\n";
    }
    if (!res.zip_path.empty())
    {
        summaryText << "ZIP 交付包：" << PathToUtf8(res.zip_path.filename()) << "\n";
    }
    if (!res.report_path.empty())
    {
        summaryText << "诊断清单：" << PathToUtf8(res.report_path.filename()) << "\n";
    }
    if (!res.diagnostics.empty())
    {
        summaryText << "\n工程核对提醒 (" << res.diagnostics.size() << " 项)：\n";
        for (const auto& d : res.diagnostics)
        {
            summaryText << "• [" << d.code << "] " << d.message << "\n";
        }
    }

    auto* summaryCard = new lixteen::wb::MacCardPanel(&doneDlg, 12);
    summaryCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* summaryCtrl = new wxTextCtrl(
        summaryCard, wxID_ANY, wxString::FromUTF8(summaryText.str()),
        wxDefaultPosition, wxDefaultSize,
        wxTE_MULTILINE | wxTE_READONLY | wxBORDER_NONE);
    summaryCtrl->SetBackgroundColour(pal.surfaceBg);
    summaryCtrl->SetForegroundColour(pal.textPrimary);
    auto* sumOuter = new wxBoxSizer(wxVERTICAL);
    sumOuter->Add(summaryCtrl, 1, wxEXPAND | wxALL, doneDlg.FromDIP(12));
    summaryCard->SetSizer(sumOuter);
    doneRoot->Add(summaryCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, doneDlg.FromDIP(12));

    auto* doneBtnRow = new wxBoxSizer(wxHORIZONTAL);
    doneBtnRow->AddStretchSpacer(1);
    auto* closeDoneBtn = new lixteen::wb::MacToolbarButton(
        &doneDlg, wxID_CLOSE, wxString::FromUTF8("关闭"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    closeDoneBtn->SetUseParentBg(true);
    closeDoneBtn->SetMinHeightDip(32);
    closeDoneBtn->ApplyTheme(m_uiPrefs.dark_ui);
    closeDoneBtn->Bind(wxEVT_BUTTON, [&doneDlg](wxCommandEvent&) { doneDlg.EndModal(wxID_CLOSE); });
    doneBtnRow->Add(closeDoneBtn, 0, wxRIGHT, doneDlg.FromDIP(10));

    auto* openDirBtn = new lixteen::wb::MacToolbarButton(
        &doneDlg, wxID_OK, wxString::FromUTF8("打开导出目录"),
        lixteen::wb::MacIconId::OpenFolder, lixteen::wb::MacButtonVariant::PrimaryAccent);
    openDirBtn->SetUseParentBg(true);
    openDirBtn->SetMinHeightDip(32);
    openDirBtn->ApplyTheme(m_uiPrefs.dark_ui);
    openDirBtn->Bind(wxEVT_BUTTON, [&doneDlg, outDir = res.output_dir](wxCommandEvent&)
    {
        wxLaunchDefaultApplication(PathToWx(outDir));
        doneDlg.EndModal(wxID_OK);
    });
    doneBtnRow->Add(openDirBtn, 0);
    doneRoot->Add(doneBtnRow, 0, wxEXPAND | wxALL, doneDlg.FromDIP(16));

    doneDlg.SetSizer(doneRoot);
    doneDlg.Layout();
    lixteen::wb::SyncWindowSubtreeExplorerTheme(&doneDlg, m_uiPrefs.dark_ui);
    doneDlg.CentreOnParent();
    doneDlg.ShowModal();
    return true;
}

void LIXTEEN_WORKBENCH_HOST::PromptExportAltiumProject()
{
    (void)ShowAltiumExportModal(false, nullptr);
}

