/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2020 Jon Evans <jon@craftyjon.com>
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 *
 * This program is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by the
 * Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <pcb_base_edit_frame.h>
#include <tool/tool_manager.h>
#include <tools/pcb_selection_tool.h>
#include <widgets/lixteen_sequoia_filter_view.h>
#include <widgets/panel_selection_filter.h>
#include <wx/dcbuffer.h>
#include <wx/settings.h>
#include <wx/sizer.h>


wxDEFINE_EVENT( EVT_PCB_SELECTION_FILTER_FLASH, PCB_SELECTION_FILTER_EVENT );

namespace
{
LIXTEEN_SEQUOIA_FILTER_VIEW* FindSequoiaFilterView( wxWindow* aParent )
{
    return dynamic_cast<LIXTEEN_SEQUOIA_FILTER_VIEW*>(
            aParent ? aParent->FindWindow( wxS( "LixteenSequoiaFilterView" ) ) : nullptr );
}
}  // namespace

PANEL_SELECTION_FILTER::PANEL_SELECTION_FILTER( wxWindow* aParent ) :
        PANEL_SELECTION_FILTER_BASE( aParent ),
        m_frame( dynamic_cast<PCB_BASE_EDIT_FRAME*>( aParent ) ),
        m_onlyCheckbox( nullptr )
{
    SetName( wxS( "LixteenSkipTheme" ) );
    SetBorders( false, false, false, false );

    wxASSERT( m_frame );
    m_tool = m_frame->GetToolManager()->GetTool<PCB_SELECTION_TOOL>();
    wxASSERT( m_tool );

    // Hide legacy raw wxCheckBox grid (kept alive & synced under the hood for 100% compatibility)
    wxCheckBox* legacyBoxes[] = {
        m_cbAllItems, m_cbLockedItems, m_cbFootprints, m_cbText, m_cbTracks, m_cbVias,
        m_cbPads, m_cbGraphics, m_cbZones, m_cbKeepouts, m_cbDimensions, m_cbPoints, m_cbOtherItems
    };
    for( wxCheckBox* cb : legacyBoxes )
    {
        if( cb )
            cb->Hide();
    }

    auto setAllNonLocked = [this]( bool aVal )
    {
        m_cbFootprints->SetValue( aVal );
        m_cbText->SetValue( aVal );
        m_cbTracks->SetValue( aVal );
        m_cbVias->SetValue( aVal );
        m_cbPads->SetValue( aVal );
        m_cbGraphics->SetValue( aVal );
        m_cbZones->SetValue( aVal );
        m_cbKeepouts->SetValue( aVal );
        m_cbDimensions->SetValue( aVal );
        m_cbPoints->SetValue( aVal );
        m_cbOtherItems->SetValue( aVal );
    };

    auto isExactBoxes = [this]( std::initializer_list<wxCheckBox*> aTargets ) -> bool
    {
        wxCheckBox* all[] = {
            m_cbFootprints, m_cbText, m_cbTracks, m_cbVias, m_cbPads, m_cbGraphics,
            m_cbZones, m_cbKeepouts, m_cbDimensions, m_cbPoints, m_cbOtherItems
        };
        for( wxCheckBox* cb : all )
        {
            if( !cb )
                continue;
            bool want = false;
            for( wxCheckBox* t : aTargets )
            {
                if( cb == t )
                {
                    want = true;
                    break;
                }
            }
            if( cb->GetValue() != want )
                return false;
        }
        return true;
    };

    auto applyOrToggleAll = [setAllNonLocked, isExactBoxes]( std::initializer_list<wxCheckBox*> aTargets )
    {
        if( isExactBoxes( aTargets ) )
        {
            setAllNonLocked( true );
            return;
        }
        setAllNonLocked( false );
        for( wxCheckBox* t : aTargets )
        {
            if( t )
                t->SetValue( true );
        }
    };

    std::vector<LIXTEEN_SEQUOIA_FILTER_VIEW::PresetSpec> presets = {
        {
            wxString::FromUTF8( "全选" ),
            wxString::FromUTF8( "启用全部 PCB 可选对象" ),
            [setAllNonLocked]() { setAllNonLocked( true ); },
            [this]() { return m_cbAllItems && m_cbAllItems->GetValue(); }
        },
        {
            wxString::FromUTF8( "布局" ),
            wxString::FromUTF8( "布局筛选：仅选中封装（再次点击恢复全选）" ),
            [this, applyOrToggleAll]() { applyOrToggleAll( { m_cbFootprints } ); },
            [this, isExactBoxes]() { return isExactBoxes( { m_cbFootprints } ); }
        },
        {
            wxString::FromUTF8( "走线" ),
            wxString::FromUTF8( "走线筛选：选中走线与过孔（再次点击恢复全选）" ),
            [this, applyOrToggleAll]() { applyOrToggleAll( { m_cbTracks, m_cbVias } ); },
            [this, isExactBoxes]() { return isExactBoxes( { m_cbTracks, m_cbVias } ); }
        },
        {
            wxString::FromUTF8( "覆铜" ),
            wxString::FromUTF8( "覆铜筛选：选中覆铜区与图形（再次点击恢复全选）" ),
            [this, applyOrToggleAll]() { applyOrToggleAll( { m_cbZones, m_cbGraphics } ); },
            [this, isExactBoxes]() { return isExactBoxes( { m_cbZones, m_cbGraphics } ); }
        },
        {
            wxString::FromUTF8( "丝印" ),
            wxString::FromUTF8( "丝印筛选：仅选中文本（再次点击恢复全选）" ),
            [this, applyOrToggleAll]() { applyOrToggleAll( { m_cbText } ); },
            [this, isExactBoxes]() { return isExactBoxes( { m_cbText } ); }
        },
    };

    std::vector<LIXTEEN_SEQUOIA_FILTER_VIEW::ItemSpec> items = {
        { m_cbFootprints, wxString::FromUTF8( "封装" ),     wxEmptyString, true },
        { m_cbTracks,     wxString::FromUTF8( "走线" ),     wxEmptyString, true },
        { m_cbVias,       wxString::FromUTF8( "过孔" ),     wxEmptyString, true },
        { m_cbPads,       wxString::FromUTF8( "焊盘" ),     wxEmptyString, true },
        { m_cbZones,      wxString::FromUTF8( "覆铜区" ),   wxEmptyString, true },
        { m_cbText,       wxString::FromUTF8( "文本" ),     wxEmptyString, true },
        { m_cbGraphics,   wxString::FromUTF8( "图形" ),     wxEmptyString, true },
        { m_cbKeepouts,   wxString::FromUTF8( "规则区" ),   wxEmptyString, true },
        { m_cbDimensions, wxString::FromUTF8( "尺寸标注" ), wxEmptyString, true },
        { m_cbLockedItems, wxString::FromUTF8( "锁定项" ),  wxString::FromUTF8( "允许选中已锁定的对象" ), false },
        { m_cbPoints,     wxString::FromUTF8( "点" ),       wxEmptyString, true },
        { m_cbOtherItems, wxString::FromUTF8( "其他" ),     wxEmptyString, true },
    };

    auto* view = new LIXTEEN_SEQUOIA_FILTER_VIEW(
            this,
            std::move( presets ),
            std::move( items ),
            [this]()
            {
                wxCommandEvent dummy;
                OnFilterChanged( dummy );
            },
            [this]( wxCheckBox* aSoloCb )
            {
                m_onlyCheckbox = aSoloCb;
                wxCommandEvent dummy;
                onPopupSelection( dummy );
            },
            [this, setAllNonLocked]( bool aEnable )
            {
                setAllNonLocked( aEnable );
                wxCommandEvent dummy;
                OnFilterChanged( dummy );
            } );

    auto* rootSz = new wxBoxSizer( wxVERTICAL );
    rootSz->Add( view, 1, wxEXPAND );
    SetSizer( rootSz );
    SetBackgroundColour( LixteenGetActiveUiPalette().chromeBg );

    PCB_SELECTION_FILTER_OPTIONS& opts = m_tool->GetFilter();
    SetCheckboxesFromFilter( opts );

    m_frame->Bind( EDA_LANG_CHANGED, &PANEL_SELECTION_FILTER::OnLanguageChanged, this );

    SetMinSize( FromDIP( wxSize( 150, 76 ) ) );

    m_flashSteps = 10;
    m_defaultBg  = GetBackgroundColour();
    m_flashTimer.SetOwner( this );
    Bind( wxEVT_TIMER, &PANEL_SELECTION_FILTER::onFlashTimer, this );
    aParent->Bind( EVT_PCB_SELECTION_FILTER_FLASH, &PANEL_SELECTION_FILTER::OnFlashEvent, this );
}


