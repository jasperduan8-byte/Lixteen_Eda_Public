#include "kicad_wb/lixteen_prop_lib_dock_host.h"
#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"

#include <kiway_player.h>
#include <lixteen_theme_bridge.h>
#include <lixteen_ui_fonts.h>
#include <json_common.h>

#include <wx/app.h>
#include <wx/control.h>
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/toplevel.h>
#include <wx/wupdlock.h>

#include <cmath>
#include <tuple>
#include <vector>

namespace lixteen::wb
{

class LIXTEEN_PROP_LIB_DOCK_HOST::BottomTabStrip : public wxPanel
{
public:
    explicit BottomTabStrip(LIXTEEN_PROP_LIB_DOCK_HOST* aOwner)
        : wxPanel(aOwner, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_owner(aOwner)
        , m_mode(LixteenGetActiveThemeMode())
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        RefreshMetrics();
        SetCursor(wxCursor(wxCURSOR_HAND));

        m_labels[0] = wxString::FromUTF8("属性");
        m_labels[1] = wxString::FromUTF8("元件库");

        Bind(wxEVT_PAINT, &BottomTabStrip::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
        Bind(wxEVT_MOTION, &BottomTabStrip::onMotion, this);
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) {
            if (m_hoverIdx != -1)
            {
                m_hoverIdx = -1;
                Refresh(false);
            }
        });
        Bind(wxEVT_LEFT_DOWN, &BottomTabStrip::onLeftDown, this);
        Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt) {
            aEvt.Skip();
            RefreshMetrics();
            if (wxWindow* p = GetParent())
            {
                p->Layout();
            }
            Refresh(false);
        });
    }

    void RefreshMetrics()
    {
        const int stripH = FromDIP(LixteenScaleUiDip(38));
        SetMinSize(wxSize(FromDIP(140), stripH));
        SetMaxSize(wxSize(-1, stripH));
        InvalidateBestSize();
    }

    void SetActiveIndex(int aIdx)
    {
        const int clamped = std::clamp(aIdx, 0, 1);
        if (m_activeIdx != clamped)
        {
            m_activeIdx = clamped;
            Refresh(false);
        }
    }

    void ApplyMode(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        RefreshMetrics();
        Refresh(false);
    }

