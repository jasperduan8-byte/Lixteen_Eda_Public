#include "sch_mail_shared.h"
#include <sch_edit_frame.h>
#include <wx/tokenzr.h>
#include <chrono>
#include <fmt.h>
#include <kiface_base.h>
#include <kiway.h>
#include <kiway_mail.h>
#include <eda_dde.h>
#include <connection_graph.h>
#include <sch_sheet.h>
#include <sch_symbol.h>
#include <sch_reference_list.h>
#include <string_utils.h>
#include <netlist_exporters/netlist_exporter_kicad.h>
#include <project/project_file.h>
#include <project/net_settings.h>
#include <project_sch.h>
#include <richio.h>
#include <tools/sch_actions.h>
#include <tools/sch_editor_control.h>
#include <tool/tool_event.h>
#include <view/view_controls.h>
#include <sch_junction.h>
#include <sch_label.h>
#include <sch_text.h>
#include <sch_textbox.h>
#include <sch_line.h>
#include <advanced_config.h>

#include <pgm_base.h>
#include <libraries/symbol_library_adapter.h>
#include <widgets/sch_design_block_pane.h>
#include <widgets/kistatusbar.h>
#include <wx/filefn.h>
#include <wx/log.h>
#include <trace_helpers.h>
#include <base_units.h>
#include <class_draw_panel_gal.h>
#include <progress_reporter.h>
#include <sch_marker.h>
#include <sch_screen.h>
#include <sch_plotter.h>
#include <erc/erc.h>
#include <erc/erc_item.h>
#include <erc/erc_settings.h>
#include <tools/sch_selection_tool.h>
#include <sch_draw_panel.h>
#include <sch_view.h>
#include <sch_no_connect.h>
#include <sch_pin.h>
#include <sch_sheet_pin.h>
#include <sch_commit.h>
#include <preview_items/ruler_item.h>
#include <wx/bitmap.h>
#include <wx/dcmemory.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <lixteen/agent/agent_core.h>
#include <lixteen/agent/sch_synthesis.h>
#include <lixteen/cad/efficiency_ops.h>
#include <lixteen/sch/sch_titleblock_engine.h>
#include <lixteen/ai/design_evidence.h>
#include <lixteen/kicad_wb_gal_beacon.h>
#include <lixteen/contracts/cross_probe_contract.h>
#include <lixteen/library/parts_database.h>
#include <lixteen/pcb/component_dnp_policy.h>
#include <lixteen/workbench/messages_model.h>

#include <eeschema_settings.h>
#include <font/font.h>
#include <gal/color4d.h>
#include <gal/graphics_abstraction_layer.h>
#include <lib_symbol.h>
#include <sch_painter.h>
#include <sch_shape.h>
#include <settings/color_settings.h>
#include <settings/settings_manager.h>
#include <sch_io/sch_io_mgr.h>
#include <symb_transforms_utils.h>
#include <dialog_shim.h>
#include <kiplatform/ui.h>
#include <lixteen_theme_bridge.h>
#include <tool/action_menu.h>
#include <tool/tool_menu.h>
#include <widgets/search_handlers.h>
#include <json_common.h>
#include <dialogs/panel_setup_severities.h>
#include "../dialogs/dialog_schematic_setup.h"
#include <wx/timer.h>
#include <cmath>
#include <filesystem>
#include <unordered_map>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

using namespace lixteen::sch_mail;

namespace
{

std::string NormalizeSchFieldKeySimple( const std::string& aRaw )
{
    std::string out;
    out.reserve( aRaw.size() );
    for( unsigned char ch : aRaw )
    {
        if( ch == ' ' || ch == '_' || ch == '-' || ch == '#' )
            continue;
        out.push_back( static_cast<char>( std::tolower( ch ) ) );
    }
    return out;
}

bool IsSchLcscFieldKey( const std::string& aKey )
{
    return aKey == "lcsc" || aKey == "lcscpart" || aKey == "jlc" || aKey == "jlcpart"
           || aKey == "supplierpart" || aKey == "立创编号" || aKey == "立创商城编号";
}

bool IsSchMpnFieldKey( const std::string& aKey )
{
    return aKey == "mpn" || aKey == "manufacturerpartnumber" || aKey == "manufacturerpart"
           || aKey == "partnumber" || aKey == "mfrpart" || aKey == "mfrpn"
           || aKey == "厂家料号" || aKey == "料号" || aKey == "型号";
}

bool IsSchMfrFieldKey( const std::string& aKey )
{
    return aKey == "manufacturer" || aKey == "mfr" || aKey == "mfg" || aKey == "vendor"
           || aKey == "brand" || aKey == "制造商" || aKey == "厂商" || aKey == "厂家" || aKey == "品牌";
}

bool IsSchSpecsFieldKey( const std::string& aKey )
{
    return aKey == "specs" || aKey == "specification" || aKey == "规格" || aKey == "参数";
}

bool IsSchPartIdFieldKey( const std::string& aKey )
{
    return aKey == "partid" || aKey == "lixteenpartid";
}

bool IsSchVoltageFieldKey( const std::string& aKey )
{
    return aKey == "voltage" || aKey == "ratedvoltage" || aKey == "耐压"
           || aKey == "额定电压" || aKey == "工作电压";
}

bool IsSchToleranceFieldKey( const std::string& aKey )
{
    return aKey == "tolerance" || aKey == "dielectric" || aKey == "精度"
           || aKey == "材质" || aKey == "精度/材质";
}

void ReconcileSchSymbolSkuFieldsOnParamChange( SCH_SYMBOL* aSym, const SCH_SHEET_PATH* aSheet )
{
    if( !aSym || aSym->IsPower() )
        return;

    auto wxToUtf8 = []( const wxString& s ) -> std::string
    {
        const wxScopedCharBuffer u = s.ToUTF8();
        return u ? std::string( u.data(), u.length() ) : std::string();
    };

    lixteen::library::PartsDatabase::SkuReconcileInput in;
    if( aSheet )
        in.ref_prefix = wxToUtf8( aSym->GetRef( aSheet, false ) );
    if( in.ref_prefix.empty() )
        in.ref_prefix = wxToUtf8( aSym->GetLibId().Format() );

    if( const SCH_FIELD* vf = aSym->GetField( FIELD_T::VALUE ) )
        in.new_value = wxToUtf8( vf->GetText() );
    if( const SCH_FIELD* ff = aSym->GetField( FIELD_T::FOOTPRINT ) )
        in.new_footprint = wxToUtf8( ff->GetText() );

    std::vector<std::size_t> lcscIndices;
    std::vector<std::size_t> mpnIndices;
    std::vector<std::size_t> mfrIndices;
    std::vector<std::size_t> specsIndices;
    std::vector<std::size_t> partIdIndices;

    auto& fieldsVec = aSym->GetFields();
    for( std::size_t fi = 0; fi < fieldsVec.size(); ++fi )
    {
        SCH_FIELD& fld = fieldsVec[fi];
        if( fld.GetId() != FIELD_T::USER )
            continue;
        const std::string key = NormalizeSchFieldKeySimple( wxToUtf8( fld.GetName() ) );
        const std::string val = wxToUtf8( fld.GetText() );
        if( IsSchLcscFieldKey( key ) )
        {
            lcscIndices.push_back( fi );
            if( in.current_lcsc.empty() && !val.empty() )
                in.current_lcsc = val;
        }
        else if( IsSchMpnFieldKey( key ) )
        {
            mpnIndices.push_back( fi );
            if( in.current_mpn.empty() && !val.empty() )
                in.current_mpn = val;
        }
        else if( IsSchMfrFieldKey( key ) )
        {
            mfrIndices.push_back( fi );
        }
        else if( IsSchSpecsFieldKey( key ) )
        {
            specsIndices.push_back( fi );
        }
        else if( IsSchPartIdFieldKey( key ) )
        {
            partIdIndices.push_back( fi );
        }
        else if( IsSchVoltageFieldKey( key ) )
        {
            if( in.current_voltage.empty() && !val.empty() )
                in.current_voltage = val;
        }
        else if( IsSchToleranceFieldKey( key ) )
        {
            if( in.current_tolerance.empty() && !val.empty() )
                in.current_tolerance = val;
        }
    }

    const auto rec = lixteen::library::PartsDatabase::ActiveOrBuiltinInstance()
                         .ReconcileComponentSkuOnParamChange( in );

    auto setOrAddHiddenField = [&]( const std::vector<std::size_t>& aIndices,
                                    const char*                     aCanonicalName,
                                    const std::string&              aNewVal )
    {
        auto& curFields = aSym->GetFields();
        if( !aIndices.empty() )
        {
            curFields[aIndices[0]].SetText( wxString::FromUTF8( aNewVal ) );
            for( std::size_t idx = 1; idx < aIndices.size(); ++idx )
                curFields[aIndices[idx]].SetText( wxEmptyString );
        }
        else if( !aNewVal.empty() )
        {
            SCH_FIELD nf( aSym, FIELD_T::USER, wxString::FromUTF8( aCanonicalName ) );
            nf.SetText( wxString::FromUTF8( aNewVal ) );
            nf.SetVisible( false );
            aSym->AddField( nf );
        }
    };

    if( rec.action == lixteen::library::PartsDatabase::SkuReconcileAction::AutoUpdatedSku )
    {
        setOrAddHiddenField( lcscIndices, "LCSC", rec.lcsc );
        setOrAddHiddenField( mpnIndices, "MPN", rec.mpn );
        setOrAddHiddenField( mfrIndices, "Manufacturer", rec.manufacturer );
        setOrAddHiddenField( specsIndices, "Specs", rec.specs );
        setOrAddHiddenField( partIdIndices, "PartID", rec.part_id );
    }
    else if( rec.action == lixteen::library::PartsDatabase::SkuReconcileAction::ClearStaleSku )
    {
        auto& curFields = aSym->GetFields();
        for( std::size_t fi : lcscIndices )   curFields[fi].SetText( wxEmptyString );
        for( std::size_t fi : mpnIndices )    curFields[fi].SetText( wxEmptyString );
        for( std::size_t fi : mfrIndices )    curFields[fi].SetText( wxEmptyString );
        for( std::size_t fi : specsIndices )  curFields[fi].SetText( wxEmptyString );
        for( std::size_t fi : partIdIndices ) curFields[fi].SetText( wxEmptyString );
    }
}

}  // namespace

