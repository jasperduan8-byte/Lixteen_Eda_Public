/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2019-2023 CERN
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

#include "sch_sheet_path.h"
#include <limits>
#include <memory>
#include <set>
#include <unordered_set>

#include <kiplatform/ui.h>
#include <optional>
#include <project_sch.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <netclass.h>
#include <tools/sch_drawing_tools.h>
#include <tools/sch_lixteen_inline_bars.h>
#include <lixteen_parts_picker.h>
#include <tools/sch_lixteen_pro_ui.h>
#include <lixteen/library/parts_database.h>
#include <tools/sch_line_wire_bus_tool.h>
#include <tools/sch_selection_tool.h>
#include <tools/ee_grid_helper.h>
#include <tools/rule_area_create_helper.h>
#include <gal/graphics_abstraction_layer.h>
#include <sch_actions.h>
#include <sch_tool_utils.h>
#include <sch_edit_frame.h>
#include <widgets/wx_infobar.h>
#include <pgm_base.h>
#include <design_block.h>
#include <widgets/sch_design_block_pane.h>
#include <eeschema_id.h>
#include <confirm.h>
#include <view/view_controls.h>
#include <view/view.h>
#include <lib_symbol.h>
#include <sch_pin.h>
#include <sch_shape.h>
#include <sch_symbol.h>
#include <sch_no_connect.h>
#include <sch_group.h>
#include <sch_line.h>
#include <sch_junction.h>
#include <sch_bus_entry.h>
#include <sch_table.h>
#include <sch_tablecell.h>
#include <sch_sheet.h>
#include <sch_sheet_pin.h>
#include <sch_label.h>
#include <sch_bitmap.h>
#include <schematic.h>
#include <sch_commit.h>
#include <scoped_set_reset.h>
#include <wx/utils.h>
#include <libraries/legacy_symbol_library.h>
#include <eeschema_settings.h>
#include <dialogs/dialog_label_properties.h>
#include <dialogs/dialog_text_properties.h>
#include <dialogs/dialog_wire_bus_properties.h>
#include <dialogs/dialog_junction_props.h>
#include <dialogs/dialog_table_properties.h>
#include <import_gfx/dialog_import_gfx_sch.h>
#include <sync_sheet_pin/sheet_synchronization_agent.h>
#include <string_utils.h>
#include <wildcards_and_files_ext.h>
#include <wx/filedlg.h>
#include <wx/msgdlg.h>


SCH_DRAWING_TOOLS::SCH_DRAWING_TOOLS() :
        SCH_TOOL_BASE<SCH_EDIT_FRAME>( "eeschema.InteractiveDrawing" ),
        m_lastSheetPinType( LABEL_FLAG_SHAPE::L_INPUT ),
        m_lastGlobalLabelShape( LABEL_FLAG_SHAPE::L_INPUT ),
        m_lastNetClassFlagShape( LABEL_FLAG_SHAPE::F_ROUND ),
        m_lastTextOrientation( SPIN_STYLE::RIGHT ),
        m_lastTextBold( false ),
        m_lastTextItalic( false ),
        m_lastTextAngle( ANGLE_0 ),
        m_lastTextboxAngle( ANGLE_0 ),
        m_lastTextHJustify( GR_TEXT_H_ALIGN_LEFT ),
        m_lastTextVJustify( GR_TEXT_V_ALIGN_BOTTOM ),
        m_lastTextboxHJustify( GR_TEXT_H_ALIGN_LEFT ),
        m_lastTextboxVJustify( GR_TEXT_V_ALIGN_TOP ),
        m_lastFillStyle( FILL_T::NO_FILL ),
        m_lastTextboxFillStyle( FILL_T::NO_FILL ),
        m_lastFillColor( COLOR4D::UNSPECIFIED ),
        m_lastTextboxFillColor( COLOR4D::UNSPECIFIED ),
        m_lastStroke( 0, LINE_STYLE::DEFAULT, COLOR4D::UNSPECIFIED ),
        m_lastTextboxStroke( 0, LINE_STYLE::DEFAULT, COLOR4D::UNSPECIFIED ),
        m_mruPath( wxEmptyString ),
        m_lastAutoLabelRotateOnPlacement( false ),
        m_drawingRuleArea( false ),
        m_inDrawingTool( false )
{
}


bool SCH_DRAWING_TOOLS::Init()
{
    SCH_TOOL_BASE::Init();

    auto belowRootSheetCondition =
            [this]( const SELECTION& aSel )
            {
                return m_frame->GetCurrentSheet().Last() != &m_frame->Schematic().Root();
            };

    auto inDrawingRuleArea =
            [this]( const SELECTION& aSel )
            {
                return m_drawingRuleArea;
            };

    CONDITIONAL_MENU& ctxMenu = m_menu->GetMenu();
    ctxMenu.AddItem( SCH_ACTIONS::leaveSheet,      belowRootSheetCondition, 150 );
    ctxMenu.AddItem( SCH_ACTIONS::closeOutline,    inDrawingRuleArea,       200 );
    ctxMenu.AddItem( SCH_ACTIONS::deleteLastPoint, inDrawingRuleArea,       200 );

    return true;
}


// Preserve an explicit native-library action for the fallback inside the catalog.
static TOOL_ACTION placeNativeSymbol( TOOL_ACTION_ARGS()
        .Name( "eeschema.InteractiveDrawing.placeNativeSymbol" )
        .Scope( AS_GLOBAL )
        .FriendlyName( "Place Symbol from Native Library" )
        .Flags( AF_ACTIVATE )
        .Parameter<SCH_ACTIONS::PLACE_SYMBOL_PARAMS>( {} ) );


int SCH_DRAWING_TOOLS::PlaceSymbol( const TOOL_EVENT& aEvent )
{
    const SCH_ACTIONS::PLACE_SYMBOL_PARAMS& toolParams = aEvent.Parameter<SCH_ACTIONS::PLACE_SYMBOL_PARAMS>();

    SCH_SYMBOL* symbol = toolParams.m_Symbol;

    if( !symbol && aEvent.IsAction( &SCH_ACTIONS::placeSymbol )
        && LixteenInvokePartsPicker( m_frame ) )
        return 0;

    // If we get a parameterised symbol, place either that single unit or step through all units (A->B->C->D)
    // and then exit cleanly rather than popping up KiCad's native symbol chooser afterwards.
    const bool exitAfterUnits = ( symbol != nullptr ) && toolParams.m_PlaceAllUnits
                                && ( symbol->GetUnitCount() > 1 );
    bool placeOneOnly = ( symbol != nullptr ) && !exitAfterUnits;

    SYMBOL_LIBRARY_FILTER       filter;
    std::vector<PICKED_SYMBOL>* historyList = nullptr;
    bool                        ignorePrimePosition = false;
    COMMON_SETTINGS*            common_settings = Pgm().GetCommonSettings();
    SCHEMATIC_SETTINGS&         schSettings = m_frame->Schematic().Settings();
    SCH_SCREEN*                 screen = m_frame->GetScreen();
    bool                        keepSymbol = false;
    bool                        placeAllUnits = exitAfterUnits;

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    KIGFX::VIEW_CONTROLS* controls = getViewControls();
    EE_GRID_HELPER        grid( m_toolMgr );
    VECTOR2I              cursorPos;

    // First we need to get all instances of this sheet so we can annotate whatever symbols we place on all copies
    SCH_SHEET_LIST hierarchy = m_frame->Schematic().Hierarchy();
    SCH_SHEET_LIST newInstances = hierarchy.FindAllSheetsForScreen( m_frame->GetCurrentSheet().LastScreen() );
    newInstances.SortByPageNumbers();

    // Get a list of all references in the schematic to avoid duplicates wherever they're placed
    SCH_REFERENCE_LIST existingRefs;
    hierarchy.GetSymbols( existingRefs, SYMBOL_FILTER_ALL );
    existingRefs.SortByReferenceOnly();

    if( aEvent.IsAction( &SCH_ACTIONS::placeSymbol ) || aEvent.IsAction( &placeNativeSymbol ) )
    {
        historyList = &m_symbolHistoryList;
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePower )
             || aEvent.IsAction( &SCH_ACTIONS::placePowerLibrary ) )
    {
        historyList = &m_powerHistoryList;
        filter.FilterPowerSymbols( true );
    }
    else
    {
        wxFAIL_MSG( "PlaceSymbol(): unexpected request" );
    }

    m_frame->PushTool( aEvent );

    auto addSymbol =
            [this]( SCH_SYMBOL* aSymbol )
            {
                m_toolMgr->RunAction( ACTIONS::selectionClear );
                m_selectionTool->AddItemToSel( aSymbol );

                aSymbol->SetFlags( IS_NEW | IS_MOVING );

                m_view->ClearPreview();
                m_view->AddToPreview( aSymbol, false );   // Add, but not give ownership

                // Set IS_MOVING again, as AddItemToCommitAndScreen() will have cleared it.
                aSymbol->SetFlags( IS_MOVING );
                m_toolMgr->PostAction( ACTIONS::refreshPreview );
            };

    auto setCursor =
            [&]()
            {
                m_frame->GetCanvas()->SetCurrentCursor( symbol ? KICURSOR::MOVING : KICURSOR::COMPONENT );
            };

    lixteen::sch_ui::DeferredDestroyFramePtr<lixteen::sch_ui::FloatingSymbolPlaceBar> symBar;
    lixteen::sch_ui::FloatingBarAliveGuard                                            symBarGuard;

    auto dispatchFloatingEvent =
            [this, alive = symBarGuard.flag]( const TOOL_EVENT& aToolEvt )
            {
                if( !m_frame || !m_toolMgr )
                    return;
                m_frame->CallAfter( [tm = m_toolMgr, alive, aToolEvt]()
                {
                    if( *alive && tm )
                        tm->ProcessEvent( aToolEvt );
                } );
            };

    auto ensureSymbolBar =
            [&]()
            {
                if( !symbol || symbol->IsPower() )
                {
                    if( symBar )
                        symBar->Hide();
                    return;
                }

                if( !symBar )
                {
                    auto reconcileFloatingSymbolSku = [&]( SCH_SYMBOL* aSym )
                    {
                        if( !aSym || aSym->IsPower() )
                            return;
                        auto toUtf8 = []( const wxString& s ) -> std::string
                        {
                            const wxScopedCharBuffer u = s.ToUTF8();
                            return u ? std::string( u.data(), u.length() ) : std::string();
                        };
                        auto normKey = []( const std::string& s ) -> std::string
                        {
                            std::string o;
                            for( unsigned char ch : s )
                            {
                                if( ch == ' ' || ch == '_' || ch == '-' || ch == '#' )
                                    continue;
                                o.push_back( static_cast<char>( std::tolower( ch ) ) );
                            }
                            return o;
                        };
                        lixteen::library::PartsDatabase::SkuReconcileInput in;
                        in.ref_prefix = toUtf8( aSym->GetRef( &m_frame->GetCurrentSheet(), false ) );
                        if( in.ref_prefix.empty() )
                            in.ref_prefix = toUtf8( aSym->GetLibId().Format() );
                        if( const SCH_FIELD* vf = aSym->GetField( FIELD_T::VALUE ) )
                            in.new_value = toUtf8( vf->GetText() );
                        if( const SCH_FIELD* ff = aSym->GetField( FIELD_T::FOOTPRINT ) )
                            in.new_footprint = toUtf8( ff->GetText() );

                        std::optional<std::size_t> lcscIdx;
                        std::optional<std::size_t> mpnIdx;
                        std::optional<std::size_t> mfrIdx;
                        std::optional<std::size_t> specsIdx;
                        std::optional<std::size_t> partIdIdx;
                        auto& fieldsVec = aSym->GetFields();
                        for( std::size_t fi = 0; fi < fieldsVec.size(); ++fi )
                        {
                            SCH_FIELD& fld = fieldsVec[fi];
                            if( fld.GetId() != FIELD_T::USER )
                                continue;
                            const std::string k = normKey( toUtf8( fld.GetName() ) );
                            const std::string v = toUtf8( fld.GetText() );
                            if( k == "lcsc" || k == "lcscpart" || k == "jlc" || k == "jlcpart" || k == "立创编号" )
                            {
                                if( !lcscIdx ) lcscIdx = fi;
                                if( in.current_lcsc.empty() ) in.current_lcsc = v;
                            }
                            else if( k == "mpn" || k == "manufacturerpartnumber" || k == "厂家料号" || k == "料号" )
                            {
                                if( !mpnIdx ) mpnIdx = fi;
                                if( in.current_mpn.empty() ) in.current_mpn = v;
                            }
                            else if( k == "manufacturer" || k == "mfr" || k == "brand" || k == "制造商" )
                            {
                                if( !mfrIdx ) mfrIdx = fi;
                            }
                            else if( k == "specs" || k == "specification" || k == "规格" )
                            {
                                if( !specsIdx ) specsIdx = fi;
                            }
                            else if( k == "partid" || k == "lixteenpartid" )
                            {
                                if( !partIdIdx ) partIdIdx = fi;
                            }
                            else if( k == "voltage" || k == "ratedvoltage" || k == "耐压" || k == "额定电压" )
                            {
                                if( in.current_voltage.empty() ) in.current_voltage = v;
                            }
                            else if( k == "tolerance" || k == "dielectric" || k == "精度" || k == "材质" )
                            {
                                if( in.current_tolerance.empty() ) in.current_tolerance = v;
                            }
                        }

                        const auto rec = lixteen::library::PartsDatabase::ActiveOrBuiltinInstance()
                                             .ReconcileComponentSkuOnParamChange( in );
                        if( rec.action == lixteen::library::PartsDatabase::SkuReconcileAction::AutoUpdatedSku )
                        {
                            auto upsert = [&]( std::optional<std::size_t> existingIdx,
                                               const char*                name,
                                               const std::string&         val )
                            {
                                if( existingIdx )
                                    aSym->GetFields()[*existingIdx].SetText( wxString::FromUTF8( val ) );
                                else if( !val.empty() )
                                {
                                    SCH_FIELD nf( aSym, FIELD_T::USER, wxString::FromUTF8( name ) );
                                    nf.SetText( wxString::FromUTF8( val ) );
                                    nf.SetVisible( false );
                                    aSym->AddField( nf );
                                }
                            };
                            upsert( lcscIdx, "LCSC", rec.lcsc );
                            upsert( mpnIdx, "MPN", rec.mpn );
                            upsert( mfrIdx, "Manufacturer", rec.manufacturer );
                            upsert( specsIdx, "Specs", rec.specs );
                            upsert( partIdIdx, "PartID", rec.part_id );
                        }
                        else if( rec.action == lixteen::library::PartsDatabase::SkuReconcileAction::ClearStaleSku )
                        {
                            auto& curFields = aSym->GetFields();
                            if( lcscIdx )   curFields[*lcscIdx].SetText( wxEmptyString );
                            if( mpnIdx )    curFields[*mpnIdx].SetText( wxEmptyString );
                            if( mfrIdx )    curFields[*mfrIdx].SetText( wxEmptyString );
                            if( specsIdx )  curFields[*specsIdx].SetText( wxEmptyString );
                            if( partIdIdx ) curFields[*partIdIdx].SetText( wxEmptyString );
                        }
                    };

                    lixteen::sch_ui::FloatingSymbolPlaceBar::Callbacks cb;
                    cb.onRefChanged = [&]( const wxString& aNewRef )
                    {
                        if( symbol && !aNewRef.IsEmpty() )
                        {
                            symbol->SetRef( &m_frame->GetCurrentSheet(), aNewRef );
                            m_toolMgr->PostAction( ACTIONS::refreshPreview );
                        }
                    };
                    cb.onValueChanged = [&, reconcileFloatingSymbolSku]( const wxString& aNewVal )
                    {
                        if( symbol && symbol->GetField( FIELD_T::VALUE ) )
                        {
                            symbol->GetField( FIELD_T::VALUE )->SetText( aNewVal );
                            reconcileFloatingSymbolSku( symbol );
                            m_toolMgr->PostAction( ACTIONS::refreshPreview );
                        }
                    };
                    cb.onFootprintChanged = [&, reconcileFloatingSymbolSku]( const wxString& aNewFp )
                    {
                        if( symbol && symbol->GetField( FIELD_T::FOOTPRINT ) )
                        {
                            symbol->GetField( FIELD_T::FOOTPRINT )->SetText( aNewFp );
                            reconcileFloatingSymbolSku( symbol );
                            m_toolMgr->PostAction( ACTIONS::refreshPreview );
                        }
                    };
                    cb.onUnitChanged = [&]( int aNewUnit )
                    {
                        if( symbol && aNewUnit >= 1 && aNewUnit <= symbol->GetUnitCount() )
                        {
                            m_frame->SelectUnit( symbol, aNewUnit );
                            m_toolMgr->PostAction( ACTIONS::refreshPreview );
                        }
                    };
                    cb.onRotate = [dispatchFloatingEvent]()
                    {
                        dispatchFloatingEvent( SCH_ACTIONS::rotateCCW.MakeEvent() );
                    };
                    cb.onMirrorX = [dispatchFloatingEvent]()
                    {
                        dispatchFloatingEvent( SCH_ACTIONS::mirrorH.MakeEvent() );
                    };
                    cb.onOpenFullProps = [dispatchFloatingEvent]()
                    {
                        dispatchFloatingEvent( SCH_ACTIONS::properties.MakeEvent() );
                    };
                    cb.onCancel = [&]()
                    {
                        if( symBar )
                            symBar->Hide();
                        dispatchFloatingEvent( TOOL_EVENT( TC_COMMAND, TA_CANCEL_TOOL, WXK_ESCAPE ) );
                    };
                    symBar.reset( new lixteen::sch_ui::FloatingSymbolPlaceBar( m_frame, std::move( cb ) ) );
                }

                symBar->SyncFromSymbol( symbol, &m_frame->GetCurrentSheet() );
                symBar->ShowWithoutStealingFocus();
            };

    auto cleanup =
            [&]()
            {
                if( symBar )
                    symBar->Hide();
                m_toolMgr->RunAction( ACTIONS::selectionClear );
                m_view->ClearPreview();
                delete symbol;
                symbol = nullptr;

                existingRefs.Clear();
                hierarchy.GetSymbols( existingRefs, SYMBOL_FILTER_ALL );
                existingRefs.SortByReferenceOnly();
            };

    auto annotate =
            [&]()
            {
                EESCHEMA_SETTINGS* cfg = m_frame->eeconfig();

                // Then we need to annotate all instances by sheet
                for( SCH_SHEET_PATH& instance : newInstances )
                {
                    SCH_REFERENCE newReference( symbol, instance );
                    SCH_REFERENCE_LIST refs;
                    refs.AddItem( newReference );
                    refs.SetRefDesTracker( schSettings.m_refDesTracker );

                    if( cfg->m_AnnotatePanel.automatic || newReference.AlwaysAnnotate() )
                    {
                        refs.ReannotateByOptions( (ANNOTATE_ORDER_T) schSettings.m_AnnotateSortOrder,
                                                  (ANNOTATE_ALGO_T) schSettings.m_AnnotateMethod,
                                                  schSettings.m_AnnotateStartNum, existingRefs, false,
                                                  &hierarchy );

                        refs.UpdateAnnotation();

                        // Update existing refs for next iteration
                        for( size_t i = 0; i < refs.GetCount(); i++ )
                            existingRefs.AddItem( refs[i] );
                    }
                }

                m_frame->GetCurrentSheet().UpdateAllScreenReferences();
            };

    Activate();

    // Must be done after Activate() so that it gets set into the correct context
    getViewControls()->ShowCursor( true );

    // Set initial cursor
    setCursor();

    // Prime the pump
    if( symbol )
    {
        addSymbol( symbol );

        if( toolParams.m_Reannotate )
            annotate();

        ensureSymbolBar();
        getViewControls()->WarpMouseCursor( getViewControls()->GetMousePosition( false ) );
    }
    else if( aEvent.HasPosition() )
    {
        m_toolMgr->PrimeTool( aEvent.Position() );
    }
    else if( !aEvent.IsReactivate() )
    {
        // Clicking Place Symbol / Place Power toolbar button opens the symbol/power picker
        // immediately (AD / EasyEDA workflow) without requiring an extra dummy canvas click.
        m_toolMgr->PrimeTool( { 0, 0 } );
        ignorePrimePosition = true;
    }

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_CONNECTABLE );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );
        controls->ForceCursorPosition( true, cursorPos );

        // The tool hotkey is interpreted as a click when drawing
        bool isSyntheticClick = symbol && evt->IsActivate() && evt->HasPosition() && evt->Matches( aEvent );

        if( evt->IsCancelInteractive() || ( symbol && evt->IsAction( &ACTIONS::undo ) ) )
        {
            m_frame->GetInfoBar()->Dismiss();

            if( symbol )
                cleanup();

            // AD-style single-press ESC cleanly drops the floating symbol and returns to Select mode.
            m_frame->PopTool( aEvent );
            break;
        }
        else if( ( evt->IsAction( &SCH_ACTIONS::nextNetItem )
                   || ( evt->IsKeyPressed() && evt->KeyCode() == WXK_TAB ) )
                 && symbol )
        {
            // Zero-modal Tab during symbol placement focuses the inline Ref/Value/Footprint bar!
            if( !symbol->IsPower() )
            {
                ensureSymbolBar();
                if( symBar )
                    symBar->FocusValueInput();
            }
            else
            {
                m_toolMgr->PostAction( SCH_ACTIONS::properties );
            }
            continue;
        }
        else if( evt->IsActivate() && !isSyntheticClick )
        {
            if( symbol && evt->IsMoveTool() )
            {
                // we're already moving our own item; ignore the move tool
                evt->SetPassEvent( false );
                continue;
            }

            if( symbol )
            {
                // Switching to another tool (e.g. Wire / Net Label) cancels floating symbol cleanly.
                cleanup();
                m_frame->PopTool( aEvent );
                evt->SetPassEvent( true );
                break;
            }

            if( evt->IsMoveTool() )
            {
                // leave ourselves on the stack so we come back after the move
                break;
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                || isSyntheticClick
                || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick ) )
        {
            if( !symbol )
            {
                m_toolMgr->RunAction( ACTIONS::selectionClear );

                SYMBOL_LIBRARY_ADAPTER* libs = PROJECT_SCH::SymbolLibAdapter( &m_frame->Prj() );
                LEGACY_SYMBOL_LIB*       cache = PROJECT_SCH::LegacySchLibs( &m_frame->Prj() )->GetCacheLibrary();

                std::set<UTF8>             unique_libid;
                std::vector<PICKED_SYMBOL> alreadyPlaced;

                for( SCH_SHEET_PATH& sheet : hierarchy )
                {
                    for( SCH_ITEM* item : sheet.LastScreen()->Items().OfType( SCH_SYMBOL_T ) )
                    {
                        SCH_SYMBOL* s = static_cast<SCH_SYMBOL*>( item );

                        if( !unique_libid.insert( s->GetLibId().Format() ).second )
                            continue;

                        LIB_SYMBOL* libSymbol = SchGetLibSymbol( s->GetLibId(), libs, cache );

                        if( libSymbol )
                        {
                            if( libSymbol->IsPower() != filter.GetFilterPowerSymbols() )
                                continue;

                            PICKED_SYMBOL pickedSymbol;
                            pickedSymbol.LibId = libSymbol->GetLibId();
                            alreadyPlaced.push_back( pickedSymbol );
                        }
                    }
                }

                // Pick the symbol to be placed
                bool footprintPreviews = m_frame->eeconfig()->m_Appearance.footprint_preview;
                PICKED_SYMBOL sel = m_frame->PickSymbolFromLibrary( &filter, *historyList, alreadyPlaced,
                                                                    footprintPreviews );

                keepSymbol = sel.KeepSymbol;
                placeAllUnits = sel.PlaceAllUnits;

                LIB_SYMBOL* libSymbol = sel.LibId.IsValid() ? m_frame->GetLibSymbol( sel.LibId ) : nullptr;

                if( !libSymbol )
                    continue;

                // If we started with a hotkey which has a position then warp back to that.
                // Otherwise update to the current mouse position pinned inside the autoscroll
                // boundaries.
                if( evt->IsPrime() && !ignorePrimePosition )
                {
                    cursorPos = grid.Align( evt->Position(), GRID_HELPER_GRIDS::GRID_CONNECTABLE );
                    getViewControls()->WarpMouseCursor( cursorPos, true );
                }
                else
                {
                    getViewControls()->PinCursorInsideNonAutoscrollArea( true );
                    cursorPos = grid.Align( getViewControls()->GetMousePosition(),
                                            GRID_HELPER_GRIDS::GRID_CONNECTABLE );
                }

                EESCHEMA_SETTINGS*    cfg = m_frame->eeconfig();

                // Only convert between power symbol types. Regular (non-power) symbols must
                // never be promoted to power symbols just because the default is set to
                // Global or Local. The preference's Default option means "follow the symbol
                // definition" and any conversion only applies to symbols that are already
                // power symbols.
                if( libSymbol->IsPower()
                    && !libSymbol->IsLocalPower()
                    && cfg->m_Drawing.new_power_symbols == POWER_SYMBOLS::LOCAL )
                {
                    libSymbol->SetLocalPower();
                    wxString keywords = libSymbol->GetKeyWords();

                    // Adjust the KiCad library default fields to match the new power symbol type
                    if( keywords.Contains( wxT( "global power" ) ) )
                    {
                        keywords.Replace( wxT( "global power" ), wxT( "local power" ) );
                        libSymbol->SetKeyWords( keywords );
                    }

                    wxString desc = libSymbol->GetDescription();

                    if( desc.Contains( wxT( "global label" ) ) )
                    {
                        desc.Replace( wxT( "global label" ), wxT( "local label" ) );
                        libSymbol->SetDescription( desc );
                    }
                }
                else if( libSymbol->IsPower()
                         && !libSymbol->IsGlobalPower()
                         && cfg->m_Drawing.new_power_symbols == POWER_SYMBOLS::GLOBAL )
                {
                    // We do not currently have local power symbols in the KiCad library, so
                    // don't update any fields
                    libSymbol->SetGlobalPower();
                }

                symbol = new SCH_SYMBOL( *libSymbol, &m_frame->GetCurrentSheet(), sel, cursorPos,
                                         &m_frame->Schematic() );
                addSymbol( symbol );
                annotate();

                // Update the list of references for the next symbol placement.
                SCH_REFERENCE placedSymbolReference( symbol, m_frame->GetCurrentSheet() );
                existingRefs.AddItem( placedSymbolReference );
                existingRefs.SortByReferenceOnly();

                if( m_frame->eeconfig()->m_AutoplaceFields.enable )
                {
                    // Not placed yet, so pass a nullptr screen reference
                    symbol->AutoplaceFields( nullptr, AUTOPLACE_AUTO );
                }

                // Update cursor now that we have a symbol
                ensureSymbolBar();
                setCursor();
            }
            else
            {
                // Apply exact 2-pin wire-axis magnetic snap on final drop so clicking near a wire cuts cleanly
                if( !symbol->IsPower() && !evt->Modifier( MD_SHIFT ) && getView()->GetGAL()->GetGridSnapping() )
                {
                    symbol->SetPosition( cursorPos );
                    const std::vector<VECTOR2I> pts = symbol->GetConnectionPoints();
                    if( pts.size() == 2 && pts[0] != pts[1] )
                    {
                        const int snapRangeIU = schIUScale.MilsToIU( 75 );
                        const VECTOR2D gs = grid.GetGridSize( GRID_HELPER_GRIDS::GRID_CONNECTABLE );
                        const int64_t gridStepIU = std::max<int64_t>( 1, KiROUND( std::min( gs.x, gs.y ) ) );
                        std::vector<lixteen::cad::SchWireSegInput> wireInputs;
                        std::unordered_map<uint64_t, SCH_LINE*>    wireMap;
                        std::vector<lixteen::cad::SchPointI>       forbiddenNodes;
                        const SCH_SHEET_PATH sp = m_frame->GetCurrentSheet();
                        lixteen::sch_pro::CollectNearbyWiresAndNodesForTwoPin(
                                screen, &sp, pts[0], pts[1], snapRangeIU, symbol,
                                wireInputs, wireMap, forbiddenNodes );
                        const auto snapRes = lixteen::cad::ComputeTwoPinWireAxisSnap(
                                { pts[0].x, pts[0].y }, { pts[1].x, pts[1].y },
                                wireInputs, snapRangeIU, gridStepIU, forbiddenNodes );
                        if( snapRes.snapped )
                        {
                            symbol->Move( VECTOR2I( static_cast<int>( snapRes.delta.x ),
                                                    static_cast<int>( snapRes.delta.y ) ) );
                        }
                    }
                }

                m_view->ClearPreview();
                m_frame->AddToScreen( symbol, screen );

                if( m_frame->eeconfig()->m_AutoplaceFields.enable )
                    symbol->AutoplaceFields( screen, AUTOPLACE_AUTO );

                m_frame->SaveCopyForRepeatItem( symbol );

                SCH_COMMIT commit( m_toolMgr );
                commit.Added( symbol, screen );

                SCH_LINE_WIRE_BUS_TOOL* lwbTool = m_toolMgr->GetTool<SCH_LINE_WIRE_BUS_TOOL>();
                lwbTool->TrimOverLappingWires( &commit, &m_selectionTool->GetSelection() );
                lwbTool->AddJunctionsIfNeeded( &commit, &m_selectionTool->GetSelection() );

                commit.Push( _( "Place Symbol" ) );

                if( placeOneOnly )
                {
                    m_frame->PopTool( aEvent );
                    break;
                }

                SCH_SYMBOL* nextSymbol = nullptr;

                if( keepSymbol || placeAllUnits )
                {
                    SCH_REFERENCE currentReference( symbol, m_frame->GetCurrentSheet() );
                    SCHEMATIC& schematic = m_frame->Schematic();

                    if( placeAllUnits )
                    {
                        // For unannotated references all U?-prefix symbols share the same ref
                        // string regardless of the library symbol they originate from. Only
                        // consider units already used by THIS library symbol when stepping
                        // through units, so different multi-unit parts that share a reference
                        // prefix do not collide pre-annotation.
                        const wxString currentRefStr = currentReference.GetRef();
                        const bool     isUnannotated = !currentRefStr.IsEmpty()
                                                       && currentRefStr.Last() == '?';
                        const LIB_ID   symLibId = symbol->GetLibId();

                        auto unitOccupied =
                                [&]( int aUnit ) -> bool
                                {
                                    if( !isUnannotated )
                                    {
                                        SCH_REFERENCE candidate = currentReference;
                                        candidate.SetUnit( aUnit );
                                        return schematic.Contains( candidate );
                                    }

                                    return IsUnannotatedUnitOccupied( existingRefs, currentRefStr,
                                                                      symLibId, aUnit );
                                };

                        while( currentReference.GetUnit() <= symbol->GetUnitCount()
                               && unitOccupied( currentReference.GetUnit() ) )
                        {
                            currentReference.SetUnit( currentReference.GetUnit() + 1 );
                        }

                        if( currentReference.GetUnit() > symbol->GetUnitCount() )
                        {
                            currentReference.SetUnit( 1 );
                        }
                    }

                    // We are either stepping to the next unit or next symbol
                    if( keepSymbol || currentReference.GetUnit() > 1 )
                    {
                        nextSymbol = static_cast<SCH_SYMBOL*>( symbol->Duplicate( IGNORE_PARENT_GROUP ) );
                        nextSymbol->SetUnit( currentReference.GetUnit() );
                        nextSymbol->SetUnitSelection( currentReference.GetUnit() );

                        addSymbol( nextSymbol );
                        symbol = nextSymbol;

                        if( currentReference.GetUnit() == 1 )
                            annotate();

                        // Update the list of references for the next symbol placement.
                        SCH_REFERENCE placedSymbolReference( symbol, m_frame->GetCurrentSheet() );
                        existingRefs.AddItem( placedSymbolReference );
                        existingRefs.SortByReferenceOnly();
                    }
                }

                symbol = nextSymbol;
                ensureSymbolBar();

                if( exitAfterUnits && !symbol )
                {
                    m_frame->PopTool( aEvent );
                    break;
                }
            }
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            if( evt->Modifier( MD_SHIFT ) )
            {
                // Shift+Right-Click opens KiCad context menu on demand (e.g. Select Unit / Body Style)
                if( !symbol )
                    m_toolMgr->VetoContextMenuMouseWarp();

                m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
            }
            else
            {
                // AD-style Right-Click cleanly cancels floating symbol and exits to Select cursor
                if( symbol )
                    cleanup();
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->Category() == TC_COMMAND && evt->Action() == TA_CHOICE_MENU_CHOICE )
        {
            if( *evt->GetCommandId() >= ID_POPUP_SCH_SELECT_UNIT
                && *evt->GetCommandId() <= ID_POPUP_SCH_SELECT_UNIT_END )
            {
                int unit = *evt->GetCommandId() - ID_POPUP_SCH_SELECT_UNIT;

                if( symbol )
                {
                    m_frame->SelectUnit( symbol, unit );
                    m_toolMgr->PostAction( ACTIONS::refreshPreview );
                }
            }
            else if( *evt->GetCommandId() >= ID_POPUP_SCH_SELECT_BODY_STYLE
                     && *evt->GetCommandId() <= ID_POPUP_SCH_SELECT_BODY_STYLE_END )
            {
                int bodyStyle = ( *evt->GetCommandId() - ID_POPUP_SCH_SELECT_BODY_STYLE ) + 1;

                if( symbol && symbol->GetBodyStyle() != bodyStyle )
                {
                    m_frame->SelectBodyStyle( symbol, bodyStyle );
                    m_toolMgr->PostAction( ACTIONS::refreshPreview );
                }
            }
        }
        else if( evt->IsAction( &ACTIONS::duplicate )
                 || evt->IsAction( &SCH_ACTIONS::repeatDrawItem )
                 || evt->IsAction( &ACTIONS::paste ) )
        {
            if( symbol )
            {
                wxBell();
                continue;
            }

            // Exit.  The duplicate/repeat/paste will run in its own loop.
            m_frame->PopTool( aEvent );
            evt->SetPassEvent();
            break;
        }
        else if( symbol && ( evt->IsAction( &ACTIONS::refreshPreview ) || evt->IsMotion() ) )
        {
            symbol->SetPosition( cursorPos );

            bool     twoPinCutReady = false;
            VECTOR2I cutA;
            VECTOR2I cutB;
            if( !symbol->IsPower() && !evt->Modifier( MD_SHIFT ) && getView()->GetGAL()->GetGridSnapping() )
            {
                const std::vector<VECTOR2I> pts = symbol->GetConnectionPoints();
                if( pts.size() == 2 && pts[0] != pts[1] )
                {
                    const int snapRangeIU = schIUScale.MilsToIU( 75 );
                    const VECTOR2D gs = grid.GetGridSize( GRID_HELPER_GRIDS::GRID_CONNECTABLE );
                    const int64_t gridStepIU = std::max<int64_t>( 1, KiROUND( std::min( gs.x, gs.y ) ) );
                    std::vector<lixteen::cad::SchWireSegInput> wireInputs;
                    std::unordered_map<uint64_t, SCH_LINE*>    wireMap;
                    std::vector<lixteen::cad::SchPointI>       forbiddenNodes;
                    const SCH_SHEET_PATH sp = m_frame->GetCurrentSheet();
                    lixteen::sch_pro::CollectNearbyWiresAndNodesForTwoPin(
                            screen, &sp, pts[0], pts[1], snapRangeIU, symbol,
                            wireInputs, wireMap, forbiddenNodes );
                    const auto snapRes = lixteen::cad::ComputeTwoPinWireAxisSnap(
                            { pts[0].x, pts[0].y }, { pts[1].x, pts[1].y },
                            wireInputs, snapRangeIU, gridStepIU, forbiddenNodes );
                    if( snapRes.snapped )
                    {
                        symbol->Move( VECTOR2I( static_cast<int>( snapRes.delta.x ),
                                                static_cast<int>( snapRes.delta.y ) ) );
                        twoPinCutReady = true;
                        cutA = VECTOR2I( static_cast<int>( snapRes.snapped_pin_a.x ),
                                         static_cast<int>( snapRes.snapped_pin_a.y ) );
                        cutB = VECTOR2I( static_cast<int>( snapRes.snapped_pin_b.x ),
                                         static_cast<int>( snapRes.snapped_pin_b.y ) );
                    }
                }
            }

            m_view->ClearPreview();
            m_view->AddToPreview( symbol, false );   // Add, but not give ownership
            if( twoPinCutReady )
            {
                lixteen::sch_pro::AddTwoPinAutoCutPreview( m_view, cutA, cutB );
                m_frame->SetStatusText(
                        wxString::FromUTF8( "✂ 已吸附导线 · 单击立即自动切入导线串联（Tab 改值 · Space 旋转）" ) );
            }
            m_frame->SetMsgPanel( symbol );
        }
        else if( symbol && evt->IsAction( &ACTIONS::doDelete ) )
        {
            cleanup();
        }
        else if( symbol && (   evt->IsAction( &ACTIONS::redo )
                            || evt->IsAction( &SCH_ACTIONS::editWithLibEdit )
                            || evt->IsAction( &SCH_ACTIONS::changeSymbol ) ) )
        {
            wxBell();
        }
        else if( symbol
                 && ( evt->IsAction( &SCH_ACTIONS::properties ) || evt->IsAction( &SCH_ACTIONS::editReference )
                      || evt->IsAction( &SCH_ACTIONS::editValue ) || evt->IsAction( &SCH_ACTIONS::editFootprint )
                      || evt->IsAction( &SCH_ACTIONS::autoplaceFields ) || evt->IsAction( &SCH_ACTIONS::cycleBodyStyle )
                      || evt->IsAction( &SCH_ACTIONS::setExcludeFromBOM )
                      || evt->IsAction( &SCH_ACTIONS::setExcludeFromBoard )
                      || evt->IsAction( &SCH_ACTIONS::setExcludeFromSim )
                      || evt->IsAction( &SCH_ACTIONS::setExcludeFromPosFiles ) || evt->IsAction( &SCH_ACTIONS::setDNP )
                      || evt->IsAction( &SCH_ACTIONS::rotateCW ) || evt->IsAction( &SCH_ACTIONS::rotateCCW )
                      || evt->IsAction( &SCH_ACTIONS::mirrorV ) || evt->IsAction( &SCH_ACTIONS::mirrorH ) ) )
        {
            m_toolMgr->PostAction( ACTIONS::refreshPreview );
            evt->SetPassEvent();
        }
        else
        {
            evt->SetPassEvent();
        }

        // Enable autopanning and cursor capture only when there is a symbol to be placed
        getViewControls()->SetAutoPan( symbol != nullptr );
        getViewControls()->CaptureCursor( symbol != nullptr );
    }

    getViewControls()->SetAutoPan( false );
    getViewControls()->CaptureCursor( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );

    return 0;
}


