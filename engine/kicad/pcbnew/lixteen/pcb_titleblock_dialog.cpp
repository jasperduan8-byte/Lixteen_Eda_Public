#include "pcb_titleblock_dialog.h"
#include "pcb_mail_shared.h"

#include <base_screen.h>
#include <board.h>
#include <board_commit.h>
#include <drawing_sheet/ds_data_model.h>
#include <drawing_sheet/ds_proxy_view_item.h>
#include <gal/graphics_abstraction_layer.h>
#include <lixteen/sch/sch_titleblock_engine.h>
#include <lixteen_theme_bridge.h>
#include <lixteen_ui_fonts.h>
#include <page_info.h>
#include <pcb_draw_panel_gal.h>
#include <pcb_edit_frame.h>
#include <project.h>
#include <project/project_file.h>
#include <title_block.h>
#include <view/view.h>
#include <widgets/appearance_controls.h>
#include <wildcards_and_files_ext.h>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/dcbuffer.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/statbox.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace lixteen::pcb_ui
{
namespace
{

std::string ToUtf8( const wxString& aStr )
{
    const wxScopedCharBuffer buf = aStr.ToUTF8();
    return buf ? std::string( buf.data(), buf.length() ) : std::string();
}

wxString FromUtf8( const std::string& aStr )
{
    return wxString::FromUTF8( aStr.data(), aStr.size() );
}

struct PaperChoiceDef
{
    PAGE_SIZE_TYPE type;
    const char*    label;
    double         wMm;
    double         hMm;
};

static constexpr PaperChoiceDef kPapers[] = {
    { PAGE_SIZE_TYPE::A4,   "A4 (297 × 210 mm)",   297.0, 210.0 },
    { PAGE_SIZE_TYPE::A3,   "A3 (420 × 297 mm)",   420.0, 297.0 },
    { PAGE_SIZE_TYPE::A2,   "A2 (594 × 420 mm)",   594.0, 420.0 },
    { PAGE_SIZE_TYPE::A1,   "A1 (841 × 594 mm)",   841.0, 594.0 },
    { PAGE_SIZE_TYPE::A0,   "A0 (1189 × 841 mm)", 1189.0, 841.0 },
    { PAGE_SIZE_TYPE::User, "自定义尺寸 (mm)",      297.0, 210.0 },
};

}  // namespace

class LIXTEEN_PCB_TITLEBLOCK_DIALOG::PreviewCanvas : public wxPanel
{
public:
    struct Snapshot
    {
        double                                 pageW         = 297.0;
        double                                 pageH         = 210.0;
        std::string                            paperCode     = "A4";
        bool                                   showFrame     = true;
        bool                                   hasBoard      = false;
        double                                 boardMinXMm   = 0.0;
        double                                 boardMinYMm   = 0.0;
        double                                 boardMaxXMm   = 0.0;
        double                                 boardMaxYMm   = 0.0;
        lixteen::sch::TitleBlockAdaptiveConfig cfg;
        lixteen::sch::TitleBlockFields         fields;
        std::string                            authorReviewer;
        bool                                   customWks     = false;
    };

    explicit PreviewCanvas( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxSize( 340, 260 ), wxFULL_REPAINT_ON_RESIZE )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( FromDIP( wxSize( 340, 260 ) ) );
        Bind( wxEVT_PAINT, &PreviewCanvas::onPaint, this );
    }

    void SetSnapshot( const Snapshot& aSnap )
    {
        m_snap = aSnap;
        Refresh( false );
    }

private:
    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize          sz  = GetClientSize();
        const auto&           pal = LixteenGetActiveUiPalette();

        dc.SetBackground( wxBrush( pal.surfaceBg ) );
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( !gc )
            return;

        const bool     dark       = ( pal.mode == LIXTEEN_THEME_MODE::DARK );
        const wxColour paperBg    = dark ? wxColour( 18, 24, 30 ) : wxColour( 252, 250, 244 );
        const wxColour frameCol   = dark ? wxColour( 148, 178, 170 ) : wxColour( 68, 76, 72 );
        const wxColour subLineCol = dark ? wxColour( 96, 114, 126 ) : wxColour( 138, 144, 140 );
        const wxColour labelCol   = dark ? wxColour( 148, 163, 184 ) : wxColour( 108, 114, 120 );
        const wxColour valueCol   = dark ? wxColour( 236, 242, 248 ) : wxColour( 26, 32, 42 );
        const wxColour accentCol  = dark ? wxColour( 88, 166, 255 ) : wxColour( 0, 113, 227 );
        const wxColour okCol      = dark ? wxColour( 52, 211, 153 ) : wxColour( 15, 157, 88 );
        const wxColour warnCol    = dark ? wxColour( 248, 113, 113 ) : wxColour( 220, 38, 38 );

        const auto metrics = lixteen::sch::ComputeTitleBlockLayoutMetrics(
                m_snap.pageW, m_snap.pageH, m_snap.cfg );
        const auto colInfo = lixteen::sch::EvaluateBoardFrameCollision(
                m_snap.pageW, m_snap.pageH, m_snap.cfg, m_snap.hasBoard,
                m_snap.boardMinXMm, m_snap.boardMinYMm, m_snap.boardMaxXMm, m_snap.boardMaxYMm,
                m_snap.showFrame );
        const bool isWarn = colInfo.hitsTitleBlock || colInfo.outsideFrame;

        // Upper region: full page thumbnail with actual PCB board silhouette & collision highlight
        const double pad  = FromDIP( 8 );
        const double topH = std::max( 96.0, sz.y * 0.45 );
        const double topW = std::max( 120.0, sz.x - pad * 2.0 );

        gc->SetPen( wxPen( pal.hairline, 1 ) );
        gc->SetBrush( wxBrush( pal.subBarBg ) );
        gc->DrawRoundedRectangle( pad, pad, topW, topH, 8.0 );

        const double availW = topW - 22.0;
        const double availH = topH - 22.0;
        const double scale  = std::min( availW / std::max( 1.0, metrics.pageWidthMm ),
                                        availH / std::max( 1.0, metrics.pageHeightMm ) );
        const double drawW  = metrics.pageWidthMm * scale;
        const double drawH  = metrics.pageHeightMm * scale;
        const double sx0    = pad + ( topW - drawW ) * 0.5;
        const double sy0    = pad + ( topH - drawH ) * 0.5;

        gc->SetBrush( wxBrush( paperBg ) );
        gc->SetPen( wxPen( frameCol, 1.0 ) );
        gc->DrawRectangle( sx0, sy0, drawW, drawH );

        const double ins = ( metrics.marginMm + metrics.zoneBandMm ) * scale;
        if( m_snap.showFrame )
        {
            gc->SetBrush( *wxTRANSPARENT_BRUSH );
            gc->SetPen( wxPen( frameCol, 1.1 ) );
            gc->DrawRectangle( sx0 + ins, sy0 + ins, std::max( 4.0, drawW - 2.0 * ins ),
                               std::max( 4.0, drawH - 2.0 * ins ) );

            if( m_snap.cfg.showZones && metrics.zoneBandMm > 0.1 )
            {
                const double outIns = metrics.marginMm * scale;
                gc->SetPen( wxPen( subLineCol, 0.75 ) );
                gc->DrawRectangle( sx0 + outIns, sy0 + outIns,
                                   std::max( 4.0, drawW - 2.0 * outIns ),
                                   std::max( 4.0, drawH - 2.0 * outIns ) );
            }
        }

        // Draw PCB board silhouette clamped gently to thumbnail viewport
        if( m_snap.hasBoard && m_snap.boardMaxXMm > m_snap.boardMinXMm + 0.05 )
        {
            const double bx = sx0 + m_snap.boardMinXMm * scale;
            const double by = sy0 + m_snap.boardMinYMm * scale;
            const double bw = ( m_snap.boardMaxXMm - m_snap.boardMinXMm ) * scale;
            const double bh = ( m_snap.boardMaxYMm - m_snap.boardMinYMm ) * scale;

            gc->PushState();
            gc->Clip( pad + 2, pad + 2, topW - 4, topH - 4 );
            gc->SetBrush( wxBrush( wxColour( okCol.Red(), okCol.Green(), okCol.Blue(), dark ? 64 : 52 ) ) );
            gc->SetPen( wxPen( okCol, 1.3 ) );
            gc->DrawRoundedRectangle( bx, by, std::max( 3.0, bw ), std::max( 3.0, bh ), 2.0 );
            gc->PopState();
        }

        // Bottom-right title block highlight box
        if( m_snap.showFrame )
        {
            const double tbDrawW = metrics.tbWidthMm * scale;
            const double tbDrawH = metrics.tbHeightMm * scale;
            const double tbX     = sx0 + drawW - ins - tbDrawW;
            const double tbY     = sy0 + drawH - ins - tbDrawH;
            const wxColour tbCol = isWarn ? warnCol : accentCol;
            gc->SetBrush( wxBrush( wxColour( tbCol.Red(), tbCol.Green(), tbCol.Blue(), isWarn ? 76 : 48 ) ) );
            gc->SetPen( wxPen( tbCol, 1.5 ) );
            gc->DrawRectangle( tbX, tbY, tbDrawW, tbDrawH );
        }

        // Status / metrics caption between thumbnail & zoom preview
        const double midY   = pad + topH + FromDIP( 6 );
        const wxFont capF   = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION );
        const wxColour capC = isWarn ? warnCol : labelCol;
        gc->SetFont( capF, capC );

        wxString capStr;
        if( !m_snap.showFrame )
            capStr = wxString::FromUTF8( "已隐藏 PCB 图框与标题栏（仅显示板卡）" );
        else if( colInfo.hitsTitleBlock )
            capStr = wxString::FromUTF8( "⚠ 板卡压住右下角标题栏，建议点击「按板卡自动适配」" );
        else if( colInfo.outsideFrame )
            capStr = wxString::FromUTF8( "⚠ 板卡超出当前图框安全边界，建议自动扩页" );
        else if( m_snap.customWks )
            capStr = wxString::FromUTF8( "当前使用自定义 .kicad_wks 图框文件" );
        else
            capStr = wxString::Format(
                    wxString::FromUTF8( "✓ 无压框 · 右下角标题栏 %.1f × %.1f mm（自适应）" ),
                    metrics.tbWidthMm, metrics.tbHeightMm );
        gc->DrawText( capStr, pad + 2, midY );

        // Lower region: zoomed bottom-right Title Block layout preview
        const double zoomTop = midY + FromDIP( 19 );
        const double zoomH   = std::max( 64.0, sz.y - zoomTop - pad );
        const double zoomW   = topW;
        gc->SetPen( wxPen( pal.hairline, 1 ) );
        gc->SetBrush( wxBrush( paperBg ) );
        gc->DrawRoundedRectangle( pad, zoomTop, zoomW, zoomH, 8.0 );

        const double zp  = FromDIP( 10 );
        const double zw  = std::max( 40.0, zoomW - zp * 2.0 );
        const double zh  = std::max( 36.0, zoomH - zp * 2.0 );
        const double zSc = std::min( zw / std::max( 1.0, metrics.tbWidthMm ),
                                     zh / std::max( 1.0, metrics.tbHeightMm ) );
        const double bxW = metrics.tbWidthMm * zSc;
        const double bxH = metrics.tbHeightMm * zSc;
        const double bx0 = pad + ( zoomW - bxW ) * 0.5;
        const double by0 = zoomTop + ( zoomH - bxH ) * 0.5;

        gc->SetBrush( *wxTRANSPARENT_BRUSH );
        gc->SetPen( wxPen( frameCol, 1.4 ) );
        gc->DrawRectangle( bx0, by0, bxW, bxH );

        const bool   zhLang = ( m_snap.cfg.lang == lixteen::sch::TitleBlockLang::Zh );
        const wxFont fSmall = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BADGE_MICRO, wxFONTWEIGHT_NORMAL );
        const wxFont fVal   = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION );
        const wxFont fBold  = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD );

        auto clipText = [&]( const wxString& aTxt, double aX, double aY, double aMaxW,
                             const wxFont& aFont, const wxColour& aCol )
        {
            gc->SetFont( aFont, aCol );
            gc->PushState();
            gc->Clip( aX, aY - 2, std::max( 4.0, aMaxW ), 26.0 );
            gc->DrawText( aTxt, aX, aY );
            gc->PopState();
        };

        std::string dispDate = m_snap.fields.date;
        if( dispDate == "${CURRENT_DATE}" )
            dispDate = lixteen::sch::FormatCurrentLocalDateIso();
        else if( dispDate.find( "${CURRENT_DATE}" ) != std::string::npos )
            dispDate = lixteen::sch::FormatCurrentLocalDateTime();

        const wxString wTitle   = FromUtf8( m_snap.fields.sheetTitle );
        const wxString wCompany = FromUtf8( m_snap.fields.company );
        const wxString wProject = FromUtf8( m_snap.fields.projectName );
        const wxString wRev     = FromUtf8( m_snap.fields.revision );
        const wxString wAuthor  = FromUtf8( m_snap.fields.author );
        const wxString wReview  = FromUtf8( m_snap.fields.reviewer );
        const wxString wDate    = FromUtf8( dispDate );
        const wxString wNotes   = FromUtf8( m_snap.fields.notes );
        const wxString wPaper   = FromUtf8( m_snap.paperCode );

        if( m_snap.cfg.style == lixteen::sch::TitleBlockStyle::Ultra2 )
        {
            const double r1 = by0 + bxH * 0.54;
            const double c1 = bx0 + bxW * 0.58;
            const double c2 = bx0 + bxW * 0.83;
            gc->SetPen( wxPen( frameCol, 1.0 ) );
            gc->StrokeLine( bx0, r1, bx0 + bxW, r1 );
            gc->SetPen( wxPen( subLineCol, 0.8 ) );
            gc->StrokeLine( c1, by0, c1, r1 );
            gc->StrokeLine( c2, by0, c2, r1 );
            clipText( wTitle, bx0 + 4, by0 + 4, ( c1 - bx0 ) - 8, fBold, valueCol );
            clipText( wCompany, c1 + 4, by0 + 4, ( c2 - c1 ) - 8, fVal, valueCol );
            clipText( wRev + " " + wPaper, c2 + 3, by0 + 5, ( bx0 + bxW - c2 ) - 6, fBold, accentCol );

            const double b1 = bx0 + bxW * 0.38;
            const double b2 = bx0 + bxW * 0.60;
            const double b3 = bx0 + bxW * 0.86;
            gc->StrokeLine( b1, r1, b1, by0 + bxH );
            gc->StrokeLine( b2, r1, b2, by0 + bxH );
            gc->StrokeLine( b3, r1, b3, by0 + bxH );
            clipText( wProject, bx0 + 4, r1 + 4, ( b1 - bx0 ) - 8, fSmall, valueCol );
            clipText( FromUtf8( m_snap.authorReviewer ), b1 + 4, r1 + 4, ( b2 - b1 ) - 8, fSmall, valueCol );
            clipText( wDate, b2 + 4, r1 + 4, ( b3 - b2 ) - 8, fSmall, valueCol );
            clipText( wxS( "1/1" ), b3 + 3, r1 + 4, ( bx0 + bxW - b3 ) - 6, fBold, valueCol );
        }
        else
        {
            const double r1 = by0 + bxH * 0.40;
            const double r2 = by0 + bxH * 0.70;
            const double c1 = bx0 + bxW * 0.66;
            gc->SetPen( wxPen( frameCol, 1.0 ) );
            gc->StrokeLine( bx0, r1, bx0 + bxW, r1 );
            gc->SetPen( wxPen( subLineCol, 0.8 ) );
            gc->StrokeLine( bx0, r2, bx0 + bxW, r2 );
            gc->StrokeLine( c1, by0, c1, r1 );
            clipText( wTitle, bx0 + 4, by0 + 4, ( c1 - bx0 ) - 8, fBold, valueCol );
            clipText( wCompany, c1 + 4, by0 + 4, ( bx0 + bxW - c1 ) - 8, fVal, valueCol );

            const double m1 = bx0 + bxW * 0.42;
            const double m2 = bx0 + bxW * 0.56;
            const double m3 = bx0 + bxW * 0.78;
            gc->StrokeLine( m1, r1, m1, r2 );
            gc->StrokeLine( m2, r1, m2, r2 );
            gc->StrokeLine( m3, r1, m3, r2 );
            clipText( ( zhLang ? wxString::FromUTF8( "项目: " ) : wxString::FromUTF8( "PROJ: " ) ) + wProject,
                      bx0 + 4, r1 + 3, ( m1 - bx0 ) - 8, fSmall, valueCol );
            clipText( wRev, m1 + 4, r1 + 3, ( m2 - m1 ) - 6, fBold, accentCol );
            clipText( wAuthor, m2 + 4, r1 + 3, ( m3 - m2 ) - 6, fSmall, valueCol );
            clipText( wReview, m3 + 4, r1 + 3, ( bx0 + bxW - m3 ) - 6, fSmall, valueCol );

            const double b1 = bx0 + bxW * 0.42;
            const double b2 = bx0 + bxW * 0.74;
            gc->StrokeLine( b1, r2, b1, by0 + bxH );
            gc->StrokeLine( b2, r2, b2, by0 + bxH );
            clipText( wDate, bx0 + 4, r2 + 3, ( b1 - bx0 ) - 8, fSmall, valueCol );
            clipText( wNotes, b1 + 4, r2 + 3, ( b2 - b1 ) - 8, fSmall, labelCol );
            clipText( wPaper + wxS( " · 1/1" ), b2 + 4, r2 + 3, ( bx0 + bxW - b2 ) - 6, fBold, valueCol );
        }
    }

    Snapshot m_snap;
};

