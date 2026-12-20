#include "sch_module_repeat_ui.h"

#include <dialog_shim.h>
#include <lixteen_theme_bridge.h>
#include <sch_edit_frame.h>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/listctrl.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>

namespace lixteen::sch_ui
{
namespace
{

wxString U8( const std::string& aStr )
{
    return wxString::FromUTF8( aStr );
}

std::string ToU8( const wxString& aStr )
{
    const wxScopedCharBuffer buf = aStr.utf8_str();
    return buf ? std::string( buf.data(), buf.length() ) : std::string();
}

wxString RoleDisplayZh( lixteen::sch::ModulePortRole aRole )
{
    switch( aRole )
    {
    case lixteen::sch::ModulePortRole::PerChannel: return wxString::FromUTF8( "独立总线 [1..N]" );
    case lixteen::sch::ModulePortRole::Shared:     return wxString::FromUTF8( "共享公共网" );
    case lixteen::sch::ModulePortRole::Internal:   return wxString::FromUTF8( "隐藏内部网" );
    }
    return wxString::FromUTF8( "独立总线 [1..N]" );
}

wxString SideDisplayZh( lixteen::sch::ModulePortSide aSide )
{
    return ( aSide == lixteen::sch::ModulePortSide::Right )
                   ? wxString::FromUTF8( "右侧" )
                   : wxString::FromUTF8( "左侧" );
}


class RepeatModuleConfigDialog : public DIALOG_SHIM
{
public:
    RepeatModuleConfigDialog( SCH_EDIT_FRAME*                              aFrame,
                              lixteen::sch::RepeatModuleSpec&              aSpec,
                              bool                                         aIsEditExisting,
                              const lixteen::sch::ModuleConnectivityAudit* aAudit ) :
            DIALOG_SHIM( aFrame, wxID_ANY,
                         aIsEditExisting ? wxString::FromUTF8( "复用模块设置（单块 ×N）" )
                                         : wxString::FromUTF8( "打包为清爽复用模块（极简单块 ×N）" ),
                         wxDefaultPosition, wxDefaultSize,
                         wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER ),
            m_spec( aSpec ),
            m_isEdit( aIsEditExisting ),
            m_audit( aAudit )
    {
        auto* root = new wxBoxSizer( wxVERTICAL );

        // Subtitle banner
        wxStaticText* subtitle = new wxStaticText(
                this, wxID_ANY,
                wxString::FromUTF8(
                        "图纸仅保留 1 个紧凑模块块（角标 ×N 路），双击即可直接编辑内部电路；BOM 与 PCB 自动展开全部真实器件。" ) );
        subtitle->Wrap( FromDIP( 560 ) );
        root->Add( subtitle, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

        // Audit status banner when editing existing module
        if( m_isEdit && m_audit )
        {
            const wxString stTxt = m_audit->IsAllClosed()
                                           ? wxString::Format( wxString::FromUTF8( "✓ 连通检查：%s" ),
                                                               U8( m_audit->summary_zh ) )
                                           : wxString::Format( wxString::FromUTF8( "⚠ 防漏连提示：%s" ),
                                                               U8( m_audit->summary_zh ) );
            auto* stLbl = new wxStaticText( this, wxID_ANY, stTxt );
            wxFont f    = stLbl->GetFont();
            f.MakeBold();
            stLbl->SetFont( f );
            stLbl->SetForegroundColour( m_audit->IsAllClosed() ? wxColour( 22, 163, 74 )
                                                               : wxColour( 220, 38, 38 ) );
            root->Add( stLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );
        }

        // Section 1: Module Name & Repeat Count
        auto* cfgBox = new wxStaticBoxSizer( wxVERTICAL, this, wxString::FromUTF8( "模块名称与复用路数" ) );
        auto* grid   = new wxFlexGridSizer( 2, FromDIP( 8 ), FromDIP( 10 ) );
        grid->AddGrowableCol( 1, 1 );

        grid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "模块名称：" ) ),
                   0, wxALIGN_CENTER_VERTICAL );
        m_nameCtrl = new wxTextCtrl( this, wxID_ANY, U8( m_spec.module_name ) );
        grid->Add( m_nameCtrl, 1, wxEXPAND );

