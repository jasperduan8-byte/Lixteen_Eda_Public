/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2004-2015 Jean-Pierre Charras, jp.charras at wanadoo.fr
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, you may find one here:
 * http://www.gnu.org/licenses/old-licenses/gpl-2.0.html
 * or you may search the http://www.gnu.org website for the version 2 license,
 * or you may write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA
 */

/**
 * @file kicad.cpp
 * Main KiCad project manager file.
 */


#include <wx/filename.h>
#include <wx/log.h>
#include <wx/generic/logg.h>
#include <wx/msgout.h>
#include <wx/app.h>
#include <wx/stdpaths.h>
#include <wx/msgdlg.h>
#include <wx/cmdline.h>

#include <bitmap_store.h>
#include <bitmaps/bitmap_types.h>
#include <common.h>
#include <env_vars.h>
#include <file_history.h>
#include <font/fontconfig.h>
#include <hotkeys_basic.h>
#include <json_common.h>
#include <kiway.h>
#include <macros.h>
#include <paths.h>
#include <richio.h>
#include <settings/settings_manager.h>
#include <settings/kicad_settings.h>
#include <settings/common_settings.h>
#include <../include/startwizard/startwizard.h>
#include <systemdirsappend.h>
#include <thread_pool.h>
#include <trace_helpers.h>
#include <wildcards_and_files_ext.h>
#include <confirm.h>

#include <git/git_backend.h>
#include <git/libgit_backend.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include "pgm_kicad.h"
#include "kicad_manager_frame.h"
#include <lixteen_perf_scope.h>
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/vialeap_startup.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "lixteen/library/parts_database.h"
#include <lixteen_theme_bridge.h>

#include <cctype>
#include <cwctype>
#include <string_view>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <shellapi.h>

// Respect the OS per-application adapter choice. The actual OpenGL context
// reports its renderer to the profile, including on hybrid laptops.
#endif

#include <kiplatform/app.h>
#include <kiplatform/environment.h>

#ifdef KICAD_IPC_API
#include <api/api_server.h>
#endif

// a dummy to quiet linking with EDA_BASE_FRAME::config();
#include <kiface_base.h>

#include <libraries/library_manager.h>


KIFACE_BASE& Kiface()
{
    // This function should never be called.  It is only referenced from
    // EDA_BASE_FRAME::config() and this is only provided to satisfy the linker,
    // not to be actually called.
    wxLogFatalError( wxT( "Unexpected call to Kiface() in kicad/kicad.cpp" ) );

    throw std::logic_error( "Unexpected call to Kiface() in kicad/kicad.cpp" );
}


static PGM_KICAD program;

PGM_KICAD& PgmTop()
{
    return program;
}

namespace
{

void ConfigureStandaloneEnvironmentFallback()
{
    if( wxGetEnv( wxS( "KICAD_RUN_FROM_BUILD_DIR" ), nullptr ) )
        return;

    std::error_code             ec;
    const std::filesystem::path exePath( wxStandardPaths::Get().GetExecutablePath().wc_str() );
    const std::filesystem::path binDir  = exePath.parent_path();
    const std::filesystem::path appRoot = binDir.parent_path();

    std::string binName = binDir.filename().string();
    for( char& ch : binName )
        ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );

#ifdef __WXMAC__
    const std::filesystem::path stockShare = appRoot / "SharedSupport";
    if( binName != "macos" || !std::filesystem::exists( stockShare, ec ) )
        return;

    wxString homeWx;
    (void) wxGetEnv( wxS( "HOME" ), &homeWx );
    if( homeWx.IsEmpty() )
        return;

    const std::filesystem::path homeDir( homeWx.wc_str() );
    const std::filesystem::path prefsBase  = homeDir / "Library" / "Preferences";
    const std::filesystem::path lixCfgHome = prefsBase / "LixteenEDA";
    const std::filesystem::path lixVerDir  = lixCfgHome / "10.0";
    const std::filesystem::path oldVerDir  = prefsBase / "kicad" / "10.0";

    if( !wxGetEnv( wxS( "KICAD_CONFIG_HOME" ), nullptr ) )
    {
        if( !std::filesystem::exists( lixVerDir / "lixteen_ui_prefs.json", ec )
            && std::filesystem::is_directory( oldVerDir, ec ) )
        {
            std::filesystem::create_directories( lixVerDir, ec );
            for( const auto& entry : std::filesystem::directory_iterator( oldVerDir, ec ) )
            {
                if( !entry.is_regular_file( ec ) )
                    continue;
                std::string low = entry.path().filename().string();
                for( char& ch : low )
                    ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );
                if( low.rfind( "lixteen_", 0 ) != 0 )
                    continue;
                const bool isJson   = ( low.size() >= 5 && low.rfind( ".json" ) == low.size() - 5 );
                const bool isSqlite = ( low.rfind( "lixteen_parts_db.sqlite", 0 ) == 0 );
                if( isJson || isSqlite )
                {
                    std::filesystem::copy_file( entry.path(),
                                                lixVerDir / entry.path().filename(),
                                                std::filesystem::copy_options::skip_existing,
                                                ec );
                }
            }
        }
        wxSetEnv( wxS( "KICAD_CONFIG_HOME" ), wxString::FromUTF8( lixCfgHome.string() ) );
    }

    if( !wxGetEnv( wxS( "KICAD_CACHE_HOME" ), nullptr ) )
    {
        const std::filesystem::path cacheDir = homeDir / "Library" / "Caches" / "LixteenEDA";
        wxSetEnv( wxS( "KICAD_CACHE_HOME" ), wxString::FromUTF8( cacheDir.string() ) );
    }

    if( !wxGetEnv( wxS( "KICAD_DOCUMENTS_HOME" ), nullptr ) )
    {
        const std::filesystem::path docsDir = homeDir / "Documents" / "LixteenEDA";
        wxSetEnv( wxS( "KICAD_DOCUMENTS_HOME" ), wxString::FromUTF8( docsDir.string() ) );
    }

    wxString allowExt;
    if( !wxGetEnv( wxS( "LIXTEEN_ALLOW_EXTERNAL_KICAD_ENV" ), &allowExt ) || allowExt != wxS( "1" ) )
    {
        wxUnsetEnv( wxS( "KICAD" ) );
        wxUnsetEnv( wxS( "KISYSMOD" ) );
        wxUnsetEnv( wxS( "KISYS3DMOD" ) );
        wxUnsetEnv( wxS( "KICAD_SYMBOL_DIR" ) );
        wxUnsetEnv( wxS( "KICAD_PTEMPLATES" ) );
        wxUnsetEnv( wxS( "PYTHONHOME" ) );
        wxUnsetEnv( wxS( "PYTHONPATH" ) );

        const std::filesystem::path libRoot = lixteen::library::ResolveActiveLibraryRoot( lixVerDir );
        wxSetEnv( wxS( "KICAD_STOCK_DATA_HOME" ), wxString::FromUTF8( stockShare.string() ) );
        wxSetEnv( wxS( "KICAD10_SYMBOL_DIR" ), wxString::FromUTF8( ( libRoot / "symbols" ).string() ) );
        wxSetEnv( wxS( "KICAD10_FOOTPRINT_DIR" ), wxString::FromUTF8( ( libRoot / "footprints" ).string() ) );
        wxSetEnv( wxS( "KICAD10_3DMODEL_DIR" ), wxString::FromUTF8( ( libRoot / "3dmodels" ).string() ) );
        wxSetEnv( wxS( "KICAD10_TEMPLATE_DIR" ), wxString::FromUTF8( ( stockShare / "template" ).string() ) );
        wxSetEnv( wxS( "KICAD10_DESIGN_BLOCK_DIR" ), wxString::FromUTF8( ( stockShare / "blocks" ).string() ) );
    }
