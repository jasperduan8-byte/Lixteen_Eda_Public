/*
 * This program source code file is part of KICAD, a free EDA CAD application.
 *
 * Copyright (C) 2020-2023 CERN
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 * @author Maciej Suminski <maciej.suminski@cern.ch>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 3
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "pcb_properties_panel.h"

#include <font/fontconfig.h>
#include <font/kicad_font_name.h>
#include <frame_type.h>
#include <pgm_base.h>
#include <pcb_base_edit_frame.h>
#include <tool/tool_manager.h>
#include <tools/pcb_actions.h>
#include <tools/pcb_selection_tool.h>
#include <properties/property_mgr.h>
#include <properties/pg_editors.h>
#include <board_commit.h>
#include <board_connected_item.h>
#include <board.h>
#include <properties/pg_properties.h>
#include <properties/property.h>
#include <pcb_shape.h>
#include <pcb_text.h>
#include <pcb_track.h>
#include <pcb_generator.h>
#include <generators/pcb_tuning_pattern.h>
#include <pad.h>
#include <footprint.h>
#include <pcb_field.h>
#include <template_fieldnames.h>
#include <settings/color_settings.h>
#include <string_utils.h>
#include <widgets/net_selector.h>
#include <widgets/ui_common.h>
#include <board_design_settings.h>
#include <pcbnew_settings.h>
#include <router/pns_routing_settings.h>
#include <router/router_tool.h>
#include <lixteen_theme_bridge.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

static const wxString MISSING_FIELD_SENTINEL = wxS( "\uE000" );

class PCB_FOOTPRINT_FIELD_PROPERTY : public PROPERTY_BASE
{
public:
    PCB_FOOTPRINT_FIELD_PROPERTY( const wxString& aName ) :
            PROPERTY_BASE( aName ),
            m_name( aName )
    {
    }

    size_t OwnerHash() const override { return TYPE_HASH( FOOTPRINT ); }
    size_t BaseHash() const override { return TYPE_HASH( FOOTPRINT ); }
    size_t TypeHash() const override { return TYPE_HASH( wxString ); }

    bool Writeable( INSPECTABLE* aObject ) const override
    {
        return PROPERTY_BASE::Writeable( aObject );
    }

    void setter( void* obj, wxAny& v ) override
    {
        wxString value;

        if( !v.GetAs( &value ) )
            return;

        FOOTPRINT* footprint = reinterpret_cast<FOOTPRINT*>( obj );
        PCB_FIELD* field = footprint->GetField( m_name );

        wxString variantName;

        if( footprint->GetBoard() )
            variantName = footprint->GetBoard()->GetCurrentVariant();

        if( !variantName.IsEmpty() )
        {
            // Store the value as a variant override
            FOOTPRINT_VARIANT* variant = footprint->AddVariant( variantName );

            if( variant )
                variant->SetFieldValue( m_name, value );
        }
        else
        {
            // Set the base field value
            if( !field )
            {
                PCB_FIELD* newField = new PCB_FIELD( footprint, FIELD_T::USER, m_name );
                newField->SetText( value );
                footprint->Add( newField );
            }
            else
            {
                field->SetText( value );
            }
        }
    }

    wxAny getter( const void* obj ) const override
    {
        const FOOTPRINT* footprint = reinterpret_cast<const FOOTPRINT*>( obj );
        PCB_FIELD* field = footprint->GetField( m_name );

        if( field )
        {
            wxString variantName;

            if( footprint->GetBoard() )
                variantName = footprint->GetBoard()->GetCurrentVariant();

            wxString text;

            if( !variantName.IsEmpty() )
                text = footprint->GetFieldValueForVariant( variantName, m_name );
            else
                text = field->GetText();

            return wxAny( text );
        }
        else
        {
            return wxAny( MISSING_FIELD_SENTINEL );
        }
    }

private:
    wxString m_name;
};

std::set<wxString> PCB_PROPERTIES_PANEL::m_currentFieldNames;


class PG_NET_SELECTOR_EDITOR : public wxPGEditor
{
public:
    static const wxString EDITOR_NAME;

    PG_NET_SELECTOR_EDITOR() = default;

    wxString GetName() const override { return EDITOR_NAME; }

    wxPGWindowList CreateControls( wxPropertyGrid* aGrid, wxPGProperty* aProperty, const wxPoint& aPos,
                                   const wxSize& aSize ) const override
    {
        NET_SELECTOR* editor = new NET_SELECTOR( aGrid->GetPanel(), wxID_ANY, aPos, aSize, 0 );

        // wxPropertyGrid registers editors globally and the same PG_NET_SELECTOR_EDITOR
        // instance is reused by every PCB_PROPERTIES_PANEL (board editor, footprint editor).
        // Resolve the owning panel -- and therefore the live frame and board -- from the
        // grid at use time instead of caching frame state on the editor.  This avoids
        // cross-frame state corruption and nullptr derefs when one panel is destroyed while
        // another is still live.
        if( PCB_PROPERTIES_PANEL* panel = dynamic_cast<PCB_PROPERTIES_PANEL*>( aGrid->GetParent() ) )
        {
            if( PCB_BASE_EDIT_FRAME* frame = panel->GetFrame() )
            {
                if( BOARD* board = frame->GetBoard() )
                    editor->SetNetInfo( &board->GetNetInfo() );
            }
        }

        editor->SetIndeterminateString( INDETERMINATE_STATE );
        UpdateControl( aProperty, editor );

        editor->Bind( FILTERED_ITEM_SELECTED,
                      [=]( wxCommandEvent& aEvt )
                      {
                          auto& choices = const_cast<wxPGChoices&>( aProperty->GetChoices() );
                          wxString netname = editor->GetSelectedNetname();

                          if( choices.Index( netname ) == wxNOT_FOUND )
                              choices.Add( netname, editor->GetSelectedNetcode() );

                          wxVariant val( editor->GetSelectedNetcode() );
                          aGrid->ChangePropertyValue( aProperty, val );
                      } );

        return editor;
    }

    void UpdateControl( wxPGProperty* aProperty, wxWindow* aCtrl ) const override
    {
        if( NET_SELECTOR* editor = dynamic_cast<NET_SELECTOR*>( aCtrl ) )
        {
            if( aProperty->IsValueUnspecified() )
                editor->SetIndeterminate();
            else
                editor->SetSelectedNetcode( (int) aProperty->GetValue().GetLong() );
        }
    }

    bool GetValueFromControl( wxVariant& aVariant, wxPGProperty* aProperty, wxWindow* aCtrl ) const override
    {
        NET_SELECTOR* editor = dynamic_cast<NET_SELECTOR*>( aCtrl );

        if( !editor )
            return false;

        aVariant = static_cast<long>( editor->GetSelectedNetcode() );
        return true;
    }

    bool OnEvent( wxPropertyGrid* aGrid, wxPGProperty* aProperty, wxWindow* aWindow, wxEvent& aEvent ) const override
    {
        return false;
    }
};


const wxString PG_NET_SELECTOR_EDITOR::EDITOR_NAME = wxS( "PG_NET_SELECTOR_EDITOR" );



PCB_PROPERTIES_PANEL::PCB_PROPERTIES_PANEL( wxWindow* aParent, PCB_BASE_EDIT_FRAME* aFrame ) :
        PROPERTIES_PANEL( aParent, aFrame ),
        m_frame( aFrame ),
        m_propMgr( PROPERTY_MANAGER::Instance() )
{
    m_propMgr.Rebuild();
    bool found = false;

    wxASSERT( wxPGGlobalVars );

    wxString editorKey = PG_UNIT_EDITOR::BuildEditorName( m_frame );

    auto it = wxPGGlobalVars->m_mapEditorClasses.find( editorKey );

    if( it != wxPGGlobalVars->m_mapEditorClasses.end() )
    {
        m_unitEditorInstance = static_cast<PG_UNIT_EDITOR*>( it->second );
        m_unitEditorInstance->UpdateFrame( m_frame );
        found = true;
    }

    if( !found )
    {
        PG_UNIT_EDITOR* new_editor = new PG_UNIT_EDITOR( m_frame );
        m_unitEditorInstance = static_cast<PG_UNIT_EDITOR*>( wxPropertyGrid::RegisterEditorClass( new_editor ) );
    }

    it = wxPGGlobalVars->m_mapEditorClasses.find( PG_CHECKBOX_EDITOR::EDITOR_NAME );

    if( it == wxPGGlobalVars->m_mapEditorClasses.end() )
    {
        PG_CHECKBOX_EDITOR* cbEditor = new PG_CHECKBOX_EDITOR();
        m_checkboxEditorInstance = static_cast<PG_CHECKBOX_EDITOR*>( wxPropertyGrid::RegisterEditorClass( cbEditor ) );
    }
    else
    {
        m_checkboxEditorInstance = static_cast<PG_CHECKBOX_EDITOR*>( it->second );
    }

    it = wxPGGlobalVars->m_mapEditorClasses.find( PG_RATIO_EDITOR::EDITOR_NAME );

    if( it == wxPGGlobalVars->m_mapEditorClasses.end() )
    {
        PG_RATIO_EDITOR* ratioEditor = new PG_RATIO_EDITOR();
        m_ratioEditorInstance = static_cast<PG_RATIO_EDITOR*>( wxPropertyGrid::RegisterEditorClass( ratioEditor ) );
    }
    else
    {
        m_ratioEditorInstance = static_cast<PG_RATIO_EDITOR*>( it->second );
    }

    it = wxPGGlobalVars->m_mapEditorClasses.find( PG_NET_SELECTOR_EDITOR::EDITOR_NAME );

    if( it == wxPGGlobalVars->m_mapEditorClasses.end() )
    {
        PG_NET_SELECTOR_EDITOR* netEditor = new PG_NET_SELECTOR_EDITOR();
        m_netSelectorEditorInstance = static_cast<PG_NET_SELECTOR_EDITOR*>( wxPropertyGrid::RegisterEditorClass( netEditor ) );
    }
    else
    {
        m_netSelectorEditorInstance = static_cast<PG_NET_SELECTOR_EDITOR*>( it->second );
    }

    it = wxPGGlobalVars->m_mapEditorClasses.find( PG_FPID_EDITOR::BuildEditorName( m_frame ) );

    if( it != wxPGGlobalVars->m_mapEditorClasses.end() )
    {
        m_fpEditorInstance = static_cast<PG_FPID_EDITOR*>( it->second );
        m_fpEditorInstance->UpdateFrame( m_frame );
    }
    else
    {
        PG_FPID_EDITOR* fpEditor = new PG_FPID_EDITOR( m_frame,
                                                       []()
                                                       {
                                                           return "";
                                                       });
        m_fpEditorInstance = static_cast<PG_FPID_EDITOR*>( wxPropertyGrid::RegisterEditorClass( fpEditor ) );
    }

    it = wxPGGlobalVars->m_mapEditorClasses.find( PG_URL_EDITOR::BuildEditorName( m_frame ) );

    if( it != wxPGGlobalVars->m_mapEditorClasses.end() )
    {
        m_urlEditorInstance = static_cast<PG_URL_EDITOR*>( it->second );
        m_urlEditorInstance->UpdateFrame( m_frame );
    }
    else
    {
        PG_URL_EDITOR* urlEditor = new PG_URL_EDITOR( m_frame );
        m_urlEditorInstance = static_cast<PG_URL_EDITOR*>( wxPropertyGrid::RegisterEditorClass( urlEditor ) );
    }

    Bind( wxEVT_IDLE, &PCB_PROPERTIES_PANEL::onIdleCheckRoutingTool, this );
}


PCB_PROPERTIES_PANEL::~PCB_PROPERTIES_PANEL()
{
    m_unitEditorInstance->UpdateFrame( nullptr );
    m_fpEditorInstance->UpdateFrame( nullptr );
    m_urlEditorInstance->UpdateFrame( nullptr );

    // Note: the shared PG_NET_SELECTOR_EDITOR does not cache frame state; it resolves the
    // owning panel from the property grid on each CreateControls call, so no teardown is
    // needed here.
}


const SELECTION& PCB_PROPERTIES_PANEL::getSelection( SELECTION& aFallbackSelection )
{
    PCB_SELECTION_TOOL* selectionTool = m_frame->GetToolManager()->GetTool<PCB_SELECTION_TOOL>();
    const SELECTION& selection = selectionTool->GetSelection();

    if( selection.Empty() && m_frame->IsType( FRAME_FOOTPRINT_EDITOR ) )
    {
        if( BOARD* board = m_frame->GetBoard() )
        {
            if( FOOTPRINT* footprint = board->GetFirstFootprint() )
            {
                aFallbackSelection.Clear();
                aFallbackSelection.Add( footprint );
                return aFallbackSelection;
            }
        }
    }

    return selection;
}


EDA_ITEM* PCB_PROPERTIES_PANEL::getFrontItem()
{
    SELECTION fallbackSelection;
    const SELECTION& selection = getSelection( fallbackSelection );

    return selection.Empty() ? nullptr : selection.Front();
}


void PCB_PROPERTIES_PANEL::UpdateData()
{
    BOARD* board = m_frame->GetBoard();

    if( !board )
        return;

    SELECTION fallbackSelection;
    const SELECTION& selection = getSelection( fallbackSelection );

    // TODO perhaps it could be called less often? use PROPERTIES_TOOL and catch MODEL_RELOAD?
    updateLists( board );

    // Will actually just be updatePropertyValues() if selection hasn't changed
    rebuildProperties( selection );
    updateRoutingPanelVisibility();
}


bool PCB_PROPERTIES_PANEL::isRoutingToolActive() const
{
    if( !m_frame || !m_frame->IsType( FRAME_PCB_EDITOR ) || !m_frame->GetToolManager() )
        return false;

    if( ROUTER_TOOL* rt = m_frame->GetToolManager()->GetTool<ROUTER_TOOL>() )
        return m_frame->GetToolManager()->IsToolActive( rt->GetId() );

    return false;
}


void PCB_PROPERTIES_PANEL::ensureRoutingPanelBuilt()
{
    if( m_routingPanel || !GetSizer() )
        return;

    m_routingPanel = new wxPanel( this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE );
    wxBoxSizer* root = new wxBoxSizer( wxVERTICAL );
    m_routingPanel->SetSizer( root );

    m_routingTitleLbl = new wxStaticText( m_routingPanel, wxID_ANY, _( "布线参数设置" ) );
    wxFont tf = m_routingTitleLbl->GetFont();
    tf.SetWeight( wxFONTWEIGHT_BOLD );
    tf.SetPointSize( std::max( 10, tf.GetPointSize() + 1 ) );
    m_routingTitleLbl->SetFont( tf );
    root->Add( m_routingTitleLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 10 ) );

    wxStaticText* subLbl = new wxStaticText(
            m_routingPanel, wxID_ANY,
            _( "实时调整当前交互布线的线宽、过孔、铜层与推挤模式" ) );
    wxFont sf = subLbl->GetFont();
    sf.SetPointSize( std::max( 8, sf.GetPointSize() - 1 ) );
    subLbl->SetFont( sf );
    subLbl->SetName( wxS( "LixteenMacMuted" ) );
    root->Add( subLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 8 ) );

    wxFlexGridSizer* grid = new wxFlexGridSizer( 2, FromDIP( 8 ), FromDIP( 8 ) );
    grid->AddGrowableCol( 1, 1 );

    auto addRow = [&]( const wxString& label, wxWindow* ctrl )
    {
        wxStaticText* st = new wxStaticText( m_routingPanel, wxID_ANY, label );
        grid->Add( st, 0, wxALIGN_CENTER_VERTICAL );
        grid->Add( ctrl, 1, wxEXPAND );
    };

    m_routeLayerChoice = new wxChoice( m_routingPanel, wxID_ANY );
    addRow( _( "当前铜层" ), m_routeLayerChoice );

    wxArrayString modeChoices;
    modeChoices.Add( _( "高亮冲突 (Highlight)" ) );
    modeChoices.Add( _( "推挤障碍 (Shove)" ) );
    modeChoices.Add( _( "绕行障碍 (Walk around)" ) );
    m_routeModeChoice = new wxChoice( m_routingPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, modeChoices );
    addRow( _( "推挤方式" ), m_routeModeChoice );

    wxArrayString cornerChoices;
    cornerChoices.Add( _( "45° 折角" ) );
    cornerChoices.Add( _( "圆弧拐角" ) );
    cornerChoices.Add( _( "任意角度" ) );
    m_routeCornerChoice = new wxChoice( m_routingPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, cornerChoices );
    addRow( _( "拐角模式" ), m_routeCornerChoice );

    m_routeWidthChoice = new wxChoice( m_routingPanel, wxID_ANY );
    addRow( _( "走线线宽" ), m_routeWidthChoice );

    m_routeViaChoice = new wxChoice( m_routingPanel, wxID_ANY );
    addRow( _( "过孔尺寸" ), m_routeViaChoice );

    m_routeDiffChoice = new wxChoice( m_routingPanel, wxID_ANY );
    addRow( _( "差分规格" ), m_routeDiffChoice );

    root->Add( grid, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    m_routeShoveViasCb   = new wxCheckBox( m_routingPanel, wxID_ANY, _( "允许推挤过孔" ) );
    m_routeRemoveLoopsCb = new wxCheckBox( m_routingPanel, wxID_ANY, _( "自动删除多余回路" ) );
    m_routeSnapPadsCb    = new wxCheckBox( m_routingPanel, wxID_ANY, _( "吸附焊盘中心" ) );
    root->Add( m_routeShoveViasCb, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );
    root->Add( m_routeRemoveLoopsCb, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 6 ) );
    root->Add( m_routeSnapPadsCb, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    m_routeMoreSettingsBtn = new wxButton( m_routingPanel, wxID_ANY, _( "高级推挤与布线设置..." ) );
    root->Add( m_routeMoreSettingsBtn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP( 10 ) );

    // Bind live controls directly to PCB frame & PNS router settings
    m_routeLayerChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        if( m_syncingRoutingUi || !m_frame ) return;
        const int idx = m_routeLayerChoice->GetSelection();
        if( idx >= 0 && idx < static_cast<int>( m_routeLayerIds.size() ) )
            m_frame->SetActiveLayer( m_routeLayerIds[static_cast<size_t>( idx )] );
    } );

    auto getPnsSettings = [this]() -> PNS::ROUTING_SETTINGS*
    {
        if( !m_frame ) return nullptr;
        PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings();
        if( !cfg ) return nullptr;
        if( !cfg->m_PnsSettings )
            cfg->m_PnsSettings = std::make_unique<PNS::ROUTING_SETTINGS>( cfg, "tools.pns" );
        return cfg->m_PnsSettings.get();
    };

    m_routeModeChoice->Bind( wxEVT_CHOICE, [this, getPnsSettings]( wxCommandEvent& )
    {
        if( m_syncingRoutingUi ) return;
        if( PNS::ROUTING_SETTINGS* pns = getPnsSettings() )
        {
            const int sel = m_routeModeChoice->GetSelection();
            if( sel == 0 )      pns->SetMode( PNS::RM_MarkObstacles );
            else if( sel == 1 ) pns->SetMode( PNS::RM_Shove );
            else if( sel == 2 ) pns->SetMode( PNS::RM_Walkaround );
        }
    } );

    m_routeCornerChoice->Bind( wxEVT_CHOICE, [this, getPnsSettings]( wxCommandEvent& )
    {
        if( m_syncingRoutingUi ) return;
        if( PNS::ROUTING_SETTINGS* pns = getPnsSettings() )
        {
            const int sel = m_routeCornerChoice->GetSelection();
            if( sel == 2 )
            {
                pns->SetFreeAngleMode( true );
            }
            else
            {
                pns->SetFreeAngleMode( false );
                pns->SetCornerMode( sel == 1 ? DIRECTION_45::CORNER_MODE::ROUNDED_45
                                             : DIRECTION_45::CORNER_MODE::MITERED_45 );
            }
        }
    } );

    m_routeWidthChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        if( m_syncingRoutingUi || !m_frame || !m_frame->GetBoard() ) return;
        const int sel = m_routeWidthChoice->GetSelection();
        if( sel >= 0 )
        {
            BOARD_DESIGN_SETTINGS& bds = m_frame->GetBoard()->GetDesignSettings();
            bds.UseCustomTrackViaSize( false );
            bds.SetTrackWidthIndex( sel );
            if( m_frame->GetToolManager() )
                m_frame->GetToolManager()->RunAction( PCB_ACTIONS::trackViaSizeChanged );
        }
    } );

    m_routeViaChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        if( m_syncingRoutingUi || !m_frame || !m_frame->GetBoard() ) return;
        const int sel = m_routeViaChoice->GetSelection();
        if( sel >= 0 )
        {
            BOARD_DESIGN_SETTINGS& bds = m_frame->GetBoard()->GetDesignSettings();
            bds.UseCustomTrackViaSize( false );
            bds.SetViaSizeIndex( sel );
            if( m_frame->GetToolManager() )
                m_frame->GetToolManager()->RunAction( PCB_ACTIONS::trackViaSizeChanged );
        }
    } );

    m_routeDiffChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
    {
        if( m_syncingRoutingUi || !m_frame || !m_frame->GetBoard() ) return;
        const int sel = m_routeDiffChoice->GetSelection();
        if( sel >= 0 )
        {
            BOARD_DESIGN_SETTINGS& bds = m_frame->GetBoard()->GetDesignSettings();
            bds.SetDiffPairIndex( sel );
            if( m_frame->GetToolManager() )
                m_frame->GetToolManager()->RunAction( PCB_ACTIONS::trackViaSizeChanged );
        }
    } );

    m_routeShoveViasCb->Bind( wxEVT_CHECKBOX, [this, getPnsSettings]( wxCommandEvent& )
    {
        if( m_syncingRoutingUi ) return;
        if( PNS::ROUTING_SETTINGS* pns = getPnsSettings() )
            pns->SetShoveVias( m_routeShoveViasCb->GetValue() );
    } );

    m_routeRemoveLoopsCb->Bind( wxEVT_CHECKBOX, [this, getPnsSettings]( wxCommandEvent& )
    {
        if( m_syncingRoutingUi ) return;
        if( PNS::ROUTING_SETTINGS* pns = getPnsSettings() )
            pns->SetRemoveLoops( m_routeRemoveLoopsCb->GetValue() );
    } );

    m_routeSnapPadsCb->Bind( wxEVT_CHECKBOX, [this, getPnsSettings]( wxCommandEvent& )
    {
        if( m_syncingRoutingUi ) return;
        if( PNS::ROUTING_SETTINGS* pns = getPnsSettings() )
            pns->SetSnapToPads( m_routeSnapPadsCb->GetValue() );
    } );

    m_routeMoreSettingsBtn->Bind( wxEVT_BUTTON, [this]( wxCommandEvent& )
    {
        if( m_frame && m_frame->GetToolManager() )
            m_frame->GetToolManager()->RunAction( "pcbnew.InteractiveRouter.SettingsDialog" );
    } );

    m_routingPanel->Hide();
    GetSizer()->Add( m_routingPanel, 1, wxEXPAND );
}


void PCB_PROPERTIES_PANEL::syncRoutingPanelFromBoard()
{
    if( !m_routingPanel || !m_frame || !m_frame->GetBoard() )
        return;

    m_syncingRoutingUi = true;
    BOARD*                 board = m_frame->GetBoard();
    BOARD_DESIGN_SETTINGS& bds   = board->GetDesignSettings();
    const bool             isImp = EDA_UNIT_UTILS::IsImperialUnit( m_frame->GetUserUnits() );

    auto fmtDim = [&]( int iu ) -> wxString
    {
        const double mm = pcbIUScale.IUTomm( iu );
        return isImp ? wxString::Format( wxS( "%.2f mil" ), mm / 0.0254 )
                     : wxString::Format( wxS( "%.3f mm" ), mm );
    };

    // Theme sync
    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    m_routingPanel->SetBackgroundColour( pal.cardBg );
    m_routingPanel->SetForegroundColour( pal.textPrimary );
    for( wxWindow* ch : m_routingPanel->GetChildren() )
    {
        if( wxStaticText* st = dynamic_cast<wxStaticText*>( ch ) )
        {
            st->SetBackgroundColour( pal.cardBg );
            st->SetForegroundColour( st->GetName() == wxS( "LixteenMacMuted" ) ? pal.textSecondary : pal.textPrimary );
        }
        else if( dynamic_cast<wxChoice*>( ch ) )
        {
            ch->SetBackgroundColour( pal.inputBg );
            ch->SetForegroundColour( pal.textPrimary );
        }
        else if( dynamic_cast<wxCheckBox*>( ch ) )
        {
            ch->SetBackgroundColour( pal.cardBg );
            ch->SetForegroundColour( pal.textPrimary );
        }
        else if( dynamic_cast<wxButton*>( ch ) )
        {
            ch->SetBackgroundColour( pal.btnCapsuleBg );
            ch->SetForegroundColour( pal.textPrimary );
        }
    }
    LixteenSyncMswControlSubtree( m_routingPanel );

    // 1. Copper layers
    m_routeLayerChoice->Clear();
    m_routeLayerIds.clear();
    const PCB_LAYER_ID activeLay = m_frame->GetActiveLayer();
    int activeIdx = 0;
    for( PCB_LAYER_ID lid : board->GetEnabledLayers().CuStack() )
    {
        if( lid == activeLay )
            activeIdx = static_cast<int>( m_routeLayerIds.size() );
        m_routeLayerIds.push_back( lid );
        m_routeLayerChoice->Append( board->GetLayerName( lid ) );
    }
    if( m_routeLayerChoice->GetCount() > 0 )
        m_routeLayerChoice->SetSelection( activeIdx );

    // 2. PNS routing mode / corner / checkboxes
    if( PCBNEW_SETTINGS* cfg = m_frame->GetPcbNewSettings() )
    {
        if( !cfg->m_PnsSettings )
            cfg->m_PnsSettings = std::make_unique<PNS::ROUTING_SETTINGS>( cfg, "tools.pns" );
        const PNS::ROUTING_SETTINGS& pns = *cfg->m_PnsSettings;
        const int modeIdx = ( pns.Mode() == PNS::RM_Shove ) ? 1
                            : ( pns.Mode() == PNS::RM_Walkaround ? 2 : 0 );
        m_routeModeChoice->SetSelection( modeIdx );

        const int cornerIdx = pns.GetFreeAngleMode()
                                  ? 2
                                  : ( pns.GetCornerMode() == DIRECTION_45::CORNER_MODE::ROUNDED_45 ? 1 : 0 );
        m_routeCornerChoice->SetSelection( cornerIdx );
        m_routeShoveViasCb->SetValue( pns.ShoveVias() );
        m_routeRemoveLoopsCb->SetValue( pns.RemoveLoops() );
        m_routeSnapPadsCb->SetValue( pns.GetSnapToPads() );
    }

    // 3. Track width list
    m_routeWidthChoice->Clear();
    m_routeWidthChoice->Append( _( "按网络类默认" ) );
    for( size_t i = 1; i < bds.m_TrackWidthList.size(); ++i )
        m_routeWidthChoice->Append( fmtDim( bds.m_TrackWidthList[i] ) );
    m_routeWidthChoice->SetSelection(
            std::clamp<int>( bds.GetTrackWidthIndex(), 0,
                             std::max<int>( 0, static_cast<int>( m_routeWidthChoice->GetCount() ) - 1 ) ) );

    // 4. Via size list
    m_routeViaChoice->Clear();
    m_routeViaChoice->Append( _( "按网络类默认" ) );
    for( size_t i = 1; i < bds.m_ViasDimensionsList.size(); ++i )
    {
        const VIA_DIMENSION& vd = bds.m_ViasDimensionsList[i];
        m_routeViaChoice->Append( fmtDim( vd.m_Diameter ) + wxS( " / " ) + fmtDim( vd.m_Drill ) );
    }
    m_routeViaChoice->SetSelection(
            std::clamp<int>( bds.GetViaSizeIndex(), 0,
                             std::max<int>( 0, static_cast<int>( m_routeViaChoice->GetCount() ) - 1 ) ) );

    // 5. Diff pair list
    m_routeDiffChoice->Clear();
    m_routeDiffChoice->Append( _( "按网络类默认" ) );
    for( size_t i = 1; i < bds.m_DiffPairDimensionsList.size(); ++i )
    {
        const DIFF_PAIR_DIMENSION& dp = bds.m_DiffPairDimensionsList[i];
        m_routeDiffChoice->Append( wxS( "W " ) + fmtDim( dp.m_Width ) + wxS( " · S " ) + fmtDim( dp.m_Gap ) );
    }
    m_routeDiffChoice->SetSelection(
            std::clamp<int>( bds.GetDiffPairIndex(), 0,
                             std::max<int>( 0, static_cast<int>( m_routeDiffChoice->GetCount() ) - 1 ) ) );

    m_syncingRoutingUi = false;
}


void PCB_PROPERTIES_PANEL::updateRoutingPanelVisibility()
{
    const bool wantRouting = isRoutingToolActive();
    if( wantRouting )
    {
        ensureRoutingPanelBuilt();
        syncRoutingPanelFromBoard();
        if( !m_showingRoutingPanel && m_routingPanel )
        {
            if( m_caption ) m_caption->Hide();
            if( m_grid )    m_grid->Hide();
            m_routingPanel->Show();
            m_showingRoutingPanel = true;
            Layout();
        }
    }
    else if( m_showingRoutingPanel )
    {
        if( m_routingPanel ) m_routingPanel->Hide();
        if( m_caption )      m_caption->Show();
        if( m_grid )         m_grid->Show();
        m_showingRoutingPanel = false;
        Layout();
    }
}


void PCB_PROPERTIES_PANEL::onIdleCheckRoutingTool( wxIdleEvent& aEvent )
{
    aEvent.Skip();
    if( !IsShownOnScreen() )
        return;

    const bool active = isRoutingToolActive();
    if( active != m_showingRoutingPanel )
    {
        updateRoutingPanelVisibility();
    }
}


void PCB_PROPERTIES_PANEL::AfterCommit()
{
    if( !m_frame->GetBoard() || !IsShownOnScreen() )
        return;

    SELECTION fallbackSelection;
    const SELECTION& selection = getSelection( fallbackSelection );

    rebuildProperties( selection );
}


void PCB_PROPERTIES_PANEL::rebuildProperties( const SELECTION& aSelection )
{
    m_currentFieldNames.clear();

    for( EDA_ITEM* item : aSelection )
    {
        if( item->Type() != PCB_FOOTPRINT_T )
            continue;

        FOOTPRINT* footprint = static_cast<FOOTPRINT*>( item );

        for( PCB_FIELD* field : footprint->GetFields() )
        {
            wxCHECK2( field, continue );

            m_currentFieldNames.insert( field->GetCanonicalName() );
        }
    }

    const wxString groupFields = _HKI( "Fields" );

    // Make sure value comes immediately after reference.  (Reference is invariant, so was added by
    // FOOTPRINT_DESC().  We *could* still add it here, but then the whole Fields section comes at
    // the end, which isn't ideal.)
    m_propMgr.AddProperty( new PCB_FOOTPRINT_FIELD_PROPERTY( _HKI( "Value" ) ), groupFields );

    for( const wxString& name : m_currentFieldNames )
    {
        if( !m_propMgr.GetProperty( TYPE_HASH( FOOTPRINT ), name ) )
        {
            m_propMgr.AddProperty( new PCB_FOOTPRINT_FIELD_PROPERTY( name ), groupFields )
                    .SetAvailableFunc( [name]( INSPECTABLE* )
                                       {
                                           return PCB_PROPERTIES_PANEL::m_currentFieldNames.count( name );
                                       } );
        }
    }

    PROPERTIES_PANEL::rebuildProperties( aSelection );
}


wxPGProperty* PCB_PROPERTIES_PANEL::createPGProperty( const PROPERTY_BASE* aProperty ) const
{
    if( aProperty->TypeHash() == TYPE_HASH( PCB_LAYER_ID ) )
    {
        wxASSERT( aProperty->HasChoices() );

        const wxPGChoices& canonicalLayers = aProperty->Choices();
        wxArrayString      boardLayerNames;
        wxArrayInt         boardLayerIDs;

        for( int ii = 0; ii < (int) aProperty->Choices().GetCount(); ++ii )
        {
            int layer = canonicalLayers.GetValue( ii );

            boardLayerNames.push_back( m_frame->GetBoard()->GetLayerName( ToLAYER_ID( layer ) ) );
            boardLayerIDs.push_back( canonicalLayers.GetValue( ii ) );
        }

        auto ret = new PGPROPERTY_COLORENUM( new wxPGChoices( boardLayerNames, boardLayerIDs ) );

        ret->SetColorFunc(
                [&]( int aValue ) -> wxColour
                {
                    return m_frame->GetColorSettings()->GetColor( ToLAYER_ID( aValue ) ).ToColour();
                } );

        ret->SetLabel( wxGetTranslation( aProperty->Name() ) );
        ret->SetName( aProperty->Name() );
        ret->SetHelpString( wxGetTranslation( aProperty->Name() ) );
        ret->SetClientData( const_cast<PROPERTY_BASE*>( aProperty ) );

        return ret;
    }

    wxPGProperty* prop = PGPropertyFactory( aProperty, m_frame );

    if( aProperty->Name() == GetCanonicalFieldName( FIELD_T::FOOTPRINT ) )
        prop->SetEditor( PG_FPID_EDITOR::BuildEditorName( m_frame ) );
    else if( aProperty->Name() == GetCanonicalFieldName( FIELD_T::DATASHEET ) )
        prop->SetEditor( PG_URL_EDITOR::BuildEditorName( m_frame ) );

    return prop;
}


PROPERTY_BASE* PCB_PROPERTIES_PANEL::getPropertyFromEvent( const wxPropertyGridEvent& aEvent ) const
{
    EDA_ITEM* item = const_cast<PCB_PROPERTIES_PANEL*>( this )->getFrontItem();

    if( !item || !item->IsBOARD_ITEM() )
        return nullptr;

    BOARD_ITEM* firstItem = static_cast<BOARD_ITEM*>( item );

    wxCHECK_MSG( firstItem, nullptr, wxT( "getPropertyFromEvent for a property with nothing selected!") );

    PROPERTY_BASE* property = m_propMgr.GetProperty( TYPE_HASH( *firstItem ), aEvent.GetPropertyName() );
    wxCHECK_MSG( property, nullptr, wxT( "getPropertyFromEvent for a property not found on the selected item!" ) );

    return property;
}


void PCB_PROPERTIES_PANEL::valueChanging( wxPropertyGridEvent& aEvent )
{
    if( m_SuppressGridChangeEvents > 0 )
        return;

    EDA_ITEM* item = getFrontItem();

    PROPERTY_BASE* property = getPropertyFromEvent( aEvent );
    wxCHECK( property, /* void */ );
    wxCHECK( item, /* void */ );

    wxVariant newValue = aEvent.GetPropertyValue();

    if( VALIDATOR_RESULT validationFailure = property->Validate( newValue.GetAny(), item ) )
    {
        wxString errorMsg = wxString::Format( wxS( "%s: %s" ), wxGetTranslation( property->Name() ),
                                              validationFailure->get()->Format( m_frame ) );
        m_frame->ShowInfoBarError( errorMsg );
        aEvent.Veto();
        return;
    }

    aEvent.Skip();
}


