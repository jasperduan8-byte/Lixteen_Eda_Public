/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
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

#include <lixteen/util/length_text.h>
#include <lixteen/pcb/drc_draft_files.h>
#include <wx/file.h>
#include <dialogs/panel_setup_tuning_profiles.h>
#include <dialogs/panel_setup_tuning_profile_info.h>
#include <board_stackup_manager/panel_board_stackup.h>
#include <board_design_settings.h>
#include <footprint.h>
#include <pad.h>
#include <pcb_track.h>
#include <project.h>
#include <project/net_settings.h>
#include <tool/tool_manager.h>
#include <tools/pcb_selection_tool.h>
#include <widgets/std_bitmap_button.h>
#include <widgets/paged_dialog.h>
#include <bitmaps.h>
#include <pcb_edit_frame.h>
#include <grid_tricks.h>
#include <layer_ids.h>
#include <lixteen_theme_bridge.h>
#include <lixteen_impedance_bridge.h>
#include <lixteen/pcb/drc_rule_studio.h>
#include <lixteen/pcb/stackup_impedance.h>
#include <magic_enum.hpp>
#include <pgm_base.h>
#include <string_utils.h>
#include <nlohmann/json.hpp>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/dcbuffer.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/grid.h>
#include <wx/listbox.h>
#include <wx/panel.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace
{
static std::string WxToUtf8StdString( const wxString& aStr )
{
    const wxScopedCharBuffer u = aStr.ToUTF8();
    return ( u && u.length() > 0 ) ? std::string( u.data(), u.length() ) : std::string();
}

static bool WriteTextFileAtomicUtf8( const std::filesystem::path& aTargetPath, const std::string& aPayload )
{
    if( aTargetPath.empty() || aPayload.empty() )
        return false;

    std::error_code ec;
    if( aTargetPath.has_parent_path() )
        std::filesystem::create_directories( aTargetPath.parent_path(), ec );

    std::filesystem::path tmpPath = aTargetPath;
    tmpPath += L".tmp";

    {
        std::ofstream ofs( tmpPath, std::ios::binary | std::ios::trunc );
        if( !ofs.is_open() )
            return false;

        ofs.write( aPayload.data(), static_cast<std::streamsize>( aPayload.size() ) );
        ofs.flush();
        if( !ofs.good() )
        {
            ofs.close();
            std::filesystem::remove( tmpPath, ec );
            return false;
        }
    }

    std::filesystem::rename( tmpPath, aTargetPath, ec );
    if( ec )
    {
        ec.clear();
        if( std::filesystem::copy_file( tmpPath, aTargetPath,
                                        std::filesystem::copy_options::overwrite_existing, ec ) && !ec )
        {
            std::filesystem::remove( tmpPath, ec );
            return true;
        }
        std::filesystem::remove( tmpPath, ec );
        return false;
    }

    return true;
}

struct StackupDelayModel
{
    std::map<PCB_LAYER_ID, double> layerDelayPsPerMm;
    std::map<PCB_LAYER_ID, double> layerZMm;
    double                         defaultDelayPsPerMm = 6.3;
    double                         viaDelayPsPerMm     = 6.8;
    double                         boardThicknessMm    = 1.6;
};

static StackupDelayModel buildStackupDelayModel( BOARD* aBoard )
{
    StackupDelayModel model;
    if( !aBoard )
        return model;

    lixteen::pcb::StackupSnapshot snap;
    if( !LixteenGetLiveDialogStackup( snap ) || snap.copper_layers.empty() )
        snap = PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( aBoard );

    const int nCu = std::max( 2, aBoard->GetCopperLayerCount() );
    const auto cuStack = LSET::AllCuMask( nCu ).CuStack();

    double zAccum = 0.0;
    for( size_t i = 0; i < cuStack.size(); ++i )
    {
        const PCB_LAYER_ID lid = cuStack[i];
        model.layerZMm[lid] = zAccum;

        lixteen::pcb::ImpedanceGeometryParams gp;
        gp.copper_layer_index = static_cast<int>( i );
        gp.model              = lixteen::pcb::ImpedanceModelKind::AutoByLayer;
        gp.is_differential    = false;
        gp.width_mm           = 0.15;
        const auto res        = lixteen::pcb::AnalyzeTraceImpedance( snap, gp );
        const double psPerMm  = ( res.delay_ps_per_mm > 2.0 && res.delay_ps_per_mm < 20.0 )
                                ? res.delay_ps_per_mm
                                : ( ( i == 0 || i + 1 == cuStack.size() ) ? 5.85 : 6.75 );
        model.layerDelayPsPerMm[lid] = psPerMm;

        if( i < snap.copper_layers.size() )
            zAccum += snap.copper_layers[i].thickness_mm;
        if( i < snap.dielectrics.size() )
            zAccum += snap.dielectrics[i].thickness_mm;
    }

    model.boardThicknessMm = std::max( 0.2, zAccum > 0.05 ? zAccum : snap.TotalThicknessMm() );
    return model;
}

static bool isPowerOrGroundNetName( const wxString& aNetName )
{
    wxString u = aNetName.Upper().Trim( true ).Trim( false );
    if( u.IsEmpty() || u.StartsWith( wxS( "UNCONNECTED-" ) ) )
        return true;
    // Strip hierarchical prefix
    const int slash = u.Find( wxS( '/' ), true );
    if( slash != wxNOT_FOUND )
        u = u.Mid( slash + 1 );

    if( u == wxS( "GND" ) || u == wxS( "AGND" ) || u == wxS( "DGND" ) || u == wxS( "PGND" )
        || u == wxS( "VSS" ) || u == wxS( "VCC" ) || u == wxS( "VDD" ) || u == wxS( "VBUS" )
        || u == wxS( "VBAT" ) || u == wxS( "5V" ) || u == wxS( "3V3" ) || u == wxS( "3.3V" )
        || u == wxS( "1V8" ) || u == wxS( "1V2" ) || u == wxS( "1V5" ) || u == wxS( "0V9" )
        || u == wxS( "2V5" ) || u == wxS( "12V" ) || u == wxS( "24V" ) )
        return true;
    if( u.StartsWith( wxS( "GND" ) ) || u.StartsWith( wxS( "VSS" ) )
        || u.StartsWith( wxS( "VCC" ) ) || u.StartsWith( wxS( "VDD" ) )
        || u.StartsWith( wxS( "+3V" ) ) || u.StartsWith( wxS( "+5V" ) )
        || u.StartsWith( wxS( "+1V" ) ) || u.StartsWith( wxS( "+12V" ) ) )
        return true;
    return false;
}

static bool isTwoPinSeriesPassive( const FOOTPRINT* aFp )
{
    if( !aFp || aFp->Pads().size() != 2 )
        return false;

    const wxString ref = aFp->GetReferenceAsString().Upper();
    if( ref.IsEmpty() )
        return false;

    const bool passivePrefix = ref.StartsWith( wxS( "R" ) ) || ref.StartsWith( wxS( "C" ) )
                            || ref.StartsWith( wxS( "L" ) ) || ref.StartsWith( wxS( "FB" ) )
                            || ref.StartsWith( wxS( "B" ) ) || ref.StartsWith( wxS( "F" ) );
    if( !passivePrefix )
        return false;

    const PAD* p0 = aFp->Pads()[0];
    const PAD* p1 = aFp->Pads()[1];
    if( !p0 || !p1 )
        return false;
    if( p0->GetNetCode() <= 0 || p1->GetNetCode() <= 0 )
        return false;
    if( p0->GetNetCode() == p1->GetNetCode() )
        return false;
    if( isPowerOrGroundNetName( p0->GetNetname() ) || isPowerOrGroundNetName( p1->GetNetname() ) )
        return false;

    return true;
}

struct NetPathResult
{
    double copperLenMm = 0.0;
    double viaZLenMm   = 0.0;
    double delayPs     = 0.0;
    int    viaCount    = 0;
    bool   routed      = false;
};

// Exact shortest copper path between padA and padB on the same net (including arcs & via Z-barrel)
static NetPathResult measureCopperPathBetweenPads( BOARD* aBoard, const StackupDelayModel& aModel,
                                                   int aNetCode, const PAD* aPadA, const PAD* aPadB,
                                                   bool aIncludeViaZ )
{
    NetPathResult out;
    if( !aBoard || aNetCode <= 0 || !aPadA || !aPadB )
        return out;

    struct Node
    {
        VECTOR2I     pos;
        PCB_LAYER_ID layer;
        bool         isViaNode = false;
    };
    struct Edge
    {
        int    to;
        double lenMm;
        double viaZMm;
        double delayPs;
        int    viaInc;
    };

    std::vector<Node>              nodes;
    std::vector<std::vector<Edge>> adj;

    auto addNode = [&]( const VECTOR2I& pos, PCB_LAYER_ID layer, bool isVia = false ) -> int
    {
        // Merge very close points on the exact same layer (<= 0.06 mm)
        constexpr double kMergeIu = 60000.0; // 0.06 mm in nm
        for( size_t i = 0; i < nodes.size(); ++i )
        {
            if( nodes[i].layer == layer )
            {
                const double dx = static_cast<double>( nodes[i].pos.x - pos.x );
                const double dy = static_cast<double>( nodes[i].pos.y - pos.y );
                if( dx * dx + dy * dy <= kMergeIu * kMergeIu )
                    return static_cast<int>( i );
            }
        }
        const int idx = static_cast<int>( nodes.size() );
        nodes.push_back( Node{ pos, layer, isVia } );
        adj.emplace_back();
        return idx;
    };

    auto addEdge = [&]( int u, int v, double lenMm, double viaZMm, double delayPs, int viaInc )
    {
        if( u == v ) return;
        adj[u].push_back( Edge{ v, lenMm, viaZMm, delayPs, viaInc } );
        adj[v].push_back( Edge{ u, lenMm, viaZMm, delayPs, viaInc } );
    };

    auto layerDelay = [&]( PCB_LAYER_ID lid ) -> double
    {
        auto it = aModel.layerDelayPsPerMm.find( lid );
        return ( it != aModel.layerDelayPsPerMm.end() ) ? it->second : aModel.defaultDelayPsPerMm;
    };

    auto layerZ = [&]( PCB_LAYER_ID lid ) -> double
    {
        auto it = aModel.layerZMm.find( lid );
        return ( it != aModel.layerZMm.end() ) ? it->second : 0.0;
    };

    std::vector<const PCB_VIA*> netVias;
    for( const PCB_TRACK* tr : aBoard->Tracks() )
    {
        if( !tr || tr->GetNetCode() != aNetCode )
            continue;

        if( tr->Type() == PCB_VIA_T )
        {
            netVias.push_back( static_cast<const PCB_VIA*>( tr ) );
        }
        else
        {
            const PCB_LAYER_ID lid = tr->GetLayer();
            const int u = addNode( tr->GetStart(), lid );
            const int v = addNode( tr->GetEnd(), lid );
            const double lenMm = pcbIUScale.IUTomm( tr->GetLength() );
            addEdge( u, v, lenMm, 0.0, lenMm * layerDelay( lid ), 0 );
        }
    }

    // Connect tracks touching vias across layers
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
                    addEdge( u, v, 0.0, 0.0, 0.0, 0 );
                }
                else
                {
                    const double zSpan = std::abs( layerZ( nodes[u].layer ) - layerZ( nodes[v].layer ) );
                    const double zMm   = aIncludeViaZ ? std::max( 0.05, zSpan ) : 0.0;
                    const double zPs   = aIncludeViaZ ? ( zMm * aModel.viaDelayPsPerMm ) : 0.0;
                    addEdge( u, v, 0.0, zMm, zPs, 1 );
                }
            }
        }
    }

    // Create virtual start & goal nodes connected to any graph node inside pad A / pad B bounding area
    const int srcId = static_cast<int>( nodes.size() );
    nodes.push_back( Node{ aPadA->GetPosition(), UNDEFINED_LAYER, false } );
    adj.emplace_back();
    const int dstId = static_cast<int>( nodes.size() );
    nodes.push_back( Node{ aPadB->GetPosition(), UNDEFINED_LAYER, false } );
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
                const double distMm = pcbIUScale.IUTomm( std::hypot( dx, dy ) );
                addEdge( padNodeIdx, i, distMm, 0.0, distMm * layerDelay( nodes[i].layer ), 0 );
            }
        }
    };

    connectPad( srcId, aPadA );
    connectPad( dstId, aPadB );

    // Dijkstra shortest copper path from srcId to dstId
    const int N = static_cast<int>( nodes.size() );
    std::vector<double> dist( N, std::numeric_limits<double>::infinity() );
    std::vector<double> bestViaZ( N, 0.0 );
    std::vector<double> bestDelay( N, 0.0 );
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
                dist[e.to]      = nd;
                bestViaZ[e.to]  = bestViaZ[u] + e.viaZMm;
                bestDelay[e.to] = bestDelay[u] + e.delayPs;
                bestVias[e.to]  = bestVias[u] + e.viaInc;
                pq.push( { nd, e.to } );
            }
        }
    }

    if( std::isfinite( dist[dstId] ) )
    {
        out.copperLenMm = std::max( 0.0, dist[dstId] - bestViaZ[dstId] );
        out.viaZLenMm   = bestViaZ[dstId];
        out.delayPs     = bestDelay[dstId];
        out.viaCount    = bestVias[dstId];
        out.routed      = true;
    }
    else
    {
        // Fall back to direct pad-to-pad Manhattan estimate, flagged as unrouted
        const VECTOR2I dp = aPadB->GetPosition() - aPadA->GetPosition();
        out.copperLenMm   = pcbIUScale.IUTomm( std::hypot( static_cast<double>( dp.x ), static_cast<double>( dp.y ) ) );
        out.delayPs       = out.copperLenMm * aModel.defaultDelayPsPerMm;
        out.routed        = false;
    }

    return out;
}

