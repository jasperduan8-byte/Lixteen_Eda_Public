#include "inspector_panels.h"
#include "inspector_common.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include <lixteen_theme_bridge.h>
#include <kiway_player.h>

#include <wx/checkbox.h>
#include <wx/panel.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace lixteen::wb
{

using namespace inspector_detail;

namespace
{

class DrawPresetInspectorPanelImpl final : public LIXTEEN_DRAW_PRESET_INSPECTOR_PANEL
{
public:
    DrawPresetInspectorPanelImpl(wxWindow* aParent,
                                 LIXTEEN_WORKBENCH_HOST* aHost,
                                 KIWAY_PLAYER* aOwnerPlayer) :
            LIXTEEN_DRAW_PRESET_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
            m_host(aHost),
            m_ownerPlayer(aOwnerPlayer)
    {
        SetName(wxS("LixteenSkipTheme"));
        m_dark = LixteenGetActiveUiPalette().dark;

        auto* root = new wxBoxSizer(wxVERTICAL);

        // Top header bar (mode title + Esc button)
        m_headerPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_headerPanel->SetName(wxS("LixteenSkipTheme"));
        auto* hdrSz = new wxBoxSizer(wxHORIZONTAL);
        auto* titleCol = new wxBoxSizer(wxVERTICAL);
        m_titleLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("绘制预设"));
        m_subLbl   = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("右侧直调 · 无弹窗快速绘制"));
        titleCol->Add(m_titleLbl, 0, wxEXPAND);
        titleCol->Add(m_subLbl, 0, wxEXPAND | wxTOP, FromDIP(1));
        hdrSz->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_exitBtn = new MacToolbarButton(m_headerPanel, wxID_ANY, wxString::FromUTF8("结束 Esc"),
                                         MacIconId::None, MacButtonVariant::Capsule);
        m_exitBtn->SetMinHeightDip(22);
        m_exitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            sendPatch({{"action", "exit"}});
        });
        hdrSz->Add(m_exitBtn, 0, wxALIGN_CENTER_VERTICAL);
        auto* hdrOuter = new wxBoxSizer(wxVERTICAL);
        hdrOuter->Add(hdrSz, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(8));
        m_headerPanel->SetSizer(hdrOuter);
        root->Add(m_headerPanel, 0, wxEXPAND);

        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
        m_scroll->SetName(wxS("LixteenSkipTheme"));
        m_scroll->SetScrollRate(0, FromDIP(14));
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        auto makeCard = [&](const char* title, wxBoxSizer*& outInner, wxPanel*& outHolder) {
            outHolder = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
            outHolder->SetName(wxS("LixteenSkipTheme"));
            auto* hSz = new wxBoxSizer(wxVERTICAL);

            auto* card = new MacCardPanel(outHolder, FromDIP(9));
            auto* hdr  = new InspectorSectionHeader(outHolder, title, m_dark, true,
                [this, card](bool aExp) { ToggleInspectorSectionSmooth(m_scroll, this, card, aExp); },
                !m_secHeaders.empty());
            hSz->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
            hSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(3));
            outHolder->SetSizer(hSz);
            sSz->Add(outHolder, 0, wxEXPAND);

            m_secHeaders.push_back(hdr);
            m_cards.push_back(card);
            m_holders.push_back(outHolder);
            auto* out = new wxBoxSizer(wxVERTICAL);
            outInner  = new wxBoxSizer(wxVERTICAL);
            out->Add(outInner, 1, wxEXPAND | wxALL, FromDIP(9));
            card->SetSizer(out);
            return card;
        };

        auto makeMuted = [&](wxWindow* p, const char* txt) {
            auto* st = new wxStaticText(p, wxID_ANY, wxString::FromUTF8(txt));
            m_mutedLabels.push_back(st);
            return st;
        };

        // =====================================================================
        // CARD A: Copper / Cutout / Keepout Shape & Layer Card
        // =====================================================================
        wxBoxSizer* shapeSz = nullptr;
        auto* shapeCard = makeCard("绘制形态与铜层 (Shape & Layer)", shapeSz, m_shapeHolder);

        shapeSz->Add(makeMuted(shapeCard, "绘制形态（支持 2 点快速拉框 / 圆形）"), 0, wxBOTTOM, FromDIP(3));
        m_shapeSeg = new MacSegmentedControl(shapeCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("多边形"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("矩形"),   wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("圆形"),   wxEmptyString},
        });
        m_shapeSeg->SetUseParentBg(true);
        m_shapeSeg->SetAccentHighlight(true);
        m_shapeSeg->SetSegmentMetricsDip(32, 24);
        m_shapeSeg->SetFlexibleWidth(true, 92);
        m_shapeSeg->SetOnChanged([this](int idx) {
            const char* sh = (idx == 1) ? "rect" : (idx == 2 ? "circle" : "poly");
            sendPatch({{"draw_shape", sh}});
        });
        m_segs.push_back(m_shapeSeg);
        shapeSz->Add(m_shapeSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        shapeSz->Add(makeMuted(shapeCard, "目标活动铜层"), 0, wxBOTTOM, FromDIP(3));
        m_layerDd = new MacDropdownButton(shapeCard, m_dark);
        m_layerDd->SetOnChanged([this](int idx) {
            if (idx >= 0 && static_cast<size_t>(idx) < m_layerIds.size())
                sendPatch({{"active_layer_id", m_layerIds[static_cast<size_t>(idx)]}});
        });
        m_dropdowns.push_back(m_layerDd);
        shapeSz->Add(m_layerDd, 0, wxEXPAND);

        // =====================================================================
        // CARD B: Dynamic / Static Copper Net & Pour Settings
        // =====================================================================
        wxBoxSizer* cuSz = nullptr;
        auto* cuCard = makeCard("铜皮网络与工艺 (Copper Settings)", cuSz, m_copperHolder);

        cuSz->Add(makeMuted(cuCard, "关联网络 (Net)"), 0, wxBOTTOM, FromDIP(3));
        m_copperNetDd = new MacDropdownButton(cuCard, m_dark);
        m_copperNetDd->SetOnChanged([this](int idx) {
            if (idx >= 0 && static_cast<size_t>(idx) < m_netCodes.size())
                sendPatch({{"net_code", m_netCodes[static_cast<size_t>(idx)]}});
        });
        m_dropdowns.push_back(m_copperNetDd);
        cuSz->Add(m_copperNetDd, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // Dynamic-only block (Thermal + Clearance + Priority + AutoFill + Modal Fallback)
        m_dynOnlyPanel = new wxPanel(cuCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_dynOnlyPanel->SetName(wxS("LixteenSkipTheme"));
        auto* dynSz = new wxBoxSizer(wxVERTICAL);

        dynSz->Add(makeMuted(m_dynOnlyPanel, "焊盘连接方式 (Thermal Relief)"), 0, wxBOTTOM, FromDIP(3));
        m_thermalSeg = new MacSegmentedControl(m_dynOnlyPanel, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("全连"),   wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("十字花"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("仅插件"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("无"),     wxEmptyString},
        });
        m_thermalSeg->SetUseParentBg(true);
        m_thermalSeg->SetAccentHighlight(true);
        m_thermalSeg->SetSegmentMetricsDip(28, 24);
        m_thermalSeg->SetFlexibleWidth(true, 96);
        m_thermalSeg->SetOnChanged([this](int idx) {
            sendPatch({{"pad_connection", idx}});
        });
        m_segs.push_back(m_thermalSeg);
        dynSz->Add(m_thermalSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        auto* cpRow = new wxBoxSizer(wxHORIZONTAL);
        auto* clrCol = new wxBoxSizer(wxVERTICAL);
        clrCol->Add(makeMuted(m_dynOnlyPanel, "安全间距"), 0, wxBOTTOM, FromDIP(2));
        m_clearanceInput = MakeRoundedInput(m_dynOnlyPanel, m_dark, "0.25", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_clearanceInput.ctrl->GetValue()), v) && v >= 0.05)
                sendPatch({{"clearance_mm", m_imperial ? (v * 0.0254) : v}});
        }, 44);
        m_inputs.push_back(m_clearanceInput);
        clrCol->Add(m_clearanceInput.shell, 0, wxEXPAND);
        cpRow->Add(clrCol, 1, wxEXPAND | wxRIGHT, FromDIP(6));

        auto* priCol = new wxBoxSizer(wxVERTICAL);
        priCol->Add(makeMuted(m_dynOnlyPanel, "覆铜优先级"), 0, wxBOTTOM, FromDIP(2));
        m_priorityInput = MakeRoundedInput(m_dynOnlyPanel, m_dark, "0", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_priorityInput.ctrl->GetValue()), v) && v >= 0.0)
                sendPatch({{"priority", static_cast<int>(std::lround(v))}});
        }, 36);
        m_inputs.push_back(m_priorityInput);
        priCol->Add(m_priorityInput.shell, 1, wxEXPAND);
        cpRow->Add(priCol, 1, wxEXPAND);
        dynSz->Add(cpRow, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        m_autoFillChk = new wxCheckBox(m_dynOnlyPanel, wxID_ANY, wxString::FromUTF8("闭合后立即局部重灌本块铜皮"));
        m_autoFillChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            sendPatch({{"auto_fill", m_autoFillChk->GetValue()}});
        });
        m_checks.push_back(m_autoFillChk);
        dynSz->Add(m_autoFillChk, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        m_skipModalChk = new wxCheckBox(m_dynOnlyPanel, wxID_ANY, wxString::FromUTF8("免弹窗直接绘制（取消则弹出完整原生设置窗）"));
        m_skipModalChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            sendPatch({{"skip_modal", m_skipModalChk->GetValue()}});
        });
        m_checks.push_back(m_skipModalChk);
        dynSz->Add(m_skipModalChk, 0, wxEXPAND);

        m_dynOnlyPanel->SetSizer(dynSz);
        cuSz->Add(m_dynOnlyPanel, 0, wxEXPAND);

        // Static-only block (Soldermask Opening + Auto-Net Hint)
        m_staticOnlyPanel = new wxPanel(cuCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_staticOnlyPanel->SetName(wxS("LixteenSkipTheme"));
        auto* stSz = new wxBoxSizer(wxVERTICAL);
        m_staticMaskChk = new wxCheckBox(m_staticOnlyPanel, wxID_ANY, wxString::FromUTF8("阻焊开窗露铜（大电流加锡 / 散热补铜）"));
        m_staticMaskChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            sendPatch({{"static_soldermask", m_staticMaskChk->GetValue()}});
        });
        m_checks.push_back(m_staticMaskChk);
        stSz->Add(m_staticMaskChk, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        stSz->Add(makeMuted(m_staticOnlyPanel, "提示：选「自动拾取网络」时，绘制首点触碰焊盘或走线即自动继承其网络。"), 0, wxEXPAND);
        m_staticOnlyPanel->SetSizer(stSz);
        cuSz->Add(m_staticOnlyPanel, 0, wxEXPAND);

        // =====================================================================
        // CARD C: Keepout Semantic Presets & Rule Flags
        // =====================================================================
        wxBoxSizer* koSz = nullptr;
        auto* koCard = makeCard("净空语义预设 (Keepout Presets)", koSz, m_keepoutHolder);

        koSz->Add(makeMuted(koCard, "一键常用场景（点击即配置层与禁布规则）"), 0, wxBOTTOM, FromDIP(4));
        auto* koGrid = new wxGridSizer(2, 2, FromDIP(5), FromDIP(5));
        auto addKoBtn = [&](const char* lbl, const char* key) {
            auto* b = new MacToolbarButton(koCard, wxID_ANY, wxString::FromUTF8(lbl),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinHeightDip(24);
            b->Bind(wxEVT_BUTTON, [this, k = std::string(key)](wxCommandEvent&) {
                sendPatch({{"keepout_preset", k}});
            });
            m_buttons.push_back(b);
            m_koPresetBtns.emplace_back(key, b);
            koGrid->Add(b, 1, wxEXPAND);
        };
        addKoBtn("天线全层挖铜", "all_copper");
        addKoBtn("电感本层挖铜", "active_copper");
        addKoBtn("禁走线 + 禁孔", "no_route_via");
        addKoBtn("禁止放置器件", "no_footprint");
        koSz->Add(koGrid, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto addKoChk = [&](const char* lbl, const char* key, wxCheckBox*& outChk) {
            outChk = new wxCheckBox(koCard, wxID_ANY, wxString::FromUTF8(lbl));
            outChk->Bind(wxEVT_CHECKBOX, [this, k = std::string(key), outChk](wxCommandEvent&) {
                nlohmann::json p;
                p[k] = outChk->GetValue();
                sendPatch(p);
            });
            m_checks.push_back(outChk);
            koSz->Add(outChk, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        };
        addKoChk("应用到全部铜层 (All Copper Layers)", "ko_all_cu",        m_koAllCuChk);
        addKoChk("禁止覆铜填充 (No Copper Pour)",      "ko_no_zones",      m_koZonesChk);
        addKoChk("禁止布线走线 (No Tracks)",           "ko_no_tracks",     m_koTracksChk);
        addKoChk("禁止放置过孔 (No Vias)",             "ko_no_vias",       m_koViasChk);
        addKoChk("禁止放置焊盘 (No Pads)",             "ko_no_pads",       m_koPadsChk);
        addKoChk("禁止放置元器件 (No Footprints)",     "ko_no_footprints", m_koFpChk);

        // =====================================================================
        // CARD D: Free Via Placement Panel (Lock Net + Size Templates + Type)
        // =====================================================================
        wxBoxSizer* viaSz = nullptr;
        auto* viaCard = makeCard("独立过孔预设 (Free Via)", viaSz, m_viaHolder);

        m_viaLockNetChk = new wxCheckBox(viaCard, wxID_ANY, wxString::FromUTF8("锁定目标网络（空地打孔直接带网，告别孤孔）"));
        m_viaLockNetChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            sendPatch({{"via_lock_net", m_viaLockNetChk->GetValue()}});
        });
        m_checks.push_back(m_viaLockNetChk);
        viaSz->Add(m_viaLockNetChk, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        m_viaNetDd = new MacDropdownButton(viaCard, m_dark);
        m_viaNetDd->SetOnChanged([this](int idx) {
            if (idx >= 0 && static_cast<size_t>(idx) < m_viaNetCodes.size())
                sendPatch({{"via_net_code", m_viaNetCodes[static_cast<size_t>(idx)]}, {"via_lock_net", true}});
        });
        m_dropdowns.push_back(m_viaNetDd);
        viaSz->Add(m_viaNetDd, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* viaTplHdr = new wxBoxSizer(wxHORIZONTAL);
        viaTplHdr->Add(makeMuted(viaCard, "过孔预设（钻孔-外径）"), 1, wxALIGN_CENTER_VERTICAL);
        viaTplHdr->Add(makeMuted(viaCard, "嘉立创 / 规则"), 0, wxALIGN_CENTER_VERTICAL);
        viaSz->Add(viaTplHdr, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        m_viaTplPanel = new wxPanel(viaCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_viaTplPanel->SetName(wxS("LixteenSkipTheme"));
        m_viaTplSizer = new wxFlexGridSizer(0, 2, FromDIP(5), FromDIP(5));
        m_viaTplSizer->AddGrowableCol(0, 1);
        m_viaTplSizer->AddGrowableCol(1, 1);
        m_viaTplPanel->SetSizer(m_viaTplSizer);
        m_viaPresets = defaultJlcViaPresets();
        rebuildViaTemplateGrid();
        viaSz->Add(m_viaTplPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        m_viaRulesBtn = new MacToolbarButton(viaCard, wxID_ANY, wxString::FromUTF8("在规则中管理过孔预设..."),
                                             MacIconId::None, MacButtonVariant::Capsule);
        m_viaRulesBtn->SetMinHeightDip(24);
        m_viaRulesBtn->SetToolTip(wxString::FromUTF8("打开电路板设置 → 预设尺寸，新增或编辑自定义过孔孔径预设"));
        m_viaRulesBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (!m_host) return;
            m_host->OpenBoardSetupDialog("tracks_vias");
            if (m_ownerPlayer)
            {
                nlohmann::json st;
                if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
                    UpdateFromStateJson(st);
            }
        });
        m_buttons.push_back(m_viaRulesBtn);
        viaSz->Add(m_viaRulesBtn, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* vdRow = new wxBoxSizer(wxHORIZONTAL);
        auto* vdCol = new wxBoxSizer(wxVERTICAL);
        vdCol->Add(makeMuted(viaCard, "过孔外径"), 0, wxBOTTOM, FromDIP(2));
        m_viaDInput = MakeRoundedInput(viaCard, m_dark, "0.50", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_viaDInput.ctrl->GetValue()), v) && v >= 0.1)
                sendPatch({{"via_diameter_mm", m_imperial ? (v * 0.0254) : v}});
        }, 42);
        m_inputs.push_back(m_viaDInput);
        vdCol->Add(m_viaDInput.shell, 0, wxEXPAND);
        vdRow->Add(vdCol, 1, wxEXPAND | wxRIGHT, FromDIP(6));

        auto* vhCol = new wxBoxSizer(wxVERTICAL);
        vhCol->Add(makeMuted(viaCard, "钻孔直径"), 0, wxBOTTOM, FromDIP(2));
        m_viaHInput = MakeRoundedInput(viaCard, m_dark, "0.30", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_viaHInput.ctrl->GetValue()), v) && v >= 0.05)
                sendPatch({{"via_drill_mm", m_imperial ? (v * 0.0254) : v}});
        }, 42);
        m_inputs.push_back(m_viaHInput);
        vhCol->Add(m_viaHInput.shell, 0, wxEXPAND);
        vdRow->Add(vhCol, 1, wxEXPAND);
        viaSz->Add(vdRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        viaSz->Add(makeMuted(viaCard, "过孔类型"), 0, wxBOTTOM, FromDIP(3));
        m_viaTypeSeg = new MacSegmentedControl(viaCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("通孔"),   wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("盲埋孔"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("微孔"),   wxEmptyString},
        });
        m_viaTypeSeg->SetUseParentBg(true);
        m_viaTypeSeg->SetAccentHighlight(true);
        m_viaTypeSeg->SetSegmentMetricsDip(32, 24);
        m_viaTypeSeg->SetFlexibleWidth(true, 92);
        m_viaTypeSeg->SetOnChanged([this](int idx) {
            sendPatch({{"via_type", idx}});
        });
        m_segs.push_back(m_viaTypeSeg);
        viaSz->Add(m_viaTypeSeg, 0, wxEXPAND);

        sSz->AddSpacer(FromDIP(10));
        m_scroll->SetSizer(sSz);
        BindScrollWidthClamp(m_scroll);
        root->Add(m_scroll, 1, wxEXPAND);

        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.contains("draw_preset") || !aState["draw_preset"].is_object())
            return;
        const auto& dp = aState["draw_preset"];
        m_syncing      = true;
        m_imperial     = (aState.value("unit_system", std::string("mm")) == "mil");

        const std::string mode = dp.value("mode", std::string("none"));
        const bool isDyn    = (mode == "zone_dynamic");
        const bool isStatic = (mode == "zone_static");
        const bool isKo     = (mode == "zone_keepout");
        const bool isCut    = (mode == "zone_cutout");
        const bool isVia    = (mode == "via");

        if (isDyn)
        {
            SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8("动态覆铜 · Dynamic Copper"));
            SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8("免弹窗绘制 · 闭合即局部重灌"));
        }
        else if (isStatic)
        {
            SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8("静态实心铜皮 · Solid Region"));
            SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8("自动吸附触碰网络 · 支持开窗加锡"));
        }
        else if (isKo)
        {
            SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8("净空 / 禁布区 · Keepout"));
            SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8("一键场景预设 · 支持矩形/圆形/多边形"));
        }
        else if (isCut)
        {
            SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8("挖空铜皮 · Zone Cutout"));
            SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8("支持多边形 / 2点矩形 / 圆形挖空"));
        }
        else
        {
            SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8("放置独立过孔 · Free Via"));
            SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8("可锁网络 · 模板快选 · 左键连续放孔"));
        }

        bool layoutChanged = false;
        if (SetWindowShownIfChanged(m_shapeHolder, isDyn || isStatic || isKo || isCut)) layoutChanged = true;
        if (SetWindowShownIfChanged(m_copperHolder, isDyn || isStatic))                 layoutChanged = true;
        if (SetWindowShownIfChanged(m_dynOnlyPanel, isDyn))                             layoutChanged = true;
        if (SetWindowShownIfChanged(m_staticOnlyPanel, isStatic))                       layoutChanged = true;
        if (SetWindowShownIfChanged(m_keepoutHolder, isKo))                             layoutChanged = true;
        if (SetWindowShownIfChanged(m_viaHolder, isVia))                                layoutChanged = true;

        const std::string sh = dp.value("draw_shape", std::string("poly"));
        m_shapeSeg->SetSelectedIndex(sh == "rect" ? 1 : (sh == "circle" ? 2 : 0));

        // Sync copper layer dropdown
        if (dp.contains("copper_layers") && dp["copper_layers"].is_array())
        {
            const std::string lsig = dp["copper_layers"].dump();
            const int activeLid    = dp.value("active_layer_id", 0);
            if (lsig != m_lastLayerSig)
            {
                m_lastLayerSig = lsig;
                m_layerDd->Clear();
                m_layerIds.clear();
                for (const auto& ly : dp["copper_layers"])
                {
                    m_layerIds.push_back(ly.value("id", 0));
                    m_layerDd->Append(
                        wxString::FromUTF8(ly.value("name", std::string("Top"))),
                        wxColour(ly.value("r", 216), ly.value("g", 48), ly.value("b", 42)));
                }
            }
            for (size_t i = 0; i < m_layerIds.size(); ++i)
            {
                if (m_layerIds[i] == activeLid)
                {
                    m_layerDd->SetSelection(static_cast<int>(i));
                    break;
                }
            }
        }

        // Sync board nets dropdowns
        if (dp.contains("board_nets") && dp["board_nets"].is_array())
        {
            const std::string nsig = dp["board_nets"].dump();
            if (nsig != m_lastNetsSig)
            {
                m_lastNetsSig = nsig;
                m_copperNetDd->Clear();
                m_netCodes.clear();
                m_copperNetDd->Append(wxString::FromUTF8("自动拾取（焊盘 / 选中 / GND）"));
                m_netCodes.push_back(-1);

                m_viaNetDd->Clear();
                m_viaNetCodes.clear();
                for (const auto& n : dp["board_nets"])
                {
                    const int         nc   = n.value("code", 0);
                    const std::string name = n.value("name", std::string());
                    if (nc <= 0 || name.empty()) continue;
                    m_copperNetDd->Append(wxString::FromUTF8(name));
                    m_netCodes.push_back(nc);
                    m_viaNetDd->Append(wxString::FromUTF8(name));
                    m_viaNetCodes.push_back(nc);
                }
            }

            const int selCuNet = dp.value("net_code", -1);
            int cuIdx = 0;
            for (size_t i = 0; i < m_netCodes.size(); ++i)
            {
                if (m_netCodes[i] == selCuNet) { cuIdx = static_cast<int>(i); break; }
            }
            m_copperNetDd->SetSelection(cuIdx);

            const int selViaNet = dp.value("via_net_code", -1);
            int viaIdx = 0;
            for (size_t i = 0; i < m_viaNetCodes.size(); ++i)
            {
                if (m_viaNetCodes[i] == selViaNet) { viaIdx = static_cast<int>(i); break; }
            }
            if (!m_viaNetCodes.empty())
                m_viaNetDd->SetSelection(viaIdx);
        }

        auto setNum = [this](wxTextCtrl* c, double mm) {
            if (!c || wxWindow::FindFocus() == c) return;
            const std::string s = FormatCoordForUnit(mm, m_imperial) + (m_imperial ? " mil" : " mm");
            const wxString wxs = wxString::FromUTF8(s);
            if (c->GetValue() != wxs) c->ChangeValue(wxs);
        };

        m_thermalSeg->SetSelectedIndex(std::clamp(dp.value("pad_connection", 1), 0, 3));
        setNum(m_clearanceInput.ctrl, dp.value("clearance_mm", 0.25));
        if (m_priorityInput.ctrl && wxWindow::FindFocus() != m_priorityInput.ctrl)
        {
            const wxString ps = wxString::Format("%d", dp.value("priority", 0));
            if (m_priorityInput.ctrl->GetValue() != ps) m_priorityInput.ctrl->ChangeValue(ps);
        }
        SetCheckBoxIfChanged(m_autoFillChk, dp.value("auto_fill", true));
        SetCheckBoxIfChanged(m_skipModalChk, dp.value("skip_modal", true));
        SetCheckBoxIfChanged(m_staticMaskChk, dp.value("static_soldermask", false));

        const std::string koPre = dp.value("keepout_preset", std::string("all_copper"));
        for (auto& [k, b] : m_koPresetBtns)
            b->SetActive(k == koPre);
        SetCheckBoxIfChanged(m_koAllCuChk, dp.value("ko_all_cu", true));
        SetCheckBoxIfChanged(m_koZonesChk, dp.value("ko_no_zones", true));
        SetCheckBoxIfChanged(m_koTracksChk, dp.value("ko_no_tracks", false));
        SetCheckBoxIfChanged(m_koViasChk, dp.value("ko_no_vias", false));
        SetCheckBoxIfChanged(m_koPadsChk, dp.value("ko_no_pads", false));
        SetCheckBoxIfChanged(m_koFpChk, dp.value("ko_no_footprints", false));

        if (dp.contains("preset_vias") && dp["preset_vias"].is_array())
        {
            const std::string vsig = dp["preset_vias"].dump();
            if (vsig != m_lastViaPresetSig)
            {
                m_lastViaPresetSig = vsig;
                m_viaPresets.clear();
                for (const auto& vp : dp["preset_vias"])
                {
                    if (!vp.is_object()) continue;
                    ViaPresetRow item;
                    item.dMm        = vp.value("diameter_mm", 0.0);
                    item.hMm        = vp.value("drill_mm", 0.0);
                    item.label      = vp.value("label", std::string());
                    item.fromRule   = (vp.value("source", std::string()) == "rule");
                    item.builtinJlc = vp.value("builtin_jlc", false);
                    if (item.dMm > 0.05 && item.hMm > 0.02)
                        m_viaPresets.push_back(std::move(item));
                }
                if (m_viaPresets.empty())
                    m_viaPresets = defaultJlcViaPresets();
                rebuildViaTemplateGrid();
                layoutChanged = true;
            }
        }

        const double vD = dp.value("via_diameter_mm", 0.5080);
        const double vH = dp.value("via_drill_mm", 0.3048);
        m_curViaD = vD;
        m_curViaH = vH;
        SetCheckBoxIfChanged(m_viaLockNetChk, dp.value("via_lock_net", false));
        setNum(m_viaDInput.ctrl, vD);
        setNum(m_viaHInput.ctrl, vH);
        m_viaTypeSeg->SetSelectedIndex(std::clamp(dp.value("via_type", 0), 0, 2));
        for (const auto& t : m_viaTplBtns)
            if (t.btn) t.btn->SetActive(std::abs(t.d - vD) <= 0.012 && std::abs(t.h - vH) <= 0.012);

        m_syncing = false;
        if (layoutChanged)
        {
            RefreshSequoiaVerticalScroll(m_scroll);
        }
    }

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        SetBackgroundColour(c.chromeBg);
        if (m_headerPanel) m_headerPanel->SetBackgroundColour(c.chromeBg);
        if (m_scroll) m_scroll->SetBackgroundColour(c.chromeBg);
        if (m_titleLbl)
        {
            m_titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.5));
            m_titleLbl->SetForegroundColour(c.textPrimary);
            m_titleLbl->SetBackgroundColour(c.chromeBg);
        }
        if (m_subLbl)
        {
            m_subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
            m_subLbl->SetForegroundColour(c.textSecondary);
            m_subLbl->SetBackgroundColour(c.chromeBg);
        }
        if (m_exitBtn) { m_exitBtn->SetBackgroundColour(c.chromeBg); m_exitBtn->ApplyTheme(aDark); }
        for (auto* h : m_holders) h->SetBackgroundColour(c.chromeBg);
        for (auto* h : m_secHeaders) h->ApplyTheme(aDark);
        for (auto* card : m_cards) card->SetCardColours(c.cardBg, c.cardBorder);
        if (m_dynOnlyPanel) m_dynOnlyPanel->SetBackgroundColour(c.cardBg);
        if (m_staticOnlyPanel) m_staticOnlyPanel->SetBackgroundColour(c.cardBg);
        if (m_viaTplPanel) m_viaTplPanel->SetBackgroundColour(c.cardBg);
        for (const auto& t : m_viaTplBtns)
        {
            if (t.btn)
            {
                t.btn->SetBackgroundColour(c.cardBg);
                t.btn->ApplyTheme(aDark);
            }
        }
        for (auto* l : m_mutedLabels)
        {
            l->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            l->SetForegroundColour(c.textSecondary);
            l->SetBackgroundColour(c.cardBg);
        }
        for (auto* s : m_segs) { s->SetBackgroundColour(c.cardBg); s->ApplyTheme(aDark); }
        for (auto* d : m_dropdowns) d->ApplyTheme(aDark);
        for (auto* b : m_buttons) { b->SetBackgroundColour(c.cardBg); b->ApplyTheme(aDark); }
        for (auto* ck : m_checks)
        {
            ck->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            ck->SetForegroundColour(c.textPrimary);
            ck->SetBackgroundColour(c.cardBg);
        }
        for (auto& inp : m_inputs) ApplyRoundedInputTheme(inp, aDark);
        SyncScrollWidthClamp(m_scroll);
        Refresh(false);
    }