private:
    wxRect tabRect(int aIdx) const
    {
        const wxSize sz = GetClientSize();
        const int padX  = FromDIP(6);
        const int padY  = FromDIP(4);
        const int padB  = FromDIP(6);
        const int gap   = FromDIP(4);
        const int avail = std::max(80, sz.x - padX * 2 - gap);
        const int w     = avail / 2;
        return wxRect(padX + aIdx * (w + gap), padY, w, std::max(20, sz.y - padY - padB));
    }

    int hitTab(const wxPoint& aPt) const
    {
        for (int i = 0; i < 2; ++i)
        {
            if (tabRect(i).Contains(aPt)) return i;
        }
        return -1;
    }

    void onMotion(wxMouseEvent& aEvt)
    {
        const int h = hitTab(aEvt.GetPosition());
        if (h != m_hoverIdx)
        {
            m_hoverIdx = h;
            SetToolTip(wxString::FromUTF8(
                h == 0 ? "对象属性面板（器件坐标、层叠、位号、封装预览与参数编辑）"
                       : "统一元件库与封装侧栏（双击放置器件，支持分离独立窗口）"));
            Refresh(false);
        }
    }

    void onLeftDown(wxMouseEvent& aEvt)
    {
        const int h = hitTab(aEvt.GetPosition());
        if (h >= 0 && m_owner)
        {
            m_owner->SetActiveTab(static_cast<PropLibDockTab>(h), true);
        }
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC    dc(this);
        const wxSize             sz      = GetClientSize();
        const LIXTEEN_THEME_MODE curMode = LixteenGetActiveThemeMode();
        const bool               isDark  = (curMode == LIXTEEN_THEME_MODE::DARK);
        const MacThemePalette    pal     = GetMacPalette(curMode);
        if (sz.x <= 4 || sz.y <= 4) return;

        const int desiredH = FromDIP(LixteenScaleUiDip(38));
        if (GetMinSize().y != desiredH)
        {
            SetMinSize(wxSize(FromDIP(140), desiredH));
            SetMaxSize(wxSize(-1, desiredH));
            InvalidateBestSize();
            if (wxWindow* p = GetParent())
            {
                wxWeakRef<wxWindow> parentRef(p);
                p->CallAfter([parentRef]() {
                    if (parentRef && !parentRef->IsBeingDeleted()) parentRef->Layout();
                });
            }
        }

        dc.SetBrush(wxBrush(pal.subBarBg));
        dc.SetPen(*wxTRANSPARENT_PEN);
        dc.DrawRectangle(wxRect(wxPoint(0, 0), sz));

        std::vector<std::tuple<wxString, wxFont, wxColour, int, int>> textRuns;
        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (!gc) return;
            gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

            gc->SetPen(wxPen(pal.hairline, 1.0));
            gc->StrokeLine(0, 0.5, sz.x, 0.5);

            // macOS Sequoia recessed segmented control track framing the 2 dock tabs
            const int    padX   = FromDIP(6);
            const int    padY   = FromDIP(4);
            const double trackX = static_cast<double>(padX);
            const double trackY = static_cast<double>(padY);
            const double trackW = std::max(60.0, static_cast<double>(sz.x - padX * 2));
            const double trackH = std::max(22.0, static_cast<double>(sz.y - padY * 2));
            const double trRad  = std::min(static_cast<double>(FromDIP(8)), trackH * 0.35);
            gc->SetBrush(wxBrush(pal.pillSlotBg));
            gc->SetPen(*wxTRANSPARENT_PEN);
            gc->DrawRoundedRectangle(trackX, trackY, trackW, trackH, trRad);

            const double innerPad = FromDIP(2);
            const double segW     = std::max(24.0, (trackW - innerPad * 2.0) * 0.5);
            const double segH     = std::max(16.0, trackH - innerPad * 2.0);
            const double segRad   = std::max(4.5, trRad - 1.5);

            for (int i = 0; i < 2; ++i)
            {
                const double rx     = trackX + innerPad + i * segW;
                const double ry     = trackY + innerPad;
                const bool   active = (i == m_activeIdx);
                const bool   hover  = (i == m_hoverIdx);

                if (active)
                {
                    if (!isDark)
                    {
                        gc->SetBrush(wxBrush(wxColour(0, 0, 0, 14)));
                        gc->SetPen(*wxTRANSPARENT_PEN);
                        gc->DrawRoundedRectangle(rx, ry + 1.0, segW, segH, segRad);
                    }
                    gc->SetBrush(wxBrush(pal.pillActiveBg));
                    gc->SetPen(wxPen(isDark ? wxColour(255, 255, 255, 22) : pal.pillActiveBorder, 1.0));
                    gc->DrawRoundedRectangle(rx + 0.5, ry + 0.5, segW - 1.0, segH - 1.0, segRad);
                }
                else if (hover)
                {
                    gc->SetBrush(wxBrush(pal.btnHoverBg));
                    gc->SetPen(*wxTRANSPARENT_PEN);
                    gc->DrawRoundedRectangle(rx + 1.0, ry + 1.0, segW - 2.0, segH - 2.0, segRad);
                }

                wxFont         f  = LixteenMakeUiFont(active ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL, -0.5);
                const wxColour fg = active ? (isDark ? pal.accentBlueSoftFg : pal.accent)
                                           : (hover ? pal.textPrimary : pal.textToolbarIdle);

                const double icoSz    = static_cast<double>(FromDIP(LixteenScaleUiDip(12)));
                const double gap      = static_cast<double>(FromDIP(5));
                const bool   showIcon = (segW >= static_cast<double>(FromDIP(LixteenScaleUiDip(68))));

                dc.SetFont(f);
                const int maxTxtW = std::max(
                    FromDIP(18),
                    static_cast<int>(segW - FromDIP(8) - (showIcon ? (icoSz + gap) : 0.0)));
                const wxString drawLbl = wxControl::Ellipsize(m_labels[i], dc, wxELLIPSIZE_END, maxTxtW);
                int            twI = 0, thI = 0;
                dc.GetTextExtent(drawLbl, &twI, &thI);

                const double contentW = (showIcon ? (icoSz + gap) : 0.0) + static_cast<double>(twI);
                const double x0       = rx + std::max(static_cast<double>(FromDIP(4)), (segW - contentW) * 0.5);
                const double cy       = ry + segH * 0.5;

                if (showIcon)
                {
                    gc->SetPen(wxPen(fg, 1.35));
                    gc->SetBrush(*wxTRANSPARENT_BRUSH);
                    if (i == 0)
                    {
                        // Properties sliders icon
                        gc->StrokeLine(x0, cy - FromDIP(3), x0 + icoSz, cy - FromDIP(3));
                        gc->StrokeLine(x0, cy, x0 + icoSz, cy);
                        gc->StrokeLine(x0, cy + FromDIP(3), x0 + icoSz, cy + FromDIP(3));
                        gc->SetBrush(wxBrush(fg));
                        gc->DrawEllipse(x0 + icoSz * 0.25, cy - FromDIP(4.5), FromDIP(3), FromDIP(3));
                        gc->DrawEllipse(x0 + icoSz * 0.62, cy - FromDIP(1.5), FromDIP(3), FromDIP(3));
                        gc->DrawEllipse(x0 + icoSz * 0.36, cy + FromDIP(1.5), FromDIP(3), FromDIP(3));
                    }
                    else
                    {
                        // Component IC icon
                        gc->DrawRoundedRectangle(x0 + FromDIP(2), cy - FromDIP(4),
                                                 icoSz - FromDIP(4), FromDIP(8), FromDIP(1.5));
                        gc->StrokeLine(x0, cy - FromDIP(2), x0 + FromDIP(2), cy - FromDIP(2));
                        gc->StrokeLine(x0, cy + FromDIP(2), x0 + FromDIP(2), cy + FromDIP(2));
                        gc->StrokeLine(x0 + icoSz - FromDIP(2), cy - FromDIP(2), x0 + icoSz, cy - FromDIP(2));
                        gc->StrokeLine(x0 + icoSz - FromDIP(2), cy + FromDIP(2), x0 + icoSz, cy + FromDIP(2));
                    }
                }

                const double txtX = showIcon ? (x0 + icoSz + gap) : x0;
                textRuns.emplace_back(drawLbl, f, fg,
                                      static_cast<int>(std::lround(txtX)),
                                      static_cast<int>(std::lround(cy - static_cast<double>(thI) * 0.5)));
            }
        }
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        for (const auto& [txt, fn, col, x, y] : textRuns)
        {
            dc.SetFont(fn);
            dc.SetTextForeground(col);
            dc.DrawText(txt, x, y);
        }
    }

    LIXTEEN_PROP_LIB_DOCK_HOST* m_owner = nullptr;
    LIXTEEN_THEME_MODE          m_mode  = LIXTEEN_THEME_MODE::DARK;
    std::array<wxString, 2>     m_labels;
    int                         m_activeIdx = 0;
    int                         m_hoverIdx  = -1;
};