static const PAD* findFootprintPad( BOARD* aBoard, const wxString& aRef, const wxString& aPadNum )
{
    if( !aBoard || aRef.IsEmpty() )
        return nullptr;
    for( const FOOTPRINT* fp : aBoard->Footprints() )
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
}
} // namespace


class PANEL_SETUP_TUNING_PROFILES::XSignalDiagramPanel : public wxPanel
{
public:
    explicit XSignalDiagramPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 460 ), FromDIP( 88 ) ) );
        Bind( wxEVT_PAINT, &XSignalDiagramPanel::onPaint, this );
    }

    void SetState( const wxString& aGroupName, double aTolMm, bool aBridgePassive,
                   bool aIncludeViaZ, bool aEnableDrc, int aMaxVias, int aMemberCount )
    {
        m_groupName     = aGroupName;
        m_tolMm         = aTolMm;
        m_bridgePassive = aBridgePassive;
        m_includeViaZ   = aIncludeViaZ;
        m_enableDrc     = aEnableDrc;
        m_maxVias       = aMaxVias;
        m_memberCount   = aMemberCount;
        Refresh( false );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize          sz = GetClientSize();
        if( sz.x <= 4 || sz.y <= 4 )
            return;

        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        dc.SetBackground( wxBrush( pal.chromeBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;

        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( gc->CreateBrush( wxBrush( pal.cardBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, sz.x - 1.0, sz.y - 1.0, FromDIP( 8 ) );

        const double W = sz.x;
        const double H = sz.y;
        const double padX = FromDIP( 14 );
        const double midY = H * 0.58;

        // Left visual area (~65% width): U1 -> Copper -> Via Z -> Series R/C -> Copper -> U2
        const double diagW = std::max( static_cast<double>( FromDIP( 340 ) ), W * 0.64 );
        const double xStart = padX;
        const double xEnd   = xStart + diagW - FromDIP( 14 );

        const wxColour copperCol = pal.dark ? wxColour( 96, 165, 250 ) : wxColour( 37, 99, 235 );
        const wxColour viaCol    = m_includeViaZ
                                   ? ( pal.dark ? wxColour( 251, 191, 36 ) : wxColour( 217, 119, 6 ) )
                                   : pal.textSecondary;
        const wxColour passCol   = m_bridgePassive
                                   ? ( pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 22, 163, 74 ) )
                                   : pal.textSecondary;
        const wxColour icFill    = pal.subBarBg;

        wxFont titleF = GetFont();
        titleF.SetPointSize( std::max( 8, titleF.GetPointSize() - 1 ) );
        titleF.SetWeight( wxFONTWEIGHT_SEMIBOLD );
        wxFont smallF = GetFont();
        smallF.SetPointSize( std::max( 8, smallF.GetPointSize() - 1 ) );

        // Header line
        gc->SetFont( titleF, pal.textPrimary );
        gc->DrawText( _( "端到端 xSignal 物理路径模型（铜线 + 过孔 Z 轴 + 串联阻容穿透）" ),
                      padX, FromDIP( 7 ) );

        // IC boxes: U1 (left) and U2 (right)
        const double icW = FromDIP( 70 );
        const double icH = FromDIP( 30 );
        const double u1X = xStart;
        const double u2X = xEnd - icW;
        const double icY = midY - icH * 0.5;

        gc->SetBrush( gc->CreateBrush( wxBrush( icFill ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.accentBlue, 1.5 ) ) );
        gc->DrawRoundedRectangle( u1X, icY, icW, icH, FromDIP( 5 ) );
        gc->DrawRoundedRectangle( u2X, icY, icW, icH, FromDIP( 5 ) );

        double tw = 0, th = 0;
        gc->SetFont( titleF, pal.textPrimary );
        const wxString u1Lbl = wxS( "U1 源端" );
        gc->GetTextExtent( u1Lbl, &tw, &th );
        gc->DrawText( u1Lbl, u1X + ( icW - tw ) * 0.5, icY + ( icH - th ) * 0.5 );

        const wxString u2Lbl = wxS( "U2 目标" );
        gc->GetTextExtent( u2Lbl, &tw, &th );
        gc->DrawText( u2Lbl, u2X + ( icW - tw ) * 0.5, icY + ( icH - th ) * 0.5 );

        // Trace coordinates
        const double segStart = u1X + icW;
        const double viaX     = segStart + ( u2X - segStart ) * 0.30;
        const double passX    = segStart + ( u2X - segStart ) * 0.65;
        const double passW    = FromDIP( 56 );
        const double passH    = FromDIP( 20 );
        const double yTop     = midY - FromDIP( 6 );
        const double yBot     = midY + FromDIP( 7 );

        // Segment 1: U1 -> Via (F.Cu)
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( copperCol, FromDIP( 2 ) ) ) );
        gc->StrokeLine( segStart, yTop, viaX, yTop );

        // Via Z barrel (vertical drop from yTop to yBot)
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( viaCol, FromDIP( 3 ) ) ) );
        gc->StrokeLine( viaX, yTop, viaX, yBot );
        gc->SetBrush( gc->CreateBrush( wxBrush( viaCol ) ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        const double vr = FromDIP( 3 );
        gc->DrawEllipse( viaX - vr, yTop - vr, vr * 2, vr * 2 );
        gc->DrawEllipse( viaX - vr, yBot - vr, vr * 2, vr * 2 );

        // Segment 2: Via -> Series Passive (In1.Cu)
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( copperCol, FromDIP( 2 ) ) ) );
        gc->StrokeLine( viaX, yBot, passX - passW * 0.5, yBot );

        // Series Passive (R / C / FB)
        gc->SetBrush( gc->CreateBrush( wxBrush( m_bridgePassive ? pal.accentBlueSoftBg : pal.subBarBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( passCol, 1.5 ) ) );
        gc->DrawRoundedRectangle( passX - passW * 0.5, yBot - passH * 0.5, passW, passH, FromDIP( 4 ) );
        gc->SetFont( smallF, passCol );
        const wxString passLbl = wxS( "R/C/FB" );
        gc->GetTextExtent( passLbl, &tw, &th );
        gc->DrawText( passLbl, passX - tw * 0.5, yBot - th * 0.5 );

        // Segment 3: Series Passive -> U2
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( copperCol, FromDIP( 2 ) ) ) );
        gc->StrokeLine( passX + passW * 0.5, yBot, u2X, yBot );

        // Captions centered cleanly above via / below passive
        gc->SetFont( smallF, viaCol );
        const wxString viaCap = m_includeViaZ ? _( "过孔 Z 轴 ✓" ) : _( "忽略 Z 轴" );
        gc->GetTextExtent( viaCap, &tw, &th );
        gc->DrawText( viaCap, viaX - tw * 0.5, yTop - th - FromDIP( 5 ) );

        gc->SetFont( smallF, passCol );
        const wxString passCap = m_bridgePassive ? _( "跨串阻穿透 ✓" ) : _( "仅单网络" );
        gc->GetTextExtent( passCap, &tw, &th );
        gc->DrawText( passCap, passX - tw * 0.5, yBot + passH * 0.5 + FromDIP( 3 ) );

        // Vertical divider + Right DRC Signoff Summary Badge
        const double divX = xEnd + FromDIP( 14 );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->StrokeLine( divX, FromDIP( 10 ), divX, H - FromDIP( 10 ) );

        const double infoX = divX + FromDIP( 12 );
        const wxColour okCol = m_enableDrc
                               ? ( pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 22, 163, 74 ) )
                               : pal.textSecondary;
        gc->SetFont( titleF, okCol );
        gc->DrawText( m_enableDrc ? _( "● 已接入实时 DRC 签核" ) : _( "○ 仅测量预览（未启用 DRC）" ),
                      infoX, FromDIP( 8 ) );

        gc->SetFont( smallF, pal.textPrimary );
        wxString grpTitle = m_groupName.IsEmpty()
                            ? _( "当前：向导默认配置" )
                            : wxString::Format( _( "活动组：%s (%d 条)" ), m_groupName, m_memberCount );
        gc->DrawText( grpTitle, infoX, FromDIP( 29 ) );

        gc->SetFont( smallF, pal.textSecondary );
        wxString viaLimit = ( m_maxVias > 0 )
                            ? wxString::Format( _( "过孔 ≤ %d" ), m_maxVias )
                            : _( "过孔不限" );
        gc->DrawText( wxString::Format( _( "等长容差：±%.2f mm · %s" ), m_tolMm, viaLimit ),
                      infoX, FromDIP( 48 ) );
        gc->DrawText( _( "支持单段规则与跨串阻端到端实测" ), infoX, FromDIP( 66 ) );
    }

    wxString m_groupName;
    double   m_tolMm         = 0.50;
    bool     m_bridgePassive = true;
    bool     m_includeViaZ   = true;
    bool     m_enableDrc     = true;
    int      m_maxVias       = 0;
    int      m_memberCount   = 0;
};


