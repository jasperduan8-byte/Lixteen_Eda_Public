#include "sch_module_repeat_actions.h"
#include "sch_module_repeat_ui.h"

#include <tools/sch_actions.h>
#include <tools/sch_edit_tool.h>
#include <tools/sch_selection_tool.h>

#include <erc/erc_item.h>
#include <kiid.h>
#include <project/net_settings.h>
#include <sch_bus_entry.h>
#include <sch_commit.h>
#include <sch_draw_panel.h>
#include <sch_edit_frame.h>
#include <sch_group.h>
#include <sch_io/sch_io.h>
#include <sch_io/sch_io_mgr.h>
#include <sch_junction.h>
#include <sch_label.h>
#include <sch_line.h>
#include <sch_marker.h>
#include <sch_no_connect.h>
#include <sch_pin.h>
#include <sch_screen.h>
#include <sch_sheet.h>
#include <sch_sheet_path.h>
#include <sch_sheet_pin.h>
#include <sch_symbol.h>
#include <schematic.h>
#include <string_utils.h>
#include <tool/tool_manager.h>
#include <view/view.h>

#include <wx/choicdlg.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace
{

std::string ToUtf8( const wxString& aStr )
{
    const wxScopedCharBuffer buf = aStr.utf8_str();
    return buf ? std::string( buf.data(), buf.length() ) : std::string();
}

wxString FromUtf8( const std::string& aStr )
{
    return wxString::FromUTF8( aStr );
}

std::string GetSymFieldUtf8( const SCH_SYMBOL* aSym, FIELD_T aField )
{
    if( !aSym )
        return {};
    if( const SCH_FIELD* f = aSym->GetField( aField ) )
        return ToUtf8( f->GetText() );
    return {};
}

wxString GetSheetFieldStr( const SCH_SHEET* aSheet, const char* aFieldName )
{
    if( !aSheet )
        return wxEmptyString;
    if( const SCH_FIELD* f = aSheet->GetField( wxString::FromUTF8( aFieldName ) ) )
        return f->GetText();
    return wxEmptyString;
}

void SetHiddenSheetField( SCH_SHEET* aSheet, const char* aFieldName, const wxString& aVal )
{
    if( !aSheet )
        return;
    const wxString fname = wxString::FromUTF8( aFieldName );
    if( SCH_FIELD* f = aSheet->GetField( fname ) )
    {
        f->SetText( aVal );
        f->SetVisible( false );
        return;
    }
    auto& fields = aSheet->GetFields();
    fields.emplace_back( aSheet, FIELD_T::USER, fname );
    fields.back().SetText( aVal );
    fields.back().SetVisible( false );
}

int ParseIntOr( const wxString& aStr, int aFallback )
{
    long v = aFallback;
    if( aStr.ToLong( &v ) )
        return static_cast<int>( v );
    return aFallback;
}

int64_t Snap100Mil( int64_t aVal )
{
    const int64_t g = lixteen::sch::kSchGrid100MilIU;
    return static_cast<int64_t>( std::llround( static_cast<double>( aVal ) / static_cast<double>( g ) ) ) * g;
}

SPIN_STYLE IntToSpinStyle( int aSpin )
{
    switch( aSpin )
    {
    case 1:  return SPIN_STYLE::UP;
    case 2:  return SPIN_STYLE::LEFT;
    case 3:  return SPIN_STYLE::BOTTOM;
    default: return SPIN_STYLE::RIGHT;
    }
}

bool PathContainsSheet( const SCH_SHEET_PATH& aPath, const SCH_SHEET* aTarget )
{
    if( !aTarget )
        return false;
    for( size_t i = 0; i < aPath.size(); ++i )
    {
        if( aPath.at( i ) == aTarget )
            return true;
    }
    return false;
}

int CountTemplateNonPowerSymbols( const SCH_SCREEN* aTemplateScreen )
{
    if( !aTemplateScreen )
        return 0;
    int cnt = 0;
    for( const SCH_ITEM* it : aTemplateScreen->Items().OfType( SCH_SYMBOL_T ) )
    {
        const auto* sym = static_cast<const SCH_SYMBOL*>( it );
        if( sym && !sym->IsPower() )
            ++cnt;
    }
    return cnt;
}

void AddLabelOrBusMembers( const wxString& aRawText, std::map<std::string, int>& aCounts )
{
    const wxString unesc = UnescapeString( aRawText ).Trim( true ).Trim( false );
    if( unesc.IsEmpty() )
        return;

    wxString              prefix;
    std::vector<wxString> members;
    if( NET_SETTINGS::ParseBusVector( unesc, &prefix, &members ) && !members.empty() )
    {
        for( const wxString& m : members )
            ++aCounts[ToUtf8( m )];
        return;
    }
    if( NET_SETTINGS::ParseBusGroup( unesc, &prefix, &members ) && !members.empty() )
    {
        const wxString p = prefix.IsEmpty() ? wxString() : ( prefix + wxS( "." ) );
        for( const wxString& m : members )
            ++aCounts[ToUtf8( p + m )];
        return;
    }
    ++aCounts[ToUtf8( unesc )];
}

std::map<std::string, int> CollectExternalNetUseCounts( SCHEMATIC& aSchematic, const SCH_SHEET* aExcludeOuterBlock )
{
    std::map<std::string, int> counts;
    const SCH_SHEET_LIST       hierarchy = aSchematic.Hierarchy();
    std::set<const SCH_SCREEN*> visitedScreens;

    for( const SCH_SHEET_PATH& path : hierarchy )
    {
        if( PathContainsSheet( path, aExcludeOuterBlock ) )
            continue;

        SCH_SCREEN* scr = path.LastScreen();
        if( !scr || !visitedScreens.insert( scr ).second )
            continue;

        for( const SCH_ITEM* it : scr->Items() )
        {
            if( !it )
                continue;
            switch( it->Type() )
            {
            case SCH_LABEL_T:
            case SCH_GLOBAL_LABEL_T:
            case SCH_HIER_LABEL_T:
            {
                const auto* lbl = static_cast<const SCH_LABEL_BASE*>( it );
                AddLabelOrBusMembers( lbl->GetText(), counts );
                break;
            }
            case SCH_SHEET_T:
            {
                const auto* sh = static_cast<const SCH_SHEET*>( it );
                if( sh == aExcludeOuterBlock )
                    break;
                for( const SCH_SHEET_PIN* pin : sh->GetPins() )
                {
                    if( pin )
                        AddLabelOrBusMembers( pin->GetText(), counts );
                }
                break;
            }
            default:
                break;
            }
        }
    }

    return counts;
}

bool SaveSubSheetToDisk( SCHEMATIC& aSchematic, SCH_SHEET* aSheet )
{
    if( !aSheet || !aSheet->GetScreen() )
        return false;

    const wxString absPath = aSheet->GetScreen()->GetFileName();
    if( absPath.IsEmpty() )
        return false;

    wxFileName fn( absPath );
    if( !fn.DirExists() )
        wxFileName::Mkdir( fn.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL );

    try
    {
        IO_RELEASER<SCH_IO> pi( SCH_IO_MGR::FindPlugin( SCH_IO_MGR::SCH_KICAD ) );
        if( !pi )
            return false;
        pi->SaveSchematicFile( fn.GetFullPath(), aSheet, &aSchematic );
        aSheet->GetScreen()->SetContentModified( false );
        return true;
    }
    catch( ... )
    {
        return false;
    }
}

wxString ComputeRelativeSheetPath( const wxString& aParentFileAbs, const wxString& aChildFileAbs )
{
    wxFileName childFn( aChildFileAbs );
    wxFileName parentFn( aParentFileAbs );
    if( !parentFn.GetPath().IsEmpty() )
        childFn.MakeRelativeTo( parentFn.GetPath() );
    wxString rel = childFn.GetFullPath();
    rel.Replace( wxS( "\\" ), wxS( "/" ) );
    return rel;
}

wxString MakeUniqueFilePath( const wxString& aDir, const std::string& aBaseSlug, const wxString& aSuffix )
{
    for( int idx = 1; idx < 1000; ++idx )
    {
        wxString name = FromUtf8( aBaseSlug );
        if( !aSuffix.IsEmpty() )
            name += aSuffix;
        if( idx > 1 || aSuffix.EndsWith( wxS( "__m" ) ) )
            name += wxString::Format( wxS( "%d" ), idx );
        name += wxS( ".kicad_sch" );

        wxFileName fn( aDir, name );
        if( !fn.FileExists() )
        {
            wxString out = fn.GetFullPath();
            out.Replace( wxS( "\\" ), wxS( "/" ) );
            return out;
        }
    }
    wxFileName fn( aDir, FromUtf8( aBaseSlug ) + wxS( "_new.kicad_sch" ) );
    wxString   out = fn.GetFullPath();
    out.Replace( wxS( "\\" ), wxS( "/" ) );
    return out;
}

void ClearScreenItems( SCH_SCREEN* aScreen )
{
    if( !aScreen )
        return;
    std::vector<SCH_ITEM*> toDelete;
    for( SCH_ITEM* it : aScreen->Items() )
        toDelete.push_back( it );
    for( SCH_ITEM* it : toDelete )
        aScreen->DeleteItem( it );
}

void RebuildOuterSheetPinsAndSize( SCH_SHEET*                           aOuterBlock,
                                   const lixteen::sch::RepeatModuleSpec& aSpec,
                                   KIGFX::VIEW*                          aView,
                                   const SCHEMATIC_SETTINGS&             aSettings )
{
    if( !aOuterBlock )
        return;

    const lixteen::sch::PlannedOuterBlock geom = lixteen::sch::PlanOuterBlockGeometry( aSpec );

    // Remove existing sheet pins cleanly
    std::vector<SCH_SHEET_PIN*> oldPins = aOuterBlock->GetPins();
    for( SCH_SHEET_PIN* p : oldPins )
    {
        if( aView )
            aView->Remove( p );
        aOuterBlock->RemovePin( p );
        delete p;
    }

    aOuterBlock->SetSize( VECTOR2I( static_cast<int>( geom.width_iu ), static_cast<int>( geom.height_iu ) ) );

    const VECTOR2I origin = aOuterBlock->GetPosition();
    for( const auto& pp : geom.pins )
    {
        const VECTOR2I absPos( origin.x + static_cast<int>( pp.x_iu ),
                               origin.y + static_cast<int>( pp.y_iu ) );
        auto* pin = new SCH_SHEET_PIN( aOuterBlock, absPos,
                                       EscapeString( FromUtf8( pp.pin_name ), CTX_NETNAME ) );
        pin->SetSide( pp.side == lixteen::sch::ModulePortSide::Right ? SHEET_SIDE::RIGHT : SHEET_SIDE::LEFT );
        pin->SetShape( pp.side == lixteen::sch::ModulePortSide::Right ? L_OUTPUT : L_INPUT );
        pin->SetTextSize( VECTOR2I( aSettings.m_DefaultTextSize, aSettings.m_DefaultTextSize ) );
        pin->SetPosition( absPos );
        aOuterBlock->AddPin( pin );
        if( aView )
            aView->Add( pin );
    }

    // Keep raw SHEET_NAME and SHEET_FILENAME hidden so our custom stacked xN painter is clean
    if( SCH_FIELD* fName = aOuterBlock->GetField( FIELD_T::SHEET_NAME ) )
    {
        fName->SetText( FromUtf8( aSpec.module_name ) );
        fName->SetVisible( false );
    }
    if( SCH_FIELD* fFile = aOuterBlock->GetField( FIELD_T::SHEET_FILENAME ) )
        fFile->SetVisible( false );
}

void RebuildWrapperScreenContents( SCH_EDIT_FRAME*                       aFrame,
                                   SCH_SHEET*                            aOuterBlock,
                                   SCH_SCREEN*                           aWrapperScreen,
                                   SCH_SCREEN*                           aTemplateScreen,
                                   const lixteen::sch::RepeatModuleSpec& aSpec )
{
    if( !aFrame || !aOuterBlock || !aWrapperScreen || !aTemplateScreen )
        return;

    ClearScreenItems( aWrapperScreen );

    const SCHEMATIC_SETTINGS&            settings = aFrame->Schematic().Settings();
    const lixteen::sch::PlannedWrapperLayout plan = lixteen::sch::PlanWrapperSheetLayout( aSpec );
    const wxString relTemplate = ComputeRelativeSheetPath(
            aWrapperScreen->GetFileName(), aTemplateScreen->GetFileName() );

    for( const auto& cs : plan.child_sheets )
    {
        auto* child = new SCH_SHEET( aOuterBlock,
                                     VECTOR2I( static_cast<int>( cs.x ), static_cast<int>( cs.y ) ),
                                     VECTOR2I( static_cast<int>( cs.w ), static_cast<int>( cs.h ) ) );
        child->GetField( FIELD_T::SHEET_NAME )->SetText( FromUtf8( cs.sheet_name ) );
        child->GetField( FIELD_T::SHEET_FILENAME )->SetText( relTemplate );
        child->SetScreen( aTemplateScreen );
        child->SetBorderWidth( schIUScale.MilsToIU( 10 ) );

        SetHiddenSheetField( child, lixteen::sch::kFieldModuleKind,
                             FromUtf8( lixteen::sch::kModuleKindRepeatChannel ) );
        SetHiddenSheetField( child, lixteen::sch::kFieldChannelIndex,
                             wxString::Format( wxS( "%d" ), cs.channel_ordinal + 1 ) );

        for( const auto& pp : cs.pins )
        {
            const VECTOR2I pPos( static_cast<int>( pp.x_iu ), static_cast<int>( pp.y_iu ) );
            auto*          sp = new SCH_SHEET_PIN( child, pPos,
                                                   EscapeString( FromUtf8( pp.pin_name ), CTX_NETNAME ) );
            sp->SetSide( pp.side == lixteen::sch::ModulePortSide::Right ? SHEET_SIDE::RIGHT : SHEET_SIDE::LEFT );
            sp->SetShape( pp.side == lixteen::sch::ModulePortSide::Right ? L_OUTPUT : L_INPUT );
            sp->SetTextSize( VECTOR2I( settings.m_DefaultTextSize, settings.m_DefaultTextSize ) );
            sp->SetPosition( pPos );
            child->AddPin( sp );
        }

        aWrapperScreen->Append( child );
    }

    for( const auto& w : plan.wires )
    {
        auto* line = new SCH_LINE( VECTOR2I( static_cast<int>( w.x1 ), static_cast<int>( w.y1 ) ),
                                   w.is_bus ? LAYER_BUS : LAYER_WIRE );
        line->SetEndPoint( VECTOR2I( static_cast<int>( w.x2 ), static_cast<int>( w.y2 ) ) );
        line->SetParent( &aFrame->Schematic() );
        aWrapperScreen->Append( line );
    }

    for( const auto& be : plan.bus_entries )
    {
        auto* entry = new SCH_BUS_WIRE_ENTRY( VECTOR2I( static_cast<int>( be.x ), static_cast<int>( be.y ) ) );
        entry->SetSize( VECTOR2I( static_cast<int>( be.dx ), static_cast<int>( be.dy ) ) );
        aWrapperScreen->Append( entry );
    }

    for( const auto& l : plan.labels )
    {
        const VECTOR2I pos( static_cast<int>( l.x ), static_cast<int>( l.y ) );
        const wxString txt = EscapeString( FromUtf8( l.text ), CTX_NETNAME );
        if( l.is_hier )
        {
            auto* hl = new SCH_HIERLABEL( pos, txt );
            hl->SetShape( L_BIDI );
            hl->SetParent( aWrapperScreen );
            hl->SetTextSize( VECTOR2I( settings.m_DefaultTextSize, settings.m_DefaultTextSize ) );
            hl->SetSpinStyle( IntToSpinStyle( l.spin_style ) );
            aWrapperScreen->Append( hl );
        }
        else
        {
            auto* gl = new SCH_LABEL( pos, txt );
            gl->SetParent( aWrapperScreen );
            gl->SetTextSize( VECTOR2I( settings.m_DefaultTextSize, settings.m_DefaultTextSize ) );
            gl->SetSpinStyle( IntToSpinStyle( l.spin_style ) );
            aWrapperScreen->Append( gl );
        }
    }

    aWrapperScreen->SetContentModified( true );
}

void AnnotateRepeatModuleChannels( SCH_EDIT_FRAME*                       aFrame,
                                   SCH_SHEET*                            aOuterBlock,
                                   SCH_SCREEN*                           aTemplateScreen,
                                   const lixteen::sch::RepeatModuleSpec& aSpec )
{
    if( !aFrame || !aOuterBlock || !aTemplateScreen )
        return;

    SCHEMATIC& schematic = aFrame->Schematic();
    schematic.RefreshHierarchy();

    // 1. Collect all references used outside aOuterBlock so we never collide
    std::set<std::string> reservedRefs;
    const SCH_SHEET_LIST  hierarchy = schematic.Hierarchy();

    std::vector<std::pair<int, SCH_SHEET_PATH>> channelPaths;
    for( const SCH_SHEET_PATH& path : hierarchy )
    {
        if( PathContainsSheet( path, aOuterBlock ) )
        {
            const SCH_SHEET* last = path.Last();
            if( lixteen::sch_mod::IsRepeatModuleChannel( last ) )
            {
                const int ord = ParseIntOr(
                        GetSheetFieldStr( last, lixteen::sch::kFieldChannelIndex ), 1 );
                channelPaths.emplace_back( ord, path );
            }
            continue;
        }

        SCH_SCREEN* scr = path.LastScreen();
        if( !scr )
            continue;
        for( SCH_ITEM* it : scr->Items().OfType( SCH_SYMBOL_T ) )
        {
            auto* sym = static_cast<SCH_SYMBOL*>( it );
            if( !sym || sym->IsPower() )
                continue;
            const std::string ref = ToUtf8( sym->GetRef( &path, false ) );
            if( !ref.empty() && ref.find( '?' ) == std::string::npos )
                reservedRefs.insert( ref );
        }
    }

    std::sort( channelPaths.begin(), channelPaths.end(),
               []( const auto& a, const auto& b ) { return a.first < b.first; } );

    // 2. Collect and deterministically order non-power symbols in templateScreen by (prefix, num, y, x)
    struct TplSymInfo
    {
        SCH_SYMBOL* sym = nullptr;
        std::string prefix;
        int         orig_num = 1;
        int         slot_in_prefix = 1;
        int         count_in_prefix = 1;
    };

    std::vector<TplSymInfo> tplSyms;
    for( SCH_ITEM* it : aTemplateScreen->Items().OfType( SCH_SYMBOL_T ) )
    {
        auto* sym = static_cast<SCH_SYMBOL*>( it );
        if( !sym || sym->IsPower() )
            continue;
        const std::string rawRef = GetSymFieldUtf8( sym, FIELD_T::REFERENCE );
        auto [pfx, num]          = lixteen::sch::SplitRefPrefixAndNumber( rawRef );
        tplSyms.push_back( { sym, pfx, num, 1, 1 } );
    }

    std::sort( tplSyms.begin(), tplSyms.end(), []( const TplSymInfo& a, const TplSymInfo& b )
    {
        if( a.prefix != b.prefix )
            return a.prefix < b.prefix;
        if( a.orig_num != b.orig_num )
            return a.orig_num < b.orig_num;
        const VECTOR2I pa = a.sym->GetPosition();
        const VECTOR2I pb = b.sym->GetPosition();
        if( pa.y != pb.y )
            return pa.y < pb.y;
        return pa.x < pb.x;
    } );

    std::map<std::string, int> prefixTotals;
    for( const auto& ts : tplSyms )
        ++prefixTotals[ts.prefix];

    std::map<std::string, int> prefixCursor;
    for( auto& ts : tplSyms )
    {
        ts.slot_in_prefix  = ++prefixCursor[ts.prefix];
        ts.count_in_prefix = prefixTotals[ts.prefix];
    }

    // 3. Assign per-channel RefDes on every channel sheet path
    std::set<std::string> usedRefs = reservedRefs;
    for( size_t chIdx = 0; chIdx < channelPaths.size(); ++chIdx )
    {
        const SCH_SHEET_PATH& chPath = channelPaths[chIdx].second;
        for( const auto& ts : tplSyms )
        {
            const std::string ref = lixteen::sch::ComputeChannelRefDes(
                    ts.prefix, ts.slot_in_prefix, ts.count_in_prefix,
                    static_cast<int>( chIdx ), aSpec.start_index, aSpec.ref_rule, usedRefs );
            usedRefs.insert( ref );
            ts.sym->SetRef( &chPath, FromUtf8( ref ) );
        }
    }

    schematic.Hierarchy().AnnotatePowerSymbols();
    aTemplateScreen->SetContentModified( true );
}

std::vector<SCH_SHEET*> FindAllRepeatModuleBlocks( SCHEMATIC& aSchematic )
{
    std::vector<SCH_SHEET*>     result;
    std::set<const SCH_SHEET*>  seen;
    std::set<const SCH_SCREEN*> visited;

    for( const SCH_SHEET_PATH& path : aSchematic.Hierarchy() )
    {
        SCH_SCREEN* scr = path.LastScreen();
        if( !scr || !visited.insert( scr ).second )
            continue;
        for( SCH_ITEM* it : scr->Items().OfType( SCH_SHEET_T ) )
        {
            auto* sh = static_cast<SCH_SHEET*>( it );
            if( lixteen::sch_mod::IsRepeatModuleBlock( sh ) && seen.insert( sh ).second )
                result.push_back( sh );
        }
    }
    return result;
}

bool UnpackRepeatModuleToFlatOnCurrentSheet( SCH_EDIT_FRAME* aFrame,
                                             TOOL_MANAGER*   aToolMgr,
                                             SCH_SHEET*      aOuterBlock )
{
    if( !aFrame || !aOuterBlock )
        return false;

    SCH_SCREEN* curScreen = aFrame->GetScreen();
    SCH_SHEET*  firstCh   = lixteen::sch_mod::FindFirstChannelSheet( aOuterBlock );
    SCH_SCREEN* tplScreen = firstCh ? firstCh->GetScreen() : nullptr;
    if( !curScreen || !tplScreen )
        return false;

    lixteen::sch::RepeatModuleSpec spec;
    if( !lixteen::sch_mod::ReadRepeatModuleSpec( aOuterBlock, spec ) )
        return false;

    // Gather template items & compute template bbox
    std::vector<SCH_ITEM*> tplItems;
    BOX2I                  tplBox;
    bool                   hasBox = false;
    for( SCH_ITEM* it : tplScreen->Items() )
    {
        if( !it || it->Type() == SCH_MARKER_T )
            continue;
        tplItems.push_back( it );
        if( !hasBox )
        {
            tplBox = it->GetBoundingBox();
            hasBox = true;
        }
        else
        {
            tplBox.Merge( it->GetBoundingBox() );
        }
    }
    if( tplItems.empty() )
        return false;

    // Collect existing refs outside this block
    std::set<std::string> usedRefs;
    for( const SCH_SHEET_PATH& path : aFrame->Schematic().Hierarchy() )
    {
        if( PathContainsSheet( path, aOuterBlock ) )
            continue;
        SCH_SCREEN* scr = path.LastScreen();
        if( !scr )
            continue;
        for( SCH_ITEM* it : scr->Items().OfType( SCH_SYMBOL_T ) )
        {
            auto* sym = static_cast<SCH_SYMBOL*>( it );
            if( sym && !sym->IsPower() )
                usedRefs.insert( ToUtf8( sym->GetRef( &path, false ) ) );
        }
    }

    // Pre-index template symbol prefix slots
    std::map<const SCH_SYMBOL*, std::tuple<std::string, int, int>> symSlots;
    std::vector<const SCH_SYMBOL*>                                 nonPwrSyms;
    for( SCH_ITEM* it : tplItems )
    {
        if( it->Type() == SCH_SYMBOL_T )
        {
            auto* sym = static_cast<const SCH_SYMBOL*>( it );
            if( !sym->IsPower() )
                nonPwrSyms.push_back( sym );
        }
    }
    std::map<std::string, int> pfxCounts;
    for( const SCH_SYMBOL* s : nonPwrSyms )
        ++pfxCounts[lixteen::sch::SplitRefPrefixAndNumber( GetSymFieldUtf8( s, FIELD_T::REFERENCE ) ).first];
    std::map<std::string, int> pfxCur;
    for( const SCH_SYMBOL* s : nonPwrSyms )
    {
        const std::string pfx = lixteen::sch::SplitRefPrefixAndNumber( GetSymFieldUtf8( s, FIELD_T::REFERENCE ) ).first;
        symSlots[s]           = { pfx, ++pfxCur[pfx], pfxCounts[pfx] };
    }

    const int     n        = std::clamp( spec.repeat_count, 1, 64 );
    const int     cols     = ( n <= 2 ) ? n : ( n <= 6 ? 2 : ( n <= 12 ? 3 : 4 ) );
    const int64_t stepX    = Snap100Mil( static_cast<int64_t>( tplBox.GetWidth() ) + 8 * lixteen::sch::kSchGrid100MilIU );
    const int64_t stepY    = Snap100Mil( static_cast<int64_t>( tplBox.GetHeight() ) + 8 * lixteen::sch::kSchGrid100MilIU );
    const VECTOR2I basePos = aOuterBlock->GetPosition();
    const SCH_SHEET_PATH& curPath = aFrame->GetCurrentSheet();

    SCH_COMMIT commit( aToolMgr );
    if( aToolMgr )
        aToolMgr->RunAction( ACTIONS::selectionClear );

    for( int k = 0; k < n; ++k )
    {
        const int      r = k / cols;
        const int      c = k % cols;
        const VECTOR2I delta(
                static_cast<int>( Snap100Mil( basePos.x + c * stepX - tplBox.GetX() ) ),
                static_cast<int>( Snap100Mil( basePos.y + r * stepY - tplBox.GetY() ) ) );

        auto* grp = new SCH_GROUP( curScreen );
        grp->SetName( FromUtf8( spec.module_name + "_CH" + std::to_string( spec.start_index + k ) ) );

        for( SCH_ITEM* src : tplItems )
        {
            SCH_ITEM* created = nullptr;
            if( src->Type() == SCH_HIER_LABEL_T )
            {
                // Convert hierarchical port back to per-channel global SCH_LABEL
                const auto*       hl      = static_cast<const SCH_HIERLABEL*>( src );
                const std::string base    = ToUtf8( UnescapeString( hl->GetText() ) );
                const std::string chNet   = lixteen::sch::FormatChannelNetName(
                        base, spec.net_suffix, spec.start_index, k );
                auto* lbl = new SCH_LABEL( hl->GetPosition() + delta,
                                           EscapeString( FromUtf8( chNet ), CTX_NETNAME ) );
                lbl->SetParent( curScreen );
                lbl->SetTextSize( hl->GetTextSize() );
                lbl->SetSpinStyle( hl->GetSpinStyle() );
                created = lbl;
            }
            else if( src->Type() == SCH_GLOBAL_LABEL_T )
            {
                const auto* gl  = static_cast<const SCH_GLOBALLABEL*>( src );
                auto*       lbl = new SCH_LABEL( gl->GetPosition() + delta, gl->GetText() );
                lbl->SetParent( curScreen );
                lbl->SetTextSize( gl->GetTextSize() );
                lbl->SetSpinStyle( gl->GetSpinStyle() );
                created = lbl;
            }
            else
            {
                SCH_ITEM* dup = src->Duplicate( IGNORE_PARENT_GROUP );
                if( !dup )
                    continue;
                dup->SetParent( curScreen );
                dup->Move( delta );
                if( dup->Type() == SCH_SYMBOL_T )
                {
                    auto* sym = static_cast<SCH_SYMBOL*>( dup );
                    auto  it  = symSlots.find( static_cast<const SCH_SYMBOL*>( src ) );
                    if( !sym->IsPower() && it != symSlots.end() )
                    {
                        const auto& [pfx, slot, cnt] = it->second;
                        const std::string ref = lixteen::sch::ComputeChannelRefDes(
                                pfx, slot, cnt, k, spec.start_index, spec.ref_rule, usedRefs );
                        usedRefs.insert( ref );
                        sym->SetRef( &curPath, FromUtf8( ref ) );
                    }
                }
                created = dup;
            }

            if( created )
            {
                aFrame->AddToScreen( created, curScreen );
                commit.Added( created, curScreen );
                grp->AddItem( created );
            }
        }

        aFrame->AddToScreen( grp, curScreen );
        commit.Added( grp, curScreen );
    }

    // Remove the outer xN block
    aFrame->RemoveFromScreen( aOuterBlock, curScreen );
    commit.Removed( aOuterBlock, curScreen );

    aFrame->Schematic().RefreshHierarchy();
    aFrame->RecalculateConnections( &commit, GLOBAL_CLEANUP );
    commit.Push( FromUtf8( "展开复用模块为平铺电路：" + spec.module_name ) );
    aFrame->RefreshNetNavigator();
    if( aFrame->GetCanvas() )
        aFrame->GetCanvas()->Refresh();

    aFrame->SetStatusText( wxString::Format(
            FromUtf8( "已展开模块 %s 为 %d 路独立平铺电路（支持 Ctrl+Z 一键撤销）" ),
            FromUtf8( spec.module_name ), n ) );
    return true;
}

} // namespace


