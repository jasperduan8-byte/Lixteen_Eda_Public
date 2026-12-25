/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2004-2015 Jean-Pierre Charras, jp.charras at wanadoo.fr
 * Copyright (C) 2011 Wayne Stambaugh <stambaughw@gmail.com>
 * Copyright (C) 2023 CERN (www.cern.ch)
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

#include <lixteen_perf_scope.h>
#include <string>
#include <vector>

#include <advanced_config.h>
#include <confirm.h>
#include <kidialog.h>
#include <core/arraydim.h>
#include <core/profile.h>
#include <thread_pool.h>
#include <gestfich.h>
#include <local_history.h>
#include <pcb_edit_frame.h>
#include <board_design_settings.h>
#include <3d_viewer/eda_3d_viewer_frame.h>
#include <footprint_import_reconciler.h>
#include <footprint_library_adapter.h>
#include <import_proj_properties.h>
#include <kiface_base.h>
#include <macros.h>
#include <trace_helpers.h>
#include <length_delay_calculation/length_delay_calculation.h>
#include <lockfile.h>
#include <wx/snglinst.h>
#include <pcbnew_id.h>
#include <wildcards_and_files_ext.h>
#include <tool/tool_manager.h>
#include <board.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_shape.h>
#include <pcb_track.h>
#include <trigo.h>
#include <pcbnew_settings.h>
#include <collectors.h>
#include <component_classes/component_class_manager.h>
#include <kiplatform/app.h>
#include <kiplatform/ui.h>
#include <widgets/appearance_controls.h>
#include <widgets/pcb_net_inspector_panel.h>
#include <widgets/wx_infobar.h>
#include <lixteen_load_status_bridge.h>
#include <widgets/wx_progress_reporters.h>
#include <settings/settings_manager.h>
#include <paths.h>
#include <pgm_base.h>
#include <project/project_file.h>
#include <project_pcb.h>
#include <project/project_local_settings.h>
#include <project/net_settings.h>
#include <io/common/plugin_common_choose_project.h>
#include <pcb_io/pcb_io_mgr.h>
#include <pcb_io/cadstar/pcb_io_cadstar_archive.h>
#include <pcb_io/kicad_sexpr/pcb_io_kicad_sexpr.h>
#include <dialogs/dialog_export_2581.h>
#include <dialogs/dialog_map_layers.h>
#include <dialogs/dialog_export_odbpp.h>
#include <jobs/job_export_pcb_odb.h>
#include <dialogs/dialog_import_choose_project.h>
#include <tools/pcb_actions.h>
#include <lixteen_pcb_impedance_sync.h>
#include <tools/board_editor_control.h>
#include <tools/zone_filler_tool.h>
#include <board_commit.h>
#include <reporter.h>
#include <zone_filler.h>
#include <widgets/filedlg_import_non_kicad.h>
#include <widgets/kistatusbar.h>
#include <widgets/wx_html_report_box.h>
#include <lib_id.h>
#include <lixteen/import/import_orchestrator.h>
#include <lixteen/import/pcb_outline_detector.h>
#include <lixteen/workbench/messages_model.h>
#include <dialog_find.h>
#include <dialogs/dialog_book_reporter.h>
#include <3d_viewer/eda_3d_viewer_frame.h>
#include <drc/drc_engine.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_painter.h>
#include <view/view.h>
#include <lixteen/kicad_wb_gal_beacon.h>
#include <lixteen_theme_bridge.h>
#include <wx_filename.h>  // For ::ResolvePossibleSymlinks

