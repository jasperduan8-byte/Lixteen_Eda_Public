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
            int                cuIdx = 0;
            if( lid == F_Cu )
                cuIdx = 0;
            else if( lid == B_Cu )
                cuIdx = std::max( 1, snap.copper_layer_count - 1 );
            else if( lid >= In1_Cu && lid <= In30_Cu )
                cuIdx = 1 + ( lid - In1_Cu );

            if( cuIdx < snap.copper_layer_count )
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
                cu.thickness_mm  = ( tMm > 0.001 ) ? tMm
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
                    const double st = std::max( 0.005, pcbIUScale.IUTomm( item->GetThickness( sub ) ) );
                    const double er = std::max( 1.0, item->GetEpsilonR( sub ) );
                    totalT += st;
                    seriesDenom += st / er;
                }
                IndexedDielectric entry;
                entry.id              = dId;
                entry.dl.type_name    = ( item->GetTypeName() == KEY_CORE ) ? "core" : "prepreg";
                entry.dl.material     = std::string( item->GetMaterial( 0 ).ToUTF8() );
                entry.dl.thickness_mm = std::max( 0.02, totalT );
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
        // Pre-seed Resource Han Rounded CN on m_scGridWin BEFORE building any layer rows so all
        // 340+ child HWNDs (especially 17 owner-drawn wxBitmapComboBoxes × 13 slots) inherit the
        // exact target font at Win32 CreateWindowExW time — zero post-hoc WM_SETFONT slot rebuilds!
        m_scGridWin->SetFont( ctrlFont );
        m_scGridWin->SetWindowStyleFlag( m_scGridWin->GetWindowStyleFlag() | wxCLIP_CHILDREN );
        // m_fgGridSizer has 9 fixed-width columns and 0 growable cols/rows: its cell coordinates
        // depend only on layer data/units/DPI, NOT on m_scGridWin's viewport size! Disabling
        // auto-layout prevents WM_SIZE from calling GetBestSize + SetWindowPos across 340+ child
        // HWNDs on every single pixel of dialog resize while wxScrollHelper still adjusts scrollbars.
        m_scGridWin->SetAutoLayout( false );
    }

    m_panel1->SetBorders( false, false, true, true );

    if( m_panelLayers )
        m_panelLayers->SetPhysicalStackupPanel( this );

    m_enabledLayers = m_board->GetEnabledLayers() & BOARD_STACKUP::StackupAllowedBrdLayers();

    // Use a good size for color swatches (icons) in this dialog
    m_colorSwatchesSize = wxSize( 14, 14 );
    m_colorIconsSize = wxSize( 24, 14 );

    // Calculates a good size for wxTextCtrl to enter Epsilon R and Loss tan
    // ("0.0000000" + margins) with Apple macOS rounded breathing height
    m_numericFieldsSize = GetTextExtent( wxT( "X.XXXXXXX" ) );
    m_numericFieldsSize.x = std::max( m_numericFieldsSize.x, FromDIP( 68 ) );
    m_numericFieldsSize.y = FromDIP( 26 );

    // Calculates a minimal size for wxTextCtrl to enter a dim with units
    // ("000.0000000 mils" + margins)
    m_numericTextCtrlSize = GetTextExtent( wxT( "XXX.XXXXXXX mils" ) );
    m_numericTextCtrlSize.x = std::max( m_numericTextCtrlSize.x, FromDIP( 104 ) );
    m_numericTextCtrlSize.y = FromDIP( 26 );

    if( m_fgGridSizer )
    {
        m_fgGridSizer->SetVGap( FromDIP( 5 ) );
        m_fgGridSizer->SetHGap( FromDIP( 6 ) );
    }

    // The grid column containing the lock checkbox is kept to a minimal
    // size. So we use a wxStaticBitmap: set the bitmap itself
    m_bitmapLockThickness->SetBitmap( KiBitmapBundle( BITMAPS::locked ) );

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

    // Enforce consistent Chinese stackup grid headers (avoid shared PO "Thickness"->"线宽" collision)
    if( m_staticTextLayer )     m_staticTextLayer->SetLabel( wxEmptyString );
    if( m_staticTextLayerId )   m_staticTextLayerId->SetLabel( _( "层名称" ) );
    if( m_staticTextType )      m_staticTextType->SetLabel( _( "类型" ) );
    if( m_staticTextMaterial )  m_staticTextMaterial->SetLabel( _( "材料" ) );
    if( m_staticTextThickness ) m_staticTextThickness->SetLabel( _( "厚度" ) );
    if( m_staticTextColor )     m_staticTextColor->SetLabel( _( "颜色" ) );
    if( m_staticTextEpsilonR )  m_staticTextEpsilonR->SetLabel( _( "介电常数 εr" ) );
    if( m_staticTextLossTg )    m_staticTextLossTg->SetLabel( _( "损耗角 tanδ" ) );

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
        // Hide m_scGridWin while batch-creating 200+ row HWNDs to avoid Win32 O(N^2) visible
        // sibling clip-region updates and UIAutomation EVENT_OBJECT_SHOW notifications!
        if( m_scGridWin )
            m_scGridWin->Hide();
        buildLayerStackPanel( true );
        synchronizeWithBoard( true );
        computeBoardThickness();
        buildJlcpcbGuidedCard();
        if( m_scGridWin )
        {
            m_scGridWin->Layout();
            m_scGridWin->FitInside();
            m_scGridWin->Show();
        }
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
    EDA_UNITS    newUnits = m_frame->GetUserUnits();
    EDA_IU_SCALE scale = m_frame->GetIuScale();

    auto convert =
            [&]( wxTextCtrl* aTextCtrl )
            {
                wxString str = aTextCtrl->GetValue();
                long long int temp = EDA_UNIT_UTILS::UI::ValueFromString( scale, m_lastUnits, str );
                str = EDA_UNIT_UTILS::UI::StringFromValue( scale, newUnits, temp, true );

                // Don't use SetValue(); we don't want a bunch of event propagation as the actual
                // value hasn't changed, only its presentation.
                aTextCtrl->ChangeValue( str );
            };

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_item.m_Item;

        if( item->IsThicknessEditable() && item->IsEnabled() )
            convert( static_cast<wxTextCtrl*>( ui_item.m_ThicknessCtrl ) );
    }

    convert( m_tcCTValue );

    m_lastUnits = newUnits;
    updateJlcpcbSummaryLabel();
    if( m_scGridWin )
    {
        m_scGridWin->Layout();
        m_scGridWin->FitInside();
    }

    event.Skip();
}


void PANEL_SETUP_BOARD_STACKUP::onCopperLayersSelCount( wxCommandEvent& event )
{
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
    Layout();
}