int SCH_DRAWING_TOOLS::PlaceDirectPower( const TOOL_EVENT& aEvent )
{
    // If an explicit pre-built SCH_SYMBOL* was supplied (e.g. from quick-parts or AI),
    // reuse PlaceSymbol's direct placement path.
    if( aEvent.IsAction( &SCH_ACTIONS::placePower ) )
    {
        const SCH_ACTIONS::PLACE_SYMBOL_PARAMS& toolParams =
                aEvent.Parameter<SCH_ACTIONS::PLACE_SYMBOL_PARAMS>();
        if( toolParams.m_Symbol != nullptr )
            return PlaceSymbol( aEvent );
    }

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    using PowerBar = lixteen::sch_ui::FloatingPowerPortBar;
    static int      s_lastStyle = PowerBar::STYLE_BAR;
    static wxString s_lastNet   = wxS( "VCC" );

    int      curStyle = s_lastStyle;
    wxString curNet   = s_lastNet;

    if( aEvent.IsAction( &SCH_ACTIONS::placePowerGND ) )
    {
        curStyle = PowerBar::STYLE_GND;
        curNet   = wxS( "GND" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePowerVCC ) )
    {
        curStyle = PowerBar::STYLE_BAR;
        curNet   = wxS( "VCC" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePower3V3 ) )
    {
        curStyle = PowerBar::STYLE_BAR;
        curNet   = wxS( "+3V3" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePower5V ) )
    {
        curStyle = PowerBar::STYLE_BAR;
        curNet   = wxS( "+5V" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePower12V ) )
    {
        curStyle = PowerBar::STYLE_BAR;
        curNet   = wxS( "+12V" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePowerNeg5V ) )
    {
        curStyle = PowerBar::STYLE_BAR;
        curNet   = wxS( "-5V" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePowerArrow ) )
    {
        curStyle = PowerBar::STYLE_ARROW;
        curNet   = wxS( "VCC" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePowerWave ) )
    {
        curStyle = PowerBar::STYLE_WAVE;
        curNet   = wxS( "VCC" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePowerBar ) )
    {
        curStyle = PowerBar::STYLE_BAR;
        curNet   = wxS( "VCC" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePowerCircle ) )
    {
        curStyle = PowerBar::STYLE_CIRCLE;
        curNet   = wxS( "VCC" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePowerSignalGND ) )
    {
        curStyle = PowerBar::STYLE_SIGNAL_GND;
        curNet   = wxS( "SGND" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePowerEarth ) )
    {
        curStyle = PowerBar::STYLE_EARTH;
        curNet   = wxS( "EARTH" );
    }
    else if( aEvent.IsAction( &SCH_ACTIONS::placePowerFlag ) )
    {
        curStyle = PowerBar::STYLE_PWR_FLAG;
        curNet   = wxS( "PWR_FLAG" );
    }

    s_lastStyle = curStyle;
    s_lastNet   = curNet;

    SCHEMATIC_SETTINGS&   schSettings = m_frame->Schematic().Settings();
    SCH_SCREEN*           screen      = m_frame->GetScreen();
    KIGFX::VIEW_CONTROLS* controls    = getViewControls();
    EE_GRID_HELPER        grid( m_toolMgr );

    SCH_SHEET_LIST hierarchy    = m_frame->Schematic().Hierarchy();
    SCH_SHEET_LIST newInstances = hierarchy.FindAllSheetsForScreen( m_frame->GetCurrentSheet().LastScreen() );
    newInstances.SortByPageNumbers();

    SCH_REFERENCE_LIST existingRefs;
    hierarchy.GetSymbols( existingRefs, SYMBOL_FILTER_ALL );
    existingRefs.SortByReferenceOnly();

    auto buildFallbackLibSymbol = []( int aStyle, const wxString& aItemName, const wxString& aNetName )
            -> std::unique_ptr<LIB_SYMBOL>
    {
        auto mm = []( double v ) -> int { return schIUScale.mmToIU( v ); };

        std::unique_ptr<LIB_SYMBOL> lib( new LIB_SYMBOL( aItemName ) );
        lib->SetLibId( LIB_ID( wxS( "LX_SYM_PowerNet" ), aItemName ) );
        lib->SetGlobalPower();
        lib->SetShowPinNumbers( false );
        lib->SetShowPinNames( false );
        lib->SetPinNameOffset( 0 );
        lib->SetExcludedFromBOM( true );
        lib->SetExcludedFromBoard( true );
        lib->SetExcludedFromPosFiles( true );

        const bool isFlag = ( aStyle == PowerBar::STYLE_PWR_FLAG );
        const bool isGnd  = ( aStyle == PowerBar::STYLE_GND || aStyle == PowerBar::STYLE_SIGNAL_GND
                              || aStyle == PowerBar::STYLE_EARTH );

        STROKE_PARAMS stroke( mm( 0.1524 ), LINE_STYLE::SOLID );

        auto addPoly = [&]( const std::vector<std::pair<double, double>>& pts )
        {
            SCH_SHAPE* sh = new SCH_SHAPE( SHAPE_T::POLY, LAYER_DEVICE );
            sh->SetUnit( 0 );
            sh->SetBodyStyle( 1 );
            sh->SetStroke( stroke );
            sh->SetFillMode( FILL_T::NO_FILL );
            for( const auto& [px, py] : pts )
                sh->AddPoint( VECTOR2I( mm( px ), mm( -py ) ) );
            lib->AddDrawItem( sh, false );
        };

        double valY = 2.07;

        if( isFlag )
        {
            addPoly( { { 0.0, 0.0 }, { 0.0, 0.762 } } );
            addPoly( { { 0.0, 0.762 }, { -0.635, 1.397 }, { 0.0, 2.032 }, { 0.635, 1.397 }, { 0.0, 0.762 } } );
            valY = 2.85;
        }
        else if( aStyle == PowerBar::STYLE_GND )
        {
            addPoly( { { 0.0, 0.0 }, { 0.0, -1.27 } } );
            addPoly( { { -1.27, -1.27 }, { 1.27, -1.27 } } );
            addPoly( { { -0.762, -1.85 }, { 0.762, -1.85 } } );
            addPoly( { { -0.30, -2.43 }, { 0.30, -2.43 } } );
            valY = -3.22;
        }
        else if( aStyle == PowerBar::STYLE_SIGNAL_GND )
        {
            addPoly( { { 0.0, 0.0 }, { 0.0, -1.27 } } );
            addPoly( { { -1.10, -1.27 }, { 1.10, -1.27 }, { 0.0, -2.42 }, { -1.10, -1.27 } } );
            valY = -3.22;
        }
        else if( aStyle == PowerBar::STYLE_EARTH )
        {
            addPoly( { { 0.0, 0.0 }, { 0.0, -1.27 } } );
            addPoly( { { -1.27, -1.27 }, { 1.27, -1.27 } } );
            addPoly( { { -0.85, -1.27 }, { -1.32, -2.15 } } );
            addPoly( { {  0.00, -1.27 }, { -0.47, -2.15 } } );
            addPoly( { {  0.85, -1.27 }, {  0.38, -2.15 } } );
            valY = -2.95;
        }
        else if( aStyle == PowerBar::STYLE_ARROW )
        {
            addPoly( { { 0.0, 0.0 }, { 0.0, 1.27 } } );
            addPoly( { { -0.85, 1.27 }, { 0.0, 2.38 }, { 0.85, 1.27 }, { -0.85, 1.27 } } );
            addPoly( { { 0.0, 1.27 }, { 0.0, 2.38 } } );
            valY = 3.18;
        }
        else if( aStyle == PowerBar::STYLE_WAVE )
        {
            addPoly( { { 0.0, 0.0 }, { 0.0, 1.27 } } );
            addPoly( { { -1.27, 0.96 }, { -0.78, 1.48 }, { -0.22, 1.54 },
                       {  0.28, 1.28 }, {  0.82, 1.38 }, {  1.27, 1.88 } } );
            valY = 2.66;
        }
        else if( aStyle == PowerBar::STYLE_CIRCLE )
        {
            addPoly( { { 0.0, 0.0 }, { 0.0, 1.05 } } );
            SCH_SHAPE* circ = new SCH_SHAPE( SHAPE_T::CIRCLE, LAYER_DEVICE );
            circ->SetUnit( 0 );
            circ->SetBodyStyle( 1 );
            circ->SetStroke( stroke );
            circ->SetFillMode( FILL_T::NO_FILL );
            circ->SetCenter( VECTOR2I( 0, mm( -1.75 ) ) );
            circ->SetEnd( VECTOR2I( mm( 0.70 ), mm( -1.75 ) ) );
            lib->AddDrawItem( circ, false );
            valY = 3.25;
        }
        else // STYLE_BAR
        {
            addPoly( { { 0.0, 0.0 }, { 0.0, 1.27 } } );
            addPoly( { { -1.27, 1.27 }, { 1.27, 1.27 } } );
            valY = 2.07;
        }

        SCH_PIN* pin = new SCH_PIN( lib.get() );
        pin->SetUnit( 1 );
        pin->SetBodyStyle( 1 );
        pin->SetPosition( VECTOR2I( 0, 0 ) );
        pin->SetLength( 0 );
        pin->SetOrientation( isGnd ? PIN_ORIENTATION::PIN_DOWN : PIN_ORIENTATION::PIN_UP );
        pin->SetType( isFlag ? ELECTRICAL_PINTYPE::PT_POWER_OUT : ELECTRICAL_PINTYPE::PT_POWER_IN );
        pin->SetName( isFlag ? wxString( wxS( "pwr" ) ) : aNetName );
        pin->SetNumber( wxS( "1" ) );
        pin->SetVisible( false );
        lib->AddDrawItem( pin, false );

        SCH_FIELD& refFld = lib->GetReferenceField();
        refFld.SetText( isFlag ? wxS( "#FLG" ) : wxS( "#PWR" ) );
        refFld.SetPosition( VECTOR2I( 0, mm( isGnd ? -2.54 : -5.08 ) ) );
        refFld.SetTextSize( VECTOR2I( mm( 1.08 ), mm( 1.08 ) ) );
        refFld.SetVisible( false );

        SCH_FIELD& valFld = lib->GetValueField();
        valFld.SetText( isFlag ? wxString( wxS( "PWR_FLAG" ) ) : aNetName );
        valFld.SetPosition( VECTOR2I( 0, mm( -valY ) ) );
        valFld.SetTextSize( VECTOR2I( mm( 1.00 ), mm( 1.00 ) ) );
        valFld.SetVisible( !isFlag );

        return lib;
    };

    auto createPowerSymbol = [&]( int aStyle, const wxString& aNetName, const VECTOR2I& aPos,
                                  int aOrientation ) -> SCH_SYMBOL*
    {
        wxString cleanNet = aNetName;
        cleanNet.Trim( true ).Trim( false );
        if( cleanNet.IsEmpty() )
            cleanNet = ( aStyle == PowerBar::STYLE_GND ) ? wxS( "GND" )
                     : ( aStyle == PowerBar::STYLE_SIGNAL_GND ) ? wxS( "SGND" )
                     : ( aStyle == PowerBar::STYLE_EARTH ) ? wxS( "EARTH" )
                     : ( aStyle == PowerBar::STYLE_PWR_FLAG ) ? wxS( "PWR_FLAG" )
                                                              : wxS( "VCC" );

        std::vector<wxString> candidates;
        switch( aStyle )
        {
        case PowerBar::STYLE_GND:
            if( cleanNet.IsSameAs( wxS( "GND" ), false ) || cleanNet.IsSameAs( wxS( "AGND" ), false )
                || cleanNet.IsSameAs( wxS( "DGND" ), false ) || cleanNet.IsSameAs( wxS( "PGND" ), false ) )
                candidates.push_back( cleanNet.Upper() );
            candidates.push_back( wxS( "GND" ) );
            break;
        case PowerBar::STYLE_ARROW:      candidates.push_back( wxS( "PWR_ARROW" ) );  break;
        case PowerBar::STYLE_WAVE:       candidates.push_back( wxS( "PWR_WAVE" ) );   break;
        case PowerBar::STYLE_CIRCLE:     candidates.push_back( wxS( "PWR_CIRCLE" ) ); break;
        case PowerBar::STYLE_SIGNAL_GND: candidates.push_back( wxS( "SGND" ) );       break;
        case PowerBar::STYLE_EARTH:      candidates.push_back( wxS( "EARTH" ) );      break;
        case PowerBar::STYLE_PWR_FLAG:   candidates.push_back( wxS( "PWR_FLAG" ) );   break;
        case PowerBar::STYLE_BAR:
        default:
            candidates.push_back( cleanNet );
            candidates.push_back( wxS( "PWR_BAR" ) );
            candidates.push_back( wxS( "VCC" ) );
            break;
        }

        LIB_SYMBOL* loadedLib = nullptr;
        LIB_ID      chosenLibId;

        for( const wxString& cand : candidates )
        {
            LIB_ID lid( wxS( "LX_SYM_PowerNet" ), cand );
            if( LIB_SYMBOL* ls = m_frame->GetLibSymbol( lid ) )
            {
                loadedLib   = ls;
                chosenLibId = lid;
                break;
            }
        }

        std::unique_ptr<LIB_SYMBOL> fallbackOwned;
        if( !loadedLib )
        {
            wxString itemName = candidates.empty() ? wxString( wxS( "VCC" ) ) : candidates.front();
            fallbackOwned = buildFallbackLibSymbol( aStyle, itemName, cleanNet );
            loadedLib     = fallbackOwned.get();
            chosenLibId   = fallbackOwned->GetLibId();
            if( screen && screen->GetLibSymbols().find( chosenLibId.Format() ) == screen->GetLibSymbols().end() )
            {
                if( LIB_SYMBOL* scCopy = fallbackOwned->Duplicate() )
                {
                    scCopy->SetLibId( chosenLibId );
                    screen->AddLibSymbol( scCopy );
                }
            }
        }

        EESCHEMA_SETTINGS* cfg = m_frame->eeconfig();
        if( loadedLib->IsPower() && !loadedLib->IsLocalPower()
            && cfg->m_Drawing.new_power_symbols == POWER_SYMBOLS::LOCAL )
        {
            loadedLib->SetLocalPower();
        }
        else if( loadedLib->IsPower() && !loadedLib->IsGlobalPower()
                 && cfg->m_Drawing.new_power_symbols == POWER_SYMBOLS::GLOBAL )
        {
            loadedLib->SetGlobalPower();
        }

        SCH_SYMBOL* sym = new SCH_SYMBOL( *loadedLib, chosenLibId, &m_frame->GetCurrentSheet(),
                                          1, 1, aPos, &m_frame->Schematic() );

        if( aStyle != PowerBar::STYLE_PWR_FLAG )
        {
            if( SCH_FIELD* val = sym->GetField( FIELD_T::VALUE ) )
            {
                val->SetText( EscapeString( cleanNet, CTX_NETNAME ) );
                val->SetVisible( true );
            }
        }

        if( aOrientation != SYM_ORIENT_0 )
            sym->SetOrientation( aOrientation );

        sym->AutoplaceFields( nullptr, AUTOPLACE_AUTO );
        return sym;
    };

    SCH_SYMBOL* symbol = nullptr;

    auto annotateSym = [&]( SCH_SYMBOL* aSym )
    {
        if( !aSym )
            return;

        EESCHEMA_SETTINGS* cfg = m_frame->eeconfig();
        for( SCH_SHEET_PATH& instance : newInstances )
        {
            SCH_REFERENCE      newReference( aSym, instance );
            SCH_REFERENCE_LIST refs;
            refs.AddItem( newReference );
            refs.SetRefDesTracker( schSettings.m_refDesTracker );

            if( cfg->m_AnnotatePanel.automatic || newReference.AlwaysAnnotate() )
            {
                refs.ReannotateByOptions( (ANNOTATE_ORDER_T) schSettings.m_AnnotateSortOrder,
                                          (ANNOTATE_ALGO_T) schSettings.m_AnnotateMethod,
                                          schSettings.m_AnnotateStartNum, existingRefs, false,
                                          &hierarchy );
                refs.UpdateAnnotation();

                for( size_t i = 0; i < refs.GetCount(); i++ )
                    existingRefs.AddItem( refs[i] );
            }
        }

        m_frame->GetCurrentSheet().UpdateAllScreenReferences();
    };

    auto attachFloating = [&]( SCH_SYMBOL* aSym )
    {
        m_toolMgr->RunAction( ACTIONS::selectionClear );
        m_selectionTool->AddItemToSel( aSym );
        aSym->SetFlags( IS_NEW | IS_MOVING );
        m_view->ClearPreview();
        m_view->AddToPreview( aSym, false );
        aSym->SetFlags( IS_MOVING );
        m_frame->SetMsgPanel( aSym );
        m_toolMgr->PostAction( ACTIONS::refreshPreview );
    };

    auto cleanup = [&]()
    {
        m_toolMgr->RunAction( ACTIONS::selectionClear );
        m_view->ClearPreview();
        delete symbol;
        symbol = nullptr;

        existingRefs.Clear();
        hierarchy.GetSymbols( existingRefs, SYMBOL_FILTER_ALL );
        existingRefs.SortByReferenceOnly();
    };

    m_frame->PushTool( aEvent );
    Activate();
    getViewControls()->ShowCursor( true );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::MOVING );

    VECTOR2I cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_CONNECTABLE );
    controls->ForceCursorPosition( true, cursorPos );

    symbol = createPowerSymbol( curStyle, curNet, cursorPos, SYM_ORIENT_0 );
    attachFloating( symbol );
    annotateSym( symbol );

    bool openLibraryAfterExit = false;

    lixteen::sch_ui::DeferredDestroyFramePtr<PowerBar> pwrBar;
    lixteen::sch_ui::FloatingBarAliveGuard             pwrBarGuard;
    PowerBar::Callbacks                                barCbs;
    barCbs.onNetChanged = [&]( const wxString& aNewNet )
    {
        curNet    = aNewNet;
        s_lastNet = curNet;
        if( symbol && curStyle != PowerBar::STYLE_PWR_FLAG )
        {
            wxString trimmed = curNet;
            trimmed.Trim( true ).Trim( false );
            if( !trimmed.IsEmpty() )
            {
                if( SCH_FIELD* val = symbol->GetField( FIELD_T::VALUE ) )
                    val->SetText( EscapeString( trimmed, CTX_NETNAME ) );
                symbol->AutoplaceFields( nullptr, AUTOPLACE_AUTO );
                m_view->ClearPreview();
                m_view->AddToPreview( symbol, false );
                m_frame->SetMsgPanel( symbol );
                m_frame->GetCanvas()->Refresh();
            }
        }
    };
    barCbs.onStyleChanged = [&]( int aNewStyle )
    {
        if( aNewStyle == curStyle )
            return;

        const bool wasGnd = ( curStyle == PowerBar::STYLE_GND || curStyle == PowerBar::STYLE_SIGNAL_GND
                              || curStyle == PowerBar::STYLE_EARTH );
        const bool nowGnd = ( aNewStyle == PowerBar::STYLE_GND || aNewStyle == PowerBar::STYLE_SIGNAL_GND
                              || aNewStyle == PowerBar::STYLE_EARTH );

        curStyle    = aNewStyle;
        s_lastStyle = curStyle;

        if( curStyle == PowerBar::STYLE_PWR_FLAG )
            curNet = wxS( "PWR_FLAG" );
        else if( curStyle == PowerBar::STYLE_GND && ( !wasGnd || curNet == wxS( "PWR_FLAG" ) || curNet == wxS( "SGND" ) || curNet == wxS( "EARTH" ) ) )
            curNet = wxS( "GND" );
        else if( curStyle == PowerBar::STYLE_SIGNAL_GND )
            curNet = wxS( "SGND" );
        else if( curStyle == PowerBar::STYLE_EARTH )
            curNet = wxS( "EARTH" );
        else if( !nowGnd && ( wasGnd || curNet == wxS( "PWR_FLAG" ) ) )
            curNet = wxS( "VCC" );

        s_lastNet = curNet;
        if( pwrBar )
            pwrBar->SyncState( curNet, curStyle );

        const int savedOri = symbol ? symbol->GetOrientation() : SYM_ORIENT_0;
        const VECTOR2I pos = symbol ? symbol->GetPosition() : cursorPos;
        cleanup();
        symbol = createPowerSymbol( curStyle, curNet, pos, savedOri );
        attachFloating( symbol );
        annotateSym( symbol );
        m_frame->GetCanvas()->Refresh();
    };
    auto dispatchPwrEvent = [this, alive = pwrBarGuard.flag]( const TOOL_EVENT& aToolEvt )
    {
        if( !m_frame || !m_toolMgr )
            return;
        m_frame->CallAfter( [tm = m_toolMgr, alive, aToolEvt]()
        {
            if( *alive && tm )
                tm->ProcessEvent( aToolEvt );
        } );
    };

    barCbs.onRotate = [&]()
    {
        if( symbol )
            dispatchPwrEvent( SCH_ACTIONS::rotateCCW.MakeEvent() );
    };
    barCbs.onOpenLibrary = [&]()
    {
        openLibraryAfterExit = true;
        if( pwrBar )
            pwrBar->Hide();
        dispatchPwrEvent( ACTIONS::cancelInteractive.MakeEvent() );
    };
    barCbs.onCancel = [&]()
    {
        if( pwrBar )
            pwrBar->Hide();
        dispatchPwrEvent( ACTIONS::cancelInteractive.MakeEvent() );
    };

    pwrBar.reset( new PowerBar( m_frame, curNet, curStyle, std::move( barCbs ) ) );
    pwrBar->ShowWithoutStealingFocus();

    auto destroyBar = [&]()
    {
        pwrBar.reset();
    };

    getViewControls()->SetAutoPan( false );
    getViewControls()->CaptureCursor( true );

    while( TOOL_EVENT* evt = Wait() )
    {
        if( evt->IsMotion() )
            getViewControls()->SetAutoPan( true );
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_CONNECTABLE );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );
        controls->ForceCursorPosition( true, cursorPos );

        if( evt->IsCancelInteractive() || ( symbol && evt->IsAction( &ACTIONS::undo ) ) )
        {
            m_frame->GetInfoBar()->Dismiss();
            destroyBar();
            if( symbol )
                cleanup();
            m_frame->PopTool( aEvent );
            break;
        }
        else if( ( evt->IsAction( &SCH_ACTIONS::nextNetItem )
                   || ( evt->IsKeyPressed() && evt->KeyCode() == WXK_TAB ) )
                 && pwrBar )
        {
            pwrBar->FocusAndSelectInput();
            continue;
        }
        else if( evt->IsActivate() )
        {
            if( symbol && evt->IsMoveTool() )
            {
                evt->SetPassEvent( false );
                continue;
            }
            destroyBar();
            if( symbol )
                cleanup();
            m_frame->PopTool( aEvent );
            evt->SetPassEvent( true );
            break;
        }
        else if( evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                 || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick ) )
        {
            if( symbol )
            {
                const int placedOri = symbol->GetOrientation();
                m_view->ClearPreview();
                m_frame->AddToScreen( symbol, screen );
                symbol->AutoplaceFields( screen, AUTOPLACE_AUTO );
                m_frame->SaveCopyForRepeatItem( symbol );

                SCH_COMMIT commit( m_toolMgr );
                commit.Added( symbol, screen );

                SCH_LINE_WIRE_BUS_TOOL* lwbTool = m_toolMgr->GetTool<SCH_LINE_WIRE_BUS_TOOL>();
                lwbTool->TrimOverLappingWires( &commit, &m_selectionTool->GetSelection() );
                lwbTool->AddJunctionsIfNeeded( &commit, &m_selectionTool->GetSelection() );

                commit.Push( _( "Place Power Port" ) );

                SCH_REFERENCE placedRef( symbol, m_frame->GetCurrentSheet() );
                existingRefs.AddItem( placedRef );
                existingRefs.SortByReferenceOnly();

                // Spawn next floating power port with identical style, net name, and rotation
                symbol = createPowerSymbol( curStyle, curNet, cursorPos, placedOri );
                attachFloating( symbol );
                annotateSym( symbol );
            }
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            if( evt->Modifier( MD_SHIFT ) )
            {
                m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
            }
            else
            {
                destroyBar();
                if( symbol )
                    cleanup();
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( symbol && ( evt->IsAction( &ACTIONS::refreshPreview ) || evt->IsMotion() ) )
        {
            symbol->SetPosition( cursorPos );
            m_view->ClearPreview();
            m_view->AddToPreview( symbol, false );
            m_frame->SetMsgPanel( symbol );
        }
        else if( symbol
                 && ( evt->IsAction( &SCH_ACTIONS::rotateCW ) || evt->IsAction( &SCH_ACTIONS::rotateCCW )
                      || evt->IsAction( &SCH_ACTIONS::mirrorV ) || evt->IsAction( &SCH_ACTIONS::mirrorH )
                      || evt->IsAction( &SCH_ACTIONS::properties ) || evt->IsAction( &SCH_ACTIONS::editValue ) ) )
        {
            m_toolMgr->PostAction( ACTIONS::refreshPreview );
            evt->SetPassEvent();
        }
        else
        {
            evt->SetPassEvent();
        }
    }

    destroyBar();
    getViewControls()->SetAutoPan( false );
    getViewControls()->CaptureCursor( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );

    if( openLibraryAfterExit )
        m_toolMgr->PostAction( SCH_ACTIONS::placePowerLibrary );

    return 0;
}


