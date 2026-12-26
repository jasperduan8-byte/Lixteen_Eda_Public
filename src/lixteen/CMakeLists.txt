cmake_minimum_required(VERSION 3.24)

get_filename_component(_lixteen_repo_dir "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(_lixteen_project_ver "1.0.19")
if(EXISTS "${_lixteen_repo_dir}/VERSION")
    file(READ "${_lixteen_repo_dir}/VERSION" _lixteen_ver_raw)
    string(STRIP "${_lixteen_ver_raw}" _lixteen_ver_stripped)
    if(_lixteen_ver_stripped MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
        set(_lixteen_project_ver "${_lixteen_ver_stripped}")
    endif()
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(LixteenCore VERSION ${_lixteen_project_ver} LANGUAGES CXX)
    set(_lixteen_standalone TRUE)
else()
    set(_lixteen_standalone FALSE)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/LixteenVersion.cmake")
lixteen_configure_version("${_lixteen_repo_dir}" LIXTEEN_VER)


if(MSVC AND _lixteen_standalone)
    get_filename_component(_lixteen_repo_dir "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
    file(TO_NATIVE_PATH "${_lixteen_repo_dir}" _lixteen_repo_native)
    file(TO_NATIVE_PATH "${_lixteen_repo_dir}/.local" _lixteen_local_native)
    add_compile_options(
        $<$<CONFIG:Release>:/experimental:deterministic>
        $<$<CONFIG:Release>:/pathmap:${_lixteen_local_native}=build>
        $<$<CONFIG:Release>:/pathmap:${_lixteen_repo_native}=src>
    )
    add_link_options(
        $<$<CONFIG:Release>:/DEBUG:NONE>
        $<$<CONFIG:Release>:/experimental:deterministic>
    )
endif()

add_library(lixteen_core STATIC
    workbench/auto_save_policy.cpp
    workbench/command_registry.cpp
    workbench/crash_diagnostics.cpp
    workbench/cross_probe_contract.cpp
    workbench/help_center_catalog.cpp
    workbench/hot_doc_cache_policy.cpp
    workbench/hotkey_keymap.cpp
    workbench/messages_model.cpp
    workbench/recent_project.cpp
    workbench/net_occurrence_dedup.cpp
    workbench/snap_config_contract.cpp
    workbench/workbench_layout.cpp
    pcb/diff_pair_grouping.cpp
    workspace/git_server_manager.cpp
    library/naming_standard.cpp
    library/library_quality_auditor.cpp
    library/parts_database.cpp
    library/parts_database_schema_seed.cpp
    library/builtin_passive_catalog.cpp
    library/parts_database_queries.cpp
    library/parts_database_io_3d.cpp
    library/ipc7351_wizard.cpp
    library/symbol_table_wizard.cpp
    library/footprint_symbol_studio.cpp
    library/lcsc_importer.cpp
    library/lcsc_easyeda_converter.cpp
    library/project_library_ingestor.cpp
    library/datasheet_ai_builder.cpp
    cad/efficiency_ops.cpp
    cad/sch_pro_ops.cpp
    import/import_orchestrator.cpp
    import/pcb_outline_detector.cpp
    ai/ai_check_engine.cpp
    ai/ai_credential_store.cpp
    ai/ai_cli_common.cpp
    ai/ai_cli_runner.cpp
    ai/ai_codex_cli_runner.cpp
    ai/ai_reference_policy.cpp
    ai/design_evidence.cpp
    ai/prompt_merge.cpp
    ai/review_prompt_catalog.cpp
    agent/agent_core.cpp
    agent/pcb_sync_journal.cpp
    agent/agent_mutation_codec.cpp
    agent/agent_mcp_ipc.cpp
    agent/agent_chat_stream.cpp
    agent/mcp_prompt_catalog.cpp
    agent/agent_interaction.cpp
    agent/sch_synthesis.cpp
    agent/fp_synthesis.cpp
    agent/sch_auto_router.cpp
    agent/pcb_synthesis.cpp
    agent/pcb_autorouter.cpp
    sim/sparse_solver.cpp
    sim/ngspice_runner.cpp
    sim/si_solver.cpp
    sim/pi_solver.cpp
    sim/thermal_solver.cpp
    sim/rf_fdtd_solver.cpp
    calc/engineering_calculator.cpp
    fab/smt_rotation_db.cpp
    fab/fab_exporter.cpp
    fab/altium_exporter.cpp
    fab/altium_sch_exporter.cpp
    fab/altium_pcb_exporter.cpp
    fab/pdf_merger.cpp
    update/auto_updater.cpp
    cloud/cloud_crypto_win.cpp
    cloud/cloud_http_win.cpp
    cloud/cloud_account.cpp
    cloud/cloud_sync.cpp
)

target_compile_features(lixteen_core PUBLIC cxx_std_20)
set_target_properties(lixteen_core PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if(MSVC)
    target_compile_options(lixteen_core PRIVATE /utf-8 /W4)
else()
    target_compile_options(lixteen_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

target_include_directories(lixteen_core
    PUBLIC
        "${LIXTEEN_VER_GEN_INCLUDE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

if(_lixteen_standalone)
    target_sources(lixteen_core PRIVATE
        pcb/stackup_impedance.cpp
        pcb/rigid_flex_model.cpp
        pcb/xsignals_store.cpp
        pcb/copper_edit_ops.cpp
        pcb/via_stitching_ops.cpp
        pcb/panelization_engine.cpp
        pcb/component_dnp_policy.cpp
        pcb/drc_check_profile.cpp
        pcb/modular_layout_engine.cpp
        pcb/progressive_net_select.cpp
        pcb/video_exporter.cpp
        pcb/drc_rule_studio.cpp
        sch/erc_rule_engine.cpp
        sch/sch_titleblock_engine.cpp
        sch/sch_module_repeat_engine.cpp
    )
    if(APPLE)
        enable_language(OBJCXX)
        target_sources(lixteen_core PRIVATE pcb/video_exporter_macos.mm)
    endif()
    target_compile_definitions(lixteen_core PUBLIC LIXTEEN_STANDALONE_CORE=1)
    target_include_directories(lixteen_core SYSTEM
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/../../engine/kicad/thirdparty/nlohmann_json"
    )
    target_compile_definitions(lixteen_core PRIVATE JSON_HAS_FILESYSTEM=0)
    if(WIN32)
        set(_lixteen_vcpkg_x64 "${CMAKE_CURRENT_SOURCE_DIR}/../../.local/build/x64-Release/vcpkg_installed/x64-windows")
        if(NOT EXISTS "${_lixteen_vcpkg_x64}/include/sqlite3.h")
            set(_lixteen_vcpkg_x64_alt "${CMAKE_CURRENT_SOURCE_DIR}/../../.local/vcpkg-installed-x64")
            if(EXISTS "${_lixteen_vcpkg_x64_alt}/include/sqlite3.h")
                set(_lixteen_vcpkg_x64 "${_lixteen_vcpkg_x64_alt}")
            endif()
        endif()
        if(EXISTS "${_lixteen_vcpkg_x64}/include/sqlite3.h" AND EXISTS "${_lixteen_vcpkg_x64}/lib/sqlite3.lib")
            target_include_directories(lixteen_core SYSTEM PRIVATE "${_lixteen_vcpkg_x64}/include")
            target_link_libraries(lixteen_core PRIVATE "${_lixteen_vcpkg_x64}/lib/sqlite3.lib")
            target_compile_definitions(lixteen_core PUBLIC LIXTEEN_HAS_SQLITE3=1)
            set(_lixteen_standalone_sqlite_dll "${_lixteen_vcpkg_x64}/bin/sqlite3.dll")
        endif()
        if(EXISTS "${_lixteen_vcpkg_x64}/include/zlib.h" AND EXISTS "${_lixteen_vcpkg_x64}/lib/zlib.lib")
            target_include_directories(lixteen_core SYSTEM PRIVATE "${_lixteen_vcpkg_x64}/include")
            target_link_libraries(lixteen_core PRIVATE "${_lixteen_vcpkg_x64}/lib/zlib.lib")
            target_compile_definitions(lixteen_core PUBLIC LIXTEEN_HAS_ZLIB=1)
            set(_lixteen_standalone_zlib_dll "${_lixteen_vcpkg_x64}/bin/zlib1.dll")
        endif()
        if(EXISTS "${_lixteen_vcpkg_x64}/bin/ngspice.dll")
            set(_lixteen_standalone_ngspice_dll "${_lixteen_vcpkg_x64}/bin/ngspice.dll")
        endif()
    else()
        find_package(Threads REQUIRED)
        target_link_libraries(lixteen_core PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
        find_package(SQLite3 QUIET)
        if(SQLite3_FOUND)
            target_link_libraries(lixteen_core PRIVATE SQLite::SQLite3)
            target_compile_definitions(lixteen_core PUBLIC LIXTEEN_HAS_SQLITE3=1)
        endif()
        find_package(ZLIB QUIET)
        if(ZLIB_FOUND)
            target_link_libraries(lixteen_core PRIVATE ZLIB::ZLIB)
            target_compile_definitions(lixteen_core PUBLIC LIXTEEN_HAS_ZLIB=1)
        endif()
        find_package(CURL QUIET)
        if(CURL_FOUND)
            target_link_libraries(lixteen_core PRIVATE CURL::libcurl)
            target_compile_definitions(lixteen_core PUBLIC LIXTEEN_HAS_CURL=1)
        endif()
    endif()
else()
    find_package(unofficial-sqlite3 CONFIG QUIET)
    if(unofficial-sqlite3_FOUND)
        set(_lx_sqlite3_target unofficial::sqlite3::sqlite3)
    else()
        find_package(SQLite3 REQUIRED)
        set(_lx_sqlite3_target SQLite::SQLite3)
    endif()
    find_package(ZLIB REQUIRED)
    target_compile_definitions(lixteen_core PRIVATE LIXTEEN_USE_KICAD_JSON_COMMON=1)
    target_compile_definitions(lixteen_core PUBLIC LIXTEEN_HAS_SQLITE3=1 LIXTEEN_HAS_ZLIB=1)
    target_include_directories(lixteen_core PUBLIC "${CMAKE_SOURCE_DIR}/include")
    target_link_libraries(lixteen_core PUBLIC kicommon PRIVATE nlohmann_json ${_lx_sqlite3_target} ZLIB::ZLIB)
    if(NOT WIN32)
        find_package(CURL QUIET)
        if(CURL_FOUND)
            target_link_libraries(lixteen_core PRIVATE CURL::libcurl)
            target_compile_definitions(lixteen_core PUBLIC LIXTEEN_HAS_CURL=1)
        endif()
    endif()
    if(TARGET pcbcommon)
        target_link_libraries(pcbcommon PUBLIC lixteen_core)
    endif()
endif()

if(WIN32)
    target_link_libraries(lixteen_core PUBLIC Advapi32 Winhttp Bcrypt Ws2_32 Version Dbghelp Ole32 Shell32 Uuid)
elseif(APPLE)
    enable_language(OBJCXX)
    target_sources(lixteen_core PRIVATE workbench/recent_project_macos.mm)
    find_library(LIXTEEN_SECURITY_FRAMEWORK Security REQUIRED)
    find_library(LIXTEEN_COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    find_library(LIXTEEN_CFNETWORK_FRAMEWORK CFNetwork REQUIRED)
    find_library(LIXTEEN_FOUNDATION_FRAMEWORK Foundation REQUIRED)
    target_link_libraries(lixteen_core PUBLIC
        ${LIXTEEN_SECURITY_FRAMEWORK}
        ${LIXTEEN_COREFOUNDATION_FRAMEWORK}
        ${LIXTEEN_CFNETWORK_FRAMEWORK}
        ${LIXTEEN_FOUNDATION_FRAMEWORK}
        iconv
    )
    if(_lixteen_standalone)
        find_library(LIXTEEN_AVFOUNDATION_FRAMEWORK AVFoundation REQUIRED)
        find_library(LIXTEEN_COREMEDIA_FRAMEWORK CoreMedia REQUIRED)
        find_library(LIXTEEN_COREVIDEO_FRAMEWORK CoreVideo REQUIRED)
        target_link_libraries(lixteen_core PUBLIC
            ${LIXTEEN_AVFOUNDATION_FRAMEWORK}
            ${LIXTEEN_COREMEDIA_FRAMEWORK}
            ${LIXTEEN_COREVIDEO_FRAMEWORK}
        )
    endif()
endif()

if(NOT _lixteen_standalone AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/kicad_wb/lixteen_workbench_host.cpp")
    add_library(lixteen_kicad_wb STATIC
        kicad_wb/lixteen_workbench_host.cpp
        kicad_wb/lixteen_workbench_host_helpers.cpp
        kicad_wb/lixteen_workbench_save_staging.cpp
        kicad_wb/lixteen_workbench_diagnostics_sim.cpp
        kicad_wb/lixteen_workbench_dock_layout.cpp
        kicad_wb/lixteen_workbench_import_update.cpp
        kicad_wb/lixteen_workbench_cross_probe.cpp
        kicad_wb/lixteen_workbench_theme_prefs.cpp
        kicad_wb/lixteen_workbench_library.cpp
        kicad_wb/lixteen_workbench_commands.cpp
        kicad_wb/lixteen_dynamic_command_bridge.cpp
        kicad_wb/lixteen_workbench_ai.cpp
        kicad_wb/lixteen_workbench_agent_tools.cpp
        kicad_wb/agent_tools/agent_tools_project_query.cpp
        kicad_wb/agent_tools/agent_tools_library.cpp
        kicad_wb/agent_tools/agent_tools_schematic.cpp
        kicad_wb/agent_tools/agent_tools_pcb.cpp
        kicad_wb/agent_tools/agent_tools_verify_sim.cpp
        kicad_wb/lixteen_workbench_workspace.cpp
        kicad_wb/workspace/workspace_project_tree_menu.cpp
        kicad_wb/workspace/workspace_git_server.cpp
        kicad_wb/workspace/workspace_new_project_modal.cpp
        kicad_wb/lixteen_workbench_export.cpp
        kicad_wb/lixteen_context_toolbar.cpp
        kicad_wb/lixteen_messages_pane.cpp
        kicad_wb/lixteen_check_inspector_pane.cpp
        kicad_wb/lixteen_check_launcher_dialog.cpp
        kicad_wb/lixteen_drc_config_dialog.cpp
        kicad_wb/lixteen_modular_layout_dialog.cpp
        kicad_wb/lixteen_pdf_export_dialog.cpp
        kicad_wb/lixteen_left_dock_host.cpp
        kicad_wb/lixteen_welcome_panel.cpp
        kicad_wb/lixteen_agent_pane.cpp
        kicad_wb/lixteen_ai_http_curl.cpp
        kicad_wb/lixteen_ai_settings_dialog.cpp
        kicad_wb/lixteen_prompt_studio_dialog.cpp
        kicad_wb/ai_settings/ai_settings_menus_routing.cpp
        kicad_wb/ai_settings/ai_settings_cli_providers.cpp
        kicad_wb/ai_settings/ai_settings_vault_persist.cpp
        kicad_wb/lixteen_mac_widgets.cpp
        kicad_wb/widgets/mac_vector_icons.cpp
        kicad_wb/widgets/mac_aui_dock_art.cpp
        kicad_wb/widgets/mac_popup_menu.cpp
        kicad_wb/lixteen_dock_ux_controller.cpp
        kicad_wb/lixteen_canvas_link_bar.cpp
        kicad_wb/lixteen_editor_bottom_strip.cpp
        kicad_wb/lixteen_canvas_tool_dock.cpp
        kicad_wb/lixteen_command_palette.cpp
        kicad_wb/lixteen_help_center_dialog.cpp
        kicad_wb/lixteen_hotkeys_dialog.cpp
        kicad_wb/lixteen_quick_grid_dialog.cpp
        kicad_wb/lixteen_snap_popover.cpp
        kicad_wb/lixteen_settings_center_dialog.cpp
        kicad_wb/cloud/lixteen_workbench_cloud_sync.cpp
        kicad_wb/cloud/lixteen_cloud_avatar_widgets.cpp
        kicad_wb/cloud/lixteen_cloud_account_panel.cpp
        kicad_wb/lixteen_parts_preview_widgets.cpp
        kicad_wb/parts_db/parts_symbol_preview_canvas.cpp
        kicad_wb/lixteen_library_v2_modals.cpp
        kicad_wb/lixteen_pdf_viewer_dialog.cpp
        kicad_wb/lixteen_lcsc_browser_dialog.cpp
        kicad_wb/lixteen_prop_lib_dock_host.cpp
        kicad_wb/inspectors/component_inspector_panel.cpp
        kicad_wb/inspectors/parts_sidebar_panel.cpp
        kicad_wb/inspectors/dimension_inspector_panel.cpp
        kicad_wb/inspectors/pcb_text_inspector_panel.cpp
        kicad_wb/inspectors/sch_text_inspector_panel.cpp
        kicad_wb/inspectors/measure_inspector_panel.cpp
        kicad_wb/inspectors/routing_inspector_panel.cpp
        kicad_wb/inspectors/meander_inspector_panel.cpp
        kicad_wb/inspectors/draw_preset_inspector_panel.cpp
        kicad_wb/inspectors/zone_inspector_panel.cpp
        kicad_wb/inspectors/field_page_inspector_panels.cpp
        kicad_wb/inspectors/rigid_flex_inspector_section.cpp
        kicad_wb/inspectors/pcb_page_inspector_section.cpp
        kicad_wb/lixteen_parts_db_dialog.cpp
        kicad_wb/parts_db/parts_db_list_views.cpp
        kicad_wb/parts_db/parts_db_symbols_footprints.cpp
        kicad_wb/parts_db/parts_db_parts_catalog.cpp
        kicad_wb/parts_db/parts_db_schematic_sync.cpp
        kicad_wb/lixteen_lcsc_import_dialog.cpp
        kicad_wb/lixteen_project_lib_ingest_dialog.cpp
        kicad_wb/lixteen_datasheet_ai_dialog.cpp
        kicad_wb/lixteen_footprint_wizard_dialog.cpp
        kicad_wb/lixteen_symbol_wizard_dialog.cpp
        kicad_wb/lixteen_fp_sym_studio_dialogs.cpp
        kicad_wb/lixteen_m92_dialogs.cpp
        kicad_wb/lixteen_sim_dialog.cpp
        kicad_wb/lixteen_calculator_dialog.cpp
        kicad_wb/lixteen_global_net_dialog.cpp
        kicad_wb/lixteen_split_workspace.cpp
        kicad_wb/lixteen_update_dialog.cpp
        kicad_wb/lixteen_server_git_dialog.cpp
    )

    target_compile_features(lixteen_kicad_wb PUBLIC cxx_std_20)
    set_target_properties(lixteen_kicad_wb PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    if(MSVC)
        target_compile_options(lixteen_kicad_wb PRIVATE /utf-8 /W3)
    else()
        target_compile_options(lixteen_kicad_wb PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    target_include_directories(lixteen_kicad_wb
        PUBLIC
            "${CMAKE_CURRENT_SOURCE_DIR}"
        PRIVATE
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_SOURCE_DIR}/common"
            "${CMAKE_SOURCE_DIR}/kicad"
            "${CMAKE_SOURCE_DIR}/eeschema"
            "${CMAKE_SOURCE_DIR}/pcbnew"
            "${CMAKE_SOURCE_DIR}/common/dialogs"
            "${CMAKE_BINARY_DIR}"
    )

    target_link_libraries(lixteen_kicad_wb
        PUBLIC
            lixteen_core
        PRIVATE
            common
            gal
            kicommon
            core
            nlohmann_json
            CURL::libcurl
            ${wxWidgets_LIBRARIES}
    )

    if(WIN32)
        target_link_libraries(lixteen_kicad_wb PRIVATE Ws2_32 windowscodecs Ole32)
        set(_lx_wv2_dll "${CMAKE_BINARY_DIR}/vcpkg_installed/x64-windows/bin/WebView2Loader.dll")
        if(EXISTS "${_lx_wv2_dll}")
            add_custom_command(TARGET lixteen_kicad_wb POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/kicad"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${_lx_wv2_dll}"
                    "${CMAKE_BINARY_DIR}/kicad/WebView2Loader.dll"
            )
        endif()
    elseif(APPLE)
        target_sources(lixteen_kicad_wb PRIVATE kicad_wb/lixteen_macos_embed.mm)
        target_link_libraries(lixteen_kicad_wb PRIVATE "-framework Cocoa")
    endif()
endif()

add_executable(lixteen_mcp_server
    mcp_server_main.cpp
)
set_target_properties(lixteen_mcp_server PROPERTIES
    OUTPUT_NAME "lixteen-mcp-server"
)
if(WIN32)
    # Build lixteen-mcp-server.exe as SUBSYSTEM:WINDOWS (with standard mainCRTStartup) so that
    # when external CLI hosts (Antigravity / Electron / Node / Codex) spawn the stdio MCP bridge
    # on every chat turn without CREATE_NO_WINDOW, Windows NEVER pops up a visible console window!
    set_target_properties(lixteen_mcp_server PROPERTIES
        WIN32_EXECUTABLE TRUE
    )
    if(MSVC)
        target_link_options(lixteen_mcp_server PRIVATE "/ENTRY:mainCRTStartup")
    endif()
endif()
if(MSVC)
    target_compile_options(lixteen_mcp_server PRIVATE /utf-8 /W4)
else()
    target_compile_options(lixteen_mcp_server PRIVATE -Wall -Wextra -Wpedantic)
endif()
target_link_libraries(lixteen_mcp_server PRIVATE lixteen_core)
if(_lixteen_standalone AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/compute_cli_main.cpp")
    add_executable(lixteen_compute_cli
        compute_cli_main.cpp
    )
    set_target_properties(lixteen_compute_cli PROPERTIES
        OUTPUT_NAME "lixteen-compute-cli"
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_include_directories(lixteen_compute_cli SYSTEM PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../../engine/kicad/thirdparty/nlohmann_json"
    )
    target_compile_definitions(lixteen_compute_cli PRIVATE JSON_HAS_FILESYSTEM=0)
    if(MSVC)
        target_compile_options(lixteen_compute_cli PRIVATE /utf-8 /W4)
    else()
        target_compile_options(lixteen_compute_cli PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    target_link_libraries(lixteen_compute_cli PRIVATE lixteen_core)
endif()
if(_lixteen_standalone AND DEFINED _lixteen_standalone_sqlite_dll AND EXISTS "${_lixteen_standalone_sqlite_dll}")
    add_custom_command(TARGET lixteen_mcp_server POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_lixteen_standalone_sqlite_dll}"
            "$<TARGET_FILE_DIR:lixteen_mcp_server>/sqlite3.dll"
    )
endif()
if(_lixteen_standalone AND DEFINED _lixteen_standalone_zlib_dll AND EXISTS "${_lixteen_standalone_zlib_dll}")
    add_custom_command(TARGET lixteen_mcp_server POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_lixteen_standalone_zlib_dll}"
            "$<TARGET_FILE_DIR:lixteen_mcp_server>/zlib1.dll"
    )
endif()

if(WIN32)
    add_executable(lixteen_launcher WIN32
        launcher_win32.cpp
        "${LIXTEEN_VER_GEN_RC}"
    )
    set_target_properties(lixteen_launcher PROPERTIES
        OUTPUT_NAME "Lixteen-EDA"
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_include_directories(lixteen_launcher PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../../assets/icons"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../engine/kicad/resources/bitmaps_png/icons"
    )
    target_compile_definitions(lixteen_launcher PRIVATE UNICODE _UNICODE)

    if(MSVC)
        target_compile_options(lixteen_launcher PRIVATE /utf-8 /W4)
    else()
        target_compile_options(lixteen_launcher PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    target_link_libraries(lixteen_launcher PRIVATE Shell32 User32 Advapi32 Bcrypt Version Dbghelp)
endif()
