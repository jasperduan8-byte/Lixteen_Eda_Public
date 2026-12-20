/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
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

#include "dialog_tuning_pattern_properties.h"

#include <advanced_config.h>
#include <bitmaps.h>
#include <pcb_base_edit_frame.h>
#include <board.h>
#include <board_design_settings.h>
#include <pcb_track.h>
#include <drc/drc_engine.h>
#include <lixteen/pcb/xsignals_store.h>
#include <algorithm>
#include <unordered_map>
#include <wx/choice.h>
#include <wx/filename.h>


DIALOG_TUNING_PATTERN_PROPERTIES::DIALOG_TUNING_PATTERN_PROPERTIES( PCB_BASE_EDIT_FRAME*   aFrame,
                                                                    PNS::MEANDER_SETTINGS& aSettings,
                                                                    PNS::ROUTER_MODE       aMeanderType,
                                                                    const DRC_CONSTRAINT&  aConstraint ) :
        DIALOG_TUNING_PATTERN_PROPERTIES_BASE( aFrame ),
        m_constraint( aConstraint ),
        m_targetLength( aFrame, m_targetLengthLabel, m_targetLengthCtrl, m_targetLengthUnits ),
        m_targetDelay( aFrame, m_targetDelayLabel, m_targetDelayCtrl, m_targetDelayUnits ),
        m_minA( aFrame, m_track_minALabel, m_minACtrl, m_minAUnits ),
        m_maxA( aFrame, m_maxALabel, m_maxACtrl, m_maxAUnits ),
        m_spacing( aFrame, m_spacingLabel, m_spacingCtrl, m_spacingUnits ),
        m_r( aFrame, m_rLabel, m_rCtrl, m_rUnits ),
        m_settings( aSettings ),
        m_mode( aMeanderType ),
        m_parentFrame( aFrame )
{
    m_targetDelay.SetUnits( EDA_UNITS::PS );
    m_r.SetUnits( EDA_UNITS::PERCENT );

    // Add compact 45-degree Sawtooth meander option (index 2)
    if( m_cornerCtrl && m_cornerCtrl->GetCount() == 2 )
        m_cornerCtrl->Append( _( "锯齿 (Sawtooth)" ) );

    // AD/Allegro quick target picker: select from xSignals Match Groups or any routed board net!
    if( m_mode != PNS::PNS_MODE_TUNE_DIFF_PAIR_SKEW && aFrame && aFrame->GetBoard() && GetSizer() )
    {
        BOARD* brd = aFrame->GetBoard();
        std::unordered_map<std::string, double> netLenMm;
        for( const PCB_TRACK* tr : brd->Tracks() )
        {
            if( !tr || tr->Type() == PCB_VIA_T ) continue;
            const wxString wn = tr->GetNetname();
            if( wn.IsEmpty() ) continue;
            const std::string key = wn.ToUTF8().data() ? std::string( wn.ToUTF8().data() ) : std::string();
            netLenMm[key] += pcbIUScale.IUTomm( tr->GetLength() );
        }

        wxBoxSizer* quickRow = new wxBoxSizer( wxHORIZONTAL );
        quickRow->Add( new wxStaticText( this, wxID_ANY, _( "快速目标 (xSignals / 参考网):" ) ),
                       0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 6 ) );
        m_quickTargetChoice = new wxChoice( this, wxID_ANY );
        m_quickTargetChoice->Append( _( "— 手动输入或保留规则目标 —" ) );
        m_quickTargetMm.push_back( -1.0 );
        m_quickTargetTolMm.push_back( 0.25 );

        // 1. xSignals Match Groups from .lixteen_xsignals.json
        std::vector<lixteen::pcb::XSignalGroupSpec> groups;
        std::filesystem::path bp( brd->GetFileName().ToStdWstring() );
        const auto xsPath = lixteen::pcb::XSignalsPathForBoardOrProject( bp );
        if( lixteen::pcb::LoadXSignalGroupsJson( xsPath, groups ) )
        {
            for( const auto& g : groups )
            {
                double refMm = 0.0;
                if( g.ref_index >= 0 && static_cast<size_t>( g.ref_index ) < g.members.size() )
                    refMm = lixteen::pcb::ComputeXSignalMemberLengthMm( g.members[static_cast<size_t>( g.ref_index )], netLenMm );
                else
                {
                    for( const auto& m : g.members )
                        refMm = std::max( refMm, lixteen::pcb::ComputeXSignalMemberLengthMm( m, netLenMm ) );
                }
                if( refMm > 0.05 )
                {
                    m_quickTargetChoice->Append( wxString::Format(
                            _( "[等长组] %s → %.2f mm (±%.2f mm)" ),
                            wxString::FromUTF8( g.group_name ), refMm, g.tolerance_mm ) );
                    m_quickTargetMm.push_back( refMm );
                    m_quickTargetTolMm.push_back( g.tolerance_mm );
                }
            }
        }

        // 2. Top routed board nets sorted descending by length (AD "From Net")
        std::vector<std::pair<double, std::string>> rankedNets;
        rankedNets.reserve( netLenMm.size() );
        for( const auto& kv : netLenMm )
        {
            if( kv.second > 0.2 )
                rankedNets.emplace_back( kv.second, kv.first );
        }
        std::sort( rankedNets.begin(), rankedNets.end(),
                   []( const auto& a, const auto& b ) { return a.first > b.first; } );
        const size_t cap = std::min<size_t>( rankedNets.size(), 60 );
        for( size_t i = 0; i < cap; ++i )
        {
            m_quickTargetChoice->Append( wxString::Format(
                    _( "[参考网] %s (%.2f mm)" ),
                    wxString::FromUTF8( rankedNets[i].second ), rankedNets[i].first ) );
            m_quickTargetMm.push_back( rankedNets[i].first );
            m_quickTargetTolMm.push_back( 0.25 );
        }
        m_quickTargetChoice->SetSelection( 0 );
        m_quickTargetChoice->Bind( wxEVT_CHOICE, [this]( wxCommandEvent& )
        {
            const int sel = m_quickTargetChoice->GetSelection();
            if( sel <= 0 || static_cast<size_t>( sel ) >= m_quickTargetMm.size() )
                return;
            const double mm = m_quickTargetMm[static_cast<size_t>( sel )];
            if( mm <= 0.0 )
                return;
            m_overrideCustomRules->SetValue( true );
            m_radioBtnLength->SetValue( true );
            m_radioBtnDelay->SetValue( false );
            m_settings.m_isTimeDomain = false;
            m_targetLength.Enable( true );
            m_targetDelay.Enable( false );
            m_targetLength.SetValue( pcbIUScale.mmToIU( mm ) );
            m_sourceInfo->Show( false );
        } );
        quickRow->Add( m_quickTargetChoice, 1, wxEXPAND );
        GetSizer()->Insert( 0, quickRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );
    }

    switch( m_mode )
    {
    case PNS::PNS_MODE_TUNE_SINGLE:
        m_legend->SetBitmap( KiBitmapBundle( BITMAPS::tune_single_track_length_legend ) );
        break;

    case PNS::PNS_MODE_TUNE_DIFF_PAIR:
        m_legend->SetBitmap( KiBitmapBundle( BITMAPS::tune_diff_pair_length_legend ) );
        break;

    case PNS::PNS_MODE_TUNE_DIFF_PAIR_SKEW:
        m_legend->SetBitmap( KiBitmapBundle( BITMAPS::tune_diff_pair_skew_legend ) );
        m_targetLengthLabel->SetLabel( _( "Target Skew: " ) );
        m_targetDelayLabel->SetLabel( _( "Target Skew Delay: " ) );
        break;

    default:
        break;
    }

    // Bitmap has a new size, so recalculate sizes
    GetSizer()->SetSizeHints( this );
    SetupStandardButtons();

    SetInitialFocus( m_targetLengthCtrl );

    GetSizer()->SetSizeHints( this );
    Centre();
}


