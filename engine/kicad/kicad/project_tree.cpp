/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2004-2012 Jean-Pierre Charras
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

#include <bitmaps.h>
#include <git/kicad_git_common.h>
#include <wx/settings.h>
#include <wx/dcmemory.h>
#include <wx/filename.h>

#include "project_tree_item.h"
#include "project_tree_pane.h"
#include "project_tree.h"
#include "kicad_id.h"
#include "pgm_kicad.h"
#include <settings/common_settings.h>
#include <lixteen_theme_bridge.h>

#include "kicad_wb/lixteen_mac_widgets.h"

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <commctrl.h>
#include <uxtheme.h>
#ifdef _MSC_VER
#pragma comment(lib, "uxtheme.lib")
#endif
#endif


IMPLEMENT_ABSTRACT_CLASS( PROJECT_TREE, wxTreeCtrl )


PROJECT_TREE::PROJECT_TREE( PROJECT_TREE_PANE* parent ) :
        wxTreeCtrl( parent, ID_PROJECT_TREE, wxDefaultPosition, wxDefaultSize,
                    wxTR_NO_LINES | wxTR_LINES_AT_ROOT | wxTR_FULL_ROW_HIGHLIGHT | wxTR_HAS_BUTTONS
                        | wxTR_TWIST_BUTTONS | wxTR_MULTIPLE | wxNO_BORDER,
                    wxDefaultValidator, wxT( "EDATreeCtrl" ) ),
        m_statusImageList( nullptr )
{
    m_projectTreePane = parent;
    m_gitCommon = std::make_shared<KIGIT_COMMON>( nullptr );

    // Make sure the GUI font scales properly on GTK
    SetFont( KIUI::GetControlFont( this ) );

    const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
    SetBackgroundColour( pal.chromeBg );
    SetForegroundColour( pal.textPrimary );

    LoadIcons();

    auto keepHorz = [this]( wxTreeEvent& aEvt )
    {
        RestorePinnedHorzScroll();
        aEvt.Skip();
    };
    Bind( wxEVT_TREE_SEL_CHANGED, keepHorz );
    Bind( wxEVT_TREE_ITEM_ACTIVATED, keepHorz );
    Bind( wxEVT_TREE_ITEM_EXPANDED, keepHorz );
    Bind( wxEVT_TREE_ITEM_COLLAPSED, keepHorz );
    Bind( wxEVT_DPI_CHANGED,
          [this]( wxDPIChangedEvent& aEvt )
          {
              aEvt.Skip();
              LoadIcons();
              Refresh( false );
          } );
}


PROJECT_TREE::~PROJECT_TREE()
{
    // We pass ownership of these to wxWidgets in SetImageList() and SetStateImageList()
    //delete m_statusImageList;
}


void PROJECT_TREE::LoadIcons()
{
    const int                c_fileDefSize = std::max( 16, FromDIP( 18 ) );
    const int                c_gitDefSize  = std::max( 14, FromDIP( 16 ) );
    const LIXTEEN_THEME_MODE activeMode    = LixteenGetActiveThemeMode();
    static int                      s_cachedSize = 0;
    static wxVector<wxBitmapBundle> s_modeImgs[3];
    const int                       modeIdx = std::clamp( static_cast<int>( activeMode ), 0, 2 );

    if( s_cachedSize != c_fileDefSize )
    {
        s_cachedSize = c_fileDefSize;
        for( auto& v : s_modeImgs )
            v.clear();
    }
    if( s_modeImgs[modeIdx].empty() )
    {
        s_modeImgs[modeIdx] = lixteen::wb::CreateMacProjectTreeImages(
                c_fileDefSize, activeMode == LIXTEEN_THEME_MODE::DARK );
    }

    SetImages( s_modeImgs[modeIdx] );

#ifdef __WXMSW__
    if( HWND hwnd = static_cast<HWND>( GetHWND() ) )
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        ::SetWindowTheme( hwnd, pal.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr );
        TreeView_SetBkColor( hwnd, RGB( pal.chromeBg.Red(), pal.chromeBg.Green(), pal.chromeBg.Blue() ) );
        TreeView_SetTextColor( hwnd, RGB( pal.textPrimary.Red(), pal.textPrimary.Green(), pal.textPrimary.Blue() ) );
        TreeView_SetExtendedStyle( hwnd, TVS_EX_DOUBLEBUFFER,
                                   TVS_EX_DOUBLEBUFFER | TVS_EX_FADEINOUTEXPANDOS );
        ::SendMessageW( hwnd, TVM_SETITEMHEIGHT, FromDIP( 26 ), 0 );
    }
