#pragma once

#include <kicommon.h>

#include <wx/font.h>
#include <wx/string.h>

#include <string>

class wxDC;
class wxWindow;

enum class LIXTEEN_UI_FONT_SCALE : int
{
    SMALL  = 0,
    MEDIUM = 1,
    LARGE  = 2
};

/// Semantic 9-level typography hierarchy for Lixteen EDA Sequoia UI.
/// All roles scale proportionally with the user's continuous 9.0..14.0pt base font.
enum class LIXTEEN_FONT_ROLE : int
{
    HERO_TITLE     = 0,  ///< +5.0pt Bold      — Welcome / Account hero header
    DIALOG_TITLE   = 1,  ///< +2.5pt Bold      — Modal dialog titles
    SECTION_TITLE  = 2,  ///< +0.5pt Semibold  — Card headers, inspector sections, pane titles
    BODY_PRIMARY   = 3,  ///< -0.5pt Regular   — Primary body, list titles, chat text
    CONTROL        = 4,  ///< -1.0pt Semibold  — Buttons, segmented controls, dropdowns, menus
    BODY_SECONDARY = 5,  ///< -1.5pt Regular   — Form labels, checkboxes, secondary status/desc
    CAPTION        = 6,  ///< -2.0pt Regular   — Timestamps, coordinates, muted hints, table headers
    BADGE_MICRO    = 7,  ///< -2.5pt Bold      — Package/LCSC/count pills (clamped >= 8.0pt)
    MONO_CODE      = 8   ///< -1.2pt Regular   — Paths, numeric readouts, shortcuts, code
};

constexpr double kLixteenUiFontMinPt     = 9.0;
constexpr double kLixteenUiFontMaxPt     = 14.0;
constexpr double kLixteenUiFontDefaultPt = 11.5;

KICOMMON_API void                  LixteenEnsurePrivateUiFontsLoaded();
KICOMMON_API wxString              LixteenGetUiFontFaceName();
KICOMMON_API wxString              LixteenGetUiMediumFontFaceName();
KICOMMON_API double                LixteenGetUiFontDefaultPtForResolution( int aPhysWidth, int aPhysHeight );
KICOMMON_API double                LixteenGetRecommendedUiFontPt( wxWindow* aRefWindow = nullptr );
KICOMMON_API std::string           LixteenGetDisplayResolutionTierLabel( wxWindow* aRefWindow = nullptr );
KICOMMON_API void                  LixteenSetUiFontPt( double aPt );
KICOMMON_API double                LixteenGetUiFontPt();
KICOMMON_API int                   LixteenGetUiFontTenths();
KICOMMON_API void                  LixteenSetUiFontScale( LIXTEEN_UI_FONT_SCALE aScale );
KICOMMON_API LIXTEEN_UI_FONT_SCALE LixteenGetUiFontScale();
KICOMMON_API LIXTEEN_UI_FONT_SCALE LixteenUiFontScaleFromKey( const std::string& aKey );
KICOMMON_API std::string           LixteenUiFontScaleKey( LIXTEEN_UI_FONT_SCALE aScale );
KICOMMON_API std::string           LixteenUiFontScaleDisplayName( LIXTEEN_UI_FONT_SCALE aScale );
KICOMMON_API double                LixteenGetUiBaseFontPt();
KICOMMON_API double                LixteenGetUiScaleFactor();
KICOMMON_API int                   LixteenScaleUiDip( int aMediumDip );
KICOMMON_API double                LixteenGetFontRoleDeltaPt( LIXTEEN_FONT_ROLE aRole );
KICOMMON_API wxFontWeight          LixteenGetFontRoleDefaultWeight( LIXTEEN_FONT_ROLE aRole );
KICOMMON_API wxFont                LixteenMakeUiFont( wxFontWeight aWeight  = wxFONTWEIGHT_NORMAL,
                                                      double       aDeltaPt = 0.0 );
KICOMMON_API wxFont                LixteenMakeUiFontForBasePt( double       aBasePt,
                                                               wxFontWeight aWeight  = wxFONTWEIGHT_NORMAL,
                                                               double       aDeltaPt = 0.0 );
KICOMMON_API wxFont                LixteenScaleFontForMemoryDC( const wxWindow* aWin,
                                                                const wxDC&     aMemDc,
                                                                const wxFont&   aFont );
KICOMMON_API wxFont                LixteenMakeRoleFont( LIXTEEN_FONT_ROLE aRole,
                                                        wxFontWeight      aWeightOverride = wxFONTWEIGHT_INVALID );
KICOMMON_API void                  LixteenSetWindowFontRole( wxWindow*         aWin,
                                                             LIXTEEN_FONT_ROLE aRole,
                                                             wxFontWeight      aWeightOverride = wxFONTWEIGHT_INVALID );
KICOMMON_API void                  LixteenSetWindowFontDelta( wxWindow*    aWin,
                                                              double       aDeltaPt,
                                                              wxFontWeight aWeightOverride = wxFONTWEIGHT_INVALID );
KICOMMON_API void                  LixteenApplyUiFontToWindowTree( wxWindow* aRoot );