namespace
{
class LIXTEEN_PCB_IMPORT_SILENT_PROGRESS : public PROGRESS_REPORTER
{
public:
    void SetNumPhases( int ) override {}
    void AddPhases( int ) override {}
    void BeginPhase( int ) override {}
    void AdvancePhase() override {}
    void AdvancePhase( const wxString& ) override {}
    void Report( const wxString& ) override {}
    void SetCurrentProgress( double ) override {}
    void SetMaxProgress( int ) override {}
    void AdvanceProgress() override {}
    bool KeepRefreshing( bool = false ) override { return true; }
    void SetTitle( const wxString& ) override {}
    bool IsCancelled() const override { return false; }
};

std::vector<lixteen::workbench::DiagnosticEntry> s_lastPcbImportDiagnostics;

std::string LixteenPcbToUtf8( const wxString& aStr )
{
    const wxScopedCharBuffer utf8 = aStr.ToUTF8();
    return utf8 ? std::string( utf8.data(), utf8.length() ) : std::string();
}

void LixteenAlignImportedBoardToGrid( BOARD* aBoard, PCBNEW_SETTINGS* aSettings )
{
    if( !aBoard )
        return;

    int gx = pcbIUScale.mmToIU( 0.5 );
    int gy = pcbIUScale.mmToIU( 0.5 );

    if( aSettings )
    {
        const GRID_SETTINGS& gs  = aSettings->m_Window.grid;
        const int            idx = ( gs.overrides_enabled && gs.override_connected )
                                           ? gs.override_connected_idx
                                           : gs.last_size_idx;

        if( idx >= 0 && idx < (int) gs.grids.size() )
        {
            const VECTOR2D g = gs.grids[idx].ToDouble( pcbIUScale );

            if( g.x >= 1000.0 && g.y >= 1000.0 )
            {
                gx = KiROUND( g.x );
                gy = KiROUND( g.y );
            }
        }
    }

    if( gx <= 1 || gy <= 1 )
        return;

    BOARD_DESIGN_SETTINGS& bds = aBoard->GetDesignSettings();
    BOX2I                  bbox = aBoard->GetBoardEdgesBoundingBox();

    if( bbox.GetWidth() <= 0 && bbox.GetHeight() <= 0 )
        bbox = aBoard->ComputeBoundingBox( false );

    std::vector<std::pair<std::int64_t, std::int64_t>> samplePts;

    for( FOOTPRINT* fp : aBoard->Footprints() )
    {
        if( fp )
        {
            const VECTOR2I pos = fp->GetPosition();
            samplePts.emplace_back( pos.x, pos.y );
        }
    }

    if( samplePts.empty() )
    {
        const VECTOR2I gridOrig = bds.GetGridOrigin();

        if( gridOrig != VECTOR2I( 0, 0 ) )
            samplePts.emplace_back( gridOrig.x, gridOrig.y );
        else
            samplePts.emplace_back( bbox.GetX(), bbox.GetY() );
    }

    const int pageW = aBoard->GetPageSettings().GetWidthIU( pcbIUScale.IU_PER_MILS );
    const int pageH = aBoard->GetPageSettings().GetHeightIU( pcbIUScale.IU_PER_MILS );

    const auto [sx, sy] = lixteen::import::ComputeBoardGridAlignedShift(
            samplePts,
            { bbox.Centre().x, bbox.Centre().y },
            { pageW / 2, pageH / 2 },
            gx, gy, 100 );

    const VECTOR2I boardShift( static_cast<int>( sx ), static_cast<int>( sy ) );

    if( boardShift != VECTOR2I( 0, 0 ) )
        aBoard->Move( boardShift );

    bds.SetGridOrigin( VECTOR2I( 0, 0 ) );
    const VECTOR2I auxOrig(
            static_cast<int>( lixteen::import::SnapCoordinateToGrid( bbox.GetX() + boardShift.x, gx ) ),
            static_cast<int>( lixteen::import::SnapCoordinateToGrid( bbox.GetY() + boardShift.y, gy ) ) );
    bds.SetAuxOrigin( auxOrig );

    struct TrackBox
    {
        BOX2I box;
        LSET  layers;
    };
    std::vector<TrackBox> copperTracks;

    for( PCB_TRACK* trk : aBoard->Tracks() )
    {
        if( !trk )
            continue;

        BOX2I b = trk->GetBoundingBox();
        b.Inflate( 10000 );
        copperTracks.push_back( { b, trk->GetLayerSet() } );
    }

    for( FOOTPRINT* fp : aBoard->Footprints() )
    {
        if( !fp || fp->IsLocked() )
            continue;

        const VECTOR2I pos = fp->GetPosition();
        const VECTOR2I snapped(
                static_cast<int>( lixteen::import::SnapCoordinateToGrid( pos.x, gx ) ),
                static_cast<int>( lixteen::import::SnapCoordinateToGrid( pos.y, gy ) ) );

        if( snapped == pos )
            continue;

        bool touchesCopper = false;

        for( PAD* pad : fp->Pads() )
        {
            if( !pad )
                continue;

            const LSET  padLayers = pad->GetLayerSet();
            const BOX2I padBox    = pad->GetBoundingBox();

            for( const TrackBox& tb : copperTracks )
            {
                if( ( padLayers & tb.layers ).any() && tb.box.Intersects( padBox ) )
                {
                    touchesCopper = true;
                    break;
                }
            }

            if( touchesCopper )
                break;
        }

        if( !touchesCopper )
            fp->Move( snapped - pos );
    }

    aBoard->SetModified();
}

void LixteenHarmonizeImportedBoardDrcRules( BOARD* aBoard, REPORTER& aReporter )
{
    if( !aBoard )
        return;

    BOARD_DESIGN_SETTINGS&        bds         = aBoard->GetDesignSettings();
    std::shared_ptr<NET_SETTINGS> netSettings = bds.m_NetSettings;
    std::shared_ptr<NETCLASS>     defNc       = netSettings ? netSettings->GetDefaultNetclass() : nullptr;

    lixteen::import::ImportedDrcRuleState state;
    state.min_clearance_mm         = pcbIUScale.IUTomm( bds.m_MinClearance );
    state.default_clearance_mm     = defNc ? pcbIUScale.IUTomm( defNc->GetClearance() ) : state.min_clearance_mm;
    state.min_track_width_mm       = pcbIUScale.IUTomm( bds.m_TrackMinWidth );
    state.default_track_width_mm   = defNc ? pcbIUScale.IUTomm( defNc->GetTrackWidth() ) : state.min_track_width_mm;
    state.min_via_diameter_mm      = pcbIUScale.IUTomm( bds.m_ViasMinSize );
    state.default_via_diameter_mm  = defNc ? pcbIUScale.IUTomm( defNc->GetViaDiameter() ) : state.min_via_diameter_mm;
    state.min_via_drill_mm         = pcbIUScale.IUTomm( bds.m_MinThroughDrill );
    state.default_via_drill_mm     = defNc ? pcbIUScale.IUTomm( defNc->GetViaDrill() ) : state.min_via_drill_mm;
    state.min_via_annular_mm       = pcbIUScale.IUTomm( bds.m_ViasMinAnnularWidth );
    state.hole_clearance_mm        = pcbIUScale.IUTomm( bds.m_HoleClearance );
    state.hole_to_hole_mm          = pcbIUScale.IUTomm( bds.m_HoleToHoleMin );
    state.copper_edge_clearance_mm = pcbIUScale.IUTomm( bds.m_CopperEdgeClearance );

    int customNcCount = 0;
    if( netSettings )
    {
        for( const auto& [ncName, nc] : netSettings->GetNetclasses() )
        {
            if( !nc )
                continue;
            ++customNcCount;
            if( nc->HasClearance() )
            {
                const double c = pcbIUScale.IUTomm( nc->GetClearance() );
                if( c > 0.01 && ( state.min_netclass_clearance_mm <= 0.0 || c < state.min_netclass_clearance_mm ) )
                    state.min_netclass_clearance_mm = c;
            }
            if( nc->HasTrackWidth() )
            {
                const double w = pcbIUScale.IUTomm( nc->GetTrackWidth() );
                if( w > 0.01 && ( state.min_netclass_track_width_mm <= 0.0 || w < state.min_netclass_track_width_mm ) )
                    state.min_netclass_track_width_mm = w;
            }
        }
    }

    for( PCB_TRACK* tr : aBoard->Tracks() )
    {
        if( !tr )
            continue;
        if( tr->Type() == PCB_VIA_T )
        {
            const PCB_VIA* via = static_cast<const PCB_VIA*>( tr );
            const double   dia = pcbIUScale.IUTomm( via->GetWidth() );
            const double   drl = pcbIUScale.IUTomm( via->GetDrillValue() );
            if( dia > 0.10 && ( state.observed_min_via_diameter_mm <= 0.0 || dia < state.observed_min_via_diameter_mm ) )
                state.observed_min_via_diameter_mm = dia;
            if( drl > 0.05 && ( state.observed_min_via_drill_mm <= 0.0 || drl < state.observed_min_via_drill_mm ) )
                state.observed_min_via_drill_mm = drl;
            if( dia > drl && drl > 0.05 )
            {
                const double ring = 0.5 * ( dia - drl );
                if( state.observed_min_via_annular_mm <= 0.0 || ring < state.observed_min_via_annular_mm )
                    state.observed_min_via_annular_mm = ring;
            }
        }
        else
        {
            const double w = pcbIUScale.IUTomm( tr->GetWidth() );
            if( w > 0.04 && ( state.observed_min_track_width_mm <= 0.0 || w < state.observed_min_track_width_mm ) )
                state.observed_min_track_width_mm = w;
        }
    }

    const auto  res = lixteen::import::HarmonizeImportedDrcConstraints( state );
    const auto& s   = res.synced;

    bds.m_MinClearance        = pcbIUScale.mmToIU( s.min_clearance_mm );
    bds.m_TrackMinWidth       = pcbIUScale.mmToIU( s.min_track_width_mm );
    bds.m_ViasMinSize         = pcbIUScale.mmToIU( s.min_via_diameter_mm );
    bds.m_MinThroughDrill     = pcbIUScale.mmToIU( s.min_via_drill_mm );
    bds.m_ViasMinAnnularWidth = pcbIUScale.mmToIU( s.min_via_annular_mm );
    bds.m_HoleClearance       = pcbIUScale.mmToIU( s.hole_clearance_mm );
    bds.m_HoleToHoleMin       = pcbIUScale.mmToIU( s.hole_to_hole_mm );

    if( defNc )
    {
        defNc->SetClearance( pcbIUScale.mmToIU( s.default_clearance_mm ) );
        defNc->SetTrackWidth( pcbIUScale.mmToIU( s.default_track_width_mm ) );
        defNc->SetViaDiameter( pcbIUScale.mmToIU( s.default_via_diameter_mm ) );
        defNc->SetViaDrill( pcbIUScale.mmToIU( s.default_via_drill_mm ) );
    }

    // Ensure BOARD::SetProject preserves all imported DRC constraints & NetClasses instead of overwriting with defaults.
    aBoard->m_LegacyDesignSettingsLoaded = true;
    aBoard->m_LegacyNetclassesLoaded     = true;

    wxString summary = wxString::Format(
            _( "导入 DRC 规则已同步: 最小间距 %.3f mm (Default %.3f mm) / 最小线宽 %.3f mm / 最小过孔 %.3f/%.3f mm (孔环 %.3f mm) / 自定义网络类 %d 个" ),
            s.min_clearance_mm, s.default_clearance_mm, s.min_track_width_mm,
            s.min_via_diameter_mm, s.min_via_drill_mm, s.min_via_annular_mm, customNcCount );
    aReporter.Report( summary, RPT_SEVERITY_INFO );

    for( const std::string& adj : res.adjustments )
        aReporter.Report( wxString::FromUTF8( adj ), RPT_SEVERITY_INFO );
}

void LixteenNormalizeImportedBoardLayersAndOutlines( BOARD* aBoard, REPORTER& aReporter )
{
    if( !aBoard )
        return;

    // 1) Normalize standard/generic vendor layer aliases (e.g. TopLayer / Top Overlay / Mid-Layer 1)
    //    so Lixteen defaults apply automatically: Top, Bottom, In1..In30, T.Silk, B.Silk, T.Mask...
    size_t renamedLayers = 0;
    const LSET enabled = aBoard->GetEnabledLayers();
    for( PCB_LAYER_ID lid : enabled.Seq() )
    {
        const wxString curName = aBoard->GetLayerName( lid );
        if( curName.IsEmpty() )
            continue;

        const std::string canon = LixteenPcbToUtf8( LSET::Name( lid ) );
        const std::string disp  = LixteenPcbToUtf8( curName );
        if( lixteen::import::IsDefaultVendorPcbLayerAlias( canon, disp ) )
        {
            aBoard->SetLayerName( lid, wxEmptyString );
            ++renamedLayers;
        }
    }

    // 2) Auto-detect board outlines & internal cutouts/slots on Mechanical / User / Milling layers
    //    (e.g. AD Mechanical 1 or Eagle Milling) and migrate them onto Edge.Cuts.
    struct ShapeRef
    {
        PCB_SHAPE* shape = nullptr;
        FOOTPRINT* fp    = nullptr;
    };

    lixteen::import::ImportedOutlineInput input;
    std::unordered_map<std::uint64_t, ShapeRef> shapeMap;
    std::uint64_t nextUid = 1;

    auto addCopperBox = [&]( const BOX2I& box )
    {
        lixteen::import::ImportedCopperFootprintBounds cb;
        cb.min_x    = pcbIUScale.IUTomm( box.GetLeft() );
        cb.min_y    = pcbIUScale.IUTomm( box.GetTop() );
        cb.max_x    = pcbIUScale.IUTomm( box.GetRight() );
        cb.max_y    = pcbIUScale.IUTomm( box.GetBottom() );
        cb.center_x = 0.5 * ( cb.min_x + cb.max_x );
        cb.center_y = 0.5 * ( cb.min_y + cb.max_y );
        input.copper_items.push_back( cb );
        if( !input.has_copper_bounds )
        {
            input.has_copper_bounds = true;
            input.copper_min_x      = cb.min_x;
            input.copper_min_y      = cb.min_y;
            input.copper_max_x      = cb.max_x;
            input.copper_max_y      = cb.max_y;
        }
        else
        {
            input.copper_min_x = std::min( input.copper_min_x, cb.min_x );
            input.copper_min_y = std::min( input.copper_min_y, cb.min_y );
            input.copper_max_x = std::max( input.copper_max_x, cb.max_x );
            input.copper_max_y = std::max( input.copper_max_y, cb.max_y );
        }
    };

    for( FOOTPRINT* fp : aBoard->Footprints() )
    {
        if( fp )
        {
            addCopperBox( fp->GetBoundingBox( false ) );
            for( PAD* pad : fp->Pads() )
            {
                const BOX2I box = pad->GetBoundingBox();
                input.pad_bounds.push_back( { 0, 0, pcbIUScale.IUTomm( box.GetLeft() ),
                        pcbIUScale.IUTomm( box.GetTop() ), pcbIUScale.IUTomm( box.GetRight() ),
                        pcbIUScale.IUTomm( box.GetBottom() ) } );
            }
        }
    }
    for( PCB_TRACK* tr : aBoard->Tracks() )
    {
        if( tr && tr->Type() != PCB_VIA_T )
            addCopperBox( tr->GetBoundingBox() );
    }

    auto appendShape = [&]( PCB_SHAPE* s, FOOTPRINT* parentFp, std::uint64_t fpUid )
    {
        if( !s )
            return;

        const PCB_LAYER_ID lid = s->GetLayer();
        lixteen::import::ImportedGraphicPrimitive pr;
        pr.uid                = nextUid++;
        pr.layer_id           = static_cast<int>( lid );
        pr.is_edge_cuts       = ( lid == Edge_Cuts );
        pr.canonical_layer    = LixteenPcbToUtf8( LSET::Name( lid ) );
        pr.layer_name         = LixteenPcbToUtf8( aBoard->GetLayerName( lid ) );
        pr.is_footprint_child = ( parentFp != nullptr );
        pr.footprint_uid      = fpUid;

        switch( s->GetShape() )
        {
        case SHAPE_T::SEGMENT:
            pr.kind = lixteen::import::ImportedShapeKind::Segment;
            pr.p0   = { pcbIUScale.IUTomm( s->GetStart().x ), pcbIUScale.IUTomm( s->GetStart().y ) };
            pr.p1   = { pcbIUScale.IUTomm( s->GetEnd().x ), pcbIUScale.IUTomm( s->GetEnd().y ) };
            break;
        case SHAPE_T::RECTANGLE:
            pr.kind = lixteen::import::ImportedShapeKind::Rect;
            pr.p0   = { pcbIUScale.IUTomm( s->GetStart().x ), pcbIUScale.IUTomm( s->GetStart().y ) };
            pr.p1   = { pcbIUScale.IUTomm( s->GetEnd().x ), pcbIUScale.IUTomm( s->GetEnd().y ) };
            break;
        case SHAPE_T::CIRCLE:
            pr.kind      = lixteen::import::ImportedShapeKind::Circle;
            pr.p0        = { pcbIUScale.IUTomm( s->GetCenter().x ), pcbIUScale.IUTomm( s->GetCenter().y ) };
            pr.radius_mm = pcbIUScale.IUTomm( s->GetRadius() );
            break;
        case SHAPE_T::ARC:
            pr.kind = lixteen::import::ImportedShapeKind::Arc;
            pr.p0   = { pcbIUScale.IUTomm( s->GetStart().x ), pcbIUScale.IUTomm( s->GetStart().y ) };
            pr.p1   = { pcbIUScale.IUTomm( s->GetEnd().x ), pcbIUScale.IUTomm( s->GetEnd().y ) };
            pr.poly_pts = {
                pr.p0,
                { pcbIUScale.IUTomm( s->GetArcMid().x ), pcbIUScale.IUTomm( s->GetArcMid().y ) },
                pr.p1,
            };
            break;
        case SHAPE_T::POLY:
            if( s->GetPolyShape().OutlineCount() > 0 )
            {
                pr.kind = lixteen::import::ImportedShapeKind::Poly;
                const SHAPE_LINE_CHAIN& ch = s->GetPolyShape().Outline( 0 );
                for( int pi = 0; pi < ch.PointCount(); ++pi )
                {
                    pr.poly_pts.push_back( { pcbIUScale.IUTomm( ch.CPoint( pi ).x ),
                                             pcbIUScale.IUTomm( ch.CPoint( pi ).y ) } );
                }
            }
            else
            {
                return;
            }
            break;
        default:
            return;
        }

        shapeMap[pr.uid] = { s, parentFp };
        input.primitives.push_back( std::move( pr ) );
    };

    for( BOARD_ITEM* item : aBoard->Drawings() )
    {
        if( item && item->Type() == PCB_SHAPE_T )
            appendShape( static_cast<PCB_SHAPE*>( item ), nullptr, 0 );
    }

    std::uint64_t nextFpUid = 1;
    for( FOOTPRINT* fp : aBoard->Footprints() )
    {
        if( !fp )
            continue;
        const std::uint64_t fpUid = nextFpUid++;
        for( BOARD_ITEM* gitem : fp->GraphicalItems() )
        {
            if( gitem && gitem->Type() == PCB_SHAPE_T )
                appendShape( static_cast<PCB_SHAPE*>( gitem ), fp, fpUid );
        }
    }

    const auto res = lixteen::import::AnalyzeImportedOutlinesAndCutouts( input );
    for( const std::string& note : res.notes )
        aReporter.Report( wxString::FromUTF8( note ), RPT_SEVERITY_INFO );
    const int defaultEdgeW = aBoard->GetDesignSettings().GetLineThickness( Edge_Cuts );

    for( std::uint64_t duid : res.remove_duplicate_edge_uids )
    {
        auto it = shapeMap.find( duid );
        if( it == shapeMap.end() || !it->second.shape )
            continue;

        if( it->second.fp )
            it->second.fp->Remove( it->second.shape );
        else
            aBoard->Remove( it->second.shape );

        delete it->second.shape;
        it->second.shape = nullptr;
    }

    size_t movedShapes = 0;
    for( std::uint64_t uid : res.move_to_edge_cuts_uids )
    {
        auto it = shapeMap.find( uid );
        if( it == shapeMap.end() || !it->second.shape )
            continue;

        PCB_SHAPE* shape = it->second.shape;
        shape->SetLayer( Edge_Cuts );
        if( shape->GetWidth() <= 0 )
            shape->SetWidth( defaultEdgeW );
        ++movedShapes;
    }

    // Ensure Edge.Cuts is always enabled & visible when board geometry exists
    LSET en  = aBoard->GetEnabledLayers();
    LSET vis = aBoard->GetVisibleLayers();
    en.set( Edge_Cuts );
    vis.set( Edge_Cuts );
    aBoard->SetEnabledLayers( en );
    aBoard->SetVisibleLayers( vis );

    if( movedShapes > 0 || renamedLayers > 0 )
        aBoard->SetModified();

    if( movedShapes > 0 )
    {
        std::string layersCsv;
        for( size_t i = 0; i < res.source_layers_used.size(); ++i )
        {
            if( i > 0 ) layersCsv += ", ";
            layersCsv += res.source_layers_used[i];
        }
        aReporter.Report( wxString::Format(
                wxString::FromUTF8( "已自动识别导入板框/挖槽（来源图层: %s），迁移 %zu 个图元至 Edge.Cuts（外轮廓 %zu，板内挖槽 %zu，封装开槽 %zu）" ),
                wxString::FromUTF8( layersCsv ), movedShapes,
                res.promoted_outline_count, res.promoted_cutout_count,
                res.footprint_slot_cutout_count ),
                RPT_SEVERITY_INFO );
    }
    if( renamedLayers > 0 )
    {
        aReporter.Report( wxString::Format(
                wxString::FromUTF8( "已将 %zu 个默认图层命名规范化为 Lixteen 标准层名 (Top / Bottom / In1.. / T.Silk / B.Silk / T.*)" ),
                renamedLayers ),
                RPT_SEVERITY_INFO );
    }
}

void LixteenRecordPcbMessages( const wxString& aMessages, lixteen::workbench::DiagnosticSeverity aDefaultSeverity )
{
    wxArrayString lines = wxSplit( aMessages, wxS( '\n' ) );

    for( const wxString& rawLine : lines )
    {
        wxString line = rawLine;
        line.Trim( true ).Trim( false );

        if( line.IsEmpty() )
            continue;

        wxString lower = line.Lower();
        lixteen::workbench::DiagnosticEntry entry;
        entry.source          = lixteen::workbench::DiagnosticSource::Import;
        entry.severity        = aDefaultSeverity;
        entry.code            = "import_pcb";
        entry.title           = LixteenPcbToUtf8( line.Left( 96 ) );
        entry.detail          = LixteenPcbToUtf8( line );
        entry.target.document = lixteen::workbench::DocumentKind::Pcb;

        if( lower.Contains( wxS( "error" ) ) || lower.Contains( wxS( "fail" ) )
            || lower.Contains( wxS( "unable" ) ) || lower.Contains( wxS( "cannot" ) ) )
        {
            entry.severity = lixteen::workbench::DiagnosticSeverity::Error;
        }
        else if( lower.Contains( wxS( "warn" ) ) || lower.Contains( wxS( "unmapped" ) )
                 || lower.Contains( wxS( "unsupported" ) ) || lower.Contains( wxS( "missing" ) )
                 || lower.Contains( wxS( "skip" ) ) )
        {
            entry.severity = lixteen::workbench::DiagnosticSeverity::Warning;
        }

        s_lastPcbImportDiagnostics.push_back( std::move( entry ) );
    }
}
} // namespace