void PANEL_SETUP_BOARD_STACKUP::onAdjustDielectricThickness( wxCommandEvent& event )
{
    // The list of items that can be modified:
    std::vector< BOARD_STACKUP_ROW_UI_ITEM* > items_candidate;

    // Some dielectric layers can have a locked thickness, so calculate the min
    // acceptable thickness
    int min_thickness = 0;

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_item.m_Item;

        if( !item->IsThicknessEditable() || !ui_item.m_isEnabled )
            continue;

        // We are looking for locked thickness items only:
        wxCheckBox* cb_box = dynamic_cast<wxCheckBox*> ( ui_item.m_ThicknessLockCtrl );

        if( cb_box && !cb_box->GetValue() )
        {
            items_candidate.push_back( &ui_item );
            continue;
        }

        wxTextCtrl* textCtrl = static_cast<wxTextCtrl*>( ui_item.m_ThicknessCtrl );

        int item_thickness = m_frame->ValueFromString( textCtrl->GetValue() );
        min_thickness += item_thickness;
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
        wxMessageBox( wxString::Format( _("Value too small (min value %s)." ),
                                        m_frame->StringFromValue( min_thickness, true ) ) );
        return;
    }

    // Now adjust not locked dielectric thickness layers:

    if( items_candidate.size() )
        setDefaultLayerWidths( iu_thickness );
    else
        wxMessageBox( _( "All dielectric  thickness layers are locked" ) );

    computeBoardThickness();
}


void PANEL_SETUP_BOARD_STACKUP::disconnectEvents()
{
	// Disconnect Events connected to items in m_controlItemsList
    for( wxControl* item: m_controlItemsList )
    {
        wxBitmapComboBox* cb = dynamic_cast<wxBitmapComboBox*>( item );

        if( cb )
        {
            cb->Disconnect( wxEVT_COMMAND_COMBOBOX_SELECTED,
                            wxCommandEventHandler( PANEL_SETUP_BOARD_STACKUP::onColorSelected ),
                            nullptr, this );
        }

        wxButton* matButt = dynamic_cast<wxButton*>( item );

        if( matButt )
        {
            matButt->Disconnect( wxEVT_COMMAND_BUTTON_CLICKED,
                                 wxCommandEventHandler( PANEL_SETUP_BOARD_STACKUP::onMaterialChange ),
                                 nullptr, this );
        }

        wxTextCtrl* textCtrl = dynamic_cast<wxTextCtrl*>( item );

        if( textCtrl )
        {
            textCtrl->Disconnect( wxEVT_COMMAND_TEXT_UPDATED,
                                  wxCommandEventHandler( PANEL_SETUP_BOARD_STACKUP::onThicknessChange ),
                                  nullptr, this );
        }
    }
}


void PANEL_SETUP_BOARD_STACKUP::onAddDielectricLayer( wxCommandEvent& event )
{
    wxArrayString headers;
    headers.Add( _( "Layers" ) );

    // Build Dielectric layers list:
    std::vector<wxArrayString> d_list;
    std::vector<int>           rows;  // indexes of row values for each selectable item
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
                                              item.m_SubItem+1,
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
        row = rows[ dlg.GetSelection() ];

        BOARD_STACKUP_ITEM* brd_stackup_item = m_rowUiItemsList[row].m_Item;
        int new_sublayer = m_rowUiItemsList[row].m_SubItem;

        // Insert a new item after the selected item
        brd_stackup_item->AddDielectricPrms( new_sublayer+1 );

        rebuildLayerStackPanel();
        computeBoardThickness();
    }
}


void PANEL_SETUP_BOARD_STACKUP::onRemoveDielectricLayer( wxCommandEvent& event )
{
    wxArrayString headers;
    headers.Add( _( "Layers" ) );

    // Build deletable Dielectric layers list.
    // A layer can be deleted if there are 2 (or more) dielectric sub-layers
    // between 2 copper layers
    std::vector<wxArrayString> d_list;
    std::vector<int>           rows;      // indexes of row values for each selectable item
    int                        row = 0;   // row index in m_rowUiItemsList of items in choice list

    // Build the list of dielectric layers:
    for( BOARD_STACKUP_ITEM* item : m_stackup.GetList() )
    {
        if( !item->IsEnabled() || item->GetType() != BS_ITEM_TYPE_DIELECTRIC ||
            item->GetSublayersCount() <= 1 )
        {
            row++;
            continue;
        }

        for( int ii = 0; ii < item->GetSublayersCount(); ii++ )
        {
            wxArrayString d_item;

            d_item.Add( wxString::Format( _( "Layer '%s' sublayer %d/%d" ),
                                          item->FormatDielectricLayerName(),
                                          ii+1,
                                          item->GetSublayersCount() ) );

            d_list.emplace_back( d_item );
            rows.push_back( row++ );
        }
    }

    EDA_LIST_DIALOG dlg( PAGED_DIALOG::GetDialog( this ), _( "Remove Dielectric Layer" ),
                         headers, d_list, wxEmptyString,
                         false /* do not sort the list: it is **expected** in stackup order */ );
    dlg.SetListLabel( _( "Select layer to remove:" ) );
    dlg.HideFilter();

    if( dlg.ShowModal() == wxID_OK && dlg.GetSelection() >= 0 )
    {
        row = rows[ dlg.GetSelection() ];
        BOARD_STACKUP_ITEM* brd_stackup_item = m_rowUiItemsList[ row ].m_Item;
        int                 sublayer = m_rowUiItemsList[ row ].m_SubItem;

        // Remove the selected sub item for the selected dielectric layer
        brd_stackup_item->RemoveDielectricPrms( sublayer );

        rebuildLayerStackPanel();
        computeBoardThickness();
    }
}


void PANEL_SETUP_BOARD_STACKUP::onRemoveDielUI( wxUpdateUIEvent& event )
{
    // The m_buttonRemoveDielectricLayer wxButton is enabled only if a dielectric
    // layer can be removed, i.e. if dielectric layers have sublayers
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

    // Build a ASCII representation of stackup and copy it in the clipboard
    wxString report = BuildStackupReport( m_stackup, m_frame->GetUserUnits() );

    wxLogNull doNotLog; // disable logging of failed clipboard actions

    if( wxTheClipboard->Open() )
    {
        // This data objects are held by the clipboard,
        // so do not delete them in the app.
        wxTheClipboard->SetData( new wxTextDataObject( report ) );
        wxTheClipboard->Flush(); // Allow data to be available after closing KiCad
        wxTheClipboard->Close();
    }
}


wxColor PANEL_SETUP_BOARD_STACKUP::GetSelectedColor( int aRow ) const
{
    const BOARD_STACKUP_ROW_UI_ITEM& row = m_rowUiItemsList[aRow];
    const BOARD_STACKUP_ITEM*        item = row.m_Item;
    const wxBitmapComboBox*          choice = dynamic_cast<wxBitmapComboBox*>( row.m_ColorCtrl );
    int                              idx = choice ? choice->GetSelection() : 0;

    if( IsCustomColorIdx( item->GetType(), idx ) )
        return m_rowUiItemsList[aRow].m_UserColor.ToColour();
    else
        return GetStandardColor( item->GetType(), idx ).ToColour();
}


