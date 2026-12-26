#include <lixteen/util/length_text.h>
#include <lixteen/pcb/drc_draft_files.h>
#include <wx/file.h>
#include <dialogs/panel_setup_class_clearance.h>

#include <board.h>
#include <board_design_settings.h>
#include <eda_units.h>
#include <lixteen_theme_bridge.h>
#include <pcb_edit_frame.h>
#include <project.h>
#include <project/net_settings.h>
#include <project/project_file.h>
#include <widgets/paged_dialog.h>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/dcbuffer.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/grid.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>

namespace
{

class RoundedCardPanel : public wxPanel
{
public:
    explicit RoundedCardPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxTAB_TRAVERSAL | wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE,
                     wxS( "LixteenMacCard" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        Bind( wxEVT_PAINT, &RoundedCardPanel::onPaint, this );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.chromeBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
        gc->SetBrush( gc->CreateBrush( wxBrush( pal.cardBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ),
                                  std::max( 2.0, sz.y - 1.0 ), FromDIP( 10 ) );
    }
};

static void SizeCompactBtn( wxButton* aBtn, int aMinDipW )
{
    if( !aBtn )
        return;
    const int    tw = aBtn->GetTextExtent( aBtn->GetLabel() ).x;
    const wxSize sz( std::max( aBtn->FromDIP( aMinDipW ), tw + aBtn->FromDIP( 22 ) ),
                     aBtn->FromDIP( 27 ) );
    aBtn->SetMinSize( sz );
    aBtn->SetSize( sz );
}

static std::string ReadFileUtf8( const wxString& aPath )
{
    if( aPath.IsEmpty() || !wxFileName::FileExists( aPath ) )
        return {};
    std::ifstream ifs( std::filesystem::path( aPath.ToStdWstring() ), std::ios::binary );
    if( !ifs.is_open() )
        return {};
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

static std::string WxToUtf8ClassName( const wxString& aStr )
{
    const wxScopedCharBuffer u = aStr.ToUTF8();
    return ( u && u.length() > 0 ) ? std::string( u.data(), u.length() ) : std::string();
}

static bool WriteFileUtf8( const wxString& aPath, const std::string& aContent )
{
    if( aPath.IsEmpty() || aContent.empty() )
        return false;

    const std::filesystem::path targetPath( aPath.ToStdWstring() );
    std::error_code             ec;
    if( targetPath.has_parent_path() )
        std::filesystem::create_directories( targetPath.parent_path(), ec );

    std::filesystem::path tmpPath = targetPath;
    tmpPath += L".tmp";

    {
        std::ofstream ofs( tmpPath, std::ios::binary | std::ios::trunc );
        if( !ofs.is_open() )
            return false;
        ofs.write( aContent.data(), static_cast<std::streamsize>( aContent.size() ) );
        ofs.flush();
        if( !ofs.good() )
        {
            ofs.close();
            std::filesystem::remove( tmpPath, ec );
            return false;
        }
    }

    std::filesystem::rename( tmpPath, targetPath, ec );
    if( ec )
    {
        ec.clear();
        if( std::filesystem::copy_file( tmpPath, targetPath,
                                        std::filesystem::copy_options::overwrite_existing, ec ) && !ec )
        {
            std::filesystem::remove( tmpPath, ec );
            return true;
        }
        std::filesystem::remove( tmpPath, ec );
        return false;
    }

    return true;
}

} // namespace

// =============================================================================
// Crisp Vector Cross-Section Illustration: Clearance vs Creepage + Safety Slot
// =============================================================================
class PANEL_SETUP_CLASS_CLEARANCE::ClearanceCreepageDiagramPanel : public wxPanel
{
public:
    explicit ClearanceCreepageDiagramPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 540 ), FromDIP( 128 ) ) );
        Bind( wxEVT_PAINT, &ClearanceCreepageDiagramPanel::onPaint, this );
    }

    void SetPreviewState( bool aCreepageMode, const wxString& aPairLabel,
                          const wxString& aClearanceStr, const wxString& aCreepageStr )
    {
        m_creepageMode = aCreepageMode;
        m_pairLabel    = aPairLabel;
        m_clearanceStr = aClearanceStr;
        m_creepageStr  = aCreepageStr;
        Refresh( false );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( this );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = GetClientSize();
        dc.SetBackground( wxBrush( pal.cardBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;
        gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );

        const double padX = FromDIP( 12 );
        const double padY = FromDIP( 8 );
        const double w    = std::max( 200.0, static_cast<double>( sz.x ) - padX * 2.0 );
        const double h    = std::max( 96.0, static_cast<double>( sz.y ) - padY * 2.0 );

        // Soft inner canvas pill
        const wxColour canvasBg = pal.dark ? wxColour( 26, 31, 40 ) : wxColour( 245, 248, 252 );
        gc->SetBrush( gc->CreateBrush( wxBrush( canvasBg ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
        gc->DrawRoundedRectangle( padX, padY, w, h, FromDIP( 8 ) );

        const double diagW = std::min( w * 0.58, static_cast<double>( FromDIP( 420 ) ) );
        const double x0    = padX + FromDIP( 16 );
        const double yTop  = padY + FromDIP( 12 );

        // PCB substrate geometry with a center milled safety slot
        const double subY    = yTop + FromDIP( 42 );
        const double subH    = FromDIP( 34 );
        const double slotX   = x0 + diagW * 0.44;
        const double slotW   = diagW * 0.12;
        const double leftSubW  = slotX - x0;
        const double rightSubX = slotX + slotW;
        const double rightSubW = x0 + diagW - rightSubX;

        const wxColour fr4Fill = pal.dark ? wxColour( 48, 66, 52 ) : wxColour( 206, 228, 198 );
        const wxColour fr4Edge = pal.dark ? wxColour( 88, 118, 94 ) : wxColour( 138, 174, 128 );
        gc->SetBrush( gc->CreateBrush( wxBrush( fr4Fill ) ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( fr4Edge, 1.0 ) ) );
        gc->DrawRoundedRectangle( x0, subY, leftSubW, subH, FromDIP( 3 ) );
        gc->DrawRoundedRectangle( rightSubX, subY, rightSubW, subH, FromDIP( 3 ) );

        // Copper pads: Left = Class A (HV warm copper), Right = Class B (Low-V blue-tinted copper)
        const double padH   = FromDIP( 10 );
        const double cuY    = subY - padH;
        const double cuAW   = leftSubW * 0.62;
        const double cuAX   = x0 + FromDIP( 14 );
        const double cuBW   = rightSubW * 0.62;
        const double cuBX   = x0 + diagW - FromDIP( 14 ) - cuBW;

        const wxColour hvFill  = pal.dark ? wxColour( 239, 108, 77 ) : wxColour( 220, 78, 48 );
        const wxColour lvFill  = pal.dark ? wxColour( 76, 154, 255 ) : wxColour( 37, 99, 235 );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->SetBrush( gc->CreateBrush( wxBrush( hvFill ) ) );
        gc->DrawRoundedRectangle( cuAX, cuY, cuAW, padH, FromDIP( 2 ) );
        gc->SetBrush( gc->CreateBrush( wxBrush( lvFill ) ) );
        gc->DrawRoundedRectangle( cuBX, cuY, cuBW, padH, FromDIP( 2 ) );

        const double gapX1 = cuAX + cuAW;
        const double gapX2 = cuBX;

        wxFont boldF = GetFont();
        boldF.SetPointSize( std::max( 8, boldF.GetPointSize() ) );
        boldF.SetWeight( wxFONTWEIGHT_BOLD );
        wxFont smallF = GetFont();
        smallF.SetPointSize( std::max( 8, smallF.GetPointSize() - 1 ) );

        // 1) Clearance air-gap straight arrow (top)
        const wxColour clrCol = m_creepageMode
                                ? ( pal.dark ? wxColour( 110, 130, 160 ) : wxColour( 128, 146, 174 ) )
                                : pal.accentBlue;
        const double airY = cuY - FromDIP( 14 );
        wxGraphicsPenInfo airPen( clrCol, m_creepageMode ? 1.4 : 2.2 );
        airPen.Style( wxPENSTYLE_SHORT_DASH );
        gc->SetPen( gc->CreatePen( airPen ) );
        gc->StrokeLine( gapX1, airY, gapX2, airY );
        // End ticks & arrowheads
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( clrCol, m_creepageMode ? 1.2 : 2.0 ) ) );
        gc->StrokeLine( gapX1, airY - FromDIP( 4 ), gapX1, cuY - FromDIP( 1 ) );
        gc->StrokeLine( gapX2, airY - FromDIP( 4 ), gapX2, cuY - FromDIP( 1 ) );
        gc->StrokeLine( gapX1, airY, gapX1 + FromDIP( 5 ), airY - FromDIP( 3 ) );
        gc->StrokeLine( gapX1, airY, gapX1 + FromDIP( 5 ), airY + FromDIP( 3 ) );
        gc->StrokeLine( gapX2, airY, gapX2 - FromDIP( 5 ), airY - FromDIP( 3 ) );
        gc->StrokeLine( gapX2, airY, gapX2 - FromDIP( 5 ), airY + FromDIP( 3 ) );

        gc->SetFont( m_creepageMode ? smallF : boldF, clrCol );
        wxString clrLbl = wxString::Format( _( "电气间隙 (空气直线): %s" ), m_clearanceStr );
        double   tw = 0, th = 0;
        gc->GetTextExtent( clrLbl, &tw, &th );
        gc->DrawText( clrLbl, ( gapX1 + gapX2 ) * 0.5 - tw * 0.5, airY - th - FromDIP( 3 ) );

        // 2) Creepage surface-tracking path along PCB surface and around milled slot
        const wxColour crpCol = m_creepageMode
                                ? ( pal.dark ? wxColour( 251, 191, 36 ) : wxColour( 217, 119, 6 ) )
                                : ( pal.dark ? wxColour( 148, 128, 92 ) : wxColour( 186, 148, 102 ) );
        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( crpCol, m_creepageMode ? 2.4 : 1.4 ) ) );
        wxGraphicsPath crpPath = gc->CreatePath();
        const double   surfY   = subY + FromDIP( 1 );
        const double   botY    = subY + subH + FromDIP( 3 );
        crpPath.MoveToPoint( gapX1, surfY );
        crpPath.AddLineToPoint( slotX - FromDIP( 2 ), surfY );
        crpPath.AddLineToPoint( slotX - FromDIP( 2 ), botY );
        crpPath.AddLineToPoint( rightSubX + FromDIP( 2 ), botY );
        crpPath.AddLineToPoint( rightSubX + FromDIP( 2 ), surfY );
        crpPath.AddLineToPoint( gapX2, surfY );
        gc->StrokePath( crpPath );

        // Slot label & creepage label below board
        gc->SetFont( smallF, pal.textSecondary );
        wxString slotLbl = _( "开槽" );
        gc->GetTextExtent( slotLbl, &tw, &th );
        gc->DrawText( slotLbl, slotX + slotW * 0.5 - tw * 0.5, subY + subH * 0.5 - th * 0.5 );

        gc->SetFont( m_creepageMode ? boldF : smallF, crpCol );
        wxString crpLbl = wxString::Format( _( "安规爬电 (沿板面绕槽): %s" ), m_creepageStr );
        gc->GetTextExtent( crpLbl, &tw, &th );
        gc->DrawText( crpLbl, ( gapX1 + gapX2 ) * 0.5 - tw * 0.5, botY + FromDIP( 4 ) );

        // Copper labels centered cleanly inside left/right FR-4 substrate blocks
        gc->SetFont( smallF, pal.textPrimary );
        const wxString lblA = _( "网络类 A (高压)" );
        gc->GetTextExtent( lblA, &tw, &th );
        gc->DrawText( lblA, x0 + ( leftSubW - tw ) * 0.5, subY + ( subH - th ) * 0.5 );

        const wxString lblB = _( "网络类 B (低压/地)" );
        gc->GetTextExtent( lblB, &tw, &th );
        gc->DrawText( lblB, rightSubX + ( rightSubW - tw ) * 0.5, subY + ( subH - th ) * 0.5 );

        // Right-side concise explanation card
        const double infoX = x0 + diagW + FromDIP( 18 );
        const double infoW = ( padX + w ) - infoX - FromDIP( 10 );
        if( infoW > FromDIP( 150 ) )
        {
            gc->SetFont( boldF, pal.textPrimary );
            wxString head = m_pairLabel.IsEmpty()
                            ? _( "当前视图：网络类互间距与爬电矩阵" )
                            : wxString::Format( _( "当前选中：%s" ), m_pairLabel );
            gc->DrawText( head, infoX, yTop + FromDIP( 2 ) );

            gc->SetFont( smallF, pal.textSecondary );
            gc->DrawText( _( "• 电气间隙：空气最短直线距离（防高压击穿）" ), infoX, yTop + FromDIP( 26 ) );
            gc->DrawText( _( "• 安规爬电：沿绝缘表面路径（开槽可增大爬电）" ), infoX, yTop + FromDIP( 46 ) );
            gc->DrawText( _( "• 编辑任意单元格自动对称镜像，留空=继承默认" ), infoX, yTop + FromDIP( 66 ) );
            gc->DrawText( _( "• 保存后自动生成原生爬电与间距约束规则" ), infoX, yTop + FromDIP( 86 ) );
        }
    }

    bool     m_creepageMode = false;
    wxString m_pairLabel;
    wxString m_clearanceStr = wxS( "默认" );
    wxString m_creepageStr  = wxS( "未设" );
};

