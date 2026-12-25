/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2019 Jean-Pierre Charras, jp.charras at wanadoo.fr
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

#include <wx/app.h>
#include <macros.h>             // arrayDim definition
#include <pcb_edit_frame.h>
#include <board.h>
#include <board_design_settings.h>
#include <dialogs/dialog_color_picker.h>
#include <widgets/paged_dialog.h>
#include <widgets/layer_presentation.h>
#include <widgets/wx_panel.h>
#include <wx/bmpcbox.h>
#include <wx/log.h>
#include <wx/rawbmp.h>
#include <wx/clipbrd.h>
#include <wx/wupdlock.h>
#include <wx/richmsgdlg.h>
#include <math/util.h>      // for KiROUND

#include "panel_board_stackup.h"
#include "panel_board_finish.h"
#include <panel_setup_layers.h>
#include "board_stackup_reporter.h"
#include <bitmaps.h>
#include "dialog_dielectric_list_manager.h"
#include <wx/textdlg.h>

#include <locale_io.h>
#include <eda_list_dialog.h>
#include <richio.h>
#include <string_utils.h>               // for UIDouble2Str()
#include <lixteen_impedance_bridge.h>
#include <lixteen_theme_bridge.h>
#include <lixteen_ui_fonts.h>
#include <project.h>
#include <project/project_file.h>
#include <settings/common_settings.h>
#include <pgm_base.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/menu.h>
#include <wx/stdpaths.h>
#include <wx/weakref.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <thread>


// Some wx widget ID to know what widget has fired a event:
#define ID_INCREMENT 256    // space between 2 ID type. Bigger than the layer count max

// The actual widget IDs are the base id + the row index.
// they are used in events to know the row index of the control that fired the event
enum WIDGETS_IDS
{
    ID_ITEM_MATERIAL = 10000,       // Be sure it is higher than other IDs
                                    // used in the board setup dialog
    ID_ITEM_THICKNESS = ID_ITEM_MATERIAL + ID_INCREMENT,
    ID_ITEM_THICKNESS_LOCKED = ID_ITEM_THICKNESS + ID_INCREMENT,
    ID_ITEM_COLOR = ID_ITEM_THICKNESS_LOCKED + ID_INCREMENT,
};

// Default colors to draw icons:
static wxColor copperColor( 220, 180, 30 );
static wxColor dielectricColor( 75, 120, 75 );
static wxColor pasteColor( 200, 200, 200 );

static void drawBitmap( wxBitmap& aBitmap, wxColor aColor );

namespace
{
class JlcStackupCardPanel : public wxPanel
{
public:
    JlcStackupCardPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxTAB_TRAVERSAL | wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE | wxCLIP_CHILDREN,
                     wxS( "LixteenMacCard" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        Bind( wxEVT_PAINT, &JlcStackupCardPanel::onPaint, this );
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
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            const double rad = static_cast<double>( FromDIP( 12 ) );
            if( !pal.dark )
            {
                gc->SetBrush( *wxTRANSPARENT_BRUSH );
                gc->SetPen( wxPen( wxColour( 15, 23, 42, 12 ), 1.0 ) );
                gc->DrawRoundedRectangle( 0.5, 1.5, std::max( 2.0, sz.x - 1.0 ),
                                          std::max( 2.0, sz.y - 2.0 ), rad );
            }
            gc->SetBrush( gc->CreateBrush( wxBrush( pal.cardBg ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
            gc->DrawRoundedRectangle( 0.5, 0.5,
                                      std::max( 2.0, sz.x - 1.0 ),
                                      std::max( 2.0, sz.y - 1.5 ),
                                      rad );
        }
    }
};

class JlcSpecStripPanel : public wxPanel
{
public:
    JlcSpecStripPanel( wxWindow* aParent ) :
            wxPanel( aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                     wxTAB_TRAVERSAL | wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE | wxCLIP_CHILDREN,
                     wxS( "LixteenSkipTheme" ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        Bind( wxEVT_PAINT, &JlcSpecStripPanel::onPaint, this );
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
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            const wxColour fill = pal.dark ? wxColour( 39, 44, 54 )
                                           : ( pal.mode == LIXTEEN_THEME_MODE::EYECARE
                                                   ? wxColour( 231, 240, 233 )
                                                   : wxColour( 243, 245, 249 ) );
            gc->SetBrush( gc->CreateBrush( wxBrush( fill ) ) );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
            gc->DrawRoundedRectangle( 0.5, 0.5,
                                      std::max( 2.0, sz.x - 1.0 ),
                                      std::max( 2.0, sz.y - 1.0 ),
                                      static_cast<double>( FromDIP( 8 ) ) );
        }
    }
};

static std::filesystem::path ResolveJlcpcbCacheFilePath()
{
    try
    {
        const wxString dir = wxStandardPaths::Get().GetUserDataDir();
        if( !dir.IsEmpty() )
        {
            return std::filesystem::path( dir.ToStdWstring() ) / L"jlc_stackup_cache.json";
        }
    }
    catch( ... )
    {
    }
    return {};
}

lixteen::pcb::StackupSnapshot BuildSnapshotFromBoardStackupDescriptor( const BOARD_STACKUP& aBs,
                                                                      int                  aCuCount )
{
    lixteen::pcb::StackupSnapshot snap;
    snap.copper_layer_count = std::max( 2, aCuCount );
    snap.copper_layers.clear();
    snap.dielectrics.clear();

    struct IndexedDielectric
    {
        int                                   id = 0;
        lixteen::pcb::StackupDielectricLayer  dl;
    };
    std::vector<IndexedDielectric> diels;

    for( BOARD_STACKUP_ITEM* item : aBs.GetList() )
    {
        if( !item )
            continue;

        if( item->GetType() == BS_ITEM_TYPE_SOLDERMASK )
        {
            const double tMm = pcbIUScale.IUTomm( item->GetThickness( 0 ) );
            if( item->GetBrdLayerId() == B_Mask )
                snap.bottom_soldermask_mm = std::max( 0.0, tMm );
            else
                snap.top_soldermask_mm = std::max( 0.0, tMm );

            if( item->GetEpsilonR( 0 ) > 1.0 )
                snap.soldermask_er = item->GetEpsilonR( 0 );
        }
        else if( item->GetType() == BS_ITEM_TYPE_COPPER && item->IsEnabled() )
        {
            const PCB_LAYER_ID lid = item->GetBrdLayerId();
            int                cuIdx = -1;
            if( lid == F_Cu )
                cuIdx = 0;
            else if( lid == B_Cu )
                cuIdx = std::max( 1, snap.copper_layer_count - 1 );
            else if( lid >= In1_Cu && lid <= In30_Cu && ( lid - In1_Cu ) % 2 == 0 )
                cuIdx = 1 + ( lid - In1_Cu ) / 2;

            if( cuIdx >= 0 && cuIdx < snap.copper_layer_count )
            {
                lixteen::pcb::StackupCopperLayer cu;
                cu.copper_index = cuIdx;
                cu.layer_name   = std::string( item->GetLayerName().ToUTF8() );
                if( cu.layer_name.empty() )
                {
                    if( cuIdx == 0 )
                        cu.layer_name = "F.Cu";
                    else if( cuIdx == snap.copper_layer_count - 1 )
                        cu.layer_name = "B.Cu";
                    else
                        cu.layer_name = "In" + std::to_string( cuIdx ) + ".Cu";
                }
                const double tMm = pcbIUScale.IUTomm( item->GetThickness( 0 ) );
                cu.thickness_mm  = ( tMm > 0.0 ) ? tMm
                                                   : ( ( cuIdx == 0 || cuIdx == snap.copper_layer_count - 1 ) ? 0.035 : 0.0175 );
                snap.copper_layers.push_back( std::move( cu ) );
            }
        }
        else if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && item->IsEnabled() )
        {
            const int dId = item->GetDielectricLayerId();
            if( dId >= 1 && dId < snap.copper_layer_count )
            {
                double totalT      = 0.0;
                double seriesDenom = 0.0;
                for( int sub = 0; sub < item->GetSublayersCount(); ++sub )
                {
                    const double st = std::max( 0.0, pcbIUScale.IUTomm( item->GetThickness( sub ) ) );
                    const double er = std::max( 1.0, item->GetEpsilonR( sub ) );
                    totalT += st;
                    seriesDenom += st / er;
                }
                IndexedDielectric entry;
                entry.id              = dId;
                entry.dl.type_name    = ( item->GetTypeName() == KEY_CORE ) ? "core" : "prepreg";
                entry.dl.material     = std::string( item->GetMaterial( 0 ).ToUTF8() );
                entry.dl.thickness_mm = totalT;
                entry.dl.epsilon_r    = ( seriesDenom > 1e-9 ) ? ( totalT / seriesDenom ) : 4.2;
                entry.dl.loss_tangent = item->GetLossTangent( 0 );
                diels.push_back( std::move( entry ) );
            }
        }
    }

    std::sort( snap.copper_layers.begin(), snap.copper_layers.end(),
               []( const auto& a, const auto& b ) { return a.copper_index < b.copper_index; } );
    std::sort( diels.begin(), diels.end(),
               []( const auto& a, const auto& b ) { return a.id < b.id; } );

    for( auto& d : diels )
        snap.dielectrics.push_back( std::move( d.dl ) );

    snap.NormalizeDefaultIfEmpty( snap.copper_layer_count );
    return snap;
}
} // namespace


PANEL_SETUP_BOARD_STACKUP::PANEL_SETUP_BOARD_STACKUP( wxWindow* aParentWindow,
                                                      PCB_EDIT_FRAME* aFrame,
                                                      PANEL_SETUP_LAYERS* aPanelLayers,
                                                      PANEL_SETUP_BOARD_FINISH* aPanelFinish ):
        PANEL_SETUP_BOARD_STACKUP_BASE( aParentWindow ),
        m_delectricMatList( DIELECTRIC_SUBSTRATE_LIST::DL_MATERIAL_DIELECTRIC ),
        m_solderMaskMatList( DIELECTRIC_SUBSTRATE_LIST::DL_MATERIAL_SOLDERMASK ),
        m_silkscreenMatList( DIELECTRIC_SUBSTRATE_LIST::DL_MATERIAL_SILKSCREEN ),
        m_board( aFrame->GetBoard() ),
        m_frame( aFrame ),
        m_lastUnits( aFrame->GetUserUnits() )
{
    m_panelLayers = aPanelLayers;
    m_panelFinish = aPanelFinish;
    m_brdSettings = &m_board->GetDesignSettings();

    const wxFont ctrlFont = LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL );
    SetFont( ctrlFont );
    SetWindowStyleFlag( GetWindowStyleFlag() | wxCLIP_CHILDREN );
    if( m_panel1 )
    {
        m_panel1->SetFont( ctrlFont );
        m_panel1->SetWindowStyleFlag( m_panel1->GetWindowStyleFlag() | wxCLIP_CHILDREN );
    }
    if( m_scGridWin )
    {
        // Zero-row-HWND Virtual Stackup Canvas: hide the 9 wxFormBuilder static header widgets,
        // detach m_fgGridSizer, and render the entire 2..32-layer stackup table virtually on
        // m_scGridWin with a single pooled inline wxTextCtrl created lazily on cell click!
        for( wxWindow* hw : { static_cast<wxWindow*>( m_staticTextLayer ),
                              static_cast<wxWindow*>( m_staticTextLayerId ),
                              static_cast<wxWindow*>( m_staticTextType ),
                              static_cast<wxWindow*>( m_staticTextMaterial ),
                              static_cast<wxWindow*>( m_staticTextThickness ),
                              static_cast<wxWindow*>( m_bitmapLockThickness ),
                              static_cast<wxWindow*>( m_staticTextColor ),
                              static_cast<wxWindow*>( m_staticTextEpsilonR ),
                              static_cast<wxWindow*>( m_staticTextLossTg ) } )
        {
            if( hw )
                hw->Hide();
        }
        m_scGridWin->SetSizer( nullptr );
        m_fgGridSizer = nullptr;

        m_scGridWin->SetName( wxS( "LixteenSkipTheme" ) );
        m_scGridWin->SetFont( ctrlFont );
        m_scGridWin->SetBackgroundStyle( wxBG_STYLE_PAINT );
        m_scGridWin->SetWindowStyleFlag(
                ( m_scGridWin->GetWindowStyleFlag() | wxCLIP_CHILDREN | wxFULL_REPAINT_ON_RESIZE | wxVSCROLL | wxHSCROLL ) );
        m_scGridWin->SetScrollRate( FromDIP( 12 ), FromDIP( 14 ) );

        m_scGridWin->Bind( wxEVT_PAINT, &PANEL_SETUP_BOARD_STACKUP::onGridPaint, this );
        m_scGridWin->Bind( wxEVT_ERASE_BACKGROUND, []( wxEraseEvent& ) {} );
        m_scGridWin->Bind( wxEVT_LEFT_DOWN, &PANEL_SETUP_BOARD_STACKUP::onGridLeftDown, this );
        m_scGridWin->Bind( wxEVT_LEFT_DCLICK, &PANEL_SETUP_BOARD_STACKUP::onGridLeftDown, this );
        m_scGridWin->Bind( wxEVT_MOTION, &PANEL_SETUP_BOARD_STACKUP::onGridMotion, this );
        m_scGridWin->Bind( wxEVT_LEAVE_WINDOW, &PANEL_SETUP_BOARD_STACKUP::onGridLeave, this );
        m_scGridWin->Bind( wxEVT_SIZE, [this]( wxSizeEvent& aEvt ) {
            aEvt.Skip();
            commitInlineEditor( true );
            recomputeVirtualGridLayout();
            if( m_scGridWin )
                m_scGridWin->Refresh( false );
        } );
        auto onGridScroll = [this]( wxScrollWinEvent& aEvt ) {
            aEvt.Skip();
            commitInlineEditor( true );
            if( m_scGridWin )
                m_scGridWin->Refresh( false );
        };
        m_scGridWin->Bind( wxEVT_SCROLLWIN_TOP, onGridScroll );
        m_scGridWin->Bind( wxEVT_SCROLLWIN_BOTTOM, onGridScroll );
        m_scGridWin->Bind( wxEVT_SCROLLWIN_LINEUP, onGridScroll );
        m_scGridWin->Bind( wxEVT_SCROLLWIN_LINEDOWN, onGridScroll );
        m_scGridWin->Bind( wxEVT_SCROLLWIN_PAGEUP, onGridScroll );
        m_scGridWin->Bind( wxEVT_SCROLLWIN_PAGEDOWN, onGridScroll );
        m_scGridWin->Bind( wxEVT_SCROLLWIN_THUMBTRACK, onGridScroll );
        m_scGridWin->Bind( wxEVT_SCROLLWIN_THUMBRELEASE, onGridScroll );
        m_scGridWin->Bind( wxEVT_MOUSEWHEEL, [this]( wxMouseEvent& aEvt ) {
            aEvt.Skip();
            commitInlineEditor( true );
        } );
    }

    m_panel1->SetBorders( false, false, true, true );

    if( m_panelLayers )
        m_panelLayers->SetPhysicalStackupPanel( this );

    m_enabledLayers = m_board->GetEnabledLayers() & BOARD_STACKUP::StackupAllowedBrdLayers();

    m_colorSwatchesSize = wxSize( 14, 14 );
    m_colorIconsSize    = wxSize( 24, 14 );

    m_numericFieldsSize   = GetTextExtent( wxT( "X.XXXXXXX" ) );
    m_numericFieldsSize.x = std::max( m_numericFieldsSize.x, FromDIP( 68 ) );
    m_numericFieldsSize.y = FromDIP( 26 );

    m_numericTextCtrlSize   = GetTextExtent( wxT( "XXX.XXXXXXX mils" ) );
    m_numericTextCtrlSize.x = std::max( m_numericTextCtrlSize.x, FromDIP( 104 ) );
    m_numericTextCtrlSize.y = FromDIP( 26 );

    // Gives a minimal size of wxTextCtrl showing dimensions+units
    m_tcCTValue->SetMinSize( m_numericTextCtrlSize );

    // Prepare dielectric layer type: layer type keyword is "core" or "prepreg"
    m_core_prepreg_choice.Add( _( "芯板 (Core)" ) );
    m_core_prepreg_choice.Add( _( "半固化片 (PP)" ) );

