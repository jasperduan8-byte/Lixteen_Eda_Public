/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2013 Jean-Pierre Charras, jp.charras at wanadoo.fr
 * Copyright (C) 2013 Wayne Stambaugh <stambaughw@gmail.com>
 * Copyright (C) 2013-2023 CERN (www.cern.ch)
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


#include <confirm.h>
#include <common.h>
#include <connection_graph.h>
#include <dialog_migrate_buses.h>
#include <dialog_symbol_remap.h>
#include <dialog_import_choose_project.h>
#include <eeschema_settings.h>
#include <id.h>
#include <kiface_base.h>
#include <kiplatform/app.h>
#include <kiplatform/ui.h>
#include <libraries/legacy_symbol_library.h>
#include <libraries/symbol_library_adapter.h>
#include <local_history.h>
#include <sch_symbol.h>
#include <set>
#include <lockfile.h>
#include <pgm_base.h>
#include <core/profile.h>
#include <project/project_file.h>
#include <project/project_local_settings.h>
#include <dialogs/dialog_sch_find.h>
#include <sch_painter.h>
#include <project_rescue.h>
#include <project_sch.h>
#include <dialog_HTML_reporter_base.h>
#include <import_proj_properties.h>
#include <io/common/plugin_common_choose_project.h>
#include <reporter.h>
#include <richio.h>
#include <sch_footprint_field_reconciler.h>
#include <sch_bus_entry.h>
#include <sch_commit.h>
#include <sch_edit_frame.h>
#include <sch_draw_panel.h>
#include <sch_io/kicad_legacy/sch_io_kicad_legacy.h>
#include <sch_file_versions.h>
#include <sch_label.h>
#include <sch_line.h>
#include <sch_sheet.h>
#include <sch_sheet_path.h>
#include <schematic.h>
#include <geometry/seg.h>
#include <settings/settings_manager.h>
#include <sim/simulator_frame.h>
#include <tool/actions.h>
#include <tool/tool_manager.h>
#include <tools/sch_editor_control.h>
#include <tools/sch_navigate_tool.h>
#include <trace_helpers.h>
#include <widgets/filedlg_import_non_kicad.h>
#include <widgets/kistatusbar.h>
#include <widgets/wx_infobar.h>
#include <wildcards_and_files_ext.h>
#include <local_history.h>
#include <drawing_sheet/ds_data_model.h>
#include <drawing_sheet/ds_proxy_view_item.h>
#include <sch_view.h>
#include <wx/file.h>
#include <wx/app.h>
#include <wx/dir.h>
#include <wx/ffile.h>
#include <wx/filedlg.h>
#include <wx/log.h>
#include <wx/richmsgdlg.h>
#include <wx/stdpaths.h>
#include <tools/sch_inspection_tool.h>
#include <tools/sch_selection_tool.h>
#include <paths.h>
#include <wx_filename.h>  // For ::ResolvePossibleSymlinks
#include <lixteen_load_status_bridge.h>
#include <widgets/wx_progress_reporters.h>
#include <widgets/wx_html_report_box.h>
#include <libraries/library_manager.h>
#include <libraries/library_table.h>
#include <sch_io/kicad_sexpr/sch_io_kicad_sexpr.h>
#include <lixteen_theme_bridge.h>
#include <lixteen/import/import_orchestrator.h>
#include <lixteen/workbench/messages_model.h>


namespace
{
class LIXTEEN_SCH_IMPORT_SILENT_PROGRESS : public PROGRESS_REPORTER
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

std::vector<lixteen::workbench::DiagnosticEntry> s_lastSchImportDiagnostics;

std::string LixteenSchToUtf8( const wxString& aStr )
{
    const wxScopedCharBuffer utf8 = aStr.ToUTF8();
    return utf8 ? std::string( utf8.data(), utf8.length() ) : std::string();
}

void LixteenRecordSchMessages( REPORTER& aReporter, lixteen::workbench::DiagnosticSeverity aDefaultSeverity )
{
    WX_STRING_REPORTER* strRep = dynamic_cast<WX_STRING_REPORTER*>( &aReporter );

    if( !strRep || !strRep->HasMessage() )
        return;

    wxString            text = strRep->GetMessages();
    wxArrayString       lines = wxSplit( text, wxS( '\n' ) );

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
        entry.code            = "import_sch";
        entry.title           = LixteenSchToUtf8( line.Left( 96 ) );
        entry.detail          = LixteenSchToUtf8( line );
        entry.target.document = lixteen::workbench::DocumentKind::Schematic;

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

        s_lastSchImportDiagnostics.push_back( std::move( entry ) );
    }
}

void LixteenAlignImportedSchematicToGrid( SCHEMATIC& aSchematic )
{
    if( !aSchematic.IsValid() )
        return;

    const int kGrid = schIUScale.MilsToIU( 50 );

    if( kGrid <= 1 )
        return;

    std::unordered_set<SCH_SCREEN*> visitedScreens;
    SCH_SCREENS                     allScreens( aSchematic.Root() );

    auto isNetLabelType = []( KICAD_T aType ) -> bool
    {
        return aType == SCH_LABEL_T || aType == SCH_GLOBAL_LABEL_T
               || aType == SCH_HIER_LABEL_T || aType == SCH_DIRECTIVE_LABEL_T;
    };

    auto isElectricalType = [&]( const SCH_ITEM* aItem ) -> bool
    {
        if( !aItem || aItem->GetParent() )
            return false;

        switch( aItem->Type() )
        {
        case SCH_SYMBOL_T:
        case SCH_SHEET_T:
        case SCH_JUNCTION_T:
        case SCH_NO_CONNECT_T:
        case SCH_BUS_WIRE_ENTRY_T:
        case SCH_BUS_BUS_ENTRY_T:
        case SCH_LABEL_T:
        case SCH_GLOBAL_LABEL_T:
        case SCH_HIER_LABEL_T:
        case SCH_DIRECTIVE_LABEL_T:
            return true;

        case SCH_LINE_T:
        {
            const int layer = static_cast<const SCH_LINE*>( aItem )->GetLayer();
            return layer == LAYER_WIRE || layer == LAYER_BUS;
        }

        default:
            return false;
        }
    };

    for( SCH_SCREEN* sc = allScreens.GetFirst(); sc; sc = allScreens.GetNext() )
    {
        if( !visitedScreens.insert( sc ).second )
            continue;

        for( SCH_ITEM* it : sc->Items() )
        {
            if( it && it->Type() == SCH_SYMBOL_T )
            {
                SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( it );

                if( sym->GetConnectionPoints().empty() && sym->GetLibSymbolRef() )
                    sym->UpdatePins();
            }
        }

        // Pass 1: Rigid whole-screen modal phase alignment onto 50 mil (12,700 IU) grid.
        {
            std::vector<std::pair<std::int64_t, std::int64_t>> samples;

            for( SCH_ITEM* it : sc->Items() )
            {
                if( !it || it->GetParent() )
                    continue;

                if( it->Type() == SCH_SYMBOL_T )
                {
                    const auto cpts = it->GetConnectionPoints();

                    if( cpts.empty() )
                    {
                        const VECTOR2I p = it->GetPosition();
                        samples.emplace_back( p.x, p.y );
                        samples.emplace_back( p.x, p.y );
                    }
                    else
                    {
                        for( const VECTOR2I& p : cpts )
                        {
                            samples.emplace_back( p.x, p.y );
                            samples.emplace_back( p.x, p.y );
                        }
                    }
                }
                else if( it->Type() == SCH_LINE_T )
                {
                    const SCH_LINE* ln = static_cast<const SCH_LINE*>( it );

                    if( ln->GetLayer() == LAYER_WIRE || ln->GetLayer() == LAYER_BUS )
                    {
                        const VECTOR2I s = ln->GetStartPoint();
                        const VECTOR2I e = ln->GetEndPoint();
                        samples.emplace_back( s.x, s.y );
                        samples.emplace_back( e.x, e.y );
                    }
                }
                else if( isNetLabelType( it->Type() ) )
                {
                    const VECTOR2I p = it->GetPosition();
                    samples.emplace_back( p.x, p.y );
                }
            }

            const auto [dx, dy] = lixteen::import::ComputeModalGridPhaseShift( samples, kGrid, kGrid, 10 );

            if( dx != 0 || dy != 0 )
            {
                const VECTOR2I shift( static_cast<int>( dx ), static_cast<int>( dy ) );

                for( SCH_ITEM* it : sc->Items() )
                {
                    if( it && !it->GetParent() )
                        it->Move( shift );
                }
            }
        }

        // Pass 2: Rigid connected-subgraph grid alignment if any electrical items remain off-grid.
        {
            std::vector<SCH_ITEM*>             elecItems;
            std::vector<std::vector<VECTOR2I>> itemPts;
            bool                               hasOffGrid = false;

            for( SCH_ITEM* it : sc->Items() )
            {
                if( !isElectricalType( it ) )
                    continue;

                std::vector<VECTOR2I> pts = it->GetConnectionPoints();

                if( pts.empty() )
                    pts.push_back( it->GetPosition() );

                for( const VECTOR2I& p : pts )
                {
                    if( ( p.x % kGrid ) != 0 || ( p.y % kGrid ) != 0 )
                        hasOffGrid = true;
                }

                elecItems.push_back( it );
                itemPts.push_back( std::move( pts ) );
            }

            if( hasOffGrid && !elecItems.empty() )
            {
                const size_t n = elecItems.size();
                std::vector<size_t> dsuParent( n );

                for( size_t i = 0; i < n; ++i )
                    dsuParent[i] = i;

                auto dsuFind = [&]( size_t x ) -> size_t
                {
                    while( dsuParent[x] != x )
                    {
                        dsuParent[x] = dsuParent[dsuParent[x]];
                        x            = dsuParent[x];
                    }

                    return x;
                };

                auto dsuUnite = [&]( size_t a, size_t b )
                {
                    size_t ra = dsuFind( a );
                    size_t rb = dsuFind( b );

                    if( ra != rb )
                        dsuParent[rb] = ra;
                };

                std::map<std::pair<int, int>, std::vector<size_t>> ptToItems;
                std::vector<size_t>                                lineIndices;
                std::vector<BOX2I>                                 lineBoxes;

                for( size_t i = 0; i < n; ++i )
                {
                    for( const VECTOR2I& p : itemPts[i] )
                        ptToItems[{ p.x, p.y }].push_back( i );

                    if( elecItems[i]->Type() == SCH_LINE_T )
                    {
                        BOX2I b = elecItems[i]->GetBoundingBox();
                        b.Inflate( 100 );
                        lineIndices.push_back( i );
                        lineBoxes.push_back( b );
                    }
                }

                for( const auto& [coord, idxs] : ptToItems )
                {
                    (void) coord;

                    for( size_t k = 1; k < idxs.size(); ++k )
                        dsuUnite( idxs[0], idxs[k] );
                }

                for( size_t i = 0; i < n; ++i )
                {
                    for( const VECTOR2I& p : itemPts[i] )
                    {
                        for( size_t li = 0; li < lineIndices.size(); ++li )
                        {
                            const size_t lineIdx = lineIndices[li];

                            if( lineIdx == i || !lineBoxes[li].Contains( p ) )
                                continue;

                            const SCH_LINE* ln = static_cast<const SCH_LINE*>( elecItems[lineIdx] );

                            if( SEG( ln->GetStartPoint(), ln->GetEndPoint() ).Distance( p ) <= 100 )
                                dsuUnite( i, lineIdx );
                        }
                    }
                }

                std::vector<size_t> rootOf( n );
                std::map<size_t, std::vector<size_t>> comps;

                for( size_t i = 0; i < n; ++i )
                {
                    rootOf[i] = dsuFind( i );
                    comps[rootOf[i]].push_back( i );
                }

                for( const auto& [root, memberIdxs] : comps )
                {
                    std::vector<std::pair<std::int64_t, std::int64_t>> compSamples;
                    bool compHasOffGrid = false;

                    for( const size_t idx : memberIdxs )
                    {
                        const int weight = ( elecItems[idx]->Type() == SCH_SYMBOL_T ) ? 2 : 1;

                        for( const VECTOR2I& p : itemPts[idx] )
                        {
                            if( ( p.x % kGrid ) != 0 || ( p.y % kGrid ) != 0 )
                                compHasOffGrid = true;

                            for( int w = 0; w < weight; ++w )
                                compSamples.emplace_back( p.x, p.y );
                        }
                    }

                    if( !compHasOffGrid || compSamples.empty() )
                        continue;

                    const auto [sdx, sdy] =
                            lixteen::import::ComputeModalGridPhaseShift( compSamples, kGrid, kGrid, 10 );

                    if( sdx == 0 && sdy == 0 )
                        continue;

                    const VECTOR2I delta( static_cast<int>( sdx ), static_cast<int>( sdy ) );
                    bool           collision = false;

                    for( const size_t idx : memberIdxs )
                    {
                        for( const VECTOR2I& p : itemPts[idx] )
                        {
                            const VECTOR2I shifted = p + delta;

                            for( size_t other = 0; other < n; ++other )
                            {
                                if( rootOf[other] == root )
                                    continue;

                                if( elecItems[other]->Type() == SCH_LINE_T )
                                {
                                    const SCH_LINE* oln = static_cast<const SCH_LINE*>( elecItems[other] );
                                    BOX2I           ob  = oln->GetBoundingBox();
                                    ob.Inflate( 200 );

                                    if( ob.Contains( shifted )
                                        && SEG( oln->GetStartPoint(), oln->GetEndPoint() ).Distance( shifted ) <= 200 )
                                    {
                                        collision = true;
                                        break;
                                    }
                                }
                                else
                                {
                                    for( const VECTOR2I& op : itemPts[other] )
                                    {
                                        if( std::abs( shifted.x - op.x ) <= 200
                                            && std::abs( shifted.y - op.y ) <= 200 )
                                        {
                                            collision = true;
                                            break;
                                        }
                                    }
                                }

                                if( collision )
                                    break;
                            }

                            if( collision )
                                break;
                        }

                        if( collision )
                            break;
                    }

                    if( collision )
                        continue;

                    for( const size_t idx : memberIdxs )
                    {
                        elecItems[idx]->Move( delta );

                        for( VECTOR2I& p : itemPts[idx] )
                            p += delta;
                    }

                    for( size_t li = 0; li < lineIndices.size(); ++li )
                    {
                        const size_t lineIdx = lineIndices[li];

                        if( rootOf[lineIdx] == root )
                        {
                            BOX2I b = elecItems[lineIdx]->GetBoundingBox();
                            b.Inflate( 100 );
                            lineBoxes[li] = b;
                        }
                    }
                }
            }
        }

        // Pass 3: Snap off-grid net labels sitting along wires onto grid intersections along the wire axis.
        {
            std::vector<SCH_LINE*> wires;

            for( SCH_ITEM* it : sc->Items() )
            {
                if( it && it->Type() == SCH_LINE_T )
                {
                    SCH_LINE* ln = static_cast<SCH_LINE*>( it );

                    if( ln->GetLayer() == LAYER_WIRE || ln->GetLayer() == LAYER_BUS )
                        wires.push_back( ln );
                }
            }

            for( SCH_ITEM* it : sc->Items() )
            {
                if( !it || it->GetParent() || !isNetLabelType( it->Type() ) )
                    continue;

                SCH_LABEL_BASE* lbl = static_cast<SCH_LABEL_BASE*>( it );
                const VECTOR2I  p   = lbl->GetPosition();

                if( ( p.x % kGrid ) == 0 && ( p.y % kGrid ) == 0 )
                    continue;

                SCH_LINE* bestWire = nullptr;
                int       bestDist = 101;

                for( SCH_LINE* ln : wires )
                {
                    if( !lbl->CanConnect( ln ) )
                        continue;

                    const int dist = SEG( ln->GetStartPoint(), ln->GetEndPoint() ).Distance( p );

                    if( dist < bestDist )
                    {
                        bestDist = dist;
                        bestWire = ln;
                    }
                }

                if( bestWire )
                {
                    const VECTOR2I s = bestWire->GetStartPoint();
                    const VECTOR2I e = bestWire->GetEndPoint();

                    if( s.y == e.y )
                    {
                        const int nx = std::clamp(
                                static_cast<int>( lixteen::import::SnapCoordinateToGrid( p.x, kGrid ) ),
                                std::min( s.x, e.x ), std::max( s.x, e.x ) );
                        const VECTOR2I dest( nx, s.y );

                        if( dest != p )
                            lbl->Move( dest - p );
                    }
                    else if( s.x == e.x )
                    {
                        const int ny = std::clamp(
                                static_cast<int>( lixteen::import::SnapCoordinateToGrid( p.y, kGrid ) ),
                                std::min( s.y, e.y ), std::max( s.y, e.y ) );
                        const VECTOR2I dest( s.x, ny );

                        if( dest != p )
                            lbl->Move( dest - p );
                    }
                }
            }
        }
    }
}