// ============================================================================
// LIXTEEN_PROP_LIB_DOCK_HOST Implementation
// ============================================================================
LIXTEEN_PROP_LIB_DOCK_HOST::LIXTEEN_PROP_LIB_DOCK_HOST(wxWindow*               aParent,
                                                       LIXTEEN_WORKBENCH_HOST* aHost,
                                                       KIWAY_PLAYER*           aOwnerPlayer,
                                                       wxWindow*               aPropertiesPanel)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_ownerPlayer(aOwnerPlayer)
    , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
    , m_propertiesPanel(aPropertiesPanel)
    , m_selPollTimer(this)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    m_contentHost   = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN);
    auto* contentSz = new wxBoxSizer(wxVERTICAL);

    // Tab 0 Container: Routing + Measure + Dimension + Component + Multi-Align + KiCad Native Properties
    m_propContainer = new wxPanel(m_contentHost, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                  wxNO_BORDER | wxCLIP_CHILDREN);
    auto* propSz    = new wxBoxSizer(wxVERTICAL);

    // Construct only the default inspector for each editor here. Selection-
    // specific panels are installed at first use, ahead of native properties.
    if (m_ownerPlayer && m_ownerPlayer->GetFrameType() == FRAME_SCH)
    {
        m_schPageInspector = CreateSchPageInspectorPanel(m_propContainer, m_host, m_ownerPlayer);
        m_schPageInspector->Hide();
        propSz->Add(m_schPageInspector, 1, wxEXPAND);
    }

    if (m_propertiesPanel)
    {
        // AUI may still have an item for the original pane until its next
        // Update(). Retire that item before the panel joins our sizer. Otherwise
        // destruction of the old item clears the NEW containing-sizer backlink.
        if (auto* previous = m_propertiesPanel->GetContainingSizer())
            previous->Detach(m_propertiesPanel);
        m_propertiesPanel->Reparent(m_propContainer);
        // CRITICAL FIX: Ensure native KiCad PROPERTIES_PANEL is explicitly shown after reparenting!
        m_propertiesPanel->Show(true);
        propSz->Add(m_propertiesPanel, 1, wxEXPAND);
    }

    m_propContainer->SetSizer(propSz);
    contentSz->Add(m_propContainer, 1, wxEXPAND);

    m_contentHost->SetSizer(contentSz);
    root->Add(m_contentHost, 1, wxEXPAND);

    m_tabStrip = new BottomTabStrip(this);
    root->Add(m_tabStrip, 0, wxEXPAND);

    SetSizer(root);
    ApplyTheme(m_dark);

    Bind(wxEVT_DESTROY, [this](wxWindowDestroyEvent& aEvt) {
        if (aEvt.GetWindow() == this) m_selPollTimer.Stop();
        aEvt.Skip();
    });
    Bind(wxEVT_TIMER, &LIXTEEN_PROP_LIB_DOCK_HOST::onPollSelectionTimer, this, m_selPollTimer.GetId());
    m_selPollTimer.Start(320, wxTIMER_CONTINUOUS);
}

LIXTEEN_PROP_LIB_DOCK_HOST::~LIXTEEN_PROP_LIB_DOCK_HOST()
{
    m_selPollTimer.Stop();
    // Release layout items while their windows are still alive. wxPanel's
    // base destructor destroys children before disposing of nested layouts.
    if (m_propContainer && m_propContainer->GetSizer())
        m_propContainer->GetSizer()->Clear(false);
}

LIXTEEN_PARTS_SIDEBAR_PANEL* LIXTEEN_PROP_LIB_DOCK_HOST::GetLibraryPanel() const
{
    // Creating the library also constructs its preview and starts indexing.
    // A theme change or a background library refresh alone needs neither.
    if (!m_libraryPanel)
    {
        m_libraryPanel = CreatePartsSidebarPanel(m_contentHost, m_host);
        m_libraryPanel->Hide();
        m_contentHost->GetSizer()->Add(m_libraryPanel, 1, wxEXPAND);
        m_libraryPanel->ApplyTheme(m_dark);
        LixteenApplyUiFontToWindowTree(m_libraryPanel);
    }
    return m_libraryPanel;
}

