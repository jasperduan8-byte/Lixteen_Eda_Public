/*
 * Lixteen EDA — Pro Schematic Editing Actions.
 * Implements modular SCH_EDIT_TOOL handlers:
 *   - LixteenShiftDragClone       : Shift+Left-Drag instant clone with auto-increment & wire auto-cut
 *   - LixteenSmartPaste           : Smart Paste (Ctrl+Shift+V) multiline signal -> label/stub array
 *   - LixteenAutoConnectMultiPins : Multi-Pin Auto-Connect (zero-crossing orthogonal Z-channels)
 *   - LixteenDeleteHealWire       : Delete & Heal Wire (Shift+Del) for 2-pin inline parts
 *   - LixteenQuietAnnotate        : Quiet Annotate (Alt+A) fill '?' without modal dialog
 *   - LixteenPageAnnotate         : Page*100 Annotate (R101, R201...)
 *   - LixteenSmartFieldAutoTidy   : Collision-Aware Horizontal Ref/Value Auto-Tidy (Alt+T)
 *   - LixteenGlobalRenameNet      : Global / Sheet Net Rename (Alt+N / Context Menu)
 *   - LixteenFlipPolarity         : 180-deg quick polarity flip (Shift+F) preserving horizontal text
 *   - LixteenStepStdValue         : E24 standard R/C/L value step up/down (Ctrl+Up / Ctrl+Down)
 *   - LixteenFormatBrush          : Component Property Format Brush (Shift+C: Value/Footprint/DNP)
 */

#include <tools/sch_edit_tool.h>
#include <tools/sch_actions.h>
#include <tools/sch_line_wire_bus_tool.h>
#include <tools/sch_lixteen_pro_helpers.h>
#include <tools/sch_lixteen_pro_ui.h>
#include <tools/sch_selection_tool.h>
#include <tools/ee_grid_helper.h>

#include <lixteen/cad/sch_pro_ops.h>
#include <lixteen/library/parts_database.h>

