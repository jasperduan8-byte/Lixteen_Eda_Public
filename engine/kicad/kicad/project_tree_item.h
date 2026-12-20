/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2010-2014 Jean-Pierre Charras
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

#ifndef PROJECT_TREE_ITEM_H
#define PROJECT_TREE_ITEM_H


#include <wx/treebase.h>

#include "tree_file_type.h"

class PROJECT_TREE_PANE;
class wxTreeCtrl;

/**
 * AD-style logical partition categories for top-level items in the project tree.
 */
enum class PROJECT_TREE_CATEGORY : int
{
    NONE      = 0,
    SCHEMATIC = 1,
    PCB       = 2,
    LIBRARY   = 3,
    OUTPUTS   = 4
};


/**
 * Handle one item (a file or a directory name) for the tree file.
 */
class PROJECT_TREE_ITEM : public wxTreeItemData
{
public:

    PROJECT_TREE_ITEM( TREE_FILE_TYPE type, const wxString& data, wxTreeCtrl* parent );

    PROJECT_TREE_ITEM() :
            m_type( TREE_FILE_TYPE::UNKNOWN ),
            m_isRootFile( false ),
            m_isPopulated( false ),
            m_parent( nullptr ),
            m_state( 0 ),
            m_virtualCategory( PROJECT_TREE_CATEGORY::NONE ),
            m_isWorkspaceRoot( false ),
            m_isProjectGroupRoot( false ),
            m_projectSortOrder( -1 )
    { }

    PROJECT_TREE_ITEM( const PROJECT_TREE_ITEM& src ) :
            m_type( src.m_type ),
            m_file_name( src.m_file_name ),
            m_owningProjectFile( src.m_owningProjectFile ),
            m_isRootFile( src.m_isRootFile ),
            m_isPopulated( false ),
            m_parent( src.m_parent ),
            m_state( src.m_state ),
            m_virtualCategory( src.m_virtualCategory ),
            m_isWorkspaceRoot( src.m_isWorkspaceRoot ),
            m_isProjectGroupRoot( src.m_isProjectGroupRoot ),
            m_projectSortOrder( src.m_projectSortOrder )
    {
        SetState( src.m_state );
    }

    TREE_FILE_TYPE GetType() const              { return m_type; }
    void SetType( TREE_FILE_TYPE aType )        { m_type = aType; }

    const wxString& GetFileName() const         { return m_file_name; }
    void SetFileName( const wxString& name )    { m_file_name = name; }

    bool IsRootFile() const                     { return m_isRootFile; }
    void SetRootFile( bool aValue )             { m_isRootFile = aValue; }

    bool IsPopulated() const                    { return m_isPopulated; }
    void SetPopulated( bool aValue )            { m_isPopulated = aValue; }

    bool IsVirtualCategory() const              { return m_virtualCategory != PROJECT_TREE_CATEGORY::NONE; }
    PROJECT_TREE_CATEGORY GetVirtualCategory() const { return m_virtualCategory; }
    void SetVirtualCategory( PROJECT_TREE_CATEGORY aCat ) { m_virtualCategory = aCat; }

    const wxString& GetOwningProjectFile() const { return m_owningProjectFile; }
    void SetOwningProjectFile( const wxString& aPath ) { m_owningProjectFile = aPath; }

    bool IsWorkspaceRoot() const                { return m_isWorkspaceRoot; }
    void SetWorkspaceRoot( bool aVal )          { m_isWorkspaceRoot = aVal; }

    bool IsProjectGroupRoot() const             { return m_isProjectGroupRoot; }
    void SetProjectGroupRoot( bool aVal )       { m_isProjectGroupRoot = aVal; }

    int  GetProjectSortOrder() const            { return m_projectSortOrder; }
    void SetProjectSortOrder( int aOrder )      { m_projectSortOrder = aOrder; }

    /**
     * @return the path of an item.
     * if this item is a directory, returns the stored filename
     * if this is a file, returns its path
     */
    const wxString GetDir() const;

    bool Rename( const wxString& name, bool check = true );
    void Delete();
    void Print();
    void Activate( PROJECT_TREE_PANE* aTreePrjFrame );
    void SetState( int state );

    /**
     * Determine if a file can be deleted via the project tree pane.
     *
     * @note Any of the files that could potentially break a project are flagged as cannot delete
     *       or rename.
     *
     * @return false if the file managed by this item cannot be deleted or true if it can.
     */
    bool CanDelete() const;
    bool CanRename() const { return CanDelete(); }

private:
    TREE_FILE_TYPE        m_type;             // = TREE_PROJECT, TREE_DIRECTORY ...
    wxString              m_file_name;        // Filename for a file, or directory name
    wxString              m_owningProjectFile;
    bool                  m_isRootFile;       // True if m_Filename is a root schematic (same name as project)
    bool                  m_isPopulated;      // True if the name is a directory, and its content was read
    wxTreeCtrl*           m_parent;
    int                   m_state;
    PROJECT_TREE_CATEGORY m_virtualCategory;  // Non-NONE for synthetic AD partition nodes
    bool                  m_isWorkspaceRoot = false;
    bool                  m_isProjectGroupRoot = false;
    int                   m_projectSortOrder = -1;
};

#endif  // PROJECT_TREE_ITEM_H
