#include "lixteen_pcb_impedance_sync.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <vector>

#include <base_units.h>
#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/panel_board_stackup.h>
#include <lixteen/pcb/diff_pair_grouping.h>
#include <lixteen/pcb/stackup_impedance.h>
#include <lixteen_impedance_bridge.h>
#include <netclass.h>
#include <netinfo.h>
#include <pcb_track.h>
#include <project.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <zone.h>


namespace
{

std::string ToLowerAsciiLocal( std::string_view aIn )
{
    std::string out( aIn );
    for( char& ch : out )
        ch = static_cast<char>( std::tolower( static_cast<unsigned char>( ch ) ) );
    return out;
}


bool EndsWithIcase( const std::string& aText, std::string_view aSuffix )
{
    if( aText.size() < aSuffix.size() )
        return false;
    return ToLowerAsciiLocal( std::string_view( aText ).substr( aText.size() - aSuffix.size() ) )
           == ToLowerAsciiLocal( aSuffix );
}


// Returns normalized pair stem + polarity ('P' or 'N'), or 0 if not a recognizable diff net.
std::string CanonicalDiffPairKey( std::string_view aNetName, char& aOutPolarity )
{
    aOutPolarity = 0;
    std::string s( aNetName );
    if( s.empty() )
        return {};

    // Strip leading hierarchical '/' path prefix if present to normalize short name,
    // while retaining sheet path prefix for matching within the same hierarchy.
    const size_t slashPos = s.find_last_of( '/' );
    const std::string prefix = ( slashPos != std::string::npos ) ? s.substr( 0, slashPos + 1 ) : std::string();
    std::string       leaf   = ( slashPos != std::string::npos ) ? s.substr( slashPos + 1 ) : s;
    if( leaf.size() < 2 )
        return {};

    struct SuffixPair
    {
        const char* pos;
        const char* neg;
        const char* stemKeep;
    };
    static const SuffixPair kPairs[] = {
        { "_DP", "_DM", "" },
        { "_D_P", "_D_N", "_D" },
        { "_P", "_N", "" },
        { "_+", "_-", "" },
        { "+", "-", "" },
        { "TXP", "TXN", "TX" },
        { "RXP", "RXN", "RX" },
        { "CLKP", "CLKN", "CLK" },
        { "DP", "DM", "" }
    };

    for( const auto& sp : kPairs )
    {
        if( EndsWithIcase( leaf, sp.pos ) )
        {
            const size_t sufLen = std::char_traits<char>::length( sp.pos );
            if( leaf.size() > sufLen )
            {
                aOutPolarity = 'P';
                return ToLowerAsciiLocal( prefix + leaf.substr( 0, leaf.size() - sufLen ) + sp.stemKeep );
            }
        }
        if( EndsWithIcase( leaf, sp.neg ) )
        {
            const size_t sufLen = std::char_traits<char>::length( sp.neg );
            if( leaf.size() > sufLen )
            {
                aOutPolarity = 'N';
                return ToLowerAsciiLocal( prefix + leaf.substr( 0, leaf.size() - sufLen ) + sp.stemKeep );
            }
        }
    }

    return {};
}


void AugmentRulesFromBoardIdentifiers( BOARD*                                aBoard,
                                       PROJECT&                              aPrj,
                                       lixteen::pcb::ProjectImpedanceConfig& aCfg,
                                       bool*                                 aOutAddedRule )
{
    if( aOutAddedRule )
        *aOutAddedRule = false;

    auto hasRule = [&]( std::string_view aKind, std::string_view aScope ) -> bool
    {
        const std::string lowScope = ToLowerAsciiLocal( aScope );
        for( const auto& r : aCfg.rules )
        {
            if( ToLowerAsciiLocal( r.scope_kind ) == ToLowerAsciiLocal( aKind )
                && ToLowerAsciiLocal( r.scope_name ) == lowScope )
            {
                return true;
            }
        }
        return false;
    };

    if( std::shared_ptr<NET_SETTINGS> ns = aPrj.GetProjectFile().NetSettings() )
    {
        for( const auto& [ncNameWx, ncPtr] : ns->GetNetclasses() )
        {
            if( !ncPtr )
                continue;
            const std::string ncStd = ncNameWx.ToStdString();
            if( hasRule( "netclass", ncStd ) )
                continue;

            bool   isDiff     = false;
            double targetOhms = 0.0;
            if( lixteen::pcb::TryInferImpedanceFromIdentifier( ncStd, isDiff, targetOhms ) )
            {
                lixteen::pcb::NetImpedanceRule r;
                r.id               = ncStd;
                r.scope_kind       = "netclass";
                r.scope_name       = ncStd;
                r.is_differential  = isDiff;
                r.target_ohms      = targetOhms;
                r.model            = lixteen::pcb::ImpedanceModelKind::AutoByLayer;
                r.preferred_layer  = "F.Cu";
                r.preferred_gap_mm = isDiff ? 0.15 : 0.20;
                r.enabled          = true;
                aCfg.rules.push_back( std::move( r ) );
                if( aOutAddedRule )
                    *aOutAddedRule = true;
            }
        }
    }

    if( aBoard )
    {
        for( const NETINFO_ITEM* net : aBoard->GetNetInfo() )
        {
            if( !net || net->GetNetCode() <= 0 )
                continue;
            const std::string longName  = net->GetNetname().ToStdString();
            const std::string shortName = net->GetShortNetname().ToStdString();
            if( longName.empty() )
                continue;
            if( hasRule( "net", longName ) || ( !shortName.empty() && hasRule( "net", shortName ) ) )
                continue;

            bool   isDiff     = false;
            double targetOhms = 0.0;
            if( lixteen::pcb::TryInferImpedanceFromIdentifier( longName, isDiff, targetOhms ) )
            {
                lixteen::pcb::NetImpedanceRule r;
                r.id               = "net_" + longName;
                r.scope_kind       = "net";
                r.scope_name       = longName;
                r.is_differential  = isDiff;
                r.target_ohms      = targetOhms;
                r.model            = lixteen::pcb::ImpedanceModelKind::AutoByLayer;
                r.preferred_layer  = "F.Cu";
                r.preferred_gap_mm = isDiff ? 0.15 : 0.20;
                r.enabled          = true;
                aCfg.rules.push_back( std::move( r ) );
                if( aOutAddedRule )
                    *aOutAddedRule = true;
            }
        }
    }
}

} // namespace


