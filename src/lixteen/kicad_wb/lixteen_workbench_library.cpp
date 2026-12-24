// Lixteen EDA Workbench Host — Parts Library, Quick Parts, LCSC, Wizards & Standard Library CRUD domain.
#include "kicad_wb/lixteen_workbench_host_internal.h"
#include "kicad_wb/lixteen_lcsc_browser_dialog.h"
#include "lixteen/pcb/component_dnp_policy.h"
#include <lixteen/contracts/library_contract.h>
#include <wx/app.h>
#include <wx/dcbuffer.h>
#include <wx/display.h>
#include <wx/eventfilter.h>
#include <wx/graphics.h>
#include <wx/toplevel.h>
#include <wx/weakref.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <set>
#include <sstream>

using namespace lixteen::wb::host_detail;

namespace
{

struct WorkspaceScanCooldownState
{
    const LIXTEEN_WORKBENCH_HOST*         host = nullptr;
    std::filesystem::path                 userLibRoot;
    std::filesystem::path                 activeProjDir;
    std::chrono::steady_clock::time_point lastScanTime{};
};

WorkspaceScanCooldownState& GetWorkspaceScanCooldownState()
{
    static WorkspaceScanCooldownState s_state;
    return s_state;
}

void InvalidateWorkspaceScanCooldown()
{
    GetWorkspaceScanCooldownState().lastScanTime = {};
}

// Project-local wizard parts stay strictly isolated in memory per active project directory
// so saving to "当前工程局部库" never pollutes the global user SQLite PartsDatabase with ghost rows.
struct ProjectTransientWizardPartsCache
{
    std::filesystem::path                               projectDir;
    std::map<std::string, lixteen::library::PartRecord> partsById;
};

ProjectTransientWizardPartsCache& GetProjectTransientWizardPartsCache()
{
    static ProjectTransientWizardPartsCache s_cache;
    return s_cache;
}

void RememberProjectTransientWizardPart(const std::filesystem::path&      aProjectDir,
                                        const lixteen::library::PartRecord& aPart)
{
    if (aProjectDir.empty() || aPart.part_id.empty()) return;
    std::error_code ec;
    const auto canonDir = std::filesystem::weakly_canonical(aProjectDir, ec);
    auto& cache = GetProjectTransientWizardPartsCache();
    if (cache.projectDir != canonDir)
    {
        cache.projectDir = canonDir;
        cache.partsById.clear();
    }
    cache.partsById[aPart.part_id] = aPart;
}

const lixteen::library::PartRecord* FindProjectTransientWizardPart(
    const std::filesystem::path& aProjectDir,
    const std::string&           aPartId)
{
    if (aProjectDir.empty() || aPartId.empty()) return nullptr;
    std::error_code ec;
    const auto canonDir = std::filesystem::weakly_canonical(aProjectDir, ec);
    auto& cache = GetProjectTransientWizardPartsCache();
    if (cache.projectDir != canonDir)
    {
        cache.projectDir = canonDir;
        cache.partsById.clear();
        return nullptr;
    }
    const auto it = cache.partsById.find(aPartId);
    return (it != cache.partsById.end()) ? &it->second : nullptr;
}

struct PendingBrowserPlaceState
{
    wxWeakRef<lixteen::wb::LIXTEEN_LCSC_BROWSER_DIALOG> dlg;
    LIXTEEN_WORKBENCH_HOST*                             host              = nullptr;
    int                                                 baselineCount     = 0;
    bool                                                waitingForImport  = false;
};

PendingBrowserPlaceState& GetPendingBrowserPlaceState()
{
    static PendingBrowserPlaceState s_pending;
    return s_pending;
}

void HideFloatingPartsStudioForCanvasPlace(LIXTEEN_WORKBENCH_HOST* aHost)
{
    if (!aHost) return;
    wxWindow* topWin = wxTheApp ? wxTheApp->GetTopWindow() : nullptr;
    (void)topWin;
    // Close or hide any open Studio / Parts DB dialog so the active canvas receives immediate placement focus
    for (wxWindow* tl : wxTopLevelWindows)
    {
        auto* partsDlg = dynamic_cast<lixteen::wb::LIXTEEN_PARTS_DB_DIALOG*>(tl);
        if (!partsDlg || !partsDlg->IsShown()) continue;
        if (partsDlg->IsModal())
            partsDlg->EndModal(wxID_OK);
        else
            partsDlg->Hide();
    }
    aHost->NotifyPartsLibraryWindowHidden();
}

void TriggerImportAndPlaceOnActiveCanvas(LIXTEEN_WORKBENCH_HOST* aHost,
                                         const std::string&      aPartId,
                                         const std::string&      aFootprintFpid)
{
    if (!aHost) return;
    aHost->RefreshAllPartsLibraryViews();
    HideFloatingPartsStudioForCanvasPlace(aHost);

    KIWAY_PLAYER* activePl = aHost->ActivePlayer();
    const bool    preferPcb = (activePl && activePl->GetFrameType() == FRAME_PCB_EDITOR);

    const lixteen::library::PartRecord* part =
        !aPartId.empty() ? aHost->GetPartsDatabase().FindPart(aPartId) : nullptr;

    if (preferPcb)
    {
        std::string fpid = aFootprintFpid;
        if (fpid.empty() && part && !part->footprint_id.empty())
        {
            const auto* fp = aHost->GetPartsDatabase().FindFootprint(part->footprint_id);
            fpid           = (fp && !fp->kicad_fpid.empty()) ? fp->kicad_fpid : part->footprint_id;
        }
        if (!fpid.empty())
        {
            (void)aHost->PlaceGlobalFootprintInPcb(
                fpid,
                part ? part->value : std::string(),
                part ? part->part_id : aPartId,
                part ? part->lcsc_part : std::string(),
                part ? part->mpn : std::string(),
                part ? part->manufacturer : std::string());
            return;
        }
    }

    if (!aPartId.empty())
    {
        if (aHost->PlaceDatabasePartInSchematic(aPartId, false))
            return;
    }

    if (!aFootprintFpid.empty())
    {
        (void)aHost->PlaceGlobalFootprintInPcb(aFootprintFpid);
    }
}

lixteen::wb::MacToolbarButton* FindToolbarButtonByLabelRecursive(wxWindow*       aRoot,
                                                                 const wxString& aLabel)
{
    if (!aRoot) return nullptr;
    if (auto* btn = dynamic_cast<lixteen::wb::MacToolbarButton*>(aRoot))
    {
        if (btn->GetLabel() == aLabel)
            return btn;
    }
    for (wxWindow* child : aRoot->GetChildren())
    {
        if (auto* found = FindToolbarButtonByLabelRecursive(child, aLabel))
            return found;
    }
    return nullptr;
}

class LixteenImportAndPlaceDialogFilter final : public wxEventFilter
{
public:
    void BindHost(LIXTEEN_WORKBENCH_HOST* aHost) { m_host = aHost; }

    int FilterEvent(wxEvent& aEvent) override
    {
        const wxEventType et = aEvent.GetEventType();
        if (et != wxEVT_SHOW && et != wxEVT_INIT_DIALOG)
            return Event_Skip;

        if (!m_host)
            return Event_Skip;

        wxObject* obj = aEvent.GetEventObject();
        if (!obj)
            return Event_Skip;

        if (auto* lcscDlg = dynamic_cast<lixteen::wb::LIXTEEN_LCSC_IMPORT_DIALOG*>(obj))
        {
            injectForLcscImportDialog(lcscDlg);
        }
        else if (auto* dsDlg = dynamic_cast<lixteen::wb::LIXTEEN_DATASHEET_AI_DIALOG*>(obj))
        {
            injectForDatasheetAiDialog(dsDlg);
        }
        else if (auto* brDlg = dynamic_cast<lixteen::wb::LIXTEEN_LCSC_BROWSER_DIALOG*>(obj))
        {
            injectForLcscBrowserDialog(brDlg);
        }
        return Event_Skip;
    }

private:
    void injectForLcscImportDialog(lixteen::wb::LIXTEEN_LCSC_IMPORT_DIALOG* aDlg)
    {
        if (!aDlg || aDlg->FindWindow(wxS("lx_import_and_place_btn")))
            return;
        wxWindow* okBtn = aDlg->FindWindow(wxID_OK);
        wxSizer*  foot  = okBtn ? okBtn->GetContainingSizer() : nullptr;
        if (!okBtn || !foot)
            return;

        auto* placeBtn = new lixteen::wb::MacToolbarButton(
            aDlg, wxID_ANY, wxString::FromUTF8("导入并立即放置"),
            lixteen::wb::MacIconId::PlaceComponent, lixteen::wb::MacButtonVariant::PrimaryAccent);
        placeBtn->SetName(wxS("lx_import_and_place_btn"));
        placeBtn->SetMinHeightDip(30);
        placeBtn->SetToolTip(wxString::FromUTF8("一键将当前器件导入统一库，关闭弹窗并立即在当前原理图或 PCB 画布交互放置"));
        foot->Add(placeBtn, 0, wxLEFT, aDlg->FromDIP(8));
        placeBtn->ApplyTheme(m_host->IsDarkWorkbenchTheme());
        ::LixteenApplyUiFontToWindowTree(placeBtn);

        wxWeakRef<lixteen::wb::LIXTEEN_LCSC_IMPORT_DIALOG> weakDlg(aDlg);
        wxWeakRef<wxWindow>                                weakOk(okBtn);
        LIXTEEN_WORKBENCH_HOST*                            host = m_host;

        placeBtn->Bind(wxEVT_UPDATE_UI, [weakDlg, weakOk](wxUpdateUIEvent& aUiEvt) {
            const bool canAct = (weakOk && weakOk->IsEnabled()) ||
                                (weakDlg && !weakDlg->GetImportedPartId().empty());
            aUiEvt.Enable(canAct);
        });
        placeBtn->Bind(wxEVT_BUTTON, [weakDlg, weakOk, host](wxCommandEvent&) {
            if (!weakDlg || !host) return;
            if (weakOk && weakOk->IsEnabled())
            {
                wxCommandEvent clickEvt(wxEVT_BUTTON, wxID_OK);
                clickEvt.SetEventObject(weakOk.get());
                weakOk->ProcessWindowEvent(clickEvt);
            }
            if (!weakDlg) return;
            const std::string partId = weakDlg->GetImportedPartId();
            const std::string fpid   = weakDlg->GetImportedFootprintFpid();
            if (partId.empty() && fpid.empty())
                return;

            if (weakDlg->IsModal())
                weakDlg->EndModal(wxID_OK);
            else
                weakDlg->Close();

            if (wxTheApp)
            {
                wxTheApp->CallAfter([host, partId, fpid]() {
                    TriggerImportAndPlaceOnActiveCanvas(host, partId, fpid);
                });
            }
        });
        aDlg->Layout();
    }

    void injectForDatasheetAiDialog(lixteen::wb::LIXTEEN_DATASHEET_AI_DIALOG* aDlg)
    {
        if (!aDlg || aDlg->FindWindow(wxS("lx_import_and_place_btn")))
            return;
        wxWindow* okBtn = aDlg->FindWindow(wxID_OK);
        wxSizer*  foot  = okBtn ? okBtn->GetContainingSizer() : nullptr;
        if (!okBtn || !foot)
            return;

        auto* placeBtn = new lixteen::wb::MacToolbarButton(
            aDlg, wxID_ANY, wxString::FromUTF8("导入并立即放置"),
            lixteen::wb::MacIconId::PlaceComponent, lixteen::wb::MacButtonVariant::PrimaryAccent);
        placeBtn->SetName(wxS("lx_import_and_place_btn"));
        placeBtn->SetMinHeightDip(30);
        placeBtn->SetToolTip(wxString::FromUTF8("一键生成符号、IPC-7351 封装与 3D 模型入库，关闭弹窗并立即在画布交互放置"));
        foot->Add(placeBtn, 0, wxLEFT, aDlg->FromDIP(8));
        placeBtn->ApplyTheme(m_host->IsDarkWorkbenchTheme());
        ::LixteenApplyUiFontToWindowTree(placeBtn);

        wxWeakRef<lixteen::wb::LIXTEEN_DATASHEET_AI_DIALOG> weakDlg(aDlg);
        wxWeakRef<wxWindow>                                 weakOk(okBtn);
        LIXTEEN_WORKBENCH_HOST*                             host = m_host;

        placeBtn->Bind(wxEVT_UPDATE_UI, [weakOk](wxUpdateUIEvent& aUiEvt) {
            aUiEvt.Enable(weakOk && weakOk->IsEnabled());
        });
        placeBtn->Bind(wxEVT_BUTTON, [weakDlg, weakOk, host](wxCommandEvent&) {
            if (!weakDlg || !weakOk || !host || !weakOk->IsEnabled()) return;
            wxCommandEvent clickEvt(wxEVT_BUTTON, wxID_OK);
            clickEvt.SetEventObject(weakOk.get());
            weakOk->ProcessWindowEvent(clickEvt);

            if (!weakDlg) return;
            const std::string partId = weakDlg->GetSavedPartId();
            const std::string fpid   = weakDlg->GetSavedFootprintFpid();
            if (partId.empty() && fpid.empty())
                return;

            if (weakDlg->IsModal())
                weakDlg->EndModal(wxID_OK);

            if (wxTheApp)
            {
                wxTheApp->CallAfter([host, partId, fpid]() {
                    TriggerImportAndPlaceOnActiveCanvas(host, partId, fpid);
                });
            }
        });
        aDlg->Layout();
    }

    void injectForLcscBrowserDialog(lixteen::wb::LIXTEEN_LCSC_BROWSER_DIALOG* aDlg)
    {
        if (!aDlg || aDlg->FindWindow(wxS("lx_import_and_place_btn")))
            return;
        auto* impBtn = FindToolbarButtonByLabelRecursive(aDlg, wxString::FromUTF8("一键导入库"));
        if (!impBtn)
            impBtn = FindToolbarButtonByLabelRecursive(aDlg, wxString::FromUTF8("已入库 · 重新导入"));
        wxSizer* actRow = impBtn ? impBtn->GetContainingSizer() : nullptr;
        wxWindow* card  = impBtn ? impBtn->GetParent() : nullptr;
        if (!impBtn || !actRow || !card)
            return;

        auto* placeBtn = new lixteen::wb::MacToolbarButton(
            card, wxID_ANY, wxString::FromUTF8("导入并立即放置"),
            lixteen::wb::MacIconId::PlaceComponent, lixteen::wb::MacButtonVariant::PrimaryAccent);
        placeBtn->SetName(wxS("lx_import_and_place_btn"));
        placeBtn->SetMinHeightDip(26);
        placeBtn->SetToolTip(wxString::FromUTF8("一键拉取并导入当前识别到的立创器件，自动关闭窗口并在原理图或 PCB 画布交互放置"));
        actRow->Add(placeBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxTOP | wxBOTTOM, aDlg->FromDIP(6));
        placeBtn->ApplyTheme(m_host->IsDarkWorkbenchTheme());
        ::LixteenApplyUiFontToWindowTree(placeBtn);

        wxWeakRef<lixteen::wb::LIXTEEN_LCSC_BROWSER_DIALOG> weakDlg(aDlg);
        wxWeakRef<lixteen::wb::MacToolbarButton>            weakImp(impBtn);
        LIXTEEN_WORKBENCH_HOST*                             host = m_host;

        placeBtn->Bind(wxEVT_UPDATE_UI, [weakDlg, weakImp](wxUpdateUIEvent& aUiEvt) {
            const bool canAct = (weakImp && weakImp->IsEnabled()) ||
                                (weakDlg && !weakDlg->GetLastImportedPartId().empty());
            aUiEvt.Enable(canAct);
        });
        placeBtn->Bind(wxEVT_BUTTON, [weakDlg, weakImp, host](wxCommandEvent&) {
            if (!weakDlg || !host) return;
            if (weakImp && weakImp->IsEnabled())
            {
                auto& pend            = GetPendingBrowserPlaceState();
                pend.dlg              = weakDlg;
                pend.host             = host;
                pend.baselineCount    = weakDlg->GetImportedCount();
                pend.waitingForImport = true;

                wxCommandEvent clickEvt(wxEVT_BUTTON, weakImp->GetId());
                clickEvt.SetEventObject(weakImp.get());
                weakImp->ProcessWindowEvent(clickEvt);
                return;
            }
            const std::string lastPid = weakDlg->GetLastImportedPartId();
            if (!lastPid.empty())
            {
                weakDlg->Close();
                if (wxTheApp)
                {
                    wxTheApp->CallAfter([host, lastPid]() {
                        TriggerImportAndPlaceOnActiveCanvas(host, lastPid, {});
                    });
                }
            }
        });
        card->Layout();
        aDlg->Layout();
    }

    LIXTEEN_WORKBENCH_HOST* m_host = nullptr;
};

void EnsureImportAndPlaceDialogFilterInstalled(LIXTEEN_WORKBENCH_HOST* aHost, wxWindow* aLifecycleOwner)
{
    if (!aHost) return;
    static LixteenImportAndPlaceDialogFilter s_filter;
    static bool                              s_installed = false;
    s_filter.BindHost(aHost);
    if (!s_installed)
    {
        wxEvtHandler::AddFilter(&s_filter);
        s_installed = true;
        if (aLifecycleOwner)
        {
            aLifecycleOwner->Bind(wxEVT_DESTROY, [aLifecycleOwner](wxWindowDestroyEvent& aEvt) {
                if (aEvt.GetWindow() == aLifecycleOwner && s_installed)
                {
                    wxEvtHandler::RemoveFilter(&s_filter);
                    s_installed = false;
                }
                aEvt.Skip();
            });
        }
    }
}

}  // namespace

const std::vector<LixteenQuickPartCategory>& LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartCategories()
{
    static const std::vector<LixteenQuickPartCategory> kCategories = {
        {"basic", "基础器件", "电阻、电容、电感、磁珠、晶振、二极管、LED 与 TVS 保护管"},
        {"mos", "MOS 器件", "N-MOS / P-MOS 场效应管、功率 MOS 与 NPN / PNP 三极管"},
        {"ic", "IC 器件", "LDO 稳压、同步降压 Buck DC-DC、双运放、USB 转串口、EEPROM 与 MCU"},
        {"power", "电源与地", "GND / AGND 地网络与 +3V3 / +5V / +12V / +1V8 / VCC / VBAT 电源端口"},
        {"connector", "接口器件", "USB Type-C、多规格排针、轻触复位按键与测试焊盘"},
    };
    return kCategories;
}

