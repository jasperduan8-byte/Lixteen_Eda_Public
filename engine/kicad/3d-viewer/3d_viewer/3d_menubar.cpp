/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2016 Mario Luzeiro <mrluzeiro@ua.pt>
 * Copyright (C) 2015 Jean-Pierre Charras, jp.charras at wanadoo.fr
 * Copyright (C) 2013 Wayne Stambaugh <stambaughw@gmail.com>
 * Copyright (C) 2023 CERN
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

#include <bitmaps.h>
#include <tool/conditional_menu.h>
#include <eda_3d_viewer_frame.h>
#include <3d_viewer_id.h>
#include <3d_viewer/tools/eda_3d_actions.h>
#include <tool/tool_manager.h>
#include <tool/common_control.h>
#include <widgets/wx_menubar.h>


void EDA_3D_VIEWER_FRAME::doReCreateMenuBar()
{
    wxLogTrace( m_logTrace, wxT( "EDA_3D_VIEWER_FRAME::CreateMenuBar" ) );

    COMMON_CONTROL* tool    = m_toolManager->GetTool<COMMON_CONTROL>();
    wxMenuBar*      oldMenuBar = GetMenuBar();
    WX_MENUBAR*     menuBar = new WX_MENUBAR();


    //-- File menu -----------------------------------------------------------
    //
    ACTION_MENU* fileMenu = new ACTION_MENU( false, tool );

    fileMenu->Add( EDA_3D_ACTIONS::returnTo2DPcb );
    fileMenu->AppendSeparator();
    fileMenu->Add( EDA_3D_ACTIONS::exportBoardStep );
    fileMenu->Add( EDA_3D_ACTIONS::exportBoardDxf );
    fileMenu->Add( EDA_3D_ACTIONS::exportBoardGlbStl );
    fileMenu->AppendSeparator();
    fileMenu->Add( EDA_3D_ACTIONS::exportImage );
    fileMenu->Add( EDA_3D_ACTIONS::copyToClipboard );

    fileMenu->AppendSeparator();
    fileMenu->AddClose( wxString::FromUTF8( "3D 预览" ) );


    //-- Edit menu -------------------------------------------------------
    // Avoid to translate hotkey modifiers like Ctrl and Shift.
    // The translated modifiers do not always work
    ACTION_MENU* editMenu = new ACTION_MENU( false, tool );

    editMenu->Add( EDA_3D_ACTIONS::copyToClipboard );


    //-- View menu -------------------------------------------------------
    //
    ACTION_MENU* viewMenu = new ACTION_MENU( false, tool );

    viewMenu->Add( EDA_3D_ACTIONS::returnTo2DPcb );
    viewMenu->AppendSeparator();
    viewMenu->Add( ACTIONS::zoomInCenter );
    viewMenu->Add( ACTIONS::zoomOutCenter );
    viewMenu->Add( ACTIONS::zoomFitScreen );
    viewMenu->Add( ACTIONS::zoomRedraw );

    // Grid submenu
    ACTION_MENU* gridSubmenu = new ACTION_MENU( false, tool );
    gridSubmenu->SetTitle( wxString::FromUTF8( "3D 参考网格" ) );
    gridSubmenu->SetIcon( BITMAPS::grid );

    gridSubmenu->Add( EDA_3D_ACTIONS::noGrid,        ACTION_MENU::CHECK );
    gridSubmenu->Add( EDA_3D_ACTIONS::show10mmGrid,  ACTION_MENU::CHECK );
    gridSubmenu->Add( EDA_3D_ACTIONS::show5mmGrid,   ACTION_MENU::CHECK );
    gridSubmenu->Add( EDA_3D_ACTIONS::show2_5mmGrid, ACTION_MENU::CHECK );
    gridSubmenu->Add( EDA_3D_ACTIONS::show1mmGrid,   ACTION_MENU::CHECK );

    viewMenu->AppendSeparator();
    viewMenu->Add( gridSubmenu );

    viewMenu->AppendSeparator();
    viewMenu->Add( EDA_3D_ACTIONS::viewTop );
    viewMenu->Add( EDA_3D_ACTIONS::viewBottom );
    viewMenu->Add( EDA_3D_ACTIONS::viewRight );
    viewMenu->Add( EDA_3D_ACTIONS::viewLeft );
    viewMenu->Add( EDA_3D_ACTIONS::viewFront );
    viewMenu->Add( EDA_3D_ACTIONS::viewBack );

    ACTION_MENU* rotateSubmenu = new ACTION_MENU( false, tool );
    rotateSubmenu->SetTitle( wxString::FromUTF8( "旋转视角" ) );
    rotateSubmenu->SetIcon( BITMAPS::rotate_cw );

    rotateSubmenu->Add( EDA_3D_ACTIONS::rotateXCW );
    rotateSubmenu->Add( EDA_3D_ACTIONS::rotateXCCW );
    rotateSubmenu->AppendSeparator();
    rotateSubmenu->Add( EDA_3D_ACTIONS::rotateYCW );
    rotateSubmenu->Add( EDA_3D_ACTIONS::rotateYCCW );
    rotateSubmenu->AppendSeparator();
    rotateSubmenu->Add( EDA_3D_ACTIONS::rotateZCW );
    rotateSubmenu->Add( EDA_3D_ACTIONS::rotateZCCW );

    ACTION_MENU* moveSubmenu = new ACTION_MENU( false, tool );
    moveSubmenu->SetTitle( wxString::FromUTF8( "平移板卡" ) );
    moveSubmenu->SetIcon( BITMAPS::move );

    moveSubmenu->Add( EDA_3D_ACTIONS::moveLeft );
    moveSubmenu->Add( EDA_3D_ACTIONS::moveRight );
    moveSubmenu->Add( EDA_3D_ACTIONS::moveUp );
    moveSubmenu->Add( EDA_3D_ACTIONS::moveDown );

    viewMenu->AppendSeparator();
    viewMenu->Add( rotateSubmenu );
    viewMenu->Add( EDA_3D_ACTIONS::flipView );
    viewMenu->Add( moveSubmenu );

    viewMenu->AppendSeparator();
    viewMenu->Add( EDA_3D_ACTIONS::showLayersManager, ACTION_MENU::CHECK );


    //-- Preferences menu -----------------------------------------------
    //
    ACTION_MENU* prefsMenu = new ACTION_MENU( false, tool );

    prefsMenu->Add( EDA_3D_ACTIONS::toggleRaytacing, ACTION_MENU::CHECK );

    prefsMenu->Add( ACTIONS::openPreferences, false, wxString::FromUTF8( "3D 渲染与外观设置..." ) );

    prefsMenu->Add( wxString::FromUTF8( "恢复默认 3D 视图与材质" ), ID_MENU3D_RESET_DEFAULTS, BITMAPS::tools );

    prefsMenu->AppendSeparator();
    AddMenuLanguageList( prefsMenu, tool );

    //-- Help menu (clean Lixteen macOS Sequoia menu without legacy upstream clutter) --
    ACTION_MENU* helpMenu = new ACTION_MENU( false, tool );
    helpMenu->Add( ACTIONS::listHotKeys );
    helpMenu->AppendSeparator();
    helpMenu->Add( ACTIONS::about );

    //-- Menubar -------------------------------------------------------------
    //
    menuBar->Append( fileMenu,  wxString::FromUTF8( "文件" ) );
    menuBar->Append( editMenu,  wxString::FromUTF8( "编辑" ) );
    menuBar->Append( viewMenu,  wxString::FromUTF8( "视图" ) );
    menuBar->Append( prefsMenu, wxString::FromUTF8( "设置" ) );
    menuBar->Append( helpMenu,  wxString::FromUTF8( "帮助" ) );

    SetMenuBar( menuBar );
    delete oldMenuBar;
}