void LIXTEEN_PROP_LIB_DOCK_HOST::SetActiveTab(PropLibDockTab aTab, bool aNotify)
{
    if (m_libraryDetached && aTab == PropLibDockTab::Library)
    {
        aTab = PropLibDockTab::Properties;
    }
    if (aTab == PropLibDockTab::Library)
        GetLibraryPanel();
    m_activeTab = aTab;
    if (m_propContainer) m_propContainer->Show(aTab == PropLibDockTab::Properties);
    if (m_libraryPanel) m_libraryPanel->Show(!m_libraryDetached && aTab == PropLibDockTab::Library);
    if (m_tabStrip) m_tabStrip->SetActiveIndex(static_cast<int>(aTab));
    if (aTab == PropLibDockTab::Properties)
    {
        syncPropertiesViewMode(true);
    }
    if (m_contentHost) m_contentHost->Layout();
    Layout();
    Refresh(false);
    if (aNotify && m_onTabChanged) m_onTabChanged(aTab);
}

void LIXTEEN_PROP_LIB_DOCK_HOST::SetLibraryDetached(bool aDetached)
{
    if (m_libraryDetached == aDetached)
    {
        if (m_tabStrip) m_tabStrip->Show(!aDetached);
        return;
    }
    m_libraryDetached = aDetached;
    if (m_libraryDetached)
    {
        m_activeTab = PropLibDockTab::Properties;
        if (m_propContainer) m_propContainer->Show(true);
        if (m_libraryPanel) m_libraryPanel->Show(false);
        if (m_tabStrip)
        {
            m_tabStrip->SetActiveIndex(0);
            m_tabStrip->Show(false);
        }
        syncPropertiesViewMode(true);
    }
    else
    {
        if (m_tabStrip)
        {
            m_tabStrip->SetActiveIndex(static_cast<int>(m_activeTab));
            m_tabStrip->Show(true);
        }
    }
    if (m_contentHost) m_contentHost->Layout();
    Layout();
    Refresh(false);
}

void LIXTEEN_PROP_LIB_DOCK_HOST::SetLibraryFilter(const std::string& aCategory, const std::string& aQuery)
{
    GetLibraryPanel()->SetFilter(aCategory, aQuery);
}

void LIXTEEN_PROP_LIB_DOCK_HOST::RefreshLibrary()
{
    if (m_libraryPanel) m_libraryPanel->RefreshLibrary();
    syncPropertiesViewMode(true);
}

void LIXTEEN_PROP_LIB_DOCK_HOST::SetLibraryView3D(bool aEnable3D)
{
    GetLibraryPanel()->SetView3D(aEnable3D);
}

void LIXTEEN_PROP_LIB_DOCK_HOST::ForceRefreshSelectedFootprintPreview()
{
    syncPropertiesViewMode(true);
}

void LIXTEEN_PROP_LIB_DOCK_HOST::SetPropFootprintPreview3D(bool aEnable3D)
{
    ensureInspector(1);
    if (m_compInspector) m_compInspector->SetPreview3D(aEnable3D);
}

bool LIXTEEN_PROP_LIB_DOCK_HOST::RevealAndFocusInspectorValue(bool aFocusValueInput)
{
    const bool switchedTab = (m_activeTab != PropLibDockTab::Properties);
    if (switchedTab)
    {
        SetActiveTab(PropLibDockTab::Properties, true);
    }
    if (aFocusValueInput && m_forceNativeView)
    {
        m_forceNativeView = false;
        syncPropertiesViewMode(true);
    }
    else
    {
        syncPropertiesViewMode(switchedTab);
    }

    if (!aFocusValueInput) return true;

    if (m_activePropMode == 10 && m_schTextInspector)
    {
        return m_schTextInspector->FocusTextInput();
    }
    if (m_activePropMode == 7 && m_textInspector)
    {
        return m_textInspector->FocusTextInput();
    }
    if (m_activePropMode == 5 && m_fieldInspector)
    {
        return m_fieldInspector->FocusValueInput();
    }
    if (m_activePropMode == 1 && m_compInspector)
    {
        return m_compInspector->FocusValueInput();
    }
    return false;
}

void LIXTEEN_PROP_LIB_DOCK_HOST::onPollSelectionTimer(wxTimerEvent&)
{
    if (IsBeingDeleted() || !m_host || !IsShownOnScreen())
        return;
    if (wxTheApp && !wxTheApp->IsActive())
        return;
    if (auto* tlw = dynamic_cast<wxTopLevelWindow*>(wxGetTopLevelParent(this)))
    {
        if (tlw->IsIconized())
            return;
    }

    // Never interrupt active mouse drag/pan/routing gestures with synchronous inspector IPC polling.
    const wxMouseState ms = wxGetMouseState();
    if (ms.LeftIsDown() || ms.MiddleIsDown() || ms.RightIsDown())
        return;

    // Automatically surface Properties tab when Measure, Routing, or PlaceText activates!
    if (m_activeTab != PropLibDockTab::Properties)
    {
        nlohmann::json st;
        if (m_ownerPlayer && m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st) &&
            (st.value("measure_active", false) || st.value("routing_active", false) ||
             st.value("tuning_active", false) || st.value("text_active", false) ||
             st.value("draw_preset_active", false)))
        {
            if (!m_lastAutoToolOn)
            {
                m_lastAutoToolOn = true;
                SetActiveTab(PropLibDockTab::Properties, true);
            }
        }
        else
        {
            m_lastAutoToolOn = false;
        }
        return;
    }

    syncPropertiesViewMode(false);
}

