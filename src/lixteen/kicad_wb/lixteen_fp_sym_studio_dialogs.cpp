#include "kicad_wb/lixteen_fp_sym_studio_dialogs.h"
#include "kicad_wb/lixteen_mac_widgets.h"
#include "lixteen/library/footprint_symbol_studio.h"

#include <json_common.h>
#include <lixteen_theme_bridge.h>

#include <wx/checkbox.h>
#include <wx/clipbrd.h>
#include <wx/dcbuffer.h>
#include <wx/dialog.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/listctrl.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace lixteen::wb
{

namespace
{

inline wxString U8(std::string_view aText)
{
    return wxString::FromUTF8(aText.data(), aText.size());
}

inline std::string ToU8(const wxString& aStr)
{
    const wxScopedCharBuffer buf = aStr.ToUTF8();
    return buf ? std::string(buf.data(), buf.length()) : std::string();
}

double ParseCtrlDouble(wxTextCtrl* aCtrl, double aFallback)
{
    if (!aCtrl) return aFallback;
    double v = aFallback;
    if (aCtrl->GetValue().Trim().ToCDouble(&v) && std::isfinite(v))
    {
        return v;
    }
    return aFallback;
}

wxString FormatFixed(double aVal, int aDecimals = 2)
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(aDecimals) << aVal;
    return U8(oss.str());
}

void StyleInputCtrl(wxWindow* aCtrl, const MacThemePalette& aPal)
{
    if (!aCtrl) return;
    aCtrl->SetBackgroundColour(aPal.inputBg);
    aCtrl->SetForegroundColour(aPal.textPrimary);
}

// ============================================================================
// 1. Live Interactive Vector Ghost Canvas for One-Pad Multi-Side Array Dialog
// ============================================================================
class FpArrayPreviewCanvas final : public wxPanel
{
public:
    explicit FpArrayPreviewCanvas(wxWindow* aParent)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxFULL_REPAINT_ON_RESIZE)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        Bind(wxEVT_PAINT, &FpArrayPreviewCanvas::onPaint, this);
        Bind(wxEVT_LEFT_DOWN, &FpArrayPreviewCanvas::onLeftDown, this);
    }

    void SetPreviewData(const library::PadArraySpec&   aSpec,
                        const library::PadArrayResult& aRes)
    {
        m_spec = aSpec;
        m_res  = aRes;
        Refresh(false);
    }

    void SetOnToggleBall(std::function<void(const std::string&)> aCb)
    {
        m_onToggleBall = std::move(aCb);
    }

private:
    void computeTransform(const wxSize& aSz, double& aScale, double& aCx, double& aCy) const
    {
        double maxR = 2.8;
        for (const auto& p : m_res.pads)
        {
            maxR = std::max(maxR, std::abs(p.x_mm) + p.w_mm * 0.5 + 0.8);
            maxR = std::max(maxR, std::abs(p.y_mm) + p.h_mm * 0.5 + 0.8);
        }
        if (m_spec.mode == library::PadArrayMode::BgaGrid)
        {
            const double bx = 0.5 * std::max(1, m_spec.count_secondary - 1) * std::max(0.2, m_spec.pitch_x_mm) + 0.8;
            const double by = 0.5 * std::max(1, m_spec.count_primary - 1) * std::max(0.2, m_spec.pitch_y_mm) + 0.8;
            maxR            = std::max({maxR, bx, by});
        }
        const double usableW = std::max(80.0, static_cast<double>(aSz.x) - 36.0);
        const double usableH = std::max(80.0, static_cast<double>(aSz.y) - 48.0);
        aScale               = std::min(usableW / (2.0 * maxR), usableH / (2.0 * maxR));
        aCx                  = aSz.x * 0.5;
        aCy                  = aSz.y * 0.5 + 8.0;
    }

    void onLeftDown(wxMouseEvent& aEvt)
    {
        if (m_spec.mode != library::PadArrayMode::BgaGrid || !m_onToggleBall)
        {
            aEvt.Skip();
            return;
        }
        const wxSize sz = GetClientSize();
        double       scale = 20.0, cx = 0.0, cy = 0.0;
        computeTransform(sz, scale, cx, cy);

        const double mx = (aEvt.GetX() - cx) / scale;
        const double my = (aEvt.GetY() - cy) / scale;
        const int    nr = std::clamp(m_spec.count_primary, 1, 32);
        const int    nc = std::clamp(m_spec.count_secondary, 1, 32);
        const double px = std::max(0.15, m_spec.pitch_x_mm);
        const double py = std::max(0.15, m_spec.pitch_y_mm);
        const double x0 = -0.5 * static_cast<double>(nc - 1) * px;
        const double y0 = -0.5 * static_cast<double>(nr - 1) * py;
        const double hitR = std::max(0.25, std::min(px, py) * 0.48);

        for (int r = 0; r < nr; ++r)
        {
            const std::string rowLbl = library::JedecBgaRowLabel(r);
            for (int c = 0; c < nc; ++c)
            {
                const double bx = x0 + c * px;
                const double by = y0 + r * py;
                if (std::hypot(mx - bx, my - by) <= hitR)
                {
                    m_onToggleBall(rowLbl + std::to_string(c + 1));
                    return;
                }
            }
        }
    }

    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize          sz = GetClientSize();
        dc.SetBackground(wxBrush(wxColour(15, 20, 29)));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;

        double scale = 20.0, cx = sz.x * 0.5, cy = sz.y * 0.5;
        computeTransform(sz, scale, cx, cy);

        // Subtle grid + origin crosshair
        gc->SetPen(wxPen(wxColour(255, 255, 255, 16), 1));
        const double stepPx = std::max(14.0, scale * 1.0);
        for (double x = std::fmod(cx, stepPx); x < sz.x; x += stepPx)
            gc->StrokeLine(x, 0, x, sz.y);
        for (double y = std::fmod(cy, stepPx); y < sz.y; y += stepPx)
            gc->StrokeLine(0, y, sz.x, y);

        wxPen axisPen(wxColour(56, 189, 248, 120), 1, wxPENSTYLE_LONG_DASH);
        gc->SetPen(axisPen);
        gc->StrokeLine(cx, 0, cx, sz.y);
        gc->StrokeLine(0, cy, sz.x, cy);

        // Draw depopulated BGA ball slots as faint X markers so user can click to restore
        if (m_spec.mode == library::PadArrayMode::BgaGrid && !m_spec.depopulated_balls.empty())
        {
            const int    nr = std::clamp(m_spec.count_primary, 1, 32);
            const int    nc = std::clamp(m_spec.count_secondary, 1, 32);
            const double px = std::max(0.15, m_spec.pitch_x_mm);
            const double py = std::max(0.15, m_spec.pitch_y_mm);
            const double x0 = -0.5 * static_cast<double>(nc - 1) * px;
            const double y0 = -0.5 * static_cast<double>(nr - 1) * py;
            const double rPx = std::max(3.0, 0.5 * std::min(m_spec.master_w_mm, m_spec.master_h_mm) * scale);

            wxPen voidPen(wxColour(148, 163, 184, 80), 1, wxPENSTYLE_SHORT_DASH);
            gc->SetPen(voidPen);
            gc->SetBrush(wxBrush(wxColour(255, 255, 255, 10)));
            for (int r = 0; r < nr; ++r)
            {
                const std::string rl = library::JedecBgaRowLabel(r);
                for (int c = 0; c < nc; ++c)
                {
                    const std::string id = rl + std::to_string(c + 1);
                    if (m_spec.depopulated_balls.count(id) == 0) continue;
                    const double pxX = cx + (x0 + c * px) * scale;
                    const double pxY = cy + (y0 + r * py) * scale;
                    gc->DrawEllipse(pxX - rPx, pxY - rPx, rPx * 2.0, rPx * 2.0);
                }
            }
        }

        // Draw generated pads: golden master pad + cyan translucent ghosts
        wxFont numFont = GetFont();
        numFont.SetPointSize(7);
        numFont.SetWeight(wxFONTWEIGHT_BOLD);

        for (const auto& p : m_res.pads)
        {
            const double pxX = cx + p.x_mm * scale;
            const double pxY = cy + p.y_mm * scale;
            const double wPx = std::max(5.0, p.w_mm * scale);
            const double hPx = std::max(5.0, p.h_mm * scale);

            if (p.is_master)
            {
                gc->SetBrush(wxBrush(wxColour(245, 158, 11, 235)));
                gc->SetPen(wxPen(wxColour(254, 240, 138), 2));
            }
            else if (p.is_ep)
            {
                gc->SetBrush(wxBrush(wxColour(185, 28, 28, 175)));
                gc->SetPen(wxPen(wxColour(252, 165, 165), 1, wxPENSTYLE_SHORT_DASH));
            }
            else
            {
                gc->SetBrush(wxBrush(wxColour(56, 189, 248, 68)));
                gc->SetPen(wxPen(wxColour(56, 189, 248, 220), 1, wxPENSTYLE_SHORT_DASH));
            }

            if (p.is_round)
            {
                gc->DrawEllipse(pxX - wPx * 0.5, pxY - hPx * 0.5, wPx, hPx);
            }
            else
            {
                const double r = std::min(wPx, hPx) * 0.22;
                gc->DrawRoundedRectangle(pxX - wPx * 0.5, pxY - hPx * 0.5, wPx, hPx, r);
            }

            // Draw EP paste apertures
            if (p.is_ep && !m_res.ep_plan.paste_apertures.empty())
            {
                gc->SetBrush(wxBrush(wxColour(203, 213, 225, 95)));
                gc->SetPen(wxPen(wxColour(226, 232, 240, 180), 1, wxPENSTYLE_DOT));
                for (const auto& ap : m_res.ep_plan.paste_apertures)
                {
                    const double ax = cx + ap.x_mm * scale;
                    const double ay = cy + ap.y_mm * scale;
                    const double aw = std::max(3.0, ap.w_mm * scale);
                    const double ah = std::max(3.0, ap.h_mm * scale);
                    gc->DrawRoundedRectangle(ax - aw * 0.5, ay - ah * 0.5, aw, ah, 2.0);
                }
            }

            if (std::min(wPx, hPx) >= 12.0 || p.is_master || p.is_ep)
            {
                gc->SetFont(numFont, p.is_master ? wxColour(20, 20, 20) : wxColour(241, 245, 249));
                const wxString lbl = U8(p.number);
                double         tw = 0.0, th = 0.0;
                gc->GetTextExtent(lbl, &tw, &th);
                gc->DrawText(lbl, pxX - tw * 0.5, pxY - th * 0.5);
            }
        }

        // Top HUD hint inside canvas
        wxFont hudFont = GetFont();
        hudFont.SetPointSize(8);
        gc->SetFont(hudFont, wxColour(203, 213, 225));
        const wxString hint = (m_spec.mode == library::PadArrayMode::BgaGrid)
                                  ? wxString::FromUTF8("金色=母焊盘 · 青色=即将一次生成的球阵 · 点击任意球位可镂空/恢复空球")
                                  : wxString::FromUTF8("金色=原始母焊盘 · 青色虚影=点击确认后一次生成的全部焊盘（支持 Ctrl+Z 单步撤销）");
        gc->DrawText(hint, 12, 8);
    }

    library::PadArraySpec                   m_spec;
    library::PadArrayResult                 m_res;
    std::function<void(const std::string&)> m_onToggleBall;
};