LIXTEEN_PCB_TITLEBLOCK_DIALOG::LIXTEEN_PCB_TITLEBLOCK_DIALOG( PCB_EDIT_FRAME* aFrame ) :
        DIALOG_SHIM( aFrame, wxID_ANY, wxString::FromUTF8( "PCB 页面与图框标题栏设置" ),
                     wxDefaultPosition, wxDefaultSize,
                     wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER ),
        m_frame( aFrame )
{
    auto* root = new wxBoxSizer( wxVERTICAL );
    auto* body = new wxBoxSizer( wxHORIZONTAL );

    // ==================== Left Column: Live Vector Preview & Page/Style Controls ====================
    auto* leftCol = new wxBoxSizer( wxVERTICAL );
    m_preview     = new PreviewCanvas( this );
    leftCol->Add( m_preview, 1, wxEXPAND | wxBOTTOM, FromDIP( 8 ) );

    auto* pageBox  = new wxStaticBoxSizer( wxVERTICAL, this, wxString::FromUTF8( "图幅与自适应样式" ) );
    auto* pageGrid = new wxFlexGridSizer( 2, FromDIP( 6 ), FromDIP( 8 ) );
    pageGrid->AddGrowableCol( 1, 1 );

    auto addRow = [&]( wxFlexGridSizer* aGrid, const char* aLbl, wxWindow* aCtrl )
    {
        auto* st = new wxStaticText( this, wxID_ANY, wxString::FromUTF8( aLbl ) );
        aGrid->Add( st, 0, wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
        aGrid->Add( aCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL );
    };

    wxArrayString paperNames;
    for( const auto& p : kPapers )
        paperNames.Add( wxString::FromUTF8( p.label ) );
    auto* paperRow = new wxBoxSizer( wxHORIZONTAL );
    m_paperChoice  = new wxChoice( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, paperNames );
    auto* autoFitBtn = new wxButton( this, wxID_ANY, wxString::FromUTF8( "按板卡适配" ),
                                     wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT );
    autoFitBtn->SetToolTip( wxString::FromUTF8( "按当前 PCB 板框尺寸自动选择最小不压框 ISO 图幅（优先不移动板卡坐标）" ) );
    paperRow->Add( m_paperChoice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    paperRow->Add( autoFitBtn, 0, wxALIGN_CENTER_VERTICAL );
    pageGrid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "纸张规格" ) ), 0,
                   wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
    pageGrid->Add( paperRow, 1, wxEXPAND );

    wxArrayString oriNames;
    oriNames.Add( wxString::FromUTF8( "横向 (Landscape)" ) );
    oriNames.Add( wxString::FromUTF8( "纵向 (Portrait)" ) );
    m_orientChoice = new wxChoice( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, oriNames );
    addRow( pageGrid, "图纸方向", m_orientChoice );

    auto* customSz = new wxBoxSizer( wxHORIZONTAL );
    m_customWCtrl  = new wxTextCtrl( this, wxID_ANY, "297.0" );
    m_customHCtrl  = new wxTextCtrl( this, wxID_ANY, "210.0" );
    customSz->Add( m_customWCtrl, 1, wxALIGN_CENTER_VERTICAL );
    customSz->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( " × " ) ), 0, wxALIGN_CENTER_VERTICAL );
    customSz->Add( m_customHCtrl, 1, wxALIGN_CENTER_VERTICAL );
    customSz->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( " mm" ) ), 0, wxALIGN_CENTER_VERTICAL );
    pageGrid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "自定义宽高" ) ), 0,
                   wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
    pageGrid->Add( customSz, 1, wxEXPAND );

    wxArrayString styleNames;
    styleNames.Add( wxString::FromUTF8( "工程精简（3行 · 推荐）" ) );
    styleNames.Add( wxString::FromUTF8( "经典双区（3行）" ) );
    styleNames.Add( wxString::FromUTF8( "超薄紧凑（2行 · 最省空间）" ) );
    m_styleChoice = new wxChoice( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, styleNames );
    addRow( pageGrid, "标题栏样式", m_styleChoice );

    wxArrayString langNames;
    langNames.Add( wxString::FromUTF8( "中文标签" ) );
    langNames.Add( wxString::FromUTF8( "英文标签" ) );
    m_langChoice = new wxChoice( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, langNames );
    addRow( pageGrid, "标签语言", m_langChoice );

    auto* scaleRow = new wxBoxSizer( wxHORIZONTAL );
    m_scaleSlider  = new wxSlider( this, wxID_ANY, 100, 75, 150 );
    m_scaleLbl     = new wxStaticText( this, wxID_ANY, "1.00×", wxDefaultPosition, FromDIP( wxSize( 44, -1 ) ) );
    scaleRow->Add( m_scaleSlider, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    scaleRow->Add( m_scaleLbl, 0, wxALIGN_CENTER_VERTICAL );
    pageGrid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "大小微调" ) ), 0,
                   wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
    pageGrid->Add( scaleRow, 1, wxEXPAND );

    pageBox->Add( pageGrid, 0, wxEXPAND | wxALL, FromDIP( 6 ) );

    auto* chkRow = new wxBoxSizer( wxHORIZONTAL );
    m_showFrameChk = new wxCheckBox( this, wxID_ANY, wxString::FromUTF8( "显示图框" ) );
    m_autoScaleChk = new wxCheckBox( this, wxID_ANY, wxString::FromUTF8( "按图幅自动缩放" ) );
    m_zonesChk     = new wxCheckBox( this, wxID_ANY, wxString::FromUTF8( "四边坐标带" ) );
    chkRow->Add( m_showFrameChk, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );
    chkRow->Add( m_autoScaleChk, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );
    chkRow->Add( m_zonesChk, 0, wxALIGN_CENTER_VERTICAL );
    pageBox->Add( chkRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );

    auto* wksRow      = new wxBoxSizer( wxHORIZONTAL );
    m_wksPathCtrl     = new wxTextCtrl( this, wxID_ANY, wxEmptyString );
    m_wksPathCtrl->SetHint( wxString::FromUTF8( "留空使用内置自适应图框（可选 .kicad_wks）" ) );
    auto* browseBtn   = new wxButton( this, wxID_ANY, wxString::FromUTF8( "浏览..." ),
                                      wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT );
    auto* resetWksBtn = new wxButton( this, wxID_ANY, wxString::FromUTF8( "内置" ),
                                      wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT );
    wksRow->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "自定义图框" ) ), 0,
                 wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    wksRow->Add( m_wksPathCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    wksRow->Add( browseBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    wksRow->Add( resetWksBtn, 0, wxALIGN_CENTER_VERTICAL );
    pageBox->Add( wksRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );

    leftCol->Add( pageBox, 0, wxEXPAND );
    body->Add( leftCol, 5, wxEXPAND | wxRIGHT, FromDIP( 12 ) );

    // ==================== Right Column: Auto-Generated + Overridable Fields ====================
    auto* rightCol = new wxBoxSizer( wxVERTICAL );

    auto* sheetBox  = new wxStaticBoxSizer( wxVERTICAL, this, wxString::FromUTF8( "本板标题栏信息（留空自动生成）" ) );
    auto* sheetGrid = new wxFlexGridSizer( 2, FromDIP( 6 ), FromDIP( 8 ) );
    sheetGrid->AddGrowableCol( 1, 1 );

    m_sheetTitleCtrl = new wxTextCtrl( this, wxID_ANY );
    addRow( sheetGrid, "图纸名称", m_sheetTitleCtrl );

    wxArrayString dmNames;
    dmNames.Add( wxString::FromUTF8( "自动跟随当前日期 (YYYY-MM-DD)" ) );
    dmNames.Add( wxString::FromUTF8( "自动跟随日期与时间" ) );
    dmNames.Add( wxString::FromUTF8( "固定日期（手动填写）" ) );
    m_dateModeChoice = new wxChoice( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, dmNames );
    addRow( sheetGrid, "时间模式", m_dateModeChoice );

    auto* dateRow = new wxBoxSizer( wxHORIZONTAL );
    m_dateCtrl    = new wxTextCtrl( this, wxID_ANY );
    auto* nowBtn  = new wxButton( this, wxID_ANY, wxString::FromUTF8( "此刻" ),
                                  wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT );
    dateRow->Add( m_dateCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    dateRow->Add( nowBtn, 0, wxALIGN_CENTER_VERTICAL );
    sheetGrid->Add( new wxStaticText( this, wxID_ANY, wxString::FromUTF8( "日期文本" ) ), 0,
                    wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT );
    sheetGrid->Add( dateRow, 1, wxEXPAND );

    sheetBox->Add( sheetGrid, 0, wxEXPAND | wxALL, FromDIP( 8 ) );
    rightCol->Add( sheetBox, 0, wxEXPAND | wxBOTTOM, FromDIP( 10 ) );

    auto* sharedBox  = new wxStaticBoxSizer( wxVERTICAL, this, wxString::FromUTF8( "工程共享字段（与原理图保持统一规范）" ) );
    auto* sharedGrid = new wxFlexGridSizer( 2, FromDIP( 6 ), FromDIP( 8 ) );
    sharedGrid->AddGrowableCol( 1, 1 );

    m_projectCtrl  = new wxTextCtrl( this, wxID_ANY );
    m_companyCtrl  = new wxTextCtrl( this, wxID_ANY );
    m_revCtrl      = new wxTextCtrl( this, wxID_ANY );
    m_authorCtrl   = new wxTextCtrl( this, wxID_ANY );
    m_reviewerCtrl = new wxTextCtrl( this, wxID_ANY );
    m_notesCtrl    = new wxTextCtrl( this, wxID_ANY );

    addRow( sharedGrid, "项目名称", m_projectCtrl );
    addRow( sharedGrid, "公司/单位", m_companyCtrl );
    addRow( sharedGrid, "版本号", m_revCtrl );
    addRow( sharedGrid, "作者", m_authorCtrl );
    addRow( sharedGrid, "审核", m_reviewerCtrl );
    addRow( sharedGrid, "备注", m_notesCtrl );

    sharedBox->Add( sharedGrid, 0, wxEXPAND | wxALL, FromDIP( 8 ) );

    m_rememberDefChk = new wxCheckBox(
            this, wxID_ANY,
            wxString::FromUTF8( "记住公司 / 作者 / 审核 / 样式为本机默认（新建或空白板卡自动带出）" ) );
    m_rememberDefChk->SetValue( true );
    sharedBox->Add( m_rememberDefChk, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 8 ) );

    auto* syncSchBtn = new wxButton( this, wxID_ANY, wxString::FromUTF8( "↻ 从同工程原理图同步共享字段" ) );
    syncSchBtn->SetToolTip( wxString::FromUTF8( "从当前工程原理图读取项目名称、公司、版本、作者、审核与备注填入本板" ) );
    sharedBox->Add( syncSchBtn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 8 ) );

    rightCol->Add( sharedBox, 1, wxEXPAND );
    body->Add( rightCol, 6, wxEXPAND );

    root->Add( body, 1, wxEXPAND | wxALL, FromDIP( 12 ) );
    root->Add( new wxStaticLine( this ), 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 12 ) );

    // Footer buttons
    auto* footer    = new wxBoxSizer( wxHORIZONTAL );
    auto* resetBtn  = new wxButton( this, wxID_ANY, wxString::FromUTF8( "恢复全部自动生成" ) );
    auto* cancelBtn = new wxButton( this, wxID_CANCEL, wxString::FromUTF8( "取消" ) );
    auto* okBtn     = new wxButton( this, wxID_OK, wxString::FromUTF8( "确定并应用" ) );
    okBtn->SetDefault();

    footer->Add( resetBtn, 0, wxALIGN_CENTER_VERTICAL );
    footer->AddStretchSpacer( 1 );
    footer->Add( cancelBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );
    footer->Add( okBtn, 0, wxALIGN_CENTER_VERTICAL );
    root->Add( footer, 0, wxEXPAND | wxALL, FromDIP( 12 ) );

    SetSizerAndFit( root );
    SetMinSize( FromDIP( wxSize( 860, 580 ) ) );
    CentreOnParent();

    loadInitialState();
    LixteenApplyRecursiveDialogTheme( this, true );
    LixteenApplyUiFontToWindowTree( this );

    auto bindChoice = [&]( wxChoice* aCtrl )
    {
        aCtrl->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& ) {
            updateCustomSizeEnabled();
            if( m_dateModeChoice )
            {
                const int dm = m_dateModeChoice->GetSelection();
                m_dateCtrl->Enable( dm == 2 );
                if( dm == 0 )
                    m_dateCtrl->ChangeValue( FromUtf8( lixteen::sch::FormatCurrentLocalDateIso() ) );
                else if( dm == 1 )
                    m_dateCtrl->ChangeValue( FromUtf8( lixteen::sch::FormatCurrentLocalDateTime() ) );
            }
            refreshLivePreview();
        } );
    };
    bindChoice( m_paperChoice );
    bindChoice( m_orientChoice );
    bindChoice( m_styleChoice );
    bindChoice( m_langChoice );
    bindChoice( m_dateModeChoice );

    auto bindText = [&]( wxTextCtrl* aCtrl )
    {
        aCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& ) {
            if( !m_syncingUi )
                refreshLivePreview();
        } );
    };
    bindText( m_customWCtrl );
    bindText( m_customHCtrl );
    bindText( m_wksPathCtrl );
    bindText( m_sheetTitleCtrl );
    bindText( m_dateCtrl );
    bindText( m_projectCtrl );
    bindText( m_companyCtrl );
    bindText( m_revCtrl );
    bindText( m_authorCtrl );
    bindText( m_reviewerCtrl );
    bindText( m_notesCtrl );

    m_showFrameChk->Bind( wxEVT_CHECKBOX, [this]( wxCommandEvent& ) { refreshLivePreview(); } );
    m_zonesChk->Bind( wxEVT_CHECKBOX, [this]( wxCommandEvent& ) { refreshLivePreview(); } );
    m_autoScaleChk->Bind( wxEVT_CHECKBOX, [this]( wxCommandEvent& ) { refreshLivePreview(); } );
    m_scaleSlider->Bind( wxEVT_SLIDER, [this]( wxCommandEvent& ) {
        m_scaleLbl->SetLabel( wxString::Format( "%.2f×", m_scaleSlider->GetValue() / 100.0 ) );
        refreshLivePreview();
    } );

    autoFitBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { onAutoFitToBoard(); } );
    syncSchBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { onSyncFromSchematic(); } );
    resetBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { onResetAutoFields(); } );
    nowBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { onInsertNowTimestamp(); } );
    browseBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { onBrowseWksFile(); } );
    resetWksBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { onUseBuiltinAdaptive(); } );
}

