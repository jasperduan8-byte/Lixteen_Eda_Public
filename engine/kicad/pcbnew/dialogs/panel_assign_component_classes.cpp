/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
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


#include <dialogs/panel_assign_component_classes.h>

#include <bitmaps.h>
#include <board.h>
#include <component_classes/component_class_assignment_rule.h>
#include <component_classes/component_class_manager.h>
#include <footprint.h>
#include <kiway.h>
#include <lixteen_theme_bridge.h>
#include <pcb_edit_frame.h>
#include <project/project_file.h>
#include <string_utils.h>
#include <tool/selection_tool.h>
#include <tool/tool_manager.h>
#include <tools/pcb_selection_tool.h>
#include <widgets/paged_dialog.h>
#include <widgets/std_bitmap_button.h>
#include <wx/button.h>
#include <wx/combobox.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/grid.h>
#include <wx/panel.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif


namespace
{

wxColour BlendColours( const wxColour& aA, const wxColour& aB, double aRatio )
{
    const double t = std::clamp( aRatio, 0.0, 1.0 );
    return wxColour(
            static_cast<unsigned char>( aA.Red() + ( aB.Red() - aA.Red() ) * t ),
            static_cast<unsigned char>( aA.Green() + ( aB.Green() - aA.Green() ) * t ),
            static_cast<unsigned char>( aA.Blue() + ( aB.Blue() - aA.Blue() ) * t ) );
}


void SizeActionButton( wxWindow* aCtx, wxButton* aBtn, int aExtraW, int aMinH )
{
    if( !aCtx || !aBtn )
        return;

    const wxSize ext = aBtn->GetTextExtent( aBtn->GetLabel() );
    const int    w   = std::max( ext.x + aCtx->FromDIP( aExtraW ), aCtx->FromDIP( 96 ) );
    const int    h   = std::max( ext.y + aCtx->FromDIP( 10 ), aCtx->FromDIP( aMinH ) );
    aBtn->SetMinSize( wxSize( w, h ) );
}


wxString SanitizeSuggestedClassName( const wxString& aRaw )
{
    wxString out = aRaw;
    out.Trim( true ).Trim( false );
    out.Replace( wxS( " " ), wxS( "_" ) );
    out.Replace( wxS( "/" ), wxS( "_" ) );
    out.Replace( wxS( "\\" ), wxS( "_" ) );
    while( out.Contains( wxS( "__" ) ) )
        out.Replace( wxS( "__" ), wxS( "_" ) );
    while( out.StartsWith( wxS( "_" ) ) )
        out.Remove( 0, 1 );
    while( out.EndsWith( wxS( "_" ) ) )
        out.RemoveLast();
    return out;
}

void RetintChildLabelsToSurface( wxWindow* aContainer, const wxColour& aSurfaceBg )
{
    if( !aContainer )
        return;
    for( wxWindow* ch : aContainer->GetChildren() )
    {
        if( dynamic_cast<wxStaticText*>( ch ) || dynamic_cast<wxRadioButton*>( ch )
            || dynamic_cast<wxCheckBox*>( ch ) )
        {
            ch->SetBackgroundColour( aSurfaceBg );
        }
    }
}


wxString FormatSheetDisplayName( const wxString& aKey )
{
    if( aKey.IsEmpty() || aKey == wxS( "/" ) )
        return _( "顶层原理图 (/)" );
    return aKey;
}


void StripNativeRaisedBorder( wxWindow* aWin )
{
    if( !aWin )
        return;

    const long curStyle = aWin->GetWindowStyleFlag();
    if( ( curStyle & wxBORDER_MASK ) != wxBORDER_NONE )
        aWin->SetWindowStyleFlag( ( curStyle & ~wxBORDER_MASK ) | wxBORDER_NONE );

#ifdef __WXMSW__
    if( HWND hwnd = static_cast<HWND>( aWin->GetHWND() ) )
    {
        const LONG_PTR style   = ::GetWindowLongPtrW( hwnd, GWL_STYLE );
        const LONG_PTR exStyle = ::GetWindowLongPtrW( hwnd, GWL_EXSTYLE );
        const LONG_PTR newStyle   = style & ~( WS_BORDER | WS_DLGFRAME );
        const LONG_PTR newExStyle = exStyle & ~( WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE );
        if( newStyle != style )
            ::SetWindowLongPtrW( hwnd, GWL_STYLE, newStyle );
        if( newExStyle != exStyle )
            ::SetWindowLongPtrW( hwnd, GWL_EXSTYLE, newExStyle );
        ::SetWindowPos( hwnd, nullptr, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED );
    }
#endif
}


class ComponentClassWorkflowPanel : public wxPanel
{
public:
    explicit ComponentClassWorkflowPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 520 ), FromDIP( 64 ) ) );
        Bind( wxEVT_PAINT, &ComponentClassWorkflowPanel::onPaint, this );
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

        const double W      = sz.x;
        const double H      = sz.y;
        if( W < 30 || H < 20 )
            return;
        const double padY   = FromDIP( 4 );
        const double arrowW = FromDIP( 24 );
        const double boxH   = std::max( static_cast<double>( FromDIP( 52 ) ), H - padY * 2.0 );
        const double boxW   = std::max( static_cast<double>( FromDIP( 140 ) ), ( W - arrowW * 2.0 ) / 3.0 );

        struct StepSpec
        {
            wxString num;
            wxString title;
            wxString desc;
            wxColour badgeBg;
            wxColour badgeFg;
            wxColour tintBg;
            wxColour borderCol;
        };

        const wxColour blueAccent   = pal.accentBlue;
        const wxColour indigoAccent = pal.dark ? wxColour( 99, 102, 241 ) : wxColour( 79, 70, 229 );
        const wxColour greenAccent  = pal.dark ? wxColour( 22, 163, 74 ) : wxColour( 16, 138, 86 );

        const StepSpec steps[3] = {
            {
                wxS( "1" ),
                _( "按图纸或器件筛选" ),
                _( "下方选中图纸或勾选器件一键归组" ),
                blueAccent,
                *wxWHITE,
                BlendColours( pal.cardBg, blueAccent, pal.dark ? 0.14 : 0.06 ),
                BlendColours( pal.hairline, blueAccent, pal.dark ? 0.42 : 0.28 ),
            },
            {
                wxS( "2" ),
                _( "生成元件类分组" ),
                _( "如 Power_Group · BGA_Group · HV_Parts" ),
                indigoAccent,
                *wxWHITE,
                BlendColours( pal.cardBg, indigoAccent, pal.dark ? 0.14 : 0.06 ),
                BlendColours( pal.hairline, indigoAccent, pal.dark ? 0.42 : 0.28 ),
            },
            {
                wxS( "3" ),
                _( "在自定义规则中引用" ),
                _( "A.hasComponentClass('BGA_Group')" ),
                greenAccent,
                *wxWHITE,
                BlendColours( pal.cardBg, greenAccent, pal.dark ? 0.14 : 0.06 ),
                BlendColours( pal.hairline, greenAccent, pal.dark ? 0.42 : 0.28 ),
            },
        };

        const double radius = FromDIP( 8 );
        const double badgeD = FromDIP( 20 );

        for( int i = 0; i < 3; ++i )
        {
            const double x = i * ( boxW + arrowW );
            const double y = padY;

            gc->SetBrush( gc->CreateBrush( wxBrush( steps[i].tintBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( steps[i].borderCol, 1.0 ) ) );
            gc->DrawRoundedRectangle( x + 0.5, y + 0.5, boxW - 1.0, boxH - 1.0, radius );

            // Step number badge circle
            const double bx = x + FromDIP( 10 );
            const double by = y + FromDIP( 8 );
            gc->SetBrush( gc->CreateBrush( wxBrush( steps[i].badgeBg ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawEllipse( bx, by, badgeD, badgeD );

            // Connecting arrow between cards
            if( i < 2 )
            {
                const double ax1 = x + boxW + FromDIP( 5 );
                const double ax2 = x + boxW + arrowW - FromDIP( 5 );
                const double ay  = y + boxH * 0.5;
                const double ah  = FromDIP( 4 );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.textSecondary, 1.4 ) ) );
                gc->StrokeLine( ax1, ay, ax2, ay );
                gc->StrokeLine( ax2 - ah, ay - ah, ax2, ay );
                gc->StrokeLine( ax2 - ah, ay + ah, ax2, ay );
            }
        }

        gc.reset();

        const wxFont numF = LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD ) );
        const wxFont titleF = LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD ) );
        const wxFont descF = LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) );
        dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );

        for( int i = 0; i < 3; ++i )
        {
            const int x  = static_cast<int>( std::lround( i * ( boxW + arrowW ) ) );
            const int y  = static_cast<int>( std::lround( padY ) );
            const int bx = x + FromDIP( 10 );
            const int by = y + FromDIP( 8 );
            const int bd = static_cast<int>( std::lround( badgeD ) );

            dc.SetFont( numF );
            dc.SetTextForeground( steps[i].badgeFg );
            const wxSize nExt = dc.GetTextExtent( steps[i].num );
            dc.DrawText( steps[i].num, bx + ( bd - nExt.x ) / 2, by + ( bd - nExt.y ) / 2 );

            dc.SetClippingRegion( x + FromDIP( 8 ), y,
                                  std::max( 4, static_cast<int>( std::lround( boxW ) ) - FromDIP( 16 ) ),
                                  static_cast<int>( std::lround( boxH ) ) );
            dc.SetFont( titleF );
            dc.SetTextForeground( pal.textPrimary );
            const wxSize tExt = dc.GetTextExtent( steps[i].title );
            dc.DrawText( steps[i].title, bx + bd + FromDIP( 7 ), by + ( bd - tExt.y ) / 2 );

            dc.SetFont( descF );
            dc.SetTextForeground( pal.textSecondary );
            dc.DrawText( steps[i].desc, x + FromDIP( 10 ), y + FromDIP( 33 ) );
            dc.DestroyClippingRegion();
        }
    }
};


class EmptyAssignmentsHintPanel : public wxPanel
{
public:
    explicit EmptyAssignmentsHintPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE, wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetMinSize( wxSize( FromDIP( 420 ), FromDIP( 44 ) ) );
        Bind( wxEVT_PAINT, &EmptyAssignmentsHintPanel::onPaint, this );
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

        const double W = sz.x;
        const double H = sz.y;
        if( W < 20 || H < 16 )
            return;