int SCH_DRAWING_TOOLS::PlaceNextSymbolUnit( const TOOL_EVENT& aEvent )
{
    const SCH_ACTIONS::PLACE_SYMBOL_UNIT_PARAMS& params =
            aEvent.Parameter<SCH_ACTIONS::PLACE_SYMBOL_UNIT_PARAMS>();
    SCH_SYMBOL* symbol = params.m_Symbol;
    int requestedUnit = params.m_Unit;

    // TODO: get from selection
    if( !symbol )
    {
        static const std::vector<KICAD_T> symbolTypes = { SCH_SYMBOL_T };
        SCH_SELECTION& selection = m_selectionTool->RequestSelection( symbolTypes );

        if( selection.Size() != 1 )
        {
            m_frame->ShowInfoBarMsg( _( "Select a single symbol to place the next unit." ) );
            return 0;
        }

        wxCHECK( selection.Front()->Type() == SCH_SYMBOL_T, 0 );
        symbol = static_cast<SCH_SYMBOL*>( selection.Front() );
    }

    if( !symbol )
        return 0;

    if( !symbol->IsMultiUnit() )
    {
        m_frame->ShowInfoBarMsg( _( "This symbol has only one unit." ) );
        return 0;
    }

    const std::set<int> missingUnits = GetUnplacedUnitsForSymbol( *symbol );

    if( missingUnits.empty() )
    {
        m_frame->ShowInfoBarMsg( _( "All units of this symbol are already placed." ) );
        return 0;
    }

    int nextMissing;

    if( requestedUnit > 0 )
    {
        if( missingUnits.count( requestedUnit ) == 0 )
        {
            m_frame->ShowInfoBarMsg( _( "Requested unit already placed." ) );
            return 0;
        }

        nextMissing = requestedUnit;
    }
    else
    {
        // Find the lowest unit number that is missing
        nextMissing = *std::min_element( missingUnits.begin(), missingUnits.end() );
    }

    std::unique_ptr<SCH_SYMBOL> newSymbol = std::make_unique<SCH_SYMBOL>( *symbol );
    const SCH_SHEET_PATH&       sheetPath = m_frame->GetCurrentSheet();

    // Use SetUnitSelection(int) to update ALL instance references at once.
    // This is important for shared sheets where the same screen is used by multiple
    // sheet instances - we want the new symbol unit to appear correctly on all instances.
    newSymbol->SetUnitSelection( nextMissing );
    newSymbol->SetUnit( nextMissing );
    newSymbol->SetRefProp( symbol->GetRef( &sheetPath, false ) );

    // Post the new symbol - don't reannotate it - we set the reference ourselves
    m_toolMgr->PostAction( SCH_ACTIONS::placeSymbol,
                           SCH_ACTIONS::PLACE_SYMBOL_PARAMS{ newSymbol.release(), false } );
    return 0;
}


int SCH_DRAWING_TOOLS::ImportSheet( const TOOL_EVENT& aEvent )
{
    COMMON_SETTINGS*            common_settings = Pgm().GetCommonSettings();
    EESCHEMA_SETTINGS*          cfg = m_frame->eeconfig();
    SCHEMATIC_SETTINGS&         schSettings = m_frame->Schematic().Settings();
    SCH_SCREEN*                 screen = m_frame->GetScreen();
    SCH_SHEET_PATH&             sheetPath = m_frame->GetCurrentSheet();

    KIGFX::VIEW_CONTROLS* controls = getViewControls();
    EE_GRID_HELPER        grid( m_toolMgr );
    VECTOR2I              cursorPos;

    // Guard to reset forced cursor positioning on exit, regardless of error path
    struct RESET_FORCED_CURSOR_GUARD
    {
        KIGFX::VIEW_CONTROLS* m_controls;

        ~RESET_FORCED_CURSOR_GUARD() { m_controls->ForceCursorPosition( false ); }
    };

    RESET_FORCED_CURSOR_GUARD forcedCursorGuard{ controls };

    if( !cfg || !common_settings )
        return 0;

    if( m_inDrawingTool )
        return 0;

    bool placingDesignBlock = aEvent.IsAction( &SCH_ACTIONS::placeDesignBlock );

    std::unique_ptr<DESIGN_BLOCK> designBlock;
    wxString                      sheetFileName = wxEmptyString;

    if( placingDesignBlock )
    {
        SCH_DESIGN_BLOCK_PANE* designBlockPane = m_frame->GetDesignBlockPane();

        if( designBlockPane->GetSelectedLibId().IsValid() )
        {
            designBlock.reset( designBlockPane->GetDesignBlock( designBlockPane->GetSelectedLibId(),
                                                                true, true ) );

            if( !designBlock )
            {
                wxString msg;
                msg.Printf( _( "Could not find design block %s." ),
                            designBlockPane->GetSelectedLibId().GetUniStringLibId() );
                m_frame->ShowInfoBarError( msg, true );
                return 0;
            }

            sheetFileName = designBlock->GetSchematicFile();

            if( sheetFileName.IsEmpty() || !wxFileExists( sheetFileName ) )
            {
                m_frame->ShowInfoBarError( _( "Design block has no schematic to place." ), true );
                return 0;
            }
        }
    }
    else
    {
        wxString* importSourceFile = aEvent.Parameter<wxString*>();

        if( importSourceFile != nullptr )
            sheetFileName = *importSourceFile;
    }

    auto setCursor =
            [&]()
            {
                m_frame->GetCanvas()->SetCurrentCursor( designBlock ? KICURSOR::MOVING
                                                                    : KICURSOR::COMPONENT );
            };

    auto placeSheetContents =
            [&]()
            {
                SCH_COMMIT          commit( m_toolMgr );
                SCH_SELECTION_TOOL* selectionTool = m_toolMgr->GetTool<SCH_SELECTION_TOOL>();

                EDA_ITEMS newItems;
                bool      keepAnnotations = cfg->m_DesignBlockChooserPanel.keep_annotations;
                bool      placeAsGroup = cfg->m_DesignBlockChooserPanel.place_as_group;

                selectionTool->ClearSelection();

                // Mark all existing items on the screen so we don't select them after appending
                for( EDA_ITEM* item : screen->Items() )
                    item->SetFlags( SKIP_STRUCT );

                if( !m_frame->LoadSheetFromFile( sheetPath.Last(), &sheetPath, sheetFileName, true,
                                                 placingDesignBlock ) )
                {
                    return false;
                }

                m_frame->SetSheetNumberAndCount();

                m_frame->SyncView();
                m_frame->OnModify();
                m_frame->HardRedraw(); // Full reinit of the current screen and the display.

                SCH_GROUP* group = nullptr;

                if( placeAsGroup )
                {
                    group = new SCH_GROUP( screen );

                    wxString baseName;

                    if( designBlock )
                    {
                        baseName = designBlock->GetLibId().GetLibItemName().wx_str();
                        group->SetDesignBlockLibId( designBlock->GetLibId() );
                    }
                    else
                    {
                        baseName = wxFileName( sheetFileName ).GetName();
                    }

                    group->SetName( UniqueGroupName( screen, baseName ) );
                }

                bool autoAnnotate = !keepAnnotations && cfg->m_AnnotatePanel.automatic;

                // Select all new items
                for( EDA_ITEM* item : screen->Items() )
                {
                    if( !item->HasFlag( SKIP_STRUCT ) )
                    {
                        // When auto-annotating, preserve original refs so that
                        // AnnotateSymbols can build correct locked groups for
                        // multi-unit symbols before assigning new references.
                        // Clearing first would leave locked groups empty, causing
                        // units from different same-value arrays to get mixed.
                        if( item->Type() == SCH_SYMBOL_T && !keepAnnotations && !autoAnnotate )
                            static_cast<SCH_SYMBOL*>( item )->ClearAnnotation( &sheetPath, false );

                        if( item->Type() == SCH_LINE_T )
                            item->SetFlags( STARTPOINT | ENDPOINT );

                        if( !item->GetParentGroup() )
                        {
                            if( placeAsGroup )
                                group->AddItem( item );

                            newItems.emplace_back( item );
                        }

                        commit.Added( item, screen );
                    }
                    else
                    {
                        item->ClearFlags( SKIP_STRUCT );
                    }
                }

                if( placeAsGroup )
                {
                    commit.Add( group, screen );
                    selectionTool->AddItemToSel( group );
                }
                else
                {
                    selectionTool->AddItemsToSel( &newItems, true );
                }

                cursorPos = grid.Align( controls->GetMousePosition(),
                                        grid.GetSelectionGrid( selectionTool->GetSelection() ) );
                controls->ForceCursorPosition( true, cursorPos );

                // Move everything to our current mouse position now
                // that we have a selection to get a reference point
                VECTOR2I anchorPos = selectionTool->GetSelection().GetReferencePoint();
                VECTOR2I delta = cursorPos - anchorPos;

                // Will all be SCH_ITEMs as these were pulled from the screen->Items()
                for( EDA_ITEM* item : newItems )
                    static_cast<SCH_ITEM*>( item )->Move( delta );

                if( !keepAnnotations || placingDesignBlock )
                {
                    if( autoAnnotate )
                    {
                        NULL_REPORTER reporter;
                        m_frame->AnnotateSymbols( &commit, ANNOTATE_SELECTION,
                                                  (ANNOTATE_ORDER_T) schSettings.m_AnnotateSortOrder,
                                                  (ANNOTATE_ALGO_T) schSettings.m_AnnotateMethod,
                                                  true /* recursive */,
                                                  schSettings.m_AnnotateStartNum,
                                                  true /* aResetAnnotation */,
                                                  false, false, reporter, SYMBOL_FILTER_NON_POWER );
                    }

                    if( placingDesignBlock )
                    {
                        NULL_REPORTER reporter;

                        if( placeAsGroup )
                            selectionTool->AddItemToSel( group );
                        else
                            selectionTool->AddItemsToSel( &newItems, true );

                        m_frame->AnnotateSymbols( &commit, ANNOTATE_SELECTION,
                                                  (ANNOTATE_ORDER_T) schSettings.m_AnnotateSortOrder,
                                                  (ANNOTATE_ALGO_T) schSettings.m_AnnotateMethod, true /* recursive */,
                                                  schSettings.m_AnnotateStartNum, true /* aResetAnnotation */, false,
                                                  false, reporter, SYMBOL_FILTER_POWER );
                    }

                    // Annotation will clear selection, so we need to restore it
                    for( EDA_ITEM* item : newItems )
                    {
                        if( item->Type() == SCH_LINE_T )
                            item->SetFlags( STARTPOINT | ENDPOINT );
                    }

                    if( placeAsGroup )
                        selectionTool->AddItemToSel( group );
                    else
                        selectionTool->AddItemsToSel( &newItems, true );
                }

                // Start moving selection, cancel undoes the insertion
                bool placed = m_toolMgr->RunSynchronousAction( SCH_ACTIONS::move, &commit );

                // Update our cursor position to the new location in case we're placing repeated copies
                cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_CONNECTABLE );

                if( placed )
                {
                    commit.Push( placingDesignBlock ? _( "Add Design Block" )
                                                    : _( "Import Schematic Sheet Content" ) );
                }
                else
                {
                    commit.Revert();
                }

                selectionTool->RebuildSelection();
                m_frame->UpdateHierarchyNavigator();

                return placed;
            };

    // Whether we are placing the sheet as a sheet, or as its contents, we need to get a filename
    // if we weren't provided one
    if( sheetFileName.IsEmpty() )
    {
        wxString path;
        wxString file;

        if (!placingDesignBlock)
        {
            if( sheetFileName.IsEmpty() )
            {
                path = wxPathOnly( m_frame->Prj().GetProjectFullName() );
                file = wxEmptyString;
            }
            else
            {
                path = wxPathOnly( sheetFileName );
                file = wxFileName( sheetFileName ).GetFullName();
            }

            // Open file chooser dialog even if we have been provided a file so the user
            // can select the options they want
            wxFileDialog dlg( m_frame, _( "Choose Schematic" ), path, file,
                              FILEEXT::KiCadSchematicFileWildcard(), wxFD_OPEN | wxFD_FILE_MUST_EXIST );

            FILEDLG_IMPORT_SHEET_CONTENTS dlgHook( cfg );
            dlg.SetCustomizeHook( dlgHook );

            KIPLATFORM::UI::AllowNetworkFileSystems( &dlg );

            if( dlg.ShowModal() == wxID_CANCEL )
                return 0;

            sheetFileName = dlg.GetPath();

            m_frame->GetDesignBlockPane()->UpdateCheckboxes();
        }

        if( sheetFileName.IsEmpty() )
            return 0;
    }

    // If we're placing sheet contents, we don't even want to run our tool loop, just add the items
    // to the canvas and run the move tool
    if( !cfg->m_DesignBlockChooserPanel.place_as_sheet )
    {
        while( placeSheetContents() && cfg->m_DesignBlockChooserPanel.repeated_placement )
        {}

        m_toolMgr->RunAction( ACTIONS::selectionClear );
        m_view->ClearPreview();
        return 0;
    }

    // We're placing a sheet as a sheet, we need to run a small tool loop to get the starting
    // coordinate of the sheet drawing
    m_frame->PushTool( aEvent );

    Activate();

    // Must be done after Activate() so that it gets set into the correct context
    getViewControls()->ShowCursor( true );

    // Set initial cursor
    setCursor();

    if( common_settings->m_Input.immediate_actions && !aEvent.IsReactivate() )
        m_toolMgr->PrimeTool( { 0, 0 } );

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_CONNECTABLE );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );
        controls->ForceCursorPosition( true, cursorPos );

        // The tool hotkey is interpreted as a click when drawing
        bool isSyntheticClick = designBlock && evt->IsActivate() && evt->HasPosition() && evt->Matches( aEvent );

        if( evt->IsCancelInteractive() || ( designBlock && evt->IsAction( &ACTIONS::undo ) ) )
        {
            m_frame->GetInfoBar()->Dismiss();
            break;
        }
        else if( evt->IsActivate() && !isSyntheticClick )
        {
            m_frame->GetInfoBar()->Dismiss();
            break;
        }
        else if( evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                || isSyntheticClick
                || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick ) )
        {
            if( placingDesignBlock )
            {
                // drawSheet must delete designBlock
                m_toolMgr->PostAction( SCH_ACTIONS::drawSheetFromDesignBlock, designBlock.release() );
            }
            else
            {
                // drawSheet must delete sheetFileName
                m_toolMgr->PostAction( SCH_ACTIONS::drawSheetFromFile, new wxString( sheetFileName ) );
            }

            break;
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            // Warp after context menu only if dragging...
            if( !designBlock )
                m_toolMgr->VetoContextMenuMouseWarp();

            m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
        }
        else if( evt->IsAction( &ACTIONS::duplicate )
                 || evt->IsAction( &SCH_ACTIONS::repeatDrawItem ) )
        {
            wxBell();
        }
        else
        {
            evt->SetPassEvent();
        }
    }

    m_frame->PopTool( aEvent );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );

    return 0;
}