void PANEL_SETUP_BOARD_STACKUP::setDefaultLayerWidths( int targetThickness )
{
    // This function tries to set the PCB thickness to the parameter and uses a fixed prepreg thickness
    // of 0.1 mm. The core thickness is calculated accordingly as long as it also stays above 0.1mm.
    // If the core thickness would be smaller than the default pregreg thickness given here,
    // both are reduced towards zero to arrive at the correct PCB width
    const int prePregDefaultThickness = pcbIUScale.mmToIU( 0.1 );

    int copperLayerCount = GetCopperLayerCount();

    // This code is for a symmetrical PCB stackup with even copper layer count
    // If asymmetric stackups were to be implemented, the following layer count calculations
    // for dielectric/core layers might need adjustments.
    wxASSERT( copperLayerCount % 2 == 0 );

    int  dielectricLayerCount = copperLayerCount - 1;
    int  coreLayerCount = copperLayerCount / 2 - 1;

    wxASSERT( dielectricLayerCount > 0 );

    bool currentLayerIsCore = false;

    // start with prepreg layer on the outside, except when creating two-layer-board
    if( copperLayerCount == 2 )
    {
        coreLayerCount = 1;
        currentLayerIsCore = true;
    }

    wxASSERT( coreLayerCount > 0 );

    int prePregLayerCount = dielectricLayerCount - coreLayerCount;

    int totalWidthOfFixedItems = 0;

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_item.m_Item;

        if( !item->IsThicknessEditable() || !ui_item.m_isEnabled )
            continue;

        wxCheckBox* cbLock = dynamic_cast<wxCheckBox*>( ui_item.m_ThicknessLockCtrl );
        wxChoice*   layerType = dynamic_cast<wxChoice*>( ui_item.m_LayerTypeCtrl );

        if( ( item->GetType() == BS_ITEM_TYPE_DIELECTRIC && !layerType )
            || item->GetType() == BS_ITEM_TYPE_SOLDERMASK
            || item->GetType() == BS_ITEM_TYPE_COPPER
            || ( cbLock && cbLock->GetValue() ) )
        {
            // secondary dielectric layers, mask and copper layers and locked layers will be
            // counted as fixed width
            wxTextCtrl* textCtrl = static_cast<wxTextCtrl*>( ui_item.m_ThicknessCtrl );
            int         item_thickness = m_frame->ValueFromString( textCtrl->GetValue() );

            totalWidthOfFixedItems += item_thickness;
        }
    }

    // Width that hasn't been allocated by fixed items
    int remainingWidth = targetThickness
                            - totalWidthOfFixedItems
                            - ( prePregDefaultThickness * prePregLayerCount );

    int prePregThickness = prePregDefaultThickness;
    int coreThickness = remainingWidth / coreLayerCount;

    if( coreThickness < prePregThickness )
    {
        // There's not enough room for prepreg and core layers of at least 0.1 mm, so adjust both down
        remainingWidth = targetThickness - totalWidthOfFixedItems;
        prePregThickness = coreThickness = std::max( 0, remainingWidth / dielectricLayerCount );
    }

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_item.m_Item;

        if( item->GetType() != BS_ITEM_TYPE_DIELECTRIC || !ui_item.m_isEnabled )
            continue;

        wxChoice* layerType = dynamic_cast<wxChoice*>( ui_item.m_LayerTypeCtrl );

        if( !layerType )
        {
            // ignore secondary dielectric layers
            continue;
        }

        wxCheckBox* cbLock = dynamic_cast<wxCheckBox*>( ui_item.m_ThicknessLockCtrl );

        if( cbLock && cbLock->GetValue() )
        {
            currentLayerIsCore = !currentLayerIsCore;

            // Don't override width of locked layer
            continue;
        }

        int layerThickness = currentLayerIsCore ? coreThickness : prePregThickness;

        wxTextCtrl* textCtrl = static_cast<wxTextCtrl*>( ui_item.m_ThicknessCtrl );
        layerType->SetSelection( currentLayerIsCore ? 0 : 1 );
        textCtrl->SetValue( m_frame->StringFromValue( layerThickness ) );

        currentLayerIsCore = !currentLayerIsCore;
    }
}


int PANEL_SETUP_BOARD_STACKUP::computeBoardThickness()
{
    int thickness = 0;

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_item.m_Item;

        if( !item->IsThicknessEditable() || !ui_item.m_isEnabled )
            continue;

        wxTextCtrl* textCtrl = static_cast<wxTextCtrl*>( ui_item.m_ThicknessCtrl );
        int         item_thickness = m_frame->ValueFromString( textCtrl->GetValue() );

        thickness += item_thickness;
    }

    wxString thicknessStr = m_frame->StringFromValue( thickness, true );

    // The text in the event will translate to the value for the text control
    // and is only updated if it changed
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
    const BOARD_STACKUP&   brd_stackup = m_brdSettings->GetStackupDescriptor();

    if( aFullSync )
    {
        m_choiceCopperLayers->SetSelection( ( m_board->GetCopperLayerCount() / 2 ) - 1 );
        m_impedanceControlled->SetValue( brd_stackup.m_HasDielectricConstrains );
    }

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_row_item : m_rowUiItemsList )
    {
        BOARD_STACKUP_ITEM* item = ui_row_item.m_Item;
        int sub_item = ui_row_item.m_SubItem;

        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
        {
            wxChoice* choice = dynamic_cast<wxChoice*>( ui_row_item.m_LayerTypeCtrl );

            if( choice )
                choice->SetSelection( item->GetTypeName() == KEY_CORE ? 0 : 1 );
        }

        if( item->IsMaterialEditable() )
        {
            wxTextCtrl* matName = dynamic_cast<wxTextCtrl*>( ui_row_item.m_MaterialCtrl );

            if( matName )
            {
                if( IsPrmSpecified( item->GetMaterial( sub_item ) ) )
                    matName->ChangeValue( item->GetMaterial( sub_item ) );
                else
                    matName->ChangeValue( wxGetTranslation( NotSpecifiedPrm() ) );
            }
        }

        if( item->IsThicknessEditable() )
        {
            wxTextCtrl* textCtrl = dynamic_cast<wxTextCtrl*>( ui_row_item.m_ThicknessCtrl );

            if( textCtrl )
                textCtrl->ChangeValue( m_frame->StringFromValue( item->GetThickness( sub_item ), true ) );

            if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
            {
                wxCheckBox* cb_box = dynamic_cast<wxCheckBox*> ( ui_row_item.m_ThicknessLockCtrl );

                if( cb_box )
                    cb_box->SetValue( item->IsThicknessLocked( sub_item ) );
            }
        }

        if( item->IsColorEditable() )
        {
            auto bm_combo = dynamic_cast<wxBitmapComboBox*>( ui_row_item.m_ColorCtrl );
            int  selected = 0;  // The "not specified" item

            if( item->GetColor( sub_item ).StartsWith( wxT( "#" ) ) )  // User defined color
            {
                COLOR4D custom_color( item->GetColor( sub_item ) );

                ui_row_item.m_UserColor = custom_color;

                selected = GetColorUserDefinedListIdx( item->GetType() );

                if( bm_combo )      // Update user color shown in the wxBitmapComboBox
                {
                    bm_combo->SetString( selected, item->GetColor( sub_item ) );
                    wxBitmap layerbmp( m_colorSwatchesSize.x, m_colorSwatchesSize.y );
                    LAYER_PRESENTATION::DrawColorSwatch( layerbmp, COLOR4D(), custom_color );
                    bm_combo->SetItemBitmap( selected, layerbmp );
                }
            }
            else
            {
                if( bm_combo )
                {
                    // Note: don't use bm_combo->FindString() because the combo strings are
                    // translated.
                    for( size_t ii = 0; ii < GetStandardColors( item->GetType() ).size(); ii++ )
                    {
                        if( GetStandardColorName( item->GetType(), ii ) == item->GetColor( sub_item ) )
                        {
                            selected = ii;
                            break;
                        }
                    }
                }
            }

            if( bm_combo )
                bm_combo->SetSelection( selected );
        }

        if( item->HasEpsilonRValue() )
        {
            wxString txt = UIDouble2Str( item->GetEpsilonR( sub_item ) );
            wxTextCtrl* textCtrl = dynamic_cast<wxTextCtrl*>( ui_row_item.m_EpsilonCtrl );

            if( textCtrl )
                textCtrl->ChangeValue( txt );
        }

        if( item->HasLossTangentValue() )
        {
            wxString txt = UIDouble2Str( item->GetLossTangent( sub_item ) );
            wxTextCtrl* textCtrl = dynamic_cast<wxTextCtrl*>( ui_row_item.m_LossTgCtrl );

            if( textCtrl )
                textCtrl->ChangeValue( txt );
        }
    }

    // Now enable/disable stackup items, according to the m_enabledLayers config
    showOnlyActiveLayers();

    updateIconColor();
}