        const wxColour fillCol   = BlendColours( pal.cardBg, pal.chromeBg, pal.dark ? 0.55 : 0.65 );
        const wxColour borderCol = BlendColours( pal.hairline, pal.accentBlue, pal.dark ? 0.25 : 0.20 );

        wxGraphicsPenInfo penInfo( borderCol, 1.0 );
        penInfo.Style( wxPENSTYLE_SHORT_DASH );
        gc->SetBrush( gc->CreateBrush( wxBrush( fillCol ) ) );
        gc->SetPen( gc->CreatePen( penInfo ) );
        gc->DrawRoundedRectangle( 1.0, 2.0, W - 2.0, H - 4.0, FromDIP( 8 ) );

        const wxFont pillF = LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_BOLD ) );
        const wxFont msgF = LixteenScaleFontForMemoryDC(
                this, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_NORMAL ) );
        const wxString pillTxt = _( "暂无规则" );
        dc.SetFont( pillF );
        const wxSize pExt = dc.GetTextExtent( pillTxt );

        const double pillW = pExt.x + FromDIP( 16 );
        const double pillH = pExt.y + FromDIP( 6 );
        const double pillX = FromDIP( 12 );
        const double pillY = ( H - pillH ) * 0.5;
        gc->SetBrush( gc->CreateBrush( wxBrush( pal.accentBlueSoftBg ) ) );
        gc->SetPen( *wxTRANSPARENT_PEN );
        gc->DrawRoundedRectangle( pillX, pillY, pillW, pillH, pillH * 0.5 );
        gc.reset();

        dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
        dc.SetFont( pillF );
        dc.SetTextForeground( pal.accentBlue );
        dc.DrawText( pillTxt, static_cast<int>( std::lround( pillX ) ) + FromDIP( 8 ),
                     static_cast<int>( std::lround( pillY + ( pillH - pExt.y ) * 0.5 ) ) );

        dc.SetFont( msgF );
        dc.SetTextForeground( pal.textSecondary );
        const int      msgX   = static_cast<int>( std::lround( pillX + pillW ) ) + FromDIP( 10 );
        const int      availW = std::max( 20, sz.x - msgX - FromDIP( 10 ) );
        const wxString msg    = wxControl::Ellipsize(
                _( "可在下方「板卡图纸与器件浏览器」选中图纸或器件一键生成元件类，或点击右上角「+ 添加自定义分配」手动配置条件。" ),
                dc, wxELLIPSIZE_END, availW );
        const wxSize mExt = dc.GetTextExtent( msg );
        dc.DrawText( msg, msgX, ( sz.y - mExt.y ) / 2 );
    }
};

} // namespace


/**************************************************************************************************
 *
 * PANEL_ASSIGN_COMPONENT_CLASSES implementation
 * This is the top-level panel for component class configuration
 *
 *************************************************************************************************/

PANEL_ASSIGN_COMPONENT_CLASSES::PANEL_ASSIGN_COMPONENT_CLASSES(
        wxWindow* aParentWindow, PCB_EDIT_FRAME* aFrame,
        std::shared_ptr<COMPONENT_CLASS_SETTINGS> aSettings, DIALOG_SHIM* aDlg ) :
        PANEL_ASSIGN_COMPONENT_CLASSES_BASE( aParentWindow ), m_dlg( aDlg ), m_frame( aFrame ),
        m_componentClassSettings( std::move( aSettings ) ),
        m_assignmentsList( static_cast<wxBoxSizer*>( m_assignmentsScrollWindow->GetSizer() ) )
{
    // Load footprint fields and sheet names
    const BOARD*       board = m_frame ? dynamic_cast<BOARD*>( m_frame->GetModel() ) : nullptr;
    std::set<wxString> fieldsSet;
    std::set<wxString> sheetsSet;

    if( board )
    {
        for( const FOOTPRINT* fp : board->Footprints() )
        {
            wxString sheetName = fp->GetSheetname();
            if( sheetName.IsEmpty() )
                sheetName = fp->GetSheetfile();
            if( sheetName.EndsWith( wxS( ".kicad_sch" ) ) )
                sheetName = sheetName.Left( sheetName.Length() - 10 );

            if( !sheetName.empty() )
            {
                sheetName.Replace( wxT( "\"" ), wxT( "" ) );
                sheetName.Replace( wxT( "'" ), wxT( "" ) );
                sheetsSet.insert( sheetName );
            }

            BrowserFpRow row;
            row.ref       = fp->GetReferenceAsString();
            row.value     = fp->GetValueAsString();
            row.footprint = fp->GetFPID().GetLibItemName().wx_str();
            row.sheet     = sheetName.IsEmpty() ? _( "顶层/未归属图纸" ) : sheetName;
            row.padCount  = static_cast<int>( fp->Pads().size() );
            m_allFpRows.push_back( std::move( row ) );

            for( const PCB_FIELD* field : fp->GetFields() )
            {
                wxCHECK2( field, continue );

                fieldsSet.insert( field->GetName() );
            }
        }
    }

    std::sort( m_allFpRows.begin(), m_allFpRows.end(),
               []( const BrowserFpRow& a, const BrowserFpRow& b )
               {
                   return StrNumCmp( a.ref, b.ref ) < 0;
               } );

    // Sort field names
    std::vector<wxString> fieldNames( fieldsSet.begin(), fieldsSet.end() );
    std::ranges::sort( fieldNames,
                       []( const wxString& a, const wxString& b )
                       {
                           return a.Cmp( b ) < 0;
                       } );

    m_fieldNames = std::move( fieldNames );

    // Sort sheet names
    std::vector<wxString> sheetNames( sheetsSet.begin(), sheetsSet.end() );
    std::ranges::sort( sheetNames,
                       []( const wxString& a, const wxString& b )
                       {
                           return a.Cmp( b ) < 0;
                       } );

    m_sheetNames = std::move( sheetNames );

    // Get references of currently selected items
    std::set<wxString> refsSet;

    if( m_frame )
    {
        for( const EDA_ITEM* item : m_frame->GetCurrentSelection() )
        {
            if( item->Type() != PCB_FOOTPRINT_T )
                continue;

            const FOOTPRINT* fp = static_cast<const FOOTPRINT*>( item );
            wxString         ref = fp->GetReferenceAsString();
            refsSet.insert( ref );
        }
    }

    std::vector<wxString> refs( refsSet.begin(), refsSet.end() );
    std::ranges::sort( refs,
                       []( const wxString& a, const wxString& b )
                       {
                           return a.Cmp( b ) < 0;
                       } );

    m_selectionRefs = std::move( refs );

    rebuildSequoiaLayout();
    buildBoardSheetsAndComponentsBrowser();
    updateAssignmentsLayout();
    ApplyThemeColors( LixteenGetActiveUiPalette().dark );

    CallAfter( [this, alive = m_alive]()
    {
        if( !alive || !alive->load() || IsBeingDeleted() )
            return;
        if( m_targetClassCombo )
            m_targetClassCombo->SetSelection( 0, 0 );
        adjustSheetsGridColumns();
        adjustBrowserGridColumns();
    } );
}


PANEL_ASSIGN_COMPONENT_CLASSES::~PANEL_ASSIGN_COMPONENT_CLASSES()
{
    if( m_alive )
        m_alive->store( false );

    if( m_frame )
    {
        BOARD*              board   = dynamic_cast<BOARD*>( m_frame->GetModel() );
        PCB_SELECTION_TOOL* selTool = m_frame->GetToolManager()
                                              ? m_frame->GetToolManager()->GetTool<PCB_SELECTION_TOOL>()
                                              : nullptr;

        if( board && selTool )
        {
            for( FOOTPRINT* fp : board->Footprints() )
                selTool->UnbrightenItem( fp );
        }

        if( m_frame->GetCanvas() )
            m_frame->GetCanvas()->Refresh();
    }
}


bool PANEL_ASSIGN_COMPONENT_CLASSES::TransferDataToWindow()
{
    if( !m_componentClassSettings )
        return false;

    // Load sheet-level settings
    if( m_assignSheetClasses )
        m_assignSheetClasses->SetValue( m_componentClassSettings->GetEnableSheetComponentClasses() );

    // Clear any previously populated cards before repopulating (prevents duplicates on ImportSettingsFrom)
    while( !m_assignments.empty() )
        RemoveAssignment( m_assignments.back() );

    // Load dynamic component class assignments
    for( const auto& assignmentData : m_componentClassSettings->GetComponentClassAssignments() )
    {
        PANEL_COMPONENT_CLASS_ASSIGNMENT* assignment = addAssignment();
        assignment->SetComponentClass( assignmentData.GetComponentClass() );
        assignment->SetConditionsOperator( assignmentData.GetConditionsOperator() );

        for( const auto& [conditionType, primaryData, secondaryData] : assignmentData.GetConditions() )
        {
            if( CONDITION_DATA* match = assignment->AddCondition( conditionType ) )
            {
                match->SetPrimaryField( primaryData );
                match->SetSecondaryField( secondaryData );
            }
        }
    }

    updateAssignmentsLayout();
    return true;
}


bool PANEL_ASSIGN_COMPONENT_CLASSES::TransferDataFromWindow()
{
    if( !Validate() )
        return false;

    // Save sheet-level settings
    m_componentClassSettings->SetEnableSheetComponentClasses( m_assignSheetClasses->GetValue() );

    // Save dynamic component class assignments
    m_componentClassSettings->ClearComponentClassAssignments();

    for( const auto assignment : m_assignments )
    {
        COMPONENT_CLASS_ASSIGNMENT_DATA assignmentData = assignment->GenerateAssignmentData();
        m_componentClassSettings->AddComponentClassAssignment( assignmentData );
    }

    return true;
}


bool PANEL_ASSIGN_COMPONENT_CLASSES::Validate()
{
    GetFrame()->GetCanvas()->Refresh();

    for( PANEL_COMPONENT_CLASS_ASSIGNMENT* assignment : m_assignments )
    {
        const COMPONENT_CLASS_ASSIGNMENT_DATA assignmentData = assignment->GenerateAssignmentData();
        const std::shared_ptr<COMPONENT_CLASS_ASSIGNMENT_RULE> rule =
                COMPONENT_CLASS_MANAGER::CompileAssignmentRule( assignmentData );

        if( !rule )
        {
            const wxString msg = wxString::Format( _( "Error with conditions for component class assignment %s" ),
                                                   assignment->GetComponentClass() );
            PAGED_DIALOG::GetDialog( this )->SetError( msg, this, assignment );
            scrollToAssignment( assignment );
            assignment->SetFocus();
            return false;
        }
    }

    return true;
}


