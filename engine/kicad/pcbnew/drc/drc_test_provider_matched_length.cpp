/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <common.h>
#include <board.h>
#include <board_design_settings.h>
#include <board_stackup_manager/board_stackup.h>
#include <drc/drc_item.h>
#include <drc/drc_test_provider.h>
#include <drc/drc_length_report.h>
#include <footprint.h>
#include <length_delay_calculation/length_delay_calculation.h>
#include <pad.h>
#include <pcb_track.h>

#include <connectivity/connectivity_data.h>
#include <connectivity/from_to_cache.h>

#include <nlohmann/json.hpp>
#include <wx/filename.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <vector>


/*
    Single-ended matched length + skew + via count test.
    Errors generated:
    - DRCE_LENGTH_OUT_OF_RANGE
    - DRCE_SKEW_OUT_OF_RANGE
    - DRCE_TOO_MANY_VIAS
    Todo: arc support
*/

class DRC_TEST_PROVIDER_MATCHED_LENGTH : public DRC_TEST_PROVIDER
{
public:
    DRC_TEST_PROVIDER_MATCHED_LENGTH () :
        m_board( nullptr )
    {}

    virtual ~DRC_TEST_PROVIDER_MATCHED_LENGTH() = default;

    virtual bool Run() override;

    virtual const wxString GetName() const override { return wxT( "length" ); };

private:

    bool runInternal( bool aDelayReportMode = false );

    using CONNECTION = DRC_LENGTH_REPORT::ENTRY;

    void checkLengths( const DRC_CONSTRAINT& aConstraint,
                       const std::vector<CONNECTION>& aMatchedConnections );
    void checkSkews( const DRC_CONSTRAINT& aConstraint,
                     const std::vector<CONNECTION>& aMatchedConnections );
    void checkViaCounts( const DRC_CONSTRAINT& aConstraint,
                         const std::vector<CONNECTION>& aMatchedConnections );
    void checkLixteenXSignalGroups( const std::set<wxString>& aDruRuleNames );

private:
    BOARD*            m_board;
    DRC_LENGTH_REPORT m_report;
};

void DRC_TEST_PROVIDER_MATCHED_LENGTH::checkLengths( const DRC_CONSTRAINT& aConstraint,
                                                     const std::vector<CONNECTION>& aMatchedConnections )
{
    for( const DRC_LENGTH_REPORT::ENTRY& ent : aMatchedConnections )
    {
        bool minViolation = false;
        bool maxViolation = false;
        int  minLen = 0;
        int  maxLen = 0;

        const bool          isTimeDomain = aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN );
        const EDA_DATA_TYPE dataType = isTimeDomain ? EDA_DATA_TYPE::TIME : EDA_DATA_TYPE::DISTANCE;

        if( !isTimeDomain )
        {
            if( aConstraint.GetValue().HasMin() && ent.total < aConstraint.GetValue().Min() )
            {
                minViolation = true;
                minLen = aConstraint.GetValue().Min();
            }
            else if( aConstraint.GetValue().HasMax() && ent.total > aConstraint.GetValue().Max() )
            {
                maxViolation = true;
                maxLen = aConstraint.GetValue().Max();
            }
        }
        else
        {
            if( aConstraint.GetValue().HasMin() && ent.totalDelay < aConstraint.GetValue().Min() )
            {
                minViolation = true;
                minLen = aConstraint.GetValue().Min();
            }
            else if( aConstraint.GetValue().HasMax() && ent.totalDelay > aConstraint.GetValue().Max() )
            {
                maxViolation = true;
                maxLen = aConstraint.GetValue().Max();
            }
        }

        if( ( minViolation || maxViolation ) )
        {
            std::shared_ptr<DRC_ITEM> drcItem = DRC_ITEM::Create( DRCE_LENGTH_OUT_OF_RANGE );

            if( minViolation )
            {
                drcItem->SetErrorDetail( formatMsg( _( "(%s min length %s; actual %s)" ),
                                                    aConstraint.GetName(),
                                                    minLen,
                                                    aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN )
                                                            ? ent.totalDelay
                                                            : ent.total,
                                                    dataType ) );
            }
            else if( maxViolation )
            {
                drcItem->SetErrorDetail( formatMsg( _( "(%s max length %s; actual %s)" ),
                                                    aConstraint.GetName(),
                                                    maxLen,
                                                    aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN )
                                                            ? ent.totalDelay
                                                            : ent.total,
                                                    dataType ) );
            }

            for( auto offendingTrack : ent.items )
                drcItem->AddItem( offendingTrack );

            drcItem->SetViolatingRule( aConstraint.GetParentRule() );

            reportViolation( drcItem, ( *ent.items.begin() )->GetPosition(), ( *ent.items.begin() )->GetLayer() );
        }
    }
}