void PANEL_SETUP_BOARD_STACKUP::showOnlyActiveLayers()
{
    wxWindowUpdateLocker gridLock( m_scGridWin );

    // Now enable/disable stackup items, according to the m_enabledLayers config
    // Calculate copper layer count from m_enabledLayers, and *do not use* brd_stackup
    // for that, because it is not necessary up to date
    // (for instance after modifying the layer count from the panel layers in dialog)
    LSET copperMask        = m_enabledLayers & ( LSET::ExternalCuMask() | LSET::InternalCuMask() );
    int  copperLayersCount = copperMask.count();
    int  sizerPos          = 9; // Account for 9 header cells at index 0..8

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_row_item: m_rowUiItemsList )
    {
        bool show_item;
        BOARD_STACKUP_ITEM* item = ui_row_item.m_Item;

        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
            // the m_DielectricLayerId is not a copper layer id, it is a dielectric idx from 1
            show_item = item->GetDielectricLayerId() < copperLayersCount;
        else
            show_item = m_enabledLayers[item->GetBrdLayerId()];

        item->SetEnabled( show_item );

        ui_row_item.m_isEnabled = show_item;

        if( show_item && !ui_row_item.m_Icon )
            lazyBuildRowUI( ui_row_item, sizerPos );

        if( ui_row_item.m_Icon )
        {
            for( int col = 0; col < 9; ++col )
                m_fgGridSizer->Show( static_cast<size_t>( sizerPos + col ), show_item );

            if( ui_row_item.m_MaterialButt )
                ui_row_item.m_MaterialButt->Show( show_item );

            sizerPos += 9;
        }
    }

    if( m_scGridWin )
    {
        m_scGridWin->Layout();
        m_scGridWin->FitInside();
    }
}


wxControl* PANEL_SETUP_BOARD_STACKUP::addSpacer( int aPos )
{
    // Zero-HWND lightweight sizer spacer (eliminates 86 dummy Win32 STATIC HWNDs on 14L boards!)
    m_fgGridSizer->Insert( aPos, 0, 0 );
    return nullptr;
}