        grid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "复用路数 (×N)：" ) ),
                   0, wxALIGN_CENTER_VERTICAL );
        auto* countRow = new wxBoxSizer( wxHORIZONTAL );
        m_countSpin    = new wxSpinCtrl( this, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                         FromDIP( wxSize( 78, -1 ) ), wxSP_ARROW_KEYS, 1, 64,
                                         std::clamp( m_spec.repeat_count, 1, 64 ) );
        countRow->Add( m_countSpin, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

        const int presets[] = { 2, 4, 8, 12, 16 };
        for( int p : presets )
        {
            auto* btn = new wxButton( this, wxID_ANY, wxString::Format( wxS( "×%d" ), p ),
                                      wxDefaultPosition, FromDIP( wxSize( 44, 26 ) ) );
            btn->Bind( wxEVT_BUTTON, [this, p]( wxCommandEvent& )
            {
                m_countSpin->SetValue( p );
                refreshPreview();
            } );
            countRow->Add( btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
        }
        grid->Add( countRow, 1, wxEXPAND );

        grid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "位号编号规则：" ) ),
                   0, wxALIGN_CENTER_VERTICAL );
        m_refRuleChoice = new wxChoice( this, wxID_ANY );
        m_refRuleChoice->Append( wxString::FromUTF8( "按通道×100 分组（R101, R201, R301...）" ) );
        m_refRuleChoice->Append( wxString::FromUTF8( "通道后缀（R1_1, R1_2, R1_3...）" ) );
        m_refRuleChoice->Append( wxString::FromUTF8( "自然顺序递增（R1, R2, R3...）" ) );
        m_refRuleChoice->SetSelection( static_cast<int>( m_spec.ref_rule ) );
        grid->Add( m_refRuleChoice, 1, wxEXPAND );

        grid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "网络后缀与起点：" ) ),
                   0, wxALIGN_CENTER_VERTICAL );
        auto* netRow = new wxBoxSizer( wxHORIZONTAL );
        m_suffixChoice = new wxChoice( this, wxID_ANY );
        m_suffixChoice->Append( wxString::FromUTF8( "下划线编号（PWM_1..N → PWM_[1..N]）" ) );
        m_suffixChoice->Append( wxString::FromUTF8( "通道前缀（PWM_CH1..N → PWM_CH[1..N]）" ) );
        m_suffixChoice->Append( wxString::FromUTF8( "直接编号（PWM1..N → PWM[1..N]）" ) );
        m_suffixChoice->SetSelection( static_cast<int>( m_spec.net_suffix ) );
        netRow->Add( m_suffixChoice, 1, wxEXPAND | wxRIGHT, FromDIP( 6 ) );

        m_startChoice = new wxChoice( this, wxID_ANY );
        m_startChoice->Append( wxString::FromUTF8( "从 CH1 起" ) );
        m_startChoice->Append( wxString::FromUTF8( "从 CH0 起" ) );
        m_startChoice->SetSelection( m_spec.start_index == 0 ? 1 : 0 );
        netRow->Add( m_startChoice, 0, wxALIGN_CENTER_VERTICAL );
        grid->Add( netRow, 1, wxEXPAND );

        cfgBox->Add( grid, 0, wxEXPAND | wxALL, FromDIP( 6 ) );
        root->Add( cfgBox, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

        // Section 2: Auto-classified ports list
        auto* portBox = new wxStaticBoxSizer(
                wxVERTICAL, this,
                wxString::FromUTF8( "对外端口与共享网络（双击行可循环切换角色）" ) );

        m_portList = new wxListCtrl( this, wxID_ANY, wxDefaultPosition, FromDIP( wxSize( 560, 165 ) ),
                                     wxLC_REPORT | wxLC_SINGLE_SEL | wxBORDER_SUNKEN );
        m_portList->AppendColumn( wxString::FromUTF8( "端口基名" ), wxLIST_FORMAT_LEFT, FromDIP( 125 ) );
        m_portList->AppendColumn( wxString::FromUTF8( "连接角色" ), wxLIST_FORMAT_LEFT, FromDIP( 130 ) );
        m_portList->AppendColumn( wxString::FromUTF8( "外壳方位" ), wxLIST_FORMAT_LEFT, FromDIP( 75 ) );
        m_portList->AppendColumn( wxString::FromUTF8( "总线/网络生成预览" ), wxLIST_FORMAT_LEFT, FromDIP( 210 ) );
        portBox->Add( m_portList, 1, wxEXPAND | wxALL, FromDIP( 4 ) );

        auto* portBtnRow = new wxBoxSizer( wxHORIZONTAL );
        auto* btnRole    = new wxButton( this, wxID_ANY, wxString::FromUTF8( "切换角色（独立/共享/内部）" ) );
        auto* btnSide    = new wxButton( this, wxID_ANY, wxString::FromUTF8( "切换方位（左/右）" ) );
        portBtnRow->Add( btnRole, 0, wxRIGHT, FromDIP( 6 ) );
        portBtnRow->Add( btnSide, 0 );
        portBox->Add( portBtnRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 4 ) );
        root->Add( portBox, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );

        // Live summary preview line
        m_previewLbl = new wxStaticText( this, wxID_ANY, wxEmptyString );
        root->Add( m_previewLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );

        // Bottom actions
        auto* bottomRow = new wxBoxSizer( wxHORIZONTAL );
        if( m_isEdit )
        {
            auto* btnEnter  = new wxButton( this, wxID_ANY, wxString::FromUTF8( "进入内部电路" ) );
            auto* btnUnpack = new wxButton( this, wxID_ANY, wxString::FromUTF8( "展开为平铺电路" ) );
            btnEnter->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
            {
                m_action = RepeatModuleDialogAction::EnterInternal;
                EndModal( wxID_OK );
            } );
            btnUnpack->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
            {
                m_action = RepeatModuleDialogAction::UnpackToFlat;
                EndModal( wxID_OK );
            } );
            bottomRow->Add( btnEnter, 0, wxRIGHT, FromDIP( 6 ) );
            bottomRow->Add( btnUnpack, 0, wxRIGHT, FromDIP( 6 ) );
        }
        bottomRow->AddStretchSpacer( 1 );
        auto* btnCancel = new wxButton( this, wxID_CANCEL, wxString::FromUTF8( "取消" ) );
        auto* btnOk     = new wxButton( this, wxID_OK,
                                        m_isEdit ? wxString::FromUTF8( "应用并刷新全部通道" )
                                                 : wxString::FromUTF8( "一键打包折叠 (×N)" ) );
        btnOk->SetDefault();
        bottomRow->Add( btnCancel, 0, wxRIGHT, FromDIP( 6 ) );
        bottomRow->Add( btnOk, 0 );
        root->Add( bottomRow, 0, wxEXPAND | wxALL, FromDIP( 12 ) );

        SetSizerAndFit( root );
        CentreOnParent();

        // Bindings
        m_nameCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& ) { refreshPreview(); } );
        m_countSpin->Bind( wxEVT_SPINCTRL, [this]( wxSpinEvent& ) { refreshPreview(); } );
        m_refRuleChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { refreshPreview(); } );
        m_suffixChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { refreshPreview(); } );
        m_startChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) { refreshPreview(); } );

        btnRole->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { cycleSelectedPortRole(); } );
        btnSide->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { toggleSelectedPortSide(); } );
        m_portList->Bind( wxEVT_LIST_ITEM_ACTIVATED, [this]( wxListEvent& ) { cycleSelectedPortRole(); } );

        btnOk->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
        {
            pullUiToSpec();
            m_action = RepeatModuleDialogAction::Apply;
            EndModal( wxID_OK );
        } );

        LixteenApplyRecursiveDialogTheme( this, true );
        refreshPortTable();
        refreshPreview();
    }

    RepeatModuleDialogAction GetAction() const { return m_action; }