    // Clarify native table labels into plain Chinese
    m_lblCopperLayers->SetLabel( _( "铜层数：" ) );
    if( m_choiceCopperLayers )
        m_choiceCopperLayers->SetMinSize( wxSize( FromDIP( 84 ), FromDIP( 28 ) ) );
    m_impedanceControlled->SetLabel( _( "需要受控阻抗制造" ) );
    m_buttonAddDielectricLayer->SetLabel( _( "新增介质层" ) );
    m_buttonRemoveDielectricLayer->SetLabel( _( "删除介质层" ) );
    m_staticTextCT->SetLabel( _( "估算总板厚：" ) );
    m_buttonAdjust->SetLabel( _( "按目标总板厚自动反推芯板..." ) );
    m_buttonExport->SetLabel( _( "复制层叠参数..." ) );

    for( wxButton* btn : { m_buttonAddDielectricLayer, m_buttonRemoveDielectricLayer,
                           m_buttonAdjust, m_buttonExport } )
    {
        if( !btn )
            continue;
        const int tw = btn->GetTextExtent( btn->GetLabel() ).x;
        btn->SetMinSize( wxSize( std::max( FromDIP( 88 ), tw + FromDIP( 24 ) ), FromDIP( 28 ) ) );
    }

    {
        wxWindowUpdateLocker buildLock( this );
        buildLayerStackPanel( true );
        synchronizeWithBoard( true );
        computeBoardThickness();
        buildJlcpcbGuidedCard();
        recomputeVirtualGridLayout();
    }
    notifyLiveStackupChanged();

    m_frame->Bind( EDA_EVT_UNITS_CHANGED, &PANEL_SETUP_BOARD_STACKUP::onUnitsChanged, this );
}

void PANEL_SETUP_BOARD_STACKUP::SetLayersPanel( PANEL_SETUP_LAYERS* aPanelLayers )
{
    m_panelLayers = aPanelLayers;
    if( m_panelLayers )
        m_panelLayers->SetPhysicalStackupPanel( this );
}


PANEL_SETUP_BOARD_STACKUP::~PANEL_SETUP_BOARD_STACKUP()
{
    disconnectEvents();
}


void PANEL_SETUP_BOARD_STACKUP::onUnitsChanged( wxCommandEvent& event )
{
    commitInlineEditor( true );

    EDA_UNITS    newUnits = m_frame->GetUserUnits();
    EDA_IU_SCALE scale    = m_frame->GetIuScale();

    if( m_tcCTValue )
    {
        wxString      str  = m_tcCTValue->GetValue();
        long long int temp = EDA_UNIT_UTILS::UI::ValueFromString( scale, m_lastUnits, str );
        str                = EDA_UNIT_UTILS::UI::StringFromValue( scale, newUnits, temp, true );
        m_tcCTValue->ChangeValue( str );
    }

    m_lastUnits = newUnits;
    updateJlcpcbSummaryLabel();
    if( m_scGridWin )
        m_scGridWin->Refresh( false );

    event.Skip();
}


void PANEL_SETUP_BOARD_STACKUP::onCopperLayersSelCount( wxCommandEvent& event )
{
    commitInlineEditor( true );
    int oldBoardWidth = static_cast<int>( m_frame->ValueFromString( m_tcCTValue->GetValue() ) );
    updateCopperLayerCount();
    showOnlyActiveLayers();
    updateIconColor();
    setDefaultLayerWidths( oldBoardWidth );
    computeBoardThickness();
    m_activePresetId = "CUSTOM";
    selectJlcLayerCount( 0 );
    updateJlcpcbSummaryLabel();
    notifyLiveStackupChanged();
    if( m_onStackupChangedCb )
        m_onStackupChangedCb();
    if( m_scGridWin )
        m_scGridWin->Refresh( false );
    Layout();
}


void PANEL_SETUP_BOARD_STACKUP::onAdjustDielectricThickness( wxCommandEvent& event )
{
    commitInlineEditor( true );

    // The list of items that can be modified:
    std::vector<BOARD_STACKUP_ROW_UI_ITEM*> items_candidate;

    // Some dielectric layers can have a locked thickness, so calculate the min acceptable thickness
    int min_thickness = 0;

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_item.m_Item;

        if( !item->IsThicknessEditable() || !ui_item.m_isEnabled )
            continue;

        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && !item->IsThicknessLocked( ui_item.m_SubItem ) )
        {
            items_candidate.push_back( &ui_item );
            continue;
        }

        min_thickness += item->GetThickness( ui_item.m_SubItem );
    }

    wxString title;
    if( min_thickness == 0 )
    {
        title.Printf( _( "Enter board thickness in %s:" ),
                      EDA_UNIT_UTILS::GetText( m_frame->GetUserUnits() ).Trim( false ) );
    }
    else
    {
        title.Printf( _( "Enter expected board thickness (min value %s):" ),
                      m_frame->StringFromValue( min_thickness, true ) );
    }

    wxTextEntryDialog dlg( this, title, _( "Adjust Unlocked Dielectric Layers" ) );

    if( dlg.ShowModal() != wxID_OK )
        return;

    int iu_thickness = m_frame->ValueFromString( dlg.GetValue() );

    if( iu_thickness < min_thickness )
    {
        wxMessageBox( wxString::Format( _( "Value too small (min value %s)." ),
                                        m_frame->StringFromValue( min_thickness, true ) ) );
        return;
    }

    if( !items_candidate.empty() )
        setDefaultLayerWidths( iu_thickness );
    else
        wxMessageBox( _( "All dielectric  thickness layers are locked" ) );

    computeBoardThickness();
    notifyLiveStackupChanged();
    if( m_onStackupChangedCb )
        m_onStackupChangedCb();
    if( m_scGridWin )
        m_scGridWin->Refresh( false );
}


void PANEL_SETUP_BOARD_STACKUP::disconnectEvents()
{
    m_controlItemsList.clear();
}


void PANEL_SETUP_BOARD_STACKUP::onAddDielectricLayer( wxCommandEvent& event )
{
    commitInlineEditor( true );

    wxArrayString headers;
    headers.Add( _( "Layers" ) );

    std::vector<wxArrayString> d_list;
    std::vector<int>           rows;
    int                        row = -1;

    for( BOARD_STACKUP_ROW_UI_ITEM& item : m_rowUiItemsList )
    {
        row++;

        if( !item.m_isEnabled )
            continue;

        BOARD_STACKUP_ITEM* brd_stackup_item = item.m_Item;

        if( brd_stackup_item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
        {
            wxArrayString d_item;

            if( brd_stackup_item->GetSublayersCount() > 1 )
            {
                d_item.Add( wxString::Format( _( "Layer '%s' (sublayer %d/%d)" ),
                                              brd_stackup_item->FormatDielectricLayerName(),
                                              item.m_SubItem + 1,
                                              brd_stackup_item->GetSublayersCount() ) );
            }
            else
            {
                d_item.Add( brd_stackup_item->FormatDielectricLayerName() );
            }

            d_list.emplace_back( d_item );
            rows.push_back( row );
        }
    }

    EDA_LIST_DIALOG dlg( PAGED_DIALOG::GetDialog( this ), _( "Add Dielectric Layer" ),
                         headers, d_list, wxEmptyString,
                         false /* do not sort the list: it is **expected** in stackup order */ );
    dlg.SetListLabel( _( "Select layer to add:" ) );
    dlg.HideFilter();

    if( dlg.ShowModal() == wxID_OK && dlg.GetSelection() >= 0 )
    {
        row = rows[dlg.GetSelection()];

        BOARD_STACKUP_ITEM* brd_stackup_item = m_rowUiItemsList[row].m_Item;
        int                 new_sublayer     = m_rowUiItemsList[row].m_SubItem;

        brd_stackup_item->AddDielectricPrms( new_sublayer + 1 );

        rebuildLayerStackPanel();
        computeBoardThickness();
        notifyLiveStackupChanged();
    }
}


void PANEL_SETUP_BOARD_STACKUP::onRemoveDielectricLayer( wxCommandEvent& event )
{
    commitInlineEditor( true );

    wxArrayString headers;
    headers.Add( _( "Layers" ) );

    std::vector<wxArrayString> d_list;
    std::vector<int>           rows;

    for( size_t rIdx = 0; rIdx < m_rowUiItemsList.size(); ++rIdx )
    {
        const BOARD_STACKUP_ROW_UI_ITEM& rowUi = m_rowUiItemsList[rIdx];
        BOARD_STACKUP_ITEM*              item  = rowUi.m_Item;
        if( !rowUi.m_isEnabled || !item || item->GetType() != BS_ITEM_TYPE_DIELECTRIC
            || item->GetSublayersCount() <= 1 )
        {
            continue;
        }

        wxArrayString d_item;
        d_item.Add( wxString::Format( _( "Layer '%s' sublayer %d/%d" ),
                                      item->FormatDielectricLayerName(),
                                      rowUi.m_SubItem + 1,
                                      item->GetSublayersCount() ) );
        d_list.emplace_back( d_item );
        rows.push_back( static_cast<int>( rIdx ) );
    }

    EDA_LIST_DIALOG dlg( PAGED_DIALOG::GetDialog( this ), _( "Remove Dielectric Layer" ),
                         headers, d_list, wxEmptyString,
                         false /* do not sort the list: it is **expected** in stackup order */ );
    dlg.SetListLabel( _( "Select layer to remove:" ) );
    dlg.HideFilter();

    if( dlg.ShowModal() == wxID_OK && dlg.GetSelection() >= 0 )
    {
        const int           row              = rows[dlg.GetSelection()];
        BOARD_STACKUP_ITEM* brd_stackup_item = m_rowUiItemsList[row].m_Item;
        int                 sublayer         = m_rowUiItemsList[row].m_SubItem;

        brd_stackup_item->RemoveDielectricPrms( sublayer );

        rebuildLayerStackPanel();
        computeBoardThickness();
        notifyLiveStackupChanged();
    }
}


void PANEL_SETUP_BOARD_STACKUP::onRemoveDielUI( wxUpdateUIEvent& event )
{
    for( BOARD_STACKUP_ITEM* item : m_stackup.GetList() )
    {
        if( !item->IsEnabled() || item->GetType() != BS_ITEM_TYPE_DIELECTRIC )
            continue;

        if( item->GetSublayersCount() > 1 )
        {
            event.Enable( true );
            return;
        }
    }

    event.Enable( false );
}


void PANEL_SETUP_BOARD_STACKUP::onExportToClipboard( wxCommandEvent& event )
{
    if( !transferDataFromUIToStackup() )
        return;

    if( m_panelFinish )
        m_panelFinish->TransferDataFromWindow( m_stackup );

    wxString report = BuildStackupReport( m_stackup, m_frame->GetUserUnits() );

    wxLogNull doNotLog;
    if( wxTheClipboard->Open() )
    {
        wxTheClipboard->SetData( new wxTextDataObject( report ) );
        wxTheClipboard->Flush();
        wxTheClipboard->Close();
    }
}


wxColor PANEL_SETUP_BOARD_STACKUP::GetSelectedColor( int aRow ) const
{
    if( aRow < 0 || aRow >= static_cast<int>( m_rowUiItemsList.size() ) )
        return wxColor( 120, 120, 120 );

    const BOARD_STACKUP_ROW_UI_ITEM& row  = m_rowUiItemsList[aRow];
    const BOARD_STACKUP_ITEM*        item = row.m_Item;
    if( !item )
        return wxColor( 120, 120, 120 );

    const int idx = row.m_ColorSelectionIdx;
    if( IsCustomColorIdx( item->GetType(), idx ) )
        return row.m_UserColor.ToColour();

    return GetStandardColor( item->GetType(), idx ).ToColour();
}


void PANEL_SETUP_BOARD_STACKUP::setDefaultLayerWidths( int targetThickness )
{
    commitInlineEditor( true );

    const int prePregDefaultThickness = pcbIUScale.mmToIU( 0.1 );
    const int copperLayerCount        = GetCopperLayerCount();
    wxASSERT( copperLayerCount % 2 == 0 );

    const int dielectricLayerCount = copperLayerCount - 1;
    int       coreLayerCount       = copperLayerCount / 2 - 1;
    wxASSERT( dielectricLayerCount > 0 );

    bool currentLayerIsCore = false;
    if( copperLayerCount == 2 )
    {
        coreLayerCount     = 1;
        currentLayerIsCore = true;
    }
    wxASSERT( coreLayerCount > 0 );

    const int prePregLayerCount      = dielectricLayerCount - coreLayerCount;
    int       totalWidthOfFixedItems = 0;

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_item.m_Item;
        if( !item || !item->IsThicknessEditable() || !ui_item.m_isEnabled )
            continue;

        const bool isSecondaryDielectric =
                ( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && ui_item.m_SubItem > 0 );
        const bool isLockedDielectric =
                ( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && item->IsThicknessLocked( ui_item.m_SubItem ) );

        if( isSecondaryDielectric
            || item->GetType() == BS_ITEM_TYPE_SOLDERMASK
            || item->GetType() == BS_ITEM_TYPE_COPPER
            || isLockedDielectric )
        {
            totalWidthOfFixedItems += item->GetThickness( ui_item.m_SubItem );
        }
    }

    int remainingWidth   = targetThickness - totalWidthOfFixedItems - ( prePregDefaultThickness * prePregLayerCount );
    int prePregThickness = prePregDefaultThickness;
    int coreThickness    = remainingWidth / coreLayerCount;

    if( coreThickness < prePregThickness )
    {
        remainingWidth   = targetThickness - totalWidthOfFixedItems;
        prePregThickness = coreThickness = std::max( 0, remainingWidth / dielectricLayerCount );
    }

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_item.m_Item;
        if( !item || item->GetType() != BS_ITEM_TYPE_DIELECTRIC || !ui_item.m_isEnabled )
            continue;

        if( ui_item.m_SubItem > 0 )
            continue;

        if( item->IsThicknessLocked( ui_item.m_SubItem ) )
        {
            currentLayerIsCore = !currentLayerIsCore;
            continue;
        }

        const int layerThickness = currentLayerIsCore ? coreThickness : prePregThickness;
        item->SetTypeName( currentLayerIsCore ? KEY_CORE : KEY_PREPREG );
        item->SetThickness( layerThickness, ui_item.m_SubItem );

        currentLayerIsCore = !currentLayerIsCore;
    }

    if( m_scGridWin )
        m_scGridWin->Refresh( false );
}


int PANEL_SETUP_BOARD_STACKUP::computeBoardThickness()
{
    int thickness = 0;

    for( const BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        const BOARD_STACKUP_ITEM* item = ui_item.m_Item;
        if( !item || !item->IsThicknessEditable() || !ui_item.m_isEnabled )
            continue;

        thickness += item->GetThickness( ui_item.m_SubItem );
    }

    const wxString thicknessStr = m_frame->StringFromValue( thickness, true );
    if( m_tcCTValue )
        m_tcCTValue->ChangeValue( thicknessStr );

    return thickness;
}


int PANEL_SETUP_BOARD_STACKUP::GetCopperLayerCount() const
{
    return ( m_choiceCopperLayers->GetSelection() + 1 ) * 2;
}


void PANEL_SETUP_BOARD_STACKUP::updateCopperLayerCount()
{
    const int copperCount = GetCopperLayerCount();
    wxASSERT( copperCount >= 2 );

    m_enabledLayers.ClearCopperLayers();
    m_enabledLayers |= LSET::AllCuMask( copperCount );
}


void PANEL_SETUP_BOARD_STACKUP::synchronizeWithBoard( bool aFullSync )
{
    commitInlineEditor( false );

    const BOARD_STACKUP& brd_stackup = m_brdSettings->GetStackupDescriptor();

    if( aFullSync )
    {
        m_choiceCopperLayers->SetSelection( ( m_board->GetCopperLayerCount() / 2 ) - 1 );
        m_impedanceControlled->SetValue( brd_stackup.m_HasDielectricConstrains );
    }

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_row_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item     = ui_row_item.m_Item;
        const int           sub_item = ui_row_item.m_SubItem;
        if( !item )
            continue;

        if( item->GetType() != BS_ITEM_TYPE_DIELECTRIC && item->GetBrdLayerId() != UNDEFINED_LAYER )
            item->SetLayerName( m_board->GetLayerName( item->GetBrdLayerId() ) );

        if( item->IsColorEditable() )
        {
            int            selected = 0;
            const wxString colStr   = item->GetColor( sub_item );
            if( colStr.StartsWith( wxT( "#" ) ) )
            {
                ui_row_item.m_UserColor = COLOR4D( colStr );
                selected                = GetColorUserDefinedListIdx( item->GetType() );
            }
            else
            {
                ui_row_item.m_UserColor = GetDefaultUserColor( item->GetType() );
                for( size_t ii = 0; ii < GetStandardColors( item->GetType() ).size(); ++ii )
                {
                    if( GetStandardColorName( item->GetType(), ii ) == colStr )
                    {
                        selected = static_cast<int>( ii );
                        break;
                    }
                }
            }
            ui_row_item.m_ColorSelectionIdx = selected;
        }
    }

    showOnlyActiveLayers();
    updateIconColor();
}


