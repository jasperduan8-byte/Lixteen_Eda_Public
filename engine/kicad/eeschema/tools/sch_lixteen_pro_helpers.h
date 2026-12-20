/*
 * Lixteen EDA — Pro Schematic UX Helpers.
 * Provides:
 *   - Red Electrical Hotspot Snap Reticle preview (pin / wire / junction)
 *   - 2-Pin component auto-cut wire collection & cut-point preview
 *   - Unconnected pin detection & outward direction vector (for pin auto-stub & sweep NC)
 *   - Project-wide net occurrence counting & atomic cross-sheet net rename
 */

#ifndef LIXTEEN_SCH_PRO_HELPERS_H
#define LIXTEEN_SCH_PRO_HELPERS_H

#include <lixteen/cad/sch_pro_ops.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <gal/color4d.h>
#include <layer_ids.h>
#include <math/box2.h>
#include <math/vector2d.h>
#include <sch_commit.h>
#include <sch_connection.h>
#include <sch_draw_panel.h>
#include <sch_edit_frame.h>
#include <sch_junction.h>
#include <sch_label.h>
#include <sch_line.h>
#include <sch_no_connect.h>
#include <sch_pin.h>
#include <sch_screen.h>
#include <sch_shape.h>
#include <sch_symbol.h>
#include <schematic.h>
#include <string_utils.h>
#include <view/view.h>

