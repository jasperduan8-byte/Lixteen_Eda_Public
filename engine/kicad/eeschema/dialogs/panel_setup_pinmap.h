/*
 * This program source code file is part of KiCad, a free EDA CAD application.
 *
 * Copyright (C) 2007 Jean-Pierre Charras, jp.charras at wanadoo.fr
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

#ifndef _PANEL_SETUP_PINMAP_H_
#define _PANEL_SETUP_PINMAP_H_

#include <sch_pin.h>
#include <erc/erc_settings.h>
#include "panel_setup_pinmap_base.h"

class SCH_EDIT_FRAME;
class SCHEMATIC;
class wxButton;
class wxStaticText;


class PANEL_SETUP_PINMAP : public PANEL_SETUP_PINMAP_BASE
{
public:
    PANEL_SETUP_PINMAP( wxWindow* aWindow, SCH_EDIT_FRAME* aParent );
    ~PANEL_SETUP_PINMAP() override;

    void ImportSettingsFrom( PIN_ERROR aPinMap[][ELECTRICAL_PINTYPES_TOTAL] );
    void ResetPanel() override;

    // Lixteen 3-Theme Studio APIs
    void ApplyThemeColors( bool aDark );
    void ApplyPinMapPreset( int aPresetIdx );
    void SelectCell( int aRow, int aCol );

private:
    class PinMatrixCanvas;
    class PinCircuitDiagramPanel;

    void buildModernPinMapUi();
    void updateSelectionSummary();

    SCH_EDIT_FRAME*         m_parent      = nullptr;
    SCHEMATIC*              m_schematic   = nullptr;
    PinMatrixCanvas*        m_matrixView  = nullptr;
    PinCircuitDiagramPanel* m_diagramView = nullptr;
    wxButton*               m_btnStd      = nullptr;
    wxButton*               m_btnImport   = nullptr;
    wxButton*               m_btnRelaxed  = nullptr;
    wxButton*               m_btnReset    = nullptr;
    wxStaticText*           m_statusLbl   = nullptr;
    int                     m_selRow      = 1; // Output
    int                     m_selCol      = 1; // Output (classic short-circuit demo on open!)
};


#endif // _PANEL_SETUP_PINMAP_H_
