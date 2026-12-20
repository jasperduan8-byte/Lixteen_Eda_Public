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

#include "tools/pcb_viewer_tools.h"

#include <wx/clipbrd.h>
#include <wx/dcbuffer.h>
#include <wx/display.h>
#include <wx/graphics.h>
#include <wx/textctrl.h>
#include <wx/weakref.h>

#include <3d_viewer/eda_3d_viewer_frame.h>
#include <board.h>
#include <footprint.h>
#include <footprint_editor_settings.h>
#include <gal/graphics_abstraction_layer.h>
#include <kiplatform/ui.h>
#include <pad.h>
#include <pcb_base_frame.h>
#include <pcb_edit_frame.h>
#include <pcb_shape.h>
#include <pcb_text.h>
#include <pcb_track.h>
#include <lixteen_snap_runtime.h>
#include <preview_items/ruler_item.h>
#include <preview_items/two_point_geom_manager.h>
#include <pgm_base.h>
#include <settings/settings_manager.h>
#include <tool/actions.h>
#include <tool/tool_manager.h>
#include <tools/pcb_grid_helper.h>
#include <tools/pcb_actions.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <set>
#include <unordered_map>

namespace
{

LIXTEEN_MEASURE_COMMIT_MOVER s_lixteenMeasureCommitMover = nullptr;

std::string MeasureWxToUtf8( const wxString& aStr )
{
    const wxScopedCharBuffer u = aStr.ToUTF8();
    return u ? std::string( u.data(), u.length() ) : std::string();
}


bool LixteenResolveAnchorOnBoard( BOARD* aBoard, const LIXTEEN_MEASURE_ANCHOR& aAnchor,
                                  VECTOR2I& aOutPos )
{
    if( !aBoard || aAnchor.kind == LIXTEEN_MEASURE_ANCHOR_KIND::FREE || aAnchor.itemUuid == niluuid )
        return false;

    BOARD_ITEM* item = aBoard->ResolveItem( aAnchor.itemUuid, true );
    if( !item )
        return false;

    switch( aAnchor.kind )
    {
    case LIXTEEN_MEASURE_ANCHOR_KIND::PAD:
        if( item->Type() == PCB_PAD_T )
        {
            aOutPos = static_cast<PAD*>( item )->GetPosition();
            return true;
        }
        return false;

    case LIXTEEN_MEASURE_ANCHOR_KIND::FOOTPRINT_ORIGIN:
        if( item->Type() == PCB_FOOTPRINT_T )
        {
            aOutPos = static_cast<FOOTPRINT*>( item )->GetPosition();
            return true;
        }
        return false;

    case LIXTEEN_MEASURE_ANCHOR_KIND::FOOTPRINT_GEOM_CENTER:
        if( item->Type() == PCB_FOOTPRINT_T )
        {
            FOOTPRINT* fp = static_cast<FOOTPRINT*>( item );
            if( fp->Pads().empty() )
            {
                aOutPos = fp->GetPosition();
                return true;
            }
            BOX2I pbox;
            bool  first = true;
            for( const PAD* p : fp->Pads() )
            {
                if( !p )
                    continue;
                if( first )
                {
                    pbox  = BOX2I( p->GetPosition(), VECTOR2I( 0, 0 ) );
                    first = false;
                }
                else
                {
                    pbox.Merge( p->GetPosition() );
                }
            }
            aOutPos = first ? fp->GetPosition() : pbox.Centre();
            return true;
        }
        return false;

    case LIXTEEN_MEASURE_ANCHOR_KIND::VIA:
        if( item->Type() == PCB_VIA_T )
        {
            aOutPos = static_cast<PCB_VIA*>( item )->GetPosition();
            return true;
        }
        return false;

    case LIXTEEN_MEASURE_ANCHOR_KIND::TRACK_START:
    case LIXTEEN_MEASURE_ANCHOR_KIND::TRACK_END:
    case LIXTEEN_MEASURE_ANCHOR_KIND::TRACK_MID:
        if( item->Type() == PCB_TRACE_T )
        {
            PCB_TRACK* tr = static_cast<PCB_TRACK*>( item );
            if( aAnchor.kind == LIXTEEN_MEASURE_ANCHOR_KIND::TRACK_START )
                aOutPos = tr->GetStart();
            else if( aAnchor.kind == LIXTEEN_MEASURE_ANCHOR_KIND::TRACK_END )
                aOutPos = tr->GetEnd();
            else
                aOutPos = ( tr->GetStart() + tr->GetEnd() ) / 2;
            return true;
        }
        return false;

    case LIXTEEN_MEASURE_ANCHOR_KIND::ARC_START:
    case LIXTEEN_MEASURE_ANCHOR_KIND::ARC_END:
    case LIXTEEN_MEASURE_ANCHOR_KIND::ARC_MID:
    case LIXTEEN_MEASURE_ANCHOR_KIND::ARC_CENTER:
        if( item->Type() == PCB_ARC_T )
        {
            PCB_ARC* arc = static_cast<PCB_ARC*>( item );
            if( aAnchor.kind == LIXTEEN_MEASURE_ANCHOR_KIND::ARC_START )
                aOutPos = arc->GetStart();
            else if( aAnchor.kind == LIXTEEN_MEASURE_ANCHOR_KIND::ARC_END )
                aOutPos = arc->GetEnd();
            else if( aAnchor.kind == LIXTEEN_MEASURE_ANCHOR_KIND::ARC_MID )
                aOutPos = arc->GetMid();
            else
                aOutPos = arc->GetCenter();
            return true;
        }
        return false;

    case LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT:
        if( item->Type() == PCB_SHAPE_T )
        {
            PCB_SHAPE* sh = static_cast<PCB_SHAPE*>( item );
            switch( sh->GetShape() )
            {
            case SHAPE_T::SEGMENT:
                if( aAnchor.subIndex == 0 )      aOutPos = sh->GetStart();
                else if( aAnchor.subIndex == 1 ) aOutPos = sh->GetEnd();
                else                             aOutPos = ( sh->GetStart() + sh->GetEnd() ) / 2;
                return true;
            case SHAPE_T::RECTANGLE:
            {
                const BOX2I bb = sh->GetBoundingBox();
                switch( aAnchor.subIndex )
                {
                case 0: aOutPos = bb.GetOrigin(); return true;
                case 1: aOutPos = VECTOR2I( bb.GetRight(), bb.GetTop() ); return true;
                case 2: aOutPos = VECTOR2I( bb.GetLeft(), bb.GetBottom() ); return true;
                case 3: aOutPos = bb.GetEnd(); return true;
                default: aOutPos = bb.Centre(); return true;
                }
            }
            case SHAPE_T::CIRCLE:
            {
                const VECTOR2I c = sh->GetCenter();
                const int      r = sh->GetRadius();
                switch( aAnchor.subIndex )
                {
                case 1: aOutPos = c + VECTOR2I( r, 0 ); return true;
                case 2: aOutPos = c + VECTOR2I( -r, 0 ); return true;
                case 3: aOutPos = c + VECTOR2I( 0, r ); return true;
                case 4: aOutPos = c + VECTOR2I( 0, -r ); return true;
                default: aOutPos = c; return true;
                }
            }
            case SHAPE_T::ARC:
                if( aAnchor.subIndex == 1 )      aOutPos = sh->GetStart();
                else if( aAnchor.subIndex == 2 ) aOutPos = sh->GetEnd();
                else if( aAnchor.subIndex == 3 ) aOutPos = sh->GetArcMid();
                else                             aOutPos = sh->GetCenter();
                return true;
            default:
                return false;
            }
        }
        return false;

    default:
        return false;
    }
}


BOARD_ITEM* LixteenResolveMovableBoardItem( BOARD* aBoard, const LIXTEEN_MEASURE_ANCHOR& aAnchor,
                                            std::string& aOutName )
{
    aOutName = "自由坐标";
    if( !aBoard || aAnchor.kind == LIXTEEN_MEASURE_ANCHOR_KIND::FREE || aAnchor.itemUuid == niluuid )
        return nullptr;

    BOARD_ITEM* item = aBoard->ResolveItem( aAnchor.itemUuid, true );
    if( !item )
        return nullptr;

    if( aAnchor.kind == LIXTEEN_MEASURE_ANCHOR_KIND::PAD && item->Type() == PCB_PAD_T )
    {
        if( FOOTPRINT* fp = static_cast<PAD*>( item )->GetParentFootprint() )
        {
            const std::string ref = MeasureWxToUtf8( fp->GetReference() );
            aOutName = ref.empty() ? "器件" : ( "器件 " + ref );
            return fp;
        }
        return nullptr;
    }

    if( item->Type() == PCB_FOOTPRINT_T )
    {
        const std::string ref = MeasureWxToUtf8( static_cast<FOOTPRINT*>( item )->GetReference() );
        aOutName = ref.empty() ? "器件" : ( "器件 " + ref );
        return item;
    }

    if( item->Type() == PCB_VIA_T )
    {
        const std::string net = MeasureWxToUtf8( static_cast<PCB_VIA*>( item )->GetShortNetname() );
        aOutName = net.empty() ? "过孔" : ( "过孔 " + net );
        return item;
    }

    if( item->Type() == PCB_TRACE_T || item->Type() == PCB_ARC_T || item->Type() == PCB_SHAPE_T )
    {
        aOutName = !aAnchor.targetDisplayName.empty() ? aAnchor.targetDisplayName : "图元";
        return item;
    }

    return nullptr;
}


void RecomputePcbMeasureMetrics( LIXTEEN_MEASURE_RECORD& aRec, bool aInvertX, bool aInvertY )
{
    aRec.x1Mm = pcbIUScale.IUTomm( aRec.startIU.x );
    aRec.y1Mm = pcbIUScale.IUTomm( aRec.startIU.y );
    aRec.x2Mm = pcbIUScale.IUTomm( aRec.endIU.x );
    aRec.y2Mm = pcbIUScale.IUTomm( aRec.endIU.y );
    double dx = pcbIUScale.IUTomm( aRec.endIU.x - aRec.startIU.x );
    double dy = pcbIUScale.IUTomm( aRec.endIU.y - aRec.startIU.y );
    if( aInvertX ) dx = -dx;
    if( aInvertY ) dy = -dy;
    aRec.dxMm   = dx;
    aRec.dyMm   = dy;
    aRec.distMm = std::hypot( dx, dy );
    const VECTOR2D dv( aRec.endIU - aRec.startIU );
    aRec.angleDeg = ( dv.EuclideanNorm() > 1e-6 ) ? ( -EDA_ANGLE( dv ) ).AsDegrees() : 0.0;
}


class LIXTEEN_PCB_MEASURE_OVERLAY final : public EDA_ITEM
{
public:
    explicit LIXTEEN_PCB_MEASURE_OVERLAY( PCB_EDIT_FRAME* aFrame )
        : EDA_ITEM( NOT_USED ),
          m_frame( aFrame )
    {
    }

