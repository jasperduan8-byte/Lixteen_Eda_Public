#include "kicad_wb/lixteen_datasheet_ai_dialog.h"
#include "kicad_wb/lixteen_safe_open.h"
#include "kicad_wb/lixteen_workbench_host.h"
#include "kicad_wb/lixteen_wx_util.h"
#include "lixteen/library/naming_standard.h"
#include "lixteen/util/fs.h"
#include "lixteen/util/str.h"

#include <wx/app.h>
#include <wx/clipbrd.h>
#include <wx/dataobj.h>
#include <wx/dcbuffer.h>
#include <wx/filedlg.h>
#include <wx/graphics.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace lixteen::wb
{

namespace
{

inline std::string Utf8(const wxString& s) { return lixteen::wb::SafeUtf8(s); }
using lixteen::wb::Wx;

std::string FmtDim(double v)
{
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    return buf;
}

wxColour PinTypeColor(const std::string& type, bool dark)
{
    if (type == "power_in" || type == "power_out") return dark ? wxColour(244, 108, 102) : wxColour(200, 44, 40);
    if (type == "input") return dark ? wxColour(86, 174, 255) : wxColour(24, 102, 200);
    if (type == "output") return dark ? wxColour(74, 214, 146) : wxColour(22, 142, 84);
    if (type == "no_connect") return dark ? wxColour(130, 138, 152) : wxColour(140, 148, 160);
    return dark ? wxColour(242, 190, 78) : wxColour(178, 118, 12);
}

}  // namespace

// ============================================================================
// Multi-Unit Functional-Topology Schematic Symbol Preview Canvas
// ============================================================================
class DatasheetSymbolPreviewCanvas : public wxPanel
{
public:
    DatasheetSymbolPreviewCanvas(wxWindow* aParent, LIXTEEN_THEME_MODE aMode)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_mode(aMode)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(340, 290)));
        Bind(wxEVT_PAINT, &DatasheetSymbolPreviewCanvas::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetSymbol(const agent::SynthSymbolSpec& aSpec, int aUnitIndex)
    {
        m_spec       = aSpec;
        m_activeUnit = std::max(1, aUnitIndex);
        Refresh(false);
    }

    void ApplyTheme(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        Refresh(false);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const auto pal = GetMacPalette(m_mode);
        const wxSize sz = GetClientSize();
        const wxColour bg = pal.dark ? wxColour(17, 20, 27) : wxColour(250, 251, 253);
        dc.SetBackground(wxBrush(bg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        if (m_spec.pins.empty())
        {
            wxFont f = GetFont();
            f.SetPointSize(9);
            gc->SetFont(f, pal.textSecondary);
            const wxString msg = Wx("导入规格书并点击「AI 自动识别」后在此实时预览原理图符号（含大芯片分区）");
            double tw = 0, th = 0, td = 0, te = 0;
            gc->GetTextExtent(msg, &tw, &th, &td, &te);
            gc->DrawText(msg, std::max(10.0, (sz.x - tw) * 0.5), (sz.y - th) * 0.5);
            return;
        }

        // Collect pins belonging to m_activeUnit
        std::vector<const agent::SynthPinSpec*> leftPins, rightPins, topPins, bottomPins;
        for (const auto& p : m_spec.pins)
        {
            const int u = std::max(1, p.unit);
            if (u != m_activeUnit) continue;
            if (p.side == "left") leftPins.push_back(&p);
            else if (p.side == "right") rightPins.push_back(&p);
            else if (p.side == "top") topPins.push_back(&p);
            else if (p.side == "bottom") bottomPins.push_back(&p);
            else rightPins.push_back(&p);
        }

        const int maxSideRows = std::max<int>(4, static_cast<int>(std::max(leftPins.size(), rightPins.size())));
        const int maxTbCols   = std::max<int>(2, static_cast<int>(std::max(topPins.size(), bottomPins.size())));

        const double W = sz.x;
        const double H = sz.y;
        const double marginX = FromDIP(56);
        const double marginY = FromDIP(46);
        const double pinLen  = FromDIP(20);
        const double bodyW   = std::clamp(W - 2.0 * (marginX + pinLen), static_cast<double>(FromDIP(110)),
                                          std::max<double>(FromDIP(160), maxTbCols * FromDIP(44)));
        const double bodyH   = std::clamp(H - 2.0 * (marginY + pinLen), static_cast<double>(FromDIP(96)),
                                          std::max<double>(FromDIP(130), maxSideRows * FromDIP(18)));
        const double bx = (W - bodyW) * 0.5;
        const double by = (H - bodyH) * 0.5;

        // Subtle schematic grid
        const wxColour gridC = pal.dark ? wxColour(28, 34, 44) : wxColour(234, 238, 244);
        gc->SetPen(wxPen(gridC, 1.0));
        const int step = FromDIP(16);
        for (int gx = step; gx < sz.x; gx += step) gc->StrokeLine(gx, 0, gx, sz.y);
        for (int gy = step; gy < sz.y; gy += step) gc->StrokeLine(0, gy, sz.x, gy);

        // Symbol body (crisp Lixteen style)
        const wxColour bodyFill = pal.dark ? wxColour(28, 24, 24) : wxColour(255, 250, 240);
        const wxColour bodyLine = pal.dark ? wxColour(232, 92, 86) : wxColour(168, 32, 32);
        gc->SetBrush(wxBrush(bodyFill));
        gc->SetPen(wxPen(bodyLine, 1.8));
        gc->DrawRectangle(bx, by, bodyW, bodyH);

        // Title / Unit banner
        wxFont titleF = GetFont();
        titleF.SetPointSize(9);
        titleF.SetWeight(wxFONTWEIGHT_BOLD);
        gc->SetFont(titleF, pal.accentBlue);
        std::string head = m_spec.name;
        if (m_activeUnit >= 1 && static_cast<size_t>(m_activeUnit - 1) < m_spec.unit_names.size())
        {
            head += "  [" + std::string(1, static_cast<char>('A' + m_activeUnit - 1)) + ": " +
                    m_spec.unit_names[static_cast<size_t>(m_activeUnit - 1)] + "]";
        }
        gc->DrawText(Wx(head), FromDIP(12), FromDIP(8));

        wxFont pinF = GetFont();
        pinF.SetPointSize(7);
        wxFont numF = pinF;

        // Draw Left pins
        for (size_t i = 0; i < leftPins.size(); ++i)
        {
            const double py = by + bodyH * (static_cast<double>(i) + 0.5) / static_cast<double>(leftPins.size());
            const wxColour pc = PinTypeColor(leftPins[i]->electrical_type, pal.dark);
            gc->SetPen(wxPen(pc, 1.5));
            gc->StrokeLine(bx - pinLen, py, bx, py);
            gc->SetBrush(wxBrush(pc));
            gc->DrawEllipse(bx - pinLen - 2.5, py - 2.5, 5.0, 5.0);
            gc->SetFont(pinF, pal.textPrimary);
            gc->DrawText(Wx(leftPins[i]->name), bx + FromDIP(4), py - FromDIP(6));
            gc->SetFont(numF, pal.textSecondary);
            gc->DrawText(Wx(leftPins[i]->number), bx - pinLen + FromDIP(2), py - FromDIP(11));
        }

        // Draw Right pins
        for (size_t i = 0; i < rightPins.size(); ++i)
        {
            const double py = by + bodyH * (static_cast<double>(i) + 0.5) / static_cast<double>(rightPins.size());
            const wxColour pc = PinTypeColor(rightPins[i]->electrical_type, pal.dark);
            gc->SetPen(wxPen(pc, 1.5));
            gc->StrokeLine(bx + bodyW, py, bx + bodyW + pinLen, py);
            gc->SetBrush(wxBrush(pc));
            gc->DrawEllipse(bx + bodyW + pinLen - 2.5, py - 2.5, 5.0, 5.0);
            gc->SetFont(pinF, pal.textPrimary);
            double tw = 0, th = 0, td = 0, te = 0;
            const wxString nm = Wx(rightPins[i]->name);
            gc->GetTextExtent(nm, &tw, &th, &td, &te);
            gc->DrawText(nm, bx + bodyW - tw - FromDIP(4), py - th * 0.5);
            gc->SetFont(numF, pal.textSecondary);
            gc->DrawText(Wx(rightPins[i]->number), bx + bodyW + FromDIP(4), py - FromDIP(11));
        }

        // Draw Top pins
        for (size_t i = 0; i < topPins.size(); ++i)
        {
            const double px = bx + bodyW * (static_cast<double>(i) + 0.5) / static_cast<double>(topPins.size());
            const wxColour pc = PinTypeColor(topPins[i]->electrical_type, pal.dark);
            gc->SetPen(wxPen(pc, 1.5));
            gc->StrokeLine(px, by - pinLen, px, by);
            gc->SetBrush(wxBrush(pc));
            gc->DrawEllipse(px - 2.5, by - pinLen - 2.5, 5.0, 5.0);
            gc->SetFont(pinF, pal.textPrimary);
            gc->DrawText(Wx(topPins[i]->name), px - FromDIP(10), by + FromDIP(3));
        }

        // Draw Bottom pins
        for (size_t i = 0; i < bottomPins.size(); ++i)
        {
            const double px = bx + bodyW * (static_cast<double>(i) + 0.5) / static_cast<double>(bottomPins.size());
            const wxColour pc = PinTypeColor(bottomPins[i]->electrical_type, pal.dark);
            gc->SetPen(wxPen(pc, 1.5));
            gc->StrokeLine(px, by + bodyH, px, by + bodyH + pinLen);
            gc->SetBrush(wxBrush(pc));
            gc->DrawEllipse(px - 2.5, by + bodyH + pinLen - 2.5, 5.0, 5.0);
            gc->SetFont(pinF, pal.textPrimary);
            gc->DrawText(Wx(bottomPins[i]->name), px - FromDIP(10), by + bodyH - FromDIP(14));
        }
    }

    LIXTEEN_THEME_MODE     m_mode = LIXTEEN_THEME_MODE::DARK;
    agent::SynthSymbolSpec m_spec;
    int                    m_activeUnit = 1;
};

// ============================================================================
// 2D Engineering IPC-7351 Footprint Preview Canvas (N & _HD comparison)
// ============================================================================
class DatasheetFpPreviewCanvas : public wxPanel
{
public:
    DatasheetFpPreviewCanvas(wxWindow* aParent, LIXTEEN_THEME_MODE aMode)
        : wxPanel(aParent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER | wxFULL_REPAINT_ON_RESIZE)
        , m_mode(aMode)
    {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(340, 290)));
        Bind(wxEVT_PAINT, &DatasheetFpPreviewCanvas::onPaint, this);
        Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});
    }

    void SetFootprint(const library::IpcFootprintResult& aRes, const std::string& aLabel)
    {
        m_res   = aRes;
        m_label = aLabel;
        Refresh(false);
    }

    void ApplyTheme(LIXTEEN_THEME_MODE aMode)
    {
        m_mode = aMode;
        Refresh(false);
    }

