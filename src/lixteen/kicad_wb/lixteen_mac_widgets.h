#pragma once

#include <confirm.h>
#include <lixteen_theme_bridge.h>
#include <widgets/wx_aui_art_providers.h>

#include <wx/aui/auibook.h>
#include <wx/aui/dockart.h>
#include <wx/bitmap.h>
#include <wx/bmpbndl.h>
#include <wx/colour.h>
#include <wx/control.h>
#include <wx/iconbndl.h>
#include <wx/panel.h>
#include <wx/string.h>
#include <wx/vector.h>

#include <cstdint>
#include <functional>
#include <vector>

class wxGraphicsContext;
class wxTopLevelWindow;
#if defined(__WXMSW__) && wxCHECK_VERSION(3, 3, 0)
class wxDarkModeSettings;
#endif

namespace lixteen::wb
{

using WorkbenchThemeMode = LIXTEEN_THEME_MODE;

enum class MacSemanticTint : std::uint8_t
{
    None = 0,
    Blue,
    Teal,
    Amber,
    Green,
    Red,
    Violet,
    Copper
};

struct MacThemePalette
{
    LIXTEEN_THEME_MODE mode = LIXTEEN_THEME_MODE::DARK;
    bool     dark = true;
    wxColour chromeBg;
    wxColour subBarBg;
    wxColour surfaceBg;
    wxColour cardBg;
    wxColour inputBg;
    wxColour pillSlotBg;
    wxColour pillActiveBg;
    wxColour pillActiveBorder;
    wxColour btnCapsuleBg;
    wxColour btnCapsuleBorder;
    wxColour btnHoverBg;
    wxColour btnPressBg;
    wxColour accent;
    wxColour accentSoftBg;
    wxColour accentSoftFg;
    wxColour textPrimary;
    wxColour textToolbarIdle;
    wxColour textSecondary;
    wxColour hairline;
    wxColour statusGreen;
    wxColour statusAmber;
    wxColour statusRed;