// ============================================================================
// 1B. One-Pad Multi-Side Array Sequoia Dialog
// ============================================================================
class LixteenFpArrayDialog final : public wxDialog
{
public:
    LixteenFpArrayDialog(wxWindow* aParent, const nlohmann::json& aIn)
        : wxDialog(aParent, wxID_ANY, wxString::FromUTF8("一焊盘智能多边阵列生成"),
                   wxDefaultPosition, wxSize(920, 580),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    {
        const LIXTEEN_THEME_MODE mode = LixteenGetActiveThemeMode();
        m_pal                         = GetMacPalette(mode);
        m_dark                        = m_pal.dark;
        SetBackgroundColour(m_pal.surfaceBg);
        SetForegroundColour(m_pal.textPrimary);
        ApplyMacWindowTitlebarTheme(this, m_dark);
        SetIcons(CreateLixteenAppIconBundle());

        m_spec.master_w_mm     = aIn.value("master_w_mm", 1.50);
        m_spec.master_h_mm     = aIn.value("master_h_mm", 0.62);
        m_spec.master_drill_mm = aIn.value("master_drill_mm", 0.0);
        m_spec.roundrect_ratio = aIn.value("roundrect_ratio", 0.25);
        m_spec.start_number    = std::max(1, aIn.value("start_number", 1));
        m_spec.mode            = library::PadArrayMode::DualRow;

        auto* root = new wxBoxSizer(wxVERTICAL);

        // Header bar
        auto* hdr = new wxBoxSizer(wxHORIZONTAL);
        auto* ttl = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("一焊盘智能多边阵列（一次生成双排 / 四边+EP / BGA 镂空 / 单排）"));
        wxFont tf = ttl->GetFont();
        tf.SetWeight(wxFONTWEIGHT_BOLD);
        tf.SetPointSize(tf.GetPointSize() + 2);
        ttl->SetFont(tf);
        ttl->SetForegroundColour(m_pal.textPrimary);
        hdr->Add(ttl, 1, wxALIGN_CENTER_VERTICAL);
        m_bridgeBadge = new MacStatusBadge(this, wxString::FromUTF8("阻焊桥检查"), MacBadgeTone::Success);
        m_bridgeBadge->ApplyTheme(m_dark);
        hdr->Add(m_bridgeBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 8);
        root->Add(hdr, 0, wxEXPAND | wxALL, 14);

        // Mode segmented bar
        std::vector<MacSegmentedControl::SegmentItem> modeSegs = {
            {MacIconId::None, wxString::FromUTF8("双排对称 (SOP/排针)"), wxString::FromUTF8("1 次同时生成左右两排")},
            {MacIconId::None, wxString::FromUTF8("四边环绕 (QFN/LQFP)"), wxString::FromUTF8("1 次生成四边 + 自动转90° + 可选EP")},
            {MacIconId::None, wxString::FromUTF8("BGA 矩阵 (可点镂空)"), wxString::FromUTF8("JEDEC 字母行自动跳 IOQSXZ，点击球位镂空")},
            {MacIconId::None, wxString::FromUTF8("单排步进"), wxString::FromUTF8("线性单排等距复制")},
            {MacIconId::None, wxString::FromUTF8("环形阵列"), wxString::FromUTF8("圆周等角度排布")},
        };
        m_modeSeg = new MacSegmentedControl(this, wxID_ANY, modeSegs);
        m_modeSeg->ApplyTheme(m_dark);
        m_modeSeg->SetSelectedIndex(0);
        m_modeSeg->SetOnChanged([this](int idx) { onModeChanged(idx); });
        root->Add(m_modeSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 14);

        // Body split: left params card + right live vector preview canvas
        auto* body = new wxBoxSizer(wxHORIZONTAL);

        auto* leftCard = new MacCardPanel(this, 10);
        leftCard->SetCardColours(m_pal.cardBg, m_pal.hairline);
        auto* ls = new wxBoxSizer(wxVERTICAL);

        auto* grid = new wxFlexGridSizer(2, 8, 10);
        grid->AddGrowableCol(1, 1);

        auto addRow = [&](const char* aLabel, wxWindow* aCtrl, wxStaticText** aOutLbl = nullptr)
        {
            auto* l = new wxStaticText(leftCard, wxID_ANY, wxString::FromUTF8(aLabel));
            l->SetForegroundColour(m_pal.textSecondary);
            if (aOutLbl) *aOutLbl = l;
            grid->Add(l, 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(aCtrl, 1, wxEXPAND);
        };

        m_n1Spin = new wxSpinCtrl(leftCard, wxID_ANY, "4", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 128, 4);
        m_n2Spin = new wxSpinCtrl(leftCard, wxID_ANY, "4", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 128, 4);
        m_pitchXCtrl = new wxTextCtrl(leftCard, wxID_ANY, "1.27");
        m_pitchYCtrl = new wxTextCtrl(leftCard, wxID_ANY, "1.27");
        m_spanXCtrl  = new wxTextCtrl(leftCard, wxID_ANY, "5.40");
        m_spanYCtrl  = new wxTextCtrl(leftCard, wxID_ANY, "5.40");
        m_padWCtrl   = new wxTextCtrl(leftCard, wxID_ANY, FormatFixed(m_spec.master_w_mm));
        m_padHCtrl   = new wxTextCtrl(leftCard, wxID_ANY, FormatFixed(m_spec.master_h_mm));
        m_startNumSpin = new wxSpinCtrl(leftCard, wxID_ANY, std::to_string(m_spec.start_number), wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 9999, m_spec.start_number);

        m_dualOrdSeg = new MacSegmentedControl(
            leftCard, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("IC 逆时针"), wxString::FromUTF8("1..N / N+1..2N 标准 IC 编号")},
                {MacIconId::None, wxString::FromUTF8("排针奇偶"), wxString::FromUTF8("1,3,5 / 2,4,6 排针编号")},
            });
        m_dualOrdSeg->ApplyTheme(m_dark);
        m_dualOrdSeg->SetSegmentMetricsDip(86, 26);
        m_dualOrdSeg->SetSelectedIndex(0);
        m_dualOrdSeg->SetOnChanged([this](int) { rebuildPreview(); });

        for (wxWindow* c : std::initializer_list<wxWindow*>{m_pitchXCtrl, m_pitchYCtrl, m_spanXCtrl, m_spanYCtrl, m_padWCtrl, m_padHCtrl})
            StyleInputCtrl(c, m_pal);

        addRow("主边脚数 / 行数", m_n1Spin, &m_n1Lbl);
        addRow("副边脚数 / 列数", m_n2Spin, &m_n2Lbl);
        addRow("X 间距 Pitch (mm)", m_pitchXCtrl);
        addRow("Y 间距 Pitch (mm)", m_pitchYCtrl);
        addRow("左右中心跨距 (mm)", m_spanXCtrl);
        addRow("上下中心跨距 (mm)", m_spanYCtrl);
        addRow("母焊盘宽 W (mm)", m_padWCtrl);
        addRow("母焊盘高 H (mm)", m_padHCtrl);
        addRow("起始编号", m_startNumSpin);
        addRow("双排编号规则", m_dualOrdSeg);

        ls->Add(grid, 0, wxEXPAND | wxALL, 12);

        m_autoRotChk = new wxCheckBox(leftCard, wxID_ANY, wxString::FromUTF8("四边模式自动把上下边焊盘旋转 90°"));
        m_autoRotChk->SetValue(true);
        m_autoRotChk->SetForegroundColour(m_pal.textPrimary);
        ls->Add(m_autoRotChk, 0, wxLEFT | wxRIGHT | wxBOTTOM, 8);

        m_addEpChk = new wxCheckBox(leftCard, wxID_ANY, wxString::FromUTF8("同步生成中心散热焊盘 EP + 62% 矩阵钢网分窗"));
        m_addEpChk->SetValue(true);
        m_addEpChk->SetForegroundColour(m_pal.textPrimary);
        ls->Add(m_addEpChk, 0, wxLEFT | wxRIGHT | wxBOTTOM, 8);

        m_singleHorizChk = new wxCheckBox(leftCard, wxID_ANY, wxString::FromUTF8("单排模式沿水平方向排布（默认纵向）"));
        m_singleHorizChk->SetValue(false);
        m_singleHorizChk->SetForegroundColour(m_pal.textPrimary);
        ls->Add(m_singleHorizChk, 0, wxLEFT | wxRIGHT | wxBOTTOM, 8);

        m_replaceExistingChk = new wxCheckBox(leftCard, wxID_ANY, wxString::FromUTF8("生成时替换当前选中的母焊盘（避免原地重叠）"));
        m_replaceExistingChk->SetValue(true);
        m_replaceExistingChk->SetForegroundColour(m_pal.textPrimary);
        ls->Add(m_replaceExistingChk, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);

        m_summaryLbl = new wxStaticText(leftCard, wxID_ANY, wxEmptyString);
        m_summaryLbl->SetForegroundColour(m_pal.accent);
        ls->Add(m_summaryLbl, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);

