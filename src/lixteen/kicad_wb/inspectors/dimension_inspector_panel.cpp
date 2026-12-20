#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{
class DimensionInspectorPanelImpl final : public LIXTEEN_DIMENSION_INSPECTOR_PANEL
{
public:
    DimensionInspectorPanelImpl(wxWindow*                 aParent,
                                      LIXTEEN_WORKBENCH_HOST*   aHost,
                                      KIWAY_PLAYER*             aOwnerPlayer,
                                      std::function<void(bool)> aOnWantNative)
        : LIXTEEN_DIMENSION_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
        , m_onWantNative(std::move(aOnWantNative))
    {
        SetName(wxS("LixteenSkipTheme"));
        auto* root = new wxBoxSizer(wxVERTICAL);

        // Header strip
        m_headerPanel = new wxPanel(this, wxID_ANY);
        auto* hdrSz   = new wxBoxSizer(wxVERTICAL);

        auto* topRow = new wxBoxSizer(wxHORIZONTAL);
        m_titleLbl   = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("尺寸标注"),
                                        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_titleLbl->SetMinSize(wxSize(0, -1));
        m_titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.5));
        m_subLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("线性尺寸"),
                                    wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_subLbl->SetMinSize(wxSize(0, -1));
        m_subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
        topRow->Add(m_titleLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        topRow->Add(m_subLbl, 1, wxALIGN_CENTER_VERTICAL);
        hdrSz->Add(topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        m_tabSeg = new MacSegmentedControl(m_headerPanel, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("尺寸设置"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("全部属性"), wxEmptyString},
        });
        m_tabSeg->SetUseParentBg(true);
        m_tabSeg->SetSegmentMetricsDip(48, 24);
        m_tabSeg->SetFlexibleWidth(true, 96);
        m_tabSeg->SetOnChanged([this](int aIdx) {
            const bool wantNative = (aIdx == 1);
            if (m_scroll) m_scroll->Show(!wantNative);
            Layout();
            if (m_onWantNative) m_onWantNative(wantNative);
        });
        hdrSz->Add(m_tabSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(6));
        m_headerPanel->SetSizer(hdrSz);
        root->Add(m_headerPanel, 0, wxEXPAND);

        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
        m_scroll->SetScrollRate(0, FromDIP(14));
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        auto addLabel = [&](wxWindow* p, const char* txt, int w = 52) -> wxStaticText* {
            auto* st = new wxStaticText(p, wxID_ANY, wxString::FromUTF8(txt),
                                        wxDefaultPosition, FromDIP(wxSize(LixteenScaleUiDip(w), -1)),
                                        wxALIGN_RIGHT | wxST_NO_AUTORESIZE);
            st->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            m_formLabels.push_back(st);
            return st;
        };

        auto addCard = [&](const char* title, wxBoxSizer*& outInner) -> MacCardPanel* {
            auto* card = new MacCardPanel(m_scroll, 10);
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

        // Card 1: 单位与显示格式 (including prominent Show/Hide Units toggle!)
        wxBoxSizer* uSz = nullptr;
        auto* uCard = addCard("单位与显示格式", uSz);

        auto* fmtRow = new wxBoxSizer(wxHORIZONTAL);
        fmtRow->Add(addLabel(uCard, "显示单位"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_unitsFmtSeg = new MacSegmentedControl(uCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("不带单位"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("带单位"),   wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("括号单位"), wxEmptyString},
        });
        m_unitsFmtSeg->SetUseParentBg(true);
        m_unitsFmtSeg->SetSegmentMetricsDip(40, 24);
        m_unitsFmtSeg->SetFlexibleWidth(true, 88);
        m_unitsFmtSeg->SetOnChanged([this](int aIdx) {
            const char* fmt = (aIdx == 0) ? "none" : (aIdx == 2 ? "paren" : "bare");
            commitDimPatch({{"units_format", fmt}});
        });
        m_segs.push_back(m_unitsFmtSeg);
        fmtRow->Add(m_unitsFmtSeg, 1, wxALIGN_CENTER_VERTICAL);
        uSz->Add(fmtRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* umRow = new wxBoxSizer(wxHORIZONTAL);
        umRow->Add(addLabel(uCard, "单位制"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_unitsModeSeg = new MacSegmentedControl(uCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("自动"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("mm"),  wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("mil"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("in"),  wxEmptyString},
        });
        m_unitsModeSeg->SetUseParentBg(true);
        m_unitsModeSeg->SetSegmentMetricsDip(32, 24);
        m_unitsModeSeg->SetFlexibleWidth(true, 88);
        m_unitsModeSeg->SetOnChanged([this](int aIdx) {
            const char* mode = (aIdx == 1) ? "mm" : (aIdx == 2 ? "mil" : (aIdx == 3 ? "inch" : "auto"));
            commitDimPatch({{"units_mode", mode}});
        });
        m_segs.push_back(m_unitsModeSeg);
        umRow->Add(m_unitsModeSeg, 1, wxALIGN_CENTER_VERTICAL);
        uSz->Add(umRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* precRow = new wxBoxSizer(wxHORIZONTAL);
        precRow->Add(addLabel(uCard, "小数位数"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_precSeg = new MacSegmentedControl(uCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("0"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("1"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("2"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("3"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("4"), wxEmptyString},
        });
        m_precSeg->SetUseParentBg(true);
        m_precSeg->SetSegmentMetricsDip(26, 24);
        m_precSeg->SetFlexibleWidth(true, 88);
        m_precSeg->SetOnChanged([this](int aIdx) {
            commitDimPatch({{"precision", aIdx}});
        });
        m_segs.push_back(m_precSeg);
        precRow->Add(m_precSeg, 1, wxALIGN_CENTER_VERTICAL);
        uSz->Add(precRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* zeroRow = new wxBoxSizer(wxHORIZONTAL);
        zeroRow->AddSpacer(FromDIP(62));
        m_suppressZeroChk = new wxCheckBox(uCard, wxID_ANY, wxString::FromUTF8("去除末尾多余零 (如 1.50 → 1.5)"));
        m_suppressZeroChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            commitDimPatch({{"suppress_zeroes", m_suppressZeroChk->GetValue()}});
        });
        m_checks.push_back(m_suppressZeroChk);
        zeroRow->Add(m_suppressZeroChk, 1, wxALIGN_CENTER_VERTICAL);
        uSz->Add(zeroRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* psRow = new wxBoxSizer(wxHORIZONTAL);
        psRow->Add(addLabel(uCard, "前缀/后缀"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_prefixInput = MakeRoundedInput(uCard, m_dark, "前缀 (如 Ø)", [this]() {
            commitDimPatch({{"prefix", SafeUtf8(m_prefixInput.ctrl->GetValue())}});
        }, 52);
        m_suffixInput = MakeRoundedInput(uCard, m_dark, "后缀", [this]() {
            commitDimPatch({{"suffix", SafeUtf8(m_suffixInput.ctrl->GetValue())}});
        }, 52);
        m_inputs.push_back(m_prefixInput);
        m_inputs.push_back(m_suffixInput);
        psRow->Add(m_prefixInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        psRow->Add(m_suffixInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        uSz->Add(psRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* ovChkRow = new wxBoxSizer(wxHORIZONTAL);
        ovChkRow->AddSpacer(FromDIP(62));
        m_overrideChk = new wxCheckBox(uCard, wxID_ANY, wxString::FromUTF8("自定义覆写标注文字"));
        m_overrideChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            commitDimPatch({{"override_enabled", m_overrideChk->GetValue()},
                            {"override_text", SafeUtf8(m_overrideInput.ctrl->GetValue())}});
        });
        m_checks.push_back(m_overrideChk);
        ovChkRow->Add(m_overrideChk, 1, wxALIGN_CENTER_VERTICAL);
        uSz->Add(ovChkRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

        auto* ovRow = new wxBoxSizer(wxHORIZONTAL);
        ovRow->Add(addLabel(uCard, "覆写内容"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_overrideInput = MakeRoundedInput(uCard, m_dark, "留空则按实测值显示", [this]() {
            const std::string t = SafeUtf8(m_overrideInput.ctrl->GetValue());
            commitDimPatch({{"override_enabled", !t.empty() || m_overrideChk->GetValue()},
                            {"override_text", t}});
        });
        m_inputs.push_back(m_overrideInput);
        ovRow->Add(m_overrideInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        uSz->Add(ovRow, 0, wxEXPAND);

        // Card 2: 外观与图层
        wxBoxSizer* aSz = nullptr;
        auto* aCard = addCard("外观、线宽与图层", aSz);

        auto* layRow = new wxBoxSizer(wxHORIZONTAL);
        layRow->Add(addLabel(aCard, "所在图层"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_layerChoice = new MacDropdownButton(aCard, m_dark, 24);
        m_layerChoice->SetOptions({
            {wxS("User.Drawings"), wxColour(100, 149, 237)},
            {wxS("User.Comments"), wxColour(122, 162, 198)},
            {wxS("T.Silk"),        wxColour(216, 174, 48)},
            {wxS("B.Silk"),        wxColour(176, 118, 214)},
            {wxS("T.Fab"),         wxColour(156, 163, 175)},
            {wxS("B.Fab"),         wxColour(120, 130, 145)},
            {wxS("Edge.Cuts"),     wxColour(234, 179, 8)},
        });
        m_layerChoice->SetOnChanged([this](int) {
            const wxString sel = m_layerChoice->GetStringSelection();
            if (!sel.IsEmpty())
                commitDimPatch({{"layer", SafeUtf8(sel)}});
        });
        layRow->Add(m_layerChoice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_lockIcon = new MiniVectorToggleIcon(aCard, MiniVectorToggleIcon::Kind::Lock, m_dark, false,
                                              "锁定 / 解锁尺寸标注",
                                              [this](bool aLk) { commitDimPatch({{"locked", aLk}}); });
        layRow->Add(m_lockIcon, 0, wxALIGN_CENTER_VERTICAL);
        aSz->Add(layRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* lwRow = new wxBoxSizer(wxHORIZONTAL);
        lwRow->Add(addLabel(aCard, "线宽/箭头"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_lineWInput = MakeRoundedInput(aCard, m_dark, "线宽 mm", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_lineWInput.ctrl->GetValue()), v) && v > 0.0)
                commitDimPatch({{"line_thickness_mm", v}});
        }, 36, false, true);
        m_arrowInput = MakeRoundedInput(aCard, m_dark, "箭头 mm", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_arrowInput.ctrl->GetValue()), v) && v > 0.0)
                commitDimPatch({{"arrow_length_mm", v}});
        }, 36, false, true);
        m_inputs.push_back(m_lineWInput);
        m_inputs.push_back(m_arrowInput);
        lwRow->Add(m_lineWInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        lwRow->Add(m_arrowInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        aSz->Add(lwRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* thRow = new wxBoxSizer(wxHORIZONTAL);
        thRow->Add(addLabel(aCard, "字高/字宽"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_textHInput = MakeRoundedInput(aCard, m_dark, "字高 mm", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_textHInput.ctrl->GetValue()), v) && v > 0.0)
                commitDimPatch({{"text_height_mm", v}});
        }, 36, false, true);
        m_textWInput = MakeRoundedInput(aCard, m_dark, "线粗 mm", [this]() {
            double v = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_textWInput.ctrl->GetValue()), v) && v > 0.0)
                commitDimPatch({{"text_thickness_mm", v}});
        }, 36, false, true);
        m_inputs.push_back(m_textHInput);
        m_inputs.push_back(m_textWInput);
        thRow->Add(m_textHInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        thRow->Add(m_textWInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        aSz->Add(thRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* tpRow = new wxBoxSizer(wxHORIZONTAL);
        tpRow->Add(addLabel(aCard, "文字位置"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_textPosSeg = new MacSegmentedControl(aCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("线外"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("线内"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("手动"), wxEmptyString},
        });
        m_textPosSeg->SetUseParentBg(true);
        m_textPosSeg->SetSegmentMetricsDip(36, 24);
        m_textPosSeg->SetFlexibleWidth(true, 88);
        m_textPosSeg->SetOnChanged([this](int aIdx) {
            const char* tp = (aIdx == 1) ? "inline" : (aIdx == 2 ? "manual" : "outside");
            commitDimPatch({{"text_position", tp}});
        });
        m_segs.push_back(m_textPosSeg);
        tpRow->Add(m_textPosSeg, 1, wxALIGN_CENTER_VERTICAL);
        aSz->Add(tpRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* alRow = new wxBoxSizer(wxHORIZONTAL);
        alRow->AddSpacer(FromDIP(62));
        m_keepAlignedChk = new wxCheckBox(aCard, wxID_ANY, wxString::FromUTF8("文字自动与标注线保持对齐"));
        m_keepAlignedChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            commitDimPatch({{"keep_aligned", m_keepAlignedChk->GetValue()}});
        });
        m_checks.push_back(m_keepAlignedChk);
        alRow->Add(m_keepAlignedChk, 1, wxALIGN_CENTER_VERTICAL);
        aSz->Add(alRow, 0, wxEXPAND);

        sSz->AddSpacer(FromDIP(10));
        m_scroll->SetSizer(sSz);
        BindScrollWidthClamp(m_scroll);
        root->Add(m_scroll, 1, wxEXPAND);

        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void SetSubTabToGeneralIfNative() override
    {
        if (m_tabSeg && m_tabSeg->GetSelectedIndex() == 1)
        {
            m_tabSeg->SetSelectedIndex(0);
            if (m_scroll) m_scroll->Show(true);
        }
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.contains("dim") || !aState["dim"].is_object()) return;
        const auto& d = aState["dim"];
        m_syncing = true;

        const std::string kind = d.value("kind", std::string("尺寸标注"));
        const std::string shown = d.value("text", std::string());
        SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8(shown.empty() ? kind : shown));
        SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8(kind));

        const std::string ufmt = d.value("units_format", std::string("bare"));
        m_unitsFmtSeg->SetSelectedIndex(ufmt == "none" ? 0 : (ufmt == "paren" ? 2 : 1));

        const std::string um = d.value("units_mode", std::string("auto"));
        m_unitsModeSeg->SetSelectedIndex(um == "mm" ? 1 : (um == "mil" ? 2 : (um == "inch" ? 3 : 0)));

        m_precSeg->SetSelectedIndex(std::clamp(d.value("precision", 2), 0, 4));
        SetCheckBoxIfChanged(m_suppressZeroChk, d.value("suppress_zeroes", true));

        auto setTextIfUnfocused = [](wxTextCtrl* c, const std::string& v) {
            if (!c || wxWindow::FindFocus() == c) return;
            const wxString wxv = wxString::FromUTF8(v);
            if (c->GetValue() != wxv) c->ChangeValue(wxv);
        };
        setTextIfUnfocused(m_prefixInput.ctrl, d.value("prefix", std::string()));
        setTextIfUnfocused(m_suffixInput.ctrl, d.value("suffix", std::string()));
        SetCheckBoxIfChanged(m_overrideChk, d.value("override_enabled", false));
        setTextIfUnfocused(m_overrideInput.ctrl, d.value("override_text", std::string()));

        const std::string lay = d.value("layer", std::string("User.Drawings"));
        int lidx = m_layerChoice->FindString(wxString::FromUTF8(lay));
        if (lidx == wxNOT_FOUND)
        {
            lidx = m_layerChoice->Append(wxString::FromUTF8(lay));
        }
        m_layerChoice->SetSelection(lidx);
        m_lockIcon->SetActive(d.value("locked", false));

        setTextIfUnfocused(m_lineWInput.ctrl, FormatCoordForUnit(d.value("line_thickness_mm", 0.15), false));
        setTextIfUnfocused(m_arrowInput.ctrl, FormatCoordForUnit(d.value("arrow_length_mm", 1.27), false));
        setTextIfUnfocused(m_textHInput.ctrl, FormatCoordForUnit(d.value("text_height_mm", 1.0), false));
        setTextIfUnfocused(m_textWInput.ctrl, FormatCoordForUnit(d.value("text_thickness_mm", 0.15), false));

        const std::string tp = d.value("text_position", std::string("outside"));
        m_textPosSeg->SetSelectedIndex(tp == "inline" ? 1 : (tp == "manual" ? 2 : 0));
        SetCheckBoxIfChanged(m_keepAlignedChk, d.value("keep_aligned", true));

        m_syncing = false;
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
            m_titleLbl->SetBackgroundColour(c.chromeBg);
            m_titleLbl->SetForegroundColour(c.textPrimary);
        }
        if (m_subLbl)
        {
            m_subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            m_subLbl->SetBackgroundColour(c.chromeBg);
            m_subLbl->SetForegroundColour(c.textSecondary);
        }
        if (m_tabSeg)
        {
            m_tabSeg->SetBackgroundColour(c.chromeBg);
            m_tabSeg->ApplyTheme(aDark);
        }
        for (auto* h : m_secHeaders) h->ApplyTheme(aDark);
        for (auto* card : m_cards) card->SetCardColours(c.cardBg, c.cardBorder);
        for (auto* l : m_formLabels) RefreshSequoiaFormLabelFont(l, c.cardBg, c.textSecondary, 52);
        for (auto* s : m_segs)
        {
            s->SetBackgroundColour(c.cardBg);
            s->ApplyTheme(aDark);
        }
        for (auto* ck : m_checks)
        {
            ck->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            ck->SetBackgroundColour(c.cardBg);
            ck->SetForegroundColour(c.textPrimary);
        }
        for (auto& inp : m_inputs) ApplyRoundedInputTheme(inp, aDark);
        if (m_lockIcon) m_lockIcon->ApplyTheme(aDark);
        if (m_layerChoice) m_layerChoice->ApplyTheme(aDark);
        SyncScrollWidthClamp(m_scroll);
        Refresh(false);
    }

private:
    void commitDimPatch(nlohmann::json aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        aPatch["target"] = "dimension";
        std::string err;
        if (m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err))
        {
            nlohmann::json st;
            if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
                UpdateFromStateJson(st);
        }
    }

    LIXTEEN_WORKBENCH_HOST*       m_host            = nullptr;
    KIWAY_PLAYER*                 m_ownerPlayer     = nullptr;
    bool                          m_dark            = true;
    bool                          m_syncing         = false;
    std::function<void(bool)>     m_onWantNative;
    wxPanel*                      m_headerPanel     = nullptr;
    wxStaticText*                 m_titleLbl        = nullptr;
    wxStaticText*                 m_subLbl          = nullptr;
    MacSegmentedControl*          m_tabSeg          = nullptr;
    wxScrolledWindow*             m_scroll          = nullptr;
    MacSegmentedControl*          m_unitsFmtSeg     = nullptr;
    MacSegmentedControl*          m_unitsModeSeg    = nullptr;
    MacSegmentedControl*          m_precSeg         = nullptr;
    wxCheckBox*                   m_suppressZeroChk = nullptr;
    RoundedInput                  m_prefixInput;
    RoundedInput                  m_suffixInput;
    wxCheckBox*                   m_overrideChk     = nullptr;
    RoundedInput                  m_overrideInput;
    MacDropdownButton*            m_layerChoice     = nullptr;
    MiniVectorToggleIcon*         m_lockIcon        = nullptr;
    RoundedInput                  m_lineWInput;
    RoundedInput                  m_arrowInput;
    RoundedInput                  m_textHInput;
    RoundedInput                  m_textWInput;
    MacSegmentedControl*          m_textPosSeg      = nullptr;
    wxCheckBox*                   m_keepAlignedChk  = nullptr;
    std::vector<InspectorSectionHeader*> m_secHeaders;
    std::vector<MacCardPanel*>    m_cards;
    std::vector<wxStaticText*>    m_formLabels;
    std::vector<MacSegmentedControl*> m_segs;
    std::vector<wxCheckBox*>      m_checks;
    std::vector<RoundedInput>     m_inputs;
};

}  // namespace

LIXTEEN_DIMENSION_INSPECTOR_PANEL* CreateDimensionInspectorPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode)
{
    return new DimensionInspectorPanelImpl(aParent, aHost, aOwnerPlayer, std::move(aOnWantNativeMode));
}

}  // namespace lixteen::wb
