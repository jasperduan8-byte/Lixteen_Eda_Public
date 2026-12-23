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
#include <lixteen/workbench/hotkey_keymap.h>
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
#include <unordered_set>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

using namespace lixteen::sch_mail;

void SCH_EDIT_FRAME::lixteenHandleRunCheckMail( std::string& payload )
{
    bool handled = false;
    lixteenHandleSchSearchLocateMail( payload, handled );
    if( handled ) return;
    lixteenHandleSchInspectorToolbarMail( payload, handled );
    if( handled ) return;
    lixteenHandleSchDocsExportMail( payload, handled );
    if( handled ) return;
    lixteenHandleSchEditAiMail( payload, handled );
    if( handled ) return;

    // Default fallback: run schematic ERC check (supports optional LIXTEEN_RUN_ERC_SELECTIVE:<json>)
    do
    {
        bool                            isSelective      = false;
        bool                            currentSheetOnly = false;
        std::unordered_set<std::string> enabledGroups;

        if( payload.rfind( "LIXTEEN_RUN_ERC_SELECTIVE:", 0 ) == 0 )
        {
            const nlohmann::json req = nlohmann::json::parse(
                    payload.substr( sizeof( "LIXTEEN_RUN_ERC_SELECTIVE:" ) - 1 ), nullptr, false );
            if( req.is_object() )
            {
                isSelective      = true;
                currentSheetOnly = req.value( "current_sheet_only", false );
                if( req.contains( "enabled_groups" ) && req["enabled_groups"].is_array() )
                {
                    for( const auto& item : req["enabled_groups"] )
                    {
                        if( item.is_string() )
                            enabledGroups.insert( item.get<std::string>() );
                    }
                }
            }
        }

        auto ercGroupForCode = []( int aErrCode, const std::string& aKey ) -> const char*
        {
            switch( aErrCode )
            {
            case ERCE_PIN_TO_PIN_ERROR:
            case ERCE_PIN_TO_PIN_WARNING:
            case ERCE_DUPLICATE_PIN_ERROR:
            case ERCE_DRIVER_CONFLICT:
            case ERCE_GROUND_PIN_NOT_GROUND:
                return "pin_conflict";
            case ERCE_PIN_NOT_CONNECTED:
            case ERCE_NOCONNECT_CONNECTED:
            case ERCE_NOCONNECT_NOT_CONNECTED:
            case ERCE_MISSING_INPUT_PIN:
            case ERCE_MISSING_BIDI_PIN:
            case ERCE_MISSING_POWER_INPUT_PIN:
                return "pin_unconnected";
            case ERCE_WIRE_DANGLING:
            case ERCE_UNCONNECTED_WIRE_ENDPOINT:
            case ERCE_FOUR_WAY_JUNCTION:
            case ERCE_ENDPOINT_OFF_GRID:
            case ERCE_LABEL_MULTIPLE_WIRES:
                return "wire_dangling";
            case ERCE_POWERPIN_NOT_DRIVEN:
            case ERCE_PIN_NOT_DRIVEN:
            case ERCE_SIMILAR_POWER:
            case ERCE_SIMILAR_LABEL_AND_POWER:
                return "power_driven";
            case ERCE_SINGLE_GLOBAL_LABEL:
            case ERCE_LABEL_SINGLE_PIN:
            case ERCE_LABEL_NOT_CONNECTED:
            case ERCE_SAME_LOCAL_GLOBAL_LABEL:
                return "label_isolated";
            case ERCE_SIMILAR_LABELS:
                return "label_similar";
            case ERCE_HIERACHICAL_LABEL:
            case ERCE_DUPLICATE_SHEET_NAME:
            case ERCE_BUS_ALIAS_CONFLICT:
            case ERCE_BUS_ENTRY_CONFLICT:
            case ERCE_BUS_TO_BUS_CONFLICT:
            case ERCE_BUS_TO_NET_CONFLICT:
            case ERCE_BUS_ENTRY_NEEDED:
                return "hier_bus";
            case ERCE_UNANNOTATED:
            case ERCE_DUPLICATE_REFERENCE:
            case ERCE_EXTRA_UNITS:
            case ERCE_MISSING_UNIT:
            case ERCE_DIFFERENT_UNIT_VALUE:
            case ERCE_DIFFERENT_UNIT_NET:
                return "annotation";
            case ERCE_FOOTPRINT_LINK_ISSUES:
            case ERCE_FOOTPRINT_FILTERS:
            case ERCE_DIFFERENT_UNIT_FP:
                return "footprint_link";
            case ERCE_LIB_SYMBOL_ISSUES:
            case ERCE_LIB_SYMBOL_MISMATCH:
                return "lib_parity";
            default:
                if( aKey.find( "uart" ) != std::string::npos || aKey.find( "serial" ) != std::string::npos )
                    return "uart_swap";
                if( aKey.find( "diff" ) != std::string::npos )
                    return "diff_naming";
                return "misc_erc";
            }
        };

        if( m_toolManager )
            m_toolManager->RunAction( ACTIONS::selectionClear );

        if( SCH_SCREEN* screen = GetScreen(); screen && GetCanvas() && GetCanvas()->GetView() )
        {
            for( SCH_ITEM* marker : screen->Items().OfType( SCH_MARKER_T ) )
                GetCanvas()->GetView()->Remove( marker );
        }

        m_schematic->RecordERCExclusions();
        SCH_SCREENS screens( m_schematic->Root() );
        screens.DeleteAllMarkers( MARKER_BASE::MARKER_ERC, true );

        m_schematic->Hierarchy().AnnotatePowerSymbols();

        CheckAnnotate(
                []( ERCE_T aType, const wxString& aMsg, SCH_REFERENCE* aItemA,
                    SCH_REFERENCE* aItemB )
                {
                    std::shared_ptr<ERC_ITEM> ercItem = ERC_ITEM::Create( aType );
                    ercItem->SetErrorMessage( aMsg );

                    if( aItemB )
                        ercItem->SetItems( aItemA->GetSymbol(), aItemB->GetSymbol() );
                    else
                        ercItem->SetItems( aItemA->GetSymbol() );

                    SCH_MARKER* marker = new SCH_MARKER( std::move( ercItem ),
                                                         aItemA->GetSymbol()->GetPosition() );
                    aItemA->GetSheetPath().LastScreen()->Append( marker );
                },
                ANNOTATE_ALL, true, SYMBOL_FILTER_NON_POWER );

        LIXTEEN_SCH_SILENT_PROGRESS_REPORTER reporter;
        ERC_TESTER                           tester( m_schematic, false );
        KIGFX::SCH_VIEW*                     view = GetCanvas() ? GetCanvas()->GetView() : nullptr;

        tester.RunTests( view ? view->GetDrawingSheet() : nullptr, this,
                         Kiway().KiFACE( KIWAY::FACE_CVPCB ), &Prj(), &reporter );

        if( isSelective )
        {
            const std::string curSheetStr = m_schematic->CurrentSheet().PathAsString().ToStdString();
            for( SCH_SCREEN* scr = screens.GetFirst(); scr; scr = screens.GetNext() )
            {
                if( !scr )
                    continue;

                std::vector<SCH_ITEM*> toDelete;
                for( SCH_ITEM* item : scr->Items().OfType( SCH_MARKER_T ) )
                {
                    SCH_MARKER* m = static_cast<SCH_MARKER*>( item );
                    std::shared_ptr<ERC_ITEM> rc =
                            std::dynamic_pointer_cast<ERC_ITEM>( m->GetRCItem() );
                    if( !rc )
                        continue;

                    const std::string key = rc->GetSettingsKey().ToStdString();
                    const char*       grp = ercGroupForCode( rc->GetErrorCode(), key );
                    bool              keep = ( enabledGroups.count( grp ) > 0 );
                    if( keep && currentSheetOnly )
                    {
                        SCH_SHEET_PATH sp;
                        if( rc->IsSheetSpecific() )
                            sp = rc->GetSpecificSheetPath();
                        else if( rc->MainItemHasSheetPath() )
                            sp = rc->GetMainItemSheetPath();

                        if( !sp.empty() && sp.PathAsString().ToStdString() != curSheetStr )
                            keep = false;
                        else if( sp.empty() && scr != GetScreen() )
                            keep = false;
                    }
                    if( !keep )
                        toDelete.push_back( item );
                }
                for( SCH_ITEM* delItem : toDelete )
                {
                    if( view && scr == GetScreen() )
                        view->Remove( delItem );
                    scr->Remove( delItem );
                    delete delItem;
                }
            }
        }

        if( SCH_SCREEN* screen = GetScreen(); screen && view )
        {
            for( SCH_ITEM* marker : screen->Items().OfType( SCH_MARKER_T ) )
            {
                view->Remove( marker );
                view->Add( marker );
            }

            GetCanvas()->Refresh();
        }

        SHEETLIST_ERC_ITEMS_PROVIDER provider( m_schematic );
        provider.SetSeverities( RPT_SEVERITY_ERROR | RPT_SEVERITY_WARNING );

        std::vector<lixteen::workbench::DiagnosticEntry> entries;
        entries.reserve( static_cast<size_t>( std::max( 0, provider.GetCount() ) ) );

        for( int i = 0; i < provider.GetCount(); ++i )
        {
            std::shared_ptr<ERC_ITEM> ercItem = provider.GetERCItem( i );

            if( !ercItem )
                continue;

            SCH_MARKER* marker = dynamic_cast<SCH_MARKER*>( ercItem->GetParent() );

            if( marker && marker->IsExcluded() )
                continue;

            SEVERITY sev = m_schematic->ErcSettings().GetSeverity( ercItem->GetErrorCode() );
            lixteen::workbench::DiagnosticEntry entry;
            entry.source = lixteen::workbench::DiagnosticSource::Erc;
            entry.severity = ( sev == RPT_SEVERITY_WARNING )
                                     ? lixteen::workbench::DiagnosticSeverity::Warning
                                     : lixteen::workbench::DiagnosticSeverity::Error;
            entry.code   = ercItem->GetSettingsKey().ToStdString();
            const std::string rawRuleTitle = ercItem->GetErrorText( true ).ToUTF8().data();
            entry.detail = ercItem->GetErrorMessage( true ).ToUTF8().data();

            KIID mainUuid   = ercItem->GetMainItemID();
            KIID auxUuid    = ercItem->GetAuxItemID();
            KIID targetUuid = ( mainUuid != niluuid ) ? mainUuid
                                                      : ( marker ? marker->GetUUID() : niluuid );

            SCH_SHEET_PATH sheetPath;

            if( ercItem->IsSheetSpecific() )
                sheetPath = ercItem->GetSpecificSheetPath();
            else if( ercItem->MainItemHasSheetPath() )
                sheetPath = ercItem->GetMainItemSheetPath();
            else if( targetUuid != niluuid )
                m_schematic->ResolveItem( targetUuid, &sheetPath, true );

            SCH_ITEM* mainItem = ( mainUuid != niluuid )
                                         ? m_schematic->ResolveItem( mainUuid, nullptr, true )
                                         : nullptr;
            SCH_ITEM* auxItem  = ( auxUuid != niluuid )
                                         ? m_schematic->ResolveItem( auxUuid, nullptr, true )
                                         : nullptr;

            auto describeSchItemLead = [&]( SCH_ITEM* aIt ) -> std::string
            {
                if( !aIt )
                    return {};
                const SCH_SHEET_PATH* effSp = sheetPath.empty() ? &GetCurrentSheet() : &sheetPath;

                if( auto* pin = dynamic_cast<SCH_PIN*>( aIt ) )
                {
                    std::string ref;
                    if( auto* sym = dynamic_cast<SCH_SYMBOL*>( pin->GetParent() ) )
                        ref = sym->GetRef( effSp, false ).ToUTF8().data();
                    const std::string pinNum  = pin->GetNumber().ToUTF8().data();
                    const std::string pinName = pin->GetName().ToUTF8().data();
                    std::string       s       = ref;
                    if( !pinNum.empty() )
                        s += ( s.empty() ? "Pin " : " · Pin " ) + pinNum;
                    if( !pinName.empty() && pinName != "~" )
                        s += " (" + pinName + ")";
                    return s;
                }
                if( auto* sym = dynamic_cast<SCH_SYMBOL*>( aIt ) )
                {
                    const std::string ref = sym->GetRef( effSp, false ).ToUTF8().data();
                    const std::string val = sym->GetValue( false, effSp, false ).ToUTF8().data();
                    if( !ref.empty() && !val.empty() && val != ref )
                        return ref + " (" + val + ")";
                    return !ref.empty() ? ref : val;
                }
                if( auto* lbl = dynamic_cast<SCH_LABEL_BASE*>( aIt ) )
                {
                    return UnescapeString( lbl->GetText() ).ToUTF8().data();
                }
                if( auto* ln = dynamic_cast<SCH_LINE*>( aIt ) )
                {
                    if( effSp && ln->Connection( effSp ) && !ln->Connection( effSp )->Name().IsEmpty() )
                        return ln->Connection( effSp )->Name().ToUTF8().data();
                }
                return {};
            };

            const std::string mainLead = describeSchItemLead( mainItem );
            const std::string auxLead  = describeSchItemLead( auxItem );
            if( !mainLead.empty() && !auxLead.empty() && mainLead != auxLead )
                entry.title = "[" + mainLead + " ∩ " + auxLead + "] " + rawRuleTitle;
            else if( !mainLead.empty() )
                entry.title = "[" + mainLead + "] " + rawRuleTitle;
            else
                entry.title = lixteen::workbench::FormatSemanticDiagnosticTitle( rawRuleTitle, entry.detail );

            VECTOR2I pos = marker ? marker->GetPosition() : VECTOR2I( 0, 0 );

            if( !marker && targetUuid != niluuid )
            {
                if( SCH_ITEM* resolved = ( mainItem ? mainItem : m_schematic->ResolveItem( targetUuid, nullptr, true ) ) )
                    pos = resolved->GetFocusPosition();
            }

            wxString sheetLabel = sheetPath.empty() ? wxString( "/" ) : sheetPath.PathHumanReadable();
            wxString locStr = wxString::Format( "%s (%.2f, %.2f mm)", sheetLabel,
                                                schIUScale.IUTomm( pos.x ),
                                                schIUScale.IUTomm( pos.y ) );
            entry.location             = locStr.ToUTF8().data();
            entry.target.document      = lixteen::workbench::DocumentKind::Schematic;
            entry.target.item_uuid     = ( targetUuid != niluuid ) ? targetUuid.AsString().ToStdString() : std::string();
            entry.target.aux_item_uuid = ( auxUuid != niluuid ) ? auxUuid.AsString().ToStdString() : std::string();
            entry.target.sheet_path    = sheetPath.empty() ? std::string() : sheetPath.PathAsString().ToStdString();
            entry.target.layer_id      = -1;
            entry.target.pos_x_iu      = pos.x;
            entry.target.pos_y_iu      = pos.y;

            entries.push_back( std::move( entry ) );
        }

        payload = lixteen::workbench::SerializeEntriesPayload( entries );
        break;
    } while( false );
}