        leftCard->SetSizer(ls);
        body->Add(leftCard, 0, wxEXPAND | wxRIGHT, 12);
        leftCard->SetMinSize(wxSize(330, -1));

        m_canvas = new FpArrayPreviewCanvas(this);
        m_canvas->SetOnToggleBall([this](const std::string& ball) {
            if (m_spec.depopulated_balls.count(ball) > 0) m_spec.depopulated_balls.erase(ball);
            else m_spec.depopulated_balls.insert(ball);
            rebuildPreview();
        });
        body->Add(m_canvas, 1, wxEXPAND);
        root->Add(body, 1, wxEXPAND | wxLEFT | wxRIGHT, 14);

        // Footer buttons
        auto* ftr = new wxBoxSizer(wxHORIZONTAL);
        auto* cancelBtn = new MacToolbarButton(this, wxID_CANCEL, wxString::FromUTF8("取消"), MacIconId::None, MacButtonVariant::Capsule);
        cancelBtn->ApplyTheme(m_dark);
        auto* okBtn = new MacToolbarButton(this, wxID_OK, wxString::FromUTF8("一次落盘生成全部焊盘"), MacIconId::None, MacButtonVariant::PrimaryAccent);
        okBtn->ApplyTheme(m_dark);
        cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
        okBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
        ftr->AddStretchSpacer();
        ftr->Add(cancelBtn, 0, wxRIGHT, 8);
        ftr->Add(okBtn, 0);
        root->Add(ftr, 0, wxEXPAND | wxALL, 14);

        SetSizer(root);

        // Bind live updates
        auto bindRefresh = [this](wxWindow* w) {
            if (auto* t = dynamic_cast<wxTextCtrl*>(w)) t->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { rebuildPreview(); });
            if (auto* s = dynamic_cast<wxSpinCtrl*>(w)) s->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) { rebuildPreview(); });
            if (auto* c = dynamic_cast<wxCheckBox*>(w)) c->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) { rebuildPreview(); });
        };
        for (wxWindow* w : std::initializer_list<wxWindow*>{m_n1Spin, m_n2Spin, m_pitchXCtrl, m_pitchYCtrl, m_spanXCtrl, m_spanYCtrl, m_padWCtrl, m_padHCtrl, m_startNumSpin, m_autoRotChk, m_addEpChk, m_singleHorizChk})
            bindRefresh(w);

        onModeChanged(0);
        CenterOnParent();
    }

    std::string BuildResultJson() const
    {
        nlohmann::json padsArr = nlohmann::json::array();
        for (const auto& p : m_lastRes.pads)
        {
            padsArr.push_back({
                {"number", p.number},
                {"x_mm", p.x_mm},
                {"y_mm", p.y_mm},
                {"w_mm", p.w_mm},
                {"h_mm", p.h_mm},
                {"drill_mm", p.drill_mm},
                {"angle_deg", p.angle_deg},
                {"is_round", p.is_round},
                {"is_ep", p.is_ep},
            });
        }
        nlohmann::json epAps = nlohmann::json::array();
        for (const auto& ap : m_lastRes.ep_plan.paste_apertures)
        {
            epAps.push_back({{"x_mm", ap.x_mm}, {"y_mm", ap.y_mm}, {"w_mm", ap.w_mm}, {"h_mm", ap.h_mm}});
        }
        nlohmann::json epVias = nlohmann::json::array();
        for (const auto& v : m_lastRes.ep_plan.thermal_vias)
        {
            epVias.push_back({{"x_mm", v.x_mm}, {"y_mm", v.y_mm}, {"drill_mm", v.drill_mm}, {"pad_mm", v.pad_mm}});
        }
        nlohmann::json out = {
            {"ok", m_lastRes.ok},
            {"replace_selected_master", m_replaceExistingChk ? m_replaceExistingChk->GetValue() : true},
            {"roundrect_ratio", m_spec.roundrect_ratio},
            {"pads", std::move(padsArr)},
            {"ep_paste_apertures", std::move(epAps)},
            {"ep_thermal_vias", std::move(epVias)},
        };
        return out.dump();
    }

private:
    void onModeChanged(int aIdx)
    {
        if (aIdx == 0)
        {
            m_spec.mode = library::PadArrayMode::DualRow;
            m_n1Spin->SetValue(4);
            m_pitchYCtrl->ChangeValue("1.27");
            m_spanXCtrl->ChangeValue("5.40");
            m_padWCtrl->ChangeValue(FormatFixed(std::max(0.8, m_spec.master_w_mm)));
            m_padHCtrl->ChangeValue("0.62");
        }
        else if (aIdx == 1)
        {
            m_spec.mode = library::PadArrayMode::QuadSide;
            m_n1Spin->SetValue(6);
            m_n2Spin->SetValue(6);
            m_pitchXCtrl->ChangeValue("0.50");
            m_pitchYCtrl->ChangeValue("0.50");
            m_spanXCtrl->ChangeValue("3.90");
            m_spanYCtrl->ChangeValue("3.90");
            m_padWCtrl->ChangeValue("0.85");
            m_padHCtrl->ChangeValue("0.28");
        }
        else if (aIdx == 2)
        {
            m_spec.mode = library::PadArrayMode::BgaGrid;
            m_n1Spin->SetValue(6);
            m_n2Spin->SetValue(6);
            m_pitchXCtrl->ChangeValue("0.80");
            m_pitchYCtrl->ChangeValue("0.80");
            m_padWCtrl->ChangeValue("0.40");
            m_padHCtrl->ChangeValue("0.40");
        }
        else if (aIdx == 3)
        {
            m_spec.mode = library::PadArrayMode::SingleRow;
            m_n1Spin->SetValue(6);
            m_pitchXCtrl->ChangeValue("1.27");
            m_pitchYCtrl->ChangeValue("1.27");
        }
        else
        {
            m_spec.mode = library::PadArrayMode::Circular;
            m_n1Spin->SetValue(8);
            m_spanXCtrl->ChangeValue("6.00");
        }

        const bool isQuad   = (m_spec.mode == library::PadArrayMode::QuadSide);
        const bool isBga    = (m_spec.mode == library::PadArrayMode::BgaGrid);
        const bool isDual   = (m_spec.mode == library::PadArrayMode::DualRow);
        const bool isSingle = (m_spec.mode == library::PadArrayMode::SingleRow);

        m_n2Spin->Enable(isQuad || isBga);
        m_spanXCtrl->Enable(isDual || isQuad || m_spec.mode == library::PadArrayMode::Circular);
        m_spanYCtrl->Enable(isQuad);
        m_dualOrdSeg->Enable(isDual);
        m_autoRotChk->Enable(isQuad);
        m_addEpChk->Enable(isQuad);
        m_singleHorizChk->Enable(isSingle);

        rebuildPreview();
    }

    void rebuildPreview()
    {
        m_spec.count_primary      = m_n1Spin->GetValue();
        m_spec.count_secondary    = m_n2Spin->GetValue();
        m_spec.pitch_x_mm         = ParseCtrlDouble(m_pitchXCtrl, 1.27);
        m_spec.pitch_y_mm         = ParseCtrlDouble(m_pitchYCtrl, 1.27);
        m_spec.span_x_mm          = ParseCtrlDouble(m_spanXCtrl, 5.40);
        m_spec.span_y_mm          = ParseCtrlDouble(m_spanYCtrl, 5.40);
        m_spec.circular_radius_mm = m_spec.span_x_mm * 0.5;
        m_spec.master_w_mm        = ParseCtrlDouble(m_padWCtrl, 0.85);
        m_spec.master_h_mm        = ParseCtrlDouble(m_padHCtrl, 0.28);
        m_spec.start_number       = m_startNumSpin->GetValue();
        m_spec.dual_numbering     = (m_dualOrdSeg->GetSelectedIndex() == 1)
                                        ? library::DualRowNumbering::OddEvenConnector
                                        : library::DualRowNumbering::CounterClockwiseIC;
        m_spec.auto_rotate_quad   = m_autoRotChk->GetValue();
        m_spec.add_center_ep      = (m_spec.mode == library::PadArrayMode::QuadSide) && m_addEpChk->GetValue();
        m_spec.single_horizontal  = m_singleHorizChk->GetValue();

        m_lastRes = library::GenerateMultiSidePadArray(m_spec);
        m_canvas->SetPreviewData(m_spec, m_lastRes);

        const double br = m_lastRes.estimated_bridge_mm;
        if (br < 0.08)
        {
            m_bridgeBadge->SetBadge(wxString::FromUTF8("阻焊桥 ") + FormatFixed(br) + wxString::FromUTF8(" mm < 0.08 (连锡风险)"), MacBadgeTone::Danger);
        }
        else
        {
            m_bridgeBadge->SetBadge(wxString::FromUTF8("阻焊桥 ") + FormatFixed(br) + wxString::FromUTF8(" mm >= 0.08 达标"), MacBadgeTone::Success);
        }
        m_summaryLbl->SetLabel(wxString::Format(wxString::FromUTF8("本次操作将一次生成 %zu 个焊盘"), m_lastRes.pads.size()));
    }

    MacThemePalette         m_pal;
    bool                    m_dark = true;
    library::PadArraySpec   m_spec;
    library::PadArrayResult m_lastRes;

    MacSegmentedControl*  m_modeSeg            = nullptr;
    MacStatusBadge*       m_bridgeBadge        = nullptr;
    FpArrayPreviewCanvas* m_canvas             = nullptr;
    wxStaticText*         m_n1Lbl              = nullptr;
    wxStaticText*         m_n2Lbl              = nullptr;
    wxSpinCtrl*           m_n1Spin             = nullptr;
    wxSpinCtrl*           m_n2Spin             = nullptr;
    wxTextCtrl*           m_pitchXCtrl         = nullptr;
    wxTextCtrl*           m_pitchYCtrl         = nullptr;
    wxTextCtrl*           m_spanXCtrl          = nullptr;
    wxTextCtrl*           m_spanYCtrl          = nullptr;
    wxTextCtrl*           m_padWCtrl           = nullptr;
    wxTextCtrl*           m_padHCtrl           = nullptr;
    wxSpinCtrl*           m_startNumSpin       = nullptr;
    MacSegmentedControl*  m_dualOrdSeg         = nullptr;
    wxCheckBox*           m_autoRotChk         = nullptr;
    wxCheckBox*           m_addEpChk           = nullptr;
    wxCheckBox*           m_singleHorizChk     = nullptr;
    wxCheckBox*           m_replaceExistingChk = nullptr;
    wxStaticText*         m_summaryLbl         = nullptr;
};