private:
    void onPaint(wxPaintEvent&)
    {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        const wxColour bg(17, 22, 32);
        dc.SetBackground(wxBrush(bg));
        dc.Clear();

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (!gc) return;
        gc->SetAntialiasMode(wxANTIALIAS_DEFAULT);

        if (!m_res.ok || m_res.pads.empty())
        {
            wxFont f = GetFont();
            f.SetPointSize(9);
            gc->SetFont(f, wxColour(148, 163, 184));
            gc->DrawText(Wx("暂无可预览的 IPC-7351 封装焊盘"), FromDIP(20), sz.y / 2 - FromDIP(8));
            return;
        }
        if (sz.x < FromDIP(80) || sz.y < FromDIP(80)) return;

        double minX = -m_res.crtyd_w_mm * 0.5, maxX = m_res.crtyd_w_mm * 0.5;
        double minY = -m_res.crtyd_h_mm * 0.5, maxY = m_res.crtyd_h_mm * 0.5;
        for (const auto& p : m_res.pads)
        {
            if (!std::isfinite(p.x_mm) || !std::isfinite(p.y_mm) ||
                !std::isfinite(p.w_mm) || !std::isfinite(p.h_mm))
                continue;
            minX = std::min(minX, p.x_mm - p.w_mm * 0.5);
            maxX = std::max(maxX, p.x_mm + p.w_mm * 0.5);
            minY = std::min(minY, p.y_mm - p.h_mm * 0.5);
            maxY = std::max(maxY, p.y_mm + p.h_mm * 0.5);
        }
        if (!std::isfinite(minX) || !std::isfinite(maxX) ||
            !std::isfinite(minY) || !std::isfinite(maxY))
            return;
        const double spanX = std::max(1.0, maxX - minX);
        const double spanY = std::max(1.0, maxY - minY);
        const double padPx = FromDIP(34);
        const double rawScale = std::min((sz.x - 2.0 * padPx) / spanX, (sz.y - 2.0 * padPx) / spanY);
        const double scale = std::isfinite(rawScale) ? std::max(0.05, rawScale) : 1.0;
        const double cx = sz.x * 0.5 - (minX + maxX) * 0.5 * scale;
        const double cy = sz.y * 0.5 - (minY + maxY) * 0.5 * scale;

        // Courtyard outline
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->SetPen(wxPen(wxColour(180, 120, 240), 1.0, wxPENSTYLE_DOT));
        gc->DrawRectangle(cx - m_res.crtyd_w_mm * 0.5 * scale, cy - m_res.crtyd_h_mm * 0.5 * scale,
                          m_res.crtyd_w_mm * scale, m_res.crtyd_h_mm * scale);

        // Body & fine 0.10mm silkscreen outline
        gc->SetBrush(wxBrush(wxColour(30, 38, 52)));
        gc->SetPen(wxPen(wxColour(236, 242, 248), 1.1));
        gc->DrawRectangle(cx - m_res.body_w_mm * 0.5 * scale, cy - m_res.body_h_mm * 0.5 * scale,
                          m_res.body_w_mm * scale, m_res.body_h_mm * scale);

        // Pads
        for (const auto& p : m_res.pads)
        {
            if (p.paste_only_aperture) continue;
            const double px = cx + (p.x_mm - p.w_mm * 0.5) * scale;
            const double py = cy + (p.y_mm - p.h_mm * 0.5) * scale;
            const double pw = std::max(2.0, p.w_mm * scale);
            const double ph = std::max(2.0, p.h_mm * scale);
            const bool isTht = (p.pad_type == "thru_hole");
            gc->SetBrush(wxBrush(isTht ? wxColour(235, 185, 62) : wxColour(216, 78, 72)));
            gc->SetPen(wxPen(wxColour(255, 224, 180), 0.8));
            if (p.shape == "circle")
            {
                gc->DrawEllipse(px, py, pw, ph);
            }
            else
            {
                const double r = std::min(pw, ph) * 0.22;
                gc->DrawRoundedRectangle(px, py, pw, ph, r);
            }
            if (isTht && p.drill_mm > 0.05)
            {
                const double dr = p.drill_mm * scale;
                gc->SetBrush(wxBrush(bg));
                gc->SetPen(*wxTRANSPARENT_PEN);
                gc->DrawEllipse(cx + p.x_mm * scale - dr * 0.5, cy + p.y_mm * scale - dr * 0.5, dr, dr);
            }
        }

        // Legend header
        wxFont lf = GetFont();
        lf.SetPointSize(8);
        lf.SetWeight(wxFONTWEIGHT_BOLD);
        gc->SetFont(lf, wxColour(226, 232, 240));
        char info[256]{};
        std::snprintf(info, sizeof(info), "%s  |  焊盘 %d  |  本体 %.2fx%.2fx%.2fmm  |  细丝印 0.10mm",
                      m_label.c_str(), m_res.signal_pad_count,
                      m_res.body_w_mm, m_res.body_h_mm, m_res.body_z_mm);
        gc->DrawText(Wx(info), FromDIP(10), FromDIP(8));
    }

    LIXTEEN_THEME_MODE          m_mode = LIXTEEN_THEME_MODE::DARK;
    library::IpcFootprintResult m_res;
    std::string                 m_label;
};

