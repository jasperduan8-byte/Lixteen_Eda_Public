/*
 * Lixteen EDA — Sequoia PCB Appearance "Nets & Netclasses" Modern Widgets
 *
 * Provides:
 *   - Style A hollow-ring / solid-dot color swatch (zero checkerboard)
 *   - Sequoia preset 18-color floating palette popover (+ clear & custom RGB picker)
 *   - High-performance virtual net list (Click / Ctrl / Shift / Ctrl+A multi-select)
 *   - Non-focus-stealing prefix + net autocomplete popup for net search
 *   - Zero-clipping mini segmented pill control for Net Display Options & dialogs
 *   - Compact Sequoia action pill buttons
 */

#pragma once

#include <gal/color4d.h>
#include <wx/panel.h>
#include <wx/popupwin.h>
#include <wx/vscroll.h>

#include <functional>
#include <set>
#include <vector>

struct LixteenNetItem
{
    int                   code = 0;
    wxString              name;
    wxString              netclassName;          ///< Effective netclass display name ("Default" hidden in tag)
    std::vector<wxString> constituentNetclasses; ///< Individual constituent netclasses for accurate multi-class filtering
    KIGFX::COLOR4D        ownColor       = KIGFX::COLOR4D::UNSPECIFIED;
    KIGFX::COLOR4D        inheritedColor = KIGFX::COLOR4D::UNSPECIFIED;
    bool                  visible        = true;
};

struct LixteenNetSuggestion
{
    bool     isPrefixGroup = false;  ///< true = prefix wildcard group (e.g. "PL_DDR4_*")
    wxString value;                  ///< Pattern or exact net name
    wxString badge;                  ///< "116 网" or netclass name
    int      netCode = -1;           ///< Valid when !isPrefixGroup
};

/// Case-insensitive wildcard matcher supporting '*' and '?'.
bool LixteenNetWildcardMatch( const wxString& aPattern, const wxString& aText );

/// Suggests a clean netclass name & wildcard pattern from the longest common prefix of aNames.
void LixteenSuggestNetclassFromNames( const std::vector<wxString>& aNames,
                                      wxString&                    aOutClassName,
                                      wxString&                    aOutWildcard );

/// Suggests a prefix wildcard pattern (e.g. "PL_DDR4_*" or "13N37*") from a single net name.
wxString LixteenSuggestPrefixForNet( const wxString& aNetName );

/// Returns the 18 curated high-contrast PCB net highlight preset colors.
const std::vector<wxColour>& LixteenGetNetPresetColors();

/// Opens a compact Sequoia 18-color preset palette popover anchored near aScreenPos.
/// Supports instant preset pick, "Clear color" (COLOR4D::UNSPECIFIED), and "More colors...".
void LixteenShowNetColorPopup( wxWindow*                                      aParent,
                               const wxPoint&                                 aScreenPos,
                               const wxString&                                aTitle,
                               const KIGFX::COLOR4D&                          aCurrentColor,
                               const KIGFX::COLOR4D&                          aCanvasBg,
                               std::function<void( const KIGFX::COLOR4D& )>   aOnPick );


/// Style A minimal hollow-ring (unset) / crisp solid-dot (colored) swatch.
class LixteenNetColorDotSwatch final : public wxPanel
{
public:
    LixteenNetColorDotSwatch( wxWindow*                                    aParent,
                              const KIGFX::COLOR4D&                        aColor,
                              const KIGFX::COLOR4D&                        aCanvasBg,
                              const wxString&                              aPopupTitle,
                              std::function<void( const KIGFX::COLOR4D& )> aOnChanged );

    void           SetSwatchColor( const KIGFX::COLOR4D& aColor, bool aNotify = false );
    KIGFX::COLOR4D GetSwatchColor() const { return m_color; }
    void           SetCanvasBgColor( const KIGFX::COLOR4D& aBg ) { m_canvasBg = aBg; }
    void           SetPopupTitle( const wxString& aTitle ) { m_popupTitle = aTitle; }
    void           SetSurfaceBg( const wxColour& aBg );
    void           OpenColorPickerPopup();

private:
    void onPaint( wxPaintEvent& );

    KIGFX::COLOR4D                               m_color;
    KIGFX::COLOR4D                               m_canvasBg;
    wxString                                     m_popupTitle;
    wxColour                                     m_surfaceBg;
    bool                                         m_hovered = false;
    std::function<void( const KIGFX::COLOR4D& )> m_onChanged;
};


/// Compact zero-clipping Sequoia segmented pill bar (2 or 3 equal-width segments).
class LixteenMiniSegmentedControl final : public wxPanel
{
public:
    LixteenMiniSegmentedControl( wxWindow*                  aParent,
                                 std::vector<wxString>      aLabels,
                                 std::function<void( int )> aOnSelect );

    void SetLabels( std::vector<wxString> aLabels );
    void SetOnSelect( std::function<void( int )> aOnSelect ) { m_onSelect = std::move( aOnSelect ); }
    void SetSelectedIndex( int aIdx, bool aNotify = false );
    int  GetSelectedIndex() const { return m_selected; }
    void SetSurfaceBg( const wxColour& aBg );

private:
    int  hitSegment( const wxPoint& aPt ) const;
    void onPaint( wxPaintEvent& );

    std::vector<wxString>      m_labels;
    std::function<void( int )> m_onSelect;
    wxColour                   m_surfaceBg;
    int                        m_selected   = 0;
    int                        m_hoverIndex = -1;
};