int SCH_DRAWING_TOOLS::PlaceImage( const TOOL_EVENT& aEvent )
{
    SCH_BITMAP*      image = aEvent.Parameter<SCH_BITMAP*>();
    bool             immediateMode = image != nullptr;
    bool             ignorePrimePosition = false;
    COMMON_SETTINGS* common_settings = Pgm().GetCommonSettings();

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    EE_GRID_HELPER        grid( m_toolMgr );
    KIGFX::VIEW_CONTROLS* controls = getViewControls();
    VECTOR2I              cursorPos;

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    // Add all the drawable symbols to preview
    if( image )
    {
        image->SetPosition( getViewControls()->GetCursorPosition() );
        m_view->ClearPreview();
        m_view->AddToPreview( image, false );   // Add, but not give ownership
    }

    m_frame->PushTool( aEvent );

    auto setCursor =
            [&]()
            {
                if( image )
                    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::MOVING );
                else
                    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );
            };

    auto cleanup =
            [&] ()
            {
                m_toolMgr->RunAction( ACTIONS::selectionClear );
                m_view->ClearPreview();
                m_view->RecacheAllItems();
                delete image;
                image = nullptr;
            };

    Activate();

    // Must be done after Activate() so that it gets set into the correct context
    getViewControls()->ShowCursor( true );

    // Set initial cursor
    setCursor();

    // Prime the pump
    if( image )
    {
        m_toolMgr->PostAction( ACTIONS::refreshPreview );
    }
    else if( aEvent.HasPosition() )
    {
        m_toolMgr->PrimeTool( aEvent.Position() );
    }
    else if( !aEvent.IsReactivate() )
    {
        // Clicking Place Symbol / Place Power toolbar button opens the symbol/power picker
        // immediately (AD / EasyEDA workflow) without requiring an extra dummy canvas click.
        m_toolMgr->PrimeTool( { 0, 0 } );
        ignorePrimePosition = true;
    }

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_GRAPHICS );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );
        controls->ForceCursorPosition( true, cursorPos );

        // The tool hotkey is interpreted as a click when drawing
        bool isSyntheticClick = image && evt->IsActivate() && evt->HasPosition() && evt->Matches( aEvent );

        if( evt->IsCancelInteractive() || ( image && evt->IsAction( &ACTIONS::undo ) ) )
        {
            m_frame->GetInfoBar()->Dismiss();

            if( image )
            {
                cleanup();
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }

            if( immediateMode )
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsActivate() && !isSyntheticClick )
        {
            if( image && evt->IsMoveTool() )
            {
                // we're already moving our own item; ignore the move tool
                evt->SetPassEvent( false );
                continue;
            }

            if( image )
            {
                m_frame->ShowInfoBarMsg( _( "Press <ESC> to cancel image creation." ) );
                evt->SetPassEvent( false );
                continue;
            }

            if( evt->IsMoveTool() )
            {
                // leave ourselves on the stack so we come back after the move
                break;
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                || isSyntheticClick
                || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick ) )
        {
            if( !image )
            {
                m_toolMgr->RunAction( ACTIONS::selectionClear );

                wxFileDialog dlg( m_frame, _( "Choose Image" ), m_mruPath, wxEmptyString,
                                  FILEEXT::ImageFileWildcard(), wxFD_OPEN );

                KIPLATFORM::UI::AllowNetworkFileSystems( &dlg );

                bool cancelled = false;

                RunMainStack(
                        [&]()
                        {
                            cancelled = dlg.ShowModal() != wxID_OK;
                        } );

                if( cancelled )
                    continue;

                // If we started with a hotkey which has a position then warp back to that.
                // Otherwise update to the current mouse position pinned inside the autoscroll
                // boundaries.
                if( evt->IsPrime() && !ignorePrimePosition )
                {
                    cursorPos = grid.Align( evt->Position() );
                    getViewControls()->WarpMouseCursor( cursorPos, true );
                }
                else
                {
                    getViewControls()->PinCursorInsideNonAutoscrollArea( true );
                    cursorPos = getViewControls()->GetMousePosition();
                }

                wxString fullFilename = dlg.GetPath();
                m_mruPath = wxPathOnly( fullFilename );

                if( wxFileExists( fullFilename ) )
                    image = new SCH_BITMAP( cursorPos );

                if( !image || !image->GetReferenceImage().ReadImageFile( fullFilename ) )
                {
                    wxMessageBox( wxString::Format( _( "Could not load image from '%s'." ), fullFilename ) );
                    delete image;
                    image = nullptr;
                    continue;
                }

                image->SetFlags( IS_NEW | IS_MOVING );

                m_frame->SaveCopyForRepeatItem( image );

                m_view->ClearPreview();
                m_view->AddToPreview( image, false );   // Add, but not give ownership
                m_view->RecacheAllItems();              // Bitmaps are cached in Opengl

                m_selectionTool->AddItemToSel( image );

                getViewControls()->SetCursorPosition( cursorPos, false );
                setCursor();
            }
            else
            {
                SCH_COMMIT commit( m_toolMgr );
                commit.Add( image, m_frame->GetScreen() );
                commit.Push( _( "Place Image" ) );

                image = nullptr;
                m_toolMgr->PostAction( ACTIONS::activatePointEditor );

                m_view->ClearPreview();

                if( immediateMode )
                {
                    m_frame->PopTool( aEvent );
                    break;
                }
            }
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            // Warp after context menu only if dragging...
            if( !image )
                m_toolMgr->VetoContextMenuMouseWarp();

            m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
        }
        else if( evt->IsAction( &ACTIONS::duplicate )
                 || evt->IsAction( &SCH_ACTIONS::repeatDrawItem )
                 || evt->IsAction( &ACTIONS::paste ) )
        {
            if( image )
            {
                // This doesn't really make sense; we'll just end up dragging a stack of
                // objects so we ignore the duplicate and just carry on.
                wxBell();
                continue;
            }

            // Exit.  The duplicate/repeat/paste will run in its own loop.
            m_frame->PopTool( aEvent );
            evt->SetPassEvent();
            break;
        }
        else if( image && ( evt->IsAction( &ACTIONS::refreshPreview ) || evt->IsMotion() ) )
        {
            image->SetPosition( cursorPos );
            m_view->ClearPreview();
            m_view->AddToPreview( image, false );   // Add, but not give ownership
            m_view->RecacheAllItems();              // Bitmaps are cached in Opengl
            m_frame->SetMsgPanel( image );
        }
        else if( image && evt->IsAction( &ACTIONS::doDelete ) )
        {
            cleanup();
        }
        else if( image && evt->IsAction( &ACTIONS::redo ) )
        {
            wxBell();
        }
        else
        {
            evt->SetPassEvent();
        }

        // Enable autopanning and cursor capture only when there is an image to be placed
        getViewControls()->SetAutoPan( image != nullptr );
        getViewControls()->CaptureCursor( image != nullptr );
    }

    getViewControls()->SetAutoPan( false );
    getViewControls()->CaptureCursor( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );

    return 0;
}


int SCH_DRAWING_TOOLS::ImportGraphics( const TOOL_EVENT& aEvent )
{
    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    // Note: PlaceImportedGraphics() will convert PCB_SHAPE_T and PCB_TEXT_T to footprint
    // items if needed
    DIALOG_IMPORT_GFX_SCH dlg( m_frame );

    // Set filename on drag-and-drop
    if( aEvent.HasParameter() )
        dlg.SetFilenameOverride( *aEvent.Parameter<wxString*>() );

    int dlgResult = dlg.ShowModal();

    std::list<std::unique_ptr<EDA_ITEM>>& list = dlg.GetImportedItems();

    if( dlgResult != wxID_OK )
        return 0;

    // Ensure the list is not empty:
    if( list.empty() )
    {
        wxMessageBox( _( "No graphic items found in file." ) );
        return 0;
    }

    m_toolMgr->RunAction( ACTIONS::cancelInteractive );

    KIGFX::VIEW_CONTROLS*  controls = getViewControls();
    std::vector<SCH_ITEM*> newItems;      // all new items, including group
    std::vector<SCH_ITEM*> selectedItems; // the group, or newItems if no group
    SCH_SELECTION          preview;
    SCH_COMMIT             commit( m_toolMgr );

    for( std::unique_ptr<EDA_ITEM>& ptr : list )
    {
        SCH_ITEM* item = dynamic_cast<SCH_ITEM*>( ptr.get() );
        wxCHECK2_MSG( item, continue, wxString::Format( "Bad item type: ", ptr->Type() ) );

        newItems.push_back( item );
        selectedItems.push_back( item );
        preview.Add( item );

        ptr.release();
    }

    if( !dlg.IsPlacementInteractive() )
    {
        // Place the imported drawings
        for( SCH_ITEM* item : newItems )
            commit.Add(item, m_frame->GetScreen());

        commit.Push( _( "Import Graphic" ) );
        return 0;
    }

    m_view->Add( &preview );

    // Clear the current selection then select the drawings so that edit tools work on them
    m_toolMgr->RunAction( ACTIONS::selectionClear );

    EDA_ITEMS selItems( selectedItems.begin(), selectedItems.end() );
    m_toolMgr->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &selItems );

    m_frame->PushTool( aEvent );

    auto setCursor =
            [&]()
            {
                m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::MOVING );
            };

    Activate();
    // Must be done after Activate() so that it gets set into the correct context
    controls->ShowCursor( true );
    controls->ForceCursorPosition( false );
    // Set initial cursor
    setCursor();

    //SCOPED_DRAW_MODE scopedDrawMode( m_mode, MODE::DXF );
    EE_GRID_HELPER grid( m_toolMgr );

    // Now move the new items to the current cursor position:
    VECTOR2I cursorPos = controls->GetCursorPosition( !aEvent.DisableGridSnapping() );
    VECTOR2I delta = cursorPos;
    VECTOR2I currentOffset;

    for( SCH_ITEM* item : selectedItems )
        item->Move( delta );

    currentOffset += delta;

    m_view->Update( &preview );

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();

        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = grid.Align( controls->GetMousePosition(), GRID_GRAPHICS );
        controls->ForceCursorPosition( true, cursorPos );

        if( evt->IsCancelInteractive() || evt->IsActivate() )
        {
            m_toolMgr->RunAction( ACTIONS::selectionClear );

            for( SCH_ITEM* item : newItems )
                delete item;

            break;
        }
        else if( evt->IsMotion() )
        {
            delta = cursorPos - currentOffset;

            for( SCH_ITEM* item : selectedItems )
                item->Move( delta );

            currentOffset += delta;

            m_view->Update( &preview );
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
        }
        else if( evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick ) )
        {
            // Place the imported drawings
            for( SCH_ITEM* item : newItems )
                commit.Add( item, m_frame->GetScreen() );

            commit.Push( _( "Import Graphic" ) );
            break; // This is a one-shot command, not a tool
        }
        else
        {
            evt->SetPassEvent();
        }
    }

    preview.Clear();
    m_view->Remove( &preview );

    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );
    controls->ForceCursorPosition( false );

    m_frame->PopTool( aEvent );

    return 0;
}


int SCH_DRAWING_TOOLS::SingleClickPlace( const TOOL_EVENT& aEvent )
{
    VECTOR2I              cursorPos;
    KICAD_T               type = aEvent.Parameter<KICAD_T>();
    EE_GRID_HELPER        grid( m_toolMgr );
    KIGFX::VIEW_CONTROLS* controls = getViewControls();
    SCH_ITEM*             previewItem;
    bool                  loggedInfoBarError = false;
    wxString              description;
    SCH_SCREEN*           screen = m_frame->GetScreen();
    bool                  allowRepeat = false;  // Set to true to allow new item repetition

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    if( type == SCH_JUNCTION_T && aEvent.HasPosition() )
    {
        SCH_SELECTION& selection = m_selectionTool->GetSelection();
        SCH_LINE*      wire = dynamic_cast<SCH_LINE*>( selection.Front() );

        if( wire )
        {
            SEG seg( wire->GetStartPoint(), wire->GetEndPoint() );
            VECTOR2I nearest = seg.NearestPoint( getViewControls()->GetCursorPosition() );
            getViewControls()->SetCrossHairCursorPosition( nearest, false );
            getViewControls()->WarpMouseCursor( getViewControls()->GetCursorPosition(), true );
        }
    }

    switch( type )
    {
    case SCH_NO_CONNECT_T:
        previewItem = new SCH_NO_CONNECT( cursorPos );
        previewItem->SetParent( screen );
        description = _( "Add No Connect Flag" );
        allowRepeat = true;
        break;

    case SCH_JUNCTION_T:
        previewItem = new SCH_JUNCTION( cursorPos );
        previewItem->SetParent( screen );
        description = _( "Add Junction" );
        break;

    case SCH_BUS_WIRE_ENTRY_T:
        previewItem = new SCH_BUS_WIRE_ENTRY( cursorPos );
        previewItem->SetParent( screen );
        description = _( "Add Wire to Bus Entry" );
        allowRepeat = true;
        break;

    case SCH_DIRECTIVE_LABEL_T:
    {
        SCH_DIRECTIVE_LABEL* dir = new SCH_DIRECTIVE_LABEL( cursorPos );
        dir->SetParent( screen );
        dir->SetShape( LABEL_FLAG_SHAPE::F_DIAMOND );
        dir->SetSpinStyle( SPIN_STYLE::RIGHT ); // Default NE (Up-Right) matching AD
        SCH_FIELD nc( dir, FIELD_T::USER, wxT( "Netclass" ) );
        nc.SetText( wxT( "DIFF_100R" ) );
        nc.SetVisible( false );
        dir->GetFields().push_back( nc );
        previewItem = dir;
        description = wxString::FromUTF8( "放置差分对符号" );
        allowRepeat = true;
        break;
    }

    default:
        wxASSERT_MSG( false, "Unknown item type in SCH_DRAWING_TOOLS::SingleClickPlace" );
        return 0;
    }

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    cursorPos = aEvent.HasPosition() ? aEvent.Position() : controls->GetMousePosition();

    m_frame->PushTool( aEvent );

    auto setCursor =
            [&]()
            {
                m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::PLACE );
            };

    // Pure AD-style Differential Pair marker + real-time _P/_N, _P/_M, +/- naming validator
    static wxString s_lastDiffClass = wxS( "DIFF_100R" );
    lixteen::sch_ui::DeferredDestroyFramePtr<lixteen::sch_ui::FloatingDiffPairBar> diffBar;
    lixteen::sch_ui::FloatingBarAliveGuard                                         diffBarGuard;

    auto syncDiffNetclassField =
            [&]( const wxString& aNetclass )
            {
                if( type != SCH_DIRECTIVE_LABEL_T || !previewItem )
                    return;
                auto* dir = static_cast<SCH_DIRECTIVE_LABEL*>( previewItem );
                bool  hasNc = false;
                for( SCH_FIELD& f : dir->GetFields() )
                {
                    if( f.GetCanonicalName().IsSameAs( wxS( "Netclass" ), false ) )
                    {
                        f.SetText( aNetclass );
                        f.SetVisible( false );
                        hasNc = true;
                    }
                }
                if( !hasNc )
                {
                    SCH_FIELD nc( dir, FIELD_T::USER, wxT( "Netclass" ) );
                    nc.SetText( aNetclass );
                    nc.SetVisible( false );
                    dir->GetFields().push_back( nc );
                }
            };

    Activate();

    // Must be done after Activate() so that it gets set into the correct context
    getViewControls()->ShowCursor( true );

    // Set initial cursor
    setCursor();

    if( type == SCH_DIRECTIVE_LABEL_T )
    {
        syncDiffNetclassField( s_lastDiffClass );
        diffBar.reset( new lixteen::sch_ui::FloatingDiffPairBar( m_frame, s_lastDiffClass ) );
        diffBar->OnConfigChanged = [&]()
        {
            s_lastDiffClass = diffBar->GetNetclass();
            syncDiffNetclassField( s_lastDiffClass );
            m_toolMgr->PostAction( ACTIONS::refreshPreview );
        };
        diffBar->OnCancel = [this, &diffBar, alive = diffBarGuard.flag]()
        {
            if( diffBar )
                diffBar->Hide();
            if( m_frame && m_toolMgr )
            {
                m_frame->CallAfter( [tm = m_toolMgr, alive]()
                {
                    if( *alive && tm )
                        tm->ProcessEvent( TOOL_EVENT( TC_COMMAND, TA_CANCEL_TOOL, WXK_ESCAPE ) );
                } );
            }
        };
        diffBar->Show();
        if( m_frame && m_frame->GetCanvas() )
            m_frame->GetCanvas()->SetFocus();

        m_frame->SetStatusText(
                wxString::FromUTF8( "差分对标志：左键单击导线即可放置，并自动校验信号命名是否以 _P/_N、_P/_M 或 +/- 结尾（Space 换象限 · 右键/Esc 退出）" ) );
    }
    else if( type == SCH_NO_CONNECT_T )
    {
        m_frame->SetStatusText(
                wxString::FromUTF8( "未连接标志 (Q)：单击引脚放置，或按住左键拖划一排空闲引脚一键批量放置 · 右键/Esc 退出" ) );
    }

    m_view->ClearPreview();
    m_view->AddToPreview( previewItem->Clone() );

    // Prime the pump
    if( aEvent.HasPosition() && type != SCH_SHEET_PIN_T )
        m_toolMgr->PrimeTool( aEvent.Position() );
    else
        m_toolMgr->PostAction( ACTIONS::refreshPreview );

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = evt->IsPrime() ? evt->Position() : controls->GetMousePosition();
        cursorPos = grid.BestSnapAnchor( cursorPos, grid.GetItemGrid( previewItem ), nullptr );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );

        // Magnetic wire snap for Differential Pair symbol: snap cleanly onto nearby wire segments
        // even if an imported schematic wire sits slightly off the current grid.
        SCH_LINE* snappedWire = nullptr;
        if( type == SCH_DIRECTIVE_LABEL_T && screen )
        {
            const VECTOR2I rawPos = evt->IsPrime() ? evt->Position() : controls->GetMousePosition();
            const int      maxSnap = schIUScale.mmToIU( 2.6 );
            int            bestDist = maxSnap + 1;
            VECTOR2I       bestPt = cursorPos;

            for( SCH_ITEM* it : screen->Items() )
            {
                if( !it || it->Type() != SCH_LINE_T )
                    continue;
                SCH_LINE* ln = static_cast<SCH_LINE*>( it );
                if( !ln->IsWire() )
                    continue;

                const SEG      seg( ln->GetStartPoint(), ln->GetEndPoint() );
                const VECTOR2I nearest = seg.NearestPoint( rawPos );
                const int      dist = static_cast<int>( ( nearest - rawPos ).EuclideanNorm() );

                if( dist < bestDist )
                {
                    bestDist = dist;
                    bestPt = nearest;

                    // Keep the symbol strictly on the wire while snapping along the wire axis
                    if( ln->GetStartPoint().y == ln->GetEndPoint().y )
                    {
                        const int minX = std::min( ln->GetStartPoint().x, ln->GetEndPoint().x );
                        const int maxX = std::max( ln->GetStartPoint().x, ln->GetEndPoint().x );
                        const int gx = std::clamp( cursorPos.x, minX, maxX );
                        if( std::abs( gx - nearest.x ) <= maxSnap )
                            bestPt.x = gx;
                        bestPt.y = ln->GetStartPoint().y;
                    }
                    else if( ln->GetStartPoint().x == ln->GetEndPoint().x )
                    {
                        const int minY = std::min( ln->GetStartPoint().y, ln->GetEndPoint().y );
                        const int maxY = std::max( ln->GetStartPoint().y, ln->GetEndPoint().y );
                        const int gy = std::clamp( cursorPos.y, minY, maxY );
                        if( std::abs( gy - nearest.y ) <= maxSnap )
                            bestPt.y = gy;
                        bestPt.x = ln->GetStartPoint().x;
                    }
                    snappedWire = ln;
                }
            }

            if( snappedWire )
                cursorPos = bestPt;
        }

        controls->ForceCursorPosition( true, cursorPos );

        if( evt->IsCancelInteractive() )
        {
            m_frame->PopTool( aEvent );
            break;
        }
        else if( evt->IsActivate() )
        {
            if( evt->IsMoveTool() )
            {
                // leave ourselves on the stack so we come back after the move
                break;
            }
            else
            {
                m_frame->PopTool( aEvent );
                evt->SetPassEvent( true );
                break;
            }
        }
        else if( evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick ) )
        {
            if( type == SCH_DIRECTIVE_LABEL_T )
            {
                using StatusKind = lixteen::sch_ui::FloatingDiffPairBar::StatusKind;

                if( !snappedWire )
                {
                    if( diffBar )
                    {
                        diffBar->SetValidationStatus(
                                StatusKind::Warning,
                                wxString::FromUTF8( "请点击在导线上放置差分对标志" ) );
                    }
                    m_frame->SetStatusText(
                            wxString::FromUTF8( "未检测到导线：请将鼠标移至目标导线或导线端点再单击放置" ) );
                    continue;
                }

                const wxString chosenClass = diffBar ? diffBar->GetNetclass() : s_lastDiffClass;
                s_lastDiffClass = chosenClass;
                syncDiffNetclassField( chosenClass );

                SCH_COMMIT commit( m_toolMgr );

                if( !screen->GetItem( cursorPos, 0, SCH_DIRECTIVE_LABEL_T ) )
                {
                    SCH_ITEM* newDir = static_cast<SCH_ITEM*>( previewItem->Clone() );
                    const_cast<KIID&>( newDir->m_Uuid ) = KIID();
                    newDir->SetPosition( cursorPos );
                    newDir->SetFlags( IS_NEW );
                    m_frame->AddToScreen( newDir, screen );
                    commit.Added( newDir, screen );
                }

                // Ensure the chosen Differential Pair Netclass exists in Project NetSettings
                if( !m_frame->Prj().IsNullProject() )
                {
                    if( std::shared_ptr<NET_SETTINGS> ns = m_frame->Prj().GetProjectFile().NetSettings() )
                    {
                        if( !ns->HasNetclass( chosenClass ) )
                        {
                            auto nc = std::make_shared<NETCLASS>( chosenClass, false );
                            nc->SetPriority( 50 );
                            int dpW = 150000;
                            int dpG = 150000;
                            if( chosenClass == wxS( "DIFF_90R" ) )      { dpW = 160000; dpG = 150000; }
                            else if( chosenClass == wxS( "DIFF_100R" ) ) { dpW = 140000; dpG = 150000; }
                            else if( chosenClass == wxS( "DIFF_85R" ) )  { dpW = 180000; dpG = 150000; }
                            else if( chosenClass == wxS( "DIFF_120R" ) ) { dpW = 120000; dpG = 180000; }
                            nc->SetDiffPairWidth( dpW );
                            nc->SetDiffPairGap( dpG );
                            ns->SetNetclass( chosenClass, nc );
                            ns->ClearAllCaches();
                        }
                    }
                }

                m_frame->Schematic().CleanUp( &commit );
                m_frame->RecalculateConnections( &commit, GLOBAL_CLEANUP );
                commit.Push( description );

                // Real-time Differential Pair naming & pairing check (_P/_N, _P/_M, P/N, P/M, +/-)
                wxString wireNetName = findWireLabelDriverName( snappedWire );
                if( wireNetName.IsEmpty() )
                {
                    SCH_SHEET_PATH sheetPath = m_frame->GetCurrentSheet();
                    if( SCH_CONNECTION* conn = snappedWire->Connection( &sheetPath ) )
                        wireNetName = conn->Name();
                }

                const auto check = lixteen::sch_ui::ValidateDiffPairNetName( wireNetName );
                if( !check.hasUserNet )
                {
                    const wxString warnMsg = wxString::FromUTF8(
                            "⚠ 该导线未命名：请添加以 _P/_N、_P/_M 或 +/- 结尾的网络标号" );
                    if( diffBar )
                        diffBar->SetValidationStatus( StatusKind::Warning, warnMsg );
                    m_frame->SetStatusText( warnMsg );
                }
                else if( !check.validSuffix )
                {
                    const wxString errMsg = wxString::FromUTF8( "✕ 命名不规范：「" ) + check.leafName
                                            + wxString::FromUTF8( "」缺少差分后缀（需以 _P/_N、_P/_M、DP/DN、DP/DM 或 +/- 结尾）" );
                    if( diffBar )
                        diffBar->SetValidationStatus( StatusKind::Error, errMsg );
                    m_frame->SetStatusText( errMsg );
                    wxBell();
                }
                else
                {
                    // Look up whether any valid complementary partner net exists across all sheets
                    const wxArrayString allNets = lixteen::sch_ui::CollectExistingNetNames( m_frame );
                    wxString            foundPartner;
                    for( const wxString& cand : check.expectedComplements )
                    {
                        for( const wxString& existing : allNets )
                        {
                            if( existing.IsSameAs( cand, false ) )
                            {
                                foundPartner = existing;
                                break;
                            }
                        }
                        if( !foundPartner.IsEmpty() )
                            break;
                    }

                    if( !foundPartner.IsEmpty() )
                    {
                        const wxString okMsg = wxString::FromUTF8( "✓ 命名正确：" ) + check.leafName
                                               + wxString::FromUTF8( " ⇄ " ) + foundPartner
                                               + wxString::FromUTF8( "（已识别完整差分对 · " ) + chosenClass + wxS( "）" );
                        if( diffBar )
                            diffBar->SetValidationStatus( StatusKind::OkPaired, okMsg );
                        m_frame->SetStatusText( okMsg );
                    }
                    else
                    {
                        wxString expectedHint;
                        for( size_t i = 0; i < check.expectedComplements.size(); ++i )
                        {
                            if( i > 0 )
                                expectedHint += wxString::FromUTF8( " 或 " );
                            expectedHint += check.expectedComplements[i];
                        }
                        const wxString infoMsg = wxString::FromUTF8( "✓ 命名合规：" ) + check.leafName
                                                 + wxString::FromUTF8( "（未检测到配对网 " ) + expectedHint + wxString::FromUTF8( "）" );
                        if( diffBar )
                            diffBar->SetValidationStatus( StatusKind::InfoValid, infoMsg );
                        m_frame->SetStatusText( infoMsg );
                    }
                }

                previewItem->SetPosition( cursorPos );
                m_view->ClearPreview();
                m_view->AddToPreview( previewItem->Clone() );
                continue;
            }

            if( !screen->GetItem( cursorPos, 0, type ) )
            {
                if( type == SCH_JUNCTION_T )
                {
                    if( !screen->IsExplicitJunctionAllowed( cursorPos ) )
                    {
                        m_frame->ShowInfoBarError( _( "Junction location contains no joinable wires and/or pins." ) );
                        loggedInfoBarError = true;
                        continue;
                    }
                    else if( loggedInfoBarError )
                    {
                        m_frame->GetInfoBar()->Dismiss();
                    }
                }

                if( type == SCH_JUNCTION_T )
                {
                    SCH_COMMIT commit( m_toolMgr );
                    SCH_LINE_WIRE_BUS_TOOL* lwbTool =
                            m_toolMgr->GetTool<SCH_LINE_WIRE_BUS_TOOL>();
                    lwbTool->AddJunction( &commit, screen, cursorPos );

                    m_frame->Schematic().CleanUp( &commit );

                    commit.Push( description );
                }
                else
                {
                    SCH_ITEM* newItem = static_cast<SCH_ITEM*>( previewItem->Clone() );
                    const_cast<KIID&>( newItem->m_Uuid ) = KIID();
                    newItem->SetPosition( cursorPos );
                    newItem->SetFlags( IS_NEW );
                    m_frame->AddToScreen( newItem, screen );

                    if( allowRepeat )
                        m_frame->SaveCopyForRepeatItem( newItem );

                    SCH_COMMIT commit( m_toolMgr );
                    commit.Added( newItem, screen );

                    m_frame->Schematic().CleanUp( &commit );

                    commit.Push( description );
                }
            }

            if( evt->IsDblClick( BUT_LEFT ) || type == SCH_SHEET_PIN_T )  // Finish tool.
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            if( evt->Modifier( MD_SHIFT ) )
            {
                m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
            }
            else
            {
                // AD-style Right-Click cleanly exits DiffPair / NoConnect / Junction / BusEntry mode
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( type == SCH_NO_CONNECT_T && evt->IsDrag( BUT_LEFT ) )
        {
            // Stroke-Sweep Batch No-Connect: drag across unused IC pins to batch-place NC!
            std::vector<VECTOR2I> sweepPts;
            sweepPts.push_back( evt->HasPosition() ? VECTOR2I( evt->DragOrigin() ) : cursorPos );
            sweepPts.push_back( cursorPos );

            std::vector<VECTOR2I> collectedPins;
            auto collectAlongSegment = [&]( const VECTOR2I& aP0, const VECTOR2I& aP1 )
            {
                const int   hitTol = schIUScale.MilsToIU( 36 );
                BOX2I       segBox( aP0 );
                segBox.Merge( aP1 );
                segBox.Inflate( hitTol );
                const SEG   seg( aP0, aP1 );

                for( SCH_ITEM* it : screen->Items().Overlapping( SCH_SYMBOL_T, segBox ) )
                {
                    SCH_SYMBOL* sym = static_cast<SCH_SYMBOL*>( it );
                    if( !sym || sym->IsPower() )
                        continue;
                    for( SCH_PIN* pin : sym->GetPins( &m_frame->GetCurrentSheet() ) )
                    {
                        if( !pin || !pin->IsVisible() )
                            continue;
                        const VECTOR2I pp = pin->GetPosition();
                        if( static_cast<int>( seg.Distance( pp ) ) <= hitTol )
                        {
                            if( lixteen::sch_pro::FindBareUnconnectedPinAt( m_frame, pp ) )
                            {
                                bool dup = false;
                                for( const VECTOR2I& ex : collectedPins )
                                {
                                    if( ex == pp )
                                    {
                                        dup = true;
                                        break;
                                    }
                                }
                                if( !dup )
                                    collectedPins.push_back( pp );
                            }
                        }
                    }
                }
            };

            auto redrawSweepPreview = [&]()
            {
                m_view->ClearPreview();
                const STROKE_PARAMS stroke( schIUScale.MilsToIU( 10 ), LINE_STYLE::DASH,
                                            KIGFX::COLOR4D( 0.08, 0.55, 0.92, 0.92 ) );
                for( size_t i = 1; i < sweepPts.size(); ++i )
                {
                    auto* segShape = new SCH_SHAPE( SHAPE_T::SEGMENT, LAYER_ERC_ERR );
                    segShape->SetStart( sweepPts[i - 1] );
                    segShape->SetEnd( sweepPts[i] );
                    segShape->SetStroke( stroke );
                    m_view->AddToPreview( segShape, true );
                }
                for( const VECTOR2I& pp : collectedPins )
                {
                    auto* ncPrev = new SCH_NO_CONNECT( pp );
                    m_view->AddToPreview( ncPrev, true );
                }
                m_view->ShowPreview( true );
                m_frame->SetStatusText( wxString::Format(
                        wxString::FromUTF8( "批量未连接拖划：已扫中 %zu 个空闲引脚 · 松开左键一次性放置（Esc 取消）" ),
                        collectedPins.size() ) );
            };

            collectAlongSegment( sweepPts[0], sweepPts[1] );
            redrawSweepPreview();

            bool sweepCancelled = false;
            while( TOOL_EVENT* sevt = Wait() )
            {
                if( sevt->IsCancelInteractive() )
                {
                    sweepCancelled = true;
                    break;
                }
                if( sevt->IsMouseUp( BUT_LEFT ) || sevt->IsClick( BUT_LEFT ) )
                {
                    break;
                }
                if( sevt->IsMotion() || sevt->IsDrag( BUT_LEFT ) )
                {
                    const VECTOR2I pNow = VECTOR2I( controls->GetMousePosition() );
                    if( ( pNow - sweepPts.back() ).EuclideanNorm() >= schIUScale.MilsToIU( 15 ) )
                    {
                        collectAlongSegment( sweepPts.back(), pNow );
                        sweepPts.push_back( pNow );
                        redrawSweepPreview();
                    }
                }
            }

            if( !sweepCancelled && !collectedPins.empty() )
            {
                SCH_COMMIT commit( m_toolMgr );
                for( const VECTOR2I& pp : collectedPins )
                {
                    if( !screen->GetItem( pp, 0, SCH_NO_CONNECT_T ) )
                    {
                        auto* nc = new SCH_NO_CONNECT( pp );
                        nc->SetFlags( IS_NEW );
                        m_frame->AddToScreen( nc, screen );
                        commit.Added( nc, screen );
                    }
                }
                m_frame->Schematic().CleanUp( &commit );
                commit.Push( wxString::Format( wxString::FromUTF8( "批量放置未连接标志 (%zu 个)" ),
                                               collectedPins.size() ) );
                m_frame->SetStatusText( wxString::Format(
                        wxString::FromUTF8( "✓ 已一次性为 %zu 个空闲引脚放置未连接标志（单次 Ctrl+Z 可撤销）" ),
                        collectedPins.size() ) );
            }

            previewItem->SetPosition( cursorPos );
            m_view->ClearPreview();
            m_view->AddToPreview( previewItem->Clone() );
        }
        else if( evt->IsAction( &ACTIONS::refreshPreview ) || evt->IsMotion() )
        {
            previewItem->SetPosition( cursorPos );
            m_view->ClearPreview();
            m_view->AddToPreview( previewItem->Clone() );
            if( type == SCH_NO_CONNECT_T || type == SCH_JUNCTION_T )
            {
                wxString hsDesc;
                if( lixteen::sch_pro::AddElectricalHotspotPreview( m_frame, m_view, cursorPos, &hsDesc ) )
                    m_frame->SetStatusText( hsDesc );
            }
            m_frame->SetMsgPanel( previewItem );
        }
        else if( evt->Category() == TC_COMMAND )
        {
            if( ( type == SCH_DIRECTIVE_LABEL_T ) && (   evt->IsAction( &SCH_ACTIONS::rotateCW )
                                                      || evt->IsAction( &SCH_ACTIONS::rotateCCW )
                                                      || evt->IsAction( &SCH_ACTIONS::mirrorV )
                                                      || evt->IsAction( &SCH_ACTIONS::mirrorH ) ) )
            {
                // Cycle 4 floating quadrants: NE (RIGHT) -> NW (UP) -> SW (LEFT) -> SE (BOTTOM)
                auto*            dirPrev = static_cast<SCH_DIRECTIVE_LABEL*>( previewItem );
                const SPIN_STYLE cur = dirPrev->GetSpinStyle();
                if( cur == SPIN_STYLE::RIGHT )       dirPrev->SetSpinStyle( SPIN_STYLE::UP );
                else if( cur == SPIN_STYLE::UP )     dirPrev->SetSpinStyle( SPIN_STYLE::LEFT );
                else if( cur == SPIN_STYLE::LEFT )   dirPrev->SetSpinStyle( SPIN_STYLE::BOTTOM );
                else                                 dirPrev->SetSpinStyle( SPIN_STYLE::RIGHT );
                m_view->ClearPreview();
                m_view->AddToPreview( previewItem->Clone() );
            }
            else if( ( type == SCH_BUS_WIRE_ENTRY_T ) && (   evt->IsAction( &SCH_ACTIONS::rotateCW )
                                                     || evt->IsAction( &SCH_ACTIONS::rotateCCW )
                                                     || evt->IsAction( &SCH_ACTIONS::mirrorV )
                                                     || evt->IsAction( &SCH_ACTIONS::mirrorH ) ) )
            {
                SCH_BUS_ENTRY_BASE* busItem = static_cast<SCH_BUS_ENTRY_BASE*>( previewItem );

                if( evt->IsAction( &SCH_ACTIONS::rotateCW ) )
                {
                    busItem->Rotate( busItem->GetPosition(), false );
                }
                else if( evt->IsAction( &SCH_ACTIONS::rotateCCW ) )
                {
                    busItem->Rotate( busItem->GetPosition(), true );
                }
                else if( evt->IsAction( &SCH_ACTIONS::mirrorV ) )
                {
                    busItem->MirrorVertically( busItem->GetPosition().y );
                }
                else if( evt->IsAction( &SCH_ACTIONS::mirrorH ) )
                {
                    busItem->MirrorHorizontally( busItem->GetPosition().x );
                }

                m_view->ClearPreview();
                m_view->AddToPreview( previewItem->Clone() );
            }
            else if( evt->IsAction( &SCH_ACTIONS::properties ) )
            {
                switch( type )
                {
                case SCH_BUS_WIRE_ENTRY_T:
                {
                    std::deque<SCH_ITEM*> strokeItems;
                    strokeItems.push_back( previewItem );

                    DIALOG_WIRE_BUS_PROPERTIES dlg( m_frame, strokeItems );

                    RunMainStack(
                            [&]()
                            {
                                dlg.ShowModal();
                            } );

                    break;
                }

                case SCH_JUNCTION_T:
                {
                    std::deque<SCH_JUNCTION*> junctions;
                    junctions.push_back( static_cast<SCH_JUNCTION*>( previewItem ) );

                    DIALOG_JUNCTION_PROPS dlg( m_frame, junctions );

                    RunMainStack(
                            [&]()
                            {
                                dlg.ShowModal();
                            } );

                    break;
                }

                default:
                    // Do nothing
                    break;
                }

                m_view->ClearPreview();
                m_view->AddToPreview( previewItem->Clone() );
            }
            else
            {
                evt->SetPassEvent();
            }
        }
        else
        {
            evt->SetPassEvent();
        }
    }

    delete previewItem;
    m_view->ClearPreview();

    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );
    controls->ForceCursorPosition( false );

    return 0;
}


