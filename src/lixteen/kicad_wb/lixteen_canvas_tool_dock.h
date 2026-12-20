#pragma once

#include "kicad_wb/lixteen_mac_widgets.h"

#include <frame_type.h>
#include <wx/bitmap.h>
#include <wx/panel.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class LIXTEEN_WORKBENCH_HOST;

/**
 * Slim 46-DIP macOS-style floating vector authoring dock mounted alongside the
 * embedded Schematic or PCB canvas. Consolidates the essential CAD drawing,
 * wiring/routing, inspection, and pane-toggle tools previously split across
 * KiCad's LeftToolbar and RightToolbar.
 */
class LIXTEEN_CANVAS_TOOL_DOCK : public wxPanel
{
public:
    LIXTEEN_CANVAS_TOOL_DOCK(wxWindow* aParent, FRAME_T aFrameType, LIXTEEN_WORKBENCH_HOST* aHost);

    void ApplyTheme(bool aDark);
    void SyncState();
    int ToolCount() const { return static_cast<int>(m_tools.size()); }

private:
    struct SubMenuItemSpec
    {
        std::string           label;
        std::string           action;
        std::function<void()> callback;
        bool                  separator_before = false;
        bool                  checkable = false;
        std::function<bool()> is_checked;
    };

    struct DockToolSpec
    {
        std::string                   id;
        lixteen::wb::MacIconId        icon = lixteen::wb::MacIconId::None;
        wxString                      tooltip;
        std::string                   primary_action;
        std::function<void()>         primary_callback;
        bool                          bottom_group = false;
        bool                          selectable = true;
        bool                          left_opens_menu = false;
        std::function<bool()>         is_toggled;
        std::vector<SubMenuItemSpec>  menu_items;
    };

    void buildToolsForFrame(FRAME_T aFrameType);
    std::vector<wxRect> computeSlotRects(wxRect& aOutCapsuleRect, int& aOutDividerY) const;
    int hitTestSlot(const wxPoint& aPos) const;
    bool isToolActive(size_t aIdx) const;
    void invokeTool(size_t aIdx, bool aFromRightClick);
    void showToolSubMenu(size_t aIdx, const wxRect& aSlotRect);
    void runActionOnCanvas(const std::string& aAction);

    void onPaint(wxPaintEvent& aEvent);
    void onMouseMove(wxMouseEvent& aEvent);
    void onMouseLeave(wxMouseEvent& aEvent);
    void onLeftDown(wxMouseEvent& aEvent);
    void onLeftUp(wxMouseEvent& aEvent);
    void onRightUp(wxMouseEvent& aEvent);
    void onCaptureLost(wxMouseCaptureLostEvent& aEvent);

    FRAME_T                 m_frameType = FRAME_SCH;
    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
    bool                    m_darkTheme = true;
    int                     m_activeIndex = 0;
    int                     m_hoverIndex = -1;
    int                     m_pressedIndex = -1;
    std::vector<DockToolSpec> m_tools;
    struct DockPaintCache
    {
        wxBitmap      bmp;
        wxSize        sz{-1, -1};
        std::uint64_t activeMask = 0;
        int           hoverIdx   = -2;
        int           pressIdx   = -2;
        bool          valid      = false;
    };
    DockPaintCache            m_paintCache[2];
};
