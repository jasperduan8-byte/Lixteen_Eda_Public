// Lixteen EDA Workbench Host — Theme, Typography, UI Preferences, Embedded Chrome & DPI domain.
#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_help_center_dialog.h"
#include <lixteen_snap_runtime.h>
#include <lixteen_perf_scope.h>
#include <lixteen_vector_icons.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>

using namespace lixteen::wb::host_detail;

const std::vector<std::string>& LIXTEEN_WORKBENCH_HOST::SupportedCanvasFonts()
{
    static const std::vector<std::string> kFonts = {
        "Times New Roman",
        "Sarasa UI SC",
        "Resource Han Rounded CN",
        "Microsoft YaHei",
        "Inter",
        "osifont",
        "Arial",
        "KiCad Font",
    };
    return kFonts;
}

void LIXTEEN_WORKBENCH_HOST::LoadUiPreferences()
{
    LixteenEnsurePrivateUiFontsLoaded();
    m_uiPrefs = LixteenUiPreferences{};
    m_uiPrefs.color_theme       = SafeUtf8(COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_LIGHT);
    const double recDefaultPt   = LixteenGetRecommendedUiFontPt(m_managerFrame);
    m_uiPrefs.theme_mode        = "light";
    m_uiPrefs.dark_ui           = false;
    m_uiPrefs.ui_font_pt        = recDefaultPt;
    m_uiPrefs.ui_font_custom    = false;
    m_uiPrefs.ui_font_scale     = "medium";
    m_uiPrefs.graphics_perf_mode = "auto";
    m_uiPrefs.ai_quick_commands = DefaultAiQuickCommands();

    loadCustomHotkeysFile();
    applyCustomHotkeysToActionList(false, false);

    const std::filesystem::path prefsPath =
        std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "lixteen_ui_prefs.json";
    const std::string raw = ReadWholeTextFile(prefsPath);
    if (raw.empty())
    {
        LixteenSetActiveThemeMode(LIXTEEN_THEME_MODE::LIGHT);
        LixteenSetUiFontPt(recDefaultPt);
        m_uiPrefs.ui_font_scale = LixteenUiFontScaleKey(LixteenGetUiFontScale());
        const auto defSnap = lixteen::contracts::MakeDefaultSnapConfig();
        m_uiPrefs.snap_config_json = lixteen::contracts::EncodeSnapConfigJson(defSnap);
        LixteenSetSnapConfig(defSnap);
        return;
    }

    const nlohmann::json parsed = nlohmann::json::parse(raw, nullptr, false);
    if (!parsed.is_object())
    {
        LixteenSetActiveThemeMode(LIXTEEN_THEME_MODE::LIGHT);
        LixteenSetUiFontPt(recDefaultPt);
        m_uiPrefs.ui_font_scale = LixteenUiFontScaleKey(LixteenGetUiFontScale());
        const auto defSnap = lixteen::contracts::MakeDefaultSnapConfig();
        m_uiPrefs.snap_config_json = lixteen::contracts::EncodeSnapConfigJson(defSnap);
        LixteenSetSnapConfig(defSnap);
        return;
    }

    const int         prefsVersion = parsed.value("version", 1);
    const auto&       fonts        = SupportedCanvasFonts();
    const std::string loadedFont   = parsed.value("canvas_font", std::string("Times New Roman"));
    if (std::find(fonts.begin(), fonts.end(), loadedFont) != fonts.end())
    {
        m_uiPrefs.canvas_font =
            (prefsVersion < 10 &&
             (loadedFont == "Resource Han Rounded CN" || loadedFont == "Sarasa UI SC" ||
              loadedFont == "Inter" || loadedFont == "Microsoft YaHei"))
                ? std::string("Times New Roman")
                : loadedFont;
    }

    const std::string loadedFallback = parsed.value("cjk_fallback_font", std::string("Sarasa UI SC"));
    if (!loadedFallback.empty())
    {
        m_uiPrefs.cjk_fallback_font =
            (prefsVersion < 10 &&
             (loadedFallback == "Resource Han Rounded CN" || loadedFallback == "Microsoft YaHei"))
                ? std::string("Sarasa UI SC")
                : loadedFallback;
    }

    m_uiPrefs.dark_ui              = parsed.value("dark_ui", false);
    const bool loadedCustom        = (prefsVersion >= 6) && parsed.value("ui_font_custom", false);
    double     loadedPt            = recDefaultPt;
    if (loadedCustom && parsed.contains("ui_font_pt") && parsed["ui_font_pt"].is_number())
    {
        loadedPt = std::clamp(parsed["ui_font_pt"].get<double>(),
                              kLixteenUiFontMinPt, kLixteenUiFontMaxPt);
    }
    m_uiPrefs.ui_font_custom = loadedCustom;
    m_uiPrefs.ui_font_pt     = std::round(loadedPt * 10.0) / 10.0;
    LixteenSetUiFontPt(m_uiPrefs.ui_font_pt);
    m_uiPrefs.ui_font_scale  = LixteenUiFontScaleKey(LixteenGetUiFontScale());
    m_uiPrefs.show_footprint_badge =
        (prefsVersion < 4) ? false : parsed.value("show_footprint_badge", false);
    m_uiPrefs.compact_toolbars      = parsed.value("compact_toolbars", true);
    m_uiPrefs.ad_right_drag_pan     = parsed.value("ad_right_drag_pan", true);
    m_uiPrefs.cross_probing_enabled        = parsed.value("cross_probing_enabled", true);
    m_uiPrefs.pcb_click_auto_highlight_net = parsed.value("pcb_click_auto_highlight_net", false);
    m_uiPrefs.show_quick_parts_bar         = parsed.value("show_quick_parts_bar", true);
    m_uiPrefs.sch_page_protect      = parsed.value("sch_page_protect", true);
    m_uiPrefs.pcb_layers_at_bottom  = parsed.value("pcb_layers_at_bottom", true);
    m_uiPrefs.ergonomic_zoom_v1     = parsed.value("ergonomic_zoom_v1", false);
    m_uiPrefs.net_search_dock_left    = parsed.value("net_search_dock_left", false);
    {
        const int cCanvas = (parsed.value("custom_canvas_type", 1) == 2) ? 2 : 1;
        const int cAa     = std::clamp(parsed.value("custom_aa_mode", 2), 0, 2);
        m_uiPrefs.custom_canvas_type = cCanvas;
        m_uiPrefs.custom_aa_mode     = cAa;
        LixteenSetCustomGraphicsOverride(cCanvas, cAa);

        const LIXTEEN_GRAPHICS_PERF_MODE gm = LixteenGraphicsPerfModeFromKey(
            parsed.value("graphics_perf_mode", std::string("auto")));
        m_uiPrefs.graphics_perf_mode = LixteenGraphicsPerfModeKey(gm);
        LixteenSetGraphicsPerfMode(gm);
    }
    m_uiPrefs.skipped_update_version  = parsed.value("skipped_update_version", std::string());
    m_uiPrefs.auto_save_enabled       = parsed.value("auto_save_enabled", true);
    m_uiPrefs.auto_save_interval_min  = std::clamp(parsed.value("auto_save_interval_min", 5), 1, 60);
    m_uiPrefs.auto_save_on_deactivate = parsed.value("auto_save_on_deactivate", true);
    m_uiPrefs.auto_save_use_custom_dir = parsed.value("auto_save_use_custom_dir", false);
    m_uiPrefs.auto_save_custom_dir    = parsed.value("auto_save_custom_dir", std::string());
    m_uiPrefs.auto_save_keep_count    = std::clamp(parsed.value("auto_save_keep_count", 10), 1, 100);
    m_uiPrefs.ui_language             = parsed.value("ui_language", std::string("zh_CN"));
    m_uiPrefs.ui_font_family          =
        (prefsVersion < 9)
            ? std::string("Resource Han Rounded CN")
            : parsed.value("ui_font_family", std::string("Resource Han Rounded CN"));
    m_uiPrefs.pcb_copper_pad_conn     = std::clamp(parsed.value("pcb_copper_pad_conn", 1), 0, 2);
    m_uiPrefs.pcb_copper_via_solid    = parsed.value("pcb_copper_via_solid", true);
    m_uiPrefs.pcb_copper_dynamic_live = parsed.value("pcb_copper_dynamic_live", true);
    m_uiPrefs.pcb_copper_spoke_width_mm = std::clamp(parsed.value("pcb_copper_spoke_width_mm", 0.25), 0.05, 5.0);
    m_uiPrefs.pcb_copper_gap_mm       = std::clamp(parsed.value("pcb_copper_gap_mm", 0.25), 0.05, 5.0);
    m_uiPrefs.pcb_copper_min_width_mm = std::clamp(parsed.value("pcb_copper_min_width_mm", 0.20), 0.05, 5.0);
    m_uiPrefs.pcb_copper_clearance_mm = std::clamp(parsed.value("pcb_copper_clearance_mm", 0.25), 0.05, 10.0);
    m_uiPrefs.pcb_copper_island_mode  = std::clamp(parsed.value("pcb_copper_island_mode", 0), 0, 2);
    m_uiPrefs.pcb_copper_min_island_mm2 = std::clamp(parsed.value("pcb_copper_min_island_mm2", 10.0), 0.1, 1000.0);
    m_uiPrefs.pcb_copper_corner_style = std::clamp(parsed.value("pcb_copper_corner_style", 2), 0, 2);
    m_uiPrefs.pcb_copper_corner_rad_mm = std::clamp(parsed.value("pcb_copper_corner_rad_mm", 0.50), 0.0, 20.0);
    m_uiPrefs.pcb_pns_obstacle_mode   = std::clamp(parsed.value("pcb_pns_obstacle_mode", 2), 0, 2);
    m_uiPrefs.pcb_pns_corner_mode     = std::clamp(parsed.value("pcb_pns_corner_mode", 0), 0, 2);
    m_uiPrefs.pcb_teardrops_default   = parsed.value("pcb_teardrops_default", true);
    m_uiPrefs.pcb_pns_remove_loops    = parsed.value("pcb_pns_remove_loops", true);
    m_uiPrefs.pcb_3d_suspend_on_2d    = parsed.value("pcb_3d_suspend_on_2d", true);
    m_uiPrefs.pcb_3d_left_orbit       = parsed.value("pcb_3d_left_orbit", true);
    m_uiPrefs.hot_doc_retention_mode = std::clamp(parsed.value("hot_doc_retention_mode", 0), 0, 2);
    {
        int loadedHotPct = lixteen::workbench::kDefaultHotDocFreeRamPercent;
        if (parsed.contains("hot_doc_free_ram_percent"))
        {
            const auto& jPct = parsed["hot_doc_free_ram_percent"];
            if (jPct.is_number_integer())
            {
                loadedHotPct = jPct.get<int>();
            }
            else if (jPct.is_number())
            {
                loadedHotPct = static_cast<int>(std::lround(jPct.get<double>()));
            }
            else if (jPct.is_string())
            {
                int parsedStrPct = loadedHotPct;
                if (lixteen::workbench::ParseHotDocFreeRamPercentText(jPct.get<std::string>(), parsedStrPct))
                {
                    loadedHotPct = parsedStrPct;
                }
            }
        }
        m_uiPrefs.hot_doc_free_ram_percent =
            lixteen::workbench::ClampHotDocFreeRamPercent(loadedHotPct);
    }
    {
        lixteen::contracts::SnapConfigState loadedSnap = lixteen::contracts::MakeDefaultSnapConfig();
        if (parsed.contains("snap_config") && parsed["snap_config"].is_object())
        {
            (void)lixteen::contracts::DecodeSnapConfigJson(parsed["snap_config"].dump(), loadedSnap);
        }
        m_uiPrefs.snap_config_json = lixteen::contracts::EncodeSnapConfigJson(loadedSnap);
        LixteenSetSnapConfig(loadedSnap);
    }
    if (prefsVersion < 8)
    {
        if (COMMON_SETTINGS* commonCfg = Pgm().GetCommonSettings())
        {
            if (commonCfg->m_Input.drag_left == MOUSE_DRAG_ACTION::DRAG_SELECTED)
            {
                commonCfg->m_Input.drag_left = MOUSE_DRAG_ACTION::DRAG_ANY;
                Pgm().GetSettingsManager().Save(commonCfg);
            }
        }
    }
    if (parsed.contains("pane_layouts") && parsed["pane_layouts"].is_object())
    {
        m_uiPrefs.pane_layouts_json = parsed["pane_layouts"].dump();
    }
    else
    {
        m_uiPrefs.pane_layouts_json = "{}";
    }

    if (parsed.contains("ai_quick_commands") && parsed["ai_quick_commands"].is_array())
    {
        std::vector<LixteenAiQuickCommand> loadedCmds;
        for (const auto& item : parsed["ai_quick_commands"])
        {
            if (!item.is_object()) continue;
            LixteenAiQuickCommand cmd;
            cmd.id          = item.value("id", std::string());
            cmd.title       = item.value("title", std::string());
            cmd.prompt      = item.value("prompt", std::string());
            cmd.action_kind = item.value("action_kind", std::string("prompt"));
            if (cmd.title.empty()) continue;
            if (cmd.id.empty())
                cmd.id = "cmd_" + std::to_string(loadedCmds.size() + 1);
            if (cmd.action_kind != "prompt" && cmd.action_kind != "send_now" &&
                cmd.action_kind != "builtin_fab" && cmd.action_kind != "builtin_inspector")
            {
                cmd.action_kind = "prompt";
            }
            loadedCmds.push_back(std::move(cmd));
            if (loadedCmds.size() >= 8) break;
        }
        if (!loadedCmds.empty())
        {
            m_uiPrefs.ai_quick_commands = std::move(loadedCmds);
        }
    }

    // Unified Lixteen standard keymap (individual keys remain freely customizable via Hotkeys Center)
    m_uiPrefs.hotkey_profile = "ad";

    std::string loadedMode = parsed.value("theme_mode", std::string());
    const std::string rawColorTheme = parsed.value("color_theme", std::string());
    if (loadedMode.empty())
    {
        if (m_uiPrefs.dark_ui)
            loadedMode = "dark";
        else if (rawColorTheme == SafeUtf8(COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_EYECARE))
            loadedMode = "eyecare";
        else
            loadedMode = "light";
    }
    const LIXTEEN_THEME_MODE mode = LixteenThemeModeFromKey(loadedMode);
    m_uiPrefs.theme_mode          = LixteenThemeModeKey(mode);
    m_uiPrefs.dark_ui             = (mode == LIXTEEN_THEME_MODE::DARK);

    const std::string builtinThemeForMode = SafeUtf8(
        mode == LIXTEEN_THEME_MODE::DARK
            ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_DARK
            : (mode == LIXTEEN_THEME_MODE::EYECARE
                   ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_EYECARE
                   : COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_LIGHT));
    const bool isBuiltinLixteenTheme =
        rawColorTheme.empty() ||
        rawColorTheme == SafeUtf8(COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_LIGHT) ||
        rawColorTheme == SafeUtf8(COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_DARK) ||
        rawColorTheme == SafeUtf8(COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_EYECARE);
    // Always keep built-in Lixteen canvas color theme synchronized with theme_mode so Dark / EyeCare
    // never get stuck with a warm-paper _lixteen_ad_light schematic canvas from stale prefs.
    m_uiPrefs.color_theme = isBuiltinLixteenTheme ? builtinThemeForMode : rawColorTheme;
    LixteenSetActiveThemeMode(mode);
}

