///////////////////////////////////////////////////////////////////////////
// Lixteen EDA macOS-styled PCB Constraints Base Panel
///////////////////////////////////////////////////////////////////////////

#include "panel_setup_constraints_base.h"

#include <lixteen_theme_bridge.h>
#include <widgets/ui_common.h>

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <memory>

namespace
{
class MacInputShell : public wxPanel
{
public:
    MacInputShell( wxWindow* aParent, wxTextCtrl*& aOutCtrl, const wxString& aTipText ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenMacInputShell" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        wxBoxSizer* sz = new wxBoxSizer( wxHORIZONTAL );
        m_ctrl = new wxTextCtrl( this, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                 wxSize( FromDIP( 84 ), -1 ), wxBORDER_NONE );
        m_ctrl->SetMinSize( wxSize( FromDIP( 84 ), FromDIP( 19 ) ) );
        m_ctrl->SetToolTip( aTipText );
        sz->Add( m_ctrl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 4 ) );
        SetSizer( sz );
        SetMinSize( wxSize( FromDIP( 96 ), FromDIP( 28 ) ) );
        aOutCtrl = m_ctrl;

        m_ctrl->Bind( wxEVT_SET_FOCUS, [this]( wxFocusEvent& e )
        {
            m_focused = true;
            Refresh();
            e.Skip();
        } );
        m_ctrl->Bind( wxEVT_KILL_FOCUS, [this]( wxFocusEvent& e )
        {
            m_focused = false;
            Refresh();
            e.Skip();
        } );
        Bind( wxEVT_PAINT, &MacInputShell::onPaint, this );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.cardBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( gc->CreateBrush( wxBrush( pal.inputBg ) ) );
            const wxColour bdr = m_focused ? pal.accentBlue : pal.btnCapsuleBorder;
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( bdr, m_focused ? 1.5 : 1.0 ) ) );
            gc->DrawRoundedRectangle( 0.75, 0.75,
                                      std::max( 2.0, sz.x - 1.5 ),
                                      std::max( 2.0, sz.y - 1.5 ),
                                      FromDIP( 6 ) );
        }
    }

    wxTextCtrl* m_ctrl    = nullptr;
    bool        m_focused = false;
};

class MacRulesCardPanel : public wxPanel
{
public:
    MacRulesCardPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxTAB_TRAVERSAL | wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE,
                     wxS( "LixteenMacCard" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        Bind( wxEVT_PAINT, &MacRulesCardPanel::onPaint, this );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );

        const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
        const wxColour            outerBg  = pal.chromeBg;
        const wxColour            cardBg   = pal.cardBg;
        const wxColour            hairline = pal.hairline;

