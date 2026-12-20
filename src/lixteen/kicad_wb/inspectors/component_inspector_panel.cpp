#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"

#include <cctype>

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{

std::string ShortFootprintDisplay(const std::string& aFullFp)
{
    if (aFullFp.empty()) return {};
    const size_t colon = aFullFp.rfind(':');
    return (colon == std::string::npos) ? aFullFp : aFullFp.substr(colon + 1);
}

std::string ExtractPackageFamilyTag(const std::string& aFpShort)
{
    const std::string up = [&]() {
        std::string s = aFpShort;
        for (char& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return s;
    }();
    static constexpr const char* kFamilies[] = {
        "FBGA", "TFBGA", "LFBGA", "VFBGA", "WLCSP", "BGA",
        "WQFN", "VQFN", "UFQFN", "QFN", "DFN", "LQFP", "TQFP", "QFP",
        "TSSOP", "SSOP", "MSOP", "SOIC", "SOP", "SOT-223", "SOT-23", "SOT",
        "TO-252", "TO-263", "TO-220", "DIP", "0201", "0402", "0603", "0805", "1206", "1210"
    };
    for (const char* fam : kFamilies)
    {
        if (up.find(fam) != std::string::npos)
        {
            if (std::string(fam).find("BGA") != std::string::npos) return "BGA";
            if (std::string(fam).find("QFN") != std::string::npos) return "QFN";
            return fam;
        }
    }
    return {};
}

class ComponentInspectorPanelImpl final : public LIXTEEN_COMPONENT_INSPECTOR_PANEL
{
public:
    ComponentInspectorPanelImpl(wxWindow*                 aParent,
                                LIXTEEN_WORKBENCH_HOST*   aHost,
                                KIWAY_PLAYER*             aOwnerPlayer,
                                std::function<void(bool)> aOnWantNativeMode)
        : LIXTEEN_COMPONENT_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
        , m_isPcb(aOwnerPlayer && aOwnerPlayer->GetFrameType() == FRAME_PCB_EDITOR)
        , m_onWantNativeMode(std::move(aOnWantNativeMode))
    {
        SetName(wxS("LixteenSkipTheme"));
        auto* root = new wxBoxSizer(wxVERTICAL);

        // 1. Minimal Sequoia Inline Header: Bold "PCB · U1" / "原理图 · U12" + inline soft-blue pill "SMD · 24P"
        m_header = new SequoiaInspectorHeader(this, m_isPcb ? "PCB" : "原理图", m_isPcb ? "SMD" : "标准器件");
        root->Add(m_header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        // 2. Compact Return Bar (hidden in primary streamlined mode; visible only in Params / Pins / Native sub-views)
        m_returnBar = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* retSz = new wxBoxSizer(wxHORIZONTAL);
        m_returnBtn = new MacToolbarButton(m_returnBar, wxID_ANY, wxString::FromUTF8("← 返回精简属性"),
                                           MacIconId::None, MacButtonVariant::TintedAccent);
        m_returnBtn->SetMinHeightDip(24);
        m_returnBtn->SetFlexibleWidth(true, 88);
        m_returnBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(0); });
        retSz->Add(m_returnBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_subViewLbl = new wxStaticText(m_returnBar, wxID_ANY, wxEmptyString,
                                        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_subViewLbl->SetMinSize(wxSize(0, -1));
        m_subViewLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        retSz->Add(m_subViewLbl, 1, wxALIGN_CENTER_VERTICAL);
        m_returnBar->SetSizer(retSz);
        m_returnBar->Hide();
        root->Add(m_returnBar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        // 3. Vertical-Only Clamped Scrollable Form Container (ZERO horizontal clipping!)
        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER);
        SetupSequoiaVerticalScroll(m_scroll);
        auto* scrollSz = new wxBoxSizer(wxVERTICAL);

        if (m_isPcb) buildPcbSections(scrollSz);
        else buildSchematicSections(scrollSz);

        m_scroll->SetSizer(scrollSz);
        root->Add(m_scroll, 1, wxEXPAND | wxTOP, FromDIP(4));

        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void SetSubTabToGeneralIfNative() override
    {
        if (m_subTabIdx != 0)
        {
            setSubView(0, false);
        }
    }

    int GetSubTabIndex() const { return m_subTabIdx; }

    void SetPreview3D(bool aEnable3D) override
    {
        if (m_fpCanvas) m_fpCanvas->SetView3D(aEnable3D);
    }

    bool FocusValueInput() override
    {
        if (!m_valInput.ctrl) return false;
        if (m_subTabIdx != 0)
        {
            setSubView(0);
        }
        if (m_scroll) m_scroll->Scroll(0, 0);
        m_valInput.ctrl->SetFocus();
        m_valInput.ctrl->SelectAll();
        return true;
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.is_object() || !aState.value("is_single_component", false)) return;
        m_syncing  = true;
        m_state    = aState;
        m_imperial = (aState.value("unit_system", std::string("mm")) == "mil");

        const std::string ref   = aState.value("ref", std::string());
        const std::string val   = aState.value("value", std::string());
        const std::string fp    = aState.value("footprint", std::string());
        const std::string desc  = aState.value("description", std::string());
        const std::string libId = aState.value("lib_id", std::string());

        // Header title & inline soft-blue pill
        if (m_header)
        {
            std::string title = m_isPcb ? "PCB" : "原理图";
            if (!ref.empty()) title += " · " + ref;

            std::string badge;
            if (m_isPcb)
            {
                const std::string mt = aState.value("mount_type", std::string("SMD"));
                const int         pc = aState.value("pad_count", 0);
                badge = (pc > 0) ? (mt + " · " + std::to_string(pc) + "P") : mt;
            }
            else
            {
                const int         pinCount = (aState.contains("pins") && aState["pins"].is_array())
                                                 ? static_cast<int>(aState["pins"].size())
                                                 : aState.value("pad_count", 0);
                const std::string fam      = ExtractPackageFamilyTag(ShortFootprintDisplay(fp));
                const int         u        = aState.value("unit", 1);
                const int         uc       = std::max(1, aState.value("unit_count", 1));
                if (!fam.empty() && pinCount > 0)
                    badge = fam + " · " + std::to_string(pinCount) + "P";
                else if (!fam.empty())
                    badge = fam;
                else if (pinCount > 0)
                    badge = std::to_string(pinCount) + "P";
                else if (uc > 1)
                    badge = "单元 " + std::to_string(u) + "/" + std::to_string(uc);
                else
                    badge = "标准器件";
            }
            m_header->SetTitleAndBadge(title, badge);
        }

        auto setTextSafe = [](wxTextCtrl* aCtrl, const std::string& aVal) {
            if (!aCtrl) return;
            if (wxWindow::FindFocus() == aCtrl) return;
            const wxString wv = wxString::FromUTF8(aVal);
            if (aCtrl->GetValue() != wv) aCtrl->ChangeValue(wv);
        };

        // Coordinates & rotation
        const std::string unitTag = m_imperial ? "mil" : "mm";
        if (m_unitLbl) m_unitLbl->SetLabel(wxString::FromUTF8("坐标 " + unitTag));
        setTextSafe(m_xInput.ctrl, FormatCoordForUnit(aState.value("x_mm", 0.0), m_imperial));
        setTextSafe(m_yInput.ctrl, FormatCoordForUnit(aState.value("y_mm", 0.0), m_imperial));

        const double rotDeg = aState.value("rotation_deg", 0.0);
        if (m_rotInput.ctrl)
        {
            char rb[32]{};
            std::snprintf(rb, sizeof(rb), "%.1f", rotDeg);
            std::string rs(rb);
            if (rs.size() > 2 && rs.substr(rs.size() - 2) == ".0") rs.resize(rs.size() - 2);
            if (rs == "-0") rs = "0";
            setTextSafe(m_rotInput.ctrl, rs + "°");
        }
        if (m_schRotSeg)
        {
            const int d = ((static_cast<int>(std::lround(rotDeg)) % 360) + 360) % 360;
            int idx = 0;
            if (d >= 45 && d < 135) idx = 1;
            else if (d >= 135 && d < 225) idx = 2;
            else if (d >= 225 && d < 315) idx = 3;
            m_schRotSeg->SetSelectedIndex(idx);
        }
        if (m_schMirrorBtn)
        {
            const bool mir = aState.value("mirror_x", false);
            m_schMirrorBtn->SetStatusDot(true, mir);
            m_schMirrorBtn->SetActive(mir);
        }

        // Common fields
        setTextSafe(m_refInput.ctrl, ref);
        if (m_refEye) m_refEye->SetActive(aState.value("ref_visible", true));
        setTextSafe(m_valInput.ctrl, val);
        if (m_valEye) m_valEye->SetActive(aState.value("value_visible", true));
        setTextSafe(m_descInput.ctrl, desc);
        SyncMultilineInputHeight(m_descInput);

        // PCB-specific fields
        if (m_isPcb)
        {
            const std::string layer = aState.value("layer", std::string("F.Cu"));
            if (m_layerSeg) m_layerSeg->SetSelectedIndex(layer == "B.Cu" ? 1 : 0);

            if (m_areaLbl)
            {
                char ab[96]{};
                std::snprintf(ab, sizeof(ab), "%.2f mm²  ·  %d 个焊盘",
                              aState.value("area_mm2", 0.0), aState.value("pad_count", 0));
                m_areaLbl->SetLabel(wxString::FromUTF8(ab));
            }
            if (m_mountSeg)
            {
                const std::string mt = aState.value("mount_type", std::string("SMD"));
                m_mountSeg->SetSelectedIndex(mt == "SMD" ? 0 : (mt == "THT" ? 1 : 2));
            }
            auto syncFlag = [&](MacToolbarButton* aBtn, const char* aKey) {
                if (!aBtn) return;
                const bool v = aState.value(aKey, false);
                aBtn->SetStatusDot(true, v);
                aBtn->SetActive(v);
            };
            syncFlag(m_pcbDnpBtn, "dnp");
            syncFlag(m_pcbNoBomBtn, "exclude_from_bom");
            syncFlag(m_pcbNoPosBtn, "exclude_from_pos");
            syncFlag(m_pcbLockBtn, "locked");

            const std::string fpNameOnly = aState.value("footprint_name", ShortFootprintDisplay(fp));
            const std::string fpLibOnly  = aState.value("footprint_lib", std::string());
            if (m_fpInput.ctrl)
            {
                setTextSafe(m_fpInput.ctrl, fpNameOnly.empty() ? "-" : fpNameOnly);
                const wxString tip = wxString::FromUTF8(
                    "封装: " + (fpNameOnly.empty() ? "-" : fpNameOnly) +
                    "\n所属库: " + (fpLibOnly.empty() ? "工程内嵌封装" : fpLibOnly));
                m_fpInput.ctrl->SetToolTip(tip);
                if (m_fpInput.shell) m_fpInput.shell->SetToolTip(tip);
            }
            if (m_fpLibLbl)
            {
                m_fpLibLbl->SetLabel(wxString::FromUTF8(fpLibOnly.empty() ? "工程内嵌封装" : fpLibOnly));
            }
            if (m_schLinkLbl)
            {
                const std::string sp = aState.value("sheet_path", std::string());
                m_schLinkLbl->SetLabel(wxString::FromUTF8("位号 " + ref + (sp.empty() ? "" : (" · " + sp))));
            }
        }
        else
        {
            if (m_schUnitLbl)
            {
                const int u  = aState.value("unit", 1);
                const int uc = std::max(1, aState.value("unit_count", 1));
                m_schUnitLbl->SetLabel(wxString::FromUTF8("第 " + std::to_string(u) + " 单元 / 共 " + std::to_string(uc) + " 单元"));
            }
            if (m_schLibLbl) m_schLibLbl->SetLabel(wxString::FromUTF8(libId.empty() ? "-" : libId));
            auto syncFlag = [&](MacToolbarButton* aBtn, const char* aKey) {
                if (!aBtn) return;
                const bool v = aState.value(aKey, false);
                aBtn->SetStatusDot(true, v);
                aBtn->SetActive(v);
            };
            syncFlag(m_schDnpBtn, "dnp");
            syncFlag(m_schNoBomBtn, "exclude_from_bom");
            syncFlag(m_schNoSimBtn, "exclude_from_sim");

            const std::string fpShort = ShortFootprintDisplay(fp);
            if (m_fpInput.ctrl)
            {
                setTextSafe(m_fpInput.ctrl, fpShort.empty() ? "未绑定封装" : fpShort);
                const wxString tip = wxString::FromUTF8(fp.empty() ? "未绑定封装（点击右侧「更换」选择）" : ("完整封装: " + fp));
                m_fpInput.ctrl->SetToolTip(tip);
                if (m_fpInput.shell) m_fpInput.shell->SetToolTip(tip);
            }
            if (m_fpEye) m_fpEye->SetActive(aState.value("footprint_visible", false));
        }

        // Update embedded 2D/3D Footprint Preview Canvas
        updateEmbeddedFootprintPreview(aState, fp, aState.value("part_id", std::string()), ref, val, libId);

        // Rebuild dynamic Parameters rows if fields changed
        const nlohmann::json fields = aState.contains("fields") && aState["fields"].is_array()
                                          ? aState["fields"]
                                          : nlohmann::json::array();
        const std::string fieldsSig = fields.dump() + "|" + std::to_string(m_paramFilterMode);
        if (fieldsSig != m_lastFieldsSig)
        {
            m_lastFieldsSig = fieldsSig;
            rebuildParametersList(fields);
        }

        // Rebuild schematic Pins table if pins changed
        if (!m_isPcb && m_pinsPanel)
        {
            const nlohmann::json pins = aState.contains("pins") && aState["pins"].is_array()
                                            ? aState["pins"]
                                            : nlohmann::json::array();
            const std::string pinsSig = pins.dump();
            if (pinsSig != m_lastPinsSig)
            {
                m_lastPinsSig = pinsSig;
                rebuildPinsTable(pins);
            }
        }

        m_syncing = false;
        RefreshSequoiaVerticalScroll(m_scroll);
        Layout();
    }

    void ApplyTheme(bool aDark) override
    {
        m_dark = aDark;
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        SetBackgroundColour(c.chromeBg);

        if (m_header) m_header->ApplyTheme(aDark);
        if (m_returnBar) m_returnBar->SetBackgroundColour(c.chromeBg);
        if (m_returnBtn)
        {
            m_returnBtn->SetBackgroundColour(c.chromeBg);
            m_returnBtn->ApplyTheme(aDark);
        }
        if (m_subViewLbl)
        {
            m_subViewLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
            m_subViewLbl->SetBackgroundColour(c.chromeBg);
            m_subViewLbl->SetForegroundColour(c.textSecondary);
        }
        if (m_scroll) m_scroll->SetBackgroundColour(c.chromeBg);
        if (m_generalPanel) m_generalPanel->SetBackgroundColour(c.chromeBg);
        if (m_paramsTabPanel) m_paramsTabPanel->SetBackgroundColour(c.chromeBg);
        if (m_pinsTabPanel) m_pinsTabPanel->SetBackgroundColour(c.chromeBg);

        for (auto* sec : m_secHeaders) if (sec) sec->ApplyTheme(aDark);
        for (auto* card : m_sectionCards) if (card) card->SetCardColours(c.cardBg, c.cardBorder);

        for (const auto& entry : m_formLabels)
        {
            RefreshSequoiaFormLabelFont(entry.first, c.cardBg, c.textSecondary, entry.second);
        }
        for (auto* lbl : m_valueLabels)
        {
            if (lbl)
            {
                lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
                lbl->SetBackgroundColour(c.cardBg);
                lbl->SetForegroundColour(c.textPrimary);
            }
        }
        for (auto& inp : m_allInputs)
        {
            ApplyRoundedInputTheme(inp, aDark);
        }
        for (auto* ico : m_iconToggles) if (ico) ico->ApplyTheme(aDark);
        for (auto* seg : m_innerSegs)
        {
            if (seg)
            {
                seg->SetBackgroundColour(c.cardBg);
                seg->ApplyTheme(aDark);
            }
        }
        for (auto* btn : m_innerBtns)
        {
            if (btn)
            {
                btn->SetBackgroundColour(c.cardBg);
                btn->ApplyTheme(aDark);
            }
        }
        if (m_fpCanvas) m_fpCanvas->ApplyTheme(aDark);
        if (m_schFpBlock) m_schFpBlock->SetBackgroundColour(c.cardBg);
        if (m_paramsContainer) m_paramsContainer->SetBackgroundColour(c.cardBg);
        if (m_pinsPanel) m_pinsPanel->SetBackgroundColour(c.cardBg);

        m_lastFieldsSig.clear();
        m_lastPinsSig.clear();
        if (m_state.is_object() && m_state.value("is_single_component", false))
        {
            UpdateFromStateJson(m_state);
        }
        else
        {
            RefreshSequoiaVerticalScroll(m_scroll);
            Layout();
        }
        Refresh(false);
    }

private:
    MacCardPanel* addPlainCard(wxWindow* aParent, wxBoxSizer* aTargetSz, int aTopMarginDip = 6)
    {
        auto* card = new MacCardPanel(aParent, 10);
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        card->SetCardColours(c.cardBg, c.cardBorder);
        aTargetSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(aTopMarginDip));
        m_sectionCards.push_back(card);
        return card;
    }

    MacCardPanel* addCollapsibleSection(wxWindow*          aParent,
                                        wxBoxSizer*        aTargetSz,
                                        const std::string& aTitle,
                                        bool               aDefaultExpanded = false)
    {
        auto* card = new MacCardPanel(aParent, 10);
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        card->SetCardColours(c.cardBg, c.cardBorder);

        auto* hdr = new InspectorSectionHeader(
            aParent, aTitle, m_dark, aDefaultExpanded,
            [this, card](bool aExp) {
                card->Show(aExp);
                RefreshSequoiaVerticalScroll(m_scroll);
                Layout();
            });
        aTargetSz->Add(hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));
        aTargetSz->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));
        card->Show(aDefaultExpanded);
        m_secHeaders.push_back(hdr);
        m_sectionCards.push_back(card);
        return card;
    }

    wxStaticText* makeFormLabel(wxWindow* aParent, const std::string& aText, int aWidthDip = 52)
    {
        auto* st = MakeSequoiaFormLabel(aParent, aText, aWidthDip);
        m_formLabels.emplace_back(st, aWidthDip);
        return st;
    }

    wxStaticText* makeValLabel(wxWindow* aParent, const std::string& aText)
    {
        auto* st = new wxStaticText(aParent, wxID_ANY, wxString::FromUTF8(aText),
                                    wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        st->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
        st->SetMinSize(wxSize(0, -1));
        m_valueLabels.push_back(st);
        return st;
    }

    void setSubView(int aViewIdx, bool aNotifyNative = true)
    {
        m_subTabIdx = aViewIdx;
        syncSubTabVisibility();
        if (aNotifyNative && m_onWantNativeMode)
        {
            m_onWantNativeMode(m_subTabIdx == 2);
        }
    }

    void commitPatch(const nlohmann::json& aPatch)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        std::string err;
        if (m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err))
        {
            nlohmann::json st;
            if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
            {
                UpdateFromStateJson(st);
            }
        }
    }

    void commitPositionInputs()
    {
        if (m_syncing) return;
        double xVal = 0.0, yVal = 0.0;
        if (!ParseDoubleFlexible(SafeUtf8(m_xInput.ctrl->GetValue()), xVal) ||
            !ParseDoubleFlexible(SafeUtf8(m_yInput.ctrl->GetValue()), yVal))
            return;
        const double xMm = m_imperial ? (xVal * 0.0254) : xVal;
        const double yMm = m_imperial ? (yVal * 0.0254) : yVal;
        if (std::abs(xMm - m_state.value("x_mm", 0.0)) < 1e-4 &&
            std::abs(yMm - m_state.value("y_mm", 0.0)) < 1e-4)
            return;
        commitPatch({{"x_mm", xMm}, {"y_mm", yMm}});
    }

    void buildPcbSections(wxBoxSizer* aScrollSz)
    {
        m_generalPanel = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* genSz    = new wxBoxSizer(wxVERTICAL);

        // ---- Card 1: Core Identity (Reference / Value / Footprint) — matches Apple Sequoia ref ----
        auto* idCard = addPlainCard(m_generalPanel, genSz, 6);
        auto* idSz   = new wxBoxSizer(wxVERTICAL);

        // 位号 + Eye
        auto* refRow = new wxBoxSizer(wxHORIZONTAL);
        refRow->Add(makeFormLabel(idCard, "位号", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_refInput = MakeRoundedInput(idCard, m_dark, "U1", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_refInput.ctrl->GetValue()));
            if (!v.empty() && v != m_state.value("ref", std::string())) commitPatch({{"ref", v}});
        }, 40);
        m_allInputs.push_back(m_refInput);
        refRow->Add(m_refInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_refEye = new MiniVectorToggleIcon(idCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                            "显示 / 隐藏位号丝印",
                                            [this](bool aVis) { commitPatch({{"ref_visible", aVis}}); });
        m_iconToggles.push_back(m_refEye);
        refRow->Add(m_refEye, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(refRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // 数值 + Eye
        auto* valRow = new wxBoxSizer(wxHORIZONTAL);
        valRow->Add(makeFormLabel(idCard, "数值", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_valInput = MakeRoundedInput(idCard, m_dark, "10k", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
            if (v != m_state.value("value", std::string())) commitPatch({{"value", v}});
        }, 40);
        m_allInputs.push_back(m_valInput);
        valRow->Add(m_valInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_valEye = new MiniVectorToggleIcon(idCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                            "显示 / 隐藏参数值文字",
                                            [this](bool aVis) { commitPatch({{"value_visible", aVis}}); });
        m_iconToggles.push_back(m_valEye);
        valRow->Add(m_valEye, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(valRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // 封装 + [更换] pill
        auto* fpRow = new wxBoxSizer(wxHORIZONTAL);
        fpRow->Add(makeFormLabel(idCard, "封装", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_fpInput = MakeRoundedInput(idCard, m_dark, "-", nullptr, 40, false, false, true);
        m_allInputs.push_back(m_fpInput);
        fpRow->Add(m_fpInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        auto* swapFpBtn = new MacToolbarButton(idCard, wxID_ANY, wxString::FromUTF8("更换"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        swapFpBtn->SetMinHeightDip(26);
        swapFpBtn->SetFlexibleWidth(true, 42);
        swapFpBtn->SetToolTip(wxString::FromUTF8("打开 PCB 更换封装对话框"));
        swapFpBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_host) m_host->RunEditorAction(FRAME_PCB_EDITOR, "pcbnew.GlobalEdit.changeFootprint", true);
        });
        m_innerBtns.push_back(swapFpBtn);
        fpRow->Add(swapFpBtn, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(fpRow, 0, wxEXPAND);

        auto* idOut = new wxBoxSizer(wxVERTICAL);
        idOut->Add(idSz, 1, wxEXPAND | wxALL, FromDIP(10));
        idCard->SetSizer(idOut);

        // ---- Card 2: Coordinates, Rotation & PCB Layer ----
        auto* locCard = addPlainCard(m_generalPanel, genSz, 8);
        auto* locSz   = new wxBoxSizer(wxVERTICAL);

        auto* xyRow = new wxBoxSizer(wxHORIZONTAL);
        m_unitLbl   = makeFormLabel(locCard, "坐标 mm", 52);
        xyRow->Add(m_unitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_xInput = MakeRoundedInput(locCard, m_dark, "X", [this]() { commitPositionInputs(); }, 34, false, true);
        m_yInput = MakeRoundedInput(locCard, m_dark, "Y", [this]() { commitPositionInputs(); }, 34, false, true);
        m_allInputs.push_back(m_xInput);
        m_allInputs.push_back(m_yInput);
        xyRow->Add(m_xInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        xyRow->Add(m_yInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        locSz->Add(xyRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* rotRow = new wxBoxSizer(wxHORIZONTAL);
        rotRow->Add(makeFormLabel(locCard, "旋转角度", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_rotInput = MakeRoundedInput(locCard, m_dark, "0°", [this]() {
            double deg = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_rotInput.ctrl->GetValue()), deg))
            {
                if (std::abs(deg - m_state.value("rotation_deg", 0.0)) > 1e-3)
                    commitPatch({{"rotation_deg", deg}});
            }
        }, 36, false, true);
        m_allInputs.push_back(m_rotInput);
        rotRow->Add(m_rotInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        auto* rot90Btn = new MacToolbarButton(locCard, wxID_ANY, wxString::FromUTF8("+90°"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        rot90Btn->SetMinHeightDip(26);
        rot90Btn->SetFlexibleWidth(true, 44);
        rot90Btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const double cur = m_state.value("rotation_deg", 0.0);
            commitPatch({{"rotation_deg", std::fmod(cur + 90.0, 360.0)}});
        });
        m_innerBtns.push_back(rot90Btn);
        rotRow->Add(rot90Btn, 0, wxALIGN_CENTER_VERTICAL);
        locSz->Add(rotRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* layRow = new wxBoxSizer(wxHORIZONTAL);
        layRow->Add(makeFormLabel(locCard, "所在层", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_layerSeg = new MacSegmentedControl(locCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("顶层 Top"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("底层 Bot"), wxEmptyString},
        });
        m_layerSeg->SetUseParentBg(true);
        m_layerSeg->SetSegmentMetricsDip(46, 24);
        m_layerSeg->SetFlexibleWidth(true, 92);
        m_layerSeg->SetOnChanged([this](int aIdx) {
            commitPatch({{"layer", aIdx == 1 ? "B.Cu" : "F.Cu"}});
        });
        m_innerSegs.push_back(m_layerSeg);
        layRow->Add(m_layerSeg, 1, wxALIGN_CENTER_VERTICAL);
        locSz->Add(layRow, 0, wxEXPAND);

        auto* locOut = new wxBoxSizer(wxVERTICAL);
        locOut->Add(locSz, 1, wxEXPAND | wxALL, FromDIP(10));
        locCard->SetSizer(locOut);

        // ---- Disclosure 1 (Collapsed by default): Real Board Footprint Geometry Preview ----
        auto* fpCard = addCollapsibleSection(m_generalPanel, genSz, "封装实时预览（实板几何）", false);
        auto* fpSz   = new wxBoxSizer(wxVERTICAL);
        m_fpCanvas   = new FootprintPreviewCanvas(fpCard, 124, m_dark, true);
        fpSz->Add(m_fpCanvas, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
        auto* fplRow = new wxBoxSizer(wxHORIZONTAL);
        fplRow->Add(makeFormLabel(fpCard, "封装库", 44), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_fpLibLbl = makeValLabel(fpCard, "-");
        fplRow->Add(m_fpLibLbl, 1, wxALIGN_CENTER_VERTICAL);
        fpSz->Add(fplRow, 0, wxEXPAND);
        auto* fpOut = new wxBoxSizer(wxVERTICAL);
        fpOut->Add(fpSz, 1, wxEXPAND | wxALL, FromDIP(8));
        fpCard->SetSizer(fpOut);

        // ---- Disclosure 2 (Collapsed by default): Manufacturing, Description & Advanced ----
        auto* mfgCard = addCollapsibleSection(m_generalPanel, genSz, "制造、描述与高级（默认折叠）", false);
        auto* mSz     = new wxBoxSizer(wxVERTICAL);

        auto* mtRow = new wxBoxSizer(wxHORIZONTAL);
        mtRow->Add(makeFormLabel(mfgCard, "安装工艺", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_mountSeg = new MacSegmentedControl(mfgCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("SMD"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("THT"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("其他"), wxEmptyString},
        });
        m_mountSeg->SetUseParentBg(true);
        m_mountSeg->SetSegmentMetricsDip(34, 22);
        m_mountSeg->SetFlexibleWidth(true, 92);
        m_mountSeg->SetOnChanged([this](int aIdx) {
            commitPatch({{"mount_type", aIdx == 0 ? "SMD" : (aIdx == 1 ? "THT" : "Other")}});
        });
        m_innerSegs.push_back(m_mountSeg);
        mtRow->Add(m_mountSeg, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(mtRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto makeFlagPill = [&](const std::string& aLbl, const std::string& aKey) -> MacToolbarButton* {
            auto* b = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8(aLbl),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinHeightDip(24);
            b->SetFlexibleWidth(true, 56);
            b->SetStatusDot(true, false);
            b->Bind(wxEVT_BUTTON, [this, aKey](wxCommandEvent&) {
                commitPatch({{aKey, !m_state.value(aKey, false)}});
            });
            m_innerBtns.push_back(b);
            return b;
        };
        auto* flgRow1 = new wxBoxSizer(wxHORIZONTAL);
        m_pcbDnpBtn   = makeFlagPill("不贴装", "dnp");
        m_pcbNoBomBtn = makeFlagPill("免BOM", "exclude_from_bom");
        flgRow1->Add(m_pcbDnpBtn, 1, wxRIGHT, FromDIP(6));
        flgRow1->Add(m_pcbNoBomBtn, 1);
        mSz->Add(flgRow1, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* flgRow2 = new wxBoxSizer(wxHORIZONTAL);
        m_pcbNoPosBtn = makeFlagPill("免坐标", "exclude_from_pos");
        m_pcbLockBtn  = makeFlagPill("锁定位置", "locked");
        flgRow2->Add(m_pcbNoPosBtn, 1, wxRIGHT, FromDIP(6));
        flgRow2->Add(m_pcbLockBtn, 1);
        mSz->Add(flgRow2, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* areaRow = new wxBoxSizer(wxHORIZONTAL);
        areaRow->Add(makeFormLabel(mfgCard, "占板面积", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_areaLbl = makeValLabel(mfgCard, "-");
        areaRow->Add(m_areaLbl, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(areaRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* linkRow = new wxBoxSizer(wxHORIZONTAL);
        linkRow->Add(makeFormLabel(mfgCard, "原理图", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_schLinkLbl = makeValLabel(mfgCard, "-");
        linkRow->Add(m_schLinkLbl, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(linkRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* descRow = new wxBoxSizer(wxHORIZONTAL);
        descRow->Add(makeFormLabel(mfgCard, "描述", 52), 0, wxALIGN_TOP | wxTOP | wxRIGHT, FromDIP(6));
        m_descInput = MakeRoundedInput(mfgCard, m_dark, "器件说明...", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_descInput.ctrl->GetValue()));
            if (v != m_state.value("description", std::string())) commitPatch({{"description", v}});
        }, 44, true);
        m_allInputs.push_back(m_descInput);
        descRow->Add(m_descInput.shell, 1, wxEXPAND);
        mSz->Add(descRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // Advanced view launchers: Custom Parameters / Native Full Properties
        auto* advBtns = new wxBoxSizer(wxHORIZONTAL);
        auto* paramBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("自定义参数"),
                                              MacIconId::None, MacButtonVariant::TintedAccent);
        paramBtn->SetMinHeightDip(25);
        paramBtn->SetFlexibleWidth(true, 64);
        paramBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(1); });
        m_innerBtns.push_back(paramBtn);

        auto* nativeBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("全部原生属性"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        nativeBtn->SetMinHeightDip(25);
        nativeBtn->SetFlexibleWidth(true, 64);
        nativeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(2); });
        m_innerBtns.push_back(nativeBtn);

        advBtns->Add(paramBtn, 1, wxRIGHT, FromDIP(6));
        advBtns->Add(nativeBtn, 1);
        mSz->Add(advBtns, 0, wxEXPAND);

        auto* mOut = new wxBoxSizer(wxVERTICAL);
        mOut->Add(mSz, 1, wxEXPAND | wxALL, FromDIP(10));
        mfgCard->SetSizer(mOut);

        m_generalPanel->SetSizer(genSz);
        aScrollSz->Add(m_generalPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // ---- Secondary Sub-View 1: Parameters ----
        buildParametersSubPanel(aScrollSz);
    }

    void buildSchematicSections(wxBoxSizer* aScrollSz)
    {
        m_generalPanel = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* genSz    = new wxBoxSizer(wxVERTICAL);

        // ---- Card 1: Core Identity (Reference / Value / Footprint + Swap) — matches user red-boxed ref ----
        auto* idCard = addPlainCard(m_generalPanel, genSz, 6);
        auto* idSz   = new wxBoxSizer(wxVERTICAL);

        // 位号 + Eye
        auto* refRow = new wxBoxSizer(wxHORIZONTAL);
        refRow->Add(makeFormLabel(idCard, "位号", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_refInput = MakeRoundedInput(idCard, m_dark, "U12", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_refInput.ctrl->GetValue()));
            if (!v.empty() && v != m_state.value("ref", std::string())) commitPatch({{"ref", v}});
        }, 40);
        m_allInputs.push_back(m_refInput);
        refRow->Add(m_refInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_refEye = new MiniVectorToggleIcon(idCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                            "显示 / 隐藏位号",
                                            [this](bool aVis) { commitPatch({{"ref_visible", aVis}}); });
        m_iconToggles.push_back(m_refEye);
        refRow->Add(m_refEye, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(refRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // 数值 + Eye (Enter commits and returns focus to canvas; Escape cancels)
        auto* valRow = new wxBoxSizer(wxHORIZONTAL);
        valRow->Add(makeFormLabel(idCard, "数值", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_valInput = MakeRoundedInput(idCard, m_dark, "10k / 22uF 25V", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
            if (v != m_state.value("value", std::string())) commitPatch({{"value", v}});
        }, 40);
        if (m_valInput.ctrl)
        {
            m_valInput.ctrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
                const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
                if (v != m_state.value("value", std::string())) commitPatch({{"value", v}});
                if (m_ownerPlayer)
                {
                    if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
                }
            });
            m_valInput.ctrl->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& aEvt) {
                if (aEvt.GetKeyCode() == WXK_ESCAPE)
                {
                    m_valInput.ctrl->ChangeValue(wxString::FromUTF8(m_state.value("value", std::string())));
                    if (m_ownerPlayer)
                    {
                        if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas()) canvas->SetFocus();
                    }
                    return;
                }
                aEvt.Skip();
            });
        }
        m_allInputs.push_back(m_valInput);
        valRow->Add(m_valInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_valEye = new MiniVectorToggleIcon(idCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                            "显示 / 隐藏数值",
                                            [this](bool aVis) { commitPatch({{"value_visible", aVis}}); });
        m_iconToggles.push_back(m_valEye);
        valRow->Add(m_valEye, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(valRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // 封装 + [更换] pill
        auto* fpRow = new wxBoxSizer(wxHORIZONTAL);
        fpRow->Add(makeFormLabel(idCard, "封装", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_fpInput = MakeRoundedInput(idCard, m_dark, "未绑定封装", nullptr, 40, false, false, true);
        m_allInputs.push_back(m_fpInput);
        fpRow->Add(m_fpInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        auto* swapBtn = new MacToolbarButton(idCard, wxID_ANY, wxString::FromUTF8("更换"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        swapBtn->SetMinHeightDip(26);
        swapBtn->SetFlexibleWidth(true, 42);
        swapBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { promptSwapSchematicFootprint(); });
        m_innerBtns.push_back(swapBtn);
        fpRow->Add(swapBtn, 0, wxALIGN_CENTER_VERTICAL);
        idSz->Add(fpRow, 0, wxEXPAND);

        auto* idOut = new wxBoxSizer(wxVERTICAL);
        idOut->Add(idSz, 1, wxEXPAND | wxALL, FromDIP(10));
        idCard->SetSizer(idOut);

        // ---- Card 2: Coordinates & Rotation (Right-aligned X/Y + 0° + [+90°]) ----
        auto* locCard = addPlainCard(m_generalPanel, genSz, 8);
        auto* locSz   = new wxBoxSizer(wxVERTICAL);

        auto* xyRow = new wxBoxSizer(wxHORIZONTAL);
        m_unitLbl   = makeFormLabel(locCard, "坐标 mm", 52);
        xyRow->Add(m_unitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_xInput = MakeRoundedInput(locCard, m_dark, "X", [this]() { commitPositionInputs(); }, 34, false, true);
        m_yInput = MakeRoundedInput(locCard, m_dark, "Y", [this]() { commitPositionInputs(); }, 34, false, true);
        m_allInputs.push_back(m_xInput);
        m_allInputs.push_back(m_yInput);
        xyRow->Add(m_xInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        xyRow->Add(m_yInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        locSz->Add(xyRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* rotRow = new wxBoxSizer(wxHORIZONTAL);
        rotRow->Add(makeFormLabel(locCard, "旋转角度", 52), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_rotInput = MakeRoundedInput(locCard, m_dark, "0°", [this]() {
            double deg = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_rotInput.ctrl->GetValue()), deg))
            {
                if (std::abs(deg - m_state.value("rotation_deg", 0.0)) > 1e-3)
                    commitPatch({{"rotation_deg", deg}});
            }
        }, 36, false, true);
        m_allInputs.push_back(m_rotInput);
        rotRow->Add(m_rotInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        auto* rot90Btn = new MacToolbarButton(locCard, wxID_ANY, wxString::FromUTF8("+90°"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        rot90Btn->SetMinHeightDip(26);
        rot90Btn->SetFlexibleWidth(true, 44);
        rot90Btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const double cur = m_state.value("rotation_deg", 0.0);
            commitPatch({{"rotation_deg", std::fmod(cur + 90.0, 360.0)}});
        });
        m_innerBtns.push_back(rot90Btn);
        rotRow->Add(rot90Btn, 0, wxALIGN_CENTER_VERTICAL);
        locSz->Add(rotRow, 0, wxEXPAND);

        auto* locOut = new wxBoxSizer(wxVERTICAL);
        locOut->Add(locSz, 1, wxEXPAND | wxALL, FromDIP(10));
        locCard->SetSizer(locOut);

        // ---- Disclosure 1 (Collapsed by default): Footprint Live Preview & Quick Swap ----
        auto* fpCard = addCollapsibleSection(m_generalPanel, genSz, "封装实时预览（实板几何）", false);
        auto* fpSz   = new wxBoxSizer(wxVERTICAL);

        m_schFpBlock = new wxPanel(fpCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* fpBlkSz = new wxBoxSizer(wxVERTICAL);
        m_fpCanvas    = new FootprintPreviewCanvas(m_schFpBlock, 124, m_dark, true);
        fpBlkSz->Add(m_fpCanvas, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
        m_schFpBlock->SetSizer(fpBlkSz);
        fpSz->Add(m_schFpBlock, 0, wxEXPAND);

        auto* fpVisRow = new wxBoxSizer(wxHORIZONTAL);
        auto* qSwapBtn = new MacToolbarButton(
            fpCard, wxID_ANY, wxString::FromUTF8("按值/封装快速替换器件..."),
            MacIconId::PartsDb, MacButtonVariant::TintedAccent);
        qSwapBtn->SetMinHeightDip(26);
        qSwapBtn->SetFlexibleWidth(true, 80);
        qSwapBtn->SetToolTip(wxString::FromUTF8(
            "以当前 Value、封装及耐压参数自动筛选标准库候选物料，原地替换不断线"));
        qSwapBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_valInput.ctrl)
            {
                const std::string v = TrimAsciiCopy(SafeUtf8(m_valInput.ctrl->GetValue()));
                if (v != m_state.value("value", std::string())) commitPatch({{"value", v}});
            }
            commitPatch({{"trigger_quick_swap", true}});
        });
        m_innerBtns.push_back(qSwapBtn);
        fpVisRow->Add(qSwapBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_fpEye = new MiniVectorToggleIcon(fpCard, MiniVectorToggleIcon::Kind::Eye, m_dark, false,
                                           "显示 / 隐藏封装文字",
                                           [this](bool aVis) { commitPatch({{"footprint_visible", aVis}}); });
        m_iconToggles.push_back(m_fpEye);
        fpVisRow->Add(m_fpEye, 0, wxALIGN_CENTER_VERTICAL);
        fpSz->Add(fpVisRow, 0, wxEXPAND);

        auto* fpOut = new wxBoxSizer(wxVERTICAL);
        fpOut->Add(fpSz, 1, wxEXPAND | wxALL, FromDIP(10));
        fpCard->SetSizer(fpOut);

        // ---- Disclosure 2 (Collapsed by default): Manufacturing, Description & Advanced ----
        auto* mfgCard = addCollapsibleSection(m_generalPanel, genSz, "制造、描述与高级（默认折叠）", false);
        auto* mSz     = new wxBoxSizer(wxVERTICAL);

        auto* dirRow = new wxBoxSizer(wxHORIZONTAL);
        m_schRotSeg  = new MacSegmentedControl(mfgCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("0°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("90°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("180°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("270°"), wxEmptyString},
        });
        m_schRotSeg->SetUseParentBg(true);
        m_schRotSeg->SetSegmentMetricsDip(28, 22);
        m_schRotSeg->SetFlexibleWidth(true, 96);
        m_schRotSeg->SetOnChanged([this](int aIdx) {
            commitPatch({{"rotation_deg", static_cast<double>(aIdx * 90)}});
        });
        m_innerSegs.push_back(m_schRotSeg);
        dirRow->Add(m_schRotSeg, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_schMirrorBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("镜像"),
                                              MacIconId::None, MacButtonVariant::Capsule);
        m_schMirrorBtn->SetMinHeightDip(24);
        m_schMirrorBtn->SetFlexibleWidth(true, 44);
        m_schMirrorBtn->SetStatusDot(true, false);
        m_schMirrorBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitPatch({{"mirror_x", !m_state.value("mirror_x", false)}});
        });
        m_innerBtns.push_back(m_schMirrorBtn);
        dirRow->Add(m_schMirrorBtn, 0, wxALIGN_CENTER_VERTICAL);
        mSz->Add(dirRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* unitRow = new wxBoxSizer(wxHORIZONTAL);
        unitRow->Add(makeFormLabel(mfgCard, "单元", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_schUnitLbl = makeValLabel(mfgCard, "第 1 单元 / 共 1 单元");
        unitRow->Add(m_schUnitLbl, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(unitRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* libRow = new wxBoxSizer(wxHORIZONTAL);
        libRow->Add(makeFormLabel(mfgCard, "符号库", 50), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_schLibLbl = makeValLabel(mfgCard, "-");
        libRow->Add(m_schLibLbl, 1, wxALIGN_CENTER_VERTICAL);
        mSz->Add(libRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto* descRow = new wxBoxSizer(wxHORIZONTAL);
        descRow->Add(makeFormLabel(mfgCard, "描述", 50), 0, wxALIGN_TOP | wxTOP | wxRIGHT, FromDIP(6));
        m_descInput = MakeRoundedInput(mfgCard, m_dark, "器件功能描述...", [this]() {
            const std::string v = TrimAsciiCopy(SafeUtf8(m_descInput.ctrl->GetValue()));
            if (v != m_state.value("description", std::string())) commitPatch({{"description", v}});
        }, 44, true);
        m_allInputs.push_back(m_descInput);
        descRow->Add(m_descInput.shell, 1, wxEXPAND);
        mSz->Add(descRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        auto makeSchFlag = [&](const std::string& aLbl, const std::string& aKey) -> MacToolbarButton* {
            auto* b = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8(aLbl),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinHeightDip(24);
            b->SetFlexibleWidth(true, 46);
            b->SetStatusDot(true, false);
            b->Bind(wxEVT_BUTTON, [this, aKey](wxCommandEvent&) {
                commitPatch({{aKey, !m_state.value(aKey, false)}});
            });
            m_innerBtns.push_back(b);
            return b;
        };
        auto* flgRow  = new wxBoxSizer(wxHORIZONTAL);
        m_schDnpBtn   = makeSchFlag("不贴装", "dnp");
        m_schNoBomBtn = makeSchFlag("免BOM", "exclude_from_bom");
        m_schNoSimBtn = makeSchFlag("免仿真", "exclude_from_sim");
        flgRow->Add(m_schDnpBtn, 1, wxRIGHT, FromDIP(4));
        flgRow->Add(m_schNoBomBtn, 1, wxRIGHT, FromDIP(4));
        flgRow->Add(m_schNoSimBtn, 1);
        mSz->Add(flgRow, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // Advanced view launchers: Custom Params / Pins / Native Full Properties
        auto* advRow1 = new wxBoxSizer(wxHORIZONTAL);
        auto* paramBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("扩展参数"),
                                              MacIconId::None, MacButtonVariant::TintedAccent);
        paramBtn->SetMinHeightDip(25);
        paramBtn->SetFlexibleWidth(true, 56);
        paramBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(3); });
        m_innerBtns.push_back(paramBtn);

        auto* pinsBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("引脚清单"),
                                             MacIconId::None, MacButtonVariant::TintedAccent);
        pinsBtn->SetMinHeightDip(25);
        pinsBtn->SetFlexibleWidth(true, 56);
        pinsBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(1); });
        m_innerBtns.push_back(pinsBtn);

        advRow1->Add(paramBtn, 1, wxRIGHT, FromDIP(6));
        advRow1->Add(pinsBtn, 1);
        mSz->Add(advRow1, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* nativeBtn = new MacToolbarButton(mfgCard, wxID_ANY, wxString::FromUTF8("全部原生属性"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        nativeBtn->SetMinHeightDip(25);
        nativeBtn->SetFlexibleWidth(true, 76);
        nativeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { setSubView(2); });
        m_innerBtns.push_back(nativeBtn);
        mSz->Add(nativeBtn, 0, wxEXPAND);

        auto* mOut = new wxBoxSizer(wxVERTICAL);
        mOut->Add(mSz, 1, wxEXPAND | wxALL, FromDIP(10));
        mfgCard->SetSizer(mOut);

        m_generalPanel->SetSizer(genSz);
        aScrollSz->Add(m_generalPanel, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

        // ---- Secondary Sub-Views: Pins (1) & Parameters (3) ----
        buildParametersSubPanel(aScrollSz);

        m_pinsTabPanel = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* pinTabSz = new wxBoxSizer(wxVERTICAL);
        auto* pinCard  = new MacCardPanel(m_pinsTabPanel, 10);
        m_sectionCards.push_back(pinCard);
        m_pinsPanel = new wxPanel(pinCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_pinsSizer = new wxBoxSizer(wxVERTICAL);
        m_pinsPanel->SetSizer(m_pinsSizer);
        auto* pinCardOut = new wxBoxSizer(wxVERTICAL);
        pinCardOut->Add(m_pinsPanel, 1, wxEXPAND | wxALL, FromDIP(8));
        pinCard->SetSizer(pinCardOut);
        pinTabSz->Add(pinCard, 1, wxEXPAND | wxALL, FromDIP(6));
        m_pinsTabPanel->SetSizer(pinTabSz);
        m_pinsTabPanel->Hide();
        aScrollSz->Add(m_pinsTabPanel, 1, wxEXPAND);
    }

    void buildParametersSubPanel(wxBoxSizer* aScrollSz)
    {
        m_paramsTabPanel = new wxPanel(m_scroll, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        auto* ptSz       = new wxBoxSizer(wxVERTICAL);
        auto* paramCard  = new MacCardPanel(m_paramsTabPanel, 10);
        m_sectionCards.push_back(paramCard);
        auto* pcOut = new wxBoxSizer(wxVERTICAL);

        auto* addBtn = new MacToolbarButton(paramCard, wxID_ANY, wxString::FromUTF8("+ 添加自定义参数"),
                                            MacIconId::None, MacButtonVariant::TintedAccent);
        addBtn->SetMinHeightDip(26);
        addBtn->SetFlexibleWidth(true, 80);
        addBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { promptAddCustomField(); });
        m_innerBtns.push_back(addBtn);
        pcOut->Add(addBtn, 0, wxEXPAND | wxALL, FromDIP(8));

        m_paramsContainer = new wxPanel(paramCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_paramsSizer     = new wxBoxSizer(wxVERTICAL);
        m_paramsContainer->SetSizer(m_paramsSizer);
        pcOut->Add(m_paramsContainer, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
        paramCard->SetSizer(pcOut);

        ptSz->Add(paramCard, 1, wxEXPAND | wxALL, FromDIP(6));
        m_paramsTabPanel->SetSizer(ptSz);
        m_paramsTabPanel->Hide();
        aScrollSz->Add(m_paramsTabPanel, 1, wxEXPAND);
    }

    void syncSubTabVisibility()
    {
        const bool isParams = (m_isPcb && m_subTabIdx == 1) || (!m_isPcb && m_subTabIdx == 3);
        const bool isPins   = (!m_isPcb && m_subTabIdx == 1);
        const bool isNative = (m_subTabIdx == 2);

        if (m_returnBar) m_returnBar->Show(m_subTabIdx != 0);
        if (m_subViewLbl)
        {
            if (isParams) m_subViewLbl->SetLabel(wxString::FromUTF8("自定义参数"));
            else if (isPins) m_subViewLbl->SetLabel(wxString::FromUTF8("引脚清单"));
            else if (isNative) m_subViewLbl->SetLabel(wxString::FromUTF8("全部原生属性"));
            else m_subViewLbl->SetLabel(wxEmptyString);
        }

        if (m_generalPanel) m_generalPanel->Show(m_subTabIdx == 0);
        if (m_paramsTabPanel) m_paramsTabPanel->Show(isParams);
        if (m_pinsTabPanel) m_pinsTabPanel->Show(isPins);

        if (m_scroll)
        {
            m_scroll->Show(!isNative);
            RefreshSequoiaVerticalScroll(m_scroll);
        }
        Layout();
    }

    void updateEmbeddedFootprintPreview(const nlohmann::json& aState,
                                        const std::string&    aFpKey,
                                        const std::string&    aPartId,
                                        const std::string&    aRef,
                                        const std::string&    aVal,
                                        const std::string&    aLibId)
    {
        if (!m_fpCanvas || !m_host) return;
        const std::string uuid        = aState.value("uuid", std::string());
        const bool        hasLivePrev = aState.contains("live_fp_preview") && aState["live_fp_preview"].is_object();
        const std::string sig = uuid + "|" + aFpKey + "|" + aPartId + "|" + aRef + "|" + aVal + "|" + (hasLivePrev ? "L" : "D");
        if (sig == m_lastFpPreviewSig) return;
        m_lastFpPreviewSig = sig;

        auto&                      db   = m_host->GetPartsDatabase();
        const library::PartRecord* part = nullptr;
        if (!aPartId.empty()) part = db.FindPart(aPartId);
        if (!part && !aVal.empty()) part = db.MatchBestPart(aRef.empty() ? aLibId : aRef, aVal, aFpKey);

        if (hasLivePrev)
        {
            const auto& lp = aState["live_fp_preview"];
            library::FootprintPreviewGeometry liveGeom;
            liveGeom.from_real_disk_file = true;
            liveGeom.missing_disk_mod    = false;
            liveGeom.body_w_mm           = lp.value("body_w_mm", 2.0);
            liveGeom.body_h_mm           = lp.value("body_h_mm", 1.25);
            liveGeom.smd_pad_count       = lp.value("smd_count", 0);
            liveGeom.tht_pad_count       = lp.value("tht_count", 0);
            if (lp.contains("pads") && lp["pads"].is_array())
            {
                liveGeom.pads.reserve(lp["pads"].size());
                for (const auto& pj : lp["pads"])
                {
                    if (!pj.is_object()) continue;
                    library::FootprintPadPreview pp;
                    pp.number       = pj.value("n", std::string());
                    pp.x_mm         = pj.value("x", 0.0);
                    pp.y_mm         = pj.value("y", 0.0);
                    pp.w_mm         = pj.value("w", 0.5);
                    pp.h_mm         = pj.value("h", 0.5);
                    pp.rot_deg      = pj.value("r", 0.0);
                    pp.drill_mm     = pj.value("d", 0.0);
                    pp.is_thru_hole = pj.value("tht", false);
                    pp.is_circle    = pj.value("c", false);
                    liveGeom.pads.push_back(std::move(pp));
                }
            }
            if (lp.contains("silk") && lp["silk"].is_array())
            {
                liveGeom.silk_lines.reserve(lp["silk"].size());
                for (const auto& sj : lp["silk"])
                {
                    if (sj.is_array() && sj.size() >= 4)
                    {
                        liveGeom.silk_lines.push_back({sj[0].get<double>(), sj[1].get<double>(),
                                                       sj[2].get<double>(), sj[3].get<double>()});
                    }
                }
            }

            if (!liveGeom.pads.empty() || !liveGeom.silk_lines.empty())
            {
                const std::string fpShort = aState.value("footprint_name", ShortFootprintDisplay(aFpKey));
                library::FootprintRecord synth;
                synth.footprint_id  = fpShort;
                synth.standard_code = fpShort;
                synth.display_name  = fpShort;
                synth.kicad_fpid    = aFpKey;
                synth.pin_count     = liveGeom.smd_pad_count + liveGeom.tht_pad_count;
                synth.body_w_mm     = liveGeom.body_w_mm;
                synth.body_h_mm     = liveGeom.body_h_mm;
                synth.mount_type    = (liveGeom.tht_pad_count > 0 && liveGeom.smd_pad_count == 0) ? "THT" : "SMD";
                m_fpCanvas->Show(true);
                m_fpCanvas->SetPartContext(part);
                m_fpCanvas->SetData(&synth, liveGeom);
                return;
            }
        }

        std::string fpKey = aFpKey;
        if (fpKey.empty() && part) fpKey = part->footprint_id;

        if (fpKey.empty())
        {
            if (m_schFpBlock) m_schFpBlock->Show(false);
            else m_fpCanvas->Show(false);
            m_fpCanvas->SetPartContext(part);
            m_fpCanvas->SetData(nullptr, library::FootprintPreviewGeometry{});
            return;
        }
        const auto* fpRec = db.FindFootprint(fpKey);
        const auto  geom  = db.GetFootprintPreview(fpKey);

        if (geom.missing_disk_mod || (!fpRec && geom.pads.empty()))
        {
            if (m_schFpBlock) m_schFpBlock->Show(false);
            else m_fpCanvas->Show(false);
            return;
        }

        if (m_schFpBlock) m_schFpBlock->Show(true);
        m_fpCanvas->Show(true);
        library::FootprintRecord synth;
        if (!fpRec)
        {
            const std::string n = ShortFootprintDisplay(fpKey);
            synth.footprint_id  = n;
            synth.standard_code = n;
            synth.display_name  = n;
            synth.kicad_fpid    = fpKey;
            synth.pin_count     = geom.smd_pad_count + geom.tht_pad_count;
            synth.pitch_mm      = geom.pitch_mm;
            synth.body_w_mm     = geom.body_w_mm;
            synth.body_h_mm     = geom.body_h_mm;
            synth.mount_type    = (geom.tht_pad_count > 0 && geom.smd_pad_count == 0) ? "THT" : "SMD";
            fpRec               = &synth;
        }
        m_fpCanvas->SetPartContext(part);
        m_fpCanvas->SetData(fpRec, geom);
    }

    void rebuildParametersList(const nlohmann::json& aFields)
    {
        if (!m_paramsContainer || !m_paramsSizer) return;
        m_paramsContainer->Freeze();
        SafeClearSizer(m_paramsSizer);

        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        m_paramsContainer->SetBackgroundColour(c.cardBg);

        if (!aFields.is_array() || aFields.empty())
        {
            auto* emptyLbl = new wxStaticText(m_paramsContainer, wxID_ANY,
                                              wxString::FromUTF8("暂无扩展参数，可点击上方按钮添加 LCSC / 型号 / 规格"),
                                              wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
            emptyLbl->SetMinSize(wxSize(0, -1));
            emptyLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
            emptyLbl->SetBackgroundColour(c.cardBg);
            emptyLbl->SetForegroundColour(c.textSecondary);
            m_paramsSizer->Add(emptyLbl, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));
        }
        else
        {
            for (const auto& f : aFields)
            {
                if (!f.is_object()) continue;
                const std::string fname = f.value("name", std::string());
                const std::string fval  = f.value("value", std::string());
                const bool        fvis  = f.value("visible", false);
                if (fname.empty()) continue;

                auto* row = new wxBoxSizer(wxHORIZONTAL);
                auto* lbl = new wxStaticText(m_paramsContainer, wxID_ANY, wxString::FromUTF8(fname),
                                             wxDefaultPosition, FromDIP(wxSize(LixteenScaleUiDip(54), -1)),
                                             wxALIGN_RIGHT | wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
                lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
                lbl->SetBackgroundColour(c.cardBg);
                lbl->SetForegroundColour(c.textSecondary);
                row->Add(lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

                auto inp = MakeRoundedInput(m_paramsContainer, m_dark, "", nullptr, 38);
                inp.ctrl->ChangeValue(wxString::FromUTF8(fval));
                auto* ctrlPtr    = inp.ctrl;
                auto commitField = [this, fname, fval, ctrlPtr]() {
                    if (!ctrlPtr || ctrlPtr->IsBeingDeleted()) return;
                    const std::string nv = TrimAsciiCopy(SafeUtf8(ctrlPtr->GetValue()));
                    if (nv != fval)
                    {
                        CallAfter([this, fname, nv]() {
                            if (!IsBeingDeleted())
                                commitPatch({{"set_field", {{"name", fname}, {"value", nv}}}});
                        });
                    }
                };
                ctrlPtr->Bind(wxEVT_TEXT_ENTER, [commitField](wxCommandEvent&) { commitField(); });
                ctrlPtr->Bind(wxEVT_KILL_FOCUS, [commitField](wxFocusEvent& e) { commitField(); e.Skip(); });
                row->Add(inp.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

                auto* eye = new MiniVectorToggleIcon(
                    m_paramsContainer, MiniVectorToggleIcon::Kind::Eye, m_dark, fvis,
                    "显示 / 隐藏参数 " + fname,
                    [this, fname](bool aVis) {
                        CallAfter([this, fname, aVis]() {
                            if (!IsBeingDeleted())
                                commitPatch({{"set_field", {{"name", fname}, {"visible", aVis}}}});
                        });
                    });
                row->Add(eye, 0, wxALIGN_CENTER_VERTICAL);
                m_paramsSizer->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(6));
            }
        }
        m_paramsContainer->Layout();
        m_paramsContainer->Thaw();
    }

    void rebuildPinsTable(const nlohmann::json& aPins)
    {
        if (!m_pinsPanel || !m_pinsSizer) return;
        m_pinsPanel->Freeze();
        SafeClearSizer(m_pinsSizer);

        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        m_pinsPanel->SetBackgroundColour(c.cardBg);

        auto* hdr    = new wxBoxSizer(wxHORIZONTAL);
        auto  addHdr = [&](const char* t, int wDip, int prop) {
            auto* st = new wxStaticText(m_pinsPanel, wxID_ANY, wxString::FromUTF8(t),
                                        wxDefaultPosition,
                                        wDip > 0 ? FromDIP(wxSize(wDip, -1)) : wxDefaultSize,
                                        wxST_ELLIPSIZE_END);
            if (prop > 0) st->SetMinSize(wxSize(0, -1));
            st->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -1.0));
            st->SetBackgroundColour(c.cardBg);
            st->SetForegroundColour(c.textSecondary);
            hdr->Add(st, prop, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        };
        addHdr("引脚", 30, 0);
        addHdr("名称", 0, 1);
        addHdr("类型", 40, 0);
        addHdr("网络", 0, 1);
        m_pinsSizer->Add(hdr, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        if (!aPins.is_array() || aPins.empty())
        {
            auto* st = new wxStaticText(m_pinsPanel, wxID_ANY, wxString::FromUTF8("该符号无可用引脚信息"));
            st->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            st->SetBackgroundColour(c.cardBg);
            st->SetForegroundColour(c.textSecondary);
            m_pinsSizer->Add(st, 0, wxALL, FromDIP(4));
        }
        else
        {
            int idx = 0;
            for (const auto& p : aPins)
            {
                if (!p.is_object()) continue;
                auto* rPanel       = new wxPanel(m_pinsPanel, wxID_ANY);
                const wxColour rBg = (idx++ % 2 == 0) ? c.cardBg : c.inputBg;
                rPanel->SetBackgroundColour(rBg);
                auto* rSz     = new wxBoxSizer(wxHORIZONTAL);
                auto  addCell = [&](const std::string& txt, int wDip, int prop, const wxColour& fg, bool bold = false) {
                    auto* st = new wxStaticText(rPanel, wxID_ANY, wxString::FromUTF8(txt.empty() ? "-" : txt),
                                                wxDefaultPosition,
                                                wDip > 0 ? FromDIP(wxSize(wDip, -1)) : wxDefaultSize,
                                                wxST_ELLIPSIZE_END | (wDip > 0 ? wxST_NO_AUTORESIZE : 0));
                    if (prop > 0) st->SetMinSize(wxSize(0, -1));
                    st->SetFont(LixteenMakeUiFont(bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL, -1.0));
                    st->SetBackgroundColour(rBg);
                    st->SetForegroundColour(fg);
                    rSz->Add(st, prop, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
                };
                const std::string net = p.value("net", std::string());
                addCell(p.value("number", std::string()), 30, 0, c.textPrimary, true);
                addCell(p.value("name", std::string()), 0, 1, c.textPrimary);
                addCell(p.value("type", std::string()), 40, 0, c.textSecondary);
                addCell(net, 0, 1, net.empty() ? c.textSecondary : c.softBlueFg, !net.empty());
                rPanel->SetSizer(rSz);
                m_pinsSizer->Add(rPanel, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(2));
            }
        }
        m_pinsPanel->Layout();
        m_pinsPanel->Thaw();
    }

    void promptAddCustomField()
    {
        wxTextEntryDialog nameDlg(this, wxString::FromUTF8("请输入参数名称（例如 LCSC、MPN、Manufacturer、Specs）："),
                                  wxString::FromUTF8("添加器件参数"));
        if (nameDlg.ShowModal() != wxID_OK) return;
        const std::string fn = TrimAsciiCopy(SafeUtf8(nameDlg.GetValue()));
        if (fn.empty()) return;

        wxTextEntryDialog valDlg(this, wxString::FromUTF8("请输入参数「" + fn + "」的值："),
                                 wxString::FromUTF8("添加器件参数"));
        if (valDlg.ShowModal() != wxID_OK) return;
        const std::string fv = TrimAsciiCopy(SafeUtf8(valDlg.GetValue()));
        commitPatch({{"set_field", {{"name", fn}, {"value", fv}, {"visible", false}}}});
    }

    void promptSwapSchematicFootprint()
    {
        if (!m_host) return;
        const std::string curFp = m_state.value("footprint", std::string());
        std::string       chosen;
        bool              fallback = false;
        if (m_host->ShowFootprintPickerModal(this, curFp, {}, chosen, &fallback) && !chosen.empty())
        {
            const std::string prov    = m_host->ProvisionDatabaseFootprintForActiveProject(chosen);
            const std::string finalFp = prov.empty() ? chosen : prov;
            commitPatch({{"footprint", finalFp}});
        }
    }

    LIXTEEN_WORKBENCH_HOST*   m_host            = nullptr;
    KIWAY_PLAYER*             m_ownerPlayer     = nullptr;
    bool                      m_dark            = true;
    bool                      m_isPcb           = false;
    bool                      m_imperial        = false;
    bool                      m_syncing         = false;
    int                       m_subTabIdx       = 0;  // 0=Streamlined, 1=PCB Params / Sch Pins, 2=Native, 3=Sch Params
    int                       m_paramFilterMode = 0;
    nlohmann::json            m_state;
    std::string               m_lastFpPreviewSig;
    std::string               m_lastFieldsSig;
    std::string               m_lastPinsSig;
    std::function<void(bool)> m_onWantNativeMode;

    SequoiaInspectorHeader* m_header          = nullptr;
    wxPanel*                m_returnBar       = nullptr;
    MacToolbarButton*       m_returnBtn       = nullptr;
    wxStaticText*           m_subViewLbl      = nullptr;
    wxScrolledWindow*       m_scroll          = nullptr;
    wxPanel*                m_generalPanel    = nullptr;
    wxPanel*                m_paramsTabPanel  = nullptr;
    wxPanel*                m_pinsTabPanel    = nullptr;
    wxPanel*                m_schFpBlock      = nullptr;
    wxPanel*                m_paramsContainer = nullptr;
    wxBoxSizer*             m_paramsSizer     = nullptr;
    wxPanel*                m_pinsPanel       = nullptr;
    wxBoxSizer*             m_pinsSizer       = nullptr;

    wxStaticText*           m_unitLbl         = nullptr;
    wxStaticText*           m_areaLbl         = nullptr;
    wxStaticText*           m_fpLibLbl        = nullptr;
    wxStaticText*           m_schLinkLbl      = nullptr;
    wxStaticText*           m_schUnitLbl      = nullptr;
    wxStaticText*           m_schLibLbl       = nullptr;

    RoundedInputBox         m_xInput;
    RoundedInputBox         m_yInput;
    RoundedInputBox         m_rotInput;
    RoundedInputBox         m_refInput;
    RoundedInputBox         m_valInput;
    RoundedInputBox         m_fpInput;
    RoundedInputBox         m_descInput;

    MiniVectorToggleIcon*   m_refEye          = nullptr;
    MiniVectorToggleIcon*   m_valEye          = nullptr;
    MiniVectorToggleIcon*   m_fpEye           = nullptr;

    MacSegmentedControl*    m_layerSeg        = nullptr;
    MacSegmentedControl*    m_mountSeg        = nullptr;
    MacSegmentedControl*    m_schRotSeg       = nullptr;
    MacToolbarButton*       m_schMirrorBtn    = nullptr;
    MacToolbarButton*       m_pcbDnpBtn       = nullptr;
    MacToolbarButton*       m_pcbNoBomBtn     = nullptr;
    MacToolbarButton*       m_pcbNoPosBtn     = nullptr;
    MacToolbarButton*       m_pcbLockBtn      = nullptr;
    MacToolbarButton*       m_schDnpBtn       = nullptr;
    MacToolbarButton*       m_schNoBomBtn     = nullptr;
    MacToolbarButton*       m_schNoSimBtn     = nullptr;
    FootprintPreviewCanvas* m_fpCanvas        = nullptr;

    std::vector<InspectorSectionHeader*>       m_secHeaders;
    std::vector<MacCardPanel*>                 m_sectionCards;
    std::vector<std::pair<wxStaticText*, int>> m_formLabels;
    std::vector<wxStaticText*>                 m_valueLabels;
    std::vector<RoundedInputBox>               m_allInputs;
    std::vector<MiniVectorToggleIcon*>         m_iconToggles;
    std::vector<MacSegmentedControl*>          m_innerSegs;
    std::vector<MacToolbarButton*>             m_innerBtns;
};

}  // namespace

LIXTEEN_COMPONENT_INSPECTOR_PANEL* CreateComponentInspectorPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode)
{
    return new ComponentInspectorPanelImpl(aParent, aHost, aOwnerPlayer, std::move(aOnWantNativeMode));
}

}  // namespace lixteen::wb
