#pragma once

#include "lixteen/agent/sch_synthesis.h"
#include "lixteen/library/library_quality_auditor.h"
#include "lixteen/library/parts_database.h"

#include <wx/bitmap.h>
#include <wx/panel.h>
#include <wx/timer.h>

#include <array>
#include <string>
#include <utility>
#include <vector>

class wxGraphicsContext;

namespace lixteen::wb
{

// ============================================================================
// Clean Part Display Formatting & Structured Categorized Spec Helpers
// ============================================================================
struct SpecKeyValue
{
    std::string label;
    std::string value;
    bool        highlight = false;
};

struct SpecSection
{
    std::string               title;
    std::vector<SpecKeyValue> items;
};

struct CategorySubOption
{
    std::string key;
    std::string label;
};

/// Returns ONLY the concise, unmistakable device name for Line 1 (rendered bold).
std::string FormatCleanPartDisplayName(const library::PartRecord& aPart);

/// Returns clean secondary description + key specs + manufacturer (no redundant name/package).
std::string FormatCleanPartSubtitle(const library::PartRecord& aPart);

/// Builds categorized 2-column electrical + package/sourcing specs for the selected part.
std::vector<SpecSection> BuildPartStructuredSpecs(const library::PartRecord&      aPart,
                                                  const library::FootprintRecord* aFootprint);

/// Returns contextual sub-category filter options for a given major category ("" = all).
std::vector<CategorySubOption> GetSubCategoriesForMajorCategory(const std::string& aCategory);

/// Returns relevant package filter options for a given major category ("" = all).
std::vector<CategorySubOption> GetPackageOptionsForMajorCategory(const std::string& aCategory);

/// Evaluates whether a part matches the active sub-category key under a major category.
bool MatchesPartSubCategory(const library::PartRecord& aPart,
                            const std::string&         aMajorCategory,
                            const std::string&         aSubKey);

// ============================================================================
// High-Contrast 2D + Interactive Drag-to-Rotate Shaded 3D Package Canvas
// ============================================================================
class FootprintPreviewCanvas : public wxPanel
{
public:
    FootprintPreviewCanvas(wxWindow* aParent, int aHeightDip, bool aDark, bool aCompact = false);

    void SetData(const library::FootprintRecord*          aRec,
                 const library::FootprintPreviewGeometry& aGeom);
    void SetPartContext(const library::PartRecord* aPart);

    void SetView3D(bool aEnable3D);
    bool IsView3D() const { return m_view3D; }
    void SetRotation3D(double aYawDeg, double aPitchDeg, double aZoom = 1.0);
    void Reset3DView();
    void Reset2DView();
    void SetShowDimensions(bool aShow);
    bool IsShowingDimensions() const { return m_showDims; }
    void SetHighlightedPadNumber(const std::string& aPadNum);

    int  GetPadCount() const { return static_cast<int>(m_geom.pads.size()); }
    void ApplyTheme(bool aDark);

private:
    struct LoadedMeshFace
    {
        std::array<double, 3> v0;
        std::array<double, 3> v1;
        std::array<double, 3> v2;
        wxColour              color;
    };

    void loadExternal3dMeshIfNeeded();
    void onPaint(wxPaintEvent&);
    void onLeftDown(wxMouseEvent& aEvt);
    void onLeftUp(wxMouseEvent& aEvt);
    void onMotion(wxMouseEvent& aEvt);
    void onMouseWheel(wxMouseEvent& aEvt);
    void onLeftDClick(wxMouseEvent& aEvt);
    void onCaptureLost(wxMouseCaptureLostEvent&);

    void paint2D(wxGraphicsContext& gc, const wxSize& sz, const wxColour& canvasBg);
    void paint3D(wxGraphicsContext& gc, const wxSize& sz);
    void paintModeToggle(wxGraphicsContext& gc, const wxSize& sz);