void LIXTEEN_PCB_TITLEBLOCK_DIALOG::loadInitialState()
{
    m_syncingUi = true;
    const auto defs = lixteen::sch::GetActiveTitleBlockDefaults();

    if( m_frame && m_frame->GetBoard() )
    {
        BOARD*             brd = m_frame->GetBoard();
        const PAGE_INFO&   pi  = brd->GetPageSettings();
        const TITLE_BLOCK& tb  = brd->GetTitleBlock();

        m_hasBoardBox = m_frame->LixteenGetBoardContentBoxMm(
                m_boardMinXMm, m_boardMinYMm, m_boardMaxXMm, m_boardMaxYMm );

        int paperIdx = 0;
        for( int i = 0; i < static_cast<int>( std::size( kPapers ) ); ++i )
        {
            if( kPapers[i].type == pi.GetType() )
            {
                paperIdx = i;
                break;
            }
        }
        m_paperChoice->SetSelection( paperIdx );
        m_orientChoice->SetSelection( pi.IsPortrait() ? 1 : 0 );
        m_customWCtrl->ChangeValue( wxString::Format( "%.1f", pi.GetWidthMM() ) );
        m_customHCtrl->ChangeValue( wxString::Format( "%.1f", pi.GetHeightMM() ) );

        m_showFrameChk->SetValue( brd->IsElementVisible( LAYER_DRAWINGSHEET ) );
        m_wksPathCtrl->ChangeValue( m_frame->Prj().GetProjectFile().m_BoardDrawingSheetFile );

        lixteen::sch::TitleBlockFields raw;
        raw.sheetTitle  = ToUtf8( tb.GetTitle() );
        raw.company     = ToUtf8( tb.GetCompany() );
        raw.revision    = ToUtf8( tb.GetRevision() );
        raw.date        = ToUtf8( tb.GetDate() );
        raw.author      = ToUtf8( tb.GetComment( 0 ) );
        raw.projectName = ToUtf8( tb.GetComment( 1 ) );
        raw.reviewer    = ToUtf8( tb.GetComment( 2 ) );
        raw.notes       = ToUtf8( tb.GetComment( 3 ) );

        lixteen::sch::TitleBlockAutoContext ctx;
        ctx.projectName        = ToUtf8( m_frame->Prj().GetProjectName() );
        ctx.sheetName          = ToUtf8( m_frame->GetScreenDesc() );
        ctx.fileNameStem       = ToUtf8( wxFileName( brd->GetFileName() ).GetName() );
        ctx.osUserName         = lixteen::sch::DetectSystemUserName();
        ctx.gitUserName        = lixteen::sch::DetectGitUserName();
        ctx.rememberedCompany  = defs.company;
        ctx.rememberedAuthor   = defs.author;
        ctx.rememberedReviewer = defs.reviewer;
        ctx.rememberedNotes    = defs.notes;
        ctx.defaultDateMode    = defs.defaultDateMode;

        const auto res     = lixteen::sch::ResolveTitleBlockFields( raw, ctx );
        const auto autoRes = lixteen::sch::ResolveTitleBlockFields( lixteen::sch::TitleBlockFields{}, ctx );

        m_autoSheetTitle  = FromUtf8( autoRes.effective.sheetTitle );
        m_autoProjectName = FromUtf8( autoRes.effective.projectName );
        m_autoRevision    = FromUtf8( autoRes.effective.revision );
        m_autoAuthor      = FromUtf8( autoRes.effective.author );

        m_sheetTitleCtrl->SetHint( wxString::FromUTF8( "自动: " ) + m_autoSheetTitle );
        m_projectCtrl->SetHint( wxString::FromUTF8( "自动: " ) + m_autoProjectName );
        m_revCtrl->SetHint( wxString::FromUTF8( "自动: " ) + m_autoRevision );
        m_authorCtrl->SetHint( wxString::FromUTF8( "自动: " ) + m_autoAuthor );
        m_companyCtrl->SetHint( wxString::FromUTF8( "填写公司或单位名称（会自动记住）" ) );
        m_reviewerCtrl->SetHint( wxString::FromUTF8( "审核人（选填，会自动记住）" ) );
        m_notesCtrl->SetHint( wxString::FromUTF8( "备注或板厂说明（选填）" ) );

        m_sheetTitleCtrl->ChangeValue( res.sheetTitleAuto ? wxString() : FromUtf8( res.effective.sheetTitle ) );
        m_projectCtrl->ChangeValue( res.projectNameAuto ? wxString() : FromUtf8( res.effective.projectName ) );
        m_companyCtrl->ChangeValue( FromUtf8( res.effective.company ) );
        m_revCtrl->ChangeValue( res.revisionAuto ? wxString() : FromUtf8( res.effective.revision ) );
        m_authorCtrl->ChangeValue( FromUtf8( res.effective.author ) );
        m_reviewerCtrl->ChangeValue( FromUtf8( res.effective.reviewer ) );
        m_notesCtrl->ChangeValue( FromUtf8( res.effective.notes ) );

        int dmIdx = 0;
        if( res.effective.dateMode == lixteen::sch::TitleBlockDateMode::AutoDateTime )
            dmIdx = 1;
        else if( res.effective.dateMode == lixteen::sch::TitleBlockDateMode::Fixed )
            dmIdx = 2;
        m_dateModeChoice->SetSelection( dmIdx );
        m_dateCtrl->Enable( dmIdx == 2 );
        if( dmIdx == 0 )
            m_dateCtrl->ChangeValue( FromUtf8( lixteen::sch::FormatCurrentLocalDateIso() ) );
        else if( dmIdx == 1 )
            m_dateCtrl->ChangeValue( FromUtf8( lixteen::sch::FormatCurrentLocalDateTime() ) );
        else
            m_dateCtrl->ChangeValue( FromUtf8( res.effective.date ) );
    }

    m_styleChoice->SetSelection( static_cast<int>( defs.config.style ) );
    m_langChoice->SetSelection( static_cast<int>( defs.config.lang ) );
    m_zonesChk->SetValue( defs.config.showZones );
    m_autoScaleChk->SetValue( defs.config.autoScale );
    const int scPct = std::clamp( static_cast<int>( std::lround( defs.config.userScale * 100.0 ) ), 75, 150 );
    m_scaleSlider->SetValue( scPct );
    m_scaleLbl->SetLabel( wxString::Format( "%.2f×", scPct / 100.0 ) );

    updateCustomSizeEnabled();
    m_syncingUi = false;
    refreshLivePreview();
}

