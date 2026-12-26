#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/calc/engineering_calculator.h"

#include <wx/dialog.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxStaticText;
class wxTextCtrl;

namespace lixteen::wb
{

class CalcNavPanel;
class CalcVisualCanvas;

/**
 * Lixteen Engineering Calculator Studio (Zero-Legacy, 3-Theme Unified):
 *  - 5 categories, 14 engineering calculators with crisp vector schematic/stackup diagrams
 *  - True bidirectional forward & reverse parameter inference
 *  - Live step-response / Bode / Pi-bandpass S21 curves
 *  - Automatic IEC 60063 E96/E24/E12 standard component recommendations
 */
class LIXTEEN_CALCULATOR_DIALOG : public wxDialog
{
public:
    LIXTEEN_CALCULATOR_DIALOG(wxWindow*               aParent,
                              LIXTEEN_WORKBENCH_HOST* aHost,
                              const std::string&      aInitialToolId = "rc_delay");
    ~LIXTEEN_CALCULATOR_DIALOG() override = default;

    void ApplyTheme(bool aDark);
    void ApplyThemeMode(LIXTEEN_THEME_MODE aMode);
    void SelectToolById(const std::string& aToolId);
    void SelectSolveMode(int aModeIdx);
    void SelectVariant(int aVariantIdx);
    std::string ActiveToolId() const;
    std::string LastSummaryText() const { return m_lastSummaryPlain; }

private:
    static constexpr int kMaxParams = 6;
    static constexpr int kMaxPresets = 5;

    enum class UnitKind : int
    {
        None = 0,
        Resistance,   // Ohm, kOhm, MOhm
        Capacitance,  // pF, nF, uF
        Inductance,   // nH, uH, mH
        Frequency,    // Hz, kHz, MHz, GHz
        Time,         // ns, us, ms, s
        Length,       // mm, mil
    };

    struct ParamFieldDef
    {
        std::string symbol;
        std::string label;
        UnitKind    unit_kind  = UnitKind::None;
        std::string fixed_unit;  // used when unit_kind == None (e.g. "V", "A", "%", "°C", "oz", "dBm")
        int         default_unit_idx = 0;
        double      default_display_val = 0.0;
        bool        is_target = false;  // true when currently reverse-solved output
    };

    struct PresetDef
    {
        std::string label;
        std::function<void()> apply;
    };

    struct FieldRowWidgets
    {
        wxPanel*          rowPanel  = nullptr;
        wxStaticText*     symLbl    = nullptr;
        wxStaticText*     nameLbl   = nullptr;
        wxTextCtrl*       editCtrl  = nullptr;
        MacToolbarButton* unitBtn   = nullptr;
        UnitKind          unitKind  = UnitKind::None;
        int               unitIdx   = 0;
        std::string       fixedUnit;
        std::string       parameter;
        // A rounded output must not become the input when changing units or solve direction.
        std::optional<double> baseValue;
        bool              unitSelected = false;
        bool              isTarget  = false;
    };

    void rebuildToolUi(bool aResetDefaults);
    void configureRow(int aIdx, const ParamFieldDef& aDef, bool aResetValue);
    void hideUnusedRows(int aUsedCount);
    void configurePresets(const std::vector<PresetDef>& aPresets);
    void cycleFieldUnit(int aIdx);
    double readFieldBaseValue(int aIdx, double aFallback = 0.0) const;
    void setFieldBaseValue(int aIdx, double aBaseVal);
    std::string formatFieldDisplay(int aIdx) const;
    void recompute();
    void loadProjectStackupIntoImpedance();
    void copySummaryToClipboard();

    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
    LIXTEEN_THEME_MODE      m_themeMode = LIXTEEN_THEME_MODE::DARK;
    bool                    m_dark = true;
    int                     m_activeToolIdx = 0;
    int                     m_solveModeIdx  = 0;
    int                     m_variantIdx    = 0;
    bool                    m_suppressEvents = false;

    // Left Navigation
    MacCardPanel*           m_navCard       = nullptr;
    wxTextCtrl*             m_searchCtrl    = nullptr;
    CalcNavPanel*           m_navPanel      = nullptr;

    // Right Header
    wxStaticText*           m_titleLbl      = nullptr;
    wxStaticText*           m_subLbl        = nullptr;
    MacStatusBadge*         m_modeBadge     = nullptr;
    wxPanel*                m_modeBarPanel  = nullptr;
    std::array<MacToolbarButton*, 4> m_modeBtns{};
    wxPanel*                m_variantBarPanel = nullptr;
    std::array<MacToolbarButton*, 6> m_variantBtns{};
    int                     m_activeModeCount    = 0;
    int                     m_activeVariantCount = 0;

    // Upper Visual Topology + Formula/Curve Card
    MacCardPanel*           m_visualCard    = nullptr;
    CalcVisualCanvas*       m_visualCanvas  = nullptr;

    // Lower Dual Cards: Inputs (Left) + Results (Right)
    MacCardPanel*           m_inputCard     = nullptr;
    wxStaticText*           m_inputHdrLbl   = nullptr;
    std::array<FieldRowWidgets, kMaxParams> m_rows{};
    wxPanel*                m_presetRowPanel = nullptr;
    std::array<MacToolbarButton*, kMaxPresets> m_presetBtns{};
    std::vector<PresetDef>  m_activePresets;

    MacCardPanel*           m_resultCard    = nullptr;
    wxStaticText*           m_resultHdrLbl  = nullptr;
    wxStaticText*           m_heroValLbl    = nullptr;
    wxStaticText*           m_heroSubLbl    = nullptr;
    wxStaticText*           m_resultBodyLbl = nullptr;

    // Footer
    wxStaticText*           m_footerNoteLbl = nullptr;
    MacToolbarButton*       m_copyBtn       = nullptr;
    MacToolbarButton*       m_closeBtn      = nullptr;

    // Special interactive unit-converter state (bidirectional from whichever field edited)
    int                     m_lastUnitEditRow = 0;
    std::string             m_lastSummaryPlain;
};

}  // namespace lixteen::wb