void PANEL_ASSIGN_COMPONENT_CLASSES::OnAddAssignmentClick( wxCommandEvent& event )
{
    PANEL_COMPONENT_CLASS_ASSIGNMENT* assignment = addAssignment();
    scrollToAssignment( assignment );
}


void PANEL_ASSIGN_COMPONENT_CLASSES::styleAssignmentCard( PANEL_COMPONENT_CLASS_ASSIGNMENT* aCard )
{
    if( !aCard )
        return;

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    StripNativeRaisedBorder( aCard );
    LixteenApplyRecursiveDialogTheme( aCard, false );
    const wxColour cardSurf = pal.dark ? BlendColours( pal.cardBg, pal.hairline, 0.24 ) : pal.chromeBg;
    aCard->SetBackgroundColour( cardSurf );
    RetintChildLabelsToSurface( aCard, cardSurf );

    for( wxWindow* child : aCard->GetChildren() )
    {
        if( auto* pnl = dynamic_cast<wxPanel*>( child ) )
        {
            StripNativeRaisedBorder( pnl );
            pnl->SetBackgroundColour( pal.cardBg );
            RetintChildLabelsToSurface( pnl, pal.cardBg );
        }
    }
    aCard->Refresh();
}


PANEL_COMPONENT_CLASS_ASSIGNMENT* PANEL_ASSIGN_COMPONENT_CLASSES::addAssignment()
{
    PANEL_COMPONENT_CLASS_ASSIGNMENT* assignmentPanel =
            new PANEL_COMPONENT_CLASS_ASSIGNMENT( m_assignmentsScrollWindow, this, m_dlg );

#if __OSX__
    m_assignmentsList->Add( assignmentPanel, 0, wxEXPAND, 5 );
#else
    m_assignmentsList->Add( assignmentPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );
#endif

    m_assignments.push_back( assignmentPanel );
    styleAssignmentCard( assignmentPanel );
    updateAssignmentsLayout();

    return assignmentPanel;
}


void PANEL_ASSIGN_COMPONENT_CLASSES::scrollToAssignment(
        const PANEL_COMPONENT_CLASS_ASSIGNMENT* aAssignment ) const
{
    if( !aAssignment || !m_assignmentsScrollWindow )
        return;

    const wxPoint viewStart     = m_assignmentsScrollWindow->GetViewStart();
    const wxPoint panelPosition = aAssignment->GetPosition();
    const wxSize  panelSize     = aAssignment->GetClientSize();

    m_assignmentsScrollWindow->Scroll( viewStart.x, panelPosition.y + panelSize.y );
}


void PANEL_ASSIGN_COMPONENT_CLASSES::RemoveAssignment( PANEL_COMPONENT_CLASS_ASSIGNMENT* aPanel )
{
    if( !aPanel )
        return;

    auto it = std::ranges::find( m_assignments, aPanel );
    if( it != m_assignments.end() )
        m_assignments.erase( it );

    if( m_assignmentsList )
        m_assignmentsList->Detach( aPanel );
    aPanel->Destroy();
    updateAssignmentsLayout();
}


void PANEL_ASSIGN_COMPONENT_CLASSES::RefreshAssignmentsScrollRange()
{
    if( m_assignmentsScrollWindow )
    {
        m_assignmentsScrollWindow->Layout();
        m_assignmentsScrollWindow->FitInside();
    }
    if( m_assignmentsCard )
        m_assignmentsCard->Layout();
    Layout();
}


void PANEL_ASSIGN_COMPONENT_CLASSES::rebuildSequoiaLayout()
{
    wxSizer* rootSizer = GetSizer();
    if( !rootSizer )
        return;

    // Detach base controls without destroying them (base destructor unbinds m_btnAddAssignment)
    rootSizer->Detach( m_assignSheetClasses );
    rootSizer->Detach( m_staticline1 );
    rootSizer->Detach( m_assignmentsScrollWindow );
    if( m_staticline1 )
        m_staticline1->Hide();
    if( m_staticText3 )
        m_staticText3->Hide();
    rootSizer->Clear( false );

    wxFont baseF  = GetFont();
    wxFont titleF = baseF;
    titleF.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    wxFont smallF = baseF;
    smallF.SetPointSize( std::max( 8, baseF.GetPointSize() - 1 ) );

    // =========================================================================
    // 1. Top Overview Card: Auto Sheet Class Toggle + 3-Step Visual Guide
    // =========================================================================
    m_topCard = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    m_topCard->SetName( wxS( "LixteenMacCard" ) );
    wxBoxSizer* topV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* topHdr = new wxBoxSizer( wxHORIZONTAL );
    if( m_assignSheetClasses )
    {
        m_assignSheetClasses->Reparent( m_topCard );
        m_assignSheetClasses->SetLabel( _( "按原理图图纸自动分配元件类" ) );
        m_assignSheetClasses->SetFont( titleF );
        m_assignSheetClasses->SetToolTip(
                _( "勾选后，系统会自动将每张原理图子页内的器件归入同名元件类，便于在「自定义规则」中按模块设置局部约束。" ) );
        topHdr->Add( m_assignSheetClasses, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );
    }

    wxStaticText* topHint = new wxStaticText(
            m_topCard, wxID_ANY,
            _( "把同类器件打包为「元件类」，即可在自定义规则中为其设置专属间距、区域禁布或装配约束" ) );
    topHint->SetName( wxS( "LixteenMacMuted" ) );
    topHint->SetFont( smallF );
    topHdr->Add( topHint, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    if( m_btnAddAssignment )
    {
        m_btnAddAssignment->Reparent( m_topCard );
        m_btnAddAssignment->SetLabel( _( "+ 添加自定义分配" ) );
        m_btnAddAssignment->SetFont( smallF );
        SizeActionButton( this, m_btnAddAssignment, 24, 28 );
        topHdr->Add( m_btnAddAssignment, 0, wxALIGN_CENTER_VERTICAL );
    }

    topV->Add( topHdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );

    wxPanel* topRule = new wxPanel( m_topCard, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    topRule->SetName( wxS( "LixteenHairline" ) );
    topV->Add( topRule, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 8 ) );

    m_diagramPanel = new ComponentClassWorkflowPanel( m_topCard );
    topV->Add( m_diagramPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    m_topCard->SetSizer( topV );
    rootSizer->Add( m_topCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );

    // =========================================================================
    // 2. Custom Assignments Card: Compact Empty Banner -> Expands When Populated
    // =========================================================================
    m_assignmentsCard = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    m_assignmentsCard->SetName( wxS( "LixteenMacCard" ) );
    wxBoxSizer* asgV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* asgHdr = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* asgTitle = new wxStaticText( m_assignmentsCard, wxID_ANY, _( "自定义元件类分配规则" ) );
    asgTitle->SetFont( titleF );
    asgHdr->Add( asgTitle, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_assignmentsCountLbl = new wxStaticText( m_assignmentsCard, wxID_ANY, _( "当前 0 条自定义规则" ) );
    m_assignmentsCountLbl->SetName( wxS( "LixteenMacMuted" ) );
    m_assignmentsCountLbl->SetFont( smallF );
    asgHdr->Add( m_assignmentsCountLbl, 1, wxALIGN_CENTER_VERTICAL );
    asgV->Add( asgHdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 7 ) );

    wxPanel* asgRule = new wxPanel( m_assignmentsCard, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    asgRule->SetName( wxS( "LixteenHairline" ) );
    asgV->Add( asgRule, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 8 ) );

    m_emptyStatePanel = new EmptyAssignmentsHintPanel( m_assignmentsCard );
    asgV->Add( m_emptyStatePanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );

    if( m_assignmentsScrollWindow )
    {
        m_assignmentsScrollWindow->Reparent( m_assignmentsCard );
        m_assignmentsScrollWindow->SetWindowStyleFlag( wxVSCROLL | wxTAB_TRAVERSAL );
        asgV->Add( m_assignmentsScrollWindow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 4 ) );
    }
    m_assignmentsCard->SetSizer( asgV );

    m_assignmentsCardItem =
            rootSizer->Add( m_assignmentsCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 6 ) );
}


void PANEL_ASSIGN_COMPONENT_CLASSES::updateAssignmentsLayout()
{
    const bool hasRules = !m_assignments.empty();

    if( m_emptyStatePanel )
        m_emptyStatePanel->Show( !hasRules );

    if( m_assignmentsCountLbl )
    {
        if( hasRules )
        {
            m_assignmentsCountLbl->SetLabel(
                    wxString::Format( _( "当前 %zu 条规则 · 点击卡片内高亮图标可在 PCB 画布实时预览匹配器件" ),
                                      m_assignments.size() ) );
        }
        else
        {
            m_assignmentsCountLbl->SetLabel( _( "当前 0 条自定义规则" ) );
        }
    }

    if( m_assignmentsScrollWindow )
    {
        m_assignmentsScrollWindow->Show( hasRules );
        if( hasRules )
        {
            m_assignmentsScrollWindow->ShowScrollbars( wxSHOW_SB_NEVER, wxSHOW_SB_DEFAULT );
            m_assignmentsScrollWindow->SetScrollRate( 0, 5 );
            const int minH = ( m_assignments.size() == 1 ) ? FromDIP( 138 ) : FromDIP( 178 );
            m_assignmentsScrollWindow->SetMinSize( wxSize( -1, minH ) );
            m_assignmentsScrollWindow->FitInside();
        }
        else
        {
            m_assignmentsScrollWindow->SetScrollbars( 0, 0, 0, 0 );
            m_assignmentsScrollWindow->SetMinSize( wxSize( -1, 0 ) );
        }
    }

    if( m_assignmentsCardItem )
        m_assignmentsCardItem->SetProportion( hasRules ? 1 : 0 );

    if( m_assignmentsCard )
        m_assignmentsCard->Layout();

    Layout();

    CallAfter( [this, alive = m_alive]()
    {
        if( !alive || !alive->load() || IsBeingDeleted() )
            return;
        adjustSheetsGridColumns();
        adjustBrowserGridColumns();
    } );
}