void PANEL_SETUP_BOARD_STACKUP::lazyBuildRowUI( BOARD_STACKUP_ROW_UI_ITEM& ui_row_item,
                                                int aPos )
{
    BOARD_STACKUP_ITEM* item = ui_row_item.m_Item;
    int                 sublayerIdx = ui_row_item.m_SubItem;
    int                 row = ui_row_item.m_Row;

    // Add color swatch icon. The color will be updated later,
    // when all widgets are initialized
    wxStaticBitmap* bitmap = new wxStaticBitmap( m_scGridWin, wxID_ANY, wxNullBitmap );
    m_fgGridSizer->Insert( aPos++, bitmap, 0, wxRIGHT|wxALIGN_CENTER_VERTICAL|wxALIGN_RIGHT, 4 );
    ui_row_item.m_Icon = bitmap;

    if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
    {
        wxString lname = item->FormatDielectricLayerName();

        if( item->GetSublayersCount() > 1 )
        {
            lname <<  wxT( "  (" ) << sublayerIdx +1 << wxT( "/" )
                                   << item->GetSublayersCount() << wxT( ")" );
        }

        wxStaticText* st_text = new wxStaticText( m_scGridWin, wxID_ANY, lname );
        m_fgGridSizer->Insert( aPos++, st_text, 0, wxRIGHT|wxALIGN_CENTER_VERTICAL, 2 );
        ui_row_item.m_LayerName = st_text;

        // For a dielectric layer, the layer type choice is not for each sublayer,
        // only for the first (sublayerIdx = 0), and is common to all sublayers
        if( sublayerIdx == 0 )
        {
            wxChoice* choice = new wxChoice( m_scGridWin, wxID_ANY, wxDefaultPosition,
                                             wxSize( FromDIP( 116 ), FromDIP( 26 ) ), m_core_prepreg_choice );
            choice->SetMinSize( wxSize( FromDIP( 116 ), FromDIP( 26 ) ) );
            choice->SetSelection( item->GetTypeName() == KEY_CORE ? 0 : 1 );
            m_fgGridSizer->Insert( aPos++, choice, 1, wxEXPAND|wxLEFT|wxRIGHT|wxALIGN_CENTER_VERTICAL, 2 );

            ui_row_item.m_LayerTypeCtrl = choice;
        }
        else
        {
            ui_row_item.m_LayerTypeCtrl = addSpacer( aPos++ );
        }
    }
    else
    {
        item->SetLayerName( m_board->GetLayerName( item->GetBrdLayerId() ) );
        wxStaticText* st_text =  new wxStaticText( m_scGridWin, wxID_ANY, item->GetLayerName() );
        m_fgGridSizer->Insert( aPos++, st_text, 0, wxLEFT|wxRIGHT|wxALIGN_CENTER_VERTICAL, 1 );
        st_text->Show( true );
        ui_row_item.m_LayerName = st_text;

        wxString lname;

        if( item->GetTypeName() == KEY_COPPER )
            lname = _( "Copper" );
        else
            lname = wxGetTranslation( item->GetTypeName() );

        st_text = new wxStaticText( m_scGridWin, wxID_ANY, lname );
        m_fgGridSizer->Insert( aPos++, st_text, 0, wxLEFT|wxRIGHT|wxALIGN_CENTER_VERTICAL, 2 );
        ui_row_item.m_LayerTypeCtrl = st_text;
    }

    if( item->IsMaterialEditable() )
    {
        wxString matName = item->GetMaterial( sublayerIdx );

        wxBoxSizer* bSizerMat = new wxBoxSizer( wxHORIZONTAL );
       	m_fgGridSizer->Insert( aPos++, bSizerMat, 1, wxRIGHT|wxEXPAND, 4 );
        wxTextCtrl* textCtrl = new wxTextCtrl( m_scGridWin, wxID_ANY );

        if( IsPrmSpecified( matName ) )
            textCtrl->ChangeValue( matName );
        else
            textCtrl->ChangeValue( wxGetTranslation( NotSpecifiedPrm() ) );

        textCtrl->SetMinSize( m_numericTextCtrlSize );
       	bSizerMat->Add( textCtrl, 0, wxALIGN_CENTER_VERTICAL|wxLEFT, 5 );

       	wxButton* m_buttonMat = new wxButton( m_scGridWin, ID_ITEM_MATERIAL+row, _( "..." ),
                                              wxDefaultPosition, wxSize( FromDIP( 26 ), FromDIP( 26 ) ), wxBU_EXACTFIT );
        m_buttonMat->SetMinSize( wxSize( FromDIP( 26 ), FromDIP( 26 ) ) );
       	bSizerMat->Add( m_buttonMat, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP( 4 ) );

        m_buttonMat->Connect( wxEVT_COMMAND_BUTTON_CLICKED,
                              wxCommandEventHandler( PANEL_SETUP_BOARD_STACKUP::onMaterialChange ),
                              nullptr, this );
        m_controlItemsList.push_back( m_buttonMat );

        ui_row_item.m_MaterialCtrl = textCtrl;
        ui_row_item.m_MaterialButt = m_buttonMat;

    }
    else
    {
        ui_row_item.m_MaterialCtrl = addSpacer( aPos++ );
    }

    if( item->IsThicknessEditable() )
    {
        wxTextCtrl* textCtrl = new wxTextCtrl( m_scGridWin, ID_ITEM_THICKNESS+row );
        textCtrl->SetMinSize( m_numericTextCtrlSize );
        textCtrl->ChangeValue( m_frame->StringFromValue( item->GetThickness( sublayerIdx ), true ) );
        m_fgGridSizer->Insert( aPos++, textCtrl, 0, wxLEFT|wxRIGHT|wxALIGN_CENTER_VERTICAL, 2 );
        m_controlItemsList.push_back( textCtrl );
        textCtrl->Connect( wxEVT_COMMAND_TEXT_UPDATED,
                           wxCommandEventHandler( PANEL_SETUP_BOARD_STACKUP::onThicknessChange ),
                           nullptr, this );
        ui_row_item.m_ThicknessCtrl = textCtrl;

        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
        {
            wxCheckBox* cb_box = new wxCheckBox( m_scGridWin, ID_ITEM_THICKNESS_LOCKED+row,
                                                 wxEmptyString );
            cb_box->SetValue( item->IsThicknessLocked( sublayerIdx ) );

            m_fgGridSizer->Insert( aPos++, cb_box, 0,
                                   wxALIGN_CENTER_VERTICAL | wxALIGN_CENTER_HORIZONTAL, 2 );

            ui_row_item.m_ThicknessLockCtrl = cb_box;
        }
        else
        {
            ui_row_item.m_ThicknessLockCtrl = addSpacer( aPos++);
        }
    }
    else
    {
        ui_row_item.m_ThicknessCtrl = addSpacer( aPos++ );
        ui_row_item.m_ThicknessLockCtrl = addSpacer( aPos++ );
    }

    if( item->IsColorEditable() )
    {
        if( item->GetColor( sublayerIdx ).StartsWith( wxT( "#" ) ) )  // User defined color
        {
            ui_row_item.m_UserColor = COLOR4D( item->GetColor( sublayerIdx ) ).ToColour();
        }
        else
            ui_row_item.m_UserColor = GetDefaultUserColor( item->GetType() );

        wxBitmapComboBox* bm_combo = createColorBox( item, row );
        bm_combo->SetMinSize( wxSize( -1, FromDIP( 26 ) ) );
        int               selected = 0;     // The "not specified" item

        m_fgGridSizer->Insert( aPos++, bm_combo, 1, wxLEFT|wxRIGHT|wxALIGN_CENTER_VERTICAL|wxEXPAND, 2 );

        if( item->GetColor( sublayerIdx ).StartsWith( wxT( "#" ) ) )
        {
            selected = GetColorUserDefinedListIdx( item->GetType() );
            bm_combo->SetString( selected, item->GetColor( sublayerIdx ) );
        }
        else
        {
            // Note: don't use bm_combo->FindString() because the combo strings are translated.
            for( size_t ii = 0; ii < GetStandardColors( item->GetType() ).size(); ii++ )
            {
                if( GetStandardColorName( item->GetType(), ii ) == item->GetColor( sublayerIdx ) )
                {
                    selected = ii;
                    break;
                }
            }
        }

        bm_combo->SetSelection( selected );
        ui_row_item.m_ColorCtrl = bm_combo;
    }
    else
    {
        ui_row_item.m_ColorCtrl = addSpacer( aPos++ );
    }

    if( item->HasEpsilonRValue() )
    {
        wxString txt = UIDouble2Str( item->GetEpsilonR( sublayerIdx ) );
        wxTextCtrl* textCtrl = new wxTextCtrl( m_scGridWin, wxID_ANY, wxEmptyString,
                                               wxDefaultPosition, m_numericFieldsSize );
        textCtrl->ChangeValue( txt );
        m_fgGridSizer->Insert( aPos++, textCtrl, 0, wxLEFT|wxRIGHT|wxALIGN_CENTER_VERTICAL, 2 );
        ui_row_item.m_EpsilonCtrl = textCtrl;
    }
    else
    {
        ui_row_item.m_EpsilonCtrl = addSpacer( aPos++ );
    }

    if( item->HasLossTangentValue() )
    {
        wxString txt = UIDouble2Str( item->GetLossTangent( sublayerIdx ) );;
        wxTextCtrl* textCtrl = new wxTextCtrl( m_scGridWin, wxID_ANY, wxEmptyString,
                                               wxDefaultPosition, m_numericFieldsSize );
        textCtrl->ChangeValue( txt );
        m_fgGridSizer->Insert( aPos++, textCtrl, 0, wxLEFT|wxRIGHT|wxALIGN_CENTER_VERTICAL, 2 );
        ui_row_item.m_LossTgCtrl = textCtrl;
    }
    else
    {
        ui_row_item.m_LossTgCtrl = addSpacer( aPos++ );
    }
}


