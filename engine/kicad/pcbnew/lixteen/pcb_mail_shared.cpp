#include "pcb_mail_shared.h"
#include <wx/tokenzr.h>
#include <board.h>
#include <board_commit.h>
#include <board_design_settings.h>
#include <connectivity/connectivity_data.h>
#include <fmt.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <pcb_group.h>
#include <zone.h>
#include <collectors.h>
#include <eda_dde.h>
#include <kiface_base.h>
#include <kiway_mail.h>
#include <string_utils.h>
#include <netlist_reader/pcb_netlist.h>
#include <netlist_reader/board_netlist_updater.h>
#include <gal/graphics_abstraction_layer.h>
#include <gal/painter.h>
#include <font/font.h>
#include <pcb_edit_frame.h>
#include <lixteen/sch/sch_titleblock_engine.h>
#include <router/router_tool.h>
#include <router/pns_router.h>
#include <router/pns_kicad_iface.h>
#include <router/pns_line_placer.h>
#include <router/pns_line.h>
#include <router/pns_segment.h>
#include <pcb_painter.h>
#include <pcbnew_settings.h>
#include <render_settings.h>
#include <richio.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_grid_helper.h>
#include <tools/pcb_selection_tool.h>
#include <router/pns_drag_algo.h>
#include <trace_helpers.h>
#include <netlist_reader/netlist_reader.h>
#include <widgets/pcb_design_block_pane.h>
#include <widgets/appearance_controls.h>
#include <widgets/panel_selection_filter.h>
#include <widgets/kistatusbar.h>
#include <project_pcb.h>
#include <footprint_library_adapter.h>
#include <pcb_io/pcb_io_mgr.h>
#include <pgm_base.h>
#include <settings/color_settings.h>
#include <settings/settings_manager.h>
#include <libraries/library_manager.h>
#include <libraries/library_table.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <base_units.h>
#include <class_draw_panel_gal.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_marker.h>
#include <pcb_dimension.h>
#include <pcb_shape.h>
#include <pcb_text.h>
#include <gr_text.h>
#include <view/view.h>
#include <preview_items/ruler_item.h>
#include "../lixteen_pcb_text_runtime.h"
#include <progress_reporter.h>
#include <lixteen/agent/agent_core.h>
#include <drc/drc_engine.h>
#include <drc/drc_item.h>
#include <tools/board_editor_control.h>
#include <tools/drc_tool.h>
#include <tools/zone_filler_tool.h>
#include <zone_filler.h>
#include <zones.h>
#include <kiplatform/ui.h>
#include <lixteen_theme_bridge.h>
#include <tool/action_menu.h>
#include <tool/tool_menu.h>
#include <netclass.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <reporter.h>
#include <geometry/corner_strategy.h>
#include <wx/bitmap.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <view/view_controls.h>
#include <pcbplot.h>
#include <pcb_plotter.h>
#include <3d_viewer/eda_3d_viewer_frame.h>
#include <plotters/plotter_gerber.h>
#include <plotters/plotters_pslike.h>
#include <exporters/gendrill_excellon_writer.h>
#include <exporters/gerber_jobfile_writer.h>
#include <exporters/step/exporter_step.h>
#include <convert_basic_shapes_to_polygon.h>
#include <wildcards_and_files_ext.h>
#include <json_common.h>
#include <filesystem>
#include <lixteen/agent/pcb_synthesis.h>
#include <lixteen/contracts/cross_probe_contract.h>
#include <lixteen/fab/smt_rotation_db.h>
#include <lixteen/pcb/component_dnp_policy.h>
#include <lixteen/agent/sch_synthesis.h>
#include <lixteen/cad/efficiency_ops.h>
#include <lixteen/pcb/stackup_impedance.h>
#include <lixteen/sim/sim_types.h>
#include <view/view_overlay.h>
#include <unordered_map>
#include <board_stackup_manager/panel_board_stackup.h>
#include <board_stackup_manager/stackup_predefined_prms.h>
#include <import_gfx/dxf_import_plugin.h>
#include <import_gfx/graphics_import_mgr.h>
#include <import_gfx/graphics_importer_pcbnew.h>
#include <locale_io.h>
#include <lixteen/ai/design_evidence.h>
#include <lixteen/kicad_wb_gal_beacon.h>
#include <lixteen/workbench/messages_model.h>
#include <dialog_board_setup.h>
#include <dialogs/panel_setup_rules.h>
#include <dialogs/panel_setup_severities.h>
#include <dialogs/panel_setup_netclasses.h>
#include <lixteen_impedance_bridge.h>
#include <lixteen_pcb_impedance_sync.h>
#include <widgets/wx_treebook.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