private:
    void pullUiToSpec()
    {
        std::string nm = ToU8( m_nameCtrl->GetValue().Trim( true ).Trim( false ) );
        if( nm.empty() )
            nm = "MOD_BLOCK";
        m_spec.module_name  = nm;
        m_spec.repeat_count = std::clamp( m_countSpin->GetValue(), 1, 64 );
        m_spec.start_index  = ( m_startChoice->GetSelection() == 1 ) ? 0 : 1;

        const int rSel = m_refRuleChoice->GetSelection();
        m_spec.ref_rule = ( rSel == 1 ) ? lixteen::sch::ModuleRefRule::Suffix
                                        : ( rSel == 2 ? lixteen::sch::ModuleRefRule::Sequential
                                                      : lixteen::sch::ModuleRefRule::Ch100 );
        const int sSel = m_suffixChoice->GetSelection();
        m_spec.net_suffix = ( sSel == 1 ) ? lixteen::sch::ModuleNetSuffix::Ch
                                          : ( sSel == 2 ? lixteen::sch::ModuleNetSuffix::Plain
                                                        : lixteen::sch::ModuleNetSuffix::Underscore );
    }

    void refreshPortTable()
    {
        pullUiToSpec();
        const long prevSel = m_portList->GetNextItem( -1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED );
        m_portList->DeleteAllItems();

        for( size_t i = 0; i < m_spec.ports.size(); ++i )
        {
            const auto& p   = m_spec.ports[i];
            const long  row = m_portList->InsertItem( static_cast<long>( i ), U8( p.base_name ) );
            m_portList->SetItem( row, 1, RoleDisplayZh( p.role ) );
            m_portList->SetItem( row, 2,
                                 p.role == lixteen::sch::ModulePortRole::PerChannel
                                         ? SideDisplayZh( p.side )
                                         : wxString::FromUTF8( "—" ) );

            wxString preview;
            if( p.role == lixteen::sch::ModulePortRole::PerChannel )
            {
                const std::string bus = lixteen::sch::FormatBusVectorLabel(
                        p.base_name, m_spec.net_suffix, m_spec.start_index, m_spec.repeat_count );
                preview = U8( bus );
            }
            else if( p.role == lixteen::sch::ModulePortRole::Shared )
            {
                preview = U8( p.base_name ) + wxString::FromUTF8( "（全路共享）" );
            }
            else
            {
                preview = wxString::FromUTF8( "每路内部独立隔离" );
            }
            m_portList->SetItem( row, 3, preview );
        }

        if( prevSel >= 0 && prevSel < static_cast<long>( m_spec.ports.size() ) )
            m_portList->SetItemState( prevSel, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED );
    }

    void refreshPreview()
    {
        pullUiToSpec();
        refreshPortTableOnlyPreviewCol();

        int perChCnt = 0;
        for( const auto& p : m_spec.ports )
        {
            if( p.role == lixteen::sch::ModulePortRole::PerChannel )
                ++perChCnt;
        }
        const int totalParts = std::max( 0, m_spec.parts_per_channel ) * m_spec.repeat_count;
        const std::string exRef1 = lixteen::sch::ComputeChannelRefDes(
                "R", 1, 2, 0, m_spec.start_index, m_spec.ref_rule, {} );
        const std::string exRef2 = lixteen::sch::ComputeChannelRefDes(
                "R", 1, 2, std::min( 1, m_spec.repeat_count - 1 ), m_spec.start_index, m_spec.ref_rule, {} );

        m_previewLbl->SetLabel( wxString::Format(
                wxString::FromUTF8( "预览：1 个折叠模块块 [×%d 路 · %d 个对外总线口 · 共 %d 颗器件 · 位号示例 %s / %s]" ),
                m_spec.repeat_count, perChCnt, totalParts, U8( exRef1 ), U8( exRef2 ) ) );
    }

    void refreshPortTableOnlyPreviewCol()
    {
        if( m_portList->GetItemCount() != static_cast<int>( m_spec.ports.size() ) )
        {
            refreshPortTable();
            return;
        }
        for( size_t i = 0; i < m_spec.ports.size(); ++i )
        {
            const auto& p = m_spec.ports[i];
            wxString    preview;
            if( p.role == lixteen::sch::ModulePortRole::PerChannel )
            {
                preview = U8( lixteen::sch::FormatBusVectorLabel(
                        p.base_name, m_spec.net_suffix, m_spec.start_index, m_spec.repeat_count ) );
            }
            else if( p.role == lixteen::sch::ModulePortRole::Shared )
            {
                preview = U8( p.base_name ) + wxString::FromUTF8( "（全路共享）" );
            }
            else
            {
                preview = wxString::FromUTF8( "每路内部独立隔离" );
            }
            m_portList->SetItem( static_cast<long>( i ), 3, preview );
        }
    }

    void cycleSelectedPortRole()
    {
        const long sel = m_portList->GetNextItem( -1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED );
        if( sel < 0 || sel >= static_cast<long>( m_spec.ports.size() ) )
            return;
        auto& p = m_spec.ports[static_cast<size_t>( sel )];
        if( p.is_power_symbol )
            return; // Power symbols always stay shared
        if( p.role == lixteen::sch::ModulePortRole::PerChannel )
            p.role = lixteen::sch::ModulePortRole::Shared;
        else if( p.role == lixteen::sch::ModulePortRole::Shared )
            p.role = lixteen::sch::ModulePortRole::Internal;
        else
            p.role = lixteen::sch::ModulePortRole::PerChannel;
        refreshPortTable();
        refreshPreview();
    }

    void toggleSelectedPortSide()
    {
        const long sel = m_portList->GetNextItem( -1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED );
        if( sel < 0 || sel >= static_cast<long>( m_spec.ports.size() ) )
            return;
        auto& p = m_spec.ports[static_cast<size_t>( sel )];
        p.side = ( p.side == lixteen::sch::ModulePortSide::Left )
                         ? lixteen::sch::ModulePortSide::Right
                         : lixteen::sch::ModulePortSide::Left;
        refreshPortTable();
    }

    lixteen::sch::RepeatModuleSpec&              m_spec;
    bool                                         m_isEdit = false;
    const lixteen::sch::ModuleConnectivityAudit* m_audit  = nullptr;
    RepeatModuleDialogAction                     m_action = RepeatModuleDialogAction::Cancel;

    wxTextCtrl*   m_nameCtrl      = nullptr;
    wxSpinCtrl*   m_countSpin     = nullptr;
    wxChoice*     m_refRuleChoice = nullptr;
    wxChoice*     m_suffixChoice  = nullptr;
    wxChoice*     m_startChoice   = nullptr;
    wxListCtrl*   m_portList      = nullptr;
    wxStaticText* m_previewLbl    = nullptr;
};