void SCH_EDIT_FRAME::lixteenHandleSchInspectorToolbarMail( std::string& payload, bool& aHandled )
{
    auto toUtf8 = []( const wxString& s ) -> std::string
    {
        const wxScopedCharBuffer u = s.ToUTF8();
        return u ? std::string( u.data(), u.length() ) : std::string();
    };
    auto color4dToHex = []( const COLOR4D& c ) -> std::string
    {
        if( c == COLOR4D::UNSPECIFIED || c.a <= 0.001 )
            return std::string();
        const int r = std::clamp( static_cast<int>( std::lround( c.r * 255.0 ) ), 0, 255 );
        const int g = std::clamp( static_cast<int>( std::lround( c.g * 255.0 ) ), 0, 255 );
        const int b = std::clamp( static_cast<int>( std::lround( c.b * 255.0 ) ), 0, 255 );
        char buf[16]{};
        std::snprintf( buf, sizeof( buf ), "#%02X%02X%02X", r, g, b );
        return std::string( buf );
    };
    auto hexToColor4d = []( const std::string& hex, COLOR4D& out ) -> bool
    {
        if( hex.size() == 7 && hex[0] == '#' )
        {
            unsigned int rgb = 0;
            if( std::sscanf( hex.c_str() + 1, "%x", &rgb ) == 1 )
            {
                out = COLOR4D( ( ( rgb >> 16 ) & 0xFF ) / 255.0,
                               ( ( rgb >> 8 ) & 0xFF ) / 255.0,
                               ( rgb & 0xFF ) / 255.0, 1.0 );
                return true;
            }
        }
        return false;
    };
    do
    {
        if( payload.rfind( "LIXTEEN_SET_SCH_PAGE_PROTECT:", 0 ) == 0 )
        {
            aHandled = true;
            const bool en = ( payload.substr( 29 ) != "0" );
            SetPageProtectionEnabled( en );
            EmitLixteenSchLinkContext( this );
            payload = "ok";
            break;
        }

        if( payload.rfind( "LIXTEEN_SYNC_THEME:", 0 ) == 0
            || payload == "LIXTEEN_SYNC_PREFS" )
        {
            aHandled = true;
            if( SCH_DRAW_PANEL* canvas = GetCanvas() )
            {
                if( KIGFX::VIEW_CONTROLS* vc = canvas->GetViewControls() )
                    vc->LoadSettings();

                COLOR_SETTINGS* cs = GetColorSettings( true );

                if( KIGFX::SCH_VIEW* view = canvas->GetView() )
                {
                    if( KIGFX::PAINTER* painter = view->GetPainter() )
                    {
                        if( KIGFX::RENDER_SETTINGS* rs = painter->GetSettings() )
                        {
                            rs->LoadColors( cs );
                            rs->SetDefaultFont( KIFONT::FONT::GetPreferredDefaultFontName() );
                        }
                    }

                    if( EESCHEMA_SETTINGS* cfg = eeconfig() )
                    {
                        cfg->m_Appearance.default_font = KIFONT::FONT::GetPreferredDefaultFontName();
                        Pgm().GetSettingsManager().Save( cfg );
                    }

                    if( KIGFX::GAL* gal = canvas->GetGAL() )
                    {
                        if( cs )
                        {
                            gal->SetClearColor( cs->GetColor( LAYER_SCHEMATIC_BACKGROUND ) );
                            gal->SetGridColor( cs->GetColor( LAYER_SCHEMATIC_GRID ) );
                            gal->SetAxesColor( cs->GetColor( LAYER_SCHEMATIC_GRID_AXES ) );
                            gal->SetCursorColor( cs->GetColor( LAYER_SCHEMATIC_CURSOR ) );
                        }
                    }

                    view->UpdateAllLayersColor();

                    if( payload == "LIXTEEN_SYNC_PREFS" )
                    {
                        if( SCH_SCREEN* screen = GetScreen() )
                        {
                            for( SCH_ITEM* item : screen->Items() )
                            {
                                if( !item )
                                    continue;
                                item->ClearCaches();
                                if( item->Type() == SCH_SYMBOL_T )
                                {
                                    for( SCH_FIELD& f : static_cast<SCH_SYMBOL*>( item )->GetFields() )
                                        f.ClearCaches();
                                }
                                else if( item->Type() == SCH_SHEET_T )
                                {
                                    for( SCH_FIELD& f : static_cast<SCH_SHEET*>( item )->GetFields() )
                                        f.ClearCaches();
                                }
                            }
                        }
                        view->UpdateAllItems( KIGFX::ALL );
                        view->RecacheAllItems();
                    }
                    else
                    {
                        view->UpdateAllLayersColor();
                        view->UpdateAllItems( KIGFX::COLOR );
                    }

                    view->MarkDirty();
                }
                canvas->Refresh();
            }
            payload = R"({"ok":true})";
            break;
        }

        if( payload.rfind( "LIXTEEN_OPEN_SCH_SETUP:", 0 ) == 0 )
        {
            aHandled = true;
            const wxString initPage = wxString::FromUTF8( payload.substr( 23 ) );
            ShowSchematicSetupDialog( initPage );
            payload = R"({"ok":true})";
            break;
        }

        if( payload == "LIXTEEN_GET_TITLEBLOCK_SHARED" )
        {
            aHandled = true;
            nlohmann::json reply = { { "ok", false } };
            if( SCH_SCREEN* scr = m_schematic ? m_schematic->RootScreen() : GetScreen() )
            {
                const TITLE_BLOCK& tb   = scr->GetTitleBlock();
                const auto         defs = lixteen::sch::GetActiveTitleBlockDefaults();

                lixteen::sch::TitleBlockFields raw;
                raw.sheetTitle  = toUtf8( tb.GetTitle() );
                raw.company     = toUtf8( tb.GetCompany() );
                raw.revision    = toUtf8( tb.GetRevision() );
                raw.date        = toUtf8( tb.GetDate() );
                raw.author      = toUtf8( tb.GetComment( 0 ) );
                raw.projectName = toUtf8( tb.GetComment( 1 ) );
                raw.reviewer    = toUtf8( tb.GetComment( 2 ) );
                raw.notes       = toUtf8( tb.GetComment( 3 ) );

                lixteen::sch::TitleBlockAutoContext ctx;
                ctx.projectName        = toUtf8( Prj().GetProjectName() );
                ctx.sheetName          = toUtf8( GetScreenDesc() );
                ctx.fileNameStem       = toUtf8( wxFileName( scr->GetFileName() ).GetName() );
                ctx.osUserName         = lixteen::sch::DetectSystemUserName();
                ctx.gitUserName        = lixteen::sch::DetectGitUserName();
                ctx.rememberedCompany  = defs.company;
                ctx.rememberedAuthor   = defs.author;
                ctx.rememberedReviewer = defs.reviewer;
                ctx.rememberedNotes    = defs.notes;
                ctx.defaultDateMode    = defs.defaultDateMode;
                const auto res = lixteen::sch::ResolveTitleBlockFields( raw, ctx );

                reply = {
                    { "ok", true },
                    { "project_name", res.effective.projectName },
                    { "company", res.effective.company },
                    { "rev", res.effective.revision },
                    { "author", res.effective.author },
                    { "reviewer", res.effective.reviewer },
                    { "notes", res.effective.notes },
                    { "date", res.effective.date },
                };
            }
            payload = reply.dump();
            break;
        }

        if( payload == "LIXTEEN_CLEAR_SCH_ERC" )
        {
            aHandled = true;
            if( m_schematic )
            {
                if( SCH_SCREEN* screen = GetScreen(); screen && GetCanvas() && GetCanvas()->GetView() )
                {
                    for( SCH_ITEM* marker : screen->Items().OfType( SCH_MARKER_T ) )
                    {
                        auto* erc = static_cast<SCH_MARKER*>( marker );
                        if( erc->GetMarkerType() == MARKER_BASE::MARKER_ERC && !erc->IsExcluded() )
                            GetCanvas()->GetView()->Remove( marker );
                    }
                }
                SCH_SCREENS screens( m_schematic->Root() );
                // These are ephemeral ERC results. Do not mark the drawing edited.
                screens.DeleteAllMarkers( MARKER_BASE::MARKER_ERC, false );
                if( GetCanvas() )
                    GetCanvas()->Refresh();
            }
            payload = "OK";
            break;
        }

        if( payload == "LIXTEEN_GET_TOOLBAR_STATE" )
        {
            aHandled = true;
            const LIXTEEN_MEASURE_RUNTIME& mrt = LixteenGetMeasureRuntime();
            const bool measureActive = mrt.active && ( mrt.editor == "schematic" );
            const bool fullCross =
                ( GetGalDisplayOptions().m_crossHairMode != KIGFX::CROSS_HAIR_MODE::SMALL_CROSS );
            const std::string curTool = CurrentToolName();

            nlohmann::json reply = {
                { "ok", true },
                { "editor", "schematic" },
                { "current_tool", curTool },
                { "measure_active", measureActive },
                { "full_crosshair", fullCross },
                { "crosshair_mode", static_cast<int>( GetGalDisplayOptions().m_crossHairMode ) },
                { "page_protect", IsPageProtectionEnabled() },
            };
            payload = reply.dump();
            break;
        }

        if( payload == "LIXTEEN_GET_INSPECTOR_STATE" )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer u = s.ToUTF8();
                return u ? std::string( u.data(), u.length() ) : std::string();
            };

            const LIXTEEN_MEASURE_RUNTIME& mrt = LixteenGetMeasureRuntime();
            const bool measureActive = mrt.active && ( mrt.editor == "schematic" );

            nlohmann::json reply = {
                { "ok", true },
                { "editor", "schematic" },
                { "is_single_component", false },
                { "is_single_field", false },
                { "is_single_sch_text", false },
                { "is_single_dimension", false },
                { "measure_active", measureActive },
                { "selection_count", 0 },
                { "unit_system", EDA_UNIT_UTILS::IsImperialUnit( GetUserUnits() ) ? "mil" : "mm" },
            };

            if( SCH_SCREEN* scr = GetScreen() )
            {
                const PAGE_INFO&   pi = scr->GetPageSettings();
                const TITLE_BLOCK& tb = scr->GetTitleBlock();
                const bool         pageProtect = IsPageProtectionEnabled();
                const size_t       itemCount   = scr->Items().size();
                const auto         nowTp       = std::chrono::steady_clock::now();

                struct SchPageMetricsCache
                {
                    const SCH_SCREEN* scr          = nullptr;
                    int               pageW        = -1;
                    int               pageH        = -1;
                    bool              portrait     = false;
                    bool              pageProtect  = false;
                    size_t            itemCount    = 0;
                    BOX2I             contentBox;
                    int               outsideCount = 0;
                    std::chrono::steady_clock::time_point updatedAt{};
                    bool              valid        = false;
                };
                static SchPageMetricsCache s_pageCache;

                const bool cacheFresh = s_pageCache.valid
                                        && s_pageCache.scr == scr
                                        && s_pageCache.pageW == pi.GetWidthMils()
                                        && s_pageCache.pageH == pi.GetHeightMils()
                                        && s_pageCache.portrait == pi.IsPortrait()
                                        && s_pageCache.pageProtect == pageProtect
                                        && s_pageCache.itemCount == itemCount
                                        && std::chrono::duration_cast<std::chrono::milliseconds>(
                                                   nowTp - s_pageCache.updatedAt )
                                                           .count()
                                                   < 1500;

                if( !cacheFresh )
                {
                    s_pageCache.scr          = scr;
                    s_pageCache.pageW        = pi.GetWidthMils();
                    s_pageCache.pageH        = pi.GetHeightMils();
                    s_pageCache.portrait     = pi.IsPortrait();
                    s_pageCache.pageProtect  = pageProtect;
                    s_pageCache.itemCount    = itemCount;
                    s_pageCache.contentBox   = GetDocumentExtents( false );
                    s_pageCache.outsideCount = CountItemsOutsidePage();
                    s_pageCache.updatedAt    = nowTp;
                    s_pageCache.valid        = true;
                }

                const BOX2I& contentBox = s_pageCache.contentBox;
                const auto   tbDefs     = lixteen::sch::GetActiveTitleBlockDefaults();
                const auto   tbMetrics  = lixteen::sch::ComputeTitleBlockLayoutMetrics(
                        pi.GetWidthMM(), pi.GetHeightMM(), tbDefs.config );

                static const std::string s_osUser  = lixteen::sch::DetectSystemUserName();
                static const std::string s_gitUser = lixteen::sch::DetectGitUserName();

                lixteen::sch::TitleBlockFields rawTb;
                rawTb.sheetTitle  = toUtf8( tb.GetTitle() );
                rawTb.company     = toUtf8( tb.GetCompany() );
                rawTb.revision    = toUtf8( tb.GetRevision() );
                rawTb.date        = toUtf8( tb.GetDate() );
                rawTb.author      = toUtf8( tb.GetComment( 0 ) );
                rawTb.projectName = toUtf8( tb.GetComment( 1 ) );
                rawTb.reviewer    = toUtf8( tb.GetComment( 2 ) );
                rawTb.notes       = toUtf8( tb.GetComment( 3 ) );

                lixteen::sch::TitleBlockAutoContext tbCtx;
                tbCtx.projectName        = toUtf8( Prj().GetProjectName() );
                tbCtx.sheetName          = toUtf8( GetScreenDesc() );
                tbCtx.fileNameStem       = toUtf8( wxFileName( scr->GetFileName() ).GetName() );
                tbCtx.osUserName         = s_osUser;
                tbCtx.gitUserName        = s_gitUser;
                tbCtx.rememberedCompany  = tbDefs.company;
                tbCtx.rememberedAuthor   = tbDefs.author;
                tbCtx.rememberedReviewer = tbDefs.reviewer;
                tbCtx.rememberedNotes    = tbDefs.notes;
                tbCtx.defaultDateMode    = tbDefs.defaultDateMode;

                const auto resTb = lixteen::sch::ResolveTitleBlockFields( rawTb, tbCtx );
                std::string dateDisplay = resTb.effective.date;
                if( resTb.effective.dateMode == lixteen::sch::TitleBlockDateMode::AutoDate )
                    dateDisplay = lixteen::sch::FormatCurrentLocalDateIso();
                else if( resTb.effective.dateMode == lixteen::sch::TitleBlockDateMode::AutoDateTime )
                    dateDisplay = lixteen::sch::FormatCurrentLocalDateTime();

                reply["page"] = {
                    { "type", toUtf8( pi.GetTypeAsString() ) },
                    { "is_custom", pi.IsCustom() },
                    { "portrait", pi.IsPortrait() },
                    { "width_mm", pi.GetWidthMM() },
                    { "height_mm", pi.GetHeightMM() },
                    { "page_protect", pageProtect },
                    { "outside_count", s_pageCache.outsideCount },
                    { "content_w_mm", schIUScale.IUTomm( contentBox.GetWidth() ) },
                    { "content_h_mm", schIUScale.IUTomm( contentBox.GetHeight() ) },
                    { "page_number", toUtf8( scr->GetPageNumber() ) },
                    { "page_count", std::max( 1, scr->GetPageCount() ) },
                    { "sheet_name", tbCtx.sheetName },
                    { "file_name", toUtf8( wxFileName( scr->GetFileName() ).GetFullName() ) },
                    { "title", resTb.effective.sheetTitle },
                    { "title_auto", resTb.sheetTitleAuto },
                    { "project_name", resTb.effective.projectName },
                    { "project_name_auto", resTb.projectNameAuto },
                    { "company", resTb.effective.company },
                    { "company_auto", resTb.companyAuto },
                    { "rev", resTb.effective.revision },
                    { "rev_auto", resTb.revisionAuto },
                    { "author", resTb.effective.author },
                    { "author_auto", resTb.authorAuto },
                    { "reviewer", resTb.effective.reviewer },
                    { "reviewer_auto", resTb.reviewerAuto },
                    { "date", dateDisplay },
                    { "date_mode", lixteen::sch::TitleBlockDateModeToString( resTb.effective.dateMode ) },
                    { "date_auto", resTb.dateAuto },
                    { "notes", resTb.effective.notes },
                    { "notes_auto", resTb.notesAuto },
                    { "tb_style", lixteen::sch::TitleBlockStyleToString( tbDefs.config.style ) },
                    { "tb_lang", lixteen::sch::TitleBlockLangToString( tbDefs.config.lang ) },
                    { "tb_zones", tbDefs.config.showZones },
                    { "tb_auto_scale", tbDefs.config.autoScale },
                    { "tb_user_scale", tbDefs.config.userScale },
                    { "tb_width_mm", tbMetrics.tbWidthMm },
                    { "tb_height_mm", tbMetrics.tbHeightMm },
                    { "has_custom_wks", !BASE_SCREEN::m_DrawingSheetFileName.IsEmpty() },
                };
            }

            if( measureActive )
            {
                nlohmann::json histArr = nlohmann::json::array();
                for( auto it = mrt.history.rbegin(); it != mrt.history.rend(); ++it )
                {
                    histArr.push_back( {
                        { "dist_mm", it->distMm },
                        { "dx_mm", it->dxMm },
                        { "dy_mm", it->dyMm },
                        { "angle_deg", it->angleDeg },
                        { "start_snap", it->startSnapLabel },
                        { "end_snap", it->endSnapLabel },
                    } );
                }
                reply["measure"] = {
                    { "version", mrt.version },
                    { "measuring", mrt.measuring },
                    { "has_value", mrt.hasValue },
                    { "dist_mm", mrt.current.distMm },
                    { "dx_mm", mrt.current.dxMm },
                    { "dy_mm", mrt.current.dyMm },
                    { "angle_deg", mrt.current.angleDeg },
                    { "x1_mm", mrt.current.x1Mm },
                    { "y1_mm", mrt.current.y1Mm },
                    { "x2_mm", mrt.current.x2Mm },
                    { "y2_mm", mrt.current.y2Mm },
                    { "start_snap", mrt.current.startSnapLabel },
                    { "end_snap", mrt.current.endSnapLabel },
                    { "hover_snapped", mrt.hoverSnapped },
                    { "hover_label", mrt.hoverSnapLabel },
                    { "hover_kind", mrt.hoverSnapKind },
                    { "snap", {
                        { "pad_center", mrt.snap.padCenter },
                        { "via_center", mrt.snap.viaCenter },
                        { "fp_center", mrt.snap.fpCenter },
                        { "vertex", mrt.snap.vertex },
                        { "midpoint", mrt.snap.midpoint },
                        { "arc_center", mrt.snap.arcCenter },
                        { "grid", mrt.snap.grid },
                        { "keep_history", mrt.snap.keepHistory },
                    } },
                    { "history", std::move( histArr ) },
                };
            }

            if( !measureActive )
            if( SCH_SELECTION_TOOL* selTool =
                        m_toolManager ? m_toolManager->GetTool<SCH_SELECTION_TOOL>() : nullptr )
            {
                const SCH_SELECTION&  sel      = selTool->GetSelection();
                const SCH_SHEET_PATH& curSheet = GetCurrentSheet();
                reply["selection_count"]       = static_cast<int>( sel.Size() );

                auto emitSingleField = [&]( const SCH_FIELD* fld, const SCH_SYMBOL* parentSym )
                {
                    if( !fld )
                        return;

                    std::string fieldIdTag = "USER";
                    switch( fld->GetId() )
                    {
                    case FIELD_T::REFERENCE:   fieldIdTag = "REFERENCE";   break;
                    case FIELD_T::VALUE:       fieldIdTag = "VALUE";       break;
                    case FIELD_T::FOOTPRINT:   fieldIdTag = "FOOTPRINT";   break;
                    case FIELD_T::DATASHEET:   fieldIdTag = "DATASHEET";   break;
                    case FIELD_T::DESCRIPTION: fieldIdTag = "DESCRIPTION"; break;
                    default:                   fieldIdTag = "USER";        break;
                    }

                    const VECTOR2I fpos = fld->GetPosition();
                    int frot = ( ( static_cast<int>( std::lround( fld->GetTextAngle().AsDegrees() ) ) % 360 ) + 360 ) % 360;
                    if( frot >= 45 && frot < 135 ) frot = 90;
                    else if( frot >= 135 && frot < 225 ) frot = 180;
                    else if( frot >= 225 && frot < 315 ) frot = 270;
                    else frot = 0;

                    int hJust = 0;
                    switch( fld->GetEffectiveHorizJustify() )
                    {
                    case GR_TEXT_H_ALIGN_LEFT:  hJust = -1; break;
                    case GR_TEXT_H_ALIGN_RIGHT: hJust = 1;  break;
                    default:                    hJust = 0;  break;
                    }
                    int vJust = 0;
                    switch( fld->GetEffectiveVertJustify() )
                    {
                    case GR_TEXT_V_ALIGN_TOP:    vJust = -1; break;
                    case GR_TEXT_V_ALIGN_BOTTOM: vJust = 1;  break;
                    default:                     vJust = 0;  break;
                    }

                    std::string fieldText = toUtf8( fld->GetText() );
                    if( parentSym && fld->GetId() == FIELD_T::REFERENCE )
                        fieldText = toUtf8( parentSym->GetRef( &curSheet, false ) );

                    const COLOR_SETTINGS* cs = GetColorSettings();
                    const std::string defFieldHex =
                            cs ? color4dToHex( cs->GetColor( LAYER_FIELDS ) ) : std::string( "#0F3D7A" );
                    const std::string fldFont =
                            fld->GetFont() ? toUtf8( fld->GetFont()->GetName() ) : std::string();

                    reply["is_single_field"] = true;
                    reply["uuid"]            = toUtf8( fld->m_Uuid.AsString() );
                    reply["field"]           = {
                        { "uuid", toUtf8( fld->m_Uuid.AsString() ) },
                        { "field_id", fieldIdTag },
                        { "field_name", toUtf8( fld->GetCanonicalName() ) },
                        { "display_name", toUtf8( fld->GetName( true ) ) },
                        { "text", fieldText },
                        { "x_mm", schIUScale.IUTomm( fpos.x ) },
                        { "y_mm", schIUScale.IUTomm( fpos.y ) },
                        { "rotation_deg", frot },
                        { "visible", fld->IsVisible() },
                        { "show_name", fld->IsNameShown() },
                        { "autoposition", fld->CanAutoplace() },
                        { "font", fldFont },
                        { "font_size_mm", schIUScale.IUTomm( fld->GetSchTextSize() ) },
                        { "color_hex", color4dToHex( fld->GetTextColor() ) },
                        { "effective_default_color_hex", defFieldHex.empty() ? std::string( "#0F3D7A" ) : defFieldHex },
                        { "bold", fld->IsBold() },
                        { "italic", fld->IsItalic() },
                        { "h_justify", hJust },
                        { "v_justify", vJust },
                        { "parent_uuid", parentSym ? toUtf8( parentSym->m_Uuid.AsString() ) : std::string() },
                        { "parent_ref", parentSym ? toUtf8( parentSym->GetRef( &curSheet, true ) ) : std::string() },
                        { "parent_lib_id", parentSym ? toUtf8( parentSym->GetLibId().Format() ) : std::string() },
                        { "parent_value", parentSym ? toUtf8( parentSym->GetValue( true, &curSheet, false ) ) : std::string() },
                        { "parent_footprint", parentSym ? toUtf8( parentSym->GetFootprintFieldText( true, &curSheet, false ) ) : std::string() },
                        { "is_power_parent", parentSym ? parentSym->IsPower() : false },
                    };
                };

                // AD-style single field selection (e.g. clicking "22uF/10V" or "C11" directly on schematic)
                if( sel.Size() == 1 && sel.Front() && sel.Front()->Type() == SCH_FIELD_T )
                {
                    const SCH_FIELD* fld = static_cast<const SCH_FIELD*>( sel.Front() );
                    const SCH_SYMBOL* parentSym =
                            ( fld->GetParent() && fld->GetParent()->Type() == SCH_SYMBOL_T )
                                    ? static_cast<const SCH_SYMBOL*>( fld->GetParent() )
                                    : nullptr;
                    emitSingleField( fld, parentSym );
                }
                else if( sel.Size() == 1 && sel.Front() )
                {
                    const KICAD_T t = sel.Front()->Type();
                    if( t == SCH_TEXT_T || t == SCH_TEXTBOX_T || t == SCH_LABEL_T
                        || t == SCH_GLOBAL_LABEL_T || t == SCH_HIER_LABEL_T )
                    {
                        const SCH_ITEM* schItem = static_cast<const SCH_ITEM*>( sel.Front() );
                        const EDA_TEXT* edaTxt  = ( t == SCH_TEXTBOX_T )
                                                          ? static_cast<const EDA_TEXT*>( static_cast<const SCH_TEXTBOX*>( sel.Front() ) )
                                                          : static_cast<const EDA_TEXT*>( static_cast<const SCH_TEXT*>( sel.Front() ) );
                        const bool isLabel = ( t == SCH_LABEL_T || t == SCH_GLOBAL_LABEL_T || t == SCH_HIER_LABEL_T );

                        std::string itemKind  = "text";
                        std::string kindLabel = "文本属性";
                        std::string typeBadge = "SCH_TEXT";
                        int         layerId   = LAYER_NOTES;
                        if( t == SCH_TEXTBOX_T )
                        {
                            itemKind  = "textbox";
                            kindLabel = "文本框属性";
                            typeBadge = "SCH_TEXTBOX";
                            layerId   = LAYER_NOTES;
                        }
                        else if( t == SCH_LABEL_T )
                        {
                            itemKind  = "label";
                            kindLabel = "网络标号属性";
                            typeBadge = "SCH_LABEL";
                            layerId   = LAYER_LOCLABEL;
                        }
                        else if( t == SCH_GLOBAL_LABEL_T )
                        {
                            itemKind  = "global_label";
                            kindLabel = "全局标号属性";
                            typeBadge = "GLOBAL_LABEL";
                            layerId   = LAYER_GLOBLABEL;
                        }
                        else if( t == SCH_HIER_LABEL_T )
                        {
                            itemKind  = "hier_label";
                            kindLabel = "层次标号属性";
                            typeBadge = "HIER_LABEL";
                            layerId   = LAYER_HIERLABEL;
                        }

                        const VECTOR2I pos = schItem->GetPosition();
                        int rotDeg = 0;
                        if( isLabel )
                        {
                            const auto sp = static_cast<const SCH_LABEL_BASE*>( sel.Front() )->GetSpinStyle();
                            if( sp == SPIN_STYLE::UP ) rotDeg = 90;
                            else if( sp == SPIN_STYLE::LEFT ) rotDeg = 180;
                            else if( sp == SPIN_STYLE::BOTTOM ) rotDeg = 270;
                            else rotDeg = 0;
                        }
                        else
                        {
                            rotDeg = ( ( static_cast<int>( std::lround( edaTxt->GetTextAngle().AsDegrees() ) ) % 360 ) + 360 ) % 360;
                            if( rotDeg >= 45 && rotDeg < 135 ) rotDeg = 90;
                            else if( rotDeg >= 135 && rotDeg < 225 ) rotDeg = 180;
                            else if( rotDeg >= 225 && rotDeg < 315 ) rotDeg = 270;
                            else rotDeg = 0;
                        }

                        int hJust = 0;
                        switch( edaTxt->GetHorizJustify() )
                        {
                        case GR_TEXT_H_ALIGN_LEFT:  hJust = -1; break;
                        case GR_TEXT_H_ALIGN_RIGHT: hJust = 1;  break;
                        default:                    hJust = 0;  break;
                        }
                        int vJust = 0;
                        switch( edaTxt->GetVertJustify() )
                        {
                        case GR_TEXT_V_ALIGN_TOP:    vJust = -1; break;
                        case GR_TEXT_V_ALIGN_BOTTOM: vJust = 1;  break;
                        default:                     vJust = 0;  break;
                        }

                        const COLOR_SETTINGS* cs = GetColorSettings();
                        std::string defHex = cs ? color4dToHex( cs->GetColor( layerId ) ) : std::string( "#0F3D7A" );
                        if( defHex.empty() )
                            defHex = "#0F3D7A";

                        const std::string fontName =
                                edaTxt->GetFont() ? toUtf8( edaTxt->GetFont()->GetName() ) : std::string();

                        reply["is_single_sch_text"] = true;
                        reply["uuid"]               = toUtf8( schItem->m_Uuid.AsString() );
                        reply["sch_text"]           = {
                            { "uuid", toUtf8( schItem->m_Uuid.AsString() ) },
                            { "item_kind", itemKind },
                            { "kind_label", kindLabel },
                            { "type_badge", typeBadge },
                            { "text", toUtf8( edaTxt->GetText() ) },
                            { "multiline", t == SCH_TEXT_T || t == SCH_TEXTBOX_T },
                            { "font", fontName },
                            { "font_size_mm", schIUScale.IUTomm( edaTxt->GetTextWidth() ) },
                            { "color_hex", color4dToHex( edaTxt->GetTextColor() ) },
                            { "effective_default_color_hex", defHex },
                            { "bold", edaTxt->IsBold() },
                            { "italic", edaTxt->IsItalic() },
                            { "h_justify", hJust },
                            { "v_justify", vJust },
                            { "supports_justify", !isLabel },
                            { "rotation_deg", rotDeg },
                            { "x_mm", schIUScale.IUTomm( pos.x ) },
                            { "y_mm", schIUScale.IUTomm( pos.y ) },
                            { "auto_thickness", edaTxt->GetAutoThickness() },
                            { "thickness_mm", schIUScale.IUTomm( edaTxt->GetTextThickness() ) },
                            { "has_hyperlink", t == SCH_TEXT_T || t == SCH_TEXTBOX_T },
                            { "hyperlink", toUtf8( edaTxt->GetHyperlink() ) },
                        };
                    }
                }

                SCH_SYMBOL* singleSym = nullptr;
                if( !reply.value( "is_single_field", false ) && !reply.value( "is_single_sch_text", false ) )
                for( EDA_ITEM* item : sel )
                {
                    SCH_SYMBOL* cand = nullptr;
                    if( item && item->Type() == SCH_SYMBOL_T )
                        cand = static_cast<SCH_SYMBOL*>( item );
                    else if( item && item->GetParent() && item->GetParent()->Type() == SCH_SYMBOL_T )
                        cand = static_cast<SCH_SYMBOL*>( item->GetParent() );

                    if( !cand )
                    {
                        singleSym = nullptr;
                        break;
                    }
                    if( !singleSym )
                        singleSym = cand;
                    else if( singleSym != cand )
                    {
                        singleSym = nullptr;
                        break;
                    }
                }

                if( singleSym && singleSym->IsPower() )
                {
                    if( const SCH_FIELD* vf = singleSym->GetField( FIELD_T::VALUE ) )
                        emitSingleField( vf, singleSym );
                }
                else if( singleSym && !singleSym->IsPower() )
                {
                    EnsureSchGraphReady( this );
                    reply["is_single_component"] = true;
                    reply["uuid"]                = toUtf8( singleSym->m_Uuid.AsString() );
                    reply["ref"]                 = toUtf8( singleSym->GetRef( &curSheet, true ) );
                    reply["lib_id"]              = toUtf8( singleSym->GetLibId().Format() );
                    reply["unit"]                = singleSym->GetUnit();
                    reply["unit_count"]          = std::max( 1, singleSym->GetUnitCount() );

                    const VECTOR2I pos = singleSym->GetPosition();
                    reply["x_mm"]      = schIUScale.IUTomm( pos.x );
                    reply["y_mm"]      = schIUScale.IUTomm( pos.y );

                    int rotDeg = 0;
                    switch( singleSym->GetOrientationProp() )
                    {
                    case SYMBOL_ORIENTATION_PROP::SYMBOL_ANGLE_90:  rotDeg = 90;  break;
                    case SYMBOL_ORIENTATION_PROP::SYMBOL_ANGLE_180: rotDeg = 180; break;
                    case SYMBOL_ORIENTATION_PROP::SYMBOL_ANGLE_270: rotDeg = 270; break;
                    default: rotDeg = 0; break;
                    }
                    reply["rotation_deg"] = rotDeg;
                    reply["mirror_x"]     = singleSym->GetMirrorX();
                    reply["mirror_y"]     = singleSym->GetMirrorY();

                    const SCH_FIELD* rf = singleSym->GetField( FIELD_T::REFERENCE );
                    const SCH_FIELD* vf = singleSym->GetField( FIELD_T::VALUE );
                    const SCH_FIELD* ff = singleSym->GetField( FIELD_T::FOOTPRINT );
                    const SCH_FIELD* df = singleSym->GetField( FIELD_T::DATASHEET );
                    const SCH_FIELD* ds = singleSym->GetField( FIELD_T::DESCRIPTION );
                    const std::string valUtf8 = vf ? toUtf8( vf->GetText() ) : std::string();
                    const bool valNc = lixteen::pcb::IsComponentValueMarkedNc( valUtf8 );
                    const bool effDnp = singleSym->GetDNP( &curSheet ) || valNc;
                    reply["dnp"]              = effDnp;
                    reply["dnp_from_nc"]      = valNc;
                    reply["exclude_from_bom"] = singleSym->GetExcludedFromBOM( &curSheet ) || effDnp;
                    reply["exclude_from_sim"] = singleSym->GetExcludedFromSim( &curSheet );
                    reply["exclude_from_pcb"] = singleSym->GetExcludedFromBoard( &curSheet );

                    reply["ref_visible"]       = rf ? rf->IsVisible() : true;
                    reply["value"]             = valUtf8;
                    reply["value_visible"]     = vf ? vf->IsVisible() : true;
                    reply["footprint"]         = ff ? toUtf8( ff->GetText() ) : std::string();
                    reply["footprint_visible"] = ff ? ff->IsVisible() : false;
                    reply["datasheet"]         = df ? toUtf8( df->GetText() ) : std::string();
                    std::string descStr        = ds ? toUtf8( ds->GetText() ) : std::string();
                    if( descStr.empty() )
                        descStr = toUtf8( singleSym->GetDescription() );
                    reply["description"] = descStr;

                    if( const SCH_FIELD* pidFld = singleSym->GetField( wxS( "PartID" ) ) )
                        reply["part_id"] = toUtf8( pidFld->GetText() );
                    else
                        reply["part_id"] = "";

                    nlohmann::json fieldsArr = nlohmann::json::array();
                    for( const SCH_FIELD& fld : singleSym->GetFields() )
                    {
                        if( fld.IsPrivate() )
                            continue;
                        const FIELD_T fid = fld.GetId();
                        if( fid == FIELD_T::REFERENCE || fid == FIELD_T::VALUE ||
                            fid == FIELD_T::FOOTPRINT || fid == FIELD_T::DESCRIPTION )
                            continue;
                        const std::string fname = toUtf8( fld.GetCanonicalName() );
                        if( fname.empty() || fname == "ki_keywords" || fname == "ki_fp_filters" ||
                            fname == "ki_locked" || fname == lixteen::pcb::kLixteenOrigValueField )
                            continue;
                        fieldsArr.push_back( {
                            { "name", fname },
                            { "value", toUtf8( fld.GetText() ) },
                            { "visible", fld.IsVisible() },
                        } );
                    }
                    reply["fields"] = std::move( fieldsArr );

                    auto pinTypeZh = []( ELECTRICAL_PINTYPE t ) -> std::string
                    {
                        switch( t )
                        {
                        case ELECTRICAL_PINTYPE::PT_INPUT:         return "输入";
                        case ELECTRICAL_PINTYPE::PT_OUTPUT:        return "输出";
                        case ELECTRICAL_PINTYPE::PT_BIDI:          return "双向";
                        case ELECTRICAL_PINTYPE::PT_TRISTATE:      return "三态";
                        case ELECTRICAL_PINTYPE::PT_PASSIVE:       return "无源";
                        case ELECTRICAL_PINTYPE::PT_POWER_IN:      return "电源输入";
                        case ELECTRICAL_PINTYPE::PT_POWER_OUT:     return "电源输出";
                        case ELECTRICAL_PINTYPE::PT_OPENCOLLECTOR: return "开漏/集电极";
                        case ELECTRICAL_PINTYPE::PT_OPENEMITTER:   return "开射极";
                        case ELECTRICAL_PINTYPE::PT_NC:            return "悬空 NC";
                        default:                                   return "未指定";
                        }
                    };
                    nlohmann::json pinsArr = nlohmann::json::array();
                    for( SCH_PIN* pin : singleSym->GetPins( &curSheet ) )
                    {
                        if( !pin )
                            continue;
                        std::string netNm;
                        if( SCH_CONNECTION* conn = pin->Connection( &curSheet ) )
                            netNm = toUtf8( conn->Name() );
                        pinsArr.push_back( {
                            { "number", toUtf8( pin->GetNumber() ) },
                            { "name", toUtf8( pin->GetName() ) },
                            { "type", pinTypeZh( pin->GetType() ) },
                            { "net", netNm },
                        } );
                    }
                    reply["pins"] = std::move( pinsArr );
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_SET_INSPECTOR_PROP:", 0 ) == 0 )
        {
            aHandled = true;
            const nlohmann::json req = nlohmann::json::parse( payload.substr( 27 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false }, { "error", "" } };

            if( m_schematic && req.is_object() )
            {
                if( req.contains( "measure_clear" ) && req["measure_clear"].is_boolean() && req["measure_clear"].get<bool>() )
                {
                    LixteenRequestClearMeasurements();
                    if( GetCanvas() && GetCanvas()->GetView() )
                    {
                        GetCanvas()->GetView()->UpdateAllItems( KIGFX::GEOMETRY );
                        GetCanvas()->Refresh();
                    }
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_delete_id" ) && req["measure_delete_id"].is_number_unsigned() )
                {
                    LixteenDeleteMeasurement( req["measure_delete_id"].get<uint64_t>() );
                    if( GetCanvas() )
                        GetCanvas()->Refresh();
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_select_id" ) && req["measure_select_id"].is_number_unsigned() )
                {
                    LixteenSelectMeasurement( req["measure_select_id"].get<uint64_t>() );
                    if( GetCanvas() )
                        GetCanvas()->Refresh();
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_display_mode" ) && req["measure_display_mode"].is_string() )
                {
                    const auto mode = LixteenMeasureModeFromString( req["measure_display_mode"].get<std::string>() );
                    LixteenSetMeasurementDisplayMode( mode, LixteenGetMeasureRuntime().selectedId );
                    if( GetCanvas() )
                        GetCanvas()->Refresh();
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_exit" ) && req["measure_exit"].is_boolean() && req["measure_exit"].get<bool>() )
                {
                    if( m_toolManager )
                        m_toolManager->CancelTool();
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }
                if( req.contains( "measure_snap" ) && req["measure_snap"].is_object() )
                {
                    const auto& ms = req["measure_snap"];
                    auto& opt = LixteenGetMeasureRuntime().snap;
                    if( ms.contains( "grid" ) && ms["grid"].is_boolean() )
                        opt.grid = ms["grid"].get<bool>();
                    if( ms.contains( "keep_history" ) && ms["keep_history"].is_boolean() )
                        opt.keepHistory = ms["keep_history"].get<bool>();
                    ++LixteenGetMeasureRuntime().version;
                    reply["ok"] = true;
                    payload = reply.dump();
                    break;
                }

                SCH_SELECTION_TOOL* selTool =
                        m_toolManager ? m_toolManager->GetTool<SCH_SELECTION_TOOL>() : nullptr;
                const SCH_SHEET_PATH& curSheet = GetCurrentSheet();
                SCH_SCREEN*           screen   = curSheet.LastScreen();
                SCH_SYMBOL*           sym      = nullptr;
                SCH_FIELD*            selFld   = nullptr;

                if( selTool )
                {
                    if( selTool->GetSelection().Size() == 1 && selTool->GetSelection().Front()
                        && selTool->GetSelection().Front()->Type() == SCH_FIELD_T )
                    {
                        selFld = static_cast<SCH_FIELD*>( selTool->GetSelection().Front() );
                    }
                    for( EDA_ITEM* item : selTool->GetSelection() )
                    {
                        if( item && item->Type() == SCH_SYMBOL_T )
                        {
                            sym = static_cast<SCH_SYMBOL*>( item );
                            break;
                        }
                        if( item && item->GetParent() && item->GetParent()->Type() == SCH_SYMBOL_T )
                        {
                            sym = static_cast<SCH_SYMBOL*>( item->GetParent() );
                            break;
                        }
                    }
                    if( !selFld && sym && sym->IsPower() && req.value( "target", std::string() ) == "field" )
                        selFld = sym->GetField( FIELD_T::VALUE );
                }

                if( req.value( "select_parent_symbol", false ) && sym && m_toolManager )
                {
                    m_toolManager->RunAction( ACTIONS::selectionClear, true );
                    EDA_ITEMS selItems;
                    selItems.push_back( sym );
                    m_toolManager->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &selItems );
                    reply["ok"] = true;
                    payload     = reply.dump();
                    break;
                }

                if( req.value( "trigger_quick_swap", false ) && sym && !sym->IsPower() && m_toolManager )
                {
                    if( selFld )
                    {
                        m_toolManager->RunAction( ACTIONS::selectionClear, true );
                        EDA_ITEMS selItems;
                        selItems.push_back( sym );
                        m_toolManager->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &selItems );
                    }
                    m_toolManager->PostAction( SCH_ACTIONS::lixteenQuickSwapPart );
                    reply["ok"] = true;
                    payload     = reply.dump();
                    break;
                }

                if( req.value( "trigger_auto_tidy_fields", false ) && m_toolManager )
                {
                    m_toolManager->RunAction( SCH_ACTIONS::lixteenSmartFieldAutoTidy, true );
                    EmitLixteenSchLinkContext( this );
                    reply["ok"] = true;
                    payload     = reply.dump();
                    break;
                }

                if( req.value( "target", std::string() ) == "page" )
                {
                    if( req.value( "open_page_setup_dialog", false ) )
                    {
                        // Run synchronously instead of PostAction so clicks from the Inspector
                        // panel open immediately without waiting for canvas mouse/key events.
                        if( m_toolManager )
                            m_toolManager->RunAction( ACTIONS::pageSettings, true );
                        EmitLixteenSchLinkContext( this );
                        reply["ok"] = true;
                        payload     = reply.dump();
                        break;
                    }

                    if( req.value( "focus_title_block", false ) )
                    {
                        if( SCH_SCREEN* scr = GetScreen(); scr && GetCanvas() && GetCanvas()->GetView() )
                        {
                            const PAGE_INFO& pi     = scr->GetPageSettings();
                            const auto       tbDefs = lixteen::sch::GetActiveTitleBlockDefaults();
                            const auto       m      = lixteen::sch::ComputeTitleBlockLayoutMetrics(
                                    pi.GetWidthMM(), pi.GetHeightMM(), tbDefs.config );
                            const double rbXMm = pi.GetWidthMM() - m.marginMm - m.zoneBandMm;
                            const double rbYMm = pi.GetHeightMM() - m.marginMm - m.zoneBandMm;
                            const double padMm = std::max( 8.0, m.tbHeightMm * 0.45 );
                            const double vx0   = std::max( 0.0, rbXMm - m.tbWidthMm - padMm );
                            const double vy0   = std::max( 0.0, rbYMm - m.tbHeightMm - padMm );
                            const double vw    = m.tbWidthMm + padMm * 2.0 + m.marginMm + m.zoneBandMm;
                            const double vh    = m.tbHeightMm + padMm * 2.0 + m.marginMm + m.zoneBandMm;
                            BOX2D vp( VECTOR2D( schIUScale.mmToIU( vx0 ), schIUScale.mmToIU( vy0 ) ),
                                      VECTOR2D( schIUScale.mmToIU( vw ), schIUScale.mmToIU( vh ) ) );
                            GetCanvas()->GetView()->SetViewport( vp );
                            GetCanvas()->Refresh();
                        }
                        reply["ok"] = true;
                        payload     = reply.dump();
                        break;
                    }

                    bool changed = false;
                    std::string statusMsg;

                    if( req.contains( "page_protect" ) && req["page_protect"].is_boolean() )
                    {
                        SetPageProtectionEnabled( req["page_protect"].get<bool>() );
                        changed = true;
                    }

                    // Adaptive title block style / zones / auto-scale / scale factor
                    const bool hasTbStyleOp = req.contains( "tb_style" ) || req.contains( "tb_lang" )
                                              || req.contains( "tb_zones" ) || req.contains( "tb_auto_scale" )
                                              || req.contains( "tb_user_scale" );
                    if( hasTbStyleOp )
                    {
                        auto defs = lixteen::sch::GetActiveTitleBlockDefaults();
                        if( req.contains( "tb_style" ) && req["tb_style"].is_string() )
                            defs.config.style = lixteen::sch::TitleBlockStyleFromString( req["tb_style"].get<std::string>() );
                        if( req.contains( "tb_lang" ) && req["tb_lang"].is_string() )
                            defs.config.lang = lixteen::sch::TitleBlockLangFromString( req["tb_lang"].get<std::string>() );
                        if( req.contains( "tb_zones" ) && req["tb_zones"].is_boolean() )
                            defs.config.showZones = req["tb_zones"].get<bool>();
                        if( req.contains( "tb_auto_scale" ) && req["tb_auto_scale"].is_boolean() )
                            defs.config.autoScale = req["tb_auto_scale"].get<bool>();
                        if( req.contains( "tb_user_scale" ) && req["tb_user_scale"].is_number() )
                            defs.config.userScale = std::clamp( req["tb_user_scale"].get<double>(), 0.75, 1.50 );
                        lixteen::sch::SetActiveTitleBlockDefaults( defs, true );
                        if( GetCanvas() && GetCanvas()->GetView() )
                        {
                            GetCanvas()->GetView()->MarkDirty();
                            GetCanvas()->GetView()->UpdateAllItems( KIGFX::REPAINT );
                            GetCanvas()->Refresh();
                        }
                        changed = true;
                    }

                    if( req.value( "reset_auto_fields", false ) )
                    {
                        if( SCH_SCREEN* scr = GetScreen() )
                        {
                            TITLE_BLOCK tb = scr->GetTitleBlock();
                            tb.SetTitle( wxEmptyString );
                            tb.SetRevision( wxEmptyString );
                            tb.SetDate( wxEmptyString );
                            tb.SetComment( 0, wxEmptyString );
                            tb.SetComment( 1, wxEmptyString );
                            scr->SetTitleBlock( tb );
                            OnModify();
                            OnPageSettingsChange();
                            changed   = true;
                            statusMsg = "已恢复自动生成标题栏信息";
                        }
                    }

                    const bool hasTbFieldOp = req.contains( "title" ) || req.contains( "project_name" )
                                              || req.contains( "company" ) || req.contains( "rev" )
                                              || req.contains( "author" ) || req.contains( "reviewer" )
                                              || req.contains( "date" ) || req.contains( "date_mode" )
                                              || req.contains( "notes" );
                    if( hasTbFieldOp )
                    {
                        if( SCH_SCREEN* scr = GetScreen() )
                        {
                            TITLE_BLOCK tb   = scr->GetTitleBlock();
                            auto        defs = lixteen::sch::GetActiveTitleBlockDefaults();
                            bool        defsDirty = false;

                            if( req.contains( "title" ) && req["title"].is_string() )
                                tb.SetTitle( wxString::FromUTF8( req["title"].get<std::string>() ) );
                            if( req.contains( "project_name" ) && req["project_name"].is_string() )
                                tb.SetComment( 1, wxString::FromUTF8( req["project_name"].get<std::string>() ) );
                            if( req.contains( "rev" ) && req["rev"].is_string() )
                                tb.SetRevision( wxString::FromUTF8( req["rev"].get<std::string>() ) );
                            if( req.contains( "company" ) && req["company"].is_string() )
                            {
                                const std::string v = req["company"].get<std::string>();
                                tb.SetCompany( wxString::FromUTF8( v ) );
                                defs.company = v;
                                defsDirty    = true;
                            }
                            if( req.contains( "author" ) && req["author"].is_string() )
                            {
                                const std::string v = req["author"].get<std::string>();
                                tb.SetComment( 0, wxString::FromUTF8( v ) );
                                defs.author = v;
                                defsDirty   = true;
                            }
                            if( req.contains( "reviewer" ) && req["reviewer"].is_string() )
                            {
                                const std::string v = req["reviewer"].get<std::string>();
                                tb.SetComment( 2, wxString::FromUTF8( v ) );
                                defs.reviewer = v;
                                defsDirty     = true;
                            }
                            if( req.contains( "notes" ) && req["notes"].is_string() )
                            {
                                const std::string v = req["notes"].get<std::string>();
                                tb.SetComment( 3, wxString::FromUTF8( v ) );
                                defs.notes = v;
                                defsDirty  = true;
                            }
                            if( req.contains( "date_mode" ) && req["date_mode"].is_string() )
                            {
                                const auto mode = lixteen::sch::TitleBlockDateModeFromString( req["date_mode"].get<std::string>() );
                                const std::string fixedVal = req.value( "date", lixteen::sch::FormatCurrentLocalDateTime() );
                                tb.SetDate( wxString::FromUTF8( lixteen::sch::DateStringForMode( mode, fixedVal ) ) );
                                if( mode != lixteen::sch::TitleBlockDateMode::Fixed )
                                {
                                    defs.defaultDateMode = mode;
                                    defsDirty            = true;
                                }
                            }
                            else if( req.contains( "date" ) && req["date"].is_string() )
                            {
                                tb.SetDate( wxString::FromUTF8( req["date"].get<std::string>() ) );
                            }

                            if( defsDirty )
                                lixteen::sch::SetActiveTitleBlockDefaults( defs, true );

                            scr->SetTitleBlock( tb );
                            OnModify();
                            OnPageSettingsChange();
                            changed = true;
                        }
                    }

                    if( req.value( "sync_shared_all_sheets", false ) && m_schematic )
                    {
                        if( SCH_SCREEN* curScr = GetScreen() )
                        {
                            const TITLE_BLOCK& srcTb = curScr->GetTitleBlock();
                            const auto         defs  = lixteen::sch::GetActiveTitleBlockDefaults();
                            SCH_SCREENS        screens( m_schematic->Root() );
                            int                syncedCount = 0;

                            auto toUtf8 = []( const wxString& s ) -> std::string
                            {
                                const wxScopedCharBuffer u = s.ToUTF8();
                                return u ? std::string( u.data(), u.length() ) : std::string();
                            };

                            // Resolve effective shared values from current sheet so even auto-filled
                            // values propagate cleanly to every sheet when requested.
                            lixteen::sch::TitleBlockFields raw;
                            raw.company     = toUtf8( srcTb.GetCompany() );
                            raw.revision    = toUtf8( srcTb.GetRevision() );
                            raw.date        = toUtf8( srcTb.GetDate() );
                            raw.author      = toUtf8( srcTb.GetComment( 0 ) );
                            raw.projectName = toUtf8( srcTb.GetComment( 1 ) );
                            raw.reviewer    = toUtf8( srcTb.GetComment( 2 ) );
                            raw.notes       = toUtf8( srcTb.GetComment( 3 ) );

                            lixteen::sch::TitleBlockAutoContext ctx;
                            ctx.projectName        = toUtf8( Prj().GetProjectName() );
                            ctx.osUserName         = lixteen::sch::DetectSystemUserName();
                            ctx.gitUserName        = lixteen::sch::DetectGitUserName();
                            ctx.rememberedCompany  = defs.company;
                            ctx.rememberedAuthor   = defs.author;
                            ctx.rememberedReviewer = defs.reviewer;
                            ctx.rememberedNotes    = defs.notes;
                            ctx.defaultDateMode    = defs.defaultDateMode;
                            const auto res = lixteen::sch::ResolveTitleBlockFields( raw, ctx );

                            for( SCH_SCREEN* scr = screens.GetFirst(); scr; scr = screens.GetNext() )
                            {
                                TITLE_BLOCK tb2 = scr->GetTitleBlock();
                                tb2.SetCompany( wxString::FromUTF8( res.effective.company ) );
                                tb2.SetRevision( wxString::FromUTF8( res.effective.revision ) );
                                tb2.SetComment( 0, wxString::FromUTF8( res.effective.author ) );
                                tb2.SetComment( 1, wxString::FromUTF8( res.effective.projectName ) );
                                tb2.SetComment( 2, wxString::FromUTF8( res.effective.reviewer ) );
                                tb2.SetComment( 3, wxString::FromUTF8( res.effective.notes ) );
                                if( res.effective.dateMode != lixteen::sch::TitleBlockDateMode::Fixed )
                                    tb2.SetDate( wxString::FromUTF8( res.effective.date ) );
                                scr->SetTitleBlock( tb2 );
                                scr->SetContentModified();
                                ++syncedCount;
                            }
                            OnModify();
                            OnPageSettingsChange();
                            changed   = true;
                            statusMsg = "已同步工程共享信息到全部 " + std::to_string( syncedCount ) + " 页";
                        }
                    }

                    const std::string autoFit = req.value( "auto_fit", std::string() );
                    const bool hasPageSizeOp = !autoFit.empty() || req.contains( "size_code" )
                                               || req.contains( "portrait" )
                                               || req.contains( "width_mm" )
                                               || req.contains( "height_mm" );
                    if( hasPageSizeOp )
                    {
                        const SCH_SCREEN* scr = GetScreen();
                        const PAGE_INFO   cur = scr ? scr->GetPageSettings() : PAGE_INFO();
                        const std::string sizeCode = req.value( "size_code", std::string() );
                        const bool        portrait = req.value( "portrait", cur.IsPortrait() );
                        const double      wMm      = req.value( "width_mm", cur.GetWidthMM() );
                        const double      hMm      = req.value( "height_mm", cur.GetHeightMM() );
                        const bool        center   = req.value( "center_contents", false );

                        const bool ok = ApplyQuickPageSize( sizeCode, portrait, wMm, hMm,
                                                            autoFit, center, &statusMsg );
                        reply["ok"]      = ok;
                        reply["message"] = statusMsg;
                        if( !ok )
                            reply["error"] = statusMsg;
                        EmitLixteenSchLinkContext( this );
                        payload = reply.dump();
                        break;
                    }

                    if( changed )
                    {
                        EmitLixteenSchLinkContext( this );
                        reply["ok"]      = true;
                        reply["message"] = statusMsg;
                    }
                    payload = reply.dump();
                    break;
                }

                if( req.value( "target", std::string() ) == "field" && selFld && screen )
                {
                    SCH_COMMIT commit( this );
                    if( sym )
                        commit.Modify( sym, screen );
                    else
                        commit.Modify( selFld, screen );

                    if( req.contains( "text" ) && req["text"].is_string() )
                    {
                        const wxString tWx     = wxString::FromUTF8( req["text"].get<std::string>() );
                        const wxString prevTxt = selFld->GetText();
                        if( sym && selFld->GetId() == FIELD_T::VALUE )
                        {
                            sym->SetValueFieldText( tWx, &curSheet );
                            if( prevTxt != tWx )
                                ReconcileSchSymbolSkuFieldsOnParamChange( sym, &curSheet );
                        }
                        else if( sym && selFld->GetId() == FIELD_T::REFERENCE && !tWx.IsEmpty() )
                            sym->SetRef( &curSheet, tWx );
                        else if( sym && selFld->GetId() == FIELD_T::FOOTPRINT )
                        {
                            sym->SetFootprintFieldText( tWx );
                            if( prevTxt != tWx )
                                ReconcileSchSymbolSkuFieldsOnParamChange( sym, &curSheet );
                        }
                        else
                            selFld->SetText( tWx );
                    }
                    if( req.contains( "x_mm" ) || req.contains( "y_mm" ) )
                    {
                        const VECTOR2I curPos = selFld->GetPosition();
                        const int nx = req.contains( "x_mm" ) && req["x_mm"].is_number()
                                           ? schIUScale.mmToIU( req["x_mm"].get<double>() )
                                           : curPos.x;
                        const int ny = req.contains( "y_mm" ) && req["y_mm"].is_number()
                                           ? schIUScale.mmToIU( req["y_mm"].get<double>() )
                                           : curPos.y;
                        if( nx != curPos.x || ny != curPos.y )
                        {
                            selFld->SetPosition( VECTOR2I( nx, ny ) );
                            if( !req.contains( "autoposition" ) )
                                selFld->SetCanAutoplace( false );
                        }
                    }
                    if( req.contains( "rotation_deg" ) && req["rotation_deg"].is_number() )
                    {
                        const int deg = ( ( static_cast<int>( std::lround( req["rotation_deg"].get<double>() ) ) % 360 ) + 360 ) % 360;
                        selFld->SetTextAngle( EDA_ANGLE( static_cast<double>( deg ), DEGREES_T ) );
                    }
                    if( req.contains( "visible" ) && req["visible"].is_boolean() )
                        selFld->SetVisible( req["visible"].get<bool>() );
                    if( req.contains( "show_name" ) && req["show_name"].is_boolean() )
                        selFld->SetNameShown( req["show_name"].get<bool>() );
                    if( req.contains( "autoposition" ) && req["autoposition"].is_boolean() )
                    {
                        const bool ap = req["autoposition"].get<bool>();
                        selFld->SetCanAutoplace( ap );
                        if( ap && sym )
                            sym->AutoplaceFields( screen, AUTOPLACE_MANUAL );
                    }
                    if( req.contains( "font" ) && req["font"].is_string() )
                    {
                        selFld->SetFontProp( wxString::FromUTF8( req["font"].get<std::string>() ) );
                    }
                    if( req.contains( "reset_default_color" ) && req["reset_default_color"].get<bool>() )
                    {
                        selFld->SetTextColor( COLOR4D::UNSPECIFIED );
                    }
                    else if( req.contains( "color_hex" ) && req["color_hex"].is_string() )
                    {
                        const std::string cHex = req["color_hex"].get<std::string>();
                        COLOR4D col;
                        if( cHex.empty() )
                            selFld->SetTextColor( COLOR4D::UNSPECIFIED );
                        else if( hexToColor4d( cHex, col ) )
                            selFld->SetTextColor( col );
                    }
                    if( req.contains( "font_size_mm" ) && req["font_size_mm"].is_number() )
                    {
                        const double szMm = std::clamp( req["font_size_mm"].get<double>(), 0.3, 40.0 );
                        selFld->SetSchTextSize( schIUScale.mmToIU( szMm ) );
                    }
                    if( req.contains( "bold" ) && req["bold"].is_boolean() )
                        selFld->SetBold( req["bold"].get<bool>() );
                    if( req.contains( "italic" ) && req["italic"].is_boolean() )
                        selFld->SetItalic( req["italic"].get<bool>() );
                    if( req.contains( "h_justify" ) && req["h_justify"].is_number_integer() )
                    {
                        const int hj = req["h_justify"].get<int>();
                        selFld->SetEffectiveHorizJustify( hj < 0 ? GR_TEXT_H_ALIGN_LEFT
                                                                 : ( hj > 0 ? GR_TEXT_H_ALIGN_RIGHT : GR_TEXT_H_ALIGN_CENTER ) );
                    }
                    if( req.contains( "v_justify" ) && req["v_justify"].is_number_integer() )
                    {
                        const int vj = req["v_justify"].get<int>();
                        selFld->SetEffectiveVertJustify( vj < 0 ? GR_TEXT_V_ALIGN_TOP
                                                                : ( vj > 0 ? GR_TEXT_V_ALIGN_BOTTOM : GR_TEXT_V_ALIGN_CENTER ) );
                    }

                    selFld->ClearCaches();
                    commit.Push( wxString::FromUTF8( "属性面板修改字段属性" ) );
                    OnModify();
                    RecalculateConnections( nullptr, GLOBAL_CLEANUP );
                    if( GetCanvas() && GetCanvas()->GetView() )
                    {
                        if( sym )
                            GetCanvas()->GetView()->Update( sym, KIGFX::ALL );
                        GetCanvas()->GetView()->Update( selFld, KIGFX::ALL );
                        GetCanvas()->Refresh();
                    }
                    UpdateProperties();
                    reply["ok"] = true;
                    payload     = reply.dump();
                    break;
                }

                if( req.value( "target", std::string() ) == "sch_text" && selTool && screen )
                {
                    SCH_ITEM* targetItem = nullptr;
                    EDA_TEXT* edaTxt     = nullptr;
                    if( selTool->GetSelection().Size() == 1 && selTool->GetSelection().Front() )
                    {
                        const KICAD_T t = selTool->GetSelection().Front()->Type();
                        if( t == SCH_TEXT_T || t == SCH_TEXTBOX_T || t == SCH_LABEL_T
                            || t == SCH_GLOBAL_LABEL_T || t == SCH_HIER_LABEL_T )
                        {
                            targetItem = static_cast<SCH_ITEM*>( selTool->GetSelection().Front() );
                            edaTxt     = ( t == SCH_TEXTBOX_T )
                                                 ? static_cast<EDA_TEXT*>( static_cast<SCH_TEXTBOX*>( targetItem ) )
                                                 : static_cast<EDA_TEXT*>( static_cast<SCH_TEXT*>( targetItem ) );
                        }
                    }

                    if( targetItem && edaTxt )
                    {
                        const KICAD_T t       = targetItem->Type();
                        const bool    isLabel = ( t == SCH_LABEL_T || t == SCH_GLOBAL_LABEL_T || t == SCH_HIER_LABEL_T );

                        SCH_COMMIT commit( this );
                        commit.Modify( targetItem, screen );

                        if( req.contains( "text" ) && req["text"].is_string() )
                            edaTxt->SetText( wxString::FromUTF8( req["text"].get<std::string>() ) );

                        if( req.contains( "font" ) && req["font"].is_string() )
                            edaTxt->SetFontProp( wxString::FromUTF8( req["font"].get<std::string>() ) );

                        if( req.contains( "font_size_mm" ) && req["font_size_mm"].is_number() )
                        {
                            const double szMm = std::clamp( req["font_size_mm"].get<double>(), 0.3, 40.0 );
                            const int    iu   = schIUScale.mmToIU( szMm );
                            edaTxt->SetTextSize( VECTOR2I( iu, iu ) );
                        }

                        if( req.contains( "reset_default_color" ) && req["reset_default_color"].get<bool>() )
                        {
                            edaTxt->SetTextColor( COLOR4D::UNSPECIFIED );
                        }
                        else if( req.contains( "color_hex" ) && req["color_hex"].is_string() )
                        {
                            const std::string cHex = req["color_hex"].get<std::string>();
                            COLOR4D col;
                            if( cHex.empty() )
                                edaTxt->SetTextColor( COLOR4D::UNSPECIFIED );
                            else if( hexToColor4d( cHex, col ) )
                                edaTxt->SetTextColor( col );
                        }

                        if( req.contains( "bold" ) && req["bold"].is_boolean() )
                            edaTxt->SetBold( req["bold"].get<bool>() );
                        if( req.contains( "italic" ) && req["italic"].is_boolean() )
                            edaTxt->SetItalic( req["italic"].get<bool>() );

                        if( !isLabel )
                        {
                            if( req.contains( "h_justify" ) && req["h_justify"].is_number_integer() )
                            {
                                const int hj = req["h_justify"].get<int>();
                                edaTxt->SetHorizJustify( hj < 0 ? GR_TEXT_H_ALIGN_LEFT
                                                                : ( hj > 0 ? GR_TEXT_H_ALIGN_RIGHT : GR_TEXT_H_ALIGN_CENTER ) );
                            }
                            if( req.contains( "v_justify" ) && req["v_justify"].is_number_integer() )
                            {
                                const int vj = req["v_justify"].get<int>();
                                edaTxt->SetVertJustify( vj < 0 ? GR_TEXT_V_ALIGN_TOP
                                                               : ( vj > 0 ? GR_TEXT_V_ALIGN_BOTTOM : GR_TEXT_V_ALIGN_CENTER ) );
                            }
                        }

                        if( req.contains( "rotation_deg" ) && req["rotation_deg"].is_number() )
                        {
                            const int deg = ( ( static_cast<int>( std::lround( req["rotation_deg"].get<double>() ) ) % 360 ) + 360 ) % 360;
                            if( isLabel )
                            {
                                SPIN_STYLE sp = SPIN_STYLE::RIGHT;
                                if( deg >= 45 && deg < 135 ) sp = SPIN_STYLE::UP;
                                else if( deg >= 135 && deg < 225 ) sp = SPIN_STYLE::LEFT;
                                else if( deg >= 225 && deg < 315 ) sp = SPIN_STYLE::BOTTOM;
                                static_cast<SCH_LABEL_BASE*>( targetItem )->SetSpinStyle( sp );
                            }
                            else
                            {
                                edaTxt->SetTextAngle( EDA_ANGLE( static_cast<double>( deg ), DEGREES_T ) );
                            }
                        }

                        if( req.contains( "x_mm" ) || req.contains( "y_mm" ) )
                        {
                            const VECTOR2I curPos = targetItem->GetPosition();
                            const int nx = req.contains( "x_mm" ) && req["x_mm"].is_number()
                                               ? schIUScale.mmToIU( req["x_mm"].get<double>() )
                                               : curPos.x;
                            const int ny = req.contains( "y_mm" ) && req["y_mm"].is_number()
                                               ? schIUScale.mmToIU( req["y_mm"].get<double>() )
                                               : curPos.y;
                            const VECTOR2I delta( nx - curPos.x, ny - curPos.y );
                            if( delta.x != 0 || delta.y != 0 )
                                targetItem->Move( delta );
                        }

                        if( req.contains( "auto_thickness" ) && req["auto_thickness"].is_boolean() )
                        {
                            if( req["auto_thickness"].get<bool>() )
                                edaTxt->SetTextThickness( 0 );
                            else if( edaTxt->GetTextThickness() <= 0 )
                                edaTxt->SetTextThickness( schIUScale.mmToIU( 0.15 ) );
                        }
                        if( req.contains( "thickness_mm" ) && req["thickness_mm"].is_number() )
                        {
                            const double thMm = std::clamp( req["thickness_mm"].get<double>(), 0.0, 5.0 );
                            edaTxt->SetTextThickness( schIUScale.mmToIU( thMm ) );
                        }
                        if( req.contains( "hyperlink" ) && req["hyperlink"].is_string() )
                        {
                            edaTxt->SetHyperlink( wxString::FromUTF8( req["hyperlink"].get<std::string>() ) );
                        }

                        edaTxt->ClearRenderCache();
                        edaTxt->ClearBoundingBoxCache();
                        commit.Push( wxString::FromUTF8( "属性面板修改原理图文本属性" ) );
                        OnModify();
                        if( isLabel )
                            RecalculateConnections( nullptr, GLOBAL_CLEANUP );
                        if( GetCanvas() && GetCanvas()->GetView() )
                        {
                            GetCanvas()->GetView()->Update( targetItem, KIGFX::ALL );
                            GetCanvas()->Refresh();
                        }
                        UpdateProperties();
                        reply["ok"] = true;
                    }
                    payload = reply.dump();
                    break;
                }

                if( !sym || !screen )
                {
                    reply["error"] = "当前未选中原理图器件。";
                }
                else
                {
                    SCH_COMMIT commit( this );
                    commit.Modify( sym, screen );

                    if( req.contains( "ref" ) && req["ref"].is_string() )
                    {
                        const std::string r = req["ref"].get<std::string>();
                        if( !r.empty() )
                            sym->SetRef( &curSheet, wxString::FromUTF8( r ) );
                    }
                    if( req.contains( "ref_visible" ) && req["ref_visible"].is_boolean() )
                    {
                        if( SCH_FIELD* rf = sym->GetField( FIELD_T::REFERENCE ) )
                            rf->SetVisible( req["ref_visible"].get<bool>() );
                    }
                    auto setOrigValBackup = [&]( SCH_SYMBOL* aSym, const std::string& aOrig )
                    {
                        const wxString origName = wxString::FromUTF8( lixteen::pcb::kLixteenOrigValueField );
                        if( SCH_FIELD* of = aSym->GetField( origName ) )
                        {
                            of->SetText( wxString::FromUTF8( aOrig ) );
                            of->SetVisible( false );
                        }
                        else if( !aOrig.empty() )
                        {
                            SCH_FIELD nf( aSym, FIELD_T::USER, origName );
                            nf.SetText( wxString::FromUTF8( aOrig ) );
                            nf.SetVisible( false );
                            aSym->AddField( nf );
                        }
                    };
                    auto getOrigValBackup = [&]( SCH_SYMBOL* aSym ) -> std::string
                    {
                        const wxString origName = wxString::FromUTF8( lixteen::pcb::kLixteenOrigValueField );
                        if( const SCH_FIELD* of = aSym->GetField( origName ) )
                            return toUtf8( of->GetText() );
                        return {};
                    };

                    bool valueOrFpChanged = false;
                    if( req.contains( "value" ) && req["value"].is_string() )
                    {
                        const std::string newValStr = req["value"].get<std::string>();
                        const SCH_FIELD* curVf = sym->GetField( FIELD_T::VALUE );
                        const std::string prevValStr = curVf ? toUtf8( curVf->GetText() ) : std::string();
                        sym->SetValueFieldText( wxString::FromUTF8( newValStr ), &curSheet );
                        if( newValStr != prevValStr )
                            valueOrFpChanged = true;

                        if( !req.contains( "dnp" ) )
                        {
                            const bool nowNc = lixteen::pcb::IsComponentValueMarkedNc( newValStr );
                            const bool wasNc = lixteen::pcb::IsComponentValueMarkedNc( prevValStr );
                            if( nowNc )
                            {
                                if( !wasNc && !prevValStr.empty() )
                                    setOrigValBackup( sym, prevValStr );
                                sym->SetDNP( true, &curSheet );
                                sym->SetExcludedFromBOM( true, &curSheet );
                                sym->SetExcludedFromPosFiles( true, &curSheet );
                                reply["sync_dnp_ref"]   = toUtf8( sym->GetRef( &curSheet, false ) );
                                reply["sync_dnp_val"]   = true;
                                reply["sync_dnp_value"] = newValStr;
                            }
                            else if( wasNc || sym->GetDNP( &curSheet ) )
                            {
                                setOrigValBackup( sym, "" );
                                sym->SetDNP( false, &curSheet );
                                sym->SetExcludedFromBOM( false, &curSheet );
                                sym->SetExcludedFromPosFiles( false, &curSheet );
                                reply["sync_dnp_ref"]   = toUtf8( sym->GetRef( &curSheet, false ) );
                                reply["sync_dnp_val"]   = false;
                                reply["sync_dnp_value"] = newValStr;
                            }
                        }
                    }
                    if( req.contains( "value_visible" ) && req["value_visible"].is_boolean() )
                    {
                        if( SCH_FIELD* vf = sym->GetField( FIELD_T::VALUE ) )
                            vf->SetVisible( req["value_visible"].get<bool>() );
                    }
                    if( req.contains( "footprint" ) && req["footprint"].is_string() )
                    {
                        const std::string newFpStr = req["footprint"].get<std::string>();
                        const SCH_FIELD*  curFf    = sym->GetField( FIELD_T::FOOTPRINT );
                        const std::string prevFpStr = curFf ? toUtf8( curFf->GetText() ) : std::string();
                        sym->SetFootprintFieldText( wxString::FromUTF8( newFpStr ) );
                        if( newFpStr != prevFpStr )
                            valueOrFpChanged = true;
                    }
                    if( valueOrFpChanged && !req.contains( "set_field" ) )
                    {
                        ReconcileSchSymbolSkuFieldsOnParamChange( sym, &curSheet );
                    }
                    if( req.contains( "footprint_visible" ) && req["footprint_visible"].is_boolean() )
                    {
                        if( SCH_FIELD* ff = sym->GetField( FIELD_T::FOOTPRINT ) )
                            ff->SetVisible( req["footprint_visible"].get<bool>() );
                    }
                    if( req.contains( "description" ) && req["description"].is_string() )
                    {
                        const wxString dWx = wxString::FromUTF8( req["description"].get<std::string>() );
                        if( SCH_FIELD* ds = sym->GetField( FIELD_T::DESCRIPTION ) )
                            ds->SetText( dWx );
                        else
                        {
                            SCH_FIELD nf( sym, FIELD_T::DESCRIPTION, wxS( "Description" ) );
                            nf.SetText( dWx );
                            nf.SetVisible( false );
                            sym->AddField( nf );
                        }
                    }
                    if( req.contains( "datasheet" ) && req["datasheet"].is_string() )
                    {
                        if( SCH_FIELD* df = sym->GetField( FIELD_T::DATASHEET ) )
                            df->SetText( wxString::FromUTF8( req["datasheet"].get<std::string>() ) );
                    }
                    if( req.contains( "x_mm" ) || req.contains( "y_mm" ) )
                    {
                        VECTOR2I curPos = sym->GetPosition();
                        const int nx = req.contains( "x_mm" ) && req["x_mm"].is_number()
                                           ? schIUScale.mmToIU( req["x_mm"].get<double>() )
                                           : curPos.x;
                        const int ny = req.contains( "y_mm" ) && req["y_mm"].is_number()
                                           ? schIUScale.mmToIU( req["y_mm"].get<double>() )
                                           : curPos.y;
                        const VECTOR2I delta( nx - curPos.x, ny - curPos.y );
                        if( delta.x != 0 || delta.y != 0 )
                            sym->Move( delta );
                    }
                    if( req.contains( "rotation_deg" ) && req["rotation_deg"].is_number() )
                    {
                        const int deg = ( ( static_cast<int>( std::lround( req["rotation_deg"].get<double>() ) ) % 360 ) + 360 ) % 360;
                        SYMBOL_ORIENTATION_PROP prop = SYMBOL_ORIENTATION_PROP::SYMBOL_ANGLE_0;
                        if( deg >= 45 && deg < 135 ) prop = SYMBOL_ORIENTATION_PROP::SYMBOL_ANGLE_90;
                        else if( deg >= 135 && deg < 225 ) prop = SYMBOL_ORIENTATION_PROP::SYMBOL_ANGLE_180;
                        else if( deg >= 225 && deg < 315 ) prop = SYMBOL_ORIENTATION_PROP::SYMBOL_ANGLE_270;
                        sym->SetOrientationProp( prop );
                    }
                    if( req.contains( "mirror_x" ) && req["mirror_x"].is_boolean() )
                    {
                        sym->SetMirrorX( req["mirror_x"].get<bool>() );
                    }
                    if( req.contains( "unit" ) && req["unit"].is_number_integer() )
                    {
                        const int u = std::clamp( req["unit"].get<int>(), 1, std::max( 1, sym->GetUnitCount() ) );
                        sym->SetUnitProp( u );
                    }
                    if( req.contains( "dnp" ) && req["dnp"].is_boolean() )
                    {
                        const bool wantDnp = req["dnp"].get<bool>();
                        const SCH_FIELD* curVf = sym->GetField( FIELD_T::VALUE );
                        const std::string curValStr = curVf ? toUtf8( curVf->GetText() ) : std::string();
                        const std::string savedOrig = getOrigValBackup( sym );
                        std::string nextVal;
                        std::string nextSaved;
                        lixteen::pcb::FormatValueForNcState( curValStr, savedOrig, wantDnp, nextVal, nextSaved );
                        if( !wantDnp && nextVal.empty() )
                            nextVal = toUtf8( sym->GetLibId().GetLibItemName() );
                        setOrigValBackup( sym, nextSaved );
                        if( !nextVal.empty() )
                            sym->SetValueFieldText( wxString::FromUTF8( nextVal ), &curSheet );
                        sym->SetDNP( wantDnp, &curSheet );
                        sym->SetExcludedFromBOM( wantDnp, &curSheet );
                        sym->SetExcludedFromPosFiles( wantDnp, &curSheet );
                        reply["sync_dnp_ref"]   = toUtf8( sym->GetRef( &curSheet, false ) );
                        reply["sync_dnp_val"]   = wantDnp;
                        reply["sync_dnp_value"] = nextVal;
                    }
                    if( req.contains( "exclude_from_bom" ) && req["exclude_from_bom"].is_boolean() )
                        sym->SetExcludedFromBOM( req["exclude_from_bom"].get<bool>(), &curSheet );
                    if( req.contains( "exclude_from_sim" ) && req["exclude_from_sim"].is_boolean() )
                        sym->SetExcludedFromSim( req["exclude_from_sim"].get<bool>(), &curSheet );
                    if( req.contains( "exclude_from_pcb" ) && req["exclude_from_pcb"].is_boolean() )
                        sym->SetExcludedFromBoard( req["exclude_from_pcb"].get<bool>(), &curSheet );

                    if( req.contains( "set_field" ) && req["set_field"].is_object() )
                    {
                        const auto& sf = req["set_field"];
                        const std::string fn = sf.value( "name", std::string() );
                        if( !fn.empty() )
                        {
                            const wxString fnWx = wxString::FromUTF8( fn );
                            SCH_FIELD* fld = sym->GetField( fnWx );
                            if( !fld )
                            {
                                SCH_FIELD nf( sym, FIELD_T::USER, fnWx );
                                nf.SetVisible( sf.value( "visible", false ) );
                                if( sf.contains( "value" ) && sf["value"].is_string() )
                                    nf.SetText( wxString::FromUTF8( sf["value"].get<std::string>() ) );
                                sym->AddField( nf );
                            }
                            else
                            {
                                if( sf.contains( "value" ) && sf["value"].is_string() )
                                    fld->SetText( wxString::FromUTF8( sf["value"].get<std::string>() ) );
                                if( sf.contains( "visible" ) && sf["visible"].is_boolean() )
                                    fld->SetVisible( sf["visible"].get<bool>() );
                            }
                        }
                    }

                    commit.Push( wxString::FromUTF8( "属性面板修改原理图器件属性" ) );
                    OnModify();
                    RecalculateConnections( nullptr, GLOBAL_CLEANUP );
                    if( GetCanvas() && GetCanvas()->GetView() )
                    {
                        GetCanvas()->GetView()->Update( sym, KIGFX::ALL );
                        GetCanvas()->Refresh();
                    }
                    UpdateProperties();
                    reply["ok"] = true;
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_SYNC_COMPONENT_DNP:", 0 ) == 0 )
        {
            aHandled = true;
            const nlohmann::json req = nlohmann::json::parse( payload.substr( 27 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false }, { "updated", 0 } };

            if( m_schematic && req.is_object() )
            {
                const std::string targetRef = req.value( "ref", std::string() );
                const bool        wantDnp   = req.value( "dnp", false );
                const std::string hintValue = req.value( "orig_value", std::string() );

                if( !targetRef.empty() )
                {
                    const wxString targetRefWx = wxString::FromUTF8( targetRef );
                    const wxString origFldName = wxString::FromUTF8( lixteen::pcb::kLixteenOrigValueField );
                    SCH_SHEET_LIST allSheets   = m_schematic->BuildSheetListSortedByPageNumbers();
                    SCH_COMMIT     commit( this );
                    int            updated = 0;
                    std::string    finalVal;

                    for( const SCH_SHEET_PATH& sp : allSheets )
                    {
                        SCH_SCREEN* scr = sp.LastScreen();
                        if( !scr )
                            continue;
                        for( SCH_ITEM* item : scr->Items().OfType( SCH_SYMBOL_T ) )
                        {
                            auto* sym = static_cast<SCH_SYMBOL*>( item );
                            if( !sym || sym->IsPower() )
                                continue;
                            if( !sym->GetRef( &sp, false ).IsSameAs( targetRefWx, false ) )
                                continue;

                            commit.Modify( sym, scr );
                            const SCH_FIELD* curVf = sym->GetField( FIELD_T::VALUE );
                            const std::string curValStr = curVf ? toUtf8( curVf->GetText() ) : std::string();
                            std::string savedOrig;
                            if( const SCH_FIELD* of = sym->GetField( origFldName ) )
                                savedOrig = toUtf8( of->GetText() );
                            if( savedOrig.empty() && !hintValue.empty() && !lixteen::pcb::IsComponentValueMarkedNc( hintValue ) )
                                savedOrig = hintValue;

                            std::string nextVal;
                            std::string nextSaved;
                            lixteen::pcb::FormatValueForNcState( curValStr, savedOrig, wantDnp, nextVal, nextSaved );
                            if( !wantDnp && nextVal.empty() )
                                nextVal = toUtf8( sym->GetLibId().GetLibItemName() );

                            if( SCH_FIELD* of = sym->GetField( origFldName ) )
                            {
                                of->SetText( wxString::FromUTF8( nextSaved ) );
                                of->SetVisible( false );
                            }
                            else if( !nextSaved.empty() )
                            {
                                SCH_FIELD nf( sym, FIELD_T::USER, origFldName );
                                nf.SetText( wxString::FromUTF8( nextSaved ) );
                                nf.SetVisible( false );
                                sym->AddField( nf );
                            }

                            if( !nextVal.empty() )
                                sym->SetValueFieldText( wxString::FromUTF8( nextVal ), &sp );
                            sym->SetDNP( wantDnp, &sp );
                            sym->SetExcludedFromBOM( wantDnp, &sp );
                            sym->SetExcludedFromPosFiles( wantDnp, &sp );
                            finalVal = nextVal;
                            ++updated;

                            if( GetCanvas() && GetCanvas()->GetView() && scr == GetScreen() )
                                GetCanvas()->GetView()->Update( sym, KIGFX::ALL );
                        }
                    }

                    if( updated > 0 )
                    {
                        commit.Push( wxString::FromUTF8( "PCB 同步器件不贴装 (NC) 状态" ) );
                        OnModify();
                        if( GetCanvas() )
                            GetCanvas()->Refresh();
                        UpdateProperties();
                    }
                    reply["ok"]      = ( updated > 0 );
                    reply["updated"] = updated;
                    reply["value"]   = finalVal;
                    reply["dnp"]     = wantDnp;
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_GET_SYMBOL_PREVIEW_BY_REF:", 0 ) == 0 )
        {
            aHandled = true;
            const nlohmann::json req = nlohmann::json::parse( payload.substr( 34 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false } };

            if( m_schematic && req.is_object() )
            {
                const std::string targetRef = req.value( "ref", std::string() );
                if( !targetRef.empty() )
                {
                    EnsureSchGraphReady( this );
                    const wxString targetRefWx = wxString::FromUTF8( targetRef );
                    SCH_SHEET_LIST allSheets   = m_schematic->BuildSheetListSortedByPageNumbers();

                    SCH_SYMBOL*    foundSym = nullptr;
                    SCH_SHEET_PATH foundPath;
                    for( const SCH_SHEET_PATH& sp : allSheets )
                    {
                        SCH_SCREEN* scr = sp.LastScreen();
                        if( !scr )
                            continue;
                        for( SCH_ITEM* item : scr->Items().OfType( SCH_SYMBOL_T ) )
                        {
                            auto* sym = static_cast<SCH_SYMBOL*>( item );
                            if( !sym || sym->IsPower() )
                                continue;
                            if( sym->GetRef( &sp, false ).IsSameAs( targetRefWx, false ) )
                            {
                                foundSym  = sym;
                                foundPath = sp;
                                break;
                            }
                        }
                        if( foundSym )
                            break;
                    }

                    if( foundSym )
                    {
                        const int activeUnit = std::max( 1, foundSym->GetUnitSelection( &foundPath ) );
                        const int bodyStyle  = foundSym->GetBodyStyle();
                        const int unitCount  = std::max( 1, foundSym->GetUnitCount() );
                        LIB_SYMBOL* libSym   = foundSym->GetLibSymbolRef() ? foundSym->GetLibSymbolRef().get() : nullptr;

                        auto pinTypeZh = []( ELECTRICAL_PINTYPE t ) -> std::string
                        {
                            switch( t )
                            {
                            case ELECTRICAL_PINTYPE::PT_INPUT:         return "输入";
                            case ELECTRICAL_PINTYPE::PT_OUTPUT:        return "输出";
                            case ELECTRICAL_PINTYPE::PT_BIDI:          return "双向";
                            case ELECTRICAL_PINTYPE::PT_TRISTATE:      return "三态";
                            case ELECTRICAL_PINTYPE::PT_PASSIVE:       return "无源";
                            case ELECTRICAL_PINTYPE::PT_POWER_IN:      return "电源输入";
                            case ELECTRICAL_PINTYPE::PT_POWER_OUT:     return "电源输出";
                            case ELECTRICAL_PINTYPE::PT_OPENCOLLECTOR: return "开漏/集电极";
                            case ELECTRICAL_PINTYPE::PT_OPENEMITTER:   return "开射极";
                            case ELECTRICAL_PINTYPE::PT_NC:            return "悬空 NC";
                            default:                                   return "未指定";
                            }
                        };

                        // Collect live pin -> net mapping across all matching units of this reference
                        std::map<std::string, std::string> pinNetMap;
                        std::map<std::string, std::string> pinTypeMap;
                        for( const SCH_SHEET_PATH& sp : allSheets )
                        {
                            SCH_SCREEN* scr = sp.LastScreen();
                            if( !scr )
                                continue;
                            for( SCH_ITEM* item : scr->Items().OfType( SCH_SYMBOL_T ) )
                            {
                                auto* sym = static_cast<SCH_SYMBOL*>( item );
                                if( !sym || sym->IsPower() )
                                    continue;
                                if( !sym->GetRef( &sp, false ).IsSameAs( targetRefWx, false ) )
                                    continue;
                                for( SCH_PIN* pin : sym->GetPins( &sp ) )
                                {
                                    if( !pin )
                                        continue;
                                    const std::string pnum = toUtf8( pin->GetNumber() );
                                    pinTypeMap[pnum] = pinTypeZh( pin->GetType() );
                                    if( SCH_CONNECTION* conn = pin->Connection( &sp ) )
                                    {
                                        const std::string nn = toUtf8( conn->Name() );
                                        if( !nn.empty() )
                                            pinNetMap[pnum] = nn;
                                    }
                                }
                            }
                        }

                        nlohmann::json rectsArr = nlohmann::json::array();
                        nlohmann::json polysArr = nlohmann::json::array();
                        nlohmann::json circsArr = nlohmann::json::array();
                        nlohmann::json arcsArr  = nlohmann::json::array();
                        nlohmann::json pinsArr  = nlohmann::json::array();

                        auto fillCode = []( FILL_T fm ) -> int
                        {
                            if( fm == FILL_T::FILLED_WITH_BG_BODYCOLOR ) return 1;
                            if( fm == FILL_T::FILLED_SHAPE ) return 2;
                            return 0;
                        };

                        if( libSym )
                        {
                            for( const SCH_ITEM& li : libSym->GetDrawItems() )
                            {
                                const int itemUnit = li.GetUnit();
                                const int itemStyle = li.GetBodyStyle();
                                if( bodyStyle && itemStyle && itemStyle != bodyStyle )
                                    continue;

                                if( li.Type() == SCH_SHAPE_T )
                                {
                                    const auto& sh = static_cast<const SCH_SHAPE&>( li );
                                    const int fc = fillCode( sh.GetFillMode() );
                                    switch( sh.GetShape() )
                                    {
                                    case SHAPE_T::RECTANGLE:
                                    {
                                        const VECTOR2I s = sh.GetStart();
                                        const VECTOR2I e = sh.GetEnd();
                                        rectsArr.push_back( {
                                            { "x1", schIUScale.IUTomm( s.x ) },
                                            { "y1", -schIUScale.IUTomm( s.y ) },
                                            { "x2", schIUScale.IUTomm( e.x ) },
                                            { "y2", -schIUScale.IUTomm( e.y ) },
                                            { "fill", fc },
                                            { "unit", itemUnit },
                                        } );
                                        break;
                                    }
                                    case SHAPE_T::CIRCLE:
                                    {
                                        const VECTOR2I c = sh.GetCenter();
                                        circsArr.push_back( {
                                            { "cx", schIUScale.IUTomm( c.x ) },
                                            { "cy", -schIUScale.IUTomm( c.y ) },
                                            { "r", schIUScale.IUTomm( sh.GetRadius() ) },
                                            { "fill", fc },
                                            { "unit", itemUnit },
                                        } );
                                        break;
                                    }
                                    case SHAPE_T::ARC:
                                    {
                                        const VECTOR2I s = sh.GetStart();
                                        const VECTOR2I m = sh.GetArcMid();
                                        const VECTOR2I e = sh.GetEnd();
                                        arcsArr.push_back( {
                                            { "sx", schIUScale.IUTomm( s.x ) },
                                            { "sy", -schIUScale.IUTomm( s.y ) },
                                            { "mx", schIUScale.IUTomm( m.x ) },
                                            { "my", -schIUScale.IUTomm( m.y ) },
                                            { "ex", schIUScale.IUTomm( e.x ) },
                                            { "ey", -schIUScale.IUTomm( e.y ) },
                                            { "fill", fc },
                                            { "unit", itemUnit },
                                        } );
                                        break;
                                    }
                                    case SHAPE_T::SEGMENT:
                                    {
                                        const VECTOR2I s = sh.GetStart();
                                        const VECTOR2I e = sh.GetEnd();
                                        polysArr.push_back( {
                                            { "pts", { { schIUScale.IUTomm( s.x ), -schIUScale.IUTomm( s.y ) },
                                                       { schIUScale.IUTomm( e.x ), -schIUScale.IUTomm( e.y ) } } },
                                            { "fill", 0 },
                                            { "unit", itemUnit },
                                        } );
                                        break;
                                    }
                                    case SHAPE_T::POLY:
                                    {
                                        const auto& poly = sh.GetPolyShape();
                                        if( poly.OutlineCount() > 0 )
                                        {
                                            const auto& chain = poly.COutline( 0 );
                                            nlohmann::json pts = nlohmann::json::array();
                                            for( int pi = 0; pi < chain.PointCount(); ++pi )
                                            {
                                                const VECTOR2I pt = chain.CPoint( pi );
                                                pts.push_back( { schIUScale.IUTomm( pt.x ), -schIUScale.IUTomm( pt.y ) } );
                                            }
                                            if( chain.IsClosed() && chain.PointCount() >= 2 )
                                            {
                                                const VECTOR2I p0 = chain.CPoint( 0 );
                                                pts.push_back( { schIUScale.IUTomm( p0.x ), -schIUScale.IUTomm( p0.y ) } );
                                            }
                                            if( pts.size() >= 2 )
                                            {
                                                polysArr.push_back( {
                                                    { "pts", std::move( pts ) },
                                                    { "fill", fc },
                                                    { "unit", itemUnit },
                                                } );
                                            }
                                        }
                                        break;
                                    }
                                    default:
                                        break;
                                    }
                                }
                                else if( li.Type() == SCH_PIN_T )
                                {
                                    const auto& pin = static_cast<const SCH_PIN&>( li );
                                    const VECTOR2I pos = pin.GetPosition();
                                    double angDeg = 0.0;
                                    switch( pin.GetOrientation() )
                                    {
                                    case PIN_ORIENTATION::PIN_RIGHT: angDeg = 0.0;   break;
                                    case PIN_ORIENTATION::PIN_UP:    angDeg = 90.0;  break;
                                    case PIN_ORIENTATION::PIN_LEFT:  angDeg = 180.0; break;
                                    case PIN_ORIENTATION::PIN_DOWN:  angDeg = 270.0; break;
                                    default:                         angDeg = 0.0;   break;
                                    }
                                    const std::string pnum = toUtf8( pin.GetNumber() );
                                    const std::string pnam = toUtf8( pin.GetName() );
                                    auto itNet = pinNetMap.find( pnum );
                                    auto itTyp = pinTypeMap.find( pnum );
                                    pinsArr.push_back( {
                                        { "x", schIUScale.IUTomm( pos.x ) },
                                        { "y", -schIUScale.IUTomm( pos.y ) },
                                        { "ang", angDeg },
                                        { "len", schIUScale.IUTomm( pin.GetLength() ) },
                                        { "number", pnum },
                                        { "name", pnam },
                                        { "type", itTyp != pinTypeMap.end() ? itTyp->second : pinTypeZh( pin.GetType() ) },
                                        { "net", itNet != pinNetMap.end() ? itNet->second : std::string() },
                                        { "unit", std::max( 1, itemUnit ) },
                                        { "hidden", !pin.IsVisible() },
                                    } );
                                }
                            }
                        }

                        const SCH_FIELD* vf = foundSym->GetField( FIELD_T::VALUE );
                        const std::string valStr = vf ? toUtf8( vf->GetText() ) : std::string();
                        const bool valNc = lixteen::pcb::IsComponentValueMarkedNc( valStr );

                        reply["ok"]             = true;
                        reply["ref"]            = toUtf8( foundSym->GetRef( &foundPath, false ) );
                        reply["value"]          = valStr;
                        reply["lib_id"]         = toUtf8( foundSym->GetLibId().Format() );
                        reply["unit"]           = activeUnit;
                        reply["unit_count"]     = unitCount;
                        reply["dnp"]            = foundSym->GetDNP( &foundPath ) || valNc;
                        reply["dnp_from_nc"]    = valNc;
                        reply["hide_pin_names"] = libSym ? !libSym->GetShowPinNames() : false;
                        reply["hide_pin_nums"]  = libSym ? !libSym->GetShowPinNumbers() : false;
                        reply["rects"]          = std::move( rectsArr );
                        reply["polylines"]      = std::move( polysArr );
                        reply["circles"]        = std::move( circsArr );
                        reply["arcs"]           = std::move( arcsArr );
                        reply["pins"]           = std::move( pinsArr );
                    }
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload == "LIXTEEN_QUERY_SCH_PREFS" )
        {
            aHandled = true;
            nlohmann::json reply;
            reply["ok"] = false;
            if( EESCHEMA_SETTINGS* cfg = eeconfig() )
            {
                auto* winCfg = GetWindowSettings( cfg );
                reply["ok"] = true;
                reply["default_font"] = toUtf8( cfg->m_Appearance.default_font );
                reply["show_page_limits"] = cfg->m_Appearance.show_page_limits;
                reply["show_hidden_pins"] = cfg->m_Appearance.show_hidden_pins;
                reply["show_hidden_fields"] = cfg->m_Appearance.show_hidden_fields;
                reply["show_directive_labels"] = cfg->m_Appearance.show_directive_labels;
                reply["show_pin_alt_icons"] = cfg->m_Appearance.show_pin_alt_icons;
                reply["footprint_preview"] = cfg->m_Appearance.footprint_preview;
                reply["show_erc_errors"] = cfg->m_Appearance.show_erc_errors;
                reply["show_erc_warnings"] = cfg->m_Appearance.show_erc_warnings;
                reply["show_erc_exclusions"] = cfg->m_Appearance.show_erc_exclusions;
                reply["line_mode"] = cfg->m_Drawing.line_mode;
                reply["auto_start_wires"] = cfg->m_Drawing.auto_start_wires;
                reply["drag_is_move"] = cfg->m_Input.drag_is_move;
                reply["esc_clears_net_highlight"] = cfg->m_Input.esc_clears_net_highlight;
                reply["allow_unconstrained_pin_swaps"] = cfg->m_Input.allow_unconstrained_pin_swaps;
                cfg->SanitizeDrawingMilFields();
                reply["autoplace_enable"] = cfg->m_AutoplaceFields.enable;
                reply["autoplace_align"] = cfg->m_AutoplaceFields.align_to_grid;
                // EESCHEMA_SETTINGS::m_Drawing stores these dimensions directly in integer MILS.
                reply["repeat_offset_x_mil"] = cfg->m_Drawing.default_repeat_offset_x;
                reply["repeat_offset_y_mil"] = cfg->m_Drawing.default_repeat_offset_y;
                reply["repeat_label_inc"] = cfg->m_Drawing.repeat_label_increment;
                reply["junction_size_choice"] = cfg->m_Drawing.junction_size_choice;
                reply["default_junction_size_mil"] = cfg->m_Drawing.default_junction_size;
                reply["hop_over_size_choice"] = cfg->m_Drawing.hop_over_size_choice;
                reply["default_text_size_mil"] = cfg->m_Drawing.default_text_size;
                reply["default_wire_thickness_mil"] = cfg->m_Drawing.default_wire_thickness;
                reply["default_bus_thickness_mil"] = cfg->m_Drawing.default_bus_thickness;
                reply["new_power_symbols"] = static_cast<int>( cfg->m_Drawing.new_power_symbols );
                reply["field_names"] = toUtf8( cfg->m_Drawing.field_names );
                reply["color_theme"] = toUtf8( cfg->m_ColorTheme );
                if( winCfg )
                {
                    reply["grid_show"] = winCfg->grid.show;
                    reply["grid_style"] = winCfg->grid.style;
                }
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_APPLY_SCH_PREFS:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply;
            reply["ok"] = false;
            const nlohmann::json req = nlohmann::json::parse(
                    payload.substr( sizeof( "LIXTEEN_APPLY_SCH_PREFS:" ) - 1 ), nullptr, false );
            if( req.is_object() && eeconfig() )
            {
                EESCHEMA_SETTINGS* cfg = eeconfig();
                if( req.contains( "default_font" ) && req["default_font"].is_string() )
                    cfg->m_Appearance.default_font = wxString::FromUTF8( req["default_font"].get<std::string>() );
                if( req.contains( "show_page_limits" ) )
                    cfg->m_Appearance.show_page_limits = req["show_page_limits"].get<bool>();
                if( req.contains( "show_hidden_pins" ) )
                    cfg->m_Appearance.show_hidden_pins = req["show_hidden_pins"].get<bool>();
                if( req.contains( "show_hidden_fields" ) )
                    cfg->m_Appearance.show_hidden_fields = req["show_hidden_fields"].get<bool>();
                if( req.contains( "show_directive_labels" ) )
                    cfg->m_Appearance.show_directive_labels = req["show_directive_labels"].get<bool>();
                if( req.contains( "show_pin_alt_icons" ) )
                    cfg->m_Appearance.show_pin_alt_icons = req["show_pin_alt_icons"].get<bool>();
                if( req.contains( "footprint_preview" ) )
                    cfg->m_Appearance.footprint_preview = req["footprint_preview"].get<bool>();
                if( req.contains( "show_erc_errors" ) )
                    cfg->m_Appearance.show_erc_errors = req["show_erc_errors"].get<bool>();
                if( req.contains( "show_erc_warnings" ) )
                    cfg->m_Appearance.show_erc_warnings = req["show_erc_warnings"].get<bool>();
                if( req.contains( "show_erc_exclusions" ) )
                    cfg->m_Appearance.show_erc_exclusions = req["show_erc_exclusions"].get<bool>();
                if( req.contains( "line_mode" ) )
                    cfg->m_Drawing.line_mode = std::clamp( req["line_mode"].get<int>(), 0, 2 );
                if( req.contains( "auto_start_wires" ) )
                    cfg->m_Drawing.auto_start_wires = req["auto_start_wires"].get<bool>();
                if( req.contains( "drag_is_move" ) )
                    cfg->m_Input.drag_is_move = req["drag_is_move"].get<bool>();
                if( req.contains( "esc_clears_net_highlight" ) )
                    cfg->m_Input.esc_clears_net_highlight = req["esc_clears_net_highlight"].get<bool>();
                if( req.contains( "allow_unconstrained_pin_swaps" ) )
                    cfg->m_Input.allow_unconstrained_pin_swaps = req["allow_unconstrained_pin_swaps"].get<bool>();
                if( req.contains( "autoplace_enable" ) )
                    cfg->m_AutoplaceFields.enable = req["autoplace_enable"].get<bool>();
                if( req.contains( "autoplace_align" ) )
                    cfg->m_AutoplaceFields.align_to_grid = req["autoplace_align"].get<bool>();
                // EESCHEMA_SETTINGS::m_Drawing stores these dimensions directly in integer MILS (NOT IU).
                if( req.contains( "repeat_offset_x_mil" ) )
                    cfg->m_Drawing.default_repeat_offset_x = std::clamp( KiROUND( req["repeat_offset_x_mil"].get<double>() ), -2000, 2000 );
                if( req.contains( "repeat_offset_y_mil" ) )
                    cfg->m_Drawing.default_repeat_offset_y = std::clamp( KiROUND( req["repeat_offset_y_mil"].get<double>() ), -2000, 2000 );
                if( req.contains( "repeat_label_inc" ) )
                    cfg->m_Drawing.repeat_label_increment = req["repeat_label_inc"].get<int>();
                if( req.contains( "junction_size_choice" ) )
                    cfg->m_Drawing.junction_size_choice = std::clamp( req["junction_size_choice"].get<int>(), 0, 5 );
                if( req.contains( "default_junction_size_mil" ) )
                    cfg->m_Drawing.default_junction_size = std::clamp( KiROUND( req["default_junction_size_mil"].get<double>() ), 0, 200 );
                if( req.contains( "hop_over_size_choice" ) )
                    cfg->m_Drawing.hop_over_size_choice = std::clamp( req["hop_over_size_choice"].get<int>(), 0, 4 );
                if( req.contains( "default_text_size_mil" ) )
                    cfg->m_Drawing.default_text_size = std::clamp( KiROUND( req["default_text_size_mil"].get<double>() ), 15, 250 );
                if( req.contains( "default_wire_thickness_mil" ) )
                    cfg->m_Drawing.default_wire_thickness = std::clamp( KiROUND( req["default_wire_thickness_mil"].get<double>() ), 1, 100 );
                if( req.contains( "default_bus_thickness_mil" ) )
                    cfg->m_Drawing.default_bus_thickness = std::clamp( KiROUND( req["default_bus_thickness_mil"].get<double>() ), 2, 150 );
                cfg->SanitizeDrawingMilFields();
                Schematic().Settings().m_DefaultTextSize = schIUScale.MilsToIU( cfg->m_Drawing.default_text_size );
                Schematic().Settings().m_DefaultLineWidth = schIUScale.MilsToIU( cfg->m_Drawing.default_line_thickness );
                if( req.contains( "new_power_symbols" ) )
                    cfg->m_Drawing.new_power_symbols = static_cast<POWER_SYMBOLS>( std::clamp( req["new_power_symbols"].get<int>(), 0, 2 ) );
                if( req.contains( "field_names" ) && req["field_names"].is_string() )
                    cfg->m_Drawing.field_names = wxString::FromUTF8( req["field_names"].get<std::string>() );
                if( req.contains( "color_theme" ) && req["color_theme"].is_string() )
                {
                    const std::string ct = req["color_theme"].get<std::string>();
                    if( !ct.empty() )
                        cfg->m_ColorTheme = wxString::FromUTF8( ct );
                }
                if( auto* winCfg = GetWindowSettings( cfg ) )
                {
                    if( req.contains( "grid_show" ) )
                        winCfg->grid.show = req["grid_show"].get<bool>();
                    if( req.contains( "grid_style" ) )
                        winCfg->grid.style = std::clamp( req["grid_style"].get<int>(), 0, 2 );
                }
                Pgm().GetSettingsManager().Save( cfg );
                CommonSettingsChanged( 0 );
                if( GetCanvas() )
                {
                    GetCanvas()->Refresh();
                }
                reply["ok"] = true;
            }
            payload = reply.dump();
            break;
        }

        break;
    } while( false );
}