SCH_LINE* SCH_DRAWING_TOOLS::findWire( const VECTOR2I& aPosition )
{
    for( SCH_ITEM* item : m_frame->GetScreen()->Items().Overlapping( SCH_LINE_T, aPosition ) )
    {
        SCH_LINE* line = static_cast<SCH_LINE*>( item );

        if( line->GetEditFlags() & STRUCT_DELETED )
            continue;

        if( line->IsWire() )
            return line;
    }

    return nullptr;
}


wxString SCH_DRAWING_TOOLS::findWireLabelDriverName( SCH_LINE* aWire )
{
    wxASSERT( aWire->IsWire() );

    SCH_SHEET_PATH sheetPath = m_frame->GetCurrentSheet();

    if( SCH_CONNECTION* wireConnection = aWire->Connection( &sheetPath ) )
    {
        SCH_ITEM* wireDriver = wireConnection->Driver();

        if( wireDriver && wireDriver->IsType( { SCH_LABEL_T, SCH_GLOBAL_LABEL_T } ) )
            return wireConnection->LocalName();
    }

    return wxEmptyString;
}


bool SCH_DRAWING_TOOLS::createNewLabel( const VECTOR2I& aPosition, int aType,
                                        std::list<std::unique_ptr<SCH_LABEL_BASE>>& aLabelList )
{
    SCHEMATIC*          schematic = getModel<SCHEMATIC>();
    SCHEMATIC_SETTINGS& settings = schematic->Settings();
    SCH_LABEL_BASE*     labelItem = nullptr;
    SCH_GLOBALLABEL*    globalLabel = nullptr;
    wxString            netName;

    switch( aType )
    {
    case LAYER_LOCLABEL:
        labelItem = new SCH_LABEL( aPosition );

        if( SCH_LINE* wire = findWire( aPosition ) )
            netName = findWireLabelDriverName( wire );

        break;

    case LAYER_NETCLASS_REFS:
        labelItem = new SCH_DIRECTIVE_LABEL( aPosition );
        labelItem->SetShape( m_lastNetClassFlagShape );
        labelItem->GetFields().emplace_back( labelItem, FIELD_T::USER, wxT( "Netclass" ) );
        labelItem->GetFields().emplace_back( labelItem, FIELD_T::USER, wxT( "Component Class" ) );
        labelItem->GetFields().back().SetItalic( true );
        labelItem->GetFields().back().SetVisible( true );
        break;

    case LAYER_HIERLABEL:
        labelItem = new SCH_HIERLABEL( aPosition );
        labelItem->SetShape( m_lastGlobalLabelShape );
        labelItem->SetAutoRotateOnPlacement( m_lastAutoLabelRotateOnPlacement );
        break;

    case LAYER_GLOBLABEL:
        globalLabel = new SCH_GLOBALLABEL( aPosition );
        globalLabel->SetShape( m_lastGlobalLabelShape );
        globalLabel->GetField( FIELD_T::INTERSHEET_REFS )->SetVisible( settings.m_IntersheetRefsShow );
        globalLabel->SetAutoRotateOnPlacement( m_lastAutoLabelRotateOnPlacement );
        labelItem = globalLabel;

        if( SCH_LINE* wire = findWire( aPosition ) )
            netName = findWireLabelDriverName( wire );

        break;

    default:
        wxFAIL_MSG( "SCH_DRAWING_TOOLS::createNewLabel() unknown label type" );
        return false;
    }

    // The normal parent is the current screen for these labels, set by SCH_SCREEN::Append()
    // but it is also used during placement for SCH_HIERLABEL before beeing appended
    labelItem->SetParent( m_frame->GetScreen() );

    const int safeLabelTextIU = ( settings.m_DefaultTextSize >= schIUScale.MilsToIU( 15 )
                                  && settings.m_DefaultTextSize <= schIUScale.MilsToIU( 250 ) )
                                        ? settings.m_DefaultTextSize
                                        : schIUScale.MilsToIU( DEFAULT_TEXT_SIZE );
    labelItem->SetTextSize( VECTOR2I( safeLabelTextIU, safeLabelTextIU ) );

    if( aType != LAYER_NETCLASS_REFS )
    {
        // Must be after SetTextSize()
        labelItem->SetBold( m_lastTextBold );
        labelItem->SetItalic( m_lastTextItalic );
    }

    labelItem->SetSpinStyle( m_lastTextOrientation );
    labelItem->SetFlags( IS_NEW | IS_MOVING );

    if( !netName.IsEmpty() )
    {
        // Auto-create from attached wire
        labelItem->SetText( netName );
    }
    else
    {
        DIALOG_LABEL_PROPERTIES dlg( m_frame, labelItem, true );

        dlg.SetLabelList( &aLabelList );

        // QuasiModal required for syntax help and Scintilla auto-complete
        if( dlg.ShowQuasiModal() != wxID_OK )
        {
            dlg.GetFieldsGridTable()->DetachFields();
            delete labelItem;
            return false;
        }
    }

    if( aType != LAYER_NETCLASS_REFS )
    {
        m_lastTextBold = labelItem->IsBold();
        m_lastTextItalic = labelItem->IsItalic();
    }

    m_lastTextOrientation = labelItem->GetSpinStyle();

    if( aType == LAYER_GLOBLABEL || aType == LAYER_HIERLABEL )
    {
        m_lastGlobalLabelShape = labelItem->GetShape();
        m_lastAutoLabelRotateOnPlacement = labelItem->AutoRotateOnPlacement();
    }
    else if( aType == LAYER_NETCLASS_REFS )
    {
        m_lastNetClassFlagShape = labelItem->GetShape();
    }

    if( aLabelList.empty() )
        aLabelList.push_back( std::unique_ptr<SCH_LABEL_BASE>( labelItem ) );
    else // DIALOG_LABEL_PROPERTIES already filled in aLabelList; labelItem is extraneous to needs
        delete labelItem;

    return true;
}


SCH_TEXT* SCH_DRAWING_TOOLS::createNewText( const VECTOR2I& aPosition )
{
    SCHEMATIC*          schematic = getModel<SCHEMATIC>();
    SCHEMATIC_SETTINGS& settings = schematic->Settings();
    SCH_TEXT*           textItem = nullptr;

    textItem = new SCH_TEXT( aPosition );
    textItem->SetParent( schematic );
    const int safeTextIU = ( settings.m_DefaultTextSize >= schIUScale.MilsToIU( 15 )
                             && settings.m_DefaultTextSize <= schIUScale.MilsToIU( 250 ) )
                                   ? settings.m_DefaultTextSize
                                   : schIUScale.MilsToIU( DEFAULT_TEXT_SIZE );
    textItem->SetTextSize( VECTOR2I( safeTextIU, safeTextIU ) );
    // Must be after SetTextSize()
    textItem->SetBold( m_lastTextBold );
    textItem->SetItalic( m_lastTextItalic );
    textItem->SetHorizJustify( m_lastTextHJustify );
    textItem->SetVertJustify( m_lastTextVJustify );
    textItem->SetTextAngle( m_lastTextAngle );
    textItem->SetFlags( IS_NEW | IS_MOVING );

    DIALOG_TEXT_PROPERTIES dlg( m_frame, textItem );

    // QuasiModal required for syntax help and Scintilla auto-complete
    if( dlg.ShowQuasiModal() != wxID_OK )
    {
        delete textItem;
        return nullptr;
    }

    m_lastTextBold = textItem->IsBold();
    m_lastTextItalic = textItem->IsItalic();
    m_lastTextHJustify = textItem->GetHorizJustify();
    m_lastTextVJustify = textItem->GetVertJustify();
    m_lastTextAngle = textItem->GetTextAngle();
    return textItem;
}


SCH_SHEET_PIN* SCH_DRAWING_TOOLS::createNewSheetPin( SCH_SHEET* aSheet, const VECTOR2I& aPosition )
{
    SCHEMATIC_SETTINGS& settings = aSheet->Schematic()->Settings();
    SCH_SHEET_PIN*      pin = new SCH_SHEET_PIN( aSheet );

    pin->SetFlags( IS_NEW | IS_MOVING );
    pin->SetText( std::to_string( aSheet->GetPins().size() + 1 ) );
    const int safePinTextIU = ( settings.m_DefaultTextSize >= schIUScale.MilsToIU( 15 )
                                && settings.m_DefaultTextSize <= schIUScale.MilsToIU( 250 ) )
                                      ? settings.m_DefaultTextSize
                                      : schIUScale.MilsToIU( DEFAULT_TEXT_SIZE );
    pin->SetTextSize( VECTOR2I( safePinTextIU, safePinTextIU ) );
    pin->SetPosition( aPosition );
    pin->ClearSelected();

    m_lastSheetPinType = pin->GetShape();

    return pin;
}


SCH_SHEET_PIN* SCH_DRAWING_TOOLS::createNewSheetPinFromLabel( SCH_SHEET*      aSheet,
                                                              const VECTOR2I& aPosition,
                                                              SCH_HIERLABEL*  aLabel )
{
    auto pin = createNewSheetPin( aSheet, aPosition );
    pin->SetText( aLabel->GetText() );
    pin->SetShape( aLabel->GetShape() );
    return pin;
}


