#pragma once

#include <wx/colour.h>
#include <wx/panel.h>

#include <functional>
#include <string>

class wxTextCtrl;

namespace lixteen::wb
{

std::string FormatAlignLabelZh(int aHJust, int aVJust);
wxColour    ParseHexToWxColour(const std::string& aHex, const wxColour& aFallback);
std::string WxColourToHex(const wxColour& aCol);

/**
 * Sleek Sequoia font picker button:
 * - Displays friendly label ("默认字体" for software default, "微软雅黑" for Microsoft YaHei, etc.)
 * - Opens a curated ShowLixteenPopupMenu with Software Default ("默认字体 · 软件默认"),
 *   CJK fonts, Latin engineering fonts tagged "中文自动回退", and a submenu of all installed
 *   Windows system fonts enumerated via Fontconfig().
 */
class FontPickerButton final : public wxPanel
{
public:
    FontPickerButton(wxWindow*                           aParent,
                     bool                                aDark,
                     std::function<void(std::string)>    aOnFontChanged,
                     int                                 aHeightDip = 26);

    void SetFontName(const std::string& aCanonicalName);
    const std::string& GetFontName() const { return m_canonical; }
    void ApplyTheme(bool aDark);

private:
    void onPaint(wxPaintEvent&);
    void openMenu();

    bool                             m_dark    = false;
    bool                             m_hovered = false;
    int                              m_heightDip = 26;
    std::string                      m_canonical;
    std::function<void(std::string)> m_onChanged;
};

/**
 * Editable preset font-size combobox (Altium Scheme A + PCB engineering mode):
 * - In SchematicPt mode: displays pt value (10 pt = 50 mil = 1.27 mm); clicking the dropdown
 *   opens the 14-step AD preset ladder (6, 8, 9, 10, 11, 12, 14, 18, 24, 30, 36, 48, 60, 72 pt)
 *   with muted mil/mm dual labels ("10 pt   50 mil (默认)"); typing accepts plain pt ("14"),
 *   explicit mil ("65mil"), or explicit mm ("2.5mm").
 * - In PcbEngineering mode: displays current unit (mm or mil); dropdown offers standard PCB
 *   silkscreen/copper heights (0.6..5.0 mm / 24..200 mil).
 * - StepSize(+1 / -1) steps cleanly along the preset ladder (for A+ / A- buttons).
 */
class PresetFontSizeCombo final : public wxPanel
{
public:
    enum class Mode
    {
        SchematicPt = 0,
        PcbEngineering = 1
    };

    PresetFontSizeCombo(wxWindow*                     aParent,
                        bool                          aDark,
                        Mode                          aMode,
                        std::function<void(double)>   aOnSizeMmChanged,
                        int                           aHeightDip = 26);

    void   SetSizeMm(double aSizeMm, bool aImperialUnits);
    double GetSizeMm() const { return m_sizeMm; }
    void   StepSize(int aDelta);
    void   ApplyTheme(bool aDark);

private:
    void syncInputText();
    void commitTypedValue();
    void openPresetMenu();
    void onPaint(wxPaintEvent&);

    bool                        m_dark      = false;
    bool                        m_imperial  = true;
    bool                        m_syncing   = false;
    bool                        m_btnHover  = false;
    Mode                        m_mode      = Mode::SchematicPt;
    int                         m_heightDip = 26;
    double                      m_sizeMm    = 1.27;
    wxTextCtrl*                 m_input     = nullptr;
    wxPanel*                    m_dropBtn   = nullptr;
    std::function<void(double)> m_onChanged;
};

/**
 * Compact 30x26 color swatch button with an inline 10x8 (80-swatch) preset color popover.
 * - Never shows a confusing checkerboard when color is "default": displays the real effective
 *   rendered theme color instead, while remembering whether custom color is active.
 * - Popover footer provides 1-click "跟随主题默认" (reset) and "自定义颜色..." (full RGB/HSV).
 */
class InlineColorSwatchButton final : public wxPanel
{
public:
    InlineColorSwatchButton(wxWindow*                        aParent,
                            bool                             aDark,
                            std::function<void(std::string)> aOnPickHex,
                            std::function<void()>            aOnResetDefault,
                            int                              aHeightDip = 26);

    void SetColorState(const std::string& aCustomHex, const std::string& aDefaultEffectiveHex);
    void ApplyTheme(bool aDark);

private:
    void onPaint(wxPaintEvent&);
    void openSwatchPopover();

    bool                             m_dark     = false;
    bool                             m_hovered  = false;
    int                              m_heightDip = 26;
    std::string                      m_customHex;
    std::string                      m_defaultHex = "#0F3D7A";
    wxColour                         m_displayCol = wxColour(15, 61, 122);
    std::function<void(std::string)> m_onPickHex;
    std::function<void()>            m_onResetDefault;
};

/**
 * Reusable 3x3 text alignment matrix (↖ ↑ ↗ / ← ● → / ↙ ↓ ↘).
 */
class TextJustifyMatrix3x3 final : public wxPanel
{
public:
    TextJustifyMatrix3x3(wxWindow*                     aParent,
                         bool                          aDark,
                         std::function<void(int, int)> aOnPick);

    void SetJustify(int aHJust, int aVJust);
    void ApplyTheme(bool aDark);

private:
    void onPaint(wxPaintEvent&);

    bool                          m_dark     = false;
    int                           m_hJust    = -1;
    int                           m_vJust    = 1;
    int                           m_hoverCol = -1;
    int                           m_hoverRow = -1;
    std::function<void(int, int)> m_onPick;
};

}  // namespace lixteen::wb