void PCB_PROPERTIES_PANEL::valueChanged( wxPropertyGridEvent& aEvent )
{
    if( m_SuppressGridChangeEvents > 0 )
        return;

    SELECTION fallbackSelection;
    const SELECTION& selection = getSelection( fallbackSelection );

    wxCHECK( getPropertyFromEvent( aEvent ), /* void */ );

    wxVariant newValue = aEvent.GetPropertyValue();
    BOARD_COMMIT changes( m_frame );

    PROPERTY_COMMIT_HANDLER handler( &changes );

    for( EDA_ITEM* edaItem : selection )
    {
        if( !edaItem->IsBOARD_ITEM() )
            continue;

        BOARD_ITEM* item = static_cast<BOARD_ITEM*>( edaItem );
        PROPERTY_BASE* property = m_propMgr.GetProperty( TYPE_HASH( *item ), aEvent.GetPropertyName() );
        wxCHECK( property, /* void */ );

        if( item->Type() == PCB_TABLECELL_T )
            changes.Modify( item->GetParent(), nullptr, RECURSE_MODE::NO_RECURSE );
        else if( item->Type() == PCB_GENERATOR_T )
            changes.Modify( item, nullptr, RECURSE_MODE::RECURSE );
        else
            changes.Modify( item, nullptr, RECURSE_MODE::NO_RECURSE );

        // In the PCB Editor, we generally restrict pad movement to the footprint (like dragging)
        if( item->Type() == PCB_PAD_T && m_frame
                && m_frame->IsType( FRAME_PCB_EDITOR )
                && !m_frame->GetPcbNewSettings()->m_AllowFreePads
                && ( aEvent.GetPropertyName() == _HKI( "Position X" )
                     || aEvent.GetPropertyName() == _HKI( "Position Y" ) ) )
        {
            PAD* pad = static_cast<PAD*>( item );
            FOOTPRINT* fp = pad->GetParentFootprint();

            if( fp )
            {
                VECTOR2I oldPos = pad->GetPosition();
                VECTOR2I newPos = oldPos;

                if( aEvent.GetPropertyName() == _HKI( "Position X" ) )
                    newPos.x = (int) newValue.GetLong();
                else
                    newPos.y = (int) newValue.GetLong();

                VECTOR2I delta = newPos - oldPos;

                if( delta.x != 0 || delta.y != 0 )
                {
                    changes.Modify( fp );
                    fp->Move( delta );
                }
            }

            continue;
        }

        // Handle variant-aware boolean properties for footprints
        if( item->Type() == PCB_FOOTPRINT_T )
        {
            FOOTPRINT* footprint = static_cast<FOOTPRINT*>( item );
            wxString   variantName;

            if( footprint->GetBoard() )
                variantName = footprint->GetBoard()->GetCurrentVariant();

            if( !variantName.IsEmpty() )
            {
                wxString propName = aEvent.GetPropertyName();

                if( propName == _HKI( "Do not Populate" )
                    || propName == _HKI( "Exclude From Bill of Materials" )
                    || propName == _HKI( "Exclude From Position Files" ) )
                {
                    FOOTPRINT_VARIANT* variant = footprint->GetVariant( variantName );

                    if( !variant )
                        variant = footprint->AddVariant( variantName );

                    if( variant )
                    {
                        bool boolValue = newValue.GetBool();

                        if( propName == _HKI( "Do not Populate" ) )
                            variant->SetDNP( boolValue );
                        else if( propName == _HKI( "Exclude From Bill of Materials" ) )
                            variant->SetExcludedFromBOM( boolValue );
                        else if( propName == _HKI( "Exclude From Position Files" ) )
                            variant->SetExcludedFromPosFiles( boolValue );

                        continue;
                    }
                }
            }
        }

        item->Set( property, newValue );
    }

    changes.Push( _( "Edit Properties" ) );

    m_frame->Refresh();

    // Perform grid updates as necessary based on value change
    AfterCommit();

    // PointEditor may need to update if locked/unlocked
    if( aEvent.GetPropertyName() == _HKI( "Locked" ) )
        m_frame->GetToolManager()->ProcessEvent( EVENTS::SelectedEvent );

    aEvent.Skip();
}