int SCH_DRAWING_TOOLS::TwoClickPlace( const TOOL_EVENT& aEvent )
{
    SCH_ITEM*             item = nullptr;
    KIGFX::VIEW_CONTROLS* controls = getViewControls();
    EE_GRID_HELPER        grid( m_toolMgr );
    bool                  ignorePrimePosition = false;
    COMMON_SETTINGS*      common_settings = Pgm().GetCommonSettings();
    SCH_SHEET*            sheet = nullptr;
    wxString              description;

    std::list<std::unique_ptr<SCH_LABEL_BASE>> itemsToPlace;

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    bool isText        = aEvent.IsAction( &SCH_ACTIONS::placeSchematicText );
    bool isGlobalLabel = aEvent.IsAction( &SCH_ACTIONS::placeGlobalLabel );
    bool isHierLabel   = aEvent.IsAction( &SCH_ACTIONS::placeHierLabel );
    bool isClassLabel  = aEvent.IsAction( &SCH_ACTIONS::placeClassLabel );
    bool isNetLabel    = aEvent.IsAction( &SCH_ACTIONS::placeLabel );
    bool isSheetPin    = aEvent.IsAction( &SCH_ACTIONS::placeSheetPin );

    GRID_HELPER_GRIDS snapGrid = isText ? GRID_TEXT : GRID_CONNECTABLE;

    // If we have a selected sheet use it, otherwise try to get one under the cursor
    if( isSheetPin )
        sheet = dynamic_cast<SCH_SHEET*>( m_selectionTool->GetSelection().Front() );

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    m_frame->PushTool( aEvent );

    auto setCursor =
            [&]()
            {
                if( item )
                    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::PLACE );
                else if( isText )
                    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::TEXT );
                else if( isGlobalLabel )
                    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::LABEL_GLOBAL );
                else if( isNetLabel || isClassLabel )
                    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::LABEL_NET );
                else if( isHierLabel )
                    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::LABEL_HIER );
                else
                    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::PENCIL );
            };

    auto updatePreview =
            [&]()
            {
                m_view->ClearPreview();
                m_view->AddToPreview( item, false );
                item->RunOnChildren( [&]( SCH_ITEM* aChild )
                                     {
                                         m_view->AddToPreview( aChild, false );
                                     },
                                     RECURSE_MODE::NO_RECURSE );
                m_frame->SetMsgPanel( item );
            };

    auto cleanup =
            [&]()
            {
                m_toolMgr->RunAction( ACTIONS::selectionClear );
                m_view->ClearPreview();
                delete item;
                item = nullptr;

                while( !itemsToPlace.empty() )
                    itemsToPlace.erase( itemsToPlace.begin() );
            };

    auto prepItemForPlacement =
            [&]( SCH_ITEM* aItem, const VECTOR2I& cursorPos )
            {
                item->SetPosition( cursorPos );

                item->SetFlags( IS_NEW | IS_MOVING );

                // Not placed yet, so pass a nullptr screen reference
                item->AutoplaceFields( nullptr, AUTOPLACE_AUTO );

                updatePreview();
                m_selectionTool->ClearSelection( true );
                m_selectionTool->AddItemToSel( item );
                m_toolMgr->PostAction( ACTIONS::refreshPreview );

                // update the cursor so it looks correct before another event
                setCursor();
            };

    // AD-style zero-friction Net Label placement:
    // Clicking the Net Label tool (or pressing L / Ctrl+L / H) immediately attaches a live
    // floating label to the cursor AND shows a sleek top-center inline input bar with instant
    // keyboard focus — type directly, single-click any wire to drop (auto-incrementing & pairing
    // _P/_N), press Tab anytime to change name, Space to rotate, Right-Click or Esc to exit.
    const bool useInlineLabelFlow = ( isNetLabel || isGlobalLabel || isHierLabel )
                                    && !( m_dialogSyncSheetPin && m_dialogSyncSheetPin->GetPlacementTemplate() );
    const bool useInlineTextFlow  = isText;

    static wxString s_lastInlineLabelText;
    static wxString s_lastInlineFreeText = wxString::FromUTF8( "备注文本" );
    static int      s_lastInlineFreeTextMils = 65;

    auto createInlineLabelItem =
            [&]( const VECTOR2I& aPos, const wxString& aName ) -> SCH_LABEL_BASE*
            {
                SCHEMATIC*          schematic = getModel<SCHEMATIC>();
                SCHEMATIC_SETTINGS& settings = schematic->Settings();
                SCH_LABEL_BASE*     lbl = nullptr;

                if( isGlobalLabel )
                {
                    auto* gl = new SCH_GLOBALLABEL( aPos );
                    gl->SetShape( m_lastGlobalLabelShape );
                    gl->GetField( FIELD_T::INTERSHEET_REFS )->SetVisible( settings.m_IntersheetRefsShow );
                    gl->SetAutoRotateOnPlacement( m_lastAutoLabelRotateOnPlacement );
                    lbl = gl;
                }
                else if( isHierLabel )
                {
                    auto* hl = new SCH_HIERLABEL( aPos );
                    hl->SetShape( m_lastGlobalLabelShape );
                    hl->SetAutoRotateOnPlacement( m_lastAutoLabelRotateOnPlacement );
                    lbl = hl;
                }
                else
                {
                    lbl = new SCH_LABEL( aPos );
                }

                lbl->SetParent( m_frame->GetScreen() );
                const int safeInlineTextIU = ( settings.m_DefaultTextSize >= schIUScale.MilsToIU( 15 )
                                               && settings.m_DefaultTextSize <= schIUScale.MilsToIU( 250 ) )
                                                     ? settings.m_DefaultTextSize
                                                     : schIUScale.MilsToIU( DEFAULT_TEXT_SIZE );
                lbl->SetTextSize( VECTOR2I( safeInlineTextIU, safeInlineTextIU ) );
                lbl->SetBold( m_lastTextBold );
                lbl->SetItalic( m_lastTextItalic );
                lbl->SetSpinStyle( m_lastTextOrientation );
                lbl->SetText( EscapeString( aName, CTX_NETNAME ) );
                lbl->SetFlags( IS_NEW | IS_MOVING );
                return lbl;
            };

    auto createInlineFreeTextItem =
            [&]( const VECTOR2I& aPos, const wxString& aText, int aSizeMils, bool aBold ) -> SCH_TEXT*
            {
                auto* txt = new SCH_TEXT( aPos, aText );
                txt->SetParent( m_frame->GetScreen() );
                const int iu = schIUScale.MilsToIU( std::clamp( aSizeMils, 20, 400 ) );
                txt->SetTextSize( VECTOR2I( iu, iu ) );
                txt->SetBold( aBold );
                txt->SetItalic( m_lastTextItalic );
                txt->SetHorizJustify( m_lastTextHJustify );
                txt->SetVertJustify( m_lastTextVJustify );
                txt->SetTextAngle( m_lastTextAngle );
                txt->SetFlags( IS_NEW | IS_MOVING );
                return txt;
            };

    lixteen::sch_ui::DeferredDestroyFramePtr<lixteen::sch_ui::FloatingNetLabelBar> inlineBar;
    lixteen::sch_ui::DeferredDestroyFramePtr<lixteen::sch_ui::FloatingTextBar>     inlineTextBar;
    lixteen::sch_ui::FloatingBarAliveGuard                                         inlineBarGuard;
    bool pendingPropsSync = false;

    auto dispatchInlineToolEvent =
            [this, alive = inlineBarGuard.flag]( const TOOL_EVENT& aToolEvt )
            {
                if( !m_frame || !m_toolMgr )
                    return;
                m_frame->CallAfter( [tm = m_toolMgr, alive, aToolEvt]()
                {
                    if( *alive && tm )
                        tm->ProcessEvent( aToolEvt );
                } );
            };

    Activate();

    // Must be done after Activate() so that it gets set into the correct context
    controls->ShowCursor( true );

    // Set initial cursor
    setCursor();

    if( useInlineLabelFlow )
    {
        description = isHierLabel ? _( "Add Hierarchical Label" ) : _( "Add Label" );
        const wxString initName = s_lastInlineLabelText.IsEmpty()
                                          ? wxString( wxS( "NET1" ) )
                                          : lixteen::sch_ui::SmartNextLabelName( s_lastInlineLabelText );

        VECTOR2I initPos = aEvent.HasPosition() ? aEvent.Position() : controls->GetMousePosition();
        initPos = grid.BestSnapAnchor( initPos, snapGrid, nullptr );

        item = createInlineLabelItem( initPos, initName );
        prepItemForPlacement( item, initPos );

        const wxString badgeTitle = isGlobalLabel ? wxString::FromUTF8( "跨页全局端口" )
                                                  : ( isHierLabel ? wxString::FromUTF8( "层次标签" )
                                                                  : wxString::FromUTF8( "全局网络标号" ) );
        inlineBar.reset( new lixteen::sch_ui::FloatingNetLabelBar(
                m_frame, badgeTitle, initName, lixteen::sch_ui::CollectExistingNetNames( m_frame ) ) );

        inlineBar->OnTextChanged = [&]( const wxString& aNewText )
        {
            if( item && !aNewText.IsEmpty() )
            {
                static_cast<SCH_LABEL_BASE*>( item )->SetText( EscapeString( aNewText, CTX_NETNAME ) );
                updatePreview();
                m_frame->GetCanvas()->Refresh();
            }
        };
        inlineBar->OnConfirmToCanvas = [&]( const wxString& aNewText )
        {
            if( item && !aNewText.IsEmpty() )
            {
                static_cast<SCH_LABEL_BASE*>( item )->SetText( EscapeString( aNewText, CTX_NETNAME ) );
                updatePreview();
                m_frame->GetCanvas()->Refresh();
            }
            if( inlineBar )
                inlineBar->ReturnFocusToCanvas();
        };
        inlineBar->OnRotate = [dispatchInlineToolEvent]()
        {
            dispatchInlineToolEvent( SCH_ACTIONS::rotateCCW.MakeEvent() );
        };
        inlineBar->OnOpenFullProps = [&, dispatchInlineToolEvent]()
        {
            pendingPropsSync = true;
            dispatchInlineToolEvent( SCH_ACTIONS::properties.MakeEvent() );
        };
        inlineBar->OnCancel = [&, dispatchInlineToolEvent]()
        {
            if( inlineBar )
                inlineBar->Hide();
            dispatchInlineToolEvent( TOOL_EVENT( TC_COMMAND, TA_CANCEL_TOOL, WXK_ESCAPE ) );
        };

        inlineBar->ShowWithoutStealingFocus();

        m_frame->SetStatusText(
                wxString::FromUTF8( "全局网络标号：默认跨页直连！按 Space / R 直接旋转 · 按 Tab 或直接键入网络名编辑 · 单击导线或裸引脚放置 · 右键/Esc退出" ) );
    }
    else if( useInlineTextFlow )
    {
        description = _( "Add Text" );
        VECTOR2I initPos = aEvent.HasPosition() ? aEvent.Position() : controls->GetMousePosition();
        initPos = grid.BestSnapAnchor( initPos, snapGrid, nullptr );

        item = createInlineFreeTextItem( initPos, s_lastInlineFreeText, s_lastInlineFreeTextMils, m_lastTextBold );
        prepItemForPlacement( item, initPos );

        inlineTextBar.reset( new lixteen::sch_ui::FloatingTextBar(
                m_frame, s_lastInlineFreeText, s_lastInlineFreeTextMils, m_lastTextBold ) );
        inlineTextBar->OnStyleChanged = [&]( const wxString& aTxt, int aMils, bool aBold )
        {
            s_lastInlineFreeText     = aTxt.IsEmpty() ? wxString::FromUTF8( "文本" ) : aTxt;
            s_lastInlineFreeTextMils = aMils;
            m_lastTextBold           = aBold;
            if( item && item->Type() == SCH_TEXT_T )
            {
                auto* t = static_cast<SCH_TEXT*>( item );
                t->SetText( s_lastInlineFreeText );
                const int iu = schIUScale.MilsToIU( std::clamp( aMils, 20, 400 ) );
                t->SetTextSize( VECTOR2I( iu, iu ) );
                t->SetBold( aBold );
                updatePreview();
                m_frame->GetCanvas()->Refresh();
            }
        };
        inlineTextBar->OnRotate = [dispatchInlineToolEvent]()
        {
            dispatchInlineToolEvent( SCH_ACTIONS::rotateCCW.MakeEvent() );
        };
        inlineTextBar->OnCancel = [&, dispatchInlineToolEvent]()
        {
            if( inlineTextBar )
                inlineTextBar->Hide();
            dispatchInlineToolEvent( TOOL_EVENT( TC_COMMAND, TA_CANCEL_TOOL, WXK_ESCAPE ) );
        };

        inlineTextBar->Show();
        inlineTextBar->FocusAndSelectInput();

        m_frame->SetStatusText(
                wxString::FromUTF8( "无弹窗原理图文本 (T)：直接输入后单击画布放置 · Tab 编辑文字 · Space 旋转 · 右键/Esc 退出" ) );
    }
    else if( aEvent.HasPosition() )
    {
        m_toolMgr->PrimeTool( aEvent.Position() );
    }
    else if( common_settings->m_Input.immediate_actions && !aEvent.IsReactivate()
                && ( isText || isGlobalLabel || isHierLabel || isClassLabel || isNetLabel ) )
    {
        m_toolMgr->PrimeTool( { 0, 0 } );
        ignorePrimePosition = true;
    }

    SCH_COMMIT commit( m_toolMgr );

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        VECTOR2I cursorPos = controls->GetMousePosition();
        cursorPos = grid.BestSnapAnchor( cursorPos, snapGrid, item );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );
        controls->ForceCursorPosition( true, cursorPos );

        // The tool hotkey is interpreted as a click when drawing
        bool isSyntheticClick = item && evt->IsActivate() && evt->HasPosition() && evt->Matches( aEvent );

        if( evt->IsCancelInteractive() || evt->IsAction( &ACTIONS::undo ) )
        {
            m_frame->GetInfoBar()->Dismiss();

            if( useInlineLabelFlow || useInlineTextFlow )
            {
                // Single-press ESC exits Net Label / Text mode completely
                cleanup();
                m_frame->PopTool( aEvent );
                break;
            }
            else if( item )
            {
                cleanup();
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsAction( &SCH_ACTIONS::nextNetItem )
                 || ( evt->IsKeyPressed() && evt->KeyCode() == WXK_TAB ) )
        {
            // AD-style Tab during Net Label / Text placement immediately focuses the inline editor
            // (or opens full properties for non-inline items).
            if( useInlineLabelFlow && inlineBar )
                inlineBar->FocusAndSelectInput();
            else if( useInlineTextFlow && inlineTextBar )
                inlineTextBar->FocusAndSelectInput();
            else if( item )
                m_toolMgr->PostAction( SCH_ACTIONS::properties );
            continue;
        }
        else if( useInlineLabelFlow && item && evt->IsKeyPressed() && !evt->Modifier( MD_CTRL | MD_ALT ) )
        {
            const int kc = evt->KeyCode();
            if( kc == WXK_SPACE || kc == 'R' || kc == 'r' )
            {
                m_toolMgr->PostAction( SCH_ACTIONS::rotateCCW );
                continue;
            }
            const bool isPrintableNetChar =
                    ( kc >= '0' && kc <= '9' ) || ( kc >= 'A' && kc <= 'Z' )
                    || ( kc >= 'a' && kc <= 'z' ) || kc == '_' || kc == '+'
                    || kc == '-' || kc == '/';
            if( inlineBar && isPrintableNetChar )
            {
                wxUniChar ch = static_cast<wxUniChar>( kc );
                if( kc >= 'A' && kc <= 'Z' && !evt->Modifier( MD_SHIFT ) && !wxGetKeyState( WXK_CAPITAL ) )
                    ch = static_cast<wxUniChar>( kc - 'A' + 'a' );
                inlineBar->FocusAndSeedChar( ch );
                continue;
            }
            evt->SetPassEvent();
        }
        else if( evt->IsActivate() && !isSyntheticClick )
        {
            if( item && evt->IsMoveTool() )
            {
                // we're already moving our own item; ignore the move tool
                evt->SetPassEvent( false );
                continue;
            }

            if( useInlineLabelFlow || useInlineTextFlow )
            {
                // Cleanly exit inline label/text placement when user clicks another tool
                cleanup();
                m_frame->PopTool( aEvent );
                evt->SetPassEvent( true );
                break;
            }

            if( item )
            {
                m_frame->ShowInfoBarMsg( _( "Press <ESC> to cancel item creation." ) );
                evt->SetPassEvent( false );
                continue;
            }

            if( evt->IsPointEditor() )
            {
                // don't exit (the point editor runs in the background)
            }
            else if( evt->IsMoveTool() )
            {
                // leave ourselves on the stack so we come back after the move
                break;
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                || isSyntheticClick
                || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick ) )
        {
        PLACE_NEXT:
            if( useInlineLabelFlow && item )
            {
                // Sync the live typed name from the inline bar (or adopt an existing wire net if user hasn't typed yet)
                SCH_LABEL_BASE* lbl = static_cast<SCH_LABEL_BASE*>( item );
                wxString        chosenName = inlineBar ? inlineBar->GetText() : UnescapeString( lbl->GetText() );

                if( inlineBar && !inlineBar->WasUserEdited() )
                {
                    if( SCH_LINE* wire = findWire( cursorPos ) )
                    {
                        const wxString existingWireNet = findWireLabelDriverName( wire );
                        if( !existingWireNet.IsEmpty() )
                            chosenName = existingWireNet;
                    }
                }

                if( chosenName.IsEmpty() )
                    chosenName = wxS( "NET1" );

                // Direct-click bare unconnected pin -> auto-pull outward wire stub + oriented label!
                VECTOR2I labelDropPos = cursorPos;
                SCH_LINE* autoStubWire = nullptr;
                if( inlineBar && inlineBar->GetAutoPinStubEnabled() )
                {
                    SCH_PIN*    hitPin = nullptr;
                    SCH_SYMBOL* hitSym = nullptr;
                    VECTOR2I    outDir( 0, 0 );
                    if( lixteen::sch_pro::FindBareUnconnectedPinAt( m_frame, cursorPos, &hitPin, &hitSym, &outDir )
                        && outDir != VECTOR2I( 0, 0 ) )
                    {
                        const int stubIU = schIUScale.MilsToIU( inlineBar->GetAutoPinStubLengthMils() );
                        const VECTOR2I stubEnd = cursorPos + VECTOR2I( outDir.x * stubIU, outDir.y * stubIU );
                        autoStubWire = new SCH_LINE( cursorPos, LAYER_WIRE );
                        autoStubWire->SetEndPoint( stubEnd );
                        autoStubWire->SetParent( &m_frame->Schematic() );
                        m_frame->AddToScreen( autoStubWire, m_frame->GetScreen() );
                        commit.Added( autoStubWire, m_frame->GetScreen() );

                        labelDropPos = stubEnd;
                        if( outDir.x > 0 )      lbl->SetSpinStyle( SPIN_STYLE::LEFT );
                        else if( outDir.x < 0 ) lbl->SetSpinStyle( SPIN_STYLE::RIGHT );
                        else if( outDir.y < 0 ) lbl->SetSpinStyle( SPIN_STYLE::BOTTOM );
                        else                    lbl->SetSpinStyle( SPIN_STYLE::UP );
                    }
                }

                lbl->SetPosition( labelDropPos );
                lbl->SetText( EscapeString( chosenName, CTX_NETNAME ) );
                m_lastTextOrientation = lbl->GetSpinStyle();
                m_lastTextBold = lbl->IsBold();
                m_lastTextItalic = lbl->IsItalic();

                item->ClearFlags( IS_MOVING );

                if( item->IsConnectable() && !autoStubWire )
                    m_frame->AutoRotateItem( m_frame->GetScreen(), item );

                m_frame->SaveCopyForRepeatItem( item );
                m_frame->AddToScreen( item, m_frame->GetScreen() );
                commit.Added( item, m_frame->GetScreen() );
                item->AutoplaceFields( m_frame->GetScreen(), AUTOPLACE_AUTO );
                commit.Push( autoStubWire ? wxString::FromUTF8( "引脚自动引线与网络标号" ) : description );

                m_view->ClearPreview();
                s_lastInlineLabelText = chosenName;

                // Immediately queue next live floating label (smart auto-increment / _P <-> _N flip)
                const wxString nextName = lixteen::sch_ui::SmartNextLabelName( chosenName );
                item = createInlineLabelItem( cursorPos, nextName );
                prepItemForPlacement( item, cursorPos );

                if( inlineBar )
                {
                    inlineBar->RefreshProjectNets( lixteen::sch_ui::CollectExistingNetNames( m_frame ) );
                    inlineBar->SetTextSilent( nextName, false );
                    inlineBar->ResetUserEdited();
                    inlineBar->ReturnFocusToCanvas();
                }
                else if( m_frame && m_frame->GetCanvas() )
                {
                    m_frame->GetCanvas()->SetFocus();
                }
                continue;
            }

            if( useInlineTextFlow && item )
            {
                auto* txt = static_cast<SCH_TEXT*>( item );
                const wxString chosenTxt = inlineTextBar ? inlineTextBar->GetText() : txt->GetText();
                if( !chosenTxt.IsEmpty() )
                    txt->SetText( chosenTxt );
                txt->SetPosition( cursorPos );
                m_lastTextAngle = txt->GetTextAngle();
                item->ClearFlags( IS_MOVING );

                m_frame->SaveCopyForRepeatItem( item );
                m_frame->AddToScreen( item, m_frame->GetScreen() );
                commit.Added( item, m_frame->GetScreen() );
                commit.Push( description );

                m_view->ClearPreview();
                s_lastInlineFreeText = txt->GetText();

                item = createInlineFreeTextItem(
                        cursorPos, s_lastInlineFreeText,
                        inlineTextBar ? inlineTextBar->GetSizeMils() : s_lastInlineFreeTextMils,
                        inlineTextBar ? inlineTextBar->IsBold() : m_lastTextBold );
                prepItemForPlacement( item, cursorPos );
                if( inlineTextBar )
                    inlineTextBar->ReturnFocusToCanvas();
                continue;
            }

            // First click creates...
            if( !item )
            {
                m_toolMgr->RunAction( ACTIONS::selectionClear );

                if( isText )
                {
                    item = createNewText( cursorPos );
                    description = _( "Add Text" );
                }
                else if( isHierLabel )
                {
                    if( m_dialogSyncSheetPin && m_dialogSyncSheetPin->GetPlacementTemplate() )
                    {
                        auto pin = static_cast<SCH_HIERLABEL*>( m_dialogSyncSheetPin->GetPlacementTemplate() );
                        SCH_HIERLABEL* label = new SCH_HIERLABEL( cursorPos );
                        SCHEMATIC*     schematic = getModel<SCHEMATIC>();
                        label->SetText( pin->GetText() );
                        label->SetShape( pin->GetShape() );
                        label->SetAutoRotateOnPlacement( m_lastAutoLabelRotateOnPlacement );
                        label->SetParent( schematic );
                        label->SetBold( m_lastTextBold );
                        label->SetItalic( m_lastTextItalic );
                        label->SetSpinStyle( m_lastTextOrientation );
                        label->SetTextSize( VECTOR2I( schematic->Settings().m_DefaultTextSize,
                                                      schematic->Settings().m_DefaultTextSize ) );
                        label->SetFlags( IS_NEW | IS_MOVING );
                        itemsToPlace.push_back( std::unique_ptr<SCH_LABEL_BASE>( label ) );
                    }
                    else
                    {
                        createNewLabel( cursorPos, LAYER_HIERLABEL, itemsToPlace );
                    }

                    description = _( "Add Hierarchical Label" );
                }
                else if( isNetLabel )
                {
                    createNewLabel( cursorPos, LAYER_LOCLABEL, itemsToPlace );
                    description = _( "Add Label" );
                }
                else if( isGlobalLabel )
                {
                    createNewLabel( cursorPos, LAYER_GLOBLABEL, itemsToPlace );
                    description = _( "Add Label" );
                }
                else if( isClassLabel )
                {
                    createNewLabel( cursorPos, LAYER_NETCLASS_REFS, itemsToPlace );
                    description = _( "Add Label" );
                }
                else if( isSheetPin )
                {
                    EDA_ITEM* i = nullptr;

                    // If we didn't have a sheet selected, try to find one under the cursor
                    if( !sheet && m_selectionTool->SelectPoint( cursorPos, { SCH_SHEET_T }, &i ) )
                        sheet = dynamic_cast<SCH_SHEET*>( i );

                    if( !sheet )
                    {
                        m_statusPopup = std::make_unique<STATUS_TEXT_POPUP>( m_frame );
                        m_statusPopup->SetText( _( "Click over a sheet." ) );
                        m_statusPopup->Move( KIPLATFORM::UI::GetMousePosition()
                                             + wxPoint( 20, 20 ) );
                        m_statusPopup->PopupFor( 2000 );
                        item = nullptr;
                    }
                    else
                    {
                        // User is using the 'Sync Sheet Pins' tool
                        if( m_dialogSyncSheetPin && m_dialogSyncSheetPin->GetPlacementTemplate() )
                        {
                            item = createNewSheetPinFromLabel(
                                    sheet, cursorPos,
                                    static_cast<SCH_HIERLABEL*>( m_dialogSyncSheetPin->GetPlacementTemplate() ) );
                        }
                        else
                        {
                            // User is using the 'Place Sheet Pins' tool
                            SCH_HIERLABEL* label = importHierLabel( sheet );

                            if( !label )
                            {
                                m_statusPopup = std::make_unique<STATUS_TEXT_POPUP>( m_frame );
                                m_statusPopup->SetText( _( "No new hierarchical labels found." ) );
                                m_statusPopup->Move( KIPLATFORM::UI::GetMousePosition() + wxPoint( 20, 20 ) );
                                m_statusPopup->PopupFor( 2000 );
                                item = nullptr;

                                m_frame->PopTool( aEvent );
                                break;
                            }

                            item = createNewSheetPinFromLabel( sheet, cursorPos, label );
                        }
                    }

                    description = _( "Add Sheet Pin" );
                }

                // If we started with a hotkey which has a position then warp back to that.
                // Otherwise update to the current mouse position pinned inside the autoscroll
                // boundaries.
                if( evt->IsPrime() && !ignorePrimePosition )
                {
                    cursorPos = grid.Align( evt->Position() );
                    getViewControls()->WarpMouseCursor( cursorPos, true );
                }
                else
                {
                    getViewControls()->PinCursorInsideNonAutoscrollArea( true );
                    cursorPos = getViewControls()->GetMousePosition();
                    cursorPos = grid.BestSnapAnchor( cursorPos, snapGrid, item );
                }

                if( !itemsToPlace.empty() )
                {
                    item = itemsToPlace.front().release();
                    itemsToPlace.pop_front();
                }

                if( item )
                    prepItemForPlacement( item, cursorPos );

                if( m_frame->GetMoveWarpsCursor() )
                    controls->SetCursorPosition( cursorPos, false );

                m_toolMgr->PostAction( ACTIONS::refreshPreview );
            }
            else            // ... and second click places:
            {
                item->ClearFlags( IS_MOVING );

                if( item->IsConnectable() )
                    m_frame->AutoRotateItem( m_frame->GetScreen(), item );

                if( isSheetPin && sheet )
                {
                    // Sheet pins are owned by their parent sheet.
                    commit.Modify( sheet, m_frame->GetScreen() );
                    sheet->AddPin( (SCH_SHEET_PIN*) item );
                }
                else
                {
                    m_frame->SaveCopyForRepeatItem( item );
                    m_frame->AddToScreen( item, m_frame->GetScreen() );
                    commit.Added( item, m_frame->GetScreen() );
                }

                item->AutoplaceFields( m_frame->GetScreen(), AUTOPLACE_AUTO );

                commit.Push( description );

                m_view->ClearPreview();

                if( m_dialogSyncSheetPin && m_dialogSyncSheetPin->GetPlacementTemplate() )
                {
                    m_dialogSyncSheetPin->EndPlaceItem( item );

                    if( m_dialogSyncSheetPin->CanPlaceMore() )
                    {
                        item = nullptr;
                        goto PLACE_NEXT;
                    }

                    m_frame->PopTool( aEvent );
                    m_toolMgr->RunAction( ACTIONS::selectionClear );
                    m_dialogSyncSheetPin->Show( true );
                    break;
                }

                item = nullptr;

                if( isSheetPin && sheet )
                {
                    SCH_HIERLABEL* label = importHierLabel( sheet );

                    if( !label )
                    {
                        m_statusPopup = std::make_unique<STATUS_TEXT_POPUP>( m_frame );
                        m_statusPopup->SetText( _( "No new hierarchical labels found." ) );
                        m_statusPopup->Move( KIPLATFORM::UI::GetMousePosition() + wxPoint( 20, 20 ) );
                        m_statusPopup->PopupFor( 2000 );

                        m_frame->PopTool( aEvent );
                        break;
                    }

                    item = createNewSheetPinFromLabel( sheet, cursorPos, label );
                }
                else if( !itemsToPlace.empty() )
                {
                    item = itemsToPlace.front().release();
                    itemsToPlace.pop_front();
                    prepItemForPlacement( item, cursorPos );
                }
            }
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            if( evt->Modifier( MD_SHIFT ) )
            {
                // Shift+Right-Click preserves KiCad context menu on demand
                if( !item )
                    m_toolMgr->VetoContextMenuMouseWarp();

                m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
            }
            else
            {
                // AD-style Right-Click cleanly exits label/text placement mode
                cleanup();
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( item && evt->IsSelectionEvent() )
        {
            // This happens if our text was replaced out from under us by ConvertTextType()
            SCH_SELECTION& selection = m_selectionTool->GetSelection();

            if( selection.GetSize() == 1 )
            {
                item = (SCH_ITEM*) selection.Front();
                updatePreview();
            }
            else
            {
                item = nullptr;
            }
        }
        else if( evt->IsAction( &ACTIONS::increment ) )
        {
            if( evt->HasParameter() )
                m_toolMgr->RunSynchronousAction( ACTIONS::increment, &commit, evt->Parameter<ACTIONS::INCREMENT>() );
            else
                m_toolMgr->RunSynchronousAction( ACTIONS::increment, &commit, ACTIONS::INCREMENT { 1, 0 } );
        }
        else if( evt->IsAction( &ACTIONS::duplicate )
                || evt->IsAction( &SCH_ACTIONS::repeatDrawItem )
                || evt->IsAction( &ACTIONS::paste ) )
        {
            if( item )
            {
                wxBell();
                continue;
            }

            // Exit.  The duplicate/repeat/paste will run in its own loop.
            m_frame->PopTool( aEvent );
            evt->SetPassEvent();
            break;
        }
        else if( item && ( evt->IsAction( &ACTIONS::refreshPreview ) || evt->IsMotion() ) )
        {
            if( pendingPropsSync && useInlineLabelFlow && inlineBar )
            {
                pendingPropsSync = false;
                const wxString edited = UnescapeString( static_cast<SCH_LABEL_BASE*>( item )->GetText() );
                if( !edited.IsEmpty() && edited != inlineBar->GetText() )
                    inlineBar->SetTextSilent( edited, true );
            }
            item->SetPosition( cursorPos );

            // Live hover pre-orientation for Net Labels over wires & bare pins (WYSIWYG!)
            bool     previewStubDrawn = false;
            VECTOR2I previewStubEnd;
            if( useInlineLabelFlow && item->Type() == SCH_LABEL_T )
            {
                auto* lbl = static_cast<SCH_LABEL_BASE*>( item );
                SCH_PIN*    hitPin = nullptr;
                SCH_SYMBOL* hitSym = nullptr;
                VECTOR2I    outDir( 0, 0 );

                if( inlineBar && inlineBar->GetAutoPinStubEnabled()
                    && lixteen::sch_pro::FindBareUnconnectedPinAt( m_frame, cursorPos, &hitPin, &hitSym, &outDir )
                    && outDir != VECTOR2I( 0, 0 ) )
                {
                    const int stubIU = schIUScale.MilsToIU( inlineBar->GetAutoPinStubLengthMils() );
                    previewStubEnd   = cursorPos + VECTOR2I( outDir.x * stubIU, outDir.y * stubIU );
                    previewStubDrawn = true;
                    lbl->SetPosition( previewStubEnd );
                    if( outDir.x > 0 )      lbl->SetSpinStyle( SPIN_STYLE::LEFT );
                    else if( outDir.x < 0 ) lbl->SetSpinStyle( SPIN_STYLE::RIGHT );
                    else if( outDir.y < 0 ) lbl->SetSpinStyle( SPIN_STYLE::BOTTOM );
                    else                    lbl->SetSpinStyle( SPIN_STYLE::UP );
                }
                else if( SCH_LINE* w = findWire( cursorPos ) )
                {
                    if( w->GetStartPoint().x == w->GetEndPoint().x && w->GetStartPoint().y != w->GetEndPoint().y )
                        lbl->SetSpinStyle( SPIN_STYLE::UP );
                    else if( w->GetStartPoint().y == w->GetEndPoint().y && w->GetStartPoint().x != w->GetEndPoint().x )
                        lbl->SetSpinStyle( SPIN_STYLE::RIGHT );
                }
            }

            // Not placed yet, so pass a nullptr screen reference
            item->AutoplaceFields( nullptr, AUTOPLACE_AUTO );

            updatePreview();

            if( useInlineLabelFlow )
            {
                if( previewStubDrawn )
                {
                    auto* stubPrev = new SCH_LINE( cursorPos, LAYER_WIRE );
                    stubPrev->SetEndPoint( previewStubEnd );
                    stubPrev->SetParent( &m_frame->Schematic() );
                    m_view->AddToPreview( stubPrev, true );
                }
                wxString hsDesc;
                if( lixteen::sch_pro::AddElectricalHotspotPreview( m_frame, m_view, cursorPos, &hsDesc, item ) )
                {
                    m_frame->SetStatusText(
                            previewStubDrawn
                                    ? ( hsDesc + wxString::FromUTF8( "  |  单击自动拉出引线并放置全局网络标号" ) )
                                    : hsDesc );
                }
            }
        }
        else if( item && evt->IsAction( &ACTIONS::doDelete ) )
        {
            cleanup();
        }
        else if( evt->IsAction( &ACTIONS::redo ) )
        {
            wxBell();
        }
        else if( item && (   evt->IsAction( &SCH_ACTIONS::toDLabel )
                          || evt->IsAction( &SCH_ACTIONS::toGLabel )
                          || evt->IsAction( &SCH_ACTIONS::toHLabel )
                          || evt->IsAction( &SCH_ACTIONS::toLabel )
                          || evt->IsAction( &SCH_ACTIONS::toText )
                          || evt->IsAction( &SCH_ACTIONS::toTextBox ) ) )
        {
            wxBell();
        }
        else if( item && (   evt->IsAction( &SCH_ACTIONS::properties )
                          || evt->IsAction( &SCH_ACTIONS::autoplaceFields )
                          || evt->IsAction( &SCH_ACTIONS::rotateCW )
                          || evt->IsAction( &SCH_ACTIONS::rotateCCW )
                          || evt->IsAction( &SCH_ACTIONS::mirrorV )
                          || evt->IsAction( &SCH_ACTIONS::mirrorH ) ) )
        {
            if( evt->IsAction( &SCH_ACTIONS::properties ) )
                pendingPropsSync = true;
            m_toolMgr->PostAction( ACTIONS::refreshPreview );
            evt->SetPassEvent();
        }
        else
        {
            evt->SetPassEvent();
        }

        // Enable autopanning and cursor capture only when there is an item to be placed
        controls->SetAutoPan( item != nullptr );
        controls->CaptureCursor( item != nullptr );
    }

    controls->SetAutoPan( false );
    controls->CaptureCursor( false );
    controls->ForceCursorPosition( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );

    if( m_dialogSyncSheetPin && m_dialogSyncSheetPin->CanPlaceMore() )
    {
        m_dialogSyncSheetPin->EndPlacement();
        m_dialogSyncSheetPin->Show( true );
    }

    return 0;
}


int SCH_DRAWING_TOOLS::DrawShape( const TOOL_EVENT& aEvent )
{
    SCHEMATIC*          schematic = getModel<SCHEMATIC>();
    SCHEMATIC_SETTINGS& sch_settings = schematic->Settings();
    SCH_SHAPE*          item = nullptr;
    bool                isTextBox = aEvent.IsAction( &SCH_ACTIONS::drawTextBox );
    SHAPE_T             type = aEvent.Parameter<SHAPE_T>();
    wxString            description;

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    KIGFX::VIEW_CONTROLS* controls = getViewControls();
    EE_GRID_HELPER        grid( m_toolMgr );
    VECTOR2I              cursorPos;

    // We might be running as the same shape in another co-routine.  Make sure that one
    // gets whacked.
    m_toolMgr->DeactivateTool();

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    m_frame->PushTool( aEvent );

    auto setCursor =
            [&]()
            {
                m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::PENCIL );
            };

    auto cleanup =
            [&] ()
            {
                m_toolMgr->RunAction( ACTIONS::selectionClear );
                m_view->ClearPreview();
                delete item;
                item = nullptr;
            };

    Activate();

    // Must be done after Activate() so that it gets set into the correct context
    getViewControls()->ShowCursor( true );

    // Set initial cursor
    setCursor();

    if( aEvent.HasPosition() )
        m_toolMgr->PrimeTool( aEvent.Position() );

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_GRAPHICS );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );
        controls->ForceCursorPosition( true, cursorPos );

        // The tool hotkey is interpreted as a click when drawing
        bool isSyntheticClick = item && evt->IsActivate() && evt->HasPosition() && evt->Matches( aEvent );

        if( evt->IsCancelInteractive() || ( item && evt->IsAction( &ACTIONS::undo ) ) )
        {
            if( item )
            {
                cleanup();
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsActivate() && !isSyntheticClick )
        {
            if( item && evt->IsMoveTool() )
            {
                // we're already drawing our own item; ignore the move tool
                evt->SetPassEvent( false );
                continue;
            }

            if( item )
                cleanup();

            if( evt->IsPointEditor() )
            {
                // don't exit (the point editor runs in the background)
            }
            else if( evt->IsMoveTool() )
            {
                // leave ourselves on the stack so we come back after the move
                break;
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( !item && (   evt->IsClick( BUT_LEFT )
                           || evt->IsAction( &ACTIONS::cursorClick ) ) )
        {
            m_toolMgr->RunAction( ACTIONS::selectionClear );

            if( isTextBox )
            {
                SCH_TEXTBOX* textbox = new SCH_TEXTBOX( LAYER_NOTES, 0, m_lastTextboxFillStyle );

                textbox->SetTextSize( VECTOR2I( sch_settings.m_DefaultTextSize,
                                                sch_settings.m_DefaultTextSize ) );

                // Must come after SetTextSize()
                textbox->SetBold( m_lastTextBold );
                textbox->SetItalic( m_lastTextItalic );

                textbox->SetTextAngle( m_lastTextboxAngle );
                textbox->SetHorizJustify( m_lastTextboxHJustify );
                textbox->SetVertJustify( m_lastTextboxVJustify );
                textbox->SetStroke( m_lastTextboxStroke );
                textbox->SetFillColor( m_lastTextboxFillColor );
                textbox->SetParent( schematic );

                item = textbox;
                description = _( "Add Text Box" );
            }
            else
            {
                item = new SCH_SHAPE( type, LAYER_NOTES, 0, m_lastFillStyle );

                item->SetStroke( m_lastStroke );
                item->SetFillColor( m_lastFillColor );
                item->SetParent( schematic );
                description = wxString::Format( _( "Add %s" ), item->GetFriendlyName() );
            }

            item->SetFlags( IS_NEW );
            item->BeginEdit( cursorPos );

            m_view->ClearPreview();
            m_view->AddToPreview( item->Clone() );
        }
        else if( item && (   evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                          || isSyntheticClick
                          || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick )
                          || evt->IsAction( &ACTIONS::finishInteractive ) ) )
        {
            bool finished = false;

            if( evt->IsDblClick( BUT_LEFT )
                    || evt->IsAction( &ACTIONS::cursorDblClick )
                    || evt->IsAction( &ACTIONS::finishInteractive ) )
            {
                finished = true;
            }
            else
            {
                finished = !item->ContinueEdit( cursorPos );
            }

            if( finished )
            {
                item->EndEdit();
                item->ClearEditFlags();
                item->SetFlags( IS_NEW );

                if( isTextBox )
                {
                    SCH_TEXTBOX*           textbox = static_cast<SCH_TEXTBOX*>( item );
                    DIALOG_TEXT_PROPERTIES dlg( m_frame, textbox );

                    getViewControls()->SetAutoPan( false );
                    getViewControls()->CaptureCursor( false );

                    // QuasiModal required for syntax help and Scintilla auto-complete
                    if( dlg.ShowQuasiModal() != wxID_OK )
                    {
                        cleanup();
                        continue;
                    }

                    m_lastTextBold = textbox->IsBold();
                    m_lastTextItalic = textbox->IsItalic();
                    m_lastTextboxAngle = textbox->GetTextAngle();
                    m_lastTextboxHJustify = textbox->GetHorizJustify();
                    m_lastTextboxVJustify = textbox->GetVertJustify();
                    m_lastTextboxStroke = textbox->GetStroke();
                    m_lastTextboxFillStyle = textbox->GetFillMode();
                    m_lastTextboxFillColor = textbox->GetFillColor();
                }
                else
                {
                    m_lastStroke = item->GetStroke();
                    m_lastFillStyle = item->GetFillMode();
                    m_lastFillColor = item->GetFillColor();
                }

                SCH_COMMIT commit( m_toolMgr );
                commit.Add( item, m_frame->GetScreen() );
                commit.Push( wxString::Format( _( "Draw %s" ), item->GetClass() ) );

                m_selectionTool->AddItemToSel( item );
                item = nullptr;

                m_view->ClearPreview();
                m_toolMgr->PostAction( ACTIONS::activatePointEditor );
            }
        }
        else if( evt->IsAction( &ACTIONS::duplicate )
                || evt->IsAction( &SCH_ACTIONS::repeatDrawItem )
                || evt->IsAction( &ACTIONS::paste ) )
        {
            if( item )
            {
                wxBell();
                continue;
            }

            // Exit.  The duplicate/repeat/paste will run in its own loop.
            m_frame->PopTool( aEvent );
            evt->SetPassEvent();
            break;
        }
        else if( item && ( evt->IsAction( &ACTIONS::refreshPreview ) || evt->IsMotion() ) )
        {
            item->CalcEdit( cursorPos );
            m_view->ClearPreview();
            m_view->AddToPreview( item->Clone() );
            m_frame->SetMsgPanel( item );
        }
        else if( evt->IsDblClick( BUT_LEFT ) && !item )
        {
            m_toolMgr->RunAction( SCH_ACTIONS::properties );
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            if( evt->Modifier( MD_SHIFT ) )
            {
                // Shift+Right-Click preserves KiCad context menu on demand
                if( !item )
                    m_toolMgr->VetoContextMenuMouseWarp();

                m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
            }
            else
            {
                // AD-style Right-Click cleanly exits label/text placement mode
                cleanup();
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( item && evt->IsAction( &ACTIONS::redo ) )
        {
            wxBell();
        }
        else
        {
            evt->SetPassEvent();
        }

        // Enable autopanning and cursor capture only when there is a shape being drawn
        getViewControls()->SetAutoPan( item != nullptr );
        getViewControls()->CaptureCursor( item != nullptr );
    }

    getViewControls()->SetAutoPan( false );
    getViewControls()->CaptureCursor( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );
    return 0;
}


int SCH_DRAWING_TOOLS::DrawRuleArea( const TOOL_EVENT& aEvent )
{
    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD       guard( &m_inDrawingTool );
    SCOPED_SET_RESET<bool> scopedDrawMode( m_drawingRuleArea, true );

    KIGFX::VIEW_CONTROLS* controls = getViewControls();
    EE_GRID_HELPER        grid( m_toolMgr );
    VECTOR2I              cursorPos;

    RULE_AREA_CREATE_HELPER ruleAreaTool( *getView(), m_frame, m_toolMgr );
    POLYGON_GEOM_MANAGER    polyGeomMgr( ruleAreaTool );
    bool                    started = false;

    // We might be running as the same shape in another co-routine.  Make sure that one
    // gets whacked.
    m_toolMgr->DeactivateTool();

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    m_frame->PushTool( aEvent );

    auto setCursor =
            [&]()
            {
                m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::PENCIL );
            };

    auto cleanup =
            [&]()
            {
                polyGeomMgr.Reset();
                started = false;
                getViewControls()->SetAutoPan( false );
                getViewControls()->CaptureCursor( false );
                m_toolMgr->RunAction( ACTIONS::selectionClear );
            };

    Activate();

    // Must be done after Activate() so that it gets set into the correct context
    getViewControls()->ShowCursor( true );
    //m_controls->ForceCursorPosition( false );

    // Set initial cursor
    setCursor();

    if( aEvent.HasPosition() )
        m_toolMgr->PrimeTool( aEvent.Position() );

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();

        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_CONNECTABLE );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );
        controls->ForceCursorPosition( true, cursorPos );

        polyGeomMgr.SetLeaderMode( m_frame->eeconfig()->m_Drawing.line_mode == LINE_MODE_FREE ? LEADER_MODE::DIRECT
                                                                                              : LEADER_MODE::DEG45 );

        if( evt->IsCancelInteractive() )
        {
            if( started )
            {
                cleanup();
            }
            else
            {
                m_frame->PopTool( aEvent );

                // We've handled the cancel event.  Don't cancel other tools
                evt->SetPassEvent( false );
                break;
            }
        }
        else if( evt->IsActivate() )
        {
            if( started )
                cleanup();

            if( evt->IsPointEditor() )
            {
                // don't exit (the point editor runs in the background)
            }
            else if( evt->IsMoveTool() )
            {
                // leave ourselves on the stack so we come back after the move
                break;
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            if( !started )
                m_toolMgr->VetoContextMenuMouseWarp();

            m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
        }
        // events that lock in nodes
        else if(   evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick )
                || evt->IsAction( &SCH_ACTIONS::closeOutline ) )
        {
            // Check if it is double click / closing line (so we have to finish the zone)
            const bool endPolygon = evt->IsDblClick( BUT_LEFT )
                                    || evt->IsAction( &ACTIONS::cursorDblClick )
                                    || evt->IsAction( &SCH_ACTIONS::closeOutline )
                                    || polyGeomMgr.NewPointClosesOutline( cursorPos );

            if( endPolygon )
            {
                polyGeomMgr.SetFinished();
                polyGeomMgr.Reset();

                started = false;
                getViewControls()->SetAutoPan( false );
                getViewControls()->CaptureCursor( false );
            }
            // adding a corner
            else if( polyGeomMgr.AddPoint( cursorPos ) )
            {
                if( !started )
                {
                    started = true;

                    getViewControls()->SetAutoPan( true );
                    getViewControls()->CaptureCursor( true );
                }
            }
        }
        else if( started && (   evt->IsAction( &SCH_ACTIONS::deleteLastPoint )
                             || evt->IsAction( &ACTIONS::doDelete )
                             || evt->IsAction( &ACTIONS::undo ) ) )
        {
            if( std::optional<VECTOR2I> last = polyGeomMgr.DeleteLastCorner() )
            {
                cursorPos = last.value();
                getViewControls()->WarpMouseCursor( cursorPos, true );
                getViewControls()->ForceCursorPosition( true, cursorPos );
                polyGeomMgr.SetCursorPosition( cursorPos );
            }
            else
            {
                cleanup();
            }
        }
        else if( started && ( evt->IsMotion() || evt->IsDrag( BUT_LEFT ) ) )
        {
            polyGeomMgr.SetCursorPosition( cursorPos );
        }
        else if( evt->IsAction( &ACTIONS::duplicate )
                || evt->IsAction( &SCH_ACTIONS::repeatDrawItem )
                || evt->IsAction( &ACTIONS::paste ) )
        {
            if( started )
            {
                wxBell();
                continue;
            }

            // Exit.  The duplicate/repeat/paste will run in its own loop.
            m_frame->PopTool( aEvent );
            evt->SetPassEvent();
            break;
        }
        else
        {
            evt->SetPassEvent();
        }

    } // end while

    getViewControls()->SetAutoPan( false );
    getViewControls()->CaptureCursor( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );
    return 0;
}