        const wxSize sz = GetClientSize();
        dc.SetBackground( wxBrush( outerBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( gc->CreateBrush( wxBrush( cardBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( hairline, 1.0 ) ) );
            gc->DrawRoundedRectangle( 0.5, 0.5,
                                      std::max( 2.0, sz.x - 1.0 ),
                                      std::max( 2.0, sz.y - 1.0 ),
                                      FromDIP( 10 ) );
        }
    }
};

static MacRulesCardPanel* MakeCardWithTitle( wxWindow* aParent, const wxString& aTitle,
                                             const wxString& aSubtitle, wxBoxSizer*& aOutBody )
{
    MacRulesCardPanel* card = new MacRulesCardPanel( aParent );
    wxBoxSizer*        root = new wxBoxSizer( wxVERTICAL );
    card->SetSizer( root );

    wxBoxSizer* hdr = new wxBoxSizer( wxVERTICAL );
    wxStaticText* titleLbl = new wxStaticText( card, wxID_ANY, aTitle );
    wxFont tf = titleLbl->GetFont();
    tf.SetWeight( wxFONTWEIGHT_BOLD );
    titleLbl->SetFont( tf );
    hdr->Add( titleLbl, 0, wxBOTTOM, card->FromDIP( 2 ) );

    if( !aSubtitle.IsEmpty() )
    {
        wxStaticText* subLbl = new wxStaticText( card, wxID_ANY, aSubtitle );
        subLbl->SetName( wxS( "LixteenMacMuted" ) );
        wxFont sf = subLbl->GetFont();
        sf.SetPointSize( std::max( 8, sf.GetPointSize() - 1 ) );
        subLbl->SetFont( sf );
        hdr->Add( subLbl, 0 );
    }

    root->Add( hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, card->FromDIP( 14 ) );

    wxPanel* divider = new wxPanel( card, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    divider->SetName( wxS( "LixteenHairline" ) );
    root->Add( divider, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, card->FromDIP( 8 ) );

    aOutBody = new wxBoxSizer( wxVERTICAL );
    root->Add( aOutBody, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, card->FromDIP( 12 ) );
    return card;
}
} // namespace


PANEL_SETUP_CONSTRAINTS_BASE::PANEL_SETUP_CONSTRAINTS_BASE( wxWindow* parent, wxWindowID id,
                                                            const wxPoint& pos, const wxSize& size,
                                                            long style, const wxString& name ) :
        wxPanel( parent, id, pos, size, style, name )
{
    wxBoxSizer* bMainSizer = new wxBoxSizer( wxVERTICAL );

    m_scrolledWindow = new wxScrolledWindow( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL );
    m_scrolledWindow->SetScrollRate( 0, FromDIP( 10 ) );

    wxBoxSizer* bColumns = new wxBoxSizer( wxHORIZONTAL );
    wxBoxSizer* leftCol  = new wxBoxSizer( wxVERTICAL );
    wxBoxSizer* rightCol = new wxBoxSizer( wxVERTICAL );

    auto addUnitRow = [&]( wxWindow* card, wxFlexGridSizer* fg, wxStaticBitmap*& bmp,
                           const wxString& labelText, wxStaticText*& lbl,
                           const wxString& tipText, wxTextCtrl*& ctrl,
                           wxStaticText*& units )
    {
        bmp = new wxStaticBitmap( card, wxID_ANY, wxNullBitmap, wxDefaultPosition, wxDefaultSize, 0 );
        fg->Add( bmp, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

        lbl = new wxStaticText( card, wxID_ANY, labelText );
        lbl->SetToolTip( tipText );
        fg->Add( lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

        auto* shell = new MacInputShell( card, ctrl, tipText );
        fg->Add( shell, 0, wxALIGN_CENTER_VERTICAL | wxEXPAND );

        units = new wxStaticText( card, wxID_ANY, _( "mm" ) );
        fg->Add( units, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 5 ) );

        wxStaticText* dual = new wxStaticText( card, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                               wxSize( FromDIP( 68 ), -1 ), wxALIGN_RIGHT | wxST_NO_AUTORESIZE );
        dual->SetName( wxS( "LixteenMacMuted" ) );
        wxFont df = dual->GetFont();
        df.SetPointSize( std::max( 8, df.GetPointSize() - 1 ) );
        dual->SetFont( df );
        fg->Add( dual, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 6 ) );
        m_dualUnitHints.emplace_back( ctrl, dual );
    };

    auto addUnitRowNoIcon = [&]( wxWindow* card, wxFlexGridSizer* fg,
                                 const wxString& labelText, wxStaticText*& lbl,
                                 const wxString& tipText, wxTextCtrl*& ctrl,
                                 wxStaticText*& units )
    {
        fg->Add( FromDIP( 20 ), 0 );

        lbl = new wxStaticText( card, wxID_ANY, labelText );
        lbl->SetToolTip( tipText );
        fg->Add( lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

        auto* shell = new MacInputShell( card, ctrl, tipText );
        fg->Add( shell, 0, wxALIGN_CENTER_VERTICAL | wxEXPAND );

        units = new wxStaticText( card, wxID_ANY, _( "mm" ) );
        fg->Add( units, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 5 ) );

        wxStaticText* dual = new wxStaticText( card, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                               wxSize( FromDIP( 68 ), -1 ), wxALIGN_RIGHT | wxST_NO_AUTORESIZE );
        dual->SetName( wxS( "LixteenMacMuted" ) );
        wxFont df = dual->GetFont();
        df.SetPointSize( std::max( 8, df.GetPointSize() - 1 ) );
        dual->SetFont( df );
        fg->Add( dual, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 6 ) );
        m_dualUnitHints.emplace_back( ctrl, dual );
    };