bool DIALOG_TUNING_PATTERN_PROPERTIES::TransferDataToWindow()
{
    if( m_mode == PNS::PNS_MODE_TUNE_DIFF_PAIR_SKEW )
    {
        if( m_settings.m_isTimeDomain )
        {
            m_targetLength.SetValue( wxEmptyString );
            m_targetDelay.SetValue( m_settings.m_targetSkewDelay.Opt() );

            if( m_targetDelay.GetValue() == PNS::MEANDER_SETTINGS::SKEW_UNCONSTRAINED )
                m_targetDelay.SetValue( wxEmptyString );
        }
        else
        {
            m_targetDelay.SetValue( wxEmptyString );
            m_targetLength.SetValue( m_settings.m_targetSkew.Opt() );

            if( m_targetLength.GetValue() == PNS::MEANDER_SETTINGS::LENGTH_UNCONSTRAINED )
                m_targetLength.SetValue( wxEmptyString );
        }
    }
    else
    {
        if( m_settings.m_isTimeDomain )
        {
            m_targetLength.SetValue( wxEmptyString );
            m_targetDelay.SetValue( m_settings.m_targetLengthDelay.Opt() );

            if( m_targetDelay.GetValue() == PNS::MEANDER_SETTINGS::DELAY_UNCONSTRAINED )
                m_targetDelay.SetValue( wxEmptyString );
        }
        else
        {
            m_targetDelay.SetValue( wxEmptyString );
            m_targetLength.SetValue( m_settings.m_targetLength.Opt() );

            if( m_targetLength.GetValue() == PNS::MEANDER_SETTINGS::LENGTH_UNCONSTRAINED )
                m_targetLength.SetValue( wxEmptyString );
        }
    }

    m_overrideCustomRules->SetValue( m_settings.m_overrideCustomRules );

    m_targetLength.Enable( ( m_constraint.IsNull() || m_settings.m_overrideCustomRules )
                           && !m_settings.m_isTimeDomain );
    m_targetDelay.Enable( ( m_constraint.IsNull() || m_settings.m_overrideCustomRules ) && m_settings.m_isTimeDomain );

    m_radioBtnLength->Enable( m_constraint.IsNull() || m_settings.m_overrideCustomRules );
    m_radioBtnDelay->Enable( m_constraint.IsNull() || m_settings.m_overrideCustomRules );

    m_radioBtnLength->SetValue( !m_settings.m_isTimeDomain );
    m_radioBtnDelay->SetValue( m_settings.m_isTimeDomain );

    if( !m_constraint.IsNull() )
        m_sourceInfo->SetLabel( wxString::Format( _( "(from %s)" ), m_constraint.GetName() ) );

    m_sourceInfo->Show( !m_constraint.IsNull() && !m_settings.m_overrideCustomRules );

    m_minA.SetValue( m_settings.m_minAmplitude );
    m_maxA.SetValue( m_settings.m_maxAmplitude );
    m_spacing.SetValue( m_settings.m_spacing );
    int cornerSel = 0;
    if( m_settings.m_cornerStyle == PNS::MEANDER_STYLE_ROUND )
        cornerSel = 1;
    else if( m_settings.m_cornerStyle == PNS::MEANDER_STYLE_SAWTOOTH && m_cornerCtrl->GetCount() > 2 )
        cornerSel = 2;
    m_cornerCtrl->SetSelection( cornerSel );
    m_r.SetValue( m_settings.m_cornerRadiusPercentage );
    m_singleSided->SetValue( m_settings.m_singleSided );

    return true;
}


