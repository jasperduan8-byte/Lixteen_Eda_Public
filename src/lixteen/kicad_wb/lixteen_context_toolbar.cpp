#include "kicad_wb/lixteen_context_toolbar.h"

#include "kicad_wb/cloud/lixteen_cloud_account_panel.h"
#include "kicad_wb/cloud/lixteen_cloud_avatar_widgets.h"
#include "kicad_wb/lixteen_canvas_link_bar.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_split_workspace.h"
#include "kicad_wb/lixteen_workbench_host.h"

#include "kicad_id.h"
#include "kicad_manager_frame.h"

#include <frame_type.h>
#include <kiway.h>
#include <wx/dcbuffer.h>
#include <wx/dcclient.h>
#include <wx/filename.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/weakref.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace
{

using lixteen::wb::LixteenMenuEntry;
using lixteen::wb::MacButtonVariant;
using lixteen::wb::MacIconId;
using lixteen::wb::MacSegmentedControl;
using lixteen::wb::MacSemanticTint;
using lixteen::wb::MacThemePalette;
using lixteen::wb::MacToolbarButton;
using lixteen::wb::MacVerticalDivider;
using lixteen::wb::ShowLixteenPopupMenu;
using lixteen::wb::WorkbenchSplitMode;

MacIconId MacIconForQuickCategory(std::string_view aCategoryId)
{
    if (aCategoryId == "basic")
        return MacIconId::QuickPassive;
    if (aCategoryId == "mos")
        return MacIconId::MosTransistor;
    if (aCategoryId == "ic")
        return MacIconId::ChipIc;
    if (aCategoryId == "power")
        return MacIconId::QuickGround;
    return MacIconId::QuickConnector;
}

wxColour BlendChromeCol(const wxColour& aA, const wxColour& aB, double aT)
{
    const double t = std::clamp(aT, 0.0, 1.0);
    auto mix = [&](int a0, int a1) -> unsigned char
    {
        return static_cast<unsigned char>(std::clamp(
            static_cast<int>(std::lround(a0 + (a1 - a0) * t)), 0, 255));
    };
    return wxColour(mix(aA.Red(), aB.Red()),
                    mix(aA.Green(), aB.Green()),
                    mix(aA.Blue(), aB.Blue()));
}

wxColour ComputeStudioTrayBg(const MacThemePalette& aPal)
{
    // Authentic macOS Sequoia Unified Toolbar: borderless clusters resting seamlessly on chromeBg
    return aPal.chromeBg;
}

class MacChromeBarPanel : public wxPanel
{
public:
    explicit MacChromeBarPanel(wxWindow* aParent) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                    wxNO_BORDER | wxCLIP_CHILDREN)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_ARROW));
        Bind(wxEVT_PAINT, &MacChromeBarPanel::onPaint, this);
    }

    void ApplyTheme(bool aDark)
    {
        m_dark                    = aDark;
        const MacThemePalette pal = lixteen::wb::GetMacPalette(aDark);
        SetBackgroundColour(pal.chromeBg);
        Refresh();
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxPaintDC    dc(this);
        const wxSize sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }
        const MacThemePalette pal    = lixteen::wb::GetMacPalette(m_dark);
        const int             slot   = std::clamp(static_cast<int>(pal.mode), 0, 2);
        const int             dpi100 = FromDIP(100);
        auto&                 c      = m_cache[slot];
        if (!c.bmp.IsOk() || c.sz != sz || c.dpi100 != dpi100)
        {
            c.bmp    = wxBitmap(sz.x, sz.y, 24);
            c.sz     = sz;
            c.dpi100 = dpi100;
            if (c.bmp.IsOk())
            {
                wxMemoryDC     mdc(c.bmp);
                // Seamless macOS Sequoia flat-frosted unified toolbar chrome
                mdc.SetBackground(wxBrush(pal.chromeBg));
                mdc.Clear();
                mdc.SetPen(wxPen(pal.hairline, 1));
                mdc.DrawLine(0, sz.y - 1, sz.x, sz.y - 1);
            }
        }
        if (c.bmp.IsOk())
        {
            dc.DrawBitmap(c.bmp, 0, 0, false);
        }
    }

    struct CacheSlot
    {
        wxBitmap bmp;
        wxSize   sz;
        int      dpi100 = 0;
    };
    CacheSlot m_cache[3];
    bool      m_dark = true;
};

class MacGroupTrayPanel : public wxPanel
{
public:
    explicit MacGroupTrayPanel(wxWindow* aParent) :
            wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                    wxNO_BORDER | wxCLIP_CHILDREN)
    {
        SetName(wxS("LixteenSkipTheme"));
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetCursor(wxCursor(wxCURSOR_ARROW));
        Bind(wxEVT_PAINT, &MacGroupTrayPanel::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void ApplyTheme(bool aDark)
    {
        m_dark                    = aDark;
        const MacThemePalette pal = lixteen::wb::GetMacPalette(aDark);
        SetBackgroundColour(ComputeStudioTrayBg(pal));
        Refresh();
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxPaintDC    dc(this);
        const wxSize sz = GetClientSize();
        if (sz.x <= 0 || sz.y <= 0)
        {
            return;
        }
        const MacThemePalette pal    = lixteen::wb::GetMacPalette(m_dark);
        const int             slot   = std::clamp(static_cast<int>(pal.mode), 0, 2);
        const int             dpi100 = FromDIP(100);
        auto&                 c      = m_cache[slot];
        if (!c.bmp.IsOk() || c.sz != sz || c.dpi100 != dpi100)
        {
            c.bmp    = wxBitmap(sz.x, sz.y, 24);
            c.sz     = sz;
            c.dpi100 = dpi100;
            if (c.bmp.IsOk())
            {
                wxMemoryDC mdc(c.bmp);
                // Borderless macOS Sequoia toolbar cluster (no recessed grey rectangular tray box)
                mdc.SetBackground(wxBrush(pal.chromeBg));
                mdc.Clear();
            }
        }
        if (c.bmp.IsOk())
        {
            dc.DrawBitmap(c.bmp, 0, 0, false);
        }
    }

    struct CacheSlot
    {
        wxBitmap bmp;
        wxSize   sz;
        int      dpi100 = 0;
    };
    CacheSlot m_cache[3];
    bool      m_dark = true;
};

LixteenMenuEntry MakeAction(const char* aLabel,
                            std::function<void()> aFn,
                            MacIconId aIcon = MacIconId::None,
                            MacSemanticTint aTint = MacSemanticTint::None,
                            const char* aHint = nullptr)
{
    LixteenMenuEntry e;
    e.kind   = LixteenMenuEntry::Kind::Action;
    e.label  = wxString::FromUTF8(aLabel);
    e.icon   = aIcon;
    e.tint   = aTint;
    e.action = std::move(aFn);
    if (aHint && *aHint)
    {
        e.shortcutHint = wxString::FromUTF8(aHint);
    }
    return e;
}

LixteenMenuEntry MakeCheck(const char* aLabel,
                           bool aChecked,
                           bool aRadio,
                           std::function<void()> aFn,
                           MacIconId aIcon = MacIconId::None,
                           MacSemanticTint aTint = MacSemanticTint::None,
                           const char* aHint = nullptr)
{
    LixteenMenuEntry e = MakeAction(aLabel, std::move(aFn), aIcon, aTint, aHint);
    e.checkable        = true;
    e.checked          = aChecked;
    e.radio            = aRadio;
    return e;
}

LixteenMenuEntry MakeSep()
{
    LixteenMenuEntry e;
    e.kind = LixteenMenuEntry::Kind::Separator;
    return e;
}

LixteenMenuEntry MakeHeader(const char* aLabel, MacSemanticTint aTint = MacSemanticTint::None)
{
    LixteenMenuEntry e;
    e.kind  = LixteenMenuEntry::Kind::SectionHeader;
    e.label = wxString::FromUTF8(aLabel);
    e.tint  = aTint;
    return e;
}

}  // namespace