PANEL_SETUP_TUNING_PROFILES::PANEL_SETUP_TUNING_PROFILES( wxWindow* aParentWindow, PCB_EDIT_FRAME* aFrame,
                                                          BOARD* aBoard,
                                                          std::shared_ptr<TUNING_PROFILES> aTimeDomainParameters ) :
        PANEL_SETUP_TUNING_PROFILES_BASE( aParentWindow ),
        m_tuningProfileParameters( std::move( aTimeDomainParameters ) ),
        m_dlg( dynamic_cast<DIALOG_SHIM*>( aParentWindow ) ),
        m_frame( aFrame ),
        m_board( aFrame ? aFrame->GetBoard() : aBoard ),
        m_unitsProvider( std::make_unique<UNITS_PROVIDER>( pcbIUScale, m_frame->GetUserUnits() ) )
{
    Freeze();

    m_addTuningProfileButton->SetBitmap( KiBitmapBundle( BITMAPS::small_plus ) );
    m_removeTuningProfileButton->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );

    buildXSignalManagerUi();

    Thaw();
}


PANEL_SETUP_TUNING_PROFILES::~PANEL_SETUP_TUNING_PROFILES()
{
}


wxString PANEL_SETUP_TUNING_PROFILES::resolveXSignalsJsonPath() const
{
    if( m_board && !m_board->GetFileName().IsEmpty() )
    {
        wxFileName fn( m_board->GetFileName() );
        fn.SetExt( wxS( "lixteen_xsignals.json" ) );
        return fn.GetFullPath();
    }

    if( !m_frame || m_frame->Prj().IsNullProject() || m_frame->Prj().GetProjectFullName().IsEmpty() )
        return wxEmptyString;

    wxFileName fn( m_frame->Prj().GetProjectFullName() );
    fn.SetExt( wxS( "lixteen_xsignals.json" ) );
    return fn.GetFullPath();
}