// ============================================================================
// 2. Reusable Named Padstack Manager Dialog
// ============================================================================
class LixteenFpPadstackDialog final : public wxDialog
{
public:
    LixteenFpPadstackDialog(wxWindow* aParent, const nlohmann::json& aIn)
        : wxDialog(aParent, wxID_ANY, wxString::FromUTF8("可复用命名焊盘栈管理器（同步全封装同类焊盘）"),
                   wxDefaultPosition, wxSize(760, 480),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    {
        m_pal     = GetMacPalette(LixteenGetActiveThemeMode());
        m_dark    = m_pal.dark;
        m_presets = library::BuiltinPadstackPresets();
        SetBackgroundColour(m_pal.surfaceBg);
        SetForegroundColour(m_pal.textPrimary);
        ApplyMacWindowTitlebarTheme(this, m_dark);
        SetIcons(CreateLixteenAppIconBundle());

        const double initW     = aIn.value("w_mm", 0.28);
        const double initH     = aIn.value("h_mm", 0.85);
        const double initMask  = aIn.value("mask_mm", 0.05);
        const double initPitch = aIn.value("pitch_mm", 0.50);

        auto* root = new wxBoxSizer(wxVERTICAL);
        auto* hdr  = new wxBoxSizer(wxHORIZONTAL);
        auto* ttl  = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("选择预置焊盘栈模板或自定义参数，改一处同步更新同类焊盘"));
        wxFont tf  = ttl->GetFont();
        tf.SetWeight(wxFONTWEIGHT_BOLD);
        ttl->SetFont(tf);
        ttl->SetForegroundColour(m_pal.textPrimary);
        hdr->Add(ttl, 1, wxALIGN_CENTER_VERTICAL);
        m_bridgeBadge = new MacStatusBadge(this, wxEmptyString, MacBadgeTone::Success);
        m_bridgeBadge->ApplyTheme(m_dark);
        hdr->Add(m_bridgeBadge, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 8);
        root->Add(hdr, 0, wxEXPAND | wxALL, 14);

        auto* body = new wxBoxSizer(wxHORIZONTAL);

        // Left: built-in presets list
        m_list = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(310, -1), wxLC_REPORT | wxLC_SINGLE_SEL);
        m_list->SetBackgroundColour(m_pal.cardBg);
        m_list->SetForegroundColour(m_pal.textPrimary);
        m_list->InsertColumn(0, wxString::FromUTF8("焊盘栈名称"), wxLIST_FORMAT_LEFT, 165);
        m_list->InsertColumn(1, wxString::FromUTF8("规格"), wxLIST_FORMAT_LEFT, 130);
        for (std::size_t i = 0; i < m_presets.size(); ++i)
        {
            const long row = m_list->InsertItem(static_cast<long>(i), U8(m_presets[i].id));
            m_list->SetItem(row, 1, FormatFixed(m_presets[i].width_mm) + "x" + FormatFixed(m_presets[i].height_mm));
        }
        m_list->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent& evt) {
            const long idx = evt.GetIndex();
            if (idx >= 0 && static_cast<std::size_t>(idx) < m_presets.size())
            {
                const auto& p = m_presets[static_cast<std::size_t>(idx)];
                m_wCtrl->ChangeValue(FormatFixed(p.width_mm));
                m_hCtrl->ChangeValue(FormatFixed(p.height_mm));
                m_drillCtrl->ChangeValue(FormatFixed(p.drill_w_mm));
                m_maskCtrl->ChangeValue(FormatFixed(p.mask_margin_mm));
                m_pasteCtrl->ChangeValue(FormatFixed(p.paste_ratio * 100.0, 0));
                m_rrCtrl->ChangeValue(FormatFixed(p.roundrect_ratio * 100.0, 0));
                m_pitchCtrl->ChangeValue(FormatFixed(p.ref_pitch_mm));
                m_circleChk->SetValue(p.is_circle);
                updateBridge();
            }
        });
        body->Add(m_list, 0, wxEXPAND | wxRIGHT, 12);

        // Right: parameters card
        auto* card = new MacCardPanel(this, 10);
        card->SetCardColours(m_pal.cardBg, m_pal.hairline);
        auto* cs   = new wxBoxSizer(wxVERTICAL);
        auto* grid = new wxFlexGridSizer(2, 8, 10);
        grid->AddGrowableCol(1, 1);

        auto addRow = [&](const char* lbl, wxWindow* ctrl) {
            auto* l = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(lbl));
            l->SetForegroundColour(m_pal.textSecondary);
            grid->Add(l, 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(ctrl, 1, wxEXPAND);
        };

        m_wCtrl     = new wxTextCtrl(card, wxID_ANY, FormatFixed(initW));
        m_hCtrl     = new wxTextCtrl(card, wxID_ANY, FormatFixed(initH));
        m_drillCtrl = new wxTextCtrl(card, wxID_ANY, "0.00");
        m_maskCtrl  = new wxTextCtrl(card, wxID_ANY, FormatFixed(initMask));
        m_pasteCtrl = new wxTextCtrl(card, wxID_ANY, "100");
        m_rrCtrl    = new wxTextCtrl(card, wxID_ANY, "25");
        m_pitchCtrl = new wxTextCtrl(card, wxID_ANY, FormatFixed(initPitch));

        m_scopeSeg = new MacSegmentedControl(
            card, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("同尺寸焊盘"), wxString::FromUTF8("更新全部同尺寸同类焊盘（推荐）")},
                {MacIconId::None, wxString::FromUTF8("周边全部"), wxString::FromUTF8("更新全部非散热周边引脚焊盘")},
                {MacIconId::None, wxString::FromUTF8("仅当前选中"), wxString::FromUTF8("仅更新当前选中的焊盘")},
            });
        m_scopeSeg->ApplyTheme(m_dark);
        m_scopeSeg->SetSegmentMetricsDip(76, 26);
        m_scopeSeg->SetSelectedIndex(0);

        for (wxWindow* c : std::initializer_list<wxWindow*>{m_wCtrl, m_hCtrl, m_drillCtrl, m_maskCtrl, m_pasteCtrl, m_rrCtrl, m_pitchCtrl})
        {
            StyleInputCtrl(c, m_pal);
            static_cast<wxTextCtrl*>(c)->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { updateBridge(); });
        }

        addRow("焊盘宽 W (mm)", m_wCtrl);
        addRow("焊盘高 H (mm)", m_hCtrl);
        addRow("钻孔径 Drill (0=贴片)", m_drillCtrl);
        addRow("阻焊单边开窗 (mm)", m_maskCtrl);
        addRow("钢网开窗比例 (%)", m_pasteCtrl);
        addRow("圆角比例 (%)", m_rrCtrl);
        addRow("参考引脚间距 Pitch (mm)", m_pitchCtrl);
        addRow("联动生效范围", m_scopeSeg);

        cs->Add(grid, 0, wxEXPAND | wxALL, 12);

        m_circleChk = new wxCheckBox(card, wxID_ANY, wxString::FromUTF8("圆形焊盘（如 BGA 焊球 / 圆通孔）"));
        m_circleChk->SetForegroundColour(m_pal.textPrimary);
        cs->Add(m_circleChk, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);

        m_formulaLbl = new wxStaticText(card, wxID_ANY, wxEmptyString);
        m_formulaLbl->SetForegroundColour(m_pal.textSecondary);
        cs->Add(m_formulaLbl, 0, wxLEFT | wxRIGHT | wxBOTTOM, 10);

        card->SetSizer(cs);
        body->Add(card, 1, wxEXPAND);
        root->Add(body, 1, wxEXPAND | wxLEFT | wxRIGHT, 14);

        auto* ftr       = new wxBoxSizer(wxHORIZONTAL);
        auto* cancelBtn = new MacToolbarButton(this, wxID_CANCEL, wxString::FromUTF8("取消"), MacIconId::None, MacButtonVariant::Capsule);
        cancelBtn->ApplyTheme(m_dark);
        auto* okBtn = new MacToolbarButton(this, wxID_OK, wxString::FromUTF8("应用焊盘栈并联动更新"), MacIconId::None, MacButtonVariant::PrimaryAccent);
        okBtn->ApplyTheme(m_dark);
        cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
        okBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
        ftr->AddStretchSpacer();
        ftr->Add(cancelBtn, 0, wxRIGHT, 8);
        ftr->Add(okBtn, 0);
        root->Add(ftr, 0, wxEXPAND | wxALL, 14);

        SetSizer(root);
        updateBridge();
        CenterOnParent();
    }

    std::string BuildResultJson() const
    {
        const double pastePct = std::clamp(ParseCtrlDouble(m_pasteCtrl, 100.0), 10.0, 120.0);
        const double rrPct    = std::clamp(ParseCtrlDouble(m_rrCtrl, 25.0), 0.0, 50.0);
        nlohmann::json out = {
            {"ok", true},
            {"w_mm", ParseCtrlDouble(m_wCtrl, 0.28)},
            {"h_mm", ParseCtrlDouble(m_hCtrl, 0.85)},
            {"drill_mm", std::max(0.0, ParseCtrlDouble(m_drillCtrl, 0.0))},
            {"mask_mm", ParseCtrlDouble(m_maskCtrl, 0.05)},
            {"paste_ratio", pastePct / 100.0},
            {"roundrect_ratio", rrPct / 100.0},
            {"is_circle", m_circleChk->GetValue()},
            {"scope", m_scopeSeg->GetSelectedIndex()}, // 0=same-size, 1=all-non-ep, 2=selected-only
        };
        return out.dump();
    }