const std::vector<lixteen::workbench::DiagnosticEntry>& LixteenGetLastPcbImportDiagnostics()
{
    return s_lastPcbImportDiagnostics;
}


void LixteenClearLastPcbImportDiagnostics()
{
    s_lastPcbImportDiagnostics.clear();
}
#include <kiplatform/io.h>

#include <wx/stdpaths.h>
#include <wx/ffile.h>
#include <wx/filedlg.h>
#include <wx/txtstrm.h>
#include <wx/wfstream.h>
#include <wx/zipstrm.h>
#include <wx/dir.h>

#include "widgets/filedlg_hook_save_project.h"

//#define     USE_INSTRUMENTATION     1
#define     USE_INSTRUMENTATION     0

static const wxChar* const traceAllegroPerf = wxT( "KICAD_ALLEGRO_PERF" );


/**
 * Show a wxFileDialog asking for a #BOARD filename to open.
 *
 * @param aParent is a wxFrame passed to wxFileDialog.
 * @param aCtl is where to put the OpenProjectFiles() control bits.
 * @param aFileName on entry is a probable choice, on return is the chosen filename.
 * @param aKicadFilesOnly true to list KiCad pcb files plugins only, false to list import plugins.
 * @return  true if chosen, else false if user aborted.
 */
bool AskLoadBoardFileName( PCB_EDIT_FRAME* aParent, wxString* aFileName, int aCtl = 0 )
{
    std::vector<IO_BASE::IO_FILE_DESC> descriptions;

    for( const auto& plugin : PCB_IO_MGR::PLUGIN_REGISTRY::Instance()->AllPlugins() )
    {
        bool isKiCad = plugin.m_type == PCB_IO_MGR::KICAD_SEXP || plugin.m_type == PCB_IO_MGR::LEGACY;

        if( ( aCtl & KICTL_KICAD_ONLY ) && !isKiCad )
            continue;

        if( ( aCtl & KICTL_NONKICAD_ONLY ) && isKiCad )
            continue;

        IO_RELEASER<PCB_IO> pi( plugin.m_createFunc() );
        wxCHECK( pi, false );

        const IO_BASE::IO_FILE_DESC& desc = pi->GetBoardFileDesc();

        if( desc.m_FileExtensions.empty() || !desc.m_CanRead )
            continue;

        descriptions.emplace_back( desc );
    }

    wxString                 fileFiltersStr;
    std::vector<std::string> allExtensions;
    std::set<wxString>       allWildcardsSet;

    for( const IO_BASE::IO_FILE_DESC& desc : descriptions )
    {
        if( !fileFiltersStr.IsEmpty() )
            fileFiltersStr += wxChar( '|' );

        fileFiltersStr += desc.FileFilter();

        for( const std::string& ext : desc.m_FileExtensions )
        {
            allExtensions.emplace_back( ext );
            allWildcardsSet.insert( wxT( "*." ) + formatWildcardExt( ext ) + wxT( ";" ) );
        }
    }

    wxString allWildcardsStr;

    for( const wxString& wildcard : allWildcardsSet )
        allWildcardsStr << wildcard;

    if( aCtl & KICTL_KICAD_ONLY )
    {
        fileFiltersStr = _( "All KiCad Board Files" ) + AddFileExtListToFilter( allExtensions );
    }
    else
    {
        fileFiltersStr = _( "All supported formats" ) + wxT( "|" ) + allWildcardsStr + wxT( "|" )
                         + fileFiltersStr;
    }

    wxFileName fileName( *aFileName );
    wxString   path;
    wxString   name;

    if( fileName.FileExists() )
    {
        path = fileName.GetPath();
        name = fileName.GetFullName();
    }
    else
    {
        path = aParent->GetMruPath();

        if( path.IsEmpty() )
            path = PATHS::GetDefaultUserProjectsPath();
        // leave name empty
    }

    bool kicadFormat = ( aCtl & KICTL_KICAD_ONLY );

    wxFileDialog dlg( aParent, kicadFormat ? _( "Open Board File" ) : _( "Import Non KiCad Board File" ),
                      path, name, fileFiltersStr, wxFD_OPEN | wxFD_FILE_MUST_EXIST );

    FILEDLG_IMPORT_NON_KICAD importOptions( aParent->config()->m_System.show_import_issues );

    if( !kicadFormat )
        dlg.SetCustomizeHook( importOptions );

    KIPLATFORM::UI::AllowNetworkFileSystems( &dlg );

    if( dlg.ShowModal() == wxID_OK )
    {
        *aFileName = dlg.GetPath();
        aParent->SetMruPath( wxFileName( dlg.GetPath() ).GetPath() );

        if( !kicadFormat )
            aParent->config()->m_System.show_import_issues = importOptions.GetShowIssues();

        return true;
    }
    else
    {
        return false;
    }
}


/**
 * Put up a wxFileDialog asking for a BOARD filename to save.
 *
 * @param aParent is a wxFrame passed to wxFileDialog.
 * @param aFileName on entry is a probable choice, on return is the chosen full filename
 *                  (includes path).
 * @param aCreateProject will be filled with the state of the Create Project? checkbox if relevant.
 * @return true if chosen, else false if user aborted.
 */
bool AskSaveBoardFileName( PCB_EDIT_FRAME* aParent, wxString* aFileName, bool* aCreateProject )
{
    wxString   wildcard = FILEEXT::PcbFileWildcard();
    wxFileName  fn = *aFileName;

    fn.SetExt( FILEEXT::KiCadPcbFileExtension );

    wxFileDialog dlg( aParent, _( "Save Board File As" ), fn.GetPath(), fn.GetFullName(), wildcard,
                      wxFD_SAVE | wxFD_OVERWRITE_PROMPT );

// Add a "Create a project" checkbox in standalone mode and one isn't loaded
    FILEDLG_HOOK_SAVE_PROJECT newProjectHook;

    if( Kiface().IsSingle() && aParent->Prj().IsNullProject() )
        dlg.SetCustomizeHook( newProjectHook );

    KIPLATFORM::UI::AllowNetworkFileSystems( &dlg );

    if( dlg.ShowModal() != wxID_OK )
        return false;

    *aFileName = dlg.GetPath();
    *aFileName = EnsureFileExtension( *aFileName, FILEEXT::KiCadPcbFileExtension );

    if( newProjectHook.IsAttachedToDialog() )
        *aCreateProject = newProjectHook.GetCreateNewProject();
    else if( !aParent->Prj().IsNullProject() )
        *aCreateProject = true;

    return true;
}


void PCB_EDIT_FRAME::OnFileHistory( wxCommandEvent& event )
{
    wxString filename = GetFileFromHistory( event.GetId(), _( "Printed circuit board" ) );

    if( !filename.IsEmpty() )
    {
        if( !wxFileName::IsFileReadable( filename ) )
        {
            if( !AskLoadBoardFileName( this, &filename, KICTL_KICAD_ONLY ) )
                return;
        }

        OpenProjectFiles( std::vector<wxString>( 1, filename ), KICTL_KICAD_ONLY );
    }
}


void PCB_EDIT_FRAME::OnClearFileHistory( wxCommandEvent& aEvent )
{
    ClearFileHistory();
}


int BOARD_EDITOR_CONTROL::Open( const TOOL_EVENT& aEvent )
{
    // Only standalone mode can directly load a new document
    if( !Kiface().IsSingle() )
        return false;

    int      open_ctl = KICTL_KICAD_ONLY;
    wxString fileName = m_frame->Prj().AbsolutePath( m_frame->GetBoard()->GetFileName() );

    if( AskLoadBoardFileName( m_frame, &fileName, open_ctl ) )
        m_frame->OpenProjectFiles( std::vector<wxString>( 1, fileName ), open_ctl );

    return 0;
}


int BOARD_EDITOR_CONTROL::OpenNonKicadBoard( const TOOL_EVENT& aEvent )
{
    // Note: we explicitly allow this even if not in standalone mode for now, even though it is dangerous.
    int      open_ctl = KICTL_NONKICAD_ONLY;
    wxString fileName; // = Prj().AbsolutePath( GetBoard()->GetFileName() );

    if( AskLoadBoardFileName( m_frame, &fileName, open_ctl ) )
           m_frame->OpenProjectFiles( std::vector<wxString>( 1, fileName ), open_ctl );

    return 0;
}


int BOARD_EDITOR_CONTROL::Revert( const TOOL_EVENT& aEvent )
{
    wxFileName fn = m_frame->Prj().AbsolutePath( m_frame->GetBoard()->GetFileName() );

    if( !IsOK( m_frame, wxString::Format( _( "Revert '%s' to last version saved?" ), fn.GetFullPath() ) ) )
        return false;

    m_frame->GetScreen()->SetContentModified( false );    // do not prompt the user for changes

    m_frame->ReleaseFile();

    m_frame->OpenProjectFiles( std::vector<wxString>( 1, fn.GetFullPath() ), KICTL_REVERT );

    return 0;
}


