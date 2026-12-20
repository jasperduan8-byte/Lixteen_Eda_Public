#include "kicad_wb/inspectors/inspector_panels.h"
#include "kicad_wb/inspectors/inspector_common.h"

namespace lixteen::wb
{
using namespace inspector_detail;

namespace
{
class SnapToggleChip : public wxPanel
{
public:
    SnapToggleChip(wxWindow* aParent, const std::string& aLabel, bool aDark, bool aChecked,
                   std::function<void(bool)> aOnToggle)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_label(wxString::FromUTF8(aLabel))
        , m_dark(aDark)
        , m_checked(aChecked)
        , m_onToggle(std::move(aOnToggle))
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(62, LixteenScaleUiDip(26))));
        SetCursor(wxCursor(wxCURSOR_HAND));
        Bind(wxEVT_PAINT, &SnapToggleChip::onPaint, this);
        Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent&) { m_hover = true; Refresh(false); });
        Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent&) { m_hover = false; Refresh(false); });
        Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
            m_checked = !m_checked;
            Refresh(false);
            if (m_onToggle) m_onToggle(m_checked);
        });
    }

    void SetChecked(bool aChecked)
    {
        if (m_checked != aChecked)
        {
            m_checked = aChecked;
            Refresh(false);
        }
    }
    bool IsChecked() const { return m_checked; }
    void ApplyTheme(bool aDark)
    {
        m_dark = aDark;
        SetMinSize(FromDIP(wxSize(62, LixteenScaleUiDip(26))));
        InvalidateBestSize();
        Refresh(false);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC        dc(this);
        const SequoiaInspectorColors c  = GetSequoiaInspectorColors();
        const wxSize                 sz = GetClientSize();
        dc.SetBackground(wxBrush(c.cardBg));
        dc.Clear();
        if (sz.x <= 6 || sz.y <= 6) return;

        const wxColour bg  = m_checked ? c.softBlueBg : (m_hover ? c.hoverBg : c.inputBg);
        const wxColour bdr = m_checked ? c.softBlueBorder : c.inputBorder;
        const wxColour fg  = m_checked ? c.softBlueFg : c.textSecondary;

        {
            std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
            if (gc)
            {
                gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);
                gc->SetBrush(wxBrush(bg));
                gc->SetPen(wxPen(bdr, 1.0));
                gc->DrawRoundedRectangle(0.5, 0.5, std::max(2.0, sz.x - 1.0), std::max(2.0, sz.y - 1.0), FromDIP(7));

                const double dotR = FromDIP(2.8);
                const double dotX = FromDIP(9);
                const double dotY = sz.y * 0.5;
                gc->SetBrush(wxBrush(m_checked ? c.softBlueFg : c.inputBorder));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawEllipse(dotX - dotR, dotY - dotR, dotR * 2.0, dotR * 2.0);
            }
        }

        const wxFont f = LixteenMakeUiFont(m_checked ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL, -0.5);
        dc.SetFont(f);
        dc.SetBackgroundMode(wxBRUSHSTYLE_TRANSPARENT);
        dc.SetTextForeground(fg);
        const int      textX   = FromDIP(16);
        const int      maxTxtW = std::max(FromDIP(16), sz.x - textX - FromDIP(4));
        const wxString drawLbl = wxControl::Ellipsize(m_label, dc, wxELLIPSIZE_END, maxTxtW);
        int            tw = 0, th = 0;
        dc.GetTextExtent(drawLbl, &tw, &th);
        dc.DrawText(drawLbl, textX, (sz.y - th) / 2);
    }

    wxString                  m_label;
    bool                      m_dark    = true;
    bool                      m_checked = true;
    bool                      m_hover   = false;
    std::function<void(bool)> m_onToggle;
};

