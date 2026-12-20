#pragma once

#include <nlohmann/json.hpp>
#include <wx/panel.h>

#include <functional>

class KIWAY_PLAYER;
class LIXTEEN_WORKBENCH_HOST;

namespace lixteen::wb
{

// Collapsible Sequoia PCB Inspector section for Page Size, Drawing Sheet visibility,
// board-vs-titleblock anti-collision auto-fit, and adaptive Title Block live editing
// (1:1 parity with Schematic's Page & Title Block Inspector).
class PcbPageInspectorSection : public wxPanel
{
public:
    PcbPageInspectorSection(wxWindow*               aParent,
                            LIXTEEN_WORKBENCH_HOST* aHost,
                            KIWAY_PLAYER*           aOwnerPlayer,
                            bool                    aDark,
                            std::function<void()>   aOnHeightChanged);

    ~PcbPageInspectorSection() override;

    void UpdateFromStateJson(const nlohmann::json& aState);
    void ApplyTheme(bool aDark);

private:
    struct Impl;
    Impl* m_impl = nullptr;
};

} // namespace lixteen::wb