bool LIXTEEN_WORKBENCH_HOST::SaveUiPreferences(bool aImmediate) const
{
    if (!aImmediate && m_managerFrame && !m_appClosing && !isAutoTestModeActive())
    {
        m_prefsSaveDirty = true;
        if (!m_prefsSaveTimer)
        {
            m_prefsSaveTimer = new wxTimer();
            m_prefsSaveTimer->Bind(wxEVT_TIMER, [this](wxTimerEvent&)
            {
                if (m_prefsSaveDirty && !m_appClosing)
                {
                    m_prefsSaveDirty = false;
                    writeUiPreferencesNow();
                }
            });
        }
        m_prefsSaveTimer->StartOnce(650);
        return true;
    }
    m_prefsSaveDirty = false;
    if (m_prefsSaveTimer && m_prefsSaveTimer->IsRunning())
    {
        m_prefsSaveTimer->Stop();
    }
    return writeUiPreferencesNow();
}

bool LIXTEEN_WORKBENCH_HOST::writeUiPreferencesNow() const
{
    const std::filesystem::path prefsPath =
        std::filesystem::path(PATHS::GetUserSettingsPath().wc_str()) / "lixteen_ui_prefs.json";
    nlohmann::json quickCmdsArr = nlohmann::json::array();
    const auto& cmdsToSave =
        m_uiPrefs.ai_quick_commands.empty() ? DefaultAiQuickCommands() : m_uiPrefs.ai_quick_commands;
    for (const auto& c : cmdsToSave)
    {
        quickCmdsArr.push_back({
            {"id", c.id},
            {"title", c.title},
            {"prompt", c.prompt},
            {"action_kind", c.action_kind},
        });
    }

    nlohmann::json snapJsonObj = nlohmann::json::parse(
        lixteen::contracts::EncodeSnapConfigJson(LixteenGetSnapConfig()), nullptr, false);
    if (!snapJsonObj.is_object())
        snapJsonObj = nlohmann::json::object();

    const nlohmann::json obj = {
        {"version", 10},
        {"canvas_font", m_uiPrefs.canvas_font},
        {"cjk_fallback_font", m_uiPrefs.cjk_fallback_font},
        {"color_theme", m_uiPrefs.color_theme},
        {"theme_mode", m_uiPrefs.theme_mode},
        {"dark_ui", m_uiPrefs.dark_ui},
        {"ui_font_pt", m_uiPrefs.ui_font_pt},
        {"ui_font_custom", m_uiPrefs.ui_font_custom},
        {"ui_font_scale", m_uiPrefs.ui_font_scale},
        {"show_footprint_badge", m_uiPrefs.show_footprint_badge},
        {"compact_toolbars", m_uiPrefs.compact_toolbars},
        {"ad_right_drag_pan", m_uiPrefs.ad_right_drag_pan},
        {"hotkey_profile", m_uiPrefs.hotkey_profile},
        {"cross_probing_enabled", m_uiPrefs.cross_probing_enabled},
        {"pcb_click_auto_highlight_net", m_uiPrefs.pcb_click_auto_highlight_net},
        {"show_quick_parts_bar", m_uiPrefs.show_quick_parts_bar},
        {"sch_page_protect", m_uiPrefs.sch_page_protect},
        {"pcb_layers_at_bottom", m_uiPrefs.pcb_layers_at_bottom},
        {"ergonomic_zoom_v1", m_uiPrefs.ergonomic_zoom_v1},
        {"net_search_dock_left", m_uiPrefs.net_search_dock_left},
        {"graphics_perf_mode", m_uiPrefs.graphics_perf_mode},
        {"custom_canvas_type", m_uiPrefs.custom_canvas_type},
        {"custom_aa_mode", m_uiPrefs.custom_aa_mode},
        {"skipped_update_version", m_uiPrefs.skipped_update_version},
        {"auto_save_enabled", m_uiPrefs.auto_save_enabled},
        {"auto_save_interval_min", m_uiPrefs.auto_save_interval_min},
        {"auto_save_on_deactivate", m_uiPrefs.auto_save_on_deactivate},
        {"auto_save_use_custom_dir", m_uiPrefs.auto_save_use_custom_dir},
        {"auto_save_custom_dir", m_uiPrefs.auto_save_custom_dir},
        {"auto_save_keep_count", m_uiPrefs.auto_save_keep_count},
        {"ui_language", m_uiPrefs.ui_language},
        {"ui_font_family", m_uiPrefs.ui_font_family},
        {"pcb_copper_pad_conn", m_uiPrefs.pcb_copper_pad_conn},
        {"pcb_copper_via_solid", m_uiPrefs.pcb_copper_via_solid},
        {"pcb_copper_dynamic_live", m_uiPrefs.pcb_copper_dynamic_live},
        {"pcb_copper_spoke_width_mm", m_uiPrefs.pcb_copper_spoke_width_mm},
        {"pcb_copper_gap_mm", m_uiPrefs.pcb_copper_gap_mm},
        {"pcb_copper_min_width_mm", m_uiPrefs.pcb_copper_min_width_mm},
        {"pcb_copper_clearance_mm", m_uiPrefs.pcb_copper_clearance_mm},
        {"pcb_copper_island_mode", m_uiPrefs.pcb_copper_island_mode},
        {"pcb_copper_min_island_mm2", m_uiPrefs.pcb_copper_min_island_mm2},
        {"pcb_copper_corner_style", m_uiPrefs.pcb_copper_corner_style},
        {"pcb_copper_corner_rad_mm", m_uiPrefs.pcb_copper_corner_rad_mm},
        {"pcb_pns_obstacle_mode", m_uiPrefs.pcb_pns_obstacle_mode},
        {"pcb_pns_corner_mode", m_uiPrefs.pcb_pns_corner_mode},
        {"pcb_teardrops_default", m_uiPrefs.pcb_teardrops_default},
        {"pcb_pns_remove_loops", m_uiPrefs.pcb_pns_remove_loops},
        {"pcb_3d_suspend_on_2d", m_uiPrefs.pcb_3d_suspend_on_2d},
        {"pcb_3d_left_orbit", m_uiPrefs.pcb_3d_left_orbit},
        {"hot_doc_retention_mode", m_uiPrefs.hot_doc_retention_mode},
        {"hot_doc_free_ram_percent",
         lixteen::workbench::ClampHotDocFreeRamPercent(m_uiPrefs.hot_doc_free_ram_percent)},
        {"snap_config", snapJsonObj},
        {"pane_layouts", ParsePaneLayoutsObject(m_uiPrefs.pane_layouts_json)},
        {"ai_quick_commands", quickCmdsArr},
    };
    WriteWholeTextFile(prefsPath, obj.dump(2) + "\n");
    std::error_code ec;
    const bool      ok = std::filesystem::exists(prefsPath, ec);
    if (ok)
    {
        const_cast<LIXTEEN_WORKBENCH_HOST*>(this)->ScheduleDebouncedCloudPush("ui_prefs");
    }
    return ok;
}

std::vector<LixteenAiQuickCommand> LIXTEEN_WORKBENCH_HOST::DefaultAiQuickCommands()
{
    return {
        {"sch_review",
         "审原理图",
         "按完整原理图审图清单仅深度审查当前原理图（未画 PCB 时不查 PCB/DRC）：核查 ERC、相似分网/悬空脚、BGA/QFN 封装错配、电源耐压降额、Buck FB 分压公式验算、LDO 热核算、BST/EN/PG/防倒灌、去耦、USB-C 独立 5.1k CC/I2C/晶振 CL 及测试点 TP，按严重程度汇总。",
         "prompt"},
        {"pcb_review",
         "审PCB",
         "按完整 PCB 审图清单深度审查当前 PCB：重点排查 BGA/QFN 封装错建与原理图网表一致性、器件越界碰撞及安装孔避让、连接器朝向、去耦焊盘级距离(pad_to_pad_mm)与反接、Buck 热环路/FB/SW、差分等长与参考面回流过孔、电源线宽与单过孔瓶颈、TVS 距离及未灌铜/立碑/盘中孔/丝印。",
         "prompt"},
        {"datasheet_check",
         "查手册",
         "结合已配置的参考文件夹（`read_reference_material` 递归检索本地 PDF/参考工程/规范文档）、器件 `component_datasheets` 链接及联网 `web_search_datasheet`，核对当前核心芯片的官方 Datasheet 引脚定义、Abs Max 极限参数、Vref 分压、典型外围、Layout Guidelines 与 PCB 封装焊盘映射。",
         "prompt"},
        {"fab_pkg",
         "制板包",
         "打开一键导出 Gerber / 钻孔 / BOM / 贴片坐标制板包窗口。",
         "builtin_fab"},
    };
}

const std::vector<LixteenAiQuickCommand>& LIXTEEN_WORKBENCH_HOST::GetAiQuickCommands() const
{
    if (!m_uiPrefs.ai_quick_commands.empty())
    {
        return m_uiPrefs.ai_quick_commands;
    }
    static const std::vector<LixteenAiQuickCommand> kFallback = DefaultAiQuickCommands();
    return kFallback;
}

void LIXTEEN_WORKBENCH_HOST::SetAiQuickCommands(std::vector<LixteenAiQuickCommand> aCmds, bool aPersist)
{
    std::vector<LixteenAiQuickCommand> sanitized;
    for (auto& c : aCmds)
    {
        auto trimStr = [](std::string s) -> std::string
        {
            const auto f = s.find_first_not_of(" \t\r\n");
            if (f == std::string::npos) return {};
            return s.substr(f, s.find_last_not_of(" \t\r\n") - f + 1);
        };
        c.title  = trimStr(c.title);
        c.prompt = trimStr(c.prompt);
        if (c.title.empty()) continue;
        if (c.id.empty()) c.id = "custom_" + std::to_string(sanitized.size() + 1);
        if (c.action_kind != "prompt" && c.action_kind != "send_now" &&
            c.action_kind != "builtin_fab" && c.action_kind != "builtin_inspector")
        {
            c.action_kind = "prompt";
        }
        sanitized.push_back(std::move(c));
        if (sanitized.size() >= 8) break;
    }
    if (sanitized.empty())
    {
        sanitized = DefaultAiQuickCommands();
    }
    m_uiPrefs.ai_quick_commands = std::move(sanitized);
    if (aPersist)
    {
        SaveUiPreferences(true);
    }
    if (m_agentPane)
    {
        m_agentPane->RebuildQuickCommandBar();
    }
}

void LIXTEEN_WORKBENCH_HOST::ResetAiQuickCommandsToDefault(bool aPersist)
{
    SetAiQuickCommands(DefaultAiQuickCommands(), aPersist);
}