    auto makeFlex = [&]()
    {
        wxFlexGridSizer* fg = new wxFlexGridSizer( 0, 5, FromDIP( 6 ), FromDIP( 2 ) );
        fg->AddGrowableCol( 1 );
        fg->SetFlexibleDirection( wxBOTH );
        return fg;
    };

    // =========================================================================
    // Card 1 (Left Top): 铜箔间距与走线下限
    // =========================================================================
    wxBoxSizer* copperBody = nullptr;
    m_cardCopper = MakeCardWithTitle( m_scrolledWindow, _( "铜箔间距与走线下限" ),
                                      _( "作为整板 DRC 与布线器的基础电气及制造下限" ), copperBody );
    wxFlexGridSizer* fgCopper = makeFlex();

    addUnitRow( m_cardCopper, fgCopper, m_bitmapClearance,
                _( "最小安全间距:" ), m_clearanceTitle,
                _( "不同网络铜箔对象间的最小安全间距，仅可通过自定义规则进一步缩小。" ),
                m_clearanceCtrl, m_clearanceUnits );

    addUnitRow( m_cardCopper, fgCopper, m_bitmapMinTrackWidth,
                _( "最小走线宽度:" ), m_TrackMinWidthTitle,
                _( "信号走线允许的最窄线宽下限。" ),
                m_TrackMinWidthCtrl, m_TrackMinWidthUnits );

    addUnitRow( m_cardCopper, fgCopper, m_bitmapMinConn,
                _( "最小连接宽度:" ), m_MinConnTitle,
                _( "同网络铜箔连接桥或孤岛连接的最小宽度。" ),
                m_MinConnCtrl, m_MinConnUnits );

    addUnitRow( m_cardCopper, fgCopper, m_bitmapMinViaAnnulus,
                _( "最小过孔焊环:" ), m_ViaMinAnnulusTitle,
                _( "过孔焊盘铜皮围绕钻孔边沿的最小单边焊环宽度（Annular Ring）。" ),
                m_ViaMinAnnulusCtrl, m_ViaMinAnnulusUnits );

    addUnitRow( m_cardCopper, fgCopper, m_bitmapMinViaDiameter,
                _( "最小过孔外径:" ), m_ViaMinTitle,
                _( "常规通孔过孔的最小焊盘外径。" ),
                m_SetViasMinSizeCtrl, m_ViaMinUnits );

    addUnitRow( m_cardCopper, fgCopper, m_bitmapHoleClearance,
                _( "孔到铜最小间距:" ), m_HoleClearanceLabel,
                _( "无电气连接的钻孔边沿到周围不同网络铜箔的安全间距。" ),
                m_HoleClearanceCtrl, m_HoleClearanceUnits );

    addUnitRow( m_cardCopper, fgCopper, m_bitmapEdgeClearance,
                _( "板边退铜安全间距:" ), m_EdgeClearanceLabel,
                _( "铜箔、走线及铺铜距 PCB 外形切割边框/V-Cut 边缘的最小边距。" ),
                m_EdgeClearanceCtrl, m_EdgeClearanceUnits );

    addUnitRow( m_cardCopper, fgCopper, m_bitmapMinGrooveWidth,
                _( "最小爬电开槽宽度:" ), m_minGrooveWidthLabel,
                _( "高压爬电距离 DRC 检查中认可的最小板内开槽宽度。" ),
                m_minGrooveWidthCtrl, m_minGrooveWidthUnits );

    copperBody->Add( fgCopper, 0, wxEXPAND );
    leftCol->Add( m_cardCopper, 0, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );

    // =========================================================================
    // Card 4 (Left Bottom): 丝印层可制造性
    // =========================================================================
    wxBoxSizer* silkBody = nullptr;
    m_cardSilk = MakeCardWithTitle( m_scrolledWindow, _( "丝印层可制造性 (Silkscreen DFM)" ),
                                    _( "保证装配字符、极性标记清晰可印，不压焊盘" ), silkBody );
    wxFlexGridSizer* fgSilk = makeFlex();