PANEL_SELECTION_FILTER::~PANEL_SELECTION_FILTER()
{
    m_flashTimer.Stop();
    m_flashCounters.clear();

    if( auto* view = FindSequoiaFilterView( this ) )
        view->DetachCallbacks();

    m_frame->Unbind( EDA_LANG_CHANGED, &PANEL_SELECTION_FILTER::OnLanguageChanged, this );
    m_frame->Unbind( EVT_PCB_SELECTION_FILTER_FLASH, &PANEL_SELECTION_FILTER::OnFlashEvent, this );
}


void PANEL_SELECTION_FILTER::SetCheckboxesFromFilter( PCB_SELECTION_FILTER_OPTIONS& aOptions )
{
    Freeze();

    m_cbLockedItems->SetValue( aOptions.lockedItems );
    m_cbFootprints->SetValue( aOptions.footprints );
    m_cbText->SetValue( aOptions.text );
    m_cbTracks->SetValue( aOptions.tracks );
    m_cbVias->SetValue( aOptions.vias );
    m_cbPads->SetValue( aOptions.pads );
    m_cbGraphics->SetValue( aOptions.graphics );
    m_cbZones->SetValue( aOptions.zones );
    m_cbKeepouts->SetValue( aOptions.keepouts );
    m_cbDimensions->SetValue( aOptions.dimensions );
    m_cbPoints->SetValue( aOptions.points );
    m_cbOtherItems->SetValue( aOptions.otherItems );

    m_cbAllItems->SetValue( aOptions.All() );

    Thaw();

    if( auto* view = FindSequoiaFilterView( this ) )
        view->SyncFromCheckboxes();
}