PANEL_SETUP_CLASS_CLEARANCE::PANEL_SETUP_CLASS_CLEARANCE( wxWindow* aParentWindow, PCB_EDIT_FRAME* aFrame ) :
        wxPanel( aParentWindow, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL ),
        m_frame( aFrame )
{
    buildUi();

    if( m_frame )
        m_frame->Bind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_CLASS_CLEARANCE::onUnitsChanged, this );

    ApplyThemeColors( LixteenGetActiveUiPalette().dark );
}

PANEL_SETUP_CLASS_CLEARANCE::~PANEL_SETUP_CLASS_CLEARANCE()
{
    if( m_frame )
        m_frame->Unbind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_CLASS_CLEARANCE::onUnitsChanged, this );
}

bool PANEL_SETUP_CLASS_CLEARANCE::isImperial() const
{
    return m_frame && EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );
}

wxString PANEL_SETUP_CLASS_CLEARANCE::formatLenDisplay( double aMm ) const
{
    if( aMm <= 0.0001 )
        return m_creepageMode ? _( "未设" ) : _( "默认" );
    if( isImperial() )
    {
        const double mil = aMm / 0.0254;
        return wxString::Format( mil >= 20.0 ? wxS( "%.1f mil" ) : wxS( "%.2f mil" ), mil );
    }
    return wxString::Format( aMm >= 1.0 ? wxS( "%.2f mm" ) : wxS( "%.3f mm" ), aMm );
}

