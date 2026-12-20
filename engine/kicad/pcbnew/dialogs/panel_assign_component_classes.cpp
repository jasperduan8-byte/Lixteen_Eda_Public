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
#include <wx/grid.h>
#include <wx/listbox.h>
#include <wx/panel.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <map>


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
    const BOARD*       board = dynamic_cast<BOARD*>( m_frame->GetModel() );
    std::set<wxString> fieldsSet;
    std::set<wxString> sheetsSet;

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

    for( const EDA_ITEM* item : m_frame->GetCurrentSelection() )
    {
        if( item->Type() != PCB_FOOTPRINT_T )
            continue;

        const FOOTPRINT* fp = static_cast<const FOOTPRINT*>( item );
        wxString         ref = fp->GetReferenceAsString();
        refsSet.insert( ref );
    }

    std::vector<wxString> refs( refsSet.begin(), refsSet.end() );
    std::ranges::sort( refs,
                       []( const wxString& a, const wxString& b )
                       {
                           return a.Cmp( b ) < 0;
                       } );

    m_selectionRefs = std::move( refs );

    buildBoardSheetsAndComponentsBrowser();
}


PANEL_ASSIGN_COMPONENT_CLASSES::~PANEL_ASSIGN_COMPONENT_CLASSES()
{
    BOARD*              board = dynamic_cast<BOARD*>( m_frame->GetModel() );
    PCB_SELECTION_TOOL* selTool = m_frame->GetToolManager()->GetTool<PCB_SELECTION_TOOL>();

    for( FOOTPRINT* fp : board->Footprints() )
        selTool->UnbrightenItem( fp );

    m_frame->GetCanvas()->Refresh();
}