#include <eeschema_settings.h>
#include <reporter.h>
#include <sch_commit.h>
#include <sch_draw_panel.h>
#include <sch_edit_frame.h>
#include <sch_group.h>
#include <sch_label.h>
#include <sch_line.h>
#include <sch_pin.h>
#include <sch_reference_list.h>
#include <sch_screen.h>
#include <sch_symbol.h>
#include <schematic.h>
#include <string_utils.h>
#include <tool/tool_manager.h>
#include <view/view.h>
#include <view/view_controls.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace
{

struct FormatBrushState
{
    bool        has_data = false;
    wxString    source_ref;
    wxString    value;
    wxString    footprint;
    bool        dnp = false;
    std::string lcsc;
    std::string mpn;
    std::string manufacturer;
    std::string specs;
    std::string part_id;
    std::string voltage;
    std::string tolerance;
};

FormatBrushState& BrushState()
{
    static FormatBrushState s_brush;
    return s_brush;
}

std::string ProWxToUtf8( const wxString& aStr )
{
    const wxScopedCharBuffer u = aStr.ToUTF8();
    return u ? std::string( u.data(), u.length() ) : std::string();
}

std::string NormProFieldKey( const std::string& aRaw )
{
    std::string out;
    out.reserve( aRaw.size() );
    for( unsigned char ch : aRaw )
    {
        if( ch == ' ' || ch == '_' || ch == '-' || ch == '#' )
            continue;
        out.push_back( static_cast<char>( std::tolower( ch ) ) );
    }
    return out;
}

void ExtractSymbolSkuAttrs( const SCH_SYMBOL* aSym,
                            std::string&      aLcsc,
                            std::string&      aMpn,
                            std::string&      aMfr,
                            std::string&      aSpecs,
                            std::string&      aPartId,
                            std::string&      aVoltage,
                            std::string&      aTolerance )
{
    aLcsc.clear();
    aMpn.clear();
    aMfr.clear();
    aSpecs.clear();
    aPartId.clear();
    aVoltage.clear();
    aTolerance.clear();
    if( !aSym )
        return;

    for( const SCH_FIELD& fld : aSym->GetFields() )
    {
        if( fld.GetId() != FIELD_T::USER )
            continue;
        const std::string k = NormProFieldKey( ProWxToUtf8( fld.GetName() ) );
        const std::string v = ProWxToUtf8( fld.GetText() );
        if( v.empty() )
            continue;
        if( aLcsc.empty() && ( k == "lcsc" || k == "lcscpart" || k == "jlc" || k == "jlcpart" || k == "supplierpart" || k == "立创编号" || k == "立创商城编号" ) )
            aLcsc = v;
        else if( aMpn.empty() && ( k == "mpn" || k == "manufacturerpartnumber" || k == "manufacturerpart" || k == "partnumber" || k == "mfrpart" || k == "mfrpn" || k == "厂家料号" || k == "料号" || k == "型号" ) )
            aMpn = v;
        else if( aMfr.empty() && ( k == "manufacturer" || k == "mfr" || k == "mfg" || k == "vendor" || k == "brand" || k == "制造商" || k == "厂商" || k == "厂家" || k == "品牌" ) )
            aMfr = v;
        else if( aSpecs.empty() && ( k == "specs" || k == "specification" || k == "规格" || k == "参数" ) )
            aSpecs = v;
        else if( aPartId.empty() && ( k == "partid" || k == "lixteenpartid" ) )
            aPartId = v;
        else if( aVoltage.empty() && ( k == "voltage" || k == "ratedvoltage" || k == "耐压" || k == "额定电压" || k == "工作电压" ) )
            aVoltage = v;
        else if( aTolerance.empty() && ( k == "tolerance" || k == "dielectric" || k == "精度" || k == "材质" || k == "精度/材质" ) )
            aTolerance = v;
    }
}

void WriteOrClearSymbolSkuFieldGroup( SCH_SYMBOL*                                    aSym,
                                      const char*                                    aCanonicalName,
                                      const std::string&                             aVal,
                                      const std::function<bool(const std::string&)>& aMatcher )
{
    if( !aSym )
        return;
    bool updatedFirst = false;
    for( SCH_FIELD& fld : aSym->GetFields() )
    {
        if( fld.GetId() != FIELD_T::USER )
            continue;
        const std::string k = NormProFieldKey( ProWxToUtf8( fld.GetName() ) );
        if( aMatcher( k ) )
        {
            if( !updatedFirst )
            {
                fld.SetText( wxString::FromUTF8( aVal ) );
                updatedFirst = true;
            }
            else
            {
                fld.SetText( wxEmptyString );
            }
        }
    }
    if( !updatedFirst && !aVal.empty() )
    {
        SCH_FIELD nf( aSym, FIELD_T::USER, wxString::FromUTF8( aCanonicalName ) );
        nf.SetText( wxString::FromUTF8( aVal ) );
        nf.SetVisible( false );
        aSym->AddField( nf );
    }
}

void ReconcileProEditedSymbolSku( SCH_SYMBOL* aSym, const SCH_SHEET_PATH* aSheet )
{
    if( !aSym || aSym->IsPower() )
        return;

    lixteen::library::PartsDatabase::SkuReconcileInput in;
    if( aSheet )
        in.ref_prefix = ProWxToUtf8( aSym->GetRef( aSheet, false ) );
    if( in.ref_prefix.empty() )
        in.ref_prefix = ProWxToUtf8( aSym->GetLibId().Format() );
    if( const SCH_FIELD* vf = aSym->GetField( FIELD_T::VALUE ) )
        in.new_value = ProWxToUtf8( vf->GetText() );
    if( const SCH_FIELD* ff = aSym->GetField( FIELD_T::FOOTPRINT ) )
        in.new_footprint = ProWxToUtf8( ff->GetText() );

    std::string mfr, specs, partId;
    ExtractSymbolSkuAttrs( aSym, in.current_lcsc, in.current_mpn, mfr, specs, partId,
                           in.current_voltage, in.current_tolerance );

    const auto rec = lixteen::library::PartsDatabase::ActiveOrBuiltinInstance()
                         .ReconcileComponentSkuOnParamChange( in );

    auto isLcsc = []( const std::string& k ) {
        return k == "lcsc" || k == "lcscpart" || k == "jlc" || k == "jlcpart" || k == "supplierpart" || k == "立创编号" || k == "立创商城编号";
    };
    auto isMpn = []( const std::string& k ) {
        return k == "mpn" || k == "manufacturerpartnumber" || k == "manufacturerpart" || k == "partnumber" || k == "mfrpart" || k == "mfrpn" || k == "厂家料号" || k == "料号" || k == "型号";
    };
    auto isMfr = []( const std::string& k ) {
        return k == "manufacturer" || k == "mfr" || k == "mfg" || k == "vendor" || k == "brand" || k == "制造商" || k == "厂商" || k == "厂家" || k == "品牌";
    };
    auto isSpecs = []( const std::string& k ) {
        return k == "specs" || k == "specification" || k == "规格" || k == "参数";
    };
    auto isPartId = []( const std::string& k ) {
        return k == "partid" || k == "lixteenpartid";
    };

    if( rec.action == lixteen::library::PartsDatabase::SkuReconcileAction::AutoUpdatedSku )
    {
        WriteOrClearSymbolSkuFieldGroup( aSym, "LCSC", rec.lcsc, isLcsc );
        WriteOrClearSymbolSkuFieldGroup( aSym, "MPN", rec.mpn, isMpn );
        WriteOrClearSymbolSkuFieldGroup( aSym, "Manufacturer", rec.manufacturer, isMfr );
        WriteOrClearSymbolSkuFieldGroup( aSym, "Specs", rec.specs, isSpecs );
        WriteOrClearSymbolSkuFieldGroup( aSym, "PartID", rec.part_id, isPartId );
    }
    else if( rec.action == lixteen::library::PartsDatabase::SkuReconcileAction::ClearStaleSku )
    {
        WriteOrClearSymbolSkuFieldGroup( aSym, "LCSC", "", isLcsc );
        WriteOrClearSymbolSkuFieldGroup( aSym, "MPN", "", isMpn );
        WriteOrClearSymbolSkuFieldGroup( aSym, "Manufacturer", "", isMfr );
        WriteOrClearSymbolSkuFieldGroup( aSym, "Specs", "", isSpecs );
        WriteOrClearSymbolSkuFieldGroup( aSym, "PartID", "", isPartId );
    }
}

}  // namespace


