#include "kicad_wb/widgets/mac_widgets_internal.h"

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

namespace lixteen::wb
{
using namespace mac_widgets_detail;

const MacThemePalette& GetMacPalette(LIXTEEN_THEME_MODE aMode)
{
    static MacThemePalette s_palettes[3];
    static bool            s_inited[3] = {false, false, false};
    const int              idx = std::clamp(static_cast<int>(aMode), 0, 2);
    if (!s_inited[idx])
    {
        const LIXTEEN_UI_PALETTE& b = LixteenGetUiPalette(aMode);
        MacThemePalette&          p = s_palettes[idx];
        p.mode               = b.mode;
        p.dark               = b.dark;
        p.chromeBg           = b.chromeBg;
        p.subBarBg           = b.subBarBg;
        p.surfaceBg          = b.surfaceBg;
        p.cardBg             = b.cardBg;
        p.inputBg            = b.inputBg;
        p.pillSlotBg         = b.pillSlotBg;
        p.pillActiveBg       = b.pillActiveBg;
        p.pillActiveBorder   = b.pillActiveBorder;
        p.btnCapsuleBg       = b.btnCapsuleBg;
        p.btnCapsuleBorder   = b.btnCapsuleBorder;
        p.btnHoverBg         = b.btnHoverBg;
        p.btnPressBg         = b.btnPressBg;
        p.accent             = b.accentBlue;
        p.accentSoftBg       = b.accentBlueSoftBg;
        p.accentSoftFg       = b.accentBlueSoftFg;
        p.textPrimary        = b.textPrimary;
        p.textToolbarIdle    = b.textToolbarIdle;
        p.textSecondary      = b.textSecondary;
        p.hairline           = b.hairline;
        p.statusGreen        = b.accentGreen;
        p.statusAmber        = b.accentAmber;
        p.statusRed          = b.accentRed;
        p.accentBlue         = b.accentBlue;
        p.accentBlueSoftBg   = b.accentBlueSoftBg;
        p.accentBlueSoftFg   = b.accentBlueSoftFg;
        p.accentTeal         = b.accentTeal;
        p.accentTealSoftBg   = b.accentTealSoftBg;
        p.accentTealSoftFg   = b.accentTealSoftFg;
        p.accentAmber        = b.accentAmber;
        p.accentAmberSoftBg  = b.accentAmberSoftBg;
        p.accentAmberSoftFg  = b.accentAmberSoftFg;
        p.accentGreen        = b.accentGreen;
        p.accentGreenSoftBg  = b.accentGreenSoftBg;
        p.accentGreenSoftFg  = b.accentGreenSoftFg;
        p.accentRed          = b.accentRed;
        p.accentRedSoftBg    = b.accentRedSoftBg;
        p.accentRedSoftFg    = b.accentRedSoftFg;
        p.accentViolet       = b.accentViolet;
        p.accentVioletSoftBg = b.accentVioletSoftBg;
        p.accentVioletSoftFg = b.accentVioletSoftFg;
        p.accentCopper       = b.accentCopper;
        p.accentCopperSoftBg = b.accentCopperSoftBg;
        p.accentCopperSoftFg = b.accentCopperSoftFg;
        s_inited[idx]        = true;
    }
    return s_palettes[idx];
}

const MacThemePalette& GetMacPalette(bool aDark)
{
    if (aDark)
    {
        return GetMacPalette(LIXTEEN_THEME_MODE::DARK);
    }
    const LIXTEEN_THEME_MODE activeMode = LixteenGetActiveThemeMode();
    if (activeMode == LIXTEEN_THEME_MODE::EYECARE)
    {
        return GetMacPalette(LIXTEEN_THEME_MODE::EYECARE);
    }
    return GetMacPalette(LIXTEEN_THEME_MODE::LIGHT);
}

wxColour ResolveMorandiTintColour(const MacThemePalette& aPal, MacSemanticTint aTint)
{
    if (aPal.dark)
    {
        switch (aTint)
        {
            case MacSemanticTint::Blue:   return wxColour(122, 176, 232);
            case MacSemanticTint::Teal:   return wxColour(108, 194, 194);
            case MacSemanticTint::Amber:  return wxColour(222, 176, 116);
            case MacSemanticTint::Green:  return wxColour(114, 196, 155);
            case MacSemanticTint::Red:    return wxColour(223, 134, 134);
            case MacSemanticTint::Violet: return wxColour(171, 160, 230);
            case MacSemanticTint::Copper: return wxColour(217, 151, 115);
            case MacSemanticTint::None:
            default:                      return aPal.textToolbarIdle;
        }
    }
    switch (aTint)
    {
        case MacSemanticTint::Blue:   return wxColour(59, 110, 165);
        case MacSemanticTint::Teal:   return wxColour(46, 127, 128);
        case MacSemanticTint::Amber:  return wxColour(176, 116, 54);
        case MacSemanticTint::Green:  return wxColour(60, 130, 96);
        case MacSemanticTint::Red:    return wxColour(181, 77, 77);
        case MacSemanticTint::Violet: return wxColour(108, 91, 168);
        case MacSemanticTint::Copper: return wxColour(166, 90, 56);
        case MacSemanticTint::None:
        default:                      return aPal.textToolbarIdle;
    }
}

wxColour GetProjectAccentColour(int aColorSlot, bool aDark)
{
    static constexpr int kPaletteSize = 6;
    const int            slot         = ((aColorSlot % kPaletteSize) + kPaletteSize) % kPaletteSize;
    if (aDark)
    {
        static const wxColour kDarkCols[kPaletteSize] = {
            wxColour(59, 130, 246),   // Blue
            wxColour(52, 211, 153),   // Emerald
            wxColour(251, 191, 36),   // Amber
            wxColour(167, 139, 250),  // Purple
            wxColour(45, 212, 191),   // Teal
            wxColour(251, 113, 133),  // Coral
        };
        return kDarkCols[slot];
    }
    static const wxColour kLightCols[kPaletteSize] = {
        wxColour(0, 122, 255),    // Blue
        wxColour(16, 185, 129),   // Emerald
        wxColour(217, 119, 6),    // Amber
        wxColour(124, 58, 237),   // Purple
        wxColour(13, 148, 136),   // Teal
        wxColour(225, 29, 72),    // Coral
    };
    return kLightCols[slot];
}

wxBitmap RenderLixteenBrandBitmap(int aSizePx)
{
    return LixteenRenderBrandBitmap(aSizePx);
}

wxIconBundle CreateLixteenAppIconBundle()
{
    return LixteenGetAppIconBundle();
}

MacToolbarButton::MacToolbarButton(wxWindow* aParent,
                                   wxWindowID aId,
                                   const wxString& aLabel,
                                   MacIconId aIcon,
                                   MacButtonVariant aVariant) :
        wxControl(aParent, aId, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE),
        m_label(aLabel),
        m_icon(aIcon),
        m_variant(aVariant),
        m_darkTheme(LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::DARK)
{
    SetName(wxS("LixteenSkipTheme"));
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetFont(MakeUiFont(aParent, wxFONTWEIGHT_BOLD));

    Bind(wxEVT_PAINT, &MacToolbarButton::onPaint, this);
    Bind(wxEVT_ENTER_WINDOW, &MacToolbarButton::onEnter, this);
    Bind(wxEVT_MOTION, &MacToolbarButton::onMotion, this);
    Bind(wxEVT_LEAVE_WINDOW, &MacToolbarButton::onLeave, this);
    Bind(wxEVT_LEFT_DOWN, &MacToolbarButton::onLeftDown, this);
    Bind(wxEVT_LEFT_UP, &MacToolbarButton::onLeftUp, this);
    Bind(wxEVT_RIGHT_UP, &MacToolbarButton::onRightUp, this);
    Bind(wxEVT_MOUSE_CAPTURE_LOST, &MacToolbarButton::onCaptureLost, this);
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt)
    {
        aEvt.Skip();
        HandleDpiChanged();
    });
}

void MacToolbarButton::HandleDpiChanged()
{
    m_cachedBestSize    = wxDefaultSize;
    m_cachedDpiScale100 = FromDIP(100);
    for (auto& slot : m_paintCache)
    {
        slot.valid = false;
    }
    if (m_flexibleWidth)
    {
        const bool isChip = (m_variant == MacButtonVariant::QuickChip);
        const int  hDip   = (m_minHeightDip > 0) ? LixteenScaleUiDip(m_minHeightDip)
                                                 : LixteenScaleUiDip(isChip ? 28 : 30);
        SetMinSize(wxSize(FromDIP(LixteenScaleUiDip(m_flexMinWidthDip)), FromDIP(hDip)));
    }
    InvalidateBestSize();
    Refresh(false);
}

void MacToolbarButton::SetIcon(MacIconId aIcon)
{
    if (m_icon != aIcon)
    {
        m_icon           = aIcon;
        m_cachedBestSize = wxDefaultSize;
        InvalidateBestSize();
        Refresh();
    }
}

void MacToolbarButton::SetVariant(MacButtonVariant aVariant)
{
    if (m_variant != aVariant)
    {
        m_variant        = aVariant;
        m_cachedBestSize = wxDefaultSize;
        InvalidateBestSize();
        Refresh();
    }
}

void MacToolbarButton::SetHasDropdown(bool aDropdown)
{
    if (m_hasDropdown != aDropdown)
    {
        m_hasDropdown    = aDropdown;
        m_cachedBestSize = wxDefaultSize;
        InvalidateBestSize();
        Refresh();
    }
}

void MacToolbarButton::SetSplitDropdown(bool aSplit)
{
    if (m_splitDropdown != aSplit)
    {
        m_splitDropdown  = aSplit;
        m_cachedBestSize = wxDefaultSize;
        InvalidateBestSize();
        Refresh();
    }
}

void MacToolbarButton::SetActive(bool aActive)
{
    if (m_active != aActive)
    {
        m_active         = aActive;
        m_cachedBestSize = wxDefaultSize;
        if (!m_flexibleWidth)
            InvalidateBestSize();
        Refresh(false);
    }
}

void MacToolbarButton::SetStatusDot(bool aVisible, bool aOn)
{
    if (m_showStatusDot != aVisible || m_statusDotOn != aOn)
    {
        m_showStatusDot  = aVisible;
        m_statusDotOn    = aOn;
        m_cachedBestSize = wxDefaultSize;
        if (!m_flexibleWidth)
            InvalidateBestSize();
        Refresh(false);
    }
}

void MacToolbarButton::SetCustomDotColour(const wxColour& aColour)
{
    if (m_customDotColour != aColour)
    {
        m_customDotColour     = aColour;
        for (auto& slot : m_paintCache) slot.valid = false;
        Refresh();
    }
}

void MacToolbarButton::SetSemanticTint(MacSemanticTint aTint)
{
    if (m_semanticTint != aTint)
    {
        m_semanticTint = aTint;
        for (auto& slot : m_paintCache) slot.valid = false;
        Refresh();
    }
}

void MacToolbarButton::SetOnSubBar(bool aSubBar)
{
    if (m_onSubBar != aSubBar)
    {
        m_onSubBar = aSubBar;
        Refresh();
    }
}

void MacToolbarButton::SetUseParentBg(bool aUse)
{
    if (m_useParentBg != aUse)
    {
        m_useParentBg = aUse;
        Refresh();
    }
}

void MacToolbarButton::SetMinHeightDip(int aHeightDip)
{
    if (m_minHeightDip != aHeightDip)
    {
        m_minHeightDip   = aHeightDip;
        m_cachedBestSize = wxDefaultSize;
        if (m_flexibleWidth)
        {
            const bool isChip = (m_variant == MacButtonVariant::QuickChip);
            const int  hDip   = (m_minHeightDip > 0) ? LixteenScaleUiDip(m_minHeightDip)
                                                     : LixteenScaleUiDip(isChip ? 28 : 30);
            SetMinSize(wxSize(FromDIP(LixteenScaleUiDip(m_flexMinWidthDip)), FromDIP(hDip)));
        }
        InvalidateBestSize();
        Refresh();
    }
}

void MacToolbarButton::SetFlexibleWidth(bool aFlexible, int aMinWidthDip)
{
    m_flexibleWidth   = aFlexible;
    m_flexMinWidthDip = std::max(36, aMinWidthDip);
    if (m_flexibleWidth)
    {
        const bool isChip = (m_variant == MacButtonVariant::QuickChip);
        const int  hDip   = (m_minHeightDip > 0) ? LixteenScaleUiDip(m_minHeightDip)
                                                 : LixteenScaleUiDip(isChip ? 28 : 30);
        SetMinSize(wxSize(FromDIP(LixteenScaleUiDip(m_flexMinWidthDip)), FromDIP(hDip)));
    }
    else
    {
        SetMinSize(wxDefaultSize);
    }
    InvalidateBestSize();
    Refresh(false);
}

void MacToolbarButton::SetFontDeltaPt(int aDeltaPt)
{
    if (m_fontDeltaPt != aDeltaPt)
    {
        m_fontDeltaPt    = aDeltaPt;
        m_cachedBestSize = wxDefaultSize;
        for (auto& slot : m_paintCache) slot.valid = false;
        InvalidateBestSize();
        Refresh();
    }
}