namespace lixteen::pcb_mail
{
std::unordered_map<const PCB_EDIT_FRAME*, LixteenPcbSimOverlayState>& GetLixteenSimOverlays()
{
    static std::unordered_map<const PCB_EDIT_FRAME*, LixteenPcbSimOverlayState> s_map;
    return s_map;
}

std::string PcbUtf8( const wxString& aStr )
{
    const wxScopedCharBuffer buf = aStr.ToUTF8();
    return buf ? std::string( buf.data(), buf.length() ) : std::string();
}

nlohmann::json CollectPcbFabComponentsJson( BOARD* aBoard, const VECTOR2I& aAuxOrigin )
{
    nlohmann::json components = nlohmann::json::array();

    if( !aBoard )
        return components;

    for( FOOTPRINT* fp : aBoard->Footprints() )
    {
        if( !fp )
            continue;

        std::string lcscPart;
        std::string mpnStr;
        std::string mfrStr;
        std::string specsStr;
        std::string origValBackup;
        PCB_FIELD*  origValField = nullptr;

        const std::string kOrigKeyLow = []()
        {
            std::string k( lixteen::pcb::kLixteenOrigValueField );
            for( char& ch : k )
                ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );
            return k;
        }();

        for( PCB_FIELD* fld : fp->GetFields() )
        {
            if( !fld )
                continue;

            std::string fName = PcbUtf8( fld->GetName() );
            for( char& ch : fName )
                ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );

            const std::string fVal = PcbUtf8( fld->GetText() );
            if( fName == kOrigKeyLow )
            {
                origValField  = fld;
                origValBackup = fVal;
                continue;
            }
            if( fVal.empty() )
                continue;

            if( lcscPart.empty()
                && ( fName == "lcsc" || fName == "lcsc part" || fName == "lcsc part #"
                     || fName == "lcsc_part" || fName == "jlc" || fName == "jlc_part" ) )
            {
                lcscPart = fVal;
            }
            else if( mpnStr.empty()
                     && ( fName == "mpn" || fName == "manufacturer part"
                          || fName == "manufacturer_part_number" || fName == "part number"
                          || fName == "mfr_part" ) )
            {
                mpnStr = fVal;
            }
            else if( mfrStr.empty()
                     && ( fName == "manufacturer" || fName == "mfr" || fName == "brand"
                          || fName == "品牌" || fName == "厂商" ) )
            {
                mfrStr = fVal;
            }
            else if( specsStr.empty()
                     && ( fName == "specs" || fName == "specification"
                          || fName == "规格" || fName == "参数" ) )
            {
                specsStr = fVal;
            }
        }

        const int         attrs  = fp->GetAttributes();
        const VECTOR2I    fpPos  = fp->GetPosition();
        const std::string valStr = PcbUtf8( fp->GetValue() );
        const bool        valNc  = lixteen::pcb::IsComponentValueMarkedNc( valStr );

        // Compute true SMD pick-and-place nozzle center (excluding NPTH / unnumbered mechanical holes)
        std::vector<lixteen::fab::SmdPadGeomMm> padGeoms;
        padGeoms.reserve( fp->Pads().size() );
        for( const PAD* pad : fp->Pads() )
        {
            if( !pad )
                continue;
            const PAD_ATTRIB pattr = pad->GetAttribute();
            const VECTOR2I   pPos  = pad->GetPosition();
            const VECTOR2I   pSize = pad->GetSize( fp->GetLayer() == B_Cu ? B_Cu : F_Cu );
            lixteen::fab::SmdPadGeomMm pg;
            pg.center_x_mm  = pcbIUScale.IUTomm( pPos.x - aAuxOrigin.x );
            pg.center_y_mm  = pcbIUScale.IUTomm( pPos.y - aAuxOrigin.y );
            pg.size_x_mm    = pcbIUScale.IUTomm( pSize.x );
            pg.size_y_mm    = pcbIUScale.IUTomm( pSize.y );
            pg.rotation_deg = pad->GetOrientation().AsDegrees();
            pg.is_smd       = ( pattr == PAD_ATTRIB::SMD || pattr == PAD_ATTRIB::CONN );
            pg.is_npth_mech = ( pattr == PAD_ATTRIB::NPTH );
            pg.pin_number   = PcbUtf8( pad->GetNumber() );
            padGeoms.push_back( std::move( pg ) );
        }
        const lixteen::fab::Point2DMm anchorMm{
            pcbIUScale.IUTomm( fpPos.x - aAuxOrigin.x ),
            pcbIUScale.IUTomm( fpPos.y - aAuxOrigin.y )
        };
        const lixteen::fab::Point2DMm pickCenter =
            lixteen::fab::ComputeSmdPadCentroidMm( padGeoms, anchorMm );