LIXTEEN_DATASHEET_AI_DIALOG::LIXTEEN_DATASHEET_AI_DIALOG(wxWindow*               aParent,
                                                         LIXTEEN_WORKBENCH_HOST* aHost,
                                                         const std::string&      aInitialSource)
    : wxDialog(aParent, wxID_ANY,
               Wx("AI 规格书识别建库与 3D 封装自动生成"),
               wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER | wxCLIP_CHILDREN)
    , m_host(aHost)
    , m_themeMode(aHost ? aHost->GetWorkbenchThemeMode() : LIXTEEN_THEME_MODE::DARK)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    // Header
    {
        m_titleLbl = new wxStaticText(this, wxID_ANY, Wx("AI 规格书一键建库（符号 + 封装 + 3D 模型）"));
        wxFont tf = m_titleLbl->GetFont();
        tf.SetPointSize(tf.GetPointSize() + 3);
        tf.SetWeight(wxFONTWEIGHT_BOLD);
        m_titleLbl->SetFont(tf);
        root->Add(m_titleLbl, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

        m_subtitleLbl = new wxStaticText(
            this, wxID_ANY,
            Wx("导入本地 PDF / 在线规格书链接，AI 识别分类参数、按电路拓扑排布引脚与大芯片分区；IPC-7351 数学引擎精准生成标准/高密封装与 STEP/VRML 3D 模型"));
        wxFont sf = m_subtitleLbl->GetFont();
        sf.SetPointSize(std::max(8, sf.GetPointSize() - 1));
        m_subtitleLbl->SetFont(sf);
        root->Add(m_subtitleLbl, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, FromDIP(10));
    }

    // Step 1: Source Input Card
    {
        m_srcCard = new MacCardPanel(this, 8);
        auto* scCol = new wxBoxSizer(wxVERTICAL);

        auto* r1 = new wxBoxSizer(wxHORIZONTAL);
        m_srcCtrl = new wxTextCtrl(m_srcCard, wxID_ANY, Wx(aInitialSource));
        m_srcCtrl->SetHint(Wx("选择本地规格书 PDF / TXT 文件，或粘贴在线官方规格书 URL..."));
        r1->Add(m_srcCtrl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_browseBtn = new MacToolbarButton(m_srcCard, wxID_ANY, Wx("浏览 PDF..."),
                                           MacIconId::OpenFolder, MacButtonVariant::Capsule);
        m_browseBtn->SetMinHeightDip(26);
        m_browseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onBrowsePdf(); });
        r1->Add(m_browseBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_aiExtractBtn = new MacToolbarButton(m_srcCard, wxID_ANY, Wx("AI 识别规格书"),
                                              MacIconId::AiSparkles, MacButtonVariant::PrimaryAccent);
        m_aiExtractBtn->SetMinHeightDip(26);
        m_aiExtractBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onRunAiExtraction(); });
        r1->Add(m_aiExtractBtn, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));

        m_pasteJsonBtn = new MacToolbarButton(m_srcCard, wxID_ANY, Wx("粘贴 JSON 建库"),
                                              MacIconId::DocumentSheet, MacButtonVariant::Capsule);
        m_pasteJsonBtn->SetMinHeightDip(26);
        m_pasteJsonBtn->SetToolTip(Wx("从剪贴板粘贴规格书提取 JSON，离线即时生成原理图符号 + IPC-7351 封装 + 3D 模型"));
        m_pasteJsonBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onPasteJsonOffline(); });
        r1->Add(m_pasteJsonBtn, 0, wxALIGN_CENTER_VERTICAL);
        scCol->Add(r1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

        auto* r2 = new wxBoxSizer(wxHORIZONTAL);
        r2->Add(new wxStaticText(m_srcCard, wxID_ANY, Wx("工程提示(可选):")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(6));
        m_hintCtrl = new wxTextCtrl(m_srcCard, wxID_ANY);
        m_hintCtrl->SetHint(Wx("例如：采用 QFN-32 5x5mm 封装；大芯片按电源/高速接口/GPIO 分 3 个区"));
        r2->Add(m_hintCtrl, 1, wxALIGN_CENTER_VERTICAL);
        scCol->Add(r2, 0, wxEXPAND | wxALL, FromDIP(8));

        m_srcCard->SetSizer(scCol);
        root->Add(m_srcCard, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));
    }

    // Step 2: Split Body (Left Form + Right Live Dual Preview)
    {
        auto* split = new wxBoxSizer(wxHORIZONTAL);

        // Left: Editable Spec & Mechanical Dimensions
        m_formCard = new MacCardPanel(this, 10);
        m_formCard->SetMinSize(FromDIP(wxSize(365, -1)));
        auto* fmSz = new wxBoxSizer(wxVERTICAL);

        auto* g1 = new wxFlexGridSizer(2, FromDIP(6), FromDIP(8));
        g1->AddGrowableCol(1, 1);
        auto addField = [&](const char* lbl, wxTextCtrl*& ctrl, const char* hint = "") {
            g1->Add(new wxStaticText(m_formCard, wxID_ANY, Wx(lbl)), 0, wxALIGN_CENTER_VERTICAL);
            ctrl = new wxTextCtrl(m_formCard, wxID_ANY);
            if (hint[0] != '\0') ctrl->SetHint(Wx(hint));
            g1->Add(ctrl, 1, wxEXPAND);
        };
        addField("型号 MPN", m_mpnCtrl, "例如 TPS54302DDCR / STM32G031K8U6");
        addField("品牌厂商", m_mfrCtrl);
        addField("标准分类", m_catCtrl, "power_ic / mcu_mpu / inductor / capacitor...");
        addField("标准符号名", m_symNameCtrl);
        addField("标准封装名", m_fpNameCtrl);
        addField("关键规格", m_specsCtrl);
        addField("采购链接", m_purchaseCtrl, "可选：立创 / 淘宝 / 官网采购链接");
        fmSz->Add(g1, 0, wxEXPAND | wxALL, FromDIP(10));

        // Mechanical outline quick-tweak grid (recalculates IPC-7351 + 3D deterministically!)
        auto* mechLbl = new wxStaticText(m_formCard, wxID_ANY, Wx("机械尺寸微调 (mm) · 修改后实时重算 IPC 焊盘与 3D"));
        wxFont mf = mechLbl->GetFont();
        mf.SetPointSize(8);
        mf.SetWeight(wxFONTWEIGHT_BOLD);
        mechLbl->SetFont(mf);
        fmSz->Add(mechLbl, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        auto* g2 = new wxFlexGridSizer(4, FromDIP(5), FromDIP(6));
        g2->AddGrowableCol(1, 1);
        g2->AddGrowableCol(3, 1);
        auto addDim = [&](const char* lbl, wxTextCtrl*& ctrl) {
            g2->Add(new wxStaticText(m_formCard, wxID_ANY, Wx(lbl)), 0, wxALIGN_CENTER_VERTICAL);
            ctrl = new wxTextCtrl(m_formCard, wxID_ANY);
            ctrl->SetMinSize(FromDIP(wxSize(64, -1)));
            g2->Add(ctrl, 1, wxEXPAND);
        };
        addDim("引脚数", m_pinsCtrl);
        addDim("间距", m_pitchCtrl);
        addDim("体宽 W", m_bodyWCtrl);
        addDim("体长 H", m_bodyHCtrl);
        addDim("体高 Z", m_bodyZCtrl);
        addDim("EP WxH", m_epCtrl);
        fmSz->Add(g2, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));

        m_recalcBtn = new MacToolbarButton(m_formCard, wxID_ANY, Wx("按机械尺寸重算封装与 3D"),
                                           MacIconId::Refresh, MacButtonVariant::TintedAccent);
        m_recalcBtn->SetMinHeightDip(26);
        m_recalcBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { rebuildDeterministicPreviewFromForm(); });
        fmSz->Add(m_recalcBtn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        auto* optRow = new wxBoxSizer(wxHORIZONTAL);
        m_hdToggleBtn = new MacToolbarButton(m_formCard, wxID_ANY, Wx("☑ 同步生成 _HD 高密"),
                                             MacIconId::None, MacButtonVariant::Capsule);
        m_hdToggleBtn->SetMinHeightDip(26);
        m_hdToggleBtn->SetActive(m_genHdCompanion);
        m_hdToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_genHdCompanion = !m_genHdCompanion;
            m_hdToggleBtn->SetActive(m_genHdCompanion);
            m_hdToggleBtn->SetLabel(Wx(m_genHdCompanion ? "☑ 同步生成 _HD 高密" : "☐ 不生成 _HD 高密"));
        });
        optRow->Add(m_hdToggleBtn, 1, wxRIGHT, FromDIP(4));

        m_3dToggleBtn = new MacToolbarButton(m_formCard, wxID_ANY, Wx("☑ 生成 3D STEP"),
                                             MacIconId::View3D, MacButtonVariant::Capsule);
        m_3dToggleBtn->SetMinHeightDip(26);
        m_3dToggleBtn->SetActive(m_gen3dModels);
        m_3dToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_gen3dModels = !m_gen3dModels;
            m_3dToggleBtn->SetActive(m_gen3dModels);
            m_3dToggleBtn->SetLabel(Wx(m_gen3dModels ? "☑ 生成 3D STEP" : "☐ 跳过 3D STEP"));
        });
        optRow->Add(m_3dToggleBtn, 1);
        fmSz->Add(optRow, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

        m_reuseToggleBtn = new MacToolbarButton(m_formCard, wxID_ANY, Wx("☑ 优先复用已有同尺寸标准封装"),
                                                MacIconId::SyncEco, MacButtonVariant::Capsule);
        m_reuseToggleBtn->SetMinHeightDip(26);
        m_reuseToggleBtn->SetActive(m_reuseExisting);
        m_reuseToggleBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_reuseExisting = !m_reuseExisting;
            m_reuseToggleBtn->SetActive(m_reuseExisting);
            m_reuseToggleBtn->SetLabel(Wx(m_reuseExisting ? "☑ 优先复用已有同尺寸标准封装" : "☐ 总是写入全新标准封装"));
        });
        fmSz->Add(m_reuseToggleBtn, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        m_formCard->SetSizer(fmSz);
        split->Add(m_formCard, 0, wxEXPAND | wxRIGHT, FromDIP(10));

        // Right: Live Preview Card
        m_previewCard = new MacCardPanel(this, 10);
        auto* pvSz = new wxBoxSizer(wxVERTICAL);

        auto* pvHead = new wxBoxSizer(wxHORIZONTAL);
        m_previewTabs = new MacSegmentedControl(
            m_previewCard, wxID_ANY,
            {
                {MacIconId::Schematic, Wx("符号拓扑预览"), {}},
                {MacIconId::PcbBoard, Wx("2D 封装预览"), {}},
                {MacIconId::RuleCheck, Wx("核对与 JSON"), {}},
            });
        m_previewTabs->SetSegmentMetricsDip(104, 26);
        m_previewTabs->SetOnChanged([this](int idx) {
            m_previewTab = idx;
            updatePreviewTabVisibility();
        });
        pvHead->Add(m_previewTabs, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));

        m_checkBadge = new MacStatusBadge(m_previewCard, Wx("等待规格书识别"), MacBadgeTone::Neutral, true);
        pvHead->Add(m_checkBadge, 0, wxALIGN_CENTER_VERTICAL);
        pvHead->AddStretchSpacer(1);

        m_fpDensityPreviewBtn = new MacToolbarButton(m_previewCard, wxID_ANY, Wx("预览: 标准 N"),
                                                     MacIconId::None, MacButtonVariant::Capsule);
        m_fpDensityPreviewBtn->SetMinHeightDip(24);
        m_fpDensityPreviewBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            m_previewHdMode = !m_previewHdMode;
            m_fpDensityPreviewBtn->SetLabel(Wx(m_previewHdMode ? "预览: 高密 _HD" : "预览: 标准 N"));
            m_fpDensityPreviewBtn->SetActive(m_previewHdMode);
            updatePreviewPanels();
        });
        m_fpDensityPreviewBtn->Hide();
        pvHead->Add(m_fpDensityPreviewBtn, 0, wxALIGN_CENTER_VERTICAL);
        pvSz->Add(pvHead, 0, wxEXPAND | wxALL, FromDIP(10));

        // Dynamic multi-unit switcher bar (Unit A / B / C / D)
        m_unitBarPanel = new wxPanel(m_previewCard, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxNO_BORDER);
        m_unitBarSizer = new wxBoxSizer(wxHORIZONTAL);
        m_unitBarPanel->SetSizer(m_unitBarSizer);
        m_unitBarPanel->Hide();
        pvSz->Add(m_unitBarPanel, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(6));

        m_symCanvas = new DatasheetSymbolPreviewCanvas(m_previewCard, m_themeMode);
        pvSz->Add(m_symCanvas, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        m_fpCanvas = new DatasheetFpPreviewCanvas(m_previewCard, m_themeMode);
        m_fpCanvas->Hide();
        pvSz->Add(m_fpCanvas, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        m_diagTextCtrl = new wxTextCtrl(m_previewCard, wxID_ANY, wxEmptyString,
                                        wxDefaultPosition, wxDefaultSize,
                                        wxTE_MULTILINE | wxTE_READONLY | wxBORDER_NONE);
        m_diagTextCtrl->Hide();
        pvSz->Add(m_diagTextCtrl, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

        m_previewCard->SetSizer(pvSz);
        split->Add(m_previewCard, 1, wxEXPAND);

        root->Add(split, 1, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(14));
    }

    // Footer
    {
        auto* foot = new wxBoxSizer(wxHORIZONTAL);
        m_statusLbl = new wxStaticText(this, wxID_ANY, Wx("就绪：选择规格书 PDF 或粘贴在线规格书链接后点击「AI 识别规格书」"));
        foot->Add(m_statusLbl, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));

        m_cancelBtn = new MacToolbarButton(this, wxID_CANCEL, Wx("取消"),
                                           MacIconId::None, MacButtonVariant::Capsule);
        m_cancelBtn->SetMinHeightDip(30);
        m_cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            if (m_uiAlive) m_uiAlive->RequestClose();
            EndModal(wxID_CANCEL);
        });
        foot->Add(m_cancelBtn, 0, wxRIGHT, FromDIP(8));

        m_commitBtn = new MacToolbarButton(this, wxID_OK, Wx("一键建库并生成 3D"),
                                           MacIconId::Save, MacButtonVariant::PrimaryAccent);
        m_commitBtn->SetMinHeightDip(30);
        m_commitBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onCommitBuild(); });
        foot->Add(m_commitBtn, 0);

        root->Add(foot, 0, wxEXPAND | wxALL, FromDIP(14));
    }

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& ev) {
        if (m_uiAlive) m_uiAlive->RequestClose();
        ev.Skip();
    });

    SetSizer(root);
    FitAndClampDialogToDisplay(this, wxSize(1020, 680), wxSize(860, 560));
    applyTheme();
}