#endif

    if( !m_stateIconsLoaded )
    {
        m_stateIconsLoaded = true;
        // KiCad for macOS currently has backported SetStateImages for this control
        // that is otherwise available since wxWidgets 3.3 on other platforms.
#if wxCHECK_VERSION( 3, 3, 0 ) || defined( __WXMAC__ )
        wxVector<wxBitmapBundle> stateImages;
        stateImages.push_back( wxBitmapBundle( wxBitmap( c_gitDefSize, c_gitDefSize ) ) );      // GIT_STATUS_UNTRACKED
        stateImages.push_back( KiBitmapBundleDef( BITMAPS::git_good_check, c_gitDefSize ) );    // GIT_STATUS_CURRENT
        stateImages.push_back( KiBitmapBundleDef( BITMAPS::git_modified, c_gitDefSize ) );      // GIT_STATUS_MODIFIED
        stateImages.push_back( KiBitmapBundleDef( BITMAPS::git_add, c_gitDefSize ) );           // GIT_STATUS_ADDED
        stateImages.push_back( KiBitmapBundleDef( BITMAPS::git_delete, c_gitDefSize ) );        // GIT_STATUS_DELETED
        stateImages.push_back( KiBitmapBundleDef( BITMAPS::git_out_of_date, c_gitDefSize ) );   // GIT_STATUS_BEHIND
        stateImages.push_back( KiBitmapBundleDef( BITMAPS::git_changed_ahead, c_gitDefSize ) ); // GIT_STATUS_AHEAD
        stateImages.push_back( KiBitmapBundleDef( BITMAPS::git_conflict, c_gitDefSize ) );      // GIT_STATUS_CONFLICTED
        stateImages.push_back( wxBitmapBundle( wxBitmap( c_gitDefSize, c_gitDefSize ) ) );      // GIT_STATUS_IGNORED

        SetStateImages( stateImages );
#else
        // Make an image list containing small icons
        wxBitmap blank_bitmap( c_gitDefSize, c_gitDefSize );

        delete m_statusImageList;
        m_statusImageList = new wxImageList( c_gitDefSize, c_gitDefSize, true,
                                             static_cast<int>( KIGIT_COMMON::GIT_STATUS::GIT_STATUS_LAST ) );

        m_statusImageList->Add( blank_bitmap );                                         // GIT_STATUS_UNTRACKED
        m_statusImageList->Add( KiBitmap( BITMAPS::git_good_check, c_gitDefSize ) );    // GIT_STATUS_CURRENT
        m_statusImageList->Add( KiBitmap( BITMAPS::git_modified, c_gitDefSize ) );      // GIT_STATUS_MODIFIED
        m_statusImageList->Add( KiBitmap( BITMAPS::git_add, c_gitDefSize ) );           // GIT_STATUS_ADDED
        m_statusImageList->Add( KiBitmap( BITMAPS::git_delete, c_gitDefSize ) );        // GIT_STATUS_DELETED
        m_statusImageList->Add( KiBitmap( BITMAPS::git_out_of_date, c_gitDefSize ) );   // GIT_STATUS_BEHIND
        m_statusImageList->Add( KiBitmap( BITMAPS::git_changed_ahead, c_gitDefSize ) ); // GIT_STATUS_AHEAD
        m_statusImageList->Add( KiBitmap( BITMAPS::git_conflict, c_gitDefSize ) );      // GIT_STATUS_CONFLICTED
        m_statusImageList->Add( blank_bitmap );                                         // GIT_STATUS_IGNORED

        SetStateImageList( m_statusImageList );
#endif
    }

}