const std::vector<LixteenQuickPartPreset>& LIXTEEN_WORKBENCH_HOST::BuiltinQuickPartPresets()
{
    static const std::vector<LixteenQuickPartPreset> kPresets = {
        // 1. 基础器件 (Basic Passives, Magnetics, Crystals & Diodes)
        {"R", "basic", "R 电阻", "电阻 R · 10k  (0603)", "R", "10k", "R_0603", "快捷放置 10k 贴片电阻 (0603)", false},
        {"R_0402", "basic", "R 0402 电阻", "电阻 R · 4.7k  (0402)", "R", "4.7k", "R_0402", "快捷放置 4.7k 高密度贴片电阻 (0402)", false},
        {"C", "basic", "C 电容", "去耦电容 C · 100nF  (0603)", "C", "100nF", "C_0603", "快捷放置 100nF 贴片电容 (0603)", false},
        {"C_BULK", "basic", "C 储能电容", "储能电容 C · 10uF  (0805)", "C", "10uF", "C_0805", "快捷放置 10uF 滤波储能电容 (0805)", false},
        {"L", "basic", "L 电感", "功率电感 L · 10uH  (0805)", "L", "10uH", "L_0805", "快捷放置 10uH 功率电感 (0805)", false},
        {"FB", "basic", "FB 磁珠", "磁珠 FB · 600R@100M  (0603)", "FB", "600R@100M", "L_0603", "快捷放置 600Ω 电源滤波磁珠 (0603)", false},
        {"CRYSTAL", "basic", "晶振 Crystal", "无源晶振 Y · 8MHz  (SMD-3225)", "Crystal", "8MHz", "Crystal_SMD_3225_2Pin", "快捷放置 8MHz 两脚无源晶振 (SMD-3225)", false},
        {"D", "basic", "D 二极管", "开关二极管 1N4148  (SOD-123)", "D", "1N4148", "D_SOD123", "快捷放置 1N4148 开关二极管 (SOD-123)", false},
        {"LED", "basic", "LED 指示灯", "发光二极管 LED  (0603)", "LED", "LED", "LED_0603", "快捷放置 LED 状态指示灯 (0603)", false},
        {"TVS", "basic", "TVS 保护管", "TVS 静电保护 PESD5V0  (SOD-123)", "D_TVS", "PESD5V0", "D_SOD123", "快捷放置 PESD5V0 单向 TVS 防护管 (SOD-123)", false},

        // 2. MOS 器件与三极管 (MOSFETs & Transistors)
        {"NMOS_SOT23", "mos", "N-MOS AO3400", "N-MOS 场效应管 · AO3400A  (SOT-23-3)", "Q_NMOS_GSD", "AO3400A", "SOT-23-3", "快捷放置 AO3400A N 沟道 MOSFET (1=G, 2=S, 3=D, SOT-23-3)", false},
        {"PMOS_SOT23", "mos", "P-MOS AO3401", "P-MOS 场效应管 · AO3401A  (SOT-23-3)", "Q_PMOS_GSD", "AO3401A", "SOT-23-3", "快捷放置 AO3401A P 沟道防反接/开关 MOSFET (1=G, 2=S, 3=D, SOT-23-3)", false},
        {"NMOS_SOIC8", "mos", "功率 N-MOS AO4406", "功率 N-MOS · AO4406A  (SOIC-8)", "Q_NMOS_SOIC8", "AO4406A", "SOIC-8", "快捷放置 AO4406A 大电流功率 N-MOSFET (SOIC-8)", false},
        {"NPN_SOT23", "mos", "NPN 三极管 3904", "NPN 三极管 · MMBT3904  (SOT-23-3)", "Q_NPN_BEC", "MMBT3904", "SOT-23-3", "快捷放置 MMBT3904 通用 NPN 驱动三极管 (1=B, 2=E, 3=C, SOT-23-3)", false},
        {"PNP_SOT23", "mos", "PNP 三极管 3906", "PNP 三极管 · MMBT3906  (SOT-23-3)", "Q_PNP_BEC", "MMBT3906", "SOT-23-3", "快捷放置 MMBT3906 通用 PNP 三极管 (1=B, 2=E, 3=C, SOT-23-3)", false},

        // 3. IC 器件 (Regulators, Op-Amps, Bridges, Memory & MCU)
        {"IC_LDO_1117", "ic", "LDO AMS1117-3.3", "线性稳压 LDO · AMS1117-3.3  (SOT-223-3)", "AMS1117-3.3", "AMS1117-3.3", "SOT-223-3", "快捷放置 AMS1117-3.3 1A 线性稳压器 (SOT-223-3)", false},
        {"IC_LDO_6211", "ic", "LDO ME6211-3.3", "低压差 LDO · ME6211C33  (SOT-23-5)", "ME6211C33", "ME6211C33", "SOT-23-5", "快捷放置 ME6211C33 低功耗稳压器 (SOT-23-5)", false},
        {"IC_BUCK_DCDC", "ic", "Buck TPS563201", "同步降压 DC-DC · TPS563201  (SOT-23-6)", "TPS563201", "TPS563201", "SOT-23-6", "快捷放置 TPS563201 3A 同步降压转换器 (SOT-23-6)", false},
        {"IC_OPAMP_358", "ic", "双运放 LM358", "通用双运放 · LM358  (SOIC-8)", "LM358", "LM358", "SOIC-8", "快捷放置 LM358 双路运算放大器 (SOIC-8)", false},
        {"IC_USB_CH340N", "ic", "USB转串口 CH340N", "USB 转串口桥接 · CH340N  (SOIC-8)", "CH340N", "CH340N", "SOIC-8", "快捷放置 CH340N 免晶振 USB 转串口芯片 (SOIC-8)", false},
        {"IC_EEPROM_24C02", "ic", "EEPROM AT24C02", "I2C 存储器 · AT24C02  (SOIC-8)", "AT24C02", "AT24C02", "SOIC-8", "快捷放置 AT24C02 2Kbit I2C EEPROM (SOIC-8)", false},
        {"IC_MCU_QFN16", "ic", "通用 MCU QFN-16", "通用微控制器 · MCU 16Pin  (QFN-16)", "MCU_Generic_16", "MCU_QFN16", "QFN-16", "快捷放置通用 16 引脚 MCU 核心框架 (QFN-16)", false},

        // 4. 电源与地 (Power Rails, Grounds & ERC Power Flag)
        {"GND", "power", "GND", "数字地 · GND", "GND", "GND", "", "快捷放置 GND 数字参考地", true},
        {"AGND", "power", "AGND", "模拟地 · AGND", "AGND", "AGND", "", "快捷放置 AGND 模拟参考地", true},
        {"+3V3", "power", "+3V3", "电源端口 · +3V3", "+3V3", "+3V3", "", "快捷放置 +3V3 系统电源符号", true},
        {"+5V", "power", "+5V", "电源端口 · +5V", "+5V", "+5V", "", "快捷放置 +5V 电源符号", true},
        {"+12V", "power", "+12V", "电源端口 · +12V", "+12V", "+12V", "", "快捷放置 +12V 直流电源符号", true},
        {"+1V8", "power", "+1V8", "电源端口 · +1V8", "+1V8", "+1V8", "", "快捷放置 +1V8 内核供电符号", true},
        {"VCC", "power", "VCC", "电源端口 · VCC", "VCC", "VCC", "", "快捷放置 VCC 电源符号", true},
        {"VBAT", "power", "VBAT", "电池电源 · VBAT", "VBAT", "VBAT", "", "快捷放置 VBAT 电池供电端口", true},
        {"PWR_FLAG", "power", "PWR_FLAG", "ERC 供电标志 · PWR_FLAG", "PWR_FLAG", "PWR_FLAG", "", "快捷放置 PWR_FLAG 消除无源电源驱动 ERC 警告", true},

        // 5. 接口器件 (Connectors, Switches & Test Points)
        {"USB_C_PWR", "connector", "USB Type-C", "USB Type-C 供电插座  (USB-C)", "USB_C_Power", "USB_C_Power", "USB_C_Receptacle_PowerOnly", "快捷放置 4 脚 USB Type-C 供电接口", false},
        {"HDR_1X2", "connector", "1x2 排针", "1x2 电源排针  (2.54mm)", "Conn_01x02", "Conn_01x02", "PinHeader_1x02_P2.54mm_Vertical", "快捷放置 1x2 2.54mm 电源排针", false},
        {"HDR_1X4", "connector", "1x4 排针", "1x4 SWD / 串口排针  (2.54mm)", "Conn_01x04", "Conn_01x04", "PinHeader_1x04_P2.54mm_Vertical", "快捷放置 1x4 2.54mm SWD/UART 调试排针", false},
        {"HDR_1X6", "connector", "1x6 排针", "1x6 扩展排针  (2.54mm)", "Conn_01x06", "Conn_01x06", "PinHeader_1x06_P2.54mm_Vertical", "快捷放置 1x6 2.54mm 扩展排针", false},
        {"HDR_1X8", "connector", "1x8 排针", "1x8 扩展排针  (2.54mm)", "Conn_01x08", "Conn_01x08", "PinHeader_1x08_P2.54mm_Vertical", "快捷放置 1x8 2.54mm 扩展排针", false},
        {"SW_PUSH", "connector", "轻触按键", "轻触复位按键 SW  (SMD-2P)", "SW_Push", "SW_Push", "SW_SMD_2Pin_0805", "快捷放置两脚贴片轻触复位按键", false},
        {"TEST_POINT", "connector", "测试点 TP", "单焊盘测试点 TP  (D1.5mm)", "TestPoint", "TP", "TestPoint_Pad_D1.5mm", "快捷放置直径 1.5mm PCB 单焊盘测试点", false},
    };
    return kPresets;
}

bool LIXTEEN_WORKBENCH_HOST::TriggerQuickPlaceSchematicPart(
    const std::string& aPresetId,
    bool aBatchNonInteractive)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开或新建一个工程，再放置基础器件。"),
                     wxString::FromUTF8("Lixteen EDA"),
                     wxOK | wxICON_INFORMATION, m_managerFrame);
        return false;
    }

    const auto& presets = BuiltinQuickPartPresets();
    auto it = std::find_if(presets.begin(), presets.end(),
                           [&](const LixteenQuickPartPreset& p) { return p.id == aPresetId; });
    if (it == presets.end())
    {
        return false;
    }

    if (!openOrEnsurePlayer(FRAME_SCH, true))
    {
        return false;
    }

    std::vector<std::string> reqSyms{it->lib_id};
    std::vector<std::string> reqFps;
    if (!it->footprint.empty())
    {
        reqFps.push_back(it->footprint);
    }
    std::vector<std::string> resolvedIds;
    std::vector<std::string> resolvedFps;
    std::string provErr;
    if (!autoProvisionSymbolsAndFootprints(reqSyms, reqFps, resolvedIds, resolvedFps, provErr) ||
        resolvedIds.empty())
    {
        if (!aBatchNonInteractive)
        {
            LixteenShowMessageBox(wxString::FromUTF8("快捷器件建库失败：" + provErr),
                         wxString::FromUTF8("Lixteen EDA"),
                         wxOK | wxICON_WARNING, m_managerFrame);
        }
        return false;
    }

    nlohmann::json req = {
        {"lib_id", resolvedIds.front()},
        {"value", it->value},
        {"footprint", resolvedFps.empty() ? std::string() : resolvedFps.front()},
        {"is_power", it->is_power},
        {"interactive", !aBatchNonInteractive},
    };
    if (!it->is_power)
    {
        if (const auto* dbPart = GetPartsDatabase().MatchBestPart(it->lib_id, it->value, it->footprint))
        {
            req["lcsc_part"]    = dbPart->lcsc_part;
            req["mpn"]          = dbPart->mpn;
            req["manufacturer"] = dbPart->manufacturer;
            req["package_code"] = dbPart->package_code;
            req["specs"]        = dbPart->specs;
            req["part_id"]      = dbPart->part_id;
        }
    }

    std::string mailPayload = "LIXTEEN_QUICK_PLACE:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                         mailPayload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(mailPayload, nullptr, false);
    const bool ok = reply.is_object() && reply.value("ok", false);
    if (ok && !aBatchNonInteractive)
    {
        if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false))
        {
            if (wxWindow* canvas = schPl->GetToolCanvas())
            {
                canvas->SetFocus();
            }
        }
    }
    return ok;
}

lixteen::library::PartsDatabase& LIXTEEN_WORKBENCH_HOST::GetPartsDatabase()
{
    if (!m_partsDbLoaded)
    {
        std::error_code ec;
        const std::filesystem::path userSettingsDir(PATHS::GetUserSettingsPath().wc_str());
        const std::filesystem::path libRoot = GetUserLibraryRoot();
        std::filesystem::create_directories(libRoot, ec);
        const std::filesystem::path dbPath    = libRoot / "lixteen_parts_db.sqlite";
        const std::filesystem::path legacyDb  = userSettingsDir / "lixteen_parts_db.sqlite";
        if (!std::filesystem::exists(dbPath, ec) && std::filesystem::is_regular_file(legacyDb, ec))
        {
            std::filesystem::copy_file(legacyDb, dbPath, std::filesystem::copy_options::skip_existing, ec);
            ec.clear();
        }
        std::string err;
        (void)m_partsDb.Open(dbPath, &err);
        m_partsDb.ScanGlobalUserLibraries(libRoot);
        m_partsDbLoaded = true;
    }
    return m_partsDb;
}

std::string LIXTEEN_WORKBENCH_HOST::ResolveGlobalSymbolLibPath(const std::string& aSymbolIdOrLibNick) const
{
    std::string libNick = aSymbolIdOrLibNick;
    if (const std::size_t col = libNick.find(':'); col != std::string::npos)
    {
        libNick = libNick.substr(0, col);
    }
    if (libNick.empty()) libNick = "LX_SYM_User";

    std::error_code ec;
    const std::filesystem::path userRoot = GetUserLibraryRoot();
    const std::filesystem::path cands[] = {
        userRoot / "symbols" / (libNick + ".kicad_sym"),
        userRoot / (libNick + ".kicad_sym"),
    };
    for (const auto& p : cands)
    {
        if (std::filesystem::exists(p, ec) && std::filesystem::is_regular_file(p, ec))
            return PathToUtf8(p);
    }

    if (PgmOrNull())
    {
        LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
        if (auto optRow = mgr.GetRow(LIBRARY_TABLE_TYPE::SYMBOL, wxString::FromUTF8(libNick)); optRow && *optRow)
        {
            const wxString fullUri = mgr.GetFullURI(*optRow, true);
            if (!fullUri.IsEmpty())
            {
                const std::filesystem::path p(fullUri.wc_str());
                if (std::filesystem::exists(p, ec)) return PathToUtf8(p);
            }
        }
    }
    return {};
}

void LIXTEEN_WORKBENCH_HOST::RefreshPartsDatabaseWorkspaceScan()
{
    const std::filesystem::path userRoot = GetUserLibraryRoot();
    const std::filesystem::path activeProj =
        (m_managerFrame && m_managerFrame->IsProjectActive())
            ? std::filesystem::path(m_managerFrame->Prj().GetProjectPath().wc_str())
            : std::filesystem::path{};

    auto&      cd  = GetWorkspaceScanCooldownState();
    const auto now = std::chrono::steady_clock::now();
    if (m_partsDbLoaded &&
        cd.host == this &&
        cd.lastScanTime != std::chrono::steady_clock::time_point{} &&
        cd.userLibRoot == userRoot &&
        cd.activeProjDir == activeProj &&
        (now - cd.lastScanTime) < std::chrono::seconds(3))
    {
        return;
    }

    auto& db = GetPartsDatabase();
    db.ScanGlobalUserLibraries(userRoot);
    std::vector<std::pair<std::string, std::filesystem::path>> prettyDirs;

    if (m_managerFrame && m_managerFrame->IsProjectActive())
    {
        const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
        const std::string           agentNick = activeAgentLibNick();
        std::error_code             ec;

        if (!projDir.empty() && std::filesystem::is_directory(projDir, ec))
        {
            for (const auto& entry : std::filesystem::directory_iterator(projDir, ec))
            {
                if (!entry.is_directory(ec))
                {
                    continue;
                }
                const std::string dirName = PathToUtf8(entry.path().filename());
                constexpr std::string_view kSuffix = ".pretty";
                if (dirName.size() <= kSuffix.size() ||
                    dirName.compare(dirName.size() - kSuffix.size(), kSuffix.size(), kSuffix) != 0)
                {
                    continue;
                }
                const std::string nick = dirName.substr(0, dirName.size() - kSuffix.size());
                if (nick == agentNick)
                {
                    continue;
                }
                prettyDirs.emplace_back(nick, entry.path());
            }
        }

        if (PgmOrNull())
        {
            LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
            for (LIBRARY_TABLE_ROW* row : mgr.Rows(LIBRARY_TABLE_TYPE::FOOTPRINT))
            {
                if (!row || row->Disabled() || row->Scope() != LIBRARY_TABLE_SCOPE::PROJECT)
                {
                    continue;
                }
                const std::string libN = SafeUtf8(row->Nickname());
                if (libN == agentNick)
                {
                    continue;
                }
                const wxString fullUri = mgr.ExpandURI(mgr.GetFullURI(row, true), m_managerFrame->Prj());
                if (!fullUri.IsEmpty())
                {
                    const std::filesystem::path dirP(fullUri.wc_str());
                    if (std::filesystem::is_directory(dirP, ec))
                    {
                        const bool dup = std::any_of(prettyDirs.begin(), prettyDirs.end(),
                                                     [&](const auto& pr) { return pr.first == libN; });
                        if (!dup)
                        {
                            prettyDirs.emplace_back(libN, dirP);
                        }
                    }
                }
            }
        }
    }

    if (PgmOrNull())
    {
        std::error_code ec;
        LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
        for (LIBRARY_TABLE_ROW* row :
             mgr.Rows(LIBRARY_TABLE_TYPE::FOOTPRINT, LIBRARY_TABLE_SCOPE::GLOBAL))
        {
            if (!row || row->Disabled())
            {
                continue;
            }
            const std::string desc = SafeUtf8(row->Description());
            if (!desc.starts_with("LixteenTeamLib:"))
            {
                continue;
            }
            const std::string libN    = SafeUtf8(row->Nickname());
            const wxString    fullUri = mgr.GetFullURI(row, true);
            if (!fullUri.IsEmpty())
            {
                const std::filesystem::path dirP(fullUri.wc_str());
                if (std::filesystem::is_directory(dirP, ec))
                {
                    const bool dup = std::any_of(prettyDirs.begin(), prettyDirs.end(),
                                                 [&](const auto& pr) { return pr.first == libN; });
                    if (!dup)
                    {
                        prettyDirs.emplace_back(libN, dirP);
                    }
                }
            }
        }
    }

    db.ScanExternalPrettyDirectories(prettyDirs);
    cd.host          = this;
    cd.userLibRoot   = userRoot;
    cd.activeProjDir = activeProj;
    cd.lastScanTime  = std::chrono::steady_clock::now();
}