/// Compact rounded Sequoia action pill button (for "+ 建类", "设色", "全选匹配", "×").
class LixteenMiniActionButton final : public wxPanel
{
public:
    LixteenMiniActionButton( wxWindow*             aParent,
                             const wxString&       aLabel,
                             bool                  aPrimary,
                             std::function<void()> aOnClick );

    void SetLabelText( const wxString& aLabel );
    void SetSurfaceBg( const wxColour& aBg );
    void SetToggled( bool aToggled );

private:
    void updateMinWidth();
    void onPaint( wxPaintEvent& );

    wxString              m_label;
    wxColour              m_surfaceBg;
    bool                  m_primary = false;
    bool                  m_toggled = false;
    bool                  m_hover   = false;
    bool                  m_pressed = false;
    std::function<void()> m_onClick;
};


/// Non-activating floating autocomplete popup for Net Search (prefix groups + net matches).
class LixteenNetAutocompletePopup final : public wxPopupWindow
{
public:
    LixteenNetAutocompletePopup( wxWindow*                                         aParent,
                                 std::function<void( const LixteenNetSuggestion& )> aOnChoose );

    void UpdateSuggestions( const std::vector<LixteenNetSuggestion>& aItems,
                            const wxString&                          aQuery,
                            const wxRect&                            aAnchorScreenRect );
    void HidePopup();
    bool IsPopupShown() const { return IsShown(); }

    void MoveHighlight( int aDelta );
    bool AcceptHighlighted();

private:
    int  hitItemIndex( const wxPoint& aPt ) const;
    void onPaint( wxPaintEvent& );
    void onMouseMove( wxMouseEvent& aEvt );
    void onLeftDown( wxMouseEvent& aEvt );

    struct VisualRow
    {
        bool     isHeader = false;
        wxString headerText;
        int      itemIndex = -1;
        int      yTop      = 0;
        int      height    = 0;
    };

    void rebuildLayoutRows();

    std::vector<LixteenNetSuggestion>                  m_items;
    std::vector<VisualRow>                             m_rows;
    wxString                                           m_query;
    int                                                m_activeIndex = -1;
    std::function<void( const LixteenNetSuggestion& )> m_onChoose;
};


/// High-performance virtual Sequoia net list supporting 5,000+ nets at 120 FPS,
/// Style A ring/dot color swatches, multi-selection (Click/Ctrl/Shift/Ctrl+A),
/// and right-click context menus that preserve multi-selection.
class LixteenVirtualNetList final : public wxVScrolledWindow
{
public:
    struct Callbacks
    {
        std::function<void()>                                   onSelectionChanged;
        std::function<void( int aNetCode, bool aVisible )>      onToggleVisibility;
        std::function<void( const std::vector<int>& aNetCodes,
                            const wxPoint& aScreenPos )>        onClickColorDot;
        std::function<void( int aNetCode )>                     onRightClickColorDot;
        std::function<void( const wxPoint& aScreenPos )>        onContextMenu;
        std::function<void( int aNetCode )>                     onDoubleClickNet;
    };

    LixteenVirtualNetList( wxWindow* aParent, Callbacks aCallbacks );

    void SetItems( std::vector<LixteenNetItem> aItems );
    void SetFilter( const wxString& aQuery, const wxString& aNetclassFilter, bool aOnlyColored );
    void ClearFilter();

    /// Builds smart prefix groups (e.g. "PL_DDR4_*") + matching net suggestions for autocomplete.
    std::vector<LixteenNetSuggestion> ComputeAutocompleteSuggestions( const wxString& aQuery ) const;

    void SelectAllFiltered();
    void SelectSingleNetCode( int aNetCode, bool aScrollIntoView = true );
    int  SelectByWildcard( const wxString& aPattern );
    void ClearSelection();

    bool                  HasSelection() const { return !m_selectedCodes.empty(); }
    size_t                GetSelectedCount() const { return m_selectedCodes.size(); }
    std::vector<int>      GetSelectedNetCodes() const;
    std::vector<wxString> GetSelectedNetNames() const;
    size_t                GetFilteredCount() const { return m_filteredIndices.size(); }
    size_t                GetTotalCount() const { return m_allItems.size(); }

    void UpdateNetVisibility( int aNetCode, bool aVisible );
    void UpdateNetVisibilitiesBatch( const std::vector<std::pair<int, bool>>& aUpdates );
    void UpdateNetColor( int aNetCode, const KIGFX::COLOR4D& aOwnColor );
    void UpdateNetColorsBatch( const std::vector<int>& aNetCodes, const KIGFX::COLOR4D& aOwnColor );
    void SetAllVisibility( bool aVisible );
    void ApplyThemeColors( const wxColour& aBg );

protected:
    wxCoord OnGetRowHeight( size_t aRow ) const override;

private:
    void rebuildFiltered();
    int  hitRowFromY( int aClientY ) const;
    void onPaint( wxPaintEvent& );
    void onMouseMove( wxMouseEvent& aEvt );
    void onMouseLeave( wxMouseEvent& aEvt );
    void onLeftDown( wxMouseEvent& aEvt );
    void onLeftDClick( wxMouseEvent& aEvt );
    void onRightDown( wxMouseEvent& aEvt );
    void onKeyDown( wxKeyEvent& aEvt );

    std::vector<LixteenNetItem> m_allItems;
    std::vector<size_t>         m_filteredIndices;
    std::set<int>               m_selectedCodes;

    wxString m_query;
    wxString m_netclassFilter;
    bool     m_onlyColored = false;

    int      m_anchorRow   = -1;
    int      m_hoverRow    = -1;
    int      m_hoverZone   = 0; // 0 = row, 1 = swatch dot, 2 = visibility checkbox
    wxColour m_surfaceBg;

    Callbacks m_callbacks;
};
