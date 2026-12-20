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

using namespace lixteen::sch_mail;

void SCH_EDIT_FRAME::lixteenHandleSchEditAiMail( std::string& payload, bool& aHandled )
{
    do
    {
        if( payload.rfind( "LIXTEEN_QUICK_PLACE:", 0 ) == 0 )
        {
            aHandled = true;
            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.ToUTF8();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            const nlohmann::json req = nlohmann::json::parse( payload.substr( 20 ), nullptr, false );
            nlohmann::json       reply = { { "ok", false } };
            SCH_SCREEN*          screen  = GetScreen();
            SYMBOL_LIBRARY_ADAPTER* adapter = PROJECT_SCH::SymbolLibAdapter( &Prj() );

            if( !req.is_object() || !screen || !adapter )
            {
                reply["error"] = "原理图画布或符号库适配器未就绪";
            }
            else
            {
                const std::string libIdStr   = req.value( "lib_id", std::string() );
                const std::string valStr     = req.value( "value", std::string() );
                const std::string fpStr      = req.value( "footprint", std::string() );
                const bool        isPower    = req.value( "is_power", false );
                const bool        interactive = req.value( "interactive", true );
                const int         reqUnitRaw = req.value( "unit", 1 );
                const bool        placeAllUnits = req.value( "place_all_units", false );
                const bool        batchPlaceAllUnits = req.value( "batch_place_all_units", false );

                LIB_ID libId;
                if( libIdStr.empty() || libId.Parse( UTF8( libIdStr ) ) >= 0 )
                {
                    reply["error"] = "非法符号 ID: " + libIdStr;
                }
                else
                {
                    if( !adapter->IsLibraryLoaded( libId.GetLibNickname() ) )
                        adapter->LoadOne( libId.GetLibNickname() );

                    LIB_SYMBOL* libSym = adapter->LoadSymbol( libId );
                    if( !libSym )
                    {
                        adapter->ReloadLibraryEntry( libId.GetLibNickname() );
                        libSym = adapter->LoadSymbol( libId );
                    }

                    if( !libSym )
                    {
                        reply["error"] = "无法加载符号: " + libIdStr;
                    }
                    else
                    {
                        std::unique_ptr<LIB_SYMBOL> flatSym = libSym->Flatten();
                        flatSym->SetLibId( libId );
                        if( LIB_SYMBOL* screenCopy = flatSym->Duplicate() )
                        {
                            screenCopy->SetLibId( libId );
                            screen->AddLibSymbol( screenCopy );
                        }

                        const SCH_SHEET_PATH& curSheet = GetCurrentSheet();
                        VECTOR2I pos( schIUScale.mmToIU( 101.6 ), schIUScale.mmToIU( 76.2 ) );
                        if( interactive && GetCanvas() && GetCanvas()->GetView() )
                        {
                            const KIGFX::VIEW* view = GetCanvas()->GetView();
                            const BOX2D&       vp   = view->GetViewport();
                            pos = VECTOR2I( schIUScale.mmToIU( schIUScale.IUTomm( static_cast<int>( vp.Centre().x ) ) ),
                                            schIUScale.mmToIU( schIUScale.IUTomm( static_cast<int>( vp.Centre().y ) ) ) );
                        }
                        else if( req.contains( "x_mm" ) || req.contains( "y_mm" ) )
                        {
                            pos = VECTOR2I( schIUScale.mmToIU( req.value( "x_mm", 101.6 ) ),
                                            schIUScale.mmToIU( req.value( "y_mm", 76.2 ) ) );
                        }
                        else
                        {
                            // Auto-find a clean non-overlapping 100mil-grid slot so batch quick-place
                            // NEVER stacks multiple symbols on top of (101.6, 76.2) mm.
                            std::vector<VECTOR2I> existingCenters;
                            for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                            {
                                existingCenters.push_back( it->GetPosition() );
                            }
                            const int minDistIU = schIUScale.mmToIU( 18.0 );
                            bool      foundSlot = false;
                            for( int row = 0; row < 8 && !foundSlot; ++row )
                            {
                                for( int col = 0; col < 6 && !foundSlot; ++col )
                                {
                                    const VECTOR2I cand( schIUScale.mmToIU( 76.2 + col * 30.48 ),
                                                         schIUScale.mmToIU( 63.5 + row * 30.48 ) );
                                    bool occupied = false;
                                    for( const VECTOR2I& ex : existingCenters )
                                    {
                                        if( std::abs( ex.x - cand.x ) < minDistIU
                                            && std::abs( ex.y - cand.y ) < minDistIU )
                                        {
                                            occupied = true;
                                            break;
                                        }
                                    }
                                    if( !occupied )
                                    {
                                        pos       = cand;
                                        foundSlot = true;
                                    }
                                }
                            }
                        }

                        const int unitCount = std::max( 1, flatSym->GetUnitCount() );
                        const int reqUnit   = std::clamp( reqUnitRaw, 1, unitCount );

                        auto applyCommonFields = [&]( SCH_SYMBOL* aSym )
                        {
                            if( !valStr.empty() )
                                aSym->SetValueFieldText( wxString::FromUTF8( valStr ), &curSheet );

                            if( !isPower && !fpStr.empty() )
                                aSym->SetFootprintFieldText( wxString::FromUTF8( fpStr ) );

                            if( !isPower )
                            {
                                if( const std::string v = req.value( "lcsc_part", std::string() ); !v.empty() )
                                    UpsertSymbolHiddenUserField( aSym, wxS( "LCSC" ), wxString::FromUTF8( v ) );
                                if( const std::string v = req.value( "mpn", std::string() ); !v.empty() )
                                    UpsertSymbolHiddenUserField( aSym, wxS( "MPN" ), wxString::FromUTF8( v ) );
                                if( const std::string v = req.value( "manufacturer", std::string() ); !v.empty() )
                                    UpsertSymbolHiddenUserField( aSym, wxS( "Manufacturer" ), wxString::FromUTF8( v ) );
                                if( const std::string v = req.value( "package_code", std::string() ); !v.empty() )
                                    UpsertSymbolHiddenUserField( aSym, wxS( "Package" ), wxString::FromUTF8( v ) );
                                if( const std::string v = req.value( "specs", std::string() ); !v.empty() )
                                    UpsertSymbolHiddenUserField( aSym, wxS( "Specs" ), wxString::FromUTF8( v ) );
                                if( const std::string v = req.value( "part_id", std::string() ); !v.empty() )
                                    UpsertSymbolHiddenUserField( aSym, wxS( "PartID" ), wxString::FromUTF8( v ) );
                            }
                            aSym->UpdatePins();
                            if( !isPower )
                                aSym->AutoplaceFields( nullptr, AUTOPLACE_AUTO );
                        };

                        // Mode A: One-click "Place ALL Units (A~D) side-by-side" sharing ONE Reference designator
                        if( batchPlaceAllUnits && unitCount > 1 )
                        {
                            std::set<std::string> usedRefs;
                            for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                            {
                                SCH_SYMBOL* es = static_cast<SCH_SYMBOL*>( it );
                                usedRefs.insert( toUtf8( es->GetRef( &curSheet, false ) ) );
                            }

                            wxString prefix = wxS( "U" );
                            if( const SCH_FIELD* rf = flatSym->GetField( FIELD_T::REFERENCE ) )
                            {
                                wxString rawRef = rf->GetText();
                                while( rawRef.EndsWith( '?' ) )
                                    rawRef.RemoveLast();
                                if( !rawRef.IsEmpty() )
                                    prefix = rawRef;
                            }

                            wxString chosenRef;
                            for( int idx = 1; idx < 10000; ++idx )
                            {
                                wxString cand = wxString::Format( "%s%d", prefix, idx );
                                if( usedRefs.find( toUtf8( cand ) ) == usedRefs.end() )
                                {
                                    chosenRef = cand;
                                    break;
                                }
                            }

                            SCH_COMMIT commit( this );
                            int        curX = pos.x;
                            const int  gap  = schIUScale.mmToIU( 15.24 );
                            for( int u = 1; u <= unitCount; ++u )
                            {
                                SCH_SYMBOL* uSym = new SCH_SYMBOL( *flatSym, libId, &curSheet, u, 1,
                                                                   VECTOR2I( curX, pos.y ), &Schematic() );
                                uSym->SetParent( screen );
                                uSym->SetUnit( u );
                                uSym->SetUnitSelection( u );
                                applyCommonFields( uSym );
                                if( !chosenRef.IsEmpty() )
                                {
                                    uSym->SetRef( &curSheet, chosenRef );
                                    if( SCH_FIELD* rf = uSym->GetField( FIELD_T::REFERENCE ) )
                                        rf->SetText( chosenRef );
                                }
                                const BOX2I bb = uSym->GetBoundingBox();
                                if( u > 1 )
                                {
                                    const int shiftX = ( curX - bb.GetLeft() );
                                    uSym->Move( VECTOR2I( shiftX, 0 ) );
                                    curX = uSym->GetBoundingBox().GetRight() + gap;
                                }
                                else
                                {
                                    curX = bb.GetRight() + gap;
                                }
                                commit.Add( uSym, screen );
                            }
                            commit.Push( wxS( "Lixteen 放置全部分区器件" ) );
                            RecalculateConnections( nullptr, GLOBAL_CLEANUP );
                            if( GetCanvas() )
                                GetCanvas()->Refresh();

                            reply["ok"]         = true;
                            reply["mode"]       = "batch_all_units";
                            reply["lib_id"]     = libIdStr;
                            reply["ref"]        = toUtf8( chosenRef );
                            reply["unit_count"] = unitCount;
                        }
                        else
                        {
                            SCH_SYMBOL* sym = new SCH_SYMBOL( *flatSym, libId, &curSheet, reqUnit, 1, pos,
                                                              &Schematic() );
                            sym->SetParent( screen );
                            sym->SetUnit( reqUnit );
                            sym->SetUnitSelection( reqUnit );
                            applyCommonFields( sym );

                            // When placing Unit B/C/D interactively, automatically link to an existing incomplete
                            // instance of the same library symbol on the schematic (so U2A + U2B + U2C + U2D merge!).
                            bool shouldReannotate = true;
                            if( interactive && unitCount > 1 && reqUnit > 1 )
                            {
                                std::map<std::string, std::set<int>> placedByRef;
                                for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                                {
                                    SCH_SYMBOL* es = static_cast<SCH_SYMBOL*>( it );
                                    if( es->GetLibId() == libId )
                                    {
                                        const std::string r = toUtf8( es->GetRef( &curSheet, false ) );
                                        if( !r.empty() && r.back() != '?' )
                                            placedByRef[r].insert( es->GetUnit() );
                                    }
                                }
                                for( const auto& [refStr, units] : placedByRef )
                                {
                                    if( units.count( reqUnit ) == 0 )
                                    {
                                        wxString wxRef = wxString::FromUTF8( refStr );
                                        sym->SetRef( &curSheet, wxRef );
                                        if( SCH_FIELD* rf = sym->GetField( FIELD_T::REFERENCE ) )
                                            rf->SetText( wxRef );
                                        shouldReannotate = false;
                                        break;
                                    }
                                }
                            }

                            if( interactive && m_toolManager )
                            {
                                const bool stepAllUnits = ( unitCount > 1 ) && ( placeAllUnits || reqUnit == 1 );
                                Raise();
                                m_toolManager->PostAction(
                                        isPower ? SCH_ACTIONS::placePower : SCH_ACTIONS::placeSymbol,
                                        SCH_ACTIONS::PLACE_SYMBOL_PARAMS{ sym, shouldReannotate, stepAllUnits } );
                                reply["ok"]         = true;
                                reply["mode"]       = stepAllUnits ? "interactive_all_units" : "interactive";
                                reply["lib_id"]     = libIdStr;
                                reply["unit"]       = reqUnit;
                                reply["unit_count"] = unitCount;
                            }
                            else
                            {
                                std::set<std::string> usedRefs;
                                for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                                {
                                    SCH_SYMBOL* es = static_cast<SCH_SYMBOL*>( it );
                                    usedRefs.insert( toUtf8( es->GetRef( &curSheet, false ) ) );
                                }

                                wxString prefix = isPower ? wxS( "#PWR" ) : wxS( "U" );
                                if( SCH_FIELD* rf = sym->GetField( FIELD_T::REFERENCE ) )
                                {
                                    wxString rawRef = rf->GetText();
                                    while( rawRef.EndsWith( '?' ) )
                                        rawRef.RemoveLast();
                                    if( !rawRef.IsEmpty() )
                                        prefix = rawRef;
                                }

                                wxString chosenRef;
                                for( int idx = 1; idx < 10000; ++idx )
                                {
                                    wxString cand = isPower
                                                        ? wxString::Format( "%s%02d", prefix, idx )
                                                        : wxString::Format( "%s%d", prefix, idx );
                                    if( usedRefs.find( toUtf8( cand ) ) == usedRefs.end() )
                                    {
                                        chosenRef = cand;
                                        break;
                                    }
                                }
                                if( !chosenRef.IsEmpty() )
                                {
                                    sym->SetRef( &curSheet, chosenRef );
                                    if( SCH_FIELD* rf = sym->GetField( FIELD_T::REFERENCE ) )
                                        rf->SetText( chosenRef );
                                }

                                SCH_COMMIT commit( this );
                                commit.Add( sym, screen );
                                commit.Push( wxS( "Lixteen 快捷放置器件" ) );
                                RecalculateConnections( nullptr, GLOBAL_CLEANUP );
                                if( GetCanvas() )
                                    GetCanvas()->Refresh();

                                reply["ok"]         = true;
                                reply["mode"]       = "committed";
                                reply["lib_id"]     = libIdStr;
                                reply["ref"]        = toUtf8( chosenRef );
                                reply["uuid"]       = toUtf8( sym->m_Uuid.AsString() );
                                reply["unit"]       = reqUnit;
                                reply["unit_count"] = unitCount;
                            }
                        }
                    }
                }
            }

            payload = reply.dump();
            break;
        }

        if( payload.rfind( "M5_SCH_CMD:", 0 ) == 0 )
        {
            aHandled = true;
            lixteen::agent::SchMutationCommand cmd;
            lixteen::agent::EditorMutationReply reply;
            SCH_SCREEN* screen = GetScreen();

            auto toUtf8 = []( const wxString& s ) -> std::string
            {
                const wxScopedCharBuffer buf = s.ToUTF8();
                return buf ? std::string( buf.data(), buf.length() ) : std::string();
            };

            auto populateSheetGeometry = [&]( lixteen::agent::EditorMutationReply& outReply )
            {
                if( !screen )
                    return;

                outReply.sheet_symbols.clear();
                outReply.sheet_wires.clear();
                outReply.sheet_junctions.clear();
                outReply.sheet_no_connects.clear();
                outReply.sheet_labels.clear();

                const SCH_SHEET_PATH& curSheet = GetCurrentSheet();

                for( SCH_ITEM* item : screen->Items() )
                {
                    if( item->Type() == SCH_SYMBOL_T )
                    {
                        SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( item );
                        lixteen::agent::SchLiveSymbolInfo sinfo;
                        sinfo.uuid     = toUtf8( sym->m_Uuid.AsString() );
                        sinfo.ref      = toUtf8( sym->GetRef( &curSheet, false ) );
                        sinfo.value    = toUtf8( sym->GetValue( true, &curSheet, false ) );
                        sinfo.lib_id   = sym->GetLibId().Format();
                        sinfo.footprint = toUtf8( sym->GetFootprintFieldText( true, &curSheet, false ) );
                        const VECTOR2I pos = sym->GetPosition();
                        sinfo.x_mm     = schIUScale.IUTomm( pos.x );
                        sinfo.y_mm     = schIUScale.IUTomm( pos.y );
                        sinfo.is_power = sym->IsPower() || sym->GetRef( &curSheet, false ).StartsWith( '#' );

                        const BOX2I bodyBox = sym->GetBodyBoundingBox();
                        const BOX2I fullBox = sym->GetBodyAndPinsBoundingBox();
                        sinfo.body_min_x_mm = schIUScale.IUTomm( bodyBox.GetLeft() );
                        sinfo.body_min_y_mm = schIUScale.IUTomm( bodyBox.GetTop() );
                        sinfo.body_max_x_mm = schIUScale.IUTomm( bodyBox.GetRight() );
                        sinfo.body_max_y_mm = schIUScale.IUTomm( bodyBox.GetBottom() );
                        sinfo.full_min_x_mm = schIUScale.IUTomm( fullBox.GetLeft() );
                        sinfo.full_min_y_mm = schIUScale.IUTomm( fullBox.GetTop() );
                        sinfo.full_max_x_mm = schIUScale.IUTomm( fullBox.GetRight() );
                        sinfo.full_max_y_mm = schIUScale.IUTomm( fullBox.GetBottom() );

                        for( SCH_PIN* pin : sym->GetPins( &curSheet ) )
                        {
                            if( !pin )
                                continue;

                            lixteen::agent::SchLivePinInfo pinfo;
                            pinfo.number    = toUtf8( pin->GetNumber() );
                            pinfo.name      = toUtf8( pin->GetShownName() );
                            pinfo.elec_type = toUtf8( pin->GetCanonicalElectricalTypeName() );
                            const VECTOR2I ppos = pin->GetPosition();
                            pinfo.x_mm      = schIUScale.IUTomm( ppos.x );
                            pinfo.y_mm      = schIUScale.IUTomm( ppos.y );

                            switch( pin->PinDrawOrient( sym->GetTransform() ) )
                            {
                            case PIN_ORIENTATION::PIN_RIGHT: pinfo.out_dx = -1; pinfo.out_dy = 0;  break;
                            case PIN_ORIENTATION::PIN_LEFT:  pinfo.out_dx =  1; pinfo.out_dy = 0;  break;
                            case PIN_ORIENTATION::PIN_UP:    pinfo.out_dx =  0; pinfo.out_dy = 1;  break;
                            case PIN_ORIENTATION::PIN_DOWN:  pinfo.out_dx =  0; pinfo.out_dy = -1; break;
                            default: break;
                            }

                            if( SCH_CONNECTION* conn = pin->Connection( &curSheet ) )
                                pinfo.net_name = toUtf8( conn->Name() );

                            sinfo.pins.push_back( std::move( pinfo ) );
                        }

                        outReply.sheet_symbols.push_back( std::move( sinfo ) );
                    }
                    else if( item->Type() == SCH_LINE_T )
                    {
                        SCH_LINE* line = static_cast<SCH_LINE*>( item );

                        if( line->GetLayer() != LAYER_WIRE )
                            continue;

                        lixteen::agent::SchWireSpec wspec;
                        wspec.x1_mm = schIUScale.IUTomm( line->GetStartPoint().x );
                        wspec.y1_mm = schIUScale.IUTomm( line->GetStartPoint().y );
                        wspec.x2_mm = schIUScale.IUTomm( line->GetEndPoint().x );
                        wspec.y2_mm = schIUScale.IUTomm( line->GetEndPoint().y );

                        if( SCH_CONNECTION* conn = line->Connection( &curSheet ) )
                            wspec.net_name = toUtf8( conn->Name() );

                        outReply.sheet_wires.push_back( std::move( wspec ) );
                    }
                    else if( item->Type() == SCH_JUNCTION_T )
                    {
                        SCH_JUNCTION* jc = static_cast<SCH_JUNCTION*>( item );
                        outReply.sheet_junctions.push_back({
                            schIUScale.IUTomm( jc->GetPosition().x ),
                            schIUScale.IUTomm( jc->GetPosition().y ),
                        });
                    }
                    else if( item->Type() == SCH_NO_CONNECT_T )
                    {
                        SCH_NO_CONNECT* nc = static_cast<SCH_NO_CONNECT*>( item );
                        outReply.sheet_no_connects.push_back({
                            schIUScale.IUTomm( nc->GetPosition().x ),
                            schIUScale.IUTomm( nc->GetPosition().y ),
                        });
                    }
                    else if( item->Type() == SCH_LABEL_T || item->Type() == SCH_GLOBAL_LABEL_T )
                    {
                        SCH_LABEL_BASE* lbl = static_cast<SCH_LABEL_BASE*>( item );
                        outReply.sheet_labels.push_back({
                            toUtf8( lbl->GetText() ),
                            schIUScale.IUTomm( lbl->GetPosition().x ),
                            schIUScale.IUTomm( lbl->GetPosition().y ),
                            ( item->Type() == SCH_GLOBAL_LABEL_T ) ? "global" : "local",
                        });
                    }
                }
            };

            auto addAuxiliaryItemsToCommit = [&]( SCH_COMMIT& commit,
                                                  const lixteen::agent::SchMutationCommand& c,
                                                  std::vector<std::string>& createdUuids )
            {
                for( const auto& w : c.wires )
                {
                    SCH_LINE* wire = new SCH_LINE(
                            VECTOR2I( schIUScale.mmToIU( w.x1_mm ), schIUScale.mmToIU( w.y1_mm ) ),
                            LAYER_WIRE );
                    wire->SetEndPoint(
                            VECTOR2I( schIUScale.mmToIU( w.x2_mm ), schIUScale.mmToIU( w.y2_mm ) ) );
                    commit.Add( wire, screen );
                    createdUuids.push_back( toUtf8( wire->m_Uuid.AsString() ) );
                }

                for( const auto& l : c.labels )
                {
                    const VECTOR2I pos( schIUScale.mmToIU( l.x_mm ), schIUScale.mmToIU( l.y_mm ) );
                    const wxString txt = wxString::FromUTF8( l.text );

                    if( l.kind == "directive" )
                    {
                        SCH_DIRECTIVE_LABEL* dir = new SCH_DIRECTIVE_LABEL( pos );
                        dir->SetShape( LABEL_FLAG_SHAPE::F_DIAMOND );
                        SCH_FIELD netclass( dir, FIELD_T::USER, wxT( "Netclass" ) );
                        netclass.SetText( txt );
                        netclass.SetTextPos( pos + VECTOR2I( schIUScale.mmToIU( 1.27 ),
                                                             -schIUScale.mmToIU( 1.27 ) ) );
                        netclass.SetVisible( true );
                        dir->GetFields().push_back( netclass );
                        commit.Add( dir, screen );
                        createdUuids.push_back( toUtf8( dir->m_Uuid.AsString() ) );
                        continue;
                    }

                    if( l.kind == "diff_bracket" )
                    {
                        // AD+ coupled differential-pair wave directive emblem (rendered cleanly by SCH_PAINTER)
                        SCH_DIRECTIVE_LABEL* dir = new SCH_DIRECTIVE_LABEL( pos );
                        dir->SetShape( LABEL_FLAG_SHAPE::F_DIAMOND );
                        SCH_FIELD nc( dir, FIELD_T::USER, wxT( "Netclass" ) );
                        nc.SetText( txt.IsEmpty() ? wxString( wxS( "DIFF_90R" ) ) : txt );
                        nc.SetTextPos( pos + VECTOR2I( schIUScale.mmToIU( 1.27 ), -schIUScale.mmToIU( 1.27 ) ) );
                        nc.SetVisible( false );
                        dir->GetFields().push_back( nc );
                        commit.Add( dir, screen );
                        createdUuids.push_back( toUtf8( dir->m_Uuid.AsString() ) );
                        continue;
                    }

                    SCH_LABEL_BASE* labelItem = nullptr;

                    if( l.kind == "global" )
                        labelItem = new SCH_GLOBALLABEL( pos, txt );
                    else
                        labelItem = new SCH_LABEL( pos, txt );

                    if( l.kind != "global" )
                    {
                        const int lblSz = schIUScale.mmToIU( 1.02 );
                        labelItem->SetTextSize( VECTOR2I( lblSz, lblSz ) );
                    }

                    if( l.kind != "global" )
                    {
                        if( l.justify == "left" || l.angle_deg == 180 )
                            labelItem->SetSpinStyle( SPIN_STYLE::LEFT );
                        else if( l.justify == "up" || l.angle_deg == 90 )
                            labelItem->SetSpinStyle( SPIN_STYLE::UP );
                        else if( l.justify == "bottom" || l.angle_deg == 270 )
                            labelItem->SetSpinStyle( SPIN_STYLE::BOTTOM );
                        else
                            labelItem->SetSpinStyle( SPIN_STYLE::RIGHT );
                    }
                    else if( l.angle_deg != 0 )
                    {
                        if( l.angle_deg == 180 )
                            labelItem->SetSpinStyle( SPIN_STYLE::LEFT );
                        else if( l.angle_deg == 90 )
                            labelItem->SetSpinStyle( SPIN_STYLE::UP );
                        else if( l.angle_deg == 270 )
                            labelItem->SetSpinStyle( SPIN_STYLE::BOTTOM );
                    }

                    commit.Add( labelItem, screen );
                    createdUuids.push_back( toUtf8( labelItem->m_Uuid.AsString() ) );
                }

                for( const auto& jc : c.junctions )
                {
                    SCH_JUNCTION* junc = new SCH_JUNCTION(
                            VECTOR2I( schIUScale.mmToIU( jc.x_mm ), schIUScale.mmToIU( jc.y_mm ) ) );
                    commit.Add( junc, screen );
                    createdUuids.push_back( toUtf8( junc->m_Uuid.AsString() ) );
                }

                for( const auto& nc : c.no_connects )
                {
                    SCH_NO_CONNECT* noConn = new SCH_NO_CONNECT(
                            VECTOR2I( schIUScale.mmToIU( nc.x_mm ), schIUScale.mmToIU( nc.y_mm ) ) );
                    commit.Add( noConn, screen );
                    createdUuids.push_back( toUtf8( noConn->m_Uuid.AsString() ) );
                }
            };

            if( !lixteen::agent::ParseSchMutationCommandJson( payload.substr( 11 ), cmd ) )
            {
                reply.error = "无效的原理图工具命令 JSON";
            }
            else if( cmd.action == "save" )
            {
                reply.ok               = SaveProject( false );
                reply.undo_stack_depth = GetUndoCommandCount();
                if( !reply.ok )
                    reply.error = "保存原理图工程失败";
            }
            else if( cmd.action == "select_or_create_sheet" )
            {
                if( !m_schematic )
                {
                    reply.error = "当前未打开原理图工程";
                }
                else
                {
                    SCH_SHEET_LIST allSheets = m_schematic->BuildSheetListSortedByPageNumbers();
                    if( allSheets.empty() )
                    {
                        reply.error = "原理图根页面未初始化";
                    }
                    else
                    {
                        const std::string wantName = cmd.target_sheet_name;
                        const std::string wantFile = cmd.target_sheet_file;
                        const bool wantRoot = wantName.empty() || wantName == "/" ||
                                              wantName == "root" || wantName == "Root";
                        if( wantRoot )
                        {
                            SetCurrentSheet( allSheets.front() );
                            DisplayCurrentSheet();
                            m_schematic->CurrentSheet().UpdateAllScreenReferences();
                            reply.ok               = true;
                            reply.report_text      = "/";
                            reply.undo_stack_depth = GetUndoCommandCount();
                        }
                        else
                        {
                            SCH_SHEET_PATH foundPath;
                            for( const SCH_SHEET_PATH& sp : allSheets )
                            {
                                const SCH_SHEET* sh = sp.Last();
                                if( !sh ) continue;
                                const std::string sn = toUtf8( sh->GetName() );
                                const std::string sf = toUtf8( sh->GetFileName() );
                                if( ( !wantName.empty() && sn == wantName ) ||
                                    ( !wantFile.empty() && sf == wantFile ) )
                                {
                                    foundPath = sp;
                                    break;
                                }
                            }

                            if( !foundPath.empty() )
                            {
                                SetCurrentSheet( foundPath );
                                DisplayCurrentSheet();
                                m_schematic->CurrentSheet().UpdateAllScreenReferences();
                                reply.ok               = true;
                                reply.report_text      = toUtf8( foundPath.PathHumanReadable() );
                                reply.undo_stack_depth = GetUndoCommandCount();
                            }
                            else
                            {
                                // Create new hierarchical sub-sheet on root screen via InitSheet + AddToScreen + SCH_COMMIT
                                const SCH_SHEET_PATH rootPath = allSheets.front();
                                SetCurrentSheet( rootPath );
                                DisplayCurrentSheet();
                                SCH_SCREEN* rootScr = rootPath.LastScreen();
                                if( !rootScr )
                                {
                                    reply.error = "根原理图屏幕不可用";
                                }
                                else
                                {
                                    std::string safeFile = wantFile;
                                    if( safeFile.empty() )
                                    {
                                        safeFile = wantName;
                                        for( char& ch : safeFile )
                                        {
                                            if( !std::isalnum( static_cast<unsigned char>( ch ) ) && ch != '_' && ch != '-' )
                                                ch = '_';
                                        }
                                        safeFile += ".kicad_sch";
                                    }
                                    if( safeFile.size() < 10 ||
                                        safeFile.compare( safeFile.size() - 10, 10, ".kicad_sch" ) != 0 )
                                    {
                                        safeFile += ".kicad_sch";
                                    }

                                    const int subIdx = std::max( 0, static_cast<int>( allSheets.size() ) - 1 );
                                    const double sxMm = ( cmd.sheet_x_mm > 10.0 ) ? cmd.sheet_x_mm : 185.42;
                                    const double syMm = ( cmd.sheet_y_mm > 10.0 )
                                                            ? ( cmd.sheet_y_mm + static_cast<double>( subIdx ) * 30.48 )
                                                            : ( 142.24 + static_cast<double>( subIdx ) * 30.48 );
                                    const double swMm = std::clamp( cmd.sheet_w_mm, 20.32, 60.96 );
                                    const double shMm = std::clamp( cmd.sheet_h_mm, 15.24, 45.72 );

                                    SCH_COMMIT commit( this );
                                    SCH_SHEET* subSheet = new SCH_SHEET(
                                            rootPath.Last(),
                                            VECTOR2I( schIUScale.mmToIU( sxMm ), schIUScale.mmToIU( syMm ) ),
                                            VECTOR2I( schIUScale.mmToIU( swMm ), schIUScale.mmToIU( shMm ) ) );
                                    subSheet->SetScreen( nullptr );

                                    const wxFileName subFn( wxFileName( rootScr->GetFileName() ).GetPath(),
                                                            wxString::FromUTF8( safeFile ) );
                                    wxString absSubPath = subFn.GetFullPath();
                                    absSubPath.Replace( wxT( "\\" ), wxT( "/" ) );

                                    subSheet->GetField( FIELD_T::SHEET_NAME )->SetText( wxString::FromUTF8( wantName ) );
                                    subSheet->GetField( FIELD_T::SHEET_FILENAME )->SetText( wxString::FromUTF8( safeFile ) );
                                    InitSheet( subSheet, absSubPath );
                                    subSheet->AutoplaceFields( rootScr, AUTOPLACE_AUTO );

                                    AddToScreen( subSheet );
                                    commit.Added( subSheet, rootScr );
                                    rootScr->SetContentModified();
                                    commit.Push( wxString::FromUTF8(
                                            cmd.commit_label.empty() ? ( "新建子页: " + wantName ) : cmd.commit_label ) );

                                    m_schematic->RefreshHierarchy();
                                    m_schematic->SetSheetNumberAndCount();
                                    RecalculateConnections( nullptr, GLOBAL_CLEANUP );

                                    SCH_SHEET_PATH newPath = rootPath;
                                    newPath.push_back( subSheet );
                                    SetCurrentSheet( newPath );
                                    DisplayCurrentSheet();
                                    m_schematic->CurrentSheet().UpdateAllScreenReferences();
                                    if( GetCanvas() )
                                        GetCanvas()->Refresh();

                                    reply.ok = true;
                                    reply.created_uuids.push_back( toUtf8( subSheet->m_Uuid.AsString() ) );
                                    reply.report_text      = toUtf8( newPath.PathHumanReadable() );
                                    reply.undo_stack_depth = GetUndoCommandCount();
                                    reply.committed_steps  = 1;
                                }
                            }
                        }
                    }
                }
            }
            else if( cmd.action == "query_sheet_geometry" )
            {
                if( !screen )
                {
                    reply.error = "当前未打开原理图图纸";
                }
                else
                {
                    RecalculateConnections( nullptr, GLOBAL_CLEANUP );
                    populateSheetGeometry( reply );
                    reply.ok               = true;
                    reply.undo_stack_depth = GetUndoCommandCount();
                }
            }
            else if( cmd.action == "inspect_lib_symbol" )
            {
                if( cmd.symbols.empty() || cmd.symbols.front().lib_id.empty() )
                {
                    reply.error = "inspect_lib_symbol 需要指定 lib_id";
                }
                else
                {
                    LIB_ID libId;
                    if( libId.Parse( UTF8( cmd.symbols.front().lib_id ) ) >= 0 )
                    {
                        reply.error = "非法符号 ID: " + cmd.symbols.front().lib_id;
                    }
                    else if( SYMBOL_LIBRARY_ADAPTER* adapter = PROJECT_SCH::SymbolLibAdapter( &Prj() ) )
                    {
                        if( !adapter->IsLibraryLoaded( libId.GetLibNickname() ) )
                            adapter->LoadOne( libId.GetLibNickname() );

                        if( LIB_SYMBOL* libSym = adapter->LoadSymbol( libId ) )
                        {
                            std::unique_ptr<LIB_SYMBOL> flat = libSym->Flatten();
                            const SCH_SHEET_PATH        curSheet = GetCurrentSheet();
                            SCH_SYMBOL                  probe( *flat, libId, &curSheet, 1, 1,
                                                               VECTOR2I( 0, 0 ), &Schematic() );
                            probe.UpdatePins();

                            lixteen::agent::SchLiveSymbolInfo sinfo;
                            sinfo.lib_id   = libId.Format();
                            sinfo.ref      = toUtf8( probe.GetPrefix() );
                            sinfo.value    = toUtf8( flat->GetValueField().GetText() );
                            sinfo.footprint = toUtf8( flat->GetFootprintField().GetText() );
                            sinfo.is_power = flat->IsPower();
                            const BOX2I body = probe.GetBodyBoundingBox();
                            sinfo.body_min_x_mm = schIUScale.IUTomm( body.GetLeft() );
                            sinfo.body_min_y_mm = schIUScale.IUTomm( body.GetTop() );
                            sinfo.body_max_x_mm = schIUScale.IUTomm( body.GetRight() );
                            sinfo.body_max_y_mm = schIUScale.IUTomm( body.GetBottom() );

                            for( SCH_PIN* pin : probe.GetPins( &curSheet ) )
                            {
                                if( !pin ) continue;
                                lixteen::agent::SchLivePinInfo pinfo;
                                pinfo.number    = toUtf8( pin->GetNumber() );
                                pinfo.name      = toUtf8( pin->GetShownName() );
                                pinfo.elec_type = toUtf8( pin->GetCanonicalElectricalTypeName() );
                                pinfo.x_mm      = schIUScale.IUTomm( pin->GetPosition().x );
                                pinfo.y_mm      = schIUScale.IUTomm( pin->GetPosition().y );
                                switch( pin->PinDrawOrient( probe.GetTransform() ) )
                                {
                                case PIN_ORIENTATION::PIN_RIGHT: pinfo.out_dx = -1; pinfo.out_dy = 0;  break;
                                case PIN_ORIENTATION::PIN_LEFT:  pinfo.out_dx =  1; pinfo.out_dy = 0;  break;
                                case PIN_ORIENTATION::PIN_UP:    pinfo.out_dx =  0; pinfo.out_dy = 1;  break;
                                case PIN_ORIENTATION::PIN_DOWN:  pinfo.out_dx =  0; pinfo.out_dy = -1; break;
                                default: break;
                                }
                                sinfo.pins.push_back( std::move( pinfo ) );
                            }
                            reply.sheet_symbols.push_back( std::move( sinfo ) );
                            reply.ok = true;
                        }
                        else
                        {
                            reply.error = "未能在符号库中找到符号: " + cmd.symbols.front().lib_id;
                        }
                    }
                    else
                    {
                        reply.error = "符号库适配器不可用";
                    }
                }
            }
            else if( cmd.action == "undo" )
            {
                int undone = 0;

                for( int step = 0; step < cmd.undo_steps && GetUndoCommandCount() > 0; ++step )
                {
                    if( m_toolManager )
                        m_toolManager->ProcessEvent( { TC_MESSAGE, TA_UNDO_REDO_PRE, AS_GLOBAL } );

                    PICKED_ITEMS_LIST* undo_list = PopCommandFromUndoList();

                    if( !undo_list )
                        break;

                    PutDataInPreviousState( undo_list );
                    undo_list->ReversePickersListOrder();
                    PushCommandToRedoList( undo_list );

                    if( m_toolManager )
                    {
                        if( SCH_SELECTION_TOOL* selTool = m_toolManager->GetTool<SCH_SELECTION_TOOL>() )
                            selTool->RebuildSelection();
                    }

                    ++undone;
                }

                if( undone > 0 )
                {
                    RecalculateConnections( nullptr, GLOBAL_CLEANUP );
                    OnModify();

                    if( GetCanvas() )
                        GetCanvas()->Refresh();
                }

                reply.ok               = ( undone > 0 );
                reply.undone_steps     = undone;
                reply.undo_stack_depth = GetUndoCommandCount();

                if( !reply.ok )
                    reply.error = "原理图撤销栈为空";
            }
            else if( cmd.action == "add_items" )
            {
                if( !screen )
                {
                    reply.error = "当前未打开原理图图纸";
                }
                else if( cmd.wires.empty() && cmd.labels.empty() &&
                         cmd.junctions.empty() && cmd.no_connects.empty() )
                {
                    reply.error = "wires、labels、junctions 与 no_connects 不能同时为空";
                }
                else
                {
                    const int undoBefore = GetUndoCommandCount();
                    SCH_COMMIT commit( this );
                    addAuxiliaryItemsToCommit( commit, cmd, reply.created_uuids );

                    const wxString labelStr = wxString::FromUTF8(
                            cmd.commit_label.empty() ? "Lixteen AI Agent" : cmd.commit_label );
                    RecalculateConnections( &commit, GLOBAL_CLEANUP );
                    commit.Push( labelStr );

                    if( GetCanvas() )
                        GetCanvas()->Refresh();

                    reply.ok               = true;
                    reply.undo_stack_depth = GetUndoCommandCount();
                    reply.committed_steps  = std::max( 1, reply.undo_stack_depth - undoBefore );
                }
            }
            else if( cmd.action == "place_symbols" )
            {
                SYMBOL_LIBRARY_ADAPTER* adapter = PROJECT_SCH::SymbolLibAdapter( &Prj() );

                if( !screen || !adapter )
                {
                    reply.error = "当前未打开原理图图纸或符号库适配器未就绪";
                }
                else if( cmd.symbols.empty() && cmd.wires.empty() &&
                         cmd.junctions.empty() && cmd.no_connects.empty() )
                {
                    reply.error = "place_symbols 请求为空";
                }
                else
                {
                    SCH_COMMIT   commit( this );
                    std::string  loadErr;
                    const SCH_SHEET_PATH& curSheet = GetCurrentSheet();

                    for( const auto& s : cmd.symbols )
                    {
                        LIB_ID libId;
                        if( libId.Parse( UTF8( s.lib_id ) ) >= 0 )
                        {
                            loadErr = "非法符号 ID: " + s.lib_id;
                            break;
                        }

                        if( !adapter->IsLibraryLoaded( libId.GetLibNickname() ) )
                            adapter->LoadOne( libId.GetLibNickname() );

                        LIB_SYMBOL* libSym = adapter->LoadSymbol( libId );
                        if( !libSym )
                        {
                            adapter->ReloadLibraryEntry( libId.GetLibNickname() );
                            libSym = adapter->LoadSymbol( libId );
                        }
                        if( !libSym )
                        {
                            loadErr = "无法从符号库加载: " + s.lib_id;
                            break;
                        }

                        std::unique_ptr<LIB_SYMBOL> flatSym = libSym->Flatten();
                        flatSym->SetLibId( libId );
                        if( LIB_SYMBOL* screenCopy = flatSym->Duplicate() )
                        {
                            screenCopy->SetLibId( libId );
                            screen->AddLibSymbol( screenCopy );
                        }

                        const VECTOR2I pos( schIUScale.mmToIU( s.x_mm ),
                                            schIUScale.mmToIU( s.y_mm ) );
                        SCH_SYMBOL*    sym = new SCH_SYMBOL( *flatSym, libId, &curSheet,
                                                             std::max( 1, s.unit ), 1, pos, &Schematic() );

                        int ori = SYM_ORIENT_0;
                        const int normDeg = ( ( s.angle_deg % 360 ) + 360 ) % 360;
                        if( normDeg == 90 )       ori = SYM_ORIENT_90;
                        else if( normDeg == 180 ) ori = SYM_ORIENT_180;
                        else if( normDeg == 270 ) ori = SYM_ORIENT_270;

                        if( s.mirror_x ) ori |= SYM_MIRROR_X;
                        if( s.mirror_y ) ori |= SYM_MIRROR_Y;
                        if( ori != SYM_ORIENT_0 )
                            sym->SetOrientation( ori );

                        const wxString refWx = wxString::FromUTF8( s.ref );
                        if( !refWx.IsEmpty() )
                        {
                            sym->SetRef( &curSheet, refWx );
                            if( SCH_FIELD* rf = sym->GetField( FIELD_T::REFERENCE ) )
                                rf->SetText( refWx );
                        }

                        if( !s.value.empty() )
                            sym->SetValueFieldText( wxString::FromUTF8( s.value ), &curSheet );

                        if( sym->GetLibId().GetLibItemName() == "PWR_FLAG" )
                        {
                            if( SCH_FIELD* pvf = sym->GetField( FIELD_T::VALUE ) )
                                pvf->SetVisible( false );
                        }

                        if( !s.is_power && !s.footprint.empty() )
                            sym->SetFootprintFieldText( wxString::FromUTF8( s.footprint ) );

                        sym->UpdatePins();

                        if( !s.is_power && !refWx.StartsWith( '#' ) )
                        {
                            const BOX2I     bodyBox    = sym->GetBodyBoundingBox();
                            const int       tol        = schIUScale.mmToIU( 0.5 );
                            const EDA_ANGLE horizAngle = sym->GetTransform().y1 ? ANGLE_VERTICAL
                                                                                : ANGLE_HORIZONTAL;
                            bool hasLeft   = false;
                            bool hasRight  = false;
                            bool hasTop    = false;
                            bool hasBottom = false;
                            for( const SCH_PIN* pin : sym->GetPins( &curSheet ) )
                            {
                                if( !pin || !pin->IsVisible() )
                                    continue;
                                const VECTOR2I ppos = pin->GetPosition();
                                if( ppos.x < bodyBox.GetLeft() - tol )
                                    hasLeft = true;
                                if( ppos.x > bodyBox.GetRight() + tol )
                                    hasRight = true;
                                if( ppos.y < bodyBox.GetTop() - tol )
                                    hasTop = true;
                                if( ppos.y > bodyBox.GetBottom() + tol )
                                    hasBottom = true;
                            }

                            auto placeHorizField = [&]( SCH_FIELD* fld, const VECTOR2I& p,
                                                        GR_TEXT_H_ALIGN_T halign )
                            {
                                if( !fld )
                                    return;
                                fld->SetTextAngle( horizAngle );
                                fld->SetEffectiveHorizJustify( halign );
                                fld->SetEffectiveVertJustify( GR_TEXT_V_ALIGN_CENTER );
                                fld->SetPosition( p );
                                fld->ClearCaches();
                            };

                            SCH_FIELD* rf = sym->GetField( FIELD_T::REFERENCE );
                            SCH_FIELD* vf = sym->GetField( FIELD_T::VALUE );
                            if( !hasLeft && !hasRight && ( hasTop || hasBottom ) )
                            {
                                const int xR = bodyBox.GetRight() + schIUScale.mmToIU( 1.45 );
                                placeHorizField( rf, VECTOR2I( xR, bodyBox.Centre().y - schIUScale.mmToIU( 1.30 ) ),
                                                 GR_TEXT_H_ALIGN_LEFT );
                                placeHorizField( vf, VECTOR2I( xR, bodyBox.Centre().y + schIUScale.mmToIU( 1.00 ) ),
                                                 GR_TEXT_H_ALIGN_LEFT );
                            }
                            else if( hasTop && ( hasLeft || hasRight ) )
                            {
                                const int xR = bodyBox.GetRight() + schIUScale.mmToIU( 1.524 );
                                placeHorizField( rf, VECTOR2I( xR, bodyBox.GetTop() - schIUScale.mmToIU( 0.35 ) ),
                                                 GR_TEXT_H_ALIGN_LEFT );
                                placeHorizField( vf, VECTOR2I( xR, bodyBox.GetTop() + schIUScale.mmToIU( 2.19 ) ),
                                                 GR_TEXT_H_ALIGN_LEFT );
                            }
                            else if( hasBottom && !hasTop )
                            {
                                const int xC = bodyBox.Centre().x;
                                placeHorizField( rf, VECTOR2I( xC, bodyBox.GetTop() - schIUScale.mmToIU( 4.40 ) ),
                                                 GR_TEXT_H_ALIGN_CENTER );
                                placeHorizField( vf, VECTOR2I( xC, bodyBox.GetTop() - schIUScale.mmToIU( 1.75 ) ),
                                                 GR_TEXT_H_ALIGN_CENTER );
                            }
                            else if( !hasTop && !hasBottom )
                            {
                                const int xC = bodyBox.Centre().x;
                                placeHorizField( rf, VECTOR2I( xC, bodyBox.GetTop() - schIUScale.mmToIU( 1.75 ) ),
                                                 GR_TEXT_H_ALIGN_CENTER );
                                placeHorizField( vf, VECTOR2I( xC, bodyBox.GetBottom() + schIUScale.mmToIU( 1.75 ) ),
                                                 GR_TEXT_H_ALIGN_CENTER );
                            }

                            sym->SetFieldsAutoplaced( AUTOPLACE_NONE );
                        }

                        commit.Add( sym, screen );
                        reply.created_uuids.push_back( toUtf8( sym->m_Uuid.AsString() ) );
                    }

                    if( !loadErr.empty() )
                    {
                        commit.Revert();
                        reply.error = loadErr;
                    }
                    else
                    {
                        const int undoBefore = GetUndoCommandCount();
                        addAuxiliaryItemsToCommit( commit, cmd, reply.created_uuids );

                        const wxString labelStr = wxString::FromUTF8(
                                cmd.commit_label.empty() ? "Lixteen AI 自动放置器件" : cmd.commit_label );
                        RecalculateConnections( &commit, GLOBAL_CLEANUP );
                        commit.Push( labelStr );
                        populateSheetGeometry( reply );

                        if( GetCanvas() )
                            GetCanvas()->Refresh();

                        reply.ok               = true;
                        reply.undo_stack_depth = GetUndoCommandCount();
                        reply.committed_steps  = std::max( 1, reply.undo_stack_depth - undoBefore );
                    }
                }
            }
            else if( cmd.action == "modify_or_delete" )
            {
                if( !screen )
                {
                    reply.error = "当前未打开原理图图纸";
                }
                else
                {
                    SCH_COMMIT            commit( this );
                    const SCH_SHEET_PATH& curSheet = GetCurrentSheet();

                    for( const auto& u : cmd.updates )
                    {
                        SCH_SYMBOL* foundSym = nullptr;

                        for( SCH_ITEM* item : screen->Items().OfType( SCH_SYMBOL_T ) )
                        {
                            SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( item );
                            const std::string suuid = toUtf8( sym->m_Uuid.AsString() );
                            const std::string sref  = toUtf8( sym->GetRef( &curSheet, false ) );

                            if( ( !u.target_uuid.empty() && suuid == u.target_uuid ) ||
                                ( !u.target_ref.empty() && sref == u.target_ref ) )
                            {
                                foundSym = sym;
                                break;
                            }
                        }

                        if( !foundSym )
                            continue;

                        commit.Modify( foundSym, screen );

                        if( !u.new_ref.empty() )
                        {
                            const wxString nref = wxString::FromUTF8( u.new_ref );
                            foundSym->SetRef( &curSheet, nref );
                            if( SCH_FIELD* rf = foundSym->GetField( FIELD_T::REFERENCE ) )
                                rf->SetText( nref );
                        }
                        if( !u.new_value.empty() )
                            foundSym->SetValueFieldText( wxString::FromUTF8( u.new_value ), &curSheet );

                        if( !u.new_footprint.empty() )
                            foundSym->SetFootprintFieldText( wxString::FromUTF8( u.new_footprint ) );

                        if( u.move_pos )
                        {
                            foundSym->SetPosition(
                                    VECTOR2I( schIUScale.mmToIU( u.x_mm ), schIUScale.mmToIU( u.y_mm ) ) );
                        }
                        if( u.set_angle )
                        {
                            const int normDeg = ( ( u.angle_deg % 360 ) + 360 ) % 360;
                            int       ori     = SYM_ORIENT_0;
                            if( normDeg == 90 )       ori = SYM_ORIENT_90;
                            else if( normDeg == 180 ) ori = SYM_ORIENT_180;
                            else if( normDeg == 270 ) ori = SYM_ORIENT_270;
                            foundSym->SetOrientation( ori );
                        }

                        foundSym->UpdatePins();
                        ++reply.modified_count;
                    }

                    std::set<SCH_ITEM*> toDelete;
                    for( SCH_ITEM* item : screen->Items() )
                    {
                        const std::string iuuid = toUtf8( item->m_Uuid.AsString() );
                        for( const auto& du : cmd.delete_uuids )
                        {
                            if( !du.empty() && iuuid == du )
                                toDelete.insert( item );
                        }
                        if( item->Type() == SCH_SYMBOL_T )
                        {
                            SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( item );
                            const std::string sref = toUtf8( sym->GetRef( &curSheet, false ) );
                            for( const auto& dr : cmd.delete_refs )
                            {
                                if( !dr.empty() && sref == dr )
                                    toDelete.insert( item );
                            }
                        }
                    }
                    for( SCH_ITEM* delItem : toDelete )
                    {
                        commit.Remove( delItem, screen );
                        ++reply.deleted_count;
                    }

                    const int undoBefore = GetUndoCommandCount();
                    if( !commit.Empty() )
                    {
                        const wxString labelStr = wxString::FromUTF8(
                                cmd.commit_label.empty() ? "Lixteen AI 原理图调整" : cmd.commit_label );
                        RecalculateConnections( &commit, GLOBAL_CLEANUP );
                        commit.Push( labelStr );
                        if( GetCanvas() )
                            GetCanvas()->Refresh();
                    }

                    populateSheetGeometry( reply );
                    reply.ok               = true;
                    reply.undo_stack_depth = GetUndoCommandCount();
                    reply.committed_steps  = std::max( 0, reply.undo_stack_depth - undoBefore );
                }
            }
            else if( cmd.action == "export_preview_png" )
            {
                if( !screen )
                {
                    reply.error = "当前未打开原理图图纸";
                }
                else
                {
                    const int imgW = std::clamp( cmd.image_width_px, 400, 3200 );
                    const int imgH = std::clamp( cmd.image_height_px, 300, 2400 );

                    wxString outPath = wxString::FromUTF8( cmd.output_path );
                    if( outPath.IsEmpty() )
                    {
                        wxFileName schFn = screen->GetFileName();
                        wxFileName pngFn( schFn.GetPath(), schFn.GetName() + "_sch_preview.png" );
                        outPath = pngFn.GetFullPath();
                    }
                    wxFileName outFn( outPath );
                    if( !outFn.GetPath().IsEmpty() )
                        wxFileName::Mkdir( outFn.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL );

                    double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
                    auto expandBox = [&]( double x, double y )
                    {
                        minX = std::min( minX, x );
                        minY = std::min( minY, y );
                        maxX = std::max( maxX, x );
                        maxY = std::max( maxY, y );
                    };

                    const SCH_SHEET_PATH curSheet = GetCurrentSheet();
                    for( SCH_ITEM* item : screen->Items() )
                    {
                        if( !item ) continue;
                        if( item->Type() == SCH_LINE_T )
                        {
                            SCH_LINE* ln = static_cast<SCH_LINE*>( item );
                            expandBox( schIUScale.IUTomm( ln->GetStartPoint().x ),
                                       schIUScale.IUTomm( ln->GetStartPoint().y ) );
                            expandBox( schIUScale.IUTomm( ln->GetEndPoint().x ),
                                       schIUScale.IUTomm( ln->GetEndPoint().y ) );
                        }
                        else if( item->Type() == SCH_SYMBOL_T )
                        {
                            SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( item );
                            BOX2I bb = sym->GetBodyBoundingBox();
                            expandBox( schIUScale.IUTomm( bb.GetLeft() ) - 6.0,
                                       schIUScale.IUTomm( bb.GetTop() ) - 6.0 );
                            expandBox( schIUScale.IUTomm( bb.GetRight() ) + 6.0,
                                       schIUScale.IUTomm( bb.GetBottom() ) + 6.0 );
                            for( SCH_PIN* pin : sym->GetPins( &curSheet ) )
                            {
                                if( !pin )
                                    continue;
                                expandBox( schIUScale.IUTomm( pin->GetPosition().x ) - 3.0,
                                           schIUScale.IUTomm( pin->GetPosition().y ) - 3.0 );
                                expandBox( schIUScale.IUTomm( pin->GetPosition().x ) + 3.0,
                                           schIUScale.IUTomm( pin->GetPosition().y ) + 3.0 );
                            }
                        }
                        else if( item->Type() == SCH_SHEET_T )
                        {
                            SCH_SHEET* sh = static_cast<SCH_SHEET*>( item );
                            const VECTOR2I p0 = sh->GetPosition();
                            const VECTOR2I sz = sh->GetSize();
                            expandBox( schIUScale.IUTomm( p0.x ) - 4.0, schIUScale.IUTomm( p0.y ) - 8.0 );
                            expandBox( schIUScale.IUTomm( p0.x + sz.x ) + 4.0, schIUScale.IUTomm( p0.y + sz.y ) + 8.0 );
                        }
                        else
                        {
                            VECTOR2I pos = item->GetPosition();
                            expandBox( schIUScale.IUTomm( pos.x ) - 5.0, schIUScale.IUTomm( pos.y ) - 5.0 );
                            expandBox( schIUScale.IUTomm( pos.x ) + 5.0, schIUScale.IUTomm( pos.y ) + 5.0 );
                        }
                    }

                    if( minX > maxX )
                    {
                        minX = 0.0; minY = 0.0; maxX = 297.0; maxY = 210.0;
                    }
                    else
                    {
                        minX -= 10.0; minY -= 10.0; maxX += 10.0; maxY += 10.0;
                    }

                    const double spanX = std::max( 10.0, maxX - minX );
                    const double spanY = std::max( 10.0, maxY - minY );
                    const double scale = std::min( ( imgW - 48.0 ) / spanX, ( imgH - 48.0 ) / spanY );
                    const double offX  = 0.5 * ( imgW - spanX * scale );
                    const double offY  = 0.5 * ( imgH - spanY * scale );
                    auto toPx = [&]( double wx_mm, double wy_mm ) -> wxPoint2DDouble
                    {
                        return wxPoint2DDouble( offX + ( wx_mm - minX ) * scale,
                                                offY + ( wy_mm - minY ) * scale );
                    };

                    COLOR_SETTINGS* cs = GetColorSettings();
                    auto layerColor = [&]( int aLayer, const wxColour& aFallback ) -> wxColour
                    {
                        if( !cs )
                            return aFallback;
                        COLOR4D c4 = cs->GetColor( aLayer );
                        if( c4 == COLOR4D::UNSPECIFIED )
                            return aFallback;
                        return c4.ToColour();
                    };

                    const wxColour bgCol = layerColor( LAYER_SCHEMATIC_BACKGROUND, wxColour( 251, 249, 243 ) );
                    const bool isDarkTheme = ( bgCol.Red() * 299 + bgCol.Green() * 587 + bgCol.Blue() * 114 ) < 128000;
                    const bool isEyeCareTheme = !isDarkTheme && ( bgCol.Green() > bgCol.Red() ) && ( bgCol.Red() < 245 );
                    const wxColour gridMinorCol = layerColor(
                        LAYER_SCHEMATIC_GRID,
                        isDarkTheme ? wxColour( 27, 32, 42 )
                                    : ( isEyeCareTheme ? wxColour( 224, 233, 226 )
                                                       : wxColour( 242, 238, 229 ) ) );
                    const wxColour gridMajorCol = isDarkTheme
                                                      ? wxColour( 35, 42, 55 )
                                                      : ( isEyeCareTheme ? wxColour( 212, 224, 215 )
                                                                         : wxColour( 232, 227, 215 ) );
                    const wxColour deviceCol = layerColor( LAYER_DEVICE,
                                                           isDarkTheme ? wxColour( 222, 104, 108 ) : wxColour( 136, 24, 30 ) );
                    const wxColour bodyBgCol = layerColor(
                        LAYER_DEVICE_BACKGROUND,
                        isDarkTheme ? wxColour( 27, 32, 42 )
                                    : ( isEyeCareTheme ? wxColour( 244, 249, 244 )
                                                       : wxColour( 255, 252, 240 ) ) );
                    const wxColour passiveBlueCol = isDarkTheme
                                                        ? wxColour( 96, 165, 250 )
                                                        : ( isEyeCareTheme ? wxColour( 28, 66, 173 )
                                                                           : wxColour( 26, 64, 184 ) );
                    const wxColour connAmberCol = isDarkTheme
                                                      ? wxColour( 242, 158, 82 )
                                                      : ( isEyeCareTheme ? wxColour( 173, 87, 31 )
                                                                         : wxColour( 194, 87, 28 ) );
                    const wxColour connBgCol = isDarkTheme
                                                   ? wxColour( 37, 32, 29 )
                                                   : ( isEyeCareTheme ? wxColour( 242, 245, 235 )
                                                                      : wxColour( 255, 247, 236 ) );
                    const wxColour wireCol = layerColor( LAYER_WIRE,
                                                         isDarkTheme ? wxColour( 96, 165, 250 ) : wxColour( 24, 44, 138 ) );
                    const wxColour pinCol = layerColor( LAYER_PIN, wireCol );
                    const wxColour pinNamCol = layerColor( LAYER_PINNAM,
                                                           isDarkTheme ? wxColour( 224, 232, 244 ) : wxColour( 28, 36, 48 ) );
                    const wxColour pinNumCol = layerColor( LAYER_PINNUM,
                                                           isDarkTheme ? wxColour( 143, 163, 188 ) : wxColour( 94, 106, 124 ) );
                    const wxColour refCol = layerColor( LAYER_REFERENCEPART,
                                                        isDarkTheme ? wxColour( 218, 228, 244 ) : wxColour( 24, 48, 108 ) );
                    const wxColour valCol = layerColor( LAYER_VALUEPART, refCol );
                    const wxColour busCol = layerColor( LAYER_BUS,
                                                        isDarkTheme ? wxColour( 56, 189, 248 ) : wxColour( 0, 56, 180 ) );
                    const wxColour juncCol = layerColor( LAYER_JUNCTION, wireCol );
                    const wxColour ncCol = layerColor( LAYER_NOCONNECT,
                                                       isDarkTheme ? wxColour( 248, 113, 113 ) : wxColour( 208, 44, 48 ) );
                    const wxColour diffCol = layerColor( LAYER_NETCLASS_REFS,
                                                         isDarkTheme ? wxColour( 248, 113, 113 ) : wxColour( 198, 38, 42 ) );
                    const wxColour locLblCol = layerColor( LAYER_LOCLABEL,
                                                           isDarkTheme ? wxColour( 244, 120, 122 ) : wxColour( 148, 24, 30 ) );
                    const wxColour globLblCol = layerColor( LAYER_GLOBLABEL,
                                                            isDarkTheme ? wxColour( 244, 120, 122 ) : wxColour( 148, 24, 30 ) );
                    const wxColour badgeCol = isDarkTheme ? wxColour( 148, 170, 194, 145 )
                                                          : wxColour( 94, 106, 124, 145 );

                    wxString fontFace = KIFONT::FONT::GetPreferredDefaultFontName();
                    if( fontFace.IsEmpty() || fontFace == wxS( "KiCad Font" ) )
                        fontFace = wxS( "Inter" );
                    const int basePt = std::clamp( static_cast<int>( std::lround( 2.15 * scale ) ), 8, 12 );
                    wxFont titleFont( basePt + 1, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_BOLD,
                                      false, fontFace );
                    wxFont bodyFont( basePt, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL,
                                     false, fontFace );
                    wxFont pinNameFont( std::max( 7, basePt - 1 ), wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL,
                                        wxFONTWEIGHT_NORMAL, false, fontFace );
                    wxFont smallFont( std::max( 6, basePt - 2 ), wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL,
                                      wxFONTWEIGHT_NORMAL, false, fontFace );
                    wxFont badgeFont( std::max( 6, basePt - 2 ), wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL,
                                      wxFONTWEIGHT_NORMAL, false, fontFace );

                    wxBitmap bmp( imgW, imgH, 32 );
                    {
                        wxMemoryDC mdc( bmp );
                        mdc.SetBackground( wxBrush( bgCol ) );
                        mdc.Clear();

                        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( mdc ) );
                        if( gc )
                        {
                            // AD+ 2-tier architectural drafting hairline grid (2.54 mm minor / 12.70 mm major)
                            const double gridStepMm = 2.54;
                            if( gridStepMm * scale >= 6.0 )
                            {
                                const int ixStart = static_cast<int>( std::floor( ( minX - offX / scale ) / gridStepMm ) );
                                const int ixEnd   = static_cast<int>( std::ceil( ( minX + ( imgW - offX ) / scale ) / gridStepMm ) );
                                const int iyStart = static_cast<int>( std::floor( ( minY - offY / scale ) / gridStepMm ) );
                                const int iyEnd   = static_cast<int>( std::ceil( ( minY + ( imgH - offY ) / scale ) / gridStepMm ) );

                                gc->SetPen( wxPen( gridMinorCol, 0.75 ) );
                                for( int ix = ixStart; ix <= ixEnd; ++ix )
                                {
                                    if( ix % 5 == 0 ) continue;
                                    const double px = toPx( ix * gridStepMm, minY ).m_x;
                                    if( px >= 0.0 && px <= imgW )
                                        gc->StrokeLine( px, 0.0, px, imgH );
                                }
                                for( int iy = iyStart; iy <= iyEnd; ++iy )
                                {
                                    if( iy % 5 == 0 ) continue;
                                    const double py = toPx( minX, iy * gridStepMm ).m_y;
                                    if( py >= 0.0 && py <= imgH )
                                        gc->StrokeLine( 0.0, py, imgW, py );
                                }

                                gc->SetPen( wxPen( gridMajorCol, 0.9 ) );
                                for( int ix = ixStart; ix <= ixEnd; ++ix )
                                {
                                    if( ix % 5 != 0 ) continue;
                                    const double px = toPx( ix * gridStepMm, minY ).m_x;
                                    if( px >= 0.0 && px <= imgW )
                                        gc->StrokeLine( px, 0.0, px, imgH );
                                }
                                for( int iy = iyStart; iy <= iyEnd; ++iy )
                                {
                                    if( iy % 5 != 0 ) continue;
                                    const double py = toPx( minX, iy * gridStepMm ).m_y;
                                    if( py >= 0.0 && py <= imgH )
                                        gc->StrokeLine( 0.0, py, imgW, py );
                                }
                            }

                            auto addArcPoints = []( wxGraphicsPath& aPath,
                                                    const wxPoint2DDouble& aStart,
                                                    const wxPoint2DDouble& aMid,
                                                    const wxPoint2DDouble& aEnd )
                            {
                                const double ax = aStart.m_x, ay = aStart.m_y;
                                const double bx = aMid.m_x, by = aMid.m_y;
                                const double cx = aEnd.m_x, cy = aEnd.m_y;
                                const double d = 2.0 * ( ax * ( by - cy ) + bx * ( cy - ay ) + cx * ( ay - by ) );
                                if( std::abs( d ) < 1e-6 )
                                {
                                    aPath.AddLineToPoint( aMid );
                                    aPath.AddLineToPoint( aEnd );
                                    return;
                                }
                                const double a2 = ax * ax + ay * ay;
                                const double b2 = bx * bx + by * by;
                                const double c2 = cx * cx + cy * cy;
                                const double ux = ( a2 * ( by - cy ) + b2 * ( cy - ay ) + c2 * ( ay - by ) ) / d;
                                const double uy = ( a2 * ( cx - bx ) + b2 * ( ax - cx ) + c2 * ( bx - ax ) ) / d;
                                const double r = std::hypot( ax - ux, ay - uy );
                                if( r < 1e-3 || r > 1e5 )
                                {
                                    aPath.AddLineToPoint( aMid );
                                    aPath.AddLineToPoint( aEnd );
                                    return;
                                }
                                double angStart = std::atan2( ay - uy, ax - ux );
                                double angMid = std::atan2( by - uy, bx - ux );
                                double angEnd = std::atan2( cy - uy, cx - ux );
                                constexpr double kTwoPi = 6.28318530717958647692;
                                auto normCCW = [&]( double a )
                                {
                                    double v = std::fmod( a - angStart, kTwoPi );
                                    return v < 0.0 ? v + kTwoPi : v;
                                };
                                double sweep = normCCW( angEnd );
                                const double midRel = normCCW( angMid );
                                if( midRel > sweep )
                                    sweep -= kTwoPi;
                                const int steps = 16;
                                for( int s = 1; s <= steps; ++s )
                                {
                                    const double a = angStart + sweep * ( double( s ) / steps );
                                    aPath.AddLineToPoint( ux + r * std::cos( a ), uy + r * std::sin( a ) );
                                }
                            };

                            // Symbols first
                            for( SCH_ITEM* item : screen->Items() )
                            {
                                if( !item || item->Type() != SCH_SYMBOL_T ) continue;
                                SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( item );
                                const int unit = sym->GetUnitSelection( &curSheet );
                                const int bodyStyle = sym->GetBodyStyle();
                                LIB_SYMBOL* origLib = sym->GetLibSymbolRef() ? sym->GetLibSymbolRef().get()
                                                                             : LIB_SYMBOL::GetDummy();
                                LIB_SYMBOL tempSymbol( *origLib, nullptr, false );

                                auto extractAlphaPfx = []( const wxString& s ) -> wxString
                                {
                                    wxString p;
                                    for( wxUniChar ch : s )
                                    {
                                        if( ch == '#' || ch == ' ' || ch == '\t' ) continue;
                                        if( wxIsalpha( ch ) ) p += wxToupper( ch );
                                        else break;
                                    }
                                    return p;
                                };
                                const wxString symRefPfx = extractAlphaPfx( sym->GetRef( &curSheet, false ) );
                                const wxString symLibUpper = wxString::FromUTF8( sym->GetLibId().GetLibItemName() ).Upper();
                                const wxString symEffPfx = !symRefPfx.IsEmpty() ? symRefPfx : extractAlphaPfx( symLibUpper );
                                const bool isPassiveBlue = !sym->IsPower()
                                    && ( symEffPfx == wxS( "R" ) || symEffPfx == wxS( "C" ) || symEffPfx == wxS( "L" )
                                         || symEffPfx == wxS( "FB" ) || symEffPfx == wxS( "D" ) || symEffPfx == wxS( "LED" )
                                         || symEffPfx == wxS( "Y" ) || symEffPfx == wxS( "X" ) || symEffPfx == wxS( "F" ) );
                                const bool isConnAmber = !sym->IsPower() && !isPassiveBlue
                                    && ( symEffPfx == wxS( "J" ) || symEffPfx == wxS( "P" ) || symEffPfx == wxS( "CN" )
                                         || symEffPfx == wxS( "CON" ) || symEffPfx == wxS( "XS" ) || symEffPfx == wxS( "XP" ) );
                                const bool isIcBody = !sym->IsPower() && !isPassiveBlue && !isConnAmber;

                                // Morph 2-pin European box resistors into crisp 6-peak IEEE zigzags
                                if( isPassiveBlue
                                    && ( symEffPfx == wxS( "R" ) || symLibUpper == wxS( "R" ) || symLibUpper == wxS( "R_SMALL" ) )
                                    && sym->GetPins( &curSheet ).size() == 2 )
                                {
                                    SCH_SHAPE* singleRect = nullptr;
                                    int shapeCnt = 0;
                                    for( SCH_ITEM& li : tempSymbol.GetDrawItems() )
                                    {
                                        if( li.Type() != SCH_SHAPE_T ) continue;
                                        if( unit && li.GetUnit() && li.GetUnit() != unit ) continue;
                                        if( bodyStyle && li.GetBodyStyle() && li.GetBodyStyle() != bodyStyle ) continue;
                                        ++shapeCnt;
                                        SCH_SHAPE* sh = static_cast<SCH_SHAPE*>( &li );
                                        if( sh->GetShape() == SHAPE_T::RECTANGLE ) singleRect = sh;
                                    }
                                    if( shapeCnt == 1 && singleRect )
                                    {
                                        const VECTOR2I s0 = singleRect->GetStart();
                                        const VECTOR2I s1 = singleRect->GetEnd();
                                        const int cx = ( s0.x + s1.x ) / 2, cy = ( s0.y + s1.y ) / 2;
                                        const int dx = std::abs( s1.x - s0.x ), dy = std::abs( s1.y - s0.y );
                                        std::vector<VECTOR2I> zPts;
                                        zPts.reserve( 10 );
                                        static constexpr double kF[6] = { 0.1875, 0.3125, 0.4375, 0.5625, 0.6875, 0.8125 };
                                        if( dy >= dx )
                                        {
                                            const int y0 = std::min( s0.y, s1.y ), y1 = std::max( s0.y, s1.y );
                                            const int sp = y1 - y0;
                                            const int amp = KiROUND( std::max<double>( dx * 0.42, schIUScale.mmToIU( 0.68 ) ) );
                                            zPts.emplace_back( cx, y0 );
                                            zPts.emplace_back( cx, y0 + KiROUND( sp * 0.125 ) );
                                            for( int k = 0; k < 6; ++k )
                                                zPts.emplace_back( cx + ( ( k % 2 == 0 ) ? amp : -amp ), y0 + KiROUND( sp * kF[k] ) );
                                            zPts.emplace_back( cx, y1 - KiROUND( sp * 0.125 ) );
                                            zPts.emplace_back( cx, y1 );
                                        }
                                        else
                                        {
                                            const int x0 = std::min( s0.x, s1.x ), x1 = std::max( s0.x, s1.x );
                                            const int sp = x1 - x0;
                                            const int amp = KiROUND( std::max<double>( dy * 0.42, schIUScale.mmToIU( 0.68 ) ) );
                                            zPts.emplace_back( x0, cy );
                                            zPts.emplace_back( x0 + KiROUND( sp * 0.125 ), cy );
                                            for( int k = 0; k < 6; ++k )
                                                zPts.emplace_back( x0 + KiROUND( sp * kF[k] ), cy + ( ( k % 2 == 0 ) ? amp : -amp ) );
                                            zPts.emplace_back( x1 - KiROUND( sp * 0.125 ), cy );
                                            zPts.emplace_back( x1, cy );
                                        }
                                        singleRect->SetShape( SHAPE_T::POLY );
                                        singleRect->SetFillMode( FILL_T::NO_FILL );
                                        singleRect->SetPolyPoints( zPts );
                                        if( singleRect->GetPolyShape().OutlineCount() > 0 )
                                            singleRect->GetPolyShape().Outline( 0 ).SetClosed( false );
                                    }
                                }
                                if( isIcBody || isConnAmber )
                                {
                                    for( SCH_ITEM& li : tempSymbol.GetDrawItems() )
                                    {
                                        if( li.Type() != SCH_SHAPE_T ) continue;
                                        SCH_SHAPE* sh = static_cast<SCH_SHAPE*>( &li );
                                        if( sh->GetShape() == SHAPE_T::RECTANGLE && sh->GetFillMode() == FILL_T::NO_FILL )
                                            sh->SetFillMode( FILL_T::FILLED_WITH_BG_BODYCOLOR );
                                    }
                                }

                                OrientAndMirrorSymbolItems( &tempSymbol, sym->GetOrientation() );
                                for( SCH_ITEM& libItem : tempSymbol.GetDrawItems() )
                                    libItem.Move( sym->GetPosition() );

                                const wxColour symStrokeCol = isPassiveBlue ? passiveBlueCol
                                                                            : ( isConnAmber ? connAmberCol : deviceCol );
                                const wxColour symFillCol   = isConnAmber ? connBgCol : bodyBgCol;

                                const double uniformPenPx = std::clamp( 0.20 * scale, 1.4, 2.2 );
                                std::optional<VECTOR2I> pwrPinPos;
                                if( sym->IsPower() )
                                {
                                    for( const SCH_ITEM& li : tempSymbol.GetDrawItems() )
                                    {
                                        if( li.Type() == SCH_PIN_T )
                                        {
                                            pwrPinPos = static_cast<const SCH_PIN*>( &li )->GetPosition();
                                            break;
                                        }
                                    }
                                }

                                bool drewShape = false;
                                for( int pass = 0; pass < 2; ++pass )
                                {
                                    for( const SCH_ITEM& libItem : tempSymbol.GetDrawItems() )
                                    {
                                        if( libItem.Type() != SCH_SHAPE_T ) continue;
                                        if( unit && libItem.GetUnit() && libItem.GetUnit() != unit ) continue;
                                        if( bodyStyle && libItem.GetBodyStyle() && libItem.GetBodyStyle() != bodyStyle ) continue;

                                        const SCH_SHAPE* shape = static_cast<const SCH_SHAPE*>( &libItem );
                                        const bool isFilled = shape->GetFillMode() != FILL_T::NO_FILL;
                                        if( ( pass == 0 && !isFilled ) || ( pass == 1 && isFilled ) )
                                            continue;

                                        drewShape = true;
                                        bool isPowerStemSeg = false;
                                        if( pwrPinPos.has_value() )
                                        {
                                            const int tol = schIUScale.mmToIU( 0.08 );
                                            auto nearPin = [&]( const VECTOR2I& p ) {
                                                return std::abs( p.x - pwrPinPos->x ) <= tol && std::abs( p.y - pwrPinPos->y ) <= tol;
                                            };
                                            if( shape->GetShape() == SHAPE_T::SEGMENT )
                                                isPowerStemSeg = nearPin( shape->GetStart() ) || nearPin( shape->GetEnd() );
                                            else if( shape->GetShape() == SHAPE_T::POLY )
                                            {
                                                const SHAPE_POLY_SET& poly = shape->GetPolyShape();
                                                if( poly.OutlineCount() == 1 && poly.COutline( 0 ).PointCount() == 2 )
                                                {
                                                    const SHAPE_LINE_CHAIN& ch = poly.COutline( 0 );
                                                    isPowerStemSeg = nearPin( ch.CPoint( 0 ) ) || nearPin( ch.CPoint( 1 ) );
                                                }
                                            }
                                        }
                                        const double penPx = ( sym->IsPower() || isPassiveBlue )
                                                                 ? uniformPenPx
                                                                 : std::clamp( 0.22 * scale, 1.5, 2.4 );
                                        wxColour strokeCol = isPowerStemSeg ? wireCol : symStrokeCol;
                                        if( !isPowerStemSeg && !( cs && cs->GetOverrideSchItemColors() )
                                            && shape->GetStroke().GetColor() != COLOR4D::UNSPECIFIED )
                                            strokeCol = shape->GetStroke().GetColor().ToColour();
                                        gc->SetPen( wxPen( strokeCol, penPx ) );

                                        if( shape->GetFillMode() == FILL_T::FILLED_SHAPE )
                                            gc->SetBrush( wxBrush( strokeCol ) );
                                        else if( shape->GetFillMode() == FILL_T::FILLED_WITH_BG_BODYCOLOR
                                                 || shape->GetFillMode() == FILL_T::FILLED_WITH_COLOR )
                                            gc->SetBrush( wxBrush( symFillCol ) );
                                        else
                                            gc->SetBrush( *wxTRANSPARENT_BRUSH );

                                        switch( shape->GetShape() )
                                        {
                                        case SHAPE_T::RECTANGLE:
                                        {
                                            wxPoint2DDouble p1 = toPx( schIUScale.IUTomm( shape->GetStart().x ),
                                                                       schIUScale.IUTomm( shape->GetStart().y ) );
                                            wxPoint2DDouble p2 = toPx( schIUScale.IUTomm( shape->GetEnd().x ),
                                                                       schIUScale.IUTomm( shape->GetEnd().y ) );
                                            const double rx = std::min( p1.m_x, p2.m_x );
                                            const double ry = std::min( p1.m_y, p2.m_y );
                                            const double rw = std::max( 2.0, std::abs( p2.m_x - p1.m_x ) );
                                            const double rh = std::max( 2.0, std::abs( p2.m_y - p1.m_y ) );
                                            gc->DrawRectangle( rx, ry, rw, rh );
                                            break;
                                        }
                                        case SHAPE_T::SEGMENT:
                                        {
                                            wxPoint2DDouble p1 = toPx( schIUScale.IUTomm( shape->GetStart().x ),
                                                                       schIUScale.IUTomm( shape->GetStart().y ) );
                                            wxPoint2DDouble p2 = toPx( schIUScale.IUTomm( shape->GetEnd().x ),
                                                                       schIUScale.IUTomm( shape->GetEnd().y ) );
                                            gc->StrokeLine( p1.m_x, p1.m_y, p2.m_x, p2.m_y );
                                            break;
                                        }
                                        case SHAPE_T::CIRCLE:
                                        {
                                            wxPoint2DDouble c = toPx( schIUScale.IUTomm( shape->GetCenter().x ),
                                                                      schIUScale.IUTomm( shape->GetCenter().y ) );
                                            const double r = std::max( 2.0, schIUScale.IUTomm( shape->GetRadius() ) * scale );
                                            gc->DrawEllipse( c.m_x - r, c.m_y - r, 2.0 * r, 2.0 * r );
                                            break;
                                        }
                                        case SHAPE_T::ARC:
                                        {
                                            wxPoint2DDouble p1 = toPx( schIUScale.IUTomm( shape->GetStart().x ),
                                                                       schIUScale.IUTomm( shape->GetStart().y ) );
                                            wxPoint2DDouble pm = toPx( schIUScale.IUTomm( shape->GetArcMid().x ),
                                                                       schIUScale.IUTomm( shape->GetArcMid().y ) );
                                            wxPoint2DDouble p2 = toPx( schIUScale.IUTomm( shape->GetEnd().x ),
                                                                       schIUScale.IUTomm( shape->GetEnd().y ) );
                                            wxGraphicsPath path = gc->CreatePath();
                                            path.MoveToPoint( p1 );
                                            addArcPoints( path, p1, pm, p2 );
                                            if( isFilled )
                                                gc->FillPath( path );
                                            gc->StrokePath( path );
                                            break;
                                        }
                                        case SHAPE_T::POLY:
                                        {
                                            const SHAPE_POLY_SET& poly = shape->GetPolyShape();
                                            for( int oi = 0; oi < poly.OutlineCount(); ++oi )
                                            {
                                                const SHAPE_LINE_CHAIN& chain = poly.COutline( oi );
                                                if( chain.PointCount() < 2 )
                                                    continue;
                                                wxGraphicsPath path = gc->CreatePath();
                                                const VECTOR2I p0i = chain.CPoint( 0 );
                                                wxPoint2DDouble p0 = toPx( schIUScale.IUTomm( p0i.x ),
                                                                           schIUScale.IUTomm( p0i.y ) );
                                                path.MoveToPoint( p0 );
                                                for( int pi = 1; pi < chain.PointCount(); ++pi )
                                                {
                                                    const VECTOR2I pti = chain.CPoint( pi );
                                                    path.AddLineToPoint( toPx( schIUScale.IUTomm( pti.x ),
                                                                               schIUScale.IUTomm( pti.y ) ) );
                                                }
                                                if( chain.IsClosed() )
                                                    path.CloseSubpath();
                                                if( isFilled )
                                                    gc->FillPath( path );
                                                gc->StrokePath( path );
                                            }
                                            break;
                                        }
                                        default:
                                            break;
                                        }
                                    }
                                }

                                BOX2I bb = sym->GetBodyBoundingBox();
                                wxPoint2DDouble tl = toPx( schIUScale.IUTomm( bb.GetLeft() ),
                                                           schIUScale.IUTomm( bb.GetTop() ) );
                                wxPoint2DDouble br = toPx( schIUScale.IUTomm( bb.GetRight() ),
                                                           schIUScale.IUTomm( bb.GetBottom() ) );
                                if( !drewShape )
                                {
                                    gc->SetPen( wxPen( deviceCol, 2.2 ) );
                                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                                    gc->DrawRectangle( tl.m_x, tl.m_y,
                                                       std::max( 6.0, br.m_x - tl.m_x ),
                                                       std::max( 6.0, br.m_y - tl.m_y ) );
                                }

                                bool hasBottomPinNearCenter = false;
                                bool hasBottomPin           = false;
                                bool hasLeftPin             = false;
                                bool hasRightPin            = false;
                                const int    pinTol         = schIUScale.mmToIU( 0.5 );
                                const double cxPx           = 0.5 * ( tl.m_x + br.m_x );
                                for( SCH_PIN* pin : sym->GetPins( &curSheet ) )
                                {
                                    if( !pin || !pin->IsVisible() ) continue;
                                    const VECTOR2I pStart = pin->GetPosition();
                                    if( pStart.y > bb.GetBottom() + pinTol )
                                        hasBottomPin = true;
                                    if( pStart.x < bb.GetLeft() - pinTol )
                                        hasLeftPin = true;
                                    if( pStart.x > bb.GetRight() + pinTol )
                                        hasRightPin = true;
                                    VECTOR2I pEnd = pStart;
                                    const PIN_ORIENTATION orient = pin->PinDrawOrient( sym->GetTransform() );
                                    switch( orient )
                                    {
                                    case PIN_ORIENTATION::PIN_UP:    pEnd.y -= pin->GetLength(); break;
                                    case PIN_ORIENTATION::PIN_DOWN:  pEnd.y += pin->GetLength(); break;
                                    case PIN_ORIENTATION::PIN_LEFT:  pEnd.x -= pin->GetLength(); break;
                                    case PIN_ORIENTATION::PIN_RIGHT: pEnd.x += pin->GetLength(); break;
                                    default: break;
                                    }
                                    wxPoint2DDouble pp1 = toPx( schIUScale.IUTomm( pStart.x ),
                                                                schIUScale.IUTomm( pStart.y ) );
                                    wxPoint2DDouble pp2 = toPx( schIUScale.IUTomm( pEnd.x ),
                                                                schIUScale.IUTomm( pEnd.y ) );
                                    if( pp1.m_y > br.m_y + 2.0 && std::abs( pp1.m_x - cxPx ) < 24.0 )
                                        hasBottomPinNearCenter = true;

                                    gc->SetPen( wxPen( pinCol, uniformPenPx ) );
                                    gc->StrokeLine( pp1.m_x, pp1.m_y, pp2.m_x, pp2.m_y );

                                    if( scale >= 2.8 && !sym->IsPower() )
                                    {
                                        const bool isVertPin =
                                            ( orient == PIN_ORIENTATION::PIN_UP || orient == PIN_ORIENTATION::PIN_DOWN );
                                        const wxString pNum = pin->GetNumber();
                                        if( !pNum.IsEmpty() && sym->GetShowPinNumbers() )
                                        {
                                            gc->SetFont( smallFont, pinNumCol );
                                            double ntw = 0.0, nth = 0.0;
                                            gc->GetTextExtent( pNum, &ntw, &nth );
                                            if( isVertPin )
                                            {
                                                const double cyMid = 0.5 * ( pp1.m_y + pp2.m_y );
                                                gc->DrawText( pNum, pp1.m_x - nth - 2.0, cyMid + 0.5 * ntw, 1.5707963267948966 );
                                            }
                                            else
                                            {
                                                gc->DrawText( pNum, 0.5 * ( pp1.m_x + pp2.m_x ) - 0.5 * ntw,
                                                              std::min( pp1.m_y, pp2.m_y ) - nth - 1.0 );
                                            }
                                        }
                                        const wxString pName = pin->GetName();
                                        if( !pName.IsEmpty() && pName != wxS( "~" ) && sym->GetShowPinNames() )
                                        {
                                            gc->SetFont( pinNameFont, pinNamCol );
                                            double tw = 0.0, th = 0.0;
                                            gc->GetTextExtent( pName, &tw, &th );
                                            if( orient == PIN_ORIENTATION::PIN_LEFT )
                                            {
                                                gc->DrawText( pName, pp2.m_x - tw - 4.0, pp2.m_y - 0.5 * th );
                                            }
                                            else if( orient == PIN_ORIENTATION::PIN_RIGHT )
                                            {
                                                gc->DrawText( pName, pp2.m_x + 4.0, pp2.m_y - 0.5 * th );
                                            }
                                            else if( orient == PIN_ORIENTATION::PIN_UP )
                                            {
                                                // Bottom pin pointing upward into IC body: draw vertical text reading bottom-to-top
                                                gc->DrawText( pName, pp2.m_x - 0.5 * th, pp2.m_y - 4.0, 1.5707963267948966 );
                                            }
                                            else if( orient == PIN_ORIENTATION::PIN_DOWN )
                                            {
                                                // Top pin pointing downward into IC body: draw vertical text reading bottom-to-top inside body
                                                gc->DrawText( pName, pp2.m_x - 0.5 * th, pp2.m_y + tw + 4.0, 1.5707963267948966 );
                                            }
                                        }
                                    }
                                }

                                const wxString refText = sym->IsPower() ? wxString() : sym->GetRef( &curSheet, false );
                                const wxString valText = sym->GetValue( false, &curSheet, false,
                                                                        Schematic().GetCurrentVariant() );
                                auto drawFieldAtPos = [&]( const SCH_FIELD* fld, const wxString& txt,
                                                           const wxFont& fnt, const wxColour& col,
                                                           double fallbackX, double fallbackY,
                                                           double* outLeftX, double* outBottomY ) -> bool
                                {
                                    if( txt.IsEmpty() )
                                        return false;
                                    gc->SetFont( fnt, col );
                                    double tw = 0.0, th = 0.0;
                                    gc->GetTextExtent( txt, &tw, &th );
                                    double dx = fallbackX;
                                    double dy = fallbackY;
                                    if( fld )
                                    {
                                        const VECTOR2I fpos = fld->GetPosition();
                                        const wxPoint2DDouble fp = toPx( schIUScale.IUTomm( fpos.x ),
                                                                         schIUScale.IUTomm( fpos.y ) );
                                        switch( fld->GetEffectiveHorizJustify() )
                                        {
                                        case GR_TEXT_H_ALIGN_CENTER: dx = fp.m_x - 0.5 * tw; break;
                                        case GR_TEXT_H_ALIGN_RIGHT:  dx = fp.m_x - tw; break;
                                        default:                     dx = fp.m_x; break;
                                        }
                                        switch( fld->GetEffectiveVertJustify() )
                                        {
                                        case GR_TEXT_V_ALIGN_TOP:    dy = fp.m_y; break;
                                        case GR_TEXT_V_ALIGN_BOTTOM: dy = fp.m_y - th; break;
                                        default:                     dy = fp.m_y - 0.5 * th; break;
                                        }
                                    }
                                    gc->DrawText( txt, dx, dy );
                                    if( outLeftX )
                                        *outLeftX = dx;
                                    if( outBottomY )
                                        *outBottomY = dy + th;
                                    return true;
                                };

                                const SCH_FIELD* rf = sym->IsPower() ? nullptr : sym->GetField( FIELD_T::REFERENCE );
                                const SCH_FIELD* vf = sym->GetField( FIELD_T::VALUE );
                                if( !refText.IsEmpty() )
                                {
                                    drawFieldAtPos( rf, refText, bodyFont, refCol,
                                                    tl.m_x, tl.m_y - 16.0, nullptr, nullptr );
                                }

                                double valLeftX   = tl.m_x;
                                double valBottomY = sym->IsPower() ? ( tl.m_y - 2.0 ) : ( br.m_y + 14.0 );
                                if( !valText.IsEmpty() && ( !vf || vf->IsVisible() ) )
                                {
                                    const double fbY = sym->IsPower() ? ( tl.m_y - 14.0 ) : ( br.m_y + 2.0 );
                                    drawFieldAtPos( vf, valText,
                                                    bodyFont, valCol, tl.m_x, fbY,
                                                    &valLeftX, &valBottomY );
                                }

                                if( KIFONT::FONT::GetShowFootprintBadge() && !sym->IsPower() )
                                {
                                    const SCH_FIELD* fpField = sym->GetField( FIELD_T::FOOTPRINT );
                                    if( fpField && !fpField->IsVisible() && !fpField->GetText().IsEmpty() )
                                    {
                                        const std::string badgeStr = lixteen::agent::FormatCompactFootprintBadge(
                                                fpField->GetShownText( &curSheet, true, 0,
                                                                       Schematic().GetCurrentVariant() )
                                                       .utf8_string() );
                                        if( !badgeStr.empty() )
                                        {
                                            const wxString badgeWx = wxString::FromUTF8( badgeStr );
                                            gc->SetFont( badgeFont, badgeCol );
                                            double bw = 0.0, bh = 0.0;
                                            gc->GetTextExtent( badgeWx, &bw, &bh );
                                            double badgeX = cxPx - 0.5 * bw;
                                            double badgeY = valBottomY + 2.0;
                                            if( hasBottomPin && !hasLeftPin && !hasRightPin )
                                            {
                                                badgeX = valLeftX;
                                                badgeY = valBottomY + 2.0;
                                            }
                                            else if( hasBottomPinNearCenter || ( hasBottomPin && ( hasLeftPin || hasRightPin ) ) )
                                            {
                                                badgeX = br.m_x + 6.0;
                                                badgeY = br.m_y + 2.0;
                                            }
                                            gc->DrawText( badgeWx, badgeX, badgeY );
                                        }
                                    }
                                }
                            }

                            // Wires, buses, junctions, no-connects, labels
                            for( SCH_ITEM* item : screen->Items() )
                            {
                                if( !item ) continue;
                                if( item->Type() == SCH_LINE_T )
                                {
                                    SCH_LINE* ln = static_cast<SCH_LINE*>( item );
                                    wxColour col = ( ln->GetLayer() == LAYER_WIRE )
                                                       ? wireCol
                                                       : ( ln->GetLayer() == LAYER_BUS ? busCol : deviceCol );
                                    const double wirePenPx = std::clamp( 0.20 * scale, 1.4, 2.2 );
                                    gc->SetPen( wxPen( col, ln->GetLayer() == LAYER_BUS ? ( wirePenPx * 1.65 ) : wirePenPx ) );
                                    gc->SetBrush( *wxTRANSPARENT_BRUSH );

                                    const double hopRadiusIU = schIUScale.mmToIU( 0.72 );
                                    if( ln->IsWire() || ln->IsBus() )
                                    {
                                        const std::vector<VECTOR3I> hopShape =
                                            ln->BuildWireWithHopShape( screen, hopRadiusIU );
                                        for( size_t ii = 1; ii < hopShape.size(); ++ii )
                                        {
                                            const wxPoint2DDouble p0 = toPx( schIUScale.IUTomm( hopShape[ii - 1].x ),
                                                                             schIUScale.IUTomm( hopShape[ii - 1].y ) );
                                            if( hopShape[ii - 1].z == 0 )
                                            {
                                                const wxPoint2DDouble p1 = toPx( schIUScale.IUTomm( hopShape[ii].x ),
                                                                                 schIUScale.IUTomm( hopShape[ii].y ) );
                                                if( std::hypot( p1.m_x - p0.m_x, p1.m_y - p0.m_y ) > 0.1 )
                                                    gc->StrokeLine( p0.m_x, p0.m_y, p1.m_x, p1.m_y );
                                            }
                                            else if( ii + 1 < hopShape.size() )
                                            {
                                                const wxPoint2DDouble pMid = toPx( schIUScale.IUTomm( hopShape[ii].x ),
                                                                                   schIUScale.IUTomm( hopShape[ii].y ) );
                                                const wxPoint2DDouble pEnd = toPx( schIUScale.IUTomm( hopShape[ii + 1].x ),
                                                                                   schIUScale.IUTomm( hopShape[ii + 1].y ) );
                                                ii += 2;
                                                wxGraphicsPath path = gc->CreatePath();
                                                path.MoveToPoint( p0 );
                                                addArcPoints( path, p0, pMid, pEnd );
                                                gc->StrokePath( path );
                                            }
                                        }
                                    }
                                    else
                                    {
                                        wxPoint2DDouble p1 = toPx( schIUScale.IUTomm( ln->GetStartPoint().x ),
                                                                   schIUScale.IUTomm( ln->GetStartPoint().y ) );
                                        wxPoint2DDouble p2 = toPx( schIUScale.IUTomm( ln->GetEndPoint().x ),
                                                                   schIUScale.IUTomm( ln->GetEndPoint().y ) );
                                        gc->StrokeLine( p1.m_x, p1.m_y, p2.m_x, p2.m_y );
                                    }
                                }
                                else if( item->Type() == SCH_SHEET_T )
                                {
                                    SCH_SHEET* sh = static_cast<SCH_SHEET*>( item );
                                    const VECTOR2I p0 = sh->GetPosition();
                                    const VECTOR2I sz = sh->GetSize();
                                    const wxPoint2DDouble tl = toPx( schIUScale.IUTomm( p0.x ), schIUScale.IUTomm( p0.y ) );
                                    const wxPoint2DDouble br = toPx( schIUScale.IUTomm( p0.x + sz.x ), schIUScale.IUTomm( p0.y + sz.y ) );
                                    const wxColour shBorder = isDarkTheme ? wxColour( 56, 189, 248 ) : wxColour( 14, 116, 144 );
                                    const wxColour shFill   = isDarkTheme ? wxColour( 22, 34, 48 ) : wxColour( 236, 250, 255 );
                                    gc->SetBrush( wxBrush( shFill ) );
                                    gc->SetPen( wxPen( shBorder, std::clamp( 0.28 * scale, 1.8, 3.0 ) ) );
                                    gc->DrawRectangle( tl.m_x, tl.m_y, br.m_x - tl.m_x, br.m_y - tl.m_y );
                                    const wxString sName = sh->GetName();
                                    const wxString sFile = sh->GetFileName();
                                    if( !sName.IsEmpty() )
                                    {
                                        gc->SetFont( titleFont, shBorder );
                                        double tw = 0.0, th = 0.0;
                                        gc->GetTextExtent( sName, &tw, &th );
                                        gc->DrawText( sName, tl.m_x + 4.0, tl.m_y - th - 4.0 );
                                    }
                                    if( !sFile.IsEmpty() )
                                    {
                                        gc->SetFont( bodyFont, valCol );
                                        gc->DrawText( sFile, tl.m_x + 4.0, br.m_y + 4.0 );
                                    }
                                }
                                else if( item->Type() == SCH_JUNCTION_T )
                                {
                                    wxPoint2DDouble pt = toPx( schIUScale.IUTomm( item->GetPosition().x ),
                                                               schIUScale.IUTomm( item->GetPosition().y ) );
                                    const double jr = std::clamp( 0.44 * scale, 2.8, 4.6 );
                                    gc->SetPen( *wxTRANSPARENT_PEN );
                                    gc->SetBrush( wxBrush( bgCol ) );
                                    gc->DrawEllipse( pt.m_x - jr * 1.26, pt.m_y - jr * 1.26, jr * 2.52, jr * 2.52 );
                                    gc->SetBrush( wxBrush( juncCol ) );
                                    gc->DrawEllipse( pt.m_x - jr, pt.m_y - jr, jr * 2.0, jr * 2.0 );
                                }
                                else if( item->Type() == SCH_NO_CONNECT_T )
                                {
                                    wxPoint2DDouble pt = toPx( schIUScale.IUTomm( item->GetPosition().x ),
                                                               schIUScale.IUTomm( item->GetPosition().y ) );
                                    const double nd = std::clamp( 0.42 * scale, 2.8, 5.2 );
                                    gc->SetPen( wxPen( ncCol, std::clamp( 0.17 * scale, 1.2, 1.9 ) ) );
                                    gc->StrokeLine( pt.m_x - nd, pt.m_y - nd, pt.m_x + nd, pt.m_y + nd );
                                    gc->StrokeLine( pt.m_x - nd, pt.m_y + nd, pt.m_x + nd, pt.m_y - nd );
                                }
                                else if( item->Type() == SCH_LABEL_T || item->Type() == SCH_GLOBAL_LABEL_T ||
                                         item->Type() == SCH_HIER_LABEL_T )
                                {
                                    SCH_LABEL_BASE* lbl = static_cast<SCH_LABEL_BASE*>( item );
                                    wxPoint2DDouble pt = toPx( schIUScale.IUTomm( lbl->GetPosition().x ),
                                                               schIUScale.IUTomm( lbl->GetPosition().y ) );
                                    const wxColour lCol = ( item->Type() == SCH_GLOBAL_LABEL_T ) ? globLblCol : locLblCol;
                                    gc->SetFont( pinNameFont, lCol );
                                    double ltw = 0.0, lth = 0.0;
                                    gc->GetTextExtent( lbl->GetText(), &ltw, &lth );
                                    if( lbl->GetSpinStyle() == SPIN_STYLE::UP || lbl->GetSpinStyle() == SPIN_STYLE::BOTTOM )
                                    {
                                        const double ly = ( lbl->GetSpinStyle() == SPIN_STYLE::UP ) ? ( pt.m_y - 2.0 ) : ( pt.m_y + ltw + 2.0 );
                                        gc->DrawText( lbl->GetText(), pt.m_x - lth - 1.5, ly, 1.5707963267948966 );
                                    }
                                    else
                                    {
                                        const double lx = ( lbl->GetSpinStyle() == SPIN_STYLE::LEFT )
                                                              ? ( pt.m_x - ltw - 2.0 )
                                                              : ( pt.m_x + 2.0 );
                                        gc->DrawText( lbl->GetText(), lx, pt.m_y - lth - 1.2 );
                                    }
                                }
                                else if( item->Type() == SCH_DIRECTIVE_LABEL_T )
                                {
                                    SCH_DIRECTIVE_LABEL* dir = static_cast<SCH_DIRECTIVE_LABEL*>( item );
                                    wxPoint2DDouble pt = toPx( schIUScale.IUTomm( dir->GetPosition().x ),
                                                               schIUScale.IUTomm( dir->GetPosition().y ) );
                                    auto mapW = [&]( double dxMm, double dyMm ) -> wxPoint2DDouble
                                    {
                                        return wxPoint2DDouble( pt.m_x + dxMm * scale, pt.m_y + dyMm * scale );
                                    };
                                    // Paper knockout halo behind AD+ coupled differential-pair wave emblem
                                    gc->SetPen( *wxTRANSPARENT_PEN );
                                    gc->SetBrush( wxBrush( wxColour( bgCol.Red(), bgCol.Green(), bgCol.Blue(), 230 ) ) );
                                    gc->DrawRectangle( pt.m_x - 1.68 * scale, pt.m_y - 0.66 * scale,
                                                       3.36 * scale, 1.32 * scale );
                                    gc->SetPen( wxPen( diffCol, std::clamp( 0.18 * scale, 1.3, 2.0 ) ) );
                                    gc->SetBrush( *wxTRANSPARENT_BRUSH );
                                    wxGraphicsPath upPath = gc->CreatePath();
                                    upPath.MoveToPoint( mapW( -1.55, -0.46 ) );
                                    upPath.AddLineToPoint( mapW( -1.00, -0.46 ) );
                                    upPath.AddLineToPoint( mapW( -0.56, -0.15 ) );
                                    upPath.AddLineToPoint( mapW(  0.56, -0.15 ) );
                                    upPath.AddLineToPoint( mapW(  1.00, -0.46 ) );
                                    upPath.AddLineToPoint( mapW(  1.55, -0.46 ) );
                                    gc->StrokePath( upPath );
                                    wxGraphicsPath dnPath = gc->CreatePath();
                                    dnPath.MoveToPoint( mapW( -1.55,  0.46 ) );
                                    dnPath.AddLineToPoint( mapW( -1.00,  0.46 ) );
                                    dnPath.AddLineToPoint( mapW( -0.56,  0.15 ) );
                                    dnPath.AddLineToPoint( mapW(  0.56,  0.15 ) );
                                    dnPath.AddLineToPoint( mapW(  1.00,  0.46 ) );
                                    dnPath.AddLineToPoint( mapW(  1.55,  0.46 ) );
                                    gc->StrokePath( dnPath );
                                }
                                else if( item->Type() == SCH_TEXT_T )
                                {
                                    SCH_TEXT* st = static_cast<SCH_TEXT*>( item );
                                    wxPoint2DDouble pt = toPx( schIUScale.IUTomm( st->GetPosition().x ),
                                                               schIUScale.IUTomm( st->GetPosition().y ) );
                                    const wxColour tc( 18, 138, 172 );
                                    gc->SetFont( bodyFont, tc );
                                    double stw = 0.0, sth = 0.0;
                                    gc->GetTextExtent( st->GetText(), &stw, &sth );
                                    gc->DrawText( st->GetText(), pt.m_x, pt.m_y - 0.5 * sth );
                                }
                            }
                        }
                    }

                    const bool saved = bmp.SaveFile( outPath, wxBITMAP_TYPE_PNG );
                    wxULongLong fsz = saved ? wxFileName::GetSize( outPath ) : wxInvalidSize;
                    reply.ok              = saved && fsz != wxInvalidSize && fsz.GetValue() > 0;
                    reply.output_path     = toUtf8( outPath );
                    reply.image_width_px  = imgW;
                    reply.image_height_px = imgH;
                    reply.file_size_bytes = ( fsz != wxInvalidSize ) ? static_cast<std::size_t>( fsz.GetValue() ) : 0;
                    if( !reply.ok )
                        reply.error = "导出原理图 PNG 截图失败";
                }
            }
            else
            {
                reply.error = "未知的原理图命令: " + cmd.action;
            }

            payload = lixteen::agent::SerializeEditorMutationReplyJson( reply );
            break;
        }

        if( payload.rfind( "M5_SCH_PLACE_DIFF_PAIR:", 0 ) == 0 )
        {
            aHandled = true;
            SCH_SCREEN* screen = GetScreen();
            if( !screen )
            {
                payload = R"({"ok":false,"error":"当前未打开原理图图纸"})";
                break;
            }
            const nlohmann::json req = nlohmann::json::parse( payload.substr( 23 ), nullptr, false );
            if( req.is_discarded() || !req.is_object() )
            {
                payload = R"({"ok":false,"error":"差分对参数格式无效"})";
                break;
            }

            std::string baseName = req.value( "base_name", "USB_D" );
            if( baseName.empty() ) baseName = "DIFF";
            const std::string suffixStyle = req.value( "suffix_style", "pm" );  // "pm" (+/-) | "pn" (_P/_N)
            const std::string labelKind   = req.value( "label_kind", "local" ); // "local" | "global"
            const std::string netclass    = req.value( "netclass", "USB_90R" );
            const std::string badgeText   = req.value( "badge_text", "DIFF 90Ω" );
            const bool        addWires    = req.value( "add_wires", true );
            const bool        addDir      = req.value( "add_directive", true );

            const std::string posName = baseName + ( suffixStyle == "pn" ? "_P" : "+" );
            const std::string negName = baseName + ( suffixStyle == "pn" ? "_N" : "-" );

            double cxMm = 114.3;
            double cyMm = 88.9;
            if( GetCanvas() && GetCanvas()->GetView() )
            {
                const VECTOR2D center = GetCanvas()->GetView()->GetCenter();
                cxMm = schIUScale.IUTomm( static_cast<int>( std::llround( center.x ) ) );
                cyMm = schIUScale.IUTomm( static_cast<int>( std::llround( center.y ) ) );
            }
            // Snap to 2.54 mm (100 mil) grid
            cxMm = std::round( cxMm / 2.54 ) * 2.54;
            cyMm = std::round( cyMm / 2.54 ) * 2.54;

            const double xLeft  = cxMm - 5.08;
            const double xRight = cxMm + 7.62;
            const double yPos   = cyMm;
            const double yNeg   = cyMm + 2.54;

            SCH_COMMIT commit( this );
            if( addWires )
            {
                for( double wy : { yPos, yNeg } )
                {
                    SCH_LINE* w = new SCH_LINE(
                        VECTOR2I( schIUScale.mmToIU( xLeft ), schIUScale.mmToIU( wy ) ),
                        LAYER_WIRE );
                    w->SetEndPoint( VECTOR2I( schIUScale.mmToIU( xRight ), schIUScale.mmToIU( wy ) ) );
                    commit.Add( w, screen );
                }
            }

            auto makeLbl = [&]( const std::string& name, double x, double y )
            {
                const VECTOR2I p( schIUScale.mmToIU( x ), schIUScale.mmToIU( y ) );
                SCH_LABEL_BASE* lbl = ( labelKind == "global" )
                                          ? static_cast<SCH_LABEL_BASE*>( new SCH_GLOBALLABEL( p, wxString::FromUTF8( name ) ) )
                                          : static_cast<SCH_LABEL_BASE*>( new SCH_LABEL( p, wxString::FromUTF8( name ) ) );
                if( labelKind != "global" )
                {
                    lbl->SetSpinStyle( SPIN_STYLE::RIGHT );
                    const int lblSz = schIUScale.mmToIU( 1.02 );
                    lbl->SetTextSize( VECTOR2I( lblSz, lblSz ) );
                }
                commit.Add( lbl, screen );
            };
            makeLbl( posName, xLeft + 1.27, yPos );
            makeLbl( negName, xLeft + 1.27, yNeg );

            if( addDir )
            {
                const std::string effClass = netclass.empty()
                                                 ? ( badgeText.empty() ? std::string( "DIFF_90R" ) : badgeText )
                                                 : netclass;
                for( double wy : { yPos, yNeg } )
                {
                    const VECTOR2I dp( schIUScale.mmToIU( xRight - 1.27 ), schIUScale.mmToIU( wy ) );
                    SCH_DIRECTIVE_LABEL* dir = new SCH_DIRECTIVE_LABEL( dp );
                    dir->SetShape( LABEL_FLAG_SHAPE::F_DIAMOND );
                    SCH_FIELD nc( dir, FIELD_T::USER, wxT( "Netclass" ) );
                    nc.SetText( wxString::FromUTF8( effClass ) );
                    nc.SetTextPos( dp + VECTOR2I( schIUScale.mmToIU( 1.50 ),
                                                  ( wy == yPos ) ? -schIUScale.mmToIU( 1.00 )
                                                                 : schIUScale.mmToIU( 1.00 ) ) );
                    // SCH_PAINTER draws the sleek AD+ coupled microstrip wave emblem + optional micro-ohm tag directly
                    nc.SetVisible( false );
                    dir->GetFields().push_back( nc );
                    commit.Add( dir, screen );
                }
            }

            RecalculateConnections( &commit, GLOBAL_CLEANUP );
            commit.Push( wxString::FromUTF8( "放置差分对 " + posName + " / " + negName ) );
            if( GetCanvas() )
                GetCanvas()->Refresh();

            payload = nlohmann::json({
                {"ok", true},
                {"pos_net", posName},
                {"neg_net", negName},
                {"netclass", netclass},
                {"x_mm", cxMm},
                {"y_mm", cyMm},
            }).dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_SCH_DISTRIBUTE:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply = { { "ok", false } };
            try
            {
                const nlohmann::json req = nlohmann::json::parse(
                        payload.substr( std::strlen( "LIXTEEN_SCH_DISTRIBUTE:" ) ) );
                const std::string axis = req.value( "axis", "horizontal" );
                std::vector<std::string> refs;
                if( req.contains( "refs" ) && req["refs"].is_array() )
                {
                    for( const auto& r : req["refs"] )
                        if( r.is_string() ) refs.push_back( r.get<std::string>() );
                }
                SCH_SCREEN* screen = GetScreen();
                const SCH_SHEET_PATH& curSheet = GetCurrentSheet();
                std::vector<SCH_SYMBOL*> syms;
                if( screen )
                {
                    for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        SCH_SYMBOL* s = static_cast<SCH_SYMBOL*>( it );
                        const std::string refStr = SchUtf8( s->GetRef( &curSheet, false ) );
                        if( refs.empty() && !s->IsPower() )
                            syms.push_back( s );
                        else if( std::find( refs.begin(), refs.end(), refStr ) != refs.end() )
                            syms.push_back( s );
                    }
                }
                std::vector<lixteen::cad::SchAlignItemInput> inputs;
                for( SCH_SYMBOL* s : syms )
                {
                    const BOX2I bb = s->GetBoundingBox();
                    lixteen::cad::SchAlignItemInput in;
                    in.id           = SchUtf8( s->GetRef( &curSheet, false ) );
                    in.anchor_x_mm  = schIUScale.IUTomm( s->GetPosition().x );
                    in.anchor_y_mm  = schIUScale.IUTomm( s->GetPosition().y );
                    in.min_x_mm     = schIUScale.IUTomm( bb.GetLeft() );
                    in.min_y_mm     = schIUScale.IUTomm( bb.GetTop() );
                    in.max_x_mm     = schIUScale.IUTomm( bb.GetRight() );
                    in.max_y_mm     = schIUScale.IUTomm( bb.GetBottom() );
                    in.locked       = s->IsLocked();
                    in.snap_to_grid = true;
                    inputs.push_back( in );
                }
                const auto mode = ( axis == "vertical" )
                                          ? lixteen::cad::SchAlignMode::DistributeVertically
                                          : lixteen::cad::SchAlignMode::DistributeHorizontally;
                const auto res = lixteen::cad::ComputeSchematicAlignAndDistribute( inputs, mode, 1.27 );
                if( res.ok && screen )
                {
                    SCH_COMMIT commit( this );
                    for( size_t i = 0; i < syms.size() && i < res.deltas.size(); ++i )
                    {
                        if( res.deltas[i].moved )
                        {
                            commit.Modify( syms[i], screen, RECURSE_MODE::RECURSE );
                            syms[i]->Move( VECTOR2I( schIUScale.mmToIU( res.deltas[i].dx_mm ),
                                                     schIUScale.mmToIU( res.deltas[i].dy_mm ) ) );
                        }
                    }
                    commit.Push( _( "M9.2 Distribute Symbols" ) );
                    if( GetCanvas() ) GetCanvas()->Refresh();
                    nlohmann::json coords = nlohmann::json::array();
                    for( SCH_SYMBOL* s : syms )
                    {
                        coords.push_back( {
                            { "ref", SchUtf8( s->GetRef( &curSheet, false ) ) },
                            { "x_mm", schIUScale.IUTomm( s->GetPosition().x ) },
                            { "y_mm", schIUScale.IUTomm( s->GetPosition().y ) }
                        } );
                    }
                    reply["ok"]          = true;
                    reply["moved_count"] = res.moved_count;
                    reply["step_mm"]     = res.step_mm;
                    reply["positions"]   = coords;
                }
            }
            catch( const std::exception& ex )
            {
                reply["error"] = ex.what();
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_SCH_PIN_STUBS:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply = { { "ok", false } };
            try
            {
                const nlohmann::json req = nlohmann::json::parse(
                        payload.substr( std::strlen( "LIXTEEN_SCH_PIN_STUBS:" ) ) );
                const std::string targetRef = req.value( "ref", "" );
                SCH_SCREEN* screen = GetScreen();
                const SCH_SHEET_PATH& curSheet = GetCurrentSheet();
                SCH_SYMBOL* sym = nullptr;
                if( screen )
                {
                    for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        SCH_SYMBOL* s = static_cast<SCH_SYMBOL*>( it );
                        if( SchUtf8( s->GetRef( &curSheet, false ) ) == targetRef )
                        {
                            sym = s;
                            break;
                        }
                    }
                }
                if( sym && screen )
                {
                    std::vector<VECTOR2I> connectedPts;
                    for( SCH_ITEM* it : screen->Items() )
                    {
                        if( it && it->Type() == SCH_LINE_T && static_cast<SCH_LINE*>( it )->GetLayer() == LAYER_WIRE )
                        {
                            connectedPts.push_back( static_cast<SCH_LINE*>( it )->GetStartPoint() );
                            connectedPts.push_back( static_cast<SCH_LINE*>( it )->GetEndPoint() );
                        }
                    }
                    auto isConn = [&]( const VECTOR2I& pt )
                    {
                        for( const VECTOR2I& cp : connectedPts )
                            if( std::abs( cp.x - pt.x ) <= 2000 && std::abs( cp.y - pt.y ) <= 2000 )
                                return true;
                        return false;
                    };
                    std::vector<lixteen::cad::SchPinEndpointInput> pinInputs;
                    for( SCH_PIN* pin : sym->GetPins( &curSheet ) )
                    {
                        if( !pin || !pin->IsVisible() ) continue;
                        lixteen::cad::SchPinEndpointInput pi;
                        pi.pin_number        = SchUtf8( pin->GetNumber() );
                        pi.pin_name          = SchUtf8( pin->GetName() );
                        pi.tip_x_mm          = schIUScale.IUTomm( pin->GetPosition().x );
                        pi.tip_y_mm          = schIUScale.IUTomm( pin->GetPosition().y );
                        pi.root_x_mm         = schIUScale.IUTomm( pin->GetPinRoot().x );
                        pi.root_y_mm         = schIUScale.IUTomm( pin->GetPinRoot().y );
                        pi.is_power          = pin->IsPower() || pin->GetType() == ELECTRICAL_PINTYPE::PT_POWER_IN
                                               || pin->GetType() == ELECTRICAL_PINTYPE::PT_POWER_OUT;
                        pi.is_no_connect     = ( pin->GetType() == ELECTRICAL_PINTYPE::PT_NC );
                        pi.already_connected = isConn( pin->GetPosition() );
                        pinInputs.push_back( std::move( pi ) );
                    }
                    lixteen::cad::SequentialPinFanoutOptions opts;
                    opts.label_pattern        = req.value( "pattern", "D0..D7" );
                    opts.side_filter          = static_cast<lixteen::cad::PinFanoutSideFilter>( req.value( "side_filter", 0 ) );
                    opts.stub_length_mm       = req.value( "stub_length_mm", 5.08 );
                    opts.skip_power_pins      = req.value( "skip_power", true );
                    opts.skip_nc_pins         = req.value( "skip_nc", true );
                    opts.skip_already_connected = req.value( "skip_connected", true );
                    opts.draw_bus_spine       = req.value( "draw_bus_spine", false );
                    const BOX2I body = sym->GetBodyBoundingBox();
                    opts.symbol_center_x_mm = schIUScale.IUTomm( body.Centre().x );
                    opts.symbol_center_y_mm = schIUScale.IUTomm( body.Centre().y );

                    const auto plan = lixteen::cad::PlanSequentialPinFanoutLabels( pinInputs, opts );
                    if( plan.ok && !plan.stubs.empty() )
                    {
                        SCH_COMMIT commit( this );
                        nlohmann::json lbls = nlohmann::json::array();
                        for( const auto& st : plan.stubs )
                        {
                            SCH_LINE* wire = new SCH_LINE(
                                    VECTOR2I( schIUScale.mmToIU( st.x0_mm ), schIUScale.mmToIU( st.y0_mm ) ), LAYER_WIRE );
                            wire->SetEndPoint( VECTOR2I( schIUScale.mmToIU( st.x1_mm ), schIUScale.mmToIU( st.y1_mm ) ) );
                            commit.Add( wire, screen );
                            SCH_LABEL* lbl = new SCH_LABEL(
                                    VECTOR2I( schIUScale.mmToIU( st.label_x_mm ), schIUScale.mmToIU( st.label_y_mm ) ),
                                    wxString::FromUTF8( st.net_label ) );
                            if( st.side == "left" )       lbl->SetSpinStyle( SPIN_STYLE::LEFT );
                            else if( st.side == "right" ) lbl->SetSpinStyle( SPIN_STYLE::RIGHT );
                            else if( st.side == "top" )   lbl->SetSpinStyle( SPIN_STYLE::UP );
                            else                          lbl->SetSpinStyle( SPIN_STYLE::BOTTOM );
                            commit.Add( lbl, screen );
                            lbls.push_back( st.net_label );
                        }
                        RecalculateConnections( &commit, GLOBAL_CLEANUP );
                        commit.Push( _( "M9.2 Auto Pin Stubs" ) );
                        if( GetCanvas() ) GetCanvas()->Refresh();
                        reply["ok"]         = true;
                        reply["stub_count"] = static_cast<int>( plan.stubs.size() );
                        reply["labels"]     = lbls;
                    }
                }
            }
            catch( const std::exception& ex )
            {
                reply["error"] = ex.what();
            }
            payload = reply.dump();
            break;
        }

        if( payload.rfind( "LIXTEEN_SCH_QUICK_SWAP:", 0 ) == 0 )
        {
            aHandled = true;
            nlohmann::json reply = { { "ok", false } };
            try
            {
                const nlohmann::json req = nlohmann::json::parse(
                        payload.substr( std::strlen( "LIXTEEN_SCH_QUICK_SWAP:" ) ) );
                const std::string targetRef = req.value( "ref", "" );
                SCH_SCREEN* screen = GetScreen();
                const SCH_SHEET_PATH& curSheet = GetCurrentSheet();
                SCH_SYMBOL* sym = nullptr;
                if( screen )
                {
                    for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        SCH_SYMBOL* s = static_cast<SCH_SYMBOL*>( it );
                        if( SchUtf8( s->GetRef( &curSheet, false ) ) == targetRef )
                        {
                            sym = s;
                            break;
                        }
                    }
                }
                if( sym && screen )
                {
                    auto collectPinNets = [&]() -> std::vector<std::string>
                    {
                        std::vector<std::string> nets;
                        for( SCH_PIN* p : sym->GetPins( &curSheet ) )
                        {
                            std::string n;
                            if( p && p->Connection( &curSheet ) )
                                n = SchUtf8( p->Connection( &curSheet )->Name() );
                            nets.push_back( n );
                        }
                        return nets;
                    };
                    const auto beforeNets = collectPinNets();
                    SCH_COMMIT commit( this );
                    commit.Modify( sym, screen );
                    if( req.contains( "value" ) && sym->GetField( FIELD_T::VALUE ) )
                        sym->GetField( FIELD_T::VALUE )->SetText( wxString::FromUTF8( req.value( "value", "" ) ) );
                    if( req.contains( "footprint" ) && sym->GetField( FIELD_T::FOOTPRINT ) )
                        sym->GetField( FIELD_T::FOOTPRINT )->SetText( wxString::FromUTF8( req.value( "footprint", "" ) ) );
                    if( req.contains( "lcsc" ) )
                        UpsertSymbolHiddenUserField( sym, wxS( "LCSC" ), wxString::FromUTF8( req.value( "lcsc", "" ) ), true );
                    if( req.contains( "mpn" ) )
                        UpsertSymbolHiddenUserField( sym, wxS( "MPN" ), wxString::FromUTF8( req.value( "mpn", "" ) ), true );
                    RecalculateConnections( &commit, GLOBAL_CLEANUP );
                    commit.Push( _( "M9.2 Quick Swap Footprint & LCSC" ) );
                    const auto afterNets = collectPinNets();
                    reply["ok"]               = true;
                    reply["wires_preserved"]  = ( beforeNets == afterNets );
                    reply["pin_count"]        = static_cast<int>( afterNets.size() );
                    reply["footprint"]        = sym->GetField( FIELD_T::FOOTPRINT )
                                                        ? SchUtf8( sym->GetField( FIELD_T::FOOTPRINT )->GetText() )
                                                        : std::string();
                    reply["lcsc"]             = sym->FindFieldCaseInsensitive( wxS( "LCSC" ) )
                                                        ? SchUtf8( sym->FindFieldCaseInsensitive( wxS( "LCSC" ) )->GetText() )
                                                        : std::string();
                }
            }
            catch( const std::exception& ex )
            {
                reply["error"] = ex.what();
            }
            payload = reply.dump();
            break;
        }

        break;
    } while( false );
}