int SCH_DRAWING_TOOLS::DrawTable( const TOOL_EVENT& aEvent )
{
    SCHEMATIC* schematic = getModel<SCHEMATIC>();
    SCH_TABLE* table = nullptr;

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    KIGFX::VIEW_CONTROLS* controls = getViewControls();
    EE_GRID_HELPER        grid( m_toolMgr );
    VECTOR2I              cursorPos;

    // We might be running as the same shape in another co-routine.  Make sure that one
    // gets whacked.
    m_toolMgr->DeactivateTool();

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    m_frame->PushTool( aEvent );

    auto setCursor =
            [&]()
            {
                m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::PENCIL );
            };

    auto cleanup =
            [&] ()
            {
                m_toolMgr->RunAction( ACTIONS::selectionClear );
                m_view->ClearPreview();
                delete table;
                table = nullptr;
            };

    Activate();

    // Must be done after Activate() so that it gets set into the correct context
    getViewControls()->ShowCursor( true );

    // Set initial cursor
    setCursor();

    if( aEvent.HasPosition() )
        m_toolMgr->PrimeTool( aEvent.Position() );

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_GRAPHICS );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );
        controls->ForceCursorPosition( true, cursorPos );

        // The tool hotkey is interpreted as a click when drawing
        bool isSyntheticClick = table && evt->IsActivate() && evt->HasPosition() && evt->Matches( aEvent );

        if( evt->IsCancelInteractive() || ( table && evt->IsAction( &ACTIONS::undo ) ) )
        {
            if( table )
            {
                cleanup();
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsActivate() && !isSyntheticClick )
        {
            if( table && evt->IsMoveTool() )
            {
                // we're already drawing our own item; ignore the move tool
                evt->SetPassEvent( false );
                continue;
            }

            if( table )
                cleanup();

            if( evt->IsPointEditor() )
            {
                // don't exit (the point editor runs in the background)
            }
            else if( evt->IsMoveTool() )
            {
                // leave ourselves on the stack so we come back after the move
                break;
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( !table && (   evt->IsClick( BUT_LEFT )
                            || evt->IsAction( &ACTIONS::cursorClick ) ) )
        {
            m_toolMgr->RunAction( ACTIONS::selectionClear );

            table = new SCH_TABLE( 0 );
            table->SetColCount( 1 );

            SCH_TABLECELL* tableCell = new SCH_TABLECELL();
            int defaultTextSize = schematic->Settings().m_DefaultTextSize;

            tableCell->SetTextSize( VECTOR2I( defaultTextSize, defaultTextSize ) );
            table->AddCell( tableCell );

            table->SetParent( schematic );
            table->SetFlags( IS_NEW );
            table->SetPosition( cursorPos );

            m_view->ClearPreview();
            m_view->AddToPreview( table->Clone() );
        }
        else if( table && (   evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                           || isSyntheticClick
                           || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick )
                           || evt->IsAction( &SCH_ACTIONS::finishInteractive ) ) )
        {
            table->ClearEditFlags();
            table->SetFlags( IS_NEW );
            table->Normalize();

            DIALOG_TABLE_PROPERTIES dlg( m_frame, table );

            // QuasiModal required for Scintilla auto-complete
            if( dlg.ShowQuasiModal() == wxID_OK )
            {
                SCH_COMMIT commit( m_toolMgr );
                commit.Add( table, m_frame->GetScreen() );
                commit.Push( _( "Draw Table" ) );

                m_selectionTool->AddItemToSel( table );
                m_toolMgr->PostAction( ACTIONS::activatePointEditor );
            }
            else
            {
                delete table;
            }

            table = nullptr;
            m_view->ClearPreview();
        }
        else if( table && ( evt->IsAction( &ACTIONS::refreshPreview ) || evt->IsMotion() ) )
        {
            VECTOR2I gridSize = grid.GetGridSize( grid.GetItemGrid( table ) );
            int      fontSize = schematic->Settings().m_DefaultTextSize;
            VECTOR2I origin( table->GetPosition() );
            VECTOR2I requestedSize( cursorPos - origin );

            int colCount = std::max( 1, requestedSize.x / ( fontSize * 15 ) );
            int rowCount = std::max( 1, requestedSize.y / ( fontSize * 2  ) );

            VECTOR2I cellSize( std::max( gridSize.x * 5, requestedSize.x / colCount ),
                               std::max( gridSize.y * 2, requestedSize.y / rowCount ) );

            cellSize.x = KiROUND( (double) cellSize.x / gridSize.x ) * gridSize.x;
            cellSize.y = KiROUND( (double) cellSize.y / gridSize.y ) * gridSize.y;

            table->ClearCells();
            table->SetColCount( colCount );

            for( int col = 0; col < colCount; ++col )
                table->SetColWidth( col, cellSize.x );

            for( int row = 0; row < rowCount; ++row )
            {
                table->SetRowHeight( row, cellSize.y );

                for( int col = 0; col < colCount; ++col )
                {
                    SCH_TABLECELL* cell = new SCH_TABLECELL();
                    int defaultTextSize = schematic->Settings().m_DefaultTextSize;

                    cell->SetTextSize( VECTOR2I( defaultTextSize, defaultTextSize ) );
                    cell->SetPosition( origin + VECTOR2I( col * cellSize.x, row * cellSize.y ) );
                    cell->SetEnd( cell->GetPosition() + cellSize );
                    table->AddCell( cell );
                }
            }

            m_view->ClearPreview();
            m_view->AddToPreview( table->Clone() );
            m_frame->SetMsgPanel( table );
        }
        else if( evt->IsDblClick( BUT_LEFT ) && !table )
        {
            m_toolMgr->RunAction( SCH_ACTIONS::properties );
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            // Warp after context menu only if dragging...
            if( !table )
                m_toolMgr->VetoContextMenuMouseWarp();

            m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
        }
        else if( evt->IsAction( &ACTIONS::duplicate )
                || evt->IsAction( &SCH_ACTIONS::repeatDrawItem )
                || evt->IsAction( &ACTIONS::paste ) )
        {
            if( table )
            {
                wxBell();
                continue;
            }

            // Exit.  The duplicate/repeat/paste will run in its own loop.
            m_frame->PopTool( aEvent );
            evt->SetPassEvent();
            break;
        }
        else if( table && evt->IsAction( &ACTIONS::redo ) )
        {
            wxBell();
        }
        else
        {
            evt->SetPassEvent();
        }

        // Enable autopanning and cursor capture only when there is a shape being drawn
        getViewControls()->SetAutoPan( table != nullptr );
        getViewControls()->CaptureCursor( table != nullptr );
    }

    getViewControls()->SetAutoPan( false );
    getViewControls()->CaptureCursor( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );
    return 0;
}