void DRC_TEST_PROVIDER_MATCHED_LENGTH::checkSkews( const DRC_CONSTRAINT& aConstraint,
                                                   const std::vector<CONNECTION>& aMatchedConnections )
{
    auto checkSkewsImpl = [this, &aConstraint]( const std::vector<CONNECTION>& connections )
    {
        const bool          isTimeDomain = aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::TIME_DOMAIN );
        const EDA_DATA_TYPE dataType = isTimeDomain ? EDA_DATA_TYPE::TIME : EDA_DATA_TYPE::DISTANCE;

        double   maxLength = 0;
        wxString maxNetname;

        if( !isTimeDomain )
        {
            for( const DRC_LENGTH_REPORT::ENTRY& ent : connections )
            {
                if( ent.total > maxLength )
                {
                    maxLength = ent.total;
                    maxNetname = ent.netname;
                }
            }
        }
        else
        {
            for( const DRC_LENGTH_REPORT::ENTRY& ent : connections )
            {
                if( ent.totalDelay > maxLength )
                {
                    maxLength = ent.totalDelay;
                    maxNetname = ent.netname;
                }
            }
        }

        for( const DRC_LENGTH_REPORT::ENTRY& ent : connections )
        {
            int skew = isTimeDomain ? KiROUND( ent.totalDelay - maxLength )
                                    : KiROUND( ent.total - maxLength );

            bool fail_min = false;
            bool fail_max = false;

            if( aConstraint.GetValue().HasMax() && abs( skew ) > aConstraint.GetValue().Max() )
                fail_max = true;
            else if( aConstraint.GetValue().HasMin() && abs( skew ) < aConstraint.GetValue().Min() )
                fail_min = true;

            if( fail_min || fail_max )
            {
                std::shared_ptr<DRC_ITEM> drcItem = DRC_ITEM::Create( DRCE_SKEW_OUT_OF_RANGE );
                wxString                  msg;

                double reportTotal = isTimeDomain ? ent.totalDelay : ent.total;

                if( fail_min )
                {
                    msg.Printf( _( "(%s min skew %s; actual %s; target net length %s (from %s); actual %s)" ),
                                aConstraint.GetName(),
                                MessageTextFromValue( aConstraint.GetValue().Min(), true, dataType ),
                                MessageTextFromValue( skew, true, dataType ),
                                MessageTextFromValue( maxLength, true, dataType ),
                                maxNetname,
                                MessageTextFromValue( reportTotal, true, dataType ) );
                }
                else
                {
                    msg.Printf( _( "(%s max skew %s; actual %s; target net length %s (from %s); actual %s)" ),
                                aConstraint.GetName(),
                                MessageTextFromValue( aConstraint.GetValue().Max(), true, dataType ),
                                MessageTextFromValue( skew, true, dataType ),
                                MessageTextFromValue( maxLength, true, dataType ),
                                maxNetname,
                                MessageTextFromValue( reportTotal, true, dataType ) );
                }

                drcItem->SetErrorDetail( msg );

                for( BOARD_CONNECTED_ITEM* offendingTrack : ent.items )
                    drcItem->SetItems( offendingTrack );

                drcItem->SetViolatingRule( aConstraint.GetParentRule() );

                reportViolation( drcItem, ( *ent.items.begin() )->GetPosition(), ( *ent.items.begin() )->GetLayer() );
            }
        }
    };

    if( aConstraint.GetOption( DRC_CONSTRAINT::OPTIONS::SKEW_WITHIN_DIFF_PAIRS ) )
    {
        // Find all pairs of nets in the matched connections
        std::map<int, CONNECTION> netcodeMap;

        for( const DRC_LENGTH_REPORT::ENTRY& ent : aMatchedConnections )
            netcodeMap[ent.netcode] = ent;

        std::vector<std::vector<CONNECTION>> matchedDiffPairs;

        for( auto& [netcode, connection] : netcodeMap )
        {
            NETINFO_ITEM* matchedNet = m_board->DpCoupledNet( connection.netinfo );

            if( matchedNet )
            {
                int matchedNetcode = matchedNet->GetNetCode();

                if( netcodeMap.count( matchedNetcode ) )
                {
                    std::vector<CONNECTION> pair{ connection, netcodeMap[matchedNetcode] };
                    matchedDiffPairs.emplace_back( std::move( pair ) );
                    netcodeMap.erase( matchedNetcode );
                }
            }
        }

        // Test all found pairs of nets
        for( const std::vector<CONNECTION>& matchedDiffPair : matchedDiffPairs )
            checkSkewsImpl( matchedDiffPair );
    }
    else
    {
        // Test all matched nets as a group
        checkSkewsImpl( aMatchedConnections );
    }
}


