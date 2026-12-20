#include "rigid_flex_inspector_section.h"
#include "inspector_common.h"

#include "../lixteen_mac_widgets.h"
#include "../lixteen_workbench_host.h"
#include "lixteen/pcb/rigid_flex_model.h"

#include <kiway.h>
#include <kiway_player.h>
#include <lixteen_theme_bridge.h>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/dialog.h>
#include <wx/listbox.h>
#include <wx/notebook.h>
#include <wx/sizer.h>
#include <wx/slider.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace lixteen::wb
{

using namespace inspector_detail;
using namespace lixteen::pcb;

namespace
{

wxColour stiffenerSwatchColor(StiffenerMaterial aMat)
{
    const auto s = GetStiffenerVisualStyle(aMat);
    return wxColour(static_cast<unsigned char>(std::clamp(std::lround(s.r * 255.0f), 0L, 255L)),
                    static_cast<unsigned char>(std::clamp(std::lround(s.g * 255.0f), 0L, 255L)),
                    static_cast<unsigned char>(std::clamp(std::lround(s.b * 255.0f), 0L, 255L)));
}

void populateStiffenerMaterialDropdown(MacDropdownButton* aDd)
{
    aDd->Clear();
    const StiffenerMaterial mats[] = {
        StiffenerMaterial::PI,
        StiffenerMaterial::FR4,
        StiffenerMaterial::SUS304,
        StiffenerMaterial::Aluminum,
        StiffenerMaterial::PSA3M,
        StiffenerMaterial::EmiShield
    };
    for (StiffenerMaterial m : mats)
    {
        const auto sty = GetStiffenerVisualStyle(m);
        aDd->Append(wxString::FromUTF8(sty.label_zh), stiffenerSwatchColor(m));
    }
}

std::string fmtMm(double v)
{
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    return std::string(buf);
}

} // namespace

struct RigidFlexInspectorSection::Impl
{
    RigidFlexInspectorSection* owner        = nullptr;
    LIXTEEN_WORKBENCH_HOST*    host         = nullptr;
    KIWAY_PLAYER*              ownerPlayer  = nullptr;
    bool                       dark         = true;
    std::function<void()>      onHeightChanged;

    RigidFlexConfig cfg;
    double          bboxMinX = 0.0;
    double          bboxMinY = 0.0;
    double          bboxMaxX = 60.0;
    double          bboxMaxY = 30.0;
    double          boardThickMm = 1.60;
    std::string     boardPathUtf8;
    int             selectedStiffIdx = -1;
    bool            suppressEvents   = false;
    bool            expanded         = false;

    InspectorSectionHeader* hdr          = nullptr;
    MacCardPanel*           card         = nullptr;
    wxPanel*                detailHost   = nullptr;

    MacDropdownButton*      ddBoardMode  = nullptr;
    MacDropdownButton*      ddPreset     = nullptr;
    MacToolbarButton*       btnDetect    = nullptr;

    MacDropdownButton*      ddCurveMode  = nullptr;
    MacDropdownButton*      ddBendAxis   = nullptr;
    MacDropdownButton*      ddSubdiv     = nullptr;
    MacDropdownButton*      ddAppType    = nullptr;

    wxStaticText*           lblAngleName = nullptr;
    wxSlider*               slAngle      = nullptr;
    wxStaticText*           lblAngleVal  = nullptr;

    wxStaticText*           lblSoftName  = nullptr;
    wxSlider*               slSoft       = nullptr;
    wxStaticText*           lblSoftVal   = nullptr;

    // Inline Stiffener Editor inside Properties
    MacDropdownButton*      ddStiffPick  = nullptr;
    MacDropdownButton*      ddStiffMat   = nullptr;
    MacDropdownButton*      ddStiffSide  = nullptr;
    RoundedInputBox         inpStiffThick;
    MacToolbarButton*       btnAddStiff  = nullptr;
    MacToolbarButton*       btnDelStiff  = nullptr;

    // 3D Options checkboxes
    wxCheckBox*             cbAutoPlay3D = nullptr;
    wxCheckBox*             cbShowStiff  = nullptr;
    wxCheckBox*             cbShowPsa    = nullptr;
    wxCheckBox*             cbShowAxis   = nullptr;

    // Status & DRC & Actions
    wxStaticText*           lblStatus    = nullptr;
    MacToolbarButton*       btnMgrDlg    = nullptr;
    MacToolbarButton*       btnOpen3D    = nullptr;

    std::vector<wxStaticText*>      fieldLabels;
    std::vector<MacDropdownButton*> dropdowns;
    std::vector<MacToolbarButton*>  buttons;

    nlohmann::json sendAction(const nlohmann::json& aReq)
    {
        if (!ownerPlayer)
            return nlohmann::json::object();
        std::string payload = "LIXTEEN_RIGID_FLEX_ACTION:" + aReq.dump();
        ownerPlayer->Kiway().ExpressMail(FRAME_PCB_EDITOR, MAIL_LIXTEEN_RUN_CHECK, payload, ownerPlayer);
        nlohmann::json rep = nlohmann::json::parse(payload, nullptr, false);
        return rep.is_object() ? rep : nlohmann::json::object();
    }

    void pushConfigToBoard(const std::string& aStatusOverride = {})
    {
        if (suppressEvents)
            return;
        const nlohmann::json cfgJson = nlohmann::json::parse(SerializeRigidFlexConfigJson(cfg), nullptr, false);
        const nlohmann::json rep     = sendAction({ { "action", "apply" }, { "config", cfgJson } });
        if (!aStatusOverride.empty())
            setStatusText(aStatusOverride, 0);
        else if (rep.contains("drc") && rep["drc"].is_array())
            updateDrcSummary(rep["drc"]);
    }

    void setStatusText(const std::string& aText, int aSeverity)
    {
        if (!lblStatus)
            return;
        lblStatus->SetLabel(wxString::FromUTF8(aText));
        const SequoiaInspectorColors c = GetSequoiaInspectorColors();
        if (aSeverity >= 2)
            lblStatus->SetForegroundColour(wxColour(220, 38, 38));
        else if (aSeverity == 1)
            lblStatus->SetForegroundColour(wxColour(217, 119, 6));
        else
            lblStatus->SetForegroundColour(c.textSecondary);
        lblStatus->Wrap(std::max(180, owner->GetClientSize().x - owner->FromDIP(34)));
        lblStatus->Show(!aText.empty());
    }

    void updateDrcSummary(const nlohmann::json& aDrcArr)
    {
        if (!aDrcArr.is_array() || aDrcArr.empty())
        {
            setStatusText(cfg.enabled ? "软板配置已同步（打开 3D 视图可实时预览弯折）" : "", 0);
            return;
        }
        int errs = 0, warns = 0;
        std::string firstMsg;
        int firstSev = 0;
        for (const auto& item : aDrcArr)
        {
            if (!item.is_object()) continue;
            const int sev = item.value("severity", 0);
            if (sev >= 2) ++errs;
            else if (sev == 1) ++warns;
            if (firstMsg.empty() || sev > firstSev)
            {
                firstSev = sev;
                firstMsg = item.value("message_zh", std::string());
            }
        }
        std::string prefix;
        if (errs > 0) prefix = "✕ 软板 DRC " + std::to_string(errs) + " 项错误：";
        else if (warns > 0) prefix = "⚠ 软板 DRC " + std::to_string(warns) + " 项告警：";
        else prefix = "✓ 软板 DRC 通过：";
        setStatusText(prefix + firstMsg, firstSev);
    }

    void syncControlsFromConfig()
    {
        suppressEvents = true;

        if (hdr)
        {
            std::string title = "软板 / 补强与 3D 弯折";
            if (cfg.enabled && cfg.board_mode != FlexBoardMode::RigidOnly)
            {
                title += (cfg.board_mode == FlexBoardMode::PureFpc) ? " · FPC" : " · 软硬结合";
                if (!cfg.stiffeners.empty())
                    title += " (" + std::to_string(cfg.stiffeners.size()) + "补强)";
            }
            hdr->SetTitle(title);
        }

        if (ddBoardMode)
            ddBoardMode->SetSelection(static_cast<int>(cfg.board_mode));
        if (ddCurveMode)
            ddCurveMode->SetSelection(static_cast<int>(cfg.curve_profile));
        if (ddBendAxis)
            ddBendAxis->SetSelection(static_cast<int>(cfg.bend_axis));

        if (ddSubdiv)
        {
            int idx = 1;
            if (cfg.bend_subdivisions <= 14) idx = 0;
            else if (cfg.bend_subdivisions <= 28) idx = 1;
            else if (cfg.bend_subdivisions <= 40) idx = 2;
            else idx = 3;
            ddSubdiv->SetSelection(idx);
        }
        if (ddAppType)
            ddAppType->SetSelection(cfg.is_dynamic_application ? 1 : 0);

        const bool isSCurve   = (cfg.curve_profile == BendCurveProfile::SCurve);
        const bool isSmooth   = (cfg.curve_profile == BendCurveProfile::SmoothArc);
        const int  angleVal   = static_cast<int>(std::lround(isSCurve ? cfg.s_curve_amplitude_deg : cfg.arc_total_angle_deg));
        if (lblAngleName)
            lblAngleName->SetLabel(wxString::FromUTF8(isSCurve ? "S 弧幅度" : "总弯曲角"));
        if (slAngle)
        {
            slAngle->SetRange(isSCurve ? -105 : -180, isSCurve ? 105 : 180);
            slAngle->SetValue(std::clamp(angleVal, slAngle->GetMin(), slAngle->GetMax()));
            slAngle->Enable(cfg.curve_profile != BendCurveProfile::ULoop);
        }
        if (lblAngleVal)
        {
            const int v = slAngle ? slAngle->GetValue() : angleVal;
            lblAngleVal->SetLabel(wxString::Format(wxS("%s%d°"), v >= 0 ? "+" : "", v));
        }

        const int softPct = static_cast<int>(std::lround(std::clamp(cfg.arc_softness, 0.0, 1.0) * 100.0));
        if (slSoft)
        {
            slSoft->SetValue(softPct);
            slSoft->Enable(isSmooth);
        }
        if (lblSoftVal)
            lblSoftVal->SetLabel(wxString::Format(wxS("%d%%"), softPct));

        // Stiffener inline selector
        if (ddStiffPick)
        {
            ddStiffPick->Clear();
            for (const auto& s : cfg.stiffeners)
            {
                const auto sty = GetStiffenerVisualStyle(s.material);
                const std::string lbl = s.name + " (" + fmtMm(s.thickness_mm) + "mm)";
                ddStiffPick->Append(wxString::FromUTF8(lbl), stiffenerSwatchColor(s.material));
            }
            if (cfg.stiffeners.empty())
            {
                selectedStiffIdx = -1;
                ddStiffPick->Append(wxString::FromUTF8("暂无补强（点击 + 添加）"));
                ddStiffPick->SetSelection(0);
            }
            else
            {
                if (selectedStiffIdx < 0 || selectedStiffIdx >= static_cast<int>(cfg.stiffeners.size()))
                    selectedStiffIdx = 0;
                ddStiffPick->SetSelection(selectedStiffIdx);
            }
        }

        const bool hasStiff = (selectedStiffIdx >= 0 && selectedStiffIdx < static_cast<int>(cfg.stiffeners.size()));
        if (ddStiffMat)
        {
            ddStiffMat->Enable(hasStiff);
            if (hasStiff)
                ddStiffMat->SetSelection(static_cast<int>(cfg.stiffeners[static_cast<size_t>(selectedStiffIdx)].material));
        }
        if (ddStiffSide)
        {
            ddStiffSide->Enable(hasStiff);
            if (hasStiff)
                ddStiffSide->SetSelection(static_cast<int>(cfg.stiffeners[static_cast<size_t>(selectedStiffIdx)].side));
        }
        if (inpStiffThick.ctrl)
        {
            inpStiffThick.ctrl->Enable(hasStiff);
            inpStiffThick.ctrl->ChangeValue(
                hasStiff ? wxString::FromUTF8(fmtMm(cfg.stiffeners[static_cast<size_t>(selectedStiffIdx)].thickness_mm))
                         : wxString());
        }
        if (btnDelStiff)
            btnDelStiff->Enable(hasStiff);

        if (cbAutoPlay3D) cbAutoPlay3D->SetValue(cfg.auto_play_on_3d_open);
        if (cbShowStiff)  cbShowStiff->SetValue(cfg.show_stiffeners_3d);
        if (cbShowPsa)    cbShowPsa->SetValue(cfg.show_psa_3d);
        if (cbShowAxis)   cbShowAxis->SetValue(cfg.show_bend_overlay);

        const bool flexEnabled = cfg.enabled && (cfg.board_mode != FlexBoardMode::RigidOnly);
        if (detailHost)
            detailHost->Show(flexEnabled);

        suppressEvents = false;
        if (card) card->Layout();
        owner->Layout();
        if (onHeightChanged)
            onHeightChanged();
    }

    void addNewDefaultStiffener()
    {
        if (!cfg.enabled || cfg.board_mode == FlexBoardMode::RigidOnly)
        {
            cfg.enabled    = true;
            cfg.board_mode = FlexBoardMode::PureFpc;
        }
        const double w = std::max(10.0, bboxMaxX - bboxMinX);
        const double h = std::max(6.0, bboxMaxY - bboxMinY);

        StiffenerSpec st;
        st.id           = "S" + std::to_string(cfg.stiffeners.size() + 1);
        st.material     = StiffenerMaterial::PI;
        st.side         = BoardSide::Bottom;
        st.thickness_mm = 0.18;
        st.name         = "PI 补强 " + st.id;
        st.x0_mm        = bboxMinX;
        st.y0_mm        = bboxMinY;
        st.x1_mm        = bboxMinX + w * 0.20;
        st.y1_mm        = bboxMinY + h;

        // If user currently selected a shape/footprint on 2D canvas, auto-adopt its bounding box!
        const nlohmann::json pick = sendAction({ { "action", "pick_selection_rect" } });
        if (pick.value("ok", false))
        {
            st.x0_mm = pick.value("x0_mm", st.x0_mm);
            st.y0_mm = pick.value("y0_mm", st.y0_mm);
            st.x1_mm = pick.value("x1_mm", st.x1_mm);
            st.y1_mm = pick.value("y1_mm", st.y1_mm);
        }

        cfg.stiffeners.push_back(st);
        selectedStiffIdx = static_cast<int>(cfg.stiffeners.size()) - 1;
        syncControlsFromConfig();
        pushConfigToBoard();
    }

    void openFullManagerDialog()
    {
        wxDialog dlg(wxGetTopLevelParent(owner), wxID_ANY,
                     wxString::FromUTF8("软硬结合分区 / 补强材料与分段弯折管理器"),
                     wxDefaultPosition, owner->FromDIP(wxSize(680, 500)),
                     wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);

        RigidFlexConfig draft = cfg;
        if (!draft.enabled || draft.board_mode == FlexBoardMode::RigidOnly)
        {
            draft.enabled    = true;
            draft.board_mode = FlexBoardMode::RigidFlex;
        }

        auto* root = new wxBoxSizer(wxVERTICAL);
        auto* nb   = new wxNotebook(&dlg, wxID_ANY);

        // ---- Tab 1: Stiffeners (PI / FR4 / SUS304 / Al / 3M PSA / EMI) ----
        auto* pStiff = new wxPanel(nb);
        auto* stSz   = new wxBoxSizer(wxHORIZONTAL);
        auto* stList = new wxListBox(pStiff, wxID_ANY);
        auto* stRight = new wxBoxSizer(wxVERTICAL);

        auto* stNameInp  = new wxTextCtrl(pStiff, wxID_ANY);
        auto* stMatDd    = new MacDropdownButton(pStiff, dark, 24);
        populateStiffenerMaterialDropdown(stMatDd);
        auto* stSideDd   = new MacDropdownButton(pStiff, dark, 24);
        stSideDd->Append(wxString::FromUTF8("顶面 (Top)"));
        stSideDd->Append(wxString::FromUTF8("底面 (Bottom)"));
        auto* stThickInp = new wxTextCtrl(pStiff, wxID_ANY);
        auto* stX0Inp    = new wxTextCtrl(pStiff, wxID_ANY);
        auto* stY0Inp    = new wxTextCtrl(pStiff, wxID_ANY);
        auto* stX1Inp    = new wxTextCtrl(pStiff, wxID_ANY);
        auto* stY1Inp    = new wxTextCtrl(pStiff, wxID_ANY);

        auto addPair = [&](wxSizer* aParent, wxWindow* aWin, const char* aLbl, wxWindow* aCtrl)
        {
            auto* r = new wxBoxSizer(wxHORIZONTAL);
            auto* l = new wxStaticText(aWin, wxID_ANY, wxString::FromUTF8(aLbl),
                                       wxDefaultPosition, owner->FromDIP(wxSize(84, -1)));
            r->Add(l, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, owner->FromDIP(6));
            r->Add(aCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
            aParent->Add(r, 0, wxEXPAND | wxBOTTOM, owner->FromDIP(6));
        };

        addPair(stRight, pStiff, "补强名称", stNameInp);
        addPair(stRight, pStiff, "补强材料", stMatDd);
        addPair(stRight, pStiff, "贴附板面", stSideDd);
        addPair(stRight, pStiff, "厚度 (mm)", stThickInp);
        addPair(stRight, pStiff, "起点 X0 (mm)", stX0Inp);
        addPair(stRight, pStiff, "起点 Y0 (mm)", stY0Inp);
        addPair(stRight, pStiff, "终点 X1 (mm)", stX1Inp);
        addPair(stRight, pStiff, "终点 Y1 (mm)", stY1Inp);

        auto* stBtnRow = new wxBoxSizer(wxHORIZONTAL);
        auto* stAddBn  = new wxButton(pStiff, wxID_ANY, wxString::FromUTF8("+ 新增补强"));
        auto* stPickBn = new wxButton(pStiff, wxID_ANY, wxString::FromUTF8("拾取选中图元区域"));
        auto* stDelBn  = new wxButton(pStiff, wxID_ANY, wxString::FromUTF8("删除当前"));
        stBtnRow->Add(stAddBn, 0, wxRIGHT, owner->FromDIP(6));
        stBtnRow->Add(stPickBn, 0, wxRIGHT, owner->FromDIP(6));
        stBtnRow->Add(stDelBn, 0);
        stRight->Add(stBtnRow, 0, wxTOP, owner->FromDIP(6));

        stSz->Add(stList, 1, wxEXPAND | wxALL, owner->FromDIP(8));
        stSz->Add(stRight, 2, wxEXPAND | wxALL, owner->FromDIP(8));
        pStiff->SetSizer(stSz);

        // ---- Tab 2: Regions (Rigid / Flex) ----
        auto* pReg   = new wxPanel(nb);
        auto* rgSz   = new wxBoxSizer(wxHORIZONTAL);
        auto* rgList = new wxListBox(pReg, wxID_ANY);
        auto* rgRight = new wxBoxSizer(wxVERTICAL);

        auto* rgNameInp  = new wxTextCtrl(pReg, wxID_ANY);
        auto* rgKindDd   = new MacDropdownButton(pReg, dark, 24);
        rgKindDd->Append(wxString::FromUTF8("刚性区 (Rigid FR4)"), wxColour(30, 107, 67));
        rgKindDd->Append(wxString::FromUTF8("柔性区 (Flex PI)"), wxColour(209, 142, 29));
        auto* rgThickInp = new wxTextCtrl(pReg, wxID_ANY);
        auto* rgColorDd  = new MacDropdownButton(pReg, dark, 24);
        rgColorDd->Append(wxString::FromUTF8("经典琥珀黄 PI (#D18E1D)"), wxColour(209, 142, 29));
        rgColorDd->Append(wxString::FromUTF8("标准绿油 FR4 (#1E6B43)"), wxColour(30, 107, 67));
        rgColorDd->Append(wxString::FromUTF8("哑光黑油 (#1E293B)"), wxColour(30, 41, 59));
        rgColorDd->Append(wxString::FromUTF8("亮白覆盖膜 (#F1F5F9)"), wxColour(241, 245, 249));
        auto* rgX0Inp    = new wxTextCtrl(pReg, wxID_ANY);
        auto* rgY0Inp    = new wxTextCtrl(pReg, wxID_ANY);
        auto* rgX1Inp    = new wxTextCtrl(pReg, wxID_ANY);
        auto* rgY1Inp    = new wxTextCtrl(pReg, wxID_ANY);

        addPair(rgRight, pReg, "分区名称", rgNameInp);
        addPair(rgRight, pReg, "分区属性", rgKindDd);
        addPair(rgRight, pReg, "区域厚度(mm)", rgThickInp);
        addPair(rgRight, pReg, "阻焊/覆盖膜", rgColorDd);
        addPair(rgRight, pReg, "起点 X0 (mm)", rgX0Inp);
        addPair(rgRight, pReg, "起点 Y0 (mm)", rgY0Inp);
        addPair(rgRight, pReg, "终点 X1 (mm)", rgX1Inp);
        addPair(rgRight, pReg, "终点 Y1 (mm)", rgY1Inp);

        auto* rgBtnRow = new wxBoxSizer(wxHORIZONTAL);
        auto* rgAddBn  = new wxButton(pReg, wxID_ANY, wxString::FromUTF8("+ 新增分区"));
        auto* rgPickBn = new wxButton(pReg, wxID_ANY, wxString::FromUTF8("拾取选中图元区域"));
        auto* rgDelBn  = new wxButton(pReg, wxID_ANY, wxString::FromUTF8("删除当前"));
        rgBtnRow->Add(rgAddBn, 0, wxRIGHT, owner->FromDIP(6));
        rgBtnRow->Add(rgPickBn, 0, wxRIGHT, owner->FromDIP(6));
        rgBtnRow->Add(rgDelBn, 0);
        rgRight->Add(rgBtnRow, 0, wxTOP, owner->FromDIP(6));

        rgSz->Add(rgList, 1, wxEXPAND | wxALL, owner->FromDIP(8));
        rgSz->Add(rgRight, 2, wxEXPAND | wxALL, owner->FromDIP(8));
        pReg->SetSizer(rgSz);

        // ---- Tab 3: Segmented Bend Lines ----
        auto* pBend   = new wxPanel(nb);
        auto* bdSz    = new wxBoxSizer(wxHORIZONTAL);
        auto* bdList  = new wxListBox(pBend, wxID_ANY);
        auto* bdRight = new wxBoxSizer(wxVERTICAL);

        auto* bdNameInp   = new wxTextCtrl(pBend, wxID_ANY);
        auto* bdPosInp    = new wxTextCtrl(pBend, wxID_ANY);
        auto* bdAngleInp  = new wxTextCtrl(pBend, wxID_ANY);
        auto* bdRadiusInp = new wxTextCtrl(pBend, wxID_ANY);
        auto* bdEnCb      = new wxCheckBox(pBend, wxID_ANY, wxString::FromUTF8("启用该分段弯折线"));

        addPair(bdRight, pBend, "分段名称", bdNameInp);
        addPair(bdRight, pBend, "折线坐标(mm)", bdPosInp);
        addPair(bdRight, pBend, "弯折角度(°)", bdAngleInp);
        addPair(bdRight, pBend, "弯折半径(mm)", bdRadiusInp);
        bdRight->Add(bdEnCb, 0, wxBOTTOM, owner->FromDIP(8));

        auto* bdBtnRow = new wxBoxSizer(wxHORIZONTAL);
        auto* bdAddBn  = new wxButton(pBend, wxID_ANY, wxString::FromUTF8("+ 新增弯折段"));
        auto* bdDelBn  = new wxButton(pBend, wxID_ANY, wxString::FromUTF8("删除当前"));
        bdBtnRow->Add(bdAddBn, 0, wxRIGHT, owner->FromDIP(6));
        bdBtnRow->Add(bdDelBn, 0);
        bdRight->Add(bdBtnRow, 0, wxTOP, owner->FromDIP(4));

        bdSz->Add(bdList, 1, wxEXPAND | wxALL, owner->FromDIP(8));
        bdSz->Add(bdRight, 2, wxEXPAND | wxALL, owner->FromDIP(8));
        pBend->SetSizer(bdSz);

        nb->AddPage(pStiff, wxString::FromUTF8("补强板与背胶"));
        nb->AddPage(pReg,   wxString::FromUTF8("刚性 / 柔性分区"));
        nb->AddPage(pBend,  wxString::FromUTF8("分段弯折线"));

        root->Add(nb, 1, wxEXPAND | wxALL, owner->FromDIP(10));

        auto* foot = new wxBoxSizer(wxHORIZONTAL);
        auto* cancelBn = new wxButton(&dlg, wxID_CANCEL, wxString::FromUTF8("取消"));
        auto* okBn     = new wxButton(&dlg, wxID_OK, wxString::FromUTF8("保存并应用到 2D / 3D"));
        okBn->SetDefault();
        foot->AddStretchSpacer(1);
        foot->Add(cancelBn, 0, wxRIGHT, owner->FromDIP(8));
        foot->Add(okBn, 0);
        root->Add(foot, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, owner->FromDIP(12));

        // ---- Sync helpers for Dialog ----
        bool dlgSync = false;
        int  stSel = 0, rgSel = 0, bdSel = 0;

        auto refreshStiffList = [&](int aKeepSel)
        {
            dlgSync = true;
            stList->Clear();
            for (const auto& s : draft.stiffeners)
                stList->Append(wxString::FromUTF8(s.name + " [" + GetStiffenerVisualStyle(s.material).short_code + "]"));
            if (draft.stiffeners.empty())
            {
                stSel = -1;
            }
            else
            {
                stSel = std::clamp(aKeepSel, 0, static_cast<int>(draft.stiffeners.size()) - 1);
                stList->SetSelection(stSel);
                const auto& s = draft.stiffeners[static_cast<size_t>(stSel)];
                stNameInp->ChangeValue(wxString::FromUTF8(s.name));
                stMatDd->SetSelection(static_cast<int>(s.material));
                stSideDd->SetSelection(static_cast<int>(s.side));
                stThickInp->ChangeValue(wxString::FromUTF8(fmtMm(s.thickness_mm)));
                stX0Inp->ChangeValue(wxString::FromUTF8(fmtMm(s.x0_mm)));
                stY0Inp->ChangeValue(wxString::FromUTF8(fmtMm(s.y0_mm)));
                stX1Inp->ChangeValue(wxString::FromUTF8(fmtMm(s.x1_mm)));
                stY1Inp->ChangeValue(wxString::FromUTF8(fmtMm(s.y1_mm)));
            }
            dlgSync = false;
        };

        auto commitStiffFields = [&]()
        {
            if (dlgSync || stSel < 0 || stSel >= static_cast<int>(draft.stiffeners.size())) return;
            auto& s = draft.stiffeners[static_cast<size_t>(stSel)];
            s.name  = SafeUtf8(stNameInp->GetValue());
            if (stMatDd->GetSelection() >= 0) s.material = static_cast<StiffenerMaterial>(stMatDd->GetSelection());
            if (stSideDd->GetSelection() >= 0) s.side    = static_cast<BoardSide>(stSideDd->GetSelection());
            double v = 0;
            if (ParseDoubleFlexible(SafeUtf8(stThickInp->GetValue()), v) && v > 0.005) s.thickness_mm = v;
            if (ParseDoubleFlexible(SafeUtf8(stX0Inp->GetValue()), v)) s.x0_mm = v;
            if (ParseDoubleFlexible(SafeUtf8(stY0Inp->GetValue()), v)) s.y0_mm = v;
            if (ParseDoubleFlexible(SafeUtf8(stX1Inp->GetValue()), v)) s.x1_mm = v;
            if (ParseDoubleFlexible(SafeUtf8(stY1Inp->GetValue()), v)) s.y1_mm = v;
            stList->SetString(static_cast<unsigned int>(stSel),
                              wxString::FromUTF8(s.name + " [" + GetStiffenerVisualStyle(s.material).short_code + "]"));
        };

        auto refreshRegList = [&](int aKeepSel)
        {
            dlgSync = true;
            rgList->Clear();
            for (const auto& r : draft.regions)
                rgList->Append(wxString::FromUTF8(r.name + (r.kind == RegionKind::Flex ? " [柔]" : " [刚]")));
            if (draft.regions.empty())
            {
                rgSel = -1;
            }
            else
            {
                rgSel = std::clamp(aKeepSel, 0, static_cast<int>(draft.regions.size()) - 1);
                rgList->SetSelection(rgSel);
                const auto& r = draft.regions[static_cast<size_t>(rgSel)];
                rgNameInp->ChangeValue(wxString::FromUTF8(r.name));
                rgKindDd->SetSelection(static_cast<int>(r.kind));
                rgThickInp->ChangeValue(wxString::FromUTF8(fmtMm(r.thickness_mm)));
                int cIdx = (r.kind == RegionKind::Flex) ? 0 : 1;
                if (r.coverlay_color_hex == "#1E293B") cIdx = 2;
                else if (r.coverlay_color_hex == "#F1F5F9") cIdx = 3;
                rgColorDd->SetSelection(cIdx);
                rgX0Inp->ChangeValue(wxString::FromUTF8(fmtMm(r.x0_mm)));
                rgY0Inp->ChangeValue(wxString::FromUTF8(fmtMm(r.y0_mm)));
                rgX1Inp->ChangeValue(wxString::FromUTF8(fmtMm(r.x1_mm)));
                rgY1Inp->ChangeValue(wxString::FromUTF8(fmtMm(r.y1_mm)));
            }
            dlgSync = false;
        };

        auto commitRegFields = [&]()
        {
            if (dlgSync || rgSel < 0 || rgSel >= static_cast<int>(draft.regions.size())) return;
            auto& r = draft.regions[static_cast<size_t>(rgSel)];
            r.name  = SafeUtf8(rgNameInp->GetValue());
            if (rgKindDd->GetSelection() >= 0) r.kind = static_cast<RegionKind>(rgKindDd->GetSelection());
            static const char* kColHex[4] = { "#D18E1D", "#1E6B43", "#1E293B", "#F1F5F9" };
            if (rgColorDd->GetSelection() >= 0 && rgColorDd->GetSelection() < 4)
                r.coverlay_color_hex = kColHex[rgColorDd->GetSelection()];
            double v = 0;
            if (ParseDoubleFlexible(SafeUtf8(rgThickInp->GetValue()), v) && v >= 0.04) r.thickness_mm = v;
            if (ParseDoubleFlexible(SafeUtf8(rgX0Inp->GetValue()), v)) r.x0_mm = v;
            if (ParseDoubleFlexible(SafeUtf8(rgY0Inp->GetValue()), v)) r.y0_mm = v;
            if (ParseDoubleFlexible(SafeUtf8(rgX1Inp->GetValue()), v)) r.x1_mm = v;
            if (ParseDoubleFlexible(SafeUtf8(rgY1Inp->GetValue()), v)) r.y1_mm = v;
            rgList->SetString(static_cast<unsigned int>(rgSel),
                              wxString::FromUTF8(r.name + (r.kind == RegionKind::Flex ? " [柔]" : " [刚]")));
        };

        auto refreshBendList = [&](int aKeepSel)
        {
            dlgSync = true;
            bdList->Clear();
            for (const auto& b : draft.bend_lines)
                bdList->Append(wxString::FromUTF8(b.name + " (" + std::to_string(static_cast<int>(std::lround(b.angle_deg))) + "°)"));
            if (draft.bend_lines.empty())
            {
                bdSel = -1;
            }
            else
            {
                bdSel = std::clamp(aKeepSel, 0, static_cast<int>(draft.bend_lines.size()) - 1);
                bdList->SetSelection(bdSel);
                const auto& b = draft.bend_lines[static_cast<size_t>(bdSel)];
                bdNameInp->ChangeValue(wxString::FromUTF8(b.name));
                bdPosInp->ChangeValue(wxString::FromUTF8(fmtMm(b.axis_pos_mm)));
                bdAngleInp->ChangeValue(wxString::FromUTF8(fmtMm(b.angle_deg)));
                bdRadiusInp->ChangeValue(wxString::FromUTF8(fmtMm(b.radius_mm)));
                bdEnCb->SetValue(b.enabled);
            }
            dlgSync = false;
        };

        auto commitBendFields = [&]()
        {
            if (dlgSync || bdSel < 0 || bdSel >= static_cast<int>(draft.bend_lines.size())) return;
            auto& b = draft.bend_lines[static_cast<size_t>(bdSel)];
            b.name  = SafeUtf8(bdNameInp->GetValue());
            b.enabled = bdEnCb->GetValue();
            double v = 0;
            if (ParseDoubleFlexible(SafeUtf8(bdPosInp->GetValue()), v)) b.axis_pos_mm = v;
            if (ParseDoubleFlexible(SafeUtf8(bdAngleInp->GetValue()), v)) b.angle_deg = std::clamp(v, -180.0, 180.0);
            if (ParseDoubleFlexible(SafeUtf8(bdRadiusInp->GetValue()), v) && v >= 0.25) b.radius_mm = v;
            bdList->SetString(static_cast<unsigned int>(bdSel),
                              wxString::FromUTF8(b.name + " (" + std::to_string(static_cast<int>(std::lround(b.angle_deg))) + "°)"));
        };

        // Bind Stiffener tab events
        stList->Bind(wxEVT_LISTBOX, [&](wxCommandEvent&) { commitStiffFields(); refreshStiffList(stList->GetSelection()); });
        for (auto* tc : { stNameInp, stThickInp, stX0Inp, stY0Inp, stX1Inp, stY1Inp })
            tc->Bind(wxEVT_TEXT, [&](wxCommandEvent&) { commitStiffFields(); });
        stMatDd->SetOnChanged([&](int idx)
        {
            if (dlgSync || stSel < 0 || stSel >= static_cast<int>(draft.stiffeners.size())) return;
            const auto m = static_cast<StiffenerMaterial>(std::clamp(idx, 0, 5));
            draft.stiffeners[static_cast<size_t>(stSel)].material     = m;
            draft.stiffeners[static_cast<size_t>(stSel)].thickness_mm = GetStiffenerVisualStyle(m).default_thickness_mm;
            stThickInp->ChangeValue(wxString::FromUTF8(fmtMm(draft.stiffeners[static_cast<size_t>(stSel)].thickness_mm)));
            commitStiffFields();
        });
        stSideDd->SetOnChanged([&](int) { commitStiffFields(); });
        stAddBn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
        {
            commitStiffFields();
            StiffenerSpec s;
            s.id = "S" + std::to_string(draft.stiffeners.size() + 1);
            s.name = "PI 补强 " + s.id;
            s.x0_mm = bboxMinX; s.y0_mm = bboxMinY;
            s.x1_mm = bboxMinX + (bboxMaxX - bboxMinX) * 0.20; s.y1_mm = bboxMaxY;
            draft.stiffeners.push_back(s);
            refreshStiffList(static_cast<int>(draft.stiffeners.size()) - 1);
        });
        stPickBn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
        {
            if (stSel < 0 || stSel >= static_cast<int>(draft.stiffeners.size())) return;
            const nlohmann::json pick = sendAction({ { "action", "pick_selection_rect" } });
            if (pick.value("ok", false))
            {
                auto& s = draft.stiffeners[static_cast<size_t>(stSel)];
                s.x0_mm = pick.value("x0_mm", s.x0_mm);
                s.y0_mm = pick.value("y0_mm", s.y0_mm);
                s.x1_mm = pick.value("x1_mm", s.x1_mm);
                s.y1_mm = pick.value("y1_mm", s.y1_mm);
                refreshStiffList(stSel);
            }
        });
        stDelBn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
        {
            if (stSel < 0 || stSel >= static_cast<int>(draft.stiffeners.size())) return;
            draft.stiffeners.erase(draft.stiffeners.begin() + stSel);
            refreshStiffList(std::max(0, stSel - 1));
        });

        // Bind Region tab events
        rgList->Bind(wxEVT_LISTBOX, [&](wxCommandEvent&) { commitRegFields(); refreshRegList(rgList->GetSelection()); });
        for (auto* tc : { rgNameInp, rgThickInp, rgX0Inp, rgY0Inp, rgX1Inp, rgY1Inp })
            tc->Bind(wxEVT_TEXT, [&](wxCommandEvent&) { commitRegFields(); });
        rgKindDd->SetOnChanged([&](int idx)
        {
            if (dlgSync || rgSel < 0 || rgSel >= static_cast<int>(draft.regions.size())) return;
            auto& r = draft.regions[static_cast<size_t>(rgSel)];
            r.kind = static_cast<RegionKind>(std::clamp(idx, 0, 1));
            r.thickness_mm = (r.kind == RegionKind::Flex) ? 0.14 : boardThickMm;
            r.coverlay_color_hex = (r.kind == RegionKind::Flex) ? "#D18E1D" : "#1E6B43";
            refreshRegList(rgSel);
        });
        rgColorDd->SetOnChanged([&](int) { commitRegFields(); });
        rgAddBn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
        {
            commitRegFields();
            BoardRegionSpec r;
            r.id = "F" + std::to_string(draft.regions.size() + 1);
            r.name = "柔性区 " + r.id;
            r.kind = RegionKind::Flex;
            r.thickness_mm = 0.14;
            r.coverlay_color_hex = "#D18E1D";
            r.x0_mm = bboxMinX + (bboxMaxX - bboxMinX) * 0.30; r.y0_mm = bboxMinY;
            r.x1_mm = bboxMinX + (bboxMaxX - bboxMinX) * 0.70; r.y1_mm = bboxMaxY;
            draft.regions.push_back(r);
            refreshRegList(static_cast<int>(draft.regions.size()) - 1);
        });
        rgPickBn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
        {
            if (rgSel < 0 || rgSel >= static_cast<int>(draft.regions.size())) return;
            const nlohmann::json pick = sendAction({ { "action", "pick_selection_rect" } });
            if (pick.value("ok", false))
            {
                auto& r = draft.regions[static_cast<size_t>(rgSel)];
                r.x0_mm = pick.value("x0_mm", r.x0_mm);
                r.y0_mm = pick.value("y0_mm", r.y0_mm);
                r.x1_mm = pick.value("x1_mm", r.x1_mm);
                r.y1_mm = pick.value("y1_mm", r.y1_mm);
                refreshRegList(rgSel);
            }
        });
        rgDelBn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
        {
            if (rgSel < 0 || rgSel >= static_cast<int>(draft.regions.size())) return;
            draft.regions.erase(draft.regions.begin() + rgSel);
            refreshRegList(std::max(0, rgSel - 1));
        });

        // Bind Bend line tab events
        bdList->Bind(wxEVT_LISTBOX, [&](wxCommandEvent&) { commitBendFields(); refreshBendList(bdList->GetSelection()); });
        for (auto* tc : { bdNameInp, bdPosInp, bdAngleInp, bdRadiusInp })
            tc->Bind(wxEVT_TEXT, [&](wxCommandEvent&) { commitBendFields(); });
        bdEnCb->Bind(wxEVT_CHECKBOX, [&](wxCommandEvent&) { commitBendFields(); });
        bdAddBn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
        {
            commitBendFields();
            const double mid = (draft.bend_axis == BendAxisDirection::AlongX)
                                   ? 0.5 * (bboxMinX + bboxMaxX)
                                   : 0.5 * (bboxMinY + bboxMaxY);
            BendLineSpec b;
            b.id = "B" + std::to_string(draft.bend_lines.size() + 1);
            b.name = "分段弯折 " + b.id;
            b.axis_pos_mm = mid;
            b.angle_deg   = 90.0;
            b.radius_mm   = 2.5;
            draft.bend_lines.push_back(b);
            refreshBendList(static_cast<int>(draft.bend_lines.size()) - 1);
        });
        bdDelBn->Bind(wxEVT_BUTTON, [&](wxCommandEvent&)
        {
            if (bdSel < 0 || bdSel >= static_cast<int>(draft.bend_lines.size())) return;
            draft.bend_lines.erase(draft.bend_lines.begin() + bdSel);
            refreshBendList(std::max(0, bdSel - 1));
        });

        refreshStiffList(0);
        refreshRegList(0);
        refreshBendList(0);

        dlg.SetSizer(root);
        dlg.SetMinSize(owner->FromDIP(wxSize(600, 440)));
        dlg.Layout();
        dlg.CentreOnParent();
        LixteenApplyRecursiveDialogTheme(&dlg, true);

        if (dlg.ShowModal() == wxID_OK)
        {
            commitStiffFields();
            commitRegFields();
            commitBendFields();
            cfg = std::move(draft);
            syncControlsFromConfig();
            pushConfigToBoard();
        }
    }
};