void LIXTEEN_WORKBENCH_HOST::OpenAiQuickCommandsManagerDialog(
    wxWindow* aParent,
    int aSelectIndex,
    const std::string& aPrefillNewPrompt)
{
    wxWindow* parent = aParent ? aParent : static_cast<wxWindow*>(m_managerFrame);
    const bool dark  = m_uiPrefs.dark_ui;
    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(dark);

    std::vector<LixteenAiQuickCommand> items = GetAiQuickCommands();
    if (!aPrefillNewPrompt.empty() && items.size() < 8)
    {
        items.push_back({
            "custom_" + std::to_string(items.size() + 1),
            "自定义指令",
            aPrefillNewPrompt,
            "prompt"
        });
        aSelectIndex = static_cast<int>(items.size()) - 1;
    }
    int activeIdx = (aSelectIndex >= 0 && static_cast<size_t>(aSelectIndex) < items.size())
                        ? aSelectIndex
                        : 0;

    wxDialog dlg(parent, wxID_ANY, wxString::FromUTF8("自定义 AI 快捷指令"),
                 wxDefaultPosition, wxSize(600, 460),
                 wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    dlg.SetBackgroundColour(pal.chromeBg);
    lixteen::wb::ApplyMacWindowTitlebarTheme(&dlg, dark);

    auto* root = new wxBoxSizer(wxVERTICAL);

    auto* desc = new wxStaticText(&dlg, wxID_ANY,
        wxString::FromUTF8("自由定制 AI 助手输入框上方的快捷按钮（最多 8 项，前 4 项常驻单行、其余自动收纳至“更多”，支持右键快捷编辑）："));
    desc->Wrap(560);
    desc->SetForegroundColour(pal.textSecondary);
    root->Add(desc, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(14));

    // Top chip selector bar + Add / Template / Reset actions
    auto* chipCard = new lixteen::wb::MacCardPanel(&dlg, 10);
    chipCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* chipCardSz = new wxBoxSizer(wxVERTICAL);

    auto* chipRowPanel = new wxPanel(chipCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    chipRowPanel->SetBackgroundColour(pal.surfaceBg);
    auto* chipRowSz = new wxWrapSizer(wxHORIZONTAL);
    chipRowPanel->SetSizer(chipRowSz);
    chipCardSz->Add(chipRowPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(10));

    auto* opsRow = new wxBoxSizer(wxHORIZONTAL);
    auto* addBtn = new lixteen::wb::MacToolbarButton(
        chipCard, wxID_ANY, wxString::FromUTF8("+ 新增指令"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::Capsule);
    addBtn->SetUseParentBg(true);
    addBtn->SetMinHeightDip(26);
    addBtn->ApplyTheme(dark);

    auto* tplBtn = new lixteen::wb::MacToolbarButton(
        chipCard, wxID_ANY, wxString::FromUTF8("从工程模板添加"),
        lixteen::wb::MacIconId::DocumentSheet, lixteen::wb::MacButtonVariant::Capsule);
    tplBtn->SetUseParentBg(true);
    tplBtn->SetHasDropdown(true);
    tplBtn->SetMinHeightDip(26);
    tplBtn->ApplyTheme(dark);

    auto* moveLBtn = new lixteen::wb::MacToolbarButton(
        chipCard, wxID_ANY, wxString::FromUTF8("前移"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    moveLBtn->SetUseParentBg(true);
    moveLBtn->SetMinHeightDip(26);
    moveLBtn->ApplyTheme(dark);

    auto* moveRBtn = new lixteen::wb::MacToolbarButton(
        chipCard, wxID_ANY, wxString::FromUTF8("后移"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::QuickChip);
    moveRBtn->SetUseParentBg(true);
    moveRBtn->SetMinHeightDip(26);
    moveRBtn->ApplyTheme(dark);

    auto* delBtn = new lixteen::wb::MacToolbarButton(
        chipCard, wxID_ANY, wxString::FromUTF8("删除"),
        lixteen::wb::MacIconId::DeleteEraser, lixteen::wb::MacButtonVariant::DangerSoft);
    delBtn->SetUseParentBg(true);
    delBtn->SetMinHeightDip(26);
    delBtn->ApplyTheme(dark);

    opsRow->Add(addBtn, 0, wxRIGHT, dlg.FromDIP(6));
    opsRow->Add(tplBtn, 0, wxRIGHT, dlg.FromDIP(6));
    opsRow->AddStretchSpacer(1);
    opsRow->Add(moveLBtn, 0, wxRIGHT, dlg.FromDIP(4));
    opsRow->Add(moveRBtn, 0, wxRIGHT, dlg.FromDIP(6));
    opsRow->Add(delBtn, 0);
    chipCardSz->Add(opsRow, 0, wxEXPAND | wxALL, dlg.FromDIP(10));
    chipCard->SetSizer(chipCardSz);
    root->Add(chipCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    // Selected command editor card
    auto* edCard = new lixteen::wb::MacCardPanel(&dlg, 10);
    edCard->SetCardColours(pal.surfaceBg, pal.hairline);
    auto* edSz = new wxBoxSizer(wxVERTICAL);

    auto* formGrid = new wxFlexGridSizer(2, dlg.FromDIP(8), dlg.FromDIP(10));
    formGrid->AddGrowableCol(1, 1);

    auto* titleLbl = new wxStaticText(edCard, wxID_ANY, wxString::FromUTF8("按钮名称:"));
    titleLbl->SetBackgroundColour(pal.surfaceBg);
    titleLbl->SetForegroundColour(pal.textPrimary);
    auto* titleCtrl = new wxTextCtrl(edCard, wxID_ANY, wxEmptyString);
    titleCtrl->SetBackgroundColour(pal.inputBg);
    titleCtrl->SetForegroundColour(pal.textPrimary);
    formGrid->Add(titleLbl, 0, wxALIGN_CENTER_VERTICAL);
    formGrid->Add(titleCtrl, 1, wxEXPAND);

    auto* kindLbl = new wxStaticText(edCard, wxID_ANY, wxString::FromUTF8("点击行为:"));
    kindLbl->SetBackgroundColour(pal.surfaceBg);
    kindLbl->SetForegroundColour(pal.textPrimary);
    std::vector<lixteen::wb::MacSegmentedControl::SegmentItem> kindItems = {
        {lixteen::wb::MacIconId::None, wxString::FromUTF8("填入输入框"), wxString()},
        {lixteen::wb::MacIconId::None, wxString::FromUTF8("立即发送"), wxString()},
        {lixteen::wb::MacIconId::None, wxString::FromUTF8("制板包弹窗"), wxString()},
        {lixteen::wb::MacIconId::None, wxString::FromUTF8("规则面板"), wxString()},
    };
    auto* kindSeg = new lixteen::wb::MacSegmentedControl(edCard, wxID_ANY, std::move(kindItems));
    kindSeg->SetUseParentBg(true);
    kindSeg->ApplyTheme(dark);
    formGrid->Add(kindLbl, 0, wxALIGN_CENTER_VERTICAL);
    formGrid->Add(kindSeg, 1, wxEXPAND);

    edSz->Add(formGrid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    auto* promptLbl = new wxStaticText(edCard, wxID_ANY,
        wxString::FromUTF8("自定义 Prompt 指令内容（选择“填入输入框”或“立即发送”时生效）:"));
    promptLbl->SetBackgroundColour(pal.surfaceBg);
    promptLbl->SetForegroundColour(pal.textSecondary);
    edSz->Add(promptLbl, 0, wxLEFT | wxRIGHT | wxTOP, dlg.FromDIP(12));

    auto* promptCtrl = new wxTextCtrl(edCard, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                      dlg.FromDIP(wxSize(-1, 104)), wxTE_MULTILINE | wxTE_WORDWRAP);
    promptCtrl->SetBackgroundColour(pal.inputBg);
    promptCtrl->SetForegroundColour(pal.textPrimary);
    edSz->Add(promptCtrl, 1, wxEXPAND | wxALL, dlg.FromDIP(12));
    edCard->SetSizer(edSz);
    root->Add(edCard, 1, wxEXPAND | wxALL, dlg.FromDIP(12));

    bool updatingUi = false;
    auto kindToIdx = [](const std::string& k) -> int
    {
        if (k == "send_now") return 1;
        if (k == "builtin_fab") return 2;
        if (k == "builtin_inspector") return 3;
        return 0;
    };
    auto idxToKind = [](int idx) -> std::string
    {
        if (idx == 1) return "send_now";
        if (idx == 2) return "builtin_fab";
        if (idx == 3) return "builtin_inspector";
        return "prompt";
    };

    auto commitActiveEdits = [&]()
    {
        if (updatingUi || activeIdx < 0 || static_cast<size_t>(activeIdx) >= items.size())
            return;
        items[static_cast<size_t>(activeIdx)].title       = SafeUtf8(titleCtrl->GetValue());
        items[static_cast<size_t>(activeIdx)].prompt      = SafeUtf8(promptCtrl->GetValue());
        items[static_cast<size_t>(activeIdx)].action_kind = idxToKind(kindSeg->GetSelectedIndex());
    };

    std::function<void()> rebuildUi;
    rebuildUi = [&]()
    {
        updatingUi = true;
        if (items.empty())
            items = DefaultAiQuickCommands();
        activeIdx = std::clamp(activeIdx, 0, static_cast<int>(items.size()) - 1);

        chipRowPanel->Freeze();
        lixteen::wb::SafeClearSizer(chipRowSz);
        for (size_t i = 0; i < items.size(); ++i)
        {
            const std::string lbl = items[i].title.empty() ? ("指令 " + std::to_string(i + 1)) : items[i].title;
            auto* b = new lixteen::wb::MacToolbarButton(
                chipRowPanel, wxID_ANY, wxString::FromUTF8(lbl),
                lixteen::wb::MacIconId::None,
                (static_cast<int>(i) == activeIdx)
                    ? lixteen::wb::MacButtonVariant::TintedAccent
                    : lixteen::wb::MacButtonVariant::Capsule);
            b->SetUseParentBg(true);
            b->SetMinHeightDip(26);
            b->SetActive(static_cast<int>(i) == activeIdx);
            b->ApplyTheme(dark);
            const int targetIdx = static_cast<int>(i);
            b->Bind(wxEVT_BUTTON, [&, targetIdx](wxCommandEvent&)
            {
                commitActiveEdits();
                activeIdx = targetIdx;
                rebuildUi();
            });
            chipRowSz->Add(b, 0, wxRIGHT | wxBOTTOM, dlg.FromDIP(6));
        }
        chipRowPanel->Layout();
        chipRowPanel->Thaw();

        const auto& cur = items[static_cast<size_t>(activeIdx)];
        titleCtrl->ChangeValue(wxString::FromUTF8(cur.title));
        promptCtrl->ChangeValue(wxString::FromUTF8(cur.prompt));
        const int kIdx = kindToIdx(cur.action_kind);
        kindSeg->SetSelectedIndex(kIdx);
        promptCtrl->Enable(kIdx == 0 || kIdx == 1);

        addBtn->Enable(items.size() < 8);
        tplBtn->Enable(items.size() < 8);
        moveLBtn->Enable(activeIdx > 0);
        moveRBtn->Enable(static_cast<size_t>(activeIdx + 1) < items.size());
        delBtn->Enable(items.size() > 1);

        dlg.Layout();
        updatingUi = false;
    };

    titleCtrl->Bind(wxEVT_TEXT, [&](wxCommandEvent&) { commitActiveEdits(); });
    promptCtrl->Bind(wxEVT_TEXT, [&](wxCommandEvent&) { commitActiveEdits(); });
    kindSeg->SetOnChanged([&](int idx)
    {
        commitActiveEdits();
        promptCtrl->Enable(idx == 0 || idx == 1);
    });

    addBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
    {
        commitActiveEdits();
        if (items.size() >= 8) return;
        items.push_back({
            "custom_" + std::to_string(items.size() + 1),
            "新快捷指令",
            "请审查当前图纸的关键网络拓扑与设计规则。",
            "prompt"
        });
        activeIdx = static_cast<int>(items.size()) - 1;
        rebuildUi();
        titleCtrl->SetFocus();
        titleCtrl->SelectAll();
    });

    tplBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
    {
        commitActiveEdits();
        static const std::vector<LixteenAiQuickCommand> kTemplates = {
            {"tpl_sch_rev",   "审原理图",     "仅审查当前原理图的电源拓扑、去耦滤波、上下拉配置、引脚悬空及 ERC 隐患（未画 PCB 时不跑 DRC）。", "prompt"},
            {"tpl_pcb_pwr",   "查电源线宽",   "核查当前 PCB 所有大电流电源与地回流路径的线宽、过孔数量及退耦电容就近摆放。", "prompt"},
            {"tpl_diff_imp",  "查差分阻抗",   "检查当前 PCB 所有高速差分对的阻抗规则、线宽线距、跨分割及组内等长偏差。", "prompt"},
            {"tpl_silk",      "整理丝印",     "检查并优化当前 PCB 器件位号丝印位置，确保方向一致且不压焊盘或过孔。", "prompt"},
            {"tpl_bom_lcsc",  "优选基础库",   "梳理当前工程 BOM，标记可替换为立创 SMT 基础库的高性价比等效器件并核对封装。", "prompt"},
            {"tpl_datasheet", "查手册核引脚", "联网检索当前核心芯片的官方 Datasheet，核对原理图引脚定义、典型外围参数与封装焊盘映射。", "prompt"},
            {"tpl_fab",       "制板包",       "打开一键导出 Gerber / 钻孔 / BOM / 贴片坐标制板包窗口。", "builtin_fab"},
            {"tpl_insp",      "规则面板",     "切换到规则与 AI 检查侧栏面板。", "builtin_inspector"},
        };
        std::vector<lixteen::wb::LixteenMenuEntry> entries;
        for (const auto& t : kTemplates)
        {
            lixteen::wb::LixteenMenuEntry e;
            e.kind   = lixteen::wb::LixteenMenuEntry::Kind::Action;
            e.label  = wxString::FromUTF8(t.title + " — " + (t.prompt.size() > 48 ? (t.prompt.substr(0, 48) + "...") : t.prompt));
            e.action = [&, t]()
            {
                if (items.size() >= 8) return;
                items.push_back(t);
                activeIdx = static_cast<int>(items.size()) - 1;
                rebuildUi();
            };
            entries.push_back(std::move(e));
        }
        lixteen::wb::ShowLixteenPopupMenu(tplBtn, entries);
    });

    moveLBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
    {
        commitActiveEdits();
        if (activeIdx > 0)
        {
            std::swap(items[static_cast<size_t>(activeIdx - 1)], items[static_cast<size_t>(activeIdx)]);
            --activeIdx;
            rebuildUi();
        }
    });
    moveRBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
    {
        commitActiveEdits();
        if (static_cast<size_t>(activeIdx + 1) < items.size())
        {
            std::swap(items[static_cast<size_t>(activeIdx)], items[static_cast<size_t>(activeIdx + 1)]);
            ++activeIdx;
            rebuildUi();
        }
    });
    delBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
    {
        if (items.size() <= 1) return;
        items.erase(items.begin() + activeIdx);
        activeIdx = std::min(activeIdx, static_cast<int>(items.size()) - 1);
        rebuildUi();
    });

    // Bottom bar
    auto* botRow = new wxBoxSizer(wxHORIZONTAL);
    auto* resetBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_ANY, wxString::FromUTF8("恢复默认"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Ghost);
    resetBtn->SetMinHeightDip(30);
    resetBtn->ApplyTheme(dark);
    resetBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
    {
        items     = DefaultAiQuickCommands();
        activeIdx = 0;
        rebuildUi();
    });

    auto* cancelBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_CANCEL, wxString::FromUTF8("取消"),
        lixteen::wb::MacIconId::None, lixteen::wb::MacButtonVariant::Capsule);
    cancelBtn->SetMinHeightDip(30);
    cancelBtn->ApplyTheme(dark);
    cancelBtn->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_CANCEL); });

    auto* saveBtn = new lixteen::wb::MacToolbarButton(
        &dlg, wxID_OK, wxString::FromUTF8("保存并应用"),
        lixteen::wb::MacIconId::AiSparkles, lixteen::wb::MacButtonVariant::PrimaryAccent);
    saveBtn->SetMinHeightDip(30);
    saveBtn->ApplyTheme(dark);
    saveBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
    {
        commitActiveEdits();
        dlg.EndModal(wxID_OK);
    });

    botRow->Add(resetBtn, 0);
    botRow->AddStretchSpacer(1);
    botRow->Add(cancelBtn, 0, wxRIGHT, dlg.FromDIP(8));
    botRow->Add(saveBtn, 0);
    root->Add(botRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(14));

    dlg.SetSizer(root);
    rebuildUi();
    lixteen::wb::SyncWindowSubtreeExplorerTheme(&dlg, dark);
    dlg.CentreOnParent();
    if (dlg.ShowModal() == wxID_OK)
    {
        SetAiQuickCommands(std::move(items), true);
    }
}

