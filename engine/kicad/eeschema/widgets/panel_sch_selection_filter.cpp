/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2024 Jon Evans <jon@craftyjon.com>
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

#include <project/sch_project_settings.h>
#include <sch_base_frame.h>
#include <tool/tool_manager.h>
#include <tools/sch_selection_tool.h>
#include <widgets/lixteen_sequoia_filter_view.h>
#include <widgets/panel_sch_selection_filter.h>
#include <wx/dcbuffer.h>
#include <wx/settings.h>
#include <wx/sizer.h>


wxDEFINE_EVENT( EVT_SCH_SELECTION_FILTER_FLASH, SCH_SELECTION_FILTER_EVENT );

namespace
{
LIXTEEN_SEQUOIA_FILTER_VIEW* FindSequoiaSchFilterView( wxWindow* aParent )
{
    return dynamic_cast<LIXTEEN_SEQUOIA_FILTER_VIEW*>(
            aParent ? aParent->FindWindow( wxS( "LixteenSequoiaFilterView" ) ) : nullptr );
}
}  // namespace

PANEL_SCH_SELECTION_FILTER::PANEL_SCH_SELECTION_FILTER( wxWindow* aParent ) :
        PANEL_SCH_SELECTION_FILTER_BASE( aParent ),
        m_frame( dynamic_cast<SCH_BASE_FRAME*>( aParent ) ),
        m_onlyCheckbox( nullptr )
{
    SetName( wxS( "LixteenSkipTheme" ) );
    SetBorders( false, false, false, false );

    wxASSERT( m_frame );
    m_tool = m_frame->GetToolManager()->GetTool<SCH_SELECTION_TOOL>();
    wxASSERT( m_tool );

    const bool isSymEditor = ( m_frame->GetFrameType() == FRAME_SCH_SYMBOL_EDITOR );

    // Hide legacy raw wxCheckBox grid (kept alive & synchronized under the hood)
    wxCheckBox* legacyBoxes[] = {
        m_cbAllItems, m_cbLockedItems, m_cbSymbols, m_cbText, m_cbWires, m_cbLabels,
        m_cbPins, m_cbGraphics, m_cbImages, m_cbRuleAreas, m_cbOtherItems
    };
    for( wxCheckBox* cb : legacyBoxes )
    {
        if( cb )
            cb->Hide();
    }

    auto setAllNonLocked = [this]( bool aVal )
    {
        m_cbSymbols->SetValue( aVal );
        m_cbPins->SetValue( aVal );
        m_cbWires->SetValue( aVal );
        m_cbLabels->SetValue( aVal );
        m_cbGraphics->SetValue( aVal );
        m_cbImages->SetValue( aVal );
        m_cbText->SetValue( aVal );
        m_cbRuleAreas->SetValue( aVal );
        m_cbOtherItems->SetValue( aVal );
    };

    auto isOnlySchBox = [this, isSymEditor]( wxCheckBox* aTarget ) -> bool
    {
        std::vector<wxCheckBox*> list;
        if( isSymEditor )
            list = { m_cbPins, m_cbText, m_cbGraphics, m_cbOtherItems };
        else
            list = { m_cbSymbols, m_cbPins, m_cbWires, m_cbLabels, m_cbGraphics,
                     m_cbImages, m_cbText, m_cbRuleAreas, m_cbOtherItems };

        for( wxCheckBox* cb : list )
        {
            if( !cb )
                continue;
            const bool want = ( cb == aTarget );
            if( cb->GetValue() != want )
                return false;
        }
        return true;
    };

    std::vector<LIXTEEN_SEQUOIA_FILTER_VIEW::PresetSpec> presets;
    std::vector<LIXTEEN_SEQUOIA_FILTER_VIEW::ItemSpec>   items;

    if( isSymEditor )
    {
        presets = {
            {
                wxString::FromUTF8( "全选" ),
                wxString::FromUTF8( "启用全部符号编辑对象" ),
                [setAllNonLocked]() { setAllNonLocked( true ); },
                [this]() { return m_cbPins->GetValue() && m_cbText->GetValue() && m_cbGraphics->GetValue() && m_cbOtherItems->GetValue(); }
            },
            {
                wxString::FromUTF8( "仅引脚" ),
                wxString::FromUTF8( "仅选中符号引脚" ),
                [this, setAllNonLocked]() { setAllNonLocked( false ); m_cbPins->SetValue( true ); },
                [isOnlySchBox, this]() { return isOnlySchBox( m_cbPins ); }
            },
            {
                wxString::FromUTF8( "仅图形" ),
                wxString::FromUTF8( "仅选中符号图形线条" ),
                [this, setAllNonLocked]() { setAllNonLocked( false ); m_cbGraphics->SetValue( true ); },
                [isOnlySchBox, this]() { return isOnlySchBox( m_cbGraphics ); }
            },
            {
                wxString::FromUTF8( "仅文本" ),
                wxString::FromUTF8( "仅选中符号文字" ),
                [this, setAllNonLocked]() { setAllNonLocked( false ); m_cbText->SetValue( true ); },
                [isOnlySchBox, this]() { return isOnlySchBox( m_cbText ); }
            },
        };
        items = {
            { m_cbPins,        wxString::FromUTF8( "引脚" ),   wxEmptyString, true },
            { m_cbText,        wxString::FromUTF8( "文本" ),   wxEmptyString, true },
            { m_cbGraphics,    wxString::FromUTF8( "图形" ),   wxEmptyString, true },
            { m_cbLockedItems, wxString::FromUTF8( "锁定项" ), wxString::FromUTF8( "允许选中已锁定的对象" ), false },
            { m_cbOtherItems,  wxString::FromUTF8( "其他" ),   wxEmptyString, true },
        };
    }
    else
    {
        presets = {
            {
                wxString::FromUTF8( "全选" ),
                wxString::FromUTF8( "启用全部原理图对象" ),
                [setAllNonLocked]() { setAllNonLocked( true ); },
                [this]() { return m_cbAllItems && m_cbAllItems->GetValue(); }
            },
            {
                wxString::FromUTF8( "仅器件" ),
                wxString::FromUTF8( "仅选中原理图器件符号" ),
                [this, setAllNonLocked]() { setAllNonLocked( false ); m_cbSymbols->SetValue( true ); },
                [isOnlySchBox, this]() { return isOnlySchBox( m_cbSymbols ); }
            },
            {
                wxString::FromUTF8( "仅导线" ),
                wxString::FromUTF8( "仅选中原理图连接导线" ),
                [this, setAllNonLocked]() { setAllNonLocked( false ); m_cbWires->SetValue( true ); },
                [isOnlySchBox, this]() { return isOnlySchBox( m_cbWires ); }
            },
            {
                wxString::FromUTF8( "仅标号" ),
                wxString::FromUTF8( "仅选中网络标号" ),
                [this, setAllNonLocked]() { setAllNonLocked( false ); m_cbLabels->SetValue( true ); },
                [isOnlySchBox, this]() { return isOnlySchBox( m_cbLabels ); }
            },
        };
        items = {
            { m_cbSymbols,     wxString::FromUTF8( "器件" ),   wxEmptyString, true },
            { m_cbWires,       wxString::FromUTF8( "导线" ),   wxEmptyString, true },
            { m_cbLabels,      wxString::FromUTF8( "标号" ),   wxEmptyString, true },
            { m_cbPins,        wxString::FromUTF8( "引脚" ),   wxEmptyString, true },
            { m_cbText,        wxString::FromUTF8( "文本" ),   wxEmptyString, true },
            { m_cbGraphics,    wxString::FromUTF8( "图形" ),   wxEmptyString, true },
            { m_cbImages,      wxString::FromUTF8( "图片" ),   wxEmptyString, true },
            { m_cbRuleAreas,   wxString::FromUTF8( "规则区" ), wxEmptyString, true },
            { m_cbLockedItems, wxString::FromUTF8( "锁定项" ), wxString::FromUTF8( "允许选中已锁定的对象" ), false },
            { m_cbOtherItems,  wxString::FromUTF8( "其他" ),   wxEmptyString, true },
        };
    }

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

    SCH_SELECTION_FILTER_OPTIONS& opts = m_tool->GetFilter();
    SetCheckboxesFromFilter( opts );

    m_frame->Bind( EDA_LANG_CHANGED, &PANEL_SCH_SELECTION_FILTER::OnLanguageChanged, this );

    SetMinSize( view->GetBestSize() );

    m_flashSteps = 10;
    m_defaultBg  = GetBackgroundColour();
    m_flashTimer.SetOwner( this );
    Bind( wxEVT_TIMER, &PANEL_SCH_SELECTION_FILTER::onFlashTimer, this );
    aParent->Bind( EVT_SCH_SELECTION_FILTER_FLASH, &PANEL_SCH_SELECTION_FILTER::OnFlashEvent, this );
}