        // Prevent one-way FP_DNP latching when schematic is not loaded:
        // - If Value is currently marked NC/DNP, effective DNP/BOM/POS exclusion is true.
        // - If Value was previously marked NC (leaving non-empty Lixteen_OrigValue + latched FP_DNP)
        //   and later edited back to a real electrical value without schematic sync, unlatch FP_DNP!
        bool effDnp     = fp->IsDNP();
        bool effExclBom = ( attrs & FP_EXCLUDE_FROM_BOM ) != 0;
        bool effExclPos = ( attrs & FP_EXCLUDE_FROM_POS_FILES ) != 0;
        if( valNc )
        {
            effDnp     = true;
            effExclBom = true;
            effExclPos = true;
        }
        else if( !origValBackup.empty() && effDnp )
        {
            effDnp     = false;
            effExclBom = false;
            effExclPos = false;
            fp->SetDNP( false );
            fp->SetExcludedFromBOM( false );
            fp->SetExcludedFromPosFiles( false );
            if( origValField )
                origValField->SetText( wxEmptyString );
        }

        components.push_back( {
            { "ref", PcbUtf8( fp->GetReference() ) },
            { "value", valStr },
            { "footprint", PcbUtf8( fp->GetFPID().Format() ) },
            { "lcsc_part", lcscPart },
            { "mpn", mpnStr },
            { "manufacturer", mfrStr },
            { "specs", specsStr },
            { "layer", ( fp->GetLayer() == B_Cu ) ? "B.Cu" : "F.Cu" },
            { "x_mm", pickCenter.x },
            { "y_mm", pickCenter.y },
            { "anchor_x_mm", anchorMm.x },
            { "anchor_y_mm", anchorMm.y },
            { "rotation_deg", fp->GetOrientationDegrees() },
            { "is_smd", ( attrs & FP_SMD ) != 0 },
            { "is_tht", ( attrs & FP_THROUGH_HOLE ) != 0 },
            { "dnp", effDnp },
            { "exclude_from_bom", effExclBom },
            { "exclude_from_pos", effExclPos },
        } );
    }

    return components;
}

std::unordered_set<const PCB_EDIT_FRAME*>& LixteenAutoHighlightedPcbFrames()
{
    static std::unordered_set<const PCB_EDIT_FRAME*> s_frames;
    return s_frames;
}

BOX2I ComputePcbTightFocusBBox( const BOARD_ITEM* aItem )
{
    if( !aItem )
        return BOX2I();

    if( aItem->Type() == PCB_FOOTPRINT_T )
        return static_cast<const FOOTPRINT*>( aItem )->GetTightHighlightBoundingBox();

    return aItem->GetBoundingBox();
}


BOX2I PadPcbZoomBox( const BOX2I& aBox )
{
    BOX2I out = aBox;
    out.Normalize();
    const int minSpan = pcbIUScale.mmToIU( 6.0 );
    const int pad     = pcbIUScale.mmToIU( 1.2 );
    out.Inflate( pad, pad );

    if( out.GetWidth() < minSpan )
    {
        const int extra = ( minSpan - out.GetWidth() ) / 2;
        out.Inflate( extra, 0 );
    }

    if( out.GetHeight() < minSpan )
    {
        const int extra = ( minSpan - out.GetHeight() ) / 2;
        out.Inflate( 0, extra );
    }

    return out;
}