void PANEL_SETUP_TUNING_PROFILES::buildXSignalManagerUi()
{
    wxSizer* rootSizer = GetSizer();
    if( !rootSizer )
        return;

    wxFont baseF  = GetFont();
    wxFont titleF = baseF;
    titleF.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    wxFont smallF = baseF;
    smallF.SetPointSize( std::max( 8, baseF.GetPointSize() - 1 ) );

    // Top view-mode switcher bar
    m_modeBar = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    wxBoxSizer* barH = new wxBoxSizer( wxHORIZONTAL );

    m_btnModeXSignal = new wxButton( m_modeBar, wxID_ANY, _( "xSignal 与等长组管理" ),
                                     wxDefaultPosition, wxSize( -1, FromDIP( 27 ) ) );
    m_btnModeXSignal->SetFont( titleF );
    m_btnModeRawProfiles = new wxButton( m_modeBar, wxID_ANY, _( "底层叠层时延参数表" ),
                                         wxDefaultPosition, wxSize( -1, FromDIP( 27 ) ) );
    m_btnModeRawProfiles->SetFont( smallF );
    m_btnAutoSyncStackup = new wxButton( m_modeBar, wxID_ANY, _( "按当前叠构自动同步时延表" ),
                                         wxDefaultPosition, wxSize( -1, FromDIP( 27 ) ) );
    m_btnAutoSyncStackup->SetFont( smallF );

    barH->Add( m_btnModeXSignal, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    barH->Add( m_btnModeRawProfiles, 0, wxALIGN_CENTER_VERTICAL );
    barH->AddStretchSpacer( 1 );
    barH->Add( m_btnAutoSyncStackup, 0, wxALIGN_CENTER_VERTICAL );
    m_modeBar->SetSizer( barH );

    // Primary AD xSignals + Allegro Match Group Container
    m_xsignalContainer = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    wxBoxSizer* xsV = new wxBoxSizer( wxVERTICAL );

    // Visual xSignal Vector Diagram Card (High-DPI 3-Theme)
    m_xsignalDiagram = new XSignalDiagramPanel( m_xsignalContainer );
    xsV->Add( m_xsignalDiagram, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    // Wizard Card
    wxPanel* wizardCard = new wxPanel( m_xsignalContainer, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    wizardCard->SetName( wxS( "LixteenMacCard" ) );
    wxBoxSizer* wizV = new wxBoxSizer( wxVERTICAL );

    wxStaticText* wizTitle = new wxStaticText(
            wizardCard, wxID_ANY,
            _( "端到端 xSignal 向导（自动穿透串联电阻/电容/磁珠，计入过孔 Z 轴并同步接入 DRC 签核）" ) );
    wizTitle->SetFont( titleF );
    wizV->Add( wizTitle, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    wxPanel* wizRule = new wxPanel( wizardCard, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    wizRule->SetName( wxS( "LixteenHairline" ) );
    wizV->Add( wizRule, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 8 ) );

    // Row 1: Pin-to-Pin Source IC -> Target IC
    wxBoxSizer* r1 = new wxBoxSizer( wxHORIZONTAL );
    r1->Add( new wxStaticText( wizardCard, wxID_ANY, _( "源器件：" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_srcIcChoice = new wxChoice( wizardCard, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 142 ), -1 ) );
    m_srcIcChoice->SetFont( smallF );
    r1->Add( m_srcIcChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    r1->Add( new wxStaticText( wizardCard, wxID_ANY, _( "→ 目标器件：" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_dstIcChoice = new wxChoice( wizardCard, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 142 ), -1 ) );
    m_dstIcChoice->SetFont( smallF );
    r1->Add( m_dstIcChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    r1->Add( new wxStaticText( wizardCard, wxID_ANY, _( "组名：" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_groupNameCtrl = new wxTextCtrl( wizardCard, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize( FromDIP( 96 ), FromDIP( 24 ) ) );
    m_groupNameCtrl->SetHint( _( "如 DDR_DQ" ) );
    m_groupNameCtrl->SetFont( smallF );
    r1->Add( m_groupNameCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxButton* btnWizardRun = new wxButton( wizardCard, wxID_ANY, _( "+ 自动识别 xSignal 建组" ),
                                           wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    btnWizardRun->SetFont( titleF );
    btnWizardRun->SetName( wxS( "LixteenPrimaryBtn" ) );
    r1->Add( btnWizardRun, 0, wxALIGN_CENTER_VERTICAL );
    wizV->Add( r1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 7 ) );

    // Row 2: Or by NetClass + Series Passive & Via Z options
    wxBoxSizer* r2 = new wxBoxSizer( wxHORIZONTAL );
    r2->Add( new wxStaticText( wizardCard, wxID_ANY, _( "或按网络类：" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_ncGroupChoice = new wxChoice( wizardCard, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 120 ), -1 ) );
    m_ncGroupChoice->SetFont( smallF );
    r2->Add( m_ncGroupChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    wxButton* btnNcGroup = new wxButton( wizardCard, wxID_ANY, _( "按网络类建组" ),
                                         wxDefaultPosition, wxSize( -1, FromDIP( 25 ) ) );
    btnNcGroup->SetFont( smallF );
    r2->Add( btnNcGroup, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_cbBridgePassives = new wxCheckBox( wizardCard, wxID_ANY, _( "跨串联阻容/磁珠" ) );
    m_cbBridgePassives->SetValue( true );
    m_cbBridgePassives->SetFont( smallF );
    r2->Add( m_cbBridgePassives, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_cbIncludeViaZ = new wxCheckBox( wizardCard, wxID_ANY, _( "计入过孔 Z 轴" ) );
    m_cbIncludeViaZ->SetValue( true );
    m_cbIncludeViaZ->SetFont( smallF );
    r2->Add( m_cbIncludeViaZ, 0, wxALIGN_CENTER_VERTICAL );
    wizV->Add( r2, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );

    // Row 3: Tolerance + Max Vias + DRC Signoff Sync
    wxBoxSizer* r3 = new wxBoxSizer( wxHORIZONTAL );
    r3->Add( new wxStaticText( wizardCard, wxID_ANY, _( "等长容差 ±" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 3 ) );
    m_tolMmCtrl = new wxTextCtrl( wizardCard, wxID_ANY, wxS( "0.50" ), wxDefaultPosition, wxSize( FromDIP( 52 ), FromDIP( 24 ) ) );
    m_tolMmCtrl->SetFont( smallF );
    r3->Add( m_tolMmCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 3 ) );
    r3->Add( new wxStaticText( wizardCard, wxID_ANY, wxS( "mm" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    r3->Add( new wxStaticText( wizardCard, wxID_ANY, _( "过孔上限：" ) ), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 3 ) );
    m_maxViasCtrl = new wxTextCtrl( wizardCard, wxID_ANY, wxS( "0" ), wxDefaultPosition, wxSize( FromDIP( 42 ), FromDIP( 24 ) ) );
    m_maxViasCtrl->SetHint( wxS( "0" ) );
    m_maxViasCtrl->SetFont( smallF );
    r3->Add( m_maxViasCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    wxStaticText* viaHint = new wxStaticText( wizardCard, wxID_ANY, _( "(0=不限)" ) );
    viaHint->SetName( wxS( "LixteenMacMuted" ) );
    viaHint->SetFont( smallF );
    r3->Add( viaHint, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_cbEnableDrc = new wxCheckBox( wizardCard, wxID_ANY, _( "接入 DRC 签核（运行 DRC 时自动校验跨串阻等长与过孔上限）" ) );
    m_cbEnableDrc->SetValue( true );
    m_cbEnableDrc->SetFont( smallF );
    r3->Add( m_cbEnableDrc, 0, wxALIGN_CENTER_VERTICAL );

    wizV->Add( r3, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 7 ) );
    wizardCard->SetSizer( wizV );
    xsV->Add( wizardCard, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    // Main Match Group split: Left list of groups, Right live xSignal measurement table
    wxBoxSizer* splitH = new wxBoxSizer( wxHORIZONTAL );

    wxBoxSizer* leftV = new wxBoxSizer( wxVERTICAL );
    wxStaticText* gLbl = new wxStaticText( m_xsignalContainer, wxID_ANY, _( "等长组 (Match Groups)" ) );
    gLbl->SetFont( titleF );
    leftV->Add( gLbl, 0, wxBOTTOM, FromDIP( 4 ) );

    m_groupsListBox = new wxListBox( m_xsignalContainer, wxID_ANY, wxDefaultPosition,
                                     wxSize( FromDIP( 168 ), -1 ) );
    m_groupsListBox->SetFont( smallF );
    leftV->Add( m_groupsListBox, 1, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    wxBoxSizer* gBtns = new wxBoxSizer( wxHORIZONTAL );
    wxButton* btnRefresh = new wxButton( m_xsignalContainer, wxID_ANY, _( "刷新测量" ),
                                         wxDefaultPosition, wxSize( -1, FromDIP( 25 ) ) );
    wxButton* btnDelGrp  = new wxButton( m_xsignalContainer, wxID_ANY, _( "删除组" ),
                                         wxDefaultPosition, wxSize( -1, FromDIP( 25 ) ) );
    btnRefresh->SetFont( smallF );
    btnDelGrp->SetFont( smallF );
    gBtns->Add( btnRefresh, 1, wxEXPAND | wxRIGHT, FromDIP( 4 ) );
    gBtns->Add( btnDelGrp, 1, wxEXPAND );
    leftV->Add( gBtns, 0, wxEXPAND );

    splitH->Add( leftV, 0, wxEXPAND | wxRIGHT, FromDIP( 8 ) );

    // Right side: xSignal members table + actions
    wxBoxSizer* rightV = new wxBoxSizer( wxVERTICAL );
    m_membersGrid = new wxGrid( m_xsignalContainer, wxID_ANY, wxDefaultPosition, wxDefaultSize );
    m_membersGrid->CreateGrid( 0, 7 );
    m_membersGrid->SetRowLabelSize( 0 );
    m_membersGrid->SetColLabelSize( FromDIP( 25 ) );
    m_membersGrid->SetDefaultRowSize( FromDIP( 24 ), true );
    m_membersGrid->EnableEditing( false );
    m_membersGrid->SetSelectionMode( wxGrid::wxGridSelectRows );
    m_membersGrid->SetFont( smallF );
    m_membersGrid->SetLabelFont( smallF );

    m_membersGrid->SetColLabelValue( 0, _( "xSignal / 信号" ) );
    m_membersGrid->SetColLabelValue( 1, _( "拓扑路径 (跨串阻网络链)" ) );
    m_membersGrid->SetColLabelValue( 2, _( "过孔" ) );
    m_membersGrid->SetColLabelValue( 3, _( "总长 (mm / mil)" ) );
    m_membersGrid->SetColLabelValue( 4, _( "实时时延" ) );
    m_membersGrid->SetColLabelValue( 5, _( "相对偏差 (ΔL / Δt)" ) );
    m_membersGrid->SetColLabelValue( 6, _( "等长状态" ) );

    m_membersGrid->SetColSize( 0, FromDIP( 120 ) );
    m_membersGrid->SetColSize( 1, FromDIP( 162 ) );
    m_membersGrid->SetColSize( 2, FromDIP( 42 ) );
    m_membersGrid->SetColSize( 3, FromDIP( 148 ) );
    m_membersGrid->SetColSize( 4, FromDIP( 68 ) );
    m_membersGrid->SetColSize( 5, FromDIP( 146 ) );
    m_membersGrid->SetColSize( 6, FromDIP( 114 ) );

    rightV->Add( m_membersGrid, 1, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    wxBoxSizer* footH = new wxBoxSizer( wxHORIZONTAL );
    wxButton* btnSetRef = new wxButton( m_xsignalContainer, wxID_ANY, _( "设为等长基准" ),
                                        wxDefaultPosition, wxSize( -1, FromDIP( 25 ) ) );
    wxButton* btnHighlt = new wxButton( m_xsignalContainer, wxID_ANY, _( "高亮选中 xSignal 路径" ),
                                        wxDefaultPosition, wxSize( -1, FromDIP( 25 ) ) );
    btnSetRef->SetFont( smallF );
    btnHighlt->SetFont( smallF );
    m_groupSummaryLbl = new wxStaticText( m_xsignalContainer, wxID_ANY,
                                          _( "选择上方源器件与目标器件，或按网络类一键建立端到端等长组" ) );
    m_groupSummaryLbl->SetName( wxS( "LixteenMacMuted" ) );
    m_groupSummaryLbl->SetFont( smallF );

    footH->Add( btnSetRef, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    footH->Add( btnHighlt, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );
    footH->Add( m_groupSummaryLbl, 1, wxALIGN_CENTER_VERTICAL );
    rightV->Add( footH, 0, wxEXPAND );

    splitH->Add( rightV, 1, wxEXPAND );
    xsV->Add( splitH, 1, wxEXPAND );
    m_xsignalContainer->SetSizer( xsV );

    // Replace wxFormBuilder's wxFlexGridSizer (whose AddGrowableRow(0) stretches row 0 when inserted!)
    // with a clean vertical wxBoxSizer so m_modeBar stays flush at top and content fills 100% height.
    wxSizer* rawBtnsSizer = nullptr;
    if( rootSizer->GetItemCount() >= 2 )
        rawBtnsSizer = rootSizer->GetItem( 1 )->GetSizer();
    rootSizer->Detach( m_tuningProfiles );
    if( rawBtnsSizer )
        rootSizer->Detach( rawBtnsSizer );

    wxBoxSizer* newRoot = new wxBoxSizer( wxVERTICAL );
    newRoot->Add( m_modeBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );
    newRoot->Add( m_xsignalContainer, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );
    newRoot->Add( m_tuningProfiles, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );
    if( rawBtnsSizer )
        newRoot->Add( rawBtnsSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );
    SetSizer( newRoot, true );

    // Events
    m_btnModeXSignal->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { switchViewMode( true ); } );
    m_btnModeRawProfiles->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { switchViewMode( false ); } );
    m_btnAutoSyncStackup->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { autoSyncStackupDelayProfile(); } );
    btnWizardRun->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { createGroupFromPinToPinWizard(); } );
    btnNcGroup->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { createGroupFromNetclass(); } );
    m_groupsListBox->Bind( wxEVT_LISTBOX, [this]( wxCommandEvent& ) { refreshActiveGroupGrid(); } );
    btnRefresh->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        for( auto& g : m_matchGroups )
            recomputeGroupMetrics( g );
        refreshGroupsListUi();
        refreshActiveGroupGrid();
    } );
    btnDelGrp->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        const int sel = m_groupsListBox->GetSelection();
        if( sel >= 0 && sel < static_cast<int>( m_matchGroups.size() ) )
        {
            m_matchGroups.erase( m_matchGroups.begin() + sel );
            saveXSignalGroupsToDisk();
            syncXSignalsToCustomDru();
            refreshGroupsListUi();
            refreshActiveGroupGrid();
        }
    } );
    btnSetRef->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        const int gIdx = m_groupsListBox->GetSelection();
        const int mIdx = m_membersGrid->GetGridCursorRow();
        if( gIdx >= 0 && gIdx < static_cast<int>( m_matchGroups.size() )
            && mIdx >= 0 && mIdx < static_cast<int>( m_matchGroups[gIdx].members.size() ) )
        {
            m_matchGroups[gIdx].refMemberIdx = mIdx;
            saveXSignalGroupsToDisk();
            refreshActiveGroupGrid();
        }
    } );
    btnHighlt->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { highlightSelectedXSignalOnBoard(); } );

    auto syncLiveOptionsToSelectedGroup = [this]()
    {
        const int gIdx = m_groupsListBox ? m_groupsListBox->GetSelection() : wxNOT_FOUND;
        double tolMm = 0.50;
        if( m_tolMmCtrl )
            m_tolMmCtrl->GetValue().ToCDouble( &tolMm );
        tolMm = std::clamp( tolMm, 0.01, 50.0 );
        long maxVias = 0;
        if( m_maxViasCtrl )
            m_maxViasCtrl->GetValue().ToLong( &maxVias );
        maxVias = std::clamp<long>( maxVias, 0, 64 );

        if( gIdx >= 0 && gIdx < static_cast<int>( m_matchGroups.size() ) )
        {
            XSignalMatchGroup& grp = m_matchGroups[static_cast<size_t>( gIdx )];
            grp.toleranceMm   = tolMm;
            grp.bridgePassive = m_cbBridgePassives && m_cbBridgePassives->GetValue();
            grp.includeViaZ   = m_cbIncludeViaZ && m_cbIncludeViaZ->GetValue();
            grp.enableDrc     = m_cbEnableDrc && m_cbEnableDrc->GetValue();
            grp.maxVias       = static_cast<int>( maxVias );
            recomputeGroupMetrics( grp );
            saveXSignalGroupsToDisk();
            syncXSignalsToCustomDru();
            refreshGroupsListUi();
            refreshActiveGroupGrid();
        }
        else if( m_xsignalDiagram )
        {
            m_xsignalDiagram->SetState( wxEmptyString, tolMm,
                                        m_cbBridgePassives && m_cbBridgePassives->GetValue(),
                                        m_cbIncludeViaZ && m_cbIncludeViaZ->GetValue(),
                                        m_cbEnableDrc && m_cbEnableDrc->GetValue(),
                                        static_cast<int>( maxVias ), 0 );
        }
    };

    m_cbEnableDrc->Bind( wxEVT_CHECKBOX, [syncLiveOptionsToSelectedGroup]( wxCommandEvent& ) { syncLiveOptionsToSelectedGroup(); } );
    m_cbBridgePassives->Bind( wxEVT_CHECKBOX, [syncLiveOptionsToSelectedGroup]( wxCommandEvent& ) { syncLiveOptionsToSelectedGroup(); } );
    m_cbIncludeViaZ->Bind( wxEVT_CHECKBOX, [syncLiveOptionsToSelectedGroup]( wxCommandEvent& ) { syncLiveOptionsToSelectedGroup(); } );

    populateWizardChoices();
    switchViewMode( true );
}


void PANEL_SETUP_TUNING_PROFILES::switchViewMode( bool aShowXSignalMgr )
{
    m_showingXSignalView = aShowXSignalMgr;

    if( m_xsignalContainer )
        m_xsignalContainer->Show( aShowXSignalMgr );
    if( m_tuningProfiles )
        m_tuningProfiles->Show( !aShowXSignalMgr );
    if( m_addTuningProfileButton )
        m_addTuningProfileButton->Show( !aShowXSignalMgr );
    if( m_removeTuningProfileButton )
        m_removeTuningProfileButton->Show( !aShowXSignalMgr );

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    if( m_btnModeXSignal )
    {
        m_btnModeXSignal->SetName( aShowXSignalMgr ? wxS( "LixteenPrimaryBtn" ) : wxEmptyString );
        m_btnModeXSignal->SetBackgroundColour( aShowXSignalMgr ? pal.accentBlue : pal.btnCapsuleBg );
        m_btnModeXSignal->SetForegroundColour( aShowXSignalMgr ? *wxWHITE : pal.textPrimary );
        LixteenSyncMswControlSubtree( m_btnModeXSignal );
        m_btnModeXSignal->Refresh( false );
    }
    if( m_btnModeRawProfiles )
    {
        m_btnModeRawProfiles->SetName( !aShowXSignalMgr ? wxS( "LixteenPrimaryBtn" ) : wxEmptyString );
        m_btnModeRawProfiles->SetBackgroundColour( !aShowXSignalMgr ? pal.accentBlue : pal.btnCapsuleBg );
        m_btnModeRawProfiles->SetForegroundColour( !aShowXSignalMgr ? *wxWHITE : pal.textPrimary );
        LixteenSyncMswControlSubtree( m_btnModeRawProfiles );
        m_btnModeRawProfiles->Refresh( false );
    }
    Layout();
}


void PANEL_SETUP_TUNING_PROFILES::populateWizardChoices()
{
    if( !m_board || !m_srcIcChoice || !m_dstIcChoice || !m_ncGroupChoice )
        return;

    struct IcInfo { wxString ref; wxString val; int pads; };
    std::vector<IcInfo> ics;
    for( const FOOTPRINT* fp : m_board->Footprints() )
    {
        if( !fp ) continue;
        const int nPads = static_cast<int>( fp->Pads().size() );
        if( nPads < 3 ) continue; // Skip 2-pin passives as endpoints
        ics.push_back( IcInfo{ fp->GetReferenceAsString(), fp->GetValueAsString(), nPads } );
    }
    std::sort( ics.begin(), ics.end(), []( const IcInfo& a, const IcInfo& b )
    {
        if( a.pads != b.pads ) return a.pads > b.pads;
        return StrNumCmp( a.ref, b.ref ) < 0;
    } );

    m_srcIcChoice->Clear();
    m_dstIcChoice->Clear();
    m_icRefOrder.clear();
    for( const auto& ic : ics )
    {
        m_icRefOrder.push_back( ic.ref );
        wxString lbl = wxString::Format( wxS( "%s (%d pin · %s)" ), ic.ref, ic.pads, ic.val.Left( 14 ) );
        m_srcIcChoice->Append( lbl );
        m_dstIcChoice->Append( lbl );
    }
    if( m_srcIcChoice->GetCount() > 0 ) m_srcIcChoice->SetSelection( 0 );
    if( m_dstIcChoice->GetCount() > 1 ) m_dstIcChoice->SetSelection( 1 );
    else if( m_dstIcChoice->GetCount() == 1 ) m_dstIcChoice->SetSelection( 0 );

    m_ncGroupChoice->Clear();
    m_ncGroupChoice->Append( NETCLASS::Default );
    const auto& ncs = m_board->GetDesignSettings().m_NetSettings->GetNetclasses();
    for( const auto& [name, nc] : ncs )
    {
        if( !name.IsEmpty() && name != NETCLASS::Default )
            m_ncGroupChoice->Append( name );
    }
    if( m_ncGroupChoice->GetCount() > 0 )
        m_ncGroupChoice->SetSelection( 0 );
}


void PANEL_SETUP_TUNING_PROFILES::createGroupFromPinToPinWizard()
{
    if( !m_board || !m_srcIcChoice || !m_dstIcChoice )
        return;

    const int sIdx = m_srcIcChoice->GetSelection();
    const int dIdx = m_dstIcChoice->GetSelection();
    if( sIdx < 0 || sIdx >= static_cast<int>( m_icRefOrder.size() )
        || dIdx < 0 || dIdx >= static_cast<int>( m_icRefOrder.size() )
        || sIdx == dIdx )
    {
        if( m_groupSummaryLbl )
            m_groupSummaryLbl->SetLabel( _( "请选择两个不同的多引脚器件作为源端和目标端" ) );
        return;
    }

    const wxString srcRef = m_icRefOrder[static_cast<size_t>( sIdx )];
    const wxString dstRef = m_icRefOrder[static_cast<size_t>( dIdx )];
    const bool bridgePassives = m_cbBridgePassives && m_cbBridgePassives->GetValue();
    const bool includeViaZ    = m_cbIncludeViaZ && m_cbIncludeViaZ->GetValue();

    double tolMm = 0.50;
    if( m_tolMmCtrl )
        m_tolMmCtrl->GetValue().ToCDouble( &tolMm );
    tolMm = std::clamp( tolMm, 0.01, 50.0 );

    // Index pads by netCode and identify 2-pin series passives
    std::unordered_map<int, std::vector<const PAD*>> netToPads;
    std::unordered_map<const PAD*, const FOOTPRINT*> padToFp;
    std::unordered_map<const FOOTPRINT*, std::pair<const PAD*, const PAD*>> seriesPassives;
    const FOOTPRINT* srcFp = nullptr;
    const FOOTPRINT* dstFp = nullptr;

    for( const FOOTPRINT* fp : m_board->Footprints() )
    {
        if( !fp ) continue;
        if( fp->GetReferenceAsString().IsSameAs( srcRef, false ) ) srcFp = fp;
        if( fp->GetReferenceAsString().IsSameAs( dstRef, false ) ) dstFp = fp;
        if( bridgePassives && isTwoPinSeriesPassive( fp ) )
            seriesPassives[fp] = { fp->Pads()[0], fp->Pads()[1] };

        for( const PAD* p : fp->Pads() )
        {
            if( p && p->GetNetCode() > 0 )
            {
                netToPads[p->GetNetCode()].push_back( p );
                padToFp[p] = fp;
            }
        }
    }

    if( !srcFp || !dstFp )
        return;

    XSignalMatchGroup grp;
    wxString gName = m_groupNameCtrl ? m_groupNameCtrl->GetValue().Trim( true ).Trim( false ) : wxString();
    grp.groupName     = gName.IsEmpty() ? ( srcRef + wxS( "→" ) + dstRef ) : gName;
    grp.toleranceMm   = tolMm;
    grp.bridgePassive = bridgePassives;
    grp.includeViaZ   = includeViaZ;
    grp.enableDrc     = m_cbEnableDrc ? m_cbEnableDrc->GetValue() : true;
    long maxViasVal   = 0;
    if( m_maxViasCtrl )
        m_maxViasCtrl->GetValue().ToLong( &maxViasVal );
    grp.maxVias       = static_cast<int>( std::clamp<long>( maxViasVal, 0, 64 ) );

    std::set<wxString> seenPairs;

    // BFS from every signal pad of srcFp to any pad of dstFp (up to 2 series passives)
    for( const PAD* sPad : srcFp->Pads() )
    {
        if( !sPad || sPad->GetNetCode() <= 0 )
            continue;
        if( isPowerOrGroundNetName( sPad->GetNetname() ) )
            continue;
        if( netToPads[sPad->GetNetCode()].size() > 20 )
            continue;

        struct BfsState
        {
            int                   netCode;
            std::vector<wxString> passives;
            std::vector<wxString> nets;
        };

        std::queue<BfsState> q;
        std::unordered_set<int> visitedNets;
        visitedNets.insert( sPad->GetNetCode() );
        q.push( BfsState{ sPad->GetNetCode(), {}, { sPad->GetNetname() } } );

        bool foundForSrcPad = false;
        while( !q.empty() && !foundForSrcPad )
        {
            BfsState cur = std::move( q.front() );
            q.pop();

            const auto& padsOnNet = netToPads[cur.netCode];
            // Check if dstFp is directly connected to cur.netCode
            for( const PAD* p : padsOnNet )
            {
                if( padToFp[p] == dstFp )
                {
                    const wxString key = sPad->GetNumber() + wxS( ":" ) + p->GetNumber();
                    if( seenPairs.insert( key ).second )
                    {
                        XSignalMember m;
                        m.srcRef         = srcRef;
                        m.srcPad         = sPad->GetNumber();
                        m.dstRef         = dstRef;
                        m.dstPad         = p->GetNumber();
                        m.seriesPassives = cur.passives;
                        m.netChain       = cur.nets;
                        m.name           = cur.nets.empty()
                                           ? ( srcRef + wxS( "." ) + m.srcPad + wxS( "→" ) + dstRef + wxS( "." ) + m.dstPad )
                                           : ( cur.nets.front() + wxS( " (" ) + m.srcPad + wxS( "→" ) + m.dstPad + wxS( ")" ) );
                        grp.members.push_back( std::move( m ) );
                    }
                    foundForSrcPad = true;
                    break;
                }
            }
            if( foundForSrcPad || cur.passives.size() >= 2 )
                continue;

            // Traverse across 2-pin series passives (R/C/L/FB) whose net changes across the component
            if( bridgePassives )
            {
                for( const PAD* p : padsOnNet )
                {
                    const FOOTPRINT* pFp = padToFp[p];
                    auto itSp = seriesPassives.find( pFp );
                    if( itSp == seriesPassives.end() )
                        continue;

                    const PAD* otherPad = ( itSp->second.first == p ) ? itSp->second.second : itSp->second.first;
                    const int  nextNet  = otherPad ? otherPad->GetNetCode() : 0;
                    if( nextNet <= 0 || visitedNets.count( nextNet ) > 0 )
                        continue;
                    if( netToPads[nextNet].size() > 20 )
                        continue;

                    visitedNets.insert( nextNet );
                    BfsState nxt;
                    nxt.netCode  = nextNet;
                    nxt.passives = cur.passives;
                    nxt.passives.push_back( pFp->GetReferenceAsString() );
                    nxt.nets     = cur.nets;
                    nxt.nets.push_back( otherPad->GetNetname() );
                    q.push( std::move( nxt ) );
                }
            }
        }
    }

    if( grp.members.empty() )
    {
        if( m_groupSummaryLbl )
            m_groupSummaryLbl->SetLabel( wxString::Format(
                    _( "未在 %s 与 %s 之间检测到信号直连或串阻/电容通路，请确认两个器件存在信号连接" ),
                    srcRef, dstRef ) );
        return;
    }

    recomputeGroupMetrics( grp );
    m_matchGroups.push_back( std::move( grp ) );
    saveXSignalGroupsToDisk();
    syncXSignalsToCustomDru();
    refreshGroupsListUi();
    if( m_groupsListBox && m_groupsListBox->GetCount() > 0 )
        m_groupsListBox->SetSelection( static_cast<int>( m_groupsListBox->GetCount() ) - 1 );
    refreshActiveGroupGrid();
}


void PANEL_SETUP_TUNING_PROFILES::createGroupFromNetclass()
{
    if( !m_board || !m_ncGroupChoice || m_ncGroupChoice->GetSelection() == wxNOT_FOUND )
        return;

    const wxString ncName = m_ncGroupChoice->GetStringSelection();
    double tolMm = 0.50;
    if( m_tolMmCtrl )
        m_tolMmCtrl->GetValue().ToCDouble( &tolMm );
    tolMm = std::clamp( tolMm, 0.01, 50.0 );

    const bool includeViaZ = m_cbIncludeViaZ && m_cbIncludeViaZ->GetValue();

    // Collect pads per net belonging to this netclass
    std::map<int, std::vector<const PAD*>> netPads;
    for( const FOOTPRINT* fp : m_board->Footprints() )
    {
        if( !fp ) continue;
        for( const PAD* p : fp->Pads() )
        {
            if( !p || p->GetNetCode() <= 0 ) continue;
            NETINFO_ITEM* ni = p->GetNet();
            if( !ni || !ni->GetNetClass() ) continue;
            if( ni->GetNetClass()->GetName().IsSameAs( ncName, false ) )
                netPads[p->GetNetCode()].push_back( p );
        }
    }

    XSignalMatchGroup grp;
    wxString gName = m_groupNameCtrl ? m_groupNameCtrl->GetValue().Trim( true ).Trim( false ) : wxString();
    grp.groupName     = gName.IsEmpty() ? ( _( "网络类: " ) + ncName ) : gName;
    grp.toleranceMm   = tolMm;
    grp.bridgePassive = m_cbBridgePassives && m_cbBridgePassives->GetValue();
    grp.includeViaZ   = includeViaZ;
    grp.enableDrc     = m_cbEnableDrc ? m_cbEnableDrc->GetValue() : true;
    long maxViasVal   = 0;
    if( m_maxViasCtrl )
        m_maxViasCtrl->GetValue().ToLong( &maxViasVal );
    grp.maxVias       = static_cast<int>( std::clamp<long>( maxViasVal, 0, 64 ) );

    // Filter out power/GND rails when signal nets exist in the netclass
    bool hasSignalNet = false;
    for( const auto& [netCode, pads] : netPads )
    {
        if( pads.size() >= 2 && !isPowerOrGroundNetName( pads[0]->GetNetname() ) )
        {
            hasSignalNet = true;
            break;
        }
    }

    for( const auto& [netCode, pads] : netPads )
    {
        if( pads.size() < 2 ) continue;
        if( hasSignalNet && isPowerOrGroundNetName( pads[0]->GetNetname() ) )
            continue;
        // Pick the two pads farthest apart (typical driver -> receiver endpoints)
        const PAD* bestA = pads[0];
        const PAD* bestB = pads[1];
        double bestDist2 = -1.0;
        for( size_t i = 0; i < pads.size(); ++i )
        {
            for( size_t j = i + 1; j < pads.size(); ++j )
            {
                const VECTOR2I d = pads[i]->GetPosition() - pads[j]->GetPosition();
                const double d2  = static_cast<double>( d.x ) * d.x + static_cast<double>( d.y ) * d.y;
                if( d2 > bestDist2 )
                {
                    bestDist2 = d2;
                    bestA     = pads[i];
                    bestB     = pads[j];
                }
            }
        }

        XSignalMember m;
        m.name     = bestA->GetNetname();
        m.srcRef   = bestA->GetParentFootprint() ? bestA->GetParentFootprint()->GetReferenceAsString() : wxString();
        m.srcPad   = bestA->GetNumber();
        m.dstRef   = bestB->GetParentFootprint() ? bestB->GetParentFootprint()->GetReferenceAsString() : wxString();
        m.dstPad   = bestB->GetNumber();
        m.netChain = { bestA->GetNetname() };
        grp.members.push_back( std::move( m ) );
    }

    if( grp.members.empty() )
    {
        if( m_groupSummaryLbl )
            m_groupSummaryLbl->SetLabel( wxString::Format( _( "网络类 [%s] 下未检测到包含 >=2 个焊盘的信号网络" ), ncName ) );
        return;
    }

    recomputeGroupMetrics( grp );
    m_matchGroups.push_back( std::move( grp ) );
    saveXSignalGroupsToDisk();
    syncXSignalsToCustomDru();
    refreshGroupsListUi();
    if( m_groupsListBox && m_groupsListBox->GetCount() > 0 )
        m_groupsListBox->SetSelection( static_cast<int>( m_groupsListBox->GetCount() ) - 1 );
    refreshActiveGroupGrid();
}


void PANEL_SETUP_TUNING_PROFILES::recomputeGroupMetrics( XSignalMatchGroup& aGroup )
{
    if( !m_board )
        return;

    const StackupDelayModel model = buildStackupDelayModel( m_board );

    for( XSignalMember& m : aGroup.members )
    {
        m.copperLenMm  = 0.0;
        m.viaZLenMm    = 0.0;
        m.passiveLenMm = 0.0;
        m.totalDelayPs = 0.0;
        m.viaCount     = 0;
        m.fullyRouted  = true;

        const PAD* curPad = findFootprintPad( m_board, m.srcRef, m.srcPad );
        const PAD* dstPad = findFootprintPad( m_board, m.dstRef, m.dstPad );
        if( !curPad || !dstPad )
        {
            m.fullyRouted = false;
            continue;
        }

        // Walk each hop across series passives (if any) to dstPad
        for( const wxString& passRef : m.seriesPassives )
        {
            const FOOTPRINT* pFp = nullptr;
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
                m.fullyRouted = false;
                break;
            }

            const PAD* p0 = pFp->Pads()[0];
            const PAD* p1 = pFp->Pads()[1];
            const PAD* entryPad = ( p0->GetNetCode() == curPad->GetNetCode() ) ? p0 : p1;
            const PAD* exitPad  = ( entryPad == p0 ) ? p1 : p0;

            const NetPathResult seg = measureCopperPathBetweenPads(
                    m_board, model, curPad->GetNetCode(), curPad, entryPad, aGroup.includeViaZ );
            m.copperLenMm  += seg.copperLenMm;
            m.viaZLenMm    += seg.viaZLenMm;
            m.totalDelayPs += seg.delayPs;
            m.viaCount     += seg.viaCount;
            if( !seg.routed ) m.fullyRouted = false;

            // Add passive body pad-to-pad span
            const VECTOR2I bodyD = exitPad->GetPosition() - entryPad->GetPosition();
            const double   bodyMm = pcbIUScale.IUTomm( std::hypot( static_cast<double>( bodyD.x ),
                                                                   static_cast<double>( bodyD.y ) ) );
            m.passiveLenMm += bodyMm;
            m.totalDelayPs += bodyMm * 5.0; // passive ceramic/film propagation estimate
            curPad = exitPad;
        }

        const NetPathResult lastSeg = measureCopperPathBetweenPads(
                m_board, model, curPad->GetNetCode(), curPad, dstPad, aGroup.includeViaZ );
        m.copperLenMm  += lastSeg.copperLenMm;
        m.viaZLenMm    += lastSeg.viaZLenMm;
        m.totalDelayPs += lastSeg.delayPs;
        m.viaCount     += lastSeg.viaCount;
        if( !lastSeg.routed ) m.fullyRouted = false;
    }
}


void PANEL_SETUP_TUNING_PROFILES::refreshGroupsListUi()
{
    if( !m_groupsListBox )
        return;

    const int prevSel = m_groupsListBox->GetSelection();
    m_groupsListBox->Clear();
    for( const auto& g : m_matchGroups )
    {
        m_groupsListBox->Append( wxString::Format( wxS( "%s%s (%zu条 · ±%.2fmm)" ),
                                                   g.enableDrc ? wxS( "[DRC] " ) : wxS( "" ),
                                                   g.groupName, g.members.size(), g.toleranceMm ) );
    }
    if( m_groupsListBox->GetCount() > 0 )
        m_groupsListBox->SetSelection( std::clamp( prevSel == wxNOT_FOUND ? 0 : prevSel, 0,
                                                   static_cast<int>( m_groupsListBox->GetCount() ) - 1 ) );
}


void PANEL_SETUP_TUNING_PROFILES::refreshActiveGroupGrid()
{
    if( !m_membersGrid || !m_groupsListBox )
        return;

    m_membersGrid->BeginBatch();
    if( m_membersGrid->GetNumberRows() > 0 )
        m_membersGrid->DeleteRows( 0, m_membersGrid->GetNumberRows() );

    const int gIdx = m_groupsListBox->GetSelection();
    if( gIdx < 0 || gIdx >= static_cast<int>( m_matchGroups.size() ) )
    {
        m_membersGrid->EndBatch();
        m_membersGrid->ForceRefresh();
        if( m_groupSummaryLbl )
            m_groupSummaryLbl->SetLabel( _( "暂无等长组：请在上方选择源/目标器件或网络类一键创建" ) );
        if( m_xsignalDiagram )
        {
            double tolMm = 0.50;
            if( m_tolMmCtrl )
                m_tolMmCtrl->GetValue().ToCDouble( &tolMm );
            long maxVias = 0;
            if( m_maxViasCtrl )
                m_maxViasCtrl->GetValue().ToLong( &maxVias );
            m_xsignalDiagram->SetState( wxEmptyString, tolMm,
                                        m_cbBridgePassives && m_cbBridgePassives->GetValue(),
                                        m_cbIncludeViaZ && m_cbIncludeViaZ->GetValue(),
                                        m_cbEnableDrc && m_cbEnableDrc->GetValue(),
                                        static_cast<int>( maxVias ), 0 );
        }
        return;
    }

    const XSignalMatchGroup& grp = m_matchGroups[static_cast<size_t>( gIdx )];
    if( m_cbBridgePassives ) m_cbBridgePassives->SetValue( grp.bridgePassive );
    if( m_cbIncludeViaZ )    m_cbIncludeViaZ->SetValue( grp.includeViaZ );
    if( m_cbEnableDrc )      m_cbEnableDrc->SetValue( grp.enableDrc );
    if( m_tolMmCtrl )        m_tolMmCtrl->ChangeValue( wxString::FromUTF8( lixteen::units::LengthText( grp.toleranceMm, false ) ) );
    if( m_maxViasCtrl )      m_maxViasCtrl->ChangeValue( wxString::Format( wxS( "%d" ), grp.maxVias ) );
    if( m_xsignalDiagram )
    {
        m_xsignalDiagram->SetState( grp.groupName, grp.toleranceMm, grp.bridgePassive,
                                    grp.includeViaZ, grp.enableDrc, grp.maxVias,
                                    static_cast<int>( grp.members.size() ) );
    }
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();

    // Determine reference target length & delay (chosen refMemberIdx or longest routed signal)
    int refIdx = grp.refMemberIdx;
    if( refIdx < 0 || refIdx >= static_cast<int>( grp.members.size() ) )
    {
        double maxLen = -1.0;
        for( size_t i = 0; i < grp.members.size(); ++i )
        {
            const double tot = grp.members[i].copperLenMm + grp.members[i].viaZLenMm + grp.members[i].passiveLenMm;
            if( grp.members[i].fullyRouted && tot > maxLen )
            {
                maxLen = tot;
                refIdx = static_cast<int>( i );
            }
        }
        if( refIdx < 0 && !grp.members.empty() )
            refIdx = 0;
    }

    const double refLenMm = ( refIdx >= 0 )
        ? ( grp.members[refIdx].copperLenMm + grp.members[refIdx].viaZLenMm + grp.members[refIdx].passiveLenMm )
        : 0.0;
    const double refDelayPs = ( refIdx >= 0 ) ? grp.members[refIdx].totalDelayPs : 0.0;

    int    passCount = 0;
    double maxAbsErr = 0.0;

    for( size_t i = 0; i < grp.members.size(); ++i )
    {
        const XSignalMember& m = grp.members[i];
        const int r = m_membersGrid->GetNumberRows();
        m_membersGrid->AppendRows( 1 );

        // Build readable topology path: U1.12 --[R26]--> U2.5 (NET_A -> NET_B)
        wxString topo = m.srcRef + wxS( "." ) + m.srcPad;
        for( const wxString& pr : m.seriesPassives )
            topo += wxS( " → " ) + pr;
        topo += wxS( " → " ) + m.dstRef + wxS( "." ) + m.dstPad;
        if( m.netChain.size() > 1 )
        {
            topo += wxS( " [" ) + m.netChain.front() + wxS( " / " ) + m.netChain.back() + wxS( "]" );
        }

        const double totalMm  = m.copperLenMm + m.viaZLenMm + m.passiveLenMm;
        const double totalMil = totalMm / 0.0254;
        const double deltaMm  = totalMm - refLenMm;
        const double deltaPs  = m.totalDelayPs - refDelayPs;

        m_membersGrid->SetCellValue( r, 0, m.name );
        m_membersGrid->SetCellValue( r, 1, topo );
        m_membersGrid->SetCellValue( r, 2, wxString::Format( wxS( "%d" ), m.viaCount ) );
        m_membersGrid->SetCellValue( r, 3, wxString::Format( wxS( "%.2f mm (%.0f mil)" ), totalMm, totalMil ) );
        m_membersGrid->SetCellValue( r, 4, wxString::Format( wxS( "%.1f ps" ), m.totalDelayPs ) );

        wxString deltaStr;
        wxString statusStr;
        wxColour statusCol = pal.textPrimary;

        if( static_cast<int>( i ) == refIdx )
        {
            deltaStr  = _( "0.00 mm (基准)" );
            statusStr = _( "★ 参考基准" );
            statusCol = pal.accentBlue;
            ++passCount;
        }
        else if( !m.fullyRouted )
        {
            deltaStr  = wxString::Format( wxS( "%+.2f mm (未布完)" ), deltaMm );
            statusStr = _( "未布通" );
            statusCol = pal.textSecondary;
        }
        else
        {
            maxAbsErr = std::max( maxAbsErr, std::abs( deltaMm ) );
            deltaStr  = wxString::Format( wxS( "%+.2f mm (%+.1f ps)" ), deltaMm, deltaPs );
            if( std::abs( deltaMm ) <= grp.toleranceMm )
            {
                statusStr = _( "✓ 达标" );
                statusCol = pal.dark ? wxColour( 74, 222, 128 ) : wxColour( 22, 163, 74 );
                ++passCount;
            }
            else if( deltaMm < 0.0 )
            {
                statusStr = wxString::Format( _( "↓ 偏短 %.2fmm" ), -deltaMm );
                statusCol = pal.dark ? wxColour( 251, 191, 36 ) : wxColour( 217, 119, 6 );
            }
            else
            {
                statusStr = wxString::Format( _( "↑ 超长 %.2fmm" ), deltaMm );
                statusCol = pal.dark ? wxColour( 248, 113, 113 ) : wxColour( 220, 38, 38 );
            }
        }

        m_membersGrid->SetCellValue( r, 5, deltaStr );
        m_membersGrid->SetCellValue( r, 6, statusStr );
        m_membersGrid->SetCellTextColour( r, 6, statusCol );
    }

    m_membersGrid->EndBatch();
    m_membersGrid->ForceRefresh();

    if( m_groupSummaryLbl )
    {
        m_groupSummaryLbl->SetLabel( wxString::Format(
                _( "组 [%s]：%zu 条 xSignal · 基准 %.2f mm (%.1f ps) · 最大偏差 %.2f mm (容差 ±%.2f mm) · %d/%zu 达标" ),
                grp.groupName, grp.members.size(), refLenMm, refDelayPs,
                maxAbsErr, grp.toleranceMm, passCount, grp.members.size() ) );
    }
}


void PANEL_SETUP_TUNING_PROFILES::highlightSelectedXSignalOnBoard()
{
    if( !m_frame || !m_board || !m_groupsListBox || !m_membersGrid )
        return;

    const int gIdx = m_groupsListBox->GetSelection();
    const int mIdx = m_membersGrid->GetGridCursorRow();
    if( gIdx < 0 || gIdx >= static_cast<int>( m_matchGroups.size() )
        || mIdx < 0 || mIdx >= static_cast<int>( m_matchGroups[gIdx].members.size() ) )
        return;

    const XSignalMember& m = m_matchGroups[gIdx].members[static_cast<size_t>( mIdx )];
    PCB_SELECTION_TOOL* selTool = m_frame->GetToolManager()->GetTool<PCB_SELECTION_TOOL>();
    if( !selTool )
        return;

    std::set<wxString> netNames( m.netChain.begin(), m.netChain.end() );
    for( PCB_TRACK* tr : m_board->Tracks() )
    {
        if( !tr ) continue;
        if( netNames.count( tr->GetNetname() ) > 0 )
            selTool->BrightenItem( tr );
        else
            selTool->UnbrightenItem( tr );
    }
    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();
}


void PANEL_SETUP_TUNING_PROFILES::autoSyncStackupDelayProfile()
{
    if( !m_board || !m_tuningProfiles || !m_unitsProvider )
        return;

    const StackupDelayModel model = buildStackupDelayModel( m_board );
    const int nCu = std::max( 2, m_board->GetCopperLayerCount() );
    const auto cuStack = LSET::AllCuMask( nCu ).CuStack();

    TUNING_PROFILE prof;
    prof.m_ProfileName            = _( "Lixteen_Stackup_Auto" );
    prof.m_Type                   = TUNING_PROFILE::PROFILE_TYPE::SINGLE;
    prof.m_TargetImpedance        = 50.0;
    prof.m_EnableTimeDomainTuning = true;
    prof.m_ViaPropagationDelay    = m_unitsProvider->ValueFromString(
            wxString::Format( wxS( "%.2f ps/cm" ), model.viaDelayPsPerMm * 10.0 ),
            EDA_DATA_TYPE::LENGTH_DELAY );

    for( PCB_LAYER_ID lid : cuStack )
    {
        DELAY_PROFILE_TRACK_PROPAGATION_ENTRY entry;
        entry.SetSignalLayer( lid );
        entry.SetTopReferenceLayer( UNDEFINED_LAYER );
        entry.SetBottomReferenceLayer( UNDEFINED_LAYER );
        entry.SetWidth( pcbIUScale.mmToIU( 0.15 ) );
        entry.SetDiffPairGap( 0 );
        const auto it = model.layerDelayPsPerMm.find( lid );
        const double psPerMm = ( it != model.layerDelayPsPerMm.end() ) ? it->second : model.defaultDelayPsPerMm;
        entry.SetDelay( m_unitsProvider->ValueFromString(
                wxString::Format( wxS( "%.2f ps/cm" ), psPerMm * 10.0 ),
                EDA_DATA_TYPE::LENGTH_DELAY ) );
        entry.SetEnableTimeDomainTuning( true );
        prof.m_TrackPropagationEntries.push_back( entry );
        prof.m_TrackPropagationEntriesMap[lid] = entry;
    }

    // Replace existing Lixteen_Stackup_Auto page or append a new page
    int existingPage = wxNOT_FOUND;
    for( size_t i = 0; i < m_tuningProfiles->GetPageCount(); ++i )
    {
        auto* p = static_cast<PANEL_SETUP_TUNING_PROFILE_INFO*>( m_tuningProfiles->GetPage( i ) );
        if( p && p->GetProfileName() == prof.m_ProfileName )
        {
            existingPage = static_cast<int>( i );
            break;
        }
    }

    if( existingPage != wxNOT_FOUND )
    {
        auto* p = static_cast<PANEL_SETUP_TUNING_PROFILE_INFO*>( m_tuningProfiles->GetPage( existingPage ) );
        p->LoadProfile( prof );
    }
    else
    {
        auto* panel = new PANEL_SETUP_TUNING_PROFILE_INFO( m_tuningProfiles, this );
        m_tuningProfiles->AddPage( panel, prof.m_ProfileName, true );
        panel->LoadProfile( prof );
    }

    if( m_groupSummaryLbl )
        m_groupSummaryLbl->SetLabel( wxString::Format(
                _( "已按当前 %d 层真实叠构自动生成时延配置 [%s]，交互绕线器将按真实层间时延计算" ),
                nCu, prof.m_ProfileName ) );
}


void PANEL_SETUP_TUNING_PROFILES::loadXSignalGroupsFromDisk()
{
    m_matchGroups.clear();
    wxString path = wxString( lixteen::pcb::DrcDraftPath( resolveXSignalsJsonPath().ToStdWstring() ).wstring() );
    if( ( path.IsEmpty() || !wxFileName::FileExists( path ) )
        && m_frame && !m_frame->Prj().IsNullProject() && !m_frame->Prj().GetProjectFullName().IsEmpty() )
    {
        wxFileName legacyFn( m_frame->Prj().GetProjectFullName() );
        legacyFn.SetExt( wxS( "lixteen_xsignals.json" ) );
        if( wxFileName::FileExists( legacyFn.GetFullPath() ) )
            path = legacyFn.GetFullPath();
    }
    if( path.IsEmpty() || !wxFileName::FileExists( path ) )
        return;

    try
    {
        std::ifstream ifs( std::filesystem::path( path.ToStdWstring() ), std::ios::binary );
        if( !ifs.is_open() )
            return;
        nlohmann::json root;
        ifs >> root;
        if( !root.contains( "groups" ) || !root["groups"].is_array() )
            return;

        for( const auto& jg : root["groups"] )
        {
            XSignalMatchGroup g;
            g.groupName     = wxString::FromUTF8( jg.value( "name", "Group" ) );
            g.toleranceMm   = jg.value( "tolerance_mm", 0.50 );
            g.bridgePassive = jg.value( "bridge_passive", true );
            g.includeViaZ   = jg.value( "include_via_z", true );
            g.enableDrc     = jg.value( "enable_drc", true );
            g.maxVias       = jg.value( "max_vias", 0 );
            g.refMemberIdx  = jg.value( "ref_index", -1 );

            if( jg.contains( "members" ) && jg["members"].is_array() )
            {
                for( const auto& jm : jg["members"] )
                {
                    XSignalMember m;
                    m.name   = wxString::FromUTF8( jm.value( "name", "" ) );
                    m.srcRef = wxString::FromUTF8( jm.value( "src_ref", "" ) );
                    m.srcPad = wxString::FromUTF8( jm.value( "src_pad", "" ) );
                    m.dstRef = wxString::FromUTF8( jm.value( "dst_ref", "" ) );
                    m.dstPad = wxString::FromUTF8( jm.value( "dst_pad", "" ) );
                    if( jm.contains( "passives" ) && jm["passives"].is_array() )
                        for( const auto& s : jm["passives"] )
                            m.seriesPassives.push_back( wxString::FromUTF8( s.get<std::string>() ) );
                    if( jm.contains( "nets" ) && jm["nets"].is_array() )
                        for( const auto& s : jm["nets"] )
                            m.netChain.push_back( wxString::FromUTF8( s.get<std::string>() ) );
                    g.members.push_back( std::move( m ) );
                }
            }
            recomputeGroupMetrics( g );
            m_matchGroups.push_back( std::move( g ) );
        }
    }
    catch( ... )
    {
    }
}


bool PANEL_SETUP_TUNING_PROFILES::saveXSignalGroupsToDisk() const
{
    const wxString path = wxString( lixteen::pcb::DrcDraftPath( resolveXSignalsJsonPath().ToStdWstring() ).wstring() );
    if( path.IsEmpty() )
        return true;

    try
    {
        nlohmann::json root;
        root["version"] = 1;
        nlohmann::json jGroups = nlohmann::json::array();
        for( const auto& g : m_matchGroups )
        {
            nlohmann::json jg;
            jg["name"]           = WxToUtf8StdString( g.groupName );
            jg["tolerance_mm"]   = g.toleranceMm;
            jg["bridge_passive"] = g.bridgePassive;
            jg["include_via_z"]  = g.includeViaZ;
            jg["enable_drc"]     = g.enableDrc;
            jg["max_vias"]       = g.maxVias;
            jg["ref_index"]      = g.refMemberIdx;

            nlohmann::json jMembers = nlohmann::json::array();
            for( const auto& m : g.members )
            {
                nlohmann::json jm;
                jm["name"]    = WxToUtf8StdString( m.name );
                jm["src_ref"] = WxToUtf8StdString( m.srcRef );
                jm["src_pad"] = WxToUtf8StdString( m.srcPad );
                jm["dst_ref"] = WxToUtf8StdString( m.dstRef );
                jm["dst_pad"] = WxToUtf8StdString( m.dstPad );
                nlohmann::json jp = nlohmann::json::array();
                for( const auto& s : m.seriesPassives )
                    jp.push_back( WxToUtf8StdString( s ) );
                jm["passives"] = std::move( jp );
                nlohmann::json jn = nlohmann::json::array();
                for( const auto& s : m.netChain )
                    jn.push_back( WxToUtf8StdString( s ) );
                jm["nets"] = std::move( jn );
                jMembers.push_back( std::move( jm ) );
            }
            jg["members"] = std::move( jMembers );
            jGroups.push_back( std::move( jg ) );
        }
        root["groups"] = std::move( jGroups );

        // Serialize to in-memory UTF-8 string FIRST (never throw on invalid bytes, never truncate target early!)
        const std::string payload = root.dump( 2, ' ', false, nlohmann::json::error_handler_t::replace ) + "\n";
        if( !payload.empty() )
            return WriteTextFileAtomicUtf8( std::filesystem::path( path.ToStdWstring() ), payload );
    }
    catch( ... )
    {
        return false;
    }
    return true;
}


bool PANEL_SETUP_TUNING_PROFILES::syncXSignalsToCustomDru() const
{
    if( !m_frame || m_frame->Prj().IsNullProject() )
        return true;

    const wxString druPath = wxString( lixteen::pcb::DrcDraftPath( m_frame->GetDesignRulesPath().ToStdWstring() ).wstring() );
    if( druPath.IsEmpty() )
        return true;

    const bool boardCountsViaHeight = m_board && m_board->GetDesignSettings().m_UseHeightForLengthCalcs;

    std::vector<lixteen::pcb::XSignalGroupDruSpec> specs;
    for( const auto& g : m_matchGroups )
    {
        if( !g.enableDrc || g.members.empty() )
            continue;
        bool hasCrossPassive = false;
        for( const auto& m : g.members )
        {
            if( !m.seriesPassives.empty() )
            {
                hasCrossPassive = true;
                break;
            }
        }
        // Only emit pure single-hop groups to .kicad_dru when Via-Z semantics match native length calc;
        // cross-passive groups or Via-Z groups when board height calc is off are evaluated holistically
        // by DRC_TEST_PROVIDER_MATCHED_LENGTH::checkLixteenXSignalGroups() for 100% 3-way length parity.
        if( hasCrossPassive || ( g.includeViaZ && !boardCountsViaHeight ) )
            continue;

        lixteen::pcb::XSignalGroupDruSpec spec;
        spec.group_name   = WxToUtf8StdString( g.groupName );
        spec.tolerance_mm = g.toleranceMm;
        spec.max_vias     = g.maxVias;
        spec.enable_drc   = g.enableDrc;
        for( const auto& m : g.members )
        {
            if( !m.netChain.empty() )
                spec.single_hop_nets.push_back( WxToUtf8StdString( m.netChain.front() ) );
        }
        specs.push_back( std::move( spec ) );
    }

    try
    {
        std::string existing;
        const std::filesystem::path fsPath( druPath.ToStdWstring() );
        if( std::filesystem::exists( fsPath ) )
        {
            std::ifstream ifs( fsPath, std::ios::binary );
            if( ifs.is_open() )
            {
                existing.assign( std::istreambuf_iterator<char>( ifs ),
                                 std::istreambuf_iterator<char>() );
            }
        }

        const std::string block = lixteen::pcb::BuildXSignalDruBlock( specs );
        const std::string updated = lixteen::pcb::UpsertManagedDruBlock(
                existing,
                lixteen::pcb::kXSignalBeginMarker,
                lixteen::pcb::kXSignalEndMarker,
                block );

        if( updated != existing && !updated.empty() )
            return WriteTextFileAtomicUtf8( fsPath, updated );
    }
    catch( ... )
    {
        return false;
    }
    return true;
}


void PANEL_SETUP_TUNING_PROFILES::ApplyThemeColors( bool /*aDark*/ )
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    LixteenApplyRecursiveDialogTheme( this, false );
    switchViewMode( m_showingXSignalView );
    if( m_xsignalDiagram )
        m_xsignalDiagram->Refresh( false );
    if( m_membersGrid )
    {
        m_membersGrid->SetBackgroundColour( pal.cardBg );
        m_membersGrid->SetDefaultCellBackgroundColour( pal.cardBg );
        m_membersGrid->SetDefaultCellTextColour( pal.textPrimary );
        m_membersGrid->SetGridLineColour( pal.hairline );
        m_membersGrid->SetLabelBackgroundColour( pal.subBarBg );
        m_membersGrid->SetLabelTextColour( pal.textPrimary );
        m_membersGrid->SetSelectionBackground( pal.accentBlueSoftBg );
        m_membersGrid->SetSelectionForeground( pal.textPrimary );
        m_membersGrid->ForceRefresh();
    }
    refreshActiveGroupGrid();
}


bool PANEL_SETUP_TUNING_PROFILES::TransferDataToWindow()
{
    m_tuningProfiles->DeleteAllPages();
    SyncCopperLayers( m_board->GetCopperLayerCount() );

    const std::vector<TUNING_PROFILE>& tuningProfiles = m_tuningProfileParameters->GetTuningProfiles();

    for( const TUNING_PROFILE& profile : tuningProfiles )
    {
        PANEL_SETUP_TUNING_PROFILE_INFO* panel = new PANEL_SETUP_TUNING_PROFILE_INFO( m_tuningProfiles, this );
        m_tuningProfiles->AddPage( panel, profile.m_ProfileName, true );
        panel->LoadProfile( profile );
    }

    populateWizardChoices();
    loadXSignalGroupsFromDisk();
    refreshGroupsListUi();
    refreshActiveGroupGrid();
    ApplyThemeColors( false );

    return true;
}


bool PANEL_SETUP_TUNING_PROFILES::TransferDataFromWindow()
{
    if( !Validate() )
        return false;

    m_tuningProfileParameters->ClearTuningProfiles();

    for( size_t i = 0; i < m_tuningProfiles->GetPageCount(); ++i )
    {
        auto* panel = static_cast<PANEL_SETUP_TUNING_PROFILE_INFO*>( m_tuningProfiles->GetPage( i ) );
        TUNING_PROFILE profile = panel->GetProfile();
        m_tuningProfileParameters->AddTuningProfile( std::move( profile ) );
    }

    return saveXSignalGroupsToDisk() && syncXSignalsToCustomDru();
}


void PANEL_SETUP_TUNING_PROFILES::SyncCopperLayers( const int aNumCopperLayers )
{
    m_prevLayerNamesToIDs = m_layerNamesToIDs;
    m_copperLayerIdsToIndex.clear();
    m_copperIndexToLayerId.clear();
    m_layerNames.clear();
    m_layerNamesToIDs.clear();

    int layerIdx = 0;

    for( const auto& layer : LSET::AllCuMask( aNumCopperLayers ).CuStack() )
    {
        wxString layerName = m_board->GetLayerName( layer );
        m_layerNames.emplace_back( layerName );
        m_layerNamesToIDs[layerName] = layer;
        m_copperLayerIdsToIndex[layer] = layerIdx;
        m_copperIndexToLayerId[layerIdx] = layer;
        ++layerIdx;
    }

    if( m_prevLayerNamesToIDs.empty() )
        m_prevLayerNamesToIDs = m_layerNamesToIDs;

    for( size_t i = 0; i < m_tuningProfiles->GetPageCount(); ++i )
    {
        auto* panel = static_cast<PANEL_SETUP_TUNING_PROFILE_INFO*>( m_tuningProfiles->GetPage( i ) );
        panel->UpdateLayerNames();
    }
}


void PANEL_SETUP_TUNING_PROFILES::OnAddTuningProfileClick( wxCommandEvent& event )
{
    PANEL_SETUP_TUNING_PROFILE_INFO* panel = new PANEL_SETUP_TUNING_PROFILE_INFO( m_tuningProfiles, this );
    m_tuningProfiles->AddPage( panel, "Profile ", true );
}


void PANEL_SETUP_TUNING_PROFILES::OnRemoveTuningProfileClick( wxCommandEvent& event )
{
    if( const wxWindow* page = m_tuningProfiles->GetCurrentPage() )
    {
        const size_t pageIdx = m_tuningProfiles->FindPage( page );
        m_tuningProfiles->RemovePage( pageIdx );
    }
}


bool PANEL_SETUP_TUNING_PROFILES::Validate()
{
    for( size_t i = 0; i < m_tuningProfiles->GetPageCount(); ++i )
    {
        PANEL_SETUP_TUNING_PROFILE_INFO* panel =
                static_cast<PANEL_SETUP_TUNING_PROFILE_INFO*>( m_tuningProfiles->GetPage( i ) );

        if( !panel->ValidateProfile( i ) )
            return false;
    }

    return true;
}


void PANEL_SETUP_TUNING_PROFILES::UpdateProfileName( PANEL_SETUP_TUNING_PROFILE_INFO* panel, wxString newName ) const
{
    const int pageId = m_tuningProfiles->FindPage( panel );

    if( pageId == wxNOT_FOUND )
        return;

    m_tuningProfiles->SetPageText( pageId, newName );
}


void PANEL_SETUP_TUNING_PROFILES::ImportSettingsFrom( const std::shared_ptr<TUNING_PROFILES>& aOtherParameters )
{
    std::shared_ptr<TUNING_PROFILES> savedSettings = m_tuningProfileParameters;

    m_tuningProfileParameters = aOtherParameters;
    TransferDataToWindow();

    m_tuningProfileParameters = std::move( savedSettings );
}


std::vector<wxString> PANEL_SETUP_TUNING_PROFILES::GetDelayProfileNames() const
{
    std::vector<wxString> names;

    size_t profileCount = m_tuningProfiles->GetPageCount();

    for( size_t i = 0; i < profileCount; ++i )
    {
        const auto* profilePage = static_cast<PANEL_SETUP_TUNING_PROFILE_INFO*>( m_tuningProfiles->GetPage( i ) );

        if( const wxString& name = profilePage->GetProfileName(); name != wxEmptyString )
            names.push_back( name );
    }

    return names;
}