void MacToolbarButton::SetBoldFont(bool aBold)
{
    if (m_forceBold != aBold)
    {
        m_forceBold      = aBold;
        m_cachedBestSize = wxDefaultSize;
        for (auto& slot : m_paintCache) slot.valid = false;
        InvalidateBestSize();
        Refresh();
    }
}

void MacToolbarButton::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    Refresh(false);
}

void MacToolbarButton::SetLabel(const wxString& aLabel)
{
    if (m_label != aLabel)
    {
        m_label                = aLabel;
        m_cachedBestSize       = wxDefaultSize;
        for (auto& slot : m_paintCache) slot.valid = false;
        if (!m_flexibleWidth)
            InvalidateBestSize();
        Refresh(false);
    }
}

wxSize MacToolbarButton::DoGetBestSize() const
{
    const int dpiScaleKey = FromDIP(100) * 256 + LixteenGetUiFontTenths();
    if (m_cachedDpiScale100 != dpiScaleKey)
    {
        m_cachedDpiScale100 = dpiScaleKey;
        m_cachedBestSize    = wxDefaultSize;
    }
    if (m_cachedBestSize.x > 0 && m_cachedBestSize.y > 0)
    {
        return m_cachedBestSize;
    }

    const bool isChip = (m_variant == MacButtonVariant::QuickChip);
    const int  hDip   = (m_minHeightDip > 0) ? LixteenScaleUiDip(m_minHeightDip)
                                             : LixteenScaleUiDip(isChip ? 28 : 30);
    const int  h      = FromDIP(hDip);
    const int  padX   = FromDIP(LixteenScaleUiDip(isChip ? 6 : 8));
    const int  iconSz = FromDIP(LixteenScaleUiDip(isChip ? 15 : 16));

    int w = padX * 2;
    if (m_showStatusDot)
    {
        w += FromDIP(6) + FromDIP(4);
    }
    if (m_icon != MacIconId::None)
    {
        w += iconSz;
        if (!m_label.IsEmpty())
        {
            w += FromDIP(5);
        }
    }
    if (!m_label.IsEmpty())
    {
        wxInfoDC dc(const_cast<MacToolbarButton*>(this));
        const bool isBold = m_forceBold || m_active ||
                            m_variant == MacButtonVariant::PrimaryAccent ||
                            m_variant == MacButtonVariant::DangerSoft;
        dc.SetFont(MakeUiFont(this,
                              isBold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_MEDIUM,
                              m_fontDeltaPt));
        int tw = 0;
        int th = 0;
        dc.GetTextExtent(m_label, &tw, &th);
        w += tw + FromDIP(2);
    }
    if (m_splitDropdown)
    {
        w += FromDIP(14);
    }
    else if (m_hasDropdown)
    {
        w += FromDIP(4) + FromDIP(7);
    }
    if (m_label.IsEmpty() && !m_hasDropdown && !m_splitDropdown)
    {
        w = std::max(w, FromDIP(28));
    }
    m_cachedBestSize = wxSize(w, h);
    return m_cachedBestSize;
}

namespace
{
wxColour ResolveCornerSurfaceBg(const wxWindow*        aCtrl,
                                const MacThemePalette& aPal,
                                bool                   aOnSubBar,
                                bool                   aExplicitUseParentBg)
{
    if (aCtrl)
    {
        const wxWindow* cur = aCtrl->GetParent();
        for (int depth = 0; cur && depth < 5; ++depth, cur = cur->GetParent())
        {
            if (dynamic_cast<const MacCardPanel*>(cur) != nullptr &&
                cur->GetBackgroundColour().IsOk())
            {
                return cur->GetBackgroundColour();
            }
            if (cur->UseBgCol() && cur->GetBackgroundColour().IsOk())
            {
                return cur->GetBackgroundColour();
            }
            if (aExplicitUseParentBg && depth == 0 && cur->GetBackgroundColour().IsOk())
            {
                return cur->GetBackgroundColour();
            }
        }
    }
    return aOnSubBar ? aPal.subBarBg : aPal.chromeBg;
}
}  // namespace