void DRC_TEST_PROVIDER_MATCHED_LENGTH::checkViaCounts( const DRC_CONSTRAINT& aConstraint,
                                                       const std::vector<CONNECTION>& aMatchedConnections )
{
    for( const auto& ent : aMatchedConnections )
    {
        std::shared_ptr<DRC_ITEM> drcItem = nullptr;

        if( aConstraint.GetValue().HasMax() && ent.viaCount > aConstraint.GetValue().Max() )
        {
            drcItem = DRC_ITEM::Create( DRCE_VIA_COUNT_OUT_OF_RANGE );
            wxString msg = wxString::Format( _( "(%s max count %d; actual %d)" ),
                                             aConstraint.GetName(),
                                             aConstraint.GetValue().Max(),
                                             ent.viaCount );

            drcItem->SetErrorMessage( _( "Too many vias on a connection" ) + wxS( " " ) + msg );
        }
        else if( aConstraint.GetValue().HasMin() && ent.viaCount < aConstraint.GetValue().Min() )
        {
            drcItem = DRC_ITEM::Create( DRCE_VIA_COUNT_OUT_OF_RANGE );
            wxString msg = wxString::Format( _( "(%s min count %d; actual %d)" ),
                                             aConstraint.GetName(),
                                             aConstraint.GetValue().Min(),
                                             ent.viaCount );

            drcItem->SetErrorMessage( _( "Too few vias on a connection" ) + wxS( " " ) + msg );
        }

        if( drcItem )
        {
            for( const BOARD_CONNECTED_ITEM* offendingTrack : ent.items )
                drcItem->SetItems( offendingTrack );

            drcItem->SetViolatingRule( aConstraint.GetParentRule() );

            reportViolation( drcItem, ( *ent.items.begin() )->GetPosition(), ( *ent.items.begin() )->GetLayer() );
        }
    }
}


bool DRC_TEST_PROVIDER_MATCHED_LENGTH::Run()
{
    return runInternal( false );
}