int SCH_EDIT_TOOL::LixteenShiftDragClone( const TOOL_EVENT& aEvent )
{
    SCH_SELECTION& origSel = m_selectionTool->RequestSelection( SCH_COLLECTOR::MovableItems );
    if( origSel.Empty() )
        return 0;

    SCH_SCREEN* screen = m_frame->GetScreen();
    if( !screen )
        return 0;

    std::vector<SCH_ITEM*> sourceItems;
    sourceItems.reserve( origSel.GetSize() );
    for( EDA_ITEM* edaIt : origSel )
    {
        if( SCH_ITEM* schIt = dynamic_cast<SCH_ITEM*>( edaIt ) )
        {
            if( schIt->GetParent() && schIt->GetParent()->IsSelected() )
                continue;
            sourceItems.push_back( schIt );
        }
    }

    if( sourceItems.empty() )
        return 0;

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    SCH_COMMIT            commit( m_toolMgr );
    std::vector<EDA_ITEM*> clonedItems;
    bool                  hasNonPowerSymbol = false;

    for( SCH_ITEM* src : sourceItems )
    {
        SCH_ITEM* dup = src->Duplicate( IGNORE_PARENT_GROUP );
        if( !dup )
            continue;

        dup->SetParent( screen );
        dup->SetFlags( IS_NEW | IS_PASTED );

        if( dup->Type() == SCH_LINE_T )
            dup->SetFlags( STARTPOINT | ENDPOINT );

        if( SCH_LABEL_BASE* lbl = dynamic_cast<SCH_LABEL_BASE*>( dup ) )
        {
            if( sourceItems.size() == 1 )
            {
                const wxString curTxt  = UnescapeString( lbl->GetText() );
                const wxString nextTxt = lixteen::sch_ui::SmartNextLabelName( curTxt );
                if( !nextTxt.IsEmpty() )
                    lbl->SetText( EscapeString( nextTxt, CTX_NETNAME ) );
            }
        }
        else if( dup->Type() == SCH_SYMBOL_T )
        {
            auto* sym = static_cast<SCH_SYMBOL*>( dup );
            if( !sym->IsPower() )
            {
                hasNonPowerSymbol = true;
                if( m_frame->eeconfig()->m_AnnotatePanel.automatic )
                    sym->ClearAnnotation( nullptr, false );
            }
        }

        m_frame->AddToScreen( dup, screen );
        commit.Added( dup, screen );
        clonedItems.push_back( dup );
    }

    if( clonedItems.empty() )
        return 0;

    EDA_ITEMS selList( clonedItems.begin(), clonedItems.end() );
    m_toolMgr->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &selList );

    if( hasNonPowerSymbol && m_frame->eeconfig()->m_AnnotatePanel.automatic )
    {
        SCHEMATIC_SETTINGS& projSettings = m_frame->Schematic().Settings();
        NULL_REPORTER       reporter;
        m_frame->AnnotateSymbols( &commit, ANNOTATE_SELECTION,
                                  static_cast<ANNOTATE_ORDER_T>( projSettings.m_AnnotateSortOrder ),
                                  static_cast<ANNOTATE_ALGO_T>( projSettings.m_AnnotateMethod ),
                                  true, projSettings.m_AnnotateStartNum,
                                  false, false, false, reporter, SYMBOL_FILTER_NON_POWER );

        // AnnotateSymbols clears selection — restore cloned items for immediate move!
        m_toolMgr->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &selList );
    }

    // Anchor move reference point at drag origin (or first item position) for silky 1:1 follow
    SCH_SELECTION& activeSel = m_selectionTool->GetSelection();
    if( aEvent.HasPosition() )
        activeSel.SetReferencePoint( VECTOR2I( aEvent.Position() ) );
    else if( !clonedItems.empty() )
        activeSel.SetReferencePoint( clonedItems[0]->GetPosition() );

    m_frame->SetStatusText(
            wxString::FromUTF8( "Shift+拖拽克隆：已自动递增位号/标号 · 拖至导线上松手自动切入串联（Esc 取消）" ) );

    if( m_toolMgr->RunSynchronousAction( SCH_ACTIONS::move, &commit ) )
    {
        commit.Push( wxString::FromUTF8( "Shift+拖拽快速克隆" ) );
        m_frame->RefreshNetNavigator();
    }
    else
    {
        commit.Revert();
    }

    getView()->ClearPreview();
    return 0;
}


int SCH_EDIT_TOOL::LixteenSmartPaste( const TOOL_EVENT& aEvent )
{
    SCH_SCREEN* screen = m_frame->GetScreen();
    if( !screen )
        return 0;

    lixteen::sch_ui::SmartPasteDialogResult dlgRes;
    RunMainStack( [&]() { dlgRes = lixteen::sch_ui::ShowSmartPasteDialog( m_frame ); } );

    if( !dlgRes.confirmed || dlgRes.signals.empty() )
        return 0;

    EE_GRID_HELPER grid( m_toolMgr );
    VECTOR2I       origin = getViewControls()->GetCursorPosition( true );
    origin = grid.Align( origin, GRID_HELPER_GRIDS::GRID_CONNECTABLE );

    const auto planned = lixteen::cad::PlanSmartPasteArray(
            dlgRes.signals, { origin.x, origin.y }, dlgRes.options );
    if( planned.empty() )
        return 0;

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    SCH_COMMIT            commit( m_toolMgr );
    SCHEMATIC_SETTINGS&   settings = m_frame->Schematic().Settings();
    std::vector<EDA_ITEM*> created;

    for( const auto& p : planned )
    {
        if( p.has_wire )
        {
            auto* w = new SCH_LINE(
                    VECTOR2I( static_cast<int>( p.wire_start.x ), static_cast<int>( p.wire_start.y ) ),
                    LAYER_WIRE );
            w->SetEndPoint( VECTOR2I( static_cast<int>( p.wire_end.x ), static_cast<int>( p.wire_end.y ) ) );
            w->SetParent( &m_frame->Schematic() );
            w->SetFlags( IS_NEW | IS_PASTED | STARTPOINT | ENDPOINT );
            m_frame->AddToScreen( w, screen );
            commit.Added( w, screen );
            created.push_back( w );
        }

        auto* lbl = new SCH_LABEL(
                VECTOR2I( static_cast<int>( p.label_pos.x ), static_cast<int>( p.label_pos.y ) ) );
        lbl->SetParent( screen );
        lbl->SetTextSize( VECTOR2I( settings.m_DefaultTextSize, settings.m_DefaultTextSize ) );
        lbl->SetText( EscapeString( wxString::FromUTF8( p.net_name ), CTX_NETNAME ) );
        switch( p.label_spin_style )
        {
        case 1:  lbl->SetSpinStyle( SPIN_STYLE::UP ); break;
        case 2:  lbl->SetSpinStyle( SPIN_STYLE::LEFT ); break;
        case 3:  lbl->SetSpinStyle( SPIN_STYLE::BOTTOM ); break;
        default: lbl->SetSpinStyle( SPIN_STYLE::RIGHT ); break;
        }
        lbl->SetFlags( IS_NEW | IS_PASTED );
        m_frame->AddToScreen( lbl, screen );
        commit.Added( lbl, screen );
        created.push_back( lbl );
    }

    EDA_ITEMS selList( created.begin(), created.end() );
    m_toolMgr->RunAction<EDA_ITEMS*>( ACTIONS::selectItems, &selList );
    m_selectionTool->GetSelection().SetReferencePoint( origin );

    m_frame->SetStatusText( wxString::Format(
            wxString::FromUTF8( "智能粘贴阵列：%zu 个全局网络已就绪 · 移动对准引脚单击放置（Esc 取消）" ),
            planned.size() ) );

    if( m_toolMgr->RunSynchronousAction( SCH_ACTIONS::move, &commit ) )
    {
        commit.Push( wxString::Format( wxString::FromUTF8( "智能粘贴 %zu 个网络标号" ), planned.size() ) );
        m_frame->RefreshNetNavigator();
    }
    else
    {
        commit.Revert();
    }

    getView()->ClearPreview();
    return 0;
}