void PROJECT_TREE::GetItemsRecursively( const wxTreeItemId& aParentId, std::vector<wxTreeItemId>& aItems )
{
    wxTreeItemIdValue cookie;
    wxTreeItemId      child = GetFirstChild( aParentId, cookie );

    while( child.IsOk() )
    {
        aItems.push_back( child );
        GetItemsRecursively( child, aItems );
        child = GetNextChild( aParentId, cookie );
    }
}


static int NaturalCompareWx( const wxString& aLeft, const wxString& aRight )
{
    size_t       i  = 0;
    size_t       j  = 0;
    const size_t n1 = aLeft.length();
    const size_t n2 = aRight.length();

    while( i < n1 && j < n2 )
    {
        const wxUniChar c1 = aLeft[i];
        const wxUniChar c2 = aRight[j];
        const bool      d1 = ( c1 >= wxS( '0' ) && c1 <= wxS( '9' ) );
        const bool      d2 = ( c2 >= wxS( '0' ) && c2 <= wxS( '9' ) );

        if( d1 && d2 )
        {
            const size_t start1 = i;
            const size_t start2 = j;

            while( i < n1 && aLeft[i] >= wxS( '0' ) && aLeft[i] <= wxS( '9' ) )
                ++i;
            while( j < n2 && aRight[j] >= wxS( '0' ) && aRight[j] <= wxS( '9' ) )
                ++j;

            size_t nz1 = start1;
            while( nz1 < i && aLeft[nz1] == wxS( '0' ) )
                ++nz1;

            size_t nz2 = start2;
            while( nz2 < j && aRight[nz2] == wxS( '0' ) )
                ++nz2;

            const size_t sigLen1 = i - nz1;
            const size_t sigLen2 = j - nz2;

            if( sigLen1 != sigLen2 )
                return ( sigLen1 < sigLen2 ) ? -1 : 1;

            for( size_t k = 0; k < sigLen1; ++k )
            {
                if( aLeft[nz1 + k] != aRight[nz2 + k] )
                    return ( aLeft[nz1 + k] < aRight[nz2 + k] ) ? -1 : 1;
            }

            const size_t totalLen1 = i - start1;
            const size_t totalLen2 = j - start2;
            if( totalLen1 != totalLen2 )
                return ( totalLen1 < totalLen2 ) ? -1 : 1;

            continue;
        }

        const wxUniChar l1 = wxTolower( c1 );
        const wxUniChar l2 = wxTolower( c2 );

        if( l1 != l2 )
            return ( l1 < l2 ) ? -1 : 1;

        ++i;
        ++j;
    }

    if( i == n1 && j == n2 )
        return 0;

    return ( i == n1 ) ? -1 : 1;
}