NETINFO_ITEM* FindPcbNetFlexible( BOARD* aBoard, const wxString& aNetName )
{
    if( !aBoard || aNetName.IsEmpty() )
        return nullptr;

    if( NETINFO_ITEM* exact = aBoard->FindNet( aNetName ) )
        return exact;

    wxString needle = aNetName;

    if( needle.StartsWith( wxS( "/" ) ) )
        needle = needle.Mid( 1 );

    for( NETINFO_ITEM* ni : aBoard->GetNetInfo() )
    {
        if( !ni || ni->GetNetCode() <= 0 )
            continue;

        if( ni->GetNetname().IsSameAs( aNetName, false )
            || ni->GetShortNetname().IsSameAs( needle, false ) )
        {
            return ni;
        }
    }

    return nullptr;
}

void EnsurePcbItemLayersVisible( PCB_EDIT_FRAME* aFrame, BOARD_ITEM* aItem )
{
    if( !aFrame || !aItem || !aFrame->GetBoard() )
        return;

    BOARD*               board = aFrame->GetBoard();
    APPEARANCE_CONTROLS* ap    = aFrame->GetAppearancePanel();

    auto showLayer = [&]( PCB_LAYER_ID aLayer )
    {
        if( aLayer >= PCBNEW_LAYER_ID_START && aLayer < PCB_LAYER_ID_COUNT
            && !board->IsLayerVisible( aLayer ) )
        {
            if( ap )
            {
                ap->SetLayerVisible( aLayer, true );
            }
            else
            {
                LSET vis = board->GetVisibleLayers();
                vis.set( aLayer );
                board->SetVisibleLayers( vis );
            }
        }
    };

    if( aItem->Type() == PCB_FOOTPRINT_T )
    {
        FOOTPRINT* fp = static_cast<FOOTPRINT*>( aItem );
        showLayer( fp->GetLayer() );
        showLayer( fp->IsFlipped() ? B_Cu : F_Cu );
    }
    else if( aItem->Type() == PCB_FIELD_T )
    {
        if( FOOTPRINT* fp = dynamic_cast<FOOTPRINT*>( aItem->GetParent() ) )
        {
            showLayer( fp->GetLayer() );
            showLayer( fp->IsFlipped() ? B_Cu : F_Cu );
        }
        showLayer( aItem->GetLayer() );
    }
    else if( aItem->Type() == PCB_PAD_T )
    {
        PAD* pad = static_cast<PAD*>( aItem );
        const LSET cu = pad->GetLayerSet() & LSET::AllCuMask();
        for( PCB_LAYER_ID lid : cu.CuStack() )
            showLayer( lid );
    }
    else if( aItem->Type() == PCB_ZONE_T )
    {
        ZONE* zone = static_cast<ZONE*>( aItem );
        const LSET cu = zone->GetLayerSet() & LSET::AllCuMask();
        for( PCB_LAYER_ID lid : cu.CuStack() )
            showLayer( lid );
    }
    else if( aItem->Type() == PCB_VIA_T )
    {
        PCB_VIA* via = static_cast<PCB_VIA*>( aItem );
        const LSET cu = via->GetLayerSet() & LSET::AllCuMask();
        if( cu.any() )
        {
            for( PCB_LAYER_ID lid : cu.CuStack() )
                showLayer( lid );
        }
        else
        {
            showLayer( F_Cu );
            showLayer( B_Cu );
        }
    }
    else
    {
        showLayer( aItem->GetLayer() );
    }
}