void PANEL_SETUP_BOARD_STACKUP::showOnlyActiveLayers()
{
    commitInlineEditor( false );

    LSET      copperMask        = m_enabledLayers & ( LSET::ExternalCuMask() | LSET::InternalCuMask() );
    const int copperLayersCount = copperMask.count();

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_row_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_row_item.m_Item;
        if( !item )
            continue;

        bool show_item = false;
        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
            show_item = item->GetDielectricLayerId() < copperLayersCount;
        else
            show_item = m_enabledLayers[item->GetBrdLayerId()];

        item->SetEnabled( show_item );
        ui_row_item.m_isEnabled = show_item;
    }

    m_hoverGridRow  = -1;
    m_hoverGridZone = 0;
    recomputeVirtualGridLayout();
    if( m_scGridWin )
        m_scGridWin->Refresh( false );
}


wxControl* PANEL_SETUP_BOARD_STACKUP::addSpacer( int /*aPos*/ )
{
    return nullptr;
}


void PANEL_SETUP_BOARD_STACKUP::lazyBuildRowUI( BOARD_STACKUP_ROW_UI_ITEM& /*ui_row_item*/,
                                                int /*aPos*/ )
{
    // Virtualized: rows are rendered directly on m_scGridWin without per-row child HWNDs.
}


void PANEL_SETUP_BOARD_STACKUP::rebuildLayerStackPanel( bool aRelinkItems )
{
    commitInlineEditor( false );
    disconnectEvents();
    m_rowUiItemsList.clear();

    buildLayerStackPanel( false, aRelinkItems );
    synchronizeWithBoard( false );
    recomputeVirtualGridLayout();
    if( m_scGridWin )
        m_scGridWin->Refresh( false );
}


void PANEL_SETUP_BOARD_STACKUP::buildLayerStackPanel( bool aCreateInitialStackup,
                                                      bool aRelinkStackup )
{
    if( aCreateInitialStackup || aRelinkStackup )
    {
        if( aCreateInitialStackup )
            m_stackup.BuildDefaultStackupList( nullptr, m_brdSettings->GetCopperLayerCount() );

        const BOARD_STACKUP& brd_stackup = m_brdSettings->GetStackupDescriptor();

        for( BOARD_STACKUP_ITEM* item : m_stackup.GetList() )
        {
            for( BOARD_STACKUP_ITEM* board_item : brd_stackup.GetList() )
            {
                if( item->GetBrdLayerId() != UNDEFINED_LAYER )
                {
                    if( item->GetBrdLayerId() == board_item->GetBrdLayerId() )
                    {
                        *item = *board_item;
                        break;
                    }
                }
                else
                {
                    if( board_item->GetBrdLayerId() != UNDEFINED_LAYER )
                        continue;

                    if( item->GetDielectricLayerId() == board_item->GetDielectricLayerId() )
                    {
                        *item = *board_item;
                        break;
                    }
                }
            }
        }
    }

    int row = 0;
    for( BOARD_STACKUP_ITEM* item : m_stackup.GetList() )
    {
        for( int sub_idx = 0; sub_idx < item->GetSublayersCount(); sub_idx++ )
        {
            m_rowUiItemsList.emplace_back( item, sub_idx, row );
            row++;
        }
    }
}


bool PANEL_SETUP_BOARD_STACKUP::transferDataFromUIToStackup()
{
    if( !commitInlineEditor( true ) )
        return false;

    wxString error_msg;
    bool     success = true;

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        if( !ui_item.m_isEnabled || !ui_item.m_Item )
            continue;

        BOARD_STACKUP_ITEM* item     = ui_item.m_Item;
        const int           sub_item = ui_item.m_SubItem;

        while( item->GetSublayersCount() <= sub_item )
            item->AddDielectricPrms( item->GetSublayersCount() );

        if( sub_item == 0 && item->GetType() != BS_ITEM_TYPE_DIELECTRIC && item->GetBrdLayerId() != UNDEFINED_LAYER )
            item->SetLayerName( m_board->GetLayerName( item->GetBrdLayerId() ) );

        if( item->HasEpsilonRValue() && item->GetEpsilonR( sub_item ) < 0.0 )
        {
            success = false;
            error_msg << _( "Incorrect value for Epsilon R (Epsilon R must be positive or null if not used)" );
        }

        if( item->HasLossTangentValue() && item->GetLossTangent( sub_item ) < 0.0 )
        {
            success = false;
            if( !error_msg.IsEmpty() )
                error_msg << wxT( "\n" );
            error_msg << _( "Incorrect value for Loss tg (Loss tg must be positive or null if not used)" );
        }

        if( item->IsMaterialEditable() && !IsPrmSpecified( item->GetMaterial( sub_item ) ) )
            item->SetMaterial( NotSpecifiedPrm(), sub_item );

        if( item->IsThicknessEditable() && item->GetThickness( sub_item ) < 0 )
        {
            success = false;
            if( !error_msg.IsEmpty() )
                error_msg << wxT( "\n" );
            error_msg << _( "A layer thickness is < 0. Fix it" );
        }

        if( item->IsColorEditable() )
        {
            const int idx = ui_item.m_ColorSelectionIdx;
            if( IsCustomColorIdx( item->GetType(), idx ) )
                item->SetColor( ui_item.m_UserColor.ToHexString(), sub_item );
            else
                item->SetColor( GetStandardColorName( item->GetType(), idx ), sub_item );
        }
    }

    if( !success )
    {
        wxMessageBox( error_msg, _( "Errors" ) );
        return false;
    }

    m_stackup.m_HasDielectricConstrains = m_impedanceControlled->GetValue();
    return true;
}


bool PANEL_SETUP_BOARD_STACKUP::TransferDataFromWindow()
{
    if( !transferDataFromUIToStackup() )
        return false;

    BOARD_STACKUP&   brd_stackup = m_brdSettings->GetStackupDescriptor();
    STRING_FORMATTER old_stackup;

    LOCALE_IO dummy;
    brd_stackup.FormatBoardStackup( &old_stackup, m_board );

    brd_stackup.RemoveAll();

    for( BOARD_STACKUP_ITEM* item : m_stackup.GetList() )
    {
        if( item->IsEnabled() )
            brd_stackup.Add( new BOARD_STACKUP_ITEM( *item ) );
    }

    STRING_FORMATTER new_stackup;
    brd_stackup.FormatBoardStackup( &new_stackup, m_board );

    bool modified  = old_stackup.GetString() != new_stackup.GetString();
    int  thickness = brd_stackup.BuildBoardThicknessFromStackup();

    if( m_brdSettings->GetBoardThickness() != thickness )
    {
        m_brdSettings->SetBoardThickness( thickness );
        modified = true;
    }

    if( brd_stackup.m_HasDielectricConstrains != m_impedanceControlled->GetValue() )
    {
        brd_stackup.m_HasDielectricConstrains = m_impedanceControlled->GetValue();
        modified                              = true;
    }

    if( !m_brdSettings->m_HasStackup )
    {
        m_brdSettings->m_HasStackup = true;
        modified                    = true;
    }

    if( modified )
        m_frame->OnModify();

    if( m_frame && !m_frame->Prj().IsNullProject() )
    {
        const std::filesystem::path cfgPath =
                LixteenResolveProjectImpedanceJsonPath( m_frame->Prj().GetProjectFullName() );
        if( !cfgPath.empty() )
        {
            lixteen::pcb::ProjectImpedanceConfig cfg;
            (void)lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, cfg );
            cfg.active_stackup_preset_id =
                    ( !m_activePresetId.empty() && m_activePresetId != "CUSTOM" )
                            ? m_activePresetId
                            : lixteen::pcb::MatchClosestJlcpcbPresetId( BuildCurrentStackupSnapshot() );
            (void)lixteen::pcb::SaveProjectImpedanceConfig( cfgPath, cfg );
        }
    }

    notifyLiveStackupChanged();
    return true;
}


void PANEL_SETUP_BOARD_STACKUP::ImportSettingsFrom( BOARD* aBoard )
{
    commitInlineEditor( false );

    BOARD* savedBrd = m_board;
    m_board         = aBoard;

    BOARD_DESIGN_SETTINGS* savedSettings = m_brdSettings;
    m_brdSettings                        = &aBoard->GetDesignSettings();

    m_enabledLayers = m_board->GetEnabledLayers() & BOARD_STACKUP::StackupAllowedBrdLayers();

    rebuildLayerStackPanel( true );
    synchronizeWithBoard( true );
    computeBoardThickness();

    m_brdSettings = savedSettings;
    m_board       = savedBrd;
}


void PANEL_SETUP_BOARD_STACKUP::OnLayersOptionsChanged( const LSET& /*aNewLayerSet*/ )
{
    if( !m_panelLayers || !m_panelLayers->IsInitialized() )
        return;

    LSET layersList = m_panelLayers->GetUILayerMask() & BOARD_STACKUP::StackupAllowedBrdLayers();

    if( m_enabledLayers != layersList )
    {
        m_enabledLayers = layersList;
        synchronizeWithBoard( false );
        Layout();
        Refresh( false );
    }
}


void PANEL_SETUP_BOARD_STACKUP::onColorSelected( wxCommandEvent& event )
{
    const int idx = event.GetSelection();
    const int row = event.GetId() - ID_ITEM_COLOR;
    if( row < 0 || row >= static_cast<int>( m_rowUiItemsList.size() ) )
        return;

    BOARD_STACKUP_ITEM* item = m_rowUiItemsList[row].m_Item;
    if( !item )
        return;

    if( IsCustomColorIdx( item->GetType(), idx ) )
    {
        DIALOG_COLOR_PICKER dlg( this, m_rowUiItemsList[row].m_UserColor, true, nullptr,
                                 GetDefaultUserColor( item->GetType() ) );
        if( dlg.ShowModal() == wxID_OK )
        {
            m_rowUiItemsList[row].m_UserColor         = dlg.GetColor();
            m_rowUiItemsList[row].m_ColorSelectionIdx = idx;
            item->SetColor( m_rowUiItemsList[row].m_UserColor.ToHexString(), m_rowUiItemsList[row].m_SubItem );
        }
    }
    else
    {
        m_rowUiItemsList[row].m_ColorSelectionIdx = idx;
        item->SetColor( GetStandardColorName( item->GetType(), idx ), m_rowUiItemsList[row].m_SubItem );
    }

    updateIconColor( row );
}


void PANEL_SETUP_BOARD_STACKUP::openMaterialPickerForRow( int aRow )
{
    if( aRow < 0 || aRow >= static_cast<int>( m_rowUiItemsList.size() ) )
        return;
    if( !transferDataFromUIToStackup() )
        return;

    for( BOARD_STACKUP_ITEM* item : m_stackup.GetList() )
    {
        DIELECTRIC_SUBSTRATE_LIST* mat_list = nullptr;
        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
            mat_list = &m_delectricMatList;
        else if( item->GetType() == BS_ITEM_TYPE_SOLDERMASK )
            mat_list = &m_solderMaskMatList;
        else if( item->GetType() == BS_ITEM_TYPE_SILKSCREEN )
            mat_list = &m_silkscreenMatList;
        else
            continue;

        for( int ii = 0; ii < item->GetSublayersCount(); ii++ )
        {
            int idx = mat_list->FindSubstrate( item->GetMaterial( ii ),
                                               item->GetEpsilonR( ii ),
                                               item->GetLossTangent( ii ) );
            if( idx < 0 && !item->GetMaterial().IsEmpty() )
            {
                DIELECTRIC_SUBSTRATE new_mat;
                new_mat.m_Name        = item->GetMaterial( ii );
                new_mat.m_EpsilonR    = item->GetEpsilonR( ii );
                new_mat.m_LossTangent = item->GetLossTangent( ii );
                mat_list->AppendSubstrate( new_mat );
            }
        }
    }

    BOARD_STACKUP_ITEM*        item          = m_rowUiItemsList[aRow].m_Item;
    const int                  sub_item      = m_rowUiItemsList[aRow].m_SubItem;
    DIELECTRIC_SUBSTRATE_LIST* item_mat_list = nullptr;
    if( !item )
        return;

    switch( item->GetType() )
    {
    case BS_ITEM_TYPE_DIELECTRIC: item_mat_list = &m_delectricMatList;  break;
    case BS_ITEM_TYPE_SOLDERMASK: item_mat_list = &m_solderMaskMatList; break;
    case BS_ITEM_TYPE_SILKSCREEN: item_mat_list = &m_silkscreenMatList; break;
    default:                      item_mat_list = nullptr;              break;
    }

    wxCHECK( item_mat_list, /* void */ );

    DIALOG_DIELECTRIC_MATERIAL dlg( this, *item_mat_list );
    if( dlg.ShowModal() != wxID_OK )
        return;

    DIELECTRIC_SUBSTRATE substrate = dlg.GetSelectedSubstrate();
    if( substrate.m_Name.IsEmpty() )
        return;

    item->SetMaterial( substrate.m_Name, sub_item );
    item->SetEpsilonR( substrate.m_EpsilonR, sub_item );
    item->SetLossTangent( substrate.m_LossTangent, sub_item );

    if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && !item->GetColor( sub_item ).StartsWith( "#" ) )
    {
        if( substrate.m_Name.IsSameAs( "PTFE" ) || substrate.m_Name.IsSameAs( "Teflon" ) )
            item->SetColor( "PTFE natural", sub_item );
        else if( substrate.m_Name.IsSameAs( "Polyimide" ) || substrate.m_Name.IsSameAs( "Kapton" ) )
            item->SetColor( "Polyimide", sub_item );
        else if( substrate.m_Name.IsSameAs( "Al" ) )
            item->SetColor( "Aluminum", sub_item );
        else
            item->SetColor( "FR4 natural", sub_item );

        for( size_t ii = 0; ii < GetStandardColors( item->GetType() ).size(); ii++ )
        {
            if( GetStandardColorName( item->GetType(), ii ) == item->GetColor( sub_item ) )
            {
                m_rowUiItemsList[aRow].m_ColorSelectionIdx = static_cast<int>( ii );
                break;
            }
        }
    }

    m_activePresetId = "CUSTOM";
    updateJlcpcbSummaryLabel();
    notifyLiveStackupChanged();
    if( m_onStackupChangedCb )
        m_onStackupChangedCb();
    if( m_scGridWin )
        m_scGridWin->Refresh( false );
}


void PANEL_SETUP_BOARD_STACKUP::onMaterialChange( wxCommandEvent& event )
{
    openMaterialPickerForRow( event.GetId() - ID_ITEM_MATERIAL );
}


void PANEL_SETUP_BOARD_STACKUP::onThicknessChange( wxCommandEvent& event )
{
    const int row = event.GetId() - ID_ITEM_THICKNESS;
    if( row < 0 || row >= static_cast<int>( m_rowUiItemsList.size() ) )
        return;

    BOARD_STACKUP_ITEM* item = GetStackupItem( row );
    const int           idx  = GetSublayerId( row );
    if( item )
        item->SetThickness( m_frame->ValueFromString( event.GetString() ), idx );

    computeBoardThickness();
    notifyLiveStackupChanged();
}


BOARD_STACKUP_ITEM* PANEL_SETUP_BOARD_STACKUP::GetStackupItem( int aRow )
{
    return m_rowUiItemsList[aRow].m_Item;
}


int PANEL_SETUP_BOARD_STACKUP::GetSublayerId( int aRow )
{
    return m_rowUiItemsList[aRow].m_SubItem;
}


wxColor PANEL_SETUP_BOARD_STACKUP::getColorIconItem( int aRow )
{
    BOARD_STACKUP_ITEM* st_item = dynamic_cast<BOARD_STACKUP_ITEM*>( GetStackupItem( aRow ) );
    wxASSERT( st_item );
    wxColor color( 120, 120, 120 );

    if( !st_item )
        return color;

    switch( st_item->GetType() )
    {
    case BS_ITEM_TYPE_COPPER:      color = copperColor;              break;
    case BS_ITEM_TYPE_DIELECTRIC:  color = dielectricColor;          break;
    case BS_ITEM_TYPE_SOLDERMASK:  color = GetSelectedColor( aRow ); break;
    case BS_ITEM_TYPE_SILKSCREEN:  color = GetSelectedColor( aRow ); break;
    case BS_ITEM_TYPE_SOLDERPASTE: color = pasteColor;               break;
    default:
    case BS_ITEM_TYPE_UNDEFINED:
        break;
    }

    return color;
}