class MeasureInspectorPanelImpl final : public LIXTEEN_MEASURE_INSPECTOR_PANEL
{
public:
    MeasureInspectorPanelImpl(wxWindow*               aParent,
                                    LIXTEEN_WORKBENCH_HOST* aHost,
                                    KIWAY_PLAYER*           aOwnerPlayer)
        : LIXTEEN_MEASURE_INSPECTOR_PANEL(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxCLIP_CHILDREN)
        , m_host(aHost)
        , m_ownerPlayer(aOwnerPlayer)
        , m_dark(aHost ? aHost->IsDarkWorkbenchTheme() : true)
        , m_isPcb(aOwnerPlayer && aOwnerPlayer->GetFrameType() == FRAME_PCB_EDITOR)
    {
        SetName(wxS("LixteenSkipTheme"));
        auto* root = new wxBoxSizer(wxVERTICAL);

        // Header
        m_headerPanel = new wxPanel(this, wxID_ANY);
        auto* hdrRow  = new wxBoxSizer(wxHORIZONTAL);
        auto* titleCol = new wxBoxSizer(wxVERTICAL);
        m_titleLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("距离测量 · Measure"),
                                      wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_titleLbl->SetMinSize(wxSize(0, -1));
        m_titleLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +0.5));
        m_statusLbl = new wxStaticText(m_headerPanel, wxID_ANY, wxString::FromUTF8("点击画布起点开始测量"),
                                       wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        m_statusLbl->SetMinSize(wxSize(0, -1));
        m_statusLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
        titleCol->Add(m_titleLbl, 0, wxEXPAND);
        titleCol->Add(m_statusLbl, 0, wxEXPAND | wxTOP, FromDIP(2));
        hdrRow->Add(titleCol, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_exitBtn = new MacToolbarButton(m_headerPanel, wxID_ANY, wxString::FromUTF8("退出 Esc"),
                                         MacIconId::None, MacButtonVariant::Capsule);
        m_exitBtn->SetMinHeightDip(24);
        m_exitBtn->SetFlexibleWidth(true, 56);
        m_exitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            sendMeasurePatch({{"measure_exit", true}});
        });
        hdrRow->Add(m_exitBtn, 0, wxALIGN_CENTER_VERTICAL);

        auto* hdrOuter = new wxBoxSizer(wxVERTICAL);
        hdrOuter->Add(hdrRow, 0, wxEXPAND | wxALL, FromDIP(8));
        m_headerPanel->SetSizer(hdrOuter);
        root->Add(m_headerPanel, 0, wxEXPAND);

        m_scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxNO_BORDER);
        SetupSequoiaVerticalScroll(m_scroll);
        auto* sSz = new wxBoxSizer(wxVERTICAL);

        auto makeCard = [&](const char* title, wxBoxSizer*& outInner) -> MacCardPanel* {
            auto* card = new MacCardPanel(m_scroll, 10);
            auto* hdr  = new InspectorSectionHeader(m_scroll, title, m_dark, true,
                [this, card](bool aExp) { card->Show(aExp); SyncScrollWidthClamp(m_scroll); Layout(); });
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

        // Card 1: Clean AD Distance Readout Card
        wxBoxSizer* readSz = nullptr;
        auto* readCard = makeCard("测量结果 (AD 动态视图)", readSz);

        m_distHeroLbl = new wxStaticText(readCard, wxID_ANY, wxString::FromUTF8("0.000 mm  (0.00 mil)"));
        wxFont hf = m_distHeroLbl->GetFont();
        hf.SetPointSize(12);
        hf.SetWeight(wxFONTWEIGHT_BOLD);
        m_distHeroLbl->SetFont(hf);
        if (m_isPcb)
        {
            m_distHeroLbl->SetCursor(wxCursor(wxCURSOR_HAND));
            m_distHeroLbl->SetToolTip(wxString::FromUTF8("双击可原地修改对角线距离 D 并自动移动后选对象"));
            m_distHeroLbl->Bind(wxEVT_LEFT_DCLICK, [this](wxMouseEvent&) {
                sendMeasurePatch({{"measure_inline_edit", {{"axis", "d"}}}}, false);
            });
        }
        readSz->Add(m_distHeroLbl, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        auto addMetricRow = [&](const char* key, wxStaticText*& outVal, const char* dblAxis) {
            auto* r = new wxBoxSizer(wxHORIZONTAL);
            auto* k = new wxStaticText(readCard, wxID_ANY, wxString::FromUTF8(key),
                                       wxDefaultPosition, FromDIP(wxSize(62, -1)));
            wxFont kf = k->GetFont(); kf.SetPointSize(8); k->SetFont(kf);
            m_mutedLabels.push_back(k);
            outVal = new wxStaticText(readCard, wxID_ANY, wxString::FromUTF8("—"),
                                      wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
            wxFont vf = outVal->GetFont(); vf.SetPointSize(9); vf.SetWeight(wxFONTWEIGHT_BOLD); outVal->SetFont(vf);
            m_primaryLabels.push_back(outVal);
            if (m_isPcb && dblAxis && dblAxis[0])
            {
                outVal->SetCursor(wxCursor(wxCURSOR_HAND));
                outVal->SetToolTip(wxString::FromUTF8("双击可原地输入目标距离并自动移动后选器件/过孔"));
                std::string ax(dblAxis);
                outVal->Bind(wxEVT_LEFT_DCLICK, [this, ax](wxMouseEvent&) {
                    sendMeasurePatch({{"measure_inline_edit", {{"axis", ax}}}}, false);
                });
            }
            r->Add(k, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
            r->Add(outVal, 1, wxALIGN_CENTER_VERTICAL);
            readSz->Add(r, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        };

        addMetricRow("水平 ΔX:", m_dxLbl, "x");
        addMetricRow("垂直 ΔY:", m_dyLbl, "y");
        addMetricRow("角度 θ:",  m_angleLbl, nullptr);
        addMetricRow("当前抓取:", m_hoverSnapLbl, nullptr);
        addMetricRow("起止对象:", m_endpointsLbl, nullptr);

        // Display axis mode selector synced with Space key (All / D / X / Y, muted guides kept)
        auto* modeTitle = new wxStaticText(readCard, wxID_ANY, wxString::FromUTF8("主显坐标轴 (Space 切换 · 其余轴淡色保留)"));
        wxFont mtf = modeTitle->GetFont(); mtf.SetPointSize(8); modeTitle->SetFont(mtf);
        m_mutedLabels.push_back(modeTitle);
        readSz->Add(modeTitle, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(3));

        auto* modeRow = new wxBoxSizer(wxHORIZONTAL);
        auto addModeBtn = [&](const char* lbl, const char* key) {
            auto* b = new MacToolbarButton(readCard, wxID_ANY, wxString::FromUTF8(lbl),
                                           MacIconId::None, MacButtonVariant::Capsule);
            b->SetMinHeightDip(25);
            b->SetFlexibleWidth(true, 38);
            b->Bind(wxEVT_BUTTON, [this, k = std::string(key)](wxCommandEvent&) {
                sendMeasurePatch({{"measure_display_mode", k}});
            });
            m_modeBtns.push_back({std::string(key), b});
            modeRow->Add(b, 1, wxRIGHT, FromDIP(3));
        };
        addModeBtn("全部", "all");
        addModeBtn("突出 D", "diag");
        addModeBtn("突出 X", "x");
        addModeBtn("突出 Y", "y");
        readSz->Add(modeRow, 0, wxEXPAND | wxBOTTOM, FromDIP(5));

        auto* actRow = new wxBoxSizer(wxHORIZONTAL);
        m_copyBtn = new MacToolbarButton(readCard, wxID_ANY, wxString::FromUTF8("复制读数"),
                                         MacIconId::None, MacButtonVariant::Capsule);
        m_copyBtn->SetMinHeightDip(25);
        m_copyBtn->SetFlexibleWidth(true, 56);
        m_copyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { copyCurrentResult(); });
        m_clearBtn = new MacToolbarButton(readCard, wxID_ANY, wxString::FromUTF8("清除全部"),
                                          MacIconId::None, MacButtonVariant::Capsule);
        m_clearBtn->SetMinHeightDip(25);
        m_clearBtn->SetFlexibleWidth(true, 56);
        m_clearBtn->SetToolTip(wxString::FromUTF8("清除全部画布测量标注 (Shift+C)"));
        m_clearBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            sendMeasurePatch({{"measure_clear", true}});
        });
        actRow->Add(m_copyBtn, 1, wxRIGHT, FromDIP(5));
        actRow->Add(m_clearBtn, 1);
        readSz->Add(actRow, 0, wxEXPAND | wxTOP, FromDIP(2));

        // Card 2: Allegro Snap Target Filters
        wxBoxSizer* snapSz = nullptr;
        auto* snapCard = makeCard("抓取中心选择 (Allegro 吸附)", snapSz);

        auto* grid = new wxFlexGridSizer(0, 2, FromDIP(5), FromDIP(5));
        grid->AddGrowableCol(0, 1);
        grid->AddGrowableCol(1, 1);

        auto addChip = [&](const char* lbl, const char* key, bool showChip) -> SnapToggleChip* {
            auto* chip = new SnapToggleChip(snapCard, lbl, m_dark, true, [this, k = std::string(key)](bool v) {
                nlohmann::json ms;
                ms[k] = v;
                sendMeasurePatch({{"measure_snap", ms}});
            });
            chip->Show(showChip);
            if (showChip) grid->Add(chip, 1, wxEXPAND);
            m_chips.push_back(chip);
            return chip;
        };

        m_chipPad    = addChip("焊盘中心", "pad_center", m_isPcb);
        m_chipVia    = addChip("过孔中心", "via_center", m_isPcb);
        m_chipFp     = addChip("器件中心", "fp_center",  m_isPcb);
        m_chipVertex = addChip("线段顶点", "vertex",     m_isPcb);
        m_chipMid    = addChip("线段中点", "midpoint",   m_isPcb);
        m_chipArc    = addChip("圆弧圆心", "arc_center", m_isPcb);
        m_chipGrid   = addChip("栅格吸附", "grid",       true);
        m_chipKeep   = addChip("保留多条标注", "keep_history", true);

        snapSz->Add(grid, 0, wxEXPAND | wxBOTTOM, FromDIP(6));

        if (m_isPcb)
        {
            auto* presetRow = new wxBoxSizer(wxHORIZONTAL);
            auto addPreset = [&](const char* lbl, std::function<void()> fn) {
                auto* b = new MacToolbarButton(snapCard, wxID_ANY, wxString::FromUTF8(lbl),
                                               MacIconId::None, MacButtonVariant::Capsule);
                b->SetMinHeightDip(25);
                b->SetFlexibleWidth(true, 46);
                b->Bind(wxEVT_BUTTON, [f = std::move(fn)](wxCommandEvent&) { f(); });
                m_presetBtns.push_back(b);
                presetRow->Add(b, 1, wxRIGHT, FromDIP(3));
            };
            addPreset("全部开启", [this]() {
                sendMeasurePatch({{"measure_snap", {
                    {"pad_center", true}, {"via_center", true}, {"fp_center", true},
                    {"vertex", true}, {"midpoint", true}, {"arc_center", true}, {"grid", true}
                }}});
            });
            addPreset("仅中心", [this]() {
                sendMeasurePatch({{"measure_snap", {
                    {"pad_center", true}, {"via_center", true}, {"fp_center", true},
                    {"vertex", false}, {"midpoint", false}, {"arc_center", true}, {"grid", false}
                }}});
            });
            addPreset("仅顶点", [this]() {
                sendMeasurePatch({{"measure_snap", {
                    {"pad_center", false}, {"via_center", false}, {"fp_center", false},
                    {"vertex", true}, {"midpoint", true}, {"arc_center", false}, {"grid", false}
                }}});
            });
            snapSz->Add(presetRow, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
        }

        m_tipLbl = new wxStaticText(snapCard, wxID_ANY,
            wxString::FromUTF8("提示：Space 切轴(其余淡色保留) · 双击 X/Y/D 改距移器件 · Delete 删单条 · Shift+C 全清"));
        wxFont tipF = m_tipLbl->GetFont(); tipF.SetPointSize(8); m_tipLbl->SetFont(tipF);
        m_tipLbl->Wrap(FromDIP(230));
        m_mutedLabels.push_back(m_tipLbl);
        snapSz->Add(m_tipLbl, 0, wxEXPAND);

        // Card 3: History
        wxBoxSizer* hSz = nullptr;
        auto* histCard = makeCard("画布测量标注（单击选中 / × 删除）", hSz);
        m_histPanel = new wxPanel(histCard, wxID_ANY);
        m_histSz    = new wxBoxSizer(wxVERTICAL);
        m_histPanel->SetSizer(m_histSz);
        hSz->Add(m_histPanel, 1, wxEXPAND);

        sSz->AddSpacer(FromDIP(10));
        m_scroll->SetSizer(sSz);
        root->Add(m_scroll, 1, wxEXPAND);

        SetSizer(root);
        ApplyTheme(m_dark);
    }

    void UpdateFromStateJson(const nlohmann::json& aState) override
    {
        if (!aState.contains("measure") || !aState["measure"].is_object()) return;
        const auto& m = aState["measure"];
        m_lastMeasure = m;
        const bool imp = (aState.value("unit_system", std::string("mm")) == "mil");

        const bool toolActive = m.value("tool_active", true);
        const bool measuring  = m.value("measuring", false);
        const bool hasVal     = m.value("has_value", false);
        const uint64_t selId  = m.value("selected_id", static_cast<uint64_t>(0));
        const std::string curMode = m.value("display_mode", std::string("all"));

        if (m_exitBtn)
            m_exitBtn->SetLabel(wxString::FromUTF8(toolActive ? "退出 Esc" : "取消选中"));

        m_statusLbl->SetLabel(wxString::FromUTF8(
            measuring ? "测距中… 点击终点锁定 · Space 切显示轴"
                      : (toolActive
                             ? (hasVal ? "已锁定 · 双击 X/Y/D 改距移对象 · Esc 退出保留" : "点击画布起点开始测量")
                             : "已选中画布标注 · 拖动器件实时跟随 · Delete 删除")));

        for (auto& pair : m_modeBtns)
            if (pair.second)
                pair.second->SetActive(pair.first == curMode);

        const double dist = m.value("dist_mm", 0.0);
        const double dx   = m.value("dx_mm", 0.0);
        const double dy   = m.value("dy_mm", 0.0);
        const double ang  = m.value("angle_deg", 0.0);

        auto fmtDual = [imp](double mm) -> wxString {
            const double mil = mm / 0.0254;
            if (imp) return wxString::Format("%.2f mil  (%.3f mm)", mil, mm);
            return wxString::Format("%.3f mm  (%.2f mil)", mm, mil);
        };

        m_distHeroLbl->SetLabel(fmtDual(dist));
        m_dxLbl->SetLabel(fmtDual(dx));
        m_dyLbl->SetLabel(fmtDual(dy));
        m_angleLbl->SetLabel(wxString::Format("%.2f°", ang));

        const std::string hlbl = m.value("hover_label", std::string("—"));
        m_hoverSnapLbl->SetLabel(wxString::FromUTF8(hlbl.empty() ? "—" : hlbl));

        const std::string s1 = m.value("start_snap", std::string());
        const std::string s2 = m.value("end_snap", std::string());
        if (hasVal && (!s1.empty() || !s2.empty()))
            m_endpointsLbl->SetLabel(wxString::FromUTF8(s1 + " → " + s2));
        else
            m_endpointsLbl->SetLabel(wxString::FromUTF8("—"));

        if (m.contains("snap") && m["snap"].is_object())
        {
            const auto& sn = m["snap"];
            if (m_chipPad)    m_chipPad->SetChecked(sn.value("pad_center", true));
            if (m_chipVia)    m_chipVia->SetChecked(sn.value("via_center", true));
            if (m_chipFp)     m_chipFp->SetChecked(sn.value("fp_center", true));
            if (m_chipVertex) m_chipVertex->SetChecked(sn.value("vertex", true));
            if (m_chipMid)    m_chipMid->SetChecked(sn.value("midpoint", true));
            if (m_chipArc)    m_chipArc->SetChecked(sn.value("arc_center", true));
            if (m_chipGrid)   m_chipGrid->SetChecked(sn.value("grid", true));
            if (m_chipKeep)   m_chipKeep->SetChecked(sn.value("keep_history", true));
        }

        // Rebuild history rows only when history items or selection changed
        const std::string histSig = (m.contains("history") ? m["history"].dump() : std::string())
                                    + "|" + std::to_string(selId);
        if (histSig != m_lastHistSig)
        {
            m_lastHistSig = histSig;
            SafeClearSizer(m_histSz);
            const MacThemePalette pal = GetMacPalette(m_dark);
            if (m.contains("history") && m["history"].is_array() && !m["history"].empty())
            {
                int idx = 1;
                for (const auto& item : m["history"])
                {
                    if (idx > 12) break;
                    const uint64_t    recId = item.value("id", static_cast<uint64_t>(0));
                    const double      dMm   = item.value("dist_mm", 0.0);
                    const double      xMm   = item.value("dx_mm", 0.0);
                    const double      yMm   = item.value("dy_mm", 0.0);
                    const std::string dm    = item.value("display_mode", std::string("all"));
                    const bool        isSel = (recId != 0 && recId == selId);

                    const char* modeTag = (dm == "diag") ? "D" : (dm == "x" ? "X" : (dm == "y" ? "Y" : "全部"));
                    const wxString line = wxString::Format(
                        "#%d [%s] D:%.3f  X:%.2f Y:%.2f",
                        idx, wxString::FromUTF8(modeTag), dMm, xMm, yMm);

                    auto* rowPnl = new wxPanel(m_histPanel, wxID_ANY);
                    rowPnl->SetBackgroundColour(isSel ? pal.accentBlueSoftBg : pal.cardBg);
                    auto* rowSz = new wxBoxSizer(wxHORIZONTAL);

                    auto* rowLbl = new wxStaticText(rowPnl, wxID_ANY, line,
                                                    wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
                    wxFont rf = rowLbl->GetFont();
                    rf.SetPointSize(8);
                    if (isSel) rf.SetWeight(wxFONTWEIGHT_BOLD);
                    rowLbl->SetFont(rf);
                    rowLbl->SetBackgroundColour(isSel ? pal.accentBlueSoftBg : pal.cardBg);
                    rowLbl->SetForegroundColour(isSel ? pal.accentBlue : pal.textPrimary);
                    rowLbl->SetCursor(wxCursor(wxCURSOR_HAND));
                    if (recId != 0)
                    {
                        rowLbl->Bind(wxEVT_LEFT_UP, [this, recId](wxMouseEvent&) {
                            CallAfter([this, recId]() {
                                if (!IsBeingDeleted())
                                    sendMeasurePatch({{"measure_select_id", recId}});
                            });
                        });
                    }

                    auto* delLbl = new wxStaticText(rowPnl, wxID_ANY, wxString::FromUTF8(" × "));
                    wxFont df = delLbl->GetFont();
                    df.SetPointSize(9);
                    df.SetWeight(wxFONTWEIGHT_BOLD);
                    delLbl->SetFont(df);
                    delLbl->SetBackgroundColour(isSel ? pal.accentBlueSoftBg : pal.cardBg);
                    delLbl->SetForegroundColour(pal.textSecondary);
                    delLbl->SetCursor(wxCursor(wxCURSOR_HAND));
                    delLbl->SetToolTip(wxString::FromUTF8("删除此条测量标注"));
                    delLbl->Bind(wxEVT_ENTER_WINDOW, [delLbl](wxMouseEvent& e) {
                        delLbl->SetForegroundColour(wxColour(220, 53, 69));
                        delLbl->Refresh();
                        e.Skip();
                    });
                    delLbl->Bind(wxEVT_LEAVE_WINDOW, [delLbl, fg = pal.textSecondary](wxMouseEvent& e) {
                        delLbl->SetForegroundColour(fg);
                        delLbl->Refresh();
                        e.Skip();
                    });
                    if (recId != 0)
                    {
                        delLbl->Bind(wxEVT_LEFT_UP, [this, recId](wxMouseEvent&) {
                            CallAfter([this, recId]() {
                                if (!IsBeingDeleted())
                                    sendMeasurePatch({{"measure_delete_id", recId}});
                            });
                        });
                    }

                    rowSz->Add(rowLbl, 1, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, FromDIP(3));
                    rowSz->Add(delLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(2));
                    rowPnl->SetSizer(rowSz);
                    m_histSz->Add(rowPnl, 0, wxEXPAND | wxBOTTOM, FromDIP(2));
                    ++idx;
                }
            }
            else
            {
                auto* empty = new wxStaticText(m_histPanel, wxID_ANY, wxString::FromUTF8("暂无画布测量标注"));
                wxFont ef = empty->GetFont(); ef.SetPointSize(8); empty->SetFont(ef);
                empty->SetForegroundColour(pal.textSecondary);
                m_histSz->Add(empty, 0);
            }
            m_histPanel->Layout();
            m_scroll->FitInside();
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
        if (m_statusLbl)
        {
            m_statusLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -1.0));
            m_statusLbl->SetBackgroundColour(c.chromeBg);
            m_statusLbl->SetForegroundColour(c.textSecondary);
        }
        if (m_distHeroLbl)
        {
            m_distHeroLbl->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, +1.5));
            m_distHeroLbl->SetBackgroundColour(c.cardBg);
            m_distHeroLbl->SetForegroundColour(c.softBlueFg);
        }
        if (m_histPanel) m_histPanel->SetBackgroundColour(c.cardBg);
        if (m_exitBtn) { m_exitBtn->SetBackgroundColour(c.chromeBg); m_exitBtn->ApplyTheme(aDark); }
        if (m_copyBtn) { m_copyBtn->SetBackgroundColour(c.cardBg); m_copyBtn->ApplyTheme(aDark); }
        if (m_clearBtn) { m_clearBtn->SetBackgroundColour(c.cardBg); m_clearBtn->ApplyTheme(aDark); }
        for (auto& pair : m_modeBtns) if (pair.second) { pair.second->SetBackgroundColour(c.cardBg); pair.second->ApplyTheme(aDark); }
        for (auto* b : m_presetBtns) { b->SetBackgroundColour(c.cardBg); b->ApplyTheme(aDark); }
        for (auto* h : m_secHeaders) h->ApplyTheme(aDark);
        for (auto* card : m_cards) card->SetCardColours(c.cardBg, c.cardBorder);
        for (auto* l : m_mutedLabels)
        {
            l->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_NORMAL, -0.5));
            l->SetBackgroundColour(c.cardBg);
            l->SetForegroundColour(c.textSecondary);
        }
        for (auto* l : m_primaryLabels)
        {
            l->SetFont(LixteenMakeUiFont(wxFONTWEIGHT_BOLD, -0.5));
            l->SetBackgroundColour(c.cardBg);
            l->SetForegroundColour(c.textPrimary);
        }
        for (auto* ch : m_chips) ch->ApplyTheme(aDark);
        m_lastHistSig.clear();
        SyncScrollWidthClamp(m_scroll);
        Refresh(false);
    }

