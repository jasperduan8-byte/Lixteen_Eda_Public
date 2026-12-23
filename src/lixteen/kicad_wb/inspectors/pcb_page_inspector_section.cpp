#include "pcb_page_inspector_section.h"
#include "inspector_common.h"

#include <wx/datetime.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace lixteen::wb
{
using namespace inspector_detail;

struct PcbPageInspectorSection::Impl
{
    PcbPageInspectorSection* self            = nullptr;
    LIXTEEN_WORKBENCH_HOST*  host            = nullptr;
    KIWAY_PLAYER*            ownerPlayer     = nullptr;
    std::function<void()>    onHeightChanged;
    bool                     dark            = true;
    bool                     syncing         = false;
    bool                     expanded        = false;
    bool                     portrait        = false;
    bool                     showFrame       = true;
    bool                     keepCoords      = true;
    bool                     tbZones         = false;
    bool                     hasLastPage     = false;
    int                      lastWrapW       = 0;
    nlohmann::json           lastPageJson;

    InspectorSectionHeader*        header           = nullptr;
    wxPanel*                       bodyWrap         = nullptr;
    MacCardPanel*                  sizeCard         = nullptr;
    MacCardPanel*                  tbCard           = nullptr;
    MacToolbarButton*              showFrameBtn     = nullptr;
    MacSegmentedControl*           isoSeg           = nullptr;
    MacSegmentedControl*           oriSeg           = nullptr;
    MacSegmentedControl*           coordModeSeg     = nullptr;
    RoundedInputBox                wInput;
    RoundedInputBox                hInput;
    MacToolbarButton*              applyCustomBtn   = nullptr;
    MacToolbarButton*              autoFitIsoBtn    = nullptr;
    MacToolbarButton*              autoFitCustomBtn = nullptr;
    wxStaticText*                  collisionLbl     = nullptr;
    wxStaticText*                  rangeLbl         = nullptr;
    wxStaticText*                  statusMsgLbl     = nullptr;
    wxString                       lastStatusRaw;

    wxStaticText*                  tbMetaLbl        = nullptr;
    MacSegmentedControl*           tbStyleSeg       = nullptr;
    MacSegmentedControl*           tbLangSeg        = nullptr;
    MacToolbarButton*              tbZonesBtn       = nullptr;
    RoundedInputBox                titleInput;
    RoundedInputBox                projectInput;
    RoundedInputBox                companyInput;
    RoundedInputBox                revInput;
    RoundedInputBox                authorInput;
    RoundedInputBox                reviewerInput;
    RoundedInputBox                notesInput;
    RoundedInputBox                dateInput;
    MacToolbarButton*              nowDateBtn       = nullptr;
    MacSegmentedControl*           tbDateModeSeg    = nullptr;
    MacToolbarButton*              syncSchBtn       = nullptr;
    MacToolbarButton*              resetAutoBtn     = nullptr;
    MacToolbarButton*              fullSetupBtn     = nullptr;
    MacToolbarButton*              focusCornerBtn   = nullptr;

    std::vector<wxStaticText*>     formLabels;
    std::vector<wxStaticText*>     secondaryLabels;
    std::vector<RoundedInputBox>   allInputs;
    std::vector<MacToolbarButton*> innerBtns;

    wxStaticText* makeFormLabel(wxWindow* aParent, const std::string& aText, int aWidthDip = 48)
    {
        auto* st = new wxStaticText(aParent, wxID_ANY, wxString::FromUTF8(aText),
                                    wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT);
        LixteenSetWindowFontRole(st, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        const int scaledMin = aParent->FromDIP(LixteenScaleUiDip(aWidthDip));
        const int naturalW  = st->GetBestSize().x + aParent->FromDIP(2);
        st->SetMinSize(wxSize(std::max(scaledMin, naturalW), -1));
        formLabels.push_back(st);
        return st;
    }

    void commitCustomSize()
    {
        if (syncing || !wInput.ctrl || !hInput.ctrl) return;
        double wMm = 0.0, hMm = 0.0;
        if (!ParseDoubleFlexible(SafeUtf8(wInput.ctrl->GetValue()), wMm) ||
            !ParseDoubleFlexible(SafeUtf8(hInput.ctrl->GetValue()), hMm))
            return;
        commitPagePatch({{"size_code", "User"}, {"width_mm", wMm}, {"height_mm", hMm}});
    }

    void commitPagePatch(nlohmann::json aPatch)
    {
        if (syncing || !host || !ownerPlayer) return;
        aPatch["target"] = "page";
        std::string err;
        const bool  ok = host->ApplyActiveInspectorPropJson(ownerPlayer, aPatch, &err);
        if (statusMsgLbl)
        {
            if (!ok && !err.empty())
            {
                lastStatusRaw = wxString::FromUTF8(err);
                const int availW = std::max(self->FromDIP(140), self->GetClientSize().x - self->FromDIP(38));
                const wxString wrapped = WrapTextCjkPx(statusMsgLbl, statusMsgLbl->GetFont(), lastStatusRaw, availW);
                SetStaticTextIfChanged(statusMsgLbl, wrapped);
                SetWindowShownIfChanged(statusMsgLbl, true);
                if (onHeightChanged) onHeightChanged();
            }
            else if (statusMsgLbl->IsShown())
            {
                lastStatusRaw.clear();
                SetWindowShownIfChanged(statusMsgLbl, false);
                if (onHeightChanged) onHeightChanged();
            }
        }
        if (!ok) hasLastPage = false;

        nlohmann::json st;
        if (host->QueryActiveInspectorStateJson(ownerPlayer, st))
            updateFromState(st);
    }

    void updateFromState(const nlohmann::json& aState)
    {
        if (!aState.is_object() || !aState.contains("page") || !aState["page"].is_object())
            return;

        const auto& pg = aState["page"];
        const int   wrapAvailW = std::max(self->FromDIP(140), self->GetClientSize().x - self->FromDIP(38));
        if (hasLastPage && pg == lastPageJson && std::abs(wrapAvailW - lastWrapW) < self->FromDIP(8))
            return;

        lastPageJson = pg;
        hasLastPage  = true;
        lastWrapW    = wrapAvailW;

        syncing = true;
        bool layoutChanged = false;

        const std::string pType      = pg.value("type", std::string("A4"));
        const bool        isCustom   = pg.value("is_custom", false);
        portrait                     = pg.value("portrait", false);
        showFrame                    = pg.value("show_frame", true);
        const double      wMm        = pg.value("width_mm", 297.0);
        const double      hMm        = pg.value("height_mm", 210.0);
        const double      cwMm       = pg.value("content_w_mm", 0.0);
        const double      chMm       = pg.value("content_h_mm", 0.0);
        const bool        hasBoard   = pg.value("has_board", false);
        const bool        hitsTb     = pg.value("hits_title_block", false);
        const bool        outFrame   = pg.value("outside_frame", false);
        const bool        pageWarn   = pg.value("page_warn", false);

        if (header)
        {
            char hBuf[128]{};
            std::string pShort;
            if (isCustom)
            {
                char sBuf[48]{};
                std::snprintf(sBuf, sizeof(sBuf), "%.0f×%.0f", wMm, hMm);
                pShort = sBuf;
            }
            else
            {
                pShort = pType + (portrait ? " 竖" : " 横");
            }
            if (!showFrame)
                std::snprintf(hBuf, sizeof(hBuf), "图幅与标题栏 · %s · 已隐藏", pShort.c_str());
            else if (pageWarn)
                std::snprintf(hBuf, sizeof(hBuf), "图幅与标题栏 · %s · ⚠ 压框", pShort.c_str());
            else
                std::snprintf(hBuf, sizeof(hBuf), "图幅与标题栏 · %s", pShort.c_str());
            header->SetTitle(hBuf);
        }

        if (showFrameBtn)
        {
            showFrameBtn->SetStatusDot(true, showFrame);
            showFrameBtn->SetActive(showFrame);
            showFrameBtn->SetLabel(wxString::FromUTF8(showFrame ? "显示 PCB 图框与标题栏" : "已隐藏 PCB 图框与标题栏（点击开启）"));
        }

        if (isoSeg)
        {
            int idx = -1;
            if (!isCustom)
            {
                if (pType == "A4")      idx = 0;
                else if (pType == "A3") idx = 1;
                else if (pType == "A2") idx = 2;
                else if (pType == "A1") idx = 3;
                else if (pType == "A0") idx = 4;
            }
            if (idx >= 0) isoSeg->SetSelectedIndex(idx);
            else isoSeg->ClearSelection();
        }
        if (oriSeg) oriSeg->SetSelectedIndex(portrait ? 1 : 0);

        auto setTextSafe = [](RoundedInputBox& aBox, const std::string& aVal) {
            if (!aBox.ctrl || wxWindow::FindFocus() == aBox.ctrl) return;
            SetRoundedInputTextProgrammatic(aBox, wxString::FromUTF8(aVal));
        };

        auto syncTbField = [&](RoundedInputBox& aBox, const char* aValKey,
                               const char* aAutoKey, const char* aFallbackHint) {
            if (!aBox.ctrl || wxWindow::FindFocus() == aBox.ctrl) return;
            const std::string effVal = pg.value(aValKey, std::string());
            const bool        isAuto = pg.value(aAutoKey, false);
            if (isAuto)
            {
                SetRoundedInputTextProgrammatic(aBox, wxEmptyString);
                const wxString hintStr = effVal.empty()
                                             ? wxString::FromUTF8(aFallbackHint)
                                             : wxString::FromUTF8("自动: " + effVal);
                if (aBox.ctrl->GetHint() != hintStr)
                    aBox.ctrl->SetHint(hintStr);
            }
            else
            {
                SetRoundedInputTextProgrammatic(aBox, wxString::FromUTF8(effVal));
                const wxString hintStr = wxString::FromUTF8(aFallbackHint);
                if (aBox.ctrl->GetHint() != hintStr)
                    aBox.ctrl->SetHint(hintStr);
            }
        };

        char wBuf[32]{}, hBuf[32]{}, rBuf[128]{};
        std::snprintf(wBuf, sizeof(wBuf), "%.1f", wMm);
        std::snprintf(hBuf, sizeof(hBuf), "%.1f", hMm);
        if (hasBoard)
            std::snprintf(rBuf, sizeof(rBuf), "板卡范围: %.0f × %.0f mm · 图幅: %.0f × %.0f mm", cwMm, chMm, wMm, hMm);
        else
            std::snprintf(rBuf, sizeof(rBuf), "当前图幅: %.0f × %.0f mm（尚未绘制板框）", wMm, hMm);
        setTextSafe(wInput, wBuf);
        setTextSafe(hInput, hBuf);
        if (rangeLbl)
        {
            const wxString wrapped = WrapTextCjkPx(rangeLbl, rangeLbl->GetFont(), wxString::FromUTF8(rBuf), wrapAvailW);
            const int prevLines = rangeLbl->GetLabel().Freq(wxS('\n'));
            if (SetStaticTextIfChanged(rangeLbl, wrapped) && wrapped.Freq(wxS('\n')) != prevLines)
                layoutChanged = true;
        }

        const MacThemePalette pal = GetMacPalette(dark);
        if (collisionLbl)
        {
            wxString msg;
            wxColour fg = pal.accentGreen;
            if (!showFrame)
            {
                msg = wxString::FromUTF8("图框当前已隐藏，仅显示 PCB 板卡");
                fg  = pal.textSecondary;
            }
            else if (hitsTb)
            {
                msg = wxString::FromUTF8("⚠ 检测到板卡压住右下角标题栏，建议点击上方自动扩页");
                fg  = pal.accentAmber;
            }
            else if (outFrame)
            {
                msg = wxString::FromUTF8("⚠ 板卡超出当前图框安全边界，建议点击上方自动扩页");
                fg  = pal.accentAmber;
            }
            else
            {
                msg = wxString::FromUTF8("✓ 板卡完整位于图幅安全区内，与标题栏零重叠");
                fg  = pal.accentGreen;
            }
            const wxString wrapped = WrapTextCjkPx(collisionLbl, collisionLbl->GetFont(), msg, wrapAvailW);
            const int prevLines = collisionLbl->GetLabel().Freq(wxS('\n'));
            if (SetStaticTextIfChanged(collisionLbl, wrapped, &fg) && wrapped.Freq(wxS('\n')) != prevLines)
                layoutChanged = true;
        }

        const double tbWMm = pg.value("tb_width_mm", 112.0);
        const double tbHMm = pg.value("tb_height_mm", 18.0);
        tbZones            = pg.value("tb_zones", false);

        if (tbMetaLbl)
        {
            char mBuf[128]{};
            std::snprintf(mBuf, sizeof(mBuf), "第 1 / 1 页 · 标题栏 %.0f×%.0f mm（右下角自适应）", tbWMm, tbHMm);
            const wxString wrapped = WrapTextCjkPx(tbMetaLbl, tbMetaLbl->GetFont(), wxString::FromUTF8(mBuf), wrapAvailW);
            const int prevLines = tbMetaLbl->GetLabel().Freq(wxS('\n'));
            if (SetStaticTextIfChanged(tbMetaLbl, wrapped) && wrapped.Freq(wxS('\n')) != prevLines)
                layoutChanged = true;
        }

        if (tbStyleSeg)
        {
            const std::string stStr = pg.value("tb_style", std::string("slim3"));
            int stIdx = 0;
            if (stStr == "classic3") stIdx = 1;
            else if (stStr == "ultra2") stIdx = 2;
            tbStyleSeg->SetSelectedIndex(stIdx);
        }
        if (tbLangSeg)
        {
            const std::string lgStr = pg.value("tb_lang", std::string("zh"));
            tbLangSeg->SetSelectedIndex(lgStr == "en" ? 1 : 0);
        }
        if (tbZonesBtn)
        {
            tbZonesBtn->SetStatusDot(true, tbZones);
            tbZonesBtn->SetActive(tbZones);
        }
        if (tbDateModeSeg)
        {
            const std::string dmStr = pg.value("date_mode", std::string("auto_date"));
            int dmIdx = 0;
            if (dmStr == "auto_dt") dmIdx = 1;
            else if (dmStr == "fixed") dmIdx = 2;
            tbDateModeSeg->SetSelectedIndex(dmIdx);
        }

        syncTbField(titleInput, "title", "title_auto", "留空自动取当前 PCB 文件名");
        syncTbField(projectInput, "project_name", "project_name_auto", "留空自动取当前工程名");
        syncTbField(companyInput, "company", "company_auto", "公司/单位（自动记住）");
        syncTbField(revInput, "rev", "rev_auto", "V1.0");
        syncTbField(authorInput, "author", "author_auto", "自动");
        syncTbField(reviewerInput, "reviewer", "reviewer_auto", "选填");
        syncTbField(notesInput, "notes", "notes_auto", "选填");
        syncTbField(dateInput, "date", "date_auto", "自动日期");

        syncing = false;
        if (layoutChanged && expanded && onHeightChanged)
            onHeightChanged();
    }

    void applyTheme(bool aDark)
    {
        dark = aDark;
        const SequoiaInspectorColors c   = GetSequoiaInspectorColors();
        const MacThemePalette        pal = GetMacPalette(aDark);

        self->SetBackgroundColour(c.chromeBg);
        if (header) header->ApplyTheme(aDark);
        if (bodyWrap) bodyWrap->SetBackgroundColour(c.chromeBg);
        if (sizeCard) sizeCard->SetCardColours(c.cardBg, c.cardBorder);
        if (tbCard) tbCard->SetCardColours(c.cardBg, c.cardBorder);

        for (auto* lbl : formLabels)
        {
            if (lbl) RefreshSequoiaFormLabelFont(lbl, c.cardBg, c.textSecondary, 48);
        }
        for (auto* lbl : secondaryLabels)
        {
            if (lbl)
            {
                lbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
                lbl->SetBackgroundColour(c.cardBg);
                lbl->SetForegroundColour(c.textSecondary);
            }
        }
        if (collisionLbl)
        {
            collisionLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
            collisionLbl->SetBackgroundColour(c.cardBg);
        }
        if (statusMsgLbl)
        {
            statusMsgLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            statusMsgLbl->SetBackgroundColour(c.cardBg);
            statusMsgLbl->SetForegroundColour(pal.accentAmber);
        }
        for (auto& inp : allInputs) ApplyRoundedInputTheme(inp, aDark);
        for (auto* btn : innerBtns)
        {
            if (btn)
            {
                btn->SetBackgroundColour(c.cardBg);
                btn->ApplyTheme(aDark);
            }
        }
        for (auto* seg : {isoSeg, oriSeg, coordModeSeg, tbStyleSeg, tbLangSeg, tbDateModeSeg})
        {
            if (seg)
            {
                seg->SetBackgroundColour(c.cardBg);
                seg->ApplyTheme(aDark);
            }
        }
        hasLastPage = false;
        self->Refresh(false);
    }
};

PcbPageInspectorSection::PcbPageInspectorSection(wxWindow*               aParent,
                                                 LIXTEEN_WORKBENCH_HOST* aHost,
                                                 KIWAY_PLAYER*           aOwnerPlayer,
                                                 bool                    aDark,
                                                 std::function<void()>   aOnHeightChanged)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
    , m_impl(new Impl())
{
    SetName(wxS("LixteenSkipTheme"));
    m_impl->self            = this;
    m_impl->host            = aHost;
    m_impl->ownerPlayer     = aOwnerPlayer;
    m_impl->dark            = aDark;
    m_impl->onHeightChanged = std::move(aOnHeightChanged);

    auto* root = new wxBoxSizer(wxVERTICAL);

    m_impl->header = new InspectorSectionHeader(
        this, "图幅与标题栏", aDark, false,
        [this](bool aExp) {
            m_impl->expanded = aExp;
            if (m_impl->bodyWrap) m_impl->bodyWrap->Show(aExp);
            Layout();
            if (m_impl->onHeightChanged) m_impl->onHeightChanged();
        });
    root->Add(m_impl->header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    m_impl->bodyWrap = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    auto* bwSz = new wxBoxSizer(wxVERTICAL);

    // ---- Card 1: Page Size, Visibility & Board Anti-Collision Auto-Fit ----
    m_impl->sizeCard = new MacCardPanel(m_impl->bodyWrap, 10);
    auto* sizeSz = new wxBoxSizer(wxVERTICAL);

    m_impl->showFrameBtn = new MacToolbarButton(m_impl->sizeCard, wxID_ANY,
                                                wxString::FromUTF8("显示 PCB 图框与标题栏"),
                                                MacIconId::None, MacButtonVariant::Capsule);
    m_impl->showFrameBtn->SetMinHeightDip(26);
    m_impl->showFrameBtn->SetStatusDot(true, true);
    m_impl->showFrameBtn->SetActive(true);
    m_impl->showFrameBtn->SetToolTip(wxString::FromUTF8("显示或隐藏 PCB 图纸边界与右下角标题栏（联动 Drawing Sheet 层）"));
    m_impl->showFrameBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_impl->commitPagePatch({{"show_frame", !m_impl->showFrame}});
    });
    m_impl->innerBtns.push_back(m_impl->showFrameBtn);
    sizeSz->Add(m_impl->showFrameBtn, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_impl->isoSeg = new MacSegmentedControl(m_impl->sizeCard, wxID_ANY, {
        {MacIconId::None, wxString::FromUTF8("A4"), wxString::FromUTF8("297 × 210 mm")},
        {MacIconId::None, wxString::FromUTF8("A3"), wxString::FromUTF8("420 × 297 mm")},
        {MacIconId::None, wxString::FromUTF8("A2"), wxString::FromUTF8("594 × 420 mm")},
        {MacIconId::None, wxString::FromUTF8("A1"), wxString::FromUTF8("841 × 594 mm")},
        {MacIconId::None, wxString::FromUTF8("A0"), wxString::FromUTF8("1189 × 841 mm")},
    });
    m_impl->isoSeg->SetUseParentBg(true);
    m_impl->isoSeg->SetSegmentMetricsDip(28, 24);
    m_impl->isoSeg->SetFlexibleWidth(true, 96);
    m_impl->isoSeg->SetOnChanged([this](int aIdx) {
        if (m_impl->syncing) return;
        static constexpr const char* kCodes[] = {"A4", "A3", "A2", "A1", "A0"};
        if (aIdx >= 0 && aIdx < 5)
            m_impl->commitPagePatch({{"size_code", kCodes[aIdx]}, {"portrait", m_impl->portrait}});
    });
    sizeSz->Add(m_impl->isoSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* oriRow = new wxBoxSizer(wxHORIZONTAL);
    oriRow->Add(m_impl->makeFormLabel(m_impl->sizeCard, "方向", 44), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_impl->oriSeg = new MacSegmentedControl(m_impl->sizeCard, wxID_ANY, {
        {MacIconId::None, wxString::FromUTF8("横向"), wxEmptyString},
        {MacIconId::None, wxString::FromUTF8("纵向"), wxEmptyString},
    });
    m_impl->oriSeg->SetUseParentBg(true);
    m_impl->oriSeg->SetSegmentMetricsDip(36, 24);
    m_impl->oriSeg->SetFlexibleWidth(true, 80);
    m_impl->oriSeg->SetOnChanged([this](int aIdx) {
        if (m_impl->syncing) return;
        const bool wantPortrait = (aIdx == 1);
        if (wantPortrait != m_impl->portrait)
            m_impl->commitPagePatch({{"portrait", wantPortrait}});
    });
    oriRow->Add(m_impl->oriSeg, 1, wxALIGN_CENTER_VERTICAL);
    sizeSz->Add(oriRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* customRow = new wxBoxSizer(wxHORIZONTAL);
    customRow->Add(m_impl->makeFormLabel(m_impl->sizeCard, "自定义", 46), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_impl->wInput = MakeRoundedInput(m_impl->sizeCard, aDark, "宽 mm", [this]() { m_impl->commitCustomSize(); }, 46);
    m_impl->hInput = MakeRoundedInput(m_impl->sizeCard, aDark, "高 mm", [this]() { m_impl->commitCustomSize(); }, 46);
    m_impl->allInputs.push_back(m_impl->wInput);
    m_impl->allInputs.push_back(m_impl->hInput);
    customRow->Add(m_impl->wInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    customRow->Add(m_impl->hInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    m_impl->applyCustomBtn = new MacToolbarButton(m_impl->sizeCard, wxID_ANY, wxString::FromUTF8("应用"),
                                                  MacIconId::None, MacButtonVariant::Capsule);
    m_impl->applyCustomBtn->SetMinHeightDip(24);
    m_impl->applyCustomBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { m_impl->commitCustomSize(); });
    m_impl->innerBtns.push_back(m_impl->applyCustomBtn);
    customRow->Add(m_impl->applyCustomBtn, 0, wxALIGN_CENTER_VERTICAL);
    sizeSz->Add(customRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* coordRow = new wxBoxSizer(wxHORIZONTAL);
    coordRow->Add(m_impl->makeFormLabel(m_impl->sizeCard, "坐标", 44), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_impl->coordModeSeg = new MacSegmentedControl(m_impl->sizeCard, wxID_ANY, {
        {MacIconId::None, wxString::FromUTF8("保持板卡坐标"), wxString::FromUTF8("优先只扩大图幅避开标题栏，不移动已有板卡与机械原点")},
        {MacIconId::None, wxString::FromUTF8("居中归位"), wxString::FromUTF8("扩页同时将板卡居中放入图框安全区内（支持 Ctrl+Z 撤销）")},
    });
    m_impl->coordModeSeg->SetUseParentBg(true);
    m_impl->coordModeSeg->SetSegmentMetricsDip(44, 22);
    m_impl->coordModeSeg->SetFlexibleWidth(true, 96);
    m_impl->coordModeSeg->SetSelectedIndex(0);
    m_impl->coordModeSeg->SetOnChanged([this](int aIdx) {
        m_impl->keepCoords = (aIdx == 0);
    });
    coordRow->Add(m_impl->coordModeSeg, 1, wxALIGN_CENTER_VERTICAL);
    sizeSz->Add(coordRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    m_impl->autoFitIsoBtn = new MacToolbarButton(m_impl->sizeCard, wxID_ANY,
                                                 wxString::FromUTF8("按板卡自动适配图幅 (ISO)"),
                                                 MacIconId::Refresh, MacButtonVariant::Capsule);
    m_impl->autoFitIsoBtn->SetMinHeightDip(26);
    m_impl->autoFitIsoBtn->SetToolTip(wxString::FromUTF8("按当前 PCB 板框测算最小不压框标准图幅 (A4~A0)"));
    m_impl->autoFitIsoBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_impl->commitPagePatch({{"auto_fit", "standard"}, {"keep_coords", m_impl->keepCoords}});
    });
    m_impl->innerBtns.push_back(m_impl->autoFitIsoBtn);
    sizeSz->Add(m_impl->autoFitIsoBtn, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

    m_impl->autoFitCustomBtn = new MacToolbarButton(m_impl->sizeCard, wxID_ANY,
                                                    wxString::FromUTF8("紧贴板卡自定义图幅"),
                                                    MacIconId::DocumentSheet, MacButtonVariant::Capsule);
    m_impl->autoFitCustomBtn->SetMinHeightDip(24);
    m_impl->autoFitCustomBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_impl->commitPagePatch({{"auto_fit", "custom"}, {"keep_coords", m_impl->keepCoords}});
    });
    m_impl->innerBtns.push_back(m_impl->autoFitCustomBtn);
    sizeSz->Add(m_impl->autoFitCustomBtn, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

    m_impl->collisionLbl = new wxStaticText(m_impl->sizeCard, wxID_ANY, wxString::FromUTF8("✓ 板卡完整位于图幅安全区内"));
    m_impl->collisionLbl->SetMinSize(wxSize(0, -1));
    LixteenSetWindowFontRole(m_impl->collisionLbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY, wxFONTWEIGHT_BOLD);
    sizeSz->Add(m_impl->collisionLbl, 0, wxEXPAND | wxTOP, FromDIP(2));

    m_impl->rangeLbl = new wxStaticText(m_impl->sizeCard, wxID_ANY, wxString::FromUTF8("当前图幅: 297 × 210 mm"));
    m_impl->rangeLbl->SetMinSize(wxSize(0, -1));
    LixteenSetWindowFontRole(m_impl->rangeLbl, LIXTEEN_FONT_ROLE::CAPTION);
    m_impl->secondaryLabels.push_back(m_impl->rangeLbl);
    sizeSz->Add(m_impl->rangeLbl, 0, wxEXPAND | wxTOP, FromDIP(3));

    m_impl->statusMsgLbl = new wxStaticText(m_impl->sizeCard, wxID_ANY, wxEmptyString);
    m_impl->statusMsgLbl->SetMinSize(wxSize(0, -1));
    LixteenSetWindowFontRole(m_impl->statusMsgLbl, LIXTEEN_FONT_ROLE::CAPTION);
    m_impl->statusMsgLbl->Hide();
    sizeSz->Add(m_impl->statusMsgLbl, 0, wxEXPAND | wxTOP, FromDIP(3));

    auto* sizeOut = new wxBoxSizer(wxVERTICAL);
    sizeOut->Add(sizeSz, 1, wxEXPAND | wxALL, FromDIP(8));
    m_impl->sizeCard->SetSizer(sizeOut);
    bwSz->Add(m_impl->sizeCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    // ---- Card 2: Adaptive Title Block Style & Fields (1:1 Parity with Schematic) ----
    m_impl->tbCard = new MacCardPanel(m_impl->bodyWrap, 10);
    auto* tbSz = new wxBoxSizer(wxVERTICAL);

    m_impl->tbMetaLbl = new wxStaticText(m_impl->tbCard, wxID_ANY,
                                         wxString::FromUTF8("第 1 / 1 页 · 标题栏 112×18 mm（右下角自适应）"));
    m_impl->tbMetaLbl->SetMinSize(wxSize(0, -1));
    LixteenSetWindowFontRole(m_impl->tbMetaLbl, LIXTEEN_FONT_ROLE::CAPTION);
    m_impl->secondaryLabels.push_back(m_impl->tbMetaLbl);
    tbSz->Add(m_impl->tbMetaLbl, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

    m_impl->tbStyleSeg = new MacSegmentedControl(m_impl->tbCard, wxID_ANY, {
        {MacIconId::None, wxString::FromUTF8("精简3行"), wxString::FromUTF8("工程精简 3 行标题栏（默认推荐）")},
        {MacIconId::None, wxString::FromUTF8("经典3行"), wxString::FromUTF8("经典双区 3 行标题栏")},
        {MacIconId::None, wxString::FromUTF8("超薄2行"), wxString::FromUTF8("超薄紧凑 2 行（最省画布）")},
    });
    m_impl->tbStyleSeg->SetUseParentBg(true);
    m_impl->tbStyleSeg->SetSegmentMetricsDip(32, 22);
    m_impl->tbStyleSeg->SetFlexibleWidth(true, 96);
    m_impl->tbStyleSeg->SetOnChanged([this](int aIdx) {
        if (m_impl->syncing) return;
        static constexpr const char* kStyles[] = {"slim3", "classic3", "ultra2"};
        if (aIdx >= 0 && aIdx < 3)
            m_impl->commitPagePatch({{"tb_style", kStyles[aIdx]}});
    });
    tbSz->Add(m_impl->tbStyleSeg, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

    auto* langZoneRow = new wxBoxSizer(wxHORIZONTAL);
    m_impl->tbLangSeg = new MacSegmentedControl(m_impl->tbCard, wxID_ANY, {
        {MacIconId::None, wxString::FromUTF8("中文"), wxString::FromUTF8("中文标题栏小标签")},
        {MacIconId::None, wxString::FromUTF8("EN"),   wxString::FromUTF8("英文标题栏小标签")},
    });
    m_impl->tbLangSeg->SetUseParentBg(true);
    m_impl->tbLangSeg->SetSegmentMetricsDip(28, 22);
    m_impl->tbLangSeg->SetFlexibleWidth(true, 64);
    m_impl->tbLangSeg->SetOnChanged([this](int aIdx) {
        if (m_impl->syncing) return;
        m_impl->commitPagePatch({{"tb_lang", aIdx == 1 ? "en" : "zh"}});
    });
    langZoneRow->Add(m_impl->tbLangSeg, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));

    m_impl->tbZonesBtn = new MacToolbarButton(m_impl->tbCard, wxID_ANY, wxString::FromUTF8("坐标带"),
                                              MacIconId::None, MacButtonVariant::Capsule);
    m_impl->tbZonesBtn->SetMinHeightDip(22);
    m_impl->tbZonesBtn->SetStatusDot(true, false);
    m_impl->tbZonesBtn->SetToolTip(wxString::FromUTF8("显示或隐藏四边参考坐标分区带 (1..N / A..Z)"));
    m_impl->tbZonesBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_impl->commitPagePatch({{"tb_zones", !m_impl->tbZones}});
    });
    m_impl->innerBtns.push_back(m_impl->tbZonesBtn);
    langZoneRow->Add(m_impl->tbZonesBtn, 0, wxALIGN_CENTER_VERTICAL);
    tbSz->Add(langZoneRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto addTbRow = [&](const char* aLbl, RoundedInputBox& aOut, const char* aKey, const char* aHint) {
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(m_impl->makeFormLabel(m_impl->tbCard, aLbl, 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        aOut = MakeRoundedInput(m_impl->tbCard, aDark, aHint, [this, aKey, &aOut]() {
            if (m_impl->syncing || !aOut.ctrl) return;
            m_impl->commitPagePatch({{aKey, SafeUtf8(aOut.ctrl->GetValue())}});
        });
        m_impl->allInputs.push_back(aOut);
        row->Add(aOut.shell, 1, wxALIGN_CENTER_VERTICAL);
        tbSz->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
    };

    addTbRow("图纸名称", m_impl->titleInput, "title", "留空自动取当前 PCB 文件名");
    addTbRow("项目名称", m_impl->projectInput, "project_name", "留空自动取当前工程名");
    addTbRow("公司", m_impl->companyInput, "company", "公司/单位（自动记住）");

    auto* revAuthRow = new wxBoxSizer(wxHORIZONTAL);
    revAuthRow->Add(m_impl->makeFormLabel(m_impl->tbCard, "版本", 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_impl->revInput = MakeRoundedInput(m_impl->tbCard, aDark, "V1.0", [this]() {
        if (m_impl->syncing || !m_impl->revInput.ctrl) return;
        m_impl->commitPagePatch({{"rev", SafeUtf8(m_impl->revInput.ctrl->GetValue())}});
    }, 44);
    m_impl->allInputs.push_back(m_impl->revInput);
    revAuthRow->Add(m_impl->revInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
    revAuthRow->Add(m_impl->makeFormLabel(m_impl->tbCard, "作者", 28), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    m_impl->authorInput = MakeRoundedInput(m_impl->tbCard, aDark, "自动", [this]() {
        if (m_impl->syncing || !m_impl->authorInput.ctrl) return;
        m_impl->commitPagePatch({{"author", SafeUtf8(m_impl->authorInput.ctrl->GetValue())}});
    }, 48);
    m_impl->allInputs.push_back(m_impl->authorInput);
    revAuthRow->Add(m_impl->authorInput.shell, 1, wxALIGN_CENTER_VERTICAL);
    tbSz->Add(revAuthRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

    auto* chkNoteRow = new wxBoxSizer(wxHORIZONTAL);
    chkNoteRow->Add(m_impl->makeFormLabel(m_impl->tbCard, "审核", 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_impl->reviewerInput = MakeRoundedInput(m_impl->tbCard, aDark, "选填", [this]() {
        if (m_impl->syncing || !m_impl->reviewerInput.ctrl) return;
        m_impl->commitPagePatch({{"reviewer", SafeUtf8(m_impl->reviewerInput.ctrl->GetValue())}});
    }, 44);
    m_impl->allInputs.push_back(m_impl->reviewerInput);
    chkNoteRow->Add(m_impl->reviewerInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(5));
    chkNoteRow->Add(m_impl->makeFormLabel(m_impl->tbCard, "备注", 28), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    m_impl->notesInput = MakeRoundedInput(m_impl->tbCard, aDark, "选填", [this]() {
        if (m_impl->syncing || !m_impl->notesInput.ctrl) return;
        m_impl->commitPagePatch({{"notes", SafeUtf8(m_impl->notesInput.ctrl->GetValue())}});
    }, 48);
    m_impl->allInputs.push_back(m_impl->notesInput);
    chkNoteRow->Add(m_impl->notesInput.shell, 1, wxALIGN_CENTER_VERTICAL);
    tbSz->Add(chkNoteRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

    auto* dateRow = new wxBoxSizer(wxHORIZONTAL);
    dateRow->Add(m_impl->makeFormLabel(m_impl->tbCard, "日期", 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_impl->dateInput = MakeRoundedInput(m_impl->tbCard, aDark, "自动日期", [this]() {
        if (m_impl->syncing || !m_impl->dateInput.ctrl) return;
        const std::string val = TrimAsciiCopy(SafeUtf8(m_impl->dateInput.ctrl->GetValue()));
        if (val.empty())
            m_impl->commitPagePatch({{"date_mode", "auto_date"}, {"date", ""}});
        else
            m_impl->commitPagePatch({{"date_mode", "fixed"}, {"date", val}});
    }, 60);
    m_impl->allInputs.push_back(m_impl->dateInput);
    dateRow->Add(m_impl->dateInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    m_impl->nowDateBtn = new MacToolbarButton(m_impl->tbCard, wxID_ANY, wxString::FromUTF8("此刻"),
                                              MacIconId::None, MacButtonVariant::Capsule);
    m_impl->nowDateBtn->SetMinHeightDip(22);
    m_impl->nowDateBtn->SetToolTip(wxString::FromUTF8("填入当前本地日期与时间并锁定"));
    m_impl->nowDateBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        const wxString stamp = wxDateTime::Now().Format(wxS("%Y-%m-%d %H:%M"));
        m_impl->commitPagePatch({{"date_mode", "fixed"}, {"date", SafeUtf8(stamp)}});
    });
    m_impl->innerBtns.push_back(m_impl->nowDateBtn);
    dateRow->Add(m_impl->nowDateBtn, 0, wxALIGN_CENTER_VERTICAL);
    tbSz->Add(dateRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

    auto* dmRow = new wxBoxSizer(wxHORIZONTAL);
    dmRow->Add(m_impl->makeFormLabel(m_impl->tbCard, "时间", 48), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    m_impl->tbDateModeSeg = new MacSegmentedControl(m_impl->tbCard, wxID_ANY, {
        {MacIconId::None, wxString::FromUTF8("自动日"), wxString::FromUTF8("自动跟随当前日期")},
        {MacIconId::None, wxString::FromUTF8("日期+时"), wxString::FromUTF8("自动跟随日期与时间")},
        {MacIconId::None, wxString::FromUTF8("固定"),   wxString::FromUTF8("手动固定日期文本")},
    });
    m_impl->tbDateModeSeg->SetUseParentBg(true);
    m_impl->tbDateModeSeg->SetSegmentMetricsDip(28, 22);
    m_impl->tbDateModeSeg->SetFlexibleWidth(true, 88);
    m_impl->tbDateModeSeg->SetOnChanged([this](int aIdx) {
        if (m_impl->syncing) return;
        if (aIdx == 0)
            m_impl->commitPagePatch({{"date_mode", "auto_date"}});
        else if (aIdx == 1)
            m_impl->commitPagePatch({{"date_mode", "auto_dt"}});
        else
        {
            const std::string cur = m_impl->dateInput.ctrl ? SafeUtf8(m_impl->dateInput.ctrl->GetValue()) : "";
            m_impl->commitPagePatch({{"date_mode", "fixed"},
                                     {"date", cur.empty() ? SafeUtf8(wxDateTime::Now().Format(wxS("%Y-%m-%d %H:%M"))) : cur}});
        }
    });
    dmRow->Add(m_impl->tbDateModeSeg, 1, wxALIGN_CENTER_VERTICAL);
    tbSz->Add(dmRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    auto* actRow1 = new wxBoxSizer(wxHORIZONTAL);
    m_impl->syncSchBtn = new MacToolbarButton(m_impl->tbCard, wxID_ANY, wxString::FromUTF8("从原理图同步"),
                                              MacIconId::Refresh, MacButtonVariant::Capsule);
    m_impl->syncSchBtn->SetMinHeightDip(24);
    m_impl->syncSchBtn->SetToolTip(wxString::FromUTF8("从同工程原理图读取项目名称、公司、版本、作者、审核与备注写入 PCB 标题栏"));
    m_impl->syncSchBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_impl->commitPagePatch({{"sync_from_sch", true}});
    });
    m_impl->innerBtns.push_back(m_impl->syncSchBtn);
    actRow1->Add(m_impl->syncSchBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_impl->resetAutoBtn = new MacToolbarButton(m_impl->tbCard, wxID_ANY, wxString::FromUTF8("恢复自动"),
                                                MacIconId::None, MacButtonVariant::Capsule);
    m_impl->resetAutoBtn->SetMinHeightDip(24);
    m_impl->resetAutoBtn->SetToolTip(wxString::FromUTF8("清空本板手动覆盖，恢复自动生成图纸名称、项目名称、版本、作者与日期"));
    m_impl->resetAutoBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_impl->commitPagePatch({{"reset_auto_fields", true}});
    });
    m_impl->innerBtns.push_back(m_impl->resetAutoBtn);
    actRow1->Add(m_impl->resetAutoBtn, 0, wxALIGN_CENTER_VERTICAL);
    tbSz->Add(actRow1, 0, wxEXPAND | wxBOTTOM, FromDIP(4));

    auto* actRow2 = new wxBoxSizer(wxHORIZONTAL);
    m_impl->fullSetupBtn = new MacToolbarButton(m_impl->tbCard, wxID_ANY, wxString::FromUTF8("完整页面与图框设置..."),
                                                MacIconId::None, MacButtonVariant::Capsule);
    m_impl->fullSetupBtn->SetMinHeightDip(24);
    m_impl->fullSetupBtn->SetToolTip(wxString::FromUTF8("打开 PCB 页面与图框标题栏设置窗口（支持板框轮廓实时矢量预览与自定义 .kicad_wks）"));
    m_impl->fullSetupBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_impl->commitPagePatch({{"open_page_setup_dialog", true}});
    });
    m_impl->innerBtns.push_back(m_impl->fullSetupBtn);
    actRow2->Add(m_impl->fullSetupBtn, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

    m_impl->focusCornerBtn = new MacToolbarButton(m_impl->tbCard, wxID_ANY, wxString::FromUTF8("看右下角"),
                                                  MacIconId::None, MacButtonVariant::Capsule);
    m_impl->focusCornerBtn->SetMinHeightDip(24);
    m_impl->focusCornerBtn->SetToolTip(wxString::FromUTF8("将 PCB 画布定位并放大到右下角标题栏方便核对"));
    m_impl->focusCornerBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        m_impl->commitPagePatch({{"focus_title_block", true}});
    });
    m_impl->innerBtns.push_back(m_impl->focusCornerBtn);
    actRow2->Add(m_impl->focusCornerBtn, 0, wxALIGN_CENTER_VERTICAL);
    tbSz->Add(actRow2, 0, wxEXPAND);

    auto* tbOut = new wxBoxSizer(wxVERTICAL);
    tbOut->Add(tbSz, 1, wxEXPAND | wxALL, FromDIP(8));
    m_impl->tbCard->SetSizer(tbOut);
    bwSz->Add(m_impl->tbCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    m_impl->bodyWrap->SetSizer(bwSz);
    m_impl->bodyWrap->Hide();
    root->Add(m_impl->bodyWrap, 0, wxEXPAND);

    SetSizer(root);
    ApplyTheme(aDark);
}

PcbPageInspectorSection::~PcbPageInspectorSection()
{
    delete m_impl;
    m_impl = nullptr;
}

void PcbPageInspectorSection::UpdateFromStateJson(const nlohmann::json& aState)
{
    if (m_impl) m_impl->updateFromState(aState);
}

void PcbPageInspectorSection::ApplyTheme(bool aDark)
{
    if (m_impl) m_impl->applyTheme(aDark);
}

} // namespace lixteen::wb
