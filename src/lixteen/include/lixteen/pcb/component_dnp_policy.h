#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_DNP_POLICY_API
#else
#include <kicommon.h>
#define LIXTEEN_DNP_POLICY_API KICOMMON_API
#endif

#include <string>
#include <string_view>

namespace lixteen::pcb
{

/// Hidden schematic/footprint field storing the original component value before marking NC.
inline constexpr const char* kLixteenOrigValueField = "Lixteen_OrigValue";

/// Strict detector for component values indicating Do-Not-Populate / No-Connect (NC / DNP / DNI / 不贴装).
/// Avoids false positives on part numbers containing "NC" inside identifiers (e.g. ENC28J60, BNC, SYNC, 100nF).
LIXTEEN_DNP_POLICY_API bool IsComponentValueMarkedNc(std::string_view aValue);

/// Extracts the wrapped original value if aValue uses forms like "NC(10k)", "10k(NC)", "10k_NC", "NC_10k".
/// Returns empty string if no original value is embedded.
LIXTEEN_DNP_POLICY_API std::string ExtractOriginalValueFromNcString(std::string_view aValue);

/// Computes the target display value & backup field when toggling DNP / NC on or off.
/// - When enabling DNP: backs up non-NC current value into aOutSavedOrigVal and sets aOutNewVal = "NC".
/// - When disabling DNP: restores from aSavedOrigVal (or extracts from NC(orig) wrapper) and clears backup.
/// - Returns true if aOutNewVal or aOutSavedOrigVal changed.
LIXTEEN_DNP_POLICY_API bool FormatValueForNcState(std::string_view aCurrentVal,
                                                  std::string_view aSavedOrigVal,
                                                  bool             aEnableDnp,
                                                  std::string&     aOutNewVal,
                                                  std::string&     aOutSavedOrigVal);

/// Derives read-only physical mounting style strictly from actual footprint pads.
/// Returns "SMD", "THT", "混装", or "结构".
LIXTEEN_DNP_POLICY_API std::string DerivePhysicalMountType(int  aSmdPadCount,
                                                           int  aPthPadCount,
                                                           bool aIsBoardOnly,
                                                           bool aAttrSmd = false,
                                                           bool aAttrTht = false);

/// Unified BOM / Pick-and-Place exclusion rule: DNP flag, explicit BOM exclusion, or NC value all exclude.
LIXTEEN_DNP_POLICY_API bool ShouldExcludeFromBomOrPos(bool             aDnp,
                                                      bool             aExcludeFromBom,
                                                      std::string_view aValue);

}  // namespace lixteen::pcb