int LixteenSyncSchematicDiffPairsToBoard( BOARD*                    aBoard,
                                          PROJECT&                  aPrj,
                                          std::vector<std::string>* aOutLogs )
{
    if( !aBoard || aPrj.IsNullProject() )
        return 0;

    std::shared_ptr<NET_SETTINGS> ns = aPrj.GetProjectFile().NetSettings();
    if( !ns )
        return 0;

    std::vector<std::string> boardNets;
    for( const NETINFO_ITEM* net : aBoard->GetNetInfo() )
    {
        if( !net || net->GetNetCode() <= 0 )
            continue;
        const std::string n = std::string( net->GetNetname().ToUTF8() );
        if( !n.empty() )
            boardNets.push_back( n );
    }

    std::vector<lixteen::pcb::DiffPairDirectiveInput> directiveInputs;
    for( const auto& [netNameWx, clsSet] : ns->GetNetclassLabelAssignments() )
    {
        lixteen::pcb::DiffPairDirectiveInput inp;
        inp.net_name = std::string( netNameWx.ToUTF8() );
        for( const wxString& clsWx : clsSet )
            inp.directive_classes.push_back( std::string( clsWx.ToUTF8() ) );
        directiveInputs.push_back( std::move( inp ) );
    }

    const std::vector<lixteen::pcb::ResolvedDiffPairGroup> pairs =
            lixteen::pcb::BuildDiffPairGroupsFromDirectives( boardNets, directiveInputs );

    std::vector<std::pair<wxString, wxString>> explicitCouplings;
    explicitCouplings.reserve( pairs.size() );
    for( const auto& grp : pairs )
    {
        explicitCouplings.emplace_back( wxString::FromUTF8( grp.pos_net ),
                                        wxString::FromUTF8( grp.neg_net ) );
    }
    aBoard->SetExplicitDiffPairs( explicitCouplings );

    if( pairs.empty() )
        return 0;

    const lixteen::pcb::StackupSnapshot snap = PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( aBoard );

    bool nsModified = false;
    for( const auto& grp : pairs )
    {
        const wxString clsWx = wxString::FromUTF8( grp.group_class_name );
        const wxString posWx = wxString::FromUTF8( grp.pos_net );
        const wxString negWx = wxString::FromUTF8( grp.neg_net );

        double widthMm = 0.15;
        double gapMm   = 0.15;
        {
            lixteen::pcb::ImpedanceSynthesisRequest req;
            req.copper_layer_index = lixteen::pcb::ResolveCopperLayerIndexByName( snap, "F.Cu" );
            req.model              = lixteen::pcb::ImpedanceModelKind::AutoByLayer;
            req.is_differential    = true;
            req.target_ohms        = grp.target_ohms;
            req.preferred_gap_mm   = 0.15;
            const auto res         = lixteen::pcb::SynthesizeImpedanceGeometry( snap, req );
            if( res.ok && res.width_mm > 0.05 && res.gap_mm > 0.05 )
            {
                widthMm = res.width_mm;
                gapMm   = res.gap_mm;
            }
        }

        if( !ns->HasNetclass( clsWx ) )
        {
            auto nc = std::make_shared<NETCLASS>( clsWx, false );
            // Give specific impedance diff classes (e.g. DIFF_90R) higher priority than generic DIFF_PAIR
            const bool isGeneric = ( ToLowerAsciiLocal( grp.group_class_name ) == "diff_pair" );
            nc->SetPriority( isGeneric ? 50 : 15 );
            nc->SetDiffPairWidth( pcbIUScale.mmToIU( widthMm ) );
            nc->SetDiffPairGap( pcbIUScale.mmToIU( gapMm ) );
            ns->SetNetclass( clsWx, nc );
            nsModified = true;
        }
        else if( auto existing = ns->GetNetClassByName( clsWx ) )
        {
            if( !existing->HasDiffPairWidth() || !existing->HasDiffPairGap() )
            {
                existing->SetDiffPairWidth( pcbIUScale.mmToIU( widthMm ) );
                existing->SetDiffPairGap( pcbIUScale.mmToIU( gapMm ) );
                nsModified = true;
            }
            else
            {
                widthMm = pcbIUScale.IUTomm( existing->GetDiffPairWidth() );
                gapMm   = pcbIUScale.IUTomm( existing->GetDiffPairGap() );
            }
        }

        // Register explicit pattern assignments so the diff group immediately appears in
        // Board Setup -> Net Classes (网络对与阻抗) and drives PCB differential routing rules.
        ns->SetNetclassPatternAssignment( posWx, clsWx );
        ns->SetNetclassPatternAssignment( negWx, clsWx );
        nsModified = true;

        if( aOutLogs )
        {
            char buf[256]{};
            std::snprintf( buf, sizeof( buf ),
                           "已根据原理图差分对符号自动建立差分组 [%s]: %s / %s (线宽 %.3fmm, 间距 %.3fmm, %.0fΩ)",
                           grp.group_class_name.c_str(), grp.pos_net.c_str(), grp.neg_net.c_str(),
                           widthMm, gapMm, grp.target_ohms );
            aOutLogs->push_back( buf );
        }
    }

    if( nsModified )
    {
        ns->ClearAllCaches();
        aBoard->SynchronizeNetsAndNetClasses( false );
    }

    return static_cast<int>( pairs.size() );
}


