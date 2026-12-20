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
#include <lixteen/ai/design_evidence.h>
#include <lixteen/kicad_wb_gal_beacon.h>
#include <lixteen/contracts/cross_probe_contract.h>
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

void SCH_EDIT_FRAME::lixteenHandleSchInspectorToolbarMail( std::string& payload, bool& aHandled )
{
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

        if( payload == "LIXTEEN_SYNC_THEME:dark" || payload == "LIXTEEN_SYNC_THEME:light"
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
                        cfg->m_Appearance.default_font = KIFONT::FONT::GetPreferredDefaultFontName();

                    if( KIGFX::GAL* gal = canvas->GetGAL() )
                    {
                        if( cs )
                        {
                            gal->SetGridColor( cs->GetColor( LAYER_SCHEMATIC_GRID ) );
                            gal->SetAxesColor( cs->GetColor( LAYER_SCHEMATIC_GRID_AXES ) );
                        }
                    }

                    if( payload == "LIXTEEN_SYNC_PREFS" )
                    {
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

        if( payload == "LIXTEEN_CLEAR_SCH_ERC" )
        {
            aHandled = true;
            if( m_schematic )
            {
                if( SCH_SCREEN* screen = GetScreen(); screen && GetCanvas() && GetCanvas()->GetView() )
                {
                    for( SCH_ITEM* marker : screen->Items().OfType( SCH_MARKER_T ) )
                        GetCanvas()->GetView()->Remove( marker );
                }
                SCH_SCREENS screens( m_schematic->Root() );
                screens.DeleteAllMarkers( MARKER_BASE::MARKER_ERC, false );
                OnModify();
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
                    { "title", toUtf8( tb.GetTitle() ) },
                    { "rev", toUtf8( tb.GetRevision() ) },
                    { "company", toUtf8( tb.GetCompany() ) },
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
                        { "font_size_mm", schIUScale.IUTomm( fld->GetSchTextSize() ) },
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

                SCH_SYMBOL* singleSym = nullptr;
                if( !reply.value( "is_single_field", false ) )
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

                    reply["dnp"]              = singleSym->GetDNP( &curSheet );
                    reply["exclude_from_bom"] = singleSym->GetExcludedFromBOM( &curSheet );
                    reply["exclude_from_sim"] = singleSym->GetExcludedFromSim( &curSheet );
                    reply["exclude_from_pcb"] = singleSym->GetExcludedFromBoard( &curSheet );

                    const SCH_FIELD* rf = singleSym->GetField( FIELD_T::REFERENCE );
                    const SCH_FIELD* vf = singleSym->GetField( FIELD_T::VALUE );
                    const SCH_FIELD* ff = singleSym->GetField( FIELD_T::FOOTPRINT );
                    const SCH_FIELD* df = singleSym->GetField( FIELD_T::DATASHEET );
                    const SCH_FIELD* ds = singleSym->GetField( FIELD_T::DESCRIPTION );
                    reply["ref_visible"]       = rf ? rf->IsVisible() : true;
                    reply["value"]             = vf ? toUtf8( vf->GetText() ) : std::string();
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
                            fname == "ki_locked" )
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

                if( req.value( "target", std::string() ) == "page" )
                {
                    if( req.value( "open_page_setup_dialog", false ) )
                    {
                        if( m_toolManager )
                            m_toolManager->PostAction( ACTIONS::pageSettings );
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

                    if( req.contains( "title" ) || req.contains( "rev" ) || req.contains( "company" ) )
                    {
                        if( SCH_SCREEN* scr = GetScreen() )
                        {
                            TITLE_BLOCK tb = scr->GetTitleBlock();
                            if( req.contains( "title" ) && req["title"].is_string() )
                                tb.SetTitle( wxString::FromUTF8( req["title"].get<std::string>() ) );
                            if( req.contains( "rev" ) && req["rev"].is_string() )
                                tb.SetRevision( wxString::FromUTF8( req["rev"].get<std::string>() ) );
                            if( req.contains( "company" ) && req["company"].is_string() )
                                tb.SetCompany( wxString::FromUTF8( req["company"].get<std::string>() ) );
                            scr->SetTitleBlock( tb );
                            OnModify();
                            OnPageSettingsChange();
                            changed = true;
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
                        const wxString tWx = wxString::FromUTF8( req["text"].get<std::string>() );
                        if( sym && selFld->GetId() == FIELD_T::VALUE )
                            sym->SetValueFieldText( tWx, &curSheet );
                        else if( sym && selFld->GetId() == FIELD_T::REFERENCE && !tWx.IsEmpty() )
                            sym->SetRef( &curSheet, tWx );
                        else if( sym && selFld->GetId() == FIELD_T::FOOTPRINT )
                            sym->SetFootprintFieldText( tWx );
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
                    if( req.contains( "font_size_mm" ) && req["font_size_mm"].is_number() )
                    {
                        const double szMm = std::clamp( req["font_size_mm"].get<double>(), 0.4, 25.0 );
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
                    if( req.contains( "value" ) && req["value"].is_string() )
                    {
                        sym->SetValueFieldText( wxString::FromUTF8( req["value"].get<std::string>() ), &curSheet );
                    }
                    if( req.contains( "value_visible" ) && req["value_visible"].is_boolean() )
                    {
                        if( SCH_FIELD* vf = sym->GetField( FIELD_T::VALUE ) )
                            vf->SetVisible( req["value_visible"].get<bool>() );
                    }
                    if( req.contains( "footprint" ) && req["footprint"].is_string() )
                    {
                        sym->SetFootprintFieldText( wxString::FromUTF8( req["footprint"].get<std::string>() ) );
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
                        sym->SetDNP( req["dnp"].get<bool>(), &curSheet );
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

        break;
    } while( false );
}