void PANEL_ASSIGN_COMPONENT_CLASSES::buildBoardSheetsAndComponentsBrowser()
{
    wxSizer* rootSizer = GetSizer();
    if( !rootSizer )
        return;

    m_browserCard = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    m_browserCard->SetName( wxS( "LixteenMacCard" ) );
    wxBoxSizer* cardV = new wxBoxSizer( wxVERTICAL );

    wxFont baseF  = GetFont();
    wxFont titleF = baseF;
    titleF.SetWeight( wxFONTWEIGHT_SEMIBOLD );
    wxFont smallF = baseF;
    smallF.SetPointSize( std::max( 8, baseF.GetPointSize() - 1 ) );

    wxBoxSizer* hdrRow = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* hdrTitle = new wxStaticText( m_browserCard, wxID_ANY, _( "当前板卡图纸与器件浏览器" ) );
    hdrTitle->SetFont( titleF );
    hdrRow->Add( hdrTitle, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxStaticText* hdrSub = new wxStaticText( m_browserCard, wxID_ANY,
                                             _( "选中图纸或器件后可一键创建元件类（支持 Ctrl / Shift 多选）" ) );
    hdrSub->SetName( wxS( "LixteenMacMuted" ) );
    hdrSub->SetFont( smallF );
    hdrRow->Add( hdrSub, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    m_browserCountLbl = new wxStaticText( m_browserCard, wxID_ANY, wxEmptyString );
    m_browserCountLbl->SetName( wxS( "LixteenMacMuted" ) );
    m_browserCountLbl->SetFont( smallF );
    hdrRow->Add( m_browserCountLbl, 0, wxALIGN_CENTER_VERTICAL );
    cardV->Add( hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );

    wxPanel* rule = new wxPanel( m_browserCard, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    rule->SetName( wxS( "LixteenHairline" ) );
    cardV->Add( rule, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 8 ) );

    // Prepare naturally sorted sheet counts
    std::map<wxString, int> sheetCountMap;
    for( const auto& r : m_allFpRows )
        sheetCountMap[r.sheet]++;

    m_allSheetCounts.clear();
    m_allSheetCounts.reserve( sheetCountMap.size() );
    for( const auto& [shName, cnt] : sheetCountMap )
        m_allSheetCounts.emplace_back( shName, cnt );

    std::sort( m_allSheetCounts.begin(), m_allSheetCounts.end(),
               []( const auto& a, const auto& b )
               {
                   return StrNumCmp( a.first, b.first ) < 0;
               } );

    // Body: Left = Filterable Schematic Sheets Grid, Right = Responsive PCB Footprints Grid
    wxBoxSizer* bodyH = new wxBoxSizer( wxHORIZONTAL );

    // Left: Sheets column
    wxBoxSizer* leftV = new wxBoxSizer( wxVERTICAL );
    m_sheetSearchCtrl = new wxTextCtrl( m_browserCard, wxID_ANY, wxEmptyString,
                                        wxDefaultPosition, wxSize( FromDIP( 240 ), FromDIP( 26 ) ) );
    m_sheetSearchCtrl->SetHint( _( "筛选图纸名称..." ) );
    m_sheetSearchCtrl->SetFont( smallF );
    leftV->Add( m_sheetSearchCtrl, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    m_sheetsGrid = new wxGrid( m_browserCard, wxID_ANY, wxDefaultPosition,
                               wxSize( FromDIP( 240 ), FromDIP( 180 ) ) );
    m_sheetsGrid->CreateGrid( 0, 2 );
    m_sheetsGrid->SetRowLabelSize( 0 );
    m_sheetsGrid->SetColLabelSize( FromDIP( 26 ) );
    m_sheetsGrid->SetDefaultRowSize( FromDIP( 24 ), true );
    m_sheetsGrid->SetMargins( 0, 0 );
    m_sheetsGrid->EnableEditing( false );
    m_sheetsGrid->EnableDragRowSize( false );
    m_sheetsGrid->SetSelectionMode( wxGrid::wxGridSelectRows );
    m_sheetsGrid->SetFont( smallF );
    m_sheetsGrid->SetLabelFont( smallF );
    m_sheetsGrid->SetColLabelValue( 0, _( "原理图图纸" ) );
    m_sheetsGrid->SetColLabelValue( 1, _( "器件数" ) );
    m_sheetsGrid->SetColSize( 0, FromDIP( 172 ) );
    m_sheetsGrid->SetColSize( 1, FromDIP( 52 ) );
    leftV->Add( m_sheetsGrid, 1, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    m_btnAddSheetCls = new wxButton( m_browserCard, wxID_ANY, _( "按所选图纸创建元件类" ),
                                     wxDefaultPosition, wxDefaultSize );
    m_btnAddSheetCls->SetFont( smallF );
    SizeActionButton( this, m_btnAddSheetCls, 24, 28 );
    m_btnAddSheetCls->Enable( false );
    m_btnAddSheetCls->SetToolTip( _( "请先在上方图纸清单中选中一张具体图纸" ) );
    leftV->Add( m_btnAddSheetCls, 0, wxEXPAND );
    bodyH->Add( leftV, 0, wxEXPAND | wxRIGHT, FromDIP( 10 ) );

    // Right: Footprints column
    wxBoxSizer* rightV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* actRow = new wxBoxSizer( wxHORIZONTAL );
    m_fpSearchCtrl = new wxTextCtrl( m_browserCard, wxID_ANY, wxEmptyString,
                                     wxDefaultPosition, wxSize( FromDIP( 160 ), FromDIP( 26 ) ) );
    m_fpSearchCtrl->SetHint( _( "搜索位号 / 数值 / 封装 / 图纸..." ) );
    m_fpSearchCtrl->SetFont( smallF );
    actRow->Add( m_fpSearchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxStaticText* clsLbl = new wxStaticText( m_browserCard, wxID_ANY, _( "目标类名：" ) );
    clsLbl->SetFont( smallF );
    actRow->Add( clsLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

    wxArrayString classPresets;
    classPresets.Add( wxS( "Power_Group" ) );
    classPresets.Add( wxS( "BGA_Group" ) );
    classPresets.Add( wxS( "HV_Parts" ) );
    classPresets.Add( wxS( "HighSpeed_IC" ) );
    classPresets.Add( wxS( "RF_Section" ) );
    classPresets.Add( wxS( "Connectors" ) );

    m_targetClassCombo = new wxComboBox( m_browserCard, wxID_ANY, wxS( "Power_Group" ),
                                         wxDefaultPosition, wxSize( FromDIP( 138 ), FromDIP( 26 ) ),
                                         classPresets, wxCB_DROPDOWN );
    m_targetClassCombo->SetFont( smallF );
    m_targetClassCombo->SetSelection( 0, 0 );
    m_targetClassCombo->SetToolTip( _( "可选择常用元件类模板，或直接输入自定义分组名称" ) );
    actRow->Add( m_targetClassCombo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    m_btnAddSelFps = new wxButton( m_browserCard, wxID_ANY, _( "+ 选中器件加入此类" ),
                                   wxDefaultPosition, wxDefaultSize );
    m_btnAddSelFps->SetName( wxS( "LixteenPrimaryBtn" ) );
    m_btnAddSelFps->SetFont( smallF );
    SizeActionButton( this, m_btnAddSelFps, 26, 28 );
    actRow->Add( m_btnAddSelFps, 0, wxALIGN_CENTER_VERTICAL );
    rightV->Add( actRow, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    m_fpBrowserGrid = new wxGrid( m_browserCard, wxID_ANY, wxDefaultPosition,
                                  wxSize( -1, FromDIP( 180 ) ) );
    m_fpBrowserGrid->CreateGrid( 0, 5 );
    m_fpBrowserGrid->SetRowLabelSize( 0 );
    m_fpBrowserGrid->SetColLabelSize( FromDIP( 26 ) );
    m_fpBrowserGrid->SetDefaultRowSize( FromDIP( 24 ), true );
    m_fpBrowserGrid->SetMargins( 0, 0 );
    m_fpBrowserGrid->EnableEditing( false );
    m_fpBrowserGrid->EnableDragRowSize( false );
    m_fpBrowserGrid->SetSelectionMode( wxGrid::wxGridSelectRows );
    m_fpBrowserGrid->SetFont( smallF );
    m_fpBrowserGrid->SetLabelFont( smallF );

    m_fpBrowserGrid->SetColLabelValue( 0, _( "位号" ) );
    m_fpBrowserGrid->SetColLabelValue( 1, _( "数值" ) );
    m_fpBrowserGrid->SetColLabelValue( 2, _( "封装" ) );
    m_fpBrowserGrid->SetColLabelValue( 3, _( "所属图纸" ) );
    m_fpBrowserGrid->SetColLabelValue( 4, _( "焊盘数" ) );

    m_fpBrowserGrid->SetColSize( 0, FromDIP( 72 ) );
    m_fpBrowserGrid->SetColSize( 1, FromDIP( 128 ) );
    m_fpBrowserGrid->SetColSize( 2, FromDIP( 210 ) );
    m_fpBrowserGrid->SetColSize( 3, FromDIP( 200 ) );
    m_fpBrowserGrid->SetColSize( 4, FromDIP( 62 ) );

    rightV->Add( m_fpBrowserGrid, 1, wxEXPAND );
    bodyH->Add( rightV, 1, wxEXPAND );

    cardV->Add( bodyH, 1, wxEXPAND | wxALL, FromDIP( 8 ) );
    m_browserCard->SetSizer( cardV );

    rootSizer->Add( m_browserCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    auto onSheetRowActivated = [this, alive = m_alive]( int aRow )
    {
        if( !alive || !alive->load() || m_updatingSheetsSel || !m_sheetsGrid )
            return;
        if( aRow < 0 || aRow >= static_cast<int>( m_visibleSheetKeys.size() ) )
            return;

        const wxString nextKey = m_visibleSheetKeys[static_cast<size_t>( aRow )];
        const bool     changed = ( nextKey != m_selectedSheetKey );

        m_updatingSheetsSel = true;
        m_sheetsGrid->SelectRow( aRow, false );
        m_selectedSheetKey = nextKey;
        if( m_btnAddSheetCls )
        {
            const bool isUnassignedRoot =
                    ( m_selectedSheetKey == _( "顶层/未归属图纸" ) || m_selectedSheetKey == wxS( "/" ) );
            const bool hasSpecific = !m_selectedSheetKey.IsEmpty() && !isUnassignedRoot;
            m_btnAddSheetCls->Enable( hasSpecific );
            if( isUnassignedRoot )
                m_btnAddSheetCls->SetToolTip( _( "顶层未命名图纸建议直接勾选右侧器件创建元件类" ) );
            else
                m_btnAddSheetCls->SetToolTip( hasSpecific
                                                      ? _( "按当前选中图纸快速创建一条元件类规则" )
                                                      : _( "请先在上方图纸清单中选中一张具体图纸" ) );
        }
        if( changed && !m_selectedSheetKey.IsEmpty()
            && m_selectedSheetKey != _( "顶层/未归属图纸" ) && m_selectedSheetKey != wxS( "/" )
            && m_targetClassCombo )
        {
            const wxString suggested = SanitizeSuggestedClassName( m_selectedSheetKey );
            if( !suggested.IsEmpty() )
            {
                m_targetClassCombo->SetValue( suggested );
                m_targetClassCombo->SetSelection( 0, 0 );
            }
        }
        m_updatingSheetsSel = false;

        if( changed )
            refreshComponentsBrowserGrid();
    };

    m_sheetsGrid->Bind( wxEVT_GRID_SELECT_CELL, [onSheetRowActivated]( wxGridEvent& aEvt )
    {
        onSheetRowActivated( aEvt.GetRow() );
        aEvt.Skip();
    } );
    m_sheetsGrid->Bind( wxEVT_GRID_CELL_LEFT_CLICK, [onSheetRowActivated]( wxGridEvent& aEvt )
    {
        onSheetRowActivated( aEvt.GetRow() );
        aEvt.Skip();
    } );
    m_sheetsGrid->Bind( wxEVT_SIZE, [this, alive = m_alive]( wxSizeEvent& aEvt )
    {
        aEvt.Skip();
        if( alive && alive->load() && !m_adjustingGridCols )
            CallAfter( [this, alive]() { if( alive->load() && !IsBeingDeleted() ) adjustSheetsGridColumns(); } );
    } );
    m_fpBrowserGrid->Bind( wxEVT_SIZE, [this, alive = m_alive]( wxSizeEvent& aEvt )
    {
        aEvt.Skip();
        if( alive && alive->load() && !m_adjustingGridCols )
            CallAfter( [this, alive]() { if( alive->load() && !IsBeingDeleted() ) adjustBrowserGridColumns(); } );
    } );

    m_sheetSearchCtrl->Bind( wxEVT_TEXT, [this, alive = m_alive]( wxCommandEvent& )
    {
        if( alive && alive->load() )
            refreshSheetsGrid();
    } );
    m_fpSearchCtrl->Bind( wxEVT_TEXT, [this, alive = m_alive]( wxCommandEvent& )
    {
        if( alive && alive->load() )
            refreshComponentsBrowserGrid();
    } );
    m_btnAddSheetCls->Bind( wxEVT_BUTTON, [this, alive = m_alive]( wxCommandEvent& )
    {
        if( alive && alive->load() )
            createClassFromSelectedSheet();
    } );
    m_btnAddSelFps->Bind( wxEVT_BUTTON, [this, alive = m_alive]( wxCommandEvent& )
    {
        if( alive && alive->load() )
            createClassFromSelectedComponents();
    } );

    refreshSheetsGrid();
    refreshComponentsBrowserGrid();
}


void PANEL_ASSIGN_COMPONENT_CLASSES::adjustSheetsGridColumns()
{
    if( !m_sheetsGrid )
        return;

    const int clientW = m_sheetsGrid->GetClientSize().GetWidth();
    if( clientW < FromDIP( 100 ) )
        return;

    int vScrollW = wxSystemSettings::GetMetric( wxSYS_VSCROLL_X, this );
    if( vScrollW <= 0 )
        vScrollW = FromDIP( 18 );

    const int gridH    = m_sheetsGrid->GetGridWindow() ? m_sheetsGrid->GetGridWindow()->GetClientSize().GetHeight() : 0;
    const int totalH   = m_sheetsGrid->GetNumberRows() * m_sheetsGrid->GetDefaultRowSize();
    const int reserveW = ( totalH > gridH && gridH > 0 ) ? ( vScrollW + 2 ) : 2;
    const int availW   = std::max( FromDIP( 140 ), clientW - reserveW );

    const int wCnt  = std::max( FromDIP( 54 ), std::min( FromDIP( 68 ), availW * 24 / 100 ) );
    const int wName = std::max( FromDIP( 90 ), availW - wCnt );

    if( m_sheetsGrid->GetColSize( 0 ) != wName || m_sheetsGrid->GetColSize( 1 ) != wCnt )
    {
        m_adjustingGridCols = true;
        m_sheetsGrid->BeginBatch();
        m_sheetsGrid->SetColSize( 0, wName );
        m_sheetsGrid->SetColSize( 1, wCnt );
        m_sheetsGrid->EndBatch();
        m_sheetsGrid->ForceRefresh();
        m_adjustingGridCols = false;
    }
}


void PANEL_ASSIGN_COMPONENT_CLASSES::adjustBrowserGridColumns()
{
    if( !m_fpBrowserGrid )
        return;

    const int clientW = m_fpBrowserGrid->GetClientSize().GetWidth();
    if( clientW < FromDIP( 240 ) )
        return;

    int vScrollW = wxSystemSettings::GetMetric( wxSYS_VSCROLL_X, this );
    if( vScrollW <= 0 )
        vScrollW = FromDIP( 18 );

    const int gridH    = m_fpBrowserGrid->GetGridWindow() ? m_fpBrowserGrid->GetGridWindow()->GetClientSize().GetHeight() : 0;
    const int totalH   = m_fpBrowserGrid->GetNumberRows() * m_fpBrowserGrid->GetDefaultRowSize();
    const int reserveW = ( totalH > gridH && gridH > 0 ) ? ( vScrollW + 2 ) : 2;
    const int availW   = std::max( FromDIP( 260 ), clientW - reserveW );

    const int wRef  = std::max( FromDIP( 54 ), availW * 11 / 100 );
    const int wVal  = std::max( FromDIP( 72 ), availW * 18 / 100 );
    const int wFp   = std::max( FromDIP( 100 ), availW * 31 / 100 );
    const int wPads = std::max( FromDIP( 48 ), std::min( FromDIP( 72 ), availW * 9 / 100 ) );
    const int wSh   = std::max( FromDIP( 72 ), availW - wRef - wVal - wFp - wPads );

    if( m_fpBrowserGrid->GetColSize( 0 ) != wRef
        || m_fpBrowserGrid->GetColSize( 1 ) != wVal
        || m_fpBrowserGrid->GetColSize( 2 ) != wFp
        || m_fpBrowserGrid->GetColSize( 3 ) != wSh
        || m_fpBrowserGrid->GetColSize( 4 ) != wPads )
    {
        m_adjustingGridCols = true;
        m_fpBrowserGrid->BeginBatch();
        m_fpBrowserGrid->SetColSize( 0, wRef );
        m_fpBrowserGrid->SetColSize( 1, wVal );
        m_fpBrowserGrid->SetColSize( 2, wFp );
        m_fpBrowserGrid->SetColSize( 3, wSh );
        m_fpBrowserGrid->SetColSize( 4, wPads );
        m_fpBrowserGrid->EndBatch();
        m_fpBrowserGrid->ForceRefresh();
        m_adjustingGridCols = false;
    }
}


void PANEL_ASSIGN_COMPONENT_CLASSES::refreshSheetsGrid()
{
    if( !m_sheetsGrid )
        return;

    const LIXTEEN_UI_PALETTE& pal    = LixteenGetActiveUiPalette();
    const wxColour            altBg  = BlendColours( pal.cardBg, pal.chromeBg, pal.dark ? 0.36 : 0.42 );
    const wxString            shQry  = m_sheetSearchCtrl
                                               ? m_sheetSearchCtrl->GetValue().Trim( true ).Trim( false ).Lower()
                                               : wxString();

    m_visibleSheetKeys.clear();
    m_sheetsGrid->BeginBatch();
    if( m_sheetsGrid->GetNumberRows() > 0 )
        m_sheetsGrid->DeleteRows( 0, m_sheetsGrid->GetNumberRows() );

    auto appendSheetRow = [&]( const wxString& aKey, const wxString& aLabel, int aCount )
    {
        const int r = m_sheetsGrid->GetNumberRows();
        m_sheetsGrid->AppendRows( 1 );
        m_sheetsGrid->SetCellValue( r, 0, aLabel );
        m_sheetsGrid->SetCellValue( r, 1, wxString::Format( wxS( "%d" ), aCount ) );
        m_sheetsGrid->SetCellAlignment( r, 0, wxALIGN_LEFT, wxALIGN_CENTRE );
        m_sheetsGrid->SetCellAlignment( r, 1, wxALIGN_CENTRE, wxALIGN_CENTRE );
        const wxColour rowBg = ( r % 2 == 1 ) ? altBg : pal.cardBg;
        m_sheetsGrid->SetCellBackgroundColour( r, 0, rowBg );
        m_sheetsGrid->SetCellBackgroundColour( r, 1, rowBg );
        m_sheetsGrid->SetCellTextColour( r, 0, pal.textPrimary );
        m_sheetsGrid->SetCellTextColour( r, 1, pal.textSecondary );
        m_visibleSheetKeys.push_back( aKey );
    };

    appendSheetRow( wxEmptyString, _( "全部图纸" ), static_cast<int>( m_allFpRows.size() ) );
    for( const auto& [shName, cnt] : m_allSheetCounts )
    {
        const wxString dispName = FormatSheetDisplayName( shName );
        if( !shQry.IsEmpty() && !shName.Lower().Contains( shQry ) && !dispName.Lower().Contains( shQry ) )
            continue;
        appendSheetRow( shName, dispName, cnt );
    }

    int targetRow = 0;
    for( size_t i = 0; i < m_visibleSheetKeys.size(); ++i )
    {
        if( m_visibleSheetKeys[i] == m_selectedSheetKey )
        {
            targetRow = static_cast<int>( i );
            break;
        }
    }

    const wxString prevSelectedKey = m_selectedSheetKey;
    m_updatingSheetsSel            = true;
    if( m_sheetsGrid->GetNumberRows() > 0 )
    {
        m_sheetsGrid->SetGridCursor( targetRow, 0 );
        m_sheetsGrid->SelectRow( targetRow, false );
        m_selectedSheetKey = m_visibleSheetKeys[static_cast<size_t>( targetRow )];
    }
    if( m_btnAddSheetCls )
    {
        const bool isUnassignedRoot =
                ( m_selectedSheetKey == _( "顶层/未归属图纸" ) || m_selectedSheetKey == wxS( "/" ) );
        const bool hasSpecific = !m_selectedSheetKey.IsEmpty() && !isUnassignedRoot;
        m_btnAddSheetCls->Enable( hasSpecific );
        if( isUnassignedRoot )
            m_btnAddSheetCls->SetToolTip( _( "顶层未命名图纸建议直接勾选右侧器件创建元件类" ) );
        else
            m_btnAddSheetCls->SetToolTip( hasSpecific
                                                  ? _( "按当前选中图纸快速创建一条元件类规则" )
                                                  : _( "请先在上方图纸清单中选中一张具体图纸" ) );
    }
    m_updatingSheetsSel = false;

    m_sheetsGrid->EndBatch();
    adjustSheetsGridColumns();
    m_sheetsGrid->ForceRefresh();

    if( m_selectedSheetKey != prevSelectedKey )
        refreshComponentsBrowserGrid();
}


void PANEL_ASSIGN_COMPONENT_CLASSES::refreshComponentsBrowserGrid()
{
    if( !m_fpBrowserGrid )
        return;

    const LIXTEEN_UI_PALETTE& pal   = LixteenGetActiveUiPalette();
    const wxColour            altBg = BlendColours( pal.cardBg, pal.chromeBg, pal.dark ? 0.36 : 0.42 );

    const wxString sheetFilter = m_selectedSheetKey;
    const wxString query       = m_fpSearchCtrl
                                         ? m_fpSearchCtrl->GetValue().Trim( true ).Trim( false ).Lower()
                                         : wxString();

    std::vector<const BrowserFpRow*> matched;
    matched.reserve( m_allFpRows.size() );
    for( const auto& fp : m_allFpRows )
    {
        if( !sheetFilter.IsEmpty() && fp.sheet != sheetFilter )
            continue;

        if( !query.IsEmpty() )
        {
            const wxString dispSheet = FormatSheetDisplayName( fp.sheet );
            if( !fp.ref.Lower().Contains( query )
                && !fp.value.Lower().Contains( query )
                && !fp.footprint.Lower().Contains( query )
                && !fp.sheet.Lower().Contains( query )
                && !dispSheet.Lower().Contains( query ) )
                continue;
        }
        matched.push_back( &fp );
    }

    m_fpBrowserGrid->BeginBatch();
    if( m_fpBrowserGrid->GetNumberRows() > 0 )
        m_fpBrowserGrid->DeleteRows( 0, m_fpBrowserGrid->GetNumberRows() );

    const int shown = static_cast<int>( matched.size() );
    if( shown > 0 )
        m_fpBrowserGrid->AppendRows( shown );

    for( int r = 0; r < shown; ++r )
    {
        const BrowserFpRow& fp    = *matched[static_cast<size_t>( r )];
        const wxColour      rowBg = ( r % 2 == 1 ) ? altBg : pal.cardBg;
        m_fpBrowserGrid->SetCellValue( r, 0, fp.ref );
        m_fpBrowserGrid->SetCellValue( r, 1, fp.value );
        m_fpBrowserGrid->SetCellValue( r, 2, fp.footprint );
        m_fpBrowserGrid->SetCellValue( r, 3, FormatSheetDisplayName( fp.sheet ) );
        m_fpBrowserGrid->SetCellValue( r, 4, wxString::Format( wxS( "%d" ), fp.padCount ) );

        for( int c = 0; c < 5; ++c )
        {
            m_fpBrowserGrid->SetCellBackgroundColour( r, c, rowBg );
            m_fpBrowserGrid->SetCellTextColour( r, c, ( c == 4 ) ? pal.textSecondary : pal.textPrimary );
            m_fpBrowserGrid->SetCellAlignment( r, c, ( c == 4 ) ? wxALIGN_CENTRE : wxALIGN_LEFT,
                                               wxALIGN_CENTRE );
        }
    }

    m_fpBrowserGrid->EndBatch();
    adjustBrowserGridColumns();
    m_fpBrowserGrid->ForceRefresh();
    if( m_browserCountLbl )
        m_browserCountLbl->SetLabel( wxString::Format( _( "显示 %d / 共 %zu 个器件 · %zu 张图纸" ),
                                                       shown, m_allFpRows.size(),
                                                       std::max( m_sheetNames.size(), m_allSheetCounts.size() ) ) );
}


void PANEL_ASSIGN_COMPONENT_CLASSES::createClassFromSelectedSheet()
{
    if( m_selectedSheetKey.IsEmpty() || m_selectedSheetKey == _( "顶层/未归属图纸" )
        || m_selectedSheetKey == wxS( "/" ) )
        return;

    const wxString sheet = m_selectedSheetKey;
    wxString       clsName = m_targetClassCombo ? m_targetClassCombo->GetValue().Trim( true ).Trim( false )
                                                : wxString();
    if( clsName.IsEmpty() )
        clsName = SanitizeSuggestedClassName( sheet );
    if( clsName.IsEmpty() )
        clsName = wxS( "Sheet_Group" );

    PANEL_COMPONENT_CLASS_ASSIGNMENT* asg = addAssignment();
    asg->SetComponentClass( clsName );
    CONDITION_DATA* cond = asg->AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::SHEET_NAME );
    if( cond )
        cond->SetPrimaryField( sheet );
    scrollToAssignment( asg );
}


void PANEL_ASSIGN_COMPONENT_CLASSES::createClassFromSelectedComponents()
{
    if( !m_fpBrowserGrid )
        return;

    std::vector<wxString> pickedRefs;
    std::set<int>         pickedRows;

    const wxArrayInt selRows = m_fpBrowserGrid->GetSelectedRows();
    for( size_t i = 0; i < selRows.GetCount(); ++i )
        pickedRows.insert( selRows[i] );

    const wxGridCellCoordsArray blockTL = m_fpBrowserGrid->GetSelectionBlockTopLeft();
    const wxGridCellCoordsArray blockBR = m_fpBrowserGrid->GetSelectionBlockBottomRight();
    const size_t                blocks  = std::min( blockTL.GetCount(), blockBR.GetCount() );
    for( size_t b = 0; b < blocks; ++b )
    {
        for( int r = blockTL[b].GetRow(); r <= blockBR[b].GetRow(); ++r )
            pickedRows.insert( r );
    }

    if( pickedRows.empty() )
    {
        const int curRow = m_fpBrowserGrid->GetGridCursorRow();
        if( curRow >= 0 && curRow < m_fpBrowserGrid->GetNumberRows() )
            pickedRows.insert( curRow );
    }

    for( int r : pickedRows )
    {
        if( r >= 0 && r < m_fpBrowserGrid->GetNumberRows() )
            pickedRefs.push_back( m_fpBrowserGrid->GetCellValue( r, 0 ) );
    }

    if( pickedRefs.empty() )
        return;

    wxString joined;
    for( size_t i = 0; i < pickedRefs.size(); ++i )
    {
        if( i > 0 )
            joined += wxS( "," );
        joined += pickedRefs[i];
    }

    wxString clsName = m_targetClassCombo ? m_targetClassCombo->GetValue().Trim( true ).Trim( false )
                                          : wxString();
    if( clsName.IsEmpty() )
        clsName = wxS( "Custom_Group" );

    PANEL_COMPONENT_CLASS_ASSIGNMENT* asg = addAssignment();
    asg->SetComponentClass( clsName );
    CONDITION_DATA* cond = asg->AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::REFERENCE );
    if( cond )
        cond->SetPrimaryField( joined );
    scrollToAssignment( asg );
}


void PANEL_ASSIGN_COMPONENT_CLASSES::ApplyThemeColors( bool /*aDark*/ )
{
    const LIXTEEN_UI_PALETTE& pal   = LixteenGetActiveUiPalette();
    const wxColour            altBg = BlendColours( pal.cardBg, pal.chromeBg, pal.dark ? 0.36 : 0.42 );

    SetBackgroundColour( pal.chromeBg );
    LixteenApplyRecursiveDialogTheme( this, false );

    if( m_btnAddSelFps )
    {
        m_btnAddSelFps->SetBackgroundColour( pal.accentBlue );
        m_btnAddSelFps->SetForegroundColour( *wxWHITE );
    }

    if( m_assignmentsScrollWindow )
        m_assignmentsScrollWindow->SetBackgroundColour( pal.cardBg );

    for( PANEL_COMPONENT_CLASS_ASSIGNMENT* asg : m_assignments )
        styleAssignmentCard( asg );

    // Retint existing grid cells in place (avoid O(N) delete/append rebuilds on every theme sync)
    auto retintGrid = [&]( wxGrid* aGrid, int aCols, int aMutedCol )
    {
        if( !aGrid )
            return;
        const int rows = aGrid->GetNumberRows();
        aGrid->BeginBatch();
        for( int r = 0; r < rows; ++r )
        {
            const wxColour rowBg = ( r % 2 == 1 ) ? altBg : pal.cardBg;
            for( int c = 0; c < aCols; ++c )
            {
                aGrid->SetCellBackgroundColour( r, c, rowBg );
                aGrid->SetCellTextColour( r, c, ( c == aMutedCol ) ? pal.textSecondary : pal.textPrimary );
            }
        }
        aGrid->EndBatch();
        aGrid->ForceRefresh();
    };
    retintGrid( m_sheetsGrid, 2, 1 );
    retintGrid( m_fpBrowserGrid, 5, 4 );

    if( m_diagramPanel )
        m_diagramPanel->Refresh( false );
    if( m_emptyStatePanel )
        m_emptyStatePanel->Refresh( false );

    if( m_targetClassCombo )
        m_targetClassCombo->SetSelection( 0, 0 );

    adjustSheetsGridColumns();
    adjustBrowserGridColumns();
    Refresh( false );
}


bool PANEL_ASSIGN_COMPONENT_CLASSES::CreateSampleAssignmentForAutotest()
{
    const size_t prevCount = m_assignments.size();
    if( m_fpBrowserGrid && m_fpBrowserGrid->GetNumberRows() > 0 )
    {
        if( m_targetClassCombo )
        {
            m_targetClassCombo->SetValue( wxS( "Power_Group" ) );
            m_targetClassCombo->SetSelection( 0, 0 );
        }
        m_fpBrowserGrid->ClearSelection();
        m_fpBrowserGrid->SelectRow( 0, false );
        if( m_fpBrowserGrid->GetNumberRows() > 1 )
            m_fpBrowserGrid->SelectRow( 1, true );
        createClassFromSelectedComponents();
        return m_assignments.size() > prevCount;
    }

    PANEL_COMPONENT_CLASS_ASSIGNMENT* asg = addAssignment();
    if( !asg )
        return false;
    asg->SetComponentClass( wxS( "Power_Group" ) );
    if( CONDITION_DATA* cond = asg->AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::REFERENCE ) )
        cond->SetPrimaryField( wxS( "U1,C1" ) );
    return m_assignments.size() > prevCount;
}


void PANEL_ASSIGN_COMPONENT_CLASSES::ImportSettingsFrom(
        const std::shared_ptr<COMPONENT_CLASS_SETTINGS>& aOtherSettings )
{
    std::shared_ptr<COMPONENT_CLASS_SETTINGS> savedSettings = m_componentClassSettings;

    m_componentClassSettings = aOtherSettings;
    TransferDataToWindow();

    m_componentClassSettings = std::move( savedSettings );
}


/**************************************************************************************************
 *
 * CONDITION_DATA implementation
 * Provides a common interface for all condition panel types
 *
 *************************************************************************************************/

wxString CONDITION_DATA::GetPrimaryField() const
{
    wxString data = m_primaryCtrl->GetValue();
    data.Trim( true );
    data.Trim( false );

    if( m_conditionType != COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::CUSTOM )
    {
        data.Replace( wxT( "\"" ), wxT( "" ) );
        data.Replace( wxT( "'" ), wxT( "" ) );
    }

    return data;
}


void CONDITION_DATA::SetPrimaryField( const wxString& aVal )
{
    m_primaryCtrl->SetValue( aVal );
}


wxString CONDITION_DATA::GetSecondaryField() const
{
    if( !m_secondaryCtrl )
        return wxEmptyString;

    wxString data = m_secondaryCtrl->GetValue();
    data.Trim( true );
    data.Trim( false );

    if( m_conditionType != COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::CUSTOM )
    {
        data.Replace( wxT( "\"" ), wxT( "" ) );
        data.Replace( wxT( "'" ), wxT( "" ) );
    }

    return data;
}


void CONDITION_DATA::SetSecondaryField( const wxString& aVal )
{
    if( m_secondaryCtrl )
        m_secondaryCtrl->SetValue( aVal );
};

/**************************************************************************************************
 *
 * PANEL_COMPONENT_CLASS_ASSIGNMENT implementation
 * This is the dynamically-added panel for each component class assignment rule set
 *
 *************************************************************************************************/

PANEL_COMPONENT_CLASS_ASSIGNMENT::PANEL_COMPONENT_CLASS_ASSIGNMENT( wxWindow* aParent,
                                                                    PANEL_ASSIGN_COMPONENT_CLASSES* aPanelParent,
                                                                    DIALOG_SHIM* aDlg ) :
        PANEL_COMPONENT_CLASS_ASSIGNMENT_BASE( aParent ),
        m_parentPanel( aPanelParent ),
        m_matchesList( static_cast<wxStaticBoxSizer*>( GetSizer() ) ),
        m_dlg( aDlg )
{
    m_buttonAddCondition->SetBitmap( KiBitmapBundle( BITMAPS::small_plus ) );
    m_buttonAddCondition->SetToolTip( _( "添加匹配条件（位号 / 封装 / 图纸 / 正反面 / 字段）" ) );
    m_buttonDeleteAssignment->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );
    m_buttonHighlightItems->SetBitmap( KiBitmapBundle( BITMAPS::net_highlight ) );

    Connect( wxEVT_MENU, wxCommandEventHandler( PANEL_COMPONENT_CLASS_ASSIGNMENT::onMenu ), nullptr, this );
}


PANEL_COMPONENT_CLASS_ASSIGNMENT::~PANEL_COMPONENT_CLASS_ASSIGNMENT()
{
    Disconnect( wxEVT_MENU, wxCommandEventHandler( PANEL_COMPONENT_CLASS_ASSIGNMENT::onMenu ), nullptr, this );
}


COMPONENT_CLASS_ASSIGNMENT_DATA PANEL_COMPONENT_CLASS_ASSIGNMENT::GenerateAssignmentData() const
{
    COMPONENT_CLASS_ASSIGNMENT_DATA assignmentData;
    assignmentData.SetComponentClass( GetComponentClass() );
    assignmentData.SetConditionsOperation( GetConditionsOperator() );

    for( const auto& condition : GetConditions() )
    {
        assignmentData.AddCondition( condition->GetConditionType(), condition->GetPrimaryField(),
                                     condition->GetSecondaryField() );
    }

    return assignmentData;
}


void PANEL_COMPONENT_CLASS_ASSIGNMENT::OnAddConditionClick( wxCommandEvent& event )
{
    wxMenu menu;
    menu.Append( ID_REFERENCE, _( "Add Reference Condition" ) );
    menu.Append( ID_FOOTPRINT, _( "Add Footprint Condition" ) );
    menu.Append( ID_SIDE, _( "Add Side Condition" ) );
    menu.Append( ID_ROTATION, _( "Add Rotation Condition" ) );
    menu.Append( ID_FOOTPRINT_FIELD, _( "Add Footprint Field Value Condition" ) );
    menu.Append( ID_SHEET_NAME, _( "Add Sheet Condition" ) );
    menu.Append( ID_CUSTOM, _( "Add Custom Expression Condition" ) );
    PopupMenu( &menu );
}


void PANEL_COMPONENT_CLASS_ASSIGNMENT::OnDeleteAssignmentClick( wxCommandEvent& event )
{
    m_parentPanel->RemoveAssignment( this );
}


void PANEL_COMPONENT_CLASS_ASSIGNMENT::SetComponentClass( const wxString& aComponentClass ) const
{
    m_componentClass->SetValue( aComponentClass );
}


const wxString PANEL_COMPONENT_CLASS_ASSIGNMENT::GetComponentClass() const
{
    return m_componentClass->GetValue();
}


void PANEL_COMPONENT_CLASS_ASSIGNMENT::onMenu( wxCommandEvent& aEvent )
{
    switch( aEvent.GetId() )
    {
    case ID_REFERENCE:
        AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::REFERENCE );
        break;
    case ID_FOOTPRINT:
        AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::FOOTPRINT );
        break;
    case ID_SIDE:
        AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::SIDE );
        break;
    case ID_ROTATION:
        AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::ROTATION );
        break;
    case ID_FOOTPRINT_FIELD:
        AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::FOOTPRINT_FIELD );
        break;
    case ID_CUSTOM:
        AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::CUSTOM );
        break;
    case ID_SHEET_NAME:
        AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::SHEET_NAME );
        break;

    default:
        wxFAIL_MSG( wxT( "Unknown ID in context menu event" ) );
    }
}