namespace lixteen::sch_mod
{

bool IsRepeatModuleBlock( const SCH_SHEET* aSheet )
{
    return aSheet && GetSheetFieldStr( aSheet, lixteen::sch::kFieldModuleKind )
                             == FromUtf8( lixteen::sch::kModuleKindRepeatBlock );
}


bool IsRepeatModuleChannel( const SCH_SHEET* aSheet )
{
    return aSheet && GetSheetFieldStr( aSheet, lixteen::sch::kFieldModuleKind )
                             == FromUtf8( lixteen::sch::kModuleKindRepeatChannel );
}


bool ReadRepeatModuleSpec( const SCH_SHEET* aSheet, lixteen::sch::RepeatModuleSpec& aOut )
{
    if( !IsRepeatModuleBlock( aSheet ) )
        return false;

    aOut.module_name = ToUtf8( GetSheetFieldStr( aSheet, lixteen::sch::kFieldModuleName ) );
    if( aOut.module_name.empty() )
        aOut.module_name = ToUtf8( aSheet->GetName() );
    aOut.repeat_count      = std::clamp( ParseIntOr( GetSheetFieldStr( aSheet, lixteen::sch::kFieldRepeatCount ), 1 ), 1, 64 );
    aOut.start_index       = ParseIntOr( GetSheetFieldStr( aSheet, lixteen::sch::kFieldStartIndex ), 1 );
    aOut.ref_rule          = lixteen::sch::ParseRefRule( ToUtf8( GetSheetFieldStr( aSheet, lixteen::sch::kFieldRefRule ) ) );
    aOut.net_suffix        = lixteen::sch::ParseNetSuffix( ToUtf8( GetSheetFieldStr( aSheet, lixteen::sch::kFieldNetSuffix ) ) );
    aOut.parts_per_channel = ParseIntOr( GetSheetFieldStr( aSheet, lixteen::sch::kFieldPartsPerCh ), 0 );
    aOut.template_rel_file = ToUtf8( GetSheetFieldStr( aSheet, lixteen::sch::kFieldTemplateFile ) );
    aOut.ports             = lixteen::sch::ParsePortSpecs( ToUtf8( GetSheetFieldStr( aSheet, lixteen::sch::kFieldPortSpec ) ) );
    return true;
}


void WriteRepeatModuleSpec( SCH_SHEET* aSheet, const lixteen::sch::RepeatModuleSpec& aSpec )
{
    if( !aSheet )
        return;

    SetHiddenSheetField( aSheet, lixteen::sch::kFieldModuleKind, FromUtf8( lixteen::sch::kModuleKindRepeatBlock ) );
    SetHiddenSheetField( aSheet, lixteen::sch::kFieldModuleName, FromUtf8( aSpec.module_name ) );
    SetHiddenSheetField( aSheet, lixteen::sch::kFieldRepeatCount, wxString::Format( wxS( "%d" ), aSpec.repeat_count ) );
    SetHiddenSheetField( aSheet, lixteen::sch::kFieldStartIndex, wxString::Format( wxS( "%d" ), aSpec.start_index ) );
    SetHiddenSheetField( aSheet, lixteen::sch::kFieldRefRule, FromUtf8( lixteen::sch::RefRuleToString( aSpec.ref_rule ) ) );
    SetHiddenSheetField( aSheet, lixteen::sch::kFieldNetSuffix, FromUtf8( lixteen::sch::NetSuffixToString( aSpec.net_suffix ) ) );
    SetHiddenSheetField( aSheet, lixteen::sch::kFieldPartsPerCh, wxString::Format( wxS( "%d" ), aSpec.parts_per_channel ) );
    SetHiddenSheetField( aSheet, lixteen::sch::kFieldTemplateFile, FromUtf8( aSpec.template_rel_file ) );
    SetHiddenSheetField( aSheet, lixteen::sch::kFieldPortSpec, FromUtf8( lixteen::sch::SerializePortSpecs( aSpec.ports ) ) );
}


SCH_SHEET* FindFirstChannelSheet( const SCH_SHEET* aOuterBlock )
{
    if( !IsRepeatModuleBlock( aOuterBlock ) )
        return nullptr;
    SCH_SCREEN* wrapScreen = aOuterBlock->GetScreen();
    if( !wrapScreen )
        return nullptr;

    SCH_SHEET* best    = nullptr;
    int        bestOrd = 1000000;
    for( SCH_ITEM* it : wrapScreen->Items().OfType( SCH_SHEET_T ) )
    {
        auto* ch = static_cast<SCH_SHEET*>( it );
        if( !IsRepeatModuleChannel( ch ) )
            continue;
        const int ord = ParseIntOr( GetSheetFieldStr( ch, lixteen::sch::kFieldChannelIndex ), 999 );
        if( ord < bestOrd )
        {
            bestOrd = ord;
            best    = ch;
        }
    }
    return best;
}


lixteen::sch::ModuleConnectivityAudit RefreshRepeatModuleAuditFields(
        SCHEMATIC& aSchematic, SCH_SHEET* aOuterBlock )
{
    lixteen::sch::RepeatModuleSpec spec;
    if( !ReadRepeatModuleSpec( aOuterBlock, spec ) )
        return {};

    // Keep live non-power component count fresh whenever user edited inside template
    if( SCH_SHEET* ch1 = FindFirstChannelSheet( aOuterBlock ) )
    {
        if( SCH_SCREEN* tpl = ch1->GetScreen() )
        {
            spec.parts_per_channel = CountTemplateNonPowerSymbols( tpl );
            SetHiddenSheetField( aOuterBlock, lixteen::sch::kFieldPartsPerCh,
                                 wxString::Format( wxS( "%d" ), spec.parts_per_channel ) );
        }
    }

    const auto externalCounts = CollectExternalNetUseCounts( aSchematic, aOuterBlock );
    const auto audit          = lixteen::sch::AuditModuleConnectivity( spec, externalCounts );

    SetHiddenSheetField( aOuterBlock, lixteen::sch::kFieldMissingCount,
                         wxString::Format( wxS( "%zu" ), audit.missing_nets.size() ) );
    SetHiddenSheetField( aOuterBlock, lixteen::sch::kFieldMissingSummary, FromUtf8( audit.summary_zh ) );
    return audit;
}


void RefreshAllRepeatModuleAuditFields( SCHEMATIC& aSchematic )
{
    for( SCH_SHEET* sh : FindAllRepeatModuleBlocks( aSchematic ) )
        RefreshRepeatModuleAuditFields( aSchematic, sh );
}


int TestLixteenRepeatModulesInErc( SCHEMATIC* aSchematic )
{
    if( !aSchematic )
        return 0;

    int                        errCount = 0;
    std::set<const SCH_SCREEN*> visited;

    for( const SCH_SHEET_PATH& path : aSchematic->Hierarchy() )
    {
        SCH_SCREEN* scr = path.LastScreen();
        if( !scr || !visited.insert( scr ).second )
            continue;

        for( SCH_ITEM* it : scr->Items().OfType( SCH_SHEET_T ) )
        {
            auto* sh = static_cast<SCH_SHEET*>( it );
            if( !IsRepeatModuleBlock( sh ) )
                continue;

            lixteen::sch::RepeatModuleSpec spec;
            ReadRepeatModuleSpec( sh, spec );
            const auto audit = RefreshRepeatModuleAuditFields( *aSchematic, sh );

            for( const auto& miss : audit.missing_nets )
            {
                VECTOR2I markerPos = sh->GetPosition();
                // Snap marker cleanly onto the matching bus port pin if found
                const wxString wantPin = FromUtf8( lixteen::sch::FormatBusVectorLabel(
                        miss.port_base, spec.net_suffix, spec.start_index, spec.repeat_count ) );
                for( SCH_SHEET_PIN* pin : sh->GetPins() )
                {
                    if( pin && UnescapeString( pin->GetText() ) == wantPin )
                    {
                        markerPos = pin->GetPosition();
                        break;
                    }
                }

                auto ercItem = ERC_ITEM::Create( ERCE_SINGLE_GLOBAL_LABEL );
                ercItem->SetErrorMessage( wxString::Format(
                        FromUtf8( "复用模块「%s」漏连：CH%d 的信号网络 %s 未连接到模块外部任何器件引脚" ),
                        FromUtf8( spec.module_name ), miss.channel_number, FromUtf8( miss.net_name ) ) );
                ercItem->SetItems( sh );

                auto* marker = new SCH_MARKER( std::move( ercItem ), markerPos );
                scr->Append( marker );
                ++errCount;
            }
        }
    }

    return errCount;
}

} // namespace lixteen::sch_mod