wxString PANEL_SETUP_CLASS_CLEARANCE::formatLenCell( double aMm ) const
{
    if( aMm <= 0.0001 )
        return _( "默认" );
    return wxString::FromUTF8( lixteen::units::LengthText( aMm, isImperial() ) );
}

bool PANEL_SETUP_CLASS_CLEARANCE::parseUserLengthToMm( const wxString& aText, double& aOutMm ) const
{
    wxString s = aText;
    s.Trim( true ).Trim( false );
    if( s.IsEmpty() || s == _( "默认" ) || s == _( "未设" ) || s == wxS( "-" ) || s == wxS( "0" ) )
    {
        aOutMm = 0.0;
        return true;
    }

    wxString low = s.Lower();
    double   scale = isImperial() ? 0.0254 : 1.0;
    if( low.EndsWith( wxS( "mm" ) ) )
    {
        s = s.Left( s.Length() - 2 );
        scale = 1.0;
    }
    else if( low.EndsWith( wxS( "mil" ) ) )
    {
        s = s.Left( s.Length() - 3 );
        scale = 0.0254;
    }
    s.Trim( true ).Trim( false );

    double v = 0.0;
    if( !s.ToCDouble( &v ) || v < 0.0 || v > 1000.0 )
        return false;
    aOutMm = v * scale;
    return true;
}