PCB_LAYER_ID ResolvePreferredPcbActiveLayer( BOARD* aBoard, const std::vector<BOARD_ITEM*>& aItems )
{
    if( !aBoard || aItems.empty() )
        return UNDEFINED_LAYER;

    const LSET enabledCu = aBoard->GetEnabledLayers() & LSET::AllCuMask();
    if( enabledCu.none() )
        return UNDEFINED_LAYER;

    std::unordered_map<int, int> weights;
    auto addWeight = [&]( PCB_LAYER_ID aLayer, int aWeight )
    {
        if( IsCopperLayer( aLayer ) && enabledCu[aLayer] )
            weights[static_cast<int>( aLayer )] += aWeight;
    };

    for( BOARD_ITEM* bi : aItems )
    {
        if( !bi )
            continue;

        switch( bi->Type() )
        {
        case PCB_FOOTPRINT_T:
        {
            FOOTPRINT* fp = static_cast<FOOTPRINT*>( bi );
            addWeight( fp->IsFlipped() ? B_Cu : F_Cu, 10 );
            break;
        }
        case PCB_FIELD_T:
        {
            if( FOOTPRINT* fp = dynamic_cast<FOOTPRINT*>( bi->GetParent() ) )
                addWeight( fp->IsFlipped() ? B_Cu : F_Cu, 10 );
            break;
        }
        case PCB_PAD_T:
        {
            PAD*       pad = static_cast<PAD*>( bi );
            const LSET padCu = pad->GetLayerSet() & enabledCu;
            if( padCu.count() == 1 )
            {
                addWeight( padCu.Seq().front(), 8 );
            }
            else if( FOOTPRINT* fp = pad->GetParentFootprint() )
            {
                addWeight( fp->IsFlipped() ? B_Cu : F_Cu, 6 );
            }
            else if( padCu.any() )
            {
                addWeight( padCu.Seq().front(), 4 );
            }
            break;
        }
        case PCB_TRACE_T:
        case PCB_ARC_T:
            addWeight( bi->GetLayer(), 5 );
            break;
        case PCB_ZONE_T:
        {
            ZONE*      zone = static_cast<ZONE*>( bi );
            const LSET zCu  = zone->GetLayerSet() & enabledCu;
            for( PCB_LAYER_ID lid : zCu.CuStack() )
                addWeight( lid, 2 );
            break;
        }
        default:
            if( IsCopperLayer( bi->GetLayer() ) )
                addWeight( bi->GetLayer(), 3 );
            break;
        }
    }

    PCB_LAYER_ID bestLayer  = UNDEFINED_LAYER;
    int          bestWeight = 0;
    for( const auto& [lidInt, w] : weights )
    {
        const PCB_LAYER_ID lid = static_cast<PCB_LAYER_ID>( lidInt );
        if( w > bestWeight || ( w == bestWeight && bestLayer == F_Cu && lid == B_Cu ) )
        {
            bestWeight = w;
            bestLayer  = lid;
        }
    }
    return bestLayer;
}

void ActivatePcbLayerForJump( PCB_EDIT_FRAME* aFrame, PCB_LAYER_ID aLayer )
{
    if( !aFrame || !aFrame->GetBoard() || !IsCopperLayer( aLayer ) )
        return;

    BOARD* board = aFrame->GetBoard();
    if( !board->GetEnabledLayers()[aLayer] )
        return;

    APPEARANCE_CONTROLS* ap = aFrame->GetAppearancePanel();
    if( !board->IsLayerVisible( aLayer ) )
    {
        if( ap )
        {
            ap->SetLayerVisible( aLayer, true );
        }
        else
        {
            LSET vis = board->GetVisibleLayers();
            vis.set( aLayer );
            board->SetVisibleLayers( vis );
        }
    }

    if( aFrame->GetActiveLayer() != aLayer )
        aFrame->SetActiveLayer( aLayer );
}