LIXTEEN_CONTEXT_TOOLBAR::LIXTEEN_CONTEXT_TOOLBAR(wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost) :
        wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN),
        m_host(aHost)
{
    SetName(wxS("LixteenSkipTheme"));
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetCursor(wxCursor(wxCURSOR_ARROW));
    Bind(wxEVT_PAINT, [this](wxPaintEvent&)
    {
        wxPaintDC dc(this);
        const MacThemePalette pal = lixteen::wb::GetMacPalette(m_darkTheme);
        dc.SetBackground(wxBrush(pal.chromeBg));
        dc.Clear();
    });

    m_mainSizer   = new wxBoxSizer(wxVERTICAL);
    m_topBarPanel = new MacChromeBarPanel(this);
    m_topBarPanel->SetMinSize(wxSize(-1, FromDIP(LixteenScaleUiDip(44))));
    m_topRowSizer = new wxBoxSizer(wxHORIZONTAL);

    // =========================================================================
    // 1. Left Cluster: Sidebar Toggle + View Switcher + [Document & Split Tray]
    // =========================================================================
    m_leftSidebarBtn = new MacToolbarButton(m_topBarPanel, wxID_ANY, wxEmptyString,
                                            MacIconId::SidebarLeft, MacButtonVariant::QuickChip);
    m_leftSidebarBtn->SetSemanticTint(MacSemanticTint::Blue);
    m_leftSidebarBtn->SetMinHeightDip(28);
    m_leftSidebarBtn->SetToolTip(wxString::FromUTF8("展开 / 收起左侧工程导航栏"));
    m_leftSidebarBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ToggleProjectTreePane();
        }
    });
    m_staticButtons.push_back(m_leftSidebarBtn);
    m_topRowSizer->Add(m_leftSidebarBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    std::vector<MacSegmentedControl::SegmentItem> segments = {
        {MacIconId::HomeWelcome, wxString::FromUTF8("欢迎"), wxString::FromUTF8("切换到工程欢迎主页")},
        {MacIconId::Schematic, wxString::FromUTF8("原理图"), wxString::FromUTF8("打开或切换到原理图编辑视图 (Alt+1 · 对侧联动跳转 F4)")},
        {MacIconId::PcbBoard, wxString::FromUTF8("PCB"), wxString::FromUTF8("打开或切换到 PCB 编辑视图 (Alt+2 · 对侧联动跳转 F4)")},
    };
    m_viewSegmented = new MacSegmentedControl(m_topBarPanel, wxID_ANY, std::move(segments));
    m_viewSegmented->SetSegmentMetricsDip(40, 28);
    m_viewSegmented->SetOnChanged([this](int aIdx)
    {
        if (!m_host)
        {
            return;
        }
        bool ok = false;
        if (aIdx == 0)
        {
            ok = m_host->SwitchToDocumentKind(lixteen::workbench::DocumentKind::Welcome);
        }
        else if (aIdx == 1)
        {
            ok = m_host->SwitchToOrOpenPlayer(FRAME_SCH);
        }
        else if (aIdx == 2)
        {
            ok = m_host->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR);
        }
        if (!ok)
        {
            SyncChromeState();
        }
    });
    m_topRowSizer->Add(m_viewSegmented, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_docNavTray = new MacGroupTrayPanel(m_topBarPanel);
    m_groupTrays.push_back(m_docNavTray);
    m_docNavOuterSizer = new wxBoxSizer(wxVERTICAL);
    auto* docNavOuter  = m_docNavOuterSizer;
    auto* docNavRow    = new wxBoxSizer(wxHORIZONTAL);

    m_breadcrumbBtn = new MacToolbarButton(
        m_docNavTray, wxID_ANY, wxEmptyString,
        MacIconId::DocumentSheet, MacButtonVariant::QuickChip);
    m_breadcrumbBtn->SetUseParentBg(true);
    m_breadcrumbBtn->SetMinHeightDip(26);
    m_breadcrumbBtn->SetToolTip(wxString::FromUTF8("当前项目与图纸 · 下拉按项目切换「原理图图纸」页码与「PCB 电路板」"));
    m_breadcrumbBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (!m_host)
        {
            return;
        }
        if (!m_host->WorkspaceProjects().empty())
        {
            m_host->ShowProjectGroupedDocumentMenu(
                m_breadcrumbBtn, wxPoint(0, m_breadcrumbBtn->GetSize().y + FromDIP(4)));
        }
        else if (m_currentKind == lixteen::workbench::DocumentKind::Schematic)
        {
            showSheetMenu(m_breadcrumbBtn);
        }
        else if (m_currentKind == lixteen::workbench::DocumentKind::Welcome)
        {
            m_host->SwitchToOrOpenPlayer(FRAME_SCH);
        }
    });
    m_breadcrumbBtn->Hide();
    m_staticButtons.push_back(m_breadcrumbBtn);
    docNavRow->Add(m_breadcrumbBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_closeDocBtn = new MacToolbarButton(
        m_docNavTray, wxID_ANY, wxString::FromUTF8("×"),
        MacIconId::None, MacButtonVariant::QuickChip);
    m_closeDocBtn->SetUseParentBg(true);
    m_closeDocBtn->SetMinHeightDip(26);
    m_closeDocBtn->SetToolTip(wxString::FromUTF8("关闭当前图纸 (Ctrl+F4) · 仅关闭图纸，不关闭工程"));
    m_closeDocBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            (void)m_host->CloseActiveDocument();
        }
    });
    m_closeDocBtn->Hide();
    m_staticButtons.push_back(m_closeDocBtn);
    docNavRow->Add(m_closeDocBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_splitViewBtn = new MacToolbarButton(
        m_docNavTray, wxID_ANY, wxString::FromUTF8("分屏"),
        MacIconId::SplitScreen, MacButtonVariant::QuickChip);
    m_splitViewBtn->SetUseParentBg(true);
    m_splitViewBtn->SetMinHeightDip(26);
    m_splitViewBtn->SetSplitDropdown(true);
    m_splitViewBtn->SetSemanticTint(MacSemanticTint::Teal);
    m_splitViewBtn->SetToolTip(wxString::FromUTF8("点击快速开启/退出分屏 · 下拉切换双原理图/上下分屏/三联视图"));
    m_splitViewBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ToggleQuickSplitView();
        }
    });
    m_splitViewBtn->SetOnDropdown([this]()
    {
        showSplitViewMenu(m_splitViewBtn);
    });
    m_staticButtons.push_back(m_splitViewBtn);
    docNavRow->Add(m_splitViewBtn, 0, wxALIGN_CENTER_VERTICAL);

    docNavOuter->Add(docNavRow, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(3));
    m_docNavTray->SetSizer(docNavOuter);
    docNavOuter->SetMinSize(wxSize(-1, FromDIP(32)));
    m_topRowSizer->Add(m_docNavTray, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_topRowSizer->AddStretchSpacer(1);

    // =========================================================================
    // 2. Center Adaptive Tray: Welcome Suites | Schematic Hubs | PCB Hubs
    // =========================================================================
    m_contextContainer = new MacGroupTrayPanel(m_topBarPanel);
    m_groupTrays.push_back(m_contextContainer);
    m_ctxOuterSizer    = new wxBoxSizer(wxVERTICAL);
    auto* ctxOuterSizer = m_ctxOuterSizer;
    m_contextSizer      = new wxBoxSizer(wxHORIZONTAL);

    // 2A. Welcome Suite Launchers (preserves M1 welcome_toolbar_actions)
    m_welcomeContextPanel = new wxPanel(m_contextContainer, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    m_welcomeContextPanel->SetName(wxS("LixteenSkipTheme"));
    auto* welCtxSizer = new wxBoxSizer(wxHORIZONTAL);
    auto  addWelcomeChip = [&](const char* aLabel, MacIconId aIcon, MacSemanticTint aTint,
                              const char* aTip, const char* aSuiteAction)
    {
        auto* btn = new MacToolbarButton(
            m_welcomeContextPanel, wxID_ANY, wxString::FromUTF8(aLabel),
            aIcon, MacButtonVariant::QuickChip);
        btn->SetUseParentBg(true);
        btn->SetMinHeightDip(26);
        btn->SetSemanticTint(aTint);
        btn->SetToolTip(wxString::FromUTF8(aTip));
        const std::string act(aSuiteAction);
        btn->Bind(wxEVT_BUTTON, [this, act](wxCommandEvent&)
        {
            if (m_host)
            {
                m_host->RunSuiteManagerAction(act);
            }
        });
        welCtxSizer->Add(btn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));
        m_contextButtons.push_back(btn);
    };
    addWelcomeChip("符号库", MacIconId::Schematic, MacSemanticTint::Teal,
                   "打开原理图符号库编辑器", "kicad.Control.editSymbols");
    {
        auto* fpBtn = new MacToolbarButton(
            m_welcomeContextPanel, wxID_ANY, wxString::FromUTF8("封装库"),
            MacIconId::PartsDb, MacButtonVariant::QuickChip);
        fpBtn->SetUseParentBg(true);
        fpBtn->SetMinHeightDip(26);
        fpBtn->SetSemanticTint(MacSemanticTint::Violet);
        fpBtn->SetSplitDropdown(true);
        fpBtn->SetToolTip(wxString::FromUTF8("打开统一封装与元器件数据库中心 (Ctrl+Shift+L) · 下拉直达物料选型/参数核验/原生编辑器"));
        fpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            if (m_host)
            {
                m_host->OpenPartsDatabaseDialog("footprints");
            }
        });
        fpBtn->SetOnDropdown([this, fpBtn]()
        {
            showWelcomeFootprintLibMenu(fpBtn);
        });
        welCtxSizer->Add(fpBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));
        m_contextButtons.push_back(fpBtn);
    }
    addWelcomeChip("Gerber", MacIconId::FabPackage, MacSemanticTint::Copper,
                   "打开独立 Gerber 制板文件查看器", "kicad.Control.viewGerbers");
    {
        auto* calcBtn = new MacToolbarButton(
            m_welcomeContextPanel, wxID_ANY, wxString::FromUTF8("计算器"),
            MacIconId::DesignRules, MacButtonVariant::QuickChip);
        calcBtn->SetUseParentBg(true);
        calcBtn->SetMinHeightDip(26);
        calcBtn->SetSemanticTint(MacSemanticTint::Blue);
        calcBtn->SetToolTip(wxString::FromUTF8(
            "打开 Lixteen 硬件工程计算器工作室（RC/晶振/分压/并联/滤波器/DC-DC FB/阻抗/单位换算，支持正反推理）"));
        calcBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
        {
            if (m_host)
            {
                m_host->OpenEngineeringCalculatorDialog("rc_delay");
            }
        });
        welCtxSizer->Add(calcBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));
        m_contextButtons.push_back(calcBtn);
    }
    m_welcomeContextPanel->SetSizer(welCtxSizer);
    m_contextSizer->Add(m_welcomeContextPanel, 0, wxALIGN_CENTER_VERTICAL);

    // 2B. Schematic Context Cluster
    m_schContextPanel = new wxPanel(m_contextContainer, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    m_schContextPanel->SetName(wxS("LixteenSkipTheme"));
    auto* schCtxSizer = new wxBoxSizer(wxHORIZONTAL);

    // Hidden metadata holder retained for API compatibility & quick preset catalog
    m_quickPartsBar   = new wxPanel(m_schContextPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    m_quickPartsSizer = new wxBoxSizer(wxHORIZONTAL);
    const auto& quickCats = LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartCategories();
    for (const auto& cat : quickCats)
    {
        m_quickPartCategoryLabels.push_back(cat.label);
    }
    for (const auto& preset : LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartPresets())
    {
        m_quickPartLabels.push_back(preset.label);
    }
    m_quickPartsBar->SetSizer(m_quickPartsSizer);
    m_quickPartsBar->Hide();

    m_schToolsPanel = new wxPanel(m_schContextPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    m_schToolsPanel->SetName(wxS("LixteenSkipTheme"));
    auto* schToolSz = new wxBoxSizer(wxHORIZONTAL);

    m_schPartsDbBtn = new MacToolbarButton(
        m_schToolsPanel, wxID_ANY, wxString::FromUTF8("器件库"),
        MacIconId::PartsDb, MacButtonVariant::QuickChip);
    m_schPartsDbBtn->SetUseParentBg(true);
    m_schPartsDbBtn->SetMinHeightDip(26);
    m_schPartsDbBtn->SetSemanticTint(MacSemanticTint::Violet);
    m_schPartsDbBtn->SetSplitDropdown(true);
    m_schPartsDbBtn->SetToolTip(wxString::FromUTF8("器件选型与 BOM 库 (Ctrl+Shift+L)"));
    m_schPartsDbBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenPartsDatabaseDialog("parts");
        }
    });
    m_schPartsDbBtn->SetOnDropdown([this]()
    {
        showSchematicLibraryMenu(m_schPartsDbBtn);
    });
    m_contextButtons.push_back(m_schPartsDbBtn);
    schToolSz->Add(m_schPartsDbBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_schToolsBtn = new MacToolbarButton(
        m_schToolsPanel, wxID_ANY, wxString::FromUTF8("工具"),
        MacIconId::Properties, MacButtonVariant::QuickChip);
    m_schToolsBtn->SetUseParentBg(true);
    m_schToolsBtn->SetMinHeightDip(26);
    m_schToolsBtn->SetSemanticTint(MacSemanticTint::Teal);
    m_schToolsBtn->SetHasDropdown(true);
    m_schToolsBtn->SetToolTip(wxString::FromUTF8("2D 测量、连续引线、等距分布与显隐辅助"));
    m_schToolsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        showSchematicToolsMenu(m_schToolsBtn);
    });
    m_contextButtons.push_back(m_schToolsBtn);
    schToolSz->Add(m_schToolsBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_schSettingsBtn = new MacToolbarButton(
        m_schToolsPanel, wxID_ANY, wxString::FromUTF8("规则设置"),
        MacIconId::DesignRules, MacButtonVariant::QuickChip);
    m_schSettingsBtn->SetUseParentBg(true);
    m_schSettingsBtn->SetMinHeightDip(26);
    m_schSettingsBtn->SetSemanticTint(MacSemanticTint::Blue);
    m_schSettingsBtn->SetSplitDropdown(true);
    m_schSettingsBtn->SetToolTip(wxString::FromUTF8("原理图规则、ERC 检查级别与网络对"));
    m_schSettingsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenSchematicSetupDialog();
        }
    });
    m_schSettingsBtn->SetOnDropdown([this]()
    {
        showSchematicSettingsMenu(m_schSettingsBtn);
    });
    m_contextButtons.push_back(m_schSettingsBtn);
    schToolSz->Add(m_schSettingsBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_schFilterPillBtn = new MacToolbarButton(
        m_schToolsPanel, wxID_ANY, wxString::FromUTF8("筛选"),
        MacIconId::FilterFunnel, MacButtonVariant::QuickChip);
    m_schFilterPillBtn->SetUseParentBg(true);
    m_schFilterPillBtn->SetMinHeightDip(26);
    m_schFilterPillBtn->SetSemanticTint(MacSemanticTint::Amber);
    m_schFilterPillBtn->SetToolTip(wxString::FromUTF8("显隐原理图选择筛选器（按器件/导线/标号/引脚/文本精准过滤）"));
    m_schFilterPillBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ToggleActiveSelectionFilter();
        }
    });
    m_staticButtons.push_back(m_schFilterPillBtn);
    schToolSz->Add(m_schFilterPillBtn, 0, wxALIGN_CENTER_VERTICAL);

    m_schToolsPanel->SetSizer(schToolSz);
    schCtxSizer->Add(m_schToolsPanel, 0, wxALIGN_CENTER_VERTICAL);
    m_schContextPanel->SetSizer(schCtxSizer);
    m_contextSizer->Add(m_schContextPanel, 0, wxALIGN_CENTER_VERTICAL);

    // 2C. PCB Context Cluster (Stackup + Rules + NetPairs + mm/mil + Tools + Layers + Filter)
    m_pcbContextPanel = new wxPanel(m_contextContainer, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    m_pcbContextPanel->SetName(wxS("LixteenSkipTheme"));
    auto* pcbCtxSizer = new wxBoxSizer(wxHORIZONTAL);

    m_pcbStackupBtn = new MacToolbarButton(
        m_pcbContextPanel, wxID_ANY, wxString::FromUTF8("层叠设置"),
        MacIconId::LayersStack, MacButtonVariant::QuickChip);
    m_pcbStackupBtn->SetUseParentBg(true);
    m_pcbStackupBtn->SetMinHeightDip(26);
    m_pcbStackupBtn->SetSemanticTint(MacSemanticTint::Green);
    m_pcbStackupBtn->SetToolTip(wxString::FromUTF8("层叠设置（层数、板厚、嘉立创叠构）"));
    m_pcbStackupBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenBoardSetupDialog("stackup");
        }
    });
    m_contextButtons.push_back(m_pcbStackupBtn);
    pcbCtxSizer->Add(m_pcbStackupBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_pcbSettingsBtn = new MacToolbarButton(
        m_pcbContextPanel, wxID_ANY, wxString::FromUTF8("规则设置"),
        MacIconId::DesignRules, MacButtonVariant::QuickChip);
    m_pcbSettingsBtn->SetUseParentBg(true);
    m_pcbSettingsBtn->SetMinHeightDip(26);
    m_pcbSettingsBtn->SetSemanticTint(MacSemanticTint::Copper);
    m_pcbSettingsBtn->SetSplitDropdown(true);
    m_pcbSettingsBtn->SetToolTip(wxString::FromUTF8("DRC 安全间距、阻抗容差、线宽过孔与自定义规则"));
    m_pcbSettingsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenBoardSetupDialog("constraints");
        }
    });
    m_pcbSettingsBtn->SetOnDropdown([this]()
    {
        showPcbSettingsMenu(m_pcbSettingsBtn);
    });
    m_contextButtons.push_back(m_pcbSettingsBtn);
    pcbCtxSizer->Add(m_pcbSettingsBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_pcbNetPairBtn = new MacToolbarButton(
        m_pcbContextPanel, wxID_ANY, wxString::FromUTF8("网络对"),
        MacIconId::DiffPair, MacButtonVariant::QuickChip);
    m_pcbNetPairBtn->SetUseParentBg(true);
    m_pcbNetPairBtn->SetMinHeightDip(26);
    m_pcbNetPairBtn->SetSemanticTint(MacSemanticTint::Teal);
    m_pcbNetPairBtn->SetToolTip(wxString::FromUTF8("网络分类、差分对与阻抗线宽设置"));
    m_pcbNetPairBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->OpenBoardSetupDialog("netclasses");
        }
    });
    m_contextButtons.push_back(m_pcbNetPairBtn);
    pcbCtxSizer->Add(m_pcbNetPairBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_pcbUnitBtn = new MacToolbarButton(
        m_pcbContextPanel, wxID_ANY, wxString::FromUTF8("mm"),
        MacIconId::GridUnit, MacButtonVariant::QuickChip);
    m_pcbUnitBtn->SetUseParentBg(true);
    m_pcbUnitBtn->SetMinHeightDip(26);
    m_pcbUnitBtn->SetSemanticTint(MacSemanticTint::Amber);
    m_pcbUnitBtn->SetSplitDropdown(true);
    m_pcbUnitBtn->SetToolTip(wxString::FromUTF8("一键切换 PCB 单位 (mm ⇄ mil) · 下拉打开单位换算器"));
    m_pcbUnitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ToggleActiveEditorUnits();
            SyncChromeState();
        }
    });
    m_pcbUnitBtn->SetOnDropdown([this]()
    {
        if (!m_host || !m_pcbUnitBtn)
        {
            return;
        }
        std::vector<LixteenMenuEntry> items = {
            MakeHeader("PCB 单位切换与换算", MacSemanticTint::Amber),
            MakeCheck("毫米 (mm)", m_host->IsActivePcbMetricUnits(), true,
                      [h = m_host]() {
                          if (!h->IsActivePcbMetricUnits()) h->ToggleActiveEditorUnits();
                      }, MacIconId::GridUnit, MacSemanticTint::Blue),
            MakeCheck("密耳 (mil)", !m_host->IsActivePcbMetricUnits(), true,
                      [h = m_host]() {
                          if (h->IsActivePcbMetricUnits()) h->ToggleActiveEditorUnits();
                      }, MacIconId::GridUnit, MacSemanticTint::Amber),
            MakeSep(),
            MakeAction("mm ⇄ mil 单位换算器...", [h = m_host]() { h->ShowUnitConverterDialog(); },
                       MacIconId::MeasureRuler, MacSemanticTint::Teal),
        };
        ShowLixteenPopupMenu(m_pcbUnitBtn, items);
    });
    m_contextButtons.push_back(m_pcbUnitBtn);
    pcbCtxSizer->Add(m_pcbUnitBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_pcbToolsBtn = new MacToolbarButton(
        m_pcbContextPanel, wxID_ANY, wxString::FromUTF8("工具"),
        MacIconId::RouteTrack, MacButtonVariant::QuickChip);
    m_pcbToolsBtn->SetUseParentBg(true);
    m_pcbToolsBtn->SetMinHeightDip(26);
    m_pcbToolsBtn->SetSemanticTint(MacSemanticTint::Blue);
    m_pcbToolsBtn->SetHasDropdown(true);
    m_pcbToolsBtn->SetToolTip(wxString::FromUTF8("2D 测量、扇出、覆铜管理、泪滴与批量修线"));
    m_pcbToolsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        showPcbToolsMenu(m_pcbToolsBtn);
    });
    m_contextButtons.push_back(m_pcbToolsBtn);
    pcbCtxSizer->Add(m_pcbToolsBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_layersPillBtn = new MacToolbarButton(
        m_pcbContextPanel, wxID_ANY, wxString::FromUTF8("图层"),
        MacIconId::LayersStack, MacButtonVariant::QuickChip);
    m_layersPillBtn->SetUseParentBg(true);
    m_layersPillBtn->SetMinHeightDip(26);
    m_layersPillBtn->SetSplitDropdown(true);
    m_layersPillBtn->SetSemanticTint(MacSemanticTint::Green);
    m_layersPillBtn->SetToolTip(wxString::FromUTF8("左键显隐左侧图层与外观栏 · 点击下拉可同时控制底部层栏"));
    m_layersPillBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ToggleActiveLayersPane();
        }
    });
    m_layersPillBtn->SetOnDropdown([this]()
    {
        if (!m_host || !m_layersPillBtn)
            return;
        std::vector<LixteenMenuEntry> items;
        LixteenMenuEntry hdr;
        hdr.kind  = LixteenMenuEntry::Kind::SectionHeader;
        hdr.label = wxString::FromUTF8("PCB 板层显示位置与模式");
        hdr.tint  = MacSemanticTint::Green;
        items.push_back(std::move(hdr));

        LixteenMenuEntry bot;
        bot.kind      = LixteenMenuEntry::Kind::Action;
        bot.label     = wxString::FromUTF8("PCB 底部板层栏");
        bot.icon      = MacIconId::SidebarBottom;
        bot.checkable = true;
        bot.checked   = m_host->IsPcbLayersAtBottom();
        bot.action    = [h = m_host]() { h->TogglePcbLayersAtBottom(); };
        items.push_back(std::move(bot));

        LixteenMenuEntry side;
        side.kind      = LixteenMenuEntry::Kind::Action;
        side.label     = wxString::FromUTF8("PCB 图层与外观面板");
        side.icon      = MacIconId::SidebarLeft;
        side.checkable = true;
        side.checked   = m_host->IsActiveLayersPaneShown();
        side.action    = [h = m_host]() { h->ToggleActiveLayersPane(); };
        items.push_back(std::move(side));

        LixteenMenuEntry sep;
        sep.kind = LixteenMenuEntry::Kind::Separator;
        items.push_back(sep);

        LixteenMenuEntry hc;
        hc.kind   = LixteenMenuEntry::Kind::Action;
        hc.label  = wxString::FromUTF8("切换单层高亮模式");
        hc.shortcutHint = wxS("Shift+S");
        hc.icon   = MacIconId::HighContrast;
        hc.action = [h = m_host]() {
            h->ApplyPcbLayerStripPreset("toggle_high_contrast");
            h->RefreshEditorBottomStrips(true);
        };
        items.push_back(std::move(hc));

        LixteenMenuEntry setup;
        setup.kind   = LixteenMenuEntry::Kind::Action;
        setup.label  = wxString::FromUTF8("板层与叠构设置...");
        setup.icon   = MacIconId::DesignRules;
        setup.action = [h = m_host]() { h->OpenBoardSetupDialog("layers"); };
        items.push_back(std::move(setup));

        ShowLixteenPopupMenu(m_layersPillBtn, items);
    });
    m_staticButtons.push_back(m_layersPillBtn);
    pcbCtxSizer->Add(m_layersPillBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_filterPillBtn = new MacToolbarButton(
        m_pcbContextPanel, wxID_ANY, wxString::FromUTF8("筛选"),
        MacIconId::FilterFunnel, MacButtonVariant::QuickChip);
    m_filterPillBtn->SetUseParentBg(true);
    m_filterPillBtn->SetMinHeightDip(26);
    m_filterPillBtn->SetSemanticTint(MacSemanticTint::Amber);
    m_filterPillBtn->SetToolTip(wxString::FromUTF8("显隐对象筛选面板"));
    m_filterPillBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ToggleActiveSelectionFilter();
        }
    });
    m_staticButtons.push_back(m_filterPillBtn);
    pcbCtxSizer->Add(m_filterPillBtn, 0, wxALIGN_CENTER_VERTICAL);

    m_pcbContextPanel->SetSizer(pcbCtxSizer);
    m_contextSizer->Add(m_pcbContextPanel, 0, wxALIGN_CENTER_VERTICAL);

    ctxOuterSizer->Add(m_contextSizer, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(3));
    m_contextContainer->SetSizer(ctxOuterSizer);
    ctxOuterSizer->SetMinSize(wxSize(-1, FromDIP(32)));
    m_topRowSizer->Add(m_contextContainer, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(2));

    m_topRowSizer->AddStretchSpacer(1);

    // =========================================================================
    // 3. Right Global Clusters: [Engineering Actions Tray] + [Utility Controls Tray]
    // =========================================================================
    m_engActionTray = new MacGroupTrayPanel(m_topBarPanel);
    m_groupTrays.push_back(m_engActionTray);
    m_engOuterSizer = new wxBoxSizer(wxVERTICAL);
    auto* engOuter  = m_engOuterSizer;
    auto* engRow    = new wxBoxSizer(wxHORIZONTAL);

    m_spotlightBtn = new MacToolbarButton(
        m_engActionTray, wxID_ANY, wxEmptyString,
        MacIconId::SearchSpotlight, MacButtonVariant::QuickChip);
    m_spotlightBtn->SetUseParentBg(true);
    m_spotlightBtn->SetMinHeightDip(26);
    m_spotlightBtn->SetToolTip(wxString::FromUTF8("快捷查找器件、网络、引脚、图纸与命令 (Ctrl+F / Ctrl+K)"));
    m_spotlightBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ShowQuickFindDialog();
        }
    });
    m_staticButtons.push_back(m_spotlightBtn);
    engRow->Add(m_spotlightBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_syncEcoBtn = new MacToolbarButton(
        m_engActionTray, wxID_ANY, wxString::FromUTF8("同步"),
        MacIconId::SyncEco, MacButtonVariant::QuickChip);
    m_syncEcoBtn->SetUseParentBg(true);
    m_syncEcoBtn->SetMinHeightDip(26);
    m_syncEcoBtn->SetSemanticTint(MacSemanticTint::Teal);
    m_syncEcoBtn->SetSplitDropdown(true);
    m_syncEcoBtn->SetToolTip(wxString::FromUTF8("原理图 → PCB 同步与变更审查 (F8) · 勾选变更项、先审查 (绿/红点) 再同步"));
    m_syncEcoBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            (void)m_host->OpenInteractiveEcoSyncDialog(true);
        }
    });
    m_syncEcoBtn->SetOnDropdown([this]()
    {
        showSyncEcoMenu(m_syncEcoBtn);
    });
    m_staticButtons.push_back(m_syncEcoBtn);
    engRow->Add(m_syncEcoBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_checkBtn = new MacToolbarButton(
        m_engActionTray, wxID_ANY, wxString::FromUTF8("检查"),
        MacIconId::RuleCheck, MacButtonVariant::QuickChip);
    m_checkBtn->SetUseParentBg(true);
    m_checkBtn->SetMinHeightDip(26);
    m_checkBtn->SetSemanticTint(MacSemanticTint::Green);
    m_checkBtn->SetSplitDropdown(true);
    m_checkBtn->SetToolTip(wxString::FromUTF8("运行规则检查 (F7) · 下拉查看更多检查与报告选项"));
    m_checkBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (!m_host)
        {
            return;
        }
        if (m_currentKind == lixteen::workbench::DocumentKind::Schematic)
        {
            m_host->OpenInteractiveErcDialog();
        }
        else if (m_currentKind == lixteen::workbench::DocumentKind::Pcb)
        {
            m_host->OpenInteractiveDrcDialog();
        }
        else
        {
            m_host->OpenInteractiveDrcDialog();
        }
    });
    m_checkBtn->SetOnDropdown([this]()
    {
        showCheckVerifyMenu(m_checkBtn);
    });
    m_staticButtons.push_back(m_checkBtn);
    engRow->Add(m_checkBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_aiCheckBtn = new MacToolbarButton(
        m_engActionTray, wxID_ANY, wxString::FromUTF8("AI审查"),
        MacIconId::AiSparkles, MacButtonVariant::QuickChip);
    m_aiCheckBtn->SetUseParentBg(true);
    m_aiCheckBtn->SetMinHeightDip(26);
    m_aiCheckBtn->SetSemanticTint(MacSemanticTint::Violet);
    m_aiCheckBtn->SetToolTip(wxString::FromUTF8("使用大模型 AI 执行深度硬件设计规范审查 (Ctrl+Shift+A)"));
    m_aiCheckBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->TriggerAiDesignReview();
        }
    });
    m_staticButtons.push_back(m_aiCheckBtn);
    engRow->Add(m_aiCheckBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_fabExportBtn = new MacToolbarButton(
        m_engActionTray, wxID_ANY, wxString::FromUTF8("制板"),
        MacIconId::FabPackage, MacButtonVariant::QuickChip);
    m_fabExportBtn->SetUseParentBg(true);
    m_fabExportBtn->SetMinHeightDip(26);
    m_fabExportBtn->SetSemanticTint(MacSemanticTint::Copper);
    m_fabExportBtn->SetSplitDropdown(true);
    m_fabExportBtn->SetToolTip(wxString::FromUTF8("导出生产制板文件 / 原理图与 BOM 清单"));
    m_fabExportBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (!m_host)
        {
            return;
        }
        if (m_currentKind == lixteen::workbench::DocumentKind::Schematic)
        {
            showFabExportMenu(m_fabExportBtn);
        }
        else
        {
            m_host->PromptManufacturingExportDialog();
        }
    });
    m_fabExportBtn->SetOnDropdown([this]()
    {
        showFabExportMenu(m_fabExportBtn);
    });
    m_staticButtons.push_back(m_fabExportBtn);
    engRow->Add(m_fabExportBtn, 0, wxALIGN_CENTER_VERTICAL);

    engOuter->Add(engRow, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(3));
    m_engActionTray->SetSizer(engOuter);
    engOuter->SetMinSize(wxSize(-1, FromDIP(32)));
    m_topRowSizer->Add(m_engActionTray, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

    m_utilityTray = new MacGroupTrayPanel(m_topBarPanel);
    m_groupTrays.push_back(m_utilityTray);
    m_utilOuterSizer = new wxBoxSizer(wxVERTICAL);
    auto* utilOuter  = m_utilOuterSizer;
    auto* utilRow    = new wxBoxSizer(wxHORIZONTAL);

    m_crossProbeBtn = new MacToolbarButton(
        m_utilityTray, wxID_ANY, wxEmptyString,
        MacIconId::CrossProbe, MacButtonVariant::QuickChip);
    m_crossProbeBtn->SetUseParentBg(true);
    m_crossProbeBtn->SetMinHeightDip(26);
    m_crossProbeBtn->SetSemanticTint(MacSemanticTint::Blue);
    m_crossProbeBtn->SetStatusDot(true, true);
    m_crossProbeBtn->SetSplitDropdown(true);
    m_crossProbeBtn->SetToolTip(wxString::FromUTF8(
        "开启 / 关闭原理图 ⇄ PCB 交叉高亮与同步定位 · 下拉或按 F4 立即联动跳转"));
    m_crossProbeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            const bool cur = m_host->GetUiPreferences().cross_probing_enabled;
            m_host->SetCrossProbingEnabled(!cur);
        }
    });
    m_crossProbeBtn->SetOnDropdown([this]()
    {
        showCrossProbeMenu(m_crossProbeBtn);
    });
    m_staticButtons.push_back(m_crossProbeBtn);
    utilRow->Add(m_crossProbeBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_appearanceBtn = new MacToolbarButton(
        m_utilityTray, wxID_ANY, wxEmptyString,
        MacIconId::Appearance, MacButtonVariant::QuickChip);
    m_appearanceBtn->SetUseParentBg(true);
    m_appearanceBtn->SetMinHeightDip(26);
    m_appearanceBtn->SetHasDropdown(true);
    m_appearanceBtn->SetToolTip(wxString::FromUTF8("切换 亮色 / 暗色 / 护眼 主题、界面字号、图形性能模式与外观布局"));
    m_appearanceBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        showAppearanceMenu(m_appearanceBtn);
    });
    m_staticButtons.push_back(m_appearanceBtn);
    utilRow->Add(m_appearanceBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_settingsBtn = new MacToolbarButton(
        m_utilityTray, wxID_ANY, wxEmptyString,
        MacIconId::SettingsGear, MacButtonVariant::QuickChip);
    m_settingsBtn->SetUseParentBg(true);
    m_settingsBtn->SetMinHeightDip(26);
    m_settingsBtn->SetToolTip(wxString::FromUTF8("分类设置中心：原理图设置 / PCB 设置 / 工作台通用与 AI 设置"));
    m_settingsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        showGlobalSettingsMenu(m_settingsBtn);
    });
    m_staticButtons.push_back(m_settingsBtn);
    utilRow->Add(m_settingsBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_accountBtn = new lixteen::wb::LixteenTopbarAvatarButton(m_utilityTray, false);
    m_accountBtn->SetSignedOut(true, "登录");
    m_accountBtn->SetToolTip(wxString::FromUTF8("Lixteen 账号（头像与 Lixteen Browser 实时同步）· 点击登录或管理云同步"));
    m_accountBtn->SetOnClick([this]()
    {
        if (!m_host || !m_accountBtn) return;
        wxWeakRef<LIXTEEN_CONTEXT_TOOLBAR> weakSelf(this);
        const bool opened = lixteen::wb::ShowLixteenCloudAccountPopover(
            m_accountBtn, m_host,
            [weakSelf]()
            {
                if (auto* self = weakSelf.get())
                {
                    if (self->m_accountBtn) self->m_accountBtn->SetActive(false);
                    self->SyncChromeState(false);
                }
            });
        m_accountBtn->SetActive(opened);
    });
    utilRow->Add(m_accountBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));

    m_agentBtn = new MacToolbarButton(
        m_utilityTray, wxID_ANY, wxString::FromUTF8("AI"),
        MacIconId::SidebarRight, MacButtonVariant::QuickChip);
    m_agentBtn->SetUseParentBg(true);
    m_agentBtn->SetMinHeightDip(26);
    m_agentBtn->SetSemanticTint(MacSemanticTint::Violet);
    m_agentBtn->SetToolTip(wxString::FromUTF8("展开 / 收起右侧 AI 设计助手对话栏 (Ctrl+Shift+I)"));
    m_agentBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_host)
        {
            m_host->ToggleAgentPane();
        }
    });
    m_staticButtons.push_back(m_agentBtn);
    utilRow->Add(m_agentBtn, 0, wxALIGN_CENTER_VERTICAL);

    utilOuter->Add(utilRow, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(3));
    m_utilityTray->SetSizer(utilOuter);
    utilOuter->SetMinSize(wxSize(-1, FromDIP(32)));
    m_topRowSizer->Add(m_utilityTray, 0, wxALIGN_CENTER_VERTICAL);

    auto* topPadSizer = new wxBoxSizer(wxVERTICAL);
    topPadSizer->Add(m_topRowSizer, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(6));
    m_topBarPanel->SetSizer(topPadSizer);
    m_mainSizer->Add(m_topBarPanel, 1, wxEXPAND);

    SetSizer(m_mainSizer);
    SetMinSize(wxSize(-1, FromDIP(LixteenScaleUiDip(44))));
    rebuildContextSection();
    syncSubBarAndQuickPartsVisibility();
    ApplyTheme(m_host ? m_host->IsDarkWorkbenchTheme() : false);

    Bind(wxEVT_SIZE, [this](wxSizeEvent& aEvt)
    {
        aEvt.Skip();
        updateResponsiveCompactMode(GetClientSize().x);
    });
    Bind(wxEVT_DPI_CHANGED, [this](wxDPIChangedEvent& aEvt)
    {
        aEvt.Skip();
        HandleDpiChanged();
    });
}