void PCB_PROPERTIES_PANEL::updateLists( const BOARD* aBoard )
{
    wxPGChoices layersAll;
    wxPGChoices layersCu;
    wxPGChoices nets;
    wxPGChoices fonts;

    // Regenerate all layers
    for( PCB_LAYER_ID layer : aBoard->GetEnabledLayers().UIOrder() )
        layersAll.Add( LSET::Name( layer ), layer );

    for( PCB_LAYER_ID layer : LSET( aBoard->GetEnabledLayers() & LSET::AllCuMask() ).UIOrder() )
        layersCu.Add( LSET::Name( layer ), layer );

    m_propMgr.GetProperty( TYPE_HASH( BOARD_ITEM ), _HKI( "Layer" ) )->SetChoices( layersAll );
    m_propMgr.GetProperty( TYPE_HASH( PCB_SHAPE ), _HKI( "Layer" ) )->SetChoices( layersAll );

    // Copper only properties
    m_propMgr.GetProperty( TYPE_HASH( BOARD_CONNECTED_ITEM ), _HKI( "Layer" ) )->SetChoices( layersCu );
    m_propMgr.GetProperty( TYPE_HASH( PAD ), _HKI( "Bottom Backdrill Must-Cut" ) )->SetChoices( layersCu );
    m_propMgr.GetProperty( TYPE_HASH( PAD ), _HKI( "Top Backdrill Must-Cut" ) )->SetChoices( layersCu );
    m_propMgr.GetProperty( TYPE_HASH( PCB_VIA ), _HKI( "Layer Top" ) )->SetChoices( layersCu );
    m_propMgr.GetProperty( TYPE_HASH( PCB_VIA ), _HKI( "Layer Bottom" ) )->SetChoices( layersCu );
    m_propMgr.GetProperty( TYPE_HASH( PCB_VIA ), _HKI( "Bottom Backdrill Must-Cut" ) )->SetChoices( layersCu );
    m_propMgr.GetProperty( TYPE_HASH( PCB_VIA ), _HKI( "Top Backdrill Must-Cut" ) )->SetChoices( layersCu );
    m_propMgr.GetProperty( TYPE_HASH( PCB_TUNING_PATTERN ), _HKI( "Layer" ) )->SetChoices( layersCu );

    // Regenerate nets

    std::vector<std::pair<wxString, int>> netNames;
    netNames.reserve( aBoard->GetNetInfo().NetsByNetcode().size() );

    for( const auto& [ netCode, netInfo ] : aBoard->GetNetInfo().NetsByNetcode() )
        netNames.emplace_back( UnescapeString( netInfo->GetNetname() ), netCode );

    std::sort( netNames.begin(), netNames.end(),
               []( const auto& a, const auto& b )
               {
                   return a.first.CmpNoCase( b.first ) < 0;
               } );

    for( const auto& [ netName, netCode ] : netNames )
        nets.Add( netName, netCode );

    auto netProperty = m_propMgr.GetProperty( TYPE_HASH( BOARD_CONNECTED_ITEM ), _HKI( "Net" ) );
    netProperty->SetChoices( nets );

    auto tuningNet = m_propMgr.GetProperty( TYPE_HASH( PCB_TUNING_PATTERN ), _HKI( "Net" ) );
    tuningNet->SetChoices( nets );
}


bool PCB_PROPERTIES_PANEL::getItemValue( EDA_ITEM* aItem, PROPERTY_BASE* aProperty, wxVariant& aValue )
{
    // For FOOTPRINT variant-aware boolean properties, return variant-specific values
    if( aItem->Type() == PCB_FOOTPRINT_T )
    {
        FOOTPRINT*      footprint = static_cast<FOOTPRINT*>( aItem );
        const wxString& propName = aProperty->Name();
        wxString        variantName;

        if( footprint->GetBoard() )
            variantName = footprint->GetBoard()->GetCurrentVariant();

        if( propName == _HKI( "Do not Populate" ) )
        {
            aValue = wxVariant( footprint->GetDNPForVariant( variantName ) );
            return true;
        }
        else if( propName == _HKI( "Exclude From Bill of Materials" ) )
        {
            aValue = wxVariant( footprint->GetExcludedFromBOMForVariant( variantName ) );
            return true;
        }
        else if( propName == _HKI( "Exclude From Position Files" ) )
        {
            aValue = wxVariant( footprint->GetExcludedFromPosFilesForVariant( variantName ) );
            return true;
        }
    }

    return PROPERTIES_PANEL::getItemValue( aItem, aProperty, aValue );
}
