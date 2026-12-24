#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/sim/pi_solver.h"
#include "lixteen/sim/rf_fdtd_solver.h"
#include "lixteen/sim/si_solver.h"
#include "lixteen/sim/sim_types.h"
#include "lixteen/sim/thermal_solver.h"

#include <wx/dialog.h>

#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

class SimPlotCanvas;

/**
 * M9.4 Zero-Legacy 3-Theme PCB Multi-Physics Simulation Studio Dialog:
 *  - Tab 0: High-Speed SI (Ngspice TDR, PRBS Eye, NEXT/FEXT, S21/S11, Via Stub & Plane Splits)
 *  - Tab 1: PI Power Integrity (2-32L CSR FVM DCIR Heatmap + Via Currents + Ngspice AC PDN Z(f))
 *  - Tab 2: 3D Layered Thermal FVM (Steady + Transient Warm-up + Tj Table + CalculiX .inp Export)
 *  - Tab 3: Full-Wave RF / Antenna 3D Yee-Grid FDTD (S11/VSWR, Smith Chart, E/H Pattern + openEMS XML)
 */
class LIXTEEN_MULTIPHYSICS_SIM_DIALOG : public wxDialog
{
public:
    LIXTEEN_MULTIPHYSICS_SIM_DIALOG(wxWindow*                   aParent,
                                    LIXTEEN_WORKBENCH_HOST*     aHost,
                                    const sim::SimBoardSnapshot& aSnapshot,
                                    int                         aInitialTab = 0);
    ~LIXTEEN_MULTIPHYSICS_SIM_DIALOG() override = default;

    void ApplyTheme(bool aDark);
    void SelectDomainTab(int aTabIndex);
    bool RunActiveDomainNow();
    bool ApplyActiveOverlayToPcb();
    void ClearPcbOverlay();

    const sim::SiAnalysisResult&      LastSiResult() const { return m_siRes; }
    const sim::PiAnalysisResult&      LastPiResult() const { return m_piRes; }
    const sim::ThermalAnalysisResult& LastThermalResult() const { return m_thRes; }
    const sim::RfAntennaResult&       LastRfResult() const { return m_rfRes; }

private:
    void rebuildParamVisibility();
    void runSi();
    void runPi();
    void runThermal();
    void runRf();
    void exportExternalSolverDeck();
    void updateSummaryReadout();

    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
    sim::SimBoardSnapshot   m_snapshot;
    bool                    m_dark = true;
    int                     m_activeTab = 0;

    // Header widgets
    wxStaticText*        m_titleLbl    = nullptr;
    wxStaticText*        m_subLbl      = nullptr;
    MacStatusBadge*      m_engineBadge = nullptr;
    MacSegmentedControl* m_domainSeg   = nullptr;

    // Parameter cards (one visible at a time)
    MacCardPanel*        m_paramCard   = nullptr;
    wxPanel*             m_siPane      = nullptr;
    wxPanel*             m_piPane      = nullptr;
    wxPanel*             m_thPane      = nullptr;
    wxPanel*             m_rfPane      = nullptr;

    // SI controls
    wxTextCtrl*          m_siNetCtrl   = nullptr;
    wxTextCtrl*          m_siRateCtrl  = nullptr;
    wxTextCtrl*          m_siRiseCtrl  = nullptr;
    wxTextCtrl*          m_siTermCtrl  = nullptr;
    wxTextCtrl*          m_siExtPathCtrl = nullptr;

    // PI controls
    wxTextCtrl*          m_piNetCtrl   = nullptr;
    wxTextCtrl*          m_piVoltCtrl  = nullptr;
    wxTextCtrl*          m_piCurrCtrl  = nullptr;
    wxTextCtrl*          m_piTempCtrl  = nullptr;
    wxTextCtrl*          m_piRipCtrl   = nullptr;

    // Thermal controls
    wxTextCtrl*          m_thAmbCtrl   = nullptr;
    MacSegmentedControl* m_thCoolSeg   = nullptr;
    wxTextCtrl*          m_thDurCtrl   = nullptr;

    // RF controls
    wxTextCtrl*          m_rfNetCtrl   = nullptr;
    MacSegmentedControl* m_rfTopoSeg   = nullptr;
    wxTextCtrl*          m_rfFminCtrl  = nullptr;
    wxTextCtrl*          m_rfFmaxCtrl  = nullptr;
    wxTextCtrl*          m_rfLenCtrl   = nullptr;

    // Main vector visualization card + metrics footer
    MacCardPanel*        m_plotCard    = nullptr;
    SimPlotCanvas*       m_plotCanvas  = nullptr;
    wxStaticText*        m_summaryLbl  = nullptr;

    // Footer action buttons
    MacToolbarButton*    m_runBtn      = nullptr;
    MacToolbarButton*    m_overlayBtn  = nullptr;
    MacToolbarButton*    m_clearOvBtn  = nullptr;
    MacToolbarButton*    m_exportBtn   = nullptr;
    MacToolbarButton*    m_closeBtn    = nullptr;

    // Cached real solver outputs
    sim::SiAnalysisResult      m_siRes;
    sim::PiAnalysisResult      m_piRes;
    sim::ThermalAnalysisResult m_thRes;
    unsigned                   m_thermalRevision = 0;
    int                        m_appliedOverlayDomain = -1;
    sim::RfAntennaResult       m_rfRes;
};

}  // namespace lixteen::wb