#else
    const std::filesystem::path stockShare = appRoot / "share" / "kicad";
    if( binName != "bin" || !std::filesystem::exists( stockShare, ec ) )
        return;

    wxString appDataWx;
    wxString localAppWx;
    wxString userProfWx;
    (void) wxGetEnv( wxS( "APPDATA" ), &appDataWx );
    (void) wxGetEnv( wxS( "LOCALAPPDATA" ), &localAppWx );
    (void) wxGetEnv( wxS( "USERPROFILE" ), &userProfWx );

    if( !wxGetEnv( wxS( "KICAD_CONFIG_HOME" ), nullptr ) && !appDataWx.IsEmpty() )
    {
        const std::filesystem::path appDataDir( appDataWx.wc_str() );
        const std::filesystem::path lixCfgHome = appDataDir / L"LixteenEDA";
        const std::filesystem::path lixVerDir  = lixCfgHome / L"10.0";
        const std::filesystem::path oldVerDir  = appDataDir / L"kicad" / L"10.0";

        if( !std::filesystem::exists( lixVerDir / L"lixteen_ui_prefs.json", ec )
            && std::filesystem::is_directory( oldVerDir, ec ) )
        {
            std::filesystem::create_directories( lixVerDir, ec );
            for( const auto& entry : std::filesystem::directory_iterator( oldVerDir, ec ) )
            {
                if( !entry.is_regular_file( ec ) )
                    continue;
                std::wstring low = entry.path().filename().wstring();
                for( wchar_t& wch : low )
                {
                    if( wch >= L'A' && wch <= L'Z' )
                        wch = static_cast<wchar_t>( wch - L'A' + L'a' );
                }
                if( low.rfind( L"lixteen_", 0 ) != 0 )
                    continue;
                const bool isJson   = ( low.size() >= 5 && low.rfind( L".json" ) == low.size() - 5 );
                const bool isSqlite = ( low.rfind( L"lixteen_parts_db.sqlite", 0 ) == 0 );
                if( isJson || isSqlite )
                {
                    std::filesystem::copy_file( entry.path(),
                                                lixVerDir / entry.path().filename(),
                                                std::filesystem::copy_options::skip_existing,
                                                ec );
                }
            }
        }
        wxSetEnv( wxS( "KICAD_CONFIG_HOME" ), wxString( lixCfgHome.wstring() ) );
    }

    if( !wxGetEnv( wxS( "KICAD_CACHE_HOME" ), nullptr ) && !localAppWx.IsEmpty() )
    {
        const std::filesystem::path cacheDir =
                std::filesystem::path( localAppWx.wc_str() ) / L"LixteenEDA" / L"cache";
        wxSetEnv( wxS( "KICAD_CACHE_HOME" ), wxString( cacheDir.wstring() ) );
    }

    if( !wxGetEnv( wxS( "KICAD_DOCUMENTS_HOME" ), nullptr ) )
    {
        if( !userProfWx.IsEmpty() )
        {
            const std::filesystem::path docsBase = std::filesystem::path( userProfWx.wc_str() ) / L"Documents";
            if( std::filesystem::is_directory( docsBase, ec ) )
                wxSetEnv( wxS( "KICAD_DOCUMENTS_HOME" ), wxString( ( docsBase / L"LixteenEDA" ).wstring() ) );
        }
        if( !wxGetEnv( wxS( "KICAD_DOCUMENTS_HOME" ), nullptr ) && !localAppWx.IsEmpty() )
        {
            const std::filesystem::path docsDir =
                    std::filesystem::path( localAppWx.wc_str() ) / L"LixteenEDA" / L"documents";
            wxSetEnv( wxS( "KICAD_DOCUMENTS_HOME" ), wxString( docsDir.wstring() ) );
        }
    }

    wxString allowExt;
    if( !wxGetEnv( wxS( "LIXTEEN_ALLOW_EXTERNAL_KICAD_ENV" ), &allowExt ) || allowExt != wxS( "1" ) )
    {
        wxUnsetEnv( wxS( "KICAD" ) );
        wxUnsetEnv( wxS( "KISYSMOD" ) );
        wxUnsetEnv( wxS( "KISYS3DMOD" ) );
        wxUnsetEnv( wxS( "KICAD_SYMBOL_DIR" ) );
        wxUnsetEnv( wxS( "KICAD_PTEMPLATES" ) );

        const std::filesystem::path lixVerDir =
                !appDataWx.IsEmpty()
                        ? ( std::filesystem::path( appDataWx.wc_str() ) / L"LixteenEDA" / L"10.0" )
                        : std::filesystem::path();
        const std::filesystem::path libRoot =
                !lixVerDir.empty()
                        ? lixteen::library::ResolveActiveLibraryRoot( lixVerDir )
                        : stockShare;

        wxSetEnv( wxS( "KICAD_STOCK_DATA_HOME" ), wxString( stockShare.wstring() ) );
        wxSetEnv( wxS( "KICAD10_SYMBOL_DIR" ), wxString( ( libRoot / "symbols" ).wstring() ) );
        wxSetEnv( wxS( "KICAD10_FOOTPRINT_DIR" ), wxString( ( libRoot / "footprints" ).wstring() ) );
        wxSetEnv( wxS( "KICAD10_3DMODEL_DIR" ), wxString( ( libRoot / "3dmodels" ).wstring() ) );
        wxSetEnv( wxS( "KICAD10_TEMPLATE_DIR" ), wxString( ( stockShare / "template" ).wstring() ) );
        wxSetEnv( wxS( "KICAD10_DESIGN_BLOCK_DIR" ), wxString( ( stockShare / "blocks" ).wstring() ) );
    }