void PANEL_SETUP_BOARD_STACKUP::updateIconColor( int /*aRow*/ )
{
    if( m_scGridWin )
        m_scGridWin->Refresh( false );
}


wxBitmapComboBox* PANEL_SETUP_BOARD_STACKUP::createColorBox( BOARD_STACKUP_ITEM* /*aStackupItem*/,
                                                             int /*aRow*/ )
{
    return nullptr;
}


wxString PANEL_SETUP_BOARD_STACKUP::formatRowLayerName( const BOARD_STACKUP_ROW_UI_ITEM& aRow ) const
{
    const BOARD_STACKUP_ITEM* item = aRow.m_Item;
    if( !item )
        return wxEmptyString;

    if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
    {
        wxString lname = item->FormatDielectricLayerName();
        if( item->GetSublayersCount() > 1 )
            lname << wxT( " (" ) << ( aRow.m_SubItem + 1 ) << wxT( "/" ) << item->GetSublayersCount() << wxT( ")" );
        return lname;
    }

    return item->GetLayerName();
}


wxString PANEL_SETUP_BOARD_STACKUP::formatRowTypeLabel( const BOARD_STACKUP_ROW_UI_ITEM& aRow ) const
{
    const BOARD_STACKUP_ITEM* item = aRow.m_Item;
    if( !item )
        return wxEmptyString;

    if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
    {
        if( aRow.m_SubItem > 0 )
            return wxEmptyString;
        return ( item->GetTypeName() == KEY_CORE ) ? _( "芯板 (Core)" ) : _( "半固化片 (PP)" );
    }

    if( item->GetTypeName() == KEY_COPPER )
        return _( "Copper" );
    return wxGetTranslation( item->GetTypeName() );
}


wxString PANEL_SETUP_BOARD_STACKUP::formatRowColorLabel( int aRow ) const
{
    if( aRow < 0 || aRow >= static_cast<int>( m_rowUiItemsList.size() ) )
        return wxEmptyString;

    const BOARD_STACKUP_ROW_UI_ITEM& row  = m_rowUiItemsList[aRow];
    const BOARD_STACKUP_ITEM*        item = row.m_Item;
    if( !item || !item->IsColorEditable() )
        return wxEmptyString;

    const int idx = row.m_ColorSelectionIdx;
    if( IsCustomColorIdx( item->GetType(), idx ) )
        return row.m_UserColor.ToHexString();

    const size_t stdCount = GetStandardColors( item->GetType() ).size();
    if( idx >= 0 && static_cast<size_t>( idx ) < stdCount )
        return wxGetTranslation( GetStandardColorName( item->GetType(), static_cast<size_t>( idx ) ) );
    return wxEmptyString;
}


void PANEL_SETUP_BOARD_STACKUP::recomputeVirtualGridLayout()
{
    if( !m_scGridWin )
        return;

    const int clientW = std::max( FromDIP( 640 ), m_scGridWin->GetClientSize().x );
    const int clientH = std::max( FromDIP( 180 ), m_scGridWin->GetClientSize().y );

    const int padX   = FromDIP( 8 );
    const int colGap = FromDIP( 6 );
    const int hdrH   = FromDIP( LixteenScaleUiDip( 32 ) );
    const int rowH   = FromDIP( LixteenScaleUiDip( 30 ) );
    const int rowGap = FromDIP( 3 );
    const int cellH  = FromDIP( LixteenScaleUiDip( 25 ) );
    const int cellDy = ( rowH - cellH ) / 2;

    int wSwatch = FromDIP( 28 );
    int wName   = FromDIP( 104 );
    int wType   = FromDIP( 118 );
    int wMat    = FromDIP( 142 );
    int wThick  = FromDIP( 104 );
    int wLock   = FromDIP( 30 );
    int wColor  = FromDIP( 126 );
    int wEps    = FromDIP( 78 );
    int wLoss   = FromDIP( 78 );

    const int baseTotalW = padX * 2 + colGap * 8
                           + wSwatch + wName + wType + wMat + wThick + wLock + wColor + wEps + wLoss;
    if( clientW > baseTotalW )
    {
        const int extra = clientW - baseTotalW;
        wName += extra * 25 / 100;
        wMat += extra * 30 / 100;
        wColor += extra * 25 / 100;
        wThick += extra - ( extra * 25 / 100 ) - ( extra * 30 / 100 ) - ( extra * 25 / 100 );
    }
    const int tableW = std::max( clientW, baseTotalW );

    const int xSwatch = padX;
    const int xName   = xSwatch + wSwatch + colGap;
    const int xType   = xName + wName + colGap;
    const int xMat    = xType + wType + colGap;
    const int xThick  = xMat + wMat + colGap;
    const int xLock   = xThick + wThick + colGap;
    const int xColor  = xLock + wLock + colGap;
    const int xEps    = xColor + wColor + colGap;
    const int xLoss   = xEps + wEps + colGap;

    const int matBtnW = FromDIP( 25 );
    const int matTxtW = std::max( FromDIP( 54 ), wMat - matBtnW - FromDIP( 4 ) );

    int curY = hdrH + FromDIP( 4 );
    for( auto& row : m_rowUiItemsList )
    {
        if( !row.m_isEnabled || !row.m_Item )
        {
            row.m_RowRect       = wxRect();
            row.m_TypeCellRect  = wxRect();
            row.m_MatTextRect   = wxRect();
            row.m_MatBtnRect    = wxRect();
            row.m_ThickCellRect = wxRect();
            row.m_LockCellRect  = wxRect();
            row.m_ColorCellRect = wxRect();
            row.m_EpsCellRect   = wxRect();
            row.m_LossCellRect  = wxRect();
            continue;
        }

        BOARD_STACKUP_ITEM* item = row.m_Item;
        row.m_RowRect            = wxRect( FromDIP( 4 ), curY, tableW - FromDIP( 8 ), rowH );

        row.m_TypeCellRect = ( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && row.m_SubItem == 0 )
                                 ? wxRect( xType, curY + cellDy, wType, cellH )
                                 : wxRect( xType, curY, wType, rowH );

        if( item->IsMaterialEditable() )
        {
            row.m_MatTextRect = wxRect( xMat, curY + cellDy, matTxtW, cellH );
            row.m_MatBtnRect  = wxRect( xMat + matTxtW + FromDIP( 4 ), curY + cellDy, matBtnW, cellH );
        }
        else
        {
            row.m_MatTextRect = wxRect();
            row.m_MatBtnRect  = wxRect();
        }

        row.m_ThickCellRect = item->IsThicknessEditable()
                                  ? wxRect( xThick, curY + cellDy, wThick, cellH )
                                  : wxRect();

        row.m_LockCellRect = ( item->IsThicknessEditable() && item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
                                 ? wxRect( xLock, curY + cellDy, wLock, cellH )
                                 : wxRect();

        row.m_ColorCellRect = item->IsColorEditable()
                                  ? wxRect( xColor, curY + cellDy, wColor, cellH )
                                  : wxRect();

        row.m_EpsCellRect = item->HasEpsilonRValue()
                                ? wxRect( xEps, curY + cellDy, wEps, cellH )
                                : wxRect();

        row.m_LossCellRect = item->HasLossTangentValue()
                                 ? wxRect( xLoss, curY + cellDy, wLoss, cellH )
                                 : wxRect();

        curY += rowH + rowGap;
    }

    m_scGridWin->SetVirtualSize( tableW, std::max( curY + FromDIP( 8 ), clientH ) );
}


void PANEL_SETUP_BOARD_STACKUP::onGridPaint( wxPaintEvent& )
{
    if( !m_scGridWin )
        return;

    wxAutoBufferedPaintDC     dc( m_scGridWin );
    const LIXTEEN_UI_PALETTE& pal      = LixteenGetActiveUiPalette();
    const wxSize              clientSz = m_scGridWin->GetClientSize();

    dc.SetBackground( wxBrush( pal.cardBg ) );
    dc.Clear();

    if( clientSz.x <= 8 || clientSz.y <= 8 )
        return;

    int vx = 0, vy = 0, ux = 0, uy = 0;
    m_scGridWin->GetViewStart( &vx, &vy );
    m_scGridWin->GetScrollPixelsPerUnit( &ux, &uy );
    const int scrollX = vx * ux;
    const int scrollY = vy * uy;

    const int hdrH = FromDIP( LixteenScaleUiDip( 32 ) );
    const int padX = FromDIP( 8 );

    // Derive exact column X positions from first enabled row (or recompute defaults)
    const BOARD_STACKUP_ROW_UI_ITEM* refRow = nullptr;
    for( const auto& r : m_rowUiItemsList )
    {
        if( r.m_isEnabled && !r.m_RowRect.IsEmpty() )
        {
            refRow = &r;
            break;
        }
    }

    const int colGap  = FromDIP( 6 );
    const int wSwatch = FromDIP( 28 );
    const int xSwatch = padX;
    const int xName   = xSwatch + wSwatch + colGap;
    const int xType   = refRow ? refRow->m_TypeCellRect.x : ( xName + FromDIP( 104 ) + colGap );
    const int wName   = std::max( FromDIP( 60 ), xType - colGap - xName );
    const int wType   = refRow ? refRow->m_TypeCellRect.width : FromDIP( 118 );
    const int xMat    = xType + wType + colGap;
    int       xThick  = xMat + FromDIP( 142 ) + colGap;
    int       wThick  = FromDIP( 104 );
    for( const auto& r : m_rowUiItemsList )
    {
        if( r.m_isEnabled && !r.m_ThickCellRect.IsEmpty() )
        {
            xThick = r.m_ThickCellRect.x;
            wThick = r.m_ThickCellRect.width;
            break;
        }
    }
    const int xLock  = xThick + wThick + colGap;
    const int wLock  = FromDIP( 30 );
    const int xColor = xLock + wLock + colGap;
    int       wColor = FromDIP( 126 );
    for( const auto& r : m_rowUiItemsList )
    {
        if( r.m_isEnabled && !r.m_ColorCellRect.IsEmpty() )
        {
            wColor = r.m_ColorCellRect.width;
            break;
        }
    }
    const int xEps  = xColor + wColor + colGap;
    const int wEps  = FromDIP( 78 );
    const int xLoss = xEps + wEps + colGap;

    const wxColour stripeBg = pal.dark ? wxColour( 38, 41, 49 ) : pal.subBarBg;
    const wxColour copperTint = pal.dark ? wxColour( 58, 48, 28 ) : wxColour( 254, 249, 235 );
    const wxColour hdrBg    = pal.dark ? wxColour( 33, 36, 44 ) : pal.subBarBg;

    // Pass 1: Rows, input boxes, pills, swatches, lock checkboxes via wxGraphicsContext
    {
        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            const double boxRad = static_cast<double>( FromDIP( 6 ) );

            size_t visIdx = 0;
            for( size_t ri = 0; ri < m_rowUiItemsList.size(); ++ri )
            {
                const auto& row = m_rowUiItemsList[ri];
                if( !row.m_isEnabled || !row.m_Item || row.m_RowRect.IsEmpty() )
                    continue;
                const bool even = ( ( visIdx++ % 2 ) == 1 );

                const int ry = row.m_RowRect.y - scrollY;
                if( ry + row.m_RowRect.height < hdrH || ry > clientSz.y )
                    continue;

                const BOARD_STACKUP_ITEM* item     = row.m_Item;
                const bool                isCopper = ( item->GetType() == BS_ITEM_TYPE_COPPER );

                if( isCopper || even )
                {
                    gc->SetBrush( gc->CreateBrush( wxBrush( isCopper ? copperTint : stripeBg ) ) );
                    gc->SetPen( *wxTRANSPARENT_PEN );
                    gc->DrawRoundedRectangle( row.m_RowRect.x - scrollX, ry,
                                              row.m_RowRect.width, row.m_RowRect.height, boxRad );
                }

                // Column 0: Layer cross-section color swatch bar
                const wxColor swCol = getColorIconItem( static_cast<int>( ri ) );
                const double  swH   = isCopper ? FromDIP( 8 )
                                    : ( item->GetType() == BS_ITEM_TYPE_DIELECTRIC ? FromDIP( 14 ) : FromDIP( 6 ) );
                const double  swY   = ry + ( row.m_RowRect.height - swH ) * 0.5;
                gc->SetBrush( gc->CreateBrush( wxBrush( swCol ) ) );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
                gc->DrawRoundedRectangle( xSwatch - scrollX + 1.0, swY,
                                          wSwatch - 2.0, swH, FromDIP( 3 ) );

                auto drawCellBox = [&]( const wxRect& rc, bool isPill, bool hovered ) {
                    if( rc.IsEmpty() )
                        return;
                    const wxColour fill = isPill ? ( hovered ? pal.btnHoverBg : pal.btnCapsuleBg ) : pal.inputBg;
                    const wxColour rim  = hovered ? pal.accentBlue : pal.hairline;
                    gc->SetBrush( gc->CreateBrush( wxBrush( fill ) ) );
                    gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( rim, hovered ? 1.2 : 1.0 ) ) );
                    gc->DrawRoundedRectangle( rc.x - scrollX + 0.5, rc.y - scrollY + 0.5,
                                              rc.width - 1.0, rc.height - 1.0, boxRad );
                };

                const bool isHovRow = ( static_cast<int>( ri ) == m_hoverGridRow );

                if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && row.m_SubItem == 0 )
                {
                    drawCellBox( row.m_TypeCellRect, true, isHovRow && m_hoverGridZone == 1 );
                    const double cx = row.m_TypeCellRect.GetRight() - scrollX - FromDIP( 11 );
                    const double cy = row.m_TypeCellRect.y - scrollY + row.m_TypeCellRect.height * 0.5;
                    gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.textSecondary, 1.4 ).Cap( wxCAP_ROUND ) ) );
                    wxPoint2DDouble chv[3] = { { cx - 3.5, cy - 1.5 }, { cx, cy + 2.0 }, { cx + 3.5, cy - 1.5 } };
                    gc->StrokeLines( 3, chv );
                }

                if( !row.m_MatTextRect.IsEmpty() )
                {
                    drawCellBox( row.m_MatTextRect, false, isHovRow && m_hoverGridZone == 2 );
                    drawCellBox( row.m_MatBtnRect, true, isHovRow && m_hoverGridZone == 3 );
                }

                if( !row.m_ThickCellRect.IsEmpty() )
                    drawCellBox( row.m_ThickCellRect, false, isHovRow && m_hoverGridZone == 4 );

                if( !row.m_LockCellRect.IsEmpty() )
                {
                    const bool   locked = item->IsThicknessLocked( row.m_SubItem );
                    const bool   hov    = isHovRow && m_hoverGridZone == 5;
                    const double bs     = static_cast<double>( FromDIP( 16 ) );
                    const double bx     = row.m_LockCellRect.x - scrollX + ( row.m_LockCellRect.width - bs ) * 0.5;
                    const double by     = row.m_LockCellRect.y - scrollY + ( row.m_LockCellRect.height - bs ) * 0.5;
                    gc->SetBrush( gc->CreateBrush( wxBrush( locked ? pal.accentBlue : pal.inputBg ) ) );
                    gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( ( locked || hov ) ? pal.accentBlue : pal.hairline, 1.2 ) ) );
                    gc->DrawRoundedRectangle( bx, by, bs, bs, FromDIP( 4 ) );
                    if( locked )
                    {
                        gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( *wxWHITE, 1.7 ).Cap( wxCAP_ROUND ).Join( wxJOIN_ROUND ) ) );
                        wxPoint2DDouble ck[3] = {
                            { bx + bs * 0.24, by + bs * 0.52 },
                            { bx + bs * 0.44, by + bs * 0.72 },
                            { bx + bs * 0.78, by + bs * 0.30 }
                        };
                        gc->StrokeLines( 3, ck );
                    }
                }

                if( !row.m_ColorCellRect.IsEmpty() )
                {
                    drawCellBox( row.m_ColorCellRect, true, isHovRow && m_hoverGridZone == 6 );
                    const wxColor cCol = GetSelectedColor( static_cast<int>( ri ) );
                    const double  cs   = static_cast<double>( FromDIP( 13 ) );
                    const double  cx   = row.m_ColorCellRect.x - scrollX + FromDIP( 7 );
                    const double  cy   = row.m_ColorCellRect.y - scrollY + ( row.m_ColorCellRect.height - cs ) * 0.5;
                    gc->SetBrush( gc->CreateBrush( wxBrush( cCol ) ) );
                    gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
                    gc->DrawRoundedRectangle( cx, cy, cs, cs, FromDIP( 3 ) );

                    const double ax = row.m_ColorCellRect.GetRight() - scrollX - FromDIP( 11 );
                    const double ay = row.m_ColorCellRect.y - scrollY + row.m_ColorCellRect.height * 0.5;
                    gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.textSecondary, 1.4 ).Cap( wxCAP_ROUND ) ) );
                    wxPoint2DDouble chv[3] = { { ax - 3.5, ay - 1.5 }, { ax, ay + 2.0 }, { ax + 3.5, ay - 1.5 } };
                    gc->StrokeLines( 3, chv );
                }

                if( !row.m_EpsCellRect.IsEmpty() )
                    drawCellBox( row.m_EpsCellRect, false, isHovRow && m_hoverGridZone == 7 );

                if( !row.m_LossCellRect.IsEmpty() )
                    drawCellBox( row.m_LossCellRect, false, isHovRow && m_hoverGridZone == 8 );
            }
        }
    }

    // Pass 2: Row text via native GDI ClearType
    dc.SetBackgroundMode( wxBRUSHSTYLE_TRANSPARENT );
    const wxFont rowFont = LixteenScaleFontForMemoryDC(
            m_scGridWin, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL ) );
    const wxFont boldFont = LixteenScaleFontForMemoryDC(
            m_scGridWin, dc, LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD ) );

    auto drawClippedText = [&]( const wxString& txt, int x, int y, int maxW, int boxH,
                                const wxFont& fnt, const wxColour& col, bool centerH = false ) {
        if( txt.IsEmpty() || maxW <= 4 )
            return;
        dc.SetFont( fnt );
        dc.SetTextForeground( col );
        const wxString fit = wxControl::Ellipsize( txt, dc, wxELLIPSIZE_END, maxW );
        int            tw = 0, th = 0;
        dc.GetTextExtent( fit, &tw, &th );
        const int tx = centerH ? ( x + std::max( 0, ( maxW - tw ) / 2 ) ) : x;
        dc.DrawText( fit, tx, y + ( boxH - th ) / 2 );
    };

    for( size_t ri = 0; ri < m_rowUiItemsList.size(); ++ri )
    {
        const auto& row = m_rowUiItemsList[ri];
        if( !row.m_isEnabled || !row.m_Item || row.m_RowRect.IsEmpty() )
            continue;
        const int ry = row.m_RowRect.y - scrollY;
        if( ry + row.m_RowRect.height < hdrH || ry > clientSz.y )
            continue;

        const BOARD_STACKUP_ITEM* item     = row.m_Item;
        const int                 sub      = row.m_SubItem;
        const bool                isCopper = ( item->GetType() == BS_ITEM_TYPE_COPPER );

        drawClippedText( formatRowLayerName( row ), xName - scrollX, ry, wName, row.m_RowRect.height,
                         isCopper ? boldFont : rowFont, pal.textPrimary );

        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && sub == 0 )
        {
            drawClippedText( formatRowTypeLabel( row ),
                             row.m_TypeCellRect.x - scrollX + FromDIP( 7 ),
                             row.m_TypeCellRect.y - scrollY,
                             row.m_TypeCellRect.width - FromDIP( 22 ),
                             row.m_TypeCellRect.height, rowFont, pal.textPrimary );
        }
        else if( item->GetType() != BS_ITEM_TYPE_DIELECTRIC )
        {
            drawClippedText( formatRowTypeLabel( row ),
                             row.m_TypeCellRect.x - scrollX + FromDIP( 2 ),
                             ry, row.m_TypeCellRect.width - FromDIP( 4 ),
                             row.m_RowRect.height, rowFont, pal.textSecondary );
        }

        if( !row.m_MatTextRect.IsEmpty() )
        {
            const wxString rawMat = item->GetMaterial( sub );
            const wxString dispMat = IsPrmSpecified( rawMat ) ? rawMat : wxGetTranslation( NotSpecifiedPrm() );
            drawClippedText( dispMat,
                             row.m_MatTextRect.x - scrollX + FromDIP( 6 ),
                             row.m_MatTextRect.y - scrollY,
                             row.m_MatTextRect.width - FromDIP( 12 ),
                             row.m_MatTextRect.height, rowFont,
                             IsPrmSpecified( rawMat ) ? pal.textPrimary : pal.textSecondary );

            drawClippedText( wxS( "..." ),
                             row.m_MatBtnRect.x - scrollX,
                             row.m_MatBtnRect.y - scrollY,
                             row.m_MatBtnRect.width,
                             row.m_MatBtnRect.height, boldFont, pal.textPrimary, true );
        }

        if( !row.m_ThickCellRect.IsEmpty() )
        {
            drawClippedText( m_frame->StringFromValue( item->GetThickness( sub ), true ),
                             row.m_ThickCellRect.x - scrollX + FromDIP( 6 ),
                             row.m_ThickCellRect.y - scrollY,
                             row.m_ThickCellRect.width - FromDIP( 12 ),
                             row.m_ThickCellRect.height, rowFont, pal.textPrimary );
        }

        if( !row.m_ColorCellRect.IsEmpty() )
        {
            drawClippedText( formatRowColorLabel( static_cast<int>( ri ) ),
                             row.m_ColorCellRect.x - scrollX + FromDIP( 24 ),
                             row.m_ColorCellRect.y - scrollY,
                             row.m_ColorCellRect.width - FromDIP( 40 ),
                             row.m_ColorCellRect.height, rowFont, pal.textPrimary );
        }

        if( !row.m_EpsCellRect.IsEmpty() )
        {
            drawClippedText( UIDouble2Str( item->GetEpsilonR( sub ) ),
                             row.m_EpsCellRect.x - scrollX + FromDIP( 6 ),
                             row.m_EpsCellRect.y - scrollY,
                             row.m_EpsCellRect.width - FromDIP( 12 ),
                             row.m_EpsCellRect.height, rowFont, pal.textPrimary );
        }

        if( !row.m_LossCellRect.IsEmpty() )
        {
            drawClippedText( UIDouble2Str( item->GetLossTangent( sub ) ),
                             row.m_LossCellRect.x - scrollX + FromDIP( 6 ),
                             row.m_LossCellRect.y - scrollY,
                             row.m_LossCellRect.width - FromDIP( 12 ),
                             row.m_LossCellRect.height, rowFont, pal.textPrimary );
        }
    }

    // Pass 3: Sticky top column header bar (drawn over scrolled rows so headers stay pinned!)
    {
        std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
        if( gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( gc->CreateBrush( wxBrush( hdrBg ) ) );
            gc->SetPen( *wxTRANSPARENT_PEN );
            gc->DrawRectangle( 0, 0, clientSz.x, hdrH );

            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.hairline, 1.0 ) ) );
            gc->StrokeLine( 0, hdrH - 0.5, clientSz.x, hdrH - 0.5 );

            // Vector padlock icon in Lock column header
            const double lx = xLock - scrollX + wLock * 0.5;
            const double ly = hdrH * 0.5 + 1.0;
            gc->SetBrush( *wxTRANSPARENT_BRUSH );
            gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( pal.textSecondary, 1.4 ) ) );
            gc->DrawRoundedRectangle( lx - 5.0, ly - 1.5, 10.0, 7.5, 1.8 );
            wxGraphicsPath shackle = gc->CreatePath();
            shackle.AddArc( lx, ly - 1.8, 3.2, M_PI, 0.0, true );
            gc->StrokePath( shackle );
        }
    }

    drawClippedText( _( "层名称" ), xName - scrollX, 0, wName, hdrH, boldFont, pal.textSecondary );
    drawClippedText( _( "类型" ), xType - scrollX, 0, wType, hdrH, boldFont, pal.textSecondary );
    drawClippedText( _( "材料" ), xMat - scrollX, 0, std::max( FromDIP( 80 ), xThick - colGap - xMat ), hdrH, boldFont, pal.textSecondary );
    drawClippedText( _( "厚度" ), xThick - scrollX, 0, wThick, hdrH, boldFont, pal.textSecondary );
    drawClippedText( _( "颜色" ), xColor - scrollX, 0, wColor, hdrH, boldFont, pal.textSecondary );
    drawClippedText( _( "介电常数 εr" ), xEps - scrollX, 0, wEps, hdrH, boldFont, pal.textSecondary );
    drawClippedText( _( "损耗角 tanδ" ), xLoss - scrollX, 0, FromDIP( 92 ), hdrH, boldFont, pal.textSecondary );
}