void LIXTEEN_PROP_LIB_DOCK_HOST::ensureInspector(int aMode)
{
    if (!m_ownerPlayer || !m_propContainer || !m_propContainer->GetSizer())
        return;

    const bool pcb = m_ownerPlayer->GetFrameType() == FRAME_PCB_EDITOR;
    const bool sch = m_ownerPlayer->GetFrameType() == FRAME_SCH;
    auto toggleNative = [this](bool aWantNative) {
        m_forceNativeView = aWantNative;
        syncPropertiesViewMode(true);
    };
    auto attach = [this](auto* panel) {
        panel->Hide();
        m_propContainer->GetSizer()->Prepend(panel, 1, wxEXPAND);
        panel->ApplyTheme(m_dark);
        LixteenApplyUiFontToWindowTree(panel);
        LixteenSyncMswControlSubtree(panel);
    };

    if (aMode == 0 && pcb && !m_multiAlignBar)
    {
        attach(m_multiAlignBar = CreateMultiAlignBar(m_propContainer, m_host, m_ownerPlayer));
        m_multiAlignBar->SetOnToggleNativeRaw(toggleNative);
    }
    else if (aMode == 1 && !m_compInspector)
        attach(m_compInspector = CreateComponentInspectorPanel(m_propContainer, m_host, m_ownerPlayer, toggleNative));
    else if (aMode == 2 && !m_dimInspector)
        attach(m_dimInspector = CreateDimensionInspectorPanel(m_propContainer, m_host, m_ownerPlayer, toggleNative));
    else if (aMode == 3 && !m_measurePanel)
        attach(m_measurePanel = CreateMeasureInspectorPanel(m_propContainer, m_host, m_ownerPlayer));
    else if (aMode == 4 && pcb && !m_routingPanel)
        attach(m_routingPanel = CreateRoutingInspectorPanel(m_propContainer, m_host, m_ownerPlayer));
    else if (aMode == 5 && sch && !m_fieldInspector)
        attach(m_fieldInspector = CreateFieldInspectorPanel(m_propContainer, m_host, m_ownerPlayer));
    else if (aMode == 7 && pcb && !m_textInspector)
        attach(m_textInspector = CreatePcbTextInspectorPanel(m_propContainer, m_host, m_ownerPlayer, toggleNative));
    else if (aMode == 8 && pcb && !m_drawPresetPanel)
        attach(m_drawPresetPanel = CreateDrawPresetInspectorPanel(m_propContainer, m_host, m_ownerPlayer));
    else if (aMode == 9 && pcb && !m_zoneInspector)
        attach(m_zoneInspector = CreateZoneInspectorPanel(m_propContainer, m_host, m_ownerPlayer, toggleNative));
    else if (aMode == 10 && sch && !m_schTextInspector)
        attach(m_schTextInspector = CreateSchTextInspectorPanel(m_propContainer, m_host, m_ownerPlayer, toggleNative));
    else if (aMode == 11 && pcb && !m_meanderPanel)
        attach(m_meanderPanel = CreateMeanderInspectorPanel(m_propContainer, m_host, m_ownerPlayer));
}