#endif
}

void EnsureGlobalLibraryTablesSelfHealed( LIBRARY_MANAGER& aLibMgr )
{
    std::error_code             ec;
    const std::filesystem::path userSettingsDir( PATHS::GetUserSettingsPath().wc_str() );
    const std::filesystem::path libRoot =
            !userSettingsDir.empty()
                    ? lixteen::library::ResolveActiveLibraryRoot( userSettingsDir )
                    : std::filesystem::path( PATHS::GetStockDataPath( false ).wc_str() );

    // Single Source of Truth: bind KICAD10_{SYMBOL,FOOTPRINT,3DMODEL}_DIR to writable <LibRoot>
    wxString allowExt;
    if( !libRoot.empty()
        && ( !wxGetEnv( wxS( "LIXTEEN_ALLOW_EXTERNAL_KICAD_ENV" ), &allowExt )
             || allowExt != wxS( "1" ) ) )
    {
        const wxString symDirWx( ( libRoot / "symbols" ).wstring() );
        const wxString fpDirWx( ( libRoot / "footprints" ).wstring() );
        const wxString m3dDirWx( ( libRoot / "3dmodels" ).wstring() );
        wxSetEnv( wxS( "KICAD10_SYMBOL_DIR" ), symDirWx );
        wxSetEnv( wxS( "KICAD10_FOOTPRINT_DIR" ), fpDirWx );
        wxSetEnv( wxS( "KICAD10_3DMODEL_DIR" ), m3dDirWx );

        if( PgmOrNull() && Pgm().GetCommonSettings() )
        {
            ENV_VAR_MAP& vars = Pgm().GetLocalEnvVariables();
            vars[wxS( "KICAD10_SYMBOL_DIR" )]    = ENV_VAR_ITEM( symDirWx, true );
            vars[wxS( "KICAD10_FOOTPRINT_DIR" )] = ENV_VAR_ITEM( fpDirWx, true );
            vars[wxS( "KICAD10_3DMODEL_DIR" )]   = ENV_VAR_ITEM( m3dDirWx, true );
        }
    }

    // One-time silent migration of legacy Lixteen_User.pretty into LX_FP_User.pretty (non-destructive)
    if( !libRoot.empty() )
    {
        const auto legacyPretty = libRoot / "Lixteen_User.pretty";
        const auto targetPretty = libRoot / "footprints" / "LX_FP_User.pretty";
        if( std::filesystem::is_directory( legacyPretty, ec ) )
        {
            std::filesystem::create_directories( targetPretty, ec );
            std::filesystem::copy( legacyPretty, targetPretty,
                                   std::filesystem::copy_options::recursive
                                           | std::filesystem::copy_options::skip_existing,
                                   ec );
            ec.clear();
        }
    }

    // Non-destructive seeding of all 8 LX_SYM_* + 8 LX_FP_* + 8 LX_3D_* into <LibRoot>
    // (skip_existing preserves every user edit to standard or user libraries across restarts & upgrades)
    if( !libRoot.empty() )
    {
        std::string exportErr;
        (void) lixteen::library::ExportBuiltinStockLibraries( libRoot, &exportErr, false );
    }

    // Ensure stock template/{sym-lib-table,fp-lib-table} exist so chained stock table references resolve
    const std::filesystem::path stockRoot( PATHS::GetStockDataPath( false ).wc_str() );
    if( !stockRoot.empty()
        && ( !LIBRARY_MANAGER::IsTableValid( LIBRARY_MANAGER::StockTablePath( LIBRARY_TABLE_TYPE::SYMBOL ) )
             || !LIBRARY_MANAGER::IsTableValid(
                     LIBRARY_MANAGER::StockTablePath( LIBRARY_TABLE_TYPE::FOOTPRINT ) ) ) )
    {
        const auto libTplDir   = libRoot / "template";
        const auto stockTplDir = stockRoot / "template";
        std::filesystem::create_directories( stockTplDir, ec );
        for( const char* fn : { "sym-lib-table", "fp-lib-table", "design-block-lib-table",
                                "pagelayout_default.kicad_wks" } )
        {
            if( std::filesystem::is_regular_file( libTplDir / fn, ec ) )
            {
                std::filesystem::copy_file( libTplDir / fn, stockTplDir / fn,
                                            std::filesystem::copy_options::overwrite_existing, ec );
                ec.clear();
            }
        }
        if( !LIBRARY_MANAGER::IsTableValid( LIBRARY_MANAGER::StockTablePath( LIBRARY_TABLE_TYPE::SYMBOL ) )
            || !LIBRARY_MANAGER::IsTableValid(
                    LIBRARY_MANAGER::StockTablePath( LIBRARY_TABLE_TYPE::FOOTPRINT ) ) )
        {
            std::string exportErr;
            (void) lixteen::library::ExportBuiltinStockLibraries( stockRoot, &exportErr, false );
        }
    }

    for( LIBRARY_TABLE_TYPE type : { LIBRARY_TABLE_TYPE::SYMBOL,
                                     LIBRARY_TABLE_TYPE::FOOTPRINT,
                                     LIBRARY_TABLE_TYPE::DESIGN_BLOCK } )
    {
        const wxString globalPath = LIBRARY_MANAGER::DefaultGlobalTablePath( type );
        if( !LIBRARY_MANAGER::IsTableValid( globalPath ) )
            LIBRARY_MANAGER::CreateGlobalTable( type, true );

        const wxString stockPath = LIBRARY_MANAGER::StockTablePath( type );
        if( !LIBRARY_MANAGER::IsTableValid( stockPath ) )
            continue;

        LIBRARY_TABLE tbl( wxFileName( globalPath ), LIBRARY_TABLE_SCOPE::GLOBAL );
        if( !tbl.IsOk() )
            continue;

        bool dirty = false;
        for( LIBRARY_TABLE_ROW& row : tbl.Rows() )
        {
            if( row.Type() == LIBRARY_TABLE_ROW::TABLE_TYPE_NAME )
            {
                const wxString resolved = ExpandEnvVarSubstitutions( row.URI(), nullptr );
                wxFileName     target( resolved );
                target.MakeAbsolute( wxFileName( globalPath ).GetPath() );
                if( !target.IsFileReadable() )
                {
                    row.SetURI( LIBRARY_MANAGER::StockTableReferenceURI( type ) );
                    row.SetOk( true );
                    dirty = true;
                }
            }
            else if( type == LIBRARY_TABLE_TYPE::SYMBOL || type == LIBRARY_TABLE_TYPE::FOOTPRINT )
            {
                // Repair stale direct LX_SYM_* / LX_FP_* URIs pointing at old share/kicad or missing paths
                const wxString nick = row.Nickname();
                const bool     isLxSym =
                        ( type == LIBRARY_TABLE_TYPE::SYMBOL && nick.StartsWith( wxS( "LX_SYM_" ) ) );
                const bool isLxFp =
                        ( type == LIBRARY_TABLE_TYPE::FOOTPRINT && nick.StartsWith( wxS( "LX_FP_" ) ) );
                if( isLxSym || isLxFp )
                {
                    const wxString canonicalUri =
                            isLxSym ? ( wxS( "${KICAD10_SYMBOL_DIR}/" ) + nick + wxS( ".kicad_sym" ) )
                                    : ( wxS( "${KICAD10_FOOTPRINT_DIR}/" ) + nick + wxS( ".pretty" ) );
                    if( row.URI() != canonicalUri )
                    {
                        row.SetURI( canonicalUri );
                        row.SetDisabled( false );
                        row.SetOk( true );
                        dirty = true;
                    }
                }
            }
        }

        if( tbl.Rows().empty() )
        {
            LIBRARY_TABLE_ROW& chained = tbl.InsertRow();
            chained.SetType( LIBRARY_TABLE_ROW::TABLE_TYPE_NAME );
            chained.SetNickname( wxT( "KiCad" ) );
            chained.SetDescription( _( "KiCad Default Libraries" ) );
            chained.SetURI( LIBRARY_MANAGER::StockTableReferenceURI( type ) );
            chained.SetOk( true );
            dirty = true;
        }

        if( dirty )
            (void) tbl.Save();
    }

    (void) aLibMgr;
}

}  // namespace