bool DRC_TEST_PROVIDER_MATCHED_LENGTH::runInternal( bool aDelayReportMode )
{
    m_board = m_drcEngine->GetBoard();
    m_report.Clear();

    if( !aDelayReportMode )
    {
        if( !reportPhase( _( "Gathering length-constrained connections..." ) ) )
            return false;
    }

    LSET boardCopperLayers = LSET::AllCuMask( m_board->GetCopperLayerCount() );
    std::map<DRC_RULE*, std::set<BOARD_CONNECTED_ITEM*> > itemSets;

    std::shared_ptr<FROM_TO_CACHE> ftCache = m_board->GetConnectivity()->GetFromToCache();

    ftCache->Rebuild( m_board );

    const size_t progressDelta = 100;
    size_t       count = 0;
    size_t       ii = 0;

    forEachGeometryItem( { PCB_TRACE_T, PCB_ARC_T, PCB_VIA_T, PCB_PAD_T }, boardCopperLayers,
            [&]( BOARD_ITEM *item ) -> bool
            {
                count++;
                return true;
            } );

    forEachGeometryItem( { PCB_TRACE_T, PCB_ARC_T, PCB_VIA_T, PCB_PAD_T }, boardCopperLayers,
            [&]( BOARD_ITEM *item ) -> bool
            {
                if( !reportProgress( ii++, count, progressDelta ) )
                    return false;

                for( DRC_CONSTRAINT_T jj : { LENGTH_CONSTRAINT, SKEW_CONSTRAINT, VIA_COUNT_CONSTRAINT } )
                {
                    DRC_CONSTRAINT constraint = m_drcEngine->EvalRules( jj, item, nullptr, item->GetLayer() );

                    if( constraint.IsNull() )
                        continue;

                    BOARD_CONNECTED_ITEM* citem = static_cast<BOARD_CONNECTED_ITEM*>( item );

                    itemSets[ constraint.GetParentRule() ].insert( citem );
                }

                return true;
            } );

    LENGTH_DELAY_CALCULATION* calc = m_board->GetLengthCalculation();

    std::map< DRC_RULE*, std::vector<CONNECTION> > matches;

    for( const auto& [rule, ruleItems] : itemSets )
    {
        std::map<int, std::set<BOARD_CONNECTED_ITEM*> > netMap;

        for( BOARD_CONNECTED_ITEM* item : ruleItems )
            netMap[item->GetNetCode()].insert( item );

        for( const auto& [netCode, netItems] : netMap )
        {
            std::vector<LENGTH_DELAY_CALCULATION_ITEM> lengthItems;
            lengthItems.reserve( netItems.size() );

            CONNECTION ent;
            ent.items = netItems;
            ent.netcode = netCode;
            ent.netname = m_board->GetNetInfo().GetNetItem( ent.netcode )->GetNetname();
            ent.netinfo = m_board->GetNetInfo().GetNetItem( ent.netcode );

            ent.viaCount = 0;
            ent.totalRoute = 0;
            ent.totalVia = 0;
            ent.totalPadToDie = 0;
            ent.fromItem = nullptr;
            ent.toItem = nullptr;

            for( BOARD_CONNECTED_ITEM* item : netItems )
            {
                LENGTH_DELAY_CALCULATION_ITEM lengthItem = calc->GetLengthCalculationItem( item );

                if( lengthItem.Type() != LENGTH_DELAY_CALCULATION_ITEM::TYPE::UNKNOWN )
                    lengthItems.emplace_back( lengthItem );
            }

            constexpr PATH_OPTIMISATIONS opts = {
                .OptimiseVias = true, .MergeTracks = true, .OptimiseTracesInPads = true, .InferViaInPad = false
            };
            LENGTH_DELAY_STATS details = calc->CalculateLengthDetails( lengthItems, opts, nullptr, nullptr,
                                                                       LENGTH_DELAY_LAYER_OPT::NO_LAYER_DETAIL,
                                                                       LENGTH_DELAY_DOMAIN_OPT::WITH_DELAY_DETAIL );
            ent.viaCount = details.NumVias;
            ent.totalVia = details.ViaLength;
            ent.totalViaDelay = details.ViaDelay;
            ent.totalRoute = static_cast<double>( details.TrackLength );
            ent.totalRouteDelay = static_cast<double>( details.TrackDelay );
            ent.totalPadToDie = details.PadToDieLength;
            ent.totalPadToDieDelay = details.PadToDieDelay;
            ent.total = ent.totalRoute + ent.totalVia + ent.totalPadToDie;
            ent.totalDelay = ent.totalRouteDelay + static_cast<double>( ent.totalViaDelay )
                             + static_cast<double>( ent.totalPadToDieDelay );
            ent.matchingRule = rule;

            if( FROM_TO_CACHE::FT_PATH* ftPath = ftCache->QueryFromToPath( ent.items ) )
            {
                ent.from = ftPath->fromName;
                ent.to = ftPath->toName;
            }
            else
            {
                ent.from = ent.to = _( "<unconstrained>" );
            }

            m_report.Add( ent );
            matches[rule].push_back( ent );
        }
    }

    if( !aDelayReportMode )
    {
        if( !reportPhase( _( "Checking length constraints..." ) ) )
            return false;

        ii = 0;
        count = matches.size();

        for( std::pair< DRC_RULE* const, std::vector<CONNECTION> > it : matches )
        {
            DRC_RULE *rule = it.first;
            auto& matchedConnections = it.second;

            if( !reportProgress( ii++, count, progressDelta ) )
                return false;

            std::sort( matchedConnections.begin(), matchedConnections.end(),
                       [] ( const CONNECTION&a, const CONNECTION&b ) -> int
                       {
                           return a.netname < b.netname;
                       } );

            if( getLogReporter() )
            {
                REPORT_AUX( wxString::Format( wxT( "Length-constrained traces for rule '%s':" ),
                                              it.first->m_Name ) );

                for( const DRC_LENGTH_REPORT::ENTRY& ent : matchedConnections )
                {
                    REPORT_AUX( wxString::Format( wxT( " - net: %s, from: %s, to: %s, %d matching items, "
                                                       "total: %s (tracks: %s, vias: %s, pad-to-die: %s), "
                                                       "vias: %d" ),
                                                  ent.netname,
                                                  ent.from, ent.to,
                                                  static_cast<int>( ent.items.size() ),
                                                  MessageTextFromValue( ent.total ),
                                                  MessageTextFromValue( ent.totalRoute ),
                                                  MessageTextFromValue( ent.totalVia ),
                                                  MessageTextFromValue( ent.totalPadToDie ),
                                                  ent.viaCount ) );
                }
            }

            std::optional<DRC_CONSTRAINT> lengthConstraint = rule->FindConstraint( LENGTH_CONSTRAINT );

            if( lengthConstraint && lengthConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
                checkLengths( *lengthConstraint, matchedConnections );

            std::optional<DRC_CONSTRAINT> skewConstraint = rule->FindConstraint( SKEW_CONSTRAINT );

            if( skewConstraint && skewConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
                checkSkews( *skewConstraint, matchedConnections );

            std::optional<DRC_CONSTRAINT> viaCountConstraint = rule->FindConstraint( VIA_COUNT_CONSTRAINT );

            if( viaCountConstraint && viaCountConstraint->GetSeverity() != RPT_SEVERITY_IGNORE )
                checkViaCounts( *viaCountConstraint, matchedConnections );
        }

        std::set<wxString> druRuleNames;
        for( const auto& [rule, _] : matches )
        {
            if( rule )
                druRuleNames.insert( rule->m_Name );
        }
        checkLixteenXSignalGroups( druRuleNames );
    }

    return !m_drcEngine->IsCancelled();
}


void DRC_TEST_PROVIDER_MATCHED_LENGTH::checkLixteenXSignalGroups(
        const std::set<wxString>& aDruRuleNames )
{
    if( !m_board )
        return;

    const wxString boardFile = m_board->GetFileName();
    if( boardFile.IsEmpty() )
        return;

    wxFileName xsFn( boardFile );
    xsFn.SetExt( wxS( "lixteen_xsignals.json" ) );
    const std::filesystem::path xsPath( xsFn.GetFullPath().ToStdWstring() );
    if( !std::filesystem::exists( xsPath ) )
        return;

    nlohmann::json root;
    try
    {
        std::ifstream ifs( xsPath, std::ios::binary );
        if( !ifs.is_open() )
            return;
        ifs >> root;
    }
    catch( ... )
    {
        return;
    }

    if( !root.contains( "groups" ) || !root["groups"].is_array() || root["groups"].empty() )
        return;

    // Build copper layer Z heights (mm) from active board stackup
    std::map<PCB_LAYER_ID, double> layerZMm;
    const int                      nCu     = std::max( 2, m_board->GetCopperLayerCount() );
    const auto                     cuStack = LSET::AllCuMask( nCu ).CuStack();
    {
        const BOARD_STACKUP& stackup = m_board->GetDesignSettings().GetStackupDescriptor();
        double               zMm     = 0.0;
        for( const BOARD_STACKUP_ITEM* item : stackup.GetList() )
        {
            if( !item )
                continue;
            const PCB_LAYER_ID lid = item->GetBrdLayerId();
            if( IsCopperLayer( lid ) )
                layerZMm[lid] = zMm;
            zMm += pcbIUScale.IUTomm( item->GetThickness() );
        }

        if( layerZMm.size() < cuStack.size() )
        {
            const double boardThickMm = std::max(
                    0.4, pcbIUScale.IUTomm( m_board->GetDesignSettings().GetBoardThickness() ) );
            const double step = ( cuStack.size() > 1 )
                                ? ( boardThickMm / static_cast<double>( cuStack.size() - 1 ) )
                                : boardThickMm;
            for( size_t i = 0; i < cuStack.size(); ++i )
                layerZMm[cuStack[i]] = step * static_cast<double>( i );
        }
    }

    auto layerZ = [&]( PCB_LAYER_ID aLid ) -> double
    {
        auto it = layerZMm.find( aLid );
        return ( it != layerZMm.end() ) ? it->second : 0.0;
    };

    auto findPad = [&]( const wxString& aRef, const wxString& aPadNum ) -> const PAD*
    {
        for( const FOOTPRINT* fp : m_board->Footprints() )
        {
            if( fp && fp->GetReferenceAsString().IsSameAs( aRef, false ) )
            {
                for( const PAD* p : fp->Pads() )
                {
                    if( p && p->GetNumber().IsSameAs( aPadNum, false ) )
                        return p;
                }
            }
        }
        return nullptr;
    };

    struct HopResult
    {
        double     copperMm = 0.0;
        double     viaZMm   = 0.0;
        int        viaCount = 0;
        bool       routed   = false;
        PCB_TRACK* firstTr  = nullptr;
    };

    auto measureHop = [&]( int aNetCode, const PAD* aPadA, const PAD* aPadB,
                           bool aIncludeViaZ ) -> HopResult
    {
        HopResult out;
        if( aNetCode <= 0 || !aPadA || !aPadB )
            return out;

        struct Node
        {
            VECTOR2I     pos;
            PCB_LAYER_ID layer;
        };
        struct Edge
        {
            int    to;
            double lenMm;
            double viaZMm;
            int    viaInc;
        };

        std::vector<Node>              nodes;
        std::vector<std::vector<Edge>> adj;

        auto addNode = [&]( const VECTOR2I& pos, PCB_LAYER_ID lid ) -> int
        {
            constexpr double kMergeIu = 60000.0; // 0.06 mm
            for( size_t i = 0; i < nodes.size(); ++i )
            {
                if( nodes[i].layer == lid )
                {
                    const double dx = static_cast<double>( nodes[i].pos.x - pos.x );
                    const double dy = static_cast<double>( nodes[i].pos.y - pos.y );
                    if( dx * dx + dy * dy <= kMergeIu * kMergeIu )
                        return static_cast<int>( i );
                }
            }
            const int idx = static_cast<int>( nodes.size() );
            nodes.push_back( Node{ pos, lid } );
            adj.emplace_back();
            return idx;
        };

        auto addEdge = [&]( int u, int v, double lenMm, double viaZMm, int viaInc )
        {
            if( u == v )
                return;
            adj[u].push_back( Edge{ v, lenMm, viaZMm, viaInc } );
            adj[v].push_back( Edge{ u, lenMm, viaZMm, viaInc } );
        };

        std::vector<const PCB_VIA*> netVias;
        for( PCB_TRACK* tr : m_board->Tracks() )
        {
            if( !tr || tr->GetNetCode() != aNetCode )
                continue;
            if( !out.firstTr )
                out.firstTr = tr;
            if( tr->Type() == PCB_VIA_T )
            {
                netVias.push_back( static_cast<const PCB_VIA*>( tr ) );
            }
            else
            {
                const PCB_LAYER_ID lid = tr->GetLayer();
                const int          u   = addNode( tr->GetStart(), lid );
                const int          v   = addNode( tr->GetEnd(), lid );
                const double       mm  = pcbIUScale.IUTomm( tr->GetLength() );
                addEdge( u, v, mm, 0.0, 0 );
            }
        }

        for( const PCB_VIA* via : netVias )
        {
            const VECTOR2I vp   = via->GetPosition();
            const double   hitR = std::max( static_cast<double>( via->GetWidth() ) * 0.65, 120000.0 );
            const double   r2   = hitR * hitR;
            std::vector<int> touching;
            for( size_t i = 0; i < nodes.size(); ++i )
            {
                if( !via->IsOnLayer( nodes[i].layer ) )
                    continue;
                const double dx = static_cast<double>( nodes[i].pos.x - vp.x );
                const double dy = static_cast<double>( nodes[i].pos.y - vp.y );
                if( dx * dx + dy * dy <= r2 )
                    touching.push_back( static_cast<int>( i ) );
            }
            for( size_t a = 0; a < touching.size(); ++a )
            {
                for( size_t b = a + 1; b < touching.size(); ++b )
                {
                    const int u = touching[a];
                    const int v = touching[b];
                    if( nodes[u].layer == nodes[v].layer )
                    {
                        addEdge( u, v, 0.0, 0.0, 0 );
                    }
                    else
                    {
                        const double zSpan = std::abs( layerZ( nodes[u].layer ) - layerZ( nodes[v].layer ) );
                        const double zMm   = aIncludeViaZ ? std::max( 0.05, zSpan ) : 0.0;
                        addEdge( u, v, 0.0, zMm, 1 );
                    }
                }
            }
        }

        const int srcId = static_cast<int>( nodes.size() );
        nodes.push_back( Node{ aPadA->GetPosition(), UNDEFINED_LAYER } );
        adj.emplace_back();
        const int dstId = static_cast<int>( nodes.size() );
        nodes.push_back( Node{ aPadB->GetPosition(), UNDEFINED_LAYER } );
        adj.emplace_back();

        auto connectPad = [&]( int padNodeIdx, const PAD* pad )
        {
            const VECTOR2I pp   = pad->GetPosition();
            const VECTOR2I psz  = pad->GetSize( pad->IsOnLayer( F_Cu ) ? F_Cu : B_Cu );
            const double   padR = std::max( static_cast<double>( std::max( psz.x, psz.y ) ) * 0.75,
                                            250000.0 );
            const double   r2   = padR * padR;
            const LSET     pset = pad->GetLayerSet();
            for( int i = 0; i < srcId; ++i )
            {
                if( !pset[nodes[i].layer] )
                    continue;
                const double dx = static_cast<double>( nodes[i].pos.x - pp.x );
                const double dy = static_cast<double>( nodes[i].pos.y - pp.y );
                if( dx * dx + dy * dy <= r2 )
                {
                    const double dMm = pcbIUScale.IUTomm( std::hypot( dx, dy ) );
                    addEdge( padNodeIdx, i, dMm, 0.0, 0 );
                }
            }
        };

        connectPad( srcId, aPadA );
        connectPad( dstId, aPadB );

        const int           N = static_cast<int>( nodes.size() );
        std::vector<double> dist( N, std::numeric_limits<double>::infinity() );
        std::vector<double> bestViaZ( N, 0.0 );
        std::vector<int>    bestVias( N, 0 );

        using PQItem = std::pair<double, int>;
        std::priority_queue<PQItem, std::vector<PQItem>, std::greater<PQItem>> pq;
        dist[srcId] = 0.0;
        pq.push( { 0.0, srcId } );

        while( !pq.empty() )
        {
            const auto [d, u] = pq.top();
            pq.pop();
            if( d > dist[u] + 1e-9 )
                continue;
            if( u == dstId )
                break;
            for( const Edge& e : adj[u] )
            {
                const double nd = d + e.lenMm + e.viaZMm;
                if( nd < dist[e.to] - 1e-9 )
                {
                    dist[e.to]     = nd;
                    bestViaZ[e.to] = bestViaZ[u] + e.viaZMm;
                    bestVias[e.to] = bestVias[u] + e.viaInc;
                    pq.push( { nd, e.to } );
                }
            }
        }

        if( std::isfinite( dist[dstId] ) )
        {
            out.copperMm = std::max( 0.0, dist[dstId] - bestViaZ[dstId] );
            out.viaZMm   = bestViaZ[dstId];
            out.viaCount = bestVias[dstId];
            out.routed   = true;
        }
        return out;
    };

    auto sanitizeIdent = []( const std::string& s ) -> wxString
    {
        std::string out;
        for( unsigned char ch : s )
        {
            if( std::isalnum( ch ) || ch == '_' || ch == '-' )
                out.push_back( static_cast<char>( ch ) );
            else
                out.push_back( '_' );
        }
        if( out.empty() )
            out = "Item";
        return wxString::FromUTF8( out );
    };

    for( const auto& jg : root["groups"] )
    {
        if( !jg.is_object() || !jg.value( "enable_drc", true ) )
            continue;
        if( !jg.contains( "members" ) || !jg["members"].is_array() || jg["members"].empty() )
            continue;

        const std::string groupNameUtf8 = jg.value( "name", "xSignalGroup" );
        const wxString    groupName     = wxString::FromUTF8( groupNameUtf8 );
        const double      tolMm         = std::max( 0.0, jg.value( "tolerance_mm", 0.50 ) );
        const bool        includeViaZ   = jg.value( "include_via_z", true );
        const int         maxVias       = std::max( 0, jg.value( "max_vias", 0 ) );
        const int         refMemberIdx  = jg.value( "ref_index", -1 );

        bool hasCrossPassive = false;
        for( const auto& jm : jg["members"] )
        {
            if( jm.contains( "passives" ) && jm["passives"].is_array() && !jm["passives"].empty() )
            {
                hasCrossPassive = true;
                break;
            }
        }

        const wxString gIdent          = sanitizeIdent( groupNameUtf8 );
        const bool     skewHandledDru  = !hasCrossPassive
                                         && ( aDruRuleNames.count( wxS( "Lixteen_XSig_Skew_" ) + gIdent ) > 0 );
        const bool     viaHandledDru   = !hasCrossPassive
                                         && ( aDruRuleNames.count( wxS( "Lixteen_XSig_Via_" ) + gIdent ) > 0 );
        if( skewHandledDru && ( maxVias == 0 || viaHandledDru ) )
            continue;

        struct MeasuredMember
        {
            wxString         name;
            double           copperMm   = 0.0;
            double           viaZMm     = 0.0;
            double           passiveMm  = 0.0;
            int              viaCount   = 0;
            bool             routed     = false;
            const BOARD_ITEM* reportItem = nullptr;
            VECTOR2I         reportPos  = VECTOR2I( 0, 0 );
            PCB_LAYER_ID     reportLyr  = F_Cu;
        };

        std::vector<MeasuredMember> measured;
        measured.reserve( jg["members"].size() );

        for( const auto& jm : jg["members"] )
        {
            MeasuredMember mm;
            mm.name = wxString::FromUTF8( jm.value( "name", "" ) );
            const wxString srcRef = wxString::FromUTF8( jm.value( "src_ref", "" ) );
            const wxString srcPad = wxString::FromUTF8( jm.value( "src_pad", "" ) );
            const wxString dstRef = wxString::FromUTF8( jm.value( "dst_ref", "" ) );
            const wxString dstPad = wxString::FromUTF8( jm.value( "dst_pad", "" ) );

            const PAD* curPad = findPad( srcRef, srcPad );
            const PAD* endPad = findPad( dstRef, dstPad );
            if( !curPad || !endPad )
            {
                measured.push_back( std::move( mm ) );
                continue;
            }

            mm.routed     = true;
            mm.reportItem = curPad;
            mm.reportPos  = curPad->GetPosition();
            mm.reportLyr  = curPad->IsOnLayer( F_Cu ) ? F_Cu : B_Cu;

            if( jm.contains( "passives" ) && jm["passives"].is_array() )
            {
                for( const auto& jp : jm["passives"] )
                {
                    const wxString   passRef = wxString::FromUTF8( jp.get<std::string>() );
                    const FOOTPRINT* pFp     = nullptr;
                    for( const FOOTPRINT* fp : m_board->Footprints() )
                    {
                        if( fp && fp->GetReferenceAsString().IsSameAs( passRef, false ) )
                        {
                            pFp = fp;
                            break;
                        }
                    }
                    if( !pFp || pFp->Pads().size() != 2 )
                    {
                        mm.routed = false;
                        break;
                    }

                    const PAD* p0       = pFp->Pads()[0];
                    const PAD* p1       = pFp->Pads()[1];
                    const PAD* entryPad = ( p0->GetNetCode() == curPad->GetNetCode() ) ? p0 : p1;
                    const PAD* exitPad  = ( entryPad == p0 ) ? p1 : p0;

                    const HopResult seg = measureHop( curPad->GetNetCode(), curPad, entryPad, includeViaZ );
                    mm.copperMm += seg.copperMm;
                    mm.viaZMm   += seg.viaZMm;
                    mm.viaCount += seg.viaCount;
                    if( !seg.routed )
                        mm.routed = false;
                    if( seg.firstTr && mm.reportItem == curPad )
                    {
                        mm.reportItem = seg.firstTr;
                        mm.reportPos  = seg.firstTr->GetPosition();
                        mm.reportLyr  = seg.firstTr->GetLayer();
                    }

                    const VECTOR2I bodyD = exitPad->GetPosition() - entryPad->GetPosition();
                    mm.passiveMm += pcbIUScale.IUTomm( std::hypot( static_cast<double>( bodyD.x ),
                                                                   static_cast<double>( bodyD.y ) ) );
                    curPad = exitPad;
                }
            }

            if( mm.routed )
            {
                const HopResult lastSeg = measureHop( curPad->GetNetCode(), curPad, endPad, includeViaZ );
                mm.copperMm += lastSeg.copperMm;
                mm.viaZMm   += lastSeg.viaZMm;
                mm.viaCount += lastSeg.viaCount;
                if( !lastSeg.routed )
                    mm.routed = false;
                if( lastSeg.firstTr && mm.reportItem == curPad )
                {
                    mm.reportItem = lastSeg.firstTr;
                    mm.reportPos  = lastSeg.firstTr->GetPosition();
                    mm.reportLyr  = lastSeg.firstTr->GetLayer();
                }
            }

            measured.push_back( std::move( mm ) );
        }

        // Determine reference routed member
        int    refIdx      = -1;
        int    routedCount = 0;
        double longestMm   = -1.0;
        for( size_t i = 0; i < measured.size(); ++i )
        {
            if( !measured[i].routed )
                continue;
            ++routedCount;
            const double tot = measured[i].copperMm + measured[i].viaZMm + measured[i].passiveMm;
            if( tot > longestMm )
            {
                longestMm = tot;
                refIdx    = static_cast<int>( i );
            }
        }
        if( refMemberIdx >= 0 && refMemberIdx < static_cast<int>( measured.size() )
            && measured[static_cast<size_t>( refMemberIdx )].routed )
        {
            refIdx = refMemberIdx;
        }

        const double refLenMm = ( refIdx >= 0 )
                                ? ( measured[refIdx].copperMm + measured[refIdx].viaZMm
                                    + measured[refIdx].passiveMm )
                                : 0.0;
        const wxString refName = ( refIdx >= 0 ) ? measured[refIdx].name : wxString();

        // Check skew across the group
        if( !skewHandledDru && routedCount >= 2 && tolMm > 0.0001 && refIdx >= 0 )
        {
            for( size_t i = 0; i < measured.size(); ++i )
            {
                const auto& m = measured[i];
                if( static_cast<int>( i ) == refIdx || !m.routed )
                    continue;

                const double totalMm = m.copperMm + m.viaZMm + m.passiveMm;
                const double deltaMm = totalMm - refLenMm;
                if( std::abs( deltaMm ) > tolMm )
                {
                    std::shared_ptr<DRC_ITEM> drcItem = DRC_ITEM::Create( DRCE_SKEW_OUT_OF_RANGE );
                    drcItem->SetErrorDetail( wxString::Format(
                            _( "[xSignal 组 '%s'] 端到端等长超差（允许 ±%.2f mm；实测 %+.2f mm；基准 %.2f mm [%s]；本信号 %.2f mm，含过孔Z轴 %.2f mm + 串阻跨距 %.2f mm）" ),
                            groupName, tolMm, deltaMm, refLenMm, refName, totalMm, m.viaZMm, m.passiveMm ) );
                    if( m.reportItem )
                        drcItem->SetItems( m.reportItem );
                    reportViolation( drcItem, m.reportPos, m.reportLyr );
                }
            }
        }

        // Check via count ceiling across the group
        if( !viaHandledDru && maxVias > 0 )
        {
            for( const auto& m : measured )
            {
                if( !m.routed )
                    continue;
                if( m.viaCount > maxVias )
                {
                    std::shared_ptr<DRC_ITEM> drcItem = DRC_ITEM::Create( DRCE_VIA_COUNT_OUT_OF_RANGE );
                    drcItem->SetErrorMessage( wxString::Format(
                            _( "[xSignal 组 '%s'] %s 端到端过孔数超限（允许最多 %d 个；实测 %d 个）" ),
                            groupName, m.name, maxVias, m.viaCount ) );
                    if( m.reportItem )
                        drcItem->SetItems( m.reportItem );
                    reportViolation( drcItem, m.reportPos, m.reportLyr );
                }
            }
        }
    }
}


namespace detail
{
    static DRC_REGISTER_TEST_PROVIDER<DRC_TEST_PROVIDER_MATCHED_LENGTH> dummy;
}