int LixteenApplyProjectAutoImpedanceRules( BOARD*                    aBoard,
                                            PROJECT&                  aPrj,
                                            bool                      aForceEvenIfDisabled,
                                            std::vector<std::string>* aOutLogs )
{
    if( !aBoard || aPrj.IsNullProject() )
        return 0;

    const std::filesystem::path cfgPath = LixteenResolveProjectImpedanceJsonPath( aPrj.GetProjectFullName() );
    lixteen::pcb::ProjectImpedanceConfig cfg;
    lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, cfg );

    if( !aForceEvenIfDisabled && !cfg.auto_calc_on_import_and_eco )
        return 0;

    bool addedRule = false;
    AugmentRulesFromBoardIdentifiers( aBoard, aPrj, cfg, &addedRule );

    if( cfg.rules.empty() )
        return 0;

    std::shared_ptr<NET_SETTINGS> ns = aPrj.GetProjectFile().NetSettings();
    if( !ns )
        return 0;

    const lixteen::pcb::StackupSnapshot snap = PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( aBoard );

    int  updatedCount = 0;
    bool cfgChanged   = addedRule;

    for( auto& rule : cfg.rules )
    {
        if( !rule.enabled )
            continue;

        const int layerIdx = lixteen::pcb::ResolveCopperLayerIndexByName( snap, rule.preferred_layer );

        lixteen::pcb::ImpedanceSynthesisRequest req;
        req.copper_layer_index = layerIdx;
        req.model              = rule.model;
        req.is_differential    = rule.is_differential;
        req.target_ohms        = rule.target_ohms;
        req.preferred_gap_mm   = ( rule.preferred_gap_mm > 0.04 ) ? rule.preferred_gap_mm : 0.15;

        const auto res = lixteen::pcb::SynthesizeImpedanceGeometry( snap, req );
        if( !res.ok )
            continue;

        const std::string resolvedLayerName = lixteen::pcb::CopperLayerDisplayName( snap, layerIdx );
        if( std::abs( rule.computed_width_mm - res.width_mm ) > 1e-4
            || std::abs( rule.computed_gap_mm - res.gap_mm ) > 1e-4
            || rule.preferred_layer != resolvedLayerName )
        {
            rule.computed_width_mm = res.width_mm;
            rule.computed_gap_mm   = res.gap_mm;
            rule.preferred_layer   = resolvedLayerName;
            cfgChanged             = true;
        }

        if( rule.scope_kind == "netclass" )
        {
            const wxString ncWx = wxString::FromUTF8( rule.scope_name );
            std::shared_ptr<NETCLASS> nc = ns->GetNetClassByName( ncWx );
            if( nc && nc->GetName().IsSameAs( ncWx, false ) )
            {
                if( rule.is_differential )
                {
                    nc->SetDiffPairWidth( pcbIUScale.mmToIU( res.width_mm ) );
                    nc->SetDiffPairGap( pcbIUScale.mmToIU( res.gap_mm ) );
                }
                else
                {
                    nc->SetTrackWidth( pcbIUScale.mmToIU( res.width_mm ) );
                }
                ++updatedCount;

                if( aOutLogs )
                {
                    aOutLogs->push_back( rule.scope_name + " -> " + std::to_string( res.width_mm ) + "mm ("
                                         + std::to_string( res.achieved_ohms ) + " ohm)" );
                }
            }
        }
    }

    if( updatedCount > 0 )
    {
        ns->ClearAllCaches();
        aBoard->SynchronizeNetsAndNetClasses( false );
    }

    if( cfgChanged && !cfgPath.empty() )
        lixteen::pcb::SaveProjectImpedanceConfig( cfgPath, cfg );

    return updatedCount;
}