int SCH_EDIT_TOOL::LixteenAutoConnectMultiPins( const TOOL_EVENT& aEvent )
{
    SCH_SCREEN* screen = m_frame->GetScreen();
    if( !screen )
        return 0;

    SCH_SELECTION& sel = m_selectionTool->GetSelection();
    std::vector<SCH_SYMBOL*> symbols;
    for( EDA_ITEM* it : sel )
    {
        if( it && it->Type() == SCH_SYMBOL_T )
        {
            auto* sym = static_cast<SCH_SYMBOL*>( it );
            if( !sym->IsPower() )
                symbols.push_back( sym );
        }
    }

    if( symbols.size() < 2 )
    {
        m_frame->SetStatusText(
                wxString::FromUTF8( "多引脚自动连线：请先框选至少 2 个相对摆放的器件，再执行 Ctrl+Alt+W" ) );
        return 0;
    }

    const SCH_SHEET_PATH                    sheetPath = m_frame->GetCurrentSheet();
    std::vector<lixteen::cad::AutoConnectPinInput> pinInputs;
    uint64_t ownerIdx = 1;

    for( SCH_SYMBOL* sym : symbols )
    {
        const uint64_t ownerId = ownerIdx++;
        for( SCH_PIN* pin : sym->GetPins( &sheetPath ) )
        {
            if( !pin || !pin->IsVisible() )
                continue;

            const VECTOR2I tip  = pin->GetPosition();
            VECTOR2I       outDir( 0, 0 );
            const bool     isBare = lixteen::sch_pro::FindBareUnconnectedPinAt(
                    m_frame, tip, nullptr, nullptr, &outDir );
            if( !isBare )
                continue;

            lixteen::cad::AutoConnectPinInput inp;
            inp.owner_id          = ownerId;
            inp.pin_number        = pin->GetNumber().ToUTF8().data();
            inp.pin_name          = pin->GetName().ToUTF8().data();
            inp.pos               = { tip.x, tip.y };
            inp.already_connected = false;

            if( outDir.x > 0 )      inp.outward_dir = lixteen::cad::PinOutwardDir::Right;
            else if( outDir.x < 0 ) inp.outward_dir = lixteen::cad::PinOutwardDir::Left;
            else if( outDir.y > 0 ) inp.outward_dir = lixteen::cad::PinOutwardDir::Down;
            else                    inp.outward_dir = lixteen::cad::PinOutwardDir::Up;

            pinInputs.push_back( std::move( inp ) );
        }
    }

    const auto plan = lixteen::cad::PlanMultiPinAutoConnect(
            pinInputs, schIUScale.MilsToIU( 100 ), schIUScale.MilsToIU( 100 ) );

    if( !plan.ok || plan.wires.empty() )
    {
        m_frame->SetStatusText(
                wxString::FromUTF8( "多引脚自动连线：未找到相对朝向的空闲引脚对（请确认两器件引脚面对面摆放）" ) );
        return 0;
    }

    SCH_COMMIT commit( m_toolMgr );
    for( const auto& w : plan.wires )
    {
        for( size_t i = 1; i < w.polyline.size(); ++i )
        {
            const auto& p0 = w.polyline[i - 1];
            const auto& p1 = w.polyline[i];
            if( p0 == p1 )
                continue;
            auto* seg = new SCH_LINE(
                    VECTOR2I( static_cast<int>( p0.x ), static_cast<int>( p0.y ) ), LAYER_WIRE );
            seg->SetEndPoint( VECTOR2I( static_cast<int>( p1.x ), static_cast<int>( p1.y ) ) );
            seg->SetParent( &m_frame->Schematic() );
            m_frame->AddToScreen( seg, screen );
            commit.Added( seg, screen );
        }
    }

    m_frame->Schematic().CleanUp( &commit );
    m_frame->RecalculateConnections( &commit, GLOBAL_CLEANUP );
    commit.Push( wxString::Format( wxString::FromUTF8( "多引脚自动正交连线 (%d 组)" ), plan.paired_count ) );
    m_frame->SetStatusText( wxString::Format(
            wxString::FromUTF8( "✓ 已自动完成 %d 对引脚的零交叉正交连线（单次 Ctrl+Z 可撤销）" ),
            plan.paired_count ) );
    m_frame->GetCanvas()->Refresh();
    return 0;
}