std::string LIXTEEN_WORKBENCH_HOST::ProvisionDatabaseFootprintForActiveProject(
    const std::string& aFootprintIdOrFpid)
{
    std::string raw(aFootprintIdOrFpid);
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.front()))) raw.erase(raw.begin());
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back()))) raw.pop_back();
    if (raw.empty())
    {
        return {};
    }

    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return raw;
    }

    const std::string agentNick = activeAgentLibNick();
    const std::size_t colonPos  = raw.rfind(':');
    const std::string libPart   = (colonPos == std::string::npos) ? std::string() : raw.substr(0, colonPos);
    const std::string itemPart  = (colonPos == std::string::npos) ? raw : raw.substr(colonPos + 1);

    // A qualified FPID is an identity, not a search hint. Keep unknown
    // libraries unresolved for the normal missing-footprint diagnostic.
    // In particular a project-local land pattern may share a catalogue name.
    if (colonPos != std::string::npos)
    {
        if (libPart.empty() || libPart.find_first_of(":/\\") != std::string::npos ||
            itemPart.empty() || itemPart.find_first_of("/\\") != std::string::npos)
            return {};

        if (libPart == agentNick)
        {
            const std::filesystem::path project(m_managerFrame->Prj().GetProjectPath().wc_str());
            std::error_code ec;
            if (std::filesystem::is_regular_file(project / (agentNick + ".pretty") /
                                                 (itemPart + ".kicad_mod"), ec))
            {
                std::string nick, err;
                std::filesystem::path symbol, pretty;
                (void)ensureAgentProjectLibsReady({}, {}, nick, symbol, pretty, err);
            }
        }
        return raw;
    }

    const auto* dbFp = GetPartsDatabase().FindFootprint(raw);
    if (!dbFp && !itemPart.empty())
    {
        dbFp = GetPartsDatabase().FindFootprint(itemPart);
    }

    // Prefer GLOBAL standardized libraries (LX_FP_* / LX_FP_User) over per-project *_agent copies!
    if (dbFp && !dbFp->kicad_fpid.empty() && PgmOrNull())
    {
        const std::size_t gCol = dbFp->kicad_fpid.rfind(':');
        if (gCol != std::string::npos)
        {
            const std::string gNick = dbFp->kicad_fpid.substr(0, gCol);
            const std::string gItem = dbFp->kicad_fpid.substr(gCol + 1);
            if (!gNick.empty() && gNick != agentNick)
            {
                LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
                if (!mgr.GetRow(LIBRARY_TABLE_TYPE::FOOTPRINT, wxString::FromUTF8(gNick)).has_value() &&
                    !dbFp->disk_mod_path.empty() && dbFp->disk_mod_path.has_parent_path())
                {
                    std::error_code regEc;
                    if (std::filesystem::exists(dbFp->disk_mod_path, regEc))
                    {
                        RegisterUserLibraryTableEntry(gNick, dbFp->disk_mod_path.parent_path(), false);
                    }
                }
                if (auto optRow = mgr.GetRow(LIBRARY_TABLE_TYPE::FOOTPRINT, wxString::FromUTF8(gNick));
                    optRow && *optRow)
                {
                    const wxString fullUri = mgr.GetFullURI(*optRow, true);
                    std::error_code chkEc;
                    if (!fullUri.IsEmpty() &&
                        std::filesystem::exists(std::filesystem::path(fullUri.wc_str()) / (gItem + ".kicad_mod"), chkEc))
                    {
                        return dbFp->kicad_fpid;
                    }
                }
            }
        }
    }

    const std::string finalItem = !itemPart.empty()
                                      ? itemPart
                                      : (dbFp ? dbFp->footprint_id : raw);

    const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const std::filesystem::path prettyDir = projDir / (agentNick + ".pretty");
    std::error_code             ec;

    if (std::filesystem::exists(prettyDir / (finalItem + ".kicad_mod"), ec))
    {
        std::string           outNick, err;
        std::filesystem::path outSym, outPretty;
        (void)ensureAgentProjectLibsReady({}, {}, outNick, outSym, outPretty, err);
        return (outNick.empty() ? agentNick : outNick) + ":" + finalItem;
    }

    lixteen::agent::SynthFootprintSpec fspec;
    bool                               haveSpec = false;
    if (lixteen::agent::TryInferFootprintSpecFromName(finalItem, fspec))
    {
        haveSpec = true;
    }
    else if (dbFp)
    {
        haveSpec = BuildSynthSpecFromDbFootprint(*dbFp, finalItem, 0, fspec);
    }

    if (haveSpec)
    {
        std::string           outNick, err;
        std::filesystem::path outSym, outPretty;
        if (ensureAgentProjectLibsReady({}, {fspec}, outNick, outSym, outPretty, err))
        {
            return outNick + ":" + finalItem;
        }
    }

    return raw;
}

void LIXTEEN_WORKBENCH_HOST::OpenPartsDatabaseDialog(const std::string& aInitialTab)
{
    DetachPartsLibraryWindow(aInitialTab.empty() ? "parts" : aInitialTab);
}

lixteen::wb::LIXTEEN_PROP_LIB_DOCK_HOST* LIXTEEN_WORKBENCH_HOST::EnsurePropLibDockHost(KIWAY_PLAYER* aPlayer)
{
    if (!aPlayer) return nullptr;
    const FRAME_T ft = aPlayer->GetFrameType();
    if (ft != FRAME_SCH && ft != FRAME_PCB_EDITOR) return nullptr;

    if (const auto it = m_propLibDockHosts.find(aPlayer); it != m_propLibDockHosts.end() && it->second)
    {
        return it->second;
    }

    wxAuiManager&  aui      = aPlayer->GetAuiManager();
    wxAuiPaneInfo& propPane = aui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
    if (!propPane.IsOk() || !propPane.window) return nullptr;

    if (auto* existing = dynamic_cast<lixteen::wb::LIXTEEN_PROP_LIB_DOCK_HOST*>(propPane.window))
    {
        m_propLibDockHosts[aPlayer] = existing;
        return existing;
    }

    wxWindow* origPropWin = propPane.window;
    auto* host = new lixteen::wb::LIXTEEN_PROP_LIB_DOCK_HOST(aPlayer, this, aPlayer, origPropWin);
    propPane.window = host;
    propPane.Caption(wxString::FromUTF8("属性 · 元件库"))
        .Movable(true)
        .Floatable(true)
        .LeftDockable(true)
        .RightDockable(true)
        .BottomDockable(true)
        .TopDockable(false)
        .CloseButton(true)
        .MinSize(aPlayer->FromDIP(wxSize(236, 120)));
    if (propPane.best_size.x < aPlayer->FromDIP(280))
    {
        propPane.BestSize(aPlayer->FromDIP(wxSize(304, 480)));
    }
    host->SetOnTabChanged([aPlayer, host](lixteen::wb::PropLibDockTab aTab) {
        if (!aPlayer) return;
        wxAuiManager&  mgr  = aPlayer->GetAuiManager();
        wxAuiPaneInfo& pane = mgr.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
        if (pane.IsOk())
        {
            const wxString wantCap =
                (host && host->IsLibraryDetached())
                    ? wxString::FromUTF8("属性")
                    : wxString::FromUTF8(aTab == lixteen::wb::PropLibDockTab::Library
                                             ? "元件库 · 属性"
                                             : "属性 · 元件库");
            if (pane.caption != wantCap)
            {
                pane.Caption(wantCap);
                aPlayer->Refresh(false);
            }
        }
    });
    if (m_partsStudioDlg && m_partsStudioDlg->IsShown())
    {
        host->SetLibraryDetached(true);
        propPane.Caption(wxString::FromUTF8("属性"));
    }
    m_propLibDockHosts[aPlayer] = host;
    return host;
}

void LIXTEEN_WORKBENCH_HOST::NotifyPartsLibraryWindowHidden()
{
    if (m_appClosing)
    {
        return;
    }
    for (auto& [plKey, dockHost] : m_propLibDockHosts)
    {
        if (!dockHost) continue;
        dockHost->SetLibraryDetached(false);
        if (plKey)
        {
            wxAuiManager&  mgr  = plKey->GetAuiManager();
            wxAuiPaneInfo& pane = mgr.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
            if (pane.IsOk())
            {
                pane.Caption(wxString::FromUTF8(
                    dockHost->ActiveTab() == lixteen::wb::PropLibDockTab::Library
                        ? "元件库 · 属性"
                        : "属性 · 元件库"));
                mgr.Update();
            }
        }
    }
    SyncToolbarChromeState();
}

void LIXTEEN_WORKBENCH_HOST::DockPartsLibraryToSidebar(const std::string& aCategory,
                                                       const std::string& aQuery)
{
    if (m_partsStudioDlg && m_partsStudioDlg->IsShown())
    {
        m_partsStudioDlg->Hide();
    }

    // Restore bottom [属性 | 元件库] switch on every open editor dock host
    for (auto& [plKey, dockHost] : m_propLibDockHosts)
    {
        if (!dockHost) continue;
        dockHost->SetLibraryDetached(false);
        if (plKey)
        {
            wxAuiManager&  mgr  = plKey->GetAuiManager();
            wxAuiPaneInfo& pane = mgr.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
            if (pane.IsOk())
            {
                pane.Caption(wxString::FromUTF8("属性 · 元件库"));
                mgr.Update();
            }
        }
    }

    KIWAY_PLAYER* pl = ActivePlayer();
    if ((!pl || (pl->GetFrameType() != FRAME_SCH && pl->GetFrameType() != FRAME_PCB_EDITOR)) &&
        m_managerFrame && m_managerFrame->IsProjectActive())
    {
        if (SwitchToOrOpenPlayer(FRAME_SCH))
        {
            pl = ActivePlayer();
        }
    }
    if (!pl)
    {
        DetachPartsLibraryWindow("parts", aCategory, aQuery);
        return;
    }

    auto* host = EnsurePropLibDockHost(pl);
    if (!host)
    {
        DetachPartsLibraryWindow("parts", aCategory, aQuery);
        return;
    }

    host->SetLibraryDetached(false);
    if (!aCategory.empty() || !aQuery.empty())
    {
        host->SetLibraryFilter(aCategory, aQuery);
    }
    else
    {
        host->RefreshLibrary();
    }
    host->SetActiveTab(lixteen::wb::PropLibDockTab::Library, false);

    const std::string propKey =
        (pl->GetFrameType() == FRAME_PCB_EDITOR) ? "pcb:Properties" : "sch:Properties";

    // Return to last remembered dock side (default: Right!)
    if (m_lastLibraryDockWasLeft)
    {
        MovePaneToLeftSingleTab(propKey, true);
    }
    else
    {
        if (m_leftHostedExtras.count(propKey) > 0)
        {
            MovePaneToRightStacked(propKey, false);
        }
        wxAuiManager&  aui      = pl->GetAuiManager();
        wxAuiPaneInfo& propPane = aui.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
        if (propPane.IsOk())
        {
            propPane.Caption(wxString::FromUTF8("元件库 · 属性"));
            if (propPane.best_size.x < pl->FromDIP(296))
            {
                propPane.BestSize(pl->FromDIP(wxSize(308, 520)));
            }
            aui.Update();
        }
        SetWorkbenchPaneShown(propKey, true);
    }
    SyncToolbarChromeState();
}

void LIXTEEN_WORKBENCH_HOST::DetachPartsLibraryWindow(const std::string& aInitialTab,
                                                      const std::string& aCategory,
                                                      const std::string& aQuery)
{
    EnsureImportAndPlaceDialogFilterInstalled(this, m_managerFrame);
    RefreshPartsDatabaseWorkspaceScan();

    // Remember last dock side (default Right = false) while keeping Properties sidebar intact in place
    if (KIWAY_PLAYER* pl = ActivePlayer())
    {
        const FRAME_T ft = pl->GetFrameType();
        if (ft == FRAME_SCH || ft == FRAME_PCB_EDITOR)
        {
            const std::string propKey = (ft == FRAME_PCB_EDITOR) ? "pcb:Properties" : "sch:Properties";
            m_lastLibraryDockWasLeft  = (m_leftHostedExtras.count(propKey) > 0);
        }
    }

    // Mutually exclude embedded Library tab from every sidebar while keeping Properties untouched
    for (auto& [plKey, dockHost] : m_propLibDockHosts)
    {
        if (!dockHost) continue;
        dockHost->SetLibraryDetached(true);
        if (plKey)
        {
            wxAuiManager&  mgr  = plKey->GetAuiManager();
            wxAuiPaneInfo& pane = mgr.GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
            if (pane.IsOk())
            {
                pane.Caption(wxString::FromUTF8("属性"));
                mgr.Update();
            }
        }
    }

    if (!m_partsStudioDlg)
    {
        m_partsStudioDlg = new lixteen::wb::LIXTEEN_PARTS_DB_DIALOG(
            m_managerFrame, this, lixteen::wb::LIXTEEN_PARTS_DB_DIALOG::Mode::Studio, aInitialTab);
        m_partsStudioDlg->Bind(wxEVT_DESTROY, [this](wxWindowDestroyEvent& aEvt) {
            if (aEvt.GetWindow() == m_partsStudioDlg)
            {
                m_partsStudioDlg = nullptr;
                if (!m_appClosing)
                {
                    NotifyPartsLibraryWindowHidden();
                }
            }
            aEvt.Skip();
        });
        // Center independent top-level Studio window over main workbench display
        if (m_managerFrame)
        {
            const wxRect parentRc = m_managerFrame->GetScreenRect();
            const wxSize dlgSz    = m_partsStudioDlg->GetSize();
            int          dIdx     = wxDisplay::GetFromWindow(m_managerFrame);
            if (dIdx == wxNOT_FOUND) dIdx = 0;
            const wxRect work = wxDisplay(static_cast<unsigned>(dIdx)).GetClientArea();
            int          x    = parentRc.x + (parentRc.width - dlgSz.x) / 2;
            int          y    = parentRc.y + (parentRc.height - dlgSz.y) / 2;
            x = std::clamp(x, work.GetLeft() + 12, std::max(work.GetLeft() + 12, work.GetRight() - dlgSz.x - 12));
            y = std::clamp(y, work.GetTop() + 12, std::max(work.GetTop() + 12, work.GetBottom() - dlgSz.y - 12));
            m_partsStudioDlg->SetPosition(wxPoint(x, y));
        }
        else
        {
            m_partsStudioDlg->CentreOnScreen();
        }
    }
    else
    {
        if (m_partsStudioDlg->IsIconized())
        {
            m_partsStudioDlg->Iconize(false);
        }
        m_partsStudioDlg->ApplyWorkbenchTheme(m_uiPrefs.dark_ui);
        if (aInitialTab == "params")
        {
            // Only Engineering BOM tab needs a live schematic row resync on warm re-show!
            m_partsStudioDlg->RefreshDatabaseViews();
            m_partsStudioDlg->SelectMainTab(2);
        }
        else if (aInitialTab == "parts")
        {
            m_partsStudioDlg->SelectMainTab(1);
        }
        else if (aInitialTab == "symbols")
        {
            m_partsStudioDlg->SelectGlobalLibSubMode(0);
            m_partsStudioDlg->SelectMainTab(0);
        }
        else if (aInitialTab == "footprints")
        {
            m_partsStudioDlg->SelectGlobalLibSubMode(1);
            m_partsStudioDlg->SelectMainTab(0);
        }
        else
        {
            m_partsStudioDlg->SelectMainTab(1);
        }
    }

    if (!aCategory.empty() || !aQuery.empty())
    {
        m_partsStudioDlg->SelectMainTab(1);
        m_partsStudioDlg->SetPartFilter(aCategory, false, aQuery);
    }

    // Modeless non-blocking show so user can keep operating Schematic & continuously placing parts!
    m_partsStudioDlg->Show(true);
    m_partsStudioDlg->Raise();
    SyncToolbarChromeState();
}

void LIXTEEN_WORKBENCH_HOST::RefreshAllPartsLibraryViews()
{
    EnsureImportAndPlaceDialogFilterInstalled(this, m_managerFrame);
    for (auto& [plKey, dockHost] : m_propLibDockHosts)
    {
        (void)plKey;
        if (dockHost) dockHost->RefreshLibrary();
    }
    if (m_partsStudioDlg)
    {
        m_partsStudioDlg->RefreshDatabaseViews();
    }

    auto& pend = GetPendingBrowserPlaceState();
    if (pend.waitingForImport && pend.host == this)
    {
        if (!pend.dlg)
        {
            pend.waitingForImport = false;
        }
        else if (pend.dlg->GetImportedCount() > pend.baselineCount &&
                 !pend.dlg->GetLastImportedPartId().empty())
        {
            const std::string partId = pend.dlg->GetLastImportedPartId();
            auto              dlgRef = pend.dlg;
            pend.waitingForImport    = false;
            dlgRef->Close();
            if (wxTheApp)
            {
                LIXTEEN_WORKBENCH_HOST* host = this;
                wxTheApp->CallAfter([host, partId]() {
                    TriggerImportAndPlaceOnActiveCanvas(host, partId, {});
                });
            }
        }
    }
}

std::filesystem::path LIXTEEN_WORKBENCH_HOST::GetUserLibraryRoot() const
{
    const std::filesystem::path userRoot(PATHS::GetUserSettingsPath().wc_str());
    return lixteen::library::ResolveActiveLibraryRoot(userRoot);
}

bool LIXTEEN_WORKBENCH_HOST::SetUserLibraryRoot(const std::filesystem::path& aNewRoot,
                                                bool                         aMigrateExisting,
                                                std::string*                 aOutErr)
{
    const std::filesystem::path userSettingsDir(PATHS::GetUserSettingsPath().wc_str());
    if (!lixteen::library::SaveActiveLibraryRootConfig(userSettingsDir, aNewRoot, aMigrateExisting, aOutErr))
    {
        return false;
    }

    // Ensure all standard LX_* libraries exist in the new root (non-destructive)
    (void)lixteen::library::ExportBuiltinStockLibraries(aNewRoot, nullptr, false);

    // Update process & KiCad environment variables live so no restart is needed
    const wxString symDirWx((aNewRoot / "symbols").wstring());
    const wxString fpDirWx((aNewRoot / "footprints").wstring());
    const wxString m3dDirWx((aNewRoot / "3dmodels").wstring());
    wxSetEnv(wxS("KICAD10_SYMBOL_DIR"), symDirWx);
    wxSetEnv(wxS("KICAD10_FOOTPRINT_DIR"), fpDirWx);
    wxSetEnv(wxS("KICAD10_3DMODEL_DIR"), m3dDirWx);

    if (PgmOrNull())
    {
        if (Pgm().GetCommonSettings())
        {
            ENV_VAR_MAP& vars = Pgm().GetLocalEnvVariables();
            vars[wxS("KICAD10_SYMBOL_DIR")]    = ENV_VAR_ITEM(symDirWx, true);
            vars[wxS("KICAD10_FOOTPRINT_DIR")] = ENV_VAR_ITEM(fpDirWx, true);
            vars[wxS("KICAD10_3DMODEL_DIR")]   = ENV_VAR_ITEM(m3dDirWx, true);
        }
        LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
        mgr.AbortAsyncLoads();
        mgr.LoadGlobalTables({LIBRARY_TABLE_TYPE::SYMBOL, LIBRARY_TABLE_TYPE::FOOTPRINT});
    }

    // Reopen SQLite PartsDatabase at the new <LibRoot>/lixteen_parts_db.sqlite
    InvalidateWorkspaceScanCooldown();
    m_partsDbLoaded = false;
    (void)GetPartsDatabase();
    SyncAndBroadcastLibraryMutation({}, true, false);
    SyncAndBroadcastLibraryMutation({}, false, true);
    return true;
}

void LIXTEEN_WORKBENCH_HOST::SyncAndBroadcastLibraryMutation(const std::string& aLibNick,
                                                             bool               aIsSymbolLib,
                                                             bool               aRefreshUi)
{
    InvalidateWorkspaceScanCooldown();
    if (PgmOrNull())
    {
        LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
        const LIBRARY_TABLE_TYPE ttype = aIsSymbolLib ? LIBRARY_TABLE_TYPE::SYMBOL : LIBRARY_TABLE_TYPE::FOOTPRINT;
        mgr.AbortAsyncLoads();
        if (!aLibNick.empty())
        {
            const wxString wxNick = wxString::FromUTF8(aLibNick);
            mgr.ReloadLibraryEntry(ttype, wxNick, LIBRARY_TABLE_SCOPE::BOTH);
            (void)mgr.LoadLibraryEntry(ttype, wxNick);
        }
        else
        {
            mgr.LoadGlobalTables({ttype});
            if (m_managerFrame && m_managerFrame->IsProjectActive())
                mgr.LoadProjectTables({ttype});
        }
    }

    if (m_managerFrame)
    {
        static const FRAME_T kNotifyFrames[] = {
            FRAME_SCH,
            FRAME_PCB_EDITOR,
            FRAME_SCH_SYMBOL_EDITOR,
            FRAME_FOOTPRINT_EDITOR,
        };
        for (FRAME_T ft : kNotifyFrames)
        {
            if (m_managerFrame->Kiway().Player(ft, false))
            {
                std::string payload = aLibNick;
                if (aIsSymbolLib && ft == FRAME_SCH && payload.empty())
                    payload = "*";
                m_managerFrame->Kiway().ExpressMail(ft, MAIL_RELOAD_LIB, payload, m_managerFrame);
            }
        }
    }

    if (aRefreshUi)
    {
        GetPartsDatabase().ScanGlobalUserLibraries(GetUserLibraryRoot(), true);
        RefreshAllPartsLibraryViews();
    }

    {
        lixteen::contracts::LibraryMutatedEvent libEvt;
        libEvt.reason = aIsSymbolLib ? "symbol_library_mutation" : "footprint_library_mutation";
        if (!aLibNick.empty())
        {
            libEvt.affected_lib_names.push_back(aLibNick);
        }
        (void)m_eventBus.Publish(libEvt);
    }
}

