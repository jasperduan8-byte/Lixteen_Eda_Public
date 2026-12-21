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


#include <algorithm>
#include <optional>
#include <pcb_edit_frame.h>
#include <board_design_settings.h>
#include <pcb_track.h>
#include <bitmaps.h>
#include <widgets/wx_grid.h>
#include <widgets/std_bitmap_button.h>
#include <grid_tricks.h>
#include <lixteen_theme_bridge.h>
#include <lixteen_impedance_bridge.h>
#include <board_stackup_manager/panel_board_stackup.h>
#include <confirm.h>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/panel.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <panel_setup_tracks_and_vias.h>


enum TRACK_VAR_GRID_COLUMNS
{
    TR_WIDTH_COL = 0
};

enum VIA_VAR_GRID_COLUMNS
{
    VIA_SIZE_COL = 0,
    VIA_DRILL_COL
};

enum DIFF_VAR_GRID_COLUMNS
{
    DP_WIDTH_COL = 0,
    DP_GAP_COL,
    DP_VIA_GAP_COL
};


PANEL_SETUP_TRACKS_AND_VIAS::PANEL_SETUP_TRACKS_AND_VIAS( wxWindow* aParentWindow,
                                                          PCB_EDIT_FRAME* aFrame ) :
        PANEL_SETUP_TRACKS_AND_VIAS_BASE( aParentWindow )
{
    m_Frame = aFrame;
    m_Pcb = m_Frame->GetBoard();
    m_BrdSettings = &m_Pcb->GetDesignSettings();

    m_trackWidthsAddButton->SetBitmap( KiBitmapBundle( BITMAPS::small_plus ) );
    m_trackWidthsSortButton->SetBitmap( KiBitmapBundle( BITMAPS::small_sort_desc ) );
    m_trackWidthsRemoveButton->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );
    m_viaSizesAddButton->SetBitmap( KiBitmapBundle( BITMAPS::small_plus ) );
    m_viaSizesSortButton->SetBitmap( KiBitmapBundle( BITMAPS::small_sort_desc ) );
    m_viaSizesRemoveButton->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );
    m_diffPairsAddButton->SetBitmap( KiBitmapBundle( BITMAPS::small_plus ) );
    m_diffPairsSortButton->SetBitmap( KiBitmapBundle( BITMAPS::small_sort_desc ) );
    m_diffPairsRemoveButton->SetBitmap( KiBitmapBundle( BITMAPS::small_trash ) );

    m_trackWidthsGrid->PushEventHandler( new GRID_TRICKS( m_trackWidthsGrid,
                                                          [this]( wxCommandEvent& aEvent )
                                                          {
                                                              OnAddTrackWidthsClick( aEvent );
                                                          } ) );
    m_viaSizesGrid->PushEventHandler( new GRID_TRICKS( m_viaSizesGrid,
                                                       [this]( wxCommandEvent& aEvent )
                                                       {
                                                           OnAddViaSizesClick( aEvent );
                                                       } ) );
    m_diffPairsGrid->PushEventHandler( new GRID_TRICKS( m_diffPairsGrid,
                                                        [this]( wxCommandEvent& aEvent )
                                                        {
                                                            OnAddDiffPairsClick( aEvent );
                                                        } ) );

    m_trackWidthsGrid->SetSelectionMode( wxGrid::wxGridSelectionModes::wxGridSelectRows );
    m_viaSizesGrid->SetSelectionMode( wxGrid::wxGridSelectionModes::wxGridSelectRows );
    m_diffPairsGrid->SetSelectionMode( wxGrid::wxGridSelectionModes::wxGridSelectRows );

    m_trackWidthsGrid->SetUnitsProvider( m_Frame );
    m_viaSizesGrid->SetUnitsProvider( m_Frame );
    m_diffPairsGrid->SetUnitsProvider( m_Frame );

    m_trackWidthsGrid->SetAutoEvalCols( { 0 } );
    m_viaSizesGrid->SetAutoEvalCols( { 0, 1 } );
    m_diffPairsGrid->SetAutoEvalCols( { 0, 1, 2 } );

    m_trackWidthsGrid->SetUseNativeColLabels();
    m_viaSizesGrid->SetUseNativeColLabels();
    m_diffPairsGrid->SetUseNativeColLabels();

    // Ensure width of columns is enough to enter any reasonable value
    WX_GRID* grid_list[] = { m_trackWidthsGrid, m_viaSizesGrid, m_diffPairsGrid, nullptr };
    int min_linesize = m_trackWidthsGrid->GetTextExtent( wxT( "000.000000 mm " ) ).x;

    for( int ii = 0; grid_list[ii]; ii++ )
    {
        WX_GRID* curr_grid = grid_list[ii];

        for( int col = 0; col < curr_grid->GetNumberCols(); col++ )
        {
            int min_w = curr_grid->GetVisibleWidth( col, true, true, true );
            int best_w = std::max( min_linesize, min_w );
            curr_grid->SetColMinimalWidth( col, best_w );
            curr_grid->SetColSize( col,best_w );
        }
    }

    buildHdiAndExtractCard();
    RefreshFromLiveStackup();
    ApplyThemeColors( false );

    m_Frame->Bind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_TRACKS_AND_VIAS::onUnitsChanged, this );
}


