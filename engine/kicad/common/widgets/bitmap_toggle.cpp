/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright The KiCad Developers, see AUTHORS.txt for contributors.
 * @author Jon Evans <jon@craftyjon.com>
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

#include <widgets/bitmap_toggle.h>
#include <widgets/ui_common.h>

#include <wx/dcclient.h>
#include <wx/dcmemory.h>
#include <wx/timer.h>

wxDEFINE_EVENT( TOGGLE_CHANGED, wxCommandEvent );


BITMAP_TOGGLE::BITMAP_TOGGLE( wxWindow *aParent, wxWindowID aId,
                              const wxBitmapBundle& aCheckedBitmap,
                              const wxBitmapBundle& aUncheckedBitmap, bool aChecked ) :
        wxPanel( aParent, aId, wxDefaultPosition, wxDefaultSize, wxNO_BORDER ),
        m_checked( aChecked ),
        m_hovered( false ),
        m_unchecked_bitmap( aUncheckedBitmap ),
        m_checked_bitmap( aCheckedBitmap ),
        m_debounce( 0 )
{
    SetBackgroundStyle( wxBG_STYLE_PAINT );
    const wxSize sz = FromDIP( wxSize( 18, 18 ) );
    SetMinSize( sz );
    SetMaxSize( sz );
    SetInitialSize( sz );

    Bind( wxEVT_PAINT,
          [this]( wxPaintEvent& )
          {
              wxPaintDC    dc( this );
              const wxSize csz = GetClientSize();
              if( csz.x <= 0 || csz.y <= 0 )
                  return;

              wxColour bg = GetBackgroundColour();
              if( GetParent() && GetParent()->GetBackgroundColour().IsOk() )
                  bg = GetParent()->GetBackgroundColour();
              else if( !bg.IsOk() )
                  bg = wxColour( 244, 245, 247 );

              const std::uint32_t bgRgba   = bg.GetRGBA();
              // Use IsThisEnabled() instead of IsEnabled() so opening a modal dialog (e.g. Board Setup /
              // Configure Netclasses) never caches a washed-out disabled pale-blue checkbox bitmap.
              const bool          selfEn   = IsThisEnabled();
              const int           flags    = ( m_checked ? 1 : 0 ) | ( m_hovered ? 2 : 0 ) | ( selfEn ? 4 : 0 );

              if( !m_cachedPaintBmp.IsOk() || m_cachedPaintSz != csz || m_cachedBgRgba != bgRgba
                  || m_cachedPaintFlags != flags )
              {
                  wxBitmap   bmp( csz.x, csz.y, 24 );
                  wxMemoryDC memDc( bmp );
                  memDc.SetBackground( wxBrush( bg ) );
                  memDc.Clear();
                  KIUI::DrawMacCheckboxIcon( memDc, wxRect( 0, 0, csz.x, csz.y ), bg,
                                             m_checked ? 1 : 0, m_hovered, !selfEn );
                  memDc.SelectObject( wxNullBitmap );
                  m_cachedPaintBmp   = std::move( bmp );
                  m_cachedPaintSz    = csz;
                  m_cachedBgRgba     = bgRgba;
                  m_cachedPaintFlags = flags;
              }

              dc.DrawBitmap( m_cachedPaintBmp, 0, 0, false );
          } );

    Bind( wxEVT_ENTER_WINDOW,
          [this]( wxMouseEvent& )
          {
              m_hovered = true;
              Refresh( false );
          } );

    Bind( wxEVT_LEAVE_WINDOW,
          [this]( wxMouseEvent& )
          {
              m_hovered = false;
              Refresh( false );
          } );

    Bind( wxEVT_LEFT_UP,
          [this]( wxMouseEvent& )
          {
              wxLongLong now = wxGetLocalTimeMillis();

              if( now - m_debounce < 120 )
                  return;

              m_debounce = now;
              SetValue( !GetValue() );

              wxCommandEvent command( TOGGLE_CHANGED );
              command.SetInt( m_checked );
              command.SetEventObject( this );
              wxPostEvent( this, command );
          } );
}


wxSize BITMAP_TOGGLE::DoGetBestSize() const
{
    return FromDIP( wxSize( 18, 18 ) );
}


void BITMAP_TOGGLE::SetValue( bool aValue )
{
    if( m_checked == aValue )
        return;

    m_checked = aValue;
    Refresh( false );
}