int SCH_EDIT_TOOL::LixteenDeleteHealWire( const TOOL_EVENT& aEvent )
{
    SCH_SCREEN* screen = m_frame->GetScreen();
    if( !screen )
        return 0;

    SCH_SELECTION& sel = m_selectionTool->RequestSelection( { SCH_SYMBOL_T } );
    if( sel.Empty() )
        return 0;

    std::vector<SCH_SYMBOL*> targets;
    for( EDA_ITEM* it : sel )
    {
        if( it && it->Type() == SCH_SYMBOL_T )
            targets.push_back( static_cast<SCH_SYMBOL*>( it ) );
    }

    if( targets.empty() )
        return 0;

    SCH_COMMIT           commit( m_toolMgr );
    const SCH_SHEET_PATH sheetPath   = m_frame->GetCurrentSheet();
    int                  healedCount = 0;

    m_toolMgr->RunAction( ACTIONS::selectionClear );

    for( SCH_SYMBOL* sym : targets )
    {
        const std::vector<VECTOR2I> pts = sym->GetConnectionPoints();

        std::optional<lixteen::cad::DeleteHealPlan> healPlan;
        std::unordered_map<uint64_t, SCH_LINE*>     wireMap;

        if( pts.size() == 2 && pts[0] != pts[1] )
        {
            std::vector<lixteen::cad::SchWireSegInput> wireInputs;
            std::vector<lixteen::cad::SchPointI>       dummyNodes;
            lixteen::sch_pro::CollectNearbyWiresAndNodesForTwoPin(
                    screen, &sheetPath, pts[0], pts[1], schIUScale.MilsToIU( 100 ),
                    sym, wireInputs, wireMap, dummyNodes );

            auto plan = lixteen::cad::PlanDeleteAndHealWire(
                    { pts[0].x, pts[0].y }, { pts[1].x, pts[1].y }, wireInputs );
            if( plan.can_heal )
                healPlan = std::move( plan );
        }

        // Remove the symbol itself
        m_frame->RemoveFromScreen( sym, screen );
        commit.Removed( sym, screen );

        // Seamlessly heal the underlying wire!
        if( healPlan && healPlan->can_heal )
        {
            STROKE_PARAMS strokeTemplate;
            bool          hasStroke = false;

            for( uint64_t remId : healPlan->remove_ids )
            {
                auto wit = wireMap.find( remId );
                if( wit != wireMap.end() && wit->second )
                {
                    if( !hasStroke )
                    {
                        strokeTemplate = wit->second->GetStroke();
                        hasStroke      = true;
                    }
                    m_frame->RemoveFromScreen( wit->second, screen );
                    commit.Removed( wit->second, screen );
                }
            }

            for( const auto& [sPt, ePt] : healPlan->add_segments )
            {
                auto* healed = new SCH_LINE(
                        VECTOR2I( static_cast<int>( sPt.x ), static_cast<int>( sPt.y ) ), LAYER_WIRE );
                healed->SetEndPoint( VECTOR2I( static_cast<int>( ePt.x ), static_cast<int>( ePt.y ) ) );
                healed->SetParent( &m_frame->Schematic() );
                if( hasStroke )
                    healed->SetStroke( strokeTemplate );
                m_frame->AddToScreen( healed, screen );
                commit.Added( healed, screen );
            }
            ++healedCount;
        }
    }

    m_frame->Schematic().CleanUp( &commit );
    m_frame->RecalculateConnections( &commit, GLOBAL_CLEANUP );
    commit.Push( wxString::FromUTF8( "删除器件并自动愈合导线" ) );
    m_frame->RefreshNetNavigator();
    m_frame->GetCanvas()->Refresh();

    m_frame->SetStatusText( wxString::Format(
            wxString::FromUTF8( "✓ 已删除 %zu 个器件，自动愈合 %d 处导线直通（单次 Ctrl+Z 可撤销）" ),
            targets.size(), healedCount ) );
    return 0;
}


int SCH_EDIT_TOOL::LixteenQuietAnnotate( const TOOL_EVENT& aEvent )
{
    SCH_COMMIT    commit( m_toolMgr );
    NULL_REPORTER reporter;

    // Quiet Annotate: fill all '?' unannotated symbols across entire schematic, zero modal!
    m_frame->AnnotateSymbols( &commit, ANNOTATE_ALL, SORT_BY_X_POSITION, INCREMENTAL_BY_REF,
                              true /* recursive */, 1, false /* keep existing */,
                              false, false, reporter, SYMBOL_FILTER_NON_POWER );

    if( !commit.Empty() )
    {
        commit.Push( wxString::FromUTF8( "静默快速补全位号 (?)" ) );
        m_frame->RefreshNetNavigator();
        m_frame->GetCanvas()->Refresh();
        m_frame->SetStatusText(
                wxString::FromUTF8( "✓ 已静默补全全工程所有未编号器件 (?)，原有位号 100% 保持不变" ) );
    }
    else
    {
        m_frame->SetStatusText(
                wxString::FromUTF8( "✓ 全工程所有器件位号均已完整，无需补全" ) );
    }
    return 0;
}


int SCH_EDIT_TOOL::LixteenPageAnnotate( const TOOL_EVENT& aEvent )
{
    SCH_COMMIT    commit( m_toolMgr );
    NULL_REPORTER reporter;

    // Page*100 Annotate: Sheet 1 -> R101.., Sheet 2 -> R201..
    m_frame->AnnotateSymbols( &commit, ANNOTATE_ALL, SORT_BY_X_POSITION, SHEET_NUMBER_X_100,
                              true /* recursive */, 1, true /* reset all to page*100 */,
                              false, false, reporter, SYMBOL_FILTER_NON_POWER );

    if( !commit.Empty() )
    {
        commit.Push( wxString::FromUTF8( "按页码×100 重排位号 (R101/R201)" ) );
        m_frame->RefreshNetNavigator();
        m_frame->GetCanvas()->Refresh();
        m_frame->SetStatusText(
                wxString::FromUTF8( "✓ 已按页码×100 (R101/R201...) 完成全工程重编号（单次 Ctrl+Z 可撤销）" ) );
    }
    return 0;
}