PANEL_SETUP_TRACKS_AND_VIAS::~PANEL_SETUP_TRACKS_AND_VIAS()
{
    // Delete the GRID_TRICKS.
    m_trackWidthsGrid->PopEventHandler( true );
    m_viaSizesGrid->PopEventHandler( true );
    m_diffPairsGrid->PopEventHandler( true );

    m_Frame->Unbind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_TRACKS_AND_VIAS::onUnitsChanged, this );
}


void PANEL_SETUP_TRACKS_AND_VIAS::OnSortTrackWidthsClick( wxCommandEvent& aEvent )
{
    if( m_trackWidthsGrid->GetNumberRows() < 2 )
        return;

    std::vector<int> trackWidths;
    wxString         msg;

    m_trackWidthsGrid->ClearSelection();
    wxSafeYield();

    wxGridUpdateLocker lock( m_trackWidthsGrid );

    for( int row = 0; row < m_trackWidthsGrid->GetNumberRows();  ++row )
    {
        msg = m_trackWidthsGrid->GetCellValue( row, TR_WIDTH_COL );

        if( !msg.IsEmpty() )
            trackWidths.push_back( m_Frame->ValueFromString( msg ) );
    }

    std::sort( trackWidths.begin(), trackWidths.end() );
    m_trackWidthsGrid->ClearRows( false );

    for( int width : trackWidths )
        AppendTrackWidth( width );
}


void PANEL_SETUP_TRACKS_AND_VIAS::OnSortViaSizesClick( wxCommandEvent& aEvent )
{
    if( m_viaSizesGrid->GetNumberRows() < 2 )
        return;

    std::vector<VIA_DIMENSION> vias;
    wxString                   msg;

    m_viaSizesGrid->ClearSelection();
    wxSafeYield();

    wxGridUpdateLocker lock( m_viaSizesGrid );

    for( int row = 0; row < m_viaSizesGrid->GetNumberRows();  ++row )
    {
        msg = m_viaSizesGrid->GetCellValue( row, VIA_SIZE_COL );

        if( !msg.IsEmpty() )
        {
            VIA_DIMENSION via_dim;
            via_dim.m_Diameter = m_Frame->ValueFromString( msg );

            msg = m_viaSizesGrid->GetCellValue( row, VIA_DRILL_COL );

            if( !msg.IsEmpty() )
                via_dim.m_Drill = m_Frame->ValueFromString( msg );

            vias.push_back( via_dim );
        }
    }

    std::sort( vias.begin(), vias.end() );
    m_viaSizesGrid->ClearRows( false );

    for( const VIA_DIMENSION& via : vias )
        AppendViaSize( via.m_Diameter, via.m_Drill );
}


void PANEL_SETUP_TRACKS_AND_VIAS::OnSortDiffPairsClick( wxCommandEvent& aEvent )
{
    if( m_diffPairsGrid->GetNumberRows() < 2 )
        return;

    wxString                         msg;
    std::vector<DIFF_PAIR_DIMENSION> diffPairs;

    m_diffPairsGrid->ClearSelection();
    wxSafeYield();

    wxGridUpdateLocker lock( m_diffPairsGrid );

    for( int row = 0; row < m_diffPairsGrid->GetNumberRows();  ++row )
    {
        msg = m_diffPairsGrid->GetCellValue( row, DP_WIDTH_COL );

        if( !msg.IsEmpty() )
        {
            DIFF_PAIR_DIMENSION diffPair_dim;
            diffPair_dim.m_Width = m_Frame->ValueFromString( msg );

            msg = m_diffPairsGrid->GetCellValue( row, DP_GAP_COL );
            diffPair_dim.m_Gap = m_Frame->ValueFromString( msg );

            msg = m_diffPairsGrid->GetCellValue( row, DP_VIA_GAP_COL );

            if( !msg.IsEmpty() )
                diffPair_dim.m_ViaGap = m_Frame->ValueFromString( msg );

            diffPairs.push_back( diffPair_dim );
        }
    }

    std::sort( diffPairs.begin(), diffPairs.end() );
    m_diffPairsGrid->ClearRows( false );

    for( const DIFF_PAIR_DIMENSION& dp : diffPairs )
        AppendDiffPairs( dp.m_Width, dp.m_Gap, dp.m_ViaGap );
}


void PANEL_SETUP_TRACKS_AND_VIAS::onUnitsChanged( wxCommandEvent& aEvent )
{
    BOARD_DESIGN_SETTINGS  tempBDS( nullptr, "dummy" );
    BOARD_DESIGN_SETTINGS* saveBDS = m_BrdSettings;

    m_BrdSettings = &tempBDS;       // No, address of stack var does not escape function

    TransferDataFromWindow();
    TransferDataToWindow();

    m_BrdSettings = saveBDS;
    RefreshFromLiveStackup();

    aEvent.Skip();
}


