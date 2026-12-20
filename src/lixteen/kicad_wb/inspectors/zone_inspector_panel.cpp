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

class ZoneInspectorPanelImpl final : public LIXTEEN_ZONE_INSPECTOR_PANEL
{
public:
    ZoneInspectorPanelImpl(wxWindow* aParent,
                           LIXTEEN_WORKBENCH_HOST* aHost,
                           KIWAY_PLAYER* aOwnerPlayer,
                           std::function<void(bool)> aOnWantNative) :
            LIXTEEN_ZONE_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER),
            m_host(aHost),
            m_ownerPlayer(aOwnerPlayer),
            m_onWantNative(std::move(aOnWantNative))
    {
        SetName(wxS("LixteenSkipTheme"));
        m_dark = m_host ? m_host->IsDarkWorkbenchTheme() : (LixteenGetActiveThemeMode() == LIXTEEN_THEME_MODE::DARK);

        auto* root = new wxBoxSizer(wxVERTICAL);

        // Header bar
        m_headerPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_headerPanel->SetName(wxS("LixteenSkipTheme"));
        auto* hdrSz = new wxBoxSizer(wxHORIZONTAL);
        auto* tCol  = new wxBoxSizer(wxVERTICAL);
        m_titleLbl  = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("铜皮 / 覆铜属性"));
        m_subLbl    = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("直调铜层 · 冻结 · 自由修边"));
        tCol->Add(m_titleLbl, 0, wxEXPAND);
        tCol->Add(m_subLbl, 0, wxEXPAND | wxTOP, FromDIP(1));
        hdrSz->Add(tCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_nativeBtn = new MacToolbarButton(m_headerPanel, wxID_ANY, wxString::FromUTF8("全部原生属性"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_nativeBtn->SetMinHeightDip(22);
        m_nativeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_nativeMode = !m_nativeMode;
            m_nativeBtn->SetLabel(wxString::FromUTF8(m_nativeMode ? "返回极简卡" : "全部原生属性"));
            if (m_onWantNative) m_onWantNative(m_nativeMode);
        });
        hdrSz->Add(m_nativeBtn, 0, wxALIGN_CENTER_VERTICAL);

        auto* hdrOut = new wxBoxSizer(wxVERTICAL);
        hdrOut->Add(hdrSz, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(8));
        m_headerPanel->SetSizer(hdrOut);
        root->Add(m_headerPanel, 0, wxEXPAND);

        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
        m_scroll->SetName(wxS("LixteenSkipTheme"));
        m_scroll->SetScrollRate(0, FromDIP(14));
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        auto makeCard = [&](const char* title, wxBoxSizer*& outInner) {
            auto* card = new MacCardPanel(m_scroll, FromDIP(9));
            auto* hdr  = new InspectorSectionHeader(m_scroll, title, m_dark, true,
                [this, card](bool aExp) { ToggleInspectorSectionSmooth(m_scroll, this, card, aExp); },
                !m_secHeaders.empty());
            sSz->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
            sSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(3));
            m_secHeaders.push_back(hdr);
            m_cards.push_back(card);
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

        // Card 1: Quick Copper Actions (Allegro Edit Boundary / Slice / Dynamic<->Static / Local Refill)
        wxBoxSizer* actSz = nullptr;
        auto* actCard = makeCard("高频铜皮操控", actSz);
        auto* actGrid = new wxGridSizer(2, 2, FromDIP(5), FromDIP(5));
        auto addAct = [&](const char* lbl, const char* actKey) {
            auto* b = new MacToolbarButton(actCard, wxID_ANY, wxString::FromUTF8(lbl),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinHeightDip(25);
            b->Bind(wxEVT_BUTTON, [this, k = std::string(actKey)](wxCommandEvent&) {
                sendZonePatch({{"action", k}});
            });
            m_buttons.push_back(b);
            actGrid->Add(b, 1, wxEXPAND);
        };
        addAct("自由修边", "edit_boundary");
        addAct("一刀切分 Slice",   "slice");
        addAct("动态 ⇄ 静态互转",  "convert_static");
        addAct("局部重灌本块",     "refill_this");
        actSz->Add(actGrid, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        m_freezeChk = new wxCheckBox(actCard, wxID_ANY, wxString::FromUTF8("冻结填充（全板按 B 重铺时跳过本块）"));
        m_freezeChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            sendZonePatch({{"frozen", m_freezeChk->GetValue()}});
        });
        m_checks.push_back(m_freezeChk);
        actSz->Add(m_freezeChk, 0, wxEXPAND);

        // Card 2: Direct Multi-Copper Layer Selection (Solves KiCad's hidden Layer bug!)
        wxBoxSizer* laySz = nullptr;
        m_layersCard = makeCard("所在铜层 (直接勾选换层 · 免按 E 弹窗)", laySz);
        m_layersGrid = new wxFlexGridSizer(2, FromDIP(4), FromDIP(8));
        m_layersGrid->AddGrowableCol(0, 1);
        m_layersGrid->AddGrowableCol(1, 1);
        laySz->Add(m_layersGrid, 0, wxEXPAND);

        // Card 3: Core Copper Parameters (Net / Priority / Thermal / Clearance / Corner Smoothing)
        wxBoxSizer* prmSz = nullptr;
        auto* prmCard = makeCard("核心参数 (Net / Thermal / Priority)", prmSz);

        prmSz->Add(makeMuted(prmCard, "关联网络 (Net)"), 0, wxBOTTOM, FromDIP(3));
        m_netDd = new MacDropdownButton(prmCard, m_dark);
        m_netDd->SetOnChanged([this](int idx) {
            if (idx >= 0 && static_cast<size_t>(idx) < m_netCodes.size())
                sendZonePatch({{"net_code", m_netCodes[static_cast<size_t>(idx)]}});
        });
        m_dropdowns.push_back(m_netDd);
        prmSz->Add(m_netDd, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        prmSz->Add(makeMuted(prmCard, "焊盘连接方式 (Thermal Relief)"), 0, wxBOTTOM, FromDIP(3));
        m_thermalSeg = new MacSegmentedControl(prmCard, wxID_ANY, {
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
            sendZonePatch({{"pad_connection", idx}});
        });
        m_segs.push_back(m_thermalSeg);
        prmSz->Add(m_thermalSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        auto* cpRow = new wxBoxSizer(wxHORIZONTAL);
        auto* clrCol = new wxBoxSizer(wxVERTICAL);
        clrCol->Add(makeMuted(prmCard, "安全间距"), 0, wxBOTTOM, FromDIP(2));
        m_clrInput = MakeRoundedInput(prmCard, m_dark, "0.25", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_clrInput.ctrl->GetValue()), v) && v >= 0.05)
                sendZonePatch({{"clearance_mm", m_imperial ? (v * 0.0254) : v}});
        }, 42);
        m_inputs.push_back(m_clrInput);
        clrCol->Add(m_clrInput.shell, 0, wxEXPAND);
        cpRow->Add(clrCol, 1, wxEXPAND | wxRIGHT, FromDIP(6));

        auto* priCol = new wxBoxSizer(wxVERTICAL);
        priCol->Add(makeMuted(prmCard, "优先级"), 0, wxBOTTOM, FromDIP(2));
        m_priInput = MakeRoundedInput(prmCard, m_dark, "0", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_priInput.ctrl->GetValue()), v) && v >= 0.0)
                sendZonePatch({{"priority", static_cast<int>(std::lround(v))}});
        }, 36);
        m_inputs.push_back(m_priInput);
        priCol->Add(m_priInput.shell, 0, wxEXPAND);
        cpRow->Add(priCol, 1, wxEXPAND);
        prmSz->Add(cpRow, 0, wxEXPAND | wxBOTTOM, FromDIP(7));

        prmSz->Add(makeMuted(prmCard, "拐角平滑样式 (Corner Smoothing)"), 0, wxBOTTOM, FromDIP(3));
        m_smoothSeg = new MacSegmentedControl(prmCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("无"),     wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("斜角"),   wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("圆角"),   wxEmptyString},
        });
        m_smoothSeg->SetUseParentBg(true);
        m_smoothSeg->SetAccentHighlight(true);
        m_smoothSeg->SetSegmentMetricsDip(32, 24);
        m_smoothSeg->SetFlexibleWidth(true, 92);
        m_smoothSeg->SetOnChanged([this](int idx) {
            sendZonePatch({{"corner_smoothing", idx}});
        });
        m_segs.push_back(m_smoothSeg);
        prmSz->Add(m_smoothSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* rRow = new wxBoxSizer(wxHORIZONTAL);
        rRow->Add(makeMuted(prmCard, "拐角倒角半径"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_radInput = MakeRoundedInput(prmCard, m_dark, "0.50", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_radInput.ctrl->GetValue()), v) && v >= 0.0)
                sendZonePatch({{"corner_radius_mm", m_imperial ? (v * 0.0254) : v}});
        }, 48);
        m_inputs.push_back(m_radInput);
        rRow->Add(m_radInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        prmSz->Add(rRow, 0, wxEXPAND);

        sSz->AddSpacer(FromDIP(10));
        m_scroll->SetSizer(sSz);
        BindScrollWidthClamp(m_scroll);
        root->Add(m_scroll, 1, wxEXPAND);

        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void SetSubTabToGeneralIfNative() override
    {
        if (m_nativeMode)
        {
            m_nativeMode = false;
            if (m_nativeBtn) m_nativeBtn->SetLabel(wxString::FromUTF8("全部原生属性"));
        }
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.contains("zone") || !aState["zone"].is_object())
            return;
        const auto& z = aState["zone"];
        m_syncing     = true;
        m_imperial    = (aState.value("unit_system", std::string("mm")) == "mil");

        const bool isRule = z.value("is_rule_area", false);
        const std::string netName = z.value("net_name", std::string());
        bool layoutChanged = false;
        SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8(
            isRule ? "禁布区 / 规则区域 (Keepout)"
                   : ("动态覆铜 · " + (netName.empty() ? std::string("<无网络>") : netName))));
        SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8(
            z.value("frozen", false) ? "🔒 已冻结填充（按 B 跳过）" : "直调铜层 · 优先级 · 自由修边"));
        SetCheckBoxIfChanged(m_freezeChk, z.value("frozen", false));
        if (SetWindowShownIfChanged(m_freezeChk, !isRule)) layoutChanged = true;

        // Rebuild layer checkboxes only if layer set definition changed
        if (z.contains("copper_layers") && z["copper_layers"].is_array())
        {
            const std::string lsig = z["copper_layers"].dump();
            if (lsig != m_lastLayerSig)
            {
                m_lastLayerSig = lsig;
                wxWindowUpdateLocker lockLayers(m_layersCard);
                m_layersGrid->Clear(true);
                m_layerChecks.clear();
                const SequoiaInspectorColors c = GetSequoiaInspectorColors();
                for (const auto& ly : z["copper_layers"])
                {
                    const int lid = ly.value("id", 0);
                    const std::string nm = ly.value("name", std::string("Top"));
                    auto* ck = new wxCheckBox(m_layersCard, wxID_ANY, wxString::FromUTF8(nm));
                    ck->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
                    ck->SetForegroundColour(c.textPrimary);
                    ck->SetBackgroundColour(c.cardBg);
                    ck->SetValue(ly.value("checked", false));
                    ck->Bind(wxEVT_CHECKBOX, [this, lid, ck](wxCommandEvent&) {
                        sendZonePatch({{"toggle_layer_id", lid}, {"checked", ck->GetValue()}});
                    });
                    m_layersGrid->Add(ck, 1, wxEXPAND);
                    m_layerChecks.emplace_back(lid, ck);
                }
                m_layersCard->Layout();
                layoutChanged = true;
            }
            else
            {
                for (const auto& ly : z["copper_layers"])
                {
                    const int lid = ly.value("id", 0);
                    const bool on = ly.value("checked", false);
                    for (auto& [id, ck] : m_layerChecks)
                    {
                        if (id == lid && ck->GetValue() != on) ck->SetValue(on);
                    }
                }
            }
        }

        // Sync nets
        if (z.contains("board_nets") && z["board_nets"].is_array())
        {
            const std::string nsig = z["board_nets"].dump();
            if (nsig != m_lastNetsSig)
            {
                m_lastNetsSig = nsig;
                m_netDd->Clear();
                m_netCodes.clear();
                m_netDd->Append(wxString::FromUTF8("<无网络>"));
                m_netCodes.push_back(0);
                for (const auto& n : z["board_nets"])
                {
                    const int nc = n.value("code", 0);
                    const std::string nm = n.value("name", std::string());
                    if (nc <= 0 || nm.empty()) continue;
                    m_netDd->Append(wxString::FromUTF8(nm));
                    m_netCodes.push_back(nc);
                }
            }
            const int curNet = z.value("net_code", 0);
            int sel = 0;
            for (size_t i = 0; i < m_netCodes.size(); ++i)
            {
                if (m_netCodes[i] == curNet) { sel = static_cast<int>(i); break; }
            }
            m_netDd->SetSelection(sel);
        }

        auto setNum = [this](wxTextCtrl* c, double mm) {
            if (!c || wxWindow::FindFocus() == c) return;
            const std::string s = FormatCoordForUnit(mm, m_imperial) + (m_imperial ? " mil" : " mm");
            const wxString wxs = wxString::FromUTF8(s);
            if (c->GetValue() != wxs) c->ChangeValue(wxs);
        };

        m_thermalSeg->SetSelectedIndex(std::clamp(z.value("pad_connection", 1), 0, 3));
        setNum(m_clrInput.ctrl, z.value("clearance_mm", 0.25));
        if (m_priInput.ctrl && wxWindow::FindFocus() != m_priInput.ctrl)
        {
            const wxString ps = wxString::Format("%d", z.value("priority", 0));
            if (m_priInput.ctrl->GetValue() != ps) m_priInput.ctrl->ChangeValue(ps);
        }
        m_smoothSeg->SetSelectedIndex(std::clamp(z.value("corner_smoothing", 0), 0, 2));
        setNum(m_radInput.ctrl, z.value("corner_radius_mm", 0.5));

        if (SetWindowShownIfChanged(m_scroll, !m_nativeMode)) layoutChanged = true;
        m_syncing = false;
        if (layoutChanged)
        {
            RefreshSequoiaVerticalScroll(m_scroll);
            Layout();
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
        if (m_nativeBtn) { m_nativeBtn->SetBackgroundColour(c.chromeBg); m_nativeBtn->ApplyTheme(aDark); }
        for (auto* h : m_secHeaders) h->ApplyTheme(aDark);
        for (auto* card : m_cards) card->SetCardColours(c.cardBg, c.cardBorder);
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
        for (auto& [lid, ck] : m_layerChecks)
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
    void sendZonePatch(nlohmann::json aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        aPatch["target"] = "zone";
        std::string err;
        m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err);
        nlohmann::json st;
        if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
            UpdateFromStateJson(st);
        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas())
            canvas->SetFocus();
    }

    LIXTEEN_WORKBENCH_HOST*   m_host        = nullptr;
    KIWAY_PLAYER*             m_ownerPlayer = nullptr;
    std::function<void(bool)> m_onWantNative;
    bool                      m_dark        = true;
    bool                      m_syncing     = false;
    bool                      m_imperial    = false;
    bool                      m_nativeMode  = false;
    std::string               m_lastLayerSig;
    std::string               m_lastNetsSig;
    std::vector<int>          m_netCodes;

    wxPanel*                  m_headerPanel = nullptr;
    wxStaticText*             m_titleLbl    = nullptr;
    wxStaticText*             m_subLbl      = nullptr;
    MacToolbarButton*         m_nativeBtn   = nullptr;
    wxScrolledWindow*         m_scroll      = nullptr;
    wxCheckBox*               m_freezeChk   = nullptr;
    MacCardPanel*             m_layersCard  = nullptr;
    wxFlexGridSizer*          m_layersGrid  = nullptr;
    std::vector<std::pair<int, wxCheckBox*>> m_layerChecks;
    MacDropdownButton*        m_netDd       = nullptr;
    MacSegmentedControl*      m_thermalSeg  = nullptr;
    RoundedInputBox           m_clrInput;
    RoundedInputBox           m_priInput;
    MacSegmentedControl*      m_smoothSeg   = nullptr;
    RoundedInputBox           m_radInput;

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

LIXTEEN_ZONE_INSPECTOR_PANEL* CreateZoneInspectorPanel(
    wxWindow* aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    KIWAY_PLAYER* aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode)
{
    return new ZoneInspectorPanelImpl(aParent, aHost, aOwnerPlayer, std::move(aOnWantNativeMode));
}

}  // namespace lixteen::wb