LIXTEEN_DATASHEET_AI_DIALOG::~LIXTEEN_DATASHEET_AI_DIALOG()
{
    if (m_uiAlive) m_uiAlive->RequestClose();
    joinWorker();
}

void LIXTEEN_DATASHEET_AI_DIALOG::joinWorker()
{
    if (m_worker.joinable()) m_worker.join();
}

void LIXTEEN_DATASHEET_AI_DIALOG::applyTheme()
{
    const auto pal = GetMacPalette(m_themeMode);
    const bool dark = pal.dark;
    SetBackgroundColour(pal.chromeBg);
    ApplyMacWindowTitlebarTheme(this, dark);

    if (m_srcCard) m_srcCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_formCard) m_formCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_previewCard) m_previewCard->SetCardColours(pal.surfaceBg, pal.hairline);
    if (m_unitBarPanel) m_unitBarPanel->SetBackgroundColour(pal.surfaceBg);
    if (m_symCanvas) m_symCanvas->ApplyTheme(m_themeMode);
    if (m_fpCanvas) m_fpCanvas->ApplyTheme(m_themeMode);

    std::function<void(wxWindow*, const wxColour&)> walk = [&](wxWindow* w, const wxColour& bg) {
        if (!w) return;
        wxColour myBg = bg;
        if (dynamic_cast<MacCardPanel*>(w) || w == m_unitBarPanel) myBg = pal.surfaceBg;
        if (auto* b = dynamic_cast<MacToolbarButton*>(w)) { b->SetBackgroundColour(bg); b->ApplyTheme(dark); }
        else if (auto* seg = dynamic_cast<MacSegmentedControl*>(w)) { seg->SetBackgroundColour(bg); seg->ApplyTheme(dark); }
        else if (auto* bdg = dynamic_cast<MacStatusBadge*>(w)) { bdg->SetBackgroundColour(bg); bdg->ApplyTheme(dark); }
        else if (auto* st = dynamic_cast<wxStaticText*>(w)) {
            st->SetBackgroundColour(bg);
            st->SetForegroundColour((st == m_subtitleLbl || st == m_statusLbl) ? pal.textSecondary : pal.textPrimary);
        }
        else if (auto* tc = dynamic_cast<wxTextCtrl*>(w)) {
            tc->SetBackgroundColour(pal.surfaceBg);
            tc->SetForegroundColour(pal.textPrimary);
        }
        for (wxWindowList::compatibility_iterator n = w->GetChildren().GetFirst(); n; n = n->GetNext())
            walk(n->GetData(), myBg);
    };
    walk(this, pal.chromeBg);
    Refresh();
}