bool PANEL_SETUP_TRACKS_AND_VIAS::TransferDataToWindow()
{
    m_trackWidthsGrid->ClearRows();
    m_viaSizesGrid->ClearRows();
    m_diffPairsGrid->ClearRows();

    // Skip the first item, which is the current netclass value
    for( unsigned ii = 1; ii < m_BrdSettings->m_TrackWidthList.size(); ii++ )
    {
        AppendTrackWidth( m_BrdSettings->m_TrackWidthList[ii] );
    }

    // Skip the first item, which is the current netclass value
    for( unsigned ii = 1; ii < m_BrdSettings->m_ViasDimensionsList.size(); ii++ )
    {
        AppendViaSize( m_BrdSettings->m_ViasDimensionsList[ii].m_Diameter,
                       m_BrdSettings->m_ViasDimensionsList[ii].m_Drill );
    }

    // Skip the first item, which is the current netclass value
    for( unsigned ii = 1; ii < m_BrdSettings->m_DiffPairDimensionsList.size(); ii++ )
    {
        AppendDiffPairs( m_BrdSettings->m_DiffPairDimensionsList[ii].m_Width,
                         m_BrdSettings->m_DiffPairDimensionsList[ii].m_Gap,
                         m_BrdSettings->m_DiffPairDimensionsList[ii].m_ViaGap );
    }

    // Auto-extract from current board whenever track widths or via specs are empty
    extractFromCurrentBoard( true );
    if( m_viaSizesGrid->GetNumberRows() == 0 )
    {
        // Seed JLCPCB manufacturable standard via sizes (8-12, 10-16, 12-20 mil) on empty boards.
        AppendViaSize( pcbIUScale.MilsToIU( 12 ), pcbIUScale.MilsToIU( 8 ) );
        AppendViaSize( pcbIUScale.MilsToIU( 16 ), pcbIUScale.MilsToIU( 10 ) );
        AppendViaSize( pcbIUScale.MilsToIU( 20 ), pcbIUScale.MilsToIU( 12 ) );
    }
    formatGridValuesCleanly();

    if( m_viaTypeChoice )
    {
        int sel = 0;
        if( m_BrdSettings->m_CurrentViaType == VIATYPE::BLIND
            || m_BrdSettings->m_CurrentViaType == VIATYPE::BURIED )
            sel = 1;
        else if( m_BrdSettings->m_CurrentViaType == VIATYPE::MICROVIA )
            sel = 2;
        m_viaTypeChoice->SetSelection( sel );
    }

    RefreshFromLiveStackup();
    return true;
}


bool PANEL_SETUP_TRACKS_AND_VIAS::TransferDataFromWindow()
{
    if( !commitPendingChanges() )
        return false;

    std::vector<int>                 trackWidths;
    std::vector<VIA_DIMENSION>       vias;
    std::vector<DIFF_PAIR_DIMENSION> diffPairs;

    // Test ONLY for malformed data.  Design rules and constraints are the business of DRC.

    for( int row = 0; row < m_trackWidthsGrid->GetNumberRows();  ++row )
    {
        if( !m_trackWidthsGrid->GetCellValue( row, TR_WIDTH_COL ).IsEmpty() )
            trackWidths.push_back( m_trackWidthsGrid->GetUnitValue( row, TR_WIDTH_COL ) );
    }

    for( int row = 0; row < m_viaSizesGrid->GetNumberRows();  ++row )
    {
        if( !m_viaSizesGrid->GetCellValue( row, VIA_SIZE_COL ).IsEmpty() )
        {
            VIA_DIMENSION via_dim;
            via_dim.m_Diameter = m_viaSizesGrid->GetUnitValue( row, VIA_SIZE_COL );

            if( !m_viaSizesGrid->GetCellValue( row, VIA_DRILL_COL ).IsEmpty() )
                via_dim.m_Drill = m_viaSizesGrid->GetUnitValue( row, VIA_DRILL_COL );

            vias.push_back( via_dim );
        }
    }

    for( int row = 0; row < m_diffPairsGrid->GetNumberRows();  ++row )
    {
        if( !m_diffPairsGrid->GetCellValue( row, DP_WIDTH_COL ).IsEmpty() )
        {
            DIFF_PAIR_DIMENSION diffPair_dim;
            diffPair_dim.m_Width = m_diffPairsGrid->GetUnitValue( row, DP_WIDTH_COL );

            if( !m_diffPairsGrid->GetCellValue( row, DP_GAP_COL ).IsEmpty() )
                diffPair_dim.m_Gap = m_diffPairsGrid->GetUnitValue( row, DP_GAP_COL );

            if( !m_diffPairsGrid->GetCellValue( row, DP_VIA_GAP_COL ).IsEmpty() )
                diffPair_dim.m_ViaGap = m_diffPairsGrid->GetUnitValue( row, DP_VIA_GAP_COL );

            diffPairs.push_back( diffPair_dim );
        }
    }

    // Sort lists by increasing value
    sort( trackWidths.begin(), trackWidths.end() );
    sort( vias.begin(), vias.end() );
    sort( diffPairs.begin(), diffPairs.end() );

    // These are all stored in project file, not board, so no need for OnModify()

    trackWidths.insert( trackWidths.begin(), 0 );         // dummy value for "use netclass"
    m_BrdSettings->m_TrackWidthList = trackWidths;

    vias.insert( vias.begin(), { 0, 0 } );                // dummy value for "use netclass"
    m_BrdSettings->m_ViasDimensionsList = vias;

    diffPairs.insert( diffPairs.begin(), { 0, 0, 0 } );   // dummy value for "use netclass"
    m_BrdSettings->m_DiffPairDimensionsList = diffPairs;

    if( m_viaTypeChoice )
    {
        const int sel = m_viaTypeChoice->GetSelection();
        if( sel == 1 )
            m_BrdSettings->m_CurrentViaType = VIATYPE::BLIND;
        else if( sel == 2 )
            m_BrdSettings->m_CurrentViaType = VIATYPE::MICROVIA;
        else
            m_BrdSettings->m_CurrentViaType = VIATYPE::THROUGH;
    }

    return true;
}