bool PANEL_ASSIGN_COMPONENT_CLASSES::TransferDataToWindow()
{
    // Load sheet-level settings
    m_assignSheetClasses->SetValue( m_componentClassSettings->GetEnableSheetComponentClasses() );

    // Load dynamic component class assignments
    for( const auto& assignmentData : m_componentClassSettings->GetComponentClassAssignments() )
    {
        PANEL_COMPONENT_CLASS_ASSIGNMENT* assignment = addAssignment();
        assignment->SetComponentClass( assignmentData.GetComponentClass() );
        assignment->SetConditionsOperator( assignmentData.GetConditionsOperator() );

        for( const auto& [conditionType, primaryData, secondaryData] : assignmentData.GetConditions() )
        {
            CONDITION_DATA* match = assignment->AddCondition( conditionType );
            match->SetPrimaryField( primaryData );
            match->SetSecondaryField( secondaryData );
        }
    }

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


PANEL_COMPONENT_CLASS_ASSIGNMENT* PANEL_ASSIGN_COMPONENT_CLASSES::addAssignment()
{
    PANEL_COMPONENT_CLASS_ASSIGNMENT* assignmentPanel =
            new PANEL_COMPONENT_CLASS_ASSIGNMENT( m_assignmentsScrollWindow, this, m_dlg );

#if __OSX__
    m_assignmentsList->Add( assignmentPanel, 0, wxEXPAND, 5 );
#else
    m_assignmentsList->Add( assignmentPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 5 );
#endif

    Layout();

    LixteenApplyRecursiveDialogTheme( assignmentPanel, false );
    m_assignments.push_back( assignmentPanel );

    return assignmentPanel;
}


void PANEL_ASSIGN_COMPONENT_CLASSES::scrollToAssignment(
        const PANEL_COMPONENT_CLASS_ASSIGNMENT* aAssignment ) const
{
    const wxPoint viewStart = m_assignmentsScrollWindow->GetViewStart();
    const wxPoint panelPosition = aAssignment->GetPosition();
    const wxSize  panelSize = aAssignment->GetClientSize();

    m_assignmentsScrollWindow->Scroll( viewStart.x, panelPosition.y + panelSize.y );
}


void PANEL_ASSIGN_COMPONENT_CLASSES::RemoveAssignment( PANEL_COMPONENT_CLASS_ASSIGNMENT* aPanel )
{
    m_assignments.erase( std::ranges::find( m_assignments, aPanel ) );
    m_assignmentsList->Detach( aPanel );
    aPanel->Destroy();
    Layout();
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
    wxStaticText* hdrTitle = new wxStaticText( m_browserCard, wxID_ANY,
                                               _( "当前板卡图纸与器件浏览器（可直接选中按图纸或器件一键创建元件类）" ) );
    hdrTitle->SetFont( titleF );
    hdrRow->Add( hdrTitle, 1, wxALIGN_CENTER_VERTICAL );

    m_browserCountLbl = new wxStaticText( m_browserCard, wxID_ANY, wxEmptyString );
    m_browserCountLbl->SetName( wxS( "LixteenMacMuted" ) );
    m_browserCountLbl->SetFont( smallF );
    hdrRow->Add( m_browserCountLbl, 0, wxALIGN_CENTER_VERTICAL );
    cardV->Add( hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );

    wxPanel* rule = new wxPanel( m_browserCard, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    rule->SetName( wxS( "LixteenHairline" ) );
    cardV->Add( rule, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 8 ) );

    // Body: Left = Schematic Sheets list, Right = Searchable PCB Footprints grid
    wxBoxSizer* bodyH = new wxBoxSizer( wxHORIZONTAL );

    // Left: Sheets column
    wxBoxSizer* leftV = new wxBoxSizer( wxVERTICAL );
    wxStaticText* shLbl = new wxStaticText( m_browserCard, wxID_ANY, _( "原理图图纸清单：" ) );
    shLbl->SetFont( smallF );
    leftV->Add( shLbl, 0, wxBOTTOM, FromDIP( 4 ) );

    m_sheetsListBox = new wxListBox( m_browserCard, wxID_ANY, wxDefaultPosition,
                                     wxSize( FromDIP( 190 ), FromDIP( 180 ) ) );
    m_sheetsListBox->SetFont( smallF );

    std::map<wxString, int> sheetCounts;
    for( const auto& r : m_allFpRows )
        sheetCounts[r.sheet]++;

    m_sheetFilterKeys.clear();
    m_sheetFilterKeys.push_back( wxEmptyString );
    m_sheetsListBox->Append( wxString::Format( _( "全部图纸 (%zu)" ), m_allFpRows.size() ) );
    for( const auto& [shName, cnt] : sheetCounts )
    {
        m_sheetFilterKeys.push_back( shName );
        m_sheetsListBox->Append( wxString::Format( wxS( "%s (%d)" ), shName, cnt ) );
    }
    if( m_sheetsListBox->GetCount() > 0 )
        m_sheetsListBox->SetSelection( 0 );

    leftV->Add( m_sheetsListBox, 1, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    wxButton* btnAddSheetCls = new wxButton( m_browserCard, wxID_ANY, _( "按所选图纸创建元件类" ),
                                             wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    btnAddSheetCls->SetFont( smallF );
    leftV->Add( btnAddSheetCls, 0, wxEXPAND );
    bodyH->Add( leftV, 0, wxEXPAND | wxRIGHT, FromDIP( 10 ) );

    // Right: Footprints column
    wxBoxSizer* rightV = new wxBoxSizer( wxVERTICAL );

    wxBoxSizer* actRow = new wxBoxSizer( wxHORIZONTAL );
    m_fpSearchCtrl = new wxTextCtrl( m_browserCard, wxID_ANY, wxEmptyString,
                                     wxDefaultPosition, wxSize( FromDIP( 180 ), FromDIP( 25 ) ) );
    m_fpSearchCtrl->SetHint( _( "搜索位号 / 数值 / 封装..." ) );
    m_fpSearchCtrl->SetFont( smallF );
    actRow->Add( m_fpSearchCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );

    wxStaticText* clsLbl = new wxStaticText( m_browserCard, wxID_ANY, _( "目标类名：" ) );
    clsLbl->SetFont( smallF );
    actRow->Add( clsLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 4 ) );

    m_targetClassCtrl = new wxTextCtrl( m_browserCard, wxID_ANY, wxS( "Power_Group" ),
                                        wxDefaultPosition, wxSize( FromDIP( 118 ), FromDIP( 25 ) ) );
    m_targetClassCtrl->SetFont( smallF );
    actRow->Add( m_targetClassCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    wxButton* btnAddSelFps = new wxButton( m_browserCard, wxID_ANY, _( "+ 选中器件加入此类" ),
                                           wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    btnAddSelFps->SetName( wxS( "LixteenPrimaryBtn" ) );
    btnAddSelFps->SetFont( smallF );
    actRow->Add( btnAddSelFps, 0, wxALIGN_CENTER_VERTICAL );
    rightV->Add( actRow, 0, wxEXPAND | wxBOTTOM, FromDIP( 6 ) );

    m_fpBrowserGrid = new wxGrid( m_browserCard, wxID_ANY, wxDefaultPosition,
                                  wxSize( -1, FromDIP( 180 ) ) );
    m_fpBrowserGrid->CreateGrid( 0, 5 );
    m_fpBrowserGrid->SetRowLabelSize( 0 );
    m_fpBrowserGrid->SetColLabelSize( FromDIP( 24 ) );
    m_fpBrowserGrid->SetDefaultRowSize( FromDIP( 23 ), true );
    m_fpBrowserGrid->EnableEditing( false );
    m_fpBrowserGrid->SetSelectionMode( wxGrid::wxGridSelectRows );
    m_fpBrowserGrid->SetFont( smallF );
    m_fpBrowserGrid->SetLabelFont( smallF );

    m_fpBrowserGrid->SetColLabelValue( 0, _( "位号" ) );
    m_fpBrowserGrid->SetColLabelValue( 1, _( "数值" ) );
    m_fpBrowserGrid->SetColLabelValue( 2, _( "封装" ) );
    m_fpBrowserGrid->SetColLabelValue( 3, _( "所属图纸" ) );
    m_fpBrowserGrid->SetColLabelValue( 4, _( "焊盘数" ) );

    m_fpBrowserGrid->SetColSize( 0, FromDIP( 72 ) );
    m_fpBrowserGrid->SetColSize( 1, FromDIP( 116 ) );
    m_fpBrowserGrid->SetColSize( 2, FromDIP( 146 ) );
    m_fpBrowserGrid->SetColSize( 3, FromDIP( 130 ) );
    m_fpBrowserGrid->SetColSize( 4, FromDIP( 56 ) );

    rightV->Add( m_fpBrowserGrid, 1, wxEXPAND );
    bodyH->Add( rightV, 1, wxEXPAND );

    cardV->Add( bodyH, 1, wxEXPAND | wxALL, FromDIP( 8 ) );
    m_browserCard->SetSizer( cardV );

    rootSizer->Add( m_browserCard, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );

    m_sheetsListBox->Bind( wxEVT_LISTBOX, [this]( wxCommandEvent& )
    {
        const int sel = m_sheetsListBox->GetSelection();
        if( sel > 0 && sel < static_cast<int>( m_sheetFilterKeys.size() ) && m_targetClassCtrl )
            m_targetClassCtrl->ChangeValue( m_sheetFilterKeys[static_cast<size_t>( sel )] );
        refreshComponentsBrowserGrid();
    } );
    m_fpSearchCtrl->Bind( wxEVT_TEXT, [this]( wxCommandEvent& ) { refreshComponentsBrowserGrid(); } );
    btnAddSheetCls->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { createClassFromSelectedSheet(); } );
    btnAddSelFps->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { createClassFromSelectedComponents(); } );

    refreshComponentsBrowserGrid();
    LixteenApplyRecursiveDialogTheme( m_browserCard, false );
    Layout();
}


void PANEL_ASSIGN_COMPONENT_CLASSES::refreshComponentsBrowserGrid()
{
    if( !m_fpBrowserGrid )
        return;

    wxString sheetFilter;
    if( m_sheetsListBox )
    {
        const int sel = m_sheetsListBox->GetSelection();
        if( sel > 0 && sel < static_cast<int>( m_sheetFilterKeys.size() ) )
            sheetFilter = m_sheetFilterKeys[static_cast<size_t>( sel )];
    }

    const wxString query = m_fpSearchCtrl
                           ? m_fpSearchCtrl->GetValue().Trim( true ).Trim( false ).Lower()
                           : wxString();

    m_fpBrowserGrid->BeginBatch();
    if( m_fpBrowserGrid->GetNumberRows() > 0 )
        m_fpBrowserGrid->DeleteRows( 0, m_fpBrowserGrid->GetNumberRows() );

    int shown = 0;
    for( const auto& fp : m_allFpRows )
    {
        if( !sheetFilter.IsEmpty() && fp.sheet != sheetFilter )
            continue;

        if( !query.IsEmpty() )
        {
            if( !fp.ref.Lower().Contains( query )
                && !fp.value.Lower().Contains( query )
                && !fp.footprint.Lower().Contains( query )
                && !fp.sheet.Lower().Contains( query ) )
                continue;
        }

        const int r = m_fpBrowserGrid->GetNumberRows();
        m_fpBrowserGrid->AppendRows( 1 );
        m_fpBrowserGrid->SetCellValue( r, 0, fp.ref );
        m_fpBrowserGrid->SetCellValue( r, 1, fp.value );
        m_fpBrowserGrid->SetCellValue( r, 2, fp.footprint );
        m_fpBrowserGrid->SetCellValue( r, 3, fp.sheet );
        m_fpBrowserGrid->SetCellValue( r, 4, wxString::Format( wxS( "%d" ), fp.padCount ) );
        ++shown;
    }

    m_fpBrowserGrid->EndBatch();
    m_fpBrowserGrid->ForceRefresh();
    if( m_browserCountLbl )
        m_browserCountLbl->SetLabel( wxString::Format( _( "显示 %d / 共 %zu 个器件 · %zu 张图纸" ),
                                                       shown, m_allFpRows.size(), m_sheetNames.size() ) );
}


void PANEL_ASSIGN_COMPONENT_CLASSES::createClassFromSelectedSheet()
{
    if( !m_sheetsListBox )
        return;

    const int sel = m_sheetsListBox->GetSelection();
    if( sel <= 0 || sel >= static_cast<int>( m_sheetFilterKeys.size() ) )
        return;

    const wxString sheet = m_sheetFilterKeys[static_cast<size_t>( sel )];
    wxString clsName = m_targetClassCtrl ? m_targetClassCtrl->GetValue().Trim( true ).Trim( false ) : wxString();
    if( clsName.IsEmpty() )
        clsName = sheet;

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
    const wxArrayInt selRows = m_fpBrowserGrid->GetSelectedRows();
    if( !selRows.IsEmpty() )
    {
        for( size_t i = 0; i < selRows.GetCount(); ++i )
        {
            const int r = selRows[i];
            if( r >= 0 && r < m_fpBrowserGrid->GetNumberRows() )
                pickedRefs.push_back( m_fpBrowserGrid->GetCellValue( r, 0 ) );
        }
    }
    else
    {
        const int curRow = m_fpBrowserGrid->GetGridCursorRow();
        if( curRow >= 0 && curRow < m_fpBrowserGrid->GetNumberRows() )
            pickedRefs.push_back( m_fpBrowserGrid->GetCellValue( curRow, 0 ) );
    }

    if( pickedRefs.empty() )
        return;

    wxString joined;
    for( size_t i = 0; i < pickedRefs.size(); ++i )
    {
        if( i > 0 ) joined += wxS( "," );
        joined += pickedRefs[i];
    }

    wxString clsName = m_targetClassCtrl ? m_targetClassCtrl->GetValue().Trim( true ).Trim( false ) : wxString();
    if( clsName.IsEmpty() )
        clsName = wxS( "Custom_Group" );

    PANEL_COMPONENT_CLASS_ASSIGNMENT* asg = addAssignment();
    asg->SetComponentClass( clsName );
    CONDITION_DATA* cond = asg->AddCondition( COMPONENT_CLASS_ASSIGNMENT_DATA::CONDITION_TYPE::REFERENCE );
    if( cond )
        cond->SetPrimaryField( joined );
    scrollToAssignment( asg );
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

    const size_t numItems = m_matchesList->GetItemCount();
    m_matchesList->Insert( numItems - 1, panelToAdd, 0, wxEXPAND | wxALL, 5 );
    Layout();
    GetParent()->Layout();
    m_parentPanel->Layout();

    CONDITION_DATA* conditionIface = dynamic_cast<CONDITION_DATA*>( panelToAdd );
    m_matches.push_back( conditionIface );

    return conditionIface;
}


void PANEL_COMPONENT_CLASS_ASSIGNMENT::RemoveCondition( wxPanel* aMatch )
{
    if( CONDITION_DATA* matchData = dynamic_cast<CONDITION_DATA*>( aMatch ) )
        m_matches.erase( std::ranges::find( m_matches, matchData ) );

    m_matchesList->Detach( aMatch );
    aMatch->Destroy();
    Layout();
    m_parentPanel->Layout();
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