// ============================================================================
// SCH_EDIT_TOOL Handlers: Pack, Configure/Unpack, External Pin Fanout, Audit
// ============================================================================

int SCH_EDIT_TOOL::LixteenPackRepeatModule( const TOOL_EVENT& aEvent )
{
    SCH_SCREEN* curScreen = m_frame ? m_frame->GetScreen() : nullptr;
    if( !curScreen )
        return 0;

    const SCH_SELECTION& sel = m_selectionTool->GetSelection();

    // If the user selected an existing xN repeat block and pressed Ctrl+Alt+M, open its config!
    if( sel.GetSize() == 1 && sel.Front()->Type() == SCH_SHEET_T
        && lixteen::sch_mod::IsRepeatModuleBlock( static_cast<SCH_SHEET*>( sel.Front() ) ) )
    {
        return LixteenConfigRepeatModule( aEvent );
    }

    // Collect top-level selected items (skipping children whose parent is also selected)
    std::vector<SCH_ITEM*> sourceItems;
    for( EDA_ITEM* edaIt : sel )
    {
        auto* it = dynamic_cast<SCH_ITEM*>( edaIt );
        if( !it )
            continue;
        if( it->Type() == SCH_FIELD_T || it->Type() == SCH_PIN_T || it->Type() == SCH_SHEET_PIN_T
            || it->Type() == SCH_MARKER_T || it->Type() == SCH_SHEET_T )
            continue;
        if( it->GetParent() && it->GetParent()->IsSelected() )
            continue;
        sourceItems.push_back( it );
    }

    if( sourceItems.empty() )
    {
        m_frame->SetStatusText( FromUtf8( "请先框选一路要复用的电路（器件与连线），再按 Ctrl+Alt+M 打包为折叠模块" ) );
        return 0;
    }

    // Compute bounding box and collect candidate labels / power symbols
    BOX2I selBox;
    bool  hasBox      = false;
    int   nonPwrCount = 0;
    for( SCH_ITEM* it : sourceItems )
    {
        const BOX2I b = it->GetBoundingBox();
        if( !hasBox )
        {
            selBox = b;
            hasBox = true;
        }
        else
        {
            selBox.Merge( b );
        }
        if( it->Type() == SCH_SYMBOL_T && !static_cast<SCH_SYMBOL*>( it )->IsPower() )
            ++nonPwrCount;
    }

    if( nonPwrCount == 0 && sourceItems.size() < 2 )
    {
        m_frame->SetStatusText( FromUtf8( "请至少选中 1 个电路器件或完整子电路后再打包为复用模块" ) );
        return 0;
    }

    const int midX = selBox.Centre().x;
    struct RawPortCandidate
    {
        std::string                   base;
        std::string                   orig;
        lixteen::sch::ModulePortRole  role;
        lixteen::sch::ModulePortSide  side;
        bool                          is_power = false;
        int                           y_pos    = 0;
    };

    std::vector<RawPortCandidate> candidates;
    std::set<std::string>         seenBases;
    lixteen::sch::ModuleNetSuffix detectedSuffix = lixteen::sch::ModuleNetSuffix::Underscore;
    bool                          hasDetectedSfx = false;

    for( SCH_ITEM* it : sourceItems )
    {
        if( it->Type() == SCH_LABEL_T || it->Type() == SCH_GLOBAL_LABEL_T || it->Type() == SCH_HIER_LABEL_T )
        {
            const auto*       lbl = static_cast<const SCH_LABEL_BASE*>( it );
            const std::string raw = ToUtf8( UnescapeString( lbl->GetText() ) );
            if( raw.empty() )
                continue;
            const auto role = lixteen::sch::ClassifyPortNetRole( raw, false );
            lixteen::sch::ModuleNetSuffix sfx = lixteen::sch::ModuleNetSuffix::Underscore;
            const std::string base = ( role == lixteen::sch::ModulePortRole::PerChannel )
                                             ? lixteen::sch::ExtractPortBaseAndSuffix( raw, &sfx )
                                             : raw;
            if( role == lixteen::sch::ModulePortRole::PerChannel && !hasDetectedSfx )
            {
                detectedSuffix = sfx;
                hasDetectedSfx = true;
            }
            if( seenBases.insert( base ).second )
            {
                const auto side = ( lbl->GetPosition().x < midX )
                                          ? lixteen::sch::ModulePortSide::Left
                                          : lixteen::sch::ModulePortSide::Right;
                candidates.push_back( { base, raw, role, side, false, lbl->GetPosition().y } );
            }
        }
        else if( it->Type() == SCH_SYMBOL_T )
        {
            const auto* sym = static_cast<const SCH_SYMBOL*>( it );
            if( sym->IsPower() )
            {
                const std::string val = GetSymFieldUtf8( sym, FIELD_T::VALUE );
                if( !val.empty() && seenBases.insert( val ).second )
                {
                    candidates.push_back( { val, val, lixteen::sch::ModulePortRole::Shared,
                                            lixteen::sch::ModulePortSide::Left, true, sym->GetPosition().y } );
                }
            }
        }
    }

    std::sort( candidates.begin(), candidates.end(), []( const RawPortCandidate& a, const RawPortCandidate& b )
    {
        if( a.role != b.role )
            return static_cast<int>( a.role ) < static_cast<int>( b.role );
        if( a.side != b.side )
            return static_cast<int>( a.side ) < static_cast<int>( b.side );
        return a.y_pos < b.y_pos;
    } );

    lixteen::sch::RepeatModuleSpec spec;
    spec.module_name       = "MOD_DRV";
    spec.repeat_count      = 4;
    spec.start_index       = 1;
    spec.ref_rule          = lixteen::sch::ModuleRefRule::Ch100;
    spec.net_suffix        = detectedSuffix;
    spec.parts_per_channel = nonPwrCount;
    for( const auto& c : candidates )
        spec.ports.push_back( { c.base, c.orig, c.role, c.side, c.is_power } );

    lixteen::sch_ui::RepeatModuleDialogAction dlgAction = lixteen::sch_ui::RepeatModuleDialogAction::Cancel;
    RunMainStack( [&]()
    {
        dlgAction = lixteen::sch_ui::ShowRepeatModuleDialog( m_frame, spec, false, nullptr );
    } );

    if( dlgAction != lixteen::sch_ui::RepeatModuleDialogAction::Apply )
        return 0;

    // Resolve paths inside <projectDir>/lixteen_modules/
    wxFileName curFileFn( curScreen->GetFileName() );
    wxString   baseDir = curFileFn.GetPath();
    if( baseDir.IsEmpty() )
        baseDir = m_frame->Prj().GetProjectPath();
    wxFileName modDirFn( baseDir, wxS( "lixteen_modules" ) );
    const wxString modDir = modDirFn.GetFullPath();
    if( !wxDirExists( modDir ) )
        wxFileName::Mkdir( modDir, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL );

    const std::string slug            = lixteen::sch::SanitizeModuleSlug( spec.module_name );
    const wxString    templateAbsPath = MakeUniqueFilePath( modDir, slug, wxEmptyString );
    const wxString    wrapperAbsPath  = MakeUniqueFilePath( modDir, slug, wxS( "__m" ) );
    spec.template_rel_file            = ToUtf8( ComputeRelativeSheetPath( curScreen->GetFileName(), templateAbsPath ) );

    // Build lookup from label raw/base name -> chosen port policy
    std::map<std::string, lixteen::sch::ModulePortSpec> portByOrig;
    std::map<std::string, lixteen::sch::ModulePortSpec> portByBase;
    for( const auto& p : spec.ports )
    {
        portByOrig[p.original_label] = p;
        portByBase[p.base_name]      = p;
    }

    // 1. Create single reusable internal template SCH_SCREEN
    auto* templateScreen = new SCH_SCREEN( &m_frame->Schematic() );
    templateScreen->SetFileName( templateAbsPath );
    templateScreen->SetPageSettings( curScreen->GetPageSettings() );
    templateScreen->SetTitleBlock( curScreen->GetTitleBlock() );

    const VECTOR2I tplOffset(
            static_cast<int>( Snap100Mil( schIUScale.mmToIU( 80.0 ) - selBox.GetX() ) ),
            static_cast<int>( Snap100Mil( schIUScale.mmToIU( 60.0 ) - selBox.GetY() ) ) );

    for( SCH_ITEM* src : sourceItems )
    {
        if( src->Type() == SCH_LABEL_T || src->Type() == SCH_GLOBAL_LABEL_T || src->Type() == SCH_HIER_LABEL_T )
        {
            const auto*       lbl = static_cast<const SCH_LABEL_BASE*>( src );
            const std::string raw = ToUtf8( UnescapeString( lbl->GetText() ) );
            const std::string det = lixteen::sch::ExtractPortBaseAndSuffix( raw );
            const lixteen::sch::ModulePortSpec* pSpec = nullptr;
            if( auto it = portByOrig.find( raw ); it != portByOrig.end() )
                pSpec = &it->second;
            else if( auto it2 = portByBase.find( det ); it2 != portByBase.end() )
                pSpec = &it2->second;
            else if( auto it3 = portByBase.find( raw ); it3 != portByBase.end() )
                pSpec = &it3->second;

            const VECTOR2I newPos = lbl->GetPosition() + tplOffset;
            if( pSpec && pSpec->role == lixteen::sch::ModulePortRole::PerChannel )
            {
                auto* hl = new SCH_HIERLABEL(
                        newPos, EscapeString( FromUtf8( pSpec->base_name ), CTX_NETNAME ) );
                hl->SetShape( pSpec->side == lixteen::sch::ModulePortSide::Right ? L_OUTPUT : L_INPUT );
                hl->SetParent( templateScreen );
                hl->SetTextSize( lbl->GetTextSize() );
                hl->SetSpinStyle( lbl->GetSpinStyle() );
                templateScreen->Append( hl );
            }
            else if( pSpec && pSpec->role == lixteen::sch::ModulePortRole::Shared )
            {
                auto* gl = new SCH_GLOBALLABEL(
                        newPos, EscapeString( FromUtf8( pSpec->base_name ), CTX_NETNAME ) );
                gl->SetShape( L_BIDI );
                gl->SetParent( templateScreen );
                gl->SetTextSize( lbl->GetTextSize() );
                gl->SetSpinStyle( lbl->GetSpinStyle() );
                templateScreen->Append( gl );
            }
            else
            {
                auto* il = new SCH_LABEL( newPos, lbl->GetText() );
                il->SetParent( templateScreen );
                il->SetTextSize( lbl->GetTextSize() );
                il->SetSpinStyle( lbl->GetSpinStyle() );
                templateScreen->Append( il );
            }
            continue;
        }

        SCH_ITEM* dup = src->Duplicate( IGNORE_PARENT_GROUP );
        if( !dup )
            continue;
        dup->SetParent( templateScreen );
        dup->Move( tplOffset );
        templateScreen->Append( dup );
    }
    templateScreen->SetContentModified( true );

    // 2. Create auto-managed wrapper SCH_SCREEN & outer single compact xN SCH_SHEET
    auto* wrapperScreen = new SCH_SCREEN( &m_frame->Schematic() );
    wrapperScreen->SetFileName( wrapperAbsPath );
    wrapperScreen->SetPageSettings( curScreen->GetPageSettings() );
    wrapperScreen->SetTitleBlock( curScreen->GetTitleBlock() );

    const lixteen::sch::PlannedOuterBlock outerGeom = lixteen::sch::PlanOuterBlockGeometry( spec );
    const VECTOR2I outerPos(
            static_cast<int>( Snap100Mil( selBox.Centre().x - outerGeom.width_iu / 2 ) ),
            static_cast<int>( Snap100Mil( selBox.Centre().y - outerGeom.height_iu / 2 ) ) );

    auto* outerSheet = new SCH_SHEET( m_frame->GetCurrentSheet().Last(), outerPos,
                                      VECTOR2I( static_cast<int>( outerGeom.width_iu ),
                                                static_cast<int>( outerGeom.height_iu ) ) );
    outerSheet->GetField( FIELD_T::SHEET_NAME )->SetText( FromUtf8( spec.module_name ) );
    outerSheet->GetField( FIELD_T::SHEET_FILENAME )->SetText(
            ComputeRelativeSheetPath( curScreen->GetFileName(), wrapperAbsPath ) );
    outerSheet->SetScreen( wrapperScreen );
    outerSheet->SetBorderWidth( schIUScale.MilsToIU( 10 ) );

    lixteen::sch_mod::WriteRepeatModuleSpec( outerSheet, spec );
    RebuildWrapperScreenContents( m_frame, outerSheet, wrapperScreen, templateScreen, spec );
    RebuildOuterSheetPinsAndSize( outerSheet, spec, nullptr, m_frame->Schematic().Settings() );

    // 3. Atomic undoable swap on current sheet
    m_toolMgr->RunAction( ACTIONS::selectionClear );

    SCH_COMMIT commit( m_toolMgr );
    for( SCH_ITEM* src : sourceItems )
    {
        m_frame->RemoveFromScreen( src, curScreen );
        commit.Removed( src, curScreen );
    }

    m_frame->AddToScreen( outerSheet, curScreen );
    commit.Added( outerSheet, curScreen );

    AnnotateRepeatModuleChannels( m_frame, outerSheet, templateScreen, spec );
    m_frame->RecalculateConnections( &commit, GLOBAL_CLEANUP );
    const auto audit = lixteen::sch_mod::RefreshRepeatModuleAuditFields( m_frame->Schematic(), outerSheet );

    // Persist newly generated module sub-sheets so disk hierarchy is immediately consistent
    if( SCH_SHEET* ch1 = lixteen::sch_mod::FindFirstChannelSheet( outerSheet ) )
        SaveSubSheetToDisk( m_frame->Schematic(), ch1 );
    SaveSubSheetToDisk( m_frame->Schematic(), outerSheet );

    commit.Push( wxString::Format( FromUtf8( "打包为复用模块：%s (×%d)" ),
                                   FromUtf8( spec.module_name ), spec.repeat_count ) );
    m_frame->RefreshNetNavigator();
    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();

    m_frame->SetStatusText( wxString::Format(
            FromUtf8( "已折叠打包模块「%s」×%d 路（共 %d 颗器件 · %s · 双击模块可编辑内部电路 · Alt+Shift+W 一键挂接 MCU/端子）" ),
            FromUtf8( spec.module_name ), spec.repeat_count,
            spec.parts_per_channel * spec.repeat_count, FromUtf8( audit.summary_zh ) ) );
    return 0;
}