void LIXTEEN_WORKBENCH_HOST::RegisterUserLibraryTableEntry(const std::string&           aLibNick,
                                                           const std::filesystem::path& aTargetPath,
                                                           bool                         aIsSymbolLib)
{
    if (aLibNick.empty() || aTargetPath.empty()) return;
    const std::filesystem::path userRoot(PATHS::GetUserSettingsPath().wc_str());
    const std::filesystem::path libRoot = GetUserLibraryRoot();
    const std::filesystem::path tblPath = userRoot / (aIsSymbolLib ? "sym-lib-table" : "fp-lib-table");

    // Prefer portable tokenized ${KICAD10_SYMBOL_DIR}/${KICAD10_FOOTPRINT_DIR} URI when inside <LibRoot>
    std::string uriStr;
    {
        std::error_code ec;
        const std::filesystem::path expectedInRoot =
            aIsSymbolLib ? (libRoot / "symbols" / (aLibNick + ".kicad_sym"))
                         : (libRoot / "footprints" / (aLibNick + ".pretty"));
        const bool matchesCanonical =
            (std::filesystem::weakly_canonical(aTargetPath, ec) == std::filesystem::weakly_canonical(expectedInRoot, ec));
        if (matchesCanonical)
        {
            uriStr = aIsSymbolLib ? ("${KICAD10_SYMBOL_DIR}/" + aLibNick + ".kicad_sym")
                                  : ("${KICAD10_FOOTPRINT_DIR}/" + aLibNick + ".pretty");
        }
        else
        {
            uriStr = PathToUtf8(aTargetPath);
            std::replace(uriStr.begin(), uriStr.end(), '\\', '/');
        }
    }

    bool updatedViaMgr = false;
    if (PgmOrNull())
    {
        LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
        const LIBRARY_TABLE_TYPE ttype = aIsSymbolLib ? LIBRARY_TABLE_TYPE::SYMBOL : LIBRARY_TABLE_TYPE::FOOTPRINT;
        if (auto optTbl = mgr.Table(ttype, LIBRARY_TABLE_SCOPE::GLOBAL); optTbl && *optTbl)
        {
            LIBRARY_TABLE* tbl = *optTbl;
            tbl->SetType(ttype);
            tbl->SetScope(LIBRARY_TABLE_SCOPE::GLOBAL);
            const wxString wxNick = wxString::FromUTF8(aLibNick);
            if (tbl->Path().IsEmpty()) tbl->SetPath(wxString::FromUTF8(PathToUtf8(tblPath)));
            tbl->SetOk();
            LIBRARY_TABLE_ROW* row = tbl->HasRow(wxNick) ? tbl->Row(wxNick).value_or(nullptr) : &tbl->InsertRow();
            if (row)
            {
                row->SetNickname(wxNick);
                row->SetType(wxS("KiCad"));
                row->SetURI(wxString::FromUTF8(uriStr));
                row->SetDisabled(false);
                row->SetScope(LIBRARY_TABLE_SCOPE::GLOBAL);
                row->SetDescription(wxString::FromUTF8("Lixteen Unified Library"));
                row->SetOk();
                (void)tbl->Save();
                updatedViaMgr = true;
            }
        }
    }

    if (!updatedViaMgr)
    {
        const std::string rowStr =
            "  (lib (name \"" + aLibNick + "\")(type \"KiCad\")(uri \"" + uriStr +
            "\")(options \"\")(descr \"Lixteen Unified Library\"))\n";
        std::string raw = ReadWholeTextFile(tblPath);
        const std::string needle = "(name \"" + aLibNick + "\")";
        const std::size_t hit    = raw.find(needle);
        if (hit == std::string::npos)
        {
            const std::string head = aIsSymbolLib ? "(sym_lib_table\n  (version 7)\n" : "(fp_lib_table\n  (version 7)\n";
            if (raw.empty()) raw = head + rowStr + ")\n";
            else
            {
                const size_t pos = raw.rfind(')');
                if (pos != std::string::npos) raw.insert(pos, rowStr);
                else raw = head + rowStr + ")\n";
            }
            WriteWholeTextFile(tblPath, raw);
        }
        else
        {
            // Force-repair stale URI in-place on disk using balanced (lib ...) S-expr span
            std::size_t libOpen = std::string::npos;
            std::size_t scan    = hit;
            while (scan > 0)
            {
                const std::size_t lp = raw.rfind("(lib", scan);
                if (lp == std::string::npos)
                {
                    break;
                }
                const char next = (lp + 4 < raw.size()) ? raw[lp + 4] : '\0';
                if (next == ' ' || next == '\t' || next == '\r' || next == '\n' || next == '(')
                {
                    libOpen = lp;
                    break;
                }
                if (lp == 0)
                {
                    break;
                }
                scan = lp - 1;
            }
            if (libOpen != std::string::npos)
            {
                int         depth    = 0;
                bool        inQuote  = false;
                bool        escaped  = false;
                std::size_t libClose = std::string::npos;
                for (std::size_t k = libOpen; k < raw.size(); ++k)
                {
                    const char c = raw[k];
                    if (inQuote)
                    {
                        if (escaped) escaped = false;
                        else if (c == '\\') escaped = true;
                        else if (c == '"') inQuote = false;
                        continue;
                    }
                    if (c == '"') inQuote = true;
                    else if (c == '(') ++depth;
                    else if (c == ')')
                    {
                        --depth;
                        if (depth == 0)
                        {
                            libClose = k;
                            break;
                        }
                    }
                }
                if (libClose != std::string::npos)
                {
                    std::size_t repStart = libOpen;
                    while (repStart > 0 && (raw[repStart - 1] == ' ' || raw[repStart - 1] == '\t'))
                    {
                        --repStart;
                    }
                    std::size_t repEnd = libClose + 1;
                    if (repEnd < raw.size() && raw[repEnd] == '\r') ++repEnd;
                    if (repEnd < raw.size() && raw[repEnd] == '\n') ++repEnd;
                    raw.replace(repStart, repEnd - repStart, rowStr);
                    WriteWholeTextFile(tblPath, raw);
                }
            }
        }
    }

    SyncAndBroadcastLibraryMutation(aLibNick, aIsSymbolLib, false);
}

std::vector<LIXTEEN_WORKBENCH_HOST::MountedLibraryTableEntry>
LIXTEEN_WORKBENCH_HOST::ListMountedLibraryTableEntries(bool aIsSymbolLib) const
{
    std::vector<MountedLibraryTableEntry> out;
    if (!PgmOrNull()) return out;

    LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
    const LIBRARY_TABLE_TYPE ttype = aIsSymbolLib ? LIBRARY_TABLE_TYPE::SYMBOL : LIBRARY_TABLE_TYPE::FOOTPRINT;

    auto collectScope = [&](LIBRARY_TABLE_SCOPE scope, bool isProj) {
        if (auto optTbl = mgr.Table(ttype, scope); optTbl && *optTbl)
        {
            const LIBRARY_TABLE* tbl = *optTbl;
            for (const auto& row : tbl->Rows())
            {
                const std::string nick = SafeUtf8(row.Nickname());
                if (nick.empty()) continue;
                MountedLibraryTableEntry e;
                e.nickname         = nick;
                e.uri              = SafeUtf8(row.URI());
                e.descr            = SafeUtf8(row.Description());
                e.is_project_scope = isProj;
                e.is_disabled      = row.Disabled();
                out.push_back(std::move(e));
            }
        }
    };

    collectScope(LIBRARY_TABLE_SCOPE::PROJECT, true);
    collectScope(LIBRARY_TABLE_SCOPE::GLOBAL, false);
    return out;
}