private:
    void updateBridge()
    {
        const double w     = ParseCtrlDouble(m_wCtrl, 0.28);
        const double h     = ParseCtrlDouble(m_hCtrl, 0.85);
        const double mask  = ParseCtrlDouble(m_maskCtrl, 0.05);
        const double pitch = ParseCtrlDouble(m_pitchCtrl, 0.50);
        const double narrow = std::min(w, h);
        const double br     = library::ComputeSolderMaskBridgeMm(pitch, narrow, mask);

        m_formulaLbl->SetLabel(wxString::Format(
            wxString::FromUTF8("阻焊桥计算：%.2f - %.2f - 2×%.2f = %.2f mm"), pitch, narrow, mask, br));
        if (br < 0.08)
            m_bridgeBadge->SetBadge(wxString::FromUTF8("阻焊桥不足 (连锡风险)"), MacBadgeTone::Danger);
        else if (br < 0.10)
            m_bridgeBadge->SetBadge(wxString::FromUTF8("高密极限阻焊桥"), MacBadgeTone::Warning);
        else
            m_bridgeBadge->SetBadge(wxString::FromUTF8("阻焊桥达标"), MacBadgeTone::Success);
    }

    MacThemePalette                   m_pal;
    bool                              m_dark = true;
    std::vector<library::PadstackPreset> m_presets;
    wxListCtrl*                       m_list        = nullptr;
    MacStatusBadge*                   m_bridgeBadge = nullptr;
    wxTextCtrl*                       m_wCtrl       = nullptr;
    wxTextCtrl*                       m_hCtrl       = nullptr;
    wxTextCtrl*                       m_drillCtrl   = nullptr;
    wxTextCtrl*                       m_maskCtrl    = nullptr;
    wxTextCtrl*                       m_pasteCtrl   = nullptr;
    wxTextCtrl*                       m_rrCtrl      = nullptr;
    wxTextCtrl*                       m_pitchCtrl   = nullptr;
    MacSegmentedControl*              m_scopeSeg    = nullptr;
    wxCheckBox*                       m_circleChk   = nullptr;
    wxStaticText*                     m_formulaLbl  = nullptr;
};

// ============================================================================
// 3. Symbol Studio 4-Tab Dialog (Die Length + Excel Diff + Batch Place + Batch Mod)
// ============================================================================
class LixteenSymBatchExcelDialog final : public wxDialog
{
public:
    LixteenSymBatchExcelDialog(wxWindow* aParent, const nlohmann::json& aIn)
        : wxDialog(aParent, wxID_ANY, wxString::FromUTF8("符号批量引脚 · Excel 一键改定义 · 芯片封装线长导入"),
                   wxDefaultPosition, wxSize(960, 620),
                   wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    {
        m_pal  = GetMacPalette(LixteenGetActiveThemeMode());
        m_dark = m_pal.dark;
        SetBackgroundColour(m_pal.surfaceBg);
        SetForegroundColour(m_pal.textPrimary);
        ApplyMacWindowTitlebarTheme(this, m_dark);
        SetIcons(CreateLixteenAppIconBundle());

        // Hydrate existing pins & LX_PinDieMap from caller JSON
        if (aIn.contains("pins") && aIn["pins"].is_array())
        {
            for (const auto& j : aIn["pins"])
            {
                library::SymbolPinRecord p;
                p.number          = j.value("number", std::string());
                p.name            = j.value("name", std::string());
                p.electrical_type = j.value("electrical_type", std::string("passive"));
                p.side            = j.value("side", std::string("L"));
                p.group           = j.value("group", std::string());
                p.unit            = std::max(1, j.value("unit", 1));
                p.x_mm            = j.value("x_mm", 0.0);
                p.y_mm            = j.value("y_mm", 0.0);
                p.length_mm       = j.value("length_mm", 2.54);
                p.active_low      = j.value("active_low", false);
                p.die_length_mm   = j.value("die_length_mm", 0.0);
                p.die_delay_ps    = j.value("die_delay_ps", 0.0);
                m_pins.push_back(std::move(p));
            }
        }
        m_dieEntries = library::ParsePinDieMapJson(aIn.value("pin_die_map_json", std::string()));
        for (auto& p : m_pins)
        {
            double mm = 0.0, ps = 0.0;
            if (p.die_length_mm <= 0.0 && library::ResolvePadDieLength(m_dieEntries, p.number, p.name, mm, ps))
            {
                p.die_length_mm = mm;
                p.die_delay_ps  = ps;
            }
        }

        auto* root = new wxBoxSizer(wxVERTICAL);

        // Header
        auto* hdr = new wxBoxSizer(wxHORIZONTAL);
        const std::string symName = aIn.value("symbol_name", std::string("当前符号"));
        auto* ttl = new wxStaticText(this, wxID_ANY, U8("符号批量编辑工作室 · " + symName));
        wxFont tf = ttl->GetFont();
        tf.SetWeight(wxFONTWEIGHT_BOLD);
        tf.SetPointSize(tf.GetPointSize() + 2);
        ttl->SetFont(tf);
        ttl->SetForegroundColour(m_pal.textPrimary);
        hdr->Add(ttl, 1, wxALIGN_CENTER_VERTICAL);
        m_statusBadge = new MacStatusBadge(this, wxString::Format(wxString::FromUTF8("当前 %zu 脚"), m_pins.size()), MacBadgeTone::Accent);
        m_statusBadge->ApplyTheme(m_dark);
        hdr->Add(m_statusBadge, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(hdr, 0, wxEXPAND | wxALL, 14);

        // 4-Tab Segmented Bar
        std::vector<MacSegmentedControl::SegmentItem> tabs = {
            {MacIconId::None, wxString::FromUTF8("1. 原厂封装线长导入 (Die Length)"), wxString::FromUTF8("导入芯片内部打线长度/延时，更新 PCB 自动计入等长")},
            {MacIconId::None, wxString::FromUTF8("2. Excel 一键改引脚定义 (Diff)"), wxString::FromUTF8("外部 .xlsx/.csv 按球号/引脚号精确比对并更新")},
            {MacIconId::None, wxString::FromUTF8("3. 模板批量放一整排引脚"), wxString::FromUTF8("大 BGA / 总线 / 差分对一键 100mil 等距批量放置")},
            {MacIconId::None, wxString::FromUTF8("4. 批量改名与灵活多分区"), wxString::FromUTF8("批量替换名称、改电气类型与灵活合并/拆分 Unit")},
        };
        m_tabSeg = new MacSegmentedControl(this, wxID_ANY, tabs);
        m_tabSeg->ApplyTheme(m_dark);
        m_tabSeg->SetOnChanged([this](int idx) { switchTab(idx); });
        root->Add(m_tabSeg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);

        m_paneHost = new wxPanel(this);
        m_paneHost->SetBackgroundColour(m_pal.surfaceBg);
        m_paneSizer = new wxBoxSizer(wxVERTICAL);
        buildTabDieLength();
        buildTabExcelDiff();
        buildTabBatchPlace();
        buildTabBatchModify();
        m_paneHost->SetSizer(m_paneSizer);
        root->Add(m_paneHost, 1, wxEXPAND | wxLEFT | wxRIGHT, 14);

        // Footer
        auto* ftr = new wxBoxSizer(wxHORIZONTAL);
        m_relayoutChk = new wxCheckBox(this, wxID_ANY, wxString::FromUTF8("应用后同步按原理图拓扑整理并自动拟合外框"));
        m_relayoutChk->SetValue(false);
        m_relayoutChk->SetForegroundColour(m_pal.textPrimary);
        ftr->Add(m_relayoutChk, 0, wxALIGN_CENTER_VERTICAL);
        ftr->AddStretchSpacer();

        auto* cancelBtn = new MacToolbarButton(this, wxID_CANCEL, wxString::FromUTF8("取消"), MacIconId::None, MacButtonVariant::Capsule);
        cancelBtn->ApplyTheme(m_dark);
        auto* applyBtn = new MacToolbarButton(this, wxID_OK, wxString::FromUTF8("写入符号并保存修改"), MacIconId::None, MacButtonVariant::PrimaryAccent);
        applyBtn->ApplyTheme(m_dark);
        cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CANCEL); });
        applyBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
        ftr->Add(cancelBtn, 0, wxRIGHT, 8);
        ftr->Add(applyBtn, 0);
        root->Add(ftr, 0, wxEXPAND | wxALL, 14);

        SetSizer(root);

        const std::string initTab = aIn.value("initial_tab", std::string("excel"));
        int tabIdx = 1;
        if (initTab == "die" || initTab == "die_pcb") tabIdx = 0;
        else if (initTab == "batch") tabIdx = 2;
        else if (initTab == "unit" || initTab == "mod") tabIdx = 3;
        m_tabSeg->SetSelectedIndex(tabIdx);
        switchTab(tabIdx);
        CenterOnParent();
    }

    std::string BuildResultJson() const
    {
        nlohmann::json pinsArr = nlohmann::json::array();
        std::vector<library::PinDieLengthEntry> finalDie;
        for (const auto& p : m_pins)
        {
            pinsArr.push_back({
                {"number", p.number},
                {"name", p.name},
                {"electrical_type", p.electrical_type},
                {"side", p.side},
                {"group", p.group},
                {"unit", std::max(1, p.unit)},
                {"x_mm", p.x_mm},
                {"y_mm", p.y_mm},
                {"length_mm", p.length_mm},
                {"active_low", p.active_low},
                {"die_length_mm", p.die_length_mm},
                {"die_delay_ps", p.die_delay_ps},
            });
            if (p.die_length_mm > 0.0 || p.die_delay_ps > 0.0)
            {
                library::PinDieLengthEntry de;
                de.pin_number  = p.number;
                de.signal_name = p.name;
                de.length_mm   = p.die_length_mm;
                de.delay_ps    = p.die_delay_ps;
                de.source_unit = "mm";
                finalDie.push_back(std::move(de));
            }
        }
        // Preserve any unmatched net-keyed die entries (useful for PCB net-name fallback)
        for (const auto& e : m_dieEntries)
        {
            bool exists = false;
            for (const auto& f : finalDie)
            {
                if (!e.pin_number.empty() && f.pin_number == e.pin_number) { exists = true; break; }
            }
            if (!exists && (e.length_mm > 0.0 || e.delay_ps > 0.0))
            {
                finalDie.push_back(e);
            }
        }

        nlohmann::json out = {
            {"ok", true},
            {"pins", std::move(pinsArr)},
            {"pin_die_map_json", library::SerializePinDieMapJson(finalDie)},
            {"die_entry_count", finalDie.size()},
            {"relayout_requested", m_relayoutChk ? m_relayoutChk->GetValue() : false},
        };
        return out.dump();
    }