void LIXTEEN_DATASHEET_AI_DIALOG::setStatus(const wxString& aMsg, bool aWarn)
{
    if (!m_statusLbl) return;
    const auto pal = GetMacPalette(m_themeMode);
    m_statusLbl->SetForegroundColour(aWarn ? pal.statusAmber : pal.textSecondary);
    m_statusLbl->SetLabel(aMsg);
}

void LIXTEEN_DATASHEET_AI_DIALOG::setBusyUi(bool aBusy)
{
    m_busy.store(aBusy);
    if (m_browseBtn) m_browseBtn->Enable(!aBusy);
    if (m_aiExtractBtn) m_aiExtractBtn->Enable(!aBusy);
    if (m_pasteJsonBtn) m_pasteJsonBtn->Enable(!aBusy);
    if (m_recalcBtn) m_recalcBtn->Enable(!aBusy);
    if (m_commitBtn) m_commitBtn->Enable(!aBusy);
}

void LIXTEEN_DATASHEET_AI_DIALOG::onBrowsePdf()
{
    if (m_busy.load()) return;
    wxFileDialog dlg(
        this, Wx("选择器件规格书 PDF 或文本文件"), wxEmptyString, wxEmptyString,
        Wx("规格书文件 (*.pdf;*.txt;*.md;*.csv;*.html)|*.pdf;*.txt;*.md;*.csv;*.html|所有文件 (*.*)|*.*"),
        wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() == wxID_OK && m_srcCtrl)
    {
        m_sourcePdfPath = std::filesystem::path(dlg.GetPath().wc_str());
        m_srcCtrl->SetValue(dlg.GetPath());
    }
}