int PROJECT_TREE::OnCompareItems( const wxTreeItemId& item1, const wxTreeItemId& item2 )
{
    PROJECT_TREE_ITEM* myitem1 = (PROJECT_TREE_ITEM*) GetItemData( item1 );
    PROJECT_TREE_ITEM* myitem2 = (PROJECT_TREE_ITEM*) GetItemData( item2 );

    if( !myitem1 || !myitem2 )
        return 0;

    if( myitem1->IsProjectGroupRoot() && myitem2->IsProjectGroupRoot() )
    {
        const int o1 = myitem1->GetProjectSortOrder();
        const int o2 = myitem2->GetProjectSortOrder();
        if( o1 != o2 )
            return ( o1 < o2 ) ? -1 : 1;
    }

    const bool cat1 = myitem1->IsVirtualCategory();
    const bool cat2 = myitem2->IsVirtualCategory();

    if( cat1 || cat2 )
    {
        if( cat1 && cat2 )
        {
            const int c1 = static_cast<int>( myitem1->GetVirtualCategory() );
            const int c2 = static_cast<int>( myitem2->GetVirtualCategory() );
            return ( c1 < c2 ) ? -1 : ( c1 > c2 ? 1 : 0 );
        }
        return cat1 ? -1 : 1;
    }

    if( myitem1->GetType() == TREE_FILE_TYPE::DIRECTORY
            && myitem2->GetType() != TREE_FILE_TYPE::DIRECTORY )
        return -1;

    if( myitem2->GetType() == TREE_FILE_TYPE::DIRECTORY
            && myitem1->GetType() != TREE_FILE_TYPE::DIRECTORY )
        return 1;

    const wxString name1 = wxFileNameFromPath( myitem1->GetFileName() );
    const wxString name2 = wxFileNameFromPath( myitem2->GetFileName() );

    return NaturalCompareWx( name1, name2 );
}


int PROJECT_TREE::GetActualHorzScrollPos() const
{
#ifdef __WXMSW__
    if( HWND hwnd = static_cast<HWND>( GetHWND() ) )
    {
        SCROLLINFO si{};
        si.cbSize = sizeof( si );
        si.fMask  = SIF_POS;
        if( ::GetScrollInfo( hwnd, SB_HORZ, &si ) )
        {
            return si.nPos;
        }
    }
#endif
    return 0;
}


void PROJECT_TREE::ResetPinnedHorzScroll()
{
    m_pinnedHorzPos = 0;
    RestorePinnedHorzScroll();
}


void PROJECT_TREE::RestorePinnedHorzScroll()
{
#ifdef __WXMSW__
    if( m_restoringHorzScroll )
    {
        return;
    }

    HWND hwnd = static_cast<HWND>( GetHWND() );
    if( !hwnd )
    {
        return;
    }

    SCROLLINFO si{};
    si.cbSize = sizeof( si );
    si.fMask  = SIF_RANGE | SIF_PAGE | SIF_POS;
    if( !::GetScrollInfo( hwnd, SB_HORZ, &si ) )
    {
        return;
    }

    const int maxPos = std::max( 0, si.nMax - std::max( 0, static_cast<int>( si.nPage ) - 1 ) );
    const int target = std::clamp( m_pinnedHorzPos, 0, maxPos );
    m_pinnedHorzPos  = target;

    if( si.nPos == target )
    {
        return;
    }

    m_restoringHorzScroll = true;

    if( target <= 0 )
    {
        ::SendMessageW( hwnd, WM_HSCROLL, MAKEWPARAM( SB_LEFT, 0 ), 0 );
    }
    else
    {
        ::SendMessageW( hwnd, WM_HSCROLL, MAKEWPARAM( SB_THUMBPOSITION, static_cast<WORD>( target ) ), 0 );

        if( GetActualHorzScrollPos() != target )
        {
            ::SendMessageW( hwnd, WM_HSCROLL, MAKEWPARAM( SB_LEFT, 0 ), 0 );
            for( int step = 0; step < 128 && GetActualHorzScrollPos() < target; ++step )
            {
                const int prev = GetActualHorzScrollPos();
                ::SendMessageW( hwnd, WM_HSCROLL, MAKEWPARAM( SB_LINERIGHT, 0 ), 0 );
                if( GetActualHorzScrollPos() == prev )
                {
                    break;
                }
            }
        }
    }

    ::SendMessageW( hwnd, WM_HSCROLL, MAKEWPARAM( SB_ENDSCROLL, 0 ), 0 );
    m_restoringHorzScroll = false;
#endif
}