void PANEL_SELECTION_FILTER::OnFilterChanged( wxCommandEvent& aEvent )
{
    if( aEvent.GetEventObject() == m_cbAllItems )
    {
        bool newState = m_cbAllItems->GetValue();

        m_cbFootprints->SetValue( newState );
        m_cbText->SetValue( newState );
        m_cbTracks->SetValue( newState );
        m_cbVias->SetValue( newState );
        m_cbPads->SetValue( newState );
        m_cbGraphics->SetValue( newState );
        m_cbZones->SetValue( newState );
        m_cbKeepouts->SetValue( newState );
        m_cbDimensions->SetValue( newState );
        m_cbPoints->SetValue( newState );
        m_cbOtherItems->SetValue( newState );
    }

    PCB_SELECTION_FILTER_OPTIONS& opts = m_tool->GetFilter();

    bool allChecked = setFilterFromCheckboxes( opts );
    m_cbAllItems->SetValue( allChecked );

    if( auto* view = FindSequoiaFilterView( this ) )
        view->SyncFromCheckboxes();
}


bool PANEL_SELECTION_FILTER::setFilterFromCheckboxes( PCB_SELECTION_FILTER_OPTIONS& aOptions )
{
    aOptions.lockedItems = m_cbLockedItems->GetValue();
    aOptions.footprints  = m_cbFootprints->GetValue();
    aOptions.text        = m_cbText->GetValue();
    aOptions.tracks      = m_cbTracks->GetValue();
    aOptions.vias        = m_cbVias->GetValue();
    aOptions.pads        = m_cbPads->GetValue();
    aOptions.graphics    = m_cbGraphics->GetValue();
    aOptions.zones       = m_cbZones->GetValue();
    aOptions.keepouts    = m_cbKeepouts->GetValue();
    aOptions.dimensions  = m_cbDimensions->GetValue();
    aOptions.points      = m_cbPoints->GetValue();
    aOptions.otherItems  = m_cbOtherItems->GetValue();

    return aOptions.All();
}