bool PGM_KICAD::OnPgmInit()
{
    LIXTEEN_PERF_SCOPE startup( "app.init" );
    ConfigureStandaloneEnvironmentFallback();
    App().SetAppDisplayName( wxT( "ViaLeap" ) );

#if defined(DEBUG)
    wxString absoluteArgv0 = wxStandardPaths::Get().GetExecutablePath();

    if( !wxIsAbsolutePath( absoluteArgv0 ) )
    {
        wxLogError( wxT( "No meaningful argv[0]" ) );
        return false;
    }
#endif

    // Initialize the git backend before trying to initialize individual programs
    SetGitBackend( new LIBGIT_BACKEND() );
    GetGitBackend()->Init();

    static const wxCmdLineEntryDesc desc[] = {
        { wxCMD_LINE_OPTION, "f", "frame", "Frame to load", wxCMD_LINE_VAL_STRING, 0 },
        { wxCMD_LINE_SWITCH, "n", "new", "New instance of KiCad, does not attempt to load previously open files",
          wxCMD_LINE_VAL_NONE, 0 },
#ifndef __WXOSX__
        { wxCMD_LINE_SWITCH, nullptr, "software-rendering", "Use software rendering instead of OpenGL",
          wxCMD_LINE_VAL_NONE, 0 },
#endif
        { wxCMD_LINE_PARAM, nullptr, nullptr, "File to load", wxCMD_LINE_VAL_STRING,
          wxCMD_LINE_PARAM_MULTIPLE | wxCMD_LINE_PARAM_OPTIONAL },
        { wxCMD_LINE_NONE, nullptr, nullptr, nullptr, wxCMD_LINE_VAL_NONE, 0 }
    };

    wxCmdLineParser parser( App().argc, App().argv );
    parser.SetDesc( desc );
    parser.Parse( false );

    FRAME_T appType = KICAD_MAIN_FRAME_T;

    const struct
    {
        wxString name;
        FRAME_T  type;
    } frameTypes[] = { { wxT( "pcb" ), FRAME_PCB_EDITOR },
                       { wxT( "fpedit" ), FRAME_FOOTPRINT_EDITOR },
                       { wxT( "sch" ), FRAME_SCH },
                       { wxT( "calc" ), FRAME_CALC },
                       { wxT( "bm2cmp" ), FRAME_BM2CMP },
                       { wxT( "ds" ), FRAME_PL_EDITOR },
                       { wxT( "gerb" ), FRAME_GERBER },
                       { wxT( "" ), FRAME_T_COUNT } };

    wxString frameName;

    if( parser.Found( "frame", &frameName ) )
    {
        appType = FRAME_T_COUNT;

        for( const auto& it : frameTypes )
        {
            if( it.name == frameName )
                appType = it.type;
        }

        if( appType == FRAME_T_COUNT )
        {
            wxLogError( wxT( "Unknown frame: %s" ), frameName );
            // Clean up
            OnPgmExit();
            return false;
        }
    }

    if( appType == KICAD_MAIN_FRAME_T )
    {
        Kiway.SetCtlBits( KFCTL_CPP_PROJECT_SUITE );
    }
    else
    {
        Kiway.SetCtlBits( KFCTL_STANDALONE );
    }

#ifndef __WXMAC__
    if( parser.Found( "software-rendering" ) )
    {
        wxSetEnv( "KICAD_SOFTWARE_RENDERING", "1" );
    }
#endif

    bool skipPythonInit = false;

    if( appType == KICAD_MAIN_FRAME_T || appType == FRAME_BM2CMP || appType == FRAME_PL_EDITOR
        || appType == FRAME_GERBER || appType == FRAME_CALC )
        skipPythonInit = true;

    startup.Mark( "environment" );
    if( !InitPgm( false, skipPythonInit ) )
        return false;
    startup.Mark( "program" );


    m_bm.InitSettings( new KICAD_SETTINGS );
    GetSettingsManager().RegisterSettings( PgmSettings() );
    GetSettingsManager().SetKiway( &Kiway );
    m_bm.Init();
    startup.Mark( "settings" );

    LIXTEEN_THEME_MODE wantThemeMode = LIXTEEN_THEME_MODE::LIGHT;
    LIXTEEN_GRAPHICS_PERF_MODE wantGfxPerfMode = LIXTEEN_GRAPHICS_PERF_MODE::AUTO;
    {
        std::error_code ec;
        const std::filesystem::path prefsPath =
                std::filesystem::path( PATHS::GetUserSettingsPath().wc_str() )
                / "lixteen_ui_prefs.json";
        if( std::filesystem::exists( prefsPath, ec ) )
        {
            std::ifstream ifs( prefsPath, std::ios::binary );
            if( ifs )
            {
                const nlohmann::json parsed = nlohmann::json::parse( ifs, nullptr, false );
                if( parsed.is_object() )
                {
                    if( parsed.contains( "theme_mode" ) && parsed["theme_mode"].is_string() )
                    {
                        wantThemeMode = LixteenThemeModeFromKey( parsed["theme_mode"].get<std::string>() );
                    }
                    else if( parsed.contains( "color_theme" ) && parsed["color_theme"].is_string()
                             && parsed["color_theme"].get<std::string>() == "_lixteen_ad_eyecare" )
                    {
                        wantThemeMode = LIXTEEN_THEME_MODE::EYECARE;
                    }
                    else if( parsed.contains( "dark_ui" ) && parsed["dark_ui"].is_boolean() )
                    {
                        wantThemeMode = parsed["dark_ui"].get<bool>() ? LIXTEEN_THEME_MODE::DARK
                                                                     : LIXTEEN_THEME_MODE::LIGHT;
                    }

                    if( parsed.contains( "custom_canvas_type" )
                        && parsed["custom_canvas_type"].is_number_integer()
                        && parsed.contains( "custom_aa_mode" )
                        && parsed["custom_aa_mode"].is_number_integer() )
                    {
                        LixteenSetCustomGraphicsOverride(
                                parsed["custom_canvas_type"].get<int>(),
                                parsed["custom_aa_mode"].get<int>() );
                    }

                    if( parsed.contains( "graphics_perf_mode" )
                        && parsed["graphics_perf_mode"].is_string() )
                    {
                        wantGfxPerfMode = LixteenGraphicsPerfModeFromKey(
                                parsed["graphics_perf_mode"].get<std::string>() );
                    }
                }
            }
        }
    }
    lixteen::wb::ViaLeapStartup branding;
    if( appType == KICAD_MAIN_FRAME_T )
        branding.Begin( wantThemeMode );

    const bool wantDarkUi = ( wantThemeMode == LIXTEEN_THEME_MODE::DARK );

    // Detect GPU capability once (DXGI) and apply effective 2D/3D graphics profile before any canvas is created.
    (void) LixteenDetectGraphicsHardware();
    LixteenSetGraphicsPerfMode( wantGfxPerfMode );
    startup.Mark( "graphics" );
    const LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE startupGfx = LixteenGetEffectiveGraphicsProfile();

    if( COMMON_SETTINGS* cfg = Pgm().GetCommonSettings() )
    {
        cfg->m_Appearance.app_theme  = wantDarkUi ? APP_THEME::DARK : APP_THEME::LIGHT;
        cfg->m_Appearance.icon_theme = wantDarkUi ? ICON_THEME::DARK : ICON_THEME::LIGHT;
        cfg->m_Graphics.canvas_type  = startupGfx.canvasType;
        cfg->m_Graphics.aa_mode      = startupGfx.aa2dMode;
    }

    LixteenSetActiveThemeMode( wantThemeMode );
    LixteenInstallGlobalThemeEventFilter();
    lixteen::wb::SetMacRuntimeDarkTheme( wantDarkUi );
#if defined( __WXMSW__ ) && wxCHECK_VERSION( 3, 3, 0 )
    wxTheApp->MSWEnableDarkMode( wxApp::DarkMode_Always,
                                 lixteen::wb::CreateLixteenDarkModeSettings( wantDarkUi ) );
#else
    KIPLATFORM::APP::EnableDarkMode( wantDarkUi );
#endif
    // MSWEnableDarkMode(DarkMode_Always) forces uxtheme PreferredAppMode=ForceDark(2);
    // re-apply Lixteen's active theme mode immediately so Light/EyeCare native popups stay light.
    LixteenSetActiveThemeMode( wantThemeMode );

    if( BITMAP_STORE* bmpStore = GetBitmapStore() )
    {
        bmpStore->ThemeChanged();
    }

    // Add search paths to feed the PGM_KICAD::SysSearch() function,
    // currently limited in support to only look for project templates
    {
        SEARCH_STACK bases;

        SystemDirsAppend( &bases );

        for( unsigned i = 0; i < bases.GetCount(); ++i )
        {
            wxFileName fn( bases[i], wxEmptyString );

            // Add KiCad template file path to search path list.
            fn.AppendDir( wxT( "template" ) );

            // Only add path if exists and can be read by the user.
            if( fn.DirExists() && fn.IsDirReadable() )
                m_bm.m_search.AddPaths( fn.GetPath() );
        }

        auto insertExpanded = [&]( const wxString& aValue )
        {
            wxString resolved = ExpandEnvVarSubstitutions( aValue, nullptr );

            // Skip values that still contain unresolved variable references so we don't
            // pollute the search stack with paths like "${MISSING}/templates".
            if( resolved.Contains( wxT( "${" ) ) || resolved.Contains( wxT( "$(" ) ) )
                return;

            m_bm.m_search.Insert( resolved, 0 );
        };

        // The versioned TEMPLATE_DIR takes precedence over the search stack template path.
        if( std::optional<wxString> v = ENV_VAR::GetVersionedEnvVarValue( GetLocalEnvVariables(),
                                                                          wxT( "TEMPLATE_DIR" ) ) )
        {
            if( !v->IsEmpty() )
                insertExpanded( *v );
        }

        // We've been adding system (installed default) search paths so far, now for user paths
        // The default user search path is inside KIPLATFORM::ENV::GetDocumentsPath()
        m_bm.m_search.Insert( PATHS::GetUserTemplatesPath(), 0 );

        // ...but the user can override that default with the KICAD_USER_TEMPLATE_DIR env var.
        // The value may itself reference other KiCad path variables, so expand them here.
        ENV_VAR_MAP_CITER it = GetLocalEnvVariables().find( "KICAD_USER_TEMPLATE_DIR" );

        if( it != GetLocalEnvVariables().end() && it->second.GetValue() != wxEmptyString )
            insertExpanded( it->second.GetValue() );
    }

    wxFrame*      frame = nullptr;
    KIWAY_PLAYER* playerFrame = nullptr;
    KICAD_MANAGER_FRAME* managerFrame = nullptr;
    startup.Mark( "theme" );

    if( appType == KICAD_MAIN_FRAME_T )
    {
        branding.Status( "正在准备工作台…" );
        managerFrame = new KICAD_MANAGER_FRAME( nullptr, wxT( "ViaLeap" ), wxDefaultPosition,
                                                wxWindow::FromDIP( wxSize( 775, -1 ), NULL ) );
        frame = managerFrame;

        STARTWIZARD startWizard;
        startWizard.CheckAndRun( frame );
    }
    else
    {
        // Use KIWAY to create a top window, which registers its existence also.
        // "TOP_FRAME" is a macro that is passed on compiler command line from CMake,
        // and is one of the types in FRAME_T.
        playerFrame = Kiway.Player( appType, true );
        frame = playerFrame;

        if( frame == nullptr )
        {
            return false;
        }
    }

    App().SetTopWindow( frame );
    startup.Mark( "window" );

    if( playerFrame )
        App().SetAppDisplayName( playerFrame->GetAboutTitle() );

    Kiway.SetTop( frame );

    wxString appExeForTaskbar = wxStandardPaths::Get().GetExecutablePath();
    {
        wxFileName exeFn( appExeForTaskbar );
        exeFn.RemoveLastDir();
        exeFn.SetFullName( wxS( "Lixteen-EDA.exe" ) );
        if( exeFn.FileExists() )
            appExeForTaskbar = exeFn.GetFullPath();
    }
    KIPLATFORM::ENV::SetAppDetailsForWindow( frame, '"' + appExeForTaskbar + '"' + " -n",
                                             wxS( "ViaLeap" ) );

    KICAD_SETTINGS* settings = static_cast<KICAD_SETTINGS*>( PgmSettings() );

    branding.Status( "正在载入设计库…" );
    EnsureGlobalLibraryTablesSelfHealed( GetLibraryManager() );
    startup.Mark( "seed" );
    GetLibraryManager().LoadGlobalTables();
    startup.Mark( "tables" );

#ifdef KICAD_IPC_API
    m_api_server = std::make_unique<KICAD_API_SERVER>();
    m_api_common_handler = std::make_unique<API_HANDLER_COMMON>();
    m_api_server->RegisterHandler( m_api_common_handler.get() );
#endif

    wxString                           projToLoad;
    std::vector<std::filesystem::path> externalPathsToImport;

    branding.Finish();
    HideSplash();

    if( playerFrame && parser.GetParamCount() )
    {
        // Now after the frame processing, the rest of the positional args are files
        std::vector<wxString> fileArgs;
        /*
            gerbview handles multiple project data files, i.e. gerber files on
            cmd line. Others currently do not, they handle only one. For common
            code simplicity we simply pass all the arguments in however, each
            program module can do with them what they want, ignore, complain
            whatever.  We don't establish policy here, as this is a multi-purpose
            launcher.
        */

        for( size_t i = 0; i < parser.GetParamCount(); i++ )
            fileArgs.push_back( parser.GetParam( i ) );

        // special attention to a single argument: argv[1] (==argSet[0])
        if( fileArgs.size() == 1 )
        {
            wxFileName argv1( fileArgs[0] );

#if defined( PGM_DATA_FILE_EXT )
            // PGM_DATA_FILE_EXT, if present, may be different for each compile,
            // it may come from CMake on the compiler command line, but often does not.
            // This facility is mostly useful for those program footprints
            // supporting a single argv[1].
            if( !argv1.GetExt() )
                argv1.SetExt( wxT( PGM_DATA_FILE_EXT ) );
#endif
            argv1.MakeAbsolute();

            fileArgs[0] = argv1.GetFullPath();
        }

        // Use the KIWAY_PLAYER::OpenProjectFiles() API function:
        if( !playerFrame->OpenProjectFiles( fileArgs ) )
        {
            // OpenProjectFiles() API asks that it report failure to the UI.
            // Nothing further to say here.

            // We've already initialized things at this point, but wx won't call OnExit if
            // we fail out. Call our own cleanup routine here to ensure the relevant resources
            // are freed at the right time (if they aren't, segfaults will occur).
            OnPgmExit();

            // Fail the process startup if the file could not be opened,
            // although this is an optional choice, one that can be reversed
            // also in the KIFACE specific OpenProjectFiles() return value.
            return false;
        }
    }
    else if( managerFrame )
    {
        if( parser.GetParamCount() > 0 )
        {
            const wxString rawFirst = parser.GetParam( 0 );
            wxFileName     tmp( rawFirst );

            const bool isSingleKiCadProject =
                    ( parser.GetParamCount() == 1 ) && !wxDirExists( rawFirst )
                    && ( tmp.GetExt().CmpNoCase( FILEEXT::ProjectFileExtension ) == 0
                         || tmp.GetExt().CmpNoCase( FILEEXT::LegacyProjectFileExtension ) == 0 );

            if( isSingleKiCadProject )
            {
                projToLoad = tmp.GetFullPath();
            }
            else
            {
                for( size_t i = 0; i < parser.GetParamCount(); ++i )
                {
                    const wxString rawArg = parser.GetParam( i );
                    if( wxFileExists( rawArg ) || wxDirExists( rawArg ) )
                    {
                        wxFileName argFn( rawArg );
                        if( wxDirExists( rawArg ) )
                            argFn = wxFileName::DirName( rawArg );
                        argFn.MakeAbsolute();
                        externalPathsToImport.emplace_back( argFn.GetFullPath().wc_str() );
                    }
                }

                if( externalPathsToImport.empty() )
                {
                    DisplayErrorMessage( nullptr,
                                         wxString::Format( _( "File '%s'\n"
                                                              "does not exist or could not be opened." ),
                                                           tmp.GetFullPath() ) );
                }
            }
        }

        // If no file was given as an argument, check that there was a file open.
        const bool skipAutoReopen = !externalPathsToImport.empty();
        if( projToLoad.IsEmpty() && settings->m_OpenProjects.size() && !parser.FoundSwitch( "new" )
            && !skipAutoReopen )
        {
            wxString last_pro = settings->m_OpenProjects.front();
            settings->m_OpenProjects.erase( settings->m_OpenProjects.begin() );

            if( wxFileExists( last_pro ) )
            {
                // Try to open the last opened project,
                // if a project name is not given when starting Kicad
                projToLoad = last_pro;
            }
        }

        bool loaded = false;

        // Do not attempt to load a non-existent project file.
        if( !projToLoad.empty() )
        {
            wxFileName fn( projToLoad );

            if( fn.Exists()
                && ( fn.GetExt().CmpNoCase( FILEEXT::ProjectFileExtension ) == 0
                     || fn.GetExt().CmpNoCase( FILEEXT::LegacyProjectFileExtension ) == 0 ) )
            {
                fn.MakeAbsolute();

                if( appType == KICAD_MAIN_FRAME_T )
                    loaded = managerFrame->LoadProject( fn );
            }
        }

        // Do not eagerly load _eeschema.kiface / _pcbnew.kiface on an empty Welcome launch;
        // libraries preload on demand when a project or editor opens.
        (void) loaded;
    }

    startup.Mark( "project" );
    frame->Show( true );
    frame->Raise();
    startup.Mark( "visible" );
    if( managerFrame )
    {
        managerFrame->FinalizeInitialWorkbenchLayout();

        if( !externalPathsToImport.empty() )
        {
            if( LIXTEEN_WORKBENCH_HOST* host = managerFrame->GetLixteenWorkbenchHost() )
            {
                LIXTEEN_WORKBENCH_HOST::ExternalImportRequest extReq;
                extReq.source_paths = std::move( externalPathsToImport );
                extReq.open_editors = false;
                host->ImportExternalDesignBatch( extReq );
            }
        }
    }

    // Warm up Fontconfig on a below-normal priority background worker after the window is visible
    // so opening the first schematic/PCB canvas never stalls on FcInit().
    WarmupFontconfigAsync();

#ifdef KICAD_IPC_API
    m_api_server->SetReadyToReply();
#endif

    return true;
}