int BOARD_EDITOR_CONTROL::New( const TOOL_EVENT& aEvent )
{
    // Only standalone mode can directly load a new document
    if( !Kiface().IsSingle() )
        return false;

    if( m_frame->IsContentModified() )
    {
        wxFileName fileName = m_frame->GetBoard()->GetFileName();
        wxString   saveMsg = _( "Current board will be closed, save changes to '%s' before "
                                "continuing?" );

        if( !HandleUnsavedChanges( m_frame, wxString::Format( saveMsg, fileName.GetFullName() ),
                                   [&]()->bool
                                   {
                                       return m_frame->SaveBoard();
                                   } ) )
        {
            return false;
        }
    }
    else if( !m_frame->GetBoard()->IsEmpty() )
    {
        if( !IsOK( m_frame, _( "Current Board will be closed. Continue?" ) ) )
            return false;
    }

    m_frame->SaveProjectLocalSettings();

    m_frame->GetBoard()->ClearProject();
    m_frame->GetSettingsManager()->UnloadProject( &m_frame->Prj() );

    if( !m_frame->Clear_Pcb( false ) )
        return false;

    m_frame->LoadProjectSettings();
    m_frame->LoadDrawingSheet();

    m_frame->OnBoardLoaded();
    m_frame->OnModify();

    return 0;
}


bool PCB_EDIT_FRAME::SaveBoard( bool aSaveAs, bool aSaveCopy )
{
    if( !aSaveAs )
    {
        if( !GetBoard()->GetFileName().IsEmpty() )
        {
            if( SavePcbFile( Prj().AbsolutePath( GetBoard()->GetFileName() ) ) )
            {
                m_autoSaveRequired = false;
                return true;
            }

            return false;
        }
    }

    wxString orig_name;

    wxFileName::SplitPath( GetBoard()->GetFileName(), nullptr, nullptr, &orig_name, nullptr );

    if( orig_name.IsEmpty() )
        orig_name = NAMELESS_PROJECT;

    wxFileName savePath( Prj().GetProjectFullName() );

    if( !savePath.IsOk() || !savePath.IsDirWritable() )
    {
        savePath = GetMruPath();

        if( !savePath.IsOk() || !savePath.IsDirWritable() )
            savePath = PATHS::GetDefaultUserProjectsPath();
    }

    wxFileName  fn( savePath.GetPath(), orig_name, FILEEXT::KiCadPcbFileExtension );
    wxString    filename = fn.GetFullPath();
    bool        createProject = false;
    bool        success = false;

    if( AskSaveBoardFileName( this, &filename, &createProject ) )
    {
        if( aSaveCopy )
        {
            success = SavePcbCopy( EnsureFileExtension( filename, FILEEXT::KiCadPcbFileExtension ), createProject );
        }
        else
        {
            success = SavePcbFile( filename, aSaveAs, createProject );

            if( success )
                m_autoSaveRequired = false;
        }
    }

    return success;
}


int PCB_EDIT_FRAME::inferLegacyEdgeClearance( BOARD* aBoard, bool aShowUserMsg )
{
    PCB_LAYER_COLLECTOR collector;

    collector.SetLayerId( Edge_Cuts );
    collector.Collect( aBoard, GENERAL_COLLECTOR::AllBoardItems );

    int  edgeWidth = -1;
    bool mixed = false;

    for( int i = 0; i < collector.GetCount(); i++ )
    {
        if( collector[i]->Type() == PCB_SHAPE_T )
        {
            int itemWidth = static_cast<PCB_SHAPE*>( collector[i] )->GetWidth();

            if( edgeWidth != -1 && edgeWidth != itemWidth )
            {
                mixed = true;
                edgeWidth = std::max( edgeWidth, itemWidth );
            }
            else
            {
                edgeWidth = itemWidth;
            }
        }
    }

    if( mixed && aShowUserMsg )
    {
        // If they had different widths then we can't ensure that fills will be the same.
        DisplayInfoMessage( this,
                            _( "If the zones on this board are refilled the Copper Edge "
                               "Clearance setting will be used (see Board Setup > Design "
                               "Rules > Constraints).\n This may result in different fills "
                               "from previous KiCad versions which used the line thicknesses "
                               "of the board boundary on the Edge Cuts layer." ) );
    }

    return std::max( 0, edgeWidth / 2 );
}