void LIXTEEN_PCB_TITLEBLOCK_DIALOG::updateCustomSizeEnabled()
{
    const int  idx    = std::clamp( m_paperChoice->GetSelection(), 0, static_cast<int>( std::size( kPapers ) ) - 1 );
    const bool isUser = ( kPapers[idx].type == PAGE_SIZE_TYPE::User );
    m_orientChoice->Enable( !isUser );
    m_customWCtrl->Enable( isUser );
    m_customHCtrl->Enable( isUser );
}

void LIXTEEN_PCB_TITLEBLOCK_DIALOG::refreshLivePreview()
{
    if( !m_preview )
        return;

    PreviewCanvas::Snapshot snap;
    const int  idx      = std::clamp( m_paperChoice->GetSelection(), 0, static_cast<int>( std::size( kPapers ) ) - 1 );
    const bool portrait = ( m_orientChoice->GetSelection() == 1 );
    if( kPapers[idx].type == PAGE_SIZE_TYPE::User )
    {
        double w = 297.0, h = 210.0;
        m_customWCtrl->GetValue().ToCDouble( &w );
        m_customHCtrl->GetValue().ToCDouble( &h );
        snap.pageW     = std::clamp( w, 80.0, 2000.0 );
        snap.pageH     = std::clamp( h, 60.0, 2000.0 );
        snap.paperCode = "USER";
    }
    else
    {
        snap.pageW = portrait ? kPapers[idx].hMm : kPapers[idx].wMm;
        snap.pageH = portrait ? kPapers[idx].wMm : kPapers[idx].hMm;
        static constexpr const char* kCodes[] = { "A4", "A3", "A2", "A1", "A0", "USER" };
        snap.paperCode = kCodes[idx];
    }

    snap.showFrame   = m_showFrameChk ? m_showFrameChk->GetValue() : true;
    snap.hasBoard    = m_hasBoardBox;
    snap.boardMinXMm = m_boardMinXMm + m_pendingShiftX;
    snap.boardMinYMm = m_boardMinYMm + m_pendingShiftY;
    snap.boardMaxXMm = m_boardMaxXMm + m_pendingShiftX;
    snap.boardMaxYMm = m_boardMaxYMm + m_pendingShiftY;

    snap.cfg.style     = static_cast<lixteen::sch::TitleBlockStyle>( std::clamp( m_styleChoice->GetSelection(), 0, 2 ) );
    snap.cfg.lang      = static_cast<lixteen::sch::TitleBlockLang>( std::clamp( m_langChoice->GetSelection(), 0, 1 ) );
    snap.cfg.showZones = m_zonesChk->GetValue();
    snap.cfg.autoScale = m_autoScaleChk->GetValue();
    snap.cfg.userScale = m_scaleSlider->GetValue() / 100.0;
    snap.customWks     = !m_wksPathCtrl->GetValue().Trim().IsEmpty();

    lixteen::sch::TitleBlockFields raw;
    raw.sheetTitle  = ToUtf8( m_sheetTitleCtrl->GetValue() );
    raw.projectName = ToUtf8( m_projectCtrl->GetValue() );
    raw.company     = ToUtf8( m_companyCtrl->GetValue() );
    raw.revision    = ToUtf8( m_revCtrl->GetValue() );
    raw.author      = ToUtf8( m_authorCtrl->GetValue() );
    raw.reviewer    = ToUtf8( m_reviewerCtrl->GetValue() );
    raw.notes       = ToUtf8( m_notesCtrl->GetValue() );
    const int dm    = std::clamp( m_dateModeChoice->GetSelection(), 0, 2 );
    raw.date        = lixteen::sch::DateStringForMode(
            static_cast<lixteen::sch::TitleBlockDateMode>( dm ), ToUtf8( m_dateCtrl->GetValue() ) );

    lixteen::sch::TitleBlockAutoContext ctx;
    ctx.sheetName   = ToUtf8( m_autoSheetTitle );
    ctx.projectName = ToUtf8( m_autoProjectName );
    ctx.osUserName  = ToUtf8( m_autoAuthor );
    const auto res  = lixteen::sch::ResolveTitleBlockFields( raw, ctx );

    snap.fields         = res.effective;
    snap.authorReviewer = res.authorReviewerCombined;
    m_preview->SetSnapshot( snap );
}

