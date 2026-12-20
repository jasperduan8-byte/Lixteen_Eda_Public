#pragma once

#include <nlohmann/json.hpp>
#include <wx/panel.h>

#include <functional>
#include <string>

class KIWAY_PLAYER;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

// Collapsible Sequoia PCB Inspector section for Rigid-Flex / FPC regions,
// stiffener material selection (PI / FR4 / SUS304 / Al / 3M PSA / EMI),
// bend curve profile (SmoothArc / SCurve / ULoop / Segmented FoldLine),
// 3D display & open-animation options, and live Rigid-Flex DRC.
class RigidFlexInspectorSection : public wxPanel
{
public:
    RigidFlexInspectorSection(wxWindow*               aParent,
                              LIXTEEN_WORKBENCH_HOST* aHost,
                              KIWAY_PLAYER*           aOwnerPlayer,
                              bool                    aDark,
                              std::function<void()>   aOnHeightChanged);

    ~RigidFlexInspectorSection() override;

    void UpdateFromBoardSummary(const nlohmann::json& aBoardSummary);
    void ApplyTheme(bool aDark);

private:
    struct Impl;
    Impl* m_impl = nullptr;
};

} // namespace lixteen::wb