bool LIXTEEN_WORKBENCH_HOST::RemoveLibraryTableEntry(const std::string& aNickname,
                                                     bool               aIsSymbolLib,
                                                     bool               aIsProjectScope,
                                                     std::string*       aOutErr)
{
    if (aNickname.empty())
    {
        if (aOutErr) *aOutErr = "库名称不能为空";
        return false;
    }
    if (!PgmOrNull())
    {
        if (aOutErr) *aOutErr = "KiCad 库管理器未初始化";
        return false;
    }

    LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
    const LIBRARY_TABLE_TYPE  ttype = aIsSymbolLib ? LIBRARY_TABLE_TYPE::SYMBOL : LIBRARY_TABLE_TYPE::FOOTPRINT;
    const LIBRARY_TABLE_SCOPE scope = aIsProjectScope ? LIBRARY_TABLE_SCOPE::PROJECT : LIBRARY_TABLE_SCOPE::GLOBAL;

    auto optTbl = mgr.Table(ttype, scope);
    if (!optTbl || !*optTbl)
    {
        if (aOutErr) *aOutErr = "未找到对应的库表";
        return false;
    }

    mgr.AbortAsyncLoads();

    LIBRARY_TABLE* tbl  = *optTbl;
    auto&          rows = tbl->Rows();
    const wxString targetNick = wxString::FromUTF8(aNickname);
    const std::size_t beforeCount = rows.size();
    rows.erase(std::remove_if(rows.begin(), rows.end(),
                              [&](const LIBRARY_TABLE_ROW& r) { return r.Nickname() == targetNick; }),
               rows.end());
    if (rows.size() == beforeCount)
    {
        if (aOutErr) *aOutErr = "库表中未找到该条目: " + aNickname;
        return false;
    }

    auto saveRes = tbl->Save();
    if (!saveRes)
    {
        if (aOutErr) *aOutErr = "保存库表文件失败";
        return false;
    }

    mgr.ReloadTables(scope, {ttype});
    SyncAndBroadcastLibraryMutation({}, aIsSymbolLib, false);
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::SaveAndSyncGlobalFootprintToDisk(
    const lixteen::library::FootprintRecord& aRec,
    std::string*                             aOutErr)
{
    lixteen::library::FootprintRecord rec = aRec;
    if (rec.footprint_id.empty())
    {
        if (aOutErr) *aOutErr = "封装 ID 不能为空";
        return false;
    }
    if (rec.standard_code.empty())
    {
        rec.standard_code = lixteen::library::NormalizeBomBasePackage(rec.footprint_id, true);
        if (rec.standard_code.empty()) rec.standard_code = rec.footprint_id;
    }
    if (rec.source_kind.empty() || rec.source_kind == "builtin") rec.source_kind = "user";

    auto sanitizeLibNick = [](std::string_view raw, const char* fallback) -> std::string
    {
        std::string out;
        for (unsigned char ch : raw)
        {
            if (std::isalnum(ch) || ch == '_' || ch == '-') out.push_back(static_cast<char>(ch));
        }
        return out.empty() ? std::string(fallback) : out;
    };
    auto standardFpLibForFamily = [](std::string_view fam) -> std::string
    {
        if (fam == "chip") return "LX_FP_Chip";
        if (fam == "sot_sod") return "LX_FP_Discrete";
        if (fam == "soic_tssop" || fam == "sop_soic") return "LX_FP_IC_Dual";
        if (fam == "qfn_qfp" || fam == "bga") return "LX_FP_IC_Quad";
        if (fam == "power_ind") return "LX_FP_Power_Ind";
        if (fam == "crystal_sw") return "LX_FP_Crystal_Sw";
        if (fam == "connector") return "LX_FP_Conn";
        return "LX_FP_User";
    };
    auto shapesDirForFpLib = [](std::string_view fpLibNick) -> std::string
    {
        if (fpLibNick.rfind("LX_FP_", 0) == 0)
        {
            return "LX_3D_" + std::string(fpLibNick.substr(6)) + ".3dshapes";
        }
        return "LX_3D_User.3dshapes";
    };

    const auto existingFp = GetPartsDatabase().FindFootprintCopy(rec.footprint_id);

    // Resolve target library nickname in-place (supports all LX_FP_* standard libraries + LX_FP_User!)
    std::string targetLibNick;
    if (const std::size_t c = rec.kicad_fpid.find(':'); c != std::string::npos)
    {
        targetLibNick = sanitizeLibNick(rec.kicad_fpid.substr(0, c), "LX_FP_User");
    }
    else if (existingFp.has_value())
    {
        if (const std::size_t ecCol = existingFp->kicad_fpid.find(':'); ecCol != std::string::npos)
        {
            targetLibNick = sanitizeLibNick(existingFp->kicad_fpid.substr(0, ecCol), "LX_FP_User");
        }
    }
    if (targetLibNick.empty())
    {
        targetLibNick = standardFpLibForFamily(rec.package_family);
    }

    std::string fpStem;
    if (const std::size_t c = rec.kicad_fpid.rfind(':'); c != std::string::npos && c + 1 < rec.kicad_fpid.size())
    {
        fpStem = rec.kicad_fpid.substr(c + 1);
    }
    else
    {
        fpStem = rec.footprint_id;
        if (const std::size_t c2 = fpStem.rfind(':'); c2 != std::string::npos) fpStem = fpStem.substr(c2 + 1);
    }
    const std::string baseStem      = lixteen::library::StripFootprintDensitySuffix(fpStem);
    const std::string shapesDirName = shapesDirForFpLib(targetLibNick);

    const std::filesystem::path userRoot  = GetUserLibraryRoot();
    const std::filesystem::path prettyDir = userRoot / "footprints" / (targetLibNick + ".pretty");
    const std::filesystem::path shapesDir = userRoot / "3dmodels" / shapesDirName;
    const std::filesystem::path modPath   = prettyDir / (fpStem + ".kicad_mod");
    std::error_code             ec;
    std::filesystem::create_directories(prettyDir, ec);
    std::filesystem::create_directories(shapesDir, ec);

    // Lossless metadata edit check: if an existing .kicad_mod is already on disk at modPath and the core
    // geometric dimensions did not change, preserve the exact hand-tuned / LCSC-imported pads & silkscreen!
    const bool modExistsOnDisk = std::filesystem::is_regular_file(modPath, ec);
    const bool geomUnchanged =
        existingFp.has_value() && modExistsOnDisk &&
        existingFp->pin_count == rec.pin_count &&
        std::fabs(existingFp->pitch_mm - rec.pitch_mm) < 0.005 &&
        std::fabs(existingFp->body_w_mm - rec.body_w_mm) < 0.02 &&
        std::fabs(existingFp->body_h_mm - rec.body_h_mm) < 0.02 &&
        existingFp->mount_type == rec.mount_type &&
        existingFp->density_tier == rec.density_tier;

    if (!geomUnchanged)
    {
        lixteen::agent::SynthFootprintSpec fspec;
        if (!BuildSynthSpecFromDbFootprint(rec, fpStem, rec.pin_count, fspec))
        {
            if (!lixteen::agent::TryInferFootprintSpecFromName(fpStem, fspec))
            {
                fspec.name           = fpStem;
                fspec.package_type   = (rec.mount_type == "THT") ? "pin_header_1xN" : "soic";
                fspec.pin_count      = std::max(2, rec.pin_count);
                fspec.pitch_mm       = rec.pitch_mm > 0.05 ? rec.pitch_mm : 1.27;
                fspec.body_width_mm  = rec.body_w_mm > 0.1 ? rec.body_w_mm : 3.9;
                fspec.body_height_mm = rec.body_h_mm > 0.1 ? rec.body_h_mm : 4.9;
            }
        }
        fspec.name         = fpStem;
        fspec.high_density = (rec.density_tier == "HD");

        const std::string uriPrefix = "${KICAD10_3DMODEL_DIR}/" + shapesDirName;
        std::string       writeErr;
        if (!lixteen::agent::WriteFootprintModFileWithModelDir(prettyDir, fspec, shapesDir, uriPrefix, &writeErr))
        {
            if (aOutErr) *aOutErr = writeErr;
            return false;
        }
    }

    // Preserve an existing real 3D model when geometry & height are unchanged; otherwise generate companion STEP.
    const bool heightUnchanged =
        existingFp.has_value() && std::fabs(existingFp->body_z_mm - rec.body_z_mm) < 0.02;
    const bool keepExisting3d =
        geomUnchanged && heightUnchanged && !rec.model_3d_path.empty() &&
        std::filesystem::is_regular_file(rec.model_3d_path, ec);

    if (!keepExisting3d)
    {
        const std::filesystem::path stepPath = shapesDir / (baseStem + ".step");
        lixteen::library::IpcFootprintParams ip;
        if (rec.package_family == "chip" || rec.package_family == "power_ind")
            ip = lixteen::library::MakeDefaultIpcFootprintParams(lixteen::library::IpcPackageArchetype::Chip2Pin);
        else if (rec.package_family == "sot_sod")
            ip = lixteen::library::MakeDefaultIpcFootprintParams(lixteen::library::IpcPackageArchetype::SOT_SOD);
        else if (rec.package_family == "qfn_qfp")
            ip = lixteen::library::MakeDefaultIpcFootprintParams(lixteen::library::IpcPackageArchetype::QFN_DFN);
        else if (rec.package_family == "bga")
            ip = lixteen::library::MakeDefaultIpcFootprintParams(lixteen::library::IpcPackageArchetype::BGA);
        else if (rec.package_family == "connector")
            ip = lixteen::library::MakeDefaultIpcFootprintParams(
                rec.mount_type == "THT" ? lixteen::library::IpcPackageArchetype::ConnectorTht
                                        : lixteen::library::IpcPackageArchetype::ConnectorSmd);
        else
            ip = lixteen::library::MakeDefaultIpcFootprintParams(lixteen::library::IpcPackageArchetype::SOP_SOIC);
        ip.custom_name = baseStem;
        if (rec.pin_count > 0) ip.pin_count = rec.pin_count;
        if (rec.pitch_mm > 0.05) ip.pitch_mm = rec.pitch_mm;
        if (rec.body_w_mm > 0.1) ip.body_w_mm = rec.body_w_mm;
        if (rec.body_h_mm > 0.1) ip.body_h_mm = rec.body_h_mm;
        if (rec.body_z_mm > 0.05) ip.body_z_mm = rec.body_z_mm;
        auto ipRes = lixteen::library::ComputeIpc7351Footprint(ip);
        if (!ipRes.ok)
        {
            ipRes.ok            = true;
            ipRes.resolved_name = baseStem;
            ipRes.body_w_mm     = std::max(0.5, rec.body_w_mm);
            ipRes.body_h_mm     = std::max(0.5, rec.body_h_mm);
            ipRes.body_z_mm     = std::max(0.3, rec.body_z_mm > 0.05 ? rec.body_z_mm : 0.9);
        }
        const std::string stepTxt = lixteen::library::SynthesizeIpc7351StepAp214(ip, ipRes);
        if (!stepTxt.empty())
        {
            WriteWholeTextFile(stepPath, stepTxt);
            rec.model_3d_path = stepPath;
        }
    }

    rec.kicad_fpid        = targetLibNick + ":" + fpStem;
    rec.disk_mod_path     = modPath;
    rec.base_footprint_id = baseStem;
    if (rec.silk_width_mm <= 0.0) rec.silk_width_mm = 0.10;

    RegisterUserLibraryTableEntry(targetLibNick, prettyDir, false);
    if (!GetPartsDatabase().UpsertCustomFootprint(rec, aOutErr))
    {
        return false;
    }
    SyncAndBroadcastLibraryMutation(targetLibNick, false, false);
    RefreshAllPartsLibraryViews();
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::SaveAndSyncGlobalSymbolToDisk(
    const lixteen::library::SymbolRecord& aRec,
    std::string*                          aOutErr)
{
    lixteen::library::SymbolRecord rec = aRec;
    std::string symName = rec.symbol_name;
    if (symName.empty())
    {
        const std::size_t c = rec.symbol_id.rfind(':');
        symName = (c == std::string::npos) ? rec.symbol_id : rec.symbol_id.substr(c + 1);
    }
    if (symName.empty())
    {
        if (aOutErr) *aOutErr = "符号名称不能为空";
        return false;
    }

    auto sanitizeLibNick = [](std::string_view raw, const char* fallback) -> std::string
    {
        std::string out;
        for (unsigned char ch : raw)
        {
            if (std::isalnum(ch) || ch == '_' || ch == '-') out.push_back(static_cast<char>(ch));
        }
        return out.empty() ? std::string(fallback) : out;
    };

    // Resolve target symbol library nickname in-place (supports all LX_SYM_* standard libraries + LX_SYM_User!)
    std::string targetLibNick;
    if (!rec.lib_nick.empty())
    {
        targetLibNick = sanitizeLibNick(rec.lib_nick, "LX_SYM_User");
    }
    else if (const std::size_t c = rec.symbol_id.find(':'); c != std::string::npos)
    {
        targetLibNick = sanitizeLibNick(rec.symbol_id.substr(0, c), "LX_SYM_User");
    }
    else
    {
        targetLibNick = "LX_SYM_User";
    }

    const std::filesystem::path userRoot   = GetUserLibraryRoot();
    const std::filesystem::path symDir     = userRoot / "symbols";
    const std::filesystem::path symLibPath = symDir / (targetLibNick + ".kicad_sym");
    std::error_code             ec;
    std::filesystem::create_directories(symDir, ec);

    const std::string targetFullId = targetLibNick + ":" + symName;
    const auto*       existingSym  = GetPartsDatabase().FindSymbol(targetFullId);

    // Non-destructively update existing .kicad_sym on disk whenever present (in user library or source library),
    // preserving 100% of existing vector graphics & pins 1..M while syncing properties and appending pins (M+1)..N!
    auto escapeSymSexpr = [](std::string_view raw) -> std::string
    {
        std::string out;
        out.reserve(raw.size() + 8);
        for (char ch : raw)
        {
            if (ch == '\\' || ch == '"')
                out.push_back('\\');
            if (ch == '\r')
                continue;
            if (ch == '\n')
            {
                out.push_back(' ');
                continue;
            }
            out.push_back(ch);
        }
        return out;
    };

    auto findTopLevelSymbolSpan = [&](const std::string& fileText,
                                      const std::string& targetName,
                                      std::size_t&       outStart,
                                      std::size_t&       outEnd) -> bool
    {
        const std::string needle = "(symbol \"" + escapeSymSexpr(targetName) + "\"";
        std::size_t       pos    = 0;
        while (pos < fileText.size())
        {
            const std::size_t hit = fileText.find(needle, pos);
            if (hit == std::string::npos)
                return false;
            const std::size_t afterNeedle = hit + needle.size();
            if (afterNeedle < fileText.size() &&
                fileText[afterNeedle] != ' ' && fileText[afterNeedle] != '\t' &&
                fileText[afterNeedle] != '\r' && fileText[afterNeedle] != '\n' &&
                fileText[afterNeedle] != ')')
            {
                pos = afterNeedle;
                continue;
            }

            // Confirm paren depth == 1 prior to `(symbol `
            int  depth = 0;
            bool inStr = false;
            for (std::size_t i = 0; i < hit; ++i)
            {
                const char c = fileText[i];
                if (inStr)
                {
                    if (c == '\\' && i + 1 < hit) ++i;
                    else if (c == '"') inStr = false;
                }
                else
                {
                    if (c == '"') inStr = true;
                    else if (c == '(') ++depth;
                    else if (c == ')') --depth;
                }
            }
            if (depth != 1)
            {
                pos = afterNeedle;
                continue;
            }

            int         bDepth = 0;
            bool        bInStr = false;
            std::size_t endIdx = hit;
            for (; endIdx < fileText.size(); ++endIdx)
            {
                const char c = fileText[endIdx];
                if (bInStr)
                {
                    if (c == '\\' && endIdx + 1 < fileText.size()) ++endIdx;
                    else if (c == '"') bInStr = false;
                }
                else
                {
                    if (c == '"') bInStr = true;
                    else if (c == '(') ++bDepth;
                    else if (c == ')')
                    {
                        --bDepth;
                        if (bDepth == 0)
                        {
                            outStart = hit;
                            outEnd   = endIdx + 1;
                            return true;
                        }
                    }
                }
            }
            return false;
        }
        return false;
    };

    auto writeTextAtomic = [](const std::filesystem::path& dstPath, const std::string& text) -> bool
    {
        if (dstPath.empty() || text.empty())
            return false;
        std::error_code fsEc;
        if (dstPath.has_parent_path())
            std::filesystem::create_directories(dstPath.parent_path(), fsEc);
        std::filesystem::path tmpPath = dstPath;
        tmpPath += L".tmp";
        {
            std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open())
                return false;
            ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
            ofs.flush();
            if (!ofs.good())
            {
                ofs.close();
                std::filesystem::remove(tmpPath, fsEc);
                return false;
            }
        }
        std::filesystem::rename(tmpPath, dstPath, fsEc);
        if (fsEc)
        {
            fsEc.clear();
            if (std::filesystem::copy_file(tmpPath, dstPath,
                                           std::filesystem::copy_options::overwrite_existing, fsEc) && !fsEc)
            {
                std::filesystem::remove(tmpPath, fsEc);
                return true;
            }
            std::filesystem::remove(tmpPath, fsEc);
            return false;
        }
        return true;
    };

    std::string targetLibContent;
    std::size_t symStartInTarget = 0;
    std::size_t symEndInTarget   = 0;
    bool        symInTargetLib   = false;

    if (std::filesystem::is_regular_file(symLibPath, ec))
    {
        std::ifstream ifs(symLibPath, std::ios::binary);
        if (ifs.is_open())
        {
            targetLibContent.assign(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
            symInTargetLib = findTopLevelSymbolSpan(targetLibContent, symName, symStartInTarget, symEndInTarget);
        }
    }

    std::string existingSymBlock;
    if (symInTargetLib)
    {
        existingSymBlock = targetLibContent.substr(symStartInTarget, symEndInTarget - symStartInTarget);
    }
    else if (existingSym && !existingSym->disk_sym_lib_path.empty() &&
             std::filesystem::is_regular_file(existingSym->disk_sym_lib_path, ec))
    {
        std::ifstream srcIfs(existingSym->disk_sym_lib_path, std::ios::binary);
        if (srcIfs.is_open())
        {
            const std::string srcText((std::istreambuf_iterator<char>(srcIfs)), std::istreambuf_iterator<char>());
            std::size_t s0 = 0, s1 = 0;
            if (findTopLevelSymbolSpan(srcText, symName, s0, s1))
                existingSymBlock = srcText.substr(s0, s1 - s0);
        }
    }

    if (!existingSymBlock.empty())
    {
        // 1) Update top-level (property "<Key>" "<Val>" ...) inside existingSymBlock in-place (preserving at/effects/hide)
        auto upsertSymbolProperty = [&](std::string& symBlk, const std::string& key,
                                        const std::string& newVal, bool onlyIfNonEmpty)
        {
            if (onlyIfNonEmpty && newVal.empty())
                return;

            const std::string propNeedle = "(property \"" + escapeSymSexpr(key) + "\"";
            std::size_t       searchPos  = 0;
            while (searchPos < symBlk.size())
            {
                const std::size_t hit = symBlk.find(propNeedle, searchPos);
                if (hit == std::string::npos)
                    break;

                // Ensure property is a direct child of the outer `(symbol ...)` (depth == 1 inside symBlk)
                int  d     = 0;
                bool inStr = false;
                for (std::size_t i = 0; i < hit; ++i)
                {
                    const char c = symBlk[i];
                    if (inStr)
                    {
                        if (c == '\\' && i + 1 < hit) ++i;
                        else if (c == '"') inStr = false;
                    }
                    else
                    {
                        if (c == '"') inStr = true;
                        else if (c == '(') ++d;
                        else if (c == ')') --d;
                    }
                }
                if (d != 1)
                {
                    searchPos = hit + propNeedle.size();
                    continue;
                }

                // Locate the value string literal immediately following `"<Key>"`
                const std::size_t valQuoteStart = symBlk.find('"', hit + propNeedle.size());
                if (valQuoteStart == std::string::npos)
                    return;
                std::size_t valQuoteEnd = valQuoteStart + 1;
                while (valQuoteEnd < symBlk.size())
                {
                    if (symBlk[valQuoteEnd] == '\\' && valQuoteEnd + 1 < symBlk.size())
                    {
                        valQuoteEnd += 2;
                        continue;
                    }
                    if (symBlk[valQuoteEnd] == '"')
                        break;
                    ++valQuoteEnd;
                }
                if (valQuoteEnd < symBlk.size() && symBlk[valQuoteEnd] == '"')
                {
                    symBlk.replace(valQuoteStart + 1, valQuoteEnd - valQuoteStart - 1, escapeSymSexpr(newVal));
                }
                return;
            }

            // Property didn't exist yet -> insert before the first nested `(symbol "` sub-unit or closing `)`
            std::size_t insertAt = symBlk.find("\n\t\t(symbol \"");
            if (insertAt == std::string::npos)
                insertAt = symBlk.rfind(')');
            if (insertAt != std::string::npos)
            {
                const std::string propLine =
                    "\n\t\t(property \"" + escapeSymSexpr(key) + "\" \"" + escapeSymSexpr(newVal) +
                    "\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))";
                symBlk.insert(insertAt, propLine);
            }
        };

        upsertSymbolProperty(existingSymBlock, "Reference", rec.reference_prefix, true);
        upsertSymbolProperty(existingSymBlock, "Value", symName, true);
        upsertSymbolProperty(existingSymBlock, "Footprint", rec.default_footprint_id, false);
        upsertSymbolProperty(existingSymBlock, "Description", rec.description, false);
        upsertSymbolProperty(existingSymBlock, "Datasheet", "", true);
        if (!rec.keywords.empty())
            upsertSymbolProperty(existingSymBlock, "ki_keywords", rec.keywords, true);

        // 2) Count existing `(pin ` definitions (`M`), collect existing pin numbers & geometry bounds
        int                    existingPinCount = 0;
        std::set<std::string>  usedPinNumbers;
        std::set<std::string>  usedPinNames;
        double                 minPinY  = 0.0;
        double                 leftTipX = -7.62;
        double                 pinLenMm = 2.54;
        bool                   sawAnyPin = false;

        for (std::size_t pPos = 0; pPos < existingSymBlock.size();)
        {
            const std::size_t hit = existingSymBlock.find("(pin ", pPos);
            if (hit == std::string::npos)
                break;

            // Ensure `(pin ` is an actual token (not `(pin_names` or `(pin_numbers`)
            int         pDepth = 0;
            bool        pInStr = false;
            std::size_t pEnd   = hit;
            for (; pEnd < existingSymBlock.size(); ++pEnd)
            {
                const char c = existingSymBlock[pEnd];
                if (pInStr)
                {
                    if (c == '\\' && pEnd + 1 < existingSymBlock.size()) ++pEnd;
                    else if (c == '"') pInStr = false;
                }
                else
                {
                    if (c == '"') pInStr = true;
                    else if (c == '(') ++pDepth;
                    else if (c == ')')
                    {
                        --pDepth;
                        if (pDepth == 0)
                        {
                            ++pEnd;
                            break;
                        }
                    }
                }
            }
            if (pEnd <= hit)
                break;

            const std::string pinSub = existingSymBlock.substr(hit, pEnd - hit);
            ++existingPinCount;

            if (const std::size_t atPos = pinSub.find("(at "); atPos != std::string::npos)
            {
                double px = 0.0, py = 0.0;
                int    pa = 0;
                if (std::sscanf(pinSub.c_str() + atPos, "(at %lf %lf %d", &px, &py, &pa) >= 2)
                {
                    if (!sawAnyPin || py < minPinY)
                        minPinY = py;
                    if (pa == 0 && px < -1.27)
                        leftTipX = px;
                    sawAnyPin = true;
                }
            }
            if (const std::size_t lenPos = pinSub.find("(length "); lenPos != std::string::npos)
            {
                double pl = 0.0;
                if (std::sscanf(pinSub.c_str() + lenPos, "(length %lf", &pl) == 1 && pl > 0.5)
                    pinLenMm = pl;
            }
            auto extractSubQuoted = [](const std::string& s, const char* tag) -> std::string
            {
                const std::size_t t = s.find(tag);
                if (t == std::string::npos)
                    return {};
                const std::size_t q1 = s.find('"', t + std::strlen(tag));
                if (q1 == std::string::npos)
                    return {};
                std::string val;
                for (std::size_t i = q1 + 1; i < s.size(); ++i)
                {
                    if (s[i] == '\\' && i + 1 < s.size()) { val.push_back(s[++i]); continue; }
                    if (s[i] == '"') break;
                    val.push_back(s[i]);
                }
                return val;
            };
            const std::string pNum  = extractSubQuoted(pinSub, "(number");
            const std::string pName = extractSubQuoted(pinSub, "(name");
            if (!pNum.empty()) usedPinNumbers.insert(pNum);
            if (!pName.empty()) usedPinNames.insert(pName);

            pPos = pEnd;
        }

        // 3) If pin count increased from M to N (N > M), preserve all 1..M pins untouched and append (M+1)..N!
        if (rec.pin_count > existingPinCount && existingPinCount > 0)
        {
            const int toAdd = std::min(rec.pin_count - existingPinCount, 256);
            const bool singleExposedPad =
                (toAdd == 1 && existingPinCount >= 4 && usedPinNames.count("EP") == 0 &&
                 (rec.default_footprint_id.find("EP") != std::string::npos ||
                  rec.default_footprint_id.find("QFN") != std::string::npos ||
                  rec.default_footprint_id.find("DFN") != std::string::npos ||
                  rec.description.find("EP") != std::string::npos));

            double nextY = sawAnyPin
                           ? (std::floor((minPinY - 2.54) / 2.54 + 1e-6) * 2.54)
                           : -2.54;
            int nextNumCandidate = existingPinCount + 1;

            std::ostringstream pinAppendSs;
            for (int k = 0; k < toAdd; ++k)
            {
                while (usedPinNumbers.count(std::to_string(nextNumCandidate)) > 0)
                    ++nextNumCandidate;
                const std::string numStr = std::to_string(nextNumCandidate++);
                usedPinNumbers.insert(numStr);

                const std::string nameStr = (k == 0 && singleExposedPad) ? "EP" : ("PIN" + numStr);
                const std::string elecStr = (k == 0 && singleExposedPad) ? "power_in" : "passive";
                const double      curY    = nextY - static_cast<double>(k) * 2.54;

                pinAppendSs
                    << "\n\t\t\t(pin " << elecStr << " line (at "
                    << lixteen::agent::FormatCoordMm(leftTipX) << " "
                    << lixteen::agent::FormatCoordMm(curY) << " 0) (length "
                    << lixteen::agent::FormatCoordMm(pinLenMm) << ")\n"
                    << "\t\t\t\t(name \"" << escapeSymSexpr(nameStr)
                    << "\" (effects (font (size 1.05 1.05))))\n"
                    << "\t\t\t\t(number \"" << escapeSymSexpr(numStr)
                    << "\" (effects (font (size 0.86 0.86))))\n"
                    << "\t\t\t)";
            }

            // Locate the closing `)` of the last pin sub-symbol `(symbol "<symName>_<U>_1" ...)`
            std::size_t insertPinPos = std::string::npos;
            for (std::size_t subPos = 0; subPos < existingSymBlock.size();)
            {
                const std::size_t hit = existingSymBlock.find("(symbol \"", subPos + 1);
                if (hit == std::string::npos)
                    break;
                // Must be depth == 1 child sub-symbol
                int  d     = 0;
                bool inStr = false;
                for (std::size_t i = 0; i < hit; ++i)
                {
                    const char c = existingSymBlock[i];
                    if (inStr)
                    {
                        if (c == '\\' && i + 1 < hit) ++i;
                        else if (c == '"') inStr = false;
                    }
                    else
                    {
                        if (c == '"') inStr = true;
                        else if (c == '(') ++d;
                        else if (c == ')') --d;
                    }
                }
                if (d != 1)
                {
                    subPos = hit + 9;
                    continue;
                }
                int         sd     = 0;
                bool        sInStr = false;
                std::size_t sEnd   = hit;
                for (; sEnd < existingSymBlock.size(); ++sEnd)
                {
                    const char c = existingSymBlock[sEnd];
                    if (sInStr)
                    {
                        if (c == '\\' && sEnd + 1 < existingSymBlock.size()) ++sEnd;
                        else if (c == '"') sInStr = false;
                    }
                    else
                    {
                        if (c == '"') sInStr = true;
                        else if (c == '(') ++sd;
                        else if (c == ')')
                        {
                            --sd;
                            if (sd == 0)
                                break;
                        }
                    }
                }
                if (sEnd < existingSymBlock.size())
                {
                    const std::string subHdr = existingSymBlock.substr(hit, std::min<std::size_t>(96, sEnd - hit));
                    if (subHdr.find("_0_1\"") == std::string::npos && subHdr.find("_0_0\"") == std::string::npos)
                        insertPinPos = sEnd;
                }
                subPos = (sEnd < existingSymBlock.size()) ? (sEnd + 1) : existingSymBlock.size();
            }

            if (insertPinPos != std::string::npos)
            {
                existingSymBlock.insert(insertPinPos, pinAppendSs.str() + "\n\t\t");
            }
            else if (const std::size_t outerClose = existingSymBlock.rfind(')'); outerClose != std::string::npos)
            {
                const std::string unitBlk =
                    "\n\t\t(symbol \"" + escapeSymSexpr(symName) + "_1_1\"" +
                    pinAppendSs.str() + "\n\t\t)\n\t";
                existingSymBlock.insert(outerClose, unitBlk);
            }
        }
        else if (existingPinCount > 0)
        {
            // Never shrink/wipe existing pins on disk; keep SQLite pin_count consistent with preserved pins
            rec.pin_count = existingPinCount;
        }

        std::string updatedLibText;
        if (symInTargetLib)
        {
            updatedLibText = targetLibContent;
            updatedLibText.replace(symStartInTarget, symEndInTarget - symStartInTarget, existingSymBlock);
        }
        else if (!targetLibContent.empty() && targetLibContent.find("(kicad_symbol_lib") != std::string::npos)
        {
            updatedLibText = targetLibContent;
            const std::size_t lastParen = updatedLibText.rfind(')');
            if (lastParen != std::string::npos)
                updatedLibText.insert(lastParen, "\t" + existingSymBlock + "\n");
            else
                updatedLibText += "\n" + existingSymBlock + "\n)\n";
        }
        else
        {
            updatedLibText =
                "(kicad_symbol_lib\n"
                "\t(version 20231120)\n"
                "\t(generator \"lixteen_eda\")\n"
                "\t(generator_version \"2.0\")\n\t" +
                existingSymBlock + "\n)\n";
        }

        if (!writeTextAtomic(symLibPath, updatedLibText))
        {
            if (aOutErr) *aOutErr = "无法原子写入符号库文件: " + symLibPath.string();
            return false;
        }
    }
    else
    {
        lixteen::agent::SynthSymbolSpec sp;
        if (!lixteen::agent::TryBuildBuiltinSymbolSpec(symName, sp))
        {
            sp.name             = symName;
            sp.archetype        = rec.archetype.empty() ? "ic" : rec.archetype;
            sp.reference_prefix = rec.reference_prefix.empty() ? "U" : rec.reference_prefix;
            sp.default_value    = symName;
            const int nPins     = std::clamp(rec.pin_count > 0 ? rec.pin_count : 4, 1, 64);
            const int half      = (nPins + 1) / 2;
            for (int i = 1; i <= nPins; ++i)
            {
                sp.pins.push_back({std::to_string(i), "PIN" + std::to_string(i), "passive",
                                   (i <= half) ? "left" : "right", 1});
            }
        }
        sp.name = symName;
        if (!rec.reference_prefix.empty()) sp.reference_prefix = rec.reference_prefix;
        if (!rec.default_footprint_id.empty()) sp.default_footprint = rec.default_footprint_id;
        if (!rec.description.empty()) sp.description = rec.description;

        std::string writeErr;
        if (!lixteen::agent::UpsertSymbolsIntoKiCadSymLib(symLibPath, {sp}, &writeErr))
        {
            if (aOutErr) *aOutErr = writeErr;
            return false;
        }
        if (rec.pin_count <= 0) rec.pin_count = static_cast<int>(sp.pins.size());
    }

    rec.lib_nick          = targetLibNick;
    rec.symbol_name       = symName;
    rec.symbol_id         = targetFullId;
    rec.source_kind       = "user";
    rec.disk_sym_lib_path = symLibPath;

    RegisterUserLibraryTableEntry(targetLibNick, symLibPath, true);
    if (!GetPartsDatabase().UpsertGlobalSymbol(rec, aOutErr))
    {
        return false;
    }
    SyncAndBroadcastLibraryMutation(targetLibNick, true, false);
    RefreshAllPartsLibraryViews();
    return true;
}

void LIXTEEN_WORKBENCH_HOST::OpenNativeSymbolEditor()
{
    if (!m_managerFrame) return;
    if (!SwitchToOrOpenPlayer(FRAME_SCH_SYMBOL_EDITOR))
    {
        if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(FRAME_SCH_SYMBOL_EDITOR, true))
        {
            pl->Show(true);
            pl->Raise();
        }
    }
}

void LIXTEEN_WORKBENCH_HOST::OpenNativeFootprintEditor()
{
    if (!m_managerFrame) return;
    if (!SwitchToOrOpenPlayer(FRAME_FOOTPRINT_EDITOR))
    {
        if (KIWAY_PLAYER* pl = m_managerFrame->Kiway().Player(FRAME_FOOTPRINT_EDITOR, true))
        {
            pl->Show(true);
            pl->Raise();
        }
    }
}

bool LIXTEEN_WORKBENCH_HOST::OpenSymbolInNativeEditor(const std::string& aSymbolId)
{
    if (!m_managerFrame) return false;
    if (aSymbolId.empty())
    {
        OpenNativeSymbolEditor();
        return true;
    }

    std::string fullSymId = aSymbolId;
    if (const auto* sRec = GetPartsDatabase().FindSymbol(aSymbolId))
    {
        if (!sRec->symbol_id.empty()) fullSymId = sRec->symbol_id;
    }
    const std::size_t col = fullSymId.find(':');
    const std::string libNick = (col != std::string::npos) ? fullSymId.substr(0, col) : std::string("LX_SYM_User");
    const std::string symName = (col != std::string::npos) ? fullSymId.substr(col + 1) : fullSymId;
    const std::string resolvedId = libNick + ":" + symName;

    // Guarantee the symbol library exists in <LibRoot> & global sym-lib-table before opening!
    const std::filesystem::path symLibPath = GetUserLibraryRoot() / "symbols" / (libNick + ".kicad_sym");
    std::error_code ec;
    if (std::filesystem::exists(symLibPath, ec))
    {
        RegisterUserLibraryTableEntry(libNick, symLibPath, true);
    }

    OpenNativeSymbolEditor();
    std::string payload = "LIXTEEN_OPEN_SYMBOL:" + resolvedId;
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH_SYMBOL_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    return reply.is_object() && reply.value("ok", false);
}

bool LIXTEEN_WORKBENCH_HOST::OpenFootprintInNativeEditor(const std::string& aFootprintIdOrFpid)
{
    if (!m_managerFrame) return false;
    if (aFootprintIdOrFpid.empty())
    {
        OpenNativeFootprintEditor();
        return true;
    }

    std::string fullFpid = aFootprintIdOrFpid;
    if (const auto* fRec = GetPartsDatabase().FindFootprint(aFootprintIdOrFpid))
    {
        if (!fRec->kicad_fpid.empty()) fullFpid = fRec->kicad_fpid;
    }
    const std::size_t col = fullFpid.find(':');
    const std::string libNick = (col != std::string::npos) ? fullFpid.substr(0, col) : std::string("LX_FP_User");
    const std::string fpName  = (col != std::string::npos) ? fullFpid.substr(col + 1) : fullFpid;
    const std::string resolvedFpid = libNick + ":" + fpName;

    const std::filesystem::path prettyDir = GetUserLibraryRoot() / "footprints" / (libNick + ".pretty");
    std::error_code ec;
    if (std::filesystem::is_directory(prettyDir, ec))
    {
        RegisterUserLibraryTableEntry(libNick, prettyDir, false);
    }

    OpenNativeFootprintEditor();
    std::string payload = "LIXTEEN_OPEN_FOOTPRINT:" + resolvedFpid;
    m_managerFrame->Kiway().ExpressMail(FRAME_FOOTPRINT_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    return reply.is_object() && reply.value("ok", false);
}

bool LIXTEEN_WORKBENCH_HOST::PlaceGlobalSymbolInSchematic(const std::string& aSymbolId,
                                                          const std::string& aDefaultFp,
                                                          const std::string& aValue)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开或新建工程，再放置原理图符号。"),
                     wxString::FromUTF8("Lixteen EDA"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return false;
    }

    std::string fullSymId = aSymbolId;
    std::string defFp     = aDefaultFp;
    std::string val       = aValue;
    int         units     = 1;
    if (const auto* sRec = GetPartsDatabase().FindSymbol(aSymbolId))
    {
        if (!sRec->symbol_id.empty()) fullSymId = sRec->symbol_id;
        if (defFp.empty()) defFp = sRec->default_footprint_id;
        if (val.empty()) val = sRec->symbol_name;
        units = std::max(1, sRec->unit_count);
    }
    if (fullSymId.empty()) return false;

    const std::size_t col = fullSymId.find(':');
    const std::string libNick = (col != std::string::npos) ? fullSymId.substr(0, col) : std::string("LX_SYM_User");
    const std::filesystem::path symLibPath = GetUserLibraryRoot() / "symbols" / (libNick + ".kicad_sym");
    std::error_code ec;
    if (std::filesystem::exists(symLibPath, ec))
    {
        RegisterUserLibraryTableEntry(libNick, symLibPath, true);
    }

    if (!openOrEnsurePlayer(FRAME_SCH, true)) return false;

    std::string resolvedFp = defFp.empty() ? std::string() : ProvisionDatabaseFootprintForActiveProject(defFp);
    const nlohmann::json req = {
        {"lib_id", fullSymId},
        {"value", val.empty() ? fullSymId : val},
        {"footprint", resolvedFp},
        {"is_power", false},
        {"interactive", true},
        {"unit", 1},
        {"place_all_units", units > 1},
        {"batch_place_all_units", false},
    };
    std::string mailPayload = "LIXTEEN_QUICK_PLACE:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, mailPayload, m_managerFrame);
    const nlohmann::json reply = nlohmann::json::parse(mailPayload, nullptr, false);
    const bool ok = reply.is_object() && reply.value("ok", false);
    if (ok)
    {
        if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false))
        {
            if (wxWindow* canvas = schPl->GetToolCanvas()) canvas->SetFocus();
        }
    }
    return ok;
}