int SCH_DRAWING_TOOLS::DrawSheet( const TOOL_EVENT& aEvent )
{
    bool isDrawSheetCopy = aEvent.IsAction( &SCH_ACTIONS::drawSheetFromFile );
    bool isDrawSheetFromDesignBlock = aEvent.IsAction( &SCH_ACTIONS::drawSheetFromDesignBlock );

    std::unique_ptr<DESIGN_BLOCK> designBlock;

    SCH_SHEET* sheet = nullptr;
    wxString   filename;
    SCH_GROUP* sheetGroup = nullptr;

    if( isDrawSheetCopy )
    {
        wxString* ptr = aEvent.Parameter<wxString*>();
        wxCHECK( ptr, 0 );

        // We own the string if we're importing a sheet
        filename = *ptr;
        delete ptr;
    }
    else if( isDrawSheetFromDesignBlock )
    {
        designBlock.reset( aEvent.Parameter<DESIGN_BLOCK*>() );
        wxCHECK( designBlock, 0 );
        filename = designBlock->GetSchematicFile();
    }

    if( ( isDrawSheetCopy || isDrawSheetFromDesignBlock ) && !wxFileExists( filename ) )
    {
        wxMessageBox( wxString::Format( _( "File '%s' does not exist." ), filename ) );
        return 0;
    }

    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    EESCHEMA_SETTINGS*    cfg = m_frame->eeconfig();
    SCHEMATIC_SETTINGS&   schSettings = m_frame->Schematic().Settings();
    KIGFX::VIEW_CONTROLS* controls = getViewControls();
    EE_GRID_HELPER        grid( m_toolMgr );
    VECTOR2I              cursorPos;
    bool                  startedWithDrag = false;   // Track if initial sheet placement started with a drag

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    m_frame->PushTool( aEvent );

    auto setCursor =
            [&]()
            {
                m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::PENCIL );
            };

    auto cleanup =
            [&] ()
            {
                m_toolMgr->RunAction( ACTIONS::selectionClear );
                m_view->ClearPreview();
                delete sheet;
                sheet = nullptr;
            };

    Activate();

    // Must be done after Activate() so that it gets set into the correct context
    getViewControls()->ShowCursor( true );

    // Set initial cursor
    setCursor();

    if( aEvent.HasPosition() && !( isDrawSheetCopy || isDrawSheetFromDesignBlock ) )
        m_toolMgr->PrimeTool( aEvent.Position() );

    // Main loop: keep receiving events
    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();
        grid.SetSnap( !evt->Modifier( MD_SHIFT ) );
        grid.SetUseGrid( getView()->GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );

        cursorPos = grid.Align( controls->GetMousePosition(), GRID_HELPER_GRIDS::GRID_GRAPHICS );
        if( m_frame && m_frame->IsType( FRAME_SCH ) && m_frame->IsPageProtectionEnabled() )
            cursorPos = m_frame->ClampPointToPageIU( cursorPos );
        controls->ForceCursorPosition( true, cursorPos );

        // The tool hotkey is interpreted as a click when drawing
        bool isSyntheticClick = sheet && evt->IsActivate() && evt->HasPosition()
                                && evt->Matches( aEvent );

        if( evt->IsCancelInteractive() || ( sheet && evt->IsAction( &ACTIONS::undo ) ) )
        {
            m_frame->GetInfoBar()->Dismiss();

            if( sheet )
            {
                cleanup();
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsActivate() && !isSyntheticClick )
        {
            if( sheet && evt->IsMoveTool() )
            {
                // we're already drawing our own item; ignore the move tool
                evt->SetPassEvent( false );
                continue;
            }

            if( sheet )
            {
                m_frame->ShowInfoBarMsg( _( "Press <ESC> to cancel sheet creation." ) );
                evt->SetPassEvent( false );
                continue;
            }

            if( evt->IsPointEditor() )
            {
                // don't exit (the point editor runs in the background)
            }
            else if( evt->IsMoveTool() )
            {
                // leave ourselves on the stack so we come back after the move
                break;
            }
            else
            {
                m_frame->PopTool( aEvent );
                break;
            }
        }
        else if( !sheet && (   evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                            || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick )
                            || evt->IsDrag( BUT_LEFT ) ) )
        {
            SCH_SELECTION& selection = m_selectionTool->GetSelection();

            if( selection.Size() == 1
                    && selection.Front()->Type() == SCH_SHEET_T
                    && selection.Front()->GetBoundingBox().Contains( cursorPos ) )
            {
                if( evt->IsClick( BUT_LEFT ) || evt->IsAction( &ACTIONS::cursorClick ) )
                {
                    // sheet already selected
                    continue;
                }
                else if( evt->IsDblClick( BUT_LEFT ) || evt->IsAction( &ACTIONS::cursorDblClick ) )
                {
                    m_toolMgr->PostAction( SCH_ACTIONS::enterSheet );
                    m_frame->PopTool( aEvent );
                    break;
                }
            }

            m_toolMgr->RunAction( ACTIONS::selectionClear );

            VECTOR2I sheetPos = evt->IsDrag( BUT_LEFT ) ?
                               grid.Align( evt->DragOrigin(), GRID_HELPER_GRIDS::GRID_GRAPHICS ) :
                               cursorPos;

            // Remember whether this sheet was initiated with a drag so we can treat mouse-up as
            // the terminating (second) click.
            startedWithDrag = evt->IsDrag( BUT_LEFT );

            sheet = new SCH_SHEET( m_frame->GetCurrentSheet().Last(), sheetPos );
            sheet->SetScreen( nullptr );

            wxString ext = wxString( "." ) + FILEEXT::KiCadSchematicFileExtension;

            if( isDrawSheetCopy )
            {
                wxFileName fn( filename );

                sheet->GetField( FIELD_T::SHEET_NAME )->SetText( fn.GetName() );
                sheet->GetField( FIELD_T::SHEET_FILENAME )->SetText( fn.GetName() + ext );
            }
            else if( isDrawSheetFromDesignBlock )
            {
                wxFileName fn( filename );

                sheet->GetField( FIELD_T::SHEET_NAME )
                        ->SetText( UniqueSheetName( m_frame->GetScreen(), designBlock->GetLibId().GetLibItemName() ) );
                sheet->GetField( FIELD_T::SHEET_FILENAME )->SetText( fn.GetName() + ext );

                std::vector<SCH_FIELD>& sheetFields = sheet->GetFields();

                // Copy default fields into the sheet
                for( const auto& [fieldName, fieldValue] : designBlock->GetFields() )
                {
                    sheetFields.emplace_back( sheet, FIELD_T::USER, fieldName );
                    sheetFields.back().SetText( fieldValue );
                    sheetFields.back().SetVisible( false );
                }
            }
            else
            {
                sheet->GetField( FIELD_T::SHEET_NAME )->SetText( wxT( "Untitled Sheet" ) );
                sheet->GetField( FIELD_T::SHEET_FILENAME )->SetText( wxT( "untitled" ) + ext );
            }

            sheet->SetFlags( IS_NEW | IS_MOVING );
            sheet->SetBorderWidth( schIUScale.MilsToIU( cfg->m_Drawing.default_line_thickness ) );
            sheet->SetBorderColor( cfg->m_Drawing.default_sheet_border_color );
            sheet->SetBackgroundColor( cfg->m_Drawing.default_sheet_background_color );
            sizeSheet( sheet, cursorPos );

            SCH_SHEET_LIST hierarchy = m_frame->Schematic().Hierarchy();
            SCH_SHEET_PATH instance = m_frame->GetCurrentSheet();
            instance.push_back( sheet );
            wxString pageNumber;

            // Find the next available page number by checking all existing page numbers
            std::set<int> usedPageNumbers;

            for( const SCH_SHEET_PATH& path : hierarchy )
            {
                wxString existingPageNum = path.GetPageNumber();
                long pageNum = 0;

                if( existingPageNum.ToLong( &pageNum ) && pageNum > 0 )
                    usedPageNumbers.insert( static_cast<int>( pageNum ) );
            }

            // Find the first available number starting from 1
            int nextAvailable = 1;

            while( usedPageNumbers.count( nextAvailable ) > 0 )
                nextAvailable++;

            pageNumber.Printf( wxT( "%d" ), nextAvailable );
            instance.SetPageNumber( pageNumber );

            m_view->ClearPreview();
            m_view->AddToPreview( sheet->Clone() );
        }
        else if( sheet && (   evt->IsClick( BUT_LEFT ) || evt->IsDblClick( BUT_LEFT )
                           || isSyntheticClick
                           || evt->IsAction( &ACTIONS::cursorClick ) || evt->IsAction( &ACTIONS::cursorDblClick )
                           || evt->IsAction( &ACTIONS::finishInteractive )
                           || ( startedWithDrag && evt->IsMouseUp( BUT_LEFT ) ) ) )
        {
            getViewControls()->SetAutoPan( false );
            getViewControls()->CaptureCursor( false );

            if( m_frame->EditSheetProperties( static_cast<SCH_SHEET*>( sheet ), &m_frame->GetCurrentSheet(),
                                              nullptr, nullptr, nullptr, &filename ) )
            {
                m_view->ClearPreview();

                sheet->AutoplaceFields( m_frame->GetScreen(), AUTOPLACE_AUTO );

                // Use the commit we were provided or make our own
                SCH_COMMIT  tempCommit = SCH_COMMIT( m_toolMgr );
                SCH_COMMIT& c = evt->Commit() ? *( (SCH_COMMIT*) evt->Commit() ) : tempCommit;

                // We need to manually add the sheet to the screen otherwise annotation will not be able to find
                // the sheet and its symbols to annotate.
                m_frame->AddToScreen( sheet );
                c.Added( sheet, m_frame->GetScreen() );

                // Refresh the hierarchy so the new sheet and its symbols are found during annotation.
                // The cached hierarchy was built before this sheet was added.
                m_frame->Schematic().RefreshHierarchy();

                bool annotateNonPowerSymbols = cfg->m_AnnotatePanel.automatic
                                               && !( ( isDrawSheetCopy || isDrawSheetFromDesignBlock )
                                                     && cfg->m_DesignBlockChooserPanel.keep_annotations );
                bool annotatePowerSymbols = isDrawSheetFromDesignBlock;

                if( annotateNonPowerSymbols || annotatePowerSymbols )
                {
                    // Annotation will remove this from selection, but we add it back later
                    m_selectionTool->AddItemToSel( sheet );

                    NULL_REPORTER reporter;

                    if( annotateNonPowerSymbols )
                    {
                        m_frame->AnnotateSymbols( &c, ANNOTATE_SELECTION,
                                                  (ANNOTATE_ORDER_T) schSettings.m_AnnotateSortOrder,
                                                  (ANNOTATE_ALGO_T) schSettings.m_AnnotateMethod, true, /* recursive */
                                                  schSettings.m_AnnotateStartNum, true,                 /* reset */
                                                  false,                                                /* regroup */
                                                  false,                                                /* repair */
                                                  reporter, SYMBOL_FILTER_NON_POWER );
                    }

                    if( annotatePowerSymbols )
                    {
                        m_selectionTool->AddItemToSel( sheet );

                        m_frame->AnnotateSymbols( &c, ANNOTATE_SELECTION,
                                                  (ANNOTATE_ORDER_T) schSettings.m_AnnotateSortOrder,
                                                  (ANNOTATE_ALGO_T) schSettings.m_AnnotateMethod, true, /* recursive */
                                                  schSettings.m_AnnotateStartNum, true,                 /* reset */
                                                  false,                                                /* regroup */
                                                  false,                                                /* repair */
                                                  reporter, SYMBOL_FILTER_POWER );
                    }
                }

                if( isDrawSheetFromDesignBlock && cfg->m_DesignBlockChooserPanel.place_as_group )
                {
                    SCH_SCREEN* screen = m_frame->GetScreen();

                    sheetGroup = new SCH_GROUP( screen );
                    sheetGroup->SetName( UniqueGroupName( screen, designBlock->GetLibId().GetLibItemName() ) );
                    sheetGroup->SetDesignBlockLibId( designBlock->GetLibId() );
                    c.Add( sheetGroup, screen );
                    c.Modify( sheet, screen, RECURSE_MODE::NO_RECURSE );
                    sheetGroup->AddItem( sheet );
                }

                c.Push( isDrawSheetCopy ? "Import Sheet Copy" : "Draw Sheet" );

                if( sheetGroup )
                    m_selectionTool->AddItemToSel( sheetGroup );
                else
                    m_selectionTool->AddItemToSel( sheet );

                if( ( isDrawSheetCopy || isDrawSheetFromDesignBlock )
                    && !cfg->m_DesignBlockChooserPanel.repeated_placement )
                {
                    m_frame->PopTool( aEvent );
                    break;
                }
            }
            else
            {
                m_view->ClearPreview();
                delete sheet;
            }

            sheet = nullptr;
        }
        else if( evt->IsAction( &ACTIONS::duplicate )
                || evt->IsAction( &SCH_ACTIONS::repeatDrawItem )
                || evt->IsAction( &ACTIONS::paste ) )
        {
            if( sheet )
            {
                wxBell();
                continue;
            }

            // Exit.  The duplicate/repeat/paste will run in its own loop.
            m_frame->PopTool( aEvent );
            evt->SetPassEvent();
            break;
        }
        else if( sheet && ( evt->IsAction( &ACTIONS::refreshPreview ) || evt->IsMotion()
                           || evt->IsDrag( BUT_LEFT ) ) )
        {
            sizeSheet( sheet, cursorPos );
            m_view->ClearPreview();
            m_view->AddToPreview( sheet->Clone() );
            m_frame->SetMsgPanel( sheet );
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            // Warp after context menu only if dragging...
            if( !sheet )
                m_toolMgr->VetoContextMenuMouseWarp();

            m_menu->ShowContextMenu( m_selectionTool->GetSelection() );
        }
        else if( sheet && evt->IsAction( &ACTIONS::redo ) )
        {
            wxBell();
        }
        else
        {
            evt->SetPassEvent();
        }

        // Enable autopanning and cursor capture only when there is a sheet to be placed
        getViewControls()->SetAutoPan( sheet != nullptr );
        getViewControls()->CaptureCursor( sheet != nullptr );
    }

    getViewControls()->SetAutoPan( false );
    getViewControls()->CaptureCursor( false );
    m_frame->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );

    return 0;
}


void SCH_DRAWING_TOOLS::sizeSheet( SCH_SHEET* aSheet, const VECTOR2I& aPos )
{
    VECTOR2I pos = aSheet->GetPosition();
    VECTOR2I size = aPos - pos;

    size.x = std::max( size.x, schIUScale.MilsToIU( MIN_SHEET_WIDTH ) );
    size.y = std::max( size.y, schIUScale.MilsToIU( MIN_SHEET_HEIGHT ) );

    VECTOR2I grid = m_frame->GetNearestGridPosition( pos + size );
    aSheet->Resize( VECTOR2I( grid.x - pos.x, grid.y - pos.y ) );
}


int SCH_DRAWING_TOOLS::doSyncSheetsPins( std::list<SCH_SHEET_PATH> sheetPaths,
                                         SCH_SHEET* aInitialSheet )
{
    if( !sheetPaths.size() )
        return 0;

    m_dialogSyncSheetPin = std::make_unique<DIALOG_SYNC_SHEET_PINS>(
            m_frame, std::move( sheetPaths ),
            std::make_shared<SHEET_SYNCHRONIZATION_AGENT>(
                    [&]( EDA_ITEM* aItem, SCH_SHEET_PATH aPath,
                         SHEET_SYNCHRONIZATION_AGENT::MODIFICATION const& aModify )
                    {
                        SCH_COMMIT commit( m_toolMgr );

                        if( auto pin = dynamic_cast<SCH_SHEET_PIN*>( aItem ) )
                        {
                            commit.Modify( pin->GetParent(), aPath.LastScreen() );
                            aModify();
                            commit.Push( _( "Modify sheet pin" ) );
                        }
                        else
                        {
                            commit.Modify( aItem, aPath.LastScreen() );
                            aModify();
                            commit.Push( _( "Modify schematic item" ) );
                        }

                        updateItem( aItem, true );
                        m_frame->OnModify();
                    },
                    [&]( EDA_ITEM* aItem, SCH_SHEET_PATH aPath )
                    {
                        m_frame->GetToolManager()->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet, &aPath );
                        SCH_SELECTION_TOOL* selectionTool = m_toolMgr->GetTool<SCH_SELECTION_TOOL>();
                        selectionTool->UnbrightenItem( aItem );
                        selectionTool->AddItemToSel( aItem, true );
                        m_toolMgr->RunAction( ACTIONS::doDelete );
                    },
                    [&]( SCH_SHEET* aItem, SCH_SHEET_PATH aPath,
                         SHEET_SYNCHRONIZATION_AGENT::SHEET_SYNCHRONIZATION_PLACEMENT aOp,
                         std::set<EDA_ITEM*> aTemplates )
                    {
                        switch( aOp )
                        {
                        case SHEET_SYNCHRONIZATION_AGENT::PLACE_HIERLABEL:
                        {
                            SCH_SHEET* sheet = static_cast<SCH_SHEET*>( aItem );
                            m_dialogSyncSheetPin->Hide();
                            m_dialogSyncSheetPin->PreparePlacementTemplate(
                                    sheet, DIALOG_SYNC_SHEET_PINS::PlaceItemKind::HIERLABEL, aTemplates );
                            m_frame->GetToolManager()->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet, &aPath );
                            m_toolMgr->RunAction( SCH_ACTIONS::placeHierLabel );
                            break;
                        }
                        case SHEET_SYNCHRONIZATION_AGENT::PLACE_SHEET_PIN:
                        {
                            SCH_SHEET* sheet = static_cast<SCH_SHEET*>( aItem );
                            m_dialogSyncSheetPin->Hide();
                            m_dialogSyncSheetPin->PreparePlacementTemplate(
                                    sheet, DIALOG_SYNC_SHEET_PINS::PlaceItemKind::SHEET_PIN, aTemplates );
                            m_frame->GetToolManager()->RunAction<SCH_SHEET_PATH*>( SCH_ACTIONS::changeSheet, &aPath );
                            m_toolMgr->GetTool<SCH_SELECTION_TOOL>()->SyncSelection( {}, nullptr, { sheet } );
                            m_toolMgr->RunAction( SCH_ACTIONS::placeSheetPin );
                            break;
                        }
                        }
                    },
                    m_toolMgr, m_frame ),
            aInitialSheet );
    m_dialogSyncSheetPin->Show( true );
    return 0;
}


int SCH_DRAWING_TOOLS::SyncSheetsPins( const TOOL_EVENT& aEvent )
{
    SCH_SHEET* sheet = dynamic_cast<SCH_SHEET*>( m_selectionTool->GetSelection().Front() );

    if( !sheet )
    {
        VECTOR2I cursorPos =  getViewControls()->GetMousePosition();

        if( EDA_ITEM* i = nullptr; static_cast<void>(m_selectionTool->SelectPoint( cursorPos, { SCH_SHEET_T }, &i ) ) , i != nullptr )
        {
            sheet = dynamic_cast<SCH_SHEET*>( i );
        }
    }

    if ( sheet )
    {
        SCH_SHEET_PATH current = m_frame->GetCurrentSheet();
        current.push_back( sheet );
        return doSyncSheetsPins( { current } );
    }

    return 0;
}


int SCH_DRAWING_TOOLS::AutoPlaceAllSheetPins( const TOOL_EVENT& aEvent )
{
    if( m_inDrawingTool )
        return 0;

    REENTRANCY_GUARD guard( &m_inDrawingTool );

    SCH_SHEET* sheet = dynamic_cast<SCH_SHEET*>( m_selectionTool->GetSelection().Front() );

    if( !sheet )
        return 0;

    std::vector<SCH_HIERLABEL*> labels = importHierLabels( sheet );

    if( labels.empty() )
    {
        m_frame->PushTool( aEvent );
        m_statusPopup = std::make_unique<STATUS_TEXT_POPUP>( m_frame );
        m_statusPopup->SetText( _( "No new hierarchical labels found." ) );
        m_statusPopup->Move( KIPLATFORM::UI::GetMousePosition() + wxPoint( 20, 20 ) );
        m_statusPopup->PopupFor( 2000 );
        m_frame->PopTool( aEvent );
        m_toolMgr->RunAction( ACTIONS::selectionClear );
        m_view->ClearPreview();
        return 0;
    }

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    SCH_COMMIT commit( m_toolMgr );
    commit.Modify( sheet, m_frame->GetScreen() );

    // Vertical pitch big enough to keep pin text from touching, snapped to grid.
    const int grid = schIUScale.MilsToIU( 50 );
    int       textSize = sheet->Schematic()->Settings().m_DefaultTextSize;
    int       pitch = std::max( KiROUND( textSize * 2.0 ), schIUScale.MilsToIU( 100 ) );
    pitch = KiROUND( (double) pitch / grid ) * grid;

    const int margin = pitch;
    int       leftX = sheet->GetPosition().x;
    int       rightX = sheet->GetPosition().x + sheet->GetSize().x;
    int       topY = sheet->GetPosition().y;

    // Stack new pins below whatever is already on each edge, without moving it.
    int leftY = topY + margin - pitch;
    int rightY = topY + margin - pitch;

    for( SCH_SHEET_PIN* pin : sheet->GetPins() )
    {
        if( pin->GetSide() == SHEET_SIDE::RIGHT )
            rightY = std::max( rightY, pin->GetPosition().y );
        else if( pin->GetSide() == SHEET_SIDE::LEFT )
            leftY = std::max( leftY, pin->GetPosition().y );
    }

    // New pins: outputs on the right edge, everything else on the left.
    std::vector<SCH_HIERLABEL*> leftLabels;
    std::vector<SCH_HIERLABEL*> rightLabels;

    for( SCH_HIERLABEL* label : labels )
    {
        if( label->GetShape() == LABEL_FLAG_SHAPE::L_OUTPUT )
            rightLabels.push_back( label );
        else
            leftLabels.push_back( label );
    }

    auto byText = []( const SCH_HIERLABEL* a, const SCH_HIERLABEL* b )
    {
        return a->GetText() < b->GetText();
    };

    std::sort( leftLabels.begin(), leftLabels.end(), byText );
    std::sort( rightLabels.begin(), rightLabels.end(), byText );

    // Grow the sheet if the new pins would run past the bottom edge.
    int botLeft = leftY + (int) leftLabels.size() * pitch;
    int botRight = rightY + (int) rightLabels.size() * pitch;
    int needBot = std::max( botLeft, botRight ) + margin;

    if( needBot > topY + sheet->GetSize().y )
        sheet->SetSize( VECTOR2I( sheet->GetSize().x, needBot - topY ) );

    auto placeColumn = [&]( std::vector<SCH_HIERLABEL*>& aLabels, int aX, int aStartY )
    {
        int y = KiROUND( (double) aStartY / grid ) * grid;

        for( SCH_HIERLABEL* label : aLabels )
        {
            y += pitch;

            SCH_SHEET_PIN* pin = createNewSheetPinFromLabel( sheet, VECTOR2I( aX, y ), label );
            pin->ClearFlags( IS_NEW | IS_MOVING );
            sheet->AddPin( pin );
            pin->AutoplaceFields( m_frame->GetScreen(), AUTOPLACE_AUTO );
        }
    };

    placeColumn( leftLabels, leftX, leftY );
    placeColumn( rightLabels, rightX, rightY );

    commit.Push( _( "Auto-place Sheet Pins" ) );
    return 0;
}


int SCH_DRAWING_TOOLS::SyncAllSheetsPins( const TOOL_EVENT& aEvent )
{
    static const std::function<void( std::list<SCH_SHEET_PATH>&, SCH_SCREEN*, std::set<SCH_SCREEN*>&,
                                     SCH_SHEET_PATH const& )> getSheetChildren =
            []( std::list<SCH_SHEET_PATH>& aPaths, SCH_SCREEN* aScene, std::set<SCH_SCREEN*>& aVisited,
                SCH_SHEET_PATH const& aCurPath )
            {
                if( ! aScene || aVisited.find(aScene) != aVisited.end() )
                    return ;

                std::vector<SCH_ITEM*> sheetChildren;
                aScene->GetSheets( &sheetChildren );
                aVisited.insert( aScene );

                for( SCH_ITEM* child : sheetChildren )
                {
                    SCH_SHEET_PATH cp = aCurPath;
                    SCH_SHEET* sheet = static_cast<SCH_SHEET*>( child );
                    cp.push_back( sheet );
                    aPaths.push_back( cp );
                    getSheetChildren( aPaths, sheet->GetScreen(), aVisited, cp );
                }
            };

    std::list<SCH_SHEET_PATH> sheetPaths;
    std::set<SCH_SCREEN*> visited;

    // Build sheet paths for each top-level sheet (don't include virtual root in paths)
    std::vector<SCH_SHEET*> topLevelSheets = m_frame->Schematic().GetTopLevelSheets();

    for( SCH_SHEET* topSheet : topLevelSheets )
    {
        if( topSheet && topSheet->GetScreen() )
        {
            SCH_SHEET_PATH current;
            current.push_back( topSheet );
            getSheetChildren( sheetPaths, topSheet->GetScreen(), visited, current );
        }
    }

    if( sheetPaths.size() == 0 )
    {
        m_frame->ShowInfoBarMsg( _( "No sub schematic found in the current project" ) );
        return 0;
    }

    // If a sheet is currently selected, pre-select its tab in the dialog
    SCH_SHEET* selectedSheet = dynamic_cast<SCH_SHEET*>( m_selectionTool->GetSelection().Front() );

    return doSyncSheetsPins( std::move( sheetPaths ), selectedSheet );
}

SCH_HIERLABEL* SCH_DRAWING_TOOLS::importHierLabel( SCH_SHEET* aSheet )
{
    if( !aSheet->GetScreen() )
        return nullptr;

    std::vector<SCH_HIERLABEL*> labels;

    for( EDA_ITEM* item : aSheet->GetScreen()->Items().OfType( SCH_HIER_LABEL_T ) )
    {
        SCH_HIERLABEL* label = static_cast<SCH_HIERLABEL*>( item );
        labels.push_back( label );
    }

    std::sort( labels.begin(), labels.end(),
               []( const SCH_HIERLABEL* label1, const SCH_HIERLABEL* label2 )
               {
                   return StrNumCmp( label1->GetText(), label2->GetText(), true ) < 0;
               } );

    for( SCH_HIERLABEL* label : labels )
    {
        if( !aSheet->HasPin( label->GetText() ) )
            return label;
    }

    return nullptr;
}


std::vector<SCH_HIERLABEL*> SCH_DRAWING_TOOLS::importHierLabels( SCH_SHEET* aSheet )
{
    if( !aSheet->GetScreen() )
        return {};

    std::vector<SCH_HIERLABEL*> labels;

    for( EDA_ITEM* item : aSheet->GetScreen()->Items().OfType( SCH_HIER_LABEL_T ) )
    {
        SCH_HIERLABEL* label = static_cast<SCH_HIERLABEL*>( item );

        if( !aSheet->HasPin( label->GetText() ) )
            labels.push_back( label );
    }

    return labels;
}


void SCH_DRAWING_TOOLS::setTransitions()
{
    // clang-format off
    Go( &SCH_DRAWING_TOOLS::PlaceSymbol,           SCH_ACTIONS::placeSymbol.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceSymbol,           placeNativeSymbol.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePower.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceSymbol,           SCH_ACTIONS::placePowerLibrary.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerGND.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerVCC.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePower3V3.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePower5V.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePower12V.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerNeg5V.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerArrow.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerWave.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerBar.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerCircle.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerSignalGND.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerEarth.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceDirectPower,      SCH_ACTIONS::placePowerFlag.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceNextSymbolUnit,   SCH_ACTIONS::placeNextSymbolUnit.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::SingleClickPlace,      SCH_ACTIONS::placeNoConnect.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::SingleClickPlace,      SCH_ACTIONS::placeJunction.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::SingleClickPlace,      SCH_ACTIONS::placeBusWireEntry.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::SingleClickPlace,      SCH_ACTIONS::placeDiffPairDirective.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::TwoClickPlace,         SCH_ACTIONS::placeLabel.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::TwoClickPlace,         SCH_ACTIONS::placeClassLabel.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::TwoClickPlace,         SCH_ACTIONS::placeHierLabel.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::TwoClickPlace,         SCH_ACTIONS::placeGlobalLabel.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawSheet,             SCH_ACTIONS::drawSheet.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawSheet,             SCH_ACTIONS::drawSheetFromFile.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawSheet,             SCH_ACTIONS::drawSheetFromDesignBlock.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::TwoClickPlace,         SCH_ACTIONS::placeSheetPin.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::ImportSheet,           SCH_ACTIONS::placeDesignBlock.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::ImportSheet,           SCH_ACTIONS::importSheet.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::TwoClickPlace,         SCH_ACTIONS::placeSchematicText.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawShape,             SCH_ACTIONS::drawRectangle.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawShape,             SCH_ACTIONS::drawCircle.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawShape,             SCH_ACTIONS::drawArc.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawShape,             SCH_ACTIONS::drawBezier.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawShape,             SCH_ACTIONS::drawTextBox.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawRuleArea,          SCH_ACTIONS::drawRuleArea.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::DrawTable,             SCH_ACTIONS::drawTable.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::PlaceImage,            SCH_ACTIONS::placeImage.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::ImportGraphics,        SCH_ACTIONS::importGraphics.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::ImportGraphics,        SCH_ACTIONS::ddImportGraphics.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::SyncSheetsPins,        SCH_ACTIONS::syncSheetPins.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::SyncAllSheetsPins,     SCH_ACTIONS::syncAllSheetsPins.MakeEvent() );
    Go( &SCH_DRAWING_TOOLS::AutoPlaceAllSheetPins, SCH_ACTIONS::autoplaceAllSheetPins.MakeEvent() );
    // clang-format on
}