    wxColour accentBlue;
    wxColour accentBlueSoftBg;
    wxColour accentBlueSoftFg;
    wxColour accentTeal;
    wxColour accentTealSoftBg;
    wxColour accentTealSoftFg;
    wxColour accentAmber;
    wxColour accentAmberSoftBg;
    wxColour accentAmberSoftFg;
    wxColour accentGreen;
    wxColour accentGreenSoftBg;
    wxColour accentGreenSoftFg;
    wxColour accentRed;
    wxColour accentRedSoftBg;
    wxColour accentRedSoftFg;
    wxColour accentViolet;
    wxColour accentVioletSoftBg;
    wxColour accentVioletSoftFg;
    wxColour accentCopper;
    wxColour accentCopperSoftBg;
    wxColour accentCopperSoftFg;
};

const MacThemePalette& GetMacPalette(LIXTEEN_THEME_MODE aMode);
const MacThemePalette& GetMacPalette(bool aDark);
wxColour        ResolveMorandiTintColour(const MacThemePalette& aPal, MacSemanticTint aTint);
wxColour        GetProjectAccentColour(int aColorSlot, bool aDark);

wxBitmap RenderLixteenBrandBitmap(int aSizePx);
wxIconBundle CreateLixteenAppIconBundle();

enum class MacIconId
{
    None = 0,
    SidebarLeft,
    SidebarRight,
    SidebarBottom,
    NewProject,
    OpenFolder,
    SmartImport,
    Save,
    HomeWelcome,
    Schematic,
    PcbBoard,
    DocumentSheet,
    PlaceComponent,
    DrawWire,
    NetLabel,
    PowerPort,
    Annotate,
    RouteTrack,
    PlaceVia,
    CopperZone,
    FillZone,
    View3D,
    DesignRules,
    SyncEco,
    RuleCheck,
    AiSparkles,
    FabPackage,
    CrossProbe,
    Appearance,
    Properties,
    QuickGround,
    QuickPower,
    QuickPassive,
    QuickSemicon,
    QuickConnector,
    MosTransistor,
    ChipIc,
    CursorSelect,
    DrawBus,
    NoConnect,
    SubSheet,
    GraphicShapes,
    TextLabel,
    HighlightNet,
    DeleteEraser,
    SearchSpotlight,
    CommandKey,
    GridUnit,
    ZoomFit,
    LayersStack,
    DiffPair,
    FilterFunnel,
    SettingsGear,
    SplitScreen,
    MeasureRuler,
    FlipBoard,
    HighContrast,
    Ratsnest,
    PartsDb,
    Refresh,
    AlignLeft,
    AlignCenterH,
    AlignRight,
    AlignTop,
    AlignCenterV,
    AlignBottom,
    DistributeH,
    DistributeV,
    MoveExact,
    ArrayPattern,
    PasteSpecial,
    // AD Active Bar & Power Port icons
    SelectMarquee,
    AdMoveCross,
    AdWireWaves,
    AdNetLabelTag,
    AdPowerVcc,
    AdPowerBar,
    AdPowerArrow,
    AdPowerWave,
    AdPowerCircle,
    AdPowerGnd,
    AdPowerSignalGnd,
    AdPowerEarth,
    AdPortYellow,
    AdOffSheetConn,
    AdDirectiveParam,
    AdDirectiveNoErc,
    AdDirectiveDiffPair,
    AdBlanketArea,
    AdGraphicArc,
    AdGraphicCircle,
    AdGraphicRect,
    AdGraphicLine,
    AdGraphicBezier,
    AdGraphicImage,
    AdTextSerifA,
    UserAccount,
    CloudSync
};

void DrawMacVectorIcon(wxGraphicsContext& aGc,
                       MacIconId aIcon,
                       double aX,
                       double aY,
                       double aSize,
                       const wxColour& aColor,
                       double aStrokePx = 1.65);

void DrawMacChevronDown(wxGraphicsContext& aGc,
                        double aCx,
                        double aCy,
                        double aHalfW,
                        const wxColour& aColor,
                        double aStrokePx = 1.5);

enum class MacButtonVariant
{
    Ghost = 0,
    Capsule,
    TintedAccent,
    QuickChip,
    PrimaryAccent,
    DangerSoft
};

class MacToolbarButton : public wxControl
{
public:
    MacToolbarButton(wxWindow* aParent,
                     wxWindowID aId,
                     const wxString& aLabel,
                     MacIconId aIcon = MacIconId::None,
                     MacButtonVariant aVariant = MacButtonVariant::Ghost);

    void SetIcon(MacIconId aIcon);
    MacIconId GetIcon() const { return m_icon; }

    void SetVariant(MacButtonVariant aVariant);
    MacButtonVariant GetVariant() const { return m_variant; }

    void SetHasDropdown(bool aDropdown);
    bool HasDropdown() const { return m_hasDropdown; }

    void SetSplitDropdown(bool aSplit);
    bool IsSplitDropdown() const { return m_splitDropdown; }
    void SetOnDropdown(std::function<void()> aOnDropdown) { m_onDropdown = std::move(aOnDropdown); }

    void SetActive(bool aActive);
    bool IsActive() const { return m_active; }

    void SetStatusDot(bool aVisible, bool aOn);
    void SetCustomDotColour(const wxColour& aColour);
    void SetOnSubBar(bool aSubBar);
    void SetUseParentBg(bool aUse);
    void SetMinHeightDip(int aHeightDip);
    void SetFlexibleWidth(bool aFlexible, int aMinWidthDip = 64);
    void SetFontDeltaPt(int aDeltaPt);
    void SetBoldFont(bool aBold);
    void SetSemanticTint(MacSemanticTint aTint);
    MacSemanticTint GetSemanticTint() const { return m_semanticTint; }
    void ApplyTheme(bool aDark);
    void HandleDpiChanged();

    void SetLabel(const wxString& aLabel) override;
    wxString GetLabel() const override { return m_label; }

protected:
    wxSize DoGetBestSize() const override;

private:
    void onPaint(wxPaintEvent& aEvt);
    void onEnter(wxMouseEvent& aEvt);
    void onMotion(wxMouseEvent& aEvt);
    void onLeave(wxMouseEvent& aEvt);
    void onLeftDown(wxMouseEvent& aEvt);
    void onLeftUp(wxMouseEvent& aEvt);
    void onRightUp(wxMouseEvent& aEvt);
    void onCaptureLost(wxMouseCaptureLostEvent& aEvt);

