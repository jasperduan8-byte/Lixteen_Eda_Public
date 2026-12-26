#include <lixteen/util/length_text.h>
#include "kicad_wb/lixteen_quick_grid_dialog.h"

#include "kicad_wb/lixteen_mac_widgets.h"
#include "kicad_wb/lixteen_settings_widgets.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"

#include <eda_draw_frame.h>
#include <pgm_base.h>
#include <settings/app_settings.h>
#include <settings/grid_settings.h>
#include <settings/settings_manager.h>
#include <tool/actions.h>
#include <tool/tool_manager.h>

#include <wx/dialog.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace lixteen::wb
{

namespace
{

class QuickGridDialog final : public wxDialog
{
public:
    QuickGridDialog(wxWindow* aParent, EDA_DRAW_FRAME* aFrame, LIXTEEN_WORKBENCH_HOST* aHost)
        : wxDialog(aParent, wxID_ANY, wxString::FromUTF8("快捷栅格属性 (Shift+G)"),
                   wxDefaultPosition, wxDefaultSize,
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
        , m_frame(aFrame)
        , m_host(aHost)
    {
        const MacThemePalette pal = GetMacPalette(LixteenGetActiveThemeMode());
        SetBackgroundColour(pal.surfaceBg);
        SetForegroundColour(pal.textPrimary);
        ApplyMacWindowTitlebarTheme(this, pal.dark);
        LixteenApplyAppWindowIcon(this);

        m_isSch = (m_frame && (m_frame->GetFrameType() == FRAME_SCH ||
                               m_frame->GetFrameType() == FRAME_SCH_SYMBOL_EDITOR));

        auto* winCfg = (m_frame && m_frame->config()) ? m_frame->GetWindowSettings(m_frame->config()) : nullptr;
        GRID_SETTINGS gs{};
        if (winCfg) gs = winCfg->grid;

        auto* root = new wxBoxSizer(wxVERTICAL);

        // Header strip
        auto* hdrPanel = new wxPanel(this, wxID_ANY);
        hdrPanel->SetBackgroundColour(pal.chromeBg);
        auto* hdrRow = new wxBoxSizer(wxHORIZONTAL);
        auto* titleLbl = new wxStaticText(
            hdrPanel, wxID_ANY,
            wxString::FromUTF8(m_isSch ? "原理图快捷栅格属性" : "PCB 快捷栅格属性"));
        titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, 1.5));
        titleLbl->SetForegroundColour(pal.textPrimary);
        hdrRow->Add(titleLbl, 0, wxALIGN_CENTER_VERTICAL);
        hdrRow->AddStretchSpacer(1);
        hdrRow->Add(new SequoiaKeycapRow(hdrPanel, {wxS("G")}), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        auto* hintG = new wxStaticText(hdrPanel, wxID_ANY, wxString::FromUTF8("循环切换  ·"));
        hintG->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
        hintG->SetForegroundColour(pal.textSecondary);
        hdrRow->Add(hintG, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        hdrRow->Add(new SequoiaKeycapRow(hdrPanel, {wxS("Shift"), wxS("G")}), 0, wxALIGN_CENTER_VERTICAL);
        auto* hdrWrap = new wxBoxSizer(wxVERTICAL);
        hdrWrap->Add(hdrRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(14));
        hdrPanel->SetSizer(hdrWrap);
        root->Add(hdrPanel, 0, wxEXPAND);

        auto* body = new wxBoxSizer(wxVERTICAL);

        // Card 1: Visibility & Style
        auto* card1 = new MacCardPanel(this, 10);
        card1->SetCardColours(pal.cardBg, pal.hairline);
        auto* c1 = new wxBoxSizer(wxVERTICAL);

        auto* rowVis = new wxBoxSizer(wxHORIZONTAL);
        auto* visInfo = new wxBoxSizer(wxVERTICAL);
        auto* visLbl = new wxStaticText(card1, wxID_ANY, wxString::FromUTF8("显示背景栅格"));
        visLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        visLbl->SetForegroundColour(pal.textPrimary);
        auto* visHint = new wxStaticText(card1, wxID_ANY, wxString::FromUTF8("控制当前编辑器画布的背景网格点/线显示"));
        visHint->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.5));
        visHint->SetForegroundColour(pal.textSecondary);
        visInfo->Add(visLbl, 0);
        visInfo->Add(visHint, 0, wxTOP, FromDIP(2));
        m_showToggle = new SequoiaToggleSwitch(card1, gs.show);
        rowVis->Add(visInfo, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        rowVis->Add(m_showToggle, 0, wxALIGN_CENTER_VERTICAL);
        c1->Add(rowVis, 0, wxEXPAND | wxALL, FromDIP(12));

        auto* rowStyle = new wxBoxSizer(wxHORIZONTAL);
        auto* styleLbl = new wxStaticText(card1, wxID_ANY, wxString::FromUTF8("栅格视觉样式"));
        styleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        styleLbl->SetForegroundColour(pal.textPrimary);
        m_styleSeg = new MacSegmentedControl(
            card1, wxID_ANY,
            {{MacIconId::None, wxString::FromUTF8("点状"), wxEmptyString},
             {MacIconId::None, wxString::FromUTF8("线状"), wxEmptyString},
             {MacIconId::None, wxString::FromUTF8("小十字"), wxEmptyString}});
        m_styleSeg->SetSegmentMetricsDip(62, 27);
        m_styleSeg->SetAccentHighlight(true);
        m_styleSeg->SetSelectedIndex(std::clamp(gs.style, 0, 2));
        rowStyle->Add(styleLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        rowStyle->Add(m_styleSeg, 0, wxALIGN_CENTER_VERTICAL);
        c1->Add(rowStyle, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

        card1->SetSizer(c1);
        body->Add(card1, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

        // Card 2: Quick Preset & Custom Pitch
        auto* card2 = new MacCardPanel(this, 10);
        card2->SetCardColours(pal.cardBg, pal.hairline);
        auto* c2 = new wxBoxSizer(wxVERTICAL);

        auto* presetTitle = new wxStaticText(card2, wxID_ANY, wxString::FromUTF8("常用栅格一键切换"));
        presetTitle->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        presetTitle->SetForegroundColour(pal.textPrimary);
        c2->Add(presetTitle, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        // 5 common presets matching Sch (mil) or PCB (mm)
        std::vector<MacSegmentedControl::SegmentItem> presetItems;
        if (m_isSch)
        {
            m_quickValues = {"100 mil", "50 mil", "25 mil", "10 mil", "5 mil"};
            presetItems = {
                {MacIconId::None, wxS("100 mil"), wxEmptyString},
                {MacIconId::None, wxS("50 mil"), wxEmptyString},
                {MacIconId::None, wxS("25 mil"), wxEmptyString},
                {MacIconId::None, wxS("10 mil"), wxEmptyString},
                {MacIconId::None, wxS("5 mil"), wxEmptyString},
            };
        }
        else
        {
            m_quickValues = {"1.0 mm", "0.5 mm", "0.25 mm", "0.1 mm", "0.05 mm"};
            presetItems = {
                {MacIconId::None, wxS("1.0"), wxEmptyString},
                {MacIconId::None, wxS("0.5"), wxEmptyString},
                {MacIconId::None, wxS("0.25"), wxEmptyString},
                {MacIconId::None, wxS("0.1"), wxEmptyString},
                {MacIconId::None, wxS("0.05"), wxEmptyString},
            };
        }
        m_presetSeg = new MacSegmentedControl(card2, wxID_ANY, presetItems);
        m_presetSeg->SetSegmentMetricsDip(62, 28);
        m_presetSeg->SetAccentHighlight(true);
        m_presetSeg->SetSelectedIndex(m_isSch ? 1 : 2);
        c2->Add(m_presetSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        // Custom X / Y pitch + Unit
        auto* customRow = new wxBoxSizer(wxHORIZONTAL);
        auto* customLbl = new wxStaticText(card2, wxID_ANY, wxString::FromUTF8("自定义 X / Y 步进"));
        customLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
        customLbl->SetForegroundColour(pal.textPrimary);
        customRow->Add(customLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        wxString initX = m_isSch ? wxS("50") : wxS("0.25");
        wxString initY = initX;
        bool     initMil = m_isSch;
        if (!gs.grids.empty() && gs.last_size_idx >= 0 &&
            gs.last_size_idx < static_cast<int>(gs.grids.size()))
        {
            const GRID& cur = gs.grids[static_cast<size_t>(gs.last_size_idx)];
            auto extractNumAndUnit = [&](const wxString& aRaw, wxString& aNumOut, bool& aIsMilOut) {
                wxString s = aRaw;
                s.Trim(true).Trim(false);
                if (s.Lower().EndsWith(wxS("mils")))
                {
                    aIsMilOut = true;
                    s = s.Left(s.length() - 4).Trim(true);
                }
                else if (s.Lower().EndsWith(wxS("mil")))
                {
                    aIsMilOut = true;
                    s = s.Left(s.length() - 3).Trim(true);
                }
                else if (s.Lower().EndsWith(wxS("mm")))
                {
                    aIsMilOut = false;
                    s = s.Left(s.length() - 2).Trim(true);
                }
                if (!s.IsEmpty()) aNumOut = s;
            };
            extractNumAndUnit(cur.x, initX, initMil);
            bool yMil = initMil;
            extractNumAndUnit(cur.y.IsEmpty() ? cur.x : cur.y, initY, yMil);
            double y = 0.0;
            if (initMil != yMil && initY.ToCDouble(&y))
                initY = wxString::FromUTF8(lixteen::units::LengthText(yMil ? y * 0.0254 : y, initMil));
        }

        auto* xTag = new wxStaticText(card2, wxID_ANY, wxS("X"));
        xTag->SetForegroundColour(pal.textSecondary);
        m_xInput = MakeSequoiaNumberInput(card2, initX, 64);
        auto* yTag = new wxStaticText(card2, wxID_ANY, wxS("Y"));
        yTag->SetForegroundColour(pal.textSecondary);
        m_yInput = MakeSequoiaNumberInput(card2, initY, 64);

        m_unitSeg = new MacSegmentedControl(
            card2, wxID_ANY,
            {{MacIconId::None, wxS("mil"), wxEmptyString},
             {MacIconId::None, wxS("mm"), wxEmptyString}});
        m_unitSeg->SetSegmentMetricsDip(44, 27);
        m_unitSeg->SetAccentHighlight(true);
        m_lastMil = initMil;
        m_unitSeg->SetSelectedIndex(initMil ? 0 : 1);
        m_unitSeg->SetOnChanged([this](int idx) {
            const bool mil = idx == 0;
            if (mil == m_lastMil) return;
            double x = 0.0, y = 0.0;
            const bool emptyY = m_yInput->GetValue().IsEmpty();
            if (!m_xInput->GetValue().ToCDouble(&x) || !std::isfinite(x)
                || (!emptyY && (!m_yInput->GetValue().ToCDouble(&y) || !std::isfinite(y))))
            {
                m_unitSeg->SetSelectedIndex(m_lastMil ? 0 : 1);
                return;
            }
            auto convert = [this, mil](double v) {
                return wxString::FromUTF8(lixteen::units::LengthText(m_lastMil ? v * 0.0254 : v, mil));
            };
            m_xInput->ChangeValue(convert(x));
            if (!emptyY) m_yInput->ChangeValue(convert(y));
            m_lastMil = mil;
        });

        customRow->Add(xTag, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        customRow->Add(m_xInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        customRow->Add(yTag, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        customRow->Add(m_yInput, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        customRow->Add(m_unitSeg, 0, wxALIGN_CENTER_VERTICAL);
        c2->Add(customRow, 0, wxEXPAND | wxALL, FromDIP(12));

        // Sync preset click -> fills X/Y inputs immediately
        m_presetSeg->SetOnChanged([this](int aIdx) {
            if (aIdx < 0 || aIdx >= static_cast<int>(m_quickValues.size())) return;
            wxString v = wxString::FromUTF8(m_quickValues[static_cast<size_t>(aIdx)]);
            const bool isMil = v.Contains(wxS("mil"));
            v.Replace(wxS("mil"), wxEmptyString);
            v.Replace(wxS("mm"), wxEmptyString);
            v.Trim(true).Trim(false);
            m_xInput->SetValue(v);
            m_yInput->SetValue(v);
            m_lastMil = isMil;
            m_unitSeg->SetSelectedIndex(isMil ? 0 : 1);
        });

        card2->SetSizer(c2);
        body->Add(card2, 0, wxEXPAND);

        root->Add(body, 1, wxEXPAND | wxALL, FromDIP(14));

        // Footer
        auto* footPanel = new wxPanel(this, wxID_ANY);
        footPanel->SetBackgroundColour(pal.chromeBg);
        auto* footRow = new wxBoxSizer(wxHORIZONTAL);
        footRow->AddStretchSpacer(1);
        auto* btnCancel = new MacToolbarButton(footPanel, wxID_CANCEL, wxString::FromUTF8("取消"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        btnCancel->SetMinHeightDip(30);
        btnCancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });

        auto* btnApply = new MacToolbarButton(footPanel, wxID_OK, wxString::FromUTF8("应用栅格"),
                                              MacIconId::None, MacButtonVariant::PrimaryAccent);
        btnApply->SetMinHeightDip(30);
        btnApply->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            applyChanges();
            EndModal(wxID_OK);
        });

        footRow->Add(btnCancel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        footRow->Add(btnApply, 0, wxALIGN_CENTER_VERTICAL);
        auto* footWrap = new wxBoxSizer(wxVERTICAL);
        footWrap->Add(footRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(12));
        footPanel->SetSizer(footWrap);
        root->Add(footPanel, 0, wxEXPAND);

        SetSizerAndFit(root);
        SetMinSize(wxSize(FromDIP(460), GetSize().y));
        SetSize(wxSize(std::max(GetSize().x, FromDIP(476)), GetSize().y));
        CentreOnParent();
    }

private:
    void applyChanges()
    {
        if (!m_frame || !m_frame->config()) return;
        auto* winCfg = m_frame->GetWindowSettings(m_frame->config());
        if (!winCfg) return;

        GRID_SETTINGS& gs = winCfg->grid;
        gs.show           = m_showToggle->GetValue();
        gs.style          = std::clamp(m_styleSeg->GetSelectedIndex(), 0, 2);

        wxString xVal = m_xInput->GetValue().Trim(true).Trim(false);
        wxString yVal = m_yInput->GetValue().Trim(true).Trim(false);
        double   dx = 0.0, dy = 0.0;
        if (xVal.ToDouble(&dx) && dx > 0.0)
        {
            if (!yVal.ToDouble(&dy) || dy <= 0.0) dy = dx;
            const wxString unitSuffix = (m_unitSeg->GetSelectedIndex() == 0) ? wxS(" mils") : wxS(" mm");
            auto gridSpec = [&](double v) {
                const double mm = m_lastMil ? v * 0.0254 : v;
                return wxString::FromUTF8(lixteen::units::LengthText(mm, m_lastMil)) + unitSuffix;
            };
            const wxString xSpec = gridSpec(dx);
            const wxString ySpec = gridSpec(dy);

            int matchedIdx = -1;
            for (size_t i = 0; i < gs.grids.size(); ++i)
            {
                if (gs.grids[i].x == xSpec && (gs.grids[i].y == ySpec || (gs.grids[i].y.IsEmpty() && xSpec == ySpec)))
                {
                    matchedIdx = static_cast<int>(i);
                    break;
                }
            }
            if (matchedIdx < 0)
            {
                GRID g;
                g.name = wxString::FromUTF8("自定义 ") + xSpec;
                g.x    = xSpec;
                g.y    = ySpec;
                gs.grids.push_back(g);
                matchedIdx = static_cast<int>(gs.grids.size()) - 1;
            }
            gs.last_size_idx = matchedIdx;
            gs.user_grid_x   = xSpec;
            gs.user_grid_y   = ySpec;

            if (TOOL_MANAGER* tm = m_frame->GetToolManager())
            {
                tm->RunAction(ACTIONS::gridPreset, matchedIdx);
            }
        }

        m_frame->UpdateGridSelectBox();
        m_frame->DisplayGridMsg();
        Pgm().GetSettingsManager().Save();
        m_frame->CommonSettingsChanged(0);
        m_frame->Refresh();
        if (m_host)
        {
            m_host->RefreshEditorBottomStrips(false);
        }
    }

    EDA_DRAW_FRAME*          m_frame      = nullptr;
    LIXTEEN_WORKBENCH_HOST*  m_host       = nullptr;
    bool                     m_lastMil    = false;
    bool                     m_isSch      = true;
    std::vector<std::string> m_quickValues;
    SequoiaToggleSwitch*     m_showToggle = nullptr;
    MacSegmentedControl*     m_styleSeg   = nullptr;
    MacSegmentedControl*     m_presetSeg  = nullptr;
    wxTextCtrl*              m_xInput     = nullptr;
    wxTextCtrl*              m_yInput     = nullptr;
    MacSegmentedControl*     m_unitSeg    = nullptr;
};

}  // namespace

bool ShowLixteenQuickGridDialog(wxWindow* aParent,
                                EDA_DRAW_FRAME* aDrawFrame,
                                LIXTEEN_WORKBENCH_HOST* aHost)
{
    if (!aDrawFrame) return false;
    QuickGridDialog dlg(aParent ? aParent : static_cast<wxWindow*>(aDrawFrame), aDrawFrame, aHost);
    return dlg.ShowModal() == wxID_OK;
}

}  // namespace lixteen::wb