bool DIALOG_TUNING_PATTERN_PROPERTIES::TransferDataFromWindow()
{
    if( m_mode == PNS::PNS_MODE_TUNE_DIFF_PAIR_SKEW )
    {
        int lastTargetSkew = 0;

        if( m_targetLengthCtrl->GetValue().IsEmpty() )
            lastTargetSkew = PNS::MEANDER_SETTINGS::SKEW_UNCONSTRAINED;
        else
            lastTargetSkew = m_targetLength.GetIntValue();

        if( lastTargetSkew != m_constraint.GetValue().Opt() )
            m_settings.SetTargetSkew( lastTargetSkew );
        else
            m_settings.m_targetSkew = m_constraint.GetValue();

        if( m_targetDelayCtrl->GetValue().IsEmpty() )
            lastTargetSkew = PNS::MEANDER_SETTINGS::SKEW_UNCONSTRAINED;
        else
            lastTargetSkew = m_targetDelay.GetIntValue();

        if( lastTargetSkew != m_constraint.GetValue().Opt() )
            m_settings.SetTargetSkewDelay( lastTargetSkew );
        else
            m_settings.SetTargetSkewDelay( m_constraint.GetValue() );
    }
    else
    {
        long long int lastTarget = PNS::MEANDER_SETTINGS::LENGTH_UNCONSTRAINED;

        if( m_targetLengthCtrl->GetValue().IsEmpty() )
            lastTarget = PNS::MEANDER_SETTINGS::LENGTH_UNCONSTRAINED;
        else
            lastTarget = m_targetLength.GetIntValue();

        if( lastTarget != m_constraint.GetValue().Opt() )
            m_settings.SetTargetLength( lastTarget );
        else
            m_settings.SetTargetLength( m_constraint.GetValue() );

        if( m_targetDelayCtrl->GetValue().IsEmpty() )
            lastTarget = PNS::MEANDER_SETTINGS::DELAY_UNCONSTRAINED;
        else
            lastTarget = m_targetDelay.GetIntValue();

        if( lastTarget != m_constraint.GetValue().Opt() )
            m_settings.SetTargetLengthDelay( lastTarget );
        else
            m_settings.SetTargetLengthDelay( m_constraint.GetValue() );
    }

    m_settings.m_overrideCustomRules = m_overrideCustomRules->GetValue();

    if( m_radioBtnLength->IsEnabled() )
    {
        if( m_radioBtnLength->GetValue() )
            m_settings.m_isTimeDomain = false;
        else
            m_settings.m_isTimeDomain = true;
    }

    m_settings.m_minAmplitude = m_minA.GetIntValue();
    m_settings.m_maxAmplitude = m_maxA.GetIntValue();
    m_settings.m_spacing = m_spacing.GetIntValue();
    const int cSel = m_cornerCtrl->GetSelection();
    if( cSel == 1 )
        m_settings.m_cornerStyle = PNS::MEANDER_STYLE_ROUND;
    else if( cSel == 2 )
        m_settings.m_cornerStyle = PNS::MEANDER_STYLE_SAWTOOTH;
    else
        m_settings.m_cornerStyle = PNS::MEANDER_STYLE_CHAMFER;
    m_settings.m_cornerRadiusPercentage = m_r.GetIntValue();
    m_settings.m_singleSided = m_singleSided->GetValue();

    return true;
}