bool PANEL_SETUP_TRACKS_AND_VIAS::commitPendingChanges( bool aQuietMode )
{
    return m_trackWidthsGrid->CommitPendingChanges( aQuietMode )
                && m_viaSizesGrid->CommitPendingChanges( aQuietMode )
                && m_diffPairsGrid->CommitPendingChanges( aQuietMode );
}


bool PANEL_SETUP_TRACKS_AND_VIAS::Validate()
{
    if( !commitPendingChanges() )
        return false;

    wxString msg;

    // Test vias
    for( int row = 0; row < m_viaSizesGrid->GetNumberRows();  ++row )
    {
        wxString viaDia = m_viaSizesGrid->GetCellValue( row, VIA_SIZE_COL );
        wxString viaDrill = m_viaSizesGrid->GetCellValue( row, VIA_DRILL_COL );

        std::optional<int> viaDiameter;

        if( !viaDia.IsEmpty() )
            viaDiameter = m_viaSizesGrid->GetUnitValue( row, VIA_SIZE_COL );

        std::optional<int> viaDrillSize;

        if( !viaDrill.IsEmpty() )
            viaDrillSize = m_viaSizesGrid->GetUnitValue( row, VIA_DRILL_COL );

        if( std::optional<PCB_VIA::VIA_PARAMETER_ERROR> error =
                    PCB_VIA::ValidateViaParameters( viaDiameter, viaDrillSize,
                                                    std::nullopt, // primary start layer
                                                    std::nullopt, // primary end layer
                                                    std::nullopt, // secondary drill
                                                    std::nullopt, // secondary start layer
                                                    std::nullopt, // secondary end layer
                                                    std::nullopt, // tertiary drill
                                                    std::nullopt, // tertiary start layer
                                                    std::nullopt, // tertiary end layer
                                                    m_Pcb ? m_Pcb->GetCopperLayerCount() : 0 ) )
        {
            msg = error->m_Message;

            int errorCol = VIA_SIZE_COL;

            if( error->m_Field == PCB_VIA::VIA_PARAMETER_ERROR::FIELD::DRILL )
                errorCol = VIA_DRILL_COL;

            PAGED_DIALOG::GetDialog( this )->SetError( msg, this, m_viaSizesGrid, row, errorCol );
            return false;
        }
    }

    // Test diff pairs
    for( int row = 0; row < m_diffPairsGrid->GetNumberRows();  ++row )
    {
        wxString dpWidth = m_diffPairsGrid->GetCellValue( row, 0 );
        wxString dpGap = m_diffPairsGrid->GetCellValue( row, 1 );

        if( !dpWidth.IsEmpty() && dpGap.IsEmpty() )
        {
            msg = _( "No differential pair gap defined." );
            PAGED_DIALOG::GetDialog( this )->SetError( msg, this, m_diffPairsGrid, row, 1 );
            return false;
        }
    }

    return true;
}


void PANEL_SETUP_TRACKS_AND_VIAS::AppendTrackWidth( const int aWidth )
{
    int i = m_trackWidthsGrid->GetNumberRows();

    m_trackWidthsGrid->AppendRows( 1 );

    m_trackWidthsGrid->SetUnitValue( i, TR_WIDTH_COL, aWidth );
}


void PANEL_SETUP_TRACKS_AND_VIAS::AppendViaSize( int aSize, int aDrill )
{
    int i = m_viaSizesGrid->GetNumberRows();

    m_viaSizesGrid->AppendRows( 1 );

    m_viaSizesGrid->SetUnitValue( i, VIA_SIZE_COL, aSize );

    if( aDrill > 0 )
        m_viaSizesGrid->SetUnitValue( i, VIA_DRILL_COL, aDrill );
}


void PANEL_SETUP_TRACKS_AND_VIAS::AppendDiffPairs( int aWidth, int aGap, int aViaGap )
{
    int i = m_diffPairsGrid->GetNumberRows();

    m_diffPairsGrid->AppendRows( 1 );

    m_diffPairsGrid->SetUnitValue( i, DP_WIDTH_COL, aWidth );

    if( aGap > 0 )
        m_diffPairsGrid->SetUnitValue( i, DP_GAP_COL, aGap );

    if( aViaGap > 0 )
        m_diffPairsGrid->SetUnitValue( i, DP_VIA_GAP_COL, aViaGap );
}


void PANEL_SETUP_TRACKS_AND_VIAS::OnAddTrackWidthsClick( wxCommandEvent& aEvent )
{
    m_trackWidthsGrid->OnAddRow(
            [&]() -> std::pair<int, int>
            {
                AppendTrackWidth( 0 );
                return { m_trackWidthsGrid->GetNumberRows() - 1, TR_WIDTH_COL };
            } );
}