bool LIXTEEN_WORKBENCH_HOST::PlaceGlobalFootprintInPcb(const std::string& aFootprintIdOrFpid,
                                                       const std::string& aValue,
                                                       const std::string& aPartId,
                                                       const std::string& aLcsc,
                                                       const std::string& aMpn,
                                                       const std::string& aManufacturer)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开或新建工程，再放置 PCB 封装。"),
                     wxString::FromUTF8("Lixteen EDA"), wxOK | wxICON_INFORMATION, m_managerFrame);
        return false;
    }

    std::string fullFpid = aFootprintIdOrFpid;
    if (const auto* fRec = GetPartsDatabase().FindFootprint(aFootprintIdOrFpid))
    {
        if (!fRec->kicad_fpid.empty()) fullFpid = fRec->kicad_fpid;
    }
    if (fullFpid.empty()) return false;
    if (fullFpid.find(':') == std::string::npos)
    {
        fullFpid = ProvisionDatabaseFootprintForActiveProject(fullFpid);
    }

    const std::size_t col = fullFpid.find(':');
    const std::string libNick = (col != std::string::npos) ? fullFpid.substr(0, col) : std::string("LX_FP_User");
    const std::filesystem::path prettyDir = GetUserLibraryRoot() / "footprints" / (libNick + ".pretty");
    std::error_code ec;
    if (std::filesystem::is_directory(prettyDir, ec))
    {
        RegisterUserLibraryTableEntry(libNick, prettyDir, false);
    }

    if (!openOrEnsurePlayer(FRAME_PCB_EDITOR, true)) return false;

    const nlohmann::json req = {
        {"fpid", fullFpid},
        {"value", aValue},
        {"part_id", aPartId},
        {"lcsc_part", aLcsc},
        {"mpn", aMpn},
        {"manufacturer", aManufacturer},
    };
    std::string mailPayload = "LIXTEEN_QUICK_PLACE_FOOTPRINT:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, mailPayload, m_managerFrame);
    const nlohmann::json reply = nlohmann::json::parse(mailPayload, nullptr, false);
    const bool ok = reply.is_object() && reply.value("ok", false);
    if (ok)
    {
        if (KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
        {
            if (wxWindow* canvas = pcbPl->GetToolCanvas()) canvas->SetFocus();
        }
    }
    return ok;
}

LIXTEEN_WORKBENCH_HOST::ActiveSelectionFootprintInfo
LIXTEEN_WORKBENCH_HOST::QueryActiveSelectionFootprint(KIWAY_PLAYER* aPlayer)
{
    ActiveSelectionFootprintInfo info;
    if (!m_managerFrame || !aPlayer) return info;
    const FRAME_T ft = aPlayer->GetFrameType();
    if (ft != FRAME_SCH && ft != FRAME_PCB_EDITOR) return info;

    std::string payload = "LIXTEEN_GET_SELECTED_FOOTPRINT";
    m_managerFrame->Kiway().ExpressMail(ft, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false)) return info;
    info.has_selection = reply.value("has_selection", false);
    info.ref           = reply.value("ref", std::string());
    info.value         = reply.value("value", std::string());
    info.footprint     = reply.value("footprint", std::string());
    info.part_id       = reply.value("part_id", std::string());
    info.lib_id        = reply.value("lib_id", std::string());
    info.unit          = reply.value("unit", 1);
    info.unit_count    = reply.value("unit_count", 1);
    return info;
}

bool LIXTEEN_WORKBENCH_HOST::QueryActiveInspectorStateJson(KIWAY_PLAYER* aPlayer, nlohmann::json& aOutState)
{
    aOutState = nlohmann::json::object();
    if (!m_managerFrame || !aPlayer) return false;
    const FRAME_T ft = aPlayer->GetFrameType();
    if (ft != FRAME_SCH && ft != FRAME_PCB_EDITOR) return false;

    std::string payload = "LIXTEEN_GET_INSPECTOR_STATE";
    m_managerFrame->Kiway().ExpressMail(ft, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false)) return false;
    aOutState = reply;
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::QuerySchematicSymbolPreviewByRefJson(const std::string& aRef,
                                                                 nlohmann::json&    aOutPreview)
{
    aOutPreview = nlohmann::json::object();
    if (!m_managerFrame || aRef.empty() || !m_managerFrame->IsProjectActive())
        return false;

    // Never cold-launch the entire Schematic Editor from a passive PCB inspector click!
    // Only query live Eeschema when FRAME_SCH is already open; otherwise let the inspector
    // cleanly fall back to PCB pad nets / cached PartsDB symbol preview.
    if (!LoadedPlayer(FRAME_SCH))
        return false;

    nlohmann::json req = {{"ref", aRef}};
    std::string    payload = "LIXTEEN_GET_SYMBOL_PREVIEW_BY_REF:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false))
        return false;
    aOutPreview = reply;
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::QueryEditorToolbarStateJson(FRAME_T aFrameType, nlohmann::json& aOutState)
{
    aOutState = nlohmann::json::object();
    if (!m_managerFrame || (aFrameType != FRAME_SCH && aFrameType != FRAME_PCB_EDITOR))
    {
        return false;
    }
    if (!LoadedPlayer(aFrameType))
    {
        return false;
    }
    std::string payload = "LIXTEEN_GET_TOOLBAR_STATE";
    m_managerFrame->Kiway().ExpressMail(aFrameType, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false))
    {
        return false;
    }
    aOutState = reply;
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::ApplyActiveInspectorPropJson(KIWAY_PLAYER*         aPlayer,
                                                          const nlohmann::json& aPatch,
                                                          std::string*          aOutErr)
{
    if (aOutErr) aOutErr->clear();
    if (!m_managerFrame || !aPlayer || !aPatch.is_object()) return false;
    const FRAME_T ft = aPlayer->GetFrameType();
    if (ft != FRAME_SCH && ft != FRAME_PCB_EDITOR) return false;

    std::string payload = "LIXTEEN_SET_INSPECTOR_PROP:" + aPatch.dump();
    m_managerFrame->Kiway().ExpressMail(ft, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (!reply.is_object() || !reply.value("ok", false))
    {
        if (aOutErr) *aOutErr = reply.is_object() ? reply.value("error", std::string("修改属性失败")) : "编辑器无响应";
        return false;
    }

    // Bi-directional DNP / NC synchronization between PCB and Schematic (+ live 3D viewer)
    if (reply.contains("sync_dnp_ref") && reply["sync_dnp_ref"].is_string())
    {
        const std::string syncRef = reply.value("sync_dnp_ref", std::string());
        const bool        syncDnp = reply.value("sync_dnp_val", false);
        if (!syncRef.empty())
        {
            if (ft == FRAME_PCB_EDITOR && m_managerFrame->IsProjectActive())
            {
                const int  prevTab   = m_notebook ? m_notebook->GetSelection() : wxNOT_FOUND;
                const bool wasClosed = (LoadedPlayer(FRAME_SCH) == nullptr);
                bool       schReady  = false;
                {
                    const ScopedSuppressRecordOpenSheet suppressRec(m_suppressRecordOpenSheetDepth, wasClosed);
                    schReady = openOrEnsurePlayer(FRAME_SCH, false);
                }
                if (schReady)
                {
                    nlohmann::json syncReq = {
                        {"ref", syncRef},
                        {"dnp", syncDnp},
                        {"orig_value", reply.value("sync_dnp_orig", std::string())},
                    };
                    std::string sp = "LIXTEEN_SYNC_COMPONENT_DNP:" + syncReq.dump();
                    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, sp, m_managerFrame);
                }
                if (m_notebook && prevTab != wxNOT_FOUND &&
                    prevTab < static_cast<int>(m_notebook->GetPageCount()) &&
                    m_notebook->GetSelection() != prevTab)
                {
                    m_notebook->ChangeSelection(static_cast<size_t>(prevTab));
                    OnNotebookPageChanged();
                }
            }
            else if (ft == FRAME_SCH && LoadedPlayer(FRAME_PCB_EDITOR))
            {
                nlohmann::json syncReq = {
                    {"ref", syncRef},
                    {"dnp", syncDnp},
                    {"value", reply.value("sync_dnp_value", std::string())},
                };
                std::string sp = "LIXTEEN_SYNC_PCB_DNP_FROM_SCH:" + syncReq.dump();
                m_managerFrame->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, sp, m_managerFrame);
            }
        }
    }
    return true;
}

void LIXTEEN_WORKBENCH_HOST::OpenLcscImportDialog(const std::string& aInitialQuery)
{
    EnsureImportAndPlaceDialogFilterInstalled(this, m_managerFrame);
    RefreshPartsDatabaseWorkspaceScan();
    lixteen::wb::LIXTEEN_LCSC_IMPORT_DIALOG dlg(m_managerFrame, this, aInitialQuery);
    if (dlg.ShowModal() == wxID_OK)
    {
        RefreshAllPartsLibraryViews();
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Info, "LIXTEEN-LCSC-IMPORT",
            "立创器件与 3D 封装导入完成",
            "已写入统一数据库：" + dlg.GetImportedPartId() + " (" + dlg.GetImportedFootprintFpid() + ")");
    }
}

void LIXTEEN_WORKBENCH_HOST::OpenProjectLibraryIngestDialog(const std::filesystem::path& aProjectDir)
{
    RefreshPartsDatabaseWorkspaceScan();
    lixteen::wb::LIXTEEN_PROJECT_LIB_INGEST_DIALOG dlg(m_managerFrame, this, aProjectDir);
    if (dlg.ShowModal() == wxID_OK)
    {
        RefreshAllPartsLibraryViews();
        const auto& s = dlg.GetCommitSummary();
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Info, "LIXTEEN-LIB-INGEST",
            "工程封装与符号选择性入库完成",
            "新增封装 " + std::to_string(s.footprints_added) + " / 替换 " +
                std::to_string(s.footprints_replaced) + "，新增符号物料 " +
                std::to_string(s.symbols_added) + " / 替换 " + std::to_string(s.symbols_replaced));
    }
}

void LIXTEEN_WORKBENCH_HOST::OpenDatasheetAiDialog(const std::string& aInitialSource)
{
    EnsureImportAndPlaceDialogFilterInstalled(this, m_managerFrame);
    RefreshPartsDatabaseWorkspaceScan();
    lixteen::wb::LIXTEEN_DATASHEET_AI_DIALOG dlg(m_managerFrame, this, aInitialSource);
    if (dlg.ShowModal() == wxID_OK)
    {
        RefreshAllPartsLibraryViews();
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Info, "LIXTEEN-AI-DATASHEET",
            "AI 规格书识别建库与 3D 生成完成",
            "已入库器件：" + dlg.GetSavedPartId() + " (" + dlg.GetSavedFootprintFpid() + ")");
    }
}

int LIXTEEN_WORKBENCH_HOST::ForceRematchActiveSchematicByValueAndFootprint(bool         aSelectedOnly,
                                                                           std::string* aOutSummary)
{
    nlohmann::json schArr;
    if (!ListActiveSchematicComponentsJson(schArr) || !schArr.is_array())
    {
        if (aOutSummary) *aOutSummary = "请先打开原理图文档";
        return 0;
    }

    const auto&    db           = GetPartsDatabase();
    nlohmann::json updates      = nlohmann::json::array();
    int            conflictFix  = 0;

    for (const auto& item : schArr)
    {
        if (!item.is_object() ||
            lixteen::pcb::ShouldExcludeFromBomOrPos(
                item.value("dnp", false), item.value("exclude_from_bom", false), item.value("value", std::string())))
            continue;
        if (aSelectedOnly && !item.value("is_selected", false)) continue;

        const std::string ref   = item.value("ref", std::string());
        const std::string libId = item.value("lib_id", std::string());
        const std::string value = item.value("value", std::string());
        const std::string fp    = item.value("footprint", std::string());
        const std::string lcsc  = item.value("lcsc_part", std::string());
        const std::string mpn   = item.value("mpn", std::string());
        const std::string specs = item.value("specs", std::string());
        const std::string pid   = item.value("part_id", std::string());

        const auto rm = db.MatchByValueAndFootprint(
            ref.empty() ? libId : ref, value, fp, lcsc, mpn, pid, specs);
        if (!rm.best_match) continue;
        const auto* part = rm.best_match;

        nlohmann::json upd = {
            {"uuid", item.value("uuid", std::string())},
            {"ref", ref},
            {"lcsc_part", part->lcsc_part},
            {"mpn", part->mpn},
            {"manufacturer", part->manufacturer},
            {"package_code", part->package_code},
            {"specs", part->specs},
            {"part_id", part->part_id},
        };
        if (fp.empty() && !part->footprint_id.empty())
        {
            const std::string prov = ProvisionDatabaseFootprintForActiveProject(part->footprint_id);
            upd["footprint"]       = prov.empty() ? part->footprint_id : prov;
        }
        if (rm.has_stale_conflict) ++conflictFix;
        updates.push_back(std::move(upd));
    }

    if (updates.empty())
    {
        if (aOutSummary) *aOutSummary = "未匹配到可同步的原理图器件";
        return 0;
    }

    int updated = 0;
    (void)BatchUpdateActiveSchematicComponentsJson(
        updates, "按 Value+封装 一键重匹配标准库信息", &updated);
    const std::string summary =
        "已按 Value+封装 同步 " + std::to_string(updated) + " 个原理图器件" +
        (conflictFix > 0 ? ("（修复 " + std::to_string(conflictFix) + " 处复制旧料号冲突）") : "");
    if (aOutSummary) *aOutSummary = summary;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info, "LIXTEEN-REMATCH",
        "原理图库信息一键重匹配完成", summary);
    return updated;
}