    struct PaintCacheSlot
    {
        wxBitmap      bmp;
        wxSize        sz{-1, -1};
        std::uint64_t key   = 0;
        bool          valid = false;
    };

    wxString         m_label;
    MacIconId        m_icon = MacIconId::None;
    MacButtonVariant      m_variant = MacButtonVariant::Ghost;
    MacSemanticTint       m_semanticTint = MacSemanticTint::None;
    bool                  m_hasDropdown = false;
    bool                  m_splitDropdown = false;
    bool                  m_hoverSplitChevron = false;
    std::function<void()> m_onDropdown;
    bool                  m_active = false;
    bool                  m_showStatusDot = false;
    bool                  m_statusDotOn = false;
    wxColour              m_customDotColour;
    bool                  m_darkTheme = true;
    bool                  m_onSubBar = false;
    bool                  m_useParentBg = false;
    int                   m_minHeightDip = 0;
    bool                  m_flexibleWidth = false;
    int                   m_flexMinWidthDip = 64;
    int                   m_fontDeltaPt = 0;
    bool                  m_forceBold = false;
    bool                  m_hovered = false;
    bool                  m_pressed = false;
    mutable int           m_cachedDpiScale100 = 0;
    mutable wxSize        m_cachedBestSize = wxDefaultSize;
    PaintCacheSlot        m_paintCache[3];
};

class MacSegmentedControl : public wxControl
{
public:
    struct SegmentItem
    {
        MacIconId icon = MacIconId::None;
        wxString  label;
        wxString  tooltip;
    };

    MacSegmentedControl(wxWindow* aParent,
                        wxWindowID aId,
                        std::vector<SegmentItem> aItems);

    void SetSegments(std::vector<SegmentItem> aItems, int aSelectedIndex = 0);
    void SetSelectedIndex(int aIndex);
    void ClearSelection();
    int  GetSelectedIndex() const { return m_selectedIndex; }
    int  GetSegmentCount() const { return static_cast<int>(m_items.size()); }

    void SetOnChanged(std::function<void(int)> aCallback) { m_onChanged = std::move(aCallback); }
    void SetUseParentBg(bool aUse);
    void SetAccentHighlight(bool aAccent);
    void SetSegmentMetricsDip(int aMinSegWidthDip, int aHeightDip);
    void SetFlexibleWidth(bool aFlexible, int aMinTotalWidthDip = 96);
    void SetProportionalSegments(bool aProportional = true);
    void ApplyTheme(bool aDark);
    void HandleDpiChanged();

protected:
    wxSize DoGetBestSize() const override;

private:
    void computeSegmentLayout(int aTotalW, std::vector<double>& aOutX, std::vector<double>& aOutW) const;
    int hitTestSegment(const wxPoint& aPos) const;
    void onPaint(wxPaintEvent& aEvt);
    void onMotion(wxMouseEvent& aEvt);
    void onLeave(wxMouseEvent& aEvt);
    void onLeftDown(wxMouseEvent& aEvt);
    void onLeftUp(wxMouseEvent& aEvt);
    void onCaptureLost(wxMouseCaptureLostEvent& aEvt);

    std::vector<SegmentItem> m_items;
    std::function<void(int)> m_onChanged;
    int                      m_selectedIndex = 0;
    int                      m_hoverIndex = -1;
    int                      m_pressedIndex = -1;
    bool                     m_darkTheme = true;
    bool                     m_useParentBg = false;
    bool                     m_accentHighlight = false;
    int                      m_minSegWidthDip = 66;
    int                      m_heightDip = 31;
    bool                     m_flexibleWidth = false;
    int                      m_flexMinWidthDip = 96;
    bool                     m_proportionalSegments = false;
    mutable int              m_cachedDpiScale100 = 0;
    mutable wxSize           m_cachedBestSize = wxDefaultSize;
    mutable std::vector<int> m_cachedSegNaturalPx;
    struct SegCacheSlot
    {
        wxBitmap      bmp;
        wxSize        sz{-1, -1};
        std::uint64_t key   = 0;
        bool          valid = false;
    };
    SegCacheSlot             m_paintCache[4];
    int                      m_nextCacheSlot = 0;
};

class MacCardPanel : public wxPanel
{
public:
    explicit MacCardPanel(wxWindow* aParent, int aRadiusDip = 10);

