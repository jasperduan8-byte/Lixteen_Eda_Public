#pragma once

#include <kicommon.h>
#include <lixteen/contracts/snap_config_contract.h>

#include <cstdint>

KICOMMON_API lixteen::contracts::SnapConfigState LixteenGetSnapConfig();
KICOMMON_API void LixteenSetSnapConfig( const lixteen::contracts::SnapConfigState& aConfig );
KICOMMON_API bool LixteenToggleSnapMasterEnabled();
KICOMMON_API std::uint64_t LixteenGetSnapConfigVersion();