void LIXTEEN_CONTEXT_TOOLBAR::HandleDpiChanged()
{
    const int barH  = FromDIP(LixteenScaleUiDip(44));
    const int trayH = FromDIP(LixteenScaleUiDip(32));
    SetMinSize(wxSize(-1, barH));
    if (m_topBarPanel)
    {
        m_topBarPanel->SetMinSize(wxSize(-1, barH));
    }
    for (wxBoxSizer* sz : {m_docNavOuterSizer, m_ctxOuterSizer, m_engOuterSizer, m_utilOuterSizer})
    {
        if (sz)
        {
            sz->SetMinSize(wxSize(-1, trayH));
        }
    }
    m_lastSubPanelWidth.fill(-1);
    m_tooltipsClean     = false;
    m_pendingTopBarLayout = true;
    lixteen::wb::PropagateLixteenDpiChanged(this);
    if (m_accountBtn)
    {
        m_accountBtn->HandleDpiChanged();
    }
    syncSubBarAndQuickPartsVisibility(true);
    updateResponsiveCompactMode(GetClientSize().x, true);
    SyncChromeState(false);
    Layout();
    Refresh(false);
}

void LIXTEEN_CONTEXT_TOOLBAR::updateResponsiveCompactMode(int aAvailWidthPx, bool aForceRecheck)
{
    if (aAvailWidthPx <= 0)
    {
        return;
    }
    const int dip1160 = FromDIP(LixteenScaleUiDip(1160));
    const int dip1200 = FromDIP(LixteenScaleUiDip(1200));
    const int dip1420 = FromDIP(LixteenScaleUiDip(1420));
    const int dip1460 = FromDIP(LixteenScaleUiDip(1460));

    int nextTier = m_responsiveCompactTier;
    if (aAvailWidthPx < dip1160)
    {
        nextTier = 2;
    }
    else if (aAvailWidthPx < dip1420)
    {
        nextTier = (m_responsiveCompactTier == 2 && aAvailWidthPx < dip1200) ? 2 : 1;
    }
    else
    {
        nextTier = (!aForceRecheck && m_responsiveCompactTier != 0 && aAvailWidthPx < dip1460) ? 1 : 0;
    }

    auto setBtnLbl = [](MacToolbarButton* aBtn, const char* aLbl)
    {
        if (aBtn)
        {
            const wxString wLbl = wxString::FromUTF8(aLbl);
            if (aBtn->GetLabel() != wLbl)
            {
                aBtn->SetLabel(wLbl);
            }
        }
    };

    auto applyTierLayout = [&](int aTier)
    {
        m_responsiveCompactTier = aTier;
        m_hasBreadcrumbCache    = false;

        if (m_viewSegmented)
        {
            const int prevSel = m_viewSegmented->GetSelectedIndex();
            const bool iconOnlySeg = (aTier >= 3);
            std::vector<MacSegmentedControl::SegmentItem> segs = {
                {MacIconId::HomeWelcome, iconOnlySeg ? wxString() : wxString::FromUTF8("欢迎"),
                 wxString::FromUTF8("切换到工程欢迎主页")},
                {MacIconId::Schematic, iconOnlySeg ? wxString() : wxString::FromUTF8("原理图"),
                 wxString::FromUTF8("打开或切换到原理图编辑视图 (Alt+1 · 对侧联动跳转 F4)")},
                {MacIconId::PcbBoard, iconOnlySeg ? wxString() : wxString::FromUTF8("PCB"),
                 wxString::FromUTF8("打开或切换到 PCB 编辑视图 (Alt+2 · 对侧联动跳转 F4)")},
            };
            m_viewSegmented->SetSegments(std::move(segs), prevSel);
            m_viewSegmented->SetSegmentMetricsDip(
                aTier >= 3 ? 28 : (aTier >= 2 ? 32 : (aTier == 1 ? 36 : 40)), 28);
        }

        setBtnLbl(m_syncEcoBtn, aTier >= 1 ? "" : "同步");
        setBtnLbl(m_aiCheckBtn, aTier >= 2 ? "" : (aTier == 1 ? "AI" : "AI审查"));
        setBtnLbl(m_fabExportBtn, aTier >= 2 ? "" : "制板");
        setBtnLbl(m_agentBtn, aTier >= 1 ? "" : "AI");
        setBtnLbl(m_layersPillBtn, aTier >= 2 ? "" : "图层");
        setBtnLbl(m_filterPillBtn, aTier >= 2 ? "" : "筛选");
        setBtnLbl(m_schFilterPillBtn, aTier >= 2 ? "" : "筛选");
        setBtnLbl(m_schPartsDbBtn, aTier >= 2 ? "" : (aTier == 1 ? "选型" : "器件库"));
        setBtnLbl(m_schToolsBtn, aTier >= 2 ? "" : "工具");
        setBtnLbl(m_schSettingsBtn, aTier >= 2 ? "" : (aTier == 1 ? "规则" : "规则设置"));
        setBtnLbl(m_pcbStackupBtn, aTier >= 2 ? "" : (aTier == 1 ? "层叠" : "层叠设置"));
        setBtnLbl(m_pcbSettingsBtn, aTier >= 2 ? "" : (aTier == 1 ? "规则" : "规则设置"));
        setBtnLbl(m_pcbNetPairBtn, aTier >= 2 ? "" : (aTier == 1 ? "网络" : "网络对"));
        setBtnLbl(m_pcbToolsBtn, aTier >= 2 ? "" : "工具");

        if (m_splitViewBtn && m_host)
        {
            const bool split = (m_host->GetSplitMode() != WorkbenchSplitMode::Single);
            setBtnLbl(m_splitViewBtn, aTier >= 1 ? "" : (split ? "分屏中" : "分屏"));
        }

        SyncChromeState(true);

        for (wxPanel* tray : m_groupTrays)
        {
            if (tray)
            {
                tray->InvalidateBestSize();
                tray->Layout();
            }
        }
        for (wxPanel* ctx : {m_welcomeContextPanel, m_schContextPanel, m_schToolsPanel, m_pcbContextPanel})
        {
            if (ctx)
            {
                ctx->InvalidateBestSize();
                ctx->Layout();
            }
        }
        if (m_topBarPanel)
        {
            m_topBarPanel->InvalidateBestSize();
            m_topBarPanel->Layout();
        }
    };

    if (!aForceRecheck && nextTier == m_responsiveCompactTier)
    {
        const int needW = m_topRowSizer ? (m_topRowSizer->CalcMin().x + FromDIP(28)) : 0;
        if (needW <= aAvailWidthPx || m_responsiveCompactTier >= 3)
        {
            return;
        }
    }

    applyTierLayout(nextTier);

    // Overflow guard: if the active document mode (e.g. PCB with 18 buttons) or large font (up to 14pt)
    // still exceeds available width, automatically step up compact tier (up to tier 3) so zero buttons clip.
    while (m_responsiveCompactTier < 3 && m_topRowSizer &&
           (m_topRowSizer->CalcMin().x + FromDIP(28)) > aAvailWidthPx)
    {
        applyTierLayout(m_responsiveCompactTier + 1);
    }

    Layout();
    Refresh(false);
}

