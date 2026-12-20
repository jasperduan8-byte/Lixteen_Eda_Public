#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"

#include <kiway.h>
#include <kiway_mail.h>

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{

class MeanderInspectorPanelImpl final : public LIXTEEN_MEANDER_INSPECTOR_PANEL
{
public:
    MeanderInspectorPanelImpl(wxWindow*               aParent,
                              LIXTEEN_WORKBENCH_HOST* aHost,
                              KIWAY_PLAYER*           aOwnerPlayer)
        : LIXTEEN_MEANDER_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                          wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(GetMacPalette(LixteenGetActiveThemeMode()).dark)
    {
        auto* root = new wxBoxSizer(wxVERTICAL);

        // Header strip
        m_headerPanel = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* hdrRow  = new wxBoxSizer(wxHORIZONTAL);
        auto* titleCol = new wxBoxSizer(wxVERTICAL);

        m_titleLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("蛇形等长规则"));
        m_titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 0.5));
        m_subLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("拖动绕线即时生效 · 1/2 调间距 · 3/4 调幅度"));
        m_subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
        titleCol->Add(m_titleLbl, 0, wxEXPAND);
        titleCol->Add(m_subLbl, 0, wxEXPAND | wxTOP, FromDIP(1));
        hdrRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL);

        m_exitBtn = new MacToolbarButton(m_headerPanel, wxID_ANY, wxString::FromUTF8("完成 Esc"),
                                         MacIconId::None, MacButtonVariant::QuickChip);
        m_exitBtn->SetMinHeightDip(24);
        m_exitBtn->SetSemanticTint(MacSemanticTint::Blue);
        m_exitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_host)
                m_host->RunEditorAction(FRAME_PCB_EDITOR, "common.Interactive.cancel", true);
        });
        hdrRow->Add(m_exitBtn, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(6));
        m_headerPanel->SetSizer(hdrRow);
        root->Add(m_headerPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        // Scrollable card body
        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxNO_BORDER | wxVSCROLL | wxCLIP_CHILDREN);
        m_scroll->SetScrollRate(0, FromDIP(12));
        auto* body = new wxBoxSizer(wxVERTICAL);

        auto makeCard = [&](const char* aTitle, wxBoxSizer*& aOutInner) -> MacCardPanel* {
            auto* card = new MacCardPanel(m_scroll, 10);
            m_cards.push_back(card);
            auto* outer = new wxBoxSizer(wxVERTICAL);
            auto* hd    = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(aTitle));
            hd->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
            m_cardHeaders.push_back(hd);
            outer->Add(hd, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
            aOutInner = new wxBoxSizer(wxVERTICAL);
            outer->Add(aOutInner, 1, wxEXPAND | wxALL, FromDIP(10));
            card->SetSizer(outer);
            body->Add(card, 0, wxEXPAND | wxTOP, FromDIP(8));
            return card;
        };

        auto addLabeledRow = [&](wxWindow* aParent, wxBoxSizer* aTarget, const char* aLbl, wxWindow* aCtrl,
                                 wxWindow* aExtraRight = nullptr) {
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            auto* lbl = MakeSequoiaFormLabel(aParent, aLbl, 66);
            m_formLabels.push_back(lbl);
            row->Add(lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            row->Add(aCtrl, 1, wxALIGN_CENTER_VERTICAL);
            if (aExtraRight)
                row->Add(aExtraRight, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(4));
            aTarget->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
        };

        // 1. Mode Card
        wxBoxSizer* modeBox = nullptr;
        auto* modeCard = makeCard("调谐模式（快捷切换）", modeBox);
        m_modeSeg = new MacSegmentedControl(modeCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("单线 (7)"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("差分 (8)"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("去偏 (9)"), wxEmptyString},
        });
        m_modeSeg->SetSelectedIndex(0);
        m_modeSeg->SetOnChanged([this](int aIdx) {
            if (m_syncing || !m_host) return;
            if (aIdx == 1)
                m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneDiffPair", true);
            else if (aIdx == 2)
                m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneDiffPairSkew", true);
            else
                m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.LengthTuner.TuneSingleTrack", true);
        });
        modeBox->Add(m_modeSeg, 0, wxEXPAND);

        // 2. Target Constraint Card
        wxBoxSizer* tgtBox = nullptr;
        auto* tgtCard = makeCard("长度 / 误差目标约束", tgtBox);

        m_targetSourceSeg = new MacSegmentedControl(tgtCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("自动规则 / xSignal"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("自定义目标值"), wxEmptyString},
        });
        m_targetSourceSeg->SetSelectedIndex(0);
        m_targetSourceSeg->SetOnChanged([this](int aIdx) {
            if (m_syncing) return;
            const bool custom = (aIdx == 1);
            syncTargetInputEnabled(custom);
            if (!custom)
            {
                sendMeanderPatch({{"unconstrained", true}});
            }
            else
            {
                double val = 25.0;
                if (m_targetLenInput.ctrl && ParseDoubleFlexible(SafeUtf8(m_targetLenInput.ctrl->GetValue()), val) && val > 0.05)
                {
                    commitTargetAndTolerance();
                }
                else
                {
                    if (m_targetLenInput.ctrl) m_targetLenInput.ctrl->SetValue(wxS("25.00"));
                    commitTargetAndTolerance();
                }
            }
        });
        tgtBox->Add(m_targetSourceSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        m_targetLenInput = MakeRoundedInput(tgtCard, m_dark, "如 25.00", [this]() {
            if (!m_syncing) commitTargetAndTolerance();
        }, 68, false, true);
        m_inputs.push_back(&m_targetLenInput);
        addLabeledRow(tgtCard, tgtBox, "目标值 (mm)", m_targetLenInput.shell);

        m_tolInput = MakeRoundedInput(tgtCard, m_dark, "如 0.10", [this]() {
            if (!m_syncing) commitTargetAndTolerance();
        }, 68, false, true);
        m_inputs.push_back(&m_tolInput);
        addLabeledRow(tgtCard, tgtBox, "允许误差 (±)", m_tolInput.shell);

        m_xsignalBtn = new MacToolbarButton(tgtCard, wxID_ANY, wxString::FromUTF8("打开等长组 / xSignal 规则..."),
                                            MacIconId::DesignRules, MacButtonVariant::Capsule);
        m_xsignalBtn->SetMinHeightDip(26);
        m_xsignalBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_host) m_host->OpenBoardSetupDialog("tuning_profiles");
        });
        tgtBox->Add(m_xsignalBtn, 0, wxEXPAND | wxTOP, FromDIP(2));

        // 3. Meander Geometry Rules Card
        wxBoxSizer* geomBox = nullptr;
        auto* geomCard = makeCard("蛇形波纹几何规则（实时生效）", geomBox);

        m_cornerSeg = new MacSegmentedControl(geomCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("圆弧"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("45°斜角"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("锯齿"), wxEmptyString},
        });
        m_cornerSeg->SetSelectedIndex(0);
        m_cornerSeg->SetOnChanged([this](int aIdx) {
            if (m_syncing) return;
            const char* cs = (aIdx == 1) ? "chamfer" : (aIdx == 2 ? "sawtooth" : "round");
            sendMeanderPatch({{"corner_style", cs}});
        });
        addLabeledRow(geomCard, geomBox, "拐角风格", m_cornerSeg);

        m_sideSeg = new MacSegmentedControl(geomCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("双侧对称"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("单侧绕线"), wxEmptyString},
        });
        m_sideSeg->SetSelectedIndex(0);
        m_sideSeg->SetOnChanged([this](int aIdx) {
            if (m_syncing) return;
            sendMeanderPatch({{"single_sided", aIdx == 1}});
        });
        addLabeledRow(geomCard, geomBox, "绕线方向", m_sideSeg);

        auto makeStepper = [&](wxWindow* aParent, std::function<void(int)> aOnStep) -> wxPanel* {
            auto* p   = new wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            auto* dec = new MacToolbarButton(p, wxID_ANY, wxS("-"), MacIconId::None, MacButtonVariant::QuickChip);
            auto* inc = new MacToolbarButton(p, wxID_ANY, wxS("+"), MacIconId::None, MacButtonVariant::QuickChip);
            dec->SetMinHeightDip(24);
            inc->SetMinHeightDip(24);
            dec->SetMinSize(FromDIP(wxSize(24, 24)));
            inc->SetMinSize(FromDIP(wxSize(24, 24)));
            dec->Bind(wxEVT_BUTTON, [aOnStep](wxCommandEvent&) { aOnStep(-1); });
            inc->Bind(wxEVT_BUTTON, [aOnStep](wxCommandEvent&) { aOnStep(+1); });
            m_stepBtns.push_back(dec);
            m_stepBtns.push_back(inc);
            m_stepPanels.push_back(p);
            row->Add(dec, 0, wxRIGHT, FromDIP(2));
            row->Add(inc, 0);
            p->SetSizer(row);
            return p;
        };

        m_maxAmpInput = MakeRoundedInput(geomCard, m_dark, "3.00", [this]() {
            commitNumericField(m_maxAmpInput, "max_amp_mm", 0.10, 50.0);
        }, 56, false, true);
        m_inputs.push_back(&m_maxAmpInput);
        addLabeledRow(geomCard, geomBox, "最大幅度 (mm)", m_maxAmpInput.shell,
                      makeStepper(geomCard, [this](int aDir) { bumpField(m_maxAmpInput, "max_amp_mm", aDir * m_stepMm, 0.10, 50.0); }));

        m_minAmpInput = MakeRoundedInput(geomCard, m_dark, "0.60", [this]() {
            commitNumericField(m_minAmpInput, "min_amp_mm", 0.05, 50.0);
        }, 56, false, true);
        m_inputs.push_back(&m_minAmpInput);
        addLabeledRow(geomCard, geomBox, "最小幅度 (mm)", m_minAmpInput.shell,
                      makeStepper(geomCard, [this](int aDir) { bumpField(m_minAmpInput, "min_amp_mm", aDir * m_stepMm, 0.05, 50.0); }));

        m_spacingInput = MakeRoundedInput(geomCard, m_dark, "0.80", [this]() {
            commitNumericField(m_spacingInput, "spacing_mm", 0.05, 20.0);
        }, 56, false, true);
        m_inputs.push_back(&m_spacingInput);
        addLabeledRow(geomCard, geomBox, "波纹间距 (mm)", m_spacingInput.shell,
                      makeStepper(geomCard, [this](int aDir) { bumpField(m_spacingInput, "spacing_mm", aDir * m_stepMm, 0.05, 20.0); }));

        m_stepInput = MakeRoundedInput(geomCard, m_dark, "0.10", [this]() {
            double v = 0.10;
            if (m_stepInput.ctrl && ParseDoubleFlexible(SafeUtf8(m_stepInput.ctrl->GetValue()), v))
            {
                m_stepMm = std::clamp(v, 0.01, 5.0);
                sendMeanderPatch({{"step_mm", m_stepMm}});
            }
        }, 56, false, true);
        m_inputs.push_back(&m_stepInput);
        addLabeledRow(geomCard, geomBox, "调整步进 (mm)", m_stepInput.shell);

        m_radiusPctInput = MakeRoundedInput(geomCard, m_dark, "80", [this]() {
            double v = 80.0;
            if (m_radiusPctInput.ctrl && ParseDoubleFlexible(SafeUtf8(m_radiusPctInput.ctrl->GetValue()), v))
                sendMeanderPatch({{"radius_pct", std::clamp(static_cast<int>(std::lround(v)), 10, 100)}});
        }, 56, false, true);
        m_inputs.push_back(&m_radiusPctInput);
        addLabeledRow(geomCard, geomBox, "圆角比例 (%)", m_radiusPctInput.shell);

        m_scroll->SetSizer(body);
        root->Add(m_scroll, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.contains("meander") || !aState["meander"].is_object())
            return;

        const auto& m = aState["meander"];
        m_syncing = true;

        m_mode = m.value("mode", std::string("single"));
        if (m_modeSeg)
        {
            const int idx = (m_mode == "diff") ? 1 : (m_mode == "skew" ? 2 : 0);
            m_modeSeg->SetSelectedIndex(idx);
        }

        const bool isSel = m.value("is_selected_item", false);
        const std::string netName = m.value("net_name", std::string());
        SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8(isSel ? "蛇形等长波纹属性" : "蛇形等长规则"));
        if (m_subLbl)
        {
            const std::string sub = netName.empty()
                                        ? "拖动绕线即时生效 · 1/2 调间距 · 3/4 调幅度"
                                        : ("当前网络：" + netName + " · 1/2 间距 · 3/4 幅度");
            SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8(sub));
        }

        const bool uncon = m.value("unconstrained", true);
        if (m_targetSourceSeg)
            m_targetSourceSeg->SetSelectedIndex(uncon ? 0 : 1);
        syncTargetInputEnabled(!uncon);

        auto setTextIfNotFocused = [](RoundedInputBox& aBox, const std::string& aVal) {
            if (!aBox.ctrl || wxWindow::FindFocus() == aBox.ctrl) return;
            const wxString w = wxString::FromUTF8(aVal);
            if (aBox.ctrl->GetValue() != w)
                aBox.ctrl->ChangeValue(w);
        };

        auto fmt2 = [](double v) -> std::string {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%.2f", v);
            return std::string(buf);
        };

        const double tgtMm = m.value("target_length_mm", 0.0);
        const double tolMm = m.value("tolerance_mm", 0.10);
        setTextIfNotFocused(m_targetLenInput, uncon ? std::string("自动") : fmt2(tgtMm));
        setTextIfNotFocused(m_tolInput, fmt2(tolMm));

        const std::string cs = m.value("corner_style", std::string("round"));
        if (m_cornerSeg)
        {
            const int ci = (cs == "chamfer") ? 1 : (cs == "sawtooth" ? 2 : 0);
            m_cornerSeg->SetSelectedIndex(ci);
        }
        if (m_sideSeg)
            m_sideSeg->SetSelectedIndex(m.value("single_sided", false) ? 1 : 0);

        m_stepMm = std::clamp(m.value("step_mm", 0.10), 0.01, 5.0);
        setTextIfNotFocused(m_maxAmpInput, fmt2(m.value("max_amp_mm", 3.0)));
        setTextIfNotFocused(m_minAmpInput, fmt2(m.value("min_amp_mm", 0.6)));
        setTextIfNotFocused(m_spacingInput, fmt2(m.value("spacing_mm", 0.8)));
        setTextIfNotFocused(m_stepInput, fmt2(m_stepMm));
        setTextIfNotFocused(m_radiusPctInput, std::to_string(m.value("radius_pct", 80)));

        m_syncing = false;
    }

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const MacThemePalette        pal = GetMacPalette(LixteenGetActiveThemeMode());
        const SequoiaInspectorColors c   = GetSequoiaInspectorColors();

        SetBackgroundColour(pal.chromeBg);
        if (m_headerPanel) m_headerPanel->SetBackgroundColour(pal.chromeBg);
        if (m_titleLbl)
        {
            m_titleLbl->SetBackgroundColour(pal.chromeBg);
            m_titleLbl->SetForegroundColour(c.textPrimary);
        }
        if (m_subLbl)
        {
            m_subLbl->SetBackgroundColour(pal.chromeBg);
            m_subLbl->SetForegroundColour(c.textSecondary);
        }
        if (m_scroll) m_scroll->SetBackgroundColour(pal.chromeBg);

        for (MacCardPanel* card : m_cards)
            if (card) card->SetCardColours(c.cardBg, c.cardBorder);
        for (wxStaticText* hd : m_cardHeaders)
        {
            if (!hd) continue;
            hd->SetBackgroundColour(c.cardBg);
            hd->SetForegroundColour(c.textPrimary);
        }
        for (wxStaticText* lbl : m_formLabels)
            RefreshSequoiaFormLabelFont(lbl, c.cardBg, c.textSecondary, 66);
        for (wxPanel* p : m_stepPanels)
            if (p) p->SetBackgroundColour(c.cardBg);
        for (RoundedInputBox* inp : m_inputs)
            if (inp) ApplyRoundedInputTheme(*inp, aDark);

        if (m_modeSeg) m_modeSeg->ApplyTheme(aDark);
        if (m_targetSourceSeg) m_targetSourceSeg->ApplyTheme(aDark);
        if (m_cornerSeg) m_cornerSeg->ApplyTheme(aDark);
        if (m_sideSeg) m_sideSeg->ApplyTheme(aDark);
        if (m_exitBtn) m_exitBtn->ApplyTheme(aDark);
        if (m_xsignalBtn) m_xsignalBtn->ApplyTheme(aDark);
        for (MacToolbarButton* b : m_stepBtns)
            if (b) b->ApplyTheme(aDark);

        Refresh(false);
    }

