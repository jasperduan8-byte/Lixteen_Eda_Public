#pragma once

#include <lixteen/sch/sch_module_repeat_engine.h>

#include <vector>

class SCHEMATIC;
class SCH_EDIT_FRAME;
class SCH_SCREEN;
class SCH_SHEET;

namespace lixteen::sch_mod
{

// Queries & metadata helpers on SCH_SHEET (safe to call from painter, navigator, ERC, and tools)
bool IsRepeatModuleBlock( const SCH_SHEET* aSheet );
bool IsRepeatModuleChannel( const SCH_SHEET* aSheet );
bool ReadRepeatModuleSpec( const SCH_SHEET* aSheet, lixteen::sch::RepeatModuleSpec& aOut );
void WriteRepeatModuleSpec( SCH_SHEET* aSheet, const lixteen::sch::RepeatModuleSpec& aSpec );

// Finds the first child channel sheet (CH1) inside a repeat_block's auto-managed wrapper screen
SCH_SHEET* FindFirstChannelSheet( const SCH_SHEET* aOuterBlock );

// Counts non-power components in the template screen and refreshes Lixteen_Parts_Per_Ch,
// Lixteen_Missing_Count, and Lixteen_Missing_Summary on aOuterBlock (or all repeat blocks).
lixteen::sch::ModuleConnectivityAudit RefreshRepeatModuleAuditFields(
        SCHEMATIC& aSchematic, SCH_SHEET* aOuterBlock );

void RefreshAllRepeatModuleAuditFields( SCHEMATIC& aSchematic );

// ERC hook: checks all repeat_block modules for missing external channel connections
// and appends standard SCH_MARKER items on the corresponding outer module block.
int TestLixteenRepeatModulesInErc( SCHEMATIC* aSchematic );

} // namespace lixteen::sch_mod