#ifdef __WXMSW__
WXLPARAM PROJECT_TREE::MSWWindowProc( WXUINT nMsg, WXWPARAM wParam, WXLPARAM lParam )
{
    if( nMsg == WM_HSCROLL )
    {
        const WORD code = LOWORD( wParam );
        const bool userHScroll =
            ( code == SB_LINELEFT || code == SB_LINERIGHT || code == SB_PAGELEFT
              || code == SB_PAGERIGHT || code == SB_THUMBPOSITION || code == SB_THUMBTRACK
              || code == SB_LEFT || code == SB_RIGHT );
        const bool prevUser = m_inUserHorzScroll;
        if( !m_restoringHorzScroll && userHScroll )
            m_inUserHorzScroll = true;
        const WXLPARAM lr = wxTreeCtrl::MSWWindowProc( nMsg, wParam, lParam );
        m_inUserHorzScroll = prevUser;
        if( !m_restoringHorzScroll && userHScroll )
        {
            m_pinnedHorzPos = std::max( 0, GetActualHorzScrollPos() );
        }
        return lr;
    }

    if( nMsg == WM_MOUSEHWHEEL || ( nMsg == WM_MOUSEWHEEL && ::GetKeyState( VK_SHIFT ) < 0 ) )
    {
        const bool prevUser = m_inUserHorzScroll;
        if( !m_restoringHorzScroll )
            m_inUserHorzScroll = true;
        const WXLPARAM lr = wxTreeCtrl::MSWWindowProc( nMsg, wParam, lParam );
        m_inUserHorzScroll = prevUser;
        if( !m_restoringHorzScroll )
        {
            m_pinnedHorzPos = std::max( 0, GetActualHorzScrollPos() );
        }
        return lr;
    }

    if( nMsg == WM_SIZE || nMsg == WM_WINDOWPOSCHANGED )
    {
        const WXLPARAM lr = wxTreeCtrl::MSWWindowProc( nMsg, wParam, lParam );
        if( HWND hwnd = static_cast<HWND>( GetHWND() ) )
        {
            SCROLLINFO si{};
            si.cbSize = sizeof( si );
            si.fMask  = SIF_RANGE | SIF_PAGE;
            if( ::GetScrollInfo( hwnd, SB_HORZ, &si ) )
            {
                const int maxPos = std::max( 0, si.nMax - std::max( 0, static_cast<int>( si.nPage ) - 1 ) );
                m_pinnedHorzPos  = std::clamp( m_pinnedHorzPos, 0, maxPos );
            }
            else
            {
                m_pinnedHorzPos = 0;
            }
        }
        RestorePinnedHorzScroll();
        return lr;
    }

    if( nMsg == WM_PAINT )
    {
        if( !m_restoringHorzScroll && !m_inUserHorzScroll && GetActualHorzScrollPos() != m_pinnedHorzPos )
        {
            RestorePinnedHorzScroll();
        }
        return wxTreeCtrl::MSWWindowProc( nMsg, wParam, lParam );
    }

    if( nMsg == WM_LBUTTONDOWN || nMsg == WM_LBUTTONUP || nMsg == WM_LBUTTONDBLCLK
        || nMsg == WM_RBUTTONDOWN || nMsg == WM_KEYDOWN || nMsg == WM_SETFOCUS
        || nMsg == WM_SHOWWINDOW || nMsg == TVM_SELECTITEM || nMsg == TVM_ENSUREVISIBLE
        || nMsg == TVM_EXPAND || nMsg == TVM_SETITEMW || nMsg == TVM_SETITEMA )
    {
        const WXLPARAM lr = wxTreeCtrl::MSWWindowProc( nMsg, wParam, lParam );
        RestorePinnedHorzScroll();
        if( !m_restoringHorzScroll && GetActualHorzScrollPos() != m_pinnedHorzPos )
        {
            CallAfter( [this]() { RestorePinnedHorzScroll(); } );
        }
        return lr;
    }

    return wxTreeCtrl::MSWWindowProc( nMsg, wParam, lParam );
}
#endif
