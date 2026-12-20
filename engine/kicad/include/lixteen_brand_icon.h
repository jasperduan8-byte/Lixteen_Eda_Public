#pragma once

#include <kicommon.h>

class wxBitmap;
class wxIconBundle;
class wxTopLevelWindow;

KICOMMON_API wxBitmap            LixteenRenderBrandBitmap( int aSizePx );
KICOMMON_API const wxIconBundle& LixteenGetAppIconBundle();
KICOMMON_API void                LixteenApplyAppWindowIcon( wxTopLevelWindow* aTopLevel );
KICOMMON_API void                LixteenResetAppIconCache();
