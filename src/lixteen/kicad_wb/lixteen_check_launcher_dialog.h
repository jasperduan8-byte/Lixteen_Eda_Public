#pragma once

#include <wx/dialog.h>

#include <string>
#include <unordered_set>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;
class wxCheckBox;

namespace lixteen::wb
{

enum class CheckLauncherMode
{
    PcbDrc = 0,
    SchematicErc = 1
};

struct SelectiveDrcRunRequest
{
    std::vector<std::string> enabled_providers;
    bool                     run_impedance           = true;
    bool                     refill_zones            = true;
    bool                     report_all_track_errors = false;
    bool                     test_footprints         = false;
};

struct SelectiveErcRunRequest
{
    std::vector<std::string> enabled_groups;
    bool                     current_sheet_only = false;
};

class LIXTEEN_CHECK_LAUNCHER_DIALOG : public wxDialog
{
public:
    LIXTEEN_CHECK_LAUNCHER_DIALOG(wxWindow*               aParent,
                                  LIXTEEN_WORKBENCH_HOST* aHost,
                                  CheckLauncherMode       aMode);

    SelectiveDrcRunRequest BuildDrcRequest() const;
    SelectiveErcRunRequest BuildErcRequest() const;
    int                    SelectedItemCount() const;

private:
    struct CheckChipItem
    {
        std::string              id;
        std::string              label;
        std::vector<std::string> providers;  // DRC provider names or ERC group keys
        bool                     is_impedance = false;
        bool                     checked      = true;
        bool                     in_fast      = true;
        bool                     in_standard  = true;
    };

    struct CheckChipGroup
    {
        std::string                title;
        std::vector<CheckChipItem> items;
    };

    class HeaderIconBadge;
    class CheckGroupCard;

    void initDefaultGroups();
    void loadRememberedState();
    void saveRememberedState() const;
    void applyPreset(int aPresetIdx);
    void setAllChecked(bool aChecked);
    void syncUiState();

    LIXTEEN_WORKBENCH_HOST*      m_host        = nullptr;
    CheckLauncherMode            m_mode        = CheckLauncherMode::PcbDrc;
    bool                         m_dark        = false;
    int                          m_activePreset = 1;  // 0=Fast, 1=Standard, 2=Full, -1=Custom
    std::vector<CheckChipGroup>  m_groups;

    class MacToolbarButton* m_presetBtns[3] = {nullptr, nullptr, nullptr};
    class MacStatusBadge*   m_countBadge    = nullptr;
    class MacToolbarButton* m_selectAllBtn  = nullptr;
    class MacToolbarButton* m_clearSelBtn   = nullptr;
    wxCheckBox*             m_optCb1        = nullptr;
    wxCheckBox*             m_optCb2        = nullptr;
    class MacToolbarButton* m_rulesBtn      = nullptr;
    class MacToolbarButton* m_clearMarkBtn  = nullptr;
    class MacToolbarButton* m_cancelBtn     = nullptr;
    class MacToolbarButton* m_runBtn        = nullptr;

    std::vector<CheckGroupCard*> m_groupCards;
};

}  // namespace lixteen::wb