CONDITION_DATA* PANEL_COMPONENT_CLASS_ASSIGNMENT::AddCondition(
        const COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE aCondition )
{
    wxPanel* panelToAdd = nullptr;

    switch( aCondition )
    {
    case COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::REFERENCE:
    {
        PANEL_COMPONENT_CLASS_CONDITION_REFERENCE* refsPanel = new PANEL_COMPONENT_CLASS_CONDITION_REFERENCE( this );
        refsPanel->SetSelectionRefs( m_parentPanel->GetSelectionRefs() );
        panelToAdd = refsPanel;
        break;
    }
    case COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::FOOTPRINT:
    {
        panelToAdd = new PANEL_COMPONENT_CLASS_CONDITION_FOOTPRINT( this, m_dlg );
        break;
    }
    case COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::SIDE:
    {
        panelToAdd = new PANEL_COMPONENT_CLASS_CONDITION_SIDE( this );
        break;
    }
    case COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::ROTATION:
    {
        panelToAdd = new PANEL_COMPONENT_CLASS_CONDITION_ROTATION( this );
        break;
    }
    case COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::FOOTPRINT_FIELD:
    {
        PANEL_COMPONENT_CLASS_CONDITION_FIELD* fieldPanel = new PANEL_COMPONENT_CLASS_CONDITION_FIELD( this );
        fieldPanel->SetFieldsList( m_parentPanel->GetFieldNames() );
        panelToAdd = fieldPanel;
        break;
    }
    case COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::CUSTOM:
    {
        panelToAdd = new PANEL_COMPONENT_CLASS_CONDITION_CUSTOM( this );
        break;
    }
    case COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::SHEET_NAME:
    {
        PANEL_COMPONENT_CLASS_CONDITION_SHEET* sheetPanel = new PANEL_COMPONENT_CLASS_CONDITION_SHEET( this );
        sheetPanel->SetSheetsList( m_parentPanel->GetSheetNames() );
        panelToAdd = sheetPanel;
        break;
    }
    }

    if( !panelToAdd )
        return nullptr;

    const size_t numItems = m_matchesList->GetItemCount();
    m_matchesList->Insert( numItems > 0 ? numItems - 1 : 0, panelToAdd, 0, wxEXPAND | wxALL, 5 );
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        StripNativeRaisedBorder( panelToAdd );
        LixteenApplyRecursiveDialogTheme( panelToAdd, false );
        panelToAdd->SetBackgroundColour( pal.cardBg );
        RetintChildLabelsToSurface( panelToAdd, pal.cardBg );
    }
    Layout();
    if( GetParent() )
        GetParent()->Layout();
    if( m_parentPanel )
        m_parentPanel->RefreshAssignmentsScrollRange();

    CONDITION_DATA* conditionIface = dynamic_cast<CONDITION_DATA*>( panelToAdd );
    if( conditionIface )
        m_matches.push_back( conditionIface );

    return conditionIface;
}