int SCH_EDIT_TOOL::LixteenConfigRepeatModule( const TOOL_EVENT& aEvent )
{
    if( !m_frame )
        return 0;

    SCH_SHEET* targetBlock = nullptr;
    const SCH_SELECTION& sel = m_selectionTool->GetSelection();
    if( sel.GetSize() == 1 && sel.Front()->Type() == SCH_SHEET_T
        && lixteen::sch_mod::IsRepeatModuleBlock( static_cast<SCH_SHEET*>( sel.Front() ) ) )
    {
        targetBlock = static_cast<SCH_SHEET*>( sel.Front() );
    }
    else
    {
        const auto allBlocks = FindAllRepeatModuleBlocks( m_frame->Schematic() );
        if( allBlocks.empty() )
        {
            m_frame->SetStatusText( FromUtf8( "当前工程暂无复用模块：请先框选电路按 Ctrl+Alt+M 打包为折叠模块" ) );
            return 0;
        }
        if( allBlocks.size() == 1 )
        {
            targetBlock = allBlocks.front();
        }
        else
        {
            wxArrayString choices;
            for( SCH_SHEET* sh : allBlocks )
            {
                lixteen::sch::RepeatModuleSpec sp;
                lixteen::sch_mod::ReadRepeatModuleSpec( sh, sp );
                choices.Add( wxString::Format( FromUtf8( "%s (×%d 路)" ),
                                               FromUtf8( sp.module_name ), sp.repeat_count ) );
            }
            int picked = -1;
            RunMainStack( [&]()
            {
                wxSingleChoiceDialog dlg( m_frame, FromUtf8( "选择要配置的复用模块：" ),
                                          FromUtf8( "复用模块管理" ), choices );
                if( dlg.ShowModal() == wxID_OK )
                    picked = dlg.GetSelection();
            } );
            if( picked < 0 || picked >= static_cast<int>( allBlocks.size() ) )
                return 0;
            targetBlock = allBlocks[static_cast<size_t>( picked )];
        }
    }

    lixteen::sch::RepeatModuleSpec spec;
    if( !lixteen::sch_mod::ReadRepeatModuleSpec( targetBlock, spec ) )
        return 0;

    const auto audit = lixteen::sch_mod::RefreshRepeatModuleAuditFields( m_frame->Schematic(), targetBlock );

    lixteen::sch_ui::RepeatModuleDialogAction action = lixteen::sch_ui::RepeatModuleDialogAction::Cancel;
    RunMainStack( [&]()
    {
        action = lixteen::sch_ui::ShowRepeatModuleDialog( m_frame, spec, true, &audit );
    } );

    if( action == lixteen::sch_ui::RepeatModuleDialogAction::Cancel )
        return 0;

    if( action == lixteen::sch_ui::RepeatModuleDialogAction::EnterInternal )
    {
        m_toolMgr->RunAction( ACTIONS::selectionClear );
        m_selectionTool->AddItemToSel( targetBlock );
        m_toolMgr->RunAction( SCH_ACTIONS::enterSheet );
        return 0;
    }

    if( action == lixteen::sch_ui::RepeatModuleDialogAction::UnpackToFlat )
    {
        UnpackRepeatModuleToFlatOnCurrentSheet( m_frame, m_toolMgr, targetBlock );
        return 0;
    }

    // Apply updated repeat count / ref rule / net suffix / port specs
    SCH_SHEET*  ch1       = lixteen::sch_mod::FindFirstChannelSheet( targetBlock );
    SCH_SCREEN* tplScreen = ch1 ? ch1->GetScreen() : nullptr;
    SCH_SCREEN* wrpScreen = targetBlock->GetScreen();
    if( !tplScreen || !wrpScreen )
        return 0;

    SCH_COMMIT commit( m_toolMgr );
    commit.Modify( targetBlock );

    lixteen::sch_mod::WriteRepeatModuleSpec( targetBlock, spec );
    RebuildWrapperScreenContents( m_frame, targetBlock, wrpScreen, tplScreen, spec );
    RebuildOuterSheetPinsAndSize( targetBlock, spec, getView(), m_frame->Schematic().Settings() );
    AnnotateRepeatModuleChannels( m_frame, targetBlock, tplScreen, spec );

    m_frame->RecalculateConnections( &commit, GLOBAL_CLEANUP );
    const auto newAudit = lixteen::sch_mod::RefreshRepeatModuleAuditFields( m_frame->Schematic(), targetBlock );
    SaveSubSheetToDisk( m_frame->Schematic(), targetBlock );
    if( SCH_SHEET* newCh1 = lixteen::sch_mod::FindFirstChannelSheet( targetBlock ) )
        SaveSubSheetToDisk( m_frame->Schematic(), newCh1 );

    if( getView() )
        getView()->Update( targetBlock );

    commit.Push( wxString::Format( FromUtf8( "更新复用模块：%s (×%d)" ),
                                   FromUtf8( spec.module_name ), spec.repeat_count ) );
    m_frame->RefreshNetNavigator();
    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();

    m_frame->SetStatusText( wxString::Format(
            FromUtf8( "已更新复用模块「%s」至 ×%d 路（共 %d 颗器件 · %s）" ),
            FromUtf8( spec.module_name ), spec.repeat_count,
            spec.parts_per_channel * spec.repeat_count, FromUtf8( newAudit.summary_zh ) ) );
    return 0;
}


