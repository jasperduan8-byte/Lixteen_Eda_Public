#ifndef LIXTEEN_PCB_CANVAS_PRO_TOOLS_H
#define LIXTEEN_PCB_CANVAS_PRO_TOOLS_H

class ZONE;

bool LixteenIsZoneFillFrozen( const ZONE* aZone );
void LixteenSetZoneFillFrozen( const ZONE* aZone, bool aFrozen );

bool LixteenGetAutoReturnGndVias();
void LixteenSetAutoReturnGndVias( bool aEnable );

#endif  // LIXTEEN_PCB_CANVAS_PRO_TOOLS_H