void PANEL_COMPONENT_CLASS_ASSIGNMENT::RemoveCondition( wxPanel* aMatch )
{
    if( !aMatch )
        return;
    if( CONDITION_DATA* matchData = dynamic_cast<CONDITION_DATA*>( aMatch ) )
    {
        auto it = std::ranges::find( m_matches, matchData );
        if( it != m_matches.end() )
            m_matches.erase( it );
    }

    m_matchesList->Detach( aMatch );
    aMatch->Destroy();
    Layout();
    if( m_parentPanel )
        m_parentPanel->RefreshAssignmentsScrollRange();
}


void PANEL_COMPONENT_CLASS_ASSIGNMENT::SetConditionsOperator(
        const COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITIONS_OPERATOR aCondition ) const
{
    if( aCondition == COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITIONS_OPERATOR::ALL )
    {
        m_radioAll->SetValue( true );
        m_radioAny->SetValue( false );
    }
    else
    {
        m_radioAll->SetValue( false );
        m_radioAny->SetValue( true );
    }
}


COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITIONS_OPERATOR
PANEL_COMPONENT_CLASS_ASSIGNMENT::GetConditionsOperator() const
{
    if( m_radioAll->GetValue() == true )
        return COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITIONS_OPERATOR::ALL;

    return COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITIONS_OPERATOR::ANY;
}