void LIXTEEN_PCB_TITLEBLOCK_DIALOG::onAutoFitToBoard()
{
    lixteen::sch::TitleBlockAdaptiveConfig cfg;
    cfg.style     = static_cast<lixteen::sch::TitleBlockStyle>( std::clamp( m_styleChoice->GetSelection(), 0, 2 ) );
    cfg.lang      = static_cast<lixteen::sch::TitleBlockLang>( std::clamp( m_langChoice->GetSelection(), 0, 1 ) );
    cfg.showZones = m_zonesChk->GetValue();
    cfg.autoScale = m_autoScaleChk->GetValue();
    cfg.userScale = m_scaleSlider->GetValue() / 100.0;

    const auto fit = lixteen::sch::ComputeBoardAutoFitPage(
            cfg, m_hasBoardBox, m_boardMinXMm, m_boardMinYMm, m_boardMaxXMm, m_boardMaxYMm,
            false, true );

    m_syncingUi = true;
    int paperIdx = 5; // User
    if( !fit.isCustom )
    {
        if( fit.sizeCode == "A4" )      paperIdx = 0;
        else if( fit.sizeCode == "A3" ) paperIdx = 1;
        else if( fit.sizeCode == "A2" ) paperIdx = 2;
        else if( fit.sizeCode == "A1" ) paperIdx = 3;
        else if( fit.sizeCode == "A0" ) paperIdx = 4;
    }
    m_paperChoice->SetSelection( paperIdx );
    m_orientChoice->SetSelection( fit.portrait ? 1 : 0 );
    m_customWCtrl->ChangeValue( wxString::Format( "%.1f", fit.pageWidthMm ) );
    m_customHCtrl->ChangeValue( wxString::Format( "%.1f", fit.pageHeightMm ) );
    m_pendingShiftX = fit.movedBoard ? fit.shiftXMm : 0.0;
    m_pendingShiftY = fit.movedBoard ? fit.shiftYMm : 0.0;
    updateCustomSizeEnabled();
    m_syncingUi = false;
    refreshLivePreview();
}