std::vector<lixteen::workbench::DiagnosticEntry> LixteenEvaluateBoardImpedanceDrc( BOARD*   aBoard,
                                                                                  PROJECT& aPrj, std::string* aSkipped )
{
    std::vector<lixteen::workbench::DiagnosticEntry> out;
    if( aSkipped ) *aSkipped = "无有效工程";
    if( !aBoard || aPrj.IsNullProject() )
        return out;

    const std::filesystem::path cfgPath = LixteenResolveProjectImpedanceJsonPath( aPrj.GetProjectFullName() );
    lixteen::pcb::ProjectImpedanceConfig cfg;
    lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, cfg );

    if( aSkipped ) *aSkipped = "工程阻抗校验已关闭";
    if( !cfg.drc_check_enabled )
        return out;

    AugmentRulesFromBoardIdentifiers( aBoard, aPrj, cfg, nullptr );

    bool hasAnyEnabledRule = false;
    for( const auto& r : cfg.rules )
    {
        if( r.enabled )
        {
            hasAnyEnabledRule = true;
            break;
        }
    }
    if( aSkipped ) *aSkipped = "未配置有效目标阻抗";
    if( !hasAnyEnabledRule )
        return out;

    const lixteen::pcb::StackupSnapshot snap = PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( aBoard );

    const LSET                      cuMask = aBoard->GetEnabledLayers() & LSET::AllCuMask();
    // Must use CuStack() (physical top-to-bottom: F.Cu, In1.Cu, ..., B.Cu) rather than Seq()
    // because KiCad layer enum order puts B_Cu (2) before In1_Cu (4)!
    const std::vector<PCB_LAYER_ID> cuSeq  = cuMask.CuStack();
    std::map<PCB_LAYER_ID, int>     layerToCuIdx;
    for( size_t i = 0; i < cuSeq.size(); ++i )
        layerToCuIdx[cuSeq[i]] = static_cast<int>( i );

    // Track filled copper zones per copper layer to verify adjacent reference planes
    struct ZoneInfo
    {
        int   cuIdx   = -1;
        int   netCode = 0;
        BOX2I bbox;
    };
    std::vector<ZoneInfo> filledZones;
    std::set<int>         layersWithZones;

    for( ZONE* zone : aBoard->Zones() )
    {
        if( !zone || !zone->IsOnCopperLayer() || !zone->IsFilled() )
            continue;
        const LSET zLayers = zone->GetLayerSet() & LSET::AllCuMask();
        for( PCB_LAYER_ID lid : zLayers.CuStack() )
        {
            auto it = layerToCuIdx.find( lid );
            if( it != layerToCuIdx.end() )
            {
                ZoneInfo zi;
                zi.cuIdx   = it->second;
                zi.netCode = zone->GetNetCode();
                zi.bbox    = zone->GetBoundingBox();
                filledZones.push_back( zi );
                layersWithZones.insert( zi.cuIdx );
            }
        }
    }

    struct RawSeg
    {
        PCB_TRACK*  track = nullptr;
        PCB_LAYER_ID layerId = UNDEFINED_LAYER;
        int         cuIdx = 0;
        int         netCode = 0;
        std::string netName;
        std::string shortNet;
        std::string netclassName;
        std::string diffBase;
        char        diffPolarity = 0;
        double      x1Mm = 0.0;
        double      y1Mm = 0.0;
        double      x2Mm = 0.0;
        double      y2Mm = 0.0;
        double      dx = 0.0;
        double      dy = 0.0;
        double      lengthMm = 0.0;
        double      widthMm = 0.0;
        VECTOR2I    midIu;
        std::string uuidStr;
    };

    std::vector<RawSeg> segs;
    for( PCB_TRACK* tr : aBoard->Tracks() )
    {
        if( !tr || tr->Type() != PCB_TRACE_T )
            continue;

        auto lit = layerToCuIdx.find( tr->GetLayer() );
        if( lit == layerToCuIdx.end() )
            continue;

        const double x1  = pcbIUScale.IUTomm( tr->GetStart().x );
        const double y1  = pcbIUScale.IUTomm( tr->GetStart().y );
        const double x2  = pcbIUScale.IUTomm( tr->GetEnd().x );
        const double y2  = pcbIUScale.IUTomm( tr->GetEnd().y );
        const double vx  = x2 - x1;
        const double vy  = y2 - y1;
        const double len = std::hypot( vx, vy );
        if( len < 0.20 )
            continue;

        RawSeg s;
        s.track        = tr;
        s.layerId      = tr->GetLayer();
        s.cuIdx        = lit->second;
        s.netCode      = tr->GetNetCode();
        s.netName      = tr->GetNetname().ToStdString();
        s.shortNet     = tr->GetNet() ? tr->GetNet()->GetShortNetname().ToStdString() : s.netName;
        s.netclassName = tr->GetNetClassName().ToStdString();
        s.diffBase     = CanonicalDiffPairKey( s.netName.empty() ? s.shortNet : s.netName, s.diffPolarity );
        s.x1Mm         = x1;
        s.y1Mm         = y1;
        s.x2Mm         = x2;
        s.y2Mm         = y2;
        s.dx           = vx / len;
        s.dy           = vy / len;
        s.lengthMm     = len;
        s.widthMm      = pcbIUScale.IUTomm( tr->GetWidth() );
        s.midIu        = ( tr->GetStart() + tr->GetEnd() ) / 2;
        s.uuidStr      = tr->m_Uuid.AsString().ToStdString();
        segs.push_back( std::move( s ) );
    }

    if( aSkipped ) *aSkipped = "没有可计算的走线段";
    if( segs.empty() )
        return out;

    std::vector<lixteen::pcb::RoutedTrackSample> samples;
    samples.reserve( segs.size() );

    for( size_t i = 0; i < segs.size(); ++i )
    {
        const RawSeg& a = segs[i];

        // Find best coupled differential partner segment on the same copper layer
        double      bestEdgeGapMm = -1.0;
        std::string partnerNet;

        if( a.diffPolarity != 0 && !a.diffBase.empty() )
        {
            for( size_t j = 0; j < segs.size(); ++j )
            {
                if( i == j )
                    continue;
                const RawSeg& b = segs[j];
                if( b.cuIdx != a.cuIdx || b.diffPolarity == 0 || b.diffPolarity == a.diffPolarity
                    || b.diffBase != a.diffBase )
                {
                    continue;
                }

                const double dot = std::abs( a.dx * b.dx + a.dy * b.dy );
                if( dot < 0.90 )
                    continue;

                // Longitudinal projection overlap along unit vector a
                const double bProj1 = ( b.x1Mm - a.x1Mm ) * a.dx + ( b.y1Mm - a.y1Mm ) * a.dy;
                const double bProj2 = ( b.x2Mm - a.x1Mm ) * a.dx + ( b.y2Mm - a.y1Mm ) * a.dy;
                const double lo     = std::max( 0.0, std::min( bProj1, bProj2 ) );
                const double hi     = std::min( a.lengthMm, std::max( bProj1, bProj2 ) );
                const double ovLen  = hi - lo;
                if( ovLen < 0.20 * std::min( a.lengthMm, b.lengthMm ) )
                    continue;

                // Transverse center-to-center distance
                const double bMidX      = 0.5 * ( b.x1Mm + b.x2Mm ) - a.x1Mm;
                const double bMidY      = 0.5 * ( b.y1Mm + b.y2Mm ) - a.y1Mm;
                const double centerDist = std::abs( bMidX * ( -a.dy ) + bMidY * a.dx );
                const double edgeGap    = centerDist - 0.5 * ( a.widthMm + b.widthMm );
                if( edgeGap >= 0.03 && edgeGap <= 1.50 )
                {
                    if( bestEdgeGapMm < 0.0 || edgeGap < bestEdgeGapMm )
                    {
                        bestEdgeGapMm = edgeGap;
                        partnerNet    = b.netName;
                    }
                }
            }
        }

        // Reference plane presence: adjacent layer marked as plane OR filled zone on adjacent layer
        // (If the board has zero poured zones anywhere yet, assume reference plane will be poured so
        // pre-pour routing width verification doesn't falsely fail purely for unpoured planes.)
        bool hasRef = true;
        if( !filledZones.empty() )
        {
            hasRef = false;
            const int nCu = static_cast<int>( snap.copper_layers.size() );
            for( int adj : { a.cuIdx - 1, a.cuIdx + 1 } )
            {
                if( adj < 0 || adj >= nCu )
                    continue;
                if( snap.copper_layers[static_cast<size_t>( adj )].is_plane_hint )
                {
                    hasRef = true;
                    break;
                }
                for( const ZoneInfo& z : filledZones )
                {
                    if( z.cuIdx == adj && z.netCode != a.netCode && z.bbox.Contains( a.midIu ) )
                    {
                        hasRef = true;
                        break;
                    }
                }
                if( hasRef )
                    break;
            }
        }

        lixteen::pcb::RoutedTrackSample smp;
        smp.net_name             = a.netName;
        smp.netclass_name        = a.netclassName;
        smp.partner_net_name     = partnerNet;
        smp.copper_layer_index   = a.cuIdx;
        smp.layer_name           = aBoard->GetLayerName( a.layerId ).ToStdString();
        smp.length_mm            = a.lengthMm;
        smp.width_mm             = a.widthMm;
        smp.measured_diff_gap_mm = bestEdgeGapMm;
        smp.coplanar_gnd_gap_mm  = -1.0;
        smp.has_reference_plane  = hasRef;
        smp.item_uuid            = a.uuidStr;
        smp.x_mm                 = pcbIUScale.IUTomm( a.midIu.x );
        smp.y_mm                 = pcbIUScale.IUTomm( a.midIu.y );
        samples.push_back( std::move( smp ) );
    }

    size_t evaluated = 0;
    const auto findings = lixteen::pcb::EvaluateRoutedTracksImpedanceWithCount( snap, cfg, samples, evaluated );
    if( aSkipped ) *aSkipped = evaluated ? "" : "目标未匹配走线或缺少有效层叠";

    const bool isErrorSev = ( ToLowerAsciiLocal( cfg.drc_severity ) != "warning" );

    out.reserve( findings.size() );
    for( const auto& f : findings )
    {
        lixteen::workbench::DiagnosticEntry entry;
        entry.source   = lixteen::workbench::DiagnosticSource::Drc;
        entry.severity = isErrorSev ? lixteen::workbench::DiagnosticSeverity::Error
                                    : lixteen::workbench::DiagnosticSeverity::Warning;
        entry.code     = f.is_differential ? "diff_impedance_mismatch" : "impedance_mismatch";
        entry.title    = f.title;
        entry.detail   = f.detail;

        PCB_LAYER_ID layerId = F_Cu;
        for( PCB_LAYER_ID lid : cuSeq )
        {
            if( aBoard->GetLayerName( lid ).ToStdString() == f.layer_name )
            {
                layerId = lid;
                break;
            }
        }

        entry.location             = wxString::Format( wxS( "%s (%.2f, %.2f mm)" ),
                                                       wxString::FromUTF8( f.layer_name ), f.x_mm, f.y_mm )
                                             .ToUTF8()
                                             .data();
        entry.target.document      = lixteen::workbench::DocumentKind::Pcb;
        entry.target.item_uuid     = f.item_uuid;
        entry.target.layer_id      = static_cast<int>( layerId );
        entry.target.pos_x_iu      = pcbIUScale.mmToIU( f.x_mm );
        entry.target.pos_y_iu      = pcbIUScale.mmToIU( f.y_mm );

        out.push_back( std::move( entry ) );
    }

    return out;
}