void LIXTEEN_WORKBENCH_HOST::applyPlayerInteractionSettings(KIWAY_PLAYER* aPlayer)
{
    if (PgmOrNull())
    {
        if (COMMON_SETTINGS* common = Pgm().GetCommonSettings())
        {
            common->m_Input.drag_right = m_uiPrefs.ad_right_drag_pan ? MOUSE_DRAG_ACTION::PAN
                                                                     : MOUSE_DRAG_ACTION::NONE;
        }
    }

    if (!aPlayer)
    {
        return;
    }

    if (APP_SETTINGS_BASE* cfg = aPlayer->config())
    {
        cfg->m_CrossProbing.on_selection    = m_uiPrefs.cross_probing_enabled;
        cfg->m_CrossProbing.auto_highlight  = m_uiPrefs.pcb_click_auto_highlight_net;
        cfg->m_CrossProbing.center_on_items = m_uiPrefs.cross_probing_enabled;
        cfg->m_CrossProbing.flash_selection = m_uiPrefs.cross_probing_enabled;
    }

    if (aPlayer->GetFrameType() == FRAME_SCH)
    {
        if (EDA_DRAW_FRAME* df = dynamic_cast<EDA_DRAW_FRAME*>(aPlayer))
        {
            KIGFX::GAL_DISPLAY_OPTIONS& galOpts = df->GetGalDisplayOptions();
            if (galOpts.m_gridStyle == KIGFX::GRID_STYLE::DOTS ||
                galOpts.m_gridStyle == KIGFX::GRID_STYLE::SMALL_CROSS)
            {
                galOpts.m_gridStyle     = KIGFX::GRID_STYLE::LINES;
                galOpts.m_gridLineWidth = 0.70;
                galOpts.NotifyChanged();
            }
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::syncEmbeddedPlayerChrome(KIWAY_PLAYER* aPlayer)
{
    LIXTEEN_PERF_SCOPE perf("workbench.chrome");
    if (!aPlayer)
    {
        return;
    }

    ScopedLayoutSaveSuppress layoutGuard(m_suppressLayoutSave);
    wxAuiManager& aui     = aPlayer->GetAuiManager();
    bool          changed = false;
    const bool    compact = m_uiPrefs.compact_toolbars;

    const unsigned int wantFlags = SanitizeSmoothAuiFlags(aui.GetFlags());
    if (aui.GetFlags() != wantFlags)
    {
        aui.SetFlags(wantFlags);
        changed = true;
    }

    auto ensureMovableFloatable = [&changed](wxAuiPaneInfo& p)
    {
        if (!p.IsOk())
        {
            return;
        }
        if (!p.IsMovable() || !p.IsFloatable() || p.IsLeftDockable() ||
            !p.IsRightDockable() || p.IsBottomDockable() || p.IsTopDockable() ||
            !p.HasCloseButton())
        {
            p.Movable(true)
                .Floatable(true)
                .LeftDockable(false)
                .RightDockable(true)
                .BottomDockable(false)
                .TopDockable(false)
                .CloseButton(true);
            changed = true;
        }
    };

    // Hide redundant legacy KiCad editor bottom statusbar & MsgPanel to give the canvas maximum height
    // (coordinates, delta, zoom & clickable grid are unified into LIXTEEN_EDITOR_BOTTOM_STRIP).
    if (wxStatusBar* edSb = aPlayer->GetStatusBar(); edSb && edSb->IsShown())
    {
        edSb->Hide();
        changed = true;
    }
    if (wxAuiPaneInfo& msgPane = aui.GetPane(wxS("MsgPanel")); msgPane.IsOk() && msgPane.IsShown())
    {
        msgPane.Show(false);
        changed = true;
    }

    const std::string    edPrefix = (aPlayer->GetFrameType() == FRAME_PCB_EDITOR) ? "pcb:" : "sch:";
    const nlohmann::json savedLayouts =
        !isAutoTestModeActive() ? ParsePaneLayoutsObject(m_uiPrefs.pane_layouts_json)
                                : nlohmann::json::object();
    const bool needApplySaved =
        !savedLayouts.empty() &&
        (m_playerCustomLayoutChecked.find(aPlayer) == m_playerCustomLayoutChecked.end());
    const bool hasCustomPcbStack =
        !isAutoTestModeActive() &&
        (aPlayer->GetFrameType() == FRAME_PCB_EDITOR) &&
        (savedLayouts.contains("pcb:Properties") || savedLayouts.contains("pcb:LayersManager"));

    for (const wxString& barName : {wxS("TopMainToolbar"), wxS("TopAuxToolbar"),
                                    wxS("LeftToolbar"), wxS("RightToolbar")})
    {
        wxAuiPaneInfo& barPane = aui.GetPane(barName);
        if (barPane.IsOk() && barPane.IsShown() == compact)
        {
            barPane.Show(!compact);
            changed = true;
        }
    }

    if (compact)
    {
        if (!m_selectionFilterUserShown)
        {
            wxAuiPaneInfo& sfPane = aui.GetPane(wxS("SelectionFilter"));
            if (sfPane.IsOk() && sfPane.IsShown())
            {
                sfPane.Show(false);
                changed = true;
            }
        }
        wxAuiPaneInfo& searchPane = aui.GetPane(wxS("Search"));
        if (searchPane.IsOk() && searchPane.IsShown())
        {
            searchPane.Show(false);
            changed = true;
        }
        if (aPlayer->GetFrameType() == FRAME_SCH && !m_hierarchyUserShown)
        {
            wxAuiPaneInfo& hierPane = aui.GetPane(wxS("SchematicHierarchy"));
            if (hierPane.IsOk() && (hierPane.IsShown() || hierPane.IsFloating()))
            {
                hierPane.Dock().Left().Show(false);
                changed = true;
            }
        }
    }

    if (aPlayer->GetFrameType() == FRAME_PCB_EDITOR)
    {
        wxAuiPaneInfo& layersPane = aui.GetPane(wxS("LayersManager"));
        if (layersPane.IsOk())
        {
            ensureMovableFloatable(layersPane);
            const wxSize layersMin(aPlayer->FromDIP(185), aPlayer->FromDIP(200));
            const wxSize layersBest(aPlayer->FromDIP(208), aPlayer->FromDIP(420));
            if (!hasCustomPcbStack &&
                (layersPane.min_size != layersMin || layersPane.best_size != layersBest ||
                 layersPane.dock_proportion != 70000))
            {
                layersPane.MinSize(layersMin).BestSize(layersBest);
                layersPane.dock_proportion = 70000;
                changed                    = true;
            }
        }
    }

    if (aPlayer->GetFrameType() == FRAME_SCH || aPlayer->GetFrameType() == FRAME_PCB_EDITOR)
    {
        perf.Mark("bars");
        const bool hadHost = (m_propLibDockHosts.find(aPlayer) != m_propLibDockHosts.end());
        if (EnsurePropLibDockHost(aPlayer) != nullptr && !hadHost)
        {
            changed = true;
        }
    }

    perf.Mark("host");
    wxAuiPaneInfo& propPane = aui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
    if (propPane.IsOk())
    {
        ensureMovableFloatable(propPane);
        // Leave a usable scrolling viewport below the dock title, selection
        // header and bottom tabs even at the minimum workbench height.
        const bool pcbStack = aPlayer->GetFrameType() == FRAME_PCB_EDITOR && !hasCustomPcbStack;
        const wxSize slimMin(aPlayer->FromDIP(185), aPlayer->FromDIP(pcbStack ? 210 : 110));
        if (propPane.min_size != slimMin)
        {
            propPane.MinSize(slimMin);
            changed = true;
        }
        if (aPlayer->GetFrameType() == FRAME_PCB_EDITOR)
        {
            const wxSize pcbPropBest(aPlayer->FromDIP(208), aPlayer->FromDIP(220));
            if (!hasCustomPcbStack &&
                (propPane.dock_direction != wxAUI_DOCK_RIGHT || propPane.dock_layer != 4 ||
                 propPane.best_size != pcbPropBest || propPane.dock_proportion != 30000))
            {
                propPane.Right().Layer(4).Position(1).BestSize(pcbPropBest);
                propPane.dock_proportion = 30000;
                changed                  = true;
            }
        }
        if (!isAutoTestModeActive() && !hasCustomPcbStack && m_managerFrame &&
            m_managerFrame->GetClientSize().x > 0 &&
            m_managerFrame->GetClientSize().x < m_managerFrame->FromDIP(1680) &&
            propPane.IsShown() &&
            m_playerCustomLayoutChecked.find(aPlayer) == m_playerCustomLayoutChecked.end())
        {
            propPane.Show(false);
            changed = true;
        }
    }

    if (wxAuiPaneInfo& sfPane = aui.GetPane(wxS("SelectionFilter")); sfPane.IsOk())
    {
        ensureMovableFloatable(sfPane);
        const wxSize sfMin(aPlayer->FromDIP(176), aPlayer->FromDIP(84));
        if (sfPane.min_size.y <= 0 || sfPane.min_size.y > aPlayer->FromDIP(120) || sfPane.min_size.x != sfMin.x)
        {
            sfPane.MinSize(sfMin);
            changed = true;
        }
        if (sfPane.dock_proportion <= 0)
        {
            sfPane.dock_proportion = 32000;
            changed = true;
        }
        if (sfPane.best_size.y <= 0)
        {
            sfPane.BestSize(sfPane.best_size.x > 100 ? sfPane.best_size.x : aPlayer->FromDIP(208),
                            aPlayer->FromDIP(210));
            changed = true;
        }
    }

    if (needApplySaved)
    {
        auto applyOrMergeLeft = [&](const std::string& aKey, wxAuiPaneInfo& aPane)
        {
            if (!savedLayouts.contains(aKey) || !savedLayouts[aKey].is_object())
                return;
            if (savedLayouts[aKey].value("dir", std::string()) == "left_tab")
            {
                m_lastNonFloatDock[aKey] = LixteenPaneDockTarget::Left;
                if (savedLayouts[aKey].value("shown", true))
                {
                    MovePaneToLeftSingleTab(aKey, false);
                    changed = true;
                }
                else if (aPane.IsOk() && aPane.IsShown())
                {
                    aPane.Show(false);
                    changed = true;
                }
                return;
            }
            if (ApplySavedEntryToAuiPane(aPane, savedLayouts[aKey]))
            {
                if (savedLayouts[aKey].value("best_w", -1) > 100)
                {
                    m_userCustomWidthKeys.insert(aKey);
                }
                changed = true;
            }
        };
        applyOrMergeLeft(edPrefix + "Properties", propPane);
        if (wxAuiPaneInfo& sfPane = aui.GetPane(wxS("SelectionFilter")); sfPane.IsOk())
        {
            applyOrMergeLeft(edPrefix + "SelectionFilter", sfPane);
        }
        if (aPlayer->GetFrameType() == FRAME_PCB_EDITOR)
        {
            if (wxAuiPaneInfo& layersPane = aui.GetPane(wxS("LayersManager")); layersPane.IsOk())
            {
                if (savedLayouts.contains("pcb:LayersManager") && savedLayouts["pcb:LayersManager"].is_object())
                {
                    applyOrMergeLeft("pcb:LayersManager", layersPane);
                }
                else if (!isAutoTestModeActive() && layersPane.IsShown())
                {
                    // Default side PCB Layers & Appearance panel opens on the LEFT side
                    // while keeping the bottom PCB layer bar visible independently.
                    MovePaneToLeftSingleTab("pcb:LayersManager");
                    changed = true;
                }
            }
        }
    }
    m_playerCustomLayoutChecked.insert(aPlayer);
    perf.Mark("panes");

    if (changed)
    {
        aui.Update();
        SyncAllFloatingFramesChrome(this, m_uiPrefs.dark_ui);
    }
    if (m_dockUxController)
    {
        m_dockUxController->SyncAllStackedOrders();
    }
    m_playerChromeCompactSynced[aPlayer] = compact;
    perf.Mark("update");

    if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(aPlayer->GetFrameType()))
    {
        tab->SetCompactMode(compact);
        tab->ApplyTheme(m_uiPrefs.dark_ui);
        tab->SyncPlayerBounds(false);
        if (LIXTEEN_CANVAS_TOOL_DOCK* dock = tab->GetToolDock())
        {
            dock->SyncState();
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::syncPlayerChromeIfNeeded(KIWAY_PLAYER* aPlayer)
{
    if (!aPlayer)
    {
        return;
    }
    const auto it = m_playerChromeCompactSynced.find(aPlayer);
    if (it == m_playerChromeCompactSynced.end() || it->second != m_uiPrefs.compact_toolbars)
    {
        syncEmbeddedPlayerChrome(aPlayer);
    }
}

void LIXTEEN_WORKBENCH_HOST::flushPlayerThemeIfNeeded(KIWAY_PLAYER* aPlayer)
{
    if (!aPlayer)
    {
        return;
    }
    const LIXTEEN_THEME_MODE curMode = GetWorkbenchThemeMode();
    const auto               it      = m_playerSyncedTheme.find(aPlayer);
    if (it != m_playerSyncedTheme.end() && it->second == curMode)
    {
        return;
    }
    if (APP_SETTINGS_BASE* cfg = aPlayer->config())
    {
        cfg->m_ColorTheme = wxString::FromUTF8(m_uiPrefs.color_theme);
    }
    ApplyWorkbenchAuiDockTheme(aPlayer->GetAuiManager(), m_uiPrefs.dark_ui);
    syncEmbeddedPlayerTheme(aPlayer, m_uiPrefs.dark_ui);
}

void LIXTEEN_WORKBENCH_HOST::syncEmbeddedPlayerTheme(KIWAY_PLAYER* aPlayer, bool aDark)
{
    if (!aPlayer)
    {
        return;
    }

    lixteen::wb::SetMacRuntimeDarkTheme(aDark);
    LixteenApplyWindowChromeTheme(aPlayer);

    const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(aDark);
    const wxColour paneBg   = pal.chromeBg;
    const wxColour cardBg   = pal.surfaceBg;
    const wxColour headerBg = pal.subBarBg;
    const wxColour lineCol  = pal.hairline;
    const wxColour textPri  = pal.textPrimary;
    const wxColour textSec  = pal.textSecondary;
    const wxColour selBg    = pal.accent;
    const wxColour selFg(255, 255, 255);

    StyleStatusBarMac(aPlayer->GetStatusBar(), pal);

    auto stripExEdges = [](wxWindow* w)
    {
#ifdef __WXMSW__
        if (HWND hwnd = w ? static_cast<HWND>(w->GetHWND()) : nullptr)
        {
            const LONG_PTR ex = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            const LONG_PTR stripped = ex & ~(WS_EX_CLIENTEDGE | WS_EX_STATICEDGE);
            if (stripped != ex)
            {
                ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, stripped);
                ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }
        }
#else
        (void)w;
#endif
    };

    auto styleSubtree = [&](wxWindow* win, auto& self) -> void
    {
        if (!win)
        {
            return;
        }
        if (win->GetName() == wxS("LixteenSkipTheme") ||
            dynamic_cast<const lixteen::wb::MacCardPanel*>(win) != nullptr ||
            dynamic_cast<const EDA_DRAW_PANEL_GAL*>(win) != nullptr ||
            dynamic_cast<const COLOR_SWATCH*>(win) != nullptr ||
            dynamic_cast<const BITMAP_TOGGLE*>(win) != nullptr ||
            dynamic_cast<const LIXTEEN_CANVAS_TOOL_DOCK*>(win) != nullptr ||
            wxDynamicCast(win, wxStaticBitmap) != nullptr)
        {
            return;
        }

        if (auto* pg = wxDynamicCast(win, wxPropertyGrid))
        {
            wxSysColourChangedEvent scEvt;
            pg->GetEventHandler()->ProcessEvent(scEvt);
            stripExEdges(pg);
            pg->SetBackgroundColour(cardBg);
            pg->SetForegroundColour(textPri);
            pg->SetEmptySpaceColour(cardBg);
            pg->SetMarginColour(headerBg);
            pg->SetCaptionBackgroundColour(headerBg);
            pg->SetCaptionTextColour(textPri);
            pg->SetCellBackgroundColour(cardBg);
            pg->SetCellTextColour(textPri);
            pg->SetCellDisabledTextColour(textSec);
            pg->SetLineColour(lineCol);
            pg->SetSelectionBackgroundColour(selBg);
            pg->SetSelectionTextColour(selFg);
            pg->RefreshEditor();
        }
        else if (auto* grid = wxDynamicCast(win, wxGrid))
        {
            stripExEdges(grid);
            grid->SetBackgroundColour(cardBg);
            grid->SetDefaultCellBackgroundColour(cardBg);
            grid->SetDefaultCellTextColour(textPri);
            grid->SetLabelBackgroundColour(headerBg);
            grid->SetLabelTextColour(textSec);
            grid->SetGridLineColour(lineCol);
            grid->SetSelectionBackground(selBg);
            grid->SetSelectionForeground(selFg);
        }
        else if (auto* wcp = dynamic_cast<WX_COLLAPSIBLE_PANE*>(win))
        {
            wcp->SetBackgroundColour(paneBg);
            wcp->SetForegroundColour(textPri);
            if (wxWindow* inner = wcp->GetPane())
            {
                inner->SetBackgroundColour(paneBg);
                inner->SetForegroundColour(textPri);
                if (inner->GetParent() != wcp)
                {
                    self(inner, self);
                }
            }
        }
        else if (auto* cp = wxDynamicCast(win, wxCollapsiblePane))
        {
            cp->SetBackgroundColour(paneBg);
            cp->SetForegroundColour(textPri);
            if (wxWindow* inner = cp->GetPane())
            {
                inner->SetBackgroundColour(paneBg);
                inner->SetForegroundColour(textPri);
                if (inner->GetParent() != cp)
                {
                    self(inner, self);
                }
            }
        }
        else if (auto* nb = wxDynamicCast(win, wxNotebook))
        {
            stripExEdges(nb);
            nb->SetBackgroundColour(paneBg);
            nb->SetForegroundColour(textPri);
        }
        else if (auto* lc = wxDynamicCast(win, wxListCtrl))
        {
            stripExEdges(lc);
            lc->SetBackgroundColour(cardBg);
            lc->SetForegroundColour(textPri);
            lc->SetHeaderAttr(wxItemAttr(textSec, headerBg, lc->GetFont()));
        }
        else if (wxDynamicCast(win, wxTextCtrl))
        {
            win->SetBackgroundColour(cardBg);
            win->SetForegroundColour(textPri);
        }
        else if (wxDynamicCast(win, wxChoice) || wxDynamicCast(win, wxComboBox))
        {
            // Keep native Light/EyeCare ComboLBox selection highlight intact (avoid wxMSW WM_CTLCOLORLISTBOX
            // white-on-white override); PaintAppleComboBox paints the closed ComboBox surface itself.
            win->SetBackgroundColour(aDark ? cardBg : wxNullColour);
            win->SetForegroundColour(textPri);
        }
        else if (wxDynamicCast(win, wxStaticText) ||
                 wxDynamicCast(win, wxCheckBox) ||
                 wxDynamicCast(win, wxRadioButton))
        {
            const wxColour parentBg =
                (win->GetParent() && win->GetParent()->GetBackgroundColour().IsOk())
                    ? win->GetParent()->GetBackgroundColour()
                    : paneBg;
            win->SetBackgroundColour(parentBg);
            win->SetForegroundColour(textPri);
        }
        else if (wxDynamicCast(win, wxPanel) || wxDynamicCast(win, wxScrolledWindow))
        {
            win->SetBackgroundColour(paneBg);
            win->SetForegroundColour(textPri);
        }

        for (wxWindowList::compatibility_iterator node = win->GetChildren().GetFirst();
             node;
             node = node->GetNext())
        {
            if (wxWindow* ch = node->GetData())
            {
                self(ch, self);
            }
        }
    };

    wxAuiManager& aui = aPlayer->GetAuiManager();
    for (size_t i = 0; i < aui.GetAllPanes().GetCount(); ++i)
    {
        wxAuiPaneInfo& pane = aui.GetAllPanes().Item(i);
        if (!pane.window || pane.IsToolbar())
        {
            continue;
        }
        if (!pane.IsShown() &&
            pane.name != EDA_DRAW_FRAME::PropertiesPaneName() &&
            pane.name != wxS("LayersManager") &&
            pane.name != wxS("SelectionFilter"))
        {
            continue;
        }
        if (dynamic_cast<const EDA_DRAW_PANEL_GAL*>(pane.window) != nullptr)
        {
            continue;
        }
        styleSubtree(pane.window, styleSubtree);
        lixteen::wb::SyncWindowSubtreeExplorerTheme(pane.window, aDark);
        pane.window->Refresh();
    }

    m_playerSyncedTheme[aPlayer] = GetWorkbenchThemeMode();

    // Must run AFTER pane backgrounds (including m_panelLayers) are updated
    if (m_managerFrame &&
        (aPlayer->GetFrameType() == FRAME_PCB_EDITOR || aPlayer->GetFrameType() == FRAME_SCH ||
         aPlayer->GetFrameType() == FRAME_SCH_SYMBOL_EDITOR ||
         aPlayer->GetFrameType() == FRAME_FOOTPRINT_EDITOR))
    {
        const LIXTEEN_THEME_MODE syncMode = GetWorkbenchThemeMode();
        std::string syncPayload =
            (syncMode == LIXTEEN_THEME_MODE::DARK)
                ? "LIXTEEN_SYNC_THEME:dark"
                : (syncMode == LIXTEEN_THEME_MODE::EYECARE ? "LIXTEEN_SYNC_THEME:eyecare"
                                                           : "LIXTEEN_SYNC_THEME:light");
        if (aPlayer->GetFrameType() == FRAME_PCB_EDITOR || aPlayer->GetFrameType() == FRAME_SCH)
        {
            m_managerFrame->Kiway().ExpressMail(
                aPlayer->GetFrameType(), MAIL_LIXTEEN_RUN_CHECK, syncPayload, m_managerFrame);
        }
        else
        {
            aPlayer->CommonSettingsChanged(0);
        }
    }

    if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(aPlayer->GetFrameType()))
    {
        tab->ApplyTheme(aDark);
    }
    aPlayer->Refresh();
}

void LIXTEEN_WORKBENCH_HOST::scheduleCommonSettingsSave()
{
    m_pendingCommonSave = true;
    if (!m_commonSaveTimer)
    {
        m_commonSaveTimer = new wxTimer();
        m_commonSaveTimer->Bind(wxEVT_TIMER, [this](wxTimerEvent&)
        {
            if (m_pendingCommonSave && PgmOrNull())
            {
                if (COMMON_SETTINGS* common = Pgm().GetCommonSettings())
                {
                    Pgm().GetSettingsManager().Save(common);
                }
                m_pendingCommonSave = false;
            }
        });
    }
    m_commonSaveTimer->StartOnce(250);
}

bool LIXTEEN_WORKBENCH_HOST::syncOuterStatusBarVisibility(
    bool aDeferLayout,
    std::optional<lixteen::workbench::DocumentKind> /*aKindOverride*/)
{
    if (!m_managerFrame)
    {
        return false;
    }
    wxStatusBar* sb = m_managerFrame->GetStatusBar();
    if (!sb)
    {
        return false;
    }
    // Keep outer status bar permanently hidden so zero dead blank space appears at window bottom.
    if (sb->IsShown())
    {
        sb->Show(false);
        if (!aDeferLayout)
        {
            m_managerFrame->SendSizeEvent();
        }
        return true;
    }
#ifdef __WXMSW__
    if (HWND sbHwnd = static_cast<HWND>(sb->GetHWND()); sbHwnd && ::IsWindowVisible(sbHwnd))
    {
        ::ShowWindow(sbHwnd, SW_HIDE);
    }
#endif
    return false;
}

void LIXTEEN_WORKBENCH_HOST::ApplyUiPreferences(bool aPersist)
{
    const LIXTEEN_THEME_MODE curMode      = GetWorkbenchThemeMode();
    const bool               themeChanged = !m_hasAppliedUiTheme || (m_lastAppliedThemeMode != curMode);
    const bool               compactChanged = !m_hasAppliedUiTheme || (m_lastAppliedCompactToolbars != m_uiPrefs.compact_toolbars);
    const bool               fontOrBadgeChanged = !m_hasAppliedUiTheme ||
                                    (m_lastAppliedCanvasFont != m_uiPrefs.canvas_font) ||
                                    (m_lastAppliedCjkFallbackFont != m_uiPrefs.cjk_fallback_font) ||
                                    (m_lastAppliedBadge != m_uiPrefs.show_footprint_badge);
    const LIXTEEN_GRAPHICS_PERF_MODE curGfxMode = GetGraphicsPerfMode();
    LixteenSetActiveThemeMode(curMode);
    LixteenSetUiFontPt(m_uiPrefs.ui_font_pt);
    LixteenSetCustomGraphicsOverride(m_uiPrefs.custom_canvas_type, m_uiPrefs.custom_aa_mode);
    LixteenSetGraphicsPerfMode(curGfxMode);
    const LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE effGfx = LixteenGetEffectiveGraphicsProfile();
    const bool gfxModeChanged = !m_hasAppliedUiTheme ||
                                (m_lastAppliedGfxPerfMode != curGfxMode) ||
                                (m_lastAppliedCanvasType != effGfx.canvasType) ||
                                (m_lastAppliedAaMode != effGfx.aa2dMode);
    if (themeChanged)
    {
        lixteen::wb::SetMacRuntimeDarkTheme(m_uiPrefs.dark_ui);
    }

    KIFONT::FONT::SetPreferredDefaultFontName(wxString::FromUTF8(m_uiPrefs.canvas_font));
    KIFONT::FONT::SetCjkFallbackFontName(wxString::FromUTF8(m_uiPrefs.cjk_fallback_font));
    KIFONT::FONT::SetShowFootprintBadge(m_uiPrefs.show_footprint_badge);
    EnforceHotDocMemoryPolicy();

    bool zoomMigratedNow = false;
    if (PgmOrNull())
    {
        if (COMMON_SETTINGS* common = Pgm().GetCommonSettings())
        {
            common->m_Appearance.app_theme  = m_uiPrefs.dark_ui ? APP_THEME::DARK : APP_THEME::LIGHT;
            common->m_Appearance.icon_theme = m_uiPrefs.dark_ui ? ICON_THEME::DARK : ICON_THEME::LIGHT;
            common->m_Graphics.canvas_type  = effGfx.canvasType;
            common->m_Graphics.aa_mode      = effGfx.aa2dMode;
            if (common->m_Input.drag_right != MOUSE_DRAG_ACTION::ZOOM)
            {
                common->m_Input.drag_right = m_uiPrefs.ad_right_drag_pan ? MOUSE_DRAG_ACTION::PAN
                                                                         : MOUSE_DRAG_ACTION::NONE;
            }
            if (!m_uiPrefs.ergonomic_zoom_v1)
            {
                common->m_Input.center_on_zoom    = false;
                common->m_Input.warp_mouse_on_move = false;
                m_uiPrefs.ergonomic_zoom_v1       = true;
                zoomMigratedNow                   = true;
                if (aPersist)
                {
                    SaveUiPreferences();
                }
            }
            if (aPersist || zoomMigratedNow)
            {
                if (m_managerFrame)
                {
                    scheduleCommonSettingsSave();
                }
                else
                {
                    Pgm().GetSettingsManager().Save(common);
                }
            }
        }
    }

    if (themeChanged)
    {
        if (BITMAP_STORE* bmpStore = GetBitmapStore())
        {
            bmpStore->ThemeChanged();
        }
    }

    if (m_managerFrame)
    {
        WorkbenchRedrawLock redrawGuard(m_managerFrame);

        if (m_toolbar)
        {
            m_toolbar->SetDocumentContext(ActiveDocumentKind(), themeChanged);
            if (themeChanged)
            {
                m_toolbar->ApplyTheme(m_uiPrefs.dark_ui);
            }
            else
            {
                m_toolbar->SyncChromeState();
            }
        }
        if (themeChanged)
        {
            if (m_workspaceStage)
            {
                m_workspaceStage->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_welcomePanel &&
                ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome)
            {
                m_welcomePanel->ApplyTheme(m_uiPrefs.dark_ui);
                m_welcomeSyncedTheme = curMode;
            }
            if (m_messagesPane)
            {
                m_messagesPane->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_agentPane)
            {
                m_agentPane->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_globalNetPane)
            {
                m_globalNetPane->ApplyTheme();
            }
            if (m_checkInspectorPane)
            {
                m_checkInspectorPane->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_managerFrame && m_managerFrame->GetLeftDockHost())
            {
                m_managerFrame->GetLeftDockHost()->ApplyTheme(m_uiPrefs.dark_ui);
            }
            for (auto& [plKey, dockHost] : m_propLibDockHosts)
            {
                (void)plKey;
                if (dockHost) dockHost->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_partsStudioDlg)
            {
                m_partsStudioDlg->ApplyWorkbenchTheme(m_uiPrefs.dark_ui);
            }

            const lixteen::wb::MacThemePalette pal = lixteen::wb::GetMacPalette(m_uiPrefs.dark_ui);
            lixteen::wb::ApplyMacWindowTitlebarTheme(m_managerFrame, m_uiPrefs.dark_ui);
            m_managerFrame->SetBackgroundColour(pal.chromeBg);
            ApplyWorkbenchAuiDockTheme(m_managerFrame->GetAuiManager(), m_uiPrefs.dark_ui);
            StripNotebookBordersAndSyncTheme(m_notebook, m_uiPrefs.dark_ui);
            if (!m_uiPrefs.compact_toolbars)
            {
                m_managerFrame->ThemeChanged();
            }
            if (wxMenuBar* mb = m_managerFrame->GetMenuBar())
            {
                for (size_t i = 0; i < mb->GetMenuCount(); ++i)
                {
                    LixteenRefreshActionMenuIcons(mb->GetMenu(i));
                }
            }
            SyncUpdateNotificationBadge();
            StyleStatusBarMac(m_managerFrame->GetStatusBar(), pal);

            if (PROJECT_TREE_PANE* treePane = m_managerFrame->GetProjectTreePane())
            {
                treePane->SetBackgroundColour(pal.chromeBg);
                if (PROJECT_TREE* tree = treePane->GetTree())
                {
                    tree->SetBackgroundColour(pal.chromeBg);
                    tree->SetForegroundColour(pal.textPrimary);
                    tree->LoadIcons();
                    tree->Refresh();
                }
                lixteen::wb::SyncWindowSubtreeExplorerTheme(treePane, m_uiPrefs.dark_ui);
                treePane->Refresh();
            }
            if (m_messagesPane && m_messagesPane->IsShownOnScreen())
            {
                lixteen::wb::SyncWindowSubtreeExplorerTheme(m_messagesPane, m_uiPrefs.dark_ui);
            }
            if (m_agentPane && m_agentPane->IsShownOnScreen())
            {
                lixteen::wb::SyncWindowSubtreeExplorerTheme(m_agentPane, m_uiPrefs.dark_ui);
            }
            if (m_globalNetPane && m_globalNetPane->IsShownOnScreen())
            {
                lixteen::wb::SyncWindowSubtreeExplorerTheme(m_globalNetPane, m_uiPrefs.dark_ui);
            }
            if (m_checkInspectorPane && m_checkInspectorPane->IsShownOnScreen())
            {
                lixteen::wb::SyncWindowSubtreeExplorerTheme(m_checkInspectorPane, m_uiPrefs.dark_ui);
            }
            if (m_managerFrame)
            {
                if (wxMenuBar* mb = m_managerFrame->GetMenuBar())
                {
                    for (size_t i = 0; i < mb->GetMenuCount(); ++i)
                    {
                        LixteenRefreshActionMenuIcons(mb->GetMenu(i));
                    }
                }
                SyncUpdateNotificationBadge();
            }
            SyncAllFloatingFramesChrome(this, m_uiPrefs.dark_ui);
            if (m_welcomePanel &&
                ActiveDocumentKind() == lixteen::workbench::DocumentKind::Welcome)
            {
                lixteen::wb::SyncWindowSubtreeExplorerTheme(m_welcomePanel, m_uiPrefs.dark_ui);
                m_welcomeExplorerDarkSynced = m_uiPrefs.dark_ui;
            }
            if (!isAutoTestModeActive() && !m_managerFrame->IsClosing())
            {
                if (!m_menubarIconRefreshTimer)
                {
                    m_menubarIconRefreshTimer = new wxTimer();
                    m_menubarIconRefreshTimer->Bind(wxEVT_TIMER, [this](wxTimerEvent&)
                    {
                        if (m_managerFrame && !m_managerFrame->IsClosing() &&
                            !m_managerFrame->IsBeingDeleted())
                        {
                            m_managerFrame->ReCreateMenuBar();
                        }
                    });
                }
                m_menubarIconRefreshTimer->StartOnce(220);
            }
        }

        KIWAY_PLAYER* activePl = ActivePlayer();
        for (FRAME_T ft : {FRAME_SCH, FRAME_SCH_SYMBOL_EDITOR, FRAME_PCB_EDITOR, FRAME_FOOTPRINT_EDITOR})
        {
            if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false))
            {
                if (APP_SETTINGS_BASE* cfg = pl->config())
                {
                    cfg->m_ColorTheme = wxString::FromUTF8(m_uiPrefs.color_theme);
                }
                applyPlayerInteractionSettings(pl);
                if (gfxModeChanged)
                {
                    if (EDA_DRAW_FRAME* df = dynamic_cast<EDA_DRAW_FRAME*>(pl))
                    {
                        const auto targetBackend = static_cast<EDA_DRAW_PANEL_GAL::GAL_TYPE>(effGfx.canvasType);
                        const auto targetAa      = static_cast<KIGFX::GAL_ANTIALIASING_MODE>(effGfx.aa2dMode);
                        auto& galOpts            = df->GetGalDisplayOptions();
                        if (galOpts.antialiasing_mode != targetAa)
                        {
                            galOpts.antialiasing_mode = targetAa;
                            galOpts.NotifyChanged();
                        }
                        if (EDA_DRAW_PANEL_GAL* c = df->GetCanvas())
                        {
                            if (c->GetBackend() != targetBackend)
                            {
                                df->SwitchCanvas(targetBackend);
                            }
                            else
                            {
                                c->ForceRefresh();
                            }
                        }
                    }
                }
                if (zoomMigratedNow)
                {
                    if (EDA_DRAW_FRAME* df = dynamic_cast<EDA_DRAW_FRAME*>(pl))
                    {
                        if (EDA_DRAW_PANEL_GAL* c = df->GetCanvas())
                        {
                            if (KIGFX::VIEW_CONTROLS* vc = c->GetViewControls())
                            {
                                vc->LoadSettings();
                            }
                        }
                    }
                }

                if (compactChanged || themeChanged)
                {
                    if (pl == activePl || (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single && pl->IsShown()))
                    {
                        syncEmbeddedPlayerChrome(pl);
                    }
                    else
                    {
                        m_playerChromeCompactSynced.erase(pl);
                    }
                }

                if (themeChanged)
                {
                    if (pl == activePl ||
                        ft == FRAME_PCB_EDITOR ||
                        (m_splitMode != lixteen::wb::WorkbenchSplitMode::Single && pl->IsShown()))
                    {
                        flushPlayerThemeIfNeeded(pl);
                    }
                }
                if (fontOrBadgeChanged && (ft == FRAME_SCH || ft == FRAME_PCB_EDITOR))
                {
                    std::string prefsPayload = "LIXTEEN_SYNC_PREFS";
                    m_managerFrame->Kiway().ExpressMail(
                        ft, MAIL_LIXTEEN_RUN_CHECK, prefsPayload, m_managerFrame);
                }
            }
        }
        syncOuterStatusBarVisibility();
    }
    else
    {
        if (m_toolbar)
        {
            m_toolbar->SetDocumentContext(ActiveDocumentKind(), themeChanged);
            if (themeChanged)
            {
                m_toolbar->ApplyTheme(m_uiPrefs.dark_ui);
            }
            else
            {
                m_toolbar->SyncChromeState();
            }
        }
        if (themeChanged)
        {
            if (m_welcomePanel)
            {
                m_welcomePanel->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_messagesPane)
            {
                m_messagesPane->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_agentPane)
            {
                m_agentPane->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_globalNetPane)
            {
                m_globalNetPane->ApplyTheme();
            }
            if (m_checkInspectorPane)
            {
                m_checkInspectorPane->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_managerFrame && m_managerFrame->GetLeftDockHost())
            {
                m_managerFrame->GetLeftDockHost()->ApplyTheme(m_uiPrefs.dark_ui);
            }
            for (auto& [plKey, dockHost] : m_propLibDockHosts)
            {
                (void)plKey;
                if (dockHost) dockHost->ApplyTheme(m_uiPrefs.dark_ui);
            }
            if (m_partsStudioDlg)
            {
                m_partsStudioDlg->ApplyWorkbenchTheme(m_uiPrefs.dark_ui);
            }
            if (m_managerFrame)
            {
                if (wxMenuBar* mb = m_managerFrame->GetMenuBar())
                {
                    for (size_t i = 0; i < mb->GetMenuCount(); ++i)
                    {
                        LixteenRefreshActionMenuIcons(mb->GetMenu(i));
                    }
                }
                SyncUpdateNotificationBadge();
            }
            SyncAllFloatingFramesChrome(this, m_uiPrefs.dark_ui);
        }
    }

    if (!m_hasAppliedUiTheme && m_managerFrame)
    {
        LixteenApplyUiFontToWindowTree(m_managerFrame);
    }

    m_hasAppliedUiTheme          = true;
    m_lastAppliedThemeMode       = curMode;
    m_lastAppliedCompactToolbars = m_uiPrefs.compact_toolbars;
    m_lastAppliedCanvasFont      = m_uiPrefs.canvas_font;
    m_lastAppliedCjkFallbackFont = m_uiPrefs.cjk_fallback_font;
    m_lastAppliedBadge           = m_uiPrefs.show_footprint_badge;
    m_lastAppliedGfxPerfMode     = curGfxMode;
    m_lastAppliedCanvasType      = effGfx.canvasType;
    m_lastAppliedAaMode          = effGfx.aa2dMode;

    if (themeChanged || fontOrBadgeChanged)
    {
        lixteen::contracts::ThemeChangedEvent themeEvt;
        themeEvt.theme_mode   = static_cast<int>(curMode);
        themeEvt.font_size_pt = static_cast<float>(m_uiPrefs.ui_font_pt);
        (void)m_eventBus.Publish(themeEvt);
    }

    if (aPersist)
    {
        SaveUiPreferences(true);
    }
}

void LIXTEEN_WORKBENCH_HOST::SetCanvasFont(const std::string& aFontName)
{
    const auto& fonts = SupportedCanvasFonts();
    if (std::find(fonts.begin(), fonts.end(), aFontName) == fonts.end())
    {
        return;
    }
    m_uiPrefs.canvas_font = aFontName;
    ApplyUiPreferences(true);
}

LIXTEEN_THEME_MODE LIXTEEN_WORKBENCH_HOST::GetWorkbenchThemeMode() const
{
    return LixteenThemeModeFromKey(m_uiPrefs.theme_mode);
}

LIXTEEN_GRAPHICS_PERF_MODE LIXTEEN_WORKBENCH_HOST::GetGraphicsPerfMode() const
{
    return LixteenGraphicsPerfModeFromKey(m_uiPrefs.graphics_perf_mode);
}

void LIXTEEN_WORKBENCH_HOST::SetGraphicsPerfMode(LIXTEEN_GRAPHICS_PERF_MODE aMode)
{
    m_uiPrefs.graphics_perf_mode = LixteenGraphicsPerfModeKey(aMode);
    LixteenSetGraphicsPerfMode(aMode);
    ApplyUiPreferences(true);
    if (m_managerFrame)
    {
        const LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE eff = LixteenGetEffectiveGraphicsProfile();
        m_managerFrame->SetStatusText(
            wxString::FromUTF8("图形性能模式已切换为 " + LixteenGraphicsPerfModeDisplayName(aMode) +
                               "（" + eff.summaryZh + "）"),
            0);
    }
}

void LIXTEEN_WORKBENCH_HOST::SetWorkbenchThemeMode(LIXTEEN_THEME_MODE aMode)
{
    m_uiPrefs.theme_mode = LixteenThemeModeKey(aMode);
    m_uiPrefs.dark_ui    = (aMode == LIXTEEN_THEME_MODE::DARK);
    m_uiPrefs.color_theme = SafeUtf8(
        aMode == LIXTEEN_THEME_MODE::DARK
            ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_DARK
            : (aMode == LIXTEEN_THEME_MODE::EYECARE
                   ? COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_EYECARE
                   : COLOR_SETTINGS::COLOR_BUILTIN_LIXTEEN_LIGHT));
    LixteenSetActiveThemeMode(aMode);
    ApplyUiPreferences(true);
    lixteen::wb::SyncOpenHelpCenterTheme(aMode);
    if (m_managerFrame)
    {
        m_managerFrame->SetStatusText(
            wxString::FromUTF8("已切换至 " + LixteenThemeDisplayName(aMode)),
            0);
    }
}

void LIXTEEN_WORKBENCH_HOST::CycleWorkbenchThemeMode()
{
    const LIXTEEN_THEME_MODE cur = GetWorkbenchThemeMode();
    LIXTEEN_THEME_MODE       nxt = LIXTEEN_THEME_MODE::LIGHT;
    if (cur == LIXTEEN_THEME_MODE::LIGHT)
    {
        nxt = LIXTEEN_THEME_MODE::EYECARE;
    }
    else if (cur == LIXTEEN_THEME_MODE::EYECARE)
    {
        nxt = LIXTEEN_THEME_MODE::DARK;
    }
    SetWorkbenchThemeMode(nxt);
}

void LIXTEEN_WORKBENCH_HOST::SetWorkbenchTheme(bool aDarkAdTheme)
{
    SetWorkbenchThemeMode(aDarkAdTheme ? LIXTEEN_THEME_MODE::DARK : LIXTEEN_THEME_MODE::LIGHT);
}

double LIXTEEN_WORKBENCH_HOST::GetUiFontPt() const
{
    return std::clamp(m_uiPrefs.ui_font_pt, kLixteenUiFontMinPt, kLixteenUiFontMaxPt);
}

double LIXTEEN_WORKBENCH_HOST::GetRecommendedDefaultUiFontPt() const
{
    return LixteenGetRecommendedUiFontPt(m_managerFrame);
}

std::string LIXTEEN_WORKBENCH_HOST::GetDisplayResolutionTierLabel() const
{
    return LixteenGetDisplayResolutionTierLabel(m_managerFrame);
}

void LIXTEEN_WORKBENCH_HOST::ResetUiFontPt()
{
    SetUiFontPt(GetRecommendedDefaultUiFontPt(), true, false);
}

void LIXTEEN_WORKBENCH_HOST::OpenAppearanceMenu()
{
    if (m_toolbar)
    {
        m_toolbar->OpenAppearanceMenu();
    }
}

LIXTEEN_UI_FONT_SCALE LIXTEEN_WORKBENCH_HOST::GetUiFontScale() const
{
    return LixteenGetUiFontScale();
}

void LIXTEEN_WORKBENCH_HOST::SetUiFontScale(LIXTEEN_UI_FONT_SCALE aScale)
{
    switch (aScale)
    {
        case LIXTEEN_UI_FONT_SCALE::SMALL:  SetUiFontPt(kLixteenUiFontMinPt, true, true); break;
        case LIXTEEN_UI_FONT_SCALE::LARGE:  SetUiFontPt(kLixteenUiFontMaxPt, true, true); break;
        default:                            ResetUiFontPt(); break;
    }
}

void LIXTEEN_WORKBENCH_HOST::SetUiFontPt(double aPt, bool aPersist, bool aMarkCustom)
{
    const double clamped = std::clamp(std::round(aPt * 10.0) / 10.0,
                                      kLixteenUiFontMinPt, kLixteenUiFontMaxPt);
    const bool changed = (std::abs(clamped - LixteenGetUiFontPt()) >= 0.05) ||
                         (std::abs(clamped - m_uiPrefs.ui_font_pt) >= 0.05) ||
                         (m_uiPrefs.ui_font_custom != aMarkCustom);
    m_uiPrefs.ui_font_pt     = clamped;
    m_uiPrefs.ui_font_custom = aMarkCustom;
    LixteenSetUiFontPt(clamped);
    m_uiPrefs.ui_font_scale = LixteenUiFontScaleKey(LixteenGetUiFontScale());
    if (aPersist)
    {
        SaveUiPreferences(true);
    }
    if (!changed && !aPersist)
    {
        return;
    }

    if (m_managerFrame)
    {
        LixteenApplyUiFontToWindowTree(m_managerFrame);

        for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
        {
            if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(ft))
            {
                if (auto* lb = tab->GetLinkBar())
                {
                    lb->HandleDpiChanged();
                }
                if (auto* bs = tab->GetBottomStrip())
                {
                    bs->HandleDpiChanged();
                }
                tab->SyncPlayerBounds(true);
            }
            if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(ft, false))
            {
                LixteenApplyUiFontToWindowTree(pl);
                ApplyWorkbenchAuiDockTheme(pl->GetAuiManager(), m_uiPrefs.dark_ui);
                pl->GetAuiManager().Update();
                pl->Layout();
                pl->Refresh(false);
            }
        }

        HandleDpiChanged(0, m_managerFrame->FromDIP(96));
        if (m_agentPane)
        {
            m_agentPane->ApplyTheme(m_uiPrefs.dark_ui);
            m_agentPane->Layout();
            m_agentPane->Refresh(false);
        }
        if (m_welcomePanel)
        {
            m_welcomePanel->SendSizeEvent();
            m_welcomePanel->Layout();
            m_welcomePanel->Refresh(false);
        }

#ifdef __WXMSW__
        if (HWND hwnd = static_cast<HWND>(m_managerFrame->GetHWND()))
        {
            ::DrawMenuBar(hwnd);
        }
#endif
        const std::string tierLbl = GetDisplayResolutionTierLabel();
        m_managerFrame->SetStatusText(
            aMarkCustom
                ? wxString::Format(wxString::FromUTF8("界面字号已调整为：%.1f pt（9–14pt 无级自适应）"), clamped)
                : wxString::Format(wxString::FromUTF8("界面字号已恢复 %s 屏幕推荐默认：%.1f pt"),
                                   wxString::FromUTF8(tierLbl), clamped),
            0);
    }
}