void PANEL_SETUP_CLASS_CLEARANCE::buildUi()
{
    wxBoxSizer* root = new wxBoxSizer( wxVERTICAL );

    // 1. Visual Diagram Card
    RoundedCardPanel* diagCard = new RoundedCardPanel( this );
    wxBoxSizer*       diagS    = new wxBoxSizer( wxVERTICAL );
    m_diagramPanel             = new ClearanceCreepageDiagramPanel( diagCard );
    diagS->Add( m_diagramPanel, 0, wxEXPAND | wxALL, FromDIP( 6 ) );
    diagCard->SetSizer( diagS );
    root->Add( diagCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    // 2. Mode Switch + IEC 62368 Voltage Quick-Fill Card
    RoundedCardPanel* ctrlCard = new RoundedCardPanel( this );
    wxBoxSizer*       ctrlV    = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* row1 = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* modeLbl = new wxStaticText( ctrlCard, wxID_ANY, _( "矩阵模式：" ) );
    wxFont boldF = modeLbl->GetFont();
    boldF.SetWeight( wxFONTWEIGHT_BOLD );
    modeLbl->SetFont( boldF );
    row1->Add( modeLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_btnModeClearance = new wxButton( ctrlCard, wxID_ANY, _( "电气间隙 (Clearance)" ) );
    m_btnModeCreepage  = new wxButton( ctrlCard, wxID_ANY, _( "安规爬电 (Creepage)" ) );
    SizeCompactBtn( m_btnModeClearance, 152 );
    SizeCompactBtn( m_btnModeCreepage, 152 );
    row1->Add( m_btnModeClearance, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    row1->Add( m_btnModeCreepage, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 14 ) );

    m_cbCreepOuterOnly = new wxCheckBox( ctrlCard, wxID_ANY, _( "爬电距离仅检查外层 (F.Cu / B.Cu 推荐)" ) );
    m_cbCreepOuterOnly->SetValue( true );
    row1->Add( m_cbCreepOuterOnly, 0, wxALIGN_CENTER_VERTICAL );
    row1->AddStretchSpacer( 1 );

    m_btnAddHvClass = new wxButton( ctrlCard, wxID_ANY, _( "+ 新建高压类 HV_220V" ) );
    SizeCompactBtn( m_btnAddHvClass, 154 );
    row1->Add( m_btnAddHvClass, 0, wxALIGN_CENTER_VERTICAL );

    ctrlV->Add( row1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    wxPanel* divider = new wxPanel( ctrlCard, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    divider->SetName( wxS( "LixteenHairline" ) );
    ctrlV->Add( divider, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );

    // Row 2: IEC 62368 Voltage Safety Quick Fill
    wxBoxSizer* row2 = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* iecLbl = new wxStaticText( ctrlCard, wxID_ANY, _( "安规电压速填：" ) );
    iecLbl->SetFont( boldF );
    row2->Add( iecLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_targetClassChoice = new wxChoice( ctrlCard, wxID_ANY, wxDefaultPosition, wxSize( FromDIP( 132 ), -1 ) );
    row2->Add( m_targetClassChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    const auto& presets = lixteen::pcb::GetSafetyVoltagePresets();
    for( size_t i = 0; i < presets.size(); ++i )
    {
        wxString lbl = wxString::Format( wxS( "%dV (%.1f/%.1f)" ),
                                         presets[i].voltage_v, presets[i].clearance_mm, presets[i].creepage_mm );
        wxButton* btn = new wxButton( ctrlCard, wxID_ANY, lbl );
        btn->SetToolTip( wxString::FromUTF8( presets[i].label ) + wxS( " · " )
                         + wxString::FromUTF8( presets[i].note ) );
        SizeCompactBtn( btn, 108 );
        const int pIdx = static_cast<int>( i );
        btn->Bind( wxEVT_BUTTON, [this, pIdx]( wxCommandEvent& )
        {
            const int cIdx = m_targetClassChoice ? m_targetClassChoice->GetSelection() : -1;
            if( cIdx >= 0 )
                ApplyVoltagePresetByIndex( cIdx, pIdx );
        } );
        m_presetButtons.push_back( btn );
        row2->Add( btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    }

    wxButton* btnClearCls = new wxButton( ctrlCard, wxID_ANY, _( "清空该类" ) );
    SizeCompactBtn( btnClearCls, 82 );
    btnClearCls->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        const int cIdx = m_targetClassChoice ? m_targetClassChoice->GetSelection() : -1;
        if( cIdx >= 0 && static_cast<size_t>( cIdx ) < m_cfg.class_names.size() )
        {
            lixteen::pcb::ApplyVoltagePresetToClass( m_cfg, static_cast<size_t>( cIdx ), 0.0, 0.0, true );
            rebuildGridFromConfig();
            SyncMatrixToCustomDru();
        }
    } );
    row2->Add( btnClearCls, 0, wxALIGN_CENTER_VERTICAL );

    ctrlV->Add( row2, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );
    ctrlCard->SetSizer( ctrlV );
    root->Add( ctrlCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );

    // 3. Matrix Grid Card
    RoundedCardPanel* gridCard = new RoundedCardPanel( this );
    wxBoxSizer*       gridV    = new wxBoxSizer( wxVERTICAL );

    m_matrixGrid = new wxGrid( gridCard, wxID_ANY );
    m_matrixGrid->CreateGrid( 1, 1 );
    m_matrixGrid->SetRowLabelSize( FromDIP( 122 ) );
    m_matrixGrid->SetColLabelSize( FromDIP( 28 ) );
    m_matrixGrid->SetDefaultRowSize( FromDIP( 28 ), true );
    m_matrixGrid->SetRowLabelAlignment( wxALIGN_LEFT, wxALIGN_CENTRE );
    m_matrixGrid->EnableDragRowSize( false );
    gridV->Add( m_matrixGrid, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    m_statusLabel = new wxStaticText( gridCard, wxID_ANY,
                                      _( "提示：点击任意单元格输入数字即可设置类间最小间距；留空或输入 0 表示继承默认。" ) );
    m_statusLabel->SetName( wxS( "LixteenMacMuted" ) );
    gridV->Add( m_statusLabel, 0, wxEXPAND | wxALL, FromDIP( 10 ) );

    gridCard->SetSizer( gridV );
    root->Add( gridCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );

    SetSizer( root );

    // Events
    m_btnModeClearance->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { SetMatrixMode( false ); } );
    m_btnModeCreepage->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { SetMatrixMode( true ); } );
    m_cbCreepOuterOnly->Bind( wxEVT_CHECKBOX, [this]( wxCommandEvent& )
    {
        m_cfg.creepage_outer_only = m_cbCreepOuterOnly->GetValue();
        if( auto* dlg = PAGED_DIALOG::GetDialog( this ) )
            dlg->SetModified();
    } );
    m_btnAddHvClass->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        if( AddQuickNetClass( wxS( "HV_220V" ) ) )
        {
            const int idx = static_cast<int>( m_cfg.class_names.size() ) - 1;
            if( m_targetClassChoice && idx >= 0 && idx < static_cast<int>( m_targetClassChoice->GetCount() ) )
                m_targetClassChoice->SetSelection( idx );
            ApplyVoltagePresetByIndex( idx, 2 ); // 220V AC default preset
        }
    } );
    m_matrixGrid->Bind( wxEVT_GRID_CELL_CHANGED, &PANEL_SETUP_CLASS_CLEARANCE::onGridCellChanged, this );
    m_matrixGrid->Bind( wxEVT_GRID_SELECT_CELL, &PANEL_SETUP_CLASS_CLEARANCE::onGridSelectCell, this );
}

void PANEL_SETUP_CLASS_CLEARANCE::RefreshClassesFromBoard()
{
    std::vector<std::string> names;
    names.push_back( "Default" );

    if( m_frame && !m_frame->Prj().IsNullProject() )
    {
        const auto netSettings = m_frame->Prj().GetProjectFile().NetSettings();
        if( netSettings )
        {
            for( const auto& [ncName, ncPtr] : netSettings->GetNetclasses() )
            {
                if( ncPtr && !ncName.IsEmpty() )
                    names.push_back( WxToUtf8ClassName( ncName ) );
            }
        }
    }

    // Preserve any existing classes already stored in the .kicad_dru matrix block
    for( const std::string& existing : m_cfg.class_names )
    {
        if( std::find( names.begin(), names.end(), existing ) == names.end() )
            names.push_back( existing );
    }

    lixteen::pcb::EnsureMatrixClassNames( m_cfg, names );
    refreshTargetClassChoice();
    rebuildGridFromConfig();
}

void PANEL_SETUP_CLASS_CLEARANCE::refreshTargetClassChoice()
{
    if( !m_targetClassChoice )
        return;

    const wxString prevSel = m_targetClassChoice->GetStringSelection();
    m_targetClassChoice->Clear();
    int restoreIdx = 0;
    for( size_t i = 0; i < m_cfg.class_names.size(); ++i )
    {
        const wxString w = wxString::FromUTF8( m_cfg.class_names[i] );
        m_targetClassChoice->Append( w );
        if( w == prevSel || ( prevSel.IsEmpty() && w.Upper().Contains( wxS( "HV" ) ) ) )
            restoreIdx = static_cast<int>( i );
    }
    if( m_targetClassChoice->GetCount() > 0 )
        m_targetClassChoice->SetSelection( restoreIdx );
}

void PANEL_SETUP_CLASS_CLEARANCE::rebuildGridFromConfig()
{
    if( !m_matrixGrid )
        return;

    m_updatingGrid = true;
    m_matrixGrid->BeginBatch();

    if( m_cfg.class_names.empty() )
        lixteen::pcb::EnsureMatrixClassNames( m_cfg, { "Default" } );

    const int n = static_cast<int>( m_cfg.class_names.size() );
    if( m_matrixGrid->GetNumberRows() > 0 )
        m_matrixGrid->DeleteRows( 0, m_matrixGrid->GetNumberRows() );
    if( m_matrixGrid->GetNumberCols() > 0 )
        m_matrixGrid->DeleteCols( 0, m_matrixGrid->GetNumberCols() );

    m_matrixGrid->AppendRows( n );
    m_matrixGrid->AppendCols( n );

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    const wxColour hvBg   = pal.dark ? wxColour( 76, 36, 38 ) : wxColour( 254, 232, 232 );
    const wxColour hvFg   = pal.dark ? wxColour( 252, 165, 165 ) : wxColour( 185, 28, 28 );
    const wxColour ovBg   = pal.dark ? wxColour( 32, 52, 78 ) : wxColour( 235, 244, 255 );
    const wxColour diagBg = pal.dark ? wxColour( 34, 40, 50 ) : wxColour( 242, 245, 249 );
    const wxString unitTag = isImperial() ? wxS( " (mil)" ) : wxS( " (mm)" );

    const auto& mat = m_creepageMode ? m_cfg.creepage_mm : m_cfg.clearance_mm;

    for( int i = 0; i < n; ++i )
    {
        const wxString cname = wxString::FromUTF8( m_cfg.class_names[static_cast<size_t>( i )] );
        m_matrixGrid->SetRowLabelValue( i, cname );
        m_matrixGrid->SetColLabelValue( i, cname + unitTag );
        m_matrixGrid->SetColSize( i, FromDIP( 104 ) );

        for( int j = 0; j < n; ++j )
        {
            const double valMm = ( static_cast<size_t>( i ) < mat.size() && static_cast<size_t>( j ) < mat[i].size() )
                                 ? mat[i][j]
                                 : 0.0;
            m_matrixGrid->SetCellValue( i, j, formatLenCell( valMm ) );
            m_matrixGrid->SetCellAlignment( i, j, wxALIGN_CENTRE, wxALIGN_CENTRE );

            if( valMm >= 1.5 )
            {
                m_matrixGrid->SetCellBackgroundColour( i, j, hvBg );
                m_matrixGrid->SetCellTextColour( i, j, hvFg );
            }
            else if( valMm > 0.0001 )
            {
                m_matrixGrid->SetCellBackgroundColour( i, j, ovBg );
                m_matrixGrid->SetCellTextColour( i, j, pal.accentBlue );
            }
            else
            {
                m_matrixGrid->SetCellBackgroundColour( i, j, ( i == j ) ? diagBg : pal.cardBg );
                m_matrixGrid->SetCellTextColour( i, j, pal.textSecondary );
            }
        }
    }

    m_matrixGrid->EndBatch();
    m_matrixGrid->ForceRefresh();
    m_updatingGrid = false;

    updateModeButtonStyles();
    updateDiagramAndSummary( m_selectedRow, m_selectedCol );
}

void PANEL_SETUP_CLASS_CLEARANCE::updateModeButtonStyles()
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    auto styleBtn = [&]( wxButton* b, bool active )
    {
        if( !b )
            return;
        b->SetName( active ? wxS( "LixteenPrimaryBtn" ) : wxEmptyString );
        b->SetBackgroundColour( active ? pal.accentBlue : pal.btnCapsuleBg );
        b->SetForegroundColour( active ? *wxWHITE : pal.textPrimary );
        LixteenSyncMswControlSubtree( b );
        b->Refresh( false );
    };
    styleBtn( m_btnModeClearance, !m_creepageMode );
    styleBtn( m_btnModeCreepage, m_creepageMode );
}

void PANEL_SETUP_CLASS_CLEARANCE::updateDiagramAndSummary( int aRow, int aCol )
{
    const size_t n = m_cfg.class_names.size();
    if( n == 0 )
        return;

    const size_t r = ( aRow >= 0 && static_cast<size_t>( aRow ) < n ) ? static_cast<size_t>( aRow ) : 0;
    const size_t c = ( aCol >= 0 && static_cast<size_t>( aCol ) < n )
                     ? static_cast<size_t>( aCol )
                     : ( n > 1 ? 1 : 0 );

    const double clrMm = ( r < m_cfg.clearance_mm.size() && c < m_cfg.clearance_mm[r].size() )
                         ? m_cfg.clearance_mm[r][c] : 0.0;
    const double crpMm = ( r < m_cfg.creepage_mm.size() && c < m_cfg.creepage_mm[r].size() )
                         ? m_cfg.creepage_mm[r][c] : 0.0;

    const wxString pairLbl = wxString::FromUTF8( m_cfg.class_names[r] ) + wxS( "  ↔  " )
                             + wxString::FromUTF8( m_cfg.class_names[c] );
    if( m_diagramPanel )
    {
        m_diagramPanel->SetPreviewState(
                m_creepageMode, pairLbl,
                clrMm > 0.0001 ? formatLenDisplay( clrMm ) : _( "继承默认" ),
                crpMm > 0.0001 ? formatLenDisplay( crpMm ) : _( "未启用" ) );
    }

    int clrCount = 0;
    int crpCount = 0;
    for( size_t i = 0; i < n; ++i )
    {
        for( size_t j = i; j < n; ++j )
        {
            if( i < m_cfg.clearance_mm.size() && j < m_cfg.clearance_mm[i].size() && m_cfg.clearance_mm[i][j] > 0.0001 )
                ++clrCount;
            if( i < m_cfg.creepage_mm.size() && j < m_cfg.creepage_mm[i].size() && m_cfg.creepage_mm[i][j] > 0.0001 )
                ++crpCount;
        }
    }

    if( m_statusLabel )
    {
        m_statusLabel->SetLabel( wxString::Format(
                _( "已配置 %zu 个网络类 · 生效类间电气间隙 %d 组、安规爬电 %d 组 · 单位：%s（自动写入规则引擎）" ),
                n, clrCount, crpCount, isImperial() ? wxS( "mil" ) : wxS( "mm" ) ) );
    }
}

void PANEL_SETUP_CLASS_CLEARANCE::SetMatrixMode( bool aCreepageMode )
{
    m_creepageMode = aCreepageMode;
    rebuildGridFromConfig();
}

bool PANEL_SETUP_CLASS_CLEARANCE::AddQuickNetClass( const wxString& aClassName )
{
    wxString clean = aClassName;
    clean.Trim( true ).Trim( false );
    if( clean.IsEmpty() )
        return false;

    // Hold newly added class names in memory during dialog editing so clicking Cancel cleanly discards
    // both the matrix cells and quick-created netclasses; commit to NET_SETTINGS in TransferDataFromWindow().
    std::vector<std::string> names = m_cfg.class_names;
    const std::string        stdN  = WxToUtf8ClassName( clean );
    if( stdN.empty() )
        return false;
    if( std::find( names.begin(), names.end(), stdN ) == names.end() )
        names.push_back( stdN );

    lixteen::pcb::EnsureMatrixClassNames( m_cfg, names );
    refreshTargetClassChoice();
    rebuildGridFromConfig();
    if( auto* dlg = PAGED_DIALOG::GetDialog( this ) )
        dlg->SetModified();
    return true;
}

bool PANEL_SETUP_CLASS_CLEARANCE::ApplyVoltagePresetByIndex( int aClassIdx, int aPresetIdx )
{
    const auto& presets = lixteen::pcb::GetSafetyVoltagePresets();
    if( aClassIdx < 0 || static_cast<size_t>( aClassIdx ) >= m_cfg.class_names.size() )
        return false;
    if( aPresetIdx < 0 || static_cast<size_t>( aPresetIdx ) >= presets.size() )
        return false;

    const auto& p = presets[static_cast<size_t>( aPresetIdx )];
    lixteen::pcb::ApplyVoltagePresetToClass( m_cfg, static_cast<size_t>( aClassIdx ),
                                             p.clearance_mm, p.creepage_mm, false );
    m_selectedRow = aClassIdx;
    m_selectedCol = ( aClassIdx == 0 && m_cfg.class_names.size() > 1 ) ? 1 : 0;
    if( m_targetClassChoice && aClassIdx < static_cast<int>( m_targetClassChoice->GetCount() ) )
        m_targetClassChoice->SetSelection( aClassIdx );
    rebuildGridFromConfig();
    if( m_matrixGrid && m_selectedRow < m_matrixGrid->GetNumberRows()
        && m_selectedCol < m_matrixGrid->GetNumberCols() )
    {
        m_matrixGrid->SetGridCursor( m_selectedRow, m_selectedCol );
    }
    updateDiagramAndSummary( m_selectedRow, m_selectedCol );
    if( auto* dlg = PAGED_DIALOG::GetDialog( this ) )
        dlg->SetModified();
    return true;
}

bool PANEL_SETUP_CLASS_CLEARANCE::SyncMatrixToCustomDru()
{
    if( !m_frame || m_frame->Prj().IsNullProject() )
        return false;

    const wxString    druPath  = wxString( lixteen::pcb::DrcDraftPath( m_frame->GetDesignRulesPath().ToStdWstring() ).wstring() );
    const std::string existing = ReadFileUtf8( druPath );
    const std::string blk      = lixteen::pcb::BuildClassMatrixDruBlock( m_cfg );
    const std::string merged   = lixteen::pcb::UpsertManagedDruBlock(
            existing, lixteen::pcb::kClassMatrixBeginMarker, lixteen::pcb::kClassMatrixEndMarker, blk );

    if( merged != existing && !WriteFileUtf8( druPath, merged ) )
        return false;

    if( m_onSyncedCb )
        m_onSyncedCb();
    return true;
}

wxString PANEL_SETUP_CLASS_CLEARANCE::GetStatusSummaryText() const
{
    return m_statusLabel ? m_statusLabel->GetLabel() : wxString();
}

void PANEL_SETUP_CLASS_CLEARANCE::onUnitsChanged( wxCommandEvent& aEvent )
{
    rebuildGridFromConfig();
    aEvent.Skip();
}

void PANEL_SETUP_CLASS_CLEARANCE::onGridCellChanged( wxGridEvent& aEvent )
{
    if( m_updatingGrid )
    {
        aEvent.Skip();
        return;
    }

    const int r = aEvent.GetRow();
    const int c = aEvent.GetCol();
    if( r < 0 || c < 0 || static_cast<size_t>( r ) >= m_cfg.class_names.size()
        || static_cast<size_t>( c ) >= m_cfg.class_names.size() )
    {
        return;
    }

    double parsedMm = 0.0;
    if( !parseUserLengthToMm( m_matrixGrid->GetCellValue( r, c ), parsedMm ) )
    {
        rebuildGridFromConfig();
        return;
    }

    auto& mat = m_creepageMode ? m_cfg.creepage_mm : m_cfg.clearance_mm;
    mat[static_cast<size_t>( r )][static_cast<size_t>( c )] = parsedMm;
    mat[static_cast<size_t>( c )][static_cast<size_t>( r )] = parsedMm;

    m_selectedRow = r;
    m_selectedCol = c;
    rebuildGridFromConfig();
    if( auto* dlg = PAGED_DIALOG::GetDialog( this ) )
        dlg->SetModified();
}

void PANEL_SETUP_CLASS_CLEARANCE::onGridSelectCell( wxGridEvent& aEvent )
{
    if( m_updatingGrid )
    {
        aEvent.Skip();
        return;
    }
    m_selectedRow = aEvent.GetRow();
    m_selectedCol = aEvent.GetCol();
    updateDiagramAndSummary( m_selectedRow, m_selectedCol );
    aEvent.Skip();
}

bool PANEL_SETUP_CLASS_CLEARANCE::TransferDataToWindow()
{
    if( m_frame && !m_frame->Prj().IsNullProject() )
    {
        const std::string druText = ReadFileUtf8( wxString( lixteen::pcb::DrcDraftPath( m_frame->GetDesignRulesPath().ToStdWstring() ).wstring() ) );
        lixteen::pcb::ClassClearanceMatrixConfig parsed;
        if( lixteen::pcb::ParseClassMatrixFromDru( druText, parsed ) )
            m_cfg = std::move( parsed );
    }

    if( m_cbCreepOuterOnly )
        m_cbCreepOuterOnly->SetValue( m_cfg.creepage_outer_only );

    RefreshClassesFromBoard();
    return true;
}

bool PANEL_SETUP_CLASS_CLEARANCE::TransferDataFromWindow()
{
    if( m_matrixGrid && m_matrixGrid->IsCellEditControlEnabled() )
    {
        m_matrixGrid->SaveEditControlValue();
        m_matrixGrid->HideCellEditControl();
    }

    if( m_cbCreepOuterOnly )
        m_cfg.creepage_outer_only = m_cbCreepOuterOnly->GetValue();

    // Commit any quick-created netclasses (e.g. HV_220V) into project NET_SETTINGS on dialog Accept
    if( m_frame && !m_frame->Prj().IsNullProject() )
    {
        if( auto ns = m_frame->Prj().GetProjectFile().NetSettings() )
        {
            for( const std::string& cnameUtf8 : m_cfg.class_names )
            {
                const wxString cname = wxString::FromUTF8( cnameUtf8 );
                if( !cname.IsEmpty() && !cname.IsSameAs( NETCLASS::Default, false ) && !ns->HasNetclass( cname ) )
                {
                    auto nc = std::make_shared<NETCLASS>( cname, false );
                    ns->SetNetclass( cname, nc );
                }
            }
            ns->ClearAllCaches();
        }
    }

    return !m_frame || m_frame->Prj().IsNullProject() || SyncMatrixToCustomDru();
}

void PANEL_SETUP_CLASS_CLEARANCE::ApplyThemeColors( bool /*aDark*/ )
{
    LixteenApplyRecursiveDialogTheme( this, false );
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    if( m_matrixGrid )
    {
        m_matrixGrid->SetDefaultCellBackgroundColour( pal.cardBg );
        m_matrixGrid->SetDefaultCellTextColour( pal.textPrimary );
        m_matrixGrid->SetLabelBackgroundColour( pal.subBarBg );
        m_matrixGrid->SetLabelTextColour( pal.textPrimary );
        m_matrixGrid->SetGridLineColour( pal.hairline );
    }
    updateModeButtonStyles();
    rebuildGridFromConfig();
    if( m_diagramPanel )
        m_diagramPanel->Refresh( false );
}