class ModuleFanoutDialog : public DIALOG_SHIM
{
public:
    ModuleFanoutDialog( SCH_EDIT_FRAME*                          aFrame,
                        const std::string&                       aTargetSymbolRef,
                        const std::vector<ModuleFanoutTarget>&   aTargets,
                        const std::vector<ExternalPinCandidate>& aPins ) :
            DIALOG_SHIM( aFrame, wxID_ANY,
                         wxString::Format( wxString::FromUTF8( "从复用模块批量挂接引脚 → %s" ),
                                           U8( aTargetSymbolRef ) ),
                         wxDefaultPosition, wxDefaultSize,
                         wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER ),
            m_targets( aTargets ),
            m_pins( aPins )
    {
        auto* root = new wxBoxSizer( wxVERTICAL );
        auto* grid = new wxFlexGridSizer( 2, FromDIP( 8 ), FromDIP( 10 ) );
        grid->AddGrowableCol( 1, 1 );

        grid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "来源模块与总线：" ) ),
                   0, wxALIGN_CENTER_VERTICAL );
        m_targetChoice = new wxChoice( this, wxID_ANY );
        int defaultTarget = 0;
        for( size_t i = 0; i < m_targets.size(); ++i )
        {
            const auto&       t   = m_targets[i];
            const std::string bus = lixteen::sch::FormatBusVectorLabel(
                    t.port_base, t.net_suffix, t.start_index, t.repeat_count );
            const wxString tag = ( t.missing_count > 0 )
                                         ? wxString::Format( wxString::FromUTF8( "（漏连 %d 路）" ), t.missing_count )
                                         : wxString::FromUTF8( "（已闭环）" );
            m_targetChoice->Append( U8( t.module_name + " · " + bus ) + tag );
            if( t.missing_count > 0 && defaultTarget == 0 && m_targets[0].missing_count == 0 )
                defaultTarget = static_cast<int>( i );
        }
        m_targetChoice->SetSelection( defaultTarget );
        grid->Add( m_targetChoice, 1, wxEXPAND );

        grid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "引脚筛选方位：" ) ),
                   0, wxALIGN_CENTER_VERTICAL );
        m_sideChoice = new wxChoice( this, wxID_ANY );
        m_sideChoice->Append( wxString::FromUTF8( "全部空闲引脚（自动顺序）" ) );
        m_sideChoice->Append( wxString::FromUTF8( "仅右侧引脚" ) );
        m_sideChoice->Append( wxString::FromUTF8( "仅左侧引脚" ) );
        m_sideChoice->Append( wxString::FromUTF8( "仅上方引脚" ) );
        m_sideChoice->Append( wxString::FromUTF8( "仅下方引脚" ) );
        m_sideChoice->SetSelection( 0 );
        grid->Add( m_sideChoice, 1, wxEXPAND );

        grid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "起始空闲引脚：" ) ),
                   0, wxALIGN_CENTER_VERTICAL );
        m_startPinChoice = new wxChoice( this, wxID_ANY );
        grid->Add( m_startPinChoice, 1, wxEXPAND );

        grid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "步进与顺序：" ) ),
                   0, wxALIGN_CENTER_VERTICAL );
        auto* stepRow = new wxBoxSizer( wxHORIZONTAL );
        m_stepChoice  = new wxChoice( this, wxID_ANY );
        m_stepChoice->Append( wxString::FromUTF8( "连续递增 (+1)" ) );
        m_stepChoice->Append( wxString::FromUTF8( "隔脚跳步 (+2 留空脚)" ) );
        m_stepChoice->SetSelection( 0 );
        stepRow->Add( m_stepChoice, 1, wxEXPAND | wxRIGHT, FromDIP( 8 ) );

        m_reverseChk = new wxCheckBox( this, wxID_ANY, wxString::FromUTF8( "倒序挂载" ) );
        stepRow->Add( m_reverseChk, 0, wxALIGN_CENTER_VERTICAL );
        grid->Add( stepRow, 1, wxEXPAND );

        root->Add( grid, 0, wxEXPAND | wxALL, FromDIP( 12 ) );

        m_onlyMissingChk = new wxCheckBox(
                this, wxID_ANY,
                wxString::FromUTF8( "仅补齐未连接的漏连网络（推荐，不动已挂接的旧引脚）" ) );
        m_onlyMissingChk->SetValue( !m_targets.empty() && m_targets[static_cast<size_t>( defaultTarget )].missing_count > 0 );
        root->Add( m_onlyMissingChk, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 12 ) );

        m_busSpineChk = new wxCheckBox(
                this, wxID_ANY,
                wxString::FromUTF8( "同步在引线外侧绘制汇总总线主干（45° 总线分支）" ) );
        m_busSpineChk->SetValue( false );
        root->Add( m_busSpineChk, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

        m_previewTxt = new wxStaticText( this, wxID_ANY, wxEmptyString );
        m_previewTxt->Wrap( FromDIP( 480 ) );
        root->Add( m_previewTxt, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

        auto* btns = CreateStdDialogButtonSizer( wxOK | wxCANCEL );
        if( auto* okBtn = dynamic_cast<wxButton*>( FindWindow( wxID_OK ) ) )
            okBtn->SetLabel( wxString::FromUTF8( "一键批量挂接" ) );
        if( auto* cancelBtn = dynamic_cast<wxButton*>( FindWindow( wxID_CANCEL ) ) )
            cancelBtn->SetLabel( wxString::FromUTF8( "取消" ) );
        root->Add( btns, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 12 ) );

        SetSizerAndFit( root );
        CentreOnParent();

        auto onChanged = [this]( wxCommandEvent& ) { refreshPreview(); };
        m_targetChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            const int idx = m_targetChoice->GetSelection();
            if( idx >= 0 && idx < static_cast<int>( m_targets.size() ) )
                m_onlyMissingChk->SetValue( m_targets[static_cast<size_t>( idx )].missing_count > 0 );
            refreshPreview();
        } );
        m_sideChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            rebuildPinList();
            refreshPreview();
        } );
        m_startPinChoice->Bind( wxEVT_CHOICE, onChanged );
        m_stepChoice->Bind( wxEVT_CHOICE, onChanged );
        m_reverseChk->Bind( wxEVT_CHECKBOX, onChanged );
        m_onlyMissingChk->Bind( wxEVT_CHECKBOX, onChanged );

        LixteenApplyRecursiveDialogTheme( this, true );
        rebuildPinList();
        refreshPreview();
    }

    ModuleFanoutDialogResult GetResult() const
    {
        ModuleFanoutDialogResult r;
        r.confirmed       = true;
        r.target_index    = std::max( 0, m_targetChoice->GetSelection() );
        r.side_filter     = currentSideFilter();
        r.start_pin_index = std::max( 0, m_startPinChoice->GetSelection() );
        r.pin_step        = ( m_stepChoice->GetSelection() == 1 ) ? 2 : 1;
        r.reverse_order   = m_reverseChk->GetValue();
        r.only_missing    = m_onlyMissingChk->GetValue();
        r.draw_bus_spine  = m_busSpineChk->GetValue();
        r.stub_length_mm  = 5.08;
        return r;
    }