int SCH_EDIT_TOOL::LixteenSmartFieldAutoTidy( const TOOL_EVENT& aEvent )
{
    SCH_SCREEN* screen = m_frame->GetScreen();
    if( !screen )
        return 0;

    std::vector<SCH_SYMBOL*> targets;
    auto addTargetUnique = [&]( SCH_SYMBOL* aSym )
    {
        if( !aSym || aSym->IsPower() )
            return;
        if( std::find( targets.begin(), targets.end(), aSym ) == targets.end() )
            targets.push_back( aSym );
    };

    SCH_SELECTION& sel = m_selectionTool->GetSelection();
    for( EDA_ITEM* it : sel )
    {
        if( !it )
            continue;
        if( it->Type() == SCH_SYMBOL_T )
            addTargetUnique( static_cast<SCH_SYMBOL*>( it ) );
        else if( it->GetParent() && it->GetParent()->Type() == SCH_SYMBOL_T )
            addTargetUnique( static_cast<SCH_SYMBOL*>( it->GetParent() ) );
    }

    // If nothing selected, tidy every non-power symbol on the current sheet!
    if( targets.empty() )
    {
        for( SCH_ITEM* it : screen->Items().OfType( SCH_SYMBOL_T ) )
        {
            addTargetUnique( static_cast<SCH_SYMBOL*>( it ) );
        }
    }

    if( targets.empty() )
        return 0;

    const SCH_SHEET_PATH sheetPath = m_frame->GetCurrentSheet();
    SCH_COMMIT           commit( m_toolMgr );
    int                  tidiedCount = 0;

    for( SCH_SYMBOL* sym : targets )
    {
        SCH_FIELD* refField = sym->GetField( FIELD_T::REFERENCE );
        SCH_FIELD* valField = sym->GetField( FIELD_T::VALUE );
        if( !refField || !valField )
            continue;

        const BOX2I body = sym->GetBodyBoundingBox();

        lixteen::cad::SmartFieldTidyInput inp;
        inp.body_box = { body.GetLeft(), body.GetTop(), body.GetRight(), body.GetBottom() };

        const BOX2I refBB     = refField->GetBoundingBox();
        const BOX2I valBB     = valField->GetBoundingBox();
        const bool  refWasVert = refField->GetTextAngle().IsVertical();
        const bool  valWasVert = valField->GetTextAngle().IsVertical();
        if( refBB.GetWidth() > 0 && refBB.GetHeight() > 0 )
        {
            inp.ref_width_iu  = refWasVert ? refBB.GetHeight() : refBB.GetWidth();
            inp.ref_height_iu = refWasVert ? refBB.GetWidth()  : refBB.GetHeight();
        }
        if( valBB.GetWidth() > 0 && valBB.GetHeight() > 0 )
        {
            inp.val_width_iu  = valWasVert ? valBB.GetHeight() : valBB.GetWidth();
            inp.val_height_iu = valWasVert ? valBB.GetWidth()  : valBB.GetHeight();
        }

        for( SCH_PIN* pin : sym->GetPins( &sheetPath ) )
        {
            if( pin && pin->IsVisible() )
            {
                const VECTOR2I pp = pin->GetPosition();
                inp.pin_positions.push_back( { pp.x, pp.y } );
            }
        }

        // Extract exact graphical core box (excluding horizontal lead segments at pinY) for 2-pin passives
        // so Ref & Value flank capacitor plates / resistor zig-zags symmetrically ("C1 | | 4.7uF").
        if( inp.pin_positions.size() == 2
            && std::abs( inp.pin_positions[0].y - inp.pin_positions[1].y ) <= schIUScale.MilsToIU( 20 )
            && std::abs( inp.pin_positions[0].x - inp.pin_positions[1].x ) >= schIUScale.MilsToIU( 80 ) )
        {
            if( const LIB_SYMBOL* libSym = sym->GetLibSymbolRef().get() )
            {
                const int64_t   pinY      = ( inp.pin_positions[0].y + inp.pin_positions[1].y ) / 2;
                const VECTOR2I  symPos    = sym->GetPosition();
                const TRANSFORM symXf     = sym->GetTransform();
                const int       curUnit   = sym->GetUnit();
                const int       curStyle  = sym->GetBodyStyle();
                bool            hasCore   = false;
                BOX2I           coreAccum;

                for( const SCH_ITEM& drawRef : const_cast<LIB_SYMBOL*>( libSym )->GetDrawItems() )
                {
                    if( drawRef.Type() == SCH_PIN_T || drawRef.Type() == SCH_FIELD_T )
                        continue;
                    if( drawRef.GetUnit() != 0 && drawRef.GetUnit() != curUnit )
                        continue;
                    if( drawRef.GetBodyStyle() != 0 && drawRef.GetBodyStyle() != curStyle )
                        continue;

                    const BOX2I localBB = drawRef.GetBoundingBox();
                    const VECTOR2I c1 = symPos + symXf.TransformCoordinate( VECTOR2I( localBB.GetLeft(),  localBB.GetTop() ) );
                    const VECTOR2I c2 = symPos + symXf.TransformCoordinate( VECTOR2I( localBB.GetRight(), localBB.GetBottom() ) );
                    BOX2I worldBB( VECTOR2I( std::min( c1.x, c2.x ), std::min( c1.y, c2.y ) ),
                                   VECTOR2I( std::abs( c2.x - c1.x ), std::abs( c2.y - c1.y ) ) );

                    // Ignore collinear horizontal lead stub segments lying flat along pinY
                    if( std::abs( worldBB.GetTop() - pinY ) <= schIUScale.MilsToIU( 6 )
                        && std::abs( worldBB.GetBottom() - pinY ) <= schIUScale.MilsToIU( 6 ) )
                    {
                        continue;
                    }

                    if( !hasCore )
                    {
                        coreAccum = worldBB;
                        hasCore   = true;
                    }
                    else
                    {
                        coreAccum.Merge( worldBB );
                    }
                }

                if( hasCore && coreAccum.GetWidth() > 0 )
                {
                    inp.has_core_box = true;
                    inp.core_box     = { coreAccum.GetLeft(), coreAccum.GetTop(),
                                         coreAccum.GetRight(), coreAccum.GetBottom() };
                }
            }
        }

        BOX2I searchArea = body;
        searchArea.Inflate( schIUScale.MilsToIU( 350 ) );
        for( SCH_ITEM* obs : screen->Items().Overlapping( searchArea ) )
        {
            if( !obs || obs == sym || ( obs->GetEditFlags() & STRUCT_DELETED ) )
                continue;
            const KICAD_T ot = obs->Type();
            if( ot == SCH_LINE_T || ot == SCH_SYMBOL_T || ot == SCH_LABEL_T
                || ot == SCH_GLOBAL_LABEL_T || ot == SCH_HIER_LABEL_T )
            {
                const BOX2I obb = obs->GetBoundingBox();
                inp.obstacle_boxes.push_back( { obb.GetLeft(), obb.GetTop(), obb.GetRight(), obb.GetBottom() } );
            }
        }

        const auto res = lixteen::cad::PlanSmartFieldAutoTidy( inp );

        auto toJustify = []( int aJ ) -> GR_TEXT_H_ALIGN_T
        {
            return ( aJ < 0 ) ? GR_TEXT_H_ALIGN_LEFT
                              : ( aJ > 0 ? GR_TEXT_H_ALIGN_RIGHT : GR_TEXT_H_ALIGN_CENTER );
        };

        commit.Modify( sym, screen );

        refField->SetTextAngle( ANGLE_0 );
        refField->SetHorizJustify( toJustify( res.ref_horiz_justify ) );
        refField->SetVertJustify( GR_TEXT_V_ALIGN_CENTER );
        refField->SetPosition( VECTOR2I( static_cast<int>( res.ref_pos.x ), static_cast<int>( res.ref_pos.y ) ) );

        valField->SetTextAngle( ANGLE_0 );
        valField->SetHorizJustify( toJustify( res.val_horiz_justify ) );
        valField->SetVertJustify( GR_TEXT_V_ALIGN_CENTER );
        valField->SetPosition( VECTOR2I( static_cast<int>( res.val_pos.x ), static_cast<int>( res.val_pos.y ) ) );

        sym->SetFieldsAutoplaced( AUTOPLACE_MANUAL );
        ++tidiedCount;
    }

    if( tidiedCount > 0 )
    {
        commit.Push( wxString::Format( wxString::FromUTF8( "一键避让整理位号/数值 (%d 个器件)" ), tidiedCount ) );
        m_frame->GetCanvas()->Refresh();
        m_frame->SetStatusText( wxString::Format(
                wxString::FromUTF8( "✓ 已智能避让整理 %d 个器件的位号与数值文本（统一水平可读 · 单次 Ctrl+Z 可撤销）" ),
                tidiedCount ) );
    }

    return 0;
}