bool LIXTEEN_CONTEXT_TOOLBAR::SetDocumentContext(lixteen::workbench::DocumentKind aKind,
                                                 bool aDeferParentAuiUpdate)
{
    const bool wantQuickPref = (!m_host || m_host->GetUiPreferences().show_quick_parts_bar);
    if (m_contextInitialized && m_currentKind == aKind && m_lastQuickPartsPref == wantQuickPref)
    {
        if (!aDeferParentAuiUpdate)
        {
            SyncChromeState(false);
        }
        return false;
    }
    m_currentKind        = aKind;
    if (m_lastQuickPartsPref != wantQuickPref)
    {
        m_lastSubPanelWidth.fill(-1);
    }
    m_lastQuickPartsPref = wantQuickPref;
    m_contextInitialized = true;
    updateContextVisibility();
    updateResponsiveCompactMode(GetClientSize().x, false);
    if (!aDeferParentAuiUpdate)
    {
        SyncChromeState(true);
    }
    return syncSubBarAndQuickPartsVisibility(aDeferParentAuiUpdate);
}

void LIXTEEN_CONTEXT_TOOLBAR::ApplyTheme(bool aDark)
{
    m_darkTheme               = aDark;
    m_lastSubPanelWidth.fill(-1);
    const MacThemePalette pal = lixteen::wb::GetMacPalette(aDark);
    SetBackgroundColour(pal.chromeBg);

    if (auto* topBar = static_cast<MacChromeBarPanel*>(m_topBarPanel))
    {
        topBar->ApplyTheme(aDark);
    }
    for (wxPanel* tray : m_groupTrays)
    {
        if (auto* t = dynamic_cast<MacGroupTrayPanel*>(tray))
        {
            t->ApplyTheme(aDark);
        }
    }
    const wxColour trayBg = ComputeStudioTrayBg(pal);
    for (wxPanel* p : {m_welcomeContextPanel, m_schContextPanel,
                       m_quickPartsBar, m_schToolsPanel, m_pcbContextPanel})
    {
        if (p)
        {
            p->SetBackgroundColour(trayBg);
        }
    }

    if (m_viewSegmented)
    {
        m_viewSegmented->ApplyTheme(aDark);
    }
    for (MacVerticalDivider* div : m_dividers)
    {
        if (div)
        {
            div->ApplyTheme(aDark);
        }
    }
    for (MacToolbarButton* b : m_staticButtons)
    {
        if (b)
        {
            b->ApplyTheme(aDark);
        }
    }
    if (m_accountBtn)
    {
        m_accountBtn->ApplyTheme(aDark);
    }
    for (MacToolbarButton* b : m_contextButtons)
    {
        if (b)
        {
            b->ApplyTheme(aDark);
        }
    }
    for (MacToolbarButton* b : m_quickPartButtons)
    {
        if (b)
        {
            b->ApplyTheme(aDark);
        }
    }

    SyncChromeState();
    if (m_topBarPanel)
    {
        for (wxPanel* tray : m_groupTrays)
        {
            if (tray)
            {
                tray->InvalidateBestSize();
            }
        }
        m_topBarPanel->Layout();
        for (wxPanel* tray : m_groupTrays)
        {
            if (tray && tray->IsShown())
            {
                tray->Layout();
            }
        }
    }
    Refresh();
}

void LIXTEEN_CONTEXT_TOOLBAR::SyncChromeState(bool aDeferLayout)
{
    bool docNavNeedsLayout  = false;
    bool engTrayNeedsLayout = false;
    bool utilTrayNeedsLayout = false;
    bool topBarNeedsLayout  = m_pendingTopBarLayout;

    if (m_viewSegmented)
    {
        int idx = 0;
        if (m_currentKind == lixteen::workbench::DocumentKind::Schematic)
        {
            idx = 1;
        }
        else if (m_currentKind == lixteen::workbench::DocumentKind::Pcb)
        {
            idx = 2;
        }
        m_viewSegmented->SetSelectedIndex(idx);
    }

    if (m_leftSidebarBtn)
    {
        m_leftSidebarBtn->SetActive(m_host && m_host->IsProjectTreeShown());
    }
    if (m_splitViewBtn)
    {
        const auto mode  = m_host ? m_host->GetSplitMode() : WorkbenchSplitMode::Single;
        const bool split = (mode != WorkbenchSplitMode::Single);
        m_splitViewBtn->SetActive(split);
        m_splitViewBtn->SetStatusDot(split, split);
        const wxString lbl = (m_responsiveCompactTier >= 2)
                                 ? wxString()
                                 : ((split && m_responsiveCompactTier == 0)
                                        ? wxString::FromUTF8("分屏中")
                                        : wxString::FromUTF8("分屏"));
        if (m_splitViewBtn->GetLabel() != lbl)
        {
            m_splitViewBtn->SetLabel(lbl);
            if (m_docNavTray)
            {
                m_docNavTray->InvalidateBestSize();
            }
            docNavNeedsLayout = true;
            topBarNeedsLayout = true;
        }
    }
    if (m_agentBtn)
    {
        m_agentBtn->SetActive(m_host && m_host->IsAgentPaneShown());
    }
    if (m_accountBtn && m_host)
    {
        const auto   sess      = m_host->GetCloudAccountSession();
        const bool   signedIn  = sess.has_value() && !sess->session_token.empty();
        const bool   showLabel = (m_responsiveCompactTier == 0);
        const wxSize prevBest  = m_accountBtn->GetBestSize();
        if (signedIn)
        {
            using Dot = lixteen::wb::LixteenTopbarAvatarButton::SyncDotTone;
            Dot tone  = Dot::SyncedGreen;
            if (m_host->IsCloudSyncBusy())
                tone = Dot::SyncingBlue;
            else if (m_host->HasCloudSyncConflict())
                tone = Dot::ConflictAmber;

            m_accountBtn->SetSignedIn(sess->user.name, sess->user.email, sess->user.image, tone, showLabel);
            m_accountBtn->SetToolTip(wxString::FromUTF8(
                "Lixteen 账号：" + (sess->user.name.empty() ? sess->user.email : sess->user.name) +
                " (" + sess->user.email + ")\n" + m_host->GetCloudSyncStatusSummary() +
                "\n头像与 Lixteen Browser 同步 · 点击打开账号卡片"));
        }
        else
        {
            m_accountBtn->SetSignedOut(showLabel, "登录");
            m_accountBtn->SetToolTip(wxString::FromUTF8(
                "登录 Lixteen 账号（与 Lixteen Browser 共用头像与昵称），开启设置与快捷键云同步"));
        }
        if (m_accountBtn->GetBestSize() != prevBest)
        {
            if (m_utilityTray) m_utilityTray->InvalidateBestSize();
            utilTrayNeedsLayout = true;
            topBarNeedsLayout   = true;
        }
    }
    if (m_checkBtn && m_host)
    {
        using DocKind = lixteen::workbench::DocumentKind;
        using Src     = lixteen::workbench::DiagnosticSource;
        using Sev     = lixteen::workbench::DiagnosticSeverity;

        const bool isSch = (m_currentKind == DocKind::Schematic);
        const bool isPcb = (m_currentKind == DocKind::Pcb);

        size_t errCnt  = 0;
        size_t warnCnt = 0;
        size_t infoCnt = 0;
        for (const auto& entry : m_host->MessagesBoard().Entries())
        {
            if (entry.source == Src::System)
            {
                continue;
            }
            if (isSch && entry.source == Src::Drc)
            {
                continue;
            }
            if (isPcb && entry.source == Src::Erc)
            {
                continue;
            }
            switch (entry.severity)
            {
                case Sev::Error:
                    ++errCnt;
                    break;
                case Sev::Warning:
                case Sev::Unconnected:
                    ++warnCnt;
                    break;
                case Sev::Info:
                default:
                    ++infoCnt;
                    break;
            }
        }

        const bool inspShown = m_host->IsCheckInspectorPaneShown();
        if (errCnt != m_lastCheckErrCount || warnCnt != m_lastCheckWarnCount ||
            infoCnt != m_lastCheckInfoCount || inspShown != m_lastInspectorShown ||
            m_currentKind != m_lastCheckDocKind)
        {
            m_lastCheckErrCount  = errCnt;
            m_lastCheckWarnCount = warnCnt;
            m_lastCheckInfoCount = infoCnt;
            m_lastInspectorShown = inspShown;
            m_lastCheckDocKind   = m_currentKind;

            const std::string baseName = isSch ? "ERC" : (isPcb ? "DRC" : "检查");
            const lixteen::wb::MacThemePalette pal =
                lixteen::wb::GetMacPalette(m_host->GetWorkbenchThemeMode());
            if (errCnt > 0)
            {
                const std::string badge =
                    baseName + " " + (errCnt > 99 ? std::string("99+") : std::to_string(errCnt));
                m_checkBtn->SetLabel(wxString::FromUTF8(badge));
                m_checkBtn->SetVariant(MacButtonVariant::DangerSoft);
                m_checkBtn->SetSemanticTint(MacSemanticTint::Red);
                m_checkBtn->SetStatusDot(true, true);
                m_checkBtn->SetCustomDotColour(pal.statusRed);
            }
            else if (warnCnt > 0)
            {
                const std::string badge =
                    baseName + " " + (warnCnt > 99 ? std::string("99+") : std::to_string(warnCnt));
                m_checkBtn->SetLabel(wxString::FromUTF8(badge));
                m_checkBtn->SetVariant(MacButtonVariant::QuickChip);
                m_checkBtn->SetSemanticTint(MacSemanticTint::Amber);
                m_checkBtn->SetStatusDot(true, true);
                m_checkBtn->SetCustomDotColour(pal.statusAmber);
            }
            else
            {
                m_checkBtn->SetLabel(wxString::FromUTF8(baseName));
                m_checkBtn->SetVariant(MacButtonVariant::QuickChip);
                m_checkBtn->SetSemanticTint(MacSemanticTint::Green);
                m_checkBtn->SetStatusDot(false, false);
                m_checkBtn->SetCustomDotColour(wxColour());
            }

            if (m_engActionTray)
            {
                m_engActionTray->InvalidateBestSize();
            }
            engTrayNeedsLayout = true;
            topBarNeedsLayout  = true;
        }
    }
    if (m_crossProbeBtn)
    {
        const bool cpOn = !m_host || m_host->GetUiPreferences().cross_probing_enabled;
        m_crossProbeBtn->SetStatusDot(true, cpOn);
        m_crossProbeBtn->SetActive(cpOn);
    }
    if (m_layersPillBtn)
    {
        m_layersPillBtn->SetActive(m_host && m_host->IsActiveLayersPaneShown());
    }
    if (m_filterPillBtn)
    {
        m_filterPillBtn->SetActive(m_host && m_host->IsActiveSelectionFilterShown());
    }
    if (m_schFilterPillBtn)
    {
        m_schFilterPillBtn->SetActive(m_host && m_host->IsActiveSelectionFilterShown());
    }
    if (m_pcbUnitBtn && m_host)
    {
        const wxString unitLbl = wxString::FromUTF8(m_host->IsActivePcbMetricUnits() ? "mm" : "mil");
        if (m_pcbUnitBtn->GetLabel() != unitLbl)
        {
            m_pcbUnitBtn->SetLabel(unitLbl);
            m_pcbUnitBtn->SetSemanticTint(m_host->IsActivePcbMetricUnits()
                                              ? MacSemanticTint::Blue
                                              : MacSemanticTint::Amber);
        }
    }
    refreshDynamicTooltips();

    if (m_breadcrumbBtn)
    {
        const std::string bc = m_host ? m_host->ActiveDocumentBreadcrumbText() : std::string();
        if (bc.empty())
        {
            if (m_breadcrumbBtn->IsShown())
            {
                m_breadcrumbBtn->Hide();
                if (m_docNavTray)
                {
                    m_docNavTray->InvalidateBestSize();
                }
                docNavNeedsLayout = true;
                topBarNeedsLayout = true;
            }
            m_hasBreadcrumbCache = false;
        }
        else
        {
            auto utf8Len = [](std::string_view s) -> size_t
            {
                size_t n = 0;
                for (unsigned char c : s)
                {
                    if ((c & 0xC0) != 0x80)
                    {
                        ++n;
                    }
                }
                return n;
            };
            auto trimUtf8Prefix = [](std::string_view s, size_t maxCp) -> std::string
            {
                size_t n = 0;
                size_t i = 0;
                while (i < s.size())
                {
                    const unsigned char c   = static_cast<unsigned char>(s[i]);
                    size_t              adv = 1;
                    if ((c & 0xE0) == 0xC0) adv = 2;
                    else if ((c & 0xF0) == 0xE0) adv = 3;
                    else if ((c & 0xF8) == 0xF0) adv = 4;
                    if (i + adv > s.size() || n + 1 > maxCp)
                    {
                        break;
                    }
                    i += adv;
                    ++n;
                }
                return std::string(s.substr(0, i));
            };
            std::string       dispBc = bc;
            const std::string sep    = " · ";
            if (const size_t sepPos = dispBc.find(sep); sepPos != std::string::npos)
            {
                const std::string leftPart  = dispBc.substr(0, sepPos);
                const std::string rightPart = dispBc.substr(sepPos + sep.size());
                if (!leftPart.empty() && rightPart == leftPart)
                {
                    dispBc = leftPart;
                }
            }
            const size_t maxBcChars = (m_responsiveCompactTier >= 2) ? 8 : (m_responsiveCompactTier == 1 ? 11 : 15);
            if (utf8Len(dispBc) > maxBcChars)
            {
                std::string suffix;
                std::string prefix = dispBc;
                if (const size_t pPos = dispBc.rfind(" ("); pPos != std::string::npos && dispBc.back() == ')')
                {
                    suffix = dispBc.substr(pPos);
                    prefix = dispBc.substr(0, pPos);
                }
                const size_t suffCp = utf8Len(suffix);
                const size_t keepCp = (maxBcChars > 2) ? (maxBcChars - 1) : 6;
                if (suffCp + 3 < maxBcChars)
                {
                    dispBc = trimUtf8Prefix(prefix, keepCp - suffCp) + "…" + suffix;
                }
                else
                {
                    dispBc = trimUtf8Prefix(dispBc, keepCp) + "…";
                }
            }

            MacIconId icon = MacIconId::DocumentSheet;
            if (m_currentKind == lixteen::workbench::DocumentKind::Welcome)
            {
                icon = MacIconId::OpenFolder;
            }
            else if (m_currentKind == lixteen::workbench::DocumentKind::Pcb)
            {
                icon = MacIconId::PcbBoard;
            }
            const bool     needDrop = m_host && !m_host->WorkspaceProjects().empty();
            const bool     showDot  = needDrop;
            const wxColour dotCol   = showDot
                ? lixteen::wb::GetProjectAccentColour(m_host->ActiveProjectColorSlot(), m_darkTheme)
                : wxColour();
            const std::uint32_t dotRgba = dotCol.IsOk() ? dotCol.GetRGBA() : 0U;
            const int           iconInt = static_cast<int>(icon);
            const bool          changed = !m_hasBreadcrumbCache ||
                                 (m_lastBreadcrumbText != dispBc) ||
                                 (m_lastBreadcrumbIcon != iconInt) ||
                                 (m_lastBreadcrumbDropdown != needDrop) ||
                                 (m_lastBreadcrumbShowDot != showDot) ||
                                 (m_lastBreadcrumbDotRgba != dotRgba) ||
                                 !m_breadcrumbBtn->IsShown();
            if (changed)
            {
                m_lastBreadcrumbText     = dispBc;
                m_lastBreadcrumbIcon     = iconInt;
                m_lastBreadcrumbDropdown = needDrop;
                m_lastBreadcrumbShowDot  = showDot;
                m_lastBreadcrumbDotRgba  = dotRgba;
                m_hasBreadcrumbCache     = true;
                m_breadcrumbBtn->SetLabel(wxString::FromUTF8(dispBc));
                m_breadcrumbBtn->SetIcon(icon);
                m_breadcrumbBtn->SetHasDropdown(needDrop);
                m_breadcrumbBtn->SetStatusDot(showDot, true);
                m_breadcrumbBtn->SetCustomDotColour(dotCol);

                const std::string projDisp = m_host->ActiveProjectDisplayName();
                wxString          curDoc;
                if (KIWAY_PLAYER* pl = m_host->ActivePlayer())
                {
                    curDoc = pl->GetActiveViewFileName();
                }
                const std::string tip =
                    "当前项目：" + projDisp +
                    (!curDoc.IsEmpty()
                         ? ("\n当前文件：" + std::string(curDoc.ToUTF8().data() ? curDoc.ToUTF8().data() : ""))
                         : std::string()) +
                    "\n点击按项目切换「原理图图纸」页码与「PCB 电路板」";
                m_breadcrumbBtn->SetToolTip(wxString::FromUTF8(tip));

                if (!m_breadcrumbBtn->IsShown())
                {
                    m_breadcrumbBtn->Show();
                }
                if (m_docNavTray)
                {
                    m_docNavTray->InvalidateBestSize();
                }
                docNavNeedsLayout = true;
                topBarNeedsLayout = true;
            }
        }
    }

    if (m_closeDocBtn)
    {
        const bool canCloseDoc =
            m_host &&
            (m_currentKind == lixteen::workbench::DocumentKind::Schematic ||
             m_currentKind == lixteen::workbench::DocumentKind::Pcb);
        if (m_closeDocBtn->IsShown() != canCloseDoc)
        {
            m_closeDocBtn->Show(canCloseDoc);
            if (m_docNavTray)
            {
                m_docNavTray->InvalidateBestSize();
            }
            docNavNeedsLayout = true;
            topBarNeedsLayout = true;
        }
        if (canCloseDoc)
        {
            m_closeDocBtn->SetToolTip(
                m_currentKind == lixteen::workbench::DocumentKind::Schematic
                    ? wxString::FromUTF8("关闭当前原理图页 (Ctrl+F4) · 仅关闭此图纸，不关闭工程")
                    : wxString::FromUTF8("关闭当前 PCB 视图 (Ctrl+F4) · 仅关闭视图，不关闭工程"));
        }
    }

    if (!aDeferLayout)
    {
        const wxRect oldDocRect = (m_docNavTray && m_docNavTray->IsShown())
                                      ? m_docNavTray->GetRect()
                                      : wxRect();
        const wxRect oldCtxRect = (m_contextContainer && m_contextContainer->IsShown())
                                      ? m_contextContainer->GetRect()
                                      : wxRect();
        if (topBarNeedsLayout && m_topBarPanel)
        {
            m_topBarPanel->Layout();
            const wxRect newDocRect = (m_docNavTray && m_docNavTray->IsShown())
                                          ? m_docNavTray->GetRect()
                                          : wxRect();
            const wxRect newCtxRect = (m_contextContainer && m_contextContainer->IsShown())
                                          ? m_contextContainer->GetRect()
                                          : wxRect();
            const wxRect newEngRect = (m_engActionTray && m_engActionTray->IsShown())
                                          ? m_engActionTray->GetRect()
                                          : wxRect();
            wxRect dirty;
            for (const wxRect& r : {oldDocRect, newDocRect, oldCtxRect, newCtxRect, newEngRect})
            {
                if (!r.IsEmpty())
                {
                    dirty = dirty.IsEmpty() ? r : dirty.Union(r);
                }
            }
            if (!dirty.IsEmpty())
            {
                dirty.Inflate(FromDIP(6), FromDIP(2));
                m_topBarPanel->RefreshRect(dirty, false);
            }
            if (m_pendingTopBarLayout && m_contextContainer && m_contextContainer->IsShown())
            {
                m_contextContainer->Refresh(false);
            }
            m_pendingTopBarLayout = false;
        }
        if ((docNavNeedsLayout || topBarNeedsLayout) && m_docNavTray && m_docNavTray->IsShown())
        {
            m_docNavTray->Layout();
        }
        if ((engTrayNeedsLayout || topBarNeedsLayout) && m_engActionTray && m_engActionTray->IsShown())
        {
            m_engActionTray->Layout();
        }
        if ((utilTrayNeedsLayout || topBarNeedsLayout) && m_utilityTray && m_utilityTray->IsShown())
        {
            m_utilityTray->Layout();
        }
    }
    else
    {
        m_pendingTopBarLayout = topBarNeedsLayout;
    }
}