void PANEL_COMPONENT_CLASS_ASSIGNMENT::OnHighlightItemsClick( wxCommandEvent& event )
{
    PCB_EDIT_FRAME*     frame = m_parentPanel->GetFrame();
    BOARD*              board = dynamic_cast<BOARD*>( frame->GetModel() );
    PCB_SELECTION_TOOL* selTool = frame->GetToolManager()->GetTool<PCB_SELECTION_TOOL>();

    const COMPONENT_CLASS_ASSIGNMENT_DATA                  assignment = GenerateAssignmentData();
    const std::shared_ptr<COMPONENT_CLASS_ASSIGNMENT_RULE> rule =
            board->GetComponentClassManager().CompileAssignmentRule( assignment );

    if( !rule )
        return;

    for( FOOTPRINT* fp : board->Footprints() )
    {
        if( rule->Matches( fp ) )
            selTool->BrightenItem( fp );
        else
            selTool->UnbrightenItem( fp );
    }

    frame->GetCanvas()->Refresh();
}


/**************************************************************************************************
 *
 * PANEL_COMPONENT_CLASS_CONDITION_* implementations
 * These are the dynamically-added panels for each condition / match type
 *
 *************************************************************************************************/

PANEL_COMPONENT_CLASS_CONDITION_REFERENCE::PANEL_COMPONENT_CLASS_CONDITION_REFERENCE( wxWindow* aParent ) :
        PANEL_COMPONENT_CLASS_CONDITION_REFERENCE_BASE( aParent ),
        CONDITION_DATA( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::REFERENCE, m_refs ),
        m_panelParent( static_cast<PANEL_COMPONENT_CLASS_ASSIGNMENT*>( aParent ) )
{
    m_title->SetMinSize( { GetTextExtent( _( "Footprint Field:" ) + wxS( "M" ) ).x, -1 } );

    m_buttonImportRefs->SetBitmap( KiBitmapBundle( BITMAPS::config ) );
    m_buttonDeleteMatch->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );

    Connect( wxEVT_MENU, wxCommandEventHandler( PANEL_COMPONENT_CLASS_CONDITION_REFERENCE::onMenu ), nullptr, this );
}


