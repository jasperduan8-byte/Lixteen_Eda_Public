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


#ifndef PANEL_SETUP_CONSTRAINTS_H
#define PANEL_SETUP_CONSTRAINTS_H

#include <functional>

#include <widgets/unit_binder.h>
#include <panel_setup_constraints_base.h>

class BOARD;
class BOARD_DESIGN_SETTINGS;
class PAGED_DIALOG;
class PCB_EDIT_FRAME;
class wxButton;
class wxCheckBox;
class wxChoice;
class wxCommandEvent;
class wxGrid;
class wxGridEvent;
class wxPanel;
class wxRadioButton;
class wxTextCtrl;


class PANEL_SETUP_CONSTRAINTS : public PANEL_SETUP_CONSTRAINTS_BASE
{
public:
    PANEL_SETUP_CONSTRAINTS( wxWindow* aParentWindow, PCB_EDIT_FRAME* aFrame );
    ~PANEL_SETUP_CONSTRAINTS() override;

    void ImportSettingsFrom( BOARD* aBoard );

    void ApplyThemeColors( bool aDark );
    void UpdateDualUnitHints();
    void SetOnConstraintsChangedCallback( std::function<void()> aCallback )
    {
        m_onConstraintsChanged = std::move( aCallback );
    }
    void ReadLiveConstraints( BOARD_DESIGN_SETTINGS& aSettings ) const;
    bool GetLiveSummaryConstraintsMm( double& aClearMm, double& aTrackMm,
                                      double& aViaDiaMm, double& aViaDrillMm ) const;

private:
    bool TransferDataToWindow() override;
    bool TransferDataFromWindow() override;
    void onUnitsChanged( wxCommandEvent& aEvent );
    void buildAdClearanceMatrixCard();
    void buildPolygonConnectCard();
    void buildSanityBanner();
    void buildImpedanceDrcCard();
    void loadAdManagedRulesFromDru();
    bool saveAdManagedRulesToDru();
    std::string buildAdManagedBlock();
    std::string m_initialAdBlock;
    void syncSharedMatrixValues();
    void refreshClearanceMatrixDisplay();
    void refreshPolygonControlsDisplay();
    void applyPolygonConnectToExistingZones();
    void updateClearanceDiagram();
    void updatePolygonDiagram();
    void syncTolerancePresetFromText();
    void applyCleanUnitFormatting();
    void refreshVectorIcons( bool aDark );
    void updateConstraintSanityBar();
    wxString formatMmInCurrentUnit( double aMm ) const;
    bool     parseCurrentUnitToMm( const wxString& aText, double& aOutMm ) const;
    void     onMatrixCellChanged( wxGridEvent& aEvent );

public:
    UNIT_BINDER             m_minClearance;
    UNIT_BINDER             m_minConn;
    UNIT_BINDER             m_trackMinWidth;
    UNIT_BINDER             m_viaMinAnnulus;
    UNIT_BINDER             m_viaMinSize;
    UNIT_BINDER             m_throughHoleMin;
    UNIT_BINDER             m_uviaMinSize;
    UNIT_BINDER             m_uviaMinDrill;
    UNIT_BINDER             m_holeToHoleMin;
    UNIT_BINDER             m_holeClearance;
    UNIT_BINDER             m_edgeClearance;
    UNIT_BINDER             m_silkClearance;
    UNIT_BINDER             m_minGrooveWidth;
    UNIT_BINDER             m_minTextHeight;
    UNIT_BINDER             m_minTextThickness;
    UNIT_BINDER             m_maxError;

private:
    static constexpr int kMatrixCount = 7;

    PCB_EDIT_FRAME*         m_Frame;
    BOARD_DESIGN_SETTINGS*  m_BrdSettings;

    // Card 1: AD-style Clearance Matrix
    wxPanel*                m_cardAdClearance    = nullptr;
    wxPanel*                m_clearanceDiagram   = nullptr;
    wxRadioButton*          m_rbClearanceSimple  = nullptr;
    wxRadioButton*          m_rbClearanceAdv     = nullptr;
    wxCheckBox*             m_cbIgnoreSameFpPads = nullptr;
    wxTextCtrl*             m_matrixUniformInput = nullptr;
    wxStaticText*           m_matrixUnitLbl      = nullptr;
    wxGrid*                 m_clearanceGrid      = nullptr;
    bool                    m_matrixAdvancedMode = false;
    bool                    m_syncingMatrixUi    = false;
    double                  m_matrixMm[kMatrixCount][kMatrixCount]{};

    // Card 2: AD-style Polygon Connect (Thermal / Direct / None)
    wxPanel*                m_cardPolygonConnect = nullptr;
    wxPanel*                m_polygonDiagram     = nullptr;
    wxChoice*               m_polySmdChoice      = nullptr;
    wxChoice*               m_polyThChoice       = nullptr;
    wxChoice*               m_polyViaChoice      = nullptr;
    wxTextCtrl*             m_polySpokeWidthCtrl = nullptr;
    wxTextCtrl*             m_polyThermalGapCtrl = nullptr;
    wxStaticText*           m_polyUnitLbl1       = nullptr;
    wxStaticText*           m_polyUnitLbl2       = nullptr;
    wxStaticText*           m_polyStatusLbl      = nullptr;
    double                  m_polySpokeMm        = 0.254;
    double                  m_polyGapMm          = 0.254;
    int                     m_polyDiagramMode    = 0; // 0=Thermal, 1=Direct, 2=None

    wxPanel*                m_sanityBanner       = nullptr;
    wxStaticText*           m_sanityText         = nullptr;
    bool                    m_sanityHasWarning   = false;
    wxPanel*                m_cardImpedanceDrc   = nullptr;
    wxCheckBox*             m_impDrcEnableCb     = nullptr;
    wxCheckBox*             m_impAutoSyncCb      = nullptr;
    wxChoice*               m_impTolPresetChoice = nullptr;
    wxTextCtrl*             m_impTolPctCtrl      = nullptr;
    wxChoice*               m_impSevChoice       = nullptr;
    bool                    m_syncingTolUi       = false;
    std::function<void()>   m_onConstraintsChanged;
};

#endif //PANEL_SETUP_CONSTRAINTS_H