void Sync3DViewerFromPcbItems( PCB_EDIT_FRAME* aFrame, const std::vector<BOARD_ITEM*>& aItems,
                               const std::vector<int>& aExtraNetCodes,
                               bool aAllowCameraFlip )
{
    if( !aFrame )
        return;

    EDA_3D_VIEWER_FRAME* v3d = aFrame->Get3DViewerFrame();
    if( !v3d )
        return;

    BOARD*                board = aFrame->GetBoard();
    std::vector<wxString> refs;
    std::vector<int>      netCodes;
    int                   topCount = 0;
    int                   botCount = 0;

    auto addRef = [&]( const wxString& aRef )
    {
        if( aRef.IsEmpty() )
            return;
        for( const wxString& existing : refs )
        {
            if( existing.IsSameAs( aRef, false ) )
                return;
        }
        refs.push_back( aRef );
    };
    auto addNet = [&]( int aNc )
    {
        if( aNc <= 0 )
            return;
        if( std::find( netCodes.begin(), netCodes.end(), aNc ) == netCodes.end() )
            netCodes.push_back( aNc );
    };

    for( int nc : aExtraNetCodes )
        addNet( nc );

    for( BOARD_ITEM* bi : aItems )
    {
        if( !bi )
            continue;

        if( bi->Type() == PCB_FOOTPRINT_T )
        {
            FOOTPRINT* fp = static_cast<FOOTPRINT*>( bi );
            addRef( fp->GetReference() );
            if( fp->IsFlipped() || fp->GetLayer() == B_Cu )
                ++botCount;
            else
                ++topCount;
        }
        else if( bi->Type() == PCB_FIELD_T )
        {
            if( FOOTPRINT* fp = dynamic_cast<FOOTPRINT*>( bi->GetParent() ) )
            {
                addRef( fp->GetReference() );
                if( fp->IsFlipped() || fp->GetLayer() == B_Cu )
                    ++botCount;
                else
                    ++topCount;
            }
        }
        else if( bi->Type() == PCB_PAD_T )
        {
            PAD* pad = static_cast<PAD*>( bi );
            if( FOOTPRINT* fp = pad->GetParentFootprint() )
            {
                addRef( fp->GetReference() );
                const bool botOnly = pad->IsOnLayer( B_Cu ) && !pad->IsOnLayer( F_Cu );
                const bool topOnly = pad->IsOnLayer( F_Cu ) && !pad->IsOnLayer( B_Cu );
                if( botOnly || ( !topOnly && fp->IsFlipped() ) )
                    ++botCount;
                else
                    ++topCount;
            }
            addNet( pad->GetNetCode() );
        }
        else if( BOARD_CONNECTED_ITEM* bci = dynamic_cast<BOARD_CONNECTED_ITEM*>( bi ) )
        {
            addNet( bci->GetNetCode() );
            if( bi->GetLayer() == B_Cu )
                ++botCount;
            else if( bi->GetLayer() == F_Cu )
                ++topCount;
        }
    }

    if( board && topCount == 0 && botCount == 0 && !netCodes.empty() )
    {
        for( const FOOTPRINT* fp : board->Footprints() )
        {
            if( !fp )
                continue;
            for( const PAD* p : fp->Pads() )
            {
                if( !p || std::find( netCodes.begin(), netCodes.end(), p->GetNetCode() ) == netCodes.end() )
                    continue;
                if( p->IsOnLayer( B_Cu ) && !p->IsOnLayer( F_Cu ) )
                    ++botCount;
                else if( p->IsOnLayer( F_Cu ) && !p->IsOnLayer( B_Cu ) )
                    ++topCount;
            }
        }
        for( const PCB_TRACK* tr : board->Tracks() )
        {
            if( !tr || std::find( netCodes.begin(), netCodes.end(), tr->GetNetCode() ) == netCodes.end() )
                continue;
            if( tr->GetLayer() == B_Cu )
                ++botCount;
            else if( tr->GetLayer() == F_Cu )
                ++topCount;
        }
    }

    if( !refs.empty() || !netCodes.empty() )
    {
        const bool flipBottom = ( botCount > 0 && topCount == 0 ) || ( botCount > topCount );
        v3d->SyncCrossProbeHighlight( refs, netCodes, flipBottom, wxEmptyString, aAllowCameraFlip );
    }
    else
    {
        v3d->ClearCrossProbeHighlight();
    }
}

