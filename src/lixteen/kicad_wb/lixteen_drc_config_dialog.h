#pragma once

#include "lixteen/pcb/drc_check_profile.h"

#include <wx/dialog.h>

#include <filesystem>
#include <functional>

class wxCheckBox;
class wxScrolledWindow;
class wxStaticText;

namespace lixteen::wb
{

/**
 * Single-screen 6-group x 19-chip PCB DRC Check Configurator Dialog.
 * - Zero scrollbars, zero redundant status/engine columns.
 * - Tri-state group checkboxes + individually clickable 1:1 KiCad DRC rule chips.
 * - Results always flow exclusively into the left "PCB 检查 (DRC)" sidebar.
 */
class LixteenDrcConfigDialog : public wxDialog
{
public:
    enum class ResultAction
    {
        Cancel = 0,
        RunDrc,
        OpenBoardRules,
        ClearMarkers,
    };

    LixteenDrcConfigDialog(wxWindow*                          aParent,
                           const lixteen::pcb::DrcRunProfile& aInitialProfile,
                           bool                               aDark,
                           const std::filesystem::path&       aProjectFileOrDir = {});

    ResultAction GetResultAction() const { return m_resultAction; }
    const lixteen::pcb::DrcRunProfile& GetProfile() const { return m_profile; }

    static std::filesystem::path ResolveDrcProfilePath(const std::filesystem::path& aProjectFileOrDir = {});
    static bool LoadPersistedProfile(lixteen::pcb::DrcRunProfile& aOutProfile,
                                     const std::filesystem::path& aProjectFileOrDir = {});
    static bool SavePersistedProfile(const lixteen::pcb::DrcRunProfile& aProfile,
                                     const std::filesystem::path&       aProjectFileOrDir = {});

private:
    class TriStateBox;
    class RuleChipBtn;

    struct GroupWidgets
    {
        std::string               group_id;
        TriStateBox*              tri_box   = nullptr;
        wxStaticText*             count_lbl = nullptr;
        std::vector<std::string>  item_ids;
        std::vector<RuleChipBtn*> chips;
    };

    void syncUiFromProfile();
    void syncGroupsScrollLayout();
    void applyPreset(int aPresetIdx);

    bool                        m_dark         = true;
    std::filesystem::path       m_projectPath;
    lixteen::pcb::DrcRunProfile m_profile;
    ResultAction                m_resultAction = ResultAction::Cancel;
    int                         m_activePreset = 1;  // 0=quick, 1=standard, 2=full, -1=custom

    wxScrolledWindow*         m_groupsScroll    = nullptr;
    wxCheckBox*               m_cbRefillZones   = nullptr;
    wxCheckBox*               m_cbAllTrackErr   = nullptr;
    wxStaticText*             m_selCountLbl     = nullptr;
    wxStaticText*             m_coverageHintLbl = nullptr;
    class MacToolbarButton*   m_presetQuickBtn  = nullptr;
    class MacToolbarButton*   m_presetStdBtn    = nullptr;
    class MacToolbarButton*   m_presetFullBtn   = nullptr;
    std::vector<GroupWidgets> m_groupWidgets;
};

}  // namespace lixteen::wb