    bool                              m_dark      = true;
    bool                              m_compact   = false;
    bool                              m_hasRec    = false;
    bool                              m_view3D    = false;
    bool                              m_showDims  = false;
    library::FootprintRecord          m_rec;
    library::FootprintPreviewGeometry m_geom;
    std::string                       m_partCategory;
    std::string                       m_partValue;
    double                            m_partHeightMm = 0.0;
    std::string                       m_highlightPadNum;

    // 2D interactive zoom & pan state
    double  m_zoom2D      = 1.0;
    double  m_pan2DX      = 0.0;
    double  m_pan2DY      = 0.0;

    // 3D interactive full-sphere orbit camera state (-88..+88 deg pitch includes Bottom View!)
    double  m_yawDeg      = -36.0;
    double  m_pitchDeg    = 34.0;
    double  m_zoom3D      = 1.0;
    bool    m_dragging    = false;
    wxPoint m_lastDragPos;
    wxRect  m_btn2dRect;
    wxRect  m_btn3dRect;
    wxRect  m_btnDimRect;
    wxRect  m_btnIsoRect;
    wxRect  m_btnTopRect;
    wxRect  m_btnBotRect;
    wxRect  m_btnResetRect;

    // Real 3D mesh cache (.wrl VRML2 / .step AP214 solid boxes)
    std::string                 m_loadedMeshPath;
    std::vector<LoadedMeshFace> m_loadedMeshFaces;
    bool                        m_loadedMeshValid = false;
    double                      m_loadedMeshMinZ  = 0.0;
    double                      m_loadedMeshMaxZ  = 0.0;
    double                      m_loadedMeshSpan  = 2.0;

    // Backing bitmap cache + live-resize StretchBlit throttle for 200 FPS dialog border dragging
    void      invalidateFrameCache();
    wxBitmap  m_frameCache;
    bool      m_frameCacheDirty   = true;
    long long m_lastVectorPaintMs = 0;
    wxTimer   m_resizeSettleTimer;
};

// ============================================================================
// Authentic KiCad .kicad_sym Real Vector Geometry Cache (Zero Approximation)
// ============================================================================
struct RealKiCadSymRect
{
    double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
    int    fillType = 0;  // 0=none, 1=background, 2=outline
    int    unit     = 0;  // 0=shared across all units, 1..N=unit specific
};

struct RealKiCadSymPolyline
{
    std::vector<std::pair<double, double>> pts;
    int                                    fillType = 0;
    int                                    unit     = 0;
};

struct RealKiCadSymCircle
{
    double cx = 0.0, cy = 0.0, r = 0.0;
    int    fillType = 0;
    int    unit     = 0;
};

struct RealKiCadSymArc
{
    double sx = 0.0, sy = 0.0, mx = 0.0, my = 0.0, ex = 0.0, ey = 0.0;
    int    fillType = 0;
    int    unit     = 0;
};

struct RealKiCadSymPin
{
    double      x = 0.0, y = 0.0;
    double      angDeg = 0.0;
    double      length = 2.54;
    std::string name;
    std::string number;
    int         unit   = 1;
    bool        hidden = false;
};

struct RealKiCadSymbolGeom
{
    std::vector<RealKiCadSymRect>     rects;
    std::vector<RealKiCadSymPolyline> polylines;
    std::vector<RealKiCadSymCircle>   circles;
    std::vector<RealKiCadSymArc>      arcs;
    std::vector<RealKiCadSymPin>      pins;
    bool                              hidePinNames   = false;
    bool                              hidePinNumbers = false;
    bool                              valid          = false;
};

// ============================================================================
// Authentic, Compact IEEE/IEC Schematic Symbol Vector Preview Canvas
// ============================================================================
class PartSymbolPreviewCanvas : public wxPanel
{
public:
    PartSymbolPreviewCanvas(wxWindow* aParent, int aHeightDip, bool aDark, bool aCompact = false);