void EmitLixteenPcbLinkContext( PCB_EDIT_FRAME* aFrame, const std::string& aAction )
{
    if( !aFrame || !aFrame->HasKiway() )
        return;

    KIWAY_EMBEDDED_HOST* host = aFrame->Kiway().GetEmbeddedHost();

    if( !host )
        return;

    BOARD*      board = aFrame->GetBoard();
    std::string refStr;
    std::string padStr;
    std::string valStr;
    std::string netStr;
    std::string layerStr;

    if( board && board->IsHighLightNetON() && !board->GetHighLightNetCodes().empty() )
    {
        const int hlCode = *board->GetHighLightNetCodes().begin();

        if( hlCode > 0 )
        {
            if( NETINFO_ITEM* ni = board->FindNet( hlCode ) )
                netStr = PcbUtf8( ni->GetNetname() );
        }
    }

    if( TOOL_MANAGER* tm = aFrame->GetToolManager() )
    {
        if( PCB_SELECTION_TOOL* selTool = tm->GetTool<PCB_SELECTION_TOOL>() )
        {
            for( EDA_ITEM* raw : selTool->GetSelection() )
            {
                if( !raw )
                    continue;

                if( raw->Type() == PCB_FOOTPRINT_T )
                {
                    FOOTPRINT* fp = static_cast<FOOTPRINT*>( raw );

                    if( refStr.empty() )
                    {
                        refStr = PcbUtf8( fp->GetReference() );
                        valStr = PcbUtf8( fp->GetValue() );
                        if( board )
                            layerStr = PcbUtf8( board->GetLayerName( fp->GetLayer() ) );
                    }
                }
                else if( raw->Type() == PCB_FIELD_T )
                {
                    if( FOOTPRINT* fp = dynamic_cast<FOOTPRINT*>( raw->GetParent() ) )
                    {
                        if( refStr.empty() )
                        {
                            refStr = PcbUtf8( fp->GetReference() );
                            valStr = PcbUtf8( fp->GetValue() );
                            if( board )
                                layerStr = PcbUtf8( board->GetLayerName( fp->GetLayer() ) );
                        }
                    }
                }
                else if( raw->Type() == PCB_PAD_T )
                {
                    PAD* pad = static_cast<PAD*>( raw );

                    if( pad->GetParentFootprint() && refStr.empty() )
                        refStr = PcbUtf8( pad->GetParentFootprint()->GetReference() );

                    if( padStr.empty() )
                        padStr = PcbUtf8( pad->GetNumber() );

                    if( netStr.empty() && pad->GetNetCode() > 0 )
                        netStr = PcbUtf8( pad->GetNetname() );
                }
                else if( netStr.empty() )
                {
                    if( BOARD_CONNECTED_ITEM* bci = dynamic_cast<BOARD_CONNECTED_ITEM*>( raw ) )
                    {
                        if( bci->GetNetCode() > 0 )
                        {
                            netStr = PcbUtf8( bci->GetNetname() );

                            if( board && layerStr.empty() )
                                layerStr = PcbUtf8( board->GetLayerName( bci->GetLayer() ) );
                        }
                    }
                }
            }
        }
    }

    nlohmann::json ctx;
    ctx["editor"]     = "pcb";
    ctx["action"]     = aAction;
    ctx["ref"]        = refStr;
    ctx["pad"]        = padStr;
    ctx["value"]      = valStr;
    ctx["net_name"]   = netStr;
    ctx["layer_name"] = layerStr;
    ctx["net_sheets"] = nlohmann::json::array();

    if( board )
    {
        const PAGE_INFO& pi        = board->GetPageSettings();
        const bool       showFrame = board->IsElementVisible( LAYER_DRAWINGSHEET );
        std::string      pageLbl;
        if( pi.IsCustom() )
        {
            pageLbl = std::to_string( static_cast<int>( std::lround( pi.GetWidthMM() ) ) ) + "×"
                      + std::to_string( static_cast<int>( std::lround( pi.GetHeightMM() ) ) );
        }
        else
        {
            pageLbl = PcbUtf8( pi.GetTypeAsString() );
            if( pi.IsPortrait() )
                pageLbl += " 竖";
        }
        double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
        const bool hasBoard = aFrame->LixteenGetBoardContentBoxMm( minX, minY, maxX, maxY );
        const auto tbDefs   = lixteen::sch::GetActiveTitleBlockDefaults();
        const auto colInfo  = lixteen::sch::EvaluateBoardFrameCollision(
                pi.GetWidthMM(), pi.GetHeightMM(), tbDefs.config, hasBoard, minX, minY, maxX, maxY, showFrame );
        ctx["page_label"] = pageLbl;
        ctx["page_warn"]  = showFrame && ( colInfo.hitsTitleBlock || colInfo.outsideFrame );
        ctx["show_frame"] = showFrame;
    }

    host->NotifyEditorLinkContext( FRAME_PCB_EDITOR, ctx.dump() );
}
}  // namespace lixteen::pcb_mail

void LixteenClearPcbSimOverlayForFrame( PCB_EDIT_FRAME* aFrame )
{
    if( !aFrame )
        return;
    lixteen::pcb_mail::LixteenAutoHighlightedPcbFrames().erase( aFrame );
    auto& overlays = lixteen::pcb_mail::GetLixteenSimOverlays();
    auto  it       = overlays.find( aFrame );
    if( it == overlays.end() )
        return;
    if( it->second.overlay )
    {
        if( PCB_DRAW_PANEL_GAL* gal = aFrame->GetCanvas() )
        {
            if( KIGFX::VIEW* view = gal->GetView() )
                view->Remove( it->second.overlay.get() );
        }
        it->second.overlay.reset();
    }
    overlays.erase( it );
}

LIXTEEN_PCB_TEXT_SESSION& LixteenGetPcbTextSession()
{
    static LIXTEEN_PCB_TEXT_SESSION s_session;
    return s_session;
}