bool PCB_EDIT_FRAME::OpenProjectFiles( const std::vector<wxString>& aFileSet, int aCtl )
{
    LIXTEEN_PERF_SCOPE perf( "board.open" );
    // This is for python:
    if( aFileSet.size() != 1 )
    {
        DisplayError( this, wxString::Format( "Pcbnew:%s() takes a single filename", __func__ ) );
        return false;
    }

    wxString   fullFileName( aFileSet[0] );
    wxFileName wx_filename( fullFileName );
    wxString   msg;

    if( Kiface().IsSingle() )
        KIPLATFORM::APP::RegisterApplicationRestart( fullFileName );

    // We insist on caller sending us an absolute path, if it does not, we say it's a bug.
    wxASSERT_MSG( wx_filename.IsAbsolute(), wxT( "Path is not absolute!" ) );

    std::unique_ptr<LOCKFILE> lock = std::make_unique<LOCKFILE>( fullFileName );

    if( !lock->Valid() && lock->IsLockedByMe() )
    {
        // If we cannot acquire the lock but we appear to be the one who locked it, check to
        // see if there is another KiCad instance running.  If not, then we can override the
        // lock.  This could happen if KiCad crashed or was interrupted.

        if( !Pgm().SingleInstance()->IsAnotherRunning() )
            lock->OverrideLock();
    }

    if( !lock->Valid() )
    {
        // If project-level lock override was already granted, silently override this file's lock
        if( Prj().IsLockOverrideGranted() )
        {
            lock->OverrideLock();
        }
        else
        {
            msg.Printf( _( "PCB '%s' is already open by '%s' at '%s'." ),
                        wx_filename.GetFullName(),
                        lock->GetUsername(),
                        lock->GetHostname() );

            if( !AskOverrideLock( this, msg ) )
                return false;

            lock->OverrideLock();
        }
    }

    const bool managedImport = ( aCtl & KICTL_NONKICAD_ONLY ) && m_importProperties
                               && m_importProperties->count( "lixteen_managed_import" );
    const bool nonInteractive = managedImport
                                || ( m_importProperties && m_importProperties->count( "lixteen_non_interactive" ) );

    if( managedImport )
        s_lastPcbImportDiagnostics.clear();

    if( !nonInteractive && IsContentModified() )
    {
        if( !HandleUnsavedChanges( this, _( "The current PCB has been modified.  Save changes?" ),
                                   [&]() -> bool
                                   {
                                       return SavePcbFile( GetBoard()->GetFileName() );
                                   } ) )
        {
            return false;
        }
    }

    wxFileName pro = fullFileName;
    pro.SetExt( FILEEXT::ProjectFileExtension );

    bool is_new = !wxFileName::IsFileReadable( fullFileName )
                  && !LixteenHasSessionStageRedirect( fullFileName );

    wxString previousBoardFileName = GetBoard() ? GetBoard()->GetFileName() : wxString();

    // If its a non-existent PCB and caller thinks it exists
    if( is_new && !( aCtl & KICTL_CREATE ) )
    {
        if( nonInteractive )
            return false;

        // notify user that fullFileName does not exist, ask if user wants to create it.
        msg.Printf( _( "PCB '%s' does not exist. Do you wish to create it?" ), fullFileName );

        if( !IsOK( this, msg ) )
            return false;
    }

    // Get rid of any existing warnings about the old board
    GetInfoBar()->Dismiss();

    if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
        statusBar->ClearWarningMessages( "load" );

    LIXTEEN_PCB_IMPORT_SILENT_PROGRESS                silentProgress;
    std::unique_ptr<LIXTEEN_BOTTOM_PROGRESS_REPORTER> bottomProgress;
    std::unique_ptr<WX_PROGRESS_REPORTER>             modalProgress;

    if( !nonInteractive )
    {
        if( !Kiface().IsSingle() && LixteenHasBottomLoadStatusSink() )
        {
            const wxString docShortName = wxFileName( fullFileName ).GetFullName();
            bottomProgress              = std::make_unique<LIXTEEN_BOTTOM_PROGRESS_REPORTER>(
                    this, docShortName.IsEmpty() ? fullFileName : docShortName, 1, true, !is_new );
        }
        else
        {
            modalProgress = std::make_unique<WX_PROGRESS_REPORTER>(
                    this, is_new ? _( "Create PCB" ) : _( "Load PCB" ), 1, PR_CAN_ABORT );
        }
    }

    PROGRESS_REPORTER& progressReporter =
            bottomProgress ? static_cast<PROGRESS_REPORTER&>( *bottomProgress )
                           : ( modalProgress ? static_cast<PROGRESS_REPORTER&>( *modalProgress )
                                             : static_cast<PROGRESS_REPORTER&>( silentProgress ) );
    auto hideProgressReporter = [&]()
    {
        if( bottomProgress )
            bottomProgress->Hide();
        if( modalProgress )
            modalProgress->Hide();
    };
    WX_STRING_REPORTER       loadReporter;
    LOAD_INFO_REPORTER_SCOPE loadReporterScope( &loadReporter );

    // No save prompt (we already prompted above), and only reset to a new blank board if new
    Clear_Pcb( false, !is_new );
    perf.Mark( "prepare" );

    PCB_IO_MGR::PCB_FILE_T pluginType = PCB_IO_MGR::KICAD_SEXP;

    if( !is_new )
    {
        const wxString stagedPcb = LixteenResolveSessionStageReadPath( fullFileName );
        if( !stagedPcb.IsEmpty() && !wxFileName::IsFileReadable( fullFileName ) )
            pluginType = PCB_IO_MGR::KICAD_SEXP;
        else
            pluginType = PCB_IO_MGR::FindPluginTypeFromBoardPath( fullFileName, aCtl );
    }

    if( pluginType == PCB_IO_MGR::FILE_TYPE_NONE )
    {
        hideProgressReporter();

        msg = wxString::Format( _( "File format is not supported: '%s'" ), fullFileName );
        loadReporter.Report( msg, RPT_SEVERITY_ERROR );

        if( managedImport )
            LixteenRecordPcbMessages( loadReporter.GetMessages(), lixteen::workbench::DiagnosticSeverity::Error );

        if( !nonInteractive )
            DisplayErrorMessage( this, _( "File format is not supported" ), wxEmptyString );

        return false;
    }

    bool converted =  pluginType != PCB_IO_MGR::LEGACY && pluginType != PCB_IO_MGR::KICAD_SEXP;

    // Loading a project should only be done under carefully considered circumstances.

    // The calling code should know not to ask me here to change projects unless
    // it knows what consequences that will have on other KIFACEs running and using
    // this same PROJECT.  It can be very harmful if that calling code is stupid.
    SETTINGS_MANAGER* mgr = GetSettingsManager();
    bool              setProject;

    if( Kiface().IsSingle() || !( aCtl & KICTL_NONKICAD_ONLY ) )
        setProject = pro.GetFullPath() != mgr->Prj().GetProjectFullName();
    else
        setProject = Prj().GetProjectFullName().IsEmpty();

    if( setProject )
    {
        // calls SaveProject
        SaveProjectLocalSettings();

        GetBoard()->ClearProject();
        mgr->UnloadProject( &mgr->Prj() );

        mgr->LoadProject( pro.GetFullPath() );

        if( Kiface().IsSingle() )
        {
            // Standalone opens can switch to a different project.  Preload libraries after the
            // project switch so the board load sees project-local library tables.
            Kiface().PreloadLibraries( &Kiway() );
            Pgm().PreloadDesignBlockLibraries( &Kiway() );
        }

        // Do not allow saving a project if one doesn't exist.  This normally happens if we are
        // opening a board that has been moved from its project folder.
        // For converted projects, we don't want to set the read-only flag because we want a
        // project to be saved for the new file in case things like netclasses got migrated.
        Prj().SetReadOnly( !pro.Exists() && !converted );
    }
    else if( !Kiface().IsSingle() )
    {
        // Because the workbench defers PCB footprint preloading until the PCB editor is actually
        // opened, trigger an on-demand background preload once per project here.
        static wxString s_lastEmbeddedPreloadedProj;
        const wxString  curProj = Prj().GetProjectFullName();
        if( curProj != s_lastEmbeddedPreloadedProj )
        {
            s_lastEmbeddedPreloadedProj = curProj;
            wxWeakRef<PCB_EDIT_FRAME> selfRef( this );
            CallAfter(
                [selfRef, curProj]()
                {
                    if( !selfRef || selfRef->IsBeingDeleted() || selfRef->m_isClosing )
                        return;
                    if( selfRef->Prj().GetProjectFullName() != curProj )
                        return;
                    Kiface().PreloadLibraries( &selfRef->Kiway() );
                } );
        }
    }

    // Crash-recovery: when zip-format autosave is active, look for autosave files newer than
    // the saved board and offer to recover them before the load happens.
    if( !is_new && !LixteenHasSessionStageRedirect( fullFileName ) )
        CheckForAutosaveFiles( wx_filename.GetPath(), { FILEEXT::KiCadPcbFileExtension } );

    if( is_new )
    {
        // Link the existing blank board to the new project
        GetBoard()->SetProject( &Prj() );

        GetBoard()->SetFileName( fullFileName );

        OnModify();
    }
    else
    {
        BOARD*              loadedBoard = nullptr;   // it will be set to non-NULL if loaded OK
        IO_RELEASER<PCB_IO> pi( PCB_IO_MGR::FindPlugin( pluginType ) );

        if( LAYER_MAPPABLE_PLUGIN* mappable_pi = dynamic_cast<LAYER_MAPPABLE_PLUGIN*>( pi.get() ) )
        {
            if( !nonInteractive && !ADVANCED_CFG::GetCfg().m_ImportSkipLayerMapping )
            {
                mappable_pi->RegisterCallback( std::bind( DIALOG_MAP_LAYERS::RunModal,
                                                          this, std::placeholders::_1 ) );
            }
            else if( nonInteractive )
            {
                loadReporter.Report(
                        _( "Auto-mapped external PCB layers using built-in layer rules." ),
                        RPT_SEVERITY_INFO );
            }
        }

        if( PROJECT_CHOOSER_PLUGIN* chooser_pi = dynamic_cast<PROJECT_CHOOSER_PLUGIN*>( pi.get() ) )
        {
            if( nonInteractive )
            {
                chooser_pi->RegisterCallback(
                        [&]( const std::vector<IMPORT_PROJECT_DESC>& aDescs )
                        {
                            if( aDescs.size() > 1 )
                            {
                                loadReporter.Report(
                                        wxString::Format( _( "Multiple PCB candidates found (%zu); auto-selecting '%s'." ),
                                                          aDescs.size(), aDescs.front().ComboName ),
                                        RPT_SEVERITY_INFO );
                            }

                            return aDescs.empty()
                                           ? std::vector<IMPORT_PROJECT_DESC>{}
                                           : std::vector<IMPORT_PROJECT_DESC>{ aDescs.front() };
                        } );
            }
            else
            {
                chooser_pi->RegisterCallback( std::bind( DIALOG_IMPORT_CHOOSE_PROJECT::RunModal,
                                                         this,
                                                         std::placeholders::_1 ) );
            }
        }

        bool failedLoad = false;

        // importer template footprints, captured at load for reconciliation
        std::vector<std::unique_ptr<FOOTPRINT>> importedLibFootprints;

        try
        {
            if( pi == nullptr )
            {
                // There was no plugin found, e.g. due to invalid file extension, file header,...
                THROW_IO_ERROR( _( "File format is not supported" ) );
            }

            std::map<std::string, UTF8> props;

            if( m_importProperties )
                props.insert( m_importProperties->begin(), m_importProperties->end() );

            // PCB_IO_EAGLE can use this info to center the BOARD, but it does not yet.
            props["page_width"] = std::to_string( GetPageSizeIU().x );
            props["page_height"] = std::to_string( GetPageSizeIU().y );

            if( nonInteractive )
            {
                pi->SetQueryUserCallback(
                        [&]( wxString aTitle, int aIcon, wxString aMessage, wxString aAction ) -> bool
                        {
                            wxUnusedVar( aTitle );
                            wxUnusedVar( aIcon );
                            wxUnusedVar( aAction );
                            loadReporter.Report( aMessage, RPT_SEVERITY_WARNING );
                            return true;
                        } );
            }
            else
            {
                pi->SetQueryUserCallback(
                        [&]( wxString aTitle, int aIcon, wxString aMessage, wxString aAction ) -> bool
                        {
                            KIDIALOG dlg( nullptr, aMessage, aTitle, wxOK | wxCANCEL | aIcon );

                            if( !aAction.IsEmpty() )
                                dlg.SetOKLabel( aAction );

                            dlg.DoNotShowCheckbox( aMessage, 0 );

                            return dlg.ShowModal() == wxID_OK;
                        } );
            }

#if USE_INSTRUMENTATION
            // measure the time to load a BOARD.
            int64_t startTime = GetRunningMicroSecs();
#endif
            // Use loadReporter for import issues - they will be shown in the status bar
            // warning icon instead of a modal dialog
            if( nonInteractive || config()->m_System.show_import_issues )
                pi->SetReporter( &loadReporter );
            else
                pi->SetReporter( &NULL_REPORTER::GetInstance() );

            pi->SetProgressReporter( &progressReporter );
            loadedBoard = pi->LoadBoard( fullFileName, nullptr, &props, &Prj() );
            perf.Mark( "read" );

            // grab cached lib footprints while the plugin is alive, for reconciliation below
            if( loadedBoard && ( aCtl & KICTL_IMPORT_LIB ) )
            {
                try
                {
                    for( FOOTPRINT* fp : pi->GetImportedCachedLibraryFootprints() )
                        importedLibFootprints.emplace_back( fp );
                }
                catch( const IO_ERROR& )
                {
                    // no cached library, reconcile from placed only
                }
            }

#if USE_INSTRUMENTATION
            int64_t stopTime = GetRunningMicroSecs();
            printf( "PCB_IO::Load(): %u usecs\n", stopTime - startTime );
#endif
        }
        catch( const FUTURE_FORMAT_ERROR& ffe )
        {
            msg.Printf( _( "Error loading PCB '%s'." ), fullFileName );
            hideProgressReporter();
            loadReporter.Report( msg + wxS( ": " ) + ffe.Problem(), RPT_SEVERITY_ERROR );
            if( !nonInteractive )
                DisplayErrorMessage( this, msg, ffe.Problem() );

            failedLoad = true;
        }
        catch( const IO_ERROR& ioe )
        {
            hideProgressReporter();
            if( ioe.Problem() != wxT( "CANCEL" ) )
            {
                msg.Printf( _( "Error loading PCB '%s'." ), fullFileName );
                loadReporter.Report( msg + wxS( ": " ) + ioe.What(), RPT_SEVERITY_ERROR );
                if( !nonInteractive )
                    DisplayErrorMessage( this, msg, ioe.What() );
            }

            failedLoad = true;
        }
        catch( const std::bad_alloc& )
        {
            msg.Printf( _( "Memory exhausted loading PCB '%s'" ), fullFileName );
            hideProgressReporter();
            loadReporter.Report( msg, RPT_SEVERITY_ERROR );
            if( !nonInteractive )
                DisplayErrorMessage( this, msg, wxEmptyString );

            failedLoad = true;
        }
        catch( const std::exception& exc )
        {
            msg.Printf( _( "Unhandled error loading PCB '%s': %s" ),
                        fullFileName, wxString::FromUTF8( exc.what() ) );
            hideProgressReporter();
            loadReporter.Report( msg, RPT_SEVERITY_ERROR );
            if( !nonInteractive )
                DisplayErrorMessage( this, msg, wxEmptyString );

            failedLoad = true;
        }

        if( failedLoad || !loadedBoard )
        {
            // We didn't create a new blank board above, so do that now
            Clear_Pcb( false );

            if( managedImport )
                LixteenRecordPcbMessages( loadReporter.GetMessages(), lixteen::workbench::DiagnosticSeverity::Error );

            // Show any messages collected before the failure
            if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
                statusBar->AddWarningMessages( "load", loadReporter.GetMessages() );

            return false;
        }

        if( converted && GetPcbNewSettings()->m_ImportKeepKiCadLayerNames )
        {
            for( PCB_LAYER_ID layer : loadedBoard->GetEnabledLayers().Seq() )
                loadedBoard->SetLayerName( layer, wxEmptyString );
        }

        if( converted && ( aCtl & KICTL_NONKICAD_ONLY ) )
        {
            LixteenNormalizeImportedBoardLayersAndOutlines( loadedBoard, loadReporter );
            LixteenAlignImportedBoardToGrid( loadedBoard, GetPcbNewSettings() );
            LixteenHarmonizeImportedBoardDrcRules( loadedBoard, loadReporter );
        }

        // This fixes a focus issue after the progress reporter is done on GTK.  It shouldn't
        // cause any issues on macOS and Windows.  If it does, it will have to be conditionally
        // compiled.
        if( Kiface().IsSingle() )
            Raise();

        // Skip (possibly expensive) connectivity build here; we build it below after load
        progressReporter.AddPhases( 1 );
        progressReporter.AdvancePhase( _( "Finalizing board" ) );
        progressReporter.KeepRefreshing();

        PROF_TIMER postLoadTimer;
        SetBoard( loadedBoard, false, &progressReporter );
        perf.Mark( "attach" );
        wxLogTrace( traceAllegroPerf, wxT( "Post-load SetBoard: %.3f ms" ),
                    postLoadTimer.msecs( true ) );

        if( loadedBoard->m_LegacyDesignSettingsLoaded )
        {
            Prj().SetReadOnly( false );

            // Before we had a copper edge clearance setting, the edge line widths could be used
            // as a kludge to control them.  So if there's no setting then infer it from the
            // edge widths.
            if( !loadedBoard->m_LegacyCopperEdgeClearanceLoaded )
            {
                // Do not show the inferred edge clearance warning dialog when loading third
                // party boards.  For some reason the dialog completely hangs all of KiCad and
                // the imported board cannot be saved.
                int edgeClearance = inferLegacyEdgeClearance( loadedBoard, !converted );
                loadedBoard->GetDesignSettings().m_CopperEdgeClearance = edgeClearance;
            }

            // On save; design settings will be removed from the board
            loadedBoard->SetModified();
        }

        // Move legacy view settings to local project settings
        if( !loadedBoard->m_LegacyVisibleLayers.test( Rescue ) )
        {
            Prj().GetLocalSettings().m_VisibleLayers = loadedBoard->m_LegacyVisibleLayers;
            loadedBoard->SetModified();
        }

        if( !loadedBoard->m_LegacyVisibleItems.test( GAL_LAYER_INDEX( GAL_LAYER_ID_BITMASK_END ) ) )
        {
            Prj().GetLocalSettings().m_VisibleItems = loadedBoard->m_LegacyVisibleItems;
            loadedBoard->SetModified();
        }

        if( !loadedBoard->SynchronizeComponentClasses( std::unordered_set<wxString>() ) )
        {
            m_infoBar->RemoveAllButtons();
            m_infoBar->AddCloseButton();
            m_infoBar->ShowMessage( _( "Could not load component class assignment rules" ),
                                    wxICON_WARNING, WX_INFOBAR::MESSAGE_TYPE::GENERIC );
        }

        // we should not ask PCB_IOs to do these items:
        loadedBoard->BuildListOfNets();
        wxLogTrace( traceAllegroPerf, wxT( "Post-load BuildListOfNets: %.3f ms" ),
                    postLoadTimer.msecs( true ) );

        progressReporter.KeepRefreshing();

        m_toolManager->RunAction( PCB_ACTIONS::repairBoard, true);
        wxLogTrace( traceAllegroPerf, wxT( "Post-load repairBoard: %.3f ms" ),
                    postLoadTimer.msecs( true ) );

        progressReporter.KeepRefreshing();

        m_toolManager->RunAction( PCB_ACTIONS::rehatchShapes );
        wxLogTrace( traceAllegroPerf, wxT( "Post-load rehatchShapes: %.3f ms" ),
                    postLoadTimer.msecs( true ) );

        progressReporter.KeepRefreshing();

        if( loadedBoard->IsModified() || LixteenHasSessionStageRedirect( fullFileName ) )
            OnModify();
        else
            GetScreen()->SetContentModified( false );

        if( ( pluginType == PCB_IO_MGR::LEGACY )
         || ( pluginType == PCB_IO_MGR::KICAD_SEXP
                && loadedBoard->GetFileFormatVersionAtLoad() < SEXPR_BOARD_FILE_VERSION
                && loadedBoard->GetGenerator().Lower() != wxT( "gerbview" ) ) )
        {
            m_infoBar->RemoveAllButtons();
            m_infoBar->AddCloseButton();
            m_infoBar->ShowMessage( _( "This file was created by an older version of KiCad. "
                                       "It will be converted to the new format when saved." ),
                                    wxICON_WARNING, WX_INFOBAR::MESSAGE_TYPE::OUTDATED_SAVE );
        }

        // extract a project fp library and re-link board FPIDs so update-from-schematic works
        if( aCtl & KICTL_IMPORT_LIB )
            reconcileImportedFootprintLibraries( std::move( importedLibFootprints ), fullFileName );
    }

    {
        wxString fname;

        if( !managedImport && !previousBoardFileName.IsEmpty() && ( aCtl & KICTL_NONKICAD_ONLY ) && !setProject )
        {
            fname = previousBoardFileName;
        }
        else
        {
            wxFileName fn;

            fn.SetPath( Prj().GetProjectPath() );
            fn.SetName( Prj().GetProjectName() );
            fn.SetExt( FILEEXT::KiCadPcbFileExtension );

            fname = fn.GetFullPath();

            fname.Replace( WIN_STRING_DIR_SEP, UNIX_STRING_DIR_SEP );
        }

        GetBoard()->SetFileName( fname );
    }

    // Lock the file newly opened:
    m_file_checker.reset( lock.release() );

    if( !converted )
        UpdateFileHistory( GetBoard()->GetFileName() );

    std::vector<ZONE*> toFill;

    // Rebuild list of nets (full ratsnest rebuild)
    PROF_TIMER connectivityTimer;
    GetBoard()->BuildConnectivity( &progressReporter );
    perf.Mark( "connectivity" );
    wxLogTrace( traceAllegroPerf, wxT( "Post-load BuildConnectivity: %.3f ms" ),
                connectivityTimer.msecs( true ) );

    // Load project settings after setting up board; some of them depend on the nets list
    LoadProjectSettings();
    LoadDrawingSheet();
    wxLogTrace( traceAllegroPerf, wxT( "Post-load LoadProjectSettings+DrawingSheet: %.3f ms" ),
                connectivityTimer.msecs( true ) );

    // Resolve DRC exclusions after project settings are loaded
    ResolveDRCExclusions( true );

    // Initialise caches used by component classes
    GetBoard()->GetComponentClassManager().RebuildRequiredCaches();

    // Initialise time domain tuning caches
    GetBoard()->GetLengthCalculation()->SynchronizeTuningProfileProperties();
    wxLogTrace( traceAllegroPerf, wxT( "Post-load DRC+ComponentClass+Tuning caches: %.3f ms" ),
                connectivityTimer.msecs( true ) );

    // Syncs the UI (appearance panel, etc) with the loaded board and project
    OnBoardLoaded();
    perf.Mark( "ui" );
    wxLogTrace( traceAllegroPerf, wxT( "Post-load OnBoardLoaded: %.3f ms" ),
                connectivityTimer.msecs( true ) );
    wxLogTrace( traceAllegroPerf, wxT( "=== Post-load pipeline total: %.3f ms ===" ),
                connectivityTimer.msecs() );

    // Refresh the 3D view, if any
    EDA_3D_VIEWER_FRAME* draw3DFrame = Get3DViewerFrame();

    if( draw3DFrame )
        draw3DFrame->NewDisplay();
#if 0 && defined(DEBUG)
    // Output the board object tree to stdout, but please run from command prompt:
    GetBoard()->Show( 0, std::cout );
#endif

    // from EDA_APPL which was first loaded BOARD only:
    {
        /* For an obscure reason the focus is lost after loading a board file
         * when starting up the process.
         * (seems due to the recreation of the layer manager after loading the file)
         * Give focus to main window and Drawpanel
         * must be done for these 2 windows (for an obscure reason ...)
         * Linux specific
         * This is more a workaround than a fix.
         */
        SetFocus();
        GetCanvas()->SetFocus();
    }

    if( !setProject )
    {
        // If we didn't reload the project, we still need to call ProjectChanged() to ensure
        // frame-specific initialization happens (like registering the autosave saver).
        // When running under the project manager, KIWAY::ProjectChanged() was called before
        // this frame existed, so we need to call our own ProjectChanged() now.
        ProjectChanged();
    }

    if( managedImport && converted )
    {
        // Auto-expand page frame when an imported board exceeds/collides with the default sheet
        // (preserves existing board coordinates whenever possible).
        double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
        if( LixteenGetBoardContentBoxMm( minX, minY, maxX, maxY ) )
        {
            const PAGE_INFO& pi   = GetBoard()->GetPageSettings();
            const auto       defs = lixteen::sch::GetActiveTitleBlockDefaults();
            const auto       col  = lixteen::sch::EvaluateBoardFrameCollision(
                    pi.GetWidthMM(), pi.GetHeightMM(), defs.config, true, minX, minY, maxX, maxY, true );
            if( col.hitsTitleBlock || col.outsideFrame )
                LixteenApplyQuickPageSize( "", false, 0.0, 0.0, "standard", true, nullptr );
        }

        Prj().SetReadOnly( false );
        GetBoard()->SynchronizeNetsAndNetClasses( true );
        GetSettingsManager()->SaveProject();

        if( !SavePcbFile( GetBoard()->GetFileName(), false, false ) )
            loadReporter.Report( _( "Failed to save converted KiCad PCB file." ), RPT_SEVERITY_ERROR );

        LixteenRecordPcbMessages( loadReporter.GetMessages(), lixteen::workbench::DiagnosticSeverity::Info );
    }

    LixteenSyncSchematicDiffPairsToBoard( GetBoard(), Prj(), nullptr );

    if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
        statusBar->AddWarningMessages( "load", loadReporter.GetMessages() );

    return true;
}