void PANEL_SETUP_TRACKS_AND_VIAS::OnRemoveTrackWidthsClick( wxCommandEvent& event )
{
    m_trackWidthsGrid->OnDeleteRows(
            [&]( int row )
            {
                m_trackWidthsGrid->DeleteRows( row, 1 );
            } );
}


void PANEL_SETUP_TRACKS_AND_VIAS::OnAddViaSizesClick( wxCommandEvent& event )
{
    m_viaSizesGrid->OnAddRow(
            [&]() -> std::pair<int, int>
            {
                AppendViaSize( 0, 0 );
                return { m_viaSizesGrid->GetNumberRows() - 1, VIA_SIZE_COL };
            } );
}


void PANEL_SETUP_TRACKS_AND_VIAS::OnRemoveViaSizesClick( wxCommandEvent& event )
{
    m_viaSizesGrid->OnDeleteRows(
            [&]( int row )
            {
                m_viaSizesGrid->DeleteRows( row, 1 );
            } );
}


void PANEL_SETUP_TRACKS_AND_VIAS::OnAddDiffPairsClick( wxCommandEvent& event )
{
    m_diffPairsGrid->OnAddRow(
            [&]() -> std::pair<int, int>
            {
                AppendDiffPairs( 0, 0, 0 );
                return { m_diffPairsGrid->GetNumberRows() - 1, DP_WIDTH_COL };
            } );
}


void PANEL_SETUP_TRACKS_AND_VIAS::OnRemoveDiffPairsClick( wxCommandEvent& event )
{
    m_diffPairsGrid->OnDeleteRows(
            [&]( int row )
            {
                m_diffPairsGrid->DeleteRows( row, 1 );
            } );
}


void PANEL_SETUP_TRACKS_AND_VIAS::ImportSettingsFrom( BOARD* aBoard )
{
    commitPendingChanges( true );

    // Note: do not change the board, as we need to get the current nets from it for
    // netclass memberships.  All the netclass definitions and dimension lists are in
    // the BOARD_DESIGN_SETTINGS.

    BOARD_DESIGN_SETTINGS* savedSettings = m_BrdSettings;

    m_BrdSettings = &aBoard->GetDesignSettings();
    TransferDataToWindow();

    m_BrdSettings = savedSettings;
}


void PANEL_SETUP_TRACKS_AND_VIAS::buildHdiAndExtractCard()
{
    wxSizer* oldHoriz = GetSizer();
    if( !oldHoriz )
        return;

    SetSizer( nullptr, false );
    wxBoxSizer* newRoot = new wxBoxSizer( wxVERTICAL );

    m_hdiCard = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    m_hdiCard->SetName( wxS( "LixteenMacCard" ) );
    wxBoxSizer* cardSizer = new wxBoxSizer( wxVERTICAL );

    wxFont baseFont  = GetFont();
    wxFont smallFont = baseFont;
    smallFont.SetPointSize( std::max( 8, baseFont.GetPointSize() - 1 ) );
    wxFont titleFont = baseFont;
    titleFont.SetWeight( wxFONTWEIGHT_SEMIBOLD );

    // Header row
    wxBoxSizer* hdrRow = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* cardTitle = new wxStaticText( m_hdiCard, wxID_ANY,
                                                _( "盲埋孔 / HDI 过孔快捷设置与当前板卡线宽提取" ) );
    cardTitle->SetFont( titleFont );
    hdrRow->Add( cardTitle, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_hdiStatusLabel = new wxStaticText( m_hdiCard, wxID_ANY, wxEmptyString );
    m_hdiStatusLabel->SetFont( smallFont );
    hdrRow->Add( m_hdiStatusLabel, 1, wxALIGN_CENTER_VERTICAL );
    cardSizer->Add( hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );

    wxPanel* rule = new wxPanel( m_hdiCard, wxID_ANY, wxDefaultPosition, wxSize( -1, 1 ), wxBORDER_NONE );
    rule->SetName( wxS( "LixteenHairline" ) );
    cardSizer->Add( rule, 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP( 8 ) );

    // Row 1: Default via type + HDI quick preset buttons
    wxBoxSizer* row1 = new wxBoxSizer( wxHORIZONTAL );
    wxStaticText* vtLbl = new wxStaticText( m_hdiCard, wxID_ANY, _( "默认过孔模式：" ) );
    vtLbl->SetFont( smallFont );
    row1->Add( vtLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );

    wxArrayString viaModes;
    viaModes.Add( _( "常规通孔 (Through)" ) );
    viaModes.Add( _( "盲埋孔 (Blind / Buried)" ) );
    viaModes.Add( _( "激光微孔 (Microvia)" ) );
    m_viaTypeChoice = new wxChoice( m_hdiCard, wxID_ANY, wxDefaultPosition,
                                    wxSize( FromDIP( 164 ), -1 ), viaModes );
    m_viaTypeChoice->SetSelection( 0 );
    m_viaTypeChoice->SetFont( smallFont );
    row1->Add( m_viaTypeChoice, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_btnHdiThrough = new wxButton( m_hdiCard, wxID_ANY, _( "常规通孔工艺" ),
                                    wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    m_btnHdiOrder1  = new wxButton( m_hdiCard, wxID_ANY, _( "1阶盲埋孔 (HDI 1+N+1)" ),
                                    wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    m_btnHdiOrder2  = new wxButton( m_hdiCard, wxID_ANY, _( "2阶高密 HDI (微孔)" ),
                                    wxDefaultPosition, wxSize( -1, FromDIP( 26 ) ) );
    for( wxButton* b : { m_btnHdiThrough, m_btnHdiOrder1, m_btnHdiOrder2 } )
    {
        b->SetFont( smallFont );
        row1->Add( b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
    }
    row1->AddStretchSpacer( 1 );
    cardSizer->Add( row1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );

    // Row 2: Instant extraction & standard preset buttons
    wxBoxSizer* row2 = new wxBoxSizer( wxHORIZONTAL );
    m_btnExtractBoard = new wxButton( m_hdiCard, wxID_ANY, _( "从当前 PCB 提取已有线宽与过孔" ),
                                      wxDefaultPosition, wxSize( -1, FromDIP( 27 ) ) );
    m_btnExtractBoard->SetName( wxS( "LixteenPrimaryBtn" ) );
    m_btnExtractBoard->SetFont( titleFont );
    m_btnFillCommon = new wxButton( m_hdiCard, wxID_ANY, _( "一键填入常用默认规格" ),
                                    wxDefaultPosition, wxSize( -1, FromDIP( 27 ) ) );
    m_btnFillCommon->SetFont( smallFont );

    wxStaticText* hintLbl = new wxStaticText( m_hdiCard, wxID_ANY,
                                              _( "提示：下方表格直接决定布线时右侧属性栏与快捷下拉可选的常用线宽/过孔规格。" ) );
    hintLbl->SetName( wxS( "LixteenMacMuted" ) );
    hintLbl->SetFont( smallFont );

    row2->Add( m_btnExtractBoard, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 8 ) );
    row2->Add( m_btnFillCommon, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );
    row2->Add( hintLbl, 1, wxALIGN_CENTER_VERTICAL );
    cardSizer->Add( row2, 0, wxEXPAND | wxALL, FromDIP( 8 ) );

    m_hdiCard->SetSizer( cardSizer );

    newRoot->Add( m_hdiCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 10 ) );
    newRoot->Add( oldHoriz, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );
    SetSizer( newRoot );

    m_btnHdiThrough->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { applyHdiPreset( 0 ); } );
    m_btnHdiOrder1->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { applyHdiPreset( 1 ); } );
    m_btnHdiOrder2->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { applyHdiPreset( 2 ); } );
    m_btnExtractBoard->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { extractFromCurrentBoard( false ); } );
    m_btnFillCommon->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& ) { fillCommonStandardPresets(); } );

    Layout();
}