    const BOX2I ViewBBox() const override
    {
        BOX2I box;
        const auto& rt = LixteenGetMeasureRuntime();
        if( rt.editor == "pcb" && !rt.history.empty() )
            box.SetMaximum();
        return box;
    }

    std::vector<int> ViewGetLayers() const override
    {
        return { LAYER_GP_OVERLAY };
    }

    void ViewDraw( int aLayer, KIGFX::VIEW* aView ) const override
    {
        if( !m_frame || !aView || !aView->GetGAL() )
            return;

        auto& rt = LixteenGetMeasureRuntime();
        if( rt.editor != "pcb" || rt.history.empty() )
            return;

        // 60fps real-time anchor sync when footprints / vias / tracks move, rotate, flip, or undo!
        LixteenSyncPcbMeasureAnchors( m_frame );

        KIGFX::GAL* gal = aView->GetGAL();
        KIGFX::GAL_SCOPED_ATTRS scopedAttrs( *gal, KIGFX::GAL_SCOPED_ATTRS::ALL_ATTRS );
        gal->ResetTextAttributes();
        gal->SetTextMirrored( false );

        const EDA_UNITS units = m_frame->GetUserUnits();
        for( auto& rec : rt.history )
        {
            KIGFX::PREVIEW::RULER_ITEM::DrawAdCleanMeasurement(
                    aView, pcbIUScale, units,
                    VECTOR2D( rec.startIU ), VECTOR2D( rec.endIU ),
                    rec.displayMode, false, ( rt.selectedId == rec.id ), &rec );
        }
    }

    wxString GetClass() const override { return wxT( "LIXTEEN_PCB_MEASURE_OVERLAY" ); }
#if defined(DEBUG)
    void Show( int, std::ostream& ) const override {}
#endif

private:
    PCB_EDIT_FRAME* m_frame = nullptr;
};


std::unordered_map<PCB_EDIT_FRAME*, std::unique_ptr<LIXTEEN_PCB_MEASURE_OVERLAY>>&
MeasureOverlayRegistry()
{
    static std::unordered_map<PCB_EDIT_FRAME*, std::unique_ptr<LIXTEEN_PCB_MEASURE_OVERLAY>> s_map;
    return s_map;
}


class LixteenMeasureInlineEditorPopup final : public wxFrame
{
public:
    LixteenMeasureInlineEditorPopup( PCB_EDIT_FRAME* aFrame, uint64_t aRecordId,
                                     const std::string& aAxis, const wxPoint& aCenterScreen )
        : wxFrame( aFrame, wxID_ANY, wxString(), wxDefaultPosition, wxDefaultSize,
                   wxFRAME_TOOL_WINDOW | wxFRAME_FLOAT_ON_PARENT | wxFRAME_NO_TASKBAR | wxBORDER_NONE ),
          m_frame( aFrame ),
          m_recordId( aRecordId ),
          m_axis( aAxis ),
          m_imperial( aFrame && EDA_UNIT_UTILS::IsImperialUnit( aFrame->GetUserUnits() ) )
    {
        SetBackgroundStyle( wxBG_STYLE_PAINT );
        SetBackgroundColour( wxColour( 15, 21, 33 ) );

        if( m_axis == "x" )      m_accentCol = wxColour( 56, 189, 248 );
        else if( m_axis == "y" ) m_accentCol = wxColour( 52, 211, 153 );
        else                     m_accentCol = wxColour( 251, 191, 36 );

        auto* outer = new wxBoxSizer( wxVERTICAL );
        auto* row   = new wxBoxSizer( wxHORIZONTAL );

        wxString axisTag = ( m_axis == "x" ) ? wxS( "X:" ) : ( m_axis == "y" ? wxS( "Y:" ) : wxS( "D:" ) );
        m_axisLbl = new wxStaticText( this, wxID_ANY, axisTag );
        wxFont boldF = GetFont();
        boldF.SetPointSize( 10 );
        boldF.SetWeight( wxFONTWEIGHT_BOLD );
        m_axisLbl->SetFont( boldF );
        m_axisLbl->SetBackgroundColour( wxColour( 15, 21, 33 ) );
        m_axisLbl->SetForegroundColour( m_accentCol );

        m_input = new wxTextCtrl( this, wxID_ANY, wxString(), wxDefaultPosition,
                                  FromDIP( wxSize( 86, 24 ) ),
                                  wxTE_RIGHT | wxTE_PROCESS_ENTER | wxTE_PROCESS_TAB | wxBORDER_SIMPLE );
        m_input->SetFont( boldF );
        m_input->SetBackgroundColour( wxColour( 26, 35, 52 ) );
        m_input->SetForegroundColour( wxColour( 248, 250, 252 ) );

        m_unitLbl = new wxStaticText( this, wxID_ANY, m_imperial ? wxS( "mil" ) : wxS( "mm" ) );
        wxFont unitF = GetFont();
        unitF.SetPointSize( 9 );
        unitF.SetWeight( wxFONTWEIGHT_BOLD );
        m_unitLbl->SetFont( unitF );
        m_unitLbl->SetBackgroundColour( wxColour( 15, 21, 33 ) );
        m_unitLbl->SetForegroundColour( wxColour( 160, 174, 192 ) );
        m_unitLbl->SetCursor( wxCursor( wxCURSOR_HAND ) );
        m_unitLbl->SetToolTip( wxString::FromUTF8( "点击切换输入单位 mm / mil" ) );
        m_unitLbl->Bind( wxEVT_LEFT_UP, [this]( wxMouseEvent& )
        {
            m_imperial = !m_imperial;
            m_unitLbl->SetLabel( m_imperial ? wxS( "mil" ) : wxS( "mm" ) );
            refreshFromRecord();
            Layout();
            Fit();
            m_input->SetFocus();
            m_input->SelectAll();
        } );

        row->Add( m_axisLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 5 ) );
        row->Add( m_input, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP( 5 ) );
        row->Add( m_unitLbl, 0, wxALIGN_CENTER_VERTICAL );

        m_hintLbl = new wxStaticText( this, wxID_ANY, wxString() );
        wxFont hintF = GetFont();
        hintF.SetPointSize( 8 );
        m_hintLbl->SetFont( hintF );
        m_hintLbl->SetBackgroundColour( wxColour( 15, 21, 33 ) );
        m_hintLbl->SetForegroundColour( wxColour( 203, 213, 225 ) );

        outer->Add( row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP( 8 ) );
        outer->Add( m_hintLbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP( 6 ) );
        SetSizerAndFit( outer );

        refreshFromRecord();
        Layout();
        Fit();

        const wxSize sz = GetSize();
        wxPoint      pos( aCenterScreen.x - sz.x / 2, aCenterScreen.y - sz.y / 2 );
        const int    dispIdx = wxDisplay::GetFromPoint( aCenterScreen );
        const wxRect area    = wxDisplay( dispIdx != wxNOT_FOUND ? dispIdx : 0 ).GetClientArea();
        pos.x = std::clamp( pos.x, area.GetLeft() + 8, std::max( area.GetLeft() + 8, area.GetRight() - sz.x - 8 ) );
        pos.y = std::clamp( pos.y, area.GetTop() + 8,  std::max( area.GetTop() + 8,  area.GetBottom() - sz.y - 8 ) );
        Move( pos );

        Bind( wxEVT_PAINT, &LixteenMeasureInlineEditorPopup::onPaint, this );
        Bind( wxEVT_CHAR_HOOK, &LixteenMeasureInlineEditorPopup::onCharHook, this );
        Bind( wxEVT_ACTIVATE, &LixteenMeasureInlineEditorPopup::onActivate, this );
        m_input->Bind( wxEVT_TEXT_ENTER, [this]( wxCommandEvent& ) { commitAndClose(); } );
    }

    void FocusInput()
    {
        Show();
        Raise();
        m_input->SetFocus();
        m_input->SelectAll();
    }