void LIXTEEN_PCB_TITLEBLOCK_DIALOG::onSyncFromSchematic()
{
    if( !m_frame )
        return;

    lixteen::sch::TitleBlockFields schFields;
    if( !m_frame->LixteenQuerySchematicSharedTitleBlock( schFields ) )
        return;

    m_syncingUi = true;
    if( !schFields.projectName.empty() )
        m_projectCtrl->ChangeValue( FromUtf8( schFields.projectName ) );
    if( !schFields.company.empty() )
        m_companyCtrl->ChangeValue( FromUtf8( schFields.company ) );
    if( !schFields.revision.empty() )
        m_revCtrl->ChangeValue( FromUtf8( schFields.revision ) );
    if( !schFields.author.empty() )
        m_authorCtrl->ChangeValue( FromUtf8( schFields.author ) );
    if( !schFields.reviewer.empty() )
        m_reviewerCtrl->ChangeValue( FromUtf8( schFields.reviewer ) );
    if( !schFields.notes.empty() )
        m_notesCtrl->ChangeValue( FromUtf8( schFields.notes ) );
    m_syncingUi = false;
    refreshLivePreview();
}

void LIXTEEN_PCB_TITLEBLOCK_DIALOG::onResetAutoFields()
{
    m_syncingUi = true;
    m_sheetTitleCtrl->ChangeValue( wxEmptyString );
    m_projectCtrl->ChangeValue( wxEmptyString );
    m_revCtrl->ChangeValue( wxEmptyString );
    m_authorCtrl->ChangeValue( m_autoAuthor );
    m_dateModeChoice->SetSelection( 0 );
    m_dateCtrl->Enable( false );
    m_dateCtrl->ChangeValue( FromUtf8( lixteen::sch::FormatCurrentLocalDateIso() ) );
    m_syncingUi = false;
    refreshLivePreview();
}

