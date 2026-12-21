#pragma once

#include "../../../../src/lixteen/include/lixteen/library/footprint_symbol_studio.h"
#include "../../../../src/lixteen/include/lixteen/library/symbol_table_wizard.h"

#include <class_draw_panel_gal.h>
#include <json_common.h>
#include <lib_symbol.h>
#include <lixteen_library_bridge.h>
#include <lixteen_theme_bridge.h>
#include <sch_field.h>
#include <sch_pin.h>
#include <sch_shape.h>
#include <symbol_edit_frame.h>
#include <symbol_editor_settings.h>
#include <tool/actions.h>
#include <tool/tool_manager.h>
#include <tools/sch_actions.h>
#include <view/view.h>
#include <widgets/lixteen_sequoia_studio_bar_base.h>
#include <widgets/wx_infobar.h>

#include <wx/menu.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace lixteen::sym_studio
{

inline ELECTRICAL_PINTYPE ParsePinElecType( const std::string& aStr )
{
    if( aStr == "input" )          return ELECTRICAL_PINTYPE::PT_INPUT;
    if( aStr == "output" )         return ELECTRICAL_PINTYPE::PT_OUTPUT;
    if( aStr == "bidirectional" )  return ELECTRICAL_PINTYPE::PT_BIDI;
    if( aStr == "tri_state" )      return ELECTRICAL_PINTYPE::PT_TRISTATE;
    if( aStr == "power_in" )       return ELECTRICAL_PINTYPE::PT_POWER_IN;
    if( aStr == "power_out" )      return ELECTRICAL_PINTYPE::PT_POWER_OUT;
    if( aStr == "open_collector" ) return ELECTRICAL_PINTYPE::PT_OPENCOLLECTOR;
    if( aStr == "open_emitter" )   return ELECTRICAL_PINTYPE::PT_OPENEMITTER;
    if( aStr == "no_connect" )     return ELECTRICAL_PINTYPE::PT_NC;
    if( aStr == "free" )           return ELECTRICAL_PINTYPE::PT_NIC;
    return ELECTRICAL_PINTYPE::PT_PASSIVE;
}

inline std::string ElecTypeToCanonical( ELECTRICAL_PINTYPE aType )
{
    switch( aType )
    {
    case ELECTRICAL_PINTYPE::PT_INPUT:         return "input";
    case ELECTRICAL_PINTYPE::PT_OUTPUT:        return "output";
    case ELECTRICAL_PINTYPE::PT_BIDI:          return "bidirectional";
    case ELECTRICAL_PINTYPE::PT_TRISTATE:      return "tri_state";
    case ELECTRICAL_PINTYPE::PT_POWER_IN:      return "power_in";
    case ELECTRICAL_PINTYPE::PT_POWER_OUT:     return "power_out";
    case ELECTRICAL_PINTYPE::PT_OPENCOLLECTOR: return "open_collector";
    case ELECTRICAL_PINTYPE::PT_OPENEMITTER:   return "open_emitter";
    case ELECTRICAL_PINTYPE::PT_NC:            return "no_connect";
    case ELECTRICAL_PINTYPE::PT_NIC:           return "free";
    default:                                   return "passive";
    }
}

inline std::string OrientationToSide( PIN_ORIENTATION aOri )
{
    switch( aOri )
    {
    case PIN_ORIENTATION::PIN_RIGHT: return "L";  // Pin points right into body -> sits on Left side
    case PIN_ORIENTATION::PIN_LEFT:  return "R";
    case PIN_ORIENTATION::PIN_DOWN:  return "T";
    case PIN_ORIENTATION::PIN_UP:    return "B";
    default:                         return "L";
    }
}

inline PIN_ORIENTATION SideToOrientation( const std::string& aSide )
{
    if( aSide == "R" ) return PIN_ORIENTATION::PIN_LEFT;
    if( aSide == "T" ) return PIN_ORIENTATION::PIN_DOWN;
    if( aSide == "B" ) return PIN_ORIENTATION::PIN_UP;
    return PIN_ORIENTATION::PIN_RIGHT;
}

inline std::string ReadSymbolFieldText( const LIB_SYMBOL* aSym, const wxString& aName )
{
    if( !aSym ) return {};
    if( const SCH_FIELD* f = aSym->GetField( aName ) )
        return f->GetText().ToUTF8().data();
    return {};
}

inline void UpsertSymbolHiddenField( LIB_SYMBOL* aSym, const wxString& aName, const std::string& aValue )
{
    if( !aSym ) return;
    if( SCH_FIELD* f = aSym->GetField( aName ) )
    {
        f->SetText( wxString::FromUTF8( aValue ) );
        f->SetVisible( false );
        return;
    }
    auto* f = new SCH_FIELD( aSym, FIELD_T::USER, aName );
    f->SetText( wxString::FromUTF8( aValue ) );
    f->SetVisible( false );
    aSym->AddDrawItem( f );
}

inline std::vector<library::SymbolPinRecord> CollectSymbolPins( const LIB_SYMBOL* aSym )
{
    std::vector<library::SymbolPinRecord> out;
    if( !aSym ) return out;

    const auto dieEntries = library::ParsePinDieMapJson(
        ReadSymbolFieldText( aSym, wxString::FromUTF8( library::kSymbolPinDieMapFieldName ) ) );

    for( const SCH_PIN* pin : aSym->GetGraphicalPins( 0, 1 ) )
    {
        if( !pin ) continue;
        library::SymbolPinRecord r;
        r.number          = pin->GetNumber().ToUTF8().data();
        r.name            = pin->GetName().ToUTF8().data();
        r.electrical_type = ElecTypeToCanonical( pin->GetType() );
        r.side            = OrientationToSide( pin->GetOrientation() );
        r.unit            = std::max( 1, pin->GetUnit() );
        r.x_mm            = schIUScale.IUTomm( pin->GetPosition().x );
        r.y_mm            = schIUScale.IUTomm( pin->GetPosition().y );
        r.length_mm       = schIUScale.IUTomm( pin->GetLength() );
        r.active_low      = ( pin->GetShape() == GRAPHIC_PINSHAPE::INVERTED
                              || ( !r.name.empty() && r.name[0] == '~' ) );
        double mm = 0.0, ps = 0.0;
        if( library::ResolvePadDieLength( dieEntries, r.number, r.name, mm, ps ) )
        {
            r.die_length_mm = mm;
            r.die_delay_ps  = ps;
        }
        out.push_back( std::move( r ) );
    }
    return out;
}

// ============================================================================
// macOS Sequoia Dual-Row Workbench Header Bar Mounted Inside SYMBOL_EDIT_FRAME
// ============================================================================
class LixteenSymStudioBar final : public lixteen::studio_ui::LixteenSequoiaStudioBarBase
{
public:
    explicit LixteenSymStudioBar( SYMBOL_EDIT_FRAME* aFrame )
        : LixteenSequoiaStudioBarBase( aFrame ),
          m_frame( aFrame )
    {
        buildItems();
        StartStateSyncTimer( [this]() { syncLiveState(); }, 250 );
        ApplyTheme();
    }

    void RefreshSrcBadge()
    {
        RunSrcReport( false );
    }

    bool HandleCharHook( wxKeyEvent& aEvt )
    {
        if( wxWindow* focus = wxWindow::FindFocus() )
        {
            if( dynamic_cast<wxTextCtrl*>( focus ) )
                return false;
        }
        const int  kc    = aEvt.GetKeyCode();
        const bool ctrl  = aEvt.ControlDown();
        const bool shift = aEvt.ShiftDown();
        const bool alt   = aEvt.AltDown();

        if( !ctrl && !alt && !shift )
        {
            if( kc == 'A' || kc == 'a' ) { OpenBatchExcelDialog( "batch" ); return true; }
            if( kc == 'B' || kc == 'b' ) { RunAutoFitBodyBox(); return true; }
            if( kc == 'I' || kc == 'i' ) { ToggleSelectedActiveLow(); return true; }
            if( kc == WXK_F9 )           { RunSrcReport( true ); return true; }
        }
        else if( shift && !ctrl && !alt )
        {
            if( kc == 'T' || kc == 't' ) { OpenBatchExcelDialog( "excel" ); return true; }
        }
        else if( alt && !ctrl && !shift )
        {
            if( kc == 'D' || kc == 'd' ) { OpenBatchExcelDialog( "die" ); return true; }
            if( kc == 'R' || kc == 'r' ) { CycleTopologyArrange(); return true; }
            if( kc == 'U' || kc == 'u' ) { OpenBatchExcelDialog( "unit" ); return true; }
        }
        else if( ctrl && shift && !alt )
        {
            if( kc == 'K' || kc == 'k' ) { RunCleanAll(); return true; }
        }
        return false;
    }

    void OpenBatchExcelDialog( const std::string& aInitialTab )
    {
        LIB_SYMBOL* sym = m_frame ? m_frame->GetCurSymbol() : nullptr;
        if( !sym || !LixteenHasSymBatchExcelDialog() )
            return;

        const auto curPins = CollectSymbolPins( sym );
        nlohmann::json pinsJson = nlohmann::json::array();
        for( const auto& p : curPins )
        {
            pinsJson.push_back( {
                { "number", p.number },
                { "name", p.name },
                { "electrical_type", p.electrical_type },
                { "side", p.side },
                { "group", p.group },
                { "unit", p.unit },
                { "x_mm", p.x_mm },
                { "y_mm", p.y_mm },
                { "length_mm", p.length_mm },
                { "active_low", p.active_low },
                { "die_length_mm", p.die_length_mm },
                { "die_delay_ps", p.die_delay_ps },
            } );
        }

        nlohmann::json in = {
            { "initial_tab", aInitialTab },
            { "symbol_name", sym->GetName().ToUTF8().data() },
            { "pins", std::move( pinsJson ) },
            { "pin_die_map_json", ReadSymbolFieldText( sym, wxString::FromUTF8( library::kSymbolPinDieMapFieldName ) ) },
        };

        std::string outJson;
        if( !LixteenInvokeSymBatchExcelDialog( m_frame, in.dump(), outJson ) )
            return;

        const nlohmann::json res = nlohmann::json::parse( outJson, nullptr, false );
        if( !res.is_object() || !res.value( "ok", false ) )
            return;

        m_frame->SaveCopyInUndoList( wxString::FromUTF8( "符号批量编辑 / Excel 更新 / 封装线长导入" ), sym );

        const std::string dieMapJson = res.value( "pin_die_map_json", std::string() );
        if( !dieMapJson.empty() )
        {
            UpsertSymbolHiddenField( sym, wxString::FromUTF8( library::kSymbolPinDieMapFieldName ), dieMapJson );
        }

        if( res.contains( "pins" ) && res["pins"].is_array() )
        {
            int maxUnit = 1;
            for( const auto& jp : res["pins"] )
                maxUnit = std::max( maxUnit, jp.value( "unit", 1 ) );
            if( maxUnit > sym->GetUnitCount() )
                sym->SetUnitCount( maxUnit, false );

            std::map<std::string, SCH_PIN*> existingByNum;
            for( SCH_PIN* pin : sym->GetGraphicalPins( 0, 1 ) )
            {
                if( pin )
                    existingByNum[ pin->GetNumber().Upper().ToUTF8().data() ] = pin;
            }

            int updatedCnt = 0, addedCnt = 0;
            for( const auto& jp : res["pins"] )
            {
                const std::string numStr = jp.value( "number", std::string() );
                if( numStr.empty() ) continue;
                std::string upperKey = numStr;
                for( char& c : upperKey ) c = static_cast<char>( std::toupper( static_cast<unsigned char>( c ) ) );

                const std::string nmStr   = jp.value( "name", std::string() );
                const std::string elecStr = jp.value( "electrical_type", std::string( "passive" ) );
                const std::string sideStr = jp.value( "side", std::string( "L" ) );
                const int         unitIdx = std::max( 1, jp.value( "unit", 1 ) );
                const bool        isLow   = jp.value( "active_low", false );

                auto it = existingByNum.find( upperKey );
                if( it != existingByNum.end() )
                {
                    SCH_PIN* pin = it->second;
                    pin->SetName( wxString::FromUTF8( nmStr ) );
                    pin->SetType( ParsePinElecType( elecStr ) );
                    pin->SetUnit( unitIdx );
                    if( isLow )
                        pin->SetShape( GRAPHIC_PINSHAPE::INVERTED );
                    ++updatedCnt;
                }
                else
                {
                    auto* pin = new SCH_PIN( sym );
                    pin->SetNumber( wxString::FromUTF8( numStr ) );
                    pin->SetName( wxString::FromUTF8( nmStr ) );
                    pin->SetType( ParsePinElecType( elecStr ) );
                    pin->SetUnit( unitIdx );
                    pin->SetBodyStyle( 1 );
                    pin->SetOrientation( SideToOrientation( sideStr ) );
                    pin->SetLength( schIUScale.MilsToIU( 100 ) );
                    pin->SetNameTextSize( schIUScale.MilsToIU( 50 ) );
                    pin->SetNumberTextSize( schIUScale.MilsToIU( 50 ) );
                    if( isLow )
                        pin->SetShape( GRAPHIC_PINSHAPE::INVERTED );
                    pin->SetPosition( VECTOR2I(
                        schIUScale.mmToIU( jp.value( "x_mm", 0.0 ) ),
                        schIUScale.mmToIU( jp.value( "y_mm", 0.0 ) ) ) );
                    sym->AddDrawItem( pin );
                    ++addedCnt;
                }
            }

            if( res.value( "relayout_requested", false ) || addedCnt > 0 )
            {
                applyTopologyLayoutToUnit( sym, m_frame->GetUnit(), m_topoStyle );
            }
            m_frame->RebuildSymbolUnitAndBodyStyleLists();
            m_frame->OnModify();
            m_frame->SyncView();
            RefreshSrcBadge();

            const int dieCnt = res.value( "die_entry_count", 0 );
            showBanner( wxString::Format(
                wxString::FromUTF8( "已更新 %d 脚、新增 %d 脚，并保存 %d 条片内封装线长（更新 PCB 自动注入等长引擎）" ),
                updatedCnt, addedCnt, dieCnt ) );
        }
    }

    void ApplyTopologyStyle( library::PinArrangementStyle aStyle )
    {
        LIB_SYMBOL* sym = m_frame ? m_frame->GetCurSymbol() : nullptr;
        if( !sym ) return;
        m_topoStyle = aStyle;

        m_frame->SaveCopyInUndoList( wxString::FromUTF8( "按原理图拓扑智能重排引脚" ), sym );
        applyTopologyLayoutToUnit( sym, m_frame->GetUnit(), m_topoStyle );
        m_frame->OnModify();
        m_frame->SyncView();
        RefreshSrcBadge();

        if( auto* it = FindItem( "topo" ) )
        {
            it->label = wxString::FromUTF8(
                m_topoStyle == library::PinArrangementStyle::LeftRightOnly ? "拓扑: 双侧" : "拓扑: 四面" );
            MarkDirty();
        }
        showBanner( wxString::FromUTF8(
            m_topoStyle == library::PinArrangementStyle::LeftRightOnly
                ? "已按双侧原理图拓扑重排（左上电源 / 左下地 / 左入右出 + 组间 100mil 留白）"
                : "已按四面拓扑重排（顶电源 / 底地 / 左输入 / 右输出）" ) );
    }

    void CycleTopologyArrange()
    {
        const auto nextStyle = ( m_topoStyle == library::PinArrangementStyle::LeftRightOnly )
                                   ? library::PinArrangementStyle::PowerTopGndBottom
                                   : library::PinArrangementStyle::LeftRightOnly;
        ApplyTopologyStyle( nextStyle );
    }

    void RunAutoFitBodyBox()
    {
        LIB_SYMBOL* sym = m_frame ? m_frame->GetCurSymbol() : nullptr;
        if( !sym ) return;
        m_frame->SaveCopyInUndoList( wxString::FromUTF8( "一键拟合零重叠外框" ), sym );
        fitBodyRectangleToCurrentUnit( sym, m_frame->GetUnit() );
        m_frame->OnModify();
        m_frame->SyncView();
        RefreshSrcBadge();
        showBanner( wxString::FromUTF8( "已按最长引脚名自动拟合零重叠 100mil 格点矩形外框" ) );
    }

    void ToggleSelectedActiveLow()
    {
        LIB_SYMBOL* sym = m_frame ? m_frame->GetCurSymbol() : nullptr;
        if( !sym ) return;
        std::vector<SCH_PIN*> targets;
        for( SCH_PIN* pin : sym->GetGraphicalPins( m_frame->GetUnit(), 1 ) )
        {
            if( pin && pin->IsSelected() )
                targets.push_back( pin );
        }
        if( targets.empty() )
        {
            showBanner( wxString::FromUTF8( "请先在画布选中一个或多个引脚，再按 I 切换低有效上划线" ), wxICON_WARNING );
            return;
        }
        m_frame->SaveCopyInUndoList( wxString::FromUTF8( "切换引脚低有效上划线" ), sym );
        for( SCH_PIN* pin : targets )
        {
            wxString nm = pin->GetName();
            if( nm.StartsWith( "~{" ) && nm.EndsWith( "}" ) )
            {
                pin->SetName( nm.Mid( 2, nm.Length() - 3 ) );
                pin->SetShape( GRAPHIC_PINSHAPE::LINE );
            }
            else if( nm.StartsWith( "~" ) )
            {
                pin->SetName( nm.Mid( 1 ) );
                pin->SetShape( GRAPHIC_PINSHAPE::LINE );
            }
            else
            {
                pin->SetName( "~{" + nm + "}" );
                pin->SetShape( GRAPHIC_PINSHAPE::INVERTED );
            }
        }
        m_frame->OnModify();
        m_frame->SyncView();
    }

    void RunCleanAll()
    {
        LIB_SYMBOL* sym = m_frame ? m_frame->GetCurSymbol() : nullptr;
        if( !sym ) return;

        m_frame->SaveCopyInUndoList( wxString::FromUTF8( "一键符号规范美化" ), sym );
        const int unit = m_frame->GetUnit();
        const int grid = schIUScale.MilsToIU( 100 );
        for( SCH_PIN* pin : sym->GetGraphicalPins( unit, 1 ) )
        {
            if( !pin ) continue;
            pin->SetLength( schIUScale.MilsToIU( 100 ) );
            pin->SetNameTextSize( schIUScale.MilsToIU( 50 ) );
            pin->SetNumberTextSize( schIUScale.MilsToIU( 50 ) );
            VECTOR2I p = pin->GetPosition();
            p.x = KiROUND( static_cast<double>( p.x ) / grid ) * grid;
            p.y = KiROUND( static_cast<double>( p.y ) / grid ) * grid;
            pin->SetPosition( p );
        }
        applyTopologyLayoutToUnit( sym, unit, m_topoStyle );
        m_frame->OnModify();
        m_frame->SyncView();
        RefreshSrcBadge();
        showBanner( wxString::FromUTF8( "已完成一键符号美化：100mil 格点吸附 + 拓扑重排 + 防重叠外框拟合" ) );
    }

    void RunSrcReport( bool aShowBanner )
    {
        using lixteen::studio_ui::StudioIcon;
        using lixteen::studio_ui::StudioItemStyle;

        auto* badge = FindItem( "src_badge" );
        LIB_SYMBOL* sym = m_frame ? m_frame->GetCurSymbol() : nullptr;
        if( !sym )
        {
            if( badge )
            {
                badge->label = wxString::FromUTF8( "SRC 体检" );
                badge->icon  = StudioIcon::ShieldOk;
                badge->style = StudioItemStyle::BadgeNeutral;
                MarkDirty();
            }
            return;
        }
        const auto   pins    = CollectSymbolPins( sym );
        const BOX2I  bodyBox = sym->GetBodyBoundingBox( m_frame->GetUnit(), 1, false, false );
        const double bodyW   = schIUScale.IUTomm( bodyBox.GetWidth() );
        const bool   hasRF   = ( sym->GetField( FIELD_T::REFERENCE ) != nullptr && sym->GetField( FIELD_T::VALUE ) != nullptr );
        const auto   checks  = library::RunSymbolStudioSrc( pins, bodyW, {}, hasRF, 2.54 );

        int errs = 0, warns = 0, dieCnt = 0;
        for( const auto& p : pins )
            if( p.die_length_mm > 0.0 || p.die_delay_ps > 0.0 ) ++dieCnt;

        wxString firstIssue;
        for( const auto& f : checks )
        {
            if( f.severity == library::StudioRuleFinding::Severity::Error )
            {
                ++errs;
                if( firstIssue.empty() ) firstIssue = wxString::FromUTF8( f.title );
            }
            else if( f.severity == library::StudioRuleFinding::Severity::Warning )
            {
                ++warns;
                if( firstIssue.empty() ) firstIssue = wxString::FromUTF8( f.title );
            }
        }

        if( badge )
        {
            wxString dieTag = ( dieCnt > 0 ) ? wxString::Format( wxString::FromUTF8( " · 线长%d" ), dieCnt ) : wxString();
            if( errs == 0 && warns == 0 )
            {
                badge->label = wxString::FromUTF8( "SRC 通过" ) + dieTag;
                badge->icon  = StudioIcon::ShieldOk;
                badge->style = StudioItemStyle::BadgeSuccess;
            }
            else if( errs > 0 )
            {
                badge->label = wxString::Format( wxString::FromUTF8( "SRC %d错/%d警" ), errs, warns ) + dieTag;
                badge->icon  = StudioIcon::ShieldErr;
                badge->style = StudioItemStyle::BadgeError;
            }
            else
            {
                badge->label = wxString::Format( wxString::FromUTF8( "SRC %d警" ), warns ) + dieTag;
                badge->icon  = StudioIcon::ShieldWarn;
                badge->style = StudioItemStyle::BadgeWarn;
            }
            MarkDirty();
        }
        if( aShowBanner )
        {
            if( errs == 0 && warns == 0 )
                showBanner( wxString::Format( wxString::FromUTF8( "符号 SRC 体检全通过（共 %zu 脚，含 %d 条芯片片内线长）！" ), pins.size(), dieCnt ) );
            else
                showBanner( wxString::Format( wxString::FromUTF8( "SRC 发现 %d 错误 / %d 警告：%s" ), errs, warns, firstIssue ),
                            errs > 0 ? wxICON_ERROR : wxICON_WARNING );
        }
    }

private:
    void runAction( const TOOL_ACTION& aAction )
    {
        if( m_frame && m_frame->GetToolManager() )
        {
            m_frame->GetToolManager()->RunAction( aAction, true );
            syncLiveState();
            if( m_frame->GetCanvas() && !m_frame->GetCanvas()->HasFocus() )
                m_frame->GetCanvas()->SetFocus();
        }
    }

    bool isClassicToolbarsShown() const
    {
        if( !m_frame ) return false;
        wxAuiManager& aui = m_frame->GetAuiManager();
        return aui.GetPane( "TopMainToolbar" ).IsShown()
               || aui.GetPane( "LeftToolbar" ).IsShown()
               || aui.GetPane( "RightToolbar" ).IsShown();
    }

    void setClassicToolbarsShown( bool aShow )
    {
        if( !m_frame ) return;
        wxAuiManager& aui = m_frame->GetAuiManager();
        aui.GetPane( "TopMainToolbar" ).Show( aShow );
        aui.GetPane( "LeftToolbar" ).Show( aShow );
        aui.GetPane( "RightToolbar" ).Show( aShow );
        aui.GetPane( "MsgPanel" ).Show( aShow );
        aui.Update();
    }

    void buildItems()
    {
        using lixteen::studio_ui::StudioBarItem;
        using lixteen::studio_ui::StudioIcon;
        using lixteen::studio_ui::StudioItemStyle;

        auto makeBtn = []( const char* aId, const char* aLbl, const char* aTip,
                           StudioIcon aIco, StudioItemStyle aSt, bool aDrop,
                           std::function<void( const wxRect& )> aCb ) {
            StudioBarItem it;
            it.id          = aId;
            it.label       = wxString::FromUTF8( aLbl );
            it.tooltip     = wxString::FromUTF8( aTip );
            it.icon        = aIco;
            it.style       = aSt;
            it.hasDropdown = aDrop;
            it.onClick     = std::move( aCb );
            return it;
        };

        // ---- Row 1 Left: Core File / Edit / Properties / Units / Send ----
        m_row1Left.clear();
        m_row1Left.push_back( makeBtn( "new_sym", "新建", "在当前符号库中新建原理图符号 (Ctrl+N)",
            StudioIcon::Plus, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::newSymbol ); } ) );
        m_row1Left.push_back( makeBtn( "save_sym", "保存", "保存当前符号库修改 (Ctrl+S)",
            StudioIcon::Save, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( ACTIONS::save ); } ) );
        m_row1Left.push_back( MakeSeparator() );
        m_row1Left.push_back( makeBtn( "undo", "撤销", "撤销上一步操作 (Ctrl+Z)",
            StudioIcon::Undo, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( ACTIONS::undo ); } ) );
        m_row1Left.push_back( makeBtn( "redo", "重做", "重做操作 (Ctrl+Y)",
            StudioIcon::Redo, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( ACTIONS::redo ); } ) );
        m_row1Left.push_back( makeBtn( "xform", "旋转/镜像", "旋转或镜像选中图形与引脚",
            StudioIcon::Rotate, StudioItemStyle::Plain, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                m.Append( 1, wxString::FromUTF8( "逆时针旋转 90° (R)" ) );
                m.Append( 2, wxString::FromUTF8( "顺时针旋转 90°" ) );
                m.AppendSeparator();
                m.Append( 3, wxString::FromUTF8( "水平镜像 (X)" ) );
                m.Append( 4, wxString::FromUTF8( "垂直镜像 (Y)" ) );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( SCH_ACTIONS::rotateCCW );
                    else if( e.GetId() == 2 ) runAction( SCH_ACTIONS::rotateCW );
                    else if( e.GetId() == 3 ) runAction( SCH_ACTIONS::mirrorH );
                    else if( e.GetId() == 4 ) runAction( SCH_ACTIONS::mirrorV );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row1Left.push_back( MakeSeparator() );
        m_row1Left.push_back( makeBtn( "sym_props", "符号属性", "编辑符号位号前缀、默认封装、描述与自定义字段",
            StudioIcon::Props, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::symbolProperties ); } ) );
        m_row1Left.push_back( makeBtn( "pin_table", "引脚表", "以表格视图批量核对和编辑全部引脚号/名称/电气类型",
            StudioIcon::Table, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::pinTable ); } ) );
        m_row1Left.push_back( makeBtn( "unit_sel", "单元 A", "切换多单元符号的当前编辑分区 (Unit A / B / ...)",
            StudioIcon::Layers, StudioItemStyle::Plain, true,
            [this]( const wxRect& r ) {
                LIB_SYMBOL* sym = m_frame ? m_frame->GetCurSymbol() : nullptr;
                if( !sym ) return;
                const int cnt = std::max( 1, sym->GetUnitCount() );
                wxMenu m;
                for( int u = 1; u <= cnt; ++u )
                {
                    wxMenuItem* mi = m.AppendCheckItem( 100 + u, sym->GetUnitDisplayName( u, true ) );
                    mi->Check( u == m_frame->GetUnit() );
                }
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    const int u = e.GetId() - 100;
                    if( m_frame && u >= 1 )
                    {
                        m_frame->SetUnit( u );
                        syncLiveState();
                    }
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row1Left.push_back( makeBtn( "add_to_sch", "放到原理图", "将当前正在编辑的符号直接放置到原理图画布",
            StudioIcon::SendToCanvas, StudioItemStyle::AccentSoft, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::addSymbolToSchematic ); } ) );

        // ---- Row 1 Right: Fit / Hidden Fields / Sidebar / SRC Status Pill ----
        m_row1Right.clear();
        m_row1Right.push_back( makeBtn( "fit", "适配", "居中适配当前符号至画布全屏 (Home)",
            StudioIcon::FitScreen, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( ACTIONS::zoomFitScreen ); } ) );
        m_row1Right.push_back( makeBtn( "hidden_fields", "隐藏字段: 关", "切换画布是否显示隐藏属性字段（默认关闭以避免遮挡符号）",
            StudioIcon::EyeOff, StudioItemStyle::Plain, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::showHiddenFields ); } ) );
        m_row1Right.push_back( makeBtn( "panels", "侧栏", "控制符号库、属性面板、网格与经典工具栏显示",
            StudioIcon::Sidebar, StudioItemStyle::Plain, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                wxAuiManager& aui = m_frame->GetAuiManager();
                auto* miLib  = m.AppendCheckItem( 1, wxString::FromUTF8( "符号库侧栏（左侧）" ) );
                auto* miProp = m.AppendCheckItem( 2, wxString::FromUTF8( "属性与筛选栏（右侧）" ) );
                m.AppendSeparator();
                auto* miGrid = m.AppendCheckItem( 3, wxString::FromUTF8( "显示画布栅格" ) );
                auto* miPins = m.AppendCheckItem( 4, wxString::FromUTF8( "显示隐藏引脚" ) );
                m.AppendSeparator();
                auto* miCls  = m.AppendCheckItem( 5, wxString::FromUTF8( "显示经典工具栏与信息栏" ) );
                miLib->Check( m_frame->IsLibraryTreeShown() );
                miProp->Check( aui.GetPane( EDA_DRAW_FRAME::PropertiesPaneName() ).IsShown() );
                miGrid->Check( m_frame->IsGridVisible() );
                miPins->Check( m_frame->GetShowInvisiblePins() );
                miCls->Check( isClassicToolbarsShown() );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( ACTIONS::showLibraryTree );
                    else if( e.GetId() == 2 ) runAction( ACTIONS::showProperties );
                    else if( e.GetId() == 3 ) runAction( ACTIONS::toggleGrid );
                    else if( e.GetId() == 4 ) runAction( SCH_ACTIONS::showHiddenPins );
                    else if( e.GetId() == 5 ) setClassicToolbarsShown( !isClassicToolbarsShown() );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row1Right.push_back( makeBtn( "src_badge", "SRC 体检", "运行 8 项实时符号规范体检（格点 / 重号 / 外框重叠 / 封装线长，快捷键 F9）",
            StudioIcon::ShieldOk, StudioItemStyle::BadgeSuccess, false,
            [this]( const wxRect& ) { RunSrcReport( true ); } ) );

        // ---- Row 2 Left: Explicit Basic Drawing Tools Tray ----
        m_row2Tools.clear();
        m_row2Tools.push_back( makeBtn( "tool_select", "选择", "选择并拖动引脚、外框或文字 (Esc)",
            StudioIcon::Select, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( ACTIONS::selectionTool ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_pin", "放引脚", "放置单个电气引脚（自动递增编号，快捷键 P）",
            StudioIcon::Pin, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::placeSymbolPin ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_line", "线段", "绘制符号折线 / 连接线段",
            StudioIcon::Line, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::drawSymbolLines ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_rect", "矩形框", "绘制器件符号矩形外框",
            StudioIcon::Rect, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::drawRectangle ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_arc", "圆/弧", "绘制圆、圆弧或贝塞尔曲线",
            StudioIcon::CircleArc, StudioItemStyle::ToolInTray, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                m.Append( 1, wxString::FromUTF8( "绘制圆" ) );
                m.Append( 2, wxString::FromUTF8( "绘制圆弧" ) );
                m.Append( 3, wxString::FromUTF8( "绘制贝塞尔曲线" ) );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( SCH_ACTIONS::drawCircle );
                    else if( e.GetId() == 2 ) runAction( SCH_ACTIONS::drawArc );
                    else if( e.GetId() == 3 ) runAction( SCH_ACTIONS::drawBezier );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row2Tools.push_back( makeBtn( "tool_poly", "多边形", "绘制闭合多边形图形（如二极管 / 放大器三角体）",
            StudioIcon::Polygon, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::drawSymbolPolygon ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_text", "文本", "放置符号说明文字或带框文本框",
            StudioIcon::Text, StudioItemStyle::ToolInTray, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                m.Append( 1, wxString::FromUTF8( "放置文本" ) );
                m.Append( 2, wxString::FromUTF8( "绘制文本框" ) );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) runAction( SCH_ACTIONS::placeSymbolText );
                    else if( e.GetId() == 2 ) runAction( SCH_ACTIONS::drawSymbolTextBox );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row2Tools.push_back( makeBtn( "tool_anchor", "锚点", "点击画布重设符号原点锚点",
            StudioIcon::Anchor, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( SCH_ACTIONS::placeSymbolAnchor ); } ) );
        m_row2Tools.push_back( makeBtn( "tool_delete", "删除", "交互删除画布中的引脚或图形元素",
            StudioIcon::Delete, StudioItemStyle::ToolInTray, false,
            [this]( const wxRect& ) { runAction( ACTIONS::deleteTool ); } ) );

        // ---- Row 2 Right: Lixteen Studio Intelligent Chips ----
        m_row2Chips.clear();
        m_row2Chips.push_back( makeBtn( "batch_pin", "批量放引脚", "按前缀、范围、BGA 球号序列与差分对一键落下整排 100mil 引脚 (快捷键 A)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { OpenBatchExcelDialog( "batch" ); } ) );
        m_row2Chips.push_back( makeBtn( "excel_pin", "Excel改引脚", "外部 Excel/CSV 导入按球号 Diff 一键更改引脚名称、电气类型与分区 (Shift+T)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { OpenBatchExcelDialog( "excel" ); } ) );
        m_row2Chips.push_back( makeBtn( "die_len", "封装线长", "导入原厂芯片片内打线长度/延时 Excel/CSV/.pkg，更新 PCB 自动计入等长 (Alt+D)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { OpenBatchExcelDialog( "die" ); } ) );
        m_row2Chips.push_back( makeBtn( "unit_split", "分区/批改", "批量改名、批量改电气类型、一键合单区或拆多区 (Alt+U)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { OpenBatchExcelDialog( "unit" ); } ) );
        m_row2Chips.push_back( makeBtn( "topo", "拓扑重排", "按原理图拓扑智能重排引脚并留白分组 (Alt+R)",
            StudioIcon::None, StudioItemStyle::Capsule, true,
            [this]( const wxRect& r ) {
                wxMenu m;
                auto* miLR = m.AppendCheckItem( 1, wxString::FromUTF8( "双侧拓扑（左上电源 / 左下地 / 左入右出）" ) );
                auto* mi4S = m.AppendCheckItem( 2, wxString::FromUTF8( "四面拓扑（顶电源 / 底地 / 左输入 / 右输出）" ) );
                miLR->Check( m_topoStyle == library::PinArrangementStyle::LeftRightOnly );
                mi4S->Check( m_topoStyle == library::PinArrangementStyle::PowerTopGndBottom );
                m.Bind( wxEVT_MENU, [this]( wxCommandEvent& e ) {
                    if( e.GetId() == 1 ) ApplyTopologyStyle( library::PinArrangementStyle::LeftRightOnly );
                    else if( e.GetId() == 2 ) ApplyTopologyStyle( library::PinArrangementStyle::PowerTopGndBottom );
                } );
                ShowThemedPopupMenu( m, r );
            } ) );
        m_row2Chips.push_back( makeBtn( "fit_box", "拟合外框", "按最长引脚名自动拟合零重叠 100mil 矩形外框 (快捷键 B)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { RunAutoFitBodyBox(); } ) );
        m_row2Chips.push_back( makeBtn( "active_low", "低有效 ~", "为选中引脚一键切换 ~{NAME} 低有效上划线与反相小圆圈 (快捷键 I)",
            StudioIcon::None, StudioItemStyle::Capsule, false,
            [this]( const wxRect& ) { ToggleSelectedActiveLow(); } ) );
        m_row2Chips.push_back( makeBtn( "clean_all", "一键美化", "强制 100mil 格点吸附 + 统一引脚长度 + 拓扑重排 + 拟合防重叠外框 (Ctrl+Shift+K)",
            StudioIcon::Sparkle, StudioItemStyle::AccentSoft, false,
            [this]( const wxRect& ) { RunCleanAll(); } ) );
    }

    void syncLiveState()
    {
        if( !m_frame ) return;
        bool changed = false;

        auto setActive = [&]( const char* aId, bool aAct ) {
            if( auto* it = FindItem( aId ) )
            {
                if( it->active != aAct ) { it->active = aAct; changed = true; }
            }
        };

        const bool isPin    = m_frame->IsCurrentTool( SCH_ACTIONS::placeSymbolPin );
        const bool isLine   = m_frame->IsCurrentTool( SCH_ACTIONS::drawSymbolLines );
        const bool isRect   = m_frame->IsCurrentTool( SCH_ACTIONS::drawRectangle );
        const bool isArc    = m_frame->IsCurrentTool( SCH_ACTIONS::drawCircle )
                              || m_frame->IsCurrentTool( SCH_ACTIONS::drawArc )
                              || m_frame->IsCurrentTool( SCH_ACTIONS::drawBezier );
        const bool isPoly   = m_frame->IsCurrentTool( SCH_ACTIONS::drawSymbolPolygon );
        const bool isText   = m_frame->IsCurrentTool( SCH_ACTIONS::placeSymbolText )
                              || m_frame->IsCurrentTool( SCH_ACTIONS::drawSymbolTextBox );
        const bool isAnchor = m_frame->IsCurrentTool( SCH_ACTIONS::placeSymbolAnchor );
        const bool isDel    = m_frame->IsCurrentTool( ACTIONS::deleteTool );
        const bool isSelect = !( isPin || isLine || isRect || isArc || isPoly || isText || isAnchor || isDel );

        setActive( "tool_select", isSelect );
        setActive( "tool_pin", isPin );
        setActive( "tool_line", isLine );
        setActive( "tool_rect", isRect );
        setActive( "tool_arc", isArc );
        setActive( "tool_poly", isPoly );
        setActive( "tool_text", isText );
        setActive( "tool_anchor", isAnchor );
        setActive( "tool_delete", isDel );

        const bool showHidden = m_frame->GetShowInvisibleFields();
        if( auto* hf = FindItem( "hidden_fields" ) )
        {
            const wxString wantLbl = wxString::FromUTF8( showHidden ? "隐藏字段: 开" : "隐藏字段: 关" );
            const auto     wantIco = showHidden ? lixteen::studio_ui::StudioIcon::Eye
                                                : lixteen::studio_ui::StudioIcon::EyeOff;
            if( hf->label != wantLbl || hf->active != showHidden || hf->icon != wantIco )
            {
                hf->label  = wantLbl;
                hf->active = showHidden;
                hf->icon   = wantIco;
                changed    = true;
            }
        }

        if( auto* unitIt = FindItem( "unit_sel" ) )
        {
            LIB_SYMBOL* sym      = m_frame->GetCurSymbol();
            const int   cnt      = sym ? std::max( 1, sym->GetUnitCount() ) : 1;
            const bool  canPick  = ( cnt > 1 );
            wxString    wantLbl  = sym ? sym->GetUnitDisplayName( std::clamp( m_frame->GetUnit(), 1, cnt ), true )
                                       : wxString::FromUTF8( "单元 A" );
            if( !canPick )
                wantLbl = wxString::FromUTF8( "单单元" );
            if( unitIt->label != wantLbl || unitIt->enabled != canPick )
            {
                unitIt->label   = wantLbl;
                unitIt->enabled = canPick;
                changed         = true;
            }
        }

        if( changed )
            MarkDirty();
    }

    void showBanner( const wxString& aMsg, int aFlags = wxICON_INFORMATION )
    {
        if( m_frame && m_frame->GetInfoBar() )
            m_frame->GetInfoBar()->ShowMessage( aMsg, aFlags );
    }

    void fitBodyRectangleToCurrentUnit( LIB_SYMBOL* aSym, int aUnit )
    {
        const auto allPins = CollectSymbolPins( aSym );
        std::vector<library::SymbolPinRecord> unitPins;
        for( const auto& p : allPins )
            if( p.unit == aUnit || aUnit == 0 ) unitPins.push_back( p );
        if( unitPins.empty() ) return;

        const auto fit = library::ComputeSymbolAutoFitBox( unitPins, 2.54 );
        const int  halfW = schIUScale.mmToIU( fit.body_w_mm * 0.5 );
        const int  halfH = schIUScale.mmToIU( fit.body_h_mm * 0.5 );

        SCH_SHAPE* rect = nullptr;
        for( SCH_ITEM& itemRef : aSym->GetDrawItems() )
        {
            SCH_ITEM* item = &itemRef;
            if( item->Type() == SCH_SHAPE_T
                && ( item->GetUnit() == aUnit || item->GetUnit() == 0 ) )
            {
                auto* sh = static_cast<SCH_SHAPE*>( item );
                if( sh->GetShape() == SHAPE_T::RECTANGLE )
                {
                    rect = sh;
                    break;
                }
            }
        }
        if( !rect )
        {
            rect = new SCH_SHAPE( SHAPE_T::RECTANGLE );
            rect->SetUnit( aUnit );
            rect->SetBodyStyle( 1 );
            rect->SetFillMode( FILL_T::FILLED_WITH_BG_BODYCOLOR );
            aSym->AddDrawItem( rect );
        }
        rect->SetStart( VECTOR2I( -halfW, -halfH ) );
        rect->SetEnd( VECTOR2I( halfW, halfH ) );
    }

    void applyTopologyLayoutToUnit( LIB_SYMBOL* aSym, int aUnit, library::PinArrangementStyle aStyle )
    {
        std::vector<SCH_PIN*> unitSchPins = aSym->GetGraphicalPins( aUnit, 1 );
        if( unitSchPins.empty() ) return;

        std::vector<library::TabularPinRow> rows;
        std::map<std::string, SCH_PIN*>     pinByNum;
        for( SCH_PIN* pin : unitSchPins )
        {
            if( !pin ) continue;
            library::TabularPinRow r;
            r.number          = pin->GetNumber().ToUTF8().data();
            r.name            = pin->GetName().ToUTF8().data();
            r.electrical_type = ElecTypeToCanonical( pin->GetType() );
            r.side            = "auto";
            r.unit            = aUnit;
            rows.push_back( r );
            pinByNum[ r.number ] = pin;
        }

        const auto arranged = library::AutoGroupAndArrangePins( rows, aStyle, false );

        std::vector<library::TabularPinRow> left, right, top, bottom;
        for( const auto& r : arranged )
        {
            if( r.side == "right" )       right.push_back( r );
            else if( r.side == "top" )    top.push_back( r );
            else if( r.side == "bottom" ) bottom.push_back( r );
            else                          left.push_back( r );
        }

        std::vector<library::SymbolPinRecord> recs;
        for( const auto& r : arranged )
        {
            library::SymbolPinRecord sr;
            sr.name = r.name;
            sr.side = ( r.side == "right" ) ? "R" : ( r.side == "top" ? "T" : ( r.side == "bottom" ? "B" : "L" ) );
            recs.push_back( sr );
        }

        const int grid   = schIUScale.MilsToIU( 100 );
        const int pinLen = schIUScale.MilsToIU( 100 );

        auto buildSlots = []( const std::vector<library::TabularPinRow>& arr ) {
            std::vector<const library::TabularPinRow*> slots;
            std::string prevGrp;
            for( const auto& r : arr )
            {
                if( !prevGrp.empty() && prevGrp != r.group )
                    slots.push_back( nullptr );
                slots.push_back( &r );
                prevGrp = r.group;
            }
            return slots;
        };

        const auto lSlots = buildSlots( left );
        const auto rSlots = buildSlots( right );
        const auto fit    = library::ComputeSymbolAutoFitBox( recs, 2.54 );
        const int  rowsH  = std::max<int>( { static_cast<int>( lSlots.size() ), static_cast<int>( rSlots.size() ), 4 } );
        const int  halfW  = std::max( schIUScale.mmToIU( fit.body_w_mm * 0.5 ), grid * 3 );
        const int  halfH  = ( ( rowsH + 2 ) / 2 ) * grid;

        auto snapGrid = [&]( int v ) { return KiROUND( static_cast<double>( v ) / grid ) * grid; };

        int yStartL = snapGrid( -static_cast<int>( lSlots.size() - 1 ) * grid / 2 );
        for( std::size_t i = 0; i < lSlots.size(); ++i )
        {
            if( !lSlots[i] ) continue;
            if( auto it = pinByNum.find( lSlots[i]->number ); it != pinByNum.end() )
            {
                SCH_PIN* p = it->second;
                p->SetOrientation( PIN_ORIENTATION::PIN_RIGHT );
                p->SetLength( pinLen );
                p->SetPosition( VECTOR2I( -halfW - pinLen, yStartL + static_cast<int>( i ) * grid ) );
            }
        }
        int yStartR = snapGrid( -static_cast<int>( rSlots.size() - 1 ) * grid / 2 );
        for( std::size_t i = 0; i < rSlots.size(); ++i )
        {
            if( !rSlots[i] ) continue;
            if( auto it = pinByNum.find( rSlots[i]->number ); it != pinByNum.end() )
            {
                SCH_PIN* p = it->second;
                p->SetOrientation( PIN_ORIENTATION::PIN_LEFT );
                p->SetLength( pinLen );
                p->SetPosition( VECTOR2I( halfW + pinLen, yStartR + static_cast<int>( i ) * grid ) );
            }
        }
        if( !top.empty() )
        {
            int x0 = snapGrid( -static_cast<int>( top.size() - 1 ) * grid );
            for( std::size_t i = 0; i < top.size(); ++i )
            {
                if( auto it = pinByNum.find( top[i].number ); it != pinByNum.end() )
                {
                    SCH_PIN* p = it->second;
                    p->SetOrientation( PIN_ORIENTATION::PIN_DOWN );
                    p->SetLength( pinLen );
                    p->SetPosition( VECTOR2I( x0 + static_cast<int>( i ) * grid * 2, -halfH - pinLen ) );
                }
            }
        }
        if( !bottom.empty() )
        {
            int x0 = snapGrid( -static_cast<int>( bottom.size() - 1 ) * grid );
            for( std::size_t i = 0; i < bottom.size(); ++i )
            {
                if( auto it = pinByNum.find( bottom[i].number ); it != pinByNum.end() )
                {
                    SCH_PIN* p = it->second;
                    p->SetOrientation( PIN_ORIENTATION::PIN_UP );
                    p->SetLength( pinLen );
                    p->SetPosition( VECTOR2I( x0 + static_cast<int>( i ) * grid * 2, halfH + pinLen ) );
                }
            }
        }

        SCH_SHAPE* rect = nullptr;
        for( SCH_ITEM& itemRef : aSym->GetDrawItems() )
        {
            SCH_ITEM* item = &itemRef;
            if( item->Type() == SCH_SHAPE_T
                && ( item->GetUnit() == aUnit || item->GetUnit() == 0 ) )
            {
                auto* sh = static_cast<SCH_SHAPE*>( item );
                if( sh->GetShape() == SHAPE_T::RECTANGLE ) { rect = sh; break; }
            }
        }
        if( !rect )
        {
            rect = new SCH_SHAPE( SHAPE_T::RECTANGLE );
            rect->SetUnit( aUnit );
            rect->SetBodyStyle( 1 );
            rect->SetFillMode( FILL_T::FILLED_WITH_BG_BODYCOLOR );
            aSym->AddDrawItem( rect );
        }
        rect->SetStart( VECTOR2I( -halfW, -halfH ) );
        rect->SetEnd( VECTOR2I( halfW, halfH ) );

        if( SCH_FIELD* rf = aSym->GetField( FIELD_T::REFERENCE ) )
            rf->SetPosition( VECTOR2I( -halfW, -halfH - ( top.empty() ? grid : grid * 2 ) ) );
        if( SCH_FIELD* vf = aSym->GetField( FIELD_T::VALUE ) )
            vf->SetPosition( VECTOR2I( halfW, halfH + ( bottom.empty() ? grid : grid * 2 ) ) );
    }

    SYMBOL_EDIT_FRAME*           m_frame     = nullptr;
    library::PinArrangementStyle m_topoStyle = library::PinArrangementStyle::LeftRightOnly;
};

}  // namespace lixteen::sym_studio