    addUnitRowNoIcon( m_cardSilk, fgSilk,
                      _( "丝印最小间距:" ), m_silkClearanceLabel,
                      _( "同面丝印字符与相邻丝印、裸露焊盘间的最小安全距离。" ),
                      m_silkClearanceCtrl, m_silkClearanceUnits );

    addUnitRowNoIcon( m_cardSilk, fgSilk,
                      _( "丝印最小字高:" ), m_textHeightLabel,
                      _( "丝印位号和注释字符的推荐最小高度（常见板厂下限 0.8mm）。" ),
                      m_textHeightCtrl, m_textHeightUnits );

    addUnitRowNoIcon( m_cardSilk, fgSilk,
                      _( "丝印最小线宽:" ), m_textThicknessLabel,
                      _( "丝印文字笔画的最小线宽（常见板厂下限 0.15mm / 6mil）。" ),
                      m_textThicknessCtrl, m_textThicknessUnits );

    silkBody->Add( fgSilk, 0, wxEXPAND );
    leftCol->Add( m_cardSilk, 0, wxEXPAND );

    // =========================================================================
    // Card 2 (Right Top): 机械钻孔与孔距约束
    // =========================================================================
    wxBoxSizer* holesBody = nullptr;
    m_cardHoles = MakeCardWithTitle( m_scrolledWindow, _( "机械钻孔与孔距约束" ),
                                     _( "控制通孔直径与相邻钻孔之间的基材壁厚" ), holesBody );
    wxFlexGridSizer* fgHoles = makeFlex();

    addUnitRow( m_cardHoles, fgHoles, m_bitmapMinViaDrill,
                _( "最小通孔钻孔:" ), m_MinDrillTitle,
                _( "常规机械通孔过孔的最小成孔直径。" ),
                m_MinDrillCtrl, m_MinDrillUnits );

    addUnitRow( m_cardHoles, fgHoles, m_bitmapMinHoleClearance,
                _( "孔到孔最小间距:" ), m_HoleToHoleTitle,
                _( "两个相邻机械钻孔孔壁间的最小基材距离（防止钻孔串孔/断刀）。" ),
                m_SetHoleToHoleCtrl, m_HoleToHoleUnits );

    holesBody->Add( fgHoles, 0, wxEXPAND );
    rightCol->Add( m_cardHoles, 0, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );

    // =========================================================================
    // Card 3 (Right Middle): 高密微盲埋孔 (HDI uVia)
    // =========================================================================
    wxBoxSizer* uviaBody = nullptr;
    m_cardUVias = MakeCardWithTitle( m_scrolledWindow, _( "高密微盲埋孔 (HDI uVia)" ),
                                     _( "激光打孔盲埋孔与 BGA 高密度扇出下限" ), uviaBody );
    wxFlexGridSizer* fgUVias = makeFlex();

    addUnitRow( m_cardUVias, fgUVias, m_bitmapMinuViaDiameter,
                _( "最小微孔外径:" ), m_uviaMinSizeLabel,
                _( "微盲孔（uVia）的最小焊盘外径。" ),
                m_uviaMinSizeCtrl, m_uviaMinSizeUnits );

    addUnitRow( m_cardUVias, fgUVias, m_bitmapMinuViaDrill,
                _( "最小微孔钻孔:" ), m_uviaMinDrillLabel,
                _( "微盲孔（uVia）的最小激光成孔孔径。" ),
                m_uviaMinDrillCtrl, m_uviaMinDrillUnits );

    uviaBody->Add( fgUVias, 0, wxEXPAND );
    rightCol->Add( m_cardUVias, 0, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );

    // =========================================================================
    // Card 5 (Right Bottom): 铺铜热焊盘与几何精度
    // =========================================================================
    wxBoxSizer* zoneBody = nullptr;
    m_cardZoneAndGeom = MakeCardWithTitle( m_scrolledWindow, _( "铺铜热焊盘与几何精度" ),
                                           _( "控制铺铜外角平滑、花焊盘连接辐条、圆弧细分及 Z 轴等长" ), zoneBody );