    void SafeDismiss()
    {
        if( m_closing )
            return;
        m_closing = true;
        Hide();
        PCB_EDIT_FRAME* frame = m_frame.get();
        CallAfter( [this, frame]()
        {
            if( s_activePopup == this )
                s_activePopup = nullptr;
            Destroy();
            if( frame && frame->GetCanvas() )
                frame->GetCanvas()->SetFocus();
        } );
    }

    static LixteenMeasureInlineEditorPopup* s_activePopup;

private:
    LIXTEEN_MEASURE_RECORD* findRecord()
    {
        auto& rt = LixteenGetMeasureRuntime();
        for( auto& rec : rt.history )
        {
            if( rec.id == m_recordId )
                return &rec;
        }
        return nullptr;
    }

    void refreshFromRecord()
    {
        PCB_EDIT_FRAME*         frame = m_frame.get();
        LIXTEEN_MEASURE_RECORD* rec   = findRecord();
        if( !frame || !frame->GetBoard() || !rec )
            return;

        LixteenSyncPcbMeasureAnchors( frame );

        std::string targetName;
        BOARD_ITEM* targetItem = LixteenResolveMovableBoardItem( frame->GetBoard(), rec->endAnchor, targetName );
        if( !targetItem )
        {
            // Auto-swap if start is movable while end is a free point
            std::string startName;
            if( LixteenResolveMovableBoardItem( frame->GetBoard(), rec->startAnchor, startName ) )
            {
                std::swap( rec->startAnchor, rec->endAnchor );
                std::swap( rec->startIU, rec->endIU );
                std::swap( rec->startSnapLabel, rec->endSnapLabel );
                RecomputePcbMeasureMetrics( *rec, frame->GetPcbNewSettings()->m_Display.m_DisplayInvertXAxis,
                                            frame->GetPcbNewSettings()->m_Display.m_DisplayInvertYAxis );
                targetItem = LixteenResolveMovableBoardItem( frame->GetBoard(), rec->endAnchor, targetName );
            }
        }

        const double curMm = ( m_axis == "x" ) ? std::abs( rec->dxMm )
                           : ( m_axis == "y" ) ? std::abs( rec->dyMm )
                                               : rec->distMm;
        const double val = m_imperial ? ( curMm / 0.0254 ) : curMm;
        m_input->ChangeValue( m_imperial ? wxString::Format( "%.2f", val )
                                         : wxString::Format( "%.3f", val ) );

        if( targetItem )
        {
            m_hintLbl->SetLabel( wxString::Format(
                    wxString::FromUTF8( "移动【%s】· Enter 确定 · Tab 换对象 · Esc 取消" ),
                    wxString::FromUTF8( targetName ) ) );
        }
        else
        {
            m_hintLbl->SetLabel( wxString::FromUTF8( "起止点均为自由坐标，无可移动器件/过孔 · Esc 取消" ) );
        }
    }

    void swapTargetAnchor()
    {
        PCB_EDIT_FRAME*         frame = m_frame.get();
        LIXTEEN_MEASURE_RECORD* rec   = findRecord();
        if( !frame || !frame->GetBoard() || !rec )
            return;

        std::swap( rec->startAnchor, rec->endAnchor );
        std::swap( rec->startIU, rec->endIU );
        std::swap( rec->startSnapLabel, rec->endSnapLabel );
        RecomputePcbMeasureMetrics( *rec, frame->GetPcbNewSettings()->m_Display.m_DisplayInvertXAxis,
                                    frame->GetPcbNewSettings()->m_Display.m_DisplayInvertYAxis );
        ++LixteenGetMeasureRuntime().version;

        std::string targetName;
        BOARD_ITEM* targetItem = LixteenResolveMovableBoardItem( frame->GetBoard(), rec->endAnchor, targetName );
        if( targetItem )
        {
            m_hintLbl->SetLabel( wxString::Format(
                    wxString::FromUTF8( "移动【%s】· Enter 确定 · Tab 换对象 · Esc 取消" ),
                    wxString::FromUTF8( targetName ) ) );
        }
        else
        {
            m_hintLbl->SetLabel( wxString::FromUTF8( "当前终点为自由坐标 · 再按 Tab 切回可移动对象" ) );
        }

        Layout();
        Fit();
        if( frame->GetCanvas() )
            frame->GetCanvas()->Refresh();
    }

    void commitAndClose()
    {
        PCB_EDIT_FRAME*         frame = m_frame.get();
        LIXTEEN_MEASURE_RECORD* rec   = findRecord();
        if( !frame || !frame->GetBoard() || !rec )
        {
            SafeDismiss();
            return;
        }

        wxString raw = m_input->GetValue();
        raw.Trim( true ).Trim( false );
        bool useMil = m_imperial;
        if( raw.Lower().EndsWith( wxS( "mil" ) ) )
        {
            useMil = true;
            raw    = raw.Left( raw.Length() - 3 );
        }
        else if( raw.Lower().EndsWith( wxS( "mm" ) ) )
        {
            useMil = false;
            raw    = raw.Left( raw.Length() - 2 );
        }
        raw.Trim( true ).Trim( false );

        double num = 0.0;
        if( !raw.ToDouble( &num ) )
        {
            SafeDismiss();
            return;
        }

        std::string targetName;
        BOARD_ITEM* targetItem = LixteenResolveMovableBoardItem( frame->GetBoard(), rec->endAnchor, targetName );
        if( !targetItem )
        {
            frame->SetStatusText( wxString::FromUTF8( "测量终点为自由坐标，无法自动移动对象" ) );
            SafeDismiss();
            return;
        }

        if( targetItem->IsLocked() )
        {
            frame->SetStatusText( wxString::Format(
                    wxString::FromUTF8( "【%s】已锁定，已取消自动移动" ),
                    wxString::FromUTF8( targetName ) ) );
            SafeDismiss();
            return;
        }

        const double targetMm = useMil ? ( num * 0.0254 ) : num;
        const int    targetIU = pcbIUScale.mmToIU( std::abs( targetMm ) );
        const VECTOR2I p1     = rec->startIU;
        const VECTOR2I p2     = rec->endIU;
        const VECTOR2I delta  = p2 - p1;

        VECTOR2I moveDelta( 0, 0 );
        if( m_axis == "x" )
        {
            const int sign = ( num < 0.0 ) ? -1 : ( ( delta.x < 0 ) ? -1 : 1 );
            moveDelta.x    = ( p1.x + sign * targetIU ) - p2.x;
        }
        else if( m_axis == "y" )
        {
            const int sign = ( num < 0.0 ) ? -1 : ( ( delta.y < 0 ) ? -1 : 1 );
            moveDelta.y    = ( p1.y + sign * targetIU ) - p2.y;
        }
        else
        {
            const VECTOR2D dv( delta );
            const double   len = dv.EuclideanNorm();
            if( len > 1.0 )
            {
                const double scale = static_cast<double>( targetIU ) / len;
                const VECTOR2I newP2( p1.x + KiROUND( dv.x * scale ),
                                      p1.y + KiROUND( dv.y * scale ) );
                moveDelta = newP2 - p2;
            }
            else
            {
                moveDelta.x = targetIU;
            }
        }

        if( moveDelta.x != 0 || moveDelta.y != 0 )
        {
            if( s_lixteenMeasureCommitMover )
            {
                s_lixteenMeasureCommitMover(
                        frame, targetItem, moveDelta,
                        wxString::Format( wxString::FromUTF8( "按测量距离移动 %s" ),
                                          wxString::FromUTF8( targetName ) ) );
            }

            LixteenSyncPcbMeasureAnchors( frame );
            frame->SetStatusText( wxString::Format(
                    wxString::FromUTF8( "✓ 已移动【%s】至 %s = %.3f mm（Ctrl+Z 可撤销）" ),
                    wxString::FromUTF8( targetName ),
                    wxString::FromUTF8( m_axis == "x" ? "X" : ( m_axis == "y" ? "Y" : "D" ) ),
                    std::abs( targetMm ) ) );
            if( frame->GetCanvas() )
            {
                if( KIGFX::VIEW* v = frame->GetCanvas()->GetView() )
                    v->UpdateAllItems( KIGFX::GEOMETRY );
                frame->GetCanvas()->Refresh();
            }
        }

        SafeDismiss();
    }

    void onCharHook( wxKeyEvent& aEvt )
    {
        const int kc = aEvt.GetKeyCode();
        if( kc == WXK_ESCAPE )
        {
            SafeDismiss();
            return;
        }
        if( kc == WXK_RETURN || kc == WXK_NUMPAD_ENTER )
        {
            commitAndClose();
            return;
        }
        if( kc == WXK_TAB )
        {
            swapTargetAnchor();
            return;
        }
        aEvt.Skip();
    }

    void onActivate( wxActivateEvent& aEvt )
    {
        if( !aEvt.GetActive() && !m_closing )
            SafeDismiss();
        aEvt.Skip();
    }