void LIXTEEN_PCB_TITLEBLOCK_DIALOG::onInsertNowTimestamp()
{
    m_syncingUi = true;
    m_dateModeChoice->SetSelection( 2 );
    m_dateCtrl->Enable( true );
    m_dateCtrl->ChangeValue( FromUtf8( lixteen::sch::FormatCurrentLocalDateTime() ) );
    m_syncingUi = false;
    refreshLivePreview();
}

void LIXTEEN_PCB_TITLEBLOCK_DIALOG::onBrowseWksFile()
{
    const wxString initDir = m_frame ? m_frame->Prj().GetProjectPath() : wxString();
    wxFileDialog   fd( this, wxString::FromUTF8( "选择自定义图框文件 (.kicad_wks)" ),
                       initDir, wxString(),
                       FILEEXT::DrawingSheetFileWildcard(), wxFD_OPEN | wxFD_FILE_MUST_EXIST );
    if( fd.ShowModal() == wxID_OK )
    {
        m_wksPathCtrl->ChangeValue( fd.GetPath() );
        refreshLivePreview();
    }
}

void LIXTEEN_PCB_TITLEBLOCK_DIALOG::onUseBuiltinAdaptive()
{
    m_wksPathCtrl->ChangeValue( wxEmptyString );
    refreshLivePreview();
}