void PANEL_SETUP_TRACKS_AND_VIAS::applyHdiPreset( int aLevel )
{
    if( !m_BrdSettings )
        return;

    auto addViaIfMissing = [&]( double aDiaMm, double aDrillMm )
    {
        const int diaIu   = pcbIUScale.mmToIU( aDiaMm );
        const int drillIu = pcbIUScale.mmToIU( aDrillMm );
        for( int r = 0; r < m_viaSizesGrid->GetNumberRows(); ++r )
        {
            wxString sd = m_viaSizesGrid->GetCellValue( r, VIA_SIZE_COL );
            wxString sh = m_viaSizesGrid->GetCellValue( r, VIA_DRILL_COL );
            if( !sd.IsEmpty() && !sh.IsEmpty()
                && std::abs( m_Frame->ValueFromString( sd ) - diaIu ) <= pcbIUScale.mmToIU( 0.005 )
                && std::abs( m_Frame->ValueFromString( sh ) - drillIu ) <= pcbIUScale.mmToIU( 0.005 ) )
                return;
        }
        AppendViaSize( diaIu, drillIu );
    };

    if( aLevel == 0 )
    {
        if( m_viaTypeChoice ) m_viaTypeChoice->SetSelection( 0 );
        m_BrdSettings->m_CurrentViaType = VIATYPE::THROUGH;
        addViaIfMissing( 0.45, 0.25 );
        addViaIfMissing( 0.60, 0.30 );
        if( m_hdiStatusLabel )
            m_hdiStatusLabel->SetLabel( _( "已切换为常规通孔工艺 (推荐 0.45/0.25mm、0.60/0.30mm)" ) );
    }
    else if( aLevel == 1 )
    {
        if( m_viaTypeChoice ) m_viaTypeChoice->SetSelection( 1 );
        m_BrdSettings->m_CurrentViaType    = VIATYPE::BLIND;
        m_BrdSettings->m_MicroViasMinSize  = pcbIUScale.mmToIU( 0.25 );
        m_BrdSettings->m_MicroViasMinDrill = pcbIUScale.mmToIU( 0.10 );
        addViaIfMissing( 0.25, 0.10 );
        addViaIfMissing( 0.35, 0.15 );
        addViaIfMissing( 0.45, 0.20 );
        if( m_hdiStatusLabel )
            m_hdiStatusLabel->SetLabel( _( "已配置 1阶盲埋孔 HDI (最小微孔 0.25/0.10mm，按 Ctrl+Shift+V 放盲埋孔)" ) );
    }
    else
    {
        if( m_viaTypeChoice ) m_viaTypeChoice->SetSelection( 2 );
        m_BrdSettings->m_CurrentViaType    = VIATYPE::MICROVIA;
        m_BrdSettings->m_MicroViasMinSize  = pcbIUScale.mmToIU( 0.20 );
        m_BrdSettings->m_MicroViasMinDrill = pcbIUScale.mmToIU( 0.10 );
        addViaIfMissing( 0.20, 0.10 );
        addViaIfMissing( 0.25, 0.10 );
        addViaIfMissing( 0.35, 0.15 );
        if( m_hdiStatusLabel )
            m_hdiStatusLabel->SetLabel( _( "已配置 2阶高密 HDI 微孔工艺 (最小微孔 0.20/0.10mm，按 Ctrl+V 放微孔)" ) );
    }
    formatGridValuesCleanly();
}