int SCH_EDIT_TOOL::LixteenFanoutModuleToPins( const TOOL_EVENT& aEvent )
{
    if( !m_frame )
        return 0;

    SCH_SCREEN* curScreen = m_frame->GetScreen();
    if( !curScreen )
        return 0;

    // 1. Identify target external MCU / Connector symbol from selection
    SCH_SYMBOL* targetSym = nullptr;
    for( EDA_ITEM* it : m_selectionTool->GetSelection() )
    {
        if( !it )
            continue;
        if( it->Type() == SCH_SYMBOL_T )
        {
            auto* s = static_cast<SCH_SYMBOL*>( it );
            if( !s->IsPower() )
            {
                targetSym = s;
                break;
            }
        }
        else if( it->Type() == SCH_PIN_T && it->GetParent() && it->GetParent()->Type() == SCH_SYMBOL_T )
        {
            auto* s = static_cast<SCH_SYMBOL*>( it->GetParent() );
            if( !s->IsPower() )
            {
                targetSym = s;
                break;
            }
        }
    }

    if( !targetSym )
    {
        m_frame->SetStatusText( FromUtf8( "请先选中一个目标器件（如主控 MCU 或输出排针），再按 Alt+Shift+W 从复用模块批量挂接引脚" ) );
        return 0;
    }

    // 2. Collect all repeat module bus targets across the entire schematic
    const auto allBlocks = FindAllRepeatModuleBlocks( m_frame->Schematic() );
    std::vector<lixteen::sch_ui::ModuleFanoutTarget> targets;
    for( SCH_SHEET* blk : allBlocks )
    {
        lixteen::sch::RepeatModuleSpec sp;
        if( !lixteen::sch_mod::ReadRepeatModuleSpec( blk, sp ) )
            continue;

        const auto extCounts = CollectExternalNetUseCounts( m_frame->Schematic(), blk );
        for( const auto& p : sp.ports )
        {
            if( p.role != lixteen::sch::ModulePortRole::PerChannel )
                continue;
            lixteen::sch_ui::ModuleFanoutTarget t;
            t.outer_sheet  = blk;
            t.module_name  = sp.module_name;
            t.port_base    = p.base_name;
            t.repeat_count = sp.repeat_count;
            t.start_index  = sp.start_index;
            t.net_suffix   = sp.net_suffix;
            for( int k = 0; k < sp.repeat_count; ++k )
            {
                const std::string net = lixteen::sch::FormatChannelNetName(
                        p.base_name, sp.net_suffix, sp.start_index, k );
                auto it = extCounts.find( net );
                if( it != extCounts.end() && it->second > 0 )
                    t.connected_nets.insert( net );
                else
                    ++t.missing_count;
            }
            targets.push_back( std::move( t ) );
        }
    }

    if( targets.empty() )
    {
        m_frame->SetStatusText( FromUtf8( "当前工程未找到含独立通道总线的复用模块（请先用 Ctrl+Alt+M 打包复用模块）" ) );
        return 0;
    }

    // 3. Collect existing connected points on current sheet & enumerate target symbol's pins
    std::vector<VECTOR2I> connectedPts;
    for( const SCH_ITEM* it : curScreen->Items() )
    {
        if( !it )
            continue;
        if( it->Type() == SCH_LINE_T )
        {
            const auto* ln = static_cast<const SCH_LINE*>( it );
            if( ln->GetLayer() == LAYER_WIRE || ln->GetLayer() == LAYER_BUS )
            {
                connectedPts.push_back( ln->GetStartPoint() );
                connectedPts.push_back( ln->GetEndPoint() );
            }
        }
        else if( it->Type() == SCH_LABEL_T || it->Type() == SCH_GLOBAL_LABEL_T
                 || it->Type() == SCH_HIER_LABEL_T || it->Type() == SCH_NO_CONNECT_T )
        {
            connectedPts.push_back( it->GetPosition() );
        }
    }
    auto isPointConnected = [&]( const VECTOR2I& pt ) -> bool
    {
        for( const VECTOR2I& cp : connectedPts )
        {
            if( std::abs( cp.x - pt.x ) <= 2000 && std::abs( cp.y - pt.y ) <= 2000 )
                return true;
        }
        return false;
    };

    struct PinGeom
    {
        lixteen::sch_ui::ExternalPinCandidate ui;
        VECTOR2I                              tip;
        VECTOR2I                              dir; // unit outward direction (+/-1, 0) or (0, +/-1)
    };
    std::vector<PinGeom> allPins;
    const SCH_SHEET_PATH& curPath = m_frame->GetCurrentSheet();
    for( SCH_PIN* pin : targetSym->GetPins( &curPath ) )
    {
        if( !pin || !pin->IsVisible() )
            continue;
        if( pin->IsPower() || pin->GetType() == ELECTRICAL_PINTYPE::PT_POWER_IN
            || pin->GetType() == ELECTRICAL_PINTYPE::PT_POWER_OUT
            || pin->GetType() == ELECTRICAL_PINTYPE::PT_NC )
            continue;

        const VECTOR2I tip  = pin->GetPosition();
        const VECTOR2I root = pin->GetPinRoot();
        const VECTOR2I diff = tip - root;

        PinGeom pg;
        pg.tip = tip;
        if( std::abs( diff.x ) >= std::abs( diff.y ) )
        {
            if( diff.x >= 0 )
            {
                pg.dir     = VECTOR2I( 1, 0 );
                pg.ui.side = "right";
            }
            else
            {
                pg.dir     = VECTOR2I( -1, 0 );
                pg.ui.side = "left";
            }
        }
        else
        {
            if( diff.y >= 0 )
            {
                pg.dir     = VECTOR2I( 0, 1 );
                pg.ui.side = "bottom";
            }
            else
            {
                pg.dir     = VECTOR2I( 0, -1 );
                pg.ui.side = "top";
            }
        }
        pg.ui.pin_number        = ToUtf8( pin->GetNumber() );
        pg.ui.pin_name          = ToUtf8( pin->GetName() );
        pg.ui.already_connected = isPointConnected( tip );
        allPins.push_back( std::move( pg ) );
    }

    // Order pins cleanly: side order (right, left, bottom, top), then top-to-bottom / left-to-right
    auto sideRank = []( const std::string& s ) -> int
    {
        if( s == "right" ) return 0;
        if( s == "left" )  return 1;
        if( s == "bottom" ) return 2;
        return 3;
    };
    std::sort( allPins.begin(), allPins.end(), [&]( const PinGeom& a, const PinGeom& b )
    {
        const int ra = sideRank( a.ui.side );
        const int rb = sideRank( b.ui.side );
        if( ra != rb )
            return ra < rb;
        if( a.ui.side == "left" || a.ui.side == "right" )
            return a.tip.y < b.tip.y;
        return a.tip.x < b.tip.x;
    } );

    std::vector<lixteen::sch_ui::ExternalPinCandidate> uiPins;
    uiPins.reserve( allPins.size() );
    for( const auto& pg : allPins )
        uiPins.push_back( pg.ui );

    const std::string symRef = ToUtf8( targetSym->GetRef( &curPath, false ) );
    lixteen::sch_ui::ModuleFanoutDialogResult dlgRes;
    RunMainStack( [&]()
    {
        dlgRes = lixteen::sch_ui::ShowModuleFanoutDialog( m_frame, symRef, targets, uiPins );
    } );

    if( !dlgRes.confirmed || dlgRes.target_index < 0
        || dlgRes.target_index >= static_cast<int>( targets.size() ) )
        return 0;

    // Filter free pins identically to dialog
    std::vector<const PinGeom*> freePins;
    for( const auto& pg : allPins )
    {
        if( pg.ui.already_connected )
            continue;
        if( dlgRes.side_filter != "auto" && pg.ui.side != dlgRes.side_filter )
            continue;
        freePins.push_back( &pg );
    }

    const auto& chosenTarget = targets[static_cast<size_t>( dlgRes.target_index )];
    const auto  plan         = lixteen::sch::PlanExternalPinFanoutSequence(
            chosenTarget.port_base, chosenTarget.repeat_count, chosenTarget.start_index,
            chosenTarget.net_suffix, chosenTarget.connected_nets,
            dlgRes.only_missing, dlgRes.pin_step, dlgRes.reverse_order );

    if( plan.empty() || freePins.empty() )
    {
        m_frame->SetStatusText( FromUtf8( "未生成引线：目标通道均已连接或所选方位无空闲引脚" ) );
        return 0;
    }

    const int stubLenIU = static_cast<int>( Snap100Mil( schIUScale.mmToIU( dlgRes.stub_length_mm ) ) );
    const int gridG     = static_cast<int>( lixteen::sch::kSchGrid100MilIU );
    const SCHEMATIC_SETTINGS& settings = m_frame->Schematic().Settings();

    SCH_COMMIT commit( m_toolMgr );
    int        placed = 0;

    // Track per-side bus endpoints if draw_bus_spine is requested
    std::map<std::string, std::vector<VECTOR2I>> busTapEnds;

    for( const auto& fa : plan )
    {
        const int pinIdx = dlgRes.start_pin_index + fa.pin_slot_offset;
        if( pinIdx < 0 || pinIdx >= static_cast<int>( freePins.size() ) )
            break;

        const PinGeom* pg     = freePins[static_cast<size_t>( pinIdx )];
        const VECTOR2I p0     = pg->tip;
        const VECTOR2I p1     = p0 + VECTOR2I( pg->dir.x * stubLenIU, pg->dir.y * stubLenIU );

        auto* wire = new SCH_LINE( p0, LAYER_WIRE );
        wire->SetEndPoint( p1 );
        wire->SetParent( &m_frame->Schematic() );
        m_frame->AddToScreen( wire, curScreen );
        commit.Added( wire, curScreen );

        const VECTOR2I lblPos = dlgRes.draw_bus_spine
                                        ? ( p0 + VECTOR2I( pg->dir.x * gridG, pg->dir.y * gridG ) )
                                        : p1;
        auto* lbl = new SCH_LABEL( lblPos, EscapeString( FromUtf8( fa.net_name ), CTX_NETNAME ) );
        lbl->SetParent( curScreen );
        lbl->SetTextSize( VECTOR2I( settings.m_DefaultTextSize, settings.m_DefaultTextSize ) );
        if( pg->ui.side == "left" )
            lbl->SetSpinStyle( SPIN_STYLE::LEFT );
        else if( pg->ui.side == "right" )
            lbl->SetSpinStyle( SPIN_STYLE::RIGHT );
        else if( pg->ui.side == "top" )
            lbl->SetSpinStyle( SPIN_STYLE::UP );
        else
            lbl->SetSpinStyle( SPIN_STYLE::BOTTOM );
        m_frame->AddToScreen( lbl, curScreen );
        commit.Added( lbl, curScreen );

        if( dlgRes.draw_bus_spine && ( pg->ui.side == "left" || pg->ui.side == "right" ) )
        {
            const int      dx    = pg->dir.x * gridG;
            const VECTOR2I bEnd  = p1 + VECTOR2I( dx, -gridG );
            auto*          entry = new SCH_BUS_WIRE_ENTRY( p1 );
            entry->SetSize( bEnd - p1 );
            m_frame->AddToScreen( entry, curScreen );
            commit.Added( entry, curScreen );
            busTapEnds[pg->ui.side].push_back( bEnd );
        }

        ++placed;
    }

    // Draw clean vertical bus spine(s) + bus vector label if requested
    if( dlgRes.draw_bus_spine )
    {
        const std::string busText = lixteen::sch::FormatBusVectorLabel(
                chosenTarget.port_base, chosenTarget.net_suffix, chosenTarget.start_index, chosenTarget.repeat_count );
        for( const auto& [side, pts] : busTapEnds )
        {
            if( pts.size() < 2 )
                continue;
            int minY = pts[0].y, maxY = pts[0].y;
            const int bx = pts[0].x;
            for( const VECTOR2I& pt : pts )
            {
                minY = std::min( minY, pt.y );
                maxY = std::max( maxY, pt.y );
            }
            auto* bus = new SCH_LINE( VECTOR2I( bx, minY - gridG ), LAYER_BUS );
            bus->SetEndPoint( VECTOR2I( bx, maxY ) );
            bus->SetParent( &m_frame->Schematic() );
            m_frame->AddToScreen( bus, curScreen );
            commit.Added( bus, curScreen );

            auto* bLbl = new SCH_LABEL( VECTOR2I( bx, minY - gridG ),
                                        EscapeString( FromUtf8( busText ), CTX_NETNAME ) );
            bLbl->SetParent( curScreen );
            bLbl->SetTextSize( VECTOR2I( settings.m_DefaultTextSize, settings.m_DefaultTextSize ) );
            bLbl->SetSpinStyle( side == "left" ? SPIN_STYLE::LEFT : SPIN_STYLE::RIGHT );
            m_frame->AddToScreen( bLbl, curScreen );
            commit.Added( bLbl, curScreen );
        }
    }

    if( placed == 0 )
        return 0;

    m_frame->RecalculateConnections( &commit, GLOBAL_CLEANUP );
    lixteen::sch_mod::RefreshAllRepeatModuleAuditFields( m_frame->Schematic() );
    if( getView() && chosenTarget.outer_sheet )
        getView()->Update( chosenTarget.outer_sheet );

    commit.Push( wxString::Format( FromUtf8( "从模块 %s 批量挂接 %d 路引脚至 %s" ),
                                   FromUtf8( chosenTarget.module_name ), placed, FromUtf8( symRef ) ) );
    m_frame->RefreshNetNavigator();
    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();

    m_frame->SetStatusText( wxString::Format(
            FromUtf8( "已将模块「%s」的 %d 路 %s 信号批量挂接至 %s（防漏连状态已实时刷新）" ),
            FromUtf8( chosenTarget.module_name ), placed,
            FromUtf8( chosenTarget.port_base ), FromUtf8( symRef ) ) );
    return 0;
}