void LIXTEEN_PROP_LIB_DOCK_HOST::syncPropertiesViewMode(bool aForce)
{
    if (!m_propContainer) return;

    nlohmann::json st;
    const bool     gotState = (m_host && m_ownerPlayer) &&
                          m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st);
    const bool pcb = m_ownerPlayer && m_ownerPlayer->GetFrameType() == FRAME_PCB_EDITOR;
    const bool sch = m_ownerPlayer && m_ownerPlayer->GetFrameType() == FRAME_SCH;
    const bool     routingActive    = gotState && st.value("routing_active", false) && pcb;
    const bool     tuningActive     = gotState && !routingActive && st.value("tuning_active", false) && pcb;
    const bool     drawPresetActive = gotState && !routingActive && !tuningActive && st.value("draw_preset_active", false) && pcb;
    const bool     measureActive    = gotState && !routingActive && !tuningActive && !drawPresetActive && st.value("measure_active", false);
    const bool     textActive       = gotState && !routingActive && !tuningActive && !drawPresetActive && !measureActive &&
                                      st.value("text_active", false) && pcb;
    const bool     isSingleText     = gotState && !routingActive && !tuningActive && !drawPresetActive && !measureActive && !textActive &&
                                      st.value("is_single_text", false) && pcb;
    const bool     isSingleField    = gotState && !measureActive && !routingActive && !tuningActive && !drawPresetActive && !textActive && !isSingleText &&
                                      st.value("is_single_field", false) && sch;
    const bool     isSingleSchText  = gotState && !measureActive && !routingActive && !tuningActive && !drawPresetActive && !textActive && !isSingleText && !isSingleField &&
                                      st.value("is_single_sch_text", false) && sch;
    const bool     isSingleDim      = gotState && !measureActive && !routingActive && !tuningActive && !drawPresetActive && !textActive && !isSingleText && !isSingleField && !isSingleSchText &&
                                      st.value("is_single_dimension", false);
    const bool     isSingleComp     = gotState && !measureActive && !routingActive && !tuningActive && !drawPresetActive && !textActive && !isSingleText && !isSingleField && !isSingleSchText && !isSingleDim &&
                                      st.value("is_single_component", false);
    const bool     isSingleZone     = gotState && !measureActive && !routingActive && !tuningActive && !drawPresetActive && !textActive && !isSingleText && !isSingleField && !isSingleSchText && !isSingleDim && !isSingleComp &&
                                      st.value("is_single_zone", false) && pcb;
    const int      selCount         = gotState ? st.value("selection_count", 0) : 0;
    const bool     isSchPageIdle    = gotState && !measureActive && !routingActive && !tuningActive && !drawPresetActive && !textActive && !isSingleText &&
                                      !isSingleField && !isSingleSchText && !isSingleDim && !isSingleComp && !isSingleZone && selCount == 0 &&
                                      (m_schPageInspector != nullptr) && st.contains("page") && st["page"].is_object();

    m_lastAutoToolOn = routingActive || tuningActive || drawPresetActive || measureActive || textActive;
    const int targetMode = routingActive ? 4
                                         : (tuningActive ? 11
                                                         : (drawPresetActive ? 8
                                                                             : (measureActive ? 3
                                                                                              : ((textActive || isSingleText) ? 7
                                                                                                                               : (isSingleField ? 5
                                                                                                                                                : (isSingleSchText ? 10
                                                                                                                                                                   : (isSingleDim ? 2
                                                                                                                                                                                  : (isSingleComp ? 1
                                                                                                                                                                                                  : (isSingleZone ? 9
                                                                                                                                                                                                                  : (isSchPageIdle ? 6 : 0))))))))));

    std::string sig;
    if (targetMode == 11)
    {
        sig = "TN|" + (st.contains("meander") ? st["meander"].dump() : std::string()) + "|" +
              st.value("unit_system", std::string());
    }
    else if (targetMode == 10)
    {
        sig = "ST|" + st.value("uuid", std::string()) + "|" +
              (st.contains("sch_text") ? st["sch_text"].dump() : std::string()) + "|" +
              st.value("unit_system", std::string()) + "|" +
              std::to_string(m_forceNativeView ? 1 : 0);
    }
    else if (targetMode == 9)
    {
        sig = "Z|" + st.value("uuid", std::string()) + "|" +
              (st.contains("zone") ? st["zone"].dump() : std::string()) + "|" +
              st.value("unit_system", std::string()) + "|" +
              std::to_string(m_forceNativeView ? 1 : 0);
    }
    else if (targetMode == 8)
    {
        sig = "DP|" + (st.contains("draw_preset") ? st["draw_preset"].dump() : std::string()) + "|" +
              st.value("unit_system", std::string());
    }
    else if (targetMode == 7)
    {
        const std::string tDump = (st.contains("pcb_text") && st["pcb_text"].is_object())
                                      ? st["pcb_text"].dump()
                                      : std::string();
        sig = "T|" + tDump + "|" + st.value("unit_system", std::string()) + "|" +
              std::to_string(m_forceNativeView ? 1 : 0);
    }
    else if (targetMode == 6)
    {
        sig = "P|" + st["page"].dump();
    }
    else if (targetMode == 5)
    {
        sig = "F|" + st.value("uuid", std::string()) + "|" +
              (st.contains("field") ? st["field"].dump() : std::string()) + "|" +
              st.value("unit_system", std::string());
    }
    else if (targetMode == 4)
    {
        sig = "R|" + (st.contains("routing") ? st["routing"].dump() : std::string()) + "|" +
              st.value("unit_system", std::string());
    }
    else if (targetMode == 3)
    {
        const uint64_t ver = (st.contains("measure") && st["measure"].is_object())
                                 ? st["measure"].value("version", static_cast<uint64_t>(0))
                                 : 0;
        sig = "M|" + std::to_string(ver) + "|" + st.value("unit_system", std::string());
    }
    else if (targetMode == 2)
    {
        sig = "D|" + st.value("uuid", std::string()) + "|" +
              (st.contains("dim") ? st["dim"].dump() : std::string()) + "|" +
              std::to_string(m_forceNativeView ? 1 : 0);
    }
    else if (targetMode == 1)
    {
        sig = "C|" + st.value("uuid", std::string()) + "|" +
              st.value("ref", std::string()) + "|" +
              st.value("value", std::string()) + "|" +
              st.value("footprint", std::string()) + "|" +
              st.value("layer", std::string()) + "|" +
              st.value("unit_system", std::string()) + "|" +
              std::to_string(st.value("x_mm", 0.0)) + "|" +
              std::to_string(st.value("y_mm", 0.0)) + "|" +
              std::to_string(st.value("rotation_deg", 0.0)) + "|" +
              std::to_string(st.value("locked", false) ? 1 : 0) + "|" +
              std::to_string(st.value("dnp", false) ? 1 : 0) + "|" +
              std::to_string(m_forceNativeView ? 1 : 0);
    }
    else
    {
        std::string extra;
        if (st.contains("board_summary") && st["board_summary"].is_object())
            extra += "|" + st["board_summary"].dump();
        if (st.contains("selection_summary") && st["selection_summary"].is_object())
            extra += "|" + st["selection_summary"].dump();
        sig = "N|" + std::to_string(selCount) + "|" + st.value("unit_system", std::string()) + "|" +
              std::to_string(m_forceNativeView ? 1 : 0) + extra;
    }

    // An embedded narrow layout starts with Properties hidden. Do not
    // build its board overview (or consume its first refresh) until visible.
    if (pcb && targetMode == 0 && !m_multiAlignBar && !IsShownOnScreen()) return;
    if (!aForce && sig == m_lastSelStateKey) return;
    ensureInspector(targetMode);
    const bool switchedMode = (targetMode != m_activePropMode);
    const bool selCountChanged = (targetMode == 0 && selCount != m_lastNativeSelCount);
    m_lastSelStateKey       = sig;
    m_activePropMode        = targetMode;
    m_lastNativeSelCount    = selCount;

    if (switchedMode || selCountChanged)
    {
        m_forceNativeView = false;
        if (m_compInspector) m_compInspector->SetSubTabToGeneralIfNative();
        if (m_dimInspector)  m_dimInspector->SetSubTabToGeneralIfNative();
        if (m_textInspector) m_textInspector->SetSubTabToGeneralIfNative();
        if (m_schTextInspector) m_schTextInspector->SetSubTabToGeneralIfNative();
        if (m_zoneInspector) m_zoneInspector->SetSubTabToGeneralIfNative();
        if (m_multiAlignBar) m_multiAlignBar->SetNativeRawExpanded(false);
    }

    const bool showRouting    = (targetMode == 4);
    const bool showMeander    = (targetMode == 11);
    const bool showDrawPreset = (targetMode == 8);
    const bool showZoneHdr    = (targetMode == 9);
    const bool showZoneBody   = (targetMode == 9) && !m_forceNativeView;
    const bool showMeasure    = (targetMode == 3);
    const bool showTextHdr    = (targetMode == 7);
    const bool showTextBody   = (targetMode == 7) && (textActive || !m_forceNativeView);
    const bool showSchTextHdr = (targetMode == 10);
    const bool showSchTextBody = (targetMode == 10) && !m_forceNativeView;
    const bool showField      = (targetMode == 5);
    const bool showSchPage    = (targetMode == 6);
    const bool showDimHdr     = (targetMode == 2);
    const bool showDimBody    = (targetMode == 2) && !m_forceNativeView;
    const bool showCompHdr    = (targetMode == 1);
    const bool showCompBody   = (targetMode == 1) && !m_forceNativeView;
    const bool isPcbNativeMode = (targetMode == 0) && (m_multiAlignBar != nullptr);
    const bool isPcbIdleOrMulti = isPcbNativeMode && (selCount == 0 || selCount >= 2);
    const bool showMultiBar = isPcbNativeMode && (selCount == 0 || selCount >= 1);
    const bool showNative   = !showRouting && !showMeander && !showDrawPreset && !showZoneBody && !showMeasure && !showTextBody && !showSchTextBody && !showField && !showSchPage && !showDimBody && !showCompBody
                              && !isPcbIdleOrMulti;

    auto* propSz = m_propContainer->GetSizer();
    bool  layoutChanged = switchedMode || selCountChanged;

    auto syncPanelVis = [&](wxWindow* aPanel, bool aShow, int aProp = -1)
    {
        if (!aPanel) return;
        if (aPanel->IsShown() != aShow)
        {
            aPanel->Show(aShow);
            layoutChanged = true;
        }
        if (aProp >= 0 && propSz)
        {
            if (wxSizerItem* item = propSz->GetItem(aPanel); item && item->GetProportion() != aProp)
            {
                item->SetProportion(aProp);
                layoutChanged = true;
            }
        }
    };

    // Only freeze/layout the dock container when switching inspector panels or sizer proportions;
    // in-place property edits within the SAME panel update silently without repainting all siblings!
    const bool needContainerLock = layoutChanged || aForce ||
        (m_propertiesPanel && m_propertiesPanel->IsShown() != showNative);
    std::unique_ptr<wxWindowUpdateLocker> containerLock;
    if (needContainerLock)
    {
        containerLock = std::make_unique<wxWindowUpdateLocker>(m_propContainer);
    }

    if (m_textInspector)
    {
        if (showTextHdr) m_textInspector->UpdateFromStateJson(st);
        syncPanelVis(m_textInspector, showTextHdr, showTextBody ? 1 : 0);
    }

    if (m_schPageInspector)
    {
        if (showSchPage) m_schPageInspector->UpdateFromStateJson(st);
        syncPanelVis(m_schPageInspector, showSchPage);
    }

    if (m_schTextInspector)
    {
        if (showSchTextHdr) m_schTextInspector->UpdateFromStateJson(st);
        syncPanelVis(m_schTextInspector, showSchTextHdr, showSchTextBody ? 1 : 0);
    }

    if (m_fieldInspector)
    {
        if (showField) m_fieldInspector->UpdateFromStateJson(st);
        syncPanelVis(m_fieldInspector, showField);
    }

    if (m_routingPanel)
    {
        if (showRouting) m_routingPanel->UpdateFromStateJson(st);
        syncPanelVis(m_routingPanel, showRouting);
    }

    if (m_meanderPanel)
    {
        if (showMeander) m_meanderPanel->UpdateFromStateJson(st);
        syncPanelVis(m_meanderPanel, showMeander);
    }

    if (m_drawPresetPanel)
    {
        if (showDrawPreset) m_drawPresetPanel->UpdateFromStateJson(st);
        syncPanelVis(m_drawPresetPanel, showDrawPreset);
    }

    if (m_zoneInspector)
    {
        if (showZoneHdr) m_zoneInspector->UpdateFromStateJson(st);
        syncPanelVis(m_zoneInspector, showZoneHdr, showZoneBody ? 1 : 0);
    }

    if (m_measurePanel)
    {
        if (showMeasure) m_measurePanel->UpdateFromStateJson(st);
        syncPanelVis(m_measurePanel, showMeasure);
    }

    if (m_dimInspector)
    {
        if (showDimHdr) m_dimInspector->UpdateFromStateJson(st);
        syncPanelVis(m_dimInspector, showDimHdr, showDimBody ? 1 : 0);
    }

    if (m_compInspector)
    {
        if (showCompHdr) m_compInspector->UpdateFromStateJson(st);
        syncPanelVis(m_compInspector, showCompHdr, showCompBody ? 1 : 0);
    }

    if (m_multiAlignBar)
    {
        if (showMultiBar)
        {
            m_multiAlignBar->UpdateFromStateJson(st);
        }
        syncPanelVis(m_multiAlignBar, showMultiBar, isPcbIdleOrMulti ? 1 : 0);
    }

    if (m_propertiesPanel)
    {
        const bool wasShown = m_propertiesPanel->IsShown();
        if (wasShown != showNative)
        {
            m_propertiesPanel->Show(showNative);
            layoutChanged = true;
        }
        if (showNative && (!wasShown || aForce || switchedMode))
        {
            wxShowEvent se(m_propertiesPanel->GetId(), true);
            se.SetEventObject(m_propertiesPanel);
            m_propertiesPanel->ProcessWindowEvent(se);
            m_propertiesPanel->SendSizeEvent();
        }
    }

    if (layoutChanged || aForce)
    {
        m_propContainer->Layout();
        if (m_contentHost) m_contentHost->Layout();
        Layout();
    }
    containerLock.reset();