void MacToolbarButton::onPaint(wxPaintEvent&)
{
    wxPaintDC paintDc(this);
    const wxSize sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }

    const MacThemePalette& pal      = GetMacPalette(m_darkTheme);
    const wxColour         parentBg = ResolveCornerSurfaceBg(this, pal, m_onSubBar, m_useParentBg);

    const bool enabled = IsEnabled();
    const bool hovered = enabled && m_hovered;
    const bool pressed = enabled && m_pressed;

    std::uint64_t key = 14695981039346656037ULL;
    MixHash64(key, PackColourRgba(parentBg));
    MixHash64(key, static_cast<std::uint64_t>(pal.mode));
    MixHash64(key, static_cast<std::uint64_t>(m_icon));
    MixHash64(key, static_cast<std::uint64_t>(m_variant));
    MixHash64(key, static_cast<std::uint64_t>(m_semanticTint));
    const std::uint64_t flags =
        (m_hasDropdown ? 1ULL : 0ULL) |
        (m_active ? 2ULL : 0ULL) |
        (m_showStatusDot ? 4ULL : 0ULL) |
        (m_statusDotOn ? 8ULL : 0ULL) |
        (enabled ? 16ULL : 0ULL) |
        (hovered ? 32ULL : 0ULL) |
        (pressed ? 64ULL : 0ULL) |
        (m_onSubBar ? 128ULL : 0ULL) |
        (m_useParentBg ? 256ULL : 0ULL) |
        (m_splitDropdown ? 512ULL : 0ULL) |
        (m_hoverSplitChevron ? 1024ULL : 0ULL);
    MixHash64(key, flags);
    MixHash64(key, static_cast<std::uint64_t>(m_minHeightDip));
    MixHash64(key, static_cast<std::uint64_t>(m_fontDeltaPt + 32));
    MixHash64(key, m_forceBold ? 1ULL : 0ULL);
    MixHash64(key, PaintCacheScaleKey(this));
    MixHash64(key, static_cast<std::uint64_t>(LixteenGetUiFontTenths()));
    if (m_customDotColour.IsOk())
    {
        MixHash64(key, PackColourRgba(m_customDotColour));
    }

    // Index cache by interactive state (0=idle, 1=hovered, 2=pressed) so sweeping the mouse
    // across toolbar buttons hits warm idle & hover bitmaps via O(1) BitBlt instead of thrashing!
    const size_t    cacheIdx = pressed ? 2u : (hovered ? 1u : 0u);
    PaintCacheSlot& slot     = m_paintCache[cacheIdx];
    if (!slot.valid || !slot.bmp.IsOk() || slot.sz != sz || slot.key != key)
    {
        slot.bmp = CreatePaintCacheBitmap(this, sz);
        if (!slot.bmp.IsOk())
        {
            return;
        }
        bool rendered = false;
        std::vector<CrispTextRun> textRuns;
        wxMemoryDC memDc(slot.bmp);
        memDc.SetBackground(wxBrush(parentBg));
        memDc.Clear();
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(memDc));
            if (gc)
            {
                rendered = true;
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

                const bool   isChip   = (m_variant == MacButtonVariant::QuickChip);
                const double radius   = isChip ? FromDIP(7) : FromDIP(8);
                const bool   semibold = m_active ||
                                        m_variant == MacButtonVariant::TintedAccent ||
                                        m_variant == MacButtonVariant::PrimaryAccent ||
                                        m_variant == MacButtonVariant::DangerSoft;

                wxColour tintMain, tintSoftBg, tintSoftFg;
                const bool isStatusTint = (m_semanticTint == MacSemanticTint::Red ||
                                           m_semanticTint == MacSemanticTint::Amber ||
                                           m_semanticTint == MacSemanticTint::Green);
                const bool hasTint = (m_semanticTint != MacSemanticTint::None) &&
                                     (m_variant == MacButtonVariant::DangerSoft ||
                                      (m_variant == MacButtonVariant::TintedAccent && isStatusTint));
                if (hasTint)
                {
                    ResolveSemanticTintColours(pal, m_semanticTint, tintMain, tintSoftBg, tintSoftFg);
                }
                else
                {
                    tintMain   = pal.accent;
                    tintSoftBg = pal.accentSoftBg;
                    tintSoftFg = pal.accentSoftFg;
                }

                wxColour fillCol       = parentBg;
                bool     drawFill      = false;
                wxColour borderCol     = pal.hairline;
                bool     drawEdge      = false;
                bool     drawShadow    = false;
                bool     drawTopSheen  = false;
                bool     drawGradFill  = false;
                wxColour gradTopCol    = fillCol;
                wxColour gradBotCol    = fillCol;
                wxColour fgCol         = pal.textPrimary;

                if (m_variant == MacButtonVariant::PrimaryAccent)
                {
                    if (enabled)
                    {
                        const bool eyeCare = pal.mode == LIXTEEN_THEME_MODE::EYECARE;
                        const wxColour pCol = eyeCare ? wxColour(246, 219, 132) : wxColour(255, 218, 38);
                        drawFill     = true;
                        drawGradFill = true;
                        drawTopSheen = true;
                        drawShadow   = !pal.dark && !pressed;
                        const wxColour baseCol = pressed ? pCol.ChangeLightness(86)
                                                         : (hovered ? pCol.ChangeLightness(108) : pCol);
                        gradTopCol   = baseCol.ChangeLightness(pressed ? 96 : 112);
                        gradBotCol   = baseCol.ChangeLightness(pressed ? 104 : 94);
                        fillCol      = baseCol;
                        fgCol        = eyeCare ? wxColour(79, 100, 88) : wxColour(21, 21, 18);
                        drawEdge     = false;
                    }
                    else
                    {
                        drawFill  = true;
                        fillCol   = pal.pillSlotBg;
                        drawEdge  = false;
                        fgCol     = pal.textSecondary;
                    }
                }
                else if (m_variant == MacButtonVariant::DangerSoft)
                {
                    const wxColour baseFill = pal.accentRedSoftBg;
                    const wxColour baseEdge = BlendCol(pal.surfaceBg, pal.accentRed, pal.dark ? 0.55 : 0.42);
                    const wxColour baseFg   = pal.accentRedSoftFg;
                    drawFill  = true;
                    fillCol   = pressed ? baseFill.ChangeLightness(pal.dark ? 86 : 92)
                                        : (hovered ? baseFill.ChangeLightness(pal.dark ? 114 : 96) : baseFill);
                    drawEdge  = true;
                    borderCol = baseEdge;
                    fgCol     = enabled ? baseFg : pal.textSecondary;
                }
                else if (m_variant == MacButtonVariant::TintedAccent)
                {
                    drawFill  = true;
                    fillCol   = pressed ? tintSoftBg.ChangeLightness(pal.dark ? 85 : 92)
                                        : (hovered ? tintSoftBg.ChangeLightness(pal.dark ? 112 : 96) : tintSoftBg);
                    fgCol     = enabled ? (hasTint ? tintSoftFg : pal.accentBlueSoftFg) : pal.textSecondary;
                    drawEdge  = hasTint;
                    borderCol = hasTint
                                    ? BlendCol(pal.surfaceBg, tintMain, pal.dark ? 0.45 : 0.34)
                                    : pal.pillActiveBorder;
                }
                else if (m_active)
                {
                    drawFill  = true;
                    if (!enabled)
                    {
                        fillCol   = pal.pillSlotBg;
                        fgCol     = pal.textSecondary;
                        drawEdge  = true;
                        borderCol = pal.hairline;
                    }
                    else
                    {
                        // Crisp high-contrast Apple Sequoia active toggle pill (>9:1 WCAG AAA on all 3 themes,
                        // zero harsh solid-cobalt glare & zero ClearType white-on-blue subpixel fringing)
                        const bool isEye  = (pal.mode == LIXTEEN_THEME_MODE::EYECARE);
                        const wxColour baseBg = pal.dark
                                                    ? wxColour(26, 60, 108)
                                                    : (isEye ? wxColour(200, 224, 246) : wxColour(216, 235, 255));
                        const wxColour hovBg  = pal.dark
                                                    ? wxColour(34, 74, 132)
                                                    : (isEye ? wxColour(186, 215, 242) : wxColour(200, 226, 255));
                        const wxColour prsBg  = pal.dark
                                                    ? wxColour(20, 48, 88)
                                                    : (isEye ? wxColour(172, 206, 238) : wxColour(184, 217, 255));
                        const wxColour actRim = pal.dark
                                                    ? wxColour(82, 160, 248)
                                                    : (isEye ? wxColour(78, 146, 214) : wxColour(82, 156, 245));
                        const wxColour actFg  = pal.dark
                                                    ? wxColour(238, 246, 255)
                                                    : (isEye ? wxColour(8, 56, 136) : wxColour(0, 58, 150));
                        fillCol   = pressed ? prsBg : (hovered ? hovBg : baseBg);
                        fgCol     = actFg;
                        drawEdge  = true;
                        borderCol = actRim;
                    }
                }
                else if (m_variant == MacButtonVariant::QuickChip)
                {
                    // Authentic macOS primary toolbar item: rich primary ink so Tier-1 stays clearer than secondary sub-bar
                    drawFill  = hovered || pressed;
                    fillCol   = pressed ? pal.btnPressBg : pal.btnHoverBg;
                    drawEdge  = false;
                    fgCol     = enabled ? pal.textPrimary : pal.textSecondary;
                }
                else if (m_variant == MacButtonVariant::Capsule)
                {
                    drawFill     = true;
                    drawShadow   = !pal.dark && enabled && !pressed;
                    drawTopSheen = pal.dark && enabled && !pressed;
                    fillCol      = pressed ? pal.btnPressBg
                                           : (hovered ? pal.btnHoverBg : pal.btnCapsuleBg);
                    borderCol    = (hovered || pressed)
                                       ? pal.btnCapsuleBorder
                                       : BlendCol(pal.chromeBg, pal.btnCapsuleBorder, pal.dark ? 0.72 : 0.65);
                    drawEdge     = true;
                    fgCol        = enabled ? pal.textPrimary : pal.textSecondary;
                }
                else
                {
                    if (pressed)
                    {
                        drawFill = true;
                        fillCol  = pal.btnPressBg;
                    }
                    else if (hovered)
                    {
                        drawFill = true;
                        fillCol  = pal.btnHoverBg;
                    }
                    fgCol = enabled ? pal.textPrimary : pal.textSecondary;
                }

                if (drawShadow)
                {
                    gc->SetBrush(*wxTRANSPARENT_BRUSH);
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                        m_variant == MacButtonVariant::PrimaryAccent
                            ? wxColour(pal.accent.Red(), pal.accent.Green(), pal.accent.Blue(), 42)
                            : wxColour(0, 0, 0, 18),
                        1.0)));
                    gc->DrawRoundedRectangle(0.5, 1.35,
                                             static_cast<double>(sz.x) - 1.0,
                                             static_cast<double>(sz.y) - 1.5,
                                             radius);
                }

                if (drawFill || drawEdge)
                {
                    if (drawFill)
                    {
                        if (drawGradFill)
                        {
                            gc->SetBrush(gc->CreateLinearGradientBrush(
                                0.0, 0.5, 0.0, static_cast<double>(sz.y) - 0.5, gradTopCol, gradBotCol));
                        }
                        else
                        {
                            gc->SetBrush(gc->CreateBrush(wxBrush(fillCol)));
                        }
                    }
                    else
                    {
                        gc->SetBrush(*wxTRANSPARENT_BRUSH);
                    }
                    if (drawEdge)
                    {
                        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(borderCol, 1.0)));
                    }
                    else
                    {
                        gc->SetPen(*wxTRANSPARENT_PEN);
                    }
                    gc->DrawRoundedRectangle(0.5, 0.5,
                                             static_cast<double>(sz.x) - 1.0,
                                             static_cast<double>(sz.y) - (drawShadow ? 1.5 : 1.0),
                                             radius);

                    if (drawTopSheen)
                    {
                        gc->SetBrush(*wxTRANSPARENT_BRUSH);
                        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                            wxColour(255, 255, 255,
                                     m_variant == MacButtonVariant::PrimaryAccent ? 64 : 20),
                            1.0)));
                        gc->DrawRoundedRectangle(1.0, 1.0,
                                                 std::max(1.0, static_cast<double>(sz.x) - 2.0),
                                                 std::max(1.0, static_cast<double>(sz.y) - (drawShadow ? 2.5 : 2.0)),
                                                 std::max(2.0, radius - 0.5));
                    }
                }

                const int padX       = FromDIP(LixteenScaleUiDip(isChip ? 6 : 8));
                const int iconSz     = FromDIP(LixteenScaleUiDip(isChip ? 15 : 16));
                const int splitZoneW = m_splitDropdown ? FromDIP(LixteenScaleUiDip(14)) : 0;
                const double bodyW   = static_cast<double>(std::max(1, sz.x - splitZoneW));

                double contentW = 0.0;
                if (m_showStatusDot)
                {
                    contentW += FromDIP(6) + FromDIP(4);
                }
                if (m_icon != MacIconId::None)
                {
                    contentW += iconSz;
                    if (!m_label.IsEmpty())
                    {
                        contentW += FromDIP(5);
                    }
                }

                // Primary toolbar buttons use crisp Medium (500) at rest and true Bold (700) on active/Primary/Danger
                const bool useBold = m_forceBold || m_active ||
                                     m_variant == MacButtonVariant::PrimaryAccent ||
                                     m_variant == MacButtonVariant::DangerSoft;
                const wxFont labelFont = LixteenScaleFontForMemoryDC(
                    this, memDc,
                    MakeUiFont(this,
                               useBold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_MEDIUM,
                               m_fontDeltaPt));

                double tw = 0.0;
                double th = 0.0;
                wxString drawnLabel = m_label;
                bool     compactLabel = false;
                if (!m_label.IsEmpty())
                {
                    const double dropExtra = (!m_splitDropdown && m_hasDropdown)
                                                 ? static_cast<double>(FromDIP(4) + FromDIP(7))
                                                 : 0.0;
                    const double maxTextW  = std::max(8.0, bodyW - static_cast<double>(padX * 2) - contentW - dropExtra);
                    int twI = 0;
                    int thI = 0;
                    memDc.SetFont(labelFont);
                    memDc.GetTextExtent(drawnLabel, &twI, &thI);
                    if (static_cast<double>(twI) > maxTextW + 1.0)
                    {
                        if (m_label.length() <= 3 &&
                            static_cast<double>(twI) + contentW + dropExtra <= bodyW - static_cast<double>(FromDIP(4)))
                        {
                            // Short 1-3 char capsule labels (e.g. "A+", "A-", "B", "I") fit cleanly inside
                            // the capsule with tighter horizontal padding — never ellipsize "A+" into wider "A..."!
                            compactLabel = true;
                        }
                        else
                        {
                            drawnLabel = wxControl::Ellipsize(m_label, memDc, wxELLIPSIZE_END,
                                                              static_cast<int>(std::floor(maxTextW)));
                            memDc.GetTextExtent(drawnLabel, &twI, &thI);
                        }
                    }
                    tw = static_cast<double>(twI);
                    th = static_cast<double>(thI);
                    contentW += tw;
                }
                if (!m_splitDropdown && m_hasDropdown)
                {
                    contentW += FromDIP(4) + FromDIP(7);
                }

                double x = std::max(compactLabel ? static_cast<double>(FromDIP(2)) : static_cast<double>(padX),
                                    (bodyW - contentW) * 0.5);

                if (m_showStatusDot)
                {
                    const double   dotD = FromDIP(6);
                    const double   dotY = (static_cast<double>(sz.y) - dotD) * 0.5;
                    const wxColour dotC = m_customDotColour.IsOk()
                                              ? m_customDotColour
                                              : (m_statusDotOn ? pal.statusGreen : pal.textSecondary);
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(dotC)));
                    gc->DrawEllipse(x, dotY, dotD, dotD);
                    x += dotD + FromDIP(4);
                }

                const bool isPrimary = (m_variant == MacButtonVariant::PrimaryAccent);
                const bool isActiveTinted = m_active && enabled && !isPrimary &&
                                            m_variant != MacButtonVariant::DangerSoft &&
                                            m_variant != MacButtonVariant::TintedAccent;
                const wxColour activeIconCol = pal.accentSoftFg;
                if (m_icon != MacIconId::None)
                {
                    const wxColour iconCol = !enabled
                        ? pal.textSecondary
                        : (isPrimary
                               ? fgCol
                               : (isActiveTinted
                                      ? activeIconCol
                                      : (hasTint
                                             ? tintMain
                                             : (hovered ? pal.textPrimary
                                                        : (m_semanticTint != MacSemanticTint::None
                                                               ? ResolveMorandiTintColour(pal, m_semanticTint)
                                                               : pal.textToolbarIdle)))));
                    const double iconY = (static_cast<double>(sz.y) - iconSz) * 0.5;
                    DrawMacVectorIcon(*gc, m_icon, x, iconY, iconSz, iconCol, semibold ? 1.65 : 1.5);
                    x += iconSz;
                    if (!drawnLabel.IsEmpty())
                    {
                        x += FromDIP(5);
                    }
                }

                if (!drawnLabel.IsEmpty())
                {
                    const double textY = (static_cast<double>(sz.y) - th) * 0.5;
                    textRuns.push_back({drawnLabel, labelFont, fgCol,
                                        static_cast<int>(std::lround(x)),
                                        static_cast<int>(std::lround(textY))});
                    x += tw;
                }

                if (m_splitDropdown)
                {
                    const double splitX = static_cast<double>(sz.x - splitZoneW);
                    if (enabled && m_hoverSplitChevron)
                    {
                        const wxColour zoneFill = isPrimary
                                                      ? wxColour(255, 255, 255, 36)
                                                      : (isActiveTinted
                                                             ? wxColour(activeIconCol.Red(), activeIconCol.Green(),
                                                                        activeIconCol.Blue(), pal.dark ? 44 : 26)
                                                             : (pressed ? pal.btnPressBg : pal.btnHoverBg));
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->SetBrush(gc->CreateBrush(wxBrush(zoneFill)));
                        gc->DrawRoundedRectangle(splitX + 0.5, 1.5,
                                                 static_cast<double>(splitZoneW) - 2.0,
                                                 static_cast<double>(sz.y) - 3.0,
                                                 std::max(2.0, radius - 2.0));
                    }
                    const wxColour divCol = isPrimary
                                                ? wxColour(255, 255, 255, 95)
                                                : (isActiveTinted
                                                       ? wxColour(activeIconCol.Red(), activeIconCol.Green(),
                                                                  activeIconCol.Blue(), 78)
                                                       : pal.hairline);
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(divCol, 1.0)));
                    const double divPad = static_cast<double>(FromDIP(5));
                    gc->StrokeLine(splitX, divPad, splitX, static_cast<double>(sz.y) - divPad);

                    const wxColour chevCol =
                        (enabled && (isPrimary || m_variant == MacButtonVariant::DangerSoft || isActiveTinted))
                            ? (isActiveTinted ? activeIconCol : fgCol)
                            : (enabled ? pal.textToolbarIdle : pal.textSecondary);
                    DrawMacChevronDown(*gc,
                                       splitX + static_cast<double>(splitZoneW) * 0.5,
                                       static_cast<double>(sz.y) * 0.5,
                                       FromDIP(3),
                                       chevCol,
                                       1.4);
                }
                else if (m_hasDropdown)
                {
                    x += FromDIP(4);
                    const wxColour chevCol =
                        (enabled && (isPrimary || m_variant == MacButtonVariant::DangerSoft || isActiveTinted))
                            ? (isActiveTinted ? activeIconCol : fgCol)
                            : (enabled ? pal.textToolbarIdle : pal.textSecondary);
                    DrawMacChevronDown(*gc,
                                       x + FromDIP(3.5),
                                       static_cast<double>(sz.y) * 0.5,
                                       FromDIP(3),
                                       chevCol,
                                       1.4);
                }
            }
        }
        DrawCrispTextRuns(memDc, textRuns);
        memDc.SelectObject(wxNullBitmap);
        slot.sz    = sz;
        slot.key   = key;
        slot.valid = rendered;
        if (!rendered)
        {
            return;
        }
    }

    paintDc.DrawBitmap(slot.bmp, 0, 0, false);
}

void MacToolbarButton::onEnter(wxMouseEvent& aEvt)
{
    if (!IsEnabled())
    {
        return;
    }
    m_hovered           = true;
    m_hoverSplitChevron = m_splitDropdown && (aEvt.GetPosition().x >= GetClientSize().x - FromDIP(14));
    Refresh(false);
}

void MacToolbarButton::onMotion(wxMouseEvent& aEvt)
{
    if (!IsEnabled() || !m_splitDropdown)
    {
        aEvt.Skip();
        return;
    }
    const bool hitSplit = (aEvt.GetPosition().x >= GetClientSize().x - FromDIP(14));
    if (hitSplit != m_hoverSplitChevron)
    {
        m_hoverSplitChevron = hitSplit;
        Refresh(false);
    }
    aEvt.Skip();
}

void MacToolbarButton::onLeave(wxMouseEvent&)
{
    m_hovered           = false;
    m_hoverSplitChevron = false;
    Refresh(false);
}

void MacToolbarButton::onLeftDown(wxMouseEvent&)
{
    if (IsBeingDeleted() || !IsEnabled())
    {
        return;
    }
    m_pressed = true;
    if (!HasCapture())
    {
        CaptureMouse();
    }
    Refresh(false);
}