void PANEL_SETUP_TRACKS_AND_VIAS::extractFromCurrentBoard( bool aOnlyIfEmpty )
{
    if( !m_Pcb )
        return;

    const bool needTracks = !aOnlyIfEmpty || ( m_trackWidthsGrid->GetNumberRows() == 0 );
    const bool needVias   = !aOnlyIfEmpty || ( m_viaSizesGrid->GetNumberRows() == 0 );
    if( !needTracks && !needVias )
        return;

    std::set<int>                  foundWidths;
    std::set<std::pair<int, int>>  foundVias;

    for( const PCB_TRACK* item : m_Pcb->Tracks() )
    {
        if( !item )
            continue;
        if( item->Type() == PCB_VIA_T )
        {
            const auto* via = static_cast<const PCB_VIA*>( item );
            if( via->GetWidth() > 0 && via->GetDrillValue() > 0 )
                foundVias.insert( { via->GetWidth(), via->GetDrillValue() } );
        }
        else if( item->GetWidth() > 0 )
        {
            foundWidths.insert( item->GetWidth() );
        }
    }

    int addedW = 0;
    int addedV = 0;

    if( needTracks )
    {
        for( int w : foundWidths )
        {
            bool exists = false;
            for( int r = 0; r < m_trackWidthsGrid->GetNumberRows(); ++r )
            {
                wxString s = m_trackWidthsGrid->GetCellValue( r, TR_WIDTH_COL );
                if( !s.IsEmpty() && std::abs( m_Frame->ValueFromString( s ) - w ) <= pcbIUScale.mmToIU( 0.003 ) )
                {
                    exists = true;
                    break;
                }
            }
            if( !exists )
            {
                AppendTrackWidth( w );
                ++addedW;
            }
        }
    }

    if( needVias )
    {
        for( const auto& vp : foundVias )
        {
            bool exists = false;
            for( int r = 0; r < m_viaSizesGrid->GetNumberRows(); ++r )
            {
                wxString sd = m_viaSizesGrid->GetCellValue( r, VIA_SIZE_COL );
                wxString sh = m_viaSizesGrid->GetCellValue( r, VIA_DRILL_COL );
                if( !sd.IsEmpty() && !sh.IsEmpty()
                    && std::abs( m_Frame->ValueFromString( sd ) - vp.first ) <= pcbIUScale.mmToIU( 0.005 )
                    && std::abs( m_Frame->ValueFromString( sh ) - vp.second ) <= pcbIUScale.mmToIU( 0.005 ) )
                {
                    exists = true;
                    break;
                }
            }
            if( !exists )
            {
                AppendViaSize( vp.first, vp.second );
                ++addedV;
            }
        }
    }

    formatGridValuesCleanly();
    if( m_hdiStatusLabel && ( addedW > 0 || addedV > 0 || !aOnlyIfEmpty ) )
    {
        m_hdiStatusLabel->SetLabel( wxString::Format(
                _( "已从当前 %d 层板提取：+%d 种线宽、+%d 种过孔（共 %d 线宽 / %d 过孔）" ),
                m_Pcb->GetCopperLayerCount(), addedW, addedV,
                m_trackWidthsGrid->GetNumberRows(), m_viaSizesGrid->GetNumberRows() ) );
    }
}