private:
    bool pickAndReadTabularFile(std::string& aOutText)
    {
        wxFileDialog dlg(this, wxString::FromUTF8("选择外部 Excel / CSV / IBIS 封装线长表格"),
                         wxEmptyString, wxEmptyString,
                         wxString::FromUTF8("表格文件 (*.xlsx;*.csv;*.tsv;*.txt;*.pkg)|*.xlsx;*.csv;*.tsv;*.txt;*.pkg|所有文件 (*.*)|*.*"),
                         wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dlg.ShowModal() != wxID_OK) return false;
        std::string err;
        const std::filesystem::path p(dlg.GetPath().ToStdWstring());
        if (!library::ReadTabularFileToText(p, aOutText, &err))
        {
            m_statusBadge->SetBadge(U8(err), MacBadgeTone::Danger);
            return false;
        }
        return true;
    }

    void buildTabDieLength()
    {
        m_tabPanes[0] = new wxPanel(m_paneHost);
        m_tabPanes[0]->SetBackgroundColour(m_pal.surfaceBg);
        auto* s = new wxBoxSizer(wxVERTICAL);

        auto* bar = new wxBoxSizer(wxHORIZONTAL);
        auto* btnFile = new MacToolbarButton(m_tabPanes[0], wxID_ANY, wxString::FromUTF8("导入外部 Excel / CSV / .pkg 文件..."), MacIconId::OpenFolder, MacButtonVariant::Capsule);
        btnFile->ApplyTheme(m_dark);
        auto* btnPaste = new MacToolbarButton(m_tabPanes[0], wxID_ANY, wxString::FromUTF8("粘贴剪贴板"), MacIconId::None, MacButtonVariant::Capsule);
        btnPaste->ApplyTheme(m_dark);
        auto* btnApplyDie = new MacToolbarButton(m_tabPanes[0], wxID_ANY, wxString::FromUTF8("匹配并写入符号片内线长"), MacIconId::None, MacButtonVariant::PrimaryAccent);
        btnApplyDie->ApplyTheme(m_dark);
        auto* psLbl = new wxStaticText(m_tabPanes[0], wxID_ANY, wxString::FromUTF8("基板延时换算(ps/mm):"));
        psLbl->SetForegroundColour(m_pal.textSecondary);
        m_psPerMmCtrl = new wxTextCtrl(m_tabPanes[0], wxID_ANY, "6.25", wxDefaultPosition, wxSize(60, -1));
        StyleInputCtrl(m_psPerMmCtrl, m_pal);

        bar->Add(btnFile, 0, wxRIGHT, 6);
        bar->Add(btnPaste, 0, wxRIGHT, 10);
        bar->Add(psLbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
        bar->Add(m_psPerMmCtrl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
        bar->AddStretchSpacer();
        bar->Add(btnApplyDie, 0);
        s->Add(bar, 0, wxEXPAND | wxBOTTOM, 8);

        m_dieTextCtrl = new wxTextCtrl(m_tabPanes[0], wxID_ANY,
            wxString::FromUTF8("Ball,Signal/Net,PackageLength(um)\n"),
            wxDefaultPosition, wxSize(-1, 120), wxTE_MULTILINE);
        StyleInputCtrl(m_dieTextCtrl, m_pal);
        s->Add(m_dieTextCtrl, 0, wxEXPAND | wxBOTTOM, 8);

        m_dieList = new wxListCtrl(m_tabPanes[0], wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT);
        m_dieList->SetBackgroundColour(m_pal.cardBg);
        m_dieList->SetForegroundColour(m_pal.textPrimary);
        m_dieList->InsertColumn(0, wxString::FromUTF8("球号/引脚号"), wxLIST_FORMAT_LEFT, 95);
        m_dieList->InsertColumn(1, wxString::FromUTF8("识别信号 / 网络名"), wxLIST_FORMAT_LEFT, 230);
        m_dieList->InsertColumn(2, wxString::FromUTF8("片内长度 (mm)"), wxLIST_FORMAT_RIGHT, 115);
        m_dieList->InsertColumn(3, wxString::FromUTF8("片内延时 (ps)"), wxLIST_FORMAT_RIGHT, 115);
        m_dieList->InsertColumn(4, wxString::FromUTF8("自动匹配方式"), wxLIST_FORMAT_LEFT, 150);
        s->Add(m_dieList, 1, wxEXPAND);

        m_tabPanes[0]->SetSizer(s);
        m_paneSizer->Add(m_tabPanes[0], 1, wxEXPAND);

        auto refreshDie = [this]() {
            const double psPerMm = ParseCtrlDouble(m_psPerMmCtrl, library::kDefaultSubstratePsPerMm);
            m_lastDieMatch = library::MatchPinDieLengthsToSymbol(m_pins, ToU8(m_dieTextCtrl->GetValue()), psPerMm);
            m_dieList->DeleteAllItems();
            for (std::size_t i = 0; i < m_lastDieMatch.entries.size(); ++i)
            {
                const auto& e   = m_lastDieMatch.entries[i];
                const long  row = m_dieList->InsertItem(static_cast<long>(i), U8(e.pin_number.empty() ? "-" : e.pin_number));
                m_dieList->SetItem(row, 1, U8(e.signal_name));
                m_dieList->SetItem(row, 2, FormatFixed(e.length_mm, 3));
                m_dieList->SetItem(row, 3, FormatFixed(e.delay_ps, 2));
                const wxString how = (e.match_method == "ball_exact")
                                         ? wxString::FromUTF8("球号精确匹配")
                                         : (e.match_method == "net_normalized" ? wxString::FromUTF8("网络名自动匹配") : wxString::FromUTF8("待核对(按网表兜底)"));
                m_dieList->SetItem(row, 4, how);
            }
            if (m_lastDieMatch.ok)
            {
                m_statusBadge->SetBadge(wxString::Format(wxString::FromUTF8("匹配：球号 %d · 网络名 %d · 未命中 %d"),
                                                         m_lastDieMatch.matched_by_pin, m_lastDieMatch.matched_by_net, m_lastDieMatch.unmatched),
                                        m_lastDieMatch.unmatched == 0 ? MacBadgeTone::Success : MacBadgeTone::Warning);
            }
        };

        m_dieTextCtrl->Bind(wxEVT_TEXT, [refreshDie](wxCommandEvent&) { refreshDie(); });
        m_psPerMmCtrl->Bind(wxEVT_TEXT, [refreshDie](wxCommandEvent&) { refreshDie(); });
        btnFile->Bind(wxEVT_BUTTON, [this, refreshDie](wxCommandEvent&) {
            std::string txt;
            if (pickAndReadTabularFile(txt))
            {
                m_dieTextCtrl->ChangeValue(U8(txt));
                refreshDie();
            }
        });
        btnPaste->Bind(wxEVT_BUTTON, [this, refreshDie](wxCommandEvent&) {
            if (wxTheClipboard->Open())
            {
                wxTextDataObject data;
                if (wxTheClipboard->IsSupported(wxDF_TEXT) && wxTheClipboard->GetData(data))
                {
                    m_dieTextCtrl->ChangeValue(data.GetText());
                    refreshDie();
                }
                wxTheClipboard->Close();
            }
        });
        btnApplyDie->Bind(wxEVT_BUTTON, [this, refreshDie](wxCommandEvent&) {
            refreshDie();
            if (!m_lastDieMatch.ok) return;
            int applied = 0;
            m_dieEntries = m_lastDieMatch.entries;
            for (const auto& e : m_lastDieMatch.entries)
            {
                for (auto& p : m_pins)
                {
                    if (!e.pin_number.empty() && p.number == e.pin_number)
                    {
                        p.die_length_mm = e.length_mm;
                        p.die_delay_ps  = e.delay_ps;
                        ++applied;
                    }
                }
            }
            m_statusBadge->SetBadge(wxString::Format(wxString::FromUTF8("已写入 %d 条片内封装线长（更新 PCB 自动同步）"), applied), MacBadgeTone::Success);
        });
    }

    void buildTabExcelDiff()
    {
        m_tabPanes[1] = new wxPanel(m_paneHost);
        m_tabPanes[1]->SetBackgroundColour(m_pal.surfaceBg);
        auto* s = new wxBoxSizer(wxVERTICAL);

        auto* bar = new wxBoxSizer(wxHORIZONTAL);
        auto* btnFile = new MacToolbarButton(m_tabPanes[1], wxID_ANY, wxString::FromUTF8("导入外部 Excel / CSV..."), MacIconId::OpenFolder, MacButtonVariant::Capsule);
        btnFile->ApplyTheme(m_dark);
        auto* btnExport = new MacToolbarButton(m_tabPanes[1], wxID_ANY, wxString::FromUTF8("导出当前引脚模板 (.csv)..."), MacIconId::Save, MacButtonVariant::Capsule);
        btnExport->ApplyTheme(m_dark);
        m_addMissingChk = new wxCheckBox(m_tabPanes[1], wxID_ANY, wxString::FromUTF8("Excel 新增球号自动补放"));
        m_addMissingChk->SetValue(true);
        m_addMissingChk->SetForegroundColour(m_pal.textPrimary);
        auto* btnApplyDiff = new MacToolbarButton(m_tabPanes[1], wxID_ANY, wxString::FromUTF8("一键应用 Diff 更新"), MacIconId::None, MacButtonVariant::PrimaryAccent);
        btnApplyDiff->ApplyTheme(m_dark);

        bar->Add(btnFile, 0, wxRIGHT, 6);
        bar->Add(btnExport, 0, wxRIGHT, 10);
        bar->Add(m_addMissingChk, 0, wxALIGN_CENTER_VERTICAL);
        bar->AddStretchSpacer();
        bar->Add(btnApplyDiff, 0);
        s->Add(bar, 0, wxEXPAND | wxBOTTOM, 8);

        m_excelTextCtrl = new wxTextCtrl(m_tabPanes[1], wxID_ANY, U8(library::ExportSymbolPinsToCsv(m_pins)),
                                         wxDefaultPosition, wxSize(-1, 130), wxTE_MULTILINE);
        StyleInputCtrl(m_excelTextCtrl, m_pal);
        s->Add(m_excelTextCtrl, 0, wxEXPAND | wxBOTTOM, 8);

        m_diffList = new wxListCtrl(m_tabPanes[1], wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT);
        m_diffList->SetBackgroundColour(m_pal.cardBg);
        m_diffList->SetForegroundColour(m_pal.textPrimary);
        m_diffList->InsertColumn(0, wxString::FromUTF8("球号/脚号"), wxLIST_FORMAT_LEFT, 85);
        m_diffList->InsertColumn(1, wxString::FromUTF8("状态"), wxLIST_FORMAT_LEFT, 75);
        m_diffList->InsertColumn(2, wxString::FromUTF8("名称变更预览"), wxLIST_FORMAT_LEFT, 260);
        m_diffList->InsertColumn(3, wxString::FromUTF8("电气类型"), wxLIST_FORMAT_LEFT, 115);
        m_diffList->InsertColumn(4, wxString::FromUTF8("分区 Unit"), wxLIST_FORMAT_LEFT, 90);
        s->Add(m_diffList, 1, wxEXPAND);

        m_tabPanes[1]->SetSizer(s);
        m_paneSizer->Add(m_tabPanes[1], 1, wxEXPAND);

        auto refreshDiff = [this]() {
            m_lastDiff = library::ComputeSymbolPinExcelDiff(m_pins, ToU8(m_excelTextCtrl->GetValue()));
            m_diffList->DeleteAllItems();
            for (std::size_t i = 0; i < m_lastDiff.rows.size(); ++i)
            {
                const auto& r   = m_lastDiff.rows[i];
                const long  row = m_diffList->InsertItem(static_cast<long>(i), U8(r.number));
                wxString    st  = wxString::FromUTF8("一致");
                if (r.status == library::PinDiffStatus::Modified) st = wxString::FromUTF8("更新");
                else if (r.status == library::PinDiffStatus::Added) st = wxString::FromUTF8("新增");
                else if (r.status == library::PinDiffStatus::KeptOnly) st = wxString::FromUTF8("保留");
                m_diffList->SetItem(row, 1, st);
                m_diffList->SetItem(row, 2, U8(r.summary));
                m_diffList->SetItem(row, 3, U8(r.after.electrical_type));
                m_diffList->SetItem(row, 4, wxString::Format("Unit %c", 'A' + std::max(0, r.after.unit - 1)));
            }
            if (m_lastDiff.ok)
            {
                m_statusBadge->SetBadge(wxString::Format(wxString::FromUTF8("Diff：更新 %d · 新增 %d · 保留 %d"),
                                                         m_lastDiff.modified_count, m_lastDiff.added_count, m_lastDiff.kept_count),
                                        MacBadgeTone::Accent);
            }
        };

        m_excelTextCtrl->Bind(wxEVT_TEXT, [refreshDiff](wxCommandEvent&) { refreshDiff(); });
        btnFile->Bind(wxEVT_BUTTON, [this, refreshDiff](wxCommandEvent&) {
            std::string txt;
            if (pickAndReadTabularFile(txt))
            {
                m_excelTextCtrl->ChangeValue(U8(txt));
                refreshDiff();
            }
        });
        btnExport->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            wxFileDialog dlg(this, wxString::FromUTF8("导出当前符号引脚 CSV 模板"),
                             wxEmptyString, "symbol_pins.csv",
                             "CSV (*.csv)|*.csv", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
            if (dlg.ShowModal() != wxID_OK) return;
            std::ofstream ofs(std::filesystem::path(dlg.GetPath().ToStdWstring()), std::ios::binary);
            if (ofs.is_open())
            {
                const std::string csv = library::ExportSymbolPinsToCsv(m_pins);
                ofs.write(csv.data(), static_cast<std::streamsize>(csv.size()));
                m_statusBadge->SetBadge(wxString::FromUTF8("已导出标准引脚 CSV 模板"), MacBadgeTone::Success);
            }
        });
        btnApplyDiff->Bind(wxEVT_BUTTON, [this, refreshDiff](wxCommandEvent&) {
            refreshDiff();
            if (!m_lastDiff.ok) return;
            m_pins = library::ApplySymbolPinExcelDiff(m_pins, m_lastDiff, m_addMissingChk->GetValue(), false);
            m_statusBadge->SetBadge(wxString::Format(wxString::FromUTF8("已按表格更新完成（当前共 %zu 脚）"), m_pins.size()), MacBadgeTone::Success);
            refreshDiff();
        });
        refreshDiff();
    }

    void buildTabBatchPlace()
    {
        m_tabPanes[2] = new wxPanel(m_paneHost);
        m_tabPanes[2]->SetBackgroundColour(m_pal.surfaceBg);
        auto* s    = new wxBoxSizer(wxVERTICAL);
        auto* card = new MacCardPanel(m_tabPanes[2], 10);
        card->SetCardColours(m_pal.cardBg, m_pal.hairline);
        auto* cs   = new wxBoxSizer(wxVERTICAL);
        auto* grid = new wxFlexGridSizer(2, 10, 12);
        grid->AddGrowableCol(1, 1);

        auto addRow = [&](const char* lbl, wxWindow* ctrl) {
            auto* l = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(lbl));
            l->SetForegroundColour(m_pal.textSecondary);
            grid->Add(l, 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(ctrl, 1, wxEXPAND);
        };

        m_bpPrefix = new wxTextCtrl(card, wxID_ANY, "DDR4_DQ");
        m_bpStart  = new wxSpinCtrl(card, wxID_ANY, "0", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 512, 0);
        m_bpEnd    = new wxSpinCtrl(card, wxID_ANY, "7", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 512, 7);
        m_bpBalls  = new wxTextCtrl(card, wxID_ANY, "F1,F2,F3,F4,G1,G2,G3,G4");
        m_bpElecSeg = new MacSegmentedControl(
            card, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("双向"), wxString::FromUTF8("bidirectional")},
                {MacIconId::None, wxString::FromUTF8("输入"), wxString::FromUTF8("input")},
                {MacIconId::None, wxString::FromUTF8("输出"), wxString::FromUTF8("output")},
                {MacIconId::None, wxString::FromUTF8("电源入"), wxString::FromUTF8("power_in")},
                {MacIconId::None, wxString::FromUTF8("电源出"), wxString::FromUTF8("power_out")},
                {MacIconId::None, wxString::FromUTF8("无源"), wxString::FromUTF8("passive")},
            });
        m_bpElecSeg->ApplyTheme(m_dark);
        m_bpElecSeg->SetSegmentMetricsDip(52, 26);
        m_bpElecSeg->SetSelectedIndex(0);

        m_bpSideSeg = new MacSegmentedControl(
            card, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("右侧 (R)"), wxString::FromUTF8("放置于符号右侧")},
                {MacIconId::None, wxString::FromUTF8("左侧 (L)"), wxString::FromUTF8("放置于符号左侧")},
                {MacIconId::None, wxString::FromUTF8("顶侧 (T)"), wxString::FromUTF8("放置于符号顶侧")},
                {MacIconId::None, wxString::FromUTF8("底侧 (B)"), wxString::FromUTF8("放置于符号底侧")},
            });
        m_bpSideSeg->ApplyTheme(m_dark);
        m_bpSideSeg->SetSegmentMetricsDip(68, 26);
        m_bpSideSeg->SetSelectedIndex(0);

        m_bpUnit = new wxSpinCtrl(card, wxID_ANY, "1", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 1, 26, 1);
        m_bpDiff = new wxCheckBox(card, wxID_ANY, wxString::FromUTF8("按差分对自动成对生成（每序号生成 _P 与 _N 两脚）"));
        m_bpDiff->SetForegroundColour(m_pal.textPrimary);

        StyleInputCtrl(m_bpPrefix, m_pal);
        StyleInputCtrl(m_bpBalls, m_pal);

        addRow("信号名称前缀", m_bpPrefix);
        addRow("起始序号", m_bpStart);
        addRow("结束序号", m_bpEnd);
        addRow("BGA 球号序列（可留空自动递增）", m_bpBalls);
        addRow("电气类型", m_bpElecSeg);
        addRow("放置位置边", m_bpSideSeg);
        addRow("归属分区 Unit (1=Unit A)", m_bpUnit);

        cs->Add(grid, 0, wxEXPAND | wxALL, 14);
        cs->Add(m_bpDiff, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12);

        auto* btnAdd = new MacToolbarButton(card, wxID_ANY, wxString::FromUTF8("一次批量追加整排 100mil 等距引脚"), MacIconId::None, MacButtonVariant::PrimaryAccent);
        btnAdd->ApplyTheme(m_dark);
        btnAdd->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            library::BatchPinPlaceSpec sp;
            sp.name_prefix     = ToU8(m_bpPrefix->GetValue());
            sp.range_start     = m_bpStart->GetValue();
            sp.range_end       = m_bpEnd->GetValue();
            static const char* const kBpElecs[6] = {"bidirectional", "input", "output", "power_in", "power_out", "passive"};
            const int                eIdx        = std::clamp(m_bpElecSeg->GetSelectedIndex(), 0, 5);
            sp.electrical_type                   = kBpElecs[eIdx];
            const int sIdx                       = m_bpSideSeg->GetSelectedIndex();
            sp.side                              = (sIdx == 0) ? "R" : (sIdx == 1 ? "L" : (sIdx == 2 ? "T" : "B"));
            sp.unit            = m_bpUnit->GetValue();
            sp.diff_pair_mode  = m_bpDiff->GetValue();
            sp.start_number    = static_cast<int>(m_pins.size()) + 1;

            // Parse explicit BGA ball tokens separated by comma/space/newline
            const std::string rawB = ToU8(m_bpBalls->GetValue());
            std::string       tok;
            for (char c : rawB)
            {
                if (c == ',' || c == ';' || c == ' ' || c == '\t' || c == '\n' || c == '\r')
                {
                    if (!tok.empty()) { sp.explicit_numbers.push_back(tok); tok.clear(); }
                }
                else
                {
                    tok.push_back(c);
                }
            }
            if (!tok.empty()) sp.explicit_numbers.push_back(tok);

            const auto gen = library::GenerateBatchSymbolPins(sp);
            for (const auto& gp : gen)
            {
                m_pins.push_back(gp);
            }
            m_relayoutChk->SetValue(true);
            m_statusBadge->SetBadge(wxString::Format(wxString::FromUTF8("已批量追加 %zu 脚（当前共 %zu 脚）"), gen.size(), m_pins.size()), MacBadgeTone::Success);
        });
        cs->Add(btnAdd, 0, wxLEFT | wxRIGHT | wxBOTTOM, 14);
        card->SetSizer(cs);
        s->Add(card, 0, wxEXPAND);
        m_tabPanes[2]->SetSizer(s);
        m_paneSizer->Add(m_tabPanes[2], 1, wxEXPAND);
    }

    void buildTabBatchModify()
    {
        m_tabPanes[3] = new wxPanel(m_paneHost);
        m_tabPanes[3]->SetBackgroundColour(m_pal.surfaceBg);
        auto* s    = new wxBoxSizer(wxVERTICAL);
        auto* card = new MacCardPanel(m_tabPanes[3], 10);
        card->SetCardColours(m_pal.cardBg, m_pal.hairline);
        auto* cs   = new wxBoxSizer(wxVERTICAL);
        auto* grid = new wxFlexGridSizer(2, 10, 12);
        grid->AddGrowableCol(1, 1);

        auto addRow = [&](const char* lbl, wxWindow* ctrl) {
            auto* l = new wxStaticText(card, wxID_ANY, wxString::FromUTF8(lbl));
            l->SetForegroundColour(m_pal.textSecondary);
            grid->Add(l, 0, wxALIGN_CENTER_VERTICAL);
            grid->Add(ctrl, 1, wxEXPAND);
        };

        m_bmFind    = new wxTextCtrl(card, wxID_ANY, "IO_");
        m_bmReplace = new wxTextCtrl(card, wxID_ANY, "GPIO1_");
        StyleInputCtrl(m_bmFind, m_pal);
        StyleInputCtrl(m_bmReplace, m_pal);

        m_bmElecSeg = new MacSegmentedControl(
            card, wxID_ANY,
            {
                {MacIconId::None, wxString::FromUTF8("不变"), wxString::FromUTF8("保持引脚原电气类型")},
                {MacIconId::None, wxString::FromUTF8("双向"), wxString::FromUTF8("bidirectional")},
                {MacIconId::None, wxString::FromUTF8("输入"), wxString::FromUTF8("input")},
                {MacIconId::None, wxString::FromUTF8("输出"), wxString::FromUTF8("output")},
                {MacIconId::None, wxString::FromUTF8("电源入"), wxString::FromUTF8("power_in")},
                {MacIconId::None, wxString::FromUTF8("无源"), wxString::FromUTF8("passive")},
            });
        m_bmElecSeg->ApplyTheme(m_dark);
        m_bmElecSeg->SetSegmentMetricsDip(52, 26);
        m_bmElecSeg->SetSelectedIndex(0);

        addRow("查找名称片段", m_bmFind);
        addRow("替换为", m_bmReplace);
        addRow("批量修改匹配引脚类型", m_bmElecSeg);
        cs->Add(grid, 0, wxEXPAND | wxALL, 14);

        auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
        auto* btnMod = new MacToolbarButton(card, wxID_ANY, wxString::FromUTF8("执行批量替换"), MacIconId::None, MacButtonVariant::PrimaryAccent);
        btnMod->ApplyTheme(m_dark);
        auto* btnMerge1 = new MacToolbarButton(card, wxID_ANY, wxString::FromUTF8("一键合并全部为紧凑单区 (Unit A)"), MacIconId::None, MacButtonVariant::Capsule);
        btnMerge1->ApplyTheme(m_dark);
        auto* btnSplit2 = new MacToolbarButton(card, wxID_ANY, wxString::FromUTF8("一键拆为 2 区（信号 + 电源）"), MacIconId::None, MacButtonVariant::Capsule);
        btnSplit2->ApplyTheme(m_dark);

        btnMod->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            const std::string f = ToU8(m_bmFind->GetValue());
            const std::string r = ToU8(m_bmReplace->GetValue());
            static const char* const kBmElecs[6] = {"", "bidirectional", "input", "output", "power_in", "passive"};
            const int                eSel        = std::clamp(m_bmElecSeg->GetSelectedIndex(), 0, 5);
            const std::string        eStr        = kBmElecs[eSel];
            int               cnt  = 0;
            for (auto& p : m_pins)
            {
                bool hit = f.empty() || (p.name.find(f) != std::string::npos);
                if (!hit) continue;
                if (!f.empty())
                {
                    std::size_t pos = 0;
                    while ((pos = p.name.find(f, pos)) != std::string::npos)
                    {
                        p.name.replace(pos, f.size(), r);
                        pos += r.size();
                    }
                }
                if (!eStr.empty()) p.electrical_type = eStr;
                ++cnt;
            }
            m_statusBadge->SetBadge(wxString::Format(wxString::FromUTF8("已批量修改 %d 个引脚"), cnt), MacBadgeTone::Success);
        });
        btnMerge1->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            for (auto& p : m_pins) p.unit = 1;
            m_relayoutChk->SetValue(true);
            m_statusBadge->SetBadge(wxString::FromUTF8("已合并全部引脚至紧凑单区 Unit A"), MacBadgeTone::Success);
        });
        btnSplit2->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            for (auto& p : m_pins)
            {
                const bool isPwr = (p.electrical_type == "power_in" || p.electrical_type == "power_out");
                p.unit           = isPwr ? 2 : 1;
            }
            m_relayoutChk->SetValue(true);
            m_statusBadge->SetBadge(wxString::FromUTF8("已按 2 区拆分：Unit A 信号 + Unit B 电源与地"), MacBadgeTone::Success);
        });

        btnRow->Add(btnMod, 0, wxRIGHT, 8);
        btnRow->Add(btnMerge1, 0, wxRIGHT, 8);
        btnRow->Add(btnSplit2, 0);
        cs->Add(btnRow, 0, wxLEFT | wxRIGHT | wxBOTTOM, 14);
        card->SetSizer(cs);
        s->Add(card, 0, wxEXPAND);
        m_tabPanes[3]->SetSizer(s);
        m_paneSizer->Add(m_tabPanes[3], 1, wxEXPAND);
    }

    void switchTab(int aIdx)
    {
        for (int i = 0; i < 4; ++i)
        {
            if (m_tabPanes[i]) m_tabPanes[i]->Show(i == aIdx);
        }
        m_paneHost->Layout();
    }

    MacThemePalette                        m_pal;
    bool                                   m_dark = true;
    std::vector<library::SymbolPinRecord>  m_pins;
    std::vector<library::PinDieLengthEntry> m_dieEntries;
    library::PinDieImportResult            m_lastDieMatch;
    library::SymbolExcelDiffResult         m_lastDiff;

    MacStatusBadge*      m_statusBadge   = nullptr;
    MacSegmentedControl* m_tabSeg        = nullptr;
    wxPanel*             m_paneHost      = nullptr;
    wxBoxSizer*          m_paneSizer     = nullptr;
    wxPanel*             m_tabPanes[4]   = {nullptr, nullptr, nullptr, nullptr};
    wxCheckBox*          m_relayoutChk   = nullptr;

    wxTextCtrl* m_psPerMmCtrl   = nullptr;
    wxTextCtrl* m_dieTextCtrl   = nullptr;
    wxListCtrl* m_dieList       = nullptr;
    wxTextCtrl* m_excelTextCtrl = nullptr;
    wxListCtrl* m_diffList      = nullptr;
    wxCheckBox* m_addMissingChk = nullptr;

    wxTextCtrl* m_bpPrefix  = nullptr;
    wxSpinCtrl* m_bpStart   = nullptr;
    wxSpinCtrl* m_bpEnd     = nullptr;
    wxTextCtrl* m_bpBalls   = nullptr;
    MacSegmentedControl* m_bpElecSeg = nullptr;
    MacSegmentedControl* m_bpSideSeg = nullptr;
    wxSpinCtrl*          m_bpUnit    = nullptr;
    wxCheckBox*          m_bpDiff    = nullptr;
    wxTextCtrl*          m_bmFind    = nullptr;
    wxTextCtrl*          m_bmReplace = nullptr;
    MacSegmentedControl* m_bmElecSeg = nullptr;
};

}  // namespace

