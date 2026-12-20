#include "pcb_mail_shared.h"

#include <board.h>
#include <board_commit.h>
#include <board_design_settings.h>
#include <class_draw_panel_gal.h>
#include <connectivity/connectivity_data.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_edit_frame.h>
#include <pcb_group.h>
#include <pcb_track.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_selection_tool.h>
#include <view/view.h>
#include <zone.h>
#include <zone_filler.h>

#include <lixteen/pcb/modular_layout_engine.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace lixteen::pcb_mail;
using namespace lixteen::pcb;

namespace
{

ModFootprintSnap SnapshotFootprint( const FOOTPRINT* aFp )
{
    ModFootprintSnap s;
    if( !aFp )
        return s;

    s.ref          = PcbUtf8( aFp->GetReference() );
    s.value        = PcbUtf8( aFp->GetValue() );
    s.footprint_id = aFp->GetFPID().Format();
    s.sheetfile    = PcbUtf8( aFp->GetSheetfile() );

    const KIID_PATH& kpath = aFp->GetPath();
    if( !kpath.empty() )
    {
        s.leaf_uuid = kpath.back().AsStdString();
        std::string sp;
        for( size_t i = 0; i + 1 < kpath.size(); ++i )
        {
            sp.push_back( '/' );
            sp += kpath[i].AsStdString();
        }
        s.sheetpath = sp;
    }

    const VECTOR2I pos = aFp->GetPosition();
    s.x_mm             = pcbIUScale.IUTomm( pos.x );
    s.y_mm             = pcbIUScale.IUTomm( pos.y );
    s.rot_deg          = aFp->GetOrientationDegrees();
    s.bottom_layer     = aFp->IsFlipped();

    const PCB_FIELD& refFld = aFp->Reference();
    s.ref_rel_x_mm          = pcbIUScale.IUTomm( refFld.GetPosition().x - pos.x );
    s.ref_rel_y_mm          = pcbIUScale.IUTomm( refFld.GetPosition().y - pos.y );
    s.ref_rot_deg           = refFld.GetTextAngleDegrees();
    s.ref_visible           = refFld.IsVisible();

    const PCB_FIELD& valFld = aFp->Value();
    s.val_rel_x_mm          = pcbIUScale.IUTomm( valFld.GetPosition().x - pos.x );
    s.val_rel_y_mm          = pcbIUScale.IUTomm( valFld.GetPosition().y - pos.y );
    s.val_rot_deg           = valFld.GetTextAngleDegrees();
    s.val_visible           = valFld.IsVisible();

    const BOX2I bb = aFp->GetBoundingBox( false );
    s.bbox_w_mm    = std::max( 0.8, pcbIUScale.IUTomm( bb.GetWidth() ) );
    s.bbox_h_mm    = std::max( 0.8, pcbIUScale.IUTomm( bb.GetHeight() ) );

    for( const PAD* pad : aFp->Pads() )
    {
        if( !pad )
            continue;
        std::string pnum = PcbUtf8( pad->GetNumber() );
        if( pnum.empty() )
            continue;
        std::string nname = PcbUtf8( pad->GetNetname() );
        auto        it    = s.pad_nets.find( pnum );
        if( it == s.pad_nets.end() || ( it->second.empty() && !nname.empty() ) )
            s.pad_nets[pnum] = std::move( nname );
    }

    return s;
}

nlohmann::json FootprintSnapToJson( const ModFootprintSnap& aFp )
{
    nlohmann::json j;
    j["ref"]          = aFp.ref;
    j["value"]        = aFp.value;
    j["footprint_id"] = aFp.footprint_id;
    j["sheetfile"]    = aFp.sheetfile;
    j["sheetpath"]     = aFp.sheetpath;
    j["leaf_uuid"]    = aFp.leaf_uuid;
    j["x_mm"]         = aFp.x_mm;
    j["y_mm"]         = aFp.y_mm;
    j["rot_deg"]      = aFp.rot_deg;
    j["bottom_layer"] = aFp.bottom_layer;
    j["ref_rel_x_mm"] = aFp.ref_rel_x_mm;
    j["ref_rel_y_mm"] = aFp.ref_rel_y_mm;
    j["ref_rot_deg"]  = aFp.ref_rot_deg;
    j["ref_visible"]  = aFp.ref_visible;
    j["val_rel_x_mm"] = aFp.val_rel_x_mm;
    j["val_rel_y_mm"] = aFp.val_rel_y_mm;
    j["val_rot_deg"]  = aFp.val_rot_deg;
    j["val_visible"]  = aFp.val_visible;
    j["bbox_w_mm"]    = aFp.bbox_w_mm;
    j["bbox_h_mm"]    = aFp.bbox_h_mm;
    j["pad_nets"]     = aFp.pad_nets;
    return j;
}

ModTrackSnap SnapshotTrack( const PCB_TRACK* aTr )
{
    ModTrackSnap t;
    t.x1_mm    = pcbIUScale.IUTomm( aTr->GetStart().x );
    t.y1_mm    = pcbIUScale.IUTomm( aTr->GetStart().y );
    t.x2_mm    = pcbIUScale.IUTomm( aTr->GetEnd().x );
    t.y2_mm    = pcbIUScale.IUTomm( aTr->GetEnd().y );
    t.width_mm = pcbIUScale.IUTomm( aTr->GetWidth() );
    t.layer_id = static_cast<int>( aTr->GetLayer() );
    t.net_name = PcbUtf8( aTr->GetNetname() );

    if( aTr->Type() == PCB_ARC_T )
    {
        const auto* arc = static_cast<const PCB_ARC*>( aTr );
        t.is_arc        = true;
        t.mid_x_mm      = pcbIUScale.IUTomm( arc->GetMid().x );
        t.mid_y_mm      = pcbIUScale.IUTomm( arc->GetMid().y );
    }
    return t;
}

ModViaSnap SnapshotVia( const PCB_VIA* aVia )
{
    ModViaSnap v;
    v.x_mm     = pcbIUScale.IUTomm( aVia->GetPosition().x );
    v.y_mm     = pcbIUScale.IUTomm( aVia->GetPosition().y );
    v.dia_mm   = pcbIUScale.IUTomm( aVia->GetWidth() );
    v.drill_mm = pcbIUScale.IUTomm( aVia->GetDrillValue() );
    v.net_name = PcbUtf8( aVia->GetNetname() );
    switch( aVia->GetViaType() )
    {
    case VIATYPE::MICROVIA: v.via_type = 2; break;
    case VIATYPE::BLIND:
    case VIATYPE::BURIED:   v.via_type = 1; break;
    default:                v.via_type = 0; break;
    }
    return v;
}

bool SnapshotZone( const ZONE* aZone, ModZoneSnap& aOut )
{
    if( !aZone || aZone->GetIsRuleArea() || !aZone->Outline() || aZone->Outline()->OutlineCount() <= 0 )
        return false;

    const LSET cuSet = aZone->GetLayerSet() & LSET::AllCuMask();
    if( !cuSet.any() )
        return false;

    aOut.layer_id = static_cast<int>( cuSet.CuStack().front() );
    aOut.priority = static_cast<int>( aZone->GetAssignedPriority() );
    aOut.net_name = PcbUtf8( aZone->GetNetname() );

    const SHAPE_LINE_CHAIN& outline = aZone->Outline()->COutline( 0 );
    aOut.outline_mm.clear();
    aOut.outline_mm.reserve( outline.PointCount() );
    for( int i = 0; i < outline.PointCount(); ++i )
    {
        const VECTOR2I& pt = outline.CPoint( i );
        aOut.outline_mm.emplace_back( pcbIUScale.IUTomm( pt.x ), pcbIUScale.IUTomm( pt.y ) );
    }

    aOut.holes_mm.clear();
    for( int hi = 0; hi < aZone->Outline()->HoleCount( 0 ); ++hi )
    {
        const SHAPE_LINE_CHAIN& hole = aZone->Outline()->CHole( 0, hi );
        std::vector<std::pair<double, double>> hpts;
        hpts.reserve( hole.PointCount() );
        for( int pi = 0; pi < hole.PointCount(); ++pi )
        {
            const VECTOR2I& pt = hole.CPoint( pi );
            hpts.emplace_back( pcbIUScale.IUTomm( pt.x ), pcbIUScale.IUTomm( pt.y ) );
        }
        if( hpts.size() >= 3 )
            aOut.holes_mm.push_back( std::move( hpts ) );
    }
    return aOut.outline_mm.size() >= 3;
}

void ExpandSelectionMembers( const SELECTION& aSel,
                             std::vector<FOOTPRINT*>& aOutFps,
                             std::vector<PCB_TRACK*>& aOutTracks,
                             std::vector<PCB_VIA*>&   aOutVias,
                             std::vector<ZONE*>&      aOutZones,
                             std::vector<PCB_GROUP*>& aOutGroups )
{
    std::unordered_set<const EDA_ITEM*> seen;

    auto collectItem = [&]( auto&& self, EDA_ITEM* item ) -> void
    {
        if( !item || !seen.insert( item ).second )
            return;

        switch( item->Type() )
        {
        case PCB_GROUP_T:
        {
            auto* grp = static_cast<PCB_GROUP*>( item );
            aOutGroups.push_back( grp );
            for( EDA_ITEM* member : grp->GetItems() )
                self( self, member );
            break;
        }
        case PCB_FOOTPRINT_T:
            aOutFps.push_back( static_cast<FOOTPRINT*>( item ) );
            break;
        case PCB_PAD_T:
        {
            auto* pad = static_cast<PAD*>( item );
            if( FOOTPRINT* parentFp = pad->GetParentFootprint() )
                self( self, parentFp );
            break;
        }
        case PCB_VIA_T:
            aOutVias.push_back( static_cast<PCB_VIA*>( item ) );
            break;
        case PCB_TRACE_T:
        case PCB_ARC_T:
            aOutTracks.push_back( static_cast<PCB_TRACK*>( item ) );
            break;
        case PCB_ZONE_T:
            aOutZones.push_back( static_cast<ZONE*>( item ) );
            break;
        default:
            break;
        }
    };

    for( EDA_ITEM* item : aSel )
        collectItem( collectItem, item );
}

PCB_LAYER_ID ValidateCopperLayer( BOARD* aBoard, int aLayerId )
{
    PCB_LAYER_ID lid = static_cast<PCB_LAYER_ID>( aLayerId );
    if( aBoard && IsCopperLayer( lid ) && aBoard->IsLayerEnabled( lid ) )
        return lid;
    if( aLayerId == static_cast<int>( B_Cu ) )
        return B_Cu;
    return F_Cu;
}

}  // namespace