void LIXTEEN_WORKBENCH_HOST::SetShowFootprintBadge(bool aShow)
{
    m_uiPrefs.show_footprint_badge = aShow;
    ApplyUiPreferences(true);
}

void LIXTEEN_WORKBENCH_HOST::SetCompactToolbars(bool aCompact)
{
    m_uiPrefs.compact_toolbars = aCompact;
    ApplyUiPreferences(true);
}

void LIXTEEN_WORKBENCH_HOST::SetAdRightDragPan(bool aEnable)
{
    m_uiPrefs.ad_right_drag_pan = aEnable;
    ApplyUiPreferences(true);
}

void LIXTEEN_WORKBENCH_HOST::SetHotkeyProfile(const std::string& aProfile)
{
    m_uiPrefs.hotkey_profile = lixteen::workbench::NormalizeHotkeyProfileName(aProfile);
    ApplyUiPreferences(true);
    SyncCustomHotkeysEverywhere(true);
}

void LIXTEEN_WORKBENCH_HOST::SetCrossProbingEnabled(bool aEnable)
{
    m_uiPrefs.cross_probing_enabled = aEnable;
    ApplyUiPreferences(true);
    refreshLinkBarChrome();
}

void LIXTEEN_WORKBENCH_HOST::SetPcbClickAutoHighlightNet(bool aEnable)
{
    m_uiPrefs.pcb_click_auto_highlight_net = aEnable;
    ApplyUiPreferences(true);
    if (!aEnable && m_managerFrame && m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
    {
        RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.EditorControl.clearHighlight", false);
    }
    refreshLinkBarChrome();
}

void LIXTEEN_WORKBENCH_HOST::SetShowQuickPartsBar(bool aShow)
{
    m_uiPrefs.show_quick_parts_bar = aShow;
    ApplyUiPreferences(true);
    refreshLinkBarChrome();
}

void LIXTEEN_WORKBENCH_HOST::SetSchematicPageProtection(bool aEnable)
{
    m_uiPrefs.sch_page_protect = aEnable;
    SaveUiPreferences();
    if (m_managerFrame && m_managerFrame->Kiway().Player(FRAME_SCH, false))
    {
        std::string payload = std::string("LIXTEEN_SET_SCH_PAGE_PROTECT:") + (aEnable ? "1" : "0");
        m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    }
    refreshLinkBarChrome();
    if (m_managerFrame)
    {
        m_managerFrame->SetStatusText(wxString::FromUTF8(
            aEnable ? "已开启原理图页边界保护（禁止拖放/画线超出图幅）"
                    : "已临时关闭原理图页边界保护"), 0);
    }
}

bool LIXTEEN_WORKBENCH_HOST::QuerySchematicPageSummary(std::string& aOutType,
                                                       bool&        aOutPortrait,
                                                       bool&        aOutCustom,
                                                       double&      aOutWMm,
                                                       double&      aOutHMm,
                                                       bool&        aOutProtect,
                                                       int&         aOutOutsideCount)
{
    if (!m_managerFrame) return false;
    KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false);
    if (!schPl || !schPl->HasLoadedProjectDocument()) return false;

    nlohmann::json st;
    if (!QueryActiveInspectorStateJson(schPl, st) || !st.contains("page") || !st["page"].is_object())
        return false;

    const auto& pg   = st["page"];
    aOutType         = pg.value("type", std::string("A4"));
    aOutPortrait     = pg.value("portrait", false);
    aOutCustom       = pg.value("is_custom", false);
    aOutWMm          = pg.value("width_mm", 297.0);
    aOutHMm          = pg.value("height_mm", 210.0);
    aOutProtect      = pg.value("page_protect", m_uiPrefs.sch_page_protect);
    aOutOutsideCount = pg.value("outside_count", 0);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ApplySchematicQuickPageSize(const std::string& aSizeCode,
                                                         bool               aPortrait,
                                                         double             aCustomWMm,
                                                         double             aCustomHMm,
                                                         const std::string& aAutoFitMode)
{
    if (!m_managerFrame || !SwitchToOrOpenPlayer(FRAME_SCH)) return false;
    KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false);
    if (!schPl) return false;

    nlohmann::json patch = {
        {"target", "page"},
        {"portrait", aPortrait},
    };
    if (!aSizeCode.empty()) patch["size_code"] = aSizeCode;
    if (aCustomWMm > 1.0)   patch["width_mm"]  = aCustomWMm;
    if (aCustomHMm > 1.0)   patch["height_mm"] = aCustomHMm;
    if (!aAutoFitMode.empty())
    {
        patch["auto_fit"]        = aAutoFitMode;
        patch["center_contents"] = true;
    }

    std::string payload = "LIXTEEN_SET_INSPECTOR_PROP:" + patch.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    const bool ok  = reply.is_object() && reply.value("ok", false);
    const std::string msg = reply.is_object()
                                ? reply.value("message", reply.value("error", std::string()))
                                : std::string();

    if (!ok && !msg.empty())
    {
        LixteenShowMessageBox(wxString::FromUTF8(msg), wxString::FromUTF8("原理图页边界保护"),
                     wxOK | wxICON_WARNING, m_managerFrame);
    }
    else if (ok && !msg.empty())
    {
        m_managerFrame->SetStatusText(wxString::FromUTF8(msg), 0);
    }

    SyncAllPlayerTitles();
    refreshLinkBarChrome();
    if (auto it = m_propLibDockHosts.find(schPl); it != m_propLibDockHosts.end() && it->second)
    {
        it->second->ForceRefreshSelectedFootprintPreview();
    }
    return ok;
}