int PGM_KICAD::OnPgmRun()
{
    return 0;
}


void PGM_KICAD::OnPgmExit()
{
    LixteenRemoveGlobalThemeEventFilter();
    // Signal all background library preloads to abort before waiting for the thread pool.
    // The design block preload runs on the global thread pool and checks this flag; without
    // setting it here the pool wait below can block for up to 120 seconds.
    m_libraryPreloadAbort.store( true );

    // Abort and wait on any background jobs
    GetKiCadThreadPool().purge();
    GetKiCadThreadPool().wait();

    Kiway.OnKiwayEnd();

#ifdef KICAD_IPC_API
    m_api_server.reset();
#endif

    if( m_settings_manager && m_settings_manager->IsOK() )
    {
        SaveCommonSettings();
        m_settings_manager->Save();
    }

    // Destroy everything in PGM_KICAD,
    // especially wxSingleInstanceCheckerImpl earlier than wxApp and earlier
    // than static destruction would.
    Destroy();
    GetGitBackend()->Shutdown();
    delete GetGitBackend();
    SetGitBackend( nullptr );
}


void PGM_KICAD::MacOpenFile( const wxString& aFileName )
{
#if defined(__WXMAC__)
    if( aFileName.empty() || ( !wxFileExists( aFileName ) && !wxDirExists( aFileName ) ) )
        return;

    KICAD_MANAGER_FRAME* frame = dynamic_cast<KICAD_MANAGER_FRAME*>( App().GetTopWindow() );
    if( !frame || frame->IsBeingDeleted() )
        return;

    wxFileName fn( aFileName );
    fn.MakeAbsolute();
    const bool isKiCadProj =
            !wxDirExists( aFileName )
            && ( fn.GetExt().CmpNoCase( FILEEXT::ProjectFileExtension ) == 0
                 || fn.GetExt().CmpNoCase( FILEEXT::LegacyProjectFileExtension ) == 0 );
    if( isKiCadProj )
    {
        frame->LoadProject( fn );
        return;
    }

    if( LIXTEEN_WORKBENCH_HOST* host = frame->GetLixteenWorkbenchHost() )
    {
        LIXTEEN_WORKBENCH_HOST::ExternalImportRequest extReq;
        extReq.source_paths.emplace_back( fn.GetFullPath().wc_str() );
        extReq.open_editors = false;
        host->ImportExternalDesignBatch( extReq );
    }
#else
    (void) aFileName;
#endif
}