    void SetCardColours(const wxColour& aFill, const wxColour& aBorder);
    void SetRadiusDip(int aRadiusDip);

private:
    void onPaint(wxPaintEvent& aEvt);

    int           m_radiusDip = 10;
    wxColour      m_fillColour;
    wxColour      m_borderColour;
    struct CardCacheSlot
    {
        wxBitmap      bmp;
        wxSize        sz{-1, -1};
        std::uint64_t key   = 0;
        bool          valid = false;
    };
    CardCacheSlot m_paintCache;
};

enum class MacBadgeTone
{
    Neutral = 0,
    Success,
    Warning,
    Danger,
    Accent
};

class MacStatusBadge : public wxControl
{
public:
    MacStatusBadge(wxWindow* aParent,
                   const wxString& aText = wxEmptyString,
                   MacBadgeTone aTone = MacBadgeTone::Neutral,
                   bool aShowDot = true);

    void SetBadge(const wxString& aText, MacBadgeTone aTone, bool aShowDot = true);
    void SetLabel(const wxString& aLabel) override;
    void SetFontDeltaPt(int aDeltaPt);
    void ApplyTheme(bool aDark);
    void HandleDpiChanged();

protected:
    wxSize DoGetBestSize() const override;

private:
    void onPaint(wxPaintEvent& aEvt);

    wxString     m_text;
    MacBadgeTone m_tone = MacBadgeTone::Neutral;
    bool         m_showDot = true;
    bool         m_darkTheme = true;
    int          m_fontDeltaPt = 0;
    struct BadgeCacheSlot
    {
        wxBitmap      bmp;
        wxSize        sz{-1, -1};
        std::uint64_t key   = 0;
        bool          valid = false;
    };
    BadgeCacheSlot m_paintCache[3];
};

wxVector<wxBitmapBundle> CreateMacProjectTreeImages(int aBaseSizePx, bool aDark);

class MacVerticalDivider : public wxControl
{
public:
    explicit MacVerticalDivider(wxWindow* aParent, int aHeightDip = 18);

    void SetOnSubBar(bool aSubBar);
    void ApplyTheme(bool aDark);
    void HandleDpiChanged();

protected:
    wxSize DoGetBestSize() const override;

private:
    void onPaint(wxPaintEvent& aEvt);

    int  m_heightDip = 18;
    bool m_darkTheme = true;
    bool m_onSubBar = false;
};

class LixteenAuiDockArt : public WX_AUI_DOCK_ART
{
public:
    explicit LixteenAuiDockArt(bool aDark = true);

    wxAuiDockArt* Clone() override;
    void ApplyTheme(bool aDark);
    bool IsDark() const { return m_darkTheme; }

    void          SetHotSashRect(const wxRect& aRect) { m_hotSashRect = aRect; }
    const wxRect& GetHotSashRect() const { return m_hotSashRect; }

    enum CaptionExtraBtn
    {
        CapBtnNone = 0,
        CapBtnDock = 1,
        CapBtnUp   = 2,
        CapBtnDown = 3,
    };

    void SetCaptionHover(const wxString& aPaneName, int aExtraBtn)
    {
        m_hoverCaptionPane = aPaneName;
        m_hoverExtraBtn    = aExtraBtn;
    }
    const wxString& GetHoverCaptionPane() const { return m_hoverCaptionPane; }
    int             GetHoverExtraBtn() const { return m_hoverExtraBtn; }

    void SetStackedOrder(const std::vector<wxString>& aOrderedPaneNames)
    {
        m_stackedPaneOrder = aOrderedPaneNames;
    }
    bool GetPaneStackPosition(const wxString& aPaneName, int& aOutIdx, int& aOutCount) const;

    static void ComputeCaptionExtras(wxWindow* aWindow,
                                     const wxRect& aCapRect,
                                     int aButtonSize,
                                     bool aHasCloseBtn,
                                     bool aShowDockBtn,
                                     bool aShowUpDown,
                                     wxRect* aOutDockRect,
                                     wxRect* aOutUpRect,
                                     wxRect* aOutDownRect);