bool PCB_EDIT_FRAME::SavePcbFile( const wxString& aFileName, bool addToHistory,
                                  bool aChangeProject )
{
    // please, keep it simple.  prompting goes elsewhere.
    wxFileName pcbFileName = aFileName;

    if( pcbFileName.GetExt() == FILEEXT::LegacyPcbFileExtension )
        pcbFileName.SetExt( FILEEXT::KiCadPcbFileExtension );

    // Write through symlinks, don't replace them
    WX_FILENAME::ResolvePossibleSymlinks( pcbFileName );

    if( !IsWritable( pcbFileName ) )
    {
        wxString msg = wxString::Format( _( "Insufficient permissions to write file '%s'." ),
                                         pcbFileName.GetFullPath() );

        DisplayError( this, msg );
        return false;
    }

    // TODO: these will break if we ever go multi-board
    wxFileName projectFile( pcbFileName );
    wxFileName rulesFile( pcbFileName );
    wxString   msg;

    projectFile.SetExt( FILEEXT::ProjectFileExtension );
    rulesFile.SetExt( FILEEXT::DesignRulesFileExtension );

    if( projectFile.FileExists() )
    {
        GetSettingsManager()->SaveProject();
    }
    else if( aChangeProject )
    {
        Prj().SetReadOnly( false );
        GetSettingsManager()->SaveProjectAs( projectFile.GetFullPath() );
    }

    wxFileName currentRules( GetDesignRulesPath() );

    if( currentRules.FileExists() && !rulesFile.FileExists() && aChangeProject )
        KiCopyFile( currentRules.GetFullPath(), rulesFile.GetFullPath(), msg );

    if( !msg.IsEmpty() )
    {
        DisplayError( this, wxString::Format( _( "Error saving custom rules file '%s'." ),
                                              rulesFile.GetFullPath() ) );
    }

    if( projectFile.FileExists() )
    {
        // Save various DRC parameters, such as violation severities (which may have been
        // edited via the DRC dialog as well as the Board Setup dialog), DRC exclusions, etc.
        saveProjectSettings();

        GetBoard()->SynchronizeProperties();
        GetBoard()->SynchronizeNetsAndNetClasses( false );
    }

    wxString   lowerTxt;

    // On Windows, ensure the target file is writeable by clearing problematic attributes like
    // hidden or read-only. This can happen when files are synced via cloud services.
    if( pcbFileName.FileExists() )
        KIPLATFORM::IO::MakeWriteable( pcbFileName.GetFullPath() );

    try
    {
        IO_RELEASER<PCB_IO> pi( PCB_IO_MGR::FindPlugin( PCB_IO_MGR::KICAD_SEXP ) );

        pi->SaveBoard( pcbFileName.GetFullPath(), GetBoard(), nullptr );
    }
    catch( const IO_ERROR& ioe )
    {
        DisplayError( this, wxString::Format( _( "Error saving board file '%s'.\n%s" ),
                                              pcbFileName.GetFullPath(),
                                              ioe.What() ) );
        return false;
    }

    WX_STRING_REPORTER backupReporter;

    if( !Kiface().IsSingle() )
        GetSettingsManager()->TriggerBackupIfNeeded( backupReporter );

    GetBoard()->SetFileName( pcbFileName.GetFullPath() );

    // Update the lock in case it was a Save As
    LockFile( pcbFileName.GetFullPath() );

    // Put the saved file in File History if requested
    if( addToHistory )
        UpdateFileHistory( GetBoard()->GetFileName() );

    lowerTxt.Printf( _( "File '%s' saved." ), pcbFileName.GetFullPath() );

    SetStatusText( lowerTxt, 0 );

    // Get rid of the old version conversion warning, or any other dismissable warning :)
    if( m_infoBar->GetMessageType() == WX_INFOBAR::MESSAGE_TYPE::OUTDATED_SAVE )
        m_infoBar->Dismiss();

    if( m_infoBar->IsShownOnScreen() && m_infoBar->HasCloseButton() )
        m_infoBar->Dismiss();

    if( backupReporter.HasMessage() )
    {
        wxString backupMsg = backupReporter.GetMessages();
        m_infoBar->ShowMessageFor( backupMsg.Trim(), 10000, wxICON_WARNING );
    }

    GetScreen()->SetContentModified( false );
    LixteenClearSessionStageRedirect( pcbFileName.GetFullPath(), true );
    UpdateTitle();
    UpdateStatusBar();

    // Capture entire project state for PCB save events. Skip when running standalone
    // without a project loaded - the save path can land anywhere on the filesystem and
    // there is no project context for a snapshot to live under.
    if( !Prj().IsNullProject() )
    {
        Kiway().LocalHistory().RunRegisteredSaversAndCommit( Prj().GetProjectPath(), wxS( "PCB Save" ), wxS( "pcb" ) );

        // Drop the autosave file for the board we just persisted.  Scope to the PCB
        // source so a concurrent open eeschema does not lose recovery data for an
        // unsaved schematic sheet.  RunRegisteredSaversAndCommit above is a no-op when
        // format is ZIP; this call is conversely a no-op in INCREMENTAL mode.
        Kiway().LocalHistory().RemoveAutosaveFiles( Prj().GetProjectPath(), { pcbFileName.GetFullPath() } );
    }

    if( m_autoSaveTimer )
        m_autoSaveTimer->Stop();

    m_autoSavePending = false;
    m_autoSaveRequired = false;
    return true;
}


namespace
{

struct LIXTEEN_PARKED_PCB_BUNDLE final : public LIXTEEN_PARKED_DOC_BUNDLE
{
    std::unique_ptr<BOARD>          board;
    std::vector<PICKED_ITEMS_LIST*> undoCommands;
    std::vector<PICKED_ITEMS_LIST*> redoCommands;
    wxString                        boardFilePath;
    PCB_LAYER_ID                    activeLayer      = F_Cu;
    VECTOR2D                        viewCenter       = VECTOR2D( 0.0, 0.0 );
    double                          viewScale        = 1.0;
    bool                            hasSavedViewport = false;
    bool                            isModified       = false;
    bool                            zoneFillsDirty   = false;
    std::uint64_t                   estimatedBytes   = 0;

    ~LIXTEEN_PARKED_PCB_BUNDLE() override
    {
        auto clearCmdVec = []( std::vector<PICKED_ITEMS_LIST*>& aVec )
        {
            for( PICKED_ITEMS_LIST* cmd : aVec )
            {
                if( cmd )
                {
                    cmd->ClearListAndDeleteItems( []( EDA_ITEM* aItem ) { delete aItem; } );
                    delete cmd;
                }
            }
            aVec.clear();
        };

        clearCmdVec( undoCommands );
        clearCmdVec( redoCommands );
        board.reset();
    }

    FRAME_T GetFrameType() const override { return FRAME_PCB_EDITOR; }