void PGM_KICAD::Destroy()
{
    // unlike a normal destructor, this is designed to be called more
    // than once safely:

    m_bm.End();

    PGM_BASE::Destroy();
}


KIWAY  Kiway( KFCTL_CPP_PROJECT_SUITE );

#ifdef NDEBUG
// Define a custom assertion handler
void CustomAssertHandler(const wxString& file,
                         int line,
                         const wxString& func,
                         const wxString& cond,
                         const wxString& msg)
{
    Pgm().HandleAssert( file, line, func, cond, msg );
}
#endif

/**
 * Not publicly visible because most of the action is in #PGM_KICAD these days.
 */
// wxLogGui flushes in ProcessIdle, even after the last visible frame accepted
// Close(). A modal at that point prevents deferred player destruction and
// leaves files locked. Never change the target while it is being flushed.
class WORKBENCH_GUI_LOG final : public wxLogGui
{
public:
    void Flush() override
    {
        // This flag is only set by doCloseWindow after all vetoes and saves.
        if( !program.m_Quitting )
        {
            wxLogGui::Flush();
            return;
        }

        wxMessageOutputDebug output;
        for( const wxString& line : m_aMessages )
            output.Output( line );

        Clear();
    }
};

struct APP_KICAD : public wxApp
{
    APP_KICAD() : wxApp()
    {
        SetPgm( &program );

        // Init the environment each platform wants
        KIPLATFORM::ENV::Init();
    }