    void DrawSash(wxDC& aDc,
                  wxWindow* aWindow,
                  int aOrientation,
                  const wxRect& aRect) override;

    void DrawBackground(wxDC& aDc,
                        wxWindow* aWindow,
                        int aOrientation,
                        const wxRect& aRect) override;

    void DrawCaption(wxDC& aDc,
                     wxWindow* aWindow,
                     const wxString& aText,
                     const wxRect& aRect,
                     wxAuiPaneInfo& aPane) override;

    void DrawBorder(wxDC& aDc,
                    wxWindow* aWindow,
                    const wxRect& aRect,
                    wxAuiPaneInfo& aPane) override;

    void DrawPaneButton(wxDC& aDc,
                        wxWindow* aWindow,
                        int aButton,
                        int aButtonState,
                        const wxRect& aRect,
                        wxAuiPaneInfo& aPane) override;

private:
    bool                  m_darkTheme = true;
    wxRect                m_hotSashRect;
    wxString              m_hoverCaptionPane;
    int                   m_hoverExtraBtn = CapBtnNone;
    std::vector<wxString> m_stackedPaneOrder;
};

class HiddenAuiTabArt : public WX_AUI_TAB_ART
{
public:
    HiddenAuiTabArt() = default;

    wxAuiTabArt* Clone() override { return new HiddenAuiTabArt(); }

    void DrawBorder(wxDC& aDc, wxWindow* aWnd, const wxRect& aRect) override;
    void DrawBackground(wxDC& aDc, wxWindow* aWnd, const wxRect& aRect) override;
    void DrawTab(wxDC& aDc,
                 wxWindow* aWnd,
                 const wxAuiNotebookPage& aPane,
                 const wxRect& aInRect,
                 int aCloseButtonState,
                 wxRect* aOutTabRect,
                 wxRect* aOutButtonRect,
                 int* aXExtent) override;
    int DrawPageTab(wxDC& aDc,
                    wxWindow* aWnd,
                    wxAuiNotebookPage& aPage,
                    const wxRect& aRect) override;
    wxSize GetTabSize(wxReadOnlyDC& aDc,
                      wxWindow* aWnd,
                      const wxString& aCaption,
                      const wxBitmapBundle& aBitmap,
                      bool aActive,
                      int aCloseButtonState,
                      int* aXExtent) override;
    wxSize GetPageTabSize(wxReadOnlyDC& aDc,
                          wxWindow* aWnd,
                          const wxAuiNotebookPage& aPage,
                          int* aXExtent = nullptr) override;
    int GetBorderWidth(wxWindow*) override { return 0; }
    int GetAdditionalBorderSpace(wxWindow*) override { return 0; }
    int GetBestTabCtrlSize(wxWindow*,
                           const wxAuiNotebookPageArray&,
                           const wxSize&) override
    {
        return 0;
    }
};

struct LixteenMenuEntry
{
    enum class Kind
    {
        Action = 0,
        Separator,
        SectionHeader,
        Submenu,
        Slider,
        Segmented
    };