void LIXTEEN_DATASHEET_AI_DIALOG::onRunAiExtraction()
{
    if (!m_host || m_busy.load() || !m_uiAlive || !m_uiAlive->IsAlive()) return;
    const std::string src = lixteen::util::TrimAscii(Utf8(m_srcCtrl ? m_srcCtrl->GetValue() : wxString()));
    if (src.empty())
    {
        setStatus(Wx("请先选择本地规格书 PDF 文件或粘贴在线规格书链接"), true);
        return;
    }
    const std::string srcLow = lixteen::util::ToLowerAscii(src);
    const bool        isUrl  = (srcLow.rfind("http://", 0) == 0 || srcLow.rfind("https://", 0) == 0);
    if (isUrl)
    {
        if (!IsSafeExternalWebUrl(src))
        {
            setStatus(Wx("在线规格书 URL 格式不安全"), true);
            return;
        }
        m_sourcePdfPath.clear();
    }
    else
    {
        const std::filesystem::path p = lixteen::util::PathFromUtf8(src);
        if (lixteen::util::IsUncOrDevicePath(p))
        {
            setStatus(Wx("处于安全限制，不支持直接读取网络 UNC/设备路径"), true);
            return;
        }
        m_sourcePdfPath = p;
    }
    const std::string hint = Utf8(m_hintCtrl ? m_hintCtrl->GetValue() : wxString());

    joinWorker();
    m_uiAlive->cancel.store(false);
    setBusyUi(true);
    setStatus(Wx("正在解析规格书文本并调用 AI 提取引脚拓扑、参数与机械尺寸..."));

    const ai::AiEndpointConfig aiCfg = m_host->LoadAiEndpointConfig();
    const auto                 alive = m_uiAlive;

    m_worker = std::thread([this, alive, aiCfg, src, hint, isUrl]() {
        try
        {
            const auto loaded = library::LoadDatasheetSourceForAi(src, 24000, 0, {}, &alive->cancel);
            if (alive->IsCancelled()) return;
            if (!loaded.ok)
            {
                library::DatasheetAiExtractedSpec fail;
                fail.error = loaded.error;
                PostToUiIfAlive(alive, this, [fail = std::move(fail)](LIXTEEN_DATASHEET_AI_DIALOG* self) {
                    self->setBusyUi(false);
                    self->onExtractionFinished(fail, {});
                });
                return;
            }

            auto progressCb = [this, alive](std::string_view msg) {
                if (alive->IsCancelled()) return;
                std::string s(msg);
                PostToUiIfAlive(alive, this, [s = std::move(s)](LIXTEEN_DATASHEET_AI_DIALOG* self) {
                    self->setStatus(Wx(s));
                });
            };

            auto spec = library::RunAiDatasheetExtraction(
                aiCfg, loaded.focused_excerpt, hint, {}, {}, &alive->cancel, progressCb);
            if (spec.datasheet_url.empty() && isUrl)
            {
                spec.datasheet_url = src;
            }
            if (alive->IsCancelled()) return;

            PostToUiIfAlive(
                alive, this,
                [spec = std::move(spec), note = loaded.extraction_note](LIXTEEN_DATASHEET_AI_DIALOG* self) {
                    self->setBusyUi(false);
                    self->onExtractionFinished(spec, note);
                });
        }
        catch (const std::exception& ex)
        {
            if (alive->IsCancelled()) return;
            library::DatasheetAiExtractedSpec fail;
            fail.error = ex.what();
            PostToUiIfAlive(alive, this, [fail = std::move(fail)](LIXTEEN_DATASHEET_AI_DIALOG* self) {
                self->setBusyUi(false);
                self->onExtractionFinished(fail, {});
            });
        }
        catch (...)
        {
            if (alive->IsCancelled()) return;
            library::DatasheetAiExtractedSpec fail;
            fail.error = "规格书 AI 提取线程发生内部异常";
            PostToUiIfAlive(alive, this, [fail = std::move(fail)](LIXTEEN_DATASHEET_AI_DIALOG* self) {
                self->setBusyUi(false);
                self->onExtractionFinished(fail, {});
            });
        }
    });
}

void LIXTEEN_DATASHEET_AI_DIALOG::onPasteJsonOffline()
{
    if (m_busy.load()) return;
    std::string clip;
    if (wxTheClipboard->Open())
    {
        if (wxTheClipboard->IsSupported(wxDF_TEXT))
        {
            wxTextDataObject data;
            wxTheClipboard->GetData(data);
            clip = Utf8(data.GetText());
        }
        wxTheClipboard->Close();
    }
    if (clip.empty())
    {
        setStatus(Wx("剪贴板为空，请先复制符合格式的规格书 JSON"), true);
        return;
    }
    const auto spec = library::ParseDatasheetAiJson(clip);
    onExtractionFinished(spec, {});
}