private:
    void sendMeasurePatch(const nlohmann::json& aPatch, bool aRestoreFocus = true)
    {
        if (!m_host || !m_ownerPlayer) return;
        std::string err;
        m_host->ApplyActiveInspectorPropJson(m_ownerPlayer, aPatch, &err);
        nlohmann::json st;
        if (m_host->QueryActiveInspectorStateJson(m_ownerPlayer, st))
            UpdateFromStateJson(st);
        // Immediately restore canvas focus so user keeps measuring & Space / Shift+C / Esc work seamlessly!
        if (aRestoreFocus)
        {
            if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas())
                canvas->SetFocus();
        }
    }

    void copyCurrentResult()
    {
        const double dist = m_lastMeasure.value("dist_mm", 0.0);
        const double dx   = m_lastMeasure.value("dx_mm", 0.0);
        const double dy   = m_lastMeasure.value("dy_mm", 0.0);
        const double ang  = m_lastMeasure.value("angle_deg", 0.0);
        const wxString txt = wxString::Format(
            "Distance = %.3f mm (%.2f mil)\nDelta X  = %.3f mm (%.2f mil)\nDelta Y  = %.3f mm (%.2f mil)\nAngle    = %.2f deg",
            dist, dist / 0.0254, dx, dx / 0.0254, dy, dy / 0.0254, ang);
        if (wxTheClipboard->Open())
        {
            wxTheClipboard->SetData(new wxTextDataObject(txt));
            wxTheClipboard->Close();
        }
        if (m_ownerPlayer)
        {
            if (wxWindow* canvas = m_ownerPlayer->GetToolCanvas())
                canvas->SetFocus();
        }
    }

    LIXTEEN_WORKBENCH_HOST*       m_host          = nullptr;
    KIWAY_PLAYER*                 m_ownerPlayer   = nullptr;
    bool                          m_dark          = true;
    bool                          m_isPcb         = false;
    nlohmann::json                m_lastMeasure;
    std::string                   m_lastHistSig;
    wxPanel*                      m_headerPanel   = nullptr;
    wxStaticText*                 m_titleLbl      = nullptr;
    wxStaticText*                 m_statusLbl     = nullptr;
    MacToolbarButton*             m_exitBtn       = nullptr;
    wxScrolledWindow*             m_scroll        = nullptr;
    wxStaticText*                 m_distHeroLbl   = nullptr;
    wxStaticText*                 m_dxLbl         = nullptr;
    wxStaticText*                 m_dyLbl         = nullptr;
    wxStaticText*                 m_angleLbl      = nullptr;
    wxStaticText*                 m_hoverSnapLbl  = nullptr;
    wxStaticText*                 m_endpointsLbl  = nullptr;
    wxStaticText*                 m_tipLbl        = nullptr;
    MacToolbarButton*             m_copyBtn       = nullptr;
    MacToolbarButton*             m_clearBtn      = nullptr;
    SnapToggleChip*               m_chipPad       = nullptr;
    SnapToggleChip*               m_chipVia       = nullptr;
    SnapToggleChip*               m_chipFp        = nullptr;
    SnapToggleChip*               m_chipVertex    = nullptr;
    SnapToggleChip*               m_chipMid       = nullptr;
    SnapToggleChip*               m_chipArc       = nullptr;
    SnapToggleChip*               m_chipGrid      = nullptr;
    SnapToggleChip*               m_chipKeep      = nullptr;
    wxPanel*                      m_histPanel     = nullptr;
    wxBoxSizer*                   m_histSz        = nullptr;
    std::vector<InspectorSectionHeader*> m_secHeaders;
    std::vector<MacCardPanel*>    m_cards;
    std::vector<wxStaticText*>    m_mutedLabels;
    std::vector<wxStaticText*>    m_primaryLabels;
    std::vector<SnapToggleChip*>  m_chips;
    std::vector<MacToolbarButton*> m_presetBtns;
    std::vector<std::pair<std::string, MacToolbarButton*>> m_modeBtns;
};

}  // namespace

LIXTEEN_MEASURE_INSPECTOR_PANEL* CreateMeasureInspectorPanel(
    wxWindow* aParent, LIXTEEN_WORKBENCH_HOST* aHost, KIWAY_PLAYER* aOwnerPlayer)
{
    return new MeasureInspectorPanelImpl(aParent, aHost, aOwnerPlayer);
}

}  // namespace lixteen::wb
