#pragma once

#include <kicommon.h>

#include <wx/font.h>
#include <wx/string.h>

#include <string>

class wxWindow;

enum class LIXTEEN_UI_FONT_SCALE : int
{
    SMALL  = 0,
    MEDIUM = 1,
    LARGE  = 2
};

constexpr double kLixteenUiFontMinPt     = 9.0;
constexpr double kLixteenUiFontMaxPt     = 14.0;
constexpr double kLixteenUiFontDefaultPt = 11.5;

KICOMMON_API void                  LixteenEnsurePrivateUiFontsLoaded();
KICOMMON_API wxString              LixteenGetUiFontFaceName();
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
KICOMMON_API wxFont                LixteenMakeUiFont( wxFontWeight aWeight  = wxFONTWEIGHT_NORMAL,
                                                      double       aDeltaPt = 0.0 );
KICOMMON_API void                  LixteenApplyUiFontToWindowTree( wxWindow* aRoot );