RigidFlexInspectorSection::RigidFlexInspectorSection(wxWindow*               aParent,
                                                     LIXTEEN_WORKBENCH_HOST* aHost,
                                                     KIWAY_PLAYER*           aOwnerPlayer,
                                                     bool                    aDark,
                                                     std::function<void()>   aOnHeightChanged)
    : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTAB_TRAVERSAL | wxNO_BORDER)
    , m_impl(new Impl())
{
    m_impl->owner           = this;
    m_impl->host            = aHost;
    m_impl->ownerPlayer     = aOwnerPlayer;
    m_impl->dark            = aDark;
    m_impl->onHeightChanged = std::move(aOnHeightChanged);

    auto* root = new wxBoxSizer(wxVERTICAL);

    m_impl->hdr = new InspectorSectionHeader(
        this, "软板 / 补强与 3D 弯折", aDark, false,
        [this](bool aExp)
        {
            wxWindow* lockWin = GetParent() ? GetParent() : static_cast<wxWindow*>(this);
            wxWindowUpdateLocker lock(lockWin);
            m_impl->expanded = aExp;
            if (m_impl->card) m_impl->card->Show(aExp);
            Layout();
            if (m_impl->onHeightChanged) m_impl->onHeightChanged();
        });
    root->Add(m_impl->hdr, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    m_impl->card = new MacCardPanel(this, 10);
    auto* cSz    = new wxBoxSizer(wxVERTICAL);

    auto addRow = [&](wxWindow* aHostWin, wxSizer* aDest, const char* aLbl, wxWindow* aCtrl)
    {
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        auto* lbl = new wxStaticText(aHostWin, wxID_ANY, wxString::FromUTF8(aLbl),
                                     wxDefaultPosition, FromDIP(wxSize(68, -1)));
        m_impl->fieldLabels.push_back(lbl);
        row->Add(lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        row->Add(aCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        aDest->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(5));
    };

    // Row 1: Board Mode
    m_impl->ddBoardMode = new MacDropdownButton(m_impl->card, aDark, 24);
    m_impl->ddBoardMode->Append(wxString::FromUTF8("标准刚性板 (Rigid)"), wxColour(30, 107, 67));
    m_impl->ddBoardMode->Append(wxString::FromUTF8("纯软板 (FPC 排线)"), wxColour(209, 142, 29));
    m_impl->ddBoardMode->Append(wxString::FromUTF8("软硬结合板 (Rigid-Flex)"), wxColour(0, 122, 255));
    m_impl->ddBoardMode->SetSelection(0);
    m_impl->ddBoardMode->SetOnChanged([this](int idx)
    {
        if (m_impl->suppressEvents) return;
        m_impl->cfg.board_mode = static_cast<FlexBoardMode>(std::clamp(idx, 0, 2));
        m_impl->cfg.enabled    = (m_impl->cfg.board_mode != FlexBoardMode::RigidOnly);
        if (m_impl->cfg.enabled && m_impl->cfg.regions.empty())
        {
            const std::string preset = (m_impl->cfg.board_mode == FlexBoardMode::PureFpc)
                                           ? "pure_fpc_zif"
                                           : "rigid_flex_4r2f";
            m_impl->cfg = MakePresetRigidFlexConfig(preset, m_impl->bboxMinX, m_impl->bboxMinY,
                                                    m_impl->bboxMaxX, m_impl->bboxMaxY, m_impl->boardThickMm);
        }
        m_impl->syncControlsFromConfig();
        m_impl->pushConfigToBoard();
    });
    m_impl->dropdowns.push_back(m_impl->ddBoardMode);
    addRow(m_impl->card, cSz, "板卡模式", m_impl->ddBoardMode);

    // Row 2: Smart Detect + Quick Preset
    auto* topActRow = new wxBoxSizer(wxHORIZONTAL);
    m_impl->btnDetect = new MacToolbarButton(m_impl->card, wxID_ANY, wxString::FromUTF8("智能识别软板"),
                                             MacIconId::None, MacButtonVariant::Capsule);
    m_impl->btnDetect->SetMinHeightDip(24);
    m_impl->btnDetect->SetFlexibleWidth(true, 62);
    m_impl->btnDetect->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        const nlohmann::json rep = m_impl->sendAction({ { "action", "detect" } });
        if (rep.value("ok", false))
        {
            if (rep.value("detected", false) && rep.contains("config"))
            {
                DeserializeRigidFlexConfigJson(rep["config"].dump(), m_impl->cfg);
                m_impl->syncControlsFromConfig();
            }
            m_impl->setStatusText(rep.value("summary_zh", std::string("已完成识别")),
                                  rep.value("detected", false) ? 0 : 1);
            if (m_impl->onHeightChanged) m_impl->onHeightChanged();
        }
    });
    m_impl->buttons.push_back(m_impl->btnDetect);

    m_impl->ddPreset = new MacDropdownButton(m_impl->card, aDark, 24);
    m_impl->ddPreset->Append(wxString::FromUTF8("套用快捷模板..."));
    m_impl->ddPreset->Append(wxString::FromUTF8("软硬结合板 (4R+2F)"));
    m_impl->ddPreset->Append(wxString::FromUTF8("FPC 排线 + ZIF/钢片补强"));
    m_impl->ddPreset->Append(wxString::FromUTF8("Z 型双软桥软硬板"));
    m_impl->ddPreset->SetSelection(0);
    m_impl->ddPreset->SetOnChanged([this](int idx)
    {
        if (m_impl->suppressEvents || idx <= 0) return;
        const char* pid = (idx == 1) ? "rigid_flex_4r2f" : (idx == 2 ? "pure_fpc_zif" : "z_fold_dual");
        m_impl->cfg = MakePresetRigidFlexConfig(pid, m_impl->bboxMinX, m_impl->bboxMinY,
                                                m_impl->bboxMaxX, m_impl->bboxMaxY, m_impl->boardThickMm);
        m_impl->ddPreset->SetSelection(0);
        m_impl->syncControlsFromConfig();
        m_impl->pushConfigToBoard();
    });
    m_impl->dropdowns.push_back(m_impl->ddPreset);

    topActRow->Add(m_impl->btnDetect, 1, wxRIGHT, FromDIP(5));
    topActRow->Add(m_impl->ddPreset, 1);
    cSz->Add(topActRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

    // ---- Detail Host (shown when FPC or Rigid-Flex is active) ----
    m_impl->detailHost = new wxPanel(m_impl->card, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
    auto* dSz = new wxBoxSizer(wxVERTICAL);

    // Curve profile (Arc / S-Curve / U-Loop / Segmented FoldLine)
    m_impl->ddCurveMode = new MacDropdownButton(m_impl->detailHost, aDark, 24);
    m_impl->ddCurveMode->Append(wxString::FromUTF8("整段圆弧（自然大弧）"));
    m_impl->ddCurveMode->Append(wxString::FromUTF8("S 型圆弧（平行错层）"));
    m_impl->ddCurveMode->Append(wxString::FromUTF8("U 型自然环（180°）"));
    m_impl->ddCurveMode->Append(wxString::FromUTF8("分段折弯（多段 R）"));
    m_impl->ddCurveMode->SetOnChanged([this](int idx)
    {
        if (m_impl->suppressEvents) return;
        m_impl->cfg.curve_profile = static_cast<BendCurveProfile>(std::clamp(idx, 0, 3));
        m_impl->syncControlsFromConfig();
        m_impl->pushConfigToBoard();
    });
    m_impl->dropdowns.push_back(m_impl->ddCurveMode);
    addRow(m_impl->detailHost, dSz, "弯折形态", m_impl->ddCurveMode);

    // Bend axis & mesh subdivisions
    auto* axRow = new wxBoxSizer(wxHORIZONTAL);
    m_impl->ddBendAxis = new MacDropdownButton(m_impl->detailHost, aDark, 24);
    m_impl->ddBendAxis->Append(wxString::FromUTF8("沿 X 轴弯折"));
    m_impl->ddBendAxis->Append(wxString::FromUTF8("沿 Y 轴弯折"));
    m_impl->ddBendAxis->SetOnChanged([this](int idx)
    {
        if (m_impl->suppressEvents) return;
        m_impl->cfg.bend_axis = static_cast<BendAxisDirection>(std::clamp(idx, 0, 1));
        m_impl->pushConfigToBoard();
    });
    m_impl->dropdowns.push_back(m_impl->ddBendAxis);

    m_impl->ddSubdiv = new MacDropdownButton(m_impl->detailHost, aDark, 24);
    m_impl->ddSubdiv->Append(wxString::FromUTF8("12 段（分段折面）"));
    m_impl->ddSubdiv->Append(wxString::FromUTF8("24 段（标准圆弧）"));
    m_impl->ddSubdiv->Append(wxString::FromUTF8("36 段（高精度弧）"));
    m_impl->ddSubdiv->Append(wxString::FromUTF8("48 段（超顺滑弧）"));
    m_impl->ddSubdiv->SetOnChanged([this](int idx)
    {
        if (m_impl->suppressEvents) return;
        static constexpr int kSub[4] = { 12, 24, 36, 48 };
        m_impl->cfg.bend_subdivisions = kSub[std::clamp(idx, 0, 3)];
        m_impl->pushConfigToBoard();
    });
    m_impl->dropdowns.push_back(m_impl->ddSubdiv);

    axRow->Add(m_impl->ddBendAxis, 1, wxRIGHT, FromDIP(5));
    axRow->Add(m_impl->ddSubdiv, 1);
    dSz->Add(axRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

    // Angle slider
    {
        // Clamp slider & label widths so narrow sidebars never clip +180° / 72% / 删除
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        m_impl->lblAngleName = new wxStaticText(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("总弯曲"),
                                                wxDefaultPosition, FromDIP(wxSize(48, -1)));
        LixteenSetWindowFontRole(m_impl->lblAngleName, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        m_impl->fieldLabels.push_back(m_impl->lblAngleName);
        m_impl->slAngle = new wxSlider(m_impl->detailHost, wxID_ANY, 120, -180, 180);
        m_impl->slAngle->SetMinSize(FromDIP(wxSize(48, 22)));
        m_impl->lblAngleVal = new wxStaticText(m_impl->detailHost, wxID_ANY, wxS("+120°"),
                                               wxDefaultPosition, FromDIP(wxSize(46, -1)), wxALIGN_RIGHT);
        LixteenSetWindowFontRole(m_impl->lblAngleVal, LIXTEEN_FONT_ROLE::MONO_CODE, wxFONTWEIGHT_SEMIBOLD);
        m_impl->fieldLabels.push_back(m_impl->lblAngleVal);
        m_impl->slAngle->Bind(wxEVT_SLIDER, [this](wxCommandEvent&)
        {
            if (m_impl->suppressEvents) return;
            const int v = m_impl->slAngle->GetValue();
            if (m_impl->cfg.curve_profile == BendCurveProfile::SCurve)
                m_impl->cfg.s_curve_amplitude_deg = static_cast<double>(v);
            else
                m_impl->cfg.arc_total_angle_deg = static_cast<double>(v);
            m_impl->lblAngleVal->SetLabel(wxString::Format(wxS("%s%d°"), v >= 0 ? "+" : "", v));
            m_impl->pushConfigToBoard();
        });
        row->Add(m_impl->lblAngleName, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        row->Add(m_impl->slAngle, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        row->Add(m_impl->lblAngleVal, 0, wxALIGN_CENTER_VERTICAL);
        dSz->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
    }

    // Softness slider
    {
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        m_impl->lblSoftName = new wxStaticText(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("弧柔和"),
                                               wxDefaultPosition, FromDIP(wxSize(48, -1)));
        LixteenSetWindowFontRole(m_impl->lblSoftName, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        m_impl->fieldLabels.push_back(m_impl->lblSoftName);
        m_impl->slSoft = new wxSlider(m_impl->detailHost, wxID_ANY, 72, 0, 100);
        m_impl->slSoft->SetMinSize(FromDIP(wxSize(48, 22)));
        m_impl->lblSoftVal = new wxStaticText(m_impl->detailHost, wxID_ANY, wxS("72%"),
                                              wxDefaultPosition, FromDIP(wxSize(46, -1)), wxALIGN_RIGHT);
        LixteenSetWindowFontRole(m_impl->lblSoftVal, LIXTEEN_FONT_ROLE::MONO_CODE, wxFONTWEIGHT_SEMIBOLD);
        m_impl->fieldLabels.push_back(m_impl->lblSoftVal);
        m_impl->slSoft->Bind(wxEVT_SLIDER, [this](wxCommandEvent&)
        {
            if (m_impl->suppressEvents) return;
            const int v = m_impl->slSoft->GetValue();
            m_impl->cfg.arc_softness = static_cast<double>(v) / 100.0;
            m_impl->lblSoftVal->SetLabel(wxString::Format(wxS("%d%%"), v));
            m_impl->pushConfigToBoard();
        });
        row->Add(m_impl->lblSoftName, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        row->Add(m_impl->slSoft, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        row->Add(m_impl->lblSoftVal, 0, wxALIGN_CENTER_VERTICAL);
        dSz->Add(row, 0, wxEXPAND | wxBOTTOM, FromDIP(5));
    }

    // Application scenario (Static 6T / Dynamic 20T)
    m_impl->ddAppType = new MacDropdownButton(m_impl->detailHost, aDark, 24);
    m_impl->ddAppType->Append(wxString::FromUTF8("静态装配弯折 (≥ 6T)"));
    m_impl->ddAppType->Append(wxString::FromUTF8("动态反复弯折 (≥ 20T)"));
    m_impl->ddAppType->SetOnChanged([this](int idx)
    {
        if (m_impl->suppressEvents) return;
        m_impl->cfg.is_dynamic_application = (idx == 1);
        m_impl->pushConfigToBoard();
    });
    m_impl->dropdowns.push_back(m_impl->ddAppType);
    addRow(m_impl->detailHost, dSz, "应用场景", m_impl->ddAppType);

    // Inline Stiffener Material Selector & Quick Add/Delete
    auto* stHdrRow = new wxBoxSizer(wxHORIZONTAL);
    auto* stSecLbl = new wxStaticText(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("补强与背胶设置"));
    m_impl->fieldLabels.push_back(stSecLbl);
    m_impl->btnAddStiff = new MacToolbarButton(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("+ 补强"),
                                               MacIconId::None, MacButtonVariant::Capsule);
    m_impl->btnAddStiff->SetMinHeightDip(22);
    m_impl->btnAddStiff->SetFlexibleWidth(true, 46);
    m_impl->btnAddStiff->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { m_impl->addNewDefaultStiffener(); });
    m_impl->buttons.push_back(m_impl->btnAddStiff);

    m_impl->btnDelStiff = new MacToolbarButton(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("删除"),
                                               MacIconId::None, MacButtonVariant::Capsule);
    m_impl->btnDelStiff->SetMinHeightDip(22);
    m_impl->btnDelStiff->SetFlexibleWidth(true, 40);
    m_impl->btnDelStiff->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        if (m_impl->selectedStiffIdx >= 0 && m_impl->selectedStiffIdx < static_cast<int>(m_impl->cfg.stiffeners.size()))
        {
            m_impl->cfg.stiffeners.erase(m_impl->cfg.stiffeners.begin() + m_impl->selectedStiffIdx);
            m_impl->selectedStiffIdx = std::max(0, m_impl->selectedStiffIdx - 1);
            m_impl->syncControlsFromConfig();
            m_impl->pushConfigToBoard();
        }
    });
    m_impl->buttons.push_back(m_impl->btnDelStiff);

    stHdrRow->Add(stSecLbl, 1, wxALIGN_CENTER_VERTICAL);
    stHdrRow->Add(m_impl->btnAddStiff, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    stHdrRow->Add(m_impl->btnDelStiff, 0, wxALIGN_CENTER_VERTICAL);
    dSz->Add(stHdrRow, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));

    m_impl->ddStiffPick = new MacDropdownButton(m_impl->detailHost, aDark, 24);
    m_impl->ddStiffPick->SetOnChanged([this](int idx)
    {
        if (m_impl->suppressEvents) return;
        m_impl->selectedStiffIdx = idx;
        m_impl->syncControlsFromConfig();
    });
    m_impl->dropdowns.push_back(m_impl->ddStiffPick);
    addRow(m_impl->detailHost, dSz, "当前补强", m_impl->ddStiffPick);

    m_impl->ddStiffMat = new MacDropdownButton(m_impl->detailHost, aDark, 24);
    populateStiffenerMaterialDropdown(m_impl->ddStiffMat);
    m_impl->ddStiffMat->SetOnChanged([this](int idx)
    {
        if (m_impl->suppressEvents || m_impl->selectedStiffIdx < 0 ||
            m_impl->selectedStiffIdx >= static_cast<int>(m_impl->cfg.stiffeners.size()))
            return;
        auto& st = m_impl->cfg.stiffeners[static_cast<size_t>(m_impl->selectedStiffIdx)];
        st.material     = static_cast<StiffenerMaterial>(std::clamp(idx, 0, 5));
        const auto sty  = GetStiffenerVisualStyle(st.material);
        st.thickness_mm = sty.default_thickness_mm;
        st.name         = std::string(sty.label_zh) + " " + st.id;
        m_impl->syncControlsFromConfig();
        m_impl->pushConfigToBoard();
    });
    m_impl->dropdowns.push_back(m_impl->ddStiffMat);
    addRow(m_impl->detailHost, dSz, "补强材料", m_impl->ddStiffMat);

    auto* stPropRow = new wxBoxSizer(wxHORIZONTAL);
    m_impl->ddStiffSide = new MacDropdownButton(m_impl->detailHost, aDark, 24);
    m_impl->ddStiffSide->Append(wxString::FromUTF8("顶面 (Top)"));
    m_impl->ddStiffSide->Append(wxString::FromUTF8("底面 (Bottom)"));
    m_impl->ddStiffSide->SetOnChanged([this](int idx)
    {
        if (m_impl->suppressEvents || m_impl->selectedStiffIdx < 0 ||
            m_impl->selectedStiffIdx >= static_cast<int>(m_impl->cfg.stiffeners.size()))
            return;
        m_impl->cfg.stiffeners[static_cast<size_t>(m_impl->selectedStiffIdx)].side =
            (idx == 0) ? BoardSide::Top : BoardSide::Bottom;
        m_impl->pushConfigToBoard();
    });
    m_impl->dropdowns.push_back(m_impl->ddStiffSide);

    m_impl->inpStiffThick = MakeRoundedInput(
        m_impl->detailHost, aDark, "0.18",
        [this]()
        {
            if (m_impl->selectedStiffIdx < 0 ||
                m_impl->selectedStiffIdx >= static_cast<int>(m_impl->cfg.stiffeners.size()))
                return;
            double mm = 0.18;
            if (ParseDoubleFlexible(SafeUtf8(m_impl->inpStiffThick.ctrl->GetValue()), mm) && mm >= 0.01 && mm <= 4.0)
            {
                auto& st = m_impl->cfg.stiffeners[static_cast<size_t>(m_impl->selectedStiffIdx)];
                if (std::abs(st.thickness_mm - mm) > 1e-4)
                {
                    st.thickness_mm = mm;
                    m_impl->syncControlsFromConfig();
                    m_impl->pushConfigToBoard();
                }
            }
        });

    auto* stPropOuter = new wxBoxSizer(wxHORIZONTAL);
    auto* stPropLbl   = new wxStaticText(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("贴面/厚度"),
                                         wxDefaultPosition, FromDIP(wxSize(68, -1)));
    m_impl->fieldLabels.push_back(stPropLbl);
    stPropRow->Add(m_impl->ddStiffSide, 1, wxRIGHT, FromDIP(5));
    stPropRow->Add(m_impl->inpStiffThick.shell, 1);
    stPropOuter->Add(stPropLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
    stPropOuter->Add(stPropRow, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
    dSz->Add(stPropOuter, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

    // 3D Viewer options checkboxes (clamped width so long labels never push right-side controls off-screen)
    m_impl->cbAutoPlay3D = new wxCheckBox(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("打开 3D 视图时自动播放弯折动画"));
    m_impl->cbShowStiff  = new wxCheckBox(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("3D 显示补强板（PI/FR4/钢片/铝片）"));
    m_impl->cbShowPsa    = new wxCheckBox(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("3D 显示 3M 背胶层 (PSA)"));
    m_impl->cbShowAxis   = new wxCheckBox(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("显示弯折区域与中线标注"));

    auto bindCb = [&](wxCheckBox* cb, bool RigidFlexConfig::* member)
    {
        LixteenSetWindowFontRole(cb, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
        cb->SetMinSize(wxSize(FromDIP(40), FromDIP(LixteenScaleUiDip(22))));
        cb->Bind(wxEVT_CHECKBOX, [this, cb, member](wxCommandEvent&)
        {
            if (m_impl->suppressEvents) return;
            m_impl->cfg.*member = cb->GetValue();
            m_impl->pushConfigToBoard();
        });
        dSz->Add(cb, 0, wxEXPAND | wxBOTTOM, FromDIP(5));
    };
    bindCb(m_impl->cbAutoPlay3D, &RigidFlexConfig::auto_play_on_3d_open);
    bindCb(m_impl->cbShowStiff,  &RigidFlexConfig::show_stiffeners_3d);
    bindCb(m_impl->cbShowPsa,    &RigidFlexConfig::show_psa_3d);
    bindCb(m_impl->cbShowAxis,   &RigidFlexConfig::show_bend_overlay);

    // Bottom actions: Manage Regions/Stiffeners/Bends + Open 3D Bend Preview
    auto* botRow = new wxBoxSizer(wxHORIZONTAL);
    m_impl->btnMgrDlg = new MacToolbarButton(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("分区与分段管理"),
                                             MacIconId::None, MacButtonVariant::Capsule);
    m_impl->btnMgrDlg->SetMinHeightDip(25);
    m_impl->btnMgrDlg->SetFlexibleWidth(true, 62);
    m_impl->btnMgrDlg->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { m_impl->openFullManagerDialog(); });
    m_impl->buttons.push_back(m_impl->btnMgrDlg);

    m_impl->btnOpen3D = new MacToolbarButton(m_impl->detailHost, wxID_ANY, wxString::FromUTF8("3D 弯折仿真"),
                                             MacIconId::None, MacButtonVariant::Capsule);
    m_impl->btnOpen3D->SetMinHeightDip(25);
    m_impl->btnOpen3D->SetFlexibleWidth(true, 62);
    m_impl->btnOpen3D->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
    {
        m_impl->sendAction({ { "action", "open_3d_preview" } });
    });
    m_impl->buttons.push_back(m_impl->btnOpen3D);

    botRow->Add(m_impl->btnMgrDlg, 1, wxRIGHT, FromDIP(5));
    botRow->Add(m_impl->btnOpen3D, 1);
    dSz->Add(botRow, 0, wxEXPAND | wxTOP, FromDIP(4));

    m_impl->detailHost->SetSizer(dSz);
    m_impl->detailHost->Hide();
    cSz->Add(m_impl->detailHost, 0, wxEXPAND);

    m_impl->lblStatus = new wxStaticText(m_impl->card, wxID_ANY, wxEmptyString);
    m_impl->lblStatus->Hide();
    cSz->Add(m_impl->lblStatus, 0, wxEXPAND | wxTOP, FromDIP(5));

    auto* pad = new wxBoxSizer(wxVERTICAL);
    pad->Add(cSz, 1, wxEXPAND | wxALL, FromDIP(9));
    m_impl->card->SetSizer(pad);
    m_impl->card->Hide();
    root->Add(m_impl->card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(4));

    SetSizer(root);
    ApplyTheme(aDark);
}

RigidFlexInspectorSection::~RigidFlexInspectorSection()
{
    delete m_impl;
    m_impl = nullptr;
}

void RigidFlexInspectorSection::UpdateFromBoardSummary(const nlohmann::json& aBoardSummary)
{
    if (!m_impl || !aBoardSummary.is_object())
        return;

    m_impl->bboxMinX     = aBoardSummary.value("bbox_min_x_mm", 0.0);
    m_impl->bboxMinY     = aBoardSummary.value("bbox_min_y_mm", 0.0);
    m_impl->bboxMaxX     = aBoardSummary.value("bbox_max_x_mm", 60.0);
    m_impl->bboxMaxY     = aBoardSummary.value("bbox_max_y_mm", 30.0);
    m_impl->boardThickMm = aBoardSummary.value("thickness_mm", 1.60);
    m_impl->boardPathUtf8 = aBoardSummary.value("board_path", std::string());

    if (aBoardSummary.contains("rigid_flex") && aBoardSummary["rigid_flex"].is_object())
    {
        DeserializeRigidFlexConfigJson(aBoardSummary["rigid_flex"].dump(), m_impl->cfg);
    }

    // Auto-expand card if current board is already configured as FPC or Rigid-Flex
    if (m_impl->cfg.enabled && m_impl->cfg.board_mode != FlexBoardMode::RigidOnly && !m_impl->expanded)
    {
        m_impl->expanded = true;
        if (m_impl->hdr) m_impl->hdr->SetExpanded(true);
        if (m_impl->card) m_impl->card->Show(true);
    }

    m_impl->syncControlsFromConfig();
    if (aBoardSummary.contains("rigid_flex_drc") && aBoardSummary["rigid_flex_drc"].is_array())
        m_impl->updateDrcSummary(aBoardSummary["rigid_flex_drc"]);
}

void RigidFlexInspectorSection::ApplyTheme(bool aDark)
{
    if (!m_impl)
        return;
    m_impl->dark = aDark;
    const SequoiaInspectorColors c = GetSequoiaInspectorColors();
    SetBackgroundColour(c.chromeBg);

    if (m_impl->hdr) m_impl->hdr->ApplyTheme(aDark);
    if (m_impl->card)
    {
        m_impl->card->SetCardColours(c.cardBg, c.cardBorder);
        SyncWindowSubtreeExplorerTheme(m_impl->card, aDark);
    }
    if (m_impl->detailHost) m_impl->detailHost->SetBackgroundColour(c.cardBg);
    for (auto* lbl : m_impl->fieldLabels)
    {
        if (lbl && lbl != m_impl->lblAngleVal && lbl != m_impl->lblSoftVal)
            LixteenSetWindowFontRole(lbl, LIXTEEN_FONT_ROLE::BODY_SECONDARY);
    }
    for (auto* dd : m_impl->dropdowns)
    {
        if (dd) dd->SetMinSize(FromDIP(wxSize(48, 24)));
    }

    const wxFont f = LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0);
    for (auto* lbl : m_impl->fieldLabels)
    {
        if (!lbl) continue;
        lbl->SetFont(f);
        lbl->SetBackgroundColour(c.cardBg);
        lbl->SetForegroundColour(c.textSecondary);
    }
    for (auto* dd : m_impl->dropdowns)
        if (dd) dd->ApplyTheme(aDark);
    for (auto* btn : m_impl->buttons)
    {
        if (!btn) continue;
        btn->SetBackgroundColour(c.cardBg);
        btn->ApplyTheme(aDark);
    }
    ApplyRoundedInputTheme(m_impl->inpStiffThick, aDark);

    for (auto* cb : { m_impl->cbAutoPlay3D, m_impl->cbShowStiff, m_impl->cbShowPsa, m_impl->cbShowAxis })
    {
        if (!cb) continue;
        cb->SetFont(f);
        cb->SetBackgroundColour(c.cardBg);
        cb->SetForegroundColour(c.textPrimary);
    }
    for (auto* sl : { m_impl->slAngle, m_impl->slSoft })
    {
        if (sl) sl->SetBackgroundColour(c.cardBg);
    }
    if (m_impl->lblStatus)
    {
        m_impl->lblStatus->SetFont(f);
        m_impl->lblStatus->SetBackgroundColour(c.cardBg);
    }
    Refresh();
}

} // namespace lixteen::wb