void PANEL_SELECTION_FILTER::onRightClick( wxMouseEvent& aEvent )
{
    wxMenu menu;

    wxCheckBox* cb = dynamic_cast<wxCheckBox*>( aEvent.GetEventObject() );

    if( !cb )
        return;

    m_onlyCheckbox = cb;

    wxString label;
    label.Printf( _( "Only %s" ), cb->GetLabel().Lower() );

    menu.Append( new wxMenuItem( &menu, wxID_ANY, label, wxEmptyString, wxITEM_NORMAL ) );
    menu.Bind( wxEVT_COMMAND_MENU_SELECTED, &PANEL_SELECTION_FILTER::onPopupSelection, this );
    PopupMenu( &menu );
}


void PANEL_SELECTION_FILTER::onPopupSelection( wxCommandEvent& aEvent )
{
    if( !m_onlyCheckbox )
        return;

    m_cbAllItems->SetValue( false );
    m_cbFootprints->SetValue( false );
    m_cbText->SetValue( false );
    m_cbTracks->SetValue( false );
    m_cbVias->SetValue( false );
    m_cbPads->SetValue( false );
    m_cbGraphics->SetValue( false );
    m_cbZones->SetValue( false );
    m_cbKeepouts->SetValue( false );
    m_cbDimensions->SetValue( false );
    m_cbPoints->SetValue( false );
    m_cbOtherItems->SetValue( false );

    m_onlyCheckbox->SetValue( true );
    m_onlyCheckbox = nullptr;

    wxCommandEvent dummy;
    OnFilterChanged( dummy );
}


void PANEL_SELECTION_FILTER::OnLanguageChanged( wxCommandEvent& aEvent )
{
    if( auto* view = FindSequoiaFilterView( this ) )
        view->Refresh( false );
    aEvent.Skip();
}


void PANEL_SELECTION_FILTER::flashCheckbox( wxCheckBox* aBox )
{
    if( !aBox )
        return;

    m_flashCounters[aBox] = m_flashSteps;

    if( auto* view = FindSequoiaFilterView( this ) )
        view->SetFlashState( m_flashCounters, m_flashSteps );
}


void PANEL_SELECTION_FILTER::onFlashTimer( wxTimerEvent& aEvent )
{
    for( auto it = m_flashCounters.begin(); it != m_flashCounters.end(); )
    {
        int step = --( it->second );

        if( step <= 0 )
            it = m_flashCounters.erase( it );
        else
            ++it;
    }

    if( m_flashCounters.empty() )
        m_flashTimer.Stop();

    if( auto* view = FindSequoiaFilterView( this ) )
        view->SetFlashState( m_flashCounters, m_flashSteps );
}


void PANEL_SELECTION_FILTER::onPanelPaint( wxPaintEvent& aEvent )
{
    aEvent.Skip();
}


void PANEL_SELECTION_FILTER::OnFlashEvent( PCB_SELECTION_FILTER_EVENT& aEvent )
{
    const PCB_SELECTION_FILTER_OPTIONS& aOptions = aEvent.m_options;

    if( aOptions.lockedItems )
        flashCheckbox( m_cbLockedItems );

    if( aOptions.footprints )
        flashCheckbox( m_cbFootprints );

    if( aOptions.text )
        flashCheckbox( m_cbText );

    if( aOptions.tracks )
        flashCheckbox( m_cbTracks );

    if( aOptions.vias )
        flashCheckbox( m_cbVias );

    if( aOptions.pads )
        flashCheckbox( m_cbPads );

    if( aOptions.graphics )
        flashCheckbox( m_cbGraphics );

    if( aOptions.zones )
        flashCheckbox( m_cbZones );

    if( aOptions.keepouts )
        flashCheckbox( m_cbKeepouts );

    if( aOptions.dimensions )
        flashCheckbox( m_cbDimensions );

    if( aOptions.points )
        flashCheckbox( m_cbPoints );

    if( aOptions.otherItems )
        flashCheckbox( m_cbOtherItems );

    if( !m_flashCounters.empty() )
        m_flashTimer.Start( 50 );
}