namespace lixteen::sch_pro
{

inline bool AddElectricalHotspotPreview( SCH_EDIT_FRAME* aFrame,
                                         KIGFX::VIEW*    aView,
                                         const VECTOR2I& aPos,
                                         wxString*       aOutDesc     = nullptr,
                                         const SCH_ITEM* aExcludeItem = nullptr )
{
    if( !aFrame || !aView )
        return false;

    SCH_SCREEN* screen = aFrame->GetScreen();
    if( !screen )
        return false;

    const int   tol = schIUScale.MilsToIU( 3 );
    const BOX2I probeBox( aPos - VECTOR2I( tol, tol ), VECTOR2I( tol * 2, tol * 2 ) );

    bool       hitPin  = false;
    bool       hitWire = false;
    wxString   desc;

    for( SCH_ITEM* it : screen->Items().Overlapping( probeBox ) )
    {
        if( !it || it == aExcludeItem )
            continue;
        if( it->GetEditFlags() & ( STRUCT_DELETED | IS_MOVING | SKIP_STRUCT ) )
            continue;

        const KICAD_T t = it->Type();
        if( t == SCH_SYMBOL_T )
        {
            SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( it );
            for( SCH_PIN* pin : sym->GetPins( &aFrame->GetCurrentSheet() ) )
            {
                if( !pin || !pin->IsVisible() )
                    continue;
                if( ( pin->GetPosition() - aPos ).EuclideanNorm() <= tol )
                {
                    hitPin = true;
                    const wxString ref  = sym->GetRef( &aFrame->GetCurrentSheet(), false );
                    const wxString pNum = pin->GetNumber();
                    const wxString pNam = pin->GetName();
                    if( !pNam.IsEmpty() && pNam != wxS( "~" ) )
                        desc = wxString::Format( wxString::FromUTF8( "● 吸中引脚 %s.%s [%s]" ), ref, pNum, pNam );
                    else
                        desc = wxString::Format( wxString::FromUTF8( "● 吸中引脚 %s.%s" ), ref, pNum );
                    break;
                }
            }
            if( hitPin )
                break;
        }
        else if( !hitWire && t == SCH_JUNCTION_T )
        {
            if( ( it->GetPosition() - aPos ).EuclideanNorm() <= tol )
            {
                hitWire = true;
                desc    = wxString::FromUTF8( "● 吸中节点" );
            }
        }
        else if( !hitWire && t == SCH_LINE_T )
        {
            SCH_LINE* ln = static_cast<SCH_LINE*>( it );
            if( ln->IsWire() && ln->HitTest( aPos, tol ) )
            {
                hitWire = true;
                wxString netName;
                SCH_SHEET_PATH sp = aFrame->GetCurrentSheet();
                if( SCH_CONNECTION* conn = ln->Connection( &sp ) )
                    netName = conn->LocalName();
                if( !netName.IsEmpty() && !netName.StartsWith( wxS( "Net-(" ) )
                    && !netName.StartsWith( wxS( "unconnected-(" ) ) )
                {
                    desc = wxString::Format( wxString::FromUTF8( "● 吸中导线 [%s]" ), netName );
                }
                else
                {
                    desc = wxString::FromUTF8( "● 吸中导线" );
                }
            }
        }
    }

    if( !hitPin && !hitWire )
        return false;

    const int           radius = schIUScale.MilsToIU( hitPin ? 28 : 20 );
    const int           arm    = schIUScale.MilsToIU( hitPin ? 22 : 14 );
    const STROKE_PARAMS stroke( schIUScale.MilsToIU( hitPin ? 9 : 7 ), LINE_STYLE::SOLID,
                                KIGFX::COLOR4D( 0.94, 0.16, 0.16, 0.95 ) );

    auto* ring = new SCH_SHAPE( SHAPE_T::CIRCLE, LAYER_ERC_ERR );
    ring->SetCenter( aPos );
    ring->SetRadius( radius );
    ring->SetStroke( stroke );
    ring->SetFillMode( FILL_T::NO_FILL );
    aView->AddToPreview( ring, true );

    // Diagonal X reticle on pin hotspot (high-contrast red cross), orthogonal '+' on wire
    auto* bar1 = new SCH_SHAPE( SHAPE_T::SEGMENT, LAYER_ERC_ERR );
    auto* bar2 = new SCH_SHAPE( SHAPE_T::SEGMENT, LAYER_ERC_ERR );
    if( hitPin )
    {
        bar1->SetStart( aPos + VECTOR2I( -arm, -arm ) );
        bar1->SetEnd( aPos + VECTOR2I( arm, arm ) );
        bar2->SetStart( aPos + VECTOR2I( -arm, arm ) );
        bar2->SetEnd( aPos + VECTOR2I( arm, -arm ) );
    }
    else
    {
        bar1->SetStart( aPos + VECTOR2I( -arm, 0 ) );
        bar1->SetEnd( aPos + VECTOR2I( arm, 0 ) );
        bar2->SetStart( aPos + VECTOR2I( 0, -arm ) );
        bar2->SetEnd( aPos + VECTOR2I( 0, arm ) );
    }
    bar1->SetStroke( stroke );
    bar2->SetStroke( stroke );
    aView->AddToPreview( bar1, true );
    aView->AddToPreview( bar2, true );

    if( aOutDesc )
        *aOutDesc = desc;

    return true;
}

inline void CollectNearbyWiresAndNodesForTwoPin(
        SCH_SCREEN*                                   aScreen,
        const SCH_SHEET_PATH*                         aSheetPath,
        const VECTOR2I&                               aPinA,
        const VECTOR2I&                               aPinB,
        int                                           aPadIU,
        const SCH_ITEM*                               aExcludeSym,
        std::vector<lixteen::cad::SchWireSegInput>&   aOutWires,
        std::unordered_map<uint64_t, SCH_LINE*>&      aOutWireMap,
        std::vector<lixteen::cad::SchPointI>&         aOutForbiddenNodes )
{
    aOutWires.clear();
    aOutWireMap.clear();
    aOutForbiddenNodes.clear();

    if( !aScreen )
        return;

    BOX2I bb( aPinA );
    bb.Merge( aPinB );
    bb.Inflate( aPadIU );

    uint64_t nextId = 1;
    for( SCH_ITEM* it : aScreen->Items().Overlapping( bb ) )
    {
        if( !it || it == aExcludeSym )
            continue;
        if( it->GetEditFlags() & ( STRUCT_DELETED | IS_MOVING | SKIP_STRUCT ) )
            continue;

        const KICAD_T t = it->Type();
        if( t == SCH_LINE_T )
        {
            SCH_LINE* ln = static_cast<SCH_LINE*>( it );
            if( !ln->IsWire() )
                continue;
            const uint64_t id = nextId++;
            aOutWireMap[id]   = ln;
            aOutWires.push_back( lixteen::cad::SchWireSegInput{
                    id,
                    { ln->GetStartPoint().x, ln->GetStartPoint().y },
                    { ln->GetEndPoint().x, ln->GetEndPoint().y } } );
        }
        else if( t == SCH_JUNCTION_T )
        {
            const VECTOR2I jp = it->GetPosition();
            aOutForbiddenNodes.push_back( { jp.x, jp.y } );
        }
        else if( t == SCH_SYMBOL_T && aSheetPath )
        {
            SCH_SYMBOL* otherSym = static_cast<SCH_SYMBOL*>( it );
            for( SCH_PIN* pin : otherSym->GetPins( aSheetPath ) )
            {
                if( pin )
                {
                    const VECTOR2I pp = pin->GetPosition();
                    aOutForbiddenNodes.push_back( { pp.x, pp.y } );
                }
            }
        }
    }
}

inline void AddTwoPinAutoCutPreview( KIGFX::VIEW* aView, const VECTOR2I& aPinA, const VECTOR2I& aPinB )
{
    if( !aView )
        return;

    const int           radius = schIUScale.MilsToIU( 26 );
    const STROKE_PARAMS cutStroke( schIUScale.MilsToIU( 10 ), LINE_STYLE::SOLID,
                                   KIGFX::COLOR4D( 0.06, 0.72, 0.45, 0.96 ) );
    const STROKE_PARAMS spanStroke( schIUScale.MilsToIU( 10 ), LINE_STYLE::DASH,
                                    KIGFX::COLOR4D( 0.95, 0.22, 0.22, 0.90 ) );

    auto* c1 = new SCH_SHAPE( SHAPE_T::CIRCLE, LAYER_ERC_ERR );
    c1->SetCenter( aPinA );
    c1->SetRadius( radius );
    c1->SetStroke( cutStroke );
    c1->SetFillMode( FILL_T::NO_FILL );
    aView->AddToPreview( c1, true );

    auto* c2 = new SCH_SHAPE( SHAPE_T::CIRCLE, LAYER_ERC_ERR );
    c2->SetCenter( aPinB );
    c2->SetRadius( radius );
    c2->SetStroke( cutStroke );
    c2->SetFillMode( FILL_T::NO_FILL );
    aView->AddToPreview( c2, true );

    auto* cutSpan = new SCH_SHAPE( SHAPE_T::SEGMENT, LAYER_ERC_ERR );
    cutSpan->SetStart( aPinA );
    cutSpan->SetEnd( aPinB );
    cutSpan->SetStroke( spanStroke );
    aView->AddToPreview( cutSpan, true );
}

inline bool FindBareUnconnectedPinAt( SCH_EDIT_FRAME* aFrame,
                                      const VECTOR2I& aPos,
                                      SCH_PIN**       aOutPin        = nullptr,
                                      SCH_SYMBOL**    aOutSym        = nullptr,
                                      VECTOR2I*       aOutOutwardDir = nullptr )
{
    if( !aFrame )
        return false;
    SCH_SCREEN* screen = aFrame->GetScreen();
    if( !screen )
        return false;

    const int   tol = schIUScale.MilsToIU( 4 );
    const BOX2I probeBox( aPos - VECTOR2I( tol, tol ), VECTOR2I( tol * 2, tol * 2 ) );

    SCH_PIN*    hitPin = nullptr;
    SCH_SYMBOL* hitSym = nullptr;
    bool        alreadyOccupied = false;

    for( SCH_ITEM* it : screen->Items().Overlapping( probeBox ) )
    {
        if( !it || ( it->GetEditFlags() & ( STRUCT_DELETED | IS_MOVING | SKIP_STRUCT ) ) )
            continue;

        const KICAD_T t = it->Type();
        if( t == SCH_LINE_T )
        {
            SCH_LINE* ln = static_cast<SCH_LINE*>( it );
            if( ln->IsWire() && ln->HitTest( aPos, tol ) )
                alreadyOccupied = true;
        }
        else if( t == SCH_LABEL_T || t == SCH_GLOBAL_LABEL_T || t == SCH_HIER_LABEL_T
                 || t == SCH_NO_CONNECT_T )
        {
            if( ( it->GetPosition() - aPos ).EuclideanNorm() <= tol )
                alreadyOccupied = true;
        }
        else if( t == SCH_SYMBOL_T && !hitPin )
        {
            SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( it );
            for( SCH_PIN* pin : sym->GetPins( &aFrame->GetCurrentSheet() ) )
            {
                if( !pin || !pin->IsVisible() )
                    continue;
                if( ( pin->GetPosition() - aPos ).EuclideanNorm() <= tol )
                {
                    hitPin = pin;
                    hitSym = sym;
                    break;
                }
            }
        }
    }

    if( !hitPin || !hitSym || alreadyOccupied )
        return false;

    if( aOutPin )
        *aOutPin = hitPin;
    if( aOutSym )
        *aOutSym = hitSym;

    if( aOutOutwardDir )
    {
        // Determine outward vector from pin root toward pin tip
        const VECTOR2I tip  = hitPin->GetPosition();
        const VECTOR2I root = hitPin->GetPinRoot();
        VECTOR2I       dir  = tip - root;
        if( dir == VECTOR2I( 0, 0 ) )
        {
            // Zero-length pin: infer outward vector from symbol body center
            const VECTOR2I center = hitSym->GetBodyBoundingBox().Centre();
            const VECTOR2I rel    = tip - center;
            if( std::abs( rel.x ) >= std::abs( rel.y ) )
                dir = VECTOR2I( rel.x >= 0 ? 1 : -1, 0 );
            else
                dir = VECTOR2I( 0, rel.y >= 0 ? 1 : -1 );
        }
        else
        {
            if( std::abs( dir.x ) >= std::abs( dir.y ) )
                dir = VECTOR2I( dir.x >= 0 ? 1 : -1, 0 );
            else
                dir = VECTOR2I( 0, dir.y >= 0 ? 1 : -1 );
        }
        *aOutOutwardDir = dir;
    }

    return true;
}

inline std::unordered_map<std::string, int> CollectProjectNetOccurrenceCounts( SCH_EDIT_FRAME* aFrame )
{
    std::unordered_map<std::string, int> counts;
    if( !aFrame )
        return counts;

    SCH_SCREENS allScreens( aFrame->Schematic().Root() );
    for( SCH_SCREEN* scr = allScreens.GetFirst(); scr; scr = allScreens.GetNext() )
    {
        for( SCH_ITEM* it : scr->Items() )
        {
            if( !it || ( it->GetEditFlags() & STRUCT_DELETED ) )
                continue;
            const KICAD_T t = it->Type();
            if( t == SCH_LABEL_T || t == SCH_GLOBAL_LABEL_T || t == SCH_HIER_LABEL_T )
            {
                wxString s = UnescapeString( static_cast<const SCH_LABEL_BASE*>( it )->GetText() );
                s.Trim( true ).Trim( false );
                if( !s.IsEmpty() )
                    counts[s.ToUTF8().data()] += 1;
            }
            else if( t == SCH_SYMBOL_T )
            {
                const SCH_SYMBOL* sym = static_cast<const SCH_SYMBOL*>( it );
                if( sym->IsPower() )
                {
                    if( const SCH_FIELD* val = sym->GetField( FIELD_T::VALUE ) )
                    {
                        wxString s = UnescapeString( val->GetText() );
                        s.Trim( true ).Trim( false );
                        if( !s.IsEmpty() )
                            counts[s.ToUTF8().data()] += 1;
                    }
                }
            }
        }
    }

    return counts;
}

inline std::pair<int, int> CountMatchingNetLabels( SCH_EDIT_FRAME* aFrame, const wxString& aNetName )
{
    int sheetCount = 0;
    int projCount  = 0;
    if( !aFrame || aNetName.IsEmpty() )
        return { 0, 0 };

    SCH_SCREEN* curScreen = aFrame->GetScreen();
    SCH_SCREENS allScreens( aFrame->Schematic().Root() );

    for( SCH_SCREEN* scr = allScreens.GetFirst(); scr; scr = allScreens.GetNext() )
    {
        for( SCH_ITEM* it : scr->Items() )
        {
            if( !it || ( it->GetEditFlags() & STRUCT_DELETED ) )
                continue;
            const KICAD_T t = it->Type();
            if( t == SCH_LABEL_T || t == SCH_GLOBAL_LABEL_T || t == SCH_HIER_LABEL_T )
            {
                wxString s = UnescapeString( static_cast<const SCH_LABEL_BASE*>( it )->GetText() );
                s.Trim( true ).Trim( false );
                if( s == aNetName )
                {
                    ++projCount;
                    if( scr == curScreen )
                        ++sheetCount;
                }
            }
        }
    }

    return { sheetCount, projCount };
}

// aScope: 0 = single label only, 1 = all matching labels on current sheet, 2 = all matching labels across entire project
inline int RenameNetLabelsInScope( SCH_EDIT_FRAME* aFrame,
                                   SCH_LABEL_BASE* aTargetLabel,
                                   const wxString& aNewName,
                                   int             aScope )
{
    if( !aFrame || !aTargetLabel )
        return 0;

    wxString cleanNew = aNewName;
    cleanNew.Trim( true ).Trim( false );
    if( cleanNew.IsEmpty() )
        return 0;

    const wxString origName = UnescapeString( aTargetLabel->GetText() ).Trim( true ).Trim( false );
    if( cleanNew == origName )
        return 0;

    SCH_COMMIT  commit( aFrame );
    const wxString escapedNew = EscapeString( cleanNew, CTX_NETNAME );
    int            renamed    = 0;

    if( aScope <= 0 )
    {
        commit.Modify( aTargetLabel, aFrame->GetScreen() );
        aTargetLabel->SetText( escapedNew );
        aTargetLabel->AutoplaceFields( aFrame->GetScreen(), AUTOPLACE_AUTO );
        renamed = 1;
    }
    else
    {
        SCH_SCREEN* curScreen = aFrame->GetScreen();
        SCH_SCREENS allScreens( aFrame->Schematic().Root() );

        for( SCH_SCREEN* scr = allScreens.GetFirst(); scr; scr = allScreens.GetNext() )
        {
            if( aScope == 1 && scr != curScreen )
                continue;

            for( SCH_ITEM* it : scr->Items() )
            {
                if( !it || ( it->GetEditFlags() & STRUCT_DELETED ) )
                    continue;
                const KICAD_T t = it->Type();
                if( t == SCH_LABEL_T || t == SCH_GLOBAL_LABEL_T || t == SCH_HIER_LABEL_T )
                {
                    auto* lbl = static_cast<SCH_LABEL_BASE*>( it );
                    const wxString curTxt = UnescapeString( lbl->GetText() ).Trim( true ).Trim( false );
                    if( curTxt == origName )
                    {
                        commit.Modify( lbl, scr );
                        lbl->SetText( escapedNew );
                        lbl->AutoplaceFields( scr, AUTOPLACE_AUTO );
                        ++renamed;
                    }
                }
            }
        }
    }

    if( renamed > 0 )
    {
        aFrame->RecalculateConnections( &commit, GLOBAL_CLEANUP );
        commit.Push( aScope == 2 ? wxString::FromUTF8( "全局重命名网络" )
                                 : ( aScope == 1 ? wxString::FromUTF8( "本页重命名网络" )
                                                 : _( "Edit Label" ) ) );
        aFrame->RefreshNetNavigator();
        if( aFrame->GetCanvas() )
            aFrame->GetCanvas()->Refresh();
    }

    return renamed;
}

}  // namespace lixteen::sch_pro

#endif  // LIXTEEN_SCH_PRO_HELPERS_H