void MacToolbarButton::onLeftUp(wxMouseEvent& aEvt)
{
    if (IsBeingDeleted())
    {
        return;
    }
    const bool wasPressed = m_pressed;
    m_pressed             = false;
    if (HasCapture())
    {
        ReleaseMouse();
    }
    Refresh(false);

    if (wasPressed && IsEnabled() && GetClientRect().Contains(aEvt.GetPosition()))
    {
        wxWeakRef<wxWindow> alive(this);
        if (m_splitDropdown && m_onDropdown && aEvt.GetPosition().x >= GetClientSize().x - FromDIP(14))
        {
            auto cb = m_onDropdown;
            cb();
            return;
        }
        wxCommandEvent btnEvt(wxEVT_BUTTON, GetId());
        btnEvt.SetEventObject(this);
        ProcessWindowEvent(btnEvt);
        if (!alive)
        {
            return;
        }
    }
}

void MacToolbarButton::onRightUp(wxMouseEvent& aEvt)
{
    if (IsBeingDeleted())
    {
        return;
    }
    if (IsEnabled() && m_onDropdown && GetClientRect().Contains(aEvt.GetPosition()))
    {
        auto cb = m_onDropdown;
        cb();
        return;
    }
    aEvt.Skip();
}

void MacToolbarButton::onCaptureLost(wxMouseCaptureLostEvent&)
{
    m_pressed = false;
    Refresh(false);
}

MacSegmentedControl::MacSegmentedControl(wxWindow* aParent,
                                         wxWindowID aId,
                                         std::vector<SegmentItem> aItems) :
        wxControl(aParent, aId, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE),
        m_items(std::move(aItems)),
        m_darkTheme(LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::DARK)
{
    SetName(wxS("LixteenSkipTheme"));
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetFont(MakeUiFont(aParent, wxFONTWEIGHT_BOLD));

    if (!m_items.empty())
    {
        SetToolTip(m_items[0].tooltip);
    }

    Bind(wxEVT_PAINT, &MacSegmentedControl::onPaint, this);
    Bind(wxEVT_MOTION, &MacSegmentedControl::onMotion, this);
    Bind(wxEVT_LEAVE_WINDOW, &MacSegmentedControl::onLeave, this);
    Bind(wxEVT_LEFT_DOWN, &MacSegmentedControl::onLeftDown, this);
    Bind(wxEVT_LEFT_UP, &MacSegmentedControl::onLeftUp, this);
    Bind(wxEVT_MOUSE_CAPTURE_LOST, &MacSegmentedControl::onCaptureLost, this);
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt)
    {
        aEvt.Skip();
        HandleDpiChanged();
    });
}

void MacSegmentedControl::HandleDpiChanged()
{
    m_cachedBestSize    = wxDefaultSize;
    m_cachedSegNaturalPx.clear();
    m_cachedDpiScale100 = FromDIP(100);
    for (auto& slot : m_paintCache)
    {
        slot.valid = false;
    }
    InvalidateBestSize();
    Refresh(false);
}

void MacSegmentedControl::SetSegments(std::vector<SegmentItem> aItems, int aSelectedIndex)
{
    m_items         = std::move(aItems);
    m_hoverIndex    = -1;
    m_pressedIndex  = -1;
    m_cachedBestSize = wxDefaultSize;
    m_cachedSegNaturalPx.clear();
    for (auto& slot : m_paintCache)
    {
        slot.valid = false;
    }
    if (m_items.empty())
    {
        m_selectedIndex = 0;
    }
    else
    {
        m_selectedIndex = std::clamp(aSelectedIndex, 0, static_cast<int>(m_items.size()) - 1);
        SetToolTip(m_items[static_cast<size_t>(m_selectedIndex)].tooltip);
    }
    InvalidateBestSize();
    Refresh(false);
}

void MacSegmentedControl::SetSelectedIndex(int aIndex)
{
    if (m_items.empty())
    {
        return;
    }
    const int clamped = std::clamp(aIndex, 0, static_cast<int>(m_items.size()) - 1);
    if (m_selectedIndex != clamped)
    {
        m_selectedIndex = clamped;
        Refresh(false);
    }
}

void MacSegmentedControl::ClearSelection()
{
    if (m_selectedIndex != -1)
    {
        m_selectedIndex = -1;
        Refresh(false);
    }
}

void MacSegmentedControl::SetUseParentBg(bool aUse)
{
    if (m_useParentBg != aUse)
    {
        m_useParentBg = aUse;
        Refresh(false);
    }
}

void MacSegmentedControl::SetAccentHighlight(bool aAccent)
{
    if (m_accentHighlight != aAccent)
    {
        m_accentHighlight = aAccent;
        for (auto& slot : m_paintCache)
        {
            slot.valid = false;
        }
        Refresh(false);
    }
}

void MacSegmentedControl::SetSegmentMetricsDip(int aMinSegWidthDip, int aHeightDip)
{
    m_minSegWidthDip = std::max(28, aMinSegWidthDip);
    m_heightDip      = std::max(22, aHeightDip);
    m_cachedBestSize = wxDefaultSize;
    m_cachedSegNaturalPx.clear();
    InvalidateBestSize();
    Refresh(false);
}

void MacSegmentedControl::SetProportionalSegments(bool aProportional)
{
    if (m_proportionalSegments == aProportional)
    {
        return;
    }
    m_proportionalSegments = aProportional;
    m_cachedBestSize       = wxDefaultSize;
    m_cachedSegNaturalPx.clear();
    for (auto& slot : m_paintCache)
    {
        slot.valid = false;
    }
    InvalidateBestSize();
    Refresh(false);
}

void MacSegmentedControl::SetFlexibleWidth(bool aFlexible, int aMinTotalWidthDip)
{
    m_flexibleWidth   = aFlexible;
    m_flexMinWidthDip = std::max(48, aMinTotalWidthDip);
    m_cachedBestSize  = wxDefaultSize;
    if (m_flexibleWidth)
    {
        SetMinSize(wxSize(FromDIP(m_flexMinWidthDip), FromDIP(LixteenScaleUiDip(m_heightDip))));
    }
    InvalidateBestSize();
    Refresh(false);
}

void MacSegmentedControl::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    Refresh(false);
}

wxSize MacSegmentedControl::DoGetBestSize() const
{
    const int dpiScaleKey = FromDIP(100) * 256 + LixteenGetUiFontTenths();
    if (m_cachedDpiScale100 != dpiScaleKey)
    {
        m_cachedDpiScale100 = dpiScaleKey;
        m_cachedBestSize    = wxDefaultSize;
        m_cachedSegNaturalPx.clear();
    }
    if (m_cachedBestSize.x > 0 && m_cachedBestSize.y > 0)
    {
        return m_cachedBestSize;
    }

    if (m_flexibleWidth)
    {
        m_cachedBestSize = wxSize(FromDIP(m_flexMinWidthDip), FromDIP(LixteenScaleUiDip(m_heightDip)));
        return m_cachedBestSize;
    }

    const int count  = std::max(1, static_cast<int>(m_items.size()));
    const int minSeg = FromDIP(LixteenScaleUiDip(m_minSegWidthDip));
    int       maxSeg = minSeg;
    int       sumSeg = 0;

    wxInfoDC dc(const_cast<MacSegmentedControl*>(this));
    dc.SetFont(MakeUiFont(this, wxFONTWEIGHT_MEDIUM));

    m_cachedSegNaturalPx.clear();
    m_cachedSegNaturalPx.reserve(m_items.size());

    for (const auto& item : m_items)
    {
        const int hPadDip = (m_minSegWidthDip <= 36) ? 10 : 16;
        int w = FromDIP(LixteenScaleUiDip(hPadDip));
        if (item.icon != MacIconId::None)
        {
            w += FromDIP(LixteenScaleUiDip(15)) + FromDIP(5);
        }
        if (!item.label.IsEmpty())
        {
            int tw = 0;
            int th = 0;
            dc.GetTextExtent(item.label, &tw, &th);
            w += tw;
        }
        const int nat = std::max(minSeg, w);
        m_cachedSegNaturalPx.push_back(nat);
        maxSeg = std::max(maxSeg, nat);
        sumSeg += nat;
    }

    const int totalW = m_proportionalSegments ? (sumSeg + FromDIP(4)) : (maxSeg * count + FromDIP(4));
    m_cachedBestSize = wxSize(totalW, FromDIP(LixteenScaleUiDip(m_heightDip)));
    return m_cachedBestSize;
}

void MacSegmentedControl::computeSegmentLayout(int aTotalW,
                                               std::vector<double>& aOutX,
                                               std::vector<double>& aOutW) const
{
    const int count = static_cast<int>(m_items.size());
    aOutX.resize(static_cast<size_t>(count));
    aOutW.resize(static_cast<size_t>(count));
    if (count <= 0)
    {
        return;
    }

    const double inset  = static_cast<double>(FromDIP(2));
    const double availW = std::max(1.0, static_cast<double>(aTotalW) - 2.0 * inset);

    if (!m_proportionalSegments)
    {
        const double segW = availW / static_cast<double>(count);
        for (int i = 0; i < count; ++i)
        {
            aOutX[static_cast<size_t>(i)] = inset + segW * static_cast<double>(i);
            aOutW[static_cast<size_t>(i)] = segW;
        }
        return;
    }

    if (static_cast<int>(m_cachedSegNaturalPx.size()) != count)
    {
        (void)DoGetBestSize();
    }

    double sumNat = 0.0;
    for (int i = 0; i < count; ++i)
    {
        const int nat = (i < static_cast<int>(m_cachedSegNaturalPx.size()))
                            ? std::max(1, m_cachedSegNaturalPx[static_cast<size_t>(i)])
                            : 48;
        sumNat += static_cast<double>(nat);
    }
    if (sumNat <= 0.0)
    {
        sumNat = static_cast<double>(count);
    }

    double curX = inset;
    for (int i = 0; i < count; ++i)
    {
        const int nat = (i < static_cast<int>(m_cachedSegNaturalPx.size()))
                            ? std::max(1, m_cachedSegNaturalPx[static_cast<size_t>(i)])
                            : 48;
        const double w = (i == count - 1)
                             ? std::max(1.0, inset + availW - curX)
                             : (availW * static_cast<double>(nat) / sumNat);
        aOutX[static_cast<size_t>(i)] = curX;
        aOutW[static_cast<size_t>(i)] = w;
        curX += w;
    }
}

int MacSegmentedControl::hitTestSegment(const wxPoint& aPos) const
{
    const wxSize sz    = GetClientSize();
    const int    count = static_cast<int>(m_items.size());
    if (count <= 0 || sz.x <= 0 || sz.y <= 0 || !GetClientRect().Contains(aPos))
    {
        return -1;
    }
    std::vector<double> segX, segW;
    computeSegmentLayout(sz.x, segX, segW);
    const double px = static_cast<double>(aPos.x);
    for (int i = 0; i < count; ++i)
    {
        const double x0 = segX[static_cast<size_t>(i)];
        const double x1 = x0 + segW[static_cast<size_t>(i)];
        if ((i == 0 && px < x1) || (i == count - 1 && px >= x0) || (px >= x0 && px < x1))
        {
            return i;
        }
    }
    return -1;
}