void PANEL_SETUP_TRACKS_AND_VIAS::fillCommonStandardPresets()
{
    static const double kStdWidthsMm[] = { 0.1016, 0.1524, 0.2032, 0.254, 0.3048, 0.508, 0.762, 1.016 };
    for( double wMm : kStdWidthsMm )
    {
        const int wIu = pcbIUScale.mmToIU( wMm );
        bool dup = false;
        for( int r = 0; r < m_trackWidthsGrid->GetNumberRows(); ++r )
        {
            wxString s = m_trackWidthsGrid->GetCellValue( r, TR_WIDTH_COL );
            if( !s.IsEmpty() && std::abs( m_Frame->ValueFromString( s ) - wIu ) <= pcbIUScale.mmToIU( 0.005 ) )
            {
                dup = true;
                break;
            }
        }
        if( !dup )
            AppendTrackWidth( wIu );
    }

    // Includes JLCPCB standard manufacturable vias (8-12, 10-16, 12-20 mil) plus larger power vias.
    static const std::pair<double, double> kStdViasMm[] = {
        { 0.3048, 0.2032 }, { 0.4064, 0.2540 }, { 0.5080, 0.3048 }, { 0.6096, 0.3048 }, { 0.8128, 0.4064 }
    };
    for( const auto& vp : kStdViasMm )
    {
        const int dIu = pcbIUScale.mmToIU( vp.first );
        const int hIu = pcbIUScale.mmToIU( vp.second );
        bool dup = false;
        for( int r = 0; r < m_viaSizesGrid->GetNumberRows(); ++r )
        {
            wxString sd = m_viaSizesGrid->GetCellValue( r, VIA_SIZE_COL );
            wxString sh = m_viaSizesGrid->GetCellValue( r, VIA_DRILL_COL );
            if( !sd.IsEmpty() && !sh.IsEmpty()
                && std::abs( m_Frame->ValueFromString( sd ) - dIu ) <= pcbIUScale.mmToIU( 0.005 )
                && std::abs( m_Frame->ValueFromString( sh ) - hIu ) <= pcbIUScale.mmToIU( 0.005 ) )
            {
                dup = true;
                break;
            }
        }
        if( !dup )
            AppendViaSize( dIu, hIu );
    }

    if( m_diffPairsGrid->GetNumberRows() == 0 )
    {
        AppendDiffPairs( pcbIUScale.mmToIU( 0.1524 ), pcbIUScale.mmToIU( 0.1524 ), 0 );
        AppendDiffPairs( pcbIUScale.mmToIU( 0.2032 ), pcbIUScale.mmToIU( 0.1524 ), 0 );
    }

    formatGridValuesCleanly();
    if( m_hdiStatusLabel )
        m_hdiStatusLabel->SetLabel( _( "已填入常用线宽 (4~40 mil) 与嘉立创常规过孔 (8-12 / 10-16 / 12-20 / 12-24 / 16-32 mil) 预设" ) );
}


void PANEL_SETUP_TRACKS_AND_VIAS::formatGridValuesCleanly()
{
    WX_GRID* grids[] = { m_trackWidthsGrid, m_viaSizesGrid, m_diffPairsGrid };
    for( WX_GRID* g : grids )
    {
        if( !g ) continue;
        for( int r = 0; r < g->GetNumberRows(); ++r )
        {
            for( int c = 0; c < g->GetNumberCols(); ++c )
            {
                wxString raw = g->GetCellValue( r, c ).Trim( true ).Trim( false );
                if( raw.IsEmpty() ) continue;
                wxString unitSuffix;
                wxString numPart = raw;
                if( raw.EndsWith( wxS( " mils" ) ) || raw.EndsWith( wxS( "mils" ) ) )
                {
                    unitSuffix = wxS( " mil" );
                    numPart.Replace( wxS( "mils" ), wxEmptyString );
                }
                else if( raw.EndsWith( wxS( " mil" ) ) || raw.EndsWith( wxS( "mil" ) ) )
                {
                    unitSuffix = wxS( " mil" );
                    numPart.Replace( wxS( "mil" ), wxEmptyString );
                }
                else if( raw.EndsWith( wxS( " mm" ) ) || raw.EndsWith( wxS( "mm" ) ) )
                {
                    unitSuffix = wxS( " mm" );
                    numPart = numPart.Left( numPart.Length() - 2 );
                }
                else
                {
                    continue;
                }
                numPart.Trim( true ).Trim( false );
                double v = 0.0;
                if( numPart.ToCDouble( &v ) )
                {
                    wxString clean = ( unitSuffix == wxS( " mil" ) )
                                     ? wxString::Format( wxS( "%.2f" ), v )
                                     : wxString::Format( wxS( "%.3f" ), v );
                    if( clean.Contains( wxS( "." ) ) )
                    {
                        while( clean.EndsWith( wxS( "0" ) ) ) clean.RemoveLast();
                        if( clean.EndsWith( wxS( "." ) ) ) clean.RemoveLast();
                    }
                    clean += unitSuffix;
                    if( clean != raw )
                        g->SetCellValue( r, c, clean );
                }
            }
        }
    }
}


void PANEL_SETUP_TRACKS_AND_VIAS::RefreshFromLiveStackup()
{
    if( !m_hdiStatusLabel || !m_Pcb )
        return;

    const int layers = m_Pcb->GetCopperLayerCount();
    m_hdiStatusLabel->SetLabel( wxString::Format(
            _( "当前 %d 层板 · 预设 %d 种线宽 / %d 种过孔 / %d 种差分对" ),
            layers,
            m_trackWidthsGrid ? m_trackWidthsGrid->GetNumberRows() : 0,
            m_viaSizesGrid ? m_viaSizesGrid->GetNumberRows() : 0,
            m_diffPairsGrid ? m_diffPairsGrid->GetNumberRows() : 0 ) );
}


void PANEL_SETUP_TRACKS_AND_VIAS::ApplyThemeColors( bool /*aDark*/ )
{
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    LixteenApplyRecursiveDialogTheme( this, false );

    if( m_hdiStatusLabel )
        m_hdiStatusLabel->SetForegroundColour( pal.accentBlueSoftFg );
    if( m_btnExtractBoard )
    {
        m_btnExtractBoard->SetBackgroundColour( pal.accentBlue );
        m_btnExtractBoard->SetForegroundColour( *wxWHITE );
        LixteenSyncMswControlSubtree( m_btnExtractBoard );
    }
    Refresh();
}