void PANEL_SETUP_BOARD_STACKUP::beginInlineEdit( int aRow, VirtualEditCol aCol )
{
    if( !m_scGridWin || aRow < 0 || aRow >= static_cast<int>( m_rowUiItemsList.size() ) )
        return;

    commitInlineEditor( true );

    const auto&         row  = m_rowUiItemsList[aRow];
    BOARD_STACKUP_ITEM* item = row.m_Item;
    if( !row.m_isEnabled || !item )
        return;

    wxRect   vRect;
    wxString initVal;
    const int sub = row.m_SubItem;

    switch( aCol )
    {
    case VirtualEditCol::Material:
        if( !item->IsMaterialEditable() ) return;
        vRect   = row.m_MatTextRect;
        initVal = IsPrmSpecified( item->GetMaterial( sub ) ) ? item->GetMaterial( sub ) : wxString();
        break;
    case VirtualEditCol::Thickness:
        if( !item->IsThicknessEditable() ) return;
        vRect   = row.m_ThickCellRect;
        initVal = m_frame->StringFromValue( item->GetThickness( sub ), true );
        break;
    case VirtualEditCol::EpsilonR:
        if( !item->HasEpsilonRValue() ) return;
        vRect   = row.m_EpsCellRect;
        initVal = UIDouble2Str( item->GetEpsilonR( sub ) );
        break;
    case VirtualEditCol::LossTangent:
        if( !item->HasLossTangentValue() ) return;
        vRect   = row.m_LossCellRect;
        initVal = UIDouble2Str( item->GetLossTangent( sub ) );
        break;
    default:
        return;
    }

    if( vRect.IsEmpty() )
        return;

    if( !m_inlineEditor )
    {
        m_inlineEditor = new wxTextCtrl( m_scGridWin, wxID_ANY, wxEmptyString,
                                         wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER );
        m_inlineEditor->SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CONTROL ) );
        m_inlineEditor->Bind( wxEVT_TEXT_ENTER, [this]( wxCommandEvent& ) {
            commitInlineEditor( true );
            if( m_scGridWin )
                m_scGridWin->Refresh( false );
        } );
        m_inlineEditor->Bind( wxEVT_KILL_FOCUS, [this]( wxFocusEvent& aEvt ) {
            aEvt.Skip();
            commitInlineEditor( true );
            if( m_scGridWin )
                m_scGridWin->Refresh( false );
        } );
        m_inlineEditor->Bind( wxEVT_KEY_DOWN, [this]( wxKeyEvent& aEvt ) {
            if( aEvt.GetKeyCode() == WXK_ESCAPE )
            {
                commitInlineEditor( false );
                if( m_scGridWin )
                {
                    m_scGridWin->SetFocus();
                    m_scGridWin->Refresh( false );
                }
                return;
            }
            aEvt.Skip();
        } );
    }

    int vx = 0, vy = 0, ux = 0, uy = 0;
    m_scGridWin->GetViewStart( &vx, &vy );
    m_scGridWin->GetScrollPixelsPerUnit( &ux, &uy );
    const wxRect clientRect( vRect.x - vx * ux, vRect.y - vy * uy, vRect.width, vRect.height );

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    m_inlineEditor->SetBackgroundColour( pal.inputBg );
    m_inlineEditor->SetForegroundColour( pal.textPrimary );

    m_editRow = aRow;
    m_editCol = aCol;
    m_inlineEditor->SetSize( clientRect );
    m_inlineEditor->ChangeValue( initVal );
    m_inlineEditor->Show();
    m_inlineEditor->Raise();
    m_inlineEditor->SetFocus();
    m_inlineEditor->SelectAll();
}


bool PANEL_SETUP_BOARD_STACKUP::commitInlineEditor( bool aApply )
{
    if( m_committingInline )
        return true;
    if( !m_inlineEditor || !m_inlineEditor->IsShown() || m_editRow < 0
        || m_editRow >= static_cast<int>( m_rowUiItemsList.size() ) )
    {
        if( m_inlineEditor && m_inlineEditor->IsShown() )
            m_inlineEditor->Hide();
        m_editRow = -1;
        m_editCol = VirtualEditCol::None;
        return true;
    }

    m_committingInline = true;
    const int            editRow = m_editRow;
    const VirtualEditCol editCol = m_editCol;
    const wxString       rawTxt  = m_inlineEditor->GetValue().Trim( true ).Trim( false );

    m_inlineEditor->Hide();
    m_editRow = -1;
    m_editCol = VirtualEditCol::None;

    bool ok = true;
    if( aApply )
    {
        BOARD_STACKUP_ITEM* item = m_rowUiItemsList[editRow].m_Item;
        const int           sub  = m_rowUiItemsList[editRow].m_SubItem;
        if( item )
        {
            double dVal = 0.0;
            switch( editCol )
            {
            case VirtualEditCol::Material:
                item->SetMaterial( rawTxt.IsEmpty() ? wxString( NotSpecifiedPrm() ) : rawTxt, sub );
                if( !IsPrmSpecified( item->GetMaterial( sub ) ) )
                    item->SetMaterial( NotSpecifiedPrm(), sub );
                break;

            case VirtualEditCol::Thickness:
            {
                const int newThick = EDA_UNIT_UTILS::UI::ValueFromString(
                        m_frame->GetIuScale(), m_lastUnits, rawTxt );
                if( newThick < 0 )
                {
                    wxMessageBox( _( "A layer thickness is < 0. Fix it" ), _( "Errors" ) );
                    ok = false;
                }
                else
                {
                    item->SetThickness( newThick, sub );
                    m_activePresetId = "CUSTOM";
                    computeBoardThickness();
                    updateJlcpcbSummaryLabel();
                    notifyLiveStackupChanged();
                    if( m_onStackupChangedCb )
                        m_onStackupChangedCb();
                }
                break;
            }

            case VirtualEditCol::EpsilonR:
                if( ( rawTxt.ToDouble( &dVal ) || rawTxt.ToCDouble( &dVal ) ) && dVal >= 0.0 )
                {
                    item->SetEpsilonR( dVal, sub );
                    m_activePresetId = "CUSTOM";
                    notifyLiveStackupChanged();
                    if( m_onStackupChangedCb )
                        m_onStackupChangedCb();
                }
                else
                {
                    wxMessageBox( _( "Incorrect value for Epsilon R (Epsilon R must be positive or null if not used)" ),
                                  _( "Errors" ) );
                    ok = false;
                }
                break;

            case VirtualEditCol::LossTangent:
                if( ( rawTxt.ToDouble( &dVal ) || rawTxt.ToCDouble( &dVal ) ) && dVal >= 0.0 )
                {
                    item->SetLossTangent( dVal, sub );
                }
                else
                {
                    wxMessageBox( _( "Incorrect value for Loss tg (Loss tg must be positive or null if not used)" ),
                                  _( "Errors" ) );
                    ok = false;
                }
                break;

            default:
                break;
            }
        }
    }

    m_committingInline = false;
    return ok;
}


void PANEL_SETUP_BOARD_STACKUP::openDielectricTypeMenuForRow( int aRow, const wxPoint& aClientPos )
{
    if( !m_scGridWin || aRow < 0 || aRow >= static_cast<int>( m_rowUiItemsList.size() ) )
        return;

    BOARD_STACKUP_ITEM* item = m_rowUiItemsList[aRow].m_Item;
    if( !item || item->GetType() != BS_ITEM_TYPE_DIELECTRIC || m_rowUiItemsList[aRow].m_SubItem != 0 )
        return;

    wxMenu menu;
    menu.AppendRadioItem( 1, _( "芯板 (Core)" ) );
    menu.AppendRadioItem( 2, _( "半固化片 (PP)" ) );
    menu.Check( item->GetTypeName() == KEY_CORE ? 1 : 2, true );

    int chosen = 0;
    menu.Bind( wxEVT_MENU, [&chosen]( wxCommandEvent& e ) { chosen = e.GetId(); } );
    m_scGridWin->PopupMenu( &menu, aClientPos );

    if( chosen == 1 || chosen == 2 )
    {
        item->SetTypeName( chosen == 1 ? KEY_CORE : KEY_PREPREG );
        m_activePresetId = "CUSTOM";
        notifyLiveStackupChanged();
        if( m_onStackupChangedCb )
            m_onStackupChangedCb();
        m_scGridWin->Refresh( false );
    }
}