void LIXTEEN_WORKBENCH_HOST::ShowCustomSchematicPageSizeDialog()
{
    if (!m_managerFrame || !SwitchToOrOpenPlayer(FRAME_SCH)) return;

    std::string curType = "A4";
    bool curPortrait = false, curCustom = false, curProtect = m_uiPrefs.sch_page_protect;
    double curW = 297.0, curH = 210.0;
    int outsideCnt = 0;
    QuerySchematicPageSummary(curType, curPortrait, curCustom, curW, curH, curProtect, outsideCnt);

    const bool dark = IsDarkWorkbenchTheme();
    const auto pal  = lixteen::wb::GetMacPalette(dark);

    wxDialog dlg(m_managerFrame, wxID_ANY, wxString::FromUTF8("自定义原理图页尺寸"),
                 wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE);
    dlg.SetBackgroundColour(pal.chromeBg);
    auto* root = new wxBoxSizer(wxVERTICAL);

    auto* hint = new wxStaticText(&dlg, wxID_ANY, wxString::FromUTF8("输入自定义原理图页宽度与高度（毫米 mm，范围 80 ~ 2000 mm）"));
    hint->SetForegroundColour(pal.textSecondary);
    root->Add(hint, 0, wxALL, dlg.FromDIP(12));

    auto* grid = new wxFlexGridSizer(2, 2, dlg.FromDIP(8), dlg.FromDIP(10));
    grid->AddGrowableCol(1, 1);

    auto* wLbl = new wxStaticText(&dlg, wxID_ANY, wxString::FromUTF8("宽度 (mm):"));
    wLbl->SetForegroundColour(pal.textPrimary);
    auto* wCtrl = new wxTextCtrl(&dlg, wxID_ANY, wxString::Format("%.1f", curW));
    wCtrl->SetMinSize(dlg.FromDIP(wxSize(160, 26)));

    auto* hLbl = new wxStaticText(&dlg, wxID_ANY, wxString::FromUTF8("高度 (mm):"));
    hLbl->SetForegroundColour(pal.textPrimary);
    auto* hCtrl = new wxTextCtrl(&dlg, wxID_ANY, wxString::Format("%.1f", curH));
    hCtrl->SetMinSize(dlg.FromDIP(wxSize(160, 26)));

    grid->Add(wLbl, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(wCtrl, 1, wxEXPAND);
    grid->Add(hLbl, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(hCtrl, 1, wxEXPAND);
    root->Add(grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(12));

    auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
    auto* fitBtn = new wxButton(&dlg, wxID_APPLY, wxString::FromUTF8("按器件紧贴适配"));
    auto* okBtn  = new wxButton(&dlg, wxID_OK, wxString::FromUTF8("应用尺寸"));
    auto* canBtn = new wxButton(&dlg, wxID_CANCEL, wxString::FromUTF8("取消"));
    okBtn->SetDefault();
    btnRow->Add(fitBtn, 0, wxRIGHT, dlg.FromDIP(8));
    btnRow->AddStretchSpacer(1);
    btnRow->Add(canBtn, 0, wxRIGHT, dlg.FromDIP(6));
    btnRow->Add(okBtn, 0);
    root->Add(btnRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, dlg.FromDIP(12));

    bool wantTightFit = false;
    fitBtn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&) {
        wantTightFit = true;
        dlg.EndModal(wxID_OK);
    });

    dlg.SetSizerAndFit(root);
    dlg.CentreOnParent();
    LixteenApplyWindowChromeTheme(&dlg);

    if (dlg.ShowModal() != wxID_OK) return;

    if (wantTightFit)
    {
        ApplySchematicQuickPageSize("", false, 0.0, 0.0, "custom");
        return;
    }

    double newW = 0.0, newH = 0.0;
    if (!wCtrl->GetValue().ToCDouble(&newW) || !hCtrl->GetValue().ToCDouble(&newH) || newW < 60.0 || newH < 60.0)
    {
        LixteenShowMessageBox(wxString::FromUTF8("请输入有效的宽、高数值（至少 80 × 60 mm）。"),
                     wxString::FromUTF8("自定义原理图页尺寸"), wxOK | wxICON_WARNING, m_managerFrame);
        return;
    }
    ApplySchematicQuickPageSize("User", false, newW, newH, "");
}