private:
    std::string currentSideFilter() const
    {
        switch( m_sideChoice->GetSelection() )
        {
        case 1:  return "right";
        case 2:  return "left";
        case 3:  return "top";
        case 4:  return "bottom";
        default: return "auto";
        }
    }

    void rebuildPinList()
    {
        const std::string side = currentSideFilter();
        m_filteredFreePins.clear();
        m_startPinChoice->Clear();

        for( const auto& p : m_pins )
        {
            if( p.already_connected )
                continue;
            if( side != "auto" && p.side != side )
                continue;
            m_filteredFreePins.push_back( p );
            const std::string lbl = "Pin " + p.pin_number
                                    + ( p.pin_name.empty() ? std::string() : ( " (" + p.pin_name + ")" ) );
            m_startPinChoice->Append( U8( lbl ) );
        }
        if( m_startPinChoice->GetCount() > 0 )
            m_startPinChoice->SetSelection( 0 );
    }

    void refreshPreview()
    {
        const int tIdx = m_targetChoice->GetSelection();
        if( tIdx < 0 || tIdx >= static_cast<int>( m_targets.size() ) )
            return;

        const auto& t    = m_targets[static_cast<size_t>( tIdx )];
        const int   step = ( m_stepChoice->GetSelection() == 1 ) ? 2 : 1;
        const auto  plan = lixteen::sch::PlanExternalPinFanoutSequence(
                t.port_base, t.repeat_count, t.start_index, t.net_suffix, t.connected_nets,
                m_onlyMissingChk->GetValue(), step, m_reverseChk->GetValue() );

        if( plan.empty() )
        {
            m_previewTxt->SetLabel( wxString::FromUTF8( "当前目标总线的全部通道均已连接（如需强制重挂，请取消勾选「仅补齐漏连」）。" ) );
            return;
        }
        if( m_filteredFreePins.empty() )
        {
            m_previewTxt->SetLabel( wxString::FromUTF8( "⚠ 所选方位没有空闲引脚，请切换其他方位或更换起始器件。" ) );
            return;
        }

        const int   startIdx = std::max( 0, m_startPinChoice->GetSelection() );
        wxString    preview  = wxString::Format( wxString::FromUTF8( "将生成 %zu 路短引线 + 全局标号：" ), plan.size() );
        size_t      shown    = 0;
        for( const auto& a : plan )
        {
            const int pinIdx = startIdx + a.pin_slot_offset;
            if( pinIdx < 0 || pinIdx >= static_cast<int>( m_filteredFreePins.size() ) )
                break;
            if( shown > 0 )
                preview += wxS( "、" );
            if( shown < 4 )
            {
                const auto& pin = m_filteredFreePins[static_cast<size_t>( pinIdx )];
                const std::string pn = pin.pin_name.empty() ? ( "P" + pin.pin_number ) : pin.pin_name;
                preview += U8( pn + "←" + a.net_name );
            }
            ++shown;
        }
        if( shown > 4 )
            preview += wxString::Format( wxString::FromUTF8( " …（共 %zu 脚）" ), shown );
        m_previewTxt->SetLabel( preview );
    }

    const std::vector<ModuleFanoutTarget>&   m_targets;
    const std::vector<ExternalPinCandidate>& m_pins;
    std::vector<ExternalPinCandidate>        m_filteredFreePins;

    wxChoice*     m_targetChoice   = nullptr;
    wxChoice*     m_sideChoice     = nullptr;
    wxChoice*     m_startPinChoice = nullptr;
    wxChoice*     m_stepChoice     = nullptr;
    wxCheckBox*   m_reverseChk     = nullptr;
    wxCheckBox*   m_onlyMissingChk = nullptr;
    wxCheckBox*   m_busSpineChk    = nullptr;
    wxStaticText* m_previewTxt     = nullptr;
};

} // namespace


RepeatModuleDialogAction ShowRepeatModuleDialog(
        SCH_EDIT_FRAME*                              aFrame,
        lixteen::sch::RepeatModuleSpec&              aSpec,
        bool                                         aIsEditExisting,
        const lixteen::sch::ModuleConnectivityAudit* aAudit )
{
    RepeatModuleConfigDialog dlg( aFrame, aSpec, aIsEditExisting, aAudit );
    if( dlg.ShowModal() != wxID_OK )
        return RepeatModuleDialogAction::Cancel;
    return dlg.GetAction();
}


ModuleFanoutDialogResult ShowModuleFanoutDialog(
        SCH_EDIT_FRAME*                          aFrame,
        const std::string&                       aTargetSymbolRef,
        const std::vector<ModuleFanoutTarget>&   aTargets,
        const std::vector<ExternalPinCandidate>& aPins )
{
    ModuleFanoutDialogResult res;
    if( aTargets.empty() )
        return res;
    ModuleFanoutDialog dlg( aFrame, aTargetSymbolRef, aTargets, aPins );
    if( dlg.ShowModal() == wxID_OK )
        res = dlg.GetResult();
    return res;
}

} // namespace lixteen::sch_ui