void PANEL_SETUP_BOARD_STACKUP::openColorMenuForRow( int aRow, const wxPoint& aClientPos )
{
    if( !m_scGridWin || aRow < 0 || aRow >= static_cast<int>( m_rowUiItemsList.size() ) )
        return;

    BOARD_STACKUP_ITEM* item = m_rowUiItemsList[aRow].m_Item;
    if( !item || !item->IsColorEditable() )
        return;

    const BOARD_STACKUP_ITEM_TYPE itemType = item->GetType();
    const size_t                  stdCount = GetStandardColors( itemType ).size();

    wxMenu menu;
    for( size_t ii = 0; ii < stdCount; ++ii )
    {
        wxString lbl = IsCustomColorIdx( itemType, static_cast<int>( ii ) )
                           ? wxString( _( "Custom..." ) )
                           : wxGetTranslation( GetStandardColorName( itemType, ii ) );
        wxMenuItem* mi = new wxMenuItem( &menu, 100 + static_cast<int>( ii ), lbl );
        const COLOR4D c4 = IsCustomColorIdx( itemType, static_cast<int>( ii ) )
                               ? m_rowUiItemsList[aRow].m_UserColor
                               : GetStandardColor( itemType, ii );
        wxBitmap swBmp( m_colorSwatchesSize.x, m_colorSwatchesSize.y );
        LAYER_PRESENTATION::DrawColorSwatch( swBmp, COLOR4D( 0, 0, 0, 0 ), c4 );
        mi->SetBitmap( swBmp );
        menu.Append( mi );
    }

    int chosen = -1;
    menu.Bind( wxEVT_MENU, [&chosen]( wxCommandEvent& e ) { chosen = e.GetId() - 100; } );
    m_scGridWin->PopupMenu( &menu, aClientPos );

    if( chosen >= 0 && static_cast<size_t>( chosen ) < stdCount )
    {
        wxCommandEvent ce( wxEVT_COMMAND_COMBOBOX_SELECTED, ID_ITEM_COLOR + aRow );
        ce.SetInt( chosen );
        onColorSelected( ce );
        m_scGridWin->Refresh( false );
    }
}


void PANEL_SETUP_BOARD_STACKUP::onGridLeftDown( wxMouseEvent& aEvt )
{
    if( !m_scGridWin )
        return;

    const int hdrH = FromDIP( LixteenScaleUiDip( 32 ) );
    if( aEvt.GetY() < hdrH )
        return;

    int vx = 0, vy = 0, ux = 0, uy = 0;
    m_scGridWin->GetViewStart( &vx, &vy );
    m_scGridWin->GetScrollPixelsPerUnit( &ux, &uy );
    const wxPoint vpt( aEvt.GetX() + vx * ux, aEvt.GetY() + vy * uy );

    for( size_t ri = 0; ri < m_rowUiItemsList.size(); ++ri )
    {
        auto& row = m_rowUiItemsList[ri];
        if( !row.m_isEnabled || !row.m_Item || !row.m_RowRect.Contains( vpt ) )
            continue;

        BOARD_STACKUP_ITEM* item = row.m_Item;
        const int           rIdx = static_cast<int>( ri );

        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && row.m_SubItem == 0
            && row.m_TypeCellRect.Contains( vpt ) )
        {
            commitInlineEditor( true );
            openDielectricTypeMenuForRow( rIdx, wxPoint( row.m_TypeCellRect.x - vx * ux,
                                                         row.m_TypeCellRect.GetBottom() - vy * uy ) );
            return;
        }
        if( !row.m_MatTextRect.IsEmpty() && row.m_MatTextRect.Contains( vpt ) )
        {
            beginInlineEdit( rIdx, VirtualEditCol::Material );
            return;
        }
        if( !row.m_MatBtnRect.IsEmpty() && row.m_MatBtnRect.Contains( vpt ) )
        {
            commitInlineEditor( true );
            openMaterialPickerForRow( rIdx );
            return;
        }
        if( !row.m_ThickCellRect.IsEmpty() && row.m_ThickCellRect.Contains( vpt ) )
        {
            beginInlineEdit( rIdx, VirtualEditCol::Thickness );
            return;
        }
        if( !row.m_LockCellRect.IsEmpty() && row.m_LockCellRect.Contains( vpt ) )
        {
            commitInlineEditor( true );
            item->SetThicknessLocked( !item->IsThicknessLocked( row.m_SubItem ), row.m_SubItem );
            m_scGridWin->Refresh( false );
            return;
        }
        if( !row.m_ColorCellRect.IsEmpty() && row.m_ColorCellRect.Contains( vpt ) )
        {
            commitInlineEditor( true );
            openColorMenuForRow( rIdx, wxPoint( row.m_ColorCellRect.x - vx * ux,
                                                row.m_ColorCellRect.GetBottom() - vy * uy ) );
            return;
        }
        if( !row.m_EpsCellRect.IsEmpty() && row.m_EpsCellRect.Contains( vpt ) )
        {
            beginInlineEdit( rIdx, VirtualEditCol::EpsilonR );
            return;
        }
        if( !row.m_LossCellRect.IsEmpty() && row.m_LossCellRect.Contains( vpt ) )
        {
            beginInlineEdit( rIdx, VirtualEditCol::LossTangent );
            return;
        }
        break;
    }

    commitInlineEditor( true );
    m_scGridWin->Refresh( false );
}


void PANEL_SETUP_BOARD_STACKUP::onGridMotion( wxMouseEvent& aEvt )
{
    aEvt.Skip();
    if( !m_scGridWin )
        return;

    const int hdrH = FromDIP( LixteenScaleUiDip( 32 ) );
    int       newRow  = -1;
    int       newZone = 0;

    if( aEvt.GetY() >= hdrH )
    {
        int vx = 0, vy = 0, ux = 0, uy = 0;
        m_scGridWin->GetViewStart( &vx, &vy );
        m_scGridWin->GetScrollPixelsPerUnit( &ux, &uy );
        const wxPoint vpt( aEvt.GetX() + vx * ux, aEvt.GetY() + vy * uy );

        for( size_t ri = 0; ri < m_rowUiItemsList.size(); ++ri )
        {
            const auto& row = m_rowUiItemsList[ri];
            if( !row.m_isEnabled || !row.m_Item || !row.m_RowRect.Contains( vpt ) )
                continue;

            newRow = static_cast<int>( ri );
            if( row.m_Item->GetType() == BS_ITEM_TYPE_DIELECTRIC && row.m_SubItem == 0
                && row.m_TypeCellRect.Contains( vpt ) )
                newZone = 1;
            else if( !row.m_MatTextRect.IsEmpty() && row.m_MatTextRect.Contains( vpt ) )
                newZone = 2;
            else if( !row.m_MatBtnRect.IsEmpty() && row.m_MatBtnRect.Contains( vpt ) )
                newZone = 3;
            else if( !row.m_ThickCellRect.IsEmpty() && row.m_ThickCellRect.Contains( vpt ) )
                newZone = 4;
            else if( !row.m_LockCellRect.IsEmpty() && row.m_LockCellRect.Contains( vpt ) )
                newZone = 5;
            else if( !row.m_ColorCellRect.IsEmpty() && row.m_ColorCellRect.Contains( vpt ) )
                newZone = 6;
            else if( !row.m_EpsCellRect.IsEmpty() && row.m_EpsCellRect.Contains( vpt ) )
                newZone = 7;
            else if( !row.m_LossCellRect.IsEmpty() && row.m_LossCellRect.Contains( vpt ) )
                newZone = 8;
            break;
        }
    }

    if( newRow != m_hoverGridRow || newZone != m_hoverGridZone )
    {
        m_hoverGridRow  = newRow;
        m_hoverGridZone = newZone;
        const bool isTextZone = ( newZone == 2 || newZone == 4 || newZone == 7 || newZone == 8 );
        const bool isHandZone = ( newZone == 1 || newZone == 3 || newZone == 5 || newZone == 6 );
        m_scGridWin->SetCursor( wxCursor( isTextZone ? wxCURSOR_IBEAM : ( isHandZone ? wxCURSOR_HAND : wxCURSOR_ARROW ) ) );
        m_scGridWin->Refresh( false );
    }
}


void PANEL_SETUP_BOARD_STACKUP::onGridLeave( wxMouseEvent& aEvt )
{
    aEvt.Skip();
    if( m_hoverGridRow != -1 || m_hoverGridZone != 0 )
    {
        m_hoverGridRow  = -1;
        m_hoverGridZone = 0;
        if( m_scGridWin )
        {
            m_scGridWin->SetCursor( wxCursor( wxCURSOR_ARROW ) );
            m_scGridWin->Refresh( false );
        }
    }
}


void drawBitmap( wxBitmap& aBitmap, wxColor aColor )
{
    wxNativePixelData data( aBitmap );
    wxNativePixelData::Iterator p( data );

    for( int yy = 0; yy < data.GetHeight(); yy++ )
    {
        wxNativePixelData::Iterator rowStart = p;

        for( int xx = 0; xx < data.GetWidth(); xx++ )
        {
            p.Red() = aColor.Red();
            p.Green() = aColor.Green();
            p.Blue() = aColor.Blue();
            ++p;
        }

        p = rowStart;
        p.OffsetY( data, 1 );
    }
}


lixteen::pcb::StackupSnapshot PANEL_SETUP_BOARD_STACKUP::BuildSnapshotFromBoard( const BOARD* aBoard )
{
    if( !aBoard )
    {
        lixteen::pcb::StackupSnapshot def;
        def.NormalizeDefaultIfEmpty( 2 );
        return def;
    }
    const BOARD_DESIGN_SETTINGS& bds = aBoard->GetDesignSettings();
    return BuildSnapshotFromBoardStackupDescriptor( bds.GetStackupDescriptor(), bds.GetCopperLayerCount() );
}


lixteen::pcb::StackupSnapshot PANEL_SETUP_BOARD_STACKUP::BuildCurrentStackupSnapshot() const
{
    const int cuCount = GetCopperLayerCount();
    return BuildSnapshotFromBoardStackupDescriptor( m_stackup, cuCount );
}


void PANEL_SETUP_BOARD_STACKUP::notifyLiveStackupChanged()
{
    lixteen::pcb::StackupSnapshot snap = BuildCurrentStackupSnapshot();
    LixteenSetLiveDialogStackup( &snap );
}


int PANEL_SETUP_BOARD_STACKUP::selectedJlcLayerCount() const
{
    if( !m_jlcLayersChoice )
        return 0;
    const int sel = m_jlcLayersChoice->GetSelection();
    if( sel >= 0 && static_cast<size_t>( sel ) < m_jlcLayerCounts.size() )
        return m_jlcLayerCounts[static_cast<size_t>( sel )];
    return 0; // Custom
}


void PANEL_SETUP_BOARD_STACKUP::selectJlcLayerCount( int aCopperLayers )
{
    if( !m_jlcLayersChoice )
        return;
    for( size_t i = 0; i < m_jlcLayerCounts.size(); ++i )
    {
        if( m_jlcLayerCounts[i] == aCopperLayers )
        {
            m_jlcLayersChoice->SetSelection( static_cast<int>( i ) );
            return;
        }
    }
    if( m_jlcLayersChoice->GetCount() > 0 )
        m_jlcLayersChoice->SetSelection( static_cast<int>( m_jlcLayersChoice->GetCount() ) - 1 );
}


void PANEL_SETUP_BOARD_STACKUP::resizeJlcpcbControlsForDpi()
{
    if( !m_jlcCard )
        return;

    const int ctrlH  = FromDIP( std::clamp( LixteenScaleUiDip( 30 ), 26, 44 ) );
    const int smBtnH = FromDIP( std::clamp( LixteenScaleUiDip( 26 ), 22, 38 ) );

    auto measureChoiceW = [this]( wxChoice* aCh, const wxString& aSample, int aMinDip ) -> int
    {
        if( !aCh )
            return FromDIP( aMinDip );
        int maxW = aCh->GetTextExtent( aSample ).x;
        for( unsigned i = 0; i < aCh->GetCount(); ++i )
            maxW = std::max( maxW, aCh->GetTextExtent( aCh->GetString( i ) ).x );
        return std::max( FromDIP( LixteenScaleUiDip( aMinDip ) ), maxW + FromDIP( 42 ) );
    };

    if( m_jlcLayersChoice )
    {
        const int w = measureChoiceW( m_jlcLayersChoice, _( "自定义层叠" ), 106 );
        m_jlcLayersChoice->SetMinSize( wxSize( w, ctrlH ) );
    }
    if( m_jlcThicknessChoice )
    {
        const int w = measureChoiceW( m_jlcThicknessChoice, wxS( "2.5 mm" ), 96 );
        m_jlcThicknessChoice->SetMinSize( wxSize( w, ctrlH ) );
    }
    if( m_jlcCopperOzChoice )
    {
        const int w = measureChoiceW( m_jlcCopperOzChoice, _( "2 oz 厚铜" ), 118 );
        m_jlcCopperOzChoice->SetMinSize( wxSize( w, ctrlH ) );
    }
    if( m_jlcPresetChoice )
    {
        m_jlcPresetChoice->SetMinSize( wxSize( FromDIP( LixteenScaleUiDip( 240 ) ), ctrlH ) );
    }
    if( m_jlcApplyBtn )
    {
        const int w = std::max( FromDIP( LixteenScaleUiDip( 112 ) ),
                                m_jlcApplyBtn->GetTextExtent( m_jlcApplyBtn->GetLabel() ).x + FromDIP( 28 ) );
        m_jlcApplyBtn->SetMinSize( wxSize( w, ctrlH ) );
    }
    if( m_jlcRefreshBtn )
    {
        const int w = std::max( FromDIP( LixteenScaleUiDip( 86 ) ),
                                std::max( m_jlcRefreshBtn->GetTextExtent( _( "刷新叠构" ) ).x,
                                          m_jlcRefreshBtn->GetTextExtent( _( "同步中..." ) ).x ) + FromDIP( 24 ) );
        m_jlcRefreshBtn->SetMinSize( wxSize( w, smBtnH ) );
    }
    if( m_jlcAutoRecalcCb )
    {
        const int cbTextH = m_jlcAutoRecalcCb->GetTextExtent( m_jlcAutoRecalcCb->GetLabel() ).y;
        const int cbTextW = m_jlcAutoRecalcCb->GetTextExtent( m_jlcAutoRecalcCb->GetLabel() ).x;
        const int cbH     = std::max( smBtnH, cbTextH + FromDIP( 6 ) );
        m_jlcAutoRecalcCb->SetMinSize( wxSize( cbTextW + FromDIP( 30 ), cbH ) );
    }
    updateJlcpcbLiveBadgeSize();
    m_jlcCard->Layout();
}


void PANEL_SETUP_BOARD_STACKUP::updateJlcpcbLiveBadgeSize()
{
    if( !m_jlcLiveBadge )
        return;

    wxClientDC cdc( m_jlcLiveBadge );
    cdc.SetFont( LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD ) );
    const wxSize ext = cdc.GetTextExtent(
        m_jlcLiveBadgeText.IsEmpty() ? wxString( wxS( "14层 · 1.6 mm · 1 oz" ) ) : m_jlcLiveBadgeText );
    const wxSize wantSz( ext.x + FromDIP( 18 ),
                         std::max( FromDIP( LixteenScaleUiDip( 22 ) ), ext.y + FromDIP( 6 ) ) );
    if( m_jlcLiveBadge->GetMinSize() != wantSz )
    {
        m_jlcLiveBadge->SetMinSize( wantSz );
        if( m_jlcCard )
            m_jlcCard->Layout();
    }
    m_jlcLiveBadge->Refresh( false );
}