PANEL_SCH_SELECTION_FILTER::~PANEL_SCH_SELECTION_FILTER()
{
    m_flashTimer.Stop();
    m_flashCounters.clear();

    if( auto* view = FindSequoiaSchFilterView( this ) )
        view->DetachCallbacks();

    m_frame->Unbind( EDA_LANG_CHANGED, &PANEL_SCH_SELECTION_FILTER::OnLanguageChanged, this );
    m_frame->Unbind( EVT_SCH_SELECTION_FILTER_FLASH, &PANEL_SCH_SELECTION_FILTER::OnFlashEvent, this );
}


void PANEL_SCH_SELECTION_FILTER::SetCheckboxesFromFilter( SCH_SELECTION_FILTER_OPTIONS& aOptions )
{
    Freeze();

    m_cbLockedItems->SetValue( aOptions.lockedItems );
    m_cbSymbols->SetValue( aOptions.symbols );
    m_cbText->SetValue( aOptions.text );
    m_cbWires->SetValue( aOptions.wires );
    m_cbLabels->SetValue( aOptions.labels );
    m_cbPins->SetValue( aOptions.pins );
    m_cbGraphics->SetValue( aOptions.graphics );
    m_cbImages->SetValue( aOptions.images );
    m_cbRuleAreas->SetValue( aOptions.ruleAreas );
    m_cbOtherItems->SetValue( aOptions.otherItems );

    m_cbAllItems->SetValue( aOptions.All() );

    Thaw();

    if( auto* view = FindSequoiaSchFilterView( this ) )
        view->SyncFromCheckboxes();
}