void DIALOG_TUNING_PATTERN_PROPERTIES::onOverrideCustomRules( wxCommandEvent& event )
{
    m_targetLength.Enable( ( event.IsChecked() || m_constraint.IsNull() ) && !m_settings.m_isTimeDomain );
    m_targetDelay.Enable( ( event.IsChecked() || m_constraint.IsNull() ) && m_settings.m_isTimeDomain );
    m_radioBtnLength->Enable( event.IsChecked() || m_constraint.IsNull() );
    m_radioBtnDelay->Enable( event.IsChecked() || m_constraint.IsNull() );

    if( !event.IsChecked() && !m_constraint.IsNull() )
    {
        if( m_constraint.GetOption( DRC_CONSTRAINT::OPTIONS::SPACE_DOMAIN ) )
        {
            m_targetLength.SetValue( m_constraint.GetValue().Opt() );
            m_targetDelay.SetValue( wxEmptyString );
        }
        else
        {
            m_targetLength.SetValue( wxEmptyString );
            m_targetDelay.SetValue( m_constraint.GetValue().Opt() );
        }

        m_sourceInfo->Show( true );
    }
    else
    {
        m_sourceInfo->Show( false );
    }
}


void DIALOG_TUNING_PATTERN_PROPERTIES::onRadioBtnTargetLengthClick( wxCommandEvent& event )
{
    if( event.IsChecked() )
    {
        m_targetLength.Enable( true );
        m_targetDelay.Enable( false );
    }
}


void DIALOG_TUNING_PATTERN_PROPERTIES::onRadioBtnTargetDelayClick( wxCommandEvent& event )
{
    if( event.IsChecked() )
    {
        m_targetLength.Enable( false );
        m_targetDelay.Enable( true );
    }
}