private:
    struct ViaPresetRow
    {
        double      dMm        = 0.5080;
        double      hMm        = 0.3048;
        std::string label;
        bool        fromRule   = false;
        bool        builtinJlc = false;
    };

    static std::vector<ViaPresetRow> defaultJlcViaPresets()
    {
        return {
            {0.5080, 0.3048, "12-20", false, true},
            {0.4064, 0.2540, "10-16", false, true},
            {0.3048, 0.2032, "8-12",  false, true},
        };
    }

    void rebuildViaTemplateGrid()
    {
        if (!m_viaTplPanel || !m_viaTplSizer) return;
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        m_viaTplPanel->Freeze();
        m_viaTplSizer->Clear(true);
        m_viaTplBtns.clear();

        for (const auto& vp : m_viaPresets)
        {
            std::string shortLbl = vp.label;
            if (shortLbl.empty())
            {
                const double hMil = vp.hMm / 0.0254;
                const double dMil = vp.dMm / 0.0254;
                char buf[48]{};
                if (std::abs(hMil - std::round(hMil)) < 0.15 && std::abs(dMil - std::round(dMil)) < 0.15)
                    std::snprintf(buf, sizeof(buf), "%.0f-%.0f", std::round(hMil), std::round(dMil));
                else
                    std::snprintf(buf, sizeof(buf), "%.2f/%.2f", vp.hMm, vp.dMm);
                shortLbl = buf;
            }
            const wxString btnLbl = vp.builtinJlc
                ? wxString::Format(wxString::FromUTF8("%s mil (%.2f/%.2f)"),
                                   wxString::FromUTF8(shortLbl), vp.hMm, vp.dMm)
                : wxString::Format(wxString::FromUTF8("%s (%.2f/%.2f)"),
                                   wxString::FromUTF8(shortLbl), vp.hMm, vp.dMm);
            auto* b = new MacToolbarButton(m_viaTplPanel, wxID_ANY, btnLbl,
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinHeightDip(24);
            b->SetBackgroundColour(c.cardBg);
            b->ApplyTheme(m_dark);
            b->SetActive(std::abs(vp.dMm - m_curViaD) <= 0.012 && std::abs(vp.hMm - m_curViaH) <= 0.012);
            const char* tag = vp.builtinJlc ? "嘉立创常规" : "板级规则";
            b->SetToolTip(wxString::Format(
                wxString::FromUTF8("钻孔 %.1f mil (%.3f mm) / 外径 %.1f mil (%.3f mm) · %s"),
                vp.hMm / 0.0254, vp.hMm, vp.dMm / 0.0254, vp.dMm, wxString::FromUTF8(tag)));
            b->Bind(wxEVT_BUTTON, [this, d = vp.dMm, h = vp.hMm](wxCommandEvent&) {
                sendPatch({{"via_diameter_mm", d}, {"via_drill_mm", h}});
            });
            m_viaTplBtns.push_back({b, vp.dMm, vp.hMm});
            m_viaTplSizer->Add(b, 1, wxEXPAND);
        }

        m_viaTplPanel->SetBackgroundColour(c.cardBg);
        m_viaTplPanel->Layout();
        m_viaTplPanel->Thaw();
    }

    void sendPatch(nlohmann::json aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        aPatch["target"] = "draw_preset";
        std::string err;
        m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err);
        nlohmann::json st;
        if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
            UpdateFromStateJson(st);
        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas())
            canvas->SetFocus();
    }

    LIXTEEN_WORKBENCH_HOST* m_host        = nullptr;
    KIWAY_PLAYER*           m_ownerPlayer = nullptr;
    bool                    m_dark        = true;
    bool                    m_syncing     = false;
    bool                    m_imperial    = false;
    std::string             m_lastLayerSig;
    std::string             m_lastNetsSig;
    std::vector<int>        m_layerIds;
    std::vector<int>        m_netCodes;
    std::vector<int>        m_viaNetCodes;

    wxPanel*                m_headerPanel    = nullptr;
    wxStaticText*           m_titleLbl       = nullptr;
    wxStaticText*           m_subLbl         = nullptr;
    MacToolbarButton*       m_exitBtn        = nullptr;
    wxScrolledWindow*       m_scroll         = nullptr;

    wxPanel*                m_shapeHolder    = nullptr;
    wxPanel*                m_copperHolder   = nullptr;
    wxPanel*                m_keepoutHolder  = nullptr;
    wxPanel*                m_viaHolder      = nullptr;
    wxPanel*                m_dynOnlyPanel   = nullptr;
    wxPanel*                m_staticOnlyPanel = nullptr;

    MacSegmentedControl*    m_shapeSeg       = nullptr;
    MacDropdownButton*      m_layerDd        = nullptr;
    MacDropdownButton*      m_copperNetDd    = nullptr;
    MacSegmentedControl*    m_thermalSeg     = nullptr;
    RoundedInputBox         m_clearanceInput;
    RoundedInputBox         m_priorityInput;
    wxCheckBox*             m_autoFillChk    = nullptr;
    wxCheckBox*             m_skipModalChk   = nullptr;
    wxCheckBox*             m_staticMaskChk  = nullptr;

    wxCheckBox*             m_koAllCuChk     = nullptr;
    wxCheckBox*             m_koZonesChk     = nullptr;
    wxCheckBox*             m_koTracksChk    = nullptr;
    wxCheckBox*             m_koViasChk      = nullptr;
    wxCheckBox*             m_koPadsChk      = nullptr;
    wxCheckBox*             m_koFpChk        = nullptr;
    std::vector<std::pair<std::string, MacToolbarButton*>> m_koPresetBtns;

    wxCheckBox*             m_viaLockNetChk  = nullptr;
    MacDropdownButton*      m_viaNetDd       = nullptr;
    wxPanel*                m_viaTplPanel    = nullptr;
    wxFlexGridSizer*        m_viaTplSizer    = nullptr;
    MacToolbarButton*       m_viaRulesBtn    = nullptr;
    RoundedInputBox         m_viaDInput;
    RoundedInputBox         m_viaHInput;
    MacSegmentedControl*    m_viaTypeSeg     = nullptr;
    double                  m_curViaD        = 0.5080;
    double                  m_curViaH        = 0.3048;
    std::string             m_lastViaPresetSig;
    std::vector<ViaPresetRow> m_viaPresets;
    struct ViaTplBtn { MacToolbarButton* btn; double d; double h; };
    std::vector<ViaTplBtn>  m_viaTplBtns;

    std::vector<wxPanel*>                m_holders;
    std::vector<InspectorSectionHeader*> m_secHeaders;
    std::vector<MacCardPanel*>           m_cards;
    std::vector<wxStaticText*>           m_mutedLabels;
    std::vector<MacSegmentedControl*>    m_segs;
    std::vector<MacDropdownButton*>      m_dropdowns;
    std::vector<MacToolbarButton*>       m_buttons;
    std::vector<wxCheckBox*>             m_checks;
    std::vector<RoundedInputBox>         m_inputs;
};

}  // namespace

LIXTEEN_DRAW_PRESET_INSPECTOR_PANEL* CreateDrawPresetInspectorPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer)
{
    return new DrawPresetInspectorPanelImpl(aParent, aHost, aOwnerPlayer);
}

}  // namespace lixteen::wb