wxString LixteenSanitizeSymbolItemName( const wxString& aRaw, int aFallbackIdx )
{
    wxString base = aRaw;
    base.Trim( true ).Trim( false );

    if( base.IsEmpty() )
        base = wxString::Format( wxS( "IMPORTED_SYM_%d" ), aFallbackIdx );

    base.Replace( wxS( ":" ), wxS( "_" ) );
    wxString fixed = LIB_ID::FixIllegalChars( UTF8( base ), false ).wx_str();

    if( fixed.IsEmpty() )
        fixed = wxString::Format( wxS( "IMPORTED_SYM_%d" ), aFallbackIdx );

    return fixed;
}

int LixteenNaturalCompareWx( const wxString& aLeft, const wxString& aRight )
{
    size_t i = 0;
    size_t j = 0;
    const size_t n1 = aLeft.length();
    const size_t n2 = aRight.length();

    while( i < n1 && j < n2 )
    {
        const wxUniChar c1 = aLeft[i];
        const wxUniChar c2 = aRight[j];
        const bool d1 = ( c1 >= wxS( '0' ) && c1 <= wxS( '9' ) );
        const bool d2 = ( c2 >= wxS( '0' ) && c2 <= wxS( '9' ) );

        if( d1 && d2 )
        {
            const size_t start1 = i;
            const size_t start2 = j;

            while( i < n1 && aLeft[i] >= wxS( '0' ) && aLeft[i] <= wxS( '9' ) )
                ++i;
            while( j < n2 && aRight[j] >= wxS( '0' ) && aRight[j] <= wxS( '9' ) )
                ++j;

            size_t nz1 = start1;
            while( nz1 < i && aLeft[nz1] == wxS( '0' ) )
                ++nz1;

            size_t nz2 = start2;
            while( nz2 < j && aRight[nz2] == wxS( '0' ) )
                ++nz2;

            const size_t sigLen1 = i - nz1;
            const size_t sigLen2 = j - nz2;

            if( sigLen1 != sigLen2 )
                return ( sigLen1 < sigLen2 ) ? -1 : 1;

            for( size_t k = 0; k < sigLen1; ++k )
            {
                if( aLeft[nz1 + k] != aRight[nz2 + k] )
                    return ( aLeft[nz1 + k] < aRight[nz2 + k] ) ? -1 : 1;
            }

            const size_t totalLen1 = i - start1;
            const size_t totalLen2 = j - start2;
            if( totalLen1 != totalLen2 )
                return ( totalLen1 < totalLen2 ) ? -1 : 1;

            continue;
        }

        const wxUniChar l1 = wxTolower( c1 );
        const wxUniChar l2 = wxTolower( c2 );

        if( l1 != l2 )
            return ( l1 < l2 ) ? -1 : 1;

        ++i;
        ++j;
    }

    if( i == n1 && j == n2 )
        return 0;

    return ( i == n1 ) ? -1 : 1;
}

void LixteenNormalizeImportedSheetPaths( SCHEMATIC& aSchematic, const wxString& aProjPath,
                                         const wxString& aProjName )
{
    if( !aSchematic.IsValid() )
        return;

    auto sanitizeBaseName = []( const wxString& aRaw ) -> wxString
    {
        wxFileName tmp( aRaw );
        wxString   base = tmp.GetName();

        if( base.IsEmpty() )
            base = aRaw;

        base.Trim( true ).Trim( false );

        wxString cleaned;
        cleaned.reserve( base.length() );

        for( wxUniChar ch : base )
        {
            if( ch < 32 || ch == '<' || ch == '>' || ch == ':' || ch == '"'
                || ch == '/' || ch == '\\' || ch == '|' || ch == '?' || ch == '*' )
            {
                cleaned.Append( wxS( '_' ) );
            }
            else
            {
                cleaned.Append( ch );
            }
        }

        cleaned.Trim( true ).Trim( false );
        return cleaned;
    };

    auto isArchiveSource = []( const wxString& aSource ) -> bool
    {
        const wxString ext = wxFileName( aSource ).GetExt().Lower();
        return ext == wxS( "zip" ) || ext == wxS( "epro" ) || ext == wxS( "eprj" );
    };

    auto hasCollidingChildStem = [&]( SCH_SCREEN* aScreen, const wxString& aStem ) -> bool
    {
        if( !aScreen || aStem.IsEmpty() )
            return false;

        const wxString stemLower = aStem.Lower();

        for( SCH_ITEM* item : aScreen->Items().OfType( SCH_SHEET_T ) )
        {
            SCH_SHEET*  child       = static_cast<SCH_SHEET*>( item );
            SCH_SCREEN* childScreen = child->GetScreen();
            wxString    rawSource   = !child->GetFileName().IsEmpty()
                                              ? child->GetFileName()
                                              : ( childScreen ? childScreen->GetFileName()
                                                              : child->GetName() );
            wxString    childStem   = sanitizeBaseName( rawSource );

            if( childStem.IsEmpty() )
                childStem = sanitizeBaseName( child->GetName() );

            if( !childStem.IsEmpty() && childStem.Lower() == stemLower )
                return true;
        }

        return false;
    };

    std::vector<SCH_SHEET*> topSheets = aSchematic.GetTopLevelSheets();

    if( topSheets.empty() )
    {
        SCH_SHEET* fallback = aSchematic.GetTopLevelSheet();

        if( !fallback )
            fallback = &aSchematic.Root();

        topSheets.push_back( fallback );
    }

    std::set<wxString>                usedNames;
    std::map<SCH_SCREEN*, wxFileName> normalizedScreens;
    int                               topPageIdx = 1;
    int                               subIdx     = 1;

    for( size_t idx = 0; idx < topSheets.size(); ++idx )
    {
        SCH_SHEET* topSheet = topSheets[idx];

        if( !topSheet )
            continue;

        SCH_SCREEN* topScreen = topSheet->GetScreen();
        wxString    origSource = ( topScreen && !topScreen->GetFileName().IsEmpty() )
                                         ? topScreen->GetFileName()
                                         : topSheet->GetFileName();
        wxString    origStem = isArchiveSource( origSource ) ? aProjName : sanitizeBaseName( origSource );
        wxString    nameStem = sanitizeBaseName( topSheet->GetName() );

        wxString base;

        if( !origStem.IsEmpty() && !hasCollidingChildStem( topScreen, origStem ) )
            base = origStem;
        else if( !nameStem.IsEmpty() && !hasCollidingChildStem( topScreen, nameStem ) )
            base = nameStem;
        else if( idx == 0 )
            base = aProjName;
        else
            base = wxString::Format( wxS( "%s_page_%d" ), aProjName, ++topPageIdx );

        if( base.IsEmpty() )
            base = wxString::Format( wxS( "%s_page_%d" ), aProjName, ++topPageIdx );

        if( topSheet->GetName().Trim().IsEmpty() )
            topSheet->SetName( !origStem.IsEmpty() ? origStem : base );

        wxFileName targetFn;

        if( topScreen && normalizedScreens.count( topScreen ) )
        {
            targetFn = normalizedScreens[topScreen];
        }
        else
        {
            targetFn = wxFileName( aProjPath, base, FILEEXT::KiCadSchematicFileExtension );

            while( usedNames.count( targetFn.GetFullName().Lower() ) )
            {
                targetFn.SetName( wxString::Format( wxS( "%s_%d" ), base, ++topPageIdx ) );
            }

            usedNames.insert( targetFn.GetFullName().Lower() );
        }

        if( topSheet->IsVirtualRootSheet() )
            topSheet->SetFileName( targetFn.GetFullName() );
        else
            topSheet->SetFileName( targetFn.GetFullPath() );

        if( topScreen )
        {
            normalizedScreens[topScreen] = targetFn;
            topScreen->SetFileName( targetFn.GetFullPath() );
            topScreen->SetContentModified();
        }
    }

    std::set<SCH_SHEET*>            visited;
    std::function<void( SCH_SHEET* )> visitSheet =
            [&]( SCH_SHEET* aSheet )
            {
                if( !aSheet || !visited.insert( aSheet ).second )
                    return;

                SCH_SCREEN* screen = aSheet->GetScreen();

                if( !screen )
                    return;

                for( SCH_ITEM* item : screen->Items().OfType( SCH_SHEET_T ) )
                {
                    SCH_SHEET*  child       = static_cast<SCH_SHEET*>( item );
                    SCH_SCREEN* childScreen = child->GetScreen();
                    wxFileName  childFn;

                    if( childScreen && normalizedScreens.count( childScreen ) )
                    {
                        childFn = normalizedScreens[childScreen];
                    }
                    else
                    {
                        wxString rawSource = !child->GetFileName().IsEmpty()
                                                     ? child->GetFileName()
                                                     : ( childScreen ? childScreen->GetFileName()
                                                                     : child->GetName() );
                        wxString base = sanitizeBaseName( rawSource );

                        if( base.IsEmpty() )
                            base = sanitizeBaseName( child->GetName() );

                        if( base.IsEmpty() )
                            base = wxString::Format( wxS( "%s_sheet_%d" ), aProjName, subIdx++ );

                        childFn = wxFileName( aProjPath, base, FILEEXT::KiCadSchematicFileExtension );

                        while( usedNames.count( childFn.GetFullName().Lower() ) )
                        {
                            childFn.SetName( wxString::Format( wxS( "%s_sub_%d" ), base, subIdx++ ) );
                        }

                        usedNames.insert( childFn.GetFullName().Lower() );

                        if( childScreen )
                            normalizedScreens[childScreen] = childFn;
                    }

                    child->SetFileName( childFn.GetFullName() );

                    if( childScreen )
                    {
                        childScreen->SetFileName( childFn.GetFullPath() );
                        childScreen->SetContentModified();
                    }

                    visitSheet( child );
                }
            };

    for( SCH_SHEET* topSheet : topSheets )
        visitSheet( topSheet );

    if( topSheets.size() > 1 )
    {
        auto sheetOrderKey = []( SCH_SHEET* aSheet ) -> wxString
        {
            if( !aSheet )
                return wxEmptyString;

            SCH_SCREEN* sc = aSheet->GetScreen();
            wxString    src = ( sc && !sc->GetFileName().IsEmpty() ) ? sc->GetFileName()
                                                                     : aSheet->GetFileName();
            wxString    stem = wxFileName( src ).GetName();
            return !stem.IsEmpty() ? stem : aSheet->GetName();
        };

        std::stable_sort( topSheets.begin(), topSheets.end(),
                          [&]( SCH_SHEET* aLhs, SCH_SHEET* aRhs )
                          {
                              return LixteenNaturalCompareWx( sheetOrderKey( aLhs ),
                                                              sheetOrderKey( aRhs ) ) < 0;
                          } );
        aSchematic.SetTopLevelSheets( topSheets );
    }
}

void LixteenExtractAndRegisterImportedSymbols( SCHEMATIC& aSchematic, PROJECT& aPrj,
                                               const wxString& aCacheNick,
                                               const std::vector<wxString>& aSourceLibs,
                                               REPORTER& aReporter )
{
    SYMBOL_LIBRARY_ADAPTER* adapter = PROJECT_SCH::SymbolLibAdapter( &aPrj );

    if( !adapter || aCacheNick.IsEmpty() || !aSchematic.IsValid() )
        return;

    std::set<wxString> knownSourceLibs( aSourceLibs.begin(), aSourceLibs.end() );
    std::vector<LIB_SYMBOL*> rawRoots;
    std::vector<LIB_SYMBOL*> rawDerived;
    std::set<const LIB_SYMBOL*> seenPtrs;

    auto enqueueLibSymbol =
            [&]( LIB_SYMBOL* aSym, auto& aSelf ) -> void
            {
                if( !aSym || !seenPtrs.insert( aSym ).second )
                    return;

                if( aSym->IsDerived() )
                {
                    if( std::shared_ptr<LIB_SYMBOL> parent = aSym->GetParent().lock() )
                        aSelf( parent.get(), aSelf );

                    rawDerived.push_back( aSym );
                }
                else
                {
                    rawRoots.push_back( aSym );
                }
            };

    SCH_SCREENS screens( aSchematic.Root() );

    for( SCH_SCREEN* screen = screens.GetFirst(); screen; screen = screens.GetNext() )
    {
        for( const auto& [key, libSym] : screen->GetLibSymbols() )
        {
            wxUnusedVar( key );
            enqueueLibSymbol( libSym, enqueueLibSymbol );
        }

        for( SCH_ITEM* item : screen->Items().OfType( SCH_SYMBOL_T ) )
        {
            SCH_SYMBOL* schSym = static_cast<SCH_SYMBOL*>( item );

            if( schSym->GetLibSymbolRef() )
                enqueueLibSymbol( schSym->GetLibSymbolRef().get(), enqueueLibSymbol );
        }
    }

    if( rawRoots.empty() && rawDerived.empty() )
        return;

    std::vector<LIB_SYMBOL*> ordered;
    ordered.reserve( rawRoots.size() + rawDerived.size() );
    ordered.insert( ordered.end(), rawRoots.begin(), rawRoots.end() );
    ordered.insert( ordered.end(), rawDerived.begin(), rawDerived.end() );

    std::map<const LIB_SYMBOL*, wxString>             nameByPtr;
    std::map<wxString, wxString>                      nameByRawKey;
    std::map<wxString, std::unique_ptr<LIB_SYMBOL>>   uniqueByItemName;
    int                                               synthIdx = 1;

    for( LIB_SYMBOL* orig : ordered )
    {
        wxString rawName = orig->GetName();

        if( rawName.IsEmpty() )
            rawName = orig->GetLibId().GetUniStringLibItemName();

        wxString safeName = LixteenSanitizeSymbolItemName( rawName, synthIdx++ );
        nameByPtr[orig]   = safeName;

        if( !rawName.IsEmpty() )
            nameByRawKey.try_emplace( rawName, safeName );

        if( !orig->GetLibId().GetUniStringLibItemName().IsEmpty() )
            nameByRawKey.try_emplace( orig->GetLibId().GetUniStringLibItemName(), safeName );

        if( uniqueByItemName.count( safeName ) )
            continue;

        std::unique_ptr<LIB_SYMBOL> copy( orig->Duplicate() );
        copy->SetName( safeName );
        copy->SetLibId( LIB_ID( aCacheNick, safeName ) );
        uniqueByItemName.emplace( safeName, std::move( copy ) );
    }

    if( uniqueByItemName.empty() )
        return;

    wxFileName finalFn( aPrj.GetProjectPath(), aCacheNick, FILEEXT::KiCadSymbolLibFileExtension );
    wxFileName tempFn( aPrj.GetProjectPath(), wxS( "__tmp_" ) + aCacheNick,
                       FILEEXT::KiCadSymbolLibFileExtension );
    wxString   finalPath = finalFn.GetFullPath();
    wxString   tempPath  = tempFn.GetFullPath();

    try
    {
        IO_RELEASER<SCH_IO> kicadPi( SCH_IO_MGR::FindPlugin( SCH_IO_MGR::SCH_KICAD ) );

        if( !kicadPi )
            return;

        if( wxFileExists( tempPath ) )
            wxRemoveFile( tempPath );

        kicadPi->CreateLibrary( tempPath );
        std::map<std::string, UTF8> bufProps = { { SCH_IO_KICAD_SEXPR::PropBuffering, "1" } };

        std::set<wxString> savedNames;

        for( const LIB_SYMBOL* orig : ordered )
        {
            const wxString& safeName = nameByPtr[orig];

            if( !savedNames.insert( safeName ).second )
                continue;

            auto it = uniqueByItemName.find( safeName );

            if( it != uniqueByItemName.end() && it->second )
            {
                // SCH_IO_LIB_CACHE::AddSymbol takes ownership of the passed LIB_SYMBOL pointer.
                kicadPi->SaveSymbol( tempPath, it->second->Duplicate(), &bufProps );
            }
        }

        kicadPi->SaveLibrary( tempPath );
        kicadPi.reset();

        if( wxFileExists( finalPath ) )
        {
            std::optional<LIBRARY_TABLE_ROW*> row = adapter->GetRow( aCacheNick );
            const bool isManaged = row && *row && ( *row )->GetOptionsMap().count( "kicad_import_cache" ) > 0;

            if( !isManaged )
            {
                aReporter.Report(
                        wxString::Format( _( "A non-cache symbol library already exists at '%s'; skipping overwrite." ),
                                          finalPath ),
                        RPT_SEVERITY_WARNING );
                wxRemoveFile( tempPath );
                return;
            }

            wxRemoveFile( finalPath );
        }

        if( !wxRenameFile( tempPath, finalPath, true ) )
        {
            aReporter.Report(
                    wxString::Format( _( "Could not publish self-contained symbol library '%s'." ), finalPath ),
                    RPT_SEVERITY_ERROR );
            wxRemoveFile( tempPath );
            return;
        }
    }
    catch( const IO_ERROR& ioe )
    {
        aReporter.Report(
                wxString::Format( _( "Error writing imported symbol library '%s': %s" ),
                                  finalPath, ioe.What() ),
                RPT_SEVERITY_ERROR );
        if( wxFileExists( tempPath ) )
            wxRemoveFile( tempPath );
        return;
    }

    if( std::optional<LIBRARY_TABLE*> tableOpt = adapter->ProjectTable(); tableOpt && *tableOpt )
    {
        LIBRARY_TABLE*     table = *tableOpt;
        wxString           uri   = wxS( "${KIPRJMOD}/" ) + finalFn.GetFullName();
        LIBRARY_TABLE_ROW* row   = table->HasRow( aCacheNick )
                                           ? table->Row( aCacheNick ).value_or( nullptr )
                                           : &table->InsertRow();

        if( row )
        {
            row->SetNickname( aCacheNick );
            row->SetURI( uri );
            row->SetType( SCH_IO_MGR::ShowType( SCH_IO_MGR::SCH_KICAD ) );
            row->SetOptions( wxS( "kicad_import_cache=1" ) );
            row->SetScope( LIBRARY_TABLE_SCOPE::PROJECT );

            if( table->Save() )
            {
                Pgm().GetLibraryManager().AbortAsyncLoads();
                Pgm().GetLibraryManager().LoadProjectTables( { LIBRARY_TABLE_TYPE::SYMBOL } );
                adapter->LoadOne( aCacheNick );
            }
            else
            {
                aReporter.Report( _( "Error saving project symbol library table." ), RPT_SEVERITY_WARNING );
            }
        }
    }

    int relinkedCount = 0;

    for( SCH_SCREEN* screen = screens.GetFirst(); screen; screen = screens.GetNext() )
    {
        for( SCH_ITEM* item : screen->Items().OfType( SCH_SYMBOL_T ) )
        {
            SCH_SYMBOL* schSym = static_cast<SCH_SYMBOL*>( item );
            LIB_ID      fpid   = schSym->GetLibId();
            wxString    nick   = fpid.GetUniStringLibNickname();

            if( !nick.IsEmpty() && ( knownSourceLibs.count( nick ) || adapter->GetRow( nick ).has_value() ) )
                continue;

            wxString origName = fpid.GetUniStringLibItemName();

            if( origName.IsEmpty() && schSym->GetLibSymbolRef() )
                origName = schSym->GetLibSymbolRef()->GetName();

            wxString safeName;

            if( auto it = nameByRawKey.find( origName ); it != nameByRawKey.end() )
                safeName = it->second;
            else
                safeName = LixteenSanitizeSymbolItemName( origName, synthIdx++ );

            LIB_ID newId( aCacheNick, safeName );
            schSym->SetLibId( newId );

            if( schSym->GetLibSymbolRef() )
            {
                schSym->GetLibSymbolRef()->SetName( safeName );
                schSym->GetLibSymbolRef()->SetLibId( newId );
                screen->AddLibSymbol( schSym->GetLibSymbolRef()->Duplicate() );
            }

            ++relinkedCount;
        }
    }

    aReporter.Report(
            wxString::Format( _( "Extracted %zu symbol(s) into self-contained library '%s' (%d placement(s) linked)." ),
                              uniqueByItemName.size(), finalFn.GetFullName(), relinkedCount ),
            RPT_SEVERITY_INFO );
}
} // namespace