    wxString GetPrimaryFilePath() const override { return boardFilePath; }

    std::vector<wxString> GetTrackedFilePaths() const override
    {
        std::vector<wxString> out;
        if( !boardFilePath.IsEmpty() )
        {
            out.push_back( boardFilePath );
            const wxString staged = LixteenResolveSessionStageReadPath( boardFilePath );
            if( !staged.IsEmpty() )
                out.push_back( staged );
        }
        return out;
    }

    std::uint64_t GetEstimatedBytes() const override { return estimatedBytes; }

    bool IsModified() const override { return isModified; }

    void ClearModifiedFlag() override
    {
        isModified = false;
        if( board )
            board->ClearFlags( IS_CHANGED );
    }
};

std::uint64_t EstimateParkedBoardBytes( const BOARD*                         aBoard,
                                        const std::vector<PICKED_ITEMS_LIST*>& aUndo,
                                        const std::vector<PICKED_ITEMS_LIST*>& aRedo )
{
    if( !aBoard )
        return 0;

    std::uint64_t total = 4ULL * 1024ULL * 1024ULL;
    total += static_cast<std::uint64_t>( aBoard->Footprints().size() ) * 12288ULL;
    total += static_cast<std::uint64_t>( aBoard->Tracks().size() ) * 512ULL;
    total += static_cast<std::uint64_t>( aBoard->Drawings().size() ) * 768ULL;

    for( const ZONE* z : aBoard->Zones() )
    {
        if( !z )
            continue;
        total += 65536ULL;
        if( const SHAPE_POLY_SET* outline = z->Outline() )
            total += static_cast<std::uint64_t>( outline->TotalVertices() ) * 64ULL;
        for( PCB_LAYER_ID layer : z->GetLayerSet().CuStack() )
        {
            if( const auto& poly = z->GetFilledPolysList( layer ) )
                total += static_cast<std::uint64_t>( poly->TotalVertices() ) * 128ULL;
        }
    }

    total += static_cast<std::uint64_t>( aUndo.size() + aRedo.size() ) * 4096ULL;
    return total;
}

}  // namespace


void PCB_EDIT_FRAME::LixteenEnterEmptyStandby()
{
    if( m_isClosing || IsBeingDeleted() )
        return;

    m_crossProbeFlashTimer.Stop();
    m_crossProbeFlashing = false;
    m_crossProbeFlashItems.clear();
    m_netnamesDebounceTimer.Stop();
    lixteen::wb::LixteenStopTargetBeacon( this );
    LixteenCloseMeasureInlineEditor();

    if( m_toolManager && m_pcb )
    {
        m_toolManager->RunAction( ACTIONS::cancelInteractive );
        m_toolManager->RunAction( ACTIONS::selectionClear );
    }

    if( GetInfoBar() )
        GetInfoBar()->Dismiss();
    if( m_loadNoticeInfoBar )
        m_loadNoticeInfoBar->Dismiss();

    if( GetBoard() )
        Kiway().LocalHistory().UnregisterSaver( GetBoard() );

    ReleaseFile();
    ClearUndoRedoList();
    if( GetScreen() )
        GetScreen()->SetContentModified( false );

    BOARD* standby = new BOARD();
    standby->SetFileName( wxEmptyString );
    standby->SetEnabledLayers( LSET().set() );
    standby->SetCopperLayerCount( 2 );
    standby->SetUserDefinedLayerCount( 4 );
    standby->SetVisibleLayers( LSET().set() );

    // Bind empty standby board without project settings registration (filename stays empty so
    // HasLoadedProjectDocument() == false).
    if( m_pcb && m_pcb != standby )
    {
        m_pcb->RemoveAllListeners();
        m_pcb->ClearProject();
    }
    PCB_BASE_EDIT_FRAME::SetBoard( standby, nullptr );
    SetPageSettings( standby->GetPageSettings() );
    if( GetScreen() )
        GetScreen()->InitDataPoints( GetPageSizeIU() );
    m_ZoneFillsDirty = false;
    UpdateVariantSelectionCtrl();
    if( m_appearancePanel )
        m_appearancePanel->OnBoardChanged();
    if( m_netInspectorPanel )
        m_netInspectorPanel->OnBoardChanged();
    UpdateTitle();
}


std::unique_ptr<LIXTEEN_PARKED_DOC_BUNDLE> PCB_EDIT_FRAME::LixteenParkCurrentDocumentForSwitch()
{
    if( m_isClosing || IsBeingDeleted() || !GetBoard() || !HasLoadedProjectDocument() )
        return nullptr;

    m_crossProbeFlashTimer.Stop();
    m_crossProbeFlashing = false;
    m_crossProbeFlashItems.clear();
    m_netnamesDebounceTimer.Stop();
    lixteen::wb::LixteenStopTargetBeacon( this );
    LixteenCloseMeasureInlineEditor();

    if( m_toolManager )
    {
        m_toolManager->RunAction( ACTIONS::cancelInteractive );
        m_toolManager->RunAction( ACTIONS::selectionClear );
    }

    auto destroyModeless = []( auto*& aDlg )
    {
        if( aDlg )
        {
            aDlg->Destroy();
            aDlg = nullptr;
        }
    };
    destroyModeless( m_findDialog );
    destroyModeless( m_inspectDrcErrorDlg );
    destroyModeless( m_inspectClearanceDlg );
    destroyModeless( m_inspectConstraintsDlg );
    destroyModeless( m_footprintDiffDlg );

    if( wxWindow* drcDlg = wxWindow::FindWindowByName( wxS( "DIALOG_DRC" ) ) )
        drcDlg->Close( true );

    if( GetInfoBar() )
        GetInfoBar()->Dismiss();
    if( m_loadNoticeInfoBar )
        m_loadNoticeInfoBar->Dismiss();

    if( !Prj().IsNullProject() && Prj().GetLocalSettings().ShouldAutoSave() )
    {
        if( m_netInspectorPanel )
            m_netInspectorPanel->SaveSettings();
        SaveProjectLocalSettings();
    }

    Kiway().LocalHistory().UnregisterSaver( GetBoard() );
    ReleaseFile();

    auto bundle              = std::make_unique<LIXTEEN_PARKED_PCB_BUNDLE>();
    bundle->boardFilePath    = GetBoard()->GetFileName();
    bundle->activeLayer      = GetActiveLayer();
    bundle->isModified       = IsContentModified() || GetBoard()->IsModified()
                               || LixteenHasSessionStageRedirect( bundle->boardFilePath );
    bundle->zoneFillsDirty   = m_ZoneFillsDirty;

    if( GetCanvas() && GetCanvas()->GetView() )
    {
        KIGFX::VIEW* view = GetCanvas()->GetView();
        if( view->GetScale() > 0.0 )
        {
            bundle->viewCenter       = view->GetCenter();
            bundle->viewScale        = view->GetScale();
            bundle->hasSavedViewport = true;
        }
    }

    std::swap( bundle->undoCommands, m_undoList.m_CommandsList );
    std::swap( bundle->redoCommands, m_redoList.m_CommandsList );
    if( GetScreen() )
        GetScreen()->SetContentModified( false );

    // Reset tools and clear GAL view while outgoing m_pcb is still live, then atomically swap in
    // standby without ever exposing m_pcb == nullptr or leaving dangling PCB_GRID_HELPER* listeners
    // attached to the parked BOARD!
    if( m_toolManager )
        m_toolManager->ResetTools( TOOL_BASE::MODEL_RELOAD );

    wxCommandEvent changingEvt( EDA_EVT_BOARD_CHANGING );
    ProcessEventLocally( changingEvt );

    if( PCB_DRAW_PANEL_GAL* canvas = GetCanvas() )
    {
        canvas->SetDrawingSheet( nullptr );
        canvas->GetView()->Clear();
        canvas->GetView()->InitPreview();
    }

    BOARD* standby = new BOARD();
    standby->SetFileName( wxEmptyString );
    // Mirror just the departing layer descriptors. The empty standby model
    // must not force the appearance panel through an all-layers configuration.
    standby->SetCopperLayerCount( m_pcb->GetCopperLayerCount() );
    standby->SetUserDefinedLayerCount( m_pcb->GetUserDefinedLayerCount() );
    standby->SetEnabledLayers( m_pcb->GetEnabledLayers() );
    for( PCB_LAYER_ID layer : m_pcb->GetEnabledLayers().Seq() )
        standby->SetLayerName( layer, m_pcb->GetLayerName( layer ) );
    standby->SetVisibleLayers( m_pcb->GetVisibleLayers() );
    standby->SetUserUnits( GetUserUnits() );
    {
        BOARD_DESIGN_SETTINGS& bds = standby->GetDesignSettings();
        bds.m_DRCEngine            = std::make_shared<DRC_ENGINE>( standby, &bds );
    }

    BOARD* outgoing = m_pcb;
    outgoing->RemoveAllListeners();
    outgoing->ClearProject();
    bundle->board.reset( outgoing );
    m_pcb = standby;

    if( EDA_3D_VIEWER_FRAME* draw3DFrame = Get3DViewerFrame() )
    {
        draw3DFrame->GetAdapter().SetBoard( standby );
        draw3DFrame->MarkDirtyWhileSuspended();
    }

    if( GetCanvas() )
    {
        if( KIGFX::RENDER_SETTINGS* rs = GetCanvas()->GetView()->GetPainter()->GetSettings() )
        {
            rs->SetDashLengthRatio( standby->GetPlotOptions().GetDashedLineDashRatio() );
            rs->SetGapLengthRatio( standby->GetPlotOptions().GetDashedLineGapRatio() );
        }
    }

    if( m_toolManager && GetCanvas() )
    {
        m_toolManager->SetEnvironment( standby, GetCanvas()->GetView(),
                                       GetCanvas()->GetViewControls(), config(), this );
        GetCanvas()->DisplayBoard( standby, nullptr );
        GetCanvas()->UpdateColors();
        m_toolManager->ResetTools( TOOL_BASE::MODEL_RELOAD );
    }

    wxCommandEvent changedEvt( EDA_EVT_BOARD_CHANGED );
    ProcessEventLocally( changedEvt );

    SetPageSettings( standby->GetPageSettings() );
    if( GetScreen() )
        GetScreen()->InitDataPoints( GetPageSizeIU() );
    m_ZoneFillsDirty = false;
    UpdateVariantSelectionCtrl();
    if( m_appearancePanel )
        m_appearancePanel->OnBoardChanged();
    if( m_netInspectorPanel )
        m_netInspectorPanel->OnBoardChanged();
    UpdateTitle();

    bundle->estimatedBytes = EstimateParkedBoardBytes(
            bundle->board.get(), bundle->undoCommands, bundle->redoCommands );

    return bundle;
}