    bool OnInit()           override
    {
#ifdef NDEBUG
        // These checks generate extra assert noise
        wxSizerFlags::DisableConsistencyChecks();
        wxDISABLE_DEBUG_SUPPORT();
        wxSetAssertHandler( CustomAssertHandler );
#endif

        // Perform platform-specific init tasks
        if( !KIPLATFORM::APP::Init() )
            return false;

#ifndef DEBUG
        // Enable logging traces to the console in release build.
        // This is usually disabled, but it can be useful for users to run to help
        // debug issues and other problems.
        if( wxGetEnv( wxS( "KICAD_ENABLE_WXTRACE" ), nullptr ) )
        {
            wxLog::EnableLogging( true );
            wxLog::SetLogLevel( wxLOG_Trace );
        }
#endif

        // Preserve any caller-supplied console or file logger.
        if( dynamic_cast<wxLogGui*>( wxLog::GetActiveTarget() ) )
            delete wxLog::SetActiveTarget( new WORKBENCH_GUI_LOG );

        if( !program.OnPgmInit() )
        {
            program.OnPgmExit();
            return false;
        }

        return true;
    }

    int OnExit() override
    {
        // Drain wxPendingDelete (frames deferred via Destroy()) before tearing down
        // PGM_BASE singletons. On macOS the dock-quit path leaves frames in this
        // queue at OnExit() time, and their canvas destructors call into
        // Pgm().GetGLContextManager(). Running OnPgmExit() first would null that
        // pointer out from under them. See https://gitlab.com/kicad/code/kicad/-/issues/23373
        int ret = wxApp::OnExit();

        // Avoid wxLog crashing when used in destructors invoked from OnPgmExit().
        wxLog::EnableLogging( false );

        program.OnPgmExit();
        return ret;
    }