std::vector<std::string> LIXTEEN_CONTEXT_TOOLBAR::CurrentContextActionLabels() const
{
    return m_contextActionLabels;
}

bool LIXTEEN_CONTEXT_TOOLBAR::IsQuickPartsBarVisible() const
{
    if (m_currentKind != lixteen::workbench::DocumentKind::Schematic)
    {
        return false;
    }
    if (m_host && !m_host->GetUiPreferences().show_quick_parts_bar)
    {
        return false;
    }
    if (m_host)
    {
        if (auto* linkBar = m_host->GetActiveCanvasLinkBar(FRAME_SCH))
        {
            return linkBar->IsShown() && linkBar->HasQuickPartsShown();
        }
    }
    return true;
}

std::vector<std::string> LIXTEEN_CONTEXT_TOOLBAR::QuickPartLabels() const
{
    return m_quickPartLabels;
}

std::vector<std::string> LIXTEEN_CONTEXT_TOOLBAR::QuickPartCategoryLabels() const
{
    return m_quickPartCategoryLabels;
}

bool LIXTEEN_CONTEXT_TOOLBAR::HasSchematicSettingsButtonVisible() const
{
    return m_schSettingsBtn && m_schSettingsBtn->IsShown() &&
           m_schToolsPanel && m_schToolsPanel->IsShown() &&
           m_schContextPanel && m_schContextPanel->IsShown();
}

bool LIXTEEN_CONTEXT_TOOLBAR::HasPcbSettingsButtonVisible() const
{
    return m_pcbSettingsBtn && m_pcbSettingsBtn->IsShown() &&
           m_pcbContextPanel && m_pcbContextPanel->IsShown();
}

bool LIXTEEN_CONTEXT_TOOLBAR::HasGlobalSettingsButton() const
{
    return m_settingsBtn != nullptr && m_settingsBtn->IsShown();
}

std::string LIXTEEN_CONTEXT_TOOLBAR::CheckButtonLabel() const
{
    if (!m_checkBtn)
    {
        return std::string();
    }
    return m_checkBtn->GetLabel().utf8_string();
}