void LIXTEEN_DATASHEET_AI_DIALOG::onExtractionFinished(const library::DatasheetAiExtractedSpec& aSpec,
                                                       const std::string&                       aNote)
{
    if (!aSpec.ok)
    {
        setStatus(Wx("识别失败：" + aSpec.error), true);
        return;
    }

    m_extracted = aSpec;
    const auto* dbPtr = m_host ? &m_host->GetPartsDatabase() : nullptr;
    library::DatasheetAiBuildOptions opts;
    opts.generate_hd_companion            = m_genHdCompanion;
    opts.reuse_existing_footprint_if_match = m_reuseExisting;
    m_build = library::BuildLibraryAssetsFromAiDatasheet(m_extracted, dbPtr, opts);
    if (!m_build.ok)
    {
        setStatus(Wx("确定性建库计算失败：" + m_build.error), true);
        return;
    }

    // Fill editable form fields
    if (m_mpnCtrl) m_mpnCtrl->ChangeValue(Wx(m_extracted.mpn));
    if (m_mfrCtrl) m_mfrCtrl->ChangeValue(Wx(m_extracted.manufacturer));
    if (m_catCtrl) m_catCtrl->ChangeValue(Wx(m_extracted.category));
    if (m_symNameCtrl) m_symNameCtrl->ChangeValue(Wx(m_build.canonical_symbol_name));
    if (m_fpNameCtrl) m_fpNameCtrl->ChangeValue(Wx(m_build.canonical_footprint_name));
    if (m_specsCtrl) m_specsCtrl->ChangeValue(Wx(m_extracted.specs_summary));
    if (m_pinsCtrl) m_pinsCtrl->ChangeValue(Wx(std::to_string(m_extracted.ipc_params.pin_count)));
    if (m_pitchCtrl) m_pitchCtrl->ChangeValue(Wx(FmtDim(m_extracted.ipc_params.pitch_mm)));
    if (m_bodyWCtrl) m_bodyWCtrl->ChangeValue(Wx(FmtDim(m_extracted.ipc_params.body_w_mm)));
    if (m_bodyHCtrl) m_bodyHCtrl->ChangeValue(Wx(FmtDim(m_extracted.ipc_params.body_h_mm)));
    if (m_bodyZCtrl) m_bodyZCtrl->ChangeValue(Wx(FmtDim(m_extracted.ipc_params.body_z_mm)));
    if (m_epCtrl)
    {
        if (m_extracted.ipc_params.has_exposed_pad)
            m_epCtrl->ChangeValue(Wx(FmtDim(m_extracted.ipc_params.ep_w_mm) + "x" +
                                     FmtDim(m_extracted.ipc_params.ep_h_mm)));
        else
            m_epCtrl->ChangeValue(wxEmptyString);
    }

    m_activeUnit = 1;
    updatePreviewPanels();

    std::string msg = "✓ 已完成规格书识别与 IPC-7351 + 3D 确定性建模";
    if (m_build.matched_existing_footprint)
        msg += "（匹配到可复用标准封装: " + m_build.existing_footprint_id + "）";
    if (!aNote.empty()) msg += " | " + aNote;
    setStatus(Wx(msg));
}

void LIXTEEN_DATASHEET_AI_DIALOG::rebuildDeterministicPreviewFromForm()
{
    if (!m_extracted.ok)
    {
        setStatus(Wx("请先通过「AI 识别规格书」或「粘贴 JSON 建库」导入规格书数据"), true);
        return;
    }

    if (m_mpnCtrl) m_extracted.mpn = Utf8(m_mpnCtrl->GetValue());
    if (m_mfrCtrl) m_extracted.manufacturer = Utf8(m_mfrCtrl->GetValue());
    if (m_catCtrl) m_extracted.category = library::NormalizePartCategory(Utf8(m_catCtrl->GetValue()));
    if (m_specsCtrl) m_extracted.specs_summary = Utf8(m_specsCtrl->GetValue());

    long pins = m_extracted.ipc_params.pin_count;
    if (m_pinsCtrl && m_pinsCtrl->GetValue().ToLong(&pins) && pins > 0)
        m_extracted.ipc_params.pin_count = static_cast<int>(pins);

    double d = 0.0;
    if (m_pitchCtrl && m_pitchCtrl->GetValue().ToDouble(&d) && d > 0.05) m_extracted.ipc_params.pitch_mm = d;
    if (m_bodyWCtrl && m_bodyWCtrl->GetValue().ToDouble(&d) && d > 0.1) m_extracted.ipc_params.body_w_mm = d;
    if (m_bodyHCtrl && m_bodyHCtrl->GetValue().ToDouble(&d) && d > 0.1) m_extracted.ipc_params.body_h_mm = d;
    if (m_bodyZCtrl && m_bodyZCtrl->GetValue().ToDouble(&d) && d > 0.05) m_extracted.ipc_params.body_z_mm = d;

    if (m_epCtrl)
    {
        const std::string epTxt = Utf8(m_epCtrl->GetValue());
        double ew = 0.0, eh = 0.0;
        if (std::sscanf(epTxt.c_str(), "%lf%*[^0-9.]%lf", &ew, &eh) == 2 && ew > 0.2 && eh > 0.2)
        {
            m_extracted.ipc_params.has_exposed_pad = true;
            m_extracted.ipc_params.ep_w_mm         = ew;
            m_extracted.ipc_params.ep_h_mm         = eh;
        }
        else if (epTxt.empty())
        {
            m_extracted.ipc_params.has_exposed_pad = false;
        }
    }

    library::DatasheetAiBuildOptions opts;
    opts.generate_hd_companion            = m_genHdCompanion;
    opts.reuse_existing_footprint_if_match = m_reuseExisting;
    const auto* dbPtr = m_host ? &m_host->GetPartsDatabase() : nullptr;
    m_build = library::BuildLibraryAssetsFromAiDatasheet(m_extracted, dbPtr, opts);
    if (!m_build.ok)
    {
        setStatus(Wx("重算失败：" + m_build.error), true);
        return;
    }
    updatePreviewPanels();
    setStatus(Wx("✓ 已按修改后的机械尺寸重算 IPC-7351 焊盘（N & _HD）与 3D STEP 模型"));
}