void PANEL_SETUP_BOARD_STACKUP::rebuildLayerStackPanel( bool aRelinkItems )
{
    wxWindowUpdateLocker locker( m_scGridWin );
    m_scGridWin->Hide();

    // Rebuild the stackup for the dialog, after dielectric parameters list is modified
    // (added/removed):

    // First, delete all ui objects, because wxID values will be no longer valid for many widgets
    disconnectEvents();
    m_controlItemsList.clear();

    // Delete widgets (handled by the wxPanel parent)
    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item: m_rowUiItemsList )
    {
        // This remove and delete the current ui_item.m_MaterialCtrl sizer
        if( ui_item.m_MaterialCtrl )
            ui_item.m_MaterialCtrl->SetSizer( nullptr );

        // Delete other widgets
        delete ui_item.m_Icon;             // Color icon in first column (column 1)
        delete ui_item.m_LayerName;        // string shown in column 2
        delete ui_item.m_LayerTypeCtrl;    // control shown in column 3
        delete ui_item.m_MaterialCtrl;     // control shown in column 4, with m_MaterialButt
        delete ui_item.m_MaterialButt;     // control shown in column 4, with m_MaterialCtrl
        delete ui_item.m_ThicknessCtrl;    // control shown in column 5
        delete ui_item.m_ThicknessLockCtrl;// control shown in column 6
        delete ui_item.m_ColorCtrl;        // control shown in column 7
        delete ui_item.m_EpsilonCtrl;      // control shown in column 8
        delete ui_item.m_LossTgCtrl;       // control shown in column 9
    }

    m_rowUiItemsList.clear();

    // In order to recreate a clean grid layer list, we have to delete and
    // recreate the sizer m_fgGridSizer (just deleting items in this size is not enough)
    // therefore we also have to add the "old" title items to the newly recreated m_fgGridSizer:
	m_scGridWin->SetSizer( nullptr );   // This remove and delete the current m_fgGridSizer

    m_fgGridSizer = new wxFlexGridSizer( 0, 9, FromDIP( 6 ), FromDIP( 6 ) );
	m_fgGridSizer->SetFlexibleDirection( wxHORIZONTAL );
	m_fgGridSizer->SetNonFlexibleGrowMode( wxFLEX_GROWMODE_SPECIFIED );
	m_fgGridSizer->SetVGap( FromDIP( 6 ) );
	m_fgGridSizer->SetHGap( FromDIP( 6 ) );
	m_scGridWin->SetSizer( m_fgGridSizer );

    // Re-add "old" title items (order must match lazyBuildRowUI column indices 0..8):
    const int sizer_flags = wxALIGN_CENTER_VERTICAL | wxALL | wxALIGN_CENTER_HORIZONTAL;
	m_fgGridSizer->Add( m_staticTextLayer, 0, sizer_flags, 2 );
	m_fgGridSizer->Add( m_staticTextLayerId, 0, sizer_flags, 5 );
	m_fgGridSizer->Add( m_staticTextType, 0, sizer_flags, 2 );
	m_fgGridSizer->Add( m_staticTextMaterial, 0, sizer_flags, 2 );
	m_fgGridSizer->Add( m_staticTextThickness, 0, sizer_flags, 2 );
	m_fgGridSizer->Add( m_bitmapLockThickness, 0, sizer_flags, 1 );
	m_fgGridSizer->Add( m_staticTextColor, 0, sizer_flags, 2 );
	m_fgGridSizer->Add( m_staticTextEpsilonR, 0, sizer_flags, 2 );
	m_fgGridSizer->Add( m_staticTextLossTg, 0, sizer_flags, 2 );


    // Now, rebuild the widget list from the new m_stackup items:
    buildLayerStackPanel( false, aRelinkItems );

    // Now enable/disable stackup items, according to the m_enabledLayers config
    showOnlyActiveLayers();

    updateIconColor();

    m_scGridWin->Layout();
    m_scGridWin->FitInside();
    m_scGridWin->Show();
}