int LIXTEEN_WORKBENCH_HOST::ToggleSelectedSchematicFootprintDensity(std::string* aOutSummary)
{
    nlohmann::json schArr;
    if (!ListActiveSchematicComponentsJson(schArr) || !schArr.is_array())
    {
        if (aOutSummary) *aOutSummary = "请先打开原理图文档";
        return 0;
    }

    nlohmann::json updates = nlohmann::json::array();
    for (const auto& item : schArr)
    {
        if (!item.is_object() || !item.value("is_selected", false)) continue;
        const std::string fp = item.value("footprint", std::string());
        if (fp.empty()) continue;
        const std::string curTier = lixteen::library::ExtractFootprintDensityTier(fp);
        const std::string newTier = (curTier == "HD") ? "N" : "HD";
        const std::string toggled = lixteen::library::ApplyFootprintDensitySuffix(fp, newTier);
        const std::string prov    = ProvisionDatabaseFootprintForActiveProject(toggled);
        updates.push_back({
            {"uuid", item.value("uuid", std::string())},
            {"ref", item.value("ref", std::string())},
            {"footprint", prov.empty() ? toggled : prov},
        });
    }
    if (updates.empty())
    {
        if (aOutSummary) *aOutSummary = "请先在原理图中选中带封装的器件";
        return 0;
    }
    int updated = 0;
    (void)BatchUpdateActiveSchematicComponentsJson(updates, "切换标准/高密 (_HD) 封装", &updated);
    const std::string summary = "已切换 " + std::to_string(updated) + " 个选中器件的封装密度（BOM 将自动合并同规格标准件与高密件）";
    if (aOutSummary) *aOutSummary = summary;
    return updated;
}

bool LIXTEEN_WORKBENCH_HOST::OpenIpcFootprintWizardDialog(wxWindow*    aParent,
                                                           std::string* aOutFpid,
                                                           std::string* aOutModPath)
{
    RefreshPartsDatabaseWorkspaceScan();
    lixteen::wb::LIXTEEN_FOOTPRINT_WIZARD_DIALOG dlg(aParent ? aParent : static_cast<wxWindow*>(m_managerFrame), this);
    if (dlg.ShowModal() == wxID_OK && !dlg.GetCreatedFootprintId().empty())
    {
        if (aOutFpid) *aOutFpid = dlg.GetCreatedFootprintId();
        if (aOutModPath) *aOutModPath = PathToUtf8(dlg.GetCreatedModPath());
        return true;
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::OpenSymbolTableWizardDialog(wxWindow*    aParent,
                                                          std::string* aOutSymId,
                                                          std::string* aOutSymLibPath)
{
    RefreshPartsDatabaseWorkspaceScan();
    lixteen::wb::LIXTEEN_SYMBOL_WIZARD_DIALOG dlg(aParent ? aParent : static_cast<wxWindow*>(m_managerFrame), this);
    if (dlg.ShowModal() == wxID_OK && !dlg.GetCreatedSymbolLibId().empty())
    {
        if (aOutSymId) *aOutSymId = dlg.GetCreatedSymbolLibId();
        if (aOutSymLibPath) *aOutSymLibPath = PathToUtf8(dlg.GetCreatedSymLibPath());
        return true;
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::ShowQuickPartSwapModal(wxWindow*                    aParent,
                                                    LixteenQuickPartSwapPayload& aInOutPayload)
{
    RefreshPartsDatabaseWorkspaceScan();
    wxWindow* parent = aParent ? aParent : static_cast<wxWindow*>(m_managerFrame);
    lixteen::wb::LIXTEEN_QUICK_PART_SWAP_DIALOG dlg(parent, this, aInOutPayload);
    if (dlg.ShowModal() == wxID_OK)
    {
        aInOutPayload = dlg.GetPayload();
        aInOutPayload.open_full_properties = dlg.ShouldOpenFullProperties();
        if (!aInOutPayload.open_full_properties && !aInOutPayload.footprint.empty())
        {
            const std::string provisioned =
                ProvisionDatabaseFootprintForActiveProject(aInOutPayload.footprint);
            if (!provisioned.empty())
            {
                aInOutPayload.footprint = provisioned;
            }
        }
        return true;
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::RevealAndFocusInspectorForFrame(wxWindow* aFrame, bool aFocusValueInput)
{
    if (!m_managerFrame) return false;

    KIWAY_PLAYER* pl = dynamic_cast<KIWAY_PLAYER*>(aFrame);
    if (!pl) pl = ActivePlayer();
    if (!pl) pl = m_managerFrame->Kiway().Player(FRAME_SCH, false);
    if (!pl) return false;

    auto* host = EnsurePropLibDockHost(pl);
    if (!host) return false;

    const std::string propKey =
        (pl->GetFrameType() == FRAME_PCB_EDITOR) ? "pcb:Properties" : "sch:Properties";
    bool auiDirty = false;
    if (!IsWorkbenchPaneShown(propKey))
    {
        if (m_leftHostedExtras.count(propKey) == 0)
        {
            wxAuiPaneInfo& propPane = pl->GetAuiManager().GetPane(EDA_DRAW_FRAME::PropertiesPaneName());
            if (propPane.IsOk())
            {
                propPane.Caption(wxString::FromUTF8("属性 · 元件库"));
            }
        }
        SetWorkbenchPaneShown(propKey, true);
        auiDirty = true;
    }
    if (host->ActiveTab() != lixteen::wb::PropLibDockTab::Properties)
    {
        host->SetActiveTab(lixteen::wb::PropLibDockTab::Properties, false);
        auiDirty = true;
    }
    if (auiDirty)
    {
        m_playerCustomLayoutChecked.insert(pl);
        syncEmbeddedPlayerChrome(pl);
        SyncToolbarChromeState();
    }

    return host->RevealAndFocusInspectorValue(aFocusValueInput);
}

bool LIXTEEN_WORKBENCH_HOST::LocateSchematicComponentByUuidOrRef(const std::string& aUuidOrRef)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive() || aUuidOrRef.empty()) return false;
    const bool wasSchOpen = (LoadedPlayer(FRAME_SCH) != nullptr);
    {
        const ScopedSuppressRecordOpenSheet suppressRec(m_suppressRecordOpenSheetDepth, !wasSchOpen);
        if (!wasSchOpen && !openOrEnsurePlayer(FRAME_SCH, true))
        {
            return false;
        }
        (void)SwitchToOrOpenPlayer(FRAME_SCH);
    }
    std::string payload = "LIXTEEN_LOCATE_SCH_COMPONENT:" + aUuidOrRef;
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK, payload, m_managerFrame);
    if (!wasSchOpen)
    {
        recordActiveSchematicSheetIfOpen();
    }
    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    return reply.is_object() && reply.value("ok", false);
}

void LIXTEEN_WORKBENCH_HOST::OpenProjectPartAuditDialog(bool aOnlyInconsistentDefault)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return;
    }
    RefreshPartsDatabaseWorkspaceScan();
    lixteen::wb::LIXTEEN_PROJECT_PART_AUDIT_DIALOG dlg(m_managerFrame, this, aOnlyInconsistentDefault);
    dlg.ShowModal();
    if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false))
    {
        if (auto* dock = EnsurePropLibDockHost(schPl))
        {
            dock->ForceRefreshSelectedFootprintPreview();
        }
    }
}

bool LIXTEEN_WORKBENCH_HOST::ShowPinStubWizardModal(wxWindow*                 aParent,
                                                    LixteenPinStubWizardSpec& aInOutSpec)
{
    wxWindow* parent = aParent ? aParent : static_cast<wxWindow*>(m_managerFrame);
    lixteen::wb::LIXTEEN_PIN_STUB_DIALOG dlg(parent, this, aInOutSpec);
    if (dlg.ShowModal() == wxID_OK)
    {
        aInOutSpec = dlg.GetSpec();
        return true;
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::ShowDxfOutlineDialogModal(wxWindow*                    aParent,
                                                       LixteenDxfOutlineDialogSpec& aInOutSpec)
{
    wxWindow* parent = aParent ? aParent : static_cast<wxWindow*>(m_managerFrame);
    lixteen::wb::LIXTEEN_DXF_OUTLINE_DIALOG dlg(parent, this, aInOutSpec);
    if (dlg.ShowModal() == wxID_OK)
    {
        aInOutSpec = dlg.GetSpec();
        return true;
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::OpenInteractiveEcoSyncDialog(bool aEnsurePcbVisible)
{
    (void)aEnsurePcbVisible;
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(
            wxString::FromUTF8("请先打开或新建一个工程，再执行原理图 → PCB 同步与变更审查。"),
            wxString::FromUTF8("同步与变更审查 (ECO)"),
            wxOK | wxICON_INFORMATION,
            m_managerFrame);
        return false;
    }

    const bool ok = ActivePlayer()
                        ? RunActiveEditorAction("common.Control.updatePcbFromSchematic")
                        : RunEditorAction(FRAME_SCH, "common.Control.updatePcbFromSchematic", true);
    SyncAllPlayerTitles();
    return ok;
}

bool LIXTEEN_WORKBENCH_HOST::RunSilentOneClickEcoSync(bool aFallbackModalOnError)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return false;
    }

    const auto res = executeAgentToolOnMainThread(
        "pcb_sync_from_schematic",
        R"({"delete_unused_footprints":false,"update_footprint_links":true})");

    if (res.ok)
    {
        if (LoadedPlayer(FRAME_PCB_EDITOR))
        {
            std::string impPayload = "LIXTEEN_AUTO_CALC_IMPEDANCE";
            m_managerFrame->Kiway().ExpressMail(
                FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, impPayload, m_managerFrame);
        }
        SyncAllPlayerTitles();
        AppendSystemConsoleMessage(
            lixteen::workbench::DiagnosticSeverity::Info,
            "eco_silent_sync",
            "一键静默同步 PCB 完成",
            res.summary_text.empty()
                ? "已无弹窗同步原理图器件与网络至 PCB，并自动重算叠层目标阻抗线宽。"
                : res.summary_text);
        if (KIWAY_PLAYER* pcbPl = m_managerFrame->Kiway().Player(FRAME_PCB_EDITOR, false))
        {
            pcbPl->Refresh();
        }
        return true;
    }

    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Warning,
        "eco_silent_sync_fallback",
        "静默同步遇到需审核变更",
        res.summary_text.empty() ? "存在缺失封装或冲突，正在切换至高级 ECO 预览弹窗。" : res.summary_text);

    if (aFallbackModalOnError)
    {
        return ActivePlayer() ? RunActiveEditorAction("common.Control.updatePcbFromSchematic")
                              : RunEditorAction(FRAME_SCH, "common.Control.updatePcbFromSchematic", true);
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::GenerateAndRegisterIpc7351Footprint(
    const lixteen::library::IpcFootprintParams& aParams,
    bool                                        aWriteToProjectLib,
    std::string&                                aOutFpid,
    std::string&                                aOutFpName,
    std::filesystem::path&                      aOutModPath,
    std::filesystem::path&                      aOutStepPath,
    std::string*                                aOutErr)
{
    const bool hasProj = (m_managerFrame && m_managerFrame->IsProjectActive());
    const bool useProj = aWriteToProjectLib && hasProj;

    std::string           nick;
    std::filesystem::path prettyDir;
    std::filesystem::path modelDir;
    std::string           modelUriPrefix;
    std::filesystem::path tableDir;
    std::string           uriStr;
    LIBRARY_TABLE_SCOPE   scope = LIBRARY_TABLE_SCOPE::GLOBAL;

    if (useProj)
    {
        const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
        nick      = activeAgentLibNick();
        prettyDir = projDir / (nick + ".pretty");
        tableDir  = projDir;
        uriStr    = "${KIPRJMOD}/" + nick + ".pretty";
        scope     = LIBRARY_TABLE_SCOPE::PROJECT;
    }
    else
    {
        const std::filesystem::path libRoot = GetUserLibraryRoot();
        nick           = "LX_FP_User";
        prettyDir      = libRoot / "footprints" / "LX_FP_User.pretty";
        modelDir       = libRoot / "3dmodels" / "LX_3D_User.3dshapes";
        modelUriPrefix = "${KICAD10_3DMODEL_DIR}/LX_3D_User.3dshapes";
        tableDir       = std::filesystem::path(PATHS::GetUserSettingsPath().wc_str());
        uriStr         = "${KICAD10_FOOTPRINT_DIR}/LX_FP_User.pretty";
        scope          = LIBRARY_TABLE_SCOPE::GLOBAL;
    }

    const auto written =
        lixteen::library::WriteIpc7351FootprintAnd3d(aParams, prettyDir, nick, modelDir, modelUriPrefix);
    if (!written.ok)
    {
        if (aOutErr) *aOutErr = written.error;
        return false;
    }

    // Register in global or project fp-lib-table & hot-reload LIBRARY_MANAGER
    if (scope == LIBRARY_TABLE_SCOPE::GLOBAL)
    {
        RegisterUserLibraryTableEntry(nick, prettyDir, false);
    }
    else
    {
        const std::filesystem::path tblPath = tableDir / "fp-lib-table";
        const std::string rowStr =
            "  (lib (name \"" + nick + "\")(type \"KiCad\")(uri \"" + uriStr +
            "\")(options \"\")(descr \"Lixteen IPC-7351 Library\"))\n";
        std::string raw = ReadWholeTextFile(tblPath);
        if (raw.find("\"" + nick + "\"") == std::string::npos)
        {
            if (raw.empty()) raw = "(fp_lib_table\n  (version 7)\n" + rowStr + ")\n";
            else
            {
                const size_t pos = raw.rfind(')');
                if (pos != std::string::npos) raw.insert(pos, rowStr);
                else raw = "(fp_lib_table\n  (version 7)\n" + rowStr + ")\n";
            }
            WriteWholeTextFile(tblPath, raw);
        }
        if (PgmOrNull())
        {
            LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
            const wxString wxNick = wxString::FromUTF8(nick);
            const wxString wxUri  = wxString::FromUTF8(uriStr);
            if (auto optTbl = mgr.Table(LIBRARY_TABLE_TYPE::FOOTPRINT, scope); optTbl && *optTbl)
            {
                LIBRARY_TABLE* tbl = *optTbl;
                tbl->SetType(LIBRARY_TABLE_TYPE::FOOTPRINT);
                tbl->SetScope(scope);
                if (tbl->Path().IsEmpty()) tbl->SetPath(wxString::FromUTF8(PathToUtf8(tblPath)));
                tbl->SetOk();
                LIBRARY_TABLE_ROW* row = tbl->HasRow(wxNick) ? tbl->Row(wxNick).value_or(nullptr) : &tbl->InsertRow();
                if (row)
                {
                    row->SetNickname(wxNick);
                    row->SetURI(wxUri);
                    row->SetType(wxS("KiCad"));
                    row->SetDisabled(false);
                    row->SetScope(scope);
                    row->SetDescription(wxS("Lixteen IPC-7351 Library"));
                    row->SetOk();
                    (void)tbl->Save();
                }
            }
            mgr.AbortAsyncLoads();
            mgr.ReloadLibraryEntry(LIBRARY_TABLE_TYPE::FOOTPRINT, wxNick, scope);
            (void)mgr.LoadLibraryEntry(LIBRARY_TABLE_TYPE::FOOTPRINT, wxNick);
        }
    }

    // Only persist into global SQLite PartsDatabase when writing to GLOBAL library!
    // Project-local footprints ("当前工程局部库") must NEVER pollute global SQLite with ghost rows.
    if (!useProj)
    {
        lixteen::library::FootprintRecord fpRec;
        fpRec.footprint_id      = written.footprint_name;
        fpRec.standard_code     = written.footprint_name;
        fpRec.display_name      = written.footprint_name;
        fpRec.package_family    = written.computed.package_family;
        fpRec.mount_type        = written.computed.mount_type;
        fpRec.pin_count         = written.computed.signal_pad_count;
        fpRec.pitch_mm          = aParams.pitch_mm;
        fpRec.body_w_mm         = written.computed.body_w_mm;
        fpRec.body_h_mm         = written.computed.body_h_mm;
        fpRec.body_z_mm         = written.computed.body_z_mm;
        fpRec.ipc_density       = written.computed.ipc_density_code;
        fpRec.density_tier      = lixteen::library::ExtractFootprintDensityTier(written.footprint_name);
        fpRec.base_footprint_id = lixteen::library::StripFootprintDensitySuffix(written.footprint_name);
        fpRec.silk_width_mm     = 0.10;
        fpRec.keywords          = written.footprint_name + " IPC-7351 " + fpRec.package_family + " 3D STEP";
        fpRec.description       = aParams.description.empty()
                                      ? ("IPC-7351 " + fpRec.ipc_density + " 封装")
                                      : aParams.description;
        fpRec.kicad_fpid        = written.kicad_fpid;
        fpRec.source_kind       = "user";
        fpRec.disk_mod_path     = written.mod_path;
        fpRec.model_3d_path     = written.step_path;
        (void)GetPartsDatabase().UpsertCustomFootprint(fpRec, nullptr);
    }
    SyncAndBroadcastLibraryMutation(nick, false, false);
    InvalidateWorkspaceScanCooldown();
    RefreshAllPartsLibraryViews();

    aOutFpid     = written.kicad_fpid;
    aOutFpName   = written.footprint_name;
    aOutModPath  = written.mod_path;
    aOutStepPath = written.step_path;

    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        "M91_IPC7351",
        "IPC-7351 封装与 3D 模型生成完成",
        aOutFpid + " (" + PathToUtf8(aOutStepPath.filename()) + ")",
        lixteen::workbench::FocusTarget{});
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::GenerateAndRegisterTabularSymbol(
    const lixteen::library::SymbolTableSpec& aSpec,
    bool                                     aWriteToProjectLib,
    std::string&                             aOutSymLibId,
    std::string&                             aOutPartId,
    std::filesystem::path&                   aOutSymLibPath,
    std::string*                             aOutErr)
{
    const bool hasProj = (m_managerFrame && m_managerFrame->IsProjectActive());
    const bool useProj = aWriteToProjectLib && hasProj;

    std::string           nick;
    std::filesystem::path symLibPath;
    std::filesystem::path tableDir;
    std::string           uriStr;
    LIBRARY_TABLE_SCOPE   scope = LIBRARY_TABLE_SCOPE::GLOBAL;

    if (useProj)
    {
        const std::filesystem::path projDir(m_managerFrame->Prj().GetProjectPath().wc_str());
        nick       = activeAgentLibNick();
        symLibPath = projDir / (nick + ".kicad_sym");
        tableDir   = projDir;
        uriStr     = "${KIPRJMOD}/" + nick + ".kicad_sym";
        scope      = LIBRARY_TABLE_SCOPE::PROJECT;
    }
    else
    {
        const std::filesystem::path libRoot = GetUserLibraryRoot();
        const std::filesystem::path symDir  = libRoot / "symbols";
        std::error_code ec;
        std::filesystem::create_directories(symDir, ec);
        nick       = "LX_SYM_User";
        symLibPath = symDir / "LX_SYM_User.kicad_sym";
        tableDir   = std::filesystem::path(PATHS::GetUserSettingsPath().wc_str());
        uriStr     = "${KICAD10_SYMBOL_DIR}/LX_SYM_User.kicad_sym";
        scope      = LIBRARY_TABLE_SCOPE::GLOBAL;
    }

    std::string resolvedSymName;
    if (!lixteen::library::WriteTabularSymbolToKiCadLib(symLibPath, aSpec, &resolvedSymName, aOutErr))
    {
        return false;
    }

    // Register in sym-lib-table & hot-reload LIBRARY_MANAGER
    if (scope == LIBRARY_TABLE_SCOPE::GLOBAL)
    {
        RegisterUserLibraryTableEntry(nick, symLibPath, true);
    }
    else
    {
        const std::filesystem::path tblPath = tableDir / "sym-lib-table";
        const std::string rowStr =
            "  (lib (name \"" + nick + "\")(type \"KiCad\")(uri \"" + uriStr +
            "\")(options \"\")(descr \"Lixteen Tabular Symbol Library\"))\n";
        std::string raw = ReadWholeTextFile(tblPath);
        if (raw.find("\"" + nick + "\"") == std::string::npos)
        {
            if (raw.empty()) raw = "(sym_lib_table\n  (version 7)\n" + rowStr + ")\n";
            else
            {
                const size_t pos = raw.rfind(')');
                if (pos != std::string::npos) raw.insert(pos, rowStr);
                else raw = "(sym_lib_table\n  (version 7)\n" + rowStr + ")\n";
            }
            WriteWholeTextFile(tblPath, raw);
        }
        if (PgmOrNull())
        {
            LIBRARY_MANAGER& mgr = Pgm().GetLibraryManager();
            const wxString wxNick = wxString::FromUTF8(nick);
            const wxString wxUri  = wxString::FromUTF8(uriStr);
            if (auto optTbl = mgr.Table(LIBRARY_TABLE_TYPE::SYMBOL, scope); optTbl && *optTbl)
            {
                LIBRARY_TABLE* tbl = *optTbl;
                tbl->SetType(LIBRARY_TABLE_TYPE::SYMBOL);
                tbl->SetScope(scope);
                if (tbl->Path().IsEmpty()) tbl->SetPath(wxString::FromUTF8(PathToUtf8(tblPath)));
                tbl->SetOk();
                LIBRARY_TABLE_ROW* row = tbl->HasRow(wxNick) ? tbl->Row(wxNick).value_or(nullptr) : &tbl->InsertRow();
                if (row)
                {
                    row->SetNickname(wxNick);
                    row->SetURI(wxUri);
                    row->SetType(wxS("KiCad"));
                    row->SetDisabled(false);
                    row->SetScope(scope);
                    row->SetDescription(wxS("Lixteen Tabular Symbol Library"));
                    row->SetOk();
                    (void)tbl->Save();
                }
            }
            mgr.AbortAsyncLoads();
            mgr.ReloadLibraryEntry(LIBRARY_TABLE_TYPE::SYMBOL, wxNick, scope);
            (void)mgr.LoadLibraryEntry(LIBRARY_TABLE_TYPE::SYMBOL, wxNick);
        }
    }

    aOutSymLibId   = nick + ":" + resolvedSymName;
    aOutSymLibPath = symLibPath;

    lixteen::library::PartRecord pr;
    pr.part_id        = useProj ? ("@PROJ:" + aOutSymLibId) : ("WIZ_" + resolvedSymName);
    pr.category       = aSpec.category.empty() ? "power_ic" : aSpec.category;
    pr.symbol_lib_id  = aOutSymLibId;
    pr.value          = aSpec.default_value.empty() ? resolvedSymName : aSpec.default_value;
    pr.footprint_id   = aSpec.footprint_fpid;
    pr.package_code   = lixteen::library::NormalizePackageToken(aSpec.footprint_fpid);
    pr.mpn            = aSpec.mpn.empty() ? pr.value : aSpec.mpn;
    pr.manufacturer   = aSpec.manufacturer;
    pr.lcsc_part      = aSpec.lcsc_part;
    pr.jlcpcb_class   = "Extended";
    pr.specs          = aSpec.specs.empty() ? aSpec.description : aSpec.specs;
    pr.datasheet_url  = aSpec.datasheet_url;
    pr.title          = pr.value + (pr.package_code.empty() ? "" : (" (" + pr.package_code + ")"));
    pr.keywords       = pr.value + " " + pr.mpn + " " + pr.lcsc_part + " " + pr.package_code + " " + resolvedSymName;
    pr.is_user_custom = true;
    pr.sync_source    = useProj ? "project_local" : "wizard";

    // Strictly isolate project-local library builds from global user SQLite PartsDatabase!
    if (!useProj)
    {
        int maxU = 1;
        for (const auto& pin : aSpec.pins) maxU = std::max(maxU, std::max(1, pin.unit));
        lixteen::library::SymbolRecord symRec;
        symRec.symbol_id            = aOutSymLibId;
        symRec.lib_nick             = nick;
        symRec.symbol_name          = resolvedSymName;
        symRec.display_name         = resolvedSymName;
        symRec.category             = aSpec.category.empty() ? "power_ic" : aSpec.category;
        symRec.archetype            = "ic";
        symRec.reference_prefix     = aSpec.reference_prefix.empty() ? "U" : aSpec.reference_prefix;
        symRec.pin_count            = static_cast<int>(aSpec.pins.size());
        symRec.unit_count           = maxU;
        symRec.default_footprint_id = aSpec.footprint_fpid;
        symRec.description          = aSpec.description;
        symRec.keywords             = resolvedSymName + " " + aSpec.mpn + " " + aSpec.manufacturer;
        symRec.source_kind          = "user";
        symRec.disk_sym_lib_path    = symLibPath;
        (void)GetPartsDatabase().UpsertGlobalSymbol(symRec, nullptr);
        (void)GetPartsDatabase().UpsertCustomPart(pr, nullptr);
    }
    else
    {
        RememberProjectTransientWizardPart(tableDir, pr);
    }

    SyncAndBroadcastLibraryMutation(nick, true, false);
    InvalidateWorkspaceScanCooldown();
    RefreshAllPartsLibraryViews();
    aOutPartId = pr.part_id;

    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        "M91_SYMWIZ",
        "制表建库生成符号并入 BOM 库",
        aOutSymLibId + " -> " + aOutPartId,
        lixteen::workbench::FocusTarget{});
    return true;
}

bool LIXTEEN_WORKBENCH_HOST::WritebackSchematicPartToLocalDb(
    const lixteen::library::SchematicComponentSyncInput& aInput,
    std::string*                                         aOutStatus)
{
    std::string partId, err;
    int         newRev = 1;
    if (!GetPartsDatabase().WritebackFromSchematicComponent(aInput, &partId, &newRev, &err))
    {
        if (aOutStatus) *aOutStatus = err;
        return false;
    }
    const std::string msg = "已将原理图器件 " + aInput.ref + " (" + aInput.value + ") 同步回写至本地物料库 " +
                            partId + " (v" + std::to_string(newRev) + ")";
    if (aOutStatus) *aOutStatus = msg;
    AppendSystemConsoleMessage(
        lixteen::workbench::DiagnosticSeverity::Info,
        "M91_WRITEBACK",
        "原理图参数已同步回写本地物料库",
        msg,
        lixteen::workbench::FocusTarget{});
    return true;
}

void LIXTEEN_WORKBENCH_HOST::PromptPlaceSchematicDiffPair()
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        LixteenShowMessageBox(wxString::FromUTF8("请先打开或新建工程，再在原理图中放置差分对。"),
                     wxString::FromUTF8("放置差分对"),
                     wxOK | wxICON_INFORMATION, m_managerFrame);
        return;
    }

    SwitchToDocumentKind(lixteen::workbench::DocumentKind::Schematic);
    RunEditorAction(FRAME_SCH, "eeschema.InteractiveDrawing.placeDiffPairDirective", true);
    if (m_managerFrame && m_managerFrame->GetStatusBar())
    {
        m_managerFrame->GetStatusBar()->SetStatusText(
            wxString::FromUTF8("差分对标志：单击导线放置无框红色差分图标，自动校验是否以 _P/_N、_P/_M 或 +/- 结尾（Space 换象限 · 右键/Esc 退出）"));
    }
}