void MacSegmentedControl::onPaint(wxPaintEvent&)
{
    wxPaintDC paintDc(this);
    const wxSize sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0 || m_items.empty())
    {
        return;
    }

    const MacThemePalette& pal      = GetMacPalette(m_darkTheme);
    const wxColour         parentBg = ResolveCornerSurfaceBg(this, pal, false, m_useParentBg);

    std::uint64_t key = 14695981039346656037ULL;
    MixHash64(key, PackColourRgba(parentBg));
    MixHash64(key, static_cast<std::uint64_t>(pal.mode));
    MixHash64(key, static_cast<std::uint64_t>(m_selectedIndex));
    MixHash64(key, static_cast<std::uint64_t>(m_hoverIndex));
    MixHash64(key, static_cast<std::uint64_t>(m_pressedIndex));
    MixHash64(key, IsEnabled() ? 1ULL : 0ULL);
    MixHash64(key, m_accentHighlight ? 1ULL : 0ULL);
    MixHash64(key, static_cast<std::uint64_t>(m_minSegWidthDip));
    MixHash64(key, static_cast<std::uint64_t>(m_heightDip));
    MixHash64(key, static_cast<std::uint64_t>(m_items.size()));
    MixHash64(key, PaintCacheScaleKey(this));
    MixHash64(key, static_cast<std::uint64_t>(LixteenGetUiFontTenths()));
    MixHash64(key, m_proportionalSegments ? 1ULL : 0ULL);

    for (const auto& s : m_paintCache)
    {
        if (s.valid && s.bmp.IsOk() && s.sz == sz && s.key == key)
        {
            paintDc.DrawBitmap(s.bmp, 0, 0, false);
            return;
        }
    }

    SegCacheSlot& slot = m_paintCache[m_nextCacheSlot];
    m_nextCacheSlot    = (m_nextCacheSlot + 1) % 4;
    if (!slot.valid || !slot.bmp.IsOk() || slot.sz != sz || slot.key != key)
    {
        slot.bmp = CreatePaintCacheBitmap(this, sz);
        if (!slot.bmp.IsOk())
        {
            return;
        }
        bool rendered = false;
        std::vector<CrispTextRun> textRuns;
        wxMemoryDC memDc(slot.bmp);
        memDc.SetBackground(wxBrush(parentBg));
        memDc.Clear();
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(memDc));
            if (gc)
            {
                rendered = true;
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

                const wxColour trackBg = pal.pillSlotBg;
                const bool eyeCare = pal.mode == LIXTEEN_THEME_MODE::EYECARE;
                const wxColour activeBg = eyeCare ? pal.accentBlue : wxColour(255, 218, 38);
                const wxColour activeInk = eyeCare ? *wxWHITE : wxColour(21, 21, 18);
                const double trackRad = FromDIP(m_heightDip <= 26 ? 6 : 8);
                const double thumbRad = FromDIP(m_heightDip <= 26 ? 4 : 6);
                gc->SetBrush(gc->CreateBrush(wxBrush(trackBg)));
                gc->SetPen(m_accentHighlight ? gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0))
                                             : wxNullGraphicsPen);
                gc->DrawRoundedRectangle(0.0, 0.0,
                                         static_cast<double>(sz.x),
                                         static_cast<double>(sz.y),
                                         trackRad);

                const int    count = static_cast<int>(m_items.size());
                const double inset = FromDIP(2);
                const double segH  = static_cast<double>(sz.y) - 2.0 * inset;
                std::vector<double> segXs, segWs;
                computeSegmentLayout(sz.x, segXs, segWs);

                // Subtle divider hairlines between unselected adjacent segments
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(pal.hairline, 1.0)));
                for (int i = 1; i < count; ++i)
                {
                    if (i == m_selectedIndex || (i - 1) == m_selectedIndex ||
                        i == m_hoverIndex || (i - 1) == m_hoverIndex)
                    {
                        continue;
                    }
                    const double sx = segXs[static_cast<size_t>(i)];
                    gc->StrokeLine(sx, FromDIP(7), sx, static_cast<double>(sz.y - FromDIP(7)));
                }

                const double iconSz     = FromDIP(LixteenScaleUiDip(15));
                const wxFont activeFont = LixteenScaleFontForMemoryDC(
                    this, memDc, MakeUiFont(this, wxFONTWEIGHT_MEDIUM));
                const wxFont normalFont = LixteenScaleFontForMemoryDC(
                    this, memDc, MakeUiFont(this, wxFONTWEIGHT_NORMAL));
                for (int i = 0; i < count; ++i)
                {
                    const double   rx      = segXs[static_cast<size_t>(i)];
                    const double   segW    = segWs[static_cast<size_t>(i)];
                    const bool     active  = (i == m_selectedIndex);
                    const bool     hover   = (i == m_hoverIndex && !active);
                    const wxColour textCol = (active && m_accentHighlight)
                                                 ? activeInk
                                                 : (active ? pal.textPrimary : (hover ? pal.textPrimary : pal.textToolbarIdle));
                    const wxColour iconCol = (active && m_accentHighlight)
                                                 ? activeInk
                                                 : (active ? pal.accentBlue : textCol);

                    if (active)
                    {
                        if (m_accentHighlight)
                        {
                            gc->SetBrush(gc->CreateBrush(wxBrush(activeBg)));
                            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(activeBg.ChangeLightness(92), 1.0)));
                            gc->DrawRoundedRectangle(rx + 0.5, inset + 0.3, segW - 1.0, segH - 0.8, thumbRad);
                        }
                        else
                        {
                            // Subtle 2-layer macOS Sequoia floating thumb micro-shadow
                            if (!pal.dark)
                            {
                                gc->SetBrush(gc->CreateBrush(wxBrush(wxColour(0, 0, 0, 22))));
                                gc->SetPen(*wxTRANSPARENT_PEN);
                                gc->DrawRoundedRectangle(rx + 0.5, inset + 1.3, segW - 1.0, segH - 0.8, thumbRad);
                            }
                            gc->SetBrush(gc->CreateBrush(wxBrush(pal.pillActiveBg)));
                            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                                pal.dark ? wxColour(255, 255, 255, 28) : wxColour(0, 0, 0, 14), 1.0)));
                            gc->DrawRoundedRectangle(rx + 0.5, inset + 0.3, segW - 1.0, segH - 0.8, thumbRad);
                        }
                    }
                    else if (hover)
                    {
                        gc->SetBrush(gc->CreateBrush(wxBrush(pal.btnHoverBg)));
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->DrawRoundedRectangle(rx + 1.0, inset + 1.0, segW - 2.0, segH - 2.0, thumbRad);
                    }

                    const auto&   item    = m_items[static_cast<size_t>(i)];
                    const wxFont& segFont = active ? activeFont : normalFont;
                    wxString     drawLbl = item.label;
                    double       tw      = 0.0;
                    double       th      = 0.0;
                    const double maxContentW = std::max(8.0, segW - FromDIP(6));
                    const double iconReserve = (item.icon != MacIconId::None)
                                                   ? (iconSz + (item.label.IsEmpty() ? 0.0 : FromDIP(5)))
                                                   : 0.0;
                    if (!drawLbl.IsEmpty())
                    {
                        int twI = 0;
                        int thI = 0;
                        memDc.SetFont(segFont);
                        memDc.GetTextExtent(drawLbl, &twI, &thI);
                        const double maxLblW = std::max(8.0, maxContentW - iconReserve);
                        if (static_cast<double>(twI) > maxLblW)
                        {
                            drawLbl = wxControl::Ellipsize(drawLbl, memDc, wxELLIPSIZE_END,
                                                           static_cast<int>(std::floor(maxLblW)));
                            memDc.GetTextExtent(drawLbl, &twI, &thI);
                        }
                        tw = static_cast<double>(twI);
                        th = static_cast<double>(thI);
                    }

                    const double contentW = tw + iconReserve;
                    double       cx       = rx + std::max(static_cast<double>(FromDIP(3)), (segW - contentW) * 0.5);
                    if (item.icon != MacIconId::None)
                    {
                        DrawMacVectorIcon(*gc, item.icon, cx, (static_cast<double>(sz.y) - iconSz) * 0.5,
                                          iconSz, iconCol, active ? 1.65 : 1.45);
                        cx += iconSz + FromDIP(5);
                    }
                    if (!drawLbl.IsEmpty())
                    {
                        textRuns.push_back({drawLbl, segFont, textCol,
                                            static_cast<int>(std::lround(cx)),
                                            static_cast<int>(std::lround((static_cast<double>(sz.y) - th) * 0.5))});
                    }
                }
            }
        }
        DrawCrispTextRuns(memDc, textRuns);
        memDc.SelectObject(wxNullBitmap);
        slot.sz    = sz;
        slot.key   = key;
        slot.valid = rendered;
        if (!rendered)
        {
            return;
        }
    }

    paintDc.DrawBitmap(slot.bmp, 0, 0, false);
}

void MacSegmentedControl::onMotion(wxMouseEvent& aEvt)
{
    const int hit = hitTestSegment(aEvt.GetPosition());
    if (hit != m_hoverIndex)
    {
        m_hoverIndex = hit;
        if (hit >= 0 && hit < static_cast<int>(m_items.size()))
        {
            SetToolTip(m_items[static_cast<size_t>(hit)].tooltip);
        }
        Refresh(false);
    }
}

void MacSegmentedControl::onLeave(wxMouseEvent&)
{
    if (m_hoverIndex != -1)
    {
        m_hoverIndex = -1;
        Refresh(false);
    }
}

void MacSegmentedControl::onLeftDown(wxMouseEvent& aEvt)
{
    if (IsBeingDeleted() || !IsEnabled())
    {
        return;
    }
    m_pressedIndex = hitTestSegment(aEvt.GetPosition());
    if (m_pressedIndex >= 0 && !HasCapture())
    {
        CaptureMouse();
    }
}

void MacSegmentedControl::onLeftUp(wxMouseEvent& aEvt)
{
    if (IsBeingDeleted())
    {
        return;
    }
    const int releaseIdx = hitTestSegment(aEvt.GetPosition());
    const int startIdx   = m_pressedIndex;
    m_pressedIndex       = -1;
    if (HasCapture())
    {
        ReleaseMouse();
    }

    if (startIdx >= 0 && releaseIdx == startIdx)
    {
        if (m_selectedIndex != releaseIdx)
        {
            m_selectedIndex = releaseIdx;
            Refresh(false);
        }
        if (m_onChanged)
        {
            auto cb = m_onChanged;
            cb(releaseIdx);
        }
    }
}

void MacSegmentedControl::onCaptureLost(wxMouseCaptureLostEvent&)
{
    m_pressedIndex = -1;
}

MacCardPanel::MacCardPanel(wxWindow* aParent, int aRadiusDip) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                wxTAB_TRAVERSAL | wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE | wxCLIP_CHILDREN),
        m_radiusDip(aRadiusDip)
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
    m_fillColour              = pal.subBarBg;
    m_borderColour            = pal.hairline;
    SetBackgroundColour(m_fillColour);
    Bind(wxEVT_PAINT, &MacCardPanel::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
}

void MacCardPanel::SetCardColours(const wxColour& aFill, const wxColour& aBorder)
{
    if (m_fillColour == aFill && m_borderColour == aBorder && GetBackgroundColour() == aFill)
    {
        return;
    }
    m_fillColour   = aFill;
    m_borderColour = aBorder;
    m_paintCache.valid = false;
    SetBackgroundColour(aFill);
    Refresh(false);
}

void MacCardPanel::SetRadiusDip(int aRadiusDip)
{
    if (m_radiusDip != aRadiusDip)
    {
        m_radiusDip        = std::max(2, aRadiusDip);
        m_paintCache.valid = false;
        Refresh(false);
    }
}

void MacCardPanel::onPaint(wxPaintEvent&)
{
    wxPaintDC paintDc(this);
    const wxSize sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }

    wxColour parentBg = m_fillColour;
    if (GetParent() && GetParent()->GetBackgroundColour().IsOk())
    {
        parentBg = GetParent()->GetBackgroundColour();
    }

    const int radPx     = std::max(2, FromDIP(m_radiusDip));
    const int patchSz   = radPx + 4;
    const int spriteMid = 8;
    const int refDim    = patchSz * 2 + spriteMid;
#ifdef __WXMSW__
    const bool use9Slice = (sz.x >= refDim && sz.y >= refDim);
#else
    (void)patchSz;
    (void)spriteMid;
    (void)refDim;
    const bool use9Slice = false;
#endif
    const wxSize cacheSz = use9Slice ? wxSize(refDim, refDim) : sz;

    std::uint64_t key = 14695981039346656037ULL;
    MixHash64(key, PackColourRgba(parentBg));
    MixHash64(key, PackColourRgba(m_fillColour));
    MixHash64(key, PackColourRgba(m_borderColour));
    MixHash64(key, static_cast<std::uint64_t>(radPx));
    MixHash64(key, PaintCacheScaleKey(this));
    MixHash64(key, use9Slice ? 1ULL : 0ULL);

    auto& slot = m_paintCache;
    if (!slot.valid || !slot.bmp.IsOk() || slot.sz != cacheSz || slot.key != key)
    {
        slot.bmp   = CreatePaintCacheBitmap(this, cacheSz);
        slot.valid = false;
        if (!slot.bmp.IsOk())
        {
            return;
        }
        bool rendered = false;
        wxMemoryDC memDc(slot.bmp);
        memDc.SetBackground(wxBrush(parentBg));
        memDc.Clear();
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(memDc));
            if (gc)
            {
                rendered = true;
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

                const double rad = std::min(static_cast<double>(radPx),
                                            std::min(cacheSz.x, cacheSz.y) * 0.5);
                const bool isDarkCard = (0.299 * m_fillColour.Red() + 0.587 * m_fillColour.Green() +
                                         0.114 * m_fillColour.Blue()) < 128.0;
                if (!isDarkCard && cacheSz.y > 6)
                {
                    gc->SetBrush(*wxTRANSPARENT_BRUSH);
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(wxColour(0, 0, 0, 14), 1.0)));
                    gc->DrawRoundedRectangle(0.5, 1.35,
                                             static_cast<double>(cacheSz.x) - 1.0,
                                             static_cast<double>(cacheSz.y) - 1.5,
                                             rad);
                }
                gc->SetBrush(gc->CreateBrush(wxBrush(m_fillColour)));
                if (m_borderColour.IsOk())
                {
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_borderColour, 1.0)));
                }
                else
                {
                    gc->SetPen(*wxTRANSPARENT_PEN);
                }
                gc->DrawRoundedRectangle(0.5, 0.5,
                                         static_cast<double>(cacheSz.x) - 1.0,
                                         static_cast<double>(cacheSz.y) - (isDarkCard ? 1.0 : 1.5),
                                         rad);
                if (isDarkCard)
                {
                    gc->SetBrush(*wxTRANSPARENT_BRUSH);
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(wxColour(255, 255, 255, 16), 1.0)));
                    gc->DrawRoundedRectangle(1.0, 1.0,
                                             std::max(1.0, static_cast<double>(cacheSz.x) - 2.0),
                                             std::max(1.0, static_cast<double>(cacheSz.y) - 2.0),
                                             std::max(2.0, rad - 0.5));
                }
            }
        }
        memDc.SelectObject(wxNullBitmap);
        slot.sz    = cacheSz;
        slot.key   = key;
        slot.valid = rendered;
        if (!rendered)
        {
            paintDc.SetBrush(wxBrush(m_fillColour));
            paintDc.SetPen(m_borderColour.IsOk() ? wxPen(m_borderColour, 1) : *wxTRANSPARENT_PEN);
            const int rad = std::min(radPx, std::min(sz.x, sz.y) / 2);
            paintDc.DrawRoundedRectangle(0, 0, sz.x, sz.y, rad);
            return;
        }
    }

    if (!use9Slice)
    {
        paintDc.DrawBitmap(slot.bmp, 0, 0, false);
        return;
    }