    void onPaint( wxPaintEvent& )
    {
        wxAutoBufferedPaintDC dc( this );
        const wxSize sz = GetClientSize();
        dc.SetBrush( wxBrush( wxColour( 15, 21, 33 ) ) );
        dc.SetPen( *wxTRANSPARENT_PEN );
        dc.DrawRectangle( 0, 0, sz.x, sz.y );

        if( std::unique_ptr<wxGraphicsContext> gc( wxGraphicsContext::Create( dc ) ); gc )
        {
            gc->SetAntialiasMode( wxANTIALIAS_DEFAULT );
            gc->SetBrush( gc->CreateBrush( wxBrush( wxColour( 15, 21, 33 ) ) ) );
            gc->SetPen( gc->CreatePen( wxPen( m_accentCol, 2 ) ) );
            gc->DrawRoundedRectangle( 1.0, 1.0, std::max( 2.0, sz.x - 2.0 ),
                                      std::max( 2.0, sz.y - 2.0 ), FromDIP( 7 ) );
        }
        else
        {
            dc.SetPen( wxPen( m_accentCol, 2 ) );
            dc.DrawRectangle( 0, 0, sz.x, sz.y );
        }
    }

    wxWeakRef<PCB_EDIT_FRAME> m_frame;
    uint64_t                  m_recordId = 0;
    std::string               m_axis;
    bool                      m_imperial = false;
    bool                      m_closing  = false;
    wxColour                  m_accentCol;
    wxStaticText*             m_axisLbl  = nullptr;
    wxTextCtrl*               m_input    = nullptr;
    wxStaticText*             m_unitLbl  = nullptr;
    wxStaticText*             m_hintLbl  = nullptr;
};

LixteenMeasureInlineEditorPopup* LixteenMeasureInlineEditorPopup::s_activePopup = nullptr;

} // namespace


void LixteenSetPcbMeasureCommitMover( LIXTEEN_MEASURE_COMMIT_MOVER aMover )
{
    s_lixteenMeasureCommitMover = aMover;
}


void LixteenEnsurePcbMeasureOverlay( PCB_EDIT_FRAME* aFrame )
{
    if( !aFrame || !aFrame->GetCanvas() || !aFrame->GetCanvas()->GetView() )
        return;

    auto& reg = MeasureOverlayRegistry();
    auto  it  = reg.find( aFrame );
    if( it == reg.end() || !it->second )
    {
        auto ov = std::make_unique<LIXTEEN_PCB_MEASURE_OVERLAY>( aFrame );
        aFrame->GetCanvas()->GetView()->Add( ov.get() );
        aFrame->GetCanvas()->GetView()->SetVisible( ov.get(), true );
        reg[aFrame] = std::move( ov );
    }
    else
    {
        KIGFX::VIEW* view = aFrame->GetCanvas()->GetView();
        if( !view->HasItem( it->second.get() ) )
            view->Add( it->second.get() );
        view->SetVisible( it->second.get(), true );
    }
}


void LixteenDetachPcbMeasureOverlay( PCB_EDIT_FRAME* aFrame )
{
    LixteenCloseMeasureInlineEditor();
    if( !aFrame )
        return;

    auto& reg = MeasureOverlayRegistry();
    auto  it  = reg.find( aFrame );
    if( it != reg.end() )
    {
        if( it->second && aFrame->GetCanvas() && aFrame->GetCanvas()->GetView() )
            aFrame->GetCanvas()->GetView()->Remove( it->second.get() );
        reg.erase( it );
    }
}


void LixteenSyncPcbMeasureAnchors( PCB_EDIT_FRAME* aFrame )
{
    if( !aFrame || !aFrame->GetBoard() )
        return;

    BOARD* board   = aFrame->GetBoard();
    auto&  rt      = LixteenGetMeasureRuntime();
    if( rt.editor != "pcb" || rt.history.empty() )
        return;

    const bool invX = aFrame->GetPcbNewSettings()->m_Display.m_DisplayInvertXAxis;
    const bool invY = aFrame->GetPcbNewSettings()->m_Display.m_DisplayInvertYAxis;
    bool       anyChanged = false;

    for( auto& rec : rt.history )
    {
        VECTOR2I newStart = rec.startIU;
        VECTOR2I newEnd   = rec.endIU;
        const bool ok1 = LixteenResolveAnchorOnBoard( board, rec.startAnchor, newStart );
        const bool ok2 = LixteenResolveAnchorOnBoard( board, rec.endAnchor, newEnd );
        if( ( ok1 && newStart != rec.startIU ) || ( ok2 && newEnd != rec.endIU ) )
        {
            rec.startIU = newStart;
            rec.endIU   = newEnd;
            RecomputePcbMeasureMetrics( rec, invX, invY );
            anyChanged = true;
        }
    }

    if( anyChanged )
    {
        for( const auto& rec : rt.history )
        {
            if( rec.id == rt.selectedId || ( rt.selectedId == 0 && &rec == &rt.history.back() ) )
            {
                rt.current  = rec;
                rt.hasValue = true;
                break;
            }
        }
        ++rt.version;
    }
}


void LixteenCloseMeasureInlineEditor()
{
    if( LixteenMeasureInlineEditorPopup::s_activePopup )
    {
        LixteenMeasureInlineEditorPopup::s_activePopup->SafeDismiss();
    }
}


void LixteenOpenMeasureInlineEditor( PCB_EDIT_FRAME* aFrame, uint64_t aRecordId,
                                     const std::string& aAxis )
{
    if( !aFrame || !aFrame->GetCanvas() || !aFrame->GetCanvas()->GetView() )
        return;

    LixteenCloseMeasureInlineEditor();
    LixteenSelectMeasurement( aRecordId );
    LixteenSyncPcbMeasureAnchors( aFrame );

    auto& rt = LixteenGetMeasureRuntime();
    const LIXTEEN_MEASURE_RECORD* target = nullptr;
    for( const auto& rec : rt.history )
    {
        if( rec.id == aRecordId )
        {
            target = &rec;
            break;
        }
    }
    if( !target )
        return;

    VECTOR2D worldCenter = ( VECTOR2D( target->startIU ) + VECTOR2D( target->endIU ) ) * 0.5;
    if( aAxis == "x" && target->hasXPill )
        worldCenter = VECTOR2D( target->xPillBox.Centre() );
    else if( aAxis == "y" && target->hasYPill )
        worldCenter = VECTOR2D( target->yPillBox.Centre() );
    else if( aAxis == "d" && target->hasDiagPill )
        worldCenter = VECTOR2D( target->diagPillBox.Centre() );

    const VECTOR2D screenLocal = aFrame->GetCanvas()->GetView()->ToScreen( worldCenter );
    const wxPoint  screenPt    = aFrame->GetCanvas()->ClientToScreen(
            wxPoint( KiROUND( screenLocal.x ), KiROUND( screenLocal.y ) ) );

    auto* popup = new LixteenMeasureInlineEditorPopup( aFrame, aRecordId, aAxis, screenPt );
    LixteenMeasureInlineEditorPopup::s_activePopup = popup;
    popup->FocusInput();
}


bool PCB_VIEWER_TOOLS::Init()
{
    // Populate the context menu displayed during the tool (primarily the measure tool)
    auto activeToolCondition =
            [this] ( const SELECTION& aSel )
            {
                return !frame()->ToolStackIsEmpty();
            };

    CONDITIONAL_MENU& ctxMenu = m_menu->GetMenu();

    // "Cancel" goes at the top of the context menu when a tool is active
    if( !m_isDefaultTool )
    {
        ctxMenu.AddItem( ACTIONS::cancelInteractive,     activeToolCondition, 1 );
        ctxMenu.AddSeparator( 1 );
    }

    ctxMenu.AddSeparator(                                activeToolCondition, 2 );

    ctxMenu.AddItem( ACTIONS::copy,                      activeToolCondition, 3 );
    ctxMenu.AddSeparator(                                activeToolCondition, 3 );

    frame()->AddStandardSubMenus( *m_menu.get() );

    return true;
}


void PCB_VIEWER_TOOLS::Reset( RESET_REASON aReason )
{
}


int PCB_VIEWER_TOOLS::Show3DViewer( const TOOL_EVENT& aEvent )
{
    bool do_reload_board = true;    // reload board flag

    // At EDA_3D_VIEWER_FRAME creation, the current board is loaded, so disable loading
    // the current board if the 3D frame is not yet created
    if( frame()->Get3DViewerFrame() == nullptr )
        do_reload_board = false;

    EDA_3D_VIEWER_FRAME* draw3DFrame = frame()->CreateAndShow3D_Frame();

    if( frame()->IsType( FRAME_FOOTPRINT_VIEWER )
     || frame()->IsType( FRAME_FOOTPRINT_WIZARD ) )
    {
        // A stronger version of Raise() which promotes the window to its parent's level.
        KIPLATFORM::UI::ReparentModal( draw3DFrame );
    }

    // Only trigger a full 3D rebuild if the board or 3D visibility actually changed since
    // the last 3D sync; otherwise switch instantly using the warm OpenGL scene (< 15 ms).
    if( do_reload_board && draw3DFrame )
    {
        const bool needsReload = !frame()->IsType( FRAME_PCB_EDITOR )
                                 || draw3DFrame->NeedsBoardReload();
        if( needsReload )
            draw3DFrame->ArmCleanLoadingFirstPaint();
        frame()->Update3DView( needsReload, true );
    }

    // Sync any active PCB selection or highlighted net immediately into the 3D Viewer
    if( draw3DFrame && frame()->GetBoard() )
    {
        BOARD*                board = frame()->GetBoard();
        std::vector<wxString> refs;
        std::vector<int>      netCodes;
        int                   topCount = 0;
        int                   botCount = 0;

        for( const FOOTPRINT* fp : board->Footprints() )
        {
            if( !fp )
                continue;
            bool fpHit = fp->IsSelected();
            for( const PAD* p : fp->Pads() )
            {
                if( p && p->IsSelected() )
                {
                    fpHit = true;
                    if( p->GetNetCode() > 0 )
                        netCodes.push_back( p->GetNetCode() );
                }
            }
            if( fpHit && !fp->GetReference().IsEmpty() )
            {
                refs.push_back( fp->GetReference() );
                if( fp->IsFlipped() || fp->GetLayer() == B_Cu )
                    ++botCount;
                else
                    ++topCount;
            }
        }

        if( board->IsHighLightNetON() )
        {
            for( int nc : board->GetHighLightNetCodes() )
            {
                if( nc > 0 && std::find( netCodes.begin(), netCodes.end(), nc ) == netCodes.end() )
                    netCodes.push_back( nc );
            }
        }

        if( !refs.empty() || !netCodes.empty() )
        {
            const bool flipBottom = ( botCount > 0 && topCount == 0 ) || ( botCount > topCount );
            draw3DFrame->SyncCrossProbeHighlight( refs, netCodes, flipBottom );
        }
    }

    return 0;
}