void PANEL_SETUP_BOARD_STACKUP::triggerJlcpcbLiveRefresh( bool aForceRefresh )
{
    const int layers = selectedJlcLayerCount();
    if( layers < 4 || layers > 32 )
    {
        if( m_jlcSyncStatusText )
        {
            m_jlcSyncStatusText->SetLabel( layers == 2 ? _( "双面板标准内置库" ) : _( "自定义层叠模式" ) );
            if( m_jlcSpecStrip )
                m_jlcSpecStrip->Layout();
        }
        return;
    }

    double thickMm = 1.6;
    if( m_jlcThicknessChoice )
    {
        const wxString ts     = m_jlcThicknessChoice->GetStringSelection();
        double         parsed = 0.0;
        if( ts.BeforeFirst( ' ' ).ToCDouble( &parsed ) && parsed > 0.2 )
            thickMm = parsed;
    }
    double outerOz = 1.0;
    if( m_jlcCopperOzChoice && m_jlcCopperOzChoice->GetStringSelection().Find( wxS( "2 oz" ) ) != wxNOT_FOUND )
        outerOz = 2.0;

    const std::string key = wxString::Format( wxS( "%d_%.1f_%.0f" ), layers, thickMm, outerOz ).ToStdString();
    if( !aForceRefresh && m_jlcSyncedKeys.count( key ) > 0 )
        return;

    const uint64_t gen = ++m_jlcRefreshGen;
    if( m_jlcRefreshBtn )
    {
        m_jlcRefreshBtn->SetLabel( _( "同步中..." ) );
        m_jlcRefreshBtn->Enable( false );
    }
    if( m_jlcSyncStatusText )
    {
        m_jlcSyncStatusText->SetLabel( _( "正在实时同步嘉立创官网叠构..." ) );
        if( m_jlcSpecStrip )
            m_jlcSpecStrip->Layout();
    }

    wxWeakRef<PANEL_SETUP_BOARD_STACKUP> weakSelf( this );
    const std::filesystem::path          cachePath = ResolveJlcpcbCacheFilePath();

    std::thread( [weakSelf, gen, layers, thickMm, outerOz, key, cachePath]()
    {
        const auto res = lixteen::pcb::FetchLiveJlcpcbStackups( layers, thickMm, outerOz, 0.0, 6500 );
        if( res.ok && res.fetched_count > 0 && !cachePath.empty() )
        {
            lixteen::pcb::SaveJlcpcbLiveCacheToFile( cachePath );
        }

        if( !wxTheApp )
            return;

        wxTheApp->CallAfter( [weakSelf, gen, key, res]()
        {
            PANEL_SETUP_BOARD_STACKUP* self = weakSelf.get();
            if( !self )
                return;
            if( self->m_jlcRefreshGen.load() != gen )
                return;

            if( self->m_jlcRefreshBtn )
            {
                self->m_jlcRefreshBtn->SetLabel( _( "刷新叠构" ) );
                self->m_jlcRefreshBtn->Enable( self->selectedJlcLayerCount() >= 4 );
            }
            if( res.ok )
            {
                self->m_jlcSyncedKeys.insert( key );
                self->refreshJlcpcbDropdownsForSelection( false );
                self->updateJlcpcbSummaryLabel();
                if( self->m_jlcSyncStatusText )
                {
                    self->m_jlcSyncStatusText->SetLabel( wxString::FromUTF8( res.source_label ) );
                }
            }
            else if( self->m_jlcSyncStatusText )
            {
                self->m_jlcSyncStatusText->SetLabel(
                    wxString::Format( _( "离线内置库（%s）" ), wxString::FromUTF8( res.error_message ) ) );
            }
            if( self->m_jlcSpecStrip )
                self->m_jlcSpecStrip->Layout();
            if( self->m_jlcCard )
                self->m_jlcCard->Layout();
        } );
    } ).detach();
}


void PANEL_SETUP_BOARD_STACKUP::buildJlcpcbGuidedCard()
{
    wxSizer* rootSizer = GetSizer();
    if( !rootSizer )
        return;

    static bool s_diskCacheLoaded = false;
    if( !s_diskCacheLoaded )
    {
        s_diskCacheLoaded = true;
        const auto cachePath = ResolveJlcpcbCacheFilePath();
        if( !cachePath.empty() )
            lixteen::pcb::LoadJlcpcbLiveCacheFromFile( cachePath );
    }

    m_jlcCard = new JlcStackupCardPanel( this );
    wxBoxSizer* cardCol = new wxBoxSizer( wxVERTICAL );
    m_jlcCard->SetSizer( cardCol );

    // Tier 1: Card Header (Title + Live Pill Badge | Refresh Button + Checkbox)
    wxBoxSizer* headerRow = new wxBoxSizer( wxHORIZONTAL );

    wxStaticText* cardTitle = new wxStaticText( m_jlcCard, wxID_ANY, _( "嘉立创叠构向导" ) );
    LixteenSetWindowFontRole( cardTitle, LIXTEEN_FONT_ROLE::SECTION_TITLE, wxFONTWEIGHT_BOLD );
    headerRow->Add( cardTitle, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );

    m_jlcLiveBadge = new wxPanel( m_jlcCard, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                  wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE,
                                  wxS( "LixteenSkipTheme" ) );
    m_jlcLiveBadge->SetBackgroundStyle( wxBG_STYLE_PAINT );
    m_jlcLiveBadge->Bind( wxEVT_PAINT, [this]( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC     dc( m_jlcLiveBadge );
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        const wxSize              sz  = m_jlcLiveBadge->GetClientSize();
        dc.SetBackground( wxBrush( pal.cardBg ) );
        dc.Clear();

        {
            std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) );
            if( gc )
            {
                gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
                const double   rad = std::max( 4.0, sz.y * 0.48 );
                const wxColour bdr( pal.accentBlue.Red(), pal.accentBlue.Green(),
                                    pal.accentBlue.Blue(), pal.dark ? 96 : 64 );
                gc->SetBrush( gc->CreateBrush( wxBrush( pal.accentBlueSoftBg ) ) );
                gc->SetPen( gc->CreatePen( wxGraphicsPenInfo( bdr, 1.0 ) ) );
                gc->DrawRoundedRectangle( 0.5, 0.5, std::max( 2.0, sz.x - 1.0 ),
                                          std::max( 2.0, sz.y - 1.0 ), rad );
            }
        }
        if( !m_jlcLiveBadgeText.IsEmpty() )
        {
            const wxFont f = LixteenScaleFontForMemoryDC(
                m_jlcLiveBadge, dc,
                LixteenMakeRoleFont( LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD ) );
            dc.SetFont( f );
            dc.SetBackgroundMode( wxTRANSPARENT );
            dc.SetTextForeground( pal.accentBlueSoftFg );
            const wxSize ext = dc.GetTextExtent( m_jlcLiveBadgeText );
            dc.DrawText( m_jlcLiveBadgeText, ( sz.x - ext.x ) / 2, ( sz.y - ext.y ) / 2 );
        }
    } );
    headerRow->Add( m_jlcLiveBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 10 ) );
    headerRow->AddStretchSpacer( 1 );

    m_jlcRefreshBtn = new wxButton( m_jlcCard, wxID_ANY, _( "刷新叠构" ), wxDefaultPosition, wxDefaultSize );
    LixteenSetWindowFontRole( m_jlcRefreshBtn, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_MEDIUM );
    m_jlcRefreshBtn->SetToolTip( _( "从嘉立创官网接口实时拉取当前层数/板厚的全部官方标准阻抗叠构" ) );
    headerRow->Add( m_jlcRefreshBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_jlcAutoRecalcCb = new wxCheckBox( m_jlcCard, wxID_ANY, _( "套用时重算阻抗网络线宽" ) );
    LixteenSetWindowFontRole( m_jlcAutoRecalcCb, LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_MEDIUM );
    m_jlcAutoRecalcCb->SetValue( true );
    headerRow->Add( m_jlcAutoRecalcCb, 0, wxALIGN_CENTER_VERTICAL );

    cardCol->Add( headerRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 14 ) );

    // Tier 2: Structured Form Fields (Caption above Dropdown, Pixel-Aligned)
    wxBoxSizer* formRow = new wxBoxSizer( wxHORIZONTAL );

    auto makeFieldCol = [&]( const wxString& aCaption, wxWindow* aCtrl, int aProp, int aRightGapDip )
    {
        wxBoxSizer*   col = new wxBoxSizer( wxVERTICAL );
        wxStaticText* cap = new wxStaticText( m_jlcCard, wxID_ANY, aCaption );
        cap->SetName( wxS( "LixteenMacMuted" ) );
        LixteenSetWindowFontRole( cap, LIXTEEN_FONT_ROLE::CAPTION, wxFONTWEIGHT_SEMIBOLD );
        col->Add( cap, 0, wxBOTTOM, FromDIP( 4 ) );
        col->Add( aCtrl, 0, wxEXPAND );
        formRow->Add( col, aProp, wxALIGN_BOTTOM | ( aRightGapDip > 0 ? wxRIGHT : 0 ),
                      aRightGapDip > 0 ? FromDIP( aRightGapDip ) : 0 );
    };

    m_jlcLayerCounts = lixteen::pcb::SupportedJlcpcbLayerCounts(); // 2..32L (16 even counts)
    wxArrayString layerChoices;
    for( int cnt : m_jlcLayerCounts )
        layerChoices.Add( wxString::Format( _( "%d 层板" ), cnt ) );
    layerChoices.Add( _( "自定义层叠" ) );

    m_jlcLayersChoice = new wxChoice( m_jlcCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, layerChoices );
    LixteenSetWindowFontRole( m_jlcLayersChoice, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_MEDIUM );
    makeFieldCol( _( "1. 层数 (2~32层)" ), m_jlcLayersChoice, 0, 10 );

    m_jlcThicknessChoice = new wxChoice( m_jlcCard, wxID_ANY, wxDefaultPosition, wxDefaultSize );
    LixteenSetWindowFontRole( m_jlcThicknessChoice, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_MEDIUM );
    makeFieldCol( _( "2. 板厚" ), m_jlcThicknessChoice, 0, 10 );

    m_jlcCopperOzChoice = new wxChoice( m_jlcCard, wxID_ANY, wxDefaultPosition, wxDefaultSize );
    LixteenSetWindowFontRole( m_jlcCopperOzChoice, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_MEDIUM );
    makeFieldCol( _( "3. 外层铜厚" ), m_jlcCopperOzChoice, 0, 10 );

    m_jlcPresetChoice = new wxChoice( m_jlcCard, wxID_ANY, wxDefaultPosition, wxDefaultSize );
    LixteenSetWindowFontRole( m_jlcPresetChoice, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_MEDIUM );
    makeFieldCol( _( "4. 嘉立创标准叠构型号" ), m_jlcPresetChoice, 1, 10 );

    m_jlcApplyBtn = new wxButton( m_jlcCard, wxID_ANY, _( "一键套用叠构" ),
                                  wxDefaultPosition, wxDefaultSize, 0, wxDefaultValidator,
                                  wxS( "LixteenSoftBlueBtn" ) );
    LixteenSetWindowFontRole( m_jlcApplyBtn, LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_SEMIBOLD );
    formRow->Add( m_jlcApplyBtn, 0, wxALIGN_BOTTOM );

    cardCol->Add( formRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 12 ) );

    // Tier 3: Calm Rounded Spec Summary Strip + Live Sync Status
    m_jlcSpecStrip = new JlcSpecStripPanel( m_jlcCard );
    wxBoxSizer* specPad = new wxBoxSizer( wxHORIZONTAL );
    wxBoxSizer* specRow = new wxBoxSizer( wxHORIZONTAL );

    m_jlcSummaryText = new wxStaticText( m_jlcSpecStrip, wxID_ANY, wxEmptyString,
                                         wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END );
    m_jlcSummaryText->SetName( wxS( "LixteenMacMuted" ) );
    LixteenSetWindowFontRole( m_jlcSummaryText, LIXTEEN_FONT_ROLE::BODY_SECONDARY );
    specRow->Add( m_jlcSummaryText, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 12 ) );

    m_jlcSyncStatusText = new wxStaticText( m_jlcSpecStrip, wxID_ANY, _( "内置基线 · 支持实时刷新" ) );
    m_jlcSyncStatusText->SetName( wxS( "LixteenMacMuted" ) );
    LixteenSetWindowFontRole( m_jlcSyncStatusText, LIXTEEN_FONT_ROLE::CAPTION );
    specRow->Add( m_jlcSyncStatusText, 0, wxALIGN_CENTER_VERTICAL );

    specPad->Add( specRow, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );
    m_jlcSpecStrip->SetSizer( specPad );

    cardCol->Add( m_jlcSpecStrip, 0, wxEXPAND | wxALL, FromDIP( 12 ) );

    rootSizer->Insert( 0, m_jlcCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );

    // Determine initial selection from board / saved project config (supports full 2..32 layers!)
    const int initialCu = m_board ? m_board->GetCopperLayerCount() : 4;
    selectJlcLayerCount( initialCu );

    if( m_frame && !m_frame->Prj().IsNullProject() )
    {
        const std::filesystem::path cfgPath =
            LixteenResolveProjectImpedanceJsonPath( m_frame->Prj().GetProjectFullName() );
        lixteen::pcb::ProjectImpedanceConfig cfg;
        if( !cfgPath.empty() && lixteen::pcb::LoadProjectImpedanceConfig( cfgPath, cfg )
            && !cfg.active_stackup_preset_id.empty() )
        {
            m_activePresetId = cfg.active_stackup_preset_id;
        }
    }

    refreshJlcpcbDropdownsForSelection( true );

    // Try selecting the saved/closest matching preset if not custom
    if( const auto* savedPreset = lixteen::pcb::FindJlcpcbPresetById( m_activePresetId ) )
    {
        selectJlcLayerCount( savedPreset->copper_layers );
        refreshJlcpcbDropdownsForSelection( true );

        const wxString wantT = wxString::Format( wxT( "%.1f mm" ), savedPreset->nominal_thickness_mm );
        for( unsigned i = 0; i < m_jlcThicknessChoice->GetCount(); ++i )
        {
            if( m_jlcThicknessChoice->GetString( i ) == wantT )
            {
                m_jlcThicknessChoice->SetSelection( static_cast<int>( i ) );
                break;
            }
        }
        const wxString wantOz = ( savedPreset->outer_copper_oz >= 1.8 ) ? _( "2 oz 厚铜" ) : _( "1 oz 标准" );
        for( unsigned i = 0; i < m_jlcCopperOzChoice->GetCount(); ++i )
        {
            if( m_jlcCopperOzChoice->GetString( i ) == wantOz )
            {
                m_jlcCopperOzChoice->SetSelection( static_cast<int>( i ) );
                break;
            }
        }
        refreshJlcpcbDropdownsForSelection( false );
        for( size_t i = 0; i < m_jlcPresetIds.size(); ++i )
        {
            if( m_jlcPresetIds[i] == savedPreset->id )
            {
                m_jlcPresetChoice->SetSelection( static_cast<int>( i ) );
                break;
            }
        }
    }
    updateJlcpcbSummaryLabel();
    resizeJlcpcbControlsForDpi();

    m_jlcCard->Bind( wxEVT_DPI_CHANGED, [this]( wxDPIChangedEvent& aEvt )
    {
        resizeJlcpcbControlsForDpi();
        if( m_scGridWin )
        {
            m_scGridWin->Layout();
            m_scGridWin->FitInside();
        }
        aEvt.Skip();
    } );

    m_jlcLayersChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        refreshJlcpcbDropdownsForSelection( true );
        updateJlcpcbSummaryLabel();
        resizeJlcpcbControlsForDpi();
        if( selectedJlcLayerCount() == 0 )
            m_activePresetId = "CUSTOM";
        else
            triggerJlcpcbLiveRefresh( false );
    } );

    m_jlcThicknessChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        refreshJlcpcbDropdownsForSelection( false );
        updateJlcpcbSummaryLabel();
        resizeJlcpcbControlsForDpi();
        triggerJlcpcbLiveRefresh( false );
    } );

    m_jlcCopperOzChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        refreshJlcpcbDropdownsForSelection( false );
        updateJlcpcbSummaryLabel();
        resizeJlcpcbControlsForDpi();
        triggerJlcpcbLiveRefresh( false );
    } );

    m_jlcPresetChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        updateJlcpcbSummaryLabel();
    } );

    m_jlcRefreshBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        triggerJlcpcbLiveRefresh( true );
    } );

    m_jlcApplyBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        const int sel = m_jlcPresetChoice ? m_jlcPresetChoice->GetSelection() : wxNOT_FOUND;
        if( sel != wxNOT_FOUND && static_cast<size_t>( sel ) < m_jlcPresetIds.size() )
        {
            ApplyJlcpcbStackupPreset( m_jlcPresetIds[static_cast<size_t>( sel )] );
        }
    } );

    // Gentle background live sync for the active board's layer/thickness
    triggerJlcpcbLiveRefresh( false );
}