void PANEL_SETUP_BOARD_STACKUP::buildLayerStackPanel( bool aCreateInitialStackup,
                                                      bool aRelinkStackup )
{
    // Build a full stackup for the dialog, with a active copper layer count
    // = current board layer count to calculate a reasonable default stackup:
    if( aCreateInitialStackup || aRelinkStackup )
    {
        if( aCreateInitialStackup )
        {
            // Creates a BOARD_STACKUP with 32 copper layers.
            // extra layers will be hidden later.
            // but if the number of layer is changed in the dialog, the corresponding
            // widgets will be available with their previous values.
            m_stackup.BuildDefaultStackupList( nullptr, m_brdSettings->GetCopperLayerCount() );
        }

        const BOARD_STACKUP& brd_stackup = m_brdSettings->GetStackupDescriptor();

        // Now initialize all stackup items to the board values, when exist
        for( BOARD_STACKUP_ITEM* item: m_stackup.GetList() )
        {
            // Search for board settings:
            for( BOARD_STACKUP_ITEM* board_item: brd_stackup.GetList() )
            {
                if( item->GetBrdLayerId() != UNDEFINED_LAYER )
                {
                    if( item->GetBrdLayerId() == board_item->GetBrdLayerId() )
                    {
                        *item = *board_item;
                        break;
                    }
                }
                else    // dielectric layer: see m_DielectricLayerId for identification
                {
                    // Compare dielectric layer with dielectric layer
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


// Transfer current UI settings to m_stackup but not to the board
bool PANEL_SETUP_BOARD_STACKUP::transferDataFromUIToStackup()
{
    wxString error_msg;
    bool success = true;
    double value;

    for( BOARD_STACKUP_ROW_UI_ITEM& ui_item : m_rowUiItemsList )
    {
        // Skip stackup items useless for the current board
        if( !ui_item.m_isEnabled )
        {
            continue;
        }

        BOARD_STACKUP_ITEM* item = ui_item.m_Item;
        int sub_item = ui_item.m_SubItem;

        // Add sub layer if there is a new sub layer:
        while( item->GetSublayersCount() <= sub_item )
            item->AddDielectricPrms( item->GetSublayersCount() );

        if( sub_item == 0 )     // Name only main layer
            item->SetLayerName( ui_item.m_LayerName->GetLabel() );

        if( item->HasEpsilonRValue() )
        {
            wxTextCtrl* textCtrl = static_cast<wxTextCtrl*>( ui_item.m_EpsilonCtrl );
            wxString    txt = textCtrl->GetValue();

            if( txt.ToDouble( &value ) && value >= 0.0 )
                item->SetEpsilonR( value, sub_item );
            else if( txt.ToCDouble( &value ) && value >= 0.0 )
                item->SetEpsilonR( value, sub_item );
            else
            {
                success = false;
                error_msg << _( "Incorrect value for Epsilon R (Epsilon R must be positive or "
                                "null if not used)" );
            }
        }

        if( item->HasLossTangentValue() )
        {
            wxTextCtrl* textCtrl = static_cast<wxTextCtrl*>( ui_item.m_LossTgCtrl );
            wxString    txt = textCtrl->GetValue();

            if( txt.ToDouble( &value ) && value >= 0.0 )
                item->SetLossTangent( value, sub_item );
            else if( txt.ToCDouble( &value ) && value >= 0.0 )
                item->SetLossTangent( value, sub_item );
            else
            {
                success = false;

                if( !error_msg.IsEmpty() )
                    error_msg << wxT( "\n" );

                error_msg << _( "Incorrect value for Loss tg (Loss tg must be positive or null "
                                "if not used)" );
            }
        }

        if( item->IsMaterialEditable() )
        {
            wxTextCtrl* textCtrl = static_cast<wxTextCtrl*>( ui_item.m_MaterialCtrl );
            item->SetMaterial( textCtrl->GetValue(), sub_item );

            // Ensure the not specified mat name is the keyword, not its translation
            // to avoid any issue is the language setting changes
            if( !IsPrmSpecified( item->GetMaterial( sub_item ) ) )
                item->SetMaterial( NotSpecifiedPrm(), sub_item );
        }

        if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
        {
            // Choice is Core or Prepreg. Sublayers have no choice:
            wxChoice* choice = dynamic_cast<wxChoice*>( ui_item.m_LayerTypeCtrl );

            if( choice )
            {
                int idx = choice->GetSelection();

                if( idx == 0 )
                    item->SetTypeName( KEY_CORE );
                else
                    item->SetTypeName( KEY_PREPREG );
            }
        }

        if( item->IsThicknessEditable() )
        {
            wxTextCtrl* textCtrl = static_cast<wxTextCtrl*>( ui_item.m_ThicknessCtrl );
            int         new_thickness = m_frame->ValueFromString( textCtrl->GetValue() );

            item->SetThickness( new_thickness, sub_item );

            if( new_thickness < 0 )
            {
                success = false;

                if( !error_msg.IsEmpty() )
                    error_msg << wxT( "\n" );

                error_msg << _( "A layer thickness is < 0. Fix it" );
            }

            if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC )
            {
                // Dielectric thickness layer can have a locked thickness:
                wxCheckBox* cb_box = static_cast<wxCheckBox*>( ui_item.m_ThicknessLockCtrl );
                item->SetThicknessLocked( cb_box && cb_box->GetValue(), sub_item );
            }
        }

        if( item->IsColorEditable() )
        {
            wxBitmapComboBox* choice = dynamic_cast<wxBitmapComboBox*>( ui_item.m_ColorCtrl );

            if( choice )
            {
                int idx = choice->GetSelection();

                if( IsCustomColorIdx( item->GetType(), idx ) )
                    item->SetColor( ui_item.m_UserColor.ToHexString(), sub_item );
                else
                    item->SetColor( GetStandardColorName( item->GetType(), idx ), sub_item );
            }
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

    // NOTE: Copper layer count is transferred via PANEL_SETUP_LAYERS even though it is configured
    // on this page, because the logic for confirming deletion of board items on deleted layers is
    // on that panel and it doesn't make sense to split it up.

    BOARD_STACKUP& brd_stackup = m_brdSettings->GetStackupDescriptor();
    STRING_FORMATTER old_stackup;

    // FormatBoardStackup() (using FormatInternalUnits()) expects a "C" locale
    // to execute some tests. So switch to the suitable locale
    LOCALE_IO dummy;
    brd_stackup.FormatBoardStackup( &old_stackup, m_board );

    // copy enabled items to the new board stackup
    brd_stackup.RemoveAll();

    for( BOARD_STACKUP_ITEM* item : m_stackup.GetList() )
    {
        if( item->IsEnabled() )
            brd_stackup.Add( new BOARD_STACKUP_ITEM( *item ) );
    }

    STRING_FORMATTER new_stackup;
    brd_stackup.FormatBoardStackup( &new_stackup, m_board );

    bool modified = old_stackup.GetString() != new_stackup.GetString();
    int thickness = brd_stackup.BuildBoardThicknessFromStackup();

    if( m_brdSettings->GetBoardThickness() != thickness )
    {
        m_brdSettings->SetBoardThickness( thickness );
        modified = true;
    }

    if( brd_stackup.m_HasDielectricConstrains != m_impedanceControlled->GetValue() )
    {
        brd_stackup.m_HasDielectricConstrains = m_impedanceControlled->GetValue();
        modified = true;
    }

    if( !m_brdSettings->m_HasStackup )
    {
        m_brdSettings->m_HasStackup = true;
        modified = true;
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
    BOARD* savedBrd = m_board;
    m_board = aBoard;

    BOARD_DESIGN_SETTINGS* savedSettings = m_brdSettings;
    m_brdSettings = &aBoard->GetDesignSettings();

    m_enabledLayers = m_board->GetEnabledLayers() & BOARD_STACKUP::StackupAllowedBrdLayers();

    rebuildLayerStackPanel( true );
    synchronizeWithBoard( true );
    computeBoardThickness();

    m_brdSettings = savedSettings;
    m_board = savedBrd;
}


void PANEL_SETUP_BOARD_STACKUP::OnLayersOptionsChanged( const LSET& aNewLayerSet )
{
    // Can be called spuriously from events before the layers page is even created
    if( !m_panelLayers || !m_panelLayers->IsInitialized() )
        return;

    // First, verify the list of layers currently in stackup:
    // if it does not mach the list of layers set in PANEL_SETUP_LAYERS
    // rebuild the panel

    // the current enabled layers in PANEL_SETUP_LAYERS
    // Note: the number of layer can change, but not the layers properties
    LSET layersList = m_panelLayers->GetUILayerMask() & BOARD_STACKUP::StackupAllowedBrdLayers();

    if( m_enabledLayers != layersList )
    {
        m_enabledLayers = layersList;

        synchronizeWithBoard( false );

        Layout();
        Refresh();
    }
}


void PANEL_SETUP_BOARD_STACKUP::onColorSelected( wxCommandEvent& event )
{
    int                 idx = event.GetSelection();
    int                 item_id = event.GetId();
    int                 row = item_id - ID_ITEM_COLOR;
    BOARD_STACKUP_ITEM* item = m_rowUiItemsList[row].m_Item;

    if( IsCustomColorIdx( item->GetType(), idx ) )   // user color is the last option in list
    {
        DIALOG_COLOR_PICKER dlg( this, m_rowUiItemsList[row].m_UserColor, true, nullptr,
                                 GetDefaultUserColor( m_rowUiItemsList[row].m_Item->GetType() ) );

#ifdef __WXGTK__
        // Give a time-slice to close the menu before opening the dialog.
        // (Only matters on some versions of GTK.)
        wxSafeYield();
#endif

        if( dlg.ShowModal() == wxID_OK )
        {
            wxBitmapComboBox* combo = static_cast<wxBitmapComboBox*>( FindWindowById( item_id ) );
            COLOR4D           color = dlg.GetColor();

            m_rowUiItemsList[row].m_UserColor = color;

            combo->SetString( idx, color.ToHexString() );

            wxBitmap layerbmp( m_colorSwatchesSize.x, m_colorSwatchesSize.y );
            LAYER_PRESENTATION::DrawColorSwatch( layerbmp, COLOR4D( 0, 0, 0, 0 ), color );
            combo->SetItemBitmap( combo->GetCount() - 1, layerbmp );

            combo->SetSelection( idx );
        }
    }

    updateIconColor( row );
}


void PANEL_SETUP_BOARD_STACKUP::onMaterialChange( wxCommandEvent& event )
{
    // Ensure m_materialList contains all materials already in use in stackup list
    // and add it is missing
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
                // This material is not in list: add it
                DIELECTRIC_SUBSTRATE new_mat;
                new_mat.m_Name = item->GetMaterial( ii );
                new_mat.m_EpsilonR = item->GetEpsilonR( ii );
                new_mat.m_LossTangent = item->GetLossTangent( ii );
                mat_list->AppendSubstrate( new_mat );
            }
        }
    }

    int row  = event.GetId() - ID_ITEM_MATERIAL;
    BOARD_STACKUP_ITEM* item = m_rowUiItemsList[row].m_Item;
    int sub_item = m_rowUiItemsList[row].m_SubItem;
    DIELECTRIC_SUBSTRATE_LIST* item_mat_list = nullptr;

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

    if( substrate.m_Name.IsEmpty() )    // No substrate specified
        return;

    // Update Name, Epsilon R and Loss tg
    item->SetMaterial( substrate.m_Name, sub_item );
    item->SetEpsilonR( substrate.m_EpsilonR, sub_item );
    item->SetLossTangent( substrate.m_LossTangent, sub_item );

    wxTextCtrl* textCtrl = static_cast<wxTextCtrl*>( m_rowUiItemsList[row].m_MaterialCtrl );
    textCtrl->ChangeValue( item->GetMaterial( sub_item ) );

    if( item->GetType() == BS_ITEM_TYPE_DIELECTRIC
            && !item->GetColor( sub_item ).StartsWith( "#" ) /* User defined color */ )
    {
        if( substrate.m_Name.IsSameAs( "PTFE" )
              || substrate.m_Name.IsSameAs( "Teflon" ) )
        {
            item->SetColor( "PTFE natural", sub_item );
        }
        else if( substrate.m_Name.IsSameAs( "Polyimide" )
              || substrate.m_Name.IsSameAs( "Kapton" ) )
        {
            item->SetColor( "Polyimide", sub_item );
        }
        else if( substrate.m_Name.IsSameAs( "Al" ) )
        {
            item->SetColor( "Aluminum", sub_item );
        }
        else
        {
            item->SetColor( "FR4 natural", sub_item );
        }
    }

    wxBitmapComboBox* picker = static_cast<wxBitmapComboBox*>( m_rowUiItemsList[row].m_ColorCtrl );

    for( size_t ii = 0; ii < GetStandardColors( item->GetType() ).size(); ii++ )
    {
        if( GetStandardColorName( item->GetType(), ii ) == item->GetColor( sub_item ) )
        {
            picker->SetSelection( ii );
            break;
        }
    }

    // some layers have a material choice but not EpsilonR ctrl
    if( item->HasEpsilonRValue() )
    {
        textCtrl = dynamic_cast<wxTextCtrl*>( m_rowUiItemsList[row].m_EpsilonCtrl );

        if( textCtrl )
            textCtrl->ChangeValue( item->FormatEpsilonR( sub_item ) );
    }

    // some layers have a material choice but not loss tg ctrl
    if( item->HasLossTangentValue() )
    {
        textCtrl = dynamic_cast<wxTextCtrl*>( m_rowUiItemsList[row].m_LossTgCtrl );

        if( textCtrl )
            textCtrl->ChangeValue( item->FormatLossTangent( sub_item ) );
    }
}


void PANEL_SETUP_BOARD_STACKUP::onThicknessChange( wxCommandEvent& event )
{
    int row  = event.GetId() - ID_ITEM_THICKNESS;
    wxString value = event.GetString();

    BOARD_STACKUP_ITEM* item = GetStackupItem( row );
    int idx = GetSublayerId( row );

    item->SetThickness( m_frame->ValueFromString( value ), idx );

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
    wxColor color;

    if( ! st_item )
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
        wxFAIL_MSG( wxT( "PANEL_SETUP_BOARD_STACKUP::getColorIconItem: unrecognized item type" ) );
        break;
    }

    wxASSERT_MSG( color.IsOk(), wxT( "Invalid color in PCB stackup" ) );

    return color;
}


void PANEL_SETUP_BOARD_STACKUP::updateIconColor( int aRow )
{
    // explicit depth important under MSW. We use R,V,B 24 bits/pixel bitmap
    const int bitmap_depth = 24;

    if( aRow >= 0 )
    {
        wxStaticBitmap* st_bitmap = m_rowUiItemsList[aRow].m_Icon;

        wxBitmap bmp( m_colorIconsSize.x, m_colorIconsSize.y / 2, bitmap_depth );
        drawBitmap( bmp, getColorIconItem( aRow ) );
        st_bitmap->SetBitmap( bmp );
        return;
    }

    for( unsigned row = 0; row < m_rowUiItemsList.size(); row++ )
    {
        if( m_rowUiItemsList[row].m_Icon )
        {
            wxBitmap bmp( m_colorIconsSize.x, m_colorIconsSize.y / 2, bitmap_depth );
            drawBitmap( bmp, getColorIconItem( row ) );
            m_rowUiItemsList[row].m_Icon->SetBitmap( bmp );
        }
    }
}


wxBitmapComboBox* PANEL_SETUP_BOARD_STACKUP::createColorBox( BOARD_STACKUP_ITEM* aStackupItem,
                                                             int aRow )
{
    wxBitmapComboBox* combo = new wxBitmapComboBox( m_scGridWin, ID_ITEM_COLOR + aRow,
                                                    wxEmptyString, wxDefaultPosition,
                                                    wxDefaultSize, 0, nullptr, wxCB_READONLY );

    // Fills the combo box with choice list + cached standard color bitmaps
    BOARD_STACKUP_ITEM_TYPE itemType = aStackupItem ? aStackupItem->GetType()
                                                    : BS_ITEM_TYPE_SILKSCREEN;

    struct SwatchCacheEntry
    {
        wxSize                  swatchSz;
        std::vector<wxString>   labels;
        std::vector<wxBitmap>   bitmaps;
        wxSize                  bestSz;
    };
    static std::map<int, SwatchCacheEntry> s_swatchCache;

    const size_t stdCount = GetStandardColors( itemType ).size();
    auto&        cached   = s_swatchCache[static_cast<int>( itemType )];
    if( cached.swatchSz != m_colorSwatchesSize || cached.bitmaps.size() != stdCount )
    {
        cached.swatchSz = m_colorSwatchesSize;
        cached.labels.clear();
        cached.bitmaps.clear();
        cached.bestSz = wxDefaultSize;
        cached.labels.reserve( stdCount );
        cached.bitmaps.reserve( stdCount );

        for( size_t ii = 0; ii < stdCount; ++ii )
        {
            cached.labels.push_back( wxGetTranslation( GetStandardColorName( itemType, ii ) ) );
            wxBitmap layerbmp( m_colorSwatchesSize.x, m_colorSwatchesSize.y );
            LAYER_PRESENTATION::DrawColorSwatch( layerbmp, COLOR4D( 0, 0, 0, 0 ),
                                                 GetStandardColor( itemType, ii ) );
            cached.bitmaps.push_back( std::move( layerbmp ) );
        }
    }

    const bool hasCustomHex = aStackupItem && aStackupItem->GetColor().StartsWith( wxT( "#" ) );
    {
        wxWindowUpdateLocker comboLock( combo );
        for( size_t ii = 0; ii < stdCount; ii++ )
        {
            if( hasCustomHex && IsCustomColorIdx( itemType, ii ) )
            {
                wxString label      = aStackupItem->GetColor();
                COLOR4D  curr_color = COLOR4D( label );
                wxBitmap layerbmp( m_colorSwatchesSize.x, m_colorSwatchesSize.y );
                LAYER_PRESENTATION::DrawColorSwatch( layerbmp, COLOR4D( 0, 0, 0, 0 ), curr_color );
                combo->Append( label, layerbmp );
            }
            else
            {
                combo->Append( cached.labels[ii], cached.bitmaps[ii] );
            }
        }
    }

    if( !cached.bestSz.IsFullySpecified() )
    {
        int maxTxtW = 0;
        for( const wxString& lbl : cached.labels )
            maxTxtW = std::max( maxTxtW, combo->GetTextExtent( lbl ).x );
        cached.bestSz = wxSize( std::max( FromDIP( 118 ), maxTxtW + m_colorSwatchesSize.x + FromDIP( 36 ) ),
                                FromDIP( 26 ) );
    }
    combo->SetMinSize( cached.bestSz );

    // add the wxBitmapComboBox to wxControl list, to be able to disconnect the event
    // on exit
    m_controlItemsList.push_back( combo );

    combo->Connect( wxEVT_COMMAND_COMBOBOX_SELECTED,
                    wxCommandEventHandler( PANEL_SETUP_BOARD_STACKUP::onColorSelected ),
                    nullptr, this );

    combo->Bind( wxEVT_COMBOBOX_DROPDOWN,
            [combo]( wxCommandEvent& aEvent )
            {
                combo->SetString( combo->GetCount() - 1, _( "Custom..." ) );
            } );

    return combo;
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
            else if( lid >= In1_Cu && lid <= In30_Cu )
                cuIdx = 1 + ( lid - In1_Cu );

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
        // Note: LixteenApplyRecursiveDialogTheme( this, false ) above already walked & themed
        // all rows inside m_scGridWin; only sync m_scGridWin's own chrome backdrop here!
        m_scGridWin->SetBackgroundColour( pal.chromeBg );
    }
    Refresh( false );
}