bool PCB_EDIT_FRAME::LixteenRestoreParkedDocument(
        std::unique_ptr<LIXTEEN_PARKED_DOC_BUNDLE> aBundle,
        const wxString&                            aTargetViewFile )
{
    LIXTEEN_PERF_SCOPE perf( "board.restore" );
    auto* pcbBundle = dynamic_cast<LIXTEEN_PARKED_PCB_BUNDLE*>( aBundle.get() );
    if( !pcbBundle || !pcbBundle->board || m_isClosing || IsBeingDeleted() )
        return false;

    const wxString fullFileName = pcbBundle->boardFilePath;
    if( fullFileName.IsEmpty() )
        return false;

    if( !aTargetViewFile.IsEmpty() && !wxFileName( fullFileName ).SameAs( wxFileName( aTargetViewFile ) ) )
        return false;

    std::unique_ptr<LOCKFILE> lock = std::make_unique<LOCKFILE>( fullFileName );
    if( !lock->Valid() && lock->IsLockedByMe() )
    {
        if( !Pgm().SingleInstance()->IsAnotherRunning() )
            lock->OverrideLock();
    }
    if( !lock->Valid() && Prj().IsLockOverrideGranted() )
        lock->OverrideLock();
    if( !lock->Valid() )
        return false;

    if( GetInfoBar() )
        GetInfoBar()->Dismiss();
    if( m_loadNoticeInfoBar )
        m_loadNoticeInfoBar->Dismiss();

    if( GetBoard() )
        Kiway().LocalHistory().UnregisterSaver( GetBoard() );
    ReleaseFile();
    ClearUndoRedoList();

    BOARD* restoredBoard = pcbBundle->board.release();
    const auto undoCount = pcbBundle->undoCommands.size();
    const auto redoCount = pcbBundle->redoCommands.size();
    restoredBoard->SetFileName( fullFileName );

    // Re-bind to the active PROJECT and mount into GAL VIEW using cached copper triangulation
    // (aBuildConnectivity = false because connectivity & zone fills are already intact in memory!).
    SetBoard( restoredBoard, false, nullptr );
    perf.Mark( "attach" );

    std::swap( m_undoList.m_CommandsList, pcbBundle->undoCommands );
    std::swap( m_redoList.m_CommandsList, pcbBundle->redoCommands );
    m_ZoneFillsDirty = pcbBundle->zoneFillsDirty;

    m_file_checker.reset( lock.release() );

    LoadProjectSettings();
    LoadDrawingSheet();
    ResolveDRCExclusions( false );
    OnBoardLoaded();
    perf.Mark( "ui" );

    const bool dirty = pcbBundle->isModified || LixteenHasSessionStageRedirect( fullFileName );
    if( dirty )
    {
        if( GetScreen() )
            GetScreen()->SetContentModified( true );
        UpdateTitle();
    }
    else if( GetScreen() )
    {
        GetScreen()->SetContentModified( false );
        UpdateTitle();
    }

    if( pcbBundle->activeLayer != UNDEFINED_LAYER
        && GetBoard()->GetDesignSettings().IsLayerEnabled( pcbBundle->activeLayer ) )
    {
        SetActiveLayer( pcbBundle->activeLayer, false );
    }

    if( pcbBundle->hasSavedViewport && GetCanvas() && GetCanvas()->GetView()
        && pcbBundle->viewScale > 0.0 )
    {
        KIGFX::VIEW* view = GetCanvas()->GetView();
        view->SetScale( pcbBundle->viewScale );
        view->SetCenter( pcbBundle->viewCenter );
        m_lixteenNeedsInitialZoomFit = false;
    }

    ProjectChanged();
    LixteenSyncSchematicDiffPairsToBoard( GetBoard(), Prj(), nullptr );

    if( LIXTEEN_PERF_SCOPE::Enabled() )
    {
        auto* view = GetCanvas() ? GetCanvas()->GetView() : nullptr;
        const bool viewport = pcbBundle->hasSavedViewport && view
                && view->GetScale() == pcbBundle->viewScale && view->GetCenter() == pcbBundle->viewCenter;
        const bool history = m_undoList.m_CommandsList.size() == undoCount
                && m_redoList.m_CommandsList.size() == redoCount;
        perf.Mark( GetBoard() == restoredBoard ? "same_board" : "board_mismatch" );
        perf.Mark( viewport ? "same_viewport" : "viewport_mismatch" );
        perf.Mark( history ? "same_history" : "history_mismatch" );
    }

    if( EDA_3D_VIEWER_FRAME* draw3DFrame = Get3DViewerFrame() )
        draw3DFrame->NewDisplay();

    if( GetCanvas() )
        GetCanvas()->Refresh( false );

    return true;
}


bool PCB_EDIT_FRAME::SavePcbCopy( const wxString& aFileName, bool aCreateProject, bool aHeadless )
{
    wxFileName pcbFileName( aFileName );

    if( !IsWritable( pcbFileName ) )
    {
        if( !aHeadless )
        {
            DisplayError( this, wxString::Format( _( "Insufficient permissions to write file '%s'." ),
                                                  pcbFileName.GetFullPath() ) );
        }
        return false;
    }

    // Save various DRC parameters, such as violation severities (which may have been
    // edited via the DRC dialog as well as the Board Setup dialog), DRC exclusions, etc.
    SaveProjectLocalSettings();

    GetBoard()->SynchronizeNetsAndNetClasses( false );

    // On Windows, ensure the target file is writeable by clearing problematic attributes like
    // hidden or read-only. This can happen when files are synced via cloud services.
    if( pcbFileName.FileExists() )
        KIPLATFORM::IO::MakeWriteable( pcbFileName.GetFullPath() );

    try
    {
        IO_RELEASER<PCB_IO> pi( PCB_IO_MGR::FindPlugin( PCB_IO_MGR::KICAD_SEXP ) );

        wxASSERT( pcbFileName.IsAbsolute() );

        pi->SaveBoard( pcbFileName.GetFullPath(), GetBoard(), nullptr );
    }
    catch( const IO_ERROR& ioe )
    {
        if( !aHeadless )
        {
            DisplayError( this, wxString::Format( _( "Error saving board file '%s'.\n%s" ),
                                                  pcbFileName.GetFullPath(),
                                                  ioe.What() ) );
        }

        return false;
    }

    wxFileName projectFile( pcbFileName );
    wxFileName rulesFile( pcbFileName );
    wxString   msg;

    projectFile.SetExt( FILEEXT::ProjectFileExtension );
    rulesFile.SetExt( FILEEXT::DesignRulesFileExtension );

    if( aCreateProject && !projectFile.FileExists() )
        GetSettingsManager()->SaveProjectCopy( projectFile.GetFullPath() );

    wxFileName currentRules( GetDesignRulesPath() );

    if( aCreateProject && currentRules.FileExists() && !rulesFile.FileExists() )
        KiCopyFile( currentRules.GetFullPath(), rulesFile.GetFullPath(), msg );

    if( !msg.IsEmpty() && !aHeadless )
    {
        DisplayError( this, wxString::Format( _( "Error saving custom rules file '%s'." ),
                                              rulesFile.GetFullPath() ) );
    }

    return true;
}


bool PCB_EDIT_FRAME::importFile( const wxString& aFileName, int aFileType,
                                 const std::map<std::string, UTF8>* aProperties )
{
    NULLER raiiNuller( (void*&) m_importProperties );

    m_importProperties = aProperties;

    switch( (PCB_IO_MGR::PCB_FILE_T) aFileType )
    {
    case PCB_IO_MGR::CADSTAR_PCB_ARCHIVE:
    case PCB_IO_MGR::EAGLE:
    case PCB_IO_MGR::EASYEDA:
    case PCB_IO_MGR::EASYEDAPRO:
    case PCB_IO_MGR::GEDA_PCB:
    case PCB_IO_MGR::ALTIUM_DESIGNER:
    case PCB_IO_MGR::ALTIUM_CIRCUIT_MAKER:
    case PCB_IO_MGR::ALTIUM_CIRCUIT_STUDIO:
    case PCB_IO_MGR::ALLEGRO:
    case PCB_IO_MGR::FABMASTER:
    case PCB_IO_MGR::PCAD:
    case PCB_IO_MGR::IPC2581:
    case PCB_IO_MGR::ODBPP:
    case PCB_IO_MGR::SOLIDWORKS_PCB:
    case PCB_IO_MGR::PADS:
    case PCB_IO_MGR::PADS_BINARY:
        return OpenProjectFiles( std::vector<wxString>( 1, aFileName ), KICTL_NONKICAD_ONLY | KICTL_IMPORT_LIB );

    default:
        return false;
    }
}


void PCB_EDIT_FRAME::reconcileImportedFootprintLibraries(
        std::vector<std::unique_ptr<FOOTPRINT>> aDefinitions, const wxString& aBoardPath )
{
    FOOTPRINT_LIBRARY_ADAPTER* adapter = PROJECT_PCB::FootprintLibAdapter( &Prj() );

    if( !adapter )
        return;

    // manager pre-commits the cache nickname + source libs; standalone import derives from filename
    wxString              cacheNick;
    std::vector<wxString> sourceLibs;
    IMPORT_PROJ_PROPS::ReadFootprintProps( m_importProperties, cacheNick, sourceLibs );

    if( cacheNick.IsEmpty() )
        cacheNick = IMPORT_PROJ_PROPS::MakeCacheNickname( wxFileName( aBoardPath ).GetName() );

    // Ensure every placed footprint has a non-empty FPID item name before reconciliation
    // (Allegro / PADS / Fabmaster placements may omit a library package name).
    int fallbackFpIdx = 1;

    for( FOOTPRINT* fp : GetBoard()->Footprints() )
    {
        if( !fp )
            continue;

        LIB_ID fpid = fp->GetFPID();

        if( fpid.GetUniStringLibItemName().IsEmpty() )
        {
            wxString candidate = fp->GetValue();
            candidate.Trim( true ).Trim( false );

            if( candidate.IsEmpty() )
                candidate = fp->GetReference();

            if( candidate.IsEmpty() )
                candidate = wxString::Format( wxS( "IMPORTED_FP_%d" ), fallbackFpIdx++ );
            else
                candidate = wxString::Format( wxS( "%s_%d" ), candidate, fallbackFpIdx++ );

            candidate.Replace( wxS( ":" ), wxS( "_" ) );
            candidate.Replace( wxS( "/" ), wxS( "_" ) );
            wxString safeName = LIB_ID::FixIllegalChars( UTF8( candidate ), false ).wx_str();

            if( safeName.IsEmpty() )
                safeName = wxString::Format( wxS( "IMPORTED_FP_%d" ), fallbackFpIdx++ );

            fp->SetFPID( LIB_ID( fpid.GetUniStringLibNickname(), safeName ) );
        }
    }

    WX_STRING_REPORTER          reporter;
    FOOTPRINT_IMPORT_RECONCILER reconciler( *adapter, Prj().GetProjectPath(), &reporter );

    // reconciliation failure must not abort the import
    try
    {
        FOOTPRINT_IMPORT_RECONCILE_RESULT recRes =
                reconciler.Reconcile( GetBoard(), std::move( aDefinitions ), cacheNick, sourceLibs );
        reporter.Report(
                wxString::Format( _( "Extracted %d footprint(s) into self-contained library '%s.pretty' (%d linked)." ),
                                  recRes.m_savedToCache, recRes.m_cacheNickname,
                                  recRes.m_linkedToCache + recRes.m_linkedToSource ),
                RPT_SEVERITY_INFO );
    }
    catch( const IO_ERROR& ioe )
    {
        reporter.Report( wxString::Format( _( "Could not reconcile imported footprint "
                                              "libraries: %s" ), ioe.What() ),
                         RPT_SEVERITY_ERROR );
    }

    if( reporter.HasMessage() )
    {
        if( m_importProperties && m_importProperties->count( "lixteen_managed_import" ) )
            LixteenRecordPcbMessages( reporter.GetMessages(), lixteen::workbench::DiagnosticSeverity::Info );

        if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
            statusBar->AddWarningMessages( "load", reporter.GetMessages() );
    }
}


int BOARD_EDITOR_CONTROL::GenIPC2581File( const TOOL_EVENT& aEvent )
{
    DIALOG_EXPORT_2581 dlg( m_frame );

    dlg.ShowModal();

    return 0;
}


int BOARD_EDITOR_CONTROL::GenerateODBPPFiles( const TOOL_EVENT& aEvent )
{
    DIALOG_EXPORT_ODBPP dlg( m_frame );

    if( dlg.ShowModal() != wxID_OK )
        return 0;

    // Refill zones if they are out-of-date so the export matches the current layout.
    m_toolMgr->GetTool<ZONE_FILLER_TOOL>()->CheckAllZones( m_frame );

    JOB_EXPORT_PCB_ODB job;

    job.SetConfiguredOutputPath( dlg.GetOutputPath() );
    job.m_filename = m_frame->GetBoard()->GetFileName();
    job.m_compressionMode = static_cast<JOB_EXPORT_PCB_ODB::ODB_COMPRESSION>( dlg.GetCompressFormat() );

    job.m_precision = dlg.GetPrecision();
    job.m_units = dlg.GetUnitsString() == "mm" ? JOB_EXPORT_PCB_ODB::ODB_UNITS::MM
                                               : JOB_EXPORT_PCB_ODB::ODB_UNITS::INCH;

    WX_PROGRESS_REPORTER progressReporter( m_frame, _( "Generate ODB++ Files" ), 3, PR_CAN_ABORT );
    WX_STRING_REPORTER reporter;

    DIALOG_EXPORT_ODBPP::GenerateODBPPFiles( job, m_frame->GetBoard(), m_frame, &progressReporter, &reporter );

    if( reporter.HasMessage() )
        DisplayError( m_frame, reporter.GetMessages() );

    return 0;
}