bool LIXTEEN_WORKBENCH_HOST::ShowFootprintPickerModal(wxWindow*          aParent,
                                                      const std::string& aCurrentFpid,
                                                      const std::string& aSymbolNetlist,
                                                      std::string&       aOutChosenFpid,
                                                      bool*              aOutFallbackNative)
{
    aOutChosenFpid.clear();
    if (aOutFallbackNative)
    {
        *aOutFallbackNative = false;
    }

    RefreshPartsDatabaseWorkspaceScan();
    wxWindow* parentWin = aParent ? aParent : static_cast<wxWindow*>(m_managerFrame);
    lixteen::wb::LIXTEEN_PARTS_DB_DIALOG dlg(
        parentWin,
        this,
        lixteen::wb::LIXTEEN_PARTS_DB_DIALOG::Mode::FootprintPicker,
        aCurrentFpid,
        aSymbolNetlist);

    const int rc = dlg.ShowModal();
    if (dlg.WantsNativeFallback())
    {
        if (aOutFallbackNative)
        {
            *aOutFallbackNative = true;
        }
        return false;
    }
    if (rc == wxID_OK)
    {
        aOutChosenFpid = dlg.GetSelectedFootprintResult();
        return !aOutChosenFpid.empty();
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::PlaceDatabasePartInSchematic(const std::string& aPartId,
                                                          bool               aBatchNonInteractive,
                                                          int                aUnit,
                                                          bool               aPlaceAllUnits,
                                                          bool               aBatchPlaceAllUnits)
{
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        if (!aBatchNonInteractive)
        {
            LixteenShowMessageBox(wxString::FromUTF8("请先打开或新建一个工程，再从统一数据库放置器件。"),
                         wxString::FromUTF8("Lixteen EDA"),
                         wxOK | wxICON_INFORMATION, m_managerFrame);
        }
        return false;
    }

    const std::filesystem::path activeProjDir(m_managerFrame->Prj().GetProjectPath().wc_str());
    const auto* part = GetPartsDatabase().FindPart(aPartId);
    if (!part)
    {
        part = FindProjectTransientWizardPart(activeProjDir, aPartId);
    }
    if (!part)
    {
        return false;
    }

    if (!openOrEnsurePlayer(FRAME_SCH, !aBatchNonInteractive))
    {
        return false;
    }

    // Ensure user global symbol & footprint libraries (LX_SYM_User / LX_FP_User) are registered before provisioning!
    {
        std::error_code ec;
        const auto userRoot = GetUserLibraryRoot();
        const auto uSym = userRoot / "symbols" / "LX_SYM_User.kicad_sym";
        if (std::filesystem::exists(uSym, ec))
            RegisterUserLibraryTableEntry("LX_SYM_User", uSym, true);
        const auto uFp = userRoot / "footprints" / "LX_FP_User.pretty";
        if (std::filesystem::is_directory(uFp, ec))
            RegisterUserLibraryTableEntry("LX_FP_User", uFp, false);
    }

    const std::string symId = part->symbol_lib_id.empty() ? std::string("R") : part->symbol_lib_id;
    std::vector<std::string> reqSyms{symId};
    std::vector<std::string> reqFps;
    if (!part->footprint_id.empty())
    {
        const auto* dbFp = GetPartsDatabase().FindFootprint(part->footprint_id);
        reqFps.push_back((dbFp && !dbFp->kicad_fpid.empty()) ? dbFp->kicad_fpid : part->footprint_id);
    }

    std::vector<std::string> resolvedIds;
    std::vector<std::string> resolvedFps;
    std::string              provErr;
    const bool               provisionedOk =
        autoProvisionSymbolsAndFootprints(reqSyms, reqFps, resolvedIds, resolvedFps, provErr) &&
        !resolvedIds.empty();
    if (!provisionedOk)
    {
        // Project-local wizard symbol already exists in <activeProjDir>/<nick>.kicad_sym
        const std::size_t col = symId.find(':');
        std::error_code   ec;
        if (col != std::string::npos &&
            std::filesystem::exists(activeProjDir / (symId.substr(0, col) + ".kicad_sym"), ec))
        {
            resolvedIds.push_back(symId);
            if (!reqFps.empty()) resolvedFps.push_back(reqFps.front());
        }
        else
        {
            if (!aBatchNonInteractive)
            {
                LixteenShowMessageBox(wxString::FromUTF8("从数据库建库失败：" + provErr),
                             wxString::FromUTF8("Lixteen EDA"),
                             wxOK | wxICON_WARNING, m_managerFrame);
            }
            return false;
        }
    }

    std::string finalFp = resolvedFps.empty() ? std::string() : resolvedFps.front();
    if (finalFp.empty() && !part->footprint_id.empty())
    {
        finalFp = ProvisionDatabaseFootprintForActiveProject(part->footprint_id);
    }

    const nlohmann::json req = {
        {"lib_id", resolvedIds.front()},
        {"value", part->value},
        {"footprint", finalFp},
        {"is_power", false},
        {"interactive", !aBatchNonInteractive},
        {"unit", std::max(1, aUnit)},
        {"place_all_units", aPlaceAllUnits},
        {"batch_place_all_units", aBatchPlaceAllUnits},
        {"lcsc_part", part->lcsc_part},
        {"mpn", part->mpn},
        {"manufacturer", part->manufacturer},
        {"package_code", part->package_code},
        {"specs", part->specs},
        {"part_id", part->part_id},
    };

    std::string mailPayload = "LIXTEEN_QUICK_PLACE:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                         mailPayload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(mailPayload, nullptr, false);
    const bool           ok    = reply.is_object() && reply.value("ok", false);
    if (ok && !aBatchNonInteractive)
    {
        if (KIWAY_PLAYER* schPl = m_managerFrame->Kiway().Player(FRAME_SCH, false))
        {
            if (wxWindow* canvas = schPl->GetToolCanvas())
            {
                canvas->SetFocus();
            }
        }
    }
    return ok;
}

bool LIXTEEN_WORKBENCH_HOST::ListActiveSchematicComponentsJson(nlohmann::json& aOutArray)
{
    aOutArray = nlohmann::json::array();
    if (!m_managerFrame || !m_managerFrame->IsProjectActive())
    {
        return false;
    }
    if (!LoadedPlayer(FRAME_SCH) &&
        !openOrEnsurePlayer(FRAME_SCH, false))
    {
        return false;
    }

    std::string payload = "LIXTEEN_LIST_SCH_COMPONENTS";
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                         payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (reply.is_object() && reply.value("ok", false) &&
        reply.contains("components") && reply["components"].is_array())
    {
        aOutArray = reply["components"];
        return true;
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::BatchUpdateActiveSchematicComponentsJson(
    const nlohmann::json& aUpdatesArray,
    const std::string&    aCommitMsg,
    int*                  aOutUpdatedCount)
{
    if (aOutUpdatedCount)
    {
        *aOutUpdatedCount = 0;
    }
    if (!m_managerFrame || !m_managerFrame->IsProjectActive() || !aUpdatesArray.is_array())
    {
        return false;
    }
    if (!LoadedPlayer(FRAME_SCH) &&
        !openOrEnsurePlayer(FRAME_SCH, false))
    {
        return false;
    }

    const nlohmann::json req = {
        {"commit_label", aCommitMsg.empty() ? std::string("Lixteen 批量更新原理图器件参数") : aCommitMsg},
        {"updates", aUpdatesArray},
    };
    std::string payload = "LIXTEEN_UPDATE_SCH_COMPONENTS:" + req.dump();
    m_managerFrame->Kiway().ExpressMail(FRAME_SCH, MAIL_LIXTEEN_RUN_CHECK,
                                         payload, m_managerFrame);

    const nlohmann::json reply = nlohmann::json::parse(payload, nullptr, false);
    if (reply.is_object() && reply.value("ok", false))
    {
        if (aOutUpdatedCount)
        {
            *aOutUpdatedCount = reply.value("updated_count", 0);
        }
        SyncAllPlayerTitles();
        return true;
    }
    return false;
}

bool LIXTEEN_WORKBENCH_HOST::AutoEnrichActiveSchematicFromDatabase(int* aOutMatchedCount)
{
    if (aOutMatchedCount)
    {
        *aOutMatchedCount = 0;
    }
    nlohmann::json schArr;
    if (!ListActiveSchematicComponentsJson(schArr))
    {
        return false;
    }

    const auto&    db      = GetPartsDatabase();
    nlohmann::json updates = nlohmann::json::array();

    for (const auto& item : schArr)
    {
        if (!item.is_object() ||
            lixteen::pcb::ShouldExcludeFromBomOrPos(
                item.value("dnp", false), item.value("exclude_from_bom", false), item.value("value", std::string())))
        {
            continue;
        }
        const std::string ref    = item.value("ref", std::string());
        const std::string libId  = item.value("lib_id", std::string());
        const std::string value  = item.value("value", std::string());
        const std::string fp     = item.value("footprint", std::string());
        const std::string lcsc   = item.value("lcsc_part", std::string());
        const std::string mpn    = item.value("mpn", std::string());
        const std::string mfr    = item.value("manufacturer", std::string());
        const std::string pkg    = item.value("package_code", std::string());
        const std::string specs  = item.value("specs", std::string());
        const std::string partId = item.value("part_id", std::string());

        const auto* matched = db.MatchBestPart(ref.empty() ? libId : ref, value, fp, lcsc, mpn);
        if (!matched)
        {
            continue;
        }

        nlohmann::json upd = {
            {"uuid", item.value("uuid", std::string())},
            {"ref", ref},
        };
        bool changed = false;

        if (fp.empty() && !matched->footprint_id.empty())
        {
            const std::string provFp = ProvisionDatabaseFootprintForActiveProject(matched->footprint_id);
            upd["footprint"]         = provFp.empty() ? matched->footprint_id : provFp;
            changed                  = true;
        }
        if (lcsc.empty() && !matched->lcsc_part.empty())
        {
            upd["lcsc_part"] = matched->lcsc_part;
            changed          = true;
        }
        if (mpn.empty() && !matched->mpn.empty())
        {
            upd["mpn"] = matched->mpn;
            changed    = true;
        }
        if (mfr.empty() && !matched->manufacturer.empty())
        {
            upd["manufacturer"] = matched->manufacturer;
            changed             = true;
        }
        if (pkg.empty() && !matched->package_code.empty())
        {
            upd["package_code"] = matched->package_code;
            changed             = true;
        }
        if (specs.empty() && !matched->specs.empty())
        {
            upd["specs"] = matched->specs;
            changed      = true;
        }
        if (partId.empty() && !matched->part_id.empty())
        {
            upd["part_id"] = matched->part_id;
            changed        = true;
        }

        if (changed)
        {
            updates.push_back(std::move(upd));
        }
    }

    if (updates.empty())
    {
        return true;
    }

    return BatchUpdateActiveSchematicComponentsJson(
        updates, "Lixteen 数据库自动补全器件参数与封装", aOutMatchedCount);
}
