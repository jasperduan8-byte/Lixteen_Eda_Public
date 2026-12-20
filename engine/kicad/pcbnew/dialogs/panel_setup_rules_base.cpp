///////////////////////////////////////////////////////////////////////////
// Lixteen EDA Custom Rules Studio Base Panel
///////////////////////////////////////////////////////////////////////////

#include "widgets/std_bitmap_button.h"
#include "widgets/wx_html_report_box.h"
#include <lixteen_theme_bridge.h>
#include <widgets/ui_common.h>

#include "panel_setup_rules_base.h"

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <memory>

namespace
{
class RulesBuilderCardPanel : public wxPanel
{
public:
    RulesBuilderCardPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxTAB_TRAVERSAL | wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE,
                     wxS( "LixteenMacCard" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        Bind( wxEVT_PAINT, &RulesBuilderCardPanel::onPaint, this );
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
} // namespace


PANEL_SETUP_RULES_BASE::PANEL_SETUP_RULES_BASE( wxWindow* parent, wxWindowID id,
                                                const wxPoint& pos, const wxSize& size,
                                                long style, const wxString& name ) :
        wxPanel( parent, id, pos, size, style, name )
{
    wxBoxSizer* bPanelSizer = new wxBoxSizer( wxVERTICAL );

    // =========================================================================
    // Top Visual Rule Builder Card
    // =========================================================================
    m_builderCard = new RulesBuilderCardPanel( this );
    wxBoxSizer* cardSizer = new wxBoxSizer( wxVERTICAL );
    m_builderCard->SetSizer( cardSizer );

    wxBoxSizer* hdrRow = new wxBoxSizer( wxHORIZONTAL );
    m_title = new wxStaticText( m_builderCard, wxID_ANY,
                                _( "可视化条件规则生成器与 .kicad_dru 规则编辑器" ) );
    wxFont tf = m_title->GetFont();
    tf.SetWeight( wxFONTWEIGHT_BOLD );
    m_title->SetFont( tf );
    hdrRow->Add( m_title, 0, wxALIGN_CENTER_VERTICAL );

    hdrRow->AddStretchSpacer( 1 );

    auto sizeBuilderBtn = []( wxButton* aBtn, int aMinW )
    {
        if( !aBtn )
            return;
        const int tw = aBtn->GetTextExtent( aBtn->GetLabel() ).x;
        const wxSize sz( std::max( aBtn->FromDIP( aMinW ), tw + aBtn->FromDIP( 26 ) ),
                         aBtn->FromDIP( 28 ) );
        aBtn->SetMinSize( sz );
        aBtn->SetSize( sz );
    };

    m_builderCheckBtn = new wxButton( m_builderCard, wxID_ANY, _( "校验规则语法" ),
                                      wxDefaultPosition, wxDefaultSize );
    sizeBuilderBtn( m_builderCheckBtn, 114 );
    m_builderCheckBtn->SetToolTip( _( "编译检查下方所有自定义 DRC 规则是否存在语法或引用错误" ) );
    hdrRow->Add( m_builderCheckBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_syntaxHelp = new wxHyperlinkCtrl( m_builderCard, wxID_ANY, _( "完整语法手册" ),
                                        wxEmptyString, wxDefaultPosition, wxDefaultSize, wxHL_DEFAULT_STYLE );
    m_syntaxHelp->SetToolTip( _( "查看 KiCad 自定义 DRC 规则语法与全部示例" ) );
    hdrRow->Add( m_syntaxHelp, 0, wxALIGN_CENTER_VERTICAL );

    cardSizer->Add( hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    wxPanel* cardDivider = new wxPanel( m_builderCard, wxID_ANY, wxDefaultPosition,
                                        wxSize( -1, 1 ), wxBORDER_NONE );
    cardDivider->SetName( wxS( "LixteenHairline" ) );
    cardSizer->Add( cardDivider, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    // Row 1 of Builder: [Template] [Rule Name] [Target A]
    wxBoxSizer* row1 = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* tplLbl = new wxStaticText( m_builderCard, wxID_ANY, _( "规则模板:" ) );
    row1->Add( tplLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

    wxArrayString tplChoices;
    tplChoices.Add( _( "网络类专属间距与线宽" ) );
    tplChoices.Add( _( "两组网络类间高压隔离" ) );
    tplChoices.Add( _( "指定铜层走线线宽" ) );
    tplChoices.Add( _( "BGA/指定器件扇出豁免" ) );
    tplChoices.Add( _( "高速差分对线宽与间距" ) );
    tplChoices.Add( _( "过孔与孔到铜专项间距" ) );
    tplChoices.Add( _( "高压爬电安全间隔 (Creepage)" ) );
    tplChoices.Add( _( "区域禁布与限孔 (Keepout)" ) );
    m_builderTemplateChoice = new wxChoice( m_builderCard, wxID_ANY, wxDefaultPosition,
                                            wxSize( FromDIP( 206 ), -1 ), tplChoices );
    m_builderTemplateChoice->SetSelection( 0 );
    row1->Add( m_builderTemplateChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    wxStaticText* nameLbl = new wxStaticText( m_builderCard, wxID_ANY, _( "规则名:" ) );
    row1->Add( nameLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_builderRuleName = new wxTextCtrl( m_builderCard, wxID_ANY, _( "PWR_Rule" ),
                                        wxDefaultPosition, wxSize( FromDIP( 130 ), -1 ) );
    row1->Add( m_builderRuleName, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_builderTargetALabel = new wxStaticText( m_builderCard, wxID_ANY, _( "目标网络类:" ) );
    row1->Add( m_builderTargetALabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_builderTargetA = new wxComboBox( m_builderCard, wxID_ANY, wxS( "Default" ),
                                       wxDefaultPosition, wxSize( FromDIP( 130 ), -1 ) );
    row1->Add( m_builderTargetA, 1, wxALIGN_CENTER_VERTICAL );

    cardSizer->Add( row1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );

    // Row 2 of Builder: [Target B / Layer] [Val 1] [Val 2] [+ Insert]
    wxBoxSizer* row2 = new wxBoxSizer( wxHORIZONTAL );

    m_builderTargetBLabel = new wxStaticText( m_builderCard, wxID_ANY, _( "对比对象/层:" ) );
    row2->Add( m_builderTargetBLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_builderTargetB = new wxComboBox( m_builderCard, wxID_ANY, wxS( "Default" ),
                                       wxDefaultPosition, wxSize( FromDIP( 140 ), -1 ) );
    row2->Add( m_builderTargetB, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_builderVal1Label = new wxStaticText( m_builderCard, wxID_ANY, _( "最小间距(mm):" ) );
    row2->Add( m_builderVal1Label, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_builderVal1 = new wxTextCtrl( m_builderCard, wxID_ANY, wxS( "0.25" ),
                                    wxDefaultPosition, wxSize( FromDIP( 72 ), -1 ) );
    row2->Add( m_builderVal1, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_builderVal2Label = new wxStaticText( m_builderCard, wxID_ANY, _( "最小线宽(mm):" ) );
    row2->Add( m_builderVal2Label, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );
    m_builderVal2 = new wxTextCtrl( m_builderCard, wxID_ANY, wxS( "0.35" ),
                                    wxDefaultPosition, wxSize( FromDIP( 72 ), -1 ) );
    row2->Add( m_builderVal2, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_builderInsertBtn = new wxButton( m_builderCard, wxID_ANY, _( "+ 插入规则代码" ),
                                       wxDefaultPosition, wxDefaultSize );
    wxFont bf = m_builderInsertBtn->GetFont();
    bf.SetWeight( wxFONTWEIGHT_BOLD );
    m_builderInsertBtn->SetFont( bf );
    sizeBuilderBtn( m_builderInsertBtn, 128 );
    row2->Add( m_builderInsertBtn, 0, wxALIGN_CENTER_VERTICAL );

    cardSizer->Add( row2, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    bPanelSizer->Add( m_builderCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    // =========================================================================
    // Scintilla S-Expression Rule Editor + Error Diagnostics Report
    // =========================================================================
    m_topMargin = new wxBoxSizer( wxVERTICAL );

    m_textEditor = new wxStyledTextCtrl( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, 0, wxEmptyString );
    m_textEditor->SetUseTabs( false );
    m_textEditor->SetTabWidth( 4 );
    m_textEditor->SetIndent( 4 );
    m_textEditor->SetTabIndents( true );
    m_textEditor->SetBackSpaceUnIndents( true );
    m_textEditor->SetViewEOL( false );
    m_textEditor->SetViewWhiteSpace( false );
    m_textEditor->SetMarginWidth( 2, 0 );
    m_textEditor->SetIndentationGuides( true );
    m_textEditor->SetReadOnly( false );
    m_textEditor->SetMarginWidth( 1, FromDIP( 6 ) );
    m_textEditor->SetMarginType( 0, wxSTC_MARGIN_NUMBER );
    m_textEditor->SetMarginWidth( 0, m_textEditor->TextWidth( wxSTC_STYLE_LINENUMBER, wxT( "_99999" ) ) );
    m_textEditor->MarkerDefine( wxSTC_MARKNUM_FOLDER, wxSTC_MARK_BOXPLUS );
    m_textEditor->MarkerDefine( wxSTC_MARKNUM_FOLDEROPEN, wxSTC_MARK_BOXMINUS );
    m_textEditor->MarkerDefine( wxSTC_MARKNUM_FOLDERSUB, wxSTC_MARK_EMPTY );
    m_textEditor->MarkerDefine( wxSTC_MARKNUM_FOLDEREND, wxSTC_MARK_BOXPLUS );
    m_textEditor->MarkerDefine( wxSTC_MARKNUM_FOLDEROPENMID, wxSTC_MARK_BOXMINUS );
    m_textEditor->MarkerDefine( wxSTC_MARKNUM_FOLDERMIDTAIL, wxSTC_MARK_EMPTY );
    m_textEditor->MarkerDefine( wxSTC_MARKNUM_FOLDERTAIL, wxSTC_MARK_EMPTY );
    m_textEditor->SetSelBackground( true, wxSystemSettings::GetColour( wxSYS_COLOUR_HIGHLIGHT ) );
    m_textEditor->SetSelForeground( true, wxSystemSettings::GetColour( wxSYS_COLOUR_HIGHLIGHTTEXT ) );
    m_topMargin->Add( m_textEditor, 3, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    wxBoxSizer* bSizer5 = new wxBoxSizer( wxHORIZONTAL );

    m_compileButton = new STD_BITMAP_BUTTON( this, wxID_ANY, wxNullBitmap, wxDefaultPosition,
                                             wxSize( -1, -1 ), wxBU_AUTODRAW );
    m_compileButton->SetToolTip( _( "检查自定义规则语法" ) );
    bSizer5->Add( m_compileButton, 0, wxALIGN_TOP | wxRIGHT, FromDIP( 6 ) );

    m_errorsReport = new WX_HTML_REPORT_BOX( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxHW_SCROLLBAR_AUTO );
    m_errorsReport->SetMinSize( wxSize( FromDIP( 400 ), FromDIP( 72 ) ) );
    bSizer5->Add( m_errorsReport, 1, wxEXPAND );

    m_topMargin->Add( bSizer5, 1, wxEXPAND );
    bPanelSizer->Add( m_topMargin, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );

    SetSizer( bPanelSizer );
    Layout();
    bPanelSizer->Fit( this );

    // Connect Events
    m_syntaxHelp->Connect( wxEVT_COMMAND_HYPERLINK,
                           wxHyperlinkEventHandler( PANEL_SETUP_RULES_BASE::OnSyntaxHelp ), NULL, this );
    m_textEditor->Connect( wxEVT_RIGHT_DOWN,
                           wxMouseEventHandler( PANEL_SETUP_RULES_BASE::OnContextMenu ), NULL, this );
    m_compileButton->Connect( wxEVT_COMMAND_BUTTON_CLICKED,
                              wxCommandEventHandler( PANEL_SETUP_RULES_BASE::OnCompile ), NULL, this );
    m_builderCheckBtn->Connect( wxEVT_COMMAND_BUTTON_CLICKED,
                                wxCommandEventHandler( PANEL_SETUP_RULES_BASE::OnCompile ), NULL, this );
    m_builderTemplateChoice->Connect( wxEVT_CHOICE,
                                      wxCommandEventHandler( PANEL_SETUP_RULES_BASE::OnBuilderTemplateChanged ),
                                      NULL, this );
    m_builderInsertBtn->Connect( wxEVT_COMMAND_BUTTON_CLICKED,
                                 wxCommandEventHandler( PANEL_SETUP_RULES_BASE::OnBuilderInsertClick ),
                                 NULL, this );
    m_errorsReport->Connect( wxEVT_COMMAND_HTML_LINK_CLICKED,
                             wxHtmlLinkEventHandler( PANEL_SETUP_RULES_BASE::OnErrorLinkClicked ), NULL, this );
}


PANEL_SETUP_RULES_BASE::~PANEL_SETUP_RULES_BASE()
{
    m_syntaxHelp->Disconnect( wxEVT_COMMAND_HYPERLINK,
                              wxHyperlinkEventHandler( PANEL_SETUP_RULES_BASE::OnSyntaxHelp ), NULL, this );
    m_textEditor->Disconnect( wxEVT_RIGHT_DOWN,
                              wxMouseEventHandler( PANEL_SETUP_RULES_BASE::OnContextMenu ), NULL, this );
    m_compileButton->Disconnect( wxEVT_COMMAND_BUTTON_CLICKED,
                                 wxCommandEventHandler( PANEL_SETUP_RULES_BASE::OnCompile ), NULL, this );
    m_builderCheckBtn->Disconnect( wxEVT_COMMAND_BUTTON_CLICKED,
                                   wxCommandEventHandler( PANEL_SETUP_RULES_BASE::OnCompile ), NULL, this );
    m_builderTemplateChoice->Disconnect( wxEVT_CHOICE,
                                         wxCommandEventHandler( PANEL_SETUP_RULES_BASE::OnBuilderTemplateChanged ),
                                         NULL, this );
    m_builderInsertBtn->Disconnect( wxEVT_COMMAND_BUTTON_CLICKED,
                                    wxCommandEventHandler( PANEL_SETUP_RULES_BASE::OnBuilderInsertClick ),
                                    NULL, this );
    m_errorsReport->Disconnect( wxEVT_COMMAND_HTML_LINK_CLICKED,
                                wxHtmlLinkEventHandler( PANEL_SETUP_RULES_BASE::OnErrorLinkClicked ), NULL, this );
}