int SCH_EDIT_TOOL::LixteenGlobalRenameNet( const TOOL_EVENT& aEvent )
{
    SCH_SELECTION& sel = m_selectionTool->RequestSelection(
            { SCH_LABEL_T, SCH_GLOBAL_LABEL_T, SCH_HIER_LABEL_T } );
    if( sel.GetSize() != 1 )
    {
        m_frame->SetStatusText(
                wxString::FromUTF8( "全局重命名网络 (Alt+N)：请将光标悬停或选中一个网络标号" ) );
        return 0;
    }

    auto* lbl = dynamic_cast<SCH_LABEL_BASE*>( sel.Front() );
    if( !lbl )
        return 0;

    lixteen::sch_ui::InPlaceEditResult editRes = lixteen::sch_ui::InPlaceEditResult::Cancelled;
    RunMainStack( [&]()
    {
        // Default scope = 2 (全工程同名) when explicitly invoked via F2 / Global Rename Net!
        editRes = lixteen::sch_ui::ShowInPlaceNetLabelEditor( m_frame, lbl, 2 );
    } );

    if( editRes == lixteen::sch_ui::InPlaceEditResult::OpenFullProperties )
        m_toolMgr->PostAction( SCH_ACTIONS::properties );

    if( sel.IsHover() )
        m_toolMgr->RunAction( ACTIONS::selectionClear );

    return 0;
}


int SCH_EDIT_TOOL::LixteenFlipPolarity( const TOOL_EVENT& aEvent )
{
    SCH_SELECTION& sel = m_selectionTool->RequestSelection( { SCH_SYMBOL_T } );
    if( sel.Empty() )
        return 0;

    SCH_SCREEN* screen = m_frame->GetScreen();
    SCH_COMMIT  commit( m_toolMgr );
    int         flipped = 0;

    for( EDA_ITEM* it : sel )
    {
        if( !it || it->Type() != SCH_SYMBOL_T )
            continue;
        auto* sym = static_cast<SCH_SYMBOL*>( it );
        commit.Modify( sym, screen );
        const VECTOR2I pivot = sym->GetPosition();
        sym->Rotate( pivot, false );
        sym->Rotate( pivot, false );

        // Keep Ref and Value horizontally readable after 180-deg flip
        if( SCH_FIELD* rf = sym->GetField( FIELD_T::REFERENCE ) )
            rf->SetTextAngle( ANGLE_0 );
        if( SCH_FIELD* vf = sym->GetField( FIELD_T::VALUE ) )
            vf->SetTextAngle( ANGLE_0 );

        ++flipped;
    }

    if( flipped > 0 )
    {
        m_frame->Schematic().CleanUp( &commit );
        m_frame->RecalculateConnections( &commit, GLOBAL_CLEANUP );
        commit.Push( wxString::FromUTF8( "一键 180° 翻转器件极性" ) );
        m_frame->GetCanvas()->Refresh();
        m_frame->SetStatusText( wxString::Format(
                wxString::FromUTF8( "✓ 已原位 180° 翻转 %d 个器件方向/极性" ), flipped ) );
    }

    if( sel.IsHover() )
        m_toolMgr->RunAction( ACTIONS::selectionClear );

    return 0;
}


int SCH_EDIT_TOOL::LixteenStepStdValue( const TOOL_EVENT& aEvent )
{
    const int delta = aEvent.IsAction( &SCH_ACTIONS::lixteenStepStdValueUp ) ? +1 : -1;

    SCH_SELECTION& sel = m_selectionTool->RequestSelection( { SCH_SYMBOL_T } );
    if( sel.Empty() )
        return 0;

    SCH_SCREEN* screen = m_frame->GetScreen();
    SCH_COMMIT  commit( m_toolMgr );
    int         updated = 0;
    wxString    lastPreview;

    for( EDA_ITEM* it : sel )
    {
        if( !it || it->Type() != SCH_SYMBOL_T )
            continue;
        auto* sym = static_cast<SCH_SYMBOL*>( it );
        if( sym->IsPower() )
            continue;
        SCH_FIELD* valField = sym->GetField( FIELD_T::VALUE );
        if( !valField )
            continue;

        const wxString origVal = valField->GetText();
        const auto     stepRes = lixteen::cad::StepStandardComponentValue( origVal.ToUTF8().data(), delta );
        if( stepRes.changed )
        {
            commit.Modify( sym, screen );
            const wxString newVal = wxString::FromUTF8( stepRes.formatted_value );
            valField->SetText( newVal );
            ReconcileProEditedSymbolSku( sym, &m_frame->GetCurrentSheet() );
            lastPreview = sym->GetRef( &m_frame->GetCurrentSheet(), false )
                          + wxS( ": " ) + origVal + wxString::FromUTF8( " → " ) + newVal;
            ++updated;
        }
    }

    if( updated > 0 )
    {
        commit.Push( wxString::FromUTF8( "E24 标准阻容感值步进" ) );
        m_frame->GetCanvas()->Refresh();
        m_frame->SetStatusText( wxString::Format(
                wxString::FromUTF8( "✓ E24 工程值微调 (%d 个)：%s" ), updated, lastPreview ) );
    }
    else
    {
        m_frame->SetStatusText(
                wxString::FromUTF8( "E24 步进：当前选中器件的数值不是标准阻容感格式（支持 10k / 100nF 25V / 4.7uH）" ) );
    }

    if( sel.IsHover() )
        m_toolMgr->RunAction( ACTIONS::selectionClear );

    return 0;
}