const std::vector<lixteen::workbench::DiagnosticEntry>& LixteenGetLastSchImportDiagnostics()
{
    return s_lastSchImportDiagnostics;
}


void LixteenClearLastSchImportDiagnostics()
{
    s_lastSchImportDiagnostics.clear();
}

#include <kiplatform/io.h>

#include <dialogs/dialog_erc.h>
#include <dialogs/dialog_book_reporter.h>
#include <dialogs/dialog_symbol_fields_table.h>
#include <lixteen/kicad_wb_gal_beacon.h>
#include "widgets/filedlg_hook_save_project.h"
#include "widgets/panel_remote_symbol.h"
#include "save_project_utils.h"

bool SCH_EDIT_FRAME::OpenProjectFiles( const std::vector<wxString>& aFileSet, int aCtl )
{
    // ensure the splash screen does not obscure any dialog at startup
    Pgm().HideSplash();

    // implement the pseudo code from KIWAY_PLAYER.h:
    wxString msg;

    EESCHEMA_SETTINGS* cfg = dynamic_cast<EESCHEMA_SETTINGS*>( Kiface().KifaceSettings() );

    // This is for python:
    if( aFileSet.size() != 1 )
    {
        msg.Printf( "Eeschema:%s() takes only a single filename.", __WXFUNCTION__ );
        DisplayError( this, msg );
        return false;
    }

    wxString   fullFileName( aFileSet[0] );
    wxFileName wx_filename( fullFileName );

    // We insist on caller sending us an absolute path, if it does not, we say it's a bug.
    wxASSERT_MSG( wx_filename.IsAbsolute(), wxS( "Path is not absolute!" ) );

    if( !LockFile( fullFileName ) )
    {
        // If project-level lock override was already granted, silently override this file's lock
        if( Prj().IsLockOverrideGranted() )
        {
            m_file_checker->OverrideLock();
        }
        else
        {
            msg.Printf( _( "Schematic '%s' is already open by '%s' at '%s'." ), fullFileName,
                    m_file_checker->GetUsername(), m_file_checker->GetHostname() );

            if( !AskOverrideLock( this, msg ) )
                return false;

            m_file_checker->OverrideLock();
        }
    }

    if( !AskToSaveChanges() )
        return false;

#ifdef PROFILE
    PROF_TIMER openFiles( "OpenProjectFile" );
#endif

    wxFileName pro = fullFileName;
    pro.SetExt( FILEEXT::ProjectFileExtension );

    if( !Prj().IsNullProject() && !Prj().GetProjectFullName().IsEmpty() )
    {
        const wxString loadedProPath = Prj().GetProjectFullName();
        const wxString loadedDir     = Prj().GetProjectPath();
        bool           sameProject   = wxFileName( loadedProPath ).SameAs( pro );

        if( !sameProject )
        {
            for( const TOP_LEVEL_SHEET_INFO& info : Prj().GetProjectFile().GetTopLevelSheets() )
            {
                wxFileName topFn( info.filename );

                if( !topFn.IsAbsolute() && !loadedDir.IsEmpty() )
                    topFn.MakeAbsolute( loadedDir );

                if( topFn.SameAs( wx_filename ) )
                {
                    sameProject = true;
                    break;
                }
            }
        }

        if( !sameProject && !Kiface().IsSingle() && !pro.FileExists() )
        {
            wxFileName prjDirFn = wxFileName::DirName( loadedDir );
            wxFileName schDirFn = wxFileName::DirName( wx_filename.GetPath() );

            if( prjDirFn.SameAs( schDirFn ) )
                sameProject = true;
        }

        if( sameProject )
            pro.Assign( loadedProPath );
    }
    else if( !pro.FileExists() )
    {
        wxDir dir( wx_filename.GetPath() );

        if( dir.IsOpened() )
        {
            wxString candidate;
            wxString matchedPro;
            int      proCount = 0;
            bool     cont     = dir.GetFirst( &candidate,
                                              wxString::FromAscii( "*." ) + FILEEXT::ProjectFileExtension,
                                              wxDIR_FILES );

            while( cont )
            {
                matchedPro = wxFileName( wx_filename.GetPath(), candidate ).GetFullPath();
                ++proCount;

                if( proCount > 1 )
                    break;

                cont = dir.GetNext( &candidate );
            }

            if( proCount == 1 && !matchedPro.IsEmpty() )
                pro.Assign( matchedPro );
        }
    }

    bool is_new = !wxFileName::IsFileReadable( fullFileName )
                  && !LixteenHasSessionStageRedirect( fullFileName );

    if( is_new && !Prj().IsNullProject() )
    {
        const wxString prjPath = Prj().GetProjectPath();

        for( const TOP_LEVEL_SHEET_INFO& info : Prj().GetProjectFile().GetTopLevelSheets() )
        {
            wxFileName topFn( info.filename );

            if( !topFn.IsAbsolute() && !prjPath.IsEmpty() )
                topFn.MakeAbsolute( prjPath );

            if( wxFileName::IsFileReadable( topFn.GetFullPath() ) )
            {
                fullFileName = topFn.GetFullPath();
                wx_filename  = topFn;
                is_new       = false;
                break;
            }
        }
    }

    // If its a non-existent schematic and caller thinks it exists
    if( is_new && !( aCtl & KICTL_CREATE ) )
    {
        // notify user that fullFileName does not exist, ask if user wants to create it.
        msg.Printf( _( "Schematic '%s' does not exist.  Do you wish to create it?" ),
                    fullFileName );

        if( !IsOK( this, msg ) )
            return false;
    }

    wxCommandEvent e( EDA_EVT_SCHEMATIC_CHANGING );
    ProcessEventLocally( e );

    // unload current project file before loading new
    {
        ClearUndoRedoList();
        ClearRepeatItemsList();
        SetScreen( nullptr );
        m_toolManager->GetTool<SCH_INSPECTION_TOOL>()->Reset( TOOL_BASE::SUPERMODEL_RELOAD );
    }

    SetStatusText( wxEmptyString );
    m_infoBar->Dismiss();

    if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
        statusBar->ClearWarningMessages( "load" );

    const bool useBottomLoadStatus = !Kiface().IsSingle() && LixteenHasBottomLoadStatusSink();
    const wxString docShortName    = wxFileName( fullFileName ).GetFullName();
    std::unique_ptr<LIXTEEN_BOTTOM_PROGRESS_REPORTER> bottomProgress;
    std::unique_ptr<WX_PROGRESS_REPORTER>             modalProgress;
    if( useBottomLoadStatus )
    {
        bottomProgress = std::make_unique<LIXTEEN_BOTTOM_PROGRESS_REPORTER>(
                this, docShortName.IsEmpty() ? fullFileName : docShortName, 1, true, !is_new );
    }
    else
    {
        modalProgress = std::make_unique<WX_PROGRESS_REPORTER>(
                this, is_new ? _( "Create Schematic" ) : _( "Load Schematic" ), 1, PR_CAN_ABORT );
    }
    PROGRESS_REPORTER& progressReporter =
            bottomProgress ? static_cast<PROGRESS_REPORTER&>( *bottomProgress )
                           : static_cast<PROGRESS_REPORTER&>( *modalProgress );
    auto hideProgressReporter = [&]()
    {
        if( bottomProgress )
            bottomProgress->Hide();
        if( modalProgress )
            modalProgress->Hide();
    };
    WX_STRING_REPORTER loadReporter;
    LOAD_INFO_REPORTER_SCOPE loadReporterScope( &loadReporter );

    bool differentProject = pro.GetFullPath() != Prj().GetProjectFullName();

    // This is for handling standalone mode schematic changes
    if( differentProject )
    {
        if( !Prj().IsNullProject() )
        {
            SaveProjectLocalSettings();
            GetSettingsManager()->SaveProject();
        }

        // disconnect existing project from schematic before we unload the project
        Schematic().SetProject( nullptr );
        GetSettingsManager()->UnloadProject( &Prj(), false );

        GetSettingsManager()->LoadProject( pro.GetFullPath() );

        wxFileName legacyPro( pro );
        legacyPro.SetExt( FILEEXT::LegacyProjectFileExtension );

        // Do not allow saving a project if one doesn't exist.  This normally happens if we are
        // standalone and opening a schematic that has been moved from its project folder.
        if( !pro.Exists() && !legacyPro.Exists() && !( aCtl & KICTL_CREATE ) )
            Prj().SetReadOnly();
    }

    // Crash-recovery: when zip-format autosave is active, look for autosave files newer
    // than the saved schematic and offer to recover them before any sheet is loaded.
    if( !is_new && !LixteenHasSessionStageRedirect( fullFileName ) )
        CheckForAutosaveFiles( wx_filename.GetPath(), { FILEEXT::KiCadSchematicFileExtension } );

    // Start a new schematic object now that we sorted out our project
    std::unique_ptr<SCHEMATIC> newSchematic = std::make_unique<SCHEMATIC>( &Prj() );

    SCH_IO_MGR::SCH_FILE_T schFileType = SCH_IO_MGR::GuessPluginTypeFromSchPath( fullFileName,
                                                                                 KICTL_KICAD_ONLY );

    if( schFileType == SCH_IO_MGR::SCH_LEGACY )
    {
        // Don't reload the symbol libraries if we are just launching Eeschema from KiCad again.
        // They are already saved in the kiface project object.
        if( differentProject || !Prj().GetElem( PROJECT::ELEM::LEGACY_SYMBOL_LIBS ) )
        {
            // load the libraries here, not in SCH_SCREEN::Draw() which is a context
            // that will not tolerate DisplayError() dialog since we're already in an
            // event handler in there.
            // And when a schematic file is loaded, we need these libs to initialize
            // some parameters (links to PART LIB, dangling ends ...)
            Prj().SetElem( PROJECT::ELEM::LEGACY_SYMBOL_LIBS, nullptr );
            PROJECT_SCH::LegacySchLibs( &Prj() );
        }
    }
    else
    {
        // No legacy symbol libraries including the cache are loaded with the new file format.
        Prj().SetElem( PROJECT::ELEM::LEGACY_SYMBOL_LIBS, nullptr );
    }

    wxFileName rfn( GetCurrentFileName() );
    rfn.MakeRelativeTo( Prj().GetProjectPath() );
    LoadWindowState( rfn.GetFullPath() );

    KIPLATFORM::APP::SetShutdownBlockReason( this, _( "Schematic file changes are unsaved" ) );

    if( Kiface().IsSingle() )
    {
        KIPLATFORM::APP::RegisterApplicationRestart( fullFileName );
    }

    if( is_new || schFileType == SCH_IO_MGR::SCH_FILE_T::SCH_FILE_UNKNOWN )
    {
        newSchematic->CreateDefaultScreens();
        SetSchematic( newSchematic.release() );

        // mark new, unsaved file as modified.
        GetScreen()->SetContentModified();
        GetScreen()->SetFileName( fullFileName );

        if( schFileType == SCH_IO_MGR::SCH_FILE_T::SCH_FILE_UNKNOWN )
        {
            msg.Printf( _( "'%s' is not a KiCad schematic file.\nUse File -> Import for "
                           "non-KiCad schematic files." ),
                        fullFileName );

            hideProgressReporter();
            DisplayErrorMessage( this, msg );
        }
    }
    else
    {
        SetScreen( nullptr );

        IO_RELEASER<SCH_IO> pi( SCH_IO_MGR::FindPlugin( schFileType ) );

        pi->SetProgressReporter( &progressReporter );

        bool failedLoad = false;

        try
        {
            {
                std::optional<wxBusyCursor>    busy;
                std::optional<WINDOW_DISABLER> raii;
                if( !useBottomLoadStatus )
                {
                    busy.emplace();
                    raii.emplace( this );
                }

                // Check if project file has top-level sheets defined
                PROJECT_FILE& projectFile = Prj().GetProjectFile();
                const std::vector<TOP_LEVEL_SHEET_INFO>& topLevelSheets = projectFile.GetTopLevelSheets();

                if( !topLevelSheets.empty() )
                {
                    std::vector<SCH_SHEET*> loadedSheets;

                    // Load each top-level sheet
                    for( const TOP_LEVEL_SHEET_INFO& sheetInfo : topLevelSheets )
                    {
                        wxFileName sheetFileName( sheetInfo.filename );

                        if( !sheetFileName.IsAbsolute() && !Prj().GetProjectPath().IsEmpty() )
                            sheetFileName.MakeAbsolute( Prj().GetProjectPath() );

                        // When loading legacy schematic files, ensure we are referencing the correct extension
                        if( schFileType == SCH_IO_MGR::SCH_LEGACY )
                            sheetFileName.SetExt( FILEEXT::LegacySchematicFileExtension );

                        wxString sheetPath = sheetFileName.GetFullPath();

                        if( !wxFileName::FileExists( sheetPath )
                            && !LixteenHasSessionStageRedirect( sheetPath ) )
                        {
                            wxLogWarning( wxT( "Top-level sheet file not found: %s" ), sheetPath );
                            continue;
                        }

                        SCH_SHEET* sheet = pi->LoadSchematicFile( sheetPath, newSchematic.get() );

                        if( sheet )
                        {
                            // Preserve the UUID from the project file, unless it's niluuid which is
                            // just a placeholder meaning "use the UUID from the file"
                            if( sheetInfo.uuid != niluuid )
                            {
                                const_cast<KIID&>( sheet->m_Uuid ) = sheetInfo.uuid;
                            }

                            sheet->SetName( sheetInfo.name );
                            loadedSheets.push_back( sheet );

                            wxLogTrace( tracePathsAndFiles,
                                       wxS( "Loaded top-level sheet '%s' (UUID %s) from %s" ),
                                       sheet->GetName(),
                                       sheet->m_Uuid.AsString(),
                                       sheetPath );
                        }
                    }

                    if( !loadedSheets.empty() )
                    {
                        newSchematic->SetTopLevelSheets( loadedSheets );
                    }
                    else
                    {
                        wxLogTrace( tracePathsAndFiles,
                                   wxS( "Loaded multi-root schematic with no top-level sheets!" ) );
                        newSchematic->CreateDefaultScreens();
                    }
                }
                else
                {
                    // Legacy single-root format: Load the single root sheet
                    SCH_SHEET* rootSheet = pi->LoadSchematicFile( fullFileName, newSchematic.get() );

                    if( rootSheet )
                    {
                        newSchematic->SetTopLevelSheets( { rootSheet } );

                        // Make ${SHEETNAME} work on the root sheet until we properly support
                        // naming the root sheet
                        if( SCH_SHEET* topSheet = newSchematic->GetTopLevelSheet() )
                            topSheet->SetName( _( "Root" ) );

                        wxLogTrace( tracePathsAndFiles,
                                   wxS( "Loaded schematic with root sheet UUID %s" ),
                                   rootSheet->m_Uuid.AsString() );
                        wxLogTrace( traceSchCurrentSheet,
                                   "After loading: Current sheet path='%s', size=%zu, empty=%d",
                                   newSchematic->CurrentSheet().Path().AsString(),
                                   newSchematic->CurrentSheet().size(),
                                   newSchematic->CurrentSheet().empty() ? 1 : 0 );
                    }
                    else
                    {
                        newSchematic->CreateDefaultScreens();
                    }

                }
            }

            if( !pi->GetError().IsEmpty() )
            {
                DisplayErrorMessage( this, _( "The entire schematic could not be loaded.  Errors "
                                              "occurred attempting to load hierarchical sheets." ),
                                     pi->GetError() );
            }
        }
        catch( const FUTURE_FORMAT_ERROR& ffe )
        {
            newSchematic->CreateDefaultScreens();
            msg.Printf( _( "Error loading schematic '%s'." ), fullFileName );
            hideProgressReporter();
            DisplayErrorMessage( this, msg, ffe.Problem() );

            failedLoad = true;
        }
        catch( const IO_ERROR& ioe )
        {
            newSchematic->CreateDefaultScreens();
            msg.Printf( _( "Error loading schematic '%s'." ), fullFileName );
            hideProgressReporter();
            DisplayErrorMessage( this, msg, ioe.What() );

            failedLoad = true;
        }
        catch( const std::bad_alloc& )
        {
            newSchematic->CreateDefaultScreens();
            msg.Printf( _( "Memory exhausted loading schematic '%s'." ), fullFileName );
            hideProgressReporter();
            DisplayErrorMessage( this, msg, wxEmptyString );

            failedLoad = true;
        }

        SetSchematic( newSchematic.release() );

        // This fixes a focus issue after the progress reporter is done on GTK.  It shouldn't
        // cause any issues on macOS and Windows.  If it does, it will have to be conditionally
        // compiled.
        if( Kiface().IsSingle() )
            Raise();

        if( failedLoad )
        {
            // Do not leave g_RootSheet == NULL because it is expected to be
            // a valid sheet. Therefore create a dummy empty root sheet and screen.
            CreateDefaultScreens();
            m_toolManager->RunAction( ACTIONS::zoomFitScreen );

            // Show any messages collected before the failure
            if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
                statusBar->AddWarningMessages( "load", loadReporter.GetMessages() );

            msg.Printf( _( "Failed to load '%s'." ), fullFileName );
            SetMsgPanel( wxEmptyString, msg );

            return false;
        }

        // Load project settings after schematic has been set up with the project link, since this will
        // update some of the needed schematic settings such as drawing defaults
        LoadProjectSettings();

        SCH_SHEET_LIST sheetList = Schematic().Hierarchy();

        bool repairedPageNumbers = false;

        if( sheetList.AllSheetPageNumbersEmpty() )
            sheetList.SetInitialPageNumbers();
        else
            repairedPageNumbers = sheetList.RepairPageNumbers();

        // It's possible the schematic parser fixed errors due to bugs, or that we reassigned
        // duplicate or blank sheet page numbers, so warn the user that the schematic has been
        // fixed (modified).
        if( sheetList.IsModified() || repairedPageNumbers )
        {
            DisplayInfoMessage( this,
                                _( "An error was found when loading the schematic that has "
                                   "been automatically fixed.  Please save the schematic to "
                                   "repair the broken file or it may not be usable with other "
                                   "versions of KiCad." ) );
        }

        UpdateFileHistory( fullFileName );

        if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
            statusBar->AddWarningMessages( "load", loadReporter.GetMessages() );

        SCH_SCREENS schematic( Schematic().Root() );

        // LIB_ID checks and symbol rescue only apply to the legacy file formats.
        if( schFileType == SCH_IO_MGR::SCH_LEGACY )
        {
            // Convert any legacy bus-bus entries to just be bus wires
            for( SCH_SCREEN* screen = schematic.GetFirst(); screen; screen = schematic.GetNext() )
            {
                std::vector<SCH_ITEM*> deleted;

                for( SCH_ITEM* item : screen->Items() )
                {
                    if( item->Type() == SCH_BUS_BUS_ENTRY_T )
                    {
                        SCH_BUS_BUS_ENTRY* entry = static_cast<SCH_BUS_BUS_ENTRY*>( item );
                        std::unique_ptr<SCH_LINE> wire = std::make_unique<SCH_LINE>();

                        wire->SetLayer( LAYER_BUS );
                        wire->SetStartPoint( entry->GetPosition() );
                        wire->SetEndPoint( entry->GetEnd() );

                        screen->Append( wire.release() );
                        deleted.push_back( item );
                    }
                }

                for( SCH_ITEM* item : deleted )
                    screen->Remove( item );
            }


            // Convert old projects over to use symbol library table.
            if( schematic.HasNoFullyDefinedLibIds() )
            {
                DIALOG_SYMBOL_REMAP dlgRemap( this );

                dlgRemap.ShowQuasiModal();
            }
            else
            {
                // Double check to ensure no legacy library list entries have been
                // added to the project file symbol library list.
                wxString paths;
                wxArrayString libNames;

                LEGACY_SYMBOL_LIBS::GetLibNamesAndPaths( &Prj(), &paths, &libNames );

                if( !libNames.IsEmpty() )
                {
                    if( eeconfig()->m_Appearance.show_illegal_symbol_lib_dialog )
                    {
                        wxRichMessageDialog invalidLibDlg(
                                this,
                                _( "Illegal entry found in project file symbol library list." ),
                                _( "Project Load Warning" ),
                                wxOK | wxCENTER | wxICON_EXCLAMATION );
                        invalidLibDlg.ShowDetailedText(
                                _( "Symbol libraries defined in the project file symbol library "
                                   "list are no longer supported and will be removed.\n\n"
                                   "This may cause broken symbol library links under certain "
                                   "conditions." ) );
                        invalidLibDlg.ShowCheckBox( _( "Do not show this dialog again." ) );
                        invalidLibDlg.ShowModal();
                        eeconfig()->m_Appearance.show_illegal_symbol_lib_dialog =
                                !invalidLibDlg.IsCheckBoxChecked();
                    }

                    libNames.Clear();
                    paths.Clear();
                    LEGACY_SYMBOL_LIBS::SetLibNamesAndPaths( &Prj(), paths, libNames );
                }

                // Check for cache file
                wxFileName cacheFn( fullFileName );
                cacheFn.SetName( cacheFn.GetName() + "-cache" );
                cacheFn.SetExt( FILEEXT::LegacySymbolLibFileExtension );
                bool cacheExists = cacheFn.FileExists();

                if( cacheExists )
                {
                    SYMBOL_LIBRARY_ADAPTER* adapter = PROJECT_SCH::SymbolLibAdapter( &Prj() );
                    std::optional<LIBRARY_TABLE*> table = adapter->ProjectTable();

                    if( table && *table )
                    {
                        wxString nickname = Prj().GetProjectName() + "-cache";

                        if( !(*table)->HasRow( nickname ) )
                        {
                            LIBRARY_TABLE_ROW& row = (*table)->InsertRow();
                            row.SetNickname( nickname );
                            row.SetURI( cacheFn.GetFullPath() );
                            row.SetType( SCH_IO_MGR::ShowType( SCH_IO_MGR::SCH_LEGACY ) );
                            row.SetDescription( _( "Legacy project cache library" ) );
                            (*table)->Save();
                        }

                        std::vector<wxString> cacheSymbols = adapter->GetSymbolNames( nickname );
                        std::set<wxString> cacheSymbolSet( cacheSymbols.begin(), cacheSymbols.end() );

                        if( !cacheSymbolSet.empty() )
                        {
                            std::vector<wxString> loadedLibs;

                            for( const wxString& libName : adapter->GetLibraryNames() )
                            {
                                if( libName == nickname )
                                    continue;

                                std::optional<LIB_STATUS> status = adapter->GetLibraryStatus( libName );

                                if( status && status->load_status == LOAD_STATUS::LOADED )
                                    loadedLibs.push_back( libName );
                            }

                            for( SCH_SCREEN* screen = schematic.GetFirst(); screen; screen = schematic.GetNext() )
                            {
                                for( SCH_ITEM* item : screen->Items().OfType( SCH_SYMBOL_T ) )
                                {
                                    SCH_SYMBOL* symbol = static_cast<SCH_SYMBOL*>( item );
                                    LIB_ID newId = symbol->GetLibId();
                                    UTF8 fullLibName = newId.Format();

                                    if( cacheSymbolSet.count( fullLibName.wx_str() ) )
                                    {
                                        bool alreadyExists = false;

                                        for( const wxString& libName : loadedLibs )
                                        {
                                            if( adapter->LoadSymbol( libName, fullLibName.wx_str() ) )
                                            {
                                                alreadyExists = true;
                                                break;
                                            }
                                        }

                                        if( !alreadyExists )
                                        {
                                            newId.SetLibNickname( nickname );
                                            newId.SetLibItemName( fullLibName );
                                            symbol->SetLibId( newId );
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                if( ( !cfg || !cfg->m_RescueNeverShow ) && !cacheExists )
                {
                    SCH_EDITOR_CONTROL* editor = m_toolManager->GetTool<SCH_EDITOR_CONTROL>();
                    editor->RescueSymbolLibTableProject( false );
                }
            }

            // Ensure there is only one legacy library loaded and that it is the cache library.
            LEGACY_SYMBOL_LIBS* legacyLibs = PROJECT_SCH::LegacySchLibs( &Schematic().Project() );

            if( legacyLibs->GetLibraryCount() == 0 )
            {
                wxString extMsg;
                wxFileName cacheFn = pro;

                wxLogTrace( traceAutoSave, "[SetName dbg] cacheFn BEFORE path='%s' name='%s' full='%s' arg='%s'",
                            cacheFn.GetPath(), cacheFn.GetName(), cacheFn.GetFullPath(), cacheFn.GetName() + "-cache" );
                cacheFn.SetName( cacheFn.GetName() + "-cache" );
                wxLogTrace( traceAutoSave, "[SetName dbg] cacheFn AFTER  path='%s' name='%s' full='%s'",
                            cacheFn.GetPath(), cacheFn.GetName(), cacheFn.GetFullPath() );
                cacheFn.SetExt( FILEEXT::LegacySymbolLibFileExtension );

                msg.Printf( _( "The project symbol library cache file '%s' was not found." ),
                            cacheFn.GetFullName() );
                extMsg = _( "This can result in a broken schematic under certain conditions.  "
                            "If the schematic does not have any missing symbols upon opening, "
                            "save it immediately before making any changes to prevent data "
                            "loss.  If there are missing symbols, either manual recovery of "
                            "the schematic or recovery of the symbol cache library file and "
                            "reloading the schematic is required." );

                KICAD_MESSAGE_DIALOG dlgMissingCache( this, msg, _( "Warning" ),
                                                      wxOK | wxCANCEL | wxICON_EXCLAMATION | wxCENTER );
                dlgMissingCache.SetExtendedMessage( extMsg );
                dlgMissingCache.SetOKCancelLabels( KICAD_MESSAGE_DIALOG::ButtonLabel( _( "Load Without Cache File" ) ),
                                                   KICAD_MESSAGE_DIALOG::ButtonLabel( _( "Abort" ) ) );

                if( dlgMissingCache.ShowModal() == wxID_CANCEL )
                {
                    Schematic().Reset();
                    CreateDefaultScreens();
                    return false;
                }
            }

            // Update all symbol library links for all sheets.
            schematic.UpdateSymbolLinks( &loadReporter );

            m_infoBar->RemoveAllButtons();
            m_infoBar->AddCloseButton();
            m_infoBar->ShowMessage( _( "This file was created by an older version of KiCad. "
                                       "It will be converted to the new format when saved." ),
                                    wxICON_WARNING, WX_INFOBAR::MESSAGE_TYPE::OUTDATED_SAVE );

            // Legacy schematic can have duplicate time stamps so fix that before converting
            // to the s-expression format.
            schematic.ReplaceDuplicateTimeStamps();

            for( SCH_SCREEN* screen = schematic.GetFirst(); screen; screen = schematic.GetNext() )
                screen->FixLegacyPowerSymbolMismatches();

            // Allow the schematic to be saved to new file format without making any edits.
            OnModify();
        }
        else  // S-expression schematic.
        {
            SCH_SCREEN* first_screen = schematic.GetFirst();

            // Skip the first screen as it is a virtual root with no version info.
            if( first_screen && first_screen->GetFileFormatVersionAtLoad() == 0 )
                first_screen = schematic.GetNext();

            if( first_screen && first_screen->GetFileFormatVersionAtLoad() < SEXPR_SCHEMATIC_FILE_VERSION )
            {
                m_infoBar->RemoveAllButtons();
                m_infoBar->AddCloseButton();
                m_infoBar->ShowMessage( _( "This file was created by an older version of KiCad. "
                                           "It will be converted to the new format when saved." ),
                                        wxICON_WARNING, WX_INFOBAR::MESSAGE_TYPE::OUTDATED_SAVE );
            }

            for( SCH_SCREEN* screen = schematic.GetFirst(); screen; screen = schematic.GetNext() )
                screen->UpdateLocalLibSymbolLinks();

            SCH_SCREEN* rootScreen = Schematic().RootScreen();

            // Restore all of the loaded symbol and sheet instances from the root sheet.
            if( rootScreen && rootScreen->GetFileFormatVersionAtLoad() < 20221002 )
                sheetList.UpdateSymbolInstanceData( rootScreen->GetSymbolInstances() );

            if( rootScreen && rootScreen->GetFileFormatVersionAtLoad() < 20221110 )
                sheetList.UpdateSheetInstanceData( rootScreen->GetSheetInstances());

            if( rootScreen && rootScreen->GetFileFormatVersionAtLoad() < 20230221 )
                for( SCH_SCREEN* screen = schematic.GetFirst(); screen;
                     screen = schematic.GetNext() )
                    screen->FixLegacyPowerSymbolMismatches();

            for( SCH_SCREEN* screen = schematic.GetFirst(); screen; screen = schematic.GetNext() )
                screen->MigrateSimModels();

            Schematic().LoadVariants();
            UpdateVariantSelectionCtrl( Schematic().GetVariantNamesForUI() );
        }

        // After the schematic is successfully loaded, we load the drawing sheet.
        // This allows us to use the drawing sheet embedded in the schematic (if any)
        // instead of the default one.
        LoadDrawingSheet();

        wxLogTrace( traceSchCurrentSheet,
                   "Before CheckForMissingSymbolInstances: Current sheet path='%s', size=%zu",
                   GetCurrentSheet().Path().AsString(),
                   GetCurrentSheet().size() );

        // Check must run before pruning so variant data on a stale instance path is migrated
        // onto the new instance before the orphan is removed.
        sheetList.CheckForMissingSymbolInstances( Prj().GetProjectName() );

        schematic.PruneOrphanedSymbolInstances( Prj().GetProjectName(), sheetList );
        schematic.PruneOrphanedSheetInstances( Prj().GetProjectName(), sheetList );

        Schematic().ConnectionGraph()->Reset();

        SetScreen( GetCurrentSheet().LastScreen() );

        // Repaired page numbers changed in-memory sheet instances; flag the schematic so the
        // fixed numbering can be saved instead of silently reverting on the next load.
        if( repairedPageNumbers )
            OnModify();

        wxLogTrace( traceSchCurrentSheet,
                   "After SetScreen: Current sheet path='%s', size=%zu",
                   GetCurrentSheet().Path().AsString(),
                   GetCurrentSheet().size() );

        // Migrate conflicting bus definitions
        // TODO(JE) This should only run once based on schematic file version
        if( Schematic().ConnectionGraph()->GetBusesNeedingMigration().size() > 0 )
        {
            DIALOG_MIGRATE_BUSES dlg( this );
            dlg.ShowQuasiModal();
            OnModify();
        }

        SCH_COMMIT dummy( this );

        progressReporter.Report( _( "Updating connections..." ) );
        progressReporter.KeepRefreshing();

        RecalculateConnections( &dummy, GLOBAL_CLEANUP, &progressReporter );

        if( schematic.HasSymbolFieldNamesWithWhiteSpace() )
        {
            m_infoBar->QueueShowMessage( _( "This schematic contains symbols that have leading "
                                            "and/or trailing white space field names." ),
                                         wxICON_WARNING );
        }
    }

    // Load any exclusions from the project file
    Schematic().ResolveERCExclusionsPostUpdate();

    if( GetScreen() )
        GetScreen()->m_zoomInitialized = false;

    initScreenZoom();
    SetSheetNumberAndCount();

    RecomputeIntersheetRefs();
    GetCurrentSheet().UpdateAllScreenReferences();

    // Re-create junctions if needed. Eeschema optimizes wires by merging
    // colinear segments. If a schematic is saved without a valid
    // cache library or missing installed libraries, this can cause connectivity errors
    // unless junctions are added.
    //
    // TODO: (RFB) This really needs to be put inside the Load() function of the SCH_IO_KICAD_LEGACY
    // I can't put it right now because of the extra code that is above to convert legacy bus-bus
    // entries to bus wires
    if( schFileType == SCH_IO_MGR::SCH_LEGACY )
        Schematic().FixupJunctionsAfterImport();

    SyncView();
    GetScreen()->ClearDrawingState();

    TestDanglingEnds();

    if( m_schematic && m_schematic->IsValid() )
    {
        SCH_SCREENS allScreens( Schematic().Root() );
        bool        anyStaged = false;
        for( size_t si = 0; si < allScreens.GetCount(); ++si )
        {
            SCH_SCREEN* sc = allScreens.GetScreen( si );
            if( sc && LixteenHasSessionStageRedirect( sc->GetFileName() ) )
            {
                sc->SetContentModified( true );
                anyStaged = true;
            }
        }
        if( anyStaged )
            updateTitle();
    }

    UpdateHierarchyNavigator( false, true );
    {
        wxWeakRef<SCH_EDIT_FRAME> selfRef( this );
        CallAfter(
                [selfRef]()
                {
                    if( !selfRef || selfRef->IsBeingDeleted() || selfRef->m_isClosing
                        || !selfRef->m_toolManager || !selfRef->m_schematic )
                    {
                        return;
                    }
                    if( selfRef->m_netNavigator && selfRef->m_netNavigator->IsEmpty() )
                    {
                        selfRef->RefreshNetNavigator();
                    }
                } );
    }

    wxCommandEvent changedEvt( EDA_EVT_SCHEMATIC_CHANGED );
    ProcessEventLocally( changedEvt );

    if( !differentProject )
    {
        // If we didn't reload the project, we still need to call ProjectChanged() to ensure
        // frame-specific initialization happens (like registering the autosave saver).
        // When running under the project manager, KIWAY::ProjectChanged() was called before
        // this frame existed, so we need to call our own ProjectChanged() now.
        ProjectChanged();
    }

    for( wxEvtHandler* listener : m_schematicChangeListeners )
    {
        wxCHECK2( listener, continue );

        // Use the windows variant when handling event messages in case there is any special
        // event handler pre and/or post processing specific to windows.
        wxWindow* win = dynamic_cast<wxWindow*>( listener );

        if( win )
            win->HandleWindowEvent( e );
        else
            listener->SafelyProcessEvent( e );
    }

    updateTitle();
    m_toolManager->GetTool<SCH_NAVIGATE_TOOL>()->ResetHistory();

    wxFileName fn = Prj().AbsolutePath( GetScreen()->GetFileName() );

    if( fn.FileExists() && !fn.IsFileWritable() )
    {
        m_infoBar->RemoveAllButtons();
        m_infoBar->AddCloseButton();
        m_infoBar->ShowMessage( _( "Schematic is read only." ),
                                wxICON_WARNING, WX_INFOBAR::MESSAGE_TYPE::OUTDATED_SAVE );
    }

#ifdef PROFILE
    openFiles.Show();
#endif
    // Ensure all items are redrawn (especially the drawing-sheet items):
    if( GetCanvas() )
        GetCanvas()->DisplaySheet( GetCurrentSheet().LastScreen() );

    // Trigger a library load to handle any project-specific libraries
    {
        wxWeakRef<SCH_EDIT_FRAME> selfRef( this );
        const wxString            loadedProj = Prj().GetProjectFullName();
        CallAfter(
                [selfRef, loadedProj]()
                {
                    if( !selfRef || selfRef->IsBeingDeleted() || selfRef->m_isClosing )
                        return;
                    if( selfRef->Prj().GetProjectFullName() != loadedProj )
                        return;

                    if( KIFACE* schface = selfRef->Kiway().KiFACE( KIWAY::FACE_SCH ) )
                        schface->PreloadLibraries( &selfRef->Kiway() );

                    Pgm().PreloadDesignBlockLibraries( &selfRef->Kiway() );
                } );
    }

    m_remoteSymbolPane->BindWebViewLoaded();

    EnsureMultiSheetHierarchyVisible();
    if( auto* control = m_toolManager->GetTool<SCH_EDITOR_CONTROL>() )
        control->RecordUndoSavepoint();

    return true;
}


void SCH_EDIT_FRAME::OnImportProject()
{
    if( Schematic().RootScreen() && !Schematic().RootScreen()->Items().empty() )
    {
        wxString msg = _( "This operation replaces the contents of the current schematic, "
                          "which will be permanently lost.\n\n"
                          "Do you want to proceed?" );

        if( !IsOK( this, msg ) )
            return;
    }

    // Set the project location if none is set or if we are running in standalone mode
    bool     setProject = Prj().GetProjectFullName().IsEmpty() || Kiface().IsSingle();
    wxString path = wxPathOnly( Prj().GetProjectFullName() );

    wxString fileFiltersStr;
    wxString allWildcardsStr;

    for( const SCH_IO_MGR::SCH_FILE_T& fileType : SCH_IO_MGR::SCH_FILE_T_vector )
    {
        if( fileType == SCH_IO_MGR::SCH_KICAD || fileType == SCH_IO_MGR::SCH_LEGACY )
            continue; // this is "Import non-KiCad schematic"

        IO_RELEASER<SCH_IO> pi( SCH_IO_MGR::FindPlugin( fileType ) );

        if( !pi )
            continue;

        const IO_BASE::IO_FILE_DESC& desc = pi->GetSchematicFileDesc();

        if( desc.m_FileExtensions.empty() || !desc.m_CanRead )
            continue;

        if( !fileFiltersStr.IsEmpty() )
            fileFiltersStr += wxChar( '|' );

        fileFiltersStr += desc.FileFilter();

        for( const std::string& ext : desc.m_FileExtensions )
            allWildcardsStr << wxS( "*." ) << formatWildcardExt( ext ) << wxS( ";" );
    }

    fileFiltersStr = _( "All supported formats" ) + wxS( "|" ) + allWildcardsStr + wxS( "|" )
                     + fileFiltersStr;

    wxFileDialog dlg( this, _( "Import Schematic" ), path, wxEmptyString, fileFiltersStr,
                      wxFD_OPEN | wxFD_FILE_MUST_EXIST ); // TODO

    FILEDLG_IMPORT_NON_KICAD importOptions( eeconfig()->m_System.show_import_issues );
    dlg.SetCustomizeHook( importOptions );

    KIPLATFORM::UI::AllowNetworkFileSystems( &dlg );

    if( dlg.ShowModal() == wxID_CANCEL )
        return;

    eeconfig()->m_System.show_import_issues = importOptions.GetShowIssues();

    // Don't leave dangling pointers to previously-opened document.
    m_toolManager->GetTool<SCH_SELECTION_TOOL>()->ClearSelection();
    ClearUndoRedoList();
    ClearRepeatItemsList();

    if( setProject )
    {
        Schematic().SetProject( nullptr );
        GetSettingsManager()->UnloadProject( &Prj(), false );

        // Clear view before destroying schematic as repaints depend on schematic being valid
        SetScreen( nullptr );

        Schematic().Reset();

        wxFileName projectFn( dlg.GetPath() );
        projectFn.SetExt( FILEEXT::ProjectFileExtension );
        GetSettingsManager()->LoadProject( projectFn.GetFullPath() );
    }

    wxFileName fn = dlg.GetPath();

    if( !fn.IsFileReadable() )
    {
        wxLogError( _( "Insufficient permissions to read file '%s'." ), fn.GetFullPath() );
        return;
    }

    SCH_IO_MGR::SCH_FILE_T pluginType = SCH_IO_MGR::SCH_FILE_T::SCH_FILE_UNKNOWN;

    for( const SCH_IO_MGR::SCH_FILE_T& fileType : SCH_IO_MGR::SCH_FILE_T_vector )
    {
        IO_RELEASER<SCH_IO> pi( SCH_IO_MGR::FindPlugin( fileType ) );

        if( !pi )
            continue;

        if( pi->CanReadSchematicFile( fn.GetFullPath() ) )
        {
            pluginType = fileType;
            break;
        }
    }

    if( pluginType == SCH_IO_MGR::SCH_FILE_T::SCH_FILE_UNKNOWN )
    {
        wxLogError( _( "No loader can read the specified file: '%s'." ), fn.GetFullPath() );
        CreateDefaultScreens();
        SetScreen( Schematic().RootScreen() );
        return;
    }

    importFile( dlg.GetPath(), pluginType );

    RefreshCanvas();
}


bool SCH_EDIT_FRAME::saveSchematicFile( SCH_SHEET* aSheet, const wxString& aSavePath )
{
    wxString msg;
    wxFileName schematicFileName;
    wxFileName oldFileName;
    bool success;

    SCH_SCREEN* screen = aSheet->GetScreen();

    wxCHECK( screen, false );

    // Cannot save to nowhere
    if( aSavePath.IsEmpty() )
        return false;

    // Construct the name of the file to be saved
    schematicFileName = Prj().AbsolutePath( aSavePath );
    oldFileName = schematicFileName;

    // Write through symlinks, don't replace them
    WX_FILENAME::ResolvePossibleSymlinks( schematicFileName );

    if( !schematicFileName.DirExists() )
    {
        if( !wxMkdir( schematicFileName.GetPath() ) )
        {
            msg.Printf( _( "Error saving schematic file '%s'.\n%s" ),
                        schematicFileName.GetFullPath(),
                        "Could not create directory: %s" + schematicFileName.GetPath() );
            DisplayError( this, msg );

            return false;
        }
    }

    if( !IsWritable( schematicFileName ) )
        return false;

    wxFileName projectFile( schematicFileName );

    projectFile.SetExt( FILEEXT::ProjectFileExtension );

    if( projectFile.FileExists() )
    {
        // Save various ERC settings, such as violation severities (which may have been edited
        // via the ERC dialog as well as the Schematic Setup dialog), ERC exclusions, etc.
        saveProjectSettings();
    }

    // Save
    wxLogTrace( traceAutoSave, wxS( "Saving file " ) + schematicFileName.GetFullPath() );

    if( m_infoBar->GetMessageType() == WX_INFOBAR::MESSAGE_TYPE::OUTDATED_SAVE )
        m_infoBar->Dismiss();

    SCH_IO_MGR::SCH_FILE_T pluginType = SCH_IO_MGR::GuessPluginTypeFromSchPath(
            schematicFileName.GetFullPath() );

    if( pluginType == SCH_IO_MGR::SCH_FILE_UNKNOWN )
        pluginType = SCH_IO_MGR::SCH_KICAD;

    IO_RELEASER<SCH_IO> pi( SCH_IO_MGR::FindPlugin( pluginType ) );

    // On Windows, ensure the target file is writeable by clearing problematic attributes like
    // hidden or read-only. This can happen when files are synced via cloud services.
    if( schematicFileName.FileExists() )
        KIPLATFORM::IO::MakeWriteable( schematicFileName.GetFullPath() );

    try
    {
        pi->SaveSchematicFile( schematicFileName.GetFullPath(), aSheet, &Schematic() );
        success = true;
    }
    catch( const IO_ERROR& ioe )
    {
        msg.Printf( _( "Error saving schematic file '%s'.\n%s" ),
                    schematicFileName.GetFullPath(),
                    ioe.What() );
        DisplayError( this, msg );

        success = false;
    }

    if( success )
    {
        screen->SetContentModified( false );
        LixteenClearSessionStageRedirect( schematicFileName.GetFullPath(), true );

        msg.Printf( _( "File '%s' saved." ),  screen->GetFileName() );
        SetStatusText( msg, 0 );
    }

    return success;
}


bool PrepareSaveAsFiles( SCHEMATIC& aSchematic, SCH_SCREENS& aScreens,
                         const wxFileName& aOldRoot, const wxFileName& aNewRoot,
                         bool aSaveCopy, bool aCopySubsheets, bool aIncludeExternSheets,
                         std::unordered_map<SCH_SCREEN*, wxString>& aFilenameMap,
                         wxString& aErrorMsg )
{
    SCH_SCREEN* screen;

    for( size_t i = 0; i < aScreens.GetCount(); i++ )
    {
        screen = aScreens.GetScreen( i );

        wxCHECK2( screen, continue );

        if( screen == aSchematic.RootScreen() )
            continue;

        wxFileName src = screen->GetFileName();

        if( !src.IsAbsolute() )
            src.MakeAbsolute( aOldRoot.GetPath() );

        bool internalSheet = src.GetPath().StartsWith( aOldRoot.GetPath() );

        if( aCopySubsheets && ( internalSheet || aIncludeExternSheets ) )
        {
            wxFileName dest = src;

            if( internalSheet && dest.MakeRelativeTo( aOldRoot.GetPath() ) )
                dest.MakeAbsolute( aNewRoot.GetPath() );
            else
                dest.Assign( aNewRoot.GetPath(), dest.GetFullName() );

            wxLogTrace( tracePathsAndFiles,
                        wxS( "Moving schematic from '%s' to '%s'." ),
                        screen->GetFileName(),
                        dest.GetFullPath() );

            if( !dest.DirExists() && !dest.Mkdir() )
            {
                aErrorMsg.Printf( _( "Folder '%s' could not be created.\n\n"
                                     "Make sure you have write permissions and try again." ),
                                 dest.GetPath() );
                return false;
            }

            if( aSaveCopy )
                aFilenameMap[screen] = dest.GetFullPath();
            else
                screen->SetFileName( dest.GetFullPath() );
        }
        else
        {
            if( aSaveCopy )
                aFilenameMap[screen] = wxString();

            screen->SetFileName( src.GetFullPath() );
        }
    }

    for( SCH_SHEET_PATH& sheet : aSchematic.Hierarchy() )
    {
        if( !sheet.Last()->IsTopLevelSheet() )
            sheet.MakeFilePathRelativeToParentSheet();
    }

    return true;
}

bool SCH_EDIT_FRAME::SaveProject( bool aSaveAs )
{
    wxString msg;
    SCH_SCREEN* screen;
    SCH_SCREENS screens( Schematic().Root() );
    bool        saveCopy          = aSaveAs && !Kiface().IsSingle();
    bool        success           = true;
    bool        updateFileHistory = false;
    bool        createNewProject  = false;
    bool        copySubsheets     = false;
    bool        includeExternSheets = false;

    // I want to see it in the debugger, show me the string!  Can't do that with wxFileName.
    wxString    fileName = Prj().AbsolutePath( Schematic().Root().GetFileName() );
    wxFileName  fn = fileName;

    // Path to save each screen to: will be the stored filename by default, but is overwritten by
    // a Save As Copy operation.
    std::unordered_map<SCH_SCREEN*, wxString> filenameMap;

    // Handle "Save As" and saving a new project/schematic for the first time in standalone
    if( Prj().IsNullProject() || aSaveAs )
    {
        // Null project should only be possible in standalone mode.
        wxCHECK( Kiface().IsSingle() || aSaveAs, false );

        wxFileName newFileName;
        wxFileName savePath( Prj().GetProjectFullName() );

        if( !savePath.IsOk() || !savePath.IsDirWritable() )
        {
            savePath = GetMruPath();

            if( !savePath.IsOk() || !savePath.IsDirWritable() )
                savePath = PATHS::GetDefaultUserProjectsPath();
        }

        if( savePath.HasExt() )
            savePath.SetExt( FILEEXT::KiCadSchematicFileExtension );
        else
            savePath.SetName( wxEmptyString );

        wxFileDialog dlg( this, _( "Schematic Files" ), savePath.GetPath(), savePath.GetFullName(),
                          FILEEXT::KiCadSchematicFileWildcard(),
                          wxFD_SAVE | wxFD_OVERWRITE_PROMPT );

        FILEDLG_HOOK_SAVE_PROJECT newProjectHook;

        // Add a "Create a project" checkbox in standalone mode and one isn't loaded
        if( Kiface().IsSingle() || aSaveAs )
        {
            dlg.SetCustomizeHook( newProjectHook );
        }

        KIPLATFORM::UI::AllowNetworkFileSystems( &dlg );

        if( dlg.ShowModal() == wxID_CANCEL )
            return false;

        newFileName = EnsureFileExtension( dlg.GetPath(), FILEEXT::KiCadSchematicFileExtension );

        if( ( !newFileName.DirExists() && !newFileName.Mkdir() ) ||
            !newFileName.IsDirWritable() )
        {
            msg.Printf( _( "Folder '%s' could not be created.\n\n"
                           "Make sure you have write permissions and try again." ),
                        newFileName.GetPath() );

            KICAD_MESSAGE_DIALOG dlgBadPath( this, msg, _( "Error" ),
                                             wxOK | wxICON_EXCLAMATION | wxCENTER );

            dlgBadPath.ShowModal();
            return false;
        }

        if( newProjectHook.IsAttachedToDialog() )
        {
            createNewProject = newProjectHook.GetCreateNewProject();
            copySubsheets = newProjectHook.GetCopySubsheets();
            includeExternSheets = newProjectHook.GetIncludeExternSheets();
        }

        if( !saveCopy )
        {
            Schematic().Root().SetFileName( newFileName.GetFullName() );
            Schematic().RootScreen()->SetFileName( newFileName.GetFullPath() );
            updateFileHistory = true;
        }
        else
        {
            filenameMap[Schematic().RootScreen()] = newFileName.GetFullPath();
        }

        if( !PrepareSaveAsFiles( Schematic(), screens, fn, newFileName, saveCopy,
                                 copySubsheets, includeExternSheets, filenameMap, msg ) )
        {
            KICAD_MESSAGE_DIALOG dlgBadFilePath( this, msg, _( "Error" ),
                                                 wxOK | wxICON_EXCLAMATION | wxCENTER );

            dlgBadFilePath.ShowModal();
            return false;
        }
    }
    else if( !fn.FileExists() )
    {
        // File doesn't exist yet; true if we just imported something
        updateFileHistory = true;
    }
    else if( screens.GetFirst() && screens.GetFirst()->GetFileFormatVersionAtLoad() < SEXPR_SCHEMATIC_FILE_VERSION )
    {
        // Allow the user to save un-edited files in new format
    }
    else if( !IsContentModified() )
    {
        return true;
    }

    if( filenameMap.empty() || !saveCopy )
    {
        for( size_t i = 0; i < screens.GetCount(); i++ )
            filenameMap[screens.GetScreen( i )] = screens.GetScreen( i )->GetFileName();
    }

    // Warn user on potential file overwrite.  This can happen on shared sheets.
    wxArrayString overwrittenFiles;
    wxArrayString lockedFiles;

    for( size_t i = 0; i < screens.GetCount(); i++ )
    {
        screen = screens.GetScreen( i );

        wxCHECK2( screen, continue );

        // Convert legacy schematics file name extensions for the new format.
        wxFileName tmpFn = filenameMap[screen];

        if( !tmpFn.IsOk() )
            continue;

        if( tmpFn.FileExists() && !tmpFn.IsFileWritable() )
            lockedFiles.Add( tmpFn.GetFullPath() );

        if( tmpFn.GetExt() == FILEEXT::KiCadSchematicFileExtension )
            continue;

        tmpFn.SetExt( FILEEXT::KiCadSchematicFileExtension );

        if( tmpFn.FileExists() )
            overwrittenFiles.Add( tmpFn.GetFullPath() );
    }

    if( !lockedFiles.IsEmpty() )
    {
        for( const wxString& lockedFile : lockedFiles )
        {
            if( msg.IsEmpty() )
                msg = lockedFile;
            else
                msg += "\n" + lockedFile;
        }

        wxRichMessageDialog dlg( this, wxString::Format( _( "Failed to save %s." ),
                                                         Schematic().Root().GetFileName() ),
                                 _( "Locked File Warning" ),
                                 wxOK | wxICON_WARNING | wxCENTER );
        dlg.SetExtendedMessage( _( "You do not have write permissions to:\n\n" ) + msg );

        dlg.ShowModal();
        return false;
    }

    if( !overwrittenFiles.IsEmpty() )
    {
        for( const wxString& overwrittenFile : overwrittenFiles )
        {
            if( msg.IsEmpty() )
                msg = overwrittenFile;
            else
                msg += "\n" + overwrittenFile;
        }

        wxRichMessageDialog dlg( this, _( "Saving will overwrite existing files." ),
                                 _( "Save Warning" ),
                                 wxOK | wxCANCEL | wxCANCEL_DEFAULT | wxCENTER |
                                 wxICON_EXCLAMATION );
        dlg.ShowDetailedText( _( "The following files will be overwritten:\n\n" ) + msg );
        dlg.SetOKCancelLabels( KICAD_MESSAGE_DIALOG::ButtonLabel( _( "Overwrite Files" ) ),
                               KICAD_MESSAGE_DIALOG::ButtonLabel( _( "Abort Project Save" ) ) );

        if( dlg.ShowModal() == wxID_CANCEL )
            return false;
    }

    screens.BuildClientSheetPathList();

    std::vector<wxString> savedSheetPaths;

    for( size_t i = 0; i < screens.GetCount(); i++ )
    {
        screen = screens.GetScreen( i );

        wxCHECK2( screen, continue );

        // Convert legacy schematics file name extensions for the new format.
        wxFileName tmpFn = filenameMap[screen];

        if( tmpFn.IsOk() && tmpFn.GetExt() != FILEEXT::KiCadSchematicFileExtension )
        {
            updateFileHistory = true;
            tmpFn.SetExt( FILEEXT::KiCadSchematicFileExtension );

            for( EDA_ITEM* item : screen->Items().OfType( SCH_SHEET_T ) )
            {
                SCH_SHEET* sheet = static_cast<SCH_SHEET*>( item );
                wxFileName sheetFileName = sheet->GetFileName();

                if( !sheetFileName.IsOk()
                    || sheetFileName.GetExt() == FILEEXT::KiCadSchematicFileExtension )
                    continue;

                sheetFileName.SetExt( FILEEXT::KiCadSchematicFileExtension );
                sheet->SetFileName( sheetFileName.GetFullPath() );
                UpdateItem( sheet );
            }

            filenameMap[screen] = tmpFn.GetFullPath();

            if( !saveCopy )
                screen->SetFileName( tmpFn.GetFullPath() );
        }

        // Do not save sheet symbols with no valid filename set
        if( !tmpFn.IsOk() )
            continue;

        std::vector<SCH_SHEET_PATH>& sheets = screen->GetClientSheetPaths();

        if( sheets.size() == 1 )
            screen->SetVirtualPageNumber( 1 );
        else
            screen->SetVirtualPageNumber( 0 );  // multiple uses; no way to store the real sheet #

        // This is a new schematic file so make sure it has a unique ID.
        if( !saveCopy && tmpFn.GetFullPath() != screen->GetFileName() )
            screen->AssignNewUuid();

        bool savedThisSheet = saveSchematicFile( screens.GetSheet( i ), tmpFn.GetFullPath() );

        if( savedThisSheet )
            savedSheetPaths.push_back( tmpFn.GetFullPath() );

        success &= savedThisSheet;
    }

    if( success )
    {
        if( m_autoSaveTimer )
            m_autoSaveTimer->Stop();

        m_autoSavePending = false;
        m_autoSaveRequired = false;
    }

    if( aSaveAs && success )
        LockFile( Schematic().RootScreen()->GetFileName() );

    if( updateFileHistory )
        UpdateFileHistory( Schematic().RootScreen()->GetFileName() );

    // Save the sheet name map to the project file
    std::vector<FILE_INFO_PAIR>& sheets = Prj().GetProjectFile().GetSheets();
    sheets.clear();

    for( SCH_SHEET_PATH& sheetPath : Schematic().Hierarchy() )
    {
        SCH_SHEET* sheet = sheetPath.Last();

        wxCHECK2( sheet, continue );

        // Do not save the virtual root sheet
        if( !sheet->IsVirtualRootSheet() )
        {
            sheets.emplace_back( std::make_pair( sheet->m_Uuid, sheet->GetName() ) );
        }
    }

    wxFileName projectPath;

    if( !Prj().IsNullProject() && !Prj().GetProjectFullName().IsEmpty() )
    {
        projectPath.Assign( Prj().GetProjectFullName() );
    }
    else
    {
        wxASSERT( filenameMap.count( Schematic().RootScreen() ) );
        projectPath.Assign( filenameMap.at( Schematic().RootScreen() ) );
        projectPath.SetExt( FILEEXT::ProjectFileExtension );
    }

    if( Prj().IsNullProject() || ( aSaveAs && !saveCopy ) )
    {
        Prj().SetReadOnly( !createNewProject );
        GetSettingsManager()->SaveProjectAs( projectPath.GetFullPath() );
    }
    else if( saveCopy && createNewProject )
    {
        GetSettingsManager()->SaveProjectCopy( projectPath.GetFullPath() );
    }
    else
    {
        SaveProjectLocalSettings();
        saveProjectSettings();
    }

    // Record a full project snapshot so related files (symbols, libs, sheets) are captured.
    // Skip when running standalone without a project loaded - the save path can land
    // anywhere on the filesystem and there is no project context for a snapshot.
    if( success && !Prj().IsNullProject() )
    {
        Kiway().LocalHistory().RunRegisteredSaversAndCommit( Prj().GetProjectPath(), wxS( "SCH Save" ), wxS( "sch" ) );

        // Drop the autosave files for the sheets we just persisted.  Scope to those
        // sources so other dirty sheets (and any open PCB) keep their autosaves until
        // they are saved themselves; otherwise a Save All across editors would lose
        // recovery data for files this save did not write.
        // RunRegisteredSaversAndCommit above is a no-op when format is ZIP, and
        // RemoveAutosaveFiles is conversely a no-op in INCREMENTAL mode.
        Kiway().LocalHistory().RemoveAutosaveFiles( Prj().GetProjectPath(), savedSheetPaths );
    }

    WX_STRING_REPORTER backupReporter;

    if( !Kiface().IsSingle() )
        GetSettingsManager()->TriggerBackupIfNeeded( backupReporter );

    // Restore the virtual page numbers that were modified during save. When saving, screens are
    // assigned page number 1 (single use) or 0 (multiple uses) for serialization purposes.
    // We restore all screens here, not just the current one, because other code paths (e.g.
    // ERC tree model, temporary sheet switches) may read any screen's virtual page number.
    for( const SCH_SHEET_PATH& sheet : Schematic().Hierarchy() )
        sheet.LastScreen()->SetVirtualPageNumber( sheet.GetVirtualPageNumber() );

    SetSheetNumberAndCount();

    if( GetCanvas() && GetCanvas()->GetView() )
    {
        GetCanvas()->GetView()->RefreshDrawingSheetPageInfo();
        GetCanvas()->Refresh();
    }

    updateTitle();

    if( auto* control = m_toolManager->GetTool<SCH_EDITOR_CONTROL>() )
    {
        if( success && !saveCopy )
            control->RecordUndoSavepoint();
        else
            control->ForgetUndoSavepoint();
    }

    if( m_infoBar->GetMessageType() == WX_INFOBAR::MESSAGE_TYPE::OUTDATED_SAVE )
        m_infoBar->Dismiss();

    if( backupReporter.HasMessage() )
    {
        wxString backupMsg = backupReporter.GetMessages();
        m_infoBar->ShowMessageFor( backupMsg.Trim(), 10000, wxICON_WARNING );
    }

    return success;
}


// AD embeds its template primitives on each page. Persist a real, portable
// empty layout so opening or plotting the project cannot add a second frame.
static wxString ensureAltiumLayout( const wxString& aDirectory )
{
    const wxString layout = DS_DATA_MODEL::EmptyLayout();

    for( unsigned i = 0; i < 1000; ++i )
    {
        wxString name = i ? wxString::Format( "ViaLeap-blank-%u.kicad_wks", i )
                          : wxString( "ViaLeap-blank.kicad_wks" );
        wxFileName path( aDirectory, name );
        wxFile file;

        if( path.FileExists() )
        {
            wxString existing;
            if( !file.Open( path.GetFullPath(), wxFile::read )
                || file.Length() != static_cast<wxFileOffset>( layout.utf8_str().length() )
                || !file.ReadAll( &existing, wxConvUTF8 ) || existing != layout )
                continue;
        }
        else if( !file.Create( path.GetFullPath(), false ) || !file.Write( layout, wxConvUTF8 )
                 || !file.Close() )
        {
            THROW_IO_ERROR( wxString::Format( _( "Cannot write drawing sheet '%s'." ),
                                              path.GetFullPath() ) );
        }

        return wxString( "${KIPRJMOD}/" ) + name;
    }

    THROW_IO_ERROR( _( "Cannot reserve an empty drawing sheet for the Altium project." ) );
}


bool SCH_EDIT_FRAME::importFile( const wxString& aFileName, int aFileType,
                                 const std::map<std::string, UTF8>* aProperties )
{
    wxFileName             filename( aFileName );
    wxFileName             newfilename;
    SCH_IO_MGR::SCH_FILE_T fileType = (SCH_IO_MGR::SCH_FILE_T) aFileType;

    wxCommandEvent changingEvt( EDA_EVT_SCHEMATIC_CHANGING );
    ProcessEventLocally( changingEvt );

    if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
        statusBar->ClearWarningMessages( "load" );

    WX_STRING_REPORTER loadReporter;
    LOAD_INFO_REPORTER_SCOPE loadReporterScope( &loadReporter );

    std::unique_ptr<SCHEMATIC> newSchematic = std::make_unique<SCHEMATIC>( &Prj() );

    const bool managedImport = aProperties && aProperties->count( "lixteen_managed_import" );
    const bool nonInteractive = managedImport || ( aProperties && aProperties->count( "lixteen_non_interactive" ) );
    bool       importFailed = false;

    if( managedImport )
        s_lastSchImportDiagnostics.clear();

    switch( fileType )
    {
    case SCH_IO_MGR::SCH_ALTIUM:
    case SCH_IO_MGR::SCH_CADSTAR_ARCHIVE:
    case SCH_IO_MGR::SCH_EAGLE:
    case SCH_IO_MGR::SCH_LTSPICE:
    case SCH_IO_MGR::SCH_EASYEDA:
    case SCH_IO_MGR::SCH_EASYEDAPRO:
    case SCH_IO_MGR::SCH_PADS:
    case SCH_IO_MGR::SCH_GEDA:
    case SCH_IO_MGR::SCH_ORCAD:
    {
        // We insist on caller sending us an absolute path, if it does not, we say it's a bug.
        // Unless we are passing the files in aproperties, in which case aFileName can be empty.
        wxCHECK_MSG( aFileName.IsEmpty() || filename.IsAbsolute(), false,
                     wxS( "Import schematic: path is not absolute!" ) );

        try
        {
            IO_RELEASER<SCH_IO>                pi( SCH_IO_MGR::FindPlugin( fileType ) );
            DIALOG_HTML_REPORTER               errorReporter( this );
            LIXTEEN_SCH_IMPORT_SILENT_PROGRESS silentProgress;
            std::unique_ptr<WX_PROGRESS_REPORTER> modalProgress;

            if( !nonInteractive )
                modalProgress = std::make_unique<WX_PROGRESS_REPORTER>( this, _( "Import Schematic" ), 1, PR_CAN_ABORT );

            PROGRESS_REPORTER* activeProgress = modalProgress ? static_cast<PROGRESS_REPORTER*>( modalProgress.get() )
                                                              : static_cast<PROGRESS_REPORTER*>( &silentProgress );

            if( PROJECT_CHOOSER_PLUGIN* c_pi = dynamic_cast<PROJECT_CHOOSER_PLUGIN*>( pi.get() ) )
            {
                if( nonInteractive )
                {
                    c_pi->RegisterCallback(
                            [&]( const std::vector<IMPORT_PROJECT_DESC>& aDescs )
                            {
                                if( aDescs.size() > 1 )
                                {
                                    loadReporter.Report(
                                            wxString::Format( _( "Multiple schematic targets found (%zu); auto-selecting '%s'." ),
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
                    c_pi->RegisterCallback( std::bind( DIALOG_IMPORT_CHOOSE_PROJECT::RunModal,
                                                       this, std::placeholders::_1 ) );
                }
            }

            if( nonInteractive )
                pi->SetReporter( &loadReporter );
            else if( eeconfig()->m_System.show_import_issues )
                pi->SetReporter( errorReporter.m_Reporter );
            else
                pi->SetReporter( &NULL_REPORTER::GetInstance() );

            pi->SetProgressReporter( activeProgress );

            std::unique_ptr<wxLogNull> nonInteractiveLogGuard;
            if( nonInteractive )
                nonInteractiveLogGuard = std::make_unique<wxLogNull>();

            SCH_SHEET* loadedSheet = pi->LoadSchematicFile( aFileName, newSchematic.get(), nullptr,
                                                            aProperties );
            nonInteractiveLogGuard.reset();

            SetSchematic( newSchematic.release() );

            const bool hasValidImport = ( loadedSheet != nullptr ) || !Schematic().GetTopLevelSheets().empty();

            if( hasValidImport )
            {
                if( loadedSheet && loadedSheet != &Schematic().Root()
                    && Schematic().GetTopLevelSheets().size() <= 1 )
                {
                    if( Schematic().GetTopLevelSheets().empty()
                        || Schematic().GetTopLevelSheet( 0 ) != loadedSheet )
                    {
                        Schematic().SetTopLevelSheets( { loadedSheet } );
                    }
                }

                wxString              cacheNick;
                std::vector<wxString> sourceLibs;
                IMPORT_PROJ_PROPS::ReadFootprintProps( aProperties, cacheNick, sourceLibs );

                if( cacheNick.IsEmpty() )
                    cacheNick = IMPORT_PROJ_PROPS::MakeCacheNickname( Prj().GetProjectName() );

                // re-link footprint fields to the project lib so update-from-schematic works
                {
                    SCH_FOOTPRINT_FIELD_RECONCILER fpReconciler( cacheNick, sourceLibs,
                                                                 &loadReporter );
                    fpReconciler.Reconcile( Schematic() );
                }

                // extract all imported schematic symbols into self-contained <cacheNick>.kicad_sym
                LixteenExtractAndRegisterImportedSymbols( Schematic(), Prj(), cacheNick, sourceLibs,
                                                          loadReporter );

                if( !nonInteractive && errorReporter.m_Reporter->HasMessage() )
                {
                    errorReporter.m_Reporter->Flush(); // Build HTML messages
                    errorReporter.ShowModal();
                }

                // Non-KiCad schematics do not use a drawing-sheet (or if they do, it works
                // differently to KiCad), so set it to an empty one.
                DS_DATA_MODEL& drawingSheet = DS_DATA_MODEL::GetTheInstance();
                drawingSheet.SetEmptyLayout();
                if( fileType == SCH_IO_MGR::SCH_ALTIUM && !Prj().GetProjectPath().empty() )
                {
                    const auto path = ensureAltiumLayout( Prj().GetProjectPath() );
                    BASE_SCREEN::m_DrawingSheetFileName = path;
                    Schematic().Settings().m_SchDrawingSheetFileName = path;

                    if( GetCanvas() && GetCanvas()->GetView() )
                    {
                        if( auto* ds = GetCanvas()->GetView()->GetDrawingSheet() )
                            ds->SetDrawingSheetFile( path );
                    }
                }
                else
                {
                    BASE_SCREEN::m_DrawingSheetFileName = "empty.kicad_wks";
                }

                newfilename.SetPath( Prj().GetProjectPath() );
                newfilename.SetName( Prj().GetProjectName() );
                newfilename.SetExt( FILEEXT::KiCadSchematicFileExtension );

                LixteenNormalizeImportedSheetPaths( Schematic(), Prj().GetProjectPath(),
                                                    Prj().GetProjectName() );
                Schematic().RefreshHierarchy();

                if( SCH_SHEET* firstTop = Schematic().GetTopLevelSheet( 0 ) )
                {
                    SCH_SHEET_PATH firstPath;
                    firstPath.push_back( firstTop );
                    Schematic().SetCurrentSheet( firstPath );
                }

                SetScreen( Schematic().RootScreen() );

                {
                    SCH_SHEET_LIST sheetList = Schematic().Hierarchy();

                    if( sheetList.AllSheetPageNumbersEmpty() )
                        sheetList.SetInitialPageNumbers();
                    else
                        sheetList.RepairPageNumbers();

                    SCH_SCREENS allScreens( Schematic().Root() );

                    for( SCH_SCREEN* sc = allScreens.GetFirst(); sc; sc = allScreens.GetNext() )
                        sc->SetContentModified();
                }

                LixteenAlignImportedSchematicToGrid( Schematic() );

                activeProgress->Report( _( "Updating connections..." ) );

                if( !activeProgress->KeepRefreshing() )
                    THROW_IO_ERROR( _( "File import canceled by user." ) );

                RecalculateConnections( nullptr, GLOBAL_CLEANUP, activeProgress );

                // Only perform the dangling end test on root sheet.
                GetScreen()->TestDanglingEnds();
            }
            else
            {
                importFailed = true;
                loadReporter.Report(
                        wxString::Format( _( "Schematic plugin returned no sheets for '%s'." ), aFileName ),
                        RPT_SEVERITY_ERROR );
                CreateDefaultScreens();
            }
        }
        catch( const IO_ERROR& ioe )
        {
            importFailed = true;
            // Do not leave g_RootSheet == NULL because it is expected to be
            // a valid sheet. Therefore create a dummy empty root sheet and screen.
            CreateDefaultScreens();
            m_toolManager->RunAction( ACTIONS::zoomFitScreen );

            wxString msg = wxString::Format( _( "Error loading schematic '%s'." ), aFileName );
            loadReporter.Report( msg + wxS( ": " ) + ioe.What(), RPT_SEVERITY_ERROR );

            if( !nonInteractive )
                DisplayErrorMessage( this, msg, ioe.What() );

            msg.Printf( _( "Failed to load '%s'." ), aFileName );
            SetMsgPanel( wxEmptyString, msg );
        }
        catch( const std::exception& exc )
        {
            importFailed = true;
            CreateDefaultScreens();
            m_toolManager->RunAction( ACTIONS::zoomFitScreen );

            wxString msg = wxString::Format( _( "Unhandled exception occurred loading schematic "
                                                "'%s'." ), aFileName );
            loadReporter.Report( msg + wxS( ": " ) + wxString::FromUTF8( exc.what() ), RPT_SEVERITY_ERROR );

            if( !nonInteractive )
                DisplayErrorMessage( this, msg, exc.what() );

            msg.Printf( _( "Failed to load '%s'." ), aFileName );
            SetMsgPanel( wxEmptyString, msg );
        }

        ClearUndoRedoList();
        ClearRepeatItemsList();

        if( GetScreen() )
            GetScreen()->m_zoomInitialized = false;

        initScreenZoom();
        SetSheetNumberAndCount();
        SyncView();

        UpdateHierarchyNavigator( false, true );
        EnsureMultiSheetHierarchyVisible();
        UpdateVariantSelectionCtrl( m_schematic->GetVariantNamesForUI() );
        SetCurrentVariant( m_schematic->GetCurrentVariant() );

        {
            wxWeakRef<SCH_EDIT_FRAME> selfRef( this );
            CallAfter(
                    [selfRef]()
                    {
                        if( !selfRef || selfRef->IsBeingDeleted() || selfRef->m_isClosing
                            || !selfRef->m_toolManager || !selfRef->m_schematic )
                        {
                            return;
                        }
                        if( selfRef->m_netNavigator && selfRef->m_netNavigator->IsEmpty() )
                        {
                            selfRef->RefreshNetNavigator();
                        }
                    } );
        }

        wxCommandEvent e( EDA_EVT_SCHEMATIC_CHANGED );
        ProcessEventLocally( e );

        for( wxEvtHandler* listener : m_schematicChangeListeners )
        {
            wxCHECK2( listener, continue );

            // Use the windows variant when handling event messages in case there is any
            // special event handler pre and/or post processing specific to windows.
            wxWindow* win = dynamic_cast<wxWindow*>( listener );

            if( win )
                win->HandleWindowEvent( e );
            else
                listener->SafelyProcessEvent( e );
        }

        updateTitle();

        if( !importFailed && ( managedImport || !Prj().IsNullProject() ) )
        {
            if( !SaveProject( false ) )
            {
                importFailed = true;
                loadReporter.Report( _( "Failed to save converted KiCad schematic project files." ),
                                     RPT_SEVERITY_ERROR );
            }
        }

        if( managedImport )
        {
            LixteenRecordSchMessages( loadReporter,
                                      importFailed ? lixteen::workbench::DiagnosticSeverity::Error
                                                   : lixteen::workbench::DiagnosticSeverity::Info );
        }

        if( KISTATUSBAR* statusBar = dynamic_cast<KISTATUSBAR*>( GetStatusBar() ) )
            statusBar->AddWarningMessages( "load", loadReporter.GetMessages() );

        break;
    }

    default:
        importFailed = true;
        break;
    }

    return !importFailed;
}


bool SCH_EDIT_FRAME::AskToSaveChanges()
{
    SCH_SCREENS screenList( Schematic().Root() );

    // Save any currently open and modified project files.
    for( SCH_SCREEN* screen = screenList.GetFirst(); screen; screen = screenList.GetNext() )
    {
        SIMULATOR_FRAME* simFrame = (SIMULATOR_FRAME*) Kiway().Player( FRAME_SIMULATOR, false );

        // Simulator must be closed before loading another schematic, otherwise it may crash.
        // If there are any changes in the simulator the user will be prompted to save them.
        if( simFrame && !simFrame->Close() )
            return false;

        if( screen->IsContentModified() )
        {
            if( !HandleUnsavedChanges( this, _( "The current schematic has been modified.  "
                                                "Save changes?" ),
                                       [&]() -> bool
                                       {
                                           return SaveProject();
                                       } ) )
            {
                return false;
            }
        }
    }

    return true;
}


namespace
{

struct LIXTEEN_PARKED_SCH_BUNDLE final : public LIXTEEN_PARKED_DOC_BUNDLE
{
    std::unique_ptr<SCHEMATIC>      schematic;
    std::vector<PICKED_ITEMS_LIST*> undoCommands;
    std::vector<PICKED_ITEMS_LIST*> redoCommands;
    wxString                        primaryFilePath;
    std::vector<wxString>           trackedFilePaths;
    wxString                        savedActiveSheetFile;
    VECTOR2D                        viewCenter       = VECTOR2D( 0.0, 0.0 );
    double                          viewScale        = 1.0;
    bool                            hasSavedViewport = false;
    bool                            isModified       = false;
    std::uint64_t                   estimatedBytes   = 0;

    ~LIXTEEN_PARKED_SCH_BUNDLE() override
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
        schematic.reset();
    }

    FRAME_T GetFrameType() const override { return FRAME_SCH; }

    wxString GetPrimaryFilePath() const override { return primaryFilePath; }

    std::vector<wxString> GetTrackedFilePaths() const override
    {
        std::vector<wxString> out;
        out.reserve( trackedFilePaths.size() * 2 );
        for( const wxString& fp : trackedFilePaths )
        {
            if( fp.IsEmpty() )
                continue;
            out.push_back( fp );
            const wxString staged = LixteenResolveSessionStageReadPath( fp );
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
        if( schematic && schematic->IsValid() )
        {
            SCH_SCREENS allScreens( schematic->Root() );
            for( size_t i = 0; i < allScreens.GetCount(); ++i )
            {
                if( SCH_SCREEN* sc = allScreens.GetScreen( i ) )
                    sc->SetContentModified( false );
            }
        }
    }
};

std::uint64_t EstimateParkedSchematicBytes( SCHEMATIC*                             aSch,
                                            const std::vector<PICKED_ITEMS_LIST*>& aUndo,
                                            const std::vector<PICKED_ITEMS_LIST*>& aRedo )
{
    if( !aSch )
        return 0;

    std::uint64_t total = 2ULL * 1024ULL * 1024ULL;
    if( aSch->IsValid() )
    {
        SCH_SCREENS screens( aSch->Root() );
        for( size_t i = 0; i < screens.GetCount(); ++i )
        {
            total += 262144ULL;
            if( SCH_SCREEN* sc = screens.GetScreen( i ) )
                total += static_cast<std::uint64_t>( sc->Items().size() ) * 2048ULL;
        }
    }
    total += static_cast<std::uint64_t>( aUndo.size() + aRedo.size() ) * 2048ULL;
    return total;
}

}  // namespace


void SCH_EDIT_FRAME::LixteenEnterEmptyStandby()
{
    if( auto* control = m_toolManager->GetTool<SCH_EDITOR_CONTROL>() )
        control->ForgetUndoSavepoint();

    if( m_isClosing || IsBeingDeleted() )
        return;

    // Simulator must be closed before swapping out the schematic, otherwise it holds raw pointers.
    if( Kiway().Player( FRAME_SIMULATOR, false ) )
        Kiway().PlayerClose( FRAME_SIMULATOR, true );

    m_crossProbeFlashTimer.Stop();
    m_crossProbeFlashing = false;
    m_crossProbeFlashItems.clear();
    lixteen::wb::LixteenStopTargetBeacon( this );

    if( m_toolManager && m_schematic )
    {
        m_toolManager->RunAction( ACTIONS::cancelInteractive );
        m_toolManager->RunAction( ACTIONS::selectionClear );
    }

    if( m_infoBar )
        m_infoBar->Dismiss();

    wxCommandEvent changingEvt( EDA_EVT_SCHEMATIC_CHANGING );
    ProcessEventLocally( changingEvt );

    if( m_schematic )
        Kiway().LocalHistory().UnregisterSaver( m_schematic );

    ReleaseFile();
    ClearUndoRedoList();
    ClearRepeatItemsList();
    if( m_schematic )
        SetScreen( nullptr );
    if( m_toolManager )
    {
        if( SCH_INSPECTION_TOOL* insp = m_toolManager->GetTool<SCH_INSPECTION_TOOL>() )
            insp->Reset( TOOL_BASE::SUPERMODEL_RELOAD );
    }

    m_highlightedConn.clear();
    m_highlightedConnChanged = true;

    std::unique_ptr<SCHEMATIC> standby = std::make_unique<SCHEMATIC>( nullptr );
    standby->CreateDefaultScreens();
    if( SCH_SCREEN* rootSc = standby->RootScreen() )
    {
        rootSc->SetFileName( wxEmptyString );
        rootSc->SetContentModified( false );
    }

    // Atomically swap in standby without ever exposing m_schematic == nullptr, and without tying
    // standby to &Prj() so unloading/reloading projects never saves empty settings to .kicad_pro.
    SCHEMATIC* outgoing = m_schematic;
    if( outgoing )
    {
        outgoing->RemoveAllListeners();
        outgoing->SetProject( nullptr );
        outgoing->SetSchematicHolder( nullptr );
    }
    m_schematic = standby.release();
    m_schematic->SetSchematicHolder( this );
    delete outgoing;

    if( GetCanvas() && GetCanvas()->GetView() )
    {
        KIGFX::SCH_VIEW* view = GetCanvas()->GetView();
        static_cast<KIGFX::SCH_PAINTER*>( view->GetPainter() )->SetSchematic( m_schematic );
        if( m_toolManager )
        {
            m_toolManager->SetEnvironment( m_schematic, view, GetCanvas()->GetViewControls(),
                                           config(), this );
        }
    }
    SetScreen( m_schematic->RootScreen() );
    if( m_netNavigator )
        m_netNavigator->DeleteAllItems();
    UpdateHierarchyNavigator( false, true );

    wxCommandEvent changedEvt( EDA_EVT_SCHEMATIC_CHANGED );
    ProcessEventLocally( changedEvt );
    for( wxEvtHandler* listener : m_schematicChangeListeners )
    {
        if( !listener )
            continue;
        if( wxWindow* win = dynamic_cast<wxWindow*>( listener ) )
            win->HandleWindowEvent( changedEvt );
        else
            listener->SafelyProcessEvent( changedEvt );
    }

    updateTitle();
}


std::unique_ptr<LIXTEEN_PARKED_DOC_BUNDLE> SCH_EDIT_FRAME::LixteenParkCurrentDocumentForSwitch()
{
    if( m_isClosing || IsBeingDeleted() || !m_schematic || !HasLoadedProjectDocument() )
        return nullptr;

    if( Kiway().Player( FRAME_SIMULATOR, false ) )
        Kiway().PlayerClose( FRAME_SIMULATOR, true );

    m_crossProbeFlashTimer.Stop();
    m_crossProbeFlashing = false;
    m_crossProbeFlashItems.clear();
    lixteen::wb::LixteenStopTargetBeacon( this );

    if( m_toolManager )
    {
        m_toolManager->RunAction( ACTIONS::cancelInteractive );
        m_toolManager->RunAction( ACTIONS::selectionClear );
    }

    if( m_diffSymbolDialog )
    {
        m_diffSymbolDialog->Destroy();
        m_diffSymbolDialog = nullptr;
    }
    if( m_ercDialog )
    {
        m_ercDialog->Destroy();
        m_ercDialog = nullptr;
    }
    if( m_symbolFieldsTableDialog )
    {
        m_symbolFieldsTableDialog->Destroy();
        m_symbolFieldsTableDialog = nullptr;
    }
    if( m_findReplaceDialog )
    {
        m_findReplaceDialog->Destroy();
        m_findReplaceDialog = nullptr;
    }

    if( m_infoBar )
        m_infoBar->Dismiss();

    if( !Prj().IsNullProject() && Prj().GetLocalSettings().ShouldAutoSave() )
        SaveProjectLocalSettings();

    wxCommandEvent changingEvt( EDA_EVT_SCHEMATIC_CHANGING );
    ProcessEventLocally( changingEvt );

    Kiway().LocalHistory().UnregisterSaver( m_schematic );
    ReleaseFile();

    auto bundle                  = std::make_unique<LIXTEEN_PARKED_SCH_BUNDLE>();
    bundle->primaryFilePath      = Prj().AbsolutePath( m_schematic->GetFileName() );
    bundle->savedActiveSheetFile = GetActiveViewFileName();
    bundle->isModified           = IsContentModified();

    if( GetCanvas() && GetCanvas()->GetView() )
    {
        KIGFX::SCH_VIEW* view = GetCanvas()->GetView();
        if( view->GetScale() > 0.0 )
        {
            bundle->viewCenter       = view->GetCenter();
            bundle->viewScale        = view->GetScale();
            bundle->hasSavedViewport = true;
            if( SCH_SCREEN* curScreen = GetScreen() )
            {
                curScreen->m_LastZoomLevel   = view->GetScale();
                curScreen->m_ScrollCenter    = view->GetCenter();
                curScreen->m_zoomInitialized = true;
            }
        }
    }

    if( m_schematic->IsValid() )
    {
        SCH_SCREENS allScreens( m_schematic->Root() );
        for( size_t si = 0; si < allScreens.GetCount(); ++si )
        {
            SCH_SCREEN* sc = allScreens.GetScreen( si );
            if( !sc || sc->GetFileName().IsEmpty() )
                continue;
            const wxString absFp = Prj().AbsolutePath( sc->GetFileName() );
            bundle->trackedFilePaths.push_back( absFp );
            if( sc->IsContentModified() || LixteenHasSessionStageRedirect( absFp ) )
                bundle->isModified = true;
        }
    }
    if( bundle->trackedFilePaths.empty() && !bundle->primaryFilePath.IsEmpty() )
        bundle->trackedFilePaths.push_back( bundle->primaryFilePath );

    std::swap( bundle->undoCommands, m_undoList.m_CommandsList );
    std::swap( bundle->redoCommands, m_redoList.m_CommandsList );
    ClearRepeatItemsList();

    // Clear the GAL view while m_schematic is still live, then atomically swap in standby without
    // ever setting m_schematic = nullptr (preventing any tool/screen callback from dereferencing null).
    SetScreen( nullptr );
    if( m_toolManager )
    {
        if( SCH_INSPECTION_TOOL* insp = m_toolManager->GetTool<SCH_INSPECTION_TOOL>() )
            insp->Reset( TOOL_BASE::SUPERMODEL_RELOAD );
    }

    m_highlightedConn.clear();
    m_highlightedConnChanged = true;

    std::unique_ptr<SCHEMATIC> standby = std::make_unique<SCHEMATIC>( nullptr );
    standby->CreateDefaultScreens();
    if( SCH_SCREEN* rootSc = standby->RootScreen() )
    {
        rootSc->SetFileName( wxEmptyString );
        rootSc->SetContentModified( false );
    }

    SCHEMATIC* outgoing = m_schematic;
    outgoing->RemoveAllListeners();
    outgoing->SetProject( nullptr );
    outgoing->SetSchematicHolder( nullptr );
    bundle->schematic.reset( outgoing );

    m_schematic = standby.release();
    m_schematic->SetSchematicHolder( this );

    if( GetCanvas() && GetCanvas()->GetView() )
    {
        KIGFX::SCH_VIEW* view = GetCanvas()->GetView();
        static_cast<KIGFX::SCH_PAINTER*>( view->GetPainter() )->SetSchematic( m_schematic );
        if( m_toolManager )
        {
            m_toolManager->SetEnvironment( m_schematic, view, GetCanvas()->GetViewControls(),
                                           config(), this );
        }
    }
    SetScreen( m_schematic->RootScreen() );
    if( m_netNavigator )
        m_netNavigator->DeleteAllItems();
    UpdateHierarchyNavigator( false, true );

    wxCommandEvent changedEvt( EDA_EVT_SCHEMATIC_CHANGED );
    ProcessEventLocally( changedEvt );
    for( wxEvtHandler* listener : m_schematicChangeListeners )
    {
        if( !listener )
            continue;
        if( wxWindow* win = dynamic_cast<wxWindow*>( listener ) )
            win->HandleWindowEvent( changedEvt );
        else
            listener->SafelyProcessEvent( changedEvt );
    }

    updateTitle();

    bundle->estimatedBytes = EstimateParkedSchematicBytes(
            bundle->schematic.get(), bundle->undoCommands, bundle->redoCommands );

    return bundle;
}


bool SCH_EDIT_FRAME::LixteenRestoreParkedDocument(
        std::unique_ptr<LIXTEEN_PARKED_DOC_BUNDLE> aBundle,
        const wxString&                            aTargetViewFile )
{
    auto* schBundle = dynamic_cast<LIXTEEN_PARKED_SCH_BUNDLE*>( aBundle.get() );
    if( !schBundle || !schBundle->schematic || m_isClosing || IsBeingDeleted() )
        return false;

    // Pre-validate canonical target view file BEFORE touching active m_schematic or releasing bundle:
    // multi-top-sheet projects must never restore Sheet A when asked to open standalone Sheet B.
    if( !aTargetViewFile.IsEmpty() )
    {
        const wxFileName targetFn( aTargetViewFile );
        bool             foundInParkedHierarchy =
                !schBundle->primaryFilePath.IsEmpty()
                && wxFileName( schBundle->primaryFilePath ).SameAs( targetFn );

        if( !foundInParkedHierarchy )
        {
            for( const wxString& trackedFp : schBundle->trackedFilePaths )
            {
                if( !trackedFp.IsEmpty() && wxFileName( trackedFp ).SameAs( targetFn ) )
                {
                    foundInParkedHierarchy = true;
                    break;
                }
            }
        }

        if( !foundInParkedHierarchy )
        {
            for( SCH_SHEET_PATH& sheetPath : schBundle->schematic->Hierarchy() )
            {
                SCH_SCREEN* screen = sheetPath.LastScreen();
                if( screen && wxFileName( Prj().AbsolutePath( screen->GetFileName() ) ).SameAs( targetFn ) )
                {
                    foundInParkedHierarchy = true;
                    break;
                }
            }
        }

        if( !foundInParkedHierarchy )
            return false;
    }

    const wxString lockPath = !schBundle->primaryFilePath.IsEmpty()
                                      ? schBundle->primaryFilePath
                                      : Prj().AbsolutePath( schBundle->schematic->GetFileName() );
    if( !lockPath.IsEmpty() )
    {
        if( !LockFile( lockPath ) )
        {
            if( m_file_checker && Prj().IsLockOverrideGranted() )
                m_file_checker->OverrideLock();
            else
                return false;
        }
    }

    if( m_infoBar )
        m_infoBar->Dismiss();

    wxCommandEvent changingEvt( EDA_EVT_SCHEMATIC_CHANGING );
    ProcessEventLocally( changingEvt );

    if( m_schematic )
        Kiway().LocalHistory().UnregisterSaver( m_schematic );
    ClearUndoRedoList();
    ClearRepeatItemsList();
    SetScreen( nullptr );
    if( m_toolManager )
    {
        if( SCH_INSPECTION_TOOL* insp = m_toolManager->GetTool<SCH_INSPECTION_TOOL>() )
            insp->Reset( TOOL_BASE::SUPERMODEL_RELOAD );
    }

    m_highlightedConn.clear();
    m_highlightedConnChanged = true;

    SCHEMATIC* restoredSch = schBundle->schematic.release();
    SetSchematic( restoredSch );

    std::swap( m_undoList.m_CommandsList, schBundle->undoCommands );
    std::swap( m_redoList.m_CommandsList, schBundle->redoCommands );

    LoadDrawingSheet();
    UpdateVariantSelectionCtrl( Schematic().GetVariantNamesForUI() );

    // Choose target sheet: explicit caller target sheet -> saved active sheet -> current sheet.
    const wxString desiredFile = !aTargetViewFile.IsEmpty() ? aTargetViewFile
                                                            : schBundle->savedActiveSheetFile;
    bool sameAsParkedSheet = false;
    if( !desiredFile.IsEmpty() )
    {
        const wxFileName desiredFn( desiredFile );
        sameAsParkedSheet = !schBundle->savedActiveSheetFile.IsEmpty()
                            && wxFileName( schBundle->savedActiveSheetFile ).SameAs( desiredFn );

        for( SCH_SHEET_PATH& sheetPath : m_schematic->Hierarchy() )
        {
            SCH_SCREEN* screen = sheetPath.LastScreen();
            if( screen && wxFileName( Prj().AbsolutePath( screen->GetFileName() ) ).SameAs( desiredFn ) )
            {
                m_schematic->SetCurrentSheet( sheetPath );
                break;
            }
        }
    }

    if( GetCurrentSheet().empty() || !GetCurrentSheet().LastScreen() )
    {
        SCH_SHEET_LIST sheets = m_schematic->Hierarchy();
        if( !sheets.empty() )
            m_schematic->SetCurrentSheet( sheets.front() );
    }

    DisplayCurrentSheet();

    if( sameAsParkedSheet && schBundle->hasSavedViewport && GetCanvas() && GetCanvas()->GetView()
        && schBundle->viewScale > 0.0 )
    {
        GetCanvas()->GetView()->SetScale( schBundle->viewScale );
        GetCanvas()->GetView()->SetCenter( schBundle->viewCenter );
    }

    if( m_schematic->IsValid() )
    {
        SCH_SCREENS allScreens( m_schematic->Root() );
        for( size_t si = 0; si < allScreens.GetCount(); ++si )
        {
            SCH_SCREEN* sc = allScreens.GetScreen( si );
            if( !sc )
                continue;
            const wxString absFp = Prj().AbsolutePath( sc->GetFileName() );
            if( LixteenHasSessionStageRedirect( absFp ) )
                sc->SetContentModified( true );
        }
    }

    UpdateHierarchyNavigator( false, true );
    EnsureMultiSheetHierarchyVisible();
    ProjectChanged();
    if( m_toolManager )
    {
        if( SCH_NAVIGATE_TOOL* nav = m_toolManager->GetTool<SCH_NAVIGATE_TOOL>() )
            nav->ResetHistory();
    }

    wxCommandEvent changedEvt( EDA_EVT_SCHEMATIC_CHANGED );
    ProcessEventLocally( changedEvt );
    for( wxEvtHandler* listener : m_schematicChangeListeners )
    {
        if( !listener )
            continue;
        if( wxWindow* win = dynamic_cast<wxWindow*>( listener ) )
            win->HandleWindowEvent( changedEvt );
        else
            listener->SafelyProcessEvent( changedEvt );
    }

    updateTitle();
    if( auto* control = m_toolManager->GetTool<SCH_EDITOR_CONTROL>() )
        control->RecordUndoSavepoint();
    if( GetCanvas() )
        GetCanvas()->Refresh( false );

    {
        wxWeakRef<SCH_EDIT_FRAME> selfRef( this );
        CallAfter(
                [selfRef]()
                {
                    if( !selfRef || selfRef->IsBeingDeleted() || selfRef->m_isClosing
                        || !selfRef->m_toolManager || !selfRef->m_schematic )
                    {
                        return;
                    }
                    if( selfRef->m_netNavigator && selfRef->m_netNavigator->IsEmpty() )
                        selfRef->RefreshNetNavigator();
                } );
    }

    return true;
}
