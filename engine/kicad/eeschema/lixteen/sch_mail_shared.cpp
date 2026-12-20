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

namespace lixteen::sch_mail
{
std::string SchUtf8( const wxString& aStr )
{
    const wxScopedCharBuffer buf = aStr.ToUTF8();
    return buf ? std::string( buf.data(), buf.length() ) : std::string();
}

void UpsertSymbolHiddenUserField( SCH_SYMBOL* aSym, const wxString& aName, const wxString& aValue,
                                  bool aAllowClear )
{
    if( !aSym || aName.IsEmpty() )
        return;

    SCH_FIELD* fld = aSym->FindFieldCaseInsensitive( aName );
    if( !fld )
    {
        if( aValue.IsEmpty() )
            return;
        SCH_FIELD newFld( aSym, FIELD_T::USER, aName );
        newFld.SetText( aValue );
        newFld.SetVisible( false );
        aSym->AddField( newFld );
    }
    else if( !aValue.IsEmpty() || aAllowClear )
    {
        fld->SetText( aValue );
    }
}

std::unordered_set<const SCH_EDIT_FRAME*>& LixteenAutoHighlightedSchFrames()
{
    static std::unordered_set<const SCH_EDIT_FRAME*> s_frames;
    return s_frames;
}

BOX2I PadSchZoomBox( const BOX2I& aBox )
{
    BOX2I out = aBox;
    out.Normalize();
    const int minSpan = schIUScale.MilsToIU( 1000 );
    const int pad     = schIUScale.MilsToIU( 280 );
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
void EnsureSchGraphReady( SCH_EDIT_FRAME* aFrame )
{
    if( !aFrame )
        return;

    SCHEMATIC& sch = aFrame->Schematic();

    if( !sch.HasHierarchy() )
        sch.RefreshHierarchy();

    if( CONNECTION_GRAPH* cg = sch.ConnectionGraph() )
    {
        if( cg->GetNetMap().empty() )
            aFrame->RecalculateConnections( nullptr, GLOBAL_CLEANUP );
    }
}

std::vector<LixteenSchNetSheetHit> CollectSchNetSheetHits( SCH_EDIT_FRAME* aFrame,
                                                           const wxString& aNetName )
{
    std::vector<LixteenSchNetSheetHit> out;

    if( !aFrame || aNetName.IsEmpty() )
        return out;

    EnsureSchGraphReady( aFrame );

    SCHEMATIC&        sch   = aFrame->Schematic();
    CONNECTION_GRAPH* graph = sch.ConnectionGraph();

    if( !graph )
        return out;

    SCH_SHEET_LIST sortedSheets = sch.BuildSheetListSortedByPageNumbers();

    struct SheetAccum
    {
        SCH_SHEET_PATH sheet_path;
        std::string    sheet_title;
        int            page_num = 1;
        int            hit_count = 0;
        BOX2I          pref_box;
        bool           has_pref = false;
        BOX2I          any_box;
        bool           has_any = false;
        std::string    sample_uuid;
    };

    std::unordered_map<std::string, size_t> pathToIdx;
    std::vector<SheetAccum>                 accum;

    auto ensureAccum = [&]( const SCH_SHEET_PATH& aPath ) -> SheetAccum&
    {
        const std::string pStr = SchUtf8( aPath.PathAsString() );
        auto              it   = pathToIdx.find( pStr );

        if( it != pathToIdx.end() )
            return accum[it->second];

        SheetAccum entry;
        entry.sheet_path  = aPath;
        entry.sheet_title = SchUtf8( aPath.PathHumanReadable() );
        entry.page_num    = std::max( 1, aPath.GetPageNumberAsInt() );

        if( entry.sheet_title.empty() || entry.sheet_title == "/" )
        {
            if( SCH_SCREEN* scr = aPath.LastScreen() )
            {
                wxFileName fn( scr->GetFileName() );
                if( !fn.GetName().IsEmpty() )
                    entry.sheet_title = SchUtf8( fn.GetName() );
                else
                    entry.sheet_title = "Root";
            }
        }

        pathToIdx.emplace( pStr, accum.size() );
        accum.push_back( std::move( entry ) );
        return accum.back();
    };

    auto recordItem = [&]( SheetAccum& aEntry, const SCH_ITEM* aItem, bool aPreferBBox )
    {
        if( !aItem )
            return;

        ++aEntry.hit_count;

        if( aEntry.sample_uuid.empty() )
            aEntry.sample_uuid = SchUtf8( aItem->m_Uuid.AsString() );

        const BOX2I b = aItem->GetBoundingBox();

        if( aPreferBBox )
        {
            if( !aEntry.has_pref )
            {
                aEntry.pref_box = b;
                aEntry.has_pref = true;
            }
            else
            {
                aEntry.pref_box.Merge( b );
            }
        }

        if( !aEntry.has_any )
        {
            aEntry.any_box = b;
            aEntry.has_any = true;
        }
        else
        {
            aEntry.any_box.Merge( b );
        }
    };

    const auto& subgraphs = graph->GetAllSubgraphs( aNetName );

    for( const CONNECTION_SUBGRAPH* sg : subgraphs )
    {
        if( !sg )
            continue;

        SheetAccum& entry = ensureAccum( sg->GetSheet() );

        for( const SCH_ITEM* item : sg->GetItems() )
        {
            if( !item )
                continue;

            const KICAD_T t = item->Type();
            const bool    prefer = ( t == SCH_LINE_T || t == SCH_LABEL_T || t == SCH_GLOBAL_LABEL_T
                                  || t == SCH_HIER_LABEL_T || t == SCH_JUNCTION_T
                                  || t == SCH_PIN_T || t == SCH_SHEET_PIN_T );
            recordItem( entry, item, prefer );
        }
    }

    if( accum.empty() )
    {
        for( SCH_SHEET_PATH& sp : sortedSheets )
        {
            SCH_SCREEN* scr = sp.LastScreen();

            if( !scr )
                continue;

            for( SCH_ITEM* item : scr->Items() )
            {
                if( !item )
                    continue;

                if( item->Type() == SCH_SYMBOL_T )
                {
                    SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( item );

                    for( SCH_PIN* pin : sym->GetPins( &sp ) )
                    {
                        if( !pin )
                            continue;

                        SCH_CONNECTION* conn = pin->Connection( &sp );

                        if( conn && conn->Name() == aNetName )
                            recordItem( ensureAccum( sp ), pin, true );
                    }
                }
                else
                {
                    SCH_CONNECTION* conn = item->Connection( &sp );

                    if( conn && conn->Name() == aNetName )
                        recordItem( ensureAccum( sp ), item, true );
                }
            }
        }
    }

    out.reserve( accum.size() );

    for( SheetAccum& entry : accum )
    {
        LixteenSchNetSheetHit hit;
        hit.sheet_path     = entry.sheet_path;
        hit.sheet_path_str = SchUtf8( entry.sheet_path.PathAsString() );
        hit.sheet_title    = entry.sheet_title;
        hit.page_num       = entry.page_num;
        hit.hit_count      = entry.hit_count;
        hit.sample_uuid    = entry.sample_uuid;

        if( entry.has_pref )
        {
            hit.focus_box     = entry.pref_box;
            hit.has_focus_box = true;
        }
        else if( entry.has_any )
        {
            hit.focus_box     = entry.any_box;
            hit.has_focus_box = true;
        }

        out.push_back( std::move( hit ) );
    }

    std::sort( out.begin(), out.end(),
               []( const LixteenSchNetSheetHit& a, const LixteenSchNetSheetHit& b )
               {
                   if( a.page_num != b.page_num )
                       return a.page_num < b.page_num;
                   return a.sheet_path_str < b.sheet_path_str;
               } );

    return out;
}

BOX2I ComputeFocusBoxOnSheet( SCH_EDIT_FRAME* aFrame, const wxString& aNetName,
                              const std::vector<LixteenSchNetSheetHit>& aHits )
{
    if( !aFrame )
        return BOX2I();

    const std::string curStr = SchUtf8( aFrame->GetCurrentSheet().PathAsString() );

    for( const auto& h : aHits )
    {
        if( h.sheet_path_str == curStr && h.has_focus_box )
            return h.focus_box;
    }

    if( !aHits.empty() && aHits.front().has_focus_box )
        return aHits.front().focus_box;

    return BOX2I();
}

void EmitLixteenSchLinkContext( SCH_EDIT_FRAME* aFrame, const std::string& aAction,
                                const std::string& aForcedNet,
                                bool aIncludeSelectedNet )
{
    if( !aFrame || !aFrame->HasKiway() )
        return;

    KIWAY_EMBEDDED_HOST* host = aFrame->Kiway().GetEmbeddedHost();

    if( !host )
        return;

    const SCH_SHEET_PATH& curSheet = aFrame->GetCurrentSheet();
    std::string           refStr;
    std::string           pinStr;
    std::string           valStr;
    std::string           netStr = aForcedNet;

    if( netStr.empty() && !aFrame->GetHighlightedConnection().IsEmpty() )
        netStr = SchUtf8( aFrame->GetHighlightedConnection() );

    if( TOOL_MANAGER* tm = aFrame->GetToolManager() )
    {
        if( SCH_SELECTION_TOOL* selTool = tm->GetTool<SCH_SELECTION_TOOL>() )
        {
            for( EDA_ITEM* raw : selTool->GetSelection() )
            {
                if( !raw )
                    continue;

                if( raw->Type() == SCH_SYMBOL_T )
                {
                    SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( raw );
                    const wxString r = sym->GetRef( &curSheet, false );

                    if( !sym->IsPower() && !r.StartsWith( wxS( "#" ) ) && refStr.empty() )
                    {
                        refStr = SchUtf8( r );
                        valStr = SchUtf8( sym->GetValue( true, &curSheet, false ) );
                    }
                    else if( aIncludeSelectedNet && sym->IsPower() && netStr.empty() )
                    {
                        if( const SCH_CONNECTION* conn = sym->Connection( &curSheet ) )
                            netStr = SchUtf8( conn->Name() );
                        if( netStr.empty() )
                            netStr = SchUtf8( sym->GetValue( true, &curSheet, false ) );
                    }
                }
                else if( raw->Type() == SCH_FIELD_T )
                {
                    if( SCH_SYMBOL* sym = dynamic_cast<SCH_SYMBOL*>( raw->GetParent() ) )
                    {
                        const wxString r = sym->GetRef( &curSheet, false );
                        if( !sym->IsPower() && !r.StartsWith( wxS( "#" ) ) && refStr.empty() )
                        {
                            refStr = SchUtf8( r );
                            valStr = SchUtf8( sym->GetValue( true, &curSheet, false ) );
                        }
                        else if( aIncludeSelectedNet && sym->IsPower() && netStr.empty() )
                        {
                            if( const SCH_CONNECTION* conn = sym->Connection( &curSheet ) )
                                netStr = SchUtf8( conn->Name() );
                            if( netStr.empty() )
                                netStr = SchUtf8( sym->GetValue( true, &curSheet, false ) );
                        }
                    }
                }
                else if( raw->Type() == SCH_PIN_T )
                {
                    SCH_PIN* pin = static_cast<SCH_PIN*>( raw );

                    if( SYMBOL* sym = pin->GetParentSymbol() )
                    {
                        if( refStr.empty() )
                            refStr = SchUtf8( sym->GetRef( &curSheet, false ) );
                    }

                    if( pinStr.empty() )
                        pinStr = SchUtf8( pin->GetShownNumber() );

                    // Lixteen M8.1: Plain selection no longer populates netStr implicitly;
                    // netStr is emitted only when explicitly highlighted (Alt+Click / Find) or forced.
                }
                else if( aIncludeSelectedNet && netStr.empty() )
                {
                    if( const SCH_ITEM* schItem = dynamic_cast<const SCH_ITEM*>( raw ) )
                    {
                        if( const SCH_CONNECTION* conn = schItem->Connection( &curSheet ) )
                            netStr = SchUtf8( conn->Name() );
                    }
                    if( netStr.empty() )
                    {
                        if( const SCH_LABEL_BASE* lbl = dynamic_cast<const SCH_LABEL_BASE*>( raw ) )
                            netStr = SchUtf8( lbl->GetShownText( false ) );
                    }
                }
            }
        }
    }

    nlohmann::json ctx;
    ctx["editor"]              = "schematic";
    ctx["action"]              = aAction;
    ctx["ref"]                 = refStr;
    ctx["pin"]                 = pinStr;
    ctx["value"]               = valStr;
    ctx["net_name"]            = netStr;
    ctx["current_sheet_path"]  = SchUtf8( curSheet.PathAsString() );
    ctx["current_sheet_title"] = SchUtf8( curSheet.PathHumanReadable() );
    ctx["current_page_num"]    = std::max( 1, curSheet.GetPageNumberAsInt() );
    if( const SCH_SCREEN* scr = aFrame->GetScreen() )
    {
        const PAGE_INFO& pi = scr->GetPageSettings();
        std::string pageLbl;
        if( pi.IsCustom() )
        {
            pageLbl = std::to_string( static_cast<int>( std::lround( pi.GetWidthMM() ) ) ) + "×"
                      + std::to_string( static_cast<int>( std::lround( pi.GetHeightMM() ) ) );
        }
        else
        {
            pageLbl = SchUtf8( pi.GetTypeAsString() );
            if( pi.IsPortrait() )
                pageLbl += " 竖";
        }
        ctx["page_label"]   = pageLbl;
        ctx["page_protect"] = aFrame->IsPageProtectionEnabled();
    }

    nlohmann::json sheetArr = nlohmann::json::array();

    if( !netStr.empty() )
    {
        const wxString wxNet = wxString::FromUTF8( netStr );
        const auto     hits  = CollectSchNetSheetHits( aFrame, wxNet );

        for( const auto& h : hits )
        {
            nlohmann::json sObj;
            sObj["sheet_path"]  = h.sheet_path_str;
            sObj["sheet_title"] = h.sheet_title;
            sObj["page_num"]    = h.page_num;
            sObj["hit_count"]   = h.hit_count;
            sObj["focus_x_iu"]  = h.has_focus_box ? h.focus_box.Centre().x : 0;
            sObj["focus_y_iu"]  = h.has_focus_box ? h.focus_box.Centre().y : 0;
            sObj["item_uuid"]   = h.sample_uuid;
            sheetArr.push_back( std::move( sObj ) );
        }
    }

    ctx["net_sheets"] = std::move( sheetArr );
    host->NotifyEditorLinkContext( FRAME_SCH, ctx.dump() );
}
}  // namespace lixteen::sch_mail