int SCH_EDIT_TOOL::LixteenFormatBrush( const TOOL_EVENT& aEvent )
{
    SCH_SELECTION& sel = m_selectionTool->RequestSelection( { SCH_SYMBOL_T } );
    if( sel.Empty() )
    {
        BrushState().has_data = false;
        m_frame->SetStatusText(
                wxString::FromUTF8( "属性格式刷 (Shift+C)：已清空。请选中源器件按 Shift+C 吸取数值/封装/DNP，再选中目标器件按 Shift+C 刷入" ) );
        return 0;
    }

    std::vector<SCH_SYMBOL*> syms;
    for( EDA_ITEM* it : sel )
    {
        if( it && it->Type() == SCH_SYMBOL_T )
        {
            auto* sym = static_cast<SCH_SYMBOL*>( it );
            if( !sym->IsPower() )
                syms.push_back( sym );
        }
    }
    if( syms.empty() )
        return 0;

    const SCH_SHEET_PATH sheet   = m_frame->GetCurrentSheet();
    const wxString       variant = m_frame->Schematic().GetCurrentVariant();
    FormatBrushState&    brush   = BrushState();

    // If brush is empty OR user pressed Shift+C on the exact same single source symbol, pick up properties!
    const wxString firstRef = syms[0]->GetRef( &sheet, false );
    if( !brush.has_data || ( syms.size() == 1 && firstRef == brush.source_ref ) )
    {
        brush.has_data   = true;
        brush.source_ref = firstRef;
        brush.value      = syms[0]->GetField( FIELD_T::VALUE ) ? syms[0]->GetField( FIELD_T::VALUE )->GetText() : wxString();
        brush.footprint  = syms[0]->GetField( FIELD_T::FOOTPRINT ) ? syms[0]->GetField( FIELD_T::FOOTPRINT )->GetText() : wxString();
        brush.dnp        = syms[0]->GetDNP( &sheet, variant );
        ExtractSymbolSkuAttrs( syms[0], brush.lcsc, brush.mpn, brush.manufacturer,
                               brush.specs, brush.part_id, brush.voltage, brush.tolerance );

        m_frame->SetStatusText( wxString::Format(
                wxString::FromUTF8( "🖌 格式刷已吸取 [%s · 值:%s · 封装:%s%s] · 选中其他器件再按 Shift+C 一键刷入（空白处按 Shift+C 清空）" ),
                brush.source_ref, brush.value,
                brush.footprint.IsEmpty() ? wxString::FromUTF8( "无" ) : brush.footprint,
                brush.dnp ? wxString::FromUTF8( " · DNP" ) : wxString() ) );
        if( sel.IsHover() )
            m_toolMgr->RunAction( ACTIONS::selectionClear );
        return 0;
    }

    // Apply brushed properties (Value + Footprint + DNP) to all selected target symbols!
    SCH_SCREEN* screen = m_frame->GetScreen();
    SCH_COMMIT  commit( m_toolMgr );
    int         applied = 0;

    for( SCH_SYMBOL* sym : syms )
    {
        commit.Modify( sym, screen );
        if( SCH_FIELD* vf = sym->GetField( FIELD_T::VALUE ) )
            vf->SetText( brush.value );
        if( SCH_FIELD* ff = sym->GetField( FIELD_T::FOOTPRINT ) )
            ff->SetText( brush.footprint );
        sym->SetDNP( brush.dnp, &sheet, variant );

        // Copy brushed SKU fields (clearing any incompatible stale SKU on target) and reconcile against target ref/value/footprint!
        WriteOrClearSymbolSkuFieldGroup( sym, "LCSC", brush.lcsc, []( const std::string& k ) {
            return k == "lcsc" || k == "lcscpart" || k == "jlc" || k == "jlcpart" || k == "supplierpart" || k == "立创编号" || k == "立创商城编号";
        } );
        WriteOrClearSymbolSkuFieldGroup( sym, "MPN", brush.mpn, []( const std::string& k ) {
            return k == "mpn" || k == "manufacturerpartnumber" || k == "manufacturerpart" || k == "partnumber" || k == "mfrpart" || k == "mfrpn" || k == "厂家料号" || k == "料号" || k == "型号";
        } );
        WriteOrClearSymbolSkuFieldGroup( sym, "Manufacturer", brush.manufacturer, []( const std::string& k ) {
            return k == "manufacturer" || k == "mfr" || k == "mfg" || k == "vendor" || k == "brand" || k == "制造商" || k == "厂商" || k == "厂家" || k == "品牌";
        } );
        WriteOrClearSymbolSkuFieldGroup( sym, "Specs", brush.specs, []( const std::string& k ) {
            return k == "specs" || k == "specification" || k == "规格" || k == "参数";
        } );
        WriteOrClearSymbolSkuFieldGroup( sym, "PartID", brush.part_id, []( const std::string& k ) {
            return k == "partid" || k == "lixteenpartid";
        } );
        WriteOrClearSymbolSkuFieldGroup( sym, "Voltage", brush.voltage, []( const std::string& k ) {
            return k == "voltage" || k == "ratedvoltage" || k == "耐压" || k == "额定电压" || k == "工作电压";
        } );
        WriteOrClearSymbolSkuFieldGroup( sym, "Tolerance", brush.tolerance, []( const std::string& k ) {
            return k == "tolerance" || k == "dielectric" || k == "精度" || k == "材质" || k == "精度/材质";
        } );
        ReconcileProEditedSymbolSku( sym, &sheet );
        ++applied;
    }

    if( applied > 0 )
    {
        commit.Push( wxString::Format( wxString::FromUTF8( "属性格式刷同步 (%d 个器件)" ), applied ) );
        m_frame->GetCanvas()->Refresh();
        m_frame->SetStatusText( wxString::Format(
                wxString::FromUTF8( "✓ 格式刷已同步到 %d 个器件（值:%s · 封装:%s · 单次 Ctrl+Z 可撤销）" ),
                applied, brush.value,
                brush.footprint.IsEmpty() ? wxString::FromUTF8( "无" ) : brush.footprint ) );
    }

    if( sel.IsHover() )
        m_toolMgr->RunAction( ACTIONS::selectionClear );

    return 0;
}