#ifdef __WXMSW__
    // Zero-allocation 9-slice hardware GDI composition during live resize (0 GDI+ calls, 0 DDB allocs!):
    wxMemoryDC srcMemDc(slot.bmp);
    HDC        srcHdc = static_cast<HDC>(srcMemDc.GetHDC());
    HDC        dstHdc = static_cast<HDC>(paintDc.GetHDC());
    if (srcHdc && dstHdc)
    {
        struct ThreadCardScratch
        {
            HDC     dc  = nullptr;
            HBITMAP bmp = nullptr;
            int     w   = 0;
            int     h   = 0;
            ~ThreadCardScratch()
            {
                if (bmp) ::DeleteObject(bmp);
                if (dc) ::DeleteDC(dc);
            }
        };
        thread_local ThreadCardScratch tl_scratch;
        if (!tl_scratch.dc)
        {
            tl_scratch.dc = ::CreateCompatibleDC(dstHdc);
        }
        if (tl_scratch.dc && (!tl_scratch.bmp || tl_scratch.w < sz.x || tl_scratch.h < sz.y))
        {
            const int capW = std::max(tl_scratch.w, (sz.x + 255) & ~255);
            const int capH = std::max(tl_scratch.h, (sz.y + 127) & ~127);
            if (tl_scratch.bmp)
            {
                ::DeleteObject(tl_scratch.bmp);
                tl_scratch.bmp = nullptr;
            }
            tl_scratch.bmp = ::CreateCompatibleBitmap(dstHdc, capW, capH);
            tl_scratch.w   = tl_scratch.bmp ? capW : 0;
            tl_scratch.h   = tl_scratch.bmp ? capH : 0;
        }

        HDC     outHdc = (tl_scratch.dc && tl_scratch.bmp) ? tl_scratch.dc : dstHdc;
        HGDIOBJ oldBmp = (outHdc == tl_scratch.dc) ? ::SelectObject(tl_scratch.dc, tl_scratch.bmp) : nullptr;
        const int prevStretch = ::SetStretchBltMode(outHdc, COLORONCOLOR);

        const int midW = sz.x - patchSz * 2;
        const int midH = sz.y - patchSz * 2;

        // 4 anti-aliased corners
        ::BitBlt(outHdc, 0, 0, patchSz, patchSz, srcHdc, 0, 0, SRCCOPY);
        ::BitBlt(outHdc, sz.x - patchSz, 0, patchSz, patchSz, srcHdc, refDim - patchSz, 0, SRCCOPY);
        ::BitBlt(outHdc, 0, sz.y - patchSz, patchSz, patchSz, srcHdc, 0, refDim - patchSz, SRCCOPY);
        ::BitBlt(outHdc, sz.x - patchSz, sz.y - patchSz, patchSz, patchSz,
                 srcHdc, refDim - patchSz, refDim - patchSz, SRCCOPY);

        // 4 crisp edge strips (preserving exact border, drop lip, and inner highlight)
        if (midW > 0)
        {
            ::StretchBlt(outHdc, patchSz, 0, midW, patchSz,
                         srcHdc, patchSz, 0, spriteMid, patchSz, SRCCOPY);
            ::StretchBlt(outHdc, patchSz, sz.y - patchSz, midW, patchSz,
                         srcHdc, patchSz, refDim - patchSz, spriteMid, patchSz, SRCCOPY);
        }
        if (midH > 0)
        {
            ::StretchBlt(outHdc, 0, patchSz, patchSz, midH,
                         srcHdc, 0, patchSz, patchSz, spriteMid, SRCCOPY);
            ::StretchBlt(outHdc, sz.x - patchSz, patchSz, patchSz, midH,
                         srcHdc, refDim - patchSz, patchSz, patchSz, spriteMid, SRCCOPY);
        }

        // Solid interior center
        if (midW > 0 && midH > 0)
        {
            static COLORREF s_fillRef   = CLR_INVALID;
            static HBRUSH   s_fillBrush = nullptr;
            const COLORREF  wantRef     = RGB(m_fillColour.Red(), m_fillColour.Green(), m_fillColour.Blue());
            if (!s_fillBrush || s_fillRef != wantRef)
            {
                if (s_fillBrush) ::DeleteObject(s_fillBrush);
                s_fillBrush = ::CreateSolidBrush(wantRef);
                s_fillRef   = wantRef;
            }
            RECT centerRc{patchSz, patchSz, sz.x - patchSz, sz.y - patchSz};
            ::FillRect(outHdc, &centerRc, s_fillBrush);
        }

        ::SetStretchBltMode(outHdc, prevStretch);
        if (outHdc == tl_scratch.dc)
        {
            ::BitBlt(dstHdc, 0, 0, sz.x, sz.y, tl_scratch.dc, 0, 0, SRCCOPY);
            if (oldBmp) ::SelectObject(tl_scratch.dc, oldBmp);
        }
        srcMemDc.SelectObject(wxNullBitmap);
        return;
    }
#endif
    paintDc.DrawBitmap(slot.bmp, 0, 0, false);
}

MacStatusBadge::MacStatusBadge(wxWindow* aParent,
                               const wxString& aText,
                               MacBadgeTone aTone,
                               bool aShowDot) :
        wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
        m_text(aText),
        m_tone(aTone),
        m_showDot(aShowDot),
        m_darkTheme(LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::DARK)
{
    SetName(wxS("LixteenSkipTheme"));
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetFont(MakeUiFont(aParent, wxFONTWEIGHT_BOLD));
    Bind(wxEVT_PAINT, &MacStatusBadge::onPaint, this);
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt)
    {
        aEvt.Skip();
        HandleDpiChanged();
    });
}

void MacStatusBadge::HandleDpiChanged()
{
    for (auto& slot : m_paintCache)
    {
        slot.valid = false;
    }
    InvalidateBestSize();
    Refresh(false);
}

void MacStatusBadge::SetBadge(const wxString& aText, MacBadgeTone aTone, bool aShowDot)
{
    if (m_text != aText || m_tone != aTone || m_showDot != aShowDot)
    {
        m_text                = aText;
        m_tone                = aTone;
        m_showDot             = aShowDot;
        m_paintCache[0].valid = false;
        m_paintCache[1].valid = false;
        m_paintCache[2].valid = false;
        InvalidateBestSize();
        Refresh(false);
    }
}

void MacStatusBadge::SetLabel(const wxString& aLabel)
{
    if (m_text != aLabel)
    {
        wxControl::SetLabel(aLabel);
        SetBadge(aLabel, m_tone, m_showDot);
    }
}

void MacStatusBadge::SetFontDeltaPt(int aDeltaPt)
{
    if (m_fontDeltaPt != aDeltaPt)
    {
        m_fontDeltaPt = aDeltaPt;
        for (auto& slot : m_paintCache) slot.valid = false;
        InvalidateBestSize();
        Refresh();
    }
}

void MacStatusBadge::ApplyTheme(bool aDark)
{
    if (m_darkTheme != aDark)
    {
        m_darkTheme = aDark;
    }
    Refresh();
}

wxSize MacStatusBadge::DoGetBestSize() const
{
    const int h = FromDIP(LixteenScaleUiDip(m_fontDeltaPt > 0 ? 28 : 25));
    int       w = FromDIP(LixteenScaleUiDip(22));
    if (m_showDot)
    {
        w += FromDIP(5) + FromDIP(5);
    }
    if (!m_text.IsEmpty())
    {
        wxInfoDC dc(const_cast<MacStatusBadge*>(this));
        dc.SetFont(MakeUiFont(this, wxFONTWEIGHT_MEDIUM, m_fontDeltaPt));
        int tw = 0;
        int th = 0;
        dc.GetTextExtent(m_text, &tw, &th);
        w += tw + FromDIP(6);
    }
    return wxSize(std::max(w, h), h);
}

void MacStatusBadge::onPaint(wxPaintEvent&)
{
    wxPaintDC paintDc(this);
    const wxSize sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }

    const MacThemePalette pal      = GetMacPalette(m_darkTheme);
    const wxColour        parentBg = ResolveCornerSurfaceBg(this, pal, false, true);

    std::uint64_t key = 14695981039346656037ULL;
    MixHash64(key, PackColourRgba(parentBg));
    MixHash64(key, static_cast<std::uint64_t>(pal.mode));
    MixHash64(key, static_cast<std::uint64_t>(m_tone));
    MixHash64(key, m_showDot ? 1ULL : 0ULL);
    MixHash64(key, static_cast<std::uint64_t>(m_fontDeltaPt + 32));
    MixHash64(key, PaintCacheScaleKey(this));
    MixHash64(key, static_cast<std::uint64_t>(LixteenGetUiFontTenths()));

    const size_t    modeIdx = static_cast<size_t>(pal.mode) < 3 ? static_cast<size_t>(pal.mode) : 0;
    BadgeCacheSlot& slot    = m_paintCache[modeIdx];
    if (!slot.valid || !slot.bmp.IsOk() || slot.sz != sz || slot.key != key)
    {
        slot.bmp = CreatePaintCacheBitmap(this, sz);
        if (!slot.bmp.IsOk())
        {
            return;
        }
        bool rendered = false;
        std::vector<CrispTextRun> textRuns;
        wxMemoryDC memDc(slot.bmp);
        memDc.SetBackground(wxBrush(parentBg));
        memDc.Clear();
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::CreateFromUnknownDC(memDc));
            if (gc)
            {
                rendered = true;
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

                wxColour fillCol;
                wxColour borderCol;
                wxColour fgCol;
                wxColour dotCol;

                switch (m_tone)
                {
                    case MacBadgeTone::Success:
                        fillCol   = pal.accentGreenSoftBg;
                        fgCol     = pal.accentGreenSoftFg;
                        dotCol    = pal.accentGreen;
                        borderCol = BlendCol(fillCol, dotCol, 0.24);
                        break;
                    case MacBadgeTone::Warning:
                        fillCol   = pal.accentAmberSoftBg;
                        fgCol     = pal.accentAmberSoftFg;
                        dotCol    = pal.accentAmber;
                        borderCol = BlendCol(fillCol, dotCol, 0.26);
                        break;
                    case MacBadgeTone::Danger:
                        fillCol   = pal.accentRedSoftBg;
                        fgCol     = pal.accentRedSoftFg;
                        dotCol    = pal.accentRed;
                        borderCol = BlendCol(fillCol, dotCol, 0.26);
                        break;
                    case MacBadgeTone::Accent:
                        fillCol   = pal.accentBlueSoftBg;
                        fgCol     = pal.accentBlueSoftFg;
                        dotCol    = pal.accentBlue;
                        borderCol = BlendCol(fillCol, dotCol, 0.24);
                        break;
                    case MacBadgeTone::Neutral:
                    default:
                        fillCol   = pal.pillSlotBg;
                        borderCol = pal.hairline;
                        fgCol     = pal.textToolbarIdle;
                        dotCol    = pal.textSecondary;
                        break;
                }

                const double rad = std::max(4.0, (static_cast<double>(sz.y) - 2.0) * 0.5);
                gc->SetBrush(gc->CreateBrush(wxBrush(fillCol)));
                gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(borderCol, 1.0)));
                gc->DrawRoundedRectangle(0.5, 0.5,
                                         static_cast<double>(sz.x) - 1.5,
                                         static_cast<double>(sz.y) - 1.5,
                                         rad);

                wxFont badgeFont;
                int    twI = 0;
                int    thI = 0;
                if (!m_text.IsEmpty())
                {
                    badgeFont = LixteenScaleFontForMemoryDC(
                        this, memDc, MakeUiFont(this, wxFONTWEIGHT_MEDIUM, m_fontDeltaPt));
                    memDc.SetFont(badgeFont);
                    memDc.GetTextExtent(m_text, &twI, &thI);
                }

                const double dotD   = m_showDot ? static_cast<double>(FromDIP(5)) : 0.0;
                const double dotGap = (m_showDot && !m_text.IsEmpty()) ? static_cast<double>(FromDIP(5)) : 0.0;
                const double totalW = dotD + dotGap + static_cast<double>(twI);
                double       x      = std::max(static_cast<double>(FromDIP(8)),
                                               (static_cast<double>(sz.x) - totalW) * 0.5);
                if (m_showDot)
                {
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->SetBrush(gc->CreateBrush(wxBrush(dotCol)));
                    gc->DrawEllipse(x, (static_cast<double>(sz.y) - dotD) * 0.5, dotD, dotD);
                    x += dotD + dotGap;
                }

                if (!m_text.IsEmpty())
                {
                    textRuns.push_back({m_text, badgeFont, fgCol,
                                        static_cast<int>(std::lround(x)),
                                        static_cast<int>(std::lround((static_cast<double>(sz.y) - thI) * 0.5))});
                }
            }
        }
        DrawCrispTextRuns(memDc, textRuns);
        memDc.SelectObject(wxNullBitmap);
        slot.sz    = sz;
        slot.key   = key;
        slot.valid = rendered;
        if (!rendered)
        {
            return;
        }
    }

    paintDc.DrawBitmap(slot.bmp, 0, 0, false);
}