    wxFlexGridSizer* fgMaxErr = makeFlex();
    addUnitRowNoIcon( m_cardZoneAndGeom, fgMaxErr,
                      _( "圆弧多边形最大误差:" ), m_maxErrorTitle,
                      _( "真圆/圆弧离散为铺铜与输出多边形边界时的最大弦高偏差。" ),
                      m_maxErrorCtrl, m_maxErrorUnits );
    zoneBody->Add( fgMaxErr, 0, wxEXPAND | wxBOTTOM, FromDIP( 4 ) );

    m_stCircleToPolyWarning = new wxStaticText( m_cardZoneAndGeom, wxID_ANY,
                                                _( "提示：该值小于 %s 时铺铜计算可能变慢。" ) );
    m_stCircleToPolyWarning->SetName( wxS( "LixteenMacMuted" ) );
    zoneBody->Add( m_stCircleToPolyWarning, 0, wxLEFT | wxBOTTOM, FromDIP( 22 ) );

    wxBoxSizer* filletRow = new wxBoxSizer( wxHORIZONTAL );
    m_filletBitmap = new wxStaticBitmap( m_cardZoneAndGeom, wxID_ANY, wxNullBitmap );
    filletRow->Add( m_filletBitmap, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );
    m_allowExternalFilletsOpt = new KI_MAC_CHECKBOX( m_cardZoneAndGeom, wxID_ANY,
                                                     _( "允许在铺铜外轮廓外生成圆角/倒角" ) );
    filletRow->Add( m_allowExternalFilletsOpt, 1, wxALIGN_CENTER_VERTICAL );
    zoneBody->Add( filletRow, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP( 5 ) );

    wxBoxSizer* spokeRow = new wxBoxSizer( wxHORIZONTAL );
    m_spokeBitmap = new wxStaticBitmap( m_cardZoneAndGeom, wxID_ANY, wxNullBitmap );
    spokeRow->Add( m_spokeBitmap, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );
    m_minResolvedSpokesLabel = new wxStaticText( m_cardZoneAndGeom, wxID_ANY,
                                                 _( "热焊盘最少有效连接辐条数:" ) );
    spokeRow->Add( m_minResolvedSpokesLabel, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );
    m_minResolvedSpokeCountCtrl = new wxSpinCtrl( m_cardZoneAndGeom, wxID_ANY, wxEmptyString,
                                                  wxDefaultPosition, wxSize( FromDIP( 72 ), -1 ),
                                                  wxSP_ARROW_KEYS, 0, 10, 0 );
    spokeRow->Add( m_minResolvedSpokeCountCtrl, 0, wxALIGN_CENTER_VERTICAL );
    zoneBody->Add( spokeRow, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP( 5 ) );

    m_useHeightForLengthCalcs = new KI_MAC_CHECKBOX( m_cardZoneAndGeom, wxID_ANY,
                                                     _( "等长/绕线计算计入过孔跨层 Z 轴叠层厚度" ) );
    m_useHeightForLengthCalcs->SetToolTip( _( "启用后，带有过孔换层的走线在进行等长与时序计算时将包含板厚 Z 轴长度。" ) );
    zoneBody->Add( m_useHeightForLengthCalcs, 0, wxEXPAND | wxTOP, FromDIP( 6 ) );

    rightCol->Add( m_cardZoneAndGeom, 0, wxEXPAND );

    bColumns->Add( leftCol, 1, wxEXPAND | wxRIGHT, FromDIP( 12 ) );
    bColumns->Add( rightCol, 1, wxEXPAND );

    wxBoxSizer* outerPad = new wxBoxSizer( wxVERTICAL );
    outerPad->Add( bColumns, 1, wxEXPAND | wxALL, FromDIP( 8 ) );

    m_scrolledWindow->SetSizer( outerPad );
    m_scrolledWindow->Layout();
    outerPad->Fit( m_scrolledWindow );
    bMainSizer->Add( m_scrolledWindow, 1, wxEXPAND );

    SetSizer( bMainSizer );
    Layout();
    bMainSizer->Fit( this );
}


PANEL_SETUP_CONSTRAINTS_BASE::~PANEL_SETUP_CONSTRAINTS_BASE()
{
}