void PANEL_SETUP_BOARD_STACKUP::refreshJlcpcbDropdownsForSelection( bool aSelectDefaultForLayers )
{
    if( !m_jlcLayersChoice || !m_jlcThicknessChoice || !m_jlcCopperOzChoice || !m_jlcPresetChoice )
        return;

    const int  layers   = selectedJlcLayerCount();
    const bool isCustom = ( layers < 2 );

    m_jlcThicknessChoice->Enable( !isCustom );
    m_jlcCopperOzChoice->Enable( !isCustom );
    m_jlcPresetChoice->Enable( !isCustom );
    if( m_jlcApplyBtn )
        m_jlcApplyBtn->Enable( !isCustom );
    if( m_jlcRefreshBtn )
        m_jlcRefreshBtn->Enable( layers >= 4 );

    if( isCustom )
    {
        m_jlcPresetChoice->Clear();
        m_jlcPresetChoice->Append( _( "自由编辑下方每层厚度与介电常数 εr" ) );
        m_jlcPresetChoice->SetSelection( 0 );
        m_jlcPresetIds.clear();
        return;
    }

    const auto byLayer = lixteen::pcb::FilterJlcpcbPresets( layers );
    wxString   prevT   = m_jlcThicknessChoice->GetStringSelection();
    wxString   prevOz  = m_jlcCopperOzChoice->GetStringSelection();
    std::string prevId;
    if( const int ps = m_jlcPresetChoice->GetSelection();
        ps != wxNOT_FOUND && static_cast<size_t>( ps ) < m_jlcPresetIds.size() )
    {
        prevId = m_jlcPresetIds[static_cast<size_t>( ps )];
    }

    m_jlcThicknessChoice->Clear();
    std::vector<double> thicks = lixteen::pcb::SupportedJlcpcbThicknessesForLayers( layers );
    for( const auto& p : byLayer )
    {
        if( std::none_of( thicks.begin(), thicks.end(),
                          [&]( double v ) { return std::abs( v - p.nominal_thickness_mm ) < 0.05; } ) )
        {
            thicks.push_back( p.nominal_thickness_mm );
        }
    }
    std::sort( thicks.begin(), thicks.end() );
    int          tSel       = 0;
    const double preferredT = ( layers <= 14 ) ? 1.6 : ( layers <= 20 ? 2.0 : ( layers <= 26 ? 2.5 : 3.0 ) );
    for( size_t i = 0; i < thicks.size(); ++i )
    {
        const wxString ts = wxString::Format( wxT( "%.1f mm" ), thicks[i] );
        m_jlcThicknessChoice->Append( ts );
        if( !aSelectDefaultForLayers && ts == prevT )
            tSel = static_cast<int>( i );
        else if( aSelectDefaultForLayers && std::abs( thicks[i] - preferredT ) < 0.06 )
            tSel = static_cast<int>( i );
    }
    if( m_jlcThicknessChoice->GetCount() > 0 )
        m_jlcThicknessChoice->SetSelection( tSel );

    const double chosenThick = thicks.empty() ? 1.6 : thicks[static_cast<size_t>( tSel )];

    m_jlcCopperOzChoice->Clear();
    std::vector<double> ozList = { 1.0 };
    if( layers <= 8 )
        ozList.push_back( 2.0 );
    for( const auto& p : byLayer )
    {
        if( std::abs( p.nominal_thickness_mm - chosenThick ) > 0.08 )
            continue;
        if( std::none_of( ozList.begin(), ozList.end(),
                          [&]( double v ) { return std::abs( v - p.outer_copper_oz ) < 0.2; } ) )
        {
            ozList.push_back( p.outer_copper_oz );
        }
    }
    std::sort( ozList.begin(), ozList.end() );
    int ozSel = 0;
    for( size_t i = 0; i < ozList.size(); ++i )
    {
        const wxString ozs = ( ozList[i] >= 1.8 ) ? _( "2 oz 厚铜" ) : _( "1 oz 标准" );
        m_jlcCopperOzChoice->Append( ozs );
        if( !aSelectDefaultForLayers && ozs == prevOz )
            ozSel = static_cast<int>( i );
    }
    m_jlcCopperOzChoice->SetSelection( ozSel );
    const double chosenOz = ozList[static_cast<size_t>( ozSel )];

    auto filtered = lixteen::pcb::FilterJlcpcbPresets( layers, chosenThick, chosenOz );
    if( filtered.empty() )
        filtered = lixteen::pcb::FilterJlcpcbPresets( layers, 0.0, chosenOz );
    if( filtered.empty() )
        filtered = byLayer;

    m_jlcPresetChoice->Clear();
    m_jlcPresetIds.clear();
    int restoreSel = 0;
    for( size_t i = 0; i < filtered.size(); ++i )
    {
        const auto& p = filtered[i];
        m_jlcPresetChoice->Append( wxString::FromUTF8( p.display_name ) );
        m_jlcPresetIds.push_back( p.id );
        if( !prevId.empty() && p.id == prevId )
            restoreSel = static_cast<int>( i );
    }
    if( m_jlcPresetChoice->GetCount() > 0 )
        m_jlcPresetChoice->SetSelection( restoreSel );
    if( m_jlcApplyBtn )
        m_jlcApplyBtn->Enable( !m_jlcPresetIds.empty() );
}


void PANEL_SETUP_BOARD_STACKUP::updateJlcpcbSummaryLabel()
{
    if( !m_jlcSummaryText )
        return;

    const bool isImperial = m_frame && EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );
    const int  layers     = selectedJlcLayerCount();
    if( layers < 2 )
    {
        const auto snap = BuildCurrentStackupSnapshot();
        m_jlcLiveBadgeText = wxString::Format( _( "自定义 · %d层 · %.2f mm" ),
                                               snap.copper_layer_count, snap.TotalThicknessMm() );
        updateJlcpcbLiveBadgeSize();
        if( isImperial )
        {
            m_jlcSummaryText->SetLabel( wxString::Format(
                    _( "当前自定义层叠：%d层铜板 · 估算总厚 %.1f mil（可在下方修改各层材质/厚度/εr）" ),
                    snap.copper_layer_count, snap.TotalThicknessMm() / 0.0254 ) );
        }
        else
        {
            m_jlcSummaryText->SetLabel( wxString::Format(
                    _( "当前自定义层叠：%d层铜板 · 估算总厚 %.2f mm（可在下方修改各层材质/厚度/εr）" ),
                    snap.copper_layer_count, snap.TotalThicknessMm() ) );
        }
        return;
    }

    const int pSel = m_jlcPresetChoice ? m_jlcPresetChoice->GetSelection() : wxNOT_FOUND;
    if( pSel != wxNOT_FOUND && static_cast<size_t>( pSel ) < m_jlcPresetIds.size() )
    {
        if( const auto* p = lixteen::pcb::FindJlcpcbPresetById( m_jlcPresetIds[static_cast<size_t>( pSel )] ) )
        {
            const wxString ozLbl = ( p->outer_copper_oz >= 1.8 ) ? wxS( "2 oz" ) : wxS( "1 oz" );
            m_jlcLiveBadgeText = wxString::Format( _( "%d层 · %.1f mm · %s · 共%zu项" ),
                                                   p->copper_layers, p->nominal_thickness_mm, ozLbl,
                                                   m_jlcPresetIds.size() );
            updateJlcpcbLiveBadgeSize();
            if( isImperial )
            {
                m_jlcSummaryText->SetLabel( wxString::Format(
                        _( "叠构规格：%s (标称总厚 %.1f mil)" ),
                        wxString::FromUTF8( p->short_badge ),
                        p->nominal_thickness_mm / 0.0254 ) );
            }
            else
            {
                m_jlcSummaryText->SetLabel( wxString::FromUTF8( "叠构规格：" + p->short_badge ) );
            }
            return;
        }
    }
    m_jlcLiveBadgeText = wxString::Format( _( "%d层 · 待同步" ), layers );
    updateJlcpcbLiveBadgeSize();
    m_jlcSummaryText->SetLabel( _( "请选择嘉立创层数、板厚与叠构型号，或点击「刷新叠构」获取官网最新规格" ) );
}


bool PANEL_SETUP_BOARD_STACKUP::ApplyJlcpcbStackupPreset( const std::string& aPresetId )
{
    const lixteen::pcb::JlcpcbStackupPreset* preset = lixteen::pcb::FindJlcpcbPresetById( aPresetId );
    if( !preset )
        return false;

    const int targetCu = preset->copper_layers;
    if( m_choiceCopperLayers )
        m_choiceCopperLayers->SetSelection( std::max( 0, ( targetCu / 2 ) - 1 ) );

    updateCopperLayerCount();
    if( m_panelLayers && m_panelLayers->IsInitialized() )
        m_panelLayers->SyncCopperLayers( targetCu );

    if( m_impedanceControlled )
        m_impedanceControlled->SetValue( true );

    // Apply all dielectric & copper thicknesses and materials onto m_stackup descriptors
    for( BOARD_STACKUP_ITEM* item : m_stackup.GetList() )
    {
        if( !item )
            continue;

        if( item->GetType() == BS_ITEM_TYPE_SOLDERMASK )
        {
            const double smMm = ( item->GetBrdLayerId() == B_Mask )
                                    ? preset->stackup.bottom_soldermask_mm
                                    : preset->stackup.top_soldermask_mm;
            item->SetThickness( pcbIUScale.mmToIU( smMm ), 0 );
            item->SetEpsilonR( preset->stackup.soldermask_er, 0 );
        }
        else if( item->GetType() == BS_ITEM_TYPE_COPPER )
        {
            const PCB_LAYER_ID lid   = item->GetBrdLayerId();
            int                cuIdx = -1;
            if( lid == F_Cu )
                cuIdx = 0;
            else if( lid == B_Cu )
                cuIdx = targetCu - 1;
            else if( lid >= In1_Cu && lid <= In30_Cu && ( lid - In1_Cu ) % 2 == 0 )
                cuIdx = 1 + ( lid - In1_Cu ) / 2;

            if( cuIdx >= 0 && cuIdx < static_cast<int>( preset->stackup.copper_layers.size() ) )
            {
                const auto& srcCu = preset->stackup.copper_layers[static_cast<size_t>( cuIdx )];
                item->SetThickness( pcbIUScale.mmToIU( srcCu.thickness_mm ), 0 );
                item->SetMaterial( wxT( "Copper" ), 0 );
            }
        }
        else if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
        {
            const int dIdx = item->GetDielectricLayerId() - 1;
            if( dIdx >= 0 && dIdx < static_cast<int>( preset->stackup.dielectrics.size() ) )
            {
                while( item->GetSublayersCount() > 1 )
                    item->RemoveDielectricPrms( item->GetSublayersCount() - 1 );

                const auto& srcD = preset->stackup.dielectrics[static_cast<size_t>( dIdx )];
                item->SetTypeName( srcD.type_name == "core" ? KEY_CORE : KEY_PREPREG );
                item->SetMaterial( wxString::FromUTF8( srcD.material ), 0 );
                item->SetThickness( pcbIUScale.mmToIU( srcD.thickness_mm ), 0 );
                item->SetEpsilonR( srcD.epsilon_r, 0 );
                item->SetLossTangent( srcD.loss_tangent, 0 );
                item->SetThicknessLocked( srcD.type_name != "core", 0 );
            }
        }
    }

    m_activePresetId = preset->id;

    // Sync JLCPCB guided dropdown controls to reflect applied preset (full 2..32 layers)
    if( m_jlcLayersChoice )
    {
        selectJlcLayerCount( targetCu );
        refreshJlcpcbDropdownsForSelection( true );

        const wxString wantT = wxString::Format( wxT( "%.1f mm" ), preset->nominal_thickness_mm );
        for( unsigned i = 0; i < m_jlcThicknessChoice->GetCount(); ++i )
        {
            if( m_jlcThicknessChoice->GetString( i ) == wantT )
            {
                m_jlcThicknessChoice->SetSelection( static_cast<int>( i ) );
                break;
            }
        }
        const wxString wantOz = ( preset->outer_copper_oz >= 1.8 ) ? _( "2 oz 厚铜" ) : _( "1 oz 标准" );
        for( unsigned i = 0; i < m_jlcCopperOzChoice->GetCount(); ++i )
        {
            if( m_jlcCopperOzChoice->GetString( i ) == wantOz )
            {
                m_jlcCopperOzChoice->SetSelection( static_cast<int>( i ) );
                break;
            }
        }
        refreshJlcpcbDropdownsForSelection( false );
        for( size_t i = 0; i < m_jlcPresetIds.size(); ++i )
        {
            if( m_jlcPresetIds[i] == preset->id )
            {
                m_jlcPresetChoice->SetSelection( static_cast<int>( i ) );
                break;
            }
        }
    }

    rebuildLayerStackPanel( false );
    if( m_choiceCopperLayers )
        m_choiceCopperLayers->SetSelection( std::max( 0, ( targetCu / 2 ) - 1 ) );
    if( m_impedanceControlled )
        m_impedanceControlled->SetValue( true );

    synchronizeWithBoard( false );
    computeBoardThickness();
    updateJlcpcbSummaryLabel();

    const bool dark = PgmOrNull() && Pgm().GetCommonSettings()
                      && ( Pgm().GetCommonSettings()->m_Appearance.app_theme == APP_THEME::DARK );
    ApplyThemeColors( dark );
    Layout();

    notifyLiveStackupChanged();
    if( m_onStackupChangedCb )
        m_onStackupChangedCb();

    return true;
}


void PANEL_SETUP_BOARD_STACKUP::ApplyThemeColors( bool /*aDark*/ )
{
    wxWindowUpdateLocker      themeLock( this );
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    LixteenApplyRecursiveDialogTheme( this, false );
    SetBackgroundColour( pal.chromeBg );
    if( m_jlcCard )
    {
        m_jlcCard->SetBackgroundColour( pal.cardBg );
        m_jlcCard->SetForegroundColour( pal.textPrimary );
        const wxColour stripBg = pal.dark ? wxColour( 39, 44, 54 )
                                          : ( pal.mode == LIXTEEN_THEME_MODE::EYECARE
                                                  ? wxColour( 231, 240, 233 )
                                                  : wxColour( 243, 245, 249 ) );
        if( m_jlcSpecStrip )
        {
            m_jlcSpecStrip->SetBackgroundColour( stripBg );
            m_jlcSpecStrip->Refresh( false );
        }
        if( m_jlcSummaryText )
        {
            m_jlcSummaryText->SetBackgroundColour( stripBg );
            m_jlcSummaryText->SetForegroundColour( pal.textSecondary );
        }
        if( m_jlcSyncStatusText )
        {
            m_jlcSyncStatusText->SetBackgroundColour( stripBg );
            m_jlcSyncStatusText->SetForegroundColour( pal.textSecondary );
        }
        if( m_jlcLiveBadge )
            m_jlcLiveBadge->Refresh( false );
        if( m_jlcApplyBtn )
        {
            m_jlcApplyBtn->SetName( wxS( "LixteenSoftBlueBtn" ) );
            m_jlcApplyBtn->SetBackgroundColour( pal.accentBlueSoftBg );
            m_jlcApplyBtn->SetForegroundColour( pal.accentBlueSoftFg );
            m_jlcApplyBtn->Refresh( false );
        }
        if( m_jlcRefreshBtn )
        {
            m_jlcRefreshBtn->SetBackgroundColour( pal.btnCapsuleBg );
            m_jlcRefreshBtn->SetForegroundColour( pal.textPrimary );
            m_jlcRefreshBtn->Refresh( false );
        }
        if( m_jlcAutoRecalcCb )
        {
            m_jlcAutoRecalcCb->SetBackgroundColour( pal.cardBg );
            m_jlcAutoRecalcCb->SetForegroundColour( pal.textPrimary );
            m_jlcAutoRecalcCb->Refresh( false );
        }
        m_jlcCard->Refresh( false );
    }
    if( m_scGridWin )
    {
        m_scGridWin->SetBackgroundColour( pal.cardBg );
        m_scGridWin->Refresh( false );
    }
    Refresh( false );
}