private:
    void syncTargetInputEnabled(bool aCustom)
    {
        if (m_targetLenInput.ctrl) m_targetLenInput.ctrl->Enable(aCustom);
        if (m_tolInput.ctrl) m_tolInput.ctrl->Enable(aCustom);
    }

    void commitTargetAndTolerance()
    {
        double tgt = 0.0;
        double tol = 0.10;
        if (!m_targetLenInput.ctrl || !ParseDoubleFlexible(SafeUtf8(m_targetLenInput.ctrl->GetValue()), tgt))
            return;
        if (m_tolInput.ctrl)
            ParseDoubleFlexible(SafeUtf8(m_tolInput.ctrl->GetValue()), tol);
        sendMeanderPatch({
            {"unconstrained", false},
            {"target_length_mm", std::max(0.1, tgt)},
            {"tolerance_mm", std::clamp(tol, 0.01, 20.0)},
        });
    }

    void commitNumericField(RoundedInputBox& aBox, const char* aKey, double aMin, double aMax)
    {
        if (m_syncing || !aBox.ctrl) return;
        double v = 0.0;
        if (ParseDoubleFlexible(SafeUtf8(aBox.ctrl->GetValue()), v))
        {
            v = std::clamp(v, aMin, aMax);
            sendMeanderPatch({{aKey, v}});
        }
    }

    void bumpField(RoundedInputBox& aBox, const char* aKey, double aDelta, double aMin, double aMax)
    {
        if (!aBox.ctrl) return;
        double v = aMin;
        ParseDoubleFlexible(SafeUtf8(aBox.ctrl->GetValue()), v);
        v = std::clamp(v + aDelta, aMin, aMax);
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "%.2f", v);
        aBox.ctrl->ChangeValue(wxString::FromUTF8(buf));
        sendMeanderPatch({{aKey, v}});
    }

    void sendMeanderPatch(nlohmann::json aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        aPatch["mode"] = m_mode;
        std::string payload = "LIXTEEN_SET_MEANDER_RULES:" + aPatch.dump();
        m_ownerPlayer->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, m_ownerPlayer);

        nlohmann::json st;
        if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
            UpdateFromStateJson(st);
        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas())
            canvas->SetFocus();
    }

    LIXTEEN_WORKBENCH_HOST*       m_host            = nullptr;
    KIWAY_PLAYER*                 m_ownerPlayer     = nullptr;
    bool                          m_dark            = true;
    bool                          m_syncing         = false;
    std::string                   m_mode            = "single";
    double                        m_stepMm          = 0.10;
    wxPanel*                      m_headerPanel     = nullptr;
    wxStaticText*                 m_titleLbl        = nullptr;
    wxStaticText*                 m_subLbl          = nullptr;
    MacToolbarButton*             m_exitBtn         = nullptr;
    wxScrolledWindow*             m_scroll          = nullptr;
    MacSegmentedControl*          m_modeSeg         = nullptr;
    MacSegmentedControl*          m_targetSourceSeg = nullptr;
    MacSegmentedControl*          m_cornerSeg       = nullptr;
    MacSegmentedControl*          m_sideSeg         = nullptr;
    MacToolbarButton*             m_xsignalBtn      = nullptr;
    RoundedInputBox               m_targetLenInput;
    RoundedInputBox               m_tolInput;
    RoundedInputBox               m_maxAmpInput;
    RoundedInputBox               m_minAmpInput;
    RoundedInputBox               m_spacingInput;
    RoundedInputBox               m_stepInput;
    RoundedInputBox               m_radiusPctInput;
    std::vector<MacCardPanel*>    m_cards;
    std::vector<wxStaticText*>    m_cardHeaders;
    std::vector<wxStaticText*>    m_formLabels;
    std::vector<wxPanel*>         m_stepPanels;
    std::vector<MacToolbarButton*> m_stepBtns;
    std::vector<RoundedInputBox*> m_inputs;
};

}  // namespace

LIXTEEN_MEANDER_INSPECTOR_PANEL* CreateMeanderInspectorPanel(
    wxWindow*               aParent,
    LIXTEEN_WORKBENCH_HOST* aHost,
    KIWAY_PLAYER*           aOwnerPlayer)
{
    return new MeanderInspectorPanelImpl(aParent, aHost, aOwnerPlayer);
}

}  // namespace lixteen::wb
