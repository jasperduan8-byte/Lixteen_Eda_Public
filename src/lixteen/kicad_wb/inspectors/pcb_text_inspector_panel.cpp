#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"
#include "kicad_wb/inspectors/text_typography_controls.h"

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{
class PcbTextInspectorPanelImpl final : public LIXTEEN_PCB_TEXT_INSPECTOR_PANEL
{
public:
    PcbTextInspectorPanelImpl(wxWindow*                 aParent,
                                     LIXTEEN_WORKBENCH_HOST*   aHost,
                                     KIWAY_PLAYER*             aOwnerPlayer,
                                     std::function<void(bool)> aOnWantNative)
        : LIXTEEN_PCB_TEXT_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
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
        auto* tCol   = new wxBoxSizer(wxVERTICAL);
        m_titleLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("放置文本 · PCB Text"),
                                      wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_titleLbl->SetMinSize(wxSize(0, -1));
        m_titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.5));
        m_subLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("点击画布落子 · Space 旋转 · Esc 退出"),
                                    wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_subLbl->SetMinSize(wxSize(0, -1));
        m_subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
        tCol->Add(m_titleLbl, 0, wxEXPAND);
        tCol->Add(m_subLbl, 0, wxEXPAND | wxTOP, FromDIP(2));
        topRow->Add(tCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_layerBadge = new MacStatusBadge(m_headerPanel, wxString::FromUTF8("Top"), MacBadgeTone::Accent, false);
        topRow->Add(m_layerBadge, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));

        m_exitBtn = new MacToolbarButton(m_headerPanel, wxID_ANY, wxString::FromUTF8("结束 Esc"),
                                         MacIconId::None, MacButtonVariant::Capsule);
        m_exitBtn->SetMinHeightDip(23);
        m_exitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitTextPatch({{"action", "exit"}}, false);
            returnFocusToCanvas();
        });
        topRow->Add(m_exitBtn, 0, wxALIGN_CENTER_VERTICAL);
        hdrSz->Add(topRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

        m_tabSeg = new MacSegmentedControl(m_headerPanel, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("文本属性"), wxEmptyString},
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
        hdrSz->Add(m_tabSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(5));
        m_headerPanel->SetSizer(hdrSz);
        root->Add(m_headerPanel, 0, wxEXPAND);

        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxVSCROLL | wxNO_BORDER | wxCLIP_CHILDREN);
        m_scroll->SetScrollRate(0, FromDIP(14));
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        auto addLabel = [&](wxWindow* p, const char* txt, int w = 44) -> wxStaticText* {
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

        // ---- Card 1: 内容与图层 ----
        wxBoxSizer* cSz = nullptr;
        auto* cCard = addCard("内容与图层 (Text & Layer)", cSz);

        auto* txtRow = new wxBoxSizer(wxHORIZONTAL);
        txtRow->Add(addLabel(cCard, "文本"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_textInput = MakeRoundedInput(cCard, m_dark, "输入文本内容 (Enter 回画布)", [this]() {
            if (!m_syncing && m_textInput.ctrl)
                commitTextPatch({{"text", SafeUtf8(m_textInput.ctrl->GetValue())}});
        }, 64, false);
        if (m_textInput.ctrl)
        {
            m_liveTextTimer.SetOwner(this);
            Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
                if (IsBeingDeleted() || m_syncing || !m_isPlacing || !m_textInput.ctrl)
                    return;
                commitTextPatch({{"text", SafeUtf8(m_textInput.ctrl->GetValue())}}, false);
            }, m_liveTextTimer.GetId());

            m_textInput.ctrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) {
                if (m_syncing || !m_isPlacing || !m_textInput.ctrl) return;
                m_liveTextTimer.StartOnce(35);
            });
            m_textInput.ctrl->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) {
                m_liveTextTimer.Stop();
                if (m_textInput.ctrl)
                    commitTextPatch({{"text", SafeUtf8(m_textInput.ctrl->GetValue())}});
                if (m_isPlacing)
                    returnFocusToCanvas();
            });
            auto exitPlacingOnEsc = [this](wxKeyEvent& aEvt) {
                if (aEvt.GetKeyCode() == WXK_ESCAPE && m_isPlacing)
                {
                    m_liveTextTimer.Stop();
                    commitTextPatch({{"action", "exit"}}, false);
                    returnFocusToCanvas();
                    return;
                }
                aEvt.Skip();
            };
            m_textInput.ctrl->Bind(wxEVT_CHAR_HOOK, exitPlacingOnEsc);
            m_textInput.ctrl->Bind(wxEVT_KEY_DOWN, exitPlacingOnEsc);
        }
        m_inputs.push_back(m_textInput);
        txtRow->Add(m_textInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        cSz->Add(txtRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* layRow = new wxBoxSizer(wxHORIZONTAL);
        layRow->Add(addLabel(cCard, "图层"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_layerChoice = new MacDropdownButton(cCard, m_dark, 24);
        m_layerChoice->SetMinSize(FromDIP(wxSize(68, 24)));
        m_layerChoice->SetOnChanged([this](int sel) {
            if (sel != wxNOT_FOUND && sel >= 0 && sel < static_cast<int>(m_layerIds.size()))
            {
                commitTextPatch({{"layer_id", m_layerIds[sel]}});
            }
        });
        layRow->Add(m_layerChoice, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_visIcon = new MiniVectorToggleIcon(cCard, MiniVectorToggleIcon::Kind::Eye, m_dark, true,
                                             "显示 / 隐藏此文本",
                                             [this](bool aVis) { commitTextPatch({{"visible", aVis}}); });
        m_lockIcon = new MiniVectorToggleIcon(cCard, MiniVectorToggleIcon::Kind::Lock, m_dark, false,
                                              "锁定 / 解锁此文本",
                                              [this](bool aLk) { commitTextPatch({{"locked", aLk}}); });
        layRow->Add(m_visIcon, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));
        layRow->Add(m_lockIcon, 0, wxALIGN_CENTER_VERTICAL);
        cSz->Add(layRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        auto* quickLayRow = new wxBoxSizer(wxHORIZONTAL);
        quickLayRow->AddSpacer(FromDIP(48));
        auto makeQuickChip = [&](const char* title, const char* tip, std::function<void()> onClick) {
            auto* b = new MacToolbarButton(cCard, wxID_ANY, wxString::FromUTF8(title),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinSize(FromDIP(wxSize(24, 22)));
            b->SetMinHeightDip(22);
            b->SetToolTip(wxString::FromUTF8(tip));
            b->Bind(wxEVT_BUTTON, [fn = std::move(onClick)](wxCommandEvent&) { fn(); });
            m_innerBtns.push_back(b);
            return b;
        };
        m_btnActiveLyr = makeQuickChip("活动", "切换到当前画布活动层", [this]() {
            if (m_activeBoardLayerId >= 0)
                commitTextPatch({{"layer_id", m_activeBoardLayerId}});
        });
        m_btnTopSilk = makeQuickChip("T.Silk", "快捷切换至顶层丝印 T.Silk (Alt+T)", [this]() {
            commitTextPatch({{"layer", "T.Silk"}});
        });
        m_btnBotSilk = makeQuickChip("B.Silk", "快捷切换至底层丝印 B.Silk", [this]() {
            commitTextPatch({{"layer", "B.Silk"}});
        });
        m_btnComments = makeQuickChip("说明", "快捷切换至 PCB 说明层 User.Comments (Alt+Shift+T)", [this]() {
            commitTextPatch({{"layer", "User.Comments"}});
        });
        quickLayRow->Add(m_btnActiveLyr, 1, wxRIGHT, FromDIP(2));
        quickLayRow->Add(m_btnTopSilk, 1, wxRIGHT, FromDIP(2));
        quickLayRow->Add(m_btnBotSilk, 1, wxRIGHT, FromDIP(2));
        quickLayRow->Add(m_btnComments, 1);
        cSz->Add(quickLayRow, 0, wxEXPAND);

        // ---- Card 2: 字体、字号与线宽 ----
        wxBoxSizer* fSz = nullptr;
        auto* fCard = addCard("字体与尺寸 (Font & Size)", fSz);

        auto* fontRow = new wxBoxSizer(wxHORIZONTAL);
        fontRow->Add(addLabel(fCard, "字体"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_fontPicker = new FontPickerButton(fCard, m_dark, [this](const std::string& aFont) {
            commitTextPatch({{"font", aFont.empty() ? std::string("default") : aFont}});
        }, 25);
        fontRow->Add(m_fontPicker, 1, wxALIGN_CENTER_VERTICAL);
        fSz->Add(fontRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* presetSzRow = new wxBoxSizer(wxHORIZONTAL);
        presetSzRow->Add(addLabel(fCard, "字号"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_sizePresetCombo = new PresetFontSizeCombo(
            fCard, m_dark, PresetFontSizeCombo::Mode::PcbEngineering,
            [this](double aMm) {
                commitTextPatch({{"size_x_mm", aMm}, {"size_y_mm", aMm}});
            }, 25);
        auto* pcbSzDown = new MacToolbarButton(fCard, wxID_ANY, wxString::FromUTF8("A-"),
                                               MacIconId::None, MacButtonVariant::Capsule);
        pcbSzDown->SetMinSize(FromDIP(wxSize(38, 24)));
        pcbSzDown->SetMinHeightDip(24);
        pcbSzDown->SetToolTip(wxString::FromUTF8("减小一档常用字高"));
        pcbSzDown->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_sizePresetCombo) m_sizePresetCombo->StepSize(-1);
        });
        m_innerBtns.push_back(pcbSzDown);

        auto* pcbSzUp = new MacToolbarButton(fCard, wxID_ANY, wxString::FromUTF8("A+"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        pcbSzUp->SetMinSize(FromDIP(wxSize(38, 24)));
        pcbSzUp->SetMinHeightDip(24);
        pcbSzUp->SetToolTip(wxString::FromUTF8("增大一档常用字高"));
        pcbSzUp->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_sizePresetCombo) m_sizePresetCombo->StepSize(+1);
        });
        m_innerBtns.push_back(pcbSzUp);

        presetSzRow->Add(m_sizePresetCombo, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        presetSzRow->Add(pcbSzDown, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
        presetSzRow->Add(pcbSzUp, 0, wxALIGN_CENTER_VERTICAL);
        fSz->Add(presetSzRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* szRow = new wxBoxSizer(wxHORIZONTAL);
        m_szUnitLbl = addLabel(fCard, "宽/高");
        szRow->Add(m_szUnitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_sizeXInput = MakeRoundedInput(fCard, m_dark, "宽", [this]() {
            double mm = 0.0;
            if (parseUnitToMm(SafeUtf8(m_sizeXInput.ctrl->GetValue()), mm) && mm > 0.0)
                commitTextPatch({{"size_x_mm", mm}});
        }, 34, false, true);
        m_sizeYInput = MakeRoundedInput(fCard, m_dark, "高", [this]() {
            double mm = 0.0;
            if (parseUnitToMm(SafeUtf8(m_sizeYInput.ctrl->GetValue()), mm) && mm > 0.0)
                commitTextPatch({{"size_y_mm", mm}});
        }, 34, false, true);
        m_inputs.push_back(m_sizeXInput);
        m_inputs.push_back(m_sizeYInput);
        szRow->Add(m_sizeXInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
        szRow->Add(m_sizeYInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        fSz->Add(szRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* thRow = new wxBoxSizer(wxHORIZONTAL);
        m_thUnitLbl = addLabel(fCard, "线宽");
        thRow->Add(m_thUnitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_thickInput = MakeRoundedInput(fCard, m_dark, "线宽", [this]() {
            double mm = 0.0;
            if (parseUnitToMm(SafeUtf8(m_thickInput.ctrl->GetValue()), mm) && mm > 0.0)
                commitTextPatch({{"thickness_mm", mm}});
        }, 38, false, true);
        m_inputs.push_back(m_thickInput);
        m_autoThickChk = new wxCheckBox(fCard, wxID_ANY, wxString::FromUTF8("自动线宽"));
        m_autoThickChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            commitTextPatch({{"auto_thickness", m_autoThickChk->GetValue()}});
        });
        m_checks.push_back(m_autoThickChk);
        thRow->Add(m_thickInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        thRow->Add(m_autoThickChk, 0, wxALIGN_CENTER_VERTICAL);
        fSz->Add(thRow, 0, wxEXPAND);

        // ---- Card 3: 角度与字效对齐 ----
        wxBoxSizer* aSz = nullptr;
        auto* aCard = addCard("方向与样式 (Orientation & Style)", aSz);

        auto* rotRow = new wxBoxSizer(wxHORIZONTAL);
        rotRow->Add(addLabel(aCard, "角度"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_rotSeg = new MacSegmentedControl(aCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("0°"),   wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("90°"),  wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("180°"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("-90°"), wxEmptyString},
        });
        m_rotSeg->SetUseParentBg(true);
        m_rotSeg->SetSegmentMetricsDip(28, 24);
        m_rotSeg->SetFlexibleWidth(true, 88);
        m_rotSeg->SetOnChanged([this](int aIdx) {
            static const double kAngles[] = {0.0, 90.0, 180.0, -90.0};
            commitTextPatch({{"rotation_deg", kAngles[std::clamp(aIdx, 0, 3)]}});
        });
        m_segs.push_back(m_rotSeg);
        rotRow->Add(m_rotSeg, 1, wxALIGN_CENTER_VERTICAL);
        aSz->Add(rotRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        auto* rotFineRow = new wxBoxSizer(wxHORIZONTAL);
        rotFineRow->Add(addLabel(aCard, "精调"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_rotInput = MakeRoundedInput(aCard, m_dark, "0°", [this]() {
            double deg = 0.0;
            if (ParseDoubleFlexible(SafeUtf8(m_rotInput.ctrl->GetValue()), deg))
                commitTextPatch({{"rotation_deg", deg}});
        }, 38, false, true);
        m_inputs.push_back(m_rotInput);
        auto* rotStepBtn = new MacToolbarButton(aCard, wxID_ANY, wxString::FromUTF8("↺ 90°"),
                                                MacIconId::None, MacButtonVariant::Capsule);
        rotStepBtn->SetMinHeightDip(22);
        rotStepBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            commitTextPatch({{"action", "rotate_ccw"}});
        });
        m_innerBtns.push_back(rotStepBtn);
        rotFineRow->Add(m_rotInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        rotFineRow->Add(rotStepBtn, 0, wxALIGN_CENTER_VERTICAL);
        aSz->Add(rotFineRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* styRow = new wxBoxSizer(wxHORIZONTAL);
        styRow->Add(addLabel(aCard, "字效"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        auto makeStyleBtn = [&](const char* lbl, std::function<void()> onClick) {
            auto* b = new MacToolbarButton(aCard, wxID_ANY, wxString::FromUTF8(lbl),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinSize(FromDIP(wxSize(24, 22)));
            b->SetMinHeightDip(22);
            b->Bind(wxEVT_BUTTON, [fn = std::move(onClick)](wxCommandEvent&) { fn(); });
            m_innerBtns.push_back(b);
            return b;
        };
        m_boldBtn     = makeStyleBtn("粗体", [this]() { commitTextPatch({{"bold", !m_curBold}}); });
        m_italicBtn   = makeStyleBtn("斜体", [this]() { commitTextPatch({{"italic", !m_curItalic}}); });
        m_mirrorBtn   = makeStyleBtn("镜像", [this]() { commitTextPatch({{"mirrored", !m_curMirror}}); });
        m_knockoutBtn = makeStyleBtn("反白", [this]() { commitTextPatch({{"knockout", !m_curKnockout}}); });
        styRow->Add(m_boldBtn, 1, wxRIGHT, FromDIP(2));
        styRow->Add(m_italicBtn, 1, wxRIGHT, FromDIP(2));
        styRow->Add(m_mirrorBtn, 1, wxRIGHT, FromDIP(2));
        styRow->Add(m_knockoutBtn, 1);
        aSz->Add(styRow, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto* hRow = new wxBoxSizer(wxHORIZONTAL);
        hRow->Add(addLabel(aCard, "水平"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_halignSeg = new MacSegmentedControl(aCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("左"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("中"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("右"), wxEmptyString},
        });
        m_halignSeg->SetUseParentBg(true);
        m_halignSeg->SetSegmentMetricsDip(30, 24);
        m_halignSeg->SetFlexibleWidth(true, 80);
        m_halignSeg->SetOnChanged([this](int aIdx) {
            static const char* kHa[] = {"left", "center", "right"};
            commitTextPatch({{"halign", kHa[std::clamp(aIdx, 0, 2)]}});
        });
        m_segs.push_back(m_halignSeg);
        hRow->Add(m_halignSeg, 1, wxALIGN_CENTER_VERTICAL);
        aSz->Add(hRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        auto* vRow = new wxBoxSizer(wxHORIZONTAL);
        vRow->Add(addLabel(aCard, "垂直"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_valignSeg = new MacSegmentedControl(aCard, wxID_ANY, {
            {MacIconId::None, wxString::FromUTF8("底"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("中"), wxEmptyString},
            {MacIconId::None, wxString::FromUTF8("顶"), wxEmptyString},
        });
        m_valignSeg->SetUseParentBg(true);
        m_valignSeg->SetSegmentMetricsDip(30, 24);
        m_valignSeg->SetFlexibleWidth(true, 80);
        m_valignSeg->SetOnChanged([this](int aIdx) {
            static const char* kVa[] = {"bottom", "center", "top"};
            commitTextPatch({{"valign", kVa[std::clamp(aIdx, 0, 2)]}});
        });
        m_segs.push_back(m_valignSeg);
        vRow->Add(m_valignSeg, 1, wxALIGN_CENTER_VERTICAL);
        aSz->Add(vRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        auto* upRow = new wxBoxSizer(wxHORIZONTAL);
        upRow->AddSpacer(FromDIP(48));
        m_keepUprightChk = new wxCheckBox(aCard, wxID_ANY, wxString::FromUTF8("保持正向可读"));
        m_keepUprightChk->SetMinSize(wxSize(FromDIP(60), -1));
        m_keepUprightChk->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
            commitTextPatch({{"keep_upright", m_keepUprightChk->GetValue()}});
        });
        m_checks.push_back(m_keepUprightChk);
        upRow->Add(m_keepUprightChk, 1, wxALIGN_CENTER_VERTICAL);
        aSz->Add(upRow, 0, wxEXPAND);

        // ---- Card 4: 坐标 (Placement readout / Single selected editable) ----
        wxBoxSizer* pSz = nullptr;
        auto* pCard = addCard("位置坐标 (Location)", pSz);
        auto* xyRow = new wxBoxSizer(wxHORIZONTAL);
        m_posUnitLbl = addLabel(pCard, "X/Y");
        xyRow->Add(m_posUnitLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
        m_xInput = MakeRoundedInput(pCard, m_dark, "X", [this]() {
            double mm = 0.0;
            if (!m_isPlacing && parseUnitToMm(SafeUtf8(m_xInput.ctrl->GetValue()), mm))
                commitTextPatch({{"x_mm", mm}});
        }, 34, false, true);
        m_yInput = MakeRoundedInput(pCard, m_dark, "Y", [this]() {
            double mm = 0.0;
            if (!m_isPlacing && parseUnitToMm(SafeUtf8(m_yInput.ctrl->GetValue()), mm))
                commitTextPatch({{"y_mm", mm}});
        }, 34, false, true);
        m_inputs.push_back(m_xInput);
        m_inputs.push_back(m_yInput);
        xyRow->Add(m_xInput.shell, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(3));
        xyRow->Add(m_yInput.shell, 1, wxALIGN_CENTER_VERTICAL);
        pSz->Add(xyRow, 0, wxEXPAND);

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

    bool FocusTextInput() override
    {
        if (!m_textInput.ctrl) return false;
        if (m_scroll) m_scroll->Scroll(0, 0);
        m_textInput.ctrl->SetFocus();
        m_textInput.ctrl->SelectAll();
        return true;
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.contains("pcb_text") || !aState["pcb_text"].is_object()) return;
        const auto& t = aState["pcb_text"];
        m_syncing   = true;
        m_isPlacing = t.value("is_placing", false);
        m_imperial  = (aState.value("unit_system", std::string("mm")) == "mil");

        bool layoutChanged = false;
        SetStaticTextIfChanged(m_titleLbl, wxString::FromUTF8(m_isPlacing ? "放置文本 · PCB Text" : "PCB 文本属性"));
        SetStaticTextIfChanged(m_subLbl, wxString::FromUTF8(
            m_isPlacing ? "输入内容后移动至画布左键放置 · Space 旋转" : "已选中板载文本 · 修改实时生效"));
        if (SetWindowShownIfChanged(m_exitBtn, m_isPlacing))  layoutChanged = true;
        if (SetWindowShownIfChanged(m_tabSeg, !m_isPlacing))  layoutChanged = true;

        const std::string curLayerName = t.value("layer", std::string("T.Silk"));
        const int         curLayerId   = t.value("layer_id", -1);
        m_activeBoardLayerId           = t.value("active_layer_id", -1);
        const std::string actLyrName   = t.value("active_layer_name", std::string("活动层"));

        if (m_layerBadge) m_layerBadge->SetLabel(wxString::FromUTF8(curLayerName));
        if (m_btnActiveLyr)
        {
            m_btnActiveLyr->SetLabel(wxString::FromUTF8("活动"));
            m_btnActiveLyr->SetToolTip(wxString::FromUTF8("切换至当前画布活动层 (" + actLyrName + ")"));
            m_btnActiveLyr->SetActive(curLayerId == m_activeBoardLayerId && m_activeBoardLayerId >= 0);
        }
        if (m_btnTopSilk)  m_btnTopSilk->SetActive(curLayerName == "T.Silk");
        if (m_btnBotSilk)  m_btnBotSilk->SetActive(curLayerName == "B.Silk");
        if (m_btnComments) m_btnComments->SetActive(curLayerName == "User.Comments");

        // Rebuild layer choice only if board enabled layers changed
        if (m_layerChoice && t.contains("available_layers") && t["available_layers"].is_array())
        {
            std::string layerListSig;
            for (const auto& lobj : t["available_layers"])
                layerListSig += std::to_string(lobj.value("id", -1)) + ":" + lobj.value("name", std::string()) + ";";
            if (layerListSig != m_cachedLayerSig)
            {
                m_cachedLayerSig = layerListSig;
                m_layerIds.clear();
                m_layerChoice->Clear();
                for (const auto& lobj : t["available_layers"])
                {
                    m_layerIds.push_back(lobj.value("id", -1));
                    const std::string lname = lobj.value("name", std::string());
                    wxColour swatch(122, 162, 198);
                    const std::string low = LowerAscii(lname);
                    if (low == "top" || low == "f.cu") swatch = wxColour(216, 48, 42);
                    else if (low == "bottom" || low == "b.cu") swatch = wxColour(59, 130, 246);
                    else if (low.find("silk") != std::string::npos) swatch = (low.rfind("b.", 0) == 0 ? wxColour(176, 118, 214) : wxColour(216, 174, 48));
                    else if (low.find("edge") != std::string::npos) swatch = wxColour(234, 179, 8);
                    else if (low.find("fab") != std::string::npos) swatch = wxColour(148, 163, 184);
                    else if (low.rfind("in", 0) == 0) swatch = wxColour(16, 185, 129);
                    m_layerChoice->Append(wxString::FromUTF8(lname), swatch);
                }
            }
            for (size_t i = 0; i < m_layerIds.size(); ++i)
            {
                if (m_layerIds[i] == curLayerId)
                {
                    m_layerChoice->SetSelection(static_cast<int>(i));
                    break;
                }
            }
            m_layerChoice->SetMinSize(FromDIP(wxSize(68, 24)));
        }

        if (m_fontPicker)
        {
            const std::string curFont = t.value("font", std::string("default"));
            m_fontPicker->SetFontName(curFont == "default" ? std::string() : curFont);
        }
        if (m_sizePresetCombo)
        {
            m_sizePresetCombo->SetSizeMm(t.value("size_y_mm", 1.5), m_imperial);
        }

        auto setTextSafe = [](wxTextCtrl* c, const std::string& v) {
            if (!c || wxWindow::FindFocus() == c) return;
            const wxString wv = wxString::FromUTF8(v);
            if (c->GetValue() != wv) c->ChangeValue(wv);
        };

        setTextSafe(m_textInput.ctrl, t.value("text", std::string()));

        const std::string uTag = m_imperial ? "mil" : "mm";
        SetStaticTextIfChanged(m_szUnitLbl, wxString::FromUTF8("宽/高 " + uTag));
        SetStaticTextIfChanged(m_thUnitLbl, wxString::FromUTF8("线宽 " + uTag));
        SetStaticTextIfChanged(m_posUnitLbl, wxString::FromUTF8("坐标"));

        setTextSafe(m_sizeXInput.ctrl, FormatCoordForUnit(t.value("size_x_mm", 1.5), m_imperial));
        setTextSafe(m_sizeYInput.ctrl, FormatCoordForUnit(t.value("size_y_mm", 1.5), m_imperial));
        setTextSafe(m_thickInput.ctrl, FormatCoordForUnit(t.value("thickness_mm", 0.25), m_imperial));

        const bool autoTh = t.value("auto_thickness", false);
        SetCheckBoxIfChanged(m_autoThickChk, autoTh);
        if (m_thickInput.ctrl && m_thickInput.ctrl->IsEnabled() != !autoTh) m_thickInput.ctrl->Enable(!autoTh);

        const double deg = t.value("rotation_deg", 0.0);
        if (m_rotSeg)
        {
            int rIdx = 0;
            if (std::abs(deg - 90.0) < 1.0)       rIdx = 1;
            else if (std::abs(std::abs(deg) - 180.0) < 1.0) rIdx = 2;
            else if (std::abs(deg + 90.0) < 1.0 || std::abs(deg - 270.0) < 1.0) rIdx = 3;
            m_rotSeg->SetSelectedIndex(rIdx);
        }
        setTextSafe(m_rotInput.ctrl, FormatCoordForUnit(deg, false));

        m_curBold     = t.value("bold", false);
        m_curItalic   = t.value("italic", false);
        m_curMirror   = t.value("mirrored", false);
        m_curKnockout = t.value("knockout", false);
        if (m_boldBtn)     m_boldBtn->SetActive(m_curBold);
        if (m_italicBtn)   m_italicBtn->SetActive(m_curItalic);
        if (m_mirrorBtn)   m_mirrorBtn->SetActive(m_curMirror);
        if (m_knockoutBtn) m_knockoutBtn->SetActive(m_curKnockout);

        const std::string ha = t.value("halign", std::string("left"));
        if (m_halignSeg) m_halignSeg->SetSelectedIndex(ha == "center" ? 1 : (ha == "right" ? 2 : 0));

        const std::string va = t.value("valign", std::string("bottom"));
        if (m_valignSeg) m_valignSeg->SetSelectedIndex(va == "center" ? 1 : (va == "top" ? 2 : 0));

        SetCheckBoxIfChanged(m_keepUprightChk, t.value("keep_upright", true));
        if (m_visIcon)  m_visIcon->SetActive(t.value("visible", true));
        if (m_lockIcon) m_lockIcon->SetActive(t.value("locked", false));

        setTextSafe(m_xInput.ctrl, FormatCoordForUnit(t.value("x_mm", 0.0), m_imperial));
        setTextSafe(m_yInput.ctrl, FormatCoordForUnit(t.value("y_mm", 0.0), m_imperial));
        if (m_xInput.ctrl && m_xInput.ctrl->IsEditable() != !m_isPlacing) m_xInput.ctrl->SetEditable(!m_isPlacing);
        if (m_yInput.ctrl && m_yInput.ctrl->IsEditable() != !m_isPlacing) m_yInput.ctrl->SetEditable(!m_isPlacing);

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
            m_titleLbl->SetBackgroundColour(c.chromeBg);
            m_titleLbl->SetForegroundColour(c.textPrimary);
        }
        if (m_subLbl)
        {
            m_subLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
            m_subLbl->SetBackgroundColour(c.chromeBg);
            m_subLbl->SetForegroundColour(c.textSecondary);
        }
        if (m_layerBadge) m_layerBadge->ApplyTheme(aDark);
        if (m_exitBtn) m_exitBtn->ApplyTheme(aDark);
        if (m_tabSeg)
        {
            m_tabSeg->SetBackgroundColour(c.chromeBg);
            m_tabSeg->ApplyTheme(aDark);
        }
        for (auto* h : m_secHeaders) h->ApplyTheme(aDark);
        for (auto* card : m_cards) card->SetCardColours(c.cardBg, c.cardBorder);
        for (auto* l : m_formLabels) RefreshSequoiaFormLabelFont(l, c.cardBg, c.textSecondary, 44);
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
        for (auto* b : m_innerBtns)
        {
            b->SetBackgroundColour(c.cardBg);
            b->ApplyTheme(aDark);
        }
        if (m_visIcon) m_visIcon->ApplyTheme(aDark);
        if (m_lockIcon) m_lockIcon->ApplyTheme(aDark);
        if (m_layerChoice) m_layerChoice->ApplyTheme(aDark);
        if (m_fontPicker) m_fontPicker->ApplyTheme(aDark);
        if (m_sizePresetCombo) m_sizePresetCombo->ApplyTheme(aDark);
        SyncScrollWidthClamp(m_scroll);
        Refresh(false);
    }

private:
    bool parseUnitToMm(const std::string& aRaw, double& aOutMm) const
    {
        std::string t = LowerAscii(TrimAsciiCopy(aRaw));
        bool        forceMil = false;
        bool        forceMm  = false;
        if (t.size() > 3 && t.substr(t.size() - 3) == "mil")
        {
            forceMil = true;
            t        = t.substr(0, t.size() - 3);
        }
        else if (t.size() > 2 && t.substr(t.size() - 2) == "mm")
        {
            forceMm = true;
            t       = t.substr(0, t.size() - 2);
        }
        double v = 0.0;
        if (!ParseDoubleFlexible(t, v)) return false;
        const bool isMil = forceMil ? true : (forceMm ? false : m_imperial);
        aOutMm           = isMil ? (v * 0.0254) : v;
        return true;
    }

    void returnFocusToCanvas()
    {
        if (m_ownerPlayer)
        {
            if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas())
                canvas->SetFocus();
        }
    }

    void commitTextPatch(nlohmann::json aPatch, bool aRefreshNow = true)
    {
        if (m_syncing || !m_host || !m_ownerPlayer) return;
        aPatch["target"] = "pcb_text";
        std::string err;
        if (m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err) && aRefreshNow)
        {
            nlohmann::json st;
            if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
                UpdateFromStateJson(st);
        }
    }

    LIXTEEN_WORKBENCH_HOST*       m_host              = nullptr;
    KIWAY_PLAYER*                 m_ownerPlayer       = nullptr;
    bool                          m_dark              = true;
    bool                          m_syncing           = false;
    bool                          m_isPlacing         = false;
    bool                          m_imperial          = false;
    int                           m_activeBoardLayerId = -1;
    bool                          m_curBold           = false;
    bool                          m_curItalic         = false;
    bool                          m_curMirror         = false;
    bool                          m_curKnockout       = false;
    std::string                   m_cachedLayerSig;
    std::vector<int>              m_layerIds;
    std::string                   m_cachedFontSig;
    std::vector<std::string>      m_fontValues;
    std::function<void(bool)>     m_onWantNative;
    wxPanel*                      m_headerPanel       = nullptr;
    wxStaticText*                 m_titleLbl          = nullptr;
    wxStaticText*                 m_subLbl            = nullptr;
    MacStatusBadge*               m_layerBadge        = nullptr;
    MacToolbarButton*             m_exitBtn           = nullptr;
    MacSegmentedControl*          m_tabSeg            = nullptr;
    wxScrolledWindow*             m_scroll            = nullptr;
    RoundedInput                  m_textInput;
    MacDropdownButton*            m_layerChoice       = nullptr;
    FontPickerButton*             m_fontPicker        = nullptr;
    PresetFontSizeCombo*          m_sizePresetCombo   = nullptr;
    MiniVectorToggleIcon*         m_visIcon           = nullptr;
    MiniVectorToggleIcon*         m_lockIcon          = nullptr;
    MacToolbarButton*             m_btnActiveLyr      = nullptr;
    MacToolbarButton*             m_btnTopSilk        = nullptr;
    MacToolbarButton*             m_btnBotSilk        = nullptr;
    MacToolbarButton*             m_btnComments       = nullptr;
    wxStaticText*                 m_szUnitLbl         = nullptr;
    wxStaticText*                 m_thUnitLbl         = nullptr;
    wxStaticText*                 m_posUnitLbl        = nullptr;
    RoundedInput                  m_sizeXInput;
    RoundedInput                  m_sizeYInput;
    RoundedInput                  m_thickInput;
    wxCheckBox*                   m_autoThickChk      = nullptr;
    MacSegmentedControl*          m_rotSeg            = nullptr;
    RoundedInput                  m_rotInput;
    MacToolbarButton*             m_boldBtn           = nullptr;
    MacToolbarButton*             m_italicBtn         = nullptr;
    MacToolbarButton*             m_mirrorBtn         = nullptr;
    MacToolbarButton*             m_knockoutBtn       = nullptr;
    MacSegmentedControl*          m_halignSeg         = nullptr;
    MacSegmentedControl*          m_valignSeg         = nullptr;
    wxCheckBox*                   m_keepUprightChk    = nullptr;
    RoundedInput                  m_xInput;
    RoundedInput                  m_yInput;
    std::vector<InspectorSectionHeader*> m_secHeaders;
    std::vector<MacCardPanel*>    m_cards;
    std::vector<wxStaticText*>    m_formLabels;
    std::vector<MacSegmentedControl*> m_segs;
    std::vector<wxCheckBox*>      m_checks;
    std::vector<RoundedInput>     m_inputs;
    std::vector<MacToolbarButton*> m_innerBtns;
    wxTimer                       m_liveTextTimer;
};

}  // namespace

LIXTEEN_PCB_TEXT_INSPECTOR_PANEL* CreatePcbTextInspectorPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer,
    std::function<void(bool)> aOnWantNativeMode)
{
    return new PcbTextInspectorPanelImpl(aParent, aHost, aOwnerPlayer, std::move(aOnWantNativeMode));
}

}  // namespace lixteen::wb
