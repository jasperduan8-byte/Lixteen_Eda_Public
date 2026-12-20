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
#include <view/view.h>
#include <widgets/wx_infobar.h>

#include <wx/button.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace lixteen::sym_studio
{

inline ELECTRICAL_PINTYPE ParsePinElecType( const std::string& aStr )
{
    if( aStr == "input" )         return ELECTRICAL_PINTYPE::PT_INPUT;
    if( aStr == "output" )        return ELECTRICAL_PINTYPE::PT_OUTPUT;
    if( aStr == "bidirectional" ) return ELECTRICAL_PINTYPE::PT_BIDI;
    if( aStr == "tri_state" )     return ELECTRICAL_PINTYPE::PT_TRISTATE;
    if( aStr == "power_in" )      return ELECTRICAL_PINTYPE::PT_POWER_IN;
    if( aStr == "power_out" )     return ELECTRICAL_PINTYPE::PT_POWER_OUT;
    if( aStr == "open_collector" )return ELECTRICAL_PINTYPE::PT_OPENCOLLECTOR;
    if( aStr == "open_emitter" )  return ELECTRICAL_PINTYPE::PT_OPENEMITTER;
    if( aStr == "no_connect" )    return ELECTRICAL_PINTYPE::PT_NC;
    if( aStr == "free" )          return ELECTRICAL_PINTYPE::PT_NIC;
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
// Sleek Sequoia Studio Quickbar Mounted Inside SYMBOL_EDIT_FRAME
// ============================================================================
class LixteenSymStudioBar final : public wxPanel
{
public:
    explicit LixteenSymStudioBar( SYMBOL_EDIT_FRAME* aFrame )
        : wxPanel( aFrame, wxID_ANY, wxDefaultPosition, wxSize( -1, 34 ) ),
          m_frame( aFrame )
    {
        SetMinSize( wxSize( 420, 34 ) );
        auto* sizer = new wxBoxSizer( wxHORIZONTAL );

        auto addPill = [&]( const char* aLabel, const char* aTip, std::function<void()> aCb ) -> wxButton*
        {
            auto* btn = new wxButton( this, wxID_ANY, wxString::FromUTF8( aLabel ),
                                      wxDefaultPosition, wxSize( -1, 24 ), wxBU_EXACTFIT );
            btn->SetToolTip( wxString::FromUTF8( aTip ) );
            btn->Bind( wxEVT_BUTTON, [cb = std::move( aCb )]( wxCommandEvent& ) { cb(); } );
            m_buttons.push_back( btn );
            sizer->Add( btn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 4 );
            return btn;
        };

        addPill( "芯片封装线长 (Alt+D)", "导入原厂芯片内部打线长度/延时 Excel/CSV/.pkg（自动按球号和网络名匹配，更新 PCB 自动计入等长）",
                 [this]() { OpenBatchExcelDialog( "die" ); } );
        addPill( "Excel改引脚 (Shift+T)", "外部 Excel/CSV 导入按球号 Diff 一键更改引脚名称、电气类型与分区",
                 [this]() { OpenBatchExcelDialog( "excel" ); } );
        addPill( "批量放引脚 (A)", "按前缀、范围、BGA 球号序列与差分对一键落下整排 100mil 等距引脚",
                 [this]() { OpenBatchExcelDialog( "batch" ); } );
        addPill( "灵活分区/批改", "批量替换引脚名称、批量改电气类型、一键合并单区或拆 2 区（信号+电源）",
                 [this]() { OpenBatchExcelDialog( "unit" ); } );
        m_topoBtn = addPill( "拓扑重排 (Alt+R)", "按原理图拓扑智能重排引脚（双侧左入右出 / 四面顶电源底地）",
                             [this]() { CycleTopologyArrange(); } );
        addPill( "拟合外框 (B)", "按左右最长引脚名自动拟合零重叠最佳矩形外框并对齐 100mil 格点",
                 [this]() { RunAutoFitBodyBox(); } );
        addPill( "低有效 ~ (I)", "一键为选中引脚切换 ~{NAME} 低有效上划线与反相小圆圈",
                 [this]() { ToggleSelectedActiveLow(); } );
        addPill( "一键美化 (Ctrl+Shift+K)", "强制 100mil 格点吸附 + 统一 100mil 引脚长 + 拓扑重排 + 拟合防重叠外框",
                 [this]() { RunCleanAll(); } );

        sizer->AddStretchSpacer();

        m_srcBtn = new wxButton( this, wxID_ANY, wxString::FromUTF8( "SRC 体检 (F9)" ),
                                 wxDefaultPosition, wxSize( -1, 24 ), wxBU_EXACTFIT );
        m_srcBtn->SetToolTip( wxString::FromUTF8( "运行 8 项实时符号规范体检（格点 / 重号 / 外框重叠 / 芯片片内线长）" ) );
        m_srcBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { RunSrcReport( true ); } );
        sizer->Add( m_srcBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, 6 );

        SetSizer( sizer );
        ApplyTheme();
    }

    void ApplyTheme()
    {
        const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
        const bool isDark = ( mode == LIXTEEN_THEME_MODE::DARK );
        const bool isEye  = ( mode == LIXTEEN_THEME_MODE::EYECARE );

        const wxColour bg  = isDark ? wxColour( 27, 31, 39 ) : ( isEye ? wxColour( 234, 242, 236 ) : wxColour( 245, 247, 250 ) );
        const wxColour bbg = isDark ? wxColour( 40, 46, 58 ) : ( isEye ? wxColour( 244, 248, 245 ) : wxColour( 255, 255, 255 ) );
        const wxColour fg  = isDark ? wxColour( 234, 239, 247 ) : wxColour( 24, 30, 42 );

        SetBackgroundColour( bg );
        for( wxButton* b : m_buttons )
        {
            b->SetBackgroundColour( bbg );
            b->SetForegroundColour( fg );
        }
        if( m_srcBtn )
        {
            m_srcBtn->SetBackgroundColour( isDark ? wxColour( 22, 68, 52 ) : wxColour( 220, 252, 231 ) );
            m_srcBtn->SetForegroundColour( isDark ? wxColour( 110, 231, 183 ) : wxColour( 21, 128, 61 ) );
        }
        Refresh();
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

        // 1. Persist chip internal pin-to-die length map onto symbol property LX_PinDieMap
        const std::string dieMapJson = res.value( "pin_die_map_json", std::string() );
        if( !dieMapJson.empty() )
        {
            UpsertSymbolHiddenField( sym, wxString::FromUTF8( library::kSymbolPinDieMapFieldName ), dieMapJson );
        }

        // 2. Sync modified & newly added pins back onto live LIB_SYMBOL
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

    void CycleTopologyArrange()
    {
        LIB_SYMBOL* sym = m_frame ? m_frame->GetCurSymbol() : nullptr;
        if( !sym ) return;

        m_topoStyle = ( m_topoStyle == library::PinArrangementStyle::LeftRightOnly )
                          ? library::PinArrangementStyle::PowerTopGndBottom
                          : library::PinArrangementStyle::LeftRightOnly;

        m_frame->SaveCopyInUndoList( wxString::FromUTF8( "按原理图拓扑智能重排引脚" ), sym );
        applyTopologyLayoutToUnit( sym, m_frame->GetUnit(), m_topoStyle );
        m_frame->OnModify();
        m_frame->SyncView();
        RefreshSrcBadge();

        if( m_topoBtn )
        {
            m_topoBtn->SetLabel( wxString::FromUTF8(
                m_topoStyle == library::PinArrangementStyle::LeftRightOnly
                    ? "拓扑: 双侧 (Alt+R)" : "拓扑: 四面 (Alt+R)" ) );
            Layout();
        }
        showBanner( wxString::FromUTF8(
            m_topoStyle == library::PinArrangementStyle::LeftRightOnly
                ? "已按双侧原理图拓扑重排（左上电源 / 左下地 / 左入右出 + 组间 100mil 留白）"
                : "已按四面拓扑重排（顶电源 / 底地 / 左输入 / 右输出）" ) );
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
        LIB_SYMBOL* sym = m_frame ? m_frame->GetCurSymbol() : nullptr;
        if( !sym )
        {
            if( m_srcBtn ) m_srcBtn->SetLabel( wxString::FromUTF8( "SRC 体检 (F9)" ) );
            return;
        }
        const auto pins = CollectSymbolPins( sym );
        const BOX2I bodyBox = sym->GetBodyBoundingBox( m_frame->GetUnit(), 1, false, false );
        const double bodyW  = schIUScale.IUTomm( bodyBox.GetWidth() );
        const bool   hasRF  = ( sym->GetField( FIELD_T::REFERENCE ) != nullptr && sym->GetField( FIELD_T::VALUE ) != nullptr );
        const auto   checks = library::RunSymbolStudioSrc( pins, bodyW, {}, hasRF, 2.54 );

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

        if( m_srcBtn )
        {
            wxString dieTag = ( dieCnt > 0 ) ? wxString::Format( wxString::FromUTF8( " · 线长%d" ), dieCnt ) : wxString();
            if( errs == 0 && warns == 0 )
                m_srcBtn->SetLabel( wxString::FromUTF8( "SRC 通过 ✓" ) + dieTag );
            else
                m_srcBtn->SetLabel( wxString::Format( wxString::FromUTF8( "SRC:%d错/%d警" ), errs, warns ) + dieTag );
            Layout();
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

        // Update existing main rectangle or create one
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

        // Convert to SymbolPinRecord to compute zero-overlap box width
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
                    slots.push_back( nullptr ); // 100mil visual gap between functional groups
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

        // Place Left pins (note KiCad schematic Y increases downward in Eeschema 10)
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

        // Update or create clean body rectangle matching the rearranged pins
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
    std::vector<wxButton*>       m_buttons;
    wxButton*                    m_topoBtn   = nullptr;
    wxButton*                    m_srcBtn    = nullptr;
};

}  // namespace lixteen::sym_studio