    int OnRun() override
    {
        try
        {
            return wxApp::OnRun();
        }
        catch(...)
        {
            Pgm().HandleException( std::current_exception() );
        }

        return -1;
    }


    void OnUnhandledException() override
    {
        Pgm().HandleException( std::current_exception(), true );
    }


    int FilterEvent( wxEvent& aEvent ) override
    {
        if( aEvent.GetEventType() == wxEVT_SHOW )
        {
            wxShowEvent& event = static_cast<wxShowEvent&>( aEvent );
            wxDialog*    dialog = dynamic_cast<wxDialog*>( event.GetEventObject() );

            std::vector<void*>& dlgs = Pgm().m_ModalDialogs;

            if( dialog )
            {
                if( event.IsShown() && dialog->IsModal() )
                {
                    dlgs.push_back( dialog );
                }
                // Under GTK, sometimes the modal flag is cleared before hiding
                else if( !event.IsShown() && !dlgs.empty() )
                {
                    // If we close the expected dialog, remove it from our stack
                    if( dlgs.back() == dialog )
                        dlgs.pop_back();
                    // If an out-of-order, remove all dialogs added after the closed one
                    else if( auto it = std::find( dlgs.begin(), dlgs.end(), dialog ) ; it != dlgs.end() )
                        dlgs.erase( it, dlgs.end() );
                }
            }
        }

        return Event_Skip;
    }

    /**
     * Catch stray C++ exceptions thrown inside wxWidgets event handlers in BOTH Release and
     * Debug builds so transient UI / JSON / filesystem errors are logged instead of killing
     * the main event loop and triggering Windows Application Restart.
     */
    bool OnExceptionInMainLoop() override
    {
        try
        {
            throw;
        }
        catch(...)
        {
            Pgm().HandleException( std::current_exception(), true );
        }

        return true;    // Keep event loop alive instead of terminating the process
    }

#if defined( DEBUG )
    /**
     * Process any unhandled events at the application level.
     */
    bool ProcessEvent( wxEvent& aEvent ) override
    {
        if( aEvent.GetEventType() == wxEVT_CHAR || aEvent.GetEventType() == wxEVT_CHAR_HOOK )
        {
            wxKeyEvent* keyEvent = static_cast<wxKeyEvent*>( &aEvent );

            if( keyEvent )
            {
                wxLogTrace( kicadTraceKeyEvent, "APP_KICAD::ProcessEvent %s", dump( *keyEvent ) );
            }
        }

        aEvent.Skip();
        return false;
    }
#endif

    /**
     * Set MacOS file associations.
     *
     * @see http://wiki.wxwidgets.org/WxMac-specific_topics
     */
#if defined( __WXMAC__ )
    void MacOpenFile( const wxString& aFileName ) override
    {
        Pgm().MacOpenFile( aFileName );
    }
#endif
};

IMPLEMENT_APP( APP_KICAD )


// The C++ project manager supports one open PROJECT, so Prj() calls within
// this link image need this function.
PROJECT& Prj()
{
    return Kiway.Prj();
}

