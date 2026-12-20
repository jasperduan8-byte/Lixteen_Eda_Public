#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"

#include <wx/string.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

class wxWindow;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

enum class QuickFindCategory
{
    All = 0,
    Component,
    Net,
    Pin,
    Sheet,
    Command
};

struct SpotlightCommandItem
{
    std::string           id;
    std::string           category;
    std::string           title;
    std::string           keywords;
    std::string           shortcut;
    MacIconId             icon = MacIconId::None;
    std::function<void()> execute;

    // Extended design-locator metadata (default-initialized so legacy 7-field initializers work)
    QuickFindCategory     kind_cat        = QuickFindCategory::Command;
    std::string           subtitle;
    bool                  has_schematic   = false;
    bool                  has_pcb         = false;
    int                   net_sheet_count = 0;
    std::string           ref;
    std::string           pin_or_pad;
    std::string           net_name;
    std::string           sheet_path;
    std::string           sch_uuid;
    std::string           pcb_uuid;
    std::function<void()> execute_sch;
    std::function<void()> execute_pcb;
};

std::vector<SpotlightCommandItem> BuildSpotlightCommandCatalog(
    LIXTEEN_WORKBENCH_HOST* aHost);

std::vector<SpotlightCommandItem> FilterSpotlightCommands(
    const std::vector<SpotlightCommandItem>& aAll,
    std::string_view aQueryUtf8);

std::vector<SpotlightCommandItem> FilterQuickFindItems(
    const std::vector<SpotlightCommandItem>& aAll,
    std::string_view aQueryUtf8,
    QuickFindCategory aCategory = QuickFindCategory::All);

bool VerifySpotlightCommandCatalog(LIXTEEN_WORKBENCH_HOST* aHost,
                                   std::string* aOutDiag = nullptr);

bool VerifyQuickFindDesignSearch(LIXTEEN_WORKBENCH_HOST* aHost,
                                 std::string* aOutDiag = nullptr);

void ShowMacCommandPaletteModal(wxWindow* aParent,
                                LIXTEEN_WORKBENCH_HOST* aHost);

void ShowMacQuickFindModal(wxWindow* aParent,
                           LIXTEEN_WORKBENCH_HOST* aHost,
                           QuickFindCategory aInitialCategory = QuickFindCategory::All,
                           const std::string& aInitialQuery = {});

}  // namespace lixteen::wb