wxVector<wxBitmapBundle> CreateMacProjectTreeImages(int aBaseSizePx, bool aDark)
{
    enum class TreeBadgeTone
    {
        Brand = 0,
        Schematic,
        Pcb,
        Folder,
        Library,
        FabAmber,
        DocBlue,
        DocRed,
        DocSlate,
        RuleIndigo
    };

    struct TreeSlotSpec
    {
        TreeBadgeTone tone = TreeBadgeTone::DocSlate;
        MacIconId     icon = MacIconId::DocumentSheet;
    };

    // Must match PROJECT_TREE / TREE_FILE_TYPE exact 31-slot ordering (0..30)
    const TreeSlotSpec slots[31] = {
        {TreeBadgeTone::Brand, MacIconId::None},               // 0:  TREE_LEGACY_PROJECT
        {TreeBadgeTone::Brand, MacIconId::None},               // 1:  TREE_JSON_PROJECT
        {TreeBadgeTone::Schematic, MacIconId::Schematic},      // 2:  TREE_LEGACY_SCHEMATIC
        {TreeBadgeTone::Schematic, MacIconId::Schematic},      // 3:  TREE_SEXPR_SCHEMATIC
        {TreeBadgeTone::Pcb, MacIconId::PcbBoard},             // 4:  TREE_LEGACY_PCB
        {TreeBadgeTone::Pcb, MacIconId::PcbBoard},             // 5:  TREE_SEXPR_PCB
        {TreeBadgeTone::FabAmber, MacIconId::LayersStack},     // 6:  TREE_GERBER
        {TreeBadgeTone::FabAmber, MacIconId::FabPackage},      // 7:  TREE_GERBER_JOB_FILE
        {TreeBadgeTone::DocBlue, MacIconId::DocumentSheet},    // 8:  TREE_HTML
        {TreeBadgeTone::DocRed, MacIconId::DocumentSheet},     // 9:  TREE_PDF
        {TreeBadgeTone::DocSlate, MacIconId::TextLabel},       // 10: TREE_TXT
        {TreeBadgeTone::DocSlate, MacIconId::TextLabel},       // 11: TREE_MD
        {TreeBadgeTone::Schematic, MacIconId::NetLabel},       // 12: TREE_NET
        {TreeBadgeTone::RuleIndigo, MacIconId::QuickSemicon},  // 13: TREE_NET_SPICE
        {TreeBadgeTone::DocSlate, MacIconId::DocumentSheet},   // 14: TREE_UNKNOWN
        {TreeBadgeTone::Folder, MacIconId::OpenFolder},        // 15: TREE_DIRECTORY
        {TreeBadgeTone::RuleIndigo, MacIconId::CrossProbe},    // 16: TREE_CMP_LINK
        {TreeBadgeTone::DocBlue, MacIconId::RuleCheck},        // 17: TREE_REPORT
        {TreeBadgeTone::FabAmber, MacIconId::FabPackage},      // 18: TREE_POS
        {TreeBadgeTone::FabAmber, MacIconId::PlaceVia},        // 19: TREE_DRILL
        {TreeBadgeTone::FabAmber, MacIconId::PlaceVia},        // 20: TREE_DRILL_NC
        {TreeBadgeTone::FabAmber, MacIconId::PlaceVia},        // 21: TREE_DRILL_XNC
        {TreeBadgeTone::RuleIndigo, MacIconId::GraphicShapes}, // 22: TREE_SVG
        {TreeBadgeTone::Pcb, MacIconId::GridUnit},             // 23: TREE_CSV
        {TreeBadgeTone::DocSlate, MacIconId::SubSheet},        // 24: TREE_PAGE_LAYOUT_DESCR
        {TreeBadgeTone::Library, MacIconId::QuickConnector},   // 25: TREE_FOOTPRINT_FILE
        {TreeBadgeTone::Library, MacIconId::PlaceComponent},   // 26: TREE_SCHEMATIC_LIBFILE
        {TreeBadgeTone::Library, MacIconId::PlaceComponent},   // 27: TREE_SEXPR_SYMBOL_LIB_FILE
        {TreeBadgeTone::RuleIndigo, MacIconId::DesignRules},   // 28: TREE_DESIGN_RULES
        {TreeBadgeTone::FabAmber, MacIconId::FabPackage},      // 29: TREE_ZIP_ARCHIVE
        {TreeBadgeTone::RuleIndigo, MacIconId::Properties},    // 30: TREE_JOBSET_FILE
    };

    const MacThemePalette activePal = GetMacPalette(aDark);
    const bool            isEyeCare = (activePal.mode == LIXTEEN_THEME_MODE::EYECARE);

    auto toneColors = [&](TreeBadgeTone tone, wxColour& outFill, wxColour& outEdge, wxColour& outFg)
    {
        switch (tone)
        {
            case TreeBadgeTone::Schematic:
                outFill = activePal.accentBlueSoftBg;
                outEdge = BlendCol(activePal.surfaceBg, activePal.accentBlue, 0.35);
                outFg   = activePal.accentBlueSoftFg;
                break;
            case TreeBadgeTone::Pcb:
                outFill = activePal.accentTealSoftBg;
                outEdge = BlendCol(activePal.surfaceBg, activePal.accentTeal, 0.32);
                outFg   = activePal.accentTealSoftFg;
                break;
            case TreeBadgeTone::Folder:
            case TreeBadgeTone::Library:
            case TreeBadgeTone::FabAmber:
            case TreeBadgeTone::DocBlue:
            case TreeBadgeTone::DocRed:
            case TreeBadgeTone::RuleIndigo:
            case TreeBadgeTone::DocSlate:
            case TreeBadgeTone::Brand:
            default:
                outFill = activePal.pillSlotBg;
                outEdge = activePal.hairline;
                outFg   = activePal.textToolbarIdle;
                break;
        }
        if (isEyeCare)
        {
            outFill = BlendCol(outFill, activePal.surfaceBg, 0.22);
        }
    };

    wxVector<wxBitmapBundle> result;
    result.reserve(31);

    for (size_t i = 0; i < 31; ++i)
    {
        const TreeSlotSpec& spec = slots[i];
        wxVector<wxBitmap>  bmps;
        for (double scale : {1.0, 1.25, 1.5, 1.75, 2.0, 3.0})
        {
            const int canvasPx = std::max(
                16, static_cast<int>(std::lround(static_cast<double>(aBaseSizePx + 2) * scale)));

            if (spec.tone == TreeBadgeTone::Brand)
            {
                bmps.push_back(RenderLixteenBrandBitmap(canvasPx));
                continue;
            }

            wxImage img(canvasPx, canvasPx, true);
            img.InitAlpha();
            if (unsigned char* alpha = img.GetAlpha())
            {
                std::memset(alpha, 0, static_cast<size_t>(canvasPx) * static_cast<size_t>(canvasPx));
            }

            {
                std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(img));
                if (gc)
                {
                    gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                    wxColour fillCol;
                    wxColour edgeCol;
                    wxColour fgCol;
                    toneColors(spec.tone, fillCol, edgeCol, fgCol);

                    const double pad = 1.0 * scale;
                    const double box = static_cast<double>(canvasPx) - 2.0 * pad;
                    const double rad = box * 0.24;

                    gc->SetBrush(gc->CreateBrush(wxBrush(fillCol)));
                    gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(edgeCol, std::max(1.0, 0.9 * scale))));
                    gc->DrawRoundedRectangle(pad + 0.5, pad + 0.5, box - 1.0, box - 1.0, rad);

                    const double glyphSz = box * 0.68;
                    const double glyphXY = pad + (box - glyphSz) * 0.5;
                    DrawMacVectorIcon(*gc, spec.icon, glyphXY, glyphXY, glyphSz, fgCol,
                                      std::max(1.2, 1.45 * scale));
                }
            }

            bmps.push_back(wxBitmap(img, 32));
        }
        result.push_back(wxBitmapBundle::FromBitmaps(bmps));
    }

    return result;
}

MacVerticalDivider::MacVerticalDivider(wxWindow* aParent, int aHeightDip) :
        wxControl(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
        m_heightDip(aHeightDip),
        m_darkTheme(LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::DARK)
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    Bind(wxEVT_PAINT, &MacVerticalDivider::onPaint, this);
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt)
    {
        aEvt.Skip();
        HandleDpiChanged();
    });
}

void MacVerticalDivider::HandleDpiChanged()
{
    InvalidateBestSize();
    Refresh(false);
}

void MacVerticalDivider::SetOnSubBar(bool aSubBar)
{
    if (m_onSubBar != aSubBar)
    {
        m_onSubBar = aSubBar;
        Refresh();
    }
}

void MacVerticalDivider::ApplyTheme(bool aDark)
{
    m_darkTheme = aDark;
    Refresh();
}

wxSize MacVerticalDivider::DoGetBestSize() const
{
    return wxSize(FromDIP(7), FromDIP(m_heightDip));
}

void MacVerticalDivider::onPaint(wxPaintEvent&)
{
    wxAutoBufferedPaintDC dc(this);
    const wxSize          sz = GetClientSize();
    if (sz.x <= 0 || sz.y <= 0)
    {
        return;
    }

    const MacThemePalette pal = GetMacPalette(m_darkTheme);
    dc.SetBackground(wxBrush(m_onSubBar ? pal.subBarBg : pal.chromeBg));
    dc.Clear();

    dc.SetPen(wxPen(pal.hairline, 1));
    const int x = sz.x / 2;
    dc.DrawLine(x, FromDIP(2), x, std::max(FromDIP(3), sz.y - FromDIP(2)));
}

void ApplyMacWindowTitlebarTheme(wxWindow* aTopLevel, bool aDark)
{
    LixteenSetActiveThemeMode(ResolveModeFromBool(aDark));
    LixteenApplyWindowChromeTheme(aTopLevel);
}

void SyncWindowSubtreeExplorerTheme(wxWindow* aRoot, bool aDark)
{
    LixteenSetActiveThemeMode(ResolveModeFromBool(aDark));
    LixteenSyncMswControlSubtree(aRoot);
}

#if defined(__WXMSW__) && wxCHECK_VERSION(3, 3, 0)
namespace
{

class LixteenDarkModeSettings final : public wxDarkModeSettings
{
public:
    explicit LixteenDarkModeSettings(bool aInitialDark)
    {
        SetMacRuntimeDarkTheme(aInitialDark);
    }

    wxColour GetColour(wxSystemColour aIndex) override
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        switch (aIndex)
        {
            case wxSYS_COLOUR_WINDOW:
            case wxSYS_COLOUR_LISTBOX:
                return pal.surfaceBg;
            case wxSYS_COLOUR_BTNFACE:
            case wxSYS_COLOUR_MENU:
            case wxSYS_COLOUR_MENUBAR:
            case wxSYS_COLOUR_SCROLLBAR:
            case wxSYS_COLOUR_ACTIVECAPTION:
                return pal.chromeBg;
            case wxSYS_COLOUR_APPWORKSPACE:
            case wxSYS_COLOUR_INACTIVECAPTION:
                return pal.subBarBg;
            case wxSYS_COLOUR_3DLIGHT:
            case wxSYS_COLOUR_BTNHIGHLIGHT:
                return pal.pillSlotBg;
            case wxSYS_COLOUR_BTNSHADOW:
            case wxSYS_COLOUR_ACTIVEBORDER:
            case wxSYS_COLOUR_INACTIVEBORDER:
            case wxSYS_COLOUR_WINDOWFRAME:
            case wxSYS_COLOUR_3DDKSHADOW:
            case wxSYS_COLOUR_GRIDLINES:
                return pal.hairline;
            case wxSYS_COLOUR_WINDOWTEXT:
            case wxSYS_COLOUR_BTNTEXT:
            case wxSYS_COLOUR_LISTBOXTEXT:
            case wxSYS_COLOUR_CAPTIONTEXT:
            case wxSYS_COLOUR_MENUTEXT:
                return pal.textPrimary;
            case wxSYS_COLOUR_GRAYTEXT:
            case wxSYS_COLOUR_INACTIVECAPTIONTEXT:
                return pal.textSecondary;
            case wxSYS_COLOUR_HIGHLIGHT:
            case wxSYS_COLOUR_LISTBOXHIGHLIGHT:
            case wxSYS_COLOUR_HOTLIGHT:
                return pal.accentBlue;
            case wxSYS_COLOUR_MENUHILIGHT:
                return pal.accentBlueSoftBg;
            case wxSYS_COLOUR_HIGHLIGHTTEXT:
            case wxSYS_COLOUR_LISTBOXHIGHLIGHTTEXT:
                return *wxWHITE;
            case wxSYS_COLOUR_INFOBK:
                return pal.accentAmberSoftBg;
            case wxSYS_COLOUR_INFOTEXT:
                return pal.textPrimary;
            default:
            {
                const int rawIdx = static_cast<int>(aIndex);
                if (rawIdx >= 0 && rawIdx <= COLOR_MENUBAR)
                {
                    const DWORD rgb = ::GetSysColor(rawIdx);
                    return wxColour(GetRValue(rgb), GetGValue(rgb), GetBValue(rgb));
                }
                return pal.chromeBg;
            }
        }
    }