bool LIXTEEN_WORKBENCH_HOST::QueryPcbPageSummary(std::string& aOutType,
                                                 bool&        aOutPortrait,
                                                 bool&        aOutCustom,
                                                 double&      aOutWMm,
                                                 double&      aOutHMm,
                                                 bool&        aOutShowFrame,
                                                 bool&        aOutPageWarn)
{
    if (!m_managerFrame) return false;
    KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
    if (!pcbPl || !pcbPl->HasLoadedProjectDocument()) return false;

    nlohmann::json st;
    if (!QueryActiveInspectorStateJson(pcbPl, st) || !st.contains("page") || !st["page"].is_object())
        return false;

    const auto& pg = st["page"];
    aOutType       = pg.value("type", std::string("A4"));
    aOutPortrait   = pg.value("portrait", false);
    aOutCustom     = pg.value("is_custom", false);
    aOutWMm        = pg.value("width_mm", 297.0);
    aOutHMm        = pg.value("height_mm", 210.0);
    aOutShowFrame  = pg.value("show_frame", true);
    aOutPageWarn   = pg.value("page_warn", false);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ApplyPcbQuickPagePatch(const nlohmann::json& aPatch)
{
    if (!m_managerFrame || !SwitchToOrOpenPlayer(FRAME_PCB_EDITOR)) return false;
    KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false);
    if (!pcbPl) return false;

    nlohmann::json patch = aPatch.is_object() ? aPatch : nlohmann::json::object();
    patch["target"]      = "page";

    std::string payload = "LIXTEEN_SET_INSPECTOR_PROP:" + patch.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    const bool           ok    = reply.is_object() && reply.value("ok", false);
    const std::string    msg   = reply.is_object()
                                     ? reply.value("message", reply.value("error", std::string()))
                                     : std::string();

    if (ok && !msg.empty())
    {
        m_managerFrame->SetStatusText(wxString::FromUTF8(msg), 0);
    }

    SyncAllPlayerTitles();
    refreshLinkBarChrome();
    if (auto it = m_propLibDockHosts.find(pcbPl); it != m_propLibDockHosts.end() && it->second)
    {
        it->second->ForceRefreshSelectedFootprintPreview();
    }
    return ok;
}