bool LIXTEEN_CONTEXT_TOOLBAR::VerifyChildrenWithinWidth() const
{
    if (!m_topBarPanel || !m_agentBtn || !m_agentBtn->IsShown())
    {
        return false;
    }
    int maxAllowedW = std::min(m_topBarPanel->GetClientSize().x, GetClientSize().x);
    if (GetParent() && GetParent()->GetClientSize().x > 0)
    {
        maxAllowedW = std::min(maxAllowedW, GetParent()->GetClientSize().x);
    }
    if (maxAllowedW <= 0 || m_topBarPanel->GetClientSize().y <= 0 ||
        m_topBarPanel->GetClientSize().y > FromDIP(LixteenScaleUiDip(44) + 4))
    {
        return false;
    }
    for (wxWindow* ch : m_topBarPanel->GetChildren())
    {
        if (ch && ch->IsShown())
        {
            const wxRect r = ch->GetRect();
            if (r.GetLeft() < 0 || r.GetRight() > maxAllowedW)
            {
                return false;
            }
        }
    }
    for (wxPanel* tray : m_groupTrays)
    {
        if (!tray || !tray->IsShown())
        {
            continue;
        }
        const wxSize tsz = tray->GetClientSize();
        for (wxWindow* ch : tray->GetChildren())
        {
            if (ch && ch->IsShown())
            {
                const wxRect r = ch->GetRect();
                if (r.GetLeft() < 0 || r.GetRight() > tsz.x + 1)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

bool LIXTEEN_CONTEXT_TOOLBAR::syncSubBarAndQuickPartsVisibility(bool aDeferParentAuiUpdate)
{
    const bool wantWel = (m_currentKind == lixteen::workbench::DocumentKind::Welcome);
    const bool wantSch = (m_currentKind == lixteen::workbench::DocumentKind::Schematic);
    const bool wantPcb = (m_currentKind == lixteen::workbench::DocumentKind::Pcb);
    bool       anyVisChanged = false;

    const wxRect oldCtxRect = (m_contextContainer && m_contextContainer->IsShown())
                                  ? m_contextContainer->GetRect()
                                  : wxRect();

    if (m_welcomeContextPanel && m_welcomeContextPanel->IsShown() != wantWel)
    {
        m_welcomeContextPanel->Show(wantWel);
        anyVisChanged = true;
    }
    if (m_schToolsPanel && m_schToolsPanel->IsShown() != wantSch)
    {
        m_schToolsPanel->Show(wantSch);
        anyVisChanged = true;
    }
    if (m_schContextPanel && m_schContextPanel->IsShown() != wantSch)
    {
        m_schContextPanel->Show(wantSch);
        anyVisChanged = true;
    }
    if (m_pcbContextPanel && m_pcbContextPanel->IsShown() != wantPcb)
    {
        m_pcbContextPanel->Show(wantPcb);
        anyVisChanged = true;
    }
    if (m_contextContainer && !m_contextContainer->IsShown())
    {
        m_contextContainer->Show(true);
        anyVisChanged = true;
    }

    const int targetH = FromDIP(LixteenScaleUiDip(44));
    if (GetMinSize().y != targetH)
    {
        SetMinSize(wxSize(-1, targetH));
    }

    bool paneSizeChanged = false;
    if (KICAD_MANAGER_FRAME* mgr = dynamic_cast<KICAD_MANAGER_FRAME*>(GetParent()))
    {
        wxAuiManager&  aui  = mgr->GetAuiManager();
        wxAuiPaneInfo& pane = aui.GetPane(wxS("LixteenContextToolbar"));
        if (pane.IsOk())
        {
            if (pane.min_size.y != targetH || pane.best_size.y != targetH)
            {
                pane.MinSize(-1, targetH).BestSize(-1, targetH);
                paneSizeChanged = true;
                if (!aDeferParentAuiUpdate)
                {
                    aui.Update();
                    mgr->Refresh(true);
                }
            }
        }
    }

    if (anyVisChanged || paneSizeChanged)
    {
        const size_t kindIdx = (m_currentKind == lixteen::workbench::DocumentKind::Pcb)
                                   ? 2
                                   : (m_currentKind == lixteen::workbench::DocumentKind::Schematic ? 1 : 0);
        wxPanel* activeSub = wantWel ? m_welcomeContextPanel
                                     : (wantSch ? m_schContextPanel : m_pcbContextPanel);
        const int  ctxW            = m_contextContainer ? m_contextContainer->GetSize().x : -1;
        const bool subRectMismatch = m_contextContainer && activeSub &&
                                     activeSub->GetSize() != m_contextContainer->GetClientSize();
        const bool needSubPanelLayout =
            paneSizeChanged || ctxW <= 0 || subRectMismatch ||
            (m_lastSubPanelWidth[kindIdx] != ctxW);

        if (needSubPanelLayout)
        {
            if (activeSub)
            {
                activeSub->Layout();
            }
            if (m_contextContainer)
            {
                m_contextContainer->InvalidateBestSize();
                m_contextContainer->Layout();
                if (ctxW > 0)
                {
                    m_lastSubPanelWidth[kindIdx] = ctxW;
                }
            }
        }
        if (m_topBarPanel)
        {
            if (aDeferParentAuiUpdate && !paneSizeChanged)
            {
                m_pendingTopBarLayout = true;
            }
            else
            {
                m_pendingTopBarLayout = false;
                m_topBarPanel->Layout();
                const wxRect newCtxRect = (m_contextContainer && m_contextContainer->IsShown())
                                              ? m_contextContainer->GetRect()
                                              : wxRect();
                wxRect dirty = oldCtxRect;
                if (!newCtxRect.IsEmpty())
                {
                    dirty = dirty.IsEmpty() ? newCtxRect : dirty.Union(newCtxRect);
                }
                if (!dirty.IsEmpty())
                {
                    dirty.Inflate(FromDIP(6), FromDIP(2));
                    m_topBarPanel->RefreshRect(dirty, false);
                }
                if (m_contextContainer && m_contextContainer->IsShown())
                {
                    m_contextContainer->Refresh();
                }
            }
        }
        if (paneSizeChanged)
        {
            Layout();
        }
    }
    return paneSizeChanged;
}

void LIXTEEN_CONTEXT_TOOLBAR::rebuildContextSection()
{
    if (m_schActionLabels.empty() || m_pcbActionLabels.empty())
    {
        const auto spec = lixteen::workbench::DefaultWorkbenchSpec();
        m_schActionLabels.clear();
        for (const auto& action : spec.schematic_authoring_actions)
        {
            m_schActionLabels.push_back(std::string(action.label));
        }
        m_pcbActionLabels.clear();
        for (const auto& action : spec.pcb_layout_actions)
        {
            m_pcbActionLabels.push_back(std::string(action.label));
        }
    }

    updateContextVisibility();
}

void LIXTEEN_CONTEXT_TOOLBAR::updateContextVisibility()
{
    if (m_currentKind == lixteen::workbench::DocumentKind::Welcome)
    {
        m_contextActionLabels = {"符号库", "封装库", "Gerber", "计算器"};
        if (m_fabExportBtn && m_fabExportBtn->GetLabel() != wxString::FromUTF8("制板"))
        {
            m_fabExportBtn->SetLabel(wxString::FromUTF8("制板"));
        }
    }
    else if (m_currentKind == lixteen::workbench::DocumentKind::Schematic)
    {
        m_contextActionLabels = m_schActionLabels;
        if (m_fabExportBtn && m_fabExportBtn->GetLabel() != wxString::FromUTF8("导出"))
        {
            m_fabExportBtn->SetLabel(wxString::FromUTF8("导出"));
        }
    }
    else
    {
        m_contextActionLabels = m_pcbActionLabels;
        if (m_fabExportBtn && m_fabExportBtn->GetLabel() != wxString::FromUTF8("制板"))
        {
            m_fabExportBtn->SetLabel(wxString::FromUTF8("制板"));
        }
    }
}

void LIXTEEN_CONTEXT_TOOLBAR::showSplitViewMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }
    const WorkbenchSplitMode cur = m_host->GetSplitMode();
    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeHeader("多视图同屏对照布局", MacSemanticTint::Teal));
    items.push_back(MakeCheck("单视图全屏编辑",
                              cur == WorkbenchSplitMode::Single, true,
                              [h = m_host]() { h->SetSplitMode(WorkbenchSplitMode::Single); },
                              MacIconId::Schematic, MacSemanticTint::None));
    items.push_back(MakeCheck("原理图 ⇄ PCB 左右对照分屏",
                              cur == WorkbenchSplitMode::SchPcbHorizontal, true,
                              [h = m_host]() { h->SetSplitMode(WorkbenchSplitMode::SchPcbHorizontal); },
                              MacIconId::SplitScreen, MacSemanticTint::Teal, "Ctrl+\\"));
    items.push_back(MakeCheck("原理图 ⇅ PCB 上下对照分屏",
                              cur == WorkbenchSplitMode::SchPcbVertical, true,
                              [h = m_host]() { h->SetSplitMode(WorkbenchSplitMode::SchPcbVertical); },
                              MacIconId::SplitScreen, MacSemanticTint::Teal));
    items.push_back(MakeCheck("双原理图图纸同屏对比（跨页 / 跨项目）",
                              cur == WorkbenchSplitMode::DualSchematic, true,
                              [h = m_host]() { h->SetSplitMode(WorkbenchSplitMode::DualSchematic); },
                              MacIconId::DocumentSheet, MacSemanticTint::Blue));
    items.push_back(MakeCheck("双原理图 + PCB 三联全景工作台",
                              cur == WorkbenchSplitMode::TripleSchSchPcb, true,
                              [h = m_host]() { h->SetSplitMode(WorkbenchSplitMode::TripleSchSchPcb); },
                              MacIconId::PcbBoard, MacSemanticTint::Green));
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showWelcomeFootprintLibMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeHeader("统一封装与物料库中心", MacSemanticTint::Violet));
    items.push_back(MakeAction("统一封装与元器件数据库中心...", [h = m_host]() { h->OpenPartsDatabaseDialog("footprints"); },
                               MacIconId::PartsDb, MacSemanticTint::Violet, "Ctrl+Shift+L"));
    items.push_back(MakeAction("统一元器件与 BOM 物料库...", [h = m_host]() { h->OpenPartsDatabaseDialog("parts"); },
                               MacIconId::PlaceComponent, MacSemanticTint::Blue));
    items.push_back(MakeAction("器件参数批量更新与 BOM 核验...", [h = m_host]() { h->OpenPartsDatabaseDialog("params"); },
                               MacIconId::Properties, MacSemanticTint::Teal, "Ctrl+Shift+B"));
    items.push_back(MakeSep());
    items.push_back(MakeAction("IPC-7351 参数化封装 + 3D 建库向导...", [h = m_host]() { (void)h->OpenIpcFootprintWizardDialog(); },
                               MacIconId::DesignRules, MacSemanticTint::Copper));
    items.push_back(MakeAction("芯片快速制表建库向导 (CSV/粘贴)...", [h = m_host]() { (void)h->OpenSymbolTableWizardDialog(); },
                               MacIconId::ChipIc, MacSemanticTint::Blue));
    items.push_back(MakeSep());
    items.push_back(MakeAction("打开原生封装绘制编辑器 (高级)...", [h = m_host]() { h->RunSuiteManagerAction("kicad.Control.editFootprints"); },
                               MacIconId::PcbBoard, MacSemanticTint::Green));
    items.push_back(MakeAction("管理 PCB 封装库表...", [h = m_host]() { h->RunSuiteManagerAction("common.SuiteControl.showFootprintLibTable"); },
                               MacIconId::LayersStack, MacSemanticTint::None));
    items.push_back(MakeAction("同步服务器 / Git 团队封装库...", [h = m_host]() { h->OpenServerAndGitDialog(1); },
                               MacIconId::SyncEco, MacSemanticTint::Teal));
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showSchematicLibraryMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeHeader("原理图器件与符号库", MacSemanticTint::Violet));
    items.push_back(MakeAction("打开统一元器件选型数据库...", [h = m_host]() { h->OpenPartsDatabaseDialog("parts"); },
                               MacIconId::PartsDb, MacSemanticTint::Violet, "Ctrl+Shift+L"));
    items.push_back(MakeAction("器件参数与 BOM 物料批量修改...", [h = m_host]() { h->OpenPartsDatabaseDialog("params"); },
                               MacIconId::Properties, MacSemanticTint::Teal, "Ctrl+Shift+B"));
    items.push_back(MakeSep());
    items.push_back(MakeAction("芯片快速制表建库向导 (CSV/粘贴)...", [h = m_host]() { (void)h->OpenSymbolTableWizardDialog(); },
                               MacIconId::ChipIc, MacSemanticTint::Blue));
    items.push_back(MakeAction("IPC-7351 参数化封装 + 3D 建库向导...", [h = m_host]() { (void)h->OpenIpcFootprintWizardDialog(); },
                               MacIconId::DesignRules, MacSemanticTint::Copper));
    items.push_back(MakeSep());
    items.push_back(MakeAction("新建 / 绘制原理图符号...", [h = m_host]() { h->RunSuiteManagerAction("kicad.Control.editSymbols"); },
                               MacIconId::Schematic, MacSemanticTint::Blue));
    items.push_back(MakeAction("管理原理图符号库表...", [h = m_host]() { h->RunSuiteManagerAction("common.SuiteControl.showSymbolLibTable"); },
                               MacIconId::LayersStack, MacSemanticTint::None));
    items.push_back(MakeAction("同步服务器 / Git 团队器件库...", [h = m_host]() { h->OpenServerAndGitDialog(1); },
                               MacIconId::SyncEco, MacSemanticTint::Teal));
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showSheetMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    const auto sheets = m_host->ListActiveProjectSchematics();
    if (sheets.empty())
    {
        return;
    }

    wxString activeSheet;
    if (KIWAY_PLAYER* pl = m_host->ActivePlayer())
    {
        activeSheet = pl->GetActiveViewFileName();
    }
    const wxFileName activeFn(activeSheet);

    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeHeader("当前工程原理图图纸", MacSemanticTint::Teal));
    for (size_t i = 0; i < sheets.size() && i < 64; ++i)
    {
        const wxString    fullWx(sheets[i].wstring());
        const wxFileName  fn(fullWx);
        std::string       itemLabel = std::to_string(i + 1) + ". ";
        const std::string stem      = std::string(fn.GetName().ToUTF8());
        itemLabel += stem.empty() ? std::string(fn.GetFullName().ToUTF8()) : stem;

        const auto sp = sheets[i];
        items.push_back(MakeCheck(itemLabel.c_str(), !activeSheet.IsEmpty() && activeFn.SameAs(fn), true,
                                  [host = m_host, sp]() { host->NavigateToSchematicSheet(sp); },
                                  MacIconId::Schematic, MacSemanticTint::Teal));
    }
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showQuickCategoryMenu(MacToolbarButton* aAnchor,
                                                    const std::string& aCategoryId)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    std::vector<LixteenMenuEntry> items;
    const MacIconId               ic = MacIconForQuickCategory(aCategoryId);
    for (const auto& preset : LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartPresets())
    {
        if (preset.category != aCategoryId)
        {
            continue;
        }
        const std::string& label = preset.menu_label.empty() ? preset.label : preset.menu_label;
        const std::string  pid   = preset.id;
        items.push_back(MakeAction(label.c_str(),
                                   [host = m_host, pid]() { host->TriggerQuickPlaceSchematicPart(pid, false); },
                                   ic, MacSemanticTint::Blue));
    }

    if (items.empty())
    {
        return;
    }

    items.push_back(MakeSep());
    if (aCategoryId != "power")
    {
        items.push_back(MakeAction("从统一封装与元器件数据库选型放置...",
                                   [host = m_host]() { host->OpenPartsDatabaseDialog("parts"); },
                                   MacIconId::PartsDb, MacSemanticTint::Violet));
    }
    items.push_back(MakeAction("从完整符号库检索更多器件 (A)...",
                               [host = m_host]() { host->RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeSymbol", true); },
                               MacIconId::PlaceComponent, MacSemanticTint::Blue));
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showSchematicToolsMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeHeader("绘图与布线效率", MacSemanticTint::Teal));
    items.push_back(MakeAction("2D 测量", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "common.Interactive.measureTool", true); },
                               MacIconId::MeasureRuler, MacSemanticTint::Blue, "Ctrl+Shift+M"));
    items.push_back(MakeAction("一键连续引线与增量标号", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenAutoPinStubs", true); },
                               MacIconId::NetLabel, MacSemanticTint::Teal, "Alt+B"));
    items.push_back(MakeAction("自定义连续引线/总线标号...", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.lixteenCustomPinStubs", true); },
                               MacIconId::DrawBus, MacSemanticTint::Blue, "Ctrl+Alt+B"));
    items.push_back(MakeAction("横向等距分布 (格点吸附)", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.distributeHorizontally", true); },
                               MacIconId::GridUnit, MacSemanticTint::None, "Alt+Shift+H"));
    items.push_back(MakeAction("纵向等距分布 (格点吸附)", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.Align.distributeVertically", true); },
                               MacIconId::GridUnit, MacSemanticTint::None, "Alt+Shift+V"));
    items.push_back(MakeSep());
    items.push_back(MakeHeader("视图与辅助显示", MacSemanticTint::Blue));
    items.push_back(MakeAction("显隐隐藏引脚", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.showHiddenPins", true); },
                               MacIconId::HighContrast, MacSemanticTint::None));
    items.push_back(MakeAction("显隐附加字段", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.showHiddenFields", true); },
                               MacIconId::TextLabel, MacSemanticTint::None));

    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showSchematicSettingsMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeHeader("原理图规则", MacSemanticTint::Blue));
    items.push_back(MakeAction("图纸与编号规则...", [h = m_host]() { h->OpenSchematicSetupDialog("formatting"); },
                               MacIconId::DesignRules, MacSemanticTint::Blue));
    items.push_back(MakeAction("网络对与目标阻抗...", [h = m_host]() { h->OpenSchematicSetupDialog("netclasses"); },
                               MacIconId::NetLabel, MacSemanticTint::Teal));
    items.push_back(MakeAction("ERC 检查级别...", [h = m_host]() { h->OpenSchematicSetupDialog("severities"); },
                               MacIconId::RuleCheck, MacSemanticTint::Amber));
    items.push_back(MakeAction("引脚冲突规则...", [h = m_host]() { h->OpenSchematicSetupDialog("pin_map"); },
                               MacIconId::CrossProbe, MacSemanticTint::Red));
    items.push_back(MakeAction("位号自动编号规则...", [h = m_host]() { h->OpenSchematicSetupDialog("annotation"); },
                               MacIconId::Annotate, MacSemanticTint::Teal));
    items.push_back(MakeAction("图框与标题栏...", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "common.Control.pageSettings", true); },
                               MacIconId::SubSheet, MacSemanticTint::None));
    items.push_back(MakeSep());
    items.push_back(MakeAction("原理图显示设置...", [h = m_host]() { h->OpenSchematicPreferencesDialog(); },
                               MacIconId::SettingsGear, MacSemanticTint::Blue));
    items.push_back(MakeAction("原理图快捷键...", [h = m_host]() { h->ShowShortcutsDialog("schematic"); },
                               MacIconId::CommandKey, MacSemanticTint::None));

    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showPcbToolsMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    auto addCmd = [&](const char* aLbl, const char* aAct, MacIconId aIc, MacSemanticTint aTint = MacSemanticTint::None, const char* aHint = nullptr)
    {
        const std::string act(aAct);
        return MakeAction(aLbl, [h = m_host, act]() { h->RunEditorAction(FRAME_PCB_EDITOR, act, true); }, aIc, aTint, aHint);
    };

    std::vector<LixteenMenuEntry> items = {
        MakeHeader("测量、预览与检查", MacSemanticTint::Blue),
        addCmd("2D 测量", "common.Interactive.measureTool", MacIconId::MeasureRuler, MacSemanticTint::Blue, "Ctrl+Shift+M"),
        MakeAction("打开 3D 视图", [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.show3DViewer", true); },
                   MacIconId::View3D, MacSemanticTint::Green, "Alt+3"),
        MakeAction("一键清除在线 DRC", [h = m_host]() { h->ClearPcbOnlineDrc(); },
                   MacIconId::DeleteEraser, MacSemanticTint::Red),
        addCmd("板卡统计...", "pcbnew.InspectionTool.ShowBoardStatistics", MacIconId::DesignRules, MacSemanticTint::Blue),
        MakeSep(),
        MakeHeader("精确移动、阵列与特殊粘贴 (AD / Allegro)", MacSemanticTint::Teal),
        addCmd("精确坐标移动...", "pcbnew.InteractiveEdit.moveExact", MacIconId::MoveExact, MacSemanticTint::Blue, "Shift+M"),
        addCmd("创建过孔 / 器件阵列...", "pcbnew.Array.createArray", MacIconId::ArrayPattern, MacSemanticTint::Teal, "Ctrl+T"),
        addCmd("特殊粘贴 (带网络 / 跨板)...", "common.Interactive.pasteSpecial", MacIconId::PasteSpecial, MacSemanticTint::Teal, "Ctrl+Alt+V"),
        addCmd("一键扇出封装 (BGA/QFN)", "pcbnew.InteractiveEdit.lixteenFanoutFootprint", MacIconId::PlaceVia, MacSemanticTint::Teal, "Alt+F"),
        addCmd("DXF 板框导入与原点...", "pcbnew.InteractiveEdit.lixteenDxfOutlineOrigin", MacIconId::GraphicShapes, MacSemanticTint::Blue, "Ctrl+Shift+O"),
        MakeSep(),
        MakeHeader("覆铜与批量修线", MacSemanticTint::Copper),
        addCmd("重填全部覆铜", "pcbnew.ZoneFiller.zoneFillAll", MacIconId::FillZone, MacSemanticTint::Copper, "B"),
        addCmd("隐藏全部覆铜", "pcbnew.ZoneFiller.zoneUnfillAll", MacIconId::HighContrast, MacSemanticTint::None, "Ctrl+B"),
        addCmd("局部重灌选区铜皮", "pcbnew.ZoneFiller.lixteenZoneRefillRegion", MacIconId::FillZone, MacSemanticTint::Copper, "Alt+B"),
        addCmd("覆铜区域管理...", "pcbnew.Control.zonesManager", MacIconId::LayersStack, MacSemanticTint::None),
        addCmd("焊盘泪滴...", "pcbnew.GlobalEdit.editTeardrops", MacIconId::PlaceVia, MacSemanticTint::Copper),
        addCmd("批量改线宽 / 过孔...", "pcbnew.GlobalEdit.editTracksAndVias", MacIconId::RouteTrack, MacSemanticTint::None),
        addCmd("清理悬空走线...", "pcbnew.GlobalEdit.cleanupTracksAndVias", MacIconId::DeleteEraser, MacSemanticTint::Red),
        addCmd("批量换层...", "pcbnew.GlobalEdit.swapLayers", MacIconId::LayersStack, MacSemanticTint::None),
    };
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showPcbSettingsMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    auto addSetupPage = [&](const char* aLbl, const char* aKey, MacIconId aIc, MacSemanticTint aTint)
    {
        const std::string key(aKey);
        return MakeAction(aLbl, [h = m_host, key]() { h->OpenBoardSetupDialog(key); }, aIc, aTint);
    };

    std::vector<LixteenMenuEntry> items = {
        MakeHeader("PCB 规则、网络与高速等长", MacSemanticTint::Copper),
        addSetupPage("安全间距与铺铜连接规则矩阵...", "constraints", MacIconId::DesignRules, MacSemanticTint::Copper),
        addSetupPage("网络类、差分对与阻抗视图...", "netclasses", MacIconId::DiffPair, MacSemanticTint::Teal),
        addSetupPage("线宽、过孔与盲埋孔...", "tracks_vias", MacIconId::RouteTrack, MacSemanticTint::Blue),
        addSetupPage("等长组与 xSignal (跨串阻/过孔 Z 轴)...", "tuning_profiles", MacIconId::MeasureRuler, MacSemanticTint::Violet),
        addSetupPage("器件与图纸分组...", "component_classes", MacIconId::PartsDb, MacSemanticTint::Blue),
        MakeSep(),
        addSetupPage("层叠设置 (多铜层 / 嘉立创)...", "stackup", MacIconId::LayersStack, MacSemanticTint::Green),
        addSetupPage("DRC 检查级别...", "severities", MacIconId::RuleCheck, MacSemanticTint::Amber),
        addSetupPage("自定义规则 (.kicad_dru)...", "custom_rules", MacIconId::CommandKey, MacSemanticTint::Violet),
        MakeSep(),
        MakeAction("布线器偏好...",
                   [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.InteractiveRouter.SettingsDialog", true); },
                   MacIconId::RouteTrack, MacSemanticTint::Blue),
        MakeAction("图框与标题栏...",
                   [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.pageSettings", true); },
                   MacIconId::SubSheet, MacSemanticTint::None),
    };
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showSyncEcoMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    const bool isSch = (m_currentKind == lixteen::workbench::DocumentKind::Schematic);
    const bool isPcb = (m_currentKind == lixteen::workbench::DocumentKind::Pcb);

    std::vector<LixteenMenuEntry> items = {
        MakeHeader("原理图 ⇄ PCB 设计同步 (ECO)", MacSemanticTint::Teal),
    };
    items.push_back(MakeAction("原理图 → PCB 同步与变更审查 (ECO)...",
                               [h = m_host]() { (void)h->OpenInteractiveEcoSyncDialog(true); },
                               MacIconId::SyncEco, MacSemanticTint::Teal, "F8"));
    if (!isSch)
    {
        items.push_back(MakeAction("将 PCB 修改反向更新回原理图...",
                                   [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.updateSchematicFromPCB", true); },
                                   MacIconId::SyncEco, MacSemanticTint::Blue));
    }
    items.push_back(MakeSep());
    if (!isPcb)
    {
        items.push_back(MakeAction("批量匹配原理图器件封装...",
                                   [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.assignFootprints", true); },
                                   MacIconId::PcbBoard, MacSemanticTint::Blue));
        items.push_back(MakeAction("从符号库刷新原理图器件...",
                                   [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.InteractiveEdit.updateSymbols", true); },
                                   MacIconId::PlaceComponent, MacSemanticTint::None));
    }
    if (!isSch)
    {
        items.push_back(MakeAction("从封装库刷新 PCB 封装...",
                                   [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.updateFootprints", true); },
                                   MacIconId::PcbBoard, MacSemanticTint::None));
    }
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showCheckVerifyMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    const bool isSch = (m_currentKind == lixteen::workbench::DocumentKind::Schematic);
    const bool isPcb = (m_currentKind == lixteen::workbench::DocumentKind::Pcb);

    std::vector<LixteenMenuEntry> items;
    if (isSch)
    {
        items.push_back(MakeHeader("原理图电气规则检查 (ERC)", MacSemanticTint::Teal));
        items.push_back(MakeAction("运行原理图电气检查 (ERC)...", [h = m_host]() { h->OpenInteractiveErcDialog(); },
                                   MacIconId::Schematic, MacSemanticTint::Teal, "F7"));
        items.push_back(MakeSep());
        items.push_back(MakeAction("电气检查报错级别设置...", [h = m_host]() { h->OpenSchematicSetupDialog("severities"); },
                                   MacIconId::DesignRules, MacSemanticTint::Amber));
    }
    else if (isPcb)
    {
        items.push_back(MakeHeader("PCB 规则与阻抗检查 (DRC)", MacSemanticTint::Green));
        items.push_back(MakeAction("运行 PCB 规则与阻抗检查 (DRC)...", [h = m_host]() { h->OpenInteractiveDrcDialog(); },
                                   MacIconId::PcbBoard, MacSemanticTint::Blue, "F7"));
        items.push_back(MakeAction("一键清除在线 DRC 标记", [h = m_host]() { h->ClearPcbOnlineDrc(); },
                                   MacIconId::DeleteEraser, MacSemanticTint::Red));
        items.push_back(MakeSep());
        items.push_back(MakeAction("DRC 间距与阻抗误差容限设置...", [h = m_host]() { h->OpenBoardSetupDialog("constraints"); },
                                   MacIconId::DesignRules, MacSemanticTint::Copper));
        items.push_back(MakeAction("多物理场仿真 (SI / PI / 热 / RF)...", [h = m_host]() { h->OpenMultiphysicsSimDialog(0); },
                                   MacIconId::HighlightNet, MacSemanticTint::Violet));
    }
    else
    {
        items.push_back(MakeHeader("电气检查与设计规则验证", MacSemanticTint::Green));
        items.push_back(MakeAction("运行原理图电气检查 (ERC)...", [h = m_host]() { h->OpenInteractiveErcDialog(); },
                                   MacIconId::Schematic, MacSemanticTint::Teal));
        items.push_back(MakeAction("运行 PCB 设计规则检查 (DRC)...", [h = m_host]() { h->OpenInteractiveDrcDialog(); },
                                   MacIconId::PcbBoard, MacSemanticTint::Blue));
    }

    items.push_back(MakeSep());
    items.push_back(MakeCheck(isSch ? "左侧 ERC 检查面板" : (isPcb ? "左侧 DRC 检查面板" : "左侧检查结果面板"),
                              m_host->IsCheckInspectorPaneShown(), false,
                              [h = m_host]() { h->ToggleCheckInspectorPane(); },
                              MacIconId::RuleCheck, MacSemanticTint::Red, "Ctrl+Alt+C"));
    items.push_back(MakeCheck("系统消息栏", m_host->IsMessagesPaneShown(), false,
                              [h = m_host]() { h->ToggleMessagesPane(); },
                              MacIconId::SidebarRight, MacSemanticTint::None));
    if (!isSch && !isPcb)
    {
        items.push_back(MakeAction("清除在线 DRC", [h = m_host]() { h->ClearPcbOnlineDrc(); },
                                   MacIconId::DeleteEraser, MacSemanticTint::Red));
    }
    items.push_back(MakeAction("清空检查结果", [h = m_host]() { h->ClearInspectionDiagnostics(); },
                               MacIconId::DeleteEraser, MacSemanticTint::None));
    items.push_back(MakeAction("导出审查报告...", [h = m_host]() { h->PromptExportDiagnosticsReport(); },
                               MacIconId::FabPackage, MacSemanticTint::None));
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showFabExportMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    const bool isSch = (m_currentKind == lixteen::workbench::DocumentKind::Schematic);
    const bool isPcb = (m_currentKind == lixteen::workbench::DocumentKind::Pcb);

    std::vector<LixteenMenuEntry> items;
    if (isSch)
    {
        items.push_back(MakeHeader("原理图文档与 BOM 导出", MacSemanticTint::Teal));
        items.push_back(MakeAction("导出原理图 / 工程 PDF...", [h = m_host]() { h->OpenProjectPdfExportDialog(true, false, 0); },
                                   MacIconId::DocumentSheet, MacSemanticTint::Blue));
        items.push_back(MakeAction("全套原理图 PDF (快捷全页导出)...", [h = m_host]() { h->PromptQuickExportAllSchematicPdf(); },
                                   MacIconId::DocumentSheet, MacSemanticTint::Teal));
        items.push_back(MakeAction("导出标准化 BOM 物料清单 (.csv)...", [h = m_host]() { h->PromptExportStandaloneBomCsv(); },
                                   MacIconId::FabPackage, MacSemanticTint::Teal));
        items.push_back(MakeAction("一键导出 Altium Designer 工程 (.PrjPcb / .SchDoc / .PcbDoc)...",
                                   [h = m_host]() { h->PromptExportAltiumProject(); },
                                   MacIconId::SmartImport, MacSemanticTint::Amber));
        items.push_back(MakeAction("批量核对器件型号 / LCSC 与 BOM...", [h = m_host]() { h->OpenPartsDatabaseDialog("params"); },
                                   MacIconId::PartsDb, MacSemanticTint::Violet));
        items.push_back(MakeSep());

        LixteenMenuEntry advSub;
        advSub.kind     = LixteenMenuEntry::Kind::Submenu;
        advSub.label    = wxString::FromUTF8("高级绘图 / 网表与自定义导出");
        advSub.icon     = MacIconId::Schematic;
        advSub.tint     = MacSemanticTint::None;
        advSub.children = {
            MakeAction("KiCad 原生原理图 BOM 工具...", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.generateBOM", true); },
                       MacIconId::DocumentSheet, MacSemanticTint::Teal),
            MakeAction("原理图高级绘图设置 (PDF / SVG / DXF)...", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "common.Control.plot", true); },
                       MacIconId::Schematic, MacSemanticTint::None),
            MakeAction("导出网表文件 (Netlist / SPICE)...", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.exportNetlist", true); },
                       MacIconId::NetLabel, MacSemanticTint::None),
        };
        items.push_back(std::move(advSub));
    }
    else
    {
        items.push_back(MakeHeader("一键制板与工程输出", MacSemanticTint::Copper));
        items.push_back(MakeAction("一键导出制板包 (Gerber + 钻孔 + BOM + 坐标)...", [h = m_host]() { h->PromptManufacturingExportDialog(); },
                                   MacIconId::FabPackage, MacSemanticTint::Copper));
        items.push_back(MakeAction("一键导出 Altium Designer 工程 (.PrjPcb)...",
                                   [h = m_host]() { h->PromptExportAltiumProject(); },
                                   MacIconId::SmartImport, MacSemanticTint::Amber));
        items.push_back(MakeAction("投板前核对封装与 LCSC 料号...", [h = m_host]() { h->OpenPartsDatabaseDialog("params"); },
                                   MacIconId::PartsDb, MacSemanticTint::Violet));
        items.push_back(MakeSep());

        LixteenMenuEntry pdfSub;
        pdfSub.kind  = LixteenMenuEntry::Kind::Submenu;
        pdfSub.label = wxString::FromUTF8("PDF 图纸输出");
        pdfSub.icon  = MacIconId::DocumentSheet;
        pdfSub.tint  = MacSemanticTint::Blue;
        pdfSub.children.push_back(MakeAction("导出 PCB / 工程 PDF (自定义组合层)...",
                                             [h = m_host, isPcb]() { h->OpenProjectPdfExportDialog(!isPcb, true, 1); },
                                             MacIconId::LayersStack, MacSemanticTint::Blue));
        pdfSub.children.push_back(MakeAction("全套原理图 PDF (快捷全页导出)...",
                                             [h = m_host]() { h->PromptQuickExportAllSchematicPdf(); },
                                             MacIconId::Schematic, MacSemanticTint::Teal));
        pdfSub.children.push_back(MakeAction("PCB 装配位号图 PDF (快捷)...", [h = m_host]() { h->PromptExportPcbAssemblyRefDesPdf(); },
                                             MacIconId::DocumentSheet, MacSemanticTint::Copper));
        pdfSub.children.push_back(MakeAction("PCB 分层图纸 PDF (快捷)...", [h = m_host]() { h->PromptExportPcbLayeredPdf(); },
                                             MacIconId::LayersStack, MacSemanticTint::None));
        items.push_back(std::move(pdfSub));

        LixteenMenuEntry bomSub;
        bomSub.kind     = LixteenMenuEntry::Kind::Submenu;
        bomSub.label    = wxString::FromUTF8("BOM 与贴片坐标 (.csv)");
        bomSub.icon     = MacIconId::PartsDb;
        bomSub.tint     = MacSemanticTint::Teal;
        bomSub.children = {
            MakeAction("标准化 BOM 物料清单 (.csv)...", [h = m_host]() { h->PromptExportStandaloneBomCsv(); },
                       MacIconId::PartsDb, MacSemanticTint::Teal),
            MakeAction("SMT 贴片坐标清单 (.csv)...", [h = m_host]() { h->PromptExportStandaloneCplCsv(); },
                       MacIconId::PlaceComponent, MacSemanticTint::None),
        };
        items.push_back(std::move(bomSub));

        LixteenMenuEntry mechSub;
        mechSub.kind     = LixteenMenuEntry::Kind::Submenu;
        mechSub.label    = wxString::FromUTF8("结构模型 (3D STEP / 2D DXF)");
        mechSub.icon     = MacIconId::View3D;
        mechSub.tint     = MacSemanticTint::Green;
        mechSub.children = {
            MakeAction("整板 3D STEP 模型 (.step)...", [h = m_host]() { h->PromptExportPcb3dModel(); },
                       MacIconId::View3D, MacSemanticTint::Green),
            MakeAction("整板 2D 结构外框 (.dxf)...", [h = m_host]() { h->PromptExportPcbMechanicalDxf(); },
                       MacIconId::GraphicShapes, MacSemanticTint::Amber),
        };
        items.push_back(std::move(mechSub));

        LixteenMenuEntry advSub;
        advSub.kind     = LixteenMenuEntry::Kind::Submenu;
        advSub.label    = wxString::FromUTF8("高级光绘 / 钻孔 / 原生设置");
        advSub.icon     = MacIconId::LayersStack;
        advSub.tint     = MacSemanticTint::Copper;
        advSub.children = {
            MakeAction("PCB 光绘 / Gerber 自定义设置...", [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "common.Control.plot", true); },
                       MacIconId::LayersStack, MacSemanticTint::Copper),
            MakeAction("单独导出钻孔文件...", [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.EditorControl.generateDrillFiles", true); },
                       MacIconId::PlaceVia, MacSemanticTint::None),
            MakeAction("PCB 贴片坐标自定义设置...", [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.EditorControl.generatePosFile", true); },
                       MacIconId::PlaceComponent, MacSemanticTint::None),
            MakeAction("PCB 3D 导出高级设置 (STEP / VRML)...", [h = m_host]() { h->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.EditorControl.exportSTEP", true); },
                       MacIconId::View3D, MacSemanticTint::Green),
        };
        if (!isPcb)
        {
            advSub.children.push_back(MakeSep());
            advSub.children.push_back(MakeAction("原理图高级绘图设置 (PDF / SVG / DXF)...", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "common.Control.plot", true); },
                                                 MacIconId::Schematic, MacSemanticTint::None));
            advSub.children.push_back(MakeAction("导出原理图网表 (Netlist / SPICE)...", [h = m_host]() { h->RunEditorAction(FRAME_SCH, "eeschema.EditorControl.exportNetlist", true); },
                                                 MacIconId::NetLabel, MacSemanticTint::None));
        }
        items.push_back(std::move(advSub));
        items.push_back(MakeSep());
        items.push_back(MakeAction("在 Gerber 查看器中核对输出...", [h = m_host]() { h->RunSuiteManagerAction("kicad.Control.viewGerbers"); },
                                   MacIconId::FabPackage, MacSemanticTint::Copper));
    }
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showCrossProbeMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    const bool        cpOn     = m_host->GetUiPreferences().cross_probing_enabled;
    const bool        autoHlOn = m_host->GetUiPreferences().pcb_click_auto_highlight_net;
    const std::string jumpSc   = m_host->GetEffectiveShortcut("lixteen.cross_probe_shuttle");
    const std::string schSc    = m_host->GetEffectiveShortcut("lixteen.switch_sch");
    const std::string pcbSc    = m_host->GetEffectiveShortcut("lixteen.switch_pcb");
    const std::string splitSc  = m_host->GetEffectiveShortcut("lixteen.toggle_split_view");

    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeHeader("原理图 ⇄ PCB 联动与快捷跳转", MacSemanticTint::Blue));
    items.push_back(MakeAction(
        "原理图 ⇄ PCB 联动定位跳转",
        [h = m_host]() { h->ShuttleCrossProbeToCounterpart(); },
        MacIconId::CrossProbe, MacSemanticTint::Blue,
        jumpSc.empty() ? nullptr : jumpSc.c_str()));
    items.push_back(MakeAction(
        "切换到原理图画布",
        [h = m_host]() { h->SwitchToOrOpenPlayer(FRAME_SCH); },
        MacIconId::Schematic, MacSemanticTint::None,
        schSc.empty() ? nullptr : schSc.c_str()));
    items.push_back(MakeAction(
        "切换到 PCB 画布",
        [h = m_host]() { h->SwitchToOrOpenPlayer(FRAME_PCB_EDITOR); },
        MacIconId::PcbBoard, MacSemanticTint::None,
        pcbSc.empty() ? nullptr : pcbSc.c_str()));
    items.push_back(MakeSep());
    items.push_back(MakeCheck(
        "开启原理图 ⇄ PCB 交叉定位与 3D 联动同步",
        cpOn, false,
        [h = m_host, cpOn]() { h->SetCrossProbingEnabled(!cpOn); },
        MacIconId::CrossProbe, MacSemanticTint::Teal));
    items.push_back(MakeCheck(
        "点击 PCB 走线/过孔自动高亮整条网络（默认关闭）",
        autoHlOn, false,
        [h = m_host, autoHlOn]() { h->SetPcbClickAutoHighlightNet(!autoHlOn); },
        MacIconId::HighlightNet, MacSemanticTint::Amber));
    items.push_back(MakeAction(
        "原理图 ⇄ PCB 左右双屏对照",
        [h = m_host]() { h->ToggleQuickSplitView(); },
        MacIconId::SplitScreen, MacSemanticTint::Blue,
        splitSc.empty() ? nullptr : splitSc.c_str()));
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::showAppearanceMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    const LixteenUiPreferences& prefs = m_host->GetUiPreferences();
    const LIXTEEN_THEME_MODE    mode  = m_host->GetWorkbenchThemeMode();
    const double                curPt = m_host->GetUiFontPt();

    std::vector<LixteenMenuEntry> items;
    items.push_back(MakeHeader("主题外观", MacSemanticTint::Blue));
    items.push_back(MakeCheck("亮色",
                              mode == LIXTEEN_THEME_MODE::LIGHT, true,
                              [h = m_host]() { h->SetWorkbenchThemeMode(LIXTEEN_THEME_MODE::LIGHT); },
                              MacIconId::Appearance, MacSemanticTint::Amber));
    items.push_back(MakeCheck("暗色",
                              mode == LIXTEEN_THEME_MODE::DARK, true,
                              [h = m_host]() { h->SetWorkbenchThemeMode(LIXTEEN_THEME_MODE::DARK); },
                              MacIconId::Appearance, MacSemanticTint::Blue));
    items.push_back(MakeCheck("护眼",
                              mode == LIXTEEN_THEME_MODE::EYECARE, true,
                              [h = m_host]() { h->SetWorkbenchThemeMode(LIXTEEN_THEME_MODE::EYECARE); },
                              MacIconId::Appearance, MacSemanticTint::Green));

    items.push_back(MakeSep());
    {
        const double      recPt   = m_host->GetRecommendedDefaultUiFontPt();
        const std::string tierLbl = m_host->GetDisplayResolutionTierLabel();

        LixteenMenuEntry slider;
        slider.kind               = LixteenMenuEntry::Kind::Slider;
        slider.label              = wxString::FromUTF8("界面字号");
        slider.sliderMin          = kLixteenUiFontMinPt;
        slider.sliderMax          = kLixteenUiFontMaxPt;
        slider.sliderValue        = curPt;
        slider.sliderDefault      = recPt;
        slider.sliderLeftLabel    = wxString::FromUTF8("小");
        slider.sliderRightLabel   = wxString::FromUTF8("大");
        slider.sliderUnit         = wxS("pt");
        slider.sliderResetLabel   = wxString::FromUTF8("恢复默认");
        slider.sliderDefaultLabel = wxString::Format(
            wxString::FromUTF8("%s 默认 %.1fpt"), wxString::FromUTF8(tierLbl), recPt);
        slider.onSliderChanged    = [h = m_host, recPt](double aPt, bool aFinal)
        {
            if (h)
            {
                const bool isAutoDefault = aFinal && (std::abs(aPt - recPt) < 0.05);
                if (isAutoDefault)
                {
                    h->ResetUiFontPt();
                }
                else
                {
                    h->SetUiFontPt(aPt, aFinal, true);
                }
            }
        };
        items.push_back(std::move(slider));
    }

    items.push_back(MakeSep());
    {
        const LIXTEEN_GPU_HARDWARE_INFO          hwInfo = LixteenDetectGraphicsHardware();
        const LIXTEEN_GRAPHICS_PERF_MODE         gMode  = m_host->GetGraphicsPerfMode();
        const LIXTEEN_EFFECTIVE_GRAPHICS_PROFILE eff    = LixteenGetEffectiveGraphicsProfile();

        LixteenMenuEntry perfSeg;
        perfSeg.kind            = LixteenMenuEntry::Kind::Segmented;
        perfSeg.label           = wxString::FromUTF8("图形性能模式");
        perfSeg.segmentBadge    = wxString::FromUTF8(LixteenGpuTierBadgeLabel(hwInfo));
        perfSeg.tint            = (hwInfo.tier == LIXTEEN_GPU_TIER::DISCRETE)
                                      ? MacSemanticTint::Green
                                      : (hwInfo.tier == LIXTEEN_GPU_TIER::SOFTWARE
                                             ? MacSemanticTint::Amber
                                             : MacSemanticTint::Teal);
        perfSeg.segmentLabels   = {
            wxString::FromUTF8("自动"),
            wxString::FromUTF8("核显流畅"),
            wxString::FromUTF8("高画质"),
            wxString::FromUTF8("软渲染"),
        };
        perfSeg.segmentIndex    = (gMode == LIXTEEN_GRAPHICS_PERF_MODE::CUSTOM)
                                      ? -1
                                      : std::clamp(static_cast<int>(gMode), 0, 3);
        perfSeg.segmentSubtitle = wxString::FromUTF8(eff.summaryZh);
        perfSeg.onSegmentChanged = [h = m_host](int aIdx) -> wxString
        {
            const auto nextMode = static_cast<LIXTEEN_GRAPHICS_PERF_MODE>(std::clamp(aIdx, 0, 3));
            if (h)
            {
                h->SetGraphicsPerfMode(nextMode);
            }
            return wxString::FromUTF8(LixteenGetEffectiveGraphicsProfile().summaryZh);
        };
        items.push_back(std::move(perfSeg));
    }

    items.push_back(MakeSep());
    items.push_back(MakeHeader("画布字体（默认 Times New Roman）", MacSemanticTint::Teal));

    const auto& fonts = LIXTEEN_WORKBENCH_HOST::SupportedCanvasFonts();
    for (const auto& fName : fonts)
    {
        std::string label = fName;
        if (fName == "Times New Roman")
        {
            label += " (默认)";
        }
        else if (fName == "Sarasa UI SC")
        {
            label += " (更纱黑体 · 中文回退)";
        }
        else if (fName == "Resource Han Rounded CN")
        {
            label += " (资源圆体)";
        }
        else if (fName == "Microsoft YaHei")
        {
            label += " (微软雅黑)";
        }
        items.push_back(MakeCheck(label.c_str(), prefs.canvas_font == fName, true,
                                  [h = m_host, fName]() { h->SetCanvasFont(fName); },
                                  MacIconId::TextLabel, MacSemanticTint::None));
    }

    items.push_back(MakeSep());
    items.push_back(MakeCheck("隐藏底部冗余状态栏", prefs.compact_toolbars, false,
                              [h = m_host, v = !prefs.compact_toolbars]() { h->SetCompactToolbars(v); },
                              MacIconId::Properties, MacSemanticTint::None));

    items.push_back(MakeSep());
    items.push_back(MakeHeader("工作台面板位置与布局", MacSemanticTint::Blue));
    items.push_back(MakeAction("恢复默认工作台布局",
                               [h = m_host]() { h->ResetWorkbenchLayoutToDefault(); },
                               MacIconId::SplitScreen, MacSemanticTint::Amber));

    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::buildGlobalSettingsEntries(std::vector<lixteen::wb::LixteenMenuEntry>& aOut) const
{
    if (!m_host)
    {
        return;
    }

    LIXTEEN_WORKBENCH_HOST* const hostPtr = m_host;
    const LixteenUiPreferences&   prefs   = hostPtr->GetUiPreferences();
    aOut.push_back(MakeHeader("软件与编辑器设置", MacSemanticTint::Blue));
    aOut.push_back(MakeAction("Lixteen 账号与云同步...", [h = hostPtr]() { h->OpenCloudAccountDialog(); },
                              MacIconId::CloudSync, MacSemanticTint::Blue));
    aOut.push_back(MakeAction("通用设置...", [h = hostPtr]() { h->OpenWorkbenchCommonPreferencesDialog(); },
                              MacIconId::SettingsGear, MacSemanticTint::None));
    aOut.push_back(MakeAction("原理图设置...", [h = hostPtr]() { h->OpenSchematicPreferencesDialog(); },
                              MacIconId::Schematic, MacSemanticTint::Teal));
    aOut.push_back(MakeAction("PCB 设置...", [h = hostPtr]() { h->OpenPcbPreferencesDialog(); },
                              MacIconId::PcbBoard, MacSemanticTint::Copper));
    aOut.push_back(MakeAction("AI 设置与密钥...", [h = hostPtr]() { h->OpenAiSettingsDialog(0); },
                              MacIconId::AiSparkles, MacSemanticTint::Violet));
    aOut.push_back(MakeAction("密钥管理...", [h = hostPtr]() { h->OpenAiSettingsDialog(1); },
                              MacIconId::CommandKey, MacSemanticTint::Blue));
    aOut.push_back(MakeAction("快捷键中心...", [h = hostPtr]() { h->ShowShortcutsDialog(); },
                              MacIconId::CommandKey, MacSemanticTint::None, "Ctrl+Alt+K"));
    aOut.push_back(MakeCheck("右键拖动平移画布", prefs.ad_right_drag_pan, false,
                             [h = hostPtr, v = !prefs.ad_right_drag_pan]() { h->SetAdRightDragPan(v); }));

    aOut.push_back(MakeSep());
    aOut.push_back(MakeHeader("库与路径", MacSemanticTint::Blue));
    aOut.push_back(MakeAction("器件选型库...", [h = hostPtr]() { h->OpenPartsDatabaseDialog("parts"); },
                              MacIconId::PartsDb, MacSemanticTint::Violet, "Ctrl+Shift+L"));
    aOut.push_back(MakeAction("符号库管理...", [h = hostPtr]() { h->RunSuiteManagerAction("common.SuiteControl.showSymbolLibTable"); },
                              MacIconId::PartsDb, MacSemanticTint::Blue));
    aOut.push_back(MakeAction("封装库管理...", [h = hostPtr]() { h->RunSuiteManagerAction("common.SuiteControl.showFootprintLibTable"); },
                              MacIconId::PartsDb, MacSemanticTint::Copper));
    aOut.push_back(MakeAction("路径与环境变量...", [h = hostPtr]() { h->RunSuiteManagerAction("common.SuiteControl.configurePaths"); },
                              MacIconId::OpenFolder, MacSemanticTint::None));
    aOut.push_back(MakeAction("本地服务器与 Git 仓库...", [h = hostPtr]() { h->OpenServerAndGitDialog(0); },
                              MacIconId::SyncEco, MacSemanticTint::Teal));
    if (hostPtr->FindManagedRepoForActiveProject().has_value())
    {
        aOut.push_back(MakeAction("当前工程 Git Pull 更新...", [h = hostPtr]() { h->PromptQuickActiveProjectGitPull(); },
                                  MacIconId::Refresh, MacSemanticTint::Blue));
        aOut.push_back(MakeAction("当前工程 Commit & Push...", [h = hostPtr]() { h->PromptQuickActiveProjectGitPush(); },
                                  MacIconId::Save, MacSemanticTint::Green));
    }
}

std::vector<std::string> LIXTEEN_CONTEXT_TOOLBAR::GlobalSettingsMenuLabels() const
{
    std::vector<lixteen::wb::LixteenMenuEntry> entries;
    buildGlobalSettingsEntries(entries);
    std::vector<std::string> labels;
    labels.reserve(entries.size());
    for (const auto& entry : entries)
    {
        if (entry.kind == LixteenMenuEntry::Kind::Action ||
            entry.kind == LixteenMenuEntry::Kind::Submenu)
        {
            const wxScopedCharBuffer u8 = entry.label.ToUTF8();
            labels.emplace_back(u8 ? u8.data() : "");
        }
    }
    return labels;
}

void LIXTEEN_CONTEXT_TOOLBAR::showGlobalSettingsMenu(MacToolbarButton* aAnchor)
{
    if (!m_host || !aAnchor)
    {
        return;
    }

    std::vector<LixteenMenuEntry> items;
    buildGlobalSettingsEntries(items);
    ShowLixteenPopupMenu(aAnchor, items);
}

void LIXTEEN_CONTEXT_TOOLBAR::refreshDynamicTooltips()
{
    if (!m_host || m_tooltipsClean)
    {
        return;
    }
    const std::string fSc     = m_host->GetEffectiveShortcut("lixteen.quick_find");
    const std::string kSc     = m_host->GetEffectiveShortcut("lixteen.command_palette");
    const std::string splitSc = m_host->GetEffectiveShortcut("lixteen.toggle_split_view");
    const std::string syncSc  = m_host->GetEffectiveShortcut("lixteen.sync_sch_to_pcb");
    const std::string checkSc = m_host->GetEffectiveShortcut("lixteen.run_erc_drc");
    const std::string aiRevSc = m_host->GetEffectiveShortcut("lixteen.ai_design_review");
    const std::string fabSc   = m_host->GetEffectiveShortcut("lixteen.export_fab_package");
    const std::string agentSc = m_host->GetEffectiveShortcut("lixteen.toggle_ai_pane");
    const std::string jumpSc  = m_host->GetEffectiveShortcut("lixteen.cross_probe_shuttle");

    const std::string sig =
        fSc + "\n" + kSc + "\n" + splitSc + "\n" + syncSc + "\n" + checkSc + "\n" +
        aiRevSc + "\n" + fabSc + "\n" + agentSc + "\n" + jumpSc;
    m_tooltipsClean = true;
    if (sig == m_lastTooltipSig)
    {
        return;
    }
    m_lastTooltipSig = sig;

    auto fmtWithSc = [](const char* aBaseUtf8, const std::string& aSc, const char* aSuffixUtf8 = nullptr) -> wxString
    {
        std::string s(aBaseUtf8);
        if (!aSc.empty())
        {
            s += " (" + aSc + ")";
        }
        if (aSuffixUtf8 && *aSuffixUtf8)
        {
            s += aSuffixUtf8;
        }
        return wxString::FromUTF8(s);
    };
    if (m_splitViewBtn)
    {
        m_splitViewBtn->SetToolTip(
            fmtWithSc("点击快速开启/退出分屏 · 下拉切换双原理图/上下分屏/三联视图", splitSc));
    }
    if (m_spotlightBtn)
    {
        std::string tip = "快捷查找器件、网络、引脚、图纸与命令";
        if (!fSc.empty() || !kSc.empty())
        {
            tip += " (";
            if (!fSc.empty())
                tip += fSc;
            if (!fSc.empty() && !kSc.empty())
                tip += " / ";
            if (!kSc.empty())
                tip += kSc;
            tip += ")";
        }
        m_spotlightBtn->SetToolTip(wxString::FromUTF8(tip));
    }
    if (m_syncEcoBtn)
    {
        m_syncEcoBtn->SetToolTip(
            fmtWithSc("原理图 → PCB 同步与变更审查", syncSc, " · 勾选变更项、先审查 (绿/红点) 再同步，下拉支持反向更新"));
    }
    if (m_checkBtn)
    {
        const char* checkTitle = (m_currentKind == lixteen::workbench::DocumentKind::Schematic)
                                     ? "运行原理图电气规则检查 (ERC)"
                                     : (m_currentKind == lixteen::workbench::DocumentKind::Pcb
                                            ? "运行 PCB 设计规则检查 (DRC)"
                                            : "运行规则检查");
        m_checkBtn->SetToolTip(fmtWithSc(checkTitle, checkSc, " · 下拉查看规则设置与报告导出"));
    }
    if (m_aiCheckBtn)
    {
        m_aiCheckBtn->SetToolTip(
            fmtWithSc("使用大模型 AI 执行深度硬件设计规范审查", aiRevSc));
    }
    if (m_fabExportBtn)
    {
        m_fabExportBtn->SetToolTip(
            fmtWithSc("一键导出 Gerber / 钻孔 + BOM + 贴片 CPL", fabSc, " · 下拉分项导出 PDF/BOM/STEP"));
    }
    if (m_agentBtn)
    {
        m_agentBtn->SetToolTip(
            fmtWithSc("展开 / 收起 AI 设计助手对话栏", agentSc));
    }
    if (m_crossProbeBtn)
    {
        m_crossProbeBtn->SetToolTip(
            fmtWithSc("点击开关原理图 ⇄ PCB 交叉高亮 · 下拉或按快捷键立即联动跳转", jumpSc));
    }
}