int SCH_EDIT_TOOL::LixteenAuditRepeatModules( const TOOL_EVENT& aEvent )
{
    if( !m_frame )
        return 0;

    const auto allBlocks = FindAllRepeatModuleBlocks( m_frame->Schematic() );
    if( allBlocks.empty() )
    {
        m_frame->SetStatusText( FromUtf8( "当前工程尚无复用模块：框选电路后按 Ctrl+Alt+M 即可一键折叠打包" ) );
        return 0;
    }

    std::ostringstream report;
    int                totalMissing = 0;

    for( SCH_SHEET* blk : allBlocks )
    {
        lixteen::sch::RepeatModuleSpec sp;
        lixteen::sch_mod::ReadRepeatModuleSpec( blk, sp );
        const auto audit = lixteen::sch_mod::RefreshRepeatModuleAuditFields( m_frame->Schematic(), blk );
        if( getView() )
            getView()->Update( blk );

        report << "• 模块「" << sp.module_name << "」 ×" << sp.repeat_count
               << " 路（每路 " << sp.parts_per_channel << " 器件，共 "
               << ( sp.parts_per_channel * sp.repeat_count ) << " 器件）："
               << audit.summary_zh << "\n";

        if( !audit.missing_nets.empty() )
        {
            totalMissing += static_cast<int>( audit.missing_nets.size() );
            report << "    漏连明细：";
            const size_t showN = std::min<size_t>( audit.missing_nets.size(), 12 );
            for( size_t i = 0; i < showN; ++i )
            {
                if( i > 0 )
                    report << "、";
                report << audit.missing_nets[i].net_name;
            }
            if( audit.missing_nets.size() > showN )
                report << " …等共 " << audit.missing_nets.size() << " 处";
            report << "\n";
        }
    }

    if( m_frame->GetCanvas() )
        m_frame->GetCanvas()->Refresh();

    if( totalMissing > 0 )
    {
        report << "\n提示：选中外部 MCU 或排针器件后按 Alt+Shift+W，勾选「仅补齐漏连」即可一键补齐全部缺口！";
        RunMainStack( [&]()
        {
            wxMessageBox( FromUtf8( report.str() ), FromUtf8( "复用模块防漏连体检 — 发现漏连" ),
                          wxOK | wxICON_WARNING, m_frame );
        } );
    }
    else
    {
        m_frame->SetStatusText( wxString::Format(
                FromUtf8( "✓ 全工程 %zu 个复用模块防漏连体检全部通过（100%% 闭环无漏连）" ),
                allBlocks.size() ) );
        RunMainStack( [&]()
        {
            wxMessageBox( FromUtf8( report.str() ), FromUtf8( "复用模块防漏连体检 — 全部闭环" ),
                          wxOK | wxICON_INFORMATION, m_frame );
        } );
    }

    return 0;
}