    int SetPartSymbol(const library::PartRecord* aPart,
                      int                        aActiveUnit   = 1,
                      const std::string&         aSymLibPathUtf8 = {});
    int SetSymbolById(const std::string& aSymbolIdOrName,
                      const std::string& aDisplayVal     = {},
                      int                aActiveUnit     = 1,
                      const std::string& aSymLibPathUtf8 = {});
    int SetLiveSymbolGeom(const RealKiCadSymbolGeom& aGeom,
                          const std::string&         aSymbolLabel,
                          const std::string&         aDisplayVal = {},
                          int                        aActiveUnit = 1,
                          bool                       aDnp        = false);

    const std::vector<std::string>& UnitNames() const { return m_spec.unit_names; }
    int                             MaxUnits() const { return m_maxUnits; }
    bool                            HasRealDiskGeometry() const { return m_hasRealGeom; }
    void                            ResetView();
    void                            SetHighlightedPinNumber(const std::string& aPinNum);
    void                            SetDnpOverlay(bool aDnp);
    void                            ApplyTheme(bool aDark);

private:
    void onPaint(wxPaintEvent&);
    void onLeftDown(wxMouseEvent& aEvt);
    void onLeftUp(wxMouseEvent& aEvt);
    void onMotion(wxMouseEvent& aEvt);
    void onMouseWheel(wxMouseEvent& aEvt);
    void onLeftDClick(wxMouseEvent& aEvt);
    void onCaptureLost(wxMouseCaptureLostEvent&);
    void paintRealKiCadSymbol(wxGraphicsContext& gc, const wxSize& sz, const wxColour& bg);
    void paintZoomControls(wxGraphicsContext& gc, const wxSize& sz);

    bool                   m_dark           = true;
    bool                   m_compact        = false;
    bool                   m_hasSpec        = false;
    bool                   m_hasRealGeom    = false;
    bool                   m_missingDiskSym = false;
    agent::SynthSymbolSpec m_spec;
    RealKiCadSymbolGeom    m_realGeom;
    std::string            m_partValue;
    std::string            m_partCategory;
    std::string            m_partSpecs;
    std::string            m_symbolIdLabel;
    std::string            m_highlightPinNum;
    bool                   m_dnpOverlay     = false;
    int                    m_activeUnit     = 1;
    int                    m_maxUnits       = 1;

    // Interactive zoom & pan state (Ctrl+Wheel zoom 0.6x..10x, drag pan, reset button)
    double                 m_zoom           = 1.0;
    double                 m_panX           = 0.0;
    double                 m_panY           = 0.0;
    bool                   m_dragging       = false;
    wxPoint                m_lastDragPos;
    wxRect                 m_btnResetRect;

    // Backing bitmap cache + live-resize StretchBlit throttle for 200 FPS dialog border dragging
    void                   invalidateFrameCache();
    wxBitmap               m_frameCache;
    bool                   m_frameCacheDirty   = true;
    long long              m_lastVectorPaintMs = 0;
    wxTimer                m_resizeSettleTimer;
};

// ============================================================================
// Categorized 2-Column Structured Specification Cards Panel
// ============================================================================
class StructuredSpecPanel : public wxPanel
{
public:
    StructuredSpecPanel(wxWindow* aParent, bool aDark, bool aCompact = false);

    void SetPart(const library::PartRecord* aPart, const library::FootprintRecord* aFootprint);
    void ApplyTheme(bool aDark);

private:
    void onPaint(wxPaintEvent&);
    void invalidateFrameCache();

    bool                     m_dark    = true;
    bool                     m_compact = false;
    std::vector<SpecSection> m_sections;
    std::string              m_emptyText;
    wxBitmap                 m_frameCache;
    bool                     m_frameCacheDirty   = true;
    long long                m_lastVectorPaintMs = 0;
    wxTimer                  m_resizeSettleTimer;
};

}  // namespace lixteen::wb