void PCB_EDIT_FRAME::lixteenHandlePcbModularLayoutMail( std::string& payload, bool& aHandled )
{
    const bool isGetCtx       = ( payload == "LIXTEEN_MODULAR_GET_CONTEXT" );
    const bool isApplyReuse   = ( payload.rfind( "LIXTEEN_MODULAR_APPLY_REUSE:", 0 ) == 0 );
    const bool isGroupSel     = ( payload.rfind( "LIXTEEN_MODULAR_GROUP_SELECTION:", 0 ) == 0 );
    const bool isAutoCluster  = ( payload == "LIXTEEN_MODULAR_AUTO_CLUSTER"
                                  || payload.rfind( "LIXTEEN_MODULAR_AUTO_CLUSTER:", 0 ) == 0 );
    const bool isTransformGrp = ( payload.rfind( "LIXTEEN_MODULAR_TRANSFORM_GROUP:", 0 ) == 0 );

    if( !isGetCtx && !isApplyReuse && !isGroupSel && !isAutoCluster && !isTransformGrp )
        return;

    aHandled = true;

    BOARD* board = GetBoard();
    if( !board )
    {
        payload = nlohmann::json( { { "ok", false }, { "error", "当前没有打开的 PCB 文档" } } ).dump();
        return;
    }

    auto syncPcbCanvas = [&]()
    {
        board->BuildConnectivity();
        if( GetCanvas() )
        {
            if( auto* view = GetCanvas()->GetView() )
                view->UpdateItems();
            GetCanvas()->Refresh();
        }
        OnModify();
        EmitLixteenPcbLinkContext( this );
    };

    auto* selTool = m_toolManager ? m_toolManager->GetTool<PCB_SELECTION_TOOL>() : nullptr;

    // =========================================================================
    // 1. LIXTEEN_MODULAR_GET_CONTEXT
    // =========================================================================
    if( isGetCtx )
    {
        nlohmann::json reply;
        reply["ok"] = true;

        // Snapshot all footprints on board
        std::vector<ModFootprintSnap> allBoardSnaps;
        allBoardSnaps.reserve( board->Footprints().size() );
        nlohmann::json boardFpArr = nlohmann::json::array();
        for( const FOOTPRINT* fp : board->Footprints() )
        {
            if( !fp )
                continue;
            ModFootprintSnap snap = SnapshotFootprint( fp );
            boardFpArr.push_back( FootprintSnapToJson( snap ) );
            allBoardSnaps.push_back( std::move( snap ) );
        }
        reply["board_footprints"] = std::move( boardFpArr );

        // Board center fallback (for placing library modules cleanly)
        BOX2I boardBb = board->GetBoardEdgesBoundingBox();
        if( boardBb.GetWidth() <= 0 || boardBb.GetHeight() <= 0 )
            boardBb = board->GetBoundingBox();
        if( boardBb.GetWidth() > 0 && boardBb.GetHeight() > 0 )
        {
            reply["board_center_x_mm"] = pcbIUScale.IUTomm( boardBb.Centre().x );
            reply["board_center_y_mm"] = pcbIUScale.IUTomm( boardBb.Centre().y );
        }
        else
        {
            reply["board_center_x_mm"] = 100.0;
            reply["board_center_y_mm"] = 80.0;
        }

        // Expand selection
        std::vector<FOOTPRINT*> selFps;
        std::vector<PCB_TRACK*> selTracks;
        std::vector<PCB_VIA*>   selVias;
        std::vector<ZONE*>      selZones;
        std::vector<PCB_GROUP*> selGroups;
        if( selTool )
            ExpandSelectionMembers( selTool->GetSelection(), selFps, selTracks, selVias, selZones, selGroups );

        // If user selected a member inside an existing group, report that group's info too
        PCB_GROUP* activeGrp = selGroups.empty() ? nullptr : selGroups.front();
        if( !activeGrp && !selFps.empty() )
            activeGrp = dynamic_cast<PCB_GROUP*>( selFps.front()->GetParentGroup() );

        reply["selected_group_name"]   = activeGrp ? PcbUtf8( activeGrp->GetName() ) : std::string();
        reply["selected_group_locked"] = activeGrp ? activeGrp->IsLocked() : false;
        reply["selection_fp_count"]    = static_cast<int>( selFps.size() );

        // Smart auto-capture of internal tracks/vias/local copper zones inside selected footprints' bbox
        std::unordered_set<const PCB_TRACK*> capturedTracks( selTracks.begin(), selTracks.end() );
        std::unordered_set<const PCB_VIA*>   capturedVias( selVias.begin(), selVias.end() );
        std::unordered_set<const ZONE*>      capturedZones( selZones.begin(), selZones.end() );

        if( !selFps.empty() )
        {
            BOX2I selBb = selFps.front()->GetBoundingBox( false );
            std::unordered_set<std::string> selNetNames;
            for( const FOOTPRINT* fp : selFps )
            {
                selBb.Merge( fp->GetBoundingBox( false ) );
                for( const PAD* pad : fp->Pads() )
                {
                    if( pad )
                    {
                        std::string nn = PcbUtf8( pad->GetNetname() );
                        if( !nn.empty() )
                            selNetNames.insert( std::move( nn ) );
                    }
                }
            }
            const int padMarginIU = pcbIUScale.mmToIU( 2.5 );
            selBb.Inflate( padMarginIU );

            for( PCB_TRACK* tr : board->Tracks() )
            {
                if( !tr )
                    continue;
                if( tr->Type() == PCB_VIA_T )
                {
                    auto* via = static_cast<PCB_VIA*>( tr );
                    if( capturedVias.count( via ) )
                        continue;
                    if( selBb.Contains( via->GetPosition() ) )
                    {
                        const std::string nn = PcbUtf8( via->GetNetname() );
                        if( nn.empty() || selNetNames.count( nn ) )
                        {
                            capturedVias.insert( via );
                            selVias.push_back( via );
                        }
                    }
                }
                else
                {
                    if( capturedTracks.count( tr ) )
                        continue;
                    if( selBb.Contains( tr->GetStart() ) && selBb.Contains( tr->GetEnd() ) )
                    {
                        const std::string nn = PcbUtf8( tr->GetNetname() );
                        if( nn.empty() || selNetNames.count( nn ) )
                        {
                            capturedTracks.insert( tr );
                            selTracks.push_back( tr );
                        }
                    }
                }
            }

            // Capture local copper zones strictly contained within the module region
            for( ZONE* zn : board->Zones() )
            {
                if( !zn || zn->GetIsRuleArea() || capturedZones.count( zn ) )
                    continue;
                if( !zn->Outline() || zn->Outline()->OutlineCount() <= 0 )
                    continue;
                const BOX2I zbb = zn->Outline()->BBox();
                if( selBb.Contains( zbb ) )
                {
                    const std::string nn = PcbUtf8( zn->GetNetname() );
                    if( nn.empty() || selNetNames.count( nn ) )
                    {
                        capturedZones.insert( zn );
                        selZones.push_back( zn );
                    }
                }
            }
        }

        reply["selection_track_count"] = static_cast<int>( selTracks.size() );
        reply["selection_via_count"]   = static_cast<int>( selVias.size() );
        reply["selection_zone_count"]  = static_cast<int>( selZones.size() );

        if( !selFps.empty() )
        {
            std::vector<ModFootprintSnap> tplFps;
            tplFps.reserve( selFps.size() );
            for( const FOOTPRINT* fp : selFps )
                tplFps.push_back( SnapshotFootprint( fp ) );

            std::vector<ModTrackSnap> tplTracks;
            tplTracks.reserve( selTracks.size() );
            for( const PCB_TRACK* tr : selTracks )
                tplTracks.push_back( SnapshotTrack( tr ) );

            std::vector<ModViaSnap> tplVias;
            tplVias.reserve( selVias.size() );
            for( const PCB_VIA* via : selVias )
                tplVias.push_back( SnapshotVia( via ) );

            std::vector<ModZoneSnap> tplZones;
            for( const ZONE* zn : selZones )
            {
                ModZoneSnap zs;
                if( SnapshotZone( zn, zs ) )
                    tplZones.push_back( std::move( zs ) );
            }

            std::string tplName = activeGrp && !activeGrp->GetName().IsEmpty()
                                      ? PcbUtf8( activeGrp->GetName() )
                                      : ( "模块_" + tplFps.front().ref );

            ModularTemplate tpl = BuildNormalizedModularTemplate(
                tplName, "电源 / 模块", tplFps, tplTracks, tplVias, tplZones );

            // Recover original anchor coordinates before normalization
            double anchorX = tplFps.front().x_mm;
            double anchorY = tplFps.front().y_mm;
            if( tpl.anchor_slot_idx >= 0 && tpl.anchor_slot_idx < static_cast<int>( tpl.footprints.size() ) )
            {
                const std::string& ancRef = tpl.footprints[tpl.anchor_slot_idx].ref;
                for( const auto& raw : tplFps )
                {
                    if( raw.ref == ancRef )
                    {
                        anchorX = raw.x_mm;
                        anchorY = raw.y_mm;
                        break;
                    }
                }
                if( !activeGrp || activeGrp->GetName().IsEmpty() )
                    tpl.name = "模块_" + ancRef;
            }

            reply["anchor_x_mm"]     = anchorX;
            reply["anchor_y_mm"]     = anchorY;
            reply["source_template"] = nlohmann::json::parse( SerializeModularTemplateJson( tpl ) );
        }
        else
        {
            reply["anchor_x_mm"] = reply["board_center_x_mm"];
            reply["anchor_y_mm"] = reply["board_center_y_mm"];
        }

        payload = reply.dump();
        return;
    }

    // =========================================================================
    // 2. LIXTEEN_MODULAR_APPLY_REUSE:<json>
    // =========================================================================
    if( isApplyReuse )
    {
        nlohmann::json req;
        try
        {
            req = nlohmann::json::parse( payload.substr( 28 ) );
        }
        catch( ... )
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "复用指令 JSON 解析失败" } } ).dump();
            return;
        }

        ModularTemplate tpl;
        if( !req.contains( "template" )
            || !DeserializeModularTemplateJson( req["template"].dump(), tpl )
            || tpl.footprints.empty() )
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "源模块模板无效或为空" } } ).dump();
            return;
        }

        std::vector<ModularChannelMatch> matches;
        if( req.contains( "matches" ) && req["matches"].is_array() )
        {
            for( const auto& mj : req["matches"] )
            {
                ModularChannelMatch m;
                m.label           = mj.value( "label", "" );
                m.anchor_ref      = mj.value( "anchor_ref", "" );
                m.match_method    = mj.value( "match_method", "manual" );
                m.anchor_cur_x_mm = mj.value( "anchor_cur_x_mm", 0.0 );
                m.anchor_cur_y_mm = mj.value( "anchor_cur_y_mm", 0.0 );
                if( mj.contains( "slot_to_ref" ) && mj["slot_to_ref"].is_object() )
                {
                    for( auto it = mj["slot_to_ref"].begin(); it != mj["slot_to_ref"].end(); ++it )
                    {
                        try
                        {
                            const int         si  = std::stoi( it.key() );
                            const std::string ref = it.value().get<std::string>();
                            if( !ref.empty() )
                                m.slot_to_ref[si] = ref;
                        }
                        catch( ... )
                        {
                        }
                    }
                }
                if( !m.slot_to_ref.empty() )
                    matches.push_back( std::move( m ) );
            }
        }

        if( matches.empty() )
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "未指定任何目标通道" } } ).dump();
            return;
        }

        ModularReuseOptions opts;
        bool                alsoGroupSource = false;
        std::vector<std::string> sourceRefs;
        if( req.contains( "options" ) && req["options"].is_object() )
        {
            const auto& oj     = req["options"];
            const int   amode  = oj.value( "arrange_mode", 0 );
            opts.arrange_mode  = ( amode == 1 ) ? ModularArrangeMode::Grid2D
                               : ( amode == 2 ) ? ModularArrangeMode::InPlaceOnAnchor
                                                : ModularArrangeMode::RowArray;
            opts.origin_x_mm   = oj.value( "origin_x_mm", 100.0 );
            opts.origin_y_mm   = oj.value( "origin_y_mm", 80.0 );
            opts.gap_mm        = oj.value( "gap_mm", 4.0 );
            opts.grid_cols     = oj.value( "grid_cols", 2 );
            opts.rotation_deg  = oj.value( "rotation_deg", 0.0 );
            opts.mirror_bottom = oj.value( "mirror_bottom", false );
            opts.copy_tracks   = oj.value( "copy_tracks", true );
            opts.copy_vias     = oj.value( "copy_vias", true );
            opts.copy_zones    = oj.value( "copy_zones", true );
            opts.sync_silk     = oj.value( "sync_silk", true );
            opts.create_group  = oj.value( "create_group", true );
            alsoGroupSource    = oj.value( "also_group_source", false );
            if( oj.contains( "source_refs" ) && oj["source_refs"].is_array() )
            {
                for( const auto& r : oj["source_refs"] )
                    sourceRefs.push_back( r.get<std::string>() );
            }
        }

        // Snapshot current board footprints for safe net remapping & live ref lookup
        std::vector<ModFootprintSnap>           allBoardSnaps;
        std::unordered_map<std::string, FOOTPRINT*> refToFp;
        for( FOOTPRINT* fp : board->Footprints() )
        {
            if( !fp )
                continue;
            ModFootprintSnap snap = SnapshotFootprint( fp );
            refToFp[snap.ref]     = fp;
            allBoardSnaps.push_back( std::move( snap ) );
        }

        const std::vector<ModularReuseTargetPlan> plans = BuildModularReusePlans(
            tpl, matches, allBoardSnaps, opts, static_cast<int>( F_Cu ), static_cast<int>( B_Cu ) );

        if( plans.empty() )
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "无法生成有效的复用计划" } } ).dump();
            return;
        }

        BOARD_COMMIT               commit( this );
        int                        movedFps        = 0;
        int                        createdTracks   = 0;
        int                        createdVias     = 0;
        int                        createdZonesCnt = 0;
        int                        createdGroups   = 0;
        int                        skippedAmbig    = 0;
        std::vector<ZONE*>         createdZones;
        EDA_ITEMS                  itemsToSelect;

        for( const ModularReuseTargetPlan& plan : plans )
        {
            skippedAmbig += plan.skipped_ambiguous_tracks;
            std::vector<BOARD_ITEM*> groupMembers;

            // 1. Move / orient / flip matched footprints
            for( const PlannedFootprintPlacement& fpPlan : plan.footprints )
            {
                auto itFp = refToFp.find( fpPlan.ref );
                if( itFp == refToFp.end() || !itFp->second )
                    continue;
                FOOTPRINT* fp = itFp->second;
                commit.Modify( fp );

                if( fp->IsFlipped() != fpPlan.bottom_layer )
                    fp->Flip( fp->GetPosition(), FLIP_DIRECTION::LEFT_RIGHT );

                const VECTOR2I targetPos( pcbIUScale.mmToIU( fpPlan.x_mm ),
                                          pcbIUScale.mmToIU( fpPlan.y_mm ) );
                fp->SetPosition( targetPos );
                fp->SetOrientation( EDA_ANGLE( fpPlan.rot_deg, DEGREES_T ) );

                if( fpPlan.sync_silk )
                {
                    fp->Reference().SetPosition(
                        targetPos
                        + VECTOR2I( pcbIUScale.mmToIU( fpPlan.ref_rel_x_mm ),
                                    pcbIUScale.mmToIU( fpPlan.ref_rel_y_mm ) ) );
                    fp->Reference().SetTextAngleDegrees( fpPlan.ref_rot_deg );

                    fp->Value().SetPosition(
                        targetPos
                        + VECTOR2I( pcbIUScale.mmToIU( fpPlan.val_rel_x_mm ),
                                    pcbIUScale.mmToIU( fpPlan.val_rel_y_mm ) ) );
                    fp->Value().SetTextAngleDegrees( fpPlan.val_rot_deg );
                }

                groupMembers.push_back( fp );
                ++movedFps;
            }

            // 2. Create remapped tracks & arcs
            for( const ModTrackSnap& t : plan.tracks )
            {
                PCB_TRACK* tr = nullptr;
                if( t.is_arc )
                {
                    auto* arc = new PCB_ARC( board );
                    arc->SetStart( VECTOR2I( pcbIUScale.mmToIU( t.x1_mm ), pcbIUScale.mmToIU( t.y1_mm ) ) );
                    arc->SetMid( VECTOR2I( pcbIUScale.mmToIU( t.mid_x_mm ), pcbIUScale.mmToIU( t.mid_y_mm ) ) );
                    arc->SetEnd( VECTOR2I( pcbIUScale.mmToIU( t.x2_mm ), pcbIUScale.mmToIU( t.y2_mm ) ) );
                    tr = arc;
                }
                else
                {
                    tr = new PCB_TRACK( board );
                    tr->SetStart( VECTOR2I( pcbIUScale.mmToIU( t.x1_mm ), pcbIUScale.mmToIU( t.y1_mm ) ) );
                    tr->SetEnd( VECTOR2I( pcbIUScale.mmToIU( t.x2_mm ), pcbIUScale.mmToIU( t.y2_mm ) ) );
                }

                tr->SetLayer( ValidateCopperLayer( board, t.layer_id ) );
                tr->SetWidth( pcbIUScale.mmToIU( std::max( 0.08, t.width_mm ) ) );
                if( !t.net_name.empty() )
                {
                    if( NETINFO_ITEM* net = FindPcbNetFlexible( board, wxString::FromUTF8( t.net_name ) ) )
                        tr->SetNet( net );
                }

                commit.Add( tr );
                groupMembers.push_back( tr );
                ++createdTracks;
            }

            // 3. Create remapped vias
            for( const ModViaSnap& v : plan.vias )
            {
                auto* via = new PCB_VIA( board );
                VIATYPE vt = ( v.via_type == 2 ) ? VIATYPE::MICROVIA
                           : ( v.via_type == 1 ) ? VIATYPE::BLIND
                                                 : VIATYPE::THROUGH;
                via->SetViaType( vt );
                via->SetLayerPair( F_Cu, B_Cu );
                via->SetPosition( VECTOR2I( pcbIUScale.mmToIU( v.x_mm ), pcbIUScale.mmToIU( v.y_mm ) ) );
                via->SetWidth( pcbIUScale.mmToIU( std::max( 0.20, v.dia_mm ) ) );
                via->SetDrill( pcbIUScale.mmToIU( std::max( 0.10, v.drill_mm ) ) );
                if( !v.net_name.empty() )
                {
                    if( NETINFO_ITEM* net = FindPcbNetFlexible( board, wxString::FromUTF8( v.net_name ) ) )
                        via->SetNet( net );
                }

                commit.Add( via );
                groupMembers.push_back( via );
                ++createdVias;
            }

            // 4. Create remapped local copper zones
            for( const ModZoneSnap& z : plan.zones )
            {
                if( z.outline_mm.size() < 3 )
                    continue;
                auto*              zn  = new ZONE( board );
                const PCB_LAYER_ID lid = ValidateCopperLayer( board, z.layer_id );
                zn->SetLayer( lid );
                zn->SetLayerSet( LSET( { lid } ) );
                zn->SetFillMode( ZONE_FILL_MODE::POLYGONS );
                zn->SetAssignedPriority( static_cast<unsigned>( std::max( 0, z.priority ) ) );
                const int defClr = std::max( pcbIUScale.mmToIU( 0.20 ),
                                             board->GetDesignSettings().m_HoleClearance );
                zn->SetLocalClearance( defClr );
                zn->SetMinThickness( pcbIUScale.mmToIU( 0.15 ) );
                zn->SetPadConnection( ZONE_CONNECTION::THERMAL );
                zn->SetThermalReliefGap( pcbIUScale.mmToIU( 0.25 ) );
                zn->SetThermalReliefSpokeWidth( pcbIUScale.mmToIU( 0.30 ) );
                zn->SetIslandRemovalMode( ISLAND_REMOVAL_MODE::ALWAYS );

                if( !z.net_name.empty() )
                {
                    if( NETINFO_ITEM* net = FindPcbNetFlexible( board, wxString::FromUTF8( z.net_name ) ) )
                        zn->SetNet( net );
                }

                zn->Outline()->NewOutline();
                for( const auto& [px, py] : z.outline_mm )
                    zn->Outline()->Append( pcbIUScale.mmToIU( px ), pcbIUScale.mmToIU( py ) );

                for( const auto& hole : z.holes_mm )
                {
                    if( hole.size() < 3 )
                        continue;
                    const int holeIdx = zn->Outline()->NewHole( 0 );
                    for( const auto& [hx, hy] : hole )
                        zn->Outline()->Append( pcbIUScale.mmToIU( hx ), pcbIUScale.mmToIU( hy ), 0, holeIdx );
                }

                commit.Add( zn );
                createdZones.push_back( zn );
                groupMembers.push_back( zn );
                ++createdZonesCnt;
            }

            // 5. Wrap each reused channel into a named PCB_GROUP for easy whole-block dragging
            if( opts.create_group && groupMembers.size() >= 2 )
            {
                auto* grp = new PCB_GROUP( board );
                grp->SetName( wxString::FromUTF8( plan.group_name ) );
                commit.Add( grp );
                for( BOARD_ITEM* member : groupMembers )
                {
                    if( EDA_GROUP* oldGrp = member->GetParentGroup() )
                        commit.Modify( oldGrp->AsEdaItem(), nullptr, RECURSE_MODE::NO_RECURSE );
                    grp->AddItem( member );
                }
                itemsToSelect.push_back( grp );
                ++createdGroups;
            }
            else
            {
                for( BOARD_ITEM* member : groupMembers )
                    itemsToSelect.push_back( member );
            }
        }

        // Optional: also group source module if requested and not yet grouped
        if( opts.create_group && alsoGroupSource && sourceRefs.size() >= 2 )
        {
            std::vector<BOARD_ITEM*> srcMembers;
            bool                     alreadyGrouped = false;
            for( const std::string& sref : sourceRefs )
            {
                auto it = refToFp.find( sref );
                if( it != refToFp.end() && it->second )
                {
                    if( it->second->GetParentGroup() )
                        alreadyGrouped = true;
                    srcMembers.push_back( it->second );
                }
            }
            if( !alreadyGrouped && srcMembers.size() >= 2 )
            {
                auto* srcGrp = new PCB_GROUP( board );
                srcGrp->SetName( wxString::FromUTF8( tpl.name + " · 源模块" ) );
                commit.Add( srcGrp );
                for( BOARD_ITEM* m : srcMembers )
                    srcGrp->AddItem( m );
                ++createdGroups;
            }
        }

        commit.Push( wxS( "模块化一键复用布局" ) );

        // Fill newly added zones in-place without adding an extra undo entry
        if( !createdZones.empty() )
        {
            LIXTEEN_PCB_SILENT_PROGRESS_REPORTER reporter;
            ZONE_FILLER                          filler( board, nullptr );
            filler.SetProgressReporter( &reporter );
            filler.Fill( createdZones, false, nullptr );
        }

        syncPcbCanvas();

        if( m_toolManager && !itemsToSelect.empty() )
        {
            m_toolManager->RunAction( ACTIONS::selectionClear );
            m_toolManager->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &itemsToSelect );
        }

        nlohmann::json reply;
        reply["ok"]                       = true;
        reply["applied_channels"]         = static_cast<int>( plans.size() );
        reply["moved_footprints"]         = movedFps;
        reply["created_tracks"]           = createdTracks;
        reply["created_vias"]             = createdVias;
        reply["created_zones"]            = createdZonesCnt;
        reply["created_groups"]           = createdGroups;
        reply["skipped_ambiguous_tracks"] = skippedAmbig;
        payload                           = reply.dump();
        return;
    }

    // =========================================================================
    // 3. LIXTEEN_MODULAR_GROUP_SELECTION:<json>
    // =========================================================================
    if( isGroupSel )
    {
        std::string groupName = "功能模块";
        bool        lockGroup = false;
        try
        {
            const auto req = nlohmann::json::parse( payload.substr( 32 ) );
            groupName      = req.value( "name", groupName );
            lockGroup      = req.value( "lock", false );
        }
        catch( ... )
        {
        }

        if( !selTool )
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "选择工具不可用" } } ).dump();
            return;
        }

        std::vector<FOOTPRINT*> selFps;
        std::vector<PCB_TRACK*> selTracks;
        std::vector<PCB_VIA*>   selVias;
        std::vector<ZONE*>      selZones;
        std::vector<PCB_GROUP*> selGroups;
        ExpandSelectionMembers( selTool->GetSelection(), selFps, selTracks, selVias, selZones, selGroups );

        std::vector<BOARD_ITEM*> members;
        for( FOOTPRINT* fp : selFps ) members.push_back( fp );
        for( PCB_TRACK* tr : selTracks ) members.push_back( tr );
        for( PCB_VIA* v : selVias ) members.push_back( v );
        for( ZONE* z : selZones ) members.push_back( z );

        if( members.size() < 2 )
        {
            payload = nlohmann::json(
                { { "ok", false }, { "error", "请先在 PCB 中框选至少 2 个器件或走线再创建模块组" } } )
                          .dump();
            return;
        }

        if( m_toolManager )
            m_toolManager->RunAction( ACTIONS::selectionClear );

        BOARD_COMMIT commit( this );
        auto*        grp = new PCB_GROUP( board );
        grp->SetName( wxString::FromUTF8( groupName ) );
        commit.Add( grp );

        for( BOARD_ITEM* item : members )
        {
            commit.Modify( item );
            if( EDA_GROUP* oldGrp = item->GetParentGroup() )
                commit.Modify( oldGrp->AsEdaItem(), nullptr, RECURSE_MODE::NO_RECURSE );
            grp->AddItem( item );
        }
        if( lockGroup )
            grp->SetLocked( true );

        commit.Push( wxS( "创建模块组" ) );
        syncPcbCanvas();

        if( m_toolManager )
        {
            EDA_ITEMS selGrp = { grp };
            m_toolManager->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &selGrp );
        }

        payload = nlohmann::json( {
            { "ok", true },
            { "group_name", groupName },
            { "member_count", static_cast<int>( members.size() ) },
            { "locked", lockGroup },
        } ).dump();
        return;
    }

    // =========================================================================
    // 4. LIXTEEN_MODULAR_AUTO_CLUSTER[:<json>]
    // =========================================================================
    if( isAutoCluster )
    {
        double blockGapMm = 6.0;
        if( payload.size() > 29 && payload[28] == ':' )
        {
            try
            {
                const auto req = nlohmann::json::parse( payload.substr( 29 ) );
                blockGapMm     = req.value( "block_gap_mm", 6.0 );
            }
            catch( ... )
            {
            }
        }

        std::vector<ModFootprintSnap>               allBoardSnaps;
        std::unordered_map<std::string, FOOTPRINT*> refToFp;
        for( FOOTPRINT* fp : board->Footprints() )
        {
            if( !fp )
                continue;
            ModFootprintSnap snap = SnapshotFootprint( fp );
            refToFp[snap.ref]     = fp;
            allBoardSnaps.push_back( std::move( snap ) );
        }

        if( allBoardSnaps.empty() )
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "当前 PCB 没有可分块的器件" } } ).dump();
            return;
        }

        double originX = 30.0;
        double originY = 30.0;
        BOX2I  edgeBb  = board->GetBoardEdgesBoundingBox();
        if( edgeBb.GetWidth() > 0 && edgeBb.GetHeight() > 0 )
        {
            // Place functional clusters neatly right beside the board outline (or inside top-left if wide enough)
            originX = pcbIUScale.IUTomm( edgeBb.GetRight() ) + 10.0;
            originY = pcbIUScale.IUTomm( edgeBb.GetTop() );
        }
        else
        {
            BOX2I allBb = board->GetBoundingBox();
            if( allBb.GetWidth() > 0 && allBb.GetHeight() > 0 )
            {
                originX = pcbIUScale.IUTomm( allBb.GetLeft() );
                originY = pcbIUScale.IUTomm( allBb.GetTop() );
            }
        }

        const std::vector<FunctionalClusterBlock> clusters =
            ComputeFunctionalClusters( allBoardSnaps, originX, originY, blockGapMm );

        BOARD_COMMIT   commit( this );
        int            movedCount   = 0;
        int            createdGrps  = 0;
        nlohmann::json clusterNames = nlohmann::json::array();

        for( const FunctionalClusterBlock& blk : clusters )
        {
            clusterNames.push_back( blk.name );
            std::vector<BOARD_ITEM*> members;

            for( const std::string& ref : blk.refs )
            {
                auto itFp  = refToFp.find( ref );
                auto itPos = blk.ref_positions_mm.find( ref );
                if( itFp == refToFp.end() || !itFp->second || itPos == blk.ref_positions_mm.end() )
                    continue;
                FOOTPRINT* fp = itFp->second;
                commit.Modify( fp );
                fp->SetPosition( VECTOR2I( pcbIUScale.mmToIU( itPos->second.first ),
                                           pcbIUScale.mmToIU( itPos->second.second ) ) );
                members.push_back( fp );
                ++movedCount;
            }

            if( members.size() >= 2 )
            {
                auto* grp = new PCB_GROUP( board );
                grp->SetName( wxString::FromUTF8( blk.name ) );
                commit.Add( grp );
                for( BOARD_ITEM* m : members )
                {
                    if( EDA_GROUP* oldGrp = m->GetParentGroup() )
                        commit.Modify( oldGrp->AsEdaItem(), nullptr, RECURSE_MODE::NO_RECURSE );
                    grp->AddItem( m );
                }
                ++createdGrps;
            }
        }

        commit.Push( wxS( "按功能一键模块化分块" ) );
        syncPcbCanvas();

        if( m_toolManager )
            m_toolManager->RunAction( ACTIONS::zoomFitScreen );

        payload = nlohmann::json( {
            { "ok", true },
            { "cluster_count", static_cast<int>( clusters.size() ) },
            { "moved_footprints", movedCount },
            { "created_groups", createdGrps },
            { "cluster_names", clusterNames },
        } ).dump();
        return;
    }

    // =========================================================================
    // 5. LIXTEEN_MODULAR_TRANSFORM_GROUP:<json>
    // =========================================================================
    if( isTransformGrp )
    {
        std::string action;
        try
        {
            const auto req = nlohmann::json::parse( payload.substr( 32 ) );
            action         = req.value( "action", "" );
        }
        catch( ... )
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "模块变换参数无效" } } ).dump();
            return;
        }

        if( !selTool || selTool->GetSelection().Empty() )
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "请先选中一个模块组或若干器件" } } ).dump();
            return;
        }

        // Resolve target groups or standalone selected board items
        std::vector<PCB_GROUP*>  targetGroups;
        std::unordered_set<const PCB_GROUP*> seenGroups;
        std::vector<BOARD_ITEM*> targetItems;
        std::unordered_set<const BOARD_ITEM*> seenItems;

        for( EDA_ITEM* item : selTool->GetSelection() )
        {
            if( !item )
                continue;
            if( item->Type() == PCB_GROUP_T )
            {
                auto* grp = static_cast<PCB_GROUP*>( item );
                if( seenGroups.insert( grp ).second )
                    targetGroups.push_back( grp );
            }
            else if( auto* parentGrp = dynamic_cast<PCB_GROUP*>( item->GetParentGroup() ) )
            {
                if( seenGroups.insert( parentGrp ).second )
                    targetGroups.push_back( parentGrp );
            }
            else if( auto* bi = dynamic_cast<BOARD_ITEM*>( item ) )
            {
                if( bi->Type() == PCB_PAD_T )
                    bi = static_cast<PAD*>( bi )->GetParentFootprint();
                if( bi && seenItems.insert( bi ).second )
                    targetItems.push_back( bi );
            }
        }

        for( PCB_GROUP* grp : targetGroups )
        {
            for( BOARD_ITEM* member : grp->GetBoardItems() )
            {
                if( member && seenItems.insert( member ).second )
                    targetItems.push_back( member );
            }
        }

        if( action == "ungroup" )
        {
            if( targetGroups.empty() )
            {
                payload = nlohmann::json( { { "ok", false }, { "error", "当前选中项不属于任何模块组" } } ).dump();
                return;
            }

            if( m_toolManager )
                m_toolManager->RunAction( ACTIONS::selectionClear );

            BOARD_COMMIT commit( this );
            EDA_ITEMS    reselect;
            int          ungroupedMembers = 0;

            for( PCB_GROUP* grp : targetGroups )
            {
                commit.Remove( grp );
                for( EDA_ITEM* member : grp->GetItems() )
                {
                    commit.Modify( member, nullptr, RECURSE_MODE::NO_RECURSE );
                    reselect.push_back( member );
                    ++ungroupedMembers;
                }
                grp->RemoveAll();
            }

            commit.Push( wxS( "解散模块组" ) );
            syncPcbCanvas();

            if( m_toolManager && !reselect.empty() )
                m_toolManager->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &reselect );

            payload = nlohmann::json( {
                { "ok", true },
                { "action", action },
                { "affected_count", ungroupedMembers },
            } ).dump();
            return;
        }

        if( targetItems.empty() )
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "没有可变换的模块成员" } } ).dump();
            return;
        }

        BOX2I bb = targetItems.front()->GetBoundingBox();
        for( size_t i = 1; i < targetItems.size(); ++i )
            bb.Merge( targetItems[i]->GetBoundingBox() );
        const VECTOR2I centre = bb.Centre();

        BOARD_COMMIT commit( this );
        bool         newLocked = false;

        if( action == "rotate_90" )
        {
            for( BOARD_ITEM* it : targetItems )
            {
                commit.Modify( it );
                it->Rotate( centre, EDA_ANGLE( 90.0, DEGREES_T ) );
            }
            commit.Push( wxS( "模块整块旋转 90°" ) );
        }
        else if( action == "flip_layer" )
        {
            for( BOARD_ITEM* it : targetItems )
            {
                commit.Modify( it );
                it->Flip( centre, FLIP_DIRECTION::LEFT_RIGHT );
            }
            commit.Push( wxS( "模块整块翻面" ) );
        }
        else if( action == "toggle_lock" )
        {
            bool anyUnlocked = false;
            for( PCB_GROUP* grp : targetGroups )
                if( !grp->IsLocked() ) anyUnlocked = true;
            if( targetGroups.empty() )
            {
                for( BOARD_ITEM* it : targetItems )
                    if( !it->IsLocked() ) anyUnlocked = true;
            }
            newLocked = anyUnlocked;

            for( PCB_GROUP* grp : targetGroups )
            {
                commit.Modify( grp );
                grp->SetLocked( newLocked );
            }
            for( BOARD_ITEM* it : targetItems )
            {
                commit.Modify( it );
                it->SetLocked( newLocked );
            }
            commit.Push( newLocked ? wxS( "锁定模块组" ) : wxS( "解锁模块组" ) );
        }
        else
        {
            payload = nlohmann::json( { { "ok", false }, { "error", "未知的模块变换指令" } } ).dump();
            return;
        }

        syncPcbCanvas();

        payload = nlohmann::json( {
            { "ok", true },
            { "action", action },
            { "affected_count", static_cast<int>( targetItems.size() ) },
            { "locked", newLocked },
            { "group_name", targetGroups.empty() ? std::string() : PcbUtf8( targetGroups.front()->GetName() ) },
        } ).dump();
        return;
    }
}