template<class T> void Flip( T& aValue )
{
    aValue = !aValue;
}


int PCB_VIEWER_TOOLS::NextLineMode( const TOOL_EVENT& toolEvent )
{
    if( frame()->IsType( FRAME_PCB_EDITOR ) )
    {
        PCBNEW_SETTINGS* settings = GetAppSettings<PCBNEW_SETTINGS>( "pcbnew" );

        switch( settings->m_AngleSnapMode )
        {
        case LEADER_MODE::DIRECT: settings->m_AngleSnapMode = LEADER_MODE::DEG45; break;
        case LEADER_MODE::DEG45:  settings->m_AngleSnapMode = LEADER_MODE::DEG90; break;
        default:                  settings->m_AngleSnapMode = LEADER_MODE::DIRECT; break;
        }
    }
    else if( frame()->IsType( FRAME_FOOTPRINT_EDITOR ) )
    {
        FOOTPRINT_EDITOR_SETTINGS* settings = GetAppSettings<FOOTPRINT_EDITOR_SETTINGS>( "fpedit" );

        switch( settings->m_AngleSnapMode )
        {
        case LEADER_MODE::DIRECT: settings->m_AngleSnapMode = LEADER_MODE::DEG45; break;
        case LEADER_MODE::DEG45:  settings->m_AngleSnapMode = LEADER_MODE::DEG90; break;
        default:                  settings->m_AngleSnapMode = LEADER_MODE::DIRECT; break;
        }
    }
    else
    {
        LEADER_MODE& mode = frame()->GetViewerSettingsBase()->m_ViewersDisplay.m_AngleSnapMode;

        switch( mode )
        {
        case LEADER_MODE::DIRECT: mode = LEADER_MODE::DEG45; break;
        case LEADER_MODE::DEG45:  mode = LEADER_MODE::DEG90; break;
        default:                  mode = LEADER_MODE::DIRECT; break;
        }
    }

    frame()->UpdateStatusBar();

    // Notify other tools/UI (toolbars) that the angle snap mode has changed
    m_toolMgr->RunAction( PCB_ACTIONS::angleSnapModeChanged );

    return 0;
}


int PCB_VIEWER_TOOLS::ShowPadNumbers( const TOOL_EVENT& aEvent )
{
    PCB_VIEWERS_SETTINGS_BASE* cfg = frame()->GetViewerSettingsBase();
    Flip( cfg->m_ViewersDisplay.m_DisplayPadNumbers );

    for( FOOTPRINT* fp : board()->Footprints() )
    {
        for( PAD* pad : fp->Pads() )
            view()->Update( pad, KIGFX::REPAINT );
    }

    canvas()->Refresh();

    return 0;
}


int PCB_VIEWER_TOOLS::PadDisplayMode( const TOOL_EVENT& aEvent )
{
    PCB_VIEWERS_SETTINGS_BASE* cfg = frame()->GetViewerSettingsBase();
    Flip( cfg->m_ViewersDisplay.m_DisplayPadFill );

    for( FOOTPRINT* fp : board()->Footprints() )
    {
        for( PAD* pad : fp->Pads() )
            view()->Update( pad, KIGFX::REPAINT );
    }

    canvas()->Refresh();

    return 0;
}


int PCB_VIEWER_TOOLS::GraphicOutlines( const TOOL_EVENT& aEvent )
{
    PCB_VIEWERS_SETTINGS_BASE* cfg = frame()->GetViewerSettingsBase();
    Flip( cfg->m_ViewersDisplay.m_DisplayGraphicsFill );

    for( FOOTPRINT* fp : board()->Footprints() )
    {
        for( BOARD_ITEM* item : fp->GraphicalItems() )
        {
            KICAD_T t = item->Type();

            if( t == PCB_SHAPE_T || BaseType( t ) == PCB_DIMENSION_T )
                view()->Update( item, KIGFX::REPAINT );
        }
    }

    for( BOARD_ITEM* item : board()->Drawings() )
    {
        KICAD_T t = item->Type();

        if( t == PCB_SHAPE_T || BaseType( t ) == PCB_DIMENSION_T || t == PCB_TARGET_T )
            view()->Update( item, KIGFX::REPAINT );
    }

    canvas()->Refresh();

    return 0;
}


int PCB_VIEWER_TOOLS::TextOutlines( const TOOL_EVENT& aEvent )
{
    PCB_VIEWERS_SETTINGS_BASE* cfg = frame()->GetViewerSettingsBase();
    Flip( cfg->m_ViewersDisplay.m_DisplayTextFill );

    for( FOOTPRINT* fp : board()->Footprints() )
    {
        for( PCB_FIELD* field : fp->GetFields() )
        {
            wxCHECK2( field, continue );

            view()->Update( field, KIGFX::REPAINT );
        }

        for( BOARD_ITEM* item : fp->GraphicalItems() )
        {
            if( item->Type() == PCB_TEXT_T )
                view()->Update( item, KIGFX::REPAINT );
        }
    }

    for( BOARD_ITEM* item : board()->Drawings() )
    {
        KICAD_T t = item->Type();

        if( t == PCB_TEXT_T || t == PCB_TEXTBOX_T || BaseType( t ) == PCB_DIMENSION_T )
            view()->Update( item, KIGFX::REPAINT );
    }

    canvas()->Refresh();

    return 0;
}


using KIGFX::PREVIEW::TWO_POINT_GEOMETRY_MANAGER;