    wxColour GetMenuColour(wxMenuColour aWhich) override
    {
        const LIXTEEN_UI_PALETTE& pal = LixteenGetActiveUiPalette();
        switch (aWhich)
        {
            case wxMenuColour::StandardFg:
                return pal.textPrimary;
            case wxMenuColour::StandardBg:
                return pal.chromeBg;
            case wxMenuColour::DisabledFg:
                return pal.textSecondary;
            case wxMenuColour::HotBg:
                return pal.accentBlueSoftBg;
        }
        return wxDarkModeSettings::GetMenuColour(aWhich);
    }

    wxPen GetBorderPen() override
    {
        return wxPen(LixteenGetActiveUiPalette().hairline, 1);
    }
};

}  // namespace

wxDarkModeSettings* CreateLixteenDarkModeSettings(bool aInitialDark)
{
    return new LixteenDarkModeSettings(aInitialDark);
}
#endif

void FitAndClampDialogToDisplay(wxTopLevelWindow* aDlg,
                                const wxSize& aPreferredDip,
                                const wxSize& aMinDip)
{
    if (!aDlg)
    {
        return;
    }

    // All Sequoia dialogs routed through FitAndClampDialogToDisplay already apply their own
    // custom MacCardPanel/palette hierarchy; mark them so LixteenGlobalThemeEventFilter does not
    // run a redundant 24-RTTI-per-widget LixteenApplyRecursiveDialogTheme pass on Show().
    if (aDlg->GetName() == wxS("dialog") || aDlg->GetName().IsEmpty())
    {
        aDlg->SetName(wxS("LixteenCustomStyledDialog"));
    }

    int dIdx = wxDisplay::GetFromWindow(aDlg->GetParent() ? aDlg->GetParent() : aDlg);
    if (dIdx < 0)
    {
        dIdx = 0;
    }
    wxDisplay disp(static_cast<unsigned>(dIdx));
    wxRect    work = disp.GetClientArea();
    if (work.width <= 0 || work.height <= 0)
    {
        work = disp.GetGeometry();
    }
    if (work.width <= 0 || work.height <= 0)
    {
        work = wxRect(0, 0, aDlg->FromDIP(1280), aDlg->FromDIP(760));
    }

    const int marginX = aDlg->FromDIP(28);
    const int marginY = aDlg->FromDIP(32);
    const int maxW    = std::max(380, work.width - marginX);
    const int maxH    = std::max(320, work.height - marginY);

    const wxSize minPx(std::min(aDlg->FromDIP(aMinDip.x), maxW),
                       std::min(aDlg->FromDIP(aMinDip.y), maxH));
    aDlg->SetMinSize(minPx);
    const wxSize bestSz = aDlg->GetBestSize();

    const int prefW   = std::max(aDlg->FromDIP(aPreferredDip.x), bestSz.x);
    const int prefH   = std::max(aDlg->FromDIP(aPreferredDip.y), bestSz.y);
    const int targetW = std::clamp(prefW, minPx.x, maxW);
    const int targetH = std::clamp(prefH, minPx.y, maxH);

    wxPoint pos(work.x + (work.width - targetW) / 2,
                work.y + (work.height - targetH) / 2);
    if (wxWindow* parent = aDlg->GetParent(); parent && parent->IsShown())
    {
        const wxRect pr = parent->GetScreenRect();
        if (pr.width > 0 && pr.height > 0)
        {
            pos.x = pr.x + (pr.width - targetW) / 2;
            pos.y = pr.y + (pr.height - targetH) / 2;
        }
    }
    if (pos.x + targetW > work.x + work.width)
        pos.x = work.x + work.width - targetW;
    if (pos.y + targetH > work.y + work.height)
        pos.y = work.y + work.height - targetH;
    if (pos.x < work.x)
        pos.x = work.x;
    if (pos.y < work.y)
        pos.y = work.y;

    // Single SetSize(x, y, w, h) + single Layout() instead of 3 separate Layout/SetSize/SetPosition cascades!
    aDlg->SetSize(pos.x, pos.y, targetW, targetH);
    aDlg->Layout();
}

MacDropdownButton::MacDropdownButton(wxWindow* aParent,
                                     bool      aDark,
                                     int       aHeightDip)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxSize(-1, aHeightDip), wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
    , m_mode(ResolveModeFromBool(aDark))
    , m_heightDip(aHeightDip)
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(FromDIP(wxSize(68, m_heightDip)));
    SetCursor(wxCursor(wxCURSOR_HAND));
    Bind(wxEVT_PAINT, &MacDropdownButton::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) {
        m_hover = true;
        Refresh(false);
    });
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
        m_hover = false;
        Refresh(false);
    });
    Bind(wxEVT_LEFT_DOWN, &MacDropdownButton::onClick, this);
}

void MacDropdownButton::SetOptions(const std::vector<MacDropdownOption>& aOptions)
{
    m_options = aOptions;
    if (m_selected >= static_cast<int>(m_options.size()))
    {
        m_selected = m_options.empty() ? wxNOT_FOUND : 0;
    }
    Refresh(false);
}

void MacDropdownButton::Clear()
{
    m_options.clear();
    m_selected = wxNOT_FOUND;
    Refresh(false);
}

int MacDropdownButton::Append(const wxString& aLabel, const wxColour& aSwatch)
{
    m_options.push_back({aLabel, aSwatch});
    Refresh(false);
    return static_cast<int>(m_options.size()) - 1;
}

int MacDropdownButton::FindString(const wxString& aLabel) const
{
    for (size_t i = 0; i < m_options.size(); ++i)
    {
        if (m_options[i].label == aLabel)
        {
            return static_cast<int>(i);
        }
    }
    return wxNOT_FOUND;
}

void MacDropdownButton::SetSelection(int aIdx)
{
    if (aIdx < 0 || aIdx >= static_cast<int>(m_options.size()))
    {
        m_selected = wxNOT_FOUND;
    }
    else
    {
        m_selected = aIdx;
    }
    Refresh(false);
}

wxString MacDropdownButton::GetStringSelection() const
{
    if (m_selected >= 0 && m_selected < static_cast<int>(m_options.size()))
    {
        return m_options[static_cast<size_t>(m_selected)].label;
    }
    return wxEmptyString;
}

void MacDropdownButton::ApplyTheme(bool aDark)
{
    ApplyMode(ResolveModeFromBool(aDark));
}

void MacDropdownButton::ApplyMode(LIXTEEN_THEME_MODE aMode)
{
    m_mode = aMode;
    Refresh(false);
}

void MacDropdownButton::onClick(wxMouseEvent&)
{
    if (m_options.empty())
    {
        return;
    }
    std::vector<LixteenMenuEntry> entries;
    entries.reserve(m_options.size());
    for (size_t i = 0; i < m_options.size(); ++i)
    {
        LixteenMenuEntry e;
        e.kind        = LixteenMenuEntry::Kind::Action;
        e.label       = m_options[i].label;
        e.swatchColor = m_options[i].swatchColor;
        e.checkable   = true;
        e.radio       = true;
        e.checked     = (static_cast<int>(i) == m_selected);
        const int idx = static_cast<int>(i);
        e.action      = [this, idx]() {
            if (m_selected != idx)
            {
                m_selected = idx;
                Refresh(false);
                if (m_onChanged)
                {
                    m_onChanged(idx);
                }
            }
        };
        entries.push_back(std::move(e));
    }
    ShowLixteenPopupMenu(this, entries, wxPoint(0, GetSize().y + FromDIP(2)));
}

void MacDropdownButton::onPaint(wxPaintEvent&)
{
    wxPaintDC paintDc(this);
    const MacThemePalette pal = GetMacPalette(m_mode);
    const wxSize          sz  = GetClientSize();
    if (sz.x <= 4 || sz.y <= 4)
    {
        return;
    }

    const wxColour parentBg = ResolveCornerSurfaceBg(this, pal, false, true);
    const wxString label    = GetStringSelection();
    wxColour       swatch;
    if (m_selected >= 0 && m_selected < static_cast<int>(m_options.size()))
    {
        swatch = m_options[static_cast<size_t>(m_selected)].swatchColor;
    }

    std::uint64_t key = 14695981039346656037ULL;
    MixHash64(key, static_cast<std::uint64_t>(m_mode));
    MixHash64(key, PackColourRgba(parentBg));
    MixHash64(key, swatch.IsOk() ? PackColourRgba(swatch) : 0ULL);
    MixHash64(key, static_cast<std::uint64_t>(m_selected + 2));
    MixHash64(key, PaintCacheScaleKey(this));
    MixHash64(key, static_cast<std::uint64_t>(LixteenGetUiFontTenths()));
    for (wxUniChar ch : label)
    {
        MixHash64(key, static_cast<std::uint64_t>(ch.GetValue()));
    }

    auto& slot = m_paintCache[m_hover ? 1 : 0];
    if (slot.valid && slot.bmp.IsOk() && slot.sz == sz && slot.key == key)
    {
        paintDc.DrawBitmap(slot.bmp, 0, 0, false);
        return;
    }

    slot.bmp   = CreatePaintCacheBitmap(this, sz);
    slot.valid = false;
    if (!slot.bmp.IsOk())
    {
        return;
    }

    wxMemoryDC dc(slot.bmp);
    dc.SetBackground(wxBrush(parentBg));
    dc.Clear();

    int textLeft = FromDIP(9);
    {
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc)
        {
            return;
        }
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        const double r = std::min(static_cast<double>(FromDIP(7)), sz.y * 0.44);
        gc->SetBrush(gc->CreateBrush(wxBrush(pal.inputBg)));
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(m_hover ? pal.accentBlue : pal.hairline, 1.0)));
        gc->DrawRoundedRectangle(0.5, 0.5, sz.x - 1.0, sz.y - 1.0, r);

        if (swatch.IsOk())
        {
            const double sw = FromDIP(10);
            const double sx = FromDIP(8);
            const double sy = (sz.y - sw) * 0.5;
            gc->SetBrush(gc->CreateBrush(wxBrush(swatch)));
            gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
                pal.dark ? wxColour(255, 255, 255, 65) : wxColour(0, 0, 0, 55), 1.0)));
            gc->DrawRoundedRectangle(sx, sy, sw, sw, FromDIP(3));
            textLeft = FromDIP(23);
        }

        const double cx = sz.x - FromDIP(11);
        const double cy = sz.y * 0.5 - FromDIP(1.5);
        gc->SetPen(gc->CreatePen(wxGraphicsPenInfo(
            m_hover ? pal.accentBlue : pal.textSecondary, 1.5).Cap(wxCAP_ROUND).Join(wxJOIN_ROUND)));
        wxPoint2DDouble chev[3] = {
            wxPoint2DDouble(cx - FromDIP(3.2), cy),
            wxPoint2DDouble(cx,                cy + FromDIP(3.2)),
            wxPoint2DDouble(cx + FromDIP(3.2), cy),
        };
        gc->StrokeLines(3, chev);
    }

    const int    chevZone = FromDIP(20);
    const int    availW   = std::max(FromDIP(16), sz.x - textLeft - chevZone);
    const wxFont lf       = LixteenScaleFontForMemoryDC(
        this, dc, LixteenMakeRoleFont(LIXTEEN_FONT_ROLE::CONTROL, wxFONTWEIGHT_NORMAL));
    dc.SetFont(lf);
    dc.SetTextForeground(label.IsEmpty() ? pal.textSecondary : pal.textPrimary);
    wxString shown = wxControl::Ellipsize(label, dc, wxELLIPSIZE_END, availW);
    int      tw = 0, th = 0;
    dc.GetTextExtent(shown, &tw, &th);
    dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
    dc.SetClippingRegion(textLeft, 0, availW, sz.y);
    dc.DrawText(shown, textLeft, (sz.y - th) / 2);
    dc.DestroyClippingRegion();
    dc.SelectObject(wxNullBitmap);

    slot.sz    = sz;
    slot.key   = key;
    slot.valid = true;
    paintDc.DrawBitmap(slot.bmp, 0, 0, false);
}

}  // namespace lixteen::wb