#ifdef __WXMSW__
    if (needContainerLock && m_propContainer && m_propContainer->IsShownOnScreen())
    {
        if (HWND propHwnd = static_cast<HWND>(m_propContainer->GetHWND()))
        {
            ::RedrawWindow(propHwnd, nullptr, nullptr,
                           RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        }
    }
#endif
}

void LIXTEEN_PROP_LIB_DOCK_HOST::ApplyTheme(bool aDark)
{
    m_dark = aDark;
    const MacThemePalette pal = GetMacPalette(aDark);
    SetBackgroundColour(pal.chromeBg);
    if (m_contentHost) m_contentHost->SetBackgroundColour(pal.chromeBg);
    if (m_propContainer) m_propContainer->SetBackgroundColour(pal.chromeBg);
    if (m_routingPanel) m_routingPanel->ApplyTheme(aDark);
    if (m_meanderPanel) m_meanderPanel->ApplyTheme(aDark);
    if (m_drawPresetPanel) m_drawPresetPanel->ApplyTheme(aDark);
    if (m_zoneInspector) m_zoneInspector->ApplyTheme(aDark);
    if (m_textInspector) m_textInspector->ApplyTheme(aDark);
    if (m_measurePanel) m_measurePanel->ApplyTheme(aDark);
    if (m_dimInspector) m_dimInspector->ApplyTheme(aDark);
    if (m_compInspector) m_compInspector->ApplyTheme(aDark);
    if (m_fieldInspector) m_fieldInspector->ApplyTheme(aDark);
    if (m_schTextInspector) m_schTextInspector->ApplyTheme(aDark);
    if (m_schPageInspector) m_schPageInspector->ApplyTheme(aDark);
    if (m_multiAlignBar) m_multiAlignBar->ApplyTheme(aDark);
    if (m_libraryPanel) m_libraryPanel->ApplyTheme(aDark);
    if (m_tabStrip) m_tabStrip->ApplyMode(LixteenGetActiveThemeMode());
    if (m_propertiesPanel && m_propertiesPanel->IsShownOnScreen())
    {
        wxShowEvent se(m_propertiesPanel->GetId(), true);
        se.SetEventObject(m_propertiesPanel);
        m_propertiesPanel->ProcessWindowEvent(se);
    }
    Layout();
    Refresh(false);
}

}  // namespace lixteen::wb