bool LIXTEEN_PCB_TITLEBLOCK_DIALOG::ApplyToFrame()
{
    if( !m_frame || !m_frame->GetBoard() )
        return false;

    BOARD* brd = m_frame->GetBoard();

    // 1. Update adaptive layout config & optional remembered defaults
    auto defs = lixteen::sch::GetActiveTitleBlockDefaults();
    defs.config.style     = static_cast<lixteen::sch::TitleBlockStyle>( std::clamp( m_styleChoice->GetSelection(), 0, 2 ) );
    defs.config.lang      = static_cast<lixteen::sch::TitleBlockLang>( std::clamp( m_langChoice->GetSelection(), 0, 1 ) );
    defs.config.showZones = m_zonesChk->GetValue();
    defs.config.autoScale = m_autoScaleChk->GetValue();
    defs.config.userScale = m_scaleSlider->GetValue() / 100.0;

    const int  dmIdx = std::clamp( m_dateModeChoice->GetSelection(), 0, 2 );
    const auto dMode = static_cast<lixteen::sch::TitleBlockDateMode>( dmIdx );
    if( dMode != lixteen::sch::TitleBlockDateMode::Fixed )
        defs.defaultDateMode = dMode;

    if( m_rememberDefChk->GetValue() )
    {
        defs.company  = ToUtf8( m_companyCtrl->GetValue().Trim( true ).Trim( false ) );
        defs.author   = ToUtf8( m_authorCtrl->GetValue().Trim( true ).Trim( false ) );
        defs.reviewer = ToUtf8( m_reviewerCtrl->GetValue().Trim( true ).Trim( false ) );
        defs.notes    = ToUtf8( m_notesCtrl->GetValue().Trim( true ).Trim( false ) );
    }
    lixteen::sch::SetActiveTitleBlockDefaults( defs, true );

    // 2. Apply drawing sheet visibility (LAYER_DRAWINGSHEET)
    const bool wantFrameVis = m_showFrameChk ? m_showFrameChk->GetValue() : true;
    brd->SetElementVisibility( LAYER_DRAWINGSHEET, wantFrameVis );
    if( APPEARANCE_CONTROLS* ap = m_frame->GetAppearancePanel() )
        ap->SetObjectVisible( LAYER_DRAWINGSHEET, wantFrameVis );
    if( m_frame->GetCanvas() && m_frame->GetCanvas()->GetView() )
        m_frame->GetCanvas()->GetView()->SetLayerVisible( LAYER_DRAWINGSHEET, wantFrameVis );

    // 3. Apply custom drawing sheet path (empty = built-in adaptive bottom-right layout)
    const wxString wksFile = m_wksPathCtrl->GetValue().Trim( true ).Trim( false );
    m_frame->Prj().GetProjectFile().m_BoardDrawingSheetFile = wksFile;
    BASE_SCREEN::m_DrawingSheetFileName                     = wksFile;
    if( !wksFile.IsEmpty() )
    {
        m_frame->LoadDrawingSheet();
    }
    else
    {
        DS_DATA_MODEL::GetTheInstance().ClearList();
    }

    // 4. Apply paper size
    PAGE_INFO pi  = brd->GetPageSettings();
    const int idx = std::clamp( m_paperChoice->GetSelection(), 0, static_cast<int>( std::size( kPapers ) ) - 1 );
    if( kPapers[idx].type == PAGE_SIZE_TYPE::User )
    {
        double wMm = 297.0, hMm = 210.0;
        m_customWCtrl->GetValue().ToCDouble( &wMm );
        m_customHCtrl->GetValue().ToCDouble( &hMm );
        wMm = std::clamp( wMm, 80.0, 2000.0 );
        hMm = std::clamp( hMm, 60.0, 2000.0 );
        const int wMils = static_cast<int>( std::lround( wMm * 1000.0 / 25.4 ) );
        const int hMils = static_cast<int>( std::lround( hMm * 1000.0 / 25.4 ) );
        pi.SetType( PAGE_SIZE_TYPE::User );
        PAGE_INFO::SetCustomWidthMils( wMils );
        PAGE_INFO::SetCustomHeightMils( hMils );
        pi.SetWidthMils( wMils );
        pi.SetHeightMils( hMils );
    }
    else
    {
        pi.SetType( kPapers[idx].type, m_orientChoice->GetSelection() == 1 );
    }
    m_frame->SetPageSettings( pi );

    // 5. Optional board shift if auto-fit needed to rescue negative/off-page coordinates
    if( std::abs( m_pendingShiftX ) > 0.05 || std::abs( m_pendingShiftY ) > 0.05 )
    {
        m_frame->LixteenTranslateBoardItemsMm( m_pendingShiftX, m_pendingShiftY,
                                               wxString::FromUTF8( "自动适配图幅并归位板卡" ) );
    }

    // 6. Apply title block fields to board
    TITLE_BLOCK    tb       = brd->GetTitleBlock();
    const wxString vTitle   = m_sheetTitleCtrl->GetValue().Trim( true ).Trim( false );
    const wxString vProject = m_projectCtrl->GetValue().Trim( true ).Trim( false );
    const wxString vCompany = m_companyCtrl->GetValue().Trim( true ).Trim( false );
    const wxString vRev     = m_revCtrl->GetValue().Trim( true ).Trim( false );
    const wxString vAuthor  = m_authorCtrl->GetValue().Trim( true ).Trim( false );
    const wxString vReview  = m_reviewerCtrl->GetValue().Trim( true ).Trim( false );
    const wxString vNotes   = m_notesCtrl->GetValue().Trim( true ).Trim( false );
    const wxString vDate    = FromUtf8( lixteen::sch::DateStringForMode( dMode, ToUtf8( m_dateCtrl->GetValue() ) ) );

    tb.SetTitle( vTitle );
    tb.SetCompany( vCompany );
    tb.SetRevision( vRev );
    tb.SetDate( vDate );
    tb.SetComment( 0, vAuthor );
    tb.SetComment( 1, vProject );
    tb.SetComment( 2, vReview );
    tb.SetComment( 3, vNotes );
    brd->SetTitleBlock( tb );

    if( m_frame->GetCanvas() && m_frame->GetCanvas()->GetView() )
    {
        m_frame->GetCanvas()->GetView()->UpdateAllItemsConditionally(
                [&]( KIGFX::VIEW_ITEM* aItem ) -> int
                {
                    EDA_TEXT* text = dynamic_cast<EDA_TEXT*>( aItem );
                    if( text && text->HasTextVars() )
                    {
                        text->ClearRenderCache();
                        text->ClearBoundingBoxCache();
                        return KIGFX::GEOMETRY | KIGFX::REPAINT;
                    }
                    return 0;
                } );
        m_frame->GetCanvas()->GetView()->MarkDirty();
        m_frame->GetCanvas()->GetView()->UpdateAllItems( KIGFX::REPAINT );
        m_frame->GetCanvas()->Refresh();
    }

    m_frame->OnModify();
    lixteen::pcb_mail::EmitLixteenPcbLinkContext( m_frame );
    return true;
}

}  // namespace lixteen::pcb_ui