void PANEL_SCH_SELECTION_FILTER::OnFilterChanged( wxCommandEvent& aEvent )
{
    if( aEvent.GetEventObject() == m_cbAllItems )
    {
        bool newState = m_cbAllItems->GetValue();

        m_cbSymbols->SetValue( newState );
        m_cbText->SetValue( newState );
        m_cbWires->SetValue( newState );
        m_cbLabels->SetValue( newState );
        m_cbPins->SetValue( newState );
        m_cbGraphics->SetValue( newState );
        m_cbImages->SetValue( newState );
        m_cbRuleAreas->SetValue( newState );
        m_cbOtherItems->SetValue( newState );
    }

    SCH_SELECTION_FILTER_OPTIONS& opts = m_tool->GetFilter();

    bool allChecked = setFilterFromCheckboxes( opts );
    m_cbAllItems->SetValue( allChecked );

    if( auto* view = FindSequoiaSchFilterView( this ) )
        view->SyncFromCheckboxes();
}


bool PANEL_SCH_SELECTION_FILTER::setFilterFromCheckboxes( SCH_SELECTION_FILTER_OPTIONS& aOptions )
{
    aOptions.lockedItems = m_cbLockedItems->GetValue();
    aOptions.symbols     = m_cbSymbols->GetValue();
    aOptions.text        = m_cbText->GetValue();
    aOptions.wires       = m_cbWires->GetValue();
    aOptions.labels      = m_cbLabels->GetValue();
    aOptions.pins        = m_cbPins->GetValue();
    aOptions.graphics    = m_cbGraphics->GetValue();
    aOptions.images      = m_cbImages->GetValue();
    aOptions.ruleAreas   = m_cbRuleAreas->GetValue();
    aOptions.otherItems  = m_cbOtherItems->GetValue();

    return aOptions.All();
}