int PCB_VIEWER_TOOLS::MeasureTool( const TOOL_EVENT& aEvent )
{
    if( IsFootprintFrame() && !frame()->GetModel() )
        return 0;

    if( frame()->IsCurrentTool( ACTIONS::measureTool ) )
        return 0;

    auto& view     = *getView();
    auto& controls = *getViewControls();

    frame()->PushTool( aEvent );

    bool invertXAxis = displayOptions().m_DisplayInvertXAxis;
    bool invertYAxis = displayOptions().m_DisplayInvertYAxis;

    if( IsFootprintFrame() )
    {
        invertXAxis = frame()->GetFootprintEditorSettings()->m_DisplayInvertXAxis;
        invertYAxis = frame()->GetFootprintEditorSettings()->m_DisplayInvertYAxis;
    }

    TWO_POINT_GEOMETRY_MANAGER twoPtMgr;
    PCB_GRID_HELPER            grid( m_toolMgr, frame()->GetMagneticItemsSettings() );
    bool                       originSet = false;
    EDA_UNITS                  units = frame()->GetUserUnits();
    KIGFX::PREVIEW::RULER_ITEM ruler( twoPtMgr, pcbIUScale, units, invertXAxis, invertYAxis );
    ruler.SetAdCleanStyle( true );
    ruler.SetActiveSegmentVisible( false );

    PCB_EDIT_FRAME* pcbEditFrame = frame()->IsType( FRAME_PCB_EDITOR )
                                           ? static_cast<PCB_EDIT_FRAME*>( frame() )
                                           : nullptr;
    if( pcbEditFrame )
    {
        LixteenEnsurePcbMeasureOverlay( pcbEditFrame );
        ruler.SetDrawHistory( false ); // Drawn persistently by LIXTEEN_PCB_MEASURE_OVERLAY
    }

    LixteenSyncMeasureSnapFromGlobal();
    LIXTEEN_MEASURE_RUNTIME& rt = LixteenGetMeasureRuntime();
    rt.active        = true;
    rt.measuring     = false;
    rt.editor        = "pcb";
    rt.hoverSnapped  = false;
    rt.hoverSnapLabel.clear();
    rt.hoverSnapKind.clear();
    ++rt.version;

    uint64_t               lastClearNonce = rt.clearNonce;
    std::string            activeStartSnapLabel;
    LIXTEEN_MEASURE_ANCHOR activeStartAnchor;
    LIXTEEN_MEASURE_ANCHOR hoverAnchor;

    uint64_t                               lastPillClickId = 0;
    std::string                            lastPillClickAxis;
    std::chrono::steady_clock::time_point  lastPillClickTs{};

    auto toUtf8 = []( const wxString& s ) -> std::string
    {
        const wxScopedCharBuffer u = s.ToUTF8();
        return u ? std::string( u.data(), u.length() ) : std::string();
    };

    auto makeRecord = [&]( const VECTOR2I& aStart, const VECTOR2I& aEnd,
                           const std::string& aStartLbl, const std::string& aEndLbl,
                           const LIXTEEN_MEASURE_ANCHOR& aStartAnc,
                           const LIXTEEN_MEASURE_ANCHOR& aEndAnc ) -> LIXTEEN_MEASURE_RECORD
    {
        LIXTEEN_MEASURE_RECORD rec;
        rec.displayMode    = rt.defaultDisplayMode;
        rec.startIU        = aStart;
        rec.endIU          = aEnd;
        rec.startSnapLabel = aStartLbl;
        rec.endSnapLabel   = aEndLbl;
        rec.startAnchor    = aStartAnc;
        rec.endAnchor      = aEndAnc;
        RecomputePcbMeasureMetrics( rec, invertXAxis, invertYAxis );
        return rec;
    };

    // Selective geometric snap resolver honoring live unified snap filters
    // and capturing stable KIID anchors for 60fps dynamic tracking & inline driving edits
    auto resolveGeometricSnap = [&]( const VECTOR2I& aRawPos, bool aBypassSnap, bool aDisableGrid,
                                     bool& aOutSnapped, std::string& aOutKind, std::string& aOutLabel,
                                     LIXTEEN_MEASURE_ANCHOR& aOutAnchor ) -> VECTOR2I
    {
        aOutSnapped = false;
        aOutKind    = "free";
        aOutLabel   = "自由点";
        aOutAnchor  = LIXTEEN_MEASURE_ANCHOR{};

        LixteenSyncMeasureSnapIfStale();
        const auto snapCfg = LixteenGetSnapConfig();
        const auto& opt = rt.snap;
        const bool allowTextSnap = snapCfg.master_enabled && snapCfg.pcb.text_char;
        const bool anyGeom = opt.padCenter || opt.viaCenter || opt.fpCenter ||
                             opt.vertex || opt.midpoint || opt.arcCenter || allowTextSnap;

        if( !aBypassSnap && snapCfg.master_enabled && anyGeom )
        {
            const double snapRad = std::max( 1000.0, view.ToWorld( snapCfg.snap_radius_px ) );
            const int    radI    = static_cast<int>( std::min( snapRad, static_cast<double>( INT_MAX / 4 ) ) );
            const BOX2I  searchBox( aRawPos - VECTOR2I( radI, radI ), VECTOR2I( radI * 2, radI * 2 ) );

            std::vector<KIGFX::VIEW::LAYER_ITEM_PAIR> queried;
            view.Query( searchBox, queried );

            std::set<BOARD_ITEM*>  seen;
            double                 bestScore = snapRad;
            VECTOR2I               bestPos   = aRawPos;
            std::string            bestKind;
            std::string            bestLabel;
            LIXTEEN_MEASURE_ANCHOR bestAnchor;

            auto consider = [&]( const VECTOR2I& aPt, double aBias,
                                 const char* aKind, const std::string& aLbl,
                                 LIXTEEN_MEASURE_ANCHOR_KIND aAncKind,
                                 const KIID& aUuid, int aSubIdx,
                                 const std::string& aMoveName )
            {
                const double d = VECTOR2D( aPt - aRawPos ).EuclideanNorm();
                if( d <= snapRad )
                {
                    const double score = d * aBias;
                    if( score < bestScore )
                    {
                        bestScore                    = score;
                        bestPos                      = aPt;
                        bestKind                     = aKind;
                        bestLabel                    = aLbl;
                        bestAnchor.kind              = aAncKind;
                        bestAnchor.itemUuid          = aUuid;
                        bestAnchor.subIndex          = aSubIdx;
                        bestAnchor.targetDisplayName = aMoveName;
                    }
                }
            };

            for( const auto& pair : queried )
            {
                KIGFX::VIEW_ITEM* vi = pair.first;
                if( !vi || !vi->IsBOARD_ITEM() || !view.IsVisible( vi ) )
                    continue;
                BOARD_ITEM* item = static_cast<BOARD_ITEM*>( vi );
                if( !seen.insert( item ).second )
                    continue;

                switch( item->Type() )
                {
                case PCB_PAD_T:
                {
                    PAD* pad = static_cast<PAD*>( item );
                    const bool isNpth = ( pad->GetAttribute() == PAD_ATTRIB::NPTH );
                    const bool hitHole = pad->HasHole() && opt.viaCenter;
                    const bool hitPad  = !isNpth && opt.padCenter;
                    if( hitHole || hitPad )
                    {
                        std::string lbl = isNpth ? "孔中心" : "焊盘中心";
                        std::string mv  = "器件";
                        if( FOOTPRINT* fp = pad->GetParentFootprint() )
                        {
                            const std::string ref  = toUtf8( fp->GetReference() );
                            const std::string pnum = toUtf8( pad->GetNumber() );
                            if( !ref.empty() )
                            {
                                lbl += " · " + ref + ( pnum.empty() ? "" : ( "." + pnum ) );
                                mv   = "器件 " + ref;
                            }
                        }
                        consider( pad->GetPosition(), 0.80, isNpth ? "via" : "pad", lbl,
                                  LIXTEEN_MEASURE_ANCHOR_KIND::PAD, pad->m_Uuid, 0, mv );
                    }
                    if( opt.fpCenter )
                    {
                        if( FOOTPRINT* fp = pad->GetParentFootprint() )
                        {
                            if( seen.insert( fp ).second )
                            {
                                const std::string ref = toUtf8( fp->GetReference() );
                                const std::string mv  = ref.empty() ? "器件" : ( "器件 " + ref );
                                consider( fp->GetPosition(), 0.90, "fp",
                                          ref.empty() ? "器件中心" : ( "器件中心 · " + ref ),
                                          LIXTEEN_MEASURE_ANCHOR_KIND::FOOTPRINT_ORIGIN, fp->m_Uuid, 0, mv );
                            }
                        }
                    }
                    break;
                }
                case PCB_VIA_T:
                {
                    if( opt.viaCenter )
                    {
                        PCB_VIA* via = static_cast<PCB_VIA*>( item );
                        const std::string net = toUtf8( via->GetShortNetname() );
                        const std::string mv  = net.empty() ? "过孔" : ( "过孔 " + net );
                        consider( via->GetPosition(), 0.82, "via",
                                  net.empty() ? "过孔中心" : ( "过孔中心 · " + net ),
                                  LIXTEEN_MEASURE_ANCHOR_KIND::VIA, via->m_Uuid, 0, mv );
                    }
                    break;
                }
                case PCB_FOOTPRINT_T:
                {
                    if( opt.fpCenter )
                    {
                        FOOTPRINT* fp = static_cast<FOOTPRINT*>( item );
                        const std::string ref = toUtf8( fp->GetReference() );
                        const std::string lbl = ref.empty() ? "器件中心" : ( "器件中心 · " + ref );
                        const std::string mv  = ref.empty() ? "器件" : ( "器件 " + ref );
                        consider( fp->GetPosition(), 0.88, "fp", lbl,
                                  LIXTEEN_MEASURE_ANCHOR_KIND::FOOTPRINT_ORIGIN, fp->m_Uuid, 0, mv );
                        if( !fp->Pads().empty() )
                        {
                            BOX2I pbox;
                            bool  first = true;
                            for( const PAD* p : fp->Pads() )
                            {
                                if( !p ) continue;
                                if( first ) { pbox = BOX2I( p->GetPosition(), VECTOR2I( 0, 0 ) ); first = false; }
                                else pbox.Merge( p->GetPosition() );
                            }
                            if( !first && pbox.Centre() != fp->GetPosition() )
                            {
                                consider( pbox.Centre(), 0.92, "fp", lbl + " (几何中心)",
                                          LIXTEEN_MEASURE_ANCHOR_KIND::FOOTPRINT_GEOM_CENTER, fp->m_Uuid, 0, mv );
                            }
                        }
                    }
                    break;
                }
                case PCB_TRACE_T:
                {
                    PCB_TRACK* tr = static_cast<PCB_TRACK*>( item );
                    if( opt.vertex )
                    {
                        consider( tr->GetStart(), 0.94, "vertex", "走线端点",
                                  LIXTEEN_MEASURE_ANCHOR_KIND::TRACK_START, tr->m_Uuid, 0, "走线" );
                        consider( tr->GetEnd(),   0.94, "vertex", "走线端点",
                                  LIXTEEN_MEASURE_ANCHOR_KIND::TRACK_END, tr->m_Uuid, 0, "走线" );
                    }
                    if( opt.midpoint )
                    {
                        consider( ( tr->GetStart() + tr->GetEnd() ) / 2, 0.98, "mid", "走线中点",
                                  LIXTEEN_MEASURE_ANCHOR_KIND::TRACK_MID, tr->m_Uuid, 0, "走线" );
                    }
                    break;
                }
                case PCB_ARC_T:
                {
                    PCB_ARC* arc = static_cast<PCB_ARC*>( item );
                    if( opt.vertex )
                    {
                        consider( arc->GetStart(), 0.94, "vertex", "圆弧端点",
                                  LIXTEEN_MEASURE_ANCHOR_KIND::ARC_START, arc->m_Uuid, 0, "圆弧走线" );
                        consider( arc->GetEnd(),   0.94, "vertex", "圆弧端点",
                                  LIXTEEN_MEASURE_ANCHOR_KIND::ARC_END, arc->m_Uuid, 0, "圆弧走线" );
                    }
                    if( opt.midpoint )
                    {
                        consider( arc->GetMid(), 0.97, "mid", "圆弧中点",
                                  LIXTEEN_MEASURE_ANCHOR_KIND::ARC_MID, arc->m_Uuid, 0, "圆弧走线" );
                    }
                    if( opt.arcCenter )
                    {
                        consider( arc->GetCenter(), 0.86, "arc", "圆弧圆心",
                                  LIXTEEN_MEASURE_ANCHOR_KIND::ARC_CENTER, arc->m_Uuid, 0, "圆弧走线" );
                    }
                    break;
                }
                case PCB_SHAPE_T:
                {
                    PCB_SHAPE* sh = static_cast<PCB_SHAPE*>( item );
                    switch( sh->GetShape() )
                    {
                    case SHAPE_T::SEGMENT:
                        if( opt.vertex )
                        {
                            consider( sh->GetStart(), 0.95, "vertex", "线段端点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 0, "图形线段" );
                            consider( sh->GetEnd(),   0.95, "vertex", "线段端点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 1, "图形线段" );
                        }
                        if( opt.midpoint )
                            consider( ( sh->GetStart() + sh->GetEnd() ) / 2, 0.99, "mid", "线段中点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 2, "图形线段" );
                        break;
                    case SHAPE_T::RECTANGLE:
                    {
                        const BOX2I bb = sh->GetBoundingBox();
                        if( opt.vertex )
                        {
                            consider( bb.GetOrigin(),                           0.95, "vertex", "矩形顶点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 0, "矩形图形" );
                            consider( VECTOR2I( bb.GetRight(), bb.GetTop() ),   0.95, "vertex", "矩形顶点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 1, "矩形图形" );
                            consider( VECTOR2I( bb.GetLeft(), bb.GetBottom() ), 0.95, "vertex", "矩形顶点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 2, "矩形图形" );
                            consider( bb.GetEnd(),                              0.95, "vertex", "矩形顶点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 3, "矩形图形" );
                        }
                        if( opt.midpoint )
                            consider( bb.Centre(), 0.96, "mid", "矩形中心",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 4, "矩形图形" );
                        break;
                    }
                    case SHAPE_T::CIRCLE:
                        if( opt.arcCenter )
                            consider( sh->GetCenter(), 0.86, "arc", "圆心",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 0, "圆形图形" );
                        if( opt.vertex )
                        {
                            const VECTOR2I c = sh->GetCenter();
                            const int r = sh->GetRadius();
                            consider( c + VECTOR2I( r, 0 ),  0.96, "vertex", "圆象限点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 1, "圆形图形" );
                            consider( c + VECTOR2I( -r, 0 ), 0.96, "vertex", "圆象限点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 2, "圆形图形" );
                            consider( c + VECTOR2I( 0, r ),  0.96, "vertex", "圆象限点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 3, "圆形图形" );
                            consider( c + VECTOR2I( 0, -r ), 0.96, "vertex", "圆象限点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 4, "圆形图形" );
                        }
                        break;
                    case SHAPE_T::ARC:
                        if( opt.arcCenter )
                            consider( sh->GetCenter(), 0.86, "arc", "圆弧圆心",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 0, "圆弧图形" );
                        if( opt.vertex )
                        {
                            consider( sh->GetStart(), 0.95, "vertex", "圆弧端点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 1, "圆弧图形" );
                            consider( sh->GetEnd(),   0.95, "vertex", "圆弧端点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 2, "圆弧图形" );
                        }
                        if( opt.midpoint )
                            consider( sh->GetArcMid(), 0.97, "mid", "圆弧中点",
                                      LIXTEEN_MEASURE_ANCHOR_KIND::SHAPE_PT, sh->m_Uuid, 3, "圆弧图形" );
                        break;
                    default:
                        break;
                    }
                    break;
                }
                case PCB_TEXT_T:
                case PCB_FIELD_T:
                {
                    if( allowTextSnap )
                    {
                        PCB_TEXT* txt = static_cast<PCB_TEXT*>( item );
                        const std::string shown = toUtf8( txt->GetShownText( true ) );
                        const std::string lbl = shown.empty() ? "字符中心" : ( "字符 · " + shown );
                        consider( txt->GetBoundingBox().Centre(), 0.92, "text", lbl,
                                  LIXTEEN_MEASURE_ANCHOR_KIND::FREE, txt->m_Uuid, 0, "字符" );
                    }
                    break;
                }
                default:
                    break;
                }
            }

            if( !bestKind.empty() )
            {
                aOutSnapped = true;
                aOutKind    = bestKind;
                aOutLabel   = bestLabel;
                aOutAnchor  = bestAnchor;
                return bestPos;
            }
        }

        if( opt.grid && !aDisableGrid && view.GetGAL()->GetGridSnapping() )
        {
            aOutKind  = "grid";
            aOutLabel = "栅格点";
            return grid.AlignGrid( aRawPos );
        }

        return aRawPos;
    };

    view.Add( &ruler );
    view.SetVisible( &ruler, true );

    auto setCursor =
            [&]()
            {
                frame()->GetCanvas()->SetCurrentCursor( KICURSOR::MEASURE );
            };

    auto cleanup =
            [&] ()
            {
                ruler.SetActiveSegmentVisible( false );
                controls.SetAutoPan( false );
                controls.CaptureCursor( false );
                controls.ForceCursorPosition( false );
                originSet    = false;
                rt.measuring = false;
                ++rt.version;
                view.SetVisible( &ruler, rt.hoverSnapped );
                view.Update( &ruler, KIGFX::GEOMETRY );
            };

    Activate();
    // Must be done after Activate() so that it gets set into the correct context
    controls.ShowCursor( true );
    controls.SetAutoPan( false );
    controls.CaptureCursor( false );
    controls.ForceCursorPosition( false );

    // Set initial cursor
    setCursor();

    while( TOOL_EVENT* evt = Wait() )
    {
        setCursor();

        if( lastClearNonce != rt.clearNonce )
        {
            lastClearNonce = rt.clearNonce;
            twoPtMgr.Reset();
            ruler.SetActiveSegmentVisible( false );
            originSet = false;
            view.Update( &ruler, KIGFX::GEOMETRY );
            canvas()->Refresh();
        }

        grid.SetSnap( false );
        grid.SetUseGrid( view.GetGAL()->GetGridSnapping() && !evt->DisableGridSnapping() );
        const VECTOR2I rawPos = evt->HasPosition() ? evt->Position() : controls.GetMousePosition();
        VECTOR2I       cursorPos = rawPos;

        if( !evt->IsActivate() && !evt->IsCancelInteractive() )
        {
            bool                   snapped = false;
            std::string            snapKind;
            std::string            snapLabel;
            LIXTEEN_MEASURE_ANCHOR snapAnc;
            cursorPos = resolveGeometricSnap( rawPos, evt->Modifier( MD_ALT ), evt->DisableGridSnapping(),
                                            snapped, snapKind, snapLabel, snapAnc );
            hoverAnchor = snapAnc;
            controls.ForceCursorPosition( true, cursorPos );

            if( rt.hoverSnapped != snapped || rt.hoverSnapPosIU != cursorPos || rt.hoverSnapLabel != snapLabel )
            {
                rt.hoverSnapped   = snapped;
                rt.hoverSnapPosIU = cursorPos;
                rt.hoverSnapKind  = snapKind;
                rt.hoverSnapLabel = snapLabel;
                ++rt.version;
                view.SetVisible( &ruler, true );
                view.Update( &ruler, KIGFX::GEOMETRY );
            }
        }
        else
        {
            grid.FullReset();
        }

        // Altium-style Shift+C clears all persistent measurements on canvas
        if( evt->IsKeyPressed() && evt->Modifier( MD_SHIFT ) &&
            ( evt->KeyCode() == 'C' || evt->KeyCode() == 'c' ) )
        {
            LixteenCloseMeasureInlineEditor();
            LixteenRequestClearMeasurements();
            lastClearNonce = rt.clearNonce;
            twoPtMgr.Reset();
            cleanup();
            canvas()->Refresh();
            continue;
        }

        // Space cycles display mode (All -> Diagonal D -> Horizontal X -> Vertical Y) keeping muted guide lines!
        if( evt->IsKeyPressed() && evt->KeyCode() == WXK_SPACE
            && !evt->Modifier( MD_CTRL ) && !evt->Modifier( MD_ALT ) )
        {
            LixteenCycleMeasurementDisplayMode( originSet ? 0 : rt.selectedId );
            view.Update( &ruler, KIGFX::GEOMETRY );
            canvas()->Refresh();
            continue;
        }

        // Delete / Backspace deletes the selected measurement annotation
        if( !originSet && evt->IsKeyPressed()
            && ( evt->KeyCode() == WXK_DELETE || evt->KeyCode() == WXK_BACK )
            && rt.selectedId != 0 )
        {
            LixteenCloseMeasureInlineEditor();
            LixteenDeleteMeasurement( rt.selectedId );
            view.Update( &ruler, KIGFX::GEOMETRY );
            canvas()->Refresh();
            continue;
        }

        if( evt->IsCancelInteractive() )
        {
            LixteenCloseMeasureInlineEditor();
            if( originSet )
            {
                cleanup();
            }
            else if( m_isDefaultTool )
            {
                view.SetVisible( &ruler, false );
            }
            else
            {
                frame()->PopTool( aEvent );
                break;
            }
        }
        else if( evt->IsActivate() )
        {
            if( originSet )
                cleanup();

            if( evt->IsMoveTool() )
            {
                // leave ourselves on the stack so we come back after the move
                break;
            }
            else
            {
                frame()->PopTool( aEvent );
                break;
            }
        }
        // Double-click any X / Y / D pill directly inside Measure mode -> inline parametric driving edit!
        else if( !originSet && pcbEditFrame && evt->IsDblClick( BUT_LEFT ) )
        {
            uint64_t    hitId = 0;
            std::string hitAxis;
            if( LixteenHitTestMeasurement( rawPos, 0, hitId, hitAxis, true ) )
            {
                LixteenOpenMeasureInlineEditor( pcbEditFrame, hitId, hitAxis );
                continue;
            }
        }
        // click or drag starts (first check if user clicked a locked pill badge to select or double-click edit)
        else if( !originSet && ( evt->IsDrag( BUT_LEFT ) || evt->IsClick( BUT_LEFT ) ) )
        {
            if( pcbEditFrame && evt->IsClick( BUT_LEFT ) )
            {
                uint64_t    hitId = 0;
                std::string hitAxis;
                if( LixteenHitTestMeasurement( rawPos, 0, hitId, hitAxis, true ) )
                {
                    const auto now = std::chrono::steady_clock::now();
                    const auto ms  = std::chrono::duration_cast<std::chrono::milliseconds>( now - lastPillClickTs ).count();
                    if( lastPillClickId == hitId && lastPillClickAxis == hitAxis && ms < 550 )
                    {
                        lastPillClickId = 0;
                        lastPillClickAxis.clear();
                        LixteenOpenMeasureInlineEditor( pcbEditFrame, hitId, hitAxis );
                    }
                    else
                    {
                        lastPillClickId   = hitId;
                        lastPillClickAxis = hitAxis;
                        lastPillClickTs   = now;
                        LixteenSelectMeasurement( hitId );
                        canvas()->Refresh();
                    }
                    continue;
                }
            }

            twoPtMgr.SetOrigin( cursorPos );
            twoPtMgr.SetEnd( cursorPos );
            activeStartSnapLabel = rt.hoverSnapLabel;
            activeStartAnchor    = hoverAnchor;

            controls.CaptureCursor( true );
            controls.SetAutoPan( true );

            originSet    = true;
            rt.measuring = true;
            rt.hasValue  = true;
            rt.current   = makeRecord( cursorPos, cursorPos, activeStartSnapLabel, rt.hoverSnapLabel,
                                       activeStartAnchor, hoverAnchor );
            ++rt.version;

            ruler.SetActiveSegmentVisible( true );
            view.SetVisible( &ruler, true );
            view.Update( &ruler, KIGFX::GEOMETRY );
        }
        // second click or mouse up after drag ends
        else if( originSet && ( evt->IsClick( BUT_LEFT ) || evt->IsMouseUp( BUT_LEFT ) ) )
        {
            twoPtMgr.SetAngleSnap( evt->Modifier( MD_SHIFT ) ? LEADER_MODE::DEG45
                                                              : LEADER_MODE::DIRECT );
            twoPtMgr.SetEnd( cursorPos );

            const VECTOR2I p1 = twoPtMgr.GetOrigin();
            const VECTOR2I p2 = twoPtMgr.GetEnd();
            LIXTEEN_MEASURE_RECORD rec = makeRecord( p1, p2, activeStartSnapLabel, rt.hoverSnapLabel,
                                                     activeStartAnchor, hoverAnchor );
            rt.hasValue  = true;
            rt.measuring = false;

            if( p1 != p2 )
            {
                rec.id = rt.nextRecordId++;
                if( !rt.snap.keepHistory )
                    rt.history.clear();
                rt.history.push_back( rec );
                if( rt.history.size() > 24 )
                    rt.history.erase( rt.history.begin() );
                rt.selectedId = rec.id;
            }
            rt.current = rec;
            ++rt.version;

            originSet = false;
            ruler.SetActiveSegmentVisible( false );
            controls.SetAutoPan( false );
            controls.CaptureCursor( false );
            view.SetVisible( &ruler, true );
            view.Update( &ruler, KIGFX::GEOMETRY );
            canvas()->Refresh();
        }
        // move or drag when origin set updates rules
        else if( originSet && ( evt->IsMotion() || evt->IsDrag( BUT_LEFT ) ) )
        {
            // The measurement tool always measures in a direct line; holding Shift
            // constrains to 45° increments for convenience.
            twoPtMgr.SetAngleSnap( evt->Modifier( MD_SHIFT ) ? LEADER_MODE::DEG45
                                                              : LEADER_MODE::DIRECT );
            twoPtMgr.SetEnd( cursorPos );

            rt.current   = makeRecord( twoPtMgr.GetOrigin(), twoPtMgr.GetEnd(),
                                       activeStartSnapLabel, rt.hoverSnapLabel,
                                       activeStartAnchor, hoverAnchor );
            rt.hasValue  = true;
            rt.measuring = true;
            ++rt.version;

            ruler.SetActiveSegmentVisible( true );
            view.SetVisible( &ruler, true );
            view.Update( &ruler, KIGFX::GEOMETRY );
        }
        else if( evt->IsAction( &ACTIONS::updateUnits ) )
        {
            if( frame()->GetUserUnits() != units )
            {
                units = frame()->GetUserUnits();
                ruler.SwitchUnits( units );
                view.Update( &ruler, KIGFX::GEOMETRY );
                canvas()->Refresh();
            }

            evt->SetPassEvent();
        }
        else if( evt->IsAction( &ACTIONS::updatePreferences ) )
        {
            invertXAxis = displayOptions().m_DisplayInvertXAxis;
            invertYAxis = displayOptions().m_DisplayInvertYAxis;

            if( IsFootprintFrame() )
            {
                invertXAxis = frame()->GetFootprintEditorSettings()->m_DisplayInvertXAxis;
                invertYAxis = frame()->GetFootprintEditorSettings()->m_DisplayInvertYAxis;
            }

            ruler.UpdateDir( invertXAxis, invertYAxis );

            view.Update( &ruler, KIGFX::GEOMETRY );
            canvas()->Refresh();
            evt->SetPassEvent();
        }
        else if( evt->IsAction( &ACTIONS::copy ) )
        {
            if( rt.hasValue )
            {
                const auto& c = rt.current;
                const wxString text = wxString::Format(
                        "Distance = %.3f mm (%.2f mil)\nDelta X  = %.3f mm (%.2f mil)\nDelta Y  = %.3f mm (%.2f mil)\nAngle    = %.2f deg",
                        c.distMm, c.distMm / 0.0254,
                        c.dxMm, c.dxMm / 0.0254,
                        c.dyMm, c.dyMm / 0.0254,
                        c.angleDeg );

                if( wxTheClipboard->Open() )
                {
                    wxTheClipboard->SetData( new wxTextDataObject( text ) );
                    wxTheClipboard->Close();
                }
            }
        }
        else if( evt->IsClick( BUT_RIGHT ) )
        {
            m_menu->ShowContextMenu();
        }
        else
        {
            evt->SetPassEvent();
        }
    }

    rt.active       = false;
    rt.measuring    = false;
    rt.hoverSnapped = false;
    ++rt.version;

    view.SetVisible( &ruler, false );
    view.Remove( &ruler );

    frame()->GetCanvas()->SetCurrentCursor( KICURSOR::ARROW );
    controls.SetAutoPan( false );
    controls.CaptureCursor( false );
    controls.ForceCursorPosition( false );
    return 0;
}


int PCB_VIEWER_TOOLS::FootprintAutoZoom( const TOOL_EVENT& aEvent )
{
    PCB_VIEWERS_SETTINGS_BASE* cfg = dynamic_cast<PCB_VIEWERS_SETTINGS_BASE*>( frame()->config() );

    // Toggle the setting
    if( cfg )
        cfg->m_FootprintViewerAutoZoomOnSelect = !cfg->m_FootprintViewerAutoZoomOnSelect;

    return 0;
}


void PCB_VIEWER_TOOLS::setTransitions()
{
    // clang-format off
    Go( &PCB_VIEWER_TOOLS::Show3DViewer,      ACTIONS::show3DViewer.MakeEvent() );

    Go( &PCB_VIEWER_TOOLS::NextLineMode,      PCB_ACTIONS::lineModeNext.MakeEvent() );

    // Display modes
    Go( &PCB_VIEWER_TOOLS::ShowPadNumbers,    PCB_ACTIONS::showPadNumbers.MakeEvent() );
    Go( &PCB_VIEWER_TOOLS::PadDisplayMode,    PCB_ACTIONS::padDisplayMode.MakeEvent() );
    Go( &PCB_VIEWER_TOOLS::GraphicOutlines,   PCB_ACTIONS::graphicsOutlines.MakeEvent() );
    Go( &PCB_VIEWER_TOOLS::TextOutlines,      PCB_ACTIONS::textOutlines.MakeEvent() );

    Go( &PCB_VIEWER_TOOLS::FootprintAutoZoom,  PCB_ACTIONS::fpAutoZoom.MakeEvent() );

    Go( &PCB_VIEWER_TOOLS::MeasureTool,       ACTIONS::measureTool.MakeEvent() );
    // clang-format on
}