void PANEL_COMPONENT_CLASS_CONDITION_REFERENCE::OnDeleteConditionClick( wxCommandEvent& event )
{
    Disconnect( wxEVT_MENU, wxCommandEventHandler( PANEL_COMPONENT_CLASS_CONDITION_REFERENCE::onMenu ), nullptr,
                this );
    m_panelParent->RemoveCondition( this );
}


void PANEL_COMPONENT_CLASS_CONDITION_REFERENCE::OnImportRefsClick( wxCommandEvent& event )
{
    wxMenu menu;
    menu.Append( ID_IMPORT_REFS, _( "Import references from selection" ) );
    menu.Enable( ID_IMPORT_REFS, !m_selectionRefs.empty() );
    PopupMenu( &menu );
}


void PANEL_COMPONENT_CLASS_CONDITION_REFERENCE::onMenu( wxCommandEvent& aEvent )
{
    if( aEvent.GetId() != ID_IMPORT_REFS )
        wxFAIL_MSG( wxT( "Unknown ID in context menu event" ) );

    if( m_selectionRefs.empty() )
        return;

    wxString refs = m_selectionRefs[0];

    for( size_t i = 1; i < m_selectionRefs.size(); i++ )
    {
        refs += wxT( "," );
        refs += m_selectionRefs[i];
    }

    m_refs->SetValue( refs );
}


PANEL_COMPONENT_CLASS_CONDITION_FOOTPRINT::PANEL_COMPONENT_CLASS_CONDITION_FOOTPRINT( wxWindow* aParent,
                                                                                      DIALOG_SHIM* aDlg ) :
        PANEL_COMPONENT_CLASS_CONDITION_FOOTPRINT_BASE( aParent ),
        CONDITION_DATA( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::FOOTPRINT, m_footprint ),
        m_panelParent( static_cast<PANEL_COMPONENT_CLASS_ASSIGNMENT*>( aParent ) ),
        m_dlg( aDlg )
{
    m_title->SetMinSize( { GetTextExtent( _( "Footprint Field:" ) + wxS( "M" ) ).x, -1 } );

    m_buttonDeleteMatch->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );
    m_buttonShowLibrary->SetBitmap( KiBitmapBundle( BITMAPS::small_library ) );
}


void PANEL_COMPONENT_CLASS_CONDITION_FOOTPRINT::OnDeleteConditionClick( wxCommandEvent& event )
{
    m_panelParent->RemoveCondition( this );
}


void PANEL_COMPONENT_CLASS_CONDITION_FOOTPRINT::OnShowLibraryClick( wxCommandEvent& event )
{
    wxString fpId = m_footprint->GetValue();

    if( KIWAY_PLAYER* frame = m_dlg->Kiway().Player( FRAME_FOOTPRINT_CHOOSER, true, m_dlg ) )
    {
        if( frame->ShowModal( &fpId, this ) )
        {
            m_footprint->SetValue( fpId );
        }

        frame->Destroy();
    }
}


PANEL_COMPONENT_CLASS_CONDITION_SIDE::PANEL_COMPONENT_CLASS_CONDITION_SIDE( wxWindow* aParent ) :
        PANEL_COMPONENT_CLASS_CONDITION_SIDE_BASE( aParent ),
        CONDITION_DATA( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::SIDE, m_side ),
        m_panelParent( static_cast<PANEL_COMPONENT_CLASS_ASSIGNMENT*>( aParent ) )
{
    m_title->SetMinSize( { GetTextExtent( _( "Footprint Field:" ) + wxS( "M" ) ).x, -1 } );

    m_buttonDeleteMatch->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );
    m_side->Append( wxT( "Any" ) );
    m_side->Append( wxT( "Front" ) );
    m_side->Append( wxT( "Back" ) );
    m_side->SetValue( wxT( "Any" ) );
}


void PANEL_COMPONENT_CLASS_CONDITION_SIDE::OnDeleteConditionClick( wxCommandEvent& event )
{
    m_panelParent->RemoveCondition( this );
}


PANEL_COMPONENT_CLASS_CONDITION_ROTATION::PANEL_COMPONENT_CLASS_CONDITION_ROTATION( wxWindow* aParent ) :
        PANEL_COMPONENT_CLASS_CONDITION_ROTATION_BASE( aParent ),
        CONDITION_DATA( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::ROTATION, m_rotation ),
        m_panelParent( static_cast<PANEL_COMPONENT_CLASS_ASSIGNMENT*>( aParent ) )
{
    m_title->SetMinSize( { GetTextExtent( _( "Footprint Field:" ) + wxS( "M" ) ).x, -1 } );
    m_rotUnit->SetLabel( wxT( "°" ) );

    m_buttonDeleteMatch->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );
    m_rotation->Append( wxT( "Any" ) );
    m_rotation->Append( wxT( "0" ) );
    m_rotation->Append( wxT( "90" ) );
    m_rotation->Append( wxT( "180" ) );
    m_rotation->Append( wxT( "-90" ) );
    m_rotation->SetValue( wxT( "Any" ) );
}


void PANEL_COMPONENT_CLASS_CONDITION_ROTATION::OnDeleteConditionClick( wxCommandEvent& event )
{
    m_panelParent->RemoveCondition( this );
}


PANEL_COMPONENT_CLASS_CONDITION_FIELD::PANEL_COMPONENT_CLASS_CONDITION_FIELD( wxWindow* aParent ) :
        PANEL_COMPONENT_CLASS_CONDITION_FIELD_BASE( aParent ),
        CONDITION_DATA( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::FOOTPRINT_FIELD, m_fieldName, m_fieldValue ),
        m_panelParent( static_cast<PANEL_COMPONENT_CLASS_ASSIGNMENT*>( aParent ) )
{
    m_title->SetMinSize( { GetTextExtent( _( "Footprint Field:" ) + wxS( "M" ) ).x, -1 } );

    m_buttonDeleteMatch->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );
}


void PANEL_COMPONENT_CLASS_CONDITION_FIELD::OnDeleteConditionClick( wxCommandEvent& event )
{
    m_panelParent->RemoveCondition( this );
}


void PANEL_COMPONENT_CLASS_CONDITION_FIELD::SetFieldsList( const std::vector<wxString>& aFields )
{
    m_fieldName->Append( aFields );
}


PANEL_COMPONENT_CLASS_CONDITION_CUSTOM::PANEL_COMPONENT_CLASS_CONDITION_CUSTOM( wxWindow* aParent ) :
        PANEL_COMPONENT_CLASS_CONDITION_CUSTOM_BASE( aParent ),
        CONDITION_DATA( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::CUSTOM, m_customCondition ),
        m_panelParent( static_cast<PANEL_COMPONENT_CLASS_ASSIGNMENT*>( aParent ) )
{
    m_title->SetMinSize( { GetTextExtent( _( "Footprint Field:" ) + wxS( "M" ) ).x, -1 } );

    m_buttonDeleteMatch->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );
}


void PANEL_COMPONENT_CLASS_CONDITION_CUSTOM::OnDeleteConditionClick( wxCommandEvent& event )
{
    m_panelParent->RemoveCondition( this );
}


PANEL_COMPONENT_CLASS_CONDITION_SHEET::PANEL_COMPONENT_CLASS_CONDITION_SHEET( wxWindow* aParent ) :
        PANEL_COMPONENT_CLASS_CONDITION_SHEET_BASE( aParent ),
        CONDITION_DATA( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::SHEET_NAME, m_sheetName ),
        m_panelParent( static_cast<PANEL_COMPONENT_CLASS_ASSIGNMENT*>( aParent ) )
{
    m_title->SetMinSize( { GetTextExtent( _( "Footprint Field:" ) + wxS( "M" ) ).x, -1 } );

    m_buttonDeleteMatch->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );
}


void PANEL_COMPONENT_CLASS_CONDITION_SHEET::OnDeleteConditionClick( wxCommandEvent& event )
{
    m_panelParent->RemoveCondition( this );
}


void PANEL_COMPONENT_CLASS_CONDITION_SHEET::SetSheetsList( const std::vector<wxString>& aSheets )
{
    m_sheetName->Append( aSheets );
}