bool ShowLixteenFpArrayDialog(wxWindow*          aParent,
                              const std::string& aInputJsonUtf8,
                              std::string&       aOutResultJsonUtf8)
{
    nlohmann::json in = nlohmann::json::parse(aInputJsonUtf8, nullptr, false);
    if (!in.is_object()) in = nlohmann::json::object();
    LixteenFpArrayDialog dlg(aParent, in);
    if (dlg.ShowModal() != wxID_OK) return false;
    aOutResultJsonUtf8 = dlg.BuildResultJson();
    return true;
}

bool ShowLixteenFpPadstackDialog(wxWindow*          aParent,
                                 const std::string& aInputJsonUtf8,
                                 std::string&       aOutResultJsonUtf8)
{
    nlohmann::json in = nlohmann::json::parse(aInputJsonUtf8, nullptr, false);
    if (!in.is_object()) in = nlohmann::json::object();
    LixteenFpPadstackDialog dlg(aParent, in);
    if (dlg.ShowModal() != wxID_OK) return false;
    aOutResultJsonUtf8 = dlg.BuildResultJson();
    return true;
}

bool ShowLixteenSymBatchExcelDialog(wxWindow*          aParent,
                                    const std::string& aInputJsonUtf8,
                                    std::string&       aOutResultJsonUtf8)
{
    nlohmann::json in = nlohmann::json::parse(aInputJsonUtf8, nullptr, false);
    if (!in.is_object()) in = nlohmann::json::object();
    LixteenSymBatchExcelDialog dlg(aParent, in);
    if (dlg.ShowModal() != wxID_OK) return false;
    aOutResultJsonUtf8 = dlg.BuildResultJson();
    return true;
}

}  // namespace lixteen::wb
