#pragma once

#if defined(LIXTEEN_STANDALONE_CORE)
#define LIXTEEN_DRC_PROFILE_API
#else
#include <kicommon.h>
#define LIXTEEN_DRC_PROFILE_API KICOMMON_API
#endif

#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace lixteen::pcb
{

struct DrcCheckItemSpec
{
    std::string              id;
    std::string              group_id;
    std::string              label_zh;
    std::string              tooltip_zh;
    std::vector<std::string> kicad_providers;  // Exact DRC_TEST_PROVIDER::GetName() keys
    bool                     standard_enabled = true;
    bool                     quick_enabled    = true;
    bool                     is_impedance     = false;
    bool                     is_sch_parity    = false;
};

struct DrcCheckGroupSpec
{
    std::string id;
    std::string title_zh;
};

struct DrcRunProfile
{
    bool                            refill_zones            = true;
    bool                            report_all_track_errors = false;
    std::unordered_set<std::string> disabled_item_ids;

    bool IsItemEnabled(const std::string& aItemId) const
    {
        return disabled_item_ids.find(aItemId) == disabled_item_ids.end();
    }

    void SetItemEnabled(const std::string& aItemId, bool aEnabled)
    {
        if (aEnabled)
            disabled_item_ids.erase(aItemId);
        else
            disabled_item_ids.insert(aItemId);
    }
};

/// Returns the 6 ordered DRC check groups for the single-screen configurator.
LIXTEEN_DRC_PROFILE_API const std::vector<DrcCheckGroupSpec>& GetDrcCheckGroups();

/// Returns all 19 real DRC check items mapped 1:1 to KiCad DRC_TEST_PROVIDERs & Lixteen impedance check.
LIXTEEN_DRC_PROFILE_API const std::vector<DrcCheckItemSpec>& GetDrcCheckItems();

/// Preset 1: Fast routing-phase check (skips refill, silk, courtyard, parity & library comparison).
LIXTEEN_DRC_PROFILE_API DrcRunProfile MakeQuickRoutingDrcProfile();

/// Preset 2: Recommended default standard check (refills zones, runs 18/19 rules including sch_parity, skips only lib_parity).
LIXTEEN_DRC_PROFILE_API DrcRunProfile MakeStandardDrcProfile();

/// Preset 3: Full pre-manufacturing tape-out sign-off (refills zones + all 19 rules).
LIXTEEN_DRC_PROFILE_API DrcRunProfile MakeTapeoutFullDrcProfile();

/// Builds the exact set of KiCad DRC_TEST_PROVIDER::GetName() strings to skip for a given run profile.
LIXTEEN_DRC_PROFILE_API std::unordered_set<std::string> BuildDisabledDrcProviders(
    const DrcRunProfile& aProfile);

/// Returns how many of the 19 check items are currently enabled.
LIXTEEN_DRC_PROFILE_API size_t CountEnabledDrcItems(const DrcRunProfile& aProfile);

/// Returns the Chinese display titles (label_zh) of all currently unchecked DRC items.
LIXTEEN_DRC_PROFILE_API std::vector<std::string> GetUncheckedDrcItemTitles(
    const DrcRunProfile& aProfile);

/// Formats an honest human-readable coverage summary disclosing checked count and unchecked rule titles.
LIXTEEN_DRC_PROFILE_API std::string FormatDrcCoverageSummary(const DrcRunProfile& aProfile);

/// Convenience checks for special Lixteen/KiCad run flags.
LIXTEEN_DRC_PROFILE_API bool IsDrcSchematicParityEnabled(const DrcRunProfile& aProfile);
LIXTEEN_DRC_PROFILE_API bool IsDrcImpedanceCheckEnabled(const DrcRunProfile& aProfile);

/// Serializes / deserializes DrcRunProfile as compact JSON for ExpressMail & user prefs persistence.
LIXTEEN_DRC_PROFILE_API std::string SerializeDrcRunProfileJson(const DrcRunProfile& aProfile);
LIXTEEN_DRC_PROFILE_API DrcRunProfile DeserializeDrcRunProfileJson(std::string_view aJsonText);

}  // namespace lixteen::pcb