    Kind                              kind = Kind::Action;
    wxString                          label;
    wxString                          shortcutHint;
    MacIconId                         icon = MacIconId::None;
    MacSemanticTint                   tint = MacSemanticTint::None;
    bool                              checkable = false;
    bool                              checked = false;
    bool                              radio = false;
    bool                              enabled = true;
    std::function<void()>             action;
    std::vector<LixteenMenuEntry>     children;
    bool                              destructive = false;
    // Continuous slider properties (used when kind == Kind::Slider)
    double                            sliderMin = 9.0;
    double                            sliderMax = 14.0;
    double                            sliderValue = 11.5;
    double                            sliderDefault = 11.5;
    wxString                          sliderLeftLabel;
    wxString                          sliderRightLabel;
    wxString                          sliderUnit;
    wxString                          sliderResetLabel;
    wxString                          sliderDefaultLabel;
    std::function<void(double, bool)> onSliderChanged;
    // Inline segmented selector properties (used when kind == Kind::Segmented)
    wxString                          segmentBadge;
    wxString                          segmentSubtitle;
    std::vector<wxString>             segmentLabels;
    int                                            segmentIndex = 0;
    std::function<wxString(int)>                   onSegmentChanged; // returns updated subtitle if non-empty
    wxColour                                       swatchColor;
    // Collapsible project group header & inline trailing close ('×') action
    bool                                           isGroupHeader = false;
    wxColour                                       statusDotColor;
    wxString                                       trailingCloseTooltip;
    std::function<void()>                          trailingCloseAction;
    std::function<std::vector<LixteenMenuEntry>()> rebuildMenuAfterAction;
    std::function<std::vector<LixteenMenuEntry>()> rebuildMenuAfterTrailingClose;
};

void ShowLixteenPopupMenu(wxWindow* aAnchor,
                          const std::vector<LixteenMenuEntry>& aEntries,
                          const wxPoint& aLocalPos = wxDefaultPosition);
wxWindow* GetActiveLixteenPopupWindow();
bool      SetActiveLixteenPopupSliderValue(double aValue);
void DismissLixteenPopupMenus();

void SetMacRuntimeDarkTheme(bool aDark);
bool IsMacRuntimeDarkTheme();
void ApplyMacWindowTitlebarTheme(wxWindow* aTopLevel, bool aDark);
void SyncWindowSubtreeExplorerTheme(wxWindow* aRoot, bool aDark);
void FitAndClampDialogToDisplay(wxTopLevelWindow* aDlg,
                                const wxSize& aPreferredDip,
                                const wxSize& aMinDip);
class MacSearchIcon : public wxPanel
{
public:
    MacSearchIcon(wxWindow* aParent,
                  bool      aDark,
                  int       aIconDip = 13,
                  double    aStroke  = 1.55);
    MacSearchIcon(wxWindow*          aParent,
                  LIXTEEN_THEME_MODE aMode,
                  int                aIconDip = 13,
                  double             aStroke  = 1.55);

    void ApplyTheme(bool aDark);
    void ApplyMode(LIXTEEN_THEME_MODE aMode);

private:
    void               onPaint(wxPaintEvent&);
    LIXTEEN_THEME_MODE m_mode    = LIXTEEN_THEME_MODE::DARK;
    int                m_iconDip = 13;
    double             m_stroke  = 1.55;
};

struct MacDropdownOption
{
    wxString label;
    wxColour swatchColor;
};

class MacDropdownButton : public wxPanel
{
public:
    MacDropdownButton(wxWindow* aParent,
                      bool      aDark,
                      int       aHeightDip = 24);

    void SetOptions(const std::vector<MacDropdownOption>& aOptions);
    void Clear();
    int  Append(const wxString& aLabel, const wxColour& aSwatch = wxColour());
    int  FindString(const wxString& aLabel) const;

    void     SetSelection(int aIdx);
    int      GetSelection() const { return m_selected; }
    wxString GetStringSelection() const;

    void SetOnChanged(std::function<void(int)> aCb) { m_onChanged = std::move(aCb); }
    void ApplyTheme(bool aDark);
    void ApplyMode(LIXTEEN_THEME_MODE aMode);

private:
    void onClick(wxMouseEvent&);
    void onPaint(wxPaintEvent&);

    struct DropdownCacheSlot
    {
        wxBitmap      bmp;
        wxSize        sz{-1, -1};
        std::uint64_t key   = 0;
        bool          valid = false;
    };
    DropdownCacheSlot              m_paintCache[2];
    LIXTEEN_THEME_MODE             m_mode      = LIXTEEN_THEME_MODE::DARK;
    bool                           m_hover     = false;
    int                            m_selected  = wxNOT_FOUND;
    int                            m_heightDip = 24;
    std::vector<MacDropdownOption> m_options;
    std::function<void(int)>       m_onChanged;
};

void PropagateLixteenDpiChanged(wxWindow* aRoot);

#if defined(__WXMSW__) && wxCHECK_VERSION(3, 3, 0)
wxDarkModeSettings* CreateLixteenDarkModeSettings(bool aInitialDark);
#endif

}  // namespace lixteen::wb