void LIXTEEN_DATASHEET_AI_DIALOG::updatePreviewPanels()
{
    if (!m_build.ok) return;

    // Rebuild dynamic multi-unit buttons
    int maxUnit = 1;
    for (const auto& p : m_build.symbol_spec.pins) maxUnit = std::max(maxUnit, std::max(1, p.unit));

    if (m_unitBarPanel && m_unitBarSizer)
    {
        SafeClearSizer(m_unitBarSizer);
        m_unitBtns.clear();
        if (maxUnit > 1)
        {
            for (int u = 1; u <= maxUnit; ++u)
            {
                std::string lbl = "Unit " + std::string(1, static_cast<char>('A' + u - 1));
                if (static_cast<size_t>(u - 1) < m_build.symbol_spec.unit_names.size())
                    lbl += " · " + m_build.symbol_spec.unit_names[static_cast<size_t>(u - 1)];
                auto* btn = new MacToolbarButton(m_unitBarPanel, wxID_ANY, Wx(lbl),
                                                 MacIconId::None, MacButtonVariant::Capsule);
                btn->SetMinHeightDip(23);
                btn->SetActive(u == m_activeUnit);
                btn->ApplyTheme(GetMacPalette(m_themeMode).dark);
                btn->Bind(wxEVT_BUTTON, [this, u](wxCommandEvent&) {
                    m_activeUnit = u;
                    for (size_t i = 0; i < m_unitBtns.size(); ++i)
                        m_unitBtns[i]->SetActive(static_cast<int>(i + 1) == m_activeUnit);
                    if (m_symCanvas) m_symCanvas->SetSymbol(m_build.symbol_spec, m_activeUnit);
                });
                m_unitBarSizer->Add(btn, 0, wxRIGHT, FromDIP(5));
                m_unitBtns.push_back(btn);
            }
            m_unitBarPanel->Show(m_previewTab == 0);
        }
        else
        {
            m_unitBarPanel->Hide();
        }
    }

    if (m_symCanvas) m_symCanvas->SetSymbol(m_build.symbol_spec, m_activeUnit);
    if (m_fpCanvas)
    {
        const bool useHd = m_previewHdMode && m_build.fp_hd_result.ok;
        m_fpCanvas->SetFootprint(useHd ? m_build.fp_hd_result : m_build.fp_result,
                                 useHd ? m_build.canonical_hd_footprint_name : m_build.canonical_footprint_name);
    }

    if (m_checkBadge)
    {
        const bool hasWarn = !m_build.warnings.empty();
        m_checkBadge->SetBadge(
            Wx(hasWarn ? ("核对提醒 " + std::to_string(m_build.warnings.size()) + " 项")
                       : ("✓ 引脚/焊盘一致 · 3D 已就绪")),
            hasWarn ? MacBadgeTone::Warning : MacBadgeTone::Success, true);
    }

    if (m_diagTextCtrl)
    {
        std::ostringstream oss;
        oss << "=== Lixteen 标准化建库摘要 ===\n"
            << "目标符号: " << m_build.symbol_lib_nick << ":" << m_build.canonical_symbol_name
            << " (共 " << m_build.symbol_spec.pins.size() << " 引脚 / " << maxUnit << " 个分区)\n"
            << "标准封装: " << m_build.footprint_lib_nick << ":" << m_build.canonical_footprint_name << "\n";
        if (!m_build.canonical_hd_footprint_name.empty())
            oss << "高密封装: " << m_build.footprint_lib_nick << ":" << m_build.canonical_hd_footprint_name << "\n";
        if (m_build.matched_existing_footprint)
            oss << "库内复用: 已匹配现有标准封装 " << m_build.existing_footprint_fpid << "\n";
        oss << "3D 模型: STEP AP214 (" << m_build.step_3d_content.size() << " B) + VRML 2.0 ("
            << m_build.wrl_3d_content.size() << " B)\n\n";
        if (!m_build.warnings.empty())
        {
            oss << "=== 工程核对提醒 ===\n";
            for (const auto& w : m_build.warnings) oss << "• " << w << "\n";
            oss << "\n";
        }
        oss << "=== AI 提取结构化 JSON ===\n" << m_extracted.raw_ai_json;
        m_diagTextCtrl->SetValue(Wx(oss.str()));
    }

    updatePreviewTabVisibility();
}

void LIXTEEN_DATASHEET_AI_DIALOG::updatePreviewTabVisibility()
{
    if (m_symCanvas) m_symCanvas->Show(m_previewTab == 0);
    if (m_fpCanvas) m_fpCanvas->Show(m_previewTab == 1);
    if (m_diagTextCtrl) m_diagTextCtrl->Show(m_previewTab == 2);
    if (m_unitBarPanel) m_unitBarPanel->Show(m_previewTab == 0 && !m_unitBtns.empty());
    if (m_fpDensityPreviewBtn) m_fpDensityPreviewBtn->Show(m_previewTab == 1 && m_build.fp_hd_result.ok);
    if (m_previewCard) m_previewCard->Layout();
}

void LIXTEEN_DATASHEET_AI_DIALOG::onCommitBuild()
{
    if (!m_host || m_busy.load() || !m_build.ok)
    {
        setStatus(Wx("请先完成规格书识别与预览生成"), true);
        return;
    }

    library::DatasheetAiCommitOptions opts;
    opts.reuse_existing_footprint = m_reuseExisting;
    opts.write_hd_companion       = m_genHdCompanion;
    opts.write_3d_models          = m_gen3dModels;
    opts.copy_local_datasheet_pdf = true;
    if (m_symNameCtrl) opts.override_symbol_name = Utf8(m_symNameCtrl->GetValue());
    if (m_fpNameCtrl) opts.override_footprint_name = Utf8(m_fpNameCtrl->GetValue());
    if (m_purchaseCtrl) opts.override_purchase_url = Utf8(m_purchaseCtrl->GetValue());

    const std::filesystem::path userLibRoot = m_host->GetUserLibraryRoot();
    const auto res = library::CommitDatasheetAiBuildToLibrary(
        m_build, m_host->GetPartsDatabase(), userLibRoot, m_sourcePdfPath, opts);
    if (!res.ok)
    {
        setStatus(Wx("写入标准库失败：" + res.error), true);
        return;
    }

    if (!res.sym_lib_path.empty())
    {
        const std::string symNick = lixteen::util::PathToUtf8(res.sym_lib_path.stem());
        m_host->RegisterUserLibraryTableEntry(symNick, res.sym_lib_path, true);
    }
    if (!res.fp_mod_path.empty())
    {
        const auto prettyDir = res.fp_mod_path.parent_path();
        std::string fpNick   = lixteen::util::PathToUtf8(prettyDir.filename());
        if (fpNick.ends_with(".pretty")) fpNick.resize(fpNick.size() - 7);
        m_host->RegisterUserLibraryTableEntry(fpNick, prettyDir, false);
    }

    m_savedPartId = res.saved_part_id;
    m_savedFpFpid = res.saved_footprint_fpid;
    EndModal(wxID_OK);
}

}  // namespace lixteen::wb