void LIXTEEN_WORKBENCH_HOST::RegisterFloatingFrameDpiHook(wxWindow* aFrame)
{
    if (!aFrame || !m_dpiBoundFloatingFrames.insert(aFrame).second)
    {
        return;
    }
    std::weak_ptr<std::atomic<bool>> aliveWeak = m_aliveFlag;
    aFrame->Bind(wxEVT_DESTROY, [this, aliveWeak, aFrame](wxWindowDestroyEvent& aEvt)
    {
        aEvt.Skip();
        if (auto alive = aliveWeak.lock(); alive && alive->load(std::memory_order_relaxed))
        {
            if (aEvt.GetWindow() == aFrame)
            {
                m_dpiBoundFloatingFrames.erase(aFrame);
            }
        }
    });
    aFrame->Bind(wxEVT_DPI_CHANGED, [aFrame](wxDPIChangedEvent& aEvt)
    {
        aEvt.Skip();
        lixteen::wb::PropagateLixteenDpiChanged(aFrame);
        LixteenApplyWindowChromeTheme(aFrame);
        LixteenSyncMswControlSubtree(aFrame);
    });
}

void LIXTEEN_WORKBENCH_HOST::HandleDpiChanged(int aOldDpi, int aNewDpi)
{
    (void)aOldDpi;
    (void)aNewDpi;
    if (!m_managerFrame)
    {
        return;
    }

    wxAuiManager& mgrAui = m_managerFrame->GetAuiManager();
    auto scalePaneDims = [&](const char* aName, int aMinWDip, int aBestWDip, int aMinHDip, int aBestHDip = -1)
    {
        wxAuiPaneInfo& p = mgrAui.GetPane(wxString::FromUTF8(aName));
        if (p.IsOk())
        {
            const int minW = aMinWDip > 0 ? m_managerFrame->FromDIP(aMinWDip) : -1;
            const int minH = aMinHDip > 0 ? m_managerFrame->FromDIP(aMinHDip) : -1;
            p.MinSize(minW, minH);
            if (aBestHDip > 0)
            {
                p.BestSize(-1, m_managerFrame->FromDIP(aBestHDip));
            }
            else if (aBestWDip > 0 && m_userCustomWidthKeys.count(aName) == 0)
            {
                p.BestSize(m_managerFrame->FromDIP(aBestWDip), p.best_size.y);
            }
            else if (minW > 0 && p.best_size.x > 0 && p.best_size.x < minW)
            {
                p.BestSize(minW, p.best_size.y);
            }
        }
    };
    scalePaneDims("LixteenContextToolbar", -1, -1, LixteenScaleUiDip(44), LixteenScaleUiDip(44));
    scalePaneDims("ProjectTree", 200, std::min(LixteenScaleUiDip(272), 362), 80);
    scalePaneDims("LixteenAgentPane", 250, std::min(LixteenScaleUiDip(336), 442), 200);
    scalePaneDims("LixteenMessagesPane", 200, std::min(LixteenScaleUiDip(280), 360), 120);

    if (m_toolbar)
    {
        m_toolbar->HandleDpiChanged();
    }
    for (FRAME_T ft : {FRAME_SCH, FRAME_PCB_EDITOR})
    {
        if (LIXTEEN_EDITOR_TAB_PANEL* tab = FindTabByFrameType(ft))
        {
            if (auto* lb = tab->GetLinkBar())
            {
                lb->HandleDpiChanged();
            }
            if (auto* bs = tab->GetBottomStrip())
            {
                bs->HandleDpiChanged();
            }
            tab->SyncPlayerBounds(true);
        }
    }
    if (const wxAuiPaneInfo& leftPane = mgrAui.GetPane(wxS("ProjectTree"));
        leftPane.IsOk() && leftPane.window)
    {
        lixteen::wb::PropagateLixteenDpiChanged(leftPane.window);
        leftPane.window->Layout();
        leftPane.window->Refresh(false);
    }
    for (auto& [pl, dockHost] : m_propLibDockHosts)
    {
        if (dockHost)
        {
            lixteen::wb::PropagateLixteenDpiChanged(dockHost);
            dockHost->Layout();
            dockHost->Refresh(false);
        }
    }
    lixteen::wb::PropagateLixteenDpiChanged(m_welcomePanel);
    lixteen::wb::PropagateLixteenDpiChanged(m_messagesPane);
    lixteen::wb::PropagateLixteenDpiChanged(m_checkInspectorPane);
    lixteen::wb::PropagateLixteenDpiChanged(m_globalNetPane);
    lixteen::wb::PropagateLixteenDpiChanged(m_agentPane);
    lixteen::wb::PropagateLixteenDpiChanged(m_notebook);

    if (PROJECT_TREE_PANE* tp = m_managerFrame->GetProjectTreePane())
    {
        if (PROJECT_TREE* tree = tp->GetTree())
        {
            tree->LoadIcons();
        }
        tp->Layout();
        tp->Refresh(false);
    }

    if (auto* art = dynamic_cast<lixteen::wb::LixteenAuiDockArt*>(mgrAui.GetArtProvider()))
    {
        art->ApplyTheme(m_uiPrefs.dark_ui);
    }
    mgrAui.Update();
    SyncAllFloatingFramesChrome(this, m_uiPrefs.dark_ui);
    m_managerFrame->Layout();
    m_managerFrame->Refresh(false);
}

void LIXTEEN_WORKBENCH_HOST::HandleDisplayChanged()
{
    if (!m_managerFrame)
    {
        return;
    }
    if (!m_uiPrefs.ui_font_custom)
    {
        const double recPt = GetRecommendedDefaultUiFontPt();
        if (std::abs(recPt - m_uiPrefs.ui_font_pt) >= 0.05)
        {
            SetUiFontPt(recPt, false, false);
            return;
        }
    }
    HandleDpiChanged(0, m_managerFrame->FromDIP(96));
}