void PANEL_SCH_SELECTION_FILTER::onRightClick( wxMouseEvent& aEvent )
{
    wxMenu menu;

    wxCheckBox* cb = dynamic_cast<wxCheckBox*>( aEvent.GetEventObject() );

    if( !cb )
        return;

    m_onlyCheckbox = cb;

    wxString label;
    label.Printf( _( "Only %s" ), cb->GetLabel().Lower() );

    menu.Append( new wxMenuItem( &menu, wxID_ANY, label, wxEmptyString, wxITEM_NORMAL ) );
    menu.Bind( wxEVT_COMMAND_MENU_SELECTED, &PANEL_SCH_SELECTION_FILTER::onPopupSelection, this );
    PopupMenu( &menu );
}


void PANEL_SCH_SELECTION_FILTER::onPopupSelection( wxCommandEvent& aEvent )
{
    if( !m_onlyCheckbox )
        return;

    m_cbAllItems->SetValue( false );
    m_cbSymbols->SetValue( false );
    m_cbText->SetValue( false );
    m_cbWires->SetValue( false );
    m_cbLabels->SetValue( false );
    m_cbPins->SetValue( false );
    m_cbGraphics->SetValue( false );
    m_cbImages->SetValue( false );
    m_cbOtherItems->SetValue( false );
    m_cbRuleAreas->SetValue( false );

    m_onlyCheckbox->SetValue( true );
    m_onlyCheckbox = nullptr;

    wxCommandEvent dummy;
    OnFilterChanged( dummy );
}


void PANEL_SCH_SELECTION_FILTER::OnLanguageChanged( wxCommandEvent& aEvent )
{
    if( auto* view = FindSequoiaSchFilterView( this ) )
        view->Refresh( false );
    aEvent.Skip();
}


void PANEL_SCH_SELECTION_FILTER::flashCheckbox( wxCheckBox* aBox )
{
    if( !aBox )
        return;

    m_flashCounters[aBox] = m_flashSteps;

    if( auto* view = FindSequoiaSchFilterView( this ) )
        view->SetFlashState( m_flashCounters, m_flashSteps );
}


void PANEL_SCH_SELECTION_FILTER::onFlashTimer( wxTimerEvent& aEvent )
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

    if( auto* view = FindSequoiaSchFilterView( this ) )
        view->SetFlashState( m_flashCounters, m_flashSteps );
}


void PANEL_SCH_SELECTION_FILTER::onPanelPaint( wxPaintEvent& aEvent )
{
    aEvent.Skip();
}


void PANEL_SCH_SELECTION_FILTER::OnFlashEvent( SCH_SELECTION_FILTER_EVENT& aEvent )
{
    const SCH_SELECTION_FILTER_OPTIONS& aOptions = aEvent.m_options;

    if( aOptions.lockedItems )
        flashCheckbox( m_cbLockedItems );

    if( aOptions.symbols )
        flashCheckbox( m_cbSymbols );

    if( aOptions.text )
        flashCheckbox( m_cbText );

    if( aOptions.wires )
        flashCheckbox( m_cbWires );

    if( aOptions.labels )
        flashCheckbox( m_cbLabels );

    if( aOptions.pins )
        flashCheckbox( m_cbPins );

    if( aOptions.graphics )
        flashCheckbox( m_cbGraphics );

    if( aOptions.images )
        flashCheckbox( m_cbImages );

    if( aOptions.ruleAreas )
        flashCheckbox( m_cbRuleAreas );

    if( aOptions.otherItems )
        flashCheckbox( m_cbOtherItems );

    if( !m_flashCounters.empty() )
        m_flashTimer.Start( 50 );
}
